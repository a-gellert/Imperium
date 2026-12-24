-- screens/drill.lua — geometry of the drill ground: how a company of regiments falls in along a line the
-- player draws, and whether two regiments stand on the same ground. Millimetres of the field, headings in
-- thousandths of a degree as in the core. Nothing is drawn or ordered here.

local deploy_arm  -- set by deploy.lua, which knows the arms
local M = {}

local FIELD_W, FIELD_H = 360000, 240000
local GAP = 3000
M.SHORTEST = 9000  -- a shorter stroke is a click

function M.know(arm) deploy_arm = arm end

local function clamp(v, a, b) return math.max(a, math.min(b, v)) end

function M.heading(dx, dy) return math.floor(math.deg(math.atan2(dy, dx)) * 1000 + 0.5) % 360000 end

-- Half the room a turned rectangle takes along the axes.
function M.reach(hw, hd, face)
	local c, s = math.abs(math.cos(math.rad(face / 1000))), math.abs(math.sin(math.rad(face / 1000)))
	return c * hd + s * hw, s * hd + c * hw
end

-- Do two rectangles { x, y, hw, hd, face } overlap? Separating axes.
function M.overlap(a, b)
	local function axes(r)
		local h = math.rad(r.face / 1000)
		return math.cos(h), math.sin(h)
	end
	local ac, as = axes(a)
	local bc, bs = axes(b)
	local dx, dy = b.x - a.x, b.y - a.y
	for _, n in ipairs({ { ac, as }, { -as, ac }, { bc, bs }, { -bs, bc } }) do
		local function half(r, c, s) return r.hd * math.abs(n[1] * c + n[2] * s) + r.hw * math.abs(-n[1] * s + n[2] * c) end
		if math.abs(dx * n[1] + dy * n[2]) >= half(a, ac, as) + half(b, bc, bs) - 1 then return false end
	end
	return true
end

-- The regiments `list` = { { token, x, y }, ... } fall in along the stroke from (ax, ay) to (bx, by).
-- Drawn from left to right the front looks away from the player, from right to left towards him.
-- The length of the stroke decides how wide everybody stands; when even deep ranks have no room, the
-- marksmen (or simply the second half) make a second line. Returns { { token, x, y, ranks, face }, ... }.
function M.line(S, list, ax, ay, bx, by)
	local dx, dy = bx - ax, by - ay
	local len = math.sqrt(dx * dx + dy * dy)
	if #list == 0 or len < 1 then return {} end
	local ux, uy = dx / len, dy / len
	local nx, ny = -uy, ux
	local face = M.heading(nx, ny)
	local mx, my = (ax + bx) / 2, (ay + by) / 2
	local sorted = {}
	for i, r in ipairs(list) do sorted[i] = { token = r.token, along = r.x * ux + r.y * uy, arm = deploy_arm(S.ctx.types[r.token]) } end
	table.sort(sorted, function(a, b)
		if a.along ~= b.along then return a.along < b.along end
		return a.token < b.token
	end)

	local function size(token, ranks)
		local u = S.units[token]
		local e = S.extent(u and u.formation == 2 and 2 or 0, ranks)
		return e.hw, e.hd
	end
	local function total(row, ranks)
		local sum = (#row - 1) * GAP
		for _, r in ipairs(row) do sum = sum + size(r.token, ranks) * 2 end
		return sum
	end
	-- the widest ranks with room on the line; nil when there is none
	local function fits(row)
		for _, ranks in ipairs({ 1, 0, 2 }) do
			if total(row, ranks) <= len + 2000 then return ranks end
		end
		return nil
	end

	local rows = { sorted }
	if #sorted > 1 and not fits(sorted) then
		local front, back = {}, {}
		for _, r in ipairs(sorted) do
			local far = r.arm == "shot" or r.arm == "engine" or r.arm == "horseshot"
			table.insert(far and back or front, r)
		end
		if #front == 0 or #back == 0 then
			front, back = {}, {}
			for i, r in ipairs(sorted) do table.insert(i % 2 == 1 and front or back, r) end
		end
		rows = { front, back }
	end

	local out, behind = {}, 0
	for _, row in ipairs(rows) do
		local ranks = fits(row) or 2
		local width, deepest = total(row, ranks), 0
		-- what is left of the line goes between the regiments, but they stay neighbours
		local spare = #row > 1 and clamp((len - width) / (#row - 1), 0, 38000) or 0
		local at = -(width + spare * (#row - 1)) / 2
		for _, r in ipairs(row) do
			local hw, hd = size(r.token, ranks)
			local rx, ry = M.reach(hw, hd, face)
			local x, y = mx + ux * (at + hw) - nx * behind, my + uy * (at + hw) - ny * behind
			out[#out + 1] = { token = r.token, ranks = ranks, face = face,
				x = math.floor(clamp(x, rx + 1000, FIELD_W - rx - 1000)), y = math.floor(clamp(y, ry + 1000, FIELD_H - ry - 1000)) }
			at = at + hw * 2 + GAP + spare
			deepest = math.max(deepest, hd)
		end
		behind = behind + deepest * 2 + 9000
	end
	return out
end

-- Turns the places { token, x, y, face, ranks } as one body around their middle.
function M.turn(places, by)
	local cx, cy = 0, 0
	for _, p in ipairs(places) do cx, cy = cx + p.x / #places, cy + p.y / #places end
	local c, s = math.cos(math.rad(by / 1000)), math.sin(math.rad(by / 1000))
	local out = {}
	for i, p in ipairs(places) do
		local dx, dy = p.x - cx, p.y - cy
		out[i] = { token = p.token, ranks = p.ranks, face = math.floor(p.face + by) % 360000,
			x = math.floor(clamp(cx + dx * c - dy * s, 9000, FIELD_W - 9000)), y = math.floor(clamp(cy + dx * s + dy * c, 9000, FIELD_H - 9000)) }
	end
	return out
end

return M
