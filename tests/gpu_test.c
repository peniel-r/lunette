// What the GPU draws, read back from it. Nothing appears on the screen
#include "gpu/draw.h"
#include "gpu/gpu.h"
#include "gpu/shader.h"
#include "kernel/app.h"
#include "test.h"

#include <math.h>
#include <stdlib.h>

constexpr uint32_t RED = 0xFFFF0000, WHITE = 0xFFFFFFFF, BLACK = 0xFF000000;
constexpr double   PI = 3.14159265358979;

static uint8_t     g_pixels[300][300][4]; // Of the last frame, whose size is in g_width
static uint32_t    g_width;
static const char *g_reason = "";

static void begin(Draw *draw, float scale) {
    g_reason = "";
    draw_begin(draw, 100, 100, scale, BLACK);
}

static bool finish(Gpu *gpu, Draw *draw) {
    static uint8_t bytes[sizeof(g_pixels)];
    Frame          frame = draw_frame(draw);
    g_width              = frame.width_px;
    if (!gpu_read(gpu, draw, bytes)) {
        g_reason = "the GPU does not answer";
        return false;
    }
    for (uint32_t y = 0; y < frame.height_px; y++) {
        memcpy(g_pixels[y], bytes + (size_t)y * g_width * 4, (size_t)g_width * 4);
    }
    return true;
}

// Whether a pixel has this color, with the small differences that GPUs may have
static bool is(int x, int y, uint32_t color) {
    static char    text[80];
    const uint8_t *p     = g_pixels[y][x];
    int            red   = p[0] - (int)(color >> 16 & 255);
    int            green = p[1] - (int)(color >> 8 & 255);
    int            blue  = p[2] - (int)(color & 255);
    bool           ok    = abs(red) <= 1 && abs(green) <= 1 && abs(blue) <= 1;
    if (!ok && g_reason[0] == 0) {
        snprintf(text, sizeof(text), "(%d, %d) is %02x%02x%02x, not %06x", x, y, p[0], p[1], p[2], color & 0xFFFFFF);
        g_reason = text;
    }
    return ok;
}

static bool rect(Draw *draw, double x, double y, double width, double height, double radius, double line,
                 uint32_t color) {
    return draw_rect(draw, (double[]){ x, y, width, height }, radius, line, color, &g_reason);
}

static void check_shapes(Gpu *gpu, Draw *draw) {
    begin(draw, 1);
    bool ok = rect(draw, 10, 10, 30, 20, 0, 0, RED) && finish(gpu, draw);
    ok      = ok && is(10, 10, RED) && is(39, 29, RED) && is(9, 15, BLACK) && is(40, 15, BLACK) && is(20, 9, BLACK);
    check(ok && is(20, 30, BLACK), "a rectangle has exactly its pixels", g_reason);

    begin(draw, 1.5f);
    ok = rect(draw, 10, 10, 30, 20, 0, 0, RED) && finish(gpu, draw);
    ok = ok && g_width == 150 && is(15, 15, RED) && is(59, 44, RED) && is(14, 20, BLACK) && is(60, 20, BLACK);
    check(ok, "also at 150 %", g_reason);

    begin(draw, 1);
    ok = rect(draw, 10.5, 10, 10, 10, 0, 0, WHITE) && finish(gpu, draw) && is(10, 15, 0x808080) && is(20, 15, 0x808080);
    check(ok && is(11, 15, WHITE), "half a pixel is half as bright", g_reason);

    begin(draw, 1);
    ok = rect(draw, 10, 10, 0.5, 10, 0, 0, WHITE) && finish(gpu, draw) && is(10, 15, 0x808080) && is(9, 15, BLACK);
    check(ok && is(11, 15, BLACK), "so is one that is half a pixel wide", g_reason);

    begin(draw, 1);
    ok = rect(draw, 10, 10, 40, 40, 12, 0, RED) && finish(gpu, draw);
    check(ok && is(10, 10, BLACK) && is(12, 12, BLACK) && is(15, 15, RED) && is(10, 30, RED) && is(49, 30, RED),
          "round corners are empty", g_reason);

    begin(draw, 1);
    ok = draw_circle(draw, 50, 50, 20, 4, RED, &g_reason) && finish(gpu, draw);
    check(ok && is(50, 50, BLACK) && is(50, 32, RED) && is(68, 50, RED) && is(50, 35, BLACK) && is(50, 28, BLACK),
          "a circle with a line is empty in its middle", g_reason);

    begin(draw, 1);
    ok = rect(draw, 10, 10, 40, 40, 0, 2, RED) && finish(gpu, draw);
    check(ok && is(10, 10, RED) && is(11, 30, RED) && is(12, 30, BLACK) && is(49, 49, RED) && is(48, 47, RED) &&
              is(47, 47, BLACK),
          "so is a rectangle", g_reason);

    begin(draw, 1);
    ok = draw_line(draw, (double[]){ 10, 20, 60, 20 }, 2, RED, &g_reason) &&
         draw_line(draw, (double[]){ 10, 40, 60, 90 }, 4, RED, &g_reason) && finish(gpu, draw);
    check(ok && is(30, 19, RED) && is(30, 20, RED) && is(30, 18, BLACK) && is(30, 21, BLACK) && is(61, 20, BLACK) &&
              is(35, 65, RED) && is(35, 60, BLACK),
          "lines", g_reason);

    static const double CORNER[] = { 10, 10, 60, 10, 60, 30, 30, 30, 30, 60, 10, 60 };
    begin(draw, 1);
    ok = draw_polygon(draw, CORNER, 6, RED, &g_reason) && finish(gpu, draw);
    check(ok && is(11, 11, RED) && is(58, 28, RED) && is(28, 58, RED) && is(32, 32, BLACK) && is(50, 50, BLACK) &&
              is(20, 20, RED) && is(29, 45, RED) && is(31, 45, BLACK) && is(9, 30, BLACK),
          "a polygon of an L", g_reason);
}

