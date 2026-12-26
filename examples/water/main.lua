-- lunette run examples/water
-- A shader that draws water. Click on it to let drops fall
local shader = assert(gpu.load_shader("app/water.dxil"))
local DROPS = 4

local seconds, next_drop = 0, 1
local drops = {}
for i = 1, DROPS do drops[i] = { x = 0, y = 0 } end

local function draw(g, dt)
    seconds = seconds + dt
    local width, height = table.unpack(g:size())
    local values = { seconds, width, height }
    for _, drop in ipairs(drops) do
        values[#values + 1] = drop.x
        values[#values + 1] = drop.y
        values[#values + 1] = drop.start and seconds - drop.start or 0
    end
    g:shader(shader, values)
    g:rect(0, 0, width, height, "#ffffff")
    g:shader()
    g:text("Click on the water", width / 2, height - 40, "#ffffff80", { align = "center", size = 14 })
end

local function click(_, down, x, y)
    if down then
        drops[next_drop] = { x = x, y = y, start = seconds }
        next_drop = next_drop % DROPS + 1
    end
end

ui.window({ title = "Water", width = 640, height = 420, padding = 0 }, {
    ui.canvas { label = "Water at night", grow = true, on_frame = draw, on_button = click },
})
