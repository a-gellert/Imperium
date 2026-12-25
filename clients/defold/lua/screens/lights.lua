-- screens/lights.lua — fire on the field: the torches of a night battle, the lamps of the camp and of the wall,
-- the braziers of those who shoot burning arrows, and what still burns where these have come down.
-- Only a picture; the core knows nothing of it.

local kit = require("lua.ui.kit")
local sprites = require("lua.battle_sprites")

local M = {}

local rnd = math.random
local WARM = { 1, 0.56, 0.2 }
local FIRES = 26  -- so many arrows may burn on the ground at once

function M.night(S) return S.siege ~= nil and S.siege.sally == true end

function M.wipe(S) S.lights = nil end

local function glow(x, y, size, force)
	return sprites.spawn({ proto = "glow", anim = "glow", nw = 64, nh = 64, x = x, y = y, w = size, h = size, z = sprites.Z.unit + 0.1,
		tint = vmath.vector4(WARM[1], WARM[2], WARM[3], force) })
end
M.glow = glow

local function flame(x, y, w)
	return sprites.spawn({ proto = "fx", anim = "camp_fire", nw = 54, nh = 78, x = x, y = y, w = w, h = w * 1.45, z = sprites.Z.dust - 0.01, tint = vmath.vector4(1) })
end

-- A light: a tongue of fire and the warm ground round it. `size`: how far it shines.
local function light(S, x, y, w, size)
	local force = M.night(S) and 0.5 or 0.16
	return { flame = flame(x, y, w), glow = glow(x, y, size, force), x = x, y = y, w = w, size = size, force = force, seed = rnd() * 9 }
end

local function flicker(l, t, k)
	local a = math.sin(t * 9 + l.seed * 5) * 0.5 + math.sin(t * 15.7 + l.seed * 3) * 0.3
	l.flame.x, l.flame.y = l.x, l.y
	l.flame.w, l.flame.h = l.w * (1 - a * 0.12) * k, l.w * 1.45 * (1 + a * 0.18) * k
	l.glow.x, l.glow.y = l.x, l.y
	l.glow.w, l.glow.h = l.size * (1 + a * 0.05), l.size * (1 + a * 0.05)
	l.glow.tint = vmath.vector4(WARM[1], WARM[2], WARM[3], l.force * (0.88 + a * 0.16) * k)
end

local function put_out(l)
	sprites.kill(l.flame)
	sprites.kill(l.glow)
end

-- A burning arrow has come down, or a torch has been dropped.
function M.burn(S, x, y, w, life)
	local L = S.lights
	if not L then return end
	if #L.ground >= (kit.view.touch and FIRES / 2 or FIRES) then put_out(table.remove(L.ground, 1)) end
	local l = light(S, x, y, w or 4.5, M.night(S) and 46 or 30)
	l.life = life or 2.2 + rnd() * 2
	L.ground[#L.ground + 1] = l
end

-- Lamps that stand: on the towers and beside the gate, before the tents, on the square.
local function lamps(S, L)
	local g = S.siege
	if not g or not g.built or L.lit then return end
	L.lit = true
	local function lamp(x, y, w, size) L.stand[#L.stand + 1] = light(S, x, y, w, size) end
	for _, t in ipairs(g.towers) do lamp(t.x, t.y, 7, 118) end
	if not M.night(S) then return end
	if g.square_at then lamp(g.square_at[1], g.square_at[2], 9, 170) end
	for i, tent in ipairs(g.tents or {}) do
		if i % 3 == 2 then lamp(tent[1] + 27, tent[2] - 6, 8, 128) end
	end
end

-- Who carries the light of a regiment: a man on each wing, and one in the middle when it is wide.
local WINGS = { -0.8, 0.8, 0 }
local function bearers(S, u, L, lit)
	local held = L.held[u]
	if not lit or u.routed then
		if held then
			for _, l in ipairs(held) do
				if u.routed then M.burn(S, l.x, l.y, 5, 3 + rnd() * 3) end
				put_out(l)
			end
			L.held[u] = nil
		end
		return
	end
	if #u.soldiers == 0 then return end
	if not held then
		held = {}
		L.held[u] = held
	end
	for i = 1, (kit.view.touch or u.hw < 30) and 2 or 3 do
		local l = held[i]
		if not l or l.man.gone or not l.man.row then
			-- the one before has fallen: whoever stands nearest to the place takes the torch up
			local best, man
			for _, m in ipairs(u.soldiers) do
				local d = math.abs(m.fx - WINGS[i]) + m.row * 0.12
				if m.x and (not best or d < best) then best, man = d, m end
			end
			if not man then return end
			if not l then
				l = light(S, man.x, man.y, 5.5, 74)
				held[i] = l
			end
			l.man = man
		end
		local m, a = l.man, l.man.facing or u.heading
		l.x, l.y = m.x + math.sin(a) * 5 + math.cos(a) * 2, m.y - math.cos(a) * 5 + math.sin(a) * 2
	end
end

function M.animate(S, dt)
	local L = S.lights
	if not L then
		L = { stand = {}, ground = {}, held = {} }
		S.lights = L
	end
	local night, t = M.night(S), S.time
	lamps(S, L)
	for _, l in ipairs(L.stand) do flicker(l, t, 1) end
	for _, u in ipairs(S.order) do
		bearers(S, u, L, night or u.burning)
		for _, l in ipairs(L.held[u] or {}) do flicker(l, t, 1) end
	end
	for i = #L.ground, 1, -1 do
		local l = L.ground[i]
		l.life = l.life - dt
		if l.life <= 0 then
			put_out(l)
			table.remove(L.ground, i)
		else
			flicker(l, t, math.min(1, l.life / 0.8))
		end
	end
	-- the engines on fire light up the whole camp
	local g = S.siege
	local blaze = g and g.flames and #g.flames > 0 and g.square or nil
	if blaze and not L.blaze then L.blaze = glow(g.fire_at[1], g.fire_at[2], 200, 0.6) end
	if L.blaze then
		local k = blaze and 1 + math.sin(t * 7) * 0.05 + math.sin(t * 12.3) * 0.04 or 0
		local size = (170 + (blaze or 0) * 2.4) * k
		L.blaze.w, L.blaze.h = math.max(1, size), math.max(1, size)
		L.blaze.tint = vmath.vector4(WARM[1], WARM[2], WARM[3], 0.65 * k)
	end
end

return M
