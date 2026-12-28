#include "base/color.h"
#include "base/wide.h"
#include "modules/dialog.h"
#include "modules/fs.h"
#include "modules/modules.h"
#include "ui/canvas.h"

#include <math.h>

constexpr double SIZE_MOST = 100'000;

// What any control can have, after its own fields
#define COMMON                                                                                                         \
    "width?: number, height?: number, grow?: boolean, disabled?: boolean, hidden?: boolean, menu?: MenuItem[]"
enum { WIDTH, HEIGHT, GROW, DISABLED, HIDDEN, MENU };

// ---- Objects. A script that loses one does not close it: the window stays open, and the control in its window

static void close_window(void *object) {
    window_close(object);
    window_release(object);
}

static void drop_window(void *object) {
    window_release(object);
}

static void close_control(void *object) {
    control_remove(object);
    control_release(object);
}

static void drop_control(void *object) {
    control_release(object);
}

static void drop_icon(void *object) {
    icon_release(object); // A control that shows it has it still
}

static const ObjectType        WINDOW  = { .name = "Window", .destroy = close_window, .drop = drop_window };
static const ObjectType        CONTROL = { .name = "Control", .destroy = close_control, .drop = drop_control };
static const ObjectType        ICON    = { .name = "Icon", .destroy = drop_icon };
static const ObjectType *const TYPES[] = { &CONTROL, &ICON, &WINDOW, nullptr };

// ---- Reading records

static bool is_true(const Value *value) {
    return value->kind == VALUE_BOOLEAN && value->boolean;
}

static Callback callback_of(const Value *value) {
    return value->kind == VALUE_FUNCTION ? value->callback : 0;
}

static bool set_text(Control *control, WideText *text, const Value *value) {
    return value->kind != VALUE_TEXT || wide_text_set(control->ui->app, text, value->text);
}

static bool read_size(Call *call, const Value *value, const char *name, float *out) {
    if (value->kind != VALUE_NUMBER) {
        return true;
    }
    if (!(value->number >= 0 && value->number <= SIZE_MOST)) {
        call_misuse(call, "%s must be from 0 to %.0f", name, SIZE_MOST);
        return false;
    }
    *out = (float)value->number;
    return true;
}

// Begins a control. nullptr: `status` of finish() is right already
static Control *begin(Call *call, ControlKind kind, const Value *common) {
    Ui      *ui      = ui_of(call->app);
    Control *control = ui != nullptr ? control_create(ui, kind) : nullptr;
    if (control == nullptr) {
        call_misuse(call, "no memory for a control");
        return nullptr;
    }
    bool ok = common == nullptr || (read_size(call, &common[WIDTH], "width", &control->width) &&
                                    read_size(call, &common[HEIGHT], "height", &control->height));
    if (ok && common != nullptr) {
        control->grows       = is_true(&common[GROW]);
        control->is_disabled = is_true(&common[DISABLED]);
        control->is_hidden   = is_true(&common[HIDDEN]);
        if (common[MENU].kind == VALUE_LIST) {
            Error error   = {};
            control->menu = menu_create(call->app, &common[MENU], &error);
            ok            = control->menu != nullptr;
            if (!ok) {
                call_misuse(call, "%s", error.message);
            }
        }
    }
    if (!ok) {
        control_release(control);
        return nullptr;
    }
    return control;
}

// Gives it to the script. With `ok` false there was no memory for what is in it
static CallStatus finish(Call *call, Control *control, bool ok) {
    if (!ok) {
        control_release(control);
        return call_misuse(call, "no memory for a control");
    }
    return call_return_object(call, &CONTROL, control);
}

// A mistake that was found after begin()
static CallStatus refuse(Control *control, CallStatus status) {
    control_release(control);
    return status;
}

static bool read_color(Call *call, Control *control, const Value *value) {
    control->has_color = value->kind == VALUE_TEXT;
    if (control->has_color && !color_read(value->text, &control->color)) {
        call_misuse(call, "%s", COLOR_REASON);
        return false;
    }
    return true;
}

static bool read_align(Call *call, Control *control, const Value *value) {
    static const char *const ALIGNS[] = { [ALIGN_LEFT] = "left", [ALIGN_CENTER] = "center", [ALIGN_RIGHT] = "right" };
    for (int i = 0; i <= ALIGN_RIGHT && value->kind == VALUE_TEXT; i++) {
        if (text_equals(value->text, ALIGNS[i])) {
            control->align = (TextAlign)i;
            return true;
        }
    }
    if (value->kind == VALUE_TEXT) {
        call_misuse(call, "align must be 'left', 'center' or 'right'");
    }
    return value->kind != VALUE_TEXT;
}

static bool read_text_size(Call *call, Control *control, const Value *value) {
    constexpr double MOST = 500;
    if (value->kind == VALUE_NUMBER && !(value->number >= 1 && value->number <= MOST)) {
        call_misuse(call, "size must be from 1 to %.0f", MOST);
        return false;
    }
    control->text_size = value->kind == VALUE_NUMBER ? (float)value->number : 0;
    return true;
}

static void set_icon(Control *control, const Value *value) {
    icon_release(control->icon);
    control->icon = value->kind == VALUE_OBJECT ? value->object : nullptr;
    if (control->icon != nullptr) {
        icon_hold(control->icon);
    }
}

// ---- Icons

static void icon_work(Job *base) {
    constexpr size_t FILE_MOST = 1 << 20;
    fs_job_read((FsJob *)base, FILE_MOST);
}

// Draws it once, so that a script hears of a damaged file here and not from the user
static CallStatus finish_icon(Job *base, Call *call) {
    const FsJob *job = (const FsJob *)base;
    Ui          *ui  = ui_of(call->app);
    if (ui == nullptr || !ui_prepare(ui, &call->error)) {
        return ui == nullptr ? call_fail(call, "no_memory", "draw", "no memory for an icon") : CALL_FAILED;
    }
    Icon *icon = icon_create(call->app, base->block, job->length);
    if (icon == nullptr) {
        return call_fail(call, "no_memory", "draw", "no memory for an icon");
    }
    Image *image = icon_draw(icon, ui->renderer, 0, (int)ICON_SIZE);
    if (image == nullptr) {
        icon_release(icon);
        return call_fail(call, "invalid", "draw", "%s is no SVG that can be drawn in a short time", job->path.data);
    }
    image_destroy(image);
    return call_return_object(call, &ICON, icon);
}

static CallStatus ui_load_icon(Call *call) {
    FsJob *job = fs_job_create(call, sizeof(*job), call->arguments[0].text, icon_work);
    if (job != nullptr) {
        job->job.finish = finish_icon;
    }
    return job_start(call, job != nullptr ? &job->job : nullptr);
}

static CallStatus ui_icon(Call *call) {
    enum { ICON_OF, LABEL, SIZE, COLOR, OWN };
    constexpr double MOST   = 256;
    const Value     *fields = call->arguments[0].list.items;
    Control         *icon   = begin(call, CONTROL_ICON, fields + OWN);
    if (icon == nullptr) {
        return CALL_MISUSE;
    }
    if (fields[SIZE].kind == VALUE_NUMBER) {
        if (!(fields[SIZE].number >= 1 && fields[SIZE].number <= MOST)) {
            return refuse(icon, call_misuse(call, "size must be from 1 to %.0f", MOST));
        }
        icon->icon_size = (float)fields[SIZE].number;
    }
    if (!read_color(call, icon, &fields[COLOR])) {
        return refuse(icon, CALL_MISUSE);
    }
    set_icon(icon, &fields[ICON_OF]);
    return finish(call, icon, set_text(icon, &icon->text, &fields[LABEL]));
}

// ---- Materials

// 1 for the second one, 0 for the first one or none, -1 after a mistake
static int read_material(Call *call, const Value *value, const char *first, const char *second) {
    if (value->kind != VALUE_TEXT || text_equals(value->text, first)) {
        return 0;
    }
    if (second != nullptr && text_equals(value->text, second)) {
        return 1;
    }
    call_misuse(call, second != nullptr ? "material must be '%s' or '%s'" : "material must be '%s'", first, second);
    return -1;
}

