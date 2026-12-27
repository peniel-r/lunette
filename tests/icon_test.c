// Icons in windows, on a desktop that nobody sees: which pixels they color, and what files can do to them
#include "window_test.h"

static uint8_t *g_pixels; // Of the newest window, red, green, blue and alpha
static uint32_t g_width, g_height;

// Draws it twice, because what can be read is the frame before the last one. Not by way of Windows, which paints no
// window on a desktop that nobody sees
static bool read_window(Window *window) {
    RECT client = {};
    GetClientRect(window->handle, &client);
    g_width  = (uint32_t)client.right;
    g_height = (uint32_t)client.bottom;
    free(g_pixels);
    g_pixels = calloc((size_t)g_width * g_height + 1, 4);
    window_update(window);
    if (window->surface == nullptr) {
        window->surface = surface_create(window->ui->renderer, window->handle, g_width, g_height, window->dpi, false);
    }
    return g_pixels != nullptr && window->surface != nullptr && window_draw(window) && window_draw(window) &&
           surface_read(window->surface, g_width, g_height, g_pixels);
}

static const uint8_t *pixel_at(int x, int y) {
    static const uint8_t NONE[4] = {};
    return x < 0 || y < 0 || x >= (int)g_width || y >= (int)g_height ? NONE
                                                                     : g_pixels + ((size_t)y * g_width + (size_t)x) * 4;
}

// In pixels from the corner of a control
static CallStatus test_pixel(Call *call) {
    static char    text[16];
    const Control *control = find(call, call->arguments[0].text);
    if (control == nullptr || !read_window(control_window(control))) {
        return call_misuse(call, "there are no pixels");
    }
    float          scale = control_window(control)->dpi / 96;
    const uint8_t *pixel = pixel_at((int)lroundf(control->box.x * scale) + (int)call->arguments[1].integer,
                                    (int)lroundf(control->box.y * scale) + (int)call->arguments[2].integer);
    snprintf(text, sizeof(text), "#%02x%02x%02x", pixel[0], pixel[1], pixel[2]);
    call->result = value_text(text_of(text));
    return CALL_OK;
}

// How many pixels of a control have exactly this color
static CallStatus test_count(Call *call) {
    const Control *control = find(call, call->arguments[0].text);
    int64_t        count   = 0;
    unsigned       red, green, blue;
    if (control == nullptr || !read_window(control_window(control)) ||
        sscanf_s(call->arguments[1].text.data, "#%2x%2x%2x", &red, &green, &blue) != 3) {
        return call_misuse(call, "there are no pixels");
    }
    float scale = control_window(control)->dpi / 96;
    Box   box   = control->box;
    for (int y = (int)lroundf(box.y * scale); y < (int)lroundf((box.y + box.height) * scale); y++) {
        for (int x = (int)lroundf(box.x * scale); x < (int)lroundf((box.x + box.width) * scale); x++) {
            const uint8_t *pixel = pixel_at(x, y);
            count += pixel[0] == red && pixel[1] == green && pixel[2] == blue;
        }
    }
    call->result = value_integer(count);
    return CALL_OK;
}

// Colors that nothing else has, so that each says who has chosen it
static CallStatus test_look(Call *call) {
    Style *style       = &newest(call)->style;
    style->text        = 0xFF010203;
    style->disabled    = 0xFF040506;
    style->accent      = 0xFF070809;
    style->on_accent   = 0xFF0A0B0C;
    style->is_contrast = call->arguments[0].boolean;
    return CALL_OK;
}

static CallStatus test_scale(Call *call) {
    Window *window = newest(call);
    window->dpi    = (float)call->arguments[0].number * 96;
    surface_destroy(window->surface);
    window->surface = nullptr;
    window_redraw(window, true);
    return CALL_OK;
}

static CallStatus test_width(Call *call) {
    const Control *control = find(call, call->arguments[0].text);
    window_update(newest(call));
    call->result = value_number(control != nullptr ? control->box.width : -1);
    return CALL_OK;
}

