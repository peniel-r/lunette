---@meta
-- Written by `lunette doc types`

---@class Error
---@field code string For programs, such as "not_found"
---@field op string What was tried
---@field message string
---@field os integer The number from Windows, or 0

---Tasks, which take turns. While one waits, others run.
async = {}

---@class Task
local Task = {}

---Closes it. Closing it again does nothing.
function Task:close() end

---Runs a function as a task of its own, from the next turn on, with these arguments. It goes on also if nobody keeps the task. `close()` ends it where it waits.
---@param run function
---@param ... any
---@return Task
function async.start(run, ...) end

---Gives what its function returned. Raises its error if it failed, or an error if it was closed.
---@async
---@return any?
function Task:wait() end

---Plays sounds and music, plays what scripts make, and records.
audio = {}

---@class Sound
local Sound = {}

---Closes it. Closing it again does nothing.
function Sound:close() end

---@class Voice
local Voice = {}

---Closes it. Closing it again does nothing.
function Voice:close() end

---@class Stream
local Stream = {}

---Closes it. Closing it again does nothing.
function Stream:close() end

---@class Recording
local Recording = {}

---Closes it. Closing it again does nothing.
function Recording:close() end

---With `stream` it is decoded while it plays, which is right for music: a minute needs 1 MB instead of 23.
---@class LoadOptions
---@field stream? boolean

---As the functions of `Voice` say. With `loop` it starts again at its end.
---@class PlayOptions
---@field volume? number
---@field pan? number
---@field speed? number
---@field loop? boolean

---Samples for each second and channel, 48000 without it, and how many channels there are, 1 without it.
---@class SampleFormat
---@field rate? integer
---@field channels? integer

---As in `SampleFormat`. `seconds` is how much is kept ahead, 0.25 without it: more survives longer turns, less is heard sooner.
---@class StreamOptions
---@field rate? integer
---@field channels? integer
---@field seconds? number

---Reads a WAV, MP3, AAC, FLAC or WMA file of at most 64 MB. It needs `fs.read` for files outside of the app.
---@async
---@param path string
---@param options? LoadOptions
---@return Sound?
---@return Error? error
function audio.load(path, options) end

---Makes a sound of samples from -1 to 1 in a buffer of f32, or of whole numbers in one of i16. With several channels they take turns: left, right, left, right.
---@param samples Buffer
---@param options? SampleFormat
---@return Sound?
---@return Error? error
function audio.sound(samples, options) end

---Plays samples that a script makes while they are heard.
---Needs the capability `audio.play`.
---@param options? StreamOptions
---@return Stream?
---@return Error? error
function audio.stream(options) end

---Records with the microphone that is chosen in Windows. What nobody reads within 10 seconds is lost.
---@async
---Needs the capability `audio.record`.
---@param options? SampleFormat
---@return Recording?
---@return Error? error
function audio.record(options) end

---Makes the content of a WAV file, which `fs.write` can save.
---@async
---@param samples Buffer
---@param options? SampleFormat
---@return string?
---@return Error? error
function audio.wav(samples, options) end

---Sets how loud all sounds of this app are together, from 0 to 1.
---@param volume number
function audio.set_volume(volume) end

---Plays it once more, also while it plays already. At most 64 sounds play at once, 8 of them loaded with `stream`. It goes on when nobody keeps the voice.
---Needs the capability `audio.play`.
---@param options? PlayOptions
---@return Voice?
---@return Error? error
function Sound:play(options) end

---Says how long it is.
---@return number
function Sound:seconds() end

---Changes how loud it is, from 0 to 4, slowly if `seconds` says so. 1 leaves it as it is.
---@param volume number
---@param seconds? number
function Voice:set_volume(volume, seconds) end

---Moves it from -1, left, to 1, right.
---@param pan number
function Voice:set_pan(pan) end

---Plays it faster and higher, or slower and lower: from 0.05 to 16.
---@param speed number
function Voice:set_speed(speed) end

---Holds it where it is.
function Voice:pause() end

---Goes on after `pause`.
function Voice:resume() end

---Ends it, slowly if `seconds` says so.
---@param seconds? number
function Voice:stop(seconds) end

---Waits until it has ended.
---@async
function Voice:wait() end

---Says whether it can be heard: false when it has ended, was stopped, or pauses.
---@return boolean
function Voice:is_playing() end

---Says how many seconds of the sound have been played, also those of earlier rounds. nil when it has ended.
---@return number?
function Voice:position() end

---Says how often a stream had nothing to play, because the script was too slow.
---@return integer
function Voice:gaps() end

---Adds samples, as for `audio.sound`, and waits while there is no room for them. It begins to play when it is half full.
---@async
---@param samples Buffer
---@return true?
---@return Error? error
function Stream:write(samples) end

---Waits until all has been played, and ends. `close` ends at once.
---@async
---@return true?
---@return Error? error
function Stream:finish() end

---Gives its voice, for volume, pan and speed.
---@return Voice?
---@return Error? error
function Stream:voice() end

---Waits for so many samples and gives them in a buffer of f32.
---@async
---@param count integer
---@return Buffer?
---@return Error? error
function Recording:read(count) end

---Says how many samples were lost, because nobody read them in time.
---@return integer
function Recording:lost() end

---Memory outside of Lua, for pixels, samples and vertices.
buffer = {}

---@class Buffer
local Buffer = {}

---Closes it. Closing it again does nothing.
function Buffer:close() end

---Creates numbers that are all 0. The kind is u8, i16, i32, f32 or f64.
---@param kind string
---@param count integer
---@return Buffer?
---@return Error? error
function buffer.new(kind, count) end

---Says how many numbers it holds.
---@return integer
function Buffer:count() end

---Reads a number. The first has index 1.
---@param index integer
---@return number
function Buffer:get(index) end

---Writes a number. Integers are rounded toward zero, and must fit.
---@param index integer
---@param value number
function Buffer:set(index, value) end

---Writes the same number everywhere.
---@param value number
function Buffer:fill(value) end

