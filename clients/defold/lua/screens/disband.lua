-- screens/disband.lua — regiments sent home: pick them in the list, see what it saves, confirm. The core
-- carries the order out when the turn ends; soldiers become recruits again, hired men simply leave.

local kit = require("lua.ui.kit")
local theme = require("lua.ui.theme")
local fmt = require("lua.ui.fmt")

local M = {}
local T, F = fmt.t, fmt.f
local api

function M.init(helpers) api = helpers end

-- Regiments already on their way home: { [regiment id] = true }.
local function leaving(cv)
	local out = {}
	for _, o in ipairs(cv.pending_orders or {}) do
		local id = string.match(o, "^disband:(%d+)$")
		if id then out[tonumber(id)] = true end
	end
	return out
end
M.leaving = leaving

function M.at_home(cv, a)
	local p = api.province(cv, a.province)
	return p ~= nil and p.owner == cv.player_country and p.controller == cv.player_country and not p.besieged
end

function M.open(S, army_id, quiet)
	local cv = api.cv_of(S)
	local a
	for _, x in ipairs(cv and cv.armies or {}) do
		if x.id == army_id and x.alive then a = x end
	end
	if not a or not api.planning(S) then return end
	if not quiet then S.disband = {} end
	local units, gone = api.scenario_info(S, cv).units or {}, leaving(cv)
	local ranks = {}
	for _, r in ipairs(a.regiments or {}) do if (r.men or 0) > 0 or gone[r.id] then ranks[#ranks + 1] = r end end
	local W, H = 760, 270 + 50 * math.max(2, math.ceil(#ranks / 2))
	local win = api.modal(S, W, H, T("cl.disband.title", "Send regiments home"), "recruits", quiet)
	S.window = "disband"
	kit.text({ parent = win, x = -W / 2 + 30, y = H / 2 - 82, w = W - 60, h = 40, wrap = true, color = theme.ink_soft,
		text = T("cl.disband.about", "Soldiers go back to their fields and can be called up again, mercenaries leave for good. The order is carried out at the end of the turn.") })
	local gold, grain, back, picked = 0, 0, 0, {}
	for i, r in ipairs(ranks) do
		local u = units[r.unit_key] or {}
		local on = S.disband[r.id] == true and not gone[r.id]
		if on then
			picked[#picked + 1] = r.id
			gold, grain = gold + (u.upkeep_gold_milli or 0), grain + (u.grain_milli or 0)
			if not u.mercenary then back = back + (r.men or 0) end
		end
		local ink = on and theme.button.active.text or theme.ink
		local col, row = (i - 1) % 2, math.floor((i - 1) / 2)
		local x, y = -W / 4 + 8 + col * (W / 2 - 16), H / 2 - 146 - row * 50
		local w = W / 2 - 40
		kit.button({ id = "disband" .. i, parent = win, x = x, y = y, w = w, h = 44, text = "", group = "modal", style = on and "active" or "normal", enabled = not gone[r.id],
			on_click = function()
				S.disband[r.id] = not S.disband[r.id] or nil
				M.open(S, army_id, true)
			end })
		kit.icon(win, x - w / 2 + 24, y, 26, fmt.unit_suffix(r.unit_key))
		local name = kit.text({ parent = win, x = x - w / 2 + 44, y = y + 8, w = 190, h = 18, text = fmt.unit(r.unit_key), color = ink })
		kit.fit_text(name, 190, 1, 0.6)
		local note = gone[r.id] and T("cl.disband.gone", "Going home") or F("cl.disband.pay", "%s gold, %s grain a turn", fmt.milli(u.upkeep_gold_milli or 0), fmt.milli(u.grain_milli or 0))
		kit.fit_text(kit.text({ parent = win, x = x - w / 2 + 44, y = y - 10, w = 190, h = 16, text = note, color = on and ink or theme.ink_soft, scale = 0.84 }), 190, 0.84, 0.6)
		kit.rank(win, x + w / 2 - 88, y, r.experience or 0, 0.62)
		if not gone[r.id] then kit.text({ parent = win, x = x + w / 2 - 14, y = y, w = 60, h = 16, color = ink, text = string.format("%d/%d", r.men or 0, r.max_men or 0), pivot = gui.PIVOT_E, scale = 0.9 }) end
	end
	local line = #picked == 0 and T("cl.disband.pick", "Mark those who go home.")
		or F("cl.disband.sum", "Saved every turn: %s gold and %s grain. Back among the recruits: %d.", fmt.milli(gold), fmt.milli(grain), back)
	kit.fit_text(kit.text({ parent = win, x = -W / 2 + 30, y = -H / 2 + 76, w = W - 60, h = 20, text = line, color = #picked > 0 and theme.good or theme.ink_soft }), W - 60, 1, 0.6)
	local function close() api.campaign.close_modals(S) end
	kit.button({ id = "disband_yes", parent = win, x = -150, y = -H / 2 + 36, w = 280, h = 44, group = "modal", scale = 1.1, style = "primary", enabled = #picked > 0,
		text = #picked > 0 and F("cl.disband.yes", "Send home: %d", #picked) or T("cl.btn.disband", "Disband"), on_click = function()
			close()
			local done = 0
			for _, id in ipairs(picked) do
				if not api.campaign.command(S, "disband", { regiment = tostring(id) }) then break end
				done = done + 1
			end
			if done == #picked then api.campaign.toast(S, F("cl.msg.disbanded", "Going home at the end of the turn: %d {regiment|regiments}", done)) end
		end })
	kit.button({ id = "close", parent = win, x = 150, y = -H / 2 + 36, w = 280, h = 44, group = "modal", scale = 1.1, style = "dark", text = T("cl.btn.close", "Close"), on_click = close })
	S.modal_escape = close
	if not quiet then print("SMOKE:DISBAND " .. tostring(#ranks)) end
end

return M
