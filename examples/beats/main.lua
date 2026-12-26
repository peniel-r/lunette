-- lunette run examples/beats
-- A drum machine. A script mixes every sample itself and writes them into a stream, so the beat is exact, no matter how
-- long a turn of a task takes. Click to set a beat, Space starts and stops
local drums = require "drums"

local STEPS = 16
local LEFT, TOP = 84, 12
local COLORS = { "#ff6b6b", "#ffb454", "#ffe066", "#5fd38d", "#3ecfcf", "#5cb8ff", "#a78bfa", "#f08bd0" }

local pattern = {} -- pattern[drum][step] is whether it plays
for i, text in ipairs {
    "x...x...x...x...", "....x.......x...", "............x..x", "x.x.x.x.x.x.x...",
    "..............x.", "..........x.....", "x..x..x.........", "..........x..x..",
} do
    pattern[i] = {}
    for step = 1, STEPS do pattern[i][step] = text:sub(step, step) == "x" end
end

local tempo = 112
local window, canvas, play
local stream -- As long as it plays
local queue = {} -- When each step is heard, in seconds of the stream

-- ---- Sound

-- Gives a function that mixes one step after the other. Each call returns a buffer
local function mixer()
    local voices, step = {}, 0
    return function()
        step = step % STEPS + 1
        for i, drum in ipairs(drums) do
            if pattern[i][step] then voices[#voices + 1] = { samples = drum.samples, at = 0 } end
        end
        local count = drums.rate * 60 // (tempo * 4) | 0
        local mixed = table.create(count)
        for i = 1, count do mixed[i] = 0 end
        for v = #voices, 1, -1 do
            local voice = voices[v]
            local samples, at = voice.samples, voice.at
            for i = 1, math.min(count, #samples - at) do mixed[i] = mixed[i] + samples[at + i] end
            voice.at = at + count
            if voice.at >= #samples then table.remove(voices, v) end
        end
        local out = assert(buffer.new("f32", count))
        for i = 1, count do
            local x = mixed[i] * 0.5
            out:set(i, x / (1 + math.abs(x))) -- Soft at the edge, instead of clipping
        end
        return out, step, count / drums.rate
    end
end

local function run()
    local problem
    stream, problem = audio.stream { rate = drums.rate, seconds = 0.3 }
    if not stream then return ui.ask({ text = "There is no sound", details = problem.message, icon = "error" }, window) end
    local mine, mix, written = stream, mixer(), 0
    queue = {}
    canvas:set_animated(true)
    play:set_text("Stop")
    while stream == mine do
        local samples <close>, step, seconds = mix()
        queue[#queue + 1] = { at = written, step = step }
        written = written + seconds
        if not mine:write(samples) then break end -- Waits until there is room
    end
end

local function toggle()
    if not stream then return run() end
    stream:close()
    stream = nil
    canvas:set_animated(false)
    canvas:redraw()
    play:set_text("Play")
end

-- The step that is heard right now, which is not the one that was written last
local function current()
    local voice = stream and stream:voice()
    local now = voice and voice:position()
    while now and queue[2] and queue[2].at <= now do table.remove(queue, 1) end
    return now and queue[1] and queue[1].step
end

-- ---- The grid

local cell, line = 1, 1 -- Sizes, from the last frame

local function draw(g)
    local width, height = table.unpack(g:size())
    local now = current()
    cell, line = (width - LEFT - 12) / STEPS, (height - 2 * TOP) / #drums
    for i, drum in ipairs(drums) do
        local y = TOP + (i - 1) * line
        g:text(drum.name, 12, y + line / 2 - 10, "#b8c0cc", { size = 14 })
        for step = 1, STEPS do
            local x = LEFT + (step - 1) * cell
            local is_on = pattern[i][step]
            local rest = (step - 1) // 4 % 2 == 0 and "#2b303b" or "#232832"
            g:rect(x + 2, y + 2, cell - 4, line - 4, is_on and COLORS[i] or rest, 6)
            if step == now then g:rect(x + 2, y + 2, cell - 4, line - 4, is_on and "#ffffffa0" or "#ffffff20", 6) end
        end
    end
end

local painting -- What the pressed button sets: true, false or nil

local function paint(x, y, is_first)
    local step, i = (x - LEFT) // cell + 1 | 0, (y - TOP) // line + 1 | 0
    if not pattern[i] or step < 1 or step > STEPS then return end
    if is_first then painting = not pattern[i][step] end
    pattern[i][step] = painting
    canvas:redraw()
end

canvas = ui.canvas {
    label = "Beats", width = 720, height = 340, grow = true, animated = false, background = "#15181f",
    on_frame = draw,
    on_button = function(button, down, x, y)
        painting = nil
        if button == "left" and down then paint(x, y, true) end
    end,
    on_move = function(x, y) if painting ~= nil then paint(x, y) end end,
    on_key = function(key, down) if key == "Space" and down then toggle() end end,
}

-- ---- The window

local function export()
    local mix, parts, count = mixer(), {}, 0
    for i = 1, STEPS * 4 do
        parts[i] = mix()
        count = count + parts[i]:count()
        time.sleep(0) -- Others get their turn, also the sound
    end
    local all <close>, at = assert(buffer.new("f32", count)), 1
    for _, part in ipairs(parts) do
        all:copy(part, at)
        at = at + part:count()
        part:close()
    end
    local file, problem = audio.wav(all, { rate = drums.rate })
    local path = file and ui.save_file({ name = "beat.wav", types = { { name = "Sound", patterns = { "*.wav" } } } }, window)
    if path then file, problem = fs.write(path, file) end
    if not file then ui.ask({ text = "The beat was not saved", details = problem.message, icon = "error" }, window) end
end

local speed = ui.label { text = tempo .. " beats per minute", width = 160 }
play = ui.button { text = "Play", width = 90, on_click = function() canvas:focus() toggle() end }
window = assert(ui.window({ title = "Beats" }, {
    canvas,
    ui.row {
        play,
        ui.slider { min = 60, max = 180, step = 1, value = tempo, grow = true, on_change = function(value)
            tempo = math.tointeger(value)
            speed:set_text(tempo .. " beats per minute")
        end },
        speed,
        ui.button { text = "Clear", on_click = function()
            for i = 1, #pattern do for step = 1, STEPS do pattern[i][step] = false end end
            canvas:redraw()
        end },
        ui.button { text = "Save as WAV...", on_click = export },
    },
}))
canvas:focus()
