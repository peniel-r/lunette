-- Talks to Navidrome with the Subsonic protocol
local md5 = require "md5"

local FILE = "data/account.json"
local WRONG_PASSWORD = 40                       -- As the protocol says

local server = { signed_out = function(_) end } -- Called when the server takes the token no longer
local account                                   -- url, user, token and salt. The password itself is never kept

local function encode(text)
    return (tostring(text):gsub("[^%w%-_.~]", function(c) return ("%%%02X"):format(c:byte()) end))
end

-- The body of an answer, or nil, what the user should know, and the code of the protocol
local function fetch(from, method, query, timeout)
    local parts = {}
    local all = { u = from.user, t = from.token, s = from.salt, v = "1.16.1", c = "Lunette", f = "json" }
    for key, value in pairs(query or {}) do all[key] = value end
    for key, value in pairs(all) do parts[#parts + 1] = key .. "=" .. encode(value) end
    local response, problem = net.fetch(from.url .. "/rest/" .. method .. "?" .. table.concat(parts, "&"),
        { timeout = timeout or 15 })
    if not response then
        if problem.code == "denied" then return nil, "app.toml does not list this server." end
        if problem.code == "timeout" then return nil, "The server took too long to answer." end
        return nil, "The server cannot be reached: " .. problem.message
    end
    if not response.ok then return nil, ("The server answered %d."):format(response.status) end
    -- An error comes with the status 200, also in place of a song
    if (response.headers["content-type"] or ""):find("json", 1, true) then
        local answer = json.parse(response.body)
        answer = type(answer) == "table" and answer["subsonic-response"]
        if type(answer) ~= "table" then return nil, "This is not the answer of a Navidrome server." end
        if answer.status ~= "ok" then
            local wrong = type(answer.error) == "table" and answer.error or {}
            if wrong.code == WRONG_PASSWORD then return nil, "The name or the password is wrong.", wrong.code end
            return nil, tostring(wrong.message or "The server refused."), wrong.code
        end
        return answer
    end
    return response.body
end

local function ask(method, query, timeout)
    if not account then return nil, "You are signed out." end
    local asked = account
    local answer, problem, code = fetch(account, method, query, timeout)
    if code == WRONG_PASSWORD and account == asked then
        server.sign_out()
        server.signed_out("Navidrome wants you to sign in again.")
    end
    return answer, problem
end

-- A table, or nil and what the user should know
function server.ask(method, query)
    local answer, problem = ask(method, query)
    if type(answer) == "string" then return nil, "This is not the answer of a Navidrome server." end
    return answer, problem
end

-- The bytes of a song or a picture, or nil and what the user should know
function server.load(method, query, timeout)
    local answer, problem = ask(method, query, timeout)
    if type(answer) == "table" then return nil, "The server sent something else." end
    return answer, problem
end

-- ---- The account

function server.restore()
    local saved = json.parse(fs.read(FILE) or "null")
    if type(saved) == "table" and saved.url and saved.user and saved.token and saved.salt then account = saved end
    return account ~= nil
end

-- true, or nil and what the user should know
function server.sign_in(url, user, password)
    url = url:match("^%s*(.-)[/%s]*$")
    if not url:find("^https?://[^/]") then return nil, "The address begins with http:// or https://." end
    if user == "" or password == "" then return nil, "Enter your name and your password." end
    local salt = ("%08x%08x"):format(math.random(0, 0xffffffff), math.random(0, 0xffffffff))
    local new = { url = url, user = user, salt = salt, token = md5(password .. salt) }
    local answer, problem = fetch(new, "ping")
    if not answer then return nil, problem end
    if type(answer) ~= "table" then return nil, "This is not the answer of a Navidrome server." end
    account = new
    local ok, unsaved = fs.write(FILE, json.write(new))
    if not ok then log.warn("The account was not saved: " .. unsaved.message) end
    return true
end

function server.sign_out()
    account = nil
    fs.remove(FILE)
end

-- The first server that app.toml allows
function server.suggestion()
    local entry = (fs.read("app/app.toml") or ""):match('"net%.http"%s*=%s*%[%s*"([^"]+)"') or ""
    return (entry == "" or entry:find("://", 1, true)) and entry or "https://" .. entry
end

return server
