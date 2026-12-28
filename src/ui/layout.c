// How large controls are, and where. A column gives its children its whole width, then their heights add up. A row
// shares its width among them. What grows takes what is left.
#include "ui/ui.h"

#include <math.h>
#include <stdlib.h>

constexpr float ANY          = 1e6f;
constexpr float TITLE_GAP    = 4;
constexpr float LEAST_WIDTH  = 40; // In a row that is too narrow
constexpr float FIELD_WIDTH  = 160;
constexpr float LIST_WIDTH   = 200;
constexpr float LIST_HEIGHT  = 160;
constexpr float CANVAS_WIDTH = 240, CANVAS_HEIGHT = 160;
constexpr float GRAPH_HEIGHT = 48;
constexpr float RING_SIZE    = 72;
constexpr float SCROLL_BAR   = 14;
constexpr float ICON_GAP     = 8;
constexpr float THUMB_LEAST  = 24;
constexpr float EDIT_INSET   = 10;
constexpr float TAB_PADDING  = 12;
constexpr float SWITCH_WIDTH = 40, CHECK_WIDTH = 20, MARK_GAP = 10, MARK_END = 4;

float ui_row_height(const Ui *ui) {
    return roundf(ui->line + 13);
}

float list_row_height(const Ui *ui) {
    return roundf(ui->line + 9);
}

static float most(float a, float b) {
    return a > b ? a : b;
}

static float least(float a, float b) {
    return a < b ? a : b;
}

// ---- Text

// In a size or at a place of its own
static Layout *create_styled(const Control *control, float width) {
    constexpr float RING_TEXT = 0.22f, TITLE = 1.6f; // As in render.cpp
    LabelStyle      style = control->label_style;
    float           usual = control->kind == CONTROL_RING ? least(control->box.width, control->box.height) * RING_TEXT
                            : style == LABEL_TITLE        ? FONT_SIZE * TITLE
                                                          : FONT_SIZE;
    TextStyle       text  = { .size    = (control->text_size > 0 ? control->text_size : usual) *
                                         (control->kind == CONTROL_RING ? 1 : control->ui->text_scale),
                              .width   = control->kind == CONTROL_RING ? 0 : width,
                              .align   = control->align,
                              .is_bold = style == LABEL_STRONG || style == LABEL_TITLE };
    return layout_create_styled(control->ui->renderer, &text, control->text.data, control->text.length);
}

Layout *control_label(Control *control, float width) {
    static const Font FONTS[] = {
        [LABEL_PLAIN] = FONT_BODY, [LABEL_DIM] = FONT_BODY, [LABEL_STRONG] = FONT_STRONG, [LABEL_TITLE] = FONT_TITLE
    };
    if (control->label == nullptr || control->label_width != width) {
        layout_destroy(control->label);
        control->label = control->text_size > 0 || control->align != ALIGN_LEFT || control->kind == CONTROL_RING
                             ? create_styled(control, width)
                             : layout_create(control->ui->renderer, FONTS[control->label_style], control->text.data,
                                             control->text.length, width,
                                             control->kind == CONTROL_LABEL ? LAYOUT_WRAPPED : LAYOUT_SHORTENED);
        control->label_width = width;
    }
    return control->label;
}

static float text_width(Control *control) {
    return ceilf(layout_width(control_label(control, ANY)));
}

static bool has_title(const Control *control) {
    return control->kind >= CONTROL_CHOICE && control->kind <= CONTROL_TABLE && control->text.length > 0;
}

static float title_height(const Control *control) {
    return has_title(control) ? control->ui->line + TITLE_GAP : 0;
}

Box control_body(const Control *control) {
    float title = title_height(control);
    return (Box){ control->box.x, control->box.y + title, control->box.width, control->box.height - title };
}

float control_icon_size(const Control *control) {
    return control->icon != nullptr || control->kind == CONTROL_ICON ? control->icon_size * control->ui->text_scale : 0;
}

// Next to the text of a button
float control_icon_width(const Control *control) {
    float size = control_icon_size(control);
    return size > 0 && control->text.length > 0 ? size + ICON_GAP : size;
}

// ---- Widths

