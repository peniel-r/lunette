#include "gpu/draw.h"
#include "gpu/polygon.h"
#include "kernel/app.h"

#include <math.h>
#include <stdlib.h>

constexpr double PLACE_MAX  = 1e6;
constexpr double MATRIX_MAX = 1e9; // Then products of the two are still far from the end of a float

typedef struct {
    double a, b, c, d, x, y; // A place (p, q) is at (a p + c q + x, b p + d q + y) in pixels
} Matrix;

typedef struct {
    Matrix   matrix;
    float    alpha;
    uint32_t look; // As in Batch
    PixelBox clip;
} State;

typedef struct {
    void  *items;
    size_t count, capacity;
} Items;

typedef struct {
    float    width, height, scale;
    uint32_t background;
    Items    vertices, indices, batches, looks;
} Record;

struct Draw {
    App   *app;
    Record records[2]; // Of this frame and the one before
    int    current, depth;
    State  states[DRAW_DEPTH_MAX + 1];
};

static void end_painter(void *) {} // The canvas owns the Draw

const ObjectType PAINTER_TYPE = { .name = "Painter", .destroy = end_painter };

// ---- Memory

static void free_items(App *app, Items *items, size_t size) {
    app_free(app, items->items, items->capacity * size);
    *items = (Items){};
}

static bool make_room(App *app, Items *items, size_t more, size_t size) {
    size_t needed = items->count + more;
    if (needed <= items->capacity) {
        return true;
    }
    size_t capacity = items->capacity * 2 > needed ? items->capacity * 2 : needed > 64 ? needed : 64;
    size_t added    = (capacity - items->capacity) * size;
    if (!app_count(app, added)) {
        return false;
    }
    void *grown = realloc(items->items, capacity * size);
    if (grown == nullptr) {
        app_uncount(app, added);
        return false;
    }
    items->items    = grown;
    items->capacity = capacity;
    return true;
}

static void drop_batches(Record *record) {
    for (size_t i = 0; i < record->batches.count; i++) {
        picture_release(((Batch *)record->batches.items)[i].picture);
    }
    for (size_t i = 0; i < record->looks.count; i++) {
        shader_release(((Look *)record->looks.items)[i].shader);
    }
    record->batches.count = record->looks.count = 0;
}

Draw *draw_create(App *app) {
    Draw *draw = app_allocate(app, sizeof(*draw));
    if (draw != nullptr) {
        draw->app = app;
    }
    return draw;
}

void draw_destroy(Draw *draw) {
    if (draw == nullptr) {
        return;
    }
    for (int i = 0; i < 2; i++) {
        drop_batches(&draw->records[i]);
        free_items(draw->app, &draw->records[i].vertices, sizeof(Vertex));
        free_items(draw->app, &draw->records[i].indices, sizeof(uint32_t));
        free_items(draw->app, &draw->records[i].batches, sizeof(Batch));
        free_items(draw->app, &draw->records[i].looks, sizeof(Look));
    }
    app_free(draw->app, draw, sizeof(*draw));
}

// ---- Frames

static uint32_t pixels_of(float size, float scale) {
    return (uint32_t)lroundf(size * scale);
}

void draw_begin(Draw *draw, float width, float height, float scale, uint32_t background) {
    draw->current          = 1 - draw->current;
    draw->depth            = 0;
    Record *record         = &draw->records[draw->current];
    record->vertices.count = record->indices.count = 0;
    drop_batches(record);
    record->width      = width;
    record->height     = height;
    record->scale      = scale;
    record->background = background;
    draw->states[0]    = (State){
        .matrix = { .a = (double)scale, .d = (double)scale },
        .alpha  = 1,
        .clip   = { 0, 0, (int32_t)pixels_of(width, scale), (int32_t)pixels_of(height, scale) },
    };
}

