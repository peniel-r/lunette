// Sounds, music, sound that scripts make, and recording. The mixer runs on the thread of the sound device, so nothing
// stutters while Lua is busy
#include "audio/decode.h"
#include "audio/player.h"
#include "audio/recorder.h"
#include "modules/buffer.h"
#include "modules/fs.h"
#include "modules/modules.h"

#include <SDL3/SDL_audio.h>
#include <windows.h>

constexpr size_t FILE_MOST  = 64 << 20;
constexpr double VOLUME_MAX = 4;
constexpr double FADE_MAX   = 600;
constexpr double BUFFER_MIN = 0.02, BUFFER_MAX = 10; // Seconds
constexpr double RECORD_AHEAD = 10;                  // Seconds that wait to be read

static void destroy_state(void *state) {
    player_stop(*(Player **)state);
}

// nullptr with an error of the call
static Player *player_of(Call *call) {
    static const StateType PLAYER = { sizeof(Player *), destroy_state };
    Player               **player = app_state(call->app, &PLAYER);
    if (player != nullptr && *player == nullptr) {
        *player = player_start(call->app);
    }
    if (player == nullptr || *player == nullptr) {
        error_set(&call->error, "no_memory", "start", "no memory for sound");
        return nullptr;
    }
    return *player;
}

static bool is_between(double value, double least, double most) {
    return value >= least && value <= most; // False if it is no number
}

static double number_or(const Value *value, double otherwise) {
    return value->kind == VALUE_NUMBER ? value->number : otherwise;
}

// ---- Voices

typedef struct {
    App    *app;
    Player *player;
    VoiceId id;
} VoiceObject;

static void destroy_voice(void *object) { // What plays goes on
    app_free(((VoiceObject *)object)->app, object, sizeof(VoiceObject));
}

static const ObjectType VOICE = { .name = "Voice", .destroy = destroy_voice };

static CallStatus return_voice(Call *call, Player *player, VoiceId id) {
    VoiceObject *object = app_allocate(call->app, sizeof(*object));
    if (object == nullptr) {
        return call_fail(call, "no_memory", "play", "no memory to play this");
    }
    *object = (VoiceObject){ call->app, player, id };
    return call_return_object(call, &VOICE, object);
}

// nullptr if it has ended
static Voice *self(const Call *call) {
    const VoiceObject *object = call->arguments[0].object;
    Voice             *voice  = player_voice(object->player, object->id);
    return voice != nullptr && voice->state != VOICE_ENDED ? voice : nullptr;
}

static void wake(const Call *call) {
    player_wake(((const VoiceObject *)call->arguments[0].object)->player);
}

static const char VOLUME_REASON[] = "the volume must be from 0 to 4", PAN_REASON[] = "pan must be from -1 to 1",
                  SPEED_REASON[] = "the speed must be from 0.05 to 16",
                  FADE_REASON[]  = "a change takes from 0 to 600 seconds";

static bool is_speed(double speed) {
    return is_between(speed, (double)SPEED_MIN - 1e-6, (double)SPEED_MAX);
}

static CallStatus voice_volume(Call *call) {
    double volume = call->arguments[1].number, seconds = number_or(&call->arguments[2], 0);
    if (!is_between(volume, 0, VOLUME_MAX) || !is_between(seconds, 0, FADE_MAX)) {
        return call_misuse(call, "%s", is_between(volume, 0, VOLUME_MAX) ? FADE_REASON : VOLUME_REASON);
    }
    Voice *voice = self(call);
    if (voice != nullptr) {
        voice_set_volume(voice, (float)volume, (float)seconds);
    }
    return CALL_OK;
}

static CallStatus voice_set_pan(Call *call) {
    double pan = call->arguments[1].number;
    if (!is_between(pan, -1, 1)) {
        return call_misuse(call, "%s", PAN_REASON);
    }
    Voice *voice = self(call);
    if (voice != nullptr) {
        voice->pan = (float)pan;
    }
    return CALL_OK;
}

static CallStatus voice_set_speed(Call *call) {
    double speed = call->arguments[1].number;
    if (!is_speed(speed)) {
        return call_misuse(call, "%s", SPEED_REASON);
    }
    Voice *voice = self(call);
    if (voice != nullptr) {
        voice->speed = (float)speed;
    }
    return CALL_OK;
}

