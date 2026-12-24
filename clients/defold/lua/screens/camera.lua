-- screens/camera.lua — the camera of the battle. The field is a picture of fixed size (battle.lua: mm_to_px);
-- the camera only moves and enlarges the layer it lies on together with the sprites of the soldiers.
-- S.eye = what stands in the middle of the window and how close; S.goal = where the camera is going.

local sprites = require("lua.battle_sprites")

local M = {}

local CX, CY = 448, 332  -- the middle of the picture
M.CX, M.CY, M.MAX = CX, CY, 4

local function clamp(v, a, b) return math.max(a, math.min(b, v)) end

function M.reset(S)
	S.eye, S.goal = { x = CX, y = CY, z = 1 }, { x = CX, y = CY, z = 1 }
	S.shake, S.keys = 0, {}
end

-- Keeps the edge of the picture out of the window.
local function fence(S, e)
	local w = S.win
	e.z = clamp(e.z, 1, M.MAX)
	local k = S.base_z * e.z
	local hw, hh = (w.x1 - w.x0) / 2 / k, (w.y1 - w.y0) / 2 / k
	local fw, fh = math.max(hw, S.field_w / 2 - 2), math.max(hh, S.field_h / 2 - 2)
	e.x = clamp(e.x, CX - fw + hw, CX + fw - hw)
	e.y = clamp(e.y, CY - fh + hh, CY + fh - hh)
end

function M.apply(S)
	local e, w = S.eye, S.win
	fence(S, e)
	local k = S.base_z * e.z
	local jx, jy = 0, 0
	if S.shake > 0.05 then
		jx, jy = (math.random() * 2 - 1) * S.shake, (math.random() * 2 - 1) * S.shake
	end
	local x, y = (w.x0 + w.x1) / 2 - e.x * k + jx, (w.y0 + w.y1) / 2 - e.y * k + jy
	gui.set_position(S.world, vmath.vector3(x, y, 0))
	gui.set_scale(S.world, vmath.vector3(k, k, 1))
	sprites.set_world(x, y, k)
	-- banners and lines grow slower than the men
	local ui = e.z ^ -0.72
	if S.ui ~= ui then
		S.ui = ui
		S.zoomed = true
	end
end

-- Moves by a distance on the plane of the screen, at once: the hand holds the field.
function M.pan(S, dx, dy)
	local k = S.base_z * S.eye.z
	S.eye.x, S.eye.y = S.eye.x - dx / k, S.eye.y - dy / k
	fence(S, S.eye)
	S.goal.x, S.goal.y, S.goal.z = S.eye.x, S.eye.y, S.eye.z
	M.apply(S)
end

-- Zooms so that the point under (x, y) stays there; `smooth` for the wheel.
function M.zoom(S, x, y, factor, smooth)
	local g, w = S.goal, S.win
	local ox, oy = x - (w.x0 + w.x1) / 2, y - (w.y0 + w.y1) / 2
	local k0 = S.base_z * g.z
	g.z = clamp(g.z * factor, 1, M.MAX)
	local k1 = S.base_z * g.z
	g.x, g.y = g.x + ox / k0 - ox / k1, g.y + oy / k0 - oy / k1
	fence(S, g)
	if not smooth then
		S.eye.x, S.eye.y, S.eye.z = g.x, g.y, g.z
		M.apply(S)
	end
end

-- Looks at a rectangle of the picture.
function M.look(S, x0, y0, x1, y1, most, at_once)
	local w = S.win
	local z = math.min((w.x1 - w.x0) / math.max(1, x1 - x0), (w.y1 - w.y0) / math.max(1, y1 - y0)) / S.base_z
	local g = S.goal
	g.x, g.y, g.z = (x0 + x1) / 2, (y0 + y1) / 2, clamp(z, 1, most or 1.7)
	fence(S, g)
	if at_once then S.eye.x, S.eye.y, S.eye.z = g.x, g.y, g.z end
end

-- Slides to a point; comes closer when it was far away.
function M.go_to(S, x, y)
	local g = S.goal
	g.x, g.y, g.z = x, y, math.max(g.z, 1.8)
	fence(S, g)
end

function M.bump(S, strength) S.shake = math.min(7, S.shake + strength) end

function M.update(S, dt)
	local e, g, keys = S.eye, S.goal, S.keys
	local dx, dy = (keys.right and 1 or 0) - (keys.left and 1 or 0), (keys.up and 1 or 0) - (keys.down and 1 or 0)
	if dx ~= 0 or dy ~= 0 then
		local step = 620 * dt / (S.base_z * g.z)
		g.x, g.y = g.x + dx * step, g.y + dy * step
		fence(S, g)
	end
	local near = 1 - math.exp(-dt * 11)
	local moved = math.abs(g.x - e.x) + math.abs(g.y - e.y) + math.abs(g.z - e.z) * 100 > 0.05
	if moved then e.x, e.y, e.z = e.x + (g.x - e.x) * near, e.y + (g.y - e.y) * near, e.z + (g.z - e.z) * near end
	local shaking = S.shake > 0
	S.shake = S.shake > 0.05 and S.shake * math.exp(-dt * 6.5) or 0
	if moved or shaking then M.apply(S) end
end

return M
