-- screens/laws.lua — the "Laws" tab of the realm window: laws in force, what each option brings and
-- how the houses would vote on it, and the bill before the council with ways to win a house over.
-- The vote itself is counted by the core (campaign_laws.cpp); this file shows its forecast.

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")
local fmt = require("lua.ui.fmt")
local politics = require("lua.screens.politics")

local M = {}
local T, F = fmt.t, fmt.f
local api, ui

function M.init(campaign_api, realm_ui) api, ui = campaign_api, realm_ui end

local GOOD, BAD = theme.good, theme.red_dark
local DARK = theme.rgb(48, 28, 12) -- text on a golden button

local function find(list, key)
	for _, it in ipairs(list or {}) do
		if it.key == key then return it end
	end
	return nil
end

local function option_name(law, option)
	if not option then return "?" end
	if option.key == "custom" then return T("pol.law.custom", "Old custom") end
	return T("pol.law." .. law.key .. "." .. option.key, option.key)
end
M.option_name = option_name

-- The name of a law option by keys, for the chronicle.
function M.title(law, option)
	return T("pol.law." .. tostring(law), tostring(law)) .. ": " .. option_name({ key = tostring(law) }, { key = tostring(option) })
end

local function interests(list)
	local out = {}
	for _, k in ipairs(list or {}) do out[#out + 1] = T("pol.interest." .. k, k) end
	return table.concat(out, ", ")
end

-- A constitution works through the government it installs.
local function option_effects(pol, law, option)
	if not law.constitution then
		return next(option.effects or {}) and ui.effects_text(option.effects) or T("cl.law.plain", "No gain and no loss")
	end
	local gov = find(pol.governments, option.key) or {}
	local out = { ui.effects_text(gov.effects) }
	out[#out + 1] = (gov.term or 0) > 0 and F("cl.law.term", "elections every %d seasons", gov.term) or T("cl.pol.for_life", "rules for life")
	if (gov.people_voice or 0) > 0 then out[#out + 1] = F("cl.law.people_voice", "the assembly has %d votes", gov.people_voice) end
	if (gov.ruler_voice or 100) > 100 then out[#out + 1] = T("cl.law.ruler_voice", "the ruling house weighs more") end
	return table.concat(out, ", ")
end

local function vote_bar(parent, x, y, w, vote)
	local all = math.max(1, vote.yes + vote.no)
	local yes = w * vote.yes / all
	if vote.no > 0 then kit.box({ parent = parent, x = x + yes + (w - yes) / 2, y = y, w = w - yes, h = 12, image = "white", color = theme.red }) end
	if vote.yes > 0 then kit.box({ parent = parent, x = x + yes / 2, y = y, w = yes, h = 12, image = "white", color = theme.green }) end
end

local function draw_bill(S, cv, me, pol, win)
	local bill = me.bill
	local law = bill and bill.law ~= "" and find(pol.laws, bill.law)
	if not law then
		ui.heading(win, -526, -96, 1052, T("cl.law.no_bill_title", "Before the council"))
		ui.text(win, -526, -114, 1052, T("cl.law.no_bill", "No bill. Propose one: the houses vote at the end of the next season, and until then you can win them over. A house votes by its interest and by its favour towards you."),
			{ color = theme.ink_soft, wrap = true, h = 44 })
		return
	end
	local vote = bill.vote
	local left = math.max(0, (bill.vote_season or 0) - cv.season)
	ui.heading(win, -526, -96, 1052, F("cl.law.bill", "Before the council: %s", M.title(law.key, law.options[bill.option + 1].key)))
	ui.text(win, -526, -118, 360, left > 0 and T("cl.law.vote_next", "The vote is at the end of the next season") or T("cl.law.vote_now", "The vote is at the end of this season"), { color = theme.ink_soft })
	vote_bar(win, -150, -118, 400, vote)
	ui.text(win, 264, -118, 262, F(vote.passes and "cl.law.will_pass" or "cl.law.will_fail", vote.passes and "For %d, against %d: it will pass" or "For %d, against %d: it will fail", vote.yes, vote.no),
		{ color = vote.passes and GOOD or BAD, scale = 1.02 })
	local people = (find(pol.governments, me.government) or {}).people_voice or 0
	local n = #me.houses + (people > 0 and 1 or 0)
	local w = 1052 / n
	local function verdict(cx, y, score)
		ui.text(win, cx, y, w - 16, score > 0 and F("cl.law.for", "for (%+d)", score) or (score < 0 and F("cl.law.against", "against (%+d)", score) or T("cl.law.abstains", "abstains")),
			{ pivot = gui.PIVOT_CENTER, color = score > 0 and GOOD or (score < 0 and BAD or theme.ink_soft) })
	end
	for i, h in ipairs(me.houses) do
		local cx = -526 + (i - 0.5) * w
		ui.card(win, cx, -198, w - 8, 128)
		ui.text(win, cx, -148, w - 20, F("cl.law.house", "%s · %d votes", politics.house_name(S, cv, me, i - 1), h.influence), { pivot = gui.PIVOT_CENTER })
		verdict(cx, -168, vote.scores[i] or 0)
		local done = bill.persuaded and bill.persuaded[i] or 0
		if done ~= 0 then
			ui.text(win, cx, -214, w - 20, done == 1 and T("cl.law.gifted", "Took the gift") or T("cl.law.pressed", "Yielded to pressure"), { pivot = gui.PIVOT_CENTER, color = theme.ink_soft })
		else
			local function means(y, key, caption, icon)
				local payload = { house = tostring(i - 1), means = key }
				local ok = api.preview_ok(S, "persuade", payload)
				ui.button(win, cx, y, w - 28, 28, caption, "normal", ok and api.planning(S), function()
					if api.campaign.command(S, "persuade", payload) then ui.open(S, "laws", true) end
				end, icon)
			end
			means(-200, "gift", F("cl.law.gift", "Gift: %d gold", math.floor((h.gift_milli or 0) / 1000)), "gold")
			means(-234, "pressure", F("cl.law.pressure", "Pressure: %d", pol.pressure_influence or 3), "influence")
		end
	end
	if people > 0 then
		local cx = -526 + (n - 0.5) * w
		ui.card(win, cx, -198, w - 8, 128)
		ui.text(win, cx, -148, w - 20, F("cl.law.house", "%s · %d votes", T("cl.law.people", "Assembly"), people), { pivot = gui.PIVOT_CENTER })
		verdict(cx, -168, vote.people or 0)
		ui.text(win, cx - w / 2 + 14, -186, w - 28, T("cl.law.people_hint", "Citizens judge by loyalty and by what the law gives them"), { color = theme.ink_soft, scale = 0.8, wrap = true, h = 60 })
	end
end

function M.draw(S, cv, realm, me, win)
	local pol = api.scenario_info(S, cv).politics
	if not pol or not pol.laws or #(me.laws or {}) == 0 then return end
	local sel = find(pol.laws, S.law_sel) and S.law_sel or (me.bill and me.bill.law ~= "" and me.bill.law) or pol.laws[1].key
	-- laws in force
	ui.heading(win, -526, 206, 280, T("cl.law.in_force", "Laws in force"))
	for i, law in ipairs(pol.laws) do
		local state = find(me.laws, law.key)
		local b = kit.button({ parent = win, x = -386, y = 172 - (i - 1) * 36, w = 280, h = 33, text = "", group = "modal", style = law.key == sel and "active" or "normal", on_click = function()
			S.law_sel = law.key
			ui.open(S, "laws", true)
		end })
		ui.text(b.node, -128, 0, 118, T("pol.law." .. law.key, law.key), { scale = 0.95, color = law.key == sel and DARK or theme.ink })
		ui.text(b.node, 130, 0, 138, option_name(law, law.options[state.option + 1]), { scale = 0.86, pivot = gui.PIVOT_E, color = law.key == sel and DARK or theme.ink_soft })
	end
	-- the chosen law
	local law, state = find(pol.laws, sel), find(me.laws, sel)
	local x, w = -230, 756
	local wait = math.max(0, (state.ready or 0) - cv.season)
	ui.heading(win, x, 206, w, T("pol.law." .. sel, sel) .. (wait > 0 and " · " .. F("cl.law.wait", "a new vote in %d season(s)", wait) or ""))
	local step = math.min(66, 256 / #law.options)
	for i, option in ipairs(law.options) do
		local y = 190 - (i - 0.5) * step
		local now = state.option == i - 1
		ui.card(win, x + w / 2, y, w, step - 5, now and theme.rgb(150, 176, 104, 0.28) or nil)
		ui.text(win, x + 14, y + 10, 180, option_name(law, option), { scale = 1.02 })
		ui.text(win, x + 200, y + 10, 370, option_effects(pol, law, option), { color = theme.ink_soft, scale = 0.9 })
		local likes, dislikes = interests(option.likes), interests(option.dislikes)
		if likes ~= "" then ui.text(win, x + 14, y - 11, 180, F("cl.law.likes", "For it: %s", likes), { color = GOOD, scale = 0.82 }) end
		if dislikes ~= "" then ui.text(win, x + 200, y - 11, 170, F("cl.law.dislikes", "Against it: %s", dislikes), { color = BAD, scale = 0.82 }) end
		if now then
			ui.text(win, x + w - 16, y, 160, T("cl.law.now", "In force"), { pivot = gui.PIVOT_E })
		else
			local payload = { law = sel, option = tostring(i - 1) }
			local vote = state.options and state.options[i]
			local ok, err = api.preview_ok(S, "propose_law", payload)
			if vote then
				ui.text(win, x + 380, y - 11, 196, F("cl.law.forecast", "Today: for %d, against %d", vote.yes, vote.no), { scale = 0.82, color = vote.passes and GOOD or BAD })
			end
			ui.button(win, x + w - 88, y, 160, math.min(34, step - 12), ok and F("cl.law.propose", "Propose: %d", law.influence or 4) or fmt.error_text(err), "primary", ok and api.planning(S), function()
				if api.campaign.command(S, "propose_law", payload, T("cl.law.proposed", "The bill is before the council")) then ui.open(S, "laws", true) end
			end, ok and "influence" or nil)
		end
	end
	draw_bill(S, cv, me, pol, win)
end

return M
