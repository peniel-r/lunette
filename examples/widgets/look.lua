-- What all widgets have in common
local look = {
    background = "#10141cc8", radius = 12, width = 250,
    blue = "#5cb8ff", green = "#5fd38d", orange = "#ffb454", red = "#ff6b6b",
}

local UNITS = { "bytes", "KB", "MB", "GB", "TB" }

function look.bytes(count)
    local unit = 1
    while count >= 999.5 and unit < #UNITS do count, unit = count / 1024, unit + 1 end
    return (unit == 1 or count >= 99.5) and ("%.0f %s"):format(count, UNITS[unit])
        or ("%.1f %s"):format(count, UNITS[unit])
end

-- A name at the left and a value at the right. Gives the row, and the label of the value
function look.line(name, value)
    local label = ui.label { text = value or "", align = "right", grow = true }
    return ui.row { ui.label { text = name, style = "dim" }, label }, label
end

-- How full something is, as a color
function look.fill(part)
    return part > 0.9 and look.red or part > 0.75 and look.orange or look.blue
end

return look
