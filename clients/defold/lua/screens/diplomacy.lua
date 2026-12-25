-- screens/diplomacy.lua — the diplomacy window: known powers on the left, what is known about the
-- chosen one in the middle, what can be done about it on the right. The core decides what is
-- possible: every action is asked through preview(), and its refusal is shown as the reason.

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")
local fmt = require("lua.ui.fmt")
local politics_ui = require("lua.screens.politics")
local war_ui = require("lua.screens.war")

local M = {}
local T, F = fmt.t, fmt.f
local api

function M.init(helpers) api = helpers end

local W, H = 1090, 640
local LIST_X, LIST_W = -W / 2 + 24, 246
local INFO_X, INFO_W = LIST_X + LIST_W + 22, 396
local ACT_X = INFO_X + INFO_W + 22
local ACT_W = W / 2 - 24 - ACT_X
local TOP = H / 2 - 74
local PER_PAGE = 7  -- powers on a page of the list
local WITH_TABS = 6  -- the same under the tabs, which a long list has
local TABS = { { "all", "All" }, { "near", "Neighbours" }, { "foes", "Enemies" }, { "friends", "Allies" }, { "big", "Largest" } }

local function text(parent, x, y, w, str, o)
	o = o or {}
	local n = kit.text({ parent = parent, x = x, y = y, w = w, h = o.h or 18, text = str, color = o.color or theme.ink, font = o.font,
		scale = o.scale or 1, pivot = o.pivot, wrap = o.wrap })
	if o.wrap then
		gui.set_pivot(n, gui.PIVOT_NW)
	else
		kit.fit_text(n, w, o.scale or 1, 0.5)
	end
	return n
end

local function section(parent, x, y, w, title)
	text(parent, x, y, w, fmt.upper(title), { color = theme.ink_faint, scale = 0.85 })
	kit.box({ parent = parent, x = x + w / 2, y = y - 11, w = w, h = 1, image = "white", color = theme.rule })
end

-- What binds us: caption, colour, icon.
local function status_of(cv, me, c)
	if c.eliminated then return T("cl.diplo.eliminated", "eliminated"), theme.ink_faint, "cross" end
	if api.at_war(cv, me, c.id) then return T("cl.diplo.war", "at war"), theme.red, "war" end
	if (c.overlord or 0) == me then return T("cl.diplo.our_vassal", "our vassal"), theme.good, "capital" end
	if c.coalition == me then return T("cl.diplo.against_us", "in a coalition against us"), theme.red, "war" end
	if api.allied(cv, me, c.id) then return T("cl.diplo.ally", "ally"), theme.good, "alliance" end
	local truce = api.truce_with(cv, me, c.id)
	if truce then return F("cl.diplo.truce_until", "truce until season %d", truce.truce_until or 0), theme.gold, "peace" end
	return T("cl.diplo.peace", "peace"), theme.ink_soft, "peace"
end

local function strength(S, cv, id)
	local men, power = 0, 0
	for _, a in ipairs(cv.armies or {}) do
		if a.alive and a.country == id then
			men = men + api.army_men(a)
			power = power + api.army_power(S, cv, a)
		end
	end
	return men, power
end

local seen_map  -- what the fog leaves of the world, set when the window opens
local function known(id) return not seen_map or seen_map.known[id] == true end
local function near(id) return not seen_map or seen_map.near[id] == true end

