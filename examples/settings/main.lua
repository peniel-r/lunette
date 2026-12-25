-- lunette run examples/settings
-- A window with settings, which are kept in the folder that belongs to the app
local FILE = "data/settings.json"
local THEMES = { "Same as Windows", "Light", "Dark" }

local saved = { name = "", theme = 1, sound = true, volume = 40, notes = "", people = {} }
local text = fs.read(FILE) -- nil at the first start
if text then
    for key, value in pairs(json.parse(text) or {}) do saved[key] = value end
end

local window, is_changed
local function changed() is_changed = true end

-- ---- General

local name = ui.input { label = "Name", text = saved.name, hint = "How should we call you?", on_change = changed }
local theme = ui.choice { label = "Theme", items = THEMES, selected = saved.theme, on_change = changed, grow = true }
local volume = ui.slider {
    label = "Volume", max = 100, step = 1, value = saved.volume, on_change = changed, grow = true,
    disabled = not saved.sound,
}
local sound = ui.switch {
    text = "Play sounds", on = saved.sound,
    on_change = function(on)
        volume:set_disabled(not on)
        changed()
    end,
}
local notes = ui.editor { label = "Notes", text = saved.notes, on_change = changed, height = 120 }

-- ---- People

local people = saved.people
local new_name = ui.input { label = "New person", grow = true }
local new_city = ui.input { label = "City", grow = true }
local remove
local list = ui.table {
    columns = { { title = "Name" }, { title = "City" } },
    rows = people,
    grow = true,
    on_change = function() remove:set_disabled(false) end,
}

local function add()
    if new_name:text() == "" then return new_name:focus() end
    people[#people + 1] = { new_name:text(), new_city:text() }
    list:set_rows(people)
    list:select(#people)
    remove:set_disabled(false)
    new_name:set_text("")
    new_city:set_text("")
    new_name:focus()
    changed()
end

remove = ui.button {
    text = "Remove", disabled = true,
    on_click = function()
        local index = list:selected()
        if not index then return end
        table.remove(people, index)
        list:set_rows(people)
        remove:set_disabled(list:selected() == nil)
        changed()
    end,
}

-- ---- Saving

local function save()
    local settings = {
        name = name:text(), theme = theme:selected(), sound = sound:is_on(), volume = volume:value(),
        notes = notes:text(), people = people,
    }
    local ok, problem = fs.write(FILE, json.write(settings))
    if ok then
        is_changed = false
    else
        ui.ask({ text = "The settings were not saved", details = tostring(problem), icon = "error" }, window)
    end
    return ok
end

local function close()
    if is_changed then
        local answer = ui.ask({ text = "Save the changes?", buttons = { "Save", "Do not save", "Cancel" } }, window)
        if answer == nil or answer == 3 or (answer == 1 and not save()) then return end
    end
    window:close()
end

window = assert(ui.window({
    title = "Settings",
    width = 520,
    on_close = close,
    menus = {
        { text = "File", items = {
            { text = "Save", key = "Ctrl+S", on_click = save },
            {},
            { text = "Close", key = "Ctrl+W", on_click = close },
        } },
    },
}, {
    ui.tabs {
        grow = true,
        pages = {
            { title = "General", controls = { name, ui.row { theme, volume }, sound, notes } },
            { title = "People", controls = {
                ui.row { new_name, new_city, ui.button { text = "Add", on_click = add } },
                list,
                ui.row { ui.space(), remove },
            } },
        },
    },
    ui.row {
        ui.space(),
        ui.button { text = "Cancel", cancel = true, on_click = close },
        ui.button { text = "Save", default = true, on_click = function() if save() then window:close() end end },
    },
}))
name:focus()
