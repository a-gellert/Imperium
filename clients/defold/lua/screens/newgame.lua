-- screens/newgame.lua — "New game": the campaigns one after another (arrows, swipe, Left/Right) with a map
-- of the place, and for the shown one the power to lead, its goals and the difficulty.
-- Drawn by screens/menu.lua into its own group. The list itself is lua/campaigns.lua.

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")
local fmt = require("lua.ui.fmt")
local l10n = require("lua.l10n")
local mods = require("lua.mods")
local army = require("lua.screens.army")
local LIST = require("lua.campaigns")

local M = {}
local T, F = fmt.t, fmt.f

-- The frame everything is laid out in; a phone shows it enlarged.
local W, H, X0, Y0
local MAP_W, MAP_H = 640, 332  -- the map, whatever its own size, is drawn into this frame
local MX, MY      -- its lower left corner
local TY          -- lower edge of the text under the map
local RX, RY, RW  -- the column of choices
local TOP         -- its upper edge

-- Two columns, or on a phone held upright one under another with "Back" at the bottom.
local function arrange(tall)
	W, H = tall and 668 or 1272, tall and 1220 or 612
	X0, Y0 = 640 - W / 2, 360 - H / 2
	RX, RY, RW = tall and X0 + 6 or X0 + 674, tall and Y0 + 70 or Y0, tall and 656 or 594
	TOP = RY + 536
	TY = tall and TOP + 2 or Y0
	MX, MY = tall and X0 + 14 or X0 + 10, TY + 196
end

local data = {}  -- parsed scenarios and map layouts, by name

local function parsed(path)
	local ok, t = pcall(json.decode, sys.load_resource(path) or "{}")
	return ok and type(t) == "table" and t or {}
end

