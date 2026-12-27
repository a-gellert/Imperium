-- screens/deploy.lua — the player draws up his army before a campaign battle: drags the regiments
-- inside his zone, draws the front they fall in along, chooses how deep they stand and gives every one its
-- own order. The core keeps the
-- plan: each change is sent as a "deploy" command and the plan is read back; what the core refuses
-- is undone here.

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")
local fmt = require("lua.ui.fmt")
local drill = require("lua.screens.drill")
local hand = require("lua.screens.hand")
local sounds = require("lua.sounds")
local siege = require("lua.screens.siege")

local M = {}

local T, F = fmt.t, fmt.f
local function v3(x, y) return vmath.vector3(x, y, 0) end

-- What every arm can be told; the core refuses the rest (suits() of battle.cpp).
local ARM = { slingers = "shot", archers = "shot", javelineers = "shot", velites = "shot", peltasts = "shot", cretan_archers = "shot", balearic_slingers = "shot",
	persian_bows = "shot", rhodian_slingers = "shot", thracian_peltasts = "shot", camel_archers = "horseshot",
	thessalian_cavalry = "horse", companions = "horse", cataphracts = "horse",
	horse_archers = "horseshot", numidian_cavalry = "horseshot", scythian_archers = "horseshot",
	soliferrum = "shot", tarentine_cavalry = "horseshot", equites = "horse", scythed_chariots = "horse",
	light_cavalry = "horse", shock_cavalry = "horse", noble_cavalry = "horse", chariots = "horse",
	war_elephants = "beast", war_dogs = "beast", ballista = "engine" }
local ORDERS = {
	foot = { "advance", "charge", "hold", "brace", "reserve", "screen" },
	shot = { "skirmish", "advance", "hold", "reserve", "screen" },
	horseshot = { "skirmish", "raid", "advance", "hold", "reserve", "screen" },
	horse = { "raid", "charge", "advance", "hold", "reserve", "screen" },
	beast = { "advance", "charge", "hold", "reserve", "screen" },
	engine = { "advance", "hold", "reserve", "screen" },
}
local ORDER_ICON = { advance = "march", hold = "walls", reserve = "hourglass", screen = "alliance", charge = "battle", brace = "spearmen", skirmish = "archers", raid = "light_cavalry", move = "roads", withdraw = "peace" }
local AIMED = { advance = true, charge = true, raid = true, skirmish = true }  -- orders with an enemy to go for
local ROUTED = { advance = true, raid = true, move = true }                      -- orders with a way to follow
M.ORDER_ICON = ORDER_ICON
function M.arm(unit_type) return ARM[unit_type] or "foot" end
drill.know(M.arm)
siege.arm = M.arm
M.k = 1  -- thickness of the lines at the present distance of the camera (S.ui)
local CONDITIONS = { "near60", "line", "ally", "t30", "t60" }
local RANKS = { { 1, "wide" }, { 0, "normal" }, { 2, "deep" } }
local STANCES = { "standard", "attack", "hold", "flank", "generals" }
local MAX_POINTS = 6
local GRID = 1000

local function unit_name(S, token) return fmt.unit("base:" .. (S.ctx.types[token] or "")) end

function M.active(S)
	return S.plan ~= nil and S.view ~= nil and S.view.phase == "deployment"
end

local function by_token(S, token)
	for _, r in ipairs(S.plan and S.plan.regiments or {}) do
		if r.token == token then return r end
	end
	return nil
end

-- Reads the plan of the core; without one (the skirmish) there is nothing to draw up.
function M.load(S)
	S.company = S.company or 0
	local v = S.view
	local open = S.ctx.kind == "campaign" and v and v.phase == "deployment"
	S.plan = open and S.gateway:battle_plan() or nil
	if S.plan and #S.plan.regiments == 0 then S.plan = nil end
end

-- Who is picked: S.picked is the set, S.sel the token when there is only one.
local function choose(S, set)
	S.picked, S.sel, S.asks, S.look, S.notice = {}, nil, nil, nil, nil
	local n = 0
	for token, on in pairs(set) do
		if on and by_token(S, token) then S.picked[token], S.sel, n = true, token, n + 1 end
	end
	if n ~= 1 then S.sel = nil end
	S.company = n
end