Frame draw_frame(const Draw *draw) {
    const Record *record = &draw->records[draw->current];
    return (Frame){
        .width        = record->width,
        .height       = record->height,
        .scale        = record->scale,
        .width_px     = pixels_of(record->width, record->scale),
        .height_px    = pixels_of(record->height, record->scale),
        .background   = record->background,
        .vertices     = record->vertices.items,
        .indices      = record->indices.items,
        .batches      = record->batches.items,
        .looks        = record->looks.items,
        .vertex_count = record->vertices.count,
        .index_count  = record->indices.count,
        .batch_count  = record->batches.count,
    };
}

static bool are_same(const Items *a, const Items *b, size_t size) {
    return a->count == b->count && (a->count == 0 || memcmp(a->items, b->items, a->count * size) == 0);
}

bool draw_is_same(const Draw *draw) {
    const Record *a = &draw->records[0], *b = &draw->records[1];
    return a->width == b->width && a->height == b->height && a->scale == b->scale && a->background == b->background &&
           are_same(&a->batches, &b->batches, sizeof(Batch)) && are_same(&a->looks, &b->looks, sizeof(Look)) &&
           are_same(&a->indices, &b->indices, sizeof(uint32_t)) && are_same(&a->vertices, &b->vertices, sizeof(Vertex));
}

// ---- Mistakes

static bool refuse(const char **reason, const char *text) {
    *reason = text;
    return false;
}

// Also false for NaN
static bool are_places(const double *numbers, size_t count, const char **reason) {
    for (size_t i = 0; i < count; i++) {
        if (!(fabs(numbers[i]) <= PLACE_MAX)) {
            return refuse(reason, "places and sizes must be between -1,000,000 and 1,000,000");
        }
    }
    return true;
}

static bool are_sizes(const double *numbers, size_t count, const char **reason) {
    for (size_t i = 0; i < count; i++) {
        if (numbers[i] < 0) {
            return refuse(reason, "a size must not be negative");
        }
    }
    return are_places(numbers, count, reason);
}

// ---- Where things are

static State *state_of(Draw *draw) {
    return &draw->states[draw->depth];
}

bool draw_push(Draw *draw, const char **reason) {
    if (draw->depth == DRAW_DEPTH_MAX) {
        return refuse(reason, "64 pushes without a pop");
    }
    draw->states[draw->depth + 1] = draw->states[draw->depth];
    draw->depth++;
    return true;
}

bool draw_pop(Draw *draw, const char **reason) {
    if (draw->depth == 0) {
        return refuse(reason, "there was no push");
    }
    draw->depth--;
    return true;
}

static bool set_matrix(Draw *draw, Matrix m, const char **reason) {
    const double ALL[] = { m.a, m.b, m.c, m.d, m.x, m.y };
    for (size_t i = 0; i < sizeof(ALL) / sizeof(ALL[0]); i++) {
        if (!(fabs(ALL[i]) <= MATRIX_MAX)) {
            return refuse(reason, "this would be too far away or too large");
        }
    }
    state_of(draw)->matrix = m;
    return true;
}

static void to_pixels(const Matrix *m, double x, double y, double result[static 2]) {
    result[0] = m->a * x + m->c * y + m->x;
    result[1] = m->b * x + m->d * y + m->y;
}

bool draw_move(Draw *draw, double x, double y, const char **reason) {
    Matrix m = state_of(draw)->matrix;
    double place[2];
    if (!are_places((double[]){ x, y }, 2, reason)) {
        return false;
    }
    to_pixels(&m, x, y, place);
    m.x = place[0];
    m.y = place[1];
    return set_matrix(draw, m, reason);
}

static Matrix rotated(const Matrix *m, double cosine, double sine) {
    return (Matrix){ .a = m->a * cosine + m->c * sine,
                     .b = m->b * cosine + m->d * sine,
                     .c = m->c * cosine - m->a * sine,
                     .d = m->d * cosine - m->b * sine,
                     .x = m->x,
                     .y = m->y };
}

bool draw_rotate(Draw *draw, double radians, const char **reason) {
    return are_places(&radians, 1, reason) &&
           set_matrix(draw, rotated(&state_of(draw)->matrix, cos(radians), sin(radians)), reason);
}

