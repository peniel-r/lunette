// What screen readers get to know about a window
#include "ui/ui.h"

#include <math.h>

constexpr size_t ROW_LENGTH = 1'000; // Of all cells together

static RECT to_pixels(const Window *window, Box box) {
    float scale = window->dpi / 96;
    if (box.width <= 0 || box.height <= 0) {
        return (RECT){};
    }
    return (RECT){ (LONG)floorf(box.x * scale), (LONG)floorf(box.y * scale), (LONG)ceilf((box.x + box.width) * scale),
                   (LONG)ceilf((box.y + box.height) * scale) };
}

static Box overlap(Box a, Box b) {
    float x = fmaxf(a.x, b.x), y = fmaxf(a.y, b.y);
    return (Box){ x, y, fminf(a.x + a.width, b.x + b.width) - x, fminf(a.y + a.height, b.y + b.height) - y };
}

// "Name: Ada, Age: 36"
static WideText row_text(const Control *control, size_t row, wchar_t buffer[static ROW_LENGTH]) {
    size_t width = control->titles.count, length = 0;
    if (control->kind == CONTROL_LIST) {
        return strings_at(&control->items, row);
    }
    for (size_t i = 0; i < width; i++) {
        WideText pieces[] = { i > 0 ? (WideText){ L", ", 2 } : (WideText){},
                              strings_at(&control->titles, i),
                              { L": ", 2 },
                              strings_at(&control->items, row * width + i) };
        for (int piece = 0; piece < 4; piece++) {
            for (size_t c = 0; c < pieces[piece].length && length < ROW_LENGTH; c++) {
                buffer[length++] = pieces[piece].data[c];
            }
        }
    }
    return (WideText){ buffer, length };
}

// The rows that can be seen, the ones next to them, and the selected one
static void list_rows(const Window *window, Control *control, AccessibleParts *parts, AccessiblePart part) {
    wchar_t buffer[ROW_LENGTH];
    Box     view;
    float   content, height = list_row_height(control->ui);
    size_t  count = control_rows(control), selected = control->selected;
    control_scroller(control, &view, &content);
    size_t first = (size_t)(control->offset / height), last = first + (size_t)(view.height / height) + 2;
    Box    seen    = overlap(view, control_view(control));
    first          = first > 0 ? first - 1 : 0;
    last           = last < count ? last : count;
    part.kind      = PART_ITEM;
    part.count     = (int)count;
    bool has_focus = part.is_focused;
    for (size_t step = 0; step < last - first + 2; step++) {
        size_t row = first + step - 1; // In between a selected one before or after them
        if (step == 0 || step == last - first + 1) {
            row = selected - 1;
            if (selected == 0 || (step == 0 ? row >= first : row < last)) {
                continue;
            }
        }
        part.item       = (int)row + 1;
        part.is_on      = selected == row + 1;
        part.is_focused = has_focus && part.is_on;
        part.name       = row_text(control, row, buffer);
        part.rect       = to_pixels(
            window, overlap(seen, (Box){ view.x, view.y + height * (float)row - control->offset, view.width, height }));
        accessible_add(parts, part);
    }
}

static void list_tabs(const Window *window, Control *control, AccessibleParts *parts, AccessiblePart part) {
    bool has_focus = part.is_focused;
    part.kind      = PART_TAB;
    part.count     = (int)control->items.count;
    for (size_t i = 0; i < control->items.count; i++) {
        part.item       = (int)i + 1;
        part.is_on      = control->selected == i + 1;
        part.is_focused = has_focus && part.is_on;
        part.name       = strings_at(&control->items, i);
        part.rect       = to_pixels(window, overlap(tab_box(control, i), control_view(control)));
        accessible_add(parts, part);
    }
}