static void check_colors(Gpu *gpu, Draw *draw) {
    begin(draw, 1);
    bool ok = rect(draw, 0, 0, 50, 50, 0, 0, 0x80FFFFFF) && draw_alpha(draw, 0.5, &g_reason) &&
              rect(draw, 50, 0, 50, 50, 0, 0, WHITE) && rect(draw, 50, 0, 50, 50, 0, 0, RED) && finish(gpu, draw);
    check(ok && is(20, 20, 0x808080) && is(70, 20, 0xC04040), "half transparent colors", g_reason);
    draw_begin(draw, 100, 100, 1, 0xFF123456);
    check(finish(gpu, draw) && is(0, 0, 0x123456) && is(99, 99, 0x123456), "the background", g_reason);
}

static void check_places(Gpu *gpu, Draw *draw) {
    begin(draw, 1);
    bool ok = draw_push(draw, &g_reason) && draw_clip(draw, (double[]){ 20, 20, 10, 10 }, &g_reason) &&
              rect(draw, 0, 0, 100, 100, 0, 0, RED) && draw_pop(draw, &g_reason) &&
              rect(draw, 80, 80, 10, 10, 0, 0, RED) && finish(gpu, draw);
    check(ok && is(20, 20, RED) && is(29, 29, RED) && is(19, 25, BLACK) && is(30, 25, BLACK) && is(85, 85, RED),
          "a clip cuts, until the pop", g_reason);

    begin(draw, 1);
    ok = draw_move(draw, 50, 50, &g_reason) && draw_rotate(draw, PI / 2, &g_reason) &&
         rect(draw, 10, 0, 30, 10, 0, 0, RED) && finish(gpu, draw);
    check(ok && is(45, 65, RED) && is(41, 88, RED) && is(55, 65, BLACK) && is(65, 55, BLACK) && is(45, 55, BLACK),
          "a quarter turn is clockwise", g_reason);

    begin(draw, 1);
    ok = draw_scale(draw, 4, 1, &g_reason) && draw_circle(draw, 10, 20, 8, 0, RED, &g_reason) && finish(gpu, draw);
    check(ok && is(10, 20, RED) && is(70, 20, RED) && is(74, 20, BLACK) && is(40, 13, RED) && is(40, 10, BLACK) &&
              is(12, 13, BLACK),
          "a circle that is stretched", g_reason);

    begin(draw, 1);
    ok = draw_scale(draw, -1, 1, &g_reason) && rect(draw, -30, 10, 20, 20, 0, 0, RED) &&
         draw_polygon(draw, (double[]){ -30, 50, -10, 50, -10, 70, -30, 70 }, 4, RED, &g_reason) && finish(gpu, draw);
    check(ok && is(10, 10, RED) && is(29, 29, RED) && is(31, 20, BLACK) && is(12, 52, RED) && is(8, 60, BLACK),
          "a mirror", g_reason);
}

