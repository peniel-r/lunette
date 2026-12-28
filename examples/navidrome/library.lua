-- The part below the player: albums, playlists, the queue and the search
local player = require "player"
local server = require "server"

local library = {}

local HEIGHT <const> = 270        -- Of each table in the tabs
local ALONE <const> = HEIGHT + 32 -- Of one in their place, so that nothing below moves
local PAGE <const> = 500          -- As many albums as the server gives at once
local QUEUE <const> = 3           -- The number of its tab

local albums, playlists           -- Kept while the app runs, so that the window opens again at once
local last_tab = 1

function library.minutes(seconds)
    seconds = math.floor(seconds or 0)
    if seconds >= 3600 then
        return ("%d:%02d:%02d"):format(seconds // 3600, seconds // 60 % 60, seconds % 60)
    end
    return ("%d:%02d"):format(seconds // 60, seconds % 60)
end

local function count(number, name) return ("%d %s%s"):format(number, name, number == 1 and "" or "s") end

function library.forget() albums, playlists, last_tab = nil, nil, 1 end

local function load_albums()
    local all = {}
    repeat
        local answer, problem = server.ask("getAlbumList2", { type = "alphabeticalByName", size = PAGE, offset = #all })
        if not answer then return nil, problem end
        local page = (answer.albumList2 or {}).album or {}
        table.move(page, 1, #page, #all + 1, all)
    until #page < PAGE
    return all
end

-- The songs of an album or a playlist
local function songs_of(item, kind)
    local answer, problem = server.ask(kind == "playlist" and "getPlaylist" or "getAlbum", { id = item.id })
    if not answer then return nil, problem end
    return kind == "playlist" and (answer.playlist or {}).entry or (answer.album or {}).song or {}
end

local function song_rows(list)
    local rows = {}
    for i, song in ipairs(list) do
        rows[i] = { song.title or "Without a title", song.artist or "", library.minutes(song.duration) }
    end
    return rows
end

local function song_columns()
    return { { title = "Title" }, { title = "Artist", width = 120 }, { title = "Time", width = 72, right = true } }
end

-- New controls each time, because a window that closes takes the functions of its controls with it
function library.create()
    local view = "browse" -- or "songs", "found"
    local inside = {}     -- The songs of what was opened
    local found = {}      -- { kind = "album" or "song", item = ... }
    local typed = 0       -- Goes up with each change of the search
    local came_from = "browse"
    local shown_index, show, open, tabs, search

    local status = ui.label { text = "", style = "dim" }
    local function say(text) status:set_text(text or "") end

    local album_table = ui.table { height = HEIGHT, rows = {}, on_open = function() open() end,
        columns = { { title = "Album" }, { title = "Artist", width = 150 } } }
    local playlist_table = ui.table { height = HEIGHT, rows = {}, on_open = function() open() end,
        columns = { { title = "Playlist" }, { title = "Songs", width = 80, right = true } } }
    local queue_table = ui.table { height = HEIGHT, rows = {}, columns = song_columns(), on_open = function() open() end }
    local song_table = ui.table { label = "Songs", height = ALONE, rows = {}, columns = song_columns(),
        on_open = function() open() end }
    local found_table = ui.table { label = "Found", height = ALONE, rows = {}, on_open = function() open() end,
        columns = { { title = "Name" }, { title = "Artist", width = 120 }, { title = "Kind", width = 72 } } }

    -- ---- What the buttons are about

    -- A list of songs and where to begin, or nil. `is_single` is for adding: then a song comes without the others
    local function chosen(is_single)
        local item, kind
        if view == "songs" then
            local index = song_table:selected()
            if is_single and index then return { inside[index] } end
            return inside, index
        elseif view == "found" then
            local entry = found[found_table:selected() or 0]
            if entry and entry.kind == "song" then return { entry.item } end
            item, kind = entry and entry.item, "album"
        elseif tabs:selected() == 1 then
            item, kind = (albums or {})[album_table:selected() or 0], "album"
        elseif tabs:selected() == 2 then
            item, kind = (playlists or {})[playlist_table:selected() or 0], "playlist"
        end
        if not item then
            say("Select something in the list first.")
            return nil
        end
        local list, problem = songs_of(item, kind)
        if not list or #list == 0 then
            say(problem or "There are no songs in it.")
            return nil
        end
        return list
    end

    local function is_queue() return view == "browse" and tabs:selected() == QUEUE end

    local function play_chosen()
        if is_queue() then
            if queue_table:selected() then player.go(queue_table:selected()) end
            return
        end
        local list, first = chosen(false)
        if list and #list > 0 then
            say(count(#list, "song") .. " in the queue")
            player.play_all(list, first)
        end
    end

    local function add_chosen()
        local list = chosen(true)
        if list and #list > 0 then
            say(count(#list, "song") .. " added to the queue")
            player.add(list)
        end
    end

    local back = ui.button { text = "Back", cancel = true, on_click = function()
        show(came_from)
        if came_from == "found" then
            found_table:focus()
        elseif tabs:selected() == 2 then
            playlist_table:focus()
        else
            album_table:focus()
        end
    end }
    local play = ui.button { text = "Play selected", grow = true, on_click = play_chosen }
    local add = ui.button { text = "Add to queue", grow = true, on_click = add_chosen }
    local remove = ui.button { text = "Remove", grow = true, on_click = function()
        if queue_table:selected() then player.remove(queue_table:selected()) end
    end }
    local clear = ui.button { text = "Clear", grow = true, on_click = player.clear }

    -- ---- What is shown

    local function say_count()
        local tab = tabs:selected()
        if view == "songs" then
            say(count(#inside, "song"))
        elseif view == "found" then
            say(#found > 0 and count(#found, "result") or "Nothing was found.")
        elseif tab == QUEUE then
            say(#player.queue > 0 and count(#player.queue, "song") or "The queue is empty.")
        elseif tab == 1 then
            say(albums and count(#albums, "album") or "Loading")
        else
            say(playlists and count(#playlists, "playlist") or "Loading")
        end
    end

    function show(what)
        view = what
        tabs:set_hidden(what ~= "browse")
        song_table:set_hidden(what ~= "songs")
        found_table:set_hidden(what ~= "found")
        back:set_hidden(what ~= "songs")
        add:set_hidden(is_queue())
        remove:set_hidden(not is_queue())
        clear:set_hidden(not is_queue())
        say_count()
    end

    local function open_songs(item, kind)
        came_from = view
        local list, problem = songs_of(item, kind)
        if view ~= came_from then return end -- The user went elsewhere meanwhile
        if not list then return say(problem) end
        inside = list
        song_table:set_text(item.name or "Songs")
        song_table:set_rows(song_rows(list))
        song_table:select(#list > 0 and 1 or nil)
        show("songs")
        song_table:focus()
    end

    -- A double click or Enter
    function open()
        if view == "songs" or is_queue() then return play_chosen() end
        if view == "found" then
            local entry = found[found_table:selected() or 0]
            if entry and entry.kind == "song" then return play_chosen() end
            if entry then open_songs(entry.item, "album") end
        elseif tabs:selected() == 1 then
            local album = (albums or {})[album_table:selected() or 0]
            if album then open_songs(album, "album") end
        else
            local playlist = (playlists or {})[playlist_table:selected() or 0]
            if playlist then open_songs(playlist, "playlist") end
        end
    end

    local function fill_albums()
        local rows = {}
        for i, album in ipairs(albums) do rows[i] = { album.name or "Without a name", album.artist or "" } end
        album_table:set_rows(rows)
    end

    local function fill_playlists()
        local rows = {}
        for i, playlist in ipairs(playlists) do
            rows[i] = { playlist.name or "Without a name", tostring(playlist.songCount or 0) }
        end
        playlist_table:set_rows(rows)
    end

    local function look_for(text)
        typed = typed + 1
        local mine = typed
        if not text:find("%S") then
            found = {}
            return show("browse")
        end
        time.sleep(0.3) -- Until the user stops writing
        if mine ~= typed then return end
        local answer, problem = server.ask("search3", { query = text, artistCount = 0, albumCount = 30, songCount = 100 })
        if mine ~= typed then return end
        local rows, result = {}, answer and answer.searchResult3 or {}
        found = {}
        local function put(kind, name, item)
            found[#found + 1] = { kind = kind:lower(), item = item }
            rows[#rows + 1] = { name or "", item.artist or "", kind }
        end
        for _, album in ipairs(result.album or {}) do put("Album", album.name, album) end
        for _, song in ipairs(result.song or {}) do put("Song", song.title, song) end
        found_table:set_rows(rows)
        found_table:select(#rows > 0 and 1 or nil)
        show("found")
        if problem then say(problem) end
    end

    search = ui.input { hint = "Search your music", on_change = look_for,
        on_submit = function() if #found > 0 then found_table:focus() end end }
    tabs = ui.tabs { selected = last_tab, on_change = function(index)
        last_tab = index
        show("browse")
    end, pages = {
        { title = "Albums",    controls = { album_table } },
        { title = "Playlists", controls = { playlist_table } },
        { title = "Queue",     controls = { queue_table } },
    } }

    local self = {
        control = ui.column({ search, tabs, song_table, found_table, status, ui.row({ back, play, add, remove, clear },
            { gap = 8 }) }, { gap = 8 }),
    }

    show("browse") -- Before the window opens, which is as high as what is shown then

    function self.search()
        search:focus()
    end

    -- After the player has changed
    function self.update()
        queue_table:set_rows(song_rows(player.queue))
        if player.index > 0 then queue_table:select(player.index) end
        if is_queue() and shown_index ~= #player.queue then say_count() end
        shown_index = #player.queue
    end

    function self.load()
        if albums then fill_albums() end
        if playlists then fill_playlists() end
        show("browse")
        local problem, late -- Of the albums, and of the playlists
        if not albums then
            albums, problem = load_albums()
            if albums then fill_albums() end
        end
        if not playlists then
            local answer
            answer, late = server.ask("getPlaylists")
            playlists = answer and ((answer.playlists or {}).playlist or {})
            if playlists then fill_playlists() end
        end
        if view == "browse" then
            say_count()
            if problem or late then say(problem or late) end
        end
    end

    return self
end

return library
