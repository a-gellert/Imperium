-- screens/battle.lua — tactical battle viewer: the "Two Fords" skirmish and campaign battles.
-- The core runs the battle (TacticsCore inside the session); this screen sends the plan and
-- phase commands, advances ticks in real time and draws the frame: formation blocks, unit-type
-- banners with strength and morale, both sides' totals, and the result window.

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")
local fmt = require("lua.ui.fmt")

local M = {}

local T, F = fmt.t, fmt.f
local function v3(x, y) return vmath.vector3(x, y, 0) end

local FIELD_W_MM, FIELD_H_MM = 360000, 240000
local FW, FH = 880, 587
local FX0 = theme.MAP_X
local FY0 = theme.MAP_Y + math.floor((theme.MAP_H - FH) / 2)
local PX_PER_MM = FW / FIELD_W_MM

local FORMATION_EXTENT = {
	[0] = { hw = 20000, hd = 4000 },  -- line 40x8 m
	[1] = { hw = 8000, hd = 10000 },  -- column 16x20 m
	[2] = { hw = 18000, hd = 5000 },  -- phalanx 36x10 m
}

local function mm_to_px(x, y) return FX0 + x * PX_PER_MM, FY0 + y * PX_PER_MM end

function M.new(app)
	local S = { app = app, gateway = app.gateway }
	S.root = kit.layer()
	S.field_root = kit.layer(S.root)
	S.unit_root = kit.layer(S.root)
	S.label_root = kit.layer(S.root)
	S.chrome_root = kit.layer(S.root)
	S.panel_dyn = kit.layer(S.root)
	S.modal_root = kit.layer(S.root)

	kit.box({ parent = S.field_root, x = FX0 + FW / 2, y = FY0 + FH / 2, w = FW + 8, h = FH + 8, image = "panel_dark", slice = 18 })
	kit.box({ parent = S.field_root, x = FX0 + FW / 2, y = FY0 + FH / 2, w = FW, h = FH, image = "field", texture = "battle" })
	S.river_root = kit.group(S.field_root, 0, 0)

	kit.panel(S.chrome_root, theme.PANEL_X + theme.PANEL_W / 2, theme.PANEL_Y + theme.PANEL_H / 2, theme.PANEL_W, theme.PANEL_H)
	local top_y = theme.TOP_Y + theme.TOP_H / 2
	kit.box({ parent = S.chrome_root, x = 640, y = top_y, w = 1272, h = theme.TOP_H - 4, image = "panel_dark", slice = 18 })
	kit.icon(S.chrome_root, 30, top_y, 34, "battle")
	S.title = kit.text({ parent = S.chrome_root, x = 54, y = top_y + 1, w = 700, h = 30, font = "heading", scale = 0.75, color = theme.gold_soft })
	S.clock = kit.text({ parent = S.chrome_root, x = 980, y = top_y, w = 160, h = 22, scale = 1.15, color = theme.cream, pivot = gui.PIVOT_E })
	kit.icon(S.chrome_root, 1000, top_y, 26, "hourglass")
	S.lang_btn = kit.button({ parent = S.chrome_root, x = 1068, y = top_y, w = 64, h = 40, text = "EN", style = "dark",
		on_click = function() app:toggle_language() end })
	S.menu_btn = kit.button({ parent = S.chrome_root, x = 1184, y = top_y, w = 160, h = 40, icon = "menu", text = T("cl.btn.menu", "Menu"), style = "dark",
		on_click = function() app:open_menu() end })

	local px = theme.PANEL_X + theme.PANEL_W / 2
	S.primary = kit.button({ parent = S.chrome_root, x = px, y = theme.PANEL_Y + 34, w = theme.PANEL_W - 28, h = 50, style = "primary", scale = 1.2,
		icon = "battle", text = "", on_click = function() M.primary(S) end })
	S.speed_btns = {}
	for i, sp in ipairs({ 1, 2, 4 }) do
		S.speed_btns[i] = kit.button({ parent = S.chrome_root, x = theme.PANEL_X + 30 + (i - 1) * 76 + 36, y = theme.PANEL_Y + 92, w = 70, h = 32,
			text = "x" .. sp, on_click = function()
				S.speed = sp
				M.refresh_panel(S)
			end })
	end
	S.skip_btn = kit.button({ parent = S.chrome_root, x = theme.PANEL_X + theme.PANEL_W - 70, y = theme.PANEL_Y + 92, w = 110, h = 32,
		text = T("cl.battle.skip", "Skip"), on_click = function()
			S.skipping = true
			M.refresh_panel(S)
		end })
	gui.set_enabled(S.root, false)
	return S
