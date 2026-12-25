-- screens/siege.lua — a battle at the walls of a city: the picture of the wall, the gate, the breaches, the
-- city behind them and what the attackers bring (ram, ladders, towers), and what an order given at the wall
-- means. The core (WallSpec) decides what stands and who gets in; here is only how it looks and is told.
-- S.siege exists as long as the battle has a wall.

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")
local fmt = require("lua.ui.fmt")
local sprites = require("lua.battle_sprites")
local camera = require("lua.screens.camera")
local sounds = require("lua.sounds")

local M = {}

local T, F = fmt.t, fmt.f
local rnd = math.random

-- WallSpec of the core, millimetres
local FIELD_W, FIELD_H = 360000, 240000
local WALL_Y, HALF, REACH = 160000, 4000, 25000
local SECTIONS, GATE, PART = 5, 2, 72000
local SQUARE_Y = 208000
local CAMP_Y = 44000  -- the engines of the besiegers in a sally
local TOWER_RANGE = 90000
M.WALL_Y = WALL_Y

local WALL_W, WALL_H, SHARP = 176, 44, 3
local GROUND = sprites.Z.ground

local function middle(k) return PART * k + PART / 2 end

-- ---------------------------------------------------------------------- orders at the wall

function M.on(S) return S.siege ~= nil end
-- Does the player storm the city (he stands outside)?
function M.storms(S) return S.siege ~= nil and not S.flip and not S.siege.sally end
-- The garrison has come out to burn the engines; the player leads it or stands in the camp.
function M.sally(S) return S.siege ~= nil and S.siege.sally == true end
function M.sallies(S) return M.sally(S) and S.flip == true end
-- Where a regiment goes to burn the engines, and the way home.
function M.engines(S, token)
	local u = S.units[token]
	return math.floor(FIELD_W / 2 + math.max(-14000, math.min(14000, ((u and u.mx or 0) - FIELD_W / 2) * 0.25))), CAMP_Y
end
function M.home() return FIELD_W / 2, WALL_Y + 26000 end

local function climbs(arm) return arm == "foot" or arm == "shot" end

-- What an order to this spot means for this arm: "gate", "wall" (ladders or a tower), "breach" (engines) or nil.
function M.meaning(S, arm, x, y)
	if not M.storms(S) or math.abs(y - WALL_Y) > REACH then return nil end
	local k = math.max(0, math.min(SECTIONS - 1, math.floor(x / PART)))
	if arm == "engine" then return "breach", middle(k) end
	if arm ~= "foot" and arm ~= "beast" then return nil end
	if arm == "beast" or math.abs(x - middle(GATE)) <= 22000 then return "gate", middle(GATE) end
	if S.siege.sections[k + 1] <= 0 and math.abs(x - middle(k)) < 34000 then return "gate", middle(k) end
	-- ladders do not reach round the gatehouse
	if x > middle(GATE) - 38000 and x < middle(GATE) + 38000 then x = middle(GATE) + (x < middle(GATE) and -38000 or 38000) end
	return "wall", math.max(24000, math.min(FIELD_W - 24000, x))
end

-- The nearest place for a button "to the gate" / "on the wall" / "break the wall".
function M.point(S, arm, what, x)
	if what == "gate" and arm ~= "engine" then return middle(GATE) end
	if math.abs(x - middle(GATE)) < 38000 then x = middle(GATE) + (x < middle(GATE) and -40000 or 40000) end
	local _, at = M.meaning(S, arm, x, WALL_Y)
	return at or x
end

-- Where a regiment without a place in its order will go: the foot nearest to the gate takes the ram, the others
-- climb straight ahead of them. Marksmen and horse look for themselves.
function M.ahead(S, list, r)
	if not M.storms(S) or r.order == "skirmish" then return nil end
	local kind = S.ctx.types[r.token]
	if not M.arm or M.arm(kind) ~= "foot" then return nil end
	local best, who
	for _, o in ipairs(list) do
		if M.arm(S.ctx.types[o.token]) == "foot" and #o.waypoints == 0 and (o.order == "advance" or o.order == "charge") and not (S.units[o.token] and S.units[o.token].siege_tower) then
			local d = math.abs(o.x - middle(GATE)) * 1000 - o.y
			if not best or d < best then best, who = d, o end
		end
	end
	return who == r and middle(GATE) or M.point(S, "foot", "wall", r.x)
