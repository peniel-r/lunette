// What scripts draw with on a canvas
#include "base/color.h"
#include "gpu/draw.h"
#include "modules/modules.h"
#include "ui/ui.h"
#include "gpu/gpu.h"
#include "base/wide.h"

#include <math.h>

static const ObjectType *const TYPES[] = { &PAINTER_TYPE, nullptr };

static Draw *self(const Call *call) {
    return call->arguments[0].object;
}

static CallStatus done(Call *call, bool ok, const char *reason) {
    return ok ? CALL_OK : call_misuse(call, "%s", reason);
}

static double number_or(const Value *value, double otherwise) {
    return value->kind == VALUE_NUMBER ? value->number : otherwise;
}

static CallStatus return_numbers(Call *call, const double *numbers, size_t count) {
    Value *items = arena_push(&call->app->call, count * sizeof(Value), alignof(Value));
    if (items == nullptr) {
        return call_misuse(call, "no memory for the result");
    }
    for (size_t i = 0; i < count; i++) {
        items[i] = value_number(numbers[i]);
    }
    call->result = value_list(VALUE_LIST, items, count);
    return CALL_OK;
}

static CallStatus painter_size(Call *call) {
    Frame frame = draw_frame(self(call));
    return return_numbers(call, (double[]){ (double)frame.width, (double)frame.height }, 2);
}

static CallStatus painter_push(Call *call) {
    const char *reason = nullptr;
    return done(call, draw_push(self(call), &reason), reason);
}

static CallStatus painter_pop(Call *call) {
    const char *reason = nullptr;
    return done(call, draw_pop(self(call), &reason), reason);
}

static CallStatus painter_move(Call *call) {
    const char *reason = nullptr;
    return done(call, draw_move(self(call), call->arguments[1].number, call->arguments[2].number, &reason), reason);
}

static CallStatus painter_rotate(Call *call) {
    constexpr double RADIANS = 0.017453292519943295;
    const char      *reason  = nullptr;
    return done(call, draw_rotate(self(call), call->arguments[1].number * RADIANS, &reason), reason);
}

static CallStatus painter_scale(Call *call) {
    const char *reason = nullptr;
    double      x      = call->arguments[1].number;
    return done(call, draw_scale(self(call), x, number_or(&call->arguments[2], x), &reason), reason);
}

static CallStatus painter_alpha(Call *call) {
    const char *reason = nullptr;
    return done(call, draw_alpha(self(call), call->arguments[1].number, &reason), reason);
}

static void read_numbers(const Call *call, double *numbers, int count) {
    for (int i = 0; i < count; i++) {
        numbers[i] = call->arguments[i + 1].number;
    }
}

static CallStatus painter_clip(Call *call) {
    double      box[4];
    const char *reason = nullptr;
    read_numbers(call, box, 4);
    return done(call, draw_clip(self(call), box, &reason), reason);
}

static CallStatus painter_rect(Call *call) {
    double      box[4];
    uint32_t    color;
    const char *reason = COLOR_REASON;
    read_numbers(call, box, 4);
    return done(call,
                color_read(call->arguments[5].text, &color) &&
                    draw_rect(self(call), box, number_or(&call->arguments[6], 0), number_or(&call->arguments[7], 0),
                              color, &reason),
                reason);
}

static CallStatus painter_circle(Call *call) {
    double      circle[3];
    uint32_t    color;
    const char *reason = COLOR_REASON;
    read_numbers(call, circle, 3);
    return done(
        call,
        color_read(call->arguments[4].text, &color) &&
            draw_circle(self(call), circle[0], circle[1], circle[2], number_or(&call->arguments[5], 0), color, &reason),
        reason);
}

static CallStatus painter_line(Call *call) {
    double      ends[4];
    uint32_t    color;
    const char *reason = COLOR_REASON;
    read_numbers(call, ends, 4);
    return done(call,
                color_read(call->arguments[5].text, &color) &&
                    draw_line(self(call), ends, number_or(&call->arguments[6], 1), color, &reason),
                reason);
}

static CallStatus painter_polygon(Call *call) {
    const Value *list = &call->arguments[1];
    size_t       mark = call->app->call.used, count = list->list.count;
    uint32_t     color;
    const char  *reason = COLOR_REASON;
    double      *points = arena_push(&call->app->call, count * sizeof(double) + 1, alignof(double));
    if (count % 2 != 0) {
        return call_misuse(call, "a polygon has two numbers for each point");
    }
    if (points == nullptr) {
        return call_misuse(call, "no memory for the points");
    }
    for (size_t i = 0; i < count; i++) {
        points[i] = list->list.items[i].number;
    }
    bool ok =
        color_read(call->arguments[2].text, &color) && draw_polygon(self(call), points, count / 2, color, &reason);
    arena_reset(&call->app->call, mark);
    return done(call, ok, reason);
}

// ---- Text