end

function M.show(S, on) gui.set_enabled(S.root, on) end

local function clear_units(S)
	kit.delete(S.units_group)
	kit.delete(S.labels_group)
	S.units_group = kit.group(S.unit_root, 0, 0)
	S.labels_group = kit.group(S.label_root, 0, 0)
	S.units = {}
end

local function draw_rivers(S, rivers)
	kit.delete(S.river_root)
	S.river_root = kit.group(S.field_root, 0, 0)
	for _, r in ipairs(rivers or {}) do
		local _, y = mm_to_px(0, r.y_mm)
		kit.box({ parent = S.river_root, x = FX0 + FW / 2, y = y, w = FW, h = 18, image = "water", texture = "battle" })
		for _, fd in ipairs(r.fords or {}) do
			local x0 = mm_to_px(fd.x_min_mm, 0)
			local x1 = mm_to_px(fd.x_max_mm, 0)
			kit.box({ parent = S.river_root, x = (x0 + x1) / 2, y = y, w = x1 - x0, h = 22, image = "ford", texture = "battle" })
		end
	end
end

-- Common reset; `ctx` = { kind = "skirmish"|"campaign", title, sides = {[0]={name,color},[1]=...}, types = {token=unit}, colors = {token=color}, on_done }
local function reset(S, ctx)
	S.ctx = ctx
	S.skipping = false
	S.speed = 2
	S.acc = 0
	S.initial = {}
	S.totals = { [0] = { men = 0, start = 0, morale = 0, n = 0 }, [1] = { men = 0, start = 0, morale = 0, n = 0 } }
	S.report_shown = false
	S.stance = "standard"
	S.cam_dx = 0
	clear_units(S)
	M.close_modal(S)
end

function M.open_skirmish(S)
	local g = S.gateway
	g:close()
	local data = sys.load_resource("/data/two_fords.json")
	local scenario = data and json.decode(data) or {}
	local types = {}
	for _, r in ipairs(scenario.regiments or {}) do types[r.token] = r.type end
	reset(S, {
		kind = "skirmish",
		title = T("cl.skirmish.title", "Two Fords"),
		sides = {
			[0] = { name = fmt.country({ key = "rome", name_key = "country.rome" }), color = theme.COUNTRY.rome },
			[1] = { name = fmt.country({ key = "samnium", name_key = "country.samnium" }), color = theme.COUNTRY.samnium },
		},
		types = types,
		colors = {},
	})
	draw_rivers(S, scenario.field and scenario.field.rivers)
	if not g:is_available() or not data then
		S.view = nil
		M.refresh_panel(S)
		return
	end
	local view, err = g:open("two_fords", { scenario_json = data, variant = "east_reserve", seed = 42, session_id = "s7" })
	if not view then
		S.view = nil
		S.error = tostring(err)
		M.refresh_panel(S)
		return
	end
	S.view = view
	S.app.store:apply(view.revision, view, "two_fords")
	M.refresh_frame(S)
	M.refresh_panel(S)
end