static CallStatus voice_pause(Call *call) {
    Voice *voice = self(call);
    if (voice != nullptr) {
        voice->paused = true;
    }
    return CALL_OK;
}

static CallStatus voice_resume(Call *call) {
    Voice *voice = self(call);
    if (voice != nullptr) {
        voice->paused = false;
        wake(call);
    }
    return CALL_OK;
}

static CallStatus voice_end(Call *call) {
    double seconds = number_or(&call->arguments[1], 0);
    if (!is_between(seconds, 0, FADE_MAX)) {
        return call_misuse(call, "%s", FADE_REASON);
    }
    Voice *voice = self(call);
    if (voice != nullptr) {
        voice_stop(voice, (float)seconds);
        wake(call);
    }
    return CALL_OK;
}

static CallStatus voice_is_playing(Call *call) {
    const Voice *voice = self(call);
    call->result       = value_boolean(voice != nullptr && !voice->paused && !voice->stop);
    return CALL_OK;
}

static CallStatus voice_position(Call *call) {
    const Voice *voice = self(call);
    call->result       = voice != nullptr ? value_number((double)voice->played / RATE) : (Value){};
    return CALL_OK;
}

static CallStatus voice_gaps(Call *call) {
    const VoiceObject *object = call->arguments[0].object;
    const Voice       *voice  = player_voice(object->player, object->id);
    call->result              = value_integer(voice != nullptr ? voice->gaps : 0);
    return CALL_OK;
}

typedef struct {
    Job     job;
    Player *player;
    VoiceId id;
    HANDLE  ended;
} WaitJob;

static void wait_work(Job *base) {
    WaitJob *job = (WaitJob *)base;
    if (job->ended != nullptr) {
        WaitForMultipleObjects(2, (HANDLE[]){ job->ended, base->stop }, FALSE, INFINITE);
    }
}

static void clean_wait(Job *base) {
    WaitJob *job = (WaitJob *)base;
    if (job->ended != nullptr) {
        player_hold(job->player, job->id, -1);
    }
}

static CallStatus voice_wait(Call *call) {
    const VoiceObject *object = call->arguments[0].object;
    const Voice       *voice  = player_voice(object->player, object->id);
    WaitJob           *job    = job_create(call, sizeof(*job), wait_work);
    if (job != nullptr && voice != nullptr) {
        job->player    = object->player;
        job->id        = object->id;
        job->ended     = voice->ended;
        job->job.clean = clean_wait;
        player_hold(object->player, object->id, 1);
    }
    return job_start(call, job != nullptr ? &job->job : nullptr);
}

// ---- Sounds

static void destroy_sound(void *sound) {
    sound_release(sound); // Those that play it have it still
}

static const ObjectType SOUND = { .name = "Sound", .destroy = destroy_sound };

static CallStatus return_sound(Call *call, Sound *sound) {
    return sound != nullptr ? call_return_object(call, &SOUND, sound)
                            : call_fail(call, "no_memory", "load", "no memory for this sound");
}

static CallStatus sound_play(Call *call) {
    enum { VOLUME, PAN, SPEED, LOOP, OPTIONS };
    static const Value NOTHING[OPTIONS];
    const Value       *options = call->arguments[1].kind == VALUE_RECORD ? call->arguments[1].list.items : NOTHING;
    double             volume = number_or(&options[VOLUME], 1), pan = number_or(&options[PAN], 0),
                       speed = number_or(&options[SPEED], 1);
    if (!is_between(volume, 0, VOLUME_MAX) || !is_between(pan, -1, 1) || !is_speed(speed)) {
        return call_misuse(call, "%s",
                           !is_between(volume, 0, VOLUME_MAX) ? VOLUME_REASON
                           : !is_between(pan, -1, 1)          ? PAN_REASON
                                                              : SPEED_REASON);
    }
    VoiceId id;
    Player *player = player_of(call);
    Voice *voice = player != nullptr
                       ? player_take(player, call->arguments[0].object,
                                     options[LOOP].kind == VALUE_BOOLEAN && options[LOOP].boolean, 0, &id, &call->error)
                       : nullptr;
    if (voice == nullptr) {
        return CALL_FAILED;
    }
    voice->pan   = (float)pan;
    voice->speed = (float)speed;
    voice_set_volume(voice, (float)volume, 0);
    voice_start(voice);
    player_wake(player);
    return return_voice(call, player, id);
}

