// What the user does with the mouse and the keyboard
#include "ui/canvas.h"

#include <math.h>
#include <stdlib.h>

static void post(Control *control, Callback callback, Value value) {
    event_post(control->ui->app, callback, &value);
}

static Value text_value(const Control *control, char **block) {
    const Edit *edit = &control->edit;
    int bytes = edit->length > 0
                    ? WideCharToMultiByte(CP_UTF8, 0, edit->text, (int)edit->length, nullptr, 0, nullptr, nullptr)
                    : 0;
    *block    = malloc((size_t)bytes + 1);
    if (*block == nullptr) {
        return (Value){};
    }
    if (bytes > 0) {
        WideCharToMultiByte(CP_UTF8, 0, edit->text, (int)edit->length, *block, bytes, nullptr, nullptr);
    }
    return value_text((Text){ *block, (size_t)bytes });
}

static void post_text(Control *control, Callback callback) {
    if (callback != 0) {
        char *block;
        Value value = text_value(control, &block);
        if (block != nullptr) {
            post(control, callback, value);
        }
        free(block);
    }
}

// ---- What controls do

bool control_takes_focus(const Control *control) {
    bool can = control->canvas != nullptr ? canvas_takes_focus(control)
                                          : control->kind != CONTROL_PROGRESS && control->kind < CONTROL_CANVAS;
    return control->kind >= CONTROL_BUTTON && can && control_is_enabled(control);
}

static bool is_edit(const Control *control) {
    return control != nullptr && (control->kind == CONTROL_INPUT || control->kind == CONTROL_EDITOR);
}

static bool is_list(const Control *control) {
    return control->kind == CONTROL_LIST || control->kind == CONTROL_TABLE;
}

double control_fit_value(const Control *control, double value) {
    if (control->step > 0) {
        value = control->least + round((value - control->least) / control->step) * control->step;
    }
    return value < control->least ? control->least : value > control->most ? control->most : value;
}

void control_set_value(Control *control, double value) {
    value = control_fit_value(control, value);
    if (value != control->value) {
        control->value = value;
        control_changed(control, false);
        post(control, control->on_change, value_number(value));
    }
}

void control_select(Control *control, size_t index) {
    size_t count = is_list(control) ? control_rows(control) : control->items.count;
    if (index == 0 || index > count || index == control->selected) {
        return;
    }
    control->selected = index;
    if (is_list(control)) {
        control_reveal_row(control, index);
    }
    control_changed(control, control->kind == CONTROL_TABS);
    post(control, control->on_change, value_integer((int64_t)index));
}

static POINT below(const Window *window, Box box) {
    return window_to_screen(window, box.x, box.y + box.height);
}

// Windows runs a loop of its own as long as the menu is open, in which anything can happen
static void open_menu(Control *control) {
    Window *window = control_window(control);
    control_hold(control);
    if (control->kind == CONTROL_MENU) {
        menu_show(window, control->menu, below(window, control->box));
    } else {
        size_t chosen = menu_choose(window, &control->items, control->selected, below(window, control_body(control)));
        if (control_is_enabled(control) && control_window(control) != nullptr) {
            control_select(control, chosen);
        }
    }
    control_release(control);
}

void control_use(Control *control) {
    switch (control->kind) {
        case CONTROL_BUTTON:
            post(control, control->on_use, (Value){});
            break;
        case CONTROL_SWITCH:
        case CONTROL_CHECK:
            control->is_on = !control->is_on;
            control_changed(control, false);
            post(control, control->on_change, value_boolean(control->is_on));
            break;
        case CONTROL_CHOICE:
        case CONTROL_MENU:
            open_menu(control);
            break;
        case CONTROL_INPUT:
            post_text(control, control->on_use);
            break;
        case CONTROL_LIST:
        case CONTROL_TABLE:
            if (control->selected > 0) {
                post(control, control->on_use, value_integer((int64_t)control->selected));
            }
            break;
        default:
            break;
    }
}

void control_edited(Control *control, bool is_changed) {
    Window *window = control_window(control);
    if (is_changed) {
        layout_destroy(control->content);
        control->content = nullptr;
    }
    control_changed(control, false);
    if (window != nullptr) {
        window_update(window);
        control_reveal_caret(control);
        if (window->focus == control) {
            window_caret_moved(window);
        }
    }
}

