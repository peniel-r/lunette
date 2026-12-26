// Windows and controls, on a desktop that nobody sees. A module for the tests does what the user would
#include "script_test.h"
#include "ui/ui.h"

#include <math.h>

static Window *newest(const Call *call) {
    return ui_of(call->app)->first;
}

// The first one with this text, or with this kind as "#3"
static Control *find(const Call *call, Text name) {
    Window *window = newest(call);
    wchar_t wide[100];
    size_t  length = (size_t)MultiByteToWideChar(CP_UTF8, 0, name.data, (int)name.length, wide, 100);
    int     kind   = name.length > 1 && name.data[0] == '#' ? atoi(name.data + 1) : -1;
    if (window == nullptr) {
        return nullptr;
    }
    for (Control *control = window->root; control != nullptr; control = control_after(window->root, control)) {
        if (kind >= 0 ? (int)control->kind == kind
                      : control->text.length == length && wmemcmp(control->text.data, wide, length) == 0) {
            return control;
        }
    }
    return nullptr;
}

static LPARAM point_of(const Window *window, float x, float y) {
    float scale = window->dpi / 96;
    return MAKELPARAM((WORD)lroundf(x * scale), (WORD)lroundf(y * scale));
}

// In the middle of a control, or at x and y from its corner. Goes through the queue, as if from the mouse
static CallStatus test_click(Call *call) {
    Control     *control = find(call, call->arguments[0].text);
    const Value *a       = call->arguments;
    if (control == nullptr) {
        return call_misuse(call, "it is not there");
    }
    Window *window = control_window(control);
    window_update(window);
    float  x       = control->box.x + (a[1].kind == VALUE_NUMBER ? (float)a[1].number : control->box.width / 2);
    float  y       = control->box.y + (a[2].kind == VALUE_NUMBER ? (float)a[2].number : control->box.height / 2);
    int    count   = a[3].kind == VALUE_INTEGER ? (int)a[3].integer : 1;
    LPARAM at      = point_of(window, x, y);
    window->clicks = 0;
    window->click_time -= 10'000;
    PostMessageW(window->handle, WM_MOUSEMOVE, 0, at);
    for (int i = 0; i < count; i++) {
        PostMessageW(window->handle, WM_LBUTTONDOWN, MK_LBUTTON, at);
        PostMessageW(window->handle, WM_LBUTTONUP, 0, at);
    }
    return CALL_OK;
}

static CallStatus test_right_click(Call *call) {
    Control *control = find(call, call->arguments[0].text);
    if (control == nullptr) {
        return call_misuse(call, "it is not there");
    }
    window_update(control_window(control));
    PostMessageW(control_window(control)->handle, WM_RBUTTONUP, 0,
                 point_of(control_window(control), control->box.x + 5, control->box.y + 40));
    return CALL_OK;
}

static WPARAM key_code(Text name) {
    static const struct {
        const char *name;
        WPARAM      code;
    } KEYS[] = { { "Tab", VK_TAB },       { "Enter", VK_RETURN },   { "Escape", VK_ESCAPE }, { "Space", VK_SPACE },
                 { "Left", VK_LEFT },     { "Right", VK_RIGHT },    { "Up", VK_UP },         { "Down", VK_DOWN },
                 { "Home", VK_HOME },     { "End", VK_END },        { "PageUp", VK_PRIOR },  { "PageDown", VK_NEXT },
                 { "Delete", VK_DELETE }, { "Backspace", VK_BACK }, { "F5", VK_F5 },         { "F10", VK_F10 } };
    for (size_t i = 0; i < sizeof(KEYS) / sizeof(KEYS[0]); i++) {
        if (text_equals(name, KEYS[i].name)) {
            return KEYS[i].code;
        }
    }
    return (WPARAM)name.data[0];
}

// "Ctrl+Shift+Tab". At once, because Windows does not know that our keys are down
static CallStatus test_key(Call *call) {
    Text rest = call->arguments[0].text;
    bool ctrl = false, shift = false, alt = false;
    for (;;) {
        Text part = text_cut(&rest, '+');
        if (rest.length == 0) {
            call->result = value_boolean(window_key(newest(call), key_code(part), ctrl, shift, alt));
            return CALL_OK;
        }
        ctrl  = ctrl || text_equals(part, "Ctrl");
        shift = shift || text_equals(part, "Shift");
        alt   = alt || text_equals(part, "Alt");
    }
}

// Through the queue, where also an open menu gets it
static CallStatus test_post_key(Call *call) {
    PostMessageW(newest(call)->handle, WM_KEYDOWN, key_code(call->arguments[0].text), 1);
    return CALL_OK;
}

static CallStatus test_type(Call *call) {
    wchar_t wide[200];
    int     length =
        MultiByteToWideChar(CP_UTF8, 0, call->arguments[0].text.data, (int)call->arguments[0].text.length, wide, 200);
    for (int i = 0; i < length; i++) {
        PostMessageW(newest(call)->handle, WM_CHAR, wide[i], 1);
    }
    return CALL_OK;
}

