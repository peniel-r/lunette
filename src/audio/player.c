#include "audio/player.h"
#include "audio/decode.h"
#include "base/log.h"
#include "platform/sdl.h"

#include <stdlib.h>
#include <windows.h>

constexpr size_t    AHEAD       = 2 * RATE; // Floats of music that are decoded before they are needed: a second
constexpr size_t    PIECE       = 2'400;    // Frames that are decoded at once
constexpr int       DECODED_MAX = 8;        // Each needs its own copy of the file
constexpr ULONGLONG IDLE_MS     = 5'000;    // Without sound, until the device is closed
constexpr ULONGLONG RETRY_MS    = 2'000;
constexpr DWORD     TICK_MS     = 10;  // Without a device
constexpr DWORD     WATCH_MS    = 200; // The end of a sound does not wake the thread

typedef struct {
    // For the main thread
    Sound   *sound;
    uint32_t turn;
    int      holds;
    // For both
    Ring        ring;
    atomic_bool is_decoded; // While the thread may use the sound
    // For the thread
    Decoder *decoder;
    bool     has_failed;
} Place;

struct Player {
    App        *app;
    Mixer       mixer;
    Place       places[VOICES_MAX];
    HANDLE      thread, wake;
    atomic_bool is_over;

    // Only for the thread
    SDL_AudioStream *device;
    ULONGLONG        tried, heard; // When
    LARGE_INTEGER    last;         // When time passed without a device
    double           owed;         // Frames
    bool             has_audio, has_complained;
};

// ---- Sounds

static Sound *create(App *app, const Sound *what) {
    Sound *sound = app_allocate(app, sizeof(*sound));
    if (sound == nullptr) {
        app_free(app, what->data, what->frames * 2 * sizeof(float));
        app_free(app, what->file, what->size);
        return nullptr;
    }
    *sound       = *what;
    sound->app   = app;
    sound->users = 1;
    return sound;
}

Sound *sound_create(App *app, float *data, size_t frames) {
    return create(app, &(Sound){ .data = data, .frames = frames, .seconds = (double)frames / RATE });
}

Sound *sound_create_from_file(App *app, char *file, size_t size, double seconds) {
    return create(app, &(Sound){ .file = file, .size = size, .seconds = seconds });
}

void sound_release(Sound *sound) {
    if (sound != nullptr && --sound->users == 0) {
        app_free(sound->app, sound->data, sound->frames * 2 * sizeof(float));
        app_free(sound->app, sound->file, sound->size);
        app_free(sound->app, sound, sizeof(*sound));
    }
}

// ---- The thread

static void SDLCALL feed(void *user, SDL_AudioStream *stream, int needed, int) {
    float piece[2 * 512];
    while (needed > 0) {
        int size = needed < (int)sizeof(piece) ? needed : (int)sizeof(piece);
        mixer_render(user, piece, ((size_t)size + 2 * sizeof(float) - 1) / (2 * sizeof(float)));
        SDL_PutAudioStreamData(stream, piece, size);
        needed -= size;
    }
}

static void open_device(Player *player, ULONGLONG now) {
    static const SDL_AudioSpec SPEC = { SDL_AUDIO_F32LE, 2, RATE };
    player->tried                   = now;
    player->has_audio               = player->has_audio || sdl_start(SDL_INIT_AUDIO);
    if (player->has_audio) {
        player->device = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &SPEC, feed, &player->mixer);
    }
    if (player->device != nullptr) {
        SDL_ResumeAudioStreamDevice(player->device);
        player->has_complained = false;
    } else if (!player->has_complained) {
        player->has_complained = true;
        char text[300];
        SDL_snprintf(text, sizeof(text), "nothing can be heard: %s", SDL_GetError());
        log_write(player->app->package->name, "warning", text_of(text));
    }
}

static void close_device(Player *player) {
    SDL_DestroyAudioStream(player->device); // Waits for `feed`
    player->device = nullptr;
}