static float widths_of(Control *group, float gap) {
    float width = 0;
    int   count = 0;
    for (Control *child = group->first; child != nullptr; child = child->next) {
        if (!control_is_shown(child)) {
            continue;
        }
        float natural = control_natural_width(child);
        width         = group->kind == CONTROL_ROW ? width + natural : most(width, natural);
        count++;
    }
    return width + (group->kind == CONTROL_ROW && count > 1 ? gap * (float)(count - 1) : 0) + 2 * group->padding;
}

static float width_of_tabs(Control *tabs) {
    float width = 0;
    for (Control *page = tabs->first; page != nullptr; page = page->next) {
        width = most(width, control_natural_width(page));
    }
    for (size_t i = tabs->items.count; i-- > 0;) {
        Box last = tab_box(tabs, i);
        return most(width, last.x + last.width - tabs->box.x);
    }
    return width;
}

static float find_natural_width(Control *control) {
    switch (control->kind) {
        case CONTROL_COLUMN:
        case CONTROL_ROW:
            return widths_of(control, control->gap);
        case CONTROL_SPACE:
            return 0;
        case CONTROL_LABEL:
            return text_width(control);
        case CONTROL_BUTTON:
            if (control->text.length == 0 && control->hint.length > 0) { // Only an icon, on a square
                return most(ceilf(control_icon_width(control)) + 16, ui_row_height(control->ui));
            }
            return most(ceilf(control_icon_width(control)) + text_width(control) + 28, 80);
        case CONTROL_MENU:
            return text_width(control) + 20;
        case CONTROL_SWITCH:
            return text_width(control) + MARK_GAP + SWITCH_WIDTH + MARK_END;
        case CONTROL_CHECK:
            return text_width(control) + MARK_GAP + CHECK_WIDTH + MARK_END;
        case CONTROL_CHOICE:
        case CONTROL_SLIDER:
        case CONTROL_PROGRESS:
        case CONTROL_INPUT:
            return most(FIELD_WIDTH, has_title(control) ? text_width(control) : 0);
        case CONTROL_EDITOR:
        case CONTROL_LIST:
        case CONTROL_TABLE:
            return most(LIST_WIDTH, has_title(control) ? text_width(control) : 0);
        case CONTROL_TABS:
            return width_of_tabs(control);
        case CONTROL_CANVAS:
            return CANVAS_WIDTH;
        case CONTROL_GRAPH:
            return FIELD_WIDTH;
        case CONTROL_RING:
            return RING_SIZE;
        case CONTROL_ICON:
            return control_icon_size(control);
    }
    return 0;
}

float control_natural_width(Control *control) {
    if (control->natural < 0) {
        control->natural = control->width > 0 ? control->width : find_natural_width(control);
    }
    return control->natural;
}

// Whether a column gives it its whole width
static bool fills(const Control *control) {
    return control->width == 0 &&
           (control->grows ||
            (control->kind != CONTROL_BUTTON && control->kind != CONTROL_MENU && control->kind != CONTROL_SWITCH &&
             control->kind != CONTROL_CHECK && control->kind != CONTROL_ICON));
}

static bool takes_rest(const Control *control) {
    return control->grows || (control->kind == CONTROL_SPACE && control->width == 0 && control->height == 0);
}

// Into the boxes of the children
static void share_width(Control *row, float width) {
    float left = width, spare = 0;
    int   growing = 0, count = 0;
    for (Control *child = row->first; child != nullptr; child = child->next) {
        if (control_is_shown(child)) {
            child->box.width = control_natural_width(child);
            left -= child->box.width + (count++ > 0 ? row->gap : 0);
            growing += takes_rest(child);
            spare += most(child->box.width - LEAST_WIDTH, 0);
        }
    }
    float shrink = left < 0 && spare > 0 ? least(-left / spare, 1) : 0;
    for (Control *child = row->first; child != nullptr; child = child->next) {
        if (left > 0 && takes_rest(child)) {
            child->box.width += left / (float)growing;
        } else {
            child->box.width -= most(child->box.width - LEAST_WIDTH, 0) * shrink;
        }
    }
}

// ---- Heights

