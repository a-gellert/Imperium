-- ui/pages.lua — places a window on the screen. On a phone held upright a wide window is shown page by
-- page: every page is a strip of the window from x0 to x1, turned with a swipe or with the bar below it.
-- Elsewhere the whole window is seen and there are no pages.

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")

local M = {}
local BAR = 78        -- height taken by the bar with the arrows
local WIDEST = 700    -- a window up to this width needs no pages

-- o = { root, group = modal group, win, w, h, pages = { { x0, x1 } ... } or nil, page = number to begin with,
--       top = height kept free above the window, tabs = node that stands there, on_close, on_turn(page) }
function M.open(o)
	o.pages = o.w > WIDEST and (o.pages or { { -o.w / 2 - 6, 6 }, { -6, o.w / 2 + 6 } }) or nil
	o.page = math.max(1, math.min(o.page or 1, o.pages and #o.pages or 1))
	M.current = o
	M.place(o)
	return o
end

function M.close(o)
	if M.current == o then M.current = nil end
end

local function paged(o) return kit.view.tall and o.pages ~= nil end

local function draw_bar(o)
	kit.delete(o.bar)
	o.bar = nil
	if not paged(o) then return end
	local v = kit.view
	local g = kit.group(o.root, (v.x0 + v.x1) / 2, v.y0 + kit.dock_low + BAR / 2)
	o.bar = g
	kit.box({ parent = g, x = 0, y = 0, w = v.w + 20, h = BAR + 6, image = "bar", slice = 7, color = theme.rgb(24, 15, 9) })
	for _, side in ipairs({ -1, 1 }) do
		local there = o.page + side >= 1 and o.page + side <= #o.pages
		local b = kit.button({ id = side < 0 and "page_back" or "page_on", parent = g, x = -v.w / 2 + (side < 0 and 62 or 300), y = 0, w = 104, h = 58, text = "", style = "dark", group = o.group, enabled = there,
			on_click = function() M.turn(o, o.page + side) end })
		local a = kit.box({ parent = b.node, x = 0, y = 0, w = 30, h = 30, image = "arrow", color = theme.with_alpha(theme.gold_soft, there and 1 or 0.3) })
		if side < 0 then gui.set_rotation(a, vmath.vector3(0, 0, 180)) end
	end
	for i = 1, #o.pages do
		kit.box({ parent = g, x = -v.w / 2 + 181 + (i - (#o.pages + 1) / 2) * 26, y = 0, w = 15, h = 15, image = "circle", color = i == o.page and theme.gold_soft or theme.track })
	end
	if o.on_close then
		kit.button({ id = "close", parent = g, x = v.w / 2 - 112, y = 0, w = 204, h = 58, text = o.close_text, style = o.close_style or "dark", scale = 1.25, group = o.group, on_click = o.on_close })
	end
end

-- Puts the window where it belongs now: the page, the size of the screen, the adviser's card.
function M.place(o, slide, quiet)
	local x, y, s = kit.window_fit(o.w, o.h, paged(o) and o.pages[o.page] or nil, paged(o) and BAR or 0, kit.view.tall and o.top or 0)
	o.scale = s
	gui.cancel_animations(o.win, "scale")
	gui.cancel_animations(o.win, "position")
	if slide then
		gui.animate(o.win, "position", kit.v3(x, y), gui.EASING_OUTQUAD, 0.2)
		gui.animate(o.win, "scale", vmath.vector3(s, s, 1), gui.EASING_OUTQUAD, 0.2)
	else
		gui.set_position(o.win, kit.v3(x, y))
		gui.set_scale(o.win, vmath.vector3(s, s, 1))
	end
	if o.tabs then gui.set_position(o.tabs, kit.v3(640, y + (o.h / 2 + 8) * s + (o.top or 0) / 2)) end
	if not quiet then draw_bar(o) end
end

function M.turn(o, page)
	if not paged(o) or page < 1 or page > #o.pages or page == o.page then return false end
	o.page = page
	if o.on_turn then o.on_turn(page) end
	M.place(o, true)
	return true
end

-- A finger drawn across the window; true when a page was turned.
function M.swipe(dx, dy)
	local o = M.current
	if not o or kit.top_modal() ~= o.group or math.abs(dx) < 90 or math.abs(dx) < 1.5 * math.abs(dy) then return false end
	return M.turn(o, o.page + (dx < 0 and 1 or -1))
end

-- Turns to the page where something at `x` of the screen lies now (the adviser shows it).
function M.reveal(x)
	local o = M.current
	local v = kit.view
	if not o or not paged(o) or (x > v.x0 + 10 and x < v.x1 - 10) then return end
	local at = (x - gui.get_position(o.win).x) / gui.get_scale(o.win).x
	for i, p in ipairs(o.pages) do
		if at >= p[1] and at <= p[2] then return M.turn(o, i) end
	end
end

return M
