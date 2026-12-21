#include "scenario/battle_fixture.hpp"

#include <set>

namespace sim::imperium {

using foundation::Error;
using foundation::ErrorCode;
using sim::content::Json;
using namespace sim::tactics;
using sim::math::Vec2;

namespace {

Error err(const std::string& field, const std::string& key, const std::string& detail = {}) {
    return foundation::make_error(ErrorCode::ValidationFailed, field, key, detail);
}

bool parse_side(const std::string& s, Side& side) {
    if (s == "A") { side = Side::A; return true; }
    if (s == "B") { side = Side::B; return true; }
    return false;
}

bool parse_formation(const std::string& s, Formation& f) {
    if (s == "line") f = Formation::Line;
    else if (s == "column") f = Formation::Column;
    else if (s == "phalanx") f = Formation::Phalanx;
    else return false;
    return true;
}

bool parse_traits(const Json& arr, std::uint32_t& out, std::string& bad) {
    out = 0;
    if (arr.is_null()) return true;
    if (!arr.is_array()) { bad = "traits must be an array"; return false; }
    for (std::size_t i = 0; i < arr.size(); ++i) {
        const std::string t = arr[i].as_string();
        if (t == "spearmen") out |= kTraitSpearmen;
        else if (t == "cavalry") out |= kTraitCavalry;
        else if (t == "ranged") out |= kTraitRanged;
        else if (t == "roman_reserve_morale") out |= kTraitRomanReserveMorale;
        else if (t == "samnite_hill_speed") out |= kTraitSamniteHillSpeed;
        else { bad = t; return false; }
    }
    return true;
}

foundation::Result<OrderSpec> parse_order(const Json& j) {
    OrderSpec o;
    if (!j.is_object()) return err("order", "expected_object");
    const std::string type = j["type"].as_string();
    if (type == "hold") o.type = OrderType::Hold;
    else if (type == "advance") o.type = OrderType::Advance;
    else if (type == "flank") o.type = OrderType::Flank;
    else if (type == "screen") o.type = OrderType::Screen;
    else if (type == "reserve") o.type = OrderType::Reserve;
    else return err("order.type", "unknown_order", type);

    o.delay_ticks = static_cast<std::int32_t>(j["delay_ticks"].as_int(0));
    if (j.contains("focus_token")) o.focus_token = static_cast<std::uint64_t>(j["focus_token"].as_int(0));
    if (j.contains("screen_token")) o.screen_token = static_cast<std::uint64_t>(j["screen_token"].as_int(0));
    if (j.contains("waypoints")) {
        const Json& wps = j["waypoints"];
        if (!wps.is_array()) return err("order.waypoints", "expected_array");
        for (std::size_t i = 0; i < wps.size(); ++i) {
            if (!wps[i].is_array() || wps[i].size() != 2) return err("order.waypoints", "expected_point");
            o.waypoints.push_back(Vec2{wps[i][0].as_int(), wps[i][1].as_int()});
        }
    }
    if (j.contains("reserve")) {
        const Json& r = j["reserve"];
        if (r.contains("line")) {
            const Json& line = r["line"];
            if (!line.is_array() || line.size() != 2 || !line[0].is_array() || !line[1].is_array() ||
                line[0].size() != 2 || line[1].size() != 2) {
                return err("order.reserve.line", "expected_segment");
            }
            o.reserve.has_line = true;
            o.reserve.line_a = Vec2{line[0][0].as_int(), line[0][1].as_int()};
            o.reserve.line_b = Vec2{line[1][0].as_int(), line[1][1].as_int()};
        }
        if (r.contains("timer_ticks")) {
            o.reserve.has_timer = true;
            o.reserve.timer_ticks = static_cast<std::int32_t>(r["timer_ticks"].as_int(0));
        }
        if (r.contains("sector_heading_mdeg")) {
            o.reserve.sector_heading_mdeg = static_cast<std::int32_t>(r["sector_heading_mdeg"].as_int(90000));
        }
    }
    return o;
}

struct RegimentSource {
    std::uint64_t token = 0;
    Side side = Side::A;
    Formation formation = Formation::Line;
    Vec2 pos;
    std::int32_t heading_mdeg = 0;
    Json base_order;
};

}  // namespace

foundation::Result<LoadedBattle> load_battle_fixture(const std::string& json_text, std::uint64_t seed) {
    auto parsed = Json::parse(json_text);
    if (!parsed.ok()) return parsed.error();
    const Json& fixture = parsed.value();
    if (!fixture.is_object() || !fixture["field"].is_object() || !fixture["unit_types"].is_object() ||
        !fixture["regiments"].is_array() || !fixture["plans"].is_object()) {
        return err("", "invalid_fixture", "missing field/unit_types/regiments/plans");
    }
    LoadedBattle out;
    out.name = fixture["name"].is_string() ? fixture["name"].as_string() : std::string("default");

    BattleSpec& spec = out.spec;
    const Json& field = fixture["field"];
    spec.field.width_mm = field["width_mm"].as_int(360000);
    spec.field.height_mm = field["height_mm"].as_int(240000);
    spec.field.deployment_depth_mm = field["deployment_depth_mm"].as_int(60000);
    spec.max_ticks = static_cast<std::int32_t>(field["max_ticks"].as_int(kMaxTicks));
    spec.defender_side = static_cast<std::int32_t>(field["defender_side"].as_int(-1));
    spec.seed = seed;
    spec.rules_version = kTacticsRulesVersion;
    if (field.contains("rivers")) {
        for (std::size_t i = 0; i < field["rivers"].size(); ++i) {
            const Json& rj = field["rivers"][i];
            RiverBarrier rb;
            rb.y_mm = rj["y_mm"].as_int(0);
            rb.half_thickness_mm = rj["half_thickness_mm"].as_int(500);
            for (std::size_t f = 0; f < rj["fords"].size(); ++f) {
                rb.fords.push_back(Ford{rj["fords"][f]["x_min_mm"].as_int(), rj["fords"][f]["x_max_mm"].as_int()});
            }
            spec.field.rivers.push_back(std::move(rb));
        }
    }

    const Json& types = fixture["unit_types"];
    const Json& regs = fixture["regiments"];
    std::vector<RegimentSource> sources;
    sources.reserve(regs.size());
    for (std::size_t i = 0; i < regs.size(); ++i) {
        const Json& rj = regs[i];
        RegimentSource src;
        src.token = static_cast<std::uint64_t>(rj["token"].as_int(0));
        if (!parse_side(rj["side"].as_string(), src.side)) return err("regiments.side", "invalid_side");
        const std::string type_key = rj["type"].as_string();
        if (!types.contains(type_key)) return err("regiments.type", "unknown_unit_type", type_key);
        const Json& tj = types[type_key];

        RegimentSpec rs;
        rs.token = src.token;
        rs.side = src.side;
        rs.men = static_cast<std::int32_t>(tj["men"].as_int(0));
        rs.attack_milli = tj["attack_milli"].as_int(0);
        rs.defense_milli = tj["defense_milli"].as_int(0);
        rs.start_morale_milli = tj["start_morale_milli"].as_int(0);
        rs.speed_mm_per_tick = tj["speed_mm_per_tick"].as_int(0);
        std::string bad;
        if (!parse_traits(tj["traits"], rs.traits, bad)) return err("unit_types." + type_key + ".traits", "unknown_trait", bad);
        if (tj.contains("volley") && tj["volley"].is_object()) {
            const Json& vj = tj["volley"];
            rs.volley.enabled = vj["enabled"].as_bool(false);
            rs.volley.range_mm = vj["range_mm"].as_int(0);
            rs.volley.power_milli = vj["power_milli"].as_int(0);
            rs.volley.volleys = static_cast<std::int32_t>(vj["volleys"].as_int(0));
            rs.volley.interval_ticks = static_cast<std::int32_t>(vj["interval_ticks"].as_int(100));
        }
        spec.regiments.push_back(rs);
        out.type_of_token[src.token] = type_key;

        const Json& pos = rj["pos"];
        if (!pos.is_array() || pos.size() != 2) return err("regiments.pos", "expected_point");
        src.pos = Vec2{pos[0].as_int(), pos[1].as_int()};
        src.heading_mdeg = static_cast<std::int32_t>(rj["heading_mdeg"].as_int(0));
        const std::string formation = rj.contains("formation") ? rj["formation"].as_string() : std::string("line");
        if (!parse_formation(formation, src.formation)) return err("regiments.formation", "unknown_formation", formation);
        src.base_order = rj["order"];
        sources.push_back(std::move(src));
    }

    // Each plan variant may override orders of individual tokens.
    const Json& plans_json = fixture["plans"];
    for (const auto& kv : plans_json.members()) {
        const std::string& variant = kv.first;
        const Json& pj = kv.second;
        out.variants.push_back(variant);
        out.descriptions[variant] = pj["description"].as_string();
        const Json& overrides = pj["overrides"];
        BattlePlan pa;
        BattlePlan pb;
        pa.side = Side::A;
        pb.side = Side::B;
        for (const RegimentSource& src : sources) {
            RegimentPlan rp;
            rp.token = src.token;
            rp.pos = src.pos;
            rp.heading_mdeg = src.heading_mdeg;
            rp.formation = src.formation;
            Json order_json = src.base_order;
            const std::string key = std::to_string(src.token);
            if (overrides.is_object() && overrides.contains(key)) order_json = overrides[key];
            if (!order_json.is_object()) return err("regiments.order", "missing_order", key);
            auto order = parse_order(order_json);
            if (!order.ok()) return order.error();
            rp.order = order.value();
            if (src.side == Side::A) pa.regiments.push_back(rp);
            else pb.regiments.push_back(rp);
        }
        out.plans_a[variant] = std::move(pa);
        out.plans_b[variant] = std::move(pb);
    }
    if (out.variants.empty()) return err("/plans", "no_plans", "scenario has no plan variants");
    return out;
}

}  // namespace sim::imperium
