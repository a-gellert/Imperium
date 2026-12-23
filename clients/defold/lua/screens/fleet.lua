-- screens/fleet.lua — the page "Fleet" of the realm window: our squadrons and shipyards, the one task the
-- fleet has this turn, and who is strong at sea. Rules live in the core (campaign_naval.cpp).

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")
local fmt = require("lua.ui.fmt")

local M = {}
local T, F = fmt.t, fmt.f
local api, ui

function M.init(campaign_api, realm_ui) api, ui = campaign_api, realm_ui end

-- { power, ships, country } of everybody who has ships, the strongest first.
local function ranking(cv)
	local list = {}
	for _, c in ipairs(cv.countries or {}) do
		if not c.eliminated and ((c.ships or 0) > 0 or c.id == cv.player_country) then list[#list + 1] = c end
	end
	table.sort(list, function(a, b)
		if a.sea_power ~= b.sea_power then return a.sea_power > b.sea_power end
		return a.id < b.id
	end)
	return list
end

local function ours(S, cv, me, win)
	local x, w = -526, 330
	ui.heading(win, x, 196, w, T("cl.fleet.ours", "Our fleet"))
	kit.icon(win, x + 30, 148, 58, "fleet")
	ui.text(win, x + 70, 162, w - 70, F("cl.fleet.ships", "Squadrons: %d of %d", me.ships or 0, me.ship_places or 0), { scale = 1.15 })
	local cost = (me.ships or 0) * (cv.ship_upkeep_milli or 0)
	ui.text(win, x + 70, 138, w - 70, F("cl.fleet.upkeep", "Upkeep: %s gold a turn", fmt.milli(cost)), { color = theme.ink_soft })
	local y = 104
	if (me.blockaded_by or 0) ~= 0 then
		local by = api.country_by_id(cv, me.blockaded_by)
		kit.icon(win, x + 12, y, 24, "blockade")
		ui.text(win, x + 32, y, w - 32, F("cl.fleet.blockaded", "Our harbours are blockaded: %s", fmt.country(by)), { color = theme.red_dark })
		y = y - 26
	end
	ui.text(win, x, y, w, F("cl.fleet.yards", "Ports that build ships: %d", me.ship_yards or 0), { color = theme.ink_soft })
	y = y - 24
	if (me.ships_building or 0) > 0 then
		kit.icon(win, x + 12, y, 22, "hourglass")
		ui.text(win, x + 32, y, w - 32, F("cl.fleet.building", "Being built: %d, ready in %d {turn|turns}", me.ships_building, me.ships_left or 0), { color = theme.good })
	end
	y = y - 40
	local function order(count, caption, bx, bw, style)
		local kind = count > 0 and "build_ships" or "scrap_ships"
		local payload = { count = tostring(math.abs(count)) }
		local ok, err = api.preview_ok(S, kind, payload)
		ui.button(win, bx, y, bw, 44, caption, style, ok and api.planning(S), function()
			if api.campaign.command(S, kind, payload, count > 0 and T("cl.msg.ships", "The shipyards are at work") or T("cl.msg.scrap", "A squadron is laid up")) then api.realm.open(S, "fleet", true) end
		end, count > 0 and "fleet" or nil, count > 0 and "ships_" .. count or "scrap")
		return ok, err
	end
	local gold = (cv.ship_gold_milli or 0)
	local ok, err = order(1, F("cl.fleet.build", "+%d for %s", 1, fmt.milli(gold)), x + w / 4 - 3, w / 2 - 8, "normal")
	local two = math.max(2, math.min(2 * (me.ship_yards or 1), (me.ship_places or 0) - (me.ships or 0)))
	order(two, F("cl.fleet.build", "+%d for %s", two, fmt.milli(gold * two)), x + w * 3 / 4 + 3, w / 2 - 8, "normal")
	y = y - 28
	if not ok then ui.text(win, x, y, w, fmt.error_text(err), { color = theme.red_dark, scale = 0.86 }) end
	y = y - 26
	order(-1, T("cl.fleet.scrap", "Lay up a squadron"), x + w / 2, w, "dark")
	ui.text(win, x, y - 36, w, F("cl.fleet.hint", "Coastal cities and ports give moorings; ships are built in ports. Without pay or moorings the fleet rots away."),
		{ wrap = true, h = 90, scale = 0.88, color = theme.ink_soft })
end

local function task(S, cv, me, win)
	local x, w = -170, 340
	ui.heading(win, x, 196, w, T("cl.fleet.task", "Task of the fleet"))
	local y = 158
	local function give(name, enemy)
		if api.campaign.command(S, "fleet_task", { task = name, enemy = enemy and tostring(enemy) or nil }, T("cl.fleet.done." .. name, name)) then api.realm.open(S, "fleet", true) end
	end
	local now = me.fleet_task or "guard"
	ui.button(win, x + w / 2, y, w, 44, T("cl.fleet.guard", "Guard our shores"), now == "guard" and "active" or "normal", api.planning(S), function() give("guard") end, "anchor", "fleet_guard")
	ui.text(win, x, y - 30, w, T("cl.fleet.guard.note", "Fights better at home and meets raiders."), { scale = 0.86, color = theme.ink_soft })
	y = y - 66
	local rows = 0
	for _, c in ipairs(cv.countries or {}) do
		if not c.eliminated and (c.ship_places or 0) > 0 and api.at_war(cv, me.id, c.id) and rows < 4 then
			rows = rows + 1
			ui.card(win, x + w / 2, y - 14, w, 76)
			kit.standard(win, { x = x + 26, y = y, w = 30, country = c })
			ui.text(win, x + 50, y + 2, w - 130, fmt.country(c), { scale = 1.05 })
			ui.text(win, x + w - 8, y + 2, 76, F("cl.fleet.their", "fleet: %d", c.ships or 0), { pivot = gui.PIVOT_E, color = theme.ink_soft })
			for i, name in ipairs({ "blockade", "raid" }) do
				local on = now == name and me.fleet_target == c.id
				local ok = on or api.preview_ok(S, "fleet_task", { task = name, enemy = tostring(c.id) })
				ui.button(win, x + w * (i == 1 and 0.27 or 0.73), y - 32, w * 0.44, 34, T("cl.fleet." .. name, name), on and "active" or "normal", ok and api.planning(S), function() give(name, c.id) end)
			end
			y = y - 84
		end
	end
	if rows == 0 then
		ui.text(win, x, y + 14, w, T("cl.fleet.no_foes", "We are not at war with anybody who has harbours."), { wrap = true, h = 40, color = theme.ink_faint })
		y = y - 30
	end
	ui.text(win, x, y + 16, w, T("cl.fleet.task.hint", "A blockade stops the trade of the enemy and starves his ports, and his armies cannot put to sea. A raid takes gold from the coast. A fleet much stronger than ours closes the crossings."),
		{ wrap = true, h = 110, scale = 0.88, color = theme.ink_soft })
end

local function powers(cv, me, win)
	local x, w = 196, 330
	ui.heading(win, x, 196, w, T("cl.fleet.powers", "Strength at sea"))
	local list = ranking(cv)
	local top = math.max(1, list[1] and list[1].sea_power or 1)
	local place = 0
	for i, c in ipairs(list) do if c.id == me.id then place = i end end
	local y = 164
	for i, c in ipairs(list) do
		-- ten strongest and ourselves
		if i <= 10 or c.id == me.id then
			local mine = c.id == me.id
			if mine then ui.card(win, x + w / 2, y, w, 34, theme.track) end
			kit.standard(win, { x = x + 18, y = y, w = 24, country = c })
			ui.text(win, x + 38, y + 6, 180, (place > 10 and mine and place .. ". " or "") .. fmt.country(c), { color = api.at_war(cv, me.id, c.id) and theme.red_dark or theme.ink })
			ui.bar(win, x + 38, y - 10, 210, (c.sea_power or 0) / top, mine and theme.gold or theme.blue)
			if (c.blockaded_by or 0) ~= 0 then kit.icon(win, x + w - 62, y, 24, "blockade") end
			ui.text(win, x + w - 8, y, 50, tostring(c.ships or 0), { pivot = gui.PIVOT_E, scale = 1.1 })
			y = y - 38
		end
	end
end

function M.draw(S, cv, realm, me, win)
	ours(S, cv, me, win)
	task(S, cv, me, win)
	powers(cv, me, win)
end

return M
