#include "ui/canvas.h"

#include <float.h>
#include <objbase.h>
#include <stdlib.h>

// ---- Text

static size_t wide_length(Text text) {
    return text.length > 0 ? (size_t)MultiByteToWideChar(CP_UTF8, 0, text.data, (int)text.length, nullptr, 0) : 0;
}

static size_t to_wide(Text text, wchar_t *out, size_t room) {
    return text.length > 0 && room > 0
               ? (size_t)MultiByteToWideChar(CP_UTF8, 0, text.data, (int)text.length, out, (int)room)
               : 0;
}

void wide_text_free(App *app, WideText *text) {
    app_free(app, (wchar_t *)text->data, text->length * sizeof(wchar_t));
    *text = (WideText){};
}

bool wide_text_set(App *app, WideText *text, Text value) {
    size_t   length = value.length <= INT_MAX ? wide_length(value) : 0;
    wchar_t *data   = length > 0 ? app_allocate(app, length * sizeof(wchar_t)) : nullptr;
    if (data == nullptr && length > 0) {
        return false;
    }
    to_wide(value, data, length);
    wide_text_free(app, text);
    *text = (WideText){ data, length };
    return true;
}

void strings_free(App *app, Strings *strings) {
    app_free(app, strings->text, strings->size * sizeof(wchar_t));
    app_free(app, strings->ends, strings->count * sizeof(size_t));
    *strings = (Strings){};
}

typedef struct {
    const Value *values;
    size_t       width; // 0: the values are texts. Otherwise lists of texts
} Texts;

static Text text_at(const Texts *texts, size_t index) {
    if (texts->width == 0) {
        return texts->values[index].text;
    }
    const Value *row  = &texts->values[index / texts->width];
    size_t       cell = index % texts->width;
    return cell < row->list.count ? row->list.items[cell].text : (Text){};
}

static bool set(App *app, Strings *strings, Texts texts, size_t count) {
    Strings new = { .count = count };
    for (size_t i = 0; i < count; i++) {
        new.size += wide_length(text_at(&texts, i));
    }
    new.text = app_allocate(app, new.size * sizeof(wchar_t));
    new.ends = app_allocate(app, count * sizeof(size_t));
    if (new.text == nullptr || new.ends == nullptr) {
        strings_free(app, &new);
        return false;
    }
    for (size_t i = 0, end = 0; i < count; i++) {
        end += to_wide(text_at(&texts, i), new.text + end, new.size - end);
        new.ends[i] = end;
    }
    strings_free(app, strings);
    *strings = new;
    return true;
}

bool strings_set(App *app, Strings *strings, const Value *texts, size_t count) {
    return set(app, strings, (Texts){ texts, 0 }, count);
}

bool strings_set_rows(App *app, Strings *strings, const Value *rows, size_t count, size_t width) {
    return set(app, strings, (Texts){ rows, width }, count * width);
}

WideText strings_at(const Strings *strings, size_t index) {
    if (index >= strings->count) {
        return (WideText){};
    }
    size_t start = index > 0 ? strings->ends[index - 1] : 0;
    return (WideText){ strings->text + start, strings->ends[index] - start };
}

// ---- What an app has

static void destroy_ui(void *state) {
    Ui *ui = state;
    while (ui->first != nullptr) {
        window_close(ui->first);
    }
    canvas_stop_all(ui);
    if (ui->renderer != nullptr) {
        renderer_destroy(ui->renderer);
    }
    if (ui->has_com) {
        CoUninitialize();
    }
}

Ui *ui_of(App *app) {
    static const StateType UI = { sizeof(Ui), destroy_ui };
    Ui                    *ui = app_state(app, &UI);
    if (ui != nullptr) {
        ui->app = app;
    }
    return ui;
}

// ---- Life

Control *control_create(Ui *ui, ControlKind kind) {
    Control *control = app_allocate(ui->app, sizeof(*control));
    if (control != nullptr) {
        control->ui             = ui;
        control->kind           = kind;
        control->users          = 1;
        control->id             = ++ui->last_id;
        control->natural        = -1;
        control->wanted         = -1;
        control->edit.has_lines = kind == CONTROL_EDITOR;
        control->most           = 1;
        control->icon_size      = ICON_SIZE;
    }
    return control;
}

void control_hold(Control *control) {
    control->users++;
}

