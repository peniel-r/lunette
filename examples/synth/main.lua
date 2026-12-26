-- lunette run examples/synth
-- A keyboard for the row A to K, with W E T Y U for the black keys. It plays a tone, or what the microphone has heard
local RATE = 48000
local KEYS = { "A", "W", "S", "E", "D", "F", "T", "G", "Y", "H", "U", "J", "K" } -- From C to C
local BLACK = { [2] = 1, [4] = 2, [7] = 4, [9] = 5, [11] = 6 } -- After which white key each one lies
local ATTACK, RELEASE = 0.01, 0.25

local index_of = {}
for i, key in ipairs(KEYS) do index_of[key] = i end

-- ---- Sounds. One is enough: the speed makes the other notes

local function make_tone()
    local count = RATE // 262 * 262 -- Whole waves of the deepest C, so that the loop has no seam
    local samples = buffer.new("f32", count)
    for i = 1, count do
        local x = (i - 1) * 262 / count * 2 * math.pi
        samples:set(i, (math.sin(x) + math.sin(2 * x) * 0.4 + math.sin(3 * x) * 0.2 + math.sin(5 * x) * 0.1) * 0.25)
    end
    return assert(audio.sound(samples, { rate = RATE }))
end

local tone, recorded = make_tone(), nil
local samples, voices = nil, {}
local volume = 0.6
local canvas, status
local width, height = 1, 1 -- Of the canvas, from the last frame

local function press(index)
    if voices[index] then return end
    local voice, err = (recorded or tone):play { loop = not recorded, volume = 0, speed = 2 ^ ((index - 1) / 12) }
    if not voice then status:set_text(err.message) return end
    voice:set_volume(volume, ATTACK)
    voices[index] = voice
    canvas:redraw()
end

local function release(index)
    if voices[index] then voices[index]:stop(RELEASE) end
    voices[index] = nil
    canvas:redraw()
end

-- ---- Drawing

local function draw(g)
    width, height = table.unpack(g:size())
    local top, white = 90, width / 8
    if samples then -- What was recorded, as a line of peaks
        local step = samples:count() // math.floor(width / 3)
        for x = 0, width // 3 - 1 do
            local most = 0
            for i = 1, step, 40 do most = math.max(most, math.abs(samples:get(x * step + i))) end
            local size = math.max(1, math.min(1, most * 3) * 70)
            g:rect(x * 3, 45 - size / 2, 2, size, "#7fd4ff")
        end
    else
        for x = 0, width - 4, 4 do
            local a = x / width * 6 * math.pi
            g:circle(x, 45 + (math.sin(a) + math.sin(2 * a) * 0.4 + math.sin(3 * a) * 0.2) * 22, 1.5, "#7fd4ff")
        end
    end
    local place = 0
    for i, key in ipairs(KEYS) do
        if not BLACK[i] then
            g:rect(place * white + 1, top, white - 2, height - top, voices[i] and "#7fd4ff" or "#f2f2f2", 4)
            g:text(key, (place + 0.5) * white, height - 34, "#555555", { align = "center" })
            place = place + 1
        end
    end
    for i, after in pairs(BLACK) do
        g:rect((after - 0.3) * white, top, white * 0.6, (height - top) * 0.6, voices[i] and "#3aa0d8" or "#1b1b1b", 4)
        g:text(KEYS[i], after * white, top + (height - top) * 0.6 - 30, "#bbbbbb", { align = "center" })
    end
end

local function key_at(x, y)
    local white = width / 8
    if y < 90 then return nil end
    for i, after in pairs(BLACK) do
        if math.abs(x - after * white) < white * 0.3 and y < 90 + (height - 90) * 0.6 then return i end
    end
    local place = 0
    for i = 1, #KEYS do
        if not BLACK[i] then
            if x < (place + 1) * white then return i end
            place = place + 1
        end
    end
end

-- ---- The window

local held -- By the mouse
canvas = ui.canvas {
    label = "Piano, keys A to K", width = 640, height = 320, grow = true, focusable = true, background = "#15181f",
    on_frame = draw,
    on_key = function(key, down)
        local index = index_of[key]
        if index then (down and press or release)(index) end
    end,
    on_button = function(button, down, x, y)
        if button ~= "left" then return end
        if held then release(held) held = nil end
        if down then held = key_at(x, y) end
        if held then press(held) end
    end,
}
status = ui.label { text = "Plays a tone", grow = true }

local function record()
    local recording <close>, err = audio.record { rate = RATE }
    if not recording then status:set_text(err.message) return end
    status:set_text("Say something, for one second")
    recording:read(RATE // 5) -- The click of the button
    samples = assert(recording:read(RATE))
    recorded = assert(audio.sound(samples, { rate = RATE }))
    status:set_text("Plays what you recorded")
    canvas:redraw()
    canvas:focus()
end

local function use_tone()
    samples, recorded = nil, nil
    status:set_text("Plays a tone")
    canvas:redraw()
    canvas:focus()
end

ui.window({ title = "Synth" }, {
    canvas,
    ui.row {
        status,
        ui.slider { label = "Volume", value = volume, max = 1, width = 140, on_change = function(value) volume = value end },
        ui.button { text = "Record", on_click = record },
        ui.button { text = "Tone", on_click = use_tone },
    },
})
canvas:focus()
