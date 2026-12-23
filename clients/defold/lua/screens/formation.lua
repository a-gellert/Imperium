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

-- Look along the shortest arc, with a different response and turn rate for each man.
function M.face(m, target, dt)
	local diff = delta(target, m.facing)
	local limit = dt * 5.8 * m.pace
	local step = diff * (1 - math.exp(-dt * m.response))
	m.facing = m.facing + max(-limit, min(limit, step))
end

function M.step(u, m, tx, ty, z, dt, active)
	if not m.x or not active then
		m.x, m.y, m.facing = tx, ty, u.heading
		return
	end
	local dx, dy = tx - m.x, ty - m.y
	local distance = math.sqrt(dx * dx + dy * dy)
	if distance > 4 * z then u.walking_to_slot = true end
	local speed = u.contact and 115 or u.horse and 82 or 48
	local follow = 1 - math.exp(-dt * (u.contact and 6 or m.response))
	if distance > 0 then follow = min(follow, speed * z * m.pace * dt / distance) end
	m.x, m.y = m.x + dx * follow, m.y + dy * follow

	-- Turn into a long sidestep to regain a file. Backpedalling foot keeps its guard up.
	local target = u.heading
	if not u.contact and not u.backing and u.reforming and distance > 3 * z then
		local toward = delta(math.atan2(dy, dx), target)
		local weight = min(1, (distance / z - 3) / 10)
		target = target + max(-1.15, min(1.15, toward)) * weight
	end
	M.face(m, target, dt)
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
