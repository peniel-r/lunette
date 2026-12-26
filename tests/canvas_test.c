// The canvas in windows, on a desktop that nobody sees. Pixels are read back from the GPU
#include "ui/canvas.h"
#include "window_test.h"

static int64_t g_note;

static CanvasView *canvas_of(const Call *call) {
    Control *control = find(call, text_of("#16"));
    return control != nullptr ? control->canvas : nullptr;
}

static CallStatus test_note(Call *call) {
    g_note = call->arguments[0].integer;
    return CALL_OK;
}

static CallStatus test_is_running(Call *call) {
    const CanvasView *view = canvas_of(call);
    call->result           = value_boolean(view != nullptr && view->is_running);
    return CALL_OK;
}

// Draws the last frame again. In pixels of the canvas
static CallStatus test_pixel(Call *call) {
    static char       text[16];
    const CanvasView *view = canvas_of(call);
    Gpu              *gpu  = ui_of(call->app)->gpu;
    if (view == nullptr || gpu == nullptr) {
        return call_misuse(call, "there is no canvas");
    }
    Frame    frame = draw_frame(view->draw);
    size_t   x = (size_t)call->arguments[0].integer, y = (size_t)call->arguments[1].integer;
    uint8_t *pixels = calloc(frame.width_px * frame.height_px + 1, 4);
    if (x >= frame.width_px || y >= frame.height_px || pixels == nullptr || !gpu_read(gpu, view->draw, pixels)) {
        free(pixels);
        return call_misuse(call, "there is no such pixel in %u x %u", frame.width_px, frame.height_px);
    }
    const uint8_t *pixel = pixels + (y * frame.width_px + x) * 4;
    snprintf(text, sizeof(text), "#%02x%02x%02x", pixel[0], pixel[1], pixel[2]);
    free(pixels);
    call->result = value_text(text_of(text));
    return CALL_OK;
}

// How many pixels of the last frame have this much of a color: 0 red, 1 green, 2 blue
static CallStatus test_count(Call *call) {
    const CanvasView *view   = canvas_of(call);
    Gpu              *gpu    = ui_of(call->app)->gpu;
    Frame             frame  = draw_frame(view->draw);
    size_t            count  = (size_t)frame.width_px * frame.height_px;
    uint8_t          *pixels = calloc(count + 1, 4);
    int64_t           found  = 0;
    if (pixels == nullptr || !gpu_read(gpu, view->draw, pixels)) {
        free(pixels);
        return call_misuse(call, "there are no pixels");
    }
    for (size_t i = 0; i < count; i++) {
        found += pixels[4 * i + (size_t)call->arguments[0].integer] >= call->arguments[1].integer;
    }
    free(pixels);
    call->result = value_integer(found);
    return CALL_OK;
}

// How many frames went to the GPU
static CallStatus test_shown(Call *call) {
    const CanvasView *view = canvas_of(call);
    call->result           = value_integer(view != nullptr ? (int64_t)view->shown : -1);
    return CALL_OK;
}

static CallStatus test_refresh(Call *call) {
    call->result = value_number(clock_rate());
    return CALL_OK;
}

static CallStatus test_minimize(Call *call) {
    ShowWindow(newest(call)->handle, call->arguments[0].boolean ? SW_MINIMIZE : SW_RESTORE);
    return CALL_OK;
}

static CallStatus test_resize(Call *call) {
    SetWindowPos(newest(call)->handle, nullptr, 0, 0, (int)call->arguments[0].integer, (int)call->arguments[1].integer,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    return CALL_OK;
}

// Windows does not ask a window that nobody can see to draw itself, which is when it is laid out
static CallStatus test_update(Call *call) {
    window_update(newest(call));
    return CALL_OK;
}

// As if the window came to a monitor with another scaling
static CallStatus test_dpi(Call *call) {
    HWND handle = newest(call)->handle;
    WORD dpi    = (WORD)call->arguments[0].integer;
    RECT place;
    GetWindowRect(handle, &place);
    SendMessageW(handle, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), (LPARAM)&place);
    return CALL_OK;
}

static CallStatus test_lose(Call *call) {
    canvas_lose_device(ui_of(call->app));
    return CALL_OK;
}

