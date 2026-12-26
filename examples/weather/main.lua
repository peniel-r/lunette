-- lunette run examples/weather
-- The weather of the next days, from open-meteo.com, which needs no account. It is told the place that you search for,
-- and nothing else
local FILE = "data/place.json"
local SKY = { -- By the codes of the World Meteorological Organization, up to each number
    { 0, "Clear" }, { 2, "Some clouds" }, { 3, "Cloudy" }, { 48, "Fog" }, { 57, "Drizzle" }, { 67, "Rain" },
    { 77, "Snow" }, { 82, "Showers" }, { 86, "Snow showers" }, { 99, "Thunderstorm" },
}
local DAY = 86400

local window, search
local places = {} -- What the last search has found

local title = ui.label { text = "Where are you?", style = "title" }
local now = ui.label { text = "", size = 40 }
local more = ui.label { text = "", style = "dim" }
local hours = ui.graph { label = "Temperature of the next 24 hours", count = 24, height = 70, color = "#ffb454" }
local hours_text = ui.label { text = "", style = "dim" }
local days = ui.table {
    label = "The next days", height = 250, rows = {},
    columns = { { title = "Day" }, { title = "Sky" }, { title = "Low", width = 60, right = true },
        { title = "High", width = 60, right = true }, { title = "Rain", width = 80, right = true } },
}
local result = ui.column({ now, more, hours, hours_text, days }, { hidden = true })

-- ---- The service

-- An answer as a table, or nil and what the user should know
local function ask(host, path, query)
    local parts = {}
    for key, value in pairs(query) do
        value = tostring(value):gsub("[^%w%-_.,]", function(c) return ("%%%02X"):format(c:byte()) end)
        parts[#parts + 1] = key .. "=" .. value
    end
    local response, problem = net.fetch(("https://%s%s?%s"):format(host, path, table.concat(parts, "&")), { timeout = 10 })
    if not response then return nil, problem.message end
    local answer = json.parse(response.body)
    if not response.ok or type(answer) ~= "table" then
        return nil, type(answer) == "table" and answer.reason or ("the service answered %d"):format(response.status)
    end
    return answer
end

local function sky(code)
    for _, entry in ipairs(SKY) do if code <= entry[1] then return entry[2] end end
    return ""
end

local function degrees(value) return value and ("%.0f°"):format(value) or "" end

local function weekday_names()
    local names = {}
    for i = 0, 6 do
        local date = time.date(time.unix() + i * DAY)
        names[date.weekday] = date.weekday_name
    end
    return names
end

-- ---- What is shown

local function show_hours(hourly, from)
    local values, low, high = {}, math.huge, -math.huge
    for i, at in ipairs(hourly.time) do
        local value = hourly.temperature_2m[i]
        if at + 3600 > from and #values < 24 and value then
            values[#values + 1] = value
            low, high = math.min(low, value), math.max(high, value)
        end
    end
    for i, value in ipairs(values) do values[i] = value - low + 1 end -- A graph begins at 0
    hours:set_values(values)
    hours_text:set_text(#values > 0 and ("The next 24 hours: %s to %s"):format(degrees(low), degrees(high)) or "")
end

local function show_days(daily, offset)
    local rows, names = {}, weekday_names()
    for i, at in ipairs(daily.time) do
        local weekday = ((at + offset) // DAY + 3) % 7 + 1 -- 1970 began with a Thursday
        rows[i] = {
            i == 1 and "Today" or names[weekday], sky(daily.weather_code[i] or 100),
            degrees(daily.temperature_2m_min[i]), degrees(daily.temperature_2m_max[i]),
            ("%.1f mm"):format(daily.precipitation_sum[i] or 0),
        }
    end
    days:set_rows(rows)
end

local function show(place)
    title:set_text(place.name)
    local answer, problem = ask("api.open-meteo.com", "/v1/forecast", {
        latitude = place.latitude, longitude = place.longitude, timezone = "auto", timeformat = "unixtime",
        current = "temperature_2m,relative_humidity_2m,weather_code,wind_speed_10m",
        hourly = "temperature_2m", daily = "weather_code,temperature_2m_min,temperature_2m_max,precipitation_sum",
    })
    result:set_hidden(not answer)
    if not answer then return ui.ask({ text = "There is no forecast", details = problem, icon = "error" }, window) end
    local current = answer.current
    now:set_text(("%s  %s"):format(degrees(current.temperature_2m), sky(current.weather_code)))
    more:set_text(("Wind %.0f km/h, humidity %.0f %%"):format(current.wind_speed_10m, current.relative_humidity_2m))
    show_hours(answer.hourly, current.time)
    show_days(answer.daily, answer.utc_offset_seconds)
    fs.write(FILE, json.write(place)) -- For the next start. Without it the user searches again
end

local found = ui.choice { hint = "Several places have this name", items = {}, hidden = true,
    on_change = function(index) show(places[index]) end }

search = ui.input {
    label = "Place", hint = "Such as Lisbon, then Enter",
    on_submit = function(text)
        if text == "" then return end
        local answer, problem = ask("geocoding-api.open-meteo.com", "/v1/search", { name = text, count = 8 })
        if not answer then return ui.ask({ text = "The search failed", details = problem, icon = "error" }, window) end
        places = {}
        local names = {}
        for i, place in ipairs(answer.results or {}) do
            local parts = { place.name }
            for _, part in ipairs { place.admin1 or "", place.country or "" } do
                if part ~= "" and part ~= parts[#parts] then parts[#parts + 1] = part end
            end
            names[i] = table.concat(parts, ", ")
            places[i] = { name = names[i], latitude = place.latitude, longitude = place.longitude }
        end
        found:set_items(names)
        found:set_hidden(#names < 2)
        if #names == 0 then return ui.ask({ text = ("There is no place named %s"):format(text) }, window) end
        found:select(1)
        show(places[1])
    end,
}

window = assert(ui.window({ title = "Weather", width = 460, height = 730 }, {
    search, found, title, result, ui.space(),
    ui.row { ui.space(), ui.button { text = "Data by Open-Meteo.com",
        on_click = function() process.open("https://open-meteo.com/") end } },
}))
search:focus()

local last = json.parse(fs.read(FILE) or "null")
if type(last) == "table" and last.name and last.latitude and last.longitude then show(last) end