// By the user
static void edited(Control *control, bool is_changed) {
    control->wanted = -1;
    control_edited(control, is_changed);
    if (is_changed) {
        post_text(control, control->on_change);
    }
}

void control_replace_text(Control *control, WideText text) {
    bool is_changed = text.length > 0 ? edit_insert(&control->edit, text.data, text.length)
                                      : edit_delete(&control->edit, EDIT_CHARACTER, true);
    edited(control, is_changed);
}

// ---- Focus

void window_set_focus(Window *window, Control *control, bool by_keyboard) {
    if (control != nullptr && !control_takes_focus(control)) {
        return;
    }
    window->shows_focus = by_keyboard;
    if (window->focus != control) {
        if (window_canvas(window) != nullptr) {
            canvas_let_go(window->focus);
        }
        window->focus = control;
        window->half  = 0;
        if (is_edit(control) && by_keyboard && control->kind == CONTROL_INPUT) {
            edit_select_all(&control->edit);
        }
        window_caret_moved(window);
    }
    if (control != nullptr) {
        window_update(window);
        control_reveal(control);
    }
    window_redraw(window, false);
}

// The next one after `from`, going around. nullptr: there is none
static Control *find_focus(Window *window, const Control *from, bool forward) {
    Control *first = nullptr, *last = nullptr, *before = nullptr;
    bool     is_after = false;
    for (Control *control = window->root; control != nullptr; control = control_after(window->root, control)) {
        if (control == from) {
            is_after = true;
            if (!forward && before != nullptr) {
                return before;
            }
        } else if (control->kind != CONTROL_MENU && control_takes_focus(control)) {
            if (is_after && forward) {
                return control;
            }
            first  = first != nullptr ? first : control;
            last   = control;
            before = control;
        }
    }
    return forward ? first : last;
}

// ---- Canvas

Control *window_canvas(const Window *window) {
    return window->focus != nullptr && window->focus->canvas != nullptr ? window->focus : nullptr;
}

Control *window_captured_canvas(const Window *window) {
    Control *control = window_canvas(window);
    return control != nullptr && control->canvas->input.is_captured ? control : nullptr;
}

// ---- Mouse

Control *window_at(Window *window, float x, float y) {
    Control *found = nullptr;
    for (Control *control = window->root; control != nullptr; control = control_after(window->root, control)) {
        Box view = control_view(control);
        if (x >= view.x && x < view.x + view.width && y >= view.y && y < view.y + view.height) {
            found = control;
        }
    }
    return found;
}

// The one whose scroll bar is here. `thumb` is empty if there is nothing to scroll
static Control *scroller_at(Window *window, float x, float y, Box *view, Box *thumb, float *content) {
    constexpr float WIDTH = 13;
    for (Control *control = window_at(window, x, y); control != nullptr; control = control->parent) {
        if (control_scroller(control, view, content) && *content > view->height) {
            Box body    = control->kind == CONTROL_COLUMN ? control->box : control_body(control);
            view->x     = body.x;
            view->width = body.width;
            *thumb      = scroll_thumb(*view, *content, control->offset);
            if (x >= body.x + body.width - WIDTH && y >= view->y && y < view->y + view->height) {
                return control;
            }
        }
    }
    return nullptr;
}

static size_t text_at(Control *control, float x, float y) {
    Box  box     = edit_box(control);
    bool is_down = control->kind == CONTROL_EDITOR;
    return layout_nearest(control_content(control), x - box.x + (is_down ? 0 : control->offset),
                          is_down ? y - box.y + control->offset : 0);
}

static void set_slider(Control *control, float x) {
    Box track = slider_track(control);
    control_set_value(control,
                      control->least + (double)((x - track.x) / track.width) * (control->most - control->least));
}

void window_set_hot(Window *window, Control *control) {
    if (window->hot != control) {
        if (window->hot != nullptr && window->hot->canvas != nullptr) {
            canvas_mouse_left(window->hot);
        }
        window->hot = control;
        window_redraw(window, false);
    }
}

