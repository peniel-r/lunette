// What a screen reader gets, from a client of UI Automation on another thread
#include "script_test.h"

#include <uiautomation.h>

static const char CODE[] =
    "local log = {} local function note(name) return function(v) log[#log + 1] = name .. tostring(v) end end\n"
    "local name = ui.input { label = 'Name', text = 'Ada ä', on_change = note 'name' }\n"
    "window = ui.window({ title = 'Test', menus = { { text = 'File', items = { { text = 'x' } } } } }, {\n"
    "ui.label { text = 'Hello' }, ui.canvas { label = 'Shapes', height = 20 }, ui.graph { label = 'Load', height = 20 "
    "}, ui.ring { label = 'Disk', text = '62%', value = 0.62 }, ui.canvas { height = 20 }, name, "
    "ui.input { label = 'Secret', text = 'xyz', password = true },\n"
    "ui.switch { text = 'Sound', on = true, on_change = note 'sound' }, ui.button { label = 'Mute', on = true, "
    "on_click = note 'mute' }, ui.slider { label = 'Volume', min = 10, max = "
    "20, value = 12, on_change = note 'volume' },\n"
    "ui.list { label = 'List', items = { 'one', 'two', 'three' }, selected = 2, on_change = note 'list' },\n"
    "ui.tabs { pages = { { title = 'A', controls = { ui.label { text = 'in A' } } }, { title = 'B', controls = { "
    "ui.label { text = 'in B' } } } }, on_change = note 'tab' },\n"
    "ui.choice { label = 'Theme', items = { 'Light', 'Dark' }, selected = 2 }, ui.button { text = 'Off', disabled = "
    "true }, ui.button { text = 'Save', on_click = note 'save' } })\n"
    "function result() return table.concat(log, ' ') end";

static const GUID CLIENT = { 0xff48dba4, 0x60ef, 0x4201, { 0xaa, 0x87, 0x54, 0x10, 0x3e, 0xef, 0x59, 0x4e } };
static const GUID ID     = { 0x30cbe57d, 0xd9d0, 0x452a, { 0xab, 0x13, 0x7a, 0xc5, 0xac, 0x48, 0x25, 0xee } };
static const GUID INVOKE = { 0xfb377fbe, 0x8ea6, 0x46d5, { 0x9c, 0x73, 0x64, 0x99, 0x64, 0x2d, 0x30, 0x59 } };
static const GUID RANGE  = { 0x59213f4f, 0x7346, 0x49e5, { 0xb1, 0x20, 0x80, 0x55, 0x59, 0x87, 0xa1, 0x48 } };
static const GUID TOGGLE = { 0x94cf8058, 0x9b8d, 0x4ab9, { 0x8b, 0xfd, 0x4c, 0xd0, 0xa3, 0x3c, 0x8c, 0x70 } };
static const GUID VALUE  = { 0xa94cd8b1, 0x0844, 0x4cd6, { 0x9d, 0x2d, 0x64, 0x05, 0x37, 0xab, 0x39, 0xe9 } };
static const GUID OPTION = { 0xa8efa66a, 0x0fda, 0x421a, { 0x91, 0x94, 0x38, 0x02, 0x1f, 0x35, 0x78, 0xea } };

typedef struct {
    HWND  window;
    HDESK desktop;
} Reader;

static IUIAutomation *g_client;

// The one with this name anywhere in the window. nullptr: none
static IUIAutomationElement *find(IUIAutomationElement *root, const wchar_t *name, CONTROLTYPEID type) {
    IUIAutomationCondition *condition = nullptr;
    IUIAutomationElement   *found     = nullptr;
    VARIANT                 value     = { .vt = VT_BSTR, .bstrVal = SysAllocString(name) };
    if (SUCCEEDED(g_client->lpVtbl->CreatePropertyCondition(g_client, UIA_NamePropertyId, value, &condition))) {
        root->lpVtbl->FindFirst(root, TreeScope_Descendants, condition, &found);
        condition->lpVtbl->Release(condition);
    }
    SysFreeString(value.bstrVal);
    CONTROLTYPEID its = 0;
    char          text[100];
    bool          ok = found != nullptr && SUCCEEDED(found->lpVtbl->get_CurrentControlType(found, &its)) && its == type;
    snprintf(text, sizeof(text), "a screen reader finds %ls", name);
    check(ok, text, found == nullptr ? "it is not there" : "it is of another kind");
    return found;
}

