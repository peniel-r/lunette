# Canvas and input (milestone 4)

Approved on 2026-12-25. DESIGN.md stays the binding document: what is built moves there.

## Why

The user writes small games and lively tools in Lua, next to normal forms.

**Done when** a small game keeps its frame rate, and an app without a canvas never loads a GPU driver.

## Goals

- **Canvas:** `ui.canvas {}` is a control like any other. `canvas:on_frame(function(g, dt) ... end)` draws it.
- **Drawing:** lines, rectangles, circles, polygons, text, pictures; move, rotate, scale, clip, transparency. Lua records, C draws all of it in a few batches. If nothing changes, nothing is drawn again.
- **Pictures:** PNG and JPEG through the capability `fs.read`, or from a `buffer`, without another copy in our code.
- **Input:** events, and "is this key down?". All keys are released when the canvas loses the focus. The mouse can be captured for relative movement, and Escape always frees it. Gamepads connect at any time.
- **Shaders:** a shader of the app gives the pixels of a shape or a picture their color. It comes compiled, and needs the capability `gpu.shaders`.
- **Proof:** a small game in `examples/`, a benchmark for the time of a frame, and tests that compare pixels, simulate a gamepad, and check that forms load no GPU driver.

## Not goals

- 3D: vertices, depth and pipelines of the app. That would be a milestone of its own.
- Vulkan. Every Windows that Lunette supports has Direct3D 12. This replaces the fallback in DESIGN.md.
- Compiling shaders at run time.
- Sound (milestone 5).

It would be a failure if a form without a canvas became slower or larger in memory, or if a script could crash the GPU driver or keep the mouse for good.

## Constraints

- What the prototype found, see DESIGN.md, "Canvas": a child window, one device until the app ends, keys and focus from our own window procedure. SDL only for the GPU and gamepads.
- Costs that were accepted: about 100 MB with a canvas, about 60 MB after it is closed, and a program of 3 to 4 MB instead of 0.7 MB.
- The rules of AGENTS.md: modules never see Lua, damaged input is tested, all three builds pass.
- Building Lunette must not need `dxc`: our own shaders are in the repository, compiled, next to their source.

## Approaches

| | For | Against |
| --- | --- | --- |
| **Effects on 2D (chosen)** | Simple to use, hard to get wrong | No 3D |
| Everything, with 3D | No limits | Far more to design, check and document |

The user chose the first.

## Left to the builder

Names and exact parameters, how text gets to the GPU, how batches are formed, limits for sizes and counts, which parts of SDL are left out of the build, and the game.

It is built in stages. Each is tested and pushed to `main`.
