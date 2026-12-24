-- screens/realm.lua — the windows of the realm layer: the city (buildings with levels, loyalty,
-- faith, policy) and the realm itself (economy, reforms, religion). Rules and numbers come from the
-- core's view and from the scenario's "realm" block; this file only draws them and sends orders.

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")
local fmt = require("lua.ui.fmt")
local politics = require("lua.screens.politics")
local laws = require("lua.screens.laws")
local market = require("lua.screens.market")
local fleet = require("lua.screens.fleet")

local M = {}
local T, F = fmt.t, fmt.f
local v3 = kit.v3
local api -- helpers of screens/campaign.lua, see M.init

function M.init(helpers)
	api = helpers
	api.realm = M
	politics.init(helpers, M)
	laws.init(helpers, M)
	market.init(helpers, M)
	fleet.init(helpers, M)
end

local ROMAN = { "I", "II", "III", "IV", "V" }
local EFFECTS = {
	"gold", "grain", "trade", "tax_pct", "prosperity", "growth", "loyalty", "faith", "tolerance", "piety", "influence", "research",
	"defence", "recruit_xp", "morale", "recruits_pct", "build_discount", "recruit_discount", "upkeep_discount",
}
local FAITH_COLOR = {
	latin = theme.rgb(178, 46, 38), etruscan = theme.rgb(118, 78, 150), sabellic = theme.rgb(46, 112, 150),
	greek = theme.rgb(206, 140, 44), celtic = theme.rgb(86, 128, 58),
}
M.FAITH_COLOR = FAITH_COLOR

local function signed(v) return (v > 0 and "+" or "") .. tostring(v) end

