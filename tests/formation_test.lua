-- Run from the repository root with LuaJIT. No Defold GUI required.
local drill = dofile("clients/defold/lua/screens/formation.lua")
local pi, dt = math.pi, 1 / 60

local function line()
	local u = { x = 0, y = 0, heading = pi / 2, hw = 48, hd = 12, rows = 3, cols = 12, soldiers = {} }
	for i = 1, 36 do
		local row, col = math.floor((i - 1) / 12), (i - 1) % 12
		local x = (col - 5.5) * 8
		u.soldiers[i] = { x = x, y = 8 - 8 * row, fx = x / u.hw, row = row,
			facing = u.heading, response = 5 + i % 7, pace = 1 }
	end
	drill.update(u, dt, true)
	return u
end

local function pivot(u, radians)
	local start = u.heading
	for tick = 1, 40 do
		u.heading = (start + radians * tick / 40) % (2 * pi)
		for frame = 1, 3 do drill.update(u, dt, true) end
	end
	for frame = 1, 12 do drill.update(u, dt, true) end
end

local u = line()
local front, rear = u.soldiers[1], u.soldiers[36]
table.remove(u.soldiers, 7)
pivot(u, -pi)
assert(u.soldiers[1] == rear and rear.row == 0 and front.row == 2)
assert(front.fx > 0 and rear.fx < 0 and #u.soldiers == 35)

-- A quarter turn should let the men on the new front take the first rank.
u = line()
pivot(u, -pi / 2)
local distance = 0
for i, m in ipairs(u.soldiers) do
	assert(m.row == math.floor((i - 1) / u.cols))
	distance = distance + (m.x - (8 - m.row * 8)) ^ 2 + (m.y + u.hw * m.fx) ^ 2
end
assert(distance < 36 * 1400, "files crossed the entire line")

u = line()
u.moved, u.y = true, -8
drill.update(u, dt, true)
local m = u.soldiers[1]
local from = m.y
drill.step(u, m, m.x, from - 8, 1, dt, true)
assert(u.backing and m.y == from and m.hold > 0, "the word has not reached him yet")
local top = 0
for frame = 1, 120 do
	local y = m.y
	drill.step(u, m, m.x, from - 8, 1, dt, true)
	top = math.max(top, (y - m.y) / dt)
end
assert(math.abs(m.y - from + 8) < 0.5 and m.facing == u.heading)
assert(top > 4 and top < 14, "a man walks, he does not jump")
-- The simulation still knows the direction when the camera clamps the centre.
u.stepping_back, u.contact = true, true
u.backing = false
drill.update(u, dt, true)
assert(u.backing)
drill.step(u, m, m.x + 10, m.y - 8, 1, dt, true)
assert(m.facing == u.heading)
u.stepping_back, u.contact, u.moved = false, false, false
drill.update(u, dt, true)
assert(not u.backing)
u.rows, u.cols = 2, 18
drill.ranks(u)
assert(#u.soldiers == 36 and m.row < 2)

-- A gap in the first rank is filled from behind, file by file.
u = line()
local gone = table.remove(u.soldiers, 4)
drill.close(u, gone)
local ranks = { 0, 0, 0 }
for _, s in ipairs(u.soldiers) do ranks[s.row + 1] = ranks[s.row + 1] + 1 end
assert(ranks[1] == 12 and ranks[2] == 12 and ranks[3] == 11)

-- The picture of the regiment gathers way instead of jumping from tick to tick.
u = line()
drill.follow(u, dt, true)
local last, jump = u.sy, 0
for tick = 1, 40 do
	u.y = u.y + 0.25
	for frame = 1, 3 do
		drill.follow(u, dt, true)
		jump, last = math.max(jump, u.sy - last), u.sy
	end
end
assert(jump < 0.1 and u.y - u.sy < 1 and math.abs(u.vy - 5) < 0.6)

m = { facing = 0, response = 8, pace = 1 }
m.facing = math.rad(359)
drill.face(m, math.rad(1), dt)
assert(m.facing > math.rad(359) and m.facing < math.rad(361))
print("Formation tests passed")
