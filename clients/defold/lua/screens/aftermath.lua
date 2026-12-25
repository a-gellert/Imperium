-- screens/aftermath.lua — the window after a battle: what every regiment has done, why it fled and
-- the turning points of the fight. All numbers come from the core (sim.battle_report).

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")
local fmt = require("lua.ui.fmt")

local M = {}

local T, F = fmt.t, fmt.f

M.W = 1080
local ROWS = 12

-- The window is as high as the longer list of regiments needs.
function M.height(S)
	local n = { [0] = 0, [1] = 0 }
	for _, u in ipairs(S.order or {}) do n[u.side] = n[u.side] + 1 end
	return 640 - (ROWS - math.max(3, math.min(ROWS, math.max(n[0], n[1])))) * 23
end
-- reasons of the core gathered into what a player would call them
local CAUSE = { casualties = "casualties", flank_hit = "flank", flank = "flank", rear_hit = "rear", rear = "rear", ally_routed = "ally", surrounded = "surrounded",
	pushed = "pushed", trampled = "trampled", missiles = "missiles", fire = "fire", charged = "charged", broke_off = "broke_off" }
local CAUSE_COLOR = { casualties = theme.rgb(178, 58, 44), flank = theme.rgb(222, 160, 60), rear = theme.rgb(240, 206, 110), ally = theme.rgb(110, 130, 170),
	surrounded = theme.rgb(150, 90, 170), pushed = theme.rgb(120, 150, 90), trampled = theme.rgb(140, 104, 74), missiles = theme.rgb(90, 160, 170), fire = theme.rgb(255, 150, 60),
	charged = theme.rgb(226, 120, 60), broke_off = theme.rgb(130, 130, 130) }

local function mmss(tick)
	local s = math.floor(tick / 20)
	return string.format("%d:%02d", math.floor(s / 60), s % 60)
end

local function gather(into, causes)
	for reason, v in pairs(causes) do
		local c = CAUSE[reason]
		if c then into[c] = (into[c] or 0) + v end
	end
	return into
end

