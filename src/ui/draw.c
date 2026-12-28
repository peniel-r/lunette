#include "ui/ui.h"

#include <math.h>
#include <stdio.h>

constexpr float RADIUS = 6, RADIUS_SMALL = 4; // Of buttons and fields, and of what is small or inside of another corner

// ---- Pieces

typedef struct {
    Window      *window;
    Surface     *surface;
    const Style *style;
    Ui          *ui;
} Canvas;

static uint32_t with_opacity(uint32_t color, float opacity) {
    return (color & 0xFFFFFF) | (uint32_t)(opacity * 255) << 24;
}

static Box shrink(Box box, float by) {
    return (Box){ box.x + by, box.y + by, box.width - 2 * by, box.height - 2 * by };
}

typedef enum { AT_START, AT_CENTER, AT_END } Align;

static void draw_layout(const Canvas *c, const Layout *layout, Box box, Align align, uint32_t color) {
    float x = (box.width - layout_width(layout)) * (float)align / 2;
    surface_layout(c->surface, layout, roundf(box.x + (x > 0 ? x : 0)),
                   roundf(box.y + (box.height - layout_height(layout)) / 2), color);
}

static void draw_text(const Canvas *c, Font font, WideText text, Box box, Align align, uint32_t color) {
    if (text.length > 0 && box.width > 0) {
        Layout *layout = layout_create(c->ui->renderer, font, text.data, text.length, box.width, LAYOUT_SHORTENED);
        draw_layout(c, layout, box, align, color);
        layout_destroy(layout);
    }
}

static void draw_icon(const Canvas *c, wchar_t icon, Box box, uint32_t color) {
    draw_text(c, FONT_ICON, (WideText){ &icon, 1 }, box, AT_CENTER, color);
}

typedef struct {
    bool is_enabled, is_hot, is_pressed, is_focused;
} State;

static State state_of(const Canvas *c, const Control *control) {
    const Window *window = c->window;
    bool          is_hot = window->hot == control && (window->dragged == nullptr || window->dragged == control);
    return (State){ .is_enabled = control_is_enabled(control),
                    .is_hot     = is_hot,
                    .is_pressed = is_hot && window->dragged == control && window->drag == DRAG_PRESS,
                    .is_focused = window->focus == control && window->is_active };
}

static uint32_t text_color(const Canvas *c, State state) {
    return state.is_enabled ? c->style->text : c->style->disabled;
}

// Of what shows a value. A contrast theme decides all colors
static uint32_t value_color(const Canvas *c, const Control *control, State state) {
    return !state.is_enabled                              ? c->style->disabled
           : control->has_color && !c->style->is_contrast ? control->color
                                                          : c->style->accent;
}

// Behind it, where a value could still come. Lets the background through, whatever that is
static uint32_t rest_color(const Canvas *c) {
    return c->style->is_contrast ? c->style->mark : with_opacity(c->style->text, 0.15f);
}

// ---- Motion

constexpr float SWITCH_WIDTH = 40, SWITCH_INSET = 4, KNOB = 12;

static bool wants_motion(const Canvas *c) {
    BOOL is_on = FALSE;
    if (c->ui->motion != 0) {
        return c->ui->motion > 0;
    }
    return !c->style->is_contrast && SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &is_on, 0) && is_on;
}

static double seconds_since(LONGLONG *last) {
    LARGE_INTEGER now, frequency;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    double seconds = (double)(now.QuadPart - *last) / (double)frequency.QuadPart;
    *last          = now.QuadPart;
    return seconds;
}

// The others look the same under the pointer, and nothing has to be drawn again for them
static bool shows_hover(const Control *control) {
    return control->kind == CONTROL_BUTTON || control->kind == CONTROL_SWITCH || control->kind == CONTROL_CHECK ||
           control->kind == CONTROL_CHOICE || control->kind == CONTROL_SLIDER || control->kind == CONTROL_MENU;
}

