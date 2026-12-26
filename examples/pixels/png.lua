-- Writes PNG files. The pixels are not compressed, which the format allows and which is enough for small pictures
local crcs = {}
for i = 0, 255 do
    local crc = i
    for _ = 1, 8 do crc = crc & 1 == 1 and 0xEDB88320 ~ crc >> 1 or crc >> 1 end
    crcs[i] = crc
end

local function crc32(text)
    local crc = 0xFFFFFFFF
    for i = 1, #text do crc = crcs[(crc ~ text:byte(i)) & 255] ~ crc >> 8 end
    return crc ~ 0xFFFFFFFF
end

local function adler32(text)
    local a, b = 1, 0
    for i = 1, #text do
        a = (a + text:byte(i)) % 65521
        b = (b + a) % 65521
    end
    return b << 16 | a
end

local function chunk(kind, data)
    return (">I4"):pack(#data) .. kind .. data .. (">I4"):pack(crc32(kind .. data))
end

local png = {}

-- `rows` are texts with red, green, blue and alpha for each pixel
function png.write(width, rows)
    local raw = "\0" .. table.concat(rows, "\0") -- In front of each row: no filter
    local blocks = {}
    for at = 1, #raw, 65535 do
        local part = raw:sub(at, at + 65534)
        local is_last = at + 65535 > #raw
        blocks[#blocks + 1] = ("<BI2I2"):pack(is_last and 1 or 0, #part, ~#part & 0xFFFF) .. part
    end
    return "\x89PNG\r\n\x1a\n" .. chunk("IHDR", (">I4I4BBBBB"):pack(width, #rows, 8, 6, 0, 0, 0))
        .. chunk("IDAT", "\x78\x01" .. table.concat(blocks) .. (">I4"):pack(adler32(raw))) .. chunk("IEND", "")
end

return png
