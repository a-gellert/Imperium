-- screens/campaign.lua — the campaign screen: a full-screen painted map with province tints, state
-- borders, army standards and march routes; the top bar with the treasury; a floating card of the
-- selected army or province; modal windows (season report, event, diplomacy, build and recruit
-- pickers, battle prompt, campaign end). Every rule is checked by the core: the client sends
-- commands through the gateway, uses preview() to grey out options and shows the core's error keys.
--
-- Controls: left button selects (army or province), right button sends the selected army, Shift
-- adds a waypoint, Tab goes to the next army without an order, Enter ends the season; dragging moves
-- the map, the wheel zooms it. With fingers: a tap selects, with an army selected a tap on a province
-- shows the march and asks to confirm it, two fingers zoom, a long press tells who stands there.
--
-- The map lives in its own coordinates (1280x664, see tools/art/gen_art.js) under S.world, which the
-- camera moves and scales; bars and cards are groups docked to the edges of the window (M.layout).

local kit = require("lua.ui.kit")
local pages = require("lua.ui.pages")
local mods = require("lua.mods")
local theme = require("lua.ui.theme")
local fmt = require("lua.ui.fmt")
local l10n = require("lua.l10n")
local chronicle = require("lua.chronicle")
local realm_ui = require("lua.screens.realm")
local politics_ui = require("lua.screens.politics")
local laws_ui = require("lua.screens.laws")
local diplomacy_ui = require("lua.screens.diplomacy")
local war_ui = require("lua.screens.war")
local army_ui = require("lua.screens.army")
local living = require("lua.screens.living_map")
local fog = require("lua.screens.fog")
local disband_ui = require("lua.screens.disband")
local breakdown = require("lua.screens.breakdown")
local duties = require("lua.screens.duties")
local tips = require("lua.ui.tips")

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

-- The adviser is leading through the first lessons: nothing on the screen may differ from what he says.
function M.in_lesson(S) return S.app.guide ~= nil and S.app.guide.step ~= nil end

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

-- Allies, and a lord with its vassals: they share roads and wars.
local function allied(cv, a, b)
	local la, lb = 0, 0
	for _, c in ipairs(cv.countries or {}) do
		if c.id == a then la = c.overlord or 0 elseif c.id == b then lb = c.overlord or 0 end
	end
	if a ~= b and (la == b or lb == a or (la ~= 0 and la == lb)) then return true end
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

-- The core marks sieges while it resolves a turn and clears the marks for the next one; between the
-- turns a city is under siege when an army at war with its ruler stands before it.
local function mark_sieges(cv)
	for _, a in ipairs(cv and cv.armies or {}) do
		local p = a.alive and province(cv, a.province)
		if p and not p.besieged and a.country ~= p.controller and at_war(cv, a.country, p.controller) then p.besieged = true end
	end
end

local function is_capital(cv, pid)
	for _, c in ipairs(cv.countries or {}) do
		-- the seat of a small state is an ordinary city: it does not count for victory
		if (c.capital == pid or c.original_capital == pid) and not c.eliminated and not c.minor then return true end
	end
	return false
end

-- Relative march effort by terrain; only orders the search, the core decides what is allowed.
local TERRAIN_COST = { plains = 2, forest = 3, hills = 3, mountains = 4 }

local function hostile_to(cv, who, pid)
	local p = province(cv, pid)
	return p ~= nil and ((p.controller ~= who and at_war(cv, who, p.controller)) or (p.owner ~= who and at_war(cv, who, p.owner)))
end

-- Steps our armies may not take now: crossings a stronger fleet holds and borders without a right of
-- passage. The same rules as in the core, which has the last word.
local function barriers(cv)
	local me, lanes, open, pass = cv.player_country, {}, {}, {}
	for _, l in ipairs(cv.closed_lanes or {}) do lanes[l.a .. "-" .. l.b] = true end
	for _, c in ipairs(cv.countries or {}) do open[c.id] = c.id == me or at_war(cv, me, c.id) or allied(cv, me, c.id) end
	for _, p in ipairs(cv.passages or {}) do
		if p.a == me then pass[p.b] = true elseif p.b == me then pass[p.a] = true end
	end
	local function may(p) return not cv.passage or open[p.controller] or open[p.owner] or pass[p.controller] end
	return function(p, np)
		if lanes[math.min(p.id, np.id) .. "-" .. math.max(p.id, np.id)] then return true end
		return may(p) and not may(np)
	end, may
end

-- Why there is no way to a province.
local function no_way(cv, pid)
	local _, may = barriers(cv)
	local p = province(cv, pid)
	if p and p.unknown then return T("cl.fog.no_road", "Nobody knows the road there") end
	if p and not may(p) then return T("cl.err.border_closed", "A foreign border: a right of passage is needed") end
	for _, l in ipairs(cv.closed_lanes or {}) do
		if l.a == pid or l.b == pid then return T("cl.err.sea_closed", "An enemy fleet holds the crossing") end
	end
	return T("cl.err.no_path", "There is no road there")
end

-- Cheapest routes from `from` to every province: { [id] = { cost, path } }. A route never
-- continues through hostile land. `rivers` is the set of river crossings ("lo-hi").
local function find_routes(cv, from, rivers)
	local me = cv.player_country
	local closed = barriers(cv)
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
				if not done[nb] and (best[nb] == nil or cost < best[nb].cost) and not (p and np and closed(p, np)) then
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
	kit.box({ parent = S.root, x = 640, y = 360, w = 4000, h = 4000, image = "white", color = theme.rgb(17, 42, 58) })  -- open sea around the map, as dark as its western edge
	S.world = kit.layer(S.root)
	S.map_w, S.map_h = theme.MAP_W, theme.MAP_H
	S.cam = { x = theme.MAP_W / 2, y = theme.MAP_H / 2, z = 1 }
	S.map_root = kit.layer(S.world)
	local sea_root = kit.layer(S.world)
	S.tint_root = kit.layer(S.world)
	S.border_root = kit.layer(S.world)
	local sky_root, name_root = kit.layer(S.world), kit.layer(S.world)
	S.path_root = kit.layer(S.world)
	local siege_root = kit.layer(S.world)
	S.token_root = kit.layer(S.world)
	S.label_root = kit.layer(S.world)  -- names stay readable over the standards
	living.attach(S, { sea_root = sea_root, sky_root = sky_root, name_root = name_root, siege_root = siege_root, fx = kit.layer(S.world) })
	S.badge_root = kit.layer(S.world)
	S.chrome_root = kit.layer(S.root)
	S.panel_dyn = kit.layer(S.root)
	S.toast_root = kit.layer(S.root)
	S.modal_root = kit.layer(S.root)
	S.tip_root = kit.layer(S.root)

	-- top bar
	local top_y = theme.TOP_Y + theme.TOP_H / 2
	S.g_bar, S.g_left, S.g_right = kit.group(S.chrome_root), kit.group(S.chrome_root), kit.group(S.chrome_root)
	S.g_modes, S.g_goal, S.g_end = kit.group(S.chrome_root), kit.group(S.chrome_root), kit.group(S.chrome_root)
	S.bar_bg = kit.box({ parent = S.g_bar, x = 640, y = top_y + 3, w = 1296, h = theme.TOP_H + 10, image = "panel_dark", slice = 18 })
	S.bar_rim = kit.box({ parent = S.g_bar, x = 640, y = theme.TOP_Y - 2, w = 1280, h = 12, image = "meander" })
	S.top = {}
	S.top.name = kit.text({ parent = S.g_left, x = 56, y = top_y + 11, w = 180, h = 22, font = "heading", scale = 0.6, color = theme.gold_soft })
	S.top.season = kit.text({ parent = S.g_left, x = 56, y = top_y - 11, w = 190, h = 18, scale = 0.9, color = theme.ink_soft })
	S.top.chips = {}
	local chip_x = 258
	for _, k in ipairs({ "gold", "grain", "recruits", "influence", "glory" }) do
		local icon = kit.icon(S.g_left, chip_x, top_y + 1, 30, k)
		local txt = kit.text({ parent = S.g_left, x = chip_x + 20, y = top_y + 9, w = 80, h = 22, scale = 1.12, color = theme.cream })
		local delta = kit.text({ parent = S.g_left, x = chip_x + 20, y = top_y - 12, w = 80, h = 16, scale = 0.77, color = theme.good })
		S.top.chips[k] = { icon = icon, text = txt, delta = delta }
		tips.area({ parent = S.g_left, x = chip_x + 32, y = top_y, w = 100, h = 48 }, function()
			local cv = cv_of(S)
			local me = cv and player(cv)
			if not me then return nil end
			if k == "glory" then return breakdown.glory(cv, me, S.map_cv.known) end
			return breakdown[k](me)
		end)
		chip_x = chip_x + 104
	end
	local bx = 1280 - 6
	local function top_button(w, icon, text, on_click, id)
		bx = bx - w
		local b = kit.button({ id = id, parent = S.g_right, x = bx + w / 2, y = top_y + 1, w = w - 6, h = 40, icon = icon, text = text,
			style = "dark", on_click = on_click })
		return b
	end
	S.top.lang = top_button(52, nil, "EN", function() app:toggle_language() end)
	S.top.menu = top_button(98, "menu", T("cl.btn.menu", "Menu"), function() app:open_overlay("pause") end)
	S.top.save = top_button(48, "save", "", function() app:open_overlay("save") end)
	S.top.diplo = top_button(152, "diplomacy", T("cl.btn.diplomacy", "Diplomacy"), function() M.open_diplomacy(S) end, "diplomacy")
	S.top.realm = top_button(132, "realm", T("cl.btn.realm", "Realm"), function() realm_ui.open(S) end, "realm")

	-- map modes: who rules, who is our friend, how content, how rich, whose gods
	S.mode_bg = kit.box({ parent = S.g_modes, x = 116, y = 30, w = 224, h = 52, image = "panel_dark", slice = 18 })
	S.mode_btns = {}
	for i, m in ipairs({ "politics", "diplomacy", "loyalty", "prosperity", "faith" }) do
		S.mode_btns[m] = kit.button({ parent = S.g_modes, x = 36 + (i - 1) * 40, y = 30, w = 38, h = 36,
			icon = ({ politics = "occupied", diplomacy = "diplomacy", loyalty = "alliance", prosperity = "prosperity", faith = "piety" })[m], style = "dark", on_click = function()
				S.map_mode = m
				M.refresh(S)
				M.toast(S, T("cl.mode." .. m, m))
			end })
	end

	-- goal ribbon under the top bar, end of the season in the bottom right corner
	S.goal_btn = kit.button({ parent = S.g_goal, x = 1280 - 172, y = theme.TOP_Y - 26, w = 330, h = 30, icon = "glory", text = "", style = "dark",
		on_click = function()
			if S.goal_warning then realm_ui.open(S, "houses") else M.open_goal(S) end
		end })
	kit.box({ parent = S.g_end, x = 1168, y = 56, w = 212, h = 104, image = "panel_dark", slice = 18 })
	S.end_btn = kit.button({ id = "end_season", parent = S.g_end, x = 1168, y = 40, w = 192, h = 52, icon = "hourglass", text = T("cl.btn.end_season", "End season"),
		style = "primary", scale = 1.15, on_click = function() M.end_season(S) end })
	S.orders_text = kit.text({ parent = S.g_end, x = 1168, y = 86, w = 190, h = 18, pivot = gui.PIVOT_CENTER, scale = 0.95, color = theme.ink_soft })
	-- fingers have no Tab: the next army without an order
	S.next_btn = kit.button({ parent = S.g_end, x = 1022, y = 40, w = 68, h = 60, icon = "march", text = "", style = "dark", on_click = function() M.next_army(S) end })
	S.solid = {}
	S.g_duties = kit.group(S.chrome_root)
	M.layout(S)
	gui.set_enabled(S.root, false)
	return S
end

-- ---------------------------------------------------------------------- window and camera

-- Docks the bars to the edges of the window. S.top_y is the lower edge of the top bar on the plane.
function M.layout(S)
	local v = kit.view
	local t = v.touch and math.min(v.k, v.w / 1280) or 1
	if v.tall then
		-- upright the bar has two rows: the treasury above, the buttons below
		local a, b = v.w / 790, v.w / 496
		t = b
		S.top_y = v.y1 - theme.TOP_H * (a + b)
		kit.anchor(S.g_left, 0, 720, v.x0, v.y1, a)
		kit.anchor(S.g_right, 1280, 720, v.x1, v.y1 - theme.TOP_H * a, b)
	else
		S.top_y = v.y1 - theme.TOP_H * t
		kit.anchor(S.g_left, 0, 720, v.x0, v.y1, t)
		kit.anchor(S.g_right, 1280, 720, v.x1, v.y1, t)
	end
	kit.anchor(S.g_bar, 640, theme.TOP_Y, (v.x0 + v.x1) / 2, S.top_y, t)
	local high = (v.y1 - S.top_y) / t + 10
	gui.set_size(S.bar_bg, v3(v.w / t + 16, high))
	gui.set_position(S.bar_bg, v3(640, theme.TOP_Y - 2 + high / 2))
	gui.set_size(S.bar_rim, v3(v.w / t, 12))
	kit.anchor(S.g_goal, 1280, theme.TOP_Y, v.x1, S.top_y, math.min(v.k, 1.2))
	local modes = kit.anchor(S.g_modes, 0, 0, v.x0, v.y0, v.k)
	local ends = kit.anchor(S.g_end, 1280, 0, v.x1, v.y0, v.k)
	-- clicks here never reach the map
	S.solid = { { v.x0, S.top_y - 4, v.x1, v.y1 }, ends(1062, 4, 1274, 108) }
	S.modes_rect = modes(4, 4, 228, 56)
	kit.anchor(S.g_duties, 1280, 0, v.x1, v.y0, v.k)
	kit.set_button(S.next_btn, { visible = v.touch })
	if v.touch then S.solid[3] = ends(984, 6, 1062, 74) end
	M.move_camera(S, S.cam.x, S.cam.y, S.cam.z)
end

-- The part of the plane where the map shows, and the zoom at which the map just covers it.
local function map_area(S)
	local v = kit.view
	return v.x0, v.y0, v.x1, S.top_y, math.max(v.w / S.map_w, (S.top_y - v.y0) / S.map_h)
end

-- For the adviser: where a province and an army stand on the plane.
function M.province_point(S, pid)
	local p = pid and S.layout and S.layout.provinces[pid]
	if not p then return nil end
	local w = gui.get_position(S.world)
	return w.x + p.center[1] * S.cam.z, w.y + (S.map_h - p.center[2]) * S.cam.z
end

function M.token_rect(S, army_id)
	for _, t in ipairs(S.token_nodes or {}) do
		if t.army.id == army_id then return { kit.rect(t.node) } end
	end
	return nil
end

-- An enemy city the selected army can reach, best one without an army in it; else any other place.
function M.suggest_target(S)
	local cv = S.map_cv
	local a = S.sel_army and S.reach and cv and S.reach_army
	if not a then return nil end
	local best, rank
	for id, r in pairs(S.reach) do
		local p = province(cv, id)
		local v = r.cost * 10 + id / 100
		if at_war(cv, cv.player_country, p.controller) then v = v - 1000 end
		for _, x in ipairs(cv.armies or {}) do
			if x.alive and x.province == id and x.country ~= cv.player_country then v = v + 500 end
		end
		if hostile_to(cv, cv.player_country, id) and not at_war(cv, cv.player_country, p.controller) then v = v + 2000 end
		if not rank or v < rank then best, rank = id, v end
	end
	return best
end

-- Puts map point (x, y) into the middle of the map area, as far as the edges of the map allow.
function M.move_camera(S, x, y, z)
	local x0, y0, x1, y1, least = map_area(S)
	z = math.max(least, math.min(math.max(2.6, least * 2.6), z))
	local hw, hh = (x1 - x0) / 2 / z, (y1 - y0) / 2 / z
	-- the open card hides the west of the map: it can be pulled out from under it
	S.cam.x = math.max(hw - (S.slack or 0) / z, math.min(S.map_w - hw, x))
	S.cam.y = math.max(hh, math.min(S.map_h - hh, y))
	S.cam.z = z
	gui.set_position(S.world, v3((x0 + x1) / 2 - S.cam.x * z, (y0 + y1) / 2 - S.cam.y * z))
	gui.set_scale(S.world, vmath.vector3(z, z, 1))
	living.zoomed(S, z, least)
	M.place_march(S)
end

local function map_to_plane(S, x, y)
	local p = gui.get_position(S.world)
	return p.x + x * S.cam.z, p.y + y * S.cam.z
end

local function plane_to_map(S, x, y)
	local p = gui.get_position(S.world)
	return (x - p.x) / S.cam.z, (y - p.y) / S.cam.z
end

function M.pan(S, dx, dy)
	S.glide = nil
	M.move_camera(S, S.cam.x - dx / S.cam.z, S.cam.y - dy / S.cam.z, S.cam.z)
end

