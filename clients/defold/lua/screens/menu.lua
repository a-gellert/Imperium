-- screens/menu.lua — the first screen: Continue, New game, Settings, Load, Exit. "New game" is a page of
-- its own (screens/newgame.lua); saves and settings are windows (screens/overlay.lua).

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")
local fmt = require("lua.ui.fmt")
local l10n = require("lua.l10n")
local saves = require("lua.saves")
local mods = require("lua.mods")
local newgame = require("lua.screens.newgame")
local tips = require("lua.ui.tips")

local M = {}
local T, F = fmt.t, fmt.f

function M.new(app)
	local S = { app = app, page = "main" }
	S.root = kit.layer()
	S.bg = kit.box({ parent = S.root, x = 640, y = 360, w = 1280, h = 720, image = "title_bg" })
	gui.set_scale(S.bg, vmath.vector3(-1, 1, 1))  -- the temple stands on the right, beside the buttons
	S.shade = kit.box({ parent = S.root, x = 640, y = 360, w = 1280, h = 720, image = "vignette", slice = 24, color = theme.white })
	S.dim = kit.box({ parent = S.root, x = 640, y = 360, w = 4000, h = 4000, image = "white", color = theme.overlay })
	S.dyn = kit.layer(S.root)
	S.tip_root = kit.layer(S.root)
	S.refresh = function() M.refresh(S) end
	S.go = function(page)
		S.page = page
		if page == "new" then newgame.open(S) end
		M.refresh(S)
	end
	gui.set_enabled(S.root, false)
	return S
end

function M.show(S, on)
	gui.set_enabled(S.root, on)
	S.page = "main"
	if on then M.refresh(S) end
end

-- What "Continue" goes on with, in a line: country, campaign, turn.
local function last_game(meta)
	local country = meta.country and fmt.country({ key = meta.country }) or nil
	local title = T("cl.camp." .. meta.scenario, meta.scenario)
	if not country then return title .. " · " .. F("cl.slots.turn1", "Turn %d", meta.season or 1) end
	return F("cl.menu.last", "%s · %s · turn %d", country, title, meta.season or 1)
end

local function draw_main(S, G)
	local app, v = S.app, kit.view
	if v.tall then
		kit.anchor(G, 306, 380, 640, 360, math.min(v.w / 520, v.h / 700, 1.45))
	elseif v.touch then kit.anchor(G, 640, 360, 640, 360, math.min(v.k, v.w / 1220, v.h / 640)) end
	kit.text({ parent = G, x = 99, y = 608, w = 700, h = 90, font = "heading", scale = 2.6, text = "IMPERIUM", color = theme.rgb(50, 16, 8, 0.85) })
	local title = kit.text({ parent = G, x = 96, y = 612, w = 700, h = 90, font = "heading", scale = 2.6, text = "IMPERIUM", color = theme.gold_soft })
	kit.fade_in(title, 0.5)
	local tag = kit.text({ parent = G, x = 100, y = 545, w = 700, h = 26, scale = 0.72, color = theme.rgb(62, 22, 12),
		font = "heading", text = T("cl.menu.tagline", "Powers of the ancient world. Lead your people to glory.") })
	if v.tall then kit.fit_text(tag, 420, 0.72, 0.4) end
	local last = saves.latest()
	local meta = last and saves.info(last)
	local y, step = 476, 70
	local function item(id, icon, text, style, on, enabled)
		local b = kit.button({ id = id, parent = G, x = 306, y = y, w = 420, h = 60, icon = icon, scale = 1.35, style = style, text = text, on_click = on, enabled = enabled })
		y = y - step
		return b
	end
	local go_on = item("continue", "hourglass", T("cl.btn.continue", "Continue"), "primary", function() app:load_game(last) end, last ~= nil)
	if meta then
		gui.set_position(go_on.label, kit.v3(go_on.text_x, 12))
		local line = kit.text({ parent = go_on.node, x = go_on.text_x, y = -15, w = 350, h = 18, pivot = gui.PIVOT_CENTER, color = theme.gold_soft, text = last_game(meta) })
		kit.fit_text(line, 350, 1, 0.6)
	end
	item("new", "glory", T("cl.menu.new", "New game"), last and "normal" or "primary", function() S.go("new") end)
	item("settings", "globe", T("cl.menu.settings", "Settings"), "normal", function() app:open_overlay("settings") end)
	item("load", "save", T("cl.menu.load", "Load"), "normal", function() app:open_overlay("load") end, saves.any())
	local list, on = mods.list(), 0
	for _, m in ipairs(list) do on = on + (m.on and 1 or 0) end
	item("mods", "reform", #list > 0 and F("cl.menu.mods_on", "Mods: %d of %d", on, #list) or T("cl.menu.mods", "Mods"), "normal", function() app:open_overlay("mods") end)
	item("exit", "cross", T("cl.menu.exit", "Exit"), "dark", function() app:exit() end)
	if not v.touch then
		kit.text({ parent = G, x = 1270, y = 16, w = 400, h = 16, pivot = gui.PIVOT_E, scale = 0.8, color = theme.rgb(250, 230, 200, 0.7), text = "v0.4 · " .. l10n.lang() })
	end
end

-- The explanation under the cursor or the finger; returns true when there is one.
function M.tip_at(S, x, y)
	local zone = kit.tip_at(x, y)
	if zone ~= S.tip_zone then
		kit.delete(S.tip_note)
		S.tip_note, S.tip_zone = zone and tips.draw(S.tip_root, zone, x, y) or nil, zone
	end
	return zone ~= nil
end

function M.refresh(S)
	kit.delete(S.tip_note)
	S.tip_note, S.tip_zone = nil, nil
	kit.delete(S.group)
	S.group = kit.group(S.dyn, 0, 0)
	local v = kit.view
	local cover = math.max(v.w / 1280, v.h / 720)
	gui.set_size(S.bg, vmath.vector3(1280 * cover, 720 * cover, 0))
	gui.set_size(S.shade, vmath.vector3(v.w + 2, v.h + 2, 0))
	gui.set_enabled(S.dim, S.page == "new")
	if S.page == "new" then newgame.draw(S, S.group) else draw_main(S, S.group) end
end

-- Keyboard: Enter goes on or starts, Left/Right turn the campaigns over, Esc goes back.
function M.key(S, what)
	if S.page == "new" then
		if what == "back" then S.go("main")
		elseif what == "enter" then newgame.start(S)
		elseif what == "left" then newgame.step(S, -1)
		elseif what == "right" then newgame.step(S, 1) end
	elseif what == "enter" then
		local last = saves.latest()
		if last then S.app:load_game(last) else S.go("new") end
	end
end

-- The pointer beside the buttons: a swipe turns the page, a click on the map chooses a power.
function M.release(S, x, y, p)
	if S.page ~= "new" then return end
	local dx, dy = x - p.x0, y - p.y0
	if math.abs(dx) > 90 and math.abs(dx) > 2 * math.abs(dy) then newgame.step(S, dx < 0 and 1 or -1)
	elseif not p.moved then newgame.click(S, x, y) end
end

return M
