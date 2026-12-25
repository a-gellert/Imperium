-- screens/war.lua — the course of our wars: who is winning and what the enemy would give to end it. The core
-- sends the parts (CampaignWarView: yields, weariness, defeats, cities, strength); the thresholds are the
-- prices of the terms from the scenario block "diplomacy". Nothing is guessed here: what the bar has passed
-- is what the enemy will sign.

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")
local tips = require("lua.ui.tips")
local fmt = require("lua.ui.fmt")

local M = {}
local T, F = fmt.t, fmt.f
local api

local CAPITAL = 40  -- price of a capital, as in the core

function M.init(helpers) api = helpers end

-- Our war with `enemy` with the score from our side, or nil.
function M.of(cv, enemy)
	for _, w in ipairs(cv.wars or {}) do
		if w.active and w.yields and ((w.a == cv.player_country and w.b == enemy) or (w.b == cv.player_country and w.a == enemy)) then
			local sign = w.a == cv.player_country and 1 or -1
			return { raw = w, enemy = enemy, score = (w.score or 0) * sign, yields = w.yields, turns = math.max(1, (cv.season or 1) - (w.started_season or 1) + 1),
				white = w.white_peace, demands = w.demands or {}, demand_left = w.demand_left or 0 }
		end
	end
	return nil
end

