# Guide

How to write an app for Lunette. [reference.md](reference.md) lists every function, and [examples](../examples) has whole apps. The tests check all code on this page.

- [The first app](#the-first-app)
- [app.toml](#apptoml)
- [Lua in Lunette](#lua-in-lunette)
- [Tasks](#tasks)
- [Errors](#errors)
- [Objects](#objects)
- [Windows](#windows)
- [Drawing](#drawing)
- [Sound](#sound)
- [Files, the web and other programs](#files-the-web-and-other-programs)
- [Limits](#limits)
- [Apps of others](#apps-of-others)
- [Help in the editor](#help-in-the-editor)
- [Examples](#examples)

## The first app

An app is a folder with two files. `app.toml` has its name and what it may do:

```toml
name = "first"

[capabilities]
"clipboard.write" = true
"fs.read" = ["documents"]
"net.http" = ["api.example.com"]
```

`main.lua` is what runs:

```lua
local count = 0
local label = ui.label { text = "Not yet", size = 24 }

ui.window({ title = "First" }, {
    label,
    ui.button { text = "Click", default = true, on_click = function()
        count = count + 1
        label:set_text(("%d times"):format(count))
    end },
})
```

```powershell
lunette check first         # finds misspelled names, without running it
lunette run first
lunette run first a "b c"   # main.lua gets both as `...`
```

`print` writes to standard output, and `log.info`, `log.warn` and `log.error` to standard error. Errors go there as well, with the file and the line. The exit code is 1 if any task has failed, otherwise 0.

An app ends when `main.lua` and all other tasks have ended and no window is open. A window needs no loop that keeps it alive.

## app.toml

`name` consists of small letters, digits, `-` and `_`. `[capabilities]` lists what the app may do; [the reference](reference.md#capabilities) has all of them. Most are `true`. Some take a list, such as folders, hosts or programs, and then `true` means all.

- A function without its capability raises an error that names what is missing.
- Something that is not in a list, such as another host, gives `nil` and an error with the code `denied`.
- A capability that does not exist stops the app before it starts.

Some things need no capability: windows, drawing, reading what is in the folder of the app (`app/...`), and files of its own in `data/...`. The same is true for a file that the user picks in a dialog, until the app ends.

## Lua in Lunette

It is Lua 5.5 with `string`, `table`, `math`, `utf8`, `coroutine` and the basic functions. What reaches out of the app is missing, and Lunette has something else for it:

| Not there | Instead |
| --- | --- |
| `io.open`, `io.lines` | `fs.read`, `fs.write`, `fs.append` |
| `io.write`, `io.stderr` | `print`, `log.warn` |
| `os.time`, `os.clock`, `os.date` | `time.unix`, `time.now`, `time.date` |
| `os.execute`, `io.popen` | `process.run` |
| `os.remove`, `os.rename` | `fs.remove`, `fs.move` |
| `os.getenv("USERPROFILE")` | `fs.path("home")` |
| `os.exit` | let the tasks end, and close the windows |
| `package`, `dofile`, `loadfile` | `require` |
| `debug` | nothing |

`load` takes only text, no compiled code.

**`require "parts.list"`** runs `parts/list.lua` in the folder of the app once, and gives what it returned. Only files of the app can be found. While the file runs, it cannot wait, but it can start a task that does.

**New in Lua 5.5**, if you know an older one:

- The variable of a `for` loop cannot be changed.
- `global` declares global variables. After one such declaration, every other name has to be declared too. `lunette check` looks for wrong names in all files without that.
- `function(...args)` gives the extra arguments a name: `args[1]`, `args.n`.
- `table.create(1000)` makes a table with room for so many items.
- `local x <const>` cannot be changed, and `local x <close>` is closed at the end of its block. Both are from Lua 5.4.

Texts are UTF-8, so `#text` counts bytes and `utf8.len(text)` characters. `text:upper()` changes only the letters A to Z.

## Tasks

All code runs in tasks, which take turns. A function that waits, such as `time.sleep`, `net.fetch` or `ui.ask`, stops only its own task. The reference says "Waits." for these. Functions such as `on_click` run in a task of their own each time, so they can wait too, and windows stay usable.

```lua
local bar = ui.progress { label = "Working" }
local window = assert(ui.window({ title = "Tasks" }, { bar }))

local work = async.start(function(steps)
    for i = 1, steps do
        time.sleep(0.05)
        bar:set_value(i / steps)
    end
    return "done"
end, 40)

print(work:wait()) -- Waits for the task, and gives what it returned
window:close()
```

Two things run at the same time by starting a task for each:

```lua
local first = async.start(function() time.sleep(1) return 1 end)
local second = async.start(function() time.sleep(1) return 2 end)
print(first:wait() + second:wait()) -- After one second, not two
```

`close` ends a task where it waits, and what it waits for: a download stops, a program ends, a dialog disappears. With `<close>` that is a time limit for anything:

```lua
local function limit(seconds, run)
    local task = async.start(run)
    local timer <close> = async.start(function()
        time.sleep(seconds)
        task:close()
    end)
    return task:wait() -- Raises an error if the timer was first
end

print(pcall(limit, 0.5, function() time.sleep(10) end))
```

What to keep in mind:

- Only one task runs at a time, and others get their turn only where it waits. So nothing changes between two lines that do not wait. After a wait, look again: the window may be closed, the row gone.
- A long calculation holds up everything, also the windows. `time.sleep(0)` in it lets the others have their turn. After 2 seconds without waiting, the task is stopped, and `pcall` does not help against that.
- Waiting does not work inside of `table.sort`, `string.gsub`, a finalizer (`__gc`), or a file while `require` runs it.
- A task goes on when nobody keeps it, and keeps the app running, also after the last window has closed. Close it when the window closes, or let it look at `window:is_open()`:

```lua
local clock = ui.label { text = "", size = 40 }
local window = assert(ui.window({ title = "Clock" }, { clock }))
while window:is_open() do
    clock:set_text(time.date().short_time)
    time.sleep(1 - time.unix() % 1) -- Until the next full second
end
```

## Errors

There are two kinds:

- **A mistake in the script raises an error**: a wrong type, an argument too many, a value that is out of range, a field that does not exist, an object that is closed, a capability that is missing.
- **What can go wrong outside gives `nil` and an error**: no file, no network, a full disk. The reference says "or `nil` and an error" for these.

```lua
local text, problem = fs.read("data/list.json")
if text then
    print(#text)
elseif problem.code == "not_found" then
    print("This is the first start")
else
    print(problem) -- open: Access is denied (denied)
end

local info = assert(fs.info("app/main.lua")) -- If there is nothing to be done about it
print(info.size)
```

The error is a table with `code` for the script, `message` for people, `op` for what was tried, and `os`, the number from Windows or 0. These codes are used in many places:

| `code` | |
| --- | --- |
| `not_found` | There is no such file, program, host or device |
| `denied` | app.toml does not list it, or Windows refuses |
| `exists` | There is something with this name already |
| `busy` | Somebody else uses it |
| `closed` | The other side has gone, or the device was pulled out |
| `timeout` | It took too long |
| `cancelled` | It was stopped |
| `invalid` | A path, a file or an answer that is not as it must be |
| `too_large` | More than fits, see [Limits](#limits) |
| `full`, `not_empty` | The disk, the folder |
| `no_memory` | A [limit](#limits) of the app, or Windows has no more |
| `unavailable`, `not_supported` | This PC does not have it |
| `failed` | Anything else: see `message` and `os` |

An error that nobody catches ends its task and goes to the log. If it was in `main.lua`, the app ends. Otherwise the rest goes on.

## Objects

What a function creates, such as a window, a buffer, a sound or a connection, is an object with methods. All have `close()`, which may be called twice. Afterwards, using it raises an error.

`local x <close>` closes it at the end of the block, also after an error. For what holds something outside, such as a port, that is better than to wait for the garbage collector:

```lua
local pixels <close> = assert(buffer.new("u8", 4 * 64 * 64))
pixels:fill(255)
print(pixels:count(), pixels:get(1))
```

A window and a playing sound go on when nobody keeps them.

A `buffer` is memory for many numbers of one kind. Pictures and sounds take it as it is, so a script fills it and nothing is copied through tables.

## Windows

Controls are made by functions that take a table of options, and are put into a window, a column or a row. A window puts its controls below each other.

```lua
local window
local name = ui.input { label = "Name", hint = "Your name", grow = true }
local greeting = ui.label { text = "", style = "title" }

local function greet()
    greeting:set_text(name:text() == "" and "" or "Hello, " .. name:text())
end

window = assert(ui.window({
    title = "Greeting", width = 420,
    menus = { { text = "File", items = { { text = "Close", key = "Ctrl+W", on_click = function() window:close() end } } } },
}, {
    ui.row { name, ui.button { text = "Greet", default = true, on_click = greet } },
    greeting,
}))
name:focus()
```

- **Size.** Without `width` and `height`, a window is as large as its controls need. In a row, `grow` shares the width that is left, in a column the height. `ui.space()` takes up what is left.
- **Order of definition.** A function in the options can only use local variables that were declared before, so write `local window` first and set it later.
- **Changing something from the script** does not call `on_change`.
- **Colors and fonts** follow Windows, also its accent color, and hover and switches move as far as Windows allows it. Choose a `color` only for what has a meaning.
- **Icons** are SVG files, for buttons and on their own. In the file, write `currentColor` instead of a color, and the icon fits to light, dark and disabled by itself:

```lua
local save = assert(ui.load_icon("app/save.svg")) -- A file next to main.lua
local rain = assert(ui.load_icon("app/rain.svg"))
ui.window({ title = "Icons" }, {
    ui.row { ui.icon { icon = rain, size = 32, label = "Rain" }, ui.label { text = "12°" } },
    ui.button { text = "Save", icon = save },
})
```

- **Closing.** With `on_close` the window stays open until the script calls `window:close()`. That is the place to ask whether to save:

```lua
local window
local editor = ui.editor { height = 200, grow = true }
local function close()
    if editor:text() ~= "" then
        local answer = ui.ask({ text = "Throw the text away?", buttons = { "Yes", "No" } }, window)
        if answer ~= 1 then return end -- nil: the question was closed
    end
    window:close()
end
window = assert(ui.window({ title = "Text", on_close = close }, { editor }))
```

**Dialogs** for files give paths that may be read and written right away. In a new file, the user has not chosen an ending if they typed none: the first of `types` is added.

```lua
local window = assert(ui.window({ title = "Copy" }, { ui.label { text = "Copies a text file" } }))
local files = assert(ui.open_files({ types = { { name = "Text", patterns = { "*.txt" } } } }, window))
if files[1] then
    local text = assert(fs.read(files[1]))
    local path = ui.save_file({ name = "copy.txt" }, window)
    if path then assert(fs.write(path, text)) end
end
window:close()
```

**On the desktop.** `frame = false`, `layer = "desktop"` or `"top"`, `background` and `radius` make widgets. See `examples/widgets` and `examples/focus`.

**Floating above others.** With `material = "frost"` a window without a frame lets a little of what is behind it through, blurred. Content for reading goes into a group with `material = "pastel"`, which is opaque. A button with only an icon has a `label`, and `on` for something that is on or off:

```lua
local pin
pin = ui.button { label = "Keep", icon = assert(ui.load_icon("app/save.svg")), on = false, on_click = function()
    pin:set_on(not pin:is_on())
end }
ui.window({ title = "Note", frame = false, material = "frost", width = 260, padding = 0 }, {
    ui.row({ ui.label { text = "Note", style = "strong", grow = true }, pin }, { padding = 12 }),
    ui.column({ ui.editor { label = "Text" } }, { padding = 12, material = "pastel" }),
})
```

## Drawing

`ui.canvas` is an area that a script draws with the graphics card. `on_frame` gets a `Painter` and the seconds since the last frame.

```lua
local x, speed = 0, 240
local canvas = ui.canvas {
    label = "A ball", width = 480, height = 270, grow = true, background = "#101418",
    on_frame = function(g, dt)
        local width, height = table.unpack(g:size())
        x = x + speed * dt
        if x > width then x = 0 end
        g:circle(x, height / 2, 20, "#5cb8ff")
        g:text("Space turns it around", 12, 12, "#ffffff80", { size = 14 })
    end,
    on_key = function(key, down)
        if key == "Space" and down then speed = -speed end
        if x < 0 then x = 0 end
    end,
}
ui.window({ title = "Ball", padding = 0 }, { canvas })
canvas:focus()
```

- Move things by `dt` and not by frames, since screens differ.
- `animated = false` draws only after `canvas:redraw()`. That is right for everything that is no game, and costs nothing while it rests. If something moves for a moment, call `canvas:redraw()` in `on_frame` until it has arrived; `system.info().has_animations` says whether the user wants that.
- `push` and `pop` go around `move`, `rotate`, `scale`, `alpha`, `clip` and `shader`.
- A canvas costs about 100 MB, because the driver of the graphics card is loaded. For values that change, `ui.graph` and `ui.ring` are enough.
- After an update of the driver, pictures and shaders are empty. `picture:is_lost()` says so, and then the script creates them again.

Pixels that a script computes go through a buffer into a picture. Creating it waits, so it happens before the first frame needs it:

```lua
local SIZE = 64
local pixels = assert(buffer.new("u8", SIZE * SIZE * 4))
for i = 0, SIZE * SIZE - 1 do
    local x, y = i % SIZE, i // SIZE
    pixels:set(i * 4 + 1, x * 4)
    pixels:set(i * 4 + 2, y * 4)
    pixels:set(i * 4 + 3, (x ~ y) * 4)
    pixels:set(i * 4 + 4, 255)
end
local picture = assert(gpu.picture(SIZE, SIZE, false)) -- false: sharp when it is larger
assert(picture:write(pixels))
ui.window({ title = "Picture" }, {
    ui.canvas { width = 320, height = 320, animated = false,
        on_frame = function(g) g:picture(picture, 0, 0, 320, 320) end },
})
```

### Boxes in a canvas

`g:layout` finds the places of boxes, texts and pictures by itself, for menus of games and lists that look as you like. A box is a table: its fields say how it looks, and its list holds the boxes in it.

```lua
local goods, chosen, canvas = { "Bread", "Lantern", "Old map" }, 1, nil
local function row(i, name)
    return {
        id = name, width = "grow", padding = 8, radius = 6,
        background = i == chosen and "#3a3350" or nil, hover = "#443b5e",
        on_click = function()
            chosen = i
            canvas:redraw()
        end,
        { text = name },
    }
end
canvas = ui.canvas {
    label = "A shop", width = 480, height = 270, grow = true, animated = false, background = "#1c1826",
    on_frame = function(g)
        local list = { width = 160, scroll = true, gap = 4 }
        for i, name in ipairs(goods) do list[i] = row(i, name) end
        local places = g:layout {
            row = true, padding = 16, gap = 16, color = "#eee8ff",
            list,
            { id = "details", width = "grow", height = "grow", padding = 16, border = "#443b5e", radius = 6,
                { text = goods[chosen], size = 24, bold = true } },
        }
        local place = places.details
        g:circle(place.x + place.width - 30, place.y + 30, 10, "#fbf236")
    end,
}
ui.window({ title = "Shop", padding = 0 }, { canvas })
```

- **Sizes.** `width` and `height` are a number, `"grow"` for what the others leave, or `"fit"` for as much as is needed, which is the usual. The outermost box and those that scroll grow. `min_width`, `max_width`, `min_height` and `max_height` limit both.
- **Order.** Boxes are below each other, or with `row = true` beside each other. `padding` is around them, `gap` between them. `align` (`left`, `center`, `right`) and `valign` (`top`, `middle`, `bottom`) say where they lie if there is room left.
- **Each frame is new.** Nothing has to be updated: the next frame shows what the tables say then. A box that repeats is a function that returns it, as `row` here.
- **The mouse.** `hover` is another background, `scroll = true` lets the wheel move what is higher than the box, and `on_click` runs after a click. All three work with `animated = false`, too. Such a click does not come to `on_button` of the canvas.
- **`id`.** A box that is scrolled is found in the next frame by its place in the tables, or by its `id` if others can come before it. `layout` gives the places of all boxes with an `id`, to draw something there, or to find what was dragged where: see [board](../examples/board).
- **Parts.** `g:layout(box, x, y, width, height)` uses a part of the canvas, and there can be several in a frame.

A canvas has no text input, and its boxes cannot be reached with the keyboard or read by a screen reader. Forms do all of that: use the controls of `ui` wherever they are enough, also around a canvas.

## Sound

`audio.load` reads a file, `audio.sound` takes samples from a buffer. `play` needs the capability `audio.play`, and gives a `Voice` to change what is heard.

```lua
local RATE = 48000
local samples = assert(buffer.new("f32", RATE // 2))
for i = 1, samples:count() do
    samples:set(i, math.sin(i / RATE * 440 * 2 * math.pi) * 0.3 * (1 - i / samples:count()))
end
local sound = assert(audio.sound(samples, { rate = RATE }))
local voice = assert(sound:play { volume = 0.8, speed = 1.5 }) -- Faster is also higher
voice:wait() -- An app without a window would end before the sound does
```

For sound that never repeats, `audio.stream` takes buffers one after the other, and `write` waits while there is no room. So the beat is exact even if a turn of a task takes longer. `examples/beats` does this.

## Files, the web and other programs

Paths have `/` between their parts and begin with a drive or a name:

| | |
| --- | --- |
| `data/...` | Files of the app, always allowed. In `%LOCALAPPDATA%\Lunette\<name>` |
| `app/...` | The folder of the app, only to read |
| `documents`, `downloads`, `desktop`, `music`, `pictures`, `videos`, `home`, `temp` | Those of the user, if app.toml lists them |
| `C:/...`, `//server/...` | As well |

There is no current folder, and `..` is refused. `fs.write` replaces a file at once, so there is never half of it. Settings are a table in a file:

```lua
local settings = { volume = 0.5, recent = {} }
for key, value in pairs(json.parse(fs.read("data/settings.json") or "{}") or {}) do settings[key] = value end
settings.volume = 0.7
assert(fs.write("data/settings.json", json.write(settings)))
```

`net.fetch` gives any answer of the server, also a 404. Look at `ok`:

```lua
local function get(url)
    local response, problem = net.fetch(url, { headers = { Accept = "application/json" }, timeout = 10 })
    if not response then return nil, problem.message end
    if not response.ok then return nil, "status " .. response.status end
    return json.parse(response.body)
end

local answer, problem = get("https://api.example.com/items?limit=5")
print(answer and #answer or problem)
```

`process.run` waits for a program and gives its output. Each argument arrives as it is, without quotes. `cmd` and `powershell` can do everything, so list the program itself if you can.

```lua
local function branch(folder)
    local result, problem = process.run("git", { "branch", "--show-current" }, { folder = folder, timeout = 5 })
    if not result then return nil, problem.message end
    return result.code == 0 and result.output:match("%S+") or nil, result.errors
end
print(pcall(branch, "C:/"))
```

`pipe`, `serial` and `hid` work alike: open it, one task reads, others write, and `close` ends both.

## Limits

| | |
| --- | --- |
| A turn of a task, without waiting | 2 seconds, then the task is stopped. After 10 the process ends |
| Memory of Lua | 256 MB |
| Buffers, sounds, pictures and other objects | 512 MB together |
| A file, an answer of a server, the output of a program | 64 MB |
| A line from a pipe or port | 4 MB |
| An editor | 100,000 characters |
| A `layout` of a canvas | 2,000 boxes and 8,000 lines of text |
| All Lua files of an app | 16 MB |
| An icon | 1 MB, and it must not take long to draw |

A turn that is stopped cannot catch that with `pcall`, or an endless loop would go on forever.

## Apps of others

`lunette run` is for apps that you trust: its checks keep an app from doing something by mistake. For all others there is a container of Windows:

```powershell
lunette install some-app          # shows what it may do, asks, and copies it
lunette start some-app
lunette run --isolated some-app   # the same without installing
```

An app cannot tell the difference, except that `data` is another folder and that calls that go outside take a little longer. If you write an app for others, run it with `--isolated` once, and list as little as possible: people see the list before they install it.

## Help in the editor

[types.lua](types.lua) describes everything for the [Lua language server](https://luals.github.io), which has extensions for most editors. Put this into `.luarc.json` in the folder of your app, with the path to your copy:

```json
{
    "runtime.version": "Lua 5.4",
    "runtime.builtin": { "io": "disable", "os": "disable", "package": "disable", "debug": "disable" },
    "workspace.library": ["D:/repo/lunette/docs/types.lua"]
}
```

`lunette doc types` writes the file for the version that you have.

## Examples

| | Shows |
| --- | --- |
| [hello](../examples/hello) | Arguments, `require` |
| [settings](../examples/settings) | Tabs, tables, menus, keeping settings, asking before closing |
| [notes](../examples/notes) | An editor, file dialogs and shortcuts, without any capability |
| [processes](../examples/processes) | A table that is always up to date, a filter, a question before something is lost |
| [weather](../examples/weather) | The web, JSON, choosing between results |
| [pc](../examples/pc) | Monitors, drives, power, devices, the clipboard |
| [focus](../examples/focus) | A small window above all others, icons, a task that is stopped, notifications |
| [navidrome](../examples/navidrome) | A player for a music server: signing in, music that is loaded ahead, photos in a form, buttons with only an icon, a window of frost with two sizes |
| [widgets](../examples/widgets) | Windows on the desktop, menus, one file for each part |
| [pixels](../examples/pixels) | Drawing with the mouse, buffers and pictures, writing a PNG file |
| [merchant](../examples/merchant) | `layout`: a menu as in a game, with pictures, bars, a list that scrolls, and buttons |
| [board](../examples/board) | `layout` again: cards that are dragged with the mouse and fly to their place, next to an input of a form. `spring.lua` is for your own apps, too |
| [beats](../examples/beats) | Sound that a script mixes, in time with what is drawn |
| [synth](../examples/synth) | Sounds from samples, recording |
| [comets](../examples/comets) | A game, gamepads |
| [water](../examples/water) | A shader |
| [wmstack](../examples/wmstack) | Another program over a named pipe |
