-- mods.lua — changes to the campaigns that a player adds from a file. A mod is one JSON text:
--   { "format": "imperium_mod/1", "id": "strong_rome", "version": "1", "name": "..." or { "ru": , "en": },
--     "about": the same, "scenarios": { "<campaign>": patch }, "locales": { "ru": { key: text }, "en": ... } }
-- A patch is laid over the scenario by json_tree.merge. The data editor (tools/editor) saves such files.
-- A saved game carries the mods it was begun with, so it goes on the same after they are switched off.

local tree = require("lua.json_tree")
local l10n = require("lua.l10n")

local M = {}

local APP = "imperium_v1"
local FORMAT = "imperium_mod/1"
M.MOST = 8
local BIGGEST = 400000
local PLAYABLE = { italy = true, italy_slice = true, greece = true, oikumene = true }

local index         -- { { id, version, name = { lang = text }, about = , on, campaigns = { } } ... } in the order they apply
local active = {}   -- parsed mods in force now
local texts = {}    -- their texts, to be written into a saved game
local cache = {}    -- scenarios with the mods applied
M.stamp = 0         -- changes whenever other data than before are in force

local function file(name) return sys.get_save_file(APP, name) end

local function read(name)
	local ok, t = pcall(sys.load, file(name))
	return ok and type(t) == "table" and next(t) ~= nil and t or nil
end

local function write(name, t)
	local ok, res = pcall(sys.save, file(name), t)
	return ok and res ~= false
end

function M.list()
	index = index or read("mods") or {}
	return index
end

-- A text of the mod itself: one for all languages or one for each.
local function words(v)
	if type(v) == "string" then return { en = v, ru = v } end
	local out = {}
	if tree.is_object(v) then
		for _, k in ipairs(tree.keys(v)) do
			if type(v[k]) == "string" then out[k] = v[k] end
		end
	end
	return out
end

function M.word(v)
	return v[l10n.lang()] or v.en or v.ru or ""
end

-- Reads the text of a mod; nil and the reason when it is not one.
local function parse(text)
	if #text > BIGGEST then return nil, "mod_too_big" end
	local mod, why = tree.decode(text)
	if not mod then return nil, "mod_json", why end
	if not tree.is_object(mod) or mod.format ~= FORMAT then return nil, "mod_format" end
	if type(mod.id) ~= "string" or not string.match(mod.id, "^[%w_%-]+$") or #mod.id > 40 then return nil, "mod_id" end
	if next(words(mod.name)) == nil then return nil, "mod_name" end
	local scenarios, locales = mod.scenarios, mod.locales
	if scenarios ~= nil and not tree.is_object(scenarios) or locales ~= nil and not tree.is_object(locales) then return nil, "mod_format" end
	for _, k in ipairs(scenarios and tree.keys(scenarios) or {}) do
		if not PLAYABLE[k] then return nil, "mod_campaign", k end
		if not tree.is_object(scenarios[k]) then return nil, "mod_format" end
	end
	for _, lang in ipairs(locales and tree.keys(locales) or {}) do
		if not tree.is_object(locales[lang]) then return nil, "mod_format" end
	end
	return mod
end

local function apply(name, base, mods)
	local out
	for _, mod in ipairs(mods) do
		local patch = mod.scenarios and mod.scenarios[name]
		if patch then
			out = out or tree.decode(base)
			-- the patch is read anew: merging hands parts of it over to the result
			out = tree.merge(out, tree.decode(tree.encode(patch)))
		end
	end
	return out and tree.encode(out) or base
end

-- The scenario as it is played now, as a JSON text.
function M.scenario(name)
	if not cache[name] then
		local base = sys.load_resource("/data/" .. name .. ".json")
		if not base then return nil end
		cache[name] = apply(name, base, active)
	end
	return cache[name]
end

-- Puts mods in force: the given texts (of a saved game), or those switched on in the menu.
function M.activate(given)
	local list = given
	if not list then
		list = {}
		for _, m in ipairs(M.list()) do
			local t = m.on and read("mod_" .. m.id)
			if t then list[#list + 1] = t.text end
		end
	end
	local same = #list == #texts
	for i, t in ipairs(list) do same = same and t == texts[i] end
	if same then return end
	active, texts, cache = {}, {}, {}
	M.stamp = M.stamp + 1
	local extra = {}
	for _, t in ipairs(list) do
		local mod = parse(t)
		if mod then
			active[#active + 1], texts[#texts + 1] = mod, t
			for _, lang in ipairs(mod.locales and tree.keys(mod.locales) or {}) do
				extra[lang] = extra[lang] or {}
				for _, k in ipairs(tree.keys(mod.locales[lang])) do
					local v = mod.locales[lang][k]
					if type(v) == "string" then extra[lang][k] = v end
				end
			end
		end
	end
	l10n.set_extra(extra)
	print("SMOKE:MODS active=" .. #active)
end

-- What a saved game has to remember.
function M.in_force() return #texts > 0 and texts or nil end

-- Adds a mod or puts a newer one in place of the old. `check(name, scenario text)` asks the core whether the
-- changed scenario can be played. Returns the entry, or nil, the reason and its detail.
function M.add(text, check)
	local mod, why, detail = parse(text)
	if not mod then return nil, why, detail end
	local campaigns = {}
	for _, name in ipairs(mod.scenarios and tree.keys(mod.scenarios) or {}) do
		local base = sys.load_resource("/data/" .. name .. ".json")
		local ok, err = check(name, apply(name, base, { mod }))
		if not ok then return nil, "mod_broken", tostring(err) end
		campaigns[#campaigns + 1] = name
	end
	local list, at = M.list(), nil
	for i, m in ipairs(list) do
		if m.id == mod.id then at = i end
	end
	if not at and #list >= M.MOST then return nil, "mod_many" end
	if not write("mod_" .. mod.id, { text = text }) then return nil, "mod_store" end
	local version = mod.version
	if version ~= nil and type(version) ~= "string" then version = tree.encode(version) end
	local entry = { id = mod.id, version = version, name = words(mod.name), about = words(mod.about), on = true, campaigns = campaigns }
	list[at or #list + 1] = entry
	write("mods", list)
	return entry
end

function M.switch(id)
	for _, m in ipairs(M.list()) do
		if m.id == id then m.on = not m.on end
	end
	write("mods", M.list())
end

function M.remove(id)
	local list = M.list()
	for i = #list, 1, -1 do
		if list[i].id == id then table.remove(list, i) end
	end
	write("mod_" .. id, {})
	write("mods", list)
end

-- ---------------------------------------------------------------------- the file

local waiting

-- Asks for a file. In a browser its own window opens; elsewhere the file lies beside the saves.
function M.ask()
	if not html5 then
		local f = io.open(file("mod.json"), "rb")
		if not f then return nil, file("mod.json") end
		local text = f:read("*a")
		f:close()
		return text
	end
	waiting = true
	html5.run("(function(){window.IMPERIUM_MOD='';var i=document.createElement('input');i.type='file';i.accept='.json,application/json';" ..
		"i.onchange=function(){var f=i.files&&i.files[0];if(!f)return;var r=new FileReader();r.onload=function(){window.IMPERIUM_MOD=String(r.result)};r.readAsText(f)};i.click()})()")
	return nil
end

-- The text of the file once the browser has read it.
function M.poll()
	if not waiting then return nil end
	if html5.run("window.IMPERIUM_MOD?'1':''") ~= "1" then return nil end
	waiting = nil
	local text = html5.run("window.IMPERIUM_MOD")
	html5.run("window.IMPERIUM_MOD=''")
	return text
end

function M.stop_waiting() waiting = nil end

return M