-- What can be had, cheapest first: { { at, icon, name, ready } }.
function M.terms(S, cv, w)
	local rules = api.scenario_info(S, cv).diplomacy or {}
	local c = api.country_by_id(cv, w.enemy)
	local out, city, capital, cities = {}, nil, false, 0
	for _, p in ipairs(cv.provinces or {}) do
		if p.owner == w.enemy then
			cities = cities + 1
			if p.controller == cv.player_country then
				if p.id == c.original_capital then capital = true else
					local at = 30
					for _, k in ipairs(cv.claims or {}) do
						if k.country == cv.player_country and k.active_now and k.province == p.id then at = 20 end
					end
					city = math.min(city or at, at)
				end
			end
		end
	end
	local cheaper = (w.raw.price_pct or 100) / 100  -- a genius of war asks and is given
	local function add(at, icon, name) out[#out + 1] = { at = at, icon = icon, name = name, ready = w.yields >= at } end
	if (c.peace_gold_milli or 0) > 0 and rules.peace_gold_cost then add(rules.peace_gold_cost, "gold", F("cl.war.term.gold", "%s gold", fmt.milli(c.peace_gold_milli))) end
	if city then add(math.floor(city * cheaper), "city", T("cl.war.term.city", "a captured city")) end
	if (rules.vassal_cities or 0) >= cities and cities > 0 and (c.overlord or 0) == 0 then add(rules.vassal_cost or 100, "capital", T("cl.war.term.vassal", "submission")) end
	if capital then add(math.floor(CAPITAL * cheaper), "capital", T("cl.war.term.capital", "their capital")) end
	table.sort(out, function(a, b) return a.at < b.at end)
	return out
end

-- In one line: what the enemy thinks of peace now. Returns text, colour, ready (something can be taken).
function M.mood(S, cv, w)
	local best, next_one
	for _, t in ipairs(M.terms(S, cv, w)) do
		if t.ready then best = t elseif not next_one then next_one = t end
	end
	if best then return F("cl.war.mood.ready", "Ready to give up: %s", best.name), theme.good, true, next_one end
	if not w.white then return T("cl.war.mood.no", "They are winning and will not hear of peace"), theme.red_dark, false, next_one end
	if w.score < 0 then return T("cl.war.mood.even", "They would part with nothing gained or lost"), theme.gold_soft, false, next_one end
	return T("cl.war.mood.white", "They will sign a peace without losses"), theme.gold_soft, false, next_one
end

function M.explain(S, cv, w)
	local r = w.raw
	local function row(key, name, v) return { T("cl.war.why." .. key, name), fmt.signed(v), good = v > 0 or (v < 0 and false or nil) } end
	local rows = {
		row("defeats", w.score >= 0 and "Lost battles and cities" or "Won battles and cities", r.defeats or 0),
		row("cities", "Cities in our hands", r.cities or 0),
		row("weariness", "Tired of the war", r.weariness or 0),
		row("strength", "Their army beside ours", r.strength or 0),
	}
	if (r.dread or 0) ~= 0 then rows[#rows + 1] = row("dread", "Dread of our ruler", r.dread) end
	return { title = T("cl.war.why", "Ready to give up"), rows = rows, total = { T("cl.war.why.total", "Now"), F("cl.why.of", "%d of %d", w.yields, 100), good = true },
		note = T("cl.war.why.note", "Beat them in the field and hold their cities: every city taken moves the bar most. A long war tires both sides.") }
end

-- The bar of readiness with the prices of the terms on it.
local function yield_bar(S, cv, g, w, x, y, width, h, icons)
	kit.bar(g, x, y, width, w.yields / 100, w.yields >= 40 and theme.good or theme.gold, h)
	local last = -99
	for _, t in ipairs(M.terms(S, cv, w)) do
		local tx = x + width * t.at / 100
		kit.box({ parent = g, x = tx, y = y, w = 2, h = h + 6, image = "white", color = t.ready and theme.gold_soft or theme.rgb(214, 190, 150, 0.7) })
		if icons and tx - last > 18 then
			kit.icon(g, tx, y + h / 2 + 12, 20, t.icon, t.ready and theme.white or vmath.vector4(1, 1, 1, 0.45))
			last = tx
		end
	end
end

-- The block of the diplomacy window: returns the y under it.
function M.draw(S, cv, win, w, x, y, width, text)
	text(win, x, y, 150, F("cl.war.turns", "At war for %d {turn|turns}", w.turns), { color = theme.ink_soft })
	local side = w.score > 0 and F("cl.war.ahead", "we lead by %d", w.score) or w.score < 0 and F("cl.war.behind", "they lead by %d", -w.score) or T("cl.war.even", "nobody leads")
	text(win, x + width, y, width - 160, side, { pivot = gui.PIVOT_E, scale = 1.04, color = w.score > 0 and theme.good or w.score < 0 and theme.red_dark or theme.ink })
	y = y - 42
	yield_bar(S, cv, win, w, x, y, width, 13, true)
	tips.area({ parent = win, x = x + width / 2, y = y, w = width, h = 44, group = "modal" }, function() return M.explain(S, cv, w) end)
	y = y - 21
	local line, tone, _, more = M.mood(S, cv, w)
	text(win, x, y, width, line, { color = tone, scale = 1.04 })
	y = y - 21
	if more then
		text(win, x, y, width, F("cl.war.next", "%d more and we can ask for %s", more.at - w.yields, more.name), { color = theme.ink_soft, scale = 0.94 })
		y = y - 21
	end
	if #w.demands > 0 then
		local names = {}
		for i, id in ipairs(w.demands) do if i <= 3 then names[i] = fmt.province(api.province(cv, id)) end end
		names = table.concat(names, ", ")
		text(win, x, y, width, w.demand_left > 0 and F("cl.war.threat.soon", "In %d {turn|turns} they will take for good: %s", w.demand_left, names) or F("cl.war.threat", "They want to keep: %s", names), { color = theme.red_dark })
		y = y - 21
	end
	return y
end

-- Our wars in the corner of the map: whose, who leads, how near the end is. A click opens the talks.
function M.chips(S, cv)
	kit.delete(S.war_dyn)
	S.war_dyn = kit.group(S.g_goal, 0, 0)
	S.war_chips = {}
	if cv.finished or S.replay then return end
	local y = theme.TOP_Y - 64
	local wars = {}
	for _, c in ipairs(cv.countries or {}) do
		local w = not c.eliminated and M.of(cv, c.id)
		if w then
			w.country = c
			wars[#wars + 1] = w
		end
	end
	table.sort(wars, function(a, b)
		if (a.demand_left > 0) ~= (b.demand_left > 0) then return a.demand_left > 0 end
		if a.yields ~= b.yields then return a.yields > b.yields end
		return a.enemy < b.enemy
	end)
	local most = kit.view.tall and 2 or 4
	for i, w in ipairs(wars) do
		if i > most then break end
		local _, tone, ready = M.mood(S, cv, w)
		local danger = w.demand_left > 0
		local b = kit.button({ id = "war_" .. i, parent = S.war_dyn, x = 1280 - 122, y = y - 6, w = 230, h = 46, text = "", style = "dark", on_click = function() api.campaign.open_diplomacy(S, w.enemy) end })
		kit.standard(b.node, { x = -96, y = 0, w = 27, country = w.country })
		local name = kit.text({ parent = b.node, x = -76, y = 10, w = 124, h = 18, text = fmt.country(w.country), color = theme.cream })
		kit.fit_text(name, 122, 0.94, 0.5)
		kit.text({ parent = b.node, x = 104, y = 10, w = 60, h = 18, text = fmt.signed(w.score), pivot = gui.PIVOT_E, color = w.score > 0 and theme.good or w.score < 0 and theme.red or theme.ink_soft })
		yield_bar(S, cv, b.node, w, -76, -11, 158, 9, false)
		kit.icon(b.node, 97, -11, 20, danger and "siege" or ready and "peace" or "war", (danger or ready) and theme.white or vmath.vector4(1, 1, 1, 0.5))
		tips.area({ parent = b.node, x = 0, y = 0, w = 230, h = 46 }, function() return M.explain(S, cv, w) end)
		S.war_chips[i] = { enemy = w.enemy, ready = ready, tone = tone }
		y = y - 50
	end
	print("SMOKE:WARS " .. #wars)
end

return M
