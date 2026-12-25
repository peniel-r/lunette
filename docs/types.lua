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

---Files and folders. A path starts with a drive such as `C:/`, a server, or one of these names: `data` for files of the app itself, `app` for the folder of the app, `temp`, `home`, `desktop`, `documents`, `downloads`, `music`, `pictures`, `videos`. An app may always use `data`, and read `app`.
fs = {}

---A file or folder. `modified` is in seconds since 1970, as `time.unix`.
---@class FileInfo
---@field name string
---@field size integer
---@field modified number
---@field is_folder boolean
---@field is_link boolean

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

---Gives the full path of Windows for `documents/notes.txt`, for other programs.
---@param path string
---@return string?
---@return Error? error
function fs.path(path) end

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

---The PC and how it is set up.
system = {}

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

---`build` is the version of Windows: 22000 and later is Windows 11. `language` is such as `en-US`.
---@class SystemInfo
---@field build integer
---@field language string
---@field is_dark boolean
---@field is_high_contrast boolean
---@field processors integer

---Lists the monitors.
---@return Monitor[]
function system.monitors() end

---Tells what Windows is set to.
---@return SystemInfo
function system.info() end

---Seconds since the user has last used the keyboard or the mouse.
---@return number
function system.idle() end

---Waiting and measuring.
time = {}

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
