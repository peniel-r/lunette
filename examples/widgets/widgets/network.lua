local look = require "look"

local received_row, received = look.line("Received")
local sent_row, sent = look.line("Sent")
local down = ui.graph { label = "Received in the last minute", height = 32, color = look.blue }
local up = ui.graph { label = "Sent in the last minute", height = 32, color = look.orange }

local function update(reading)
    received:set_text(look.bytes(reading.received) .. "/s")
    sent:set_text(look.bytes(reading.sent) .. "/s")
    down:push(reading.received)
    up:push(reading.sent)
end

return { title = "Network", controls = { received_row, down, sent_row, up }, update = update }
