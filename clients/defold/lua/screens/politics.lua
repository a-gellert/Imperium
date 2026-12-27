-- screens/politics.lua — the political side of the realm window: great houses, privileges, demands
-- and ambitions ("Houses"), the people and their offices ("People"), and the window of a political
-- event. Rules live in the core (campaign_politics.cpp); names and numbers come from the scenario.

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")
local fmt = require("lua.ui.fmt")
local tips = require("lua.ui.tips")
local l10n = require("lua.l10n")

local M = {}
local T, F = fmt.t, fmt.f
local api, ui -- helpers of campaign.lua and of realm.lua

function M.init(campaign_api, realm_ui) api, ui = campaign_api, realm_ui end

local GOOD, BAD = theme.good, theme.red_dark
local HOUSE_COLOR = { theme.rgb(170, 60, 44), theme.rgb(58, 104, 150), theme.rgb(196, 146, 52), theme.rgb(96, 128, 62), theme.rgb(120, 80, 150), theme.rgb(110, 90, 70) }
local INTEREST_ICON = { land = "farm", war = "war", trade = "trade", faith = "piety" }
local SKILL_ICON = { "battle", "gold", "piety", "embassy" }
local OFFICE_SKILL = { treasurer = 2, priest = 3, envoy = 4, general = 1, governor = 2 }

local function signed(v) return (v > 0 and "+" or "") .. tostring(v) end
local function politics(S, cv) return api.scenario_info(S, cv).politics end
local function by_lang(t) return t and (t[l10n.lang()] or t.en) end

local function country_data(S, cv, c)
	for _, d in ipairs(api.scenario_info(S, cv).countries or {}) do
		if d.key == c.key then return d end
	end
	return nil
end

-- `index` counts from 0, as in the core.
function M.house_name(S, cv, c, index)
	local d = country_data(S, cv, c)
	local h = d and d.houses and d.houses[index + 1]
	return h and by_lang(h.name) or "?"
end

local function first_name(S, cv, c, name)
	local names = by_lang((politics(S, cv).names or {})[c.culture])
	return names and #names > 0 and names[name % #names + 1] or "?"
end

function M.person_name(S, cv, c, house, name)
	return first_name(S, cv, c, name) .. " · " .. M.house_name(S, cv, c, house)
end

local function person_by_id(c, id)
	for _, p in ipairs(c.people or {}) do
		if p.id == id then return p end
	end
	return nil
end

function M.holder(c, office, target)
	for _, p in ipairs(c and c.people or {}) do
		if p.office == office and (target == nil or p.target == target) then return p end
	end
	return nil
end

