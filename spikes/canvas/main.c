// Milestone 0: can an SDL_GPU canvas live inside a window whose form is drawn with Direct2D?
// Shows a small window for a few seconds, reads the pixels back from the screen, and prints what it found.
//   canvas-spike [direct3d12|vulkan] [left edge of the window]
#include "render/render.h"

#include <SDL3/SDL.h>
#include <dwmapi.h>
#include <psapi.h>
#include <stdio.h>
#include <string.h>

constexpr int      WIDTH = 480, HEIGHT = 320;
constexpr uint32_t FORM   = 0xFF203040; // As in render.h
constexpr int      CYCLES = 20, FRAMES = 120;

static int g_failures;
static int g_keys, g_focused, g_unfocused; // What our own window procedure of the canvas has seen

static void check(bool ok, const char *what) {
    printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    g_failures += !ok;
}

static double private_mb(void) {
    PROCESS_MEMORY_COUNTERS_EX memory = { .cb = sizeof(memory) };
    GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&memory, sizeof(memory));
    return (double)memory.PrivateUsage / (1024 * 1024);
}

static LRESULT CALLBACK canvas_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    g_keys += message == WM_KEYDOWN;
    g_focused += message == WM_SETFOCUS;
    g_unfocused += message == WM_KILLFOCUS;
    return DefWindowProcW(window, message, wparam, lparam);
}

static void show_memory(const char *when) {
    printf("MEM   %6.1f MB  %s\n", private_mb(), when);
}

// Our own message loop, as the kernel will have: SDL must not need to own it
static void pump(void) {
    MSG message;
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}

static bool take_event(SDL_EventType type, SDL_Event *event) {
    return SDL_PeepEvents(event, 1, SDL_GETEVENT, type, type) == 1;
}

// What the user sees at a place in the window
static bool shows(HWND window, int x, int y, uint32_t rgb) {
    POINT place = { x, y };
    ClientToScreen(window, &place);
    HDC      screen = GetDC(nullptr);
    COLORREF seen   = GetPixel(screen, place.x, place.y);
    ReleaseDC(nullptr, screen);
    int red = GetRValue(seen) - (int)(rgb >> 16 & 255), green = GetGValue(seen) - (int)(rgb >> 8 & 255),
        blue = GetBValue(seen) - (int)(rgb & 255);
    return SDL_abs(red) < 8 && SDL_abs(green) < 8 && SDL_abs(blue) < 8;
}

static void settle(void) {
    for (int i = 0; i < 4; i++) {
        pump();
        DwmFlush();
    }
}

// The compositor may need a while for the first frame of a cold start
static bool appears(HWND window, int x, int y, uint32_t rgb) {
    ULONGLONG start = GetTickCount64(), waited = 0;
    bool      seen = false;
    while (!seen && waited < 2000) {
        pump();
        DwmFlush();
        seen   = shows(window, x, y, rgb);
        waited = GetTickCount64() - start;
    }
    printf("TIME  %llu ms until the form %s\n", waited, seen ? "appears" : "is given up on");
    return seen;
}

typedef struct {
    HWND           child; // Ours; SDL only adopts it
    SDL_Window    *window;
    SDL_GPUDevice *device;
} Canvas;

static bool canvas_open(Canvas *canvas, HWND child, const char *driver) {
    *canvas = (Canvas){ .child = child };
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        return false;
    }
    SDL_PropertiesID properties = SDL_CreateProperties();
    SDL_SetPointerProperty(properties, SDL_PROP_WINDOW_CREATE_WIN32_HWND_POINTER, child);
    canvas->window = SDL_CreateWindowWithProperties(properties);
    SDL_DestroyProperties(properties);
    canvas->device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_DXIL | SDL_GPU_SHADERFORMAT_SPIRV, false, driver);
    return canvas->window != nullptr && canvas->device != nullptr &&
           SDL_ClaimWindowForGPUDevice(canvas->device, canvas->window);
}

static void canvas_close(Canvas *canvas) {
    if (canvas->device != nullptr && canvas->window != nullptr) {
        SDL_ReleaseWindowFromGPUDevice(canvas->device, canvas->window);
    }
    SDL_DestroyGPUDevice(canvas->device);
    SDL_DestroyWindow(canvas->window);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    *canvas = (Canvas){};
}

