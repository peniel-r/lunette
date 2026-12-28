-- lunette run examples/navidrome
-- A small player for a Navidrome server, above all other windows. List your server in app.toml, then sign in. The left
-- button of the mouse moves the window, the right one has a menu with all shortcuts
local library = require "library"
local player = require "player"
local server = require "server"
local songs = require "songs"

local FILE = "data/settings.json"
local WIDTH <const>, PADDING <const>, COVER <const> = 400, 16, 96
local TEXT_WIDTH <const> = WIDTH - 2 * PADDING - COVER - 12
local SIDE <const> = 117 -- Of the buttons beside the main one, whose text changes

-- What the button for repeating goes through, one after the other
local REPEATS <const> = { off = "all", all = "one", one = "off" }
local REPEAT_LABELS <const> = { off = "Repeat", all = "Repeat the queue", one = "Repeat this song" }

local settings = { top = true, is_large = true, volume = 70, is_shuffled = false, repeats = "off" } -- And x and y, once the user has moved it
for key, value in pairs(json.parse(fs.read(FILE) or "{}") or {}) do settings[key] = value end
player.volume = settings.volume / 100
player.is_shuffled, player.repeats = settings.is_shuffled == true,
    REPEATS[settings.repeats] and settings.repeats or "off"
songs.prepare()

local icons = {}
for _, name in ipairs { "play", "pause", "previous", "next", "note", "shuffle", "repeat", "repeat-one" } do
    icons[name] = assert(ui.load_icon("app/" .. name .. ".svg"))
end

local window, shelf   -- window is nil once the user has quit, and shelf is the library while it is open
local cover_of, cover -- The song that the cover belongs to
local show_player, show_sign_in

local function save()
    local ok, problem = fs.write(FILE, json.write(settings))
    if not ok then log.warn(problem.message) end
end

-- ---- The window

local function quit()
    if not window then return end
    player.changed, player.moved = function() end, function() end
    player.clear() -- Or the app would go on until the song is over
    window:close()
    window = nil   -- Tasks that still wait for the server look at this
end

-- A window cannot change its size. So another one opens at the same place, and then the old one goes. It is of frost,
-- since it floats above others. What is for reading has the material "pastel", and reaches the edges of the window
local function replace(title, controls)
    local old = window
    window = assert(ui.window({
        title = title,
        frame = false,
        material = "frost",
        width = WIDTH,
        padding = 0,
        layer = settings.top and "top" or "normal",
        x = settings.x,
        y = settings.y,
        on_move = function(x, y)
            settings.x, settings.y = x, y
            save()
        end,
        on_close = quit,
    }, controls))
    if old then old:close() end
    -- A higher one may reach below the screen. It is moved up, but the place that the user has chosen stays the same
    local x, y, width, height = table.unpack(window:place())
    for _, monitor in ipairs(system.monitors()) do
        local bottom, middle = monitor.work_y + monitor.work_height, x + width // 2
        if middle >= monitor.x and middle < monitor.x + monitor.width and y >= monitor.y
            and y < monitor.y + monitor.height and y + height > bottom then
            window:move(x, math.max(monitor.work_y, bottom - height))
        end
    end
end

local function toggle_library()
    settings.is_large = not settings.is_large
    save()
    show_player()
end

local set_menu

local function toggle_shuffle()
    settings.is_shuffled = not player.is_shuffled
    save()
    player.set_shuffled(settings.is_shuffled)
end

local function toggle_repeat()
    settings.repeats = REPEATS[player.repeats]
    save()
    player.set_repeats(settings.repeats)
end