-- Zooms so that the map point under (x, y) stays there.
function M.zoom(S, x, y, factor)
	S.glide = nil
	local mx, my = plane_to_map(S, x, y)
	local z0 = S.cam.z
	M.move_camera(S, S.cam.x, S.cam.y, z0 * factor)
	local nx, ny = plane_to_map(S, x, y)
	M.move_camera(S, S.cam.x + mx - nx, S.cam.y + my - ny, S.cam.z)
end

-- Slides the camera until the map point is well inside the free part of the screen. `around` = half of
-- the width and of the height to be seen with it, in units of the map.
function M.show_point(S, x, y, around)
	local x0, y0, x1, y1 = map_area(S)
	if S.card_rect then x0 = S.card_rect[3] end
	local px, py = map_to_plane(S, x, y)
	local mx, my = math.min(150, (x1 - x0) / 4), math.min(130, (y1 - y0) / 4)
	if around then
		mx = math.min((x1 - x0) / 2, math.max(mx, around[1] * S.cam.z + 80))
		my = math.min((y1 - y0) / 2, math.max(my, around[2] * S.cam.z + 40))
	end
	local dx = px < x0 + mx and px - x0 - mx or (px > x1 - mx and px - x1 + mx or 0)
	local dy = py < y0 + my and py - y0 - my or (py > y1 - my and py - y1 + my or 0)
	if dx ~= 0 or dy ~= 0 then S.glide = { x = S.cam.x + dx / S.cam.z, y = S.cam.y + dy / S.cam.z } end
end

-- The treasury counts to its new value instead of jumping.
local function roll_numbers(S, dt)
	for _, chip in pairs(S.top.chips) do
		if chip.shown and chip.shown ~= chip.value then
			chip.shown = chip.shown + (chip.value - chip.shown) * math.min(1, dt * 7)
			if math.abs(chip.value - chip.shown) < chip.near then chip.shown = chip.value end
			gui.set_text(chip.text, chip.write(chip.shown))
		end
	end
end

function M.update(S, dt)
	roll_numbers(S, dt)
	living.update(S, S.map_cv, dt)
	-- the card has gone: the map comes back to its edge
	if not S.card_rect and (S.slack or 0) > 0 then
		S.slack = S.slack * math.max(0, 1 - dt * 9)
		if S.slack < 1 then S.slack = 0 end
		M.move_camera(S, S.cam.x, S.cam.y, S.cam.z)
	end
	local g = S.glide
	if not g then return end
	local k = math.min(1, dt * 9)
	local x, y = S.cam.x + (g.x - S.cam.x) * k, S.cam.y + (g.y - S.cam.y) * k
	local ox, oy = S.cam.x, S.cam.y
	M.move_camera(S, x, y, S.cam.z)
	if math.abs(S.cam.x - ox) + math.abs(S.cam.y - oy) < 0.2 then S.glide = nil end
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
	return theme.MAP_X + x, theme.MAP_Y + S.map_h - y
end

-- Labels and tokens shrink on maps with many small provinces.
local function ui_scale(S) return S.layout and S.layout.ui_scale or 1 end

