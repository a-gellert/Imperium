#include "battle_rules/adapter.hpp"

#include <set>

namespace sim::imperium {

using foundation::Error;
using foundation::ErrorCode;
using namespace sim::tactics;

namespace {
Error adapter_error(const std::string& field, const std::string& key, const std::string& detail) {
    return foundation::make_error(ErrorCode::ValidationFailed, field, key, detail);
}
}  // namespace

foundation::Result<BattleSpec> build_battle_spec(const Catalog& catalog, const FieldSpec& field,
                                                 std::int32_t max_ticks, std::int32_t defender_side, std::uint64_t seed,
                                                 const SideSetup& a, const SideSetup& b) {
    if (a.side != Side::A || b.side != Side::B) {
        return adapter_error("/plans", "wrong_setup_side", "side A setup and side B setup are required");
    }
    BattleSpec spec;
    spec.field = field;
    spec.max_ticks = max_ticks;
    spec.defender_side = defender_side;
    spec.seed = seed;
    spec.rules_version = kTacticsRulesVersion;

    std::set<std::uint64_t> tokens;
    const SideSetup* setups[2] = {&a, &b};
    for (int s = 0; s < 2; ++s) {
        const SideSetup& setup = *setups[s];
        for (std::size_t i = 0; i < setup.regiments.size(); ++i) {
            const DeploymentEntry& e = setup.regiments[i];
            const std::string ptr = std::string(s == 0 ? "/side_a/" : "/side_b/") + std::to_string(i);
            if (e.token == 0) return adapter_error(ptr + "/token", "zero_token", "");
            if (!tokens.insert(e.token).second) return adapter_error(ptr + "/token", "duplicate_token", std::to_string(e.token));
            const UnitDef* unit = catalog.find_unit(e.unit_key);
            if (!unit) return adapter_error(ptr + "/unit_key", "unknown_unit", e.unit_key);
            const SchoolDef* school = catalog.find_school(e.school_key);
            if (!school) return adapter_error(ptr + "/school_key", "unknown_school", e.school_key);
            if (!catalog.can_recruit(e.school_key, e.unit_key)) {
                return adapter_error(ptr + "/unit_key", "not_in_roster", e.unit_key + " for " + e.school_key);
            }

            RegimentSpec rs;
            rs.token = e.token;
            rs.side = setup.side;
            rs.men = unit->men;
            rs.attack_milli = unit->attack_milli;
            rs.defense_milli = unit->defense_milli;
            rs.start_morale_milli = unit->morale_milli;
            rs.speed_mm_per_tick = unit->speed_mm_per_tick;
            rs.traits = unit->traits;
            rs.volley = unit->volley;
            // School features become tactical traits for the matching unit roles.
            if (school->sword_reserve_morale && unit->tactics_role == "swordsmen") {
                rs.traits |= kTraitRomanReserveMorale;
            }
            if (school->hill_infantry_speed && (unit->tactics_role == "spearmen" || unit->tactics_role == "swordsmen")) {
                rs.traits |= kTraitSamniteHillSpeed;
            }
            spec.regiments.push_back(rs);
        }
    }
    return spec;
}

std::vector<RegimentLoss> summarize_losses(const SideSetup& a, const SideSetup& b, const BattleResult& result) {
    std::vector<RegimentLoss> out;
    out.reserve(result.outcomes.size());
    for (const RegimentOutcome& o : result.outcomes) {
        RegimentLoss loss;
        loss.token = o.token;
        loss.dead = o.dead;
        loss.remaining = o.remaining;
        loss.status = o.status;
        for (const SideSetup* setup : {&a, &b}) {
            for (const DeploymentEntry& e : setup->regiments) {
                if (e.token == o.token) loss.unit_key = e.unit_key;
            }
        }
        out.push_back(std::move(loss));
    }
    return out;
}

}  // namespace sim::imperium