// Besides the ring
static bool shows_active(const Control *control) {
    return control->kind == CONTROL_INPUT || control->kind == CONTROL_EDITOR || control->kind == CONTROL_MENU;
}

// Goes one step towards the present state, or there at once if `seconds` is below 0. True if it has not arrived.
// What happens to a control can be turned around at any time, so there is no list of animations that run
static bool move_control(const Canvas *c, Control *control, float seconds) {
    constexpr float WAY     = SWITCH_WIDTH - 2 * SWITCH_INSET - KNOB;
    Motion         *m       = &control->motion;
    State           state   = state_of(c, control);
    bool            hot     = state.is_enabled && state.is_hot && shows_hover(control);
    bool            pressed = hot && state.is_pressed, active = state.is_focused && shows_active(control);
    bool            rings = state.is_focused && c->window->shows_focus;
    float           on    = control->is_on ? 1 : 0;
    size_t          part  = state.is_hot ? c->window->hot_part : 0;
    bool            stays = seconds < 0 || !state.is_enabled || m->frame == 0 || m->frame + 1 != c->window->frame;
    m->frame              = c->window->frame;
    if (stays) {
        *m = (Motion){ .hot      = hot ? 1 : 0,
                       .pressed  = pressed ? 1 : 0,
                       .active   = active ? 1 : 0,
                       .ring     = rings ? 1 : 0,
                       .on       = on,
                       .knob     = { .value = on, .target = on, .rate = spring_rate(motion_seconds(WAY)) },
                       .part     = part,
                       .part_hot = part > 0 ? 1 : 0,
                       .frame    = m->frame };
        return false;
    }
    m->part_hot    = part == m->part ? m->part_hot : 0;
    m->part        = part;
    m->part_hot    = fade_step(m->part_hot, part > 0, seconds);
    m->hot         = fade_step(m->hot, hot, seconds);
    m->pressed     = fade_step(m->pressed, pressed, seconds);
    m->active      = fade_step(m->active, active, seconds);
    m->ring        = fade_step(m->ring, rings, seconds);
    m->on          = fade_step(m->on, control->is_on, seconds);
    m->knob.target = on;
    spring_step(&m->knob, seconds);
    if (fabsf(m->knob.value - on) < 0.5f / WAY && fabsf(m->knob.velocity) < 10 / WAY) {
        m->knob.value    = on;
        m->knob.velocity = 0;
    }
    return m->hot != (hot ? 1 : 0) || m->pressed != (pressed ? 1 : 0) || m->active != (active ? 1 : 0) ||
           m->ring != (rings ? 1 : 0) || m->on != on || m->knob.value != on || (part > 0 && m->part_hot != 1);
}

static void draw_focus(const Canvas *c, const Control *control, Box box, float radius) {
    constexpr float DISTANCE = 3, WIDTH = 2;
    if (control->motion.ring > 0) {
        surface_outline(c->surface, shrink(box, -DISTANCE), radius + DISTANCE, WIDTH,
                        with_opacity(c->style->focus, control->motion.ring));
    }
}

// Over what has the accent color
static void draw_light(const Canvas *c, const Control *control, Box box, float radius) {
    float light = 0.15f * (control->motion.hot + control->motion.pressed);
    if (light > 0 && !c->style->is_contrast) {
        surface_fill(c->surface, box, radius, with_opacity(c->style->background, light));
    }
}

// Behind a row or a tab, which has nothing until the pointer is there. Goes with any background
static void draw_hover(const Canvas *c, Box box, float radius, float part) {
    if (part > 0 && c->style->is_contrast) {
        surface_outline(c->surface, box, radius, 1, c->style->accent);
    } else if (part > 0) {
        surface_fill(c->surface, box, radius, with_opacity(c->style->text, 0.08f * part));
    }
}