-- Campaign battle: the session is in Deployment; `cv` is the campaign view before the battle.
function M.open_campaign(S, cv, on_done)
	local reg_country, reg_type = {}, {}
	for _, a in ipairs(cv.armies or {}) do
		for _, r in ipairs(a.regiments or {}) do
			reg_country[r.id] = a.country
			reg_type[r.id] = fmt.unit_suffix(r.unit_key)
		end
	end
	local countries = {}
	for _, c in ipairs(cv.countries or {}) do countries[c.id] = c end
	-- strengths before the battle, so that losses are right even when it was saved half-way
	local men_before = {}
	for _, a in ipairs(cv.armies or {}) do
		for _, r in ipairs(a.regiments or {}) do men_before[r.id] = r.men end
	end
	reset(S, { kind = "campaign", types = reg_type, colors = {}, on_done = on_done, sides = { [0] = {}, [1] = {} } })
	S.initial = men_before
	draw_rivers(S, nil)
	S.view = S.gateway:query()
	-- side identities from the first frame: the lead country of each side
	local flat = S.gateway:frame()
	if flat then
		-- campaign armies deploy from the left edge; centre the camera on them horizontally
		local minx, maxx = nil, nil
		local j = 4
		for _ = 1, flat[3] do
			local x = flat[j + 1]
			minx = math.min(minx or x, x)
			maxx = math.max(maxx or x, x)
			j = j + 10
		end
		if minx then S.cam_dx = math.floor(FIELD_W_MM / 2 - (minx + maxx) / 2) end
		local idx = 4
		for _ = 1, flat[3] do
			local token, side = flat[idx], flat[idx + 5]
			local c = countries[reg_country[token]]
			if c then
				S.ctx.colors[token] = theme.country_color(c)
				if not S.ctx.sides[side].name then
					S.ctx.sides[side] = { name = fmt.country(c), color = theme.country_color(c), country = c.id }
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
	M.refresh_frame(S)
	M.refresh_panel(S)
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
	if not v then
		if S.ctx and S.ctx.kind == "skirmish" then M.open_skirmish(S) end
		return
	end
	if v.phase == "planning" then
		submit(S, "commit_orders")
	elseif v.phase == "deployment" then
		if S.ctx.kind == "campaign" and S.stance ~= "standard" then
			if submit(S, "commit_plan", { stance = S.stance }) then
				print("SMOKE:STANCE " .. tostring(S.view and S.view.campaign and S.view.campaign.battle_stance))
			end
		else
			submit(S, "commit_plan")
		end
	elseif v.phase == "fighting" then
		S.skipping = true
	elseif v.phase == "report" then
		M.open_report(S)
	elseif v.phase == "finished" or (S.ctx.kind == "campaign") then
		if S.ctx.kind == "skirmish" then M.open_skirmish(S) end
	end
	M.refresh_panel(S)
end

local STANCES = { "standard", "attack", "hold", "flank" }
M.STANCES = STANCES

-- Player's tactic for a campaign battle; sent with commit_plan.
function M.set_stance(S, stance)
	local v = S.view
	if not v or v.phase ~= "deployment" or not S.ctx or S.ctx.kind ~= "campaign" then return end
	S.stance = stance
	M.refresh_panel(S)
end

function M.set_plan(S, variant)
	local v = S.view
	if S.ctx and S.ctx.kind == "campaign" then
		M.set_stance(S, variant == "west_advance" and "attack" or "hold")
		return
	end
	if not v or v.phase ~= "planning" or v.variant == variant then return end
	submit(S, "set_plan", { variant = variant })
	M.refresh_panel(S)
end

-- ---------------------------------------------------------------------- frame