// Fills the canvas, and copies `texture` over it unless it is nullptr
static bool canvas_draw(Canvas *canvas, SDL_FColor color, SDL_GPUTexture *texture, uint32_t *width, uint32_t *height) {
    SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(canvas->device);
    SDL_GPUTexture       *target   = nullptr;
    if (commands == nullptr) {
        return false;
    }
    if (!SDL_WaitAndAcquireGPUSwapchainTexture(commands, canvas->window, &target, width, height) || target == nullptr) {
        SDL_SubmitGPUCommandBuffer(commands);
        return false;
    }
    SDL_GPUColorTargetInfo info = {
        .texture = target, .clear_color = color, .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE
    };
    SDL_EndGPURenderPass(SDL_BeginGPURenderPass(commands, &info, 1, nullptr));
    if (texture != nullptr) {
        SDL_BlitGPUTexture(commands,
                           &(SDL_GPUBlitInfo){ .source      = { .texture = texture, .w = 64, .h = 64 },
                                               .destination = { .texture = target, .w = *width, .h = *height },
                                               .load_op     = SDL_GPU_LOADOP_LOAD,
                                               .filter      = SDL_GPU_FILTER_NEAREST });
    }
    return SDL_SubmitGPUCommandBuffer(commands);
}

static Surface *draw_form(Renderer *renderer, HWND window, bool over_children) {
    RECT client;
    GetClientRect(window, &client);
    float    dpi = (float)GetDpiForWindow(window);
    Surface *surface =
        surface_create(renderer, window, (uint32_t)client.right, (uint32_t)client.bottom, dpi, over_children);
    static const wchar_t TEXT[] = L"Direct2D form with an SDL_GPU canvas";
    Layout              *text   = layout_create(renderer, FONT_BODY, TEXT, wcslen(TEXT), 1000, LAYOUT_LINE);
    if (surface != nullptr && text != nullptr) {
        surface_begin(surface, FORM);
        surface_layout(surface, text, 10, 8, 0xFFFFFFFF);
        surface_end(surface);
    }
    layout_destroy(text);
    return surface;
}

static void check_input(Canvas *canvas, HWND window) {
    SDL_Event event;
    SetFocus(canvas->child);
    pump();
    printf("INFO  SDL %s the keyboard focus in a child window\n",
           SDL_GetKeyboardFocus() == canvas->window ? "notices" : "does not notice");
    PostMessageW(canvas->child, WM_KEYDOWN, 'A', 0x001E0001);

    pump();
    check(take_event(SDL_EVENT_KEY_DOWN, &event) && event.key.scancode == SDL_SCANCODE_A,
          "a key pressed in the canvas arrives as an SDL event through our own message loop");

    PostMessageW(canvas->child, WM_MOUSEMOVE, 0, MAKELPARAM(30, 40));
    PostMessageW(canvas->child, WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), 0);
    pump();
    check(take_event(SDL_EVENT_MOUSE_MOTION, &event) && event.motion.x == 30 && event.motion.y == 40,
          "mouse positions are relative to the canvas");
    check(take_event(SDL_EVENT_MOUSE_WHEEL, &event), "the wheel arrives as an SDL event");

    SetFocus(window); // While the key is still down
    pump();
    printf("INFO  a key that is down when the canvas loses the focus %s in SDL\n",
           SDL_GetKeyboardState(nullptr)[SDL_SCANCODE_A] ? "stays down" : "is released");
    check(g_keys == 1 && g_focused == 1 && g_unfocused == 1, "our own window procedure still sees keys and the focus");
}