bool draw_scale(Draw *draw, double x, double y, const char **reason) {
    Matrix m = state_of(draw)->matrix;
    m.a *= x;
    m.b *= x;
    m.c *= y;
    m.d *= y;
    return are_places((double[]){ x, y }, 2, reason) && set_matrix(draw, m, reason);
}

bool draw_alpha(Draw *draw, double alpha, const char **reason) {
    if (!(alpha >= 0 && alpha <= 1)) {
        return refuse(reason, "alpha must be between 0 and 1");
    }
    state_of(draw)->alpha *= (float)alpha;
    return true;
}

bool draw_shader(Draw *draw, Shader *shader, const double *values, size_t count, const char **reason) {
    Record *record = &draw->records[draw->current];
    Look    look   = { .shader = shader };
    if (count > (size_t)SHADER_VALUES_MAX) {
        return refuse(reason, "a shader has at most 16 numbers");
    }
    for (size_t i = 0; i < count; i++) {
        look.values[i] = (float)values[i];
    }
    if (shader == nullptr) {
        state_of(draw)->look = 0;
        return true;
    }
    const Look *last = record->looks.count > 0 ? (Look *)record->looks.items + record->looks.count - 1 : nullptr;
    if (last == nullptr || memcmp(last, &look, sizeof(look)) != 0) {
        if (!make_room(draw->app, &record->looks, 1, sizeof(Look))) {
            return refuse(reason, "no memory for more in this frame");
        }
        shader_hold(shader);
        ((Look *)record->looks.items)[record->looks.count++] = look;
    }
    state_of(draw)->look = (uint32_t)record->looks.count;
    return true;
}

static int32_t clamp_pixel(double value, int32_t low, int32_t high) {
    return value <= low ? low : value >= high ? high : (int32_t)lround(value);
}

bool draw_clip(Draw *draw, const double box[static 4], const char **reason) {
    State        *state = state_of(draw);
    const Matrix *m     = &state->matrix;
    if (!are_places(box, 2, reason) || !are_sizes(box + 2, 2, reason)) {
        return false;
    }
    double straight = fabs(m->a) + fabs(m->d), turned = fabs(m->b) + fabs(m->c); // One of them is 0 after quarter turns
    if (fmin(straight, turned) > 1e-6 * fmax(straight, turned)) {
        return refuse(reason, "a clip cannot be rotated");
    }
    double a[2], b[2];
    to_pixels(m, box[0], box[1], a);
    to_pixels(m, box[0] + box[2], box[1] + box[3], b);
    PixelBox *clip = &state->clip;
    *clip          = (PixelBox){ .left   = clamp_pixel(fmin(a[0], b[0]), clip->left, clip->right),
                                 .top    = clamp_pixel(fmin(a[1], b[1]), clip->top, clip->bottom),
                                 .right  = clamp_pixel(fmax(a[0], b[0]), clip->left, clip->right),
                                 .bottom = clamp_pixel(fmax(a[1], b[1]), clip->top, clip->bottom) };
    return true;
}

PixelBox draw_visible(const Draw *draw) {
    return draw->states[draw->depth].clip;
}

bool draw_from_pixels(const Draw *draw, double m[static 6]) {
    const Matrix *to   = &draw->states[draw->depth].matrix;
    double        area = to->a * to->d - to->b * to->c;
    if (!(fabs(area) > 1e-9 * hypot(to->a, to->b) * hypot(to->c, to->d)) || !isfinite(1 / area)) {
        return false;
    }
    m[0] = to->d / area;
    m[1] = -to->b / area;
    m[2] = -to->c / area;
    m[3] = to->a / area;
    m[4] = -(m[0] * to->x + m[2] * to->y);
    m[5] = -(m[1] * to->x + m[3] * to->y);
    return true;
}

// ---- Shapes

typedef struct {
    Vertex   *vertices;
    uint32_t *indices;
    uint32_t  base; // The number of the first of these vertices
} Room;

