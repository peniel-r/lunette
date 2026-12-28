-- Brings songs and covers from the server. Only the song that plays and the next one are kept, as files
local mp3 = require "mp3"
local server = require "server"

local FOLDER = "data/songs"
local PLAYABLE = { mp3 = true, m4a = true, aac = true, flac = true, wma = true, wav = true }
local MOST = 60e6 -- Bytes. An answer can have 64 MB
local RATES = { 320, 256, 192, 160, 128, 96, 64 }

local songs = {}
local loads = {}   -- By path: the song, and the task that loads it
local refused = {} -- By id: those that Windows cannot read as they are

local function path_of(song, converted)
    local id = song.id:gsub("%W", "_")
    return ("%s/%s%s"):format(FOLDER, id, converted and "-converted.mp3" or "." .. (song.suffix or "mp3"):gsub("%W", ""))
end

local function needs_converting(song)
    return not PLAYABLE[song.suffix or ""] or (song.size or 0) > MOST or refused[song.id] or false
end

local function rate_for(song)
    for _, rate in ipairs(RATES) do
        if (song.duration or 0) * rate * 125 < MOST then return rate end
    end
    return RATES[#RATES]
end

-- Gives a table with `sound`, or with `problem`
local function load(song, converted)
    local query = { id = song.id, format = converted and "mp3" or "raw", maxBitRate = converted and rate_for(song) or 0 }
    local body, problem = server.load("stream", query, converted and 900 or 300) -- A mix of an hour takes minutes
    if not body then return { problem = problem } end
    local path = path_of(song, converted)
    local ok, unsaved = fs.write(path, body)
    if not ok then return { problem = "The song cannot be saved: " .. unsaved.message } end
    local sound = audio.load(path, { stream = true })
    if not sound then return { problem = "Windows cannot play this file.", is_unreadable = true } end
    return { sound = sound }
end

-- Several tasks can want the same song, and it is loaded once
local function get(song, converted)
    local path = path_of(song, converted)
    local entry = loads[path]
    if not entry then
        entry = { song = song, task = async.start(load, song, converted) }
        loads[path] = entry
    end
    local ok, result = pcall(entry.task.wait, entry.task)
    if not ok then return { problem = "It was stopped." } end               -- By `keep`
    if not result.sound and loads[path] == entry then loads[path] = nil end -- The next one tries again
    return result
end

-- A sound, or nil and what the user should know
function songs.sound(song)
    local converted = needs_converting(song)
    local result = get(song, converted)
    if result.is_unreadable and not converted then
        refused[song.id] = true
        result = get(song, true)
    end
    return result.sound, result.problem
end

-- The same, but it begins after so many seconds. nil without a problem: the song is over by then
function songs.sound_after(song, seconds)
    if seconds <= 0 then return songs.sound(song) end
    local converted = needs_converting(song) or song.suffix ~= "mp3"
    local result = get(song, converted)
    if not result.sound then return nil, result.problem end
    local data, problem = fs.read(path_of(song, converted))
    if not data then return nil, problem.message end
    local rest = mp3.after(data, seconds)
    if not rest then return nil end
    local path = FOLDER .. "/part.mp3"
    local ok, unsaved = fs.write(path, rest)
    if not ok then return nil, unsaved.message end
    local sound = audio.load(path, { stream = true })
    if not sound then return nil, "Windows cannot play this file from there." end
    return sound
end

-- Forgets all songs but these
function songs.keep(...)
    local wanted = {}
    for _, song in pairs { ... } do wanted[song.id] = true end
    for path, entry in pairs(loads) do
        if not wanted[entry.song.id] then
            loads[path] = nil
            entry.task:close()
            async.start(fs.remove, path)
        end
    end
end

-- At the start, for what is left from the last time
function songs.prepare()
    assert(fs.create_folder(FOLDER))
    for _, file in ipairs(fs.list(FOLDER) or {}) do fs.remove(FOLDER .. "/" .. file.name) end
end

-- ---- Covers

local LETTERS = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"

local function base64(data)
    local parts = {}
    for i = 1, #data, 3 do
        local a, b, c = data:byte(i, i + 2)
        local bits = a << 16 | (b or 0) << 8 | (c or 0)
        for j = 0, 3 do
            local at = (bits >> (18 - 6 * j) & 63) + 1
            parts[#parts + 1] = (j == 2 and not b or j == 3 and not c) and "=" or LETTERS:sub(at, at)
        end
    end
    return table.concat(parts)
end

local last_id, last_icon

-- An icon, or nil. A form shows SVG and nothing else, but that can have a photo in it. A canvas would need 100 MB
function songs.cover(song)
    local id = song.coverArt
    if not id then return nil end
    if id == last_id then return last_icon end
    local body = server.load("getCoverArt", { id = id, size = 300 })
    local kind = body and (body:sub(1, 3) == "\xFF\xD8\xFF" and "jpeg" or body:sub(1, 4) == "\x89PNG" and "png")
    if not kind or #body > 700000 then return nil end
    local path = ("%s/%s.svg"):format(FOLDER, id:gsub("%W", "_"))
    local ok = fs.write(path, ([[<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink"
viewBox="0 0 300 300"><clipPath id="c"><rect width="300" height="300" rx="19"/></clipPath><image width="300" height="300"
clip-path="url(#c)" xlink:href="data:image/%s;base64,%s"/></svg>]]):format(kind, base64(body)))
    local icon = ok and ui.load_icon(path) or nil
    fs.remove(path)
    if icon then last_id, last_icon = id, icon end
    return icon
end

return songs