local function sorted(causes)
	local list, sum = {}, 0
	for c, v in pairs(causes) do
		list[#list + 1] = { c, v }
		sum = sum + v
	end
	table.sort(list, function(a, b) return a[2] > b[2] or (a[2] == b[2] and a[1] < b[1]) end)
	return list, sum
end

local function cause_text(causes)
	local list = sorted(gather({}, causes))
	return list[1] and T("cl.cause." .. list[1][1], list[1][1]) or ""
end

local function fate(o)
	if o.status ~= "active" then
		local why = cause_text(o.causes)
		if o.dead >= o.men then return T("cl.after.destroyed", "wiped out"), theme.red end
		return F("cl.after.fled", "fled %s: %s", mmss(o.rout), why), theme.red
	end
	if o.surrounded > 0 then return T("cl.after.broke_out", "held though surrounded"), theme.good end
	if o.reserve > 0 then return F("cl.after.reserve", "went in at %s", mmss(o.reserve)), theme.ink_soft end
	return F("cl.after.stood", "stood, morale %d%%", math.floor(o.morale / 1000 + 0.5)), theme.ink_soft
end

local function side_block(S, P, side, list, x, y, w)
	local info = S.ctx.sides[side] or {}
	local men, dead, causes = 0, 0, {}
	for _, o in ipairs(list) do
		men, dead = men + o.men, dead + o.dead
		gather(causes, o.causes)
	end
	kit.standard(P, { x = x + 14, y = y, w = 30, country = { key = info.key } })
	local name = kit.text({ parent = P, x = x + 36, y = y, w = 240, h = 24, font = "heading", scale = 0.62, text = info.name or "-" })
	kit.fit_text(name, 250, 0.62, 0.4)
	kit.text({ parent = P, x = x + w, y = y, w = 220, h = 20, pivot = gui.PIVOT_E, color = theme.red_dark, text = F("cl.after.dead", "%s of %s fell", fmt.int(dead), fmt.int(men)) })
	-- what broke the spirit of this army
	local parts, sum = sorted(causes)
	y = y - 30
	kit.box({ parent = P, x = x + w / 2, y = y, w = w, h = 10, image = "white", color = theme.track })
	local at, words = x, {}
	for i, c in ipairs(parts) do
		local cw = w * c[2] / math.max(1, sum)
		kit.box({ parent = P, x = at + cw / 2, y = y, w = cw, h = 10, image = "white", color = CAUSE_COLOR[c[1]] })
		at = at + cw
		if i <= 3 then words[#words + 1] = string.format("%s %d%%", T("cl.cause." .. c[1], c[1]), math.floor(c[2] * 100 / sum + 0.5)) end
	end
	if #words > 0 then
		local t = kit.text({ parent = P, x = x, y = y - 17, w = w, h = 16, scale = 0.86, color = theme.ink_soft, text = F("cl.after.broken_by", "Morale lost to: %s", table.concat(words, ", ")) })
		kit.fit_text(t, w, 0.86, 0.6)
	end
	y = y - 42
	local cols = { men = x + 232, kills = x + 292, fate = x + 306 }
	local function head(cx, text, pivot)
		kit.text({ parent = P, x = cx, y = y, w = 120, h = 14, scale = 0.76, pivot = pivot, color = theme.ink_faint, text = fmt.upper(text) })
	end
	head(x + 28, T("cl.after.regiment", "Regiment"))
	head(cols.men, T("cl.after.men", "Left"), gui.PIVOT_E)
	head(cols.kills, T("cl.after.kills", "Killed"), gui.PIVOT_E)
	head(cols.fate, T("cl.after.fate", "Fate"))
	y = y - 21
	local best
	for _, o in ipairs(list) do
		if o.kills > 0 and (not best or o.kills > best.kills) then best = o end
	end
	for i, o in ipairs(list) do
		if i > ROWS then break end
		local ry = y - (i - 1) * 23
		local fled = o.status ~= "active"
		kit.box({ parent = P, x = x + w / 2, y = ry, w = w, h = 21, image = "bar", slice = 7, color = o == best and theme.rgb(236, 190, 92, 0.24) or theme.card })
		kit.box({ parent = P, x = x + 13, y = ry, w = 18, h = 18, image = "troop_" .. (S.ctx.types[o.token] or "spearmen"), color = theme.lighten(info.color or theme.gold, 0.45) })
		local n = kit.text({ parent = P, x = x + 28, y = ry, w = 150, h = 16, text = fmt.unit("base:" .. (S.ctx.types[o.token] or "")), color = fled and theme.ink_soft or theme.ink })
		kit.fit_text(n, 144, 0.92, 0.55)
		kit.text({ parent = P, x = cols.men, y = ry, w = 80, h = 16, pivot = gui.PIVOT_E, scale = 0.9, text = string.format("%d/%d", o.men - o.dead, o.men) })
		kit.text({ parent = P, x = cols.kills, y = ry, w = 60, h = 16, pivot = gui.PIVOT_E, scale = 0.95, text = tostring(o.kills), color = o == best and theme.gold_soft or theme.ink })
		local text, color = fate(o)
		local f = kit.text({ parent = P, x = cols.fate, y = ry, w = 220, h = 16, text = text, color = color })
		kit.fit_text(f, x + w - 6 - cols.fate, 0.88, 0.55)
	end
end

-- The turning points: who went in, was cut off, broke through or ran first.
local function moments(S, report)
	local by, list, seen = {}, {}, {}
	for _, o in ipairs(report.regiments) do by[o.token] = o end
	local function add(rank, e, key, fallback, ...) list[#list + 1] = { rank = rank, tick = e.tick, n = #list, text = F(key, fallback, ...) } end
	for _, e in ipairs(report.events) do
		local o = by[e.token]
		if e.kind == "gate_broken" then add(1, e, "cl.siege.gate_broken", "The gate is broken!")
		elseif e.kind == "breach" then add(1, e, "cl.siege.breach", "A breach in the wall!")
		elseif e.kind == "fire" and not seen.fire then
			seen.fire = true
			add(1, e, "cl.after.ev.fire", "The engines of the besiegers are on fire")
		elseif e.kind == "square" and not seen.square then
			seen.square = true
			add(1, e, "cl.after.ev.square", "The attackers have reached the square")
		elseif o then
			local name = fmt.unit("base:" .. (S.ctx.types[e.token] or ""))
			local who = string.format("%s (%s)", name, (S.ctx.sides[o.side] or {}).name or "")
			local first = not seen[e.kind .. o.side]
			seen[e.kind .. o.side] = true
			if e.kind == "rout" then add(first and 1 or 5, e, "cl.after.ev.rout", "%s fled: %s", who, cause_text(o.causes))
			elseif e.kind == "broke_in" and first then add(2, e, "cl.after.ev.broke_in", "%s broke through the line", who)
			elseif e.kind == "charge_home" and first then add(2, e, "cl.after.ev.charge", "%s: struck home in the flank", who)
			elseif e.kind == "on_wall" and first then add(1, e, "cl.after.ev.on_wall", "%s: up on the wall", who)
			elseif e.kind == "cheer" then add(4, e, "cl.after.ev.cheer", "%s: the general came to them", who)
			elseif e.kind == "surrounded" then add(first and 2 or 6, e, "cl.after.ev.surrounded", "%s: surrounded", who)
			elseif e.kind == "reserve_activated" then add(first and 3 or 6, e, "cl.after.ev.reserve", "%s: went in from the reserve", who)
			elseif e.kind == "trample" then add(4, e, "cl.after.ev.trample", "%s ran wild and trampled their own", who) end
		end
	end
	table.sort(list, function(a, b) return a.rank < b.rank or (a.rank == b.rank and a.n < b.n) end)
	while #list > 6 do table.remove(list) end
	table.sort(list, function(a, b) return a.tick < b.tick or (a.tick == b.tick and a.n < b.n) end)
	return list
end

-- Draws the statistics into the window `P` below the title.
function M.draw(S, P, h)
	local report = S.gateway:battle_report()
	if not report then return end
	local sides = { [0] = {}, [1] = {} }
	for _, o in ipairs(report.regiments) do
		local l = sides[o.side]
		l[#l + 1] = o
	end
	for side = 0, 1 do table.sort(sides[side], function(a, b) return a.kills > b.kills or (a.kills == b.kills and a.token < b.token) end) end
	local mine = S.flip and 1 or 0
	local w = 500
	side_block(S, P, mine, sides[mine], -M.W / 2 + 26, h / 2 - 98, w)
	side_block(S, P, 1 - mine, sides[1 - mine], M.W / 2 - 26 - w, h / 2 - 98, w)
	local y = -h / 2 + 134
	kit.text({ parent = P, x = -M.W / 2 + 26, y = y, w = 300, h = 16, scale = 0.8, color = theme.ink_faint, text = fmt.upper(T("cl.after.moments", "Turning points")) })
	for i, e in ipairs(moments(S, report)) do
		local col, row = math.floor((i - 1) / 3), (i - 1) % 3
		local x = col == 0 and -M.W / 2 + 26 or M.W / 2 - 26 - w
		kit.text({ parent = P, x = x, y = y - 22 - row * 20, w = 50, h = 16, scale = 0.92, color = theme.gold_soft, text = mmss(e.tick) })
		local t = kit.text({ parent = P, x = x + 44, y = y - 22 - row * 20, w = w - 44, h = 16, text = e.text, color = theme.ink_soft })
		kit.fit_text(t, w - 46, 0.92, 0.55)
	end
	print(string.format("SMOKE:AFTERMATH regiments=%d events=%d", #report.regiments, #report.events))
end

return M
