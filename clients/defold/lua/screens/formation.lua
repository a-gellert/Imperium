-- Visual drill only. The simulation owns the centre, footprint and combat facing.
local M = {}
local pi, abs, min, max = math.pi, math.abs, math.min, math.max

local function delta(a, b)
	return (a - b + pi) % (2 * pi) - pi
end

-- Exchange men, keeping the slots in front-to-back order for casualties and strikes.
-- A swap shortens the sum of squared walks if the two projections are reversed.
-- Only run on reforming, never per frame during the march.
local function reform(u)
	local men = u.soldiers
	local c, s = math.cos(u.heading), math.sin(u.heading)
	for _, m in ipairs(men) do
		m.right = m.x * s - m.y * c
		m.ahead = m.x * c + m.y * s
	end
	local step = 2 * u.hd / u.rows
	for pass = 1, 4 do
		local changed = false
		for i = 1, #men - 1 do
			local a = men[i]
			for j = i + 1, #men do
				local b = men[j]
				if (a.right - b.right) * (a.fx - b.fx) * u.hw
					+ (a.ahead - b.ahead) * (b.row - a.row) * step < 0 then
					a.fx, b.fx = b.fx, a.fx
					a.row, b.row = b.row, a.row
					men[i], men[j] = b, a
					a, changed = b, true
				end
			end
		end
		if not changed then break end
	end
	u.reforming = true
end

-- Keep survivors and their stride when the player changes the depth of the ranks.
function M.ranks(u)
	local count = #u.soldiers
	local cols = math.ceil(count / u.rows)
	for i, m in ipairs(u.soldiers) do
		m.row = math.floor((i - 1) / cols)
		local width = min(cols, count - m.row * cols)
		m.fx = ((i - 1) % cols - (width - 1) / 2) * 2 / u.cols
	end
	reform(u)
	u.axis = u.heading
end

-- Somebody fell: the man behind him steps into the gap, and the next one into his place.
function M.close(u, gone)
	local fx, row = gone.fx, gone.row
	while true do
		local best, off
		for _, m in ipairs(u.soldiers) do
			if m.row == row + 1 then
				local d = abs(m.fx - fx)
				if not off or d < off then best, off = m, d end
			end
		end
		if not best or off > 3 / u.cols then return end
		best.fx, fx = fx, best.fx
		best.row, row = row, best.row
		best.hold = 0.15 + 0.25 * (0.5 + 0.5 * math.sin(best.seed or 0))
	end
end

-- The core moves a regiment in steps, 20 a second, and starts and stops it at once. The picture follows with
-- some weight: `vx, vy` is how fast the whole regiment goes now, in pixels a second.
function M.follow(u, dt, active)
	if not u.sx or not active then
		u.sx, u.sy, u.vx, u.vy = u.x, u.y, 0, 0
		return
	end
	local k = 1 - math.exp(-dt * 9)
	local x, y = u.sx + (u.x - u.sx) * k, u.sy + (u.y - u.sy) * k
	local w = 1 - math.exp(-dt * 7)
	u.vx, u.vy = u.vx + ((x - u.sx) / dt - u.vx) * w, u.vy + ((y - u.sy) / dt - u.vy) * w
	u.sx, u.sy = x, y
end

