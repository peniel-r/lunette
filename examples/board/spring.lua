-- Moves a number to where it should be: fast at first, then calm, and never too far. The controls of Lunette move in
-- the same way. For another place midway set `target` again: it goes on from where it is, as fast as it was
local spring = {}
spring.__index = spring

-- The longer the way, the more time it takes. `share` below 1 makes it faster: one of two directions gets 0.6, so
-- that the way is a curve
function spring.new(value, target, distance, share)
    local seconds = math.max(0.12, math.min(0.4, 0.09 + 0.007 * math.sqrt(math.abs(distance or target - value))))
    if not system.info().has_animations then value = target end
    return setmetatable({ value = value, target = target, speed = 0, rate = 6.6384 / (seconds * (share or 1)) }, spring)
end

-- `dt` in seconds, as `on_frame` has it. Whether it still moves
function spring:step(dt)
    local away = self.value - self.target
    local push = self.speed + self.rate * away
    local decay = math.exp(-self.rate * dt)
    self.value = self.target + (away + push * dt) * decay
    self.speed = (self.speed - self.rate * push * dt) * decay
    if math.abs(self.value - self.target) >= 0.5 or math.abs(self.speed) >= 10 then return true end
    self.value, self.speed = self.target, 0
    return false
end

return spring