---Writes all numbers of another buffer of the same kind, starting at an index.
---@param from Buffer
---@param at? integer
function Buffer:copy(from, at) end

---Copies the memory of the buffer into a string.
---@return string
function Buffer:bytes() end

---What the user has copied.
clipboard = {}

---Gives the text in the clipboard, or `nil` if there is something else in it.
---@async
---Needs the capability `clipboard.read`.
---@return string?
---@return Error? error
function clipboard.read() end

---Puts text into the clipboard.
---@async
---Needs the capability `clipboard.write`.
---@param text string
---@return true?
---@return Error? error
function clipboard.write(text) end

---Files and folders. A path starts with a drive such as `C:/`, a server, or one of these names: `data` for files of the app itself, `app` for the folder of the app, `temp`, `home`, `desktop`, `documents`, `downloads`, `music`, `pictures`, `videos`. An app may always use `data`, and read `app`. What the user picks in a dialog of `ui` may be read and written as well, until the app ends.
fs = {}

---A file or folder. `modified` is in seconds since 1970, as `time.unix`.
---@class FileInfo
---@field name string
---@field size integer
---@field modified number
---@field is_folder boolean
---@field is_link boolean

---`path` is such as `C:/`. `free` is what this user can still fill, in bytes. `is_fixed` is true for those that are built in.
---@class Drive
---@field path string
---@field name string
---@field size integer
---@field free integer
---@field is_fixed boolean

---Reads a whole file, up to 64 MB. `fs.read` in app.toml has to list its folder.
---@async
---@param path string
---@return string?
---@return Error? error
function fs.read(path) end

---Writes a whole file. It takes the place of an old one at once, so nobody ever sees half of it. `fs.write` in app.toml has to list its folder.
---@async
---@param path string
---@param text string
---@return true?
---@return Error? error
function fs.write(path, text) end

---Writes at the end of a file, and creates it if there is none. Needs `fs.write`.
---@async
---@param path string
---@param text string
---@return true?
---@return Error? error
function fs.append(path, text) end

---Says what is in a folder, sorted by name. Needs `fs.read`.
---@async
---@param folder string
---@return FileInfo[]?
---@return Error? error
function fs.list(folder) end

---Tells about a file or folder. Without one, the error has the code `not_found`. Needs `fs.read`.
---@async
---@param path string
---@return FileInfo?
---@return Error? error
function fs.info(path) end

---Creates a folder and those above it. It is no error if there is one already. Needs `fs.write`.
---@async
---@param path string
---@return true?
---@return Error? error
function fs.create_folder(path) end

---Deletes a file, a link or an empty folder for good, not into the recycle bin. Needs `fs.write`.
---@async
---@param path string
---@return true?
---@return Error? error
function fs.remove(path) end

---Moves or renames a file or folder. It is an error if there is something already. Needs `fs.write` for both.
---@async
---@param from string
---@param to string
---@return true?
---@return Error? error
function fs.move(from, to) end

---Copies a file. It is an error if there is something already. Needs `fs.read` and `fs.write`.
---@async
---@param from string
---@param to string
---@return true?
---@return Error? error
function fs.copy(from, to) end

---Says which drives there are and how full they are. Not those without a disk in them.
---@async
---Needs the capability `fs.drives`.
---@return Drive[]?
---@return Error? error
function fs.drives() end

---Gives the full path of Windows for `documents/notes.txt`, for other programs.
---@param path string
---@return string?
---@return Error? error
function fs.path(path) end

---Gamepads. All calls in one turn of a task see the same moment, so read them where a frame is drawn. Nothing is pressed while no window of the app has the keyboard, and on a gamepad that is gone.
gamepad = {}

---The numbers of all gamepads. Each keeps its number until it is disconnected. The first call starts to look for them, so they appear up to a second later.
---@return integer[]
function gamepad.connected() end

---nil when it is gone.
---@param id integer
---@return string?
function gamepad.name(id) end

---`button` is `south`, `east`, `west` or `north`, by its place, `up`, `down`, `left` or `right`, `start`, `back`, `guide`, `left_shoulder`, `right_shoulder`, `left_stick` or `right_stick`.
---@param id integer
---@param button string
---@return boolean
function gamepad.is_down(id, button) end

---`left_x`, `left_y`, `right_x` and `right_y` go from -1 to 1, to the right and down, and are 0 near the middle. `left_trigger` and `right_trigger` go from 0 to 1.
---@param id integer
---@param axis string
---@return number
function gamepad.axis(id, axis) end

---Shakes it with the slow and the fast motor, each from 0 to 1, for at most 10 seconds. Another call replaces the one before. false if it cannot.
---@param id integer
---@param low number
---@param high number
---@param seconds number
---@return boolean
function gamepad.rumble(id, low, high, seconds) end

---Pictures, and what the function `on_frame` of a canvas draws with, see `ui.canvas`. Sizes are in units of 1/96 inch, colors like `"#1e90ff"`, or `"#1e90ff80"` to let half through.
gpu = {}

---@class Painter
local Painter = {}

---Closes it. Closing it again does nothing.
function Painter:close() end

---@class Picture
local Picture = {}

---Closes it. Closing it again does nothing.
function Picture:close() end

---@class Shader
local Shader = {}

---Closes it. Closing it again does nothing.
function Shader:close() end