// Where the windows of the canvas are, in pixels of the form: x, y, width and height of what is visible, then of all
static CallStatus test_place(Call *call) {
    const CanvasView *view    = canvas_of(call);
    Value            *numbers = arena_push(&call->app->call, 8 * sizeof(Value), alignof(Value));
    if (view == nullptr || view->outer == nullptr || numbers == nullptr) {
        return call_misuse(call, "there is no canvas");
    }
    const HWND WINDOWS[] = { view->outer, view->child };
    for (int i = 0; i < 2; i++) {
        RECT place;
        GetWindowRect(WINDOWS[i], &place);
        MapWindowPoints(nullptr, newest(call)->handle, (POINT *)&place, 2);
        numbers[4 * i]     = value_number(place.left);
        numbers[4 * i + 1] = value_number(place.top);
        numbers[4 * i + 2] = value_number(place.right - place.left);
        numbers[4 * i + 3] = value_number(place.bottom - place.top);
    }
    call->result = value_list(VALUE_LIST, numbers, 8);
    return CALL_OK;
}

// Whether the mouse goes through it, to the window that knows all controls
static CallStatus test_lets_mouse_through(Call *call) {
    const CanvasView *view = canvas_of(call);
    call->result           = value_boolean(view != nullptr && view->child != nullptr &&
                                           SendMessageW(view->outer, WM_NCHITTEST, 0, 0) == HTTRANSPARENT &&
                                           SendMessageW(view->child, WM_NCHITTEST, 0, 0) == HTTRANSPARENT);
    return CALL_OK;
}

