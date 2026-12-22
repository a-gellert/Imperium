-- ui/kit.lua — small GUI toolkit over Defold gui.* for the client screens:
-- layer roots, textured boxes, labels, icons, buttons with hover/press feedback,
-- a modal stack for input focus and tiny tween helpers. No game rules here.

local theme = require("lua.ui.theme")

local M = {}

local buttons = {}      -- registered buttons in creation order
local modal_stack = {}  -- groups; only the top group receives clicks while open
local hovered = nil

local function v3(x, y) return vmath.vector3(x, y, 0) end
M.v3 = v3

-- Invisible root node: drawing order follows creation order of roots, children draw after parents.
function M.layer(parent)
	local n = gui.new_box_node(v3(0, 0), v3(1, 1))
	gui.set_visible(n, false)
	if parent then gui.set_parent(n, parent) end
	return n
end

-- Group node at (x, y) relative to the parent; children are placed relative to it.
function M.group(parent, x, y)
	local n = gui.new_box_node(v3(x or 0, y or 0), v3(1, 1))
	gui.set_visible(n, false)
	if parent then gui.set_parent(n, parent) end
	return n
end

-- o = { parent, x, y, w, h, color, image, texture, slice, pivot, alpha }
function M.box(o)
	local n = gui.new_box_node(v3(o.x or 0, o.y or 0), v3(o.w or 10, o.h or 10))
	if o.parent then gui.set_parent(n, o.parent) end
	if o.image then
		gui.set_texture(n, o.texture or "ui")
		gui.play_flipbook(n, o.image)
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
	gui.set_font(n, o.font or "main")
	gui.set_color(n, o.color or theme.ink)
	gui.set_pivot(n, o.pivot or gui.PIVOT_W)
	local s = o.scale or 1
	gui.set_scale(n, vmath.vector3(s, s, 1))
	gui.set_size(n, v3((o.w or 200) / s, (o.h or 20) / s))
	gui.set_line_break(n, o.wrap == true)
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

-- Standard of a country: tinted cloth in a bronze frame with the emblem; o = { x, y, w, country }.
-- `parent` gets a group scaled to the width; returns the group and the cloth node.
function M.standard(parent, o)
	local g = M.group(parent, o.x, o.y)
	local s = (o.w or 48) / 48
	gui.set_scale(g, vmath.vector3(s, s, 1))
	local cloth = M.box({ parent = g, x = 0, y = 0, w = 48, h = 60, image = "token", color = theme.country_color(o.country) })
	M.box({ parent = g, x = 0, y = 0, w = 48, h = 60, image = "token_rim" })
	M.box({ parent = g, x = 0, y = 9, w = 34, h = 34, image = theme.emblem(o.country), color = theme.rgb(255, 238, 200) })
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
		gui.set_color(b.node, hot and theme.lighten(st.low, 0.16) or st.low)
	end
	if b.label then gui.set_color(b.label, st.text) end
	if b.icon_node then gui.set_color(b.icon_node, b.enabled and theme.white or vmath.vector4(1, 1, 1, 0.45)) end
end

-- o = { parent, x, y, w, h, text, style, icon, on_click, group, scale, font }
function M.button(o)
	local b = { style = o.style or "normal", enabled = o.enabled ~= false, on_click = o.on_click, group = o.group, w = o.w, h = o.h }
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

-- Deletes the subtree of `node` and forgets buttons that lived in it.
function M.delete(node)
	if not node then return end
	local keep = {}
	for _, b in ipairs(buttons) do
		local alive = true
		local p = b.node
		while p do
			if p == node then alive = false break end
			p = gui.get_parent(p)
		end
		if alive then keep[#keep + 1] = b end
	end
	buttons = keep
	if hovered then
		local found = false
		for _, b in ipairs(keep) do
			if b == hovered then found = true end
		end
		if not found then hovered = nil end
	end
	gui.delete_node(node)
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
	local top = modal_stack[#modal_stack]
	if top and b.group ~= top then return false end
	if not top and b.group ~= nil and b.group ~= "screen" then return false end
	return gui.is_enabled(b.node, true)
end

function M.find_button(x, y)
	for i = #buttons, 1, -1 do
		local b = buttons[i]
		if clickable(b) and gui.pick_node(b.node, x, y) then return b end
	end
	return nil
end

-- Returns true when a button consumed the click.
function M.click(x, y)
	local b = M.find_button(x, y)
	if not b then return false end
	gui.cancel_animations(b.node, "scale")
	gui.set_scale(b.node, vmath.vector3(0.94, 0.94, 1))
	gui.animate(b.node, "scale", vmath.vector3(1, 1, 1), gui.EASING_OUTBACK, 0.18)
	if b.on_click then b.on_click(b) end
	return true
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

function M.pop_in(node, duration)
	gui.set_scale(node, vmath.vector3(0.9, 0.9, 1))
	gui.animate(node, "scale", vmath.vector3(1, 1, 1), gui.EASING_OUTBACK, duration or 0.25)
end

return M