// The caller fills all of it
static bool take_room(Draw *draw, Picture *picture, uint64_t version, size_t vertices, size_t indices, Room *room,
                      const char **reason) {
    Record *record = &draw->records[draw->current];
    if (record->vertices.count + vertices > DRAW_VERTEX_MAX) {
        return refuse(reason, "there is too much in this frame");
    }
    if (!make_room(draw->app, &record->vertices, vertices, sizeof(Vertex)) ||
        !make_room(draw->app, &record->indices, indices, sizeof(uint32_t)) ||
        !make_room(draw->app, &record->batches, 1, sizeof(Batch))) {
        return refuse(reason, "no memory for more in this frame");
    }
    const PixelBox *clip  = &state_of(draw)->clip;
    uint32_t        look  = state_of(draw)->look;
    Batch          *batch = (Batch *)record->batches.items + record->batches.count;
    if (record->batches.count == 0 || batch[-1].picture != picture || batch[-1].version != version ||
        batch[-1].look != look || memcmp(&batch[-1].clip, clip, sizeof(*clip)) != 0) {
        *batch         = (Batch){ .clip = *clip, .first = (uint32_t)record->indices.count, .look = look };
        batch->picture = picture != nullptr ? picture_hold(picture) : nullptr;
        batch->version = version;
        record->batches.count++;
    } else {
        batch--;
    }
    batch->count += (uint32_t)indices;
    *room = (Room){ (Vertex *)record->vertices.items + record->vertices.count,
                    (uint32_t *)record->indices.items + record->indices.count, (uint32_t)record->vertices.count };
    record->vertices.count += vertices;
    record->indices.count += indices;
    return true;
}

// Two triangles of the corners left top, right top, left bottom, right bottom
static void add_corners(const Room *room) {
    static const uint8_t CORNERS[] = { 0, 1, 2, 2, 1, 3 };
    for (int i = 0; i < 6; i++) {
        room->indices[i] = room->base + CORNERS[i];
    }
}

static bool is_clip_empty(const State *state) {
    return state->clip.left >= state->clip.right || state->clip.top >= state->clip.bottom;
}

static void set_color(Vertex *vertex, uint32_t color, float alpha) {
    vertex->color[0] = (uint8_t)(color >> 16);
    vertex->color[1] = (uint8_t)(color >> 8);
    vertex->color[2] = (uint8_t)color;
    vertex->color[3] = (uint8_t)lroundf((float)(color >> 24) * alpha);
}

typedef struct {
    double x, y, half_width, half_height; // x, y: the middle
    double radius, line;
} Shape;

static double mix(double a, double b, double t) {
    return a + (b - a) * t;
}

// The whole picture, or none
typedef struct {
    Picture *picture;
    uint64_t version;
    double   part[4]; // 0 to 1: left, top, right, bottom
} Paint;

static const Paint PLAIN = { .part = { 0, 0, 1, 1 } };

static bool draw_shape(Draw *draw, const Matrix *m, const Shape *shape, const Paint *paint, uint32_t color,
                       const char **reason) {
    const State *state = state_of(draw);
    double       wide = hypot(m->a, m->b), high = hypot(m->c, m->d); // Pixels for each unit in both directions
    Room         room;
    if (is_clip_empty(state) || shape->half_width * wide < 1e-3 || shape->half_height * high < 1e-3 ||
        fabs(m->a * m->d - m->b * m->c) < 1e-9 * wide * high) {
        return true;
    }
    if (!take_room(draw, paint->picture, paint->version, 4, 6, &room, reason)) {
        return false;
    }
    double x = shape->half_width + 1 / wide, y = shape->half_height + 1 / high; // One more pixel for the smooth edge
    for (int i = 0; i < 4; i++) {
        double place[2] = { i % 2 == 0 ? -x : x, i < 2 ? -y : y }, pixel[2];
        to_pixels(m, shape->x + place[0], shape->y + place[1], pixel);
        room.vertices[i] = (Vertex){
            .position = { (float)pixel[0], (float)pixel[1] },
            .place    = { (float)place[0], (float)place[1] },
            .half     = { (float)shape->half_width, (float)shape->half_height },
            .radius   = (float)fmin(shape->radius, fmin(shape->half_width, shape->half_height)),
            .line     = (float)shape->line,
            .part     = { (float)mix(paint->part[0], paint->part[2], 0.5 + place[0] / shape->half_width / 2),
                          (float)mix(paint->part[1], paint->part[3], 0.5 + place[1] / shape->half_height / 2) },
        };
        set_color(&room.vertices[i], color, state->alpha);
    }
    add_corners(&room);
    return true;
}

