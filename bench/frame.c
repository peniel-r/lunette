// What a frame costs, from Lua to the GPU: `zig build bench`. On a desktop that nobody sees, where the screen does not
// slow it down. Fails if the main thread needs too long for the frame in the middle
#include "../tests/script_test.h"
#include "ui/canvas.h"

constexpr int WARM_UP = 60, FRAMES = 600;

static const char SHAPES[] =
    "local w w = ui.window({ title = 'x', width = 800, height = 600 }, { ui.canvas { width = 760, height = 560, "
    "on_frame = function(g, dt)\n"
    "T = (T or 0) + 1 for i = 1, 250 do local x, y = i * 37 % 760, (i * 91 + T) % 560\n"
    "g:rect(x, y, 20, 12, '#1e90ff', 4) g:circle(y, x % 560, 8, '#ff8000') g:line(x, y, y, x % 560, '#ffffff40', 2)\n"
    "g:push() g:move(x, y) g:rotate(T + i) g:rect(-5, -5, 10, 10, '#40c040') g:pop() end end } })";

// 125 rows with 2 texts each, of which 25 are others in each frame
static const char BOXES[] =
    "local w w = ui.window({ title = 'x', width = 800, height = 600 }, { ui.canvas { width = 760, height = 560, "
    "on_frame = function(g)\n"
    "T = (T or 0) + 1 local list = { scroll = true, padding = 8, gap = 4, border = '#ffffff', line = T % 2 + 1 }\n"
    "for i = 1, 125 do list[i] = { row = true, width = 'grow', padding = 6, gap = 8, background = '#303030', radius = "
    "4, hover = '#404040', on_click = function() end, { width = 12, height = 12, background = '#1e90ff', radius = 6 "
    "}, { text = 'Row number ' .. i, width = 'grow' }, { text = i % 5 == 0 and tostring(T * i) or 'the same' } } end\n"
    "g:layout(list) end } })";

static uint64_t cycles(void) {
    ULONG64 count = 0;
    QueryThreadCycleTime(GetCurrentThread(), &count);
    return count;
}

static double seconds(void) {
    LARGE_INTEGER now, each;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&each);
    return (double)now.QuadPart / (double)each.QuadPart;
}

static double cycles_per_ms(void) {
    uint64_t before = cycles();
    double   start = seconds(), now = start;
    while (now - start < 0.2) {
        now = seconds();
    }
    return (double)(cycles() - before) / (now - start) / 1000;
}

static int compare(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static bool measure(const char *what, const char *code, double most) {
    static const Module *const ALL[]   = { &GPU_MODULE, &UI_MODULE };
    static const Package       PACKAGE = { .name = "bench" };
    static double              frames[WARM_UP + FRAMES];
    Running                    running;
    if (!running_start_with(&running, &PACKAGE, ALL, 2)) {
        puts("the app does not start");
        return false;
    }
    Scheduler *scheduler = &running.scheduler;
    Ui        *ui        = ui_of(&running.app);
    bool       ok        = host_load(host_state(running.host), "@bench.lua", code, strlen(code)) == HOST_OK &&
                           scheduler_start(scheduler, 0) != nullptr;
    double     speed = cycles_per_ms(), start = 0;
    uint64_t   before = cycles(), shown = 0;
    int        count = 0;
    while (ok && count < WARM_UP + FRAMES && scheduler_turn(scheduler, true)) {
        const CanvasView *view = ui->canvases;
        if (view != nullptr && view->shown != shown) {
            uint64_t now    = cycles();
            frames[count++] = (double)(now - before) / speed / (double)(view->shown - shown);
            shown           = view->shown;
            before          = now;
            start           = count == WARM_UP ? seconds() : start;
        }
    }
    double each = (seconds() - start) / FRAMES * 1000;
    ok          = ok && count == WARM_UP + FRAMES && scheduler->failures == 0;
    while (ui->first != nullptr) {
        window_close(ui->first);
    }
    while (scheduler_turn(scheduler, true)) {}
    running_stop(&running);
    qsort(frames + WARM_UP, FRAMES, sizeof(frames[0]), compare);
    double middle = frames[WARM_UP + FRAMES / 2], late = frames[WARM_UP + FRAMES * 99 / 100];
    if (!ok) {
        printf("%s: it did not draw\n", what);
        return false;
    }
    printf("%s: %.2f ms of the main thread, %.2f ms for 1 of 100 frames, one frame every %.2f ms\n", what, middle, late,
           each);
    return middle <= most;
}

int main(void) {
    if (!leave_desktop()) {
        puts("Windows gives no desktop");
        return 1;
    }
    bool shapes = measure("1,000 shapes", SHAPES, 2), boxes = measure("A layout of 501 boxes", BOXES, 4);
    return shapes && boxes ? 0 : 1;
}
