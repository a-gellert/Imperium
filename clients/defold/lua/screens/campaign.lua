-- screens/campaign.lua — the campaign screen: painted map with province tints, army tokens and
-- march paths; top bar with the treasury; right panel with the selected province or army;
-- modal windows (season report, event, diplomacy, build and recruit pickers, battle prompt,
-- campaign end). Every rule is checked by the core: the client sends commands through the
-- gateway, uses preview() to grey out options and shows the core's error keys.

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")
local fmt = require("lua.ui.fmt")
local l10n = require("lua.l10n")
local chronicle = require("lua.chronicle")
local realm_ui = require("lua.screens.realm")
local politics_ui = require("lua.screens.politics")

local M = {}

local BUILDINGS = { "farm", "market", "barracks", "temple", "walls" }
local RECRUITS = {
	"base:militia", "base:slingers", "base:spearmen", "base:swordsmen",
	"base:light_cavalry", "base:heavy_infantry",
}

local function v3(x, y) return vmath.vector3(x, y, 0) end
local T, F = fmt.t, fmt.f

-- ---------------------------------------------------------------------- helpers over the view

local function cv_of(S) return S.view and S.view.campaign end

local function country_by_id(cv, id)
	for _, c in ipairs(cv.countries or {}) do
		if c.id == id then return c end
	end
	return nil
end

local function player(cv) return country_by_id(cv, cv.player_country) end

local function province(cv, id) return (cv.provinces or {})[id] end

local function army_men(a)
	local men = 0
	for _, r in ipairs(a.regiments or {}) do men = men + (r.men or 0) end
	return men
end

local function at_war(cv, a, b)
	for _, w in ipairs(cv.wars or {}) do
		if w.active and ((w.a == a and w.b == b) or (w.a == b and w.b == a)) then return true end
	end
	return false
end

local function allied(cv, a, b)
	for _, p in ipairs(cv.alliances or {}) do
		if (p.a == a and p.b == b) or (p.a == b and p.b == a) then return true end
	end
	return false
end

local function relation(cv, a, b)
	for _, r in ipairs(cv.relations or {}) do
		if (r.a == a and r.b == b) or (r.a == b and r.b == a) then return r.value end
	end
	return 0
end

local function trade_with(cv, a, b)
	for _, t in ipairs(cv.trades or {}) do
		if t.active and ((t.buyer == a and t.seller == b) or (t.buyer == b and t.seller == a)) then return t end
	end
	return nil
end

local function truce_with(cv, a, b)
	for _, w in ipairs(cv.wars or {}) do
		if not w.active and ((w.a == a and w.b == b) or (w.a == b and w.b == a)) and (w.truce_until or 0) >= (cv.season or 0) then
			return w
		end
	end
	return nil
end

local function is_capital(cv, pid)
	for _, c in ipairs(cv.countries or {}) do
		if (c.capital == pid or c.original_capital == pid) and not c.eliminated then return true end
	end
	return false
end

-- Relative march effort by terrain; only orders the search, the core decides what is allowed.
local TERRAIN_COST = { plains = 2, forest = 3, hills = 3, mountains = 4 }

local function hostile_to(cv, who, pid)
	local p = province(cv, pid)
	return p ~= nil and ((p.controller ~= who and at_war(cv, who, p.controller)) or (p.owner ~= who and at_war(cv, who, p.owner)))
end

