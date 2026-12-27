-- screens/duties.lua — what waits for the player this turn: small buttons over "End turn", each with a sign
-- and a number. A click goes to the place: the next idle army, the next idle city, the list of reforms.
-- Nothing here blocks the turn; an empty strip means that everybody is busy.

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")
local fmt = require("lua.ui.fmt")
local tips = require("lua.ui.tips")

local M = {}
local T, F = fmt.t, fmt.f
local api, realm_ui, politics_ui, army_ui

function M.init(helpers, realm, politics, army) api, realm_ui, politics_ui, army_ui = helpers, realm, politics, army end

-- Can the treasury found or raise anything in this city? The core has the last word when the order is given.
local function can_build(cv, realm, me, p)
	if (p.build_queued or "") ~= "" or p.besieged then return false end
	local purse = (me.gold_milli or 0) / 1000 * 100 / (100 - (me.build_discount or 0))
	local free = #(p.buildings or {}) < (p.slots or 0)
	for _, chain in ipairs(realm.buildings or {}) do
		local level = realm_ui.level_of(p, chain.key)
		local next_level = (level > 0 or free) and chain.levels[level + 1]
		if next_level and level < army_ui.school_limit(realm, me, chain) and (next_level.gold or 0) <= purse and (next_level.population or 0) <= (p.population or 0) and not (level == 0 and chain.coast and not p.coast)
			and (not next_level.reform or realm_ui.has_reform(me, next_level.reform)) then
			return true
		end
	end
	return false
end

