// Records what a microphone hears, into a ring from which the app reads
#ifndef LUNETTE_RECORDER_H
#define LUNETTE_RECORDER_H

#include "audio/ring.h"
#include "kernel/app.h"

typedef struct {
    App             *app;
    void            *device; // SDL_AudioStream
    Ring             ring;
    void            *moved; // An event of Windows, set when more has come
    _Atomic uint64_t lost;  // Samples for which there was no room
    int              rate, channels;
} Recorder;

// Asks Windows for the microphone, which can take a while. On any thread. nullptr with an error
[[nodiscard]] Recorder *recorder_open(App *app, int rate, int channels, double seconds, Error *error);
void                    recorder_close(Recorder *recorder);

#endif
