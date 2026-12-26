// Gamepads. They are looked for with the first call, so an app that wants none pays nothing
#include "modules/modules.h"
#include "platform/gamepads.h"
#include "ui/ui.h"

#include <SDL3/SDL_gamepad.h>
#include <math.h>

constexpr double DEAD_ZONE  = 0.15; // Sticks do not rest exactly in the middle
constexpr double RUMBLE_MAX = 10;   // Seconds

// What all calls in one turn see
typedef struct {
    Gamepads    *gamepads;
    uint64_t     turn;
    GamepadState states[GAMEPADS_MAX];
    int          count;
} Reading;

static const char *const BUTTONS[] = {
    [SDL_GAMEPAD_BUTTON_SOUTH]          = "south",
    [SDL_GAMEPAD_BUTTON_EAST]           = "east",
    [SDL_GAMEPAD_BUTTON_WEST]           = "west",
    [SDL_GAMEPAD_BUTTON_NORTH]          = "north",
    [SDL_GAMEPAD_BUTTON_BACK]           = "back",
    [SDL_GAMEPAD_BUTTON_GUIDE]          = "guide",
    [SDL_GAMEPAD_BUTTON_START]          = "start",
    [SDL_GAMEPAD_BUTTON_LEFT_STICK]     = "left_stick",
    [SDL_GAMEPAD_BUTTON_RIGHT_STICK]    = "right_stick",
    [SDL_GAMEPAD_BUTTON_LEFT_SHOULDER]  = "left_shoulder",
    [SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER] = "right_shoulder",
    [SDL_GAMEPAD_BUTTON_DPAD_UP]        = "up",
    [SDL_GAMEPAD_BUTTON_DPAD_DOWN]      = "down",
    [SDL_GAMEPAD_BUTTON_DPAD_LEFT]      = "left",
    [SDL_GAMEPAD_BUTTON_DPAD_RIGHT]     = "right",
};
static const char *const AXES[] = {
    [SDL_GAMEPAD_AXIS_LEFTX]         = "left_x",
    [SDL_GAMEPAD_AXIS_LEFTY]         = "left_y",
    [SDL_GAMEPAD_AXIS_RIGHTX]        = "right_x",
    [SDL_GAMEPAD_AXIS_RIGHTY]        = "right_y",
    [SDL_GAMEPAD_AXIS_LEFT_TRIGGER]  = "left_trigger",
    [SDL_GAMEPAD_AXIS_RIGHT_TRIGGER] = "right_trigger",
};

// ---- State

static void destroy(void *state) {
    Reading *reading = state;
    gamepads_stop(reading->gamepads);
}

// nullptr without memory
static Reading *read_all(App *app) {
    static const StateType READING = { sizeof(Reading), destroy };
    Reading               *reading = app_state(app, &READING);
    if (reading == nullptr) {
        return nullptr;
    }
    if (reading->gamepads == nullptr) {
        reading->gamepads = gamepads_start();
    } else if (reading->turn == app->turn) {
        return reading;
    }
    reading->turn  = app->turn;
    reading->count = reading->gamepads != nullptr ? gamepads_read(reading->gamepads, reading->states) : 0;
    return reading;
}

static bool is_active(App *app) {
    const Ui *ui = ui_of(app);
    for (const Window *window = ui != nullptr ? ui->first : nullptr; window != nullptr; window = window->next) {
        if (window->is_active) {
            return true;
        }
    }
    return false;
}

static const GamepadState *find(App *app, int64_t id) {
    const Reading *reading = read_all(app);
    for (int i = 0; reading != nullptr && i < reading->count; i++) {
        if (reading->states[i].id == id) {
            return &reading->states[i];
        }
    }
    return nullptr;
}

static int find_name(Text name, const char *const *names, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (text_equals(name, names[i])) {
            return (int)i;
        }
    }
    return -1;
}

// ---- What scripts call

static CallStatus gamepad_connected(Call *call) {
    const Reading *reading = read_all(call->app);
    size_t         count   = reading != nullptr ? (size_t)reading->count : 0;
    Value         *ids     = arena_push(&call->app->call, (count + 1) * sizeof(Value), alignof(Value));
    if (reading == nullptr || ids == nullptr) {
        return call_misuse(call, "no memory for the result");
    }
    for (size_t i = 0; i < count; i++) {
        ids[i] = value_integer(reading->states[i].id);
    }
    call->result = value_list(VALUE_LIST, ids, count);
    return CALL_OK;
}