static float height_of_column(Control *column, float width) {
    float height = 0;
    int   count  = 0;
    for (Control *child = column->first; child != nullptr; child = child->next) {
        if (control_is_shown(child)) {
            height += control_height(child, fills(child) ? width : least(control_natural_width(child), width));
            count++;
        }
    }
    return height + (count > 1 ? column->gap * (float)(count - 1) : 0);
}

static float height_of_row(Control *row, float width) {
    float height = 0;
    share_width(row, width);
    for (Control *child = row->first; child != nullptr; child = child->next) {
        height = control_is_shown(child) ? most(height, control_height(child, child->box.width)) : height;
    }
    return height;
}

static float height_of_tabs(Control *tabs, float width) {
    float height = 0; // Of the highest page, so that nothing below jumps
    for (Control *page = tabs->first; page != nullptr; page = page->next) {
        height = most(height, control_height(page, width));
    }
    return ui_row_height(tabs->ui) + height;
}

float control_height(Control *control, float width) {
    const Ui *ui  = control->ui;
    float     row = ui_row_height(ui), inside = width - 2 * control->padding;
    float     height = 0;
    if (control->height > 0) {
        return control->height;
    }
    switch (control->kind) {
        case CONTROL_COLUMN:
            return height_of_column(control, inside) + 2 * control->padding;
        case CONTROL_ROW:
            return height_of_row(control, inside) + 2 * control->padding;
        case CONTROL_SPACE:
            return control->width; // A gap in both directions
        case CONTROL_LABEL:
            return ceilf(layout_height(control_label(control, width)));
        case CONTROL_BUTTON:
        case CONTROL_MENU:
        case CONTROL_SWITCH:
        case CONTROL_CHECK:
        case CONTROL_CHOICE:
        case CONTROL_INPUT:
        case CONTROL_SLIDER:
            height = row;
            break;
        case CONTROL_PROGRESS:
            height = 8;
            break;
        case CONTROL_EDITOR:
        case CONTROL_LIST:
        case CONTROL_TABLE:
            height = LIST_HEIGHT;
            break;
        case CONTROL_TABS:
            return height_of_tabs(control, width);
        case CONTROL_CANVAS:
            return CANVAS_HEIGHT;
        case CONTROL_GRAPH:
            return GRAPH_HEIGHT;
        case CONTROL_RING:
            return RING_SIZE;
        case CONTROL_ICON:
            return control_icon_size(control);
    }
    return height + title_height(control);
}

// ---- Places

static void place_column(Control *column, Box inside) {
    float left    = inside.height - height_of_column(column, inside.width);
    int   growing = 0, scrolling = 0;
    for (Control *child = column->first; child != nullptr; child = child->next) {
        growing += control_is_shown(child) && takes_rest(child);
        scrolling += control_is_shown(child) && child->scrolls && child->grows;
    }
    for (Control *child = column->first; child != nullptr; child = child->next) {
        if (control_is_shown(child)) {
            float width  = fills(child) ? inside.width : least(control_natural_width(child), inside.width);
            float height = control_height(child, width);
            if (left > 0 && takes_rest(child)) {
                height += left / (float)growing;
            } else if (left < 0 && child->scrolls && child->grows) {
                height = most(height + left / (float)scrolling, 0);
            }
            control_place(child, (Box){ inside.x, inside.y, width, height });
            inside.y += height + column->gap;
        }
    }
}

static bool stretches(const Control *control) {
    return control->height == 0 &&
           (control->kind <= CONTROL_ROW || (control->kind >= CONTROL_EDITOR && control->kind <= CONTROL_TABS) ||
            control->kind == CONTROL_CANVAS || control->kind == CONTROL_GRAPH);
}

// Those that are lower than the row stand in its middle, or at its end next to controls with a text above them
static void place_row(Control *row, Box inside) {
    bool  at_end = false;
    float height = height_of_row(row, inside.width); // Sets the widths
    for (const Control *child = row->first; child != nullptr; child = child->next) {
        at_end = at_end || (control_is_shown(child) && has_title(child));
    }
    height = most(height, inside.height);
    for (Control *child = row->first; child != nullptr; child = child->next) {
        if (control_is_shown(child)) {
            float width = child->box.width, own = stretches(child) ? height : control_height(child, width);
            float y = inside.y + roundf((height - own) / (at_end ? 1 : 2));
            control_place(child, (Box){ inside.x, y, width, own });
            inside.x += width + row->gap;
        }
    }
}