static CallStatus sound_seconds(Call *call) {
    call->result = value_number(((const Sound *)call->arguments[0].object)->seconds);
    return CALL_OK;
}

typedef struct {
    FsJob  file;
    bool   is_stream;
    float *data;
    char  *copy;
    size_t frames, cap; // Of data
    double seconds;
} LoadJob;

static bool grow(LoadJob *job, size_t cap) {
    App   *app  = job->file.job.app;
    float *data = app_allocate(app, cap * 2 * sizeof(float));
    if (data == nullptr) {
        return job_fail(&job->file.job, "no_memory", "load", "no memory for this sound. `stream` needs less");
    }
    if (job->frames > 0) {
        memcpy(data, job->data, job->frames * 2 * sizeof(float));
    }
    app_free(app, job->data, job->cap * 2 * sizeof(float));
    job->data = data;
    job->cap  = cap;
    return true;
}

static void decode_all(LoadJob *job, Decoder *decoder) {
    for (bool goes_on = true; goes_on && !job_is_stopped(&job->file.job);) {
        if (job->frames == job->cap && !grow(job, job->cap > 0 ? 2 * job->cap : RATE)) {
            return;
        }
        size_t frames = decoder_read(decoder, job->data + 2 * job->frames, job->cap - job->frames);
        job->frames += frames;
        goes_on = job->frames == job->cap;
    }
    if (job->frames == 0) {
        job_fail(&job->file.job, "invalid", "load", "there is no sound in %s", job->file.path.data);
    } else if (job->frames < job->cap) {
        grow(job, job->frames);
    }
}

static double count_seconds(LoadJob *job, Decoder *decoder) {
    constexpr size_t PIECE  = 4'800;
    float           *piece  = job_push(&job->file.job, PIECE * 2 * sizeof(float), alignof(float));
    size_t           frames = 0;
    for (size_t count = PIECE; piece != nullptr && count == PIECE && !job_is_stopped(&job->file.job);) {
        count = decoder_read(decoder, piece, PIECE);
        frames += count;
    }
    return (double)frames / RATE;
}

static void load_work(Job *base) {
    LoadJob *job = (LoadJob *)base;
    if (!fs_job_read(&job->file, FILE_MOST)) {
        return;
    }
    Decoder *decoder = decoder_open(base->block, job->file.length, &base->error);
    if (decoder == nullptr) {
        return;
    }
    if (job->is_stream) {
        job->seconds = decoder_seconds(decoder);
        if (job->seconds == 0) { // As with FLAC
            job->seconds = count_seconds(job, decoder);
        }
        job->copy = app_allocate(base->app, job->file.length);
        if (job->copy != nullptr) {
            memcpy(job->copy, base->block, job->file.length);
        } else {
            job_fail(base, "no_memory", "load", "no memory for this sound");
        }
    } else {
        decode_all(job, decoder);
    }
    decoder_close(decoder);
}

static CallStatus finish_load(Job *base, Call *call) {
    LoadJob *job   = (LoadJob *)base;
    Sound   *sound = job->is_stream ? sound_create_from_file(call->app, job->copy, job->file.length, job->seconds)
                                    : sound_create(call->app, job->data, job->frames);
    job->copy      = nullptr;
    job->data      = nullptr;
    return return_sound(call, sound);
}

static void clean_load(Job *base) {
    LoadJob *job = (LoadJob *)base;
    app_free(base->app, job->data, job->cap * 2 * sizeof(float));
    app_free(base->app, job->copy, job->file.length);
}

static CallStatus audio_load(Call *call) {
    const Value *options = &call->arguments[1];
    LoadJob     *job     = fs_job_create(call, sizeof(*job), call->arguments[0].text, load_work);
    if (job != nullptr) {
        job->is_stream       = options->kind == VALUE_RECORD && options->list.items[0].kind == VALUE_BOOLEAN &&
                               options->list.items[0].boolean;
        job->file.job.finish = finish_load;
        job->file.job.clean  = clean_load;
    }
    return job_start(call, job != nullptr ? &job->file.job : nullptr);
}

// ---- Samples of scripts

typedef struct {
    int rate, channels;
} Format;