---Its other boxes are below each other, or with `row` beside each other. `width` and `height` are a number, `"grow"` for what the others leave, or `"fit"` for as much as is needed, which is the usual. The outermost box and what scrolls grow. `padding` is around what is in it, `gap` between the boxes. `align` is `left`, `center` or `right`, `valign` is `top`, `middle` or `bottom`. With `scroll`, the wheel of the mouse moves what is higher than the box. `hover` is the background while the mouse is there. `border` is the color of its edge, which is `line` thick. A `text` breaks where the box ends. `size`, `bold` and `color` are of texts, also of those in its other boxes. A `picture` fills the box, whose size is that of the picture if nothing else is said. `on_click` runs after the left button was pressed and let go over it. A box needs an `id` if others can come before it, so that it stays scrolled, and to find it in what `layout` gives.
---@class Box
---@field id? string
---@field row? boolean
---@field width? number|string
---@field height? number|string
---@field min_width? number
---@field max_width? number
---@field min_height? number
---@field max_height? number
---@field padding? number
---@field gap? number
---@field align? string
---@field valign? string
---@field scroll? boolean
---@field background? string
---@field hover? string
---@field radius? number
---@field border? string
---@field line? number
---@field text? string
---@field size? number
---@field bold? boolean
---@field color? string
---@field picture? Picture
---@field on_click? function
---@field [integer] Box

---Where a box is.
---@class Place
---@field x number
---@field y number
---@field width number
---@field height number

---`from` is the part of the picture that is drawn: x, y, width and height, in its pixels. Its colors are multiplied with `color`.
---@class PictureOptions
---@field from? number[]
---@field color? string

---The height of a line is a little more than `size`, which is 16 if nothing else is said. `align` is `left`, `center` or `right`: which part of the text comes to `x`. `width` breaks lines that are longer.
---@class TextOptions
---@field size? number
---@field bold? boolean
---@field align? string
---@field width? number

---Reads a PNG or JPEG file. Paths and the capability `fs.read` are as in `fs`. A picture that is drawn larger is smooth, unless `smooth` is false, for pixel art.
---@async
---@param path string
---@param smooth? boolean
---@return Picture?
---@return Error? error
function gpu.load_picture(path, smooth) end

---Creates an empty picture, to `write` into.
---@async
---@param width integer
---@param height integer
---@param smooth? boolean
---@return Picture?
---@return Error? error
function gpu.picture(width, height, smooth) end

---Gives its width and height in pixels.
---@return number[]
function Picture:size() end

---Copies pixels from a buffer of `u8` into the picture or a part of it, from the top row to the bottom: red, green, blue and alpha, each 0 to 255.
---@param from Buffer
---@param x? integer
---@param y? integer
---@param width? integer
---@param height? integer
---@return true?
---@return Error? error
function Picture:write(from, x, y, width, height) end

---Whether it has to be loaded again, because Windows has started the graphics card again, for example after an update of the driver. Until then, nothing is drawn for it.
---@return boolean
function Picture:is_lost() end

---Reads a compiled pixel shader, a `.dxil` file. `lunette doc shader` writes the file that it includes, which says how to make one. Paths and the capability `fs.read` are as in `fs`. A shader is a program for the graphics card: one that never ends stops the screen of the whole PC for about two seconds.
---@async
---Needs the capability `gpu.shaders`.
---@param path string
---@return Shader?
---@return Error? error
function gpu.load_shader(path) end

---Whether it has to be loaded again, as `Picture:is_lost`. What it should draw is left out until then.
---@return boolean
function Shader:is_lost() end

---Gives the width and the height of the canvas.
---@return number[]
function Painter:size() end

---Remembers the place, `alpha`, the clip and the shader, until `pop`. At most 64 in each other.
function Painter:push() end

---Goes back to what the last `push` has remembered.
function Painter:pop() end

---Everything after this is drawn there.
---@param x number
---@param y number
function Painter:move(x, y) end

---Turns everything after this clockwise, around the place of `move`.
---@param degrees number
function Painter:rotate(degrees) end

---Makes everything after this larger. With one number in both directions.
---@param x number
---@param y? number
function Painter:scale(x, y) end

---How much of everything after this is seen, from 0 to 1. Multiplies the one that there is.
---@param alpha number
function Painter:alpha(alpha) end

---Nothing after this is drawn outside of the rectangle, until `pop`. It cannot be rotated.
---@param x number
---@param y number
---@param width number
---@param height number
function Painter:clip(x, y, width, height) end

---Everything after this gets its colors from the shader, until `pop` or the next `shader`. `values` are up to 16 numbers for it. Without a shader, everything has its own colors again.
---@param shader? Shader
---@param values? number[]
function Painter:shader(shader, values) end

---Draws a rectangle, with round corners if there is a `radius`. With `line`, only its edge, that thick.
---@param x number
---@param y number
---@param width number
---@param height number
---@param color string
---@param radius? number
---@param line? number
function Painter:rect(x, y, width, height, color, radius, line) end

---Draws a circle around a place. With `line`, only its edge, that thick.
---@param x number
---@param y number
---@param radius number
---@param color string
---@param line? number
function Painter:circle(x, y, radius, color, line) end

---Draws a line, 1 wide if nothing else is said.
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
---@param color string
---@param width? number
function Painter:line(x1, y1, x2, y2, color, width) end

---Fills a polygon with 3 to 1,000 points: x and y of the first one, x and y of the second one, and so on.
---@param points number[]
---@param color string
function Painter:polygon(points, color) end

---Draws a picture, in its own size if nothing else is said.
---@param picture Picture
---@param x number
---@param y number
---@param width? number
---@param height? number
---@param options? PictureOptions
function Painter:picture(picture, x, y, width, height, options) end

---Writes a text below `y`. One that stays the same costs as little as a rectangle.
---@param text string
---@param x number
---@param y number
---@param color string
---@param options? TextOptions
function Painter:text(text, x, y, color, options) end

---Arranges and draws boxes that contain others, texts and pictures, in this part of the canvas, or in all of it. Gives the places of those with an `id`, to draw something there. At most 2,000 boxes.
---@param box Box
---@param x? number
---@param y? number
---@param width? number
---@param height? number
---@return table<string, Place>
function Painter:layout(box, x, y, width, height) end

---Gives the width and the height that a text needs.
---@param text string
---@param options? TextOptions
---@return number[]
function Painter:text_size(text, options) end

---Talks to HID devices, such as controllers, buttons, displays and sensors.
hid = {}

---@class Hid
local Hid = {}

---Closes it. Closing it again does nothing.
function Hid:close() end

