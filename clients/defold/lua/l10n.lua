-- l10n.lua — client localization loaded from the package locale JSONs bundled
-- under /data/locales/<lang>.json (copied from content/base/locales by staging).
-- Falls back to English, then to the key itself. A key "<key>@<scenario>" replaces <key> while that
-- scenario is open (set_scope): the Greeks pray to Zeus, not to Jupiter. Pure Lua 5.1, UTF-8 aware truncation.

local M = {}

local LOCALES = { "en", "ru", "es", "pt", "de", "fr", "it", "ja", "ko", "zh" }
local tables = {}
local available = {}
local current = "en"
local scoped = {}  -- by language: texts of the open scenario
local extra = {}   -- by language: texts of mods, they come before the package ones
local open_scope

local function skip_ws(s, i)
	local _, j = string.find(s, "^[ \t\r\n]*", i)
	return (j or i - 1) + 1
end

local function parse_string(s, i)
	-- s:sub(i, i) == '"'
	i = i + 1
	local out = {}
	while i <= #s do
		local c = string.sub(s, i, i)
		if c == '"' then
			return table.concat(out), i + 1
		elseif c == "\\" then
			local n = string.sub(s, i + 1, i + 1)
			if n == '"' or n == "\\" or n == "/" then
				out[#out + 1] = n
				i = i + 2
			elseif n == "b" then
				out[#out + 1] = "\b"
				i = i + 2
			elseif n == "f" then
				out[#out + 1] = "\f"
				i = i + 2
			elseif n == "n" then
				out[#out + 1] = "\n"
				i = i + 2
			elseif n == "r" then
				out[#out + 1] = "\r"
				i = i + 2
			elseif n == "t" then
				out[#out + 1] = "\t"
				i = i + 2
			elseif n == "u" then
				local cp = tonumber(string.sub(s, i + 2, i + 5), 16)
				if not cp then return nil, i end
				if cp >= 0xD800 and cp <= 0xDBFF and string.sub(s, i + 6, i + 7) == "\\u" then
					local lo = tonumber(string.sub(s, i + 8, i + 11), 16) or 0
					if lo >= 0xDC00 and lo <= 0xDFFF then
						cp = 0x10000 + (cp - 0xD800) * 0x400 + (lo - 0xDC00)
						i = i + 6
					end
				end
				if cp < 0x80 then
					out[#out + 1] = string.char(cp)
				elseif cp < 0x800 then
					out[#out + 1] = string.char(0xC0 + math.floor(cp / 0x40), 0x80 + (cp % 0x40))
				elseif cp < 0x10000 then
					out[#out + 1] = string.char(0xE0 + math.floor(cp / 0x1000),
						0x80 + (math.floor(cp / 0x40) % 0x40), 0x80 + (cp % 0x40))
				else
					out[#out + 1] = string.char(0xF0 + math.floor(cp / 0x40000),
						0x80 + (math.floor(cp / 0x1000) % 0x40), 0x80 + (math.floor(cp / 0x40) % 0x40),
						0x80 + (cp % 0x40))
				end
				i = i + 6
			else
				return nil, i
			end
		else
			out[#out + 1] = c
			i = i + 1
		end
	end
	return nil, i
end

local function decode_json(s)
	local i = skip_ws(s, 1)
	local function fail() error("json parse error") end
	local parse_value
	local function parse_string_value()
		if string.sub(s, i, i) ~= '"' then fail() end
		local v, ni = parse_string(s, i)
		if not v then fail() end
		i = ni
		return v
	end
	local function parse_object()
		local obj = {}
		i = skip_ws(s, i + 1)
		if string.sub(s, i, i) == "}" then
			i = i + 1
			return obj
		end
		while true do
			local k = parse_string_value()
			i = skip_ws(s, i)
			if string.sub(s, i, i) ~= ":" then fail() end
			i = skip_ws(s, i + 1)
			obj[k] = parse_value()
			i = skip_ws(s, i)
			local c = string.sub(s, i, i)
			if c == "," then
				i = skip_ws(s, i + 1)
			elseif c == "}" then
				i = i + 1
				return obj
			else
				fail()
			end
		end
	end
	parse_value = function()
		local c = string.sub(s, i, i)
		if c == '"' then
			return parse_string_value()
		elseif c == "{" then
			return parse_object()
		elseif c == "[" then
			local arr = {}
			i = skip_ws(s, i + 1)
			if string.sub(s, i, i) == "]" then
				i = i + 1
				return arr
			end
			while true do
				arr[#arr + 1] = parse_value()
				i = skip_ws(s, i)
				local ch = string.sub(s, i, i)
				if ch == "," then
					i = skip_ws(s, i + 1)
				elseif ch == "]" then
					i = i + 1
					return arr
				else
					fail()
				end
			end
		elseif string.sub(s, i, i + 3) == "true" then
			i = i + 4
			return true
		elseif string.sub(s, i, i + 4) == "false" then
			i = i + 5
			return false
		elseif string.sub(s, i, i + 3) == "null" then
			i = i + 4
			return nil
		else
			local num = string.match(s, "^-?%d+%.?%d*[eE]?[+-]?%d*", i)
			if not num or num == "" then fail() end
			i = i + #num
			return tonumber(num)
		end
	end
	local ok, result = pcall(parse_value)
	if not ok or type(result) ~= "table" then return nil end
	return result
end

function M.load_resource(path, lang)
	local data = (sys and sys.load_resource) and sys.load_resource(path) or nil
	if not data then return false end
	local parsed = decode_json(data)
	if type(parsed) ~= "table" then return false end
	for k, v in pairs(parsed) do
		if type(k) == "string" and type(v) == "string" then
			tables[lang] = tables[lang] or {}
			tables[lang][k] = v
		end
	end
	available[lang] = true
	return true
end

function M.init(default_lang)
	tables = {}
	available = {}
	for _, lang in ipairs(LOCALES) do
		M.load_resource("/data/locales/" .. lang .. ".json", lang)
		-- client interface texts (screens, buttons, errors) live next to the package texts
		M.load_resource("/data/locales/client_" .. lang .. ".json", lang)
		M.load_resource("/data/locales/politics_" .. lang .. ".json", lang)
	end
	default_lang = M.normalize(default_lang)
	if default_lang ~= "" and available[default_lang] then
		current = default_lang
	else
		current = available.en and "en" or "en"
	end
end

function M.set_lang(lang)
	lang = M.normalize(lang)
	if available[lang] then current = lang end
end

function M.set_scope(scope)
	scoped, open_scope = {}, scope
	for lang, t in pairs(tables) do
		local own = {}
		for _, from in ipairs({ t, extra[lang] or {} }) do
			for k, v in pairs(from) do
				local base, name = string.match(k, "^(.-)@(.+)$")
				if name and name == scope then own[base] = v end
			end
		end
		scoped[lang] = own
	end
end

function M.set_extra(by_lang)
	extra = by_lang or {}
	M.set_scope(open_scope)
end

function M.lang() return current end

function M.available(lang) return available[lang] == true end

function M.toggle()
	local idx = 1
	for i, lang in ipairs(LOCALES) do
		if lang == current then idx = i end
	end
	for step = 1, #LOCALES do
		local next_lang = LOCALES[((idx - 1 + step) % #LOCALES) + 1]
		if available[next_lang] then
			current = next_lang
			return current
		end
	end
	return current
end

function M.text(key, fallback)
	local own = scoped[current]
	if own and own[key] then return own[key] end
	if extra[current] and extra[current][key] then return extra[current][key] end
	local t = tables[current]
	if t and t[key] ~= nil then return t[key] end
	if extra.en and extra.en[key] then return extra.en[key] end
	local en = tables.en
	if en and en[key] ~= nil then return en[key] end
	if fallback ~= nil then return fallback end
	return key
end

-- Formats a template with either plain (%s, %d) or indexed (%1$s, %2$d) specifiers. Indexed
-- specifiers let a translation put the arguments in its own word order.
function M.subst(tmpl, ...)
	local args = { ... }
	local out, i, next_arg = {}, 1, 0
	while i <= #tmpl do
		local p = string.find(tmpl, "%", i, true)
		if not p then out[#out + 1] = string.sub(tmpl, i) break end
		if p > i then out[#out + 1] = string.sub(tmpl, i, p - 1) end
		if string.sub(tmpl, p + 1, p + 1) == "%" then
			out[#out + 1] = "%"
			i = p + 2
		else
			local idx, spec, e = string.match(tmpl, "^%%(%d+)%$([+%-]?[%d%.]*[ds])()", p)
			if idx then
				local v = args[tonumber(idx)]
				if v ~= nil then
					local ok, s = pcall(string.format, "%" .. spec, v)
					out[#out + 1] = ok and s or tostring(v)
				end
				i = e
			else
				local sp, e2 = string.match(tmpl, "^%%([+%-]?[%d%.]*[ds])()", p)
				if sp then
					next_arg = next_arg + 1
					local v = args[next_arg]
					if v ~= nil then
						local ok, s = pcall(string.format, "%" .. sp, v)
						out[#out + 1] = ok and s or tostring(v)
					end
					i = e2
				else
					out[#out + 1] = "%"
					i = p + 1
				end
			end
		end
	end
	return table.concat(out)
end

function M.format(key, ...)
	return M.subst(M.text(key), ...)
end

-- "zh-CN", "pt_BR", "es-419" -> the base language code used by the locale files.
function M.normalize(lang)
	local s = string.lower(tostring(lang or ""))
	s = string.match(s, "^([a-z]+)") or ""
	return s
end

-- Truncates to max_chars UTF-8 code points; appends '.' when shortened.
function M.truncate(s, max_chars)
	if not s or max_chars <= 0 then return "" end
	local out = {}
	local count = 0
	local i = 1
	while i <= #s do
		local b = string.byte(s, i)
		local len = 1
		if b >= 240 then
			len = 4
		elseif b >= 224 then
			len = 3
		elseif b >= 192 then
			len = 2
		end
		if count >= max_chars then
			if #out >= max_chars then table.remove(out) end
			out[#out + 1] = "."
			return table.concat(out)
		end
		out[#out + 1] = string.sub(s, i, i + len - 1)
		count = count + 1
		i = i + len
	end
	return table.concat(out)
end

return M