void control_place(Control *control, Box box) {
    float padding = control->padding;
    control->box  = box;
    Box   view    = { box.x + padding, box.y + padding, box.width - 2 * padding, box.height - 2 * padding };
    float content;
    if (control_scroller(control, &view, &content)) {
        float end       = most(content - view.height, 0);
        control->offset = least(most(control->offset, 0), end);
        if (control->kind == CONTROL_COLUMN) {
            float bar = end > 0 ? most(SCROLL_BAR - padding, 0) : 0;
            view      = (Box){ box.x + padding, box.y + padding - control->offset, box.width - 2 * padding - bar,
                               box.height - 2 * padding };
        }
    }
    if (control->kind == CONTROL_COLUMN) {
        place_column(control, view);
    } else if (control->kind == CONTROL_ROW) {
        place_row(control, view);
    } else if (control->kind == CONTROL_TABS) {
        float    header = ui_row_height(control->ui);
        Control *page   = control_page(control);
        if (page != nullptr) {
            control_place(page, (Box){ box.x, box.y + header, box.width, box.height - header });
        }
    }
}

static Box intersect(Box a, Box b) {
    float x = most(a.x, b.x), y = most(a.y, b.y);
    float right = least(a.x + a.width, b.x + b.width), bottom = least(a.y + a.height, b.y + b.height);
    return (Box){ x, y, most(right - x, 0), most(bottom - y, 0) };
}

Box control_view(const Control *control) {
    Box view = control->box;
    for (const Control *group = control->parent; group != nullptr; group = group->parent) {
        if (group->scrolls) {
            view = intersect(view, group->box);
        }
    }
    return view;
}

// ---- Text that is edited

Box edit_box(const Control *control) {
    Box   body = control_body(control);
    float y    = control->kind == CONTROL_INPUT ? roundf((body.height - control->ui->line) / 2) : 7;
    float bar  = control->kind == CONTROL_INPUT ? EDIT_INSET : SCROLL_BAR;
    return (Box){ body.x + EDIT_INSET, body.y + y, most(body.width - EDIT_INSET - bar, 1), body.height - 2 * y };
}

Layout *control_content(Control *control) {
    constexpr wchar_t DOT   = 0x25CF;
    const Edit       *edit  = &control->edit;
    float             width = control->kind == CONTROL_EDITOR ? edit_box(control).width : ANY;
    if (control->content != nullptr && control->content_width == width) {
        return control->content;
    }
    layout_destroy(control->content);
    control->content_width = width;
    wchar_t *dots          = control->is_password ? malloc((edit->length + 1) * sizeof(wchar_t)) : nullptr;
    if (control->is_password && dots == nullptr) {
        control->content = nullptr; // Never the password itself
        return nullptr;
    }
    for (size_t i = 0; control->is_password && i < edit->length; i++) {
        dots[i] = DOT;
    }
    control->content =
        layout_create(control->ui->renderer, FONT_BODY, dots != nullptr ? dots : edit->text, edit->length, width,
                      control->kind == CONTROL_EDITOR ? LAYOUT_WRAPPED : LAYOUT_LINE);
    free(dots);
    return control->content;
}

void control_reveal_caret(Control *control) {
    Box   box   = edit_box(control);
    Box   caret = layout_caret(control_content(control), control->edit.caret);
    bool  down  = control->kind == CONTROL_EDITOR;
    float start = down ? caret.y : caret.x, end = start + (down ? caret.height : 1);
    float room      = down ? box.height : box.width;
    float offset    = least(most(control->offset, end - room), start);
    float size      = down ? layout_height(control->content) : layout_width(control->content) + 1;
    control->offset = most(least(offset, size - room), 0);
}

// ---- Lists, tables and tabs

float column_width(const Control *table, size_t column) {
    float left  = control_body(table).width - 2;
    int   parts = 0;
    if (table->columns[column].width > 0) {
        return table->columns[column].width;
    }
    for (size_t i = 0; i < table->titles.count; i++) {
        left -= table->columns[i].width;
        parts += table->columns[i].width == 0;
    }
    return most(left / (float)parts, LEAST_WIDTH);
}

