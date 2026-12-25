-- screens/command.lua — orders during a campaign battle. The player picks regiments (a click, a frame, the
-- cards under the field, groups on the digits) and tells them to attack, stand, fall back, go somewhere and
-- how to look there. With the mouse the right button gives the orders: a click on an enemy or on the ground,
-- twice at a run, a stroke draws the front. A finger does the same with taps and strokes; dragging one's own
-- regiment works with both. A messenger carries the order, so it is obeyed a second or two later; the core
-- decides everything else. The battle can be paused to think.

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")
local fmt = require("lua.ui.fmt")
local deploy = require("lua.screens.deploy")
local drill = require("lua.screens.drill")
local hand = require("lua.screens.hand")
local camera = require("lua.screens.camera")
local sounds = require("lua.sounds")
local siege = require("lua.screens.siege")

local M = {}

local T, F = fmt.t, fmt.f

local FIELD_W, FIELD_H = 360000, 240000
-- which arms obey what
local CAN = {
	advance = {}, hold = {}, withdraw = {}, move = {}, screen = {},
	charge = { shot = false, horseshot = false, engine = false },
	brace = { shot = false, horseshot = false, engine = false, horse = false, beast = false },
	skirmish = { foot = false, horse = false, beast = false, engine = false },
	raid = { foot = false, shot = false, beast = false, engine = false },
}
local BUTTONS = { "advance", "charge", "hold", "withdraw", "skirmish", "raid", "brace", "screen" }
local GROUPS = {
	{ "all", function() return true end },
	{ "foot", function(arm) return arm == "foot" or arm == "beast" end },
	{ "shot", function(arm) return arm == "shot" or arm == "engine" end },
	{ "horse", function(arm) return arm == "horse" or arm == "horseshot" end },
}

local function arm_of(S, token) return deploy.arm(S.ctx.types[token]) end
local function name_of(S, token) return fmt.unit("base:" .. (S.ctx.types[token] or "")) end

function M.active(S)
	return S.orders ~= nil and S.orders.open and S.view ~= nil and S.view.phase == "fighting" and not S.skipping
end

-- Reads what the regiments are doing; those that have fled cannot be picked any more.
function M.load(S)
	local fights = S.ctx and S.ctx.kind == "campaign" and S.view and S.view.phase == "fighting"
	S.orders = fights and S.gateway:battle_orders() or nil
	S.own = {}
	if not S.orders then
		if not S.plan then S.picked = {} end  -- while the army is drawn up deploy.lua picks
		return
	end
	for _, r in ipairs(S.orders.regiments) do
		local u = S.units[r.token]
		if u and not u.routed then S.own[r.token] = r end
	end
	for token in pairs(S.picked) do
		if not S.own[token] then S.picked[token] = nil end
	end
	-- the last arrows are gone: the player should hear of it
	for _, r in ipairs(S.orders.regiments) do
		if S.own[r.token] then
			local had = S.shots[r.token]
			if had and had > 0 and r.volleys == 0 and deploy.arm(S.ctx.types[r.token]) ~= "foot" then
				S.alert(F("cl.alert.shots", "%s: no missiles left", fmt.unit("base:" .. (S.ctx.types[r.token] or ""))), r.token)
			end
			S.shots[r.token] = r.volleys
		end
	end
end

