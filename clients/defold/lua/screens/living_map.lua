-- screens/living_map.lua — what moves on the campaign map: the turn played out before its report
-- (marches, battles, captured cities), camps and smoke around besieged cities, names of the states
-- laid along their land, seasons, clouds and ships. It only shows what the core has decided.

local theme = require("lua.ui.theme")
local kit = require("lua.ui.kit")
local fmt = require("lua.ui.fmt")
local l10n = require("lua.l10n")

local M = {}
local api  -- helpers of the campaign screen

function M.init(helpers) api = helpers end

local function v3(x, y) return vmath.vector3(x, y, 0) end
local sin, cos, abs, floor = math.sin, math.cos, math.abs, math.floor
local function clamp(v, a, b) return math.max(a, math.min(b, v)) end
local function smooth(t) t = clamp(t, 0, 1) return t * t * (3 - 2 * t) end

local TOKEN_DY = -34

-- ---------------------------------------------------------------------- turn replay

local MARCH, CLASH, FLIP = 1.35, 1.0, 1.35  -- seconds: the marches, first swords, change of rulers
local FADE = 0.6

-- What the map shows now; the next replay starts from here.
function M.look(cv)
	if not cv then return nil end
	local s = { rulers = {}, armies = {}, log = #(cv.log or {}), last = cv.log and cv.log[#cv.log] }
	for _, p in ipairs(cv.provinces or {}) do
		if not p.unknown and not p.stale then s.rulers[p.id] = p.controller end
	end
	for _, a in ipairs(cv.armies or {}) do
		if a.alive then
			local path
			if a.has_order and #(a.path or {}) > 0 then
				path = {}
				for i, id in ipairs(a.path) do path[i] = id end
			end
			s.armies[a.id] = { at = a.province, country = a.country, path = path }
		end
	end
	return s
end

-- Shortest way by land, for armies whose orders are not known.
local function way(cv, from, to)
	local prev, queue, i = { [from] = 0 }, { from }, 1
	while queue[i] and not prev[to] do
		for _, nb in ipairs((api.province(cv, queue[i]) or {}).neighbors or {}) do
			if not prev[nb] then
				prev[nb] = queue[i]
				queue[#queue + 1] = nb
			end
		end
		i = i + 1
	end
	if not prev[to] then return { to } end
	local out, at = {}, to
	while at ~= from do
		table.insert(out, 1, at)
		at = prev[at]
	end
	return out
end

local function walk_of(cv, old, a)
	if old.path then
		for i, id in ipairs(old.path) do
			if id == a.province then
				local out = {}
				for k = 1, i do out[k] = old.path[k] end
				return out
			end
		end
	end
	return way(cv, old.at, a.province)
end

-- Battles since the last look, from the journal ("battle:id:winner:province").
local function battles_since(cv, from)
	local by_key, out, seen = {}, {}, {}
	for _, p in ipairs(cv.provinces or {}) do by_key[p.key] = p.id end
	local log = cv.log or {}
	local first = from.log + 1
	-- the journal is cut from the old end: find the last known line again
	if from.last and log[from.log] ~= from.last then
		first = 1
		for i = #log, 1, -1 do
			if log[i] == from.last then first = i + 1 break end
		end
	end
	for i = first, #log do
		local key = string.match(log[i], "^battle:[^:]*:[^:]*:([^:]+)")
		local pid = key and by_key[key]
		if pid and not cv.provinces[pid].fogged and not seen[pid] then
			seen[pid] = true
			out[#out + 1] = pid
		end
	end
	return out
end

-- Compares the map with how it looked; nil when nothing worth showing has happened.
-- `ahead` = province of the battle that waits for the player; `fought` = the one just fought.
function M.plan(S, cv, from, ahead, fought)
	local r = { t = 0, rulers = from.rulers, walks = {}, captured = {}, battles = {}, lost = {} }
	for _, pid in ipairs(battles_since(cv, from)) do
		if pid ~= fought then r.battles[#r.battles + 1] = pid end
	end
	if ahead then r.battles[#r.battles + 1] = ahead end
	local moved = false
	local alive = {}
	for _, a in ipairs(cv.armies or {}) do
		if a.alive then
			alive[a.id] = true
			local old = from.armies[a.id]
			if old and old.at ~= a.province then
				local path = walk_of(cv, old, a)
				local known = not cv.provinces[old.at].fogged
				for _, id in ipairs(path) do
					if cv.provinces[id].fogged or not from.rulers[id] then known = false break end
				end
				if known or a.country == cv.player_country then
					r.walks[a.id] = path
					moved = true
				end
			end
		end
	end
	for id, old in pairs(from.armies) do
		if not alive[id] and not cv.hidden_armies[id] and not cv.provinces[old.at].fogged then
			r.lost[#r.lost + 1] = { at = old.at, country = old.country }
		end
	end
	for _, p in ipairs(cv.provinces or {}) do
		if not p.fogged and from.rulers[p.id] and from.rulers[p.id] ~= p.controller then
			r.captured[#r.captured + 1] = p.id
		end
	end
	if not moved and #r.captured == 0 and #r.battles == 0 then return nil end
	r.stop = #r.captured > 0 and FLIP + FADE + 0.45 or (#r.battles > 0 and CLASH + 0.9 or MARCH + 0.1)
	return r
end

local function puff(S, x, y, size, life, color, dx, dy)
	local L = S.life
	local n = kit.box({ parent = L.fx, x = x, y = y, w = size, h = size, image = "puff", color = color })
	gui.animate(n, "position", v3(x + (dx or 0), y + (dy or 0)), gui.EASING_OUTQUAD, life)
	gui.animate(n, "scale", vmath.vector3(1.9, 1.9, 1), gui.EASING_OUTQUAD, life)
	gui.animate(n, "color.w", 0, gui.EASING_INQUAD, life)
	L.puffs[#L.puffs + 1] = { node = n, dies = L.time + life }
end

-- Starts to play S.replay: called after the map was drawn with it.
function M.begin(S, cv, done)
	local r, L = S.replay, S.life
	r.done = done
	for _, pid in ipairs(r.captured) do L.sacked[pid] = cv.season end  -- it burns until the next turn
	for _, dead in ipairs(r.lost) do
		local x, y = api.center_of(S, dead.at)
		local ui = api.ui_scale(S)
		local g = kit.standard(L.fx, { x = x, y = y + TOKEN_DY * ui, w = 40 * ui, country = api.country_by_id(cv, dead.country) })
		gui.animate(g, "color.w", 0, gui.EASING_INQUAD, 0.7, CLASH)
		L.extra[#L.extra + 1] = g
	end
	-- any click or key ends the show
	r.shield = kit.button({ parent = S.modal_root, x = 640, y = 360, w = 4000, h = 4000, image = "white", text = "", group = "replay",
		on_click = function() M.finish(S) end })
	gui.set_visible(r.shield.node, false)
	kit.push_modal("replay")
	S.modal_enter = function() M.finish(S) end
	S.modal_escape = S.modal_enter
end

-- Forgets the replay without calling what comes after it.
function M.drop(S)
	local r = S.replay
	if not r then return end
	S.replay = nil
	S.modal_enter, S.modal_escape = nil, nil
	kit.pop_modal("replay")
	if r.shield then kit.delete(r.shield.node) end
	M.sweep(S)
end

function M.finish(S)
	local r = S.replay
	if not r then return end
	M.drop(S)
	api.campaign.refresh(S)
	if r.done then r.done() end
end

-- An army on its way: refresh_tokens gives the node, where it stood and where it stands now.
function M.walk(S, node, path, x0, y0, x1, y1)
	local pts, len = { { x0, y0, 0 } }, 0
	local dy = TOKEN_DY * api.ui_scale(S)
	for i, id in ipairs(path) do
		local x, y = x1, y1
		if i < #path then
			x, y = api.center_of(S, id)
			y = y + dy
		end
		local p = pts[#pts]
		len = len + math.sqrt((x - p[1]) * (x - p[1]) + (y - p[2]) * (y - p[2]))
		pts[#pts + 1] = { x, y, len }
	end
	gui.set_position(node, v3(x0, y0))
	S.replay.walkers = S.replay.walkers or {}
	table.insert(S.replay.walkers, { node = node, pts = pts, len = math.max(1, len), dust = 0 })
end

local function clash(S, pid)
	local L, ui = S.life, api.ui_scale(S)
	local x, y = api.center_of(S, pid)
	local g = kit.group(L.fx, x, y + 6 * ui)
	kit.box({ parent = g, x = 0, y = 0, w = 74, h = 74, image = "soft", color = theme.rgb(255, 190, 90, 0.8) })
	kit.icon(g, 0, 0, 46, "battle")
	gui.set_scale(g, vmath.vector3(0.2, 0.2, 1))
	gui.animate(g, "scale", vmath.vector3(ui * 1.15, ui * 1.15, 1), gui.EASING_OUTBACK, 0.3)
	gui.animate(g, "euler.z", 14, gui.EASING_INOUTSINE, 0.16, 0.25, nil, gui.PLAYBACK_LOOP_PINGPONG)
	L.extra[#L.extra + 1] = g
	for i = 1, 5 do
		local a = i * 1.257
		puff(S, x + cos(a) * 8, y + sin(a) * 6, 26 * ui, 0.9, theme.rgb(226, 206, 170, 0.75), cos(a) * 26 * ui, sin(a) * 16 * ui + 6)
	end
end

local function capture(S, cv, pid)
	local L, ui = S.life, api.ui_scale(S)
	local p = api.province(cv, pid)
	local x, y = api.center_of(S, pid)
	-- the banner of the new ruler comes down on the city
	local g = kit.standard(L.fx, { x = x, y = y + 74 * ui, w = 46 * ui, country = api.country_by_id(cv, p.controller) })
	gui.set_color(g, vmath.vector4(1, 1, 1, 0))
	gui.animate(g, "color.w", 1, gui.EASING_OUTQUAD, 0.2)
	gui.animate(g, "position", v3(x, y + 8 * ui), gui.EASING_OUTBOUNCE, 0.6)
	L.extra[#L.extra + 1] = g
end

local function run_replay(S, cv, dt)
	local r, L = S.replay, S.life
	-- by the clock, but the long frame that computed the turn does not count
	local now = socket.gettime()
	r.t = r.t + math.min(now - (r.clock or now), 0.4)
	r.clock = now
	local k = smooth(r.t / MARCH)
	for _, w in ipairs(r.walkers or {}) do
		local at = k * w.len
		local i = 2
		while i < #w.pts and w.pts[i][3] < at do i = i + 1 end
		local a, b = w.pts[i - 1], w.pts[i]
		local f = b[3] > a[3] and clamp((at - a[3]) / (b[3] - a[3]), 0, 1) or 1
		local x, y = a[1] + (b[1] - a[1]) * f, a[2] + (b[2] - a[2]) * f
		local going = k > 0.01 and k < 0.99
		gui.set_position(w.node, v3(x, y + (going and abs(sin(r.t * 13)) * 2.2 or 0)))
		w.dust = w.dust - dt
		if going and w.dust <= 0 then
			w.dust = 0.11
			puff(S, x, y - 16 * api.ui_scale(S), 13, 0.7, theme.rgb(214, 190, 146, 0.8), 0, 5)
		end
	end
	if not r.clashed and r.t >= CLASH then
		r.clashed = true
		for _, pid in ipairs(r.battles) do clash(S, pid) end
	end
	if not r.flipped and r.t >= FLIP then
		r.flipped = true
		if #r.captured > 0 then
			for _, pid in ipairs(r.captured) do capture(S, cv, pid) end
			api.recolor(S, cv, FADE)
		end
	end
	if r.t >= r.stop then M.finish(S) end
end

-- Who holds the province on the picture right now.
function M.ruler(S, p)
	local r = S.replay
	if r and not r.flipped and not p.fogged then return r.rulers[p.id] or p.controller end
	return p.controller
end

-- ---------------------------------------------------------------------- sieges

function M.sieges(S, cv)
	local L, ui = S.life, api.ui_scale(S)
	L.siege_loops = L.siege_loops or {}
	local sign = {}
	for _, p in ipairs(cv.provinces or {}) do
		if p.besieged then sign[#sign + 1] = p.id .. ":" .. (p.resilience or 0) end
		if p.fogged or (L.sacked[p.id] and L.sacked[p.id] ~= cv.season) then L.sacked[p.id] = nil end
		if L.sacked[p.id] and not (S.replay and not S.replay.flipped) then sign[#sign + 1] = "x" .. p.id end
	end
	sign = table.concat(sign, " ")
	if sign == L.siege_sign then return end
	L.siege_sign = sign
	-- looped animations keep GUI animation slots until they are cancelled
	for _, n in ipairs(L.siege_loops) do gui.cancel_animations(n) end
	L.siege_loops = {}
	kit.delete(L.siege_dyn)
	L.siege_dyn = kit.group(L.siege_root, 0, 0)
	local function smoke(g, x, y, count, tone)
		for i = 1, count do
			local n = kit.box({ parent = g, x = x, y = y, w = 20, h = 20, image = "puff", color = vmath.vector4(tone, tone, tone, 0.75) })
			gui.set_scale(n, vmath.vector3(0.5, 0.5, 1))
			local late = (i - 1) * 2.4 / count
			local loop = gui.PLAYBACK_LOOP_FORWARD
			gui.animate(n, "position", v3(x + 9 + i * 2, y + 34), gui.EASING_OUTSINE, 2.4, late, nil, loop)
			gui.animate(n, "scale", vmath.vector3(1.9, 1.9, 1), gui.EASING_LINEAR, 2.4, late, nil, loop)
			gui.animate(n, "color.w", 0, gui.EASING_INQUAD, 2.4, late, nil, loop)
			L.siege_loops[#L.siege_loops + 1] = n
		end
	end
	for _, p in ipairs(cv.provinces or {}) do
		local sacked = L.sacked[p.id] ~= nil
		if p.besieged or sacked then
			local x, y = api.center_of(S, p.id)
			local g = kit.group(L.siege_dyn, x, y)
			gui.set_scale(g, vmath.vector3(ui, ui, 1))
			if p.besieged then
				kit.box({ parent = g, x = -40, y = -3, w = 58, h = 30, image = "map_camp" })
				kit.box({ parent = g, x = 27, y = 1, w = 23, h = 35, image = "map_tower" })
				smoke(g, -44, 8, 2, 0.32)
				local best = math.max(1, p.max_resilience or 1)
				kit.bar(g, -20, -14, 40, (p.resilience or 0) / best, theme.rgb(110, 170, 220), 7)
			end
			if sacked then
				for _, o in ipairs({ { -17, 1, 1.1 }, { 17, 3, 1.4 } }) do
					local f = kit.box({ parent = g, x = o[1], y = o[2], w = 11 * o[3], h = 16 * o[3], image = "map_fire" })
					gui.animate(f, "scale", vmath.vector3(1.16, 1.3, 1), gui.EASING_INOUTSINE, 0.22 * o[3], 0, nil, gui.PLAYBACK_LOOP_PINGPONG)
					L.siege_loops[#L.siege_loops + 1] = f
				end
				smoke(g, -14, 10, 2, 0.2)
				smoke(g, 12, 12, 3, 0.2)
			end
		end
	end
end

-- ---------------------------------------------------------------------- names of the states

local widths = {}  -- advance of a letter, by font (a language change swaps the font)
local function advance(node, ch)
	local font_id = gui.get_font(node)
	local key = tostring(font_id) .. "\1" .. ch
	if not widths[key] then
		-- between two letters, so that a space has a width too
		local font = gui.get_font_resource(font_id)
		local a = resource.get_text_metrics(font, " " .. ch .. " ").width
		widths[key] = a - resource.get_text_metrics(font, "  ").width
	end
	return widths[key]
end

-- Map cells of every province, once for a map.
local function cells_of(S)
	local L = S.life
	if L.cells then return L.cells end
	local cells, pick = {}, S.layout.pick
	for j, row in ipairs(pick.rows) do
		for i = 1, #row / (pick.digits or 1) do
			local pid = theme.map_cell(pick, i, j)
			if pid then
				cells[pid] = cells[pid] or {}
				local x, y = api.to_screen(S, (i - 0.5) * pick.cell, (j - 0.5) * pick.cell)
				table.insert(cells[pid], { x, y })
			end
		end
	end
	L.cells = cells
	return cells
end

-- The greatest connected piece of land of every ruler: { [country] = { province ids } }.
local function homelands(S, cv, cells)
	local seen, best, size = {}, {}, {}
	for _, p in ipairs(cv.provinces or {}) do
		if not seen[p.id] then
			local who, group, count, i = M.ruler(S, p), { p.id }, 0, 1
			seen[p.id] = true
			while group[i] do
				count = count + #(cells[group[i]] or {})
				for _, nb in ipairs((api.province(cv, group[i]) or {}).neighbors or {}) do
					local np = api.province(cv, nb)
					if np and not seen[nb] and M.ruler(S, np) == who then
						seen[nb] = true
						group[#group + 1] = nb
					end
				end
				i = i + 1
			end
			if count > (size[who] or 0) then best[who], size[who] = group, count end
		end
	end
	return best
end

-- The middle line of a piece of land: its long axis bent into a parabola v = a + b u + c u^2.
local function spine(cells, group)
	local pts, mx, my = {}, 0, 0
	for _, pid in ipairs(group) do
		for _, c in ipairs(cells[pid] or {}) do
			pts[#pts + 1] = c
			mx, my = mx + c[1], my + c[2]
		end
	end
	local n = #pts
	if n < 12 then return nil end
	mx, my = mx / n, my / n
	local xx, xy, yy = 0, 0, 0
	for _, c in ipairs(pts) do
		local x, y = c[1] - mx, c[2] - my
		xx, xy, yy = xx + x * x, xy + x * y, yy + y * y
	end
	local spread = math.sqrt((xx - yy) * (xx - yy) + 4 * xy * xy)
	local round = (xx + yy - spread) / (xx + yy + spread)  -- 1 for a disc, 0 for a line
	local ang = 0.5 * math.atan2(2 * xy, xx - yy)
	ang = clamp(ang, -1.05, 1.05) * (1 - smooth((round - 0.55) / 0.3))
	local ca, sa = cos(ang), sin(ang)
	local us, sums = {}, { 0, 0, 0, 0, 0, 0, 0 }  -- u, u2, u3, u4, v, uv, u2v
	for i, c in ipairs(pts) do
		local x, y = c[1] - mx, c[2] - my
		local u, v = x * ca + y * sa, -x * sa + y * ca
		us[i] = u
		local s = sums
		s[1], s[2], s[3], s[4] = s[1] + u, s[2] + u * u, s[3] + u * u * u, s[4] + u * u * u * u
		s[5], s[6], s[7] = s[5] + v, s[6] + u * v, s[7] + u * u * v
	end
	table.sort(us)
	local u0, u1 = us[math.max(1, floor(n * 0.05))], us[math.ceil(n * 0.95)]
	-- least squares by Cramer's rule; the sums of u and v are zero up to rounding
	local s2, s3, s4, t1, t2 = sums[2] / n, sums[3] / n, sums[4] / n, sums[6] / n, sums[7] / n
	local det = s2 * s4 - s3 * s3 - s2 * s2 * s2
	local a, b, c = 0, 0, 0
	if abs(det) > 1e-3 then
		c = (s2 * t2 - s3 * t1) / det
		b = (t1 - c * s3) / s2
		a = -c * s2
	end
	local bend = 0.9 / math.max(1, u1 - u0)
	local limited = clamp(c, -bend, bend)
	a, c = a * (c ~= 0 and limited / c or 0), limited
	local off = 0
	for _, q in ipairs(pts) do
		local x, y = q[1] - mx, q[2] - my
		local u, v = x * ca + y * sa, -x * sa + y * ca
		off = off + abs(v - a - b * u - c * u * u)
	end
	return {
		len = u1 - u0, mid = (u0 + u1) / 2, thick = 4 * off / n,
		at = function(u)
			local v = a + b * u + c * u * u
			return mx + u * ca - v * sa, my + u * sa + v * ca, ang + math.atan(b + 2 * c * u)
		end,
	}
end

-- Clouds over the lands nobody has told us about.
function M.mist(S, cv)
	local L = S.life
	if L.seas and L.sea_lang ~= l10n.lang() then
		L.sea_lang = l10n.lang()
		for _, sea in ipairs(L.seas) do
			gui.set_text(sea.node, fmt.t(sea.key, sea.key))
			kit.fit_text(sea.node, sea.w, 1.5, 0.3)
		end
	end
	if not L.sky_root then return end
	local want, n = {}, 0
	for _, p in ipairs(cv.provinces or {}) do
		if p.unknown and n < 48 then
			want[p.id] = true
			n = n + 1
		end
	end
	L.mist = L.mist or {}
	for id, node in pairs(L.mist) do
		if not want[id] then
			gui.cancel_animations(node)
			gui.animate(node, "color.w", 0, gui.EASING_OUTQUAD, 0.8, 0, function(_, gone) gui.delete_node(gone) end)
			L.mist[id] = nil
		end
	end
	for id in pairs(want) do
		local at = S.layout.provinces[id]
		if not L.mist[id] and at then
			local x, y = api.to_screen(S, at.center[1], at.center[2])
			local w = clamp(math.max(at.mask.w, at.mask.h * 1.5) * 1.35, 90, 420)
			local far = 6 + id % 5 * 3
			local node = kit.box({ parent = L.sky_root, x = x - far, y = y, w = w, h = w * 0.6, image = "cloud", color = vmath.vector4(0.5, 0.54, 0.6, 0) })
			gui.animate(node, "color.w", 0.3, gui.EASING_OUTQUAD, 0.8)
			gui.animate(node, "position.x", x + far, gui.EASING_INOUTSINE, 9 + id % 7, 0, nil, gui.PLAYBACK_LOOP_PINGPONG)
			L.mist[id] = node
		end
	end
end

function M.names(S, cv)
	local L = S.life
	local mode = S.map_mode or "politics"
	local on = mode == "politics" or mode == "diplomacy"
	local sign = { tostring(on), fmt.country(cv.countries[1]) }  -- the name tells the language
	for _, p in ipairs(cv.provinces or {}) do sign[#sign + 1] = M.ruler(S, p) end
	sign = table.concat(sign, " ")
	if sign == L.name_sign then return end
	L.name_sign = sign
	if L.names then
		-- the old names melt away
		local old = L.names
		L.names = nil
		gui.animate(old, "color.w", 0, gui.EASING_OUTQUAD, 0.3)
		L.extra_names[#L.extra_names + 1] = { node = old, dies = L.time + 0.35 }
	end
	if not on then return end
	local root = kit.group(L.name_root, 0, 0)
	L.names = root
	gui.set_color(root, vmath.vector4(1, 1, 1, 0))
	gui.animate(root, "color.w", 1, gui.EASING_INOUTQUAD, 0.7)
	local cells = cells_of(S)
	for who, group in pairs(homelands(S, cv, cells)) do
		local country = api.country_by_id(cv, who)
		local line = country and spine(cells, group)
		if line then
			local letters = {}
			for ch in string.gmatch(fmt.upper(fmt.country(country)), "[%z\1-\127\194-\244][\128-\191]*") do letters[#letters + 1] = ch end
			local col = theme.with_alpha(theme.darken(theme.country_color(country), 0.72), 0.78)
			local nodes, total = {}, 0
			for i, ch in ipairs(letters) do
				local t = kit.text({ parent = root, w = 60, h = 40, text = ch, font = "heading", pivot = gui.PIVOT_CENTER, color = col })
				nodes[i] = { t, advance(t, ch) }
				total = total + nodes[i][2]
			end
			local room = line.len * 0.84
			local s = clamp(math.min(line.thick * 0.42 / 32, room / math.max(1, total * 1.12)), 0.34, 1.35)
			local gap = #letters > 1 and clamp((room - total * s) / (#letters - 1), 0, 20 * s) or 0
			local u = line.mid - (total * s + gap * (#letters - 1)) / 2
			for _, n in ipairs(nodes) do
				local w = n[2] * s
				local x, y, turn = line.at(u + w / 2)
				gui.set_position(n[1], v3(x, y))
				gui.set_scale(n[1], vmath.vector3(s, s, 1))
				gui.set_rotation(n[1], vmath.vector3(0, 0, math.deg(turn)))
				u = u + w + gap
			end
		end
	end
end

-- Names of states are for the view from afar: they fade when the map is brought closer.
function M.zoomed(S, z, least)
	local L = S.life
	if not L then return end
	local large = S.map_w > theme.MAP_W and 0.25 or 0
	local a = 1 - smooth((z / least - 1.5 - large) / 0.6)
	if a ~= L.name_alpha then
		L.name_alpha = a
		gui.set_color(L.name_root, vmath.vector4(1, 1, 1, a))
	end
	-- names of the cities that would be too small to read are not drawn at all
	local b = smooth((z * api.ui_scale(S) - 0.5) / 0.14)
	if b ~= L.label_alpha then
		L.label_alpha = b
		gui.set_enabled(S.label_root, b > 0)
		gui.set_color(S.label_root, vmath.vector4(1, 1, 1, b))
	end
end

-- ---------------------------------------------------------------------- seasons, clouds, ships

local LIGHT = {
	spring = vmath.vector4(0.97, 1, 0.95, 1), summer = vmath.vector4(1, 1, 1, 1),
	autumn = vmath.vector4(1, 0.93, 0.83, 1), winter = vmath.vector4(0.9, 0.95, 1, 1),
}

function M.season(S, cv)
	local L = S.life
	local name = cv.season_name
	if not L.base or L.shown_season == name then return end
	local first = L.shown_season == nil
	L.shown_season = name
	local snow = name == "winter" and 1 or 0
	gui.set_enabled(L.snow, true)
	if first then
		gui.set_color(L.base, LIGHT[name] or LIGHT.summer)
		gui.set_color(L.snow, vmath.vector4(1, 1, 1, snow))
		gui.set_enabled(L.snow, snow > 0)  -- a sheet as big as the screen is not drawn for nothing
	else
		gui.animate(L.base, "color", LIGHT[name] or LIGHT.summer, gui.EASING_INOUTQUAD, 1.4)
		gui.animate(L.snow, "color.w", snow, gui.EASING_INOUTQUAD, 1.4, 0, function(_, node)
			if L.snow == node and L.shown_season ~= "winter" then gui.set_enabled(node, false) end
		end)
	end
end

local CLOUDS = { { 150, 500, 420, 9 }, { 620, 180, 520, 7 }, { 1080, 420, 460, 11 } }

-- roots = { sea_root, sky_root, name_root, siege_root, fx }: layers of the map, from the lowest.
function M.attach(S, roots)
	S.life = { time = 0, puffs = {}, extra = {}, extra_names = {}, sacked = {}, ships = {}, clouds = {}, siege_loops = {} }
	for k, node in pairs(roots) do S.life[k] = node end
	gui.set_inherit_alpha(roots.name_root, true)
	gui.set_inherit_alpha(S.label_root, true)
end

-- The map of another scenario was built.
function M.built(S, base, snow)
	local L = S.life
	L.base, L.snow, L.shown_season = base, snow, nil
	L.cells, L.name_sign, L.siege_sign, L.sacked = nil, nil, nil, {}
	for _, n in ipairs(L.siege_loops or {}) do gui.cancel_animations(n) end
	L.siege_loops = {}
	if L.names then gui.cancel_animations(L.names) end
	kit.delete(L.names)
	L.names = nil
	for _, s in ipairs(L.ships) do kit.delete(s.node) end
	for _, c in ipairs(L.clouds) do kit.delete(c.node) end
	for _, node in pairs(L.mist or {}) do
		gui.cancel_animations(node)
		gui.delete_node(node)
	end
	L.ships, L.clouds, L.mist = {}, {}, {}
	for i, lane in ipairs(S.layout.lanes or {}) do
		local pts, len = {}, 0
		for k = 1, #lane + 1 do
			local p = lane[(k - 1) % #lane + 1]
			local x, y = api.to_screen(S, p[1], p[2])
			if k > 1 then
				local q = pts[k - 1]
				len = len + math.sqrt((x - q[1]) * (x - q[1]) + (y - q[2]) * (y - q[2]))
			end
			pts[k] = { x, y, len }
		end
		local node = kit.box({ parent = L.sea_root, x = pts[1][1], y = pts[1][2], w = 30, h = 27, image = "boat", color = vmath.vector4(1, 1, 1, 0.92) })
		L.ships[i] = { node = node, pts = pts, len = len, at = len * (0.15 + 0.3 * i) % len, k = 1 }
	end
	L.seas, L.sea_lang = {}, nil
	-- the names of the seas lie on the water, under everything that moves
	for _, w in ipairs(S.layout.waters or {}) do
		local x, y = api.to_screen(S, w[2], w[3])
		local node = kit.text({ parent = L.sea_root, x = x, y = y, w = 600, h = 40, font = "heading", pivot = gui.PIVOT_CENTER, text = "",
			color = vmath.vector4(0.66, 0.84, 0.9, 0.5), outline = vmath.vector4(0.02, 0.09, 0.16, 0.45) })
		gui.set_tracking(node, 0.22)
		gui.set_rotation(node, vmath.vector3(0, 0, -w[5]))
		L.seas[#L.seas + 1] = { node = node, key = "cl.sea." .. w[1], w = w[4] }
		S.map_nodes[#S.map_nodes + 1] = node
	end
	local spread = S.map_w / theme.MAP_W
	L.map_w = S.map_w
	for i, c in ipairs(CLOUDS) do
		local node = kit.box({ parent = L.sky_root, x = c[1] * spread, y = c[2] * spread, w = c[3], h = c[3] * 0.56, image = "cloud", color = vmath.vector4(0.05, 0.07, 0.12, 0.2) })
		L.clouds[i] = { node = node, x = c[1] * spread, y = c[2] * spread, w = c[3], v = c[4] }
	end
end

local function ambience(L, dt)
	for i, s in ipairs(L.ships) do
		s.at = (s.at + dt * 6) % s.len
		if s.at < s.pts[s.k][3] then s.k = 1 end
		while s.pts[s.k + 1][3] < s.at do s.k = s.k + 1 end
		local a, b = s.pts[s.k], s.pts[s.k + 1]
		local f = (s.at - a[3]) / math.max(0.01, b[3] - a[3])
		local x, y = a[1] + (b[1] - a[1]) * f, a[2] + (b[2] - a[2]) * f
		gui.set_position(s.node, v3(x, y + sin(L.time * 1.7 + i) * 1.3))
		gui.set_rotation(s.node, vmath.vector3(0, 0, sin(L.time * 1.3 + i * 2) * 3))
		-- the bow looks where the ship goes; it turns through its own width
		local want = b[1] < a[1] and -1 or 1
		s.face = s.face and s.face + clamp(want - s.face, -dt * 2, dt * 2) or want
		gui.set_scale(s.node, vmath.vector3(abs(s.face) < 0.15 and 0.15 or s.face, 1, 1))
	end
	for _, c in ipairs(L.clouds) do
		c.x = c.x + c.v * dt
		if c.x - c.w / 2 > theme.MAP_X + L.map_w then c.x = theme.MAP_X - c.w / 2 end
		gui.set_position(c.node, v3(c.x, c.y))
	end
end

-- Removes everything the replay has drawn.
function M.sweep(S)
	local L = S.life
	for _, p in ipairs(L.puffs) do
		gui.cancel_animations(p.node)
		gui.delete_node(p.node)
	end
	for _, n in ipairs(L.extra) do
		gui.cancel_animations(n)
		kit.delete(n)
	end
	L.puffs, L.extra = {}, {}
end

function M.update(S, cv, dt)
	local L = S.life
	if not S.layout then return end
	L.time = L.time + dt
	for i = #L.puffs, 1, -1 do
		if L.puffs[i].dies <= L.time then
			gui.cancel_animations(L.puffs[i].node)
			gui.delete_node(L.puffs[i].node)
			table.remove(L.puffs, i)
		end
	end
	for i = #L.extra_names, 1, -1 do
		if L.extra_names[i].dies <= L.time then
			gui.cancel_animations(L.extra_names[i].node)
			kit.delete(L.extra_names[i].node)
			table.remove(L.extra_names, i)
		end
	end
	ambience(L, math.min(dt, 0.1))
	if S.replay and cv then run_replay(S, cv, dt) end
end

return M
