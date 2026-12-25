-- What the player knows of the world. The campaign and battle screens share one authoritative view; this
-- filters only what the map and the windows show, so a hidden army still fights, trades and takes cities.
--   seen     our land, our armies and one step around them: everything
--   heard    REACH steps around and the land of those we deal with: whose it is, no armies, no state of the city
--   stale    we knew it once: the ruler as of the last news
--   unknown  no news at all: neither the ruler nor the name of the city
local M = {}

local REACH = 2

-- memory = what was known before, kept with the campaign: { land = { [province] = { owner, controller, season } }, met = { [country] = true } }
function M.memory() return { land = {}, met = {} } end

-- Whom we deal with, near or far.
local function partners(cv)
	local me, out = cv.player_country, {}
	local function both(list, a, b, live)
		for _, x in ipairs(list or {}) do
			if not live or x.active then
				if x[a] == me then out[x[b]] = true elseif x[b] == me then out[x[a]] = true end
			end
		end
	end
	both(cv.wars, "a", "b", true)
	both(cv.alliances, "a", "b")
	both(cv.pacts, "a", "b")
	both(cv.passages, "a", "b")
	both(cv.trades, "buyer", "seller", true)
	both(cv.guarantees, "by", "of")
	for _, c in ipairs(cv.countries or {}) do
		if c.overlord == me or c.coalition == me then out[c.id] = true end
		if c.id == me then
			out[c.overlord or 0] = true
			out[c.coalition or 0] = true
		end
	end
	return out
end

function M.project(cv, memory)
	if not cv then return nil end
	memory = memory or M.memory()
	if cv.finished then  -- the whole world is shown at the end, but this is not news: playing on brings the fog back
		local was = memory
		memory = M.memory()
		for id, n in pairs(was.land) do memory.land[id] = n end
		for id in pairs(was.met) do memory.met[id] = true end
	end
	local map = {}
	for k, v in pairs(cv) do map[k] = v end
	map.provinces, map.armies, map.hidden_armies = {}, {}, {}
	map.known, map.near = memory.met, {}
	local me = cv.player_country
	local steps, queue = {}, {}
	local function start(id)
		if cv.provinces[id] and not steps[id] then
			steps[id] = 0
			queue[#queue + 1] = id
		end
	end
	for _, p in ipairs(cv.provinces) do
		if p.controller == me then start(p.id) end
	end
	for _, a in ipairs(cv.armies or {}) do
		if a.alive and a.country == me then start(a.province) end
	end
	local i = 1
	while queue[i] do
		local id = queue[i]
		i = i + 1
		if steps[id] < REACH then
			for _, nb in ipairs(cv.provinces[id].neighbors or {}) do
				if not steps[nb] then
					steps[nb] = steps[id] + 1
					queue[#queue + 1] = nb
				end
			end
		end
	end
	local ties = partners(cv)
	map.known[me] = true
	for id in pairs(ties) do map.known[id] = true end
	map.known[0] = nil
	for _, p in ipairs(cv.provinces) do
		local d = steps[p.id]
		local seen = cv.finished or (d and d <= 1)
		if seen or d or ties[p.controller] or ties[p.owner] then
			memory.land[p.id] = { p.owner, p.controller, cv.season }
			map.known[p.owner], map.known[p.controller] = true, true
		end
		if seen then
			map.near[p.controller] = true
			map.provinces[p.id] = p
		else
			local news = memory.land[p.id]
			-- public geography is enough to plan a route
			map.provinces[p.id] = {
				fogged = true, id = p.id, key = p.key, name_key = p.name_key,
				terrain = p.terrain, culture = p.culture, neighbors = p.neighbors,
				unknown = news == nil, stale = news and news[3] < cv.season and news[3] or nil,
				owner = news and news[1] or 0, controller = news and news[2] or 0,
			}
		end
	end
	for _, a in ipairs(cv.alliances or {}) do
		if a.a == me then map.near[a.b] = true elseif a.b == me then map.near[a.a] = true end
	end
	for _, c in ipairs(cv.countries or {}) do
		if cv.finished then map.known[c.id] = true end
		if c.overlord == me then map.near[c.id] = true end
	end
	for _, a in ipairs(cv.armies or {}) do
		if a.country == me or not map.provinces[a.province] or not map.provinces[a.province].fogged then
			map.armies[#map.armies + 1] = a
		elseif a.alive then
			-- Losing sight is not a defeat. No position is kept for the replay.
			map.hidden_armies[a.id] = true
		end
	end
	return map
end

-- Is this line of the journal news for us? Everything that happens to us is; the rest only when we know
-- both the people and the places. parts = the split line.
function M.news(map)
	local country, land, mine = {}, {}, nil
	for _, c in ipairs(map.countries or {}) do
		country[c.key] = c.id
		if c.id == map.player_country then mine = c.key end
	end
	for _, p in ipairs(map.provinces or {}) do land[p.key] = p end
	return function(parts)
		local told = true
		for i = 2, #parts do
			local key = parts[i]
			if key == mine then return true end
			if country[key] then
				told = told and map.known[country[key]] == true
			elseif land[key] then
				if land[key].owner == map.player_country then return true end
				told = told and not land[key].unknown and not land[key].stale
			end
		end
		return told
	end
end

-- For the save file: json has no sparse arrays.
function M.pack(memory)
	local out = { land = {}, met = {} }
	for id, n in pairs(memory and memory.land or {}) do out.land[#out.land + 1] = { id, n[1], n[2], n[3] } end
	for id in pairs(memory and memory.met or {}) do out.met[#out.met + 1] = id end
	return out
end

function M.unpack(data)
	local m = M.memory()
	for _, n in ipairs(data and data.land or {}) do m.land[n[1]] = { n[2], n[3], n[4] } end
	for _, id in ipairs(data and data.met or {}) do m.met[id] = true end
	return m
end

return M
