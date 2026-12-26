#include "audio/mixer.h"

#include <math.h>
#include <windows.h>

constexpr float SMOOTH = 0.005f; // Seconds that every change takes at least. A jump would click

static uint64_t pack(float volume, float seconds) {
    uint32_t parts[2];
    memcpy(&parts[0], &volume, 4);
    memcpy(&parts[1], &seconds, 4);
    return (uint64_t)parts[1] << 32 | parts[0];
}

static void unpack(uint64_t both, float *volume, float *seconds) {
    uint32_t parts[] = { (uint32_t)both, (uint32_t)(both >> 32) };
    memcpy(volume, &parts[0], 4);
    memcpy(seconds, &parts[1], 4);
}

// ---- On the main thread

void mixer_init(Mixer *mixer) {
    memset(mixer, 0, sizeof(*mixer));
    mixer->volume     = 1;
    mixer->volume_now = 1;
}

Voice *mixer_take(Mixer *mixer) {
    for (int i = 0; i < VOICES_MAX; i++) {
        Voice *voice = &mixer->voices[i];
        if (atomic_load_explicit(&voice->state, memory_order_acquire) == VOICE_FREE) {
            memset(voice, 0, sizeof(*voice));
            voice->speed  = 1;
            voice->volume = pack(1, 0);
            voice->is_new = true;
            voice->state  = VOICE_TAKEN;
            return voice;
        }
    }
    return nullptr;
}

void voice_start(Voice *voice) {
    VoiceState taken = VOICE_TAKEN; // Two threads may start a stream
    atomic_compare_exchange_strong(&voice->state, &taken, VOICE_PLAYS);
}

void voice_set_volume(Voice *voice, float volume, float seconds) {
    voice->volume = pack(volume, seconds);
}

void voice_stop(Voice *voice, float seconds) {
    voice->fade = seconds;
    voice->stop = true;
}

// ---- On the thread of the device

static void end(Voice *voice) {
    void *event = voice->ended, *moved = voice->moved; // The main thread uses the voice again only after `ended`
    atomic_store_explicit(&voice->state, VOICE_ENDED, memory_order_release);
    if (moved != nullptr) { // Whoever fills the ring can stop
        SetEvent(moved);
    }
    if (event != nullptr) {
        SetEvent(event);
    }
}

static float approach(float value, float target, float step) {
    return value < target ? fminf(value + step, target) : fmaxf(value - step, target);
}

static void read_volume(Voice *voice, float *target) {
    uint64_t both = voice->volume;
    float    seconds;
    unpack(both, target, &seconds);
    if (voice->is_new) {
        voice->gain = *target;
    } else if (both != voice->volume_seen) {
        voice->gain_step = fabsf(*target - voice->gain) / (fmaxf(seconds, SMOOTH) * (float)RATE);
    }
    voice->volume_seen = both;
}

// How loud on each side. In the middle both are 1, so that a sound stays as it is
static void read_pan(const Voice *voice, float *left, float *right) {
    float pan = fminf(fmaxf(voice->pan, -1), 1);
    *left     = pan > 0 ? 1 - pan : 1;
    *right    = pan < 0 ? 1 + pan : 1;
}

// The curve through four samples, at `t` between the middle ones
static float curve(float a, float b, float c, float d, float t) {
    float slope = 0.5f * (c - a), second = a - 2.5f * b + 2 * c - 0.5f * d, third = 0.5f * (d - a) + 1.5f * (b - c);
    return ((third * t + second) * t + slope) * t + b;
}

// A frame of the sound, which is silent before and after it, or goes round
static const float *frame_of(const Voice *voice, int64_t index) {
    static const float SILENCE[2];
    int64_t            frames = (int64_t)voice->frames;
    if (index < 0 || index >= frames) {
        if (!voice->loops) {
            return SILENCE;
        }
        index = (index % frames + frames) % frames;
    }
    return voice->data + 2 * index;
}

typedef struct {
    float  target, left, right, gate_target, gate_step, speed;
    size_t filled; // Frames that the ring has
} Plan;

// Frames of the ring are given up as soon as they are played, but the curve needs the one before
static bool read_frame(Voice *voice, const Plan *plan, float frame[2]) {
    int64_t whole = (int64_t)voice->at;
    float   t     = (float)(voice->at - (double)whole);
    if (voice->ring != nullptr) {
        size_t index = (size_t)whole;
        if (index >= plan->filled) {
            return false;
        }
        for (int side = 0; side < 2; side++) {
            float around[4];
            for (int i = 0; i < 4 && t > 0; i++) {
                size_t place = index + (size_t)i > 0 ? index + (size_t)i - 1 : 0;
                around[i] =
                    ring_peek(voice->ring, 2 * (place < plan->filled ? place : plan->filled - 1) + (size_t)side);
            }
            frame[side] = t > 0 ? curve(around[0], around[1], around[2], around[3], t)
                                : ring_peek(voice->ring, 2 * index + (size_t)side);
        }
        return true;
    }
    if (whole >= (int64_t)voice->frames && !(voice->loops && voice->frames > 0)) {
        return false;
    }
    const float *b = frame_of(voice, whole);
    if (t > 0) {
        const float *a = frame_of(voice, whole > 0 || voice->rounds > 0 ? whole - 1 : 0);
        const float *c = frame_of(voice, whole + 1), *d = frame_of(voice, whole + 2);
        frame[0] = curve(a[0], b[0], c[0], d[0], t);
        frame[1] = curve(a[1], b[1], c[1], d[1], t);
    } else {
        frame[0] = b[0];
        frame[1] = b[1];
    }
    return true;
}

