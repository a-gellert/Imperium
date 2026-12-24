-- screens/cards.lua — the army of the player in a row under the field: one card for every regiment with its
-- men, spirit, fatigue and missiles. A click picks it, with Shift it is added, two clicks bring the camera to it.

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")
local fmt = require("lua.ui.fmt")
local camera = require("lua.screens.camera")

local M = {}

M.H = 78
local W, H = 66, 64
local T = fmt.t

local function list_of(S) return S.plan and S.plan.regiments or S.orders and S.orders.regiments or nil end

function M.draw(S)
	kit.delete(S.cards)
	S.cards = nil
	if not S.strip then return end
	S.cards = kit.group(S.strip_root, 0, 0)
	local G = S.cards
	local list = list_of(S)
	if not list or #list == 0 then return end
	local room = S.strip_w - 16
	local k = math.min(1, room / (#list * (W + 6)))
	local step = (W + 6) * k
	local x0 = S.strip_w / 2 - step * (#list - 1) / 2
	local group_of = {}
	for n, set in pairs(S.groups or {}) do
		for token in pairs(set) do group_of[token] = n end
	end
	for i, r in ipairs(list) do
		local u = S.units[r.token]
		local token = r.token
		local gone = not u or u.routed
		local on = S.picked[token] == true
		local b = kit.button({ id = "card" .. i, parent = G, x = x0 + (i - 1) * step, y = M.H / 2 - 2, w = W, h = H, style = on and "active" or "dark", enabled = not gone,
			on_click = function()
				if S.on_card then S.on_card(token) end
			end })
		gui.set_scale(b.node, vmath.vector3(k, k, 1))
		local g = kit.group(G, x0 + (i - 1) * step, M.H / 2 - 2)
		gui.set_scale(g, vmath.vector3(k, k, 1))
		local kind = S.ctx.types[token] or "spearmen"
		local ink = on and theme.rgb(48, 28, 12) or theme.gold_soft
		kit.box({ parent = g, x = 3, y = 9, w = 34, h = 34, image = "troop_" .. kind, color = theme.with_alpha(ink, gone and 0.3 or 1) })
		if gone then
			local t = kit.text({ parent = g, x = 0, y = -18, w = 60, h = 14, pivot = gui.PIVOT_CENTER, scale = 0.72, color = theme.red_dark, text = T("cl.battle.fled", "fled") })
			kit.fit_text(t, 58, 0.72, 0.4)
		else
			kit.text({ parent = g, x = 0, y = -14, w = 50, h = 16, pivot = gui.PIVOT_CENTER, scale = 0.9, color = on and theme.rgb(40, 22, 8) or theme.cream, text = tostring(u.men or 0) })
			-- spirit at the left edge, strength left at the lower one
			local function gauge(x, y, w, h, frac, color)
				kit.box({ parent = g, x = x, y = y, w = w + 2, h = h + 2, image = "white", color = theme.rgb(16, 10, 6, 0.9) })
				local size = math.max(1, (h > w and h or w) * math.max(0, math.min(1, frac)))
				if h > w then kit.box({ parent = g, x = x, y = y - h / 2 + size / 2, w = w, h = size, image = "white", color = color })
				else kit.box({ parent = g, x = x - w / 2 + size / 2, y = y, w = size, h = h, image = "white", color = color }) end
			end
			gauge(-W / 2 + 7, 1, 4, H - 16, u.pct / 100, u.pct >= 50 and theme.rgb(134, 206, 96) or (u.pct >= 25 and theme.gold or theme.rgb(236, 90, 60)))
			if r.fatigue then gauge(3, -H / 2 + 7, 44, 2, 1 - r.fatigue / 100000, theme.rgb(120, 170, 214)) end
			if r.volleys and r.volleys > 0 then
				kit.text({ parent = g, x = W / 2 - 5, y = H / 2 - 11, w = 22, h = 12, pivot = gui.PIVOT_E, scale = 0.72, color = ink, text = tostring(r.volleys) })
			end
			if u.contact and not S.plan then kit.icon(g, W / 2 - 11, -14, 15, "battle") end
		end
		if group_of[token] then
			kit.box({ parent = g, x = -W / 2 + 17, y = H / 2 - 11, w = 15, h = 15, image = "circle", color = theme.rgb(20, 12, 6, 0.9) })
			kit.text({ parent = g, x = -W / 2 + 17, y = H / 2 - 11, w = 14, h = 12, pivot = gui.PIVOT_CENTER, scale = 0.72, color = theme.gold_soft, text = tostring(group_of[token]) })
		end
	end
end

-- What a click on a card does; `own` tells who can still be picked, `choose` takes the new set.
function M.click(S, token, shift, now, own, choose)
	local double = S.card_click and S.card_click.token == token and now - S.card_click.t < 0.38
	S.card_click = { token = token, t = now }
	local u = S.units[token]
	if double and u then
		choose(S, { [token] = true })
		return camera.go_to(S, u.x, u.y)
	end
	if not own(S, token) then return end
	local set = {}
	if shift then for t in pairs(S.picked) do set[t] = true end end
	if shift and set[token] then set[token] = nil else set[token] = true end
	choose(S, set)
end

return M