function M.refresh_frame(S)
	local flat = S.gateway:frame()
	if not flat then return end
	local tick, finished, count = flat[1], flat[2], flat[3]
	S.tick = tick
	local totals = { [0] = { men = 0, start = 0, morale = 0, n = 0 }, [1] = { men = 0, start = 0, morale = 0, n = 0 } }
	local idx = 4
	for _ = 1, count do
		local token = flat[idx]
		local x, y, heading = flat[idx + 1], flat[idx + 2], flat[idx + 3]
		local formation, side, status = flat[idx + 4], flat[idx + 5], flat[idx + 6]
		local men, morale, flags = flat[idx + 7], flat[idx + 8], flat[idx + 9]
		idx = idx + 10
		if S.initial[token] == nil then S.initial[token] = men end
		local u = S.units[token]
		local side_info = S.ctx.sides[side] or {}
		local base = S.ctx.colors[token] or side_info.color or theme.COUNTRY.rome
		if not u then
			u = {}
			u.block = kit.box({ parent = S.units_group, x = 0, y = 0, w = 10, h = 10, image = "unit", texture = "battle", color = base })
			u.tag = kit.group(S.labels_group, 0, 0)
			u.tag_bg = kit.box({ parent = u.tag, x = 0, y = 0, w = 58, h = 20, image = "bar", slice = 8, color = theme.rgb(30, 20, 12, 0.72) })
			u.icon = kit.icon(u.tag, -17, 0, 18, S.ctx.types[token] or "spearmen")
			u.men = kit.text({ parent = u.tag, x = -6, y = 1, w = 40, h = 14, text = "", scale = 0.8, color = theme.cream })
			u.morale_bg = kit.box({ parent = u.tag, x = 0, y = -13, w = 48, h = 5, image = "white", color = theme.rgb(30, 20, 12, 0.7) })
			u.morale = kit.box({ parent = u.tag, x = -24, y = -13, w = 48, h = 5, image = "white", color = theme.gold, pivot = gui.PIVOT_W })
			S.units[token] = u
		end
		local ext = FORMATION_EXTENT[formation] or FORMATION_EXTENT[0]
		local px, py = mm_to_px(x + (S.cam_dx or 0), y)
		px = math.max(FX0 + 16, math.min(FX0 + FW - 16, px))
		gui.set_position(u.block, v3(px, py))
		gui.set_size(u.block, v3(math.max(10, ext.hw * 2 * PX_PER_MM), math.max(8, ext.hd * 2 * PX_PER_MM)))
		gui.set_rotation(u.block, vmath.vector3(0, 0, heading / 1000 - 90))
		local in_contact = (flags % 2) == 1
		local color = base
		if status == 1 then
			color = theme.rgb(140, 132, 120, 0.55)
		elseif in_contact then
			color = theme.lighten(base, 0.25)
		end
		gui.set_color(u.block, color)
		local tag_y = py + (side == 0 and -22 or 22)
		gui.set_position(u.tag, v3(px, tag_y))
		gui.set_text(u.men, tostring(men))
		local morale_pct = math.max(0, math.min(100, math.floor((morale + 500) / 1000)))
		gui.set_size(u.morale, v3(48 * morale_pct / 100, 5))
		gui.set_color(u.morale, morale_pct >= 50 and theme.rgb(120, 200, 90) or (morale_pct >= 25 and theme.gold or theme.rgb(230, 90, 60)))
		gui.set_color(u.tag_bg, status == 1 and theme.rgb(60, 60, 60, 0.5) or theme.rgb(30, 20, 12, 0.72))
		local t = totals[side]
		if t then
			t.start = t.start + (S.initial[token] or men)
			if status == 0 then
				t.men = t.men + men
				t.morale = t.morale + morale_pct
				t.n = t.n + 1
			end
		end
	end
	S.totals = totals
	S.finished_frame = finished == 1
	M.refresh_clock(S)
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

-- ---------------------------------------------------------------------- panel

local PX, PW = theme.PANEL_X, theme.PANEL_W
local LEFT = PX + 20