static CallStatus test_message(Call *call) {
    PostMessageW(newest(call)->handle, (UINT)call->arguments[0].integer, (WPARAM)call->arguments[1].integer,
                 (LPARAM)call->arguments[2].integer);
    return CALL_OK;
}

// The text of the control that has the focus
static CallStatus test_focus(Call *call) {
    const Control *focus = newest(call)->focus;
    if (focus != nullptr) {
        call->result = value_text(wide_to_text(&call->app->call, focus->text.data, focus->text.length));
    }
    return CALL_OK;
}

static CallStatus test_box(Call *call) {
    Control *control = find(call, call->arguments[0].text);
    Value   *numbers = arena_push(&call->app->call, 4 * sizeof(Value), alignof(Value));
    if (control == nullptr || numbers == nullptr) {
        return call_misuse(call, "it is not there");
    }
    window_update(newest(call));
    numbers[0]   = value_number(control->box.x);
    numbers[1]   = value_number(control->box.y);
    numbers[2]   = value_number(control->box.width);
    numbers[3]   = value_number(control->box.height);
    call->result = value_list(VALUE_LIST, numbers, 4);
    return CALL_OK;
}

static CallStatus test_offset(Call *call) {
    const Control *control = find(call, call->arguments[0].text);
    call->result           = value_number(control != nullptr ? (double)control->offset : -1);
    return CALL_OK;
}

static CallStatus test_windows(Call *call) {
    int count = 0;
    for (const Window *window = ui_of(call->app)->first; window != nullptr; window = window->next) {
        count++;
    }
    call->result = value_integer(count);
    return CALL_OK;
}

static BOOL CALLBACK count_dialog(HWND window, LPARAM user) {
    wchar_t name[20] = {};
    DWORD   process  = 0;
    GetClassNameW(window, name, 20);
    GetWindowThreadProcessId(window, &process);
    *(int *)user += process == GetCurrentProcessId() && (GetWindowLongW(window, GWL_STYLE) & WS_VISIBLE) != 0 &&
                    wcscmp(name, L"#32770") == 0;
    return TRUE;
}

static BOOL CALLBACK accept_dialog(HWND window, LPARAM) {
    int is_one = 0;
    count_dialog(window, (LPARAM)&is_one);
    if (is_one) {
        PostMessageW(window, WM_COMMAND, IDOK, 0);
    }
    return TRUE;
}

static CallStatus test_accept(Call *) {
    EnumWindows(accept_dialog, 0);
    return CALL_OK;
}

// A file that exists
static CallStatus test_program(Call *call) {
    wchar_t path[1024];
    call->result = value_text(wide_to_text(&call->app->call, path, GetModuleFileNameW(nullptr, path, 1024)));
    return CALL_OK;
}

// How many dialogs of Windows this process shows
static CallStatus test_dialogs(Call *call) {
    int count = 0;
    EnumWindows(count_dialog, (LPARAM)&count);
    call->result = value_integer(count);
    return CALL_OK;
}

// Another device and another size of all text, as Windows can ask for at any time
static CallStatus test_restyle(Call *call) {
    Ui *ui         = ui_of(call->app);
    ui->text_scale = -1;
    ui_restyle(ui);
    return CALL_OK;
}

static const Function FUNCTIONS[] = {
    { "click", test_click, "text: string, x?: number, y?: number, count?: integer", "", nullptr, "." },
    { "right_click", test_right_click, "text: string", "", nullptr, "." },
    { "key", test_key, "key: string", "boolean", nullptr, "." },
    { "post_key", test_post_key, "key: string", "", nullptr, "." },
    { "type", test_type, "text: string", "", nullptr, "." },
    { "message", test_message, "message: integer, wparam: integer, lparam: integer", "", nullptr, "." },
    { "focus", test_focus, "", "string?", nullptr, "." },
    { "box", test_box, "text: string", "number[]", nullptr, "." },
    { "offset", test_offset, "text: string", "number", nullptr, "." },
    { "windows", test_windows, "", "integer", nullptr, "." },
    { "dialogs", test_dialogs, "", "integer", nullptr, "." },
    { "accept", test_accept, "", "", nullptr, "." },
    { "program", test_program, "", "string", nullptr, "." },
    { "restyle", test_restyle, "", "", nullptr, "." },
};
static const Module TEST_MODULE = { .name           = "test",
                                    .functions      = FUNCTIONS,
                                    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]) };

// Runs before each script. If the PC was busy, the time is over in the same turn in which what the user did arrives,
// and the functions for it run after the script. So wait() lets them have their turn
static const char PRELUDE[] =
    "local function wait() time.sleep(0.03) time.sleep(0) end\n"
    "local function open(controls, options) options = options or {} options.title = options.title or 'Test'\n"
    "return assert(ui.window(options, controls)) end\n"
    "local function until_there_are(n) local t = time.now() while test.dialogs() ~= n do wait()\n"
    "if time.now() - t > 10 then error(test.dialogs() .. ' dialogs') end end end\n"
    "local function same(a, b) if a ~= b then error(tostring(a) .. ' is not ' .. tostring(b), 2) end end\n";

