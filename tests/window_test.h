// Runs scripts with windows, on a desktop that nobody sees, and does what the user would
#ifndef LUNETTE_WINDOW_TEST_H
#define LUNETTE_WINDOW_TEST_H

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

// ---- Scripts

// Runs before each script. If the PC was busy, the time is over in the same turn in which what the user did arrives,
// and the functions for it run after the script. So wait() lets them have their turn
static const char PRELUDE[] =
    "local function wait() time.sleep(0.03) time.sleep(0) end\n"
    "local function open(controls, options) options = options or {} options.title = options.title or 'Test'\n"
    "return assert(ui.window(options, controls)) end\n"
    "local function until_there_are(n) local t = time.now() while test.dialogs() ~= n do wait()\n"
    "if time.now() - t > 10 then error(test.dialogs() .. ' dialogs') end end end\n"
    "local function same(a, b) if a ~= b then error(tostring(a) .. ' is not ' .. tostring(b), 2) end end\n";

static void add_prelude(const Script *from, Script *to, size_t count) { // The caller frees the codes
    for (size_t i = 0; i < count; i++) {
        size_t size = strlen(from[i].code) + sizeof(PRELUDE);
        char  *code = malloc(size);
        if (code != nullptr) {
            snprintf(code, size, "%s%s", PRELUDE, from[i].code);
        }
        to[i] = (Script){ from[i].what, code, from[i].error };
    }
}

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
static void check_growth(Running *running, const char *code, int warm_up, int count_of_runs) {
    const int  WARM_UP = HAS_ASAN ? warm_up / 3 : warm_up, COUNT = HAS_ASAN ? count_of_runs / 6 : count_of_runs;
    static int before[BLOCK_SIZES], after[BLOCK_SIZES];
    bool       ok = true;
    for (int i = 0; i < WARM_UP && ok; i++) {
        ok = running_run(running, code);
    }
    count_blocks(before);
    long long start = (long long)private_bytes();
    for (int i = 0; i < COUNT && ok; i++) {
        ok = running_run(running, code);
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
            ok = running_run(running, code); // Windows releases only when something is drawn
        }
    }
    char text[120];
    snprintf(text, sizeof(text), "%d windows leave nothing behind (%d blocks of %d bytes, %lld bytes each in all)",
             COUNT, after[most] - before[most], most, memory);
    check(ok && !is_kept, text, "they do");
}

#endif