static void *pattern(IUIAutomationElement *element, PATTERNID id, const GUID *interface_id) {
    void *found = nullptr;
    if (element != nullptr) {
        element->lpVtbl->GetCurrentPatternAs(element, id, interface_id, &found);
    }
    return found;
}

static void release(void *object) {
    IUnknown *unknown = object;
    if (unknown != nullptr) {
        unknown->lpVtbl->Release(unknown);
    }
}

static void check_edit(IUIAutomationElement *root) {
    IUIAutomationElement      *name   = find(root, L"Name", UIA_EditControlTypeId);
    IUIAutomationElement      *secret = find(root, L"Secret", UIA_EditControlTypeId);
    IUIAutomationValuePattern *value  = pattern(name, UIA_ValuePatternId, &VALUE);
    IUIAutomationValuePattern *hidden = pattern(secret, UIA_ValuePatternId, &VALUE);
    BSTR                       text = nullptr, wanted = SysAllocString(L"new €"), leaked = nullptr;
    BOOL                       is_password = FALSE;
    check(value != nullptr && SUCCEEDED(value->lpVtbl->get_CurrentValue(value, &text)) && text != nullptr &&
              wcscmp(text, L"Ada ä") == 0 && SUCCEEDED(value->lpVtbl->SetValue(value, wanted)),
          "its text can be read and written", "it cannot");
    bool is_told = hidden != nullptr && SUCCEEDED(hidden->lpVtbl->get_CurrentValue(hidden, &leaked)) &&
                   leaked != nullptr && SysStringLen(leaked) > 0;
    check(secret != nullptr && SUCCEEDED(secret->lpVtbl->get_CurrentIsPassword(secret, &is_password)) && is_password &&
              !is_told,
          "a password stays secret", "it does not");
    SysFreeString(text);
    SysFreeString(wanted);
    SysFreeString(leaked);
    release(value);
    release(hidden);
    release(name);
    release(secret);
}

static void check_values(IUIAutomationElement *root) {
    IUIAutomationElement           *sound  = find(root, L"Sound", UIA_ButtonControlTypeId);
    IUIAutomationElement           *volume = find(root, L"Volume", UIA_SliderControlTypeId);
    IUIAutomationTogglePattern     *toggle = pattern(sound, UIA_TogglePatternId, &TOGGLE);
    IUIAutomationRangeValuePattern *range  = pattern(volume, UIA_RangeValuePatternId, &RANGE);
    enum ToggleState                state  = ToggleState_Indeterminate;
    double                          now = 0, least = 0, most = 0;
    check(toggle != nullptr && SUCCEEDED(toggle->lpVtbl->get_CurrentToggleState(toggle, &state)) &&
              state == ToggleState_On && SUCCEEDED(toggle->lpVtbl->Toggle(toggle)),
          "a switch can be turned", "it cannot");
    check(range != nullptr && SUCCEEDED(range->lpVtbl->get_CurrentValue(range, &now)) && now == 12 &&
              SUCCEEDED(range->lpVtbl->get_CurrentMinimum(range, &least)) && least == 10 &&
              SUCCEEDED(range->lpVtbl->get_CurrentMaximum(range, &most)) && most == 20 &&
              FAILED(range->lpVtbl->SetValue(range, 21)) && SUCCEEDED(range->lpVtbl->SetValue(range, 15)),
          "a slider can be moved", "it cannot");
    IUIAutomationElement       *mute  = find(root, L"Mute", UIA_ButtonControlTypeId);
    IUIAutomationTogglePattern *turn  = pattern(mute, UIA_TogglePatternId, &TOGGLE);
    enum ToggleState            muted = ToggleState_Indeterminate;
    check(turn != nullptr && SUCCEEDED(turn->lpVtbl->get_CurrentToggleState(turn, &muted)) && muted == ToggleState_On &&
              SUCCEEDED(turn->lpVtbl->Toggle(turn)),
          "a button without a text has a name and a state", "it has not");
    release(turn);
    release(mute);
    release(toggle);
    release(range);
    release(sound);
    release(volume);
}