local function build_map(S, scenario)
	if S.built_for == scenario then return end
	for _, n in ipairs(S.map_nodes or {}) do gui.delete_node(n) end
	for _, n in pairs(S.shades or {}) do gui.delete_node(n) end
	S.map_nodes = {}
	S.tints, S.shades = {}, {}
	S.labels = {}
	S.layout = load_layout(scenario)
	if not S.layout then return end
	S.map_w, S.map_h = S.layout.width or theme.MAP_W, S.layout.height or theme.MAP_H
	local tex = "map_" .. scenario
	local base = kit.box({ parent = S.map_root, x = theme.MAP_X + S.map_w / 2, y = theme.MAP_Y + S.map_h / 2,
		w = S.map_w, h = S.map_h, image = scenario .. "_base", texture = tex })
	S.map_nodes[#S.map_nodes + 1] = base
	local snow = kit.box({ parent = S.map_root, x = theme.MAP_X + S.map_w / 2, y = theme.MAP_Y + S.map_h / 2,
		w = S.map_w, h = S.map_h, image = S.layout.snow, texture = tex })
	S.map_nodes[#S.map_nodes + 1] = snow
	living.built(S, base, snow)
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
		kit.icon(g, 0, 0, 22, "city")
		local name = kit.text({ parent = g, x = 0, y = 21, w = 190, h = 24, font = "label", pivot = gui.PIVOT_CENTER,
			color = theme.rgb(255, 246, 222), outline = theme.rgb(28, 16, 8), scale = 1.06 })
		local icons = {}
		for i = 1, 5 do icons[i] = kit.icon(g, 0, 40, 18, "capital") end
		S.labels[p.id] = { group = g, name = name, icons = icons }
		S.map_nodes[#S.map_nodes + 1] = g
	end
	-- thick state borders, shown between provinces of different rulers
	S.borders = {}
	for i, b in ipairs(S.layout.borders or {}) do
		local x, y = to_screen(S, b.x + b.w / 2, b.y + b.h / 2)
		local node = kit.box({ parent = S.border_root, x = x, y = y, w = b.w, h = b.h, image = b.image, texture = tex })
		S.borders[i] = { node = node, a = b.a, b = b.b, x = x, y = y, w = b.w, h = b.h, image = b.image }
		S.map_nodes[#S.map_nodes + 1] = node
	end
	S.built_for = scenario
end

function M.show(S, on)
	gui.set_enabled(S.root, on)
end

-- Opens a new session for `scenario` (or adopts an already restored view).
-- o = { seed, player, difficulty, characters, intro = show the goal first, before = snapshot from the save }.
function M.open(S, scenario, restored_view, o)
	o = o or {}
	S.scenario = scenario
	S.difficulty = o.difficulty  -- remembered for the list of saves and for "play again"
	S.characters = o.characters
	l10n.set_scope(scenario)
	S.sel_army, S.sel_prov = nil, nil
	S.reach, S.reach_key = nil, nil
	S.supply, S.march, S.hover_army = nil, nil, nil
	S.routes = o.routes or {}  -- marches longer than one season: { [army id] = { province ids } }
	S.hover_prov = nil
	S.prev_cv = nil
	S.token_pos = {}
	S.message = nil
	S.turn_from, S.fought = nil, nil
	S.life.sacked = {}
	S.map_cv = nil
	for _, lab in pairs(S.labels or {}) do lab.fogged, lab.clear = nil, nil end
	for _, chip in pairs(S.top.chips) do chip.shown = nil end
	S.way, S.peek, S.glide, S.card_rect, S.slack = nil, nil, nil, nil, 0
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
		local data = mods.scenario(scenario)
		if not data then
			M.toast(S, F("ui.msg.scenario_missing", "missing %s", scenario, "-"), true)
			return false
		end
		local err
		view, err = g:open(scenario, { scenario_json = data, seed = o.seed or 42, session_id = "s1", player = o.player, difficulty = o.difficulty, characters = o.characters })
		if not view then
			M.toast(S, F("ui.msg.open_failed", "open failed %s", tostring(err)), true)
			return false
		end
	end
	S.view = view
	mark_sieges(view.campaign)
	S.heard = o.heard or fog.memory()
	S.map_cv = fog.project(view.campaign, S.heard)
	S.app.store:apply(view.revision, view, scenario)
	build_map(S, scenario)
	local cv = cv_of(S)
	S.prev_cv = o.before or M.snapshot(cv)
	S.guided = o.guided == true
	M.home(S)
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
	mark_sieges(view.campaign)
	S.map_cv = fog.project(view.campaign, S.heard)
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
	kit.delete(S.top.standard)
	S.top.standard = kit.standard(S.g_left, { x = 30, y = theme.TOP_Y + theme.TOP_H / 2 + 1, w = 36, country = me })
	gui.set_text(S.top.name, me and fmt.country(me) or "-")
	gui.set_text(S.top.season, cv.played_on and fmt.date(cv) .. " · " .. F("cl.top.turn_on", "turn %d", cv.season) or (cv.year or 0) ~= 0 and F("cl.top.season_year", "%s, %d BC · turn %d of %d", fmt.season(cv.season_name), cv.year, cv.season, cv.seasons_total)
		or F("cl.top.season", "Season %d of %d · %s", cv.season, cv.seasons_total, fmt.season(cv.season_name)))
	kit.fit_text(S.top.season, 180, 0.9, 0.7)
	for k, chip in pairs(S.top.chips) do
		local thousandths = k == "gold" or k == "grain"
		chip.value = me and (thousandths and me[k .. "_milli"] or me[k]) or 0
		chip.write, chip.near = thousandths and fmt.milli or fmt.int, thousandths and 60 or 0.6
		if not chip.shown or S.replay then  -- a number that has not been seen yet; during the replay the old one waits
			chip.shown = chip.shown or chip.value
			if S.replay then chip.value = chip.shown end
			gui.set_text(chip.text, chip.write(chip.shown))
		elseif chip.shown == chip.value then
			gui.set_text(chip.text, chip.write(chip.value))
		end
		local warn = (k == "gold" and me and me.gold_milli < 0) or (k == "grain" and me and me.grain_milli <= 0)
		gui.set_color(chip.text, warn and theme.red or theme.cream)
	end
	-- what the season brings: the core's own forecast of the budget
	local b = me and me.budget or {}
	local change = { gold = (b.gold or 0) / 1000, grain = (b.grain or 0) / 1000, influence = b.influence or 0 }
	for k, chip in pairs(S.top.chips) do
		local d = change[k] or 0
		local shown = math.abs(d) >= 0.5
		gui.set_text(chip.delta, shown and F("cl.top.change", "%s next", fmt.signed(d)) or "")
		gui.set_color(chip.delta, d < 0 and theme.red or theme.good)
	end
	kit.set_button(S.top.lang, { text = string.upper(l10n.lang()) })
	kit.set_button(S.top.menu, { text = T("cl.btn.menu", "Menu") })
	local has_realm = scenario_info(S, cv).realm ~= nil
	kit.set_button(S.top.realm, { text = T("cl.btn.realm", "Realm"), visible = has_realm })
	S.has_realm = has_realm
	gui.set_enabled(S.mode_bg, has_realm)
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
	if S.info and S.info.scenario == S.scenario and S.info.stamp == mods.stamp then return S.info end
	local info = { scenario = S.scenario, stamp = mods.stamp, victory = {}, rivers = {}, reserve = {} }
	local ok, t = pcall(json.decode, mods.scenario(tostring(S.scenario)) or "{}")
	if ok and type(t) == "table" then
		info.victory = t.victory or {}
		info.realm = t.realm
		info.diplomacy = t.diplomacy
		info.politics = t.politics
		info.assault = t.assault
		info.countries = t.countries
		info.reserve = {}  -- flags that wait for a revolt
		for _, c in ipairs(t.countries or {}) do info.reserve[c.key] = c.reserve == true end
		info.units = t.unit_types or {}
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

-- Next / previous value in a ring; nil when the ring is empty.
local function ring_step(list, cur, by)
	local n = #list
	if n == 0 then return nil end
	local at
	for i, v in ipairs(list) do
		if v == cur then at = i break end
	end
	if not at then return by >= 0 and list[1] or list[n] end
	return list[((at - 1 + by) % n) + 1]
end

-- Cities of the same realm as `p` that stand on the known map, in province order.
local function province_ring(S, p)
	local cv = cv_of(S)
	local map = S.map_cv
	local ids = {}
	if not cv or not p then return ids end
	for _, q in ipairs(cv.provinces or {}) do
		local seen = map and province(map, q.id)
		if q.owner == p.owner and (q.id == p.id or (seen and not seen.fogged)) then ids[#ids + 1] = q.id end
	end
	return ids
end

-- Armies of the same side that stand on the known map, in army order.
local function army_ring(cv, a)
	local ids = {}
	local own = a.country == cv.player_country
	for _, x in ipairs(cv.armies or {}) do
		if x.alive and (x.id == a.id or (own and x.country == cv.player_country) or (not own and x.country == a.country)) then
			ids[#ids + 1] = x.id
		end
	end
	return ids
end

-- Provinces the selected army can be ordered to this season: { [id] = { path, cost } }. The core's
-- preview confirms every candidate, cheapest first, until it runs out of movement points.
-- S.far keeps the cheapest route to every province, for marches longer than a season.
local function update_reach(S, cv)
	local a = S.sel_army and selected_army(S, cv)
	if not a or not a.alive or a.country ~= cv.player_country or not planning(S) then
		S.reach, S.far, S.reach_key = nil, nil, nil
		return
	end
	local key = a.id .. ":" .. tostring(S.gateway.session_id) .. ":" .. tostring(S.gateway.revision)
	if S.reach_key == key then return end
	S.reach_key = key
	S.reach_army = a.id
	S.reach = {}
	S.far = find_routes(cv, a.province, scenario_info(S, cv).rivers)
	local list = {}
	for id, r in pairs(S.far) do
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
			S.reach[r.id] = { path = r.path, cost = r.cost }
		elseif string.find(tostring(err), "insufficient_movement_points", 1, true) then
			limit = r.cost
		end
	end
end

-- Provinces where an army of `who` would be supplied: at most three steps from an own or allied
-- city that is not besieged, over friendly land (the same rule as in the core).
local function supply_area(cv, who)
	local open = {}
	for _, p in ipairs(cv.passages or {}) do
		if p.a == who then open[p.b] = true elseif p.b == who then open[p.a] = true end
	end
	local function friendly(p)
		return p.owner == who or p.controller == who or open[p.controller] or allied(cv, who, p.owner) or allied(cv, who, p.controller)
	end
	local depth, queue = {}, {}
	for _, p in ipairs(cv.provinces or {}) do
		if not p.besieged and p.owner == p.controller and (p.owner == who or allied(cv, who, p.owner)) then
			depth[p.id] = 0
			queue[#queue + 1] = p
		end
	end
	local qi = 1
	while queue[qi] do
		local p = queue[qi]
		qi = qi + 1
		if depth[p.id] < 3 then
			for _, nb in ipairs(p.neighbors or {}) do
				if not depth[nb] then
					depth[nb] = depth[p.id] + 1
					local np = province(cv, nb)
					if np and friendly(np) then queue[#queue + 1] = np end
				end
			end
		end
	end
	return depth
end

-- Rough strength for the forecasts: men by the attack and defence of their arms, with a little for
-- experience. The core fights the real battle.
local function army_power(S, cv, a)
	local units = scenario_info(S, cv).units or {}
	local sum = 0
	for _, r in ipairs(a.regiments or {}) do
		local u = units[r.unit_key] or {}
		sum = sum + (r.men or 0) * ((u.attack_milli or 8000) + (u.defense_milli or 8000)) / 16000 * (1 + (r.experience or 0) / 400)
	end
	return a.supplied and sum or sum * 0.8
end

-- Who would meet in `pid` if army `a` went there: men and strength of both sides.
local function clash(S, cv, a, pid)
	local me = cv.player_country
	local own, foe = { men = 0, power = 0 }, { men = 0, power = 0 }
	for _, x in ipairs(cv.armies or {}) do
		if x.alive then
			local side
			if x.country == me then
				local goes = x.has_order and x.path and x.path[#x.path] == pid
				if x.id == a.id or goes or x.province == pid then side = own end
			elseif x.province == pid and at_war(cv, me, x.country) then
				side = foe
				foe.country = foe.country or x.country
			end
			if side then
				side.men = side.men + army_men(x)
				side.power = side.power + army_power(S, cv, x)
			end
		end
	end
	return own, foe
end

-- Caption and colour for a ratio of strengths.
local function odds(own, foe)
	local r = own / math.max(1, foe)
	if r >= 1.7 then return T("cl.odds.great", "Overwhelming advantage"), theme.good end
	if r >= 1.2 then return T("cl.odds.good", "The advantage is ours"), theme.good end
	if r >= 0.84 then return T("cl.odds.even", "Forces are equal"), theme.gold_soft end
	if r >= 0.6 then return T("cl.odds.bad", "The enemy is stronger"), theme.red_dark end
	return T("cl.odds.awful", "The enemy is far stronger"), theme.red
end

-- Province colour of the current map mode; nil means the usual colour of the owner.
mode_color = function(S, cv, p)
	local mode = S.map_mode or "politics"
	local realm = scenario_info(S, cv).realm
	if mode == "politics" or not realm then return nil end
	if mode == "diplomacy" then return diplomacy_ui.stance_color(cv, p.controller) end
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

-- `fade`: seconds in which the colours and state borders flow to the new ones.
local function refresh_map(S, cv, fade)
	local me = cv.player_country
	-- The engine holds 1024 animations and a colour takes four: a whole world cannot fade in at once.
	local changed = 0
	for _, p in ipairs(cv.provinces or {}) do
		local lab = S.labels[p.id]
		if lab and lab.fogged ~= nil and lab.fogged ~= (p.fogged == true) then changed = changed + 1 end
	end
	local calm = changed > 24
	local function paint(node, col, seconds)
		gui.cancel_animations(node, "color")
		seconds = not calm and (seconds or fade)
		if seconds then
			local c = gui.get_color(node)
			if math.abs(c.x - col.x) + math.abs(c.y - col.y) + math.abs(c.z - col.z) + math.abs(c.w - col.w) < 0.004 then return end
		end
		if seconds then gui.animate(node, "color", col, gui.EASING_INOUTQUAD, seconds) else gui.set_color(node, col) end
	end
	local strangled = {}  -- whose harbours a hostile fleet has closed
	for _, c in ipairs(cv.countries or {}) do strangled[c.id] = (c.blockaded_by or 0) ~= 0 end
	living.season(S, cv)
	living.names(S, cv)
	living.sieges(S, cv)
	living.mist(S, cv)
	for _, p in ipairs(cv.provinces or {}) do
		local tint = S.tints[p.id]
		local lab = S.labels[p.id]
		local hidden = p.fogged == true
		local transition = lab and lab.fogged ~= nil and lab.fogged ~= hidden and 0.38 or nil
		if tint then
			local owner = country_by_id(cv, living.ruler(S, p))
			local col = not hidden and mode_color(S, cv, p) or theme.country_color(owner)
			local a = p.id == S.hover_prov and 0.66 or 0.5
			if hidden then
				-- Reuse the province mask so fog follows the coastline at every zoom.
				-- What was heard is dim, old news dimmer, and a land without news has no colour at all.
				local k = p.unknown and 0 or p.stale and 0.12 or 0.24
				col = vmath.vector4(0.06 + col.x * k, 0.08 + col.y * k, 0.12 + col.z * k, 1)
				a = (p.unknown and 0.88 or p.stale and 0.82 or 0.72) - (p.id == S.hover_prov and 0.12 or 0)
			elseif S.reach then
				if S.reach[p.id] then
					col = theme.lighten(col, 0.22)
					a = p.id == S.hover_prov and 0.8 or 0.62
				else
					col = theme.darken(col, 0.45)
					a = p.id == S.hover_prov and 0.7 or 0.6
				end
			end
			paint(tint, theme.with_alpha(col, a), transition)
			-- the drawn borders of an unknown land sink into the dark as well
			local o, shade = S.layout.provinces[p.id].outline, S.shades[p.id]
			if p.unknown and not shade and o then
				local x, y = to_screen(S, o.x + o.w / 2, o.y + o.h / 2)
				shade = kit.box({ parent = tint, x = 0, y = 0, w = o.w, h = o.h, image = o.image, texture = "map_" .. S.built_for, color = theme.rgb(20, 23, 34, 0.8) })
				gui.set_parent(shade, S.tint_root)
				gui.set_position(shade, v3(x, y))
				S.shades[p.id] = shade
			elseif shade and not p.unknown then
				if calm then
					gui.delete_node(shade)
				else
					gui.animate(shade, "color.w", 0, gui.EASING_OUTQUAD, 0.8, 0, function(_, gone) gui.delete_node(gone) end)
				end
				S.shades[p.id] = nil
			end
		end
		if lab then
			local clear = p.unknown and 0 or p.stale and 0.38 or hidden and 0.6 or 1
			if lab.clear ~= clear then
				lab.fogged, lab.clear = hidden, clear
				paint(lab.group, vmath.vector4(1, 1, 1, clear), transition)
			end
			gui.set_text(lab.name, fmt.province(p))
			local icons = {}
			if not hidden and is_capital(cv, p.id) then icons[#icons + 1] = "capital" end
			if p.fortress then icons[#icons + 1] = "fort" end
			if p.has_walls and not p.fortress then icons[#icons + 1] = "walls" end
			if p.besieged then icons[#icons + 1] = "siege" end
			if p.coast and strangled[p.controller] then icons[#icons + 1] = "blockade" end
			if p.occupied then icons[#icons + 1] = "occupied" end
			if p.famine then icons[#icons + 1] = "famine" end
			if p.owner == me and ((p.build_queued or "") ~= "" or (p.recruit_queued or "") ~= "") then icons[#icons + 1] = "hourglass" end
			local n = math.min(#icons, 5)
			for i = 1, 5 do
				local node = lab.icons[i]
				if i <= n then
					gui.set_enabled(node, true)
					gui.play_flipbook(node, "icon_" .. icons[i])
					gui.set_position(node, v3((i - (n + 1) / 2) * 19, 40))
				else
					gui.set_enabled(node, false)
				end
			end
		end
	end
	for _, b in ipairs(S.borders or {}) do
		local pa, pb = province(cv, b.a), province(cv, b.b)
		local on = pa ~= nil and pb ~= nil and not pa.unknown and not pb.unknown and living.ruler(S, pa) ~= living.ruler(S, pb)
		if on ~= b.on and fade then
			gui.set_enabled(b.node, true)
			gui.set_color(b.node, theme.rgb(58, 14, 10, on and 0 or 0.92))
			paint(b.node, theme.rgb(58, 14, 10, on and 0.92 or 0))
		elseif not fade then
			gui.set_enabled(b.node, on)
			paint(b.node, theme.rgb(58, 14, 10, 0.92))
		end
		b.on = on
	end
end

local function center_of(S, pid)
	local p = S.layout and S.layout.provinces[pid]
	if not p then return 0, 0 end
	return to_screen(S, p.center[1], p.center[2])
end

local TOKEN_DY = -34  -- army standards stand below the city (also in living_map.lua)

local function refresh_tokens(S, cv)
	if S.token_glow then gui.cancel_animations(S.token_glow) end
	S.token_glow = nil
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
		-- the selected army, then the player's ones, at most three tokens; the rest is a "+N" badge
		table.sort(list, function(x, y)
			if (x.id == S.sel_army) ~= (y.id == S.sel_army) then return x.id == S.sel_army end
			local px, py = x.country == cv.player_country, y.country == cv.player_country
			if px ~= py then return px end
			return x.id < y.id
		end)
		local extra = math.max(0, #list - 3)
		local n = math.min(#list, 3) + (extra > 0 and 1 or 0)
		if extra > 0 then
			local more = kit.group(S.token_dyn, cx + (n - (n + 1) / 2) * 42 * ui, cy + TOKEN_DY * ui)
			gui.set_scale(more, vmath.vector3(ui, ui, 1))
			kit.box({ parent = more, x = 0, y = 0, w = 32, h = 24, image = "bar", slice = 8, color = theme.rgb(30, 18, 10, 0.9) })
			kit.text({ parent = more, x = 0, y = 1, w = 30, h = 16, text = "+" .. extra, pivot = gui.PIVOT_CENTER, color = theme.cream, scale = 0.95 })
		end
		for i, a in ipairs(list) do
			if i > 3 then break end
			local x = cx + (i - (n + 1) / 2) * 42 * ui
			local y = cy + TOKEN_DY * ui
			local c = country_by_id(cv, a.country)
			local g = kit.group(S.token_dyn, x, y)
			local k = ui * 0.84
			gui.set_scale(g, vmath.vector3(k, k, 1))
			if S.sel_army == a.id then
				local glow = kit.box({ parent = g, x = 0, y = 0, w = 92, h = 104, image = "soft", color = theme.with_alpha(theme.gold_soft, 1) })
				gui.animate(glow, "scale", v3(1.22, 1.22), gui.EASING_INOUTSINE, 0.7, 0, nil, gui.PLAYBACK_LOOP_PINGPONG)
				S.token_glow = glow
			end
			kit.standard(g, { x = 0, y = 0, w = 48, country = c })
			-- what answers a click: without the finial and the fringe, or it would cover the city above
			local touch = kit.box({ parent = g, x = 0, y = 0, w = 48, h = 60, image = "white", color = theme.clear })
			kit.text({ parent = g, x = 0, y = -20, w = 50, h = 16, font = "label", scale = 0.86, pivot = gui.PIVOT_CENTER,
				text = fmt.men_short(army_men(a)), color = theme.cream, outline = theme.rgb(20, 12, 6) })
			if not a.supplied then kit.icon(g, 20, 26, 20, "famine") end
			if a.country == cv.player_country and ((a.has_order and #(a.path or {}) > 0) or S.routes[a.id]) then kit.icon(g, -20, 26, 20, "march") end
			S.token_nodes[#S.token_nodes + 1] = { node = touch, army = a }
			-- slide from the previous position after a season
			local old = S.token_pos and S.token_pos[a.id]
			local walk = old and S.replay and S.replay.walks[a.id]
			if walk then
				living.walk(S, g, walk, old.x, old.y, x, y)
			elseif old and (old.province == pid or a.country == cv.player_country) and (old.x ~= x or old.y ~= y) then
				gui.set_position(g, v3(old.x, old.y))
				gui.animate(g, "position", v3(x, y), gui.EASING_INOUTQUAD, 0.4)
			end
			new_pos[a.id] = { x = x, y = y, province = pid }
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
		local e = math.min(stop, s + 10)
		local mx, my = x0 + ux * (s + e) / 2, y0 + uy * (s + e) / 2
		for pass = 1, 2 do
			local d = kit.box({ parent = parent, x = mx, y = my, w = e - s + (pass == 1 and 3 or 0), h = pass == 1 and 8 or 5, image = "white",
				color = pass == 1 and theme.rgb(40, 20, 8, 0.7 * color.w) or color })
			gui.set_rotation(d, vmath.vector3(0, 0, math.deg(ang)))
		end
		s = s + 16
	end
	return ang
end

-- Dashed route with an arrow head at the destination.
local function draw_route(S, from, path, first, col)
	local x0, y0 = center_of(S, from)
	for i = first, #path do
		local x1, y1 = center_of(S, path[i])
		local ang = draw_dashes(S.path_dyn, x0, y0, x1, y1, col, i == first and 16 or 4, i == #path and 24 or 4)
		if i == #path and ang then
			local tip = kit.box({ parent = S.path_dyn, x = x1 - math.cos(ang) * 22, y = y1 - math.sin(ang) * 22, w = 26, h = 26,
				image = "arrow", color = col })
			gui.set_rotation(tip, vmath.vector3(0, 0, math.deg(ang)))
		end
		x0, y0 = x1, y1
	end
end

-- Route of army `a` to `pid` continuing its waypoints when `append` is set.
local function plan_route(S, cv, a, pid, append)
	local full = {}
	if append or S.way then
		local base = S.way or (S.routes[a.id] and S.routes[a.id].path) or (a.has_order and a.path) or {}
		for i, id in ipairs(base) do full[i] = id end
	end
	local from = full[#full] or a.province
	if from == pid then return nil end
	local r = find_routes(cv, from, scenario_info(S, cv).rivers)[pid]
	if not r then return nil end
	for _, id in ipairs(r.path) do full[#full + 1] = id end
	return full
end

-- Seasons and movement points a route takes: four points a season, a step is never split.
local function route_time(S, cv, army, path)
	local rivers = scenario_info(S, cv).rivers
	local points = planning(S) and math.max(3, army.march_points or 4) or 4  -- the commander may be a quick or a slow marcher
	local cost, seasons, left = 0, 1, points
	local cur = army.province
	for _, id in ipairs(path) do
		local p = province(cv, id)
		local c = TERRAIN_COST[p and p.terrain] or 2
		if rivers[math.min(cur, id) .. "-" .. math.max(cur, id)] then c = c + 1 end
		if c > left then seasons, left = seasons + 1, points end
		left = left - c
		cost = cost + c
		cur = id
	end
	return seasons, cost
end

local function refresh_paths(S, cv)
	for _, n in ipairs(S.path_loops or {}) do gui.cancel_animations(n) end
	S.path_loops = {}
	kit.delete(S.path_dyn)
	S.path_dyn = kit.group(S.path_root, 0, 0)
	kit.delete(S.badge_dyn)
	S.badge_dyn = kit.group(S.badge_root, 0, 0)
	local function loop(node, property, to, easing, duration)
		gui.animate(node, property, to, easing, duration, 0, nil, gui.PLAYBACK_LOOP_PINGPONG)
		S.path_loops[#S.path_loops + 1] = node
	end
	local ui = ui_scale(S)
	local sel = S.sel_army and selected_army(S, cv)
	-- gold outline of the selection
	local pid = sel and sel.province or S.sel_prov
	local o = pid and S.layout and S.layout.provinces[pid] and S.layout.provinces[pid].outline
	if o then
		local x, y = to_screen(S, o.x + o.w / 2, o.y + o.h / 2)
		local n = kit.box({ parent = S.path_dyn, x = x, y = y, w = o.w, h = o.h, image = o.image, texture = "map_" .. S.built_for, color = theme.gold_soft })
		loop(n, "color.w", 0.55, gui.EASING_INOUTSINE, 0.9)
	end
	if S.reach and sel then
		-- limits of supply: blue line between supplied and unsupplied provinces
		local fed = supply_area(cv, cv.player_country)
		for _, b in ipairs(S.borders or {}) do
			if (fed[b.a] ~= nil) ~= (fed[b.b] ~= nil) then
				kit.box({ parent = S.path_dyn, x = b.x, y = b.y, w = b.w, h = b.h, image = b.image, texture = "map_" .. S.built_for, color = theme.rgb(120, 214, 255) })
			end
		end
		-- movement points for every reachable province, swords or a siege tower where it means war
		for id, r in pairs(S.reach) do
			local cx, cy = center_of(S, id)
			local g = kit.group(S.badge_dyn, cx + 25 * ui, cy)
			gui.set_scale(g, vmath.vector3(ui, ui, 1))
			kit.box({ parent = g, x = 0, y = 0, w = 25, h = 25, image = "circle", color = theme.gold })
			kit.box({ parent = g, x = 0, y = 0, w = 21, h = 21, image = "circle", color = theme.rgb(40, 24, 12) })
			kit.text({ parent = g, x = 0, y = 1, w = 24, h = 18, pivot = gui.PIVOT_CENTER, font = "label", scale = 0.92, text = tostring(r.cost), color = theme.gold_soft })
			local _, foe = clash(S, cv, sel, id)
			if province(cv, id).fogged then
				kit.text({ parent = g, x = -50, y = 0, w = 24, h = 24, text = "?", font = "label", pivot = gui.PIVOT_CENTER, color = theme.gold_soft, outline = theme.ink })
			elseif foe.men > 0 or hostile_to(cv, cv.player_country, id) then
				local w = kit.icon(g, -50, 0, 28, foe.men > 0 and "battle" or "siege")
				loop(w, "scale", v3(1.18, 1.18), gui.EASING_INOUTSINE, 0.6)
			end
			if not fed[id] then kit.icon(g, 0, 22, 18, "famine") end
		end
		-- crossings near the army that a fleet has closed
		for _, l in ipairs(cv.closed_lanes or {}) do
			local a, b = S.far and S.far[l.a], S.far and S.far[l.b]
			if not (province(cv, l.a).fogged and province(cv, l.b).fogged) and
				(l.a == sel.province or l.b == sel.province or math.min(a and a.cost or 99, b and b.cost or 99) <= 10) then
				local ax, ay = center_of(S, l.a)
				local bx, by = center_of(S, l.b)
				local n = kit.icon(S.badge_dyn, (ax + bx) / 2, (ay + by) / 2, 30 * ui, "blockade")
				loop(n, "scale", v3(1.14, 1.14), gui.EASING_INOUTSINE, 0.7)
			end
		end
		if S.march then
			draw_route(S, sel.province, S.march.path, 1, theme.rgb(255, 150, 110))
		elseif S.hover_prov and S.hover_prov ~= sel.province then
			local path = plan_route(S, cv, sel, S.hover_prov, S.shift)
			if path then draw_route(S, sel.province, path, 1, theme.with_alpha(theme.gold_soft, 0.7)) end
		end
	end
	if S.replay then return end  -- the turn is being shown; new orders come after it
	for _, a in ipairs(cv.armies or {}) do
		if a.alive and a.country == cv.player_country then
			local col = (S.sel_army == a.id) and theme.gold_soft or theme.rgb(255, 240, 210, 0.85)
			local ordered = a.has_order and a.path and #a.path > 0
			local route = S.routes[a.id]
			if route then
				-- this season's part is bright, the rest of a long march is dim
				draw_route(S, a.province, route.path, 1, theme.with_alpha(col, 0.5))
			end
			if ordered then draw_route(S, a.province, a.path, (a.path_index or 0) + 1, col) end
		end
	end
end

-- ---------------------------------------------------------------------- the floating card

local PX, PW = 8, 332
local LEFT = PX + 18
local CARD_TOP = theme.TOP_Y - 12
local HALF = (PW - 46) / 2  -- width of a button when two stand in a row
local BX1, BX2 = LEFT + HALF / 2, PX + PW - 18 - HALF / 2

local function bar(parent, x, y, w, value, max, color)
	kit.bar(parent, x, y, w, (max > 0) and value / max or 0, color)
end

local function close_card(S)
	S.sel_army, S.sel_prov, S.march, S.way = nil, nil, nil, nil
	M.refresh(S)
end

local function stat_row(parent, y, icon, label, value)
	kit.icon(parent, LEFT + 10, y, 22, icon)
	kit.text({ parent = parent, x = LEFT + 28, y = y, w = 160, h = 18, text = label, color = theme.ink_soft })
	kit.text({ parent = parent, x = PX + PW - 20, y = y, w = 150, h = 18, text = value, pivot = gui.PIVOT_E, scale = 1.05 })
end

local function section(parent, y, title)
	kit.text({ parent = parent, x = LEFT, y = y, w = PW - 40, h = 16, text = fmt.upper(title), color = theme.ink_faint, scale = 0.85 })
	kit.box({ parent = parent, x = PX + PW / 2, y = y - 11, w = PW - 40, h = 1, image = "white", color = theme.rule })
end

local function province_details(S, cv, P, p, y)
	if p.unknown then
		kit.text({ parent = P, x = LEFT, y = y - 22, w = PW - 38, h = 44, wrap = true, text = T("cl.fog.unknown_land", "Move closer or make friends in these parts.") })
		return y - 62
	end
	if p.fogged then
		section(P, y, T("cl.fog.title", "Fog of war"))
		if p.stale then
			kit.text({ parent = P, x = LEFT, y = y - 54, w = PW - 38, h = 70, wrap = true, scale = 0.94,
				text = F("cl.fog.stale", "The last news is from turn %d. Whose land it is now, nobody can say.", p.stale) })
			return y - 122
		end
		kit.text({ parent = P, x = LEFT, y = y - 54, w = PW - 38, h = 70, wrap = true, scale = 0.94,
			text = T("cl.fog.explain", "Move an army here or to a neighbouring province to see local forces and the state of the city.") })
		return y - 122
	end
	local controller = country_by_id(cv, p.controller)
	local mine = p.owner == cv.player_country and p.controller == cv.player_country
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
		if fx > PX + PW - 100 then
			fx = LEFT
			y = y - 22
		end
		kit.icon(P, fx + 9, y, 20, f[1])
		local t = kit.text({ parent = P, x = fx + 22, y = y, w = 120, h = 18, text = f[2], scale = 0.9 })
		fx = fx + 30 + kit.text_width(t)
	end
	if #flags > 0 then y = y - 26 end

	section(P, y, T("cl.sec.province", "Province"))
	y = y - 30
	stat_row(P, y, "recruits", T("cl.stat.population", "Population"), fmt.int(p.population))
	if scenario_info(S, cv).realm then
		y = y - 26
		stat_row(P, y, "prosperity", T("cl.stat.prosperity", "Prosperity"), string.format("%d%%", p.prosperity or 0))
		tips.area({ parent = P, x = PX + PW / 2, y = y, w = PW - 24, h = 25 }, function() return breakdown.prosperity(p) end)
	end
	y = y - 26
	kit.icon(P, LEFT + 10, y, 22, "temple")
	kit.text({ parent = P, x = LEFT + 28, y = y, w = 100, h = 18, text = T("cl.stat.loyalty", "Loyalty"), color = theme.ink_soft })
	local loy = p.loyalty or 0
	bar(P, LEFT + 126, y, PW - 210, loy, 100, loy >= 60 and theme.green or (loy >= 35 and theme.gold or theme.red))
	kit.text({ parent = P, x = PX + PW - 20, y = y, w = 40, h = 18, text = tostring(loy), pivot = gui.PIVOT_E, scale = 1.1 })
	if #(p.loyalty_parts or {}) > 0 then
		tips.area({ parent = P, x = PX + PW / 2, y = y, w = PW - 24, h = 25 }, function() return breakdown.loyalty(p) end)
	end
	y = y - 26
	if (p.max_resilience or 0) > 0 then
		kit.icon(P, LEFT + 10, y, 22, "fort")
		kit.text({ parent = P, x = LEFT + 28, y = y, w = 100, h = 18, text = T("cl.stat.resilience", "Defence"), color = theme.ink_soft })
		bar(P, LEFT + 126, y, PW - 222, p.resilience or 0, p.max_resilience, theme.blue)
		kit.text({ parent = P, x = PX + PW - 20, y = y, w = 60, h = 18, text = string.format("%d/%d", p.resilience or 0, p.max_resilience),
			pivot = gui.PIVOT_E, scale = 1.0 })
		tips.area({ parent = P, x = PX + PW / 2, y = y, w = PW - 24, h = 25 }, function() return breakdown.defence(p) end)
		y = y - 26
	end
	if #(p.garrison or {}) > 0 then
		local men = 0
		for _, r in ipairs(p.garrison) do men = men + r.men end
		stat_row(P, y, "recruits", T("cl.siege.garrison", "Garrison"), F("cl.siege.garrison_men", "%d {regiment|regiments}, %s men", #p.garrison, fmt.int(men)))
		tips.area({ parent = P, x = PX + PW / 2, y = y, w = PW - 24, h = 25 }, function() return breakdown.garrison(p) end)
		y = y - 26
	end

	section(P, y, T("cl.sec.buildings", "Buildings"))
	y = y - 34
	if scenario_info(S, cv).realm then
		local list = {}
		for i, b in ipairs(p.buildings or {}) do list[i] = { b, p.levels and p.levels[i] or 1 } end
		if (p.build_queued or "") ~= "" and realm_ui.level_of(p, p.build_queued) == 0 then list[#list + 1] = { p.build_queued, 0 } end
		local slots = math.max(p.slots or 0, #list)
		local step = math.min(42, (PW - 36) / math.max(1, slots))
		for i = 1, slots do
			local x = LEFT + step / 2 + (i - 1) * step
			kit.box({ parent = P, x = x, y = y - 4, w = step - 4, h = 46, image = "bar", slice = 7, color = theme.card })
			local it = list[i]
			if it then
				local ic = kit.icon(P, x, y, math.min(32, step - 6), it[1])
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
			local x = LEFT + 28 + (i - 1) * 60
			local ic = kit.icon(P, x, y, 32, b)
			local queued = p.build_queued == b
			if not have[b] then gui.set_color(ic, vmath.vector4(1, 1, 1, queued and 0.75 or 0.22)) end
			local lt = kit.text({ parent = P, x = x, y = y - 24, w = 58, h = 14, text = fmt.building(b), pivot = gui.PIVOT_CENTER, scale = 0.8,
				color = have[b] and theme.ink or theme.ink_faint })
			kit.fit_text(lt, 57, 0.8, 0.5)
			if queued then kit.icon(P, x + 13, y + 12, 16, "hourglass") end
		end
	end
	y = y - 50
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
		local rt = kit.text({ parent = P, x = LEFT + 22, y = y, w = PW - 150, h = 18,
			text = F("cl.prov.recruiting", "Recruiting: %s (%d)", fmt.unit(p.recruit_queued), p.recruit_left or 0) })
		kit.fit_text(rt, PW - 146, 1, 0.6)
		if mine and planning(S) then
			kit.button({ parent = P, x = PX + PW - 58, y = y, w = 78, h = 24, text = T("cl.btn.cancel", "Cancel"), scale = 0.85,
				on_click = function() M.command(S, "cancel_recruit", { province = tostring(p.id) }, F("cl.msg.recruit_cancelled", "Recruitment cancelled: %s", fmt.province(p))) end })
		end
		y = y - 26
	end
	y = y - 6
	return y
end

-- A city under our siege: what is ready for the assault, and the order to storm it this turn.
local function storm_block(S, cv, P, p, y)
	if not p or p.works_by ~= cv.player_country or (p.works or 0) < 1 or not p.besieged then return y end
	local ready = p.works == 1 and T("cl.siege.works1", "Ready: ram and ladders") or p.works == 2 and T("cl.siege.works2", "Ready: ram, ladders, a siege tower") or T("cl.siege.works3", "Ready: ram, ladders, two siege towers")
	kit.icon(P, LEFT + 10, y, 22, "siege")
	local t = kit.text({ parent = P, x = LEFT + 28, y = y, w = PW - 60, h = 18, text = ready, color = theme.gold_soft })
	kit.fit_text(t, PW - 62, 1, 0.6)
	tips.area({ parent = P, x = PX + PW / 2, y = y, w = PW - 24, h = 25 }, function() return breakdown.works(p) end)
	y = y - 32
	kit.button({ id = "storm", parent = P, x = PX + PW / 2, y = y, w = PW - 36, h = 36, icon = "battle", style = p.storm and "active" or "primary",
		text = p.storm and T("cl.siege.storm_on", "The assault is ordered (cancel)") or T("cl.siege.storm", "Storm the city this turn"), enabled = planning(S) and (p.can_storm or p.storm) == true,
		on_click = function()
			M.command(S, "storm_city", { province = tostring(p.id), on = p.storm and "0" or "1" },
				p.storm and F("cl.siege.msg_off", "%s: the siege goes on", fmt.province(p)) or F("cl.siege.msg_on", "%s: the assault begins when you end the turn", fmt.province(p)))
		end })
	return y - 46
end

-- Our city is under siege: the garrison may go out by night and burn what has been built.
local function sally_block(S, cv, P, p, y)
	if not p.besieged or (p.works or 0) < 1 or not (p.can_sally or p.sally) then return y end
	kit.icon(P, LEFT + 10, y, 22, "siege")
	local t = kit.text({ parent = P, x = LEFT + 28, y = y, w = PW - 60, h = 18, text = p.works == 1 and T("cl.siege.foe1", "The enemy has a ram and ladders") or p.works == 2 and T("cl.siege.foe2", "The enemy has a ram and a tower") or T("cl.siege.foe3", "The enemy has a ram and two towers"), color = theme.red })
	kit.fit_text(t, PW - 62, 1, 0.6)
	tips.area({ parent = P, x = PX + PW / 2, y = y, w = PW - 24, h = 25 }, function() return breakdown.sally(p) end)
	y = y - 32
	kit.button({ id = "sally", parent = P, x = PX + PW / 2, y = y, w = PW - 36, h = 36, icon = "battle", style = p.sally and "active" or "primary",
		text = p.sally and T("cl.siege.sally_on", "The sally is ordered (cancel)") or T("cl.siege.sally", "Sally this turn"), enabled = planning(S),
		on_click = function()
			M.command(S, "sally_city", { province = tostring(p.id), on = p.sally and "0" or "1" },
				p.sally and F("cl.siege.msg_stay", "%s: the garrison stays behind the walls", fmt.province(p)) or F("cl.siege.msg_sally", "%s: the garrison goes out when you end the turn", fmt.province(p)))
		end })
	return y - 46
end

local function plunder(S, p)
	local ok = M.command(S, "sack_city", { province = tostring(p.id) }, F("cl.sack.msg", "%s is plundered: +%d gold", fmt.province(p), p.sack_gold))
	if ok then print("SMOKE:SACK " .. tostring(p.key)) end
	return ok
end

local function province_panel(S, cv, P)
	local p = province(cv, S.sel_prov)
	if not p then return end
	local me = cv.player_country
	local owner = country_by_id(cv, p.owner)
	local top = CARD_TOP - 24
	if not p.unknown then kit.standard(P, { x = LEFT + 15, y = top - 13, w = 34, country = owner }) else kit.icon(P, LEFT + 15, top - 12, 30, "globe") end
	local title = kit.text({ parent = P, x = LEFT + 40, y = top, w = PW - 174, h = 30, font = "heading", scale = 0.76,
		text = p.unknown and T("cl.fog.title.unknown", "Unknown land") or fmt.place(p), color = theme.gold_soft })
	kit.fit_text(title, PW - 174, 0.76, 0.42)
	local can_turn = #province_ring(S, p) > 1
	kit.arrow_button({ id = "province_prev", parent = P, x = PX + PW - 98, y = CARD_TOP - 26, w = 28, h = 28, left = true, enabled = can_turn,
		on_click = function() M.step_province(S, -1) end })
	kit.arrow_button({ id = "province_next", parent = P, x = PX + PW - 64, y = CARD_TOP - 26, w = 28, h = 28, enabled = can_turn,
		on_click = function() M.step_province(S, 1) end })
	local sub = p.unknown and T("cl.fog.no_news", "No news comes from here") or F("cl.prov.owner_line", "%s · %s · %s", fmt.country(owner), fmt.terrain(p.terrain), fmt.culture(p.culture))
	local subt = kit.text({ parent = P, x = LEFT + 40, y = top - 25, w = PW - 80, h = 18, text = sub, color = theme.ink_soft })
	kit.fit_text(subt, PW - 80, 1, 0.6)
	local y = province_details(S, cv, P, p, top - 54)
	local mine = p.owner == me and p.controller == me
	if mine then
		local can = planning(S)
		y = sally_block(S, cv, P, p, y)
		kit.button({ id = "city", parent = P, x = BX1, y = y, w = HALF, h = 36, icon = scenario_info(S, cv).realm and "capital" or "farm",
			text = scenario_info(S, cv).realm and T("cl.btn.city", "City") or T("cl.btn.build", "Build"), enabled = can or scenario_info(S, cv).realm ~= nil,
			on_click = function() M.open_build(S, p.id) end })
		kit.button({ id = "recruit", parent = P, x = BX2, y = y, w = HALF, h = 36, icon = "recruits", text = T("cl.btn.recruit", "Recruit"), enabled = can,
			on_click = function() M.open_recruit(S, p.id) end })
		y = y - 46
	elseif owner and owner.id ~= me then
		local can = planning(S)
		y = storm_block(S, cv, P, p, y)
		if p.controller == me then y = sally_block(S, cv, P, p, y) end
		if (p.sack_gold or 0) > 0 then
			kit.button({ id = "sack", parent = P, x = PX + PW / 2, y = y, w = PW - 36, h = 36, icon = "gold", text = F("cl.sack.btn", "Plunder: +%d gold", p.sack_gold), enabled = can,
				on_click = function() M.open_spoils(S, p.id) end })
			y = y - 46
		end
		if p.controller == me and at_war(cv, me, p.owner) then
			-- occupied by us: end the war and keep it
			kit.button({ parent = P, x = BX1, y = y, w = HALF, h = 36, icon = "peace", style = "good", text = T("cl.btn.demand", "Demand it"), enabled = can,
				on_click = function()
					M.command(S, "propose_peace", { enemy = tostring(p.owner), terms = "cede", province = tostring(p.id) },
						F("cl.msg.demand", "Peace: %s is ours", fmt.province(p)))
				end })
		else
			kit.button({ parent = P, x = BX1, y = y, w = HALF, h = 36, icon = "claim", text = T("cl.btn.claim", "Claim"), enabled = can,
				on_click = function() M.command(S, "set_claim", { province = tostring(p.id) }, F("cl.msg.claim", "Claim on %s", fmt.province(p))) end })
		end
		kit.button({ parent = P, x = BX2, y = y, w = HALF, h = 36, icon = "diplomacy", text = T("cl.btn.diplomacy", "Diplomacy"),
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
			if y < 76 then  -- keep clear of the map modes
				kit.text({ parent = P, x = LEFT, y = y + 4, w = PW - 40, h = 16, text = F("cl.army.more", "... and %d more", #here - i + 1), color = theme.ink_soft })
				break
			end
			local c = country_by_id(cv, a.country)
			local label = string.format("%s · %s", fmt.army(a, a.id), F("cl.army.men", "%s men", fmt.int(army_men(a))))
			if a.country ~= me then label = fmt.country(c) .. " · " .. F("cl.army.men", "%s men", fmt.int(army_men(a))) end
			kit.button({ parent = P, x = PX + PW / 2, y = y, w = PW - 36, h = 32, text = label, style = "normal",
				on_click = function() M.select_army(S, a.id) end })
			kit.standard(P, { x = LEFT + 16, y = y, w = 18, country = c })
			y = y - 34
		end
	end
	return y + 10
end

local function army_panel(S, cv, P)
	local a = selected_army(S, cv)
	if not a or not a.alive then
		S.sel_army = nil
		return S.sel_prov and province_panel(S, cv, P)
	end
	local c = country_by_id(cv, a.country)
	local own = a.country == cv.player_country
	local top = CARD_TOP - 24
	kit.standard(P, { x = LEFT + 22, y = top - 20, w = 48, country = c })
	local title = kit.text({ parent = P, x = LEFT + 56, y = top, w = PW - 190, h = 30, font = "heading", scale = 0.76, text = fmt.army(a, a.id), color = theme.gold_soft })
	kit.fit_text(title, PW - 196, 0.76, 0.4)
	local can_turn = #army_ring(cv, a) > 1
	kit.arrow_button({ id = "army_prev", parent = P, x = PX + PW - 98, y = CARD_TOP - 26, w = 28, h = 28, left = true, enabled = can_turn,
		on_click = function() M.step_army(S, -1) end })
	kit.arrow_button({ id = "army_next", parent = P, x = PX + PW - 64, y = CARD_TOP - 26, w = 28, h = 28, enabled = can_turn,
		on_click = function() M.step_army(S, 1) end })
	kit.text({ parent = P, x = LEFT + 56, y = top - 23, w = PW - 90, h = 18, color = theme.ink_soft,
		text = string.format("%s · %s", fmt.country(c), fmt.province(province(cv, a.province))) })
	kit.icon(P, LEFT + 64, top - 45, 20, "recruits")
	kit.text({ parent = P, x = LEFT + 78, y = top - 45, w = 90, h = 18, text = fmt.int(army_men(a)), scale = 1.05 })
	kit.icon(P, LEFT + 150, top - 45, 20, "battle")
	kit.text({ parent = P, x = LEFT + 164, y = top - 45, w = 120, h = 18, text = F("cl.army.power", "strength %s", fmt.int(army_power(S, cv, a))) })
	tips.area({ parent = P, x = LEFT + 172, y = top - 45, w = 230, h = 24 }, function() return breakdown.strength(a, army_men(a), army_power(S, cv, a)) end)
	local y = top - 72
	-- the general, struck on a coin
	if #(c.houses or {}) > 0 then
		local general = army_ui.commander(c, a)
		local pol = scenario_info(S, cv).politics
		local war = general and army_ui.war_text(army_ui.person_war(pol, general)) or ""
		y = y - 22
		if general then
			kit.box({ parent = P, x = LEFT + 27, y = y, w = 58, h = 58, image = "coin_" .. ((general.id or 1) % 8 + 1) })
			local gt = kit.text({ parent = P, x = LEFT + 64, y = y + 11, w = PW - 104, h = 18, text = politics_ui.person_name(S, cv, c, general.house, general.name), scale = 1.05 })
			kit.fit_text(gt, PW - 104, 1.05, 0.6)
			kit.text({ parent = P, x = LEFT + 64, y = y - 10, w = PW - 104, h = 18, scale = 0.94, color = theme.ink_soft, text = (general.office == "ruler" and T("cl.army.ruler_leads", "The ruler himself") .. " · " or "") .. F("cl.army.command", "Command %d", general.skills[1]) })
			local tt = kit.text({ parent = P, x = LEFT, y = y - 38, w = PW - 36, h = 18, color = theme.gold_soft, text = army_ui.trait_names(general) })
			kit.fit_text(tt, PW - 36, 1, 0.55)
			if pol and pol.leaders then
				local wt = kit.text({ parent = P, x = LEFT, y = y - 48, w = PW - 36, h = 32, color = theme.ink_soft, text = war, wrap = true, scale = 0.84 })
				gui.set_pivot(wt, gui.PIVOT_NW)
				gui.set_position(wt, v3(LEFT, y - 48))
				y = y - 56
			end
			if own then
				kit.button({ parent = P, x = PX + PW - 34, y = general and y + (pol and pol.leaders and 56 or 0), w = 34, h = 30, text = "", icon = "influence", style = "dark",
					on_click = function() S.pol_person = general.id realm_ui.open(S, "people") end })
			end
		else
			kit.box({ parent = P, x = LEFT + 27, y = y, w = 58, h = 58, image = "coin_1", color = vmath.vector4(0.4, 0.4, 0.4, 0.6) })
			kit.text({ parent = P, x = LEFT + 64, y = y, w = PW - 104, h = 18, color = theme.ink_faint, text = T("cl.army.no_general", "Nobody leads this army") })
		end
		y = y - 44
	end
	kit.icon(P, LEFT + 9, y, 20, a.supplied and "supplied" or "famine")
	kit.text({ parent = P, x = LEFT + 24, y = y, w = PW - 60, h = 18,
		text = a.supplied and F("cl.army.supplied", "Supplied · baggage %s", fmt.milli(a.baggage_grain_milli)) or T("cl.army.hungry", "Out of supply!"),
		color = a.supplied and theme.ink or theme.red })
	y = y - 28
	local before = y
	if own then y = storm_block(S, cv, P, province(cv, a.province), y) end
	section(P, y, T("cl.sec.regiments", "Regiments"))
	y = y - 26
	local most = (own and #(c.houses or {}) > 0 and 8 or 10) - (before ~= y + 26 and 3 or 0)
	local ranks = {}  -- a regiment without men is only a name in the core
	for _, r in ipairs(a.regiments or {}) do if (r.men or 0) > 0 then ranks[#ranks + 1] = r end end
	local shown = #ranks > most and most - 1 or most
	for i, r in ipairs(ranks) do
		if i > shown then
			kit.text({ parent = P, x = LEFT, y = y, w = PW - 40, h = 16, text = F("cl.army.more", "... and %d more", #ranks - shown), color = theme.ink_soft })
			y = y - 23
			break
		end
		kit.icon(P, LEFT + 10, y, 22, fmt.unit_suffix(r.unit_key))
		local nt = kit.text({ parent = P, x = LEFT + 26, y = y, w = 120, h = 16, text = fmt.unit(r.unit_key), scale = 0.92 })
		kit.fit_text(nt, 114, 0.92, 0.6)
		kit.rank(P, LEFT + 156, y, r.experience or 0, 0.62)
		bar(P, LEFT + 176, y, 62, r.men or 0, math.max(1, r.max_men or 100), theme.lighten(theme.country_color(c), 0.15))
		kit.text({ parent = P, x = PX + PW - 18, y = y, w = 60, h = 16, text = string.format("%d/%d", r.men or 0, r.max_men or 0), pivot = gui.PIVOT_E, scale = 0.86 })
		y = y - 23
	end
	if own then
		y = y - 4
		section(P, y, T("cl.sec.order", "Order"))
		y = y - 24
		local has = (a.has_order and a.path and #a.path > 0) == true
		local route = S.routes[a.id]
		local order
		if has or route then
			local names = {}
			for _, id in ipairs(route and route.path or a.path) do names[#names + 1] = fmt.province(province(cv, id)) end
			order = F("cl.army.order_march", "March: %s", table.concat(names, " → "))
			if route then
				local seasons = route_time(S, cv, a, route.path)
				order = order .. " · " .. F("cl.march.seasons", "seasons: %d", seasons)
			end
		else
			order = fmt.by_hand("cl.army.no_order", "No orders. Right-click a province to march there.")
		end
		local ot = kit.text({ parent = P, x = LEFT, y = y, w = PW - 36, h = 40, text = order, wrap = true, scale = 0.96 })
		gui.set_pivot(ot, gui.PIVOT_NW)
		gui.set_position(ot, v3(LEFT, y + 9))
		y = y - 52
		local can = planning(S)
		kit.button({ parent = P, x = BX1, y = y, w = HALF, h = 34, icon = "siege",
			text = a.siege and T("cl.btn.siege_on", "Siege: yes") or T("cl.btn.siege_off", "Siege: no"), enabled = (can and has) == true,
			style = a.siege and "active" or "normal",
			on_click = function() M.set_order(S, a, a.path, not a.siege) end })
		kit.button({ parent = P, x = BX2, y = y, w = HALF, h = 34, icon = "cross", text = T("cl.btn.cancel_order", "Cancel order"),
			enabled = (can and (has or route ~= nil)) == true, on_click = function()
				S.routes[a.id] = nil
				M.set_order(S, a, {}, a.siege)
			end })
		y = y - 40
		kit.button({ id = "disband", parent = P, x = BX1, y = y, w = HALF, h = 32, icon = "recruits", text = T("cl.btn.disband", "Disband"),
			enabled = can and disband_ui.at_home(cv, a), on_click = function() disband_ui.open(S, a.id) end })
		kit.button({ parent = P, x = BX2, y = y, w = HALF, h = 32, text = T("cl.btn.to_city", "To the city"), style = "dark",
			on_click = function()
				S.sel_army = nil
				S.sel_prov = a.province
				M.refresh(S)
			end })
		return y - 14
	end
	kit.button({ parent = P, x = PX + PW / 2, y = y, w = PW - 36, h = 32, text = T("cl.btn.to_province", "Open the province"), style = "dark",
		on_click = function()
			S.sel_army = nil
			S.sel_prov = a.province
			M.refresh(S)
		end })
	return y - 14
end

-- Question before a march that means fighting: who meets whom and what to expect.
local function march_popover(S, cv, P)
	local a = selected_army(S, cv)
	local mr = S.march
	if not mr or not a or not planning(S) then
		S.march = nil
		return
	end
	local target = province(cv, mr.target)
	local own, foe = clash(S, cv, a, mr.target)
	local g = kit.group(P, 0, 0)
	S.march_node = g
	M.place_march(S)
	kit.panel(g, 0, 0, 316, 152)
	local tt = kit.text({ parent = g, x = -140, y = 54, w = 250, h = 24, font = "heading", scale = 0.6, color = theme.gold_soft,
		text = F("cl.march.title", "March to %s", fmt.province(target)) })
	kit.fit_text(tt, 244, 0.6, 0.4)
	kit.button({ parent = g, x = 136, y = 54, w = 30, h = 30, text = "×", style = "dark", scale = 1.2, on_click = function() M.cancel_march(S) end })
	local hostile = hostile_to(cv, cv.player_country, mr.target)
	local seasons, cost = route_time(S, cv, a, mr.path)
	kit.standard(g, { x = -120, y = 13, w = 30, country = player(cv) })
	kit.text({ parent = g, x = -98, y = 13, w = 90, h = 22, font = "label", scale = 1.05, text = fmt.int(own.men) })
	local fc = foe.country or target.controller
	kit.standard(g, { x = 120, y = 13, w = 30, country = country_by_id(cv, fc) })
	kit.text({ parent = g, x = 98, y = 13, w = 90, h = 22, font = "label", scale = 1.05, pivot = gui.PIVOT_E, text = target.fogged and "?" or foe.men > 0 and fmt.int(foe.men) or "—" })
	kit.icon(g, 0, 13, 28, target.fogged and "march" or foe.men > 0 and "battle" or (hostile and "siege" or "march"))
	local line, col
	if target.fogged then
		line, col = T("cl.fog.unknown", "Enemy strength unknown"), theme.gold_soft
	elseif not hostile and foe.men == 0 then
		line = F("cl.tip.cost", "Movement %d · seasons: %d", cost, seasons)
		col = theme.gold_soft
		if not supply_area(cv, cv.player_country)[mr.target] then line, col = line .. " · " .. T("cl.tip.no_supply", "Beyond our supply"), theme.red_dark end
	elseif foe.men > 0 then
		local text, tone = odds(own.power, foe.power)
		line, col = T("cl.march.battle", "Battle expected") .. " · " .. text, tone
	else
		line = (target.max_resilience or 0) > 0 and F("cl.march.siege", "Siege: defence %d", target.resilience or 0) or T("cl.march.open", "Nobody defends the city")
		col = theme.gold_soft
	end
	if seasons > 1 and (target.fogged or hostile or foe.men > 0) then line = line .. " · " .. F("cl.march.seasons", "seasons: %d", seasons) end
	local lt = kit.text({ parent = g, x = 0, y = -18, w = 290, h = 18, pivot = gui.PIVOT_CENTER, text = line, color = col })
	kit.fit_text(lt, 290, 1, 0.6)
	local touch = kit.view.touch
	kit.button({ id = "march", parent = g, x = touch and -62 or 0, y = -50, w = touch and 172 or 200, h = 34, icon = "march", text = T("cl.march.confirm", "Confirm march"), style = "primary",
		on_click = function() M.confirm_march(S) end })
	if touch then
		-- the finger's Shift: the next tap continues the route from here
		kit.button({ parent = g, x = 88, y = -50, w = 120, h = 34, text = T("cl.march.further", "And further"), style = "normal", on_click = function()
			S.way = mr.path
			S.march = nil
			M.refresh(S)
			M.toast(S, T("cl.msg.next_point", "Tap the next point of the route"))
		end })
	end
end

-- The question stands beside its province; on a phone at the bottom, clear of the fingers and the card.
function M.place_march(S)
	local g, mr = S.march_node, S.march
	if not g or not mr then return end
	local v = kit.view
	local card = S.card_rect and S.card_rect[3] or v.x0
	local x, y, s = 0, 0, 1
	if v.touch then
		s = v.k
		x, y = (card + v.x1 - 300 * s) / 2, v.y0 + 86 * s
		if v.tall then x, y = 640, v.y0 + 206 * s end  -- above the buttons of the lower edge
	else
		local cx, cy = center_of(S, mr.target)
		x, y = map_to_plane(S, cx, cy)
		x = math.max(card + 170, math.min(v.x1 - 170, x))
		y = y + 128 > S.top_y - 50 and y - 130 or y + 128
		y = math.max(v.y0 + 190, y)
	end
	gui.set_position(g, v3(x, y))
	gui.set_scale(g, vmath.vector3(s, s, 1))
	S.march_rect = { x - 160 * s, y - 78 * s, x + 160 * s, y + 78 * s }
end

-- The folded card: a name, the numbers that matter every turn and the main orders.
local function small_panel(S, cv, P)
	local a = S.sel_army and selected_army(S, cv)
	local p = not a and province(cv, S.sel_prov) or nil
	if not a and not p then return nil end
	local me, can = cv.player_country, planning(S)
	local top = CARD_TOP - 24
	local c = country_by_id(cv, a and a.country or p.owner)
	if c then kit.standard(P, { x = LEFT + 12, y = top - 8, w = 28, country = c }) else kit.icon(P, LEFT + 12, top - 8, 26, "globe") end
	local title = kit.text({ parent = P, x = LEFT + 34, y = top, w = PW - 130, h = 28, font = "heading", scale = 0.66, color = theme.gold_soft,
		text = a and fmt.army(a, a.id) or p.unknown and T("cl.fog.title.unknown", "Unknown land") or fmt.province(p) })
	kit.fit_text(title, PW - 134, 0.66, 0.4)
	local y = top - 26
	local line
	if a then
		line = F("cl.army.men", "%s men", fmt.int(army_men(a))) .. " · " .. F("cl.army.power", "strength %s", fmt.int(army_power(S, cv, a)))
	elseif p.unknown or p.fogged then
		line = T("cl.fog.no_news", "No news comes from here")
	else
		line = F("cl.card.city", "Loyalty %d · people %s", p.loyalty or 0, fmt.int(p.population or 0))
	end
	kit.fit_text(kit.text({ parent = P, x = LEFT + 34, y = y, w = PW - 60, h = 18, color = theme.ink_soft, text = line }), PW - 64, 1, 0.6)
	y = y - 34
	if a and a.country == me then
		local has = (a.has_order and a.path and #a.path > 0) == true
		local path = S.routes[a.id] and S.routes[a.id].path or a.path
		local order = (has or S.routes[a.id]) and F("cl.army.order_march", "March: %s", fmt.province(province(cv, path[#path]))) or T("cl.card.no_order", "No order yet")
		kit.fit_text(kit.text({ parent = P, x = LEFT, y = y, w = PW - 90, h = 18, text = order }), has and PW - 170 or PW - 40, 1, 0.6)
		if has or S.routes[a.id] then
			kit.button({ parent = P, x = PX + PW - 78, y = y, w = 124, h = 28, text = T("cl.btn.cancel", "Cancel"), icon = "cross", enabled = can == true, on_click = function()
				S.routes[a.id] = nil
				M.set_order(S, a, {}, a.siege)
			end })
		end
		return y - 14
	elseif p and p.owner == me and p.controller == me then
		kit.button({ id = "city", parent = P, x = BX1, y = y, w = HALF, h = 32, icon = "capital", text = T("cl.btn.city", "City"), on_click = function() M.open_build(S, p.id) end })
		kit.button({ id = "recruit", parent = P, x = BX2, y = y, w = HALF, h = 32, icon = "recruits", text = T("cl.btn.recruit", "Recruit"), enabled = can == true, on_click = function() M.open_recruit(S, p.id) end })
		return y - 16
	end
	return y + 18
end

local function refresh_panel(S, cv)
	kit.delete(S.panel_dyn_group)
	S.panel_dyn_group = kit.group(S.panel_dyn, 0, 0)
	local P = S.panel_dyn_group
	S.card_rect, S.march_rect, S.march_node = nil, nil, nil
	local v = kit.view
	if S.sel_army or S.sel_prov then
		local C = kit.group(P, 0, 0)
		local fit = kit.card(C, PX + PW / 2, PW)
		local small = S.app.settings.small_card == true and not M.in_lesson(S)
		local bottom = small and small_panel(S, cv, C) or not small and (S.sel_army and army_panel(S, cv, C) or province_panel(S, cv, C))
		bottom = (bottom or CARD_TOP - 60) - 12
		fit(CARD_TOP, bottom)
		if not M.in_lesson(S) then  -- the lessons point at places on the whole card
			local fold = kit.arrow_button({ id = "fold_card", parent = C, x = PX + PW / 2, y = bottom + 1, w = 64, h = 18, on_click = function()
				S.app.settings.small_card = not small
				S.app:store_settings()
				M.refresh(S)
			end })
			gui.set_rotation(fold.arrow_node, vmath.vector3(0, 0, small and -90 or 90))
			bottom = bottom - 8
		end
		kit.button({ id = "close_card", parent = C, x = PX + PW - 28, y = CARD_TOP - 26, w = 32, h = 32, text = "×", style = "dark", scale = 1.3, on_click = function() close_card(S) end })
		-- as big as the height of the screen allows
		local s = math.min(v.k, (S.top_y - 18 - v.y0) / (CARD_TOP - bottom))
		local place = kit.anchor(C, PX, CARD_TOP, v.x0 + PX, S.top_y - 12, s)
		S.card_rect = place(PX, bottom, PX + PW, CARD_TOP)
		S.slack = S.card_rect[3] - v.x0
		-- another card slides in; the same one is only redrawn
		local key = S.sel_army and "a" .. S.sel_army or "p" .. S.sel_prov
		if key ~= S.card_key and not S.no_slide then
			local at = gui.get_position(C)
			gui.set_position(C, v3(at.x - 26, at.y))
			gui.animate(C, "position", at, gui.EASING_OUTQUAD, 0.18)
			gui.set_color(C, vmath.vector4(1, 1, 1, 0.2))
			gui.animate(C, "color.w", 1, gui.EASING_OUTQUAD, 0.16)
		end
		S.card_key = key
	else
		S.card_key = nil
	end
	-- a phone has no room for both the card and the map modes
	local modes = S.has_realm and (v.tall or not (v.touch and S.card_rect))
	gui.set_enabled(S.g_modes, modes)
	S.solid.modes = modes and S.modes_rect or nil
	if S.march then march_popover(S, cv, P) end
	-- orders summary + end-season button
	local n = #(cv.pending_orders or {})
	local marches, armies = 0, 0
	for _, a in ipairs(cv.armies or {}) do
		if a.alive and a.country == cv.player_country then
			armies = armies + 1
			if a.has_order and a.path and #a.path > 0 then marches = marches + 1 end
		end
	end
	gui.set_text(S.orders_text, F("cl.orders.summary", "Marches: %d of %d · orders: %d", marches, armies, n))
	kit.fit_text(S.orders_text, 188, 0.95, 0.6)
	local finished = cv.finished or S.view.phase == "finished"
	kit.set_button(S.end_btn, {
		text = finished and T("cl.btn.campaign_over", "Campaign over") or T("cl.btn.end_season", "End season"),
		enabled = planning(S) or finished,
		style = finished and "dark" or "primary",
	})
end

-- Tooltip near the cursor: who holds the province and which armies stand there; with an army
-- selected, what the right button would do. Over an army: its composition and the balance of forces.
local function refresh_tip(S, cv)
	kit.delete(S.tip)
	S.tip = nil
	if kit.modal_open() or S.march or not S.mouse_x then return end
	if kit.view.touch and not S.peek then return end
	local sel = S.sel_army and selected_army(S, cv)
	if sel and sel.country ~= cv.player_country then sel = nil end
	local lines = {}
	local function add(text, color) lines[#lines + 1] = { text, color or theme.cream } end
	local token
	for _, a in ipairs(cv.armies or {}) do
		if a.id == S.hover_army and a.alive then token = a end
	end
	if token and token.country ~= cv.player_country then
		local c = country_by_id(cv, token.country)
		add(fmt.army(token, token.id) .. " · " .. fmt.country(c), theme.gold_soft)
		add(F("cl.tip.strength", "%s men, strength %s", fmt.int(army_men(token)), fmt.int(army_power(S, cv, token))))
		local kinds, order = {}, {}
		for _, r in ipairs(token.regiments or {}) do
			if not kinds[r.unit_key] then order[#order + 1] = r.unit_key end
			kinds[r.unit_key] = (kinds[r.unit_key] or 0) + 1
		end
		for i, k in ipairs(order) do
			if i <= 4 then add(string.format("%d × %s", kinds[k], fmt.unit(k)), theme.ink_soft) end
		end
		if sel then
			local text, tone = odds(army_power(S, cv, sel), army_power(S, cv, token))
			add(text, tone)
		end
		if not at_war(cv, cv.player_country, token.country) then add(T("cl.tip.no_war", "We are not at war"), theme.ink_soft) end
	else
		local p = S.hover_prov and province(cv, S.hover_prov)
		if not p then return end
		if p.unknown then
			add(T("cl.fog.title.unknown", "Unknown land"), theme.gold_soft)
			add(T("cl.fog.no_news", "No news comes from here"), theme.ink_soft)
		else
			add(fmt.province(p) .. " · " .. fmt.country(country_by_id(cv, p.controller)), theme.gold_soft)
		end
		if p.stale then add(F("cl.fog.stale_tip", "As of turn %d", p.stale), theme.ink_soft)
		elseif p.fogged and not p.unknown then add(T("cl.fog.unknown", "Enemy strength unknown"), theme.ink_soft) end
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
			if i <= 3 then add(F("cl.tip.army", "%s: %s men", fmt.country(country_by_id(cv, id)), fmt.int(men[id]))) end
		end
		if sel and S.reach and sel.province ~= p.id then
			local path = plan_route(S, cv, sel, p.id, S.shift)
			if not path then
				add(no_way(cv, p.id), theme.red_dark)
			else
				local seasons, cost = route_time(S, cv, sel, path)
				add(F("cl.tip.cost", "Movement %d · seasons: %d", cost, seasons), theme.ink_soft)
				if not supply_area(cv, cv.player_country)[p.id] then add(T("cl.tip.no_supply", "Beyond our supply"), theme.red_dark) end
				if kit.view.touch then  -- a long press only tells
				elseif p.fogged then
					add(T("cl.tip.march", "Right click: march here"), theme.gold_soft)
				elseif enemy then
					add(T("cl.tip.fight", "Right click: march and fight"), theme.red_dark)
				elseif hostile_to(cv, cv.player_country, p.id) then
					add(T("cl.tip.siege", "Right click: march and besiege"), theme.gold)
				else
					add(T("cl.tip.march", "Right click: march here"), theme.good)
				end
			end
		end
	end
	local g = kit.group(S.toast_root, 0, 0)
	S.tip = g
	local h = #lines * 19 + 18
	local bg = kit.box({ parent = g, x = 0, y = 0, w = 10, h = h, image = "panel_dark", slice = 18 })
	local w = 0
	for i, ln in ipairs(lines) do
		local t = kit.text({ parent = g, x = 0, y = h / 2 - 18 - (i - 1) * 19, w = 360, h = 18, text = ln[1], color = ln[2], pivot = gui.PIVOT_CENTER })
		w = math.max(w, kit.text_width(t))
	end
	w = w + 36
	gui.set_size(bg, v3(w, h))
	local v = kit.view
	local s = v.k
	w, h = w * s, h * s
	local up = v.touch and 60 or 24  -- a finger covers more than a cursor
	local x = math.max(v.x0 + w / 2 + 4, math.min(v.x1 - 4 - w / 2, S.mouse_x))
	local y = S.mouse_y + h / 2 + up
	if y + h / 2 > S.top_y - 8 then y = S.mouse_y - h / 2 - up - 4 end
	gui.set_position(g, v3(x, y))
	gui.set_scale(g, vmath.vector3(s, s, 1))
end

-- Progress towards the scenario's victory conditions, for the line above "End season".
local function goal_progress(S, cv)
	local vic = scenario_info(S, cv).victory
	if cv.played_on then vic = { mode = "glory" } end
	local me = cv.player_country
	if vic.mode == "glory" then
		local mine = player(cv)
		local place, total = 1, 0
		for _, c in ipairs(cv.countries or {}) do
			if not c.eliminated and not c.minor then
				total = total + 1
				if mine and (c.glory or 0) > (mine.glory or 0) then place = place + 1 end
			end
		end
		if cv.played_on then return F("cl.goal.line_on", "Playing on — you are %d of %d in glory", place, total) end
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
	local cv = S.map_cv
	if not cv or S.batch then return end
	if S.sel_army and not selected_army(S, cv) then S.sel_army, S.march, S.way = nil, nil, nil end
	if S.hover_army and cv.hidden_armies[S.hover_army] then S.hover_army = nil end
	update_reach(S, cv)
	local me = player(cv)
	local warning
	for i, h in ipairs(me and me.houses or {}) do
		if (h.plot or 0) > 0 then warning = F("cl.warn.plot", "The house %s is plotting!", politics_ui.house_name(S, cv, me, i - 1)) end
	end
	kit.set_button(S.goal_btn, { text = warning or goal_progress(S, cv), style = warning and "primary" or "dark" })
	S.goal_warning = warning ~= nil
	refresh_top(S, cv)
	war_ui.chips(S, cv)
	refresh_map(S, cv)
	refresh_paths(S, cv)
	refresh_tokens(S, cv)
	refresh_panel(S, cv)
	duties.refresh(S, cv)
	refresh_tip(S, cv)
	if S.tip_zone and not kit.view.touch then
		M.hide_tip(S)
		M.tip_at(S, S.mouse_x or 0, S.mouse_y or 0)
	end
end

-- The explanation of the number under (x, y); returns true when there is one.
function M.tip_at(S, x, y)
	S.mouse_x, S.mouse_y = x, y
	local zone = not kit.over_guide(x, y) and kit.tip_at(x, y) or nil
	if zone ~= S.tip_zone then
		M.hide_tip(S)
		S.tip_zone = zone
		if zone then S.tip_note = tips.draw(S.tip_root, zone, x, y) end
	end
	return zone ~= nil
end

function M.hide_tip(S)
	kit.delete(S.tip_note)
	S.tip_note, S.tip_zone = nil, nil
end

-- ---------------------------------------------------------------------- commands

function M.toast(S, text, bad)
	kit.delete(S.toast_node)
	if not text or text == "" then return end
	local v = kit.view
	-- at the bottom; on a phone the question about a march stands there, so under the top bar
	local g = kit.group(S.toast_root, (v.x0 + v.x1) / 2 + (v.tall and 0 or 60), v.touch and S.top_y - 64 * v.k or v.y0 + 34)
	gui.set_scale(g, vmath.vector3(v.k, v.k, 1))
	local bg = kit.box({ parent = g, x = 0, y = 0, w = 600, h = 40, image = "panel_dark", slice = 18 })
	local t = kit.text({ parent = g, x = 0, y = 1, w = 580, h = 30, text = text, pivot = gui.PIVOT_CENTER, scale = 1.05,
		color = bad and theme.red_dark or theme.cream })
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

function M.set_order(S, a, path, siege, text)
	local payload = { army = tostring(a.id), siege = siege and "1" or "0", priority = "0" }
	if path and #path > 0 then payload.path = table.concat(path, ",") end
	if path and #path > 0 then
		text = text or F("cl.msg.march", "Ordered: march to %s", fmt.province(province(cv_of(S), path[#path])))
	else
		text = T("cl.msg.order_cancelled", "Order cancelled")
	end
	return M.command(S, "set_order", payload, text)
end

function M.select_army(S, army_id)
	if army_id and S.map_cv.hidden_armies[army_id] then return end
	S.sel_army = army_id
	S.march, S.way = nil, nil
	M.refresh(S)
	local a = army_id and selected_army(S, S.map_cv)
	if a then M.show_land(S, a.province, true) end
end

-- A province with the lands around it, clear of the card: what the next order is about.
function M.show_land(S, pid, around)
	local L = S.layout
	if not L or not L.provinces[pid] then return end
	local x, y = center_of(S, pid)
	local w, h = 0, 0
	for _, nb in ipairs(around and province(S.map_cv, pid) and province(S.map_cv, pid).neighbors or {}) do
		local nx, ny = center_of(S, nb)
		local dx, dy = math.abs(nx - x), math.abs(ny - y)
		if dx < 260 and dy < 260 then w, h = math.max(w, dx), math.max(h, dy) end  -- not the far shore of a sea
	end
	M.show_point(S, x, y, { w, h })
end

function M.select_province(S, pid)
	S.sel_army, S.sel_prov, S.march, S.way = nil, pid, nil, nil
	M.refresh(S)
	M.show_land(S, pid)
end

-- Arrow on the card of a province: the next / previous city of the same realm.
function M.step_province(S, by)
	local cv = cv_of(S)
	local p = S.map_cv and S.sel_prov and province(S.map_cv, S.sel_prov)
	if not cv or not p then return end
	local id = ring_step(province_ring(S, p), p.id, by)
	if not id or id == p.id then return end
	S.sel_army, S.sel_prov, S.march, S.way = nil, id, nil, nil
	M.refresh(S)
	M.show_land(S, id)
end

-- Arrow on the card of an army: the next / previous army of the same side.
function M.step_army(S, by)
	local cv = S.map_cv
	local a = cv and S.sel_army and selected_army(S, cv)
	if not a or not a.alive then return end
	local id = ring_step(army_ring(cv, a), a.id, by)
	if id and id ~= a.id then
		S.sel_prov = nil
		M.select_army(S, id)
	end
end

-- Left / right keys: turn the page of the open city window or of the card.
function M.arrow_key(S, by)
	if kit.modal_open() then
		return S.window == "city" and realm_ui.turn_city(S, by) or S.window == "recruit" and army_ui.turn_city(S, by) or false
	end
	if S.sel_army then
		M.step_army(S, by)
		return true
	elseif S.sel_prov then
		M.step_province(S, by)
		return true
	end
	return false
end

-- The view a campaign opens with: everything, or on a phone and on a map larger than the screen our capital from close by.
function M.home(S)
	local cv = cv_of(S)
	S.layout_touch = kit.view.touch
	local large = S.map_w > theme.MAP_W
	M.move_camera(S, S.map_w / 2, S.map_h / 2, large and 0 or 1)
	local me = cv and player(cv)
	if not (kit.view.touch or large) or not me then return end
	local pid = me.capital or me.original_capital
	if pid and S.layout and S.layout.provinces[pid] then
		local x, y = center_of(S, pid)
		M.move_camera(S, x, y, S.cam.z * (large and 1.75 or 1.45))
	end
end

-- The longest beginning of a route the core accepts as this season's order, or nil and its reason.
local function season_leg(S, a, path)
	local err
	for n = math.min(#path, 4), 1, -1 do
		local leg = {}
		for i = 1, n do leg[i] = path[i] end
		local ok, e = preview_ok(S, "set_order", { army = tostring(a.id), path = table.concat(leg, ","), siege = a.siege ~= false and "1" or "0", priority = "0" })
		if ok then return leg end
		err = e
	end
	return nil, err
end

-- Orders the march along `path`; what does not fit into this season is kept and continued later.
function M.march(S, a, path)
	local cv = cv_of(S)
	local leg, err = season_leg(S, a, path)
	if not leg then
		M.toast(S, fmt.error_text(err), true)
		return false
	end
	local seasons = route_time(S, cv, a, path)
	local text
	if #leg < #path then
		S.routes[a.id] = { path = path, fight = hostile_to(cv, cv.player_country, path[#path]) }
		text = F("cl.msg.long_march", "Ordered: march to %s, seasons: %d", fmt.province(province(cv, path[#path])), seasons)
	else
		S.routes[a.id] = nil
	end
	return M.set_order(S, a, leg, a.siege ~= false, text)
end

-- At the start of a season gives the next leg of every long march.
function M.continue_routes(S)
	local cv = cv_of(S)
	if not cv or not planning(S) or next(S.routes) == nil then return end
	local note
	local kept = {}
	for _, a in ipairs(cv.armies or {}) do
		local r = S.routes[a.id]
		if r and a.alive and a.country == cv.player_country then
			-- where the army stands on its way; still at the start when the road was blocked
			local at = 0
			for i, id in ipairs(r.path) do
				if id == a.province then at = i end
			end
			local rest = {}
			for i = at + 1, #r.path do rest[#rest + 1] = r.path[i] end
			local first = province(cv, a.province)
			local joined = false
			for _, nb in ipairs(first and first.neighbors or {}) do joined = joined or nb == rest[1] end
			local blocked = #rest > 0 and not joined
			for _, id in ipairs(rest) do
				if hostile_to(cv, cv.player_country, id) and not r.fight then blocked = true end
			end
			if blocked then
				note = F("cl.msg.march_stopped", "The march to %s was broken off", fmt.province(province(cv, r.path[#r.path])))
			elseif #rest > 0 then
				local leg, err = season_leg(S, a, rest)
				if leg then
					print(string.format("SMOKE:ROUTE_LEG army=%d steps=%d of %d", a.id, #leg, #rest))
					S.gateway:submit("set_order", { army = tostring(a.id), path = table.concat(leg, ","), siege = a.siege ~= false and "1" or "0", priority = "0" })
					if #leg < #rest then kept[a.id] = { path = rest, fight = r.fight } end
				elseif string.find(tostring(err), "mountain_pass_closed", 1, true) then
					kept[a.id] = { path = rest, fight = r.fight }  -- waits for the spring
				else
					note = fmt.error_text(err)
				end
			end
		end
	end
	S.routes = kept
	M.sync(S)
	if note then M.toast(S, note, true) end
end

function M.cancel_march(S)
	S.march, S.way = nil, nil
	M.refresh(S)
end

function M.confirm_march(S)
	local mr = S.march
	local a = mr and selected_army(S, cv_of(S))
	S.march, S.way = nil, nil
	-- with fingers the next tap on a province would be a new order, so the army is let go
	if a and M.march(S, a, mr.path) and kit.view.touch then S.sel_army = nil end
	M.refresh(S)
end

-- Right button: sends the selected army; with Shift the province becomes one more waypoint.
function M.route_click(S, x, y)
	local cv = cv_of(S)
	if not cv or M.over_ui(S, x, y) then return false end
	local pid = M.province_at(S, x, y)
	return pid ~= nil and M.send(S, pid)
end

function M.send(S, pid)
	local cv = cv_of(S)
	local a = S.sel_army and selected_army(S, cv)
	if not a or a.country ~= cv.player_country then
		M.toast(S, T("cl.msg.pick_army", "Select one of your armies first"), true)
		return true
	end
	if not planning(S) then
		M.toast(S, T("cl.msg.not_planning", "Orders are given during planning"), true)
		return true
	end
	S.march = nil
	local path = plan_route(S, cv, a, pid, S.shift)
	if not path then
		if pid ~= a.province then M.toast(S, no_way(cv, pid), true) end
		M.refresh(S)
		return true
	end
	-- a finger is less exact than a mouse, so every march asks first
	if kit.view.touch or province(S.map_cv, pid).fogged or hostile_to(cv, cv.player_country, pid) then
		S.march = { path = path, target = pid }
		M.refresh(S)
	else
		M.march(S, a, path)
	end
	return true
end

-- Tab: the next own army that has nothing to do this season.
function M.next_army(S)
	local cv = cv_of(S)
	if not cv then return end
	local first, after
	for _, a in ipairs(cv.armies or {}) do
		if a.alive and a.country == cv.player_country and not (a.has_order and #(a.path or {}) > 0) and a.id ~= S.sel_army then
			first = first or a
			if not after and S.sel_army and a.id > S.sel_army then after = a end
		end
	end
	local a = after or first
	if a then
		M.select_army(S, a.id)
	else
		M.toast(S, T("cl.msg.all_ordered", "Every army has its orders"))
	end
end

-- Esc: closes the question, then the card. Returns false when there was nothing to close.
function M.escape(S)
	if S.march then
		M.cancel_march(S)
	elseif S.sel_army or S.sel_prov then
		close_card(S)
	else
		return false
	end
	return true
end

-- True over the bars, cards and buttons that cover the map.
function M.over_ui(S, x, y)
	local function inside(r) return r and x >= r[1] and x <= r[3] and y >= r[2] and y <= r[4] end
	for _, r in ipairs(S.solid) do
		if inside(r) then return true end
	end
	return inside(S.solid.modes) or inside(S.solid.duties) or inside(S.card_rect) or inside(S.march_rect) or false
end

-- The army under (x, y); the second result tells whether it was hit exactly or only nearly (finger).
local function token_at(S, x, y)
	for i = #(S.token_nodes or {}), 1, -1 do
		local t = S.token_nodes[i]
		if kit.pick(t.node, x, y) then return t.army, true end
	end
	if not kit.view.touch then return nil end
	local best, dist
	for _, t in ipairs(S.token_nodes or {}) do
		local tx, ty = kit.rect(t.node)
		local d = (tx - x) * (tx - x) + (ty - y) * (ty - y)
		if d < 30 * 30 and (not dist or d < dist) then best, dist = t.army, d end
	end
	return best, false
end

-- Left button on the map (screen coordinates): selects an army or a province.
function M.map_click(S, x, y)
	local cv = cv_of(S)
	if not cv then return false end
	if M.over_ui(S, x, y) then return true end
	local army, exact = token_at(S, x, y)
	local pid = M.province_at(S, x, y)
	local sel = kit.view.touch and S.sel_army and planning(S) and selected_army(S, cv)
	if sel and sel.country == cv.player_country then
		-- one of ours is selected: a tap on another own army selects it, anywhere else is a destination
		local own = army and exact and army.country == cv.player_country
		local target = army and not own and exact and army.province or pid
		if not own and target and (target ~= sel.province or S.way) then return M.send(S, target) end
	end
	S.march, S.way = nil, nil
	if army then
		S.sel_army = S.sel_army ~= army.id and army.id or nil
		S.sel_prov = nil
		if not S.sel_army and kit.view.touch then S.sel_prov = army.province end  -- the second tap opens the province
	else
		S.sel_army = nil
		S.sel_prov = pid
	end
	M.refresh(S)
	local at = S.sel_army and army.province or S.sel_prov
	if at then M.show_land(S, at, S.sel_army ~= nil) end
	return true
end

-- Long press: what the tooltip of a mouse tells, until the next touch.
function M.peek_at(S, x, y)
	if M.over_ui(S, x, y) then return false end
	S.peek = true
	M.map_hover(S, x, y, true)
	return S.hover_prov ~= nil
end

function M.end_peek(S)
	if not S.peek then return end
	S.peek = nil
	S.hover_prov, S.hover_army = nil, nil
	local cv = S.map_cv
	if cv then
		refresh_map(S, cv)
		refresh_tip(S, cv)
	end
end

-- Province under a point of the screen.
function M.province_at(S, x, y)
	if not S.layout then return nil end
	x, y = plane_to_map(S, x, y)
	if x < theme.MAP_X or x > theme.MAP_X + S.map_w or y < theme.MAP_Y or y > theme.MAP_Y + S.map_h then return nil end
	local pick = S.layout.pick
	return theme.map_cell(pick, math.floor((x - theme.MAP_X) / pick.cell) + 1, math.floor((theme.MAP_Y + S.map_h - y) / pick.cell) + 1)
end

function M.map_hover(S, x, y, finger)
	if kit.view.touch and not finger then return end
	local free = not kit.modal_open() and not M.over_ui(S, x, y)
	local army = free and token_at(S, x, y) or nil
	local pid = free and (M.province_at(S, x, y) or (army and army.province)) or nil
	S.mouse_x, S.mouse_y = x, y
	local id = army and army.id
	if pid ~= S.hover_prov or id ~= S.hover_army then
		local moved = pid ~= S.hover_prov
		S.hover_prov, S.hover_army = pid, id
		local cv = S.map_cv
		if cv then
			if moved then
				refresh_map(S, cv)
				if S.reach then refresh_paths(S, cv) end
			end
			refresh_tip(S, cv)
		end
	end
end

function M.set_shift(S, down)
	if S.shift == down then return end
	S.shift = down
	local cv = S.map_cv
	if cv and S.reach and not S.march then
		refresh_paths(S, cv)
		refresh_tip(S, cv)
	end
end

-- ---------------------------------------------------------------------- modals

function M.close_modals(S)
	living.drop(S)
	M.hide_tip(S)
	pages.close(S.leaf)
	S.leaf = nil
	kit.delete(S.closing)  -- a window that has not faded yet makes room for the next one
	S.closing = S.modal_node
	S.modal_node, S.modal_win, S.window = nil, nil, nil
	S.modal_enter, S.modal_escape = nil, nil
	kit.clear_modals()
	local root = S.closing
	if not root then return end
	kit.detach(root)
	gui.animate(root, "color.w", 0, gui.EASING_OUTQUAD, 0.14, 0, function()
		if S.closing == root then
			S.closing = nil
			gui.delete_node(root)
		end
	end)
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

-- Opens a centred modal window; returns the window group and its content origin. For a phone held upright
-- o = { pages = strips of a wide window, see ui/pages.lua, top = height for the tabs above it }.
local function modal(S, w, h, title, icon, quiet, o)
	o = o or {}
	if not quiet then S.leaf_page = o.page end
	M.close_modals(S)
	local follows = S.closing ~= nil  -- one window gives way to another: the shade stays
	kit.delete(S.closing)
	S.closing = nil
	local root = kit.group(S.modal_root, 0, 0)
	S.modal_node = root
	local shade = kit.box({ parent = root, x = 640, y = 360, w = 4000, h = 4000, image = "white", color = theme.overlay })
	if not quiet and not follows then kit.fade_in(shade, 0.2) end  -- quiet: the same window is only redrawn
	local win = kit.group(root, 0, 0)
	S.leaf = pages.open({ root = root, group = "modal", win = win, w = w, h = h, pages = o.pages, page = S.leaf_page, top = o.top, tabs = o.top and kit.view.tall and kit.group(root, 0, 0) or nil,
		close_text = T("cl.btn.close", "Close"), on_close = function() M.close_modals(S) end, on_turn = function(n) S.leaf_page = n end })
	local scale = S.leaf.scale
	S.modal_win, S.modal_size = win, { w, h }
	kit.panel(win, 0, 0, w, h)
	if icon then kit.icon(win, -w / 2 + 40, h / 2 - 36, 40, icon) end
	local title_w = o.title_w or (w - 100)
	local tt = kit.text({ parent = win, x = icon and (-w / 2 + 68) or (-w / 2 + 28), y = h / 2 - 36, w = title_w, h = 34, font = "heading",
		scale = 0.95, text = title })
	kit.fit_text(tt, o.title_w or (w - 110), 0.95, 0.5)
	if not quiet then
		kit.pop_in(win, 0.22, scale)
		kit.fade_in(win, 0.16)
	end
	kit.push_modal("modal")
	return win, tt
end

-- Moves the open window to its place after the adviser came or left, or the screen was turned.
function M.place_window(S, slide)
	if S.leaf then pages.place(S.leaf, slide) end
end

-- An illustration in the manner of vase painting, across a window under its title.
local function vase(win, y, name, w)
	w = w or 612
	kit.box({ parent = win, x = 0, y = y, w = w + 6, h = w * 156 / 612 + 6, image = "white", color = theme.rgb(24, 14, 8) })
	return kit.box({ parent = win, x = 0, y = y, w = w, h = w * 156 / 612, image = "vase_" .. name, texture = "vases" })
end

local helpers = {
	modal = modal, preview_ok = preview_ok, planning = planning, cv_of = cv_of, country_by_id = country_by_id, player = player, province = province,
	scenario_info = scenario_info, campaign = M, close = function(S) M.close_modals(S) end,
	at_war = at_war, allied = allied, relation = relation, trade_with = trade_with, truce_with = truce_with,
	army_men = army_men, army_power = army_power, odds = odds,
	center_of = center_of, to_screen = to_screen, ui_scale = ui_scale, recolor = refresh_map, vase = vase,
}
living.init(helpers)
realm_ui.init(helpers)
diplomacy_ui.init(helpers)
army_ui.init(helpers, realm_ui)
war_ui.init(helpers)
disband_ui.init(helpers)
duties.init(helpers, realm_ui, politics_ui, army_ui)
politics_ui.army = army_ui

local function modal_button(win, x, y, w, text, style, on_click, icon, enabled, id)
	return kit.button({ id = id, parent = win, x = x, y = y, w = w, h = 44, text = text, style = style or "normal", icon = icon,
		on_click = on_click, group = "modal", scale = 1.1, enabled = enabled })
end

-- Season report: what the turn has brought, what happened to us and next to us. News from afar wait behind
-- a button; a line that has a place leads to it.
function M.open_report(S, before, quiet)
	local cv = cv_of(S)
	if not cv then return end
	local after = M.snapshot(cv)
	local me = player(cv)
	local news = chronicle.season_news(cv, {
		house = function(i) return politics_ui.house_name(S, cv, me, i) end,
		person = function(h, n) return politics_ui.person_name(S, cv, me, h, n) end,
		stranger = function(c, h, n) return politics_ui.person_name(S, cv, c, h, n) end,
		law = laws_ui.title, news = fog.news(S.map_cv), goods = realm_ui.goods_of(cv, me),
	})
	local function done()
		M.close_modals(S)
		M.after_report(S)
	end
	-- a quiet turn needs no window
	if #news.us == 0 and #news.near == 0 and not M.in_lesson(S) and not quiet then
		local gold = before and (after.gold - before.gold) / 1000 or 0
		M.after_report(S)
		if not kit.modal_open() then M.toast(S, F("cl.report.quiet_turn", "A quiet turn: %s gold", fmt.signed(gold))) end
		print("SMOKE:REPORT quiet")
		return
	end
	local rows = {}
	local function part(title, list)
		if #list == 0 then return end
		rows[#rows + 1] = { title = title }
		for _, ln in ipairs(list) do rows[#rows + 1] = ln end
	end
	part(T("cl.report.us", "With us"), news.us)
	part(T("cl.report.near", "Next to us"), news.near)
	if S.report_far then part(T("cl.report.far", "Far away"), news.far) end
	local most = 15
	local pages_n = math.max(1, math.ceil(#rows / most))
	S.report_page = math.min(S.report_page or 1, pages_n)
	if not quiet then S.report_page = 1 end
	local shown = math.min(most, #rows)
	local H = math.max(330, 236 + shown * 25)
	local win = modal(S, 680, H, (cv.year or 0) < 0 and fmt.date(cv) .. ", " .. F("cl.top.turn_on", "turn %d", cv.season) or (cv.year or 0) > 0 and F("cl.report.title_year", "%s %d BC, turn %d", fmt.season(cv.season_name), cv.year, cv.season)
		or F("cl.report.title", "%s, season %d", fmt.season(cv.season_name), cv.season), "hourglass", quiet)
	S.window = "report"
	local x0 = -312
	local y = H / 2 - 92
	if before then
		local dp = after.provinces - before.provinces
		local deltas = {
			{ "gold", (after.gold - before.gold) / 1000 }, { "grain", (after.grain - before.grain) / 1000 }, { "recruits", after.recruits - before.recruits },
			{ "glory", after.glory - before.glory }, dp ~= 0 and { "city", dp } or nil,
		}
		for i, d in ipairs(deltas) do
			local x = x0 + 14 + (i - 1) * 128
			kit.icon(win, x, y, 28, d[1])
			kit.text({ parent = win, x = x + 20, y = y, w = 100, h = 22, text = fmt.signed(d[2]), scale = 1.2,
				color = d[2] > 0 and theme.green or (d[2] < 0 and theme.red or theme.ink_soft) })
		end
	end
	y = y - 34
	if #rows == 0 then kit.text({ parent = win, x = x0, y = y, w = 580, h = 20, text = T("cl.report.quiet", "A quiet season."), color = theme.ink_soft }) end
	for i = (S.report_page - 1) * most + 1, math.min(#rows, S.report_page * most) do
		local ln = rows[i]
		if ln.title then
			kit.text({ parent = win, x = x0, y = y, w = 600, h = 16, text = fmt.upper(ln.title), color = theme.ink_faint, scale = 0.85 })
			kit.box({ parent = win, x = 0, y = y - 11, w = 624, h = 1, image = "white", color = theme.rule })
		else
			if ln.at then  -- a click leads to the place
				kit.button({ id = "news", parent = win, x = 0, y = y, w = 632, h = 24, text = "", group = "modal", style = "ghost", on_click = function()
					M.close_modals(S)
					M.after_report(S)
					M.show_land(S, ln.at)
				end })
				kit.box({ parent = win, x = 306, y = y, w = 12, h = 12, image = "arrow", color = theme.with_alpha(theme.gold_soft, 0.6) })
			end
			kit.icon(win, x0 + 10, y, 21, ln.icon)
			local col = ln.tone == "good" and theme.good or (ln.tone == "bad" and theme.red_dark or theme.ink)
			local t = kit.text({ parent = win, x = x0 + 28, y = y, w = 584, h = 20, text = ln.text, color = col })
			kit.fit_text(t, 580, 1, 0.62)
		end
		y = y - 25
	end
	local by = -H / 2 + 42
	modal_button(win, 0, by, 220, T("cl.btn.continue", "Continue"), "primary", done, nil, nil, "continue")
	if #news.far > 0 then
		local b = modal_button(win, 226, by, 184, S.report_far and T("cl.report.hide_far", "Hide the far news") or F("cl.report.show_far", "From afar: %d", #news.far), "dark", function()
			S.report_far = not S.report_far
			M.open_report(S, before, true)
		end, nil, nil, "far_news")
		kit.fit_text(b.label, 168, 0.95, 0.6)
	end
	if pages_n > 1 then
		for _, side in ipairs({ -1, 1 }) do
			kit.arrow_button({ parent = win, x = -286 + (side > 0 and 84 or 0), y = by, w = 34, h = 34, left = side < 0, group = "modal", enabled = S.report_page + side >= 1 and S.report_page + side <= pages_n, on_click = function()
				S.report_page = S.report_page + side
				M.open_report(S, before, true)
			end })
		end
		kit.text({ parent = win, x = -244, y = by, w = 50, h = 18, pivot = gui.PIVOT_CENTER, color = theme.ink_soft, text = S.report_page .. "/" .. pages_n })
	end
	S.modal_enter, S.modal_escape = done, done
	print(string.format("SMOKE:REPORT us=%d near=%d far=%d", #news.us, #news.near, #news.far))
end

-- What it takes to win this scenario; opens at the start of a new campaign and from the goal line.
function M.open_goal(S, full)
	local cv = cv_of(S)
	if not cv then return end
	local vic = scenario_info(S, cv).victory
	local rows = {}
	local detailed = false
	if vic.mode == "glory" then
		local n = 0
		for _, c in ipairs(cv.countries or {}) do if not c.minor then n = n + 1 end end
		rows[1] = { "glory", F("cl.goal.glory", "Have the most glory when season %d ends.", cv.seasons_total) }
		detailed = vic.glory and vic.glory.great_work and not cv.played_on
		if detailed and not full then rows[2] = { "battle", T("cl.goal.short", "Glory comes from victories, captured cities, great buildings and flourishing towns.") }
		else rows[2] = { "hourglass", (vic.glory and vic.glory.great_work) and F("cl.goal.scoring_realm", "%d %d %d %d %d", vic.glory.trades_max or 3, vic.glory.stable or 2, vic.glory.flourishing_from or 100, vic.glory.flourishing_max or 0, vic.glory.great_work) or T("cl.goal.scoring", "Every 4th season brings glory: 2 for each regional capital you hold, 1 for each trade agreement (up to 3), 2 if you hold at least 3 provinces with average loyalty 70 or more.") } end
		local g = (full or not detailed) and vic.glory or nil
		if g then
			rows[3] = { "battle", F("cl.goal.deeds", "Deeds bring glory at once: %d for a victory, %d for a captured city, %d for a capital, and %d or %d more when peace makes them yours.",
				g.battle or 0, g.city or 0, g.capital or 0, g.annexed_city or 0, g.annexed_capital or 0) }
		end
		if g and (g.conquest or 0) > 0 then
			rows[#rows + 1] = { "fort", F("cl.goal.conquest", "Every 4th turn: %d more for each city above those you started with (up to %d).", g.conquest, g.conquest_max or 0)
				.. ((g.great_works_max or 0) > 0 and " " .. F("cl.goal.works", "Buildings of level III bring glory while you have no more than %d of them.", g.great_works_max) or "") }
		end
		local need, turns = fmt.early_win(vic.glory, n)
		rows[#rows + 1] = { "capital", F("cl.goal.early", "Or win early: hold %d of the %d regional capitals for %d turns in a row.", need, n, turns) }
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
	if cv.played_on then  -- the result is known, the rest is the player's own business
		local winner = country_by_id(cv, cv.winner_country)
		rows = { { "glory", F("cl.goal.result", "The campaign is over, the winner is %s. There is no turn limit any more: the game goes on for as long as your state stands.", winner and fmt.country(winner) or "-") } }
	end
	if #(player(cv).ambitions or {}) > 0 then
		rows[#rows + 1] = { "influence", T("cl.goal.ambitions", "Grand ambitions give the most glory. See them, the houses and their demands in Realm → Houses.") }
	end
	if not cv.played_on then rows[#rows + 1] = { "march", fmt.by_hand("cl.goal.first_step", "First step: select one of your standards (left click), then right-click a highlighted province to march there.") } end
	local h = 150 + #rows * 72
	local win = modal(S, 600, h, T("cl.goal.title", "Your goal"), "glory", full ~= nil)
	S.window = "goal"
	-- every row takes as many lines as its text needs; what is left is shared between the rows
	local used, room = 0, h - 172
	for _, r in ipairs(rows) do
		r.text = kit.text({ parent = win, x = -230, y = 0, w = 490, h = 90, text = r[2], wrap = true, scale = 1.05 })
		gui.set_pivot(r.text, gui.PIVOT_NW)
		r.h = kit.text_height(r.text, 490)
		used = used + r.h
	end
	local gap = math.max(6, math.min(30, (room - used) / math.max(1, #rows - 1)))
	local y = h / 2 - 84
	for _, r in ipairs(rows) do
		gui.set_position(r.text, v3(-230, y))
		kit.icon(win, -258, y - 16, 32, r[1])
		y = y - r.h - gap
	end
	local function done()
		M.close_modals(S)
		M.check_event(S)
	end
	modal_button(win, detailed and 118 or 0, -h / 2 + 42, detailed and 230 or 260, T("cl.btn.continue", "Continue"), "primary", done)
	if detailed then
		modal_button(win, -136, -h / 2 + 42, 230, full and T("cl.goal.less", "In short") or T("cl.goal.more", "How glory is counted"), "dark", function() M.open_goal(S, not full) end)
	end
	S.modal_enter, S.modal_escape = done, done
end

function M.after_report(S)
	local cv = cv_of(S)
	if cv and (cv.finished or S.view.phase == "finished") then
		M.open_game_over(S)
	elseif not M.open_spoils(S) then
		M.check_event(S)
	end
end

-- A city has just been taken: plunder it or leave it alone. Without an id: the first one not asked about yet.
function M.open_spoils(S, id)
	local cv = cv_of(S)
	if not cv or not planning(S) then return false end
	S.asked = S.asked and S.asked.season == cv.season and S.asked or { season = cv.season }
	local p
	for _, q in ipairs(cv.provinces or {}) do
		if (q.sack_gold or 0) > 0 and (id == q.id or not id and not S.asked[q.id]) then p = q break end
	end
	if not p then return false end
	S.asked[p.id] = true
	local win = modal(S, 640, 400, F("cl.sack.title", "%s is taken", fmt.province(p)), "siege")
	S.window = "spoils"
	kit.text({ parent = win, x = -270, y = 96, w = 540, h = 60, wrap = true, text = T("cl.sack.ask", "The soldiers wait for your word: is the city theirs?"), color = theme.ink })
	local rules = scenario_info(S, cv).assault or {}
	local rows = {
		{ "gold", F("cl.sack.gold", "+%d gold at once, experience for the army", p.sack_gold), theme.good },
		{ "farm", F("cl.sack.city", "The city: people -%d%%, prosperity -%d, loyalty -%d", rules.sack_people or 15, rules.sack_prosperity or 30, rules.sack_loyalty or 20), theme.red_dark },
		{ "embassy", T("cl.sack.world", "Its people will hate us, and the neighbours will fear us and draw together"), theme.red_dark },
	}
	for i, r in ipairs(rows) do
		kit.icon(win, -258, 30 - i * 32 + 24, 24, r[1])
		local t = kit.text({ parent = win, x = -236, y = 30 - i * 32 + 24, w = 500, h = 20, text = r[2], color = r[3] })
		kit.fit_text(t, 500, 1, 0.65)
	end
	local function go_on()
		M.close_modals(S)
		if not id then M.after_report(S) end
	end
	modal_button(win, -145, -148, 270, T("cl.sack.yes", "Plunder"), "dark", function()
		plunder(S, p)
		go_on()
	end, "gold", nil, "sack_yes")
	modal_button(win, 145, -148, 270, T("cl.sack.no", "Spare the city"), "primary", go_on, "peace", nil, "sack_no")
	S.modal_enter, S.modal_escape = go_on, go_on
	print("SMOKE:SPOILS " .. tostring(p.key))
	return true
end

function M.check_event(S)
	local cv = cv_of(S)
	if not cv or not cv.event or not cv.event.pending or not planning(S) then return end
	if politics_ui.open_event(S, cv) then
		S.window = "event"
		return
	end
	local ev = cv.event
	local title = l10n.text(ev.title_key or "", ev.event_key or "?")
	if title == "" then title = tostring(ev.event_key) end
	local win = modal(S, 560, 380, title, "influence")
	S.window = "event"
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
		b.id = "pick"
		local note = it.ok and (it.note or "") or fmt.error_text(it.err)
		local nt = kit.text({ parent = win, x = 210, y = y, w = 90, h = 40, text = note, pivot = gui.PIVOT_W, scale = 0.8,
			color = it.ok and theme.ink_soft or theme.red_dark, wrap = true })
		kit.fit_text(nt, 92, 0.8, 0.55)
		y = y - 56
	end
	modal_button(win, 0, -h / 2 + 40, 220, T("cl.btn.close", "Close"), "dark", function() M.close_modals(S) end, nil, nil, "close")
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
	S.window = "build"
end

function M.open_recruit(S, pid)
	local cv = cv_of(S)
	local p = province(cv, pid)
	if #(p.troops or {}) > 0 then return army_ui.open_recruit(S, pid) end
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
	S.window = "recruit"
end

function M.open_diplomacy(S, focus_id) diplomacy_ui.open(S, focus_id) end

function M.open_game_over(S)
	local cv = cv_of(S)
	local winner = country_by_id(cv, cv.winner_country)
	local won = cv.winner_country == cv.player_country
	-- same order as the core: glory, then regional capitals held, then treasury, then id
	local prov = {}
	for _, p in ipairs(cv.provinces or {}) do prov[p.id] = p end
	local caps = {}
	for _, c in ipairs(cv.countries or {}) do
		local p = not c.minor and prov[c.original_capital]
		if p and p.owner == p.controller then caps[p.owner] = (caps[p.owner] or 0) + 1 end
	end
	local others = {}
	for _, c in ipairs(cv.countries or {}) do if not c.minor then others[#others + 1] = c end end
	table.sort(others, function(a, b)
		if (a.eliminated or false) ~= (b.eliminated or false) then return not a.eliminated end
		if (a.glory or 0) ~= (b.glory or 0) then return (a.glory or 0) > (b.glory or 0) end
		if (caps[a.id] or 0) ~= (caps[b.id] or 0) then return (caps[a.id] or 0) > (caps[b.id] or 0) end
		if (a.gold_milli or 0) ~= (b.gold_milli or 0) then return (a.gold_milli or 0) > (b.gold_milli or 0) end
		return a.id < b.id
	end)
	local h = 370 + #others * 30
	local win = modal(S, 600, h, won and T("cl.end.victory", "Victory!") or T("cl.end.defeat", "Defeat"), won and "glory" or "cross")
	S.window = "over"
	vase(win, h / 2 - 136, won and "victory" or "defeat", 552)
	kit.text({ parent = win, x = -250, y = h / 2 - 232, w = 500, h = 22,
		text = F("cl.end.summary", "Winner: %s (%s)", winner and fmt.country(winner) or "-", fmt.reason(cv.end_reason)) })
	local y = h / 2 - 266
	for i, c in ipairs(others) do
		kit.standard(win, { x = -230, y = y, w = 20, country = c })
		kit.text({ parent = win, x = -212, y = y, w = 260, h = 20, text = string.format("%d. %s%s", i, fmt.country(c), c.eliminated and (" — " .. T("cl.diplo.eliminated", "eliminated")) or "") })
		kit.icon(win, 62, y, 20, "glory")
		kit.text({ parent = win, x = 76, y = y, w = 40, h = 20, text = tostring(c.glory or 0) })
		kit.icon(win, 128, y, 20, "capital")
		kit.text({ parent = win, x = 142, y = y, w = 30, h = 20, text = tostring(caps[c.id] or 0) })
		kit.icon(win, 184, y, 20, "gold")
		kit.text({ parent = win, x = 198, y = y, w = 60, h = 20, text = fmt.int(math.floor((c.gold_milli or 0) / 1000)) })
		y = y - 30
	end
	local me = player(cv)
	local on = me and not me.eliminated  -- a state that still stands may be played on
	local w, x = on and 178 or 220, on and 190 or 125
	modal_button(win, -x, -h / 2 + 40, w, T("cl.btn.to_menu", "Main menu"), "normal", function()
		M.close_modals(S)
		S.app:open_menu()
	end)
	modal_button(win, on and 0 or x, -h / 2 + 40, w, T("cl.btn.play_again", "Play again"), on and "normal" or "primary", function()
		M.close_modals(S)
		S.app:new_campaign(S.scenario, me and me.key, S.difficulty, S.characters)
	end)
	if on then
		modal_button(win, x, -h / 2 + 40, w, T("cl.btn.play_on", "Play on"), "primary", function()
			M.close_modals(S)
			if M.command(S, "play_on", {}, T("cl.msg.played_on", "There is no turn limit any more")) then
				S.app:autosave()
				M.check_event(S)
			end
		end, nil, nil, "play_on")
	end
end

-- ---------------------------------------------------------------------- season flow

-- Plays on the map what has changed since the last look at it, then calls `done`.
function M.show_turn(S, done, battle_at)
	local cv = S.map_cv
	local from = S.turn_from
	S.turn_from = living.look(cv)
	S.replay = from and not S.batch and S.app.settings.replay ~= false and living.plan(S, cv, from, battle_at, not battle_at and S.fought or nil) or nil
	M.refresh(S)
	if S.replay then
		print("SMOKE:REPLAY captured=" .. #S.replay.captured .. " battles=" .. #S.replay.battles)
		living.begin(S, cv, done)
	else
		done()
	end
end

-- Who meets whom: side leads and strengths from the first battle frame.
local function battle_info(S, cv)
	local reg = {}
	for _, a in ipairs(cv.armies or {}) do
		for _, r in ipairs(a.regiments or {}) do reg[r.id] = a end
	end
	local city = (cv.battle_city or 0) > 0 and province(cv, cv.battle_city)
	for _, r in ipairs(city and city.garrison or {}) do reg[r.id] = { country = city.controller, province = city.id } end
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
				local sides = battle_info(S, cv_of(S))
				S.fought = sides[1].army and sides[1].army.province
				M.show_turn(S, function() M.open_battle_prompt(S) end, S.fought)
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
	M.continue_routes(S)
	S.app:autosave()
	if S.batch then return end
	M.show_turn(S, function()
		if show_report then M.open_report(S, before) else M.after_report(S) end
	end)
	S.turn_from, S.fought = nil, nil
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
	S.turn_from = living.look(S.map_cv)
	if not M.command(S, "commit_orders", {}) then return end
	S.sel_army, S.sel_prov, S.march, S.way = nil, nil, nil, nil
	S.auto_season = false
	local r = M.resolve(S, false)
	if r == true then M.season_done(S, true) end
end

-- Continues the season after a player battle was fought (or auto-resolved).
function M.continue_after_battle(S)
	M.sync(S)
	local r = M.resolve(S, S.auto_season == true)
	if r == true then M.season_done(S, true) elseif not r then M.refresh(S) end
end

function M.open_battle_prompt(S)
	local cv = cv_of(S)
	local walls = cv and (cv.battle_city or 0) > 0 and province(cv, cv.battle_city)
	print(string.format("SMOKE:BATTLE_PROMPT season=%d city=%s", cv and cv.season or 0, walls and walls.key or "-"))
	local sides = battle_info(S, cv)
	local function side_name(sd)
		local c = sd.army and country_by_id(cv, sd.army.country)
		return c and fmt.country(c) or "?"
	end
	local where = sides[1].army and province(cv, sides[1].army.province)
	local storm = (cv.battle_city or 0) > 0
	local sally = storm and cv.battle_sally == true
	local title = where and (sally and F("cl.siege.at_sally", "Sally: %s", fmt.province(where)) or storm and F("cl.siege.at", "Assault: %s", fmt.province(where)) or F("cl.battle.at", "Battle at %s", fmt.province(where))) or T("cl.battle.title", "Battle!")
	local win = modal(S, 640, 450, title, storm and "siege" or "battle")
	S.window = "battle_prompt"
	vase(win, 82, "battle", 584)
	for side = 0, 1 do
		local sd = sides[side]
		local c = sd.army and country_by_id(cv, sd.army.country)
		local y = -18 - side * 40
		kit.standard(win, { x = -262, y = y, w = 24, country = c })
		kit.text({ parent = win, x = -242, y = y, w = 300, h = 22, scale = 1.15,
			text = string.format("%s · %s", side_name(sd), sally and (side == 0 and T("cl.siege.besiegers", "Besiegers") or T("cl.siege.garrison", "Garrison"))
				or side == 0 and T("cl.battle.attacker", "Attacker") or T("cl.battle.defender", "Defender")) })
		kit.text({ parent = win, x = 270, y = y, w = 160, h = 22, pivot = gui.PIVOT_E, scale = 1.15, text = F("cl.army.men", "%s men", fmt.int(sd.men)) })
	end
	kit.text({ parent = win, x = -270, y = -106, w = 540, h = 40, wrap = true, color = theme.ink_soft,
		text = sally and (sides[0].army and sides[0].army.country == cv.player_country and T("cl.siege.prompt_camp", "By night the garrison has come out to burn our engines, half of the camp is asleep. Command it yourself or let the generals decide?")
			or T("cl.siege.prompt_sally", "The gate opens by night. Burn the engines before the camp awakes. Command it yourself or let the generals decide?")) or storm and (sides[0].army and sides[0].army.country == cv.player_country and T("cl.siege.prompt_storm", "Whoever holds the square of the city wins. Command the assault yourself or let the generals decide?")
			or T("cl.siege.prompt_city", "The enemy storms the walls. Command the defence yourself or let the generals decide?")) or T("cl.battle.prompt", "Command the battle yourself or let the generals decide?") })
	local function command()
		M.close_modals(S)
		S.app:open_campaign_battle(cv)
	end
	modal_button(win, -190, -170, 170, T("cl.battle.command", "Command"), "primary", command, "battle", nil, "command")
	S.modal_enter, S.modal_escape = command, false  -- the season cannot go on without an answer
	modal_button(win, 0, -170, 170, T("cl.battle.auto", "Auto-resolve"), "normal", function()
		M.close_modals(S)
		if S.gateway:submit("auto_battle", {}) then
			M.sync(S)
			M.continue_after_battle(S)
		end
	end, "hourglass")
	modal_button(win, 190, -170, 170, T("cl.battle.auto_all", "Auto all season"), "dark", function()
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
	for _ = 1, 400 do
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

return M
