// How controls look: colors that everyone can read, for any accent color, and how they get from one state to another
#include "pixels.h"

// ---- Colors

static void check_style(const Style *style, uint32_t accent, bool is_dark) {
    const uint32_t SURFACES[] = { style->background, style->field, style->control, style->hovered, style->pressed };
    char           what[100];
    float          text = 21, dim = 21, mark = 21, on = 21;
    for (int i = 0; i < 5; i++) {
        text = fminf(text, color_contrast(style->text, SURFACES[i]));
        dim  = i < 3 ? fminf(dim, color_contrast(style->dim, SURFACES[i])) : dim;
        mark = i < 3 ? fminf(mark, color_contrast(style->mark, SURFACES[i])) : mark;
        on   = i < 3 ? fminf(on, color_contrast(style->accent, SURFACES[i])) : on;
    }
    snprintf(what, sizeof(what), "#%06x %s: %.1f %.1f %.1f %.1f %.1f", accent & 0xFFFFFF, is_dark ? "dark" : "light",
             (double)text, (double)dim, (double)mark, (double)on,
             (double)color_contrast(style->accent, style->on_accent));
    if (text < 4.5f || dim < 4.5f || mark < 3 || on < 3 || color_contrast(style->accent, style->on_accent) < 4.5f) {
        check(false, "everyone can read it", what);
    }
}

// What is behind it can be black or white
static void check_frost(const Style *style, uint32_t accent) {
    const uint32_t BEHIND[] = { 0xFF000000, 0xFFFFFFFF };
    Style          frost = style_on_frost(*style, true), opaque = style_on_frost(*style, false);
    char           what[100];
    float          text = 21, dim = 21, mark = 21;
    for (int i = 0; i < 2; i++) {
        uint32_t seen = color_mix(BEHIND[i], frost.background | 0xFF000000, (float)(frost.background >> 24) / 255);
        text          = fminf(text, color_contrast(style->text, seen));
        dim           = fminf(dim, color_contrast(frost.dim, seen));
        mark          = fminf(mark, color_contrast(frost.mark, seen));
    }
    snprintf(what, sizeof(what), "#%06x %s: %.2f %.2f %.2f", accent & 0xFFFFFF, style->is_dark ? "dark" : "light",
             (double)text, (double)dim, (double)mark);
    if (text < 4.5f || dim < 4.5f || mark < 3 || opaque.background >> 24 != 255) {
        check(false, "everyone can read it on frost", what);
    }
}

static void check_colors(void) {
    static const uint32_t ACCENTS[] = { 0xFF0078D4, 0xFFFFFFFF, 0xFF000000, 0xFF808080, 0xFFFFFF00, 0xFFFFB900,
                                        0xFF00FF00, 0xFFFF0000, 0xFF0000FF, 0xFF107C10, 0xFFE3008C, 0xFF4C4A48 };
    int                   before    = g_failures;
    for (size_t i = 0; i < sizeof(ACCENTS) / sizeof(ACCENTS[0]); i++) {
        for (int is_dark = 0; is_dark < 2; is_dark++) {
            Style style = style_make(ACCENTS[i], ACCENTS[i], is_dark == 1);
            check_style(&style, ACCENTS[i], is_dark == 1);
            check_frost(&style, ACCENTS[i]);
        }
    }
    for (uint32_t i = 0; i < 4096; i += 7) {
        uint32_t accent = 0xFF000000 | (i >> 8) * 0x110000 | (i >> 4 & 15) * 0x1100 | (i & 15) * 0x11;
        Style    style  = style_make(accent, accent, i % 2 == 0);
        check_style(&style, accent, i % 2 == 0);
        check_frost(&style, accent);
    }
    check(g_failures == before, "texts and marks can be read with any accent color", "see above");
    Style light = style_make(0xFF3D89E5, 0xFF3D89E5, false), dark = style_make(0xFF3D89E5, 0xFF3D89E5, true);
    check(light.background == 0xFFF4F7FB && light.field == 0xFFE9EFF6 && dark.background == 0xFF191E24 &&
              dark.field == 0xFF13171B,
          "surfaces are those of AppDesign", "they are others");
    Style gray = style_make(0xFF808080, 0xFF808080, true);
    check((gray.background >> 16 & 255) == (gray.background & 255), "a gray accent color leaves surfaces gray",
          "it does not");
    check(color_mix(0xFF000000, 0xFFFF8040, 0) == 0xFF000000 && color_mix(0xFF000000, 0xFFFF8040, 1) == 0xFFFF8040 &&
              color_mix(0x00000000, 0xFFFFFFFF, 0.5f) == 0x80808080,
          "mixing colors", "it is wrong");
}

