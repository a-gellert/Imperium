-- campaigns.lua — what can be started from "New game", in the order of the arrows. `scenario` names the
-- rules (/data/<scenario>.json) and the map; `start` says how hard the beginning of a country is (1..3);
-- `player` means that only this country can be played. A campaign with `locked = true` can be looked at,
-- but not started. Texts: cl.camp.<key> (title), .when, .text; about a country: cl.pick.<country>.

return {
	{ key = "tutorial", scenario = "italy_slice", player = "rome", tutorial = true },
	{ key = "italy_slice", scenario = "italy_slice", start = { rome = 2, etruria = 2, tarentum = 1, samnium = 2, senones = 3, lucania = 3 } },
	{ key = "greece", scenario = "greece", start = { athens = 1, sparta = 2, thebes = 2, argos = 2, thessaly = 2, macedon = 2, epirus = 3 } },
	{ key = "italy", scenario = "italy", player = "rome" },
	{ key = "two_fords", scenario = "two_fords", battle = true },
}
