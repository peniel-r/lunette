// Gamepads, as SDL knows them. It looks for new ones for a tenth of a second and more, each time that a device is
// plugged in, so it has a thread of its own. The other functions are for the main thread.
#ifndef LUNETTE_GAMEPADS_H
#define LUNETTE_GAMEPADS_H

#include <stdint.h>

constexpr int GAMEPADS_MAX     = 16;
constexpr int GAMEPAD_AXES_MAX = 6;

typedef struct {
    uint32_t id; // Until it is disconnected
    char     name[128];
    uint32_t buttons;                // A bit for each SDL_GamepadButton
    float    axes[GAMEPAD_AXES_MAX]; // As in SDL_GamepadAxis, -1 to 1
    bool     can_rumble;
} GamepadState;

typedef struct Gamepads Gamepads;

Gamepads *gamepads_start(void); // nullptr if Windows gives no thread. At first there are none
void      gamepads_stop(Gamepads *gamepads);
// How they are now, or while it looks for new ones, how they were before. Returns how many there are
int  gamepads_read(Gamepads *gamepads, GamepadState states[static GAMEPADS_MAX]);
void gamepads_rumble(Gamepads *gamepads, uint32_t id, float low, float high, uint32_t milliseconds);

#endif
