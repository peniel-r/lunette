# Design

## What it is

A runtime, not a Windows service: services run in session 0, where there is no desktop to show a window on. Every app is a process of its own, `lunette run folder`, so an app that hangs or crashes takes nothing else with it.

[LuaRT](https://github.com/samyeyo/LuaRT) also brings Lua to Windows programs. Lunette differs in what it promises: capabilities, limits, handles instead of pointers, and a GPU canvas inside of forms.

## Architecture

```text
 app        Lua, and app.toml with its capabilities     → bind
 bind       the only layer that knows lua.h: limits,
            tasks, checks of every call                 → kernel, modules
 kernel     life of an app, its files, handles, capabilities,
            loop for timers and workers                 → platform, base
 modules    ui, gpu, audio, fs, net, serial, ...        → ui, gpu, audio, kernel, platform, base
 ui         windows, controls, menus, screen readers,
            the canvas and its clock                    → gpu, kernel, render, base
 audio      the mixer, decoding, the sound device       → kernel, platform, base
 gpu        frames of a canvas, texts and pictures
            on the graphics card                        → kernel, render, platform, base
 render     Direct2D behind a C interface               → nothing
 platform   Win32, WinRT, SDL                           → base
 base       arenas, text views, errors, JSON, log       → nothing
```

A layer may use only what its row names.

## Rules

**Handles.** Lua never holds a pointer. It holds an index and a generation number. The kernel keeps a table for each app with the type, owner and destructor of every object. A handle that was closed gives an error, never a crash. Closing an app closes what is left. Objects support `<close>`; the garbage collector is only the safety net.

**Errors.** Mistakes of the programmer, such as a wrong type or a closed handle, raise. What can go wrong outside returns `nil, err`, where `err` has `code`, `op`, `message` and `os` (the number from Windows). C functions return a status and fill an `Error`.

**No jumps over C.** `lua_error` jumps past every cleanup. So modules do not include `lua.h` and cannot call Lua. A function that a script passes, such as `on_click`, is a number for them, see [Events](#events). `bind` reads the arguments, calls the module, resets the arena of the call, and only then raises.

**Memory.**

| What | Where | Until |
| --- | --- | --- |
| Arguments, temporary text | arena of the call | the call returns |
| A frame of a canvas | arrays that the canvas keeps | the frame after the next |
| Pictures, shaders | the graphics card, with a count of users | no frame uses them any more |
| Configuration, descriptors | arena of the app | the app ends |
| Objects of Lua | `malloc` with a cap | the garbage collector, or the app ends |
| Objects of Windows and SDL | handle table | they are closed |

Arenas reserve address space and commit it as they grow, so pointers stay valid. They return `nullptr` when full: the arena of base.h ends the program. With AddressSanitizer they mark what is not in use, so it finds overflows and use after a reset.

**Zero copy.** `buffer` is memory outside of Lua with typed views, for pixels, samples and vertices. A view of memory that belongs to the GPU or to a callback is valid only for that frame or callback; its generation number makes later use an error. Long text from files can reach Lua through `lua_pushexternalstring` of Lua 5.5 without a copy. Copying is right wherever the owner is unclear.

**Threads.** Lua, windows and drawing belong to the main thread. What waits runs on a worker, which posts its result; the scheduler then resumes the task. Workers never touch Lua. See [Tasks](#tasks). The audio thread never waits for anyone, see [Sound](#sound).

**Descriptors.** A module lists its functions in a table: name, function, parameters, result, capability, one sentence. The table produces the checks at run time, `docs/reference.md`, and `docs/types.lua` for editors. There is no second place to forget: `zig build docs` writes both files, and the tests fail when they are out of date. `docs/guide.md` is written by hand. `tests/docs_test.c` checks its code as `lunette check` does, and that every function it names exists.

```c
static const Function FUNCTIONS[] = {
    { "open", sound_open, "path: string, volume?: number", "Sound | error", "audio.play", "Opens a sound file." },
    { "Sound:play", sound_play, "", "", nullptr, "Starts from the beginning." },
};
```

Lists are written `string[]`, tables with texts as keys `string{}`, and tables with fixed fields have a name and a description of their own, such as `RunOptions`. A field that is not described is an error, with its whole path: `options.headers`. While arguments are read, nothing is allocated in Lua: a finalizer could run and close an object that was read already.

Checks are strict: `"10"` is no number, and an argument too many is an error. A function whose result says `error` can fail, and then gives `nil` and the error. If it fails with `no_memory`, `bind` collects garbage and calls it a second time, since Lua does not see the memory that its garbage holds in objects. So such a function must not have changed anything by then.

**Capabilities.** [`app.toml`](#apps) lists what an app may do; everything else fails with an error that names the capability. Keyboard hooks for all programs, recording sound or the screen, starting programs, and shaders are capabilities of their own.

## Apps

An app is a folder with `app.toml`, `main.lua`, and what else it needs. `examples/hello` is a small one.

```toml
name = "mixer"      # Lowercase letters, digits, - and _

[capabilities]      # Everything else is refused
clipboard.read = true
fs.read = ["documents/mixer", "D:/samples"]
net.http = ["api.example.com"]
```

- **A typing error is an error.** A setting or capability that does not exist stops the app before it starts. The capabilities that exist are those in the descriptions of the modules, so there is no second list. Some take a list, such as folders or hosts, and `true` means all. Each module checks its own entries before the app starts.
- **All Lua files are read before the app starts**, 16 MB at most, without hidden ones and without following links. So `require` never waits for a disk, and can only find what lies in the folder: `require "ui.mixer"` looks for `ui/mixer.lua` in a list, not on the disk.
- **`require` runs a file once** and keeps what it returned. The file cannot wait while it runs, or another task could get it half done. It can start tasks. A circle is an error.
- **If `main.lua` fails, the app ends**, because it is only half set up. If another task fails, the rest goes on. The exit code is 1 in both cases.
- **`lunette check` compiles every file, and refuses names that nobody declared**, such as `tiem.sleep`. For that it puts a `global` declaration of all that Lunette provides in front of each file; the compiler of Lua 5.5 does the rest. It finds the first such name of each file. Global variables of the app are written `_G.name`. At run time all of Lua's rules for globals stay as they are.

A turn may take 2 seconds, and after 10 the process ends. Lua may hold 256 MB. An app that does nothing starts and ends in 20 ms on the development PC, 8 of them for the libraries of Windows that the modules need.

## System

`src/modules` has a file for each module. All that can wait does so on another thread, in a `Job`: it owns an arena with copies of the arguments, whatever it finds out, and the first error. An event tells it that nobody waits any more.

Who grants something should know what it covers. So these rules are strict, and the tests attack them:

**Files.**
- A path starts with a drive, a server, or a name such as `documents`. There is no current folder, and `..` is refused.
- It is checked twice: its text before anything is opened, so that nobody learns whether a file outside exists, and then the real path of what was opened, because links can lead anywhere.
- To create, move or delete something, its folder is opened first and stays open. Nobody can replace it meanwhile.
- `write` fills a new file, which then takes the place of the old one. The new one has the permissions of its folder.
- An app can always use `data`, which is `%LOCALAPPDATA%\Lunette\<name>`, and read its own folder. Your own apps with the same name share `data`. Installed ones have another place, see [Isolation](#isolation).
- A hard link to a file elsewhere counts as a file of the folder. Creating one needs rights on both sides.

**Processes.**
- A name is found only in the folders of `PATH`. Windows itself would look in the current folder first.
- Each argument arrives as it is. Batch files are refused, since `cmd` would read the arguments by rules of its own.
- The program and all that it starts end when the task is closed or its time is over. It inherits its three pipes and nothing else.
- Whoever may run `cmd` or `powershell` may do everything. No list of files and no container can change that, so `lunette install` says it.

**Web**, with WinHTTP of Windows, so there is no other library to keep up to date.
- An entry without `http://` allows only encrypted connections.
- Answers may be packed with gzip, but not with deflate: servers send it with the header of zlib, and WinHTTP fails then.
- Redirects are followed here and not by WinHTTP, because every host has to be listed. Headers other than `Accept`, `Accept-Language` and `User-Agent` do not travel to another origin, and nothing goes from https to http.
- There are no cookies, and the name and password of the Windows user are never sent.
- A host is granted by its name. What address the name leads to is not checked, so an owner of a listed host can point it at this PC.

**Pipes.** The other program learns who the user is but cannot act as them. A line can have 4 MB.

**Clipboard, power, notifications.** Windows ties the clipboard to a window, so each access has a hidden one on its thread. Shutting down never forces programs to end. The first notification of an app enters its name in the registry, or Windows would not show it. Nothing removes that yet.

## Time limits

Every call into Lua has two limits. `src/bind/host.c` implements them, `tests/host_test.c` attacks them.

**Soft limit: an error.** Lua can call a hook every so many instructions, and the hook can raise an error. Kept on all the time it makes tight code more than twice as slow (Lua 5.5.1: a loop +123%, function calls +109%). So no hook is set while a call is in time. A second thread watches the clock. When a call is late, it suspends the main thread, sets the hook for the coroutine that runs, and lets the thread go on. Lua allows `lua_sethook` during an interrupt, and this is one. Between suspending and resuming nothing may allocate or take a lock.

The error cannot be held up:

- The hook stays set, so a `pcall` that catches the error gets the next one at once.
- A hook belongs to one coroutine. `resume`, `wrap` and `close` are ours; they tell the watchdog which coroutine runs and set the hook in the next one.
- Lua turns hooks off inside of a hook, and calls message handlers there. After a timeout no handler, `__tostring` or `__close` of the script runs in that state. If a later call closes a coroutine that was stopped, only the hard limit guards its `__close`.

**Hard limit: the end of the process.** Some code cannot be stopped from inside: finalizers, where Lua turns hooks off, and C functions such as `string.find` with a slow pattern. The watchdog writes what was running to standard error and ends the process with code 121. That is safe because an app has its process to itself.

Each handler gets a call of its own from C. Several in one call would share a limit, so that a slow one also stops those after it, as once in termica.

The clock is real time without the time the PC sleeps. So a module must not wait inside of a call, not even for a dialog.

**Memory.** The cap covers everything Lua allocates. When it is reached, Lua collects garbage but runs no finalizers, and its next normal collection can lie beyond the cap: then garbage with finalizers fills the memory for good. So a call that hit the cap ends with a full collection. Text that Lua takes over without a copy counts too. The memory of objects has a limit of its own, 512 MB for each app.

The collector runs in generational mode. In its usual mode Lua 5.5.1 falls behind when garbage has finalizers, as all our objects do: a loop that dropped 1.5 million objects reached 38 MB, and stays below 0.1 MB now.

## Tasks

All code of an app runs in tasks, which are coroutines that take turns. `src/bind/scheduler.c` runs them, `src/kernel/loop.c` knows what they wait for, `tests/task_test.c` attacks both.

```lua
local function limit(seconds, task)
    local timer <close> = async.start(function() time.sleep(seconds) task:close() end)
    return task:wait()
end
```

- **Waiting looks like a call.** A function whose result says `later` suspends the task until its operation has ended. Coroutines that a script makes itself, `pcall` and iterators may lie in between: ours pass the waiting on to the task. It is refused where Lua cannot suspend C: in `table.sort`, `string.gsub`, message handlers, finalizers, and `__close` while a task is being closed.
- **Each turn has limits of its own**, so a slow task is stopped and the others go on. Waiting does not count.
- **No error gets lost.** If nobody waits for a task that fails, the log has the error. `wait` raises it again.
- **Closing ends a task where it waits**, runs its `__close` handlers, also those of coroutines in it, and cancels its operation. A task that closes itself ends when it waits next.
- **Nobody else can go on with a waiting coroutine.** `coroutine.resume` and `close` refuse it, and the coroutine of a task: it would continue with the result of something else. The host marks these coroutines in the lowest bit of the pointer that Lua keeps for each.
- **Tasks cannot wait in circles.** Each waits for one thing at most, so `wait` follows the chain and refuses.
- Tasks that become ready during a turn run in the next one. So those that never rest cannot keep timers and workers waiting.
- Tasks change only where they wait. But `n = n + task:wait()` reads `n` before it waits, so a change by another task in the meantime is lost.

Most modules use a `Job` for this, see [System](#system). Below it, a module describes what it waits for as an `Operation`: `work` on a thread of the pool of Windows, `finish` on the main thread, `cancel`, `destroy`. It copies what it needs from the arguments. When an app closes, it cancels all operations and waits for them, because their code may still use its objects. So `work` without a `cancel` must be short.

Timers use time without sleep, as the time limits do. A second of waiting costs no processor time.

### Events

A module that gets a function keeps only its number, and `bind` the function itself. The module posts an event with this number, and in the next turn a new task runs the function. So `on_click` can wait, nothing of Lua runs inside of a window procedure, and events keep their order.

- A number belongs to the module only if its function did not fail. Otherwise the function is forgotten at once.
- If a click and the end of a `time.sleep` arrive in the same turn, the task that slept goes first.
- An open window holds the loop, so the app goes on after `main.lua` has ended.
- While the user moves a window or a menu is open, Windows runs a loop of its own. A timer in it lets the tasks have their turns.
- An object can have a `drop` besides its `destroy`: when a script loses a window, the window stays open. Only `close` closes it.
- `on_click` often uses its own button, and then each keeps the other one. Closing the window lets go of all functions in it. For a control that never was in a window, or was taken out of it, this stays until the app ends.

## Calls

`spikes/calls` measures them on the development PC, with every check of a descriptor: capability, number and types of arguments, handle with generation.

| | |
| --- | ---: |
| Lua to C, nothing to do: bare function | 10 to 15 ns |
| Lua to C, nothing to do: descriptor | 17 to 20 ns |
| Two integers in, one out: bare function | 20 ns |
| Two integers in, one out: descriptor | 30 ns |
| Handle and number: descriptor | 42 to 58 ns |
| C to Lua and back, with new limits | 64 to 95 ns |
| A host: private memory, time to create | 53 KB, 0.1 ms |
| 4 MB of text to Lua: copied, without a copy | 1.4 ms, 3 µs |

A turn is dearer: `time.sleep(0)` takes 2.0 µs, starting a task and waiting for it 3.0 µs, on the same PC with everything built by `zig cc -O3`. Most of it is Lua itself: `coroutine.yield` and going on take 1.7 µs there. A sleeping task needs 1.3 KB.

With the real dispatcher in `src/bind/bind.c`, a method of `Buffer` costs 60 to 80 ns. So checks are not worth avoiding. Text without a copy is worth it for megabytes; at 64 KB there is no clear difference.

## Drawing

**Forms** use Direct2D on the CPU (WARP) with DirectComposition, from brim. A form costs 4 MB and no GPU driver. More in [Windows and forms](#windows-and-forms).

<a id="canvas"></a>**Canvas.** `ui.canvas` is a child window in a form, on which the graphics card draws with Direct3D 12 through `SDL_GPU`. A prototype, `spikes/canvas`, measured first (GTX 1660, 60 Hz):

| | Direct3D 12 | Vulkan |
| --- | ---: | ---: |
| Private memory: form alone | 4 MB | 4 MB |
| Private memory: with a canvas | 100 MB | 148 MB |
| Private memory: canvas closed again | 62 MB | 121 MB |
| A new device for every canvas adds | 1 to 4 MB each time | nothing clear |
| One device for all canvases adds | 0 | 0 |

- **Only Direct3D 12.** Every PC with Windows 11 has it, and Vulkan needs more memory. Without it the canvas stays empty, and the log says why.
- **The first canvas loads the GPU**, on another thread, since the driver takes half a second. One device stays for all canvases until the app ends: closing it does not give the memory back, and opening it again leaks. An app without a canvas never loads the driver.
- **Nothing of a form can lie on top of a canvas**: it is a window of its own. An outer window around it cuts off what a scrolling group hides.
- **`on_frame` records, C draws.** Lua describes a frame with a `Painter`, `src/gpu/draw.c` turns it into triangles, and the frame goes to the graphics card when the function has ended. It can wait; there are never two at once. If it is the same as the one before, nothing is shown again.
- **One clock for all canvases of an app** is a thread that waits for the screen. It rests when nothing is animated or seen.
- **Every shape is a rectangle for the shader**, which computes how much of each pixel the shape covers. So edges are smooth at any size and angle, without multisampling. Polygons are cut into triangles by us, with a border of one pixel.
- **Texts are painted once by Direct2D** into pages of 1,024 by 1,024 pixels, which stay on the card. A page is never changed while a frame that waits may use it.
- **Pictures** are PNG or JPEG, read by the codecs of Windows on another thread. `Picture:write` copies from a `buffer` straight into memory that the card reads.
- **A lost device**, for example after an update of the driver: canvases go on by themselves, pictures and shaders have to be loaded again. Until then they draw nothing, and `is_lost` says so. An error while drawing would stop the canvas instead.

<a id="layout"></a>**Layouts.** `Painter:layout` takes tables with boxes in each other, as brim does for its plugins, and [Clay](https://github.com/nicbarker/clay) finds their places. In a canvas everything is drawn anew for each frame, which is what Clay is made for; forms keep [their own layout](#windows-and-forms). Scripts never see Clay: `src/ui/arrange.c` hides it, `src/modules/painter_layout.c` reads the tables and draws, and `src/ui/canvas_boxes.c` knows where the mouse is.

- **Clay computes in double precision here.** In single precision the loop that shares out room does not end with some very different sizes, because what is left gets lost by rounding. A test with random boxes hung there. `build-support/clay/clay_double.h` compiles the unchanged source that way.
- **It recognizes texts by a hash of 32 bits.** When two of them have the same one, it takes the words of one for the other, and would read beside the shorter one. So all texts of a layout are copied into one block with room behind it. What is left is one text in billions that breaks at the wrong place.
- **What scrolls is a layout of its own**, so that it can be as high as it needs. How far it is scrolled belongs to the canvas, which finds a box again by its `id` or its place in the tables.
- **A click belongs to what the user sees**: while a frame is recorded, the boxes and functions of the one before are still valid. They are released when the next one is shown, or later, if their function still waits to run.
- **Limits**: 2,000 boxes and 8,000 lines in a layout. A mistake names the box, `box[2][1].width must be ...`, and the frame is not shown.
- **Not possible yet**: the keyboard and screen readers in boxes, text input, dragging the bar that shows how far a box is scrolled, and scrolling in a layout that is rotated.

**Shaders** of apps are compiled before, with `dxc.exe`, and need the capability `gpu.shaders`. `lunette doc shader` writes the file that they include; it holds the code for the smooth edges, which our own shaders use too. We check the container, Direct3D its signature: of 300 files with random changes it took none. A shader that never ends cannot be stopped by us. Windows resets the graphics card after two seconds.

**Keyboard and mouse** come from our own window procedure, not from SDL, which believes that a child window never has the focus. Keys are named by their place on a keyboard of the USA. When a canvas loses the keyboard, it lets go of all keys, buttons and the mouse, with an event for each. While it has the mouse for itself, Escape gives it back, so an app cannot keep it.

**Gamepads** come from SDL, on a thread of their own: DirectInput needs 0.1 to 0.6 s to look for them, at the start and each time that a device is plugged in. The main thread asks for their state once in each turn and does not wait if that thread is busy.

`zig build bench` measures a frame, `tests/gpu_test.c` and `tests/canvas_test.c` read pixels back from the card. Not tested: cards of AMD and Intel, a PC with two cards, scaling that changes between monitors, a real reset of the card, input methods, real gamepads.

## Isolation

`lunette run` is for your own apps: one process, and the checks of the modules. Apps of others are installed, and run in two processes:

```
 lunette (the broker)                        lunette isolated (the app)
 reads app.toml and the files of the app     Lua, windows, graphics, sound
 fs, net, process, pipe, serial, hid,   <─── calls, cancel, close
 power, notification, dialogs for files ───> answers
 can do what the user can                    AppContainer without any capability
```

- **The wall is Windows, not our checks.** A mistake in Lua, a codec, SDL or a driver gives an attacker a process that can open no file of the user, no network, no other program and no key for the start of Windows. A test does just that from inside, with functions of Windows instead of Lua.
- **The broker believes nothing.** It reads app.toml itself, and checks every call: the capability, the number and kind of the arguments, objects, sizes. 20,000 random and damaged messages did it no harm.
- **Modules do not know about it.** Arguments and results are values that the descriptions already explain, so `bind` can send any call. A list in `modules.h` says which modules work outside.
- **One broker for each running app**, its parent process. It needs no name that others could take, and both end together. The app inherits two pipes, no other handles, and an environment without the variables of the user.
- **What is installed is a copy**, pinned by the SHA-256 of all its files. If one changes, the app does not start. `install` says what the app may do, and what is new in an update.

What it does not cover:

- Programs that an app may start run outside, as the user.
- The clipboard, which text fields need. Scripts still need the capability, but code that broke out would not.
- Reading what all apps of the Microsoft Store can read, such as `C:\Windows` and installed programs.
- Windows that look like those of others, or cover them. An app can be above all others and without a frame.
- Memory and CPU have no limit of their own. There are no signatures: you decide whether you trust the place an app comes from.

Measured: the start takes about 60 ms longer (window after 174 ms), a call that does not wait takes 45 µs instead of 1 µs, and reading a file of 16 MB 22 ms instead of 8 ms. Drawing, controls and sound are as fast as before, because they stay inside. Not tested: a microphone, gamepads and input methods in the container.

## Sound

`src/audio/mixer.c` adds up to 64 voices, on the thread of the sound device. The main thread fills a voice, starts it, and then changes only atomic values, such as its volume. So the audio thread takes no lock, allocates nothing, and nothing that Lua does can hold it up.

- **Everything inside is f32, stereo, 48,000 Hz.** SDL converts when something is loaded or written. A sound that plays as it is costs an addition for each sample; another speed adds a curve through four of them.
- **No clicks.** Every change of volume, place, pause and stop takes 5 ms or more. What is louder than 0.8 is bent, so that many sounds at once do not crackle.
- **The codecs are those of Windows** (Media Foundation), loaded with the first file: WAV, MP3, AAC, FLAC, WMA. They run in the process of the app, on files that the app may read. 240 damaged files did no harm.
- **A thread of the player** opens the device, decodes music a second ahead, and closes the device after 5 seconds of silence, or the PC could not go to sleep. Without a device, time passes all the same, so nobody waits forever for the end of a sound.
- **A stream of a script** is a ring between its task and the audio thread. It begins to play when it is half full. How long Lua may be busy is up to its `seconds`; `Voice:gaps` counts what went wrong.
- **Recording** goes into a ring for 10 seconds. If nobody reads, the newest is lost and counted.
- **The device is the one chosen in Windows**, which has a setting for each program.

Measured with a recording of what Windows plays: a sine of 1 kHz, during which Lua was busy twice for 1.9 seconds, has not one sample that is wrong, neither as a sound nor as a stream. The first sound is heard after 34 ms. 32 sounds with another speed and 2 of music need 6% of a core. Not tested: devices that are pulled out while they play, Bluetooth, more than two channels, a microphone (only one that SDL pretends to have).

## Devices

Named pipes, serial ports and HID devices are the same in `modules/channel.c`: a handle, one task that reads and one that writes, with time limits, and an end for both when it is closed. What was read when the time was over stays for the next call. Drivers disagree about what to say when a device is pulled out; it is always `closed` here.

app.toml lists ports by name and HID devices by the ids of maker and product. Windows refuses keyboards and mice, so no app can read passwords this way.

Not tested: a device at a real serial port, and reports of a real controller. The development PC has a COM1 with nothing on it, which opens, waits and closes, and its HID devices can be listed.

## Windows and forms

`src/ui` knows nothing of Lua, `src/modules/ui.c` nothing of drawing. `tests/ui_test.c` plays the user on a desktop that nobody sees, `tests/accessible_test.c` the screen reader.

- **A control belongs to the group it is in, and to the script as long as that can reach it.** After its window is closed, it is still safe to use, and does nothing.
- **Our own layout, 500 lines** instead of Clay: columns and rows, `grow`, a gap, and a height that follows from the width. Clay lays out everything anew for each frame, and forms rarely change.
- **All is drawn again when something changes**, which takes 2 to 3 ms for a full form. Nothing is drawn otherwise. A fade takes about 8 frames. The caret stops blinking after 20 seconds.
- **Menus and dialogs are those of Windows**, which know the keyboard, screen readers and several monitors. Menus become dark with a function that Windows does not document; without it they are light. Its dialogs for questions are always light.
- **Dialogs run on a thread of their own**, as the loop that Windows runs in them would hold up the tasks. Closing the task closes the dialog, also while Windows is still loading it.
- **A file that the user has chosen may be used without a capability**, to read and to write, until the app ends. What counts is where its path led at that moment: if a folder on the way is replaced by a link later, it is refused.
- **The look follows AppDesign**, the rules that brim and WMStack share, and every app gets it without asking. Surfaces have a little of the accent color, or of the background that the app has chosen. What holds input is deeper than the window, and what can be clicked is above it. What is on or selected has the accent color, made darker or lighter if it could not be seen. `src/ui/style.c` calculates all colors, and `tests/look_test.c` measures the contrast for hundreds of accent colors.
- **Hover, press, focus and switches fade in 0.12 s**, and the knob of a switch has a spring, which turns around midway at the same speed. Each control only knows how far it has come, and each frame brings all of them one step closer. When the last one has arrived, the timer stops. Without "Animation effects" in Windows and in a contrast theme, all changes at once.
- **Colors come from Windows**: light or dark, the accent color, and all of them in a contrast theme. An app can choose the color of a label, of what shows a value, and of the background, and a contrast theme takes no notice of that. So every app can be read by everyone. Scaling and the size of text also follow Windows, for each monitor.
- **Icons are SVG**, drawn by Direct2D as in brim, once for each control, color and size in pixels. `currentColor` is the color of the text next to it. Where a file cannot know what is behind it, which is on the main button, on a disabled one and in a contrast theme, all of it has that color. A button has a text, or a `label` that is its tooltip and what a blind user hears; without both it is refused. The tooltip is the one of Windows, whose library is only loaded when the pointer is on such a button.
- **Materials** are those of AppDesign. Every window is pastel. A window without a frame can be of frost: Windows blurs what is behind it, and our tint of 92% lies on that, so that muted texts still have a contrast of 4.5 on black and on white. It is opaque on Windows 10, without "Transparency effects" and in a contrast theme. Windows cuts its corners, so there are only 0, 4 and 8. A group can be pastel, for content below a header of frost. What the user does in a dialog blocks the window, which then shows its content at 40%, as Windows tells it that it is disabled. The shadow in the accent color and the light of the pointer are left out: they need gradients or a redraw for each movement of the mouse.
- **A small SVG can keep Direct2D busy for hours**: groups that `use` each other, clips inside of clips, a dashed line without an end. It draws on the main thread and cannot be stopped. So we go through each drawing first as Direct2D will, count, and refuse what is over the limit. `tests/icon_test.c` has these files.
- **Setting something from a script posts no event.** Otherwise two controls that follow each other would never stop.
- **Passwords** are not given to the clipboard, to screen readers or to input methods. Steps by words are off, since they tell about the words.
- **Lost devices**, for example after a new driver: the renderer and all that depends on it are created again.

**On the desktop.** `examples/widgets` shows what Rainmeter does, with four windows in one process.

- A window without a frame is moved by the loop that Windows has for titles, so that it behaves as any other.
- What is behind a window shows through, because DirectComposition puts it together with the others. A canvas is opaque: gauges are controls (`graph`, `ring`, `progress`), and no driver of a graphics card is loaded for them.
- One on the desktop goes back behind all others whenever Windows wants to bring it to the front. To show the desktop, Windows puts that in front of everything but the windows that are always on top. Nothing announces it, so we look after each change of the foreground, and such a window is on top until another program comes. To belong to the window of the desktop would be easier, but then an app that hangs would hold up the desktop, and a container may not.
- How busy the PC is, `system.meter`, needs no capability: any program can ask Windows for it, also in a container. The sizes of drives are refused there, so `fs.drives` has a capability and works in the broker.

Not possible yet: letters with Alt in menus, several selected rows, sorting by a click on a title, reading the text of an editor word by word with a screen reader, and seeing the composition of an input method in our own style.

## Targets

To be enforced by a benchmark, as in brim. Measured on the development PC with a form that has every kind of control.

| | Target | Measured |
| --- | --- | --- |
| App with a form, no canvas: private memory | 12 MB | 8 to 10 MB |
| Idle, no timers | 0.2% of one core | 0.0%; 0.6% while a caret blinks |
| Start until the first form is visible | 250 ms | 86 to 116 ms |
| Four widgets, drawn once a second: private memory, CPU | 12 MB, 1% of one core | 8 MB, 0.7% (in a container 10 MB for both processes, 0.3%) |
| Handling a call from Lua, without the work itself | 0.1 µs | 0.06 to 0.08 µs |
| CPU for a frame with 1,000 shapes, from Lua to the GPU | 2 ms | 1.0 ms, 1.4 ms for 1 of 100 frames (`zig build bench`) |
| The same for a layout with 501 boxes, of which 250 are texts | 4 ms | 2.3 ms, 3.2 ms for 1 of 100 frames |
| Frames of `examples/comets` that are late | 1% | 0 of 1,162 |

## Choices

- **Lua 5.5**: `lua_pushexternalstring`. brim and termica use 5.4.7, which does not have it.
- **`zig build`**: the recipe for SDL exists there. Zig has no AddressSanitizer for Windows, so those tests use LLVM Clang, as in brim.
- **SDL 3, static**: GPU, audio and gamepads in one dependency. Not for windows, forms or input. Its 2D renderers, OpenGL, Vulkan, cameras and the files for other systems are left out: it compiles in 1 minute instead of 6. The linker drops what is not used, so it costs nothing in a program without it.
- **Clay** for `Painter:layout`: one file without dependencies, which brim uses as well. Its way of sharing out room, with limits and texts that break, would be a lot to write again. See [Layouts](#layout) for what we do not leave to it.
- **WinHTTP**, Media Foundation and the Windows Runtime: they come with Windows, and are updated with it.
- **tomlc17** for `app.toml`: termica uses it already, and it reports lines, limits its depth and checks UTF-8.

## Where things come from

| From | What |
| --- | --- |
| brim | renderer, text editing, screen readers, the look of controls, services, tasks, the start of the Lua host |
| termica | manifest and lock file of plugins, draw lists, serial ports, SDL recipe |
| WMStack | pipe that admits only the current user, keyboard hook on a thread of its own, springs. Its zones stay there: Lunette talks to it over its pipe |

Code is copied, not shared, until two projects need the same change twice.
