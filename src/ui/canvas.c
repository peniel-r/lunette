#include "ui/canvas.h"
#include "base/log.h"
#include "gpu/driver.h"
#include "ui/arrange.h"

#include <math.h>

constexpr UINT    WM_FRAME = WM_APP + 1, WM_DRIVER = WM_APP + 2;
constexpr wchar_t CANVAS_CLASS[] = L"LunetteCanvas", CLOCK_CLASS[] = L"LunetteClock";
constexpr double  DELAY_MAX  = 0.1; // Longer breaks would make things jump
constexpr int     LOSSES_MAX = 3;   // Without a frame in between

// ---- Asking for frames

static bool is_iconic(const CanvasView *view) {
    return IsIconic(GetParent(view->outer));
}

static void ask(CanvasView *view) {
    bool is_due = view->is_wanted || view->is_late || (view->is_animated && view->on_frame != 0);
    if (is_due && view->outer != nullptr && view->is_visible && !view->is_waiting && !view->is_running &&
        !view->is_stopped && !is_iconic(view)) {
        Ui *ui = view->control->ui;
        if (ui->gpu != nullptr) {
            view->is_waiting = true;
            clock_want(ui->clock);
        } else if (ui->driver == nullptr) { // Until it is loaded, nothing can be shown
            ui->driver = driver_load(ui->clock_target, WM_DRIVER);
        }
    }
}

void canvas_want(CanvasView *view) {
    view->is_wanted = true;
    ask(view);
}

void canvas_redraw(Control *control) {
    control->canvas->is_stopped = false;
    canvas_want(control->canvas);
}

CanvasView *canvas_of_draw(const Ui *ui, const Draw *draw) {
    CanvasView *view = ui->canvases;
    while (view != nullptr && view->draw != draw) {
        view = view->next;
    }
    return view != nullptr && view->is_running ? view : nullptr;
}

void canvas_set_animated(Control *control, bool on) {
    control->canvas->is_animated = on;
    ask(control->canvas);
}

void canvas_on_frame(Control *control, Callback run) {
    callback_release(control->ui->app, control->canvas->on_frame);
    control->canvas->on_frame = run;
    canvas_redraw(control);
}

// ---- The device

static void complain(const Ui *ui, const Error *error) {
    log_write(ui->app->package->name, "error", text_of(error->message));
}

static bool have_window(CanvasView *view) {
    Ui   *ui    = view->control->ui;
    Error error = {};
    if (view->window == nullptr && ui->gpu != nullptr) {
        view->window = gpu_window_create(ui->gpu, ui->app, view->child, &error);
        if (view->window == nullptr) {
            view->is_stopped = true;
            complain(view->control->ui, &error);
        }
    }
    return view->window != nullptr;
}

static void ask_all(Ui *ui) {
    for (CanvasView *view = ui->canvases; view != nullptr; view = view->next) {
        ask(view);
    }
}

static void driver_loaded(Ui *ui) {
    Error error = {};
    if (ui->gpu == nullptr) {
        ui->gpu = gpu_create(&error);
    }
    driver_release(ui->driver);
    ui->driver = nullptr;
    if (ui->gpu == nullptr) {
        complain(ui, &error);
        for (CanvasView *view = ui->canvases; view != nullptr; view = view->next) {
            view->is_stopped = true;
        }
    }
    ask_all(ui);
}

void canvas_lose_device(Ui *ui) {
    for (CanvasView *view = ui->canvases; view != nullptr; view = view->next) {
        gpu_window_destroy(view->window);
        view->window     = nullptr;
        view->is_current = view->is_late = false;
        view->is_wanted                  = true;
    }
    gpu_destroy(ui->gpu);
    ui->gpu = nullptr;
    for (CanvasView *view = ui->canvases; view != nullptr; view = view->next) {
        view->is_stopped = view->is_stopped || ui->gpu_losses >= LOSSES_MAX;
    }
    ask_all(ui);
}

static void show(CanvasView *view) {
    Ui *ui = view->control->ui;
    if ((view->is_current && draw_is_same(view->draw)) || !have_window(view)) {
        return;
    }
    Shown shown      = gpu_show(view->window, view->draw);
    view->is_current = shown == SHOWN;
    view->is_late    = shown == SHOWN_LATER;
    if (shown == SHOWN) {
        view->shown++;
        ui->gpu_losses = 0;
    } else if (shown == SHOWN_LOST) {
        ui->gpu_losses++;
        log_write(ui->app->package->name, "error", text_of("the graphics device was lost, as after a new driver"));
        canvas_lose_device(ui);
    }
}

// ---- Frames

static void frame_ended(void *user, bool ok) {
    CanvasView *view    = user;
    Control    *control = view->control;
    view->is_running    = false;
    handles_close(&control->ui->app->handles, view->painter);
    if (view->outer == nullptr) { // It has left its window meanwhile
        view->is_current = false;
    } else if (ok) {
        show(view);
        canvas_boxes_show(view);
    } else if (view->running == view->on_frame) {
        view->is_stopped = true; // It would fail in every frame
        view->is_current = false;
    } else {
        view->is_wanted  = true; // The function was replaced before it ran
        view->is_current = false;
    }
    canvas_boxes_drop(view); // Unless they were shown
    ask(view);
    control_release(control);
}