// ---- Motion

static void check_spring(void) {
    Spring coarse = { .target = 100, .rate = spring_rate(0.2f) }, fine = coarse;
    float  most = 0;
    for (int i = 0; i < 1000; i++) {
        spring_step(&fine, 0.0002f);
        most = fmaxf(most, fine.value);
    }
    spring_step(&coarse, 0.2f);
    check(fabsf(coarse.value - 99) < 0.1f && fabsf(fine.value - coarse.value) < 0.05f && most <= 100,
          "a spring arrives in time, in any number of steps", "it does not");
    float speed   = (spring_step(&coarse, 0), coarse.velocity);
    coarse.target = 0;
    spring_step(&coarse, 0.0001f);
    check(speed > 0 && fabsf(coarse.velocity - speed) < 0.5f * 100, "turning around keeps the speed", "it does not");
    check(motion_seconds(0) == 0.140f && fabsf(motion_seconds(-250) - 0.24f) < 0.005f &&
              fabsf(motion_seconds(600) - 0.30f) < 0.005f && motion_seconds(1e6f) == 0.400f,
          "ways take as long as in AppDesign", "they do not");
}

// Colors that nothing else has
static CallStatus test_look(Call *call) {
    Window *window      = newest(call);
    Style  *style       = &window->style;
    style->control      = 0xFF000000;
    style->hovered      = 0xFFFF0000;
    style->pressed      = 0xFF0000FF;
    style->accent       = 0xFF00FF00;
    style->field        = 0xFF102030;
    style->selection    = 0xFF00FF00;
    style->is_contrast  = call->arguments[0].boolean;
    window->ui->motion  = call->arguments[1].boolean ? 1 : -1;
    window->is_active   = true;
    window->shows_focus = false;
    window->focus       = nullptr;
    return CALL_OK;
}

// The pointer, at x and y from the corner of a control. Not by a message: Windows would say that it has left
static CallStatus test_point(Call *call) {
    Control *control = find(call, call->arguments[0].text);
    window_update(newest(call));
    if (control != nullptr) {
        window_mouse_move(newest(call), control->box.x + (float)call->arguments[1].number,
                          control->box.y + (float)call->arguments[2].number);
    } else {
        window_set_hot(newest(call), nullptr);
    }
    return CALL_OK;
}

static CallStatus test_press(Call *call) {
    Window *window  = newest(call);
    window->dragged = call->arguments[0].boolean ? window->hot : nullptr;
    window->drag    = call->arguments[0].boolean ? DRAG_PRESS : DRAG_NONE;
    return CALL_OK;
}

// A frame that comes this many seconds after the one before
static CallStatus test_draw(Call *call) {
    Window       *window = newest(call);
    LARGE_INTEGER now, frequency;
    window_update(window);
    if (window->surface == nullptr) {
        window->surface = surface_create(window->ui->renderer, window->handle, 400, 300, window->dpi, false);
    }
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    window->drawn_at = now.QuadPart - (LONGLONG)(call->arguments[0].number * (double)frequency.QuadPart);
    call->result     = value_boolean(window_draw(window) && window->is_moving);
    return CALL_OK;
}

// From the corner of a control, as #rrggbb, of the last frame. Nothing moves on for that
static CallStatus test_pixel(Call *call) {
    static char text[16];
    Control    *control = find(call, call->arguments[0].text);
    Window     *window  = newest(call);
    if (control == nullptr) {
        return call_misuse(call, "it is not there");
    }
    float         scale     = window->dpi / 96;
    Motion        motion    = control->motion;
    bool          is_moving = window->is_moving;
    LARGE_INTEGER now;
    for (int i = 0; i < 2; i++) { // Only the frame before the last one can be read
        QueryPerformanceCounter(&now);
        window->drawn_at      = now.QuadPart;
        window->is_moving     = true;
        control->motion       = motion;
        control->motion.frame = window->frame;
        window_draw(window);
    }
    RECT client;
    GetClientRect(window->handle, &client);
    g_width  = (uint32_t)client.right;
    g_height = (uint32_t)client.bottom;
    free(g_pixels);
    g_pixels = calloc((size_t)g_width * g_height + 1, 4);
    if (g_pixels == nullptr || !surface_read(window->surface, g_width, g_height, g_pixels)) {
        return call_misuse(call, "there are no pixels");
    }
    control->motion       = motion;
    control->motion.frame = window->frame;
    window->is_moving     = is_moving;
    const uint8_t *pixel  = pixel_at((int)lroundf((control->box.x + (float)call->arguments[1].number) * scale),
                                     (int)lroundf((control->box.y + (float)call->arguments[2].number) * scale));
    snprintf(text, sizeof(text), "#%02x%02x%02x", pixel[0], pixel[1], pixel[2]);
    call->result = value_text(text_of(text));
    return CALL_OK;
}