static double random_number(void) {
    static const double SPECIAL[] = { 0, -1, 1e6, -1e6, 1e-9, NAN, INFINITY, 0.5 };
    int                 kind      = rand() % 40;
    return kind < 8 ? SPECIAL[kind] : rand() % 20'000 / 100.0 - (kind < 14 ? 100 : 0);
}

static void check_random(Gpu *gpu, Draw *draw) {
    double numbers[40];
    bool   ok = true;
    srand(7);
    for (int frame = 0; frame < 20 && ok; frame++) {
        begin(draw, frame % 2 == 0 ? 1 : 2);
        for (int i = 0; i < 1000; i++) {
            const char *reason;
            uint32_t    color = (uint32_t)rand() << 16 ^ (uint32_t)rand();
            for (size_t j = 0; j < sizeof(numbers) / sizeof(numbers[0]); j++) {
                numbers[j] = random_number();
            }
            switch (rand() % 12) {
                case 0:
                    draw_push(draw, &reason);
                    break;
                case 1:
                case 2:
                    draw_pop(draw, &reason);
                    break;
                case 3:
                    draw_move(draw, numbers[0], numbers[1], &reason);
                    break;
                case 4:
                    draw_rotate(draw, numbers[0], &reason);
                    break;
                case 5:
                    draw_scale(draw, numbers[0] / 50, numbers[1] / 50, &reason);
                    break;
                case 6:
                    draw_clip(draw, numbers, &reason);
                    break;
                case 7:
                    draw_alpha(draw, numbers[0] / 100, &reason);
                    break;
                case 8:
                    draw_circle(draw, numbers[0], numbers[1], numbers[2], numbers[3], color, &reason);
                    break;
                case 9:
                    draw_line(draw, numbers, numbers[4], color, &reason);
                    break;
                case 10:
                    draw_polygon(draw, numbers, (size_t)(rand() % 21), color, &reason);
                    break;
                default:
                    draw_rect(draw, numbers, numbers[4], numbers[5], color, &reason);
                    break;
            }
        }
        ok = finish(gpu, draw);
    }
    begin(draw, 1);
    ok = ok && rect(draw, 10, 10, 30, 20, 0, 0, RED) && finish(gpu, draw) && is(20, 20, RED);
    check(ok, "20,000 random calls do no harm", g_reason);
}

static void check_shaders(Gpu *gpu, App *app) {
    static const uint8_t SWAP[] = {
#embed "shaders/swap.dxil"
    };
    static uint8_t file[sizeof(SWAP)];
    Error          error  = {};
    Shader        *shader = shader_create(gpu, app, SWAP, sizeof(SWAP), &error);
    check(shader != nullptr, "a shader", error.message);
    shader_release(shader);
    int fine = 0;
    srand(11);
    for (int i = 0; i < 300; i++) {
        memcpy(file, SWAP, sizeof(SWAP));
        for (int j = rand() % 4; j >= 0; j--) {
            file[(size_t)rand() % sizeof(file)] = (uint8_t)rand();
        }
        error  = (Error){};
        shader = shader_create(gpu, app, file, sizeof(file), &error);
        fine += shader != nullptr;
        shader_release(shader);
        if (shader == nullptr && error.code == nullptr) {
            check(false, "a damaged shader has an error", "it has none");
        }
    }
    char text[60];
    snprintf(text, sizeof(text), "%d of 300 were taken", fine);
    check(fine < 10, "damaged shaders do no harm", text);
    puts(text);
}

int main(void) {
    static const Package PACKAGE = { .name = "test" };
    App                  app;
    Error                error = {};
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (!app_open(&app, &PACKAGE)) {
        check(false, "an app", "no memory");
        return test_end();
    }
    Gpu  *gpu  = gpu_create(&error);
    Draw *draw = draw_create(&app);
    check(gpu != nullptr && draw != nullptr, "there is a GPU with Direct3D 12", error.message);
    if (gpu != nullptr && draw != nullptr) {
        check_shapes(gpu, draw);
        check_colors(gpu, draw);
        check_places(gpu, draw);
        check_random(gpu, draw);
        check_shaders(gpu, &app);
    }
    draw_destroy(draw);
    gpu_destroy(gpu);
    check(app.memory == 0, "its memory is given back", "it is not");
    app_close(&app);
    return test_end();
}
