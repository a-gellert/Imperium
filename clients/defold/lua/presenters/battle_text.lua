-- presenters/battle_text.lua — formats session views for the HUD.
-- No rules live here: only labels and strings returned by the core.

local M = {}

local PHASES = {
	planning = "PLANNING",
	resolving = "RESOLVING",
	deployment = "DEPLOYMENT",
	fighting = "FIGHTING",
	report = "REPORT",
	finished = "FINISHED",
}

local WINNERS = {
	[0] = "Side A (Rome)",
	[1] = "Side B (Enemy)",
}

function M.phase(phase)
	return PHASES[phase] or tostring(phase)
end

function M.winner(winner)
	if winner == nil or winner < 0 then return "none (draw / undecided)" end
	return WINNERS[winner] or ("side " .. tostring(winner))
end

function M.plan_title(variant)
	if variant == "west_advance" then return "Plan A: west_advance" end
	if variant == "east_reserve" then return "Plan B: east_reserve" end
	return tostring(variant)
end

function M.plan_side(variant)
	if variant == "west_advance" then return "A" end
	if variant == "east_reserve" then return "B" end
	return "?"
end

-- Text of the primary action button for the current phase.
function M.primary_label(view, skipping)
	if view.phase == "planning" then return "Commit orders  [Enter]" end
	if view.phase == "resolving" then return "Resolving encounter..." end
	if view.phase == "deployment" then return "Start battle  [Enter]" end
	if view.phase == "fighting" then
		if skipping then return "Skipping view..." end
		return "Skip to result  [Enter]" end
	if view.phase == "report" then return "Accept report  [Enter]" end
	if view.phase == "finished" then return "New battle  [Enter]" end
	return "---"
end

function M.phase_hint(view)
	if view.phase == "planning" then
		return "Regiment 4: pick plan A or B, then commit."
	elseif view.phase == "resolving" then
		return "Encounter is being prepared..."
	elseif view.phase == "deployment" then
		return "Enemy plan is frozen. Confirm to fight."
	elseif view.phase == "fighting" then
		return "Space: skip / normal. Live at 20 ticks per s."
	elseif view.phase == "report" then
		return "Review the outcome and accept the report."
	elseif view.phase == "finished" then
		return "Season finished. Press R for a new battle."
	end
	return ""
end

return M