static CallStatus test_knob(Call *call) {
    const Control *control = find(call, call->arguments[0].text);
    call->result           = value_number(control != nullptr ? (double)control->motion.knob.value : -1);
    return CALL_OK;
}

// Colors that nothing else has for a window of frost, whatever Windows can do here
static CallStatus test_frost(Call *call) {
    Window *window            = newest(call);
    Style   style             = window->ui->style;
    style.frost               = 0xFF0000FF;
    style.pastel              = 0xFF203040;
    style.text                = 0xFFFFFFFF;
    style.is_contrast         = false;
    window->style             = style_on_frost(style, call->arguments[0].boolean);
    window->ui->motion        = call->arguments[1].boolean ? 1 : -1;
    window->style.is_contrast = call->arguments[2].boolean;
    return CALL_OK;
}

// Of the last pixel that was read from here
static CallStatus test_alpha(Call *call) {
    call->result = value_integer(pixel_at((int)call->arguments[0].integer, (int)call->arguments[1].integer)[3]);
    return CALL_OK;
}

static const Function FUNCTIONS[] = {
    { "frost", test_frost, "clear: boolean, motion: boolean, contrast: boolean", "", nullptr, "." },
    { "alpha", test_alpha, "x: integer, y: integer", "integer", nullptr, "." },
    { "look", test_look, "contrast: boolean, motion: boolean", "", nullptr, "." },
    { "point", test_point, "text: string, x: number, y: number", "", nullptr, "." },
    { "press", test_press, "on: boolean", "", nullptr, "." },
    { "draw", test_draw, "seconds: number", "boolean", nullptr, "." },
    { "pixel", test_pixel, "text: string, x: number, y: number", "string", nullptr, "." },
    { "knob", test_knob, "text: string", "number", nullptr, "." },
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

#define RED "local function red(name, x, y) return tonumber(test.pixel(name, x, y):sub(2, 3), 16) end\n"

static const Script SCRIPTS[] = {
    { "hover fades in and out, and then nothing is drawn any more",
      RED "local w = open { ui.button { text = 'a' } } test.look(false, true) test.draw(0) assert(not test.draw(1)) "
          "same(red('a', 8, "
          "8), 0)\n"
          "test.point('a', 8, 8) assert(test.draw(5)) local first = red('a', 8, 8) assert(first > 10 and first < 80, "
          "first)\n"
          "assert(test.draw(0.04)) local second = red('a', 8, 8) assert(second > first and second < 200, second)\n"
          "assert(not test.draw(0.2)) same(red('a', 8, 8), 255) assert(not test.draw(1)) test.point('', 0, 0)\n"
          "assert(test.draw(1)) assert(test.draw(0.03)) local back = red('a', 8, 8) assert(back > 100 and back < 200, "
          "back) assert(not test.draw(0.2)) same(red('a', 8, 8), 0) w:close()",
      nullptr },
    { "turned around midway, it goes on from there",
      RED "local w = open { ui.button { text = 'a' } } test.look(false, true) test.draw(0) test.point('a', 8, 8) "
          "test.draw(1) test.draw(0.05)\n"
          "local up = red('a', 8, 8) test.point('', 0, 0) test.draw(0.01) local down = red('a', 8, 8) assert(down < up "
          "and down > up - 50, up .. ' ' .. down) w:close()",
      nullptr },
    { "pressing is more than hovering",
      "local w = open { ui.button { text = 'a' } } test.look(false, true) test.draw(0) test.point('a', 8, 8) "
      "test.draw(0) test.draw(1) test.press(true)\n"
      "assert(test.draw(0)) assert(not test.draw(1)) same(test.pixel('a', 8, 8), '#0000ff') test.press(false) "
      "test.draw(1) test.draw(1) same(test.pixel('a', 8, 8), '#ff0000') w:close()",
      nullptr },
    { "without animations everything changes at once",
      "local s = ui.switch { text = 's' } local w = open { ui.button { text = 'a' }, s } test.look(false, false) "
      "test.draw(0) test.point('a', 8, 8) assert(not test.draw(0))\n"
      "same(test.pixel('a', 8, 8), '#ff0000') s:set_on(true) assert(not test.draw(0)) same(test.knob 's', 1.0) "
      "w:close()",
      nullptr },
    { "the knob of a switch moves, never too far, and turns around",
      "local s = ui.switch { text = 's' } local w = open { s } test.look(false, true) test.draw(0) test.draw(1) "
      "same(test.knob 's', "
      "0.0) s:set_on(true) test.draw(1)\n"
      "local last = 0 for i = 1, 3 do test.draw(0.02) local now = test.knob 's' assert(now > last and now <= 1, now) "
      "last = now end\n"
      "s:set_on(false) test.draw(0.005) assert(test.knob 's' < 1) for i = 1, 40 do test.draw(0.016) assert(test.knob "
      "'s' >= 0) end same(test.knob 's', 0.0) assert(not test.draw(0)) w:close()",
      nullptr },
    { "what appears is there at once",
      "local s = ui.switch { text = 's', on = true, hidden = true } local w = open { ui.label { text = 'a' }, s } "
      "test.look(false, true) test.draw(0) s:set_hidden(false) assert(not test.draw(0)) same(test.knob 's', 1.0)\n"
      "s:set_hidden(true) test.draw(0) s:set_on(false) s:set_hidden(false) assert(not test.draw(0)) same(test.knob "
      "'s', 0.0) w:close()",
      nullptr },
    { "what is on from the start is there at once, and nothing moves",
      "for _, motion in ipairs { true, false } do local w = open { ui.label { text = 'a' }, ui.switch { text = 's', on "
      "= true }, ui.check { text = 'c', on = true } }\n"
      "same(test.knob 's', 1.0) test.look(false, motion) test.draw(0) test.draw(1) assert(not test.draw(0)) "
      "same(test.knob 's', 1.0) "
      "same(test.pixel('c', 3, 16), '#00ff00') w:close() end",
      nullptr },
    { "nothing is drawn again for what looks the same",
      "local w = open { ui.label { text = 'a' }, ui.input { text = '' }, ui.progress { value = 0.5 } } "
      "test.look(false, true) test.draw(0) test.draw(1)\n"
      "for _, name in ipairs { 'a', '#10', '#9' } do test.point(name, 5, 5) assert(not test.draw(0), name) "
      "test.point('', 0, 0) assert(not test.draw(0), name) end w:close()",
      nullptr },
    { "disabled controls take no part",
      "local b = ui.button { text = 'a' } local w = open { b } test.look(false, true) test.draw(0) test.point('a', 8, "
      "8) test.draw(0) test.draw(1) b:set_disabled(true) assert(not test.draw(0)) same(test.pixel('a', 8, 8), "
      "'#000000') w:close()",
      nullptr },
    { "the row at the pointer, and the selected one",
      "local l = ui.list { label = 'l', items = { 'a', 'b', 'c' }, selected = 1 } local w = open { l } "
      "test.look(false, "
      "false) test.draw(0)\n"
      "same(test.pixel('l', 100, 37), '#00ff00') local rest = test.pixel('l', 100, 65) same(rest, '#102030') "
      "test.point('l', 100, 65) test.draw(0) assert(test.pixel('l', 100, 65) ~= rest)\n"
      "same(test.pixel('l', 100, 93), rest) test.point('l', 100, 93) test.draw(0) same(test.pixel('l', 100, 65), rest) "
      "assert(test.pixel('l', 100, 93) ~= rest) test.point('', 0, 0) test.draw(0) same(test.pixel('l', 100, 93), rest) "
      "w:close()",
      nullptr },
    { "a field is deeper, a button is not",
      "local w = open { ui.input { text = '' }, ui.button { text = 'a' } } test.look(false, false) test.draw(0) "
      "same(test.pixel('#10', 100, 5), '#102030') same(test.pixel('a', 8, 8), '#000000') w:close()",
      nullptr },
    { "a button that is on has the accent color, and fades to it",
      "local b = ui.button { label = 'b', on = false } local w = open { b } test.look(false, true) test.draw(0) "
      "test.draw(1) same(test.pixel('#4', 8, 8), '#000000') b:set_on(true)\n"
      "assert(test.draw(0.04)) local midway = tonumber(test.pixel('#4', 8, 8):sub(4, 5), 16) assert(midway > 20 and "
      "midway < 235, midway) for _ = 1, 3 do test.draw(1) end same(test.pixel('#4', 8, 8), '#00ff00')\n"
      "b:set_disabled(true) test.draw(0) same(test.pixel('#4', 8, 8), '#000000') w:close()",
      nullptr },
    { "frost lets a little through, and content on it nothing",
      "local w = open({ ui.space(40), ui.column({ ui.label { text = 'a' } }, { material = 'pastel', padding = 16 }), "
      "ui.space(40) }, { frame = false, material = 'frost', width = 200, padding = 0 })\n"
      "for _, clear in ipairs { true, false } do test.frost(clear, false, false) test.draw(0) "
      "same(test.pixel('#0', 100, 20), clear and '#0000eb' or '#0000ff')\n"
      "same(test.pixel('a', 100, 5), '#203040') local s = w:place()[3] // 200 same(test.alpha(100 * s, 20 * s), clear "
      "and 235 or 255) same(test.alpha(100 * s, 60 * s), 255)\n"
      "assert(test.pixel('#0', 100, 0) ~= test.pixel('#0', 100, 5), 'no edge') end w:close()",
      nullptr },
    { "a window that waits for an answer steps back",
      "local w = open({ ui.column({ ui.label { text = 'a' } }, { material = 'pastel', padding = 40 }) }, { frame = "
      "false, material = 'frost', width = 200, padding = 0 })\n"
      "test.frost(true, true, false) test.draw(0) test.draw(1) same(test.pixel('a', 80, 5), '#203040') "
      "test.message(0x0A, 0, 0) wait() assert(test.draw(0.04)) test.draw(1) assert(not test.draw(1))\n"
      "same(test.pixel('a', 80, 5), '#0d13b3') test.message(0x0A, 1, 0) wait() test.draw(1) assert(not test.draw(1)) "
      "same(test.pixel('a', 80, 5), '#203040')\n"
      "test.frost(false, false, true) test.message(0x0A, 0, 0) wait() test.draw(0) same(test.pixel('a', 80, 5), "
      "'#203040') w:close()",
      nullptr },
    { "a contrast theme has no half colors",
      "local w = open { ui.button { text = 'a' }, ui.list { label = 'l', items = { 'a', 'b' } } } test.look(true, "
      "false) test.draw(0) test.point('l', 100, 37) test.draw(0) same(test.pixel('l', 100, 37), '#102030') w:close()",
      nullptr },
};

// With an argument, only the scripts that have it in their name
int main(int argc, char **argv) {
    static const Package       PACKAGE = { .name = "look-test" };
    static const Module *const ALL[]   = { &ASYNC_MODULE, &TEST_MODULE, &TIME_MODULE, &UI_MODULE };
    static const char          CODE[] =
        "local s = ui.switch { text = 's' } local w = assert(ui.window({ title = 'x' }, { s, ui.list { items = { 'a' } "
        "} }))\n"
        "test.look(false, true) test.draw(0) s:set_on(true) test.draw(0.01) w:close() collectgarbage()";
    constexpr size_t COUNT = sizeof(SCRIPTS) / sizeof(SCRIPTS[0]);
    static Script    all[COUNT];
    Running          running;
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (!leave_desktop()) {
        check(false, "a desktop that nobody sees", "Windows does not give one");
        return test_end();
    }
    CloseHandle(CreateThread(nullptr, 0, end_test, nullptr, 0, nullptr));
    check_colors();
    check_spring();
    add_prelude(SCRIPTS, all, COUNT);
    if (running_start_with(&running, &PACKAGE, ALL, 4)) {
        g_app = &running.app;
        for (size_t i = 0; i < COUNT; i++) {
            if (argc < 2 || strstr(all[i].what, argv[1]) != nullptr) {
                run_script(&running, &all[i]);
            }
        }
        if (argc < 2) {
            check_growth(&running, CODE, 200, 400);
        }
        run_script(&running, &(Script){ "garbage is collected", "collectgarbage() collectgarbage()", nullptr });
        running_check(&running, nullptr, 0); // That no memory is left
    }
    running_stop(&running);
    free(g_pixels);
    for (size_t i = 0; i < COUNT; i++) {
        free((char *)all[i].code);
    }
    return test_end();
}
