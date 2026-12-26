// Recording what a canvas shows. No GPU is needed for this
#include "gpu/draw.h"
#include "gpu/polygon.h"
#include "kernel/app.h"
#include "test.h"

#include <math.h>
#include <stdlib.h>

constexpr uint32_t RED = 0xFFFF0000, BLUE = 0xFF0000FF;

static void begin(Draw *draw) {
    draw_begin(draw, 100, 50, 1, 0xFF000000);
}

// ---- Mistakes

typedef bool (*Try)(Draw *draw, double bad, int which, const char **reason); // `which`: the argument that is bad

static double pick(double bad, int which, int argument, double good) {
    return which == argument ? bad : good;
}

static bool try_move(Draw *draw, double bad, int which, const char **reason) {
    return draw_move(draw, pick(bad, which, 0, 1), pick(bad, which, 1, 1), reason);
}

static bool try_rotate(Draw *draw, double bad, int, const char **reason) {
    return draw_rotate(draw, bad, reason);
}

static bool try_scale(Draw *draw, double bad, int which, const char **reason) {
    return draw_scale(draw, pick(bad, which, 0, 1), pick(bad, which, 1, 1), reason);
}

static bool try_alpha(Draw *draw, double bad, int, const char **reason) {
    return draw_alpha(draw, bad, reason);
}

static bool try_clip(Draw *draw, double bad, int which, const char **reason) {
    double box[4] = { 1, 1, 1, 1 };
    box[which]    = bad;
    return draw_clip(draw, box, reason);
}

static bool try_rect(Draw *draw, double bad, int which, const char **reason) {
    double all[6] = { 1, 1, 1, 1, 1, 1 };
    all[which]    = bad;
    return draw_rect(draw, all, all[4], all[5], RED, reason);
}

static bool try_circle(Draw *draw, double bad, int which, const char **reason) {
    return draw_circle(draw, pick(bad, which, 0, 1), pick(bad, which, 1, 1), pick(bad, which, 2, 1),
                       pick(bad, which, 3, 1), RED, reason);
}

static bool try_line(Draw *draw, double bad, int which, const char **reason) {
    double all[5] = { 1, 1, 2, 2, 1 };
    all[which]    = bad;
    return draw_line(draw, all, all[4], RED, reason);
}

static bool try_polygon(Draw *draw, double bad, int which, const char **reason) {
    double points[6] = { 0, 0, 1, 0, 0, 1 };
    points[which]    = bad;
    return draw_polygon(draw, points, 3, RED, reason);
}

static void check_mistakes(Draw *draw) {
    static const struct {
        const char *name;
        Try         run;
        int         arguments;
    } ALL[] = { { "move", try_move, 2 },     { "rotate", try_rotate, 1 }, { "scale", try_scale, 2 },
                { "alpha", try_alpha, 1 },   { "clip", try_clip, 4 },     { "rect", try_rect, 6 },
                { "circle", try_circle, 4 }, { "line", try_line, 5 },     { "polygon", try_polygon, 6 } };
    static const double BAD[] = { NAN, INFINITY, -INFINITY, 1e7, -1e7 };
    for (size_t i = 0; i < sizeof(ALL) / sizeof(ALL[0]); i++) {
        bool ok = true;
        begin(draw);
        for (size_t j = 0; j < sizeof(BAD) / sizeof(BAD[0]); j++) {
            for (int which = 0; which < ALL[i].arguments; which++) {
                const char *reason = nullptr;
                ok                 = ok && !ALL[i].run(draw, BAD[j], which, &reason) && reason != nullptr;
            }
        }
        Frame frame = draw_frame(draw);
        check(ok && frame.vertex_count == 0 && frame.batch_count == 0, "numbers that are no places are refused",
              ALL[i].name);
        const char *reason = "";
        check(ALL[i].run(draw, 1, 0, &reason), "and right ones are not", reason);
    }
    const char *reason = nullptr;
    begin(draw);
    check(!draw_rect(draw, (double[]){ 0, 0, -1, 1 }, 0, 0, RED, &reason) && reason != nullptr,
          "a negative width is refused", "it is not");
    check(!draw_alpha(draw, 1.5, &reason) && !draw_alpha(draw, -0.5, &reason), "an alpha is between 0 and 1", "not");
    check(!draw_polygon(draw, (double[]){ 0, 0, 1, 1 }, 2, RED, &reason), "a polygon has three points", "not");
}

static void check_stack(Draw *draw) {
    const char *reason = nullptr;
    bool        ok     = true;
    begin(draw);
    check(!draw_pop(draw, &reason) && reason != nullptr, "a pop needs a push", "it does not");
    for (int i = 0; i < 64; i++) {
        ok = ok && draw_push(draw, &reason) && draw_scale(draw, 1e5, 1e5, &reason) == (i < 1);
    }
    check(ok && !draw_push(draw, &reason), "64 pushes, and no more; nor a scale without an end", reason);
    begin(draw);
    ok = draw_push(draw, &reason) && draw_move(draw, 10, 0, &reason) && draw_pop(draw, &reason) &&
         draw_rect(draw, (double[]){ 0, 0, 10, 10 }, 0, 0, RED, &reason);
    check(ok && draw_frame(draw).vertices[0].position[0] < 1, "a pop brings the place back", "it does not");
    begin(draw);
    ok = draw_rotate(draw, 0.5, &reason) && !draw_clip(draw, (double[]){ 0, 0, 10, 10 }, &reason);
    check(ok, "a rotated clip is refused", "it is not");
}

