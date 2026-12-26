#include "platform/gamepads.h"
#include "platform/sdl.h"

#include <stdlib.h>
#include <windows.h>

constexpr DWORD ANSWER_MS = 2;  // It takes some microseconds, except while it looks for new ones
constexpr DWORD RUMBLE_MS = 30; // SDL ends a rumble only when it is called again

typedef struct {
    uint32_t id, milliseconds;
    Uint16   low, high;
} Rumble;

struct Gamepads {
    HANDLE             thread;
    SRWLOCK            lock;
    CONDITION_VARIABLE changed;

    // Under the lock
    uint64_t     asked, answered;
    bool         is_ready, is_stopping, has_rumble;
    Rumble       rumble;
    GamepadState states[GAMEPADS_MAX];
    int          count;

    // Only for the thread
    SDL_Gamepad *open[GAMEPADS_MAX];
    int          open_count;
    ULONGLONG    rumble_end;
};

static_assert(GAMEPAD_AXES_MAX == SDL_GAMEPAD_AXIS_COUNT && SDL_GAMEPAD_BUTTON_COUNT <= 32);

// ---- On the thread

static void find_all(Gamepads *gamepads) {
    int count = 0;
    for (int i = 0; i < gamepads->open_count;) {
        if (SDL_GamepadConnected(gamepads->open[i])) {
            i++;
        } else {
            SDL_CloseGamepad(gamepads->open[i]);
            gamepads->open_count--;
            memmove(&gamepads->open[i], &gamepads->open[i + 1],
                    (size_t)(gamepads->open_count - i) * sizeof(gamepads->open[0]));
        }
    }
    SDL_JoystickID *ids = SDL_GetGamepads(&count);
    for (int i = 0; ids != nullptr && i < count && gamepads->open_count < GAMEPADS_MAX; i++) {
        SDL_Gamepad *gamepad = SDL_GetGamepadFromID(ids[i]) == nullptr ? SDL_OpenGamepad(ids[i]) : nullptr;
        if (gamepad != nullptr) {
            gamepads->open[gamepads->open_count++] = gamepad;
        }
    }
    SDL_free(ids);
}

static GamepadState read_one(SDL_Gamepad *gamepad) {
    const char  *name  = SDL_GetGamepadName(gamepad);
    GamepadState state = { .id         = SDL_GetGamepadID(gamepad),
                           .can_rumble = SDL_GetBooleanProperty(SDL_GetGamepadProperties(gamepad),
                                                                SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false) };
    SDL_utf8strlcpy(state.name, name != nullptr ? name : "Gamepad", sizeof(state.name));
    for (int i = 0; i < SDL_GAMEPAD_BUTTON_COUNT; i++) {
        state.buttons |= SDL_GetGamepadButton(gamepad, (SDL_GamepadButton)i) ? 1u << i : 0;
    }
    for (int i = 0; i < GAMEPAD_AXES_MAX; i++) {
        float value   = (float)SDL_GetGamepadAxis(gamepad, (SDL_GamepadAxis)i) / SDL_JOYSTICK_AXIS_MAX;
        state.axes[i] = value < -1 ? -1 : value;
    }
    return state;
}

static int update(Gamepads *gamepads, const Rumble *rumble, GamepadState *states) {
    SDL_UpdateGamepads();
    SDL_FlushEvents(SDL_EVENT_JOYSTICK_AXIS_MOTION, SDL_EVENT_GAMEPAD_STEAM_HANDLE_UPDATED); // Nobody reads them
    find_all(gamepads);
    for (int i = 0; i < gamepads->open_count; i++) {
        states[i] = read_one(gamepads->open[i]);
        if (rumble != nullptr && states[i].id == rumble->id) {
            ULONGLONG end = GetTickCount64() + rumble->milliseconds + RUMBLE_MS;
            SDL_RumbleGamepad(gamepads->open[i], rumble->low, rumble->high, rumble->milliseconds);
            gamepads->rumble_end = end > gamepads->rumble_end ? end : gamepads->rumble_end;
        }
    }
    return gamepads->open_count;
}

