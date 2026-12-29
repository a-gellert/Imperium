-- screens/battle.lua — tactical battle viewer: the battles of a campaign.
-- The core runs the battle (TacticsCore inside the session); this screen sends the plan and
-- phase commands, advances ticks in real time and draws the frame. A regiment is drawn as
-- separate soldiers around the position the core gives: the line bends and breaks up in contact,
-- the fallen stay on the field, a routed regiment runs away man by man. All of that is only a
-- picture: nothing here changes the battle.

local kit = require("lua.ui.kit")
local pages = require("lua.ui.pages")
local theme = require("lua.ui.theme")
local fmt = require("lua.ui.fmt")
local deploy = require("lua.screens.deploy")
local command = require("lua.screens.command")
local formation = require("lua.screens.formation")
local aftermath = require("lua.screens.aftermath")
local sprites = require("lua.battle_sprites")
local camera = require("lua.screens.camera")
local cards = require("lua.screens.cards")
local hand = require("lua.screens.hand")
local drill = require("lua.screens.drill")
local sounds = require("lua.sounds")
local siege = require("lua.screens.siege")
local lights = require("lua.screens.lights")

local M = {}

local T, F = fmt.t, fmt.f
local function v3(x, y) return vmath.vector3(x, y, 0) end

local FIELD_W_MM, FIELD_H_MM = 360000, 240000
local FW, FH = 880, 587
local FX0, FY0 = 8, 38
local PX_PER_MM = FW / FIELD_W_MM
-- side panel
local PX, PY, PW, PH = 896, 8, 376, 640
local LEFT = PX + 20

local FORMATION_EXTENT = {
	[0] = { hw = 20000, hd = 4000 },  -- line 40x8 m
	[1] = { hw = 8000, hd = 10000 },  -- column 16x20 m
	[2] = { hw = 18000, hd = 5000 },  -- phalanx 36x10 m
}
local WEAPON = {
	militia = "spear", spearmen = "spear", swordsmen = "sword", heavy_infantry = "sword", slingers = "bow", archers = "bow",
	light_cavalry = "horse", shock_cavalry = "horse",
	light_infantry = "spear", pikemen = "pike", javelineers = "javelin", horse_archers = "horsebow", war_elephants = "elephant", chariots = "chariot",
	war_dogs = "dog", bodyguard = "guard", engineers = "sword", ballista = "ballista", hastati = "sword", principes = "sword", triarii = "spear",
	velites = "javelin", samnite_warriors = "sword", mountain_infantry = "spear", hoplites = "spear", peltasts = "javelin", gaesatae = "sword",
	noble_cavalry = "horse", cretan_archers = "bow", balearic_slingers = "bow", numidian_cavalry = "horsebow", iberian_swordsmen = "sword",
	scythian_archers = "horsebow", camel_archers = "horsebow", persian_bows = "bow", rhodian_slingers = "bow", thracian_peltasts = "javelin",
	spartiates = "spear", sacred_band = "spear", argive_thousand = "spear", marines = "spear", libyan_spears = "spear", frame_spears = "spear",
	thessalian_cavalry = "horse", companions = "horse", cataphracts = "horse", phalangites = "pike", falxmen = "sword",
	equites = "horse", thureophoroi = "sword", hypaspists = "guard", machimoi = "spear", oathsworn = "guard", painted_warriors = "sword", soliferrum = "javelin",
	retinue = "guard", carthaginian_band = "spear", apple_bearers = "spear", scythed_chariots = "chariot", tarentine_cavalry = "horsebow",
}
-- how many figures a regiment has at most, their rows and size, when it is not ordinary foot
local FIGURES = {
	horse = { 24, 2, 20, 28 }, horsebow = { 24, 2, 20, 28 }, elephant = { 6, 1, 40, 52 }, chariot = { 8, 1, 34, 44 }, ballista = { 5, 1, 38, 50 },
	dog = { 28, 2, 20, 28 },
}
local FOOT, FOOT_TOUCH = { 60, 4, 20, 28 }, { 40, 3, 20, 28 }  -- a phone draws fewer men
local FAST = { horse = true, horsebow = true, chariot = true, elephant = true }
-- What a volley looks like: how many fly, their picture and size, how fast they go (pixels a second) and how
-- high they climb. When a regiment shoots, and at whom, the core says (flags of the frame).
local SHOTS = {
	arrow = { n = 24, anim = "arrow_shaft", nw = 18, nh = 72, w = 4, h = 16, speed = 270, rise = 0.17 },
	javelin = { n = 18, anim = "javelin_shaft", nw = 18, nh = 84, w = 4.4, h = 20, speed = 210, rise = 0.1 },
	stone = { n = 22, anim = "sling_stone", nw = 24, nh = 48, w = 4.4, h = 10, speed = 330, rise = 0.08 },
	bolt = { n = 3, anim = "javelin_shaft", nw = 18, nh = 84, w = 6, h = 27, speed = 430, rise = 0.04 },
	rock = { n = 1, anim = "sling_stone", nw = 24, nh = 48, w = 11, h = 15, speed = 260, rise = 0.14 },
}
local THROWS = { slingers = "stone", balearic_slingers = "stone", rhodian_slingers = "stone", numidian_cavalry = "javelin", tarentine_cavalry = "javelin", ballista = "bolt" }
local function shot_of(kind) return THROWS[kind] or WEAPON[kind] == "javelin" and "javelin" or "arrow" end

local rnd = math.random

-- Field coordinates of the core to the picture of the field, which always has the same size; the camera
-- (camera.lua) moves the whole picture. The player's army always stands at the bottom, so for a defending
-- player the field is turned round.
local function mm_to_px(S, x, y)
	if S.flip then x, y = FIELD_W_MM - x, FIELD_H_MM - y end
	return FX0 + x * PX_PER_MM, FY0 + y * PX_PER_MM
end
local function px_to_mm(S, px, py)
	local x, y = (px - FX0) / PX_PER_MM, (py - FY0) / PX_PER_MM
	if S.flip then x, y = FIELD_W_MM - x, FIELD_H_MM - y end
	return x, y
end

-- Wide ranks take more front and less depth, deep ones the other way round (formation_extent of the core).
local RANK_SCALE = { [0] = { 1, 1 }, [1] = { 1.4, 0.75 }, [2] = { 0.7, 1.5 } }
local function extent(formation, ranks)
	local e, k = FORMATION_EXTENT[formation] or FORMATION_EXTENT[0], RANK_SCALE[ranks] or RANK_SCALE[0]
	return { hw = e.hw * k[1], hd = e.hd * k[2] }
end

-- The field and the units are Defold sprites; the camera gives them the same offset and scale as the
-- GUI layers above them (see main/game.render_script and battle_sprites.script).
local function sync_view(S)
	camera.apply(S)
	sprites.set_field({
		anim = S.field_anim or "field_meadow",
		x = FX0 + FW / 2, y = 332,
		w = S.field_w or (FW + 4), h = S.field_h or 640,
		flip = S.field_flip == true,
		tint = siege.shade(S, S.field_tint or theme.white),
	})
end

function M.new(app)
	local S = { app = app, gateway = app.gateway }
	S.root = kit.layer()
	S.px = PX_PER_MM
	S.ui, S.picked, S.groups, S.shots = 1, {}, {}, {}
	S.alerts, S.pings = {}, {}
	S.win, S.base_z, S.field_w, S.field_h = { x0 = 0, y0 = 0, x1 = 896, y1 = 664 }, 1, 884, 640
	camera.reset(S)
	-- the field and what moves on it; the side panel; the top bar: docked by M.layout
	S.world = kit.layer(S.root)
	S.plan_root = kit.layer(S.world)   -- the zone of the player at deployment, later the front line
	S.label_root = kit.layer(S.world)
	S.chrome_root = kit.layer(S.root)
	S.ground_low = kit.box({ parent = S.chrome_root, x = 640, y = 0, w = 10, h = 10, image = "white", color = theme.rgb(24, 15, 9) })  -- under the orders of an upright phone
	-- the field is larger than its window when the camera is near: solid ground under the panels hides it
	S.under = {}
	for i = 1, 3 do S.under[i] = kit.box({ parent = S.chrome_root, x = 0, y = 0, w = 10, h = 10, image = "white", color = theme.rgb(24, 15, 9) }) end
	S.g_side, S.g_bar = kit.group(S.chrome_root), kit.group(S.chrome_root)
	S.g_left, S.g_right = kit.group(S.chrome_root), kit.group(S.chrome_root)
	S.panel_dyn = kit.layer(S.root)
	-- the cards of the army under the field, news of the battle over it, the frame drawn by the hand
	S.strip_root = kit.group(S.chrome_root)
	S.strip_bg = kit.box({ parent = S.strip_root, x = 0, y = cards.H / 2, w = 100, h = cards.H + 8, image = "panel_dark", slice = 18 })
	S.alert_root = kit.group(S.chrome_root)
	S.hand_root = kit.layer(S.root)
	S.modal_root = kit.layer(S.root)
	S.field_anim, S.field_tint, S.field_flip = "field_meadow", theme.white, false

	kit.panel(S.g_side, PX + PW / 2, PY + PH / 2, PW, PH)
	local top_y = theme.TOP_Y + theme.TOP_H / 2
	S.bar_bg = kit.box({ parent = S.g_bar, x = 640, y = top_y + 3, w = 1296, h = theme.TOP_H + 10, image = "panel_dark", slice = 18 })
	S.bar_rim = kit.box({ parent = S.g_bar, x = 640, y = theme.TOP_Y - 2, w = 1280, h = 12, image = "meander" })
	kit.icon(S.g_left, 30, top_y, 34, "battle")
	S.title = kit.text({ parent = S.g_left, x = 54, y = top_y + 1, w = 700, h = 30, font = "heading", scale = 0.75, color = theme.gold_soft })
	S.clock = kit.text({ parent = S.g_right, x = 980, y = top_y, w = 160, h = 22, scale = 1.15, color = theme.cream, pivot = gui.PIVOT_E })
	kit.icon(S.g_right, 1000, top_y, 26, "hourglass")
	S.lang_btn = kit.button({ parent = S.g_right, x = 1068, y = top_y, w = 64, h = 40, text = "EN", style = "dark",
		on_click = function() app:toggle_language() end })
	S.menu_btn = kit.button({ parent = S.g_right, x = 1184, y = top_y, w = 160, h = 40, icon = "menu", text = T("cl.btn.menu", "Menu"), style = "dark",
		on_click = function() app:open_overlay("pause") end })

	local px = PX + PW / 2
	S.primary = kit.button({ id = "battle_go", parent = S.g_side, x = px, y = PY + 34, w = PW - 28, h = 50, style = "primary", scale = 1.2,
		icon = "battle", text = "", on_click = function() M.primary(S) end })
	S.speed_btns = {}
	S.pause_btn = kit.button({ parent = S.g_side, x = PX + 42, y = PY + 92, w = 56, h = 32, text = "II", on_click = function() M.pause(S) end })
	for i, sp in ipairs({ 1, 2, 4 }) do
		S.speed_btns[i] = kit.button({ parent = S.g_side, x = PX + 42 + i * 62, y = PY + 92, w = 56, h = 32,
			text = "x" .. sp, on_click = function()
				S.speed = sp
				M.refresh_panel(S)
			end })
	end
	S.skip_btn = kit.button({ parent = S.g_side, x = PX + PW - 64, y = PY + 92, w = 100, h = 32,
		text = T("cl.battle.skip", "Skip"), on_click = function()
			S.skipping, S.paused = true, false
			S.refresh()
		end })
	S.extent = extent
	S.to_px = function(x, y) return mm_to_px(S, x, y) end
	-- a point of the screen on the field: millimetres and the pixels of the picture; nil beside it
	S.to_field = function(x, y, anywhere)
		if not anywhere and not S.on_field(x, y) then return nil end
		local o, k = gui.get_position(S.world), gui.get_scale(S.world).x
		local px, py = (x - o.x) / k, (y - o.y) / k
		local mx, my = px_to_mm(S, px, py)
		if not anywhere and (mx < 0 or my < 0 or mx > FIELD_W_MM or my > FIELD_H_MM) then return nil end
		return mx, my, px, py
	end
	-- the regiment in hand follows the pointer
	S.puff = function(...) return M.dust(S, ...) end
	S.shoot = function(...) return M.missile(S, ...) end
	S.place = function()
		for _, d in ipairs(S.drag or {}) do
			local u = S.units[d.token]
			if u then u.x, u.y = mm_to_px(S, d.x, d.y) end
		end
	end
	S.ping = function(x, y, color, size) M.ping(S, x, y, color, size) end
	S.alert = function(text, token, good) M.alert(S, text, token, good) end
	-- a sound from the field: from the left or the right, louder when the camera is near
	S.hear = function(name, u, gain, vary)
		if S.skipping then return end
		local x = (u.x - S.eye.x) * S.base_z * S.eye.z / math.max(1, S.win.x1 - S.win.x0) * 2
		local far = math.max(0, math.abs(x) - 1)
		sounds.play(name, { gain = gain * (0.55 + 0.45 * math.min(1, (S.eye.z - 1) / 1.6)) / (1 + far * 1.5), pan = math.max(-0.8, math.min(0.8, x * 0.7)), vary = vary or 0.05 })
	end
	S.on_card = function(token)
		local by = S.plan and deploy.HAND or command.HAND
		cards.click(S, token, app.shift, S.wall, by.own, by.choose)
	end
	S.refresh = function()
		M.refresh_frame(S)
		S.place()
		command.load(S)
		M.refresh_panel(S)
		deploy.draw(S)
		command.draw(S)
		cards.draw(S)
	end
	M.layout(S)
	gui.set_enabled(S.root, false)
	return S