---`id` is made of the numbers of maker and product. `usage_page` and `usage` say what it is for, by the tables of usb.org. The sizes are those of its longest reports, with the byte for their number.
---@class HidDevice
---@field id string
---@field name string
---@field usage_page integer
---@field usage integer
---@field input_size integer
---@field output_size integer
---@field feature_size integer

---Lists the HID devices of this PC. One that does several things appears several times with the same id.
---@async
---@return HidDevice[]?
---@return Error? error
function hid.devices() end

---Opens a device by its id, such as `046d:c52b`. `hid.open` in app.toml has to list it. The other two choose one of several with the same id. Windows keeps keyboards and mice for itself.
---@async
---@param id string
---@param usage_page? integer
---@param usage? integer
---@return Hid?
---@return Error? error
function hid.open(id, usage_page, usage) end

---Waits for a report. Its first byte is its number, or 0 if the device has only one kind.
---@async
---@param timeout? number
---@return string?
---@return Error? error
function Hid:read(timeout) end

---Sends a report, which begins with its number. Bytes that are missing at the end are 0.
---@async
---@param report string
---@param timeout? number
---@return true?
---@return Error? error
function Hid:write(report, timeout) end

---Reads a feature report, which many devices have for their settings.
---@async
---@param number? integer
---@return string?
---@return Error? error
function Hid:feature(number) end

---Writes a feature report, which begins with its number.
---@async
---@param report string
---@return true?
---@return Error? error
function Hid:set_feature(report) end

---The text format of web services and of many programs.
json = {}

---Turns JSON into values of Lua. `null` becomes `nil`, so it is missing in a table.
---@param text string
---@return any?
---@return Error? error
function json.parse(text) end

---Turns a value into JSON on one line, with the keys sorted. A table is a list or has texts as keys; an empty one becomes `{}`.
---@param value? any
---@return string
function json.write(value) end

---Messages for the developer, on standard error.
log = {}

---Logs something worth knowing.
---@param message string
function log.info(message) end

---Logs something that is probably wrong.
---@param message string
function log.warn(message) end

---Logs something that failed.
---@param message string
function log.error(message) end

---The web.
net = {}

---`method` is GET unless you set it. `timeout` is for everything together, 30 seconds unless you set it.
---@class FetchOptions
---@field method? string
---@field headers? table<string, string>
---@field body? string
---@field timeout? number

---`ok` is true for a status from 200 to 299. `url` is where the answer came from in the end. The names of `headers` are in lower case. `body` can have up to 64 MB.
---@class Response
---@field status integer
---@field ok boolean
---@field url string
---@field headers table<string, string>
---@field body string

---Asks a web server. `net.http` in app.toml has to list its host. An answer such as 404 is no error: see `ok`. Redirects are followed if their hosts are listed too.
---@async
---@param url string
---@param options? FetchOptions
---@return Response?
---@return Error? error
function net.fetch(url, options) end

---Messages that appear in the corner of the screen and stay in the notification center.
notification = {}

---Shows a notification of Windows. The first one also enters the app in `HKCU\Software\Classes\AppUserModelId` of the registry, or Windows would not show it.
---@async
---Needs the capability `notification.show`.
---@param title string
---@param text? string
---@return true?
---@return Error? error
function notification.show(title, text) end

---Talks to other programs on this PC, such as WMStack, brim and termica.
pipe = {}

---@class Pipe
local Pipe = {}

---Closes it. Closing it again does nothing.
function Pipe:close() end

---Connects to a program that listens at a named pipe. `pipe.connect` in app.toml has to list it. For `wmstack` it also finds `wmstack-1`, where 1 is the number of the session of this user.
---@async
---@param name string
---@return Pipe?
---@return Error? error
function pipe.connect(name) end

---Sends text as it is. Most programs expect a line break at its end.
---@async
---@param text string
---@param timeout? number
---@return true?
---@return Error? error
function Pipe:write(text, timeout) end

---Waits for a whole line and gives it without its line break. When the other program has gone, the error has the code `closed`. After `timeout` nothing is lost: the next call goes on.
---@async
---@param timeout? number
---@return string?
---@return Error? error
function Pipe:read_line(timeout) end

---Battery, sleep and shutting down.
power = {}

---@class Awake
local Awake = {}

---Closes it. Closing it again does nothing.
function Awake:close() end

---`saver` is true while Windows saves energy. Without a battery the last three are missing. `seconds` is how long it will last, if Windows knows.
---@class PowerStatus
---@field plugged_in boolean
---@field saver boolean
---@field charging? boolean
---@field percent? integer
---@field seconds? integer

---Tells about the battery and the power supply.
---@return PowerStatus
function power.status() end

---Keeps the PC from going to sleep until the result is closed, and with `display` also the screen on. `powercfg /requests` shows the reason.
---Needs the capability `power.keep_awake`.
---@param reason string
---@param display? boolean
---@return Awake?
---@return Error? error
function power.keep_awake(reason, display) end

---Locks the PC.
---@async
---Needs the capability `power.control`.
---@return true?
---@return Error? error
function power.lock() end

---Puts the PC to sleep. Goes on when it has woken up.
---@async
---Needs the capability `power.control`.
---@return true?
---@return Error? error
function power.sleep() end

---Signs the user out. Programs can ask to save first, here and with the next two.
---@async
---Needs the capability `power.control`.
---@return true?
---@return Error? error
function power.sign_out() end

---Restarts the PC.
---@async
---Needs the capability `power.control`.
---@return true?
---@return Error? error
function power.restart() end

---Shuts the PC down.
---@async
---Needs the capability `power.control`.
---@return true?
---@return Error? error
function power.shut_down() end

---Other programs.
process = {}

---`folder` is where the program runs, `input` is what it reads, and `timeout` ends it after so many seconds.
---@class RunOptions
---@field folder? string
---@field input? string
---@field timeout? number

