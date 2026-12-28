-- The queue, and the song that plays. Knows nothing of windows: `changed` and `moved` tell about it
local server = require "server"
local songs = require "songs"

local player = {
    queue = {},
    index = 0,                            -- index is 0 without a song
    state = "stopped",                    -- or "loading", "playing", "paused"
    volume = 0.7,
    is_shuffled = false,
    repeats = "off",                      -- or "all" for the queue, "one" for the song
    problem = nil,                        -- What went wrong last, for the user
    changed = function() end,             -- Another song, state or queue
    moved = function() end,               -- Once a second while it plays
}

local FAILURES_MOST = 3 -- In a row, then it is not up to the songs
local FADE = 0.1

local turn = 0               -- Goes up with each start and jump. A task that has waited sees by it that another one came first
local voice, watcher, ticker -- watcher waits for the end of the song
local offset = 0             -- Where in the song the voice began
local heard, is_reported, failures = 0, false, 0
local order = {}             -- The places in the queue as they are played, while it is shuffled

local function find(list, value)
    for i, other in ipairs(list) do
        if other == value then return i end
    end
end

-- All of the queue in a new order, which begins with this place in it if there is one
local function shuffle(first)
    order = {}
    for i = 1, #player.queue do order[i] = i end
    for i = #order, 2, -1 do
        local other = math.random(i)
        order[i], order[other] = order[other], order[i]
    end
    local at = find(order, first)
    if at then order[1], order[at] = order[at], order[1] end
end

-- The place in the queue so many songs further. nil beyond its ends, unless it repeats
local function neighbor(step)
    local count = #player.queue
    if count == 0 then return nil end
    local at = (player.is_shuffled and find(order, player.index) or player.index) + step
    if at < 1 or at > count then
        if player.repeats == "off" then return nil end
        at = (at - 1) % count + 1
    end
    return player.is_shuffled and order[at] or at
end

-- What comes when the song is over
local function following()
    return player.repeats == "one" and player.song() and player.index or neighbor(1)
end

local function loudness() return player.volume ^ 2 end -- Closer to what ears make of it

local function close(task)
    if task then task:close() end
end

local function silence()
    close(watcher)
    close(ticker)
    if voice then voice:stop(FADE) end
    voice, watcher, ticker = nil, nil, nil
end

local function report(song, is_done)
    async.start(server.ask, "scrobble",
        { id = song.id, submission = tostring(is_done), time = math.floor(time.unix() * 1000) })
end

-- Counts in Navidrome once half of it was heard, or 4 minutes
local function tick()
    while true do
        player.moved()
        time.sleep(1)
        heard, failures = heard + 1, 0
        local song = player.song()
        if song and not is_reported and heard >= math.min((song.duration or 0) / 2, 240) then
            is_reported = true
            report(song, true)
        end
    end
end

local start

local function ended()
    if heard == 0 then failures = failures + 1 end -- Or one without a sound could repeat many times in a second
    start(failures < FAILURES_MOST and following() or nil)
end

local function play(sound, from)
    silence()
    local problem
    voice, problem = sound:play { volume = loudness() }
    offset = from
    if not voice then
        player.state, player.problem = "stopped", problem.message
        return
    end
    local mine = voice
    watcher = async.start(function()
        mine:wait()
        voice, watcher = nil, nil -- Or it would close itself
        ended()
    end)
    player.state, player.problem = "playing", nil
    ticker = async.start(tick)
end

function player.song() return player.queue[player.index] end

function player.position()
    local at = voice and voice:position()
    local song = player.song()
    return at and song and math.min(offset + at, song.duration or math.huge) or 0
end

local function stop()
    turn = turn + 1
    silence()
    player.state = "stopped"
end

