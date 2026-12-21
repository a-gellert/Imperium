-- presenters/status.lua — turns gateway/store state into display lines.
-- No simulation rules live here: only formatting and localisation keys.

local M = {}

function M.lines(gateway)
	local s = gateway.state()
	local lines = {}
	if s.available then
		lines[#lines + 1] = "Нативное ядро sim_ext обнаружено."
		lines[#lines + 1] = "Сессия: " .. tostring(s.handle ~= nil and "открыта" or "не открыта")
	else
		lines[#lines + 1] = "Нативное ядро sim_ext в этой сборке не подключено."
		lines[#lines + 1] = "Ядро C++ собирается отдельно (CMake, цель sim_ext)."
	end
	lines[#lines + 1] = ""
	lines[#lines + 1] = "Реализовано в ядре (этап 1-2 архитектуры):"
	lines[#lines + 1] = "  • TacticsCore: автономный бой, 50 мс шаг, мораль, бегство, резерв"
	lines[#lines + 1] = "  • Контрольная постановка «Два брода» (GDD §18)"
	lines[#lines + 1] = "  • StrategyCore: заявки на марш, встречи, Ledger"
	lines[#lines + 1] = "  • Модификаторы, графы, JSON-пакеты, контейнер сохранений"
	lines[#lines + 1] = ""
	lines[#lines + 1] = "Проверка боя без Defold:"
	lines[#lines + 1] = "  out/dev/battle_lab --case two_fords --plan east_reserve"
	lines[#lines + 1] = "  out/dev/battle_lab --case two_fords --plan west_advance"
	return lines
end

return M