void window_mouse_move(Window *window, float x, float y) {
    Control *control  = window->dragged;
    window->pointer_x = x;
    window->pointer_y = y;
    window_set_hot(window, window_at(window, x, y));
    if (window_hot_part(window) != window->hot_part) {
        window_redraw(window, false);
    }
    Control *canvas = control != nullptr ? control : window->hot;
    if (canvas != nullptr && canvas->canvas != nullptr) {
        if (control_is_enabled(canvas)) {
            canvas_move(canvas, x, y);
        }
        return;
    }
    if (control == nullptr) {
        return;
    }
    if (window->drag == DRAG_SLIDER) {
        set_slider(control, x);
    } else if (window->drag == DRAG_TEXT) {
        edit_point(&control->edit, text_at(control, x, y), true);
        edited(control, false);
    } else if (window->drag == DRAG_THUMB) {
        Box   view;
        float content;
        if (control_scroller(control, &view, &content)) {
            float room = view.height - scroll_thumb(view, content, 0).height;
            control_scroll_to(control,
                              room > 0 ? (y - window->drag_from - view.y) * (content - view.height) / room : 0);
        }
    }
}

static bool press_scroll_bar(Window *window, float x, float y) {
    Box      view, thumb;
    float    content;
    Control *control = scroller_at(window, x, y, &view, &thumb, &content);
    if (control == nullptr) {
        return false;
    }
    if (y >= thumb.y && y < thumb.y + thumb.height) {
        window->dragged   = control;
        window->drag      = DRAG_THUMB;
        window->drag_from = y - thumb.y;
    } else {
        control_scroll_to(control, control->offset + (y < thumb.y ? -view.height : view.height));
    }
    return true;
}

static size_t row_at(Control *control, float y) {
    Box   view;
    float content;
    control_scroller(control, &view, &content);
    float  row   = (y - view.y + control->offset) / list_row_height(control->ui);
    size_t index = y >= view.y && row >= 0 ? (size_t)row + 1 : 0;
    return index <= control_rows(control) ? index : 0;
}

static size_t tab_at(Control *control, float x, float y) {
    for (size_t i = 0; i < control->items.count; i++) {
        Box box = tab_box(control, i);
        if (x >= box.x && x < box.x + box.width && y < box.y + box.height) {
            return i + 1;
        }
    }
    return 0;
}

size_t window_hot_part(Window *window) {
    Control *control = window->dragged == nullptr ? window->hot : nullptr;
    if (control == nullptr || !control_is_enabled(control)) {
        return 0;
    }
    return is_list(control)                ? row_at(control, window->pointer_y)
           : control->kind == CONTROL_TABS ? tab_at(control, window->pointer_x, window->pointer_y)
                                           : 0;
}

static void press_edit(Window *window, Control *control, float x, float y, int clicks, bool shift) {
    size_t at = text_at(control, x, y);
    if (clicks == 1) {
        edit_point(&control->edit, at, shift);
        window->dragged = control;
        window->drag    = DRAG_TEXT;
    } else if (clicks == 2 && !control->is_password) {
        edit_select_word(&control->edit, at);
    } else {
        edit_select_line(&control->edit, at);
    }
    edited(control, false);
}

bool window_mouse_down(Window *window, float x, float y, int clicks, bool shift) {
    Control *control = window_at(window, x, y);
    if (press_scroll_bar(window, x, y)) {
        return true;
    }
    if (control == nullptr || !control_takes_focus(control)) {
        return false;
    }
    if (control->kind != CONTROL_MENU) {
        window_set_focus(window, control, false);
    }
    switch (control->kind) {
        case CONTROL_BUTTON:
        case CONTROL_SWITCH:
        case CONTROL_CHECK:
            window->dragged = control;
            window->drag    = DRAG_PRESS;
            window_redraw(window, false);
            break;
        case CONTROL_CHOICE:
        case CONTROL_MENU:
            control_use(control);
            break;
        case CONTROL_SLIDER:
            window->dragged = control;
            window->drag    = DRAG_SLIDER;
            set_slider(control, x);
            break;
        case CONTROL_INPUT:
        case CONTROL_EDITOR:
            press_edit(window, control, x, y, clicks, shift);
            break;
        case CONTROL_LIST:
        case CONTROL_TABLE: {
            size_t row = row_at(control, y);
            control_select(control, row);
            if (row > 0 && clicks == 2) {
                control_use(control);
            }
            break;
        }
        case CONTROL_TABS:
            control_select(control, tab_at(control, x, y));
            break;

        default:
            break;
    }
    return true;
}

