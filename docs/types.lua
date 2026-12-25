---@meta
-- Written by `lunette doc types`

---@class Error
---@field code string For programs, such as "not_found"
---@field op string What was tried
---@field message string
---@field os integer The number from Windows, or 0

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