static double seconds_since_last(CanvasView *view) {
    LARGE_INTEGER now, frequency;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    double seconds = view->last != 0 ? (double)(now.QuadPart - view->last) / (double)frequency.QuadPart : 0;
    view->last     = now.QuadPart;
    return seconds < DELAY_MAX ? seconds : DELAY_MAX;
}

// Nothing can be seen through a canvas
static uint32_t background_of(const Control *control) {
    const Window *window = control_window(control);
    return 0xFF000000 | (window != nullptr ? &window->style : &control->ui->style)->background;
}

static void begin_frame(CanvasView *view) {
    App *app        = view->control->ui->app;
    view->is_wanted = false;
    view->layouts   = 0;
    if (view->control->ui->arranger != nullptr) {
        arranger_begin_frame(view->control->ui->arranger);
    }
    glyphs_begin(gpu_glyphs(view->control->ui->gpu));
    draw_begin(view->draw, (float)view->width_px / view->scale, (float)view->height_px / view->scale, view->scale,
               view->has_background ? view->background : background_of(view->control));
    if (view->on_frame == 0) {
        show(view);
        canvas_boxes_show(view);
        ask(view);
        return;
    }
    if (!handles_add(&app->handles, &PAINTER_TYPE, view->draw, &view->painter)) {
        return; // Without memory there is no frame now
    }
    Value arguments[] = { { .kind = VALUE_OBJECT, .handle = view->painter }, value_number(seconds_since_last(view)) };
    view->is_running  = true;
    view->running     = view->on_frame;
    control_hold(view->control);
    event_call(app, &(EventCall){ .callback  = view->on_frame,
                                  .arguments = arguments,
                                  .count     = 2,
                                  .type      = &PAINTER_TYPE,
                                  .ended     = frame_ended,
                                  .user      = view });
}

static void tick(CanvasView *view) {
    view->is_waiting = false;
    if (view->is_running || !view->is_visible || is_iconic(view)) {
        return; // When it can be seen again, canvas_place asks
    }
    if (view->control->ui->gpu == nullptr) { // Lost since then. What is wanted stays so
        ask(view);
    } else if (view->is_late) {
        show(view);
        ask(view);
    } else if (view->is_wanted || view->is_animated) {
        begin_frame(view);
    }
}

// ---- Windows

static LRESULT CALLBACK procedure(HWND handle, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
        case WM_NCHITTEST:
            return HTTRANSPARENT; // The window around it knows all controls
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            ValidateRect(handle, nullptr);
            return 0;
        default:
            return DefWindowProcW(handle, message, wparam, lparam);
    }
}

// Of the window that is no window, but gets the messages of the clock for all canvases
static LRESULT CALLBACK clock_procedure(HWND handle, UINT message, WPARAM wparam, LPARAM lparam) {
    Ui *ui = (Ui *)GetWindowLongPtrW(handle, GWLP_USERDATA);
    if (message == WM_DRIVER && ui != nullptr && ui->driver == (Driver *)lparam) {
        driver_loaded(ui);
        return 0;
    }
    if (message != WM_FRAME || ui == nullptr) {
        return DefWindowProcW(handle, message, wparam, lparam);
    }
    for (CanvasView *view = ui->canvases; view != nullptr;) {
        Control *control = view->control;
        control_hold(control);
        if (view->is_waiting) {
            tick(view);
        }
        view = view->next;
        control_release(control);
    }
    return 0;
}

static bool register_classes(HINSTANCE module) {
    static bool is_registered;
    if (!is_registered) {
        is_registered = RegisterClassExW(&(WNDCLASSEXW){ .cbSize        = sizeof(WNDCLASSEXW),
                                                         .lpfnWndProc   = procedure,
                                                         .hInstance     = module,
                                                         .lpszClassName = CANVAS_CLASS }) != 0 &&
                        RegisterClassExW(&(WNDCLASSEXW){ .cbSize        = sizeof(WNDCLASSEXW),
                                                         .lpfnWndProc   = clock_procedure,
                                                         .hInstance     = module,
                                                         .lpszClassName = CLOCK_CLASS }) != 0;
    }
    return is_registered;
}

// One for all: each thread would leave a few bytes in the driver of the GPU when it ends
static bool have_clock(Ui *ui) {
    HINSTANCE module = GetModuleHandleW(nullptr);
    if (ui->clock != nullptr || !register_classes(module)) {
        return ui->clock != nullptr;
    }
    ui->clock_target = CreateWindowExW(0, CLOCK_CLASS, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, module, nullptr);
    if (ui->clock_target == nullptr) {
        return false;
    }
    SetWindowLongPtrW(ui->clock_target, GWLP_USERDATA, (LONG_PTR)ui);
    ui->clock = clock_create(ui->clock_target, WM_FRAME);
    if (ui->clock == nullptr) {
        DestroyWindow(ui->clock_target);
        ui->clock_target = nullptr;
    }
    return ui->clock != nullptr;
}

