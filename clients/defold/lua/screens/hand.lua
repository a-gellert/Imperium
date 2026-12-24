-- screens/hand.lua — the hand on the field of battle, the same while the army is drawn up and while it fights:
-- a frame picks regiments, a stroke draws the front they fall in along, a regiment is dragged where it should
-- go, the wheel and the middle button (two fingers) move the camera. What the gestures mean is decided by
-- `by`, the module that takes them: deploy.lua or command.lua. It gives
--   own(S, token), choose(S, set), places(S) -> { { token, x, y } }, fall_in(S, places),
--   point(S, held, double), carry(S, held, x, y), drop(S, held, x, y)

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")
local camera = require("lua.screens.camera")
local drill = require("lua.screens.drill")

local M = {}

local DOUBLE = 0.38
local time = 0

function M.tick(dt) time = time + dt end

-- ---------------------------------------------------------------------- picture

local function wipe(S)
	kit.delete(S.hand_marks)
	kit.delete(S.hand_box)
	S.hand_marks, S.hand_box = nil, nil
end

-- A place where a regiment will stand: its ground and the way it will look.
function M.ghost(S, parent, p, color, alpha)
	local x, y = S.to_px(p.x, p.y)
	local e = S.extent(S.units[p.token] and S.units[p.token].formation == 2 and 2 or 0, p.ranks)
	local w, h = e.hw * 2 * S.px, e.hd * 2 * S.px * 1.35
	local face = p.face / 1000 + (S.flip and 180 or 0)
	local g = kit.group(parent, x, y)
	gui.set_rotation(g, vmath.vector3(0, 0, face - 90))
	kit.box({ parent = g, x = 0, y = 0, w = w, h = h, image = "white", color = theme.with_alpha(color, 0.24 * alpha) })
	local t = 1.6 * S.ui
	kit.box({ parent = g, x = 0, y = h / 2, w = w, h = t * 1.8, image = "white", color = theme.with_alpha(color, 0.95 * alpha) })
	kit.box({ parent = g, x = 0, y = -h / 2, w = w, h = t, image = "white", color = theme.with_alpha(color, 0.5 * alpha) })
	for _, s in ipairs({ -1, 1 }) do kit.box({ parent = g, x = s * w / 2, y = 0, w = t, h = h, image = "white", color = theme.with_alpha(color, 0.5 * alpha) }) end
	local a = kit.box({ parent = g, x = 0, y = h / 2 + 10 * S.ui, w = 16 * S.ui, h = 16 * S.ui, image = "arrow", color = theme.with_alpha(color, 0.95 * alpha) })
	gui.set_rotation(a, vmath.vector3(0, 0, 90))
	return g
end

local function draw_line(S, places)
	kit.delete(S.hand_marks)
	S.hand_marks = kit.group(S.label_root, 0, 0)
	for _, p in ipairs(places) do M.ghost(S, S.hand_marks, p, theme.gold_soft, 1) end
end

local function draw_box(S, h)
	kit.delete(S.hand_box)
	local g = kit.group(S.hand_root, 0, 0)
	S.hand_box = g
	local w, t = math.abs(h.tx - h.x), math.abs(h.ty - h.y)
	local cx, cy = (h.tx + h.x) / 2, (h.ty + h.y) / 2
	kit.box({ parent = g, x = cx, y = cy, w = w, h = t, image = "white", color = theme.rgb(255, 226, 150, 0.13) })
	for _, s in ipairs({ -1, 1 }) do
		kit.box({ parent = g, x = cx + s * w / 2, y = cy, w = 1.6, h = t, image = "white", color = theme.rgb(255, 226, 150, 0.9) })
		kit.box({ parent = g, x = cx, y = cy + s * t / 2, w = w, h = 1.6, image = "white", color = theme.rgb(255, 226, 150, 0.9) })
	end
end

-- ---------------------------------------------------------------------- gestures

local function mode_of(S, h)
	local some = next(S.picked) ~= nil
	if h.btn == "middle" then return "pan" end
	if h.btn == "right" then return some and "line" or "pan" end
	if h.unit and h.by.own(S, h.unit.token) then return "carry" end
	return kit.view.touch and some and "line" or "box"
end

function M.press(S, by, x, y, btn, shift, unit_at)
	local mx, my, px, py = S.to_field(x, y)
	if not mx then return false end
	S.held = { by = by, t = time, btn = btn or "left", shift = shift, x = x, y = y, lx = x, ly = y, mx = mx, my = my, px = px, py = py, unit = unit_at(S, mx, my, px, py) }
	return true
end

function M.drag(S, x, y)
	local h = S.held
	if not h then return end
	h.mode = h.mode or mode_of(S, h)
	h.tx, h.ty = x, y
	if h.mode == "pan" then
		camera.pan(S, x - h.lx, y - h.ly)
	elseif h.mode == "box" then
		draw_box(S, h)
	elseif h.mode == "line" then
		local mx, my = S.to_field(x, y, true)
		h.places = (mx - h.mx) ^ 2 + (my - h.my) ^ 2 >= drill.SHORTEST ^ 2 and drill.line(S, h.by.places(S), h.mx, h.my, mx, my) or nil
		draw_line(S, h.places or {})
	else
		h.by.carry(S, h, x, y)
	end
	h.lx, h.ly = x, y
end

local function framed(S, h, x, y)
	local _, _, ax, ay = S.to_field(h.x, h.y, true)
	local _, _, bx, by = S.to_field(x, y, true)
	local x0, x1, y0, y1 = math.min(ax, bx), math.max(ax, bx), math.min(ay, by), math.max(ay, by)
	local set, n = {}, 0
	if h.shift then for token in pairs(S.picked) do set[token] = true end end
	for _, u in ipairs(S.order) do
		if not u.routed and h.by.own(S, u.token) then
			local rx, ry = drill.reach(u.hw, u.hd, math.deg(u.heading) * 1000)
			if u.x + rx * 0.6 > x0 and u.x - rx * 0.6 < x1 and u.y + ry * 0.6 > y0 and u.y - ry * 0.6 < y1 then set[u.token], n = true, n + 1 end
		end
	end
	print("SMOKE:FRAME " .. n)
	h.by.choose(S, set)
end

function M.release(S, x, y, moved)
	local h = S.held
	S.held = nil
	wipe(S)
	if not h then return end
	if moved and h.mode == "box" then return framed(S, h, x, y) end
	if moved and h.mode == "line" and h.places then return h.by.fall_in(S, h.places) end
	if moved and h.mode == "carry" then return h.by.drop(S, h, x, y) end
	if moved and h.mode ~= "line" then return end
	-- a click; twice in the same place it means more (from letting go to the next press)
	local l = S.last_click
	local double = l and l.btn == h.btn and h.t - l.t < (kit.view.touch and 0.5 or DOUBLE) and math.abs(l.x - h.x) + math.abs(l.y - h.y) < (kit.view.touch and 44 or 14)
	S.last_click = not double and { btn = h.btn, t = time, x = h.x, y = h.y } or nil
	h.by.point(S, h, double == true)
end

function M.cancel(S)
	S.held = nil
	wipe(S)
end

return M