function set_menu()
    window:set_menu {
        { text = "Play or pause", key = "Ctrl+P", on_click = player.toggle },
        { text = "Next song",     key = "Ctrl+N", on_click = player.next },
        { text = "Previous song", key = "Ctrl+B", on_click = player.previous },
        { text = "Shuffle",       key = "Ctrl+S", checked = player.is_shuffled, on_click = toggle_shuffle },
        { text = REPEAT_LABELS[player.repeats], key = "Ctrl+R", checked = player.repeats ~= "off",
            on_click = toggle_repeat },
        {},
        { text = "Library", key = "Ctrl+L", checked = settings.is_large, on_click = toggle_library },
        { text = "Search", key = "Ctrl+F", on_click = function()
            if not shelf then toggle_library() end
            shelf.search()
        end },
        { text = "Above other windows", checked = settings.top, on_click = function()
            settings.top = not settings.top
            window:set_layer(settings.top and "top" or "normal")
            save()
            set_menu()
        end },
        {},
        { text = "Sign out", on_click = function()
            local answer = ui.ask({
                text = "Sign out of Navidrome?",
                buttons = { "Sign out", "Cancel" },
                details = "The music stops, and next time you need your password again."
            }, window)
            if answer ~= 1 or not window then return end
            player.clear()
            server.sign_out()
            show_sign_in()
        end },
        { text = "Quit", key = "Ctrl+Q", on_click = quit },
    }
end

-- ---- The player

-- Labels break long texts into lines, for which there is no room. So this guesses how wide letters are
local function shorten(text, width)
    for at, code in utf8.codes(text, true) do
        local c = utf8.char(code)
        width = width -
        (code > 0x2E7F and 14 or c:find("[iljtfrI.,:;'|!()%[%] ]") and 4.5 or c:find("[mwMW@%%]") and 12.5
            or c:find("%u") and 9.5 or 7.8)
        if width < 0 then return text:sub(1, at - 1):gsub("%s+$", "") .. "…" end
    end
    return text
end

local function show_cover(control, song)
    if cover_of == (song and song.coverArt) then return end
    cover_of, cover = song and song.coverArt, nil
    local icon = song and songs.cover(song)
    if song and cover_of ~= song.coverArt then return end -- Another song came meanwhile
    cover = icon
    -- In a contrast theme an icon has one color, and a photo would be nothing but a square
    if window then control:set_icon(not system.info().is_high_contrast and cover or icons.note) end
end