local stamp
local function scenario_of(entry)
	if stamp ~= mods.stamp then data, stamp = {}, mods.stamp end
	local name = entry.scenario
	if not data[name] then
		local ok, t = pcall(json.decode, mods.scenario(name) or "{}")
		t = ok and type(t) == "table" and t or {}
		local d = { countries = t.countries or {}, by_key = {}, owner = {}, name_key = {}, levels = t.difficulty_levels or {}, tempers = t.ai_character and t.ai_character.modes,
			realm = t.realm, victory = t.victory or {}, ambitions = t.politics and t.politics.ambitions or {} }
		local great = {}  -- small states are not for the player
		for _, c in ipairs(d.countries) do
			d.by_key[c.key] = c
			if not c.minor then great[#great + 1] = c end
		end
		d.countries = great
		for _, p in ipairs(t.provinces or {}) do
			d.owner[p.key], d.name_key[p.key] = p.owner, p.name_key
		end
		d.map = parsed("/data/maps/" .. name .. ".json")
		data[name] = d
	end
	return data[name]
end

function M.open(S)
	local learnt = S.app.settings.tutorial_done or require("lua.saves").any()
	S.new = S.new or { i = learnt and 2 or 1, country = {}, level = "", temper = "" }
end

local function entry_of(S) return LIST[S.new.i] end

-- Small states live on the map, but the core refuses them to the player.
local function playable(d, key) return d.by_key[key] ~= nil and not d.by_key[key].minor end

local function country_of(S)
	local e = entry_of(S)
	if e.player then return e.player end
	local d = scenario_of(e)
	local key = S.new.country[e.key]
	return playable(d, key) and key or d.victory.player_country
end

function M.step(S, by)
	S.new.i = (S.new.i - 1 + by) % #LIST + 1
	S.refresh()
end

function M.start(S)
	local e, app = entry_of(S), S.app
	if e.locked then return end
	if e.tutorial then return app:start_tutorial() end
	local level = S.new.level ~= "" and #scenario_of(e).levels > 0 and S.new.level or nil
	local temper = scenario_of(e).tempers and S.new.temper ~= "" and S.new.temper or nil
	app:new_campaign(e.scenario, e.start and country_of(S) or nil, level, temper)
end

-- ---------------------------------------------------------------------- the map

local function draw_map(S, G, e, d, chosen)
	kit.panel(G, MX + 320, MY + 166, 656, 348)
	local g = kit.group(G, MX, MY)
	local w, h = d.map and d.map.width or 1280, d.map and d.map.height or 664
	local up = w / 1280  -- signs keep their size on a larger map
	gui.set_scale(g, vmath.vector3(MAP_W / w, MAP_H / h, 1))
	local L, tex = d.map, "map_" .. e.scenario
	if not L or not L.provinces then return end
	local function put(m, color)
		return kit.box({ parent = g, x = m.x + m.w / 2, y = h - m.y - m.h / 2, w = m.w, h = m.h, image = m.image, texture = tex, color = color })
	end
	kit.box({ parent = g, x = w / 2, y = h / 2, w = w, h = h, image = e.scenario .. "_base", texture = tex })
	local key_of, center = {}, {}
	for _, p in ipairs(L.provinces) do
		key_of[p.id], center[p.key] = p.key, p.center
		local owner = d.owner[p.key]
		local col = theme.country_color(d.by_key[owner])
		if playable(d, owner) then
			put(p.mask, theme.with_alpha(owner == chosen and theme.lighten(col, 0.12) or theme.darken(col, 0.1), owner == chosen and 0.8 or 0.46))
		else
			put(p.mask, theme.rgb(44, 38, 32, 0.5))  -- nobody to choose here
		end
	end
	for _, b in ipairs(L.borders or {}) do
		if d.owner[key_of[b.a]] ~= d.owner[key_of[b.b]] then put(b, theme.rgb(58, 14, 10, 0.92)) end
	end
	for _, p in ipairs(L.provinces) do
		if d.owner[p.key] == chosen then put(p.outline, theme.gold_soft) end
	end
	-- the standards, then the names: from north to south, a name that would cover another goes lower
	local seats = {}
	for _, c in ipairs(d.countries) do
		local at = center[c.capital]
		if at then seats[#seats + 1] = { c = c, x = at[1], y = h - at[2], mine = c.key == chosen } end
	end
	table.sort(seats, function(a, b) return a.y > b.y end)
	local crowd = #seats > 10  -- small standards, and only the chosen power is named
	for _, s in ipairs(seats) do kit.standard(g, { x = s.x, y = s.y + 22, w = (s.mine and 74 or (crowd and 38 or 54)) * up, country = s.c }) end
	local placed = {}
	for _, s in ipairs(seats) do
		if s.mine or not crowd then
		local size = (s.mine and 2.2 or 1.8) * up
		local name = kit.text({ parent = g, x = s.x, y = 0, w = 400, h = 40, font = "label", scale = size, pivot = gui.PIVOT_CENTER,
			color = s.mine and theme.gold_soft or theme.rgb(255, 246, 222), outline = theme.rgb(28, 16, 8), text = fmt.country(s.c) })
		local half, y = kit.text_width(name) / 2 + 6, s.y - (s.mine and 46 or 32) * up
		for _, o in ipairs(placed) do
			if math.abs(o.x - s.x) < o.half + half and math.abs(o.y - y) < 36 then y = o.y - 36 end
		end
		gui.set_position(name, kit.v3(s.x, y))
		placed[#placed + 1] = { x = s.x, y = y, half = half }
		end
	end
end

-- A click on the map chooses the power that rules the place.
function M.click(S, x, y)
	local e = entry_of(S)
	local at = S.new.map_at
	if not at or not e.start or e.locked then return end
	local d = scenario_of(e)
	local pick = d.map and d.map.pick
	if not pick then return end
	local fx, fy = (x - at[1]) / at[3] / MAP_W, 1 - (y - at[2]) / at[3] / MAP_H
	if fx < 0 or fy < 0 or fx > 1 or fy > 1 then return end
	local id = theme.map_cell(pick, math.floor(fx * d.map.width / pick.cell) + 1, math.floor(fy * d.map.height / pick.cell) + 1)
	if not id then return end
	for _, p in ipairs(d.map.provinces) do
		local owner = p.id == id and d.owner[p.key]
		if owner then
			print("SMOKE:PICK " .. (playable(d, owner) and owner or "refused"))
			if playable(d, owner) then
				S.new.country[e.key] = owner
				S.refresh()
			end
		end
	end
end

-- ---------------------------------------------------------------------- the choices

local function goal_text(e, d)
	local v = d.victory
	if e.tutorial then return T("cl.camp.goal_learn", "Learn to march, besiege, build and negotiate.") end
	if v.mode == "glory" then
		local n = #d.countries
		local need, turns = fmt.early_win(v.glory, n)
		return F("cl.camp.goal_glory", "The most glory when turn %d ends, or earlier: hold %d of the %d capitals for %d turns in a row.", v.seasons or 0, need, n, turns)
	end
	local names = {}
	for _, k in ipairs(v.fortresses or {}) do names[#names + 1] = fmt.province({ key = k, name_key = d.name_key[k] }) end
	return F("cl.camp.goal_forts", "When turn %d ends, hold at least %d of these fortresses: %s. Do not lose Rome.", v.seasons or 0, v.fortresses_needed or 0, table.concat(names, ", "))
end

local function heading(G, y, text)
	kit.text({ parent = G, x = RX + 20, y = y, w = 540, h = 26, font = "heading", scale = 0.66, color = theme.gold_soft, text = text })
end

local function draw_powers(S, G, e, d, chosen, y)
	heading(G, y - 22, T("cl.pick.title", "Whom will you lead"))
	local list = d.countries
	if e.player then list = { d.by_key[e.player] } end
	local rows = #list > 10 and 2 or 1  -- many powers stand in two rows
	local per = math.ceil(#list / rows)
	local step = math.min(88, (RW - 40) / math.max(1, per))
	for i, c in ipairs(list) do
		local col, row = (i - 1) % per, math.floor((i - 1) / per)
		local b = kit.button({ id = "power_" .. c.key, parent = G, x = RX + 20 + step * (col + 0.5), y = rows == 1 and y - 78 or y - 59 - row * 39, w = step - (rows == 1 and 6 or 3), h = rows == 1 and 74 or 38, text = "",
			style = c.key == chosen and "active" or "dark", on_click = function()
				S.new.country[e.key] = c.key
				S.refresh()
			end })
		kit.standard(b.node, { x = 0, y = 0, w = rows == 1 and 46 or 25, country = c })
	end
	local c = d.by_key[chosen] or {}
	kit.text({ parent = G, x = RX + 20, y = y - 134, w = 340, h = 30, font = "heading", scale = 0.8, text = fmt.country(c) })
	local hard = e.start and e.start[chosen]
	if hard then
		kit.text({ parent = G, x = RX + RW - 20, y = y - 135, w = 260, h = 20, pivot = gui.PIVOT_E, scale = 0.95, text = T("cl.pick.start" .. hard, ""),
			color = hard == 1 and theme.good or (hard == 3 and theme.red_dark or theme.ink_soft) })
	end
	if c.government then
		local arms = army.draw_arms(G, RX + RW - 316, y - 158, d.realm, c, 100, nil)
		local gov = kit.text({ parent = G, x = RX + 20, y = y - 158, w = 550, h = 18, scale = 0.95, color = theme.ink_soft, text = T("pol.gov." .. c.government, "") })
		kit.fit_text(gov, arms and RW - 350 or 550, 0.95, 0.55)
	end
	local about = kit.text({ parent = G, x = RX + 20, y = y - (c.government and 171 or 150), w = 554, h = 60, wrap = true, scale = 1, text = T("cl.pick." .. chosen, "") })
	gui.set_pivot(about, gui.PIVOT_NW)
end

local function draw_goals(G, e, d, chosen, y)
	heading(G, y - 16, T("cl.camp.goals", "Goals"))
	kit.icon(G, RX + 32, y - 48, 26, "glory")
	local t = kit.text({ parent = G, x = RX + 52, y = y - 34, w = 522, h = 60, wrap = true, scale = 1, text = goal_text(e, d) })
	gui.set_pivot(t, gui.PIVOT_NW)
	if e.tutorial then return end
	local ay = y - 34 - math.max(30, kit.text_height(t, 522)) - 14
	for _, a in ipairs(d.ambitions) do
		if a.countries and a.countries[1] == chosen then
			kit.icon(G, RX + 32, ay, 18, "influence")
			local line = kit.text({ parent = G, x = RX + 52, y = ay, w = 522, h = 18, scale = 0.96, text = T("pol.amb." .. a.key, a.key), color = theme.ink_soft })
			kit.fit_text(line, 522, 0.96, 0.6)
			ay = ay - 21
		end
	end
end

local function draw_levels(S, G, d, y)
	local keys = { "" }
	for _, l in ipairs(d.levels) do table.insert(keys, l.key == "easy" and 1 or #keys + 1, l.key) end
	local w = (RW - 40) / #keys
	for i, key in ipairs(keys) do
		kit.button({ id = "level_" .. (key ~= "" and key or "normal"), parent = G, x = RX + 20 + w * (i - 0.5), y = y, w = w - 6, h = 38,
			text = T("cl.diff." .. (key ~= "" and key or "normal"), key), style = S.new.level == key and "active" or "dark", on_click = function()
				S.new.level = key
				S.refresh()
			end })
	end
	local t = kit.text({ parent = G, x = RX + RW / 2, y = y - 30, w = 554, h = 18, pivot = gui.PIVOT_CENTER, scale = 0.95, color = theme.ink_soft,
		text = T("cl.diff." .. (S.new.level ~= "" and S.new.level or "normal") .. ".text", "") })
	kit.fit_text(t, 554, 0.95, 0.6)
end

-- How the characters of the other powers are found: as history has them, by the ruler, or by lot.
local function draw_tempers(S, G)
	local w = 616 / 3
	for i, key in ipairs({ "history", "", "random" }) do
		local name = key ~= "" and key or "ruler"
		kit.button({ id = "temper_" .. name, parent = G, x = MX + 12 + w * (i - 0.5), y = TY + 54, w = w - 6, h = 36, text = T("cl.temper." .. name, name),
			style = S.new.temper == key and "active" or "dark", on_click = function()
				S.new.temper = key
				S.refresh()
			end })
	end
	local t = kit.text({ parent = G, x = MX + 320, y = TY + 23, w = 616, h = 18, pivot = gui.PIVOT_CENTER, scale = 0.95, color = theme.ink_soft,
		text = T("cl.temper." .. (S.new.temper ~= "" and S.new.temper or "ruler") .. ".text", "") })
	kit.fit_text(t, 616, 0.95, 0.6)
end

function M.draw(S, G)
	local v = kit.view
	local tall = v.tall
	arrange(tall)
	local e = entry_of(S)
	local d = scenario_of(e)
	local chosen = country_of(S)
	l10n.set_scope(e.scenario)
	local s = math.min(v.w / (W + 14), v.h / (H + 12), (v.touch or tall) and 1.35 or 1)
	local rect = kit.anchor(G, 640, 360, (v.x0 + v.x1) / 2, (v.y0 + v.y1) / 2, s)
	local r = rect(MX, MY, MX + 640, MY + 332)
	S.new.map_at = { r[1], r[2], s }

	-- the name between its arrows
	local hy, side_x = MY + 382, tall and 296 or 312
	kit.button({ id = "back", parent = G, x = X0 + (tall and 112 or 82), y = tall and Y0 + 34 or hy, w = tall and 210 or 150, h = tall and 58 or 52, style = "dark", text = T("cl.btn.back", "Back"), on_click = function() S.go("main") end })
	kit.panel(G, 640, hy, tall and 504 or 540, 62)
	kit.text({ parent = G, x = 640, y = hy + 11, w = 500, h = 32, font = "heading", scale = 0.95, pivot = gui.PIVOT_CENTER, color = theme.gold_soft, text = T("cl.camp." .. e.key, e.key) })
	kit.text({ parent = G, x = 640, y = hy - 16, w = 500, h = 18, scale = 0.95, pivot = gui.PIVOT_CENTER, color = theme.ink_soft, text = F("cl.camp." .. e.key .. ".when", "", d.victory.seasons or 0) })
	for _, side in ipairs({ -1, 1 }) do
		local b = kit.button({ id = side < 0 and "prev" or "next", parent = G, x = 640 + side * side_x, y = hy, w = 72, h = 58, text = "", on_click = function() M.step(S, side) end })
		local a = kit.box({ parent = b.node, x = 0, y = 0, w = 36, h = 36, image = "arrow", color = theme.gold_soft })
		if side < 0 then gui.set_rotation(a, vmath.vector3(0, 0, 180)) end
	end
	for i = 1, #LIST do
		kit.box({ parent = G, x = X0 + W - (tall and 40 or 20) - (#LIST - i) * 22, y = tall and Y0 + 34 or hy, w = 12, h = 12, image = "bar", slice = 6, color = i == S.new.i and theme.gold_soft or theme.track })
	end

	draw_map(S, G, e, d, chosen)
	kit.panel(G, MX + 320, TY + 92, 656, 172)
	local tempers = d.tempers and e.start
	local about = kit.text({ parent = G, x = MX + 12, y = TY + (tempers and 167 or 160), w = 616, h = 140, wrap = true, scale = tempers and 1.04 or 1.2, text = T("cl.camp." .. e.key .. ".text", "") })
	gui.set_pivot(about, gui.PIVOT_NW)
	if tempers then draw_tempers(S, G) end

	local middle = (TOP + RY) / 2
	kit.panel(G, RX + RW / 2, middle + 3, RW, TOP - RY - 6)
	if e.locked then
		kit.icon(G, RX + RW / 2, middle + 58, 72, "fort")
		kit.text({ parent = G, x = RX + RW / 2, y = middle - 2, w = 540, h = 30, pivot = gui.PIVOT_CENTER, scale = 1.2, text = T("cl.camp.locked", "This campaign is not open yet") })
		return
	end
	draw_powers(S, G, e, d, chosen, TOP)
	draw_goals(G, e, d, chosen, TOP - 236)
	if #d.levels > 0 and e.start then draw_levels(S, G, d, RY + 114) end
	kit.button({ id = "start", parent = G, x = RX + RW / 2, y = RY + 38, w = RW - 40, h = 50, style = "primary", scale = 1.25, icon = "glory",
		text = e.tutorial and T("cl.camp.start_tutorial", "Start the tutorial") or T("cl.camp.start", "Start a new game"),
		on_click = function() M.start(S) end })
end

return M
