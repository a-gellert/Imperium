-- ui/theme.lua — palette and screen layout constants of the client (presentation only).

local M = {}

local function c(r, g, b, a) return vmath.vector4(r / 255, g / 255, b / 255, a or 1) end
M.rgb = c

M.SCREEN_W, M.SCREEN_H = 1280, 720

-- Campaign map rectangle (screen coordinates, origin bottom-left) — matches tools/art/gen_art.js MAP_W/H.
M.MAP_X, M.MAP_Y, M.MAP_W, M.MAP_H = 8, 8, 880, 648
-- Right panel and top bar.
M.PANEL_X, M.PANEL_Y, M.PANEL_W, M.PANEL_H = 896, 8, 376, 648
M.TOP_Y, M.TOP_H = 664, 56

M.ink = c(46, 32, 20)
M.ink_soft = c(96, 76, 54)
M.ink_faint = c(140, 120, 96)
M.cream = c(250, 242, 222)
M.gold = c(236, 190, 92)
M.gold_soft = c(255, 226, 150)
M.red = c(176, 52, 38)
M.red_dark = c(132, 34, 24)
M.green = c(86, 140, 62)
M.blue = c(60, 104, 160)
M.shadow = c(0, 0, 0, 0.55)
M.overlay = c(16, 10, 6, 0.62)
M.white = c(255, 255, 255)
M.clear = c(255, 255, 255, 0)

M.button = {
	primary = { fill = c(170, 46, 32), text = c(255, 244, 226) },
	normal = { fill = c(236, 220, 186), text = c(52, 36, 22) },
	active = { fill = c(242, 196, 98), text = c(52, 36, 22) },
	dark = { fill = c(92, 70, 50), text = c(250, 236, 206) },
	good = { fill = c(92, 140, 70), text = c(250, 246, 232) },
	disabled = { fill = c(196, 186, 166), text = c(130, 118, 100) },
}

-- Country colours by key; unknown keys fall back to the list by id.
M.COUNTRY = {
	rome = c(178, 46, 38),
	samnium = c(46, 112, 150),
	etruria = c(118, 78, 150),
	lucania = c(78, 128, 58),
	tarentum = c(206, 140, 44),
	senones = c(132, 86, 52),
}
M.FALLBACK = { c(178, 46, 38), c(46, 112, 150), c(118, 78, 150), c(78, 128, 58), c(206, 140, 44), c(132, 86, 52), c(70, 70, 120), c(150, 60, 110) }

function M.country_color(country)
	if not country then return c(150, 150, 150) end
	return M.COUNTRY[country.key] or M.FALLBACK[((country.id or 1) - 1) % #M.FALLBACK + 1]
end

function M.with_alpha(color, a)
	return vmath.vector4(color.x, color.y, color.z, a)
end

function M.lighten(color, t)
	return vmath.vector4(color.x + (1 - color.x) * t, color.y + (1 - color.y) * t, color.z + (1 - color.z) * t, color.w)
end

function M.darken(color, t)
	return vmath.vector4(color.x * (1 - t), color.y * (1 - t), color.z * (1 - t), color.w)
end

return M