// Another device, as Windows can ask for at any time
static CallStatus test_restyle(Call *call) {
    Ui *ui         = ui_of(call->app);
    ui->text_scale = -1;
    ui_restyle(ui);
    return CALL_OK;
}

static CallStatus test_focus(Call *call) {
    const Control *focus = newest(call)->focus;
    if (focus != nullptr) {
        call->result = value_text(wide_to_text(&call->app->call, focus->text.data, focus->text.length));
    }
    return CALL_OK;
}

// What a screen reader is told about the pictures in the window
static CallStatus test_pictures(Call *call) {
    AccessibleParts parts = {};
    char           *names = arena_push(&call->app->call, 1000, 1);
    size_t          used  = 0;
    if (names == nullptr || !arena_create(&parts.texts, 1 << 20)) {
        return call_misuse(call, "no memory");
    }
    window_update(newest(call));
    window_list_parts(newest(call)->handle, &parts);
    for (size_t i = 0; i < parts.count; i++) {
        if (parts.items[i].kind == PART_IMAGE) {
            used += (size_t)snprintf(names + used, 1000 - used, "%.*ls;", (int)parts.items[i].name.length,
                                     parts.items[i].name.data);
        }
    }
    free(parts.items);
    arena_destroy(&parts.texts);
    call->result = value_text((Text){ names, used });
    return CALL_OK;
}

