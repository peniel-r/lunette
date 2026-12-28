# Roadmap

A milestone is finished when its last line is true and its tests pass, also with AddressSanitizer.

## 0 Prototypes

- [x] GPU canvas inside a Direct2D form: it works, see [DESIGN.md](DESIGN.md#canvas)
- [ ] The same on AMD or Intel graphics, with two monitors of different scaling, and with a real keyboard and input method
- [x] Lua 5.5 host: memory cap, time limits, hostile scripts, see [DESIGN.md](DESIGN.md#time-limits)
- [x] What a call from Lua to C costs, with all the checks of a descriptor: about 50 ns, see [DESIGN.md](DESIGN.md#calls)
- [x] Compile only the parts of SDL that are used: the first build took over six minutes

Done when the targets in DESIGN.md are confirmed or corrected by measurements.

## 1 Kernel

- [x] `base`: arenas that report failure, text views, errors
- [x] Handles with owner and generation
- [x] Scheduler for coroutines, `async`, see [DESIGN.md](DESIGN.md#tasks)
- [x] Descriptors, which produce checks, reference and editor types
- [x] Capabilities, checked on every call
- [x] Capabilities from `app.toml`, with the TOML parser of termica, see [DESIGN.md](DESIGN.md#apps)
- [x] Count text that Lua got without a copy towards the memory cap
- [x] `lunette doc`
- [x] `lunette run` and `check`, and `require` for the files of an app
- [x] Modules `log` and `buffer`
- [x] Module `time`

Done when no hostile script can hang or crash it, and opening and closing an app 10,000 times does not add memory.

## 2 System

- [x] Files, processes, HTTP, clipboard, power, monitors, notifications
- [x] Control WMStack and other programs over named pipes: `examples/wmstack`

Done when everything that waits is asynchronous, and every refusal names the capability that is missing.

## 3 Windows and forms

- [x] Any number of windows, layout, menus, dialogs, see [DESIGN.md](DESIGN.md#windows-and-forms)
- [x] Controls: button, switch, check box, choice, slider, progress, text input
- [x] New controls: list, table, tabs, text of several lines
- [x] Screen readers, contrast themes, light and dark
- [x] `examples/settings`
- [x] SVG icons, on buttons and on their own
- [x] The look of AppDesign: tinted surfaces, fields that are deeper, fades and springs
- [ ] Try it with a person: Narrator, a real input method, two monitors with different scaling

Done when a settings form can be used with the keyboard, with a screen reader, and on two monitors with different scaling. The tests cover the first two; the development PC has one monitor.

Ideas: programs without a console window, an icon for each app, sorting tables, `TextPattern` so that screen readers can walk through an editor, pictures in forms (with the canvas).

## 4 Canvas and input

- [x] 2D drawing with lines, shapes, text and pictures, see [DESIGN.md](DESIGN.md#canvas)
- [x] Keyboard, mouse with relative movement, gamepads
- [x] Shaders compiled ahead of time, behind a capability
- [x] `examples/comets`, a game, and `examples/water`, a shader
- [x] `Painter:layout`: boxes that arrange themselves, with Clay, and `examples/merchant` and `board`
- [ ] Try it with a real gamepad, and with graphics of AMD or Intel

Done when a small game keeps its frame rate, and an app without a canvas never loads a GPU driver. Both are measured: see the targets in DESIGN.md.

Ideas: pictures of a canvas for tests of apps, drawing into a picture, sprites in one call for tens of thousands of them, boxes of a layout for the keyboard and screen readers.

## 5 Audio and devices

- [x] Playback, streaming, mixing, recording, see [DESIGN.md](DESIGN.md#sound)
- [x] Serial ports, from termica; HID
- [x] `examples/synth`
- [ ] Try it with a microphone, a device at a serial port, and a controller over HID

Done when sound has no gaps while Lua is held up on purpose. Measured, see DESIGN.md.

Ideas: choosing a device, seeking in music, effects, MIDI, recording what other programs play.

## 6 Isolation

- [x] An AppContainer for apps of others, and a broker for each of them, see [DESIGN.md](DESIGN.md#isolation)
- [x] Packages pinned by hash, from termica's plugins: `lunette install` and `lunette start`
- [x] Files chosen in a dialog need no capability
- [ ] Try it with a microphone, a gamepad and an input method

Done when an app that is not trusted cannot open a file it was not granted. `tests/isolation_test.c` tries it from inside.

Ideas: an entry in the Start menu, limits for memory and CPU, less privileged containers, signatures.

## Widgets on the desktop

- [x] Windows without a frame, transparent, on the desktop or above all others, see [DESIGN.md](DESIGN.md#windows-and-forms)
- [x] Graphs and rings, how busy the PC is, drives, the local date
- [x] `examples/widgets`

Ideas: an icon in the notification area, starting with Windows, temperatures and the load of the graphics card, what a player plays, pictures in forms.

## Examples and guide

- [x] `docs/guide.md`, whose code the tests check, and a reference with contents and a table of capabilities
- [x] `examples/notes`, `processes`, `weather`, `pc`, `focus`, `pixels` and `beats`

## 7 Version 1.0

- [ ] Names no longer change, with a test that guards them
- [ ] A module of brim and a plugin of termica, ported

## Not planned

- Linux and macOS: forms, screen readers and most services are written for Windows.
- Calling any DLL from Lua (FFI): it would undo every check.
- LuaJIT: compiled code does not call the hook that limits its time.