// Behind a button, and with `is_field` behind an input
static void draw_plate(const Canvas *c, const Control *control, Box box, bool is_field) {
    const Style  *style = c->style;
    const Motion *m     = &control->motion;
    uint32_t      fill  = color_mix(color_mix(style->control, style->hovered, m->hot), style->pressed, m->pressed);
    surface_fill(c->surface, box, RADIUS, is_field ? style->field : fill);
    surface_outline(c->surface, box, RADIUS, 1, style->is_contrast && m->hot > 0 ? style->accent : style->border);
}

static void draw_title(const Canvas *c, Control *control, State state) {
    Box body = control_body(control);
    if (body.y > control->box.y) {
        Layout *title = control_label(control, control->box.width);
        surface_layout(c->surface, title, control->box.x, control->box.y, text_color(c, state));
    }
}

static void draw_scroll_bar(const Canvas *c, Control *control) {
    Box   view;
    float content;
    if (control_scroller(control, &view, &content) && content > view.height) {
        if (control->kind != CONTROL_COLUMN) {
            Box body = control_body(control);
            view     = (Box){ body.x, view.y, body.width, view.height };
        }
        surface_fill(c->surface, scroll_thumb(view, content, control->offset), 3, c->style->mark);
    }
}

// ---- Controls

// The main button, and one that is on
static bool is_filled(const Control *control, State state) {
    return control->kind == CONTROL_BUTTON && state.is_enabled && (control->is_default || control->is_on);
}

typedef struct {
    uint32_t color;
    bool     is_only; // Also instead of the colors in the file, which nobody has chosen for what is behind it now
} IconLook;

static IconLook icon_look(const Canvas *c, const Control *control, State state) {
    const Style *style      = c->style;
    bool         on_accent  = is_filled(control, state);
    bool         has_chosen = control->has_color && state.is_enabled && !style->is_contrast;
    return (IconLook){ .color   = on_accent    ? style->on_accent
                                  : has_chosen ? control->color
                                               : text_color(c, state),
                       .is_only = on_accent || !state.is_enabled || style->is_contrast };
}

// Before the window is drawn, because an image needs the renderer for itself
static void prepare_icon(const Canvas *c, Control *control) {
    uint32_t color = icon_look(c, control, state_of(c, control)).color;
    int      size  = (int)lroundf(control_icon_size(control) * c->window->dpi / 96);
    if (control->drawing != nullptr && control->drawing_px == size && control->drawing_color == color) {
        return;
    }
    image_destroy(control->drawing);
    control->drawing       = icon_draw(control->icon, c->ui->renderer, color, size);
    control->drawing_px    = size;
    control->drawing_color = color;
}

static void draw_drawing(const Canvas *c, const Control *control, State state, Box box) {
    IconLook look = icon_look(c, control, state);
    surface_image(c->surface, control->drawing, box, look.color, look.is_only);
}

// The icon and the text stand in the middle together
static void draw_face(const Canvas *c, Control *control, State state, uint32_t color) {
    Box     inside = shrink(control->box, 8);
    float   icon   = control_icon_width(control);
    Layout *label  = control_label(control, inside.width - icon);
    float   left   = (inside.width - icon - layout_width(label)) / 2;
    inside.x += left > 0 ? left : 0;
    if (icon > 0) {
        draw_drawing(c, control, state, (Box){ inside.x, inside.y, control_icon_size(control), inside.height });
    }
    draw_layout(c, label, (Box){ inside.x + icon, inside.y, layout_width(label), inside.height }, AT_START, color);
}

static void draw_button(const Canvas *c, Control *control, State state) {
    float on = !state.is_enabled ? 0 : control->is_default ? 1 : control->motion.on;
    if (on < 1) {
        draw_plate(c, control, control->box, false);
    }
    if (on > 0) {
        surface_fill(c->surface, control->box, RADIUS, with_opacity(c->style->accent, on));
        draw_light(c, control, control->box, RADIUS);
    }
    draw_face(c, control, state, is_filled(control, state) ? c->style->on_accent : text_color(c, state));
    draw_focus(c, control, control->box, RADIUS);
}

