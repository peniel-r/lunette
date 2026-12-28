-- MD5, only because the Subsonic protocol signs in with it. It protects nothing by itself
local SHIFTS = { { 7, 12, 17, 22 }, { 5, 9, 14, 20 }, { 4, 11, 16, 23 }, { 6, 10, 15, 21 } }
local SINES = {}
for i = 1, 64 do SINES[i] = math.floor(math.abs(math.sin(i)) * 2 ^ 32) end

return function(text)
    local a0, b0, c0, d0 = 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476
    local length = #text
    text = text .. "\x80" .. ("\0"):rep((55 - length) % 64) .. ("<I8"):pack(length * 8)
    for block = 1, #text, 64 do
        local words = { ("<" .. ("I4"):rep(16)):unpack(text, block) }
        local a, b, c, d = a0, b0, c0, d0
        for i = 0, 63 do
            local round, mixed, word = i // 16 + 1, nil, nil
            if round == 1 then
                mixed, word = (b & c) | (~b & d), i
            elseif round == 2 then
                mixed, word = (d & b) | (~d & c), (5 * i + 1) % 16
            elseif round == 3 then
                mixed, word = b ~ c ~ d, (3 * i + 5) % 16
            else
                mixed, word = c ~ (b | (~d & 0xffffffff)), (7 * i) % 16
            end
            local sum = (a + mixed + SINES[i + 1] + words[word + 1]) & 0xffffffff
            local by = SHIFTS[round][i % 4 + 1]
            a, d, c, b = d, c, b, (b + (sum << by | sum >> (32 - by))) & 0xffffffff
        end
        a0, b0, c0, d0 = (a0 + a) & 0xffffffff, (b0 + b) & 0xffffffff, (c0 + c) & 0xffffffff, (d0 + d) & 0xffffffff
    end
    return (("<I4I4I4I4"):pack(a0, b0, c0, d0):gsub(".", function(c) return ("%02x"):format(c:byte()) end))
end
