#include "platform/backdrop.h"
#include "ui/canvas.h"

#include <dwmapi.h>
#include <imm.h>
#include <math.h>
#include <objbase.h>
#include <windowsx.h>

constexpr UINT    WM_ACCESS      = WM_APP + 1; // From a screen reader, see accessible.h
constexpr wchar_t WINDOW_CLASS[] = L"LunetteWindow";
constexpr WORD    ICON_LUNETTE   = 1; // Matches src/lunette.rc
constexpr float   WIDTH_LEAST = 280, WIDTH_MOST = 900;
constexpr int     BLINKS_MOST      = 40;
constexpr UINT    TURN_MS          = 10;
constexpr DWORD   DARK_TITLE       = 20; // DWMWA_USE_IMMERSIVE_DARK_MODE
constexpr int     MESSAGES_AT_ONCE = 64;
constexpr DWORD   STYLE            = WS_OVERLAPPEDWINDOW;
constexpr DWORD   STYLE_FIXED      = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;

constexpr DWORD STYLE_BARE = WS_POPUP;
constexpr UINT  DESKTOP_MS = 100; // Windows tells that the desktop is there before it is

constexpr UINT FRAME_MS = 10; // Windows makes 16 of it

enum { TIMER_CARET = 1, TIMER_TURN, TIMER_DESKTOP, TIMER_MOTION };

static float scale_of(const Window *window) {
    return window->dpi / 96;
}

POINT window_to_screen(const Window *window, float x, float y) {
    POINT point = { (LONG)(x * scale_of(window)), (LONG)(y * scale_of(window)) };
    ClientToScreen(window->handle, &point);
    return point;
}

// ---- Drawing

static bool create_renderer(Ui *ui) {
    ui->text_scale = text_scale_get();
    // On the CPU: forms change little, and the driver of a GPU would take 50 MB
    ui->renderer = renderer_create(&(RendererOptions){
        .family = L"Segoe UI", .icon_family = L"Segoe Fluent Icons", .size = FONT_SIZE * ui->text_scale });
    Layout *line = ui->renderer != nullptr ? layout_create(ui->renderer, FONT_BODY, L"X", 1, 0, LAYOUT_LINE) : nullptr;
    ui->line     = ceilf(layout_height(line));
    layout_destroy(line);
    return ui->renderer != nullptr;
}

static void forget_layouts(Control *root) {
    for (Control *control = root; control != nullptr; control = control_next(root, control)) {
        layout_destroy(control->label);
        layout_destroy(control->content);
        image_destroy(control->drawing);
        control->label = control->content = nullptr;
        control->drawing                  = nullptr;
        control->natural                  = -1;
    }
}

// The device is lost, as after a new driver, or the text has another size
static void renew_renderer(Ui *ui) {
    for (Window *window = ui->first; window != nullptr; window = window->next) {
        forget_layouts(window->root);
        surface_destroy(window->surface);
        window->surface = nullptr;
    }
    // What is in no window has no layouts: only control_place and drawing create them. Nor a drawing, see leave_window
    renderer_destroy(ui->renderer);
    ui->renderer = nullptr;
    create_renderer(ui);
    for (Window *window = ui->first; window != nullptr; window = window->next) {
        window_redraw(window, true);
    }
}

static void show_title_dark(const Window *window) {
    BOOL is_dark = window->style.is_dark;
    DwmSetWindowAttribute(window->handle, DARK_TITLE, &is_dark, sizeof(is_dark));
}

static HICON load_icon(int metric_x, int metric_y, UINT dpi) {
    HICON icon =
        (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(ICON_LUNETTE), IMAGE_ICON,
                          GetSystemMetricsForDpi(metric_x, dpi), GetSystemMetricsForDpi(metric_y, dpi), LR_SHARED);
    return icon != nullptr ? icon : LoadIconW(nullptr, IDI_APPLICATION);
}

static void show_icon(const Window *window) {
    UINT dpi = (UINT)window->dpi;
    SendMessageW(window->handle, WM_SETICON, ICON_BIG, (LPARAM)load_icon(SM_CXICON, SM_CYICON, dpi));
    SendMessageW(window->handle, WM_SETICON, ICON_SMALL, (LPARAM)load_icon(SM_CXSMICON, SM_CYSMICON, dpi));
}

static void restyle(Window *window) {
    window->style    = window->has_background ? style_on(window->background) : window->ui->style;
    window->is_clear = window->is_frost && !window->style.is_contrast && backdrop_available();
    if (window->is_frost) {
        window->style = style_on_frost(window->style, window->is_clear);
    }
}

// Only after a change: Windows tells about colors several times, and this waits for the screen
static void show_backdrop(Window *window) {
    enum { UNKNOWN, PLAIN, LIGHT, DARK };
    int wanted = !window->is_clear ? PLAIN : window->style.is_dark ? DARK : LIGHT;
    if (!window->is_frost || window->backdrop == wanted) {
        return;
    }
    if (window->backdrop > PLAIN) {
        backdrop_set(window->handle, false, false, window->radius);
    }
    backdrop_set(window->handle, window->is_clear, window->style.is_dark, window->radius);
    window->backdrop = wanted;
}

