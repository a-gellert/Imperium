-- ui/kit.lua — small GUI toolkit over Defold gui.* for the client screens:
-- layer roots, textured boxes, labels, icons, buttons with hover/press feedback,
-- a modal stack for input focus and tiny tween helpers. No game rules here.

local theme = require("lua.ui.theme")
local l10n = require("lua.l10n")

local M = {}

-- Font sets with their own glyphs: Japanese, Korean and Chinese use the CJK fonts declared in hud.gui.
local CJK = { ja = "ja", ko = "ko", zh = "zh" }
local node_font = setmetatable({}, { __mode = "k" })  -- node -> logical font ("main" / "label" / "heading")

function M.font_id(base)
	local script = CJK[l10n.lang()]
	return script and (base .. "_" .. script) or base
end

-- Moves every live text node to the font set of the current language (called after L / language setting).
function M.refresh_fonts()
	for node, base in pairs(node_font) do
		pcall(gui.set_font, node, M.font_id(base))
	end
end

-- UTF-8 code points of a string. Defold's line break only knows spaces, so Japanese and Chinese
-- (and long Korean words) are wrapped here by width, with the usual punctuation rules.
local function utf8_chars(s)
	local out = {}
	for ch in string.gmatch(s, "[%z\1-\127\194-\244][\128-\191]*") do out[#out + 1] = ch end
	return out
end
local NO_LINE_START = {}
for _, ch in ipairs(utf8_chars("、。，．！？：；）」』】〕〉》”’…ー・,.;:!?)")) do NO_LINE_START[ch] = true end
local NO_LINE_END = {}
for _, ch in ipairs(utf8_chars("（「『【〔〈《“‘(")) do NO_LINE_END[ch] = true end

local function cjk_units(text, korean)
	local chars = utf8_chars(text)
	local units, buf = {}, ""
	local function push(u) if u ~= "" then units[#units + 1] = u end end
	local function flush() push(buf); buf = "" end
	for i, ch in ipairs(chars) do
		if ch == "\n" then flush(); units[#units + 1] = "\n"
		elseif ch == " " then flush(); units[#units + 1] = " "
		elseif korean then
			-- Korean breaks at spaces; keep a word as one unit, a too long word is split below.
			buf = buf .. ch
		else
			local prev = chars[i - 1] or ""
			local nextc = chars[i + 1] or ""
			if NO_LINE_START[ch] and #units > 0 and units[#units] ~= "\n" and units[#units] ~= " " then
				units[#units] = units[#units] .. ch
			elseif NO_LINE_END[prev] and #units > 0 and units[#units] ~= "\n" and units[#units] ~= " " then
				units[#units] = units[#units] .. ch
			elseif string.match(ch, "^[%w]$") and string.match(prev, "^[%w]$") and #units > 0 then
				units[#units] = units[#units] .. ch  -- keep Latin words and numbers together
			else
				units[#units + 1] = ch
			end
		end
	end
	flush()
	return units
end

function M.wrap_text(node, text, max_w)
	local lang = l10n.lang()
	if lang ~= "ja" and lang ~= "ko" and lang ~= "zh" then return text end
	if not text or text == "" or max_w <= 0 then return text end
	local font = gui.get_font_resource(gui.get_font(node))
	if not font then return text end
	local function width(s)
		local m = resource.get_text_metrics(font, s)
		return m and m.width or 0
	end
	local units = cjk_units(text, lang == "ko")
	local lines, line = {}, ""
	local function flush_line()
		line = string.gsub(line, " +$", "")
		lines[#lines + 1] = line
		line = ""
	end
	local function add_unit(u)
		if u == "\n" then flush_line() return true end
		if line == "" and u == " " then return true end
		if line == "" or width(line .. u) <= max_w then
			line = line .. u
			return true
		end
		return false
	end
	for _, u in ipairs(units) do
		if not add_unit(u) then
			if u == " " then
				flush_line()
			elseif width(u) > max_w then
				-- a single very long word: break it between characters
				for _, ch in ipairs(utf8_chars(u)) do
					if not add_unit(ch) then flush_line(); line = ch end
				end
			else
				flush_line()
				add_unit(u)
			end
		end
	end
	if line ~= "" or #lines == 0 then flush_line() end
	return table.concat(lines, "\n")
end

-- The part of the plane the window shows. Screens are drawn for 1280x720; a window of another shape
-- shows more of the plane at the sides or above, and the screens dock their parts to these edges.
-- `touch`: played with fingers; `k`: how much bigger the controls are drawn there.
M.view = { x0 = 0, y0 = 0, x1 = 1280, y1 = 720, w = 1280, h = 720, k = 1, touch = false }
M.dock = 0      -- width taken at the left edge by the card of the adviser while a window is open
M.dock_low = 0  -- the same at the lower edge, when the phone is held upright
local TALL_W = 660  -- width of the plane that an upright window shows

-- The engine fits 1280x720 into any window; upright the screens are drawn larger than that.
local roots = {}
local function enlarge(root)
	local up = M.view.up or 1
	gui.set_scale(root, vmath.vector3(up, up, 1))
	gui.set_position(root, vmath.vector3(640 * (1 - up), 360 * (1 - up), 0))
end

-- Window size in pixels and pixels per point of the display. Returns true when something changed.
function M.set_window(pw, ph, density, touch)
	local v = M.view
	if pw < 1 or ph < 1 or (v.pw == pw and v.ph == ph and v.density == density and v.touch == touch) then return false end
	v.pw, v.ph, v.density, v.touch = pw, ph, density, touch
	v.tall = ph > pw * 1.1
	local s = v.tall and pw / TALL_W or math.min(pw / 1280, ph / 720)
	v.w, v.h = pw / s, ph / s
	v.x0, v.y0 = 640 - v.w / 2, 360 - v.h / 2
	v.x1, v.y1 = v.x0 + v.w, v.y0 + v.h
	-- on a phone one unit is about half a point: enlarge what fingers have to hit
	v.k = touch and math.max(1, math.min(v.tall and 1.24 or 1.35, 0.72 * density / s)) or 1
	v.up = s / math.min(pw / 1280, ph / 720)
	for _, r in ipairs(roots) do enlarge(r) end
	return true
end

-- Input coordinates (the window stretched to 1280x720) to the plane and back.
function M.to_plane(ax, ay)
	local v = M.view
	return v.x0 + ax / 1280 * v.w, v.y0 + ay / 720 * v.h
end

function M.pick(node, x, y)
	local v = M.view
	return gui.pick_node(node, (x - v.x0) / v.w * 1280, (y - v.y0) / v.h * 720)
end

-- Centre and size of a node on the plane (no rotation involved).
function M.rect(node)
	local p, s, z = gui.get_position(node), gui.get_scale(node), gui.get_size(node)
	local x, y, w, h = p.x, p.y, z.x * s.x, z.y * s.y
	local n = gui.get_parent(node)
	while n and gui.get_parent(n) do  -- the root itself only enlarges the whole plane
		local pp, ps = gui.get_position(n), gui.get_scale(n)
		x, y, w, h = pp.x + x * ps.x, pp.y + y * ps.y, w * ps.x, h * ps.y
		n = gui.get_parent(n)
	end
	return x, y, math.abs(w), math.abs(h)
end

-- Scales group `g` so that its point (ax, ay) lands on (tx, ty); returns a mapping of rectangles.
function M.anchor(g, ax, ay, tx, ty, s)
	gui.set_position(g, vmath.vector3(tx - ax * s, ty - ay * s, 0))
	gui.set_scale(g, vmath.vector3(s, s, 1))
	return function(x0, y0, x1, y1)
		return { tx + (x0 - ax) * s, ty + (y0 - ay) * s, tx + (x1 - ax) * s, ty + (y1 - ay) * s }
	end
end

-- Where a w x h window goes and how big it is drawn: beside the adviser's card, enlarged for fingers.
-- Upright it stands above the card, `page` = { x0, x1 } of it fills the width; `low` and `high` are kept free.
function M.window_fit(w, h, page, low, high)
	local v = M.view
	if v.tall then
		local x0, x1 = page and page[1] or -w / 2 - 6, page and page[2] or w / 2 + 6
		local y0, y1 = v.y0 + M.dock_low + (low or 0), v.y1 - (high or 0)
		local s = math.min(v.w / (x1 - x0), (y1 - y0 - 12) / (h + 8), 1.9)
		return 640 - (x0 + x1) / 2 * s, (y0 + y1) / 2, s
	end
	local s = math.min((v.w - M.dock - 12) / (w + 8), (v.h - 12) / (h + 8), v.touch and v.k * 1.15 or 1)
	return (v.x0 + M.dock + v.x1) / 2, (v.y0 + v.y1) / 2, s
end

local buttons = {}      -- registered buttons in creation order
local tips = {}         -- areas with an explanation, see ui/tips.lua
local modal_stack = {}  -- groups; only the top group receives clicks while open
local hovered = nil

local function v3(x, y) return vmath.vector3(x, y, 0) end
M.v3 = v3

-- Invisible root node: drawing order follows creation order of roots, children draw after parents.
function M.layer(parent)
	local n = gui.new_box_node(v3(0, 0), v3(1, 1))
	gui.set_visible(n, false)
	if parent then
		gui.set_parent(n, parent)
	else
		roots[#roots + 1] = n
		enlarge(n)
	end
	return n
end

-- Group node at (x, y) relative to the parent; children are placed relative to it.
function M.group(parent, x, y)
	local n = gui.new_box_node(v3(x or 0, y or 0), v3(1, 1))
	gui.set_visible(n, false)
	gui.set_inherit_alpha(n, true)  -- a whole group fades with its root
	if parent then gui.set_parent(n, parent) end
	return n
end

-- o = { parent, x, y, w, h, color, image, texture, slice, pivot, alpha }
function M.box(o)
	local n = gui.new_box_node(v3(o.x or 0, o.y or 0), v3(o.w or 10, o.h or 10))
	if o.parent then gui.set_parent(n, o.parent) end
	if o.image then
		gui.set_texture(n, o.texture or "ui")
		if not pcall(gui.play_flipbook, n, o.image) then gui.play_flipbook(n, "icon_city") end  -- a mod may name what has no picture
	end
	if o.slice then gui.set_slice9(n, vmath.vector4(o.slice, o.slice, o.slice, o.slice)) end
	gui.set_color(n, o.color or theme.white)
	if o.pivot then gui.set_pivot(n, o.pivot) end
	gui.set_inherit_alpha(n, true)
	return n
end

function M.icon(parent, x, y, size, name, color)
	return M.box({ parent = parent, x = x, y = y, w = size, h = size, image = "icon_" .. name, color = color })
end

-- o = { parent, x, y, w, h, text, color, font, pivot, scale, wrap, outline, shadow }
function M.text(o)
	local n = gui.new_text_node(v3(o.x or 0, o.y or 0), o.text or "")
	if o.parent then gui.set_parent(n, o.parent) end
	local base = o.font or "main"
	node_font[n] = base
	gui.set_font(n, M.font_id(base))
	gui.set_color(n, o.color or theme.ink)
	gui.set_pivot(n, o.pivot or gui.PIVOT_W)
	local s = o.scale or 1
	gui.set_scale(n, vmath.vector3(s, s, 1))
	gui.set_size(n, v3((o.w or 200) / s, (o.h or 20) / s))
	gui.set_line_break(n, o.wrap == true)
	if o.wrap == true and CJK[l10n.lang()] then
		local wrapped = M.wrap_text(n, o.text or "", (o.w or 200) / s)
		if wrapped ~= (o.text or "") then gui.set_text(n, wrapped) end
	end
	gui.set_outline(n, o.outline or theme.clear)
	gui.set_shadow(n, o.shadow or theme.clear)
	gui.set_inherit_alpha(n, true)
	return n
end

-- Rendered text width in screen pixels (resource.get_text_metrics on Defold 1.6+).
function M.text_width(node)
	local w = 0
	if gui.get_text_metrics_from_node then
		w = gui.get_text_metrics_from_node(node).width
	else
		local font = gui.get_font_resource(gui.get_font(node))
		local m = resource.get_text_metrics(font, gui.get_text(node))
		w = m and m.width or 0
	end
	return w * gui.get_scale(node).x
end

-- Shrinks the text scale so that it fits `max_w` pixels (keeps at least min_scale).
function M.fit_text(node, max_w, base_scale, min_scale)
	base_scale = base_scale or 1
	gui.set_scale(node, vmath.vector3(base_scale, base_scale, 1))
	local w = M.text_width(node)
	if w > max_w and w > 0 then
		local s = math.max(min_scale or 0.6, base_scale * max_w / w)
		gui.set_scale(node, vmath.vector3(s, s, 1))
	end
end

function M.panel(parent, x, y, w, h, dark)
	local sh = M.box({ parent = parent, x = x + 3, y = y - 5, w = w + 18, h = h + 18, image = "shadow", slice = 22, color = theme.white })
	local p = M.box({ parent = parent, x = x, y = y, w = w, h = h, image = dark and "panel_dark" or "panel", slice = 18 })
	return p, sh
end

-- A panel whose height is known only after its content was placed: call fit(top, bottom).
function M.card(parent, x, w)
	local p, sh = M.panel(parent, x, 0, w, 10)
	return function(top, bottom)
		local h, y = top - bottom, (top + bottom) / 2
		gui.set_size(p, v3(w, h))
		gui.set_position(p, v3(x, y))
		gui.set_size(sh, v3(w + 18, h + 18))
		gui.set_position(sh, v3(x + 3, y - 5))
	end
end

-- Value bar on a panel.
function M.bar(parent, x, y, w, frac, color, h)
	h = h or 12
	M.box({ parent = parent, x = x + w / 2, y = y, w = w, h = h, image = "bar", slice = h / 2, color = theme.track })
	frac = math.max(0, math.min(1, frac))
	if frac > 0 then
		M.box({ parent = parent, x = x + w * frac / 2, y = y, w = math.max(h, w * frac), h = h, image = "bar", slice = h / 2, color = color })
	end
end

-- Golden signs of experience: none for recruits, one to three chevrons, a wreath for the elite.
function M.rank(parent, x, y, experience, scale)
	scale = scale or 1
	if experience >= 100 then return M.icon(parent, x, y, 26 * scale, "glory") end
	local n = math.min(3, math.floor(experience / 25))
	for i = 1, n do
		M.box({ parent = parent, x = x, y = y + (i - (n + 1) / 2) * 7 * scale, w = 22 * scale, h = 11 * scale, image = "chevron" })
	end
end

-- The cloth of a state in its two colours: name = "token" (60x80) or "banner" (72x108). The cut comes from
-- the people, the pattern and the second colour from the state (theme.arms). Returns the cloth node.
function M.cloth(parent, name, country, color)
	local arms, w, h = theme.arms(country), name == "banner" and 72 or 60, name == "banner" and 108 or 80
	local base = name .. "_" .. arms.cut
	local cloth = M.box({ parent = parent, x = 0, y = 0, w = w, h = h, image = base, color = color or theme.country_color(country) })
	if arms.pattern then M.box({ parent = parent, x = 0, y = 0, w = w, h = h, image = base .. "_" .. arms.pattern, color = arms.trim }) end
	M.box({ parent = parent, x = 0, y = 0, w = w, h = h, image = base .. "_rim" })
	return cloth
end

-- Standard of a country with its arms; o = { x, y, w, country }, `w` is the width of the cloth.
-- `parent` gets a group scaled to the width; returns the group and the cloth node.
function M.standard(parent, o)
	local g = M.group(parent, o.x, o.y)
	local s = (o.w or 48) / 48
	gui.set_scale(g, vmath.vector3(s, s, 1))
	local cloth = M.cloth(g, "token", o.country)
	M.box({ parent = g, x = 0, y = 7, w = 33, h = 33, image = theme.emblem(o.country), color = theme.rgb(20, 12, 8, 0.55) })
	M.box({ parent = g, x = 0, y = 8, w = 33, h = 33, image = theme.emblem(o.country), color = theme.rgb(255, 240, 206) })
	return g, cloth
end

local function apply_style(b)
	local name = b.enabled and b.style or "disabled"
	local st = theme.button[name] or theme.button.normal
	local hot = b == hovered and b.enabled
	if b.plate then
		if b.shown ~= name then
			b.shown = name
			gui.play_flipbook(b.node, "btn_" .. name)
		end
		local v = (hot or name == "active") and 1 or 0.9
		gui.set_color(b.node, vmath.vector4(v, v, v, 1))
	else
		gui.set_color(b.node, hot and (st.hot or theme.lighten(st.low, 0.16)) or st.low)
	end
	if b.label then gui.set_color(b.label, st.text) end
	if b.icon_node then gui.set_color(b.icon_node, b.enabled and theme.white or vmath.vector4(1, 1, 1, 0.45)) end
end

-- o = { parent, x, y, w, h, text, style, icon, on_click, group, scale, font, id = name for the tutorial }
function M.button(o)
	local b = { id = o.id, style = o.style or "normal", enabled = o.enabled ~= false, on_click = o.on_click, group = o.group, w = o.w, h = o.h }
	-- the framed texture needs some height; low rows use the plain rounded bar
	local low = o.h < 28 and not o.image
	b.plate = not low and not o.image
	b.node = M.box({ parent = o.parent, x = o.x, y = o.y, w = o.w, h = o.h, image = o.image or (low and "bar" or "btn_normal"), slice = low and 8 or 14 })
	local text_x = 0
	if o.icon then
		local isz = math.min(o.h - 8, 26)
		-- wide buttons keep the icon on the left (their caption may be set later)
		local left = o.w >= 110 or (o.text and o.text ~= "")
		b.icon_node = M.icon(b.node, left and (-o.w / 2 + 10 + isz / 2) or 0, 1, isz, o.icon)
		if left then text_x = isz / 2 + 4 end
	end
	b.text_x = text_x
	b.label = M.text({ parent = b.node, x = text_x, y = 1, w = o.w - 12 - math.abs(text_x) * 2, h = o.h, text = o.text or "",
		pivot = gui.PIVOT_CENTER, scale = o.scale or 1, font = o.font })
	b.base_scale = o.scale or 1
	if o.text then M.fit_text(b.label, o.w - 14 - text_x * 2, b.base_scale, 0.6) end
	apply_style(b)
	buttons[#buttons + 1] = b
	return b
end

-- A small dark button with a left or right arrow: o = { parent, x, y, w, h, id, left, enabled, on_click, group, style }
function M.arrow_button(o)
	local w, h = o.w or 30, o.h or 30
	local b = M.button({ id = o.id, parent = o.parent, x = o.x, y = o.y, w = w, h = h, text = "", style = o.style or "dark",
		enabled = o.enabled, group = o.group, on_click = o.on_click })
	local size = math.max(18, math.min(w, h) * 0.62)
	local a = M.box({ parent = b.node, x = 0, y = 0, w = size, h = size, image = "arrow",
		color = o.enabled == false and theme.with_alpha(theme.gold_soft, 0.35) or theme.gold_soft })
	if o.left then gui.set_rotation(a, vmath.vector3(0, 0, 180)) end
	b.arrow_node = a
	return b
end

-- Updates caption / style / enabled / visible of a button.
function M.set_button(b, o)
	if o.text ~= nil then
		gui.set_text(b.label, o.text)
		M.fit_text(b.label, b.w - 14 - b.text_x * 2, b.base_scale, 0.6)
	end
	if o.style ~= nil then b.style = o.style end
	if o.enabled ~= nil then b.enabled = o.enabled end
	if o.on_click ~= nil then b.on_click = o.on_click end
	if o.icon ~= nil and b.icon_node then gui.play_flipbook(b.icon_node, "icon_" .. o.icon) end
	if o.visible ~= nil then gui.set_enabled(b.node, o.visible) end
	apply_style(b)
end

local function outside(list, node)
	local keep = {}
	for _, b in ipairs(list) do
		local alive = true
		local p = b.node
		while p do
			if p == node then alive = false break end
			p = gui.get_parent(p)
		end
		if alive then keep[#keep + 1] = b end
	end
	return keep
end

-- Forgets the buttons and explanations of a subtree that stays on the screen a little longer.
function M.detach(node)
	buttons, tips = outside(buttons, node), outside(tips, node)
	if hovered then
		local found = false
		for _, b in ipairs(buttons) do
			if b == hovered then found = true end
		end
		if not found then hovered = nil end
	end
end

-- Deletes the subtree of `node` and forgets buttons that lived in it.
function M.delete(node)
	if not node then return end
	M.detach(node)
	gui.delete_node(node)
end

-- Registers an explanation for a node; `group` as for buttons.
function M.tip(node, group, build) tips[#tips + 1] = { node = node, group = group, build = build } end

-- The explanation under (x, y) that the player can reach now.
function M.tip_at(x, y)
	local top = modal_stack[#modal_stack]
	for i = #tips, 1, -1 do
		local t = tips[i]
		if t.group == top and gui.is_enabled(t.node, true) and M.pick(t.node, x, y) then return t end
	end
	return nil
end

function M.push_modal(group) modal_stack[#modal_stack + 1] = group end
function M.pop_modal(group)
	for i = #modal_stack, 1, -1 do
		if modal_stack[i] == group then table.remove(modal_stack, i) return end
	end
end
function M.modal_open() return #modal_stack > 0 end
function M.top_modal() return modal_stack[#modal_stack] end
function M.clear_modals() modal_stack = {} end

local function clickable(b)
	if not b.enabled then return false end
	if b.group == "guide" then return gui.is_enabled(b.node, true) end  -- the adviser is always at hand
	local top = modal_stack[#modal_stack]
	if top and b.group ~= top then return false end
	if not top and b.group ~= nil and b.group ~= "screen" then return false end
	return gui.is_enabled(b.node, true)
end

local FINGER = 13  -- a finger may miss a button by this much

-- The adviser's card lies over everything: true when (x, y) is on it.
function M.over_guide(x, y)
	return M.guide_node ~= nil and gui.is_enabled(M.guide_node, true) and M.pick(M.guide_node, x, y)
end

function M.find_button(x, y)
	local over = M.over_guide(x, y)
	for i = #buttons, 1, -1 do
		local b = buttons[i]
		if (not over or b.group == "guide") and clickable(b) and M.pick(b.node, x, y) then return b end
	end
	if over or not M.view.touch then return nil end
	local best, dist
	for i = #buttons, 1, -1 do
		local b = buttons[i]
		if clickable(b) then
			local bx, by, w, h = M.rect(b.node)
			local dx, dy = math.max(0, math.abs(x - bx) - w / 2), math.max(0, math.abs(y - by) - h / 2)
			local d = dx * dx + dy * dy
			if d <= FINGER * FINGER and (not dist or d < dist) then best, dist = b, d end
		end
	end
	return best
end

function M.alive(b)
	for _, x in ipairs(buttons) do
		if x == b then return true end
	end
	return false
end

-- A button the player could press now, by its id; the newest one wins.
function M.by_id(id)
	for i = #buttons, 1, -1 do
		if buttons[i].id == id and clickable(buttons[i]) then return buttons[i] end
	end
	return nil
end

function M.press(b)
	gui.cancel_animations(b.node, "scale")
	gui.set_scale(b.node, vmath.vector3(0.94, 0.94, 1))
end

function M.unpress(b)
	if not M.alive(b) then return end
	gui.animate(b.node, "scale", vmath.vector3(1, 1, 1), gui.EASING_OUTBACK, 0.18)
end

function M.hover(x, y)
	local b = M.find_button(x, y)
	if b ~= hovered then
		local old = hovered
		hovered = b
		if old and old.node then pcall(apply_style, old) end
		if b then apply_style(b) end
	end
	return b ~= nil
end

-- Fades a node in from transparent.
function M.fade_in(node, duration)
	local c = gui.get_color(node)
	gui.set_color(node, vmath.vector4(c.x, c.y, c.z, 0))
	gui.animate(node, "color.w", c.w, gui.EASING_OUTQUAD, duration or 0.2)
end

function M.pop_in(node, duration, scale)
	local s = scale or 1
	gui.set_scale(node, vmath.vector3(0.9 * s, 0.9 * s, 1))
	gui.animate(node, "scale", vmath.vector3(s, s, 1), gui.EASING_OUTBACK, duration or 0.25)
end

function M.unhover()
	local old = hovered
	hovered = nil
	if old and M.alive(old) then apply_style(old) end
end

-- Height of a text broken into lines of width `w`.
function M.text_height(node, w)
	local s = gui.get_scale(node).x
	local font = gui.get_font_resource(gui.get_font(node))
	local m = resource.get_text_metrics(font, gui.get_text(node), { width = w / s, line_break = true })
	return (m and m.height or 0) * s
end

return M
