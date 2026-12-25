# Canvas and Input Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Lua apps draw 2D graphics with the GPU in a control of a form, and read keyboard, mouse and gamepads.

**Architecture:** Lua calls methods of a painter, which records shapes into a `Draw` (plain C, no GPU). `src/gpu` turns a `Draw` into one vertex buffer and a few batches and shows it with SDL_GPU on Direct3D 12. The canvas is a control of `src/ui` with a child window that only shows the picture: mouse and keys keep arriving at the window of the form.

**Tech Stack:** C23, SDL 3.4.20 (GPU, gamepads only), HLSL compiled with `dxc` from the Windows SDK, WIC, DirectWrite through `src/render`, Lua 5.5.1, Zig 0.17.1.

**Spec:** [2026-12-25-canvas-and-input-design.md](../specs/2026-12-25-canvas-and-input-design.md)

## Global Constraints

- All rules of AGENTS.md and DESIGN.md. Modules never include `lua.h`; `src/gpu` and `src/ui` know nothing of Lua.
- Direct3D 12 only. No Vulkan, no 3D, no compiling of shaders at run time.
- An app without a canvas never loads a GPU driver: `d3d12.dll` is not in the process.
- Building needs no `dxc`: compiled shaders are in the repository next to their source, and are included with `#embed`.
- A frame with 1,000 shapes costs at most 2 ms of CPU. A form without a canvas stays below 12 MB and 250 ms.
- Sizes in Lua are units of 1/96 inch, colors `"#rrggbb"` or `"#rrggbbaa"`. Indexes start at 1.
- Tests with windows call `leave_desktop()`. There, nothing reaches the screen, vsync does not limit anything, and `IsWindowVisible` is always false. So tests read pixels back from the GPU.
- Each task ends with `zig build docs` and the three suites (`test`, `test -Doptimize=debug`, `test-asan`; debug and asan together with `-j4` each, then fast), a commit, and a push to `main`.

## Review Focus

1. The window is minimized, or the canvas is on a tab that is not shown: no frames, no CPU. → Task 4
2. `on_frame` fails in every frame: one error in the log, and the animation stops instead of flooding it. → Task 4
3. `on_frame` is slow or waits: never two at once, other tasks go on, and `dt` after a break is at most 0.1. → Task 4
4. Coordinates are NaN, infinite, negative or huge, and a picture is closed after it was drawn but before the frame is shown: an error or nothing, never a crash. → Tasks 3 and 6
5. The user switches to another program while a key is down or the mouse is captured: the key is released, the mouse is free. → Task 7

## Files

| File | Has |
| --- | --- |
| `src/gpu/draw.{h,c}` | Records shapes: transforms, clip, vertices, batches. No GPU, so it is tested by itself |
| `src/gpu/polygon.{h,c}` | Triangles of a polygon |
| `src/gpu/gpu.{h,c}` | Device, pipelines, upload, showing and reading back |
| `src/gpu/glyphs.{h,c}` | Texts as pictures in an atlas |
| `src/gpu/shaders/` | `canvas.hlsl`, `lunette.hlsli`, `*.dxil`, `compile.ps1` |
| `src/ui/canvas.c`, `src/ui/clock.{h,c}` | The child window and its frames; when the next frame is due |
| `src/ui/keys.{h,c}` | Names of keys by their place |
| `src/modules/gpu.c` | `Painter`, `Picture`, `Shader` for scripts |
| `src/modules/gamepad.c` | Gamepads |
| `src/modules/buffer.h`, `src/modules/fs.h` | What other modules need of these two |
| `tests/draw_test.c`, `gpu_test.c`, `canvas_test.c`, `gamepad_test.c`, `bench/frame.c` | |

---

### Task 1: SDL in the program

**Files:** Modify `build.zig`, `build-support/sdl/windows.zig`, `tests/ui_test.c`, `DESIGN.md`. Create `tests/gpu_test.c`.

**Produces:** every program and test links SDL, also with AddressSanitizer. In `windows.zig`, `library(b, target, optimize)` keeps its signature.

