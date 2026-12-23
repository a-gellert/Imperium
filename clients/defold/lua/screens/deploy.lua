-- screens/deploy.lua — the player draws up his army before a campaign battle: drags the regiments
-- inside his zone, chooses how deep they stand and gives every one its own order. The core keeps the
-- plan: each change is sent as a "deploy" command and the plan is read back; what the core refuses
-- is undone here.

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")
local fmt = require("lua.ui.fmt")

local M = {}

local T, F = fmt.t, fmt.f
local function v3(x, y) return vmath.vector3(x, y, 0) end

-- What every arm can be told; the core refuses the rest (suits() of battle.cpp).
local ARM = { slingers = "shot", archers = "shot", javelineers = "shot", velites = "shot", peltasts = "shot", cretan_archers = "shot", balearic_slingers = "shot",
	horse_archers = "horseshot", numidian_cavalry = "horseshot", scythian_archers = "horseshot",
	light_cavalry = "horse", shock_cavalry = "horse", noble_cavalry = "horse", chariots = "horse",
	war_elephants = "beast", war_dogs = "beast", ballista = "engine" }
local ORDERS = {
	foot = { "advance", "charge", "hold", "brace", "reserve", "screen" },
	shot = { "skirmish", "advance", "hold", "reserve", "screen" },
	horseshot = { "skirmish", "raid", "advance", "hold", "reserve", "screen" },
	horse = { "raid", "charge", "advance", "hold", "reserve", "screen" },
	beast = { "advance", "charge", "hold", "reserve", "screen" },
	engine = { "advance", "hold", "reserve", "screen" },
}
local ORDER_ICON = { advance = "march", hold = "walls", reserve = "hourglass", screen = "alliance", charge = "battle", brace = "spearmen", skirmish = "archers", raid = "light_cavalry", move = "roads", withdraw = "peace" }
local AIMED = { advance = true, charge = true, raid = true, skirmish = true }  -- orders with an enemy to go for
local ROUTED = { advance = true, raid = true }                                  -- orders with a way to follow
M.ORDER_ICON = ORDER_ICON
function M.arm(unit_type) return ARM[unit_type] or "foot" end
local CONDITIONS = { "near60", "line", "ally", "t30", "t60" }
local RANKS = { { 1, "wide" }, { 0, "normal" }, { 2, "deep" } }
local STANCES = { "standard", "attack", "hold", "flank", "generals" }
local MAX_POINTS = 6
local GRID = 1000

local function unit_name(S, token) return fmt.unit("base:" .. (S.ctx.types[token] or "")) end

function M.active(S)
	return S.plan ~= nil and S.view ~= nil and S.view.phase == "deployment"
end

local function by_token(S, token)
	for _, r in ipairs(S.plan and S.plan.regiments or {}) do
		if r.token == token then return r end
	end
	return nil
end

-- Reads the plan of the core; without one (the skirmish) there is nothing to draw up.
function M.load(S)
	local v = S.view
	local open = S.ctx.kind == "campaign" and v and v.phase == "deployment"
	S.plan = open and S.gateway:battle_plan() or nil
	if S.plan and #S.plan.regiments == 0 then S.plan = nil end
end

