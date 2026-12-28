// The tooltip of a button that has only an icon. It is the one of Windows, which knows when to appear and where. From
// brim
#include "ui/ui.h"

#include <commctrl.h>
#include <stddef.h>

constexpr UINT_PTR TOOL = 1;

// The library is only needed here, so it is not loaded before there is something to show
static HWND create_tip(const Window *window) {
    HMODULE library = LoadLibraryExW(L"comctl32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    HMODULE themes  = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    typedef BOOL(WINAPI * Init)(const INITCOMMONCONTROLSEX *);
    typedef HRESULT(WINAPI * SetTheme)(HWND, const wchar_t *, const wchar_t *);
    Init init = library != nullptr ? (Init)(void (*)(void))GetProcAddress(library, "InitCommonControlsEx") : nullptr;
    SetTheme set_theme =
        themes != nullptr ? (SetTheme)(void (*)(void))GetProcAddress(themes, "SetWindowTheme") : nullptr;
    if (init == nullptr || !init(&(INITCOMMONCONTROLSEX){ sizeof(INITCOMMONCONTROLSEX), ICC_BAR_CLASSES })) {
        return nullptr;
    }
    // Belongs to the window, and goes with it
    HWND tip = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, TOOLTIPS_CLASSW, nullptr,
                               WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0, window->handle, nullptr,
                               GetModuleHandleW(nullptr), nullptr);
    if (tip != nullptr && set_theme != nullptr && window->ui->style.is_dark) {
        set_theme(tip, L"DarkMode_Explorer", nullptr); // Without it, the tooltip is light
    }
    return tip;
}

// TTTOOLINFOW_V2_SIZE without the null pointer in it, which our tests do not allow
static TTTOOLINFOW tool_of(const Window *window) {
    return (TTTOOLINFOW){ .cbSize = offsetof(TTTOOLINFOW, lpReserved), .hwnd = window->handle, .uId = TOOL };
}

static void hide(Window *window) {
    if (window->tip_length > 0) {
        TTTOOLINFOW tool = tool_of(window);
        SendMessageW(window->tip, TTM_DELTOOLW, 0, (LPARAM)&tool);
        window->tip_length = 0;
    }
}

static RECT area_of(const Window *window, Box box) {
    float scale = window->dpi / 96;
    return (RECT){ (LONG)(box.x * scale), (LONG)(box.y * scale), (LONG)((box.x + box.width) * scale),
                   (LONG)((box.y + box.height) * scale) };
}

void tip_restyle(Window *window) {
    if (window->tip != nullptr) {
        hide(window);
        DestroyWindow(window->tip); // The next one is dark or light as the others
        window->tip = nullptr;
    }
}

void tip_follow(Window *window, UINT message, WPARAM wparam, LPARAM lparam) {
    constexpr size_t ROOM    = sizeof(window->tip_text) / sizeof(wchar_t);
    const Control   *control = window->hot;
    bool             has_tip = control != nullptr && control->kind == CONTROL_BUTTON && control->hint.length > 0;
    if (!has_tip || message == WM_MOUSELEAVE) {
        hide(window);
        return;
    }
    if (window->tip == nullptr && (window->tip = create_tip(window)) == nullptr) {
        return;
    }
    RECT   area   = area_of(window, control_view(control));
    size_t length = control->hint.length < ROOM - 1 ? control->hint.length : ROOM - 1;
    if (length != window->tip_length || wmemcmp(window->tip_text, control->hint.data, length) != 0 ||
        !EqualRect(&area, &window->tip_area)) {
        TTTOOLINFOW tool = tool_of(window);
        hide(window);
        wmemcpy(window->tip_text, control->hint.data, length);
        window->tip_text[length] = 0;
        window->tip_length       = length;
        window->tip_area         = area;
        tool.rect                = area;
        tool.lpszText            = window->tip_text;
        SendMessageW(window->tip, TTM_ADDTOOLW, 0, (LPARAM)&tool);
    }
    MSG event = { .hwnd = window->handle, .message = message, .wParam = wparam, .lParam = lparam };
    SendMessageW(window->tip, TTM_RELAYEVENT, 0, (LPARAM)&event); // It appears later, and a click hides it
}