-- Names of the powers bound to `id` by the given list of pairs.
local function partners(cv, id, pairs_list, a, b, active)
	local names, strangers = {}, 0
	for _, p in ipairs(pairs_list or {}) do
		if not active or p.active then
			local other = p[a] == id and p[b] or (p[b] == id and p[a]) or nil
			local c = other and api.country_by_id(cv, other)
			if c and known(c.id) then names[#names + 1] = fmt.country(c) elseif c then strangers = strangers + 1 end
		end
	end
	if strangers > 0 then names[#names + 1] = T("cl.fog.strangers", "people we do not know") end
	return #names > 0 and table.concat(names, ", ") or nil
end

-- Colour of a country on the map of relations.
function M.stance_color(cv, id)
	local me = cv.player_country
	if id == me then return theme.rgb(214, 170, 74) end
	local c = api.country_by_id(cv, id)
	if not c then return theme.rgb(120, 112, 100) end
	if api.at_war(cv, me, id) then return theme.rgb(168, 34, 26) end
	if (c.overlord or 0) == me then return theme.rgb(226, 206, 140) end
	if c.coalition == me then return theme.rgb(122, 46, 120) end
	if api.allied(cv, me, id) then return theme.rgb(44, 120, 62) end
	local rel = math.max(-1, math.min(1, api.relation(cv, me, id) / 50))
	if rel < 0 then return theme.rgb(140 + 50 * -rel, 128 - 40 * -rel, 104 - 50 * -rel) end
	return theme.rgb(140 - 62 * rel, 128 + 22 * rel, 104 + 2 * rel)
end

-- Attitude from -100 to +100 as a bar growing from the middle.
local function relation_bar(parent, x, y, w, value)
	kit.box({ parent = parent, x = x + w / 2, y = y, w = w, h = 12, image = "bar", slice = 6, color = theme.track })
	local part = math.min(1, math.abs(value) / 100) * w / 2
	if part >= 3 then
		kit.box({ parent = parent, x = x + w / 2 + (value > 0 and part or -part) / 2, y = y, w = part, h = 10, image = "white", color = value > 0 and theme.green or theme.red })
	end
	kit.box({ parent = parent, x = x + w / 2, y = y, w = 2, h = 18, image = "white", color = theme.gold })
end

-- Everything that can be asked of country `c`, always in the same order: rows must not move after an
-- action, or the next click would land on another one. War and peace have lists of their own. Each is
-- { icon, title, note, kind, payload, done }.
local function actions(S, cv, c)
	local me = cv.player_country
	local id, name = tostring(c.id), fmt.country(c)
	local rules = api.scenario_info(S, cv).diplomacy
	local list = {}
	local function add(icon, title, note, kind, payload, done, style)
		payload.enemy = id
		list[#list + 1] = { icon = icon, title = title, note = note, kind = kind, payload = payload, done = done, style = style }
	end
	local function coalition()
		if not rules then return end
		local mine = api.player(cv)
		if mine and mine.coalition == c.id then
			add("alliance", T("cl.diplo.leave", "Leave the coalition"), F("cl.diplo.leave.note", "We no longer stand against %s", name), "leave_coalition", {}, T("cl.msg.leave", "We left the coalition"))
		else
			local n = 0
			for _, x in ipairs(cv.countries or {}) do if x.coalition == c.id then n = n + 1 end end
			add("alliance", T("cl.diplo.join", "Coalition against them"), F("cl.diplo.join.note", "Members now: %d · an attack on one is an attack on all", n), "join_coalition", {}, F("cl.msg.join", "We stand against %s", name))
		end
	end
	add("embassy", T("cl.diplo.embassy", "Embassy"), T("cl.diplo.embassy.note", "4 influence · relations +15 for 8 seasons"), "embassy", {}, F("ui.msg.embassy", "Embassy: %s", name))
	if api.at_war(cv, me, c.id) then
		add("peace", T("cl.diplo.peace_offer", "Offer peace"), T("cl.diplo.peace.note", "Everybody keeps what they own"),
			"propose_peace", { terms = "white" }, F("cl.msg.peace", "Peace offered to %s", name), "good")
		if rules then
			add("gold", T("cl.diplo.peace_gold", "Peace for gold"), F("cl.diplo.peace_gold.note", "They pay %s gold, the cities return", fmt.milli(c.peace_gold_milli or 0)),
				"propose_peace", { terms = "gold" }, F("cl.msg.peace_gold", "%s pays for peace", name), "good")
			add("capital", T("cl.diplo.submit", "Make them a vassal"), F("cl.diplo.submit.note", "Up to %d cities · tribute %d%% of taxes", rules.vassal_cities or 0, rules.vassal_tribute_pct or 0),
				"propose_peace", { terms = "vassal" }, F("cl.msg.submit", "%s is our vassal", name), "good")
		end
		coalition()
		local cities = 0
		for _, p in ipairs(cv.provinces or {}) do
			if p.owner == c.id and p.controller == me and cities < 3 then
				cities = cities + 1
				add("claim", F("cl.diplo.cede", "Peace: %s is ours", fmt.province(p)), T("cl.diplo.cede.note", "The city joins us for good, the war ends"),
					"propose_peace", { terms = "cede", province = tostring(p.id) }, F("cl.msg.demand", "Peace: %s is ours", fmt.province(p)), "good")
			end
		end
		return list
	end
	if rules then
		add("gold", T("cl.diplo.gift", "Gift"), F("cl.diplo.gift.note", "%s gold · relations +%d, they fear us less", fmt.milli(cv.gift_milli or 0), rules.gift_relation or 0), "send_gift", {}, F("cl.msg.gift", "The gift is sent: %s", name))
	end
	add("trade", T("cl.diplo.trade", "Trade"), (c.trade_value_milli or 0) > 0
		and F("cl.diplo.trade.value", "Brings us +%s a season · 3 gold to them · 8 seasons", fmt.milli(c.trade_value_milli))
		or T("cl.diplo.trade.note", "3 gold a season to them · 8 seasons of shared goods"), "propose_trade", { gold = "3" }, F("ui.msg.trade", "Trade: %s", name))
	if #(c.houses or {}) > 0 then
		add("recruits", T("cl.diplo.marriage", "Marriage"), T("cl.diplo.marriage.note", "6 influence · relations +25 for 16 seasons"), "marriage", {}, F("cl.msg.marriage", "The houses are related now: %s", name))
	end
	if cv.call_ally and api.allied(cv, me, c.id) and (c.overlord or 0) ~= me then
		add("war", T("cl.diplo.call", "Call to our wars"), F("cl.diplo.call.note", "%d influence · relations from +%d, the ally joins all our wars", rules.call_influence or 0, rules.call_relation or 0),
			"call_ally", {}, F("cl.msg.call", "%s marches with us", name))
	else add("alliance", T("cl.diplo.alliance", "Alliance"), T(rules and "cl.diplo.alliance.fear" or "cl.diplo.alliance.note", "6 influence · relations from +35"), "propose_alliance", {}, F("ui.msg.alliance", "Alliance: %s", name)) end
	if rules then
		add("peace", T("cl.diplo.pact", "Non-aggression pact"), F("cl.diplo.pact.note", "%d influence · nobody attacks for %d seasons", rules.pact_influence or 0, rules.pact_seasons or 0), "propose_pact", {}, F("cl.msg.pact", "A pact with %s", name))
		if cv.passage then
			add("march", T("cl.diplo.passage", "Right of passage"), F("cl.diplo.passage.note", "%d influence · armies of both cross the border for %d {turn|turns}", rules.passage_influence or 0, rules.passage_seasons or 0),
				"propose_passage", {}, F("cl.msg.passage", "The borders are open: %s", name))
		end
		add("fort", T("cl.diplo.guarantee", "Guarantee"), F("cl.diplo.guarantee.note", "%d influence · we defend them for %d seasons", rules.guarantee_influence or 0, rules.guarantee_seasons or 0), "guarantee", {}, F("cl.msg.guarantee", "We vouch for %s", name))
		if c.overlord == me then
			add("capital", T("cl.diplo.release", "Release the vassal"), T("cl.diplo.release.note", "Relations +30, the neighbours fear us less"), "release_vassal", {}, F("cl.msg.release", "%s is free", name))
		else
			add("capital", T("cl.diplo.protect", "Offer protection"), F("cl.diplo.protect.note", "%d influence · relations from +%d, up to %d cities", rules.vassal_influence or 0, rules.vassal_relation or 0, rules.vassal_cities or 0), "offer_vassal", {}, F("cl.msg.submit", "%s is our vassal", name))
		end
		coalition()
	end
	local claim = false
	for _, k in ipairs(cv.claims or {}) do
		local p = api.province(cv, k.province)
		if k.country == me and k.active_now and p and p.owner == c.id then claim = true end
	end
	add("war", T("cl.diplo.declare_war", "Declare war"), claim and T("cl.diplo.war.claim", "We have a claim: the cause is just") or T("cl.diplo.war.no_claim", "Without a claim: loyalty −5 in our cities"),
		"declare_war", {}, F("ui.msg.war", "War: %s", name), "primary")
	list[#list].confirm = true
	return list
end

local function neighbours(cv, me)
	local owner, near = {}, {}
	for _, p in ipairs(cv.provinces or {}) do owner[p.id] = p.controller end
	for _, p in ipairs(cv.provinces or {}) do
		if p.controller == me then
			for _, nb in ipairs(p.neighbors or {}) do near[owner[nb] or 0] = true end
		end
	end
	return near
end

-- When there are too many powers for one page, those that matter come first: enemies, friends, neighbours.
local function by_weight(cv, me, others)
	local near, weight = neighbours(cv, me), {}
	for _, c in ipairs(others) do
		weight[c.id] = c.eliminated and 5 or (api.at_war(cv, me, c.id) or c.coalition == me) and 1
			or (api.allied(cv, me, c.id) or c.overlord == me) and 2 or near[c.id] and 3 or c.minor and 4.5 or 4
	end
	table.sort(others, function(a, b)
		if weight[a.id] ~= weight[b.id] then return weight[a.id] < weight[b.id] end
		return a.id < b.id
	end)
end

-- Cities and soldiers of every state: { [id] = { cities, men } }.
local function sizes(cv)
	local out = {}
	for _, c in ipairs(cv.countries or {}) do out[c.id] = { 0, 0 } end
	for _, p in ipairs(seen_map and seen_map.provinces or cv.provinces or {}) do
		if out[p.controller] then out[p.controller][1] = out[p.controller][1] + 1 end
	end
	for _, a in ipairs(cv.armies or {}) do
		if a.alive and out[a.country] and near(a.country) then out[a.country][2] = out[a.country][2] + api.army_men(a) end
	end
	return out
end

-- The powers a tab shows, the strongest first ("all" goes by what matters to us).
local function chosen_by(cv, me, others, tab, size)
	if tab == "all" then
		by_weight(cv, me, others)
		return others
	end
	local near = tab == "near" and neighbours(cv, me) or nil
	local mine = api.player(cv) or {}
	local list = {}
	for _, c in ipairs(others) do
		local fits = tab == "big" or near and near[c.id]
			or tab == "foes" and (api.at_war(cv, me, c.id) or c.coalition == me)
			or tab == "friends" and (api.allied(cv, me, c.id) or c.overlord == me or mine.overlord == c.id)
		if fits and not c.eliminated then list[#list + 1] = c end
	end
	table.sort(list, function(a, b)
		local x, y = size[a.id], size[b.id]
		if x[1] ~= y[1] then return x[1] > y[1] end
		if x[2] ~= y[2] then return x[2] > y[2] end
		return a.id < b.id
	end)
	return list
end

local function draw_list(S, cv, win, others, chosen, tab, size)
	local me = cv.player_country
	section(win, LIST_X, TOP, LIST_W, T("cl.diplo.known", "Known powers"))
	local y = TOP - 46
	if tab then
		local x = LIST_X
		for i, t in ipairs(TABS) do
			local w = i <= 3 and LIST_W / 3 or LIST_W / 2
			if i == 4 then x = LIST_X end
			kit.button({ id = "tab_" .. t[1], parent = win, x = x + w / 2, y = TOP - (i <= 3 and 32 or 70), w = w - 4, h = 35, group = "modal", scale = 0.9,
				text = T("cl.diplo.tab." .. t[1], t[2]), style = tab == t[1] and "active" or "dark", on_click = function()
					S.diplo_tab, S.diplo_page = t[1], 1
					M.open(S, chosen.id, true)
				end })
			x = x + w
		end
		y = TOP - 121
		if #others == 0 then
			text(win, LIST_X + 6, y + 14, LIST_W - 12, T("cl.diplo.none." .. tab, "Nobody"), { wrap = true, h = 60, color = theme.ink_faint })
			return
		end
	end
	local rows = tab and WITH_TABS or PER_PAGE
	local pages = math.ceil(#others / rows)
	local page = math.min(S.diplo_page or 1, pages)
	if pages > 1 then
		for _, d in ipairs({ { -1, "<", -1 }, { 1, ">", 1 } }) do
			kit.button({ id = "page" .. d[2], parent = win, x = LIST_X + LIST_W / 2 + d[1] * 86, y = -H / 2 + 84, w = 74, h = 36, text = d[2], style = "dark", group = "modal", scale = 1.2,
				on_click = function()
					S.diplo_page = (page - 1 + d[3]) % pages + 1
					M.open(S, chosen.id, true)
				end })
		end
		text(win, LIST_X + LIST_W / 2, -H / 2 + 84, 80, string.format("%d / %d", page, pages), { pivot = gui.PIVOT_CENTER, color = theme.ink_soft })
	end
	for i = (page - 1) * rows + 1, math.min(#others, page * rows) do
		local c = others[i]
		local _, _, icon = status_of(cv, me, c)
		local b = kit.button({ parent = win, x = LIST_X + LIST_W / 2, y = y, w = LIST_W, h = 58, text = "", group = "modal", style = c.id == chosen.id and "active" or "normal",
			on_click = function()
				S.leaf_page = 2  -- on a phone held upright: from the list to the power
				M.open(S, c.id, true)
			end })
		local dark = c.id == chosen.id
		kit.standard(b.node, { x = -LIST_W / 2 + 28, y = 0, w = 34, country = c })
		text(b.node, -LIST_W / 2 + 52, 10, 134, fmt.country(c), { font = "label", scale = 1, color = dark and theme.rgb(44, 20, 6) or theme.ink })
		local rel = api.relation(cv, me, c.id)
		local line = tab == "big" and F("cl.diplo.size", "%d cities · %s men", size[c.id][1], near(c.id) and fmt.int(size[c.id][2]) or "?") or F("cl.diplo.rel_short", "relations %s", fmt.signed(rel))
		text(b.node, -LIST_W / 2 + 52, -12, 134, line, { scale = 0.88, color = dark and theme.rgb(84, 48, 16) or (rel < 0 and theme.red_dark or theme.ink_soft) })
		kit.icon(b.node, LIST_W / 2 - 24, 0, 28, icon)
		y = y - ((tab or pages > 1) and 62 or 66)
	end
end

local function draw_info(S, cv, win, c)
	local me = cv.player_country
	local x, w = INFO_X, INFO_W
	local y = TOP - 8
	kit.standard(win, { x = x + 33, y = y - 21, w = 50, country = c })
	text(win, x + 80, y, w - 80, fmt.country(c), { font = "heading", scale = 0.86, color = theme.gold_soft })
	local gov = T("pol.gov." .. tostring(c.government), "")
	if gov ~= "" then text(win, x + 80, y - 26, w - 80, gov, { color = theme.ink_soft }) end
	local capital = api.province(cv, c.capital ~= 0 and c.capital or c.original_capital)
	if capital then
		text(win, x + 80, y - 47, w - 80, F("cl.diplo.capital", "Capital: %s", fmt.province(capital)) .. (c.minor and " · " .. T("cl.diplo.minor", "a small state") or ""), { color = theme.ink_soft })
	end
	y = y - 72
	if (c.faith or "") ~= "" then
		-- the people and its gods, and what that means for our relations
		local kin = c.kinship or 0
		text(win, x, y, w, F("cl.diplo.people", "Culture: %s · rites: %s", T("ui.culture." .. c.culture, c.culture), T("cl.diplo.faith." .. c.faith, c.faith))
			.. (kin ~= 0 and " · " .. F("cl.diplo.fame", "%s to relations", fmt.signed(kin)) or ""), { color = kin > 0 and theme.good or (kin < 0 and theme.red_dark or theme.ink_soft), scale = 0.94 })
		y = y - 22
	end
	if (c.ai_style or "") ~= "" then
		local about = fmt.capitalize(T("cl.style." .. c.ai_style, c.ai_style)) .. ": " .. T("cl.style." .. c.ai_style .. ".desc", "")
		local will = c.ambition or -1
		if will >= 65 then about = about .. " " .. T("cl.diplo.will.high", "The ruler is ambitious.")
		elseif will >= 0 and will <= 35 then about = about .. " " .. T("cl.diplo.will.low", "The ruler is cautious.") end
		if war_ui.of(cv, c.id) then about = fmt.capitalize(T("cl.style." .. c.ai_style, c.ai_style)) end
		local n = text(win, x, y + 6, w, about, { wrap = true, h = 60, scale = 0.96 })
		y = y - math.max(20, kit.text_height(n, w)) - 16
	end

	local caption, color, icon = status_of(cv, me, c)
	local war = war_ui.of(cv, c.id)
	if war then
		section(win, x, y, w, T("cl.war.title", "The course of the war"))
		y = war_ui.draw(S, cv, win, war, x, y - 27, w, text) - 7
	end
	section(win, x, y, w, T("cl.diplo.between", "Between us"))
	y = y - 30
	if war then
		-- the war says the rest
		local rel = api.relation(cv, me, c.id)
		text(win, x, y, 100, T("cl.diplo.relations", "Relations"), { color = theme.ink_soft })
		relation_bar(win, x + 104, y, w - 160, rel)
		text(win, x + w, y, 46, fmt.signed(rel), { pivot = gui.PIVOT_E, scale = 1.1, color = rel < 0 and theme.red_dark or (rel > 0 and theme.good or theme.ink) })
		y = y - 30
	else
	kit.icon(win, x + 11, y, 24, icon)
	text(win, x + 30, y, 170, fmt.capitalize(caption), { color = color, scale = 1.08 })
	local trade = api.trade_with(cv, me, c.id)
	if trade then
		kit.icon(win, x + 212, y, 24, "trade")
		text(win, x + 230, y, w - 230, F("cl.diplo.trade_until", "Trade until season %d", trade.end_season or 0), { color = theme.good })
	end
	y = y - 28
	local rel = api.relation(cv, me, c.id)
	text(win, x, y, 100, T("cl.diplo.relations", "Relations"), { color = theme.ink_soft })
	relation_bar(win, x + 104, y, w - 160, rel)
	text(win, x + w, y, 46, fmt.signed(rel), { pivot = gui.PIVOT_E, scale = 1.1, color = rel < 0 and theme.red_dark or (rel > 0 and theme.good or theme.ink) })
	y = y - 26
	if cv.diplomacy then
		local from = cv.coalition_from or 100
		text(win, x, y, w, F("cl.diplo.fear", "They fear us: %d · we fear them: %d (a coalition from %d)", c.fears_us or 0, c.feared or 0, from),
			{ color = (c.fears_us or 0) >= from and theme.red_dark or theme.ink_soft, scale = 0.94 })
		y = y - 28
	end
	y = y - 8
	end

	section(win, x, y, w, T("cl.diplo.state", "The state"))
	y = y - 28
	local cities = 0
	for _, p in ipairs(seen_map and seen_map.provinces or cv.provinces or {}) do
		if p.controller == c.id then cities = cities + 1 end
	end
	local men, power = strength(S, cv, c.id)
	local _, mine = strength(S, cv, me)
	local cells = {
		{ "city", T("cl.diplo.cities", "Cities"), tostring(cities) .. (near(c.id) and "" or "+") }, { "glory", T("cl.diplo.glory", "Glory"), fmt.int(c.glory or 0) },
		{ "recruits", T("cl.diplo.soldiers", "Soldiers"), near(c.id) and fmt.int(men) or "?" }, { "gold", T("cl.diplo.treasury", "Treasury"), near(c.id) and fmt.milli(c.gold_milli) or "?" },
	}
	for i, cell in ipairs(cells) do
		local cx, cy = x + ((i - 1) % 2) * (w / 2 + 6), y - math.floor((i - 1) / 2) * 27
		kit.icon(win, cx + 11, cy, 22, cell[1])
		text(win, cx + 28, cy, 100, cell[2], { color = theme.ink_soft })
		text(win, cx + w / 2 - 10, cy, 70, cell[3], { pivot = gui.PIVOT_E, scale = 1.05 })
	end
	y = y - 56
	if not c.eliminated then
		local verdict, tone = api.odds(mine, power)
		if not near(c.id) then verdict, tone = T("cl.fog.no_count", "Too far away to count their soldiers"), theme.ink_faint end
		kit.icon(win, x + 11, y, 22, "battle")
		text(win, x + 28, y, w - 28, verdict, { color = tone })
		y = y - 27
	end
	local ruler = politics_ui.holder(c, "ruler")
	if ruler then
		kit.icon(win, x + 11, y, 22, "capital")
		text(win, x + 28, y, w - 28, F("cl.diplo.ruler", "Ruler: %s", politics_ui.person_name(S, cv, c, ruler.house, ruler.name)) ..
			((cv.year or 0) ~= 0 and ", " .. F("cl.fam.years", "%d years", ruler.years) or "") .. ((c.regent or 0) ~= 0 and " · " .. T("cl.fam.regency", "regency") or ""))
		y = y - 21
		local about = politics_ui.army.trait_names(ruler)
		if (c.ruler_fame or 0) ~= 0 then about = about .. " · " .. F("cl.diplo.fame", "%s to relations", (c.ruler_fame > 0 and "+" or "") .. c.ruler_fame) end
		local gifted = false
		for _, key in ipairs(politics_ui.army.traits(ruler)) do
			gifted = gifted or politics_ui.army.trait_data(api.scenario_info(S, cv).politics, key).gift ~= nil
		end
		text(win, x + 28, y, w - 28, about, { color = gifted and theme.red_dark or theme.ink_soft, scale = 0.86 })
		y = y - 25
	end
	local wars = partners(cv, c.id, cv.wars, "a", "b", true)
	local allies = partners(cv, c.id, cv.alliances, "a", "b")
	local trades = partners(cv, c.id, cv.trades, "buyer", "seller", true)
	local rows = { { "war", wars, "cl.diplo.wars", "At war with: %s" }, { "alliance", allies, "cl.diplo.allies", "Allies: %s" } }
	if cv.diplomacy then
		local function one(id) local o = (id or 0) ~= 0 and api.country_by_id(cv, id) return o and fmt.country(o) or nil end
		local vassals = {}
		for _, o in ipairs(cv.countries or {}) do if o.overlord == c.id then vassals[#vassals + 1] = fmt.country(o) end end
		local shields = {}
		for _, g in ipairs(cv.guarantees or {}) do if g.of == c.id then shields[#shields + 1] = one(g.by) end end
		table.insert(rows, 1, { "war", one(c.coalition), "cl.diplo.coalition", "In a coalition against: %s" })
		table.insert(rows, 1, { "capital", one(c.overlord), "cl.diplo.lord", "Vassal of: %s" })
		rows[#rows + 1] = { "capital", #vassals > 0 and table.concat(vassals, ", ") or nil, "cl.diplo.vassals", "Vassals: %s" }
		rows[#rows + 1] = { "peace", partners(cv, c.id, cv.pacts, "a", "b"), "cl.diplo.pacts", "Pacts with: %s" }
		rows[#rows + 1] = { "fort", #shields > 0 and table.concat(shields, ", ") or nil, "cl.diplo.shields", "Protected by: %s" }
	end
	rows[#rows + 1] = { "march", partners(cv, c.id, cv.passages, "a", "b"), "cl.diplo.passages", "Open borders with: %s" }
	rows[#rows + 1] = { "fleet", (c.ships or 0) > 0 and tostring(c.ships) or nil, "cl.diplo.fleet", "Squadrons at sea: %s" }
	rows[#rows + 1] = { "trade", trades, "cl.diplo.trades", "Trades with: %s" }
	for _, row in ipairs(rows) do
		if row[2] and y > -H / 2 + 26 then
			kit.icon(win, x + 11, y, 22, row[1])
			text(win, x + 28, y, w - 28, F(row[3], row[4], row[2]), { color = theme.ink_soft })
			y = y - 25
		end
	end
end

local function draw_actions(S, cv, win, c)
	local x, w = ACT_X, ACT_W
	section(win, x, TOP, w, T("cl.diplo.actions", "What we can do"))
	local y = TOP - 40
	if c.eliminated or not api.planning(S) then
		text(win, x, y + 14, w, c.eliminated and T("cl.err.eliminated_country", "This power is gone") or T("cl.msg.not_planning", "Orders are given during planning"), { color = theme.ink_faint, wrap = true, h = 40 })
		return
	end
	local list = actions(S, cv, c)
	local step = #list > 10 and 46 or 50
	for _, a in ipairs(list) do
		local ok, err = api.preview_ok(S, a.kind, a.payload)
		local x0 = -w / 2 + 54
		if ok then
			local asking = a.confirm and S.diplo_confirm == c.id
			local b = kit.button({ parent = win, x = x + w / 2, y = y, w = w, h = step - 5, text = "", style = a.style or "normal", group = "modal", on_click = function()
				if a.confirm and not asking then
					S.diplo_confirm = c.id
					M.open(S, c.id)
				else
					S.diplo_confirm = nil
					if api.campaign.command(S, a.kind, a.payload, a.done) then M.open(S, c.id) end
				end
			end })
			kit.icon(b.node, -w / 2 + 28, 0, 30, a.icon)
			text(b.node, x0, 8, w - 66, asking and T("cl.diplo.war.sure", "Click again: it means war") or a.title, { font = "label", scale = 0.86 })
			text(b.node, x0, -9, w - 66, a.note, { scale = 0.8, color = theme.ink_soft })
		else
			-- the plate is translucent and nodes inherit that, so the text lies beside it, not in it
			kit.box({ parent = win, x = x + w / 2, y = y, w = w - 6, h = 40, image = "bar", slice = 7, color = theme.card })
			kit.icon(win, x + 28, y, 26, a.icon, vmath.vector4(1, 1, 1, 0.4))
			text(win, x + 54, y + 9, w - 66, a.title, { color = theme.ink_faint })
			text(win, x + 54, y - 10, w - 66, fmt.error_text(err), { color = theme.red_dark, scale = 0.84 })
		end
		y = y - step
	end
end

-- Opens the window on `focus_id`, on the power looked at last, or on an enemy.
function M.open(S, focus_id, same_page)
	local cv = api.cv_of(S)
	if not cv then return end
	local me = cv.player_country
	seen_map = S.map_cv
	local others = {}
	for _, c in ipairs(cv.countries or {}) do
		-- flags that wait for a revolt are not powers yet
		if c.id ~= me and known(c.id) and not (c.eliminated and api.scenario_info(S, cv).reserve[c.key]) then others[#others + 1] = c end
	end
	local chosen = api.country_by_id(cv, focus_id or S.diplo_focus or 0)
	if not chosen or chosen.id == me then
		chosen = others[1]
		for _, c in ipairs(others) do
			if api.at_war(cv, me, c.id) then chosen = c break end
		end
	end
	if not chosen then return end
	local tab, size
	if #others > PER_PAGE then
		tab, size = S.diplo_tab or "all", sizes(cv)
		if not same_page and focus_id then tab = "all" end  -- a power asked for is always in the list
		S.diplo_tab = tab
		others = chosen_by(cv, me, others, tab, size)
	end
	if not same_page then
		S.diplo_page = 1
		for i, c in ipairs(others) do
			if c.id == chosen.id then S.diplo_page = math.ceil(i / (tab and WITH_TABS or PER_PAGE)) end
		end
	end
	local quiet = S.diplo_open == S.modal_node and S.modal_node ~= nil
	if not quiet or S.diplo_focus ~= chosen.id then S.diplo_confirm = nil end
	S.diplo_focus = chosen.id
	local win = api.modal(S, W, H, T("cl.diplo.title", "Diplomacy"), "diplomacy", quiet, { page = focus_id and 2 or 1, pages = { { -W / 2 - 6, INFO_X - 12 }, { INFO_X - 14, ACT_X - 8 }, { ACT_X - 14, W / 2 + 4 } } })
	S.window = "diplomacy"
	S.diplo_open = S.modal_node
	local mine = api.player(cv)
	kit.icon(win, W / 2 - 220, H / 2 - 36, 26, "influence")
	text(win, W / 2 - 202, H / 2 - 36, 180, F("cl.diplo.influence", "Influence: %d", mine and mine.influence or 0), { scale = 1.1 })
	for _, x in ipairs({ INFO_X - 11, ACT_X - 11 }) do
		kit.box({ parent = win, x = x, y = -6, w = 1, h = H - 130, image = "white", color = theme.rule })
	end
	draw_list(S, cv, win, others, chosen, tab, size)
	draw_info(S, cv, win, chosen)
	draw_actions(S, cv, win, chosen)
	if kit.view.tall then return end
	kit.button({ id = "close", parent = win, x = LIST_X + LIST_W / 2, y = -H / 2 + 40, w = LIST_W, h = 44, text = T("cl.btn.close", "Close"), style = "dark", group = "modal", scale = 1.1,
		on_click = function() api.close(S) end })
end

return M