// ---- Groups

static bool add_all(Call *call, Control *group, const Value *children) {
    for (size_t i = 0; i < children->list.count; i++) {
        Control *child = children->list.items[i].object;
        if (!control_can_add(group, child)) {
            call_misuse(call, "control %zu is in a group or a window already", i + 1);
            return false;
        }
        control_add(group, child);
    }
    return true;
}

static CallStatus create_group(Call *call, ControlKind kind) {
    enum { GAP, PADDING, SCROLL, MATERIAL, OWN };
    static const Value NOTHING[OWN + MENU + 1] = {};
    const Value       *fields = call->arguments[1].kind == VALUE_RECORD ? call->arguments[1].list.items : NOTHING;
    Control           *group  = begin(call, kind, fields + OWN);
    if (group == nullptr) {
        return CALL_MISUSE;
    }
    if (read_material(call, &fields[MATERIAL], "pastel", nullptr) < 0) {
        return refuse(group, CALL_MISUSE);
    }
    group->is_pastel = fields[MATERIAL].kind == VALUE_TEXT;
    group->gap       = 12;
    group->scrolls   = kind == CONTROL_COLUMN && is_true(&fields[SCROLL]);
    if (kind == CONTROL_ROW && is_true(&fields[SCROLL])) {
        return refuse(group, call_misuse(call, "only a column can scroll"));
    }
    if (!read_size(call, &fields[GAP], "gap", &group->gap) ||
        !read_size(call, &fields[PADDING], "padding", &group->padding) || !add_all(call, group, &call->arguments[0])) {
        return refuse(group, CALL_MISUSE);
    }
    return finish(call, group, true);
}

static CallStatus ui_column(Call *call) {
    return create_group(call, CONTROL_COLUMN);
}

static CallStatus ui_row(Call *call) {
    return create_group(call, CONTROL_ROW);
}

static CallStatus ui_space(Call *call) {
    Control *space = begin(call, CONTROL_SPACE, nullptr);
    if (space == nullptr) {
        return CALL_MISUSE;
    }
    if (!read_size(call, &call->arguments[0], "size", &space->width)) {
        return refuse(space, CALL_MISUSE);
    }
    return finish(call, space, true);
}

static CallStatus ui_tabs(Call *call) {
    enum { PAGES, SELECTED, ON_CHANGE, OWN };
    const Value *fields = call->arguments[0].list.items, *pages = &fields[PAGES];
    Control     *tabs = begin(call, CONTROL_TABS, fields + OWN);
    if (tabs == nullptr) {
        return CALL_MISUSE;
    }
    size_t count  = pages->list.count;
    Value *titles = arena_push(&call->app->call, count * sizeof(Value) + 1, alignof(Value));
    bool   ok     = titles != nullptr;
    for (size_t i = 0; i < count && ok; i++) {
        const Value *page  = pages->list.items[i].list.items;
        Control     *group = control_create(tabs->ui, CONTROL_COLUMN);
        titles[i]          = page[0];
        ok                 = group != nullptr;
        if (ok) {
            group->gap = 12;
            control_add(tabs, group);
            control_release(group);
            if (!add_all(call, group, &page[1])) {
                return refuse(tabs, CALL_MISUSE);
            }
        }
    }
    ok              = ok && strings_set(call->app, &tabs->items, titles, count);
    tabs->on_change = callback_of(&fields[ON_CHANGE]);
    tabs->selected  = count > 0;
    if (fields[SELECTED].kind == VALUE_INTEGER) {
        if (fields[SELECTED].integer < 1 || (uint64_t)fields[SELECTED].integer > count) {
            return refuse(tabs, call_misuse(call, "there is no page %lld", (long long)fields[SELECTED].integer));
        }
        tabs->selected = (size_t)fields[SELECTED].integer;
    }
    return finish(call, tabs, ok);
}

// ---- Simple controls

static CallStatus ui_label(Call *call) {
    enum { TEXT, STYLE, SIZE, COLOR, ALIGN, OWN };
    static const char *const STYLES[] = {
        [LABEL_PLAIN] = "plain", [LABEL_DIM] = "dim", [LABEL_STRONG] = "strong", [LABEL_TITLE] = "title"
    };
    const Value *fields = call->arguments[0].list.items;
    Control     *label  = begin(call, CONTROL_LABEL, fields + OWN);
    if (label == nullptr) {
        return CALL_MISUSE;
    }
    if (fields[STYLE].kind == VALUE_TEXT) {
        int style = 0;
        while (style < 4 && !text_equals(fields[STYLE].text, STYLES[style])) {
            style++;
        }
        if (style == 4) {
            return refuse(label, call_misuse(call, "style must be 'plain', 'dim', 'strong' or 'title'"));
        }
        label->label_style = (LabelStyle)style;
    }
    if (!read_text_size(call, label, &fields[SIZE]) || !read_color(call, label, &fields[COLOR]) ||
        !read_align(call, label, &fields[ALIGN])) {
        return refuse(label, CALL_MISUSE);
    }
    return finish(call, label, set_text(label, &label->text, &fields[TEXT]));
}

// Nobody could tell what it does: there would be nothing to read and nothing to hear
static const char NAMELESS[] = "a button without a text needs a label";

static CallStatus ui_button(Call *call) {
    enum { TEXT, LABEL, ICON_OF, ON_CLICK, ON, DEFAULT, CANCEL, OWN };
    const Value *fields = call->arguments[0].list.items;
    Control     *button = begin(call, CONTROL_BUTTON, fields + OWN);
    if (button == nullptr) {
        return CALL_MISUSE;
    }
    if (fields[TEXT].kind != VALUE_TEXT && (fields[LABEL].kind != VALUE_TEXT || fields[LABEL].text.length == 0)) {
        return refuse(button, call_misuse(call, "%s", NAMELESS));
    }
    button->has_state  = fields[ON].kind == VALUE_BOOLEAN;
    button->is_on      = is_true(&fields[ON]);
    button->on_use     = callback_of(&fields[ON_CLICK]);
    button->is_default = is_true(&fields[DEFAULT]);
    button->is_cancel  = is_true(&fields[CANCEL]);
    set_icon(button, &fields[ICON_OF]);
    return finish(call, button,
                  set_text(button, &button->text, &fields[TEXT]) && set_text(button, &button->hint, &fields[LABEL]));
}

static CallStatus create_mark(Call *call, ControlKind kind) {
    enum { TEXT, ON, ON_CHANGE, OWN };
    const Value *fields = call->arguments[0].list.items;
    Control     *mark   = begin(call, kind, fields + OWN);
    if (mark == nullptr) {
        return CALL_MISUSE;
    }
    mark->is_on     = is_true(&fields[ON]);
    mark->on_change = callback_of(&fields[ON_CHANGE]);
    return finish(call, mark, set_text(mark, &mark->text, &fields[TEXT]));
}

static CallStatus ui_switch(Call *call) {
    return create_mark(call, CONTROL_SWITCH);
}

static CallStatus ui_check(Call *call) {
    return create_mark(call, CONTROL_CHECK);
}

// `values` are value, min, max, step
static bool read_range(Call *call, Control *control, const Value *values) {
    double numbers[] = { 0, 0, 1, 0 };
    for (int i = 0; i < 4; i++) {
        numbers[i] = values[i].kind == VALUE_NUMBER ? values[i].number : numbers[i];
        if (!isfinite(numbers[i])) {
            call_misuse(call, "value, min, max and step must be finite");
            return false;
        }
    }
    if (numbers[1] >= numbers[2] || numbers[3] < 0) {
        call_misuse(call, "min must be less than max, and step not negative");
        return false;
    }
    control->least = numbers[1];
    control->most  = numbers[2];
    control->step  = numbers[3];
    control->value = control_fit_value(control, values[0].kind == VALUE_NUMBER ? numbers[0] : numbers[1]);
    return true;
}