// Time passes also for what nobody hears
static void pass_time(Player *player) {
    static float  nowhere[2 * 480];
    LARGE_INTEGER now, frequency;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    double seconds =
        player->last.QuadPart != 0 ? (double)(now.QuadPart - player->last.QuadPart) / (double)frequency.QuadPart : 0;
    player->last = now;
    player->owed += SDL_min(seconds, 0.5) * RATE;
    while (player->owed >= 480) {
        mixer_render(&player->mixer, nowhere, 480);
        player->owed -= 480;
    }
}

static void open_decoder(Place *place) {
    Error error = {};
    decoder_close(place->decoder);
    place->decoder    = decoder_open(place->sound->file, place->sound->size, &error);
    place->has_failed = place->decoder == nullptr;
}

static void decode(Player *player, Voice *voice, Place *place) {
    float piece[2 * PIECE];
    if (voice->state != VOICE_PLAYS || atomic_load(&player->is_over)) {
        decoder_close(place->decoder);
        place->decoder = nullptr;
        atomic_store_explicit(&place->is_decoded, false, memory_order_release); // The main thread may free all now
        return;
    }
    if (place->decoder == nullptr && !place->has_failed) {
        open_decoder(place);
    }
    bool is_empty = false; // Twice nothing in a row would never end
    while (place->decoder != nullptr && !voice->complete && ring_room(&place->ring) >= 2 * PIECE) {
        size_t frames = decoder_read(place->decoder, piece, PIECE);
        ring_write(&place->ring, piece, 2 * frames);
        if (frames < PIECE && (!voice->loops || is_empty)) {
            voice->complete = true;
        } else if (frames < PIECE) { // Not every codec can go back to the start
            open_decoder(place);
        }
        is_empty = frames == 0;
    }
    if (place->has_failed) {
        voice->complete = true;
    }
}

static DWORD WINAPI run(void *user) {
    Player *player = user;
    for (;;) {
        bool      is_over = atomic_load(&player->is_over), needs_device = false, needs_time = false;
        ULONGLONG now = GetTickCount64();
        for (int i = 0; i < VOICES_MAX; i++) {
            Voice *voice = &player->mixer.voices[i];
            if (atomic_load_explicit(&player->places[i].is_decoded, memory_order_acquire) &&
                atomic_load_explicit(&voice->state, memory_order_acquire) >= VOICE_PLAYS) {
                decode(player, voice, &player->places[i]);
            }
            bool plays   = atomic_load_explicit(&voice->state, memory_order_acquire) == VOICE_PLAYS;
            needs_device = needs_device || (plays && !voice->paused && !voice->stop);
            needs_time   = needs_time || (plays && (!voice->paused || voice->stop));
        }
        if (is_over) {
            break;
        }
        player->heard = needs_time ? now : player->heard;
        if (player->device == nullptr && needs_device && (player->tried == 0 || now - player->tried >= RETRY_MS)) {
            open_device(player, now);
        } else if (player->device != nullptr && now - player->heard >= IDLE_MS) {
            close_device(player);
            player->tried = 0;
        }
        if (player->device == nullptr && needs_time) {
            pass_time(player);
        } else {
            player->last.QuadPart = 0;
        }
        WaitForSingleObject(player->wake, player->device != nullptr ? WATCH_MS : needs_time ? TICK_MS : INFINITE);
    }
    close_device(player);
    if (player->has_audio) {
        sdl_stop(SDL_INIT_AUDIO);
    }
    return 0;
}

// ---- On the main thread

Player *player_start(App *app) {
    Player *player = calloc(1, sizeof(*player));
    if (player == nullptr) {
        return nullptr;
    }
    mixer_init(&player->mixer);
    player->app  = app;
    player->wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (player->wake != nullptr && sdl_start(SDL_INIT_EVENTS)) { // Here, because of what SDL thinks of this thread
        player->thread = CreateThread(nullptr, 0, run, player, 0, nullptr);
        if (player->thread != nullptr) {
            SetThreadPriority(player->thread, THREAD_PRIORITY_ABOVE_NORMAL);
            return player;
        }
        sdl_stop(SDL_INIT_EVENTS);
    }
    if (player->wake != nullptr) {
        CloseHandle(player->wake);
    }
    free(player);
    return nullptr;
}

