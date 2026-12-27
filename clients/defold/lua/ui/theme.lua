-- ui/theme.lua — palette and screen layout constants of the client (presentation only).

local M = {}

local function c(r, g, b, a) return vmath.vector4(r / 255, g / 255, b / 255, a or 1) end
M.rgb = c

M.SCREEN_W, M.SCREEN_H = 1280, 720

-- Campaign map rectangle (screen coordinates, origin bottom-left): the whole screen below the top
-- bar; matches tools/art/gen_art.js MAP_W/H. Cards float over it. A layout may be larger (S.map_w/h).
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
	ghost = { text = c(243, 228, 196), low = c(255, 226, 170, 0), hot = c(255, 226, 170, 0.13) },  -- a row of text that can be pressed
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
	carthage = c(138, 58, 134),
	numidia = c(201, 116, 44),
	celtiberia = c(176, 86, 63),
	arverni = c(79, 138, 60),
	britons = c(58, 127, 160),
	suebi = c(107, 122, 58),
	dacia = c(122, 90, 168),
	scythia = c(184, 144, 46),
	achaea = c(74, 144, 200),
	pontus = c(47, 143, 122),
	egypt = c(217, 177, 58),
	seleucids = c(44, 90, 160),
	armenia = c(194, 69, 63),
	media = c(140, 106, 63),
	parthia = c(91, 74, 160),
	nabataea = c(194, 106, 132),
	-- small states
	massalia = c(63, 127, 154),
	veneti = c(90, 154, 106),
	ligures = c(138, 122, 74),
	insubres = c(143, 90, 122),
	aedui = c(160, 106, 58),
	helvetii = c(90, 111, 143),
	belgae = c(154, 138, 58),
	vascones = c(106, 138, 122),
	lusitani = c(138, 74, 90),
	boii = c(74, 122, 122),
	norici = c(122, 122, 138),
	hiberni = c(74, 138, 106),
	caledonii = c(90, 106, 154),
	venedae = c(138, 154, 106),
	gutones = c(160, 138, 90),
	lugii = c(106, 90, 122),
	bastarnae = c(154, 106, 90),
	scordisci = c(160, 90, 74),
	ardiaei = c(74, 106, 138),
	liburni = c(122, 90, 58),
	odrysians = c(74, 138, 90),
	byzantium = c(176, 138, 74),
	aetolia = c(154, 90, 58),
	bosporus = c(58, 106, 154),
	olbia = c(90, 154, 170),
	sarmatians = c(160, 122, 58),
	pergamon = c(138, 90, 154),
	bithynia = c(154, 74, 106),
	galatia = c(106, 138, 58),
	cappadocia = c(160, 114, 90),
	cyrene = c(90, 138, 74),
	colchis = c(176, 144, 58),
	iberia = c(122, 74, 74),
	albania = c(106, 122, 154),
	atropatene = c(176, 122, 74),
	bactria = c(74, 122, 160),
	dahae = c(138, 122, 58),
	gerrha = c(160, 90, 138),
	lihyan = c(106, 154, 90),
	qedar = c(192, 160, 96),
	mauri = c(138, 90, 74),
	-- states that a revolt brings to life
	rebels_league = c(150, 40, 70),
	rebels_crown = c(206, 170, 60),
	rebels_generals = c(92, 60, 48),
}
-- The signs that are drawn under another name.
M.SIGN = { ligures = "mountain", gutones = "sun", lugii = "axes", liburni = "ship", bosporus = "trident", cyrene = "silphium", gerrha = "camel", mauri = "elephant" }
M.FALLBACK = { c(178, 46, 38), c(46, 112, 150), c(118, 78, 150), c(78, 128, 58), c(206, 140, 44), c(132, 86, 52), c(70, 70, 120), c(150, 60, 110) }

