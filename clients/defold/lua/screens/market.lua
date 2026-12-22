-- screens/market.lua — the "Market" tab of the realm window: prices of goods and where they are
-- heading, who holds a good, what it brings, and loans from the great houses.

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")
local fmt = require("lua.ui.fmt")
local politics = require("lua.screens.politics")

local M = {}
local T, F = fmt.t, fmt.f
local api, ui

function M.init(campaign_api, realm_ui) api, ui = campaign_api, realm_ui end

local GOOD, BAD = theme.good, theme.red_dark
local E, C = gui.PIVOT_E, gui.PIVOT_CENTER

local function goods_table(S, cv, realm, me, win)
	local x, w = -526, 690
	local set = realm.market or {}
	ui.heading(win, x, 206, w, T("cl.market.prices", "Prices of goods, % of the usual"))
	local heads = { { 262, "cl.market.now", "Now" }, { 338, "cl.market.next", "Heading" }, { 420, "cl.market.income", "Our gold" }, { 436, "cl.market.leader", "Largest share" } }
	for i, h in ipairs(heads) do
		ui.text(win, x + h[1], 184, 110, T(h[2], h[3]), { pivot = i == 4 and gui.PIVOT_W or E, color = theme.ink_faint, scale = 0.84 })
	end
	local work = {} -- people of ours at work on each good
	for _, p in ipairs(cv.provinces or {}) do
		if p.owner == me.id and p.controller == me.id and (p.goods or "") ~= "" then
			work[p.goods] = (work[p.goods] or 0) + p.population * (p.prosperity or 100) / 100
		end
	end
	local y = 158
	for i, m in ipairs(cv.market or {}) do
		if i % 2 == 1 then kit.box({ parent = win, x = x + w / 2, y = y, w = w, h = 34, image = "white", color = theme.card }) end
		local own = work[m.goods]
		kit.icon(win, x + 14, y, 20, own and "check" or "trade", own and theme.white or vmath.vector4(1, 1, 1, 0.35))
		ui.text(win, x + 32, y, 130, fmt.goods(m.goods), { color = own and theme.ink or theme.ink_soft, scale = 1.02 })
		if m.shock ~= 0 then
			ui.text(win, x + 128, y, 90, m.shock > 0 and T("cl.market.short", "shortage") or T("cl.market.glut", "glut"), { color = m.shock > 0 and BAD or GOOD, scale = 0.82 })
		end
		ui.text(win, x + 262, y, 60, m.price .. "%", { pivot = E, scale = 1.05, color = m.price >= 125 and GOOD or nil })
		ui.text(win, x + 338, y, 70, "→ " .. m.target .. "%", { pivot = E, color = m.target > m.price and GOOD or (m.target < m.price and BAD or theme.ink_soft), scale = 0.92 })
		local mono = m.monopoly and m.leader == me.id
		local gold = own and own * m.price_milli / 10000 / 1000 * (mono and (100 + (set.monopoly_pct or 0)) / 100 or 1)
		ui.text(win, x + 420, y, 70, gold and string.format("+%.1f", gold) or "–", { pivot = E, color = gold and GOOD or theme.ink_faint })
		local leader = api.country_by_id(cv, m.leader)
		if leader then
			ui.text(win, x + 436, y, 246, string.format("%s %d%%%s", fmt.country(leader), m.share, m.monopoly and " · " .. T("cl.market.monopoly", "monopoly") or ""),
				{ color = mono and GOOD or theme.ink_soft, scale = 0.92 })
		end
		y = y - 34
	end
	ui.text(win, x, -190, w, F("cl.market.hint", "Scarce goods are dear; war raises iron, horses and grain. Whoever holds %d%% of a good is paid %d%% more for it. A trade partner brings more, the more goods it has that you lack.",
		set.monopoly_share or 50, set.monopoly_pct or 50), { color = theme.ink_soft, scale = 0.86, wrap = true, h = 60 })
end

local function loans(S, cv, me, win)
	local pol = api.scenario_info(S, cv).politics
	local set = pol and pol.loans
	if not set or #(me.houses or {}) == 0 then return end
	local x, w = 186, 340
	ui.heading(win, x, 206, w, T("cl.loan.title", "Loans from the houses"))
	ui.text(win, x, 190, w, F("cl.loan.hint", "Repaid over %d seasons, %d%% on top. While you owe, the house grows stronger.", set.seasons or 8, set.interest or 25),
		{ color = theme.ink_soft, scale = 0.84, wrap = true, h = 36 })
	local step = math.min(94, 376 / #me.houses)
	for i, h in ipairs(me.houses) do
		local y = 150 - (i - 0.5) * step
		local payload = { house = tostring(i - 1) }
		ui.card(win, x + w / 2, y, w, step - 8)
		ui.text(win, x + 14, y + 24, 180, politics.house_name(S, cv, me, i - 1), { scale = 1.02 })
		local function act(cx, bw, caption, style, kind, sure)
			local ok = api.preview_ok(S, kind, payload)
			ui.button(win, x + cx, y - 18, bw, 32, caption, style, ok and api.planning(S), function()
				if sure and S.loan_armed ~= i then
					S.loan_armed = i
					api.campaign.toast(S, sure, true)
					return
				end
				S.loan_armed = nil
				if api.campaign.command(S, kind, payload) then ui.open(S, "market", true) end
			end)
		end
		if (h.loan_milli or 0) > 0 then
			ui.text(win, x + w - 14, y + 24, 170, F("cl.loan.debt", "Debt %s, %s a season", fmt.milli(h.loan_milli), fmt.milli(h.loan_payment_milli)), { pivot = E, color = BAD, scale = 0.86 })
			act(88, 152, T("cl.loan.repay", "Repay"), "normal", "repay_loan")
			act(252, 152, T("cl.loan.repudiate", "Refuse to pay"), "dark", "repudiate_loan",
				T("cl.loan.sure", "The house will hate you: favour −45, concord −12. Click again to refuse"))
		else
			local ok, err = api.preview_ok(S, "take_loan", payload)
			ui.text(win, x + w - 14, y + 24, 170, F("cl.loan.offer", "Would lend %s", fmt.milli(h.loan_offer_milli)), { pivot = E, color = theme.ink_soft, scale = 0.86 })
			if ok then act(w / 2, 200, T("cl.loan.take", "Borrow"), "normal", "take_loan")
			else ui.text(win, x + w / 2, y - 14, w - 24, fmt.error_text(err), { pivot = C, color = theme.ink_faint, scale = 0.9 }) end
		end
	end
end

function M.draw(S, cv, realm, me, win)
	goods_table(S, cv, realm, me, win)
	loans(S, cv, me, win)
end

return M
