-- saves.lua — where games are kept: the autosave ("auto", written after every turn and on the way to
-- the menu) and numbered slots the player fills himself. A small index with what the lists show lies
-- in a file of its own, so that drawing a list never reads the big snapshots.

local M = {}

local APP = "imperium_v1"
M.SLOTS = 8
M.AUTO = "auto"

local function path(id)
	-- the autosave keeps the name it had before there were slots
	return sys.get_save_file(APP, id == M.AUTO and "campaign" or id)
end

local function read(file)
	local ok, t = pcall(sys.load, file)
	return ok and type(t) == "table" and next(t) ~= nil and t or nil
end

local function write(file, t)
	local ok, res = pcall(sys.save, file, t)
	return ok and res ~= false
end

local function to_hex(s)
	return (string.gsub(s, ".", function(c) return string.format("%02x", string.byte(c)) end))
end

local function from_hex(h)
	return (string.gsub(h, "%x%x", function(x) return string.char(tonumber(x, 16)) end))
end

local index

-- Games of campaigns that are no longer in the menu cannot be opened: their slots count as empty.
local function known(scenario)
	for _, e in ipairs(require("lua.campaigns")) do
		if e.scenario == scenario then return true end
	end
	return false
end

local function load_index()
	if index then return index end
	index = read(sys.get_save_file(APP, "slots")) or {}
	if not index[M.AUTO] then
		local old = read(path(M.AUTO))  -- written before the index existed
		if old and old.blob and old.scenario then
			index[M.AUTO] = { scenario = old.scenario, season = old.season, finished = old.finished }
		end
	end
	for id, meta in pairs(index) do
		if not known(meta.scenario) then index[id] = nil end
	end
	return index
end

function M.slot(i) return "slot" .. i end

-- What is known of a saved game: { scenario, country, difficulty, season, total, time, finished } or nil.
function M.info(id) return load_index()[id] end

function M.any()
	return next(load_index()) ~= nil
end

-- The slot "Continue" goes on with: the newest game that is not over yet.
function M.latest()
	local best
	for id, meta in pairs(load_index()) do
		if not meta.finished then
			local a, b = meta.time or 0, best and index[best].time or 0
			if not best or a > b or (a == b and id == M.AUTO) then best = id end
		end
	end
	return best
end

function M.store(id, meta, data)
	data.blob = to_hex(data.blob)
	local ok = write(path(id), data)
	print(string.format("SMOKE:SAVE ok=%s slot=%s bytes=%d", tostring(ok), id, #data.blob))
	if not ok then return false end
	load_index()[id] = meta
	return write(sys.get_save_file(APP, "slots"), index)
end

function M.load(id)
	local t = read(path(id))
	if not t or not t.blob or not t.scenario then return nil end
	t.blob = from_hex(t.blob)
	return t
end

function M.remove(id)
	write(path(id), {})
	load_index()[id] = nil
	write(sys.get_save_file(APP, "slots"), index)
end

return M
