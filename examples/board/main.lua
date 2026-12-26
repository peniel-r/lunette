-- lunette run examples/board
-- Cards that are dragged between columns. `layout` finds the places of all boxes, and gives them back for the mouse
local FILE = "data/board.json"
local COLORS = {
    background = "#14161c", column = "#1d2029", card = "#2a2f3d", hover = "#353b4d", text = "#e8eaf0", dim = "#8a91a5",
}
local ACCENTS = { "#5b9dff", "#ffb454", "#5fd38d" }

local columns = {
    { title = "To do", "Drag a card to another column", "Write a new one below, and press Enter",
        "A long text breaks where its card ends, and moves the cards below it" },
    { title = "Doing", "Columns with many cards scroll" },
    { title = "Done", "Install Lunette" },
}
local places = {} -- Of the last frame: x, y, width and height by id
local drag -- { text, dx, dy, x, y, width, height, column, index }: where it would go if it were let go now
local canvas

-- ---- The file

local function save()
    local list = {}
    for i, column in ipairs(columns) do list[i] = table.move(column, 1, #column, 1, {}) end
    local ok, problem = fs.write(FILE, json.write(list))
    if not ok then log.error("The board was not saved: " .. problem.message) end
end

local function load()
    local text = fs.read(FILE)
    local list = text and json.parse(text)
    if type(list) ~= "table" then return end
    for i, column in ipairs(columns) do
        for j = #column, 1, -1 do column[j] = nil end
        for _, card in ipairs(type(list[i]) == "table" and list[i] or {}) do
            if type(card) == "string" then column[#column + 1] = card end
        end
    end
end

-- ---- What it looks like

local function card_box(text, id, remove)
    return {
        id = id, row = true, width = "grow", height = "fit", padding = 10, gap = 8, radius = 8,
        background = COLORS.card, hover = COLORS.hover,
        { text = text, width = "grow" },
        { text = "×", width = 18, align = "center", radius = 4, color = COLORS.dim, hover = "#c0394b", on_click = remove },
    }
end

local function column_box(i, column)
    local list = { id = "list" .. i, scroll = true, gap = 8 }
    for j, text in ipairs(column) do
        if drag and drag.column == i and drag.index == j then
            list[#list + 1] = { width = "grow", height = drag.height, radius = 8, border = ACCENTS[i], line = 2 }
        end
        list[#list + 1] = card_box(text, i .. " " .. j, function()
            table.remove(column, j)
            canvas:redraw()
            save()
        end)
    end
    if drag and drag.column == i and drag.index > #column then
        list[#list + 1] = { width = "grow", height = drag.height, radius = 8, border = ACCENTS[i], line = 2 }
    end
    return {
        id = "column" .. i, width = "grow", height = "grow", padding = 12, gap = 12, radius = 12, background = COLORS.column,
        {
            row = true, width = "grow", gap = 8, valign = "middle",
            { width = 10, height = 10, radius = 5, background = ACCENTS[i] },
            { text = column.title, bold = true, width = "grow" },
            { text = tostring(#column), color = COLORS.dim },
        },
        list,
    }
end

local function draw(g)
    local board = { row = true, padding = 16, gap = 12, color = COLORS.text, size = 14 }
    for i, column in ipairs(columns) do board[i] = column_box(i, column) end
    places = g:layout(board)
    if drag then
        g:alpha(0.9)
        local card = card_box(drag.text)
        card.color, card.size, card.border = COLORS.text, 14, COLORS.dim
        g:layout(card, drag.x - drag.dx, drag.y - drag.dy, drag.width)
    end
end

-- ---- The mouse

local function is_in(place, x, y)
    return place and x >= place.x and x < place.x + place.width and y >= place.y and y < place.y + place.height
end

-- Where the card would go: before the first one whose middle is below the mouse
local function aim()
    for i, column in ipairs(columns) do
        local place = places["column" .. i]
        if place and drag.x >= place.x and drag.x < place.x + place.width then
            drag.column, drag.index = i, 1
            for j = 1, #column do
                local card = places[i .. " " .. j]
                if card and drag.y > card.y + card.height / 2 then drag.index = j + 1 end
            end
        end
    end
end

local function take(x, y)
    for i, column in ipairs(columns) do
        for j, text in ipairs(column) do
            local place = places[i .. " " .. j]
            if is_in(places["list" .. i], x, y) and is_in(place, x, y) then
                table.remove(column, j)
                drag = { text = text, dx = x - place.x, dy = y - place.y, x = x, y = y,
                    width = place.width, height = place.height, column = i, index = j }
                return
            end
        end
    end
end

canvas = ui.canvas {
    label = "A board with three columns of cards", grow = true, animated = false, background = COLORS.background,
    on_frame = draw,
    on_button = function(button, is_down, x, y) -- A click on × does not come here, because that box has `on_click`
        if button ~= "left" then return end
        if is_down then
            take(x, y)
        elseif drag then
            table.insert(columns[drag.column], drag.index, drag.text)
            drag = nil
            save()
        end
        canvas:redraw()
    end,
    on_move = function(x, y)
        if not drag then return end
        drag.x, drag.y = x, y
        aim()
        canvas:redraw()
    end,
}

-- ---- New cards. A canvas has no text input, so that is an ordinary control below it

local input
local function add()
    local text = input:text():match("^%s*(.-)%s*$")
    if text == "" then return end
    table.insert(columns[1], 1, text)
    input:set_text("")
    canvas:redraw()
    save()
end
input = ui.input { hint = "A new card", grow = true }

load()
assert(ui.window({ title = "Board", width = 860, height = 600 }, {
    canvas,
    ui.row { input, ui.button { text = "Add", default = true, on_click = add } },
}))
input:focus()
