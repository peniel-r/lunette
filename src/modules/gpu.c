// What scripts draw with on a canvas
#include "base/color.h"
#include "gpu/draw.h"
#include "modules/buffer.h"
#include "modules/fs.h"
#include "modules/modules.h"
#include "modules/painter.h"
#include "gpu/decode.h"
#include "gpu/driver.h"
#include "ui/ui.h"
#include "gpu/gpu.h"
#include "base/wide.h"

#include <math.h>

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

bool painter_write(Ui *ui, Draw *draw, Text text, const TextStyle *style, double x, double y, uint32_t color,
                   const char **reason) {
    Glyph glyph;
    float scale = draw_scale_of(draw);
    if (ui->gpu == nullptr || !(scale > 1e-6f)) { // Lost during this frame, or too small to see
        return true;
    }
    return glyphs_find(gpu_glyphs(ui->gpu), ui->renderer, &ui->app->call, text, style, scale, color, &glyph, reason) &&
           draw_text(draw, &glyph, x, y, color, reason);
}

static CallStatus painter_text(Call *call) {
    const Value *arguments = call->arguments;
    const char  *reason    = COLOR_REASON;
    TextStyle    style;
    uint32_t     color;
    if (!color_read(arguments[4].text, &color) || !read_style(&arguments[5], &style, &reason)) {
        return call_misuse(call, "%s", reason);
    }
    return done(call,
                painter_write(ui_of(call->app), self(call), arguments[1].text, &style, arguments[2].number,
                              arguments[3].number, color, &reason),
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

// ---- Pictures

static void drop_picture(void *picture) {
    picture_release(picture); // A frame that shows it has it still
}

static const ObjectType PICTURE = { .name = "Picture", .destroy = drop_picture };

typedef struct {
    FsJob    file;
    bool     has_file, is_smooth;
    uint32_t width, height;
    Pixels   pixels;
    Driver  *driver; // Keeps it loaded until the GPU is there, if this app has not used it yet
} PictureJob;

static void picture_work(Job *base) {
    constexpr size_t FILE_MOST = 64 << 20;
    PictureJob      *job       = (PictureJob *)base;
    if (job->has_file) {
        if (!fs_job_read(&job->file, FILE_MOST) ||
            !pixels_decode(base->app, base->block, job->file.length, &job->pixels, &base->error)) {
            return;
        }
        job->width  = job->pixels.width;
        job->height = job->pixels.height;
    }
    job->driver = driver_open();
}

static void clean_picture(Job *base) {
    PictureJob *job = (PictureJob *)base;
    pixels_free(base->app, &job->pixels);
    driver_release(job->driver);
}

// nullptr with an error of the call. Starts it if this app has not used it yet
static Gpu *gpu_of(Call *call) {
    Ui *ui  = ui_of(call->app);
    ui->gpu = ui->gpu != nullptr ? ui->gpu : gpu_create(&call->error);
    return ui->gpu;
}

// Empty if `pixels` has none
static CallStatus return_picture(Call *call, uint32_t width, uint32_t height, bool is_smooth, const Pixels *pixels) {
    Gpu *gpu = gpu_of(call);
    if (gpu == nullptr) {
        return CALL_FAILED;
    }
    size_t   pitch, row = (size_t)width * 4;
    Picture *picture = picture_create(gpu, call->app, width, height, is_smooth);
    uint8_t *to      = picture != nullptr ? picture_write(picture, 0, 0, width, height, &pitch) : nullptr;
    if (to == nullptr) {
        picture_release(picture);
        return call_fail(call, "no_memory", "create", "no memory for a picture of %u x %u", width, height);
    }
    for (uint32_t y = 0; y < height; y++, to += pitch) {
        if (pixels->data != nullptr) {
            memcpy(to, pixels->data + row * y, row);
        } else {
            memset(to, 0, row);
        }
    }
    return call_return_object(call, &PICTURE, picture);
}

static CallStatus finish_picture(Job *base, Call *call) {
    PictureJob *job = (PictureJob *)base;
    return return_picture(call, job->width, job->height, job->is_smooth, &job->pixels);
}

static CallStatus start_picture(Call *call, const PictureJob *what) {
    PictureJob *job =
        fs_job_create(call, sizeof(*job), what->has_file ? call->arguments[0].text : (Text){}, picture_work);
    if (job != nullptr) {
        job->has_file        = what->has_file;
        job->is_smooth       = what->is_smooth;
        job->width           = what->width;
        job->height          = what->height;
        job->file.job.finish = finish_picture;
        job->file.job.clean  = clean_picture;
    }
    return job_start(call, job != nullptr ? &job->file.job : nullptr);
}

static bool is_smooth(const Value *value) {
    return value->kind != VALUE_BOOLEAN || value->boolean;
}

static CallStatus gpu_load_picture(Call *call) {
    return start_picture(call, &(PictureJob){ .has_file = true, .is_smooth = is_smooth(&call->arguments[1]) });
}

static CallStatus gpu_picture(Call *call) {
    int64_t width = call->arguments[0].integer, height = call->arguments[1].integer;
    if (width < 1 || height < 1 || width > PICTURE_MAX || height > PICTURE_MAX) {
        return call_misuse(call, "a picture has 1 to 16,384 pixels on each side");
    }
    PictureJob job = { .width     = (uint32_t)width,
                       .height    = (uint32_t)height,
                       .is_smooth = is_smooth(&call->arguments[2]) };
    return ui_of(call->app)->gpu != nullptr ? return_picture(call, job.width, job.height, job.is_smooth, &job.pixels)
                                            : start_picture(call, &job);
}

static CallStatus picture_size(Call *call) {
    const Picture *picture = call->arguments[0].object;
    return return_numbers(call, (double[]){ picture_width(picture), picture_height(picture) }, 2);
}

static CallStatus picture_lost(Call *call) {
    call->result = value_boolean(picture_is_lost(call->arguments[0].object));
    return CALL_OK;
}

static int64_t integer_or(const Value *value, int64_t otherwise) {
    return value->kind == VALUE_INTEGER ? value->integer : otherwise;
}

static CallStatus picture_write_pixels(Call *call) {
    const Value   *arguments = call->arguments;
    Picture       *picture   = arguments[0].object;
    int64_t        all_width = picture_width(picture), all_height = picture_height(picture);
    int64_t        x = integer_or(&arguments[2], 0), y = integer_or(&arguments[3], 0);
    int64_t        width = integer_or(&arguments[4], all_width - x), height = integer_or(&arguments[5], all_height - y);
    BufferView     buffer = buffer_view(arguments[1].object);
    const uint8_t *from   = buffer.data;
    size_t         size   = buffer.size, pitch;
    if (buffer.kind != ELEMENT_U8) {
        return call_misuse(call, "the buffer must be of u8");
    }
    if (x < 0 || y < 0 || x > all_width || y > all_height || width < 1 || height < 1 || width > all_width - x ||
        height > all_height - y) {
        return call_misuse(call, "this part is not inside of the picture");
    }
    if (size != (size_t)width * (size_t)height * 4) {
        return call_misuse(call, "%lld x %lld pixels need %lld numbers, not %zu", (long long)width, (long long)height,
                           (long long)(width * height * 4), size);
    }
    if (picture_is_lost(picture)) {
        return call_fail(call, "lost", "write", "the picture was lost with the graphics device");
    }
    uint8_t *to = picture_write(picture, (uint32_t)x, (uint32_t)y, (uint32_t)width, (uint32_t)height, &pitch);
    if (to == nullptr) {
        return call_fail(call, "no_memory", "write", "no memory for %zu bytes", size);
    }
    for (int64_t row = 0; row < height; row++, to += pitch) {
        for (int64_t i = 0; i < width * 4; i += 4, from += 4) {
            uint32_t alpha = from[3];
            to[i]          = (uint8_t)((from[0] * alpha + 127) / 255);
            to[i + 1]      = (uint8_t)((from[1] * alpha + 127) / 255);
            to[i + 2]      = (uint8_t)((from[2] * alpha + 127) / 255);
            to[i + 3]      = (uint8_t)alpha;
        }
    }
    return CALL_OK;
}

static CallStatus painter_picture(Call *call) {
    enum { FROM, COLOR };
    static const Value NOTHING[2] = {};
    const Value       *arguments  = call->arguments;
    const Value       *options    = arguments[6].kind == VALUE_RECORD ? arguments[6].list.items : NOTHING;
    Picture           *picture    = arguments[1].object;
    uint32_t           color      = 0xFFFFFFFF;
    const char        *reason     = COLOR_REASON;
    double             from[4]    = { 0, 0, picture_width(picture), picture_height(picture) };
    if (options[FROM].kind == VALUE_LIST) {
        if (options[FROM].list.count != 4) {
            return call_misuse(call, "from has four numbers: x, y, width and height");
        }
        for (int i = 0; i < 4; i++) {
            from[i] = options[FROM].list.items[i].number;
        }
    }
    double box[4] = { arguments[2].number, arguments[3].number, number_or(&arguments[4], from[2]),
                      number_or(&arguments[5], from[3]) };
    return done(call,
                (options[COLOR].kind != VALUE_TEXT || color_read(options[COLOR].text, &color)) &&
                    draw_picture(self(call), picture, from, box, color, &reason),
                reason);
}

// ---- Shaders

static void drop_shader(void *shader) {
    shader_release(shader); // A frame that uses it has it still
}

static const ObjectType SHADER = { .name = "Shader", .destroy = drop_shader };

typedef struct {
    FsJob   file;
    Driver *driver;
} ShaderJob;

static void shader_work(Job *base) {
    ShaderJob *job = (ShaderJob *)base;
    if (fs_job_read(&job->file, SHADER_SIZE_MAX) && shader_check(base->block, job->file.length, &base->error)) {
        job->driver = driver_open();
    }
}

static void clean_shader(Job *base) {
    driver_release(((ShaderJob *)base)->driver);
}

static CallStatus finish_shader(Job *base, Call *call) {
    Gpu    *gpu    = gpu_of(call);
    Shader *shader = gpu != nullptr
                         ? shader_create(gpu, call->app, base->block, ((ShaderJob *)base)->file.length, &call->error)
                         : nullptr;
    return shader != nullptr ? call_return_object(call, &SHADER, shader) : CALL_FAILED;
}

static CallStatus gpu_load_shader(Call *call) {
    ShaderJob *job = fs_job_create(call, sizeof(*job), call->arguments[0].text, shader_work);
    if (job != nullptr) {
        job->file.job.finish = finish_shader;
        job->file.job.clean  = clean_shader;
    }
    return job_start(call, job != nullptr ? &job->file.job : nullptr);
}

static CallStatus shader_lost(Call *call) {
    call->result = value_boolean(shader_is_lost(call->arguments[0].object));
    return CALL_OK;
}

static CallStatus painter_shader(Call *call) {
    const Value *shader = &call->arguments[1], *list = &call->arguments[2];
    size_t       count                         = list->kind == VALUE_LIST ? list->list.count : 0;
    double       values[SHADER_VALUES_MAX + 1] = {}; // One more, so that draw_shader sees that there are too many
    const char  *reason                        = nullptr;
    count                                      = count > SHADER_VALUES_MAX ? SHADER_VALUES_MAX + 1 : count;
    for (size_t i = 0; i < count; i++) {
        values[i] = list->list.items[i].number;
    }
    return done(
        call, draw_shader(self(call), shader->kind == VALUE_OBJECT ? shader->object : nullptr, values, count, &reason),
        reason);
}

static const RecordType RECORDS[] = {
    { "Box", BOX_FIELDS,
      "Its other boxes are below each other, or with `row` beside each other. `width` and `height` are a number, "
      "`\"grow\"` for what the others leave, or `\"fit\"` for as much as is needed, which is the usual. The outermost "
      "box and what scrolls grow. `padding` is around what is in it, `gap` between the boxes. `align` is `left`, "
      "`center` or `right`, `valign` is `top`, `middle` or `bottom`. With `scroll`, the wheel of the mouse moves what "
      "is higher than the box. `hover` is the background while the mouse is there. `border` is the color of its edge, "
      "which is `line` thick. A `text` breaks where the box ends. `size`, `bold` and `color` are of texts, also of "
      "those in its other boxes. A `picture` fills the box, whose size is that of the picture if nothing else is said. "
      "`on_click` runs after the left button was pressed and let go over it. A box needs an `id` if others can come "
      "before it, so that it stays scrolled, and to find it in what `layout` gives." },
    { "Place", "x: number, y: number, width: number, height: number", "Where a box is." },
    { "PictureOptions", "from?: number[], color?: string",
      "`from` is the part of the picture that is drawn: x, y, width and height, in its pixels. Its colors are "
      "multiplied with `color`." },
    { "TextOptions", "size?: number, bold?: boolean, align?: string, width?: number",
      "The height of a line is a little more than `size`, which is 16 if nothing else is said. `align` is `left`, "
      "`center` or `right`: which part of the text comes to `x`. `width` breaks lines that are longer." },
    {},
};

static const Function FUNCTIONS[] = {
    { "load_picture", gpu_load_picture, "path: string, smooth?: boolean", "later Picture | error", nullptr,
      "Reads a PNG or JPEG file. Paths and the capability `fs.read` are as in `fs`. A picture that is drawn larger is "
      "smooth, unless `smooth` is false, for pixel art." },
    { "picture", gpu_picture, "width: integer, height: integer, smooth?: boolean", "later Picture | error", nullptr,
      "Creates an empty picture, to `write` into." },
    { "Picture:size", picture_size, "", "number[]", nullptr, "Gives its width and height in pixels." },
    { "Picture:write", picture_write_pixels,
      "from: Buffer, x?: integer, y?: integer, width?: integer, height?: integer", "error", nullptr,
      "Copies pixels from a buffer of `u8` into the picture or a part of it, from the top row to the bottom: red, "
      "green, blue and alpha, each 0 to 255." },
    { "Picture:is_lost", picture_lost, "", "boolean", nullptr,
      "Whether it has to be loaded again, because Windows has started the graphics card again, for example after an "
      "update of the driver. Until then, nothing is drawn for it." },
    { "load_shader", gpu_load_shader, "path: string", "later Shader | error", "gpu.shaders",
      "Reads a compiled pixel shader, a `.dxil` file. `lunette doc shader` writes the file that it includes, which "
      "says "
      "how to make one. Paths and the capability `fs.read` are as in `fs`. A shader is a program for the graphics "
      "card: one that never ends stops the screen of the whole PC for about two seconds." },
    { "Shader:is_lost", shader_lost, "", "boolean", nullptr,
      "Whether it has to be loaded again, as `Picture:is_lost`. What it should draw is left out until then." },
    { "Painter:size", painter_size, "", "number[]", nullptr, "Gives the width and the height of the canvas." },
    { "Painter:push", painter_push, "", "", nullptr,
      "Remembers the place, `alpha`, the clip and the shader, until `pop`. At most 64 in each other." },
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
    { "Painter:shader", painter_shader, "shader?: Shader, values?: number[]", "", nullptr,
      "Everything after this gets its colors from the shader, until `pop` or the next `shader`. `values` are up to 16 "
      "numbers for it. Without a shader, everything has its own colors again." },
    { "Painter:rect", painter_rect,
      "x: number, y: number, width: number, height: number, color: string, radius?: number, line?: number", "", nullptr,
      "Draws a rectangle, with round corners if there is a `radius`. With `line`, only its edge, that thick." },
    { "Painter:circle", painter_circle, "x: number, y: number, radius: number, color: string, line?: number", "",
      nullptr, "Draws a circle around a place. With `line`, only its edge, that thick." },
    { "Painter:line", painter_line, "x1: number, y1: number, x2: number, y2: number, color: string, width?: number", "",
      nullptr, "Draws a line, 1 wide if nothing else is said." },
    { "Painter:polygon", painter_polygon, "points: number[], color: string", "", nullptr,
      "Fills a polygon with 3 to 1,000 points: x and y of the first one, x and y of the second one, and so on." },
    { "Painter:picture", painter_picture,
      "picture: Picture, x: number, y: number, width?: number, height?: number, options?: PictureOptions", "", nullptr,
      "Draws a picture, in its own size if nothing else is said." },
    { "Painter:text", painter_text, "text: string, x: number, y: number, color: string, options?: TextOptions", "",
      nullptr, "Writes a text below `y`. One that stays the same costs as little as a rectangle." },
    { "Painter:layout", painter_layout, "box: Box, x?: number, y?: number, width?: number, height?: number", "Place{}",
      nullptr,
      "Arranges and draws boxes that contain others, texts and pictures, in this part of the canvas, or in all of it. "
      "Gives the places of those with an `id`, to draw something there. At most 2,000 boxes." },
    { "Painter:text_size", painter_text_size, "text: string, options?: TextOptions", "number[]", nullptr,
      "Gives the width and the height that a text needs." },
};

const Module GPU_MODULE = {
    .name = "gpu",
    .help = "Pictures, and what the function `on_frame` of a canvas draws with, see `ui.canvas`. Sizes are in units of "
            "1/96 inch, "
            "colors like `\"#1e90ff\"`, or `\"#1e90ff80\"` to let half through.",
    .types          = (const ObjectType *const[]){ &PAINTER_TYPE, &PICTURE, &SHADER, nullptr },
    .uses           = (const ObjectType *const[]){ &BUFFER_TYPE, nullptr },
    .records        = RECORDS,
    .functions      = FUNCTIONS,
    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]),
};