function show_player()
    local seconds = 0 -- Of the song
    local wanted      -- Where the user moves the slider to, as a number that goes up with each change
    local picture = ui.icon { icon = not system.info().is_high_contrast and cover or icons.note, size = COVER,
        label = "Cover" }
    local title = ui.label { text = "", style = "strong", size = 16 }
    local artist = ui.label { text = "" }
    local detail = ui.label { text = "", style = "dim" }
    local passed = ui.label { text = "0:00", style = "dim", width = 48 }
    local total = ui.label { text = "0:00", style = "dim", width = 48, align = "right" }
    local place
    place = ui.slider { max = 1000, grow = true, on_change = function(value)
        local mine = {}
        wanted = mine
        passed:set_text(library.minutes(value / 1000 * seconds))
        time.sleep(0.25) -- Until the hand rests
        if wanted ~= mine then return end
        player.seek(value / 1000 * seconds)
        if wanted == mine then wanted = nil end
        player.moved()
    end }
    local previous = ui.button { text = "Previous", icon = icons.previous, width = SIDE, on_click = player.previous }
    local main = ui.button { text = "Play", icon = icons.play, grow = true, default = true, on_click = player.toggle }
    local next_one = ui.button { text = "Next", icon = icons.next, width = SIDE, on_click = player.next }
    local volume = ui.slider { label = "Volume", max = 100, step = 1, value = settings.volume, width = 100, grow = true,
        on_change = function(value)
            settings.volume = value
            player.set_volume(value / 100)
            time.sleep(1)
            if settings.volume == value then save() end
        end }
    local shuffle = ui.button { label = "Shuffle", icon = icons.shuffle, on = player.is_shuffled,
        on_click = toggle_shuffle }
    local again = ui.button { label = "Repeat", icon = icons["repeat"], on = false, on_click = toggle_repeat }
    local shown_repeats, shown_shuffled -- As the menu has them
    local parts = {
        ui.row({ picture, ui.column({ title, artist, detail }, { gap = 4, width = TEXT_WIDTH }) }, { height = COVER }),
        ui.row({ passed, place, total }, { gap = 4 }),
        ui.row({ previous, main, next_one }, { gap = 8 }),
        ui.row({ ui.button { text = settings.is_large and "Hide library" or "Library", on_click = toggle_library,
            width = 124 }, volume, shuffle, again }, { gap = 8 }),
    }
    local controls = { ui.column(parts, { padding = PADDING }) }
    shelf = settings.is_large and library.create() or nil
    if shelf then controls[2] = ui.column({ shelf.control }, { padding = PADDING, material = "pastel" }) end

    function player.moved()
        if wanted then return end
        local at = player.position()
        passed:set_text(library.minutes(at))
        place:set_value(seconds > 0 and at / seconds * 1000 or 0)
    end

    function player.changed()
        local song, state = player.song(), player.state
        local is_on = state == "playing" or state == "loading"
        seconds = song and song.duration or 0
        title:set_text(shorten(song and song.title or "Nothing is playing", TEXT_WIDTH * 1.7)) -- Up to two lines
        artist:set_text(shorten(song and song.artist or "Choose something in the library", TEXT_WIDTH))
        detail:set_text(shorten(player.problem or song and song.album or "", TEXT_WIDTH))
        total:set_text(library.minutes(seconds))
        main:set_text(is_on and "Pause" or "Play")
        main:set_icon(is_on and icons.pause or icons.play)
        main:set_disabled(not song)
        previous:set_disabled(not song)
        next_one:set_disabled(not player.has_next())
        if shown_repeats ~= player.repeats or shown_shuffled ~= player.is_shuffled then
            shown_repeats, shown_shuffled = player.repeats, player.is_shuffled
            shuffle:set_on(shown_shuffled)
            again:set_on(shown_repeats ~= "off")
            again:set_icon(icons[shown_repeats == "one" and "repeat-one" or "repeat"])
            again:set_label(REPEAT_LABELS[shown_repeats])
            set_menu()
        end
        place:set_disabled(not song)
        window:set_title(song and ("%s, %s"):format(song.title or "", song.artist or "") or "Navidrome")
        if shelf then shelf.update() end
        player.moved()
        async.start(show_cover, picture, song)
        if state == "loading" then
            async.start(function() -- Not for what takes only a moment
                time.sleep(0.7)
                if window and player.state == "loading" and player.song() == song then
                    detail:set_text("Loading")
                end
            end)
        end
    end

    replace("Navidrome", controls)
    player.changed() -- Also makes the menu
    if shelf then async.start(shelf.load) end
end

-- ---- Signing in

function show_sign_in(problem)
    shelf = nil
    player.changed, player.moved = function() end, function() end
    library.forget()
    local address = ui.input { label = "Server", text = server.suggestion(), hint = "http://192.168.1.10:4533" }
    local name = ui.input { label = "Name" }
    local password = ui.input { label = "Password", password = true }
    local message = ui.label { text = problem or "Your password is not saved, only a token made from it.", style = "dim" }
    local button
    button = ui.button { text = "Sign in", default = true, on_click = function()
        button:set_disabled(true)
        message:set_text("Asking the server")
        local ok, wrong = server.sign_in(address:text(), name:text(), password:text())
        if not window then return end
        if ok then return show_player() end
        message:set_text(wrong)
        button:set_disabled(false)
    end }
    replace("Navidrome", {
        ui.column({ ui.label { text = "Sign in to Navidrome", style = "title" } }, { padding = PADDING }),
        ui.column({ address, name, password, message }, { padding = PADDING, material = "pastel" }),
        ui.column({ ui.row { ui.space(), button } }, { padding = PADDING }),
    })
    window:set_menu { { text = "Quit", key = "Ctrl+Q", on_click = quit } }
    name:focus()
end

function server.signed_out(problem)
    if not window then return end
    player.clear()
    show_sign_in(problem)
end

if server.restore() then show_player() else show_sign_in() end