void ui_restyle(Ui *ui) {
    ui->style = style_get();
    if (text_scale_get() != ui->text_scale) {
        renew_renderer(ui);
    }
    for (Window *window = ui->first; window != nullptr; window = window->next) {
        restyle(window);
        show_title_dark(window);
        show_backdrop(window);
        tip_restyle(window);
        window_redraw(window, false);
    }
}

static void client_size(const Window *window, uint32_t *width, uint32_t *height) {
    RECT client = {};
    GetClientRect(window->handle, &client);
    *width  = client.right > 0 ? (uint32_t)client.right : 1;
    *height = client.bottom > 0 ? (uint32_t)client.bottom : 1;
}

static void paint(Window *window) {
    Ui      *ui = window->ui;
    uint32_t width, height;
    window_update(window);
    if (ui->renderer == nullptr) {
        return;
    }
    if (window->surface == nullptr) {
        client_size(window, &width, &height);
        window->surface = surface_create(ui->renderer, window->handle, width, height, window->dpi, false);
    }
    if (window->surface != nullptr && !window_draw(window)) {
        renew_renderer(ui);
    }
    if (window->handle != nullptr) {
        if (window->is_moving) {
            SetTimer(window->handle, TIMER_MOTION, FRAME_MS, nullptr);
        }
        accessible_update(window->accessible);
    }
}

void window_redraw(Window *window, bool needs_layout) {
    window->needs_layout = window->needs_layout || needs_layout;
    if (window->handle != nullptr) {
        InvalidateRect(window->handle, nullptr, FALSE);
    }
}

void window_update(Window *window) {
    if (window->handle == nullptr || window->ui->renderer == nullptr) {
        return;
    }
    if (window->needs_layout) {
        uint32_t width, height;
        client_size(window, &width, &height);
        window->needs_layout = false;
        control_place(window->root, (Box){ 0, 0, (float)width / scale_of(window), (float)height / scale_of(window) });
        for (Control *control = window->root; control != nullptr; control = control_next(window->root, control)) {
            if (control->canvas != nullptr) {
                canvas_place(control);
            }
        }
    }
    if (window->focus != nullptr && !control_takes_focus(window->focus)) { // It was hidden or disabled
        if (window_canvas(window) != nullptr) {
            canvas_let_go(window->focus);
        }
        window->focus = nullptr;
        window_caret_moved(window);
    }
}

// ---- The caret

bool window_is_typing(const Window *window, const Control *control) {
    return window->is_active && window->focus == control;
}

void window_caret_moved(Window *window) {
    Control *control = window->is_active ? window->focus : nullptr;
    bool     is_edit = control != nullptr && (control->kind == CONTROL_INPUT || control->kind == CONTROL_EDITOR);
    bool     writes  = (is_edit && !control->is_password) ||
                       (control != nullptr && control->canvas != nullptr && control->canvas->input.on_text != 0);
    UINT     blink   = GetCaretBlinkTime();
    window->blinks   = 0;
    if (window->handle == nullptr) {
        return;
    }
    KillTimer(window->handle, TIMER_CARET);
    // Without a text to write into, or with a password, an input method would only be in the way
    ImmAssociateContextEx(window->handle, nullptr, writes ? IACE_DEFAULT : 0);
    if (!is_edit) {
        DestroyCaret();
        return;
    }
    if (blink != 0 && blink != INFINITE) {
        SetTimer(window->handle, TIMER_CARET, blink, nullptr);
    }
    window_update(window);
    float scale = scale_of(window);
    Box   box = edit_box(control), caret = layout_caret(control_content(control), control->edit.caret);
    float x    = box.x + caret.x - (control->kind == CONTROL_INPUT ? control->offset : 0);
    float y    = box.y + caret.y - (control->kind == CONTROL_EDITOR ? control->offset : 0);
    POINT at   = { (LONG)(x * scale), (LONG)(y * scale) };
    LONG  size = (LONG)(window->ui->line * scale);
    CreateCaret(window->handle, nullptr, 1, (int)size); // Never shown: we draw our own
    SetCaretPos((int)at.x, (int)at.y);
    HIMC input = ImmGetContext(window->handle);
    if (input != nullptr) {
        LOGFONTW font = { .lfHeight = -size * 3 / 4, .lfCharSet = DEFAULT_CHARSET };
        ImmSetCompositionWindow(input, &(COMPOSITIONFORM){ .dwStyle = CFS_POINT, .ptCurrentPos = at });
        ImmSetCandidateWindow(input, &(CANDIDATEFORM){ .dwStyle      = CFS_EXCLUDE,
                                                       .ptCurrentPos = at,
                                                       .rcArea       = { at.x, at.y, at.x + 1, at.y + size } });
        ImmSetCompositionFontW(input, &font);
        ImmReleaseContext(window->handle, input);
    }
}

