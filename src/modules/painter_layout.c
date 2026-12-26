// `layout` of a painter: reads tables with boxes in each other, arranges them, draws them, and tells the canvas which
// of them the mouse can be at
#include "base/color.h"
#include "base/wide.h"
#include "gpu/gpu.h"
#include "modules/painter.h"
#include "ui/arrange.h"
#include "ui/canvas.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char BOX_FIELDS[] =
    "id?: string, row?: boolean, width?: number|string, height?: number|string, min_width?: number, max_width?: "
    "number, min_height?: number, max_height?: number, padding?: number, gap?: number, align?: string, valign?: "
    "string, scroll?: boolean, background?: string, hover?: string, radius?: number, border?: string, line?: number, "
    "text?: string, size?: number, bold?: boolean, color?: string, picture?: Picture, on_click?: function, ...: Box";

enum { // In the same order
    FIELD_ID,
    FIELD_ROW,
    FIELD_WIDTH,
    FIELD_HEIGHT,
    FIELD_MIN_WIDTH,
    FIELD_MAX_WIDTH,
    FIELD_MIN_HEIGHT,
    FIELD_MAX_HEIGHT,
    FIELD_PADDING,
    FIELD_GAP,
    FIELD_ALIGN,
    FIELD_VALIGN,
    FIELD_SCROLL,
    FIELD_BACKGROUND,
    FIELD_HOVER,
    FIELD_RADIUS,
    FIELD_BORDER,
    FIELD_LINE,
    FIELD_TEXT,
    FIELD_SIZE,
    FIELD_BOLD,
    FIELD_COLOR,
    FIELD_PICTURE,
    FIELD_ON_CLICK,
    FIELD_BOXES,
};

constexpr int NESTED_MAX = 64; // More than the tables of a script can be

// How a box looks. Colors that were left out are 0, which draws nothing
typedef struct {
    const Value *fields;
    int          number; // In the box around it, from 1
    int          end;    // The first box that is not in this one
    uint64_t     key;
    uint32_t     background, hover, border, color;
    double       radius, line;
    double       place[4]; // Where it is drawn, with everything around it scrolled
    double       scroll;
    int          first_line, line_count;
    bool         is_bold;
    double       size;
} BoxLook;

typedef struct {
    Call        *call;
    Ui          *ui;
    Draw        *draw;
    CanvasView  *view;
    ArrangedBox *boxes;
    BoxLook     *looks;
    int          count;
} Boxes;

// ---- Mistakes

static size_t write_place(const Boxes *all, int box, char *text, size_t size) {
    if (box == 0) {
        return (size_t)snprintf(text, size, "box");
    }
    size_t length = write_place(all, all->boxes[box].parent, text, size);
    return length < size ? length + (size_t)snprintf(text + length, size - length, "[%d]", all->looks[box].number)
                         : length;
}

// `after`: ".width must be ..."
static bool wrong(const Boxes *all, int box, const char *after) {
    char place[NESTED_MAX * 8];
    write_place(all, box, place, sizeof(place));
    call_misuse(all->call, "%s%s", place, after);
    return false;
}

static bool refused(const Boxes *all, int box, const char *reason) {
    char place[NESTED_MAX * 8];
    write_place(all, box, place, sizeof(place));
    call_misuse(all->call, "%s: %s", place, reason);
    return false;
}

// ---- Reading

static double number_or(const Value *value, double otherwise) {
    return value->kind == VALUE_NUMBER ? value->number : otherwise;
}

static bool is_true(const Value *value) {
    return value->kind == VALUE_BOOLEAN && value->boolean;
}

static bool read_size(const Value *value, SizeKind otherwise, double low, double high, SizeRule *rule) {
    *rule = (SizeRule){ .kind = otherwise, .min = low, .max = high };
    if (value->kind == VALUE_NUMBER) {
        rule->kind = SIZE_FIXED;
        rule->size = value->number;
    } else if (value->kind == VALUE_TEXT) {
        rule->kind = text_equals(value->text, "grow") ? SIZE_GROW : SIZE_FIT;
        return rule->kind == SIZE_GROW || text_equals(value->text, "fit");
    }
    return true;
}

