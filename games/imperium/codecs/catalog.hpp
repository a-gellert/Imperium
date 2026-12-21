#pragma once
// Typed game content compiled from resolved packages (games/imperium/codecs): the base package
// plus any enabled mods, after extends and patches (architecture §9 step 7).
// Values mirror the GDD 0.2 §10 tables in fixed-point (milli-units).

#include <cstdint>
#include <string>
#include <vector>

#include "foundation/result.hpp"
#include "content/resolver.hpp"
#include "foundation/strong_id.hpp"
#include "tactics/battle.hpp"

namespace sim::imperium {

using foundation::Result;

struct UnitDef {
    std::string key;        // "base:spearmen"
    std::string package;    // package that registered the unit ("base@1.0.0")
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
    // AI recruiting hints (architecture §9.3): role, tags and weight in basis points (10000 = 1.00).
    std::string ai_role;
    std::vector<std::string> ai_tags;
    std::int32_t recruit_weight_bp = 10000;
    std::string visual;  // registered visual template key
};

// Units a school can recruit, in data order.
struct RosterDef {
    std::string key;
    std::vector<std::string> unit_keys;
};

struct SchoolDef {
    std::string key;
    std::string name_key;
    std::string description_key;
    std::string roster_key;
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
    const RosterDef* find_roster(const std::string& key) const;
    // Whether the school's roster lists the unit.
    bool can_recruit(const std::string& school_key, const std::string& unit_key) const;
    const std::vector<UnitDef>& units() const { return units_; }
    const std::vector<SchoolDef>& schools() const { return schools_; }
    const std::vector<RosterDef>& rosters() const { return rosters_; }
    // Packages the catalog was built from, in load order ("base@1.0.0", ...).
    const std::vector<std::string>& packages() const { return packages_; }

private:
    friend Result<Catalog> compile_catalog(const content::ResolvedContent& resolved,
                                           const std::vector<std::string>& packages);
    std::vector<UnitDef> units_;
    std::vector<SchoolDef> schools_;
    std::vector<RosterDef> rosters_;
    std::vector<std::string> packages_;
};

// Compiles unit, school and roster definitions. Validates every key, numeric range and reference;
// other definition types (events, ...) are left to their own consumers.
Result<Catalog> compile_catalog(const content::ResolvedContent& resolved, const std::vector<std::string>& packages);

// Reads the package directories (base first, then mods in profile order), resolves them and
// compiles the catalog. Never partially updates on failure.
Result<Catalog> load_catalog(const std::vector<std::string>& package_dirs);

// The base package alone.
Result<Catalog> load_base_catalog(const std::string& base_dir);

}  // namespace sim::imperium
