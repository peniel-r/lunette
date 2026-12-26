// The canvas in windows, on a desktop that nobody sees. Pixels are read back from the GPU
#include "ui/canvas.h"
#include "ui/keys.h"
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

// As if the mouse had moved, with its own numbers. Windows does not let programs send them
static CallStatus test_mouse_by(Call *call) {
    canvas_mouse_by(canvas_of(call)->control, call->arguments[0].number, call->arguments[1].number);
    return CALL_OK;
}

static CallStatus test_wheel(Call *call) {
    const Control *control = canvas_of(call)->control;
    POINT          at      = window_to_screen(newest(call), control->box.x + 5, control->box.y + 5);
    PostMessageW(newest(call)->handle, call->arguments[1].boolean ? WM_MOUSEHWHEEL : WM_MOUSEWHEEL,
                 MAKEWPARAM(0, (WORD)call->arguments[0].integer), MAKELPARAM(at.x, at.y));
    return CALL_OK;
}

// Moves the mouse to this place in the canvas
static CallStatus test_move(Call *call) {
    Control *control  = canvas_of(call)->control;
    newest(call)->hot = control; // Otherwise Windows would be asked for the real mouse, which is not there
    PostMessageW(newest(call)->handle, WM_MOUSEMOVE, 0,
                 point_of(newest(call), control->box.x + (float)call->arguments[0].number,
                          control->box.y + (float)call->arguments[1].number));
    return CALL_OK;
}

static const char SWAP[] = {
#embed "shaders/swap.dxil"
};
static const char VALUES[] = {
#embed "shaders/values.dxil"
};
static const char OTHER[] = {
#embed "shaders/other.dxil"
};
static const char VERTEX[] = {
#embed "../src/gpu/shaders/canvas_vertex.dxil"
};

