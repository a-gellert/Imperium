-- screens/army.lua — troops and their commanders: the recruiting window (which troops the city can
-- raise, what they are good at, why the others are closed) and the texts about traits and their
-- effects in war. Rules live in the core; numbers of the troops come from the scenario.

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")
local fmt = require("lua.ui.fmt")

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
	if t.elephant or t.dogs or t.guard or t.artillery or t.chariot or (u.siege or 0) > 0 then return "special" end
	if t.cavalry then return "horse" end
	return t.ranged and "missile" or "foot"
end

-- Why a city cannot raise a troop, in words: the core gives a key and a detail.
local function reason(key, detail)
	local d = detail or ""
	if key == "building_required" then return F("cl.need.building", "Build: %s", fmt.building(d)) end
	if key == "building_level_required" then
		local b, n = string.match(d, "^(.-):(%d+)$")
		return F("cl.need.level", "Build: %s, level %s", fmt.building(b or d), n or "2")
	end
	if key == "reform_required" then return F("cl.need.reform", "Adopt the reform: %s", T("cl.reform." .. d, d)) end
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
	ui.text(win, x + 70, 205, w - 76, F("cl.recruit.price", "%s gold · upkeep %s gold and %s grain", fmt.milli(u.cost_gold_milli or 0),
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
	if (u.experience or 0) > 0 then extra[#extra + 1] = T("cl.recruit.veteran", "arrive experienced") end
	extra[#extra + 1] = F("cl.recruit.time", "ready in %d {turn|turns}", u.seasons or 1)
	if u.mercenary then extra[#extra + 1] = T("cl.recruit.hired", "no replacements, leave a bankrupt state") end
	ui.text(win, x, -92, w, fmt.capitalize(table.concat(extra, " · ")), { color = theme.ink_soft, scale = 0.9 })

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
		api.close(S)
		api.campaign.command(S, "order_recruit", { province = tostring(pid), unit = it.key },
			F("ui.msg.ordered_recruit", "Recruiting %s (%s)", fmt.unit(it.key), fmt.province(api.province(api.cv_of(S), pid))))
	end
	ui.button(win, x + w / 2, -172, w, 48, u.mercenary and F("cl.recruit.hire", "Hire for %s gold", fmt.milli(u.cost_gold_milli or 0))
		or F("cl.recruit.go", "Recruit for %s gold", fmt.milli(u.cost_gold_milli or 0)), ok and "primary" or "disabled", ok and api.planning(S), go, "recruits", "recruit_go")
	if ok and api.planning(S) then S.modal_enter = go end
end

-- The window "Recruit": every troop of the country by kind on the left, the chosen one on the right.
function M.open_recruit(S, pid, sel, quiet)
	local cv = api.cv_of(S)
	local p = api.province(cv, pid)
	local units = api.scenario_info(S, cv).units or {}
	local groups, first, chosen = {}, nil, nil
	for _, line in ipairs(p.troops or {}) do
		local key, why, detail = string.match(line, "^([^|]+)|([^|]*)|(.*)$")
		local it = { key = key or line, reason = key and reason(why, detail) or nil }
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
	-- to begin with: the best foot the treasury bears easily
	local gold = (api.player(cv).gold_milli or 0) / 2
	for _, it in ipairs(groups.foot or {}) do
		if not it.reason and (not first or (it.data.cost_gold_milli or 0) <= gold) then first = it end
	end
	chosen = chosen or first or (groups.foot and groups.foot[1])
	if not chosen then return end

	local win = api.modal(S, 1080, 620, F("cl.recruit.title", "Recruit in %s", fmt.province(p)), "recruits", quiet, { pages = { { -544, 42 }, { 42, 540 } } })
	S.window = "recruit"
	local y = 236
	for _, g in ipairs(GROUPS) do
		local list = groups[g] or {}
		ui.text(win, -516, y, 520, fmt.upper(T("cl.recruit.group." .. g, g)), { color = theme.ink_faint, scale = 0.82 })
		for i, it in ipairs(list) do
			local b = kit.button({ id = "troop_" .. fmt.unit_suffix(it.key), parent = win, x = -516 + 32 + (i - 1) * 68, y = y - 44, w = 64, h = 64, text = "",
				style = it == chosen and "active" or "normal", group = "modal", on_click = function()
					S.leaf_page = 2  -- on a phone held upright the troop itself is on the next page
					M.open_recruit(S, pid, it.key, true)
				end })
			local ic = kit.icon(b.node, 0, 0, 46, fmt.unit_suffix(it.key))
			if it.reason then gui.set_color(ic, vmath.vector4(1, 1, 1, 0.38)) end
		end
		if #list == 0 then ui.text(win, -516, y - 30, 500, T("cl.recruit.none", "nobody"), { color = theme.ink_faint }) end
		y = y - 98
	end
	ui.card(win, 290, 26, 472, 484)
	details(S, win, pid, chosen, 68, 444)
	if not kit.view.tall then ui.button(win, 290, -260, 200, 42, T("cl.btn.close", "Close"), "dark", true, function() api.close(S) end, nil, "close") end
end

return M