static bool read_format(Call *call, const Value *options, Format *format, int channels) {
    int64_t rate = RATE, count = channels;
    if (options->kind == VALUE_RECORD) {
        rate  = options->list.items[0].kind == VALUE_INTEGER ? options->list.items[0].integer : rate;
        count = options->list.items[1].kind == VALUE_INTEGER ? options->list.items[1].integer : count;
    }
    if (rate < SOURCE_RATE_MIN || rate > SOURCE_RATE_MAX || count < 1 || count > SOURCE_CHANNELS_MAX) {
        call_misuse(call, "the rate must be from %d to %d and channels from 1 to %d", SOURCE_RATE_MIN, SOURCE_RATE_MAX,
                    SOURCE_CHANNELS_MAX);
        return false;
    }
    *format = (Format){ (int)rate, (int)count };
    return true;
}

static bool read_samples(Call *call, const void *buffer, Format format, BufferView *view, SDL_AudioSpec *spec) {
    *view = buffer_view(buffer);
    *spec =
        (SDL_AudioSpec){ view->kind == ELEMENT_F32 ? SDL_AUDIO_F32LE : SDL_AUDIO_S16LE, format.channels, format.rate };
    if (view->kind != ELEMENT_F32 && view->kind != ELEMENT_I16) {
        call_misuse(call, "samples must be in a buffer of f32 or i16");
        return false;
    }
    if (view->count % (size_t)format.channels != 0) {
        call_misuse(call, "%zu samples are not the same number for each of %d channels", view->count, format.channels);
        return false;
    }
    return true;
}

static CallStatus audio_sound(Call *call) {
    static const SDL_AudioSpec WANTED = { SDL_AUDIO_F32LE, 2, RATE };
    Format                     format;
    BufferView                 view;
    SDL_AudioSpec              spec;
    Uint8                     *made = nullptr;
    int                        size = 0;
    if (!read_format(call, &call->arguments[1], &format, 1) ||
        !read_samples(call, call->arguments[0].object, format, &view, &spec)) {
        return CALL_MISUSE;
    }
    if (view.count == 0 || view.size > FILE_MOST) {
        return call_fail(call, view.count == 0 ? "invalid" : "too_large", "create",
                         "a sound has at least one sample, and at most 64 MB");
    }
    if (!SDL_ConvertAudioSamples(&spec, view.data, (int)view.size, &WANTED, &made, &size)) {
        return call_fail(call, "no_memory", "create", "no memory for this sound");
    }
    size_t frames = (size_t)size / (2 * sizeof(float));
    float *data   = app_allocate(call->app, frames * 2 * sizeof(float));
    if (data != nullptr) {
        memcpy(data, made, frames * 2 * sizeof(float));
    }
    SDL_free(made);
    return return_sound(call, data != nullptr ? sound_create(call->app, data, frames) : nullptr);
}

// ---- Streams

typedef struct {
    App             *app;
    Player          *player;
    VoiceId          id;
    Voice           *voice;     // It stays, because the stream holds its place
    SDL_AudioStream *converter; // Only for the job that writes
    Format           format;
    int              users;
    bool             is_writing, is_complete;
} Stream;

static void release_stream(Stream *stream) {
    if (--stream->users == 0) {
        player_hold(stream->player, stream->id, -1);
        SDL_DestroyAudioStream(stream->converter);
        app_free(stream->app, stream, sizeof(*stream));
    }
}

static void destroy_stream(void *object) {
    Stream *stream = object;
    voice_stop(stream->voice, 0);
    voice_start(stream->voice); // If it has not yet, so that it ends
    player_wake(stream->player);
    release_stream(stream);
}

static const ObjectType STREAM = { .name = "Stream", .destroy = destroy_stream };

