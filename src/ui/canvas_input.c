// What the user does on a canvas. All of it is let go when the canvas loses the keyboard, so that no key stays down
#include "ui/canvas.h"

#include <math.h>

static const char *const BUTTON_NAMES[] = { "left", "right", "middle", "back", "forward" };
static const char *const BUTTON_KEYS[]  = { "MouseLeft", "MouseRight", "MouseMiddle", "MouseBack", "MouseForward" };

static CanvasInput *input_of(const Control *control) {
    return &control->canvas->input;
}

static void post(Control *control, Callback callback, const Value *arguments, int count) {
    event_call(control->ui->app, &(EventCall){ .callback = callback, .arguments = arguments, .count = count });
}

bool canvas_takes_focus(const Control *control) {
    return input_of(control)->takes_keys;
}

// ---- Keyboard

static void tell_key(Control *control, int code, bool is_down) {
    CanvasInput *input = input_of(control);
    const char  *name  = key_name(code);
    if (input->keys[code] == is_down) {
        return; // Windows repeats keys that are held
    }
    input->keys[code] = is_down;
    if (name != nullptr) {
        post(control, input->on_key, (Value[]){ value_text(text_of(name)), value_boolean(is_down) }, 2);
    }
}

void canvas_key(Control *control, WPARAM key, LPARAM data, bool is_down) {
    tell_key(control, key_code_of(key, data), is_down);
    if (key == VK_SHIFT && !is_down) { // While one of the two is still held, Windows does not tell about the other one
        static const struct {
            int key, code;
        } BOTH[] = { { VK_LSHIFT, 0x2A }, { VK_RSHIFT, 0x36 } };
        for (int i = 0; i < 2; i++) {
            if (GetKeyState(BOTH[i].key) >= 0) {
                tell_key(control, BOTH[i].code, false);
            }
        }
    }
}

void canvas_character(Control *control, const wchar_t *text, int length) {
    char bytes[8];
    int  count = WideCharToMultiByte(CP_UTF8, 0, text, length, bytes, sizeof(bytes), nullptr, nullptr);
    if (count > 0) {
        post(control, input_of(control)->on_text, (Value[]){ value_text((Text){ bytes, (size_t)count }) }, 1);
    }
}

bool canvas_is_down(const Control *control, Text name, bool *is_down) {
    const CanvasInput *input = input_of(control);
    int                code  = key_find(name);
    if (code >= 0) {
        *is_down = input->keys[code];
        return true;
    }
    for (int i = 0; i < CANVAS_BUTTONS; i++) {
        if (text_equals(name, BUTTON_KEYS[i])) {
            *is_down = input->buttons[i];
            return true;
        }
    }
    return false;
}

// ---- Mouse. It can move thousands of times each second, so moves are added up while the function for them runs

static void tell_move(Control *control);

static void move_ended(void *user, bool) {
    Control *control                   = user;
    input_of(control)->is_telling_move = false;
    tell_move(control);
    control_release(control);
}

static void tell_move(Control *control) {
    CanvasInput *input = input_of(control);
    if (!input->has_moved || input->is_telling_move || input->on_move == 0) {
        return;
    }
    Value arguments[] = { value_number(input->x), value_number(input->y), value_number(input->dx),
                          value_number(input->dy) };
    input->has_moved  = false;
    input->dx = input->dy  = 0;
    input->is_telling_move = true;
    control_hold(control);
    event_call(
        control->ui->app,
        &(EventCall){
            .callback = input->on_move, .arguments = arguments, .count = 4, .ended = move_ended, .user = control });
}

static void set_place(Control *control, float x, float y) {
    CanvasInput *input = input_of(control);
    double       new_x = (double)(x - control->box.x), new_y = (double)(y - control->box.y);
    if (input->was_here) {
        input->dx += new_x - input->x;
        input->dy += new_y - input->y;
    }
    input->has_moved = input->has_moved || !input->was_here || new_x != input->x || new_y != input->y;
    input->was_here = input->is_over = true;
    input->x                         = new_x;
    input->y                         = new_y;
}

void canvas_move(Control *control, float x, float y) {
    if (!input_of(control)->is_captured) {
        set_place(control, x, y);
        canvas_boxes_hover(control->canvas);
        tell_move(control);
    }
}

void canvas_mouse_by(Control *control, double dx, double dy) {
    CanvasInput *input = input_of(control);
    if (input->is_captured) {
        input->dx += dx;
        input->dy += dy;
        input->has_moved = true;
        tell_move(control);
    }
}

void canvas_mouse_left(Control *control) {
    input_of(control)->is_over = false;
    canvas_boxes_hover(control->canvas);
}

