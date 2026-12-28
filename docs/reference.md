# Reference

Every function that apps can use. [guide.md](guide.md) explains how they work together, and what there is of Lua itself. Written by `lunette doc reference`.

- `volume?: number` can be left out. `string[]` is a list, and `string{}` a table with texts as keys. `number|string` takes both.
- **Or `nil` and an error**: the error is a table with `code`, `message`, `op` and `os`. See [Errors](guide.md#errors).
- **Waits**: other tasks run meanwhile. Works only inside of a task: not in `table.sort`, `string.gsub`, a finalizer, or a file while `require` runs it. See [Tasks](guide.md#tasks).
- **Needs**: a capability that app.toml has to list.
- Every object also has `close()` and works with `<close>`.

- [Capabilities](#capabilities)
- [`async`](#async): Tasks, which take turns.
- [`audio`](#audio): Plays sounds and music, plays what scripts make, and records.
- [`buffer`](#buffer): Memory outside of Lua, for pixels, samples and vertices.
- [`clipboard`](#clipboard): What the user has copied.
- [`fs`](#fs): Files and folders.
- [`gamepad`](#gamepad): Gamepads.
- [`gpu`](#gpu): Pictures, and what the function `on_frame` of a canvas draws with, see `ui.canvas`.
- [`hid`](#hid): Talks to HID devices, such as controllers, buttons, displays and sensors.
- [`json`](#json): The text format of web services and of many programs.
- [`log`](#log): Messages for the developer, on standard error.
- [`net`](#net): The web.
- [`notification`](#notification): Messages that appear in the corner of the screen and stay in the notification center.
- [`pipe`](#pipe): Talks to other programs on this PC, such as WMStack, brim and termica.
- [`power`](#power): Battery, sleep and shutting down.
- [`process`](#process): Other programs.
- [`serial`](#serial): Talks to devices at serial ports, also those that come with USB or Bluetooth.
- [`system`](#system): The PC and how it is set up.
- [`time`](#time): Waiting and measuring.
- [`ui`](#ui): Windows with controls.

## Capabilities

What app.toml can list below `[capabilities]`. Everything else needs none.

| Capability | Value | For |
| --- | --- | --- |
| `audio.play` | `true` | `audio.stream`, `Sound:play` |
| `audio.record` | `true` | `audio.record` |
| `clipboard.read` | `true` | `clipboard.read` |
| `clipboard.write` | `true` | `clipboard.write` |
| `fs.read` | a list of folders whose files the app may read, or `true` for all | see [`fs`](#fs) |
| `fs.write` | a list of folders whose files the app may write, move and delete, or `true` for all | see [`fs`](#fs) |
| `fs.drives` | `true` | `fs.drives` |
| `gpu.shaders` | `true` | `gpu.load_shader` |
| `hid.open` | a list of ids of devices, such as `046d:c52b`, or `true` for all | see [`hid`](#hid) |
| `net.http` | a list of hosts, such as `api.example.com`, `*.example.com` for all below it, `example.com:8443`, or `http://localhost:8080` for one without encryption, or `true` for all | see [`net`](#net) |
| `notification.show` | `true` | `notification.show` |
| `pipe.connect` | a list of names of pipes, such as `wmstack`, or `termica-*` for all that begin like this, or `true` for all | see [`pipe`](#pipe) |
| `power.keep_awake` | `true` | `power.keep_awake` |
| `power.control` | `true` | `power.lock`, `power.sleep`, `power.sign_out`, `power.restart`, `power.shut_down` |
| `process.run` | a list of programs, by a name such as `git` that is found in the folders of PATH, or by a full path, or `true` for all | see [`process`](#process) |
| `process.open` | `true` | `process.open` |
| `process.list` | `true` | `process.list` |
| `process.stop` | `true` | `process.stop` |
| `serial.open` | a list of names of ports, such as `COM3`, or `true` for all | see [`serial`](#serial) |

## async

Tasks, which take turns. While one waits, others run.

### `async.start(run: function, ...: any)` → `Task`

Runs a function as a task of its own, from the next turn on, with these arguments. It goes on also if nobody keeps the task. `close()` ends it where it waits.

### `Task:wait()` → `any?`

Gives what its function returned. Raises its error if it failed, or an error if it was closed. Waits.

## audio

Plays sounds and music, plays what scripts make, and records.

### `audio.load(path: string, options?: LoadOptions)` → `Sound`, or `nil` and an error

Reads a WAV, MP3, AAC, FLAC or WMA file of at most 64 MB. It needs `fs.read` for files outside of the app. Waits.

### `audio.sound(samples: Buffer, options?: SampleFormat)` → `Sound`, or `nil` and an error

Makes a sound of samples from -1 to 1 in a buffer of f32, or of whole numbers in one of i16. With several channels they take turns: left, right, left, right.

### `audio.stream(options?: StreamOptions)` → `Stream`, or `nil` and an error

Plays samples that a script makes while they are heard. Needs `audio.play`.

### `audio.record(options?: SampleFormat)` → `Recording`, or `nil` and an error

Records with the microphone that is chosen in Windows. What nobody reads within 10 seconds is lost. Waits. Needs `audio.record`.

### `audio.wav(samples: Buffer, options?: SampleFormat)` → `string`, or `nil` and an error

Makes the content of a WAV file, which `fs.write` can save. Waits.

### `audio.set_volume(volume: number)`

Sets how loud all sounds of this app are together, from 0 to 1.

### `Sound:play(options?: PlayOptions)` → `Voice`, or `nil` and an error

Plays it once more, also while it plays already. At most 64 sounds play at once, 8 of them loaded with `stream`. It goes on when nobody keeps the voice. Needs `audio.play`.

### `Sound:seconds()` → `number`

Says how long it is.

### `Voice:set_volume(volume: number, seconds?: number)`

Changes how loud it is, from 0 to 4, slowly if `seconds` says so. 1 leaves it as it is.

### `Voice:set_pan(pan: number)`

Moves it from -1, left, to 1, right.

### `Voice:set_speed(speed: number)`

Plays it faster and higher, or slower and lower: from 0.05 to 16.

### `Voice:pause()`

Holds it where it is.

### `Voice:resume()`

Goes on after `pause`.

### `Voice:stop(seconds?: number)`

Ends it, slowly if `seconds` says so.

### `Voice:wait()`

Waits until it has ended. Waits.

### `Voice:is_playing()` → `boolean`

Says whether it can be heard: false when it has ended, was stopped, or pauses.

### `Voice:position()` → `number?`

Says how many seconds of the sound have been played, also those of earlier rounds. nil when it has ended.

### `Voice:gaps()` → `integer`

Says how often a stream had nothing to play, because the script was too slow.

### `Stream:write(samples: Buffer)` → `true`, or `nil` and an error

Adds samples, as for `audio.sound`, and waits while there is no room for them. It begins to play when it is half full. Waits.

### `Stream:finish()` → `true`, or `nil` and an error

Waits until all has been played, and ends. `close` ends at once. Waits.

### `Stream:voice()` → `Voice`, or `nil` and an error

Gives its voice, for volume, pan and speed.

### `Recording:read(count: integer)` → `Buffer`, or `nil` and an error

Waits for so many samples and gives them in a buffer of f32. Waits.

### `Recording:lost()` → `integer`

Says how many samples were lost, because nobody read them in time.

### LoadOptions

With `stream` it is decoded while it plays, which is right for music: a minute needs 1 MB instead of 23.

- `stream?: boolean`

### PlayOptions

As the functions of `Voice` say. With `loop` it starts again at its end.

- `volume?: number`
- `pan?: number`
- `speed?: number`
- `loop?: boolean`

### SampleFormat

Samples for each second and channel, 48000 without it, and how many channels there are, 1 without it.

- `rate?: integer`
- `channels?: integer`

### StreamOptions

As in `SampleFormat`. `seconds` is how much is kept ahead, 0.25 without it: more survives longer turns, less is heard sooner.

- `rate?: integer`
- `channels?: integer`
- `seconds?: number`

## buffer

Memory outside of Lua, for pixels, samples and vertices.

### `buffer.new(kind: string, count: integer)` → `Buffer`, or `nil` and an error

Creates numbers that are all 0. The kind is u8, i16, i32, f32 or f64.

### `Buffer:count()` → `integer`

Says how many numbers it holds.

### `Buffer:get(index: integer)` → `number`

Reads a number. The first has index 1.

### `Buffer:set(index: integer, value: number)`

Writes a number. Integers are rounded toward zero, and must fit.

### `Buffer:fill(value: number)`

Writes the same number everywhere.

### `Buffer:copy(from: Buffer, at?: integer)`

Writes all numbers of another buffer of the same kind, starting at an index.

### `Buffer:bytes()` → `string`

Copies the memory of the buffer into a string.

## clipboard

What the user has copied.

### `clipboard.read()` → `string?`, or `nil` and an error

Gives the text in the clipboard, or `nil` if there is something else in it. Waits. Needs `clipboard.read`.

### `clipboard.write(text: string)` → `true`, or `nil` and an error

Puts text into the clipboard. Waits. Needs `clipboard.write`.

## fs

Files and folders. A path starts with a drive such as `C:/`, a server, or one of these names: `data` for files of the app itself, `app` for the folder of the app, `temp`, `home`, `desktop`, `documents`, `downloads`, `music`, `pictures`, `videos`. An app may always use `data`, and read `app`. What the user picks in a dialog of `ui` may be read and written as well, until the app ends.

`fs.read` in app.toml is a list of folders whose files the app may read, or `true` for all.

`fs.write` in app.toml is a list of folders whose files the app may write, move and delete, or `true` for all.

### `fs.read(path: string)` → `string`, or `nil` and an error

Reads a whole file, up to 64 MB. `fs.read` in app.toml has to list its folder. Waits.

### `fs.write(path: string, text: string)` → `true`, or `nil` and an error

Writes a whole file. It takes the place of an old one at once, so nobody ever sees half of it. `fs.write` in app.toml has to list its folder. Waits.

### `fs.append(path: string, text: string)` → `true`, or `nil` and an error

Writes at the end of a file, and creates it if there is none. Needs `fs.write`. Waits.

### `fs.list(folder: string)` → `FileInfo[]`, or `nil` and an error

Says what is in a folder, sorted by name. Needs `fs.read`. Waits.

### `fs.info(path: string)` → `FileInfo`, or `nil` and an error

Tells about a file or folder. Without one, the error has the code `not_found`. Needs `fs.read`. Waits.

### `fs.create_folder(path: string)` → `true`, or `nil` and an error

Creates a folder and those above it. It is no error if there is one already. Needs `fs.write`. Waits.

### `fs.remove(path: string)` → `true`, or `nil` and an error

Deletes a file, a link or an empty folder for good, not into the recycle bin. Needs `fs.write`. Waits.

### `fs.move(from: string, to: string)` → `true`, or `nil` and an error

Moves or renames a file or folder. It is an error if there is something already. Needs `fs.write` for both. Waits.

### `fs.copy(from: string, to: string)` → `true`, or `nil` and an error

Copies a file. It is an error if there is something already. Needs `fs.read` and `fs.write`. Waits.

### `fs.drives()` → `Drive[]`, or `nil` and an error

Says which drives there are and how full they are. Not those without a disk in them. Waits. Needs `fs.drives`.

### `fs.path(path: string)` → `string`, or `nil` and an error

Gives the full path of Windows for `documents/notes.txt`, for other programs.

### FileInfo

A file or folder. `modified` is in seconds since 1970, as `time.unix`.

- `name: string`
- `size: integer`
- `modified: number`
- `is_folder: boolean`
- `is_link: boolean`

### Drive

`path` is such as `C:/`. `free` is what this user can still fill, in bytes. `is_fixed` is true for those that are built in.

- `path: string`
- `name: string`
- `size: integer`
- `free: integer`
- `is_fixed: boolean`

## gamepad

Gamepads. All calls in one turn of a task see the same moment, so read them where a frame is drawn. Nothing is pressed while no window of the app has the keyboard, and on a gamepad that is gone.

### `gamepad.connected()` → `integer[]`

The numbers of all gamepads. Each keeps its number until it is disconnected. The first call starts to look for them, so they appear up to a second later.

### `gamepad.name(id: integer)` → `string?`

nil when it is gone.

### `gamepad.is_down(id: integer, button: string)` → `boolean`

`button` is `south`, `east`, `west` or `north`, by its place, `up`, `down`, `left` or `right`, `start`, `back`, `guide`, `left_shoulder`, `right_shoulder`, `left_stick` or `right_stick`.

### `gamepad.axis(id: integer, axis: string)` → `number`

`left_x`, `left_y`, `right_x` and `right_y` go from -1 to 1, to the right and down, and are 0 near the middle. `left_trigger` and `right_trigger` go from 0 to 1.

### `gamepad.rumble(id: integer, low: number, high: number, seconds: number)` → `boolean`

Shakes it with the slow and the fast motor, each from 0 to 1, for at most 10 seconds. Another call replaces the one before. false if it cannot.

## gpu

Pictures, and what the function `on_frame` of a canvas draws with, see `ui.canvas`. Sizes are in units of 1/96 inch, colors like `"#1e90ff"`, or `"#1e90ff80"` to let half through.

### `gpu.load_picture(path: string, smooth?: boolean)` → `Picture`, or `nil` and an error

Reads a PNG or JPEG file. Paths and the capability `fs.read` are as in `fs`. A picture that is drawn larger is smooth, unless `smooth` is false, for pixel art. Waits.

### `gpu.picture(width: integer, height: integer, smooth?: boolean)` → `Picture`, or `nil` and an error

Creates an empty picture, to `write` into. Waits.

### `Picture:size()` → `number[]`

Gives its width and height in pixels.

### `Picture:write(from: Buffer, x?: integer, y?: integer, width?: integer, height?: integer)` → `true`, or `nil` and an error

Copies pixels from a buffer of `u8` into the picture or a part of it, from the top row to the bottom: red, green, blue and alpha, each 0 to 255.

### `Picture:is_lost()` → `boolean`

Whether it has to be loaded again, because Windows has started the graphics card again, for example after an update of the driver. Until then, nothing is drawn for it.

### `gpu.load_shader(path: string)` → `Shader`, or `nil` and an error

Reads a compiled pixel shader, a `.dxil` file. `lunette doc shader` writes the file that it includes, which says how to make one. Paths and the capability `fs.read` are as in `fs`. A shader is a program for the graphics card: one that never ends stops the screen of the whole PC for about two seconds. Waits. Needs `gpu.shaders`.

### `Shader:is_lost()` → `boolean`

Whether it has to be loaded again, as `Picture:is_lost`. What it should draw is left out until then.

### `Painter:size()` → `number[]`

Gives the width and the height of the canvas.

### `Painter:push()`

Remembers the place, `alpha`, the clip and the shader, until `pop`. At most 64 in each other.

### `Painter:pop()`

Goes back to what the last `push` has remembered.

### `Painter:move(x: number, y: number)`

Everything after this is drawn there.

### `Painter:rotate(degrees: number)`

Turns everything after this clockwise, around the place of `move`.

### `Painter:scale(x: number, y?: number)`

Makes everything after this larger. With one number in both directions.

### `Painter:alpha(alpha: number)`

How much of everything after this is seen, from 0 to 1. Multiplies the one that there is.

### `Painter:clip(x: number, y: number, width: number, height: number)`

Nothing after this is drawn outside of the rectangle, until `pop`. It cannot be rotated.

### `Painter:shader(shader?: Shader, values?: number[])`

Everything after this gets its colors from the shader, until `pop` or the next `shader`. `values` are up to 16 numbers for it. Without a shader, everything has its own colors again.

### `Painter:rect(x: number, y: number, width: number, height: number, color: string, radius?: number, line?: number)`

Draws a rectangle, with round corners if there is a `radius`. With `line`, only its edge, that thick.

### `Painter:circle(x: number, y: number, radius: number, color: string, line?: number)`

Draws a circle around a place. With `line`, only its edge, that thick.

### `Painter:line(x1: number, y1: number, x2: number, y2: number, color: string, width?: number)`

Draws a line, 1 wide if nothing else is said.

### `Painter:polygon(points: number[], color: string)`

Fills a polygon with 3 to 1,000 points: x and y of the first one, x and y of the second one, and so on.

### `Painter:picture(picture: Picture, x: number, y: number, width?: number, height?: number, options?: PictureOptions)`

Draws a picture, in its own size if nothing else is said.

### `Painter:text(text: string, x: number, y: number, color: string, options?: TextOptions)`

Writes a text below `y`. One that stays the same costs as little as a rectangle.

### `Painter:layout(box: Box, x?: number, y?: number, width?: number, height?: number)` → `Place{}`

Arranges and draws boxes that contain others, texts and pictures, in this part of the canvas, or in all of it. Gives the places of those with an `id`, to draw something there. At most 2,000 boxes.

### `Painter:text_size(text: string, options?: TextOptions)` → `number[]`

Gives the width and the height that a text needs.

### Box

Its other boxes are below each other, or with `row` beside each other. `width` and `height` are a number, `"grow"` for what the others leave, or `"fit"` for as much as is needed, which is the usual. The outermost box and what scrolls grow. `padding` is around what is in it, `gap` between the boxes. `align` is `left`, `center` or `right`, `valign` is `top`, `middle` or `bottom`. With `scroll`, the wheel of the mouse moves what is higher than the box. `hover` is the background while the mouse is there. `border` is the color of its edge, which is `line` thick. A `text` breaks where the box ends. `size`, `bold` and `color` are of texts, also of those in its other boxes. A `picture` fills the box, whose size is that of the picture if nothing else is said. `on_click` runs after the left button was pressed and let go over it. A box needs an `id` if others can come before it, so that it stays scrolled, and to find it in what `layout` gives.

- `id?: string`
- `row?: boolean`
- `width?: number|string`
- `height?: number|string`
- `min_width?: number`
- `max_width?: number`
- `min_height?: number`
- `max_height?: number`
- `padding?: number`
- `gap?: number`
- `align?: string`
- `valign?: string`
- `scroll?: boolean`
- `background?: string`
- `hover?: string`
- `radius?: number`
- `border?: string`
- `line?: number`
- `text?: string`
- `size?: number`
- `bold?: boolean`
- `color?: string`
- `picture?: Picture`
- `on_click?: function`
- `[1]`, `[2]`, …: `Box`

### Place

Where a box is.

- `x: number`
- `y: number`
- `width: number`
- `height: number`

### PictureOptions

`from` is the part of the picture that is drawn: x, y, width and height, in its pixels. Its colors are multiplied with `color`.

- `from?: number[]`
- `color?: string`

### TextOptions

The height of a line is a little more than `size`, which is 16 if nothing else is said. `align` is `left`, `center` or `right`: which part of the text comes to `x`. `width` breaks lines that are longer.

- `size?: number`
- `bold?: boolean`
- `align?: string`
- `width?: number`

## hid

Talks to HID devices, such as controllers, buttons, displays and sensors.

`hid.open` in app.toml is a list of ids of devices, such as `046d:c52b`, or `true` for all.

### `hid.devices()` → `HidDevice[]`, or `nil` and an error

Lists the HID devices of this PC. One that does several things appears several times with the same id. Waits.

### `hid.open(id: string, usage_page?: integer, usage?: integer)` → `Hid`, or `nil` and an error

Opens a device by its id, such as `046d:c52b`. `hid.open` in app.toml has to list it. The other two choose one of several with the same id. Windows keeps keyboards and mice for itself. Waits.

### `Hid:read(timeout?: number)` → `string`, or `nil` and an error

Waits for a report. Its first byte is its number, or 0 if the device has only one kind. Waits.

### `Hid:write(report: string, timeout?: number)` → `true`, or `nil` and an error

Sends a report, which begins with its number. Bytes that are missing at the end are 0. Waits.

### `Hid:feature(number?: integer)` → `string`, or `nil` and an error

Reads a feature report, which many devices have for their settings. Waits.

### `Hid:set_feature(report: string)` → `true`, or `nil` and an error

Writes a feature report, which begins with its number. Waits.

### HidDevice

`id` is made of the numbers of maker and product. `usage_page` and `usage` say what it is for, by the tables of usb.org. The sizes are those of its longest reports, with the byte for their number.

- `id: string`
- `name: string`
- `usage_page: integer`
- `usage: integer`
- `input_size: integer`
- `output_size: integer`
- `feature_size: integer`

## json

The text format of web services and of many programs.

### `json.parse(text: string)` → `any`, or `nil` and an error

Turns JSON into values of Lua. `null` becomes `nil`, so it is missing in a table.

### `json.write(value?: any)` → `string`

Turns a value into JSON on one line, with the keys sorted. A table is a list or has texts as keys; an empty one becomes `{}`.

## log

Messages for the developer, on standard error.

### `log.info(message: string)`

Logs something worth knowing.

### `log.warn(message: string)`

Logs something that is probably wrong.

### `log.error(message: string)`

Logs something that failed.

## net

The web.

`net.http` in app.toml is a list of hosts, such as `api.example.com`, `*.example.com` for all below it, `example.com:8443`, or `http://localhost:8080` for one without encryption, or `true` for all.

### `net.fetch(url: string, options?: FetchOptions)` → `Response`, or `nil` and an error

Asks a web server. `net.http` in app.toml has to list its host. An answer such as 404 is no error: see `ok`. Redirects are followed if their hosts are listed too. Waits.

### FetchOptions

`method` is GET unless you set it. `timeout` is for everything together, 30 seconds unless you set it.

- `method?: string`
- `headers?: string{}`
- `body?: string`
- `timeout?: number`

### Response

`ok` is true for a status from 200 to 299. `url` is where the answer came from in the end. The names of `headers` are in lower case. `body` can have up to 64 MB.

- `status: integer`
- `ok: boolean`
- `url: string`
- `headers: string{}`
- `body: string`

## notification

Messages that appear in the corner of the screen and stay in the notification center.

### `notification.show(title: string, text?: string)` → `true`, or `nil` and an error

Shows a notification of Windows. The first one also enters the app in `HKCU\Software\Classes\AppUserModelId` of the registry, or Windows would not show it. Waits. Needs `notification.show`.

## pipe

Talks to other programs on this PC, such as WMStack, brim and termica.

`pipe.connect` in app.toml is a list of names of pipes, such as `wmstack`, or `termica-*` for all that begin like this, or `true` for all.

### `pipe.connect(name: string)` → `Pipe`, or `nil` and an error

Connects to a program that listens at a named pipe. `pipe.connect` in app.toml has to list it. For `wmstack` it also finds `wmstack-1`, where 1 is the number of the session of this user. Waits.

### `Pipe:write(text: string, timeout?: number)` → `true`, or `nil` and an error

Sends text as it is. Most programs expect a line break at its end. Waits.

### `Pipe:read_line(timeout?: number)` → `string`, or `nil` and an error

Waits for a whole line and gives it without its line break. When the other program has gone, the error has the code `closed`. After `timeout` nothing is lost: the next call goes on. Waits.

## power

Battery, sleep and shutting down.

### `power.status()` → `PowerStatus`

Tells about the battery and the power supply.

### `power.keep_awake(reason: string, display?: boolean)` → `Awake`, or `nil` and an error

Keeps the PC from going to sleep until the result is closed, and with `display` also the screen on. `powercfg /requests` shows the reason. Needs `power.keep_awake`.

### `power.lock()` → `true`, or `nil` and an error

Locks the PC. Waits. Needs `power.control`.

### `power.sleep()` → `true`, or `nil` and an error

Puts the PC to sleep. Goes on when it has woken up. Waits. Needs `power.control`.

### `power.sign_out()` → `true`, or `nil` and an error

Signs the user out. Programs can ask to save first, here and with the next two. Waits. Needs `power.control`.

### `power.restart()` → `true`, or `nil` and an error

Restarts the PC. Waits. Needs `power.control`.

### `power.shut_down()` → `true`, or `nil` and an error

Shuts the PC down. Waits. Needs `power.control`.

### PowerStatus

`saver` is true while Windows saves energy. Without a battery the last three are missing. `seconds` is how long it will last, if Windows knows.

- `plugged_in: boolean`
- `saver: boolean`
- `charging?: boolean`
- `percent?: integer`
- `seconds?: integer`

## process

Other programs.

`process.run` in app.toml is a list of programs, by a name such as `git` that is found in the folders of PATH, or by a full path, or `true` for all.

### `process.run(program: string, arguments?: string[], options?: RunOptions)` → `RunResult`, or `nil` and an error

Runs a program without a window until it ends. If the task is closed, the program ends too. `process.run` in app.toml has to list it. Quotes are not needed: each argument arrives as it is. Waits.

### `process.start(program: string, arguments?: string[], folder?: string)` → `integer`, or `nil` and an error

Starts a program that goes on by itself, and gives its process id. Needs `process.run`. Waits.

### `process.open(url: string)` → `true`, or `nil` and an error

Opens a website or a new mail in the program that the user has chosen for it. Waits. Needs `process.open`.

### `process.list()` → `ProcessInfo[]`, or `nil` and an error

Says which programs are running. Waits. Needs `process.list`.

### `process.stop(id: integer)` → `true`, or `nil` and an error

Ends a program at once. It cannot save anything. Waits. Needs `process.stop`.

### RunOptions

`folder` is where the program runs, `input` is what it reads, and `timeout` ends it after so many seconds.

- `folder?: string`
- `input?: string`
- `timeout?: number`

### RunResult

`code` is 0 if all went well, for most programs. `output` can have up to 64 MB. Of what the program wrote to standard error, `errors` has the first 64 KB.

- `code: integer`
- `output: string`
- `errors: string`

### ProcessInfo

A program that is running.

- `id: integer`
- `name: string`
- `parent: integer`

## serial

Talks to devices at serial ports, also those that come with USB or Bluetooth.

`serial.open` in app.toml is a list of names of ports, such as `COM3`, or `true` for all.

### `serial.ports()` → `SerialPort[]`

Lists the serial ports of this PC. Waits.

### `serial.open(name: string, options?: SerialOptions)` → `Serial`, or `nil` and an error

Opens a port such as `COM3`. `serial.open` in app.toml has to list it. Only one program can have it at a time. Waits.

### `Serial:write(text: string, timeout?: number)` → `true`, or `nil` and an error

Sends bytes as they are, and waits until they are sent. Waits.

### `Serial:read(count?: integer, timeout?: number)` → `string`, or `nil` and an error

Waits until something arrives and gives what is there, at most `count` bytes. When the device was pulled out, the error has the code `closed`. Waits.

### `Serial:read_line(timeout?: number)` → `string`, or `nil` and an error

Waits for a whole line and gives it without its line break. After `timeout` nothing is lost: the next call goes on. Waits.

### `Serial:set_line(line: string, on: boolean)` → `true`, or `nil` and an error

Switches `dtr`, `rts` or `break`. Many boards start again when `dtr` changes.

### `Serial:signals()` → `SerialSignals`, or `nil` and an error

Says what the device does with its lines.

### SerialPort

`description` is what Windows calls it, such as `USB Serial Port (COM3)`, or empty.

- `name: string`
- `description: string`

### SerialOptions

Without them: 115200 baud, 8 data bits, no parity, 1 stop bit, no flow control. `parity` is `none`, `odd`, `even`, `mark` or `space`. `flow` is `none`, `xonxoff`, `rtscts` or `dsrdtr`. `dtr` and `rts` say whether these lines are on at first.

- `baud?: integer`
- `data_bits?: integer`
- `parity?: string`
- `stop_bits?: number`
- `flow?: string`
- `dtr?: boolean`
- `rts?: boolean`

### SerialSignals

The lines of the device.

- `cts: boolean`
- `dsr: boolean`
- `ring: boolean`
- `carrier: boolean`

## system

The PC and how it is set up.

### `system.monitors()` → `Monitor[]`

Lists the monitors.

### `system.info()` → `SystemInfo`

Tells what Windows is set to.

### `system.idle()` → `number`

Seconds since the user has last used the keyboard or the mouse.

### `system.meter()` → `Meter`

Starts to measure how busy the PC is. Each meter counts for itself, so two parts of an app do not disturb each other.

### `Meter:read()` → `Reading`

Tells about the time since the last `read`, or since the meter was made. Within a tenth of a second, it is the same reading again. Takes about 2 ms, so once a second costs nothing that can be measured.

### Monitor

A monitor, in pixels. The part that the taskbar leaves free begins with `work_`. `scale` is 1.5 for 150%.

- `name: string`
- `is_primary: boolean`
- `scale: number`
- `x: integer`
- `y: integer`
- `width: integer`
- `height: integer`
- `work_x: integer`
- `work_y: integer`
- `work_width: integer`
- `work_height: integer`

### SystemInfo

`build` is the version of Windows: 22000 and later is Windows 11. `language` is such as `en-US`. Without `has_animations`, everything should change at once: the user has turned them off.

- `build: integer`
- `language: string`
- `is_dark: boolean`
- `is_high_contrast: boolean`
- `processors: integer`
- `has_animations: boolean`

### Reading

`cpu` is from 0 to 1, for all processors together, and `cores` for each one. `memory` is what is in use, in bytes. The others are bytes per second: of all drives that are built in, and of all network adapters.

- `cpu: number`
- `cores: number[]`
- `memory: integer`
- `memory_total: integer`
- `disk_read: number`
- `disk_written: number`
- `received: number`
- `sent: number`

## time

Waiting and measuring.

### `time.sleep(seconds: number)`

Waits at least this long. Windows adds up to 16 ms. Waits.

### `time.now()` → `number`

Seconds since some moment in the past. Never goes back, so it is right for measuring.

### `time.unix()` → `number`

Seconds since 1970, by the clock of the PC, which can be changed.

### `time.date(seconds?: number)` → `Date`

The date and time where the user is, now or at a time as `unix` gives it.

### Date

`weekday` is 1 for Monday and 7 for Sunday. The texts are in the language of the user, and as Windows is set to write them: `short_time` is such as `17:05` or `5:05 PM`.

- `year: integer`
- `month: integer`
- `day: integer`
- `hour: integer`
- `minute: integer`
- `second: integer`
- `weekday: integer`
- `month_name: string`
- `weekday_name: string`
- `long_date: string`
- `short_time: string`

## ui

Windows with controls. The functions in the options, such as `on_click`, run as tasks, so they can wait.

### `ui.window(options: WindowOptions, controls?: Control[])` → `Window`, or `nil` and an error

Opens a window with controls below each other. The app runs as long as a window is open, also after `main.lua` has ended.

### `Window:add(control: Control)`

Adds a control below the others.

### `Window:set_title(title: string)`

Changes the title.

### `Window:is_open()` → `boolean`

Whether the user has not closed it yet.

### `Window:place()` → `integer[]?`

Where it is: x, y, width and height in pixels, with its frame. `nil` once it is closed.

### `Window:move(x: integer, y: integer)`

Moves its left top corner there. Does not call `on_move`.

### `Window:set_layer(layer: string)`

Changes the `layer`.

### `Window:set_click_through(on: boolean)`

Whether the mouse goes through it.

### `Window:set_menu(items?: MenuItem[])`

Replaces the menu that a right click opens where no control has one of its own. Without items there is none.

### `ui.column(controls: Control[], options?: GroupOptions)` → `Control`

Puts controls below each other. Those with `grow` share the height that is left.

### `ui.row(controls: Control[], options?: GroupOptions)` → `Control`

Puts controls next to each other. Those with `grow` share the width that is left.

### `ui.tabs(options: TabsOptions)` → `Control`

Pages, of which one is shown.

### `ui.space(size?: number)` → `Control`

Takes the space that is left, or with a size exactly that much.

### `ui.label(options: LabelOptions)` → `Control`

Text, in as many lines as it needs.

### `ui.button(options: ButtonOptions)` → `Control`

A button.

### `ui.icon(options: IconOptions)` → `Control`

A drawing. It does nothing by itself.

### `ui.load_icon(path: string)` → `Icon`, or `nil` and an error

Reads an SVG file of at most 1 MB, for any number of controls. Paths and the capability `fs.read` are as in `fs`. `currentColor` in it becomes the color of the text next to it; other colors stay, but not on a `default` or disabled button and in a contrast theme, where all of it has one color. Text, `<style>`, masks, patterns and filters are not drawn, and links need `xlink:href`. A drawing that would take long, as with thousands of groups that use each other, is `invalid`. Waits.

### `ui.switch(options: SwitchOptions)` → `Control`

For what is on or off, at once.

### `ui.check(options: SwitchOptions)` → `Control`

A check box, for one of several choices.

### `ui.slider(options: SliderOptions)` → `Control`

A number between two others.

### `ui.progress(options: ProgressOptions)` → `Control`

How much of something is done.

### `ui.ring(options?: RingOptions)` → `Control`

How much of something is used, as a ring.

### `ui.graph(options?: GraphOptions)` → `Control`

The last values of something, from the left to the right. As a line, or with `bars` as bars.

### `ui.input(options: InputOptions)` → `Control`

One line of text from the user.

### `ui.editor(options: EditorOptions)` → `Control`

Many lines of text from the user.

### `ui.choice(options: ChoiceOptions)` → `Control`

One of several items, which open as a menu.

### `ui.list(options: ListOptions)` → `Control`

Items below each other, of which one can be selected.

### `ui.table(options: TableOptions)` → `Control`

Rows with columns, of which one can be selected.

### `ui.canvas(options?: CanvasOptions)` → `Control`

An area that a function draws with the GPU, up to once for each refresh of the screen. The first one loads the driver, which takes about 100 MB.

### `Control:text()` → `string`

Gives what the user has written, or the text or label of any other control.

### `Control:set_text(text: string)`

Replaces the text. Like the other functions that change a control, it does not call `on_change`.

### `Control:value()` → `number`

Gives the value of a slider, progress or ring, or the last one of a graph.

### `Control:set_value(value: number)`

Moves a slider, progress or ring. The value is limited to what is possible.

### `Control:push(value: number)`

Adds a value at the right end of a graph. The oldest one goes when there is no room.

### `Control:set_values(values: number[])`

Replaces the values of a graph.

### `Control:set_color(color?: string)`

Changes the color of a label, progress, ring, graph or icon. Without one, it is that of the theme.

### `Control:set_icon(icon?: Icon)`

Changes the icon of a button or an icon. Without one, there is none.

### `Control:set_label(label: string)`

Replaces the `label` of a button.

### `Control:is_on()` → `boolean`

Whether a switch or check is on, or a button that was created with `on`.

### `Control:set_on(on: boolean)`

Turns a switch, a check or such a button on or off.

### `Control:selected()` → `integer?`

Gives the number of the item, row or page that is selected, from 1.

### `Control:select(index?: integer)`

Selects an item, row or page. Without a number, none.

### `Control:set_items(items: string[])`

Replaces the items of a choice or list.

### `Control:set_rows(rows: string[][])`

Replaces the rows of a table.

### `Control:on_frame(run: function)`

Lets another function draw a canvas. One that fails is not called again until `redraw` or this.

### `Control:set_animated(on: boolean)`

Whether a canvas is drawn again and again.

### `Control:redraw()`

Draws a canvas again soon.

### `Control:is_down(key: string)` → `boolean`

Whether a key is down right now, or `MouseLeft`, `MouseRight`, `MouseMiddle`, `MouseBack` or `MouseForward`. For a canvas that has the keyboard.

### `Control:pointer()` → `number[]`

Where the mouse was last seen on a canvas.

### `Control:capture_mouse(on: boolean)` → `boolean`

Hides the mouse and keeps it for a canvas: `on_move` then tells how far it was moved, without an edge of the screen. Says whether the canvas has it: it needs the keyboard first. Escape gives the mouse back, and so does another window that the user goes to.

### `Control:is_mouse_captured()` → `boolean`

Whether the canvas still has the mouse for itself.

### `Control:set_disabled(disabled: boolean)`

Whether the user can use it. For a group, this is about all in it.

### `Control:set_hidden(hidden: boolean)`

Whether it takes up space and is shown.

### `Control:focus()`

Lets the keyboard go to it.

### `Control:add(control: Control)`

Adds a control at the end of a column or row.

### `ui.ask(question: Question, window?: Window)` → `integer?`, or `nil` and an error

Shows a dialog and gives the number of the button, or `nil` if it was closed. It blocks the window. Waits.

### `ui.open_files(options?: FileOptions, window?: Window)` → `string[]`, or `nil` and an error

Lets the user choose files. Gives their paths, or an empty list. The app may read and write them until it ends, without a capability. Waits.

### `ui.save_file(options?: FileOptions, window?: Window)` → `string?`, or `nil` and an error

Lets the user choose where to save. Writes nothing itself: `fs.write` may do so then, without a capability. Waits.

### `ui.choose_folder(options?: FileOptions, window?: Window)` → `string?`, or `nil` and an error

Lets the user choose a folder. The app may read and write what is in it until it ends, without a capability. Waits.

### WindowOptions

Sizes are in units of 1/96 inch, without the frame. Without them, the window is as large as it needs to be. `padding` is the space around all controls, 16 if nothing else is said: 0 lets a canvas fill the window. With `on_close`, the window does not close by itself when the user wants that: call `close`. The items of `menus` are at the top, each with `items`.

`x` and `y` are where its left top corner is, in pixels as `system.monitors` tells them. Without them it is in the middle. One that would be on no monitor comes to the nearest one. `on_move` gets both after the user has moved it.

With `frame = false` it has no title and no border, and `radius` makes its corners round. The user moves it by any place where no control is. A `background` such as `#10182080` lets half of what is behind it through, and decides whether texts are light or dark; a contrast theme of Windows ignores it. `layer` is "normal", "top" for above all others, or "desktop" for behind them: there it stays when Windows shows the desktop, and it does not take the keyboard when it opens. `taskbar` is whether the taskbar and Alt+Tab show it, which is so for all but those on the desktop. With `click_through` the mouse reaches what is behind it.

`material` is "pastel" for a surface with a little of the accent color, as all windows have it, or "frost" for what floats above others: what is behind it shows through a little, blurred. That needs `frame = false`, and `radius` is 0, 4 or 8 there, 8 if nothing else is said. Without transparency effects in Windows, frost is opaque.

- `title: string`
- `width?: number`
- `height?: number`
- `resizable?: boolean`
- `padding?: number`
- `on_close?: function`
- `menus?: MenuItem[]`
- `frame?: boolean`
- `x?: integer`
- `y?: integer`
- `layer?: string`
- `taskbar?: boolean`
- `click_through?: boolean`
- `background?: string`
- `radius?: number`
- `on_move?: function`
- `material?: string`

### MenuItem

Without a text it is a line. `key` is like "Ctrl+S", "Ctrl+Shift+Z" or "F5", and works everywhere in the window. `items` open next to it.

- `text?: string`
- `key?: string`
- `on_click?: function`
- `disabled?: boolean`
- `checked?: boolean`
- `items?: MenuItem[]`

### GroupOptions

`gap` is between the controls, 12 if not given, `padding` around all of them. With `material = "pastel"` the group is opaque, for content in a window of frost: let it reach the edges, with `padding = 0` for the window.

- `gap?: number`
- `padding?: number`
- `scroll?: boolean`
- `material?: string`
- `width?: number`
- `height?: number`
- `grow?: boolean`
- `disabled?: boolean`
- `hidden?: boolean`
- `menu?: MenuItem[]`

### LabelOptions

`style` is "plain", "dim", "strong" or "title". `size` is for the text, which has 14 otherwise. `align` is "left", "center" or "right". A contrast theme of Windows decides all colors by itself.

- `text: string`
- `style?: string`
- `size?: number`
- `color?: string`
- `align?: string`
- `width?: number`
- `height?: number`
- `grow?: boolean`
- `disabled?: boolean`
- `hidden?: boolean`
- `menu?: MenuItem[]`

### ButtonOptions

`icon` stands before the text. Without a text there is only the icon, and the button needs a `label`: it appears next to the mouse, and blind users hear it. Enter presses the `default` button from anywhere in the window, and Escape the one for `cancel`.

With `on`, true or false, the button stands for something that is on or off, and has the accent color while it is on. A click does not change that by itself: call `set_on`.

- `text?: string`
- `label?: string`
- `icon?: Icon`
- `on_click?: function`
- `on?: boolean`
- `default?: boolean`
- `cancel?: boolean`
- `width?: number`
- `height?: number`
- `grow?: boolean`
- `disabled?: boolean`
- `hidden?: boolean`
- `menu?: MenuItem[]`

### IconOptions

`size` is the width and the height, 16 if nothing else is said; icons for more than one size have a file for each. `color` replaces `currentColor` in the file, which otherwise is that of texts. `label` tells blind users what can be seen.

- `icon: Icon`
- `label?: string`
- `size?: number`
- `color?: string`
- `width?: number`
- `height?: number`
- `grow?: boolean`
- `disabled?: boolean`
- `hidden?: boolean`
- `menu?: MenuItem[]`

### SwitchOptions

`on_change` gets whether it is on.

- `text: string`
- `on?: boolean`
- `on_change?: function`
- `width?: number`
- `height?: number`
- `grow?: boolean`
- `disabled?: boolean`
- `hidden?: boolean`
- `menu?: MenuItem[]`

### SliderOptions

From 0 to 1 if not given. `on_change` gets the value.

- `label?: string`
- `value?: number`
- `min?: number`
- `max?: number`
- `step?: number`
- `on_change?: function`
- `width?: number`
- `height?: number`
- `grow?: boolean`
- `disabled?: boolean`
- `hidden?: boolean`
- `menu?: MenuItem[]`

### ProgressOptions

`value` is from 0 to 1.

- `label?: string`
- `value?: number`
- `color?: string`
- `width?: number`
- `height?: number`
- `grow?: boolean`
- `disabled?: boolean`
- `hidden?: boolean`
- `menu?: MenuItem[]`

### RingOptions

`value` is from 0 to 1. `text` is in the middle, in letters of this `size`, and `label` tells blind users what it is about. 72 by 72 if nothing else is said.

- `label?: string`
- `text?: string`
- `value?: number`
- `size?: number`
- `color?: string`
- `width?: number`
- `height?: number`
- `grow?: boolean`
- `disabled?: boolean`
- `hidden?: boolean`
- `menu?: MenuItem[]`

### GraphOptions

It has room for `count` values, 60 if nothing else is said. `max` is the value at the top. Without it, the largest one that is shown is there. `label` tells blind users what it is about.

- `label?: string`
- `values?: number[]`
- `count?: integer`
- `max?: number`
- `bars?: boolean`
- `color?: string`
- `width?: number`
- `height?: number`
- `grow?: boolean`
- `disabled?: boolean`
- `hidden?: boolean`
- `menu?: MenuItem[]`

### InputOptions

`hint` is shown as long as it is empty. Both functions get the text; `on_submit` is for Enter.

- `label?: string`
- `text?: string`
- `hint?: string`
- `password?: boolean`
- `on_change?: function`
- `on_submit?: function`
- `width?: number`
- `height?: number`
- `grow?: boolean`
- `disabled?: boolean`
- `hidden?: boolean`
- `menu?: MenuItem[]`

### EditorOptions

For several lines, at most 100,000 characters. `on_change` gets the text.

- `label?: string`
- `text?: string`
- `hint?: string`
- `on_change?: function`
- `width?: number`
- `height?: number`
- `grow?: boolean`
- `disabled?: boolean`
- `hidden?: boolean`
- `menu?: MenuItem[]`

### ChoiceOptions

`on_change` gets the number of the item, from 1. `hint` is shown as long as none is selected.

- `label?: string`
- `items: string[]`
- `selected?: integer`
- `on_change?: function`
- `hint?: string`
- `width?: number`
- `height?: number`
- `grow?: boolean`
- `disabled?: boolean`
- `hidden?: boolean`
- `menu?: MenuItem[]`

### ListOptions

Both functions get the number of the item, from 1. `on_open` is for a double click and Enter.

- `label?: string`
- `items: string[]`
- `selected?: integer`
- `on_change?: function`
- `on_open?: function`
- `width?: number`
- `height?: number`
- `grow?: boolean`
- `disabled?: boolean`
- `hidden?: boolean`
- `menu?: MenuItem[]`

### Column

Columns without a width share what is left. With `right`, the texts end at the right, as numbers should.

- `title: string`
- `width?: number`
- `right?: boolean`

### TableOptions

Each row is a list of texts. Both functions get the number of the row, from 1. `on_open` is for a double click and Enter.

- `label?: string`
- `columns: Column[]`
- `rows: string[][]`
- `selected?: integer`
- `on_change?: function`
- `on_open?: function`
- `width?: number`
- `height?: number`
- `grow?: boolean`
- `disabled?: boolean`
- `hidden?: boolean`
- `menu?: MenuItem[]`

### Page

One of the tabs.

- `title: string`
- `controls: Control[]`

### TabsOptions

`on_change` gets the number of the page, from 1.

- `pages: Page[]`
- `selected?: integer`
- `on_change?: function`
- `width?: number`
- `height?: number`
- `grow?: boolean`
- `disabled?: boolean`
- `hidden?: boolean`
- `menu?: MenuItem[]`

### CanvasOptions

`on_frame(g, dt)` draws a frame with the `Painter` `g`; `dt` is the time in seconds since the last one, at most 0.1. With `animated = false` it runs only after `redraw` and when the canvas has another size. `label` tells blind users what can be seen. 240 by 160 if nothing else is said.

With `on_key(key, down)` or `on_text(text)` the canvas has the keyboard after a click or Tab, or with `focusable = true`, for `is_down` alone. Keys are named by their place on a keyboard of the USA: `W`, `1`, `Space`, `Left`, `LeftShift`, `F1`, `Num4`. `on_move(x, y, dx, dy)` tells about the mouse, `on_button(button, down, x, y)` about `left`, `right`, `middle`, `back` and `forward`, and `on_wheel(dx, dy)` in notches, to the right and down.

- `label?: string`
- `background?: string`
- `animated?: boolean`
- `focusable?: boolean`
- `on_frame?: function`
- `on_key?: function`
- `on_text?: function`
- `on_move?: function`
- `on_button?: function`
- `on_wheel?: function`
- `width?: number`
- `height?: number`
- `grow?: boolean`
- `disabled?: boolean`
- `hidden?: boolean`
- `menu?: MenuItem[]`

### Question

`icon` is "none", "info", "warning" or "error". Without `buttons` there is OK.

- `text: string`
- `details?: string`
- `title?: string`
- `buttons?: string[]`
- `icon?: string`

### FileType

Such as `{ name = "Pictures", patterns = { "*.png", "*.jpg" } }`.

- `name: string`
- `patterns: string[]`

### FileOptions

`folder` is where it starts, `name` the name of the file at the start.

- `title?: string`
- `folder?: string`
- `name?: string`
- `types?: FileType[]`
- `several?: boolean`