static bool read_style(const Value *options, TextStyle *style, const char **reason) {
    static const char *const ALIGNS[] = { [ALIGN_LEFT] = "left", [ALIGN_CENTER] = "center", [ALIGN_RIGHT] = "right" };
    enum { SIZE, BOLD, ALIGN, WIDTH };
    *style = (TextStyle){ .size = 16 };
    if (options->kind != VALUE_RECORD) {
        return true;
    }
    const Value *fields = options->list.items;
    double       size = number_or(&fields[SIZE], 16), width = number_or(&fields[WIDTH], 0);
    if (!(size >= 1 && size <= 1000)) {
        *reason = "the size of a text must be between 1 and 1,000";
        return false;
    }
    if (!(width >= 0 && width <= 1e6)) {
        *reason = "the width of a text must be between 0 and 1,000,000";
        return false;
    }
    *style = (TextStyle){ .size    = (float)size,
                          .width   = (float)width,
                          .is_bold = fields[BOLD].kind == VALUE_BOOLEAN && fields[BOLD].boolean };
    if (fields[ALIGN].kind == VALUE_TEXT) {
        int align = 0;
        while (align <= ALIGN_RIGHT && !text_equals(fields[ALIGN].text, ALIGNS[align])) {
            align++;
        }
        if (align > ALIGN_RIGHT) {
            *reason = "align must be 'left', 'center' or 'right'";
            return false;
        }
        style->align = (TextAlign)align;
    }
    return true;
}

static CallStatus painter_text(Call *call) {
    const Value *arguments = call->arguments;
    Ui          *ui        = ui_of(call->app);
    Draw        *draw      = self(call);
    const char  *reason    = COLOR_REASON;
    TextStyle    style;
    Glyph        glyph;
    uint32_t     color;
    if (!color_read(arguments[4].text, &color) || !read_style(&arguments[5], &style, &reason)) {
        return call_misuse(call, "%s", reason);
    }
    float scale = draw_scale_of(draw);
    if (ui->gpu == nullptr || !(scale > 1e-6f)) { // Lost during this frame, or too small to see
        return CALL_OK;
    }
    return done(call,
                glyphs_find(gpu_glyphs(ui->gpu), ui->renderer, &call->app->call, arguments[1].text, &style, scale,
                            color, &glyph, &reason) &&
                    draw_text(draw, &glyph, arguments[2].number, arguments[3].number, color, &reason),
                reason);
}

static CallStatus painter_text_size(Call *call) {
    const char *reason = nullptr;
    TextStyle   style;
    if (!read_style(&call->arguments[2], &style, &reason)) {
        return call_misuse(call, "%s", reason);
    }
    size_t   mark   = call->app->call.used;
    WideText wide   = wide_from_any(&call->app->call, call->arguments[1].text);
    Layout  *layout = wide.data != nullptr
                          ? layout_create_styled(ui_of(call->app)->renderer, &style, wide.data, wide.length)
                          : nullptr;
    double   size[] = { (double)layout_width(layout), (double)layout_height(layout) };
    arena_reset(&call->app->call, mark);
    if (layout == nullptr) {
        return call_misuse(call, "no memory for this text");
    }
    layout_destroy(layout);
    return return_numbers(call, size, 2);
}

static const RecordType RECORDS[] = {
    { "TextOptions", "size?: number, bold?: boolean, align?: string, width?: number",
      "The height of a line is a little more than `size`, which is 16 if nothing else is said. `align` is `left`, "
      "`center` or `right`: which part of the text comes to `x`. `width` breaks lines that are longer." },
    {},
};

static const Function FUNCTIONS[] = {
    { "Painter:size", painter_size, "", "number[]", nullptr, "Gives the width and the height of the canvas." },
    { "Painter:push", painter_push, "", "", nullptr,
      "Remembers the place, `alpha` and the clip, until `pop`. At most 64 in each other." },
    { "Painter:pop", painter_pop, "", "", nullptr, "Goes back to what the last `push` has remembered." },
    { "Painter:move", painter_move, "x: number, y: number", "", nullptr, "Everything after this is drawn there." },
    { "Painter:rotate", painter_rotate, "degrees: number", "", nullptr,
      "Turns everything after this clockwise, around the place of `move`." },
    { "Painter:scale", painter_scale, "x: number, y?: number", "", nullptr,
      "Makes everything after this larger. With one number in both directions." },
    { "Painter:alpha", painter_alpha, "alpha: number", "", nullptr,
      "How much of everything after this is seen, from 0 to 1. Multiplies the one that there is." },
    { "Painter:clip", painter_clip, "x: number, y: number, width: number, height: number", "", nullptr,
      "Nothing after this is drawn outside of the rectangle, until `pop`. It cannot be rotated." },
    { "Painter:rect", painter_rect,
      "x: number, y: number, width: number, height: number, color: string, radius?: number, line?: number", "", nullptr,
      "Draws a rectangle, with round corners if there is a `radius`. With `line`, only its edge, that thick." },
    { "Painter:circle", painter_circle, "x: number, y: number, radius: number, color: string, line?: number", "",
      nullptr, "Draws a circle around a place. With `line`, only its edge, that thick." },
    { "Painter:line", painter_line, "x1: number, y1: number, x2: number, y2: number, color: string, width?: number", "",
      nullptr, "Draws a line, 1 wide if nothing else is said." },
    { "Painter:polygon", painter_polygon, "points: number[], color: string", "", nullptr,
      "Fills a polygon with 3 to 1,000 points: x and y of the first one, x and y of the second one, and so on." },
    { "Painter:text", painter_text, "text: string, x: number, y: number, color: string, options?: TextOptions", "",
      nullptr, "Writes a text below `y`. One that stays the same costs as little as a rectangle." },
    { "Painter:text_size", painter_text_size, "text: string, options?: TextOptions", "number[]", nullptr,
      "Gives the width and the height that a text needs." },
};

const Module GPU_MODULE = {
    .name    = "gpu",
    .help    = "What the function `on_frame` of a canvas draws with, see `ui.canvas`. Sizes are in units of 1/96 inch, "
               "colors like `\"#1e90ff\"`, or `\"#1e90ff80\"` to let half through.",
    .types   = TYPES,
    .records = RECORDS,
    .functions      = FUNCTIONS,
    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]),
};