-- A turn in place comes from the core as a series of small angles at 20 Hz.
-- Men turn on their feet and draw in while the order is being carried out.
-- Wait for a stable heading before deciding which files become the new front.
function M.update(u, dt, active)
	local h = u.heading
	local c, s = math.cos(h), math.sin(h)
	if not u.axis or not active then
		u.axis, u.last_heading, u.still = h, h, 0
		u.backing = u.stepping_back or false
	elseif u.stepping_back then
		u.backing = true
	elseif u.x ~= u.last_x or u.y ~= u.last_y then
		u.backing = (u.x - u.last_x) * c + (u.y - u.last_y) * s < -0.01
	elseif not u.moved then
		u.backing = false
	end
	local going = u.moved or h ~= u.last_heading
	if active and going and not u.going and not u.contact then
		for _, m in ipairs(u.soldiers) do
			m.hold = m.row * 0.09 + 0.22 * (0.5 + 0.5 * math.sin((m.seed or 0) * 7))
		end
	end
	if going then u.going, u.rest = true, 0
	else
		u.rest = (u.rest or 0) + dt
		if u.rest > 0.4 then u.going = false end
	end
	u.last_x, u.last_y = u.x, u.y
	u.still = h == u.last_heading and u.still + dt or 0
	u.last_heading = h
	local angle = delta(h, u.axis)
	if u.moved or u.contact or u.still >= 0.12 then
		if abs(angle) > pi * 0.75 then
			-- About face: reverse the slot labels, even when there are holes in the ranks.
			local men = u.soldiers
			for _, m in ipairs(men) do
				m.fx, m.row = -m.fx, u.rows - 1 - m.row
			end
			for i = 1, math.floor(#men / 2) do
				local j = #men + 1 - i
				men[i], men[j] = men[j], men[i]
			end
			angle = delta(angle, pi)
		end
		if abs(angle) > 0.5 then reform(u) end
		u.axis, angle = h, 0
	end
	local bend = math.sin(angle)
	u.gather = abs(bend)
	local line = u.axis + 0.38 * bend * math.cos(angle)
	u.line_cos, u.line_sin = math.cos(line), math.sin(line)
	u.walking_to_slot = false
end

-- Look along the shortest arc, with a different response and turn rate for each man; a horse comes round slower.
function M.face(m, target, dt, rate)
	local diff = delta(target, m.facing)
	local limit = dt * (rate or 5.8) * m.pace
	local step = diff * (1 - math.exp(-dt * m.response))
	m.facing = m.facing + max(-limit, min(limit, step))
end

-- What legs can do, in pixels a second (2.4 to a metre): the pace of a man who hurries to his place, how fast
-- he gets going, how fast he turns.
local FOOT = { pace = 11, push = 30, turn = 4.2 }
local HORSE = { pace = 30, push = 44, turn = 2.5 }
local FIGHT = { pace = 58, push = 420, turn = 6 }

-- One man goes to his place (tx, ty) like a man: he starts when the word has reached him, gathers speed, looks
-- where he goes and turns to the front again when he has come. `aim`: whom he fights.
function M.step(u, m, tx, ty, z, dt, active, aim)
	if not m.x or not active then
		m.x, m.y, m.facing = tx, ty, u.heading
		m.vx, m.vy, m.gait = 0, 0, m.gait or (m.seed or 0)
		return
	end
	local kind = (u.contact and not u.backing) and FIGHT or u.horse and HORSE or FOOT
	local hurry = u.tempo or 1
	m.vx, m.vy = m.vx or 0, m.vy or 0
	local dx, dy = tx - m.x, ty - m.y
	local distance = math.sqrt(dx * dx + dy * dy)
	if distance > 4 * z then u.walking_to_slot = true end
	local ux, uy = u.vx or 0, u.vy or 0
	local own = math.sqrt(ux * ux + uy * uy)
	local wx, wy
	if (m.hold or 0) > 0 then
		m.hold = m.hold - dt * hurry
		wx, wy = 0, 0
	else
		-- with the regiment, and to his own place in it; who is far behind runs
		local gain = kind == FIGHT and 9 or 2.6
		wx, wy = ux + dx * gain, uy + dy * gain
		local most = (max(kind.pace * hurry, own * 1.45) + max(0, distance - 26 * z) * 0.5) * z * m.pace
		local want = math.sqrt(wx * wx + wy * wy)
		if want > most then wx, wy = wx * most / want, wy * most / want end
	end
	local ax, ay = wx - m.vx, wy - m.vy
	local change, push = math.sqrt(ax * ax + ay * ay), kind.push * hurry * z * dt
	if change > push then ax, ay = ax * push / change, ay * push / change end
	m.vx, m.vy = m.vx + ax, m.vy + ay
	m.x, m.y = m.x + m.vx * dt, m.y + m.vy * dt
	local v = math.sqrt(m.vx * m.vx + m.vy * m.vy)
	m.gait = (m.gait or 0) + v * dt * (u.horse and 0.55 or 1.05)
	m.stride = v / max(1, hurry)

	-- He looks along his way while he has some way to go. Backpedalling foot keeps its guard up.
	local target = aim or u.heading
	if not u.contact and not u.backing and v > 2 * z then
		local lag = min(1, max(0, distance / z - 3) / 9)
		local turn = delta(math.atan2(m.vy, m.vx), target) * lag
		target = target + (u.horse and turn or max(-1.9, min(1.9, turn)))
	end
	M.face(m, target, dt, kind.turn * (0.5 + 0.5 * hurry))
end

-- Give passing neighbours room to step around one another. Only check pairs
-- during a manoeuvre, and leave close combat and naturally tight columns alone.
function M.space(u, z, dt)
	if not u.walking_to_slot then u.reforming = false end
	if not u.backing and (u.contact or (not u.reforming and u.gather < 0.1)) then return end
	local gap = min(4.6 * z, 1.6 * u.hw / u.cols, 1.6 * u.hd / u.rows)
	local men = u.soldiers
	local push = 0.5 * (1 - math.exp(-dt * 36))
	for i = 1, #men - 1 do
		local a = men[i]
		for j = i + 1, #men do
			local b = men[j]
			local dx, dy = a.x - b.x, a.y - b.y
			local d2 = dx * dx + dy * dy
			if d2 < gap * gap and d2 > 0 then
				local k = (gap / math.sqrt(d2) - 1) * push
				a.x, a.y = a.x + dx * k, a.y + dy * k
				b.x, b.y = b.x - dx * k, b.y - dy * k
			end
		end
	end
end

return M
