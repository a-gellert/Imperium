-- Shared state between the GUI battle screen and main/battle_sprites.script.
-- The screen owns the battle rules and the picture state (positions, animations, tints);
-- the controller turns these logical items into pooled Defold sprite components.
-- `[script] shared_state = 1` in game.project makes this module table common to both scripts.

local M = {}

-- World z layers (orthographic projection -1000..1000): larger z is closer to the camera.
M.Z = {
	field = -0.90,
	ground = -0.80,   -- rivers, fords, fallen
	unit = -0.50,     -- soldiers
	dust = -0.32,
	missile = -0.28,
	spark = -0.24,
}

M.items = {}
M.field = nil
M.visible = false
M.world = { x = 0, y = 0, s = 1 }

function M.set_world(x, y, s)
	M.world.x, M.world.y, M.world.s = x, y, s
end

function M.show(on)
	M.visible = on == true
end

-- Adds a logical sprite; fields are mutated directly by the battle screen each frame.
-- o = { proto = "soldier"|"battle"|"ui", anim, x, y, w, h, nw, nh, rot, tint, z }
function M.spawn(o)
	o.dead = false
	M.items[#M.items + 1] = o
	return o
end

function M.kill(it)
	if it then it.dead = true end
end

-- Used on battle reset; the field background is kept and updated by set_field.
function M.clear()
	for _, it in ipairs(M.items) do it.dead = true end
end

function M.set_field(o)
	local f = M.field
	if not f then
		f = { proto = "field", dead = false, nw = 880, nh = 587, z = M.Z.field }
		M.field = f
	end
	for k, v in pairs(o) do f[k] = v end
	return f
end

return M