---`code` is 0 if all went well, for most programs. `output` can have up to 64 MB. Of what the program wrote to standard error, `errors` has the first 64 KB.
---@class RunResult
---@field code integer
---@field output string
---@field errors string

---A program that is running.
---@class ProcessInfo
---@field id integer
---@field name string
---@field parent integer

---Runs a program without a window until it ends. If the task is closed, the program ends too. `process.run` in app.toml has to list it. Quotes are not needed: each argument arrives as it is.
---@async
---@param program string
---@param arguments? string[]
---@param options? RunOptions
---@return RunResult?
---@return Error? error
function process.run(program, arguments, options) end

---Starts a program that goes on by itself, and gives its process id. Needs `process.run`.
---@async
---@param program string
---@param arguments? string[]
---@param folder? string
---@return integer?
---@return Error? error
function process.start(program, arguments, folder) end

---Opens a website or a new mail in the program that the user has chosen for it.
---@async
---Needs the capability `process.open`.
---@param url string
---@return true?
---@return Error? error
function process.open(url) end

---Says which programs are running.
---@async
---Needs the capability `process.list`.
---@return ProcessInfo[]?
---@return Error? error
function process.list() end

---Ends a program at once. It cannot save anything.
---@async
---Needs the capability `process.stop`.
---@param id integer
---@return true?
---@return Error? error
function process.stop(id) end

---Talks to devices at serial ports, also those that come with USB or Bluetooth.
serial = {}

---@class Serial
local Serial = {}

---Closes it. Closing it again does nothing.
function Serial:close() end

---`description` is what Windows calls it, such as `USB Serial Port (COM3)`, or empty.
---@class SerialPort
---@field name string
---@field description string

---Without them: 115200 baud, 8 data bits, no parity, 1 stop bit, no flow control. `parity` is `none`, `odd`, `even`, `mark` or `space`. `flow` is `none`, `xonxoff`, `rtscts` or `dsrdtr`. `dtr` and `rts` say whether these lines are on at first.
---@class SerialOptions
---@field baud? integer
---@field data_bits? integer
---@field parity? string
---@field stop_bits? number
---@field flow? string
---@field dtr? boolean
---@field rts? boolean

---The lines of the device.
---@class SerialSignals
---@field cts boolean
---@field dsr boolean
---@field ring boolean
---@field carrier boolean

---Lists the serial ports of this PC.
---@async
---@return SerialPort[]
function serial.ports() end

---Opens a port such as `COM3`. `serial.open` in app.toml has to list it. Only one program can have it at a time.
---@async
---@param name string
---@param options? SerialOptions
---@return Serial?
---@return Error? error
function serial.open(name, options) end

---Sends bytes as they are, and waits until they are sent.
---@async
---@param text string
---@param timeout? number
---@return true?
---@return Error? error
function Serial:write(text, timeout) end

---Waits until something arrives and gives what is there, at most `count` bytes. When the device was pulled out, the error has the code `closed`.
---@async
---@param count? integer
---@param timeout? number
---@return string?
---@return Error? error
function Serial:read(count, timeout) end

---Waits for a whole line and gives it without its line break. After `timeout` nothing is lost: the next call goes on.
---@async
---@param timeout? number
---@return string?
---@return Error? error
function Serial:read_line(timeout) end

---Switches `dtr`, `rts` or `break`. Many boards start again when `dtr` changes.
---@param line string
---@param on boolean
---@return true?
---@return Error? error
function Serial:set_line(line, on) end

---Says what the device does with its lines.
---@return SerialSignals?
---@return Error? error
function Serial:signals() end

---The PC and how it is set up.
system = {}

---@class Meter
local Meter = {}

---Closes it. Closing it again does nothing.
function Meter:close() end

---A monitor, in pixels. The part that the taskbar leaves free begins with `work_`. `scale` is 1.5 for 150%.
---@class Monitor
---@field name string
---@field is_primary boolean
---@field scale number
---@field x integer
---@field y integer
---@field width integer
---@field height integer
---@field work_x integer
---@field work_y integer
---@field work_width integer
---@field work_height integer

---`build` is the version of Windows: 22000 and later is Windows 11. `language` is such as `en-US`. Without `has_animations`, everything should change at once: the user has turned them off.
---@class SystemInfo
---@field build integer
---@field language string
---@field is_dark boolean
---@field is_high_contrast boolean
---@field processors integer
---@field has_animations boolean

---`cpu` is from 0 to 1, for all processors together, and `cores` for each one. `memory` is what is in use, in bytes. The others are bytes per second: of all drives that are built in, and of all network adapters.
---@class Reading
---@field cpu number
---@field cores number[]
---@field memory integer
---@field memory_total integer
---@field disk_read number
---@field disk_written number
---@field received number
---@field sent number

---Lists the monitors.
---@return Monitor[]
function system.monitors() end

---Tells what Windows is set to.
---@return SystemInfo
function system.info() end

---Seconds since the user has last used the keyboard or the mouse.
---@return number
function system.idle() end

---Starts to measure how busy the PC is. Each meter counts for itself, so two parts of an app do not disturb each other.
---@return Meter
function system.meter() end

---Tells about the time since the last `read`, or since the meter was made. Within a tenth of a second, it is the same reading again. Takes about 2 ms, so once a second costs nothing that can be measured.
---@return Reading
function Meter:read() end

---Waiting and measuring.
time = {}

---`weekday` is 1 for Monday and 7 for Sunday. The texts are in the language of the user, and as Windows is set to write them: `short_time` is such as `17:05` or `5:05 PM`.
---@class Date
---@field year integer
---@field month integer
---@field day integer
---@field hour integer
---@field minute integer
---@field second integer
---@field weekday integer
---@field month_name string
---@field weekday_name string
---@field long_date string
---@field short_time string

---Waits at least this long. Windows adds up to 16 ms.
---@async
---@param seconds number
function time.sleep(seconds) end

---Seconds since some moment in the past. Never goes back, so it is right for measuring.
---@return number
function time.now() end

---Seconds since 1970, by the clock of the PC, which can be changed.
---@return number
function time.unix() end

