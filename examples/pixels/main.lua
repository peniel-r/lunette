-- lunette run examples/pixels
-- Draws pixel art. The left button draws, the right one erases, B is the brush, F fills, Ctrl+Z undoes
local png = require "png"

local SIZE <const> = 32 -- Pixels in each direction
local FILE = "data/drawing.json"
local STEPS = 50 -- That can be undone
local LARGER = 8 -- A pixel in the PNG file
local COLORS = {
    "#ffffff", "#c2c3c7", "#83769c", "#1d2b53", "#000000", "#5f574f", "#ab5236", "#ffccaa",
    "#ff004d", "#ff77a8", "#ffa300", "#ffec27", "#00e436", "#008751", "#29adff", "#7e2553",
}
local SWATCH, GAP = 30, 6

local cells = {} -- The number of a color for each pixel, 0 for none
for i = 1, SIZE * SIZE do cells[i] = 0 end
local undo = {}
local color, tool = 9, "brush"
local canvas, window

-- ---- The picture. Lua writes into a buffer, and the graphics card gets all of it at once

local rgba = assert(buffer.new("u8", SIZE * SIZE * 4))
local picture
local is_changed = true

local bytes = { [0] = { 0, 0, 0, 0 } }
for i, text in ipairs(COLORS) do
    local number = tonumber(text:sub(2), 16)
    bytes[i] = { number >> 16, number >> 8 & 255, number & 255, 255 }
end

local function set(index, value)
    if cells[index] == value then return end
    cells[index] = value
    for i = 1, 4 do rgba:set((index - 1) * 4 + i, bytes[value][i]) end
    is_changed = true
end

local function send()
    if not picture or picture:is_lost() then -- At the start, and after an update of the driver
        picture = gpu.picture(SIZE, SIZE, false)
        is_changed = true
    end
    if picture and is_changed then
        is_changed = false
        picture:write(rgba)
    end
end

-- ---- Drawing on it