// The thumb does not go beyond its ends
constexpr float THUMB_WIDTH = 20;

Box slider_track(const Control *slider) {
    constexpr float HEIGHT = 4;
    Box             body   = control_body(slider);
    float           inset  = slider->kind == CONTROL_SLIDER ? THUMB_WIDTH / 2 : 0;
    return (Box){ body.x + inset, body.y + (body.height - HEIGHT) / 2, most(body.width - 2 * inset, 1), HEIGHT };
}

float slider_place(const Control *slider) {
    return slider->most > slider->least ? (float)((slider->value - slider->least) / (slider->most - slider->least)) : 0;
}

Box tab_box(Control *tabs, size_t page) {
    Box box = { tabs->box.x, tabs->box.y, 0, ui_row_height(tabs->ui) - 6 };
    for (size_t i = 0; i <= page; i++) {
        WideText title  = strings_at(&tabs->items, i);
        Layout  *layout = layout_create(tabs->ui->renderer, FONT_BODY, title.data, title.length, ANY, LAYOUT_LINE);
        box.x += box.width;
        box.width = ceilf(layout_width(layout)) + 2 * TAB_PADDING;
        layout_destroy(layout);
    }
    return box;
}

// ---- Scrolling

bool control_scroller(Control *control, Box *view, float *content) {
    Box   body = control_body(control);
    float row  = list_row_height(control->ui);
    switch (control->kind) {
        case CONTROL_COLUMN:
            if (!control->scrolls) {
                return false;
            }
            *view    = control->box;
            *content = height_of_column(control, control->box.width - 2 * control->padding) + 2 * control->padding;
            if (*content > view->height) { // Then it is narrower, which can make texts higher
                float bar = most(SCROLL_BAR - control->padding, 0);
                *content =
                    height_of_column(control, control->box.width - 2 * control->padding - bar) + 2 * control->padding;
            }
            return true;
        case CONTROL_LIST:
            *view    = (Box){ body.x, body.y + 1, body.width, body.height - 2 };
            *content = row * (float)control_rows(control);
            return true;
        case CONTROL_TABLE:
            *view    = (Box){ body.x, body.y + row, body.width, body.height - row - 1 };
            *content = row * (float)control_rows(control);
            return true;
        case CONTROL_EDITOR:
            *view    = edit_box(control);
            *content = layout_height(control_content(control));
            return true;
        default:
            return false;
    }
}

Box scroll_thumb(Box view, float content, float offset) {
    constexpr float WIDTH = 6, INSET = 3;
    if (content <= view.height) {
        return (Box){};
    }
    float height = least(most(view.height * view.height / content, THUMB_LEAST), view.height);
    float y      = (view.height - height) * offset / (content - view.height);
    return (Box){ view.x + view.width - WIDTH - INSET, view.y + y, WIDTH, height };
}

void control_scroll_to(Control *control, float offset) {
    Box   view;
    float content;
    if (control_scroller(control, &view, &content)) {
        offset = least(most(offset, 0), most(content - view.height, 0));
        if (offset != control->offset) {
            control->offset = offset;
            Window *window  = control_window(control);
            if (window != nullptr) {
                window_redraw(window, control->kind == CONTROL_COLUMN); // Others move only what they draw themselves
            }
        }
    }
}

void control_reveal(Control *control) {
    constexpr float MARGIN = 12;
    for (Control *group = control->parent; group != nullptr; group = group->parent) {
        if (group->scrolls) {
            float top = control->box.y - MARGIN - group->box.y, bottom = top + control->box.height + 2 * MARGIN;
            float move = top < 0 ? top : bottom > group->box.height ? least(bottom - group->box.height, top) : 0;
            control_scroll_to(group, group->offset + move);
            Window *window = control_window(group);
            if (window != nullptr) {
                window_update(window);
            }
        }
    }
}

void control_reveal_row(Control *control, size_t row) {
    Box   view;
    float content, height = list_row_height(control->ui);
    if (row > 0 && control_scroller(control, &view, &content)) {
        float top = height * (float)(row - 1), offset = control->offset;
        control_scroll_to(control, least(most(offset, top + height - view.height), top));
    }
}