static const Script SCRIPTS[] = {
    { "a window opens, keeps the app running, and closes",
      "local w = open {} same(w:is_open(), true) same(test.windows(), 1) w:set_title('ä€') async.start(function()\n"
      "time.sleep(0.02) w:close() end)",
      nullptr },
    { "a window that no script knows any more stays open",
      "open { ui.button { text = 'End', on_click = function() test.message(0x10, 0, 0) end } }\n"
      "async.start(function() for _ = 1, 3 do collectgarbage() wait() end same(test.windows(), 1) test.click 'End' "
      "end)",
      nullptr },
    { "the user closes a window",
      "local w = open {} test.message(0x10, 0, 0) wait() same(w:is_open(), false)\n"
      "w:set_title('x') w:add(ui.label { text = 'x' })",
      nullptr },
    { "on_close decides about it",
      "local n, w = 0 w = open({}, { on_close = function() n = n + 1 if n == 2 then w:close() end end })\n"
      "test.message(0x10, 0, 0) wait() same(w:is_open(), true) test.message(0x10, 0, 0) wait() same(test.windows(), "
      "0)",
      nullptr },
    { "a click starts a task that can wait",
      "local n, b = 0 b = ui.button { text = 'Go', on_click = function() time.sleep(0.01) n = n + 1 b:set_text('Gone') "
      "end }\n"
      "local w = open { b } test.click 'Go' wait() wait() same(n, 1) same(b:text(), 'Gone') test.click('Gone', -5) "
      "wait() same(n, 1)\n"
      "b:set_disabled(true) test.click 'Gone' wait() same(n, 1) w:close()",
      nullptr },
    { "typing",
      "local seen, sent local i = ui.input { label = 'Name', text = 'ab', on_change = function(t) seen = t end, "
      "on_submit = function(t) sent = t end }\n"
      "local w = open { i } test.click('Name', 200) wait() test.type 'cé€😀' wait() same(i:text(), 'abcé€😀') "
      "same(seen, 'abcé€😀')\n"
      "test.key 'Backspace' wait() same(seen, 'abcé€') test.key 'Ctrl+Z' wait() same(seen, 'abcé€😀') test.key 'Enter' "
      "wait() same(sent, seen)\n"
      "test.key 'Home' test.key 'Shift+Right' test.type 'x' wait() same(i:text(), 'xbcé€😀') seen = nil i:set_text "
      "'new' wait()\n"
      "same(i:text(), 'new') same(seen, nil) test.key 'Ctrl+A' test.key 'Delete' same(i:text(), '') w:close()",
      nullptr },
    { "typing while a task is slow",
      "local seen local i = ui.input { label = 'Name', on_change = function(t) seen = t end } local w = open { i }\n"
      "for n = 1, 5 do test.click('Name', 200) wait() async.start(function() test.type 'x' local t = time.now()\n"
      "while time.now() - t < 0.06 do end end) wait() same(seen, ('x'):rep(n)) end w:close()",
      nullptr },
    { "a click puts the caret where it is",
      "local i = ui.input { text = 'iiiiiiiiiiWWWWWWWWWW' } local w = open { i } test.click('#10', 11) wait() "
      "test.type '1' wait()\n"
      "same(i:text():sub(1, 2), '1i') test.click('#10', 240) wait() test.type '2' wait() same(i:text():sub(-2), 'W2')\n"
      "test.click('#10', 30, 16, 2) wait() test.key 'Delete' same(i:text(), '') w:close()",
      nullptr },
    { "the clipboard",
      "local a, b = ui.editor { text = 'one\\ntwo' }, ui.input {} local w = open { a, b } a:focus() test.key 'Ctrl+A' "
      "test.key 'Ctrl+C'\n"
      "test.key 'Right' test.key 'Ctrl+V' same(a:text(), 'one\\ntwoone\\ntwo') b:focus() test.key 'Ctrl+V' "
      "same(b:text(), 'one two')\n"
      "test.key 'Ctrl+A' test.key 'Ctrl+X' same(b:text(), '') w:close()",
      nullptr },
    { "nobody gets a password with the clipboard",
      "local a, b = ui.input { text = 'secret', password = true }, ui.input { text = 'x' } local w = open { a, b } "
      "b:focus()\n"
      "test.key 'Ctrl+A' test.key 'Ctrl+C' a:focus() test.key 'Ctrl+A' test.key 'Ctrl+C' test.key 'Ctrl+X' "
      "same(a:text(), 'secret')\n"
      "b:focus() test.key 'Ctrl+A' test.key 'Ctrl+V' same(b:text(), 'x') w:close()",
      nullptr },
    { "an editor has lines",
      "local e = ui.editor { text = 'long line\\nx\\nlong line' } local w = open { e } e:focus() test.key 'End' "
      "test.key 'Down' test.key 'Down'\n"
      "test.type '!' wait() same(e:text(), 'long line\\nx\\nlong line!') test.key 'Up' test.type '?' wait() "
      "same(e:text(), 'long line\\nx?\\nlong line!')\n"
      "test.key 'Enter' test.key 'Ctrl+Home' test.type '>' wait() same(e:text(), '>long line\\nx?\\n\\nlong line!')\n"
      "e:set_text(('line\\n'):rep(500)) same(test.offset '#11', 0) test.key 'Ctrl+End' assert(test.offset '#11' > "
      "5000) test.key 'PageUp' w:close()",
      nullptr },
    { "switches and check boxes",
      "local on local s, c = ui.switch { text = 'S', on_change = function(v) on = v end }, ui.check { text = 'C', on = "
      "true }\n"
      "local w = open { s, c } test.click 'S' wait() same(on, true) same(s:is_on(), true) test.key 'Space' wait() "
      "same(on, false)\n"
      "test.key 'Tab' test.key 'Space' same(c:is_on(), false) s:set_on(true) wait() same(on, false) same(s:is_on(), "
      "true) w:close()",
      nullptr },
    { "a slider",
      "local v local s = ui.slider { label = 'S', min = 10, max = 20, step = 2, value = 13, on_change = function(x) v "
      "= x end }\n"
      "same(s:value(), 14.0) local w = open { s } s:focus() test.key 'Right' wait() same(v, 16.0) test.key 'End' "
      "test.key 'Right' wait() same(v, 20.0)\n"
      "test.key 'Home' wait() same(v, 10.0) test.click 'S' wait() assert(v == 14 or v == 16) s:set_value(1000) "
      "same(s:value(), 20.0) w:close()",
      nullptr },
    { "a choice",
      "local at local c = ui.choice { label = 'C', items = { 'a', 'b', '' }, on_change = function(i) at = i end } "
      "local w = open { c }\n"
      "same(c:selected(), nil) c:focus() test.key 'Down' test.key 'Down' wait() same(at, 2) test.type 'a' wait() "
      "same(at, 1) c:select(3) same(c:selected(), 3)\n"
      "c:set_items { 'x' } same(c:selected(), nil) wait() same(at, 1) c:select() w:close()",
      nullptr },
    { "the menu of a choice, with tasks that go on meanwhile",
      "local at, n = nil, 0 local c = ui.choice { items = { 'a', 'b', 'c' }, on_change = function(i) at = i end } "
      "local w = open { c }\n"
      "local t = async.start(function() for _ = 1, 200 do time.sleep(0.01) n = n + 1 end end) c:focus() test.post_key "
      "'Space' time.sleep(0.2)\n"
      "assert(n > 3, n) test.post_key 'Down' test.post_key 'Down' test.post_key 'Enter' time.sleep(0.2) same(at, 2) "
      "t:close() w:close()",
      nullptr },
    { "a window that is closed while its menu is open",
      "local c = ui.choice { items = { 'a', 'b' } } local w = open { c } c:focus() test.post_key 'Space' "
      "time.sleep(0.1) c:close() w:close() wait()",
      nullptr },
    { "a list",
      "local at, opened local items = {} for i = 1, 100 do items[i] = 'item ' .. i end\n"
      "local l = ui.list { items = items, on_change = function(i) at = i end, on_open = function(i) opened = i end } "
      "local w = open { l }\n"
      "test.click('#12', 50, 10) wait() same(at, 1) same(opened, nil) test.click('#12', 50, 45, 2) wait() same(at, 2) "
      "same(opened, 2) test.key 'End' wait()\n"
      "same(at, 100) assert(test.offset '#12' > 1000) test.key 'PageUp' test.key 'Enter' wait() assert(at < 100 and at "
      "> 90) same(opened, at)\n"
      "l:set_items { 'one' } same(l:selected(), nil) same(test.offset '#12', 0) l:set_items {} test.key 'Down' "
      "same(l:selected(), nil) w:close()",
      nullptr },
    { "a table",
      "local at local t = ui.table { columns = { { title = 'A' }, { title = 'B', width = 50, right = true } }, rows = "
      "{ { '1', '2' }, {}, { '3', '4', '5' } },\n"
      "on_change = function(i) at = i end } local w = open { t } test.click('#13', 20, 45) wait() same(at, 1) "
      "test.type '3' wait() same(at, 3)\n"
      "t:set_rows { { 'x', 'y' } } same(t:selected(), nil) w:close()",
      nullptr },
    { "tabs",
      "local at local a, b = ui.input { label = 'a' }, ui.input { label = 'b' } local t = ui.tabs { pages = { { title "
      "= 'A', controls = { a } }, { title = 'B', controls = { b } } },\n"
      "on_change = function(i) at = i end } local w = open { t } same(t:selected(), 1) a:focus() same(test.focus(), "
      "'a') test.key 'Ctrl+Tab' wait() same(at, 2)\n"
      "test.key 'Tab' same(test.focus(), 'b') a:focus() same(test.focus(), 'b') t:select(1) wait() same(at, 2) "
      "test.key 'Tab' test.key 'Tab' same(test.focus(), 'a') w:close()",
      nullptr },
    { "Tab goes to what can be used",
      "local a, b, c, d = ui.button { text = 'a' }, ui.button { text = 'b', disabled = true }, ui.button { text = 'c', "
      "hidden = true }, ui.button { text = 'd' }\n"
      "local w = open { ui.label { text = 'x' }, a, ui.row { b, c }, d } same(test.focus(), 'a') test.key 'Tab' "
      "same(test.focus(), 'd') test.key 'Tab' same(test.focus(), 'a')\n"
      "test.key 'Shift+Tab' same(test.focus(), 'd') b:set_disabled(false) test.key 'Shift+Tab' same(test.focus(), 'b') "
      "b:close() test.key 'Tab' same(test.focus(), 'a') w:close()",
      nullptr },
    { "a group that is disabled",
      "local n = 0 local g = ui.column { ui.button { text = 'a', on_click = function() n = n + 1 end } } local w = "
      "open { g }\n"
      "g:set_disabled(true) test.click 'a' wait() same(n, 0) g:set_disabled(false) test.click 'a' wait() same(n, 1) "
      "w:close()",
      nullptr },
    { "Enter and Escape",
      "local s = '' local function b(t, o) o.text = t o.on_click = function() s = s .. t end return ui.button(o) end\n"
      "local w = open { ui.input {}, b('y', { default = true }), b('n', { cancel = true }) } test.key 'Enter' test.key "
      "'Escape' wait() same(s, 'yn') w:close()",
      nullptr },
    { "keys of menus",
      "local s = '' local function item(t, k, o) o = o or {} o.text = t o.key = k o.on_click = function() s = s .. t "
      "end return o end\n"
      "local w = open({ ui.input {} }, { menus = { { text = 'File', items = { item('a', 'Ctrl+S'), {}, { text = "
      "'More', items = { item('b', 'Ctrl+Shift+S') } } } },\n"
      "{ text = 'Edit', items = { item('c', 'F5', { disabled = true }), item('d', 'Alt+F5') } } } }) test.key 'Ctrl+S' "
      "test.key 'Ctrl+Shift+S' test.key 'F5' test.key 'Alt+F5'\n"
      "wait() same(s, 'abd') test.key 'F10' same(test.focus(), 'File') test.key 'Right' same(test.focus(), 'Edit') "
      "test.key 'Escape' same(test.focus(), '') w:close()",
      nullptr },
    { "the menu at the top, and the one of the right button",
      "local s = '' local function item(t) return { text = t, on_click = function() s = s .. t end } end\n"
      "local l = ui.list { items = { 'one', 'two', 'three' }, menu = { item 'x', item 'y' } }\n"
      "local w = open({ l }, { menus = { { text = 'File', items = { item 'a', item 'b' } } } }) test.click 'File' "
      "time.sleep(0.2) test.post_key 'Down' test.post_key 'Down'\n"
      "test.post_key 'Enter' time.sleep(0.2) same(s, 'b') test.right_click '#12' time.sleep(0.2) test.post_key 'Down' "
      "test.post_key 'Enter' time.sleep(0.2)\n"
      "same(s, 'bx') same(l:selected(), 2) w:close()",
      nullptr },

    { "where controls are",
      "local w = open({ ui.row({ ui.button { text = 'a', width = 100 }, ui.space(), ui.button { text = 'b', width = 60 "
      "} }), ui.column({ ui.button { text = 'c', width = 50 } },\n"
      "{ padding = 10 }), ui.list { items = {}, grow = true }, ui.button { text = 'd', height = 40 } }, { width = 400, "
      "height = 500 })\n"
      "local function at(n, x, y, wide, high) local b = test.box(n) for i, v in ipairs { x, y, wide, high } do if v "
      "then assert(math.abs(b[i] - v) < 0.6, n .. i .. ': ' .. b[i]) end end return b end\n"
      "local a = at('a', 16, 16, 100) at('b', 324, 16, 60) local c = at('c', 26, 16 + a[4] + 22, 50) local d = at('d', "
      "16, 444, nil, 40)\n"
      "at('#12', 16, c[2] + c[4] + 22, 368, 444 - 12 - c[2] - c[4] - 22) w:close()",
      nullptr },
    { "a row that is too narrow",
      "local r = {} for i = 1, 20 do r[i] = ui.button { text = 'button ' .. i } end local w = open({ ui.row(r) }, { "
      "width = 300 })\n"
      "for i = 1, 20 do assert(test.box('button ' .. i)[3] >= 39) end w:close()",
      nullptr },
    { "what does not fit is scrolled",
      "local b = {} for i = 1, 60 do b[i] = ui.button { text = 'b' .. i } end local w = open(b, { height = 300 }) "
      "same(test.offset '#0', 0)\n"
      "test.key 'Shift+Tab' same(test.focus(), 'b60') local box = test.box 'b60' assert(box[2] > 0 and box[2] + box[4] "
      "< 300) test.key 'Tab'\n"
      "assert(test.box('b1')[2] >= 0) test.key 'PageDown' assert(test.box('b1')[2] < 0) w:close()",
      nullptr },
    { "wrapped text is as high as it needs to be",
      "local w = open({ ui.label { text = ('word '):rep(100) }, ui.button { text = 'b' } }, { width = 300 }) local "
      "wide = test.box('b')[2] assert(wide > 100) w:close()",
      nullptr },
    { "groups in groups",
      "local c = ui.label { text = 'deep' } for i = 1, 200 do c = i % 2 == 0 and ui.row { c } or ui.column { c } end "
      "local w = open { c } same(test.box('deep')[1], 16.0) w:close()",
      nullptr },
    { "another scaling, and another size of text",
      "local w = open { ui.input { label = 'a', text = 'x' }, ui.editor {} } w:set_title 'x' test.restyle() wait() "
      "test.type 'y' wait() test.restyle() w:close()",
      nullptr },

    { "controls come and go",
      "local g = ui.column {} local w = open { g } for i = 1, 50 do g:add(ui.button { text = 'b' .. i }) end "
      "collectgarbage() test.click 'b50' wait()\n"
      "local x = ui.input { label = 'x' } g:add(x) x:focus() test.type 'a' wait() same(x:text(), 'a') x:close() "
      "same(test.focus(), nil) g:close() w:close()",
      nullptr },
    { "a control that a script has lost still works",
      "local n = 0 local w = open { ui.button { text = 'a', on_click = function() n = n + 1 end } } collectgarbage() "
      "collectgarbage()\n"
      "test.click 'a' wait() same(n, 1) w:close()",
      nullptr },
    { "closing in a click",
      "local w w = open { ui.button { text = 'a', on_click = function() w:close() end } } test.click 'a'", nullptr },
    { "two windows",
      "local a, b = open { ui.input { label = 'a' } }, open { ui.input { label = 'b' } } same(test.focus(), 'b') "
      "same(test.windows(), 2) a:close() wait() same(b:is_open(), true) b:close()",
      nullptr },

    { "anything at random",
      "math.randomseed(7) local function pick(t) return t[math.random(#t)] end local n = 0 local function f() n = n + "
      "1 end\n"
      "local g = ui.column({}, { scroll = true, height = 200 }) local all = {} local make = {\n"
      "function() return ui.button { text = 'b', on_click = f } end, function() return ui.switch { text = 's', "
      "on_change = f } end,\n"
      "function() return ui.slider { label = 'v', max = 9, step = pick { 0, 2 }, on_change = f } end, function() "
      "return ui.input { text = 'word 😀 x', on_change = f } end,\n"
      "function() return ui.input { password = true, text = 'abc' } end, function() return ui.editor { text = "
      "'a\\nlonger line\\n\\nb', on_change = f, height = 60 } end,\n"
      "function() return ui.list { items = { 'a', 'b', 'c', 'd', 'e', 'f' }, height = 70, on_change = f, on_open = f } "
      "end,\n"
      "function() return ui.table { columns = { { title = 'A' }, { title = 'B' } }, rows = { { 'x' }, { 'y', 'z' } }, "
      "on_change = f } end,\n"
      "function() return ui.tabs { pages = { { title = '1', controls = { ui.input {} } }, { title = '2', controls = { "
      "ui.list { items = {} } } } } } end }\n"
      "local w = open({ ui.input { label = 'first' }, g }, { width = 300, height = 400 })\n"
      "local keys = { 'Tab', 'Shift+Tab', 'Ctrl+Tab', 'Enter', 'Escape', 'Left', 'Shift+Right', 'Up', 'Shift+Down', "
      "'Home', 'End', 'Shift+End', 'PageUp', 'PageDown',\n"
      "'Delete', 'Backspace', 'Ctrl+Backspace', 'Ctrl+A', 'Ctrl+Z', 'Ctrl+Y', 'Ctrl+C', 'Ctrl+V', 'Ctrl+X', "
      "'Ctrl+Left', 'Ctrl+Home', 'Space' }\n"
      "for i = 1, 6000 do local r = math.random(20) if r <= 11 then test.key(pick(keys)) elseif r <= 13 then "
      "test.type(pick { 'a', ' ', 'é', '😀', 'xyz' })\n"
      "elseif r <= 17 then test.message(pick { 0x200, 0x201, 0x201, 0x202, 0x202, 0x215 }, 0, math.random(0, 300) | "
      "math.random(0, 400) << 16)\n"
      "elseif r == 18 and #all < 12 then local c = pick(make)() all[#all + 1] = c g:add(c) elseif r == 19 and #all > 0 "
      "then local c = table.remove(all, math.random(#all))\n"
      "if math.random(2) == 1 then c:close() else c:set_hidden(true) end elseif #all > 0 then local c = pick(all) "
      "c:set_disabled(math.random(3) == 1) end\n"
      "if i % 50 == 0 then time.sleep(0) end end assert(n > 100, n) w:close()",
      nullptr },
    { "closing a task closes its question",
      "local w = open {} local t = async.start(function() return ui.ask({ text = 'x' }, w) end)\n"
      "until_there_are(1) t:close() until_there_are(0) w:close()",
      nullptr },
    { "closing a task closes its file dialog, also while it opens",
      "local w = open {} for i = 1, 2 do local t = async.start(function() return ui.open_files({}, w) end)\n"
      "if i == 1 then time.sleep(0.02) else until_there_are(1) end t:close() until_there_are(0) end w:close()",
      nullptr },
    { "and the question whether to replace a file",
      "local folder, name = test.program():match '^(.*)[/\\\\](.-)$' local w = open {}\n"
      "local t = async.start(function() return ui.save_file({ folder = folder, name = name }, w) end)\n"
      "until_there_are(1) time.sleep(0.3) test.accept() until_there_are(2) t:close() until_there_are(0) w:close()",
      nullptr },
    { "a control in two places",
      "local b = ui.button { text = 'a' } ui.row { b } ui.column { ui.label { text = 'x' }, b }",
      "control 2 is in a group or a window already" },
    { "a group in itself", "local g = ui.column {} g:add(ui.row { ui.label { text = 'a' } }) g:add(g)",
      "in a group or a window already" },
    { "the content of a window in itself", "local g = ui.column {} local h = ui.column { g } g:add(h)",
      "in a group or a window already" },
    { "a closed control", "local b = ui.button { text = 'a' } b:close() b:text()", "it is closed" },
    { "a button cannot have others in it", "ui.button { text = 'a' }:add(ui.space())", "only a column and a row" },
    { "a button has no value", "ui.button { text = 'a' }:value()", "a button has no value" },
    { "a list has no state", "ui.list { items = {} }:set_on(true)", "a list has no state" },
    { "an item that is not there", "ui.list { items = { 'a' }, selected = 2 }", "there is no item 2" },
    { "item 0", "ui.list { items = { 'a' } }:select(0)", "there is no item 0" },
    { "tabs without a page", "ui.tabs { pages = { { title = 'a', controls = {} } } }:select()",
      "one page is always shown" },
    { "a wrong range", "ui.slider { min = 1, max = 1 }", "min must be less than max" },
    { "a slider without an end", "ui.slider { max = math.huge }", "must be finite" },
    { "a negative width", "ui.button { text = 'a', width = -1 }", "width must be from 0" },
    { "a width that is no number", "ui.button { text = 'a', width = 0 / 0 }", "width must be from 0" },
    { "a wrong style", "ui.label { text = 'a', style = 'big' }", "style must be" },
    { "a field that does not exist", "ui.button { text = 'a', onclick = print }", "has no field 'onclick'" },
    { "a wrong key",
      "ui.window({ title = '', menus = { { text = 'a', items = { { text = 'b', key = 'Strg+S' } } } } })",
      "'Strg+S' is no key" },
    { "a key that is needed for writing", "ui.button { text = 'a', menu = { { text = 'b', key = 'S' } } }",
      "is no key" },
    { "a menu without items", "ui.window { title = '', menus = { { text = 'a' } } }",
      "menu 1 of the window needs items" },
    { "a table without columns", "ui.table { columns = {}, rows = {} }", "a table needs a column" },

    { "a question that nobody waits for any more",
      "local w = open {} local t = async.start(function() return ui.ask({ text = 'Sure?', buttons = { 'Yes', 'No' }, "
      "icon = 'warning' }, w) end)\n"
      "time.sleep(0.3) t:close() time.sleep(0.3) w:close()",
      nullptr },
    { "too many buttons", "ui.ask { text = 'a', buttons = { '1', '2', '3', '4', '5', '6', '7', '8', '9' } }",
      "at most 8 buttons" },
    { "a wrong icon", "ui.ask { text = 'a', icon = 'x' }", "icon must be" },
};