void window_mouse_up(Window *window, float x, float y) {
    Control *control  = window->dragged;
    bool     is_press = window->drag == DRAG_PRESS;
    window->dragged   = nullptr;
    window->drag      = DRAG_NONE;
    window_redraw(window, false);
    if (control != nullptr && is_press && window_at(window, x, y) == control && control_is_enabled(control)) {
        control_use(control);
    }
}

bool window_canvas_button(Window *window, int button, bool is_down, float x, float y) {
    Box      view, thumb;
    float    content;
    Control *control = window->drag == DRAG_CANVAS ? window->dragged : window_captured_canvas(window);
    if (control == nullptr) {
        control = window_at(window, x, y);
    }
    if (control == nullptr || control->canvas == nullptr ||
        (window->drag != DRAG_NONE &&
         window->drag != DRAG_CANVAS)) { // Another control has the mouse until it is let go
        return false;
    }
    if (!is_down) {
        canvas_button(control, button, false, x, y);
        if (!canvas_has_button_down(control) && window->drag == DRAG_CANVAS) {
            window->drag    = DRAG_NONE;
            window->dragged = nullptr;
        }
        return true;
    }
    if (window->drag == DRAG_NONE && scroller_at(window, x, y, &view, &thumb, &content) != nullptr) {
        return false;
    }
    if (control_is_enabled(control)) {
        window->drag    = DRAG_CANVAS;
        window->dragged = control;
        window_set_focus(window, control, false);
        canvas_button(control, button, true, x, y);
    }
    return true;
}

void window_mouse_wheel(Window *window, float x, float y, float right, float down) {
    UINT     lines = 3;
    Box      view;
    float    content;
    Control *canvas = window_captured_canvas(window) != nullptr ? window->focus : window_at(window, x, y);
    if ((canvas != nullptr && canvas->canvas != nullptr && control_is_enabled(canvas) &&
         canvas_wheel(canvas, (double)right, (double)down)) ||
        down == 0) {
        return;
    }
    SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
    float by = down * (float)(lines == WHEEL_PAGESCROLL ? 10 : lines);
    for (Control *control = window_at(window, x, y); control != nullptr; control = control->parent) {
        if (control_scroller(control, &view, &content) && content > view.height) {
            float before = control->offset;
            control_scroll_to(control, before + by * list_row_height(control->ui));
            if (control->offset != before) { // Otherwise it is at its end, and the one around it goes on
                return;
            }
        }
    }
}

// ---- Clipboard

static void copy(Window *window, const Control *control) {
    size_t from, to;
    edit_selection(&control->edit, &from, &to);
    HGLOBAL  memory = from < to && !control->is_password
                          ? GlobalAlloc(GMEM_MOVEABLE, (2 * (to - from) + 1) * sizeof(wchar_t))
                          : nullptr;
    wchar_t *text   = memory != nullptr ? GlobalLock(memory) : nullptr;
    if (text == nullptr) {
        return;
    }
    for (size_t i = from; i < to; i++) { // Other programs expect both characters
        if (control->edit.text[i] == L'\n') {
            *text++ = L'\r';
        }
        *text++ = control->edit.text[i];
    }
    *text = 0;
    GlobalUnlock(memory);
    bool is_open = OpenClipboard(window->handle);
    bool ok      = is_open && EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory) != nullptr;
    if (is_open) {
        CloseClipboard();
    }
    if (!ok) {
        GlobalFree(memory); // Otherwise it belongs to Windows now
    }
}

static bool paste(Window *window, Control *control) {
    bool ok = false;
    if (OpenClipboard(window->handle)) {
        HANDLE         memory = GetClipboardData(CF_UNICODETEXT);
        const wchar_t *text   = memory != nullptr ? GlobalLock(memory) : nullptr;
        if (text != nullptr) {
            ok = edit_insert(&control->edit, text, wcsnlen(text, GlobalSize(memory) / sizeof(wchar_t)));
            GlobalUnlock(memory);
        }
        CloseClipboard();
    }
    return ok;
}

// ---- Keyboard

// To the line above or below, or a page further
static void move_lines(Control *control, float by, bool select) {
    Layout *text  = control_content(control);
    Box     caret = layout_caret(text, control->edit.caret);
    float   x = control->wanted >= 0 ? control->wanted : caret.x, y = caret.y + caret.height / 2 + by;
    if (y < 0) {
        edit_move(&control->edit, EDIT_ALL, false, select);
    } else if (y > layout_height(text)) {
        edit_move(&control->edit, EDIT_ALL, true, select);
    } else {
        edit_point(&control->edit, layout_nearest(text, x, y), select);
    }
    edited(control, false);
    control->wanted = x;
}

