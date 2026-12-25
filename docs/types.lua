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
