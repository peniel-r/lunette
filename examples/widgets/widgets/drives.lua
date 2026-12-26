local look = require "look"

local EVERY = 30 -- Seconds. Drives fill slowly
local MOST = 3 -- That there is room for

local rings, row = {}, ui.row({ ui.space() }, { gap = 8 })
for i = 1, MOST do
    local ring = ui.ring { width = 60, height = 60 }
    local name = ui.label { text = "", align = "center", width = 68 }
    local free = ui.label { text = "", style = "dim", size = 11, align = "center", width = 68 }
    local group = ui.column({ ui.row { ui.space(), ring, ui.space() }, name, free }, { gap = 2, hidden = i > 1 })
    rings[i] = { ring = ring, name = name, free = free, group = group }
    row:add(group)
end
row:add(ui.space())
local speed_row, speed = look.line("Read and written")

local wait = 0
local function update(reading)
    speed:set_text(look.bytes(reading.disk_read + reading.disk_written) .. "/s")
    wait = wait - 1
    if wait > 0 then return end
    wait = EVERY
    local count = 0
    for _, drive in ipairs(fs.drives() or {}) do
        if drive.is_fixed and count < MOST then
            count = count + 1
            local part, one = 1 - drive.free / drive.size, rings[count]
            one.ring:set_value(part)
            one.ring:set_color(look.fill(part))
            one.ring:set_text(("%.0f %%"):format(part * 100))
            one.name:set_text(drive.path:sub(1, 2))
            one.free:set_text(look.bytes(drive.free) .. " free")
            one.group:set_hidden(false)
        end
    end
    for i = count + 1, MOST do rings[i].group:set_hidden(true) end
end

return { title = "Drives", controls = { row, speed_row }, update = update }