bool draw_rect(Draw *draw, const double box[static 4], double radius, double line, uint32_t color,
               const char **reason) {
    if (!are_places(box, 2, reason) || !are_sizes((double[]){ box[2], box[3], radius, line }, 4, reason)) {
        return false;
    }
    Shape shape = { box[0] + box[2] / 2, box[1] + box[3] / 2, box[2] / 2, box[3] / 2, radius, line };
    return draw_shape(draw, &state_of(draw)->matrix, &shape, &PLAIN, color, reason);
}

bool draw_circle(Draw *draw, double x, double y, double radius, double line, uint32_t color, const char **reason) {
    if (!are_places((double[]){ x, y }, 2, reason) || !are_sizes((double[]){ radius, line }, 2, reason)) {
        return false;
    }
    Shape shape = { x, y, radius, radius, radius, line };
    return draw_shape(draw, &state_of(draw)->matrix, &shape, &PLAIN, color, reason);
}

// A rectangle whose own x axis goes along the line
bool draw_line(Draw *draw, const double ends[static 4], double width, uint32_t color, const char **reason) {
    if (!are_places(ends, 4, reason) || !are_sizes(&width, 1, reason)) {
        return false;
    }
    double x = ends[2] - ends[0], y = ends[3] - ends[1], length = hypot(x, y), middle[2];
    if (length == 0) {
        return true;
    }
    Matrix m = rotated(&state_of(draw)->matrix, x / length, y / length);
    to_pixels(&state_of(draw)->matrix, ends[0] + x / 2, ends[1] + y / 2, middle);
    m.x         = middle[0];
    m.y         = middle[1];
    Shape shape = { .half_width = length / 2, .half_height = width / 2 };
    return draw_shape(draw, &m, &shape, &PLAIN, color, reason);
}

// ---- Text

float draw_scale_of(const Draw *draw) {
    const Matrix *m = &draw->states[draw->depth].matrix;
    return (float)fmax(hypot(m->a, m->b), hypot(m->c, m->d));
}

static bool draw_piece(Draw *draw, const Matrix *m, const Piece *piece, uint64_t version, uint32_t color,
                       const char **reason) {
    Room room;
    if (!take_room(draw, piece->picture, version, 4, 6, &room, reason)) {
        return false;
    }
    for (int i = 0; i < 4; i++) {
        bool   is_right = i % 2 == 1, is_low = i >= 2;
        double pixel[2];
        to_pixels(m, (double)(piece->x + (is_right ? piece->width : 0)),
                  (double)(piece->y + (is_low ? piece->height : 0)), pixel);
        room.vertices[i] = (Vertex){
            .position = { (float)pixel[0], (float)pixel[1] },
            .place    = { 1, 0 },
            .half     = { -1, -1 }, // Its edges are transparent already
            .part     = { piece->part[is_right ? 2 : 0], piece->part[is_low ? 3 : 1] },
        };
        set_color(&room.vertices[i], color, state_of(draw)->alpha);
    }
    add_corners(&room);
    return true;
}

bool draw_text(Draw *draw, const Glyph *glyph, double x, double y, uint32_t color, const char **reason) {
    Matrix m     = state_of(draw)->matrix;
    double scale = (double)glyph->scale, place[2];
    if (!are_places((double[]){ x, y }, 2, reason)) {
        return false;
    }
    if (is_clip_empty(state_of(draw)) || glyph->count == 0) {
        return true;
    }
    to_pixels(&m, x, y, place);
    m = (Matrix){ m.a / scale, m.b / scale, m.c / scale, m.d / scale, place[0], place[1] };
    // Upright and in the size in which it was painted, each of its pixels becomes one of the screen
    if (fabs(m.a - 1) < 1e-4 && fabs(m.d - 1) < 1e-4 && fabs(m.b) < 1e-4 && fabs(m.c) < 1e-4) {
        m = (Matrix){ 1, 0, 0, 1, round(m.x), round(m.y) };
    }
    for (size_t i = 0; i < glyph->count; i++) {
        if (!draw_piece(draw, &m, &glyph->pieces[i], 0, glyph->has_color ? 0xFFFFFFFF : color, reason)) {
            return false;
        }
    }
    return true;
}

