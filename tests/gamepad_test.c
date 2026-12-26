// Gamepads that SDL pretends to have
#include "window_test.h"

#include <SDL3/SDL.h>

static SDL_Joystick *g_joystick;
static int           g_low;

static bool SDLCALL note_rumble(void *, Uint16 low, Uint16) {
    g_low = low;
    return true;
}

// SDL starts on another thread
static CallStatus test_is_ready(Call *call) {
    call->result = value_boolean(SDL_WasInit(SDL_INIT_GAMEPAD) != 0 && SDL_WasInit(SDL_INIT_JOYSTICK) != 0);
    return CALL_OK;
}

static CallStatus test_attach(Call *call) {
    SDL_VirtualJoystickDesc about;
    SDL_INIT_INTERFACE(&about);
    about.type        = SDL_JOYSTICK_TYPE_GAMEPAD;
    about.naxes       = SDL_GAMEPAD_AXIS_COUNT;
    about.nbuttons    = SDL_GAMEPAD_BUTTON_DPAD_RIGHT + 1;
    about.name        = "Pretended";
    about.Rumble      = note_rumble;
    SDL_JoystickID id = SDL_AttachVirtualJoystick(&about);
    g_joystick        = SDL_OpenJoystick(id);
    call->result      = value_integer(id);
    return g_joystick != nullptr ? CALL_OK : call_misuse(call, "no joystick: %s", SDL_GetError());
}

static CallStatus test_detach(Call *) {
    SDL_JoystickID id = SDL_GetJoystickID(g_joystick);
    SDL_CloseJoystick(g_joystick);
    SDL_DetachVirtualJoystick(id);
    return CALL_OK;
}

static CallStatus test_press(Call *call) {
    SDL_SetJoystickVirtualButton(g_joystick, (int)call->arguments[0].integer, call->arguments[1].boolean);
    return CALL_OK;
}

static CallStatus test_tilt(Call *call) {
    SDL_SetJoystickVirtualAxis(g_joystick, (int)call->arguments[0].integer, (Sint16)call->arguments[1].integer);
    return CALL_OK;
}

static CallStatus test_rumbling(Call *call) {
    call->result = value_integer(g_low);
    return CALL_OK;
}

static CallStatus test_has_gpu(Call *call) {
    call->result = value_boolean(GetModuleHandleW(L"d3d12.dll") != nullptr);
    return CALL_OK;
}

static const Function FUNCTIONS[] = {
    { "is_ready", test_is_ready, "", "boolean", nullptr, "." },
    { "attach", test_attach, "", "integer", nullptr, "." },
    { "detach", test_detach, "", "", nullptr, "." },
    { "press", test_press, "button: integer, down: boolean", "", nullptr, "." },
    { "tilt", test_tilt, "axis: integer, value: integer", "", nullptr, "." },
    { "rumbling", test_rumbling, "", "integer", nullptr, "." },
    { "has_gpu", test_has_gpu, "", "boolean", nullptr, "." },
    { "click", test_click, "text: string, x?: number, y?: number, count?: integer", "", nullptr, "." },
    { "right_click", test_right_click, "text: string", "", nullptr, "." },
    { "key", test_key, "key: string", "boolean", nullptr, "." },
    { "post_key", test_post_key, "key: string", "", nullptr, "." },
    { "type", test_type, "text: string", "", nullptr, "." },
    { "message", test_message, "message: integer, wparam: integer, lparam: integer", "", nullptr, "." },
};
static const Module TEST_MODULE = { .name           = "test",
                                    .functions      = FUNCTIONS,
                                    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]) };

// A window that has the keyboard, and a gamepad
#define READY                                                                                                          \
    "local function until_true(f) local t = time.now() while not f() do time.sleep(0)\n"                               \
    "if time.now() - t > 8 then error('it takes too long', 2) end end end\n"                                           \
    "local function has(id) for _, other in ipairs(gamepad.connected()) do if other == id then return true end end "   \
    "return false end gamepad.connected() until_true(test.is_ready)\n"                                                 \
    "local function down(button) return function() return gamepad.is_down(id, button) end end\n"                       \
    "local w = open { ui.label { text = 'a' } } test.message(7, 0, 0) wait() id = test.attach() "                      \
    "until_true(function() "                                                                                           \
    "return has(id) end)\n"
#define DONE "\ntest.detach() wait() w:close()"

