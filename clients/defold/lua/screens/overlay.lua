-- screens/overlay.lua — windows that open over any screen: the menu of a running game, the slots for
-- saving and loading, the settings. While one is open the game behind it stands still.

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")
local sounds = require("lua.sounds")
local fmt = require("lua.ui.fmt")
local saves = require("lua.saves")
local mods = require("lua.mods")

local M = {}
local T, F = fmt.t, fmt.f
local GROUP = "overlay"

function M.new(app)
	return { app = app, root = kit.layer() }
end

local function clear(S)
	kit.delete(S.node)
	S.node = nil
	kit.pop_modal(GROUP)
end

function M.is_open(S) return S.page ~= nil end

function M.close(S)
	S.page, S.from, S.sure, S.note = nil, nil, nil, nil
	mods.stop_waiting()
	clear(S)
end

-- page: "pause", "save", "load", "settings" or "bye"; `from` is the page that "Back" returns to.
function M.open(S, page, from)
	S.page, S.from, S.sure, S.note = page, from, nil, nil
	S.app.guide:clear()
	M.refresh(S, true)
end

function M.back(S)
	if S.from then M.open(S, S.from) else M.close(S) end
end

local function window(S, w, h, title, icon, fresh)
	clear(S)
	local v = kit.view
	S.node = kit.group(S.root, 0, 0)
	kit.box({ parent = S.node, x = 640, y = 360, w = 4000, h = 4000, image = "white", color = theme.overlay })
	local s = math.min((v.w - 12) / (w + 8), (v.h - 12) / (h + 8), v.touch and v.k * 1.15 or 1)
	local win = kit.group(S.node, (v.x0 + v.x1) / 2, (v.y0 + v.y1) / 2)
	gui.set_scale(win, vmath.vector3(s, s, 1))
	kit.panel(win, 0, 0, w, h)
	kit.icon(win, -w / 2 + 40, h / 2 - 36, 36, icon)
	kit.text({ parent = win, x = -w / 2 + 68, y = h / 2 - 36, w = w - 240, h = 34, font = "heading", scale = 0.95, text = title })
	if fresh then kit.pop_in(win, 0.2, s) end
	kit.push_modal(GROUP)
	return win
end

local function button(win, o)
	o.parent, o.group = win, GROUP
	return kit.button(o)
end

local function back_button(S, win, w, h)
	button(win, { id = "back", x = w / 2 - 82, y = h / 2 - 36, w = 130, h = 42, style = "dark", text = S.from and T("cl.btn.back", "Back") or T("cl.btn.close", "Close"),
		on_click = function() M.back(S) end })
end

-- ---------------------------------------------------------------------- the menu of a running game

local function draw_pause(S, fresh)
	local app = S.app
	local items = {
		{ "resume", "hourglass", T("cl.btn.continue", "Continue"), "primary", function() M.close(S) end },
		{ "load", "city", T("cl.pause.load", "Load"), "normal", function() M.open(S, "load", "pause") end, saves.any() },
		{ "settings", "globe", T("cl.menu.settings", "Settings"), "normal", function() M.open(S, "settings", "pause") end },
		{ "to_menu", "menu", T("cl.btn.to_menu", "Main menu"), "dark", function() app:open_menu() end },
	}
	if app:can_save() then
		table.insert(items, 2, { "save", "save", T("cl.pause.save", "Save"), "normal", function() M.open(S, "save", "pause") end })
	end
	local w, h = 440, 92 + #items * 66
	local win = window(S, w, h, T("cl.pause.title", "Menu"), "menu", fresh)
	for i, it in ipairs(items) do
		button(win, { id = it[1], x = 0, y = h / 2 - 104 - (i - 1) * 66, w = 384, h = 54, icon = it[2], text = it[3], style = it[4], scale = 1.2, on_click = it[5], enabled = it[6] })
	end
end

-- ---------------------------------------------------------------------- slots

-- A button that asks once more before it does something that cannot be undone.
local function careful(S, win, o, key, question, act)
	local asked = S.sure == key
	if asked then o.text, o.style = question, "primary" end
	o.on_click = function()
		if asked or not question then
			S.sure = nil
			act()
		else
			S.sure = key
			M.refresh(S)
		end
	end
	return button(win, o)
end

local CW, CH = 296, 150