// ---- Pictures

bool draw_picture(Draw *draw, Picture *picture, const double from[static 4], const double box[static 4], uint32_t color,
                  const char **reason) {
    const Matrix *m     = &state_of(draw)->matrix;
    double        width = picture_width(picture), height = picture_height(picture);
    if (!are_places(box, 2, reason) || !are_sizes(box + 2, 2, reason)) {
        return false;
    }
    if (!(from[0] >= 0 && from[1] >= 0 && from[2] >= 0 && from[3] >= 0 && from[0] + from[2] <= width &&
          from[1] + from[3] <= height)) {
        return refuse(reason, "this part is not inside of the picture");
    }
    if (is_clip_empty(state_of(draw)) || box[2] == 0 || box[3] == 0 || picture_is_lost(picture)) {
        return true;
    }
    uint64_t version = picture_version(picture);
    double   part[]  = { from[0] / width, from[1] / height, (from[0] + from[2]) / width, (from[1] + from[3]) / height };
    if (fabs(m->b) < 1e-9 && fabs(m->c) < 1e-9) { // Upright ones have hard edges, so that tiles leave no gaps
        Piece piece = {
            picture,       (float)box[0], (float)box[1],
            (float)box[2], (float)box[3], { (float)part[0], (float)part[1], (float)part[2], (float)part[3] }
        };
        return draw_piece(draw, m, &piece, version, color, reason);
    }
    Shape shape = { box[0] + box[2] / 2, box[1] + box[3] / 2, box[2] / 2, box[3] / 2, 0, 0 };
    Paint paint = { picture, version, { part[0], part[1], part[2], part[3] } };
    return draw_shape(draw, m, &shape, &paint, color, reason);
}

// ---- Polygons

typedef struct {
    float (*points)[2]; // In pixels, without those that are at the same place as the one before
    float (*parts)[2];
    uint32_t *links, *indices;
    uint32_t  count;
} Polygon;

static bool find_points(Draw *draw, const double *points, size_t count, Polygon *polygon) {
    Arena *arena  = &draw->app->call;
    double low[2] = { INFINITY, INFINITY }, high[2] = { -INFINITY, -INFINITY };
    *polygon = (Polygon){ .points  = arena_push(arena, count * sizeof(*polygon->points), 8),
                          .parts   = arena_push(arena, count * sizeof(*polygon->parts), 8),
                          .links   = arena_push(arena, 2 * count * sizeof(uint32_t), 8),
                          .indices = arena_push(arena, 3 * count * sizeof(uint32_t), 8) };
    if (polygon->points == nullptr || polygon->parts == nullptr || polygon->links == nullptr ||
        polygon->indices == nullptr) {
        return false;
    }
    for (size_t i = 0; i < count * 2; i++) {
        low[i % 2]  = fmin(low[i % 2], points[i]);
        high[i % 2] = fmax(high[i % 2], points[i]);
    }
    for (size_t i = 0; i < count; i++) {
        double       pixel[2];
        const float *last = polygon->count > 0 ? polygon->points[polygon->count - 1] : nullptr;
        to_pixels(&state_of(draw)->matrix, points[2 * i], points[2 * i + 1], pixel);
        float *place = polygon->points[polygon->count], *part = polygon->parts[polygon->count];
        for (int j = 0; j < 2; j++) {
            place[j] = (float)pixel[j];
            part[j]  = high[j] > low[j] ? (float)((points[2 * i + (size_t)j] - low[j]) / (high[j] - low[j])) : 0;
        }
        polygon->count += last == nullptr || hypotf(place[0] - last[0], place[1] - last[1]) > 1e-3f;
    }
    const float *first = polygon->points[0], *last = polygon->points[polygon->count - 1];
    polygon->count -= polygon->count > 1 && hypotf(first[0] - last[0], first[1] - last[1]) <= 1e-3f;
    return true;
}