static void list_control(const Window *window, Control *control, AccessibleParts *parts) {
    static const PartKind KINDS[] = {
        [CONTROL_LABEL] = PART_TEXT,        [CONTROL_BUTTON] = PART_BUTTON, [CONTROL_SWITCH] = PART_SWITCH,
        [CONTROL_CHECK] = PART_CHECK,       [CONTROL_CHOICE] = PART_CHOICE, [CONTROL_SLIDER] = PART_SLIDER,
        [CONTROL_PROGRESS] = PART_PROGRESS, [CONTROL_INPUT] = PART_EDIT,    [CONTROL_EDITOR] = PART_EDIT,
        [CONTROL_LIST] = PART_LIST,         [CONTROL_TABLE] = PART_LIST,    [CONTROL_TABS] = PART_TABS,
        [CONTROL_MENU] = PART_MENU,         [CONTROL_CANVAS] = PART_IMAGE,  [CONTROL_GRAPH] = PART_IMAGE,
        [CONTROL_RING] = PART_PROGRESS,     [CONTROL_ICON] = PART_IMAGE,
    };
    bool needs_name    = control->kind == CONTROL_LABEL || control->kind == CONTROL_CANVAS ||
                         control->kind == CONTROL_GRAPH || control->kind == CONTROL_ICON;
    bool is_hint_first = control->kind == CONTROL_RING && control->hint.length > 0;
    if (control->kind < CONTROL_LABEL || (needs_name && control->text.length == 0)) {
        return;
    }
    bool           is_focused = window->focus == control;
    AccessiblePart part       = { .id          = control->id,
                                  .kind        = control->has_state ? PART_SWITCH : KINDS[control->kind],
                                  .is_focused  = is_focused,
                                  .is_on       = control->is_on,
                                  .is_disabled = !control_is_enabled(control),
                                  .is_password = control->is_password,
                                  .value       = control->value,
                                  .least       = control->least,
                                  .most        = control->most,
                                  .step        = control->step,
                                  .rect        = to_pixels(window, control_view(control)),
                                  .name        = control->text.length > 0 && !is_hint_first ? control->text : control->hint };
    if (control->kind == CONTROL_CHOICE && control->selected > 0) {
        part.text = strings_at(&control->items, control->selected - 1);
    } else if (part.kind == PART_EDIT && !control->is_password) {
        part.text = (WideText){ control->edit.text, control->edit.length };
    }
    bool           has_items = (part.kind == PART_LIST || part.kind == PART_TABS) && control->selected > 0;
    AccessiblePart outer     = part;
    outer.is_focused         = is_focused && !has_items; // Otherwise the selected one has it
    accessible_add(parts, outer);
    if (part.kind == PART_LIST) {
        list_rows(window, control, parts, part);
    } else if (part.kind == PART_TABS) {
        list_tabs(window, control, parts, part);
    }
}

void window_list_parts(HWND handle, AccessibleParts *parts) {
    Window *window = (Window *)GetWindowLongPtrW(handle, GWLP_USERDATA);
    if (window == nullptr) {
        return;
    }
    for (Control *control = window->root; control != nullptr; control = control_after(window->root, control)) {
        list_control(window, control, parts);
    }
}

static Control *find_control(Window *window, int id) {
    Control *control = window->root;
    while (control != nullptr && control->id != id) {
        control = control_after(window->root, control);
    }
    return control;
}

void window_use_part(Window *window, WPARAM part, LPARAM what) {
    Control *control = find_control(window, accessible_id(part));
    size_t   item    = (size_t)accessible_item(part);
    if (control == nullptr || !control_is_enabled(control)) { // It is gone since the screen reader has seen it
        return;
    }
    switch ((AccessibleAction)what) {
        case ACCESSIBLE_FOCUS:
            window_set_focus(window, control, true);
            if (item > 0) {
                control_select(control, item);
            }
            break;
        case ACCESSIBLE_SELECT:
            control_select(control, item);
            break;
        case ACCESSIBLE_USE:
            if (item > 0) {
                control_select(control, item);
            }
            control_use(control);
            break;
        case ACCESSIBLE_SET:
            if (control->kind == CONTROL_SLIDER) {
                control_set_value(control, accessible_number(window->accessible));
            }
            break;
        case ACCESSIBLE_WRITE:
            if (control->kind == CONTROL_INPUT || control->kind == CONTROL_EDITOR) {
                WideText text = accessible_written(window->accessible);
                edit_select_all(&control->edit);
                control_replace_text(control, text);
            }
            break;
    }
}