---The date and time where the user is, now or at a time as `unix` gives it.
---@param seconds? number
---@return Date
function time.date(seconds) end

---Windows with controls. The functions in the options, such as `on_click`, run as tasks, so they can wait.
ui = {}

---@class Control
local Control = {}

---Closes it. Closing it again does nothing.
function Control:close() end

---@class Icon
local Icon = {}

---Closes it. Closing it again does nothing.
function Icon:close() end

---@class Window
local Window = {}

---Closes it. Closing it again does nothing.
function Window:close() end

---Sizes are in units of 1/96 inch, without the frame. Without them, the window is as large as it needs to be. `padding` is the space around all controls, 16 if nothing else is said: 0 lets a canvas fill the window. With `on_close`, the window does not close by itself when the user wants that: call `close`. The items of `menus` are at the top, each with `items`.

`x` and `y` are where its left top corner is, in pixels as `system.monitors` tells them. Without them it is in the middle. One that would be on no monitor comes to the nearest one. `on_move` gets both after the user has moved it.

With `frame = false` it has no title and no border, and `radius` makes its corners round. The user moves it by any place where no control is. A `background` such as `#10182080` lets half of what is behind it through, and decides whether texts are light or dark; a contrast theme of Windows ignores it. `layer` is "normal", "top" for above all others, or "desktop" for behind them: there it stays when Windows shows the desktop, and it does not take the keyboard when it opens. `taskbar` is whether the taskbar and Alt+Tab show it, which is so for all but those on the desktop. With `click_through` the mouse reaches what is behind it.

`material` is "pastel" for a surface with a little of the accent color, as all windows have it, or "frost" for what floats above others: what is behind it shows through a little, blurred. That needs `frame = false`, and `radius` is 0, 4 or 8 there, 8 if nothing else is said. Without transparency effects in Windows, frost is opaque.
---@class WindowOptions
---@field title string
---@field width? number
---@field height? number
---@field resizable? boolean
---@field padding? number
---@field on_close? function
---@field menus? MenuItem[]
---@field frame? boolean
---@field x? integer
---@field y? integer
---@field layer? string
---@field taskbar? boolean
---@field click_through? boolean
---@field background? string
---@field radius? number
---@field on_move? function
---@field material? string

---Without a text it is a line. `key` is like "Ctrl+S", "Ctrl+Shift+Z" or "F5", and works everywhere in the window. `items` open next to it.
---@class MenuItem
---@field text? string
---@field key? string
---@field on_click? function
---@field disabled? boolean
---@field checked? boolean
---@field items? MenuItem[]

---`gap` is between the controls, 12 if not given, `padding` around all of them. With `material = "pastel"` the group is opaque, for content in a window of frost: let it reach the edges, with `padding = 0` for the window.
---@class GroupOptions
---@field gap? number
---@field padding? number
---@field scroll? boolean
---@field material? string
---@field width? number
---@field height? number
---@field grow? boolean
---@field disabled? boolean
---@field hidden? boolean
---@field menu? MenuItem[]

---`style` is "plain", "dim", "strong" or "title". `size` is for the text, which has 14 otherwise. `align` is "left", "center" or "right". A contrast theme of Windows decides all colors by itself.
---@class LabelOptions
---@field text string
---@field style? string
---@field size? number
---@field color? string
---@field align? string
---@field width? number
---@field height? number
---@field grow? boolean
---@field disabled? boolean
---@field hidden? boolean
---@field menu? MenuItem[]

---`icon` stands before the text. Without a text there is only the icon, and the button needs a `label`: it appears next to the mouse, and blind users hear it. Enter presses the `default` button from anywhere in the window, and Escape the one for `cancel`.

With `on`, true or false, the button stands for something that is on or off, and has the accent color while it is on. A click does not change that by itself: call `set_on`.
---@class ButtonOptions
---@field text? string
---@field label? string
---@field icon? Icon
---@field on_click? function
---@field on? boolean
---@field default? boolean
---@field cancel? boolean
---@field width? number
---@field height? number
---@field grow? boolean
---@field disabled? boolean
---@field hidden? boolean
---@field menu? MenuItem[]

---`size` is the width and the height, 16 if nothing else is said; icons for more than one size have a file for each. `color` replaces `currentColor` in the file, which otherwise is that of texts. `label` tells blind users what can be seen.
---@class IconOptions
---@field icon Icon
---@field label? string
---@field size? number
---@field color? string
---@field width? number
---@field height? number
---@field grow? boolean
---@field disabled? boolean
---@field hidden? boolean
---@field menu? MenuItem[]

---`on_change` gets whether it is on.
---@class SwitchOptions
---@field text string
---@field on? boolean
---@field on_change? function
---@field width? number
---@field height? number
---@field grow? boolean
---@field disabled? boolean
---@field hidden? boolean
---@field menu? MenuItem[]

---From 0 to 1 if not given. `on_change` gets the value.
---@class SliderOptions
---@field label? string
---@field value? number
---@field min? number
---@field max? number
---@field step? number
---@field on_change? function
---@field width? number
---@field height? number
---@field grow? boolean
---@field disabled? boolean
---@field hidden? boolean
---@field menu? MenuItem[]

---`value` is from 0 to 1.
---@class ProgressOptions
---@field label? string
---@field value? number
---@field color? string
---@field width? number
---@field height? number
---@field grow? boolean
---@field disabled? boolean
---@field hidden? boolean
---@field menu? MenuItem[]

---`value` is from 0 to 1. `text` is in the middle, in letters of this `size`, and `label` tells blind users what it is about. 72 by 72 if nothing else is said.
---@class RingOptions
---@field label? string
---@field text? string
---@field value? number
---@field size? number
---@field color? string
---@field width? number
---@field height? number
---@field grow? boolean
---@field disabled? boolean
---@field hidden? boolean
---@field menu? MenuItem[]