static void draw_mark(const Canvas *c, Control *control, State state) {
    constexpr float   GAP = 10, SIZE = 20;
    constexpr wchar_t CHECK     = 0xE73E;
    const Style      *style     = c->style;
    const Motion     *m         = &control->motion;
    bool              is_switch = control->kind == CONTROL_SWITCH;
    float             width = is_switch ? SWITCH_WIDTH : SIZE, radius = is_switch ? SIZE / 2 : RADIUS_SMALL;
    Box               at  = { control->box.x, control->box.y + roundf((control->box.height - SIZE) / 2), width, SIZE };
    uint32_t          off = state.is_enabled ? style->mark : style->disabled;
    uint32_t          on  = state.is_enabled ? style->accent : style->disabled;
    uint32_t          on_that = (state.is_enabled ? style->on_accent : style->background) | 0xFF000000;
    if (m->on < 1) {
        surface_fill(c->surface, at, radius, color_mix(style->control, style->hovered, m->hot));
        surface_outline(c->surface, at, radius, 1, off);
    }
    if (m->on > 0) {
        surface_fill(c->surface, at, radius, with_opacity(on, m->on));
        draw_light(c, control, at, radius);
    }
    if (is_switch) {
        float x = at.x + SWITCH_INSET + (width - 2 * SWITCH_INSET - KNOB) * m->knob.value;
        surface_fill(c->surface, (Box){ x, at.y + SWITCH_INSET, KNOB, KNOB }, KNOB / 2, color_mix(off, on_that, m->on));
    } else if (m->on > 0) {
        draw_icon(c, CHECK, at, with_opacity(on_that, m->on));
    }
    Box text = { at.x + width + GAP, control->box.y, control->box.width - width - GAP, control->box.height };
    draw_layout(c, control_label(control, text.width), text, AT_START, text_color(c, state));
    draw_focus(c, control, control->box, RADIUS_SMALL);
}

static void draw_choice(const Canvas *c, Control *control, State state) {
    constexpr wchar_t ARROW = 0xE70D;
    Box               body  = control_body(control);
    WideText          text = control->selected > 0 ? strings_at(&control->items, control->selected - 1) : control->hint;
    draw_title(c, control, state);
    draw_plate(c, control, body, false);
    draw_text(c, FONT_BODY, text, (Box){ body.x + 11, body.y, body.width - 40, body.height }, AT_START,
              control->selected > 0 || !state.is_enabled ? text_color(c, state) : c->style->dim);
    draw_icon(c, ARROW, (Box){ body.x + body.width - 30, body.y, 24, body.height }, text_color(c, state));
    draw_focus(c, control, body, RADIUS);
}

WideText slider_text(const Control *slider, wchar_t buffer[static 32]) {
    int length = swprintf(buffer, 32, L"%.6g", slider->value);
    return (WideText){ buffer, length > 0 ? (size_t)length : 0 };
}

static void draw_slider(const Canvas *c, Control *control, State state) {
    constexpr float SIZE  = 20;
    const Style    *style = c->style;
    Box             track = slider_track(control), body = control_body(control);
    float           done  = track.width * slider_place(control);
    uint32_t        color = value_color(c, control, state);
    draw_title(c, control, state);
    if (body.y > control->box.y && control->kind == CONTROL_SLIDER) {
        wchar_t buffer[32];
        draw_text(c, FONT_BODY, slider_text(control, buffer),
                  (Box){ control->box.x, control->box.y, control->box.width, c->ui->line }, AT_END, style->dim);
    }
    surface_fill(c->surface, track, track.height / 2,
                 style->is_contrast   ? style->background
                 : control->has_color ? rest_color(c)
                                      : style->mark);
    if (style->is_contrast) {
        surface_outline(c->surface, track, track.height / 2, 1, style->mark);
    }
    surface_fill(c->surface, (Box){ track.x, track.y, done, track.height }, track.height / 2, color);
    if (control->kind == CONTROL_SLIDER) {
        Box thumb = { track.x + done - SIZE / 2, body.y + (body.height - SIZE) / 2, SIZE, SIZE };
        surface_fill(c->surface, thumb, SIZE / 2, style->control);
        surface_outline(c->surface, thumb, SIZE / 2, 1, style->border);
        surface_fill(c->surface, shrink(thumb, 5 - control->motion.hot), SIZE / 2, color);
        draw_focus(c, control, shrink(body, 4), RADIUS_SMALL);
    }
}