function M.refresh_panel(S)
	kit.delete(S.panel_group)
	S.panel_group = kit.group(S.panel_dyn, 0, 0)
	local P = S.panel_group
	local v = S.view
	local ctx = S.ctx or { sides = {}, kind = "skirmish", title = "" }
	gui.set_text(S.title, ctx.title or "")
	kit.set_button(S.menu_btn, { text = T("cl.btn.menu", "Menu") })
	kit.set_button(S.lang_btn, { text = string.upper(require("lua.l10n").lang()) })
	local top = theme.PANEL_Y + theme.PANEL_H - 28
	local phase = v and v.phase or "closed"
	kit.text({ parent = P, x = LEFT, y = top, w = PW - 40, h = 26, font = "heading", scale = 0.72,
		text = T("cl.phase." .. phase, phase) })
	local y = top - 40
	for side = 0, 1 do
		local info = ctx.sides[side] or {}
		local t = S.totals[side] or { men = 0, start = 0, morale = 0, n = 0 }
		kit.box({ parent = P, x = LEFT + 12, y = y, w = 24, h = 28, image = "shield", color = info.color or theme.white })
		local nt = kit.text({ parent = P, x = LEFT + 32, y = y + 6, w = 200, h = 20, text = info.name or "-", scale = 1.15 })
		kit.fit_text(nt, 190, 1.15, 0.6)
		kit.text({ parent = P, x = PX + PW - 20, y = y + 6, w = 120, h = 20, pivot = gui.PIVOT_E, scale = 1.1,
			text = string.format("%s / %s", fmt.int(t.men), fmt.int(t.start)) })
		local frac = t.start > 0 and t.men / t.start or 0
		kit.box({ parent = P, x = LEFT + 32 + (PW - 72) / 2, y = y - 14, w = PW - 72, h = 10, image = "bar", slice = 5, color = theme.rgb(120, 100, 76, 0.35) })
		if frac > 0 then
			kit.box({ parent = P, x = LEFT + 32 + (PW - 72) * frac / 2, y = y - 14, w = math.max(10, (PW - 72) * frac), h = 10, image = "bar", slice = 5, color = info.color or theme.gold })
		end
		if t.n > 0 then
			kit.text({ parent = P, x = LEFT + 32, y = y - 32, w = 300, h = 16, scale = 0.88, color = theme.ink_soft,
				text = F("cl.battle.morale", "Average morale %d%% · %d regiments standing", math.floor(t.morale / t.n), t.n) })
		end
		y = y - 70
	end
	if ctx.kind == "skirmish" and v and v.phase == "planning" then
		kit.text({ parent = P, x = LEFT, y = y, w = PW - 40, h = 18, text = string.upper(T("cl.battle.plan", "Battle plan")), color = theme.ink_faint, scale = 0.85 })
		y = y - 30
		for _, variant in ipairs({ "west_advance", "east_reserve" }) do
			local active = v.variant == variant
			kit.button({ parent = P, x = PX + PW / 2, y = y, w = PW - 40, h = 34, style = active and "active" or "normal",
				text = T("cl.plan." .. variant, variant), on_click = function() M.set_plan(S, variant) end })
			y = y - 26
			local d = kit.text({ parent = P, x = LEFT, y = y, w = PW - 40, h = 34, wrap = true, scale = 0.85, color = theme.ink_soft,
				text = T("cl.plan." .. variant .. ".desc", "") })
			gui.set_pivot(d, gui.PIVOT_NW)
			gui.set_position(d, v3(LEFT, y + 8))
			y = y - 40
		end
	elseif v and v.phase == "deployment" and ctx.kind == "campaign" then
		kit.text({ parent = P, x = LEFT, y = y, w = PW - 40, h = 18, text = string.upper(T("cl.stance.title", "Tactic")), color = theme.ink_faint, scale = 0.85 })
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
	if S.error then
		local e = kit.text({ parent = P, x = LEFT, y = theme.PANEL_Y + 150, w = PW - 40, h = 40, wrap = true, text = S.error, color = theme.red })
		gui.set_pivot(e, gui.PIVOT_NW)
	end
	-- primary button caption
	local caption, style, icon = T("cl.battle.retry", "Retry"), "primary", "battle"
	if v then
		if v.phase == "planning" then caption, icon = T("cl.battle.confirm_plan", "Confirm the plan"), "check"
		elseif v.phase == "resolving" then caption, style = T("cl.battle.marching", "Marching..."), "disabled"
		elseif v.phase == "deployment" then caption = T("cl.battle.attack", "Attack!")
		elseif v.phase == "fighting" then caption, style, icon = T("cl.battle.to_result", "To the result"), "normal", "hourglass"
		elseif v.phase == "report" then caption, icon = T("cl.battle.results", "Results"), "glory"
		elseif v.phase == "finished" then caption, icon = T("cl.battle.again", "Fight again"), "battle"
		end
	end
	kit.set_button(S.primary, { text = caption, style = style, icon = icon, enabled = style ~= "disabled" })
	local fighting = v and v.phase == "fighting"
	for i, sp in ipairs({ 1, 2, 4 }) do
		kit.set_button(S.speed_btns[i], { style = (S.speed == sp) and "active" or "normal", enabled = fighting == true })
	end
	kit.set_button(S.skip_btn, { text = T("cl.battle.skip", "Skip"), style = S.skipping and "active" or "normal", enabled = fighting == true })