- [ ] **Step 1: Write the failing test** `tests/gpu_test.c`: `SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_DXIL, false, "direct3d12")` is not `nullptr`; clears a 4x4 `R8G8B8A8_UNORM` texture to (1, 0, 0, 1), and `SDL_DownloadFromGPUTexture` gives `FF 00 00 FF` for all 16 pixels. Add `"gpu"` to the list of tests.
- [ ] **Step 2:** `zig build test -Dtest=gpu`. Expected: `SDL3/SDL.h` not found.
- [ ] **Step 3:** Link the library to `lunette`, all tests, and in `addAsanTest` with `addArtifactArg` and the include folder of the dependency.
- [ ] **Step 4:** Leave out of SDL what is not used, by its flags in the config: all `SDL_VIDEO_RENDER_*`, `SDL_VIDEO_OPENGL*`, `SDL_VIDEO_VULKAN`, `SDL_GPU_VULKAN`, `SDL_GPU_D3D11`, the camera, Steam storage, and `SDL_AUDIO_DRIVER_DSOUND`. Keep WASAPI for milestone 5. Drop from `sources.zon` only files that compile to nothing afterwards.
- [ ] **Step 5:** Add to `tests/ui_test.c`, after a window was shown: `check(GetModuleHandleW(L"d3d12.dll") == nullptr, "a form loads no GPU driver", "it does")`.
- [ ] **Step 6:** Run `gpu` and `ui` in all three builds. Expected: exit 0. Note in DESIGN.md the size of `lunette.exe` and the time of a first build of SDL, before and after.
- [ ] **Step 7:** Commit `build: link a smaller SDL into Lunette`.

### Task 2: Events with several arguments and an end

**Files:** Modify `src/kernel/event.{h,c}`, `src/bind/bind.c`, `src/bind/scheduler.{h,c}`, `src/kernel/module.{h,c}`, `src/kernel/reference.c`. Test: `tests/event_test.c`, `tests/kernel_test.c`.

**Produces:**

```c
constexpr int EVENT_ARGUMENTS_MAX = 6;
typedef struct {
    Callback          callback;
    const Value      *arguments; // Boolean, integer, number, text, or an object as a handle
    int               count;
    const ObjectType *type;      // Of the objects among them
    // Exactly once, on the main thread, also if nothing ran. `ok`: the function ended without an error
    void (*ended)(void *user, bool ok);
    void *user;
} EventCall;
void event_call(App *app, const EventCall *call); // event_post becomes a call of this one
```

`Module` gets `const ObjectType *const *uses`: types of other modules that its descriptions may name. They are not registered or documented a second time.

- [ ] **Step 1: Write the failing tests** in `event_test.c`: a function gets `(1, "ä", true, object)`; `ended` comes once with `true` after a function that waits with `time.sleep` has returned, and not before; once with `false` when it raises, when its task is closed, when the callback is released before it runs, and when the app closes with the event still queued. In `kernel_test.c`: a description with a type from `uses` is read, and an unknown one is still an error.
- [ ] **Step 2:** `zig build test -Dtest=event`. Expected: `event_call` is not declared.
- [ ] **Step 3:** Implement. The task carries `ended` and `user`, and `end_task` is the only place that calls them for a task that has started. `events_destroy` calls it for the rest, before the states of the modules are destroyed.
- [ ] **Step 4:** Run `event`, `kernel`, `task`, `ui`. Expected: exit 0.
- [ ] **Step 5:** Commit `feat: events with several arguments that report their end`.

### Task 3: Recording and drawing shapes

**Files:** Create `src/gpu/draw.{h,c}`, `src/gpu/polygon.{h,c}`, `src/gpu/gpu.{h,c}`, `src/gpu/shaders/canvas.hlsl`, `src/gpu/shaders/compile.ps1`, `tests/draw_test.c`. Modify `tests/gpu_test.c`, `build.zig`.

**Produces:**

```c
// draw.h. False: a mistake, and `reason` says what. Nothing was recorded then
Draw *draw_create(App *app);
void  draw_destroy(Draw *draw);
void  draw_begin(Draw *draw, float width, float height, float scale, uint32_t background); // Forgets the last frame
bool  draw_push(Draw *draw, const char **reason);  // Remembers transform, alpha, clip and shader. At most 64 deep
bool  draw_pop(Draw *draw, const char **reason);
bool  draw_move(Draw *draw, double x, double y, const char **reason);
bool  draw_rotate(Draw *draw, double radians, const char **reason);
bool  draw_scale(Draw *draw, double x, double y, const char **reason);
bool  draw_alpha(Draw *draw, double alpha, const char **reason);          // 0 to 1, multiplies
bool  draw_clip(Draw *draw, const double box[static 4], const char **reason); // Refused while rotated
bool  draw_rect(Draw *draw, const double box[static 4], double radius, double line, uint32_t color, const char **reason);
bool  draw_circle(Draw *draw, double x, double y, double radius, double line, uint32_t color, const char **reason);
bool  draw_line(Draw *draw, const double ends[static 4], double width, uint32_t color, const char **reason);
bool  draw_polygon(Draw *draw, const double *points, size_t count, uint32_t color, const char **reason); // count: of points
bool  draw_is_same(const Draw *draw); // As the frame before
// gpu.h
Gpu       *gpu_create(App *app, Error *error);
void       gpu_destroy(Gpu *gpu);
GpuWindow *gpu_window_create(Gpu *gpu, HWND child, Error *error);
void       gpu_window_destroy(GpuWindow *window);
typedef enum { SHOWN, SHOWN_LATER, SHOWN_LOST } Shown; // LATER: the GPU still has enough to do
Shown      gpu_show(GpuWindow *window, Draw *draw);
bool       gpu_read(Gpu *gpu, Draw *draw, uint8_t *rgba); // width * scale by height * scale pixels
```