static CallStatus ui_slider(Call *call) {
    enum { LABEL, VALUE, MIN, MAX, STEP, ON_CHANGE, OWN };
    const Value *fields = call->arguments[0].list.items;
    Control     *slider = begin(call, CONTROL_SLIDER, fields + OWN);
    if (slider == nullptr) {
        return CALL_MISUSE;
    }
    slider->on_change = callback_of(&fields[ON_CHANGE]);
    if (!read_range(call, slider, &fields[VALUE])) {
        return refuse(slider, CALL_MISUSE);
    }
    return finish(call, slider, set_text(slider, &slider->text, &fields[LABEL]));
}

static CallStatus ui_progress(Call *call) {
    enum { LABEL, VALUE, COLOR, OWN };
    const Value *fields   = call->arguments[0].list.items;
    Control     *progress = begin(call, CONTROL_PROGRESS, fields + OWN);
    if (progress == nullptr) {
        return CALL_MISUSE;
    }
    const Value range[4] = { fields[VALUE] };
    if (!read_range(call, progress, range) || !read_color(call, progress, &fields[COLOR])) {
        return refuse(progress, CALL_MISUSE);
    }
    return finish(call, progress, set_text(progress, &progress->text, &fields[LABEL]));
}

static CallStatus ui_ring(Call *call) {
    enum { LABEL, TEXT, VALUE, SIZE, COLOR, OWN };
    static const Value NOTHING[OWN + MENU + 1] = {};
    const Value       *fields = call->arguments[0].kind == VALUE_RECORD ? call->arguments[0].list.items : NOTHING;
    Control           *ring   = begin(call, CONTROL_RING, fields + OWN);
    if (ring == nullptr) {
        return CALL_MISUSE;
    }
    const Value range[4] = { fields[VALUE] };
    if (!read_range(call, ring, range) || !read_text_size(call, ring, &fields[SIZE]) ||
        !read_color(call, ring, &fields[COLOR])) {
        return refuse(ring, CALL_MISUSE);
    }
    return finish(call, ring,
                  set_text(ring, &ring->text, &fields[TEXT]) && set_text(ring, &ring->hint, &fields[LABEL]));
}

// ---- Graphs

static bool are_finite(Call *call, const Value *values, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (!isfinite(values[i].number)) {
            call_misuse(call, "a value must be finite");
            return false;
        }
    }
    return true;
}

static void push_all(Control *graph, const Value *values, size_t count) {
    size_t first = count > graph->value_max ? count - graph->value_max : 0;
    for (size_t i = first; i < count; i++) {
        control_push(graph, values[i].number);
    }
}

static CallStatus ui_graph(Call *call) {
    enum { LABEL, VALUES, COUNT, MAX, BARS, COLOR, OWN };
    constexpr int64_t  USUAL = 60, MOST = 1000;
    static const Value NOTHING[OWN + MENU + 1] = {};
    const Value       *fields = call->arguments[0].kind == VALUE_RECORD ? call->arguments[0].list.items : NOTHING;
    int64_t            count  = fields[COUNT].kind == VALUE_INTEGER ? fields[COUNT].integer : USUAL;
    const Value       *values = &fields[VALUES];
    Control           *graph  = begin(call, CONTROL_GRAPH, fields + OWN);
    if (graph == nullptr) {
        return CALL_MISUSE;
    }
    if (count < 2 || count > MOST) {
        return refuse(graph, call_misuse(call, "count must be from 2 to %lld", (long long)MOST));
    }
    graph->most = fields[MAX].kind == VALUE_NUMBER ? fields[MAX].number : 0;
    if (fields[MAX].kind == VALUE_NUMBER && !(graph->most > 0 && graph->most <= 1e30)) {
        return refuse(graph, call_misuse(call, "max must be more than 0"));
    }
    if (!read_color(call, graph, &fields[COLOR]) || !are_finite(call, values->list.items, values->list.count)) {
        return refuse(graph, CALL_MISUSE);
    }
    graph->has_bars = is_true(&fields[BARS]);
    if (!control_create_values(graph, (size_t)count)) {
        return finish(call, graph, false);
    }
    push_all(graph, values->list.items, values->list.count);
    return finish(call, graph, set_text(graph, &graph->text, &fields[LABEL]));
}

// ---- Texts

static bool write_edit(Control *control, Text text) {
    WideText wide = {};
    bool     ok   = wide_text_set(control->ui->app, &wide, text) && edit_set(&control->edit, wide.data, wide.length);
    wide_text_free(control->ui->app, &wide);
    return ok;
}

static CallStatus ui_input(Call *call) {
    enum { LABEL, TEXT, HINT, PASSWORD, ON_CHANGE, ON_SUBMIT, OWN };
    const Value *fields = call->arguments[0].list.items;
    Control     *input  = begin(call, CONTROL_INPUT, fields + OWN);
    if (input == nullptr) {
        return CALL_MISUSE;
    }
    input->is_password = is_true(&fields[PASSWORD]);
    input->on_change   = callback_of(&fields[ON_CHANGE]);
    input->on_use      = callback_of(&fields[ON_SUBMIT]);
    return finish(call, input,
                  set_text(input, &input->text, &fields[LABEL]) && set_text(input, &input->hint, &fields[HINT]) &&
                      (fields[TEXT].kind != VALUE_TEXT || write_edit(input, fields[TEXT].text)));
}

static CallStatus ui_editor(Call *call) {
    enum { LABEL, TEXT, HINT, ON_CHANGE, OWN };
    const Value *fields = call->arguments[0].list.items;
    Control     *editor = begin(call, CONTROL_EDITOR, fields + OWN);
    if (editor == nullptr) {
        return CALL_MISUSE;
    }
    editor->on_change = callback_of(&fields[ON_CHANGE]);
    bool ok = set_text(editor, &editor->text, &fields[LABEL]) && set_text(editor, &editor->hint, &fields[HINT]) &&
              (fields[TEXT].kind != VALUE_TEXT || write_edit(editor, fields[TEXT].text));
    edit_point(&editor->edit, 0, false); // A long text is read from its start
    return finish(call, editor, ok);
}

// ---- Lists

static size_t count_of(const Control *control) {
    return control->kind == CONTROL_TABS ? control->items.count : control_rows(control);
}

static bool read_selected(Call *call, Control *control, const Value *value) {
    int64_t selected = value->kind == VALUE_INTEGER ? value->integer : 0;
    if (selected < 0 || (uint64_t)selected > count_of(control)) {
        call_misuse(call, "there is no item %lld", (long long)selected);
        return false;
    }
    control->selected = (size_t)selected;
    return true;
}

static CallStatus create_list(Call *call, ControlKind kind) {
    enum { LABEL, ITEMS, SELECTED, ON_CHANGE, LAST, OWN }; // LAST: on_open, or the hint of a choice
    const Value *fields = call->arguments[0].list.items;
    Control     *list   = begin(call, kind, fields + OWN);
    if (list == nullptr) {
        return CALL_MISUSE;
    }
    list->on_change = callback_of(&fields[ON_CHANGE]);
    list->on_use    = callback_of(&fields[LAST]);
    if (!set_text(list, &list->text, &fields[LABEL]) || !set_text(list, &list->hint, &fields[LAST]) ||
        !strings_set(call->app, &list->items, fields[ITEMS].list.items, fields[ITEMS].list.count)) {
        return finish(call, list, false);
    }
    if (!read_selected(call, list, &fields[SELECTED])) {
        return refuse(list, CALL_MISUSE);
    }
    return finish(call, list, true);
}

static CallStatus ui_choice(Call *call) {
    return create_list(call, CONTROL_CHOICE);
}

static CallStatus ui_list(Call *call) {
    return create_list(call, CONTROL_LIST);
}