// ---- Batches

static void check_back(Draw *draw) {
    const char *reason;
    double      m[6];
    begin(draw);
    bool ok = draw_push(draw, &reason) && draw_move(draw, 30, 20, &reason) &&
              draw_rotate(draw, acos(-1) / 2, &reason) && draw_scale(draw, 2, 4, &reason) &&
              draw_clip(draw, (double[]){ 0, 0, 5, 10 }, &reason) && draw_from_pixels(draw, m);
    // (5, 10) is scaled to (10, 40), turned to (-40, 10), and moved to (-10, 30)
    double scale = (double)draw_frame(draw).scale, x = -10 * scale, y = 30 * scale;
    check(ok && fabs(m[0] * x + m[2] * y + m[4] - 5) < 1e-4 && fabs(m[1] * x + m[3] * y + m[5] - 10) < 1e-4,
          "pixels are found in units that are turned", "somewhere else");
    PixelBox clip = draw_visible(draw);
    check(clip.left == 0 && fabs((double)clip.right - 30 * scale) <= 1 && fabs((double)clip.top - 20 * scale) <= 1 &&
              fabs((double)clip.bottom - 30 * scale) <= 1,
          "what can be seen is known in pixels", "something else");
    ok = draw_pop(draw, &reason) && draw_scale(draw, 0, 1, &reason);
    check(ok && !draw_from_pixels(draw, m), "nothing is found in a line", "it is");
}

static void check_batches(Draw *draw) {
    const char *reason = "";
    bool        ok     = true;
    begin(draw);
    for (int i = 0; i < 1000; i++) {
        ok = ok && draw_rect(draw, (double[]){ i, 0, 5, 5 }, 0, 0, RED, &reason);
    }
    Frame frame = draw_frame(draw);
    check(ok && frame.batch_count == 1 && frame.vertex_count == 4000 && frame.index_count == 6000 &&
              frame.batches[0].first == 0 && frame.batches[0].count == 6000,
          "1000 rectangles are one batch", reason);

    begin(draw);
    ok            = draw_rect(draw, (double[]){ 0, 0, 5, 5 }, 0, 0, RED, &reason) && draw_push(draw, &reason) &&
                    draw_clip(draw, (double[]){ 10, 10, 20, 100 }, &reason) &&
                    draw_clip(draw, (double[]){ 0, 0, 20, 100 }, &reason) &&
                    draw_rect(draw, (double[]){ 0, 0, 50, 50 }, 0, 0, RED, &reason) && draw_pop(draw, &reason) &&
                    draw_rect(draw, (double[]){ 0, 0, 5, 5 }, 0, 0, RED, &reason);
    frame         = draw_frame(draw);
    PixelBox clip = frame.batch_count == 3 ? frame.batches[1].clip : (PixelBox){};
    check(ok && clip.left == 10 && clip.top == 10 && clip.right == 20 && clip.bottom == 50,
          "a clip in a clip is what both have", reason);

    begin(draw);
    ok = draw_clip(draw, (double[]){ 200, 0, 20, 20 }, &reason) &&
         draw_rect(draw, (double[]){ 0, 0, 5, 5 }, 0, 0, RED, &reason);
    check(ok && draw_frame(draw).batch_count == 0, "nothing is drawn in a clip outside", reason);

    begin(draw);
    ok = draw_scale(draw, 0, 0, &reason) && draw_rect(draw, (double[]){ 0, 0, 5, 5 }, 0, 0, RED, &reason) &&
         draw_circle(draw, 0, 0, 0, 0, RED, &reason) && draw_line(draw, (double[]){ 1, 1, 1, 1 }, 1, RED, &reason) &&
         draw_polygon(draw, (double[]){ 1, 1, 1, 1, 1, 1 }, 3, RED, &reason);
    check(ok && draw_frame(draw).batch_count == 0, "what has no size is nothing", reason);
}

static void check_same(Draw *draw) {
    static const uint32_t COLORS[] = { RED, RED, BLUE, BLUE };
    bool                  same[4];
    const char           *reason = "";
    for (int i = 0; i < 4; i++) {
        begin(draw);
        draw_rect(draw, (double[]){ 0, 0, 5, 5 }, 0, 0, COLORS[i], &reason);
        same[i] = draw_is_same(draw);
    }
    check(same[1] && !same[2] && same[3], "a frame like the last one is noticed, and another color", reason);
    begin(draw);
    check(!draw_is_same(draw), "less is not the same", "it is");
    draw_begin(draw, 100, 51, 1, 0xFF000000);
    check(!draw_is_same(draw), "another size is not the same", "it is");
}