Decisions: `line` 0 fills, above 0 it is the thickness inside the shape. One pipeline with premultiplied alpha; rectangles, circles and lines are quads whose edges the pixel shader smooths from a distance function; polygons are ear-clipped and get a fringe of one pixel. Coordinates must be finite and at most 1,000,000. At most 1,000 points in a polygon and 1,000,000 vertices in a frame. Two frames in flight, `SDL_AcquireGPUSwapchainTexture`, never the variant that waits.

- [ ] **Step 1: Write the failing tests.** `draw_test.c`: NaN, infinity and 1e7 are refused in every function, with `reason` set; 65 pushes are refused, and a pop without a push; a rotated clip is refused; 1,000 rectangles are one batch; a polygon of an L has the area of an L, one that crosses itself does not crash; `draw_is_same` is true for the same frame twice and false after a color changes. `gpu_test.c` with `gpu_read` at scale 1 and 1.5: a rectangle covers its middle and not the pixel outside; the corner of a rounded one is empty; a circle with `line` is empty in its middle; half transparent white over black gives 127 to 129; a clip cuts; `draw_rotate` by a quarter turn moves a rectangle to where it belongs; 20,000 random calls with random numbers do not crash.
- [ ] **Step 2:** Run both. Expected: the headers do not exist.
- [ ] **Step 3:** Implement `polygon`, then `draw`, then the shader with `compile.ps1` (finds the newest `dxc.exe` in the Windows SDK; `-T vs_6_0`/`ps_6_0`, `-Qstrip_debug`), then `gpu`.
- [ ] **Step 4:** Run both in all three builds. Expected: exit 0.
- [ ] **Step 5:** Commit `feat: record shapes and draw them with the GPU`.

### Task 4: The canvas in a form

**Files:** Create `src/ui/canvas.c`, `src/ui/clock.{h,c}`, `src/modules/gpu.c`, `tests/canvas_test.c`. Modify `src/ui/{ui.h,control.c,layout.c,draw.c,parts.c,window.c}`, `src/modules/{ui.c,modules.h}`, `build.zig`.

**Consumes:** `event_call`, `Draw`, `gpu_show`.

**Produces:** for scripts

```text
ui.canvas(options?: CanvasOptions) → Control
  CanvasOptions: background?: string, animated?: boolean (true if not given), on_frame?: function, plus the common fields
Control:on_frame(run: function)      Control:set_animated(on: boolean)      Control:redraw()
Painter:size() → number[]            Painter:push() pop() move(x, y) rotate(degrees) scale(x, y?) alpha(alpha)
Painter:clip(x, y, width, height)    Painter:rect(x, y, width, height, color, radius?, line?)
Painter:circle(x, y, radius, color, line?)   Painter:line(x1, y1, x2, y2, color, width?)   Painter:polygon(points: number[], color)
```

and in C `Clock *clock_create(HWND target, UINT message); void clock_want(Clock *clock); void clock_destroy(Clock *clock);`: posts the message once for each `clock_want`, after the next refresh of the screen.

Decisions: `on_frame(g, dt)`; `dt` is 0 in the first frame and at most 0.1. Each frame has a new handle for `g`, which is closed when the function has ended, so later use is an error. The next `clock_want` comes only after `ended`. The clock is a thread with `DwmFlush`, and never ticks earlier than 0.9 of a refresh after the last tick, whatever `DwmFlush` does. Without `animated`, frames come after `redraw`, another size, and when the canvas is shown again. A frame that `draw_is_same` is not sent to the GPU. The first canvas creates the device, which stays until the app ends. The child window answers `HTTRANSPARENT` to `WM_NCHITTEST`. After `SHOWN_LOST`, the log gets one error, and the next frame creates a new device. 240 by 160 units if nothing else is said; its part for screen readers is an image whose name is `label?: string`.