void control_forget_callbacks(Control *control) {
    App *app = control->ui->app;
    callback_release(app, control->on_change);
    callback_release(app, control->on_use);
    menu_free(app, control->menu);
    if (control->canvas != nullptr) {
        canvas_forget_callbacks(control);
    }
    control->on_change = control->on_use = 0;
    control->menu                        = nullptr;
}

void control_release(Control *control) {
    if (control == nullptr || --control->users > 0) {
        return;
    }
    App *app = control->ui->app;
    while (control->first != nullptr) {
        control_remove(control->first);
    }
    canvas_destroy(control);
    control_forget_callbacks(control);
    wide_text_free(app, &control->text);
    wide_text_free(app, &control->hint);
    strings_free(app, &control->items);
    app_free(app, control->columns, control->titles.count * sizeof(Column));
    strings_free(app, &control->titles);
    edit_free(&control->edit);
    layout_destroy(control->label);
    layout_destroy(control->content);
    image_destroy(control->drawing);
    icon_release(control->icon);
    app_free(app, control->values, control->value_max * sizeof(float));
    app_free(app, control, sizeof(*control));
}

// ---- The tree

bool control_can_add(const Control *group, const Control *control) {
    bool ok = control->parent == nullptr && control->window == nullptr;
    for (; group != nullptr && ok; group = group->parent) {
        ok = group != control;
    }
    return ok;
}

void control_add(Control *group, Control *control) {
    control_hold(control);
    control->parent                                                = group;
    control->previous                                              = group->last;
    *(group->last != nullptr ? &group->last->next : &group->first) = control;
    group->last                                                    = control;
    control_changed(group, true);
}

void control_remove(Control *control) {
    Control *group = control->parent;
    if (group == nullptr) {
        return;
    }
    Window *window = control_window(control);
    if (window != nullptr) {
        window_forget(window, control);
    }
    *(control->previous != nullptr ? &control->previous->next : &group->first) = control->next;
    *(control->next != nullptr ? &control->next->previous : &group->last)      = control->previous;
    control->parent = control->next = control->previous = nullptr;
    control_changed(group, true);
    control_release(control);
}

Window *control_window(const Control *control) {
    while (control->parent != nullptr) {
        control = control->parent;
    }
    return control->window;
}

Control *control_page(const Control *tabs) {
    Control *page = tabs->first;
    for (size_t i = 1; i < tabs->selected && page != nullptr; i++) {
        page = page->next;
    }
    return page;
}

bool control_is_shown(const Control *control) {
    return !control->is_hidden && (control->parent == nullptr || control->parent->kind != CONTROL_TABS ||
                                   control_page(control->parent) == control);
}

bool control_is_enabled(const Control *control) {
    bool ok = true;
    for (; control != nullptr && ok; control = control->parent) {
        ok = !control->is_disabled && control_is_shown(control);
    }
    return ok;
}

Control *control_after(const Control *root, const Control *control) {
    Control *next = control->first;
    for (;;) {
        while (next != nullptr && !control_is_shown(next)) {
            next = next->next;
        }
        if (next != nullptr || control == root) {
            return next;
        }
        next    = control->next;
        control = control->parent;
    }
}

Control *control_next(const Control *root, const Control *control) {
    Control *next = control->first;
    while (next == nullptr && control != root) {
        next    = control->next;
        control = control->parent;
    }
    return next;
}

size_t control_rows(const Control *control) {
    size_t width = control->kind == CONTROL_TABLE ? control->titles.count : 1;
    return width > 0 ? control->items.count / width : 0;
}

bool control_create_values(Control *graph, size_t max) {
    graph->values    = app_allocate(graph->ui->app, max * sizeof(float));
    graph->value_max = graph->values != nullptr ? max : 0;
    return graph->values != nullptr;
}

void control_push(Control *graph, double value) {
    if (graph->value_count == graph->value_max) {
        graph->value_count--;
        memmove(graph->values, graph->values + 1, graph->value_count * sizeof(float));
    }
    graph->values[graph->value_count++] = value < 0 ? 0 : value > FLT_MAX ? FLT_MAX : (float)value;
    graph->value                        = value;
}

void control_changed(Control *control, bool needs_layout) {
    if (needs_layout) {
        layout_destroy(control->label);
        control->label = nullptr;
        for (Control *group = control; group != nullptr; group = group->parent) {
            group->natural = -1;
        }
    }
    Window *window = control_window(control);
    if (window != nullptr) {
        window_redraw(window, needs_layout);
    }
}