static void draw_graph(const Canvas *c, const Control *control, State state) {
    constexpr float  LINE = 1.5f, GAP = 2;
    constexpr size_t MOST = 1000;
    Point            points[MOST];
    size_t           count = control->value_count, room = control->value_max;
    float            most  = (float)control->most;
    uint32_t         color = value_color(c, control, state);
    Box              box   = control->box;
    for (size_t i = 0; i < count && control->most == 0; i++) {
        most = control->values[i] > most ? control->values[i] : most;
    }
    surface_clip(c->surface, box);
    float bottom = box.y + box.height, height = box.height - LINE;
    float step = control->has_bars ? (box.width + GAP) / (float)room : box.width / (float)(room - 1);
    for (size_t i = 0; i < count; i++) {
        float part = most > 0 ? control->values[i] / most : 0;
        float y    = bottom - LINE / 2 - height * (part < 1 ? part : 1);
        points[i]  = (Point){ box.x + step * (float)(room - count + i), y };
    }
    for (size_t i = 0; i < count && control->has_bars; i++) {
        Box bar = { points[i].x, box.y, step - GAP, box.height };
        surface_fill(c->surface, bar, 2, rest_color(c));
        bar.y      = points[i].y - LINE / 2;
        bar.height = bottom - bar.y;
        surface_fill(c->surface, bar, 2, color);
    }
    if (!control->has_bars) {
        surface_fill(c->surface, (Box){ box.x, bottom - 1, box.width, 1 }, 0, rest_color(c));
        surface_curve(c->surface, points, count, bottom, LINE, color, with_opacity(color, 0.2f));
    }
    surface_unclip(c->surface);
}

static void draw_ring(const Canvas *c, Control *control, State state) {
    Box   box  = control->box;
    float size = box.width < box.height ? box.width : box.height, thickness = size / 12;
    Box   ring = { box.x + (box.width - size) / 2, box.y + (box.height - size) / 2, size, size };
    surface_arc(c->surface, ring, 1, thickness, rest_color(c));
    surface_arc(c->surface, ring, slider_place(control), thickness, value_color(c, control, state));
    draw_layout(c, control_label(control, size), ring, AT_CENTER, text_color(c, state));
}