end

local PICTURE = (FW + 4) / 640  -- shape of the pictures of the fields

-- Docks the bar and the panel to the edges of the window; the field takes the rest and its picture
-- covers all of it.
function M.layout(S)
	local v = kit.view
	local t = v.touch and math.min(v.k, v.w / 1280) or 1
	local top = v.y1 - theme.TOP_H * t
	kit.anchor(S.g_bar, 640, 720, (v.x0 + v.x1) / 2, v.y1, t)
	gui.set_size(S.bar_bg, v3(v.w / t + 16, theme.TOP_H + 10))
	gui.set_size(S.bar_rim, v3(v.w / t, 12))
	kit.anchor(S.g_left, 0, 720, v.x0, v.y1, t)
	kit.anchor(S.g_right, 1280, 720, v.x1, v.y1, t)
	if v.tall then
		-- upright: the field under the bar, the orders below it
		t = v.w / 860
		top = v.y1 - theme.TOP_H * t
		kit.anchor(S.g_bar, 640, 720, 640, v.y1, t)
		gui.set_size(S.bar_bg, v3(v.w / t + 16, theme.TOP_H + 10))
		gui.set_size(S.bar_rim, v3(v.w / t, 12))
		kit.anchor(S.g_left, 0, 720, v.x0, v.y1, t)
		kit.anchor(S.g_right, 1280, 720, v.x1, v.y1, t)
		local z = v.w / PX
		-- the cards have a row of their own between the field and the orders, large enough for a finger
		local row = S.ctx and S.ctx.kind == "campaign" and cards.H * t * 1.5 or 0
		-- a tablet is not as tall as a phone: there the field gives way, or the orders become unreadable
		local low = math.max(top - 640 * z - row, v.y0 + (top - v.y0) * 0.48)
		local s = math.min((low - v.y0) / (PH + 24), v.w / (PW + 16))
		for _, g in ipairs({ S.g_side, S.panel_dyn }) do kit.anchor(g, PX + PW / 2, PY + PH / 2 + 4, 640, (v.y0 + low) / 2, s) end
		S.bar_bottom = top
		M.dock(S, v.x0, low, v.x1, top, t * 1.5, z)
		gui.set_size(S.ground_low, v3(4000, 2000))
		gui.set_position(S.ground_low, v3(640, low - 1000))
		gui.set_enabled(S.ground_low, true)
		if S.leaf then pages.place(S.leaf) end
		return
	end
	gui.set_enabled(S.ground_low, false)
	local free = top - v.y0
	local s = math.min(free / (PH + 24), v.touch and 1.25 or 1)
	for _, g in ipairs({ S.g_side, S.panel_dyn }) do kit.anchor(g, 1280, PY + PH / 2 + 4, v.x1, v.y0 + free / 2, s) end
	local panel_left = v.x1 - (1280 - PX) * s
	S.bar_bottom = top
	M.dock(S, v.x0, v.y0, panel_left, top, t)
	if S.leaf then pages.place(S.leaf) end
end

-- The window of the field: the picture fills what the row of cards leaves free. `least`: the scale at which
-- the whole field fits the width of an upright phone.
function M.dock(S, x0, y0, x1, y1, t, least)
	S.strip = S.ctx ~= nil and S.ctx.kind == "campaign"
	gui.set_enabled(S.strip_root, S.strip)
	S.strip_w = (x1 - x0) / t
	kit.anchor(S.strip_root, 0, 0, x0, y0, t)
	gui.set_position(S.strip_bg, v3(S.strip_w / 2, cards.H / 2 - 2))
	gui.set_size(S.strip_bg, v3(S.strip_w + 16, cards.H + 8))
	if S.strip then y0 = y0 + cards.H * t end
	S.low_edge = y0
	local v = kit.view
	local function cover(i, ax, ay, bx, by)
		gui.set_position(S.under[i], v3((ax + bx) / 2, (ay + by) / 2))
		gui.set_size(S.under[i], v3(math.max(0, bx - ax), math.max(0, by - ay)))
	end
	cover(1, v.x0 - 50, y1, v.x1 + 50, v.y1 + 50)
	cover(2, x1, v.y0 - 50, v.x1 + 50, y1)
	cover(3, v.x0 - 50, v.y0 - 50, x1, y0)
	kit.anchor(S.alert_root, 0, 0, x0 + 12 * t, y1 - 12 * t, t)
	S.on_field = function(x, y) return x >= x0 and x <= x1 and y >= y0 and y <= y1 end
	local w, h = x1 - x0, y1 - y0
	local z = least and math.min(least, h / 600) or math.min(w / PX, h / 620)
	local ph = math.max(640, h / z + 4, (w / z + 4) / PICTURE)
	S.win, S.base_z, S.field_w, S.field_h = { x0 = x0, y0 = y0, x1 = x1, y1 = y1 }, z, ph * PICTURE, ph
	sync_view(S)
	cards.draw(S)
end

-- After a change of the language.
function M.relabel(S)
	M.refresh_panel(S)
	deploy.draw(S)
end

function M.show(S, on)
	gui.set_enabled(S.root, on)
	sprites.show(on)
	if not on then sounds.field(nil) end
	S.keys = {}
end

local function clear_units(S)
	sprites.clear()
	siege.wipe(S)
	for _, u in pairs(S.units or {}) do
		if u.mark_node then gui.cancel_animations(u.mark_node) end
	end
	kit.delete(S.labels_group)
	S.labels_group = kit.group(S.label_root, 0, 0)
	S.units, S.order = {}, {}
	S.fleeing, S.fallen, S.effects = {}, {}, {}
	S.fx = 0
	S.time = 0
	S.flying = 0
	lights.wipe(S)
	kit.delete(S.front_group)
	S.front_group, S.front = nil, nil
	kit.delete(S.order_marks)
	S.order_marks, S.orders, S.own, S.picked = nil, nil, {}, {}
	S.company, S.shots, S.stuck, S.pings, S.last_click = 0, {}, {}, {}, nil
	hand.cancel(S)
end

local function draw_rivers(S, rivers)
	for _, r in ipairs(rivers or {}) do
		local _, y = mm_to_px(S, 0, r.y_mm)
		sprites.spawn({ proto = "ground", anim = "water", nw = 128, nh = 32,
			x = FX0 + FW / 2, y = y, w = FW * 1.8, h = 18, z = sprites.Z.ground })
		for _, fd in ipairs(r.fords or {}) do
			local x0 = mm_to_px(S, fd.x_min_mm, 0)
			local x1 = mm_to_px(S, fd.x_max_mm, 0)
			sprites.spawn({ proto = "ground", anim = "ford", nw = 64, nh = 32,
				x = (x0 + x1) / 2, y = y, w = x1 - x0, h = 22, z = sprites.Z.ground })
		end
	end
end

local LAND = { plains = "plains", forest = "forest", hills = "hills", mountains = "mountains" }

-- The ground of the province where the armies met: its terrain, the sea for a coastal plain, snow in
-- winter, yellowed grass in autumn. Half of the provinces see the picture mirrored.
-- Does snow lie on the fields of this province in winter? The map knows (tools/art/gen_art.js).
function M.snowy(S, p)
	local at = S.ground and S.ground.provinces[p.id]
	return not at or at.snow == true
end

local function set_landscape(S, p, season)
	local name, snow = "meadow", false
	if p then
		name = LAND[p.terrain] or "plains"
		if p.coast and name == "plains" then name = "coast" end
		snow = season == "winter" and M.snowy(S, p)
		if snow then name = name .. "_winter" end
	end
	S.field_anim = "field_" .. name
	-- the ground a little darker than the picture: the armies stand out on it
	S.field_tint = season == "autumn" and theme.rgb(232, 212, 178) or snow and theme.rgb(226, 230, 236) or season == "winter" and theme.rgb(208, 204, 190) or theme.rgb(214, 218, 200)
	S.field_flip = p ~= nil and p.id % 2 == 1
	sync_view(S)
	print("SMOKE:FIELD " .. name)
end