static CallStatus audio_stream(Call *call) {
    static const SDL_AudioSpec WANTED  = { SDL_AUDIO_F32LE, 2, RATE };
    const Value               *options = &call->arguments[0];
    double seconds = options->kind == VALUE_RECORD ? number_or(&options->list.items[2], 0.25) : 0.25;
    Format format;
    if (!read_format(call, options, &format, 1)) {
        return CALL_MISUSE;
    }
    if (!is_between(seconds, BUFFER_MIN, BUFFER_MAX)) {
        return call_misuse(call, "seconds must be from 0.02 to 10");
    }
    Player *player = player_of(call);
    Stream *stream = player != nullptr ? app_allocate(call->app, sizeof(*stream)) : nullptr;
    if (stream == nullptr) {
        return call_fail(call, "no_memory", "create", "no memory for a stream");
    }
    SDL_AudioSpec spec = { SDL_AUDIO_F32LE, format.channels, format.rate };
    *stream            = (Stream){ .app = call->app, .player = player, .format = format, .users = 1 };
    stream->converter  = SDL_CreateAudioStream(&spec, &WANTED);
    stream->voice      = player_take(player, nullptr, false, (size_t)(seconds * RATE), &stream->id, &call->error);
    if (stream->voice == nullptr || stream->converter == nullptr) {
        if (stream->voice != nullptr) {
            player_give_back(player, stream->id);
            error_set(&call->error, "no_memory", "create", "no memory for a stream");
        }
        SDL_DestroyAudioStream(stream->converter);
        app_free(call->app, stream, sizeof(*stream));
        return CALL_FAILED;
    }
    player_hold(player, stream->id, 1);
    return call_return_object(call, &STREAM, stream);
}

typedef struct {
    Job           job;
    Stream       *stream;
    SDL_AudioSpec spec;
    size_t        size;
    bool          is_last;
} WriteJob;

static void start_voice(const Stream *stream) {
    voice_start(stream->voice);
    player_wake(stream->player);
}

// It begins to play when it is half full, so that the first pieces need not come in time
static void write_work(Job *base) {
    WriteJob *job       = (WriteJob *)base;
    Stream   *stream    = job->stream;
    Voice    *voice     = stream->voice;
    HANDLE    handles[] = { voice->ended, base->stop, voice->moved };
    float     piece[2 * 1024];
    if (!SDL_SetAudioStreamFormat(stream->converter, &job->spec, nullptr) ||
        !SDL_PutAudioStreamData(stream->converter, base->block, (int)job->size) ||
        (job->is_last && !SDL_FlushAudioStream(stream->converter))) {
        job_fail(base, "no_memory", "write", "no memory for these samples");
        return;
    }
    for (;;) {
        size_t room = ring_room(voice->ring) / 2 * 2, most = sizeof(piece) / sizeof(float);
        int    size = room > 0 ? SDL_GetAudioStreamData(stream->converter, piece,
                                                        (int)((room < most ? room : most) * sizeof(float)))
                               : 0;
        if (size > 0) {
            ring_write(voice->ring, piece, (size_t)size / sizeof(float));
        }
        if (ring_filled(voice->ring) >= voice->ring->size / 2) {
            start_voice(stream);
        }
        if (size > 0) {
            continue;
        }
        if (room > 0 && !job->is_last) {
            return;
        }
        if (room > 0) {
            voice->complete = true;
            start_voice(stream);
        }
        DWORD ready = WaitForMultipleObjects(3, handles, FALSE, INFINITE);
        if (ready == WAIT_OBJECT_0) {
            if (!job->is_last || !voice->complete) {
                job_fail(base, "closed", "write", "the stream has ended");
            }
            return;
        }
        if (ready == WAIT_OBJECT_0 + 1) {
            return;
        }
    }
}

static void clean_write(Job *base) {
    Stream *stream     = ((WriteJob *)base)->stream;
    stream->is_writing = false;
    release_stream(stream);
}

static CallStatus start_write(Call *call, const BufferView *view, const SDL_AudioSpec *spec, bool is_last) {
    Stream *stream = call->arguments[0].object;
    if (stream->is_writing) {
        return call_misuse(call, "another task writes to this stream already");
    }
    if (stream->is_complete) {
        return call_misuse(call, "the stream is finished");
    }
    WriteJob *job = view->size <= FILE_MOST ? job_create(call, sizeof(*job), write_work) : nullptr;
    if (view->size > FILE_MOST) {
        return call_fail(call, "too_large", "write", "more than 64 MB at once");
    }
    if (job != nullptr) {
        job->stream    = stream;
        job->spec      = *spec;
        job->size      = view->size;
        job->is_last   = is_last;
        job->job.clean = clean_write;
        stream->users++;
        stream->is_writing  = true;
        stream->is_complete = is_last;
        if (job_grow(&job->job, view->size) && view->size > 0) {
            memcpy(job->job.block, view->data, view->size);
        }
    }
    return job_start(call, job != nullptr ? &job->job : nullptr);
}