static const Function FUNCTIONS[] = {
    { "mouse_by", test_mouse_by, "dx: number, dy: number", "", nullptr, "." },
    { "wheel", test_wheel, "delta: integer, sideways: boolean", "", nullptr, "." },
    { "move", test_move, "x: number, y: number", "", nullptr, "." },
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
#define KEYS                                                                                                           \
    "local W, LEFT, NUM4, ENTER, TAB, ESCAPE = { 87, 0x11 }, { 37, 0x14b }, { 37, 0x4b }, { 13, 0x1c }, { 9, 0xf }, "  \
    "{ "                                                                                                               \
    "27, 1 }\n"                                                                                                        \
    "local function down(k, again) test.message(0x100, k[1], k[2] << 16 | (again and 1 << 30 or 0) | 1) end\n"         \
    "local function up(k) test.message(0x101, k[1], k[2] << 16 | 3 << 30 | 1) end\n"
#define PIXEL                                                                                                          \
    "local function pixel(x, y) while test.is_running() do time.sleep(0) end return test.raw_pixel(x, y) end\n"
#define CHANNEL                                                                                                        \
    "local function count(c, least) while test.is_running() do time.sleep(0) end return test.raw_count(c, least) "     \
    "end\n"
#define UNTIL                                                                                                          \
    "local function until_true(f) local t = time.now() while not f() do time.sleep(0.005)\n"                           \
    "if time.now() - t > 5 then error('it takes too long', 2) end end end\n"

// A canvas of 200 x 100, `frame` waits until all that is wanted is shown
#define LAYOUT                                                                                                         \
    "local function canvas(f, more) local all = { width = 200, height = 100, background = '#000000', animated = "      \
    "false, on_frame = f } for k, v in pairs(more or {}) do all[k] = v end return ui.canvas(all) end\n"                \
    "local function frame() wait() repeat time.sleep(0.03) until test.shown() ~= 0 and not test.is_running() end\n"    \
    "local function is_at(p, x, y, width, height) local all = { p.x - x, p.y - y, p.width - width, p.height - "        \
    "height } for i = 1, 4 do if math.abs(all[i]) > 0.6 then error(('at %g, %g, %g x %g'):format(p.x, p.y, p.width, "  \
    "p.height), 2) end end end\n"

#define SHADERS                                                                                                        \
    "local function load(data) assert(fs.write(ROOT .. 'in/x.dxil', data)) return gpu.load_shader(ROOT .. "            \
    "'in/x.dxil') end local function shader(data) return assert(load(data)) end\n"

// Lua that makes PNG files, without compression
#define PNG                                                                                                            \
    "local function crc(s) local c = 0xffffffff for i = 1, #s do c = c ~ s:byte(i) for _ = 1, 8 do\n"                  \
    "c = c & 1 == 1 and c >> 1 ~ 0xedb88320 or c >> 1 end end return c ~ 0xffffffff end\n"                             \
    "local function chunk(kind, data) return string.pack('>I4', #data) .. kind .. data .. string.pack('>I4', "         \
    "crc(kind "                                                                                                        \
    ".. data)) end\n"                                                                                                  \
    "local function png(width, height, rows, claimed) local a, b = 1, 0 for i = 1, #rows do a = (a + rows:byte(i)) % " \
    "65521 b = (b + a) % 65521 end\n"                                                                                  \
    "return '\\x89PNG\\r\\n\\x1a\\n' .. chunk('IHDR', string.pack('>I4I4BBBBB', width, height, 8, 6, 0, 0, 0)) .. "    \
    "chunk('IDAT', '\\x78\\x01\\x01' .. string.pack('<I2I2', #rows, ~#rows & 0xffff) .. rows .. string.pack('>I4', b " \
    "<< "                                                                                                              \
    "16 | a)) .. chunk('IEND', '') end\n"                                                                              \
    "local FOUR = png(2, 2, '\\0\\xff\\0\\0\\xff\\0\\xff\\0\\xff\\0\\0\\0\\xff\\xff\\xff\\xff\\xff\\x80')\n"
#define JPEG "local JPEG = ('" JPEG_HEX "'):gsub('..', function(h) return string.char(tonumber(h, 16)) end)\n"

// 8 x 8 red pixels
#define JPEG_HEX                                                                                                       \
    "ffd8ffe000104a46494600010101006000600000ffdb0043000302020302020303030304030304050805050404050a070706"             \
    "080c0a0c0c0b0a0b0b0d0e12100d0e110e0b0b1016101113141515150c0f171816141812141514ffdb004301030404050405"             \
    "09050509140d0b0d141414141414141414141414141414141414141414141414141414141414141414141414141414141414"             \
    "1414141414141414ffc00011080008000803012200021101031101ffc4001f00000105010101010101000000000000000001"             \
    "02030405060708090a0bffc400b5100002010303020403050504040000017d01020300041105122131410613516107227114"             \
    "328191a1082342b1c11552d1f02433627282090a161718191a25262728292a3435363738393a434445464748494a53545556"             \
    "5758595a636465666768696a737475767778797a838485868788898a92939495969798999aa2a3a4a5a6a7a8a9aab2b3b4b5"             \
    "b6b7b8b9bac2c3c4c5c6c7c8c9cad2d3d4d5d6d7d8d9dae1e2e3e4e5e6e7e8e9eaf1f2f3f4f5f6f7f8f9faffc4001f010003"             \
    "0101010101010101010000000000000102030405060708090a0bffc400b51100020102040403040705040400010277000102"             \
    "031104052131061241510761711322328108144291a1b1c109233352f0156272d10a162434e125f11718191a262728292a35"             \
    "363738393a434445464748494a535455565758595a636465666768696a737475767778797a82838485868788898a92939495"             \
    "969798999aa2a3a4a5a6a7a8a9aab2b3b4b5b6b7b8b9bac2c3c4c5c6c7c8c9cad2d3d4d5d6d7d8d9dae2e3e4e5e6e7e8e9ea"             \
    "f2f3f4f5f6f7f8f9faffda000c03010002110311003f00f9d28a28afc30ff54cffd9"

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
    { "a PNG file, without smoothing",
      PNG PIXEL UNTIL
      "assert(fs.write(ROOT .. 'in/four.png', FOUR)) local p, n = assert(gpu.load_picture(ROOT .. 'in/four.png', "
      "false)), 0\n"
      "same(p:size()[1], 2) same(p:size()[2], 2) local w = open { ui.canvas { width = 100, height = 100, background = "
      "'#000000', on_frame = function(g)\n"
      "g:picture(p, 0, 0, 40, 40) g:picture(p, 50, 0, 40, 40, { from = { 1, 0, 1, 1 }, color = '#808080' }) "
      "g:picture(p, 50, 50) n = n + 1 end } }\n"
      "until_true(function() return n > 1 end) same(pixel(1, 1), '#ff0000') same(pixel(19, 19), '#ff0000') "
      "same(pixel(20, 19), '#00ff00')\n"
      "same(pixel(19, 20), '#0000ff') same(pixel(39, 39), '#808080') same(pixel(40, 40), '#000000') same(pixel(51, 1), "
      "'#008000')\n"
      "same(pixel(89, 39), '#008000') same(pixel(50, 50), '#ff0000') same(pixel(51, 50), '#00ff00') same(pixel(52, "
      "50), '#000000')\n"
      "same(test.shown(), 1) w:close()",
      nullptr },
    { "a JPEG file, turned",
      JPEG PIXEL UNTIL
      "assert(fs.write(ROOT .. 'in/red.jpg', JPEG)) local p, n = assert(gpu.load_picture(ROOT .. 'in/red.jpg')), 0\n"
      "local w = open { ui.canvas { width = 100, height = 100, background = '#000000', on_frame = function(g)\n"
      "g:move(50, 50) g:rotate(45) g:picture(p, -20, -20, 40, 40) n = n + 1 end } } until_true(function() return n > 1 "
      "end)\n"
      "same(pixel(50, 26), '#fe0000') same(pixel(35, 35), '#000000') w:close()",
      nullptr },
    { "files that are no pictures",
      PNG
      "local function refused(what, code, ...) local p, e = gpu.load_picture(...) if p or e.code ~= code then "
      "error(what .. ': ' .. tostring(e and e.code .. e.message), 2) end end\n"
      "refused('a folder that is not granted', 'denied', ROOT .. 'out/x.png') refused('missing', 'not_found', ROOT "
      ".. 'in/none.png')\n"
      "local function try(data) assert(fs.write(ROOT .. 'in/x.png', data)) return gpu.load_picture(ROOT .. "
      "'in/x.png') end\n"
      "for _, data in ipairs { '', 'text', 'BM' .. ('x'):rep(100), 'GIF89a' .. ('x'):rep(100) } do local p, e = "
      "try(data) assert(not p and e.code == 'invalid') end\n"
      "local p, e = try(png(100000, 100000, 'x')) assert(not p and e.code == 'too_large', e and e.message)\n"
      "p, e = try(png(16384, 16384, 'x')) assert(not p, 'more memory than there is')\n"
      "for i = 1, #FOUR - 1, 10 do p, e = try(FOUR:sub(1, i)) assert(p or e.code == 'invalid', e and e.message) end",
      nullptr },
    { "damaged pictures",
      PNG JPEG
      "math.randomseed(7) local loaded, refused = 0, 0 for i = 1, 300 do local data = i % 2 == 0 and FOUR or "
      "JPEG for _ = 1, math.random(4) do\n"
      "local at = math.random(#data) data = data:sub(1, at - 1) .. string.char(math.random(0, 255)) .. "
      "data:sub(at + 1) end\n"
      "assert(fs.write(ROOT .. 'in/x', data)) local p, e = gpu.load_picture(ROOT .. 'in/x') if p then loaded = "
      "loaded + 1 p:close() else refused = refused + 1 end end\n"
      "assert(loaded > 10 and refused > 10, loaded .. ' ' .. refused)",
      nullptr },
    { "writing into a picture",
      PIXEL UNTIL
      "local p, b, n = assert(gpu.picture(4, 4, false)), buffer.new('u8', 16), 0 local w = open { ui.canvas { width = "
      "100, height = 100, background = '#000000', on_frame = function(g)\n"
      "g:picture(p, 0, 0, 40, 40) n = n + 1 end } } until_true(function() return n > 1 end) same(pixel(15, 15), "
      "'#000000') same(test.shown(), 1)\n"
      "for i = 1, 16, 4 do b:set(i, 255) b:set(i + 3, 128) end assert(p:write(b, 1, 1, 2, 2)) local a = n "
      "until_true(function() return n > a + 1 end)\n"
      "same(pixel(5, 5), '#000000') same(pixel(10, 10), '#800000') same(pixel(29, 29), '#800000') same(pixel(30, 30), "
      "'#000000') same(test.shown(), 2) w:close()",
      nullptr },
    { "many writes without a frame",
      "local p, b = assert(gpu.picture(512, 512)), buffer.new('u8', 512 * 512 * 4) b:fill(9) for _ = 1, 100 do "
      "assert(p:write(b)) end local q, c = assert(gpu.picture(8, 8)), buffer.new('u8', 256)\n"
      "for _ = 1, 2000 do assert(q:write(c)) end",
      nullptr },
    { "a picture that is closed in the frame that shows it",
      PIXEL UNTIL
      "local n, b = 0, buffer.new('u8', 4) b:fill(255) local w = open { ui.canvas { animated = false, background = "
      "'#000000', on_frame = function(g)\n"
      "local p = assert(gpu.picture(1, 1)) assert(p:write(b)) g:picture(p, 0, 0, 50, 50) p:close() collectgarbage() n "
      "= n + 1 end } }\n"
      "until_true(function() return n > 0 end) same(pixel(20, 20), '#ffffff') w:close()",
      nullptr },
    { "a closed picture is not drawn",
      "local p = assert(gpu.picture(1, 1)) p:close() open { ui.canvas { on_frame = function(g) g:picture(p, 0, 0) end "
      "} "
      "}",
      "it is closed" },
    { "pictures are lost with the device",
      UNTIL
      "local p, n = assert(gpu.picture(1, 1)), 0 local w = open { ui.canvas { on_frame = function(g) g:picture(p, "
      "0, 0) n = n + 1 end } } until_true(function() return n > 1 end)\n"
      "same(p:is_lost(), false) test.lose() same(p:is_lost(), true) local ok, e = p:write(buffer.new('u8', 4)) "
      "assert(not ok and e.code == 'lost') local a = n until_true(function() return n > a + 2 end)\n"
      "p:close() w:close()",
      nullptr },
    { "a shader changes what is drawn, and keeps the edges",
      PNG PIXEL UNTIL SHADERS
      "local s, n = shader(SWAP), 0 assert(fs.write(ROOT .. 'in/four.png', FOUR)) local p = "
      "assert(gpu.load_picture(ROOT .. 'in/four.png', false))\n"
      "local w = open { ui.canvas { width = 100, height = 100, background = '#000000', on_frame = function(g) g:push() "
      "g:shader(s) g:rect(0, 0, 40, 40, '#ff8000', 20) g:picture(p, 50, 0, 40, 40) g:pop() g:rect(0, 50, 9, 9, "
      "'#ff8000') g:shader(s) g:rect(20, 50, 9, 9, '#ff8000') g:shader() g:rect(40, 50, 9, 9, '#ff8000') n = n + 1 end "
      "} } until_true(function() return n > 1 end)\n"
      "same(pixel(20, 20), '#0080ff') same(pixel(1, 1), '#000000') same(pixel(51, 1), '#0000ff') same(pixel(51, 39), "
      "'#ff0000') same(pixel(4, 54), '#ff8000') same(pixel(24, 54), '#0080ff') same(pixel(44, 54), '#ff8000') "
      "w:close()",
      nullptr },
    { "the numbers of a shader",
      PIXEL UNTIL SHADERS
      "local s, n, all = shader(VALUES), 0, {} for i = 1, 16 do all[i] = 0 end all[1], all[6], all[16] = 1, 0.2, 0.6\n"
      "local w = open { ui.canvas { width = 100, height = 100, on_frame = function(g) g:shader(s, all) g:rect(0, 0, "
      "100, "
      "50, '#ffffff') g:shader(s, { 0.4 }) g:rect(0, 50, 100, 50, '#ffffff') n = n + 1 end } } until_true(function() "
      "return n > 1 end)\n"
      "same(pixel(9, 9), '#ff3399') same(pixel(9, 60), '#660000') same(pixel(80, 20):sub(1, 5), '#cd34') test.dpi(192) "
      "local a = n until_true(function() return n > a + 1 end) same(pixel(160, 40):sub(1, 5), '#cd34') w:close()",
      nullptr },
    { "a shader that is closed while it is used",
      PIXEL UNTIL SHADERS
      "local n = 0 local a = shader(SWAP) local w = open { ui.canvas { background = '#000000', on_frame = "
      "function(g) "
      "if a then g:shader(a) a:close() a = nil g:rect(0, 0, 9, 9, '#ff0000') end n = n + 1 end } } "
      "until_true(function() return n > 3 end) w:close()",
      nullptr },
    { "shaders are lost with the device",
      UNTIL SHADERS
      "local s, n = shader(SWAP), 0 local w = open { ui.canvas { on_frame = function(g) g:shader(s) g:rect(0, 0, 9, 9, "
      "'#ff0000') n = n + 1 end } } until_true(function() return n > 1 end) same(s:is_lost(), false) test.lose() "
      "same(s:is_lost(), true) local a = n until_true(function() return n > a + 2 end) s:close() w:close()",
      nullptr },
    { "files that are no shaders",
      SHADERS
      "local function refused(data, code, what) local s, e = load(data) if s or e.code ~= code then error(what .. ': ' "
      ".. "
      "tostring(e and e.code .. e.message), 2) end return e.message end\n"
      "refused('', 'invalid', 'empty') refused('text', 'invalid', 'text') refused(('x'):rep(5000), 'invalid', 'x') "
      "refused('DXBC' .. ('\\0'):rep(100), 'invalid', 'zeros')\n"
      "assert(refused(VERTEX, 'invalid', 'vertex'):find('pixel shader')) refused(OTHER, 'invalid', 'other registers') "
      "refused(SWAP .. 'x', 'invalid', 'longer') refused(SWAP:sub(1, 4) .. ('\\0'):rep(16) .. SWAP:sub(21), 'invalid', "
      "'not signed')\n"
      "for i = 0, #SWAP - 1, 10 do refused(SWAP:sub(1, i), 'invalid', 'cut at ' .. i) end\n"
      "refused(('x'):rep(1024 * 1024 + 1), 'too_large', 'large') local s, e = gpu.load_shader(ROOT .. 'out/x.dxil') "
      "assert(not s and e.code == 'denied')",
      nullptr },
    { "17 numbers for a shader",
      SHADERS
      "local s = shader(SWAP) open { ui.canvas { on_frame = function(g) g:shader(s, { 1, 2, 3, 4, 5, 6, 7, 8, 9, "
      "10, 11, 12, 13, 14, 15, 16, 17 }) end } }",
      "at most 16 numbers" },
    { "a part outside of the picture",
      "local p = assert(gpu.picture(4, 4)) open { ui.canvas { on_frame = function(g) g:picture(p, 0, 0, 9, 9, { from = "
      "{ 2, 2, 3, 1 } }) end } }",
      "not inside of the picture" },
    { "a buffer of another kind", "gpu.picture(1, 1):write(buffer.new('f32', 4))", "must be of u8" },
    { "a buffer of another size", "gpu.picture(2, 2):write(buffer.new('u8', 15))", "need 16 numbers, not 15" },
    { "writing outside", "gpu.picture(2, 2):write(buffer.new('u8', 16), 1, 0, 2, 2)", "not inside of the picture" },
    { "a size of a picture that is none", "gpu.picture(0, 4)", "1 to 16,384" },
    { "keys go to the canvas that was clicked",
      KEYS
      "local log, c = {} c = ui.canvas { on_key = function(key, down) log[#log + 1] = key .. (down and '+' or '-') "
      "end } local w = open { ui.button { text = 'a' }, c }\n"
      "down(W) wait() same(#log, 0) test.click('#16') wait() down(W) wait() same(c:is_down('W'), true) down(W, "
      "true) down(W, true) wait() up(W) wait()\n"
      "same(c:is_down('W'), false) same(table.concat(log, ' '), 'W+ W-') up(W) down(LEFT) up(LEFT) down(NUM4) "
      "up(NUM4) wait() same(table.concat(log, ' '), 'W+ W- Left+ Left- Num4+ Num4-') w:close()",
      nullptr },
    { "Tab leaves the canvas, and Enter does not press the default button",
      KEYS
      "local n, pressed = 0, 0 local w = open { ui.canvas { on_key = function() n = n + 1 end }, ui.button { text = "
      "'a', default = true, on_click = function() pressed = pressed + 1 end } }\n"
      "test.click('#16') wait() down(ENTER) up(ENTER) wait() same(n, 2) same(pressed, 0) test.key('Tab') down(W) "
      "up(W) wait() same(n, 2) test.key('Shift+Tab') down(W) up(W) wait() same(n, 4) w:close()",
      nullptr },
    { "one that wants no keys has no focus",
      KEYS
      "local pressed = 0 local w = open { ui.canvas { on_button = function() end }, ui.button { text = 'a', on_click "
      "= function() pressed = pressed + 1 end } }\n"
      "test.click('#16') wait() test.key('Space') wait() same(pressed, 1) w:close()",
      nullptr },
    { "text for the canvas",
      "local all = '' local w = open { ui.canvas { on_text = function(t) all = all .. t .. '|' end } } "
      "test.click('#16') "
      "test.type('aä😀\\r') wait() wait() same(all, 'a|ä|😀|') w:close()",
      nullptr },
    { "buttons of the mouse and where it is",
      KEYS
      "local log, c = {} c = ui.canvas { width = 100, height = 80, on_button = function(b, down, x, y) log[#log + 1] "
      "= ('%s%s %.0f,%.0f'):format(b, down and '+' or '-', x, y) end }\n"
      "local w = open { ui.button { text = 'a' }, c } test.click('#16', 10, 20) wait() same(table.concat(log, ' '), "
      "'left+ 10,20 left- 10,20') same(c:pointer()[1], 10) same(c:pointer()[2], 20)\n"
      "test.dpi(144) log = {} test.click('#16', 10, 20) wait() same(table.concat(log, ' '), 'left+ 10,20 left- "
      "10,20')\n"
      "log = {} test.message(0x204, 2, 0) wait() same(#log, 0) test.move(30, 30) wait() w:close()",
      nullptr },
    { "a button that is held keeps the mouse, until Windows takes it",
      KEYS
      "local log, c = {} c = ui.canvas { width = 100, height = 80, on_button = function(b, down) log[#log + 1] = b .. "
      "(down and '+' or '-') end }\n"
      "local w = open { c } local p = test.place() local at = (p[2] + 5) * 65536 + p[1] + 5\n"
      "test.message(0x201, 1, at) test.message(0x207, 1, at) wait() same(c:is_down('MouseLeft'), true) "
      "same(c:is_down('MouseMiddle'), true) test.message(0x202, 0, 0) wait() same(table.concat(log, ' '), 'left+ "
      "middle+ left-')\n"
      "test.message(0x215, 0, 0) wait() same(table.concat(log, ' '), 'left+ middle+ left- middle-') w:close()",
      nullptr },
    { "many moves become few, and nothing is lost",
      KEYS
      "local n, x, sum = 0, 0, 0 local w = open { ui.canvas { width = 300, on_move = function(ax, _, dx) n, x, sum = n "
      "+ 1, ax, sum + dx end } }\n"
      "test.move(1, 1) wait() for i = 1, 200 do test.move(i + 1, 1) end wait() wait() same(math.floor(x + 0.5), 201) "
      "same(math.floor(sum + 0.5), 200) assert(n < 150, n) w:close()",
      nullptr },
    { "the wheel of the mouse",
      "local x, y = 0, 0 local w = open { ui.canvas { on_wheel = function(dx, dy) x, y = x + dx, y + dy end } } "
      "test.wheel(-120, false) test.wheel(-60, false) test.wheel(120, true) wait() same(y, 1.5) same(x, 1) w:close()",
      nullptr },
    { "everything is let go with the focus",
      KEYS
      "local log, c = {} c = ui.canvas { on_key = function(k, down) log[#log + 1] = k .. (down and '+' or '-') end } "
      "local w = open { ui.button { text = 'a' }, c }\n"
      "same(c:capture_mouse(true), false) test.message(7, 0, 0) test.click('#16') wait() same(c:capture_mouse(true), "
      "true) same(c:is_mouse_captured(), true) down(W) wait() test.message(8, 0, 0) wait()\n"
      "same(table.concat(log, ' '), 'W+ W-') same(c:is_down('W'), false) same(c:is_mouse_captured(), false) "
      "same(c:capture_mouse(true), false) w:close()",
      nullptr },
    { "also when it is hidden",
      KEYS
      "local log, c = {} c = ui.canvas { on_key = function(k, down) log[#log + 1] = k .. (down and '+' or '-') end } "
      "local w = open { c, ui.button { text = 'a' } } test.message(7, 0, 0) test.click('#16') down(W) wait()\n"
      "same(c:capture_mouse(true), true) c:set_hidden(true) test.update() wait() same(table.concat(log, ' '), 'W+ "
      "W-') same(c:is_mouse_captured(), false) w:close()",
      nullptr },
    { "Escape frees the mouse, and Tab is a key until then",
      KEYS
      "local log, sum, c = {}, 0 c = ui.canvas { on_key = function(k, down) log[#log + 1] = k .. (down and '+' or "
      "'-') end, on_move = function(_, _, dx, dy) sum = sum + dx + dy end }\n"
      "local w = open { c, ui.button { text = 'a' } } test.message(7, 0, 0) test.click('#16', 5, 5) wait() "
      "same(c:capture_mouse(true), true) test.mouse_by(10, 5) test.mouse_by(1, 1) test.move(90, 90) wait() same(sum, "
      "17) same(c:pointer()[1], 5)\n"
      "down(TAB) up(TAB) down(ESCAPE) up(ESCAPE) wait() same(table.concat(log, ' '), 'Tab+ Tab-') "
      "same(c:is_mouse_captured(), false) down(ESCAPE) up(ESCAPE) wait() same(log[3], 'Escape+') w:close()",
      nullptr },
    { "boxes of a layout, and where they are",
      PIXEL LAYOUT
      "local places local c = canvas(function(g) places = g:layout { row = true, padding = 10, gap = 10,\n"
      "{ id = 'a', width = 30, height = 20, background = '#ff0000' },\n"
      "{ id = 'b', width = 'grow', height = 'grow', padding = 5, background = '#00ff00',\n"
      "{ id = 'c', width = 10, height = 10, background = '#0000ff' } } } end) local w = open { c } frame()\n"
      "is_at(places.a, 10, 10, 30, 20) is_at(places.b, 50, 10, 140, 80) is_at(places.c, 55, 15, 10, 10)\n"
      "same(pixel(20, 20), '#ff0000') same(pixel(100, 80), '#00ff00') same(pixel(60, 20), '#0000ff') "
      "same(pixel(5, 5), '#000000') w:close()",
      nullptr },
    { "a layout in a part of the canvas, and two of them",
      PIXEL LAYOUT
      "local one, two, three local c = canvas(function(g) one = g:layout({ id = 'x', background = '#ff0000' }, 50, "
      "20, 100, 30)\n"
      "two = g:layout({ id = 'x' }, 50, 20) g:move(10, 10) g:scale(2) three = g:layout { id = 'x', width = 20, height "
      "= 'fit', { height = 7 } } end)\n"
      "local w = open { c } frame() is_at(one.x, 50, 20, 100, 30) is_at(two.x, 50, 20, 150, 80) is_at(three.x, 0, 0, "
      "20, 7) same(pixel(60, 30), '#ff0000') same(pixel(45, 30), '#000000') w:close()",
      nullptr },
    { "the edge and the corners of a box",
      PIXEL LAYOUT
      "local c = canvas(function(g) g:layout { background = '#ff0000', border = '#0000ff', line = 4, radius = 20 } "
      "end) local w = open { c } frame()\n"
      "same(pixel(1, 50), '#0000ff') same(pixel(5, 50), '#ff0000') same(pixel(0, 0), '#000000') w:close()",
      nullptr },
    { "texts of a layout",
      PIXEL CHANNEL LAYOUT
      "local places, size local c = canvas(function(g) size = g:text_size('Hello', { size = 20, bold = true })\n"
      "places = g:layout { color = '#ff0000', size = 20, bold = true, { id = 'a', text = 'Hello' }, { id = 'b', color "
      "= '#0000ff', width = 40, size = 10, bold = false, text = 'some words that wrap' } } end) local w = open { c } "
      "frame()\n"
      "is_at(places.a, 0, 0, size[1], size[2]) assert(places.b.height > 25 and places.b.y == places.a.height)\n"
      "assert(count(0, 200) > 50) assert(count(2, 200) > 20) same(count(1, 100), 0) w:close()",
      nullptr },
    { "texts without a color have the one of the window",
      CHANNEL LAYOUT
      "local c = canvas(function(g) g:layout { text = 'Hello', size = 30 } end) c:on_frame(function(g) g:rect(0, 0, "
      "200, 100, '#808080') g:layout { text = 'Hello', size = 30 } end) local w = open { c } frame()\n"
      "assert(count(0, 200) > 50 or 200 * 100 - count(0, 60) > 50) w:close()",
      nullptr },
    { "a picture in a box",
      PIXEL LAYOUT PNG
      "assert(fs.write(ROOT .. 'in/four.png', FOUR)) local p = assert(gpu.load_picture(ROOT .. 'in/four.png', false)) "
      "local places\n"
      "local c = canvas(function(g) places = g:layout { { id = 'a', picture = p }, { id = 'b', picture = p, width = "
      "40 }, { id = 'c', picture = p, height = 10 }, { id = 'd', picture = p, width = 10, height = 8 } } end) local w "
      "= open { c } frame()\n"
      "is_at(places.a, 0, 0, 2, 2) is_at(places.b, 0, 2, 40, 40) is_at(places.c, 0, 42, 10, 10) is_at(places.d, 0, "
      "52, 10, 8) same(pixel(10, 12), '#ff0000') same(pixel(30, 12), '#00ff00') w:close()",
      nullptr },
    { "a box under the mouse",
      PIXEL LAYOUT
      "local n = 0 local c = canvas(function(g) n = n + 1 g:layout { row = true, { width = 50, height = 50, "
      "background = '#ff0000', hover = '#00ff00', { width = 20, height = 20, background = '#0000ff' } }, { width = "
      "50, height = 50, hover = '#ffffff' } } end) local w = open { c } frame()\n"
      "same(pixel(40, 40), '#ff0000') test.move(40, 40) frame() same(pixel(40, 40), '#00ff00') local before = n\n"
      "test.move(41, 41) test.move(10, 10) wait() time.sleep(0.05) same(n, before) same(pixel(40, 40), '#00ff00')\n"
      "test.move(60, 10) frame() same(pixel(40, 40), '#ff0000') same(pixel(60, 10), '#ffffff')\n"
      "test.message(0x2A3, 0, 0) frame() same(pixel(60, 10), '#000000') w:close()",
      nullptr },
    { "a box that appears under the mouse",
      PIXEL LAYOUT
      "local on = false local c = canvas(function(g) if on then g:layout { background = '#ff0000', hover = '#00ff00' "
      "} end end) local w = open { c } frame() test.move(10, 10) wait() on = true c:redraw() frame() frame()\n"
      "same(pixel(10, 10), '#00ff00') w:close()",
      nullptr },
    { "clicks on boxes",
      LAYOUT
      "local log = {} local function say(t) return function(...) same(select('#', ...), 0) log[#log + 1] = t end end\n"
      "local c = canvas(function(g) g:layout { { height = 30, width = 100, on_click = say('a'), { text = 'inside' } "
      "}, { height = 30, width = 100, background = '#ff0000', on_click = say('b'), { width = 20, height = 20, "
      "on_click = say('c') } } } end, { "
      "on_button = function(b, down) log[#log + 1] = b .. (down and '+' or '-') end })\nlocal w = open { c } frame()\n"
      "test.click('#16', 5, 5) test.click('#16', 90, 40) test.click('#16', 5, 35) test.click('#16', 5, 80) wait() "
      "same(table.concat(log, ' '), 'a b c left+ left-')\n"
      "log = {} local p = test.place() local function at(x, y) return (p[2] + y) * 65536 + p[1] + x end\n"
      "test.message(0x201, 1, at(5, 5)) test.message(0x202, 0, at(5, 80)) test.message(0x201, 1, at(5, 80)) "
      "test.message(0x202, 0, at(5, 5)) wait() same(table.concat(log, ' '), 'left+ left-')\n"
      "log = {} test.message(0x201, 1, at(5, 5)) test.message(0x215, 0, 0) test.message(0x202, 0, at(5, 5)) wait() "
      "same(#log, 0) w:close()",
      nullptr },
    { "a click reaches only what is on top",
      LAYOUT
      "local log = {} local function say(t) return function() log[#log + 1] = t end end local cover = '#ff0000'\n"
      "local c = canvas(function(g) g:layout { on_click = say('under') } g:layout({ background = cover, { text = 'x' "
      "} }, 0, 0, 50, 50) end) local w = open { c } frame()\n"
      "test.click('#16', 10, 10) test.click('#16', 60, 10) wait() same(table.concat(log, ' '), 'under') cover = nil "
      "c:redraw() frame() test.click('#16', 10, 10) wait() same(#log, 2) w:close()",
      nullptr },
    { "the function that belongs to the last frame is called",
      LAYOUT
      "local n, got = 0 local c = canvas(function(g) n = n + 1 local mine = n g:layout { on_click = function() got = "
      "mine end } end, { animated = true }) local w = open { c } frame() for _ = 1, 10 do got = nil test.click('#16', "
      "5, 5) "
      "wait() assert(got and got >= n - 3, got) time.sleep(0.02) end w:close()",
      nullptr },
    { "clicks in a layout that is turned",
      LAYOUT
      "local log = {} local c = canvas(function(g) g:move(100, 20) g:rotate(90) g:scale(2) g:layout({ { width = 20, "
      "height = 10, on_click = function() log[#log + 1] = 'x' end } }, 0, 0, 30, 30) end) local w = open { c } "
      "frame()\n"
      "test.click('#16', 90, 50) wait() same(#log, 1) test.click('#16', 110, 50) test.click('#16', 90, 70) "
      "test.click('#16', 70, 50) wait() same(#log, 1) w:close()",
      nullptr },
    { "a box that scrolls",
      PIXEL LAYOUT
      "local places, wheel, rows = {}, 0, 10 local c = canvas(function(g) local list = { id = 'list', scroll = true, "
      "width = 100, height = 60 }\n"
      "for i = 1, rows do list[i] = { id = i .. '', height = 20, width = 'grow', background = i % 2 == 0 and "
      "'#ff0000' or '#0000ff' } end places = g:layout { padding = 10, list } end, { "
      "on_wheel = function(_, dy) wheel = wheel + dy end })\nlocal w = open { c } frame() is_at(places.list, 10, 10, "
      "100, "
      "60) is_at(places['1'], 10, 10, 100, 20) same(pixel(20, 15), '#0000ff') same(pixel(20, 75), '#000000')\n"
      "test.move(20, 20) wait() test.wheel(-120, false) frame() local y = places['1'].y assert(y < 10, y) "
      "same(pixel(20, 5), '#000000')\n"
      "for _ = 1, 20 do test.wheel(-120, false) end frame() is_at(places['10'], 10, 50, 100, 20) same(pixel(20, 75), "
      "'#000000') same(pixel(20, 60), '#ff0000') same(wheel, 0)\n"
      "rows = 4 c:redraw() frame() is_at(places['4'], 10, 50, 100, 20) for _ = 1, 20 do test.wheel(120, false) end "
      "frame() is_at(places['1'], 10, 10, 100, 20) test.move(150, 20) wait() test.wheel(120, false) wait() "
      "same(wheel, -1) w:close()",
      nullptr },
    { "boxes that scroll in each other, and one that forgets",
      LAYOUT
      "local places, on = {}, true local c = canvas(function(g) places = g:layout { id = 'outer', scroll = true, "
      "on and { id = 'inner', scroll = true, width = 100, height = 50, { id = 'a', height = 70 } } or { height = 50 "
      "}, { id = 'b', height = 100 } } end) local w = open { c } frame() is_at(places.a, 0, 0, 0, 70)\n"
      "test.move(10, 10) wait() for _ = 1, 3 do test.wheel(-120, false) end frame() same(places.a.y - "
      "places.inner.y, -20) is_at(places.inner, 0, -50, 100, 50)\n"
      "test.wheel(120, false) frame() is_at(places.inner, 0, 0, 100, 50) same(places.a.y, -20) test.wheel(120, "
      "false) frame() is_at(places.a, 0, 0, 0, 70)\n"
      "test.wheel(-120, false) frame() same(places.a.y, -20) on = false c:redraw() frame() on = true c:redraw() "
      "frame() is_at(places.a, 0, 0, 0, 70) w:close()",
      nullptr },
    { "what scrolls out of sight hears no clicks",
      LAYOUT
      "local n = 0 local c = canvas(function(g) g:layout { { scroll = true, width = 100, height = 30, { width = 50, "
      "height = 90, on_click = function() n = n + 1 end } } } end) local w = open { c } frame() test.click('#16', 5, "
      "20) test.click('#16', 5, 40) wait() same(n, 1) w:close()",
      nullptr },
    { "wrong boxes, by their place",
      LAYOUT
      "local function reason(box) local e local c = canvas(function(g) local ok, why = pcall(g.layout, g, box) e = "
      "ok and 'accepted' or tostring(why) end) local w = open { c } frame() w:close() return e end\n"
      "for _, try in ipairs { { { { width = 'wide' } }, 'box[1].width must be a number, \"grow\" or \"fit\"' }, { { "
      "{}, { {}, { background = 'red' } } }, 'box[2][2].background: a color is like' }, { { { colour = 1 } }, 'box[1] "
      "has no field' }, { { { text = 'a', {} } }, 'box[1] has a text, so it cannot have boxes' }, { { { width = -1 } "
      "}, 'box[1]: sizes must be' }, { { align = 'middle' }, 'box.align must be' }, { { valign = 'left' }, "
      "'box.valign must be' }, { { { padding = 0/0 } }, 'box[1]: padding and gap' }, { { { id = 'a' }, { id = 'a' } "
      "}, 'two boxes have the id \"a\"' }, { { { scroll = true, height = 'fit' } }, 'box[1]: a box that scrolls' }, "
      "{ { { radius = -1, background = '#ff0000' } }, 'box[1]: a size must not be negative' }, { { { text = 'a', "
      "size = 0 } }, 'box[1]: the size of a text' }, { { { width = 1e9 } }, 'box[1]: sizes must be' }, { { hover = 'x' "
      "}, 'box.hover: a color' }, { { border = '' }, 'box.border: a color' }, { { color = '' }, 'box.color: a color' "
      "}, { 3, 'box must be Box, got number' }, { { { text = 'a', scroll = true } }, 'box[1] has a text' } } do\n"
      "local got = reason(try[1]) assert(got:find(try[2], 1, true), got) end\n"
      "local many = {} for i = 1, 2001 do many[i] = {} end assert(reason(many):find('at most 2,000 boxes')) "
      "assert(reason { text = ('a\\n'):rep(9000) }:find('8,000 lines'))",
      nullptr },
    { "a layout that fails leaves the painter as it was",
      LAYOUT
      "local all = {} local c = canvas(function(g) g:rotate(45) for i = 1, 100 do all[i] = tostring(select(2, "
      "pcall(g.layout, g, { { scroll = true, height = 10, {} } }))) end all[101] = tostring(select(2, pcall(g.pop, "
      "g))) end)\n"
      "local w = open { c } frame() assert(all[100]:find('box[1]: a clip cannot be rotated', 1, true), all[100]) "
      "assert(all[101]:find('there was no push')) w:close()",
      nullptr },
    { "a layout after its frame",
      LAYOUT "local kept local c = canvas(function(g) kept = g end) local w = open { c } "
             "frame() w:close() kept:layout {}",
      "it is closed" },
    { "a layout of a thousand boxes with texts",
      LAYOUT
      "local places local c = canvas(function(g) local rows = { scroll = true } for i = 1, 333 do rows[i] = { id = i "
      ".. '', row = true, width = 'grow', gap = 5, on_click = function() end, { text = 'row ' .. i }, { width = "
      "'grow' } } end places = g:layout(rows) end) local w = open { c } frame() assert(places['333'].y > 3000) "
      "w:close()",
      nullptr },
    { "a layout with a picture that is closed",
      LAYOUT PNG
      "assert(fs.write(ROOT .. 'in/four.png', FOUR)) local p = assert(gpu.load_picture(ROOT .. 'in/four.png')) "
      "p:close() local e local c = canvas(function(g) e = select(2, pcall(g.layout, g, { { picture = p } })) end) "
      "local w = open { c } frame() assert(tostring(e):find('box[1].picture must be Picture', 1, true), e) w:close()",
      nullptr },
    { "a slider that is let go over a canvas",
      "local n, c = 0 c = ui.canvas { width = 200, height = 100, on_button = function() n = n + 1 end }\n"
      "local s = ui.slider { min = 0, max = 100, value = 0 } local w = open { s, c } wait() local p = test.place() "
      "local over = (p[2] + 20) * 65536 + p[1] + 50\n"
      "test.message(0x201, 1, (p[2] - 20) * 65536 + p[1] + 50) test.message(0x200, 1, over) wait() local before = "
      "s:value() assert(before > 0) test.message(0x207, 1, over) test.message(0x202, 0, over) test.message(0x200, 0, "
      "over + 90) wait() same(s:value(), before) same(n, 0) w:close()",
      nullptr },
    { "a disabled canvas hears nothing",
      "local n = 0 local function f() n = n + 1 end local w = open { ui.canvas { disabled = true, on_button = f, "
      "on_move "
      "= f, on_wheel = f, on_key = f } } test.click('#16', 5, 5) test.wheel(120, false) test.move(9, 9) wait() same(n, "
      "0) w:close()",
      nullptr },
    { "both Shift keys, of which Windows tells only one end",
      KEYS "local c = ui.canvas { on_key = function() end } local w = open { c } test.click('#16') down { 16, 0x2a } "
           "down { 16, 0x36 } wait() same(c:is_down('LeftShift'), true) same(c:is_down('RightShift'), true) up { 16, "
           "0x36 } wait() same(c:is_down('LeftShift'), false) same(c:is_down('RightShift'), false) w:close()",
      nullptr },
    { "a key that is none", "ui.canvas({}):is_down('w')", "there is no key 'w'" },
    { "only a canvas has a mouse", "ui.button({ text = 'a' }):pointer()", "a button has no mouse" },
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

static void check_keys(void) {
    int count = 0, wrong = -1;
    for (int code = 0; code < KEY_COUNT; code++) {
        if (key_name(code) != nullptr) {
            count++;
            wrong = key_find(text_of(key_name(code))) == code ? wrong : code;
        }
    }
    check(count > 100 && wrong < 0, "each key has a name of its own", key_name(wrong < 0 ? 0 : wrong));
    check(key_find(text_of("w")) == -1 && key_find(text_of("")) == -1, "there are no others", "there are");
}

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
    static const Module *const ALL[] = { &ASYNC_MODULE, &BUFFER_MODULE, &FS_MODULE, &GPU_MODULE,
                                         &TEST_MODULE,  &TIME_MODULE,   &UI_MODULE };
    constexpr size_t           COUNT = sizeof(SCRIPTS) / sizeof(SCRIPTS[0]);
    static Script              all[COUNT];
    Running                    running;
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (!leave_desktop()) {
        check(false, "a desktop that nobody sees", "Windows does not give one");
        return test_end();
    }
    CloseHandle(CreateThread(nullptr, 0, end_test, nullptr, 0, nullptr));
    add_prelude(SCRIPTS, all, COUNT);
    check_keys();
    static char in[700];
    check(root_create() && command("mkdir \"%s\"", root_path("in", true)), "a folder for the tests", "there is none");
    snprintf(in, sizeof(in), "%s/in", g_root);
    Text    folder   = text_of(in);
    Grant   grants[] = { { .capability = "fs.read", .values = &folder, .count = 1 },
                         { .capability = "fs.write", .values = &folder, .count = 1 },
                         { .capability = "gpu.shaders", .is_all = true } };
    Package package  = { .name = "canvas-test", .grants = grants, .grant_count = 3 };
    if (running_start_with(&running, &package, ALL, 7)) {
        g_app        = &running.app;
        lua_State *L = host_state(running.host);
        lua_pushfstring(L, "%s/", g_root);
        lua_setglobal(L, "ROOT");
        lua_pushlstring(L, SWAP, sizeof(SWAP));
        lua_setglobal(L, "SWAP");
        lua_pushlstring(L, VALUES, sizeof(VALUES));
        lua_setglobal(L, "VALUES");
        lua_pushlstring(L, OTHER, sizeof(OTHER));
        lua_setglobal(L, "OTHER");
        lua_pushlstring(L, VERTEX, sizeof(VERTEX));
        lua_setglobal(L, "VERTEX");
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
        if (argc < 2) {
            check_growth(&running,
                         "local c, n = nil, 0 c = ui.canvas { on_frame = function(g) n = n + 1 g:layout { scroll = "
                         "true, { text = 'row ' .. n, on_click = function() c:redraw() end } } end } local w = "
                         "ui.window({ title = 'x' }, { c })\nwhile n < 3 do time.sleep(0) end w:close() c = nil "
                         "collectgarbage()",
                         60, 360); // With 120, what the driver keeps for a while looks like a leak now and then
        }
        run_script(&running, &(Script){ "garbage is collected", "collectgarbage() collectgarbage()", nullptr });
        running_check(&running, nullptr, 0); // That no memory is left
    }
    running_stop(&running);
    root_remove();
    for (size_t i = 0; i < COUNT; i++) {
        free((char *)all[i].code);
    }
    return test_end();
}
