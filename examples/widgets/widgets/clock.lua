local hour = ui.label { text = "", size = 46, align = "center" }
local day = ui.label { text = "", style = "dim", align = "center" }
local shown

local function update()
    local now = time.date()
    if now.short_time ~= shown then -- Nothing is drawn as long as nothing changes
        shown = now.short_time
        hour:set_text(shown)
        day:set_text(now.long_date)
    end
end

update()
return { title = "Clock", controls = { ui.column({ hour, day }, { gap = 0 }) }, update = update }
