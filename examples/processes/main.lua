-- lunette run examples/processes
-- Which programs are running, always up to date. It can end them
local EVERY = 2 -- Seconds

local window
local all, shown = {}, {} -- All programs, and those in the table
local chosen -- The id of the selected one. Its row changes all the time

local cpu = ui.label { text = "", align = "right", width = 130 }
local graph = ui.graph { label = "Processor in the last two minutes", max = 1, height = 40, grow = true }
local count = ui.label { text = "", style = "dim", grow = true }
local filter, list, stop

local function show()
    local wanted, name_of, rows = filter:text():lower(), {}, {}
    local selected
    for _, program in ipairs(all) do name_of[program.id] = program.name end
    shown = {}
    for _, program in ipairs(all) do
        if program.name:lower():find(wanted, 1, true) or tostring(program.id) == wanted then
            shown[#shown + 1] = program
            rows[#rows + 1] = { program.name, tostring(program.id), program.parent ~= program.id and name_of[program.parent] or "" }
            if program.id == chosen then selected = #rows end
        end
    end
    list:set_rows(rows)
    list:select(selected)
    if not selected then chosen = nil end
    stop:set_disabled(not chosen)
    count:set_text(#shown == #all and ("%d programs"):format(#all) or ("%d of %d programs"):format(#shown, #all))
end

local function refresh()
    local programs, problem = process.list()
    if not programs then return count:set_text(problem.message) end
    all = programs
    table.sort(all, function(a, b)
        local x, y = a.name:lower(), b.name:lower()
        if x ~= y then return x < y end
        return a.id < b.id
    end)
    show()
end

filter = ui.input { hint = "Name or id", on_change = show }
list = ui.table {
    label = "Programs", grow = true, height = 360, rows = {},
    columns = { { title = "Program" }, { title = "Id", width = 80, right = true }, { title = "Started by" } },
    on_change = function(index)
        chosen = shown[index] and shown[index].id
        stop:set_disabled(not chosen)
    end,
}
stop = ui.button {
    text = "End program", disabled = true,
    on_click = function()
        local id, name = chosen, nil -- While the question is open, the list goes on
        for _, program in ipairs(all) do if program.id == id then name = program.name end end
        if not name then return end
        local answer = ui.ask({
            text = ("End %s?"):format(name), details = "It cannot save anything.", icon = "warning",
            buttons = { "End it", "Cancel" },
        }, window)
        if answer ~= 1 then return end
        local ok, problem = process.stop(id)
        if not ok then ui.ask({ text = ("%s goes on"):format(name), details = problem.message, icon = "error" }, window) end
        refresh()
    end,
}

window = assert(ui.window({ title = "Processes", width = 560, height = 560 }, {
    ui.row { cpu, graph },
    filter,
    list,
    ui.row { count, stop },
}))
filter:focus()

refresh()
local meter = system.meter()
time.sleep(0.2) -- For the first reading
while window:is_open() do
    local reading = meter:read()
    graph:push(reading.cpu)
    cpu:set_text(("Processor %.0f %%"):format(reading.cpu * 100))
    time.sleep(EVERY)
    refresh()
end