static void serve(Gamepads *gamepads) {
    GamepadState states[GAMEPADS_MAX];
    AcquireSRWLockExclusive(&gamepads->lock);
    while (!gamepads->is_stopping) {
        bool is_rumbling = GetTickCount64() < gamepads->rumble_end;
        if (gamepads->is_ready && gamepads->asked == gamepads->answered && !gamepads->has_rumble) {
            bool is_late =
                !SleepConditionVariableSRW(&gamepads->changed, &gamepads->lock, is_rumbling ? RUMBLE_MS : INFINITE, 0);
            if (!is_late || !is_rumbling) {
                continue; // Something has changed, or nothing at all
            }
        }
        uint64_t asked       = gamepads->asked;
        bool     has_rumble  = gamepads->has_rumble;
        Rumble   rumble      = gamepads->rumble;
        gamepads->has_rumble = false;
        ReleaseSRWLockExclusive(&gamepads->lock);
        int count = update(gamepads, has_rumble ? &rumble : nullptr, states);
        AcquireSRWLockExclusive(&gamepads->lock);
        memcpy(gamepads->states, states, (size_t)count * sizeof(states[0]));
        gamepads->count    = count;
        gamepads->answered = asked;
        gamepads->is_ready = true;
        WakeAllConditionVariable(&gamepads->changed);
    }
    ReleaseSRWLockExclusive(&gamepads->lock);
}

static DWORD WINAPI run(void *user) {
    Gamepads *gamepads = user;
    if (sdl_start(SDL_INIT_GAMEPAD)) {
        SDL_SetJoystickEventsEnabled(false);
        SDL_SetGamepadEventsEnabled(false);
        serve(gamepads);
        while (gamepads->open_count > 0) {
            SDL_CloseGamepad(gamepads->open[--gamepads->open_count]);
        }
        sdl_stop(SDL_INIT_GAMEPAD);
    }
    return 0;
}

// ---- On the main thread

Gamepads *gamepads_start(void) {
    Gamepads *gamepads = calloc(1, sizeof(*gamepads));
    if (gamepads == nullptr) {
        return nullptr;
    }
    InitializeSRWLock(&gamepads->lock);
    InitializeConditionVariable(&gamepads->changed);
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1"); // It knows nothing of our windows
    SDL_SetHint(SDL_HINT_JOYSTICK_THREAD, "1");                  // Nor do they tell it about new devices
    if (sdl_start(SDL_INIT_EVENTS)) {                            // Here, because of what SDL thinks of this thread
        gamepads->thread = CreateThread(nullptr, 0, run, gamepads, 0, nullptr);
        if (gamepads->thread != nullptr) {
            return gamepads;
        }
        sdl_stop(SDL_INIT_EVENTS);
    }
    free(gamepads);
    return nullptr;
}

void gamepads_stop(Gamepads *gamepads) {
    if (gamepads == nullptr) {
        return;
    }
    AcquireSRWLockExclusive(&gamepads->lock);
    gamepads->is_stopping = true;
    ReleaseSRWLockExclusive(&gamepads->lock);
    WakeAllConditionVariable(&gamepads->changed);
    WaitForSingleObject(gamepads->thread, INFINITE);
    CloseHandle(gamepads->thread);
    sdl_stop(SDL_INIT_EVENTS);
    free(gamepads);
}

int gamepads_read(Gamepads *gamepads, GamepadState states[static GAMEPADS_MAX]) {
    AcquireSRWLockExclusive(&gamepads->lock);
    bool     is_free = gamepads->is_ready && gamepads->asked == gamepads->answered; // Otherwise it looks for new ones
    uint64_t asked   = ++gamepads->asked;
    WakeAllConditionVariable(&gamepads->changed);
    while (is_free && gamepads->answered < asked) {
        is_free = SleepConditionVariableSRW(&gamepads->changed, &gamepads->lock, ANSWER_MS, 0);
    }
    int count = gamepads->count;
    memcpy(states, gamepads->states, (size_t)count * sizeof(states[0]));
    ReleaseSRWLockExclusive(&gamepads->lock);
    return count;
}

void gamepads_rumble(Gamepads *gamepads, uint32_t id, float low, float high, uint32_t milliseconds) {
    constexpr float STRENGTH_MAX = 0xFFFF;
    AcquireSRWLockExclusive(&gamepads->lock);
    gamepads->rumble     = (Rumble){ id, milliseconds, (Uint16)(low * STRENGTH_MAX), (Uint16)(high * STRENGTH_MAX) };
    gamepads->has_rumble = true;
    ReleaseSRWLockExclusive(&gamepads->lock);
    WakeAllConditionVariable(&gamepads->changed);
}
