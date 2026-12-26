# Widgets on the desktop: design

The user asked for a demo like Rainmeter. Lunette lacks four things for that, and each is useful to other apps too.

## 1. Windows without a frame

New fields of `WindowOptions`:

| Field | Meaning |
|---|---|
| `frame?: boolean` | `false`: no title bar and no border. Where nothing can be clicked, the window is moved by dragging it |
| `x?`, `y?: integer` | The left top corner, in pixels as `system.monitors` tells them. A place on no monitor is moved to the nearest one |
| `layer?: string` | `normal`, `top` (above others) or `desktop` (behind all others; stays visible when Windows shows the desktop) |
| `taskbar?: boolean` | Whether the taskbar and Alt+Tab show it. `true`, except for `desktop` |
| `click_through?: boolean` | The mouse goes to what is behind it |
| `background?: string` | `#rrggbbaa` lets the desktop through. Decides whether texts are light or dark. Ignored in a contrast theme |
| `radius?: number` | Round corners, without a frame |
| `on_move?: function` | Gets x and y after the user has moved it |

Methods: `Window:place()` gives `{ x, y, width, height }` in pixels, `Window:move(x, y)`, `Window:set_layer(layer)`,
`Window:set_click_through(on)`.

A window for the desktop doesn't take the keyboard when it opens.

## 2. Controls that show numbers

`ui.label` gets `size`, `color` and `align`. `ui.progress` gets `color`. New:

- `ui.graph`: the last values as a line, or with `bars` as bars. `Control:push(value)`, `Control:set_values(values)`.
- `ui.ring`: a value from 0 to 1 as an arc, with a text in it.
- `Control:set_color(color?)`.

They're drawn by Direct2D on the CPU, as all forms. A canvas isn't an option: it isn't transparent and takes 100 MB for the
driver of the GPU.

## 3. Readings

- `system.meter()` gives a `Meter`; `Meter:read()` gives the load of the processors (all and each), memory, and the bytes
  per second of disks and network since the last `read`. An object, so that two parts of an app don't disturb each other.
- `fs.drives()`: letter, name, size and free space.
- `time.date(seconds?)`: the local date and time, with names in the language of the user.

Measured in a container: all of `Meter` works there, so it needs no broker, and a capability would protect nothing. The
size of a drive is refused there. So `fs.drives` is run by the broker and has a capability of its own, `fs.drives`.

## 4. The demo: `examples/widgets`

One app. Each file in `widgets/` is one widget and returns a table: `title`, `width`, `build()` for the controls, and
`update(reading)`. `main.lua` opens a window for each, reads the meter once a second for all of them, keeps places and
settings in `data`, and gives each a menu: which widgets there are, layer, click-through, quit. The clock can't be made
click-through, so the menu can always be reached.

## Not part of it

Skins of Rainmeter itself, an icon in the notification area, starting with Windows, weather, media players.

## Order

1. Time, meter and drives, with tests. 2. Labels, graph, ring. 3. Windows. 4. The demo, looked at and measured, also in a
container. 5. Docs, all suites.