end

-- ---------------------------------------------------------------------- report

function M.close_modal(S)
	kit.delete(S.modal)
	S.modal = nil
	kit.pop_modal("battle")
end

function M.open_report(S)
	if S.modal then return end
	local v = S.view
	local ctx = S.ctx
	local root = kit.group(S.modal_root, 0, 0)
	S.modal = root
	kit.box({ parent = root, x = 640, y = 360, w = 1280, h = 720, image = "white", color = theme.overlay })
	local win = kit.group(root, 640, 360)
	kit.panel(win, 0, 0, 560, 360)
	local winner = v and v.winner
	local mine = ctx.kind == "skirmish" and 0 or nil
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
	kit.icon(win, -240, 140, 40, (winner == mine) and "glory" or "battle")
	kit.text({ parent = win, x = -212, y = 140, w = 440, h = 34, font = "heading", scale = 1.0, text = title })
	kit.text({ parent = win, x = -250, y = 96, w = 500, h = 20, color = theme.ink_soft,
		text = F("cl.battle.reason", "Outcome: %s", T("cl.battle.end." .. tostring(v and v.end_reason), tostring(v and v.end_reason))) })
	local y = 50
	for side = 0, 1 do
		local t = S.totals[side]
		local info = ctx.sides[side]
		kit.box({ parent = win, x = -236, y = y, w = 24, h = 28, image = "shield", color = info.color })
		kit.text({ parent = win, x = -216, y = y, w = 220, h = 20, text = info.name, scale = 1.15 })
		kit.text({ parent = win, x = 250, y = y, w = 240, h = 20, pivot = gui.PIVOT_E,
			text = F("cl.battle.losses", "lost %s of %s", fmt.int(t.start - t.men), fmt.int(t.start)), color = theme.red_dark })
		y = y - 44
	end
	kit.text({ parent = win, x = -250, y = y, w = 500, h = 20, color = theme.ink_faint, scale = 0.85,
		text = F("cl.battle.checksum", "Battle checksum %s", tostring(v and v.checksum)) })
	local label = ctx.kind == "campaign" and T("cl.battle.back_to_campaign", "Back to the campaign") or T("cl.btn.continue", "Continue")
	kit.button({ parent = win, x = 0, y = -130, w = 300, h = 46, text = label, style = "primary", group = "battle", scale = 1.1,
		on_click = function() M.finish(S) end })
	kit.pop_in(win, 0.22)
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

function M.update(S, dt)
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
				M.refresh_frame(S)
				M.refresh_panel(S)
				print(string.format("SMOKE:BATTLE_DONE phase=%s winner=%s checksum=%s", tostring(S.view.phase), tostring(S.view.winner), tostring(S.view.checksum)))
				if S.view.phase == "report" then M.open_report(S) end
				return
			end
		end
		M.refresh_frame(S)
		S.panel_timer = (S.panel_timer or 0) + dt
		if S.panel_timer > 0.25 then
			S.panel_timer = 0
			M.refresh_panel(S)
		end
	end
end

return M