end

-- Keeps a place of a defender off the stones: on the wall or behind it.
function M.stand(S, arm, x, y, reach)
	if not S.siege or not S.flip then return x, y, false end
	if y < WALL_Y - HALF then return x, y, false end
	if climbs(arm) and y < WALL_Y + HALF + 9000 then return x, WALL_Y, true end
	return x, math.max(y, WALL_Y + HALF + reach), false
end

-- ---------------------------------------------------------------------- picture

-- By night the ground and the stones grow dark; the men only a little, or the sides could not be told apart.
function M.shade(S, tint)
	if not (S.siege and S.siege.built and S.siege.sally) then return tint end
	return vmath.vector4(tint.x * 0.40, tint.y * 0.47, tint.z * 0.74, tint.w)
end

local function put(S, anim, x, y, w, h, z, o)
	-- what stands among the men is drawn with them
	local it = { proto = z >= sprites.Z.unit - 0.1 and "soldier" or "ground", anim = anim, x = x, y = y, w = w, h = h, z = z, tint = theme.white, rot = S.flip and math.pi or 0 }
	for k, v in pairs(o or {}) do it[k] = v end
	it.tint = M.shade(S, it.tint)
	return sprites.spawn(it)
end

-- Houses stand where nobody fights: behind the square and along both edges of the field.
local HOUSES = { { "long", 58, 34 }, { "small", 36, 32 }, { "court", 54, 50 }, { "small", 36, 32 }, { "long", 58, 34 } }
local function build_city(S, seed)
	local g = S.siege
	local dir = S.flip and -1 or 1
	local _, inner = S.to_px(0, WALL_Y)
	-- the ground from the wall to the far edge of the picture
	for i = -2, 2 do
		put(S, "city_ground", 448 + i * 352, inner + dir * 148, 352.6, 296, GROUND - 0.02, { nw = 352, nh = 220, flip = i % 2 ~= 0 })
	end
	local sx, sy = S.to_px(FIELD_W / 2, SQUARE_Y)
	g.square_at = { sx, sy }
	put(S, "city_square", sx, sy, 132, 84, GROUND, { nw = 130 * SHARP, nh = 82 * SHARP })
	local s = seed * 7919 + 13
	local function dice(n)
		s = (s * 1103515245 + 12345) % 2147483648
		return math.floor(s / 65536) % n
	end
	local function row(y, x0, x1, gap)
		local x = x0 + dice(20)
		while x < x1 do
			local h = HOUSES[1 + dice(#HOUSES)]
			local turned = dice(3) == 0 and h[1] ~= "court"
			local w = turned and h[3] or h[2]
			local cx = x + w / 2
			if not (gap and math.abs(cx - sx) < gap) then
				put(S, "house_" .. h[1], cx, y + dir * dice(9), h[2], h[3], GROUND + 0.01, { nw = h[2] * SHARP, nh = h[3] * SHARP,
					rot = (S.flip and math.pi or 0) + (turned and math.pi / 2 or 0), tint = theme.rgb(222 + dice(34), 222 + dice(30), 218 + dice(30)) })
			end
			x = x + w + 7 + dice(16)
		end
	end
	local _, far = S.to_px(0, FIELD_H)
	put(S, "house_temple", sx, far + dir * 30, 58, 84, GROUND + 0.012, { nw = 58 * SHARP, nh = 84 * SHARP })
	row(far + dir * 6, -400, 1300, 62)
	row(far + dir * 52, -400, 1300, 48)
	row(far + dir * 98, -400, 1300)
	for i = 0, 3 do
		local y = inner + dir * (44 + i * 38)
		row(y, -330, -14)
		row(y, 900, 1210)
	end
end

local function build(S)
	local g = S.siege
	g.built, g.parts, g.gear, g.towers, g.ram = true, {}, {}, {}, nil
	build_city(S, g.seed or 1)
	local z = GROUND + 0.05
	for k = -3, SECTIONS + 2 do
		local x, y = S.to_px(middle(k), WALL_Y)
		local it = put(S, "wall_whole", x, y, WALL_W + 0.6, WALL_H * 1.16, z, { nw = WALL_W * SHARP, nh = WALL_H * SHARP })
		if k >= 0 and k < SECTIONS then g.parts[k + 1] = it end
	end
	for k = -2, SECTIONS + 2 do
		local x, y = S.to_px(PART * k, WALL_Y)
		put(S, "wall_tower", x, y, 50, 50, z + 0.01, { nw = 48 * SHARP, nh = 48 * SHARP })
		if k > 0 and k < SECTIONS then g.towers[#g.towers + 1] = { x = x, y = y, at = PART * k, wait = rnd() * 2 } end
	end
	g.shown = {}
	g.tents = nil
	if g.sally then
		g.flames = {}
		local ex, ey = S.to_px(FIELD_W / 2, CAMP_Y)
		g.fire_at = { ex, ey }
		put(S, "siege_ram", ex, ey, 30, 62, GROUND + 0.02, { nw = 30 * SHARP, nh = 62 * SHARP })
		local dir = S.flip and -1 or 1
		for i = 2, g.works or 1 do put(S, "siege_tower", ex + (i == 2 and -52 or 52), ey + dir * 4, 46, 50, GROUND + 0.02, { nw = 46 * SHARP, nh = 50 * SHARP }) end
		for i = 0, 17 do
			local x, y = S.to_px(14000 + i * 20000 + (i * 7919 % 9) * 1000, 5000 + (i * 104729 % 3) * 9500)
			g.tents = g.tents or {}
			g.tents[#g.tents + 1] = { x, y }
			put(S, "camp_tent", x, y, 40, 34, GROUND + 0.01, { nw = 40 * SHARP, nh = 34 * SHARP, rot = (S.flip and math.pi or 0) + ((i * 31 % 7) - 3) * 0.09 })
		end
		g.night = kit.box({ parent = S.plan_root, x = 448, y = 332, w = 4000, h = 4000, image = "white", color = theme.rgb(8, 16, 58, 0.14) })
		gui.move_below(g.night, nil)
		if sprites.field then sprites.field.tint = M.shade(S, S.field_tint or theme.white) end
	end
end

-- The numbers of the core at the end of a frame: strength of the five parts and the hold on the square, per cent.
function M.read(S, flat, idx)
	if flat[idx] == nil then
		S.siege = nil
		return
	end
	local g = S.siege or { sections = {}, square = 0 }
	S.siege = g
	for k = 1, SECTIONS do
		local now, was = flat[idx + k - 1], g.sections[k]
		if was and now < was then
			g.hit = g.hit or {}
			g.hit[k] = (g.hit[k] or 0) + was - now
		end
		g.sections[k] = now
	end
	g.square = flat[idx + SECTIONS]
	g.sally = flat[idx + SECTIONS + 1] == 1
end

function M.flags(u, flags)
	local function bit(v) return math.floor(flags / v) % 2 == 1 end
	u.on_wall, u.climbs, u.rams, u.siege_tower, u.passes = bit(512), bit(1024), bit(2048), bit(4096), bit(8192)
end

-- Everything is wiped with the units; it is built again on the next frame.
function M.wipe(S)
	if S.siege then
		S.siege.built = false
		kit.delete(S.siege.night)
		S.siege.night = nil
	end
	kit.delete(S.siege_marks)
	S.siege_marks = nil
end

-- The men keep to their side of the stones, however their regiment turns.
function M.fence(S, u, y)
	if u.passes then return y end
	local dir = S.flip and -1 or 1
	local _, wall = S.to_px(0, WALL_Y)
	local half = HALF * S.px
	local off = (y - wall) * dir
	if u.on_wall then off = math.max(-half - 2, math.min(half + 7, off))
	elseif u.my < WALL_Y then off = math.min(-half - 4, off)
	else off = math.max(half + 4, off) end
	return wall + off * dir
end

local function news(S)
	local g = S.siege
	local mine = M.storms(S)
	for k = 1, SECTIONS do
		local left = g.sections[k]
		local want = k - 1 == GATE and (left > 0 and "wall_gate" or "wall_open") or (left > 0 and "wall_whole" or "wall_breach")
		if g.shown[k] ~= want then
			local fell = g.shown[k] ~= nil and left <= 0
			g.shown[k] = want
			g.parts[k].anim = want
			if fell then
				local p = g.parts[k]
				S.hear("crash", p, 1)
				camera.bump(S, 6)
				for _ = 1, 16 do S.puff(p.x + (rnd() * 2 - 1) * 40, p.y + (rnd() * 2 - 1) * 20, 34 + rnd(34), 0.95, 1.2 + rnd() * 1.4) end
				S.alert(k - 1 == GATE and T("cl.siege.gate_broken", "The gate is broken!") or T("cl.siege.breach", "A breach in the wall!"), nil, mine)
				print("SMOKE:SIEGE " .. want)
			end
		end
	end
	for _, u in ipairs(S.order) do
		if u.side == 0 and u.on_wall and not u.was_up then
			u.was_up = true
			S.alert(u.low and F("cl.siege.on_wall", "%s: on the wall!", fmt.unit("base:" .. u.type)) or T("cl.siege.foe_on_wall", "The enemy is on the wall!"), u.token, u.low)
			print("SMOKE:SIEGE on_wall")
		end
	end
	local held = g.square > 0
	if g.sally then
		if held and not g.held then
			S.alert(S.flip and T("cl.siege.fire_ours", "The engines are on fire: hold on!") or T("cl.siege.fire_foe", "They burn our engines! Drive them out!"), nil, S.flip == true)
			print("SMOKE:SIEGE fire")
		end
	elseif held and not g.held then
		S.alert(mine and T("cl.siege.square", "The square is ours: hold it!") or T("cl.siege.foe_square", "The enemy holds the square! Drive him out!"), nil, mine)
		print("SMOKE:SIEGE square")
	end
	g.held = held
end

-- Bars over the parts that are being broken and over the square.
local function marks(S)
	local g = S.siege
	local sign = table.concat(g.sections, ",") .. ":" .. g.square .. ":" .. string.format("%.2f", S.ui)
	if sign == g.sign and S.siege_marks then return end
	g.sign = sign
	kit.delete(S.siege_marks)
	S.siege_marks = kit.group(S.label_root, 0, 0)
	local function gauge(x, y, frac, color, text)
		local n = kit.group(S.siege_marks, x, y)
		gui.set_scale(n, vmath.vector3(S.ui, S.ui, 1))
		kit.box({ parent = n, x = 0, y = 0, w = 104, h = 26, image = "bar", slice = 10, color = theme.rgb(28, 16, 8, 0.86) })
		kit.box({ parent = n, x = -46, y = -7, w = 92, h = 4, image = "white", color = theme.rgb(80, 62, 44) , pivot = gui.PIVOT_W })
		kit.box({ parent = n, x = -46, y = -7, w = math.max(1, 92 * frac), h = 4, image = "white", color = color, pivot = gui.PIVOT_W })
		local t = kit.text({ parent = n, x = 0, y = 4, w = 98, h = 14, pivot = gui.PIVOT_CENTER, text = text, color = theme.cream })
		kit.fit_text(t, 94, 0.82, 0.5)
	end
	local dir = S.flip and -1 or 1
	for k = 1, SECTIONS do
		local left = g.sections[k]
		if left > 0 and left < 100 then
			local x, y = S.to_px(middle(k - 1), WALL_Y)
			gauge(x, y + dir * 40, left / 100, left > 40 and theme.gold or theme.red, k - 1 == GATE and F("cl.siege.gate", "Gate %d%%", left) or F("cl.siege.wall", "Wall %d%%", left))
		end
	end
	if g.sally then
		local x, y = S.to_px(FIELD_W / 2, CAMP_Y)
		if g.square > 0 then gauge(x, y - dir * 48, g.square / 100, S.flip and theme.green or theme.red, F("cl.siege.fire", "Fire %d%%", g.square)) end
	elseif g.square > 0 then gauge(g.square_at[1], g.square_at[2] + dir * 52, g.square / 100, M.storms(S) and theme.green or theme.red, F("cl.siege.square_held", "Square %d%%", g.square)) end
end

-- The engines burn: the more, the longer the torches have been at work.
local function burn(S, dt, active)
	local g = S.siege
	local want = g.square > 0 and 2 + math.floor(g.square / 9) or 0
	local ex, ey = S.to_px(FIELD_W / 2, CAMP_Y)
	while #g.flames < want do
		local n, wide = #g.flames, (g.works or 1) > 1 and 66 or 13
		local x, y = ex + ((n * 7 % 11) / 10 * 2 - 1) * wide, ey + ((n * 5 % 7) / 6 * 2 - 1) * 24
		g.flames[n + 1] = put(S, "camp_fire", x, y, 15, 22, sprites.Z.dust - 0.01, { nw = 18 * SHARP, nh = 26 * SHARP, rot = 0, seed = n * 1.7 })
	end
	while #g.flames > want do sprites.kill(table.remove(g.flames)) end
	for _, f in ipairs(g.flames) do
		local k = 1 + 0.16 * math.sin(S.time * 11 + f.seed * 3) + 0.1 * math.sin(S.time * 17 + f.seed)
		f.w, f.h = 15 * (0.9 + g.square / 260) * (2 - k), 22 * (0.9 + g.square / 200) * k
	end
	if want > 0 and active then
		g.crackle = (g.crackle or 0) - dt
		if g.crackle <= 0 then
			g.crackle = 1.7
			S.hear("blaze", { x = ex }, 0.5 + g.square / 200, 0.08)
		end
		if rnd() < dt * 7 then S.puff(ex + (rnd() * 2 - 1) * 40, ey + 14, 30 + rnd(30), 0.5, 1.6) end
	end
end

-- The ram goes before a regiment at the gate; it is the same ram for everybody.
local function drive_ram(S, dt, active)
	local g = S.siege
	local gx, gy = S.to_px(middle(GATE), WALL_Y - HALF)
	local dir = S.flip and -1 or 1
	local at, who
	for _, u in ipairs(S.order) do
		local kind = S.ctx and S.ctx.types and S.ctx.types[u.token]
		local foot = not M.arm or M.arm(kind) == "foot"
		if u.rams and not u.routed then at = u end
		if u.side == 0 and foot and math.abs(u.mx - middle(GATE)) <= 22000 and not u.routed and not u.siege_tower
			and not u.on_wall and not u.horse and u.fw == 20 and u.my < WALL_Y - HALF then
			local d = math.abs(u.x - gx) + math.abs(u.y - gy) * 0.4
			if not who or d < who.d then who = { d = d, u = u } end
		end
	end
	local x, y
	if at then x, y = gx, gy - dir * 27
	elseif g.sections[GATE + 1] <= 0 then x, y = g.ram and g.ram.x or nil, g.ram and g.ram.y or nil
	elseif who then
		x, y = who.u.x, who.u.y + dir * (who.u.hd + 34)
		if (y - gy) * dir > -27 then y = gy - dir * 27 end
	end
	if not x then return end
	if not g.ram then g.ram = put(S, "siege_ram", x, y, 30, 62, sprites.Z.unit + 0.05, { nw = 30 * SHARP, nh = 62 * SHARP }) g.ram.home = { x, y } end
	local r = g.ram
	if S.plan then r.home = { x, y } end
	local hx, hy = r.home[1], r.home[2]
	local dx, dy = x - hx, y - hy
	local far = math.sqrt(dx * dx + dy * dy)
	local step = active and math.min(far, 34 * dt) or far
	if far > 0.01 then hx, hy = hx + dx / far * step, hy + dy / far * step end
	r.home = { hx, hy }
	local swing = 0
	if at and active then
		g.beat = (g.beat or 0) + dt
		local p = g.beat % 1.5
		swing = p < 1.15 and -9 * math.sin(p / 1.15 * math.pi / 2) or -9 + 11 * (p - 1.15) / 0.35
		if p < (g.last_beat or 0) then
			S.hear("ram", r, 0.9, 0.06)
			camera.bump(S, 1.6)
			for _ = 1, 3 do S.puff(gx + (rnd() * 2 - 1) * 16, gy, 16 + rnd(12), 0.6, 0.7) end
		end
		g.last_beat = p
	end
	r.x, r.y = hx, hy + dir * swing
end

local function siege_gear(S, u)
	local g = S.siege
	local dir = S.flip and -1 or 1
	local _, face = S.to_px(0, WALL_Y - HALF)
	local gear = g.gear[u.token]
	if u.siege_tower then
		if not gear then
			gear = { put(S, "siege_tower", u.x, u.y, 46, 50, sprites.Z.unit + 0.05, { nw = 46 * SHARP, nh = 50 * SHARP, tint = u.color }) }
			g.gear[u.token] = gear
		end
		local it = gear[1]
		if not gear.stands and not u.routed then
			if u.climbs or u.on_wall then
				gear.stands, it.x, it.y, it.rot = true, u.x, face - dir * 20, S.flip and math.pi or 0
			else
				it.x, it.y, it.rot = u.x + math.cos(u.heading) * (u.hd + 20), u.y + math.sin(u.heading) * (u.hd + 20), u.heading - math.pi / 2
			end
		end
	elseif (u.climbs or (u.on_wall and u.side == 0)) and not gear then
		gear = {}
		for i = -2, 2 do gear[#gear + 1] = put(S, "siege_ladder", u.x + i * 19 + rnd(5), face - dir * 9, 12, 38, sprites.Z.unit - 0.05, { nw = 12 * SHARP, nh = 40 * SHARP }) end
		g.gear[u.token] = gear
	end
end

-- Archers in the towers of the wall, as long as no enemy stands beside them.
local function towers_shoot(S, dt)
	for _, t in ipairs(S.siege.towers) do
		t.wait = t.wait - dt
		if t.wait <= 0 then
			t.wait = 1.4 + rnd() * 0.8
			local best, foe
			for _, u in ipairs(S.order) do
				if u.side == 0 and not u.routed then
					local dx, dy = u.mx - t.at, u.my - WALL_Y
					if u.on_wall and math.abs(dx) < 40000 then best, foe = 0, nil break end
					local d = math.sqrt(dx * dx + dy * dy)
					if not u.on_wall and dy < 0 and d < TOWER_RANGE and (not best or d < best) then best, foe = d, u end
				end
			end
			if foe then
				S.hear("volley", t, 0.25, 0.1)
				for _ = 1, 3 do S.shoot(t.x + rnd(16) - 8, t.y + rnd(12) - 6, foe.x + (rnd() * 2 - 1) * foe.hw * 0.9, foe.y + (rnd() * 2 - 1) * foe.hd, "arrow", rnd() * 0.4, foe.siege_tower or S.siege.sally) end
			end
		end
	end
end

-- A stone has struck: the nearest engine of the attackers has thrown it.
local function stones(S)
	local g = S.siege
	for k, _ in pairs(g.hit or {}) do
		if k - 1 ~= GATE and g.sections[k] > 0 then
			local x, y = S.to_px(middle(k - 1), WALL_Y - HALF)
			local best, who
			for _, u in ipairs(S.order) do
				if u.side == 0 and u.type == "ballista" and not u.routed then
					local d = math.abs(u.x - x)
					if not best or d < best then best, who = d, u end
				end
			end
			if who and S.time - (who.thrown or -9) > 0.9 then
				who.thrown = S.time
				local tx = x + (rnd() * 2 - 1) * 26
				S.shoot(who.x, who.y, tx, y, "rock")
				S.puff(tx, y, 26, 0.9, 1)
				S.hear("arrows_hit", { x = tx }, 0.7, 0.2)
			end
		end
	end
	g.hit = nil
end

function M.animate(S, dt, active)
	local g = S.siege
	if not g then return end
	if not g.built then build(S) end
	news(S)
	marks(S)
	for _, u in ipairs(S.order) do siege_gear(S, u) end
	if g.sally then burn(S, dt, active) else drive_ram(S, dt, active) end
	if active then
		towers_shoot(S, dt)
		stones(S)
	end
end

return M