static bool select_item(IUIAutomationElement *item, bool is_selected) {
    IUIAutomationSelectionItemPattern *option = pattern(item, UIA_SelectionItemPatternId, &OPTION);
    BOOL                               is_on  = FALSE;
    bool ok = option != nullptr && SUCCEEDED(option->lpVtbl->get_CurrentIsSelected(option, &is_on)) &&
              is_on == is_selected && SUCCEEDED(option->lpVtbl->Select(option));
    release(option);
    return ok;
}

static void check_items(IUIAutomationElement *root) {
    IUIAutomationElement    *list = find(root, L"List", UIA_ListControlTypeId), *parent = nullptr;
    IUIAutomationElement    *two    = find(root, L"two", UIA_ListItemControlTypeId);
    IUIAutomationElement    *three  = find(root, L"three", UIA_ListItemControlTypeId);
    IUIAutomationElement    *page   = find(root, L"B", UIA_TabItemControlTypeId);
    IUIAutomationTreeWalker *walker = nullptr;
    BOOL                     same   = FALSE;
    VARIANT                  place  = {};
    check(two != nullptr && SUCCEEDED(g_client->lpVtbl->get_RawViewWalker(g_client, &walker)) &&
              SUCCEEDED(walker->lpVtbl->GetParentElement(walker, two, &parent)) &&
              SUCCEEDED(g_client->lpVtbl->CompareElements(g_client, parent, list, &same)) && same &&
              SUCCEEDED(two->lpVtbl->GetCurrentPropertyValue(two, UIA_PositionInSetPropertyId, &place)) &&
              place.vt == VT_I4 && place.lVal == 2,
          "items are in their list, with a number", "they are not");
    check(select_item(two, true) && select_item(three, false), "an item can be selected", "it cannot");
    check(select_item(page, false), "a tab can be selected", "it cannot");
    release(walker);
    release(parent);
    release(list);
    release(two);
    release(three);
    release(page);
}

static void check_rest(IUIAutomationElement *root) {
    IUIAutomationElement       *hello  = find(root, L"Hello", UIA_TextControlTypeId);
    IUIAutomationElement       *off    = find(root, L"Off", UIA_ButtonControlTypeId);
    IUIAutomationElement       *save   = find(root, L"Save", UIA_ButtonControlTypeId);
    IUIAutomationElement       *file   = find(root, L"File", UIA_MenuItemControlTypeId);
    IUIAutomationElement       *theme  = find(root, L"Theme", UIA_ComboBoxControlTypeId);
    IUIAutomationValuePattern  *chosen = pattern(theme, UIA_ValuePatternId, &VALUE);
    IUIAutomationInvokePattern *use    = pattern(off, UIA_InvokePatternId, &INVOKE),
                               *press  = pattern(save, UIA_InvokePatternId, &INVOKE);
    IUIAutomationElement *shapes       = find(root, L"Shapes", UIA_ImageControlTypeId);
    check(shapes != nullptr, "a canvas is a picture with a name", "it is not there");
    release(shapes);
    IUIAutomationElement           *load = find(root, L"Load", UIA_ImageControlTypeId);
    IUIAutomationElement           *disk = find(root, L"Disk", UIA_ProgressBarControlTypeId);
    IUIAutomationRangeValuePattern *full = pattern(disk, UIA_RangeValuePatternId, &RANGE);
    double                          used = 0;
    check(full != nullptr && SUCCEEDED(full->lpVtbl->get_CurrentValue(full, &used)) && used == 0.62,
          "a ring has a value", "it has none");
    release(full);
    release(disk);
    release(load);
    BOOL is_enabled = TRUE;
    BSTR text       = nullptr;
    RECT a = {}, b = {};
    check(off != nullptr && SUCCEEDED(off->lpVtbl->get_CurrentIsEnabled(off, &is_enabled)) && !is_enabled &&
              use != nullptr && FAILED(use->lpVtbl->Invoke(use)),
          "a disabled button cannot be pressed", "it can");
    check(press != nullptr && SUCCEEDED(press->lpVtbl->Invoke(press)), "a button can be pressed", "it cannot");
    check(chosen != nullptr && SUCCEEDED(chosen->lpVtbl->get_CurrentValue(chosen, &text)) && text != nullptr &&
              wcscmp(text, L"Dark") == 0,
          "what is chosen can be read", "it cannot");
    check(hello != nullptr && save != nullptr && SUCCEEDED(hello->lpVtbl->get_CurrentBoundingRectangle(hello, &a)) &&
              SUCCEEDED(save->lpVtbl->get_CurrentBoundingRectangle(save, &b)) && a.bottom > a.top && a.bottom < b.top,
          "each part has a place", "it has not");
    SysFreeString(text);
    release(chosen);
    release(use);
    release(press);
    release(hello);
    release(off);
    release(save);
    release(file);
    release(theme);
}