static void check_limit(App *app) {
    Draw       *draw   = draw_create(app);
    const char *reason = nullptr;
    int         count  = 0;
    begin(draw);
    while (count < 300'000 && draw_rect(draw, (double[]){ 0, 0, 5, 5 }, 0, 0, RED, &reason)) {
        count++;
    }
    check(count == 250'000 && reason != nullptr, "a million corners in a frame, and no more", reason);
    draw_destroy(draw);
    check(app->memory == 0, "its memory is given back", "it is not");
    app->memory_max = 100'000;
    draw            = draw_create(app);
    begin(draw);
    for (count = 0; count < 10'000 && draw_rect(draw, (double[]){ 0, 0, 5, 5 }, 0, 0, RED, &reason);) {
        count++;
    }
    check(count > 10 && count < 10'000, "the memory of the app is a limit too", reason);
    draw_destroy(draw);
    check(app->memory == 0, "its memory is given back after that", "it is not");
    app->memory_max = 512 << 20;
}

// ---- Triangles

static double area_of(const float *a, const float *b, const float *c) {
    return ((double)(b[0] - a[0]) * (c[1] - a[1]) - (double)(b[1] - a[1]) * (c[0] - a[0])) / 2;
}

// Of all triangles. Negative if an index is wrong
static double area_of_triangles(float (*points)[2], uint32_t count) {
    static uint32_t indices[3 * POLYGON_MAX], links[2 * POLYGON_MAX];
    size_t          used = polygon_triangles(points, count, links, indices);
    double          area = 0;
    for (size_t i = 0; i < used; i += 3) {
        if (indices[i] >= count || indices[i + 1] >= count || indices[i + 2] >= count) {
            return -1;
        }
        area += fabs(area_of(points[indices[i]], points[indices[i + 1]], points[indices[i + 2]]));
    }
    return used <= 3 * (size_t)(count - 2) ? area : -2;
}

static void check_triangles(void) {
    float  corner[][2] = { { 0, 0 }, { 2, 0 }, { 2, 1 }, { 1, 1 }, { 1, 2 }, { 0, 2 } };
    double area        = area_of_triangles(corner, 6);
    char   text[60];
    snprintf(text, sizeof(text), "%g", area);
    check(fabs(area - 3) < 1e-6, "an L has the area of an L", text);
    float turned[6][2];
    for (int i = 0; i < 6; i++) {
        memcpy(turned[i], corner[5 - i], sizeof(turned[i]));
    }
    check(fabs(area_of_triangles(turned, 6) - 3) < 1e-6, "in the other direction as well", "not");
    check(area_of_triangles((float[][2]){ { 0, 0 }, { 2, 2 }, { 2, 0 }, { 0, 2 } }, 4) >= 0,
          "one that crosses itself is something", "a wrong index");

    // Stars, whose area is known from their corners
    static float star[POLYGON_MAX][2];
    bool         ok = true;
    srand(1);
    for (int round = 0; round < 300 && ok; round++) {
        uint32_t count = 3 + (uint32_t)rand() % (round < 290 ? 30 : POLYGON_MAX - 2);
        double   right = 0;
        for (uint32_t i = 0; i < count; i++) {
            double angle = 6.283185307 * i / count, radius = 100 + rand() % 900;
            star[i][0] = (float)(cos(angle) * radius);
            star[i][1] = (float)(sin(angle) * radius);
        }
        for (uint32_t i = 0; i < count; i++) {
            right += area_of((float[]){ 0, 0 }, star[i], star[(i + 1) % count]);
        }
        area = area_of_triangles(star, count);
        ok   = fabs(area - fabs(right)) < fabs(right) * 1e-3;
        snprintf(text, sizeof(text), "%u corners: %g, not %g", count, area, right);
    }
    check(ok, "stars have their area", text);
    ULONGLONG start = GetTickCount64();
    for (int round = 0; round < 10; round++) {
        for (uint32_t i = 0; i < POLYGON_MAX; i++) {
            star[i][0] = (float)(rand() % 1000);
            star[i][1] = (float)(rand() % 1000);
        }
        ok = ok && area_of_triangles(star, POLYGON_MAX) >= 0;
    }
    snprintf(text, sizeof(text), "%llu ms for ten", GetTickCount64() - start);
    check(ok && GetTickCount64() - start < 1000, "a thousand corners anywhere do not take long", text);
}

int main(void) {
    static const Package PACKAGE = { .name = "test" };
    App                  app;
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (!app_open(&app, &PACKAGE)) {
        check(false, "an app", "no memory");
        return test_end();
    }
    Draw *draw = draw_create(&app);
    check_mistakes(draw);
    check_stack(draw);
    check_back(draw);
    check_batches(draw);
    check_same(draw);
    draw_destroy(draw);
    check_limit(&app);
    check_triangles();
    app_close(&app);
    return test_end();
}