---It has room for `count` values, 60 if nothing else is said. `max` is the value at the top. Without it, the largest one that is shown is there. `label` tells blind users what it is about.
---@class GraphOptions
---@field label? string
---@field values? number[]
---@field count? integer
---@field max? number
---@field bars? boolean
---@field color? string
---@field width? number
---@field height? number
---@field grow? boolean
---@field disabled? boolean
---@field hidden? boolean
---@field menu? MenuItem[]

---`hint` is shown as long as it is empty. Both functions get the text; `on_submit` is for Enter.
---@class InputOptions
---@field label? string
---@field text? string
---@field hint? string
---@field password? boolean
---@field on_change? function
---@field on_submit? function
---@field width? number
---@field height? number
---@field grow? boolean
---@field disabled? boolean
---@field hidden? boolean
---@field menu? MenuItem[]

---For several lines, at most 100,000 characters. `on_change` gets the text.
---@class EditorOptions
---@field label? string
---@field text? string
---@field hint? string
---@field on_change? function
---@field width? number
---@field height? number
---@field grow? boolean
---@field disabled? boolean
---@field hidden? boolean
---@field menu? MenuItem[]

---`on_change` gets the number of the item, from 1. `hint` is shown as long as none is selected.
---@class ChoiceOptions
---@field label? string
---@field items string[]
---@field selected? integer
---@field on_change? function
---@field hint? string
---@field width? number
---@field height? number
---@field grow? boolean
---@field disabled? boolean
---@field hidden? boolean
---@field menu? MenuItem[]

---Both functions get the number of the item, from 1. `on_open` is for a double click and Enter.
---@class ListOptions
---@field label? string
---@field items string[]
---@field selected? integer
---@field on_change? function
---@field on_open? function
---@field width? number
---@field height? number
---@field grow? boolean
---@field disabled? boolean
---@field hidden? boolean
---@field menu? MenuItem[]

---Columns without a width share what is left. With `right`, the texts end at the right, as numbers should.
---@class Column
---@field title string
---@field width? number
---@field right? boolean

---Each row is a list of texts. Both functions get the number of the row, from 1. `on_open` is for a double click and Enter.
---@class TableOptions
---@field label? string
---@field columns Column[]
---@field rows string[][]
---@field selected? integer
---@field on_change? function
---@field on_open? function
---@field width? number
---@field height? number
---@field grow? boolean
---@field disabled? boolean
---@field hidden? boolean
---@field menu? MenuItem[]

---One of the tabs.
---@class Page
---@field title string
---@field controls Control[]

---`on_change` gets the number of the page, from 1.
---@class TabsOptions
---@field pages Page[]
---@field selected? integer
---@field on_change? function
---@field width? number
---@field height? number
---@field grow? boolean
---@field disabled? boolean
---@field hidden? boolean
---@field menu? MenuItem[]

---`on_frame(g, dt)` draws a frame with the `Painter` `g`; `dt` is the time in seconds since the last one, at most 0.1. With `animated = false` it runs only after `redraw` and when the canvas has another size. `label` tells blind users what can be seen. 240 by 160 if nothing else is said.

With `on_key(key, down)` or `on_text(text)` the canvas has the keyboard after a click or Tab, or with `focusable = true`, for `is_down` alone. Keys are named by their place on a keyboard of the USA: `W`, `1`, `Space`, `Left`, `LeftShift`, `F1`, `Num4`. `on_move(x, y, dx, dy)` tells about the mouse, `on_button(button, down, x, y)` about `left`, `right`, `middle`, `back` and `forward`, and `on_wheel(dx, dy)` in notches, to the right and down.
---@class CanvasOptions
---@field label? string
---@field background? string
---@field animated? boolean
---@field focusable? boolean
---@field on_frame? function
---@field on_key? function
---@field on_text? function
---@field on_move? function
---@field on_button? function
---@field on_wheel? function
---@field width? number
---@field height? number
---@field grow? boolean
---@field disabled? boolean
---@field hidden? boolean
---@field menu? MenuItem[]

---`icon` is "none", "info", "warning" or "error". Without `buttons` there is OK.
---@class Question
---@field text string
---@field details? string
---@field title? string
---@field buttons? string[]
---@field icon? string

---Such as `{ name = "Pictures", patterns = { "*.png", "*.jpg" } }`.
---@class FileType
---@field name string
---@field patterns string[]

---`folder` is where it starts, `name` the name of the file at the start.
---@class FileOptions
---@field title? string
---@field folder? string
---@field name? string
---@field types? FileType[]
---@field several? boolean

---Opens a window with controls below each other. The app runs as long as a window is open, also after `main.lua` has ended.
---@param options WindowOptions
---@param controls? Control[]
---@return Window?
---@return Error? error
function ui.window(options, controls) end

---Adds a control below the others.
---@param control Control
function Window:add(control) end

---Changes the title.
---@param title string
function Window:set_title(title) end

---Whether the user has not closed it yet.
---@return boolean
function Window:is_open() end

---Where it is: x, y, width and height in pixels, with its frame. `nil` once it is closed.
---@return integer[]?
function Window:place() end

---Moves its left top corner there. Does not call `on_move`.
---@param x integer
---@param y integer
function Window:move(x, y) end

---Changes the `layer`.
---@param layer string
function Window:set_layer(layer) end

---Whether the mouse goes through it.
---@param on boolean
function Window:set_click_through(on) end

---Replaces the menu that a right click opens where no control has one of its own. Without items there is none.
---@param items? MenuItem[]
function Window:set_menu(items) end

---Puts controls below each other. Those with `grow` share the height that is left.
---@param controls Control[]
---@param options? GroupOptions
---@return Control
function ui.column(controls, options) end

---Puts controls next to each other. Those with `grow` share the width that is left.
---@param controls Control[]
---@param options? GroupOptions
---@return Control
function ui.row(controls, options) end

---Pages, of which one is shown.
---@param options TabsOptions
---@return Control
function ui.tabs(options) end

---Takes the space that is left, or with a size exactly that much.
---@param size? number
---@return Control
function ui.space(size) end