static CallStatus ui_table(Call *call) {
    enum { LABEL, COLUMNS, ROWS, SELECTED, ON_CHANGE, ON_OPEN, OWN };
    const Value *fields = call->arguments[0].list.items, *columns = &fields[COLUMNS];
    Control     *table = begin(call, CONTROL_TABLE, fields + OWN);
    if (table == nullptr) {
        return CALL_MISUSE;
    }
    size_t count     = columns->list.count;
    Value *titles    = arena_push(&call->app->call, count * sizeof(Value) + 1, alignof(Value));
    table->on_change = callback_of(&fields[ON_CHANGE]);
    table->on_use    = callback_of(&fields[ON_OPEN]);
    if (count == 0) {
        return refuse(table, call_misuse(call, "a table needs a column"));
    }
    for (size_t i = 0; titles != nullptr && i < count; i++) {
        titles[i] = columns->list.items[i].list.items[0];
    }
    if (titles == nullptr || !strings_set(call->app, &table->titles, titles, count)) {
        return finish(call, table, false);
    }
    table->columns = app_allocate(call->app, count * sizeof(Column));
    if (table->columns == nullptr) {
        return finish(call, table, false);
    }
    for (size_t i = 0; i < count; i++) {
        const Value *column        = columns->list.items[i].list.items;
        table->columns[i].is_right = is_true(&column[2]);
        if (!read_size(call, &column[1], "width", &table->columns[i].width)) {
            return refuse(table, CALL_MISUSE);
        }
    }
    if (!set_text(table, &table->text, &fields[LABEL]) ||
        !strings_set_rows(call->app, &table->items, fields[ROWS].list.items, fields[ROWS].list.count, count)) {
        return finish(call, table, false);
    }
    if (!read_selected(call, table, &fields[SELECTED])) {
        return refuse(table, CALL_MISUSE);
    }
    return finish(call, table, true);
}

static CallStatus ui_canvas(Call *call) {
    enum { LABEL, BACKGROUND, ANIMATED, FOCUSABLE, ON_FRAME, ON_KEY, ON_TEXT, ON_MOVE, ON_BUTTON, ON_WHEEL, OWN };
    static const Value NOTHING[OWN + MENU + 1] = {};
    const Value       *fields  = call->arguments[0].kind == VALUE_RECORD ? call->arguments[0].list.items : NOTHING;
    Control           *control = begin(call, CONTROL_CANVAS, fields + OWN);
    if (control == nullptr) {
        return CALL_MISUSE;
    }
    if (!canvas_create(control)) {
        return finish(call, control, false);
    }
    CanvasView *view       = control->canvas;
    view->on_frame         = callback_of(&fields[ON_FRAME]);
    view->is_animated      = fields[ANIMATED].kind != VALUE_BOOLEAN || fields[ANIMATED].boolean;
    view->input            = (CanvasInput){ .on_key    = callback_of(&fields[ON_KEY]),
                                            .on_text   = callback_of(&fields[ON_TEXT]),
                                            .on_move   = callback_of(&fields[ON_MOVE]),
                                            .on_button = callback_of(&fields[ON_BUTTON]),
                                            .on_wheel  = callback_of(&fields[ON_WHEEL]) };
    view->input.takes_keys = fields[FOCUSABLE].kind == VALUE_BOOLEAN
                                 ? fields[FOCUSABLE].boolean
                                 : view->input.on_key != 0 || view->input.on_text != 0;
    view->has_background   = fields[BACKGROUND].kind == VALUE_TEXT;
    if (view->has_background && !color_read(fields[BACKGROUND].text, &view->background)) {
        return refuse(control, call_misuse(call, "%s", COLOR_REASON));
    }
    return finish(call, control, set_text(control, &control->text, &fields[LABEL]));
}

// ---- What scripts do with a control

static const char *const KIND_NAMES[] = {
    [CONTROL_COLUMN] = "column",     [CONTROL_ROW] = "row",       [CONTROL_SPACE] = "space",
    [CONTROL_LABEL] = "label",       [CONTROL_BUTTON] = "button", [CONTROL_SWITCH] = "switch",
    [CONTROL_CHECK] = "check",       [CONTROL_CHOICE] = "choice", [CONTROL_SLIDER] = "slider",
    [CONTROL_PROGRESS] = "progress", [CONTROL_INPUT] = "input",   [CONTROL_EDITOR] = "editor",
    [CONTROL_LIST] = "list",         [CONTROL_TABLE] = "table",   [CONTROL_TABS] = "tabs",
    [CONTROL_MENU] = "menu",         [CONTROL_CANVAS] = "canvas", [CONTROL_GRAPH] = "graph",
    [CONTROL_RING] = "ring",         [CONTROL_ICON] = "icon",
};

static Control *self(const Call *call) {
    return call->arguments[0].object;
}

static CallStatus lacks(Call *call, const char *what) {
    return call_misuse(call, "a %s has no %s", KIND_NAMES[self(call)->kind], what);
}

static bool is_edit(const Control *control) {
    return control->kind == CONTROL_INPUT || control->kind == CONTROL_EDITOR;
}

static bool is_mark(const Control *control) {
    return control->kind == CONTROL_SWITCH || control->kind == CONTROL_CHECK || control->has_state;
}

static bool has_items(const Control *control) {
    return control->kind == CONTROL_CHOICE || (control->kind >= CONTROL_LIST && control->kind <= CONTROL_TABS);
}

static CallStatus control_text(Call *call) {
    const Control *control = self(call);
    WideText       text    = is_edit(control) ? (WideText){ control->edit.text, control->edit.length } : control->text;
    Text           copy    = wide_to_text(&call->app->call, text.data, text.length);
    call->result           = value_text(copy);
    return copy.data != nullptr ? CALL_OK : call_misuse(call, "no memory for the text");
}

static CallStatus control_set_text(Call *call) {
    Control *control = self(call);
    Text     text    = call->arguments[1].text;
    if (control->kind <= CONTROL_SPACE || control->kind == CONTROL_TABS) {
        return lacks(call, "text");
    }
    if (!is_edit(control)) {
        if (!wide_text_set(call->app, &control->text, text)) {
            return call_misuse(call, "no memory for the text");
        }
        control_changed(control, true);
        return CALL_OK;
    }
    if (!write_edit(control, text)) {
        return call_misuse(call, "no memory for the text");
    }
    control->offset = 0;
    if (control->kind == CONTROL_EDITOR) {
        edit_point(&control->edit, 0, false);
    }
    control_edited(control, true);
    return CALL_OK;
}

static CallStatus control_set_label(Call *call) {
    Control *button = self(call);
    Text     label  = call->arguments[1].text;
    if (button->kind != CONTROL_BUTTON) {
        return lacks(call, "label that can be replaced");
    }
    if (label.length == 0 && button->text.length == 0) {
        return call_misuse(call, "%s", NAMELESS);
    }
    if (!wide_text_set(call->app, &button->hint, label)) {
        return call_misuse(call, "no memory for the label");
    }
    control_changed(button, true);
    return CALL_OK;
}

static bool has_value(const Control *control) {
    return control->kind == CONTROL_SLIDER || control->kind == CONTROL_PROGRESS || control->kind == CONTROL_RING;
}

static CallStatus control_push_value(Call *call) {
    if (self(call)->kind != CONTROL_GRAPH) {
        return lacks(call, "values");
    }
    if (!are_finite(call, &call->arguments[1], 1)) {
        return CALL_MISUSE;
    }
    control_push(self(call), call->arguments[1].number);
    control_changed(self(call), false);
    return CALL_OK;
}

static CallStatus control_set_values(Call *call) {
    Control     *graph  = self(call);
    const Value *values = &call->arguments[1];
    if (graph->kind != CONTROL_GRAPH) {
        return lacks(call, "values");
    }
    if (!are_finite(call, values->list.items, values->list.count)) {
        return CALL_MISUSE;
    }
    graph->value_count = 0;
    graph->value       = 0;
    push_all(graph, values->list.items, values->list.count);
    control_changed(graph, false);
    return CALL_OK;
}

static CallStatus control_set_color(Call *call) {
    Control *control = self(call);
    if (control->kind != CONTROL_LABEL && control->kind != CONTROL_PROGRESS && control->kind < CONTROL_GRAPH) {
        return lacks(call, "color");
    }
    if (!read_color(call, control, &call->arguments[1])) {
        return CALL_MISUSE;
    }
    control_changed(control, false);
    return CALL_OK;
}