static DWORD WINAPI read_window(void *user) {
    const Reader         *reader = user;
    IUIAutomationElement *root   = nullptr;
    SetThreadDesktop(reader->desktop);
    bool ok = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) &&
              SUCCEEDED(CoCreateInstance(&CLIENT, nullptr, CLSCTX_INPROC_SERVER, &ID, (void **)&g_client)) &&
              SUCCEEDED(g_client->lpVtbl->ElementFromHandle(g_client, reader->window, &root)) && root != nullptr;
    check(ok, "a screen reader finds the window", "it does not");
    if (ok) {
        check_edit(root);
        check_values(root);
        check_items(root);
        check_rest(root);
        root->lpVtbl->Release(root);
        g_client->lpVtbl->Release(g_client);
    }
    CoUninitialize();
    return 0;
}

// Turns of the app until the thread has ended, and a moment longer. False if it takes too long
static bool turn_until(Running *running, HANDLE thread) {
    ULONGLONG limit = GetTickCount64() + 20'000, end = 0;
    while (end == 0 || GetTickCount64() < end) {
        scheduler_turn(&running->scheduler, false);
        if (end == 0 &&
            MsgWaitForMultipleObjectsEx(1, &thread, 50, QS_ALLINPUT, MWMO_INPUTAVAILABLE) == WAIT_OBJECT_0) {
            end = GetTickCount64() + 300;
        }
        if (GetTickCount64() > limit) {
            return false;
        }
    }
    return true;
}

int main(void) {
    static const Package PACKAGE = { .name = "accessible-test" };
    Running              running;
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (!leave_desktop()) {
        check(false, "a desktop that nobody sees", "Windows does not give one");
        return test_end();
    }
    lua_State *L = nullptr;
    if (running_start(&running, &PACKAGE)) {
        L       = host_state(running.host);
        bool ok = host_load(L, "@test.lua", CODE, strlen(CODE)) == HOST_OK &&
                  scheduler_start(&running.scheduler, 0) != nullptr;
        scheduler_turn(&running.scheduler, false);
        Reader reader = { FindWindowW(L"LunetteWindow", nullptr), GetThreadDesktop(GetCurrentThreadId()) };
        check(ok && reader.window != nullptr, "the window is there", host_error(running.host));
        HANDLE thread = CreateThread(nullptr, 0, read_window, &reader, 0, nullptr);
        check(thread != nullptr && turn_until(&running, thread), "the screen reader ends", "it hangs");
        CloseHandle(thread);
        lua_getglobal(L, "result");
        const char *expected = "namenew € soundfalse volume15.0 mutenil list3 tab2 save"
                               "nil";
        const char *result   = lua_pcall(L, 0, 1, 0) == LUA_OK ? lua_tostring(L, -1) : "";
        check(result != nullptr && strcmp(result, expected) == 0, "the app hears of all of it", result);
    }
    running_stop(&running);
    return test_end();
}