static void draw_edit(const Canvas *c, Control *control, State state) {
    constexpr size_t LINES = 100; // More are not on a screen
    const Style     *style = c->style;
    Box              body = control_body(control), inside = edit_box(control);
    bool             is_down = control->kind == CONTROL_EDITOR;
    float            x = inside.x - (is_down ? 0 : control->offset), y = inside.y - (is_down ? control->offset : 0);
    size_t           from, to, count = 0;
    Box              lines[LINES];
    draw_title(c, control, state);
    draw_plate(c, control, body, true);
    if (state.is_enabled) { // Its edge has to be seen, since only that says where one can write
        surface_outline(c->surface, body, RADIUS, 1, style->mark);
    }
    if (control->motion.active > 0) {
        surface_outline(c->surface, body, RADIUS, 2, with_opacity(style->accent, control->motion.active));
    }
    surface_clip(c->surface, (Box){ inside.x - 1, inside.y - 1, inside.width + 2, inside.height + 2 });
    if (control->edit.length == 0) {
        Layout *hint = layout_create(c->ui->renderer, FONT_BODY, control->hint.data, control->hint.length, inside.width,
                                     is_down ? LAYOUT_WRAPPED : LAYOUT_SHORTENED);
        surface_layout(c->surface, hint, x, y, state.is_enabled ? style->dim : style->disabled);
        layout_destroy(hint);
    }
    Layout *text = control_content(control);
    edit_selection(&control->edit, &from, &to);
    if (from != to && window_is_typing(c->window, control)) {
        // Only what can be seen: a long text has more lines than there is room for
        size_t first = layout_nearest(text, 0, is_down ? control->offset : 0);
        size_t last  = is_down ? layout_nearest(text, 1e6f, control->offset + inside.height) + 1 : to;
        count        = layout_selection(text, from > first ? from : first, to < last ? to : last, lines, LINES);
    }
    for (size_t i = 0; i < count; i++) {
        lines[i].x += x;
        lines[i].y += y;
        surface_fill(c->surface, lines[i], 0,
                     style->is_contrast ? style->selection : with_opacity(style->accent, 0.4f));
    }
    surface_layout(c->surface, text, x, y, text_color(c, state));
    for (size_t i = 0; i < count && style->is_contrast; i++) { // Its text has another color there
        surface_clip(c->surface, lines[i]);
        surface_layout(c->surface, text, x, y, style->on_selection);
        surface_unclip(c->surface);
    }
    if (state.is_focused && c->window->blinks % 2 == 0) {
        Box caret = layout_caret(text, control->edit.caret);
        surface_fill(c->surface,
                     (Box){ roundf(x + caret.x), y + caret.y, 1, caret.height > 0 ? caret.height : c->ui->line }, 0,
                     style->text);
    }
    surface_unclip(c->surface);
}

static void draw_row(const Canvas *c, Control *control, State state, size_t row, Box at) {
    constexpr float PADDING     = 11;
    const Style    *style       = c->style;
    bool            is_selected = control->selected == row + 1;
    uint32_t        color       = !state.is_enabled ? style->disabled : is_selected ? style->on_selection : style->text;
    Box             plate       = { at.x + 4, at.y + 1, at.width - 8, at.height - 2 };
    if (is_selected) {
        surface_fill(c->surface, plate, RADIUS_SMALL, state.is_enabled ? style->selection : style->pressed);
    } else if (control->motion.part == row + 1) {
        draw_hover(c, plate, RADIUS_SMALL, control->motion.part_hot);
    }
    if (control->kind == CONTROL_LIST) {
        draw_text(c, FONT_BODY, strings_at(&control->items, row),
                  (Box){ at.x + PADDING, at.y, at.width - 2 * PADDING, at.height }, AT_START, color);
        return;
    }
    size_t width = control->titles.count;
    for (size_t i = 0; i < width; i++) {
        float column = column_width(control, i);
        draw_text(c, FONT_BODY, strings_at(&control->items, row * width + i),
                  (Box){ at.x + PADDING, at.y, column - 2 * PADDING, at.height },
                  control->columns[i].is_right ? AT_END : AT_START, color);
        at.x += column;
    }
}

static void draw_list(const Canvas *c, Control *control, State state) {
    constexpr float PADDING = 11;
    const Style    *style   = c->style;
    Box             body    = control_body(control), view;
    float           content, height = list_row_height(c->ui);
    draw_title(c, control, state);
    surface_fill(c->surface, body, RADIUS, style->field);
    surface_outline(c->surface, body, RADIUS, 1, style->border);
    control_scroller(control, &view, &content);
    if (control->kind == CONTROL_TABLE) {
        Box at = { body.x, body.y, 0, height };
        for (size_t i = 0; i < control->titles.count; i++) {
            at.width = column_width(control, i);
            draw_text(c, FONT_STRONG, strings_at(&control->titles, i),
                      (Box){ at.x + PADDING, at.y, at.width - 2 * PADDING, at.height },
                      control->columns[i].is_right ? AT_END : AT_START, text_color(c, state));
            at.x += at.width;
        }
        surface_fill(c->surface, (Box){ body.x + 1, body.y + height - 1, body.width - 2, 1 }, 0, style->border);
    }
    surface_clip(c->surface, view);
    size_t count = control_rows(control);
    for (size_t row = (size_t)(control->offset / height); row < count; row++) {
        Box at = { view.x, view.y + height * (float)row - control->offset, view.width, height };
        if (at.y >= view.y + view.height) {
            break;
        }
        draw_row(c, control, state, row, at);
    }
    surface_unclip(c->surface);
    draw_scroll_bar(c, control);
    draw_focus(c, control, body, RADIUS);
}

