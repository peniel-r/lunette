-- lunette run examples/merchant
-- A shop as in a game: a menu of boxes with pictures, texts, bars and buttons, made anew for each frame
local PALETTE = {
    k = "#1a1c2c", r = "#d95763", g = "#6abe30", b = "#5b6ee1", c = "#5fcde4", y = "#fbf236", o = "#df7126",
    n = "#8a5a34", t = "#d9a066", s = "#9badb7", w = "#ffffff", p = "#d77bba",
}
-- 8 x 8 pixels each, a dot is nothing
local GOODS = {
    { name = "Healing potion", price = 12, power = 0, use = 8, text = "Tastes of cherries. Closes small wounds at once, and large ones by the morning.",
        art = "...nn......ss.....swws...srrrrs.srrwrrrssrwrrrrssrrrrrrs.ssssss." },
    { name = "Short sword", price = 45, power = 6, use = 3, text = "Light enough for a long day, and sharp enough for a short one.",
        art = "......ww.....wss....wss....wss..k..wss..kkwss....nkk....nn.kk..." },
    { name = "Oak shield", price = 38, power = 4, use = 5, text = "The dent in the middle is from a troll. The troll was sorry afterwards.",
        art = "ssssssssstttnttsstttnttssntyynnsstttnttssstttns..sttnts....sss.." },
    { name = "Lantern", price = 15, power = 0, use = 9, text = "Burns for a whole night. Bats like it, for reasons that they keep to themselves.",
        art = "...ss.....s..s...kkkkkk..kyyyyk..kywwyk..kyooyk..kkkkkk...kkkk.." },
    { name = "Old map", price = 60, power = 0, use = 7, text = "Shows the way to something. The corner that says to what is missing.",
        art = "tttttttttnttttrtttntrtrttttnttrttttntrtrtttcnttttccccntttttttttt" },
    { name = "Bread", price = 3, power = 0, use = 6, text = "Baked today. Or at least that is what the merchant says each day.",
        art = "..........tttt...ttntntt.tnttnttttnttntttttttttt.nnnnnn........." },
    { name = "Iron key", price = 25, power = 1, use = 4, text = "Fits a door that you have not found yet.",
        art = ".sss....s...s...s...s....sss.....ss......s......ss......sss....." },
    { name = "Moon gem", price = 180, power = 2, use = 1, text = "Glows when somebody lies. It has been glowing since you came in.",
        art = "...cc.....cwwc...cwwbbc.cwwbbbbccwcbbbbc.cccbbc...cbbc.....cc..." },
    { name = "Hunting bow", price = 72, power = 8, use = 4, text = "Made of yew. It is quiet, unlike most of the people who carry one.",
        art = "..nnn......wnn.....w.nn....w..nn...w..nn...w.nn....wnn....nnn..." },
}
local PANEL, SLOT, DIM, GOLD = "#2a2438", "#3a3350", "#a59cc0", "#fbf236"

local gold, bag, chosen = 120, {}, 1
local message = "Welcome! Look at everything, break nothing."
local pictures = {}
local canvas

-- ---- Pictures

local function picture_of(good)
    local picture = pictures[good]
    if picture and not picture:is_lost() then return picture end
    local pixels = assert(buffer.new("u8", 8 * 8 * 4))
    for i = 1, 64 do
        local color = PALETTE[good.art:sub(i, i)]
        local number = color and tonumber(color:sub(2), 16) << 8 | 255 or 0
        for j = 1, 4 do pixels:set((i - 1) * 4 + j, number >> (32 - 8 * j) & 255) end
    end
    picture = assert(gpu.picture(8, 8, false)) -- Not smooth, so that its pixels stay sharp
    picture:write(pixels)
    pictures[good] = picture
    return picture
end

-- ---- Trading

local function buy(good)
    gold, bag[good] = gold - good.price, (bag[good] or 0) + 1
    message = ("One %s. A fine choice!"):format(good.name:lower())
    canvas:redraw()