static void tell_button(Control *control, int button, bool is_down) {
    CanvasInput *input = input_of(control);
    CanvasView  *view  = control->canvas;
    if (input->buttons[button] == is_down) {
        return;
    }
    input->buttons[button] = is_down;
    if (button == 0 && view->pressed != 0) { // A box has it, from the beginning to the end
        view->pressed = is_down ? view->pressed : 0;
        return;
    }
    post(control, input->on_button,
         (Value[]){ value_text(text_of(BUTTON_NAMES[button])), value_boolean(is_down), value_number(input->x),
                    value_number(input->y) },
         4);
}

void canvas_button(Control *control, int button, bool is_down, float x, float y) {
    if (!input_of(control)->is_captured) {
        set_place(control, x, y);
    }
    if (button == 0 && is_down) {
        canvas_boxes_press(control->canvas);
    } else if (button == 0) {
        canvas_boxes_click(control->canvas);
    }
    tell_button(control, button, is_down);
}

bool canvas_has_button_down(const Control *control) {
    bool found = false;
    for (int i = 0; i < CANVAS_BUTTONS; i++) {
        found = found || input_of(control)->buttons[i];
    }
    return found;
}

bool canvas_wheel(Control *control, double dx, double dy) {
    UINT lines = 3;
    SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
    if (canvas_boxes_wheel(control->canvas,
                           dy * (lines == WHEEL_PAGESCROLL ? 10 : lines) * (double)list_row_height(control->ui))) {
        return true;
    }
    if (input_of(control)->on_wheel == 0) {
        return false;
    }
    post(control, input_of(control)->on_wheel, (Value[]){ value_number(dx), value_number(dy) }, 2);
    return true;
}

// ---- Only for the canvas

static bool watch_mouse(HWND window) {
    enum { DESKTOP_PAGE = 1, MOUSE = 2 };
    return RegisterRawInputDevices(
        &(RAWINPUTDEVICE){ DESKTOP_PAGE, MOUSE, window != nullptr ? 0 : RIDEV_REMOVE, window }, 1,
        sizeof(RAWINPUTDEVICE));
}

static void free_mouse(Control *control) {
    CanvasInput *input = input_of(control);
    if (input->is_captured) {
        input->is_captured = false;
        watch_mouse(nullptr);
        ClipCursor(nullptr);
        SetCursorPos(input->kept_at.x, input->kept_at.y);
        SetCursor(LoadCursorW(nullptr, IDC_ARROW));
    }
}

bool canvas_capture(Control *control, bool on) {
    CanvasInput  *input  = input_of(control);
    const Window *window = control_window(control);
    if (!on || window == nullptr || !window_is_typing(window, control)) {
        free_mouse(control);
        return false;
    }
    if (input->is_captured || !watch_mouse(window->handle)) {
        return input->is_captured;
    }
    // It stays in one place that belongs to the canvas, so that clicks do not go to other windows
    Box   view = control_view(control);
    POINT at   = window_to_screen(window, view.x + view.width / 2, view.y + view.height / 2);
    GetCursorPos(&input->kept_at);
    SetCursorPos(at.x, at.y);
    ClipCursor(&(RECT){ at.x, at.y, at.x + 1, at.y + 1 });
    SetCursor(nullptr);
    input->is_captured = true;
    return true;
}

void canvas_raw_input(Control *control, LPARAM lparam) {
    RAWINPUT     raw;
    UINT         size  = sizeof(raw);
    CanvasInput *input = input_of(control);
    if (GetRawInputData((HRAWINPUT)lparam, RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER)) == (UINT)-1 ||
        raw.header.dwType != RIM_TYPEMOUSE) {
        return;
    }
    LONG x = raw.data.mouse.lLastX, y = raw.data.mouse.lLastY;
    if ((raw.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) != 0) { // Over a remote desktop: 0 to 65,535 on the screen
        POINT last          = input->absolute;
        bool  has_last      = input->has_absolute;
        input->absolute     = (POINT){ x, y };
        input->has_absolute = true;
        x                   = has_last ? MulDiv(x - last.x, GetSystemMetrics(SM_CXSCREEN), 65'536) : 0;
        y                   = has_last ? MulDiv(y - last.y, GetSystemMetrics(SM_CYSCREEN), 65'536) : 0;
    }
    if (x != 0 || y != 0) {
        canvas_mouse_by(control, x, y);
    }
}

void canvas_drop_buttons(Control *control) {
    for (int i = 0; i < CANVAS_BUTTONS; i++) {
        tell_button(control, i, false);
    }
}

void canvas_let_go(Control *control) {
    free_mouse(control);
    for (int i = 0; i < KEY_COUNT; i++) {
        tell_key(control, i, false);
    }
    canvas_drop_buttons(control);
}