static bool read_alignment(const Value *value, const char *const names[static 3], Alignment *alignment) {
    if (value->kind != VALUE_TEXT) {
        return true;
    }
    for (int i = 0; i < 3; i++) {
        if (text_equals(value->text, names[i])) {
            *alignment = (Alignment)i;
            return true;
        }
    }
    return false;
}

static bool read_color(const Boxes *all, int box, int field, const char *name, uint32_t *color) {
    const Value *value = &all->looks[box].fields[field];
    if (value->kind != VALUE_TEXT || color_read(value->text, color)) {
        return true;
    }
    char text[160];
    snprintf(text, sizeof(text), ".%s: %s", name, COLOR_REASON);
    return wrong(all, box, text);
}

// As large as itself, or in proportion to the one side that is given
static void fit_picture(const Picture *picture, ArrangedBox *box) {
    double width = picture_width(picture), height = picture_height(picture);
    if (box->width.kind == SIZE_FIT) {
        box->width.kind = SIZE_FIXED;
        box->width.size = box->height.kind == SIZE_FIXED ? box->height.size * width / height : width;
        if (box->height.kind == SIZE_FIT) {
            box->height.kind = SIZE_FIXED;
            box->height.size = height;
        }
    } else if (box->height.kind == SIZE_FIT) {
        box->height.kind = SIZE_FIXED;
        box->height.size = box->width.kind == SIZE_FIXED ? box->width.size * height / width : height;
    }
}

static bool read_box(Boxes *all, int number) {
    static const char *const ACROSS[] = { "left", "center", "right" }, *const DOWN[] = { "top", "middle", "bottom" };
    BoxLook     *look    = &all->looks[number];
    ArrangedBox *box     = &all->boxes[number];
    const Value *fields  = look->fields;
    bool         scrolls = is_true(&fields[FIELD_SCROLL]);
    SizeKind     usual   = scrolls || number == 0 ? SIZE_GROW : SIZE_FIT;
    box->is_row          = is_true(&fields[FIELD_ROW]);
    box->scrolls         = scrolls;
    box->padding         = number_or(&fields[FIELD_PADDING], 0);
    box->gap             = number_or(&fields[FIELD_GAP], 0);
    if (!read_size(&fields[FIELD_WIDTH], usual, number_or(&fields[FIELD_MIN_WIDTH], 0),
                   number_or(&fields[FIELD_MAX_WIDTH], 0), &box->width)) {
        return wrong(all, number, ".width must be a number, \"grow\" or \"fit\"");
    }
    if (!read_size(&fields[FIELD_HEIGHT], usual, number_or(&fields[FIELD_MIN_HEIGHT], 0),
                   number_or(&fields[FIELD_MAX_HEIGHT], 0), &box->height)) {
        return wrong(all, number, ".height must be a number, \"grow\" or \"fit\"");
    }
    if (!read_alignment(&fields[FIELD_ALIGN], ACROSS, &box->align)) {
        return wrong(all, number, ".align must be \"left\", \"center\" or \"right\"");
    }
    if (!read_alignment(&fields[FIELD_VALIGN], DOWN, &box->valign)) {
        return wrong(all, number, ".valign must be \"top\", \"middle\" or \"bottom\"");
    }
    look->radius = number_or(&fields[FIELD_RADIUS], 0);
    look->line   = number_or(&fields[FIELD_LINE], 1);
    look->size   = number_or(&fields[FIELD_SIZE], look->size);
    if (fields[FIELD_BOLD].kind == VALUE_BOOLEAN) {
        look->is_bold = fields[FIELD_BOLD].boolean;
    }
    if (!read_color(all, number, FIELD_BACKGROUND, "background", &look->background) ||
        !read_color(all, number, FIELD_HOVER, "hover", &look->hover) ||
        !read_color(all, number, FIELD_BORDER, "border", &look->border) ||
        !read_color(all, number, FIELD_COLOR, "color", &look->color)) {
        return false;
    }
    if (fields[FIELD_TEXT].kind == VALUE_TEXT) {
        if (fields[FIELD_BOXES].list.count > 0 || scrolls || fields[FIELD_PICTURE].kind == VALUE_OBJECT) {
            return wrong(all, number, " has a text, so it cannot have boxes or a picture, or scroll");
        }
        box->text    = fields[FIELD_TEXT].text;
        box->size    = look->size;
        box->is_bold = look->is_bold;
    } else if (fields[FIELD_PICTURE].kind == VALUE_OBJECT) {
        fit_picture(fields[FIELD_PICTURE].object, box);
    }
    return true;
}