static HWND create_child(HWND parent) {
    return CreateWindowExW(WS_EX_NOPARENTNOTIFY, CANVAS_CLASS, L"", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0,
                           1, 1, parent, nullptr, GetModuleHandleW(nullptr), nullptr);
}

static bool enter_window(CanvasView *view, const Window *window) {
    view->outer = have_clock(window->ui) ? create_child(window->handle) : nullptr;
    view->child = view->outer != nullptr ? create_child(view->outer) : nullptr;
    if (view->child == nullptr) {
        canvas_leave(view->control);
        return false;
    }
    ShowWindow(view->child, SW_SHOWNA);
    view->last      = 0;
    view->is_wanted = true;
    return true;
}

void canvas_leave(Control *control) {
    CanvasView *view = control->canvas;
    if (view->outer == nullptr) {
        return;
    }
    canvas_let_go(control);
    canvas_boxes_forget(view);
    gpu_window_destroy(view->window);
    DestroyWindow(view->outer);
    view->window = nullptr;
    view->outer = view->child = nullptr;
    view->is_visible = view->is_waiting = view->is_current = view->is_late = false;
    view->width_px = view->height_px = 0;
}

typedef struct {
    int x, y, width, height;
} Place;

// Rounds the edges, so that neighbours neither overlap nor leave a gap
static Place place_of(Box box, float scale) {
    int left = (int)lroundf(box.x * scale), top = (int)lroundf(box.y * scale);
    return (Place){ left, top, (int)lroundf((box.x + box.width) * scale) - left,
                    (int)lroundf((box.y + box.height) * scale) - top };
}

void canvas_place(Control *control) {
    CanvasView   *view   = control->canvas;
    const Window *window = control_window(control);
    if (window == nullptr || window->handle == nullptr) {
        return;
    }
    bool is_shown = true;
    for (const Control *group = control; group != nullptr && is_shown; group = group->parent) {
        is_shown = control_is_shown(group);
    }
    constexpr UINT FLAGS   = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
    float          scale   = window->dpi / 96;
    Place          all     = place_of(control->box, scale);
    Place          visible = place_of(control_view(control), scale);
    is_shown               = is_shown && visible.width > 0 && visible.height > 0;
    if (view->outer == nullptr && (!is_shown || !enter_window(view, window))) {
        return;
    }
    view->is_visible = is_shown;
    if (is_shown) {
        SetWindowPos(view->outer, nullptr, visible.x, visible.y, visible.width, visible.height, FLAGS);
        SetWindowPos(view->child, nullptr, all.x - visible.x, all.y - visible.y, all.width, all.height, FLAGS);
        if (all.width != view->width_px || all.height != view->height_px || scale != view->scale) {
            view->width_px   = all.width;
            view->height_px  = all.height;
            view->scale      = scale;
            view->is_current = view->is_late = false;
            view->is_wanted                  = true;
        }
    }
    if (!is_shown) {
        canvas_let_go(control);
    }
    ShowWindow(view->outer, is_shown ? SW_SHOWNA : SW_HIDE);
    ask(view);
}

// ---- Life

bool canvas_create(Control *control) {
    Ui         *ui   = control->ui;
    CanvasView *view = app_allocate(ui->app, sizeof(*view));
    if (view == nullptr) {
        return false;
    }
    *view           = (CanvasView){ .control = control, .next = ui->canvases, .is_animated = true, .is_wanted = true };
    ui->canvases    = view;
    control->canvas = view;
    view->draw      = draw_create(ui->app);
    return view->draw != nullptr; // canvas_destroy frees the rest
}

void canvas_forget_callbacks(Control *control) {
    CanvasView *view  = control->canvas;
    Callback   *all[] = { &view->on_frame,      &view->input.on_key,    &view->input.on_text,
                          &view->input.on_move, &view->input.on_button, &view->input.on_wheel };
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
        callback_release(control->ui->app, *all[i]);
        *all[i] = 0;
    }
    canvas_boxes_forget(view);
}

void canvas_destroy(Control *control) {
    CanvasView  *view  = control->canvas;
    CanvasView **place = &control->ui->canvases;
    if (view == nullptr) {
        return;
    }
    canvas_leave(control);
    canvas_forget_callbacks(control);
    while (*place != view) {
        place = &(*place)->next;
    }
    *place = view->next;
    if (control->ui->canvases == nullptr) { // It is large
        arranger_destroy(control->ui->arranger);
        control->ui->arranger = nullptr;
    }
    draw_destroy(view->draw);
    app_free(control->ui->app, view, sizeof(*view));
    control->canvas = nullptr;
}

void canvas_stop_all(Ui *ui) {
    clock_destroy(ui->clock);
    driver_release(ui->driver);
    if (ui->clock_target != nullptr) {
        DestroyWindow(ui->clock_target);
    }
    gpu_destroy(ui->gpu);
    ui->clock        = nullptr;
    ui->clock_target = nullptr;
    ui->gpu          = nullptr;
    ui->driver       = nullptr;
}
