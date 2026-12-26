// Adds up what is to be heard. The main thread fills a voice and then changes only atomic values; mixer_render, on the
// thread of the sound device, does everything else. It takes no lock, allocates nothing and waits for nothing.
#ifndef LUNETTE_MIXER_H
#define LUNETTE_MIXER_H

#include "audio/ring.h"

#include <stdint.h>

constexpr int   VOICES_MAX = 64;
constexpr int   RATE       = 48'000; // Frames for each second. A frame has a sample for the left and one for the right
constexpr float SPEED_MIN = 0.05f, SPEED_MAX = 16;

typedef enum {
    VOICE_FREE,
    VOICE_TAKEN, // Does not play yet
    VOICE_PLAYS,
    VOICE_ENDED, // The main thread may free what it played
} VoiceState;

typedef struct {
    // Set by the main thread before it starts. Either `data` or `ring`
    const float *data; // Two for each frame
    size_t       frames;
    Ring        *ring;
    bool         loops;
    void        *ended; // An event of Windows, set at the end. nullptr: none
    void        *moved; // Set when the ring is at most half full

    // Any time, from the main thread
    _Atomic float    pan, speed;
    _Atomic uint64_t volume; // And how long the change takes: mixer_set_volume
    _Atomic float    fade;   // With `stop`: seconds
    atomic_bool      paused, stop;
    atomic_bool      complete; // Nothing more comes into the ring

    // For the main thread to read
    _Atomic VoiceState state;
    _Atomic uint64_t   played; // Frames of the sound, also of earlier rounds
    _Atomic uint32_t   gaps;   // How often the ring was empty

    // Only for mixer_render
    double   at;     // Frames
    uint64_t rounds; // Frames of all rounds before this one
    uint64_t volume_seen;
    float    gain, gain_step, gate, left, right;
    bool     is_dry, is_new;
} Voice;

typedef struct {
    Voice         voices[VOICES_MAX];
    _Atomic float volume;
    float         volume_now;
} Mixer;

void mixer_init(Mixer *mixer);
// A place that nobody uses, now taken and set to volume 1 and speed 1. nullptr if there is none
Voice *mixer_take(Mixer *mixer);
void   voice_start(Voice *voice);
void   voice_set_volume(Voice *voice, float volume, float seconds); // At once if it has not started
void   voice_stop(Voice *voice, float seconds);
// `out` gets 2 * frames
void mixer_render(Mixer *mixer, float *out, size_t frames);

#endif