static const Script SCRIPTS[] = {
    { "the app goes on while they are looked for",
      "local most, start = 0, time.now() while not test.is_ready() or time.now() - start < 0.2 do local t = time.now() "
      "gamepad.connected() most = math.max(most, time.now() - t) time.sleep(0) if t - start > 20 then error('never') "
      "end "
      "end assert(most < 0.05, most)",
      nullptr },
    { "one appears and goes while the app runs",
      READY "assert(gamepad.name(id)) test.detach() until_true(function() return not has(id) end) "
            "same(gamepad.name(id), nil) same(gamepad.is_down(id, 'south'), false) same(gamepad.axis(id, 'left_x'), 0) "
            "same(gamepad.rumble(id, 1, 1, 1), false) w:close()",
      nullptr },
    { "buttons",
      READY
      "same(gamepad.is_down(id, 'south'), false) test.press(0, true) test.press(14, true) until_true(down 'right') "
      "same(gamepad.is_down(id, 'south'), true) same(gamepad.is_down(id, 'east'), false) test.press(0, false) "
      "until_true(function() return not gamepad.is_down(id, 'south') end)" DONE,
      nullptr },
    { "all that is read in one turn is of the same moment",
      READY "same(gamepad.is_down(id, 'south'), false) test.press(0, true) same(gamepad.is_down(id, 'south'), false) "
            "until_true(down 'south')" DONE,
      nullptr },
    { "sticks, which rest in the middle",
      READY "same(gamepad.axis(id, 'left_x'), 0) test.tilt(0, 3277) test.tilt(1, -32768) test.tilt(3, 32767) "
            "until_true(function() return gamepad.axis(id, 'right_y') == 1 end) same(gamepad.axis(id, 'left_x'), 0) "
            "same(gamepad.axis(id, 'left_y'), -1) test.tilt(0, 5500) until_true(function() return gamepad.axis(id, "
            "'left_x') > 0 end) local x = gamepad.axis(id, 'left_x') assert(x < 0.03, x)" DONE,
      nullptr },
    { "triggers",
      READY
      "same(gamepad.axis(id, 'left_trigger'), 0) test.tilt(5, 0) test.tilt(4, 32767) until_true(function() return "
      "gamepad.axis(id, 'left_trigger') == 1 end) local r = gamepad.axis(id, 'right_trigger') assert(r > 0.4 and r "
      "< 0.6, r)" DONE,
      nullptr },
    { "nothing is pressed for a window without the keyboard",
      READY
      "test.press(0, true) test.tilt(0, 32767) until_true(down 'south') test.message(8, 0, 0) wait() "
      "same(gamepad.is_down(id, 'south'), false) same(gamepad.axis(id, 'left_x'), 0) same(gamepad.rumble(id, 1, 1, "
      "1), false) test.message(7, 0, 0) until_true(down 'south')" DONE,
      nullptr },
    { "it rumbles, and ends also if nobody reads any more",
      READY "same(gamepad.rumble(id, 1, 0.5, 0.2), true) until_true(function() return test.rumbling() == 65535 end) "
            "time.sleep(0.6) same(test.rumbling(), 0)" DONE,
      nullptr },
    { "a button that is none", "gamepad.is_down(1, 'a')", "there is no button 'a'" },
    { "an axis that is none", "gamepad.axis(1, 'x')", "there is no axis 'x'" },
    { "too strong", "gamepad.rumble(1, 2, 0, 1)", "from 0 to 1" },
    { "not a number", "gamepad.rumble(1, 0, 0 / 0, 1)", "from 0 to 1" },
    { "too long", "gamepad.rumble(1, 0, 0, 11)", "at most 10 seconds" },
    { "numbers that no gamepad has",
      "for _, id in ipairs { 0, -1, 1 << 32, math.maxinteger } do same(gamepad.name(id), "
      "nil) same(gamepad.is_down(id, 'south'), false) end",
      nullptr },
    { "the GPU is not needed", "same(test.has_gpu(), false)", nullptr },
};

int main(int argc, char **argv) {
    static const Module *const ALL[]   = { &ASYNC_MODULE, &GAMEPAD_MODULE, &TEST_MODULE, &TIME_MODULE, &UI_MODULE };
    static const Package       PACKAGE = { .name = "gamepad-test" };
    constexpr size_t           COUNT   = sizeof(SCRIPTS) / sizeof(SCRIPTS[0]);
    static Script              all[COUNT];
    Running                    running;
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (!leave_desktop()) {
        check(false, "a desktop that nobody sees", "Windows does not give one");
        return test_end();
    }
    CloseHandle(CreateThread(nullptr, 0, end_test, nullptr, 0, nullptr));
    add_prelude(SCRIPTS, all, COUNT);
    if (running_start_with(&running, &PACKAGE, ALL, 5)) {
        g_app = &running.app;
        for (size_t i = 0; i < COUNT; i++) {
            if (argc < 2 || strstr(all[i].what, argv[1]) != nullptr) {
                run_script(&running, &all[i]);
            }
        }
        if (argc < 2) {
            check_growth(&running,
                         "local w = ui.window({ title = 'x' }, {}) gamepad.connected() w:close() "
                         "collectgarbage()",
                         60, 120);
        }
        run_script(&running, &(Script){ "garbage is collected", "collectgarbage() collectgarbage()", nullptr });
        running_check(&running, nullptr, 0); // That no memory is left
    }
    running_stop(&running);
    for (size_t i = 0; i < COUNT; i++) {
        free((char *)all[i].code);
    }
    return test_end();
}