// FNV-1a
static uint64_t mix(uint64_t key, const void *data, size_t size) {
    const uint8_t *bytes = data;
    for (size_t i = 0; i < size; i++) {
        key = (key ^ bytes[i]) * 0x100000001b3;
    }
    return key != 0 ? key : 1; // 0 is none
}

static bool read_boxes(Boxes *all, const Value *value, int parent, int number, uint64_t layout) {
    int box = all->count++;
    if (all->boxes == nullptr) { // Only counting
        for (size_t i = 0; i < value->list.items[FIELD_BOXES].list.count && all->count <= ARRANGE_BOXES_MAX; i++) {
            read_boxes(all, &value->list.items[FIELD_BOXES].list.items[i], box, 0, layout);
        }
        return true;
    }
    BoxLook     *look   = &all->looks[box];
    const Value *fields = value->list.items, *id = &fields[FIELD_ID];
    *look = (BoxLook){ .fields = fields, .number = number, .size = 16, .color = all->ui->style.text };
    if (parent >= 0) {
        look->size    = all->looks[parent].size;
        look->color   = all->looks[parent].color;
        look->is_bold = all->looks[parent].is_bold;
    } else {
        const Window *window = control_window(all->view->control);
        look->color          = window != nullptr ? window->style.text : look->color;
    }
    look->key = id->kind == VALUE_TEXT ? mix(mix(layout, "id", 2), id->text.data, id->text.length)
                                       : mix(parent >= 0 ? all->looks[parent].key : layout, &number, sizeof(number));
    all->boxes[box].parent = parent;
    if (!read_box(all, box)) {
        return false;
    }
    for (size_t i = 0; i < fields[FIELD_BOXES].list.count; i++) {
        if (!read_boxes(all, &fields[FIELD_BOXES].list.items[i], box, (int)i + 1, layout)) {
            return false;
        }
    }
    look->end = all->count;
    return true;
}

static int compare_keys(const void *a, const void *b) {
    const uint64_t *left = *(const uint64_t *const *)a, *right = *(const uint64_t *const *)b;
    return *left < *right ? -1 : *left > *right;
}

// They could not be told apart: which one is scrolled, and which place belongs to the id
static bool check_ids(const Boxes *all) {
    const uint64_t **keys  = arena_push(&all->call->app->call, (size_t)all->count * sizeof(*keys), alignof(uint64_t *));
    size_t           count = 0;
    if (keys == nullptr) {
        call_misuse(all->call, "no memory for this layout");
        return false;
    }
    for (int i = 0; i < all->count; i++) {
        if (all->looks[i].fields[FIELD_ID].kind == VALUE_TEXT) {
            keys[count++] = &all->looks[i].key;
        }
    }
    qsort(keys, count, sizeof(*keys), compare_keys);
    for (size_t i = 1; i < count; i++) {
        if (*keys[i] == *keys[i - 1]) {
            const BoxLook *look = (const BoxLook *)((const char *)keys[i] - offsetof(BoxLook, key));
            Text           id   = look->fields[FIELD_ID].text;
            call_misuse(all->call, "two boxes have the id \"%.*s\"", id.length < 100 ? (int)id.length : 100, id.data);
            return false;
        }
    }
    return true;
}

// ---- Arranging

