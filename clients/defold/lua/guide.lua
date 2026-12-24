-- guide.lua — the adviser: a step-by-step tutorial inside a real campaign and a short note at the
-- first opening of every window. It never blocks the game: a step is over when the player has done
-- the thing (whatever way), and every step can be skipped. A golden frame shows where to press.
-- Texts: cl.guide.<key> and cl.guide.<key>.title, for fingers cl.guide.<key>.touch if it exists;
-- the note about a window is cl.guide.<window>.note.

local kit = require("lua.ui.kit")
local pages = require("lua.ui.pages")
local theme = require("lua.ui.theme")
local fmt = require("lua.ui.fmt")
local l10n = require("lua.l10n")
local campaign = require("lua.screens.campaign")

local M = {}
local G = {}
G.__index = G
local T, F = fmt.t, fmt.f

-- Windows the adviser explains when they are opened for the first time, and on "?".
local NOTES = {
	city = true, economy = true, market = true, reforms = true, religion = true, fleet = true, laws = true, houses = true, people = true,
	diplomacy = true, recruit = true, battle_plan = true, storm = true, sally = true,
}
local REALM = { economy = true, market = true, reforms = true, religion = true, fleet = true, laws = true, houses = true, people = true }

-- ---------------------------------------------------------------------- the steps

local function cv_of(C) return C.view and C.view.campaign end

local function me_of(C)
	local cv = cv_of(C)
	for _, c in ipairs(cv.countries or {}) do
		if c.id == cv.player_country then return c end
	end
	return {}
end