static CallStatus control_set_icon(Call *call) {
    Control *control = self(call);
    if (control->kind != CONTROL_BUTTON && control->kind != CONTROL_ICON) {
        return lacks(call, "icon");
    }
    set_icon(control, &call->arguments[1]);
    image_destroy(control->drawing);
    control->drawing = nullptr;
    control_changed(control, control->kind == CONTROL_BUTTON);
    return CALL_OK;
}

static CallStatus control_value(Call *call) {
    const Control *control = self(call);
    if (!has_value(control) && control->kind != CONTROL_GRAPH) {
        return lacks(call, "value");
    }
    call->result = value_number(control->value);
    return CALL_OK;
}

static CallStatus control_set_number(Call *call) {
    Control *control = self(call);
    if (!has_value(control)) {
        return lacks(call, "value");
    }
    if (isnan(call->arguments[1].number)) {
        return call_misuse(call, "value must be a number");
    }
    control->value = control_fit_value(control, call->arguments[1].number);
    control_changed(control, false);
    return CALL_OK;
}

static CallStatus control_is_on(Call *call) {
    if (!is_mark(self(call))) {
        return lacks(call, "state");
    }
    call->result = value_boolean(self(call)->is_on);
    return CALL_OK;
}

static CallStatus control_set_on(Call *call) {
    if (!is_mark(self(call))) {
        return lacks(call, "state");
    }
    self(call)->is_on = call->arguments[1].boolean;
    control_changed(self(call), false);
    return CALL_OK;
}

static CallStatus control_selected(Call *call) {
    const Control *control = self(call);
    if (!has_items(control)) {
        return lacks(call, "items");
    }
    if (control->selected > 0) {
        call->result = value_integer((int64_t)control->selected);
    }
    return CALL_OK;
}

static CallStatus control_set_selected(Call *call) {
    Control *control = self(call);
    if (!has_items(control)) {
        return lacks(call, "items");
    }
    if (control->kind == CONTROL_TABS && call->arguments[1].kind == VALUE_NONE) {
        return call_misuse(call, "one page is always shown");
    }
    if (call->arguments[1].kind == VALUE_INTEGER && call->arguments[1].integer < 1) {
        return call_misuse(call, "there is no item %lld", (long long)call->arguments[1].integer);
    }
    if (!read_selected(call, control, &call->arguments[1])) {
        return CALL_MISUSE;
    }
    control_changed(control, control->kind == CONTROL_TABS);
    if (control->kind == CONTROL_LIST || control->kind == CONTROL_TABLE) {
        Window *window = control_window(control);
        if (window != nullptr) {
            window_update(window);
        }
        control_reveal_row(control, control->selected);
    }
    return CALL_OK;
}

// What was selected stays so as long as it is there
static void items_changed(Control *control) {
    size_t count      = count_of(control);
    control->selected = control->selected <= count ? control->selected : 0;
    control_scroll_to(control, control->offset);
    control_changed(control, false);
}

static CallStatus control_set_items(Call *call) {
    Control     *control = self(call);
    const Value *items   = &call->arguments[1];
    if (control->kind != CONTROL_CHOICE && control->kind != CONTROL_LIST) {
        return lacks(call, "items that can be replaced");
    }
    if (!strings_set(call->app, &control->items, items->list.items, items->list.count)) {
        return call_misuse(call, "no memory for the items");
    }
    items_changed(control);
    return CALL_OK;
}

static CallStatus control_set_rows(Call *call) {
    Control     *control = self(call);
    const Value *rows    = &call->arguments[1];
    if (control->kind != CONTROL_TABLE) {
        return lacks(call, "rows");
    }
    if (!strings_set_rows(call->app, &control->items, rows->list.items, rows->list.count, control->titles.count)) {
        return call_misuse(call, "no memory for the rows");
    }
    items_changed(control);
    return CALL_OK;
}

static CallStatus control_on_frame(Call *call) {
    if (self(call)->canvas == nullptr) {
        return lacks(call, "frames");
    }
    canvas_on_frame(self(call), call->arguments[1].callback);
    return CALL_OK;
}

static CallStatus control_set_animated(Call *call) {
    if (self(call)->canvas == nullptr) {
        return lacks(call, "frames");
    }
    canvas_set_animated(self(call), call->arguments[1].boolean);
    return CALL_OK;
}

static CallStatus control_redraw(Call *call) {
    if (self(call)->canvas == nullptr) {
        return lacks(call, "frames");
    }
    canvas_redraw(self(call));
    return CALL_OK;
}

static CallStatus control_is_down(Call *call) {
    bool is_down = false;
    if (self(call)->canvas == nullptr) {
        return lacks(call, "keys");
    }
    Text name = call->arguments[1].text;
    if (!canvas_is_down(self(call), name, &is_down)) {
        return call_misuse(call, "there is no key '%.*s'", (int)name.length, name.data);
    }
    call->result = value_boolean(is_down);
    return CALL_OK;
}

static CallStatus control_pointer(Call *call) {
    if (self(call)->canvas == nullptr) {
        return lacks(call, "mouse");
    }
    const CanvasInput *input = &self(call)->canvas->input;
    Value             *place = arena_push(&call->app->call, 2 * sizeof(Value), alignof(Value));
    if (place == nullptr) {
        return call_misuse(call, "no memory for the result");
    }
    place[0]     = value_number(input->x);
    place[1]     = value_number(input->y);
    call->result = value_list(VALUE_LIST, place, 2);
    return CALL_OK;
}

static CallStatus control_capture_mouse(Call *call) {
    if (self(call)->canvas == nullptr) {
        return lacks(call, "mouse");
    }
    call->result = value_boolean(canvas_capture(self(call), call->arguments[1].boolean));
    return CALL_OK;
}

static CallStatus control_is_mouse_captured(Call *call) {
    if (self(call)->canvas == nullptr) {
        return lacks(call, "mouse");
    }
    call->result = value_boolean(self(call)->canvas->input.is_captured);
    return CALL_OK;
}

static CallStatus control_set_disabled(Call *call) {
    self(call)->is_disabled = call->arguments[1].boolean;
    control_changed(self(call), false);
    return CALL_OK;
}

static CallStatus control_set_hidden(Call *call) {
    self(call)->is_hidden = call->arguments[1].boolean;
    control_changed(self(call), true);
    return CALL_OK;
}

static CallStatus control_focus(Call *call) {
    Control *control = self(call);
    Window  *window  = control_window(control);
    if (control->kind <= CONTROL_LABEL || control->kind == CONTROL_PROGRESS || control->kind >= CONTROL_GRAPH ||
        (control->canvas != nullptr && !canvas_takes_focus(control))) {
        return call_misuse(call, "a %s cannot be used with the keyboard", KIND_NAMES[control->kind]);
    }
    if (window != nullptr) {
        window_set_focus(window, control, window->shows_focus);
    }
    return CALL_OK;
}

static CallStatus add_to(Call *call, Control *group, Control *control) {
    if (!control_can_add(group, control)) {
        return call_misuse(call, "the control is in a group or a window already");
    }
    control_add(group, control);
    return CALL_OK;
}

static CallStatus control_add_child(Call *call) {
    Control *group = self(call);
    if (group->kind != CONTROL_COLUMN && group->kind != CONTROL_ROW) {
        return call_misuse(call, "only a column and a row can have others in them");
    }
    return add_to(call, group, call->arguments[1].object);
}

// ---- Windows

static bool read_pixel(Call *call, const Value *value, const char *name, int *out) {
    if (value->kind == VALUE_INTEGER && (value->integer < INT_MIN || value->integer > INT_MAX)) {
        call_misuse(call, "%s must be from %d to %d", name, INT_MIN, INT_MAX);
        return false;
    }
    *out = value->kind == VALUE_INTEGER ? (int)value->integer : 0;
    return true;
}

static bool read_layer(Call *call, const Value *value, Layer *out) {
    static const char *const LAYERS[] = { [LAYER_NORMAL] = "normal", [LAYER_TOP] = "top", [LAYER_DESKTOP] = "desktop" };
    for (int i = 0; i <= LAYER_DESKTOP && value->kind == VALUE_TEXT; i++) {
        if (text_equals(value->text, LAYERS[i])) {
            *out = (Layer)i;
            return true;
        }
    }
    if (value->kind == VALUE_TEXT) {
        call_misuse(call, "layer must be 'normal', 'top' or 'desktop'");
    }
    return value->kind != VALUE_TEXT;
}

