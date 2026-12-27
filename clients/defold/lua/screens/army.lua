-- screens/army.lua — troops and their commanders: the recruiting window (which troops the city can
-- raise, what they are good at, why the others are closed) and the texts about traits and their
-- effects in war. Rules live in the core; numbers of the troops come from the scenario.

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")
local fmt = require("lua.ui.fmt")
local tips = require("lua.ui.tips")

local M = {}
local T, F = fmt.t, fmt.f
local api, ui -- helpers of campaign.lua and of realm.lua

function M.init(campaign_api, realm_ui) api, ui = campaign_api, realm_ui end

-- ---------------------------------------------------------------------- traits and commanders

local WAR = { "morale", "infantry", "cavalry", "missiles", "defence", "charge", "discipline", "speed", "stamina", "rough", "siege", "march",
	"supply", "losses", "experience" }

local function signed(v) return (v > 0 and "+" or "") .. tostring(v) end

-- "+10 morale, +15% charge"; an empty string when there is nothing to tell.
function M.war_text(war)
	local out = {}
	for _, k in ipairs(WAR) do
		local v = war and war[k]
		if v and v ~= 0 then out[#out + 1] = string.format(T("cl.war." .. k, k .. " %s"), signed(v)) end
	end
	return table.concat(out, ", ")
end

function M.traits(p)
	if p.traits and #p.traits > 0 then return p.traits end
	return (p.trait or "") ~= "" and { p.trait } or {}
end

function M.trait_data(pol, key)
	for _, t in ipairs(pol and pol.traits or {}) do
		if t.key == key then return t end
	end
	return {}
end

function M.trait_names(p)
	local out = {}
	for _, key in ipairs(M.traits(p)) do out[#out + 1] = T("pol.trait." .. key, key) end
	return table.concat(out, ", ")
end

-- What a man gives to the army he leads, summed exactly as the core does it.
function M.person_war(pol, p)
	local sum = {}
	local function add(k, v) sum[k] = (sum[k] or 0) + v end
	for _, key in ipairs(M.traits(p)) do
		for k, v in pairs(M.trait_data(pol, key).war or {}) do add(k, v) end
	end
	local command = p.skills and p.skills[1] or 0
	add("morale", 2 * command)
	local leaders = pol and pol.leaders
	if leaders then
		add("discipline", 2 * command)
		if p.office == "ruler" then add("morale", leaders.ruler_morale or 0) end
	end
	return sum
end

function M.commander(c, a)
	for _, p in ipairs(c and c.people or {}) do
		if (a.commander or 0) > 0 then
			if p.id == a.commander then return p end
		elseif p.office == "general" and p.target == a.id then
			return p
		end
	end
	return nil
end

-- ---------------------------------------------------------------------- troops

local GROUPS = { "foot", "missile", "horse", "special", "mercenary" }

local function group_of(u)
	if u.mercenary then return "mercenary" end
	local t = {}
	for _, k in ipairs(u.traits or {}) do t[k] = true end
	if t.elephant or t.artillery or (u.siege or 0) > 0 then return "special" end
	if t.cavalry or t.chariot then return "horse" end
	return t.ranged and "missile" or "foot"
end

-- ---------------------------------------------------------------------- how the peoples fight

local ARMS = { "foot", "missile", "horse" }
local ARM_ICON = { foot = "swordsmen", missile = "archers", horse = "light_cavalry" }
local SCHOOL = { foot = "barracks", missile = "barracks", horse = "stables" }

-- The custom of a country: the entry of the scenario's "musters" that fits it, or nil. `realm` is the block "realm".
function M.muster(realm, country)
	local all = realm and realm.musters
	if not all then return nil end
	for _, list in ipairs({ "countries", "cultures" }) do
		for _, m in ipairs(all.peoples or {}) do
			for _, k in ipairs(m[list] or {}) do
				if k == (list == "countries" and country.key or country.culture) then return m end
			end
		end
	end
	return nil
end

-- The highest level of a school this country can reach: a people without riders has no use for great stables.
function M.school_limit(realm, country, chain)
	local custom = chain.arm and M.muster(realm, country)
	local at = ({ foot = 1, missile = 2, horse = 3 })[chain.arm]
	return custom and (realm.musters.level or {})[(custom.skill or {})[at] or 3] or #chain.levels
end

-- Five beads for the skill of an arm.
function M.beads(parent, x, y, skill, size)
	size = size or 9
	for i = 1, 5 do
		kit.box({ parent = parent, x = x + (i - 1) * (size + 3), y = y, w = size, h = size, image = "circle",
			color = i <= skill and (skill >= 4 and theme.good or skill <= 2 and theme.red_dark or theme.gold) or theme.track })
	end
end

-- What a skill means, in words and numbers.
function M.skill_note(realm, arm, skill)
	local scale = realm.musters
	local cost, xp, level = (scale.cost or {})[skill] or 100, (scale.xp or {})[skill] or 0, (scale.level or {})[skill] or 3
	local rows = {}
	if cost ~= 100 then rows[#rows + 1] = { T("cl.muster.cost", "Price of a regiment"), (cost > 100 and "+" or "−") .. math.abs(cost - 100) .. "%", good = cost < 100 } end
	if xp ~= 0 then rows[#rows + 1] = { T("cl.muster.xp", "Experience of recruits"), "+" .. xp, good = true } end
	if arm ~= "missile" and level < 3 then rows[#rows + 1] = { fmt.building(SCHOOL[arm]), F("cl.muster.level", "no higher than level %d", level), good = false } end
	if arm == "horse" and skill >= 4 then rows[#rows + 1] = { T("ui.goods.horses", "horses"), T("cl.muster.herds", "of their own"), good = true } end
	return { title = T("cl.recruit.group." .. arm, arm) .. ": " .. T("cl.muster.skill." .. skill, tostring(skill)), rows = rows,
		note = #rows == 0 and T("cl.muster.plain", "As everywhere: the usual price and the usual training.") or nil }
end

-- Three arms in a row with their beads; for the window of a new game.
function M.draw_arms(parent, x, y, realm, country, step, group)
	local m = M.muster(realm, country)
	if not m then return false end
	for i, arm in ipairs(ARMS) do
		local ax = x + (i - 1) * step
		kit.icon(parent, ax + 11, y, 22, ARM_ICON[arm])
		M.beads(parent, ax + 32, y, m.skill[i], 8)
		tips.area({ parent = parent, x = ax + 46, y = y, w = step - 4, h = 26, group = group }, function() return M.skill_note(realm, arm, m.skill[i]) end)
	end
	return true
end

-- Why a city cannot raise a troop, in words: the core gives a key and a detail.
local function reason(key, detail)
	local d = detail or ""
	if key == "building_required" then return F("cl.need.building", "Build: %s", fmt.building(d)) end
	if key == "building_level_required" then
		local b, n = string.match(d, "^(.-):(%d+)$")
		return F("cl.need.level", "Build: %s, level %s", fmt.building(b or d), n or "2")
	end
	if key == "reform_required" then return F("cl.need.reform", "Adopt the reform: %s", ui.reform_names(d)) end
	if key == "resource_required" then return F("cl.need.goods", "No %s: hold a city that has it or sign a trade deal", string.lower(T("ui.goods." .. d, d))) end
	if key == "contact_required" then return T("cl.need.contact." .. d, "Hire in a port or trade with their neighbours") end
	return fmt.error_text("X: " .. key .. " (unit) " .. d)
end

-- name, value of the unit data, scale of the bar, divider
local STATS = {
	{ "men", 100, 1 }, { "attack", 22000, 1000, "attack_milli" }, { "defence", 14000, 1000, "defense_milli" }, { "armour", 6000, 1000, "armour_milli" },
	{ "pierce", 8000, 1000, "pierce_milli" }, { "charge", 140, 1, "charge_pct" }, { "mass", 200, 1 },
	{ "morale", 95000, 1000, "start_morale_milli" }, { "discipline", 100, 1 }, { "stamina", 140, 1 }, { "speed", 180, 1, "speed_mm_per_tick" },
	{ "agility", 160, 1 }, { "range", 130, 1 }, { "ammo", 16, 1 },
}

local function stat(u, s)
	if s[1] == "range" then return u.volley and (u.volley.range_mm or 0) / 1000 or 0 end
	if s[1] == "ammo" then return u.volley and u.volley.volleys or 0 end
	return u[s[4] or s[1]] or 0
end

local function details(S, win, pid, it, x, w)
	local u = it.data
	kit.icon(win, x + 30, 216, 60, fmt.unit_suffix(it.key))
	ui.text(win, x + 70, 230, w - 76, fmt.unit(it.key), { font = "heading", scale = 0.72 })
	local price = it.gold or u.cost_gold_milli or 0
	ui.text(win, x + 70, 205, w - 76, F("cl.recruit.price", "%s gold · upkeep %s gold and %s grain", fmt.milli(price),
		fmt.milli(u.upkeep_gold_milli or 0), fmt.milli(u.grain_milli or 0)), { color = theme.ink_soft, scale = 0.94 })
	ui.text(win, x, 180, w, T("unit." .. fmt.unit_suffix(it.key) .. ".text", ""), { wrap = true, h = 62, scale = 0.96 })
	local y0 = 104
	for i, s in ipairs(STATS) do
		local col, row = i > 7 and 1 or 0, (i - 1) % 7
		local sx, y = x + col * (w / 2 + 6), y0 - row * 27
		local v = stat(u, s)
		ui.text(win, sx, y, 104, T("cl.stat." .. s[1], s[1]), { color = v > 0 and theme.ink_soft or theme.ink_faint, scale = 0.86 })
		ui.bar(win, sx + 108, y, w / 2 - 156, math.min(1, v / s[2]), theme.gold)
		ui.text(win, sx + w / 2 - 8, y, 38, v > 0 and tostring(math.floor(v / s[3] + 0.5)) or "–", { pivot = gui.PIVOT_E, scale = 0.9 })
	end
	local extra = {}
	if (u.rough_pct or 0) > 0 then extra[#extra + 1] = F("cl.recruit.rough", "+%d%% in woods and hills", u.rough_pct) end
	if (u.siege or 0) > 0 then extra[#extra + 1] = F("cl.recruit.siege", "+%d to sieges", u.siege) end
	local xp = it.xp or u.experience or 0
	if xp > 0 then extra[#extra + 1] = F("cl.recruit.xp", "experience %d", xp) end
	extra[#extra + 1] = F("cl.recruit.time", "ready in %d {turn|turns}", u.seasons or 1)
	if u.mercenary then extra[#extra + 1] = T("cl.recruit.hired", "no replacements, leave a bankrupt state") end
	ui.text(win, x, -92, w, fmt.capitalize(table.concat(extra, " · ")), { color = theme.ink_soft, scale = 0.9 })

	local p = api.province(api.cv_of(S), pid)
	local queued = (p.recruit_queued or "") ~= ""
	local function again() M.open_recruit(S, pid, it.key, true) end
	if queued then
		-- somebody is in training: he can be sent home, and the next city is one click away
		kit.icon(win, x + 12, -126, 22, fmt.unit_suffix(p.recruit_queued))
		ui.text(win, x + 30, -126, w - 34, F("cl.recruit.queued", "In training: %s, ready in %d {turn|turns}", fmt.unit(p.recruit_queued), p.recruit_left or 1), { color = theme.good, scale = 0.96 })
		ui.button(win, x + w * 0.25, -172, w / 2 - 6, 44, T("cl.btn.cancel", "Cancel"), "dark", api.planning(S), function()
			if api.campaign.command(S, "cancel_recruit", { province = tostring(pid) }) then again() end
		end, "cross", "recruit_cancel")
		local function on() M.turn_city(S, 1, true) end
		ui.button(win, x + w * 0.75, -172, w / 2 - 6, 44, T("cl.recruit.next_city", "Next city"), "primary", M.next_city(S, pid, 1, true) ~= nil, on, "march", "recruit_next")
		S.modal_enter = M.next_city(S, pid, 1, true) and on or function() api.close(S) end
		return
	end
	local ok, why = it.reason == nil, it.reason
	if ok then
		local err
		ok, err = api.preview_ok(S, "order_recruit", { province = tostring(pid), unit = it.key })
		if not ok then why = fmt.error_text(err) end
	end
	if why then
		kit.icon(win, x + 12, -126, 20, "cross")
		ui.text(win, x + 30, -126, w - 34, why, { color = theme.red_dark, scale = 0.96 })
	else
		ui.text(win, x, -126, w, u.mercenary and T("cl.recruit.can_hire", "The band is waiting for gold") or T("cl.recruit.can", "The city can raise them now"),
			{ color = theme.good, scale = 0.96 })
	end
	local function go()
		if api.campaign.command(S, "order_recruit", { province = tostring(pid), unit = it.key },
			F("ui.msg.ordered_recruit", "Recruiting %s (%s)", fmt.unit(it.key), fmt.province(p))) then again() end
	end
	ui.button(win, x + w / 2, -172, w, 48, u.mercenary and F("cl.recruit.hire", "Hire for %s gold", fmt.milli(price))
		or F("cl.recruit.go", "Recruit for %s gold", fmt.milli(price)), ok and "primary" or "disabled", ok and api.planning(S), go, "recruits", "recruit_go")
	if ok and api.planning(S) then S.modal_enter = go end
end

-- The next own city to recruit in; `idle` = only those that train nobody.
function M.next_city(S, pid, by, idle)
	local cv = api.cv_of(S)
	local ids, at = {}, nil
	for _, p in ipairs(cv.provinces or {}) do
		if p.owner == cv.player_country and p.controller == cv.player_country and (p.id == pid or not idle or (p.recruit_queued or "") == "") then
			ids[#ids + 1] = p.id
			if p.id == pid then at = #ids end
		end
	end
	if not at or #ids < 2 then return nil end
	return ids[(at - 1 + by) % #ids + 1]
end

function M.turn_city(S, by, idle)
	local to = S.recruit_pid and M.next_city(S, S.recruit_pid, by, idle)
	if to then M.open_recruit(S, to, S.recruit_sel, true) end
	return to ~= nil
end

-- Which school the city has for an arm, and how good the people is at it.
local function school_line(S, win, realm, p, me, g, y)
	local names = { foot = "barracks", missile = "barracks", horse = "stables", special = "workshop" }
	local level = names[g] and ui.level_of(p, names[g]) or 0
	local m = M.muster(realm, me)
	local index = g == "foot" and 1 or g == "missile" and 2 or g == "horse" and 3 or nil
	local title = ui.text(win, -516, y, 150, fmt.upper(T("cl.recruit.group." .. g, g)), { color = theme.ink_faint, scale = 0.82 })
	local x = -516 + kit.text_width(title) + 12
	if m and index then
		M.beads(win, x + 4, y, m.skill[index], 8)
		tips.area({ parent = win, x = x + 26, y = y, w = 70, h = 22, group = "modal" }, function() return M.skill_note(realm, ARMS[index], m.skill[index]) end)
		x = x + 72
	end
	if names[g] and g ~= "missile" then
		ui.text(win, 24, y, 260, level > 0 and ui.building_name(names[g], level) or F("cl.recruit.no_school", "no building: %s", fmt.building(names[g])),
			{ pivot = gui.PIVOT_E, color = level > 0 and theme.ink_soft or theme.red_dark, scale = 0.82 })
	end
end

-- The window "Recruit": every troop of the country by kind on the left, the chosen one on the right.
function M.open_recruit(S, pid, sel, quiet)
	local cv = api.cv_of(S)
	local p = api.province(cv, pid)
	local info = api.scenario_info(S, cv)
	local units, me = info.units or {}, api.player(cv)
	local groups, first, chosen = {}, nil, nil
	for i, line in ipairs(p.troops or {}) do
		local key, why, detail = string.match(line, "^([^|]+)|([^|]*)|(.*)$")
		local it = { key = key or line, reason = key and reason(why, detail) or nil, gold = p.troop_gold and p.troop_gold[i], xp = p.troop_xp and p.troop_xp[i] }
		it.data = units[it.key] or {}
		local g = group_of(it.data)
		groups[g] = groups[g] or {}
		table.insert(groups[g], it)
		if it.key == sel then chosen = it end
	end
	for _, g in ipairs(GROUPS) do
		table.sort(groups[g] or {}, function(a, b)
			local x, y = a.data.cost_gold_milli or 0, b.data.cost_gold_milli or 0
			if x ~= y then return x < y end
			return a.key < b.key
		end)
	end
	-- to begin with: the best troops of the strongest arm that the treasury bears easily
	local gold = (me.gold_milli or 0) / 2
	local m = M.muster(info.realm, me)
	local arm = m and (m.skill[3] > m.skill[1] and "horse" or "foot") or "foot"
	for _, g in ipairs({ arm, "foot" }) do
		for _, it in ipairs(groups[g] or {}) do
			if not it.reason and (not first or first.group == g and (it.gold or it.data.cost_gold_milli or 0) <= gold) then first, it.group = it, g end
		end
	end
	chosen = chosen or first or (groups.foot and groups.foot[1])
	if not chosen then return end
	S.recruit_pid, S.recruit_sel = pid, chosen.key

	local win, heading = api.modal(S, 1080, 620, F("cl.recruit.title", "Recruit in %s", fmt.province(p)), "recruits", quiet, { pages = { { -544, 42 }, { 42, 540 } }, title_w = 640 })
	S.window = "recruit"
	local ax = gui.get_position(heading).x + kit.text_width(heading) + 26
	for _, side in ipairs({ -1, 1 }) do
		kit.arrow_button({ id = side < 0 and "city_prev" or "city_next", parent = win, x = ax + (side < 0 and 0 or 40), y = 274, w = 36, h = 36,
			left = side < 0, enabled = M.next_city(S, pid, side) ~= nil, group = "modal", on_click = function() M.turn_city(S, side) end })
	end
	if info.realm then ui.button(win, ax + 130, 274, 112, 34, T("cl.btn.city", "City"), "normal", true, function() ui.open_city(S, pid) end, "capital", "to_city") end
	local y = 236
	for _, g in ipairs(GROUPS) do
		local list = groups[g] or {}
		school_line(S, win, info.realm, p, me, g, y)
		for i, it in ipairs(list) do
			local step = math.min(68, 536 / #list)
			local b = kit.button({ id = "troop_" .. fmt.unit_suffix(it.key), parent = win, x = -516 + 32 + (i - 1) * step, y = y - 44, w = step - 4, h = 64, text = "",
				style = it == chosen and "active" or "normal", group = "modal", on_click = function()
					S.leaf_page = 2  -- on a phone held upright the troop itself is on the next page
					M.open_recruit(S, pid, it.key, true)
				end })
			local ic = kit.icon(b.node, 0, 0, math.min(46, step - 8), fmt.unit_suffix(it.key))
			if it.reason then gui.set_color(ic, vmath.vector4(1, 1, 1, 0.38)) end
			tips.area({ parent = win, x = -516 + 32 + (i - 1) * step, y = y - 44, w = step - 4, h = 64, group = "modal" }, function()
				return { title = fmt.unit(it.key), rows = { { T("cl.stat.price", "Price"), fmt.milli(it.gold or it.data.cost_gold_milli or 0) } }, note = it.reason }
			end)
		end
		if #list == 0 then ui.text(win, -516, y - 30, 500, T("cl.recruit.none", "nobody"), { color = theme.ink_faint }) end
		y = y - 98
	end
	ui.card(win, 290, 26, 472, 484)
	details(S, win, pid, chosen, 68, 444)
	if not kit.view.tall then ui.button(win, 290, -260, 200, 42, T("cl.btn.close", "Close"), "dark", true, function() api.close(S) end, nil, "close") end
	if not S.modal_enter then S.modal_enter = function() api.close(S) end end
end

return M