static void draw_tabs(const Canvas *c, Control *control, State state) {
    for (size_t i = 0; i < control->items.count; i++) {
        Box  box         = tab_box(control, i);
        bool is_selected = control->selected == i + 1;
        if (!is_selected && control->motion.part == i + 1) {
            draw_hover(c, shrink(box, 3), RADIUS_SMALL, control->motion.part_hot);
        }
        draw_text(c, FONT_BODY, strings_at(&control->items, i), (Box){ box.x + 12, box.y, box.width, box.height },
                  AT_START,
                  is_selected        ? text_color(c, state)
                  : state.is_enabled ? c->style->dim
                                     : c->style->disabled);
        if (is_selected) {
            surface_fill(c->surface, (Box){ box.x + 12, box.y + box.height - 3, box.width - 24, 3 }, 1.5f,
                         state.is_enabled ? c->style->accent : c->style->disabled);
            draw_focus(c, control, shrink(box, 3), RADIUS_SMALL);
        }
    }
}

static void draw_menu(const Canvas *c, Control *control, State state) {
    const Motion *m = &control->motion;
    if (c->style->is_contrast && (state.is_hot || state.is_focused)) {
        surface_fill(c->surface, shrink(control->box, 3), RADIUS_SMALL, c->style->selection);
    } else {
        draw_hover(c, shrink(control->box, 3), RADIUS_SMALL, m->hot > m->active ? m->hot : m->active);
    }
    draw_layout(c, control_label(control, control->box.width), control->box, AT_CENTER,
                !state.is_enabled                                             ? c->style->disabled
                : c->style->is_contrast && (state.is_hot || state.is_focused) ? c->style->on_selection
                                                                              : c->style->text);
    draw_focus(c, control, shrink(control->box, 5), RADIUS_SMALL);
}

// Content in a window of frost. The lines are where it ends inside of the window
static void draw_group(const Canvas *c, const Control *group) {
    const Box box = group->box, all = c->window->root->box;
    if (!group->is_pastel) {
        return;
    }
    surface_fill(c->surface, box, 0, c->style->pastel);
    if (box.y > all.y) {
        surface_fill(c->surface, (Box){ box.x, box.y, box.width, 1 }, 0, c->style->border);
    }
    if (box.y + box.height < all.y + all.height) {
        surface_fill(c->surface, (Box){ box.x, box.y + box.height - 1, box.width, 1 }, 0, c->style->border);
    }
}