local OUT_ORDER = {
	"glory", "gold", "grain", "concord", "influence", "favour", "rivals", "house_influence", "loyalty", "city_loyalty", "prosperity",
	"city_prosperity", "piety", "recruits", "ships", "authority", "reform_points", "command", "exhaustion", "death",
}
-- Gold in politics is scaled by the size of the state exactly as the core does it.
local function outcome_text(cv, me, o, other)
	local cities = 0
	for _, p in ipairs(cv.provinces or {}) do
		if p.owner == me.id then cities = cities + 1 end
	end
	local out = {}
	for _, k in ipairs(OUT_ORDER) do
		local v = o and o[k]
		if v and v ~= 0 then
			if k == "gold" then v = v > 0 and math.floor(v * (5 + cities) / 10) or -math.floor(-v * (5 + cities) / 10) end
			out[#out + 1] = k == "death" and T("cl.out.death", "death") or string.format(T("cl.out." .. k, k .. " %s"), (v > 0 and "+" or "") .. v)
		end
	end
	if o and other and (o.relation or 0) ~= 0 then
		out[#out + 1] = F("cl.out.relation", "%s relations: %s", (o.relation > 0 and "+" or "") .. o.relation, fmt.country(other))
	end
	if o and o.next then out[#out + 1] = T("cl.out.next", "and it will come back later") end
	return #out > 0 and table.concat(out, ", ") or T("cl.out.nothing", "nothing changes")
end

local function goal_of(list, key)
	for _, g in ipairs(list or {}) do
		if g.key == key then return g end
	end
	return nil
end

-- ---------------------------------------------------------------------- houses

local function privilege_picker(S, cv, realm, me, win, house)
	local pol = politics(S, cv)
	ui.heading(win, -526, 200, 1052, F("cl.pol.grant_to", "Which privilege for the house %s? It grows stronger and more loyal, the others envy it.", M.house_name(S, cv, me, house)))
	for i, p in ipairs(pol.privileges) do
		local col, row = (i - 1) % 2, math.floor((i - 1) / 2)
		local x, y = -526 + col * 532 + 262, 140 - row * 82
		local ok, err = api.preview_ok(S, "grant_privilege", { house = tostring(house), privilege = p.key })
		local b = kit.button({ parent = win, x = x, y = y, w = 520, h = 74, text = "", group = "modal", enabled = ok and api.planning(S), on_click = function()
			S.pol_grant = nil
			api.campaign.command(S, "grant_privilege", { house = tostring(house), privilege = p.key }, T("cl.pol.granted", "The house is grateful"))
			ui.open(S, "houses", true)
		end })
		ui.text(b.node, -246, 20, 400, T("pol.priv." .. p.key, p.key), { scale = 1.05 })
		ui.text(b.node, -246, -2, 490, ui.effects_text(p.effects), { color = theme.ink_soft, scale = 0.9 })
		ui.text(b.node, -246, -22, 490, ok and F("cl.pol.priv_house", "House: influence +%d, favour +%d", p.influence, p.favour) or fmt.error_text(err),
			{ color = ok and theme.ink_faint or BAD, scale = 0.84 })
	end
	ui.button(win, 440, 222, 170, 32, T("cl.btn.back", "Back"), "dark", true, function()
		S.pol_grant = nil
		ui.open(S, "houses", true)
	end)
end

-- What the scenario says about a house: its seat, claim, rival, friend, gift and old dream.
local function house_data(S, cv, me, index)
	local d = country_data(S, cv, me)
	return d and d.houses and d.houses[index + 1] or {}
end

local function house_by_key(S, cv, me, key)
	local d = country_data(S, cv, me)
	for i, h in ipairs(d and d.houses or {}) do
		if h.key == key then return M.house_name(S, cv, me, i - 1), i end
	end
	return nil
end

-- "hold Gades and Ebusus", "5 flourishing towns": an old dream in words.
local function dream_text(S, cv, dream)
	if not dream then return "" end
	if dream.type == "own" then
		local by, names = {}, {}
		for _, p in ipairs(cv.provinces or {}) do by[p.key] = p end
		for _, k in ipairs(dream.list or {}) do names[#names + 1] = by[k] and fmt.province(by[k]) or k end
		return F(#names == 1 and "cl.dream.own1" or "cl.dream.own", "hold %s", table.concat(names, T("cl.dream.and", " and ")))
	elseif dream.type == "build" then
		return F("cl.dream.build", "%s: %d levels in all cities", fmt.building(dream.param), dream.count or 1)
	end
	return F("cl.dream." .. dream.type, dream.type .. " %d", dream.count or 1)
end
M.dream_text = dream_text

-- Where the favour is heading and why; nil for a campaign saved before the houses had moods.
local function mood_of(h)
	local sum = 0
	for _, part in ipairs(h.mood or {}) do sum = sum + part.value end
	return #(h.mood or {}) > 0 and math.max(0, math.min(100, sum)) or nil
end

local function house_card(S, cv, me, win, h, index, x, w)
	local pol = politics(S, cv)
	local data = house_data(S, cv, me, index)
	local top, bottom = 160, -252
	ui.card(win, x + w / 2, (top + bottom) / 2, w, top - bottom, (h.plot or 0) > 0 and theme.rgb(200, 60, 40, 0.3) or nil)
	local L, W = x + 12, w - 24
	kit.box({ parent = win, x = x + 22, y = top - 24, w = 26, h = 30, image = "shield", color = HOUSE_COLOR[index + 1] })
	ui.text(win, x + 42, top - 16, w - 84, M.house_name(S, cv, me, index), { font = "heading", scale = 0.62 })
	ui.text(win, x + 42, top - 36, w - 84, T("pol.interest." .. h.interest, h.interest) ..
		((h.loan_milli or 0) > 0 and " · " .. F("cl.pol.creditor", "we owe %s", fmt.milli(h.loan_milli)) or ""), { color = (h.loan_milli or 0) > 0 and BAD or theme.ink_soft, scale = 0.86 })
	kit.icon(win, x + w - 24, top - 24, 28, INTEREST_ICON[h.interest] or "influence")
	local y = top - 52
	local tale = by_lang(data.tale)
	if tale then
		local t = ui.text(win, L, y, W, tale, { color = theme.ink_soft, scale = 0.8, wrap = true, h = 66 })
		y = y - math.min(66, kit.text_height(t, W)) - 14
	else
		y = y - 12
	end
	-- influence and favour, with the way the favour is going
	local function gauge(label, value, color, tail, tail_color)
		ui.text(win, L, y, 92, label, { color = theme.ink_soft, scale = 0.86 })
		local right = tail and 66 or 30
		ui.bar(win, L + 96, y, W - 100 - right, value / 100, color)
		ui.text(win, x + w - 12, y, right, tail or tostring(value), { pivot = gui.PIVOT_E, color = tail_color, scale = 0.94 })
		y = y - 20
	end
	gauge(T("cl.pol.influence", "Influence"), h.influence, theme.rgb(150, 126, 190))
	local goes = mood_of(h)
	local arrow = goes and goes ~= h.favour
	gauge(T("cl.pol.favour", "Favour"), h.favour, h.favour >= 60 and theme.green or (h.favour >= 30 and theme.gold or theme.red),
		arrow and string.format("%d → %d", h.favour, goes) or nil, arrow and (goes > h.favour and GOOD or BAD) or nil)
	if goes then
		tips.area({ parent = win, x = x + w / 2, y = y + 20, w = w, h = 20, group = "modal" }, function()
			local rows = {}
			for _, part in ipairs(h.mood) do
				if part.key ~= "base" then rows[#rows + 1] = { T("cl.mood." .. part.key, part.key), signed(part.value), good = part.value > 0 } end
			end
			return { title = F("cl.mood.title", "Favour %d, heading for %d", h.favour, goes), rows = rows, note = T("cl.mood.note", "It moves by no more than 3 a turn.") }
		end)
	end
	y = y - 2
	-- what the house does for the state right now
	local interest = goal_of(pol.interests, h.interest)
	local gifts = {}
	for k, v in pairs(interest and interest.effects or {}) do gifts[k] = v * (h.influence >= 45 and 2 or 1) end
	for k, v in pairs(data.perk or {}) do gifts[k] = (gifts[k] or 0) + v end
	local content = h.content == nil and h.favour >= 60 or h.content == true
	local mood, color = F("cl.pol.would_give", "Content houses give: %s", ui.effects_text(gifts)), theme.ink_faint
	if (h.plot or 0) > 0 then mood, color = F("cl.pol.plot", "Plotting! Strife in %d season(s)", 4 - h.plot), theme.red
	elseif content then mood, color = F("cl.pol.supports", "Supports: %s", ui.effects_text(gifts)), GOOD
	elseif h.favour < 30 then mood, color = T("cl.pol.harms", "Hinders the state"), BAD end
	local mt = ui.text(win, L, y + 6, W, mood, { color = color, scale = 0.82, wrap = true, h = 34 })
	y = y + 6 - math.max(15, math.min(34, kit.text_height(mt, W))) - 12
	-- the post they claim, the city of their fathers, who is with them and who against
	local function fact(icon, str, col, on_click)
		kit.icon(win, L + 8, y, 17, icon)
		ui.text(win, L + 22, y, W - 24, str, { scale = 0.84, color = col or theme.ink_soft })
		if on_click then kit.button({ parent = win, x = x + w / 2, y = y, w = w - 8, h = 20, text = "", group = "modal", style = "ghost", on_click = on_click }) end
		y = y - 20
	end
	if data.office then
		local state = h.claim == 1 and T("cl.claimed.own", "theirs") or h.claim == -1 and T("cl.claimed.rival", "a rival has it!") or T("cl.claimed.none", "not theirs")
		fact(({ general = "battle", treasurer = "gold", priest = "piety", envoy = "embassy", governor = "capital" })[data.office] or "influence",
			F("cl.pol.claims", "Claim: %s — %s", T("cl.claim_of." .. data.office, data.office), state), h.claim == 1 and GOOD or h.claim == -1 and BAD or nil, function()
				S.pol_house = index
				ui.open(S, "people", true)
			end)
	end
	if (h.seat or 0) > 0 and data.seat then
		local home = api.province(cv, h.seat)
		local lost = home and home.owner ~= me.id
		fact("city", F("cl.pol.seat", "Home: %s", home and fmt.province(home) or "?") .. (lost and " · " .. T("cl.pol.seat_lost", "lost!") or ""), lost and BAD or nil, function()
			api.close(S)
			api.campaign.select_province(S, h.seat)
		end)
	end
	local rival, friend = data.rival and house_by_key(S, cv, me, data.rival), data.friend and house_by_key(S, cv, me, data.friend)
	if rival or friend then
		local with, against = friend and F("cl.pol.friend", "with %s", friend), rival and F(friend and "cl.pol.rival" or "cl.pol.rival_only", "against %s", rival)
		fact("alliance", with and against and with .. ", " .. against or with or against)
	end
	-- the old dream
	if data.dream and (h.dream_goal or 0) > 0 then
		local str = h.fulfilled and F("cl.pol.dream_done", "The dream has come true: %s", dream_text(S, cv, data.dream)) or F("cl.pol.dream", "Dream: %s (%d/%d)", dream_text(S, cv, data.dream), math.min(h.dream or 0, h.dream_goal), h.dream_goal)
		kit.icon(win, L + 8, y - 1, 17, "glory", not h.fulfilled and vmath.vector4(1, 1, 1, 0.6) or nil)
		local dt = ui.text(win, L + 22, y + 8, W - 24, str, { scale = 0.82, color = h.fulfilled and GOOD or theme.gold_soft, wrap = true, h = 34 })
		y = y - math.max(20, math.min(34, kit.text_height(dt, W - 24)) + 6)
	end
	-- what they ask for now
	local d = me.demand
	if d and (d.key or "") ~= "" and (me.demand_house or 0) == index then
		local left = math.max(0, (me.demand_until or 0) - cv.season)
		kit.box({ parent = win, x = x + w / 2, y = y - 9, w = w - 12, h = 40, image = "bar", slice = 7, color = theme.rgb(196, 62, 44, 0.32) })
		ui.text(win, L + 4, y, W - 8, F("cl.pol.asks", "Demands: %s", T("pol.demand." .. d.key, d.key)), { scale = 0.86, color = theme.cream })
		ui.text(win, L + 4, y - 17, W - 8, F("cl.pol.asks_when", "%d/%d · %d {turn|turns} left", math.min(d.progress or 0, d.count or 1), d.count or 1, left), { scale = 0.8, color = left <= 2 and BAD or theme.ink_soft })
		local goal = goal_of(pol.demands, d.key)
		tips.area({ parent = win, x = x + w / 2, y = y - 9, w = w - 12, h = 40, group = "modal" }, function()
			return { title = T("pol.demand." .. d.key, d.key), rows = { { T("cl.pol.if_done", "Fulfilled"), "", good = true } }, note = outcome_text(cv, me, goal and goal.reward) .. ". " .. T("cl.pol.demand_fail", "Ignored: favour −15") }
		end)
		y = y - 42
	end
	for _, key in ipairs(h.privileges or {}) do
		if y < bottom + 46 then break end
		kit.icon(win, L + 8, y, 16, "law")
		ui.text(win, L + 22, y, W - 50, T("pol.priv." .. key, key), { scale = 0.84 })
		local ok = api.preview_ok(S, "revoke_privilege", { house = tostring(index), privilege = key })
		kit.button({ parent = win, x = x + w - 24, y = y, w = 26, h = 20, text = "", icon = "cross", group = "modal", enabled = ok and api.planning(S), on_click = function()
			if api.campaign.command(S, "revoke_privilege", { house = tostring(index), privilege = key }, T("cl.pol.revoked", "Taken back: concord −8, the house is furious")) then ui.open(S, "houses", true) end
		end })
		y = y - 21
	end
	local can = api.planning(S)
	local election = (me.next_election or 0) > 0
	ui.button(win, election and x + w * 0.27 or x + w / 2, bottom + 22, election and w * 0.48 or w - 24, 30, T("cl.pol.grant", "Privilege"), "normal", can and #(h.privileges or {}) < 2, function()
		S.pol_grant = index
		ui.open(S, "houses", true)
	end)
	if election then
		local backed = me.backed_house == index
		local ok = backed or api.preview_ok(S, "back_house", { house = tostring(index) })
		ui.button(win, x + w * 0.755, bottom + 22, w * 0.44, 30, T("cl.pol.back", "Back it"), backed and "active" or "normal", ok and can, function()
			if not backed and api.campaign.command(S, "back_house", { house = tostring(index) }, T("cl.pol.backed", "You back this house at the elections (5 influence)")) then ui.open(S, "houses", true) end
		end)
	end
end

-- The second page: grand ambitions of the state and the old dreams of its houses.
local function goals_page(S, cv, me, win)
	local pol = politics(S, cv)
	ui.heading(win, -526, 160, 510, F("cl.pol.ambitions", "Grand ambitions · achieved: %d", #(me.ambitions_done or {})))
	local y = 128
	for _, a in ipairs(me.ambitions or {}) do
		local goal = goal_of(pol.ambitions, a.key)
		ui.card(win, -271, y - 18, 510, 62)
		kit.icon(win, -502, y - 18, 34, "glory")
		ui.text(win, -474, y - 4, 380, T("pol.amb." .. a.key, a.key), { scale = 0.98 })
		ui.text(win, -26, y - 4, 60, string.format("%d/%d", math.min(a.progress, a.count), a.count), { pivot = gui.PIVOT_E })
		ui.bar(win, -474, y - 22, 180, math.min(1, a.progress / math.max(1, a.count)), theme.gold)
		ui.text(win, -282, y - 22, 256, outcome_text(cv, me, goal and goal.reward), { color = GOOD, scale = 0.84 })
		y = y - 72
	end
	for i, key in ipairs(me.ambitions_done or {}) do
		if y < -220 then break end
		kit.icon(win, -510, y, 18, "check")
		ui.text(win, -494, y, 470, T("pol.amb." .. key, key), { scale = 0.86, color = theme.ink_soft })
		y = y - 22
	end
	ui.heading(win, 16, 160, 510, T("cl.pol.dreams", "What the houses dream of"))
	y = 128
	for i, h in ipairs(me.houses or {}) do
		local data = house_data(S, cv, me, i - 1)
		if data.dream then
			ui.card(win, 271, y - 18, 510, 62)
			kit.box({ parent = win, x = 40, y = y - 18, w = 26, h = 30, image = "shield", color = HOUSE_COLOR[i] })
			ui.text(win, 66, y - 4, 390, M.house_name(S, cv, me, i - 1) .. ": " .. dream_text(S, cv, data.dream), { scale = 0.98 })
			if h.fulfilled then kit.icon(win, 506, y - 6, 20, "check") else ui.text(win, 516, y - 4, 60, string.format("%d/%d", math.min(h.dream or 0, h.dream_goal or 1), h.dream_goal or 1), { pivot = gui.PIVOT_E }) end
			ui.text(win, 66, y - 23, 440, h.fulfilled and T("cl.pol.grateful", "The house will never forget it") or T("cl.pol.dream_gives", "favour +30, glory +8, concord +6, and the house is loyal for good"), { scale = 0.84, color = h.fulfilled and GOOD or theme.ink_soft })
			y = y - 72
		end
	end
	ui.text(win, 16, y - 4, 510, T("cl.pol.dream_hint", "A dream has no term. A house that has got what it wanted asks for less and gives its gift more readily."), { color = theme.ink_soft, scale = 0.86, wrap = true, h = 40 })
end

function M.houses(S, cv, realm, me, win)
	if S.pol_grant then return privilege_picker(S, cv, realm, me, win, S.pol_grant) end
	local pol = politics(S, cv)
	-- the state
	local ruler = M.holder(me, "ruler")
	ui.text(win, -526, 212, 400, T("pol.gov." .. (me.government or ""), me.government or ""), { scale = 1.02 })
	local when = (me.next_election or 0) > 0 and F("cl.pol.election_in", "elections in %d season(s)", math.max(0, me.next_election - cv.season)) or T("cl.pol.for_life", "rules for life")
	local leaders = pol.leaders ~= nil
	ui.text(win, -526, 190, 400, (ruler and F("cl.pol.ruler", "%s rules, %s", M.person_name(S, cv, me, ruler.house, ruler.name), when) or when) ..
		(leaders and " · " .. F("cl.pol.authority_short", "authority %d", me.authority or 0) or ""), { color = theme.ink_soft })
	if (cv.year or 0) ~= 0 and (me.next_election or 0) == 0 then
		local heir = person_by_id(me, me.heir or 0)
		ui.button(win, -14, 212, 210, 24, heir and F("cl.fam.heir_short", "Heir: %s, %d", first_name(S, cv, me, heir.name), heir.years) or T("cl.fam.no_heir_short", "No heir!"),
			heir and "normal" or "dark", true, function()
				S.pol_family, S.pol_person = true, heir and heir.id or nil
				ui.open(S, "people", true)
			end)
	end
	local concord = me.concord or 0
	ui.text(win, 104, 212, 220, F("cl.pol.concord", "Concord %d of 100", concord), { scale = 1.02, color = concord < 30 and BAD or nil })
	ui.bar(win, 104, 190, 214, concord / 100, concord >= 75 and theme.green or (concord >= 30 and theme.gold or theme.red))
	local ok_games = api.preview_ok(S, "hold_games", {})
	local wait = (me.games_ready or 0) > cv.season and F("cl.pol.games_wait", "Games: in %d season(s)", me.games_ready - cv.season)
	ui.button(win, 434, 212, 184, 30, wait or F("cl.pol.games", "Games: %d gold", math.floor((me.games_cost_milli or 0) / 1000)), "normal", ok_games and api.planning(S), function()
		if api.campaign.command(S, "hold_games", {}, T("cl.pol.games_done", "The people cheer: concord +10")) then ui.open(S, "houses", true) end
	end, "glory")
	for i, title in ipairs({ T("cl.pol.tab_houses", "Houses"), T("cl.pol.tab_goals", "Goals") }) do
		local on = (i == 2) == (S.pol_goals == true)
		ui.button(win, 342 + i * 61, 181, 118 / 2, 24, title, on and "active" or "normal", true, function()
			S.pol_goals = i == 2
			ui.open(S, "houses", true)
		end, nil, i == 2 and "tab_goals" or nil)
	end
	if S.pol_goals then return goals_page(S, cv, me, win) end
	local n = #(me.houses or {})
	local gap = 10
	local w = (1052 - (n - 1) * gap) / math.max(1, n)
	for i, h in ipairs(me.houses or {}) do house_card(S, cv, me, win, h, i - 1, -526 + (i - 1) * (w + gap), w) end
end

-- ---------------------------------------------------------------------- people

local traits_card, ruler_card, family_card -- below

local function office_text(S, cv, p)
	if p.office == "ruler" then
		for _, a in ipairs(cv.armies or {}) do
			if a.id == p.lead then return F("cl.office.ruler_leads", "Ruler, leads: %s", fmt.army(a, a.id)) end
		end
	end
	if p.office == "general" then
		for _, a in ipairs(cv.armies or {}) do
			if a.id == p.target then return F("cl.office.general_of", "General: %s", fmt.army(a, a.id)) end
		end
	elseif p.office == "governor" then
		local pr = api.province(cv, p.target)
		if pr then return F("cl.office.governor_of", "Governor: %s", fmt.province(pr)) end
	end
	return T("cl.office." .. p.office, p.office)
end

-- What every trait of a man gives: to the army he leads and to the state while he is in power.
function traits_card(pol, p, win, x, y, w)
	for _, key in ipairs(M.army.traits(p)) do
		local t = M.army.trait_data(pol, key)
		local parts = {}
		local skills = {}
		for i, v in ipairs(t.skills or {}) do
			if v ~= 0 then skills[#skills + 1] = signed(v) .. " " .. string.lower(T("cl.skill.short." .. i, tostring(i))) end
		end
		if #skills > 0 then parts[#parts + 1] = table.concat(skills, ", ") end
		local war = M.army.war_text(t.war)
		if war ~= "" then parts[#parts + 1] = F("cl.trait.war", "in war: %s", war) end
		if t.effects and next(t.effects) then parts[#parts + 1] = F("cl.trait.state", "in power: %s", ui.effects_text(t.effects)) end
		if p.office == "ruler" and (t.authority or 0) ~= 0 then parts[#parts + 1] = F("cl.trait.authority", "authority %s", signed(t.authority)) end
		ui.text(win, x, y, w, T("pol.trait." .. key, key), { scale = 0.94, color = theme.gold_soft })
		if t.gift then -- a gift is told in words, its long list of numbers waits under the cursor
			ui.text(win, x, y - 9, w, T("pol.trait." .. key .. ".text", ""), { color = theme.ink_soft, scale = 0.8, wrap = true, h = 48 })
			tips.area({ parent = win, x = x + w / 2, y = y - 24, w = w, h = 64, group = "modal" }, function()
				return { title = T("pol.trait." .. key, key), note = table.concat(parts, " · ") }
			end)
			y = y - 70
		else
			ui.text(win, x, y - 9, w, table.concat(parts, " · "), { color = theme.ink_soft, scale = 0.8, wrap = true, h = 30 })
			y = y - 54
		end
	end
	return y
end

-- The ruler: his authority, what he gives to the state right now, and the army he may lead himself.
function ruler_card(S, cv, me, p, win, x, y, w)
	if not politics(S, cv).leaders then
		ui.text(win, x, y, w, T("cl.people.ruler_hint", "The ruler takes no other office."), { color = theme.ink_soft, wrap = true, h = 40 })
		return
	end
	if (me.regent or 0) ~= 0 then
		local regent = person_by_id(me, me.regent)
		ui.text(win, x, y, w, F("cl.fam.regent_rules", "%s rules as regent for %d more {year|years}. A regent does not declare war.",
			regent and first_name(S, cv, me, regent.name) or "?", math.max(1, ((politics(S, cv).generations or {}).adult or 16) - p.years)), { color = BAD, scale = 0.86, wrap = true, h = 34 })
		y = y - 48
	end
	local v, target, parts = me.authority or 0, 0, {}
	for _, e in ipairs(me.authority_parts or {}) do
		target = target + e.value
		if e.key ~= "base" then parts[#parts + 1] = T("cl.auth." .. e.key, e.key) .. " " .. signed(e.value) end
	end
	target = math.max(0, math.min(100, target))
	ui.text(win, x, y, 190, v == target and F("cl.auth.title", "Authority %d", v) or F("cl.auth.moving", "Authority %d, moving to %d", v, target), { scale = 0.98 })
	ui.bar(win, x + 200, y, w - 200, v / 100, v >= 60 and theme.green or (v >= 30 and theme.gold or theme.red))
	ui.text(win, x, y - 10, w, table.concat(parts, ", "), { color = theme.ink_faint, scale = 0.8, wrap = true, h = 30 })
	y = y - 46
	ui.text(win, x, y, w, F("cl.auth.gives", "He gives the state: %s", ui.effects_text(me.ruler_effects)), { scale = 0.84, wrap = true, h = 46, color = theme.ink_soft })
	y = y - 48
	if (me.regent or 0) ~= 0 then return end
	local lead = me.ruler_army or 0
	ui.heading(win, x, y, w, T("cl.people.lead", "Lead an army himself (taxes are worse meanwhile)"))
	y = y - 26
	local list = { { 0, T("cl.people.at_home", "Rule from the capital") } }
	for _, a in ipairs(cv.armies or {}) do
		if a.alive and a.country == me.id then list[#list + 1] = { a.id, fmt.army(a, a.id) } end
	end
	for i, o in ipairs(list) do
		local col, row = (i - 1) % 2, math.floor((i - 1) / 2)
		local by = y - row * 27
		if by < -238 then break end
		ui.button(win, x + w * (0.25 + 0.5 * col), by, w / 2 - 6, 24, o[2], lead == o[1] and "active" or "normal", api.planning(S), function()
			if lead == o[1] then return end
			local payload = { person = tostring(p.id), office = o[1] == 0 and "none" or "general", target = tostring(o[1]) }
			if api.campaign.command(S, "appoint", payload) then ui.open(S, "people", true) end
		end)
	end
end

-- Who a person is to the ruler, and what the crown would cost him.
local GRADE_COLOR = { strong = GOOD, normal = theme.gold_soft, weak = BAD }

local function kin_text(S, cv, me, p)
	if (p.parent or 0) == 0 then return nil end
	return F("cl.fam.child_of", "child of %s", first_name(S, cv, me, p.parent_name or 0))
end

-- A member of a family: the claim of the heir, orders about the succession, a teacher for a child.
function family_card(S, cv, me, p, win, x, y, w)
	local ruler = M.holder(me, "ruler")
	local hereditary = (me.next_election or 0) == 0
	local function order(kind, payload, done)
		payload.person = tostring(p.id)
		if api.campaign.command(S, kind, payload, done) then ui.open(S, "people", true) end
	end
	if hereditary and ruler and p.house == ruler.house and p.id ~= ruler.id then
		if p.id == me.heir then
			local claim, parts = me.claim or 0, {}
			for _, e in ipairs(me.claim_parts or {}) do parts[#parts + 1] = T("cl.claim." .. e.key, e.key) .. " " .. signed(e.value) end
			ui.text(win, x, y, 190, F("cl.fam.claim", "Heir. Claim %d: %s", claim, T("cl.claim.grade." .. (me.claim_grade or ""), me.claim_grade or "")), { scale = 0.98 })
			ui.bar(win, x + 200, y, w - 200, claim / 100, me.claim_grade == "strong" and theme.green or (me.claim_grade == "normal" and theme.gold or theme.red))
			ui.text(win, x, y - 10, w, table.concat(parts, ", "), { color = theme.ink_faint, scale = 0.8, wrap = true, h = 30 })
			ui.text(win, x, y - 40, w, T("cl.claim.means." .. (me.claim_grade or ""), ""), { color = GRADE_COLOR[me.claim_grade] or theme.ink_soft, scale = 0.84, wrap = true, h = 32 })
			y = y - 78
		elseif p.barred then
			ui.text(win, x, y, w, T("cl.fam.barred", "Disinherited: will never rule."), { color = BAD, scale = 0.9 })
			y = y - 28
		end
		if not p.barred then
			local ok_heir, err = api.preview_ok(S, "name_heir", { person = tostring(p.id) })
			local ok_bar, err_bar = api.preview_ok(S, "disinherit", { person = tostring(p.id) })
			local half = w / 2 - 4
			if p.id ~= me.heir then
				ui.button(win, x + half / 2, y - 6, half, 32, T("cl.fam.name", "Name heir: 5 influence"), "normal", ok_heir and api.planning(S), function()
					order("name_heir", {}, T("cl.fam.named", "The council swears to the new heir"))
				end, "influence")
			end
			ui.button(win, x + w - half / 2, y - 6, half, 32, T("cl.fam.disinherit", "Disinherit: authority −10"), "dark", ok_bar and api.planning(S), function()
				order("disinherit", {}, T("cl.fam.disinherited", "He is no longer of the line"))
			end)
			local why = (not ok_heir and p.id ~= me.heir and fmt.error_text(err)) or (not ok_bar and fmt.error_text(err_bar)) or nil
			if why then ui.text(win, x, y - 32, w, why, { color = BAD, scale = 0.82 }) end
			y = y - 52
		end
	end
	if p.minor then
		ui.heading(win, x, y, w, F("cl.fam.teach", "A teacher: +1 to a skill at the age of 16 · %d gold", cv.teach_gold or 0))
		y = y - 28
		local keys = { "command", "stewardship", "zeal", "charm" }
		for i, key in ipairs(keys) do
			local mine = p.teaching == key
			local ok = mine or api.preview_ok(S, "teach_heir", { person = tostring(p.id), skill = key })
			local col, row = (i - 1) % 2, math.floor((i - 1) / 2)
			ui.button(win, x + w * (0.25 + 0.5 * col), y - row * 32, w / 2 - 6, 28, T("cl.skill." .. i, key), mine and "active" or "normal", ok and api.planning(S), function()
				if not mine then order("teach_heir", { skill = key }, T("cl.fam.taught", "A teacher has been found")) end
			end, SKILL_ICON[i])
		end
	elseif not hereditary or not ruler or p.house ~= ruler.house then
		ui.text(win, x, y, w, T("cl.fam.grown", "Grown up: offices are given on the first page."), { color = theme.ink_soft, scale = 0.88, wrap = true, h = 34 })
	end
end

function M.people(S, cv, realm, me, win)
	local list = {}
	local ruler = M.holder(me, "ruler")
	local calendar = (cv.year or 0) ~= 0
	local family = calendar and S.pol_family
	local hereditary = (me.next_election or 0) == 0
	for _, p in ipairs(me.people or {}) do
		-- the first page: everybody who may hold an office; the second: the ruling house and children of the others
		local dynasty = hereditary and ruler and p.house == ruler.house
		if family and (p.minor or dynasty) or not family and (not p.minor or p.office == "ruler") then list[#list + 1] = p end
		if p.office == "ruler" and (me.ruler_army or 0) ~= 0 then p.lead = me.ruler_army end
	end
	table.sort(list, function(a, b)
		if a.house ~= b.house then
			if family and ruler and (a.house == ruler.house) ~= (b.house == ruler.house) then return a.house == ruler.house end
			return a.house < b.house
		end
		return a.id < b.id
	end)
	if calendar then
		for i, title in ipairs({ T("cl.fam.tab_people", "Offices"), T("cl.fam.tab_family", "Heirs and children") }) do
			local on = (i == 2) == (family and true or false)
			ui.button(win, -526 + (i == 1 and 45 or 163), 212, i == 1 and 90 or 140, 26, title, on and "active" or "normal", true, function()
				S.pol_family, S.pol_person = i == 2, i == 2 and me.heir or nil
				ui.open(S, "people", true)
			end)
		end
	end
	local function in_list(id)
		for _, p in ipairs(list) do
			if p.id == id then return p end
		end
	end
	if S.pol_house then
		for _, p in ipairs(list) do if p.house == S.pol_house and p.office ~= "ruler" then S.pol_person = p.id break end end
		S.pol_house = nil
	end
	local sel = in_list(S.pol_person or 0) or (family and in_list(me.heir or 0)) or (not family and ruler) or list[1]
	if not sel then
		ui.text(win, -526, 170, 500, T("cl.fam.none", "No children in any house yet."), { color = theme.ink_soft })
		return
	end
	-- the list
	local x0 = -526
	for i, icon in ipairs(SKILL_ICON) do kit.icon(win, x0 + 352 + (i - 1) * 34, 210, 20, icon) end
	ui.text(win, x0 + (calendar and 266 or 250), 210, 60, T("cl.people.years", "Age"), { color = theme.ink_faint, scale = 0.84, pivot = gui.PIVOT_E })
	local step = math.min(25, 440 / math.max(1, #list))
	local y = 188
	for _, p in ipairs(list) do
		local dark = p.id == sel.id and theme.rgb(44, 20, 6) or nil  -- on the golden row
		local b = kit.button({ parent = win, x = x0 + 330, y = y, w = 664, h = step - 2, text = "", group = "modal", style = p.id == sel.id and "active" or "normal", on_click = function()
			S.pol_person = p.id
			ui.open(S, "people", true)
		end })
		kit.box({ parent = b.node, x = -318, y = 0, w = 13, h = 15, image = "shield", color = HOUSE_COLOR[p.house + 1] })
		ui.text(b.node, -304, 0, 190, M.person_name(S, cv, me, p.house, p.name), { scale = 0.88, color = dark })
		for i = 2, #(p.traits or {}) do kit.box({ parent = b.node, x = -112 + (i - 2) * 9, y = 0, w = 6, h = 6, image = "circle", color = dark or theme.gold }) end
		ui.text(b.node, -80, 0, 30, tostring(p.years), { scale = 0.88, pivot = gui.PIVOT_E, color = dark or (p.years >= 60 and BAD or theme.ink_soft) })
		for i, v in ipairs(p.skills or {}) do
			ui.text(b.node, 22 + (i - 1) * 34, 0, 20, tostring(v), { scale = 0.92, pivot = gui.PIVOT_CENTER, color = dark or (v >= 5 and GOOD or (v <= 1 and theme.ink_faint or theme.ink)) })
		end
		local role = office_text(S, cv, p)
		if family and p.office ~= "ruler" then
			role = p.id == me.heir and T("cl.fam.heir", "Heir") or (p.barred and T("cl.fam.barred_short", "disinherited")) or kin_text(S, cv, me, p) or role
		elseif p.id == me.regent then
			role = T("cl.fam.regent", "Regent")
		end
		ui.text(b.node, 150, 0, 176, role, { scale = 0.82, color = dark or (family and p.id == me.heir and theme.gold_soft) or (p.office == "none" and theme.ink_faint or theme.ink_soft) })
		y = y - step
	end

	-- the chosen one
	local x, w = 158, 368
	local pol = politics(S, cv)
	ui.card(win, x + w / 2, -14, w, 470)
	kit.box({ parent = win, x = x + 38, y = 190, w = 58, h = 58, image = "coin_" .. ((sel.id or 1) % 8 + 1) })
	ui.text(win, x + 74, 204, w - 86, M.person_name(S, cv, me, sel.house, sel.name), { font = "heading", scale = 0.62 })
	local about = office_text(S, cv, sel) .. " · " .. F("cl.people.age", "age %d · victories %d", sel.years, sel.victories or 0)
	if family then about = F("cl.fam.years", "%d years", sel.years) .. (kin_text(S, cv, me, sel) and " · " .. kin_text(S, cv, me, sel) or "") .. (sel.minor and "" or " · " .. office_text(S, cv, sel)) end
	ui.text(win, x + 74, 184, w - 86, about, { color = theme.ink_soft, scale = 0.92 })
	local house = me.houses[sel.house + 1]
	ui.text(win, x + 74, 167, w - 86, F("cl.people.house", "House: influence %d, favour %d", house.influence, house.favour), { color = theme.ink_soft, scale = 0.84 })
	for i, icon in ipairs(SKILL_ICON) do
		local sx = x + 14 + ((i - 1) % 2) * 176
		local sy = 142 - math.floor((i - 1) / 2) * 20
		kit.icon(win, sx + 8, sy, 17, icon)
		ui.text(win, sx + 22, sy, 150, string.format("%s %d", T("cl.skill." .. i, icon), sel.skills[i] or 0), { scale = 0.9 })
	end
	local oy = traits_card(pol, sel, win, x + 14, 98, w - 28)
	if family and sel.office ~= "ruler" then return family_card(S, cv, me, sel, win, x + 14, oy, w - 28) end
	if sel.office == "ruler" then return ruler_card(S, cv, me, sel, win, x + 14, oy, w - 28) end
	ui.heading(win, x + 14, oy, w - 28, T("cl.people.appoint", "Appoint (whoever leaves an office is offended)"))
	local options = { { "treasurer" }, { "priest" }, { "envoy" } }
	for _, a in ipairs(cv.armies or {}) do
		if a.alive and a.country == me.id then options[#options + 1] = { "general", a.id, fmt.army(a, a.id) } end
	end
	for _, p in ipairs(cv.provinces or {}) do
		if p.owner == me.id and p.controller == me.id then options[#options + 1] = { "governor", p.id, fmt.province(p) } end
	end
	oy = oy - 25
	local shown, most = 0, math.max(4, math.floor((oy + 232) / 25))
	local page = S.pol_page or 0
	if page * most >= #options then page = 0 end
	for i = page * most + 1, math.min(#options, (page + 1) * most) do
		local o = options[i]
		local now = M.holder(me, o[1], o[2] or 0)
		local mine = now and now.id == sel.id
		local label = o[3] and F("cl.office." .. o[1] .. "_of", "%s", o[3]) or T("cl.office." .. o[1], o[1])
		ui.button(win, x + 100, oy, 176, 22, label, mine and "active" or "normal", api.planning(S), function()
			local payload = { person = tostring(sel.id), office = mine and "none" or o[1], target = tostring(o[2] or 0) }
			if api.campaign.command(S, "appoint", payload) then ui.open(S, "people", true) end
		end)
		local skill = OFFICE_SKILL[o[1]]
		ui.text(win, x + 196, oy, 160, now and string.format("%s (%d)", first_name(S, cv, me, now.name), now.skills[skill]) or T("cl.people.vacant", "vacant"),
			{ scale = 0.84, color = now and theme.ink_soft or BAD })
		oy = oy - 25
		shown = shown + 1
	end
	if #options > most then
		ui.button(win, x + w / 2, -236, 150, 22, T("cl.people.more", "More offices"), "normal", true, function()
			S.pol_page = page + 1
			ui.open(S, "people", true)
		end)
	end
end

-- ---------------------------------------------------------------------- events

-- The painted scene that goes with an event.
local SCENE = {
	scandal = "council", feast = "feast", duel = "duel", omen = "omen", harvest = "harvest", bad_harvest = "famine", young_talent = "sage",
	veterans = "veterans", foreign_envoys = "envoys", war_weariness = "mourning", war_loot = "loot", debt = "coins", philosopher = "sage",
	plague = "mourning", dowry = "wedding", assassins = "dagger", games = "games", mercenaries = "veterans", border_quarrel = "envoys",
	reformer = "council", discord = "council", treasure = "loot", chief_challenge = "duel", tribunes = "council", grain_ring = "coins",
	grain_riot = "revolt", grain_trial = "council", prophet = "omen", prophet_power = "omen", prophet_temple = "omen", hostage = "envoys",
	hostage_return = "envoys", pirate_raid = "raid", canal = "works", canal_done = "works", canal_private = "works", bad_coin = "coins",
	coin_crisis = "revolt",
}

-- Returns true when the pending event is a political one and its window was opened.
function M.open_event(S, cv)
	local ev = cv.event
	local pol = politics(S, cv)
	local data = pol and ev and goal_of(pol.events, ev.event_key)
	local me = api.player(cv)
	if not data or not me then return false end
	local person = person_by_id(me, ev.person)
	local function fill(s)
		local vars = {
			house = M.house_name(S, cv, me, ev.house or 0), city = fmt.province(api.province(cv, ev.city)),
			person = person and first_name(S, cv, me, person.name) or "?",
		}
		return (string.gsub(s, "{(%w+)}", vars))
	end
	local other
	for _, c in ipairs(cv.countries or {}) do
		if data.with and c.key == data.with then other = c end
	end
	local story = fill(T(ev.title_key .. ".text", ""))
	local probe = kit.text({ w = 600, h = 60, text = story, wrap = true, scale = 1.05 })
	local more = math.max(0, math.ceil(kit.text_height(probe, 600)) - 49)  -- a long story makes the window taller
	gui.delete_node(probe)
	local h = 326 + #data.choices * 66 + more
	local win = api.modal(S, 660, h, fill(T(ev.title_key, ev.event_key)), "influence")
	S.modal_escape = nil
	api.vase(win, h / 2 - 146, data.scene or SCENE[ev.event_key] or "council")
	ui.text(win, -300, h / 2 - 240, 600, story, { wrap = true, h = 60 + more, scale = 1.05 })
	local y = h / 2 - 326 - more
	for i, o in ipairs(data.choices) do
		local ok = ev.choice_available and ev.choice_available[i]
		local b = kit.button({ parent = win, x = 0, y = y, w = 600, h = 58, text = "", group = "modal", enabled = ok == true, on_click = function()
			api.close(S)
			api.campaign.command(S, "choose_event", { choice = tostring(i - 1) }, T("cl.msg.event_chosen", "Decision made"))
		end })
		ui.text(b.node, 0, 11, 580, fill(T(ev.title_key .. "." .. i, tostring(i))), { pivot = gui.PIVOT_CENTER, scale = 1.08 })
		ui.text(b.node, 0, -13, 580, outcome_text(cv, me, o, other), { pivot = gui.PIVOT_CENTER, scale = 0.84, color = ok and theme.ink_soft or theme.ink_faint })
		y = y - 66
	end
	return true
end

return M