static CallStatus stream_write(Call *call) {
    const Stream *stream = call->arguments[0].object;
    BufferView    view;
    SDL_AudioSpec spec;
    return read_samples(call, call->arguments[1].object, stream->format, &view, &spec)
               ? start_write(call, &view, &spec, false)
               : CALL_MISUSE;
}

static CallStatus stream_finish(Call *call) {
    const Stream *stream = call->arguments[0].object;
    SDL_AudioSpec spec   = { SDL_AUDIO_F32LE, stream->format.channels, stream->format.rate };
    return start_write(call, &(BufferView){}, &spec, true);
}

static CallStatus stream_voice(Call *call) {
    const Stream *stream = call->arguments[0].object;
    return return_voice(call, stream->player, stream->id);
}

static CallStatus audio_set_volume(Call *call) {
    double volume = call->arguments[0].number;
    if (!is_between(volume, 0, 1)) {
        return call_misuse(call, "the volume of all must be from 0 to 1");
    }
    Player *player = player_of(call);
    if (player != nullptr) {
        player_set_volume(player, (float)volume);
    }
    return CALL_OK;
}

// ---- Recording

typedef struct {
    App      *app;
    Recorder *recorder;
    HANDLE    gone;
    int       users;
    bool      is_reading;
} Recording;

static void release_recording(Recording *recording) {
    if (--recording->users == 0) {
        if (recording->recorder != nullptr) {
            recorder_close(recording->recorder);
        }
        if (recording->gone != nullptr) {
            CloseHandle(recording->gone);
        }
        app_free(recording->app, recording, sizeof(*recording));
    }
}

static void destroy_recording(void *object) {
    SetEvent(((Recording *)object)->gone);
    release_recording(object);
}

static const ObjectType RECORDING = { .name = "Recording", .destroy = destroy_recording };

typedef struct {
    Job        job;
    Recording *recording;
    Format     format;
    size_t     count;
} RecordJob;

static void record_work(Job *base) {
    RecordJob *job = (RecordJob *)base;
    job->recording->recorder =
        recorder_open(base->app, job->format.rate, job->format.channels, RECORD_AHEAD, &base->error);
}

static CallStatus finish_record(Job *base, Call *call) {
    RecordJob *job       = (RecordJob *)base;
    Recording *recording = job->recording;
    job->recording       = nullptr;
    return call_return_object(call, &RECORDING, recording);
}

static void clean_record(Job *base) {
    RecordJob *job = (RecordJob *)base;
    if (job->recording != nullptr) {
        release_recording(job->recording);
    }
}

static CallStatus audio_record(Call *call) {
    Format format;
    if (!read_format(call, &call->arguments[0], &format, 1)) {
        return CALL_MISUSE;
    }
    if (player_of(call) == nullptr) { // It has started SDL on the right thread
        return CALL_FAILED;
    }
    RecordJob *job = job_create(call, sizeof(*job), record_work);
    if (job != nullptr) {
        job->format     = format;
        job->recording  = app_allocate(call->app, sizeof(*job->recording));
        job->job.finish = finish_record;
        job->job.clean  = clean_record;
        if (job->recording != nullptr) {
            *job->recording =
                (Recording){ .app = call->app, .users = 1, .gone = CreateEventW(nullptr, TRUE, FALSE, nullptr) };
        }
        if (job->recording == nullptr || job->recording->gone == nullptr) {
            job_fail(&job->job, "no_memory", "record", "no memory for a recording");
        }
    }
    return job_start(call, job != nullptr ? &job->job : nullptr);
}

static void read_work(Job *base) {
    RecordJob      *job       = (RecordJob *)base;
    const Recorder *recorder  = job->recording->recorder;
    HANDLE          handles[] = { job->recording->gone, base->stop, recorder->moved };
    while (ring_filled(&recorder->ring) < job->count) {
        DWORD ready = WaitForMultipleObjects(3, handles, FALSE, INFINITE);
        if (ready != WAIT_OBJECT_0 + 2) {
            job_fail(base, "closed", "read", "the recording was closed");
            return;
        }
    }
}

