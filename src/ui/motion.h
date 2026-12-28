// How things move, as in AppDesign (V1 to V4): what has a place gets a spring, what has a color a fade
#ifndef LUNETTE_MOTION_H
#define LUNETTE_MOTION_H

#include <math.h>

// Critically damped: it never goes too far. For another target midway only change `target`, and it goes on from where
// it is, as fast as it was
typedef struct {
    float value, velocity, target;
    float rate; // From spring_rate
} Spring;

static inline float spring_rate(float seconds) {
    constexpr float NEARLY_THERE = 6.6384f; // rate * time until 99% of the way is done
    return NEARLY_THERE / seconds;
}

// Exact for any time
static inline void spring_step(Spring *spring, float seconds) {
    float away       = spring->value - spring->target;
    float push       = spring->velocity + spring->rate * away;
    float decay      = expf(-spring->rate * seconds);
    spring->value    = spring->target + (away + push * seconds) * decay;
    spring->velocity = (spring->velocity - spring->rate * push * seconds) * decay;
}

// For a distance in device-independent pixels
static inline float motion_seconds(float distance) {
    return fmaxf(0.120f, fminf(0.400f, 0.090f + 0.007f * sqrtf(fabsf(distance))));
}

// One step of a fade between 0 and 1
static inline float fade_step(float now, bool is_on, float seconds) {
    constexpr float WHOLE = 0.12f;
    return is_on ? fminf(1, now + seconds / WHOLE) : fmaxf(0, now - seconds / WHOLE);
}

#endif