static CallStatus gamepad_name(Call *call) {
    const GamepadState *state = find(call->app, call->arguments[0].integer);
    if (state != nullptr) {
        call->result = value_text(text_of(state->name));
    }
    return CALL_OK;
}

static CallStatus gamepad_is_down(Call *call) {
    Text name   = call->arguments[1].text;
    int  button = find_name(name, BUTTONS, sizeof(BUTTONS) / sizeof(BUTTONS[0]));
    if (button < 0) {
        return call_misuse(call, "there is no button '%.*s'", (int)name.length, name.data);
    }
    const GamepadState *state = find(call->app, call->arguments[0].integer);
    call->result = value_boolean(state != nullptr && is_active(call->app) && (state->buttons >> button & 1) != 0);
    return CALL_OK;
}

static CallStatus gamepad_axis(Call *call) {
    Text name = call->arguments[1].text;
    int  axis = find_name(name, AXES, sizeof(AXES) / sizeof(AXES[0]));
    if (axis < 0) {
        return call_misuse(call, "there is no axis '%.*s'", (int)name.length, name.data);
    }
    const GamepadState *state = find(call->app, call->arguments[0].integer);
    double              value = state != nullptr && is_active(call->app) ? (double)state->axes[axis] : 0;
    if (axis < SDL_GAMEPAD_AXIS_LEFT_TRIGGER) {
        double size = (fabs(value) - DEAD_ZONE) / (1 - DEAD_ZONE);
        value       = size > 0 ? copysign(size, value) : 0;
    }
    call->result = value_number(value);
    return CALL_OK;
}

static CallStatus gamepad_rumble(Call *call) {
    double low = call->arguments[1].number, high = call->arguments[2].number, seconds = call->arguments[3].number;
    if (!(low >= 0 && low <= 1 && high >= 0 && high <= 1)) {
        return call_misuse(call, "the strength must be from 0 to 1");
    }
    if (!(seconds >= 0 && seconds <= RUMBLE_MAX)) {
        return call_misuse(call, "it can rumble for at most %.0f seconds", RUMBLE_MAX);
    }
    const GamepadState *state = find(call->app, call->arguments[0].integer);
    bool                ok    = state != nullptr && state->can_rumble && is_active(call->app);
    if (ok) {
        gamepads_rumble(read_all(call->app)->gamepads, state->id, (float)low, (float)high, (uint32_t)(seconds * 1000));
    }
    call->result = value_boolean(ok);
    return CALL_OK;
}

static const Function FUNCTIONS[] = {
    { "connected", gamepad_connected, "", "integer[]", nullptr,
      "The numbers of all gamepads. Each keeps its number until it is disconnected. The first call starts to look for "
      "them, so they appear up to a second later." },
    { "name", gamepad_name, "id: integer", "string?", nullptr, "nil when it is gone." },
    { "is_down", gamepad_is_down, "id: integer, button: string", "boolean", nullptr,
      "`button` is `south`, `east`, `west` or `north`, by its place, `up`, `down`, `left` or `right`, `start`, `back`, "
      "`guide`, `left_shoulder`, `right_shoulder`, `left_stick` or `right_stick`." },
    { "axis", gamepad_axis, "id: integer, axis: string", "number", nullptr,
      "`left_x`, `left_y`, `right_x` and `right_y` go from -1 to 1, to the right and down, and are 0 near the middle. "
      "`left_trigger` and `right_trigger` go from 0 to 1." },
    { "rumble", gamepad_rumble, "id: integer, low: number, high: number, seconds: number", "boolean", nullptr,
      "Shakes it with the slow and the fast motor, each from 0 to 1, for at most 10 seconds. Another call replaces the "
      "one before. false if it cannot." },
};

const Module GAMEPAD_MODULE = {
    .name      = "gamepad",
    .help      = "Gamepads. All calls in one turn of a task see the same moment, so read them where a frame is drawn. "
                 "Nothing is pressed while no window of the app has the keyboard, and on a gamepad that is gone.",
    .functions = FUNCTIONS,
    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]),
};