// Goes on, and gives up what was played
static void advance(Voice *voice, double by) {
    voice->at += by;
    if (voice->ring == nullptr && voice->loops && voice->at >= (double)voice->frames) {
        voice->at = fmod(voice->at, (double)voice->frames);
        voice->rounds += voice->frames;
    }
}

static void render_voice(Voice *voice, float *out, size_t frames) {
    Plan plan      = { .gate_target = voice->paused || voice->stop ? 0 : 1, .speed = voice->speed };
    plan.speed     = plan.speed >= SPEED_MIN ? fminf(plan.speed, SPEED_MAX) : SPEED_MIN; // Also if it is no number
    plan.gate_step = 1 / (fmaxf(voice->stop ? voice->fade : 0, SMOOTH) * (float)RATE);
    plan.filled    = voice->ring != nullptr ? ring_filled(voice->ring) / 2 : 0;
    read_volume(voice, &plan.target);
    read_pan(voice, &plan.left, &plan.right);
    if (voice->is_new) {
        voice->gate   = plan.gate_target;
        voice->left   = plan.left;
        voice->right  = plan.right;
        voice->is_new = false;
    }
    constexpr float PAN_STEP = 1 / (SMOOTH * RATE);
    bool            is_over  = false;
    size_t          i        = 0;
    for (; i < frames && !is_over; i++) {
        float frame[2];
        if (voice->gate == 0 && plan.gate_target == 0) {
            is_over = voice->stop;
            break;
        }
        if (!read_frame(voice, &plan, frame)) {
            is_over = voice->ring == nullptr || (voice->complete && ring_filled(voice->ring) / 2 == plan.filled);
            break;
        }
        voice->is_dry = false;
        out[2 * i] += frame[0] * voice->gain * voice->gate * voice->left;
        out[2 * i + 1] += frame[1] * voice->gain * voice->gate * voice->right;
        voice->gain  = approach(voice->gain, plan.target, voice->gain_step);
        voice->gate  = approach(voice->gate, plan.gate_target, plan.gate_step);
        voice->left  = approach(voice->left, plan.left, PAN_STEP);
        voice->right = approach(voice->right, plan.right, PAN_STEP);
        advance(voice, (double)plan.speed);
    }
    if (voice->ring != nullptr) {
        size_t done = (size_t)voice->at < plan.filled ? (size_t)voice->at : plan.filled;
        size_t keep = voice->at > (double)done && done > 0 ? 1 : 0; // Between two frames: the curve needs this one
        bool   dry  = i < frames && !is_over && voice->gate > 0 && !voice->complete;
        if (dry && !voice->is_dry && voice->played + done > 0) {
            atomic_fetch_add_explicit(&voice->gaps, 1, memory_order_relaxed);
        }
        voice->is_dry = voice->is_dry || dry;
        ring_drop(voice->ring, 2 * (done - keep));
        voice->at -= (double)(done - keep);
        atomic_fetch_add_explicit(&voice->played, done - keep, memory_order_relaxed);
        if (voice->moved != nullptr && ring_filled(voice->ring) <= voice->ring->size / 2) {
            SetEvent(voice->moved);
        }
    } else {
        voice->played = voice->rounds + (voice->at < (double)voice->frames ? (uint64_t)voice->at : voice->frames);
    }
    if (is_over) {
        end(voice);
    }
}

// Leaves quiet sound as it is, and bends what is louder, so that it never goes above 1. What is no number is silent
static float bend(float value) {
    constexpr float KNEE = 0.8f;
    float           size = fabsf(value);
    if (!(size < INFINITY)) {
        return 0;
    }
    return size <= KNEE ? value : copysignf(KNEE + (1 - KNEE) * tanhf((size - KNEE) / (1 - KNEE)), value);
}

void mixer_render(Mixer *mixer, float *out, size_t frames) {
    memset(out, 0, frames * 2 * sizeof(float));
    for (int i = 0; i < VOICES_MAX; i++) {
        if (atomic_load_explicit(&mixer->voices[i].state, memory_order_acquire) == VOICE_PLAYS) {
            render_voice(&mixer->voices[i], out, frames);
        }
    }
    for (size_t i = 0; i < frames; i++) {
        mixer->volume_now = approach(mixer->volume_now, mixer->volume, 1 / (SMOOTH * (float)RATE));
        out[2 * i]        = bend(out[2 * i] * mixer->volume_now);
        out[2 * i + 1]    = bend(out[2 * i + 1] * mixer->volume_now);
    }
}
