-- The campaign and battle screens share one authoritative view. Filter only
-- the map, so a hidden army still fights, trades and appears in battle reports.
local M = {}

function M.project(cv)
	if not cv then return nil end
	local map = {}
	for k, v in pairs(cv) do map[k] = v end
	map.provinces, map.armies, map.hidden_armies = {}, {}, {}
	local visible = {}
	local function reveal(id)
		local p = cv.provinces[id]
		if not p then return end
		visible[id] = true
		for _, adjacent in ipairs(p.neighbors or {}) do visible[adjacent] = true end
	end
	for _, p in ipairs(cv.provinces) do
		if p.controller == cv.player_country then reveal(p.id) end
	end
	for _, a in ipairs(cv.armies or {}) do
		if a.alive and a.country == cv.player_country then reveal(a.province) end
	end
	for _, p in ipairs(cv.provinces) do
		if cv.finished or visible[p.id] then
			map.provinces[p.id] = p
		else
			-- Public geography and political borders suffice for route planning.
			map.provinces[p.id] = {
				fogged = true, id = p.id, key = p.key, name_key = p.name_key,
				terrain = p.terrain, culture = p.culture, neighbors = p.neighbors,
				owner = p.owner, controller = p.controller,
			}
		end
	end
	for _, a in ipairs(cv.armies or {}) do
		if cv.finished or visible[a.province] or a.country == cv.player_country then
			map.armies[#map.armies + 1] = a
		elseif a.alive then
			-- Losing sight is not a defeat. No position is kept for the replay.
			map.hidden_armies[a.id] = true
		end
	end
	return map
end

return M
