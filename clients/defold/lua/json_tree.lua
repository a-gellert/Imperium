-- json_tree.lua — JSON that can be read, changed and written again: keeps the order of the fields, tells
-- an empty list from an empty object and keeps nulls. Pure Lua 5.1; used for mods (lua/mods.lua).

local M = {}

M.null = setmetatable({}, { __tostring = function() return "null" end })
local LIST = {}  -- metatable of lists; an object has one of its own with the order of its fields

function M.is_list(t) return getmetatable(t) == LIST end
function M.is_object(t) return type(t) == "table" and t ~= M.null and getmetatable(t) ~= LIST end
function M.list() return setmetatable({}, LIST) end
function M.object() return setmetatable({}, { order = {} }) end

function M.set(obj, key, value)
	local order = getmetatable(obj).order
	if obj[key] == nil and value ~= nil then
		order[#order + 1] = key
	elseif value == nil and obj[key] ~= nil then
		for i, k in ipairs(order) do
			if k == key then table.remove(order, i) break end
		end
	end
	obj[key] = value
end

function M.keys(obj) return getmetatable(obj).order end

local ESC = { b = "\b", f = "\f", n = "\n", r = "\r", t = "\t", ['"'] = '"', ["\\"] = "\\", ["/"] = "/" }

local function utf8(cp)
	if cp < 0x80 then return string.char(cp) end
	if cp < 0x800 then return string.char(0xC0 + math.floor(cp / 0x40), 0x80 + cp % 0x40) end
	if cp < 0x10000 then return string.char(0xE0 + math.floor(cp / 0x1000), 0x80 + math.floor(cp / 0x40) % 0x40, 0x80 + cp % 0x40) end
	return string.char(0xF0 + math.floor(cp / 0x40000), 0x80 + math.floor(cp / 0x1000) % 0x40, 0x80 + math.floor(cp / 0x40) % 0x40, 0x80 + cp % 0x40)
end

-- Returns the value, or nil and what is wrong with the text.
function M.decode(s)
	local i, depth = 1, 0
	local function fail(what) error({ json = string.format("%s (%d)", what, i) }, 0) end
	local function skip() i = string.find(s, "[^ \t\r\n]", i) or #s + 1 end
	local function text()
		local out, from = {}, i + 1
		while true do
			local at = string.find(s, '["\\]', from)
			if not at then fail("unclosed string") end
			out[#out + 1] = string.sub(s, from, at - 1)
			if string.byte(s, at) == 34 then
				i = at + 1
				return table.concat(out)
			end
			local c = string.sub(s, at + 1, at + 1)
			if c == "u" then
				local cp = tonumber(string.sub(s, at + 2, at + 5), 16) or fail("bad escape")
				from = at + 6
				if cp >= 0xD800 and cp < 0xDC00 and string.sub(s, from, from + 1) == "\\u" then
					local low = tonumber(string.sub(s, from + 2, from + 5), 16) or fail("bad escape")
					cp = 0x10000 + (cp - 0xD800) * 0x400 + low % 0x400
					from = from + 6
				end
				out[#out + 1] = utf8(cp)
			else
				out[#out + 1] = ESC[c] or fail("bad escape")
				from = at + 2
			end
		end
	end
	local value
	local function inside(close, one)
		i = i + 1
		depth = depth + 1
		if depth > 60 then fail("too deep") end
		skip()
		if string.sub(s, i, i) ~= close then
			while true do
				one()
				skip()
				local c = string.sub(s, i, i)
				if c == close then break end
				if c ~= "," then fail("expected , or " .. close) end
				i = i + 1
				skip()
			end
		end
		i = i + 1
		depth = depth - 1
	end
	value = function()
		skip()
		local c = string.sub(s, i, i)
		if c == "{" then
			local obj = M.object()
			inside("}", function()
				if string.sub(s, i, i) ~= '"' then fail("expected a name") end
				local k = text()
				skip()
				if string.sub(s, i, i) ~= ":" then fail("expected :") end
				i = i + 1
				M.set(obj, k, value())
			end)
			return obj
		elseif c == "[" then
			local list = M.list()
			inside("]", function() list[#list + 1] = value() end)
			return list
		elseif c == '"' then
			return text()
		end
		for word, v in pairs({ ["true"] = true, ["false"] = false, ["null"] = M.null }) do
			if string.sub(s, i, i + #word - 1) == word then
				i = i + #word
				return v
			end
		end
		local num = string.match(s, "^-?%d+%.?%d*[eE]?[+-]?%d*", i)
		if not num or not tonumber(num) then fail("unexpected text") end
		i = i + #num
		return tonumber(num)
	end
	local ok, res = pcall(function()
		if string.sub(s, 1, 3) == "\239\187\191" then i = 4 end
		local v = value()
		skip()
		if i <= #s then fail("text after the end") end
		return v
	end)
	if ok then return res end
	return nil, type(res) == "table" and res.json or tostring(res)
end

local function quote(s)
	return '"' .. string.gsub(s, '[%c"\\]', function(c)
		return c == '"' and '\\"' or c == "\\" and "\\\\" or string.format("\\u%04x", string.byte(c))
	end) .. '"'
end

function M.encode(v)
	local out = {}
	local function put(x)
		if x == M.null then out[#out + 1] = "null"
		elseif type(x) == "table" then
			local list = M.is_list(x)
			out[#out + 1] = list and "[" or "{"
			for n, k in ipairs(list and x or M.keys(x)) do
				if n > 1 then out[#out + 1] = "," end
				if list then put(k) else
					out[#out + 1] = quote(k) .. ":"
					put(x[k])
				end
			end
			out[#out + 1] = list and "]" or "}"
		elseif type(x) == "string" then out[#out + 1] = quote(x)
		elseif type(x) == "number" then out[#out + 1] = x == math.floor(x) and math.abs(x) < 1e15 and string.format("%.0f", x) or string.format("%.14g", x)
		else out[#out + 1] = tostring(x) end
	end
	put(v)
	return table.concat(out)
end

-- A list whose members all have a name ("key") is changed member by member; any other is replaced.
local function by_key(list)
	local at = {}
	for i, x in ipairs(list) do
		if not M.is_object(x) or type(x.key) ~= "string" or at[x.key] then return nil end
		at[x.key] = i
	end
	return at
end

-- Lays `patch` over `base` and returns the result (`base` itself is changed). In an object null deletes a
-- field; in a list of named members { "key": ..., "$remove": true } takes a member out, a new name is added.
-- The data editor writes such patches: makePatch and applyPatch in tools/editor/editor.html do the same.
function M.merge(base, patch)
	if M.is_object(base) and M.is_object(patch) then
		for _, k in ipairs(M.keys(patch)) do
			local v = patch[k]
			if v == M.null then M.set(base, k, nil) else M.set(base, k, M.merge(base[k], v)) end
		end
		return base
	end
	if type(base) == "table" and type(patch) == "table" and M.is_list(base) and M.is_list(patch) and #patch > 0 then
		local at = by_key(patch) and by_key(base)
		if at then
			local gone = {}
			for _, x in ipairs(patch) do
				local i = at[x.key]
				if x["$remove"] == true then
					if i then gone[i] = true end
				elseif i then base[i] = M.merge(base[i], x)
				else base[#base + 1] = x end
			end
			local out = M.list()
			for i, x in ipairs(base) do
				if not gone[i] then out[#out + 1] = x end
			end
			return out
		end
	end
	return patch
end

return M
