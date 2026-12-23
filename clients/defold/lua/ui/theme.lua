-- ui/theme.lua — palette and screen layout constants of the client (presentation only).

local M = {}

local function c(r, g, b, a) return vmath.vector4(r / 255, g / 255, b / 255, a or 1) end
M.rgb = c

M.SCREEN_W, M.SCREEN_H = 1280, 720

-- Campaign map rectangle (screen coordinates, origin bottom-left): the whole screen below the top
-- bar; matches tools/art/gen_art.js MAP_W/H. Cards float over it.
M.MAP_X, M.MAP_Y, M.MAP_W, M.MAP_H = 0, 0, 1280, 664
M.TOP_Y, M.TOP_H = 664, 56

-- Dark wood, bronze and burgundy. `ink` is the colour of text on panels, so it is light.
M.ink = c(243, 231, 204)
M.ink_soft = c(205, 184, 148)
M.ink_faint = c(158, 137, 106)
M.cream = c(250, 242, 222)
M.gold = c(236, 190, 92)
M.gold_soft = c(255, 226, 150)
M.red = c(236, 106, 80)
M.red_dark = c(240, 134, 106)
M.green = c(124, 178, 84)
M.good = c(166, 212, 122)
M.blue = c(92, 142, 200)
M.shadow = c(0, 0, 0, 0.55)
M.overlay = c(8, 5, 3, 0.62)
M.card = c(255, 226, 170, 0.09)   -- raised rows and cards on a panel
M.track = c(255, 226, 170, 0.16)  -- empty part of a bar
M.rule = c(196, 146, 74, 0.55)    -- thin bronze lines
M.white = c(255, 255, 255)
M.clear = c(255, 255, 255, 0)

-- Every style has its own framed plate (btn_<style>); `low` is the fill of rows too low for a frame.
M.button = {
	primary = { text = c(255, 240, 214), low = c(134, 34, 28) },
	normal = { text = c(243, 228, 196), low = c(74, 52, 34) },
	active = { text = c(34, 16, 4), low = c(206, 152, 66) },
	dark = { text = c(236, 216, 178), low = c(48, 34, 24) },
	good = { text = c(244, 246, 226), low = c(66, 100, 46) },
	disabled = { text = c(146, 128, 104), low = c(44, 36, 30) },
}

-- Country colours by key; unknown keys fall back to the list by id.
M.COUNTRY = {
	rome = c(178, 46, 38),
	samnium = c(46, 112, 150),
	etruria = c(118, 78, 150),
	lucania = c(78, 128, 58),
	tarentum = c(206, 140, 44),
	senones = c(132, 86, 52),
	athens = c(52, 108, 176),
	sparta = c(178, 44, 38),
	thebes = c(66, 132, 82),
	argos = c(126, 76, 160),
	thessaly = c(204, 142, 44),
	macedon = c(30, 134, 138),
	epirus = c(132, 86, 52),
}
M.FALLBACK = { c(178, 46, 38), c(46, 112, 150), c(118, 78, 150), c(78, 128, 58), c(206, 140, 44), c(132, 86, 52), c(70, 70, 120), c(150, 60, 110) }

function M.country_color(country)
	if not country then return c(150, 150, 150) end
	return M.COUNTRY[country.key] or M.FALLBACK[((country.id or 1) - 1) % #M.FALLBACK + 1]
end

function M.emblem(country)
	return "emblem_" .. (country and M.COUNTRY[country.key] and country.key or "other")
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
