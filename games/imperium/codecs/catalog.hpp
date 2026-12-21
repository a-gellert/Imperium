#pragma once
// Typed game content loaded from a validated base package (games/imperium/codecs).
// Values mirror the GDD 0.2 §10 tables in fixed-point (milli-units).

#include <cstdint>
#include <string>
#include <vector>

#include "foundation/result.hpp"
#include "foundation/strong_id.hpp"
#include "tactics/battle.hpp"

namespace sim::imperium {

using foundation::Result;

struct UnitDef {
    std::string key;        // "base:spearmen"
    std::string name_key;   // localisation key
    std::uint32_t type_id = 0;  // dense catalog index (never persisted)
    std::int32_t men = 0;
    std::int64_t cost_gold_milli = 0;
    std::int64_t upkeep_gold_milli = 0;
    std::int64_t grain_milli = 0;
    std::int64_t attack_milli = 0;
    std::int64_t defense_milli = 0;
    std::int64_t morale_milli = 0;
    std::int64_t speed_mps_milli = 0;
    std::int64_t speed_mm_per_tick = 0;  // speed_mps_milli * 50 / 1000
    std::uint32_t traits = 0;
    std::string tactics_role;            // "", "spearmen", "swordsmen", "slingers", "light_cavalry"
    tactics::VolleySpec volley;
};

struct SchoolDef {
    std::string key;
    std::string name_key;
    std::string description_key;
    bool sword_reserve_morale = false;
    bool hill_infantry_speed = false;
    bool phalanx_spearmen = false;
    bool first_charge_bonus = false;
    bool mercenary_levy = false;
};

// Immutable compiled catalog shared by sessions. Arrays are dense; keys map to definitions.
class Catalog {
public:
    const UnitDef* find_unit(const std::string& key) const;
    const SchoolDef* find_school(const std::string& key) const;
    const std::vector<UnitDef>& units() const { return units_; }
    const std::vector<SchoolDef>& schools() const { return schools_; }

private:
    friend Result<Catalog> load_base_catalog(const std::string& base_dir);
    std::vector<UnitDef> units_;
    std::vector<SchoolDef> schools_;
};

// Loads manifest.json, units.json and schools.json from a base package directory.
// Validates the manifest, every key and numeric range; never partially updates on failure.
Result<Catalog> load_base_catalog(const std::string& base_dir);

}  // namespace sim::imperium
