-- Run from the repository root with LuaJIT. The replay planner needs no GUI.
package.path = "clients/defold/?.lua;" .. package.path
local fog = require("lua.screens.fog")
package.loaded["lua.ui.theme"] = {}
package.loaded["lua.ui.fmt"] = {}
package.loaded["lua.ui.kit"] = {}
vmath = { vector4 = function() return {} end }
local living = require("lua.screens.living_map")
living.init({ province = function(cv, id) return cv.provinces[id] end })

local cv = { player_country = 1, provinces = {}, armies = {}, log = {} }
for i = 1, 7 do
	local neighbors = {}
	if i > 1 then table.insert(neighbors, i - 1) end
	if i < 7 then table.insert(neighbors, i + 1) end
	cv.provinces[i] = { id = i, key = "p" .. i, neighbors = neighbors, owner = 2,
		controller = i == 1 and 1 or 2, terrain = "hills", population = 500, resilience = 300 }
end
cv.provinces[4].besieged = true
cv.armies = {
	{ id = 11, country = 1, alive = true, province = 6 },
	{ id = 12, country = 2, alive = true, province = 2 },
	{ id = 13, country = 2, alive = true, province = 4 },
	{ id = 14, country = 1, alive = false, province = 3 },
}
local map = fog.project(cv)
for i, p in ipairs(map.provinces) do
	assert((p.fogged == true) == (i == 3 or i == 4))
end
assert(map.provinces[4].terrain == "hills" and #map.provinces[4].neighbors == 2)
assert(not map.provinces[4].besieged and not map.provinces[4].population and not map.provinces[4].resilience)
assert(map.hidden_armies[13] and not map.hidden_armies[12])
assert(cv.provinces[4].besieged and #cv.armies == 4)

local from = living.look(map)
assert(not from.armies[13] and not from.rulers[4])
cv.armies[2].province = 4
cv.armies[3].province = 2
cv.log = { "battle:1:2:p4", "battle:2:1:p2" }
local replay = assert(living.plan({}, fog.project(cv), from))
assert(#replay.battles == 1 and replay.battles[1] == 2)
assert(not next(replay.walks) and #replay.lost == 0)
cv.armies[2].province = 5 -- both endpoints visible, middle of the path hidden
assert(not living.plan({}, fog.project(cv), from).walks[12])

cv.armies[1].province = 3
map = fog.project(cv)
assert(map.provinces[4].besieged and map.provinces[6].fogged)
cv.provinces[1].controller = 2
assert(fog.project(cv).provinces[1].fogged)
cv.finished = true
map = fog.project(cv)
assert(not next(map.hidden_armies) and not map.provinces[7].fogged)
print("Fog and replay tests passed")
