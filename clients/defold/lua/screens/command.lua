-- screens/command.lua — orders during a campaign battle. The player picks one regiment or a whole arm and
-- tells it to attack, stand, fall back, go somewhere... A messenger carries the order, so it is obeyed a
-- second or two later; the core decides everything else. The battle can be paused to think.

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")
local fmt = require("lua.ui.fmt")
local deploy = require("lua.screens.deploy")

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
		S.picked = {}
		return
	end
	for _, r in ipairs(S.orders.regiments) do
		local u = S.units[r.token]
		if u and not u.routed then S.own[r.token] = r end
	end
	for token in pairs(S.picked) do
		if not S.own[token] then S.picked[token] = nil end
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
	S.refresh()
	return ok ~= nil
end

local function record(token, order, focus, ranks, points)
	return string.format("%d %s %d %s %s", token, order, focus or 0, ranks and tostring(ranks) or "-", points or "-")
end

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
local function attack(S, token)
	local out = {}
	for _, r in ipairs(picked(S)) do
		local arm = arm_of(S, r.token)
		local order = r.order == "charge" and "charge" or (arm == "shot" or arm == "horseshot") and "skirmish" or arm == "horse" and "raid" or "advance"
		out[#out + 1] = record(r.token, order, token)
	end
	return #out > 0 and submit(S, { orders = table.concat(out, ";") }, "attack x" .. #out)
end

-- A spot of the ground was touched: they go there and keep their places among each other.
local function go(S, mx, my)
	local list, sx, sy = picked(S), 0, 0
	if #list == 0 then return end
	for _, r in ipairs(list) do
		sx, sy = sx + S.units[r.token].mx, sy + S.units[r.token].my
	end
	sx, sy = sx / #list, sy / #list
	local out = {}
	for _, r in ipairs(list) do
		local u = S.units[r.token]
		local x = math.max(22000, math.min(FIELD_W - 22000, mx + u.mx - sx))
		local y = math.max(12000, math.min(FIELD_H - 12000, my + u.my - sy))
		out[#out + 1] = record(r.token, "move", 0, nil, string.format("%d,%d", math.floor(x), math.floor(y)))
	end
	submit(S, { orders = table.concat(out, ";") }, "move x" .. #out)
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
			out[#out + 1] = record(r.token, order, aim, ranks, way)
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

function M.press(S, x, y)
	if not M.active(S) then return false end
	local mx, my, px, py = S.to_field(x, y)
	if not mx then return false end
	S.held = { unit = deploy.unit_at(S, mx, my, px, py), mx = mx, my = my }
	return true
end

function M.release(S, moved)
	local h = S.held
	S.held = nil
	if not h or moved or not M.active(S) then return end
	local u, some = h.unit, next(S.picked) ~= nil
	S.notice = nil
	if u and S.own[u.token] then
		if S.asks == "screen" and some then return M.give(S, "screen", u.token) end
		local only = S.picked[u.token] and next(S.picked, next(S.picked)) == nil
		S.picked = only and {} or { [u.token] = true }
	elseif u and u.low == false and some then
		attack(S, u.token)
		return
	elseif not u and some then
		go(S, h.mx, h.my)
		return
	end
	S.asks = nil
	S.refresh()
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
	for _, r in ipairs(S.orders.regiments) do
		local u = S.own[r.token] and S.units[r.token]
		if u then
			local chosen = S.picked[r.token]
			if chosen then deploy.outline(G, u, theme.gold_soft, 24) end
			if chosen or r.on_the_way then
				local pts = { { u.x, u.y } }
				for i = 1, #r.waypoints, 2 do
					local x, y = S.to_px(r.waypoints[i], r.waypoints[i + 1])
					pts[#pts + 1] = { x, y }
				end
				local foe = r.focus ~= 0 and r.order ~= "screen" and S.units[r.focus] or nil
				if foe and not foe.routed then
					pts[#pts + 1] = { foe.x, foe.y }
					if chosen then deploy.outline(G, foe, theme.red, 24) end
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
	y = deploy.caption(P, x, y, T("cl.order.pick", "Choose"))
	y = deploy.row(P, x, y, w, chips)
	if #list == 0 then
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
	y = deploy.row(P, x, y, w, buttons, #buttons > 6 and 3 or 2) - 2
	local ranks = {}
	for _, k in ipairs({ { 1, "wide" }, { 0, "normal" }, { 2, "deep" } }) do
		local on = true
		for _, r in ipairs(list) do on = on and r.ranks == k[1] end
		ranks[#ranks + 1] = { T("cl.deploy.ranks." .. k[2], k[2]), on, function() set_ranks(S, k[1]) end }
	end
	y = deploy.row(P, x, y, w, ranks) - 2
	if S.orders.cheers > 0 and #list == 1 then
		deploy.row(P, x, y, w, { { F("cl.order.cheer", "General to them! (%d)", S.orders.cheers), false, function() submit(S, { cheer = tostring(list[1].token) }, "cheer") end } })
	end
	return true
end

return M
