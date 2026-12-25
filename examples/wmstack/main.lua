-- Shows and controls WMStack, which has to run already:
--   lunette run examples/wmstack                   what is where
--   lunette run examples/wmstack watch             the same again after each change, until Ctrl+C
--   lunette run examples/wmstack layout main_60_40
--   lunette run examples/wmstack select_zone 2
local command, argument = ...

local pipe <close> = assert(pipe.connect("wmstack"))

local function receive(timeout)
    return assert(json.parse(assert(pipe:read_line(timeout))))
end

local function show(state)
    for _, monitor in ipairs(state.monitors) do
        print(monitor.device .. (monitor.primary and " (primary)" or "") .. ": " .. monitor.layout)
        for i, zone in ipairs(monitor.zones) do
            local mark = zone.selected and "*" or " "
            print(string.format(" %s %d  %d windows  %s", mark, i, zone.count, zone.active or ""))
        end
    end
end

if command == nil or command == "watch" then
    assert(pipe:write(json.write { cmd = command and "subscribe" or "query" } .. "\n"))
    repeat
        show(receive())
    until command == nil
else
    assert(pipe:write(json.write { cmd = command, arg = argument } .. "\n"))
    print(json.write(receive(3)))
end