- [ ] **Step 1: Write the failing tests** in `canvas_test.c`, with a function `test.pixel(x, y)` that draws the last `Draw` again with `gpu_read`: a rectangle has its color in a form with a button above it; frames per second on the hidden desktop are between 30 and 1.2 times the refresh rate; **Review 1:** no frame during 200 ms while the window is minimized, or the canvas on another tab, and frames again afterwards; **Review 2:** `on_frame` that raises gives one failure and no more frames until `on_frame` or `redraw`; **Review 3:** `on_frame` that sleeps 50 ms never runs twice at once, another task counts on meanwhile, and `dt` after 300 ms of sleep is 0.1; `g` kept in a variable raises "it is closed" after the frame; `animated = false` draws once, and again after `redraw`; closing the window and closing the canvas inside `on_frame` do not crash; 100 canvases opened and closed leave nothing behind, measured as in `ui_test.c`.
- [ ] **Step 2:** Run. Expected: `ui` has no field `canvas`.
- [ ] **Step 3:** Implement clock, control, module.
- [ ] **Step 4:** Run `canvas`, `ui`, `accessible` in all three builds. Expected: exit 0. Look at a window with a canvas and controls with `shot.py`, also at 150 %.
- [ ] **Step 5:** Commit `feat: a GPU canvas in forms`.

### Task 5: Text

**Files:** Create `src/gpu/glyphs.{h,c}`. Modify `src/render/render.{h,cpp}`, `src/gpu/{draw,gpu}.{h,c}`, `src/modules/gpu.c`. Test: `gpu_test.c`, `canvas_test.c`.

**Produces:** `Painter:text(text, x, y, color, options?: TextOptions)` with `size?: number` (16), `bold?: boolean`, `align?: string` ("left", "center", "right"), `width?: number` (wraps); `Painter:text_size(text, options?) → number[]`; in C `bool layout_paint(const Layout *layout, float scale, uint32_t width_px, uint32_t height_px, uint8_t *bgra)`, white with premultiplied alpha, emoji in color.

Decisions: a text with its options and its size on the screen is one picture in an atlas of 1024 x 1024, drawn again only when it is not there. A full atlas is emptied at the start of the next frame; in the middle of a frame a second one is added, at most 4, then the text is refused. Text larger than 512 pixels is drawn at 512 and stretched.

- [ ] **Step 1: Write the failing tests:** `text_size` of "Hello" is wider than of "Hi", and twice as high with twice the size; pixels inside the box of "█" have the color; "center" lies around `x`; a red text with an emoji has pixels that are not red; 5,000 different texts over 50 frames do not fail; damaged UTF-8 draws replacement characters.
- [ ] **Step 2:** Run. Expected: `Painter` has no `text`.
- [ ] **Step 3:** Implement. **Step 4:** Run `gpu`, `canvas` in all builds. Expected: exit 0.
- [ ] **Step 5:** Commit `feat: text on the canvas`.

### Task 6: Pictures

**Files:** Create `src/modules/{buffer.h,fs.h}`. Modify `src/modules/{buffer,fs,gpu}.c`, `src/gpu/{draw,gpu}.{h,c}`. Test: `gpu_test.c`, `canvas_test.c`, damaged files in `canvas_test.c`.

**Produces:**

```text
gpu.load_picture(path: string) → later Picture | error        capability: a Scope of fs.read, as fs.read itself
gpu.picture(width: integer, height: integer, smooth?: boolean) → Picture | error
Picture:size() → integer[]     Picture:write(from: Buffer, x?, y?, width?, height?)   u8, four numbers for each pixel: RGBA
Painter:picture(picture, x, y, width?, height?, options?: PictureOptions)   from?: number[] (x, y, width, height), color?: string
```

```c
// fs.h, for jobs of other modules. The file becomes the block of the job
typedef struct { PathBase base; const Grant *read; Text path; } FsSource;
FsSource fs_source(Call *call, Job *job, Text path); // On the main thread
bool     fs_load(Job *job, const FsSource *source, size_t most); // On the worker
// buffer.h
extern const ObjectType BUFFER_TYPE;
bool buffer_bytes_of(const void *buffer, const uint8_t **bytes, size_t *size); // False if it is not u8
```

