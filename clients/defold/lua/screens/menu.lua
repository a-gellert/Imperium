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
	S.bg = kit.box({ parent = S.root, x = 640, y = 360, w = 1280, h = 720, image = "title_bg" })
	S.shade = kit.box({ parent = S.root, x = 640, y = 360, w = 1280, h = 720, image = "vignette", slice = 24, color = theme.white })
	S.dyn = kit.layer(S.root)
	gui.set_enabled(S.root, false)
	return S
end

function M.show(S, on)
	gui.set_enabled(S.root, on)
	S.picking = nil
	if on then M.refresh(S) end
end

-- How hard each start is: who the neighbours are and how much land and money there is.
local START = {
	{ "rome", 2 }, { "etruria", 2 }, { "tarentum", 1 }, { "samnium", 2 }, { "senones", 3 }, { "lucania", 3 },
}

local function pick_country(S, G)
	local app = S.app
	local ok, t = pcall(json.decode, sys.load_resource("/data/" .. S.picking .. ".json") or "{}")
	local data = {}
	for _, c in ipairs(ok and t.countries or {}) do data[c.key] = c end
	kit.text({ parent = G, x = 640, y = 668, w = 900, h = 50, font = "heading", scale = 1.3, pivot = gui.PIVOT_CENTER, color = theme.gold_soft, shadow = theme.rgb(40, 22, 8), outline = theme.rgb(58, 32, 12),
		text = T("cl.pick.title", "Whom will you lead?") })
	for i, st in ipairs(START) do
		local key, hard = st[1], st[2]
		local c = data[key] or {}
		local x, y = 226 + ((i - 1) % 3) * 414, 476 - math.floor((i - 1) / 3) * 284
		kit.panel(G, x, y, 398, 270)
		kit.standard(G, { x = x - 164, y = y + 98, w = 40, country = { key = key } })
		kit.text({ parent = G, x = x - 136, y = y + 108, w = 300, h = 28, font = "heading", scale = 0.8, text = fmt.country({ key = key, name_key = c.name_key }) })
		local gov = kit.text({ parent = G, x = x - 136, y = y + 84, w = 310, h = 18, scale = 0.86, color = theme.ink_soft, text = T("pol.gov." .. tostring(c.government), "") })
		kit.fit_text(gov, 310, 0.86, 0.6)
		local about = kit.text({ parent = G, x = x - 182, y = y + 64, w = 366, h = 62, wrap = true, scale = 0.94, text = T("cl.pick." .. key, "") })
		gui.set_pivot(about, gui.PIVOT_NW)
		local names = {}
		for _, h in ipairs(c.houses or {}) do names[#names + 1] = h.name and (h.name[l10n.lang()] or h.name.en) or h.key end
		local houses = kit.text({ parent = G, x = x - 182, y = y - 32, w = 366, h = 18, scale = 0.86, color = theme.ink_soft, text = F("cl.pick.houses", "Houses: %s", table.concat(names, ", ")) })
		kit.fit_text(houses, 366, 0.86, 0.55)
		kit.text({ parent = G, x = x - 182, y = y - 54, w = 366, h = 18, scale = 0.86, color = hard == 1 and theme.good or (hard == 3 and theme.red_dark or theme.ink_soft),
			text = T("cl.pick.level" .. hard, "") })
		kit.button({ parent = G, x = x, y = y - 98, w = 360, h = 40, style = "primary", icon = "glory", text = T("cl.pick.play", "Play"), on_click = function()
			local scenario = S.picking
			S.picking = nil
			app:new_campaign(scenario, key)
		end })
	end
	kit.button({ parent = G, x = 640, y = 28, w = 220, h = 38, style = "dark", text = T("cl.btn.back", "Back"), on_click = function()
		S.picking = nil
		M.refresh(S)
	end })
end

function M.refresh(S)
	kit.delete(S.group)
	S.group = kit.group(S.dyn, 0, 0)
	local G = S.group
	local app = S.app
	local v = kit.view
	local cover = math.max(v.w / 1280, v.h / 720)
	gui.set_size(S.bg, vmath.vector3(1280 * cover, 720 * cover, 0))
	gui.set_size(S.shade, vmath.vector3(v.w, v.h, 0))
	if S.picking then return pick_country(S, G) end
	if v.touch then kit.anchor(G, 640, 372, 640, 360, math.min(v.k, v.w / 1220, v.h / 612)) end
	kit.text({ parent = G, x = 99, y = 606, w = 700, h = 90, font = "heading", scale = 2.6, text = "IMPERIUM", color = theme.rgb(50, 16, 8, 0.85) })
	local title = kit.text({ parent = G, x = 96, y = 610, w = 700, h = 90, font = "heading", scale = 2.6, text = "IMPERIUM", color = theme.gold_soft })
	kit.fade_in(title, 0.5)
	kit.text({ parent = G, x = 100, y = 540, w = 640, h = 26, scale = 0.72, color = theme.rgb(62, 22, 12),
		font = "heading", text = T("cl.menu.tagline", "Italy, 4th century BC. Lead Rome to glory.") })

	local x, y, w = 300, 440, 420
	local save = app:saved_campaign_info()
	if save then
		kit.button({ parent = G, x = x, y = y, w = w, h = 54, style = "primary", icon = "save", scale = 1.15,
			text = F("cl.menu.continue", "Continue: %s, season %d", T("scenario." .. save.scenario .. ".title", save.scenario), save.season or 1),
			on_click = function() app:continue_campaign() end })
		y = y - 66
	end
	local learnt = save ~= nil or app.settings.tutorial_done
	kit.button({ parent = G, x = x, y = y, w = w, h = 54, style = learnt and "normal" or "primary", icon = "tutorial", scale = 1.15,
		text = T("cl.menu.tutorial", "Tutorial: the first seasons of Rome"), on_click = function() app:start_tutorial() end })
	y = y - 66
	kit.button({ parent = G, x = x, y = y, w = w, h = 54, style = (learnt and not save) and "primary" or "normal", icon = "capital", scale = 1.15,
		text = T("cl.menu.new_slice", "New campaign: Italy (30 provinces)"), on_click = function()
			S.picking = "italy_slice"
			M.refresh(S)
		end })
	y = y - 66
	kit.button({ parent = G, x = x, y = y, w = w, h = 54, icon = "war", scale = 1.15,
		text = T("cl.menu.new_small", "Short campaign: Rome against Samnium"), on_click = function() app:new_campaign("italy") end })
	y = y - 66
	kit.button({ parent = G, x = x, y = y, w = w, h = 54, icon = "battle", scale = 1.15,
		text = T("cl.menu.skirmish", "Battle: Two Fords"), on_click = function() app:open_skirmish() end })
	y = y - 66
	local full = app:can_fullscreen()
	local lw = full and (w - 10) / 2 or w
	kit.button({ parent = G, x = x - (w - lw) / 2, y = y, w = lw, h = 46, icon = "globe", style = "dark",
		text = F("cl.menu.language", "Language: %s", T("cl.lang.name", "English")), on_click = function()
			app:toggle_language()
		end })
	if full then
		kit.button({ parent = G, x = x + (w - lw) / 2, y = y, w = lw, h = 46, style = "dark",
			text = T("cl.menu.fullscreen", "Full screen"), on_click = function() app:fullscreen() end })
	end

	-- how to play
	local hx, hy = 960, 300
	kit.panel(G, hx, hy - 8, 470, 424)
	kit.text({ parent = G, x = hx - 205, y = hy + 165, w = 400, h = 30, font = "heading", scale = 0.85, text = T("cl.help.title", "How to play") })
	local items = {
		{ "march", fmt.by_hand("cl.help.march", "Click your army, then a province: the legion marches there when the season ends.") },
		{ "farm", T("cl.help.build", "Select your province to build farms, markets and temples or to recruit regiments.") },
		{ "diplomacy", T("cl.help.diplomacy", "Diplomacy: embassies, trade, alliances, war and peace.") },
		{ "battle", T("cl.help.battle", "When armies meet, command the battle or let the generals decide.") },
		{ "glory", T("cl.help.win", "Italy: be the most glorious power after 16 seasons. Short campaign: hold Rome and two fortresses.") },
	}
	local iy = hy + 118
	for _, it in ipairs(items) do
		kit.icon(G, hx - 192, iy - 8, 30, it[1])
		local t = kit.text({ parent = G, x = hx - 168, y = iy + 6, w = 380, h = 58, text = it[2], wrap = true, scale = 0.98 })
		gui.set_pivot(t, gui.PIVOT_NW)
		iy = iy - 64
	end
	if not v.touch then
		kit.text({ parent = G, x = 1270, y = 16, w = 400, h = 16, pivot = gui.PIVOT_E, scale = 0.8, color = theme.rgb(250, 230, 200, 0.7),
			text = "v0.3 · " .. l10n.lang() })
	end
end

return M
