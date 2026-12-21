-- screens/menu.lua — title screen: continue / new campaign / small campaign / skirmish,
-- language switch and a short "how to play" card.

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")
local fmt = require("lua.ui.fmt")
local l10n = require("lua.l10n")

local M = {}
local T, F = fmt.t, fmt.f

function M.new(app)
	local S = { app = app }
	S.root = kit.layer()
	kit.box({ parent = S.root, x = 640, y = 360, w = 1280, h = 720, image = "title_bg" })
	kit.box({ parent = S.root, x = 640, y = 360, w = 1280, h = 720, image = "vignette", slice = 24, color = theme.white })
	S.dyn = kit.layer(S.root)
	gui.set_enabled(S.root, false)
	return S
end

function M.show(S, on)
	gui.set_enabled(S.root, on)
	if on then M.refresh(S) end
end

function M.refresh(S)
	kit.delete(S.group)
	S.group = kit.group(S.dyn, 0, 0)
	local G = S.group
	local app = S.app
	local title = kit.text({ parent = G, x = 96, y = 610, w = 700, h = 90, font = "heading", scale = 2.6, text = "IMPERIUM",
		color = theme.gold_soft, outline = theme.rgb(60, 24, 10) })
	kit.fade_in(title, 0.5)
	kit.text({ parent = G, x = 100, y = 540, w = 640, h = 26, scale = 1.35, color = theme.cream, outline = theme.rgb(40, 20, 10),
		font = "label", text = T("cl.menu.tagline", "Italy, 4th century BC. Lead Rome to glory.") })

	local x, y, w = 300, 440, 420
	local save = app:saved_campaign_info()
	if save then
		kit.button({ parent = G, x = x, y = y, w = w, h = 54, style = "primary", icon = "save", scale = 1.15,
			text = F("cl.menu.continue", "Continue: %s, season %d", T("scenario." .. save.scenario .. ".title", save.scenario), save.season or 1),
			on_click = function() app:continue_campaign() end })
		y = y - 66
	end
	kit.button({ parent = G, x = x, y = y, w = w, h = 54, style = save and "normal" or "primary", icon = "capital", scale = 1.15,
		text = T("cl.menu.new_slice", "New campaign: Italy (30 provinces)"), on_click = function() app:start_campaign("italy_slice") end })
	y = y - 66
	kit.button({ parent = G, x = x, y = y, w = w, h = 54, icon = "war", scale = 1.15,
		text = T("cl.menu.new_small", "Short campaign: Rome against Samnium"), on_click = function() app:start_campaign("italy") end })
	y = y - 66
	kit.button({ parent = G, x = x, y = y, w = w, h = 54, icon = "battle", scale = 1.15,
		text = T("cl.menu.skirmish", "Battle: Two Fords"), on_click = function() app:open_skirmish() end })
	y = y - 66
	kit.button({ parent = G, x = x, y = y, w = w, h = 46, icon = "globe", style = "dark",
		text = F("cl.menu.language", "Language: %s", T("cl.lang.name", "English")), on_click = function()
			app:toggle_language()
		end })

	-- how to play
	local hx, hy = 960, 300
	kit.panel(G, hx, hy, 470, 400)
	kit.text({ parent = G, x = hx - 205, y = hy + 165, w = 400, h = 30, font = "heading", scale = 0.85, text = T("cl.help.title", "How to play") })
	local items = {
		{ "march", T("cl.help.march", "Click your army, then a province: the legion marches there when the season ends.") },
		{ "farm", T("cl.help.build", "Select your province to build farms, markets and temples or to recruit regiments.") },
		{ "embassy", T("cl.help.diplomacy", "Diplomacy: embassies, trade, alliances, war and peace.") },
		{ "battle", T("cl.help.battle", "When armies meet, command the battle or let the generals decide.") },
		{ "glory", T("cl.help.win", "Victories, captured cities and wealth bring glory. After 16 seasons the most glorious power wins.") },
	}
	local iy = hy + 118
	for _, it in ipairs(items) do
		kit.icon(G, hx - 192, iy - 8, 30, it[1])
		local t = kit.text({ parent = G, x = hx - 168, y = iy + 6, w = 380, h = 58, text = it[2], wrap = true, scale = 0.98 })
		gui.set_pivot(t, gui.PIVOT_NW)
		iy = iy - 64
	end
	kit.text({ parent = G, x = 1270, y = 16, w = 400, h = 16, pivot = gui.PIVOT_E, scale = 0.8, color = theme.rgb(250, 230, 200, 0.7),
		text = "v0.3 · " .. l10n.lang() })
end

return M
