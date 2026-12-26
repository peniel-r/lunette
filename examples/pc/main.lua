-- lunette run examples/pc
-- What there is to know about this PC: monitors, drives, power, and the devices at its ports
local GB = 1 << 30

local window
local report = {} -- Lines for "Copy"

local function size(bytes)
    return bytes >= 1024 * GB and ("%.1f TB"):format(bytes / GB / 1024) or ("%.0f GB"):format(bytes / GB)
end

local function yes(value) return value and "Yes" or "No" end

-- A table that `fill` gives the rows for, and gets a line of the report for each
local function page(title, columns, fill)
    local list = ui.table { columns = columns, rows = {}, grow = true, height = 260 }
    return {
        title = title, controls = { list },
        refresh = function()
            local rows, problem = fill()
            rows = rows or { { problem.message } }
            for _, row in ipairs(rows) do -- Each row needs a text for each column
                for i = 1, #columns do row[i] = row[i] or "" end
            end
            list:set_rows(rows)
            report[#report + 1] = "# " .. title
            for _, row in ipairs(rows) do report[#report + 1] = table.concat(row, "\t") end
            report[#report + 1] = ""
        end,
    }
end

-- ---- The pages

local function windows()
    local info, meter = system.info(), system.meter()
    local reading = meter:read()
    local rows = {
        { "Windows", ("%s, build %d"):format(info.build >= 22000 and "11" or "10", info.build) },
        { "Language", info.language },
        { "Processors", tostring(info.processors) },
        { "Memory", ("%s, %.0f %% in use"):format(size(reading.memory_total), 100 * reading.memory / reading.memory_total) },
        { "Dark colors", yes(info.is_dark) },
        { "Contrast theme", yes(info.is_high_contrast) },
        { "Date", time.date().long_date },
    }
    local power = power.status()
    rows[#rows + 1] = { "Plugged in", yes(power.plugged_in) }
    rows[#rows + 1] = { "Saves energy", yes(power.saver) }
    if power.percent then
        rows[#rows + 1] = { "Battery", ("%d %%%s"):format(power.percent, power.charging and ", charging" or "") }
    end
    if power.seconds then rows[#rows + 1] = { "Battery lasts", ("%.1f hours"):format(power.seconds / 3600) } end
    return rows
end

local function monitors()
    local rows = {}
    for i, monitor in ipairs(system.monitors()) do
        rows[i] = {
            monitor.name .. (monitor.is_primary and " (main)" or ""), ("%d × %d"):format(monitor.width, monitor.height),
            ("%d, %d"):format(monitor.x, monitor.y), ("%.0f %%"):format(monitor.scale * 100),
        }
    end
    return rows
end

local function drives()
    local found, problem = fs.drives()
    if not found then return nil, problem end
    local rows = {}
    for i, drive in ipairs(found) do
        rows[i] = { drive.path .. " " .. drive.name, size(drive.size), size(drive.free),
            ("%.0f %%"):format(100 * (1 - drive.free / math.max(drive.size, 1))) }
    end
    return rows
end

local function devices()
    local rows = {}
    for _, port in ipairs(serial.ports()) do
        rows[#rows + 1] = { port.name, port.description, "Serial port" }
    end
    local found, problem = hid.devices()
    if not found then return nil, problem end
    for _, device in ipairs(found) do
        rows[#rows + 1] = { device.id, device.name, ("HID, usage %04X:%04X"):format(device.usage_page, device.usage) }
    end
    return rows
end

local pages = {
    page("Windows", { { title = "What", width = 150 }, { title = "Value" } }, windows),
    page("Monitors", { { title = "Name" }, { title = "Pixels", width = 110 }, { title = "Place", width = 90 },
        { title = "Scale", width = 70, right = true } }, monitors),
    page("Drives", { { title = "Drive" }, { title = "Size", width = 90, right = true },
        { title = "Free", width = 90, right = true }, { title = "Full", width = 70, right = true } }, drives),
    page("Devices", { { title = "Id", width = 110 }, { title = "Name" }, { title = "Kind", width = 170 } }, devices),
}

-- ---- The window

local status = ui.label { text = "", style = "dim", grow = true }

local function refresh()
    report = {}
    for _, one in ipairs(pages) do one.refresh() end
    status:set_text("As of " .. time.date().short_time)
end

local shown = {}
for i, one in ipairs(pages) do shown[i] = { title = one.title, controls = one.controls } end
window = assert(ui.window({ title = "This PC", width = 600, height = 460 }, {
    ui.tabs { grow = true, pages = shown },
    ui.row {
        status,
        ui.button { text = "Refresh", on_click = refresh },
        ui.button { text = "Copy", on_click = function()
            local ok, problem = clipboard.write(table.concat(report, "\n"))
            status:set_text(ok and "Everything is in the clipboard" or problem.message)
        end },
    },
}))
refresh()