-- "+4 grain, +1% growth"; an empty table gives a dash.
local function effects_text(effects)
	local out = {}
	for _, k in ipairs(EFFECTS) do
		local v = effects and effects[k]
		if v and v ~= 0 then
			out[#out + 1] = string.format(T("cl.eff." .. k, k .. " %s"), string.find(k, "discount") and tostring(v) or signed(v))
		end
	end
	return #out > 0 and table.concat(out, ", ") or T("cl.realm.no_effects", "opens new regiments")
end

local function find(list, key)
	for _, it in ipairs(list or {}) do
		if it.key == key then return it end
	end
	return nil
end

local function has(list, key)
	for _, k in ipairs(list or {}) do
		if k == key then return true end
	end
	return false
end

local function level_of(p, key)
	for i, b in ipairs(p.buildings or {}) do
		if b == key then return p.levels and p.levels[i] or 1 end
	end
	return 0
end
M.level_of = level_of

local function text(parent, x, y, w, str, o)
	o = o or {}
	local n = kit.text({ parent = parent, x = x, y = y, w = w, h = o.h or 18, text = str, scale = o.scale or 0.95, color = o.color or theme.ink,
		pivot = o.pivot, wrap = o.wrap, font = o.font })
	if o.wrap then
		gui.set_pivot(n, gui.PIVOT_NW)
		gui.set_position(n, v3(x, y))
	else
		kit.fit_text(n, w, o.scale or 0.95, 0.55)
	end
	return n
end

local function heading(parent, x, y, w, str)
	text(parent, x, y, w, fmt.upper(str), { color = theme.ink_faint, scale = 0.85 })
	kit.box({ parent = parent, x = x + w / 2, y = y - 11, w = w, h = 1, image = "white", color = theme.rule })
end

local function card(parent, x, y, w, h, color)
	return kit.box({ parent = parent, x = x, y = y, w = w, h = h, image = "bar", slice = 7, color = color or theme.card })
end

local function bar(parent, x, y, w, frac, color)
	kit.box({ parent = parent, x = x + w / 2, y = y, w = w, h = 12, image = "bar", slice = 6, color = theme.track })
	if frac > 0 then
		kit.box({ parent = parent, x = x + w * frac / 2, y = y, w = math.max(12, w * frac), h = 12, image = "bar", slice = 6, color = color })
	end
end

local function button(parent, x, y, w, h, caption, style, enabled, on_click, icon, id)
	return kit.button({ id = id, parent = parent, x = x, y = y, w = w, h = h, text = caption, style = style or "normal", enabled = enabled == true,
		on_click = on_click, group = "modal", icon = icon, scale = 0.95 })
end

local function tile(parent, x, y, size, icon, level, max_level, selected, dimmed, on_click)
	local b = kit.button({ parent = parent, x = x, y = y, w = size, h = size, text = "", style = selected and "active" or "normal", group = "modal", on_click = on_click })
	local ic = kit.icon(b.node, 0, level and 5 or 0, size - 26, icon)
	if dimmed then gui.set_color(ic, vmath.vector4(1, 1, 1, 0.4)) end
	if level then
		for i = 1, max_level do
			kit.box({ parent = b.node, x = (i - (max_level + 1) / 2) * 13, y = -size / 2 + 11, w = 9, h = 9, image = "circle",
				color = i <= level and theme.gold or theme.track })
		end
	end
	return b
end

local function building_name(key, level)
	return fmt.building(key) .. (level and level > 0 and (" " .. (ROMAN[level] or level)) or "")
end
M.building_name = building_name

local function faith_name(key) return T("cl.faith." .. key, key) end

-- ---------------------------------------------------------------------- city

local function faith_bar(parent, x, y, w, realm, p)
	local cx = x
	local best = {}
	for i, t in ipairs(realm.traditions) do
		local share = p.faith and p.faith[i] or 0
		if share > 0 then
			local sw = w * share / 100
			kit.box({ parent = parent, x = cx + sw / 2, y = y, w = sw, h = 14, image = "white", color = FAITH_COLOR[t.key] or theme.ink_soft })
			cx = cx + sw
			best[#best + 1] = { key = t.key, share = share }
		end
	end
	table.sort(best, function(a, b) return a.share > b.share end)
	for i = 1, math.min(3, #best) do
		local lx = x + (i - 1) * (w / 3)
		kit.box({ parent = parent, x = lx + 5, y = y - 18, w = 10, h = 10, image = "circle", color = FAITH_COLOR[best[i].key] or theme.ink_soft })
		text(parent, lx + 14, y - 18, w / 3 - 18, string.format("%s %d%%", faith_name(best[i].key), best[i].share), { scale = 0.82, color = theme.ink_soft })
	end
end

local function owner_of(cv, p) return api.country_by_id(cv, p.owner) end

local function city_status(S, cv, realm, p, win, mine)
	local x, w, y = -526, 316, 226
	local function row(icon, label, value, color)
		kit.icon(win, x + 10, y, 22, icon)
		text(win, x + 28, y, 170, label, { color = theme.ink_soft })
		text(win, x + w, y, 150, value, { pivot = gui.PIVOT_E, color = color, scale = 1.02 })
		y = y - 25
	end
	row("recruits", T("cl.stat.population", "Population"), fmt.int(p.population))
	local up = (p.prosperity_target or 0) >= (p.prosperity or 0)
	row("prosperity", T("cl.stat.prosperity", "Prosperity"), string.format("%d%% → %d%%", p.prosperity or 0, p.prosperity_target or 0),
		up and theme.good or theme.red_dark)
	row("gold", T("cl.stat.city_gold", "Treasury gets"), fmt.signed((p.gold_milli or 0) / 1000), (p.gold_milli or 0) >= 0 and theme.good or theme.red_dark)
	row("grain", T("cl.stat.city_grain", "Grain balance"), fmt.signed((p.grain_milli or 0) / 1000), (p.grain_milli or 0) >= 0 and theme.good or theme.red_dark)
	if (p.goods or "") ~= "" then
		local g = find(realm.goods, p.goods)
		row("trade", fmt.goods(p.goods) or p.goods, g and next(g.effects or {}) and effects_text(g.effects) or "")
	end

	local delta = 0
	for _, part in ipairs(p.loyalty_parts or {}) do delta = delta + part.value end
	heading(win, x, y - 4, w, F("cl.city.loyalty", "Loyalty %d (%s per season)", p.loyalty or 0, signed(delta)))
	y = y - 26
	bar(win, x, y, w, (p.loyalty or 0) / 100, (p.loyalty or 0) >= 60 and theme.green or ((p.loyalty or 0) >= 35 and theme.gold or theme.red))
	y = y - 19
	for i, part in ipairs(p.loyalty_parts or {}) do
		local px = x + ((i - 1) % 2) * (w / 2 + 4)
		text(win, px, y, 122, T("cl.loyalty." .. part.key, part.key), { scale = 0.86, color = theme.ink_soft })
		text(win, px + w / 2 - 8, y, 30, signed(part.value), { scale = 0.9, pivot = gui.PIVOT_E, color = part.value > 0 and theme.good or theme.red_dark })
		if i % 2 == 0 then y = y - 17 end
	end
	if #(p.loyalty_parts or {}) % 2 == 1 then y = y - 17 end

	heading(win, x, y - 4, w, T("cl.city.faith", "Faith"))
	y = y - 28
	faith_bar(win, x, y, w, realm, p)
	y = y - 42

	local governor = politics.holder(owner_of(cv, p), "governor", p.id)
	if governor then
		text(win, x, y + 4, w, F("cl.city.governor", "Governor: %s", politics.person_name(S, cv, owner_of(cv, p), governor.house, governor.name)), { color = theme.ink_soft, scale = 0.9 })
		y = y - 22
	end
	heading(win, x, y, w, F("cl.city.policy", "Rule · autonomy %d%%", p.autonomy or 0))
	y = y - 32
	for i = 1, 3 do
		local ok = mine and api.planning(S) and api.preview_ok(S, "set_policy", { province = tostring(p.id), policy = tostring(i) })
		local active = p.policy == i
		button(win, x + 52 + (i - 1) * 106, y, 102, 30, T("cl.policy." .. i, tostring(i)), active and "active" or "normal", ok or active, function()
			if p.policy == i then return end
			if api.campaign.command(S, "set_policy", { province = tostring(p.id), policy = tostring(i) }) then M.open_city(S, p.id, S.city_sel, true) end
		end)
	end
	text(win, x, y - 22, w, T("cl.policy.hint." .. (p.policy or 0), ""), { scale = 0.8, color = theme.ink_soft, wrap = true, h = 32 })
end

local function level_line(realm_level, discount)
	local cost = math.floor((realm_level.gold or 0) * (100 - (discount or 0)) / 100)
	return F("cl.city.cost", "%d gold, %d season(s), upkeep %d", cost, realm_level.seasons or 1, realm_level.upkeep or 1)
end

local function needs_text(cv, me, p, level, chain)
	local out = {}
	if chain.coast and not p.coast then out[#out + 1] = T("cl.need.coast", "a sea coast") end
	if (level.population or 0) > (p.population or 0) then out[#out + 1] = F("cl.need.population", "%s people", fmt.int(level.population)) end
	if level.reform and not has(me and me.reforms, level.reform) then out[#out + 1] = F("cl.need.reform", "the reform “%s”", T("cl.reform." .. level.reform, level.reform)) end
	if level.goods then out[#out + 1] = F("cl.need.goods", "%s of your own or by trade", fmt.goods(level.goods) or level.goods) end
	return table.concat(out, ", ")
end

local function own_city_ids(cv)
	local ids = {}
	for _, p in ipairs(cv.provinces or {}) do
		if p.owner == cv.player_country then ids[#ids + 1] = p.id end
	end
	return ids
end

function M.open_city(S, pid, sel, quiet)
	local cv = api.cv_of(S)
	local p = cv and api.province(cv, pid)
	local realm = cv and api.scenario_info(S, cv).realm
	if not p or not realm then return end
	local me = api.player(cv)
	local mine = p.owner == cv.player_country and p.controller == cv.player_country
	local owner = api.country_by_id(cv, p.owner)
	if not sel or not find(realm.buildings, sel) then sel = p.buildings[1] or realm.buildings[1].key end
	S.city_sel, S.city_pid = sel, pid
	local W, H = 1100, 640
	local win, heading_node = api.modal(S, W, H, fmt.province(p) .. (mine and "" or " · " .. fmt.country(owner)), "capital", quiet,
		{ pages = { { -552, -192 }, { -190, 548 } }, title_w = W - 240 })
	S.modal_enter = function() api.close(S) end
	S.window = "city"
	local can_turn = #own_city_ids(cv) > 1
	local ax = gui.get_position(heading_node).x + kit.text_width(heading_node) + 26
	for _, side in ipairs({ -1, 1 }) do
		kit.arrow_button({ id = side < 0 and "city_prev" or "city_next", parent = win, x = ax + (side < 0 and 0 or 40), y = H / 2 - 36, w = 36, h = 36,
			left = side < 0, enabled = can_turn, group = "modal", on_click = function() M.turn_city(S, side) end })
	end
	city_status(S, cv, realm, p, win, mine)

	-- what stands in the city
	local x, w = -176, 704
	heading(win, x, 226, w, F("cl.city.buildings", "Buildings: %d of %d", #(p.buildings or {}), p.slots or 0))
	local step = math.min(88, w / math.max(8, p.slots or 8))
	for i = 1, p.slots or 0 do
		local key = p.buildings[i]
		local tx = x + step / 2 + (i - 1) * step
		if key then
			local chain = find(realm.buildings, key)
			local t = tile(win, tx, 170, step - 8, key, p.levels and p.levels[i] or 1, chain and #chain.levels or 1, sel == key, false, function() M.open_city(S, pid, key, true) end)
			if p.build_queued == key then kit.icon(t.node, step / 2 - 18, step / 2 - 18, 20, "hourglass") end
		else
			kit.box({ parent = win, x = tx, y = 170, w = step - 8, h = step - 8, image = "bar", slice = 7, color = theme.card })
			if p.build_queued ~= "" and level_of(p, p.build_queued) == 0 and i == #p.buildings + 1 then
				kit.icon(win, tx, 170, 40, p.build_queued)
				kit.icon(win, tx + 22, 192, 20, "hourglass")
			end
		end
	end

	-- what can be founded
	heading(win, x, 112, w, T("cl.city.available", "Can be founded"))
	local n = 0
	for _, chain in ipairs(realm.buildings) do
		if level_of(p, chain.key) == 0 then
			local ok = mine and api.preview_ok(S, "order_build", { province = tostring(pid), building = chain.key })
			local col, row = n % 11, math.floor(n / 11)
			local t = tile(win, x + 32 + col * 64, 72 - row * 62, 58, chain.key, nil, nil, sel == chain.key, not ok, function() M.open_city(S, pid, chain.key, true) end)
			if ok then t.id = "found" end
			n = n + 1
		end
	end

	-- the chosen building
	local chain = find(realm.buildings, sel)
	local level = level_of(p, sel)
	local top = -34
	card(win, x + w / 2, top - 104, w, 212)
	kit.icon(win, x + 38, top - 38, 52, sel)
	text(win, x + 74, top - 26, 400, building_name(sel, level), { font = "heading", scale = 0.7 })
	text(win, x + 74, top - 48, 400, level > 0 and effects_text(chain.levels[level].effects) or T("cl.city.not_built", "Not built yet"), { color = theme.ink_soft, scale = 0.92 })
	local nxt = chain.levels[level + 1]
	local y = top - 84
	if nxt then
		text(win, x + 16, y, w - 32, F("cl.city.next", "Next, %s: %s", building_name(sel, level + 1), effects_text(nxt.effects)), { scale = 1 })
		text(win, x + 16, y - 24, w - 32, level_line(nxt, me and me.build_discount), { color = theme.ink_soft })
		local needs = needs_text(cv, me, p, nxt, chain)
		if needs ~= "" then text(win, x + 16, y - 46, w - 32, F("cl.city.needs", "Needs: %s", needs), { color = theme.ink_soft }) end
		if mine and p.build_queued ~= "" then
			text(win, x + 16, y - 92, 420, F("cl.prov.building", "Building: %s (%d season(s) left)", building_name(p.build_queued, level_of(p, p.build_queued) + 1), p.build_left or 0), {})
			button(win, x + w - 100, y - 92, 170, 38, T("cl.btn.cancel", "Cancel"), "normal", api.planning(S), function()
				if api.campaign.command(S, "cancel_build", { province = tostring(pid) }) then M.open_city(S, pid, sel, true) end
			end, "cross")
		elseif mine then
			local ok, err = api.preview_ok(S, "order_build", { province = tostring(pid), building = sel })
			if not ok then text(win, x + 16, y - 92, 440, fmt.error_text(err), { color = theme.red_dark }) end
			button(win, x + w - 100, y - 92, 170, 38, level == 0 and T("cl.btn.build", "Build") or T("cl.btn.raise", "Raise"), "primary", ok, function()
				if api.campaign.command(S, "order_build", { province = tostring(pid), building = sel }, F("ui.msg.ordered_build", "Ordered: %s (%s)", building_name(sel, level + 1), fmt.province(p))) then
					M.open_city(S, pid, sel, true)
				end
			end, "farm", "build")
		end
	else
		text(win, x + 16, y, w - 32, T("cl.city.top", "This is as great as it can get."), { color = theme.ink_soft })
	end
	if mine and level > 0 then
		button(win, x + w - 84, top - 32, 140, 30, T("cl.btn.raze", "Pull down"), "dark", api.planning(S) and p.build_queued ~= sel, function()
			if S.raze_armed == pid .. sel then
				S.raze_armed = nil
				if api.campaign.command(S, "raze_building", { province = tostring(pid), building = sel }) then M.open_city(S, pid, nil, true) end
			else
				S.raze_armed = pid .. sel
				api.campaign.toast(S, F("cl.city.raze_confirm", "%s will be pulled down for nothing. Click again to confirm", building_name(sel, level)), true)
			end
		end)
	end
	if not kit.view.tall then button(win, x + w / 2 - 176, -288, 200, 40, T("cl.btn.close", "Close"), "dark", true, function() api.close(S) end, nil, "close") end
end

-- Left / right arrow beside a city name or the arrow keys: the next own city.
function M.turn_city(S, by)
	local cv = api.cv_of(S)
	local ids = cv and own_city_ids(cv) or {}
	if #ids < 2 then return false end
	local at
	for i, id in ipairs(ids) do
		if id == S.city_pid then at = i break end
	end
	if not at then return false end
	local pid = ids[((at - 1 + by) % #ids) + 1]
	if pid == S.city_pid then return false end
	M.open_city(S, pid, S.city_sel, true)
	return true
end

-- ---------------------------------------------------------------------- realm

local function economy(S, cv, realm, me, win)
	local b = me.budget or {}
	local x, w, y = -526, 330, 196
	heading(win, x, y, w, T("cl.realm.gold", "Gold per season"))
	local function line(label, v, strong)
		y = y - 20
		text(win, x, y, 220, label, { color = strong and theme.ink or theme.ink_soft, scale = strong and 1.05 or 0.95 })
		text(win, x + w, y, 100, (v > 0 and "+" or "") .. string.format("%.1f", v / 1000), { pivot = gui.PIVOT_E, scale = strong and 1.1 or 0.98,
			color = v >= 0 and theme.good or theme.red_dark })
	end
	line(T("cl.budget.taxes", "Taxes"), b.taxes or 0)
	line(T("cl.budget.industry", "Markets, workshops, ports"), b.industry or 0)
	if (b.goods or 0) > 0 then line(T("cl.budget.goods", "Sale of goods"), b.goods) end
	line(T("cl.budget.trade", "Trade agreements"), b.trade or 0)
	if (b.tribute or 0) ~= 0 then line(T("cl.budget.tribute", "Tribute of vassals"), b.tribute) end
	line(T("cl.budget.administration", "Administration"), -(b.administration or 0))
	line(T("cl.budget.buildings", "Upkeep of buildings"), -(b.buildings or 0))
	line(T("cl.budget.army", "Army"), -(b.army or 0))
	if (b.fleet or 0) > 0 then line(T("cl.budget.fleet", "Fleet"), -b.fleet) end
	if (b.loans or 0) > 0 then line(T("cl.budget.loans", "Payments to creditors"), -b.loans) end
	if (b.waste or 0) > 0 then line(T("cl.budget.waste", "Embezzled from a full treasury"), -b.waste) end
	line(T("cl.budget.total", "Total"), b.gold or 0, true)
	y = y - 28
	heading(win, x, y, w, T("cl.realm.grain", "Grain per season"))
	line(T("cl.budget.harvest", "Harvest"), b.harvest or 0)
	line(T("cl.budget.cities", "Cities eat"), -(b.cities or 0))
	line(T("cl.budget.rations", "Army rations"), -(b.rations or 0))
	if (b.spoiled or 0) > 0 then line(T("cl.budget.spoiled", "Spoiled in the granaries"), -b.spoiled) end
	line(T("cl.budget.total", "Total"), b.grain or 0, true)
	y = y - 30
	heading(win, x, y, w, T("cl.realm.taxes", "Taxes"))
	y = y - 30
	for i, rate in ipairs({ 7500, 10000, 12500 }) do
		button(win, x + 55 + (i - 1) * 110, y, 106, 32, T("cl.tax." .. rate, tostring(rate)), me.tax_rate_bp == rate and "active" or "normal", api.planning(S), function()
			if me.tax_rate_bp ~= rate and api.campaign.command(S, "set_tax", { rate = tostring(rate) }) then M.open(S, "economy", true) end
		end)
	end
	text(win, x, y - 24, w, T("cl.tax.hint." .. (me.tax_rate_bp or 10000), ""), { scale = 0.82, color = theme.ink_soft, wrap = true, h = 34 })

	-- goods
	local gx, gw = -170, 698
	heading(win, gx, 196, gw, T("cl.realm.goods", "Goods: your own and from trade partners"))
	local mine, theirs, partners = {}, {}, {}
	for _, t in ipairs(cv.trades or {}) do
		if t.active and t.paid then
			if t.buyer == me.id then partners[t.seller] = true elseif t.seller == me.id then partners[t.buyer] = true end
		end
	end
	for _, p in ipairs(cv.provinces or {}) do
		if (p.goods or "") ~= "" and p.owner == p.controller then
			if p.owner == me.id then mine[p.goods] = true elseif partners[p.owner] then theirs[p.goods] = true end
		end
	end
	local k = 0
	for _, g in ipairs(realm.goods or {}) do
		local own, got = mine[g.key], theirs[g.key]
		local cx, cy = gx + (k % 5) * 140, 168 - math.floor(k / 5) * 42
		kit.icon(win, cx + 11, cy - 6, 22, (own or got) and "check" or "cross")
		text(win, cx + 26, cy, 110, fmt.goods(g.key) or g.key, { color = (own or got) and theme.ink or theme.ink_faint })
		text(win, cx + 26, cy - 15, 110, next(g.effects or {}) and effects_text(g.effects) or T("cl.realm.goods_units", "special regiments"), { scale = 0.76, color = theme.ink_soft })
		k = k + 1
	end

	-- cities
	heading(win, gx, 78, gw, T("cl.realm.cities", "Cities"))
	local cols = { { 0, 190, "" }, { 250, 90, "loyalty" }, { 340, 100, "prosperity" }, { 430, 80, "gold" }, { 510, 80, "grain" }, { 540, 158, "building" } }
	local icons = { loyalty = "temple_jupiter", prosperity = "prosperity", gold = "gold", grain = "grain" }
	for _, c in ipairs(cols) do
		if icons[c[3]] then kit.icon(win, gx + c[1] - 14, 54, 20, icons[c[3]]) end
	end
	local ry = 28
	for _, p in ipairs(cv.provinces or {}) do
		if p.owner == me.id and ry > -236 then
			button(win, gx + 95, ry, 190, 25, fmt.province(p), "normal", true, function() M.open_city(S, p.id) end)
			local function cell(cx, str, color) text(win, gx + cx, ry, 80, str, { pivot = gui.PIVOT_E, color = color }) end
			cell(250, tostring(p.loyalty), (p.loyalty or 0) < 40 and theme.red_dark or nil)
			cell(340, tostring(p.prosperity) .. "%", (p.prosperity or 0) < 60 and theme.red_dark or nil)
			cell(430, fmt.signed((p.gold_milli or 0) / 1000))
			cell(510, fmt.signed((p.grain_milli or 0) / 1000), (p.grain_milli or 0) < 0 and theme.red_dark or nil)
			local note, color = T("cl.realm.idle", "nothing is being built"), theme.ink_faint
			if p.controller ~= me.id then note, color = T("cl.flag.occupied", "occupied"), theme.red_dark
			elseif p.build_queued ~= "" then note, color = building_name(p.build_queued, level_of(p, p.build_queued) + 1), theme.ink_soft end
			text(win, gx + 528, ry, 170, note, { color = color, scale = 0.86 })
			ry = ry - 27
		end
	end
end

local function reforms(S, cv, realm, me, win)
	local research = me.budget and me.budget.research or 0
	local bank = me.reform_points or 0
	local adopted = #(me.reforms or {})
	local surcharge = (realm.reform_step_pct or 0) * adopted
	local remaining = cv.seasons_total - cv.season + 1
	text(win, -526, 216, 1050, F("cl.reforms.hint", "%d points saved   ·   +%d per turn   ·   %d of %d adopted   ·   Cost +%d%%",
		bank, research, adopted, #realm.reforms, surcharge), { color = theme.ink })
	text(win, -526, 195, 1050, T("cl.reforms.switch", "Switching keeps your points. Estimates use the current research rate."), { scale = 0.84, color = theme.ink_soft })
	for ci, branch in ipairs({ "economy", "war", "state" }) do
		local cx = -526 + (ci - 1) * 354
		local count, total = 0, 0
		for _, r in ipairs(realm.reforms) do
			if r.branch == branch then
				total = total + 1
				if has(me.reforms, r.key) then count = count + 1 end
			end
		end
		heading(win, cx, 172, 338, T("cl.reforms." .. branch, branch) .. "   " .. count .. "/" .. total)
		local y = 124
		for _, r in ipairs(realm.reforms) do
			if r.branch == branch then
				local done, current = has(me.reforms, r.key), me.reform == r.key
				-- every adopted reform makes the next one dearer (reform_cost in the core)
				local cost = math.floor(r.cost * (100 + surcharge) / 100)
				if current and (me.reform_cost or 0) > 0 then cost = me.reform_cost end
				local locked = {}
				for _, need in ipairs(r.requires or {}) do
					if not has(me.reforms, need) then locked[#locked + 1] = T("cl.reform." .. need, need) end
				end
				local open = not done and #locked == 0
				local b = kit.button({ id = not current and "reform" or nil, parent = win, x = cx + 169, y = y, w = 338, h = 70, text = "", group = "modal", enabled = (open and api.planning(S)) == true,
					style = current and "active" or "normal", on_click = function()
						if not current and api.campaign.command(S, "set_reform", { reform = r.key }) then M.open(S, "reforms", true) end
					end })
				if done then gui.set_color(b.node, theme.rgb(190, 214, 160)) end
				kit.icon(b.node, -146, 0, 32, done and "check" or "reform", (open or done) and theme.white or vmath.vector4(1, 1, 1, 0.45))
				local active_ink = current and b.enabled and theme.button.active.text or nil
				text(b.node, -122, 20, current and 188 or 214, T("cl.reform." .. r.key, r.key), { scale = 1.02, color = active_ink })
				text(b.node, -122, 1, 282, effects_text(r.effects), { scale = 0.84, color = active_ink or theme.ink_soft })
				if not done then
					local got = math.min(bank, cost)
					text(b.node, 158, 20, current and 86 or 60, current and string.format("%d / %d", got, cost) or tostring(cost),
						{ pivot = gui.PIVOT_E, scale = 0.9, color = active_ink })
					if #locked > 0 then
						text(b.node, -122, -20, 282, F("cl.reforms.after", "After %s", table.concat(locked, ", ")), { scale = 0.8, color = theme.ink_faint })
					elseif research > 0 then
						-- Even a fully funded reform is adopted only at the end of a turn.
						local turns = math.max(1, math.ceil((cost - got) / research))
						local late = turns > remaining
						local eta = late and F("cl.reforms.late", "%d {turn|turns} past the end", turns - remaining)
							or turns == 1 and T("cl.reforms.now", "End of this turn")
							or F("cl.reforms.eta", "In %d {turn|turns}", turns)
						if current then bar(b.node, -122, -20, 112, got / math.max(1, cost), active_ink or theme.gold) end
						local warning = active_ink and theme.rgb(100, 20, 12) or theme.red_dark
						text(b.node, 158, -20, current and 160 or 280, eta,
							{ pivot = gui.PIVOT_E, scale = 0.84, color = late and warning or active_ink or theme.good })
					end
				end
				y = y - 78
			end
		end
	end
end

local function religion(S, cv, realm, me, win)
	local b = me.budget or {}
	kit.icon(win, -510, 192, 34, "piety")
	text(win, -486, 200, 420, F("cl.rel.piety", "Piety %d of 100 (%s per season)", me.piety or 0, signed(b.piety or 0)), { scale = 1.05 })
	bar(win, -486, 182, 420, (me.piety or 0) / 100, theme.rgb(210, 110, 40))
	text(win, -40, 194, 566, F("cl.rel.piety_hint", "From %d the people are proud (+1 loyalty everywhere), at %d and below they grumble. Temples raise piety, rites spend it.",
		realm.piety_high or 60, realm.piety_low or 10), { scale = 0.84, color = theme.ink_soft, wrap = true, h = 40 })

	-- traditions of the realm, weighted by population
	local totals, people = {}, 0
	for _, p in ipairs(cv.provinces or {}) do
		if p.owner == me.id then
			people = people + p.population
			for i in ipairs(realm.traditions) do totals[i] = (totals[i] or 0) + p.population * (p.faith and p.faith[i] or 0) / 100 end
		end
	end
	local faith = {}
	for i in ipairs(realm.traditions) do faith[i] = people > 0 and math.floor((totals[i] or 0) * 100 / people + 0.5) or 0 end
	heading(win, -526, 140, 1052, T("cl.rel.traditions", "Traditions of your people"))
	faith_bar(win, -526, 116, 1052, realm, { faith = faith })
	text(win, -526, 74, 1052, T("cl.rel.traditions_hint", "Foreign rites lower loyalty. Temples and direct rule spread the tradition of your state; the reform of tolerance makes the difference matter less."),
		{ scale = 0.84, color = theme.ink_soft })

	-- gods
	heading(win, -526, 44, 1052, T("cl.rel.gods", "Gods and rites"))
	for i, g in ipairs(realm.gods) do
		local cx = -526 + 101 + (i - 1) * 212.5
		card(win, cx, -92, 202, 236)
		kit.icon(win, cx, -8, 54, g.temple)
		text(win, cx, -48, 186, T("cl.god." .. g.key, g.key), { pivot = gui.PIVOT_CENTER, font = "heading", scale = 0.62 })
		local temples = 0
		for _, p in ipairs(cv.provinces or {}) do
			if p.owner == me.id and level_of(p, g.temple) > 0 then temples = temples + 1 end
		end
		text(win, cx, -70, 186, F("cl.rel.temples", "Temples: %d", temples), { pivot = gui.PIVOT_CENTER, scale = 0.88, color = theme.ink_soft })
		text(win, cx - 92, -86, 184, F("cl.rel.rite", "Rite: %s", effects_text(g.rite)), { scale = 0.84, wrap = true, h = 48 })
		if me.rite == g.key then
			text(win, cx, -184, 186, F("cl.rel.active", "In force for %d more", math.max(0, (me.rite_until or 0) - cv.season)), { pivot = gui.PIVOT_CENTER, color = theme.good })
		else
			local ok, err = api.preview_ok(S, "hold_rite", { god = g.key })
			if not ok then text(win, cx, -152, 186, fmt.error_text(err), { pivot = gui.PIVOT_CENTER, scale = 0.78, color = theme.red_dark }) end
			button(win, cx, -184, 182, 34, T("cl.rel.hold", "Hold the rite"), "primary", ok, function()
				if api.campaign.command(S, "hold_rite", { god = g.key }) then M.open(S, "religion", true) end
			end)
		end
	end
	text(win, -526, -232, 1052, F("cl.rel.cost", "A rite costs %d piety and %d gold and lasts %d seasons.", realm.rite_piety or 20, realm.rite_gold or 25, realm.rite_seasons or 4),
		{ scale = 0.88, color = theme.ink_soft })
end

-- shared with screens/politics.lua
M.text, M.heading, M.card, M.bar, M.button, M.effects_text = text, heading, card, bar, button, effects_text

local TABS = {
	{ "economy", "gold", economy }, { "market", "market", market.draw }, { "reforms", "reform", reforms }, { "religion", "piety", religion },
	{ "fleet", "fleet", fleet.draw }, { "laws", "law", laws.draw }, { "houses", "influence", politics.houses }, { "people", "recruits", politics.people },
}

-- The strips of the pages on a phone held upright.
local LEAVES = {
	economy = { { -552, -184 }, { -186, 548 } }, market = { { -552, 178 }, { 172, 548 } }, reforms = { { -552, -180 }, { -184, 176 }, { 172, 548 } },
	religion = { { -552, 112 }, { -112, 548 } }, fleet = { { -552, -184 }, { -186, 184 }, { 180, 548 } }, laws = { { -552, -236 }, { -242, 548 } },
	houses = { { -552, 178 }, { -180, 548 } }, people = { { -552, 148 }, { 144, 548 } },
}

function M.open(S, tab, quiet)
	local cv = api.cv_of(S)
	local realm = cv and api.scenario_info(S, cv).realm
	local me = cv and api.player(cv)
	if not realm or not me then return end
	tab = tab or S.realm_tab or "economy"
	if tab ~= S.realm_tab then S.leaf_page = nil end
	S.realm_tab = tab
	local tall = kit.view.tall
	local win = api.modal(S, 1100, 640, T("cl.realm.title", "The realm"), "realm", quiet, { pages = LEAVES[tab], top = 128 })
	S.window = tab
	S.modal_enter = function() api.close(S) end
	for i, t in ipairs(TABS) do
		local open = true
		if t[1] == "market" then open = #(cv.market or {}) > 0
		elseif t[1] == "fleet" then open = cv.naval == true
		elseif t[1] == "laws" then open = #(me.laws or {}) > 0
		elseif t[1] == "houses" or t[1] == "people" then open = #(me.houses or {}) > 0 end
		local col, row = (i - 1) % 4, math.floor((i - 1) / 4)
		if tall and i == 1 then kit.box({ parent = S.leaf.tabs, x = 0, y = 0, w = 680, h = 126, image = "bar", slice = 7, color = theme.rgb(24, 15, 9) }) end
		button(tall and S.leaf.tabs or win, tall and (col - 1.5) * 161 or -290 + (i - 1) * 104, tall and 30 - row * 58 or 284, tall and 157 or 102, tall and 52 or 38, T("cl.realm." .. t[1], t[1]), tab == t[1] and "active" or "normal", open, function()
			S.pol_grant = nil
			if tab ~= t[1] then M.open(S, t[1], true) end
		end, t[2], "tab_" .. t[1])
		if tab == t[1] then t[3](S, cv, realm, me, win) end
	end
	if not tall then button(win, 0, -288, 200, 40, T("cl.btn.close", "Close"), "dark", true, function() api.close(S) end, nil, "close") end
end

return M
