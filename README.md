<img src="assets/lunette.svg" width="64" height="64" alt="Lunette">

# Lunette

A Lua runtime for native Windows programs: forms, GPU graphics, audio, input and system services, behind an interface that checks every call. Written in C23.

A lunette is a window in the shape of a half moon. *Lua* is the moon; the rest is windows.

**Status:** milestone 6 is done. Lunette runs apps with limits on time and memory, checked calls between Lua and C, and tasks that wait without blocking each other. They can open windows with controls, menus and dialogs, draw on the graphics card, read the keyboard, the mouse and gamepads, play and record sound, talk to serial ports and HID devices, and use files, other programs, the web, named pipes, the clipboard, power, monitors and notifications. Windows can also lie on the desktop as widgets. Apps of others run in a container of Windows, which keeps them from everything that you did not allow: see [DESIGN.md](DESIGN.md#isolation). What comes next is in [PLAN.md](PLAN.md).

```lua
local progress = ui.progress { label = "Copied" }
local window
window = assert(ui.window({ title = "Copy" }, {
    ui.label { text = "Copies a folder", style = "title" },
    progress,
    ui.button { text = "Start", default = true, on_click = function()
        for i = 1, 100 do
            time.sleep(0.02) -- the window stays usable
            progress:set_value(i / 100)
        end
        ui.ask({ text = "Done" }, window)
        window:close()
    end },
}))
```

## Install

Extract the zip of the [latest release](https://github.com/peniel-r/lunette/releases/latest) anywhere, and put that folder on your `PATH`. Or build and install it with PowerShell 7 and [Zig 0.17.1](https://ziglang.org/download/):

```powershell
./build.ps1 -Install
```

More in [Install and build](docs/install.md).

## Run

An app is a folder with `app.toml` and `main.lua`:

```powershell
lunette install examples/comets               # an app of others: shows what it may do, and copies it
lunette start comets                          # runs it in a container
lunette check examples/hello                 # looks for mistakes, also misspelled names, without running it
lunette run examples/hello Ada Grace
lunette run examples/settings                # a window with settings
lunette run examples/notes                   # an editor for text files, which needs no capability
lunette run examples/processes               # which programs are running
lunette run examples/weather                 # the forecast from a web service
lunette run examples/pc                      # monitors, drives, power and devices
lunette run examples/focus                   # a timer in a small window above all others
lunette run examples/navidrome               # plays music from your own Navidrome server
lunette run examples/pixels                  # draws pixel art, and saves it as PNG
lunette run examples/merchant                # a shop as in a game, made of boxes that arrange themselves
lunette run examples/board                   # cards that are dragged between columns
lunette run examples/beats                   # a drum machine
lunette run examples/comets                  # a game, with the keyboard or a gamepad
lunette run examples/synth                   # a keyboard that plays tones, or your voice
lunette run examples/water                   # a shader
lunette run examples/widgets                 # a clock and gauges on the desktop, as Rainmeter has them
lunette run examples/wmstack                 # talks to WMStack
```

## Learn

- [docs/install.md](docs/install.md): how to install, update, remove and build Lunette.
- [docs/guide.md](docs/guide.md): how to write an app, from the first window to drawing, sound and the web, and which parts of Lua there are.
- [docs/reference.md](docs/reference.md): every function and every capability.
- [docs/types.lua](docs/types.lua): the same for editors, see [the guide](docs/guide.md#help-in-the-editor).

## Build

Needs Zig 0.17.1. The first build compiles SDL, which takes a minute or two.

```powershell
zig build                                    # to zig-out\bin
zig build test                               # and test-asan, which needs LLVM's Clang
zig build docs                               # writes docs from the descriptions of the modules
zig build bench                              # what a frame with 1,000 shapes costs
zig build spike-calls                        # what calls between Lua and C cost
zig build spike-canvas -- direct3d12         # or vulkan; shows a small window for about 25 seconds
```

[DESIGN.md](DESIGN.md) says how it works and why, [PLAN.md](PLAN.md) what comes next. MIT license.
