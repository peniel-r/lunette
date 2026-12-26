-- The sounds, made of sines and noise. Each is a list of samples
local RATE <const> = 24000
local TURN <const> = 2 * math.pi

local function make(seconds, sample)
    local list = {}
    for i = 1, seconds * RATE // 1 | 0 do list[i] = sample((i - 1) / RATE) end
    return list
end

local function noise() return math.random() * 2 - 1 end

local function drum(low, high, seconds) -- A tone that falls quickly
    local phase = 0
    return make(seconds, function(t)
        phase = phase + (low + (high - low) * math.exp(-28 * t)) / RATE
        return math.sin(phase * TURN) * math.exp(-t * 5 / seconds)
    end)
end

local function hat(seconds)
    local before = 0
    return make(seconds, function(t) -- Only the high part of the noise
        local now = noise()
        local value = (now - before) * 0.35 * math.exp(-t * 6 / seconds)
        before = now
        return value
    end)
end

local function bass(pitch)
    return make(0.3, function(t)
        local x = t * pitch * TURN
        return (math.sin(x) + math.sin(2 * x) * 0.5 + math.sin(3 * x) * 0.3) * 0.5 * math.exp(-7 * t)
    end)
end

return {
    rate = RATE,
    { name = "Kick", samples = drum(45, 180, 0.4) },
    { name = "Snare", samples = make(0.22, function(t)
        return (noise() * 0.6 + math.sin(t * 190 * TURN) * 0.5) * math.exp(-18 * t)
    end) },
    { name = "Clap", samples = make(0.25, function(t)
        return noise() * 0.7 * math.exp(-22 * t) * (t < 0.03 and t % 0.01 < 0.005 and 0.3 or 1)
    end) },
    { name = "Hat", samples = hat(0.06) },
    { name = "Open hat", samples = hat(0.35) },
    { name = "Tom", samples = drum(95, 240, 0.35) },
    { name = "Bass C", samples = bass(65.4) },
    { name = "Bass G", samples = bass(98) },
}
