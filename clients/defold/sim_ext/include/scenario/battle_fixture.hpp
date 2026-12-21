#pragma once
// Loads a self-contained battle scenario (the same JSON format as battle_lab fixtures)
// for the game session. The scenario carries pre-tactics unit definitions so it can
// be previewed without the full campaign layer (GDD §18 control setup).

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "content/json.hpp"
#include "foundation/result.hpp"
#include "tactics/battle.hpp"

namespace sim::imperium {

struct LoadedBattle {
    std::string name;
    tactics::BattleSpec spec;                          // regiments only; seed applied per battle
    std::map<std::string, tactics::BattlePlan> plans_a;  // variant -> side A plan
    std::map<std::string, tactics::BattlePlan> plans_b;  // variant -> side B plan
    std::map<std::string, std::string> descriptions;
    std::vector<std::string> variants;                 // declaration order
    std::map<std::uint64_t, std::string> type_of_token;
};

foundation::Result<LoadedBattle> load_battle_fixture(const std::string& json_text, std::uint64_t seed);

}  // namespace sim::imperium
