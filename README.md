# Lunette

A Lua runtime for native Windows programs: forms, GPU graphics, audio, input and system services, behind an interface that checks every call. Written in C23.

A lunette is a window in the shape of a half moon. *Lua* is the moon; the rest is windows.

**Status:** milestone 2 is done. Lunette runs apps, with limits on time and memory, checked calls between Lua and C, and tasks that wait without blocking each other. They can use files, other programs, the web, named pipes, the clipboard, power, monitors and notifications: see [docs/reference.md](docs/reference.md). There are no windows yet, and the GPU canvas is a prototype. This is what a program should look like one day:

```lua
local win = ui.window { title = "Mixer", width = 480, height = 320 }
local sound <close> = assert(audio.open("loop.ogg"))
win:add(ui.slider { label = "Volume", on_change = function(v) sound:set_volume(v) end })
local canvas = win:add(ui.canvas {})
canvas:on_frame(function(g, dt) g:rect(10, 10, 80, 80, "#4cc2ff") end)
```

## Run

An app is a folder with `app.toml` and `main.lua`:

```powershell
lunette check examples/hello                 # looks for mistakes, also misspelled names, without running it
lunette run examples/hello Ada Grace
lunette run examples/wmstack                 # talks to WMStack
```

[DESIGN.md](DESIGN.md#apps) describes `app.toml` and `require`.

## Build

Needs Zig 0.17.1. The first build compiles SDL, which takes several minutes.

```powershell
zig build                                    # to zig-out\bin
zig build test                               # and test-asan, which needs LLVM's Clang
zig build docs                               # writes docs from the descriptions of the modules
zig build spike-calls                        # what calls between Lua and C cost
zig build spike-canvas -- direct3d12         # or vulkan; shows a small window for about 25 seconds
```

[DESIGN.md](DESIGN.md) says how it works and why, [PLAN.md](PLAN.md) what comes next. MIT license.