static CallStatus ui_window(Call *call) {
    enum {
        TITLE,
        WIDTH_OF,
        HEIGHT_OF,
        RESIZABLE,
        SPACE,
        ON_CLOSE,
        MENUS,
        FRAME,
        X,
        Y,
        LAYER,
        TASKBAR,
        THROUGH,
        BACKGROUND,
        RADIUS,
        ON_MOVE,
        MATERIAL
    };
    const Value  *fields  = call->arguments[0].list.items;
    WindowOptions options = { .title            = fields[TITLE].text,
                              .is_resizable     = fields[RESIZABLE].kind != VALUE_BOOLEAN || fields[RESIZABLE].boolean,
                              .on_close         = callback_of(&fields[ON_CLOSE]),
                              .on_move          = callback_of(&fields[ON_MOVE]),
                              .has_place        = fields[X].kind == VALUE_INTEGER || fields[Y].kind == VALUE_INTEGER,
                              .has_frame        = fields[FRAME].kind != VALUE_BOOLEAN || fields[FRAME].boolean,
                              .is_click_through = is_true(&fields[THROUGH]),
                              .has_background   = fields[BACKGROUND].kind == VALUE_TEXT };
    if (!read_size(call, &fields[WIDTH_OF], "width", &options.width) ||
        !read_size(call, &fields[HEIGHT_OF], "height", &options.height) ||
        !read_size(call, &fields[RADIUS], "radius", &options.radius) ||
        !read_pixel(call, &fields[X], "x", &options.x) || !read_pixel(call, &fields[Y], "y", &options.y) ||
        !read_layer(call, &fields[LAYER], &options.layer)) {
        return CALL_MISUSE;
    }
    if (options.has_background && !color_read(fields[BACKGROUND].text, &options.background)) {
        return call_misuse(call, "%s", COLOR_REASON);
    }
    int material = read_material(call, &fields[MATERIAL], "pastel", "frost");
    if (material < 0) {
        return CALL_MISUSE;
    }
    options.is_frost = material == 1;
    if (options.is_frost && options.has_frame) {
        return call_misuse(call, "a window of frost has no frame: say frame = false");
    }
    if (fields[MATERIAL].kind == VALUE_TEXT && options.has_background) {
        return call_misuse(call, "a window has a material or a background");
    }
    if (options.is_frost && fields[RADIUS].kind != VALUE_NUMBER) {
        options.radius = 8; // As all windows of Windows
    }
    options.is_in_taskbar =
        fields[TASKBAR].kind == VALUE_BOOLEAN ? fields[TASKBAR].boolean : options.layer != LAYER_DESKTOP;
    Control *content = begin(call, CONTROL_COLUMN, nullptr);
    if (content == nullptr) {
        return CALL_MISUSE;
    }
    content->gap     = 12;
    content->padding = 16;
    if (!read_size(call, &fields[SPACE], "padding", &content->padding)) {
        return refuse(content, CALL_MISUSE);
    }
    content->grows = content->scrolls = true;
    if (call->arguments[1].kind == VALUE_LIST && !add_all(call, content, &call->arguments[1])) {
        return refuse(content, CALL_MISUSE);
    }
    if (fields[MENUS].kind == VALUE_LIST && fields[MENUS].list.count > 0) {
        Error error       = {};
        options.bar_menus = menu_create(call->app, &fields[MENUS], &error);
        if (options.bar_menus == nullptr) {
            return refuse(content, call_misuse(call, "%s", error.message));
        }
        for (size_t i = 0; i < options.bar_menus->count; i++) {
            if (options.bar_menus->items[i].inside == nullptr) {
                menu_free(call->app, options.bar_menus);
                return refuse(content, call_misuse(call, "menu %zu of the window needs items", i + 1));
            }
        }
    }
    Window *window = window_create(content->ui, &options, content, &call->error);
    if (window == nullptr) {
        control_release(content);
        return CALL_FAILED;
    }
    CallStatus status = call_return_object(call, &WINDOW, window);
    return status;
}

static CallStatus window_add(Call *call) {
    return add_to(call, ((Window *)call->arguments[0].object)->content, call->arguments[1].object);
}

static CallStatus window_title(Call *call) {
    window_set_title(call->arguments[0].object, call->arguments[1].text);
    return CALL_OK;
}

static CallStatus window_is_open(Call *call) {
    call->result = value_boolean(((Window *)call->arguments[0].object)->handle != nullptr);
    return CALL_OK;
}

static CallStatus window_get_place(Call *call) {
    RECT   place;
    Value *numbers = arena_push(&call->app->call, 4 * sizeof(Value), alignof(Value));
    if (!window_place(call->arguments[0].object, &place)) {
        return CALL_OK;
    }
    if (numbers == nullptr) {
        return call_misuse(call, "no memory for the result");
    }
    numbers[0]   = value_integer(place.left);
    numbers[1]   = value_integer(place.top);
    numbers[2]   = value_integer(place.right - place.left);
    numbers[3]   = value_integer(place.bottom - place.top);
    call->result = value_list(VALUE_LIST, numbers, 4);
    return CALL_OK;
}

static CallStatus window_move_to(Call *call) {
    int x, y;
    if (!read_pixel(call, &call->arguments[1], "x", &x) || !read_pixel(call, &call->arguments[2], "y", &y)) {
        return CALL_MISUSE;
    }
    window_move(call->arguments[0].object, x, y);
    return CALL_OK;
}

static CallStatus window_change_layer(Call *call) {
    Layer layer = LAYER_NORMAL;
    if (!read_layer(call, &call->arguments[1], &layer)) {
        return CALL_MISUSE;
    }
    window_set_layer(call->arguments[0].object, layer);
    return CALL_OK;
}

static CallStatus window_change_click_through(Call *call) {
    window_set_click_through(call->arguments[0].object, call->arguments[1].boolean);
    return CALL_OK;
}

static CallStatus window_change_menu(Call *call) {
    Window *window = call->arguments[0].object;
    Menu   *menu   = nullptr;
    Error   error  = {};
    if (call->arguments[1].kind == VALUE_LIST) {
        menu = menu_create(call->app, &call->arguments[1], &error);
        if (menu == nullptr) {
            return call_misuse(call, "%s", error.message);
        }
    }
    if (window->handle == nullptr) { // Its functions would keep the window, and nobody lets go of them any more
        menu_free(call->app, menu);
        return CALL_OK;
    }
    menu_free(call->app, window->root->menu);
    window->root->menu = menu;
    return CALL_OK;
}

// ---- Dialogs

static HWND owner_of(const Call *call) {
    return call->arguments[1].kind == VALUE_OBJECT ? ((Window *)call->arguments[1].object)->handle : nullptr;
}

static CallStatus ui_ask(Call *call) {
    return dialog_ask(call, owner_of(call));
}

static CallStatus ui_open_files(Call *call) {
    return dialog_open(call, owner_of(call));
}

static CallStatus ui_save_file(Call *call) {
    return dialog_save(call, owner_of(call));
}

static CallStatus ui_choose_folder(Call *call) {
    return dialog_folder(call, owner_of(call));
}

// ---- Descriptions

