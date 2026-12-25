-- screens/breakdown.lua — what the numbers of the campaign screen are made of, for ui/tips.lua.
-- The core sends the parts; here they only get names and signs.

local fmt = require("lua.ui.fmt")

local M = {}
local T, F = fmt.t, fmt.f

local function money(v) return (v > 0 and "+" or "") .. string.format("%.1f", v / 1000) end
local function signed(v) return (v > 0 and "+" or "") .. tostring(v) end

-- keys of the budget, 1 for income and -1 for spending
local GOLD = { { "taxes", 1 }, { "industry", 1 }, { "goods", 1 }, { "trade", 1 }, { "tribute", 1 }, { "administration", -1 }, { "buildings", -1 },
	{ "army", -1 }, { "fleet", -1 }, { "loans", -1 }, { "waste", -1 } }
local GRAIN = { { "harvest", 1 }, { "cities", -1 }, { "rations", -1 }, { "spoiled", -1 } }

local function budget(b, parts, total)
	local rows = {}
	for _, p in ipairs(parts) do
		local v = (b[p[1]] or 0) * p[2]
		if v ~= 0 then rows[#rows + 1] = { T("cl.budget." .. p[1], p[1]), money(v), good = v > 0 } end
	end
	return rows, { T("cl.why.next", "Next turn"), money(total or 0), good = (total or 0) >= 0 }
end

function M.gold(me)
	local rows, total = budget(me.budget or {}, GOLD, me.budget and me.budget.gold)
	return { title = T("cl.why.gold", "Treasury"), rows = rows, total = total }
end

function M.grain(me)
	local rows, total = budget(me.budget or {}, GRAIN, me.budget and me.budget.grain)
	return { title = T("cl.why.grain", "Grain"), rows = rows, total = total }
end

function M.recruits(me)
	return { title = T("cl.why.recruits", "Recruits"), rows = { { T("cl.why.ready", "Ready to serve"), fmt.int(me.recruits) } },
		note = T("cl.why.recruits.note", "They come from cities with loyalty 50 or more: one man in a thousand every turn, and no more than one in twenty altogether. New regiments and losses use them up.") }
end

function M.influence(me)
	local rows = { { T("cl.why.have", "In store"), F("cl.why.of", "%d of %d", me.influence or 0, 50) } }
	return { title = T("cl.why.influence", "Influence"), rows = rows,
		total = { T("cl.why.next", "Next turn"), signed(me.budget and me.budget.influence or 0), good = true },
		note = T("cl.why.influence.note", "A capital in our hands, buildings and reforms bring it. Spent on embassies, treaties, claims and work with the houses.") }
end

-- known = { [country id] = true }: nobody tells us the names of those we have never met.
function M.glory(cv, me, known)
	local list, rows = {}, {}
	for _, c in ipairs(cv.countries or {}) do
		if not c.eliminated then list[#list + 1] = c end
	end
	table.sort(list, function(a, b)
		if (a.glory or 0) ~= (b.glory or 0) then return (a.glory or 0) > (b.glory or 0) end
		return a.id < b.id
	end)
	for i, c in ipairs(list) do rows[i] = { i .. ". " .. ((not known or known[c.id]) and fmt.country(c) or T("cl.fog.somebody", "A distant power")), tostring(c.glory or 0), good = c.id == me.id or nil } end
	return { title = T("cl.why.glory", "Glory"), rows = rows, note = T("cl.why.glory.note", "Won by victories, captured cities, great buildings and ambitions; every 4th turn it is also given for the state of the realm.") }
end

function M.loyalty(p)
	local rows, sum = {}, 0
	for _, part in ipairs(p.loyalty_parts or {}) do
		sum = sum + part.value
		rows[#rows + 1] = { T("cl.loyalty." .. part.key, part.key), signed(part.value), good = part.value > 0 }
	end
	return { title = F("cl.why.loyalty", "Loyalty %d", p.loyalty or 0), rows = rows, total = { T("cl.why.per_turn", "Every turn"), signed(sum), good = sum >= 0 },
		note = T("cl.why.loyalty.note", "Below 50 the city gives no recruits; a city that hates us rises.") }
end

function M.prosperity(p)
	local now, target = p.prosperity or 0, p.prosperity_target or 0
	return { title = F("cl.why.prosperity", "Prosperity %d%%", now), rows = {
		{ T("cl.why.moving", "Moving to"), target .. "%", good = target >= now },
		{ T("cl.stat.city_gold", "Treasury gets"), money(p.gold_milli or 0), good = (p.gold_milli or 0) >= 0 },
		{ T("cl.stat.city_grain", "Grain balance"), money(p.grain_milli or 0), good = (p.grain_milli or 0) >= 0 },
	}, note = T("cl.why.prosperity.note", "Raised by buildings, goods and low taxes; lowered by high taxes, famine, sieges and weariness of war.") }
end

function M.defence(p)
	return { title = F("cl.why.defence", "Defence %d of %d", p.resilience or 0, p.max_resilience or 0),
		note = T("cl.why.defence.note", "A besieging army of 2 regiments takes away 1 every turn, of 4 regiments 2, a great army with engines more. At 0 the city falls. Without a siege it recovers by 1.") }
end

function M.garrison(p)
	local rows = {}
	for _, r in ipairs(p.garrison or {}) do rows[#rows + 1] = { fmt.unit(r.unit_key), string.format("%d/%d", r.men, r.max_men) } end
	return { title = T("cl.siege.garrison", "Garrison"), rows = rows,
		note = T("cl.siege.garrison.note", "Citizens who take up arms when the city is stormed. A great city and great walls have more of them; losses are made good in peace. An army in the city fights in the field first.") }
end

function M.sally(p)
	return { title = T("cl.siege.sally.title", "Sally"),
		note = T("cl.siege.sally.note", "The garrison goes out by night and tries to burn the ram and the towers. If it succeeds, the enemy begins from nothing and the city gains 1 defence. If not, there are fewer men left for the wall.") }
end

function M.works(p)
	return { title = T("cl.siege.works", "Siege works"),
		note = T("cl.siege.works.note", "Every turn of the siege adds something: first a ram and ladders, then a tower, then a second one. Engineers and ballistae work twice as fast. You can storm at once, wait for the towers or starve the city out. A failed assault costs the towers and gives the city 1 defence.") }
end

-- `power` is the forecast of the screen, the core fights the real battle.
function M.strength(a, men, power)
	local arms = a.supplied and power or power / 0.8
	local rows = {
		{ T("cl.stat.men", "Men"), fmt.int(men) },
		{ T("cl.why.arms", "Arms and experience"), string.format("×%.2f", men > 0 and arms / men or 1), good = arms >= men },
	}
	if not a.supplied then rows[#rows + 1] = { T("cl.why.hunger", "Out of supply"), "×0.80", good = false } end
	return { title = T("cl.why.strength", "Strength of the army"), rows = rows, total = { T("cl.budget.total", "Total"), fmt.int(power) },
		note = T("cl.why.strength.note", "The general, the ground and the order of battle decide the rest.") }
end

return M