static bool measure(void *user, Text text, double size, bool is_bold, double result[static 2]) {
    Ui       *ui    = user;
    Arena    *arena = &ui->app->call;
    size_t    mark  = arena->used;
    WideText  wide  = wide_from_any(arena, text);
    TextStyle style = { .size = (float)size, .is_bold = is_bold };
    Layout   *layout =
        wide.data != nullptr ? layout_create_styled(ui->renderer, &style, wide.data, wide.length) : nullptr;
    result[0] = (double)layout_width(layout);
    result[1] = (double)layout_height(layout);
    arena_reset(arena, mark);
    if (layout == nullptr) {
        return false;
    }
    layout_destroy(layout);
    return true;
}

static bool arrange(const Boxes *all, Arrangement *arrangement) {
    Ui         *ui = all->ui;
    const char *reason;
    int         box;
    if (ui->arranger == nullptr) {
        ui->arranger = arranger_create(ui->app);
        if (ui->arranger == nullptr) {
            call_misuse(all->call, "no memory for a layout");
            return false;
        }
        arranger_begin_frame(ui->arranger);
    }
    if (!arranger_run(ui->arranger, arrangement, measure, ui, &ui->app->call, &reason, &box)) {
        return refused(all, box >= 0 ? box : 0, reason);
    }
    for (int i = 0; i < arrangement->line_count; i++) { // Those of a box follow each other
        BoxLook *look    = &all->looks[arrangement->lines[i].box];
        look->first_line = look->line_count == 0 ? i : look->first_line;
        look->line_count++;
    }
    return true;
}

// Where everything is, now that it is known how far it can be scrolled
static void place_boxes(const Boxes *all) {
    for (int i = 0; i < all->count; i++) {
        const ArrangedBox *box    = &all->boxes[i];
        BoxLook           *look   = &all->looks[i];
        const BoxLook     *around = box->parent >= 0 ? &all->looks[box->parent] : nullptr;
        double             up = around != nullptr ? all->boxes[box->parent].y - around->place[1] + around->scroll : 0;
        if (box->scrolls) {
            look->scroll = fmin(canvas_box_scroll(all->view, look->key), box->content_height - box->box_height);
        }
        look->place[0] = box->x;
        look->place[1] = box->y - up;
        look->place[2] = box->box_width;
        look->place[3] = box->box_height;
    }
}

// ---- Drawing

// Edges between pixels would look blurred
static void snap(const double from[static 4], double scale, double to[static 4]) {
    for (int i = 0; i < 2; i++) {
        double low = from[i], high = from[i] + from[i + 2];
        if (scale > 1e-3) {
            low  = round(low * scale) / scale;
            high = round(high * scale) / scale;
        }
        to[i]     = low;
        to[i + 2] = fmax(high - low, 0);
    }
}

static bool draw_box(const Boxes *all, int number, const Arrangement *arrangement, const char **reason) {
    const BoxLook *look    = &all->looks[number];
    const Value   *picture = &look->fields[FIELD_PICTURE];
    Draw          *draw    = all->draw;
    bool           is_hot  = look->hover != 0 && canvas_box_is_hovered(all->view, look->key);
    uint32_t       color   = is_hot ? look->hover : look->background;
    double         at[4], scale = (double)draw_scale_of(draw);
    snap(look->place, scale, at);
    if (color != 0 && !draw_rect(draw, at, look->radius, 0, color, reason)) {
        return false;
    }
    if (picture->kind == VALUE_OBJECT) {
        double padding   = round(all->boxes[number].padding);
        double all_of[4] = { 0, 0, picture_width(picture->object), picture_height(picture->object) };
        double in[4] = { at[0] + padding, at[1] + padding, fmax(at[2] - 2 * padding, 0), fmax(at[3] - 2 * padding, 0) };
        if (!draw_picture(draw, picture->object, all_of, in, 0xFFFFFFFF, reason)) {
            return false;
        }
    }
    if (look->border != 0 && look->line > 0 && !draw_rect(draw, at, look->radius, look->line, look->border, reason)) {
        return false;
    }
    for (int i = look->first_line; i < look->first_line + look->line_count; i++) {
        const ArrangedLine *line  = &arrangement->lines[i];
        TextStyle           style = { .size = (float)look->size, .is_bold = look->is_bold };
        if (!painter_write(all->ui, draw, line->text, &style, line->x, line->y - all->boxes[number].y + look->place[1],
                           look->color, reason)) {
            return false;
        }
    }
    return true;
}

