-- ui/tips.lua — explanations of numbers: what a value is made of. A part of the screen registers its
-- node with a builder; the note is drawn at the cursor (or above the finger) while it is wanted.
-- builder() returns { title =, rows = { { label, value, good = bool|nil } ... }, total = row, note = text }.

local theme = require("lua.ui.theme")
local kit = require("lua.ui.kit")

local M = {}

local W = 300

-- An invisible area with an explanation; o = { parent, x, y, w, h, group }.
function M.area(o, build)
	local n = kit.group(o.parent, o.x, o.y)
	gui.set_size(n, vmath.vector3(o.w, o.h, 0))
	kit.tip(n, o.group, build)
	return n
end

-- Draws the note of `zone` for the point (x, y); returns its node.
function M.draw(root, zone, x, y)
	local d = zone.build()
	if not d then return nil end
	print(string.format("SMOKE:TIP rows=%d", #(d.rows or {})))
	local v, s = kit.view, kit.view.k
	local g = kit.group(root, 0, 0)
	local bg = kit.box({ parent = g, x = 0, y = 0, w = W, h = 10, image = "panel_dark", slice = 18 })
	local L, R = -W / 2 + 18, W / 2 - 18
	local cy = -22
	kit.fit_text(kit.text({ parent = g, x = L, y = cy, w = W, h = 18, text = d.title, color = theme.gold_soft, scale = 1.05 }), W - 36, 1.05, 0.6)
	cy = cy - 7
	local function row(r, strong)
		cy = cy - 18
		local col = r.good == true and theme.good or (r.good == false and theme.red_dark or theme.cream)
		local vt = kit.text({ parent = g, x = R, y = cy, w = 130, h = 16, pivot = gui.PIVOT_E, text = r[2] or "", color = col, scale = strong and 1.05 or 0.95 })
		kit.fit_text(kit.text({ parent = g, x = L, y = cy, w = 220, h = 16, text = r[1], color = strong and theme.cream or theme.ink_soft, scale = strong and 1.02 or 0.94 }),
			W - 46 - kit.text_width(vt), strong and 1.02 or 0.94, 0.55)
	end
	for _, r in ipairs(d.rows or {}) do row(r) end
	if d.total then
		cy = cy - 13
		kit.box({ parent = g, x = 0, y = cy, w = W - 36, h = 1, image = "white", color = theme.rule })
		cy = cy + 3
		row(d.total, true)
	end
	if d.note then
		cy = cy - 14
		local t = kit.text({ parent = g, x = L, y = cy, w = W - 36, h = 100, text = d.note, wrap = true, color = theme.ink_soft, scale = 0.88 })
		gui.set_pivot(t, gui.PIVOT_NW)
		gui.set_position(t, vmath.vector3(L, cy, 0))
		cy = cy - kit.text_height(t, W - 36)
	end
	local h = -cy + 16
	gui.set_size(bg, vmath.vector3(W, h, 0))
	gui.set_position(bg, vmath.vector3(0, -h / 2, 0))
	-- under the point if it stands high, else over it
	local w2, up = W * s / 2, v.touch and 46 or 20
	local px = math.max(v.x0 + w2 + 4, math.min(v.x1 - w2 - 4, x))
	local top = y > (v.y0 + v.y1) / 2 and y - up or y + up + h * s
	top = math.max(v.y0 + h * s + 4, math.min(v.y1 - 4, top))
	gui.set_position(g, vmath.vector3(px, top, 0))
	gui.set_scale(g, vmath.vector3(s, s, 1))
	kit.fade_in(g, 0.12)
	return g
end

return M