static void check_upload(Canvas *canvas) {
    SDL_GPUTexture *texture = SDL_CreateGPUTexture(
        canvas->device, &(SDL_GPUTextureCreateInfo){ .type                 = SDL_GPU_TEXTURETYPE_2D,
                                                     .format               = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                                     .usage                = SDL_GPU_TEXTUREUSAGE_SAMPLER,
                                                     .width                = 64,
                                                     .height               = 64,
                                                     .layer_count_or_depth = 1,
                                                     .num_levels           = 1 });
    SDL_GPUTransferBuffer *transfer = SDL_CreateGPUTransferBuffer(
        canvas->device,
        &(SDL_GPUTransferBufferCreateInfo){ .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = 64 * 64 * 4 });
    uint8_t *pixels = transfer != nullptr ? SDL_MapGPUTransferBuffer(canvas->device, transfer, false) : nullptr;
    bool     drawn  = false;
    uint32_t width = 0, height = 0;
    if (texture != nullptr && pixels != nullptr) {
        for (size_t i = 0; i < 64 * 64; i++) { // Straight into memory that the GPU reads
            memcpy(pixels + i * 4, (uint8_t[]){ 255, 200, 0, 255 }, 4);
        }
        SDL_UnmapGPUTransferBuffer(canvas->device, transfer);
        SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(canvas->device);
        SDL_GPUCopyPass      *copy     = SDL_BeginGPUCopyPass(commands);
        SDL_UploadToGPUTexture(copy, &(SDL_GPUTextureTransferInfo){ .transfer_buffer = transfer },
                               &(SDL_GPUTextureRegion){ .texture = texture, .w = 64, .h = 64, .d = 1 }, false);
        SDL_EndGPUCopyPass(copy);
        drawn = SDL_SubmitGPUCommandBuffer(commands) &&
                canvas_draw(canvas, (SDL_FColor){ 0, 0, 0, 1 }, texture, &width, &height);
    }
    settle();
    check(drawn && shows(canvas->child, 50, 50, 0xFFC800),
          "pixels written into mapped GPU memory appear on the screen");
    SDL_ReleaseGPUTransferBuffer(canvas->device, transfer);
    SDL_ReleaseGPUTexture(canvas->device, texture);
}

static void measure_frames(Canvas *canvas) {
    LARGE_INTEGER frequency, start, end;
    FILETIME      created, exited, kernel[2], user[2];
    uint32_t      width, height;
    QueryPerformanceFrequency(&frequency);
    GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel[0], &user[0]);
    QueryPerformanceCounter(&start);
    for (int i = 0; i < FRAMES; i++) {
        pump();
        canvas_draw(canvas, (SDL_FColor){ (float)i / FRAMES, 0.3f, 0.6f, 1 }, nullptr, &width, &height);
    }
    QueryPerformanceCounter(&end);
    GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel[1], &user[1]);
    double wall = (double)(end.QuadPart - start.QuadPart) / (double)frequency.QuadPart;
    double cpu =
        (double)(kernel[1].dwLowDateTime - kernel[0].dwLowDateTime + user[1].dwLowDateTime - user[0].dwLowDateTime) /
        1e7;
    printf("TIME  %d frames with vsync: %.1f per second, %.2f ms of CPU each\n", FRAMES, FRAMES / wall,
           cpu * 1000 / FRAMES);
}

static void show_growth(const char *what, double half, double end) {
    printf("INFO  %s: %.2f MB more each time\n", what, (end - half) / (CYCLES - CYCLES / 2));
}

// Whether memory levels off. The first half of the cycles fills caches.
static void check_reopening(HWND child, const char *driver) {
    Canvas   canvas;
    uint32_t width, height;
    double   half = 0;
    bool     ok   = true;
    for (int i = 0; i < CYCLES && ok; i++) {
        ok = canvas_open(&canvas, child, driver) &&
             canvas_draw(&canvas, (SDL_FColor){ 0, 0, 1, 1 }, nullptr, &width, &height);
        pump();
        canvas_close(&canvas);
        half = i == CYCLES / 2 - 1 ? private_mb() : half;
    }
    show_growth("a new device for every canvas", half, private_mb());

    ok = ok && canvas_open(&canvas, child, driver);
    for (int i = 0; i < CYCLES && ok; i++) {
        SDL_ReleaseWindowFromGPUDevice(canvas.device, canvas.window);
        ok = SDL_ClaimWindowForGPUDevice(canvas.device, canvas.window) &&
             canvas_draw(&canvas, (SDL_FColor){ 0, 0, 1, 1 }, nullptr, &width, &height);
        pump();
        half = i == CYCLES / 2 - 1 ? private_mb() : half;
    }
    show_growth("one device for all of them", half, private_mb());
    check(ok, "a canvas can be opened again and again");
    canvas_close(&canvas);
}