static void free_place(Player *player, int index) {
    Place *place = &player->places[index];
    Voice *voice = &player->mixer.voices[index];
    sound_release(place->sound);
    app_free(player->app, place->ring.data, place->ring.size * sizeof(float));
    if (voice->ended != nullptr) {
        CloseHandle(voice->ended);
    }
    if (voice->moved != nullptr && voice->moved != player->wake) {
        CloseHandle(voice->moved);
    }
    *place = (Place){ .turn = place->turn + 1 };
    atomic_store_explicit(&voice->state, VOICE_FREE, memory_order_release);
}

void player_stop(Player *player) {
    if (player == nullptr) {
        return;
    }
    atomic_store(&player->is_over, true);
    SetEvent(player->wake);
    WaitForSingleObject(player->thread, INFINITE);
    CloseHandle(player->thread);
    for (int i = 0; i < VOICES_MAX; i++) {
        free_place(player, i);
    }
    CloseHandle(player->wake);
    sdl_stop(SDL_INIT_EVENTS);
    free(player);
}

void player_wake(Player *player) {
    SetEvent(player->wake);
}

void player_set_volume(Player *player, float volume) {
    player->mixer.volume = volume;
}

void player_sweep(Player *player) {
    for (int i = 0; i < VOICES_MAX; i++) {
        const Place *place = &player->places[i];
        if (place->holds == 0 && !atomic_load_explicit(&place->is_decoded, memory_order_acquire) &&
            atomic_load_explicit(&player->mixer.voices[i].state, memory_order_acquire) == VOICE_ENDED &&
            WaitForSingleObject(player->mixer.voices[i].ended, 0) == WAIT_OBJECT_0) {
            free_place(player, i);
        }
    }
}

static bool is_decoding_much(const Player *player) {
    int count = 0;
    for (int i = 0; i < VOICES_MAX; i++) {
        count += player->places[i].is_decoded;
    }
    return count >= DECODED_MAX;
}

Voice *player_take(Player *player, Sound *sound, bool loops, size_t ring, VoiceId *id, Error *error) {
    bool is_decoded = sound != nullptr && sound->data == nullptr;
    player_sweep(player);
    Voice *voice = is_decoded && is_decoding_much(player) ? nullptr : mixer_take(&player->mixer);
    if (voice == nullptr) {
        error_set(error, "busy", "play", "%d sounds play already, %d of them with `stream`", VOICES_MAX, DECODED_MAX);
        return nullptr;
    }
    int    index = (int)(voice - player->mixer.voices);
    Place *place = &player->places[index];
    size_t size  = is_decoded ? AHEAD : 2 * ring;
    voice->loops = loops;
    voice->ended = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (size > 0) {
        place->ring  = (Ring){ .data = app_allocate(player->app, size * sizeof(float)), .size = size };
        voice->ring  = &place->ring;
        voice->moved = is_decoded ? player->wake : CreateEventW(nullptr, FALSE, FALSE, nullptr);
    } else if (sound != nullptr) {
        voice->data   = sound->data;
        voice->frames = sound->frames;
    }
    if (sound != nullptr) {
        sound->users++;
        place->sound = sound;
    }
    *id = (VoiceId){ (uint32_t)index, place->turn };
    if (voice->ended == nullptr || (size > 0 && (place->ring.data == nullptr || voice->moved == nullptr))) {
        place->ring.size = place->ring.data != nullptr ? place->ring.size : 0;
        free_place(player, index);
        error_set(error, "no_memory", "play", "no memory to play this");
        return nullptr;
    }
    atomic_store_explicit(&place->is_decoded, is_decoded, memory_order_release);
    return voice;
}

void player_give_back(Player *player, VoiceId id) {
    free_place(player, (int)id.place);
}

Voice *player_voice(Player *player, VoiceId id) {
    return player->places[id.place].turn == id.turn ? &player->mixer.voices[id.place] : nullptr;
}

void player_hold(Player *player, VoiceId id, int change) {
    player->places[id.place].holds += change;
}