// ---- Running them. A script that fails leaves its window open, and with it the app would run forever

constexpr UINT  SCRIPT_MS = 25'000;
constexpr DWORD ALL_MS    = 90'000;

static App *g_app;
static bool g_is_late;

static void close_all(void) {
    for (Ui *ui = ui_of(g_app); ui->first != nullptr;) {
        window_close(ui->first);
    }
}

static void CALLBACK end_script(HWND, UINT, UINT_PTR, DWORD) {
    g_is_late = true;
    close_all();
}

static DWORD WINAPI end_test(void *) {
    Sleep(ALL_MS);
    puts("FAIL  the test ends: it hangs");
    fflush(stdout);
    TerminateProcess(GetCurrentProcess(), 1);
    return 0;
}

static void run_script(Running *running, const Script *script) {
    Scheduler *scheduler = &running->scheduler;
    int        failures  = scheduler->failures;
    UINT_PTR   timer     = SetTimer(nullptr, 0, SCRIPT_MS, end_script);
    g_is_late            = false;
    bool ok = host_load(host_state(running->host), "@test.lua", script->code, strlen(script->code)) == HOST_OK &&
              scheduler_start(scheduler, 0) != nullptr;
    while (ok && scheduler_turn(scheduler, true)) {
        if (scheduler->failures != failures) {
            close_all();
        }
    }
    KillTimer(nullptr, timer);
    ok                = ok && scheduler->failures == failures;
    const char *error = g_is_late ? "it does not end" : ok ? "no error" : host_error(running->host);
    check(!g_is_late && (script->error == nullptr ? ok : !ok && strstr(error, script->error) != nullptr), script->what,
          error);
}