static CallStatus finish_read(Job *base, Call *call) {
    RecordJob *job    = (RecordJob *)base;
    void      *buffer = buffer_create(call->app, ELEMENT_F32, job->count);
    if (buffer == nullptr) {
        return call_fail(call, "no_memory", "read", "no memory for these samples");
    }
    ring_read(&job->recording->recorder->ring, buffer_view(buffer).data, job->count);
    return call_return_object(call, &BUFFER_TYPE, buffer);
}

static void clean_read(Job *base) {
    ((RecordJob *)base)->recording->is_reading = false;
    clean_record(base);
}

static CallStatus recording_read(Call *call) {
    Recording *recording = call->arguments[0].object;
    int64_t    count     = call->arguments[1].integer;
    size_t     size = recording->recorder->ring.size, channels = (size_t)recording->recorder->channels;
    if (count < 1 || (uint64_t)count > size || (size_t)count % channels != 0) {
        return call_misuse(call, "the count must be from %zu to %zu, and the same for each channel", channels, size);
    }
    if (recording->is_reading) {
        return call_misuse(call, "another task reads from this recording already");
    }
    RecordJob *job = job_create(call, sizeof(*job), read_work);
    if (job != nullptr) {
        job->count            = (size_t)count;
        job->recording        = recording;
        job->job.finish       = finish_read;
        job->job.clean        = clean_read;
        recording->is_reading = true;
        recording->users++;
    }
    return job_start(call, job != nullptr ? &job->job : nullptr);
}

static CallStatus recording_lost(Call *call) {
    const Recording *recording = call->arguments[0].object;
    call->result               = value_integer((int64_t)recording->recorder->lost);
    return CALL_OK;
}

// ---- WAV files

static uint8_t *put(uint8_t *to, uint32_t value, int bytes) {
    for (int i = 0; i < bytes; i++) {
        *to++ = (uint8_t)(value >> (8 * i));
    }
    return to;
}

static void no_work(Job *) {}

static CallStatus audio_wav(Call *call) {
    constexpr size_t HEAD = 44;
    Format           format;
    BufferView       view;
    SDL_AudioSpec    spec;
    if (!read_format(call, &call->arguments[1], &format, 1) ||
        !read_samples(call, call->arguments[0].object, format, &view, &spec)) {
        return CALL_MISUSE;
    }
    uint32_t channels = (uint32_t)format.channels, rate = (uint32_t)format.rate, size = (uint32_t)view.count * 2;
    if (view.size > FILE_MOST) {
        return call_fail(call, "too_large", "create", "more than 64 MB at once");
    }
    Job *job = job_create(call, sizeof(*job), no_work); // For its block, which Lua takes over
    if (job != nullptr && job_grow(job, HEAD + size)) {
        uint8_t *to = (uint8_t *)job->block;
        memcpy(to, "RIFF", 4);
        to = put(to + 4, (uint32_t)(HEAD - 8 + size), 4);
        memcpy(to, "WAVEfmt ", 8);
        to = put(put(put(to + 8, 16, 4), 1, 2), channels, 2);
        to = put(put(put(put(to, rate, 4), rate * channels * 2, 4), channels * 2, 2), 16, 2);
        memcpy(to, "data", 4);
        to = put(to + 4, size, 4);
        for (size_t i = 0; i < view.count; i++) {
            const float *samples = view.data;
            if (view.kind == ELEMENT_I16) {
                to = put(to, (uint16_t)((const int16_t *)view.data)[i], 2);
            } else {
                float value = samples[i] > -1 ? samples[i] < 1 ? samples[i] : 1 : -1; // -1 also if it is no number
                to          = put(to, (uint16_t)(int16_t)(value * INT16_MAX), 2);
            }
        }
        job->result = job_take_block(job, HEAD + size);
    }
    return job_start(call, job);
}