static void move_to_end(Control *control, bool forward, bool is_all, bool select) {
    if (is_all || control->kind == CONTROL_INPUT) {
        edit_move(&control->edit, EDIT_ALL, forward, select);
    } else {
        Layout *text  = control_content(control);
        Box     caret = layout_caret(text, control->edit.caret);
        edit_point(&control->edit, layout_nearest(text, forward ? 1e6f : -1, caret.y + caret.height / 2), select);
    }
    edited(control, false);
}

static bool edit_key(Window *window, Control *control, WPARAM key, bool ctrl, bool shift) {
    Edit    *edit = &control->edit;
    EditUnit unit = !ctrl ? EDIT_CHARACTER : control->is_password ? EDIT_ALL : EDIT_WORD; // Words would tell about it
    bool     is_down = control->kind == CONTROL_EDITOR, is_changed = false;
    switch (key) {
        case VK_LEFT:
        case VK_RIGHT:
            edit_move(edit, unit, key == VK_RIGHT, shift);
            edited(control, false);
            return true;
        case VK_HOME:
        case VK_END:
            move_to_end(control, key == VK_END, ctrl, shift);
            return true;
        case VK_UP:
        case VK_DOWN:
        case VK_PRIOR:
        case VK_NEXT: {
            float by = key == VK_UP || key == VK_DOWN ? control->ui->line : edit_box(control).height;
            if (is_down) {
                move_lines(control, key == VK_UP || key == VK_PRIOR ? -by : by, shift);
            }
            return is_down;
        }
        case VK_BACK:
            is_changed = edit_delete(edit, unit, false);
            break;
        case VK_DELETE:
            if (shift) {
                copy(window, control);
            }
            is_changed = (!shift || !control->is_password) && edit_delete(edit, unit, true);
            break;
        case VK_INSERT:
            if (ctrl) {
                copy(window, control);
            }
            is_changed = shift && !ctrl && paste(window, control);
            break;
        case VK_RETURN:
            if (!is_down || ctrl) {
                return false;
            }
            is_changed = edit_insert(edit, L"\n", 1);
            break;
        case VK_SPACE:
            return !ctrl; // Comes as a character
        case 'A':
            if (!ctrl) {
                return false;
            }
            edit_select_all(edit);
            break;
        case 'C':
        case 'X': {
            size_t from, to;
            edit_selection(edit, &from, &to);
            if (!ctrl) {
                return false;
            }
            copy(window, control);
            is_changed = key == 'X' && from < to && !control->is_password && edit_delete(edit, EDIT_CHARACTER, true);
            break;
        }
        case 'V':
            if (!ctrl) {
                return false;
            }
            is_changed = paste(window, control);
            break;
        case 'Z':
        case 'Y':
            if (!ctrl) {
                return false;
            }
            is_changed = key == 'Y' || shift ? edit_redo(edit) : edit_undo(edit);
            break;
        default:
            return false;
    }
    edited(control, is_changed);
    return true;
}

static bool slider_key(Control *control, WPARAM key) {
    double large = (control->most - control->least) / 10;
    double small = control->step > 0 ? control->step : large / 10;
    large        = large > small ? large : small;
    switch (key) {
        case VK_LEFT:
        case VK_DOWN:
            control_set_value(control, control->value - small);
            return true;
        case VK_RIGHT:
        case VK_UP:
            control_set_value(control, control->value + small);
            return true;
        case VK_PRIOR:
            control_set_value(control, control->value + large);
            return true;
        case VK_NEXT:
            control_set_value(control, control->value - large);
            return true;
        case VK_HOME:
            control_set_value(control, control->least);
            return true;
        case VK_END:
            control_set_value(control, control->most);
            return true;
        default:
            return false;
    }
}

