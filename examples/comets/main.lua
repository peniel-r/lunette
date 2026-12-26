-- lunette run examples/comets
-- Shoot the comets. Arrow keys or W, A and D, Space shoots, P is a break. A gamepad works too
local WIDTH, HEIGHT = 800, 500
local TURN, PUSH, SHOT_SPEED, SHOT_TIME = 260, 320, 520, 1.1
local COLORS = { ship = "#e8f0ff", fire = "#ffb347", shot = "#7fffd4", comet = "#b8a28a", edge = "#e6d5c0" }
local POINTS = { 100, 50, 20 } -- For small, middle and large ones

local ship, comets, shots, sparks
local stars = {}
local points, best, lives, level = 0, 0, 0, 0
local is_paused, wait_for_shot = false, 0
local canvas, score

local random, sin, cos, rad = math.random, math.sin, math.cos, math.rad

for _ = 1, 90 do
    stars[#stars + 1] = { x = random() * WIDTH, y = random() * HEIGHT, size = random() * 1.6 + 0.4 }
end

-- ---- Things that fly

local function wrap(thing, margin)
    thing.x = (thing.x + margin) % (WIDTH + 2 * margin) - margin
    thing.y = (thing.y + margin) % (HEIGHT + 2 * margin) - margin
end

local function fly(thing, dt)
    thing.x, thing.y = thing.x + thing.dx * dt, thing.y + thing.dy * dt
end

local function near(a, b, distance)
    local x, y = a.x - b.x, a.y - b.y
    return x * x + y * y < distance * distance
end

local function new_comet(x, y, size)
    local angle, speed = random() * 360, (40 + random() * 50 + level * 5) * (4 - size) / 2
    local shape = {}
    for i = 0, 10 do
        local far = size * 14 * (0.75 + random() * 0.4)
        shape[#shape + 1] = cos(i / 11 * 2 * math.pi) * far
        shape[#shape + 1] = sin(i / 11 * 2 * math.pi) * far
    end
    comets[#comets + 1] = {
        x = x, y = y, size = size, shape = shape, angle = 0, spin = random() * 120 - 60,
        dx = cos(rad(angle)) * speed, dy = sin(rad(angle)) * speed,
    }
end

local function new_level()
    level = level + 1
    for _ = 1, 3 + level do -- From the edges, so never on the ship
        if random() < 0.5 then new_comet(0, random() * HEIGHT, 3) else new_comet(random() * WIDTH, 0, 3) end
    end
end

local function new_ship()
    ship = { x = WIDTH / 2, y = HEIGHT / 2, dx = 0, dy = 0, angle = -90, safe = 2.5 }
end

local function explode(x, y, count, color)
    for _ = 1, count do
        local angle, speed = random() * 2 * math.pi, 30 + random() * 160
        sparks[#sparks + 1] = {
            x = x, y = y, dx = cos(angle) * speed, dy = sin(angle) * speed, left = 0.3 + random() * 0.7, color = color,
        }
    end
end

local function show_score()
    best = math.max(best, points)
    score:set_text(("%d points   %d ships   level %d   best %d"):format(points, lives, level, best))
end

local function new_game()
    comets, shots, sparks = {}, {}, {}
    points, lives, level, is_paused = 0, 3, 0, false
    new_ship()
    new_level()
    show_score()
    canvas:focus()
end

-- ---- What the player wants

local function read_input()
    local turn, push, shoot = 0, 0, canvas:is_down("Space")
    if canvas:is_down("Left") or canvas:is_down("A") then turn = turn - 1 end
    if canvas:is_down("Right") or canvas:is_down("D") then turn = turn + 1 end
    if canvas:is_down("Up") or canvas:is_down("W") then push = 1 end
    for _, id in ipairs(gamepad.connected()) do
        turn = turn + gamepad.axis(id, "left_x")
        push = math.max(push, gamepad.axis(id, "right_trigger"))
        shoot = shoot or gamepad.is_down(id, "south")
    end
    return math.max(-1, math.min(1, turn)), push, shoot
end

-- ---- One step

local function hit_comet(index)
    local comet = table.remove(comets, index)
    points = points + POINTS[comet.size]
    explode(comet.x, comet.y, comet.size * 8, COLORS.edge)
    if comet.size > 1 then
        for _ = 1, 2 do new_comet(comet.x, comet.y, comet.size - 1) end
    end
    if #comets == 0 then new_level() end
    show_score()
end

local function lose_ship()
    explode(ship.x, ship.y, 40, COLORS.fire)
    lives = lives - 1
    ship = nil
    show_score()
    if lives > 0 then
        async.start(function()
            time.sleep(1.2)
            if not ship and lives > 0 then new_ship() end
        end)
    end
end

local function step_ship(dt)
    local turn, push, shoot = read_input()
    ship.angle = ship.angle + turn * TURN * dt
    ship.push = push
    ship.safe = ship.safe - dt
    local x, y = cos(rad(ship.angle)), sin(rad(ship.angle))
    local slower = 1 - 0.5 * dt
    ship.dx, ship.dy = (ship.dx + x * push * PUSH * dt) * slower, (ship.dy + y * push * PUSH * dt) * slower
    fly(ship, dt)
    wrap(ship, 12)
    wait_for_shot = wait_for_shot - dt
    if shoot and wait_for_shot <= 0 then
        wait_for_shot = 0.18
        shots[#shots + 1] = {
            x = ship.x + x * 14, y = ship.y + y * 14, left = SHOT_TIME,
            dx = ship.dx + x * SHOT_SPEED, dy = ship.dy + y * SHOT_SPEED,
        }
    end
end

local function step(dt)
    if ship then step_ship(dt) end
    for _, list in ipairs { shots, sparks } do
        for i = #list, 1, -1 do
            local thing = list[i]
            fly(thing, dt)
            thing.left = thing.left - dt
            if thing.left <= 0 then table.remove(list, i) end
        end
    end
    for i = #comets, 1, -1 do
        local comet = comets[i]
        fly(comet, dt)
        wrap(comet, comet.size * 14)
        comet.angle = comet.angle + comet.spin * dt
        for j = #shots, 1, -1 do
            if near(comet, shots[j], comet.size * 14 + 2) then
                table.remove(shots, j)
                hit_comet(i)
                break
            end
        end
        if ship and ship.safe <= 0 and comets[i] == comet and near(comet, ship, comet.size * 13 + 8) then lose_ship() end
    end
end

-- ---- Drawing. The game always has 800 by 500 units, however large the window is

local function draw_ship(g)
    if ship.safe > 0 and ship.safe * 8 % 2 < 1 then return end
    g:push()
    g:move(ship.x, ship.y)
    g:rotate(ship.angle)
    if ship.push > 0 then
        local far = -10 - (6 + random() * 10) * ship.push
        g:polygon({ -7, -5, far, 0, -7, 5 }, COLORS.fire)
    end
    g:polygon({ 15, 0, -10, -9, -6, 0, -10, 9 }, COLORS.ship)
    g:pop()
end

local function draw(g, dt)
    if not is_paused then step(dt) end
    local width, height = table.unpack(g:size())
    local scale = math.min(width / WIDTH, height / HEIGHT)
    g:move((width - WIDTH * scale) / 2, (height - HEIGHT * scale) / 2)
    g:scale(scale)
    g:clip(0, 0, WIDTH, HEIGHT)
    g:rect(0, 0, WIDTH, HEIGHT, "#0a0e1a")
    for _, star in ipairs(stars) do g:circle(star.x, star.y, star.size, "#ffffff70") end
    for _, comet in ipairs(comets) do
        g:push()
        g:move(comet.x, comet.y)
        g:rotate(comet.angle)
        g:polygon(comet.shape, COLORS.edge)
        g:scale(0.86)
        g:polygon(comet.shape, COLORS.comet)
        g:pop()
    end
    for _, shot in ipairs(shots) do g:circle(shot.x, shot.y, 2.5, COLORS.shot) end
    for _, spark in ipairs(sparks) do
        g:line(spark.x, spark.y, spark.x - spark.dx * 0.03, spark.y - spark.dy * 0.03, spark.color, 1.5)
    end
    if ship then draw_ship(g) end
    local text = lives == 0 and "Game over" or is_paused and "Break" or nil
    if text then g:text(text, WIDTH / 2, HEIGHT / 2 - 40, "#ffffff", { size = 48, bold = true, align = "center" }) end
end

-- ---- The window

local function pause()
    is_paused = lives > 0 and not is_paused
    canvas:focus()
end

canvas = ui.canvas {
    label = "The game", width = WIDTH, height = HEIGHT, grow = true, background = "#0a0e1a",
    on_frame = draw,
    on_key = function(key, down)
        if down and key == "P" then pause() end
        if down and key == "Enter" and lives == 0 then new_game() end
    end,
}
score = ui.label { text = "", grow = true }
new_game()
ui.window({ title = "Comets" }, {
    canvas,
    ui.row { score, ui.button { text = "Break", on_click = pause }, ui.button { text = "New game", on_click = new_game } },
})
canvas:focus()