---Text, in as many lines as it needs.
---@param options LabelOptions
---@return Control
function ui.label(options) end

---A button.
---@param options ButtonOptions
---@return Control
function ui.button(options) end

---A drawing. It does nothing by itself.
---@param options IconOptions
---@return Control
function ui.icon(options) end

---Reads an SVG file of at most 1 MB, for any number of controls. Paths and the capability `fs.read` are as in `fs`. `currentColor` in it becomes the color of the text next to it; other colors stay, but not on a `default` or disabled button and in a contrast theme, where all of it has one color. Text, `<style>`, masks, patterns and filters are not drawn, and links need `xlink:href`. A drawing that would take long, as with thousands of groups that use each other, is `invalid`.
---@async
---@param path string
---@return Icon?
---@return Error? error
function ui.load_icon(path) end

---For what is on or off, at once.
---@param options SwitchOptions
---@return Control
function ui.switch(options) end

---A check box, for one of several choices.
---@param options SwitchOptions
---@return Control
function ui.check(options) end

---A number between two others.
---@param options SliderOptions
---@return Control
function ui.slider(options) end

---How much of something is done.
---@param options ProgressOptions
---@return Control
function ui.progress(options) end

---How much of something is used, as a ring.
---@param options? RingOptions
---@return Control
function ui.ring(options) end

---The last values of something, from the left to the right. As a line, or with `bars` as bars.
---@param options? GraphOptions
---@return Control
function ui.graph(options) end

---One line of text from the user.
---@param options InputOptions
---@return Control
function ui.input(options) end

---Many lines of text from the user.
---@param options EditorOptions
---@return Control
function ui.editor(options) end

---One of several items, which open as a menu.
---@param options ChoiceOptions
---@return Control
function ui.choice(options) end

---Items below each other, of which one can be selected.
---@param options ListOptions
---@return Control
function ui.list(options) end

---Rows with columns, of which one can be selected.
---@param options TableOptions
---@return Control
function ui.table(options) end

---An area that a function draws with the GPU, up to once for each refresh of the screen. The first one loads the driver, which takes about 100 MB.
---@param options? CanvasOptions
---@return Control
function ui.canvas(options) end

---Gives what the user has written, or the text or label of any other control.
---@return string
function Control:text() end

---Replaces the text. Like the other functions that change a control, it does not call `on_change`.
---@param text string
function Control:set_text(text) end

---Gives the value of a slider, progress or ring, or the last one of a graph.
---@return number
function Control:value() end

---Moves a slider, progress or ring. The value is limited to what is possible.
---@param value number
function Control:set_value(value) end

---Adds a value at the right end of a graph. The oldest one goes when there is no room.
---@param value number
function Control:push(value) end

---Replaces the values of a graph.
---@param values number[]
function Control:set_values(values) end

---Changes the color of a label, progress, ring, graph or icon. Without one, it is that of the theme.
---@param color? string
function Control:set_color(color) end

---Changes the icon of a button or an icon. Without one, there is none.
---@param icon? Icon
function Control:set_icon(icon) end

---Replaces the `label` of a button.
---@param label string
function Control:set_label(label) end

---Whether a switch or check is on, or a button that was created with `on`.
---@return boolean
function Control:is_on() end

---Turns a switch, a check or such a button on or off.
---@param on boolean
function Control:set_on(on) end

---Gives the number of the item, row or page that is selected, from 1.
---@return integer?
function Control:selected() end

---Selects an item, row or page. Without a number, none.
---@param index? integer
function Control:select(index) end

---Replaces the items of a choice or list.
---@param items string[]
function Control:set_items(items) end

---Replaces the rows of a table.
---@param rows string[][]
function Control:set_rows(rows) end

---Lets another function draw a canvas. One that fails is not called again until `redraw` or this.
---@param run function
function Control:on_frame(run) end

---Whether a canvas is drawn again and again.
---@param on boolean
function Control:set_animated(on) end

---Draws a canvas again soon.
function Control:redraw() end

---Whether a key is down right now, or `MouseLeft`, `MouseRight`, `MouseMiddle`, `MouseBack` or `MouseForward`. For a canvas that has the keyboard.
---@param key string
---@return boolean
function Control:is_down(key) end

---Where the mouse was last seen on a canvas.
---@return number[]
function Control:pointer() end

---Hides the mouse and keeps it for a canvas: `on_move` then tells how far it was moved, without an edge of the screen. Says whether the canvas has it: it needs the keyboard first. Escape gives the mouse back, and so does another window that the user goes to.
---@param on boolean
---@return boolean
function Control:capture_mouse(on) end

---Whether the canvas still has the mouse for itself.
---@return boolean
function Control:is_mouse_captured() end

---Whether the user can use it. For a group, this is about all in it.
---@param disabled boolean
function Control:set_disabled(disabled) end

---Whether it takes up space and is shown.
---@param hidden boolean
function Control:set_hidden(hidden) end

---Lets the keyboard go to it.
function Control:focus() end

---Adds a control at the end of a column or row.
---@param control Control
function Control:add(control) end

---Shows a dialog and gives the number of the button, or `nil` if it was closed. It blocks the window.
---@async
---@param question Question
---@param window? Window
---@return integer?
---@return Error? error
function ui.ask(question, window) end

---Lets the user choose files. Gives their paths, or an empty list. The app may read and write them until it ends, without a capability.
---@async
---@param options? FileOptions
---@param window? Window
---@return string[]?
---@return Error? error
function ui.open_files(options, window) end

---Lets the user choose where to save. Writes nothing itself: `fs.write` may do so then, without a capability.
---@async
---@param options? FileOptions
---@param window? Window
---@return string?
---@return Error? error
function ui.save_file(options, window) end

---Lets the user choose a folder. The app may read and write what is in it until it ends, without a capability.
---@async
---@param options? FileOptions
---@param window? Window
---@return string?
---@return Error? error
function ui.choose_folder(options, window) end