-- Common reset; `ctx` = { kind = "campaign", title, sides = {[0]={name,color},[1]=...}, types = {token=unit}, colors = {token=color}, on_done }
local function reset(S, ctx)
	S.ctx = ctx
	S.skipping, S.paused = false, false
	S.speed = 2
	S.acc = 0
	S.initial = {}
	S.totals = { [0] = { men = 0, start = 0, morale = 0, n = 0 }, [1] = { men = 0, start = 0, morale = 0, n = 0 } }
	S.report_shown = false
	S.stance = "standard"
	S.flip, S.groups, S.haste = false, {}, false
	M.clear_alerts(S)
	camera.reset(S)
	M.layout(S)
	S.plan, S.own_plan, S.sel, S.asks, S.look, S.drag, S.held, S.notice = nil, nil, nil, nil, nil, nil, nil, nil
	clear_units(S)
	S.siege = nil
	deploy.draw(S)
	M.close_modal(S)
end

-- Brings the camera to the armies: they take a part of the field. The way round a wing stays in sight.
local function fit_camera(S, flat, plan)
	local x0, x1, y0, y1
	local function add(x, y)
		if S.flip then x, y = FIELD_W_MM - x, FIELD_H_MM - y end
		x0, x1 = math.min(x0 or x, x), math.max(x1 or x, x)
		y0, y1 = math.min(y0 or y, y), math.max(y1 or y, y)
	end
	local j = 4
	for _ = 1, flat[3] do
		add(flat[j + 1], flat[j + 2])
		j = j + 10
	end
	if not x0 then return end
	x0, x1 = x0 * PX_PER_MM + FX0, x1 * PX_PER_MM + FX0
	y0, y1 = y0 * PX_PER_MM + FY0, y1 * PX_PER_MM + FY0
	for _, r in ipairs(plan and plan.regiments or {}) do
		for i = 1, #r.waypoints, 2 do
			local x, y = mm_to_px(S, r.waypoints[i], r.waypoints[i + 1])
			x0, x1, y0, y1 = math.min(x0, x), math.max(x1, x), math.min(y0, y), math.max(y1, y)
		end
	end
	camera.look(S, x0 - 90, y0 - 74, x1 + 90, y1 + 74, 1.6)  -- room for the ranks and the banners
end