static const Function FUNCTIONS[] = {
    { "load", audio_load, "path: string, options?: LoadOptions", "later Sound | error", nullptr,
      "Reads a WAV, MP3, AAC, FLAC or WMA file of at most 64 MB. It needs `fs.read` for files outside of the app." },
    { "sound", audio_sound, "samples: Buffer, options?: SampleFormat", "Sound | error", nullptr,
      "Makes a sound of samples from -1 to 1 in a buffer of f32, or of whole numbers in one of i16. With several "
      "channels they take turns: left, right, left, right." },
    { "stream", audio_stream, "options?: StreamOptions", "Stream | error", "audio.play",
      "Plays samples that a script makes while they are heard." },
    { "record", audio_record, "options?: SampleFormat", "later Recording | error", "audio.record",
      "Records with the microphone that is chosen in Windows. What nobody reads within 10 seconds is lost." },
    { "wav", audio_wav, "samples: Buffer, options?: SampleFormat", "later string | error", nullptr,
      "Makes the content of a WAV file, which `fs.write` can save." },
    { "set_volume", audio_set_volume, "volume: number", "", nullptr,
      "Sets how loud all sounds of this app are together, from 0 to 1." },

    { "Sound:play", sound_play, "options?: PlayOptions", "Voice | error", "audio.play",
      "Plays it once more, also while it plays already. At most 64 sounds play at once, 8 of them loaded with "
      "`stream`. It goes on when nobody keeps the voice." },
    { "Sound:seconds", sound_seconds, "", "number", nullptr, "Says how long it is." },

    { "Voice:set_volume", voice_volume, "volume: number, seconds?: number", "", nullptr,
      "Changes how loud it is, from 0 to 4, slowly if `seconds` says so. 1 leaves it as it is." },
    { "Voice:set_pan", voice_set_pan, "pan: number", "", nullptr, "Moves it from -1, left, to 1, right." },
    { "Voice:set_speed", voice_set_speed, "speed: number", "", nullptr,
      "Plays it faster and higher, or slower and lower: from 0.05 to 16." },
    { "Voice:pause", voice_pause, "", "", nullptr, "Holds it where it is." },
    { "Voice:resume", voice_resume, "", "", nullptr, "Goes on after `pause`." },
    { "Voice:stop", voice_end, "seconds?: number", "", nullptr, "Ends it, slowly if `seconds` says so." },
    { "Voice:wait", voice_wait, "", "later", nullptr, "Waits until it has ended." },
    { "Voice:is_playing", voice_is_playing, "", "boolean", nullptr,
      "Says whether it can be heard: false when it has ended, was stopped, or pauses." },
    { "Voice:position", voice_position, "", "number?", nullptr,
      "Says how many seconds of the sound have been played, also those of earlier rounds. nil when it has ended." },
    { "Voice:gaps", voice_gaps, "", "integer", nullptr,
      "Says how often a stream had nothing to play, because the script was too slow." },

    { "Stream:write", stream_write, "samples: Buffer", "later error", nullptr,
      "Adds samples, as for `audio.sound`, and waits while there is no room for them. It begins to play when it is "
      "half "
      "full." },
    { "Stream:finish", stream_finish, "", "later error", nullptr,
      "Waits until all has been played, and ends. `close` ends at once." },
    { "Stream:voice", stream_voice, "", "Voice | error", nullptr, "Gives its voice, for volume, pan and speed." },

    { "Recording:read", recording_read, "count: integer", "later Buffer | error", nullptr,
      "Waits for so many samples and gives them in a buffer of f32." },
    { "Recording:lost", recording_lost, "", "integer", nullptr,
      "Says how many samples were lost, because nobody read them in time." },
};

static const RecordType RECORDS[] = {
    { "LoadOptions", "stream?: boolean",
      "With `stream` it is decoded while it plays, which is right for music: a minute needs 1 MB instead of 23." },
    { "PlayOptions", "volume?: number, pan?: number, speed?: number, loop?: boolean",
      "As the functions of `Voice` say. With `loop` it starts again at its end." },
    { "SampleFormat", "rate?: integer, channels?: integer",
      "Samples for each second and channel, 48000 without it, and how many channels there are, 1 without it." },
    { "StreamOptions", "rate?: integer, channels?: integer, seconds?: number",
      "As in `SampleFormat`. `seconds` is how much is kept ahead, 0.25 without it: more survives longer turns, less "
      "is heard sooner." },
    {},
};

const Module AUDIO_MODULE = {
    .name           = "audio",
    .help           = "Plays sounds and music, plays what scripts make, and records.",
    .types          = (const ObjectType *const[]){ &SOUND, &VOICE, &STREAM, &RECORDING, nullptr },
    .uses           = (const ObjectType *const[]){ &BUFFER_TYPE, nullptr },
    .records        = RECORDS,
    .functions      = FUNCTIONS,
    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]),
};