local function encode(plan)
	local out = {}
	for _, r in ipairs(plan.regiments) do
		local points = {}
		if ROUTED[r.order] then
			for i = 1, #r.waypoints, 2 do points[#points + 1] = string.format("%d,%d", r.waypoints[i], r.waypoints[i + 1]) end
		end
		local reserve = r.order == "reserve"
		local focus = (AIMED[r.order] or r.order == "screen") and r.focus or 0
		out[#out + 1] = string.format("%d %d %d %d %s %d %s %d %s", r.token, r.x, r.y, r.ranks, r.order, reserve and 0 or r.delay,
			reserve and r.condition or "-", focus, #points > 0 and table.concat(points, "/") or "-")
	end
	return table.concat(out, ";")
end

local function copy(plan)
	local out = {}
	for k, v in pairs(plan) do out[k] = v end
	out.regiments = {}
	for i, r in ipairs(plan.regiments) do
		local n = {}
		for k, v in pairs(r) do n[k] = v end
		n.waypoints = { unpack(r.waypoints) }
		out.regiments[i] = n
	end
	return out
end

local function send(S, payload)
	local ok, err = S.gateway:submit("deploy", payload)
	M.load(S)
	S.drag = nil
	S.notice = not ok and fmt.error_text(err) or nil
	if ok then print("SMOKE:DEPLOY ok " .. (payload.stance or "orders")) else print("SMOKE:DEPLOY refused " .. tostring(err)) end
	S.refresh()
	return ok ~= nil
end

-- `change` edits a copy of the plan; the core has the last word.
local function edit(S, change)
	local next_plan = copy(S.plan)
	local own = {}
	for _, r in ipairs(next_plan.regiments) do own[r.token] = r end
	if change(own, next_plan) == false then return false end
	local ok = send(S, { plan = encode(next_plan) })
	if ok then S.own_plan = true end
	return ok
end

function M.set_stance(S, stance)
	S.sel, S.asks = nil, nil
	if send(S, { stance = stance }) then
		S.stance, S.own_plan = stance, false
		print("SMOKE:STANCE " .. stance)
	end
	S.refresh()
end

-- ---------------------------------------------------------------------- places

local function extent(S, r)
	local u = S.units[r.token]
	local e = S.extent(u and u.formation or 0, r.ranks)
	return e.hw, e.hd
end

-- Keeps a regiment inside the zone of its side.
local function clamp_place(S, r, x, y)
	local p = S.plan
	local hw, hd = extent(S, r)
	local y0 = p.player_side == 0 and 0 or p.height - p.depth
	local function snap(v, low, high)
		return math.max(math.ceil(low / GRID) * GRID, math.min(math.floor(high / GRID) * GRID, math.floor(v / GRID + 0.5) * GRID))
	end
	return snap(x, hw, p.width - hw), snap(y, y0 + hd, y0 + p.depth - hd)
end

-- The regiment of the plan that stands in the way, or true for one of an ally.
local function overlapped(S, plan, r)
	local hw, hd = extent(S, r)
	for _, o in ipairs(plan.regiments) do
		if o ~= r then
			local ow, od = extent(S, o)
			if math.abs(o.x - r.x) < hw + ow and math.abs(o.y - r.y) < hd + od then return o end
		end
	end
	for _, u in ipairs(S.order) do
		if u.side == plan.player_side and not by_token(S, u.token) then
			local e = S.extent(u.formation, u.ranks)
			if math.abs(u.mx - r.x) < hw + e.hw and math.abs(u.my - r.y) < hd + e.hd then return true end
		end
	end
	return nil
end

-- Puts a regiment down. On another one they change places; with no room there it goes to the nearest
-- free spot.
local function put(S, token, x, y)
	edit(S, function(own, plan)
		local r = own[token]
		local ox, oy = r.x, r.y
		r.x, r.y = clamp_place(S, r, x, y)
		local other = overlapped(S, plan, r)
		if not other then return end
		if other ~= true then
			local bx, by = other.x, other.y
			r.x, r.y = clamp_place(S, r, bx, by)
			other.x, other.y = clamp_place(S, other, ox, oy)
			if not overlapped(S, plan, r) and not overlapped(S, plan, other) then return end
			other.x, other.y = bx, by
		end
		local best, px, py
		for dx = -12, 12 do
			for dy = -6, 6 do
				r.x, r.y = clamp_place(S, r, x + dx * 5000, y + dy * 5000)
				local d = (r.x - x) ^ 2 + (r.y - y) ^ 2
				if (not best or d < best) and not overlapped(S, plan, r) then best, px, py = d, r.x, r.y end
			end
		end
		if not best then return false end
		r.x, r.y = px, py
	end)
end

-- ---------------------------------------------------------------------- pointer

local function unit_at(S, mx, my, px, py)
	local best, dist
	for _, u in ipairs(S.order) do
		if not u.routed then
			local dx, dy = math.max(0, math.abs(px - u.x) - u.hw), math.max(0, math.abs(py - u.y) - u.hd)
			if u.bx then  -- the banner counts as well
				local ex, ey = math.max(0, math.abs(px - u.bx) - 18), math.max(0, math.abs(py - u.by) - 27)
				if ex * ex + ey * ey < dx * dx + dy * dy then dx, dy = ex, ey end
			end
			local d = dx * dx + dy * dy
			if d <= 144 and (not dist or d < dist) then best, dist = u, d end
		end
	end
	return best
end

M.unit_at = unit_at

-- True when the press is the business of the field: a regiment is taken in hand or a point is chosen.
function M.press(S, x, y)
	if not M.active(S) then return false end
	local mx, my, px, py = S.to_field(x, y)
	if not mx then return false end
	local u = unit_at(S, mx, my, px, py)
	S.held = { unit = u, mx = mx, my = my, own = u and by_token(S, u.token) or nil }
	return true
end

function M.move(S, x, y)
	local h = S.held
	if not h or not h.own or not M.active(S) then return end
	local mx, my = S.to_field(x, y, true)
	local nx, ny = clamp_place(S, h.own, h.own.x + mx - h.mx, h.own.y + my - h.my)
	if not S.drag then
		S.sel, S.asks = h.own.token, nil
		S.drag = { token = h.own.token, x = nx, y = ny }
		S.refresh()
	end
	S.drag.x, S.drag.y = nx, ny
	S.place()
	M.draw(S)
end

local function answer_question(S, token)
	local ask, sel = S.asks, S.sel
	S.asks = nil
	edit(S, function(own)
		local r = own[sel]
		if ask == "screen" then r.order, r.focus, r.waypoints = "screen", token, {}
		else r.order, r.condition, r.focus, r.waypoints = "reserve", "ally" .. token, 0, {} end
	end)
end

function M.release(S, x, y, moved)
	local h = S.held
	S.held = nil
	if not h or not M.active(S) then return end
	if S.drag then
		local d = S.drag
		put(S, d.token, d.x, d.y)
		return
	end
	if moved then return end
	local sel = S.sel and by_token(S, S.sel)
	if h.own then
		if S.asks and sel and h.own.token ~= S.sel then return answer_question(S, h.own.token) end
		S.sel, S.asks, S.look = S.sel ~= h.own.token and h.own.token or nil, nil, nil
	elseif h.unit and h.unit.side ~= S.plan.player_side then
		if sel and AIMED[sel.order] then
			local token = h.unit.token
			edit(S, function(own) own[S.sel].focus = own[S.sel].focus ~= token and token or 0 end)
			return
		end
		S.sel, S.look = nil, S.look ~= h.unit.token and h.unit.token or nil
	elseif sel and ROUTED[sel.order] and not h.unit then
		if #sel.waypoints >= MAX_POINTS * 2 then return end
		edit(S, function(own)
			local w = own[S.sel].waypoints
			w[#w + 1], w[#w + 2] = math.floor(h.mx), math.floor(h.my)
		end)
		return
	else
		S.sel, S.asks, S.look = nil, nil, nil
	end
	S.notice = nil
	S.refresh()
end

function M.escape(S)
	if not M.active(S) or not (S.sel or S.asks or S.look) then return false end
	S.sel, S.asks, S.look, S.notice = nil, nil, nil, nil
	S.refresh()
	return true
end

-- ---------------------------------------------------------------------- picture

local function segment(parent, x0, y0, x1, y1, color, width)
	local dx, dy = x1 - x0, y1 - y0
	local len = math.sqrt(dx * dx + dy * dy)
	if len < 2 then return end
	local n = math.max(1, math.floor(len / 14))
	local ang = math.deg(math.atan2(dy, dx))
	for i = 0, n - 1 do
		local k = (i + 0.5) / n
		local d = kit.box({ parent = parent, x = x0 + dx * k, y = y0 + dy * k, w = math.min(9, len / n * 0.65), h = width, image = "white", color = color })
		gui.set_rotation(d, v3(0, 0) + vmath.vector3(0, 0, ang))
	end
	return ang
end

local function arrow(parent, points, color, width)
	local ang
	for i = 2, #points do ang = segment(parent, points[i - 1][1], points[i - 1][2], points[i][1], points[i][2], color, width) or ang end
	if not ang then return end
	local last = points[#points]
	local head = kit.box({ parent = parent, x = last[1], y = last[2], w = 20, h = 20, image = "arrow", color = color })
	gui.set_rotation(head, vmath.vector3(0, 0, ang))
end

local function outline(parent, u, color, grow)
	kit.box({ parent = parent, x = u.x, y = u.y, w = u.hw * 2 + grow, h = u.hd * 2 + grow, image = "focus", slice = 20, color = color })
end

M.arrow, M.outline = arrow, outline

local function nearest_enemy(S, x, y)
	local best, dist
	for _, u in ipairs(S.order) do
		if u.side ~= S.plan.player_side then
			local d = (u.x - x) ^ 2 + (u.y - y) ^ 2
			if not dist or d < dist then best, dist = u, d end
		end
	end
	return best
end

-- The zone of the player, routes, targets and marks of the orders.
function M.draw(S)
	kit.delete(S.marks)
	kit.delete(S.marks_top)
	S.marks, S.marks_top = nil, nil
	if S.view and S.view.phase == "fighting" then return end  -- see command.lua
	for _, u in ipairs(S.order or {}) do
		if u.badge then kit.delete(u.badge) u.badge = nil end
	end
	if not M.active(S) then return end
	S.marks = kit.group(S.plan_root, 0, 0)
	S.marks_top = kit.group(S.label_root, 0, 0)
	local p = S.plan
	local y0 = p.player_side == 0 and 0 or p.height - p.depth
	local ax, ay = S.to_px(0, y0)
	local bx, by = S.to_px(p.width, y0 + p.depth)
	local cx, cy, w, h = (ax + bx) / 2, (ay + by) / 2, math.abs(bx - ax), math.abs(by - ay)
	kit.box({ parent = S.marks, x = cx, y = cy, w = w, h = h, image = "white", color = theme.rgb(255, 214, 120, 0.12) })
	segment(S.marks, cx - w / 2, cy + h / 2, cx + w / 2, cy + h / 2, theme.rgb(255, 226, 150, 0.75), 2)
	for _, r in ipairs(p.regiments) do
		local u = S.units[r.token]
		if u then
			local chosen = r.token == S.sel
			local color = theme.with_alpha(chosen and theme.gold_soft or theme.cream, chosen and 1 or 0.55)
			if AIMED[r.order] then
				local pts = { { u.x, u.y } }
				for i = 1, #r.waypoints, 2 do
					local x, y = S.to_px(r.waypoints[i], r.waypoints[i + 1])
					pts[#pts + 1] = { x, y }
					kit.box({ parent = S.marks_top, x = x, y = y, w = chosen and 13 or 9, h = chosen and 13 or 9, image = "circle", color = color })
				end
				local foe = r.focus ~= 0 and S.units[r.focus] or nil
				if foe then pts[#pts + 1] = { foe.x, foe.y }
				elseif #r.waypoints == 0 then
					-- it will go for the nearest enemy: only show the way it sets out
					local e = nearest_enemy(S, u.x, u.y)
					if e then
						local d = math.sqrt((e.x - u.x) ^ 2 + (e.y - u.y) ^ 2)
						local k = math.min(1, (chosen and 150 or 84) / math.max(1, d))
						pts[#pts + 1] = { u.x + (e.x - u.x) * k, u.y + (e.y - u.y) * k }
					end
				end
				arrow(S.marks_top, pts, color, chosen and 4 or 3)
				if foe and chosen then outline(S.marks_top, foe, theme.red, 26) end
			elseif chosen and r.order == "screen" and S.units[r.focus] then
				outline(S.marks_top, S.units[r.focus], theme.green, 22)
			elseif chosen and r.order == "reserve" and string.sub(r.condition, 1, 4) == "ally" then
				local ally = S.units[tonumber(string.sub(r.condition, 5))]
				if ally then outline(S.marks_top, ally, theme.green, 22) end
			end
			if chosen then outline(S.marks_top, u, theme.gold_soft, 26) end
			u.badge = kit.group(u.tag, 40, 30)
			kit.box({ parent = u.badge, x = 0, y = 0, w = 40, h = 40, image = "circle", color = theme.rgb(30, 18, 10, 0.85) })
			kit.icon(u.badge, 0, 0, 30, ORDER_ICON[r.order] or "march")
			if r.delay > 0 and r.order ~= "reserve" then
				kit.text({ parent = u.badge, x = 0, y = -34, w = 60, h = 24, pivot = gui.PIVOT_CENTER, scale = 1.5, color = theme.gold_soft, outline = theme.shadow,
					text = F("cl.deploy.sec", "%d s", r.delay) })
			end
		end
	end
	local look = S.look and S.units[S.look]
	if look then outline(S.marks_top, look, theme.red, 26) end
	local note = S.asks and T("cl.deploy.ask", "Now touch the regiment it should watch over") or S.notice
	if note then
		local n = kit.group(S.marks_top, cx, cy + h / 2 + 34)
		kit.box({ parent = n, x = 0, y = 0, w = 560, h = 34, image = "bar", slice = 12, color = theme.rgb(28, 16, 8, 0.9) })
		local t = kit.text({ parent = n, x = 0, y = 0, w = 540, h = 24, pivot = gui.PIVOT_CENTER, text = note, color = S.asks and theme.gold_soft or theme.red_dark })
		kit.fit_text(t, 536, 1.05, 0.6)
	end
end

-- ---------------------------------------------------------------------- panel

local function paragraph(P, x, y, w, text, color, scale)
	local n = kit.text({ parent = P, x = x, y = y, w = w, h = 90, wrap = true, text = text, color = color or theme.ink_soft, scale = scale or 0.92 })
	gui.set_pivot(n, gui.PIVOT_NW)
	return y - kit.text_height(n, w)
end

M.paragraph = paragraph

-- One row of buttons; list = { { text, active, on_click } }.
local function row(P, x, y, w, list, columns)
	columns = columns or #list
	local bw = (w - (columns - 1) * 6) / columns
	for i, b in ipairs(list) do
		local col, line = (i - 1) % columns, math.floor((i - 1) / columns)
		kit.button({ parent = P, x = x + bw / 2 + col * (bw + 6), y = y - line * 39, w = bw, h = 34, style = b[2] and "active" or "normal", text = b[1], on_click = b[3], scale = 0.95 })
	end
	return y - (math.ceil(#list / columns) - 1) * 39 - 36
end

M.row = row

local function caption(P, x, y, text)
	kit.text({ parent = P, x = x, y = y, w = 300, h = 16, text = fmt.upper(text), color = theme.ink_faint, scale = 0.8 })
	return y - 24
end

M.caption = caption

local function regiment_card(S, P, r, x, y, w)
	local token = r.token
	local u = S.units[token]
	kit.box({ parent = P, x = x + 15, y = y - 4, w = 30, h = 30, image = "troop_" .. (S.ctx.types[token] or "spearmen"), color = theme.gold_soft })
	local name = kit.text({ parent = P, x = x + 36, y = y + 2, w = w - 120, h = 24, font = "heading", scale = 0.62, text = unit_name(S, token) })
	kit.fit_text(name, w - 130, 0.62, 0.4)
	kit.text({ parent = P, x = x + w - 38, y = y - 3, w = 90, h = 18, pivot = gui.PIVOT_E, color = theme.ink_soft, text = F("cl.deploy.men", "%d men", u and u.men or 0) })
	kit.button({ parent = P, x = x + w - 14, y = y - 3, w = 28, h = 30, text = "×", style = "dark", scale = 1.2, on_click = function() M.escape(S) end })
	y = caption(P, x, y - 34, T("cl.deploy.ranks", "Ranks"))
	local list = {}
	for _, k in ipairs(RANKS) do
		list[#list + 1] = { T("cl.deploy.ranks." .. k[2], k[2]), r.ranks == k[1], function()
			edit(S, function(own, plan)
				local o = own[token]
				o.ranks = k[1]
				o.x, o.y = clamp_place(S, o, o.x, o.y)
				if overlapped(S, plan, o) then  -- a wider front needs room: step back or forward
					local x0, y0 = o.x, o.y
					for d = 1, 24 do
						for _, s in ipairs({ -1, 1 }) do
							for _, along in ipairs({ true, false }) do
								o.x, o.y = clamp_place(S, o, x0 + (along and s * d * 2000 or 0), y0 + (along and 0 or s * d * 2000))
								if not overlapped(S, plan, o) then return end
							end
						end
					end
				end
			end)
		end }
	end
	y = row(P, x, y, w, list)
	for _, k in ipairs(RANKS) do
		if k[1] == r.ranks then paragraph(P, x, y + 12, w, T("cl.deploy.ranks." .. k[2] .. ".desc", ""), nil, 0.86) end
	end
	y = y - 42  -- room for two lines whatever the text, so that the orders below stay in place
	y = caption(P, x, y, T("cl.deploy.order", "Order"))
	list = {}
	local alone = #S.plan.regiments < 2  -- nobody to cover or to watch over
	for _, o in ipairs(ORDERS[M.arm(S.ctx.types[token])]) do
		if o ~= "screen" or not alone then list[#list + 1] = { T("cl.deploy.order." .. o, o), S.asks and S.asks == o or not S.asks and r.order == o, function()
			if o == "screen" then
				S.asks = "screen"
				S.refresh()
				return
			end
			S.asks = nil
			edit(S, function(own)
				local e = own[token]
				if o ~= e.order then
					if not (AIMED[o] and AIMED[e.order]) then e.focus = 0 end
					if not (ROUTED[o] and ROUTED[e.order]) then e.waypoints = {} end
				end
				e.order = o
				if o == "reserve" then e.condition = "near60" end
				if o == "reserve" or o == "hold" or o == "brace" then e.delay = 0 end
			end)
		end } end
	end
	y = row(P, x, y, w, list, 3)
	if r.order == "reserve" then
		y = caption(P, x, y - 2, T("cl.deploy.when", "Goes in when"))
		list = {}
		for _, c in ipairs(CONDITIONS) do
			local on = c == "ally" and string.sub(r.condition, 1, 4) == "ally" or c == r.condition or (c == "near60" and string.sub(r.condition, 1, 4) == "near")
			if c ~= "ally" or not alone then list[#list + 1] = { T("cl.deploy.when." .. c, c), on and not S.asks or (c == "ally" and S.asks == "ally"), function()
				if c == "ally" then
					S.asks = "ally"
					S.refresh()
				else
					S.asks = nil
					edit(S, function(own) own[token].condition = c end)
				end
			end } end
		end
		return row(P, x, y, w, list, 2)
	end
	if AIMED[r.order] and not ROUTED[r.order] then
		y = paragraph(P, x, y + 10, w, T("cl.order." .. r.order .. ".desc", ""), nil, 0.88) - 16
		y = paragraph(P, x, y, w, r.focus ~= 0 and F("cl.deploy.target", "Target: %s", unit_name(S, r.focus)) or T("cl.deploy.target.near", "Target: the nearest enemy"), theme.ink, 0.95) - 16
	elseif ROUTED[r.order] then
		local target = r.focus ~= 0 and F("cl.deploy.target", "Target: %s", unit_name(S, r.focus)) or T("cl.deploy.target.near", "Target: the nearest enemy")
		local side = function(to_right)
			return function()
				edit(S, function(own, plan)
					local o = own[token]
					local flip = plan.player_side == 1
					local right = to_right ~= flip
					local wing = right and plan.width - 24000 or 24000
					local behind = flip and 18000 or plan.height - 18000
					o.waypoints = { wing, flip and 80000 or plan.height - 80000, wing + (right and -40000 or 40000), behind }
				end)
			end
		end
		y = row(P, x, y - 2, w, {
			{ T("cl.deploy.round.left", "Round left"), false, side(false) },
			{ T("cl.deploy.round.right", "Round right"), false, side(true) },
			{ T("cl.deploy.route.clear", "Straight on"), #r.waypoints == 0, function() edit(S, function(own) own[token].waypoints = {} end) end },
		})
		y = paragraph(P, x, y + 13, w, target, theme.ink, 0.95) - 16
	elseif r.order == "screen" then
		y = paragraph(P, x, y + 10, w, F("cl.deploy.screens", "Follows behind: %s", unit_name(S, r.focus)), theme.ink, 0.95) - 16
	end
	if r.order == "hold" or r.order == "brace" then
		paragraph(P, x, y + 8, w, r.order == "brace" and T("cl.order.brace.desc", "") or T("unit." .. (S.ctx.types[token] or "") .. ".text", ""), nil, 0.92)
		return
	end
	y = caption(P, x, y, T("cl.deploy.delay", "Sets out"))
	list = {}
	for _, d in ipairs({ 0, 10, 20, 30 }) do
		list[#list + 1] = { d == 0 and T("cl.deploy.at_once", "At once") or F("cl.deploy.sec", "%d s", d), r.delay == d, function() edit(S, function(own) own[token].delay = d end) end }
	end
	return row(P, x, y, w, list)
end

function M.panel(S, P, x, y, w)
	local r = S.sel and by_token(S, S.sel)
	if r then
		regiment_card(S, P, r, x, y, w)
		return
	end
	local foe = S.look and S.units[S.look]
	if foe then
		kit.box({ parent = P, x = x + 15, y = y - 4, w = 30, h = 30, image = "troop_" .. foe.type, color = theme.lighten(foe.color, 0.45) })
		local name = kit.text({ parent = P, x = x + 36, y = y + 2, w = w - 120, h = 24, font = "heading", scale = 0.62, text = unit_name(S, foe.token) })
		kit.fit_text(name, w - 130, 0.62, 0.4)
		kit.text({ parent = P, x = x + w, y = y - 3, w = 90, h = 18, pivot = gui.PIVOT_E, color = theme.ink_soft, text = F("cl.deploy.men", "%d men", foe.men) })
		y = paragraph(P, x, y - 30, w, T("unit." .. foe.type .. ".text", "")) - 26
	end
	if S.plan.enemy_array ~= "" then
		y = caption(P, x, y, T("cl.array.title", "The enemy"))
		y = paragraph(P, x, y + 10, w, T("cl.array." .. S.plan.enemy_array, S.plan.enemy_array), theme.ink) - 24
	end
	y = caption(P, x, y, T("cl.stance.title", "Tactic"))
	local list = {}
	for _, st in ipairs(STANCES) do
		if st ~= "generals" or S.plan.enemy_array ~= "" then
			list[#list + 1] = { T("cl.stance." .. st, st), S.stance == st and not S.own_plan, function() M.set_stance(S, st) end }
		end
	end
	y = row(P, x, y, w, list, 2)
	y = paragraph(P, x, y + 10, w, S.own_plan and T("cl.stance.own", "Your own plan. A tactic above would replace it.") or T("cl.stance." .. S.stance .. ".desc", ""), nil, 0.88) - 16
	if not foe then paragraph(P, x, y, w, fmt.by_hand("cl.deploy.hint", "Drag a regiment to move it. Click it to give it its own order."), theme.gold_soft, 0.92) end
end

return M