// ---- Layers

static bool is_class(HWND handle, const wchar_t *name) {
    wchar_t its[32] = L"";
    GetClassNameW(handle, its, 32);
    return wcscmp(its, name) == 0;
}

static bool is_desktop(HWND handle) {
    return is_class(handle, L"WorkerW") || is_class(handle, L"Progman");
}

static bool is_behind_desktop(HWND handle) {
    for (handle = GetWindow(handle, GW_HWNDPREV); handle != nullptr; handle = GetWindow(handle, GW_HWNDPREV)) {
        if (IsWindowVisible(handle) && is_desktop(handle)) {
            return true;
        }
    }
    return false;
}

static void put(const Window *window, HWND after) {
    SetWindowPos(window->handle, after, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

// To show the desktop, Windows brings it to the front of all windows, also of those that belong to it for the user.
// Only one that is always on top is above it then
static void follow_desktop(Window *window) {
    HWND front = GetForegroundWindow();
    if (window->layer != LAYER_DESKTOP) {
        return;
    }
    if (!window->is_lifted && is_behind_desktop(window->handle)) {
        window->is_lifted = true;
        put(window, HWND_TOPMOST);
    } else if (window->is_lifted && front != nullptr && !is_desktop(front) && !is_class(front, WINDOW_CLASS)) {
        window->is_lifted = false;
        put(window, HWND_BOTTOM);
    }
}

static BOOL CALLBACK follow_soon(HWND handle, LPARAM) {
    if (is_class(handle, WINDOW_CLASS) && GetWindowLongPtrW(handle, GWLP_USERDATA) != 0) {
        SetTimer(handle, TIMER_DESKTOP, DESKTOP_MS, nullptr);
    }
    return TRUE;
}

static void CALLBACK front_changed(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
    EnumThreadWindows(GetCurrentThreadId(), follow_soon, 0);
}

static void watch_desktop(Ui *ui) {
    bool is_needed = false;
    for (const Window *window = ui->first; window != nullptr; window = window->next) {
        is_needed = is_needed || window->layer == LAYER_DESKTOP;
    }
    if (is_needed && ui->desktop_hook == nullptr) {
        ui->desktop_hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, front_changed, 0,
                                           0, WINEVENT_OUTOFCONTEXT);
    } else if (!is_needed && ui->desktop_hook != nullptr) {
        UnhookWinEvent(ui->desktop_hook);
        ui->desktop_hook = nullptr;
    }
}

void window_set_layer(Window *window, Layer layer) {
    if (window->handle == nullptr) {
        return;
    }
    Layer before      = window->layer;
    window->layer     = layer;
    window->is_lifted = false;
    if (layer == LAYER_TOP) {
        put(window, HWND_TOPMOST);
    } else if (layer == LAYER_DESKTOP) {
        put(window, HWND_BOTTOM);
    } else if (before != LAYER_NORMAL) {
        put(window, HWND_NOTOPMOST);
    }
    watch_desktop(window->ui);
}

void window_set_click_through(Window *window, bool on) {
    constexpr LONG_PTR THROUGH = WS_EX_TRANSPARENT | WS_EX_LAYERED; // Other programs get the mouse only with both
    if (window->handle != nullptr) {
        LONG_PTR style = GetWindowLongPtrW(window->handle, GWL_EXSTYLE);
        SetWindowLongPtrW(window->handle, GWL_EXSTYLE, on ? style | THROUGH : style & ~THROUGH);
        if (on) {
            SetLayeredWindowAttributes(window->handle, 0, 255, LWA_ALPHA);
        }
    }
}

bool window_place(const Window *window, RECT *place) {
    return window->handle != nullptr && GetWindowRect(window->handle, place);
}

// Not where nobody would find it, as after a monitor was taken away
static POINT find_place(int x, int y, int width, int height) {
    // Far away, the right side would be beyond the numbers of Windows
    constexpr int FAR_AWAY = 1'000'000;
    x                      = x < -FAR_AWAY ? -FAR_AWAY : x > FAR_AWAY ? FAR_AWAY : x;
    y                      = y < -FAR_AWAY ? -FAR_AWAY : y > FAR_AWAY ? FAR_AWAY : y;
    RECT        wanted     = { x, y, x + width, y + height };
    MONITORINFO monitor    = { .cbSize = sizeof(monitor) };
    if (MonitorFromRect(&wanted, MONITOR_DEFAULTTONULL) == nullptr &&
        GetMonitorInfoW(MonitorFromRect(&wanted, MONITOR_DEFAULTTONEAREST), &monitor)) {
        RECT work = monitor.rcWork;
        x         = x + width > work.right ? work.right - width : x;
        y         = y + height > work.bottom ? work.bottom - height : y;
        x         = x < work.left ? work.left : x;
        y         = y < work.top ? work.top : y;
    }
    return (POINT){ x, y };
}

void window_move(Window *window, int x, int y) {
    RECT now;
    if (window_place(window, &now)) {
        POINT at = find_place(x, y, now.right - now.left, now.bottom - now.top);
        SetWindowPos(window->handle, nullptr, at.x, at.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

static void tell_move(const Window *window) {
    RECT now;
    if (window->on_move == 0 || !window_place(window, &now) ||
        (now.left == window->moved_from.left && now.top == window->moved_from.top)) {
        return;
    }
    Value place[] = { value_integer(now.left), value_integer(now.top) };
    event_call(window->ui->app, &(EventCall){ .callback = window->on_move, .arguments = place, .count = 2 });
}

// ---- Messages

void window_keep_turning(Window *window, bool on) {
    if (window->handle != nullptr && on) {
        SetTimer(window->handle, TIMER_TURN, TURN_MS, nullptr);
    } else if (window->handle != nullptr) {
        KillTimer(window->handle, TIMER_TURN);
    }
}

static bool is_down(int key) {
    return GetKeyState(key) < 0;
}

static bool key_down(Window *window, WPARAM key, LPARAM data) {
    bool alt         = is_down(VK_MENU);
    window->key_data = data;
    if (is_down(VK_RMENU) && is_down(VK_CONTROL)) { // AltGr writes characters
        if (window_canvas(window) != nullptr) {
            canvas_key(window->focus, key, data, true);
        }
        return false;
    }
    bool is_ours = window_key(window, key, is_down(VK_CONTROL), is_down(VK_SHIFT), alt);
    return is_ours;
}

// Alt by itself goes to the menus and back
static bool alt_up(Window *window) {
    bool is_alone     = window->alt_alone && window->bar != nullptr;
    window->alt_alone = false;
    if (is_alone && window->focus != nullptr && window->focus->kind == CONTROL_MENU) {
        window_key(window, VK_ESCAPE, false, false, false);
    } else if (is_alone) {
        window_set_focus(window, window->bar->first, true);
    }
    return is_alone;
}

static void mouse_down(Window *window, float x, float y, POINT at) {
    DWORD time         = (DWORD)GetMessageTime();
    bool  is_near      = abs(at.x - window->click_at.x) <= GetSystemMetrics(SM_CXDOUBLECLK) / 2 &&
                         abs(at.y - window->click_at.y) <= GetSystemMetrics(SM_CYDOUBLECLK) / 2;
    window->clicks     = is_near && time - window->click_time <= GetDoubleClickTime() ? window->clicks % 3 + 1 : 1;
    window->click_time = time;
    window->click_at   = at;
    if (!window_mouse_down(window, x, y, window->clicks, is_down(VK_SHIFT)) && !window->has_frame &&
        window->handle != nullptr) {
        ClientToScreen(window->handle, &at); // Windows moves it as if this were its title
        SendMessageW(window->handle, WM_NCLBUTTONDOWN, HTCAPTION, MAKELPARAM((WORD)at.x, (WORD)at.y));
        return;
    }
    if (window->dragged != nullptr && window->handle != nullptr) {
        SetCapture(window->handle);
    }
}

static void mouse_wheel(Window *window, WPARAM wparam, POINT at, bool is_sideways) {
    float notches = (float)GET_WHEEL_DELTA_WPARAM(wparam) / WHEEL_DELTA;
    ScreenToClient(window->handle, &at);
    window_mouse_wheel(window, (float)at.x / scale_of(window), (float)at.y / scale_of(window),
                       is_sideways ? notches : 0, is_sideways ? 0 : -notches);
}

static bool press_canvas(Window *window, int button, bool is_down, float x, float y) {
    if (!window_canvas_button(window, button, is_down, x, y)) {
        return false;
    }
    if (window->handle != nullptr && window->drag == DRAG_CANVAS) {
        if (GetCapture() != window->handle) { // Otherwise Windows says that it was taken away
            SetCapture(window->handle);       // Also what happens outside of the window
        }
    } else {
        ReleaseCapture();
    }
    return true;
}

static void resized(Window *window) {
    uint32_t width, height;
    client_size(window, &width, &height);
    if (IsIconic(window->handle)) {
        return;
    }
    window_redraw(window, true);
    if (window->surface != nullptr && !surface_resize(window->surface, width, height, window->dpi)) {
        renew_renderer(window->ui);
    }
    paint(window); // Now: otherwise the frame would be ahead of what is in it
}

static void limit_size(const Window *window, MINMAXINFO *info) {
    RECT least = { 0, 0, (LONG)(200 * scale_of(window)), (LONG)(80 * scale_of(window)) };
    AdjustWindowRectExForDpi(&least, STYLE, FALSE, 0, (UINT)window->dpi);
    info->ptMinTrackSize = (POINT){ least.right - least.left, least.bottom - least.top };
}

static bool set_cursor(Window *window) {
    if (window_captured_canvas(window) != nullptr) {
        SetCursor(nullptr);
        return true;
    }
    POINT at;
    GetCursorPos(&at);
    ScreenToClient(window->handle, &at);
    const Control *control = window_at(window, (float)at.x / scale_of(window), (float)at.y / scale_of(window));
    if (control == nullptr || (control->kind != CONTROL_INPUT && control->kind != CONTROL_EDITOR) ||
        !control_is_enabled(control)) {
        return false;
    }
    SetCursor(LoadCursorW(nullptr, IDC_IBEAM));
    return true;
}

static void caret_blinks(Window *window) {
    window->blinks++;
    if (window->blinks >= BLINKS_MOST) { // Stays on, so that nothing has to be drawn as long as nobody types
        KillTimer(window->handle, TIMER_CARET);
        window->blinks = 0;
    }
    InvalidateRect(window->handle, nullptr, FALSE);
}

// False: Windows does what it always does
static bool handle(Window *window, UINT message, WPARAM wparam, LPARAM lparam, LRESULT *result) {
    HWND  handle = window->handle;
    Ui   *ui     = window->ui;
    POINT at     = { GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
    float x = (float)at.x / scale_of(window), y = (float)at.y / scale_of(window);
    *result = 0;
    switch (message) {
        case WM_PAINT:
            ValidateRect(handle, nullptr);
            paint(window);
            return true;
        case WM_ERASEBKGND:
            *result = 1;
            return true;
        case WM_SIZE:
            resized(window);
            return true;
        case WM_GETMINMAXINFO:
            if (window->has_frame) {
                limit_size(window, (MINMAXINFO *)lparam);
            } else {
                ((MINMAXINFO *)lparam)->ptMinTrackSize = (POINT){ 1, 1 };
            }
            return true;
        case WM_WINDOWPOSCHANGING: {
            WINDOWPOS *change = (WINDOWPOS *)lparam;
            if (window->layer == LAYER_DESKTOP && !window->is_lifted && (change->flags & SWP_NOZORDER) == 0) {
                change->hwndInsertAfter = HWND_BOTTOM;
            }
            return false;
        }
        case WM_DPICHANGED: {
            const RECT *place = (const RECT *)lparam;
            window->dpi       = LOWORD(wparam);
            show_icon(window);
            SetWindowPos(handle, nullptr, place->left, place->top, place->right - place->left,
                         place->bottom - place->top, SWP_NOZORDER | SWP_NOACTIVATE);
            if (window->handle != nullptr) {
                resized(window);
            }
            return true;
        }
        case WM_SETTINGCHANGE:
        case WM_SYSCOLORCHANGE:
        case WM_THEMECHANGED:
        case WM_DWMCOLORIZATIONCOLORCHANGED:
            ui_restyle(ui);
            return false;
        case WM_NCACTIVATE: // See backdrop.h
            if (window->is_clear) {
                *result = DefWindowProcW(handle, message, TRUE, lparam);
            }
            return window->is_clear;
        case WM_ENABLE: // Dialogs do that to the window they belong to
            window->is_waiting = wparam == FALSE;
            window_redraw(window, false);
            return false;
        case WM_CLOSE:
            if (window->on_close != 0) {
                event_post(ui->app, window->on_close, &(Value){});
            } else {
                window_close(window);
            }
            return true;
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
            window->is_active = message == WM_SETFOCUS;
            if (!window->is_active && window_canvas(window) != nullptr) {
                canvas_let_go(window->focus);
            }
            window->alt_alone = false;
            window_caret_moved(window);
            window_redraw(window, false);
            return true;
        case WM_MOUSEMOVE:
            if (window->hot == nullptr) {
                TrackMouseEvent(
                    &(TRACKMOUSEEVENT){ .cbSize = sizeof(TRACKMOUSEEVENT), .dwFlags = TME_LEAVE, .hwndTrack = handle });
            }
            window_mouse_move(window, x, y);
            return true;
        case WM_MOUSELEAVE:
            window_set_hot(window, nullptr);
            return true;
        case WM_LBUTTONDOWN:
            if (!press_canvas(window, 0, true, x, y)) {
                mouse_down(window, x, y, at);
            }
            return true;
        case WM_LBUTTONUP:
            if (!press_canvas(window, 0, false, x, y)) {
                window_mouse_up(window, x, y);
                ReleaseCapture();
            }
            return true;
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP:
            return press_canvas(window, message == WM_RBUTTONDOWN ? 1 : 2, message != WM_MBUTTONUP, x, y);
        case WM_XBUTTONDOWN:
        case WM_XBUTTONUP:
            *result = 1;
            return press_canvas(window, HIWORD(wparam) == XBUTTON1 ? 3 : 4, message == WM_XBUTTONDOWN, x, y);
        case WM_INPUT:
            if (window_captured_canvas(window) != nullptr) {
                canvas_raw_input(window->focus, lparam);
            }
            return false;   // Windows frees it
        case WM_CANCELMODE: // As when a message of the system appears
            if (window_canvas(window) != nullptr) {
                canvas_let_go(window->focus);
            }
            return false;
        case WM_CAPTURECHANGED:
            if (window->drag == DRAG_CANVAS) {
                canvas_drop_buttons(window->dragged);
            }
            window->dragged = nullptr;
            window->drag    = DRAG_NONE;
            window_redraw(window, false);
            return true;
        case WM_RBUTTONUP:
            press_canvas(window, 1, false, x, y);
            if (window_captured_canvas(window) == nullptr) {
                window_open_menu(window, x, y, true);
            }
            return true;
        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL:
            mouse_wheel(window, wparam, at, message == WM_MOUSEHWHEEL);
            return true;
        case WM_SETCURSOR:
            *result = 1;
            return LOWORD(lparam) == HTCLIENT && set_cursor(window);
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            window->alt_alone = wparam == VK_MENU && (window->alt_alone || (lparam & 1 << 30) == 0);
            return key_down(window, wparam, lparam);
        case WM_SYSKEYUP:
        case WM_KEYUP:
            if (window_canvas(window) != nullptr) {
                canvas_key(window->focus, wparam, lparam, false);
                if (wparam == VK_MENU && window->bar == nullptr) {
                    return true; // Windows would open the menu of the window
                }
            }
            return (wparam == VK_MENU && alt_up(window)) || wparam == VK_F10;
        case WM_CHAR:
            window_character(window, (wchar_t)wparam);
            return true;
        case WM_TIMER:
            if (wparam == TIMER_CARET) {
                caret_blinks(window);
            } else if (wparam == TIMER_DESKTOP) {
                KillTimer(handle, TIMER_DESKTOP);
                follow_desktop(window);
            } else if (wparam == TIMER_MOTION) {
                KillTimer(handle, TIMER_MOTION); // Drawing sets it again as long as something moves
                window_redraw(window, false);
            } else {
                loop_turn(ui->app->loop);
            }
            return true;
        case WM_ENTERSIZEMOVE: // Windows runs a loop of its own until the user lets go
            window_place(window, &window->moved_from);
            window_keep_turning(window, true);
            return true;
        case WM_ENTERMENULOOP:
            window_keep_turning(window, true);
            return true;
        case WM_EXITSIZEMOVE:
            tell_move(window);
            window_keep_turning(window, false);
            return true;
        case WM_EXITMENULOOP:
            window_keep_turning(window, false);
            return true;
        case WM_GETOBJECT:
            window_update(window);
            *result = accessible_answer(&window->accessible, window_list_parts, WM_ACCESS, handle, wparam, lparam);
            return true;
        case WM_ACCESS:
            window_use_part(window, wparam, lparam);
            return true;
        default:
            return false;
    }
}

static LRESULT CALLBACK procedure(HWND handle_, UINT message, WPARAM wparam, LPARAM lparam) {
    Window *window = (Window *)GetWindowLongPtrW(handle_, GWLP_USERDATA);
    LRESULT result = 0;
    if (window == nullptr) {
        return DefWindowProcW(handle_, message, wparam, lparam);
    }
    window->users++; // Anything can close it, and then this goes on with an empty shell
    bool is_done = handle(window, message, wparam, lparam, &result);
    if (window->handle != nullptr &&
        ((message >= WM_MOUSEFIRST && message <= WM_MOUSELAST) || message == WM_MOUSELEAVE)) {
        tip_follow(window, message, wparam, lparam);
    }
    window_release(window);
    return is_done ? result : DefWindowProcW(handle_, message, wparam, lparam);
}

// A few at once, so that tasks also have their turn while there are always more
static void pump(void) {
    MSG message;
    for (int i = 0; i < MESSAGES_AT_ONCE && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE); i++) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}

// ---- Life

// Menus and the scroll bars of Windows become dark only with functions that are not documented. All programs of Windows
// use them, and without them the menus are light
static void allow_dark_menus(void) {
    HMODULE library = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    enum { ALLOW_DARK = 1, SET_PREFERRED_APP_MODE = 135 };
    HKEY  key;
    DWORD build = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", 0, KEY_READ, &key) == 0) {
        wchar_t text[16] = L"";
        DWORD   size     = sizeof(text);
        RegGetValueW(key, nullptr, L"CurrentBuildNumber", RRF_RT_REG_SZ, nullptr, text, &size);
        build = wcstoul(text, nullptr, 10);
        RegCloseKey(key);
    }
    if (library != nullptr && build >= 18362) { // Before, this number belonged to another function
        FARPROC found = GetProcAddress(library, MAKEINTRESOURCEA(SET_PREFERRED_APP_MODE));
        if (found != nullptr) {
            ((int(WINAPI *)(int))(void (*)(void))found)(ALLOW_DARK);
        }
    }
}

bool ui_prepare(Ui *ui, Error *error) {
    static bool is_registered;
    if (ui->renderer != nullptr) {
        return true;
    }
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (!is_registered) {
        WNDCLASSEXW class = { .cbSize        = sizeof(class),
                              .lpfnWndProc   = procedure,
                              .hInstance     = GetModuleHandleW(nullptr),
                              .hIcon         = load_icon(SM_CXICON, SM_CYICON, USER_DEFAULT_SCREEN_DPI),
                              .hCursor       = LoadCursorW(nullptr, IDC_ARROW),
                              .lpszClassName = WINDOW_CLASS,
                              .hIconSm       = load_icon(SM_CXSMICON, SM_CYSMICON, USER_DEFAULT_SCREEN_DPI) };
        is_registered     = RegisterClassExW(&class) != 0;
        allow_dark_menus();
    }
    ui->has_com = ui->has_com || SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
    ui->style   = style_get();
    loop_set_pump(ui->app->loop, pump);
    return create_renderer(ui) || error_set(error, "unavailable", "window", "Windows cannot draw with Direct2D here");
}

// In the middle of the monitor that the user works on if the app does not say where, as large as what is in it needs
static void place(Window *window, const WindowOptions *options) {
    MONITORINFO monitor = { .cbSize = sizeof(monitor) };
    float       scale   = scale_of(window);
    DWORD       style   = (DWORD)GetWindowLongPtrW(window->handle, GWL_STYLE);
    RECT        frame   = {};
    GetMonitorInfoW(MonitorFromWindow(window->handle, MONITOR_DEFAULTTOPRIMARY), &monitor);
    AdjustWindowRectExForDpi(&frame, style, FALSE, 0, (UINT)window->dpi);
    float most_width  = (float)(monitor.rcWork.right - monitor.rcWork.left - (frame.right - frame.left)) / scale;
    float most_height = (float)(monitor.rcWork.bottom - monitor.rcWork.top - (frame.bottom - frame.top)) / scale;
    float width       = options->width;
    if (width <= 0) {
        width = ceilf(control_natural_width(window->root));
        width = width < WIDTH_LEAST && window->has_frame ? WIDTH_LEAST : width > WIDTH_MOST ? WIDTH_MOST : width;
    }
    width             = width < most_width ? width : most_width;
    float height      = options->height > 0 ? options->height : ceilf(control_height(window->root, width));
    height            = height < most_height ? height : most_height;
    int   full_width  = (int)(width * scale) + frame.right - frame.left;
    int   full_height = (int)(height * scale) + frame.bottom - frame.top;
    POINT at          = { (monitor.rcWork.left + monitor.rcWork.right - full_width) / 2,
                          (monitor.rcWork.top + monitor.rcWork.bottom - full_height) / 2 };
    at                = options->has_place ? find_place(options->x, options->y, full_width, full_height) : at;
    SetWindowPos(window->handle, nullptr, at.x, at.y, full_width, full_height, SWP_NOZORDER | SWP_NOACTIVATE);
}

static bool add_bar(Window *window, Menu *menus) {
    Ui *ui      = window->ui;
    window->bar = control_create(ui, CONTROL_ROW);
    bool ok     = window->bar != nullptr;
    for (size_t i = 0; i < menus->count && ok; i++) {
        Control *control = control_create(ui, CONTROL_MENU);
        ok               = control != nullptr;
        if (ok) { // Each takes over what is in it
            MenuItem *item       = &menus->items[i];
            control->text        = item->text;
            control->menu        = item->inside;
            control->is_disabled = item->is_disabled;
            item->text           = (WideText){};
            item->inside         = nullptr;
            control_add(window->bar, control);
            control_release(control);
        }
    }
    if (ok) {
        window->bar->padding = 2;
        control_add(window->root, window->bar);
    }
    control_release(window->bar);
    window->bar = ok ? window->bar : nullptr;
    return ok;
}

static bool create_handle(Window *window, const WindowOptions *options) {
    wchar_t title[256] = L"";
    MultiByteToWideChar(CP_UTF8, 0, options->title.data, (int)options->title.length, title, 255);
    // On its monitor from the start, because that decides about its scale
    POINT at       = options->has_place ? find_place(options->x, options->y, 100, 100) : (POINT){};
    int   usual    = !options->has_place && options->has_frame ? CW_USEDEFAULT : 0;
    DWORD more     = WS_EX_NOREDIRECTIONBITMAP | (options->is_in_taskbar ? 0 : WS_EX_TOOLWINDOW);
    window->handle = CreateWindowExW(more, WINDOW_CLASS, title,
                                     !options->has_frame     ? STYLE_BARE
                                     : options->is_resizable ? STYLE
                                                             : STYLE_FIXED,
                                     options->has_place ? at.x : usual, options->has_place ? at.y : usual, 100, 100,
                                     nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    return window->handle != nullptr;
}

Window *window_create(Ui *ui, const WindowOptions *options, Control *content, Error *error) {
    Window *window = ui_prepare(ui, error) ? app_allocate(ui->app, sizeof(*window)) : nullptr;
    bool    ok     = window != nullptr;
    if (ok) {
        *window = (Window){ .ui             = ui,
                            .users          = 1,
                            .is_resizable   = options->is_resizable,
                            .needs_layout   = true,
                            .has_frame      = options->has_frame,
                            .has_background = options->has_background,
                            .background     = options->background,
                            .radius         = options->is_frost ? backdrop_radius(options->radius) : options->radius,
                            .is_frost       = options->is_frost };
        restyle(window);
        window->root    = control_create(ui, CONTROL_COLUMN);
        window->content = content;
        ok = window->root != nullptr && (options->bar_menus == nullptr || add_bar(window, options->bar_menus));
    }
    menu_free(ui->app, options->bar_menus);
    if (!ok) {
        if (window != nullptr) {
            window_release(window);
            error_set(error, "no_memory", "window", "no memory for a window");
        } else if (error->code == nullptr) {
            error_set(error, "no_memory", "window", "no memory for a window");
        }
        return nullptr;
    }
    if (!create_handle(window, options)) {
        error_set_os(error, "window", GetLastError());
        window_release(window);
        return nullptr;
    }
    control_add(window->root, content);
    control_release(content);
    window->root->window = window;
    window->dpi          = (float)GetDpiForWindow(window->handle);
    window->on_close     = options->on_close;
    window->on_move      = options->on_move;
    window->users++; // The user
    window->next = ui->first;
    ui->first    = window;
    loop_hold(ui->app->loop, 1);
    show_title_dark(window);
    place(window, options);
    show_backdrop(window);
    window->dpi = (float)GetDpiForWindow(window->handle);
    show_icon(window);
    window->focus = nullptr;
    SetWindowLongPtrW(window->handle, GWLP_USERDATA, (LONG_PTR)window);
    paint(window); // Before it is there, so that it does not appear empty
    window_key(window, VK_TAB, false, false, false);
    window->shows_focus = false;
    window_set_layer(window, options->layer);
    if (options->is_click_through) {
        window_set_click_through(window, true);
    }
    // One on the desktop does not disturb whatever the user is doing
    ShowWindow(window->handle, window->layer == LAYER_DESKTOP ? SW_SHOWNOACTIVATE : SW_SHOWNORMAL);
    if (window->handle != nullptr && window->layer != LAYER_DESKTOP) {
        SetForegroundWindow(window->handle);
    }
    return window;
}

void window_release(Window *window) {
    if (--window->users == 0) {
        control_release(window->root);
        app_free(window->ui->app, window, sizeof(*window));
    }
}

// Before the windows of its canvases go with the one around them
static void leave_window(Control *root) {
    for (Control *control = root; control != nullptr; control = control_next(root, control)) {
        if (control->canvas != nullptr) {
            canvas_leave(control);
        }
        image_destroy(control->drawing); // It belongs to the renderer, which may be another one in the next window
        control->drawing = nullptr;
        control->motion  = (Motion){};
    }
}

void window_close(Window *window) {
    HWND handle = window->handle;
    Ui  *ui     = window->ui;
    if (handle == nullptr) {
        return;
    }
    leave_window(window->root);
    accessible_close(&window->accessible);
    SetWindowLongPtrW(handle, GWLP_USERDATA, 0); // Nothing more comes from Windows
    window->handle = window->tip = nullptr;
    window->tip_length           = 0;
    window->focus = window->hot = window->dragged = nullptr;
    window->drag                                  = DRAG_NONE;
    surface_destroy(window->surface);
    window->surface      = nullptr;
    window->root->window = nullptr;
    DestroyWindow(handle);
    Window **place = &ui->first;
    while (*place != window) {
        place = &(*place)->next;
    }
    *place = window->next;
    watch_desktop(ui);
    callback_release(ui->app, window->on_close);
    callback_release(ui->app, window->on_move);
    window->on_close = window->on_move = 0;
    // Functions often use the control they belong to. Then each would keep the other one for ever
    for (Control *control = window->root; control != nullptr; control = control_next(window->root, control)) {
        control_forget_callbacks(control);
    }
    loop_hold(ui->app->loop, -1);
    window_release(window);
}

void window_set_title(Window *window, Text title) {
    wchar_t wide[256] = L"";
    MultiByteToWideChar(CP_UTF8, 0, title.data, (int)title.length, wide, 255);
    if (window->handle != nullptr) {
        SetWindowTextW(window->handle, wide);
    }
}

void window_forget(Window *window, Control *control) {
    leave_window(control);
    Control **places[] = { &window->focus, &window->hot, &window->dragged };
    for (int i = 0; i < 3; i++) {
        const Control *inner = *places[i];
        while (inner != nullptr && inner != control) {
            inner = inner->parent;
        }
        *places[i] = inner == nullptr ? *places[i] : nullptr;
    }
    window->drag = window->dragged != nullptr ? window->drag : DRAG_NONE;
    if (window->focus == nullptr) {
        window_caret_moved(window);
    }
}
