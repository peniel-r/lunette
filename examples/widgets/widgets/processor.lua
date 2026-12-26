local look = require "look"

local cpu_row, cpu = look.line("Processor")
local memory_row, memory = look.line("Memory")
local history = ui.graph { label = "Processor in the last minute", max = 1, height = 44, color = look.green }
local cores = ui.graph {
    label = "Each processor", max = 1, height = 26, color = look.green, bars = true,
    count = math.max(system.info().processors, 2),
}
local used = ui.progress { label = "", color = look.blue }

local function update(reading)
    cpu:set_text(("%.0f %%"):format(reading.cpu * 100))
    history:push(reading.cpu)
    cores:set_values(reading.cores)
    local part = reading.memory / reading.memory_total
    memory:set_text(look.bytes(reading.memory) .. " of " .. look.bytes(reading.memory_total))
    used:set_value(part)
    used:set_color(look.fill(part))
end

return { title = "Processor and memory", controls = { cpu_row, history, cores, memory_row, used }, update = update }
