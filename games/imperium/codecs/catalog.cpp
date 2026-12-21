#include "codecs/catalog.hpp"

#include <fstream>
#include <set>
#include <sstream>

#include "content/json.hpp"
#include "content/manifest.hpp"
#include "foundation/string_id.hpp"

namespace sim::imperium {

using foundation::Error;
using foundation::ErrorCode;
using namespace sim::tactics;
using sim::content::Json;

namespace {

Error cat_error(const std::string& field, const std::string& key, const std::string& detail) {
    return foundation::make_error(ErrorCode::ValidationFailed, field, key, detail);
}

bool read_text(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

Result<Json> parse_file(const std::string& path) {
    std::string text;
    if (!read_text(path, text)) {
        return foundation::make_error(ErrorCode::NotFound, path, "file_not_found", path);
    }
    auto parsed = Json::parse(text);
    if (!parsed.ok()) return parsed.error();
    return parsed;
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

Result<Catalog> load_base_catalog(const std::string& base_dir) {
    auto manifest_doc = parse_file(base_dir + "/manifest.json");
    if (!manifest_doc.ok()) return manifest_doc.error();
    auto manifest = sim::content::parse_manifest(manifest_doc.value());
    if (!manifest.ok()) return manifest.error();
    if (manifest.value().kind != "base") {
        return cat_error("/kind", "not_a_base_package", manifest.value().kind);
    }
    for (const std::string& required : {"units.json", "schools.json"}) {
        bool listed = false;
        for (const std::string& f : manifest.value().files) listed = listed || (f == required);
        if (!listed) return cat_error("/files", "missing_declared_file", required);
    }

    auto units_doc = parse_file(base_dir + "/units.json");
    if (!units_doc.ok()) return units_doc.error();
    auto schools_doc = parse_file(base_dir + "/schools.json");
    if (!schools_doc.ok()) return schools_doc.error();

    Catalog catalog;
    std::set<std::string> keys;

    const Json& units = units_doc.value()["units"];
    if (!units.is_array() || units.size() == 0) return cat_error("/units", "expected_non_empty_array", "units");
    for (std::size_t i = 0; i < units.size(); ++i) {
        const Json& u = units[i];
        const std::string ptr = "/units/" + std::to_string(i);
        if (!u.is_object()) return cat_error(ptr, "expected_object", "unit");
        UnitDef d;
        d.key = u["id"].as_string();
        if (!foundation::is_valid_qualified_key(d.key)) return cat_error(ptr + "/id", "invalid_key", d.key);
        if (!keys.insert(d.key).second) return cat_error(ptr + "/id", "duplicate_key", d.key);
        d.name_key = u["name_key"].as_string();
        if (d.name_key.empty()) return cat_error(ptr + "/name_key", "missing_field", "name_key");
        d.type_id = static_cast<std::uint32_t>(catalog.units_.size());
        d.men = static_cast<std::int32_t>(u["men"].as_int(0));
        if (d.men <= 0) return cat_error(ptr + "/men", "non_positive", "men");
        d.cost_gold_milli = u["cost_gold"].as_int(-1) * 1000;
        d.upkeep_gold_milli = u["upkeep_gold"].as_int(-1) * 1000;
        d.grain_milli = u["grain"].as_int(-1) * 1000;
        if (d.cost_gold_milli < 0 || d.upkeep_gold_milli <= 0 || d.grain_milli <= 0) {
            return cat_error(ptr, "invalid_economy", "cost/upkeep/grain");
        }
        d.attack_milli = u["attack"].as_int(0) * 1000;
        d.defense_milli = u["defense"].as_int(0) * 1000;
        d.morale_milli = u["morale"].as_int(0) * 1000;
        if (d.attack_milli <= 0 || d.defense_milli <= 0 || d.morale_milli <= 0 || d.morale_milli > 100000) {
            return cat_error(ptr, "invalid_combat_stats", "attack/defense/morale");
        }
        const double speed = u["speed_mps"].as_number(0.0);
        if (speed <= 0.0 || speed > 20.0) return cat_error(ptr + "/speed_mps", "out_of_range", "");
        d.speed_mps_milli = static_cast<std::int64_t>(speed * 1000.0 + 0.5);
        // Movement step is 50 ms: mm per tick = speed_mps_milli * 50 / 1000.
        d.speed_mm_per_tick = (d.speed_mps_milli * 50) / 1000;
        if (d.speed_mm_per_tick <= 0) return cat_error(ptr + "/speed_mps", "too_slow", "");
        auto traits = parse_traits(u["traits"], ptr + "/traits");
        if (!traits.ok()) return traits.error();
        d.traits = traits.value();
        d.tactics_role = u["tactics_role"].as_string();
        if (u.contains("volley") && u["volley"].is_object()) {
            const Json& v = u["volley"];
            d.volley.enabled = true;
            d.volley.range_mm = v["range_m"].as_int(0) * 1000;
            d.volley.power_milli = v["power"].as_int(0) * 1000;
            d.volley.volleys = static_cast<std::int32_t>(v["volleys"].as_int(0));
            d.volley.interval_ticks = static_cast<std::int32_t>(v["interval_ticks"].as_int(100));
            if (d.volley.range_mm <= 0 || d.volley.power_milli <= 0 || d.volley.volleys <= 0 ||
                d.volley.interval_ticks <= 0) {
                return cat_error(ptr + "/volley", "invalid_volley", d.key);
            }
        }
        catalog.units_.push_back(std::move(d));
    }

    const Json& schools = schools_doc.value()["schools"];
    if (!schools.is_array() || schools.size() == 0) {
        return cat_error("/schools", "expected_non_empty_array", "schools");
    }
    std::set<std::string> school_keys;
    for (std::size_t i = 0; i < schools.size(); ++i) {
        const Json& s = schools[i];
        const std::string ptr = "/schools/" + std::to_string(i);
        SchoolDef d;
        d.key = s["id"].as_string();
        if (!foundation::is_valid_qualified_key(d.key)) return cat_error(ptr + "/id", "invalid_key", d.key);
        if (!school_keys.insert(d.key).second) return cat_error(ptr + "/id", "duplicate_key", d.key);
        d.name_key = s["name_key"].as_string();
        d.description_key = s["description_key"].as_string();
        d.sword_reserve_morale = s["sword_reserve_morale"].as_bool(false);
        d.hill_infantry_speed = s["hill_infantry_speed"].as_bool(false);
        d.phalanx_spearmen = s["phalanx_spearmen"].as_bool(false);
        d.first_charge_bonus = s["first_charge_bonus"].as_bool(false);
        d.mercenary_levy = s["mercenary_levy"].as_bool(false);
        catalog.schools_.push_back(std::move(d));
    }
    return catalog;
}

}  // namespace sim::imperium