-- The list of duties: { key, icon, n, tone, go, title, note }.
function M.list(S, cv)
	local out = {}
	local me = api.player(cv)
	local info = api.scenario_info(S, cv)
	if not me or not api.planning(S) then return out end
	local function add(d) out[#out + 1] = d end

	for i, h in ipairs(me.houses or {}) do
		if (h.plot or 0) > 0 then
			add({ key = "plot", icon = "siege", n = 4 - h.plot, tone = "bad", title = F("cl.warn.plot", "The house %s is plotting!", politics_ui.house_name(S, cv, me, i - 1)),
				note = T("cl.duty.plot", "Give it a privilege or an office before the strife begins."), go = function() realm_ui.open(S, "houses") end })
		end
	end
	local storm
	for _, p in ipairs(cv.provinces or {}) do
		if (p.can_storm and not p.storm or p.can_sally and not p.sally) and not storm then storm = p end
	end
	if storm then
		add({ key = "storm", icon = "battle", n = 1, tone = "good", title = fmt.province(storm), note = storm.can_storm and T("cl.duty.storm", "The city can be stormed.") or T("cl.duty.sally", "The garrison can make a sally."),
			go = function() api.campaign.select_province(S, storm.id) end })
	end
	if (me.budget and me.budget.gold or 0) < 0 and (me.gold_milli or 0) + 3 * me.budget.gold < 0 then
		add({ key = "debt", icon = "gold", n = math.max(0, math.ceil((me.gold_milli or 0) / -me.budget.gold)), tone = "bad", title = T("cl.duty.debt", "The treasury is running out"),
			note = T("cl.duty.debt.note", "So many turns are left. Raise the tax, found a market or send a regiment home."), go = function() realm_ui.open(S, "economy") end })
	end
	if info.realm and (me.reform or "") == "" and realm_ui.reforms_left(cv, info.realm, me) then
		add({ key = "reform", icon = "reform", title = T("cl.duty.reform", "No reform is being prepared"), note = T("cl.duty.reform.note", "Points pile up only for a short while."), go = function() realm_ui.open(S, "reforms") end })
	end
	local d = me.demand
	if d and (d.key or "") ~= "" then
		local left = math.max(0, (me.demand_until or 0) - cv.season)
		if left <= 3 then
			add({ key = "demand", icon = "influence", n = left, tone = "bad", title = F("cl.pol.demand_who", "%s: %s", politics_ui.house_name(S, cv, me, me.demand_house or 0), T("pol.demand." .. d.key, d.key)),
				note = T("cl.duty.demand", "So many turns are left to fulfil the demand."), go = function() realm_ui.open(S, "houses") end })
		end
	end
	if #(me.houses or {}) > 0 then
		local vacant = 0
		for _, office in ipairs({ "treasurer", "priest", "envoy" }) do
			if not politics_ui.holder(me, office) then vacant = vacant + 1 end
		end
		for _, a in ipairs(cv.armies or {}) do
			if a.alive and a.country == me.id and a.id ~= me.ruler_army and not politics_ui.holder(me, "general", a.id) then vacant = vacant + 1 end
		end
		if vacant > 0 then
			add({ key = "office", icon = "recruits", n = vacant, title = T("cl.duty.office", "Vacant posts"), note = T("cl.duty.office.note", "An army without a general fights worse, an empty chair in the council brings nothing."),
				go = function() realm_ui.open(S, "people") end })
		end
	end
	local idle, first = 0, nil
	for _, p in ipairs(cv.provinces or {}) do
		if info.realm and p.owner == me.id and p.controller == me.id and can_build(cv, info.realm, me, p) then
			idle = idle + 1
			if p.id > (S.duty_city or 0) and not first then first = p.id end
			S.duty_first = idle == 1 and p.id or S.duty_first
		end
	end
	if idle > 0 then
		local to = first or S.duty_first
		add({ key = "city", icon = "workshop", n = idle, title = T("cl.duty.city", "Cities that build nothing"), note = T("cl.duty.city.note", "There is money for a building. Every click opens the next city."), go = function()
			S.duty_city = to
			realm_ui.open_city(S, to)
		end })
	end
	local free = 0
	for _, a in ipairs(cv.armies or {}) do
		if a.alive and a.country == me.id and not (a.has_order and #(a.path or {}) > 0) then free = free + 1 end
	end
	if free > 0 then
		add({ key = "army", icon = "march", n = free, title = T("cl.duty.army", "Armies without orders"), note = fmt.by_hand("cl.duty.army.note", "Every click shows the next one, as the Tab key does."), go = function() api.campaign.next_army(S) end })
	end
	return out
end

function M.refresh(S, cv)
	kit.delete(S.duty_node)
	S.duty_node = nil
	S.solid.duties = nil
	if api.campaign.in_lesson(S) or S.replay then return end
	local list = M.list(S, cv)
	local g = kit.group(S.g_duties, 0, 0)
	S.duty_node = g
	local size, step = 42, 47
	local x = 1274 - size / 2
	for i = #list, 1, -1 do
		local d = list[i]
		local b = kit.button({ id = "duty_" .. d.key, parent = g, x = x, y = 134, w = size, h = size, text = "", style = d.tone == "bad" and "primary" or d.tone == "good" and "good" or "dark", on_click = d.go })
		kit.icon(b.node, 0, 1, 28, d.icon)
		if d.n then
			kit.box({ parent = b.node, x = size / 2 - 6, y = size / 2 - 6, w = 20, h = 20, image = "circle", color = theme.rgb(24, 14, 8) })
			kit.box({ parent = b.node, x = size / 2 - 6, y = size / 2 - 6, w = 17, h = 17, image = "circle", color = d.tone == "bad" and theme.rgb(196, 62, 44) or theme.rgb(150, 108, 44) })
			kit.fit_text(kit.text({ parent = b.node, x = size / 2 - 6, y = size / 2 - 5, w = 20, h = 16, pivot = gui.PIVOT_CENTER, text = tostring(d.n), scale = 0.82, color = theme.white }), 15, 0.82, 0.5)
		end
		tips.area({ parent = g, x = x, y = 134, w = size, h = size }, function() return { title = d.title, note = d.note } end)
		x = x - step
	end
	if #list > 0 then
		local v = kit.view
		S.solid.duties = { v.x1 - (1280 - x - step / 2) * v.k, v.y0 + 110 * v.k, v.x1, v.y0 + 160 * v.k }
	end
	print("SMOKE:DUTIES " .. #list)
end

return M