local function draw_slot(S, win, x, y, id, title, saving)
	local app, meta = S.app, saves.info(id)
	kit.box({ parent = win, x = x, y = y, w = CW, h = CH, image = "panel_dark", slice = 18 })
	local left, top = x - CW / 2 + 16, y + CH / 2
	kit.text({ parent = win, x = left, y = top - 20, w = 150, h = 18, scale = 0.95, color = theme.gold_soft, text = title })
	if meta and meta.time then
		kit.text({ parent = win, x = x + CW / 2 - 16, y = top - 20, w = 150, h = 18, scale = 0.88, pivot = gui.PIVOT_E, color = theme.ink_faint, text = os.date("%d.%m.%Y %H:%M", meta.time) })
	end
	if meta then
		local tx = left
		if meta.country then
			kit.standard(win, { x = left + 18, y = top - 64, w = 38, country = { key = meta.country } })
			tx = left + 48
		end
		local tw = x + CW / 2 - 14 - tx
		local name = T("cl.camp." .. meta.scenario, meta.scenario)
		if meta.country then name = fmt.country({ key = meta.country }) .. " · " .. name end
		local t = kit.text({ parent = win, x = tx, y = top - 52, w = tw, h = 22, scale = 1.12, text = name })
		kit.fit_text(t, tw, 1.12, 0.6)
		local line = meta.total and F("cl.slots.turn", "Turn %d of %d", meta.season or 1, meta.total) or F("cl.slots.turn1", "Turn %d", meta.season or 1)
		if meta.finished then line = T("cl.slots.over", "campaign over")
		elseif meta.difficulty then line = line .. " · " .. T("cl.diff." .. meta.difficulty, meta.difficulty) end
		if meta.mods then line = line .. " · " .. T("cl.slots.mods", "mods") end
		t = kit.text({ parent = win, x = tx, y = top - 76, w = tw, h = 18, scale = 0.98, color = theme.ink_soft, text = line })
		kit.fit_text(t, tw, 0.98, 0.6)
	else
		kit.text({ parent = win, x = x, y = top - 64, w = 200, h = 20, pivot = gui.PIVOT_CENTER, scale = 1.05, color = theme.ink_faint, text = T("cl.slots.empty", "Empty") })
	end
	local by = y - CH / 2 + 30
	if saving then
		if id == saves.AUTO then return end
		careful(S, win, { id = "save_" .. id, x = meta and x - 26 or x, y = by, w = meta and CW - 78 or CW - 26, h = 40, icon = "save", style = "normal",
			text = meta and T("cl.slots.btn_over", "Overwrite") or T("cl.slots.btn_save", "Save here") }, "save" .. id, meta and T("cl.slots.sure_over", "Really overwrite?") or nil, function()
				S.note = app:save_to(id) and F("cl.slots.saved", "Saved: slot %d", tonumber(string.match(id, "%d+"))) or T("cl.msg.save_failed", "Could not save the game")
				M.refresh(S)
			end)
	elseif meta then
		careful(S, win, { id = "load_" .. id, x = id == saves.AUTO and x or x - 26, y = by, w = CW - (id == saves.AUTO and 26 or 78), h = 40, icon = "hourglass", style = "normal",
			text = T("cl.slots.btn_load", "Load") }, "load" .. id, app.screen ~= "menu" and T("cl.slots.sure_load", "Leave this game?") or nil, function()
				if not app:load_game(id) then
					S.note = T("cl.slots.broken", "This save could not be read")
					M.refresh(S)
				end
			end)
	end
	if meta and id ~= saves.AUTO then
		local asked = S.sure == "del" .. id
		careful(S, win, { id = "del_" .. id, x = asked and x + CW / 2 - 68 or x + CW / 2 - 34, y = by, w = asked and 110 or 42, h = 40, text = "×", scale = asked and 1 or 1.3, style = "dark" },
			"del" .. id, T("cl.slots.sure_delete", "Delete?"), function()
				saves.remove(id)
				M.refresh(S)
				if app.screen == "menu" then app.menu.refresh() end
			end)
	end
end

