-- chronicle.lua — turns the campaign journal (machine tokens such as "battle:18:rome:ostia")
-- into readable season-report lines. The core writes "season:N" when season N begins to
-- resolve and "season:N+1" when it is over, so the season just played lies between the last
-- two markers. Unknown or noisy entries are skipped.

local fmt = require("lua.ui.fmt")

local M = {}

local function split(s)
	local out = {}
	for part in string.gmatch(s, "([^:]+)") do out[#out + 1] = part end
	return out
end

local function set(words)
	local out = {}
	for w in string.gmatch(words, "%S+") do out[w] = true end
	return out
end

local function indexes(cv)
	local by_country, by_province, army_country = {}, {}, {}
	for _, c in ipairs(cv.countries or {}) do by_country[c.key] = c end
	for _, p in ipairs(cv.provinces or {}) do by_province[p.key] = p end
	for _, a in ipairs(cv.armies or {}) do army_country[a.id] = a.country end
	return by_country, by_province, army_country
end

-- News that are ours whoever they name, and those worth telling about others: next to us and far away.
local OURS = set("retreat surrender peace peace_demand peace_sought alliance trade_signed embassy claim grain_bought draft_cancelled finished halted hunger")
local NEAR = set("war_declared battle capture assault sack gates bows bribed treaty treaty_white peace_gold call_to_arms civil_war restored coalition coalition_over vassal freedom_war uprising risen character law_passed alliance_by civil_strife genius great_death")
local FAR = set("war_declared capture bows treaty civil_war restored coalition vassal freedom_war risen genius great_death")

-- News of the latest season: { us = lines, near = lines, far = lines }, a line is { icon=, text=, tone="good"|"bad"|"info", at = province id or nil }.
-- opts = { house = function(index), person = function(house, name) } names the player's own people; goods = { [key] = true } we live by.
function M.season_news(cv, opts)
	local log = cv.log or {}
	local start, stop = 1, #log
	local found = 0
	for i = #log, 1, -1 do
		if string.sub(log[i], 1, 7) == "season:" then
			found = found + 1
			if found == 1 then
				stop = i - 1
			else
				start = i + 1
				break
			end
		end
	end
	local by_country, by_province, army_country = indexes(cv)
	local me = cv.player_country
	local my_key
	for _, c in ipairs(cv.countries or {}) do
		if c.id == me then my_key = c.key end
	end
	local function cname(key) return by_country[key] and fmt.country(by_country[key]) or tostring(key) end
	local function pname(key) return by_province[key] and fmt.province(by_province[key]) or tostring(key) end
	local function mine_prov(key) return by_province[key] and by_province[key].owner == me end
	local bordering
	local function near(key)
		if not bordering then
			local owner = {}
			bordering = {}
			for _, p in ipairs(cv.provinces or {}) do owner[p.id] = p.owner end
			for _, p in ipairs(cv.provinces or {}) do
				if p.owner == me then
					for _, nb in ipairs(p.neighbors or {}) do bordering[owner[nb] or 0] = true end
				end
			end
		end
		local c = by_country[key]
		return c ~= nil and c.id ~= me and bordering[c.id] == true
	end
	local names = opts or {}
	local function house(i) return names.house and names.house(tonumber(i) or 0) or tostring(i) end
	local function person(h, n) return names.person and names.person(tonumber(h) or 0, tonumber(n) or 0) or "?" end
	local function law(key, option) return names.law and names.law(key, option) or tostring(key) .. ": " .. tostring(option) end
	-- whom we watch: those at our borders, enemies and friends, wherever they live
	local watched = {}
	local function tie(list, a, b, live)
		for _, x in ipairs(list or {}) do
			if not live or x.active then
				if x[a] == me then watched[x[b]] = true elseif x[b] == me then watched[x[a]] = true end
			end
		end
	end
	tie(cv.wars, "a", "b", true)
	tie(cv.alliances, "a", "b")
	tie(cv.trades, "buyer", "seller", true)
	for _, c in ipairs(cv.countries or {}) do
		if c.overlord == me then watched[c.id] = true elseif c.id == me and (c.overlord or 0) ~= 0 then watched[c.overlord] = true end
	end
	local news = { us = {}, near = {}, far = {} }
	local lines = {}
	local cur, raw = {}, {}  -- the line of the journal that is being told
	-- Whose news this is; nil = nobody needs it.
	local function scope()
		local kind = raw[1]
		if OURS[kind] then return "us" end
		local by = false
		for i = 2, #raw do
			local c, p = by_country[raw[i]], by_province[raw[i]]
			if raw[i] == my_key or p and (p.owner == me or p.controller == me) then return "us" end
			if c then by = by or watched[c.id] or near(raw[i]) end
			if p then by = by or watched[p.owner] or watched[p.controller] end
		end
		if by then return NEAR[kind] and "near" or nil end
		return FAR[kind] and "far" or nil
	end
	local function place()
		for i = 2, #raw do
			if by_province[raw[i]] then return by_province[raw[i]].id end
		end
	end
	local function add(icon, tone, text)
		local where = cur.scope or scope()
		if where then lines[#lines + 1] = { icon = icon, tone = where == "us" and tone or "info", text = text, at = place(), scope = where } end
	end
	local built, raised = {}, {}
	local our_retreat = false -- the core logs the loser's retreat right before the battle line
	local retreat_to = nil
	for i = start, stop do
		local p = split(log[i])
		local kind = p[1]
		raw, cur = p, {}
		local heard = not (opts and opts.news) or opts.news(p)
		if kind == "genius" or kind == "great_death" then
			-- the whole world talks of such men, even where nobody can name their country
			local who = by_country[p[2]]
			local war = kind == "great_death" or p[3] == "war_genius"
			local h, n = p[kind == "genius" and 4 or 3], p[kind == "genius" and 5 or 4]
			local name = who and names.stranger and names.stranger(who, tonumber(h) or 0, tonumber(n) or 0) or "?"
			local line
			if p[2] == my_key then
				line = fmt.f(kind == "genius" and "cl.chr.genius_ours_" .. p[3] or "cl.chr.great_death_ours", "%s", name)
			elseif heard then
				line = fmt.f(kind == "genius" and "cl.chr.genius_" .. p[3] or "cl.chr.great_death", "%s: %s", cname(p[2]), name)
			elseif war and kind == "genius" then
				line = fmt.t("cl.chr.genius_far", "Merchants tell of a great conqueror beyond the known lands")
			end
			if line then
				table.insert(lines, 1, { scope = p[2] == my_key and "us" or "near", icon = "glory", tone = (p[2] == my_key) == (kind == "genius") and "good" or p[2] == my_key and "bad" or kind == "genius" and war and "bad" or "info", text = line })
			end
			kind = nil
		end
		if not heard then kind = nil end  -- the far side of the world
		if kind == "retreat" then
			our_retreat = army_country[tonumber(p[2])] == me
			retreat_to = p[3]
		end
		if kind == "battle" then
			local winner, prov = p[3], p[4]
			if winner == my_key then
				add("battle", "good", fmt.f("cl.chr.battle_won", "Victory at %s", pname(prov)))
			elseif our_retreat or (by_province[prov] and (by_province[prov].owner == me or by_province[prov].controller == me)) then
				add("battle", "bad", fmt.f("cl.chr.battle_lost", "Defeat at %s: %s won", pname(prov), cname(winner)))
			else
				add("battle", "info", fmt.f("cl.chr.battle_other", "Battle at %s: %s won", pname(prov), cname(winner)))
			end
			if our_retreat then
				add("march", "bad", fmt.f("cl.chr.retreat", "Our army retreated to %s", pname(retreat_to)))
			end
			our_retreat = false
		elseif kind == "assault" then
			local winner, prov = p[3], p[4]
			local city = by_province[prov]
			local ours = city and (city.controller == me or city.owner == me)
			-- the city that held out still has its ruler; a fallen one is told by "captured"
			if city and by_country[winner] and city.controller == by_country[winner].id and not (log[i + 1] or ""):find("^capture:") then
				add("siege", ours and "good" or city.works_by == me and "bad" or "info", fmt.f("cl.chr.assault_failed", "%s: the assault has failed", pname(prov)))
			end
		elseif kind == "sally" then
			local winner, city = p[3], by_province[p[4]]
			local burnt = city and by_country[winner] and city.controller == by_country[winner].id
			local ours = city and city.controller == me
			add("siege", burnt == ours and "good" or "bad", burnt and fmt.f("cl.chr.sally_won", "%s: the garrison has burnt the siege works", pname(p[4])) or fmt.f("cl.chr.sally_lost", "%s: the sally has failed", pname(p[4])))
		elseif kind == "sack" then
			add("gold", p[3] == my_key and "good" or mine_prov(p[2]) and "bad" or "info", fmt.f("cl.chr.sack", "%s plundered %s: %s gold", cname(p[3]), pname(p[2]), tostring(p[4])))
		elseif kind == "gates" then
			add("siege", p[3] == my_key and "good" or mine_prov(p[2]) and "bad" or "info", fmt.f("cl.chr.gates", "%s opens its gates to %s without a fight", pname(p[2]), cname(p[3])))
		elseif kind == "bows" then
			add("glory", p[3] == my_key and "good" or "info", fmt.f("cl.chr.bows", "%s has lost its capital and bows whole to %s", cname(p[2]), cname(p[3])))
		elseif kind == "spoils" and p[2] == my_key then
			add("gold", "good", fmt.f("cl.chr.spoils", "Spoils of %s: %s gold", pname(p[3]), tostring(p[4])))
		elseif kind == "beaten_join" and p[2] == my_key then
			add("recruits", "good", fmt.f("cl.chr.beaten_join", "%s gives soldiers to our ruler, regiments: %s", pname(p[3]), tostring(p[4])))
		elseif kind == "disbanded" and p[2] == my_key then
			add("recruits", "info", fmt.f("cl.chr.disbanded", "Sent home: %s, %s men", fmt.unit(p[3] .. ":" .. (p[4] or "")), tostring(p[5])))
		elseif kind == "bribed" then
			add("gold", p[3] == my_key and "bad" or "info", fmt.f("cl.chr.bribed", "%s has bought %s: its gates were opened from inside for %s gold", cname(p[2]), pname(p[4]), tostring(p[5])))
		elseif kind == "discord" and p[3] == my_key then
			add("influence", "bad", fmt.f("cl.chr.discord", "Agents of %s set our houses against each other: concord −12", cname(p[2])))
		elseif kind == "quarrel" and (p[3] == my_key or p[4] == my_key) then
			add("influence", "bad", fmt.f("cl.chr.quarrel", "%s has set us and %s at odds", cname(p[2]), cname(p[3] == my_key and p[4] or p[3])))
		elseif kind == "capture" then
			local prov, who = p[2], p[3]
			local tone = who == my_key and "good" or (mine_prov(prov) and "bad" or "info")
			add("siege", tone, fmt.f("cl.chr.capture", "%s captured %s", cname(who), pname(prov)))
		elseif kind == "surrender" then
			local army = tonumber(p[2])
			local tone = army_country[army] == me and "bad" or "info"
			if tone == "bad" then add("cross", tone, fmt.f("cl.chr.surrender", "An army surrendered (#%s)", tostring(p[2]))) end
		elseif kind == "peace" then
			if p[2] == "white" then
				add("peace", "good", fmt.f("cl.chr.peace_white", "Peace with %s", cname(p[3])))
			else
				add("peace", "good", fmt.f("cl.chr.peace_cede", "Peace: %s ceded", pname(p[3])))
			end
		elseif kind == "war_declared" then
			add("war", (p[2] == my_key or p[3] == my_key) and "bad" or "info",
				fmt.f("cl.chr.war", "%s declared war on %s", cname(p[2]), cname(p[3])))
		elseif kind == "call_to_arms" then
			-- wars of the far side of the world are not our news
			if p[2] == my_key or p[3] == my_key or p[4] == my_key or near(p[2]) then
				add("alliance", p[4] == my_key and "bad" or (p[3] == my_key and "good" or "info"), fmt.f("cl.chr.call_to_arms", "%s joins the war for %s", cname(p[2]), cname(p[3])))
			end
		elseif kind == "sea_battle" then
			local we = p[2] == my_key or p[3] == my_key
			if we or near(p[2]) or near(p[3]) then
				add("fleet", p[2] == my_key and "good" or (p[3] == my_key and "bad" or "info"),
					fmt.f("cl.chr.sea_battle", "Battle at sea: %s beat %s, squadrons lost %s and %s", cname(p[2]), cname(p[3]), tostring(p[4]), tostring(p[5])))
			end
		elseif kind == "blockade" then
			if p[2] == my_key or p[3] == my_key or near(p[3]) then
				add("blockade", p[2] == my_key and "good" or (p[3] == my_key and "bad" or "info"), fmt.f("cl.chr.blockade", "Harbours blockaded: %s, by %s", cname(p[3]), cname(p[2])))
			end
		elseif kind == "sea_raid" then
			if p[2] == my_key or p[3] == my_key then
				add("fleet", p[2] == my_key and "good" or "bad", fmt.f("cl.chr.sea_raid", "Raid from the sea: %s takes %s gold from %s", cname(p[2]), tostring(p[4]), cname(p[3])))
			end
		elseif kind == "ships_ready" and p[2] == my_key then
			add("fleet", "good", fmt.f("cl.chr.ships_ready", "New squadrons are launched: %s", tostring(p[3])))
		elseif kind == "ships_lost" and p[2] == my_key then
			add("fleet", "bad", fmt.f("cl.chr.ships_lost", "Squadrons out of service: %s", tostring(p[3])))
		elseif kind == "halted" then
			add("march", "bad", fmt.f("cl.chr.halted", "The army has halted: the way to %s is closed", pname(p[3])))  -- written only for our armies
		elseif kind == "passage" then
			if p[2] == my_key or p[3] == my_key then add("march", "good", fmt.f("cl.chr.passage", "Right of passage: %s and %s", cname(p[2]), cname(p[3]))) end
		elseif kind == "civil_war" then
			add("war", p[2] == my_key and "bad" or "info", fmt.f("cl.chr.civil_war", "Civil war! %s falls apart, cities lost: %s. New state: %s", cname(p[2]), tostring(p[4]), cname(p[3])))
		elseif kind == "restored" then
			add("war", p[2] == my_key and "bad" or "info", fmt.f("cl.chr.restored", "%s is free again: cities that left %s: %s", cname(p[3]), cname(p[2]), tostring(p[4])))
		elseif kind == "alliance" then
			add("alliance", "good", fmt.f("cl.chr.alliance", "Alliance with %s", cname(p[2])))
		elseif kind == "alliance_broken" then
			add("alliance", "bad", fmt.f("cl.chr.alliance_broken", "Alliance %s - %s broken", cname(p[2]), cname(p[3])))
		elseif kind == "trade_signed" then
			add("trade", "good", fmt.f("cl.chr.trade", "Trade with %s: %s gold/season", cname(p[2]), tostring(p[3])))
		elseif kind == "trade_cancelled_by_war" or kind == "trade_ended" then
			add("trade", "info", fmt.t("cl.chr.trade_ended", "A trade agreement ended"))
		elseif kind == "glory" then
			if p[2] == my_key then
				add("glory", "good", fmt.f("cl.chr.glory", "+%s glory: %s (%s)", tostring(p[3]), fmt.t("cl.glory." .. tostring(p[4]), tostring(p[4])), pname(p[5])))
			end
		elseif kind == "treaty" then
			local tone = p[2] == my_key and "good" or (p[3] == my_key and "bad" or "info")
			add("peace", tone, fmt.f("cl.chr.treaty", "Peace: %s loses %s to %s", cname(p[3]), pname(p[4]), cname(p[2])))
		elseif kind == "treaty_white" then
			add("peace", (p[2] == my_key or p[3] == my_key) and "good" or "info", fmt.f("cl.chr.treaty_white", "Peace: %s and %s", cname(p[2]), cname(p[3])))
		elseif kind == "peace_demand" then
			add("war", "bad", fmt.f("cl.chr.peace_demand", "%s demands %s! Retake it next season or it is lost", cname(p[2]), pname(p[3])))
		elseif kind == "peace_sought" then
			add("peace", "good", fmt.f("cl.chr.peace_sought", "%s would accept peace now", cname(p[2])))
		elseif kind == "trade_by" then
			add("trade", p[3] == my_key and "good" or "info", fmt.f("cl.chr.trade_by", "Trade: %s and %s", cname(p[2]), cname(p[3])))
		elseif kind == "alliance_by" then
			add("alliance", "info", fmt.f("cl.chr.alliance_by", "New alliance: %s and %s", cname(p[2]), cname(p[3])))
		elseif kind == "coalition" then
			if p[2] == my_key then add("war", "bad", fmt.f("cl.chr.coalition_us", "Our neighbours fear us: a coalition of %s against us", tostring(p[3])))
			else add("alliance", "info", fmt.f("cl.chr.coalition", "A coalition gathers against %s", cname(p[2]))) end
		elseif kind == "coalition_over" then
			add("peace", p[2] == my_key and "good" or "info", fmt.f("cl.chr.coalition_over", "The coalition against %s has broken up", cname(p[2])))
		elseif kind == "coalition_joined" then
			add("alliance", "good", fmt.f("cl.chr.coalition_joined", "%s joined the coalition against %s", cname(p[2]), cname(p[3])))
		elseif kind == "coalition_left" then
			add("alliance", "info", fmt.f("cl.chr.coalition_left", "%s left the coalition against %s", cname(p[2]), cname(p[3])))
		elseif kind == "vassal" then
			add("capital", p[2] == my_key and "good" or "info", fmt.f("cl.chr.vassal", "%s is now a vassal of %s", cname(p[3]), cname(p[2])))
		elseif kind == "vassal_released" then
			add("capital", "info", fmt.f("cl.chr.vassal_released", "%s is free again", cname(p[3])))
		elseif kind == "freedom_war" then
			add("war", p[3] == my_key and "bad" or "info", fmt.f("cl.chr.freedom_war", "%s rises against its lord: %s", cname(p[2]), cname(p[3])))
		elseif kind == "pact" then
			add("peace", (p[2] == my_key or p[3] == my_key) and "good" or "info", fmt.f("cl.chr.pact", "Non-aggression pact: %s and %s", cname(p[2]), cname(p[3])))
		elseif kind == "guarantee" then
			add("fort", p[3] == my_key and "good" or "info", fmt.f("cl.chr.guarantee", "%s vouches for the independence of %s", cname(p[2]), cname(p[3])))
		elseif kind == "gift" then
			if p[2] == my_key or p[3] == my_key then add("gold", p[3] == my_key and "good" or "info", fmt.f("cl.chr.gift", "A gift: %s to %s, %s gold", cname(p[2]), cname(p[3]), tostring(p[4]))) end
		elseif kind == "peace_gold" then
			add("peace", p[2] == my_key and "good" or (p[3] == my_key and "bad" or "info"), fmt.f("cl.chr.peace_gold", "Peace: %s pays %s %s gold", cname(p[3]), cname(p[2]), tostring(p[4])))
		elseif kind == "embassy_by" then
			if p[3] == my_key then add("embassy", "good", fmt.f("cl.chr.embassy_by", "An embassy arrived: %s", cname(p[2]))) end
		elseif kind == "claim_by" then
			if mine_prov(p[3]) then add("claim", "bad", fmt.f("cl.chr.claim_by", "%s claims %s: war is near", cname(p[2]), pname(p[3]))) end
		elseif kind == "grain_bought" then
			add("grain", "info", fmt.f("cl.chr.grain_bought", "The granary ran dry: %s grain bought for %s gold", tostring(p[3]), tostring(p[4])))
		elseif kind == "embassy" then
			add("embassy", "good", fmt.f("cl.chr.embassy", "Embassy received by %s", cname(p[2])))
		elseif kind == "claim" then
			add("claim", "info", fmt.f("cl.chr.claim", "Claim on %s", pname(p[2])))
		elseif kind == "battle" or kind == "retreat" then
			-- handled above
		elseif kind == "build_done" and mine_prov(p[2]) then
			local level = ({ "", " II", " III" })[tonumber(p[4] or "1")] or ""
			built[#built + 1] = { icon = p[3] or "farm", at = place(), what = fmt.building(p[3]) .. level, where = pname(p[2]) }
		elseif kind == "reform_done" and p[2] == my_key then
			add("reform", "good", fmt.f("cl.chr.reform_done", "Reform adopted: %s", fmt.t("cl.reform." .. tostring(p[3]), tostring(p[3]))))
		elseif kind == "law_passed" then
			local what = law(p[3], p[4])
			if p[2] == my_key then add("law", "good", fmt.f("cl.chr.law_passed", "The law is passed, %s to %s: %s", tostring(p[5]), tostring(p[6]), what))
			elseif p[3] == "constitution" then add("law", "info", fmt.f("cl.chr.law_other", "%s has a new order. %s", cname(p[2]), what)) end
		elseif kind == "law_failed" and p[2] == my_key then
			add("law", "bad", fmt.f("cl.chr.law_failed", "The council voted the law down, %s to %s: %s", tostring(p[5]), tostring(p[6]), law(p[3], p[4])))
		elseif kind == "loan_taken" and p[2] == my_key then
			add("gold", "info", fmt.f("cl.chr.loan_taken", "The house %s lent %s gold", house(p[3]), tostring(p[4])))
		elseif kind == "loan_repaid" and p[2] == my_key then
			add("gold", "good", fmt.f("cl.chr.loan_repaid", "The debt to the house %s is repaid", house(p[3])))
		elseif kind == "loan_repudiated" then
			if p[2] == my_key then add("gold", "bad", fmt.f("cl.chr.loan_repudiated", "We refused to pay the house %s", house(p[3]))) end
		elseif kind == "market" then
			local up = (tonumber(p[3]) or 0) > 0
			if names.goods and not names.goods[p[2]] then up = nil end  -- prices of what we neither have nor sell
			cur.scope = "us"
			if up ~= nil then add("market", "info", fmt.f(up and "cl.chr.market_up" or "cl.chr.market_down", up and "Shortage: %s is getting dearer" or "Glut: %s is getting cheaper", fmt.goods(p[2]) or p[2])) end
		elseif kind == "risen" then
			add("glory", "info", fmt.f("cl.chr.risen", "%s is a great power now and contends for glory", cname(p[2])))
		elseif kind == "character" then
			-- of the whole world only the neighbours concern us
			if near(p[2]) then add("capital", "info", fmt.f("cl.chr.character", "%s: a new ruler, a new temper — %s", cname(p[2]), fmt.t("cl.style." .. tostring(p[3]), tostring(p[3])))) end
		elseif kind == "ruler" and p[2] == my_key then
			add("glory", "good", fmt.f("cl.chr.ruler", "New ruler: %s", person(p[3], p[4])))
		elseif kind == "succession" and p[2] == my_key then
			add("influence", "bad", fmt.t("cl.chr.succession", "The strong houses contest the succession: concord −15"))
		elseif kind == "crown" and p[2] == my_key then
			local grade = tostring(p[5])
			add("capital", grade == "strong" and "good" or "bad", fmt.f("cl.chr.crown_" .. grade, "%s inherits the throne", person(p[3], p[4])))
		elseif kind == "born" and p[2] == my_key then
			add("glory", "good", fmt.f("cl.chr.born", "A child is born to the ruler: %s", person(p[3], p[4])))
		elseif kind == "heir" and p[2] == my_key then
			add("capital", "info", fmt.f("cl.chr.heir", "Named heir: %s", person(p[3], p[4])))
		elseif kind == "disinherited" and p[2] == my_key then
			add("capital", "bad", fmt.f("cl.chr.disinherited", "Disinherited: %s", person(p[3], p[4])))
		elseif kind == "regency" and p[2] == my_key then
			add("capital", "bad", fmt.f("cl.chr.regency", "The ruler is a child. Regent: %s", person(p[3], p[4])))
		elseif kind == "regency_over" and p[2] == my_key then
			add("capital", "good", fmt.f("cl.chr.regency_over", "%s has come of age and rules himself", person(p[3], p[4])))
		elseif kind == "trait" and p[2] == my_key then
			add("influence", "info", fmt.f("cl.chr.trait", "%s: new trait, %s", person(p[3], p[4]), fmt.t("pol.trait." .. tostring(p[5]), tostring(p[5]))))
		elseif kind == "authority" and p[2] == my_key then
			local up = (tonumber(p[3]) or 0) > 0
			add("capital", up and "good" or "bad", fmt.f("cl.chr.authority", "Authority of the ruler %s: %s", (up and "+" or "") .. tostring(p[3]), fmt.t("cl.auth.why." .. tostring(p[4]), tostring(p[4]))))
		elseif kind == "mercenaries_left" then
			if p[2] == my_key then add("recruits", "bad", fmt.f("cl.chr.mercenaries_left", "Mercenaries go home unpaid, regiments: %s", tostring(p[3]))) end
		elseif kind == "died" and p[2] == my_key then
			add("cross", "bad", fmt.f("cl.chr.died_" .. tostring(p[5]), "%s is dead", person(p[3], p[4])))
		elseif kind == "came_of_age" and p[2] == my_key then
			add("recruits", "info", fmt.f("cl.chr.came_of_age", "A new man in politics: %s", person(p[3], p[4])))
		elseif kind == "dream" and p[2] == my_key then
			add("glory", "good", fmt.f("cl.chr.dream", "The old dream of the house %s has come true", house(p[3])))
		elseif kind == "demand" and p[2] == my_key then
			add("influence", "bad", fmt.f("cl.chr.demand", "The house %s demands: %s", house(p[3]), fmt.t("pol.demand." .. tostring(p[4]), tostring(p[4]))))
		elseif kind == "demand_met" and p[2] == my_key then
			add("influence", "good", fmt.f("cl.chr.demand_met", "The house %s is satisfied", house(p[3])))
		elseif kind == "demand_failed" and p[2] == my_key then
			add("influence", "bad", fmt.f("cl.chr.demand_failed", "The house %s was ignored: favour −15", house(p[3])))
		elseif kind == "plot" and p[2] == my_key then
			add("siege", "bad", fmt.f("cl.chr.plot", "The house %s is plotting! Seasons left: %s", house(p[3]), tostring(p[4])))
		elseif kind == "civil_strife" then
			if p[2] == my_key then
				add("siege", "bad", fmt.f("cl.chr.strife", "Civil strife! The house %s rises against the state", house(p[3])))
			else
				add("siege", "info", fmt.f("cl.chr.strife_other", "Civil strife: %s", cname(p[2])))
			end
		elseif kind == "ambition" then
			add("glory", p[2] == my_key and "good" or "info", fmt.f("cl.chr.ambition", "%s — ambition achieved: %s", cname(p[2]), fmt.t("pol.amb." .. tostring(p[3]), tostring(p[3]))))
		elseif kind == "marriage" then
			if p[2] == my_key or p[3] == my_key then add("alliance", "good", fmt.f("cl.chr.marriage", "Ruling houses are related: %s and %s", cname(p[2]), cname(p[3]))) end
		elseif kind == "rite" then
			add("piety", p[2] == my_key and "good" or "info", fmt.f("cl.chr.rite", "%s honours a god: %s", cname(p[2]), fmt.t("cl.god." .. tostring(p[3]), tostring(p[3]))))
		elseif kind == "rite_ended" and p[2] == my_key then
			add("piety", "info", fmt.f("cl.chr.rite_ended", "The rite is over: %s", fmt.t("cl.god." .. tostring(p[3]), tostring(p[3]))))
		elseif kind == "unrest" then
			if mine_prov(p[2]) then add("siege", "bad", fmt.f("cl.chr.unrest", "Unrest in %s: an uprising is near", pname(p[2]))) end
		elseif kind == "uprising" then
			add("siege", p[3] == my_key and "bad" or (p[4] == my_key and "good" or "info"),
				fmt.f("cl.chr.uprising", "Uprising! %s leaves %s and joins %s", pname(p[2]), cname(p[3]), cname(p[4])))
		elseif kind == "uprising_crushed" then
			add("siege", p[3] == my_key and "bad" or "info", fmt.f("cl.chr.uprising_crushed", "Uprising put down: %s lies in ruins", pname(p[2])))
		elseif kind == "recruit_done" and mine_prov(p[2]) then
			raised[#raised + 1] = { icon = fmt.unit_suffix(p[3] .. ":" .. (p[4] or "")), at = place(), what = fmt.unit((p[3] or "") .. ":" .. (p[4] or "")), where = pname(p[2]) }
		elseif kind == "recruit_failed" and mine_prov(p[2]) then
			add("cross", "bad", fmt.f("cl.chr.recruit_failed", "%s: recruitment failed", pname(p[2])))
		elseif kind == "hunger" and army_country[tonumber(p[2])] == me then
			add("famine", "bad", fmt.f("cl.chr.hunger", "Hunger in the army: %s men lost", string.gsub(p[4] or "", "-", "")))
		elseif kind == "military_losses" and p[2] == my_key then
			add("recruits", "bad", fmt.f("cl.chr.losses", "Our losses this season: %s men", tostring(p[3])))
		elseif kind == "draft_cancelled" then
			add("cross", "bad", fmt.f("cl.chr.draft_cancelled", "Order not carried out: %s", table.concat(p, " ", 2)))
		elseif kind == "event" then
			add("influence", "info", fmt.f("cl.chr.event", "Event: %s", tostring(p[2])))
		elseif kind == "finished" then
			add("glory", "info", fmt.f("cl.chr.finished", "The campaign is over: %s", fmt.reason(p[2])))
		end
	end
	-- everything that was finished takes two lines, however many cities there are
	for _, done in ipairs({ { built, "cl.chr.build_done", "%s: %s built", "cl.chr.built", "Built: %s" }, { raised, "cl.chr.recruit_done", "%s: %s recruited", "cl.chr.raised", "New regiments: %s" } }) do
		local list = done[1]
		if #list == 1 then
			lines[#lines + 1] = { scope = "us", icon = list[1].icon, tone = "good", at = list[1].at, text = fmt.f(done[2], done[3], list[1].where, list[1].what) }
		elseif #list > 1 then
			local parts = {}
			for i, x in ipairs(list) do parts[i] = x.what .. " (" .. x.where .. ")" end
			lines[#lines + 1] = { scope = "us", icon = list[1].icon, tone = "good", at = list[1].at, text = fmt.f(done[4], done[5], table.concat(parts, ", ")) }
		end
	end
	for _, p in ipairs(cv.provinces or {}) do
		if p.can_sally and not p.sally then lines[#lines + 1] = { scope = "us", icon = "siege", tone = "bad", at = p.id, text = fmt.f("cl.chr.can_sally", "%s is besieged: the garrison can make a sally", fmt.province(p)) } end
		if p.can_storm and not p.storm then lines[#lines + 1] = { scope = "us", icon = "siege", tone = "good", at = p.id, text = fmt.f("cl.chr.can_storm", "%s: ladders are ready, the city can be stormed", fmt.province(p)) } end
	end
	-- troubles first, then successes, then the rest; the same thing is not told twice
	local told = {}
	for _, tone in ipairs({ "bad", "good", "info" }) do
		for _, ln in ipairs(lines) do
			local list = news[ln.scope or "near"]
			if ln.tone == tone and not told[ln.text] then
				told[ln.text] = true
				list[#list + 1] = ln
			end
		end
	end
	return news
end

return M