static const RecordType RECORDS[] = {
    { "WindowOptions",
      "title: string, width?: number, height?: number, resizable?: boolean, padding?: number, on_close?: function, "
      "menus?: MenuItem[], frame?: boolean, x?: integer, y?: integer, layer?: string, taskbar?: boolean, "
      "click_through?: boolean, background?: string, radius?: number, on_move?: function, material?: string",
      "Sizes are in units of 1/96 inch, without the frame. Without them, the window is as large as it needs to be. "
      "`padding` is the space around all controls, 16 if nothing else is said: 0 lets a canvas fill the window. With "
      "`on_close`, the window does not close by itself when the user wants that: call `close`. The items of `menus` "
      "are at the top, each with `items`.\n\n"
      "`x` and `y` are where its left top corner is, in pixels as `system.monitors` tells them. Without them it is in "
      "the "
      "middle. One that would be on no monitor comes to the nearest one. `on_move` gets both after the user has moved "
      "it.\n\n"
      "With `frame = false` it has no title and no border, and `radius` makes its corners round. The user moves it by "
      "any place where no control is. A `background` such as `#10182080` lets half of what is behind it through, and "
      "decides whether texts are light or dark; a contrast theme of Windows ignores it. `layer` is \"normal\", \"top\" "
      "for above all others, or \"desktop\" for behind them: there it stays when Windows shows the desktop, and it "
      "does "
      "not take the keyboard when it opens. `taskbar` is whether the taskbar and Alt+Tab show it, which is so for all "
      "but those on the desktop. With `click_through` the mouse reaches what is behind it.\n\n"
      "`material` is \"pastel\" for a surface with a little of the accent color, as all windows have it, or \"frost\" "
      "for what floats above others: what is behind it shows through a little, blurred. That needs `frame = false`, "
      "and `radius` is 0, 4 or 8 there, 8 if nothing else is said. Without transparency effects in Windows, frost is "
      "opaque." },
    { "MenuItem",
      "text?: string, key?: string, on_click?: function, disabled?: boolean, checked?: boolean, items?: MenuItem[]",
      "Without a text it is a line. `key` is like \"Ctrl+S\", \"Ctrl+Shift+Z\" or \"F5\", and works everywhere in the "
      "window. `items` open next to it." },
    { "GroupOptions", "gap?: number, padding?: number, scroll?: boolean, material?: string, " COMMON,
      "`gap` is between the controls, 12 if not given, `padding` around all of them. With `material = \"pastel\"` the "
      "group is opaque, for content in a window of frost: let it reach the edges, with `padding = 0` for the window." },
    { "LabelOptions", "text: string, style?: string, size?: number, color?: string, align?: string, " COMMON,
      "`style` is \"plain\", \"dim\", \"strong\" or \"title\". `size` is for the text, which has 14 otherwise. `align` "
      "is "
      "\"left\", \"center\" or \"right\". A contrast theme of Windows decides all colors by itself." },
    { "ButtonOptions",
      "text?: string, label?: string, icon?: Icon, on_click?: function, on?: boolean, default?: boolean, cancel?: "
      "boolean, " COMMON,
      "`icon` stands before the text. Without a text there is only the icon, and the button needs a `label`: it "
      "appears "
      "next to the mouse, and blind users hear it. Enter presses the `default` button from anywhere in the window, and "
      "Escape the one for `cancel`.\n\n"
      "With `on`, true or false, the button stands for something that is on or off, and has the accent color while it "
      "is on. A click does not change that by itself: call `set_on`." },
    { "IconOptions", "icon: Icon, label?: string, size?: number, color?: string, " COMMON,
      "`size` is the width and the height, 16 if nothing else is said; icons for more than one size have a file for "
      "each. `color` replaces `currentColor` in the file, which otherwise is that of texts. `label` tells blind users "
      "what can be seen." },
    { "SwitchOptions", "text: string, on?: boolean, on_change?: function, " COMMON,
      "`on_change` gets whether it is on." },
    { "SliderOptions",
      "label?: string, value?: number, min?: number, max?: number, step?: number, on_change?: function, " COMMON,
      "From 0 to 1 if not given. `on_change` gets the value." },
    { "ProgressOptions", "label?: string, value?: number, color?: string, " COMMON, "`value` is from 0 to 1." },
    { "RingOptions", "label?: string, text?: string, value?: number, size?: number, color?: string, " COMMON,
      "`value` is from 0 to 1. `text` is in the middle, in letters of this `size`, and `label` tells blind users what "
      "it "
      "is about. 72 by 72 if nothing else is said." },
    { "GraphOptions",
      "label?: string, values?: number[], count?: integer, max?: number, bars?: boolean, color?: string, " COMMON,
      "It has room for `count` values, 60 if nothing else is said. `max` is the value at the top. Without it, the "
      "largest "
      "one that is shown is there. `label` tells blind users what it is about." },
    { "InputOptions",
      "label?: string, text?: string, hint?: string, password?: boolean, on_change?: function, on_submit?: "
      "function, " COMMON,
      "`hint` is shown as long as it is empty. Both functions get the text; `on_submit` is for Enter." },
    { "EditorOptions", "label?: string, text?: string, hint?: string, on_change?: function, " COMMON,
      "For several lines, at most 100,000 characters. `on_change` gets the text." },
    { "ChoiceOptions",
      "label?: string, items: string[], selected?: integer, on_change?: function, hint?: string, " COMMON,
      "`on_change` gets the number of the item, from 1. `hint` is shown as long as none is selected." },
    { "ListOptions",
      "label?: string, items: string[], selected?: integer, on_change?: function, on_open?: function, " COMMON,
      "Both functions get the number of the item, from 1. `on_open` is for a double click and Enter." },
    { "Column", "title: string, width?: number, right?: boolean",
      "Columns without a width share what is left. With `right`, the texts end at the right, as numbers should." },
    { "TableOptions",
      "label?: string, columns: Column[], rows: string[][], selected?: integer, on_change?: function, on_open?: "
      "function, " COMMON,
      "Each row is a list of texts. Both functions get the number of the row, from 1. `on_open` is for a double click "
      "and Enter." },
    { "Page", "title: string, controls: Control[]", "One of the tabs." },
    { "TabsOptions", "pages: Page[], selected?: integer, on_change?: function, " COMMON,
      "`on_change` gets the number of the page, from 1." },
    { "CanvasOptions",
      "label?: string, background?: string, animated?: boolean, focusable?: boolean, on_frame?: function, "
      "on_key?: function, on_text?: function, on_move?: function, on_button?: function, on_wheel?: function, " COMMON,
      "`on_frame(g, dt)` draws a frame with the `Painter` `g`; `dt` is the time in seconds since the last one, at most "
      "0.1. With `animated = false` it runs only after `redraw` and when the canvas has another size. `label` tells "
      "blind users what can be seen. 240 by 160 if nothing else is said.\n\n"
      "With `on_key(key, down)` or `on_text(text)` the canvas has the keyboard after a click or Tab, or with "
      "`focusable = true`, for `is_down` alone. Keys are named by their place on a keyboard of the USA: `W`, `1`, "
      "`Space`, `Left`, `LeftShift`, `F1`, `Num4`. `on_move(x, y, dx, dy)` tells about the mouse, "
      "`on_button(button, down, x, y)` about `left`, `right`, `middle`, `back` and `forward`, and "
      "`on_wheel(dx, dy)` in notches, to the right and down." },
    { "Question", DIALOG_QUESTION,
      "`icon` is \"none\", \"info\", \"warning\" or \"error\". Without `buttons` there is OK." },
    { "FileType", DIALOG_FILE_TYPE, "Such as `{ name = \"Pictures\", patterns = { \"*.png\", \"*.jpg\" } }`." },
    { "FileOptions", DIALOG_FILE, "`folder` is where it starts, `name` the name of the file at the start." },
    {},
};