static const Function FUNCTIONS[] = {
    { "note", test_note, "number: integer", "", nullptr, "." },
    { "is_running", test_is_running, "", "boolean", nullptr, "." },
    { "raw_pixel", test_pixel, "x: integer, y: integer", "string", nullptr, "." },
    { "raw_count", test_count, "channel: integer, least: integer", "integer", nullptr, "." },
    { "shown", test_shown, "", "integer", nullptr, "." },
    { "refresh", test_refresh, "", "number", nullptr, "." },
    { "minimize", test_minimize, "on: boolean", "", nullptr, "." },
    { "resize", test_resize, "width: integer, height: integer", "", nullptr, "." },
    { "dpi", test_dpi, "dpi: integer", "", nullptr, "." },
    { "update", test_update, "", "", nullptr, "." },
    { "lose", test_lose, "", "", nullptr, "." },
    { "place", test_place, "", "number[]", nullptr, "." },
    { "lets_mouse_through", test_lets_mouse_through, "", "boolean", nullptr, "." },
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

// A frame is recorded while its function runs, so it is read when that has ended
#define PIXEL                                                                                                          \
    "local function pixel(x, y) while test.is_running() do time.sleep(0) end return test.raw_pixel(x, y) end\n"
#define CHANNEL                                                                                                        \
    "local function count(c, least) while test.is_running() do time.sleep(0) end return test.raw_count(c, least) "     \
    "end\n"
#define UNTIL                                                                                                          \
    "local function until_true(f) local t = time.now() while not f() do time.sleep(0.005)\n"                           \
    "if time.now() - t > 5 then error('it takes too long', 2) end end end\n"

static const Script SCRIPTS[] = {
    { "a canvas in a form with a button above it",
      PIXEL UNTIL
      "local n = 0 local c = ui.canvas { width = 200, height = 100, background = '#000000', on_frame = function(g)\n"
      "n = n + 1 g:rect(10, 10, 50, 50, '#ff0000') g:circle(150, 50, 20, '#00ff0080')\n"
      "local size = g:size() same(size[1], 200) same(size[2], 100) end }\n"
      "local w = open { ui.button { text = 'a' }, c } until_true(function() return n > 2 end)\n"
      "same(pixel(20, 20), '#ff0000') same(pixel(5, 5), '#000000') same(pixel(150, 50), '#008000')\n"
      "same(test.lets_mouse_through(), true) w:close()",
      nullptr },
    { "without a function it is its background",
      PIXEL UNTIL "local w = open { ui.canvas { background = '#123456' } }\n"
                  "until_true(function() return test.shown() == 1 end) same(pixel(5, 5), '#123456') time.sleep(0.1)\n"
                  "same(test.shown(), 1) w:close()",
      nullptr },
    { "everything a painter can do",
      PIXEL UNTIL
      "local n = 0 local w = open { ui.canvas { width = 100, height = 100, background = '#000000', on_frame = "
      "function(g)\n"
      "g:push() g:move(50, 50) g:rotate(90) g:rect(10, 0, 30, 10, '#ff0000') g:pop()\n"
      "g:push() g:scale(2) g:alpha(0.5) g:rect(0, 0, 10, 10, '#ffffff') g:pop()\n"
      "g:push() g:clip(80, 0, 10, 10) g:rect(0, 0, 100, 100, '#0000ff') g:pop()\n"
      "g:line(0, 90, 40, 90, '#00ff00', 4) g:polygon({ 60, 80, 90, 80, 60, 98 }, '#ffff00')\n"
      "g:rect(20, 30, 20, 20, '#ff00ff', 4, 2) g:circle(80, 40, 10, '#00ffff', 3) n = n + 1 end } }\n"
      "until_true(function() return n > 0 end)\n"
      "same(pixel(45, 65), '#ff0000') same(pixel(55, 65), '#000000') same(pixel(85, 5), '#0000ff') same(pixel(75, 5), "
      "'#000000')\n"
      "same(pixel(20, 89), '#00ff00') same(pixel(65, 84), '#ffff00') same(pixel(30, 30), '#ff00ff') same(pixel(30, "
      "40), '#000000')\n"
      "same(pixel(80, 31), '#00ffff') same(pixel(80, 40), '#000000') assert(pixel(15, 15) == '#808080' or pixel(15, "
      "15) == '#7f7f7f') w:close()",
      nullptr },
    { "frames come as often as the screen shows them",
      UNTIL
      "local n = 0 local w = open { ui.canvas { on_frame = function(g, dt) n = n + 1 assert(n > 1 or dt == 0)\n"
      "g:rect(n % 100, 0, 9, 9, '#ffffff') end } }\n"
      "until_true(function() return n > 5 end) local first, start = n, time.now() time.sleep(0.6)\n"
      "local rate = (n - first) / (time.now() - start) if rate < 30 or rate > test.refresh() * 1.2 then error(rate) "
      "end w:close()",
      nullptr },
    { "no frames while nobody can see it",
      UNTIL "local n, c, tabs = 0 c = ui.canvas { on_frame = function(g) n = n + 1 g:rect(n % 100, 0, 9, 9, '#ffffff') "
            "end }\n"
            "tabs = ui.tabs { pages = { { title = 'a', controls = { c } }, { title = 'b', controls = {} } } }\n"
            "local w = open { tabs } local function runs() local a = n time.sleep(0.2) return n > a + 1 end\n"
            "local function rests() time.sleep(0.05) local a = n time.sleep(0.2) return n == a end\n"
            "until_true(function() return n > 2 end) assert(runs(), 'at first')\n"
            "test.minimize(true) assert(rests(), 'minimized') test.minimize(false) assert(runs(), 'restored')\n"
            "tabs:select(2) test.update() assert(rests(), 'another page') tabs:select(1) test.update() assert(runs(), "
            "'this page')\n"
            "c:set_hidden(true) test.update() assert(rests(), 'hidden') c:set_hidden(false) test.update() "
            "assert(runs(), 'not hidden') w:close()",
      nullptr },
    { "a slow function never runs twice at once, and others go on",
      UNTIL "local inside, most, n, others = 0, 0, 0, 0 local w = open { ui.canvas { on_frame = function()\n"
            "inside = inside + 1 most = math.max(most, inside) time.sleep(0.05) inside = inside - 1 n = n + 1 end } }\n"
            "local t = async.start(function() while true do time.sleep(0.005) others = others + 1 end end)\n"
            "until_true(function() return n > 5 end) t:close() same(most, 1) assert(others > n * 2, others) w:close()",
      nullptr },
    { "after a break the time is at most 0.1",
      UNTIL "local all = {} local w = open { ui.canvas { on_frame = function(_, dt) all[#all + 1] = dt\n"
            "if #all == 2 then time.sleep(0.3) end end } } until_true(function() return #all > 3 end)\n"
            "same(all[1], 0) same(all[3], 0.1) assert(all[4] > 0 and all[4] < 0.1, all[4]) w:close()",
      nullptr },
    { "a painter works only during its frame",
      UNTIL "local kept local w = open { ui.canvas { on_frame = function(g) kept = kept or g end } }\n"
            "until_true(function() return kept end) time.sleep(0.05) w:close() kept:rect(0, 0, 1, 1, '#ffffff')",
      "it is closed" },
    { "one that is not animated is drawn when it has to",
      PIXEL UNTIL
      "local n, c = 0 c = ui.canvas { grow = true, animated = false, background = '#000000', on_frame = function(g)\n"
      "n = n + 1 g:rect(0, 0, 9, 9, n % 2 == 0 and '#ff0000' or '#00ff00') end }\n"
      "local w = open({ c }, { width = 300, height = 200 }) time.sleep(0.2) same(n, 1) same(pixel(1, 1), '#00ff00')\n"
      "c:redraw() c:redraw() time.sleep(0.1) same(n, 2) same(pixel(1, 1), '#ff0000')\n"
      "test.resize(400, 300) time.sleep(0.1) same(n, 3) c:on_frame(function() n = n + 10 end) time.sleep(0.1) same(n, "
      "13)\n"
      "c:set_animated(true) time.sleep(0.2) assert(n > 40, n) c:set_animated(false) time.sleep(0.05) local a = n\n"
      "time.sleep(0.1) same(n, a) w:close()",
      nullptr },
    { "what is the same is not drawn again",
      UNTIL "local n, x = 0, 1 local w = open { ui.canvas { on_frame = function(g) n = n + 1 g:rect(x, 1, 5, 5, "
            "'#ffffff') end } }\n"
            "until_true(function() return n > 8 end) same(test.shown(), 1) x = 2 local a = n\n"
            "until_true(function() return n > a + 3 end) same(test.shown(), 2) w:close()",
      nullptr },
    { "the window closes in its frame",
      "local w w = open { ui.canvas { on_frame = function(g) w:close() g:rect(0, 0, 1, 1, '#ffffff') end } } "
      "time.sleep(0.1)",
      nullptr },
    { "the canvas closes in its frame, also when that waits",
      "local c, ended c = ui.canvas { on_frame = function(g) time.sleep(0.05) c:close() time.sleep(0.05)\n"
      "g:rect(0, 0, 1, 1, '#ffffff') ended = true end }\n"
      "local w = open { c } time.sleep(0.4) same(ended, true) w:close()",
      nullptr },
    { "the window closes while a frame waits",
      "local ended local w = open { ui.canvas { on_frame = function() time.sleep(0.1) ended = true end } }\n"
      "time.sleep(0.08) w:close() time.sleep(0.2) same(ended, true)",
      nullptr },
    { "no frames after its window is closed",
      UNTIL
      "local n = 0 local c = ui.canvas { on_frame = function(g) n = n + 1 g:rect(n % 50, 0, 5, 5, '#ffffff') end }\n"
      "local w = open { c } until_true(function() return n > 2 end) w:close() time.sleep(0.02) local a = n\n"
      "time.sleep(0.1) same(n, a)",
      nullptr },
    { "two canvases",
      UNTIL "local a, b = 0, 0 local w = open { ui.canvas { on_frame = function(g) a = a + 1 g:circle(a % 50, 9, 5, "
            "'#ffffff') end },\n"
            "ui.canvas { on_frame = function(g) b = b + 1 g:circle(b % 50, 9, 5, '#ffffff') end } }\n"
            "until_true(function() return a > 10 and b > 10 end) w:close()",
      nullptr },
    { "another scaling",
      PIXEL UNTIL
      "local n = 0 local w = open { ui.canvas { width = 100, height = 60, background = '#000000', on_frame = "
      "function(g)\n"
      "n = n + 1 local s = g:size() same(s[1], 100) same(s[2], 60) g:rect(10, 10, 20, 20, '#ff0000') end } }\n"
      "until_true(function() return n > 1 end) test.dpi(144) local a = n until_true(function() return n > a + 1 end)\n"
      "same(pixel(15, 15), '#ff0000') same(pixel(44, 44), '#ff0000') same(pixel(45, 45), '#000000') same(pixel(149, "
      "89), '#000000')\n"
      "local p = test.place() same(p[3], 150) same(p[4], 90) w:close()",
      nullptr },
    { "it is cut where a group scrolls",
      "local w = open({ ui.space(100), ui.canvas { width = 100, height = 100, on_frame = function() end } }, { width = "
      "300, height = 180 })\n"
      "time.sleep(0.05) local p = test.place() same(p[8], 100) assert(p[4] < 100 and p[4] > 20, p[4]) same(p[2], p[6]) "
      "w:close()",
      nullptr },
    { "the device is lost, and comes back",
      PIXEL UNTIL "local n = 0 local w = open { ui.canvas { on_frame = function(g) n = n + 1 g:rect(0, 0, 50, 50, "
                  "'#ff0000') end } }\n"
                  "until_true(function() return n > 2 end) for _ = 1, 3 do test.lose() local a = n\n"
                  "until_true(function() return n > a + 2 end) end same(pixel(20, 20), '#ff0000') w:close()",
      nullptr },
    { "a redraw is not forgotten when the device is lost",
      UNTIL
      "local n = 0 local c = ui.canvas { animated = false, on_frame = function() n = n + 1 end } local w = open { "
      "c }\n"
      "until_true(function() return n == 1 end) for i = 2, 4 do c:redraw() test.lose() until_true(function() "
      "return n >= i end) end w:close()",
      nullptr },
    { "the driver loads while other tasks go on",
      UNTIL "local n, longest, last = 0, 0, time.now()\n"
            "local t = async.start(function() while true do time.sleep(0.002) local now = time.now()\n"
            "longest = math.max(longest, now - last) last = now end end)\n"
            "local w = open { ui.canvas { on_frame = function(g) n = n + 1 g:rect(n % 50, 0, 5, 5, '#ffffff') end } }\n"
            "until_true(function() return n > 2 end) test.lose() local a = n until_true(function() return n > a + 2 "
            "end)\n"
            "t:close() w:close() assert(longest < 0.3, longest)",
      nullptr },
    { "the size of a text",
      UNTIL
      "local a, b, c, d, e, f local w = open { ui.canvas { on_frame = function(g)\n"
      "a, b, c = g:text_size('Hello'), g:text_size('Hi'), g:text_size('Hello', { size = 32 })\n"
      "d, e = g:text_size('Hello Hello Hello', { width = 60 }), g:text_size('\\xff\\xfe') f = "
      "g:text_size('\\u{FFFD}\\u{FFFD}') end } }\n"
      "until_true(function() return f end) assert(a[1] > b[1] and b[1] > 0) assert(math.abs(c[2] - 2 * a[2]) < 1, "
      "c[2])\n"
      "assert(d[1] <= 60 and d[2] > 2 * a[2], d[2]) same(e[1], f[1]) assert(e[1] > 0) w:close()",
      nullptr },
    { "a text has its color and its place",
      PIXEL UNTIL
      "local s, n = nil, 0 local w = open { ui.canvas { width = 200, height = 120, background = '#000000', on_frame = "
      "function(g)\n"
      "s = g:text_size('██', { size = 30 }) g:text('██', 100, 0, '#ff0000', { size = 30, align = 'center' }) n = n + "
      "1\n"
      "g:text('██', 200, 60, '#00ff00', { size = 30, align = 'right', bold = true }) end } }\n"
      "until_true(function() return n > 1 end) local half = s[1] // 2 local y = s[2] // 2\n"
      "same(pixel(100, y), '#ff0000') same(pixel(100 - half + 4, y), '#ff0000') same(pixel(100 + half - 4, y), "
      "'#ff0000')\n"
      "same(pixel(100 - half - 4, y), '#000000') same(pixel(100 + half + 4, y), '#000000') same(pixel(190, 60 + y), "
      "'#00ff00')\n"
      "same(pixel(100, 60 + y), '#000000') same(test.shown(), 1) w:close()",
      nullptr },
    { "text that is turned and at another scaling",
      PIXEL UNTIL
      "local n = 0 local w = open { ui.canvas { width = 100, height = 100, background = '#000000', on_frame = "
      "function(g)\n"
      "g:move(60, 10) g:rotate(90) g:text('███', 0, 0, '#ff0000', { size = 30 }) n = n + 1 end } }\n"
      "until_true(function() return n > 1 end) same(pixel(45, 30), '#ff0000') same(pixel(70, 30), '#000000')\n"
      "test.dpi(192) local a = n until_true(function() return n > a + 1 end) same(pixel(90, 60), '#ff0000') "
      "same(pixel(140, 60), '#000000') w:close()",
      nullptr },
    { "a line that is wider than the picture for all texts",
      PIXEL UNTIL
      "local n, s = 0 local w = open { ui.canvas { width = 100, height = 50, background = '#000000', on_frame = "
      "function(g)\n"
      "local t = ('█'):rep(400) s = g:text_size(t, { size = 20 }) g:move(-s[1] + 50, 0) g:text(t, 0, 0, '#ff0000', { "
      "size = 20 }) n = n + 1 end } }\n"
      "until_true(function() return n > 1 end) assert(s[1] > 3000) local y = s[2] // 2 same(pixel(1, y), '#ff0000') "
      "same(pixel(45, y), '#ff0000') same(pixel(54, y), '#000000') w:close()",
      nullptr },
    { "an emoji keeps its colors",
      CHANNEL UNTIL
      "local n, t = 0, 'O' local w = open { ui.canvas { background = '#000000', on_frame = function(g)\n"
      "g:text(t, 10, 10, '#ff0000', { size = 40 }) n = n + 1 end } } until_true(function() return n > 1 end)\n"
      "assert(count(0, 200) > 50) same(count(1, 100), 0) t = 'O😀' local a = n until_true(function() return n > a + 1 "
      "end)\n"
      "assert(count(1, 100) > 50, count(1, 100)) w:close()",
      nullptr },
    { "5,000 different texts in 50 frames",
      UNTIL "local n = 0 local w = open { ui.canvas { on_frame = function(g) n = n + 1\n"
            "for i = 1, 100 do g:text(('text %d of %d'):format(i, n), i, i, '#ffffff') end end } }\n"
            "until_true(function() return n >= 50 end) w:close()",
      nullptr },
    { "different texts for minutes",
      CHANNEL UNTIL
      "local n = 0 local w = open { ui.canvas { background = '#000000', on_frame = function(g) n = n + 1\n"
      "for i = 1, 20 do g:text(('%d %d'):format(i, n), i, i, '#ffffff', { size = 90 }) end end } }\n"
      "until_true(function() return n >= 60 end) assert(count(0, 200) > 500) w:close()",
      nullptr },
    { "too many different texts in one frame",
      "open { ui.canvas { on_frame = function(g) for i = 1, 4000 do g:text(i .. ' text', 0, 0, '#ffffff', { size = 90 "
      "}) end end } }",
      "too many different texts" },
    { "a size of text that is none",
      "open { ui.canvas { on_frame = function(g) g:text('a', 0, 0, '#ffffff', { size = 0 }) end } }",
      "the size of a text" },
    { "an align that is none",
      "open { ui.canvas { on_frame = function(g) g:text('a', 0, 0, '#ffffff', { align = 'top' }) end } }",
      "align must be" },
    { "places that are none",
      "local w w = open { ui.canvas { on_frame = function(g) g:rect(0 / 0, 0, 1, 1, '#ffffff') end } }",
      "places and sizes must be between" },
    { "a color that is none", "open { ui.canvas { on_frame = function(g) g:rect(0, 0, 1, 1, 'red') end } }",
      "a color is like" },
    { "a polygon with half a point",
      "open { ui.canvas { on_frame = function(g) g:polygon({ 1, 2, 3, 4, 5 }, '#ffffff') end } }",
      "two numbers for each" },
    { "a pop too many", "open { ui.canvas { on_frame = function(g) g:push() g:pop() g:pop() end } }",
      "there was no push" },
    { "a background that is none", "ui.canvas { background = 'black' }", "a color is like" },
    { "only a canvas has frames", "ui.button({ text = 'a' }):redraw()", "a button has no frames" },
};

// A function that fails in every frame would fill the log. It runs again when somebody asks for that
static void check_failure(Running *running) {
    static const char CODE[] =
        "local n, c, w = 0 c = ui.canvas { on_frame = function() n = n + 1 error('oh') end }\n"
        "w = ui.window({ title = 'x' }, { c }) time.sleep(0.3) local a = n c:redraw() time.sleep(0.1) local b = n\n"
        "c:on_frame(function() n = n + 1 end) time.sleep(0.1) test.note(a * 100 + b * 10 + (n > b + 1 and 1 or 0))\n"
        "w:close()";
    int  failures = running->scheduler.failures;
    char text[40];
    running_run(running, CODE);
    failures = running->scheduler.failures - failures;
    snprintf(text, sizeof(text), "%d failures, %lld", failures, g_note);
    check(failures == 2 && g_note == 121, "a function that fails is not called again and again", text);
}

int main(int argc, char **argv) {
    static const Package       PACKAGE = { .name = "canvas-test" };
    static const Module *const ALL[]   = { &ASYNC_MODULE, &GPU_MODULE, &TEST_MODULE, &TIME_MODULE, &UI_MODULE };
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
            check_failure(&running);
            check_growth(
                &running,
                "local n = 0 local w = ui.window({ title = 'x' }, { ui.canvas { on_frame = function(g) n = n + 1 "
                "g:rect(n, 0, 9, 9, '#ffffff') end } })\nwhile n < 2 do time.sleep(0) end w:close() "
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
