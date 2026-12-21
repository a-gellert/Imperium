// battle_lab — autonomous TacticsCore client with its own fixtures.
// Links only sim_tactics and its dependencies (architecture §2, §15).

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "content/json.hpp"
#include "tactics/battle.hpp"

using namespace sim::foundation;
using namespace sim::math;
using namespace sim::tactics;
using sim::content::Json;

namespace {

Error fixture_error(const std::string& field, const std::string& key, const std::string& detail) {
    return make_error(ErrorCode::ValidationFailed, field, key, detail);
}

bool read_file(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

bool parse_side(const std::string& s, Side& side) {
    if (s == "A") {
        side = Side::A;
        return true;
    }
    if (s == "B") {
        side = Side::B;
        return true;
    }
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
    if (!arr.is_array()) {
        bad = "traits must be an array";
        return false;
    }
    for (std::size_t i = 0; i < arr.size(); ++i) {
        const std::string t = arr[i].as_string();
        if (t == "spearmen") out |= kTraitSpearmen;
        else if (t == "cavalry") out |= kTraitCavalry;
        else if (t == "ranged") out |= kTraitRanged;
        else if (t == "roman_reserve_morale") out |= kTraitRomanReserveMorale;
        else if (t == "samnite_hill_speed") out |= kTraitSamniteHillSpeed;
        else {
            bad = t;
            return false;
        }
    }
    return true;
}

Result<OrderSpec> parse_order(const Json& j) {
    OrderSpec o;
    if (!j.is_object()) return fixture_error("order", "expected_object", "order must be an object");
    const std::string type = j["type"].as_string();
    if (type == "hold") o.type = OrderType::Hold;
    else if (type == "advance") o.type = OrderType::Advance;
    else if (type == "flank") o.type = OrderType::Flank;
    else if (type == "screen") o.type = OrderType::Screen;
    else if (type == "reserve") o.type = OrderType::Reserve;
    else return fixture_error("order.type", "unknown_order", type);

    o.delay_ticks = static_cast<std::int32_t>(j["delay_ticks"].as_int(0));
    if (j.contains("focus_token")) o.focus_token = static_cast<std::uint64_t>(j["focus_token"].as_int(0));
    if (j.contains("screen_token")) o.screen_token = static_cast<std::uint64_t>(j["screen_token"].as_int(0));
    if (j.contains("waypoints")) {
        const Json& wps = j["waypoints"];
        if (!wps.is_array()) return fixture_error("order.waypoints", "expected_array", "waypoints");
        for (std::size_t i = 0; i < wps.size(); ++i) {
            if (!wps[i].is_array() || wps[i].size() != 2) {
                return fixture_error("order.waypoints", "expected_point", "waypoint needs [x, y]");
            }
            o.waypoints.push_back(Vec2{wps[i][0].as_int(), wps[i][1].as_int()});
        }
    }
    if (j.contains("reserve")) {
        const Json& r = j["reserve"];
        if (r.contains("line")) {
            const Json& line = r["line"];
            if (!line.is_array() || line.size() != 2 || !line[0].is_array() || !line[1].is_array() ||
                line[0].size() != 2 || line[1].size() != 2) {
                return fixture_error("order.reserve.line", "expected_segment", "line needs [[ax,ay],[bx,by]]");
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

struct BuiltCase {
    BattleSpec spec;
    BattlePlan plan_a;
    BattlePlan plan_b;
    std::map<std::uint64_t, std::string> type_of_token;
    std::map<std::uint64_t, Side> side_of_token;
};

Result<BuiltCase> build_case(const Json& fixture, const std::string& variant, std::uint64_t seed) {
    BuiltCase out;
    if (!fixture.is_object() || !fixture["field"].is_object() || !fixture["unit_types"].is_object() ||
        !fixture["regiments"].is_array() || !fixture["plans"].is_object()) {
        return fixture_error("", "invalid_fixture", "missing field/unit_types/regiments/plans");
    }
    const Json& field = fixture["field"];
    BattleSpec& spec = out.spec;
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

    const Json& plans_json = fixture["plans"];
    if (!plans_json.contains(variant)) {
        return fixture_error("/plans", "unknown_plan", variant);
    }
    const Json& overrides = plans_json[variant]["overrides"];

    const Json& types = fixture["unit_types"];
    const Json& regs = fixture["regiments"];
    for (std::size_t i = 0; i < regs.size(); ++i) {
        const Json& rj = regs[i];
        const std::uint64_t token = static_cast<std::uint64_t>(rj["token"].as_int(0));
        Side side = Side::A;
        if (!parse_side(rj["side"].as_string(), side)) {
            return fixture_error("regiments.side", "invalid_side", rj["side"].as_string());
        }
        const std::string type_key = rj["type"].as_string();
        if (!types.contains(type_key)) {
            return fixture_error("regiments.type", "unknown_unit_type", type_key);
        }
        const Json& tj = types[type_key];

        RegimentSpec rs;
        rs.token = token;
        rs.side = side;
        rs.men = static_cast<std::int32_t>(tj["men"].as_int(0));
        rs.attack_milli = tj["attack_milli"].as_int(0);
        rs.defense_milli = tj["defense_milli"].as_int(0);
        rs.start_morale_milli = tj["start_morale_milli"].as_int(0);
        rs.speed_mm_per_tick = tj["speed_mm_per_tick"].as_int(0);
        std::string bad_trait;
        if (!parse_traits(tj["traits"], rs.traits, bad_trait)) {
            return fixture_error("unit_types." + type_key + ".traits", "unknown_trait", bad_trait);
        }
        if (tj.contains("volley") && tj["volley"].is_object()) {
            const Json& vj = tj["volley"];
            rs.volley.enabled = vj["enabled"].as_bool(false);
            rs.volley.range_mm = vj["range_mm"].as_int(0);
            rs.volley.power_milli = vj["power_milli"].as_int(0);
            rs.volley.volleys = static_cast<std::int32_t>(vj["volleys"].as_int(0));
            rs.volley.interval_ticks = static_cast<std::int32_t>(vj["interval_ticks"].as_int(100));
        }
        spec.regiments.push_back(rs);
        out.type_of_token[token] = type_key;
        out.side_of_token[token] = side;

        RegimentPlan rp;
        rp.token = token;
        const Json& pos = rj["pos"];
        if (!pos.is_array() || pos.size() != 2) return fixture_error("regiments.pos", "expected_point", type_key);
        rp.pos = Vec2{pos[0].as_int(), pos[1].as_int()};
        rp.heading_mdeg = static_cast<std::int32_t>(rj["heading_mdeg"].as_int(0));
        const std::string formation_text = rj.contains("formation") ? rj["formation"].as_string() : std::string("line");
        if (!parse_formation(formation_text, rp.formation)) {
            return fixture_error("regiments.formation", "unknown_formation", formation_text);
        }
        Json order_json = rj["order"];
        // Variant overrides replace the order of the addressed token.
        if (overrides.is_object() && overrides.contains(std::to_string(token))) {
            order_json = overrides[std::to_string(token)];
        }
        if (!order_json.is_object()) {
            return fixture_error("regiments.order", "missing_order", std::to_string(token));
        }
        auto order = parse_order(order_json);
        if (!order.ok()) return order.error();
        rp.order = order.value();
        if (side == Side::A) out.plan_a.regiments.push_back(rp);
        else out.plan_b.regiments.push_back(rp);
    }
    out.plan_a.side = Side::A;
    out.plan_b.side = Side::B;
    return out;
}

const char* side_name(Side s) { return s == Side::A ? "A" : "B"; }

struct Tracker {
    std::int32_t first_contact_tick = 0;
    std::map<std::uint64_t, std::int32_t> unit_first_contact;
    std::int32_t token12_y_612 = 0;
    std::int32_t token12_y_613 = 0;
    std::vector<FrameItem> frame_at_613;
};

std::string find_fixture(const std::string& case_name, const std::string& fixtures_dir) {
    std::vector<std::string> candidates;
    const std::string file = case_name + ".json";
    if (!fixtures_dir.empty()) candidates.push_back(fixtures_dir + "/" + file);
    candidates.push_back("tools/battle_lab/fixtures/" + file);
    candidates.push_back("fixtures/" + file);
    candidates.push_back("../../tools/battle_lab/fixtures/" + file);
    candidates.push_back("../tools/battle_lab/fixtures/" + file);
    for (const std::string& c : candidates) {
        std::string ignored;
        if (read_file(c, ignored)) return c;
    }
    return {};
}

}  // namespace

int main(int argc, char** argv) {
    std::string case_name = "two_fords";
    std::string plan_name = "east_reserve";
    std::string fixtures_dir;
    bool json_out = false;
    bool has_seed = false;
    std::uint64_t seed = 42;
    int trace_every = 0;

    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto need = [&](const char* opt) -> const char* {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "error: %s requires a value\n", opt);
                std::exit(2);
            }
            return argv[++i];
        };
        if (a == "--case") case_name = need("--case");
        else if (a == "--plan") plan_name = need("--plan");
        else if (a == "--fixtures") fixtures_dir = need("--fixtures");
        else if (a == "--seed") {
            seed = std::strtoull(need("--seed"), nullptr, 10);
            has_seed = true;
        } else if (a == "--json") json_out = true;
        else if (a == "--trace") trace_every = std::atoi(need("--trace"));
        else if (a == "--help" || a == "-h") {
            std::printf(
                "battle_lab — autonomous TacticsCore runner\n"
                "usage: battle_lab [--case two_fords] [--plan west_advance|east_reserve] [--seed N]\n"
                "                  [--fixtures DIR] [--json]\n");
            return 0;
        } else {
            std::fprintf(stderr, "error: unknown argument '%s'\n", a.c_str());
            return 2;
        }
    }

    const std::string path = find_fixture(case_name, fixtures_dir);
    if (path.empty()) {
        std::fprintf(stderr, "error: fixture '%s' not found\n", case_name.c_str());
        return 2;
    }
    std::string text;
    if (!read_file(path, text)) {
        std::fprintf(stderr, "error: cannot read %s\n", path.c_str());
        return 2;
    }
    auto parsed = Json::parse(text);
    if (!parsed.ok()) {
        std::fprintf(stderr, "error: %s: %s\n", parsed.error().field.c_str(), parsed.error().detail.c_str());
        return 2;
    }
    const Json& fixture = parsed.value();
    if (!has_seed && fixture.contains("base_seed")) seed = static_cast<std::uint64_t>(fixture["base_seed"].as_int(42));

    auto built = build_case(fixture, plan_name, seed);
    if (!built.ok()) {
        std::fprintf(stderr, "error: %s: %s (%s)\n", built.error().field.c_str(), built.error().key.c_str(),
                     built.error().detail.c_str());
        return 2;
    }
    BuiltCase& bc = built.value();
    auto battle_result = Battle::create(bc.spec, bc.plan_a, bc.plan_b);
    if (!battle_result.ok()) {
        std::fprintf(stderr, "error: battle rejected: %s %s (%s)\n", battle_result.error().field.c_str(),
                     battle_result.error().key.c_str(), battle_result.error().detail.c_str());
        return 2;
    }
    Battle battle = std::move(battle_result.value());

    Tracker tr;
    while (!battle.finished()) {
        battle.step();
        const std::int32_t t = battle.tick();
        for (std::size_t i = 0; i < battle.unit_count(); ++i) {
            const Battle::UnitView v = battle.unit_view(i);
            if (v.in_contact) {
                if (tr.first_contact_tick == 0) tr.first_contact_tick = t;
                if (tr.unit_first_contact.find(v.token) == tr.unit_first_contact.end())
                    tr.unit_first_contact[v.token] = t;
            }
            if (v.token == 12 && t == 612) tr.token12_y_612 = v.y_mm;
            if (v.token == 12 && t == 613) tr.token12_y_613 = v.y_mm;
        }
        if (t == 613) {
            Frame f;
            battle.write_frame(f);
            tr.frame_at_613 = f.items;
        }
        if (trace_every > 0 && t % trace_every == 0) {
            std::fprintf(stderr, "t=%d", t);
            for (std::size_t i = 0; i < battle.unit_count(); ++i) {
                const Battle::UnitView v = battle.unit_view(i);
                if (v.status == UnitOutcome::Destroyed || v.status == UnitOutcome::Escaped) continue;
                std::fprintf(stderr, " | %llu:%d.%03d,%d.%03d h=%d m=%d mor=%lld%s", static_cast<unsigned long long>(v.token),
                             v.x_mm / 1000, v.x_mm % 1000, v.y_mm / 1000, v.y_mm % 1000, v.heading_mdeg / 1000, v.men,
                             static_cast<long long>(v.morale_milli / 1000), v.in_contact ? "*" : "");
            }
            std::fprintf(stderr, "\n");
        }
    }

    const BattleResult& res = battle.result();
    const BattleEvent* first_rout = nullptr;
    const BattleEvent* activation4 = nullptr;
    const BattleEvent* breakthrough4 = nullptr;
    for (const BattleEvent& e : res.events) {
        if (e.kind == "rout" && (first_rout == nullptr || e.tick < first_rout->tick)) first_rout = &e;
        if (e.kind == "reserve_activated" && e.token == 4 && activation4 == nullptr) activation4 = &e;
        if (e.kind == "breakthrough" && e.token == 4 && breakthrough4 == nullptr) breakthrough4 = &e;
    }

    if (json_out) {
        Json j = Json::make_object();
        j.set("case", case_name);
        j.set("plan", plan_name);
        j.set("seed", static_cast<std::int64_t>(seed));
        j.set("ticks", res.ticks);
        j.set("winner", res.winner < 0 ? std::string("none") : std::string(side_name(res.winner == 0 ? Side::A : Side::B)));
        j.set("reason", to_string(res.reason));
        char hex[32];
        std::snprintf(hex, sizeof(hex), "0x%016llx", static_cast<unsigned long long>(res.checksum));
        j.set("checksum", std::string(hex));
        j.set("first_contact_tick", tr.first_contact_tick);
        j.set("token12_y_at_612", tr.token12_y_612);
        j.set("token12_y_at_613", tr.token12_y_613);
        Json fr = Json::make_object();
        if (first_rout) {
            fr.set("tick", first_rout->tick);
            fr.set("token", static_cast<std::int64_t>(first_rout->token));
            fr.set("causes", first_rout->detail);
        }
        j.set("first_rout", fr);
        Json evs = Json::make_array();
        for (const BattleEvent& e : res.events) {
            Json ej = Json::make_object();
            ej.set("tick", e.tick);
            ej.set("kind", e.kind);
            ej.set("token", static_cast<std::int64_t>(e.token));
            ej.set("detail", e.detail);
            evs.push_back(ej);
        }
        j.set("events", evs);
        Json units = Json::make_array();
        for (const RegimentOutcome& o : res.outcomes) {
            Json uj = Json::make_object();
            uj.set("token", static_cast<std::int64_t>(o.token));
            uj.set("side", side_name(o.side));
            uj.set("type", bc.type_of_token[o.token]);
            uj.set("initial", o.initial_men);
            uj.set("dead", o.dead);
            uj.set("remaining", o.remaining);
            uj.set("status", to_string(o.status));
            uj.set("morale_milli", o.morale_milli);
            uj.set("fatigue_milli", o.fatigue_milli);
            uj.set("first_rout_tick", o.first_rout_tick);
            uj.set("first_flank_tick", o.first_flank_tick);
            uj.set("first_rear_tick", o.first_rear_tick);
            uj.set("reserve_activation_tick", o.reserve_activation_tick);
            uj.set("volleys_fired", o.volleys_fired);
            units.push_back(uj);
        }
        j.set("units", units);
        std::printf("%s\n", j.dump().c_str());
        return 0;
    }

    std::printf("case=%s plan=%s seed=%llu\n", case_name.c_str(), plan_name.c_str(), static_cast<unsigned long long>(seed));
    std::printf("battle: ticks=%d winner=%s reason=%s checksum=0x%016llx\n", res.ticks,
                res.winner < 0 ? "none" : side_name(res.winner == 0 ? Side::A : Side::B), to_string(res.reason),
                static_cast<unsigned long long>(res.checksum));
    std::printf("first_contact_tick=%d\n", tr.first_contact_tick);
    std::printf("cavalry(token 12): y@612=%d mm y@613=%d mm\n", tr.token12_y_612, tr.token12_y_613);
    if (breakthrough4) std::printf("breakthrough recorded: tick=%d line_owner=4 %s\n", breakthrough4->tick, breakthrough4->detail.c_str());
    if (activation4)
        std::printf("reserve activated: token=4 tick=%d cause=%s\n", activation4->tick, activation4->detail.c_str());
    if (first_rout) {
        std::printf("first rout: tick=%d token=%llu causes=%s\n", first_rout->tick,
                    static_cast<unsigned long long>(first_rout->token), first_rout->detail.c_str());
    } else {
        std::printf("first rout: none\n");
    }
    std::printf("events:\n");
    for (const BattleEvent& e : res.events) {
        std::printf("  t=%4d %-18s token=%-2llu %s\n", e.tick, e.kind.c_str(), static_cast<unsigned long long>(e.token),
                    e.detail.c_str());
    }
    std::printf("units:\n");
    std::printf("  %-4s %-4s %-15s %4s %4s %4s %-9s %7s %7s %5s %5s %5s %5s %5s\n", "tok", "side", "type", "men", "dead",
                "rem", "status", "morale", "fatigue", "rout", "flank", "rear", "act", "ctx");
    for (const RegimentOutcome& o : res.outcomes) {
        const auto ctx = tr.unit_first_contact.find(o.token);
        std::printf("  %-4llu %-4s %-15s %4d %4d %4d %-9s %7lld %7lld %5d %5d %5d %5d %5d\n",
                    static_cast<unsigned long long>(o.token), side_name(o.side), bc.type_of_token[o.token].c_str(),
                    o.initial_men, o.dead, o.remaining, to_string(o.status), static_cast<long long>(o.morale_milli),
                    static_cast<long long>(o.fatigue_milli), o.first_rout_tick, o.first_flank_tick, o.first_rear_tick,
                    o.reserve_activation_tick, ctx == tr.unit_first_contact.end() ? 0 : ctx->second);
    }
    return 0;
}