-- The picked regiments in the order of the core.
local function picked(S)
	local list = {}
	for _, r in ipairs(S.orders and S.orders.regiments or {}) do
		if S.picked[r.token] and S.own[r.token] then list[#list + 1] = r end
	end
	return list
end

local function submit(S, payload, what)
	local ok, err = S.gateway:submit("battle_order", payload)
	S.notice = not ok and fmt.error_text(err) or nil
	print("SMOKE:ORDER " .. what .. (ok and "" or " refused " .. tostring(err)))
	S.asks = nil
	sounds.play(ok and "order" or "refuse", { gain = 0.7, vary = 0.05 })
	S.refresh()
	return ok ~= nil
end

-- `face`: where the front looks at the end, -1 or nil = at the enemy.
local function record(token, order, focus, ranks, points, face, run)
	local text = string.format("%.0f %s %.0f %s %s", token, order, focus or 0, ranks and tostring(ranks) or "-", points or "-")
	if run then return text .. " " .. ((face or -1) >= 0 and tostring(face) or "-") .. " run" end
	return (face or -1) >= 0 and text .. " " .. face or text
end

local function spot(x, y) return string.format("%d,%d", math.floor(x), math.floor(y)) end

-- Gives `order` to those of the picked who can obey it. An enemy already chosen stays the target.
function M.give(S, order, focus)
	local out = {}
	for _, r in ipairs(picked(S)) do
		if CAN[order][arm_of(S, r.token)] ~= false and focus ~= r.token then
			local aim = focus
			if not aim and (order == "advance" or order == "charge" or order == "raid" or order == "skirmish") and r.focus ~= 0 and r.order ~= "screen" then
				local e = S.units[r.focus]
				aim = e and not e.routed and r.focus or nil
			end
			out[#out + 1] = record(r.token, order, aim)
		end
	end
	if #out > 0 then return submit(S, { orders = table.concat(out, ";") }, order .. " x" .. #out) end
	return false
end

-- An enemy was touched: everybody goes for him in the way of his arm.
local function attack(S, token, hard)
	local out = {}
	for _, r in ipairs(picked(S)) do
		local arm = arm_of(S, r.token)
		local order = (hard or r.order == "charge") and CAN.charge[arm] ~= false and "charge" or (arm == "shot" or arm == "horseshot") and "skirmish" or arm == "horse" and "raid" or "advance"
		out[#out + 1] = record(r.token, order, token)
	end
	local foe = S.units[token]
	if #out > 0 and foe then S.ping(foe.x, foe.y, theme.red, math.max(foe.hw, 20)) end
	return #out > 0 and submit(S, { orders = table.concat(out, ";") }, (hard and "charge x" or "attack x") .. #out)
end

-- A spot of the ground was touched: they go there and keep their places among each other. `from` is the
-- regiment that was dragged there; without it the middle of the company goes to the spot.
local function go(S, mx, my, run, from)
	local list, sx, sy = picked(S), 0, 0
	if #list == 0 then return end
	run = run or S.haste
	if from then
		sx, sy = from.mx, from.my
	else
		for _, r in ipairs(list) do
			sx, sy = sx + S.units[r.token].mx, sy + S.units[r.token].my
		end
		sx, sy = sx / #list, sy / #list
	end
	local px, py = S.to_px(mx, my)
	S.ping(px, py, theme.gold_soft, 16)
	local out, walls = {}, 0
	for _, r in ipairs(list) do
		local u = S.units[r.token]
		local x = math.max(22000, math.min(FIELD_W - 22000, mx + u.mx - sx))
		local y = math.max(12000, math.min(FIELD_H - 12000, my + u.my - sy))
		local what, at = siege.meaning(S, arm_of(S, r.token), x, my)
		if what then
			-- at the wall an order means the ram, the ladders or the stones
			out[#out + 1] = record(r.token, "advance", 0, nil, spot(at, siege.WALL_Y))
			walls = walls + 1
		else
			if S.siege then x, y = siege.stand(S, arm_of(S, r.token), x, y, 9000) end
			out[#out + 1] = record(r.token, "move", 0, nil, spot(x, y), nil, run)
		end
	end
	submit(S, { orders = table.concat(out, ";") }, (walls > 0 and "storm x" or run and "run x" or "move x") .. #out)
end

-- Where each of the picked stands or is going to, and how it looks or will look there.
local function bound_for(S)
	local out = {}
	for _, r in ipairs(picked(S)) do
		local u, n = S.units[r.token], #r.waypoints
		local going = r.order == "move" and n > 0
		out[#out + 1] = { token = r.token, x = going and r.waypoints[n - 1] or u.mx, y = going and r.waypoints[n] or u.my,
			face = r.face >= 0 and r.face or u.face, ranks = r.ranks, going = going, run = r.run, order = r.order }
	end
	return out
end

local function march_to(S, places, what)
	local out = {}
	for _, p in ipairs(places) do
		local run = S.haste
		if S.siege then
			local _, reach = drill.reach(20000, 5000, p.face or 0)
			p.x, p.y = siege.stand(S, arm_of(S, p.token), p.x, p.y, reach)
		end
		out[#out + 1] = record(p.token, "move", 0, p.ranks, spot(p.x, p.y), p.face, run)
		local x, y = S.to_px(p.x, p.y)
		S.ping(x, y, theme.gold_soft, 14)
	end
	if #out > 0 then submit(S, { orders = table.concat(out, ";") }, what .. " x" .. #out) end
end

-- Turns the picked by an angle: one regiment on the spot, a company wheels as one body.
function M.turn(S, by)
	local places = bound_for(S)
	if #places == 0 then return end
	if #places > 1 then return march_to(S, drill.turn(places, by), "turn") end
	local p = places[1]
	local face = math.floor(p.face + by) % 360000
	submit(S, { orders = p.going and record(p.token, "move", 0, nil, spot(p.x, p.y), face, p.run)
		or record(p.token, p.order == "brace" and "brace" or "hold", 0, nil, nil, face) }, "turn x1")
end

-- Burning arrows: who of the picked has them, and whether they all shoot them already.
function M.flames(S)
	local can, lit = {}, true
	for _, r in ipairs(picked(S)) do
		if r.can_burn then can[#can + 1], lit = r.token, lit and r.burning end
	end
	return can, lit and #can > 0
end

function M.set_fire(S, on)
	local can = M.flames(S)
	if #can == 0 then return false end
	for i, token in ipairs(can) do can[i] = string.format("%.0f", token) end
	local ok = submit(S, { flame = (on and "1 " or "0 ") .. table.concat(can, " ") }, (on and "fire x" or "plain x") .. #can)
	if ok and on then
		S.notice = T("cl.order.fire.note", "Shorter and weaker shots, but they frighten")
		S.refresh()
	end
	return ok
end

-- At a run or in step: also for those who are on their way.
function M.set_haste(S, on)
	S.haste = on
	local out = {}
	for _, p in ipairs(bound_for(S)) do
		local r = S.own[p.token]
		if p.going and p.run ~= on then out[#out + 1] = record(p.token, "move", 0, nil, spot(p.x, p.y), r.face, on) end
	end
	if #out > 0 then submit(S, { orders = table.concat(out, ";") }, (on and "run x" or "walk x") .. #out) else S.refresh() end
end

local function set_ranks(S, ranks)
	local out = {}
	for _, r in ipairs(picked(S)) do
		if r.ranks ~= ranks then
			local points = {}
			for i = 1, #r.waypoints, 2 do points[#points + 1] = string.format("%d,%d", r.waypoints[i], r.waypoints[i + 1]) end
			local order = r.order == "reserve" and "hold" or r.order
			if order == "move" and #points == 0 then order = "hold" end
			local way = (order == "move" or order == "advance" or order == "raid") and #points > 0 and table.concat(points, "/") or nil
			local aim = (order == "hold" or order == "brace" or order == "move" or order == "withdraw") and 0 or r.focus
			local stands = order == "hold" or order == "brace" or order == "move"
			out[#out + 1] = record(r.token, order, aim, ranks, way, stands and r.face or nil, order == "move" and r.run)
		end
	end
	if #out > 0 then submit(S, { orders = table.concat(out, ";") }, "ranks" .. ranks .. " x" .. #out) end
end

local function pick_group(S, test)
	local all, same = {}, true
	for token in pairs(S.own) do
		if test(arm_of(S, token)) then all[token] = true end
	end
	for token in pairs(all) do same = same and S.picked[token] end
	for token in pairs(S.picked) do same = same and all[token] end
	S.picked, S.asks = same and {} or all, nil
	S.refresh()
end

-- ---------------------------------------------------------------------- pointer

local HAND = {}

function HAND.own(S, token) return S.own[token] ~= nil end

function HAND.choose(S, set)
	S.picked, S.asks, S.notice = set, nil, nil
	if next(set) then sounds.play("pick", { gain = 0.6, vary = 0.08 }) end
	S.refresh()
end

function HAND.places(S)
	local out = {}
	for _, r in ipairs(picked(S)) do out[#out + 1] = { token = r.token, x = S.units[r.token].mx, y = S.units[r.token].my } end
	return out
end

function HAND.fall_in(S, places) march_to(S, places, "line") end

-- One's own regiment is drawn somewhere: an arrow goes with the pointer.
function HAND.carry(S, h, x, y)
	if not S.picked[h.unit.token] then
		S.picked = { [h.unit.token] = true }
		S.refresh()
	end
	local mx, my, px, py = S.to_field(x, y, true)
	local foe = deploy.unit_at(S, mx, my, px, py)
	h.foe = foe and foe.side ~= h.unit.side and foe or nil
	kit.delete(S.hand_marks)
	S.hand_marks = kit.group(S.label_root, 0, 0)
	deploy.k = S.ui
	deploy.arrow(S.hand_marks, { { h.unit.x, h.unit.y }, { h.foe and h.foe.x or px, h.foe and h.foe.y or py } }, h.foe and theme.rgb(255, 120, 90) or theme.gold_soft, 4)
	if h.foe then deploy.outline(S.hand_marks, h.foe, theme.red, 24) end
end

function HAND.drop(S, h, x, y)
	if h.foe then return attack(S, h.foe.token) end
	local mx, my = S.to_field(x, y, true)
	if mx > 0 and my > 0 and mx < FIELD_W and my < FIELD_H then go(S, mx, my, false, h.unit) end
end

function HAND.point(S, h, double)
	local u, some = h.unit, next(S.picked) ~= nil
	local orders = h.btn == "right" or (h.btn == "left" and kit.view.touch)
	S.notice = nil
	if h.btn == "middle" then return end
	if u and S.own[u.token] then
		if S.asks == "screen" and some and not S.picked[u.token] then return M.give(S, "screen", u.token) end
		if h.btn == "right" then return end
		local set = {}
		if double then
			-- twice: everybody of the same arm
			for token in pairs(S.own) do set[token] = arm_of(S, token) == arm_of(S, u.token) or nil end
		elseif h.shift then
			for token in pairs(S.picked) do set[token] = true end
			set[u.token] = not set[u.token] or nil
		else
			local only = S.picked[u.token] and next(S.picked, next(S.picked)) == nil
			set[u.token] = not (only and kit.view.touch) or nil
		end
		return HAND.choose(S, set)
	end
	if orders and some then
		if u and u.low == false then return attack(S, u.token, double) end
		if not u then return go(S, h.mx, h.my, double) end
		return
	end
	if some or S.asks then HAND.choose(S, {}) end
end

function M.press(S, x, y, btn, shift)
	if not M.active(S) then return false end
	return hand.press(S, HAND, x, y, btn, shift, deploy.unit_at)
end

M.HAND = HAND

-- ---------------------------------------------------------------------- keyboard

local KEY_ORDER = { charge = "charge", hold = "hold", withdraw = "withdraw", brace = "brace" }

-- Returns true when the key meant something.
function M.key(S, name, shift)
	if not M.active(S) then return false end
	local digit = tonumber(name)
	if digit then
		if shift then
			S.groups[digit] = next(S.picked) and {} or nil
			for token in pairs(S.picked) do
				for _, set in pairs(S.groups) do set[token] = nil end
				S.groups[digit][token] = true
			end
			S.refresh()
		elseif S.groups[digit] then
			local set, x, y, n, same = {}, 0, 0, 0, true
			for token in pairs(S.groups[digit]) do
				if S.own[token] then
					set[token], x, y, n, same = true, x + S.units[token].x, y + S.units[token].y, n + 1, same and S.picked[token]
				end
			end
			if same and n > 0 then camera.go_to(S, x / n, y / n) end  -- called again: show me where they are
			HAND.choose(S, set)
		end
		return true
	end
	if name == "all" then
		local set = {}
		for token in pairs(S.own) do set[token] = true end
		HAND.choose(S, set)
	elseif name == "next" then
		local list, at = S.orders.regiments, 0
		for i, r in ipairs(list) do at = S.picked[r.token] and i or at end
		for i = 1, #list do
			local r = list[(at + i - 1) % #list + 1]
			if S.own[r.token] then HAND.choose(S, { [r.token] = true }) break end
		end
	elseif next(S.picked) == nil then return false
	elseif KEY_ORDER[name] then M.give(S, KEY_ORDER[name])
	elseif name == "loose" then
		-- the way of their arm: marksmen shoot and draw back, horse strikes and rides off
		if not M.give(S, "skirmish") then M.give(S, "raid") end
	elseif name == "run" then M.set_haste(S, not S.haste)
	elseif name == "fire" then
		local _, lit = M.flames(S)
		M.set_fire(S, not lit)
	elseif name == "turn_left" then M.turn(S, 15000)
	elseif name == "turn_right" then M.turn(S, -15000)
	else return false end
	return true
end

function M.escape(S)
	if not M.active(S) or not (next(S.picked) or S.asks) then return false end
	S.picked, S.asks, S.notice = {}, nil, nil
	S.refresh()
	return true
end

function M.pause(S, on)
	if not (S.view and S.view.phase == "fighting") then return end
	S.paused = on
	print("SMOKE:PAUSE " .. tostring(on))
	S.refresh()
end

-- ---------------------------------------------------------------------- picture

-- Who is picked, where they go and whom they fight. Drawn anew with the panel, four times a second.
function M.draw(S)
	kit.delete(S.order_marks)
	S.order_marks = nil
	if not M.active(S) then return end
	local G = kit.group(S.plan_root, 0, 0)
	S.order_marks = G
	deploy.k = S.ui
	for _, r in ipairs(S.orders.regiments) do
		local u = S.own[r.token] and S.units[r.token]
		if u then
			local chosen = S.picked[r.token]
			-- in the thick of it the frames step back: the men should be seen
			if chosen then deploy.outline(G, u, theme.with_alpha(theme.gold_soft, u.contact and 0.45 or 1), 24) end
			if chosen or r.on_the_way then
				local pts = { { u.x, u.y } }
				for i = 1, #r.waypoints, 2 do
					local x, y = S.to_px(r.waypoints[i], r.waypoints[i + 1])
					pts[#pts + 1] = { x, y }
				end
				local n = #r.waypoints
				if n > 0 and r.order == "move" and r.face >= 0 then
					hand.ghost(S, G, { token = r.token, x = r.waypoints[n - 1], y = r.waypoints[n], face = r.face, ranks = r.ranks }, chosen and theme.gold_soft or theme.cream, 0.7)
				end
				local foe = r.focus ~= 0 and r.order ~= "screen" and S.units[r.focus] or nil
				if foe and not foe.routed then
					pts[#pts + 1] = { foe.x, foe.y }
					if chosen then deploy.outline(G, foe, theme.with_alpha(theme.red, foe.contact and 0.4 or 0.9), 24) end
				end
				deploy.arrow(G, pts, theme.with_alpha(chosen and theme.gold_soft or theme.cream, 0.85), 3)
			end
			if u.order_shown ~= r.order or u.order_way ~= r.on_the_way or not u.badge then
				u.order_shown, u.order_way = r.order, r.on_the_way
				if u.badge then kit.delete(u.badge) end
				u.badge = kit.group(u.tag, -40, 30)
				kit.box({ parent = u.badge, x = 0, y = 0, w = 38, h = 38, image = "circle", color = r.on_the_way and theme.rgb(170, 120, 30, 0.95) or theme.rgb(30, 18, 10, 0.8) })
				kit.icon(u.badge, 0, 0, 27, r.on_the_way and "hourglass" or deploy.ORDER_ICON[r.order] or "march")
			end
		end
	end
end

-- ---------------------------------------------------------------------- panel

-- The lower part of the side panel while the battle goes on; returns true when it took the place of the
-- list of regiments.
function M.panel(S, P, x, y, w)
	if not M.active(S) then return false end
	local list = picked(S)
	local chips = {}
	for _, g in ipairs(GROUPS) do
		local n = 0
		for token in pairs(S.own) do n = n + (g[2](arm_of(S, token)) and 1 or 0) end
		if n > 0 then chips[#chips + 1] = { T("cl.order.group." .. g[1], g[1]), false, function() pick_group(S, g[2]) end } end
	end
	if #list == 0 then
		y = deploy.caption(P, x, y, T("cl.order.pick", "Choose"))
		y = deploy.row(P, x, y, w, chips)
		local hint = S.orders.general_leads and T("cl.order.general.on", "The general gives the orders. You can still step in.") or fmt.by_hand("cl.order.hint", "Click your regiment, then an enemy, a place on the field or an order.")
		y = deploy.paragraph(P, x, y + 6, w, hint, theme.gold_soft, 0.92) - 18
		deploy.row(P, x, y, w, { { T("cl.order.general", "Let the general lead"), S.orders.general_leads, function()
			submit(S, { lead = S.orders.general_leads and "0" or "1" }, "lead")
		end } })
		return false, y - 44
	end
	-- who it is and how he is doing
	local men, morale, tired, shots, way = 0, 0, 0, 0, false
	for _, r in ipairs(list) do
		local u = S.units[r.token]
		men, morale, tired, way = men + (u.men or 0), morale + u.pct, tired + r.fatigue / 1000, way or r.on_the_way
		if arm_of(S, r.token) ~= "foot" then shots = math.max(shots, r.volleys) end
	end
	y = y - 6
	local title = #list == 1 and name_of(S, list[1].token) or F("cl.order.many", "%d {regiment|regiments}", #list)
	local n = kit.text({ parent = P, x = x, y = y, w = w - 100, h = 24, font = "heading", scale = 0.6, text = title })
	kit.fit_text(n, w - 110, 0.6, 0.4)
	kit.text({ parent = P, x = x + w, y = y, w = 100, h = 18, pivot = gui.PIVOT_E, color = theme.ink_soft, text = F("cl.deploy.men", "%d men", men) })
	local state = F("cl.order.state", "Morale %d%% · fatigue %d%%", math.floor(morale / #list), math.floor(tired / #list))
	if shots > 0 then state = state .. " · " .. F("cl.order.shots", "%d {volley|volleys}", shots) end
	local s = kit.text({ parent = P, x = x, y = y - 22, w = w, h = 18, color = theme.ink_soft, text = state })
	kit.fit_text(s, w, 1, 0.6)
	local now = way and T("cl.order.way", "The messenger is on his way") or #list == 1 and F("cl.order.now", "Now: %s", T("cl.order." .. list[1].order, list[1].order)) or ""
	local t = kit.text({ parent = P, x = x, y = y - 42, w = w, h = 18, color = way and theme.gold_soft or theme.ink, text = S.asks and T("cl.order.ask", "Touch the regiment to cover") or S.notice or now })
	kit.fit_text(t, w, 1, 0.6)
	y = y - 70
	-- the orders this company can obey
	local buttons = {}
	for _, o in ipairs(BUTTONS) do
		local able, on = false, true
		for _, r in ipairs(list) do
			if CAN[o][arm_of(S, r.token)] ~= false then able = true end
			on = on and r.order == o
		end
		if able and (o ~= "screen" or #S.orders.regiments > 1) then
			buttons[#buttons + 1] = { T("cl.order." .. o, o), on or (o == "screen" and S.asks == "screen"), function()
				if o == "screen" then
					S.asks = S.asks ~= "screen" and "screen" or nil
					S.refresh()
				else
					M.give(S, o)
				end
			end }
		end
	end
	local can, lit = M.flames(S)
	if #can > 0 then buttons[#buttons + 1] = { T("cl.order.fire", "Fire arrows"), lit, function() M.set_fire(S, not lit) end } end
	y = deploy.row(P, x, y, w, buttons, #buttons > 6 and 3 or 2) - 2
	local ranks = {}
	for _, k in ipairs({ { 1, "wide" }, { 0, "normal" }, { 2, "deep" } }) do
		local on = true
		for _, r in ipairs(list) do on = on and r.ranks == k[1] end
		ranks[#ranks + 1] = { T("cl.deploy.ranks." .. k[2], k[2]), on, function() set_ranks(S, k[1]) end }
	end
	y = deploy.row(P, x, y, w, ranks) - 2
	local out = {}
	local places = siege.storms(S) and deploy.wall_row(S, list, function(token, at)
		out[#out + 1] = record(token, "advance", 0, nil, spot(at, siege.WALL_Y))
	end, function()
		submit(S, { orders = table.concat(out, ";") }, "storm x" .. #out)
	end)
	if places then y = deploy.row(P, x, y, w, places) - 2 end
	local burn = deploy.burn_row(S, list, function(token, ex, ey)
		out[#out + 1] = record(token, "move", 0, nil, spot(ex, ey), nil, true)
	end, function()
		submit(S, { orders = table.concat(out, ";") }, "burn x" .. #out)
	end)
	if siege.sallies(S) then
		burn = burn or {}
		burn[#burn + 1] = { T("cl.siege.home", "Back to the city"), false, function()
			out = {}
			for _, r in ipairs(list) do
				local hx, hy = siege.home()
				out[#out + 1] = record(r.token, "move", 0, nil, spot(hx, hy), nil, true)
			end
			submit(S, { orders = table.concat(out, ";") }, "home x" .. #out)
		end }
		y = deploy.row(P, x, y, w, burn) - 2
	end
	y = deploy.row(P, x, y, w, {
		{ T("cl.order.turn_left", "Turn left"), false, function() M.turn(S, 30000) end },
		{ T("cl.order.run", "At a run"), S.haste, function() M.set_haste(S, not S.haste) end },
		{ T("cl.order.turn_right", "Turn right"), false, function() M.turn(S, -30000) end },
	}) - 2
	if S.orders.cheers > 0 and #list == 1 then
		deploy.row(P, x, y, w, { { F("cl.order.cheer", "General to them! (%d)", S.orders.cheers), false, function() submit(S, { cheer = tostring(list[1].token) }, "cheer") end } })
	end
	return true
end

return M