static void draw_control(const Canvas *c, Control *control) {
    State state = state_of(c, control);
    switch (control->kind) {
        case CONTROL_COLUMN:
        case CONTROL_ROW:
            draw_group(c, control);
            break;
        case CONTROL_SPACE:
            break;
        case CONTROL_CANVAS: // The GPU does what is in it
            draw_focus(c, control, control->box, 0);
            break;
        case CONTROL_LABEL:
            surface_layout(c->surface, control_label(control, control->box.width), control->box.x, control->box.y,
                           !state.is_enabled                              ? c->style->disabled
                           : control->has_color && !c->style->is_contrast ? control->color
                           : control->label_style == LABEL_DIM            ? c->style->dim
                                                                          : c->style->text);
            break;
        case CONTROL_GRAPH:
            draw_graph(c, control, state);
            break;
        case CONTROL_RING:
            draw_ring(c, control, state);
            break;
        case CONTROL_ICON:
            draw_drawing(c, control, state, control->box);
            break;
        case CONTROL_BUTTON:
            draw_button(c, control, state);
            break;
        case CONTROL_SWITCH:
        case CONTROL_CHECK:
            draw_mark(c, control, state);
            break;
        case CONTROL_CHOICE:
            draw_choice(c, control, state);
            break;
        case CONTROL_SLIDER:
        case CONTROL_PROGRESS:
            draw_slider(c, control, state);
            break;
        case CONTROL_INPUT:
        case CONTROL_EDITOR:
            draw_edit(c, control, state);
            if (control->kind == CONTROL_EDITOR) {
                draw_scroll_bar(c, control);
            }
            break;
        case CONTROL_LIST:
        case CONTROL_TABLE:
            draw_list(c, control, state);
            break;
        case CONTROL_TABS:
            draw_tabs(c, control, state);
            break;
        case CONTROL_MENU:
            draw_menu(c, control, state);
            break;
    }
}

static void draw_tree(const Canvas *c, Control *control) {
    if (!control_is_shown(control)) {
        return;
    }
    Box view = control_view(control);
    if (control->parent != nullptr && (view.width <= 0 || view.height <= 0)) {
        return;
    }
    draw_control(c, control);
    if (control->scrolls) {
        surface_clip(c->surface, control->box);
    }
    for (Control *child = control->first; child != nullptr; child = child->next) {
        draw_tree(c, child);
    }
    if (control->scrolls) {
        surface_unclip(c->surface);
        draw_scroll_bar(c, control);
    }
}

// Pushes the content back while a question is open: 40% of it are left (AppDesign, M6). True if it has not arrived
static bool draw_veil(const Canvas *c, float radius, float seconds) {
    constexpr float STRENGTH = 0.6f;
    Window         *window   = c->window;
    bool            is_on    = window->is_waiting && !c->style->is_contrast;
    window->veil             = seconds < 0 ? (is_on ? 1 : 0) : fade_step(window->veil, is_on, seconds);
    if (window->veil > 0) {
        surface_fill(c->surface, window->root->box, radius,
                     with_opacity(c->style->background, STRENGTH * window->veil));
    }
    return window->veil != (is_on ? 1 : 0);
}

// Keeps frost apart from what is behind it
static void draw_edge(const Canvas *c) {
    constexpr float OPACITY = 0.2f;
    surface_outline(c->surface, c->window->root->box, c->window->radius, 1,
                    c->style->is_contrast ? c->style->border : with_opacity(c->style->text, OPACITY));
}

bool window_draw(Window *window) {
    constexpr float FIRST_FRAME = 1.0f / 60; // Of a motion. Until now nothing was drawn, however long that was
    Canvas          canvas      = { window, window->surface, &window->style, window->ui };
    uint32_t        background  = canvas.style->background;
    bool            is_round    = window->radius > 0 && !window->has_frame && !window->is_frost; // Windows cuts
    float           seconds     = (float)seconds_since(&window->drawn_at);
    seconds                     = !wants_motion(&canvas) ? -1 : window->is_moving ? seconds : FIRST_FRAME;
    window->is_moving           = false;
    window->hot_part            = window_hot_part(window);
    window->frame++;
    for (Control *control = window->root; control != nullptr; control = control_after(window->root, control)) {
        window->is_moving = move_control(&canvas, control, seconds) || window->is_moving;
        if (control->icon != nullptr) {
            prepare_icon(&canvas, control);
        }
    }
    surface_begin(window->surface, is_round ? 0 : background);
    if (is_round) {
        surface_fill(window->surface, window->root->box, window->radius, background);
    }
    draw_tree(&canvas, window->root);
    window->is_moving = draw_veil(&canvas, is_round ? window->radius : 0, seconds) || window->is_moving;
    if (window->is_frost) {
        draw_edge(&canvas);
    }
    return surface_end(window->surface);
}