local function own_army(C, ordered)
	local cv = cv_of(C)
	for _, a in ipairs(cv.armies or {}) do
		if a.alive and a.country == cv.player_country and (not ordered or (a.has_order and #(a.path or {}) > 0)) then return a end
	end
	return nil
end

local function own_province(C, field)
	local cv = cv_of(C)
	for _, p in ipairs(cv.provinces or {}) do
		if p.owner == cv.player_country and (p[field] or "") ~= "" then return p end
	end
	return nil
end

local function button(id)
	local b = kit.by_id(id)
	if not b then return nil end
	return { kit.rect(b.node) }
end

local function town(C, pid)
	local x, y = campaign.province_point(C, pid)
	return x and { x, y, 74, 62 } or nil
end

local function token(C)
	local a = own_army(C)
	return a and campaign.token_rect(C, a.id)
end

local function capital(C) return town(C, me_of(C).capital) end

-- Where the first march should go: an enemy city within reach, best without an army in it.
local function first_target(C)
	return town(C, campaign.suggest_target(C))
end

-- True when the building chosen in the open city does not stand there yet.
local function founding(C)
	local cv = cv_of(C)
	local p = cv.provinces[C.sel_prov or me_of(C).capital]
	for _, b in ipairs(p and p.buildings or {}) do
		if b == C.city_sel then return false end
	end
	return true
end

-- window = the windows a step works in (nil: the map); info = only something to read
local STEPS = {
	{ key = "welcome", info = true },
	{ key = "map", info = true },
	{ key = "army", target = token, done = function(C) return C.sel_army ~= nil or own_army(C, true) ~= nil end },
	{ key = "march", target = function(C) return button("march") or (C.sel_army and first_target(C)) or token(C) end,
		done = function(C) return own_army(C, true) ~= nil end },
	{ key = "province", target = capital,
		done = function(C) return C.sel_prov == me_of(C).capital or C.window == "city" or own_province(C, "build_queued") ~= nil end },
	{ key = "city", target = function(C) return button("city") or capital(C) end,
		done = function(C) return C.window == "city" or own_province(C, "build_queued") ~= nil end },
	{ key = "build", window = { city = true }, target = function(C) return founding(C) and button("build") or button("found") or button("build") end,
		done = function(C) return own_province(C, "build_queued") ~= nil end },
	{ key = "end", target = function() return button("end_season") end, done = function(C) return (cv_of(C).season or 1) >= 2 end },
	-- the levy of the first season is too small for a regiment, so this comes second
	{ key = "recruit", window = { recruit = true }, target = function(C)
			if C.window == "recruit" then return button("recruit_go") or button("pick") or button("close") end
			return button("recruit") or capital(C)
		end, done = function(C) return own_province(C, "recruit_queued") ~= nil end },
	{ key = "realm", target = function() return button("realm") end, done = function(C) return REALM[C.window] == true end },
	{ key = "economy", window = REALM, info = true, target = function(C) return C.window ~= "economy" and button("tab_economy") or nil end },
	{ key = "reform", window = REALM, target = function(C)
			if C.window ~= "reforms" then return button("tab_reforms") or button("realm") end
			return button("reform")
		end, done = function(C) return (me_of(C).reform or "") ~= "" end },
	{ key = "diplomacy", target = function() return button("diplomacy") end, done = function(C) return C.window == "diplomacy" end },
	{ key = "relations", window = { diplomacy = true }, info = true },
	{ key = "finish", window = { diplomacy = true }, info = true },
}

-- ---------------------------------------------------------------------- life

function M.new(app)
	local self = setmetatable({ app = app }, G)
	self.root = kit.layer()
	self.time = 0
	return self
end

function G:start(step)
	self.step = step
	self.note = nil
	self.shown = nil
	print("SMOKE:TUTORIAL " .. tostring(STEPS[step] and STEPS[step].key))
end

function G:stop()
	self.step, self.note = nil, nil
	self:clear()
end

function G:finish()
	self:stop()
	self.app.settings.tutorial_done = true
	self.app:store_settings()
	print("SMOKE:TUTORIAL done")
end

function G:next()
	local st = STEPS[self.step]
	if not st then return end
	if self.step >= #STEPS then
		self:finish()
		campaign.close_modals(self.app.campaign)
		return
	end
	self:start(self.step + 1)
end

function G:layout() self.shown = nil end

-- What the adviser has to say now: { key, info, step, target } or nil.
function G:current()
	local app = self.app
	local C = app.campaign
	if app.screen == "menu" or not C.view or C.replay or (app.overlay and app.overlay.page) then return nil end
	local phase = app.screen == "battle" and app.battle.view and app.battle.view.phase
	if app.screen == "battle" and not (app.battle.ctx and app.battle.ctx.kind == "campaign") then return nil end
	if self.step then
		if phase == "deployment" then return { key = "battle_plan", target = button("battle_go") } end
		if phase then return phase == "report" and { key = "battle_end", target = button("continue") } or { key = "battle_fight", press = button("battle_go") } end
		local w = C.window
		if w == "battle_prompt" then return { key = "battle", target = button("command") } end
		if w == "event" then return { key = "event" } end
		if w == "report" then return { key = "report", target = button("continue") } end
		if w == "over" then return nil end
		local st = STEPS[self.step]
		while st and st.done and st.done(C) do
			self:next()
			st = STEPS[self.step]
		end
		if not st then return nil end
		if w and not (st.window and st.window[w]) then return { key = "close", target = button("close") or button("continue") } end
		-- a step about a window that was closed again: show the way back
		if not w and st.window and st.info then
			local id = st.window.diplomacy and "diplomacy" or "realm"
			if st.key ~= "finish" then return { key = st.key, info = true, step = self.step, target = button(id) } end
		end
		return { key = st.key, info = st.info, step = self.step, target = st.target and st.target(C) }
	end
	local open = phase == "deployment" and (app.battle.siege and (app.battle.siege.sally and "sally" or "storm") or "battle_plan") or (app.screen == "campaign" and C.window) or nil
	if open ~= self.open then
		self.open, self.note = open, nil
		if open and NOTES[open] and C.guided and app.settings.hints ~= false and not app.settings.seen[open] then self.note = open end
	end
	if self.note then return { key = self.note .. ".note", name = self.note, info = true, note = true } end
	return nil
end

function G:clear()
	kit.delete(self.group)
	self.group, self.ring, self.arrow, self.shown = nil, nil, nil, nil
	kit.guide_node = nil
	if kit.dock ~= 0 or kit.dock_low ~= 0 then
		kit.dock, kit.dock_low = 0, 0
		campaign.place_window(self.app.campaign, true)
	end
end

-- ---------------------------------------------------------------------- drawing

local COIN = "coin_5"

function G:draw(cur, windowed)
	self:clear()
	local v = kit.view
	local narrow = not v.tall and (windowed or self.app.screen == "battle")
	local app = self.app
	self.group = kit.group(self.root, 0, 0)
	-- the frame goes under the card
	self.ring = kit.box({ parent = self.group, x = 0, y = 0, w = 80, h = 80, image = "focus", slice = 20, color = theme.gold_soft })
	self.arrow = kit.box({ parent = self.group, x = 0, y = 0, w = 40, h = 40, image = "arrow", color = theme.gold_soft })
	local s = math.min(v.k, narrow and 1.1 or 1.2)
	local w = narrow and 296 or 540
	local card = kit.group(self.group, 0, 0)
	local panel, shadow = kit.panel(card, 0, 0, w, 100)
	kit.guide_node = panel
	local tx = -w / 2 + (narrow and 20 or 86)
	local tw = w / 2 - 22 - tx
	local text = kit.text({ parent = card, x = tx, y = 0, w = tw, h = 400, wrap = true, scale = 1.02, text = fmt.by_hand("cl.guide." .. cur.key, cur.key) })
	gui.set_pivot(text, gui.PIVOT_NW)
	local th = kit.text_height(text, tw)
	gui.set_size(text, kit.v3(tw / 1.02, (th + 8) / 1.02))
	local head = narrow and 66 or 44
	local foot = (cur.info or cur.step) and 54 or 10
	local h = head + th + 12 + foot
	gui.set_size(panel, kit.v3(w, h))
	gui.set_size(shadow, kit.v3(w + 18, h + 18))
	gui.set_position(text, kit.v3(tx, h / 2 - head))
	kit.box({ parent = card, x = -w / 2 + (narrow and 40 or 46), y = h / 2 - (narrow and 36 or 50), w = narrow and 46 or 62, h = narrow and 46 or 62, image = COIN })
	local cx = narrow and -w / 2 + 70 or tx
	local title = kit.text({ parent = card, x = cx, y = h / 2 - (narrow and 36 or 25), w = w / 2 - 50 - cx, h = 28, font = "heading", scale = 0.68, color = theme.gold_soft,
		text = T("cl.guide." .. cur.key .. ".title", "") })
	kit.fit_text(title, w / 2 - 50 - cx, 0.68, 0.42)
	kit.button({ parent = card, x = w / 2 - 26, y = h / 2 - 27, w = 32, h = 32, text = "×", scale = 1.2, style = "dark", group = "guide", on_click = function()
		if self.step then
			campaign.toast(app.campaign, T("cl.guide.again", "The tutorial can be started again from the menu"))
			self:finish()
		else
			self:dismiss()
		end
	end })
	local by = -h / 2 + 30
	if cur.step then
		kit.text({ parent = card, x = tx, y = by, w = 80, h = 18, scale = 0.88, color = theme.ink_faint, text = string.format("%d / %d", cur.step, #STEPS) })
	end
	if cur.info then
		local caption = cur.note and T("cl.guide.got_it", "I see") or (cur.step == #STEPS and T("cl.guide.play", "Play on") or T("cl.guide.next", "Next"))
		kit.button({ id = "guide_next", parent = card, x = w / 2 - 92, y = by, w = 148, h = 38, text = caption, style = "primary", group = "guide", on_click = function()
			if cur.note then self:dismiss() else self:next() end
		end })
	elseif cur.step then
		kit.button({ parent = card, x = w / 2 - 92, y = by, w = 148, h = 32, text = T("cl.guide.skip", "Skip this step"), style = "dark", scale = 0.9, group = "guide", on_click = function() self:next() end })
	end
	-- beside an open window the card takes the left edge and the window moves over; otherwise it hangs
	-- under the top bar between the card of the province and the goal
	local C = app.campaign
	if v.tall then
		-- upright the card always lies at the lower edge; in a battle above the orders, over the near bank
		s = (v.w - 16) / w
		local y = v.y0 + 8 + h * s / 2
		if windowed then
			kit.dock_low = h * s + 14
			campaign.place_window(C, true)
		elseif app.screen == "battle" then
			y = app.battle.bar_bottom - 12 - h * s / 2
		else
			y = y + 136 * v.k
		end
		gui.set_position(card, kit.v3(640, y))
	elseif windowed then
		s = math.min(s, (v.h - 16) / h)
		gui.set_position(card, kit.v3(v.x0 + 8 + w * s / 2, (v.y0 + v.y1) / 2))
		kit.dock = w * s + 14
		campaign.place_window(C, true)
	elseif app.screen == "battle" then
		-- the armies meet in the middle of the field, so at its side
		-- (at deployment the lower part of it is where the player draws up his army)
		local deploying = app.battle.plan ~= nil
		gui.set_position(card, kit.v3(v.x0 + 8 + w * s / 2, deploying and app.battle.bar_bottom - 12 - h * s / 2 or math.max(v.y0, app.battle.low_edge or v.y0) + 12 + h * s / 2))
	else
		local left, right = v.x0 + 344 * math.min(v.k, 1.15), v.x1 - 344 * math.min(v.k, 1.2)
		s = math.min(s, (right - left) / w)
		gui.set_position(card, kit.v3((left + right) / 2, C.top_y - 8 - h * s / 2))
	end
	gui.set_scale(card, vmath.vector3(s, s, 1))
	self.card = { gui.get_position(card).x, gui.get_position(card).y, w * s, h * s }
	if cur.note then
		app.settings.seen[cur.name] = true
		app:store_settings()
		print("SMOKE:NOTE " .. cur.name)
	end
end

function G:dismiss()
	self.note = nil
	self:clear()
end

-- "?" in the corner of a window calls the adviser back.
function G:draw_help()
	local C = self.app.campaign
	local name = not self.step and not self.note and not self.app.overlay.page and self.app.screen == "campaign" and C.modal_win and NOTES[C.window] and C.window or nil
	if name == self.help and (not name or self.help_win == C.modal_win) then return end
	kit.delete(self.help_node)
	self.help, self.help_win, self.help_node = name, C.modal_win, nil
	if not name then return end
	self.help_node = kit.group(self.root, 0, 0)
	self.help_btn = kit.button({ parent = self.help_node, x = 0, y = 0, w = 36, h = 36, text = "?", scale = 1.2, style = "dark", group = "guide", on_click = function()
		self.note = name
		self.open = name
	end })
end

local function place(node, x, y, w, h)
	gui.set_position(node, kit.v3(x, y))
	if w then gui.set_size(node, kit.v3(w, h)) end
end

-- For the smoke test: says where to press once the place has settled, as parts of the window.
function G:tell(cur, dt)
	local t = cur.press or cur.target or (cur.info and button("guide_next"))
	if not t then return end
	local v = kit.view
	local at = string.format("%.3f %.3f", (t[1] - v.x0) / v.w, (v.y1 - t[2]) / v.h)
	if at ~= self.at then
		self.at, self.still = at, 0
		return
	end
	self.still = self.still + dt
	local line = cur.key .. " " .. at .. ((cur.key == "march" and not v.touch and not kit.by_id("march")) and " right" or " left")
	if self.still > 0.3 and line ~= self.told then
		self.told = line
		print("SMOKE:GUIDE " .. line)
	end
end

function G:update(dt)
	self.time = self.time + dt
	local cur = self:current()
	local C = self.app.campaign
	self:draw_help()
	if self.help_node then
		local p, sc = gui.get_position(C.modal_win), gui.get_scale(C.modal_win)
		gui.set_scale(self.help_node, sc)
		place(self.help_node, math.min(p.x + (C.modal_size[1] / 2 - 32) * sc.x, kit.view.x1 - 32 * sc.x), p.y + (C.modal_size[2] / 2 - 36) * sc.y)
	end
	if not cur then
		if self.group then self:clear() end
		return
	end
	local windowed = self.app.screen == "campaign" and C.modal_win ~= nil
	local id = table.concat({ cur.key, cur.step or 0, tostring(windowed), l10n.lang(), self.app.screen }, "/")
	if id ~= self.shown then
		self:draw(cur, windowed)
		self.shown, self.turned = id, nil
	end
	if windowed and cur.target and self.turned ~= id then
		self.turned = id
		pages.reveal(cur.target[1])
	end
	local t = cur.target
	self:tell(cur, dt)
	gui.set_enabled(self.ring, t ~= nil)
	gui.set_enabled(self.arrow, t ~= nil)
	if not t then return end
	local wave = math.sin(self.time * 5)
	local x, y, w, h = t[1], t[2], t[3], t[4]
	place(self.ring, x, y, w + 18 + wave * 3, h + 18 + wave * 3)
	-- the arrow stands on the side where there is room and no card
	local above = y + h / 2 + 60 < kit.view.y1
	local c = self.card
	if above and math.abs(x - c[1]) < c[3] / 2 + 20 and y < c[2] and y + h / 2 + 62 > c[2] - c[4] / 2 then above = false end
	local ay = above and y + h / 2 + 34 + wave * 5 or y - h / 2 - 34 - wave * 5
	place(self.arrow, x, ay)
	gui.set_rotation(self.arrow, vmath.vector3(0, 0, above and -90 or 90))
end

return M
