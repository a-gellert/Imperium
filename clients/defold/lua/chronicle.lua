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

local function indexes(cv)
	local by_country, by_province, army_country = {}, {}, {}
	for _, c in ipairs(cv.countries or {}) do by_country[c.key] = c end
	for _, p in ipairs(cv.provinces or {}) do by_province[p.key] = p end
	for _, a in ipairs(cv.armies or {}) do army_country[a.id] = a.country end
	return by_country, by_province, army_country
end

-- Returns { {icon=, text=, tone="good"|"bad"|"info"} ... } for the latest season.
function M.season_lines(cv)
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
	local lines = {}
	local function add(icon, tone, text) lines[#lines + 1] = { icon = icon, tone = tone, text = text } end
	local our_retreat = false -- the core logs the loser's retreat right before the battle line
	local retreat_to = nil
	for i = start, stop do
		local p = split(log[i])
		local kind = p[1]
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
		elseif kind == "capture" then
			local prov, who = p[2], p[3]
			local tone = who == my_key and "good" or (mine_prov(prov) and "bad" or "info")
			add("siege", tone, fmt.f("cl.chr.capture", "%s captured %s", cname(who), pname(prov)))
		elseif kind == "surrender" then
			local army = tonumber(p[2])
			local tone = army_country[army] == me and "bad" or "info"
			add("cross", tone, fmt.f("cl.chr.surrender", "An army surrendered (#%s)", tostring(p[2])))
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
			add("alliance", "info", fmt.f("cl.chr.call_to_arms", "%s joins the war for %s", cname(p[2]), cname(p[3])))
		elseif kind == "alliance" then
			add("alliance", "good", fmt.f("cl.chr.alliance", "Alliance with %s", cname(p[2])))
		elseif kind == "alliance_broken" then
			add("alliance", "bad", fmt.f("cl.chr.alliance_broken", "Alliance %s - %s broken", cname(p[2]), cname(p[3])))
		elseif kind == "trade_signed" then
			add("trade", "good", fmt.f("cl.chr.trade", "Trade with %s: %s gold/season", cname(p[2]), tostring(p[3])))
		elseif kind == "trade_cancelled_by_war" or kind == "trade_ended" then
			add("trade", "info", fmt.t("cl.chr.trade_ended", "A trade agreement ended"))
		elseif kind == "embassy" then
			add("embassy", "good", fmt.f("cl.chr.embassy", "Embassy received by %s", cname(p[2])))
		elseif kind == "claim" then
			add("claim", "info", fmt.f("cl.chr.claim", "Claim on %s", pname(p[2])))
		elseif kind == "battle" or kind == "retreat" then
			-- handled above
		elseif kind == "build_done" and mine_prov(p[2]) then
			add(p[3] or "farm", "good", fmt.f("cl.chr.build_done", "%s: %s built", pname(p[2]), fmt.building(p[3])))
		elseif kind == "recruit_done" and mine_prov(p[2]) then
			add(fmt.unit_suffix(p[3] .. ":" .. (p[4] or "")), "good",
				fmt.f("cl.chr.recruit_done", "%s: %s recruited", pname(p[2]), fmt.unit((p[3] or "") .. ":" .. (p[4] or ""))))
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
	return lines
end

return M
