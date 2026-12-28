// Windows and controls, on a desktop that nobody sees. A module for the tests does what the user would
#include "window_test.h"

#include <commctrl.h>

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

// Of the newest window. On this desktop, Windows takes WS_EX_TRANSPARENT away, which is set together with
// WS_EX_LAYERED. 1 above all others, 2 the mouse goes through it, 4 not in the taskbar, 8 with a frame
static CallStatus test_kind(Call *call) {
    HWND handle  = newest(call)->handle;
    LONG style   = GetWindowLongW(handle, GWL_EXSTYLE);
    call->result = value_integer(((style & WS_EX_TOPMOST) != 0) | ((style & WS_EX_LAYERED) != 0) << 1 |
                                 ((style & WS_EX_TOOLWINDOW) != 0) << 2 |
                                 ((GetWindowLongW(handle, GWL_STYLE) & WS_CAPTION) != 0) << 3);
    return CALL_OK;
}

// Brings it to the front, and says whether it is behind all others of this test
static CallStatus test_raise(Call *call) {
    HWND handle = newest(call)->handle;
    SetWindowPos(handle, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    wchar_t name[32] = L"";
    for (HWND next = GetWindow(handle, GW_HWNDNEXT); next != nullptr; next = GetWindow(next, GW_HWNDNEXT)) {
        GetClassNameW(next, name, 32);
        if (wcscmp(name, L"LunetteWindow") == 0) {
            call->result = value_boolean(false);
            return CALL_OK;
        }
    }
    call->result = value_boolean(true);
    return CALL_OK;
}

static CallStatus test_is_dark(Call *call) {
    call->result = value_boolean(newest(call)->style.is_dark);
    return CALL_OK;
}

// What Windows would show next to the pointer in the middle of a control. Not by a message: Windows would say that the
// mouse has left
static CallStatus test_tip(Call *call) {
    Window  *window     = newest(call);
    Control *control    = find(call, call->arguments[0].text);
    wchar_t  shown[100] = L"";
    if (control == nullptr) {
        return call_misuse(call, "it is not there");
    }
    window_update(window);
    float x = control->box.x + control->box.width / 2, y = control->box.y + control->box.height / 2;
    window_mouse_move(window, x, y);
    tip_follow(window, WM_MOUSEMOVE, 0, point_of(window, x, y));
    if (window->tip != nullptr && SendMessageW(window->tip, TTM_GETTOOLCOUNT, 0, 0) > 0) {
        TTTOOLINFOW tool = {
            .cbSize = offsetof(TTTOOLINFOW, lpReserved), .hwnd = window->handle, .uId = 1, .lpszText = shown
        };
        SendMessageW(window->tip, TTM_GETTEXTW, 100, (LPARAM)&tool);
        call->result = value_text(wide_to_text(&call->app->call, shown, wcslen(shown)));
    }
    return CALL_OK;
}

static const Function FUNCTIONS[] = {
    { "tip", test_tip, "text: string", "string?", nullptr, "." },
    { "kind", test_kind, "", "integer", nullptr, "." },
    { "raise", test_raise, "", "boolean", nullptr, "." },
    { "is_dark", test_is_dark, "", "boolean", nullptr, "." },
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
    { "a window without a space around its controls",
      "local w = open({ ui.list { items = {}, grow = true } }, { width = 300, height = 200, padding = 0 }) wait() "
      "local "
      "b = test.box('#12') same(b[1], 0) same(b[2], 0) same(b[3], 300) same(b[4], 200) w:close()",
      nullptr },
    { "switches and check boxes",
      "local on local s, c = ui.switch { text = 'S', on_change = function(v) on = v end }, ui.check { text = 'C', on = "
      "true }\n"
      "local w = open { s, c } test.click 'S' wait() same(on, true) same(s:is_on(), true) test.key 'Space' wait() "
      "same(on, false)\n"
      "test.key 'Tab' test.key 'Space' same(c:is_on(), false) s:set_on(true) wait() same(on, false) same(s:is_on(), "
      "true) w:close()",
      nullptr },
    { "a button with only an icon has a label",
      "local n = 0 local b = ui.button { label = 'Shuffle', on_click = function() n = n + 1 end } local w = open { b, "
      "ui.button { text = 'a' } }\n"
      "local box = test.box '#4' same(box[3], box[4]) same(test.tip '#4', 'Shuffle') b:set_label 'Not any more' "
      "same(test.tip '#4', 'Not any more') same(test.tip 'a', nil)\n"
      "b:set_label(('ä'):rep(500)) same(test.tip '#4', ('ä'):rep(79)) test.restyle() same(test.tip '#4', "
      "('ä'):rep(79)) test.click '#4' wait() same(n, 1)\n"
      "b:set_text 'b' assert(test.box('b')[3] == 80) b:set_label '' same(test.tip 'b', nil) w:close()",
      nullptr },
    { "a button that is on or off",
      "local b b = ui.button { text = 'b', on = false, on_click = function() b:set_on(not b:is_on()) end } local w = "
      "open { b } same(b:is_on(), false) test.click 'b' wait() same(b:is_on(), true)\n"
      "test.key 'Space' wait() same(b:is_on(), false) w:close()",
      nullptr },
    { "a button that says nothing", "ui.button {}", "a button without a text needs a label" },
    { "with an empty label", "ui.button { label = '' }", "a button without a text needs a label" },
    { "that loses its label", "ui.button { label = 'a' }:set_label ''", "a button without a text needs a label" },
    { "a button without a state", "ui.button { text = 'a' }:set_on(true)", "a button has no state" },
    { "a label of what has none", "ui.label { text = 'a' }:set_label 'b'", "a label has no label" },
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

    { "a label of another size, at the right",
      "local w = open({ ui.label { text = 'small' }, ui.label { text = 'large', size = 40, align = 'right' }, "
      "ui.label { text = 'red', color = '#ff000080', style = 'strong' } }, { width = 300 })\n"
      "assert(test.box('large')[4] > 2 * test.box('small')[4], test.box('large')[4]) same(test.box('large')[3], 268)\n"
      "w:close()",
      nullptr },
    { "a label without a text yet is as high as with one",
      "for _, o in ipairs { {}, { size = 30 }, { align = 'right' } } do o.text = '' local a = ui.label(o) o.text = 'x' "
      "local w = open { a, ui.label(o) }\n"
      "same(test.box('#3')[4], test.box('x')[4]) assert(test.box('x')[4] > 10) w:close() end",
      nullptr },
    { "a graph keeps the last values",
      "local g = ui.graph { count = 3, values = { 1, 2 }, label = 'g' } local w = open { g } same(g:value(), 2)\n"
      "for i = 1, 5 do g:push(i) end same(g:value(), 5) wait() g:set_values { 7, 8, 9, 10 } same(g:value(), 10)\n"
      "g:set_values {} same(g:value(), 0) wait() w:close()",
      nullptr },
    { "graphs and rings have a size",
      "local w = open({ ui.row { ui.ring { value = 0.5, text = 'half' }, ui.graph { grow = true, height = 50, bars = "
      "true, values = { 0, 1, -1, 1e300 } } } }, { width = 300 })\n"
      "local r, g = test.box '#18', test.box '#17' same(r[3], 72) same(r[4], 72) same(g[3], 268 - 72 - 12) same(g[4], "
      "50) "
      "w:close()",
      nullptr },
    { "what shows a value has a color",
      "for _, c in ipairs { ui.graph {}, ui.ring {}, ui.progress {}, ui.label { text = 'a' } } do\n"
      "local w = open { c } c:set_color('#ff0000') wait() c:set_color() wait() w:close() end",
      nullptr },
    { "a ring from nothing to all",
      "local r = ui.ring { label = 'disk' } local w = open { r } same(r:value(), 0)\n"
      "for _, v in ipairs { 0, 1e-9, 0.25, 0.5, 0.75, 1 - 1e-9, 1, 2, -1 } do r:set_value(v) r:set_text(v .. '') "
      "wait() "
      "end same(r:value(), 0) w:close()",
      nullptr },
    { "they do not take the keyboard",
      "local w = open { ui.graph {}, ui.ring {}, ui.input { label = 'a' } } same(test.focus(), 'a') w:close()",
      nullptr },
    { "a graph of what is no number", "ui.graph { values = { 0 / 0 } }", "a value must be finite" },
    { "nor later", "ui.graph {}:push(math.huge)", "a value must be finite" },
    { "a graph of one value", "ui.graph { count = 1 }", "count must be from 2 to 1000" },
    { "a graph up to nothing", "ui.graph { max = 0 }", "max must be more than 0" },
    { "a wrong color of a label", "ui.label { text = 'a', color = 'red' }", "a color is like" },
    { "a wrong color later", "ui.graph {}:set_color('red')", "a color is like" },
    { "a button has no color", "ui.button { text = 'a' }:set_color('#ff0000')", "a button has no color" },
    { "a list has no values", "ui.list { items = {} }:push(1)", "a list has no values" },
    { "a wrong place of a text", "ui.label { text = 'a', align = 'middle' }",
      "align must be 'left', 'center' or 'right'" },
    { "a wrong size of a text", "ui.label { text = 'a', size = 0.5 }", "size must be from 1 to 500" },
    { "the keyboard cannot go to a graph", "ui.graph {}:focus()", "a graph cannot be used with the keyboard" },

    { "a window without a frame, at a place",
      "local w = open({ ui.label { text = 'a' } }, { frame = false, x = 100, y = 50, width = 120, height = 60 })\n"
      "local p = w:place() same(table.concat(p, ' '), '100 50 120 60') same(test.kind(), 0)\n"
      "w:move(-20, 70) p = w:place() same(p[1], -20) same(p[2], 70) same(p[3], 120)\n"
      "test.message(0x10, 0, 0) wait() same(w:is_open(), false) same(w:place(), nil) w:move(1, 1) w:set_layer('top') "
      "w:set_click_through(true) w:set_menu { { text = 'a', on_click = function() w:close() end } }",
      nullptr },
    { "it is as large as what is in it",
      "local w = open({ ui.ring {} }, { frame = false, padding = 4 }) local p = w:place() same(p[3], 80) same(p[4], "
      "80) "
      "w:close()",
      nullptr },
    { "a place with a frame",
      "local w = open({}, { x = 30, y = 40 }) local p = w:place() same(p[1], 30) same(p[2], 40) same(test.kind(), 8) "
      "w:close()",
      nullptr },
    { "a place on no monitor",
      "for _, at in ipairs { { 90000, 90000 }, { -90000, 10 }, { 10, -2147483648 }, { 2147483647, 2147483647 } } do\n"
      "local w = open({ ui.ring {} }, { frame = false, x = at[1], y = at[2] }) local p = w:place()\n"
      "assert(p[1] >= 0 and p[2] >= 0 and p[1] < 20000 and p[2] < 20000, p[1] .. ' ' .. p[2]) w:close() end",
      nullptr },
    { "a place that is no number of Windows", "ui.window { title = '', x = 1 << 40 }", "x must be from" },
    { "the one of a window that moves", "open {}:move(0, 1 << 40)", "y must be from" },
    { "a script hears where the user has moved it",
      "local at = '' local w = open({}, { frame = false, x = 10, y = 10, on_move = function(x, y) at = at .. x .. ',' "
      ".. "
      "y .. ' ' end })\n"
      "test.message(0x231, 0, 0) wait() w:move(60, 70) test.message(0x232, 0, 0) wait()\n"
      "test.message(0x231, 0, 0) test.message(0x232, 0, 0) wait() w:move(5, 5) wait() same(at, '60,70 ') w:close()",
      nullptr },
    { "a click beside the controls of one without a frame",
      "local n = 0 local w = open({ ui.label { text = 'a' }, ui.button { text = 'b', on_click = function() n = n + 1 "
      "end "
      "} }, { frame = false })\n"
      "test.click 'a' wait() test.click 'b' wait() same(n, 1) w:close()",
      nullptr },
    { "a window on the desktop is behind the others",
      "local a = open {} local w = open({ ui.input { label = 'a' } }, { frame = false, layer = 'desktop' })\n"
      "same(test.kind(), 4) same(test.raise(), true) wait() w:set_layer('normal') same(test.raise(), false)\n"
      "w:set_layer('desktop') same(test.raise(), true) w:close() a:close()",
      nullptr },
    { "a window above the others",
      "local w = open({}, { layer = 'top', taskbar = false }) same(test.kind(), 13) w:set_layer('desktop') "
      "same(test.kind(), 12)\n"
      "w:set_layer('top') same(test.kind(), 13) w:set_layer('normal') same(test.kind(), 12) w:close()",
      nullptr },
    { "a window that the mouse goes through",
      "local w = open({}, { frame = false, click_through = true }) same(test.kind(), 2) w:set_click_through(false) "
      "same(test.kind(), 0)\n"
      "w:set_click_through(true) same(test.kind(), 2) wait() w:close()",
      nullptr },
    { "the background decides about the texts",
      "for color, dark in pairs { ['#00000080'] = true, ['#ffffff20'] = false, ['#203040'] = true, ['#ffe080'] = false "
      "} "
      "do\n"
      "local w = open({ ui.label { text = 'a' } }, { frame = false, background = color, radius = 8 }) wait()\n"
      "same(test.is_dark(), dark) test.restyle() wait() same(test.is_dark(), dark) w:close() end",
      nullptr },
    { "a menu for the whole window",
      "local got = '' local w = open({ ui.label { text = 'a' } }, { frame = false, height = 100 })\n"
      "local function menu(name) return { { text = name, on_click = function() got = got .. name end } } end\n"
      "w:set_menu(menu 'x') w:set_menu(menu 'y') test.right_click 'a' time.sleep(0.2) test.post_key 'Down' "
      "test.post_key 'Enter' time.sleep(0.2) same(got, 'y')\n"
      "test.right_click 'a' time.sleep(0.2) w:set_menu(menu 'z') collectgarbage() test.post_key 'Down' test.post_key "
      "'Enter' time.sleep(0.2) assert(got == 'y' or got == 'yy', got)\n"
      "w:set_menu() test.right_click 'a' time.sleep(0.05) w:close()",
      nullptr },
    { "a window of frost",
      "for radius, _ in pairs { [0] = 1, [3] = 1, [8] = 1, [90] = 1 } do local w = open({ ui.column({ ui.input { label "
      "= "
      "'a' } }, { material = 'pastel' }) }, { frame = false, material = 'frost', radius = radius })\n"
      "test.message(0x86, 0, 0) wait() test.restyle() test.click 'a' wait() test.message(0x1A, 0, 0) wait() "
      "same(w:is_open(), true) w:close() end open({}, { material = 'pastel' }):close()",
      nullptr },
    { "frost with a frame", "ui.window { title = '', material = 'frost' }", "a window of frost has no frame" },
    { "frost with a background", "ui.window { title = '', frame = false, material = 'frost', background = '#102030' }",
      "a material or a background" },
    { "a wrong material", "ui.window { title = '', material = 'wood' }", "material must be 'pastel' or 'frost'" },
    { "a wrong material of a group", "ui.row({}, { material = 'frost' })", "material must be 'pastel'" },
    { "a wrong layer", "ui.window { title = '', layer = 'back' }", "layer must be 'normal', 'top' or 'desktop'" },
    { "a wrong layer later", "open {}:set_layer('back')", "layer must be 'normal', 'top' or 'desktop'" },
    { "a wrong background", "ui.window { title = '', background = 'black' }", "a color is like" },
    { "a wrong radius", "ui.window { title = '', radius = -1 }", "radius must be from 0" },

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
      "function() return ui.graph { values = { 1, 5, 2 }, grow = true } end, function() return ui.ring { value = 0.3, "
      "text = 'r' } end,\n"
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
      "until_there_are(1)\n"
      "for i = 1, 20 do test.accept() time.sleep(0.5) if test.dialogs() == 2 then break end end -- It may still load\n"
      "until_there_are(2)\nt:close()\nuntil_there_are(0) w:close()",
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

// With an argument, only the scripts that have it in their name
int main(int argc, char **argv) {
    static const Package PACKAGE = { .name = "ui-test" };
    static const char    CODE[] =
        "local b b = ui.button { text = 'a', on_click = function() b:close() end }\n"
        "local w = assert(ui.window({ title = 'x', frame = false, material = 'frost' }, { b, ui.editor {}, ui.list { "
        "items = { 'a' } }, ui.button { label = 'c' } }))\n"
        "test.tip 'a' time.sleep(0) w:close() collectgarbage()";
    static const Module *const ALL[] = { &ASYNC_MODULE, &TEST_MODULE, &TIME_MODULE, &UI_MODULE };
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
    if (running_start_with(&running, &PACKAGE, ALL, 4)) {
        g_app = &running.app;
        for (size_t i = 0; i < COUNT; i++) {
            if (argc < 2 || strstr(all[i].what, argv[1]) != nullptr) {
                run_script(&running, &all[i]);
            }
        }
        if (argc < 2) {
            check_growth(&running, CODE, 300, 600);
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