static bool draw_thumb(const Boxes *all, int number, const char **reason) {
    constexpr double WIDTH_OF = 4, SHORTEST = 16;
    const BoxLook   *look    = &all->looks[number];
    const double    *at      = look->place;
    double           content = all->boxes[number].content_height;
    if (content <= at[3] + 0.5 || at[3] < 2 * SHORTEST) {
        return true;
    }
    double height  = fmax(at[3] * at[3] / content, SHORTEST);
    double thumb[] = { at[0] + at[2] - WIDTH_OF - 2, at[1] + (at[3] - height) * look->scroll / (content - at[3]),
                       WIDTH_OF, height };
    return draw_rect(all->draw, thumb, WIDTH_OF / 2, 0, (look->color & 0xFFFFFF) | 0x60000000, reason);
}

static void add_live(const Boxes *all, int number, LiveBox *live, int *numbers, int *count) {
    const BoxLook *look   = &all->looks[number];
    int            parent = all->boxes[number].parent, around = parent >= 0 ? numbers[parent] : -1;
    double         most    = all->boxes[number].scrolls ? all->boxes[number].content_height - look->place[3] : 0;
    LiveBox        box     = { .key        = look->key,
                               .parent     = around,
                               .clip       = draw_visible(all->draw),
                               .on_click   = look->fields[FIELD_ON_CLICK].callback,
                               .has_hover  = look->hover != 0,
                               .scroll     = look->scroll,
                               .scroll_max = fmax(most, 0) };
    bool           is_live = box.on_click != 0 || box.has_hover || most > 0 || look->background != 0 ||
                             look->fields[FIELD_PICTURE].kind == VALUE_OBJECT;
    memcpy(box.place, look->place, sizeof(box.place));
    // One that cannot be seen still has a function, which somebody has to own
    if (is_live && !draw_from_pixels(all->draw, box.from_pixels)) {
        box.clip = (PixelBox){};
    }
    numbers[number] = is_live ? *count : around;
    if (is_live) {
        live[(*count)++] = box;
    }
}

// What scrolls cuts off what is in it
static bool draw_boxes(const Boxes *all, const Arrangement *arrangement, LiveBox *live, int *numbers, int *live_count) {
    int         scrolled[NESTED_MAX], depth = 0, box = 0;
    const char *reason = nullptr;
    bool        ok     = true;
    for (int i = 0; i <= all->count && ok; i++) {
        while (depth > 0 && ok && (i == all->count || i >= all->looks[scrolled[depth - 1]].end)) {
            box = scrolled[--depth];
            ok  = draw_pop(all->draw, &reason) && draw_thumb(all, box, &reason);
        }
        if (i == all->count || !ok) {
            break;
        }
        box = i;
        add_live(all, i, live, numbers, live_count);
        const double *at  = all->looks[i].place;
        const double *cut = depth > 0 ? all->looks[scrolled[depth - 1]].place : nullptr;
        if (cut == nullptr || (at[1] < cut[1] + cut[3] && at[1] + at[3] > cut[1])) {
            ok = draw_box(all, i, arrangement, &reason);
        }
        if (all->boxes[i].scrolls && ok) {
            double inside[4];
            snap(at, (double)draw_scale_of(all->draw), inside);
            ok = draw_push(all->draw, &reason);
            if (ok) {
                scrolled[depth++] = i;
                ok                = draw_clip(all->draw, inside, &reason);
            }
        }
    }
    while (depth-- > 0) {
        const char *ignored;
        draw_pop(all->draw, &ignored);
    }
    return ok || refused(all, box, reason);
}

// ---- The function

