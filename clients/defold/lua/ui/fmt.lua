-- ui/fmt.lua — localized names and number formatting for the views returned by the core.

local l10n = require("lua.l10n")
local kit = require("lua.ui.kit")

local M = {}

function M.t(key, fallback) return l10n.text(key, fallback) end

-- "2 {ход|хода|ходов}" -> "2 хода": the word that suits the number before it. Two forms are the
-- English rule (one, many), three the Russian one (1, 2-4, many).
local function plural(number, between, forms)
	local list = {}
	for w in string.gmatch(forms, "[^|]+") do list[#list + 1] = w end
	local n = math.abs(tonumber(number) or 0)
	if #list < 3 then return number .. between .. (n == 1 and list[1] or list[#list]) end
	local tens, ones = n % 100, n % 10
	local i = (ones == 1 and tens ~= 11) and 1 or ((ones >= 2 and ones <= 4 and (tens < 12 or tens > 14)) and 2 or 3)
	return number .. between .. list[i]
end

function M.f(key, fallback, ...)
	local tmpl = l10n.text(key, fallback)
	local res = l10n.subst(tmpl, ...)
	return (string.gsub(res, "(%d+)([^%d{}]*){([^}]+)}", plural))
end

function M.subst(tmpl, ...) return l10n.subst(tmpl, ...) end

-- Texts about controls: a separate one (<key>.touch) for playing with fingers.
function M.by_hand(key, fallback)
	if kit.view.touch then
		local s = l10n.text(key .. ".touch", "")
		if s ~= "" then return s end
	end
	return l10n.text(key, fallback)
end

function M.season(name) return l10n.text("ui.season." .. tostring(name), tostring(name)) end
function M.terrain(t) return l10n.text("ui.terrain." .. tostring(t), tostring(t)) end
function M.culture(c) return l10n.text("ui.culture." .. tostring(c), tostring(c)) end
-- "Winter 162 BC"; a scenario without a calendar has only the season.
function M.date(cv)
	local year, season = cv.year or 0, M.season(cv.season_name)
	if year == 0 then return season end
	return year > 0 and M.f("cl.date.bc", "%s %d BC", season, year) or M.f("cl.date.ad", "%s AD %d", season, -year)
end

function M.reason(r) return l10n.text("ui.reason." .. tostring(r), tostring(r)) end

function M.building(b)
	if not b or b == "" then return "-" end
	local s = l10n.text("ui.building." .. tostring(b), tostring(b))
	return M.capitalize(s)
end

function M.goods(g)
	if not g or g == "" then return nil end
	return M.capitalize(l10n.text("ui.goods." .. tostring(g), tostring(g)))
end

function M.unit_suffix(unit_key)
	return string.match(unit_key or "", ":(.+)$") or unit_key or ""
end

function M.unit(unit_key)
	if not unit_key or unit_key == "" then return "" end
	return l10n.text("unit." .. M.unit_suffix(unit_key), unit_key)
end

function M.country(c)
	if not c then return "?" end
	return l10n.text(c.name_key or ("country." .. tostring(c.key)), c.key or "?")
end

-- A province is called by its city when the campaign names one ("city.*"), otherwise by the land.
function M.province(p)
	if not p then return "?" end
	local city = l10n.text("city." .. tostring(p.key), "")
	return city ~= "" and city or M.region(p)
end

-- "Rome · Latium"
function M.place(p)
	local city, land = M.province(p), p and M.region(p) or "?"
	return city == land and land or city .. " · " .. land
end

function M.region(p)
	return l10n.text(p.name_key or ("province." .. tostring(p.key)), p.key or "?")
end

function M.army(a, index)
	if not a then return "?" end
	local name = a.name_key and l10n.text(a.name_key, "") or ""
	if name == "" or name == a.name_key then
		return M.f("cl.army.numbered", "Army %d", index or a.id)
	end
	return name
end

-- Uppercase forms of Latin-1/Latin Extended-A and Cyrillic letters (UTF-8 sequences).
local UPPER = {
	["\195\159"] = "SS", ["\195\160"] = "\195\128", ["\195\161"] = "\195\129", ["\195\162"] = "\195\130",
	["\195\163"] = "\195\131", ["\195\164"] = "\195\132", ["\195\165"] = "\195\133", ["\195\166"] = "\195\134",
	["\195\167"] = "\195\135", ["\195\168"] = "\195\136", ["\195\169"] = "\195\137", ["\195\170"] = "\195\138",
	["\195\171"] = "\195\139", ["\195\172"] = "\195\140", ["\195\173"] = "\195\141", ["\195\174"] = "\195\142",
	["\195\175"] = "\195\143", ["\195\176"] = "\195\144", ["\195\177"] = "\195\145", ["\195\178"] = "\195\146",
	["\195\179"] = "\195\147", ["\195\180"] = "\195\148", ["\195\181"] = "\195\149", ["\195\182"] = "\195\150",
	["\195\184"] = "\195\152", ["\195\185"] = "\195\153", ["\195\186"] = "\195\154", ["\195\187"] = "\195\155",
	["\195\188"] = "\195\156", ["\195\189"] = "\195\157", ["\195\190"] = "\195\158", ["\195\191"] = "\197\184",
	["\196\129"] = "\196\128", ["\196\131"] = "\196\130", ["\196\133"] = "\196\132", ["\196\135"] = "\196\134",
	["\196\137"] = "\196\136", ["\196\139"] = "\196\138", ["\196\141"] = "\196\140", ["\196\143"] = "\196\142",
	["\196\145"] = "\196\144", ["\196\147"] = "\196\146", ["\196\149"] = "\196\148", ["\196\151"] = "\196\150",
	["\196\153"] = "\196\152", ["\196\155"] = "\196\154", ["\196\157"] = "\196\156", ["\196\159"] = "\196\158",
	["\196\161"] = "\196\160", ["\196\163"] = "\196\162", ["\196\165"] = "\196\164", ["\196\167"] = "\196\166",
	["\196\169"] = "\196\168", ["\196\171"] = "\196\170", ["\196\173"] = "\196\172", ["\196\175"] = "\196\174",
	["\196\177"] = "I", ["\196\179"] = "\196\178", ["\196\181"] = "\196\180", ["\196\183"] = "\196\182",
	["\196\186"] = "\196\185", ["\196\188"] = "\196\187", ["\196\190"] = "\196\189", ["\197\128"] = "\196\191",
	["\197\130"] = "\197\129", ["\197\132"] = "\197\131", ["\197\134"] = "\197\133", ["\197\136"] = "\197\135",
	["\197\139"] = "\197\138", ["\197\141"] = "\197\140", ["\197\143"] = "\197\142", ["\197\145"] = "\197\144",
	["\197\147"] = "\197\146", ["\197\149"] = "\197\148", ["\197\151"] = "\197\150", ["\197\153"] = "\197\152",
	["\197\155"] = "\197\154", ["\197\157"] = "\197\156", ["\197\159"] = "\197\158", ["\197\161"] = "\197\160",
	["\197\163"] = "\197\162", ["\197\165"] = "\197\164", ["\197\167"] = "\197\166", ["\197\169"] = "\197\168",
	["\197\171"] = "\197\170", ["\197\173"] = "\197\172", ["\197\175"] = "\197\174", ["\197\177"] = "\197\176",
	["\197\179"] = "\197\178", ["\197\181"] = "\197\180", ["\197\183"] = "\197\182", ["\197\186"] = "\197\185",
	["\197\188"] = "\197\187", ["\197\190"] = "\197\189", ["\197\191"] = "S", ["\208\176"] = "\208\144",
	["\208\177"] = "\208\145", ["\208\178"] = "\208\146", ["\208\179"] = "\208\147", ["\208\180"] = "\208\148",
	["\208\181"] = "\208\149", ["\208\182"] = "\208\150", ["\208\183"] = "\208\151", ["\208\184"] = "\208\152",
	["\208\185"] = "\208\153", ["\208\186"] = "\208\154", ["\208\187"] = "\208\155", ["\208\188"] = "\208\156",
	["\208\189"] = "\208\157", ["\208\190"] = "\208\158", ["\208\191"] = "\208\159", ["\209\128"] = "\208\160",
	["\209\129"] = "\208\161", ["\209\130"] = "\208\162", ["\209\131"] = "\208\163", ["\209\132"] = "\208\164",
	["\209\133"] = "\208\165", ["\209\134"] = "\208\166", ["\209\135"] = "\208\167", ["\209\136"] = "\208\168",
	["\209\137"] = "\208\169", ["\209\138"] = "\208\170", ["\209\139"] = "\208\171", ["\209\140"] = "\208\172",
	["\209\141"] = "\208\173", ["\209\142"] = "\208\174", ["\209\143"] = "\208\175", ["\209\144"] = "\208\128",
	["\209\145"] = "\208\129", ["\209\146"] = "\208\130", ["\209\147"] = "\208\131", ["\209\148"] = "\208\132",
	["\209\149"] = "\208\133", ["\209\150"] = "\208\134", ["\209\151"] = "\208\135", ["\209\152"] = "\208\136",
	["\209\153"] = "\208\137", ["\209\154"] = "\208\138", ["\209\155"] = "\208\139", ["\209\156"] = "\208\140",
	["\209\157"] = "\208\141", ["\209\158"] = "\208\142", ["\209\159"] = "\208\143",
}

-- Uppercases a whole string, Latin accents and Cyrillic included.
function M.upper(s)
	s = string.upper(s or "")
	return (string.gsub(s, "[\192-\244][\128-\191]*", function(ch) return UPPER[ch] or ch end))
end

-- Uppercases the first UTF-8 letter.
function M.capitalize(s)
	if not s or s == "" then return s end
	local b = string.byte(s, 1)
	if b >= 0x80 then
		local first = string.match(s, "^[\192-\244][\128-\191]*") or s
		return (UPPER[first] or string.upper(first)) .. string.sub(s, 1 + #first)
	end
	return string.upper(string.sub(s, 1, 1)) .. string.sub(s, 2)
end

-- Capitals to hold and turns in a row for an early victory, as the core counts them.
function M.early_win(glory, capitals)
	local need = glory and glory.early_capitals or 0
	return need > 0 and need or math.ceil(2 * capitals / 3), glory and glory.early_seasons or 8
end

-- 12345 -> "12 345"; milli values are converted by the caller.
function M.int(n)
	n = math.floor((n or 0) + 0.5)
	local neg = n < 0
	local s = tostring(math.abs(n))
	local out = s:reverse():gsub("(%d%d%d)", "%1 "):reverse()
	out = out:gsub("^ ", "")
	return (neg and "-" or "") .. out
end

function M.milli(v)
	v = (v or 0) / 1000
	if math.abs(v - math.floor(v)) < 0.05 then return M.int(v) end
	return string.format("%.1f", v)
end

function M.signed(n)
	n = math.floor((n or 0) + 0.5)
	if n > 0 then return "+" .. M.int(n) end
	return M.int(n)
end

function M.men_short(men)
	men = men or 0
	if men >= 10000 then return string.format("%dk", math.floor(men / 1000)) end
	if men >= 1000 then return string.format("%.1fk", men / 1000) end
	return tostring(men)
end

-- Localized error from a gateway error string "CODE: key (field) detail".
function M.error_text(err)
	local s = tostring(err or "")
	local key = string.match(s, "^[%w_]+: ([%w_]+)")
	if key then
		local txt = l10n.text("cl.err." .. key, "")
		if txt ~= "" then return txt end
		return M.f("cl.err.generic", "Not possible: %s", key)
	end
	return s
end

return M