end

local function sell(good)
    local price = good.price // 2
    gold, bag[good] = gold + price, bag[good] > 1 and bag[good] - 1 or nil
    message = ("I can give you %d for that. Times are hard."):format(price)
    canvas:redraw()
end

-- ---- Boxes. A function for each kind of them, as there are no other widgets

local function button(text, is_enabled, run)
    return {
        text = text, width = 110, height = 36, align = "center", valign = "middle", radius = 6, bold = true,
        background = is_enabled and "#6b4fa0" or SLOT, hover = is_enabled and "#8465c0" or nil,
        color = is_enabled and "#ffffff" or DIM, on_click = is_enabled and run or nil,
    }
end

local function bar(title, value, color)
    return {
        row = true, gap = 10, valign = "middle",
        { text = title, width = 60, color = DIM },
        { row = true, width = 160, height = 10, radius = 5, background = SLOT,
            { width = value * 16, height = 10, radius = 5, background = color } },
    }
end

local function row(i, good)
    return {
        id = good.name, row = true, width = "grow", padding = 8, gap = 12, valign = "middle", radius = 8,
        background = i == chosen and SLOT or nil, border = i == chosen and "#8465c0" or nil, hover = "#443b5e",
        on_click = function()
            chosen = i
            canvas:redraw()
        end,
        { picture = picture_of(good), width = 32 },
        { text = good.name, width = "grow" },
        { text = tostring(good.price), color = good.price <= gold and GOLD or "#d95763", bold = true },
    }
end

local function details(good)
    return {
        width = "grow", height = "grow", padding = 24, gap = 14, radius = 12, background = PANEL,
        { row = true, width = "grow", gap = 20, valign = "middle",
            { padding = 12, radius = 8, background = SLOT, { picture = picture_of(good), width = 96 } },
            { width = "grow", gap = 8, { text = good.name, size = 26, bold = true, width = "grow" },
                bar("Power", good.power, "#d95763"), bar("Use", good.use, "#6abe30") },
        },
        { text = good.text, width = "grow" },
        { height = "grow" }, -- Moves the buttons to the end
        { row = true, gap = 10, button("Buy", gold >= good.price, function() buy(good) end),
            button("Sell", bag[good], function() sell(good) end) },
    }
end

local function slots()
    local owned = {}
    for _, good in ipairs(GOODS) do if bag[good] then owned[#owned + 1] = good end end
    local line = { row = true, gap = 8, valign = "middle", { text = "Your bag", color = DIM, width = 70 } }
    for i = 1, #GOODS do
        local good = owned[i]
        line[#line + 1] = { width = 44, height = 44, padding = 4, radius = 6, background = PANEL, border = SLOT,
            align = "right", valign = "bottom", picture = good and picture_of(good),
            good and bag[good] > 1 and { text = tostring(bag[good]), size = 12, bold = true } or nil }
    end
    return line
end

canvas = ui.canvas {
    label = "A shop with nine goods", grow = true, animated = false, background = "#1c1826",
    on_frame = function(g)
        local list = { id = "goods", scroll = true, padding = 8, gap = 2 }
        for i, good in ipairs(GOODS) do list[i] = row(i, good) end
        g:layout {
            padding = 24, gap = 16, color = "#eee8ff", size = 15,
            { row = true, width = "grow", valign = "middle",
                { text = "The merchant", size = 30, bold = true, width = "grow" },
                { text = ("%d gold"):format(gold), size = 20, bold = true, color = GOLD } },
            { row = true, width = "grow", height = "grow", gap = 16,
                { width = 270, height = "grow", radius = 12, background = PANEL, list }, details(GOODS[chosen]) },
            slots(),
            { text = message, color = DIM, width = "grow" },
        }
    end,
}

assert(ui.window({ title = "Merchant", width = 820, height = 600, padding = 0 }, { canvas }))