// How far a corner moves when both of its edges move out by one pixel
static void find_corner(const Polygon *polygon, uint32_t i, float sign, float result[static 2]) {
    uint32_t     count = polygon->count;
    const float *a = polygon->points[(i + count - 1) % count], *b = polygon->points[i],
                *c = polygon->points[(i + 1) % count];
    float in[2] = { b[0] - a[0], b[1] - a[1] }, out[2] = { c[0] - b[0], c[1] - b[1] };
    float in_length = hypotf(in[0], in[1]), out_length = hypotf(out[0], out[1]);
    float x = in[1] / in_length + out[1] / out_length, y = -in[0] / in_length - out[0] / out_length;
    float square = x * x + y * y; // 4 when it is straight. Sharp corners would move without an end
    float factor = sign * 2 / fmaxf(square, 0.5f);
    result[0]    = x * factor;
    result[1]    = y * factor;
}

static bool add_polygon(Draw *draw, const Polygon *polygon, uint32_t color, const char **reason) {
    size_t   triangles = polygon_triangles(polygon->points, polygon->count, polygon->links, polygon->indices);
    uint32_t count     = polygon->count;
    double   area      = 0;
    Room     room;
    if (triangles == 0) {
        return true;
    }
    if (!take_room(draw, nullptr, 0, 2 * (size_t)count, triangles + 6 * (size_t)count, &room, reason)) {
        return false;
    }
    for (uint32_t i = 0; i < count; i++) {
        const float *a = polygon->points[i], *b = polygon->points[(i + 1) % count], *o = polygon->points[0];
        area += (double)(a[0] - o[0]) * (double)(b[1] - o[1]) - (double)(a[1] - o[1]) * (double)(b[0] - o[0]);
    }
    for (uint32_t i = 0; i < count; i++) {
        float corner[2];
        find_corner(polygon, i, area < 0 ? -1 : 1, corner);
        for (uint32_t j = 0; j < 2; j++) { // Half a pixel inside it covers everything, half a pixel outside nothing
            float   side   = j == 0 ? -0.5f : 0.5f;
            Vertex *vertex = &room.vertices[2 * i + j];
            *vertex        = (Vertex){
                .position = { polygon->points[i][0] + corner[0] * side, polygon->points[i][1] + corner[1] * side },
                .place    = { j == 0 ? 1 : 0, 0 },
                .half     = { -1, -1 },
                .part     = { polygon->parts[i][0], polygon->parts[i][1] },
            };
            set_color(vertex, color, state_of(draw)->alpha);
        }
        uint32_t  inside = room.base + 2 * i, next = room.base + 2 * ((i + 1) % count);
        uint32_t *edge = &room.indices[triangles + 6 * (size_t)i];
        memcpy(edge, (uint32_t[]){ inside, inside + 1, next, next, inside + 1, next + 1 }, 6 * sizeof(uint32_t));
    }
    for (size_t i = 0; i < triangles; i++) {
        room.indices[i] = room.base + 2 * polygon->indices[i];
    }
    return true;
}

bool draw_polygon(Draw *draw, const double *points, size_t count, uint32_t color, const char **reason) {
    if (count < 3 || count > POLYGON_MAX) {
        return refuse(reason, "a polygon has 3 to 1,000 points");
    }
    if (!are_places(points, count * 2, reason)) {
        return false;
    }
    if (is_clip_empty(state_of(draw))) {
        return true;
    }
    Polygon polygon;
    size_t  mark = draw->app->call.used;
    bool    ok   = find_points(draw, points, count, &polygon) ? add_polygon(draw, &polygon, color, reason)
                                                              : refuse(reason, "no memory for this polygon");
    arena_reset(&draw->app->call, mark);
    return ok;
}
