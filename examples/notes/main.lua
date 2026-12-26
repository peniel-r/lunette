-- lunette run examples/notes
-- An editor for text files. It has no capability at all, and still opens and saves whatever the user picks
local TYPES = { { name = "Text", patterns = { "*.txt", "*.md" } }, { name = "All files", patterns = { "*" } } }
local LONGEST = 100000 -- That fits into an editor

local window
local path -- nil as long as the text has no file
local saved = "" -- What is in the file
local line_end = "\r\n" -- As in the file. The editor itself only knows \n

local counts = ui.label { text = "", style = "dim" }
local editor

local function name() return path and path:match("[^/\\]+$") or "Untitled" end

local function show()
    local text = editor:text()
    local _, words = text:gsub("%S+", "")
    counts:set_text(("%d words, %d characters"):format(words, utf8.len(text)))
    if window then window:set_title((text ~= saved and "• " or "") .. name() .. " - Notes") end
end

editor = ui.editor { hint = "Write something, or open a file with Ctrl+O", grow = true, height = 360, on_change = show }

local function complain(what, details)
    ui.ask({ text = what, details = details, icon = "error" }, window)
end

-- ---- Files. All of these wait, for the user or for the disk, while the window goes on

local function save_as()
    local new, problem = ui.save_file({ types = TYPES, name = path and name() or "Untitled.txt" }, window)
    if problem then complain("Windows shows no dialog", problem.message) end
    if not new then return false end
    path = new
    return true
end

local function save()
    if not path and not save_as() then return false end
    local text = editor:text()
    local ok, problem = fs.write(path, (text:gsub("\n", line_end)))
    if not ok then
        complain("The file was not saved", problem.message)
        return false
    end
    saved = text
    show()
    return true
end

-- Whether what is in the editor may go
local function is_done()
    if editor:text() == saved then return true end
    local answer = ui.ask({ text = ("Save the changes to %s?"):format(name()), buttons = { "Save", "Do not save", "Cancel" } },
        window)
    return answer == 2 or (answer == 1 and save())
end

local function replace(text, new_path)
    path = new_path
    editor:set_text(text)
    saved = editor:text()
    show()
    editor:focus()
end

local function open()
    if not is_done() then return end
    local files = ui.open_files({ types = TYPES }, window)
    local file = files and files[1]
    if not file then return end
    local text, problem = fs.read(file)
    if not text then return complain("The file cannot be read", problem.message) end
    text = text:gsub("^\u{FEFF}", "") -- Some programs write this at the start
    local length = utf8.len(text)
    if not length or text:find("\0", 1, true) then return complain(file, "This is no text in UTF-8.") end
    if length > LONGEST then return complain(file, "This text is too long for the editor.") end
    line_end = (text:find("\r\n", 1, true) or not text:find("\n", 1, true)) and "\r\n" or "\n"
    replace(text, file)
end

-- ---- The window

local function new() if is_done() then replace("", nil) end end
local function close() if is_done() then window:close() end end

window = assert(ui.window({
    title = "Notes", width = 640, height = 480, on_close = close,
    menus = { { text = "File", items = {
        { text = "New", key = "Ctrl+N", on_click = new },
        { text = "Open...", key = "Ctrl+O", on_click = open },
        {},
        { text = "Save", key = "Ctrl+S", on_click = save },
        { text = "Save as...", key = "Ctrl+Shift+S", on_click = function() if save_as() then save() end end },
        {},
        { text = "Close", key = "Ctrl+W", on_click = close },
    } } },
}, { editor, counts }))
show()
editor:focus()
