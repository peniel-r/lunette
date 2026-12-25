# Design

## What it is

A runtime, not a Windows service: services run in session 0, where there is no desktop to show a window on. Every app is a process of its own, `lunette run app`, so an app that hangs or crashes takes nothing else with it.

[LuaRT](https://github.com/samyeyo/LuaRT) also brings Lua to Windows programs. Lunette differs in what it promises: capabilities, limits, handles instead of pointers, and a GPU canvas inside of forms.

## Architecture

```text
 app        Lua, and app.toml with its capabilities
 prelude    async and helpers for forms, in Lua         → bind
 bind       the only layer that knows lua.h             → kernel, modules
 kernel     life of an app, handles, capabilities,
            scheduler, limits                           → platform, base
 modules    ui, gpu, audio, input, fs, process, net,
            system, device                              → kernel, platform, base
 render     Direct2D behind a C interface               → nothing
 platform   Win32, WinRT, SDL                           → base
 base       arenas, text views, errors, JSON, log       → nothing
```

A layer may use only what its row names.

## Rules

**Handles.** Lua never holds a pointer. It holds an index and a generation number. The kernel keeps a table for each app with the type, owner and destructor of every object. A handle that was closed gives an error, never a crash. Closing an app closes what is left. Objects support `<close>`; the garbage collector is only the safety net.

**Errors.** Mistakes of the programmer, such as a wrong type or a closed handle, raise. What can go wrong outside returns `nil, err`, where `err` has `code`, `op`, `message` and `os` (the number from Windows). C functions return a status and fill an `Error`.

**No jumps over C.** `lua_error` jumps past every cleanup. So modules do not include `lua.h` and cannot call Lua. `bind` reads the arguments, calls the module, resets the arena of the call, and only then raises.

**Memory.**

| What | Where | Until |
| --- | --- | --- |
| Arguments, temporary text | arena of the call | the call returns |
| Draw commands | arena of the frame | the next frame |
| Configuration, descriptors | arena of the app | the app ends |
| Objects of Lua | a pool with a cap | the garbage collector, or the app ends |
| Objects of Windows and SDL | handle table | they are closed |

Arenas reserve address space and commit it as they grow, so pointers stay valid. They return `nullptr` when full: the arena of base.h ends the program. With AddressSanitizer every allocation gets a block of its own, as in brim, or an arena would hide overflows.

**Zero copy.** `buffer` is memory outside of Lua with typed views, for pixels, samples and vertices. A view of memory that belongs to the GPU or to a callback is valid only for that frame or callback; its generation number makes later use an error. Long text from files can reach Lua through `lua_pushexternalstring` of Lua 5.5 without a copy. Copying is right wherever the owner is unclear.

**Threads.** Lua, windows and drawing belong to the main thread. What waits runs on a worker, which posts its result; the scheduler then resumes the coroutine. Workers never touch Lua. The audio thread reads from a ring buffer and never waits for Lua.

**Descriptors.** A module lists its functions in a table: name, arguments, results, capability, one sentence. The table produces the checks at run time, the reference, and types for editors. There is no second place to forget.

```c
static const Function AUDIO[] = {
    { "open", audio_open, "path: string", "Sound", CAP_AUDIO_OUT, "Opens a sound file for playing" },
};
```

**Capabilities.** `app.toml` lists what an app may do; everything else fails with an error that names the capability. Paths are checked on the opened file, not on their text, so links cannot lead out of a folder. Keyboard hooks for all programs, recording sound or the screen, starting programs, and shaders are capabilities of their own.

## Time limits

A hook that counts instructions raises an error when a call takes too long. Tried with Lua 5.4.7 and a limit of 100 ms:

| Script | Hook that arms itself again |
| --- | --- |
| Endless loop around `pcall` | stops after 109 ms |
| Coroutines inside coroutines, four deep, each in a loop around `pcall` | still ran after 12 s |
| `__gc` with an endless loop | still ran after 12 s: Lua turns hooks off during finalizers |
| `string.find` with a slow pattern | still ran after 12 s: C code runs no hooks |

So the hook is for good error messages, and a second thread is for certainty: it notices that the main thread does not come back, writes what was running to the log, and ends the process. That is safe because an app has its process to itself.

After raising its error once, the hook must fire again at the next instruction, or a loop around `pcall` goes on. Code of ours that calls several handlers in turn needs a boundary in C between them, which ends the timeout and starts a new limit. Otherwise one slow handler also stops those after it. termica had both problems.

## Drawing

**Forms** use Direct2D on the CPU (WARP) with DirectComposition, from brim. A form costs 4 MB and no GPU driver.

<a id="canvas"></a>**Canvas.** `spikes/canvas` puts an `SDL_GPU` canvas into a child window of such a form. Measured on a GTX 1660 at 60 Hz with SDL 3.4.20:

| | Direct3D 12 | Vulkan |
| --- | ---: | ---: |
| Private memory: form alone | 4 MB | 4 MB |
| Private memory: with a canvas | 100 MB | 148 MB |
| Private memory: canvas closed again | 62 MB | 121 MB |
| A new device for every canvas adds | 1 to 4 MB each time | nothing clear |
| One device for all canvases adds | 0 | 0 |

What follows from it:

1. **Direct3D 12 first**, Vulkan only if there is none.
2. **The GPU is loaded by the first canvas**, and then one device stays until the app ends. Closing the device does not give the memory back, and with Direct3D 12 opening it again leaks.
3. **Forms are composed under child windows** (`over_children = false`). brim composes over them, which hides a canvas completely. So nothing of a form can lie on top of a canvas: menus and tooltips need windows of their own.
4. **Input belongs to the kernel, not to SDL.** SDL thinks a window has the focus only if it is the foreground window, which a child never is. A key that is down when the canvas loses the focus stays down in SDL for good. Our own window procedure sees all keys and focus changes, also with SDL in between. SDL stays for the GPU, audio and gamepads.
5. SDL works with our own message loop, adopts our window and gives it back unharmed. The first frame after a resize already has the new size.

Not tested yet: other graphics cards, scaling that changes between monitors, input methods, real key presses (the prototype posts messages), several canvases at once.

**Commands.** Lua records what to draw, C replays it, as in termica. A frame that Lua does not change costs no Lua.

## Targets

To be confirmed in milestone 0, then enforced by a benchmark as in brim.

| | Target |
| --- | --- |
| App with a form, no canvas: private memory | 12 MB |
| Idle, no timers | 0.2% of one core |
| Start until the first form is visible | 250 ms |
| Handling a call from Lua, without the work itself | 0.2 µs |
| CPU for a frame with 1,000 shapes | 2 ms |

## Choices

- **Lua 5.5**: `lua_pushexternalstring`. brim and termica use 5.4.7, which does not have it.
- **`zig build`**: the recipe for SDL exists there. Zig has no AddressSanitizer for Windows, so those tests use LLVM Clang, as in brim.
- **SDL 3, static**: GPU, audio and gamepads in one dependency. Not for windows, forms or input.

## Where things come from

| From | What |
| --- | --- |
| brim | renderer, controls, text editing, screen readers, layout with Clay, services, tasks, the start of the Lua host |
| termica | manifest and lock file of plugins, draw lists, serial ports, SDL recipe |
| WMStack | pipe that admits only the current user, keyboard hook on a thread of its own, springs. Its zones stay there: Lunette talks to it over its pipe |

Code is copied, not shared, until two projects need the same change twice.
