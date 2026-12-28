-- Lunette plays a sound only from its beginning. But an MP3 file is a chain of short frames that each say how long they
-- are, so one that begins later is made by leaving out those before
local mp3 = {}

local RATES = { 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320 } -- Of version 1, in kbit/s
local LOW_RATES = { 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160 } -- Of versions 2 and 2.5
local SAMPLES = { 44100, 48000, 32000 }

-- How many bytes and seconds the frame at this place has, or nil if there is none
local function frame(data, at)
    local first, second, third = data:byte(at, at + 2)
    if not third or first ~= 0xFF or second & 0xE0 ~= 0xE0 then return nil end
    local version, layer, rate, samples = second >> 3 & 3, second >> 1 & 3, third >> 4, SAMPLES[(third >> 2 & 3) + 1]
    if version == 1 or layer ~= 1 or rate == 0 or rate == 15 or not samples then return nil end
    local is_first = version == 3
    samples = samples >> (is_first and 0 or version == 2 and 1 or 2)
    local size = (is_first and 144000 or 72000) * (is_first and RATES or LOW_RATES)[rate] // samples + (third >> 1 & 1)
    return size, (is_first and 1152 or 576) / samples
end

-- The next place with two frames after each other: a single one can be two bytes of a picture by chance
local function find(data, at)
    at = data:find("\xFF", at, true)
    while at do
        local size = frame(data, at)
        if size and (at + size > #data or frame(data, at + size)) then return at end
        at = data:find("\xFF", at + 1, true)
    end
end

-- What is left of a file after so many seconds, or nil if it is over by then
function mp3.after(data, seconds)
    local at = 1
    if data:sub(1, 3) == "ID3" and #data >= 10 then -- Names and pictures, whose size has 7 bits in each byte
        local a, b, c, d = data:byte(7, 10)
        at = 11 + ((a & 127) << 21 | (b & 127) << 14 | (c & 127) << 7 | (d & 127))
    end
    at = find(data, at)
    local passed = 0
    while at do
        local size, length = frame(data, at)
        if not size then
            at = find(data, at)
        elseif passed + length > seconds then
            return data:sub(at)
        else
            at, passed = at + size, passed + length
        end
    end
end

return mp3