local function remember()
    undo[#undo + 1] = table.move(cells, 1, #cells, 1, {})
    if #undo > STEPS then table.remove(undo, 1) end
end

local function take_back()
    local before = table.remove(undo)
    for i = 1, before and #before or 0 do set(i, before[i]) end
    canvas:redraw()
end

local function fill(x, y, value)
    local old = cells[y * SIZE + x + 1]
    if old == value then return end
    local next_ones = { { x, y } }
    while #next_ones > 0 do
        local at = table.remove(next_ones)
        local cx, cy = at[1], at[2]
        if cx >= 0 and cy >= 0 and cx < SIZE and cy < SIZE and cells[cy * SIZE + cx + 1] == old then
            set(cy * SIZE + cx + 1, value)
            for _, step in ipairs { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } } do
                next_ones[#next_ones + 1] = { cx + step[1], cy + step[2] }
            end
        end
    end
end

-- Without a gap, also when the mouse is fast
local function line(x1, y1, x2, y2, value)
    local steps = math.max(math.abs(x2 - x1), math.abs(y2 - y1), 1)
    for i = 0, steps do
        local x = math.floor(x1 + (x2 - x1) * i / steps + 0.5)
        local y = math.floor(y1 + (y2 - y1) * i / steps + 0.5)
        if x >= 0 and y >= 0 and x < SIZE and y < SIZE then set(y * SIZE + x + 1, value) end
    end
end

-- ---- What is seen

local left, top, zoom = 0, 0, 1 -- Where the picture is, from the last frame

local function draw(g)
    send()
    local width, height = table.unpack(g:size())
    left = 2 * (SWATCH + GAP) + 12
    zoom = math.max(1, math.min(width - left - 12, height - 24) // SIZE)
    top = (height - zoom * SIZE) // 2
    for i, text in ipairs(COLORS) do
        local x, y = 12 + (i - 1) % 2 * (SWATCH + GAP), 12 + (i - 1) // 2 * (SWATCH + GAP)
        g:rect(x, y, SWATCH, SWATCH, text, 6)
        if i == color then g:rect(x - 3, y - 3, SWATCH + 6, SWATCH + 6, "#ffffff", 9, 2) end
    end
    left = left + 12
    for i = 0, SIZE // 4 * (SIZE // 4) - 1 do -- What shows where nothing is drawn
        local x, y = i % (SIZE // 4), i // (SIZE // 4)
        g:rect(left + x * 4 * zoom, top + y * 4 * zoom, 4 * zoom, 4 * zoom, (x + y) % 2 == 0 and "#2b303b" or "#252a34")
    end
    if picture then g:picture(picture, left, top, SIZE * zoom, SIZE * zoom) end
    local x, y = table.unpack(canvas:pointer())
    x, y = (x - left) // zoom, (y - top) // zoom
    if x >= 0 and y >= 0 and x < SIZE and y < SIZE then
        g:rect(left + x * zoom, top + y * zoom, zoom, zoom, "#ffffff", 0, 1)
    end
end

-- ---- Mouse and keyboard

local held -- The color that the pressed button draws with
local last_x, last_y

local function save()
    local ok, problem = fs.write(FILE, json.write(cells))
    if not ok then log.warn(problem.message) end
end

local function press(button, down, x, y)
    if not down then
        if held then held = nil save() end
        return
    end
    local column, row = (x - 12) // (SWATCH + GAP), (y - 12) // (SWATCH + GAP)
    local value = button == "left" and color or button == "right" and 0
    if column >= 0 and column < 2 and row >= 0 and row < #COLORS // 2 then
        color = math.tointeger(row * 2 + column + 1)
    elseif value and not held then
        x, y = (x - left) // zoom | 0, (y - top) // zoom | 0
        if x >= 0 and y >= 0 and x < SIZE and y < SIZE then
            remember()
            held, last_x, last_y = value, x, y
            if tool == "fill" then fill(x, y, value) else line(x, y, x, y, value) end
        end
    end
    canvas:redraw()
end

local function move(x, y)
    if held and tool == "brush" then
        x, y = (x - left) // zoom | 0, (y - top) // zoom | 0
        line(last_x, last_y, x, y, held)
        last_x, last_y = x, y
    end
    canvas:redraw()
end

local tools = ui.choice { items = { "Brush", "Fill" }, selected = 1, width = 110,
    on_change = function(index) tool = index == 1 and "brush" or "fill" canvas:focus() end }

canvas = ui.canvas {
    label = "Drawing", width = 560, height = 480, grow = true, animated = false, background = "#1b1f27",
    on_frame = draw, on_button = press, on_move = move,
    on_key = function(key, down)
        if down and (key == "B" or key == "F") then
            tool = key == "B" and "brush" or "fill"
            tools:select(key == "B" and 1 or 2)
        end
    end,
}

-- ---- Files

local function export()
    local path = ui.save_file({ name = "drawing.png", types = { { name = "Picture", patterns = { "*.png" } } } }, window)
    if not path then return end
    local rows, pixels = {}, rgba:bytes()
    for y = 0, SIZE - 1 do
        local row = {}
        for x = 0, SIZE - 1 do row[x + 1] = pixels:sub((y * SIZE + x) * 4 + 1, (y * SIZE + x) * 4 + 4):rep(LARGER) end
        local text = table.concat(row)
        for _ = 1, LARGER do rows[#rows + 1] = text end
    end
    local ok, problem = fs.write(path, png.write(SIZE * LARGER, rows))
    if not ok then ui.ask({ text = "The picture was not saved", details = problem.message, icon = "error" }, window) end
end

local function clear()
    remember()
    for i = 1, #cells do set(i, 0) end
    save()
    canvas:redraw()
end

local before = json.parse(fs.read(FILE) or "null")
for i = 1, type(before) == "table" and #cells or 0 do
    if math.type(before[i]) == "integer" and bytes[before[i]] then set(i, before[i]) end
end

window = assert(ui.window({
    title = "Pixels",
    menus = {
        { text = "File", items = { { text = "Save as PNG...", key = "Ctrl+S", on_click = export } } },
        { text = "Edit", items = {
            { text = "Undo", key = "Ctrl+Z", on_click = take_back },
            { text = "Clear", on_click = clear },
        } },
    },
}, { canvas, ui.row { tools, ui.space(), ui.button { text = "Save as PNG...", on_click = export } } }))
canvas:focus()