local function encode(plan)
	local out = {}
	for _, r in ipairs(plan.regiments) do
		local points = {}
		if ROUTED[r.order] then
			for i = 1, #r.waypoints, 2 do points[#points + 1] = string.format("%d,%d", r.waypoints[i], r.waypoints[i + 1]) end
		end
		local reserve = r.order == "reserve"
		local focus = (AIMED[r.order] or r.order == "screen") and r.focus or 0
		local ahead = plan.player_side == 0 and 90000 or 270000
		-- "%d" of the web build holds 32 bits with a sign, the tokens of a garrison do not fit
		out[#out + 1] = string.format("%.0f %d %d %d %s %d %s %.0f %s", r.token, r.x, r.y, r.ranks, r.order, reserve and 0 or r.delay,
			reserve and r.condition or "-", focus, #points > 0 and table.concat(points, "/") or "-") .. (r.heading ~= ahead and " " .. r.heading or "")
	end
	return table.concat(out, ";")
end

local function copy(plan)
	local out = {}
	for k, v in pairs(plan) do out[k] = v end
	out.regiments = {}
	for i, r in ipairs(plan.regiments) do
		local n = {}
		for k, v in pairs(r) do n[k] = v end
		n.waypoints = { unpack(r.waypoints) }
		out.regiments[i] = n
	end
	return out
end

local function send(S, payload)
	local ok, err = S.gateway:submit("deploy", payload)
	M.load(S)
	S.drag = nil
	S.notice = not ok and fmt.error_text(err) or nil
	if ok then print("SMOKE:DEPLOY ok " .. (payload.stance or "orders")) else print("SMOKE:DEPLOY refused " .. tostring(err)) end
	S.refresh()
	return ok ~= nil
end

-- `change` edits a copy of the plan; the core has the last word.
local function edit(S, change)
	local next_plan = copy(S.plan)
	local own = {}
	for _, r in ipairs(next_plan.regiments) do own[r.token] = r end
	if change(own, next_plan) == false then return false end
	local ok = send(S, { plan = encode(next_plan) })
	if ok then S.own_plan = true end
	return ok
end

function M.set_stance(S, stance)
	choose(S, {})
	if send(S, { stance = stance }) then
		S.stance, S.own_plan = stance, false
		print("SMOKE:STANCE " .. stance)
	end
	S.refresh()
end

-- ---------------------------------------------------------------------- places

local function extent(S, r)
	local u = S.units[r.token]
	local e = S.extent(u and u.formation or 0, r.ranks)
	return e.hw, e.hd
end

local function ground(S, r)
	local hw, hd = extent(S, r)
	return { x = r.x, y = r.y, hw = hw, hd = hd, face = r.heading }
end

-- The lower and the upper edge of the player's zone: a strip of the field, or the whole city.
function M.zone(p)
	if p.player_side == 0 then return 0, p.depth end
	if p.sally_y then return p.sally_y, p.height end
	if p.wall_y then return p.wall_y - 4000, p.height end
	return p.height - p.depth, p.height
end

-- Keeps a regiment inside the zone of its side.
local function clamp_place(S, r, x, y)
	local p = S.plan
	local hw, hd = extent(S, r)
	hw, hd = drill.reach(hw, hd, r.heading)
	hw, hd = math.ceil(hw), math.ceil(hd)
	local low, high = M.zone(p)
	local function snap(v, low, high)
		return math.max(math.ceil(low / GRID) * GRID, math.min(math.floor(high / GRID) * GRID, math.floor(v / GRID + 0.5) * GRID))
	end
	if p.sally_y and p.player_side == 1 and y < p.wall_y - 8000 then  -- before the gate
		return snap(x, hw, p.width - hw), snap(y, p.sally_y + hd, p.wall_y - 5000 - hd)
	end
	if p.wall_y and p.player_side == 1 then
		-- the city: on the wall or behind it
		local _, at, up = siege.stand(S, M.arm(S.ctx.types[r.token]), x, math.max(y, p.wall_y), hd)
		if up then return snap(x, hw, p.width - hw), p.wall_y end
		return snap(x, hw, p.width - hw), snap(at, p.wall_y + 4000 + hd, high - hd)
	end
	return snap(x, hw, p.width - hw), snap(y, low + hd, high - hd)
end

-- The regiment of the plan that stands in the way, or true for one of an ally.
local function overlapped(S, plan, r)
	local mine = ground(S, r)
	for _, o in ipairs(plan.regiments) do
		if o ~= r and drill.overlap(mine, ground(S, o)) then return o end
	end
	for _, u in ipairs(S.order) do
		if u.side == plan.player_side and not by_token(S, u.token) then
			local e = S.extent(u.formation, u.ranks)
			if drill.overlap(mine, { x = u.mx, y = u.my, hw = e.hw, hd = e.hd, face = u.face }) then return true end
		end
	end
	return nil
end

-- Puts a regiment down. On another one they change places; with no room there it goes to the nearest
-- free spot.
local function put(S, token, x, y)
	edit(S, function(own, plan)
		local r = own[token]
		local ox, oy = r.x, r.y
		r.x, r.y = clamp_place(S, r, x, y)
		local other = overlapped(S, plan, r)
		if not other then return end
		if other ~= true then
			local bx, by = other.x, other.y
			r.x, r.y = clamp_place(S, r, bx, by)
			other.x, other.y = clamp_place(S, other, ox, oy)
			if not overlapped(S, plan, r) and not overlapped(S, plan, other) then return end
			other.x, other.y = bx, by
		end
		local best, px, py
		for dx = -12, 12 do
			for dy = -6, 6 do
				r.x, r.y = clamp_place(S, r, x + dx * 5000, y + dy * 5000)
				local d = (r.x - x) ^ 2 + (r.y - y) ^ 2
				if (not best or d < best) and not overlapped(S, plan, r) then best, px, py = d, r.x, r.y end
			end
		end
		if not best then return false end
		r.x, r.y = px, py
	end)
end

-- New places for several at once: all of them or none.
local function put_all(S, places)
	local ok = edit(S, function(own, plan)
		for _, p in ipairs(places) do
			local r = own[p.token]
			if p.face then r.heading = p.face end
			if p.ranks then r.ranks = p.ranks end
			r.x, r.y = clamp_place(S, r, p.x, p.y)
		end
		for _, p in ipairs(places) do
			if overlapped(S, plan, own[p.token]) then return false end
		end
	end)
	if not ok then
		S.drag, S.notice = nil, S.notice or T("cl.deploy.no_room", "There is no room for them there")
		S.refresh()
	end
	sounds.play(ok and "order" or "refuse", { gain = 0.6, vary = 0.05 })
	if ok then print("SMOKE:FALL_IN " .. #places) end
	return ok
end

-- ---------------------------------------------------------------------- pointer

local function unit_at(S, mx, my, px, py)
	local best, dist
	for _, u in ipairs(S.order) do
		if not u.routed then
			-- along the front and across it, whichever way the regiment looks
			local ox, oy, c, s = px - u.x, py - u.y, math.cos(u.heading), math.sin(u.heading)
			local dx, dy = math.max(0, math.abs(ox * s - oy * c) - u.hw), math.max(0, math.abs(ox * c + oy * s) - u.hd)
			if u.bx then  -- the banner counts as well
				local ex, ey = math.max(0, math.abs(px - u.bx) - 18 * S.ui), math.max(0, math.abs(py - u.by) - 27 * S.ui)
				if ex * ex + ey * ey < dx * dx + dy * dy then dx, dy = ex, ey end
			end
			local d = dx * dx + dy * dy
			if d <= 144 * S.ui * S.ui and (not dist or d < dist) then best, dist = u, d end
		end
	end
	return best
end

M.unit_at = unit_at

local HAND = {}
M.HAND = HAND

function HAND.own(S, token) return by_token(S, token) ~= nil end

function HAND.choose(S, set)
	choose(S, set)
	if S.company > 0 then sounds.play("pick", { gain = 0.6, vary = 0.08 }) end
	S.refresh()
end

function HAND.places(S)
	local out = {}
	for _, r in ipairs(S.plan.regiments) do
		if S.picked[r.token] then out[#out + 1] = { token = r.token, x = r.x, y = r.y } end
	end
	return out
end

function HAND.fall_in(S, places) put_all(S, places) end

function HAND.carry(S, h, x, y)
	local token = h.unit.token
	if not S.drag then
		if not S.picked[token] then choose(S, { [token] = true }) end
		S.drag = {}
		for _, p in ipairs(HAND.places(S)) do S.drag[#S.drag + 1] = { r = by_token(S, p.token), token = p.token, x = p.x, y = p.y } end
		S.refresh()
	end
	local mx, my = S.to_field(x, y, true)
	for _, d in ipairs(S.drag) do d.x, d.y = clamp_place(S, d.r, d.r.x + mx - h.mx, d.r.y + my - h.my) end
	S.place()
	M.draw(S)
end

function HAND.drop(S)
	local drag = S.drag
	if not drag then return end
	if #drag == 1 then
		put(S, drag[1].token, drag[1].x, drag[1].y)
		sounds.play("order", { gain = 0.6, vary = 0.05 })
		if S.drag then
			S.drag = nil
			S.refresh()
		end
	else
		local places = {}
		for i, d in ipairs(drag) do places[i] = { token = d.token, x = d.x, y = d.y } end
		put_all(S, places)
	end
end

local function answer_question(S, token)
	local ask, sel = S.asks, S.sel
	S.asks = nil
	edit(S, function(own)
		local r = own[sel]
		if ask == "screen" then r.order, r.focus, r.waypoints = "screen", token, {}
		else r.order, r.condition, r.focus, r.waypoints = "reserve", "ally" .. token, 0, {} end
	end)
end

local function in_zone(S, y)
	local low, high = M.zone(S.plan)
	return y > low and y < high
end

function HAND.point(S, h, double)
	local sel = S.sel and by_token(S, S.sel)
	local own = h.unit and by_token(S, h.unit.token)
	if h.btn == "middle" then return end
	if own then
		if h.btn == "right" then return end
		if S.asks and sel and own.token ~= S.sel then return answer_question(S, own.token) end
		local set = {}
		if double then
			for _, r in ipairs(S.plan.regiments) do set[r.token] = M.arm(S.ctx.types[r.token]) == M.arm(S.ctx.types[own.token]) end
		elseif h.shift then
			for token in pairs(S.picked) do set[token] = true end
			set[own.token] = not set[own.token]
		else
			set[own.token] = S.sel ~= own.token
		end
		return HAND.choose(S, set)
	elseif h.unit and h.unit.side ~= S.plan.player_side then
		local token, aimed = h.unit.token, false
		for t in pairs(S.picked) do aimed = aimed or AIMED[by_token(S, t).order] == true end
		if aimed then
			edit(S, function(regiments)
				for t in pairs(S.picked) do
					local r = regiments[t]
					if AIMED[r.order] then r.focus = S.sel and r.focus == token and 0 or token end
				end
			end)
			return
		end
		choose(S, {})
		S.look = S.look ~= token and token or nil
	elseif not h.unit and h.btn == "right" and S.company > 0 and in_zone(S, h.my) then
		-- the company moves there as it stands
		local places, cx, cy = HAND.places(S), 0, 0
		for _, p in ipairs(places) do cx, cy = cx + p.x / #places, cy + p.y / #places end
		if #places == 1 then return put(S, places[1].token, h.mx, h.my) end
		for _, p in ipairs(places) do p.x, p.y = p.x + h.mx - cx, p.y + h.my - cy end
		put_all(S, places)
		return
	elseif sel and ROUTED[sel.order] and not h.unit then
		if #sel.waypoints >= MAX_POINTS * 2 then return end
		edit(S, function(regiments)
			local w = regiments[S.sel].waypoints
			local what, at = siege.meaning(S, M.arm(S.ctx.types[S.sel]), h.mx, h.my)
			w[#w + 1], w[#w + 2] = math.floor(at or h.mx), math.floor(what and siege.WALL_Y or h.my)
		end)
		return
	else
		choose(S, {})
	end
	S.refresh()
end

-- True when the press is the business of the field.
function M.press(S, x, y, btn, shift)
	if not M.active(S) then return false end
	return hand.press(S, HAND, x, y, btn, shift, unit_at)
end

-- Turns the picked on their places.
function M.turn(S, by)
	if not M.active(S) or not S.company or S.company == 0 then return end
	local places = {}
	for i, p in ipairs(HAND.places(S)) do
		local r = by_token(S, p.token)
		places[i] = { token = p.token, x = r.x, y = r.y, face = r.heading, ranks = r.ranks }
	end
	if #places > 1 then places = drill.turn(places, by) else places[1].face = (places[1].face + by) % 360000 end
	put_all(S, places)
end

function M.key(S, name)
	if not M.active(S) then return false end
	if name == "all" then
		local set = {}
		for _, r in ipairs(S.plan.regiments) do set[r.token] = true end
		HAND.choose(S, set)
	elseif name == "turn_left" then M.turn(S, 15000)
	elseif name == "turn_right" then M.turn(S, -15000)
	else return false end
	return true
end

function M.escape(S)
	if not M.active(S) or not (next(S.picked) or S.asks or S.look) then return false end
	choose(S, {})
	S.refresh()
	return true
end

-- ---------------------------------------------------------------------- picture

local function segment(parent, x0, y0, x1, y1, color, width)
	local dx, dy = x1 - x0, y1 - y0
	local len = math.sqrt(dx * dx + dy * dy)
	if len < 2 then return end
	local n = math.max(1, math.floor(len / (14 * M.k)))
	local ang = math.deg(math.atan2(dy, dx))
	for i = 0, n - 1 do
		local k = (i + 0.5) / n
		local d = kit.box({ parent = parent, x = x0 + dx * k, y = y0 + dy * k, w = math.min(9 * M.k, len / n * 0.65), h = width * M.k, image = "white", color = color })
		gui.set_rotation(d, v3(0, 0) + vmath.vector3(0, 0, ang))
	end
	return ang
end

local function arrow(parent, points, color, width)
	local ang
	for i = 2, #points do ang = segment(parent, points[i - 1][1], points[i - 1][2], points[i][1], points[i][2], color, width) or ang end
	if not ang then return end
	local last = points[#points]
	local head = kit.box({ parent = parent, x = last[1], y = last[2], w = 20 * M.k, h = 20 * M.k, image = "arrow", color = color })
	gui.set_rotation(head, vmath.vector3(0, 0, ang))
end

local function outline(parent, u, color, grow)
	-- the frame turns with the regiment; its rim keeps its thickness when the camera comes closer
	local n = kit.box({ parent = parent, x = u.x, y = u.y, w = u.hw * 2 / M.k + grow, h = u.hd * 2 / M.k + grow, image = "focus", slice = 20, color = color })
	gui.set_rotation(n, vmath.vector3(0, 0, math.deg(u.heading) - 90))
	gui.set_scale(n, vmath.vector3(M.k, M.k, 1))
end

M.arrow, M.outline = arrow, outline

local function near_target(S)
	if siege.storms(S) then return T("cl.deploy.target.wall", "Target: the way into the city ahead") end
	return T("cl.deploy.target.near", "Target: the nearest enemy")  -- "move" of a sally: see siege.engines
end

local function nearest_enemy(S, x, y)
	local best, dist
	for _, u in ipairs(S.order) do
		if u.side ~= S.plan.player_side then
			local d = (u.x - x) ^ 2 + (u.y - y) ^ 2
			if not dist or d < dist then best, dist = u, d end
		end
	end
	return best
end

-- The zone of the player, routes, targets and marks of the orders.
function M.draw(S)
	kit.delete(S.marks)
	kit.delete(S.marks_top)
	S.marks, S.marks_top = nil, nil
	if S.view and S.view.phase == "fighting" then return end  -- see command.lua
	for _, u in ipairs(S.order or {}) do
		if u.badge then kit.delete(u.badge) u.badge = nil end
	end
	if not M.active(S) then return end
	M.k = S.ui
	S.marks = kit.group(S.plan_root, 0, 0)
	S.marks_top = kit.group(S.label_root, 0, 0)
	local p = S.plan
	local low, high = M.zone(p)
	local ax, ay = S.to_px(0, low)
	local bx, by = S.to_px(p.width, high)
	local cx, cy, w, h = (ax + bx) / 2, (ay + by) / 2, math.abs(bx - ax), math.abs(by - ay)
	kit.box({ parent = S.marks, x = cx, y = cy, w = w, h = h, image = "white", color = theme.rgb(255, 214, 120, 0.12) })
	segment(S.marks, cx - w / 2, cy + h / 2, cx + w / 2, cy + h / 2, theme.rgb(255, 226, 150, 0.75), 2)
	for _, r in ipairs(p.regiments) do
		local u = S.units[r.token]
		if u then
			local chosen = S.picked[r.token] == true
			local color = theme.with_alpha(chosen and theme.gold_soft or theme.cream, chosen and 1 or 0.55)
			if AIMED[r.order] or r.order == "move" then
				local pts = { { u.x, u.y } }
				for i = 1, #r.waypoints, 2 do
					local x, y = S.to_px(r.waypoints[i], r.waypoints[i + 1])
					pts[#pts + 1] = { x, y }
					kit.box({ parent = S.marks_top, x = x, y = y, w = (chosen and 13 or 9) * M.k, h = (chosen and 13 or 9) * M.k, image = "circle", color = color })
				end
				local foe = r.focus ~= 0 and S.units[r.focus] or nil
				local wall_x = #r.waypoints == 0 and siege.ahead(S, p.regiments, r)
				if foe then pts[#pts + 1] = { foe.x, foe.y }
				elseif wall_x then
					local x, y = S.to_px(wall_x, siege.WALL_Y - 12000)
					pts[#pts + 1] = { x, y }
				elseif #r.waypoints == 0 then
					-- it will go for the nearest enemy: only show the way it sets out
					local e = nearest_enemy(S, u.x, u.y)
					if e then
						local d = math.sqrt((e.x - u.x) ^ 2 + (e.y - u.y) ^ 2)
						local k = math.min(1, (chosen and 150 or 84) / math.max(1, d))
						pts[#pts + 1] = { u.x + (e.x - u.x) * k, u.y + (e.y - u.y) * k }
					end
				end
				arrow(S.marks_top, pts, color, chosen and 4 or 3)
				if foe and chosen then outline(S.marks_top, foe, theme.red, 26) end
			elseif chosen and r.order == "screen" and S.units[r.focus] then
				outline(S.marks_top, S.units[r.focus], theme.green, 22)
			elseif chosen and r.order == "reserve" and string.sub(r.condition, 1, 4) == "ally" then
				local ally = S.units[tonumber(string.sub(r.condition, 5))]
				if ally then outline(S.marks_top, ally, theme.green, 22) end
			end
			if chosen then outline(S.marks_top, u, theme.gold_soft, 26) end
			u.badge = kit.group(u.tag, 40, 30)
			kit.box({ parent = u.badge, x = 0, y = 0, w = 40, h = 40, image = "circle", color = theme.rgb(30, 18, 10, 0.85) })
			kit.icon(u.badge, 0, 0, 30, ORDER_ICON[r.order] or "march")
			if r.delay > 0 and r.order ~= "reserve" then
				kit.text({ parent = u.badge, x = 0, y = -34, w = 60, h = 24, pivot = gui.PIVOT_CENTER, scale = 1.5, color = theme.gold_soft, outline = theme.shadow,
					text = F("cl.deploy.sec", "%d s", r.delay) })
			end
		end
	end
	local look = S.look and S.units[S.look]
	if look then outline(S.marks_top, look, theme.red, 26) end
	local note = S.asks and T("cl.deploy.ask", "Now touch the regiment it should watch over") or S.notice
	if note then
		local n = kit.group(S.marks_top, cx, cy + h / 2 + 34 * M.k)
		gui.set_scale(n, vmath.vector3(M.k, M.k, 1))
		kit.box({ parent = n, x = 0, y = 0, w = 560, h = 34, image = "bar", slice = 12, color = theme.rgb(28, 16, 8, 0.9) })
		local t = kit.text({ parent = n, x = 0, y = 0, w = 540, h = 24, pivot = gui.PIVOT_CENTER, text = note, color = S.asks and theme.gold_soft or theme.red_dark })
		kit.fit_text(t, 536, 1.05, 0.6)
	end
end

-- ---------------------------------------------------------------------- panel

local function paragraph(P, x, y, w, text, color, scale)
	local n = kit.text({ parent = P, x = x, y = y, w = w, h = 90, wrap = true, text = text, color = color or theme.ink_soft, scale = scale or 0.92 })
	gui.set_pivot(n, gui.PIVOT_NW)
	return y - kit.text_height(n, w)
end

M.paragraph = paragraph

-- One row of buttons; list = { { text, active, on_click } }.
local function row(P, x, y, w, list, columns)
	columns = columns or #list
	local bw = (w - (columns - 1) * 6) / columns
	for i, b in ipairs(list) do
		local col, line = (i - 1) % columns, math.floor((i - 1) / columns)
		kit.button({ parent = P, x = x + bw / 2 + col * (bw + 6), y = y - line * 39, w = bw, h = 34, style = b[2] and "active" or "normal", text = b[1], on_click = b[3], scale = 0.95 })
	end
	return y - (math.ceil(#list / columns) - 1) * 39 - 36
end

M.row = row

local function caption(P, x, y, text)
	kit.text({ parent = P, x = x, y = y, w = 300, h = 16, text = fmt.upper(text), color = theme.ink_faint, scale = 0.8 })
	return y - 24
end

M.caption = caption

-- Buttons for the places of the wall: which of them the regiments of the list can go for. `tell(token, x)`
-- gives the order to one of them, `done()` ends it.
local PLACES = {
	{ "gate", "To the gate", { foot = true, beast = true } },
	{ "wall", "Up the wall", { foot = true } },
	{ "breach", "Break the wall", { engine = true } },
}
function M.wall_row(S, list, tell, done)
	local out = {}
	if siege.sally(S) then return nil end
	for _, k in ipairs(PLACES) do
		local what, able, on = k[1], {}, true
		for _, r in ipairs(list) do
			local arm, n = M.arm(S.ctx.types[r.token]), #r.waypoints
			if k[3][arm] and S.units[r.token] then
				able[#able + 1] = r
				on = on and n > 0 and siege.meaning(S, arm, r.waypoints[n - 1], r.waypoints[n]) == what
			end
		end
		if #able > 0 then
			out[#out + 1] = { T("cl.siege.to_" .. what, k[2]), on, function()
				for _, r in ipairs(able) do tell(r.token, siege.point(S, M.arm(S.ctx.types[r.token]), what, S.units[r.token].mx)) end
				if done then done() end
			end }
		end
	end
	return #out > 0 and out or nil
end

-- In a sally: to the engines with torches. `tell(token, x, y)` for everybody who can go, then `done()`.
function M.burn_row(S, list, tell, done)
	if not siege.sallies(S) then return nil end
	local able, on = {}, true
	for _, r in ipairs(list) do
		local arm = M.arm(S.ctx.types[r.token])
		if arm ~= "shot" and arm ~= "engine" then
			able[#able + 1] = r
			on = on and r.order == "move" and #r.waypoints > 0 and r.waypoints[#r.waypoints] < 80000
		end
	end
	if #able == 0 then return nil end
	return { { T("cl.siege.burn", "Burn the engines"), on, function()
		for _, r in ipairs(able) do tell(r.token, siege.engines(S, r.token)) end
		if done then done() end
	end } }
end

-- Several are picked: what they can all be told together.
local function company_card(S, P, x, y, w)
	local list, men = {}, 0
	for _, r in ipairs(S.plan.regiments) do
		if S.picked[r.token] then
			list[#list + 1] = r
			men = men + (S.units[r.token] and S.units[r.token].men or 0)
		end
	end
	local name = kit.text({ parent = P, x = x, y = y + 2, w = w - 130, h = 24, font = "heading", scale = 0.62, text = F("cl.order.many", "%d {regiment|regiments}", #list) })
	kit.fit_text(name, w - 140, 0.62, 0.4)
	kit.text({ parent = P, x = x + w - 38, y = y - 3, w = 90, h = 18, pivot = gui.PIVOT_E, color = theme.ink_soft, text = F("cl.deploy.men", "%d men", men) })
	kit.button({ parent = P, x = x + w - 14, y = y - 3, w = 28, h = 30, text = "×", style = "dark", scale = 1.2, on_click = function() M.escape(S) end })
	y = caption(P, x, y - 34, T("cl.deploy.order", "Order"))
	local able, buttons = {}, {}
	for _, r in ipairs(list) do
		for _, o in ipairs(ORDERS[M.arm(S.ctx.types[r.token])]) do able[o] = able[o] or {} able[o][r.token] = true end
	end
	for _, o in ipairs({ "advance", "charge", "hold", "brace", "skirmish", "raid" }) do
		if able[o] then
			local on = true
			for _, r in ipairs(list) do on = on and (r.order == o or not able[o][r.token]) end
			buttons[#buttons + 1] = { T("cl.deploy.order." .. o, o), on, function()
				edit(S, function(own)
					for token in pairs(able[o]) do
						local e = own[token]
						if not (AIMED[o] and AIMED[e.order]) then e.focus = 0 end
						if not (ROUTED[o] and ROUTED[e.order]) then e.waypoints = {} end
						e.order, e.delay = o, (o == "hold" or o == "brace") and 0 or e.delay
					end
				end)
			end }
		end
	end
	y = row(P, x, y, w, buttons, 3)
	local to = {}
	local burn = M.burn_row(S, list, function(token, ex, ey) to[token] = { ex, ey } end, function()
		edit(S, function(own) for token, at in pairs(to) do own[token].order, own[token].focus, own[token].waypoints = "move", 0, at end end)
	end)
	if burn then y = row(P, x, y, w, burn) end
	y = row(P, x, y, w, {
		{ T("cl.order.turn_left", "Turn left"), false, function() M.turn(S, 30000) end },
		{ T("cl.order.turn_right", "Turn right"), false, function() M.turn(S, -30000) end },
	})
	paragraph(P, x, y + 4, w, fmt.by_hand("cl.deploy.company", "Draw a line with the right button: they fall in along it."), theme.gold_soft, 0.92)
end

local function regiment_card(S, P, r, x, y, w)
	local token = r.token
	local u = S.units[token]
	kit.box({ parent = P, x = x + 15, y = y - 4, w = 30, h = 30, image = "troop_" .. (S.ctx.types[token] or "spearmen"), color = theme.gold_soft })
	local name = kit.text({ parent = P, x = x + 36, y = y + 2, w = w - 120, h = 24, font = "heading", scale = 0.62, text = unit_name(S, token) })
	kit.fit_text(name, w - 130, 0.62, 0.4)
	kit.text({ parent = P, x = x + w - 38, y = y - 3, w = 90, h = 18, pivot = gui.PIVOT_E, color = theme.ink_soft, text = F("cl.deploy.men", "%d men", u and u.men or 0) })
	kit.button({ parent = P, x = x + w - 14, y = y - 3, w = 28, h = 30, text = "×", style = "dark", scale = 1.2, on_click = function() M.escape(S) end })
	y = caption(P, x, y - 34, T("cl.deploy.ranks", "Ranks"))
	local list = {}
	for _, k in ipairs(RANKS) do
		list[#list + 1] = { T("cl.deploy.ranks." .. k[2], k[2]), r.ranks == k[1], function()
			edit(S, function(own, plan)
				local o = own[token]
				o.ranks = k[1]
				o.x, o.y = clamp_place(S, o, o.x, o.y)
				if overlapped(S, plan, o) then  -- a wider front needs room: step back or forward
					local x0, y0 = o.x, o.y
					for d = 1, 24 do
						for _, s in ipairs({ -1, 1 }) do
							for _, along in ipairs({ true, false }) do
								o.x, o.y = clamp_place(S, o, x0 + (along and s * d * 2000 or 0), y0 + (along and 0 or s * d * 2000))
								if not overlapped(S, plan, o) then return end
							end
						end
					end
				end
			end)
		end }
	end
	y = row(P, x, y, w, list)
	for _, k in ipairs(RANKS) do
		if k[1] == r.ranks then paragraph(P, x, y + 12, w, T("cl.deploy.ranks." .. k[2] .. ".desc", ""), nil, 0.86) end
	end
	y = y - 42  -- room for two lines whatever the text, so that the orders below stay in place
	y = caption(P, x, y, T("cl.deploy.order", "Order"))
	list = {}
	local alone = #S.plan.regiments < 2  -- nobody to cover or to watch over
	for _, o in ipairs(ORDERS[M.arm(S.ctx.types[token])]) do
		if o ~= "screen" or not alone then list[#list + 1] = { T("cl.deploy.order." .. o, o), S.asks and S.asks == o or not S.asks and r.order == o, function()
			if o == "screen" then
				S.asks = "screen"
				S.refresh()
				return
			end
			S.asks = nil
			edit(S, function(own)
				local e = own[token]
				if o ~= e.order then
					if not (AIMED[o] and AIMED[e.order]) then e.focus = 0 end
					if not (ROUTED[o] and ROUTED[e.order]) then e.waypoints = {} end
				end
				e.order = o
				if o == "reserve" then e.condition = "near60" end
				if o == "reserve" or o == "hold" or o == "brace" then e.delay = 0 end
			end)
		end } end
	end
	y = row(P, x, y, w, list, 3)
	local burn = M.burn_row(S, { r }, function(_, ex, ey)
		edit(S, function(own) own[token].order, own[token].focus, own[token].waypoints = "move", 0, { ex, ey } end)
	end)
	if burn then y = row(P, x, y, w, burn) end
	if r.order == "reserve" then
		y = caption(P, x, y - 2, T("cl.deploy.when", "Goes in when"))
		list = {}
		for _, c in ipairs(CONDITIONS) do
			local on = c == "ally" and string.sub(r.condition, 1, 4) == "ally" or c == r.condition or (c == "near60" and string.sub(r.condition, 1, 4) == "near")
			if c ~= "ally" or not alone then list[#list + 1] = { T("cl.deploy.when." .. c, c), on and not S.asks or (c == "ally" and S.asks == "ally"), function()
				if c == "ally" then
					S.asks = "ally"
					S.refresh()
				else
					S.asks = nil
					edit(S, function(own) own[token].condition = c end)
				end
			end } end
		end
		return row(P, x, y, w, list, 2)
	end
	if AIMED[r.order] and not ROUTED[r.order] then
		y = paragraph(P, x, y + 10, w, T("cl.order." .. r.order .. ".desc", ""), nil, 0.88) - 16
		y = paragraph(P, x, y, w, r.focus ~= 0 and F("cl.deploy.target", "Target: %s", unit_name(S, r.focus)) or near_target(S), theme.ink, 0.95) - 16
	elseif r.order == "move" then
		y = paragraph(P, x, y + 10, w, T("cl.siege.burn.desc", "Runs to the engines; they burn while nobody stands in the way."), theme.ink, 0.92) - 16
	elseif ROUTED[r.order] then
		local target = r.focus ~= 0 and F("cl.deploy.target", "Target: %s", unit_name(S, r.focus)) or near_target(S)
		local side = function(to_right)
			return function()
				edit(S, function(own, plan)
					local o = own[token]
					local flip = plan.player_side == 1
					local right = to_right ~= flip
					local wing = right and plan.width - 24000 or 24000
					local behind = flip and 18000 or plan.height - 18000
					o.waypoints = { wing, flip and 80000 or plan.height - 80000, wing + (right and -40000 or 40000), behind }
				end)
			end
		end
		y = row(P, x, y - 2, w, siege.on(S) and M.wall_row(S, { r }, function(_, at)
			edit(S, function(own)
				local o = own[token]
				o.order, o.focus, o.waypoints = "advance", 0, { math.floor(at), siege.WALL_Y }
			end)
		end) or {
			{ T("cl.deploy.round.left", "Round left"), false, side(false) },
			{ T("cl.deploy.round.right", "Round right"), false, side(true) },
			{ T("cl.deploy.route.clear", "Straight on"), #r.waypoints == 0, function() edit(S, function(own) own[token].waypoints = {} end) end },
		})
		y = paragraph(P, x, y + 13, w, target, theme.ink, 0.95) - 16
	elseif r.order == "screen" then
		y = paragraph(P, x, y + 10, w, F("cl.deploy.screens", "Follows behind: %s", unit_name(S, r.focus)), theme.ink, 0.95) - 16
	end
	if r.order == "hold" or r.order == "brace" then
		paragraph(P, x, y + 8, w, r.order == "brace" and T("cl.order.brace.desc", "") or T("unit." .. (S.ctx.types[token] or "") .. ".text", ""), nil, 0.92)
		return
	end
	y = caption(P, x, y, T("cl.deploy.delay", "Sets out"))
	list = {}
	for _, d in ipairs({ 0, 10, 20, 30 }) do
		list[#list + 1] = { d == 0 and T("cl.deploy.at_once", "At once") or F("cl.deploy.sec", "%d s", d), r.delay == d, function() edit(S, function(own) own[token].delay = d end) end }
	end
	return row(P, x, y, w, list)
end

function M.panel(S, P, x, y, w)
	local r = S.sel and by_token(S, S.sel)
	if r then
		regiment_card(S, P, r, x, y, w)
		return
	end
	if S.company and S.company > 1 then return company_card(S, P, x, y, w) end
	local foe = S.look and S.units[S.look]
	if foe then
		kit.box({ parent = P, x = x + 15, y = y - 4, w = 30, h = 30, image = "troop_" .. foe.type, color = theme.lighten(foe.color, 0.45) })
		local name = kit.text({ parent = P, x = x + 36, y = y + 2, w = w - 120, h = 24, font = "heading", scale = 0.62, text = unit_name(S, foe.token) })
		kit.fit_text(name, w - 130, 0.62, 0.4)
		kit.text({ parent = P, x = x + w, y = y - 3, w = 90, h = 18, pivot = gui.PIVOT_E, color = theme.ink_soft, text = F("cl.deploy.men", "%d men", foe.men) })
		y = paragraph(P, x, y - 30, w, T("unit." .. foe.type .. ".text", "")) - 26
	end
	if S.plan.enemy_array ~= "" then
		y = caption(P, x, y, T("cl.array.title", "The enemy"))
		y = paragraph(P, x, y + 10, w, T("cl.array." .. S.plan.enemy_array, S.plan.enemy_array), theme.ink) - 24
	end
	y = caption(P, x, y, T("cl.stance.title", "Tactic"))
	local list = {}
	for _, st in ipairs(STANCES) do
		if (st ~= "generals" or S.plan.enemy_array ~= "") and (st == "standard" or st == "generals" or not S.siege) then
			list[#list + 1] = { T("cl.stance." .. st, st), S.stance == st and not S.own_plan, function() M.set_stance(S, st) end }
		end
	end
	y = row(P, x, y, w, list, 2)
	local about = T("cl.stance." .. S.stance .. ".desc", "")
	if S.siege and S.stance == "standard" then
		about = siege.sallies(S) and T("cl.siege.plan_sally", "Two regiments run for the engines, the others hold the camp off, marksmen cover them from the wall.")
			or siege.sally(S) and T("cl.siege.plan_camp", "The guard is up. The others need 20 to 30 seconds to find their arms.")
			or siege.storms(S) and T("cl.siege.plan_storm", "Marksmen ahead, the best regiment with the ram, the others with ladders.") or T("cl.siege.plan_city", "Marksmen and half of the foot on the wall, the others behind the gate.")
	end
	y = paragraph(P, x, y + 10, w, S.own_plan and T("cl.stance.own", "Your own plan. A tactic above would replace it.") or about, nil, 0.88) - 16
	if S.siege and not foe then
		y = paragraph(P, x, y, w, siege.sallies(S) and T("cl.siege.goal_sally", "Stand among the engines for 15 seconds. All back in the city: the sally is over.")
			or siege.sally(S) and T("cl.siege.goal_camp", "Do not let them stand among the engines for 15 seconds.") or siege.storms(S) and T("cl.siege.goal_storm", "Hold the square for 30 seconds and the city is yours.") or T("cl.siege.goal_city", "Do not let the enemy hold the square for 30 seconds."), theme.ink, 0.92) - 16
	end
	if not foe then paragraph(P, x, y, w, fmt.by_hand("cl.deploy.hint", "Drag a regiment to move it. Click it to give it its own order."), theme.gold_soft, 0.92) end
end

return M