Decisions: WIC on the worker, PNG and JPEG only, checked by their first bytes; at most 16,384 pixels on a side, and the size is checked before anything is decoded. The pixels count towards the memory of the app until they are on the GPU, and the texture afterwards. `write` copies straight into mapped memory of the GPU. A `Draw` holds the pictures in it, so closing one only drops the reference of the script. After a lost device, pictures of the old one are an error that says so.

- [ ] **Step 1: Write the failing tests:** a PNG made by the test (2 x 2: red, green, blue, half transparent white) has these colors when drawn large without smoothing; a folder that is not granted is refused with the name of the capability; a text file, a PNG cut at every tenth byte, 300 PNGs with random bytes changed, and one whose header says 100,000 x 100,000 give an error or a picture, never a crash; `write` changes a part; a buffer of another kind or size is refused; **Review 4:** a picture closed inside `on_frame` after it was drawn is still shown, and drawing a closed one raises; `from` outside of the picture is refused.
- [ ] **Step 2:** Run. Expected: there is no module function `load_picture`.
- [ ] **Step 3:** Implement. **Step 4:** Run `gpu`, `canvas`, `fs`, `kernel` in all builds. Expected: exit 0.
- [ ] **Step 5:** Commit `feat: pictures on the canvas`.

### Task 7: Keyboard and mouse

**Files:** Create `src/ui/keys.{h,c}`. Modify `src/ui/{ui.h,canvas.c,input.c,window.c}`, `src/modules/ui.c`. Test: `canvas_test.c`.

**Produces:**

```text
CanvasOptions: on_key?(key: string, down: boolean), on_text?(text: string), on_move?(x, y, dx, dy),
               on_button?(button: string, down: boolean, x, y), on_wheel?(dx, dy)
Control:is_down(name: string) → boolean        "W", "Left", "Space", "LeftShift"; "MouseLeft", "MouseRight", "MouseMiddle"
Control:pointer() → number[]                   x, y
Control:capture_mouse(on: boolean) → boolean   Control:is_mouse_captured() → boolean
```

`const char *key_name(uint32_t scan_code, bool is_extended); int key_find(Text name);`: keys are named by their place on a US keyboard, so WASD is the same place everywhere.

Decisions: a click gives the canvas the focus. Repeats of a held key are not reported. Tab leaves the canvas and keys of menus go to the menus, as in every other control. While the mouse is captured, it is hidden, `on_move` gets `dx`, `dy` from raw input (`WM_INPUT`) and `x`, `y` stay; Tab belongs to the canvas; Escape frees the mouse and is not reported. Capture needs the focus and is refused without it. The default and cancel buttons of the window do not react while a canvas has the focus. Losing the focus, hiding or closing the canvas, and `WM_CANCELMODE` release all keys and buttons, with their events, and the mouse.

- [ ] **Step 1: Write the failing tests:** W down and up give `W true`, `W false`, and `is_down` in between; three `WM_KEYDOWN` with the repeat bit give one event; Tab goes to the next control; `on_text` gets "ä" and "😀"; a click at (10, 20) in the canvas gives these coordinates at 100 % and at 150 %; **Review 5:** W down and the mouse captured, then `WM_KILLFOCUS`: `W false` arrives, `is_down` is false, the mouse is free; Escape frees it and is not reported; capture without the focus gives `false`; `key_find(key_name(x)) == x` for all scan codes with a name; an unknown name in `is_down` raises.
- [ ] **Step 2:** Run. Expected: "has no field 'on_key'".
- [ ] **Step 3:** Implement. **Step 4:** Run `canvas`, `ui`, `accessible` in all builds. Expected: exit 0.
- [ ] **Step 5:** Commit `feat: keyboard and mouse for the canvas`.

### Task 8: Gamepads

**Files:** Create `src/modules/gamepad.c`, `tests/gamepad_test.c`. Modify `src/modules/modules.h`, `build.zig`.

**Produces:**

```text
gamepad.connected() → integer[]                 numbers that stay the same while it is connected
gamepad.name(id: integer) → string?             nil when it is gone
gamepad.is_down(id, button: string) → boolean   "south", "east", "west", "north", "start", "back", "guide", "left_shoulder", "right_shoulder", "left_stick", "right_stick", "up", "down", "left", "right"
gamepad.axis(id, axis: string) → number         "left_x", "left_y", "right_x", "right_y": -1 to 1; "left_trigger", "right_trigger": 0 to 1
gamepad.rumble(id, low: number, high: number, seconds: number) → boolean
```