static const Function FUNCTIONS[] = {
    { "pixel", test_pixel, "text: string, x: integer, y: integer", "string", nullptr, "." },
    { "count", test_count, "text: string, color: string", "integer", nullptr, "." },
    { "look", test_look, "contrast: boolean", "", nullptr, "." },
    { "scale", test_scale, "scale: number", "", nullptr, "." },
    { "width", test_width, "text: string", "number", nullptr, "." },
    { "restyle", test_restyle, "", "", nullptr, "." },
    { "focus", test_focus, "", "string?", nullptr, "." },
    { "pictures", test_pictures, "", "string", nullptr, "." },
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

// svg() is a file, load() reads one, and square() is one that covers all of it
#define LOAD                                                                                                           \
    "local function svg(inside, more) return '<svg xmlns=\"http://www.w3.org/2000/svg\" '\n"                           \
    ".. 'xmlns:xlink=\"http://www.w3.org/1999/xlink\" ' .. (more or 'viewBox=\"0 0 16 16\"') .. '>' .. inside .. "     \
    "'</svg>' end\n"                                                                                                   \
    "local function try(data) assert(fs.write(ROOT .. 'in/x.svg', data)) return ui.load_icon(ROOT .. 'in/x.svg') "     \
    "end\n"                                                                                                            \
    "local function load(inside, more) return assert(try(svg(inside, more))) end\n"                                    \
    "local function square(color) return load('<path fill=\"' .. color .. '\" d=\"M0 0h16v16H0z\"/>') end\n"

static const Script SCRIPTS[] = {
    { "an icon has its size and its place",
      LOAD "local w = open { ui.icon { icon = square '#ff0000', label = 'i' } } same(test.width 'i', 16.0)\n"
           "same(test.count('i', '#ff0000'), 256) same(test.pixel('i', 0, 0), '#ff0000') same(test.pixel('i', 15, 15), "
           "'#ff0000')\n"
           "assert(test.pixel('i', -1, 0) ~= '#ff0000' and test.pixel('i', 16, 15) ~= '#ff0000') w:close()",
      nullptr },
    { "in any size, on whole pixels",
      LOAD "local i = square '#ff0000' for _, size in ipairs { 1, 16, 21, 100, 200 } do\n"
           "for _, scale in ipairs { 1, 1.25, 1.5, 2 } do\n"
           "local w = open({ ui.row { ui.space(3.3), ui.icon { icon = i, size = size, label = 'i' } } }, { width = "
           "600, height = 600 }) "
           "test.scale(scale)\n"
           "local side = math.floor(size * scale + 0.5) local n = test.count('i', '#ff0000')\n"
           "assert(n >= (side - 1) ^ 2 and n <= side ^ 2, size .. ' ' .. scale .. ': ' .. n) w:close() end end",
      nullptr },
    { "an icon that is no square stands in the middle",
      LOAD "local i = load('<path fill=\"#ff0000\" d=\"M0 0h24v12H0z\"/>', 'viewBox=\"0 0 24 12\"')\n"
           "local w = open { ui.icon { icon = i, label = 'i' } } same(test.count('i', '#ff0000'), 128)\n"
           "same(test.pixel('i', 0, 4), '#ff0000') same(test.pixel('i', 15, 11), '#ff0000') assert(test.pixel('i', 0, "
           "3) ~= '#ff0000') w:close()",
      nullptr },
    { "without a view box it is as large as it says",
      LOAD "local i = load('<path fill=\"#ff0000\" d=\"M0 0h32v32H0z\"/>', 'width=\"32\" height=\"32\"')\n"
           "local w = open { ui.icon { icon = i, label = 'i' } } same(test.count('i', '#ff0000'), 256) w:close()",
      nullptr },
    { "currentColor is the color of the text",
      LOAD "local i = square 'currentColor' local c = ui.icon { icon = i, label = 'i' } local w = open { c } "
           "test.look(false)\n"
           "same(test.count('i', '#010203'), 256) c:set_disabled(true) same(test.count('i', '#040506'), 256) "
           "c:set_disabled(false)\n"
           "c:set_color '#112233' same(test.count('i', '#112233'), 256) c:set_color() same(test.count('i', '#010203'), "
           "256)\n"
           "c:set_color '#11223300' same(test.count('i', '#112233'), 0) w:close()",
      nullptr },
    { "also in a style, and in any case",
      LOAD "local i = load '<path style=\"fill:CURRENTCOLOR;stroke:none\" d=\"M0 0h16v16H0z\"/>' local w = open { "
           "ui.icon { icon = i, label = 'i' } }\n"
           "test.look(false) same(test.count('i', '#010203'), 256) w:close()",
      nullptr },
    { "other colors stay, but not where they would be hard to see",
      LOAD
      "local i, c = square '#ff0000', nil c = ui.icon { icon = i, label = 'i', color = '#112233' } local w = open "
      "{ c } test.look(false)\n"
      "same(test.count('i', '#ff0000'), 256) c:set_disabled(true) same(test.count('i', '#040506'), 256)\n"
      "test.look(true) same(test.count('i', '#040506'), 256) c:set_disabled(false) same(test.count('i', '#010203'), "
      "256) w:close()",
      nullptr },
    { "an icon before the text of a button",
      LOAD
      "local i, n = square '#ff0000', 0 local b = ui.button { text = 'Save this now', icon = i, on_click = "
      "function() n = n + 1 end }\n"
      "local w = open { b, ui.button { text = 'Save this now ' } } test.look(false) local with = test.width 'Save "
      "this now'\n"
      "same(test.count('Save this now', '#ff0000'), 256) b:set_disabled(true) same(test.count('Save this now', "
      "'#ff0000'), 0)\n"
      "assert(test.count('Save this now', '#040506') >= 256) b:set_disabled(false) b:set_icon() "
      "same(test.count('Save this now', '#ff0000'), 0)\n"
      "same(test.width 'Save this now', with - 24) b:set_icon(i) same(test.width 'Save this now', with) test.click "
      "'Save this now' wait() same(n, 1) w:close()",
      nullptr },
    { "on the main button it has the color of its text",
      LOAD "local w = open { ui.button { text = 'OK', default = true, icon = square '#ff0000' } } test.look(false) "
           "same(test.count('OK', '#ff0000'), 0)\n"
           "assert(test.count('OK', '#0a0b0c') >= 256) test.look(true) assert(test.count('OK', '#0a0b0c') >= 256) "
           "w:close()",
      nullptr },
    { "a button without a text, and one that is too narrow",
      LOAD
      "local i = square '#ff0000' local b = ui.button { text = '', icon = i } local w = open({ b, ui.button { text "
      "= ('long '):rep(20), icon = i, width = 60 }, ui.button { text = 'a', icon = i, width = 1 } }) test.scale(1)\n"
      "same(test.count('#4', '#ff0000'), 256) same(test.width '#4', 80.0) same(test.count(('long '):rep(20), "
      "'#ff0000'), 256) test.count('a', '#ff0000') w:close()",
      nullptr },
    { "one icon in many places, after its file and its object are gone",
      LOAD "local i = square '#ff0000' assert(fs.remove(ROOT .. 'in/x.svg')) local a, b = ui.icon { icon = i, label = "
           "'a' }, ui.icon { icon = i, label = 'b', size = 32 }\n"
           "local w = open { a, b } i:close() i = nil collectgarbage() same(test.count('a', '#ff0000'), 256) a:close() "
           "same(test.count('b', '#ff0000'), 1024) w:close()",
      nullptr },
    { "another one at any time",
      LOAD
      "local c = ui.icon { icon = square '#ff0000', label = 'i' } c:set_icon(square '#00ff00') local w = open { c } "
      "same(test.count('i', '#00ff00'), 256)\n"
      "c:set_icon(square '#0000ff') same(test.count('i', '#0000ff'), 256) c:set_icon() same(test.count('i', "
      "'#0000ff'), 0) same(test.width 'i', 16.0) w:close()",
      nullptr },
    { "after another device and another size of text",
      LOAD "local w = open { ui.icon { icon = square '#ff0000', label = 'i' } } same(test.count('i', '#ff0000'), 256) "
           "test.restyle() wait()\n"
           "same(test.count('i', '#ff0000'), 256) test.restyle() w:close() test.restyle()",
      nullptr },
    { "a screen reader hears only of those with a label, and the keyboard goes to none",
      LOAD "local i = square '#ff0000' local w = open { ui.icon { icon = i }, ui.icon { icon = i, label = 'Rain' }, "
           "ui.button { text = 'b', icon = i } }\n"
           "same(test.pictures(), 'Rain;') same(test.focus(), 'b') w:close()",
      nullptr },

    { "files that are no icons",
      LOAD
      "local function refused(what, code, path) local i, e = ui.load_icon(path) if i or e.code ~= code then "
      "error(what .. ': ' .. tostring(e)) end end\n"
      "refused('a folder that is not granted', 'denied', ROOT .. 'out/x.svg') refused('missing', 'not_found', ROOT "
      ".. 'in/none.svg') refused('a folder', 'invalid', ROOT .. 'in')\n"
      "for _, data in ipairs { '', 'text', '<html/>', '\\0\\0\\0', '<svg xmlns=\"http://www.w3.org/2000/"
      "svg\">', svg('<g>') } do\n"
      "local i, e = try(data) assert(not i and e.code == 'invalid', data .. ': ' .. tostring(e)) end\n"
      "local i, e = try((' '):rep((1 << 20) + 1)) assert(not i and e.code == 'too_large')",
      nullptr },
    { "damaged icons",
      LOAD
      "math.randomseed(7) local whole = svg('<defs><linearGradient id=\"g\"><stop offset=\".1\" "
      "stop-color=\"red\"/><stop offset=\"1\" stop-color=\"#00f\"/></linearGradient>'\n"
      ".. '<clipPath id=\"c\"><circle cx=\"8\" cy=\"8\" r=\"7\"/></clipPath></defs><g clip-path=\"url(#c)\" "
      "transform=\"rotate(3)\"><path id=\"p\" fill=\"url(#g)\" d=\"M1 1c2 3 4 5 6 7a3 3 0 0 1 2 2z\"/>'\n"
      ".. '<use xlink:href=\"#p\" x=\"2\"/><path d=\"M0 0h16\" stroke=\"currentColor\" stroke-dasharray=\"1 "
      "2\"/></g>') assert(try(whole)) local loaded, refused = 0, 0\n"
      "for i = 1, 600 do local data = whole if i <= 200 then data = whole:sub(1, math.random(#whole) - 1) else for "
      "_ = 1, math.random(4) do\n"
      "local at = math.random(#data) data = data:sub(1, at - 1) .. string.char(math.random(0, 255)) .. "
      "data:sub(at + 1) end end\n"
      "local icon, e = try(data) if icon then loaded = loaded + 1 icon:close() else refused = refused + 1 "
      "assert(e.code == 'invalid', tostring(e)) end end\n"
      "assert(loaded > 10 and refused > 200, loaded .. ' ' .. refused)",
      nullptr },
    // The fourth has quotes around names. Direct2D does not understand them today, so it is fast
    { "icons that would take for ever",
      LOAD
      "local shape = '<path id=\"a0\" d=\"M0 0h9v9z\"/>'\n"
      "local function nested(inner, most, times) local s = { shape } for i = 1, most do s[#s + 1] = "
      "inner(i, times) end return table.concat(s) .. '<use xlink:href=\"#a' .. most .. '\"/><path clip-path=\"url(#a' "
      ".. most .. ')\" d=\"M0 0h9v9z\"/>' end\n"
      "local function uses(i, n) return '<g id=\"a' .. i .. '\">' .. ('<use xlink:href=\"#a' .. i - 1 .. "
      "'\"/>'):rep(n) .. '</g>' end\n"
      "local function clips(i, n) return '<clipPath id=\"a' .. i .. '\">' .. ('<path d=\"M0 0h9v9z\" "
      "clip-path=\"url(#a' .. i - 1 .. ')\"/>'):rep(n) .. '</clipPath>' end\n"
      "local function quoted(i, n) return (clips(i, n):gsub('url%((.-)%)', \"url('%1')\")) end\n"
      "local dash = 'stroke=\"red\" stroke-dasharray=\"0.001\"'\n"
      "local hostile = { nested(uses, 12, 10), nested(uses, 40, 2), nested(clips, 40, 2), nested(quoted, 40, 2), "
      "(nested(uses, 12, 10):gsub('<use', '<s:use xmlns:s=\"http://www.w3.org/2000/svg\"')),\n"
      "'<g id=\"a\"><use xlink:href=\"#a\"/></g>', ('<g>'):rep(1000) .. shape .. ('</g>'):rep(1000),\n"
      "'<path d=\"M0 0H1e9\" ' .. dash .. '/>', '<path d=\"M0 0H1e9\" style=\"stroke:red;stroke-dasharray:.001\"/>', "
      "'<line x2=\"1e9\" ' .. dash .. '/>', '<rect width=\"1e9\" height=\"5\" ' .. dash .. '/>',\n"
      "'<circle r=\"1e9\" ' .. dash .. '/>', '<polyline points=\"0 0 1e9 0\" ' .. dash .. '/>', '<g ' .. dash .. "
      "'><path d=\"M0 0H1e9\"/></g>',\n"
      "'<g transform=\"scale(1e5)\"><g transform=\"scale(1e5)\"><path d=\"M0 0H9\" ' .. dash .. '/></g></g>', "
      "'<path id=\"l\" d=\"M0 0H1e9\"/><use xlink:href=\"#l\" ' .. dash .. '/>',\n"
      "'<svg viewBox=\"0 0 1e-9 1e-9\"><path d=\"M0 0H9\" ' .. dash .. '/></svg>', ('<path d=\"M0 0H1e5\" ' .. dash "
      ".. '/>'):rep(300) }\n"
      "for i, inside in ipairs(hostile) do local start = time.now() local icon, e = try(svg(inside))\n"
      "assert(i == 4 or not icon and e.code == 'invalid', i .. ' was drawn') assert(time.now() - start < 3, i .. ' "
      "took ' .. "
      "time.now() - start) end\n"
      "assert(try(svg('<g id=\"g\">' .. shape .. '</g>' .. ('<use xlink:href=\"#g\"/>'):rep(200) .. '<path d=\"M1 "
      "1h14v14H1z\" fill=\"none\" stroke=\"red\" stroke-dasharray=\"1 2\"/>')))",
      nullptr },
    { "an icon reads no other file",
      LOAD "assert(fs.write(ROOT .. 'in/part.svg', svg('<path id=\"p\" fill=\"#ff0000\" d=\"M0 0h16v16H0z\"/>')))\n"
           "for _, inside in ipairs { '<use xlink:href=\"part.svg#p\"/>', '<image width=\"16\" height=\"16\" "
           "xlink:href=\"file:///C:/Windows/Web/Screen/img100.jpg\"/>' } do\n"
           "local i = try(svg(inside)) if i then local w = open { ui.icon { icon = i, label = 'i' } } "
           "same(test.count('i', '#ff0000'), 0) w:close() end end",
      nullptr },

    { "an icon control without an icon", "ui.icon {}", "icon" },
    { "a size that is none", LOAD "ui.icon { icon = square 'red', size = 0 }", "size must be from 1 to 256" },
    { "a size that is no number", LOAD "ui.icon { icon = square 'red', size = 0 / 0 }", "size must be from 1 to 256" },
    { "a wrong color", LOAD "ui.icon { icon = square 'red', color = 'red' }", "a color is like" },
    { "an icon that is closed", LOAD "local i = square 'red' i:close() ui.button { text = 'a', icon = i }",
      "options.icon must be Icon" },
    { "a label has no icon", "ui.label { text = 'a' }:set_icon()", "a label has no icon" },
    { "the keyboard cannot go to an icon", LOAD "ui.icon { icon = square 'red' }:focus()",
      "cannot be used with the keyboard" },
};

// With an argument, only the scripts that have it in their name
int main(int argc, char **argv) {
    static const Module *const ALL[] = { &ASYNC_MODULE, &FS_MODULE, &TEST_MODULE, &TIME_MODULE, &UI_MODULE };
    constexpr size_t           COUNT = sizeof(SCRIPTS) / sizeof(SCRIPTS[0]);
    static const char CODE[] = "local i = assert(ui.load_icon(ROOT .. 'in/growth.svg')) local w = assert(ui.window({ "
                               "title = 'x' }, { ui.icon { "
                               "icon = i, size = 100 }, ui.button { text = 'a', icon = i } }))\n"
                               "test.count('a', '#ff0000') w:close() collectgarbage()";
    static Script     all[COUNT];
    static char       in[700];
    Running           running;
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (!leave_desktop()) {
        check(false, "a desktop that nobody sees", "Windows does not give one");
        return test_end();
    }
    CloseHandle(CreateThread(nullptr, 0, end_test, nullptr, 0, nullptr));
    add_prelude(SCRIPTS, all, COUNT);
    check(root_create() && command("mkdir \"%s\"", root_path("in", true)) &&
              root_write("in/growth.svg", "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 16 16\"><circle "
                                          "cx=\"8\" cy=\"8\" r=\"7\" fill=\"currentColor\"/></svg>"),
          "a folder for the tests", "there is none");
    snprintf(in, sizeof(in), "%s/in", g_root);
    Text    folder   = text_of(in);
    Grant   grants[] = { { .capability = "fs.read", .values = &folder, .count = 1 },
                         { .capability = "fs.write", .values = &folder, .count = 1 } };
    Package package  = { .name = "icon-test", .grants = grants, .grant_count = 2 };
    if (running_start_with(&running, &package, ALL, 5)) {
        g_app        = &running.app;
        lua_State *L = host_state(running.host);
        lua_pushfstring(L, "%s/", g_root);
        lua_setglobal(L, "ROOT");
        for (size_t i = 0; i < COUNT; i++) {
            if (argc < 2 || strstr(all[i].what, argv[1]) != nullptr) {
                run_script(&running, &all[i]);
            }
        }
        if (argc < 2) {
            check_growth(&running, CODE, 100, 200);
        }
        check(GetModuleHandleW(L"d3d12.dll") == nullptr, "icons load no GPU driver", "they do");
        run_script(&running, &(Script){ "garbage is collected", "collectgarbage() collectgarbage()", nullptr });
        running_check(&running, nullptr, 0); // That no memory is left
    }
    running_stop(&running);
    root_remove();
    free(g_pixels);
    for (size_t i = 0; i < COUNT; i++) {
        free((char *)all[i].code);
    }
    return test_end();
}
