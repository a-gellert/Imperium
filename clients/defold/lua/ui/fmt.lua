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
	local ok, res = pcall(string.format, tmpl, ...)
	return (string.gsub(ok and res or tmpl, "(%d+)([^%d{}]*){([^}]+)}", plural))
end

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

-- Uppercases the first letter (handles two-byte Cyrillic).
local UPPER = {
	["а"] = "А", ["б"] = "Б", ["в"] = "В", ["г"] = "Г", ["д"] = "Д", ["е"] = "Е", ["ж"] = "Ж", ["з"] = "З",
	["и"] = "И", ["к"] = "К", ["л"] = "Л", ["м"] = "М", ["н"] = "Н", ["о"] = "О", ["п"] = "П", ["р"] = "Р",
	["с"] = "С", ["т"] = "Т", ["у"] = "У", ["ф"] = "Ф", ["х"] = "Х", ["ц"] = "Ц", ["ч"] = "Ч", ["ш"] = "Ш",
	["э"] = "Э", ["ю"] = "Ю", ["я"] = "Я", ["й"] = "Й", ["щ"] = "Щ", ["ъ"] = "Ъ", ["ы"] = "Ы", ["ь"] = "Ь", ["ё"] = "Ё",
}

-- Capitals to hold and turns in a row for an early victory, as the core counts them.
function M.early_win(glory, capitals)
	local need = glory and glory.early_capitals or 0
	return need > 0 and need or math.ceil(2 * capitals / 3), glory and glory.early_seasons or 8
end

-- The whole string in capitals, Cyrillic included.
function M.upper(s)
	return (string.gsub(string.upper(s or ""), "[\208\209][\128-\191]", UPPER))
end

function M.capitalize(s)
	if not s or s == "" then return s end
	local b = string.byte(s, 1)
	if b >= 0xC0 then
		local first = string.sub(s, 1, 2)
		return (UPPER[first] or first) .. string.sub(s, 3)
	end
	return string.upper(string.sub(s, 1, 1)) .. string.sub(s, 2)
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