local function draw_slots(S, fresh)
	local saving = S.page == "save"
	local tall = kit.view.tall
	local cols = tall and 2 or 3
	local w, h = cols * CW + 60, math.ceil((saves.SLOTS + 1) / cols) * (CH + 10) + (tall and 126 or 90)
	local win = window(S, w, h, saving and T("cl.slots.save", "Save the game") or T("cl.slots.load", "Load a game"), "save", fresh)
	back_button(S, win, w, h)
	if S.note then
		kit.text({ parent = win, x = tall and 0 or 60, y = tall and -h / 2 + 30 or h / 2 - 36, w = 330, h = 20, pivot = gui.PIVOT_CENTER, scale = 1.05, color = theme.good, text = S.note })
	end
	for i = 0, saves.SLOTS do
		local x = (i % cols - (cols - 1) / 2) * (CW + 10)
		local y = h / 2 - 72 - CH / 2 - math.floor(i / cols) * (CH + 10)
		draw_slot(S, win, x, y, i == 0 and saves.AUTO or saves.slot(i), i == 0 and T("cl.slots.auto", "Autosave") or F("cl.slots.n", "Slot %d", i), saving)
	end
end

-- ---------------------------------------------------------------------- settings

local function draw_settings(S, fresh)
	local app = S.app
	local set = app.settings
	local rows = {}
	local function yes(on) return on and T("cl.set.on", "On") or T("cl.set.off", "Off") end
	rows[1] = { "lang", T("cl.set.lang", "Language"), T("cl.lang.name", "English"), "normal", function() app:toggle_language() end }
	if app:can_fullscreen() then
		rows[#rows + 1] = { "full", T("cl.set.full", "Full screen"), T("cl.set.full.go", "Switch"), "normal", function() app:fullscreen() end }
	end
	local loud = set.sound or 1
	rows[#rows + 1] = { "sound", T("cl.set.sound", "Sound"), loud == 1 and yes(true) or loud == 0 and yes(false) or T("cl.set.half", "Quiet"), loud > 0 and "active" or "dark", function()
		set.sound = loud == 1 and 0.5 or loud == 0.5 and 0 or 1
		sounds.set_level(set.sound)
		sounds.play("order")
		app:store_settings()
		M.refresh(S)
	end }
	rows[#rows + 1] = { "hints", T("cl.set.hints", "Hints of the adviser"), yes(set.hints ~= false), set.hints ~= false and "active" or "dark", function()
		set.hints = set.hints == false
		if set.hints then set.seen = {} end  -- asked for again: explain every window once more
		app:store_settings()
		M.refresh(S)
	end }
	rows[#rows + 1] = { "replay", T("cl.set.replay", "Show the turns of rivals"), yes(set.replay ~= false), set.replay ~= false and "active" or "dark", function()
		set.replay = set.replay == false
		app:store_settings()
		M.refresh(S)
	end }
	local w, h = 620, 100 + #rows * 62
	local win = window(S, w, h, T("cl.menu.settings", "Settings"), "globe", fresh)
	back_button(S, win, w, h)
	for i, r in ipairs(rows) do
		local y = h / 2 - 104 - (i - 1) * 62
		kit.box({ parent = win, x = 0, y = y, w = w - 40, h = 54, image = "white", color = theme.card })
		local t = kit.text({ parent = win, x = -w / 2 + 38, y = y, w = 340, h = 24, scale = 1.12, text = r[2] })
		kit.fit_text(t, 340, 1.12, 0.7)
		button(win, { id = "set_" .. r[1], x = w / 2 - 118, y = y, w = 176, h = 42, text = r[3], style = r[4], on_click = r[5] })
	end
end

-- ---------------------------------------------------------------------- mods

-- A line under the list: what has happened, or why a file was not taken.
function M.tell(S, key, detail, good)
	S.note, S.note_good = F("cl.mods." .. key, key, detail or ""), good
	if S.page == "mods" then M.refresh(S) end
end

local function add_mod(S, text)
	local entry, why, detail = mods.add(text, function(name, json) return S.app.gateway:check(name, json) end)
	print("SMOKE:MOD " .. (entry and "added " .. entry.id or tostring(why) .. " " .. tostring(detail)))
	mods.activate()
	S.app.menu.refresh()
	if entry then M.tell(S, "added", mods.word(entry.name), true) else M.tell(S, why, detail) end
end

local function draw_mods(S, fresh)
	local list = mods.list()
	local w, h = 648, 236 + math.max(1, #list) * 72
	local win = window(S, w, h, T("cl.menu.mods", "Mods"), "reform", fresh)
	back_button(S, win, w, h)
	local y = h / 2 - 104
	if #list == 0 then
		kit.text({ parent = win, x = 0, y = y, w = w - 60, h = 24, pivot = gui.PIVOT_CENTER, scale = 1.05, color = theme.ink_faint, text = T("cl.mods.none", "No mods yet") })
		y = y - 72
	end
	for _, m in ipairs(list) do
		kit.box({ parent = win, x = 0, y = y, w = w - 32, h = 66, image = "white", color = theme.card })
		local name = mods.word(m.name) .. (m.version and " · " .. m.version or "")
		local t = kit.text({ parent = win, x = -w / 2 + 30, y = y + 13, w = 380, h = 22, scale = 1.12, text = name, color = m.on and theme.ink or theme.ink_soft })
		kit.fit_text(t, 380, 1.12, 0.6)
		local where = {}
		for _, c in ipairs(m.campaigns or {}) do where[#where + 1] = T("cl.camp." .. c, c) end
		local about = mods.word(m.about)
		if about == "" then about = #where > 0 and table.concat(where, ", ") or T("cl.mods.texts", "Texts only") end
		t = kit.text({ parent = win, x = -w / 2 + 30, y = y - 14, w = 380, h = 18, scale = 0.95, text = about, color = theme.ink_soft })
		kit.fit_text(t, 380, 0.95, 0.55)
		local asked = S.sure == "del" .. m.id
		if not asked then
			button(win, { id = "mod_" .. m.id, x = w / 2 - 146, y = y, w = 116, h = 44, text = m.on and T("cl.set.on", "On") or T("cl.set.off", "Off"), style = m.on and "active" or "dark", on_click = function()
				mods.switch(m.id)
				mods.activate()
				S.note = nil
				S.app.menu.refresh()
				M.refresh(S)
			end })
		end
		careful(S, win, { id = "del_" .. m.id, x = asked and w / 2 - 96 or w / 2 - 50, y = y, w = asked and 140 or 52, h = 44, text = "×", scale = asked and 1 or 1.4, style = "dark" },
			"del" .. m.id, T("cl.slots.sure_delete", "Delete?"), function()
				mods.remove(m.id)
				mods.activate()
				S.note = nil
				S.app.menu.refresh()
				M.refresh(S)
			end)
		y = y - 72
	end
	button(win, { id = "mod_add", x = 0, y = -h / 2 + 118, w = 330, h = 50, icon = "save", scale = 1.15, style = "primary", text = T("cl.mods.add", "Add a file"), enabled = #list < mods.MOST, on_click = function()
		S.note, S.sure = nil, nil
		local text, path = mods.ask()
		if text then add_mod(S, text) elseif path then M.tell(S, "put_here", path) else M.refresh(S) end
	end })
	local note = kit.text({ parent = win, x = -w / 2 + 28, y = -h / 2 + 82, w = w - 56, h = 56, wrap = true, scale = 0.98,
		color = S.note and (S.note_good and theme.good or theme.red_dark) or theme.ink_soft,
		text = S.note or T("cl.mods.hint", "A mod is a file saved by the data editor. It changes new games; a game already begun keeps the mods it started with.") })
	gui.set_pivot(note, gui.PIVOT_NW)
end

-- Every frame while a window is open: the browser may have finished reading a file.
function M.update(S)
	if S.page ~= "mods" then return end
	local text = mods.poll()
	if text then add_mod(S, text) end
end

local function draw_bye(S, fresh)
	local win = window(S, 560, 190, T("cl.menu.exit", "Exit"), "check", fresh)
	kit.text({ parent = win, x = 0, y = 4, w = 500, h = 24, pivot = gui.PIVOT_CENTER, scale = 1.1, text = T("cl.menu.bye", "The game is saved. You can close this tab.") })
	button(win, { x = 0, y = -56, w = 200, h = 44, text = T("cl.btn.back", "Back"), on_click = function() M.close(S) end })
end

local PAGES = { pause = draw_pause, save = draw_slots, load = draw_slots, settings = draw_settings, mods = draw_mods, bye = draw_bye }

function M.refresh(S, fresh)
	if S.page then PAGES[S.page](S, fresh) end
end

return M