// In a list, a table, a choice or tabs
static bool selection_key(Control *control, WPARAM key) {
    size_t count = is_list(control) ? control_rows(control) : control->items.count, now = control->selected;
    bool   is_tabs = control->kind == CONTROL_TABS;
    Box    view;
    float  content;
    size_t page = is_list(control) && control_scroller(control, &view, &content)
                      ? (size_t)(view.height / list_row_height(control->ui))
                      : count;
    page        = page > 0 ? page : 1;
    if (count == 0) {
        return false;
    }
    if (key == (is_tabs ? VK_LEFT : VK_UP)) {
        control_select(control, now > 1 ? now - 1 : 1);
    } else if (key == (is_tabs ? VK_RIGHT : VK_DOWN)) {
        control_select(control, now < count ? now + 1 : count);
    } else if (key == VK_HOME || key == VK_END) {
        control_select(control, key == VK_HOME ? 1 : count);
    } else if (key == VK_PRIOR && !is_tabs) {
        control_select(control, now > page ? now - page : 1);
    } else if (key == VK_NEXT && !is_tabs) {
        control_select(control, now + page < count ? now + page : count);
    } else {
        return false;
    }
    return true;
}

static bool focus_key(Window *window, Control *control, WPARAM key, bool ctrl, bool shift, bool alt) {
    bool is_open = key == VK_F4 || (alt && (key == VK_DOWN || key == VK_UP));
    if (control->kind == CONTROL_CHOICE && is_open) {
        control_use(control);
        return true;
    }
    if (alt) {
        return false;
    }
    if (is_edit(control)) {
        return edit_key(window, control, key, ctrl, shift);
    }
    if (ctrl) {
        return false;
    }
    switch (control->kind) {
        case CONTROL_BUTTON:
        case CONTROL_SWITCH:
        case CONTROL_CHECK:
            if (key == VK_SPACE || (key == VK_RETURN && control->kind == CONTROL_BUTTON)) {
                control_use(control);
                return true;
            }
            return false;
        case CONTROL_MENU:
        case CONTROL_CHOICE:
            if (key == VK_SPACE || key == VK_RETURN || (key == VK_DOWN && control->kind == CONTROL_MENU)) {
                MSG ignored; // The same key as a character, which the menu would take for a choice
                PeekMessageW(&ignored, window->handle, WM_CHAR, WM_CHAR, PM_REMOVE);
                control_use(control);
                return true;
            }
            if (control->kind == CONTROL_MENU && (key == VK_LEFT || key == VK_RIGHT)) {
                Control *next = key == VK_LEFT ? control->previous : control->next;
                window_set_focus(window,
                                 next != nullptr  ? next
                                 : key == VK_LEFT ? control->parent->last
                                                  : control->parent->first,
                                 true);
                return true;
            }
            return control->kind == CONTROL_CHOICE && selection_key(control, key);
        case CONTROL_SLIDER:
            return slider_key(control, key);
        case CONTROL_LIST:
        case CONTROL_TABLE:
            if (key == VK_RETURN && control->on_use != 0) {
                control_use(control);
                return true;
            }
            return selection_key(control, key);
        case CONTROL_TABS:
            return selection_key(control, key);
        default:
            return false;
    }
}

static bool scroll_key(Window *window, WPARAM key) {
    Box      view;
    float    content;
    Control *control = window->focus != nullptr ? window->focus : window->content;
    while (control != nullptr && !control->scrolls) {
        control = control->parent;
    }
    if ((key != VK_PRIOR && key != VK_NEXT) || control == nullptr || !control_scroller(control, &view, &content)) {
        return false;
    }
    control_scroll_to(control, control->offset + (key == VK_PRIOR ? -view.height : view.height));
    return true;
}

static bool button_key(Window *window, WPARAM key) {
    for (Control *control = window->root; control != nullptr; control = control_after(window->root, control)) {
        if (control->kind == CONTROL_BUTTON && control_is_enabled(control) &&
            (key == VK_RETURN ? control->is_default : control->is_cancel)) {
            control_use(control);
            return true;
        }
    }
    return false;
}

static bool menus_key(Window *window, WPARAM key, bool ctrl, bool shift, bool alt) {
    for (Control *control = window->root; control != nullptr; control = control_after(window->root, control)) {
        if (control->menu != nullptr && control_is_enabled(control) &&
            menu_key(window->ui->app, control->menu, key, ctrl, shift, alt)) {
            return true;
        }
    }
    return false;
}