-- Province in a cell of the ownership grid of a map ('.' is sea or foreign land). A letter is a province;
-- maps with more provinces than letters write the number itself (`digits` signs a cell).
function M.map_cell(pick, col, line)
	local row = pick.rows[line]
	if not row or col < 1 then return nil end
	if pick.digits then return tonumber(string.sub(row, (col - 1) * pick.digits + 1, col * pick.digits)) end
	local ch = string.byte(row, col)
	if not ch or ch == 46 then return nil end
	return ch >= 97 and ch - 70 or ch - 64
end

function M.country_color(country)
	if not country then return c(150, 150, 150) end
	return M.COUNTRY[country.key] or M.FALLBACK[((country.id or 1) - 1) % #M.FALLBACK + 1]
end

function M.emblem(country)
	local key = country and M.COUNTRY[country.key] and country.key or "other"
	return "emblem_" .. (M.SIGN[key] or key)
end

-- The arms of a state: the cut of its cloth (tools/art/banners.js), the pattern and the second colour.
local WHITE, STRAW, INK, RED, BLUE = c(240, 234, 218), c(236, 190, 84), c(44, 30, 30), c(168, 36, 30), c(38, 70, 122)
local CUT = {
	vexillum = "rome samnium etruria lucania rebels_league rebels_crown rebels_generals",
	pennon = "tarentum athens sparta thebes argos thessaly macedon epirus achaea egypt seleucids massalia byzantium aetolia bosporus olbia pergamon cyrene bactria",
	hide = "senones celtiberia arverni britons suebi veneti ligures insubres aedui helvetii belgae vascones lusitani boii norici hiberni caledonii venedae gutones lugii bastarnae scordisci galatia ardiaei liburni",
	tongue = "dacia scythia parthia sarmatians dahae odrysians",
	lobes = "pontus armenia media bithynia cappadocia colchis iberia albania atropatene",
	point = "carthage numidia nabataea gerrha lihyan qedar mauri",
}
local cut_of = {}
for cut, list in pairs(CUT) do for key in list:gmatch("%S+") do cut_of[key] = cut end end
local ARMS = {  -- the states a player can lead; the others draw theirs by name
	rome = { "border", STRAW }, samnium = { "bars", WHITE }, etruria = { "stripes", STRAW }, lucania = { "corners", WHITE }, tarentum = { "zigzag", BLUE }, senones = { "bars", STRAW },
	athens = { "border", WHITE }, sparta = { "base", INK }, thebes = { "zigzag", WHITE }, argos = { "bars", WHITE }, thessaly = { "corners", INK }, macedon = { "border", STRAW }, epirus = { "stripes", WHITE },
	carthage = { "border", STRAW }, numidia = { "bars", WHITE }, celtiberia = { "zigzag", INK }, arverni = { "corners", STRAW }, britons = { "zigzag", WHITE }, suebi = { "bars", INK },
	dacia = { "zigzag", STRAW }, scythia = { "stripes", RED }, achaea = { "stripes", WHITE }, pontus = { "corners", STRAW }, egypt = { "border", BLUE }, seleucids = { "bars", STRAW },
	armenia = { "corners", WHITE }, media = { "stripes", STRAW }, parthia = { "border", STRAW }, nabataea = { "zigzag", WHITE },
}
local PATTERNS = { "bars", "base", "border", "corners", "zigzag", "stripes" }
local known_arms = {}

function M.arms(country)
	local key = country and country.key or "other"
	local a = known_arms[key]
	if a then return a end
	local own = ARMS[key]
	local n = 7
	for i = 1, #key do n = (n * 31 + key:byte(i)) % 9973 end
	local col = M.country_color(country or {})
	local light = col.x * 0.3 + col.y * 0.59 + col.z * 0.11
	local trims = light > 0.5 and { INK, RED, BLUE } or { WHITE, STRAW, INK }
	a = { cut = cut_of[key] or "vexillum", pattern = own and own[1] or PATTERNS[n % #PATTERNS + 1], trim = own and own[2] or trims[math.floor(n / 7) % 3 + 1] }
	known_arms[key] = a
	return a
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
