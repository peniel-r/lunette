-- lunette run examples/hello Ada Grace
local greet = require "greet"

local names = { ... }
if #names == 0 then names = { "world" } end

-- Each greeting is a task, and all of them wait at the same time
local tasks = {}
for i, name in ipairs(names) do
    tasks[i] = async.start(greet, name, i / 10)
end
for _, task in ipairs(tasks) do
    print(task:wait())
end
