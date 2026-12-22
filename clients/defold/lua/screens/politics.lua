-- screens/politics.lua — the political side of the realm window: great houses, privileges, demands
-- and ambitions ("Houses"), the people and their offices ("People"), and the window of a political
-- event. Rules live in the core (campaign_politics.cpp); names and numbers come from the scenario.

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")
local fmt = require("lua.ui.fmt")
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
	"city_prosperity", "piety", "recruits", "reform_points", "command", "death",
}
-- Gold in politics is scaled by the size of the state exactly as the core does it.
local function outcome_text(cv, me, o)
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

function M.houses(S, cv, realm, me, win)
	if S.pol_grant then return privilege_picker(S, cv, realm, me, win, S.pol_grant) end
	local pol = politics(S, cv)
	-- the state
	local ruler = M.holder(me, "ruler")
	ui.text(win, -526, 206, 520, T("pol.gov." .. (me.government or ""), me.government or ""), { scale = 1.05 })
	local when = (me.next_election or 0) > 0 and F("cl.pol.election_in", "elections in %d season(s)", math.max(0, me.next_election - cv.season)) or T("cl.pol.for_life", "rules for life")
	ui.text(win, -526, 184, 520, ruler and F("cl.pol.ruler", "%s rules, %s", M.person_name(S, cv, me, ruler.house, ruler.name), when) or when, { color = theme.ink_soft })
	local concord = me.concord or 0
	ui.text(win, 20, 206, 300, F("cl.pol.concord", "Concord %d of 100", concord), { scale = 1.05, color = concord < 30 and BAD or nil })
	ui.bar(win, 20, 184, 300, concord / 100, concord >= 75 and theme.green or (concord >= 30 and theme.gold or theme.red))
	local ok_games = api.preview_ok(S, "hold_games", {})
	local wait = (me.games_ready or 0) > cv.season and F("cl.pol.games_wait", "Games: in %d season(s)", me.games_ready - cv.season)
	ui.button(win, 428, 194, 194, 38, wait or F("cl.pol.games", "Games: %d gold", math.floor((me.games_cost_milli or 0) / 1000)), "normal", ok_games and api.planning(S), function()
		if api.campaign.command(S, "hold_games", {}, T("cl.pol.games_done", "The people cheer: concord +10")) then ui.open(S, "houses", true) end
	end, "glory")

	-- the houses
	local n = #(me.houses or {})
	local w = (1052 - (n - 1) * 12) / math.max(1, n)
	for i, h in ipairs(me.houses or {}) do
		local x = -526 + (i - 1) * (w + 12)
		local index = i - 1
		ui.card(win, x + w / 2, 38, w, 236, (h.plot or 0) > 0 and theme.rgb(200, 60, 40, 0.3) or nil)
		kit.box({ parent = win, x = x + 22, y = 130, w = 26, h = 30, image = "shield", color = HOUSE_COLOR[i] })
		ui.text(win, x + 42, 138, w - 90, M.house_name(S, cv, me, index), { font = "heading", scale = 0.62 })
		ui.text(win, x + 42, 118, w - 90, T("pol.interest." .. h.interest, h.interest) ..
			((h.loan_milli or 0) > 0 and " · " .. F("cl.pol.creditor", "we owe %s", fmt.milli(h.loan_milli)) or ""), { color = (h.loan_milli or 0) > 0 and BAD or theme.ink_soft, scale = 0.86 })
		kit.icon(win, x + w - 24, 128, 28, INTEREST_ICON[h.interest] or "influence")
		ui.text(win, x + 14, 94, 100, T("cl.pol.influence", "Influence"), { color = theme.ink_soft, scale = 0.88 })
		ui.bar(win, x + 116, 94, w - 162, h.influence / 100, theme.rgb(150, 126, 190))
		ui.text(win, x + w - 12, 94, 34, tostring(h.influence), { pivot = gui.PIVOT_E })
		ui.text(win, x + 14, 72, 100, T("cl.pol.favour", "Favour"), { color = theme.ink_soft, scale = 0.88 })
		ui.bar(win, x + 116, 72, w - 162, h.favour / 100, h.favour >= 60 and theme.green or (h.favour >= 30 and theme.gold or theme.red))
		ui.text(win, x + w - 12, 72, 34, tostring(h.favour), { pivot = gui.PIVOT_E })
		local interest = goal_of(pol.interests, h.interest)
		local mood, color = T("cl.pol.neutral", "Waits and watches"), theme.ink_soft
		if (h.plot or 0) > 0 then mood, color = F("cl.pol.plot", "Plotting! Strife in %d season(s)", 4 - h.plot), theme.red
		elseif h.favour >= 60 then mood, color = F("cl.pol.supports", "Supports: %s", ui.effects_text(interest and interest.effects)), GOOD
		elseif h.favour < 30 then mood, color = T("cl.pol.harms", "Hinders the state"), BAD end
		ui.text(win, x + 14, 56, w - 28, mood, { color = color, scale = 0.84, wrap = true, h = 34 })
		local y = 12
		for _, key in ipairs(h.privileges or {}) do
			ui.text(win, x + 14, y, w - 50, T("pol.priv." .. key, key), { scale = 0.84 })
			local ok = api.preview_ok(S, "revoke_privilege", { house = tostring(index), privilege = key })
			kit.button({ parent = win, x = x + w - 24, y = y, w = 26, h = 22, text = "", icon = "cross", group = "modal", enabled = ok and api.planning(S), on_click = function()
				if api.campaign.command(S, "revoke_privilege", { house = tostring(index), privilege = key }, T("cl.pol.revoked", "Taken back: concord −8, the house is furious")) then ui.open(S, "houses", true) end
			end })
			y = y - 23
		end
		local can = api.planning(S)
		ui.button(win, x + w * 0.27, -58, w * 0.48, 30, T("cl.pol.grant", "Privilege"), "normal", can and #(h.privileges or {}) < 2, function()
			S.pol_grant = index
			ui.open(S, "houses", true)
		end)
		if (me.next_election or 0) > 0 then
			local backed = me.backed_house == index
			local ok = backed or api.preview_ok(S, "back_house", { house = tostring(index) })
			ui.button(win, x + w * 0.755, -58, w * 0.44, 30, T("cl.pol.back", "Back it"), backed and "active" or "normal", ok and can, function()
				if not backed and api.campaign.command(S, "back_house", { house = tostring(index) }, T("cl.pol.backed", "You back this house at the elections (5 influence)")) then ui.open(S, "houses", true) end
			end)
		end
	end

	-- what the houses want
	ui.heading(win, -526, -100, 500, T("cl.pol.demand", "Demand of a house"))
	local d = me.demand
	if d and d.key ~= "" then
		local goal = goal_of(pol.demands, d.key)
		ui.text(win, -526, -124, 500, F("cl.pol.demand_who", "%s: %s", M.house_name(S, cv, me, me.demand_house or 0), T("pol.demand." .. d.key, d.key)), { scale = 1.02 })
		ui.text(win, -526, -146, 500, F("cl.pol.demand_when", "Seasons left: %d. Fulfilled: %s", math.max(0, (me.demand_until or 0) - cv.season), outcome_text(cv, me, goal and goal.reward)), { color = theme.ink_soft, scale = 0.86 })
		ui.text(win, -526, -166, 500, T("cl.pol.demand_fail", "Ignored: favour −15"), { color = BAD, scale = 0.86 })
	else
		ui.text(win, -526, -124, 500, T("cl.pol.no_demand", "Nobody asks for anything. For now."), { color = theme.ink_faint })
	end
	ui.text(win, -526, -200, 500, T("cl.pol.hint", "Offices and privileges make a house strong. A strong house without favour begins to plot."), { color = theme.ink_soft, scale = 0.84, wrap = true, h = 40 })

	-- grand ambitions
	ui.heading(win, 10, -100, 516, F("cl.pol.ambitions", "Grand ambitions · achieved: %d", #(me.ambitions_done or {})))
	local y = -124
	for _, a in ipairs(me.ambitions or {}) do
		local goal = goal_of(pol.ambitions, a.key)
		kit.icon(win, 22, y - 8, 26, "glory")
		ui.text(win, 42, y, 420, T("pol.amb." .. a.key, a.key), { scale = 0.92 })
		ui.text(win, 526, y, 60, string.format("%d/%d", math.min(a.progress, a.count), a.count), { pivot = gui.PIVOT_E })
		ui.text(win, 42, y - 17, 480, outcome_text(cv, me, goal and goal.reward), { color = GOOD, scale = 0.8 })
		y = y - 42
	end
end

-- ---------------------------------------------------------------------- people

local function office_text(S, cv, p)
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

function M.people(S, cv, realm, me, win)
	local list = {}
	for _, p in ipairs(me.people or {}) do list[#list + 1] = p end
	table.sort(list, function(a, b)
		if a.house ~= b.house then return a.house < b.house end
		return a.id < b.id
	end)
	if #list == 0 then return end
	local sel = person_by_id(me, S.pol_person or 0) or M.holder(me, "ruler") or list[1]
	-- the list
	local x0 = -526
	for i, icon in ipairs(SKILL_ICON) do kit.icon(win, x0 + 352 + (i - 1) * 34, 210, 20, icon) end
	ui.text(win, x0 + 250, 210, 60, T("cl.people.years", "Age"), { color = theme.ink_faint, scale = 0.84, pivot = gui.PIVOT_E })
	local step = math.min(25, 440 / math.max(1, #list))
	local y = 188
	for _, p in ipairs(list) do
		local b = kit.button({ parent = win, x = x0 + 330, y = y, w = 664, h = step - 2, text = "", group = "modal", style = p.id == sel.id and "active" or "normal", on_click = function()
			S.pol_person = p.id
			ui.open(S, "people", true)
		end })
		kit.box({ parent = b.node, x = -318, y = 0, w = 13, h = 15, image = "shield", color = HOUSE_COLOR[p.house + 1] })
		ui.text(b.node, -304, 0, 190, M.person_name(S, cv, me, p.house, p.name), { scale = 0.88 })
		ui.text(b.node, -80, 0, 30, tostring(p.years), { scale = 0.88, pivot = gui.PIVOT_E, color = p.years >= 60 and BAD or theme.ink_soft })
		for i, v in ipairs(p.skills or {}) do
			ui.text(b.node, 22 + (i - 1) * 34, 0, 20, tostring(v), { scale = 0.92, pivot = gui.PIVOT_CENTER, color = v >= 5 and GOOD or (v <= 1 and theme.ink_faint or theme.ink) })
		end
		ui.text(b.node, 150, 0, 176, office_text(S, cv, p), { scale = 0.82, color = p.office == "none" and theme.ink_faint or theme.ink_soft })
		y = y - step
	end

	-- the chosen one
	local x, w = 158, 368
	ui.card(win, x + w / 2, -14, w, 470)
	ui.text(win, x + 14, 200, w - 28, M.person_name(S, cv, me, sel.house, sel.name), { font = "heading", scale = 0.66 })
	ui.text(win, x + 14, 178, w - 28, F("cl.people.about", "%s · age %d · victories %d", T("pol.trait." .. sel.trait, sel.trait), sel.years, sel.victories or 0), { color = theme.ink_soft })
	local house = me.houses[sel.house + 1]
	ui.text(win, x + 14, 158, w - 28, F("cl.people.house", "House: influence %d, favour %d", house.influence, house.favour), { color = theme.ink_soft, scale = 0.88 })
	ui.text(win, x + 14, 138, w - 28, office_text(S, cv, sel), { scale = 0.98 })
	if sel.office == "ruler" then
		ui.text(win, x + 14, 110, w - 28, T("cl.people.ruler_hint", "The ruler takes no other office."), { color = theme.ink_soft, wrap = true, h = 40 })
		return
	end
	ui.heading(win, x + 14, 112, w - 28, T("cl.people.appoint", "Appoint (whoever leaves an office is offended)"))
	local options = { { "treasurer" }, { "priest" }, { "envoy" } }
	for _, a in ipairs(cv.armies or {}) do
		if a.alive and a.country == me.id then options[#options + 1] = { "general", a.id, fmt.army(a, a.id) } end
	end
	for _, p in ipairs(cv.provinces or {}) do
		if p.owner == me.id and p.controller == me.id then options[#options + 1] = { "governor", p.id, fmt.province(p) } end
	end
	local oy, shown, most = 86, 0, 13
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
	local h = 180 + #data.choices * 66
	local win = api.modal(S, 660, h, fill(T(ev.title_key, ev.event_key)), "influence")
	S.modal_escape = nil
	ui.text(win, -300, h / 2 - 74, 600, fill(T(ev.title_key .. ".text", "")), { wrap = true, h = 60, scale = 1.05 })
	local y = h / 2 - 160
	for i, o in ipairs(data.choices) do
		local ok = ev.choice_available and ev.choice_available[i]
		local b = kit.button({ parent = win, x = 0, y = y, w = 600, h = 58, text = "", group = "modal", enabled = ok == true, on_click = function()
			api.close(S)
			api.campaign.command(S, "choose_event", { choice = tostring(i - 1) }, T("cl.msg.event_chosen", "Decision made"))
		end })
		ui.text(b.node, 0, 11, 580, fill(T(ev.title_key .. "." .. i, tostring(i))), { pivot = gui.PIVOT_CENTER, scale = 1.08 })
		ui.text(b.node, 0, -13, 580, outcome_text(cv, me, o), { pivot = gui.PIVOT_CENTER, scale = 0.84, color = ok and theme.ink_soft or theme.ink_faint })
		y = y - 66
	end
	return true
end

return M
