#include "audio/recorder.h"
#include "platform/sdl.h"

#include <windows.h>

static void SDLCALL take(void *user, SDL_AudioStream *stream, int, int) {
    Recorder *recorder = user;
    float     piece[1024];
    for (int size; (size = SDL_GetAudioStreamData(stream, piece, sizeof(piece))) > 0;) {
        size_t count = (size_t)size / sizeof(float), channels = (size_t)recorder->channels;
        size_t fits = SDL_min(ring_room(&recorder->ring), count);
        fits -= fits % channels;
        ring_write(&recorder->ring, piece, fits);
        atomic_fetch_add_explicit(&recorder->lost, count - fits, memory_order_relaxed);
    }
    SetEvent(recorder->moved);
}

Recorder *recorder_open(App *app, int rate, int channels, double seconds, Error *error) {
    SDL_AudioSpec spec     = { SDL_AUDIO_F32LE, channels, rate };
    size_t        size     = (size_t)(seconds * rate) * (size_t)channels;
    Recorder     *recorder = app_allocate(app, sizeof(*recorder));
    if (recorder == nullptr) {
        error_set(error, "no_memory", "record", "no memory for a recording");
        return nullptr;
    }
    *recorder = (Recorder){ .app      = app,
                            .ring     = { .data = app_allocate(app, size * sizeof(float)), .size = size },
                            .moved    = CreateEventW(nullptr, FALSE, FALSE, nullptr),
                            .rate     = rate,
                            .channels = channels };
    if (recorder->ring.data == nullptr || recorder->moved == nullptr) {
        recorder->ring.size = recorder->ring.data != nullptr ? size : 0;
        error_set(error, "no_memory", "record", "no memory for a recording");
    } else if (sdl_start(SDL_INIT_AUDIO)) {
        recorder->device = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &spec, take, recorder);
        if (recorder->device != nullptr && SDL_ResumeAudioStreamDevice(recorder->device)) {
            return recorder;
        }
        error_set(error, "failed", "record", "nothing can be recorded: %s", SDL_GetError());
        SDL_DestroyAudioStream(recorder->device);
        recorder->device = nullptr;
        sdl_stop(SDL_INIT_AUDIO);
    } else {
        error_set(error, "failed", "record", "nothing can be recorded: %s", SDL_GetError());
    }
    recorder_close(recorder);
    return nullptr;
}

void recorder_close(Recorder *recorder) {
    if (recorder->device != nullptr) {
        SDL_DestroyAudioStream(recorder->device); // Waits for `take`
        sdl_stop(SDL_INIT_AUDIO);
    }
    if (recorder->moved != nullptr) {
        CloseHandle(recorder->moved);
    }
    app_free(recorder->app, recorder->ring.data, recorder->ring.size * sizeof(float));
    app_free(recorder->app, recorder, sizeof(*recorder));
}