static bool return_places(const Boxes *all) {
    Arena *arena = &all->call->app->call;
    size_t count = 0;
    for (int i = 0; i < all->count; i++) {
        count += all->looks[i].fields[FIELD_ID].kind == VALUE_TEXT;
    }
    Value *items = arena_push(arena, count * 2 * sizeof(Value), alignof(Value));
    Value *next  = items;
    for (int i = 0; i < all->count && next != nullptr; i++) {
        const Value *id = &all->looks[i].fields[FIELD_ID];
        if (id->kind != VALUE_TEXT) {
            continue;
        }
        Value *numbers = arena_push(arena, 4 * sizeof(Value), alignof(Value));
        char  *name    = arena_push(arena, id->text.length + 1, 1);
        if (numbers == nullptr || name == nullptr) {
            next = nullptr;
            break;
        }
        memcpy(name, id->text.data, id->text.length);
        for (int j = 0; j < 4; j++) {
            numbers[j] = value_number(all->looks[i].place[j]);
        }
        *next++ = value_text((Text){ name, id->text.length });
        *next++ = value_list(VALUE_RECORD, numbers, 4);
    }
    all->call->result = value_list(VALUE_MAP, items, count * 2);
    return next != nullptr;
}

CallStatus painter_layout(Call *call) {
    Arena       *arena     = &call->app->call;
    const Value *arguments = call->arguments;
    Boxes        all       = { .call = call, .ui = ui_of(call->app), .draw = arguments[0].object };
    all.view               = canvas_of_draw(all.ui, all.draw);
    if (all.view == nullptr) {
        return call_misuse(call, "the frame is over");
    }
    read_boxes(&all, &arguments[1], -1, 0, 0);
    if (all.count > ARRANGE_BOXES_MAX) {
        return call_misuse(call, "a layout has at most 2,000 boxes and 8,000 lines");
    }
    size_t   count   = (size_t)all.count;
    LiveBox *live    = arena_push(arena, count * sizeof(LiveBox), alignof(LiveBox));
    int     *numbers = arena_push(arena, count * sizeof(int), alignof(int)); // Of the boxes among those that are live
    all.boxes        = arena_push(arena, count * sizeof(ArrangedBox), alignof(ArrangedBox));
    all.looks        = arena_push(arena, count * sizeof(BoxLook), alignof(BoxLook));
    if (live == nullptr || numbers == nullptr || all.boxes == nullptr || all.looks == nullptr) {
        return call_misuse(call, "no memory for this layout");
    }
    Frame  frame = draw_frame(all.draw);
    double x = number_or(&arguments[2], 0), y = number_or(&arguments[3], 0);
    double width  = number_or(&arguments[4], fmax((double)frame.width - x, 0));
    double height = number_or(&arguments[5], fmax((double)frame.height - y, 0));
    if (!(fabs(x) <= ARRANGE_SIZE_MAX && fabs(y) <= ARRANGE_SIZE_MAX)) {
        return call_misuse(call, "places must be between -1,000,000 and 1,000,000");
    }
    int      layout     = all.view->layouts + 1;
    int      live_count = 0;
    uint64_t key        = mix(0xcbf29ce484222325, &layout, sizeof(layout));
    all.count           = 0;
    if (!read_boxes(&all, &arguments[1], -1, 0, key) || !check_ids(&all)) {
        return CALL_MISUSE;
    }
    Arrangement arrangement = { .boxes = all.boxes, .count = all.count, .width = width, .height = height };
    if (!arrange(&all, &arrangement)) {
        return CALL_MISUSE;
    }
    for (int i = 0; i < all.count; i++) {
        all.boxes[i].x += x;
        all.boxes[i].y += y;
    }
    for (int i = 0; i < arrangement.line_count; i++) {
        arrangement.lines[i].x += x;
        arrangement.lines[i].y += y;
    }
    place_boxes(&all);
    if (!draw_boxes(&all, &arrangement, live, numbers, &live_count)) {
        return CALL_MISUSE;
    }
    // Last, because after this the canvas owns the functions
    if (!return_places(&all) || !canvas_boxes_add(all.view, live, live_count)) {
        return call_misuse(call, "no memory for this layout");
    }
    all.view->layouts = layout;
    return CALL_OK;
}