-- Plays the one at this place in the queue. Without one it goes back to the first and stops
function start(index)
    stop()
    local mine = turn
    if not player.queue[index] then
        player.index = player.is_shuffled and order[1] or #player.queue > 0 and 1 or 0
        failures = 0
        songs.keep(player.song())
        return player.changed()
    end
    local song = player.queue[index]
    player.index, player.state, player.problem = index, "loading", nil
    heard, is_reported = 0, false
    songs.keep(song, player.queue[following()])
    player.changed()
    local sound, problem = songs.sound(song)
    if mine ~= turn then return end
    if not sound then
        failures = failures + 1
        if failures < FAILURES_MOST and neighbor(1) then return start(neighbor(1)) end
        failures = 0
        player.state, player.problem = "stopped", problem
        return player.changed()
    end
    play(sound, 0)
    player.changed()
    report(song, false)
    local next_one = player.queue[following()] -- Ready before it is needed
    if next_one then songs.sound(next_one) end
end

-- The user chooses one from the queue. What has not been played yet still comes after it
function player.go(index)
    local at = player.is_shuffled and index ~= player.index and find(order, index)
    if at then
        table.remove(order, at)
        table.insert(order, (find(order, player.index) or 0) + 1, index)
    end
    failures = 0
    start(index)
end

function player.toggle()
    if player.state == "playing" then
        close(ticker)
        ticker = nil
        voice:pause()
        player.state = "paused"
    elseif player.state == "paused" then
        voice:resume()
        player.state = "playing"
        ticker = async.start(tick)
    elseif player.state == "loading" then
        stop()
    else
        failures = 0
        return start(math.max(player.index, 1))
    end
    player.changed()
end

-- Another song also while one repeats
function player.has_next() return neighbor(1) ~= nil end

function player.next()
    failures = 0
    if neighbor(1) then start(neighbor(1)) end
end

-- Back to its beginning first, as everywhere
function player.previous()
    failures = 0
    if neighbor(-1) and player.position() < 3 then
        start(neighbor(-1))
    elseif player.song() then
        start(player.index)
    end
end

function player.seek(seconds)
    if player.state ~= "playing" and player.state ~= "paused" then return end
    turn, failures = turn + 1, 0
    local mine = turn
    local sound, problem = songs.sound_after(player.song(), seconds)
    if mine ~= turn then return end
    if sound then
        local was_paused = player.state == "paused"
        play(sound, seconds)
        if was_paused and voice then player.toggle() end
    elseif problem then
        player.problem = problem
    else
        return start(following())
    end
    player.moved()
    player.changed()
end

function player.set_volume(volume)
    player.volume = volume
    if voice then voice:set_volume(loudness(), FADE) end
end

-- ---- The queue

-- Without a place to begin, a shuffled queue begins anywhere
function player.play_all(list, first)
    player.queue, player.index, failures = table.move(list, 1, #list, 1, {}), 0, 0
    if player.is_shuffled then shuffle(first) end
    start(first or player.is_shuffled and order[1] or 1)
end

local function load_next()
    local next_one = player.queue[following()]
    songs.keep(player.song(), next_one)
    if next_one and player.state == "playing" then songs.sound(next_one) end
end

function player.set_shuffled(is_shuffled)
    player.is_shuffled = is_shuffled
    if is_shuffled then shuffle(player.index) end
    player.changed()
    load_next()
end

function player.set_repeats(repeats)
    player.repeats = repeats
    player.changed()
    load_next()
end

function player.add(list)
    for _, song in ipairs(list) do
        player.queue[#player.queue + 1] = song
        if player.is_shuffled then
            table.insert(order, math.random((find(order, player.index) or 0) + 1, #order + 1), #player.queue)
        end
    end
    if player.index == 0 and #list > 0 then player.index = player.is_shuffled and order[1] or 1 end
    player.changed()
    load_next()
end

function player.remove(index)
    if not player.queue[index] then return end
    local after = neighbor(1)
    after = after ~= index and after or nil
    table.remove(player.queue, index)
    local places = {}
    for _, place in ipairs(order) do
        if place ~= index then places[#places + 1] = place > index and place - 1 or place end
    end
    order = places
    if index == player.index then
        after = after and after > index and after - 1 or after
        if player.state == "playing" or player.state == "loading" then return start(after) end
        stop()
        player.index = after or #player.queue
    elseif index < player.index then
        player.index = player.index - 1
    end
    player.changed()
    load_next()
end

function player.clear()
    stop()
    player.queue, player.index, player.problem, order = {}, 0, nil, {}
    songs.keep()
    player.changed()
end

return player