bool window_key(Window *window, WPARAM key, bool ctrl, bool shift, bool alt) {
    Control *focus       = window->focus;
    bool     is_captured = window_captured_canvas(window) != nullptr;
    if (menus_key(window, key, ctrl, shift, alt)) {
        return true;
    }
    if (is_captured && key == VK_ESCAPE) {
        canvas_capture(focus, false);
        return true;
    }
    if (key == VK_TAB && !alt && !is_captured) {
        Control *tabs = focus;
        while (ctrl && tabs != nullptr && tabs->kind != CONTROL_TABS) {
            tabs = tabs->parent;
        }
        if (ctrl && tabs != nullptr) {
            size_t count = tabs->items.count, now = tabs->selected - 1;
            control_select(tabs, (now + (shift ? count - 1 : 1)) % count + 1);
            window_set_focus(window, tabs, true);
        } else if (!ctrl) {
            window_set_focus(window, find_focus(window, focus, !shift), true);
        }
        return true;
    }
    if (key == VK_F10 && !shift && window->bar != nullptr) {
        window_set_focus(window, window->bar->first, true);
        return true;
    }
    if (key == VK_APPS || (key == VK_F10 && shift)) {
        Box box = focus != nullptr ? control_body(focus) : window->content->box;
        window_open_menu(window, box.x + 8, box.y + 8, false);
        return true;
    }
    if (window_canvas(window) != nullptr) {
        canvas_key(focus, key, window->key_data, true);
        return !alt; // Alt+F4 and the like are for Windows as well
    }
    if (focus != nullptr && focus_key(window, focus, key, ctrl, shift, alt)) {
        return true;
    }
    if (ctrl || alt) {
        return false;
    }
    if (focus != nullptr && focus->kind == CONTROL_MENU && key == VK_ESCAPE) {
        window_set_focus(window, find_focus(window, nullptr, true), true);
        return true;
    }
    if (focus != nullptr && focus->kind == CONTROL_INPUT && focus->on_use != 0 && key == VK_RETURN) {
        control_use(focus);
        return true;
    }
    return ((key == VK_RETURN || key == VK_ESCAPE) && button_key(window, key)) || scroll_key(window, key);
}

static bool starts_with(WideText text, wchar_t c) {
    return text.length > 0 && CharLowerW((LPWSTR)(uintptr_t)text.data[0]) == CharLowerW((LPWSTR)(uintptr_t)c);
}

void window_character(Window *window, wchar_t c) {
    Control *control = window->focus;
    wchar_t  pair[2] = { window->half, c };
    window->half     = 0;
    if (control == nullptr || c < L' ' || c == 0x7F) { // Of the keys above
        return;
    }
    if (is_edit(control) || control->canvas != nullptr) {
        const wchar_t *text   = IS_LOW_SURROGATE(c) ? pair : &c;
        int            length = IS_LOW_SURROGATE(c) ? 2 : 1;
        if (IS_HIGH_SURROGATE(c)) {
            window->half = c; // The other one comes with the next message
        } else if (text[0] != 0 && control->canvas != nullptr) {
            canvas_character(control, text, length);
        } else if (text[0] != 0) {
            edited(control, edit_insert(&control->edit, text, (size_t)length));
        }
    } else if (is_list(control) || control->kind == CONTROL_CHOICE) { // The next one that starts with it
        size_t width = control->kind == CONTROL_TABLE ? control->titles.count : 1;
        size_t count = width > 0 ? control->items.count / width : 0;
        for (size_t i = 0; i < count; i++) {
            size_t row = (control->selected + i) % count;
            if (starts_with(strings_at(&control->items, row * width), c)) {
                control_select(control, row + 1);
                break;
            }
        }
    }
}

void window_open_menu(Window *window, float x, float y, bool by_mouse) {
    Control *control = by_mouse ? window_at(window, x, y) : window->focus != nullptr ? window->focus : window->content;
    if (by_mouse && control != nullptr && control_takes_focus(control) && control->kind != CONTROL_MENU) {
        window_set_focus(window, control, false);
        if (is_list(control)) {
            control_select(control, row_at(control, y)); // So that the menu is about this one
        }
    }
    while (control != nullptr && (control->menu == nullptr || control->kind == CONTROL_MENU)) {
        control = control->parent;
    }
    if (control != nullptr && control_is_enabled(control)) {
        control_hold(control);
        menu_show(window, control->menu, window_to_screen(window, x, y));
        control_release(control);
    }
}
