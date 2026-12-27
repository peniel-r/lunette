-- lunette run examples/focus [minutes of work] [minutes of break]
-- A timer in a small window above all others: work for a while, then take a break. The right button of the mouse has a
-- menu, and the left one moves the window
local work, rest = ...
local MINUTES = { work = tonumber(work) or 25, rest = tonumber(rest) or 5 }
local COLORS = { work = "#ffb454", rest = "#5fd38d" }
local TITLES = { work = "Focus", rest = "Break" }
local START, PAUSE = assert(ui.load_icon("app/start.svg")), assert(ui.load_icon("app/pause.svg"))

local phase, left = "work", MINUTES.work * 60 -- Seconds
local window, running -- The task that counts, or nil

local ring = ui.ring { label = "Time that is left", width = 150, height = 150, size = 30 }
local title = ui.label { text = "", align = "center" }
local button

local function show()
    local seconds = math.ceil(left)
    ring:set_text(("%d:%02d"):format(seconds // 60, seconds % 60))
    ring:set_value(left / (MINUTES[phase] * 60))
    ring:set_color(COLORS[phase])
    title:set_text(TITLES[phase])
    button:set_text(running and "Pause" or "Start")
    button:set_icon(running and PAUSE or START)
end

-- Two tones that fade away
local function chime()
    local RATE <const>, LENGTH <const> = 24000, 1.2
    local samples <close> = assert(buffer.new("f32", RATE * LENGTH // 1 | 0))
    for i = 1, samples:count() do
        local t = i / RATE
        local second = t > 0.25 and math.sin(t * 2 * math.pi * 880) * math.exp(-5 * (t - 0.25)) or 0
        samples:set(i, (math.sin(t * 2 * math.pi * 660) * math.exp(-5 * t) + second) * 0.3)
    end
    local sound = audio.sound(samples, { rate = RATE })
    if sound then sound:play() end -- Without a loudspeaker the notification has to be enough
end

local function count()
    local awake <close> = power.keep_awake("A focus timer is running", true) -- Until this task ends or is closed
    local last = time.now()
    while left > 0 do
        time.sleep(0.2)
        local now = time.now()
        left, last = math.max(0, left - (now - last)), now
        show()
    end
    local done = phase
    phase = done == "work" and "rest" or "work"
    left, running = MINUTES[phase] * 60, nil
    show()
    async.start(chime)
    local text = done == "work" and "Time for a break." or "Back to work?"
    local ok, problem = notification.show(TITLES[done] .. " is over", text)
    if not ok then log.warn(problem.message) end
end

local function toggle()
    if running then
        running:close()
        running = nil
    else
        running = async.start(count)
    end
    show()
end

local function begin(what)
    if running then running:close() end
    running, phase, left = nil, what, MINUTES[what] * 60
    show()
end

-- The task has to end as well, or the app would go on without a window
local function quit()
    if running then running:close() end
    window:close()
end

button = ui.button { text = "Start", default = true, on_click = toggle, grow = true }
show()
window = assert(ui.window({
    title = "Focus", frame = false, layer = "top", background = "#10141cf0", radius = 14, width = 190, padding = 18,
    on_close = quit,
}, { title, ui.row { ui.space(), ring, ui.space() }, button }))
window:set_menu {
    { text = ("Focus, %g minutes"):format(MINUTES.work), on_click = function() begin("work") end },
    { text = ("Break, %g minutes"):format(MINUTES.rest), on_click = function() begin("rest") end },
    {},
    { text = "Quit", on_click = quit },
}