// With an argument, only the scripts that have it in their name
enum { BLOCK_SIZES = 70'000 }; // The last one is for all that are larger

// How many blocks of each size there are on all heaps
static void count_blocks(int *counts) {
    HANDLE heaps[64];
    DWORD  count = GetProcessHeaps(64, heaps);
    for (DWORD i = 0; i < count && i < 64; i++) {
        PROCESS_HEAP_ENTRY entry = {};
        HeapLock(heaps[i]);
        while (HeapWalk(heaps[i], &entry)) {
            if ((entry.wFlags & PROCESS_HEAP_ENTRY_BUSY) != 0) {
                counts[entry.cbData < BLOCK_SIZES ? entry.cbData : BLOCK_SIZES - 1]++;
            }
        }
        HeapUnlock(heaps[i]);
    }
}

// The memory of the process grows by up to 1 KB for each window when the PC is busy, as Windows fills its caches. So it
// tells only about large blocks. A leak on a heap shows in the number of blocks of its size: at least one more for each
// window, where otherwise there are about 20 more in all.
// Sometimes Windows falls behind with what closed windows leave, for all programs at once. It catches up, a leak stays
static void check_growth(Running *running) {
    constexpr int     WARM_UP = HAS_ASAN ? 100 : 300, COUNT = HAS_ASAN ? 100 : 600;
    static int        before[BLOCK_SIZES], after[BLOCK_SIZES];
    static const char CODE[] =
        "local b b = ui.button { text = 'a', on_click = function() b:close() end }\n"
        "local w = assert(ui.window({ title = 'x' }, { b, ui.editor {}, ui.list { items = { 'a' } } }))\n"
        "time.sleep(0) w:close() collectgarbage()";
    bool ok = true;
    for (int i = 0; i < WARM_UP && ok; i++) {
        ok = running_run(running, CODE);
    }
    count_blocks(before);
    long long start = (long long)private_bytes();
    for (int i = 0; i < COUNT && ok; i++) {
        ok = running_run(running, CODE);
    }
    long long memory  = 0;
    int       most    = 0;
    bool      is_kept = true;
    for (ULONGLONG limit = GetTickCount64() + 10'000; ok && is_kept && GetTickCount64() < limit;) {
        memset(after, 0, sizeof(after));
        count_blocks(after);
        memory = ((long long)private_bytes() - start) / COUNT;
        most   = 0;
        for (int i = 1; i < BLOCK_SIZES; i++) {
            most = after[i] - before[i] > after[most] - before[most] ? i : most;
        }
        // AddressSanitizer keeps what was freed
        is_kept = !HAS_ASAN && (after[most] - before[most] >= COUNT / 4 || memory >= 2048);
        if (is_kept) {
            Sleep(100);
            ok = running_run(running, CODE); // Windows releases only when something is drawn
        }
    }
    char text[120];
    snprintf(text, sizeof(text), "%d windows leave nothing behind (%d blocks of %d bytes, %lld bytes each in all)",
             COUNT, after[most] - before[most], most, memory);
    check(ok && !is_kept, text, "they do");
}

int main(int argc, char **argv) {
    static const Package       PACKAGE = { .name = "ui-test" };
    static const Module *const ALL[]   = { &ASYNC_MODULE, &TEST_MODULE, &TIME_MODULE, &UI_MODULE };
    constexpr size_t           COUNT   = sizeof(SCRIPTS) / sizeof(SCRIPTS[0]);
    static Script              all[COUNT];
    Running                    running;
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (!leave_desktop()) {
        check(false, "a desktop that nobody sees", "Windows does not give one");
        return test_end();
    }
    CloseHandle(CreateThread(nullptr, 0, end_test, nullptr, 0, nullptr));
    for (size_t i = 0; i < COUNT; i++) {
        size_t size = strlen(SCRIPTS[i].code) + sizeof(PRELUDE);
        char  *code = malloc(size);
        if (code != nullptr) {
            snprintf(code, size, "%s%s", PRELUDE, SCRIPTS[i].code);
        }
        all[i] = (Script){ SCRIPTS[i].what, code, SCRIPTS[i].error };
    }
    if (running_start_with(&running, &PACKAGE, ALL, 4)) {
        g_app = &running.app;
        for (size_t i = 0; i < COUNT; i++) {
            if (argc < 2 || strstr(all[i].what, argv[1]) != nullptr) {
                run_script(&running, &all[i]);
            }
        }
        if (argc < 2) {
            check_growth(&running);
        }
        check(GetModuleHandleW(L"d3d12.dll") == nullptr, "a form loads no GPU driver", "it does");
        run_script(&running, &(Script){ "garbage is collected", "collectgarbage() collectgarbage()", nullptr });
        running_check(&running, nullptr, 0); // That no memory is left
    }
    running_stop(&running);
    for (size_t i = 0; i < COUNT; i++) {
        free((char *)all[i].code);
    }
    return test_end();
}
