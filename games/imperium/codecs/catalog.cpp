#include "codecs/catalog.hpp"

#include "codecs/package_source.hpp"
#include "content/json.hpp"

namespace sim::imperium {

using foundation::Error;
using foundation::ErrorCode;
using namespace sim::tactics;
using sim::content::Json;

namespace {

Error cat_error(const std::string& field, const std::string& key, const std::string& detail) {
    return foundation::make_error(ErrorCode::ValidationFailed, field, key, detail);
}

Result<std::uint32_t> parse_traits(const Json& arr, const std::string& field) {
    std::uint32_t bits = 0;
    if (arr.is_null()) return bits;
    if (!arr.is_array()) return cat_error(field, "expected_array", "traits");
    for (std::size_t i = 0; i < arr.size(); ++i) {
        const std::string t = arr[i].as_string();
        if (t == "spearmen") bits |= kTraitSpearmen;
        else if (t == "cavalry") bits |= kTraitCavalry;
        else if (t == "ranged") bits |= kTraitRanged;
        else if (t == "shock_cavalry") { /* reserved: not modelled by TacticsCore v1 */ }
        else return cat_error(field + "/" + std::to_string(i), "unknown_trait", t);
    }
    return bits;
}

}  // namespace

const UnitDef* Catalog::find_unit(const std::string& key) const {
    for (const UnitDef& u : units_) {
        if (u.key == key) return &u;
    }
    return nullptr;
}

const SchoolDef* Catalog::find_school(const std::string& key) const {
    for (const SchoolDef& s : schools_) {
        if (s.key == key) return &s;
    }
    return nullptr;
}

const RosterDef* Catalog::find_roster(const std::string& key) const {
    for (const RosterDef& r : rosters_) {
        if (r.key == key) return &r;
    }
    return nullptr;
}

bool Catalog::can_recruit(const std::string& school_key, const std::string& unit_key) const {
    const SchoolDef* school = find_school(school_key);
    const RosterDef* roster = school ? find_roster(school->roster_key) : nullptr;
    if (!roster) return false;
    for (const std::string& u : roster->unit_keys) {
        if (u == unit_key) return true;
    }
    return false;
}

namespace {

// A whole number field; `def` when the field is absent.
bool read_int(const Json& obj, const char* name, std::int64_t def, std::int64_t& out) {
    const Json* v = obj.find(name);
    if (v == nullptr) {
        out = def;
        return true;
    }
    if (!v->is_int()) return false;
    out = v->as_int();
    return true;
}

Result<UnitDef> compile_unit(const content::ResolvedDefinition& rd, std::uint32_t type_id) {
    const Json& u = rd.data;
    const std::string ptr = rd.id;
    UnitDef d;
    d.key = rd.id;
    d.package = rd.package;
    d.type_id = type_id;
    d.name_key = u["name_key"].as_string();
    if (d.name_key.empty()) return cat_error(ptr + "/name_key", "missing_field", "name_key");
    const Json& st = u["stats"];
    if (!st.is_object()) return cat_error(ptr + "/stats", "expected_object", "stats");
    std::int64_t men = 0, cost = -1, upkeep = -1, grain = -1, attack = 0, defense = 0, morale = 0;
    if (!read_int(st, "men", 0, men) || !read_int(st, "cost_gold", -1, cost) || !read_int(st, "upkeep_gold", -1, upkeep) ||
        !read_int(st, "grain", -1, grain) || !read_int(st, "attack", 0, attack) || !read_int(st, "defense", 0, defense) ||
        !read_int(st, "morale", 0, morale)) {
        return cat_error(ptr + "/stats", "expected_integer", "men, cost_gold, upkeep_gold, grain, attack, defense, morale");
    }
    if (men <= 0 || men > 10000) return cat_error(ptr + "/stats/men", "out_of_range", std::to_string(men));
    d.men = static_cast<std::int32_t>(men);
    if (cost < 0 || cost > 100000 || upkeep <= 0 || upkeep > 10000 || grain <= 0 || grain > 1000) {
        return cat_error(ptr + "/stats", "invalid_economy", "cost/upkeep/grain");
    }
    d.cost_gold_milli = cost * 1000;
    d.upkeep_gold_milli = upkeep * 1000;
    d.grain_milli = grain * 1000;
    if (attack <= 0 || attack > 1000 || defense <= 0 || defense > 1000 || morale <= 0 || morale > 100) {
        return cat_error(ptr + "/stats", "invalid_combat_stats", "attack/defense 1..1000, morale 1..100");
    }
    d.attack_milli = attack * 1000;
    d.defense_milli = defense * 1000;
    d.morale_milli = morale * 1000;
    const double speed = st["speed_mps"].as_number(0.0);
    if (!st["speed_mps"].is_number() || speed <= 0.0 || speed > 20.0) {
        return cat_error(ptr + "/stats/speed_mps", "out_of_range", "");
    }
    d.speed_mps_milli = static_cast<std::int64_t>(speed * 1000.0 + 0.5);
    // Movement step is 50 ms: mm per tick = speed_mps_milli * 50 / 1000.
    d.speed_mm_per_tick = (d.speed_mps_milli * 50) / 1000;
    if (d.speed_mm_per_tick <= 0) return cat_error(ptr + "/stats/speed_mps", "too_slow", "");
    auto traits = parse_traits(u["traits"], ptr + "/traits");
    if (!traits.ok()) return traits.error();
    d.traits = traits.value();
    d.tactics_role = u["tactics_role"].as_string();
    static const char* const kRoles[] = {"", "spearmen", "swordsmen", "slingers", "light_cavalry"};
    bool role_known = false;
    for (const char* r : kRoles) role_known = role_known || d.tactics_role == r;
    if (!role_known) return cat_error(ptr + "/tactics_role", "unknown_tactics_role", d.tactics_role);
    if (u.contains("volley")) {
        const Json& v = u["volley"];
        if (!v.is_object()) return cat_error(ptr + "/volley", "expected_object", "volley");
        std::int64_t range = 0, power = 0, volleys = 0, interval = 0;
        if (!read_int(v, "range_m", 0, range) || !read_int(v, "power", 0, power) || !read_int(v, "volleys", 0, volleys) ||
            !read_int(v, "interval_ticks", 100, interval) || range <= 0 || range > 1000 || power <= 0 || power > 1000 ||
            volleys <= 0 || volleys > 1000 || interval <= 0 || interval > 10000) {
            return cat_error(ptr + "/volley", "invalid_volley", d.key);
        }
        d.volley.enabled = true;
        d.volley.range_mm = range * 1000;
        d.volley.power_milli = power * 1000;
        d.volley.volleys = static_cast<std::int32_t>(volleys);
        d.volley.interval_ticks = static_cast<std::int32_t>(interval);
    }
    const Json& ai = u["ai"];
    if (!ai.is_null()) {
        if (!ai.is_object()) return cat_error(ptr + "/ai", "expected_object", "ai");
        d.ai_role = ai["role"].as_string();
        const Json& tags = ai["tags"];
        if (!tags.is_null() && !tags.is_array()) return cat_error(ptr + "/ai/tags", "expected_array", "tags");
        for (std::size_t i = 0; i < tags.size(); ++i) {
            if (!tags[i].is_string()) return cat_error(ptr + "/ai/tags", "expected_string", std::to_string(i));
            d.ai_tags.push_back(tags[i].as_string());
        }
        std::int64_t weight = 10000;
        if (!read_int(ai, "recruit_weight_bp", 10000, weight) || weight < 0 || weight > 100000) {
            return cat_error(ptr + "/ai/recruit_weight_bp", "out_of_range", "0..100000");
        }
        d.recruit_weight_bp = static_cast<std::int32_t>(weight);
    }
    d.visual = u["visual"].as_string();
    return d;
}

}  // namespace

Result<Catalog> compile_catalog(const content::ResolvedContent& resolved, const std::vector<std::string>& packages) {
    Catalog catalog;
    catalog.packages_ = packages;
    // Definitions come in registration order (packages in load order, files in manifest order),
    // so the dense type ids are stable for one profile.
    for (const content::ResolvedDefinition& rd : resolved.definitions()) {
        if (rd.type != "unit") continue;
        auto unit = compile_unit(rd, static_cast<std::uint32_t>(catalog.units_.size()));
        if (!unit.ok()) return unit.error();
        catalog.units_.push_back(std::move(unit.value()));
    }
    for (const content::ResolvedDefinition& rd : resolved.definitions()) {
        if (rd.type != "roster") continue;
        RosterDef r;
        r.key = rd.id;
        const Json& ids = rd.data["unit_ids"];
        if (!ids.is_array()) return cat_error(rd.id + "/unit_ids", "expected_array", "unit_ids");
        for (std::size_t i = 0; i < ids.size(); ++i) {
            const std::string key = ids[i].as_string();
            if (!catalog.find_unit(key)) return cat_error(rd.id + "/unit_ids", "unknown_unit", key);
            r.unit_keys.push_back(key);
        }
        catalog.rosters_.push_back(std::move(r));
    }
    for (const content::ResolvedDefinition& rd : resolved.definitions()) {
        if (rd.type != "school") continue;
        const Json& s = rd.data;
        SchoolDef d;
        d.key = rd.id;
        d.name_key = s["name_key"].as_string();
        d.description_key = s["description_key"].as_string();
        if (d.name_key.empty()) return cat_error(rd.id + "/name_key", "missing_field", "name_key");
        d.roster_key = s["roster"].as_string();
        if (!catalog.find_roster(d.roster_key)) return cat_error(rd.id + "/roster", "unknown_roster", d.roster_key);
        d.sword_reserve_morale = s["sword_reserve_morale"].as_bool(false);
        d.hill_infantry_speed = s["hill_infantry_speed"].as_bool(false);
        d.phalanx_spearmen = s["phalanx_spearmen"].as_bool(false);
        d.first_charge_bonus = s["first_charge_bonus"].as_bool(false);
        d.mercenary_levy = s["mercenary_levy"].as_bool(false);
        catalog.schools_.push_back(std::move(d));
    }
    if (catalog.units_.empty()) return cat_error("/units", "expected_non_empty", "no unit definitions");
    if (catalog.schools_.empty()) return cat_error("/schools", "expected_non_empty", "no school definitions");
    return catalog;
}

Result<Catalog> load_catalog(const std::vector<std::string>& package_dirs) {
    auto loaded = load_packages(package_dirs);
    if (!loaded.ok()) return loaded.error();
    if (loaded.value().ordered.empty() || loaded.value().ordered.front().kind != "base") {
        return cat_error("/packages", "missing_base_package", "the first package in load order must be a base package");
    }
    std::vector<std::string> keys;
    for (const content::Manifest& m : loaded.value().ordered) keys.push_back(m.key());
    return compile_catalog(loaded.value().resolved, keys);
}

Result<Catalog> load_base_catalog(const std::string& base_dir) { return load_catalog({base_dir}); }

}  // namespace sim::imperium