int main(int argc, char **argv) {
    const char *driver = argc > 1 ? argv[1] : nullptr;
    int         left   = argc > 2 ? SDL_atoi(argv[2]) : 60;
    HINSTANCE   module = GetModuleHandleW(nullptr);
    Canvas      canvas = {};
    uint32_t    width = 0, height = 0;
    setvbuf(stdout, nullptr, _IONBF, 0);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    show_memory("at the start");

    RegisterClassW(&(WNDCLASSW){ .lpfnWndProc   = DefWindowProcW,
                                 .hInstance     = module,
                                 .hIcon         = LoadIconW(module, MAKEINTRESOURCEW(1)),
                                 .lpszClassName = L"LunetteForm" });
    RegisterClassW(&(WNDCLASSW){ .lpfnWndProc = canvas_proc, .hInstance = module, .lpszClassName = L"LunetteCanvas" });
    HWND window = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOPMOST, L"LunetteForm", L"Lunette canvas spike",
                                  WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, left, 60, WIDTH, HEIGHT, nullptr, nullptr,
                                  module, nullptr);
    HWND child  = CreateWindowExW(0, L"LunetteCanvas", L"", WS_CHILD | WS_VISIBLE, 20, 50, 200, 150, window, nullptr,
                                  module, nullptr);
    Renderer *renderer =
        renderer_create(&(RendererOptions){ .family = L"Segoe UI", .size = 13, .icon_family = L"Segoe Fluent Icons" });
    if (window == nullptr || child == nullptr || renderer == nullptr) {
        puts("FAIL  no window or no Direct2D");
        return 1;
    }
    // Without the animation that opens a window, or the first pixels are still transparent
    DwmSetWindowAttribute(window, DWMWA_TRANSITIONS_FORCEDISABLED, &(BOOL){ TRUE }, sizeof(BOOL));
    ShowWindow(window, SW_SHOWNOACTIVATE);
    Surface *form = draw_form(renderer, window, false);
    settle();
    show_memory("with a Direct2D form, before SDL starts");
    double without_gpu = private_mb();
    check(form != nullptr && appears(window, 400, 200, FORM), "the form is visible");

    if (!canvas_open(&canvas, child, driver)) {
        printf("FAIL  no canvas: %s\n", SDL_GetError());
        return 1;
    }
    printf("INFO  driver %s\n", SDL_GetGPUDeviceDriver(canvas.device));
    check(canvas_draw(&canvas, (SDL_FColor){ 1, 0, 0, 1 }, nullptr, &width, &height), "the canvas draws a frame");
    settle();
    show_memory("with a canvas");
    check(shows(child, 100, 75, 0xFF0000) && shows(window, 400, 200, FORM),
          "form under child windows: both the canvas and the form are visible");

    surface_destroy(form);
    form = draw_form(renderer, window, true);
    canvas_draw(&canvas, (SDL_FColor){ 1, 0, 0, 1 }, nullptr, &width, &height);
    settle();
    printf("INFO  form over child windows, as in brim: the canvas is %s\n",
           shows(child, 100, 75, 0xFF0000) ? "visible" : "hidden");
    surface_destroy(form);

    SetWindowPos(window, nullptr, 0, 0, WIDTH + 160, HEIGHT + 100, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(child, nullptr, 0, 0, 330, 240, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    form = draw_form(renderer, window, false);
    pump();
    bool drawn = canvas_draw(&canvas, (SDL_FColor){ 0, 1, 0, 1 }, nullptr, &width, &height);
    settle();
    check(drawn && width == 330 && height == 240 && shows(child, 325, 235, 0x00FF00),
          "the first frame after a resize has the new size");

    check_upload(&canvas);
    check_input(&canvas, window);
    measure_frames(&canvas);

    canvas_close(&canvas);
    settle();
    show_memory("after closing the canvas");
    check(IsWindow(child) && (WNDPROC)GetWindowLongPtrW(child, GWLP_WNDPROC) == canvas_proc,
          "SDL leaves our window alive and restores its procedure");
    check_reopening(child, driver);
    printf("INFO  closed canvases still cost %.1f MB\n", private_mb() - without_gpu);
    surface_destroy(form);
    renderer_destroy(renderer);
    DestroyWindow(window);
    printf("%s\n", g_failures == 0 ? "OK" : "FAILED");
    return g_failures != 0;
}
