-- lunette run examples/widgets
-- Small windows on the desktop, as Rainmeter has them. Drag them to where you like them, and use the right button of
-- the mouse for their menu. Each file in widgets/ is one of them. A new one needs its name in NAMES, and gives its title,
-- its controls and what to do once a second
local look = require "look"

local NAMES = { "clock", "processor", "network", "drives" }
local FILE = "data/widgets.json"
local EDGE, GAP = 24, 12 -- To the sides of the screen, and between two of them

local widgets, open = {}, {} -- By name. `open` has their windows
for _, name in ipairs(NAMES) do widgets[name] = require("widgets." .. name) end

local saved = json.parse(fs.read(FILE) or "{}") or {} -- By name: x, y, hidden, top, through
for _, name in ipairs(NAMES) do saved[name] = saved[name] or {} end

local function save()
    local ok, problem = fs.write(FILE, json.write(saved))
    if not ok then log.warn(tostring(problem)) end
end

-- ---- Windows

local update_menus

local function hide(name)
    open[name]:close()
    open[name] = nil
end

local function show(name, x, y)
    local widget, own = widgets[name], saved[name]
    -- A window takes its controls with it when it closes, so they are put into a new one each time
    widget.group = widget.group or ui.column(widget.controls, { gap = 6 })
    open[name] = assert(ui.window({
        title = widget.title, width = look.width, padding = 14,
        frame = false, background = look.background, radius = look.radius,
        x = own.x or x, y = own.y or y,
        layer = own.top and "top" or "desktop", taskbar = false, click_through = own.through,
        on_move = function(new_x, new_y)
            own.x, own.y = new_x, new_y
            save()
        end,
        on_close = function() -- With Alt+F4
            own.hidden = name ~= "clock"
            save()
            hide(name)
            update_menus()
        end,
    }, { widget.group }))
end

-- Below each other at the right side of the main monitor. Those that the user has moved stay where they are
local function show_all()
    local x, y = 0, 0
    for _, monitor in ipairs(system.monitors()) do
        if monitor.is_primary then
            x = monitor.work_x + monitor.work_width - math.floor((look.width + EDGE) * monitor.scale)
            y = monitor.work_y + math.floor(EDGE * monitor.scale)
        end
    end
    for _, name in ipairs(NAMES) do
        if not saved[name].hidden and not open[name] then show(name, x, y) end
        if open[name] and not saved[name].x then
            open[name]:move(x, y)
            y = y + open[name]:place()[4] + GAP
        end
    end
end

-- ---- The menu, the same for all of them

local function quit()
    for name in pairs(open) do hide(name) end
end

local function toggle(name, what)
    saved[name][what] = not saved[name][what]
    save()
    local window = open[name]
    if what == "hidden" then
        if saved[name].hidden then hide(name) else show_all() end
    elseif window and what == "top" then
        window:set_layer(saved[name].top and "top" or "desktop")
    elseif window then
        window:set_click_through(saved[name].through)
    end
    update_menus()
end

function update_menus()
    local menu = {}
    for i, name in ipairs(NAMES) do
        local own, is_clock = saved[name], name == "clock"
        local function item(text, what, checked, disabled)
            return { text = text, checked = checked, disabled = disabled, on_click = function() toggle(name, what) end }
        end
        menu[i] = { text = widgets[name].title, items = {
            item("Show", "hidden", not own.hidden, is_clock), -- The menu can always be reached at the clock
            item("Above other windows", "top", own.top or false),
            item("The mouse goes through", "through", own.through or false, is_clock),
        } }
    end
    menu[#menu + 1] = {}
    menu[#menu + 1] = { text = "Put all back in place", on_click = function()
        for _, name in ipairs(NAMES) do saved[name].x, saved[name].y = nil, nil end
        save()
        show_all()
    end }
    menu[#menu + 1] = { text = "Quit", on_click = quit }
    for _, window in pairs(open) do window:set_menu(menu) end
end

-- ---- Once a second

show_all()
update_menus()
local meter = system.meter()
time.sleep(0.2) -- For the first reading
while next(open) do
    local reading = meter:read()
    for _, name in ipairs(NAMES) do -- Not pairs(open): reading the drives waits, and the menu can change it meanwhile
        if open[name] then widgets[name].update(reading) end
    end
    time.sleep(1 - time.unix() % 1)
end