-- Campaign battle: the session is in Deployment; `cv` is the campaign view before the battle.
function M.open_campaign(S, cv, on_done)
	local reg_country, reg_type, reg_exp = {}, {}, {}
	for _, a in ipairs(cv.armies or {}) do
		for _, r in ipairs(a.regiments or {}) do
			reg_country[r.id] = a.country
			reg_type[r.id] = fmt.unit_suffix(r.unit_key)
			reg_exp[r.id] = r.experience
		end
	end
	local countries = {}
	for _, c in ipairs(cv.countries or {}) do countries[c.id] = c end
	-- strengths before the battle, so that losses are right even when it was saved half-way
	local men_before = {}
	for _, a in ipairs(cv.armies or {}) do
		for _, r in ipairs(a.regiments or {}) do men_before[r.id] = r.men end
	end
	-- citizens under arms are no army of the map
	local city = (cv.battle_city or 0) > 0 and (cv.provinces or {})[cv.battle_city] or nil
	for _, r in ipairs(city and city.garrison or {}) do
		reg_country[r.id], reg_type[r.id], reg_exp[r.id], men_before[r.id] = city.controller, fmt.unit_suffix(r.unit_key), r.experience, r.men
	end
	reset(S, { kind = "campaign", types = reg_type, colors = {}, keys = {}, exp = reg_exp, on_done = on_done, sides = { [0] = {}, [1] = {} } })
	S.initial = men_before
	draw_rivers(S, nil)
	S.view = S.gateway:query()
	local defender
	-- side identities from the first frame: the lead country of each side
	local flat = S.gateway:frame()
	deploy.load(S)
	if S.view and S.view.campaign and S.view.campaign.battle_stance then S.stance = S.view.campaign.battle_stance end
	S.own_plan = S.plan ~= nil and S.view.campaign ~= nil and S.view.campaign.battle_orders == true
	if flat then
		local j = 4
		for _ = 1, flat[3] do
			if reg_country[flat[j]] == cv.player_country and flat[j + 5] == 1 then S.flip = true end
			j = j + 10
		end
		-- the whole field while the army is drawn up, closer once the orders are given
		if not S.plan and not city then fit_camera(S, flat) end
		local idx = 4
		for _ = 1, flat[3] do
			local token, side = flat[idx], flat[idx + 5]
			if side == 1 then defender = defender or token end
			local c = countries[reg_country[token]]
			if c then
				S.ctx.colors[token] = theme.country_color(c)
				S.ctx.keys[token] = c.key
				if not S.ctx.sides[side].name then
					S.ctx.sides[side] = { name = fmt.country(c), color = theme.country_color(c), country = c.id, key = c.key }
				end
			end
			idx = idx + 10
		end
	end
	for side = 0, 1 do
		if not S.ctx.sides[side].name then
			S.ctx.sides[side] = { name = side == 0 and T("cl.battle.attacker", "Attacker") or T("cl.battle.defender", "Defender"),
				color = side == 0 and theme.COUNTRY.rome or theme.COUNTRY.samnium }
		end
	end
	S.ctx.title = F("cl.battle.vs", "%s vs %s", S.ctx.sides[0].name, S.ctx.sides[1].name)
	-- the defender's army stands in the province the battle is about
	local where = city
	for _, a in ipairs(cv.armies or {}) do
		for _, r in ipairs(a.regiments or {}) do
			if flat and not where and r.id == defender then where = (cv.provinces or {})[a.province] end
		end
	end
	if city then
		if cv.battle_sally then S.ctx.title = F("cl.siege.title_sally", "Sally from %s", fmt.province(city)) .. " · " .. S.ctx.sides[0].name
		else S.ctx.title = F("cl.siege.title", "%s storm %s", S.ctx.sides[0].name, fmt.province(city)) .. " · " .. S.ctx.sides[1].name end
	elseif where then
		S.ctx.title = S.ctx.title .. " · " .. fmt.province(where) .. ", " .. fmt.terrain(where.terrain)
	end
	set_landscape(S, where, cv.season_name)
	S.refresh()
	if S.siege and city then
		S.siege.seed, S.siege.works = city.id, city.works
		print("SMOKE:SIEGE " .. (S.siege.sally and "sally" or "walls"))
	end
	if S.plan then print(string.format("SMOKE:PLAN regiments=%d side=%d enemy=%s", #S.plan.regiments, S.plan.player_side, S.plan.enemy_array)) end
	if S.view and S.view.phase == "report" then M.open_report(S) end
end

local function query(S)
	local view = S.gateway:query()
	if view then S.view = view end
	return view
end

local function submit(S, kind, payload)
	local r, err = S.gateway:submit(kind, payload or {})
	if not r then
		S.error = fmt.error_text(err)
		return false
	end
	S.error = nil
	query(S)
	return true
end

function M.primary(S)
	local v = S.view
	if not v then return end
	if v.phase == "deployment" then
		if S.plan then
			-- the core already has the plan: only the signal is missing
			local plan = S.plan
			if submit(S, "commit_plan") then
				S.plan, S.sel, S.asks, S.look, S.drag, S.held, S.notice = nil, nil, nil, nil, nil, nil, nil
				local flat = S.gateway:frame()
				if flat and not S.siege then fit_camera(S, flat, plan) end
				clear_units(S)
				sounds.play("horn_attack", { gain = 0.8 })
				S.refresh()
				return
			end
		elseif S.ctx.kind == "campaign" and S.stance ~= "standard" then
			if submit(S, "commit_plan", { stance = S.stance }) then
				print("SMOKE:STANCE " .. tostring(S.view and S.view.campaign and S.view.campaign.battle_stance))
			end
		else
			submit(S, "commit_plan")
		end
	elseif v.phase == "fighting" then
		S.skipping, S.paused = true, false
		S.refresh()
	elseif v.phase == "report" then
		M.open_report(S)
	end
	M.refresh_panel(S)
end

local STANCES = { "standard", "attack", "hold", "flank" }
M.STANCES = STANCES

-- Player's tactic for a campaign battle; sent with commit_plan.
function M.set_stance(S, stance)
	local v = S.view
	if not v or v.phase ~= "deployment" or not S.ctx or S.ctx.kind ~= "campaign" then return end
	if S.plan then return deploy.set_stance(S, stance) end
	S.stance = stance
	M.refresh_panel(S)
end

-- ---------------------------------------------------------------------- frame

local ROUTED = theme.rgb(196, 190, 176)  -- who runs has thrown the colours away

-- One picture for all states; the "soldier" material paints its marked part (main/soldier.fp).
local function sprite_of(u) return "soldier_" .. (WEAPON[u.type] or "spear") end

-- The colour of the coats: the colour of the state, but full and light enough to stand out on the grass. When
-- both armies would look alike, the enemy wears a lighter one.
local function vivid(c, light)
	local hi, lo = math.max(c.x, c.y, c.z), math.min(c.x, c.y, c.z)
	local k = 1.45  -- away from grey
	local mid = (hi + lo) / 2
	local r, g, b = mid + (c.x - mid) * k, mid + (c.y - mid) * k, mid + (c.z - mid) * k
	local up = light / math.max(0.01, r, g, b)
	return vmath.vector4(math.max(0.04, r * up), math.max(0.04, g * up), math.max(0.04, b * up), 1)
end
local function coat(S, side, color)
	local mine = (side == 1) == (S.flip == true)
	local own, foe = vivid(color, 0.9), nil
	if mine then return own end
	local info = S.ctx.sides[1 - side] or {}
	if info.color then
		foe = vivid(info.color, 0.9)
		if math.abs(foe.x - own.x) + math.abs(foe.y - own.y) + math.abs(foe.z - own.z) < 0.55 then
			return vmath.vector4(own.x * 0.4 + 0.58, own.y * 0.4 + 0.58, own.z * 0.4 + 0.58, 1)
		end
	end
	return own
end

local function new_unit(S, token, side, men)
	local info = S.ctx.sides[side] or {}
	local u = { token = token, side = side, low = (side == 0) ~= (S.flip == true), type = S.ctx.types[token] or "spearmen", key = S.ctx.keys[token] or info.key,
		exp = S.ctx.exp[token] or 0, color = S.ctx.colors[token] or info.color or theme.COUNTRY.rome, start = math.max(1, men),
		phase = rnd() * 6.28, soldiers = {}, dust = rnd() }
	local figure = FIGURES[WEAPON[u.type]] or (kit.view.touch and FOOT_TOUCH or FOOT)
	u.coat = coat(S, side, u.color)
	u.horse = FAST[WEAPON[u.type]] == true
	u.file, u.fw, u.fh = figure[2], figure[3], figure[4]
	local cap = math.floor(1000 / math.max(1, S.count))
	u.full = math.min(figure[1], math.max(9, cap))
	-- banner: emblem of the state, arm, experience, morale
	local g = kit.group(S.labels_group, 0, 0)
	u.tag = g
	gui.set_scale(g, vmath.vector3(0.56, 0.56, 1))
	kit.cloth(g, "banner", { key = u.key }, u.color)
	kit.box({ parent = g, x = 0, y = 28, w = 25, h = 25, image = theme.emblem({ key = u.key }), color = theme.gold_soft })
	kit.box({ parent = g, x = 1, y = -6, w = 36, h = 36, image = "troop_" .. u.type, color = theme.rgb(20, 12, 8, 0.6) })
	kit.box({ parent = g, x = 0, y = -5, w = 36, h = 36, image = "troop_" .. u.type })
	kit.rank(g, 0, -28, u.exp, 1)
	kit.box({ parent = g, x = 0, y = -57, w = 60, h = 10, image = "white", color = theme.rgb(24, 14, 8, 0.85) })
	u.morale = kit.box({ parent = g, x = -28, y = -57, w = 56, h = 6, image = "white", color = theme.gold, pivot = gui.PIVOT_W })
	return u
end

-- What happens to a regiment beside the fight itself: a small sign on its banner.
local function mark(u, name)
	if u.mark == name then return end
	u.mark = name
	if u.mark_node then gui.cancel_animations(u.mark_node) end
	kit.delete(u.mark_node)
	u.mark_node = nil
	if not name then return end
	u.mark_node = kit.group(u.tag, 40, 30)
	kit.box({ parent = u.mark_node, x = 0, y = 0, w = 42, h = 42, image = "circle", color = name == "siege" and theme.rgb(150, 28, 20, 0.95) or theme.rgb(30, 18, 10, 0.8) })
	kit.icon(u.mark_node, 0, 0, 30, name)
	if name == "siege" then gui.animate(u.mark_node, "scale", vmath.vector3(1.25, 1.25, 1), gui.EASING_INOUTSINE, 0.9, 0, nil, gui.PLAYBACK_LOOP_PINGPONG) end
end

-- Reads the frame of the core: where every regiment stands and how it holds.
function M.refresh_frame(S)
	local flat = S.gateway:frame()
	if not flat then return end
	local tick, finished, count = flat[1], flat[2], flat[3]
	S.tick, S.count = tick, count
	local totals = { [0] = { men = 0, start = 0, morale = 0, n = 0 }, [1] = { men = 0, start = 0, morale = 0, n = 0 } }
	local idx = 4
	local shown, aimed = {}, {}
	for k = 1, count do
		local token = flat[idx]
		local side, status, men, flags = flat[idx + 5], flat[idx + 6], flat[idx + 7], flat[idx + 9]
		if S.initial[token] == nil then S.initial[token] = men end
		local u = S.units[token]
		if not u then
			u = new_unit(S, token, side, S.initial[token])
			S.units[token] = u
			S.order[#S.order + 1] = u
		end
		local ranks = math.floor(flat[idx + 4] / 4)
		local changed = u.ranks ~= ranks
		if changed then
			-- the men fall in again: fewer rows in wide ranks, more in deep ones
			u.ranks = ranks
			u.rows = math.max(1, u.file + (ranks == 1 and -1 or ranks == 2 and (u.file > 2 and 2 or 1) or 0))
			u.cols = math.ceil(u.full / u.rows)
		end
		u.formation = flat[idx + 4] % 4
		local ext = extent(u.formation, ranks)
		local x, y = mm_to_px(S, flat[idx + 1], flat[idx + 2])
		u.mx, u.my = flat[idx + 1], flat[idx + 2]
		u.x, u.y = x, y
		u.face = flat[idx + 3] % 360000
		u.heading = math.rad(flat[idx + 3] / 1000) + (S.flip and math.pi or 0)
		u.hw, u.hd = ext.hw * PX_PER_MM, ext.hd * PX_PER_MM * 1.35
		if changed and u.ready then formation.ranks(u) end
		u.contact, u.moved = flags % 2 == 1, math.floor(flags / 2) % 2 == 1
		u.charging, u.pushed = math.floor(flags / 4) % 2 == 1, math.floor(flags / 8) % 2 == 1
		u.stepping_back = math.floor(flags / 256) % 2 == 1
		siege.flags(u, flags)
		shown[k] = u
		u.burning = math.floor(flags / 16384) % 2 == 1
		local shots = math.floor(flags / 65536) % 16
		if u.shots and u.shots ~= shots then aimed[u] = math.floor(flags / 1048576) % 256 end
		u.shots = shots
		if status == 1 and not u.routed then M.broke(S, u) end
		u.routed = status == 1
		local fights = S.view and S.view.phase == "fighting" and not u.routed
		local ringed = fights and math.floor(flags / 16) % 2 == 1
		if ringed and not u.ringed and S.own[token] then S.alert(F("cl.alert.surrounded", "%s: surrounded!", fmt.unit("base:" .. u.type)), token) end
		u.ringed = ringed
		mark(u, fights and (ringed and "siege" or math.floor(flags / 32) % 2 == 1 and "hourglass") or nil)
		u.men = men
		u.pct = math.max(0, math.min(100, math.floor((flat[idx + 8] + 500) / 1000)))
		idx = idx + 10
		local t = totals[side]
		if t then
			t.start = t.start + (S.initial[token] or men)
			if status == 0 then
				t.men = t.men + men
				t.morale = t.morale + u.pct
				t.n = t.n + 1
			end
		end
	end
	if not S.skipping then for u, at in pairs(aimed) do u.salvo = shown[at] end end
	siege.read(S, flat, idx)
	S.totals = totals
	S.finished_frame = finished == 1
	M.refresh_clock(S)
end

-- ---------------------------------------------------------------------- soldiers (sprites)

local function add_effect(S, e)
	if e.kind ~= "missile" then S.fx = S.fx + 1 end
	S.effects[#S.effects + 1] = e
	return e
end

local function dust(S, x, y, size, alpha, life)
	if S.fx >= 110 then return end
	local it = sprites.spawn({ proto = "fx", anim = "dust", nw = 64, nh = 64, x = x, y = y,
		w = size, h = size, rot = math.rad(rnd(360)), z = sprites.Z.dust,
		tint = vmath.vector4(0.88, 0.92, 0.94, alpha * 0.85) })
	add_effect(S, { kind = "dust", it = it, t = 0, dur = life, w0 = size, h0 = size, alpha0 = alpha * 0.85 })
end

-- `kind`: a row of SHOTS; `wait`: it is loosed that much later and is not seen before; `fire`: it burns.
local function missile(S, x0, y0, x1, y1, kind, wait, fire)
	if S.flying >= (kit.view.touch and 170 or 320) then return end
	local k = SHOTS[kind or "arrow"]
	local far = math.sqrt((x1 - x0) ^ 2 + (y1 - y0) ^ 2)
	local it = sprites.spawn({ proto = "fx", anim = k.anim, nw = k.nw, nh = k.nh, x = x0, y = y0, w = k.w, h = k.h,
		rot = math.atan2(y1 - y0, x1 - x0) - math.pi / 2, z = sprites.Z.missile, tint = vmath.vector4(1, 1, 1, 0) })
	S.flying = S.flying + 1
	local e = add_effect(S, { kind = "missile", it = it, t = 0, delay = wait or 0, dur = 0.25 + far / k.speed, what = kind or "arrow",
		x0 = x0, y0 = y0, x1 = x1, y1 = y1, rise = far * k.rise, w0 = k.w, h0 = k.h })
	if fire then
		e.fire = sprites.spawn({ proto = "fx", anim = "fire_trail", nw = 36, nh = 108, x = x0, y = y0, w = 6.5, h = 28, rot = it.rot, z = sprites.Z.missile + 0.01, tint = vmath.vector4(1, 1, 1, 0) })
		e.glow = lights.glow(x0, y0, lights.night(S) and 44 or 26, 0)
	end
end

-- The way of a missile: it climbs and comes down, from above a little nearer to the eye and off the straight line.
local function fly(S, e, p)
	local it, up = e.it, math.sin(p * math.pi)
	it.x = e.x0 + (e.x1 - e.x0) * p
	it.y = e.y0 + (e.y1 - e.y0) * p + up * e.rise
	it.w, it.h = e.w0 * (1 + up * 0.5), e.h0 * (1 + up * 0.35)
	it.rot = math.atan2(e.y1 - e.y0 + math.cos(p * math.pi) * math.pi * e.rise, e.x1 - e.x0) - math.pi / 2
	local seen = e.t >= e.delay and 1 or 0
	if it.tint.w ~= seen then it.tint = vmath.vector4(1, 1, 1, seen) end
	if e.fire then
		local f, a = e.fire, it.rot + math.pi / 2
		local shake = 0.9 + rnd() * 0.25
		-- the flame sits on the head and trails behind it
		f.x, f.y, f.rot = it.x - math.cos(a) * 5, it.y - math.sin(a) * 5, it.rot
		f.w, f.h = 6.5 * (1 + up * 0.4), 28 * shake * (1 + up * 0.3)
		f.tint = vmath.vector4(1, 1, 1, seen)
		e.glow.x, e.glow.y = it.x, it.y
		e.glow.tint = vmath.vector4(1, 0.56, 0.2, seen * (lights.night(S) and 0.5 or 0.2) * shake)
	end
end

M.dust, M.missile = dust, missile

-- An arrow that has hit the ground stays in it for a while; a stone only raises dust; what burns goes on burning.
local function land(S, e)
	S.flying = S.flying - 1
	if e.fire then
		sprites.kill(e.fire)
		sprites.kill(e.glow)
		if rnd() < 0.45 then lights.burn(S, e.x1, e.y1) end
	end
	if e.what == "stone" or e.what == "rock" then
		if rnd() < 0.3 then dust(S, e.x1, e.y1, 9 + rnd(6), 0.5, 0.5) end
		return
	end
	if rnd() < 0.5 then return end
	local long = e.what ~= "arrow"
	S.stuck[#S.stuck + 1] = sprites.spawn({ proto = "ground", anim = "arrow_stuck", nw = 24, nh = 60, x = e.x1, y = e.y1, w = long and 3.4 or 3, h = long and 11 or 8, rot = e.it.rot,
		z = sprites.Z.ground + 0.02, tint = vmath.vector4(1, 1, 1, 0.9) })
	if #S.stuck > 90 then sprites.kill(table.remove(S.stuck, 1)) end
end

-- One volley of the core: not all loose at once, and nobody aims at the same man.
local function volley(S, u, foe)
	local kind = shot_of(u.type)
	local k = SHOTS[kind]
	S.hear("volley", u, 0.6, 0.08)
	if S.eye.z > 1.4 then S.hear("arrows_hit", foe, 0.4, 0.1) end
	if u.burning then S.hear("blaze", u, 0.25, 0.1) end
	local n = math.max(1, math.ceil(k.n * (kit.view.touch and 0.6 or 1) * math.min(1, #u.soldiers / 24)))
	if kind == "bolt" then n = math.min(k.n, #u.soldiers) end
	local ch, sh = math.cos(foe.heading), math.sin(foe.heading)
	for _ = 1, n do
		local m = u.soldiers[rnd(#u.soldiers)]
		local along, deep = (rnd() * 2 - 1) * foe.hw * 0.95, (rnd() * 2 - 1) * foe.hd * 1.15
		missile(S, m.x or u.x, m.y or u.y, foe.x + ch * deep + sh * along, foe.y + sh * deep - ch * along, kind, rnd() * 0.75, u.burning)
	end
end

-- A ring on the ground: here the order points.
function M.ping(S, x, y, color, size)
	local it = sprites.spawn({ proto = "ui", anim = "ring", nw = 64, nh = 64, x = x, y = y, w = size, h = size, z = sprites.Z.spark, tint = theme.with_alpha(color, 1) })
	S.pings[#S.pings + 1] = { it = it, t = 0, size = size }
end

-- Orders are given during a pause as well, so the rings do not wait with the battle.
local function fade_pings(S, dt)
	for i = #S.pings, 1, -1 do
		local p = S.pings[i]
		p.t = p.t + dt / 0.55
		if p.t >= 1 then
			sprites.kill(p.it)
			table.remove(S.pings, i)
		else
			local c = p.it.tint
			p.it.w, p.it.h = p.size * (1 + 1.6 * p.t), p.size * (1 + 1.6 * p.t)
			p.it.tint = vmath.vector4(c.x, c.y, c.z, 1 - p.t)
		end
	end
end

-- A soldier who fell stays on the ground; the oldest marks disappear first.
local function lay_down(S, x, y, u)
	local c = u.color
	local it = sprites.spawn({ proto = "soldier", anim = "soldier_fallen", nw = 72, nh = 72, x = x, y = y,
		w = 13, h = 13, rot = math.rad(rnd(360)), z = sprites.Z.unit - 0.1,
		tint = vmath.vector4(c.x * 0.8, c.y * 0.8, c.z * 0.8, 0.85) })
	S.fallen[#S.fallen + 1] = it
	if #S.fallen > 260 then sprites.kill(table.remove(S.fallen, 1)) end
end

local function muster(S, u)
	local k = u.horse and 0.74 or u.fw > 20 and 0.76 or u.file > 3 and 0.56 or 0.62
	local image = sprite_of(u)
	u.image, u.poses = image, u.fw == 20 and WEAPON[u.type] ~= "dog"
	local nw, nh = 60, 84  -- the pictures are three times larger than the figures they were designed for
	if u.fw > 20 then nw, nh = 120, 156 end  -- elephants, chariots, ballistae are drawn larger than their box
	local n = math.max(1, math.ceil(u.full * math.min(1, u.men / u.start)))
	for i = 1, n do
		local col, row = (i - 1) % u.cols, math.floor((i - 1) / u.cols)
		local seed = rnd() * 6.28
		u.soldiers[i] = {
			fx = (col + 0.5) / u.cols * 2 - 1, row = row, seed = seed, jx = (rnd() - 0.5) * 2.6, jy = (rnd() - 0.5) * 2.6,
			pace = 1 + 0.14 * math.cos(seed * 3), response = 6 + 2.5 * math.sin(seed),
			spr = sprites.spawn({ proto = "soldier", anim = image, nw = nw, nh = nh, x = u.x, y = u.y,
				w = u.fw * k, h = u.fh * k, rot = u.heading - math.pi / 2, z = sprites.Z.unit, tint = u.coat }),
		}
	end
end

-- The regiment breaks: every man throws himself back on his own.
local function scatter(S, u)
	local back = u.low and -math.pi / 2 or math.pi / 2
	for _, m in ipairs(u.soldiers) do
		local ang = back + (rnd() - 0.5) * 1.9
		local v = (u.horse and 40 or 19) * (0.75 + rnd() * 0.5)
		if u.fw == 20 then m.spr.tint = ROUTED end  -- beasts and engines keep their looks
		m.x, m.y, m.facing = m.x or u.x, m.y or u.y, m.facing or u.heading
		m.spr.x, m.spr.y, m.spr.rot = m.x, m.y, m.facing - math.pi / 2
		m.escape, m.speed, m.life, m.wait = ang, v, 6 + rnd() * 6, rnd() * 0.9
		m.of, m.row = u, nil
		S.fleeing[#S.fleeing + 1] = m
	end
	u.soldiers = {}
	gui.animate(u.tag, "euler.z", u.low and -80 or 80, gui.EASING_INQUAD, 0.8)
	gui.animate(u.tag, "scale", vmath.vector3(0.01, 0.01, 1), gui.EASING_INQUAD, 0.6, 0.7, function(_, node) gui.set_enabled(node, false) end)
end

local function spark(S, x, y)
	if S.fx >= 110 then return end
	local s = 2 + rnd(3)
	local it = sprites.spawn({ proto = "ui", anim = "circle", nw = 64, nh = 64, x = x, y = y,
		w = s, h = s, z = sprites.Z.spark, tint = theme.rgb(255, 244, 200, 0.95) })
	add_effect(S, { kind = "spark", it = it, t = 0, dur = 0.22, w0 = s, h0 = s })
end

local function update_effects(S, dt)
	for i = #S.effects, 1, -1 do
		local e = S.effects[i]
		e.t = e.t + dt
		local p = (e.t - (e.delay or 0)) / e.dur
		if p < 0 then p = 0 elseif p > 1 then p = 1 end
		local it = e.it
		if e.kind == "dust" then
			local sc = 1 + 0.9 * (1 - (1 - p) * (1 - p))
			it.w, it.h = e.w0 * sc, e.h0 * sc
			it.tint = vmath.vector4(it.tint.x, it.tint.y, it.tint.z, e.alpha0 * (1 - p * p))
		elseif e.kind == "missile" then
			fly(S, e, p)
		elseif e.kind == "spark" then
			local sc = 1 - 0.8 * p * p
			it.w, it.h = e.w0 * sc, e.h0 * sc
		end
		if e.t >= (e.delay or 0) + e.dur then
			sprites.kill(it)
			table.remove(S.effects, i)
			if e.kind == "missile" then land(S, e) else S.fx = S.fx - 1 end
		end
	end
end

-- The enemy a regiment is at blows with: where he is seen from here (ahead, to the right) and how much
-- air is left between the two front ranks, so that the picture closes it.
local function opponent(S, u)
	local best, dist
	for _, e in ipairs(S.order) do
		if e.side ~= u.side and not e.routed and e.contact then
			local d = (e.x - u.x) ^ 2 + (e.y - u.y) ^ 2
			if not dist or d < dist then best, dist = e, d end
		end
	end
	if not best then return nil end
	local ch, sh = math.cos(u.heading), math.sin(u.heading)
	local dx, dy = best.x - u.x, best.y - u.y
	local ahead, right = ch * dx + sh * dy, sh * dx - ch * dy
	local c, s = math.abs(math.cos(best.heading - u.heading)), math.abs(math.sin(best.heading - u.heading))
	return best, ahead - (c * best.hd + s * best.hw) - u.hd, right, c * best.hw + s * best.hd, ahead
end

-- A charge comes home: the first ranks burst in, the enemy reels.
local function shock(S, u, e)
	u.shock = 1
	S.hear("cry_charge", u, u.horse and 0.9 or 0.7, 0.08)
	S.hear("impact", u, u.horse and 1 or 0.75)
	camera.bump(S, u.horse and 5 or 3)
	local ch, sh = math.cos(u.heading), math.sin(u.heading)
	for _, m in ipairs(e.soldiers) do
		local k = 4 + rnd() * (u.horse and 20 or 9)
		m.kx, m.ky = ch * k + (rnd() - 0.5) * k, sh * k + (rnd() - 0.5) * k
	end
	for _ = 1, u.horse and 12 or 7 do
		local side = (rnd() * 2 - 1) * u.hw
		dust(S, u.x + ch * u.hd + sh * side, u.y + sh * u.hd - ch * side, 24 + rnd(24), 0.85, 0.8 + rnd() * 0.7)
	end
	for _ = 1, 8 do
		local side = (rnd() * 2 - 1) * u.hw
		spark(S, u.x + ch * u.hd + sh * side, u.y + sh * u.hd - ch * side)
	end
end

function M.set_banner(S, u)
	if u.routed or not u.bx then return end
	-- a banner stays in the window while its regiment is there
	local k, w, e = S.base_z * S.eye.z, S.win, S.eye
	local hw, hh = (w.x1 - w.x0) / 2 / k, (w.y1 - w.y0) / 2 / k
	local bx, by = u.bx, u.by
	if math.abs(u.x - e.x) < hw and math.abs(u.y - e.y) < hh then
		bx = math.max(e.x - hw + 20 * S.ui, math.min(e.x + hw - 20 * S.ui, bx))
		by = math.max(e.y - hh + 34 * S.ui, math.min(e.y + hh - 30 * S.ui, by))
	end
	gui.set_position(u.tag, v3(bx, by))
	gui.set_scale(u.tag, vmath.vector3(0.56 * S.ui, 0.56 * S.ui, 1))
end

-- The picture of a man: he steps, he strikes, he stands. `fights`: his regiment is at blows.
local function pose(u, m, fights, t)
	local it = m.spr
	if not it then return end
	local rot, name = m.facing - math.pi / 2, u.image
	if u.poses then
		if fights and m.row and m.row < 2 and math.sin(t * 7 + m.seed) > 0.35 then name = name .. "_hit"
		elseif (m.stride or 0) > 1.2 then
			local s = math.sin(m.gait)
			if s > 0.3 then name = name .. "_a" elseif s < -0.3 then name = name .. "_b" end
			rot = rot + s * (u.horse and 0.03 or 0.07)
		end
	end
	it.x, it.y, it.rot, it.anim = m.x, m.y, rot, name
end

local function animate_unit(S, u, dt, active)
	if u.routed then
		if not u.fled then
			u.fled = true
			if not u.ready then muster(S, u) end
			scatter(S, u)
		end
		return
	end
	local fresh = not u.ready
	if fresh then
		u.ready = true
		muster(S, u)
	end
	local z, t = 1, S.time
	-- losses: somebody in the first rank more often than at the back
	local want = math.max(1, math.ceil(u.full * math.min(1, u.men / u.start)))
	while #u.soldiers > want do
		local i = rnd(#u.soldiers)
		if u.soldiers[i].row > 0 then i = math.min(i, rnd(#u.soldiers)) end
		local m = table.remove(u.soldiers, i)
		lay_down(S, m.x or u.x, m.y or u.y, u)
		sprites.kill(m.spr)
		m.gone = true
		formation.close(u, m)
	end
	local ch, sh = math.cos(u.heading), math.sin(u.heading)
	u.tempo = S.tempo or 1
	formation.follow(u, dt, active)
	formation.update(u, dt, active)
	local loose = (100 - u.pct) / 100
	local follow = fresh and 1 or 1 - math.exp(-dt * (u.contact and 6 or 8))
	local step = 2 * u.hd / u.rows
	local foe, air, right, wide, ahead
	if u.contact and not u.backing then foe, air, right, wide, ahead = opponent(S, u) end
	-- only who looks at him steps up to him
	local meets = foe and ahead > 0 and air < 34 * z
	if not u.contact then u.struck = nil
	elseif foe and u.charging and not u.struck and active then
		u.struck = true
		shock(S, u, foe)
	end
	u.shock = (u.shock or 0) * math.exp(-dt * 2.2)
	local close = meets and math.max(-4 * z, air / 2) + 2 * z or 0
	local fade = math.exp(-dt * 3)
	for _, m in ipairs(u.soldiers) do
		local along = m.fx * u.hw + m.jx * z
		local depth = u.hd - (m.row + 0.5) * step + m.jy * z
		if u.contact and not u.backing then
			-- the front bends, thins out where the regiment wavers, and the first rank lunges
			depth = depth + (math.sin(m.fx * 2.3 + u.phase) * 6 + math.sin(m.fx * 5.3 - u.phase + t * 0.5) * 3) * z
			along = along + math.sin(m.fx * 8 + u.phase * 2) * 10 * loose * z
			depth = depth - (math.cos(m.fx * 7 + u.phase) > 0.55 and 9 * loose * z or 0)
			if meets then
				-- the ranks close up and mix: each man goes in, strikes, steps back for breath
				local bout = math.sin(t * 1.3 + m.seed * 3)
				local eager = m.row == 0 and 1 or m.row == 1 and 0.55 or 0.25
				depth = depth + close + (3 + 7 * math.max(0, bout)) * eager * z + u.shock * (u.horse and 20 or 10) * z * eager
				-- who has nobody before him laps round the enemy's flank
				local over = math.abs(along - right) - wide
				if over > 0 then
					depth = depth + math.min(over, 16 * z) * 0.8
					along = along + (along > right and -1 or 1) * math.min(over, 14 * z) * 0.6
				end
			end
			if m.row == 0 and active then depth = depth + math.max(0, math.sin(t * 7 + m.seed)) * 5 * z end
		elseif active and (u.moved or u.gather > 0) then
			-- on the march the ranks breathe: the line bends a little, and a charge pulls it apart
			local weight = u.moved and 1 or u.gather
			depth = depth + (math.sin(m.fx * 3.1 + u.phase + t * 0.5) * 1.6 + math.sin(t * 0.8 * m.pace + m.seed * 5) * 0.9) * weight * (u.backing and 0.5 or 1) * z
			along = along + math.sin(m.fx * 4 + u.phase + t * 0.6) * (u.backing and 0.4 or 1.3) * weight * z
			if u.charging then depth = depth + (math.sin(m.seed * 9) * 5 + 2) * z end
			along = along * (1 - u.gather * 0.32)
			depth = depth + u.gather * (depth * 0.25 + m.jy * 2 * z)
		end
		local tx = u.sx + u.line_cos * depth + u.line_sin * along
		local ty = u.sy + u.line_sin * depth - u.line_cos * along
		if m.kx then
			tx, ty = tx + m.kx, ty + m.ky
			m.kx, m.ky = m.kx * fade, m.ky * fade
			if m.kx * m.kx + m.ky * m.ky < 0.2 then m.kx, m.ky = nil, nil end
		end
		if S.siege then ty = siege.fence(S, u, ty) end
		-- in the fight a man looks at the enemy before him, at rest now and then to the side
		local aim
		if meets then
			local side = math.max(-wide, math.min(wide, along - right))
			local fx = foe.x + sh * side - (m.x or tx)
			local fy = foe.y - ch * side - (m.y or ty)
			aim = math.atan2(fy, fx)
		elseif active and not u.contact and not u.moved then
			local glance = math.sin(t * 0.45 * m.pace + m.seed * 5)
			aim = u.heading + (glance > 0.8 and (glance - 0.8) * 3.5 or glance < -0.85 and (glance + 0.85) * 3.5 or 0) + math.sin(t * 0.9 + m.seed) * 0.05
		end
		formation.step(u, m, tx, ty, z, dt, active, aim)
	end
	formation.space(u, z, dt)
	for _, m in ipairs(u.soldiers) do pose(u, m, meets and active, t) end
	-- the banner stands behind the regiment, on the side of its own camp
	local _, tall = drill.reach(u.hw, u.hd, math.deg(u.heading) * 1000)
	local by = u.y + (u.low and -1 or 1) * (math.min(tall, u.hw * 0.8) + 32 * S.ui)
	local bx = u.x + (u.aside or 0) * S.ui
	u.bx = u.bx and u.bx + (bx - u.bx) * follow or bx
	u.by = u.by and u.by + (by - u.by) * follow or by
	M.set_banner(S, u)
	gui.set_size(u.morale, v3(56 * u.pct / 100, 6))
	gui.set_color(u.morale, u.pct >= 50 and theme.rgb(134, 206, 96) or (u.pct >= 25 and theme.gold or theme.rgb(236, 90, 60)))
	if not active then return end

	if meets then
		u.spark = (u.spark or 0) - dt
		if u.spark <= 0 then
			u.spark = 0.1 + rnd() * 0.16
			if rnd() < 0.3 then S.hear("clash" .. rnd(3), u, 0.35 + rnd() * 0.3, 0.12) end
			local m = u.soldiers[rnd(math.min(#u.soldiers, u.cols))]
			spark(S, m.x + ch * 9 * z + (rnd() - 0.5) * 6 * z, m.y + sh * 9 * z + (rnd() - 0.5) * 6 * z)
		end
	end
	u.dust = u.dust - dt
	if u.dust <= 0 then
		local side = (rnd() * 2 - 1) * u.hw
		if u.contact and not u.backing then
			u.dust = 0.22 + rnd() * 0.2
			dust(S, u.x + ch * u.hd + sh * side, u.y + sh * u.hd - ch * side, (22 + rnd(18)) * z, 0.5, 1.3)
		elseif u.moved then
			u.dust = u.charging and 0.05 or u.horse and 0.07 or 0.28
			local trail = u.hd * (u.backing and -1.3 or 1.3)
			dust(S, u.x - ch * trail + sh * side, u.y - sh * trail - ch * side, (u.horse and 30 or 18) * z, u.horse and 0.95 or 0.5, u.horse and 1.5 or 1)
		else
			u.dust = 0.3
		end
	end
	if u.salvo then
		if #u.soldiers > 0 and not u.salvo.routed then volley(S, u, u.salvo) end
		u.salvo = nil
	end
end

-- The line where the armies meet: between the foremost regiments of both sides, bent by whoever is
-- pushed back. Only a picture made of what the frame says.
local FRONT = 30

local function side_front(S, low, x)
	local sum, weight = 0, 0
	local dir = low and 1 or -1
	for _, u in ipairs(S.order) do
		if not u.routed and u.low == low then
			local d = (x - u.x) / (u.hw + 34)
			local front = (u.y + dir * u.hd) * dir
			-- near ones count, and of those the foremost: reserves behind do not bend the line
			local w = math.exp(-math.min(30, d * d)) * math.exp((front - (low and 0 or -FH)) / 45)
			sum, weight = sum + w * front, weight + w
		end
	end
	return weight > 0 and sum / weight * dir or nil, weight
end

local function animate_front(S, dt, on)
	if not on then
		if S.front_group then gui.set_enabled(S.front_group, false) end
		return
	end
	local x0, x1
	local sides = {}
	for _, u in ipairs(S.order) do
		if not u.routed then
			sides[u.low] = true
			x0, x1 = math.min(x0 or u.x, u.x - u.hw), math.max(x1 or u.x, u.x + u.hw)
		end
	end
	local shown = sides[true] and sides[false]
	if not S.front_group then
		S.front_group = kit.group(S.plan_root, 0, 0)
		S.front = { nodes = {}, y = {} }
		for i = 1, FRONT do
			S.front.nodes[i] = kit.box({ parent = S.front_group, x = 0, y = 0, w = 10, h = 4, image = "white", color = theme.rgb(255, 232, 170, 0.6) })
		end
	end
	gui.set_enabled(S.front_group, shown == true)
	if not shown then return end
	local f = S.front
	local k = f.x0 and 1 - math.exp(-dt * 3) or 1
	f.x0, f.x1 = (f.x0 or x0) + (x0 - (f.x0 or x0)) * k, (f.x1 or x1) + (x1 - (f.x1 or x1)) * k
	local step = (f.x1 - f.x0) / FRONT
	for i = 0, FRONT do
		local x = f.x0 + step * i
		local a, b = side_front(S, true, x), side_front(S, false, x)
		local y = (a and b) and (a + b) / 2 or a or b or FY0 + FH / 2
		f.y[i] = (f.y[i] or y) + (y - (f.y[i] or y)) * k
	end
	for i = 1, FRONT do
		local ya, yb = f.y[i - 1], f.y[i]
		local n = f.nodes[i]
		gui.set_position(n, v3(f.x0 + step * (i - 0.5), (ya + yb) / 2))
		gui.set_size(n, v3(math.sqrt(step * step + (yb - ya) ^ 2) * 0.62, 4))
		gui.set_rotation(n, vmath.vector3(0, 0, math.deg(math.atan2(yb - ya, step))))
	end
end

-- What the field sounds like now: how many march, ride and fight, and how near the camera is.
local function listen(S)
	if not S.units or not S.view then return end
	local foot, horse, fight, all = 0, 0, 0, 0
	for _, u in ipairs(S.order) do
		if not u.routed then
			all = all + 1
			if u.contact then fight = fight + 1
			elseif u.moved and u.horse then horse = horse + 1
			elseif u.moved then foot = foot + 1 end
		end
	end
	local on = S.view.phase == "fighting" and not S.paused and not S.skipping
	local near = 0.5 + 0.5 * math.min(1, (S.eye.z - 1) / 1.6)
	local function loud(n, few) return on and n > 0 and math.min(1, few + n / math.max(4, all)) * near or 0 end
	sounds.field({ wind = 0.35, march = loud(foot, 0.25) * 0.7, hooves = loud(horse, 0.4) * 0.8, melee = loud(fight, 0.35) })
end

local function animate(S, dt)
	if not S.units or S.paused then return end
	local fighting = S.view and S.view.phase == "fighting" and not S.skipping
	local quick = fighting and math.min(2, 0.6 + 0.4 * S.speed) or 1
	-- legs go with the clock of the battle, the rest of the picture a little slower
	S.tempo = fighting and S.speed / quick or 1
	dt = math.min(dt, 0.05) * quick
	S.time = S.time + dt
	-- banners of neighbours step aside from each other
	for i, u in ipairs(S.order) do
		local push = 0
		for j, e in ipairs(S.order) do
			if i ~= j and e.side == u.side and not e.routed and u.bx and e.bx and math.abs(u.by - e.by) < 50 * S.ui then
				local d = (u.bx - e.bx) / S.ui
				if math.abs(d) < 40 then push = push + ((d > 0 or (d == 0 and i > j)) and 1 or -1) * (40 - math.abs(d)) end
			end
		end
		u.aside = math.max(-70, math.min(70, (u.aside or 0) * 0.94 + push * 0.06))
	end
	for _, u in ipairs(S.order) do animate_unit(S, u, dt, fighting) end
	siege.animate(S, dt, fighting)
	lights.animate(S, dt)
	animate_front(S, dt, S.view and S.view.phase == "fighting" and not S.siege)
	update_effects(S, dt)
	for i = #S.fleeing, 1, -1 do
		local m = S.fleeing[i]
		m.wait = m.wait - dt
		if m.wait <= 0 then
			m.life = m.life - dt
			formation.face(m, m.escape, dt)
			-- he turns, gathers speed and does not run quite straight
			m.run = math.min(1, (m.run or 0) + dt * 1.6)
			local way = m.facing + math.sin(S.time * 1.7 + m.seed * 4) * 0.25
			local step = m.speed * (S.tempo or 1) * m.run * dt * math.max(0, math.cos(m.escape - m.facing))
			m.x, m.y = m.x + math.cos(way) * step, m.y + math.sin(way) * step
			m.gait, m.stride = (m.gait or 0) + step * (m.of.horse and 0.55 or 1.05), 9
		end
		local out = m.x < FX0 - 30 or m.x > FX0 + FW + 30 or m.y < FY0 - 30 or m.y > FY0 + FH + 30
		if m.life <= 0 or out then
			sprites.kill(m.spr)
			table.remove(S.fleeing, i)
		else
			local it = m.spr
			if it then
				pose(m.of, m, false, S.time)
				if m.life < 1.2 then it.tint = vmath.vector4(1, 1, 1, m.life / 1.2) end
			end
		end
	end
end

function M.refresh_clock(S)
	local tick = S.tick or 0
	local max = (S.view and S.view.battle_max_ticks) or 4800
	local function mmss(t)
		local s = math.floor(t * 0.05)
		return string.format("%d:%02d", math.floor(s / 60), s % 60)
	end
	gui.set_text(S.clock, mmss(tick) .. " / " .. mmss(max))
end

-- ---------------------------------------------------------------------- news

function M.clear_alerts(S)
	for _, a in ipairs(S.alerts) do kit.delete(a.node) end
	S.alerts = {}
end

-- A line over the field; a click brings the camera to the regiment it is about.
function M.alert(S, text, token, good)
	if S.skipping then return end
	local a = { t = 5.5, token = token }
	a.node = kit.group(S.alert_root, 0, 0)
	local w = 330
	local b = kit.button({ parent = a.node, x = w / 2, y = -15, w = w, h = 27, style = "dark", text = "", on_click = function()
		local u = S.units[token]
		if u then camera.go_to(S, u.x, u.y) end
	end })
	kit.box({ parent = b.node, x = -w / 2 + 5, y = 0, w = 5, h = 21, image = "white", color = good and theme.green or theme.red })
	local t = kit.text({ parent = b.node, x = -w / 2 + 16, y = 1, w = w - 26, h = 18, text = text, color = good and theme.good or theme.rgb(255, 190, 160) })
	kit.fit_text(t, w - 28, 1, 0.6)
	table.insert(S.alerts, 1, a)
	while #S.alerts > 4 do kit.delete(table.remove(S.alerts).node) end
	for i, n in ipairs(S.alerts) do gui.set_position(n.node, v3(0, -(i - 1) * 31)) end
	print("SMOKE:ALERT " .. (good and "good" or "bad"))
end

local function fade_alerts(S, dt)
	for i = #S.alerts, 1, -1 do
		local a = S.alerts[i]
		a.t = a.t - dt
		if a.t <= 0 then
			kit.delete(a.node)
			table.remove(S.alerts, i)
		end
	end
end

-- A regiment has lost heart.
function M.broke(S, u)
	if S.skipping or not (S.view and S.view.phase == "fighting") then return end
	local name = fmt.unit("base:" .. u.type)
	S.hear("cry_rout", u, u.low and 0.9 or 0.6, 0.08)
	if u.low then
		sounds.play("horn_rout", { gain = 0.55 })
		S.alert(F("cl.alert.rout", "%s: they run!", name), u.token)
	else
		S.alert(F("cl.alert.foe_rout", "The enemy runs: %s", name), u.token, true)
	end
end

-- ---------------------------------------------------------------------- panel

function M.refresh_panel(S)
	kit.delete(S.panel_group)
	S.panel_group = kit.group(S.panel_dyn, 0, 0)
	local P = S.panel_group
	local v = S.view
	local ctx = S.ctx or { sides = {}, title = "" }
	gui.set_text(S.title, ctx.title or "")
	kit.set_button(S.menu_btn, { text = T("cl.btn.menu", "Menu") })
	kit.set_button(S.lang_btn, { text = string.upper(require("lua.l10n").lang()) })
	local top = PY + PH - 28
	local phase = v and v.phase or "closed"
	kit.text({ parent = P, x = LEFT, y = top, w = PW - 40, h = 26, font = "heading", scale = 0.72,
		text = T("cl.phase." .. phase, phase) })
	local y = top - 40
	-- the card of a regiment needs the room of the strengths
	if S.plan and S.sel then
		deploy.panel(S, P, LEFT, top - 44, PW - 40)
		y = nil
	end
	for side = 0, y and 1 or -1 do
		local info = ctx.sides[side] or {}
		local t = S.totals[side] or { men = 0, start = 0, morale = 0, n = 0 }
		kit.standard(P, { x = LEFT + 13, y = y - 6, w = 34, country = { key = info.key } })
		local nt = kit.text({ parent = P, x = LEFT + 32, y = y + 6, w = 200, h = 20, text = info.name or "-", scale = 1.15 })
		kit.fit_text(nt, 190, 1.15, 0.6)
		kit.text({ parent = P, x = PX + PW - 20, y = y + 6, w = 120, h = 20, pivot = gui.PIVOT_E, scale = 1.1,
			text = string.format("%s / %s", fmt.int(t.men), fmt.int(t.start)) })
		local frac = t.start > 0 and t.men / t.start or 0
		kit.box({ parent = P, x = LEFT + 32 + (PW - 72) / 2, y = y - 14, w = PW - 72, h = 10, image = "bar", slice = 5, color = theme.track })
		if frac > 0 then
			kit.box({ parent = P, x = LEFT + 32 + (PW - 72) * frac / 2, y = y - 14, w = math.max(10, (PW - 72) * frac), h = 10, image = "bar", slice = 5, color = info.color or theme.gold })
		end
		if t.n > 0 then
			kit.text({ parent = P, x = LEFT + 32, y = y - 32, w = 300, h = 16, scale = 0.88, color = theme.ink_soft,
				text = F("cl.battle.morale", "Average morale %d%% · %d regiments standing", math.floor(t.morale / t.n), t.n) })
		end
		y = y - 70
	end
	if S.plan then
		if y then deploy.panel(S, P, LEFT, y + 6, PW - 40) end
	elseif v and v.phase == "deployment" and ctx.kind == "campaign" then
		kit.text({ parent = P, x = LEFT, y = y, w = PW - 40, h = 18, text = fmt.upper(T("cl.stance.title", "Tactic")), color = theme.ink_faint, scale = 0.85 })
		y = y - 30
		local bw = (PW - 50) / 2
		for i, st in ipairs(STANCES) do
			local col, row = (i - 1) % 2, math.floor((i - 1) / 2)
			kit.button({ parent = P, x = LEFT + bw / 2 + col * (bw + 10), y = y - row * 42, w = bw, h = 34,
				style = S.stance == st and "active" or "normal", text = T("cl.stance." .. st, st),
				on_click = function() M.set_stance(S, st) end })
		end
		y = y - 84
		local d = kit.text({ parent = P, x = LEFT, y = y, w = PW - 40, h = 80, wrap = true, color = theme.ink_soft, scale = 0.92,
			text = T("cl.stance." .. S.stance .. ".desc", "") })
		gui.set_pivot(d, gui.PIVOT_NW)
		gui.set_position(d, v3(LEFT, y + 8))
	elseif v and v.phase == "deployment" then
		local d = kit.text({ parent = P, x = LEFT, y = y, w = PW - 40, h = 60, wrap = true, color = theme.ink_soft,
			text = T("cl.battle.deploy_hint", "The armies are deployed. Give the signal to attack — the regiments follow their orders; morale decides who breaks first.") })
		gui.set_pivot(d, gui.PIVOT_NW)
		gui.set_position(d, v3(LEFT, y + 8))
	elseif v and (v.phase == "report" or v.phase == "finished") then
		local winner = v.winner
		local wtext = (winner == 0 or winner == 1) and F("cl.battle.winner", "Victory: %s", (ctx.sides[winner] or {}).name or "?") or T("cl.battle.draw", "Draw")
		kit.text({ parent = P, x = LEFT, y = y, w = PW - 40, h = 26, text = wtext, scale = 1.3, color = theme.red_dark })
	end
	local commanded = false
	if v and v.phase == "fighting" and S.orders then
		local low
		commanded, low = command.panel(S, P, LEFT, y + 4, PW - 40)
		y = low or y
	end
	if v and (v.phase == "fighting" or v.phase == "report") and not commanded then
		-- every regiment: arm, men, morale, experience
		if v.phase == "report" then y = y - 34 end
		local rows = { [0] = 0, [1] = 0 }
		local cw = (PW - 48) / 2
		for _, u in ipairs(S.order or {}) do
			local n = rows[u.side]
			if n < 13 and y - n * 24 > PY + 122 then
				rows[u.side] = n + 1
				local x, ry = LEFT + u.side * (cw + 8), y - n * 24
				local dim = u.routed and 0.4 or 1
				kit.box({ parent = P, x = x + cw / 2, y = ry, w = cw, h = 22, image = "bar", slice = 7, color = theme.card })
				kit.box({ parent = P, x = x + 13, y = ry, w = 18, h = 18, image = "troop_" .. u.type, color = theme.with_alpha(theme.lighten(u.color, 0.45), dim) })
				kit.text({ parent = P, x = x + 28, y = ry, w = 40, h = 16, scale = 0.92, text = tostring(u.men or 0), color = u.routed and theme.ink_faint or theme.ink })
				if u.routed then
					kit.text({ parent = P, x = x + cw - 8, y = ry, w = 80, h = 16, scale = 0.82, pivot = gui.PIVOT_E, text = T("cl.battle.fled", "fled"), color = theme.red })
				else
					kit.bar(P, x + 62, ry, cw - 90, u.pct / 100, u.pct >= 50 and theme.green or (u.pct >= 25 and theme.gold or theme.red), 8)
					kit.rank(P, x + cw - 14, ry, u.exp, 0.6)
				end
			end
		end
	end
	if S.error and y then
		local e = kit.text({ parent = P, x = LEFT, y = PY + 150, w = PW - 40, h = 40, wrap = true, text = S.error, color = theme.red })
		gui.set_pivot(e, gui.PIVOT_NW)
	end
	-- primary button caption
	local caption, style, icon = T("cl.battle.retry", "Retry"), "primary", "battle"
	if v then
		if v.phase == "planning" then caption, icon = T("cl.battle.confirm_plan", "Confirm the plan"), "check"
		elseif v.phase == "resolving" then caption, style = T("cl.battle.marching", "Marching..."), "disabled"
		elseif v.phase == "deployment" then caption = siege.sallies(S) and T("cl.siege.begin_sally", "Open the gate!") or siege.sally(S) and T("cl.siege.begin_camp", "To arms!") or siege.on(S) and not siege.storms(S) and T("cl.siege.begin", "To the walls!") or T("cl.battle.attack", "Attack!")
		elseif v.phase == "fighting" then caption, style, icon = T("cl.battle.to_result", "To the result"), "normal", "hourglass"
		elseif v.phase == "report" then caption, icon = T("cl.battle.results", "Results"), "glory"
		elseif v.phase == "finished" then caption, icon = T("cl.battle.again", "Fight again"), "battle"
		end
	end
	kit.set_button(S.primary, { text = caption, style = style, icon = icon, enabled = style ~= "disabled" })
	local fighting = v and v.phase == "fighting"
	-- at deployment the panel needs their place
	for _, b in ipairs({ S.pause_btn, S.speed_btns[1], S.speed_btns[2], S.speed_btns[3], S.skip_btn }) do gui.set_enabled(b.node, S.plan == nil) end
	for i, sp in ipairs({ 1, 2, 4 }) do
		kit.set_button(S.speed_btns[i], { style = (S.speed == sp) and "active" or "normal", enabled = fighting == true })
	end
	kit.set_button(S.pause_btn, { style = S.paused and "active" or "normal", enabled = fighting == true })
	kit.set_button(S.skip_btn, { text = T("cl.battle.skip", "Skip"), style = S.skipping and "active" or "normal", enabled = fighting == true })
end

-- ---------------------------------------------------------------------- report

function M.close_modal(S)
	pages.close(S.leaf)
	S.leaf = nil
	kit.delete(S.modal)
	S.modal, S.modal_win = nil, nil
	kit.pop_modal("battle")
end

function M.open_report(S)
	if S.modal then return end
	local v = S.view
	local ctx = S.ctx
	local root = kit.group(S.modal_root, 0, 0)
	S.modal = root
	kit.box({ parent = root, x = 640, y = 360, w = 4000, h = 4000, image = "white", color = theme.overlay })
	local w, h = aftermath.W, aftermath.height(S)
	S.modal_h = h
	sounds.field(nil)
	local win = kit.group(root, 0, 0)
	local go_on = ctx.kind == "campaign" and T("cl.battle.back_to_campaign", "Back to the campaign") or T("cl.btn.continue", "Continue")
	S.leaf = pages.open({ root = root, group = "battle", win = win, w = w, h = h, close_text = T("cl.btn.continue", "Continue"), close_style = "primary", on_close = function() M.finish(S) end })
	local scale = S.leaf.scale
	S.modal_win = win
	kit.panel(win, 0, 0, w, h)
	local winner = v and v.winner
	local mine
	if ctx.kind == "campaign" then
		local cv = S.app.campaign and S.app.campaign.view and S.app.campaign.view.campaign
		local me = cv and cv.player_country
		for side = 0, 1 do
			if ctx.sides[side].country == me then mine = side end
		end
	end
	local title
	if winner == 0 or winner == 1 then
		title = (mine == nil) and F("cl.battle.winner", "Victory: %s", ctx.sides[winner].name)
			or (winner == mine and T("cl.end.victory", "Victory!") or T("cl.end.defeat", "Defeat"))
	else
		title = T("cl.battle.draw", "Draw")
	end
	sounds.play((mine == nil or winner == mine) and "victory" or "defeat", { gain = 0.8 })
	kit.icon(win, -w / 2 + 46, h / 2 - 42, 40, (winner == mine) and "glory" or "battle")
	local head = kit.text({ parent = win, x = -w / 2 + 74, y = h / 2 - 42, w = 440, h = 34, font = "heading", scale = 0.95, text = title })
	kit.fit_text(head, 440, 0.95, 0.5)
	kit.text({ parent = win, x = w / 2 - 28, y = h / 2 - 42, w = 520, h = 20, pivot = gui.PIVOT_E, color = theme.ink_soft,
		text = F("cl.battle.reason", "Outcome: %s", T("cl.battle.end." .. tostring(v and v.end_reason), tostring(v and v.end_reason))) })
	aftermath.draw(S, win, h)
	if not kit.view.tall then kit.button({ id = "continue", parent = win, x = 0, y = -h / 2 + 36, w = 300, h = 44, text = go_on, style = "primary", group = "battle", scale = 1.1,
		on_click = function() M.finish(S) end }) end
	kit.pop_in(win, 0.22, scale)
	kit.fade_in(root, 0.18)
	kit.push_modal("battle")
end

function M.finish(S)
	M.close_modal(S)
	local v = S.view
	if v and v.phase == "report" then
		if not submit(S, "accept_report") then
			M.refresh_panel(S)
			return
		end
	end
	if S.ctx.kind == "campaign" then
		if S.ctx.on_done then S.ctx.on_done() end
		return
	end
	M.refresh_panel(S)
end

-- ---------------------------------------------------------------------- update

local function advance(S, dt)
	local v = S.view
	if not v then return end
	if v.phase == "resolving" then
		local p = S.gateway:advance(1)
		if p then
			query(S)
			M.refresh_frame(S)
			M.refresh_panel(S)
		end
		return
	end
	if v.phase == "fighting" then
		if S.paused then return end
		local steps
		if S.skipping then
			steps = 200
		else
			S.acc = S.acc + dt * 20 * S.speed
			steps = math.min(24 * S.speed, math.floor(S.acc))
			S.acc = S.acc - math.floor(S.acc)
		end
		if steps > 0 then
			local p, err = S.gateway:advance(steps)
			if not p then
				S.error = tostring(err)
				M.refresh_panel(S)
				return
			end
			v.battle_tick = p.battle_tick
			if p.phase ~= "fighting" then
				S.skipping = false
				query(S)
				S.refresh()
				print(string.format("SMOKE:BATTLE_DONE phase=%s winner=%s checksum=%s", tostring(S.view.phase), tostring(S.view.winner), tostring(S.view.checksum)))
				if S.view.phase == "report" then M.open_report(S) end
				return
			end
		end
		M.refresh_frame(S)
		S.panel_timer = (S.panel_timer or 0) + dt
		if S.panel_timer > 0.25 then
			S.panel_timer = 0
			command.load(S)
			M.refresh_panel(S)
			command.draw(S)
			cards.draw(S)
		end
	end
end

-- Stops the battle and lets it go on; the space bar and the button.
function M.pause(S)
	if not (S.view and S.view.phase == "fighting") or S.skipping then return false end
	command.pause(S, not S.paused)
	return true
end

-- The pointer on the field while the army is drawn up or fights; see hud.gui_script and hand.lua.
-- btn: "left" (also a finger), "right" or "middle".
function M.press(S, x, y, btn, shift)
	if S.modal or not S.view then return false end
	if deploy.press(S, x, y, btn, shift) or command.press(S, x, y, btn, shift) then return true end
	-- nobody to command: the hand moves the field
	if not S.on_field(x, y) then return false end
	S.held = { mode = "pan", x = x, y = y, lx = x, ly = y }
	return true
end
function M.drag(S, x, y) hand.drag(S, x, y) end
-- Who is under the mouse: his name and strength beside the pointer.
function M.hover(S, x, y)
	S.mouse, S.mouse_t = { x, y }, 0
	local u
	if not S.modal and S.view and S.units then
		local mx, my, px, py = S.to_field(x, y)
		u = mx and deploy.unit_at(S, mx, my, px, py) or nil
	end
	if u == S.pointed and not u then return end
	if u ~= S.pointed then
		kit.delete(S.label)
		S.pointed, S.label = u, nil
		if u then
			S.label = kit.group(S.hand_root, 0, 0)
			local text = fmt.unit("base:" .. u.type) .. " · " .. F("cl.deploy.men", "%d men", u.men or 0)
			kit.box({ parent = S.label, x = 0, y = 0, w = 230, h = 24, image = "white", color = theme.rgb(24, 14, 8, 0.86) })
			local t = kit.text({ parent = S.label, x = 0, y = 1, w = 220, h = 18, pivot = gui.PIVOT_CENTER, text = text, color = u.low and theme.cream or theme.rgb(255, 190, 160) })
			kit.fit_text(t, 220, 1, 0.6)
		end
	end
	if S.label then gui.set_position(S.label, v3(math.max(S.win.x0 + 118, math.min(S.win.x1 - 118, x)), y + 30)) end
end
function M.release(S, x, y, moved) if S.held and S.held.by then hand.release(S, x, y, moved) else S.held = nil end end
function M.cancel(S)
	hand.cancel(S)
	if S.drag then
		S.drag = nil
		S.refresh()
	end
end
function M.escape(S) return deploy.escape(S) or command.escape(S) end
function M.zoom(S, x, y, factor, smooth) if not S.modal and S.view and S.on_field(x, y) then
		camera.zoom(S, x, y, factor, smooth)
		if smooth then print(string.format("SMOKE:ZOOM %.2f", S.goal.z)) end
	end
end
function M.pan(S, dx, dy) if not S.modal and S.view then camera.pan(S, dx, dy) end end

-- Keys: the arrows and WASD move the camera, the others are in command.lua and deploy.lua.
local PAN = { left = true, right = true, up = true, down = true }
function M.key(S, name, pressed, released, shift)
	if S.modal then return false end
	if PAN[name] then
		S.keys[name] = not released or nil
		return true
	end
	return pressed and (deploy.key(S, name) or command.key(S, name, shift)) or false
end

function M.update(S, dt)
	-- the engine cuts long frames short; by the clock a battle keeps its pace on a slow phone too
	local now = socket.gettime()
	dt = math.max(dt, math.min(0.2, now - (S.clock_at or now)))
	S.clock_at = now
	if dt <= 0 then return end  -- two frames within one tick of the clock: speeds are divided by dt
	S.wall = (S.wall or 0) + dt
	hand.tick(dt)
	advance(S, dt)
	camera.update(S, math.min(dt, 0.05))
	if S.zoomed then
		-- lines and banners take their size from the distance of the camera
		S.zoomed = false
		deploy.draw(S)
		command.draw(S)
		if S.paused then for _, u in ipairs(S.order or {}) do M.set_banner(S, u) end end
	end
	if S.view then animate(S, dt) end
	fade_alerts(S, dt)
	fade_pings(S, dt)
	-- the regiments go on under a mouse that rests
	S.mouse_t = (S.mouse_t or 0) + dt
	if S.mouse and S.mouse_t > 0.25 then M.hover(S, S.mouse[1], S.mouse[2]) end
	if not S.modal then listen(S) end
end

return M
