#pragma once
// Adapter between Imperium's strategic army data and TacticsCore (battle_rules).
// Converts a validated catalog + deployments into a BattleSpec and maps the
// BattleResult back to regiment losses. No tactics rules live here.

#include <cstdint>
#include <string>
#include <vector>

#include "codecs/catalog.hpp"
#include "tactics/battle.hpp"

namespace sim::imperium {

struct DeploymentEntry {
    std::uint64_t token = 0;          // opaque regiment token for TacticsCore
    std::string unit_key;             // catalog unit key, e.g. "base:spearmen"
    std::string school_key;           // catalog school key, e.g. "base:roman"
    sim::math::Vec2 pos;
    std::int32_t heading_mdeg = 0;
    sim::tactics::Formation formation = sim::tactics::Formation::Line;
    sim::tactics::OrderSpec order;
};

struct SideSetup {
    sim::tactics::Side side = sim::tactics::Side::A;
    std::vector<DeploymentEntry> regiments;
};

// Builds a BattleSpec from the catalog; school features add tactics traits
// (Roman swordsmen reserve +8 morale; Samnite infantry hill speed).
foundation::Result<sim::tactics::BattleSpec> build_battle_spec(const Catalog& catalog,
                                                               const sim::tactics::FieldSpec& field,
                                                               std::int32_t max_ticks, std::int32_t defender_side,
                                                               std::uint64_t seed, const SideSetup& a,
                                                               const SideSetup& b);

struct RegimentLoss {
    std::uint64_t token = 0;
    std::string unit_key;
    std::int32_t dead = 0;
    std::int32_t remaining = 0;
    sim::tactics::UnitOutcome status = sim::tactics::UnitOutcome::Active;
};

// Joins the tactical outcomes with the strategic unit keys (tokens stay opaque to TacticsCore).
std::vector<RegimentLoss> summarize_losses(const SideSetup& a, const SideSetup& b,
                                           const sim::tactics::BattleResult& result);

}  // namespace sim::imperium