-- Cheapest routes from `from` to every province: { [id] = { cost, path } }. A route never
-- continues through hostile land. `rivers` is the set of river crossings ("lo-hi").
local function find_routes(cv, from, rivers)
	local me = cv.player_country
	local best = { [from] = { cost = 0, path = {} } }
	local done = {}
	while true do
		local cur
		for id, r in pairs(best) do
			if not done[id] and (cur == nil or r.cost < best[cur].cost or (r.cost == best[cur].cost and id < cur)) then cur = id end
		end
		if cur == nil then break end
		done[cur] = true
		if cur == from or not hostile_to(cv, me, cur) then
			local p = province(cv, cur)
			for _, nb in ipairs((p and p.neighbors) or {}) do
				local np = province(cv, nb)
				local cost = best[cur].cost + (TERRAIN_COST[np and np.terrain] or 2)
				if rivers and rivers[math.min(cur, nb) .. "-" .. math.max(cur, nb)] then cost = cost + 1 end
				if not done[nb] and (best[nb] == nil or cost < best[nb].cost) then
					local path = {}
					for i, id in ipairs(best[cur].path) do path[i] = id end
					path[#path + 1] = nb
					best[nb] = { cost = cost, path = path }
				end
			end
		end
	end
	best[from] = nil
	return best
end

-- ---------------------------------------------------------------------- construction

function M.new(app)
	local S = { app = app, gateway = app.gateway }
	S.root = kit.layer()
	S.frame_root = kit.layer(S.root)
	S.map_root = kit.layer(S.root)
	S.tint_root = kit.layer(S.root)
	S.path_root = kit.layer(S.root)
	S.label_root = kit.layer(S.root)
	S.token_root = kit.layer(S.root)
	S.chrome_root = kit.layer(S.root)
	S.panel_dyn = kit.layer(S.root)
	S.toast_root = kit.layer(S.root)
	S.modal_root = kit.layer(S.root)

	-- map frame
	kit.box({ parent = S.frame_root, x = theme.MAP_X + theme.MAP_W / 2, y = theme.MAP_Y + theme.MAP_H / 2,
		w = theme.MAP_W + 8, h = theme.MAP_H + 8, image = "panel_dark", slice = 18 })

	-- right panel
	kit.panel(S.chrome_root, theme.PANEL_X + theme.PANEL_W / 2, theme.PANEL_Y + theme.PANEL_H / 2, theme.PANEL_W, theme.PANEL_H)

	-- top bar
	local top_y = theme.TOP_Y + theme.TOP_H / 2
	kit.box({ parent = S.chrome_root, x = 640, y = top_y, w = 1272, h = theme.TOP_H - 4, image = "panel_dark", slice = 18 })
	S.top = {}
	S.top.shield = kit.box({ parent = S.chrome_root, x = 30, y = top_y, w = 30, h = 34, image = "shield" })
	S.top.name = kit.text({ parent = S.chrome_root, x = 52, y = top_y + 9, w = 190, h = 22, font = "heading", scale = 0.62, color = theme.gold_soft })
	S.top.season = kit.text({ parent = S.chrome_root, x = 52, y = top_y - 12, w = 220, h = 18, scale = 0.95, color = theme.cream })
	S.top.chips = {}
	local chip_x = 262
	for _, k in ipairs({ "gold", "grain", "recruits", "influence", "glory" }) do
		local icon = kit.icon(S.chrome_root, chip_x, top_y, 28, k)
		local txt = kit.text({ parent = S.chrome_root, x = chip_x + 18, y = top_y + 1, w = 80, h = 22, scale = 1.15, color = theme.cream })
		S.top.chips[k] = { icon = icon, text = txt }
		chip_x = chip_x + 108
	end
	local bx = 1272 - 4
	local function top_button(w, icon, text, on_click)
		bx = bx - w
		local b = kit.button({ parent = S.chrome_root, x = bx + w / 2, y = top_y, w = w - 6, h = 40, icon = icon, text = text,
			style = "dark", on_click = on_click })
		return b
	end
	S.top.lang = top_button(52, nil, "EN", function() app:toggle_language() end)
	S.top.menu = top_button(94, "menu", T("cl.btn.menu", "Menu"), function() app:open_menu() end)
	S.top.save = top_button(48, "save", "", function() M.save(S) end)
	S.top.diplo = top_button(146, "embassy", T("cl.btn.diplomacy", "Diplomacy"), function() M.open_diplomacy(S) end)
	S.top.realm = top_button(128, "realm", T("cl.btn.realm", "Realm"), function() realm_ui.open(S) end)

	-- map modes: who rules, how content, how rich, whose gods
	S.mode_btns = {}
	for i, m in ipairs({ "politics", "loyalty", "prosperity", "faith" }) do
		S.mode_btns[m] = kit.button({ parent = S.chrome_root, x = theme.MAP_X + theme.MAP_W - 146 + (i - 1) * 40, y = theme.MAP_Y + 24, w = 36, h = 34,
			icon = ({ politics = "occupied", loyalty = "alliance", prosperity = "prosperity", faith = "piety" })[m], style = "dark", on_click = function()
				S.map_mode = m
				M.refresh(S)
				M.toast(S, T("cl.mode." .. m, m))
			end })
	end

	-- end season button (bottom of the panel)
	S.end_btn = kit.button({ parent = S.chrome_root, x = theme.PANEL_X + theme.PANEL_W / 2, y = theme.PANEL_Y + 34,
		w = theme.PANEL_W - 28, h = 50, icon = "hourglass", text = T("cl.btn.end_season", "End season"), style = "primary",
		scale = 1.2, on_click = function() M.end_season(S) end })
	S.goal_btn = kit.button({ parent = S.chrome_root, x = theme.PANEL_X + theme.PANEL_W / 2, y = theme.PANEL_Y + 100,
		w = theme.PANEL_W - 28, h = 28, icon = "glory", text = "", on_click = function()
			if S.goal_warning then realm_ui.open(S, "houses") else M.open_goal(S) end
		end })
	S.orders_text = kit.text({ parent = S.chrome_root, x = theme.PANEL_X + 18, y = theme.PANEL_Y + 74, w = theme.PANEL_W - 36,
		h = 18, scale = 0.95, color = theme.ink_soft })
	gui.set_enabled(S.root, false)
	return S
end

-- ---------------------------------------------------------------------- open / map building

local function load_layout(scenario)
	local data = sys.load_resource("/data/maps/" .. scenario .. ".json")
	if not data then return nil end
	local ok, t = pcall(json.decode, data)
	if ok then return t end
	return nil
end

local function to_screen(S, x, y)
	return theme.MAP_X + x, theme.MAP_Y + theme.MAP_H - y
end

-- Labels and tokens shrink on maps with many small provinces.
local function ui_scale(S) return S.layout and S.layout.ui_scale or 1 end

local function build_map(S, scenario)
	if S.built_for == scenario then return end
	for _, n in ipairs(S.map_nodes or {}) do gui.delete_node(n) end
	S.map_nodes = {}
	S.tints = {}
	S.labels = {}
	S.layout = load_layout(scenario)
	if not S.layout then return end
	local tex = "map_" .. scenario
	local base = kit.box({ parent = S.map_root, x = theme.MAP_X + theme.MAP_W / 2, y = theme.MAP_Y + theme.MAP_H / 2,
		w = theme.MAP_W, h = theme.MAP_H, image = scenario .. "_base", texture = tex })
	S.map_nodes[#S.map_nodes + 1] = base
	for _, p in ipairs(S.layout.provinces) do
		local m = p.mask
		local x, y = to_screen(S, m.x + m.w / 2, m.y + m.h / 2)
		local tint = kit.box({ parent = S.tint_root, x = x, y = y, w = m.w, h = m.h, image = m.image, texture = tex })
		S.tints[p.id] = tint
		S.map_nodes[#S.map_nodes + 1] = tint
		local cx, cy = to_screen(S, p.center[1], p.center[2])
		local g = kit.group(S.label_root, cx, cy)
		local ui = ui_scale(S)
		gui.set_scale(g, vmath.vector3(ui, ui, 1))
		local name = kit.text({ parent = g, x = 0, y = 24, w = 150, h = 20, font = "label", pivot = gui.PIVOT_CENTER,
			color = theme.cream, outline = theme.rgb(40, 26, 14), scale = 0.92 })
		local icons = {}
		for i = 1, 5 do icons[i] = kit.icon(g, 0, 6, 18, "capital") end
		S.labels[p.id] = { group = g, name = name, icons = icons }
		S.map_nodes[#S.map_nodes + 1] = g
	end
	S.built_for = scenario
end

function M.show(S, on)
	gui.set_enabled(S.root, on)
end

-- Opens a new session for `scenario` (or adopts an already restored view).
-- o = { seed, intro = show the goal first, before = snapshot from the save }.
function M.open(S, scenario, restored_view, o)
	o = o or {}
	S.scenario = scenario
	S.sel_army = nil
	S.reach, S.reach_key = nil, nil
	S.hover_prov = nil
	S.prev_cv = nil
	S.token_pos = {}
	S.message = nil
	M.close_modals(S)
	local g = S.gateway
	local view = restored_view
	if not view then
		g:close()
		if not g:is_available() then
			S.view = nil
			M.toast(S, T("ui.msg.no_native", "sim_ext is not linked"), true)
			return false
		end
		local path = "/data/" .. scenario .. ".json"
		local data = sys.load_resource(path)
		if not data then
			M.toast(S, F("ui.msg.scenario_missing", "missing %s", path, "-"), true)
			return false
		end
		local err
		view, err = g:open(scenario, { scenario_json = data, seed = o.seed or 42, session_id = "s1", player = o.player })
		if not view then
			M.toast(S, F("ui.msg.open_failed", "open failed %s", tostring(err)), true)
			return false
		end
	end
	S.view = view
	S.app.store:apply(view.revision, view, scenario)
	build_map(S, scenario)
	local cv = cv_of(S)
	local me = player(cv)
	S.sel_prov = me and (me.capital ~= 0 and me.capital or me.original_capital) or 1
	S.prev_cv = o.before or M.snapshot(cv)
	M.refresh(S)
	if o.intro then
		M.open_goal(S)
	elseif view.phase == "planning" then
		M.check_event(S)
	elseif view.phase == "finished" then
		M.open_game_over(S)
	elseif view.phase == "fighting" or view.phase == "report" then
		S.app:open_campaign_battle(cv)  -- saved in the middle of a battle
	else
		M.continue_after_battle(S)
	end
	return true
end

function M.sync(S)
	local view, err = S.gateway:query()
	if not view then
		M.toast(S, tostring(err), true)
		return nil
	end
	S.app.store:apply(view.revision, view, S.scenario)
	S.view = view
	return view
end

-- Summary used by the season report to show what changed.
function M.snapshot(cv)
	if not cv then return nil end
	local me = player(cv)
	local owned = 0
	for _, p in ipairs(cv.provinces or {}) do
		if p.controller == cv.player_country then owned = owned + 1 end
	end
	return {
		season = cv.season,
		gold = me and me.gold_milli or 0,
		grain = me and me.grain_milli or 0,
		glory = me and me.glory or 0,
		recruits = me and me.recruits or 0,
		provinces = owned,
	}
end

-- ---------------------------------------------------------------------- refresh

local scenario_info, mode_color  -- defined below, next to the map

local function refresh_top(S, cv)
	local me = player(cv)
	local color = theme.country_color(me)
	gui.set_color(S.top.shield, color)
	gui.set_text(S.top.name, me and fmt.country(me) or "-")
	gui.set_text(S.top.season, F("cl.top.season", "Season %d of %d · %s", cv.season, cv.seasons_total, fmt.season(cv.season_name)))
	local values = {
		gold = me and fmt.milli(me.gold_milli) or "-",
		grain = me and fmt.milli(me.grain_milli) or "-",
		recruits = me and fmt.int(me.recruits) or "-",
		influence = me and fmt.int(me.influence) or "-",
		glory = me and fmt.int(me.glory) or "-",
	}
	for k, chip in pairs(S.top.chips) do
		gui.set_text(chip.text, values[k])
		local warn = (k == "gold" and me and me.gold_milli < 0) or (k == "grain" and me and me.grain_milli <= 0)
		gui.set_color(chip.text, warn and theme.rgb(255, 140, 110) or theme.cream)
	end
	kit.set_button(S.top.lang, { text = string.upper(l10n.lang()) })
	kit.set_button(S.top.menu, { text = T("cl.btn.menu", "Menu") })
	local has_realm = scenario_info(S, cv).realm ~= nil
	kit.set_button(S.top.realm, { text = T("cl.btn.realm", "Realm"), visible = has_realm })
	for m, b in pairs(S.mode_btns) do
		kit.set_button(b, { visible = has_realm, style = (S.map_mode or "politics") == m and "active" or "dark" })
	end
	kit.set_button(S.top.diplo, { text = T("cl.btn.diplomacy", "Diplomacy"), enabled = not cv.finished })
end

local function planning(S)
	local v = S.view
	return v and v.phase == "planning" and not v.campaign.finished
end

-- Uses preview() to tell which drafts the core would accept right now.
local function preview_ok(S, kind, payload)
	local env = {
		session_id = S.gateway.session_id,
		expected_revision = S.gateway.revision,
		request_id = "preview-" .. kind,
		kind = kind,
		payload = payload,
	}
	local forecast, err = S.gateway:preview({ env })
	if not forecast then return false, err end
	if forecast.ok == false then
		local e = forecast.error or {}
		return false, string.format("%s: %s (%s) %s", tostring(e.code), tostring(e.key), tostring(e.field), tostring(e.detail))
	end
	return true
end

-- Scenario facts the view does not carry: victory conditions and river crossings.
scenario_info = function(S, cv)
	if S.info and S.info.scenario == S.scenario then return S.info end
	local info = { scenario = S.scenario, victory = {}, rivers = {} }
	local ok, t = pcall(json.decode, sys.load_resource("/data/" .. tostring(S.scenario) .. ".json") or "{}")
	if ok and type(t) == "table" then
		info.victory = t.victory or {}
		info.realm = t.realm
		info.politics = t.politics
		info.countries = t.countries
		local by_key = {}
		for _, p in ipairs(cv.provinces or {}) do by_key[p.key] = p.id end
		for _, e in ipairs(t.river_edges or {}) do
			local a, b = by_key[e[1]], by_key[e[2]]
			if a and b then info.rivers[math.min(a, b) .. "-" .. math.max(a, b)] = true end
		end
	end
	S.info = info
	return info
end

local function selected_army(S, cv)
	for _, a in ipairs(cv.armies or {}) do
		if a.id == S.sel_army then return a end
	end
	return nil
end

-- Provinces the selected army can be ordered to this season: { [id] = path }. The core's
-- preview confirms every candidate, cheapest first, until it runs out of movement points.
local function update_reach(S, cv)
	local a = S.sel_army and selected_army(S, cv)
	if not a or not a.alive or a.country ~= cv.player_country or not planning(S) then
		S.reach, S.reach_key = nil, nil
		return
	end
	local key = a.id .. ":" .. tostring(S.gateway.session_id) .. ":" .. tostring(S.gateway.revision)
	if S.reach_key == key then return end
	S.reach_key = key
	S.reach = {}
	local list = {}
	for id, r in pairs(find_routes(cv, a.province, scenario_info(S, cv).rivers)) do
		list[#list + 1] = { id = id, cost = r.cost, path = r.path }
	end
	table.sort(list, function(x, y)
		if x.cost ~= y.cost then return x.cost < y.cost end
		return x.id < y.id
	end)
	local limit
	for _, r in ipairs(list) do
		if limit and r.cost >= limit then break end
		local ok, err = preview_ok(S, "set_order", { army = tostring(a.id), path = table.concat(r.path, ","), siege = "1", priority = "0" })
		if ok then
			S.reach[r.id] = r.path
		elseif string.find(tostring(err), "insufficient_movement_points", 1, true) then
			limit = r.cost
		end
	end
end

-- Province colour of the current map mode; nil means the usual colour of the owner.
mode_color = function(S, cv, p)
	local mode = S.map_mode or "politics"
	local realm = scenario_info(S, cv).realm
	if mode == "politics" or not realm then return nil end
	if mode == "faith" then
		local best, share = nil, -1
		for i, t in ipairs(realm.traditions) do
			if (p.faith and p.faith[i] or 0) > share then best, share = t.key, p.faith and p.faith[i] or 0 end
		end
		return realm_ui.FAITH_COLOR[best]
	end
	-- red to green over the useful part of the scale
	local v = mode == "loyalty" and ((p.loyalty or 0) - 20) / 70 or ((p.prosperity or 0) - 50) / 70
	v = math.max(0, math.min(1, v))
	return vmath.vector4(0.78 - 0.5 * v, 0.2 + 0.42 * v, 0.14 + 0.06 * v, 1)
end

local function refresh_map(S, cv)
	local me = cv.player_country
	for _, p in ipairs(cv.provinces or {}) do
		local tint = S.tints[p.id]
		if tint then
			local owner = country_by_id(cv, p.controller)
			local col = mode_color(S, cv, p) or theme.country_color(owner)
			local a = 0.46
			if p.id == S.sel_prov then a = 0.78 elseif p.id == S.hover_prov then a = 0.6 end
			if S.reach then
				if S.reach[p.id] then
					col = theme.lighten(col, 0.18)
					a = p.id == S.hover_prov and 0.82 or 0.66
				elseif p.id ~= S.sel_prov then
					a = p.id == S.hover_prov and 0.42 or 0.3
				end
			end
			gui.cancel_animations(tint, "color")
			gui.set_color(tint, theme.with_alpha(col, a))
			if p.id == S.sel_prov then
				gui.animate(tint, "color.w", 0.62, gui.EASING_INOUTSINE, 0.9, 0, nil, gui.PLAYBACK_LOOP_PINGPONG)
			end
		end
		local lab = S.labels[p.id]
		if lab then
			gui.set_text(lab.name, fmt.province(p))
			local icons = {}
			if is_capital(cv, p.id) then icons[#icons + 1] = "capital" end
			if p.fortress then icons[#icons + 1] = "fort" end
			if p.has_walls and not p.fortress then icons[#icons + 1] = "walls" end
			if p.besieged then icons[#icons + 1] = "siege" end
			if p.occupied then icons[#icons + 1] = "occupied" end
			if p.famine then icons[#icons + 1] = "famine" end
			if p.owner == me and ((p.build_queued or "") ~= "" or (p.recruit_queued or "") ~= "") then icons[#icons + 1] = "hourglass" end
			local n = math.min(#icons, 5)
			for i = 1, 5 do
				local node = lab.icons[i]
				if i <= n then
					gui.set_enabled(node, true)
					gui.play_flipbook(node, "icon_" .. icons[i])
					gui.set_position(node, v3((i - (n + 1) / 2) * 19, 6))
				else
					gui.set_enabled(node, false)
				end
			end
		end
	end
end

local function center_of(S, pid)
	local p = S.layout and S.layout.provinces[pid]
	if not p then return 0, 0 end
	return to_screen(S, p.center[1], p.center[2])
end

local function refresh_tokens(S, cv)
	kit.delete(S.token_dyn)
	S.token_dyn = kit.group(S.token_root, 0, 0)
	S.token_nodes = {}
	local by_prov = {}
	for _, a in ipairs(cv.armies or {}) do
		if a.alive and a.province and a.province > 0 then
			by_prov[a.province] = by_prov[a.province] or {}
			table.insert(by_prov[a.province], a)
		end
	end
	local new_pos = {}
	local ui = ui_scale(S)
	for pid, list in pairs(by_prov) do
		local cx, cy = center_of(S, pid)
		-- the player's armies first, at most three tokens; the rest is a "+N" badge
		table.sort(list, function(x, y)
			local px, py = x.country == cv.player_country, y.country == cv.player_country
			if px ~= py then return px end
			return x.id < y.id
		end)
		local extra = math.max(0, #list - 3)
		local n = math.min(#list, 3) + (extra > 0 and 1 or 0)
		if extra > 0 then
			local more = kit.group(S.token_dyn, cx + (n - (n + 1) / 2) * 30 * ui, cy - 20 * ui)
			gui.set_scale(more, vmath.vector3(ui, ui, 1))
			kit.box({ parent = more, x = 0, y = 0, w = 30, h = 22, image = "bar", slice = 8, color = theme.rgb(40, 26, 14, 0.85) })
			kit.text({ parent = more, x = 0, y = 1, w = 30, h = 16, text = "+" .. extra, pivot = gui.PIVOT_CENTER, color = theme.cream, scale = 0.9 })
		end
		for i, a in ipairs(list) do
			if i > 3 then break end
			local x = cx + (i - (n + 1) / 2) * 30 * ui
			local y = cy - 20 * ui
			local c = country_by_id(cv, a.country)
			local g = kit.group(S.token_dyn, x, y)
			gui.set_scale(g, vmath.vector3(ui, ui, 1))
			if S.sel_army == a.id then
				local glow = kit.box({ parent = g, x = 0, y = 0, w = 58, h = 58, image = "soft", color = theme.with_alpha(theme.gold_soft, 0.95) })
				gui.animate(glow, "scale", v3(1.25, 1.25), gui.EASING_INOUTSINE, 0.7, 0, nil, gui.PLAYBACK_LOOP_PINGPONG)
			end
			local shield = kit.box({ parent = g, x = 0, y = 0, w = 26, h = 30, image = "shield", color = theme.country_color(c) })
			local men = kit.text({ parent = g, x = 0, y = -21, w = 50, h = 14, font = "label", scale = 0.68, pivot = gui.PIVOT_CENTER,
				text = fmt.men_short(army_men(a)), color = theme.cream, outline = theme.rgb(30, 20, 10) })
			if not a.supplied then kit.icon(g, 11, 11, 14, "famine") end
			if a.country == cv.player_country and a.has_order then kit.icon(g, -11, 11, 14, "march") end
			S.token_nodes[#S.token_nodes + 1] = { node = shield, army = a }
			-- slide from the previous position after a season
			local old = S.token_pos and S.token_pos[a.id]
			if old and (old.x ~= x or old.y ~= y) then
				gui.set_position(g, v3(old.x, old.y))
				gui.animate(g, "position", v3(x, y), gui.EASING_INOUTQUAD, 0.7)
			end
			new_pos[a.id] = { x = x, y = y }
			local _ = men
		end
	end
	S.token_pos = new_pos
end

local function draw_dashes(parent, x0, y0, x1, y1, color, skip0, skip1)
	local dx, dy = x1 - x0, y1 - y0
	local len = math.sqrt(dx * dx + dy * dy)
	if len < 1 then return end
	local ux, uy = dx / len, dy / len
	local ang = math.atan2(dy, dx)
	local s = skip0 or 0
	local stop = len - (skip1 or 0)
	while s < stop do
		local e = math.min(stop, s + 9)
		local mx, my = x0 + ux * (s + e) / 2, y0 + uy * (s + e) / 2
		local d = kit.box({ parent = parent, x = mx, y = my, w = e - s, h = 4, image = "white", color = color })
		gui.set_rotation(d, vmath.vector3(0, 0, math.deg(ang)))
		s = s + 14
	end
	return ang
end

-- Dashed route with an arrow head at the destination.
local function draw_route(S, from, path, first, col)
	local x0, y0 = center_of(S, from)
	for i = first, #path do
		local x1, y1 = center_of(S, path[i])
		local ang = draw_dashes(S.path_dyn, x0, y0, x1, y1, col, 18, 20)
		if i == #path and ang then
			local tip = kit.box({ parent = S.path_dyn, x = x1 - math.cos(ang) * 22, y = y1 - math.sin(ang) * 22, w = 22, h = 22,
				image = "arrow", color = col })
			gui.set_rotation(tip, vmath.vector3(0, 0, math.deg(ang)))
		end
		x0, y0 = x1, y1
	end
end

local function refresh_paths(S, cv)
	kit.delete(S.path_dyn)
	S.path_dyn = kit.group(S.path_root, 0, 0)
	-- where the selected army can go: a ring per province, red where it means fighting
	local sel = S.reach and selected_army(S, cv)
	if sel then
		for pid in pairs(S.reach) do
			local cx, cy = center_of(S, pid)
			local col = hostile_to(cv, cv.player_country, pid) and theme.rgb(255, 120, 90, 0.95) or theme.rgb(255, 244, 200, 0.9)
			local d = (pid == S.hover_prov and 58 or 48) * ui_scale(S)
			kit.box({ parent = S.path_dyn, x = cx, y = cy - 20 * ui_scale(S), w = d, h = d, image = "ring", color = col })
		end
		if S.hover_prov and S.reach[S.hover_prov] then
			draw_route(S, sel.province, S.reach[S.hover_prov], 1, theme.with_alpha(theme.gold_soft, 0.75))
		end
	end
	for _, a in ipairs(cv.armies or {}) do
		if a.alive and a.country == cv.player_country and a.has_order and a.path and #a.path > 0 then
			local col = (S.sel_army == a.id) and theme.gold_soft or theme.rgb(255, 246, 225, 0.9)
			draw_route(S, a.province, a.path, (a.path_index or 0) + 1, col)
		end
	end
end

-- ---------------------------------------------------------------------- right panel

local PX, PW = theme.PANEL_X, theme.PANEL_W
local LEFT = PX + 20

local function bar(parent, x, y, w, value, max, color)
	kit.box({ parent = parent, x = x + w / 2, y = y, w = w, h = 12, image = "bar", slice = 6, color = theme.rgb(120, 100, 76, 0.35) })
	local frac = math.max(0, math.min(1, (max > 0) and value / max or 0))
	if frac > 0 then
		kit.box({ parent = parent, x = x + w * frac / 2, y = y, w = math.max(12, w * frac), h = 12, image = "bar", slice = 6, color = color })
	end
end

local function stat_row(parent, y, icon, label, value)
	kit.icon(parent, LEFT + 10, y, 22, icon)
	kit.text({ parent = parent, x = LEFT + 28, y = y, w = 160, h = 18, text = label, color = theme.ink_soft })
	kit.text({ parent = parent, x = PX + PW - 20, y = y, w = 150, h = 18, text = value, pivot = gui.PIVOT_E, scale = 1.1 })
end

local function section(parent, y, title)
	kit.text({ parent = parent, x = LEFT, y = y, w = PW - 40, h = 16, text = string.upper(title), color = theme.ink_faint, scale = 0.85 })
	kit.box({ parent = parent, x = PX + PW / 2, y = y - 11, w = PW - 40, h = 1, image = "white", color = theme.rgb(140, 110, 70, 0.45) })
end

local function province_panel(S, cv, P)
	local p = province(cv, S.sel_prov)
	if not p then return end
	local me = cv.player_country
	local owner = country_by_id(cv, p.owner)
	local controller = country_by_id(cv, p.controller)
	local top = PX and (theme.PANEL_Y + theme.PANEL_H - 26)
	kit.box({ parent = P, x = LEFT + 12, y = top - 2, w = 24, h = 28, image = "shield", color = theme.country_color(owner) })
	local title = kit.text({ parent = P, x = LEFT + 32, y = top, w = PW - 70, h = 30, font = "heading", scale = 0.8, text = fmt.province(p), color = theme.ink })
	kit.fit_text(title, PW - 70, 0.8, 0.5)
	local sub = F("cl.prov.owner_line", "%s · %s · %s", fmt.country(owner), fmt.terrain(p.terrain), fmt.culture(p.culture))
	kit.text({ parent = P, x = LEFT, y = top - 28, w = PW - 40, h = 18, text = sub, color = theme.ink_soft })
	local y = top - 50
	if p.occupied and controller then
		kit.icon(P, LEFT + 9, y, 20, "occupied")
		kit.text({ parent = P, x = LEFT + 24, y = y, w = PW - 60, h = 18, text = F("cl.prov.occupied", "Occupied by %s", fmt.country(controller)), color = theme.red })
		y = y - 22
	end
	local flags = {}
	if is_capital(cv, p.id) then flags[#flags + 1] = { "capital", T("cl.flag.capital", "Capital") } end
	if p.fortress then flags[#flags + 1] = { "fort", T("cl.flag.fortress", "Fortress") } end
	if p.has_walls then flags[#flags + 1] = { "walls", T("cl.flag.walls", "Walls") } end
	if p.besieged then flags[#flags + 1] = { "siege", T("cl.flag.besieged", "Under siege") } end
	if p.famine then flags[#flags + 1] = { "famine", T("cl.flag.famine", "Famine") } end
	local goods = fmt.goods(p.goods)
	if goods then flags[#flags + 1] = { "trade", goods } end
	local fx = LEFT
	for _, f in ipairs(flags) do
		kit.icon(P, fx + 9, y, 20, f[1])
		local t = kit.text({ parent = P, x = fx + 22, y = y, w = 120, h = 18, text = f[2], scale = 0.9 })
		fx = fx + 30 + kit.text_width(t)
		if fx > PX + PW - 60 then
			fx = LEFT
			y = y - 22
		end
	end
	if #flags > 0 then y = y - 26 end

	section(P, y, T("cl.sec.province", "Province"))
	y = y - 30
	stat_row(P, y, "recruits", T("cl.stat.population", "Population"), fmt.int(p.population))
	if scenario_info(S, cv).realm then
		y = y - 26
		stat_row(P, y, "prosperity", T("cl.stat.prosperity", "Prosperity"), string.format("%d%%", p.prosperity or 0))
	end
	y = y - 26
	kit.icon(P, LEFT + 10, y, 22, "temple")
	kit.text({ parent = P, x = LEFT + 28, y = y, w = 100, h = 18, text = T("cl.stat.loyalty", "Loyalty"), color = theme.ink_soft })
	local loy = p.loyalty or 0
	bar(P, LEFT + 130, y, PW - 200, loy, 100, loy >= 60 and theme.green or (loy >= 35 and theme.gold or theme.red))
	kit.text({ parent = P, x = PX + PW - 20, y = y, w = 40, h = 18, text = tostring(loy), pivot = gui.PIVOT_E, scale = 1.1 })
	y = y - 26
	if (p.max_resilience or 0) > 0 then
		kit.icon(P, LEFT + 10, y, 22, "fort")
		kit.text({ parent = P, x = LEFT + 28, y = y, w = 100, h = 18, text = T("cl.stat.resilience", "Defence"), color = theme.ink_soft })
		bar(P, LEFT + 130, y, PW - 200, p.resilience or 0, p.max_resilience, theme.blue)
		kit.text({ parent = P, x = PX + PW - 20, y = y, w = 60, h = 18, text = string.format("%d/%d", p.resilience or 0, p.max_resilience),
			pivot = gui.PIVOT_E, scale = 1.0 })
		y = y - 26
	end

	section(P, y, T("cl.sec.buildings", "Buildings"))
	y = y - 34
	if scenario_info(S, cv).realm then
		local list = {}
		for i, b in ipairs(p.buildings or {}) do list[i] = { b, p.levels and p.levels[i] or 1 } end
		if (p.build_queued or "") ~= "" and realm_ui.level_of(p, p.build_queued) == 0 then list[#list + 1] = { p.build_queued, 0 } end
		for i = 1, math.max(p.slots or 0, #list) do
			local x = LEFT + 20 + (i - 1) * 42
			kit.box({ parent = P, x = x, y = y - 4, w = 38, h = 46, image = "bar", slice = 7, color = theme.rgb(120, 100, 76, 0.18) })
			local it = list[i]
			if it then
				local ic = kit.icon(P, x, y, 32, it[1])
				if it[2] == 0 then gui.set_color(ic, vmath.vector4(1, 1, 1, 0.5)) end
				for l = 1, it[2] do
					kit.box({ parent = P, x = x + (l - (it[2] + 1) / 2) * 9, y = y - 21, w = 7, h = 7, image = "circle", color = theme.gold })
				end
				if p.build_queued == it[1] then kit.icon(P, x + 12, y + 12, 16, "hourglass") end
			end
		end
	else
		local have = {}
		for _, b in ipairs(p.buildings or {}) do have[b] = true end
		for i, b in ipairs(BUILDINGS) do
			local x = LEFT + 22 + (i - 1) * 66
			local ic = kit.icon(P, x, y, 32, b)
			local queued = p.build_queued == b
			if not have[b] then gui.set_color(ic, vmath.vector4(1, 1, 1, queued and 0.75 or 0.22)) end
			local lt = kit.text({ parent = P, x = x, y = y - 24, w = 64, h = 14, text = fmt.building(b), pivot = gui.PIVOT_CENTER, scale = 0.8,
				color = have[b] and theme.ink or theme.ink_faint })
			kit.fit_text(lt, 62, 0.8, 0.55)
			if queued then kit.icon(P, x + 13, y + 12, 16, "hourglass") end
		end
	end
	y = y - 50
	local mine = p.owner == me and p.controller == me
	if (p.build_queued or "") ~= "" then
		kit.icon(P, LEFT + 9, y, 18, "hourglass")
		local bt = kit.text({ parent = P, x = LEFT + 22, y = y, w = PW - 150, h = 18,
			text = F("cl.prov.building", "Building: %s (%d season(s) left)", fmt.building(p.build_queued), p.build_left or 0) })
		kit.fit_text(bt, PW - 146, 1, 0.6)
		if mine and planning(S) then
			kit.button({ parent = P, x = PX + PW - 58, y = y, w = 78, h = 24, text = T("cl.btn.cancel", "Cancel"), scale = 0.85,
				on_click = function() M.command(S, "cancel_build", { province = tostring(p.id) }, F("cl.msg.build_cancelled", "Construction cancelled: %s", fmt.province(p))) end })
		end
		y = y - 26
	end
	if (p.recruit_queued or "") ~= "" then
		kit.icon(P, LEFT + 9, y, 18, fmt.unit_suffix(p.recruit_queued))
		kit.text({ parent = P, x = LEFT + 22, y = y, w = PW - 150, h = 18,
			text = F("cl.prov.recruiting", "Recruiting: %s (%d)", fmt.unit(p.recruit_queued), p.recruit_left or 0) })
		if mine and planning(S) then
			kit.button({ parent = P, x = PX + PW - 58, y = y, w = 78, h = 24, text = T("cl.btn.cancel", "Cancel"), scale = 0.85,
				on_click = function() M.command(S, "cancel_recruit", { province = tostring(p.id) }, F("cl.msg.recruit_cancelled", "Recruitment cancelled: %s", fmt.province(p))) end })
		end
		y = y - 26
	end
	y = y - 6
	if mine then
		local can = planning(S)
		kit.button({ parent = P, x = LEFT + 80, y = y, w = 160, h = 36, icon = scenario_info(S, cv).realm and "capital" or "farm",
			text = scenario_info(S, cv).realm and T("cl.btn.city", "City") or T("cl.btn.build", "Build"), enabled = can or scenario_info(S, cv).realm ~= nil,
			on_click = function() M.open_build(S, p.id) end })
		kit.button({ parent = P, x = PX + PW - 100, y = y, w = 160, h = 36, icon = "recruits", text = T("cl.btn.recruit", "Recruit"), enabled = can,
			on_click = function() M.open_recruit(S, p.id) end })
		y = y - 46
	elseif owner and owner.id ~= me then
		local can = planning(S)
		if p.controller == me and at_war(cv, me, p.owner) then
			-- occupied by us: end the war and keep it
			kit.button({ parent = P, x = LEFT + 80, y = y, w = 160, h = 36, icon = "peace", style = "good", text = T("cl.btn.demand", "Demand it"), enabled = can,
				on_click = function()
					M.command(S, "propose_peace", { enemy = tostring(p.owner), terms = "cede", province = tostring(p.id) },
						F("cl.msg.demand", "Peace: %s is ours", fmt.province(p)))
				end })
		else
			kit.button({ parent = P, x = LEFT + 80, y = y, w = 160, h = 36, icon = "claim", text = T("cl.btn.claim", "Claim"), enabled = can,
				on_click = function() M.command(S, "set_claim", { province = tostring(p.id) }, F("cl.msg.claim", "Claim on %s", fmt.province(p))) end })
		end
		kit.button({ parent = P, x = PX + PW - 100, y = y, w = 160, h = 36, icon = "embassy", text = T("cl.btn.diplomacy", "Diplomacy"),
			enabled = not cv.finished, on_click = function() M.open_diplomacy(S, owner.id) end })
		y = y - 46
	end

	-- armies in the province
	local here = {}
	for _, a in ipairs(cv.armies or {}) do
		if a.alive and a.province == p.id then here[#here + 1] = a end
	end
	if #here > 0 then
		section(P, y, T("cl.sec.armies", "Armies"))
		y = y - 28
		for i, a in ipairs(here) do
			if y < theme.PANEL_Y + 130 then  -- keep clear of the goal line
				kit.text({ parent = P, x = LEFT, y = y + 4, w = PW - 40, h = 16, text = F("cl.army.more", "... and %d more", #here - i + 1), color = theme.ink_soft })
				break
			end
			local c = country_by_id(cv, a.country)
			local own = a.country == me
			local label = string.format("%s · %s", fmt.army(a, a.id), F("cl.army.men", "%s men", fmt.int(army_men(a))))
			if own then
				kit.button({ parent = P, x = PX + PW / 2, y = y, w = PW - 40, h = 30, text = label, style = "normal",
					on_click = function() M.select_army(S, a.id) end })
				kit.box({ parent = P, x = LEFT + 14, y = y, w = 18, h = 21, image = "shield", color = theme.country_color(c) })
			else
				kit.box({ parent = P, x = LEFT + 10, y = y, w = 18, h = 21, image = "shield", color = theme.country_color(c) })
				kit.text({ parent = P, x = LEFT + 26, y = y, w = PW - 60, h = 18, text = fmt.country(c) .. " · " .. label })
			end
			y = y - 34
		end
	end
end

local function army_panel(S, cv, P)
	local a
	for _, x in ipairs(cv.armies or {}) do
		if x.id == S.sel_army then a = x end
	end
	if not a or not a.alive then
		S.sel_army = nil
		return province_panel(S, cv, P)
	end
	local c = country_by_id(cv, a.country)
	local top = theme.PANEL_Y + theme.PANEL_H - 26
	kit.box({ parent = P, x = LEFT + 12, y = top - 2, w = 24, h = 28, image = "shield", color = theme.country_color(c) })
	local title = kit.text({ parent = P, x = LEFT + 32, y = top, w = PW - 70, h = 30, font = "heading", scale = 0.8, text = fmt.army(a, a.id) })
	kit.fit_text(title, PW - 70, 0.8, 0.5)
	local here = province(cv, a.province)
	kit.text({ parent = P, x = LEFT, y = top - 28, w = PW - 40, h = 18, color = theme.ink_soft,
		text = F("cl.army.where", "In %s · %s men", fmt.province(here), fmt.int(army_men(a))) })
	local y = top - 52
	kit.icon(P, LEFT + 9, y, 20, a.supplied and "supplied" or "famine")
	kit.text({ parent = P, x = LEFT + 24, y = y, w = PW - 60, h = 18,
		text = a.supplied and F("cl.army.supplied", "Supplied · baggage %s", fmt.milli(a.baggage_grain_milli)) or T("cl.army.hungry", "Out of supply!"),
		color = a.supplied and theme.ink or theme.red })
	local general = politics_ui.holder(c, "general", a.id)
	if #(c.houses or {}) > 0 then
		y = y - 24
		kit.icon(P, LEFT + 9, y, 20, "glory")
		local gt = kit.text({ parent = P, x = LEFT + 24, y = y, w = PW - 60, h = 18, color = general and theme.ink or theme.ink_faint,
			text = general and F("cl.army.general", "%s, command %d", politics_ui.person_name(S, cv, c, general.house, general.name), general.skills[1])
				or T("cl.army.no_general", "Nobody leads this army") })
		kit.fit_text(gt, PW - 64, 1, 0.6)
	end
	y = y - 30
	section(P, y, T("cl.sec.regiments", "Regiments"))
	y = y - 26
	for i, r in ipairs(a.regiments or {}) do
		if i > 9 then
			kit.text({ parent = P, x = LEFT, y = y, w = PW - 40, h = 16, text = F("cl.army.more", "... and %d more", #a.regiments - 9), color = theme.ink_soft })
			y = y - 20
			break
		end
		kit.icon(P, LEFT + 10, y, 22, fmt.unit_suffix(r.unit_key))
		local nt = kit.text({ parent = P, x = LEFT + 26, y = y, w = 130, h = 16, text = fmt.unit(r.unit_key), scale = 0.92 })
		kit.fit_text(nt, 128, 0.92, 0.6)
		bar(P, LEFT + 160, y, PW - 264, r.men or 0, math.max(1, r.max_men or 100), theme.country_color(c))
		kit.text({ parent = P, x = PX + PW - 20, y = y, w = 60, h = 16, text = string.format("%d/%d", r.men or 0, r.max_men or 0), pivot = gui.PIVOT_E, scale = 0.9 })
		y = y - 24
	end
	y = y - 6
	section(P, y, T("cl.sec.order", "Order"))
	y = y - 26
	local order
	if a.has_order and a.path and #a.path > 0 then
		local names = {}
		for i = (a.path_index or 0) + 1, #a.path do names[#names + 1] = fmt.province(province(cv, a.path[i])) end
		order = F("cl.army.order_march", "March: %s", table.concat(names, " → "))
	else
		order = T("cl.army.no_order", "No orders. Click a province on the map to march there.")
	end
	local ot = kit.text({ parent = P, x = LEFT, y = y - 10, w = PW - 40, h = 40, text = order, wrap = true })
	gui.set_pivot(ot, gui.PIVOT_NW)
	gui.set_position(ot, v3(LEFT, y + 8))
	y = y - 50
	if a.country == cv.player_country then
		local can = planning(S)
		local has = a.has_order and a.path and #a.path > 0
		kit.button({ parent = P, x = LEFT + 80, y = y, w = 160, h = 34, icon = "siege",
			text = a.siege and T("cl.btn.siege_on", "Siege: yes") or T("cl.btn.siege_off", "Siege: no"), enabled = (can and has) == true,
			style = a.siege and "active" or "normal",
			on_click = function() M.set_order(S, a, a.path, not a.siege) end })
		kit.button({ parent = P, x = PX + PW - 100, y = y, w = 160, h = 34, icon = "cross", text = T("cl.btn.cancel_order", "Cancel order"),
			enabled = (can and has) == true, on_click = function() M.set_order(S, a, {}, a.siege) end })
		y = y - 42
	end
	kit.button({ parent = P, x = PX + PW / 2, y = y, w = PW - 40, h = 30, text = T("cl.btn.back_to_province", "Back to the province"),
		on_click = function()
			S.sel_army = nil
			S.sel_prov = a.province
			M.refresh(S)
		end })
end

local function refresh_panel(S, cv)
	kit.delete(S.panel_dyn_group)
	S.panel_dyn_group = kit.group(S.panel_dyn, 0, 0)
	if S.sel_army then army_panel(S, cv, S.panel_dyn_group) else province_panel(S, cv, S.panel_dyn_group) end
	-- orders summary + end-season button
	local n = #(cv.pending_orders or {})
	local marches = 0
	for _, a in ipairs(cv.armies or {}) do
		if a.alive and a.country == cv.player_country and a.has_order and a.path and #a.path > 0 then marches = marches + 1 end
	end
	gui.set_text(S.orders_text, F("cl.orders.summary", "Orders this season: %d marches, %d other", marches, n))
	local finished = cv.finished or S.view.phase == "finished"
	kit.set_button(S.end_btn, {
		text = finished and T("cl.btn.campaign_over", "Campaign over") or T("cl.btn.end_season", "End season"),
		enabled = planning(S) or finished,
		style = finished and "dark" or "primary",
	})
end

-- Tooltip near the cursor: who holds the province, which armies stand there and, with an
-- army selected, what a click would do.
local function refresh_tip(S, cv)
	kit.delete(S.tip)
	S.tip = nil
	local p = S.hover_prov and not kit.modal_open() and province(cv, S.hover_prov)
	if not p or not S.mouse_x then return end
	local lines = { { fmt.province(p) .. " · " .. fmt.country(country_by_id(cv, p.controller)), theme.gold_soft } }
	local men, order, enemy = {}, {}, false
	for _, a in ipairs(cv.armies or {}) do
		if a.alive and a.province == p.id then
			if not men[a.country] then
				men[a.country] = 0
				order[#order + 1] = a.country
			end
			men[a.country] = men[a.country] + army_men(a)
			if a.country ~= cv.player_country and at_war(cv, cv.player_country, a.country) then enemy = true end
		end
	end
	for i, id in ipairs(order) do
		if i > 3 then break end
		lines[#lines + 1] = { F("cl.tip.army", "%s: %s men", fmt.country(country_by_id(cv, id)), fmt.int(men[id])), theme.cream }
	end
	local sel = S.reach and selected_army(S, cv)
	if sel and sel.province ~= p.id then
		if not S.reach[p.id] then
			lines[#lines + 1] = { T("cl.tip.unreachable", "Out of reach this season"), theme.rgb(255, 170, 140) }
		elseif enemy then
			lines[#lines + 1] = { T("cl.tip.fight", "Click: march and fight"), theme.rgb(255, 170, 140) }
		elseif hostile_to(cv, cv.player_country, p.id) then
			lines[#lines + 1] = { T("cl.tip.siege", "Click: march and besiege"), theme.rgb(255, 210, 140) }
		else
			lines[#lines + 1] = { T("cl.tip.march", "Click: march here"), theme.rgb(190, 235, 160) }
		end
	end
	local g = kit.group(S.toast_root, 0, 0)
	S.tip = g
	local h = #lines * 19 + 14
	local bg = kit.box({ parent = g, x = 0, y = 0, w = 10, h = h, image = "panel_dark", slice = 18 })
	local w = 0
	for i, ln in ipairs(lines) do
		local t = kit.text({ parent = g, x = 0, y = h / 2 - 16 - (i - 1) * 19, w = 360, h = 18, text = ln[1], color = ln[2], pivot = gui.PIVOT_CENTER })
		w = math.max(w, kit.text_width(t))
	end
	w = w + 32
	gui.set_size(bg, v3(w, h))
	local x = math.max(theme.MAP_X + w / 2 + 4, math.min(theme.MAP_X + theme.MAP_W - w / 2 - 4, S.mouse_x))
	local y = S.mouse_y + h / 2 + 22
	if y + h / 2 > theme.MAP_Y + theme.MAP_H - 4 then y = S.mouse_y - h / 2 - 26 end
	gui.set_position(g, v3(x, y))
end

-- Progress towards the scenario's victory conditions, for the line above "End season".
local function goal_progress(S, cv)
	local vic = scenario_info(S, cv).victory
	local me = cv.player_country
	if vic.mode == "glory" then
		local mine = player(cv)
		local place, total = 1, 0
		for _, c in ipairs(cv.countries or {}) do
			if not c.eliminated then
				total = total + 1
				if mine and (c.glory or 0) > (mine.glory or 0) then place = place + 1 end
			end
		end
		return F("cl.goal.line_glory", "Goal: most glory — you are %d of %d", place, total)
	end
	local held, wanted = 0, {}
	for _, k in ipairs(vic.fortresses or {}) do wanted[k] = true end
	for _, p in ipairs(cv.provinces or {}) do
		if wanted[p.key] and p.owner == me and p.controller == me then held = held + 1 end
	end
	return F("cl.goal.line_forts", "Goal: Rome and %d fortresses — you hold %d", vic.fortresses_needed or 0, held)
end

function M.refresh(S)
	local cv = cv_of(S)
	if not cv or S.batch then return end
	update_reach(S, cv)
	local me = player(cv)
	local warning
	for i, h in ipairs(me and me.houses or {}) do
		if (h.plot or 0) > 0 then warning = F("cl.warn.plot", "The house %s is plotting!", politics_ui.house_name(S, cv, me, i - 1)) end
	end
	kit.set_button(S.goal_btn, { text = warning or goal_progress(S, cv), style = warning and "primary" or "normal" })
	S.goal_warning = warning ~= nil
	refresh_top(S, cv)
	refresh_map(S, cv)
	refresh_paths(S, cv)
	refresh_tokens(S, cv)
	refresh_panel(S, cv)
	refresh_tip(S, cv)
end

-- ---------------------------------------------------------------------- commands

function M.toast(S, text, bad)
	kit.delete(S.toast_node)
	if not text or text == "" then return end
	local g = kit.group(S.toast_root, theme.MAP_X + theme.MAP_W / 2, theme.MAP_Y + 34)
	local bg = kit.box({ parent = g, x = 0, y = 0, w = 600, h = 40, image = "panel_dark", slice = 18 })
	local t = kit.text({ parent = g, x = 0, y = 1, w = 580, h = 30, text = text, pivot = gui.PIVOT_CENTER, scale = 1.05,
		color = bad and theme.rgb(255, 170, 140) or theme.cream })
	kit.fit_text(t, 570, 1.05, 0.65)
	gui.set_size(bg, v3(math.min(640, kit.text_width(t) + 50), 40))
	S.toast_node = g
	gui.animate(bg, "color.w", 0, gui.EASING_INQUAD, 0.6, 3.2)
	gui.animate(t, "color.w", 0, gui.EASING_INQUAD, 0.6, 3.2)
	S.message = text
end

-- Submits one command; on success syncs and refreshes, on failure shows the core's reason.
function M.command(S, kind, payload, ok_text)
	local receipt, err = S.gateway:submit(kind, payload or {})
	if not receipt then
		M.toast(S, fmt.error_text(err), true)
		return false
	end
	print("SMOKE:ORDER " .. string.gsub(kind, "order_", "") .. " ok")
	M.sync(S)
	M.refresh(S)
	if ok_text then M.toast(S, ok_text) end
	return true
end

function M.set_order(S, a, path, siege)
	local payload = { army = tostring(a.id), siege = siege and "1" or "0", priority = "0" }
	if path and #path > 0 then
		local parts = {}
		for _, pid in ipairs(path) do parts[#parts + 1] = tostring(pid) end
		payload.path = table.concat(parts, ",")
	end
	local cv = cv_of(S)
	local text
	if path and #path > 0 then
		text = F("cl.msg.march", "Ordered: march to %s", fmt.province(province(cv, path[#path])))
	else
		text = T("cl.msg.order_cancelled", "Order cancelled")
	end
	return M.command(S, "set_order", payload, text)
end

function M.select_army(S, army_id)
	S.sel_army = army_id
	M.refresh(S)
end

-- Click on the map (screen coordinates). Returns true when consumed.
function M.map_click(S, x, y)
	local cv = cv_of(S)
	if not cv then return false end
	-- tokens first
	for i = #(S.token_nodes or {}), 1, -1 do
		local t = S.token_nodes[i]
		if gui.pick_node(t.node, x, y) then
			if t.army.country == cv.player_country then
				S.sel_army = (S.sel_army == t.army.id) and nil or t.army.id
				S.sel_prov = t.army.province
				M.refresh(S)
				return true
			end
			break
		end
	end
	local pid = M.province_at(S, x, y)
	if not pid then return false end
	if S.sel_army then
		local a = selected_army(S, cv)
		if a and a.alive and a.country == cv.player_country then
			if pid == a.province then
				S.sel_army = nil
				S.sel_prov = pid
				M.refresh(S)
				return true
			end
			if not planning(S) then
				M.toast(S, T("cl.msg.not_planning", "Orders are given during planning"), true)
				return true
			end
			local path = S.reach and S.reach[pid]
			if not path then
				-- let the core name the reason (too far, closed pass, ...)
				local r = find_routes(cv, a.province, scenario_info(S, cv).rivers)[pid]
				path = r and r.path
			end
			if not path then
				M.toast(S, T("cl.err.no_path", "There is no road there"), true)
				return true
			end
			M.set_order(S, a, path, a.siege ~= false)
			return true
		end
	end
	S.sel_prov = pid
	M.refresh(S)
	return true
end

function M.province_at(S, x, y)
	if not S.layout then return nil end
	if x < theme.MAP_X or x > theme.MAP_X + theme.MAP_W or y < theme.MAP_Y or y > theme.MAP_Y + theme.MAP_H then return nil end
	-- the layout carries a coarse ownership grid: '.' is sea or foreign land, letters are provinces
	local pick = S.layout.pick
	local row = pick.rows[math.floor((theme.MAP_Y + theme.MAP_H - y) / pick.cell) + 1]
	local ch = row and string.byte(row, math.floor((x - theme.MAP_X) / pick.cell) + 1)
	if not ch or ch == 46 then return nil end
	return ch >= 97 and ch - 70 or ch - 64
end

function M.map_hover(S, x, y)
	local pid = not kit.modal_open() and M.province_at(S, x, y) or nil
	S.mouse_x, S.mouse_y = x, y
	if pid ~= S.hover_prov then
		S.hover_prov = pid
		local cv = cv_of(S)
		if cv then
			refresh_map(S, cv)
			if S.reach then refresh_paths(S, cv) end
			refresh_tip(S, cv)
		end
	end
end

-- ---------------------------------------------------------------------- modals

function M.close_modals(S)
	kit.delete(S.modal_node)
	S.modal_node = nil
	S.modal_enter, S.modal_escape = nil, nil
	kit.clear_modals()
end

-- Keyboard for the open window: Enter runs its main action; Esc closes it, runs the window's
-- own action, or does nothing (modal_escape = false) when the player has to decide.
function M.modal_key(S, enter)
	if enter then
		if S.modal_enter then S.modal_enter() end
	elseif S.modal_escape then
		S.modal_escape()
	elseif S.modal_escape == nil then
		M.close_modals(S)
	end
end

-- Opens a centred modal window; returns the window group and its content origin.
local function modal(S, w, h, title, icon, quiet)
	M.close_modals(S)
	local root = kit.group(S.modal_root, 0, 0)
	S.modal_node = root
	local shade = kit.box({ parent = root, x = 640, y = 360, w = 1280, h = 720, image = "white", color = theme.overlay })
	if not quiet then kit.fade_in(shade, 0.2) end  -- quiet: the same window is only redrawn
	local win = kit.group(root, 640, 360)
	kit.panel(win, 0, 0, w, h)
	if icon then kit.icon(win, -w / 2 + 40, h / 2 - 36, 40, icon) end
	local tt = kit.text({ parent = win, x = icon and (-w / 2 + 68) or (-w / 2 + 28), y = h / 2 - 36, w = w - 100, h = 34, font = "heading",
		scale = 0.95, text = title })
	kit.fit_text(tt, w - 110, 0.95, 0.5)
	if not quiet then kit.pop_in(win, 0.22) end
	kit.push_modal("modal")
	return win
end

realm_ui.init({
	modal = modal, preview_ok = preview_ok, planning = planning, cv_of = cv_of, country_by_id = country_by_id, player = player, province = province,
	scenario_info = scenario_info, campaign = M, close = function(S) M.close_modals(S) end,
})

local function modal_button(win, x, y, w, text, style, on_click, icon, enabled)
	return kit.button({ parent = win, x = x, y = y, w = w, h = 44, text = text, style = style or "normal", icon = icon,
		on_click = on_click, group = "modal", scale = 1.1, enabled = enabled })
end

-- Season report: what changed for the player plus the chronicle lines.
function M.open_report(S, before)
	local cv = cv_of(S)
	if not cv then return end
	local after = M.snapshot(cv)
	local me = player(cv)
	local lines = chronicle.season_lines(cv, {
		house = function(i) return politics_ui.house_name(S, cv, me, i) end,
		person = function(h, n) return politics_ui.person_name(S, cv, me, h, n) end,
	})
	local win = modal(S, 640, 520, F("cl.report.title", "%s, season %d", fmt.season(cv.season_name), cv.season), "hourglass")
	local x0 = -290
	local y = 168
	if before then
		local deltas = {
			{ "gold", (after.gold - before.gold) / 1000 },
			{ "grain", (after.grain - before.grain) / 1000 },
			{ "glory", after.glory - before.glory },
			{ "recruits", after.recruits - before.recruits },
		}
		for i, d in ipairs(deltas) do
			local x = x0 + 20 + (i - 1) * 145
			kit.icon(win, x, y, 30, d[1])
			kit.text({ parent = win, x = x + 22, y = y, w = 110, h = 22, text = fmt.signed(d[2]), scale = 1.25,
				color = d[2] > 0 and theme.green or (d[2] < 0 and theme.red or theme.ink_soft) })
		end
		y = y - 34
		local dp = after.provinces - before.provinces
		if dp ~= 0 then
			kit.text({ parent = win, x = x0, y = y, w = 580, h = 20, text = F("cl.report.provinces", "Provinces under control: %d (%s)", after.provinces, fmt.signed(dp)),
				color = dp > 0 and theme.green or theme.red })
			y = y - 26
		end
	end
	if #lines == 0 then
		kit.text({ parent = win, x = x0, y = y - 10, w = 580, h = 20, text = T("cl.report.quiet", "A quiet season."), color = theme.ink_soft })
	end
	local shown = 0
	for _, ln in ipairs(lines) do
		if shown >= 11 then
			kit.text({ parent = win, x = x0, y = y - 10, w = 580, h = 20, text = F("cl.report.more", "... %d more entries", #lines - shown), color = theme.ink_soft })
			break
		end
		kit.icon(win, x0 + 10, y - 10, 22, ln.icon)
		local col = ln.tone == "good" and theme.rgb(60, 110, 40) or (ln.tone == "bad" and theme.red_dark or theme.ink)
		local t = kit.text({ parent = win, x = x0 + 30, y = y - 10, w = 550, h = 20, text = ln.text, color = col })
		kit.fit_text(t, 550, 1, 0.65)
		y = y - 27
		shown = shown + 1
	end
	local function done()
		M.close_modals(S)
		M.after_report(S)
	end
	modal_button(win, 0, -214, 260, T("cl.btn.continue", "Continue"), "primary", done)
	S.modal_enter, S.modal_escape = done, done
end

-- What it takes to win this scenario; opens at the start of a new campaign and from the goal line.
function M.open_goal(S)
	local cv = cv_of(S)
	if not cv then return end
	local vic = scenario_info(S, cv).victory
	local rows = {}
	if vic.mode == "glory" then
		local n = #(cv.countries or {})
		rows[1] = { "glory", F("cl.goal.glory", "Have the most glory when season %d ends.", cv.seasons_total) }
		rows[2] = { "hourglass", (vic.glory and vic.glory.great_work) and F("cl.goal.scoring_realm", "%d %d %d", vic.glory.flourishing_from or 100, vic.glory.flourishing_max or 0, vic.glory.great_work) or T("cl.goal.scoring", "Every 4th season brings glory: 2 for each regional capital you hold, 1 for each trade agreement (up to 3), 2 if you hold at least 3 provinces with average loyalty 70 or more.") }
		local g = vic.glory
		if g then
			rows[3] = { "battle", F("cl.goal.deeds", "Deeds bring glory at once: %d for a victory, %d for a captured city, %d for a capital, and %d or %d more when peace makes them yours.",
				g.battle or 0, g.city or 0, g.capital or 0, g.annexed_city or 0, g.annexed_capital or 0) }
		end
		rows[#rows + 1] = { "capital", F("cl.goal.early", "Or win early: hold %d of the %d regional capitals for 8 seasons in a row.", math.ceil(2 * n / 3), n) }
	else
		local names = {}
		for _, k in ipairs(vic.fortresses or {}) do
			for _, p in ipairs(cv.provinces or {}) do
				if p.key == k then names[#names + 1] = fmt.province(p) end
			end
		end
		rows[1] = { "fort", F("cl.goal.forts", "When season %d ends, hold at least %d of these fortresses: %s.", cv.seasons_total, vic.fortresses_needed or 0, table.concat(names, ", ")) }
		rows[2] = { "capital", T("cl.goal.capital", "Do not lose Rome: if it falls to the enemy for good, the campaign is over.") }
	end
	if #(player(cv).ambitions or {}) > 0 then
		rows[#rows + 1] = { "influence", T("cl.goal.ambitions", "Grand ambitions give the most glory. See them, the houses and their demands in Realm → Houses.") }
	end
	rows[#rows + 1] = { "march", T("cl.goal.first_step", "First step: click one of your red shields. The provinces it can reach are ringed; click one to march there.") }
	local h = 150 + #rows * 72
	local win = modal(S, 600, h, T("cl.goal.title", "Your goal"), "glory")
	local y = h / 2 - 92
	for _, r in ipairs(rows) do
		kit.icon(win, -258, y - 8, 32, r[1])
		local t = kit.text({ parent = win, x = -230, y = y + 8, w = 490, h = 66, text = r[2], wrap = true, scale = 1.05 })
		gui.set_pivot(t, gui.PIVOT_NW)
		y = y - 72
	end
	local function done()
		M.close_modals(S)
		M.check_event(S)
	end
	modal_button(win, 0, -h / 2 + 42, 260, T("cl.btn.continue", "Continue"), "primary", done)
	S.modal_enter, S.modal_escape = done, done
end

function M.after_report(S)
	local cv = cv_of(S)
	if cv and (cv.finished or S.view.phase == "finished") then
		M.open_game_over(S)
	else
		M.check_event(S)
	end
end

function M.check_event(S)
	local cv = cv_of(S)
	if not cv or not cv.event or not cv.event.pending or not planning(S) then return end
	if politics_ui.open_event(S, cv) then return end
	local ev = cv.event
	local title = l10n.text(ev.title_key or "", ev.event_key or "?")
	if title == "" then title = tostring(ev.event_key) end
	local win = modal(S, 560, 380, title, "influence")
	kit.text({ parent = win, x = -250, y = 100, w = 500, h = 40, text = T("cl.event.choose", "Choose how to respond:"), color = theme.ink_soft })
	local y = 40
	for i, key in ipairs(ev.choice_keys or {}) do
		local avail = ev.choice_available and ev.choice_available[i]
		local label = l10n.text(key, key)
		modal_button(win, 0, y, 480, label, avail and "normal" or "disabled", function()
			M.close_modals(S)
			M.command(S, "choose_event", { choice = tostring(i - 1) }, T("cl.msg.event_chosen", "Decision made"))
		end, nil, avail ~= false)
		y = y - 54
	end
end

local function picker(S, title, icon, items)
	local h = 150 + #items * 56
	local win = modal(S, 600, h, title, icon)
	local y = h / 2 - 96
	for _, it in ipairs(items) do
		local b = modal_button(win, -40, y, 480, it.text, it.ok and "normal" or "disabled", it.on_click, it.icon, it.ok)
		local _ = b
		local note = it.ok and (it.note or "") or fmt.error_text(it.err)
		local nt = kit.text({ parent = win, x = 210, y = y, w = 90, h = 40, text = note, pivot = gui.PIVOT_W, scale = 0.8,
			color = it.ok and theme.ink_soft or theme.red_dark, wrap = true })
		kit.fit_text(nt, 92, 0.8, 0.55)
		y = y - 56
	end
	modal_button(win, 0, -h / 2 + 40, 220, T("cl.btn.close", "Close"), "dark", function() M.close_modals(S) end)
end

local BUILD_NOTES = {
	farm = "cl.build.farm", market = "cl.build.market", barracks = "cl.build.barracks", temple = "cl.build.temple", walls = "cl.build.walls",
}
local BUILD_NOTE_EN = {
	farm = "+grain", market = "+gold", barracks = "regular troops", temple = "+loyalty", walls = "defence",
}

function M.open_build(S, pid)
	local cv = cv_of(S)
	if scenario_info(S, cv).realm then return realm_ui.open_city(S, pid) end
	local p = province(cv, pid)
	local have = {}
	for _, b in ipairs(p.buildings or {}) do have[b] = true end
	local items = {}
	for _, b in ipairs(BUILDINGS) do
		local ok, err = preview_ok(S, "order_build", { province = tostring(pid), building = b })
		if have[b] then ok, err = false, "X: already_built (b) -" end
		items[#items + 1] = {
			icon = b, text = fmt.building(b), ok = ok, err = err, note = T(BUILD_NOTES[b], BUILD_NOTE_EN[b]),
			on_click = function()
				M.close_modals(S)
				M.command(S, "order_build", { province = tostring(pid), building = b },
					F("ui.msg.ordered_build", "Ordered: %s (%s)", fmt.building(b), fmt.province(p)))
			end,
		}
	end
	picker(S, F("cl.build.title", "Build in %s", fmt.province(p)), "farm", items)
end

function M.open_recruit(S, pid)
	local cv = cv_of(S)
	local p = province(cv, pid)
	local costs = S.app:unit_costs(S.scenario)
	local items = {}
	for _, u in ipairs(RECRUITS) do
		local ok, err = preview_ok(S, "order_recruit", { province = tostring(pid), unit = u })
		local cost = costs[u]
		items[#items + 1] = {
			icon = fmt.unit_suffix(u), text = fmt.unit(u), ok = ok, err = err,
			note = cost and F("cl.recruit.cost", "%s gold", fmt.milli(cost)) or "",
			on_click = function()
				M.close_modals(S)
				M.command(S, "order_recruit", { province = tostring(pid), unit = u },
					F("ui.msg.ordered_recruit", "Recruiting %s (%s)", fmt.unit(u), fmt.province(p)))
			end,
		}
	end
	picker(S, F("cl.recruit.title", "Recruit in %s", fmt.province(p)), "recruits", items)
end

function M.open_diplomacy(S, focus_id)
	local cv = cv_of(S)
	if not cv then return end
	local me = cv.player_country
	local others = {}
	for _, c in ipairs(cv.countries or {}) do
		if c.id ~= me then others[#others + 1] = c end
	end
	local h = 196 + #others * 62
	local win = modal(S, 980, h, T("cl.diplo.title", "Diplomacy"), "embassy")
	local y = h / 2 - 118
	-- opened from a province: say how its owner rules
	local focus = focus_id and country_by_id(cv, focus_id)
	local about = focus and (focus.ai_style or "") ~= "" and T("cl.style." .. focus.ai_style .. ".desc", "") or ""
	kit.text({ parent = win, x = -460, y = y + 40, w = 900, h = 18, color = theme.ink_soft, scale = 0.9,
		text = about ~= "" and (fmt.country(focus) .. ": " .. about) or T("cl.diplo.hint", "Offers are sent at the start of the season. Influence is spent on embassies, alliances and claims.") })
	local can = planning(S)
	for _, c in ipairs(others) do
		local row = kit.group(win, 0, y)
		if focus_id == c.id then
			kit.box({ parent = row, x = 0, y = 0, w = 940, h = 54, image = "bar", slice = 7, color = theme.rgb(242, 196, 98, 0.35) })
		end
		kit.box({ parent = row, x = -450, y = 0, w = 26, h = 30, image = "shield", color = theme.country_color(c) })
		local title = fmt.country(c)
		if (c.ai_style or "") ~= "" then title = title .. " · " .. T("cl.style." .. c.ai_style, c.ai_style) end
		local nt = kit.text({ parent = row, x = -430, y = 9, w = 250, h = 20, text = title, scale = 1.1 })
		kit.fit_text(nt, 250, 1.1, 0.6)
		local status
		local war = at_war(cv, me, c.id)
		if c.eliminated then
			status = T("cl.diplo.eliminated", "eliminated")
		elseif war then
			status = T("cl.diplo.war", "at war")
		elseif allied(cv, me, c.id) then
			status = T("cl.diplo.ally", "ally")
		elseif truce_with(cv, me, c.id) then
			status = T("cl.diplo.truce", "truce")
		else
			status = T("cl.diplo.peace", "peace")
		end
		if trade_with(cv, me, c.id) then status = status .. " · " .. T("cl.diplo.trading", "trade") end
		local rel = relation(cv, me, c.id)
		local st = kit.text({ parent = row, x = -430, y = -11, w = 250, h = 18, scale = 0.9,
			text = F("cl.diplo.relation", "%s · relations %s · glory %d", status, fmt.signed(rel), c.glory or 0),
			color = war and theme.red or (rel >= 0 and theme.rgb(60, 110, 40) or theme.red_dark) })
		kit.fit_text(st, 250, 0.9, 0.6)
		local bxs = { -218, -94, 30, 154, 278 }
		local function act(i, icon, text, kind, payload, msg, enabled)
			kit.button({ parent = row, x = bxs[i] + 72, y = 0, w = 120, h = 40, icon = icon, text = text, group = "modal", scale = 0.9,
				enabled = (can and enabled and not c.eliminated) == true, on_click = function()
					if M.command(S, kind, payload, msg) then M.open_diplomacy(S, c.id) end
				end })
		end
		local id = tostring(c.id)
		act(1, "embassy", T("cl.diplo.embassy", "Embassy"), "embassy", { enemy = id }, F("ui.msg.embassy", "Embassy: %s", fmt.country(c)), not war)
		act(2, "trade", T("cl.diplo.trade", "Trade"), "propose_trade", { enemy = id, gold = "3" }, F("ui.msg.trade", "Trade: %s", fmt.country(c)),
			not war and not trade_with(cv, me, c.id))
		act(3, "alliance", T("cl.diplo.alliance", "Alliance"), "propose_alliance", { enemy = id }, F("ui.msg.alliance", "Alliance: %s", fmt.country(c)),
			not war and not allied(cv, me, c.id))
		if #(c.houses or {}) > 0 then
			local ok = not war and preview_ok(S, "marriage", { enemy = id })
			act(5, "recruits", T("cl.diplo.marriage", "Marriage"), "marriage", { enemy = id }, F("cl.msg.marriage", "The houses are related now: %s", fmt.country(c)), ok)
		end
		if war then
			act(4, "peace", T("cl.diplo.peace_offer", "Offer peace"), "propose_peace", { enemy = id, terms = "white" },
				F("cl.msg.peace", "Peace offered to %s", fmt.country(c)), true)
		else
			act(4, "war", T("cl.diplo.declare_war", "Declare war"), "declare_war", { enemy = id }, F("ui.msg.war", "War: %s", fmt.country(c)),
				not allied(cv, me, c.id))
		end
		y = y - 62
	end
	modal_button(win, 0, -h / 2 + 40, 220, T("cl.btn.close", "Close"), "dark", function() M.close_modals(S) end)
end

function M.open_game_over(S)
	local cv = cv_of(S)
	local winner = country_by_id(cv, cv.winner_country)
	local won = cv.winner_country == cv.player_country
	-- same order as the core: glory, then regional capitals held, then treasury, then id
	local prov = {}
	for _, p in ipairs(cv.provinces or {}) do prov[p.id] = p end
	local caps = {}
	for _, c in ipairs(cv.countries or {}) do
		local p = prov[c.original_capital]
		if p and p.owner == p.controller then caps[p.owner] = (caps[p.owner] or 0) + 1 end
	end
	local others = {}
	for _, c in ipairs(cv.countries or {}) do others[#others + 1] = c end
	table.sort(others, function(a, b)
		if (a.eliminated or false) ~= (b.eliminated or false) then return not a.eliminated end
		if (a.glory or 0) ~= (b.glory or 0) then return (a.glory or 0) > (b.glory or 0) end
		if (caps[a.id] or 0) ~= (caps[b.id] or 0) then return (caps[a.id] or 0) > (caps[b.id] or 0) end
		if (a.gold_milli or 0) ~= (b.gold_milli or 0) then return (a.gold_milli or 0) > (b.gold_milli or 0) end
		return a.id < b.id
	end)
	local h = 220 + #others * 30
	local win = modal(S, 560, h, won and T("cl.end.victory", "Victory!") or T("cl.end.defeat", "Defeat"), won and "glory" or "cross")
	kit.text({ parent = win, x = -250, y = h / 2 - 82, w = 500, h = 22,
		text = F("cl.end.summary", "Winner: %s (%s)", winner and fmt.country(winner) or "-", fmt.reason(cv.end_reason)) })
	local y = h / 2 - 116
	for i, c in ipairs(others) do
		kit.box({ parent = win, x = -230, y = y, w = 20, h = 23, image = "shield", color = theme.country_color(c) })
		kit.text({ parent = win, x = -212, y = y, w = 260, h = 20, text = string.format("%d. %s%s", i, fmt.country(c), c.eliminated and (" — " .. T("cl.diplo.eliminated", "eliminated")) or "") })
		kit.icon(win, 62, y, 20, "glory")
		kit.text({ parent = win, x = 76, y = y, w = 40, h = 20, text = tostring(c.glory or 0) })
		kit.icon(win, 128, y, 20, "capital")
		kit.text({ parent = win, x = 142, y = y, w = 30, h = 20, text = tostring(caps[c.id] or 0) })
		kit.icon(win, 184, y, 20, "gold")
		kit.text({ parent = win, x = 198, y = y, w = 60, h = 20, text = fmt.int(math.floor((c.gold_milli or 0) / 1000)) })
		y = y - 30
	end
	modal_button(win, -125, -h / 2 + 40, 220, T("cl.btn.to_menu", "Main menu"), "normal", function()
		M.close_modals(S)
		S.app:open_menu()
	end)
	modal_button(win, 125, -h / 2 + 40, 220, T("cl.btn.play_again", "Play again"), "primary", function()
		M.close_modals(S)
		local me = player(cv_of(S))
		S.app:new_campaign(S.scenario, me and me.key)
	end)
end

-- ---------------------------------------------------------------------- season flow

-- Resolves the season after commit_orders. Player battles stop at Deployment and ask the
-- player; `auto` resolves them automatically (scripted runs and the "auto" answer).
function M.resolve(S, auto)
	local guard = 0
	while guard < 2000 do
		guard = guard + 1
		local v = S.view
		if not v or v.phase == "planning" or v.phase == "finished" then break end
		if v.phase == "resolving" then
			local p, err = S.gateway:advance(1)
			if not p then
				M.toast(S, F("ui.msg.advance_failed", "advance failed: %s", tostring(err)), true)
				return false
			end
			M.sync(S)
		elseif v.phase == "deployment" then
			if not auto then
				M.refresh(S)
				M.open_battle_prompt(S)
				return "battle"
			end
			if not S.gateway:submit("auto_battle", {}) then return false end
			M.sync(S)
		elseif v.phase == "fighting" then
			local p, err = S.gateway:advance(100000)
			if not p then
				M.toast(S, F("ui.msg.advance_failed", "advance failed: %s", tostring(err)), true)
				return false
			end
			M.sync(S)
		elseif v.phase == "report" then
			if not S.gateway:submit("accept_report", {}) then return false end
			M.sync(S)
		else
			break
		end
	end
	return true
end

function M.season_done(S, show_report)
	local cv = cv_of(S)
	if not cv then return end
	print(string.format("SMOKE:CAMPAIGN_CHECKSUM=%s", tostring(cv.checksum)))
	print(string.format("SMOKE:CAMPAIGN_SEASON=%d PHASE=%s", cv.season, tostring(S.view.phase)))
	local before = S.prev_cv
	S.prev_cv = M.snapshot(cv)
	S.app:autosave()
	M.refresh(S)
	if S.batch then return end
	if show_report then M.open_report(S, before) else M.after_report(S) end
end

function M.end_season(S)
	local v = S.view
	if not v then return end
	if v.campaign.finished or v.phase == "finished" then
		M.open_game_over(S)
		return
	end
	if v.phase ~= "planning" then return end
	if v.campaign.event and v.campaign.event.pending then
		M.check_event(S)
		return
	end
	if not M.command(S, "commit_orders", {}) then return end
	S.sel_army = nil
	S.auto_season = false
	local r = M.resolve(S, false)
	if r == true then M.season_done(S, true) end
end

-- Continues the season after a player battle was fought (or auto-resolved).
function M.continue_after_battle(S)
	M.sync(S)
	local r = M.resolve(S, S.auto_season == true)
	if r == true then M.season_done(S, true) else M.refresh(S) end
end

-- Who meets whom: side leads and strengths from the first battle frame.
local function battle_info(S, cv)
	local reg = {}
	for _, a in ipairs(cv.armies or {}) do
		for _, r in ipairs(a.regiments or {}) do reg[r.id] = a end
	end
	local sides = { [0] = { men = 0 }, [1] = { men = 0 } }
	local flat = S.gateway:frame()
	if flat then
		local idx = 4
		for _ = 1, flat[3] do
			local token, side, men = flat[idx], flat[idx + 5], flat[idx + 7]
			local a = reg[token]
			local sd = sides[side]
			if sd then
				sd.men = sd.men + (men or 0)
				if a and not sd.army then sd.army = a end
			end
			idx = idx + 10
		end
	end
	return sides
end

function M.open_battle_prompt(S)
	local cv = cv_of(S)
	print(string.format("SMOKE:BATTLE_PROMPT season=%d", cv and cv.season or 0))
	local sides = battle_info(S, cv)
	local function side_name(sd)
		local c = sd.army and country_by_id(cv, sd.army.country)
		return c and fmt.country(c) or "?"
	end
	local where = sides[1].army and province(cv, sides[1].army.province)
	local title = where and F("cl.battle.at", "Battle at %s", fmt.province(where)) or T("cl.battle.title", "Battle!")
	local win = modal(S, 600, 340, title, "battle")
	for side = 0, 1 do
		local sd = sides[side]
		local c = sd.army and country_by_id(cv, sd.army.country)
		local y = 78 - side * 40
		kit.box({ parent = win, x = -262, y = y, w = 24, h = 28, image = "shield", color = theme.country_color(c) })
		kit.text({ parent = win, x = -242, y = y, w = 300, h = 22, scale = 1.15,
			text = string.format("%s · %s", side_name(sd), side == 0 and T("cl.battle.attacker", "Attacker") or T("cl.battle.defender", "Defender")) })
		kit.text({ parent = win, x = 270, y = y, w = 160, h = 22, pivot = gui.PIVOT_E, scale = 1.15, text = F("cl.army.men", "%s men", fmt.int(sd.men)) })
	end
	kit.text({ parent = win, x = -270, y = -10, w = 540, h = 40, wrap = true, color = theme.ink_soft,
		text = T("cl.battle.prompt", "Command the battle yourself or let the generals decide?") })
	local function command()
		M.close_modals(S)
		S.app:open_campaign_battle(cv)
	end
	modal_button(win, -190, -100, 170, T("cl.battle.command", "Command"), "primary", command, "battle")
	S.modal_enter, S.modal_escape = command, false  -- the season cannot go on without an answer
	modal_button(win, 0, -100, 170, T("cl.battle.auto", "Auto-resolve"), "normal", function()
		M.close_modals(S)
		if S.gateway:submit("auto_battle", {}) then
			M.sync(S)
			M.continue_after_battle(S)
		end
	end, "hourglass")
	modal_button(win, 190, -100, 170, T("cl.battle.auto_all", "Auto all season"), "dark", function()
		M.close_modals(S)
		S.auto_season = true
		if S.gateway:submit("auto_battle", {}) then
			M.sync(S)
			M.continue_after_battle(S)
		end
	end, "hourglass")
end

-- Scripted season used by the smoke test (E key): same command sequence as the simulator CLI.
function M.scripted_season(S)
	local v = S.view
	if not v or not v.is_campaign then return false end
	if v.phase == "finished" or v.campaign.finished then return false end
	M.close_modals(S)
	v = M.sync(S)
	if not v then return false end
	if v.campaign.event and v.campaign.event.pending then
		local choice = 0
		for i, a in ipairs(v.campaign.event.choice_available or {}) do
			if a then choice = i - 1 break end
		end
		if not S.gateway:submit("choose_event", { choice = tostring(choice) }) then return false end
		v = M.sync(S)
	end
	if v.campaign.season == 1 then
		local has = false
		for _, a in ipairs(v.campaign.armies or {}) do
			if a.country == v.campaign.player_country and a.has_order then has = true end
		end
		if not has then
			local target
			for _, p in ipairs(v.campaign.provinces or {}) do
				if p.key == "beneventum" then target = p.id end
			end
			if target then
				if not S.gateway:submit("set_order", { army = "1", path = tostring(target), siege = "1", priority = "0" }) then return false end
				M.sync(S)
			end
		end
	end
	if not S.gateway:submit("commit_orders", {}) then return false end
	M.sync(S)
	if M.resolve(S, true) ~= true then return false end
	M.season_done(S, false)
	return true
end

function M.scripted_finish(S)
	-- Many seasons in one frame: nodes are freed only when the frame ends, so nothing is redrawn meanwhile.
	S.batch = true
	for _ = 1, 80 do
		local v = S.view
		if not v or not v.campaign or v.campaign.finished or v.phase == "finished" then break end
		local before = v.campaign.season
		if not M.scripted_season(S) then break end
		if S.view.campaign.season <= before and not S.view.campaign.finished then break end
	end
	S.batch = nil
	M.refresh(S)
	local cv = cv_of(S)
	if cv then
		print(string.format("SMOKE:CAMPAIGN_FINAL_CHECKSUM=%s", tostring(cv.checksum)))
		print(string.format("SMOKE:CAMPAIGN_FINISHED=%d", cv.finished and 1 or 0))
		M.close_modals(S)
		if cv.finished then M.open_game_over(S) end
	end
end

function M.save(S)
	if S.app:save_campaign() then
		M.toast(S, T("cl.msg.saved", "Game saved"))
	else
		M.toast(S, T("cl.msg.save_failed", "Could not save the game"), true)
	end
end

return M