Decisions: SDL starts with the first call, without its video part, with `SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS` and `SDL_HINT_JOYSTICK_THREAD`. Its state is read once for each turn of the scheduler at most. A gamepad that is gone, or an app that has no active window, reads as nothing pressed. Sticks have a dead zone of 0.15, after which they start at 0. Unknown names raise.

- [ ] **Step 1: Write the failing tests** with `SDL_AttachVirtualJoystick`: it appears in `connected` without a restart; "south" and "left_x" arrive; 0.1 reads as 0 and 1 as 1; after it is detached all reads give `false`, 0 and `nil`; an unknown button raises; no `d3d12.dll` in the process.
- [ ] **Step 2:** Run. Expected: `GAMEPAD_MODULE` is not declared.
- [ ] **Step 3:** Implement. **Step 4:** Run `gamepad` in all builds. Expected: exit 0.
- [ ] **Step 5:** Commit `feat: gamepads`.

### Task 9: Shaders of apps

**Files:** Create `src/gpu/shaders/lunette.hlsli`, `examples/water/` (`app.toml`, `main.lua`, `water.hlsl`, `water.dxil`). Modify `src/gpu/{draw,gpu}.{h,c}`, `src/modules/gpu.c`, `src/main.c`. Test: `gpu_test.c`, `canvas_test.c`.

**Produces:** `gpu.load_shader(path: string) → later Shader | error` with the capability `gpu.shaders`, reading as `fs.read` does; `Painter:shader(shader?: Shader, values?: number[])`, at most 16 numbers, for what is drawn until `pop` or the next call; `lunette doc shader` prints `lunette.hlsli`.

An app writes `float4 paint(Pixel pixel)`, where `Pixel` has `color`, `place` (0 to 1 in the shape), `position` (in the canvas), and the functions `value(i)` and `picture(place)`. `main` is in `lunette.hlsli` and keeps the smooth edges.

Decisions: the file must be a DXIL container (`DXBC`, its own size, at most 1 MB, a part `DXIL` of a pixel shader, a hash that is not zero) before SDL sees it. A pipeline that Direct3D refuses is an error of `load_shader`. The help says that a shader that never ends stops the graphics of the whole PC for about two seconds.

- [ ] **Step 1: Write the failing tests:** a shader that swaps red and blue does so for a rectangle and a picture, and the corner of a rounded rectangle stays empty; `values` arrive; without the capability it is refused with its name; a vertex shader, a text file, a file cut at every tenth byte and 300 files with random bytes changed give an error or a shader, never a crash; 17 values raise.
- [ ] **Step 2:** Run. Expected: there is no `load_shader`.
- [ ] **Step 3:** Implement. **Step 4:** Run `gpu`, `canvas` in all builds. Expected: exit 0. Look at `examples/water` with `shot.py`.
- [ ] **Step 5:** Commit `feat: shaders of apps for effects`.

### Task 10: A game, the benchmark, and the documents

**Files:** Create `examples/comets/` (`app.toml`, `main.lua`), `bench/frame.c`. Modify `build.zig`, `README.md`, `DESIGN.md`, `PLAN.md`, `THIRD_PARTY_NOTICES.md`, `AGENTS.md`.

**Produces:** `zig build bench`, which prints the CPU time of a frame with 1,000 shapes, from Lua to the GPU, and fails above 2 ms. `lunette check examples/comets` and `examples/water` as part of `zig build test`.

- [ ] **Step 1:** Write `bench/frame.c`: 600 frames, the median and the 99th percentile, on the hidden desktop. Run it. Expected: a number. If it is above 2 ms, find the cause with a profile before anything else.
- [ ] **Step 2:** Write the game: a ship that turns, flies and shoots comets, with arrow keys, WASD or a gamepad, points, pause with P, and a form with a button "New game" around the canvas.
- [ ] **Step 3:** Play it for 20 seconds with keys from a script, and log every `dt`. Expected: at least 99 % of the frames within 1.5 refreshes. Look at it with `shot.py`.
- [ ] **Step 4:** Measure an app without a canvas again: start, memory, `d3d12.dll`. Expected: as in the global constraints.
- [ ] **Step 5:** Move what was decided into DESIGN.md (Architecture, Canvas, Targets, Choices), including that Vulkan is out and what a lost device means. Tick milestone 4 in PLAN.md with what was not tested. Add `bench` to AGENTS.md.
- [ ] **Step 6:** Commit `feat: a small game, a benchmark, and milestone 4`.