static const Function FUNCTIONS[] = {
    { "window", ui_window, "options: WindowOptions, controls?: Control[]", "Window | error", nullptr,
      "Opens a window with controls below each other. The app runs as long as a window is open, also after `main.lua` "
      "has ended." },
    { "Window:add", window_add, "control: Control", "", nullptr, "Adds a control below the others." },
    { "Window:set_title", window_title, "title: string", "", nullptr, "Changes the title." },
    { "Window:is_open", window_is_open, "", "boolean", nullptr, "Whether the user has not closed it yet." },
    { "Window:place", window_get_place, "", "integer[]?", nullptr,
      "Where it is: x, y, width and height in pixels, with its frame. `nil` once it is closed." },
    { "Window:move", window_move_to, "x: integer, y: integer", "", nullptr,
      "Moves its left top corner there. Does not call `on_move`." },
    { "Window:set_layer", window_change_layer, "layer: string", "", nullptr, "Changes the `layer`." },
    { "Window:set_click_through", window_change_click_through, "on: boolean", "", nullptr,
      "Whether the mouse goes through it." },
    { "Window:set_menu", window_change_menu, "items?: MenuItem[]", "", nullptr,
      "Replaces the menu that a right click opens where no control has one of its own. Without items there is none." },

    { "column", ui_column, "controls: Control[], options?: GroupOptions", "Control", nullptr,
      "Puts controls below each other. Those with `grow` share the height that is left." },
    { "row", ui_row, "controls: Control[], options?: GroupOptions", "Control", nullptr,
      "Puts controls next to each other. Those with `grow` share the width that is left." },
    { "tabs", ui_tabs, "options: TabsOptions", "Control", nullptr, "Pages, of which one is shown." },
    { "space", ui_space, "size?: number", "Control", nullptr,
      "Takes the space that is left, or with a size exactly that much." },
    { "label", ui_label, "options: LabelOptions", "Control", nullptr, "Text, in as many lines as it needs." },
    { "button", ui_button, "options: ButtonOptions", "Control", nullptr, "A button." },
    { "icon", ui_icon, "options: IconOptions", "Control", nullptr, "A drawing. It does nothing by itself." },
    { "load_icon", ui_load_icon, "path: string", "later Icon | error", nullptr,
      "Reads an SVG file of at most 1 MB, for any number of controls. Paths and the capability `fs.read` are as in "
      "`fs`. "
      "`currentColor` in it becomes the color of the text next to it; other colors stay, but not on a `default` or "
      "disabled button and in a contrast theme, where all of it has one color. Text, `<style>`, masks, patterns and "
      "filters are not drawn, and links need `xlink:href`. A drawing that would take long, as with thousands of "
      "groups that use each other, is `invalid`." },
    { "switch", ui_switch, "options: SwitchOptions", "Control", nullptr, "For what is on or off, at once." },
    { "check", ui_check, "options: SwitchOptions", "Control", nullptr, "A check box, for one of several choices." },
    { "slider", ui_slider, "options: SliderOptions", "Control", nullptr, "A number between two others." },
    { "progress", ui_progress, "options: ProgressOptions", "Control", nullptr, "How much of something is done." },
    { "ring", ui_ring, "options?: RingOptions", "Control", nullptr, "How much of something is used, as a ring." },
    { "graph", ui_graph, "options?: GraphOptions", "Control", nullptr,
      "The last values of something, from the left to the right. As a line, or with `bars` as bars." },
    { "input", ui_input, "options: InputOptions", "Control", nullptr, "One line of text from the user." },
    { "editor", ui_editor, "options: EditorOptions", "Control", nullptr, "Many lines of text from the user." },
    { "choice", ui_choice, "options: ChoiceOptions", "Control", nullptr,
      "One of several items, which open as a menu." },
    { "list", ui_list, "options: ListOptions", "Control", nullptr,
      "Items below each other, of which one can be selected." },
    { "table", ui_table, "options: TableOptions", "Control", nullptr,
      "Rows with columns, of which one can be selected." },
    { "canvas", ui_canvas, "options?: CanvasOptions", "Control", nullptr,
      "An area that a function draws with the GPU, up to once for each refresh of the screen. The first one loads the "
      "driver, which takes about 100 MB." },

    { "Control:text", control_text, "", "string", nullptr,
      "Gives what the user has written, or the text or label of any other control." },
    { "Control:set_text", control_set_text, "text: string", "", nullptr,
      "Replaces the text. Like the other functions that change a control, it does not call `on_change`." },
    { "Control:value", control_value, "", "number", nullptr,
      "Gives the value of a slider, progress or ring, or the "
      "last one of a graph." },
    { "Control:set_value", control_set_number, "value: number", "", nullptr,
      "Moves a slider, progress or ring. The value is limited to what is possible." },
    { "Control:push", control_push_value, "value: number", "", nullptr,
      "Adds a value at the right end of a graph. The oldest one goes when there is no room." },
    { "Control:set_values", control_set_values, "values: number[]", "", nullptr, "Replaces the values of a graph." },
    { "Control:set_color", control_set_color, "color?: string", "", nullptr,
      "Changes the color of a label, progress, ring, graph or icon. Without one, it is that of the theme." },
    { "Control:set_icon", control_set_icon, "icon?: Icon", "", nullptr,
      "Changes the icon of a button or an icon. Without one, there is none." },
    { "Control:set_label", control_set_label, "label: string", "", nullptr, "Replaces the `label` of a button." },
    { "Control:is_on", control_is_on, "", "boolean", nullptr,
      "Whether a switch or check is on, or a button that was created with `on`." },
    { "Control:set_on", control_set_on, "on: boolean", "", nullptr,
      "Turns a switch, a check or such a button on or off." },
    { "Control:selected", control_selected, "", "integer?", nullptr,
      "Gives the number of the item, row or page that is selected, from 1." },
    { "Control:select", control_set_selected, "index?: integer", "", nullptr,
      "Selects an item, row or page. Without a number, none." },
    { "Control:set_items", control_set_items, "items: string[]", "", nullptr,
      "Replaces the items of a choice or list." },
    { "Control:set_rows", control_set_rows, "rows: string[][]", "", nullptr, "Replaces the rows of a table." },
    { "Control:on_frame", control_on_frame, "run: function", "", nullptr,
      "Lets another function draw a canvas. One that fails is not called again until `redraw` or this." },
    { "Control:set_animated", control_set_animated, "on: boolean", "", nullptr,
      "Whether a canvas is drawn again and again." },
    { "Control:redraw", control_redraw, "", "", nullptr, "Draws a canvas again soon." },
    { "Control:is_down", control_is_down, "key: string", "boolean", nullptr,
      "Whether a key is down right now, or `MouseLeft`, `MouseRight`, `MouseMiddle`, `MouseBack` or `MouseForward`. "
      "For a canvas that has the keyboard." },
    { "Control:pointer", control_pointer, "", "number[]", nullptr, "Where the mouse was last seen on a canvas." },
    { "Control:capture_mouse", control_capture_mouse, "on: boolean", "boolean", nullptr,
      "Hides the mouse and keeps it for a canvas: `on_move` then tells how far it was moved, without an edge of the "
      "screen. Says whether the canvas has it: it needs the keyboard first. Escape gives the mouse back, and so does "
      "another window that the user goes to." },
    { "Control:is_mouse_captured", control_is_mouse_captured, "", "boolean", nullptr,
      "Whether the canvas still has the mouse for itself." },
    { "Control:set_disabled", control_set_disabled, "disabled: boolean", "", nullptr,
      "Whether the user can use it. For a group, this is about all in it." },
    { "Control:set_hidden", control_set_hidden, "hidden: boolean", "", nullptr,
      "Whether it takes up space and is shown." },
    { "Control:focus", control_focus, "", "", nullptr, "Lets the keyboard go to it." },
    { "Control:add", control_add_child, "control: Control", "", nullptr,
      "Adds a control at the end of a column or row." },

    { "ask", ui_ask, "question: Question, window?: Window", "later integer? | error", nullptr,
      "Shows a dialog and gives the number of the button, or `nil` if it was closed. It blocks the window." },
    { "open_files", ui_open_files, "options?: FileOptions, window?: Window", "later string[] | error", nullptr,
      "Lets the user choose files. Gives their paths, or an empty list. The app may read and write them until it ends, "
      "without a capability." },
    { "save_file", ui_save_file, "options?: FileOptions, window?: Window", "later string? | error", nullptr,
      "Lets the user choose where to save. Writes nothing itself: `fs.write` may do so then, without a capability." },
    { "choose_folder", ui_choose_folder, "options?: FileOptions, window?: Window", "later string? | error", nullptr,
      "Lets the user choose a folder. The app may read and write what is in it until it ends, without a capability." },
};

const Module UI_MODULE = {
    .name  = "ui",
    .help  = "Windows with controls. The functions in the options, such as `on_click`, run as tasks, so they can wait.",
    .types = TYPES,
    .records        = RECORDS,
    .functions      = FUNCTIONS,
    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]),
};
