#include "session/session.hpp"

#include <algorithm>
#include <functional>
#include <set>
#include <sstream>

#include "content/json.hpp"
#include "foundation/stable_hash.hpp"
#include "persistence/container.hpp"
#include "scenario/battle_fixture.hpp"

namespace sim::imperium {

using foundation::Error;
using foundation::ErrorCode;
using foundation::Result;
using foundation::Status;

const char* to_string(SessionPhase phase) {
    switch (phase) {
        case SessionPhase::Planning: return "planning";
        case SessionPhase::Resolving: return "resolving";
        case SessionPhase::Deployment: return "deployment";
        case SessionPhase::Fighting: return "fighting";
        case SessionPhase::Report: return "report";
        case SessionPhase::Finished: return "finished";
    }
    return "?";
}

namespace {

std::string payload_fingerprint(const CommandEnvelope& env) {
    sim::foundation::Fnv1a64 h;
    h.update_u32(env.expected_revision);
    h.update_str(env.kind);
    h.update_u32(static_cast<std::uint32_t>(env.payload.size()));
    for (const auto& kv : env.payload) {
        h.update_str(kv.first);
        h.update_str(kv.second);
    }
    return std::to_string(h.value());
}

Error make_err(ErrorCode code, const std::string& field, const std::string& key, const std::string& detail = {}) {
    return foundation::make_error(code, field, key, detail);
}

bool is_campaign_scenario(const std::string& json_text) {
    auto parsed = content::Json::parse(json_text);
    if (!parsed.ok()) return false;
    const content::Json& j = parsed.value();
    return j.is_object() && j["format"].is_string() && j["format"].as_string() == "imperium_campaign/1";
}

bool parse_u32_text(const std::string& s, std::uint32_t& out) {
    if (s.empty() || s.size() > 10) return false;
    std::uint64_t v = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
        v = v * 10 + static_cast<std::uint64_t>(c - '0');
        if (v > 0xFFFFFFFFULL) return false;
    }
    out = static_cast<std::uint32_t>(v);
    return true;
}

bool parse_i32_text(const std::string& s, std::int32_t& out) {
    if (s.empty() || s.size() > 11) return false;
    std::size_t i = 0;
    bool neg = false;
    if (s[0] == '-') { neg = true; i = 1; }
    if (i >= s.size()) return false;
    std::int64_t v = 0;
    for (; i < s.size(); ++i) {
        const char c = s[i];
        if (c < '0' || c > '9') return false;
        v = v * 10 + (c - '0');
        if (v > 2147483648LL) return false;
    }
    out = static_cast<std::int32_t>(neg ? -v : v);
    return true;
}

// Comma-separated positive province ids ("5,6"); empty text is an empty path.
bool parse_id_list(const std::string& s, std::vector<std::uint32_t>& out) {
    out.clear();
    if (s.empty()) return true;
    std::size_t start = 0;
    while (start <= s.size()) {
        const std::size_t comma = s.find(',', start);
        const std::string part = s.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        std::uint32_t id = 0;
        if (!parse_u32_text(part, id) || id == 0) return false;
        out.push_back(id);
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return true;
}

}  // namespace

namespace {

// Shared campaign command handling for Session::submit (real state + battle) and
// Session::preview (scratch copy; the battle-backed phases validate the phase only).
struct CampaignCommandContext {
    CampaignCommandContext(Campaign& c, SessionPhase& p) : campaign(c), phase(p) {}
    Campaign& campaign;
    SessionPhase& phase;
    bool model_battle = false;
    bool has_battle = false;
    bool battle_finished = false;
    const tactics::BattleResult* battle_result = nullptr;
    std::function<Status(SessionPhase&)> accept_report_done;
    std::function<Status()> rebuild_battle;  // submit only: recreate the battle after a tactic change
    std::function<Status(const std::string&, const std::string&)> direct_battle;  // submit only: an order during the battle
};

Status apply_campaign_command(const CommandEnvelope& env, CampaignCommandContext& ctx) {
    auto payload_of = [&](const std::string& key) -> const std::string* {
        auto it = env.payload.find(key);
        return it == env.payload.end() ? nullptr : &it->second;
    };
    auto wrong_phase = [&]() {
        return make_err(ErrorCode::WrongPhase, "kind", "wrong_phase",
                        env.kind + " is not allowed in phase " + to_string(ctx.phase));
    };
    if (env.kind == "set_order") {
        if (ctx.phase != SessionPhase::Planning) return Status::err(wrong_phase());
        const std::string* p_army = payload_of("army");
        std::uint32_t army_id = 0;
        if (!p_army || !parse_u32_text(*p_army, army_id) || army_id == 0) {
            return Status::err(make_err(ErrorCode::InvalidArgument, "army", "invalid_army_id", p_army ? *p_army : ""));
        }
        std::vector<std::uint32_t> path;
        const std::string* p_path = payload_of("path");
        if (p_path && !parse_id_list(*p_path, path)) {
            return Status::err(make_err(ErrorCode::InvalidArgument, "path", "invalid_path", *p_path));
        }
        bool siege = true;
        const std::string* p_siege = payload_of("siege");
        if (p_siege) {
            if (*p_siege == "0") siege = false;
            else if (*p_siege == "1") siege = true;
            else return Status::err(make_err(ErrorCode::InvalidArgument, "siege", "expected_bool", *p_siege));
        }
        std::int32_t priority = 0;
        const std::string* p_prio = payload_of("priority");
        if (p_prio) {
            if (!parse_i32_text(*p_prio, priority)) {
                return Status::err(make_err(ErrorCode::InvalidArgument, "priority", "invalid_integer", *p_prio));
            }
        }
        Status st = ctx.campaign.set_order(army_id, path, siege, priority);
        if (!st.ok()) return st;
    } else if (env.kind == "sack_city") {
        if (ctx.phase != SessionPhase::Planning) return Status::err(wrong_phase());
        const std::string* p_city = payload_of("province");
        std::uint32_t city = 0;
        if (!p_city || !parse_u32_text(*p_city, city)) return Status::err(make_err(ErrorCode::InvalidArgument, "province", "invalid_province_id", ""));
        Status st = ctx.campaign.sack_city(city);
        if (!st.ok()) return st;
    } else if (env.kind == "storm_city" || env.kind == "sally_city") {
        if (ctx.phase != SessionPhase::Planning) return Status::err(wrong_phase());
        const std::string* p_city = payload_of("province");
        const std::string* p_on = payload_of("on");
        std::uint32_t city = 0;
        if (!p_city || !parse_u32_text(*p_city, city)) return Status::err(make_err(ErrorCode::InvalidArgument, "province", "invalid_province_id", ""));
        if (!p_on || (*p_on != "0" && *p_on != "1")) return Status::err(make_err(ErrorCode::InvalidArgument, "on", "expected_bool", p_on ? *p_on : ""));
        Status st = env.kind == "storm_city" ? ctx.campaign.storm_city(city, *p_on == "1") : ctx.campaign.sally_city(city, *p_on == "1");
        if (!st.ok()) return st;
    } else if (env.kind == "choose_event") {
        if (ctx.phase != SessionPhase::Planning) return Status::err(wrong_phase());
        const std::string* p_choice = payload_of("choice");
        std::uint32_t choice = 0;
        if (!p_choice || !parse_u32_text(*p_choice, choice)) {
            return Status::err(make_err(ErrorCode::InvalidArgument, "choice", "invalid_choice", p_choice ? *p_choice : ""));
        }
        Status st = ctx.campaign.choose_event(choice);
        if (!st.ok()) return st;
    } else if (env.kind == "propose_peace") {
        if (ctx.phase != SessionPhase::Planning) return Status::err(wrong_phase());
        const std::string* p_terms = payload_of("terms");
        const std::string terms = p_terms ? *p_terms : "white";
        if (terms != "white" && terms != "cede" && terms != "gold" && terms != "vassal") {
            return Status::err(make_err(ErrorCode::InvalidArgument, "terms", "unknown_terms", terms));
        }
        std::uint32_t province_id = 0;
        const std::string* p_prov = payload_of("province");
        if (terms == "cede") {
            if (!p_prov || !parse_u32_text(*p_prov, province_id) || province_id == 0) {
                return Status::err(make_err(ErrorCode::InvalidArgument, "province", "invalid_province_id", p_prov ? *p_prov : ""));
            }
        }
        const std::string* p_enemy = payload_of("enemy");
        if (!p_enemy && (terms == "gold" || terms == "vassal")) {
            return Status::err(make_err(ErrorCode::InvalidArgument, "enemy", "invalid_enemy_id", ""));
        }
        Status st;
        if (p_enemy) {
            std::uint32_t enemy_id = 0;
            if (!parse_u32_text(*p_enemy, enemy_id) || enemy_id == 0) {
                return Status::err(make_err(ErrorCode::InvalidArgument, "enemy", "invalid_enemy_id", *p_enemy));
            }
            st = terms == "gold" || terms == "vassal" ? ctx.campaign.demand_peace(enemy_id, terms == "vassal")
                                                      : ctx.campaign.propose_peace(enemy_id, terms == "cede", province_id);
        } else {
            st = ctx.campaign.propose_peace(terms == "cede", province_id);
        }
        if (!st.ok()) return st;
    } else if (env.kind == "order_build" || env.kind == "order_recruit" || env.kind == "cancel_build" ||
               env.kind == "cancel_recruit" || env.kind == "set_claim" || env.kind == "declare_war" ||
               env.kind == "embassy" || env.kind == "propose_trade" || env.kind == "propose_alliance" ||
               env.kind == "set_policy" || env.kind == "raze_building" || Campaign::known_diplomacy_order(env.kind)) {
        if (ctx.phase != SessionPhase::Planning) return Status::err(wrong_phase());
        auto read_id = [&](const char* field, const char* err_key, bool allow_zero) -> std::pair<bool, std::uint32_t> {
            (void)err_key;
            const std::string* p = payload_of(field);
            std::uint32_t v = 0;
            if (!p || !parse_u32_text(*p, v) || (!allow_zero && v == 0)) return {false, v};
            return {true, v};
        };
        if (env.kind == "order_build") {
            auto prov = read_id("province", "invalid_province_id", false);
            if (!prov.first) return Status::err(make_err(ErrorCode::InvalidArgument, "province", "invalid_province_id", ""));
            const std::string* p_b = payload_of("building");
            if (!p_b) return Status::err(make_err(ErrorCode::InvalidArgument, "building", "missing_building", ""));
            Status st = ctx.campaign.order_build(prov.second, *p_b);
            if (!st.ok()) return st;
        } else if (env.kind == "order_recruit") {
            auto prov = read_id("province", "invalid_province_id", false);
            if (!prov.first) return Status::err(make_err(ErrorCode::InvalidArgument, "province", "invalid_province_id", ""));
            const std::string* p_u = payload_of("unit");
            if (!p_u) return Status::err(make_err(ErrorCode::InvalidArgument, "unit", "missing_unit", ""));
            Status st = ctx.campaign.order_recruit(prov.second, *p_u);
            if (!st.ok()) return st;
        } else if (env.kind == "cancel_build") {
            auto prov = read_id("province", "invalid_province_id", false);
            if (!prov.first) return Status::err(make_err(ErrorCode::InvalidArgument, "province", "invalid_province_id", ""));
            Status st = ctx.campaign.cancel_build(prov.second);
            if (!st.ok()) return st;
        } else if (env.kind == "cancel_recruit") {
            auto prov = read_id("province", "invalid_province_id", false);
            if (!prov.first) return Status::err(make_err(ErrorCode::InvalidArgument, "province", "invalid_province_id", ""));
            Status st = ctx.campaign.cancel_recruit(prov.second);
            if (!st.ok()) return st;
        } else if (env.kind == "set_claim") {
            auto prov = read_id("province", "invalid_province_id", false);
            if (!prov.first) return Status::err(make_err(ErrorCode::InvalidArgument, "province", "invalid_province_id", ""));
            Status st = ctx.campaign.set_claim(prov.second);
            if (!st.ok()) return st;
        } else if (env.kind == "set_policy" || env.kind == "raze_building") {
            auto prov = read_id("province", "invalid_province_id", false);
            if (!prov.first) return Status::err(make_err(ErrorCode::InvalidArgument, "province", "invalid_province_id", ""));
            Status st;
            if (env.kind == "raze_building") {
                const std::string* p_b = payload_of("building");
                if (!p_b) return Status::err(make_err(ErrorCode::InvalidArgument, "building", "missing_building", ""));
                st = ctx.campaign.raze_building(prov.second, *p_b);
            } else {
                auto policy = read_id("policy", "invalid_policy", false);
                if (!policy.first || policy.second > 3) return Status::err(make_err(ErrorCode::InvalidArgument, "policy", "out_of_range", ""));
                st = ctx.campaign.set_policy(prov.second, static_cast<std::int32_t>(policy.second));
            }
            if (!st.ok()) return st;
        } else {
            auto enemy = read_id("enemy", "invalid_enemy_id", false);
            if (!enemy.first) return Status::err(make_err(ErrorCode::InvalidArgument, "enemy", "invalid_enemy_id", ""));
            if (env.kind == "declare_war") {
                Status st = ctx.campaign.declare_war(enemy.second);
                if (!st.ok()) return st;
            } else if (env.kind == "embassy") {
                Status st = ctx.campaign.embassy(enemy.second);
                if (!st.ok()) return st;
            } else if (env.kind == "propose_alliance") {
                Status st = ctx.campaign.propose_alliance(enemy.second);
                if (!st.ok()) return st;
            } else if (Campaign::known_diplomacy_order(env.kind)) {
                Status st = ctx.campaign.diplomacy_order(env.kind, enemy.second);
                if (!st.ok()) return st;
            } else {
                const std::string* p_gold = payload_of("gold");
                std::int32_t gold = 0;
                if (!p_gold || !parse_i32_text(*p_gold, gold)) {
                    return Status::err(make_err(ErrorCode::InvalidArgument, "gold", "invalid_gold", p_gold ? *p_gold : ""));
                }
                Status st = ctx.campaign.propose_trade(enemy.second, gold);
                if (!st.ok()) return st;
            }
        }
    } else if (env.kind == "set_tax" || env.kind == "set_reform" || env.kind == "hold_rite") {
        if (ctx.phase != SessionPhase::Planning) return Status::err(wrong_phase());
        const char* field = env.kind == "set_tax" ? "rate" : env.kind == "set_reform" ? "reform" : "god";
        const std::string* value = payload_of(field);
        if (!value) return Status::err(make_err(ErrorCode::InvalidArgument, field, "missing_field", field));
        Status st;
        if (env.kind == "set_tax") {
            std::int32_t rate = 0;
            if (!parse_i32_text(*value, rate)) return Status::err(make_err(ErrorCode::InvalidArgument, field, "invalid_integer", *value));
            st = ctx.campaign.set_tax(rate);
        } else if (env.kind == "set_reform") {
            st = ctx.campaign.set_reform(*value);
        } else {
            st = ctx.campaign.hold_rite(*value);
        }
        if (!st.ok()) return st;
    } else if (env.kind == "appoint" || env.kind == "grant_privilege" || env.kind == "revoke_privilege" || env.kind == "back_house" ||
               env.kind == "hold_games" || env.kind == "marriage" || env.kind == "propose_law" || env.kind == "persuade" || env.kind == "take_loan" ||
               env.kind == "repay_loan" || env.kind == "repudiate_loan" || env.kind == "build_ships" || env.kind == "scrap_ships" || env.kind == "fleet_task" ||
               env.kind == "name_heir" || env.kind == "disinherit" || env.kind == "teach_heir" || env.kind == "disband") {
        if (ctx.phase != SessionPhase::Planning) return Status::err(wrong_phase());
        auto number = [&](const char* field, std::uint32_t& out) {
            const std::string* p = payload_of(field);
            return p && parse_u32_text(*p, out);
        };
        auto missing = [&](const char* field) { return Status::err(make_err(ErrorCode::InvalidArgument, field, "missing_field", field)); };
        Status st;
        std::uint32_t id = 0;
        if (env.kind == "appoint") {
            std::uint32_t target = 0;
            const std::string* office = payload_of("office");
            if (!number("person", id)) return missing("person");
            if (!office) return missing("office");
            if (payload_of("target") && !number("target", target)) return missing("target");
            st = ctx.campaign.appoint(id, *office, target);
        } else if (env.kind == "name_heir" || env.kind == "disinherit") {
            if (!number("person", id)) return missing("person");
            st = env.kind == "name_heir" ? ctx.campaign.name_heir(id) : ctx.campaign.disinherit(id);
        } else if (env.kind == "disband") {
            if (!number("regiment", id)) return missing("regiment");
            st = ctx.campaign.disband_regiment(id);
        } else if (env.kind == "teach_heir") {
            const std::string* skill = payload_of("skill");
            if (!number("person", id)) return missing("person");
            if (!skill) return missing("skill");
            st = ctx.campaign.teach_heir(id, *skill);
        } else if (env.kind == "hold_games") {
            st = ctx.campaign.hold_games();
        } else if (env.kind == "marriage") {
            if (!number("enemy", id)) return missing("enemy");
            st = ctx.campaign.marriage(id);
        } else if (env.kind == "propose_law") {
            const std::string* law = payload_of("law");
            if (!law) return missing("law");
            if (!number("option", id) || id > 100) return missing("option");
            st = ctx.campaign.propose_law(*law, static_cast<std::int32_t>(id));
        } else if (env.kind == "persuade") {
            const std::string* means = payload_of("means");
            if (!number("house", id)) return missing("house");
            if (!means || (*means != "gift" && *means != "pressure")) return missing("means");
            st = ctx.campaign.persuade(id, *means == "pressure");
        } else if (env.kind == "build_ships" || env.kind == "scrap_ships") {
            if (!number("count", id) || id == 0 || id > 1000) return missing("count");
            st = ctx.campaign.order_ships(env.kind == "build_ships" ? static_cast<std::int32_t>(id) : -static_cast<std::int32_t>(id));
        } else if (env.kind == "fleet_task") {
            const std::string* task = payload_of("task");
            if (!task) return missing("task");
            if (payload_of("enemy") && !number("enemy", id)) return missing("enemy");
            st = ctx.campaign.set_fleet_task(*task, id);
        } else if (env.kind == "take_loan" || env.kind == "repay_loan" || env.kind == "repudiate_loan") {
            if (!number("house", id)) return missing("house");
            st = env.kind == "take_loan" ? ctx.campaign.take_loan(id) : ctx.campaign.repay_loan(id, env.kind == "repudiate_loan");
        } else {
            if (!number("house", id)) return missing("house");
            const std::string* privilege = payload_of("privilege");
            if (env.kind == "back_house") {
                st = ctx.campaign.back_house(id);
            } else {
                if (!privilege) return missing("privilege");
                st = ctx.campaign.set_privilege(id, *privilege, env.kind == "grant_privilege");
            }
        }
        if (!st.ok()) return st;
    } else if (env.kind == "play_on") {
        if (ctx.phase != SessionPhase::Finished) return Status::err(wrong_phase());
        Status st = ctx.campaign.play_on();
        if (!st.ok()) return st;
        ctx.phase = SessionPhase::Planning;
    } else if (env.kind == "commit_orders") {
        if (ctx.phase != SessionPhase::Planning) return Status::err(wrong_phase());
        Status st = ctx.campaign.commit_orders();
        if (!st.ok()) return st;
        ctx.phase = SessionPhase::Resolving;
    } else if (env.kind == "deploy" || env.kind == "commit_plan" || env.kind == "auto_battle") {
        if (ctx.phase != SessionPhase::Deployment || (ctx.model_battle && !ctx.has_battle)) {
            return Status::err(wrong_phase());
        }
        // deploy and commit_plan may carry the player's tactic and the orders of his regiments (a new
        // tactic without orders drops the old ones); deploy leaves the battle waiting. auto_battle
        // leaves everything to the generals.
        const std::string* stance = payload_of("stance");
        const std::string* plan = payload_of("plan");
        if (stance && !Campaign::known_battle_stance(*stance)) {
            return Status::err(make_err(ErrorCode::InvalidArgument, "stance", "unknown_stance", *stance));
        }
        const std::string old_stance = ctx.campaign.view().battle_stance;
        const std::string old_plan = ctx.campaign.battle_plan();
        Status st = Status::success();
        if (env.kind == "auto_battle") {
            st = ctx.campaign.let_generals_decide();
        } else {
            if (stance) st = ctx.campaign.set_battle_stance(*stance);
            if (st.ok() && (plan || stance)) st = ctx.campaign.set_battle_plan(plan ? *plan : std::string());
        }
        const bool changed = ctx.campaign.view().battle_stance != old_stance || ctx.campaign.battle_plan() != old_plan;
        if (st.ok() && changed) {
            if (ctx.rebuild_battle) st = ctx.rebuild_battle();
            else if (auto built = ctx.campaign.build_battle(); !built.ok()) st = Status::err(built.error());
        }
        if (!st.ok()) {  // keep the command atomic
            (void)ctx.campaign.set_battle_stance(old_stance);
            (void)ctx.campaign.set_battle_plan(old_plan);
            return st;
        }
        if (env.kind != "deploy") ctx.phase = SessionPhase::Fighting;
    } else if (env.kind == "battle_order") {
        // Exactly one of: orders (Campaign::parse_battle_orders), cheer = regiment, lead = 1|0,
        // flame = "1|0 regiment regiment ..." (burning arrows).
        if (ctx.phase != SessionPhase::Fighting) return Status::err(wrong_phase());
        if (env.payload.size() != 1) return Status::err(make_err(ErrorCode::InvalidArgument, "payload", "invalid_battle_order", ""));
        const auto& what = *env.payload.begin();
        std::vector<tactics::BattleCommand> parsed;
        if (what.first != "orders" && what.first != "cheer" && what.first != "lead" && what.first != "flame") {
            return Status::err(make_err(ErrorCode::InvalidArgument, what.first, "invalid_battle_order", ""));
        }
        if (what.first == "orders" && !Campaign::parse_battle_orders(what.second, parsed)) {
            return Status::err(make_err(ErrorCode::InvalidArgument, "orders", "invalid_battle_order", ""));
        }
        if (ctx.direct_battle) {
            Status st = ctx.direct_battle(what.first, what.second);
            if (!st.ok()) return st;
        }
    } else if (env.kind == "accept_report") {
        if (ctx.phase != SessionPhase::Report) return Status::err(wrong_phase());
        if (ctx.model_battle) {
            if (!ctx.has_battle || !ctx.battle_finished || !ctx.battle_result) return Status::err(wrong_phase());
            Status st = ctx.campaign.accept_battle(*ctx.battle_result);
            if (!st.ok()) return st;
            if (ctx.accept_report_done) {
                Status next = ctx.accept_report_done(ctx.phase);
                if (!next.ok()) return next;
            }
        } else {
            ctx.phase = SessionPhase::Finished;
        }
    } else {
        return Status::err(make_err(ErrorCode::InvalidArgument, "kind", "unknown_command", env.kind));
    }
    return Status::success();
}

}  // namespace

struct StoredReceipt {
    std::string fingerprint;
    Receipt receipt;
};

// Everything the player did during the battle, to fight it again up to the same moment after a load.
struct BattleDeed {
    std::uint32_t tick = 0;
    std::string kind, text;
};
constexpr std::uint32_t kBattleRules = 3;  // grows whenever the same orders lead to another battle

struct Session::Impl {
    std::string session_id;
    std::string scenario;
    std::string scenario_json;
    std::uint64_t seed = 42;
    LoadedBattle loaded;
    std::string variant;
    SessionPhase phase = SessionPhase::Planning;
    std::uint32_t revision = 0;
    std::int32_t season = 1;
    std::unique_ptr<tactics::Battle> battle;
    std::map<std::string, StoredReceipt> receipts;
    // Stage 4 campaign mode (campaign != nullptr). `battle` then holds the active field battle
    // built from the front pending encounter; the campaign state itself lives in `campaign`.
    bool campaign_mode = false;
    std::unique_ptr<Campaign> campaign;
    std::int32_t campaign_battle_max_ticks = 0;
    BattlePlanView plan_view;  // of the battle above
    std::vector<BattleDeed> deeds;

    foundation::Status do_deed(const std::string& kind, const std::string& text) {
        auto refuse = [](const char* key, const std::string& detail) { return foundation::Status::err(make_err(ErrorCode::ValidationFailed, "battle_order", key, detail)); };
        if (!battle || plan_view.player_side < 0) return refuse("no_orders_now", "");
        const tactics::Side side = static_cast<tactics::Side>(plan_view.player_side);
        auto own = [&](std::uint64_t token) {
            return std::any_of(plan_view.regiments.begin(), plan_view.regiments.end(), [&](const tactics::RegimentPlan& r) { return r.token == token; });
        };
        if (kind == "lead") {
            if (text != "0" && text != "1") return refuse("invalid_battle_order", text);
            return battle->let_general_lead(side, text == "1");
        }
        if (kind == "cheer") {
            for (const tactics::RegimentPlan& r : plan_view.regiments) {
                if (std::to_string(r.token) == text) return battle->cheer(side, r.token);
            }
            return refuse("not_your_regiment", text);
        }
        if (kind == "flame") {
            std::istringstream words(text);
            std::string on, word;
            std::vector<std::uint64_t> tokens;
            if (text.size() > 400 || !(words >> on) || (on != "0" && on != "1")) return refuse("invalid_battle_order", "");
            while (words >> word) {
                std::uint64_t token = 0;
                for (const tactics::RegimentPlan& r : plan_view.regiments) if (std::to_string(r.token) == word) token = r.token;
                if (token == 0) return refuse("not_your_regiment", word);
                tokens.push_back(token);
            }
            if (tokens.empty()) return refuse("invalid_battle_order", "");
            foundation::Status last = foundation::Status::success();
            std::size_t done = 0;
            for (std::uint64_t token : tokens) {  // whoever can; refused only when nobody can
                foundation::Status st = battle->burn_arrows(side, token, on == "1");
                if (st.ok()) ++done; else last = st;
            }
            return done > 0 ? foundation::Status::success() : last;
        }
        std::vector<tactics::BattleCommand> orders;
        if (kind != "orders" || !Campaign::parse_battle_orders(text, orders)) return refuse("invalid_battle_order", "");
        for (const tactics::BattleCommand& c : orders) {  // all or nothing
            if (!own(c.token)) return refuse("not_your_regiment", std::to_string(c.token));
            foundation::Status st = battle->check(c);
            if (!st.ok()) return st;
        }
        for (const tactics::BattleCommand& c : orders) {
            foundation::Status st = battle->command(c);
            if (!st.ok()) return st;
        }
        return foundation::Status::success();
    }
    foundation::Status give(const std::string& kind, const std::string& text) {
        foundation::Status st = do_deed(kind, text);
        if (st.ok()) deeds.push_back(BattleDeed{static_cast<std::uint32_t>(battle->tick()), kind, text});
        return st;
    }
    // Fights the battle again up to `tick`.
    foundation::Status replay(std::uint32_t tick) {
        std::size_t next = 0;
        while (true) {
            while (next < deeds.size() && deeds[next].tick == static_cast<std::uint32_t>(battle->tick())) {
                foundation::Status st = do_deed(deeds[next].kind, deeds[next].text);
                if (!st.ok()) return st;
                ++next;
            }
            if (static_cast<std::uint32_t>(battle->tick()) >= tick || battle->finished()) break;
            battle->step();
        }
        return next == deeds.size() ? foundation::Status::success()
                                    : foundation::Status::err(make_err(ErrorCode::InvariantFailed, "snapshot", "invalid_battle_orders", ""));
    }

    foundation::Status start_campaign_battle() {
        auto built = campaign->build_battle();
        if (!built.ok()) return foundation::Status::err(built.error());
        CampaignBattle cb = std::move(built.value());
        auto created = tactics::Battle::create(cb.spec, cb.plan_a, cb.plan_b);
        if (!created.ok()) return foundation::Status::err(created.error());
        campaign_battle_max_ticks = cb.spec.max_ticks;
        plan_view = BattlePlanView{cb.player_side, cb.enemy_array, cb.spec.field, {}, {}};
        for (const tactics::RegimentSpec& rs : cb.spec.regiments) if (rs.siege_tower) plan_view.siege_towers.push_back(rs.token);
        for (const tactics::RegimentPlan& rp : (cb.player_side == 1 ? cb.plan_b : cb.plan_a).regiments) {
            if (std::find(cb.player_regiments.begin(), cb.player_regiments.end(), rp.token) != cb.player_regiments.end()) {
                plan_view.regiments.push_back(rp);
            }
        }
        battle = std::make_unique<tactics::Battle>(std::move(created.value()));
        deeds.clear();
        return foundation::Status::success();
    }

    View view() const {
        View v;
        v.session_id = session_id;
        v.scenario = scenario;
        v.phase = phase;
        v.revision = revision;
        v.season = season;
        v.variant = variant;
        v.variants = loaded.variants;
        v.variant_descriptions = loaded.descriptions;
        v.seed = seed;
        v.battle_max_ticks = loaded.spec.max_ticks;
        if (campaign) {
            v.is_campaign = true;
            v.campaign = campaign->view();
            v.season = v.campaign.season;
            v.variant = "standard";
            v.variants = {"standard"};
            v.variant_descriptions.clear();
            v.checksum = v.campaign.checksum;
            v.battle_max_ticks = campaign_battle_max_ticks;
            if (battle) {
                v.battle_tick = battle->tick();
                v.battle_finished = battle->finished();
                v.battle_max_ticks = battle->spec().max_ticks;
                if (battle->finished()) {
                    const tactics::BattleResult& r = battle->result();
                    v.winner = r.winner;
                    v.end_reason = tactics::to_string(r.reason);
                }
            }
            return v;
        }
        if (battle) {
            v.battle_tick = battle->tick();
            v.battle_finished = battle->finished();
            if (battle->finished()) {
                const tactics::BattleResult& r = battle->result();
                v.winner = r.winner;
                v.end_reason = tactics::to_string(r.reason);
                v.checksum = r.checksum;
            }
        }
        return v;
    }

    Progress progress() const {
        Progress p;
        p.phase = phase;
        p.revision = revision;
        p.battle_max_ticks = campaign_mode ? (battle ? battle->spec().max_ticks : campaign_battle_max_ticks)
                                           : loaded.spec.max_ticks;
        if (battle) {
            p.battle_tick = battle->tick();
            p.battle_finished = battle->finished();
        }
        return p;
    }
};

Result<std::unique_ptr<Session>> Session::create(const StartSpec& spec) {
    if (spec.scenario_json.empty()) {
        return make_err(ErrorCode::InvalidArgument, "scenario_json", "missing_scenario_data", spec.scenario);
    }
    if (is_campaign_scenario(spec.scenario_json)) {
        static const std::vector<EventDef> kNoEvents;
        return create_campaign(spec, kNoEvents);
    }
    auto loaded = load_battle_fixture(spec.scenario_json, spec.seed);
    if (!loaded.ok()) return loaded.error();
    auto impl = std::make_unique<Impl>();
    impl->session_id = spec.session_id.empty() ? std::string("s1") : spec.session_id;
    impl->scenario = spec.scenario;
    impl->scenario_json = spec.scenario_json;
    impl->seed = spec.seed;
    impl->loaded = std::move(loaded.value());
    if (spec.variant.empty()) {
        impl->variant = impl->loaded.variants.front();
    } else {
        if (impl->loaded.plans_a.find(spec.variant) == impl->loaded.plans_a.end()) {
            return make_err(ErrorCode::InvalidArgument, "variant", "unknown_plan_variant", spec.variant);
        }
        impl->variant = spec.variant;
    }
    // The initial deployment is available for preview already in Planning: the battle is
    // created for the selected plan variant and rebuilt whenever set_plan changes it.
    {
        auto battle = tactics::Battle::create(impl->loaded.spec, impl->loaded.plans_a[impl->variant],
                                              impl->loaded.plans_b[impl->variant]);
        if (!battle.ok()) return battle.error();
        impl->battle = std::make_unique<tactics::Battle>(std::move(battle.value()));
    }
    return Result<std::unique_ptr<Session>>(std::unique_ptr<Session>(new Session(std::move(impl))));
}

Result<std::unique_ptr<Session>> Session::create_campaign(const StartSpec& spec, const std::vector<EventDef>& events) {
    if (spec.scenario_json.empty()) {
        return make_err(ErrorCode::InvalidArgument, "scenario_json", "missing_scenario_data", spec.scenario);
    }
    if (!is_campaign_scenario(spec.scenario_json)) {
        return make_err(ErrorCode::InvalidArgument, "scenario_json", "not_a_campaign_scenario", spec.scenario);
    }
    std::string scenario_json = spec.scenario_json;
    if (!spec.player.empty()) {
        // The choice becomes part of the scenario, so saves and restores need nothing else.
        auto parsed = content::Json::parse(scenario_json);
        if (!parsed.ok()) return parsed.error();
        content::Json root = std::move(parsed.value());
        content::Json countries = root["countries"];
        bool found = false;
        for (content::Json& c : countries.items()) {
            const bool mine = c["key"].as_string() == spec.player;
            found = found || mine;
            c.set("player", content::Json(mine));
        }
        if (!found) return make_err(ErrorCode::InvalidReference, "player", "unknown_country", spec.player);
        content::Json victory = root["victory"];
        if (victory["mode"].as_string() != "glory") {
            return make_err(ErrorCode::InvalidArgument, "player", "fixed_player", spec.scenario);  // objectives are written for one side
        }
        victory.set("player_country", content::Json(spec.player));
        root.set("countries", std::move(countries));
        root.set("victory", std::move(victory));
        scenario_json = root.dump();
    }
    if (!spec.difficulty.empty() || !spec.characters.empty()) {
        auto parsed = content::Json::parse(scenario_json);
        if (!parsed.ok()) return parsed.error();
        content::Json root = std::move(parsed.value());
        if (!spec.difficulty.empty()) root.set("difficulty", content::Json(spec.difficulty));
        if (!spec.characters.empty()) root.set("characters", content::Json(spec.characters));
        scenario_json = root.dump();
    }
    auto created = Campaign::create(scenario_json, spec.seed, events);
    if (!created.ok()) return created.error();
    auto impl = std::make_unique<Impl>();
    impl->session_id = spec.session_id.empty() ? std::string("s1") : spec.session_id;
    impl->scenario = spec.scenario;
    impl->scenario_json = std::move(scenario_json);
    impl->seed = spec.seed;
    impl->campaign_mode = true;
    impl->campaign = std::make_unique<Campaign>(std::move(created.value()));
    impl->phase = SessionPhase::Planning;
    impl->revision = 0;
    impl->season = 1;
    impl->campaign_battle_max_ticks = tactics::kMaxTicks;
    return Result<std::unique_ptr<Session>>(std::unique_ptr<Session>(new Session(std::move(impl))));
}

Result<View> Session::query() const { return impl_->view(); }

Result<Progress> Session::advance(std::uint32_t work_units) {
    Impl& s = *impl_;
    if (work_units == 0) return s.progress();
    if (s.campaign_mode) {
        if (s.phase == SessionPhase::Resolving) {
            while (work_units > 0 && s.phase == SessionPhase::Resolving) {
                // One march step may bring several encounters: all of them are fought before the season
                // moves on, whatever portions of work the caller asks for.
                if (!s.campaign->battle_ready()) {
                    Status st = s.campaign->advance_work();
                    if (!st.ok()) return st.error();
                    --work_units;
                }
                if (s.campaign->battle_ready()) {
                    if (!s.campaign->battle_involves_player()) {
                        // AI-AI encounters resolve internally without leaving Resolving (architecture §5).
                        Status b = s.start_campaign_battle();
                        if (!b.ok()) return b.error();
                        s.battle->run();
                        Status a = s.campaign->accept_battle(s.battle->result());
                        if (!a.ok()) return a.error();
                        s.battle.reset();
                        continue;
                    }
                    Status b = s.start_campaign_battle();
                    if (!b.ok()) return b.error();
                    s.phase = SessionPhase::Deployment;
                    ++s.revision;
                    break;
                }
                if (s.campaign->finished()) {
                    s.phase = SessionPhase::Finished;
                    ++s.revision;
                    break;
                }
                if (s.campaign->stage() == SeasonStage::Planning) {
                    s.phase = SessionPhase::Planning;
                    ++s.revision;
                    break;
                }
            }
            return s.progress();
        }
        if (s.phase == SessionPhase::Fighting && s.battle) {
            std::uint32_t budget = work_units;
            while (budget > 0 && !s.battle->finished()) {
                s.battle->step();
                --budget;
            }
            if (s.battle->finished() && s.phase == SessionPhase::Fighting) {
                s.phase = SessionPhase::Report;
                ++s.revision;
            }
        }
        return s.progress();
    }
    if (s.phase == SessionPhase::Resolving) {
        // Encounter is ready: the battle was created at commit_orders.
        s.phase = SessionPhase::Deployment;
        ++s.revision;
        return s.progress();
    }
    if (s.phase == SessionPhase::Fighting && s.battle) {
        std::uint32_t budget = work_units;
        while (budget > 0 && !s.battle->finished()) {
            s.battle->step();
            --budget;
        }
        if (s.battle->finished() && s.phase == SessionPhase::Fighting) {
            s.phase = SessionPhase::Report;
            ++s.revision;
        }
        return s.progress();
    }
    return s.progress();
}

Status Session::write_frame(tactics::Frame& out) const {
    if (!impl_->battle) {
        return Status::err(make_err(ErrorCode::WrongPhase, "phase", "no_battle_yet", to_string(impl_->phase)));
    }
    impl_->battle->write_frame(out);
    return Status::success();
}

Result<BattlePlanView> Session::battle_plan() const {
    if (!impl_->campaign_mode || !impl_->battle) {
        return make_err(ErrorCode::WrongPhase, "phase", "no_battle_yet", to_string(impl_->phase));
    }
    return impl_->plan_view;
}

Result<BattleOrdersView> Session::battle_orders() const {
    const Impl& s = *impl_;
    if (!s.campaign_mode || !s.battle || s.plan_view.player_side < 0) {
        return make_err(ErrorCode::WrongPhase, "phase", "no_battle_yet", to_string(s.phase));
    }
    BattleOrdersView v;
    const tactics::Side side = static_cast<tactics::Side>(s.plan_view.player_side);
    v.open = s.phase == SessionPhase::Fighting && s.battle->spec().extended && !s.battle->finished();
    v.general_leads = s.battle->led_by_general(side);
    v.cheers = s.battle->cheers_left(side);
    for (std::size_t i = 0; i < s.battle->unit_count(); ++i) {
        tactics::OrderView o = s.battle->order_view(i);
        for (const tactics::RegimentPlan& r : s.plan_view.regiments) {
            if (r.token == o.token) {
                v.regiments.push_back(std::move(o));
                break;
            }
        }
    }
    return v;
}

const tactics::BattleResult* Session::battle_result() const { return impl_->battle ? &impl_->battle->result() : nullptr; }

Result<Receipt> Session::submit(const CommandEnvelope& env) {
    Impl& s = *impl_;
    if (!env.session_id.empty() && env.session_id != s.session_id) {
        return make_err(ErrorCode::StaleRevision, "session_id", "unknown_session", env.session_id);
    }
    if (env.request_id.empty()) {
        return make_err(ErrorCode::InvalidArgument, "request_id", "missing_request_id", "");
    }
    const std::string fingerprint = payload_fingerprint(env);
    // Idempotency: an identical repeated request returns the stored receipt without bumping the revision.
    auto it = s.receipts.find(env.request_id);
    if (it != s.receipts.end()) {
        if (it->second.fingerprint == fingerprint) {
            Receipt r = it->second.receipt;
            r.duplicate = true;
            return r;
        }
        return make_err(ErrorCode::RequestConflict, "request_id", "request_conflict",
                        "request_id " + env.request_id + " was used with a different body");
    }
    if (env.expected_revision != s.revision) {
        return make_err(ErrorCode::StaleRevision, "expected_revision", "stale_revision",
                        "expected " + std::to_string(env.expected_revision) + ", current " + std::to_string(s.revision));
    }

    auto wrong_phase = [&]() {
        return make_err(ErrorCode::WrongPhase, "kind", "wrong_phase",
                        env.kind + " is not allowed in phase " + to_string(s.phase));
    };

    if (s.campaign_mode) {
        CampaignCommandContext ctx(*s.campaign, s.phase);
        ctx.model_battle = true;
        ctx.has_battle = s.battle != nullptr;
        ctx.battle_finished = s.battle != nullptr && s.battle->finished();
        if (s.battle) ctx.battle_result = &s.battle->result();
        ctx.rebuild_battle = [&]() -> Status { return s.start_campaign_battle(); };
        ctx.direct_battle = [&](const std::string& kind, const std::string& text) -> Status { return s.give(kind, text); };
        ctx.accept_report_done = [&](SessionPhase& phase) -> Status {
            s.battle.reset();
            if (s.campaign->finished()) {
                phase = SessionPhase::Finished;
            } else if (s.campaign->battle_ready() && s.campaign->battle_involves_player()) {
                Status b = s.start_campaign_battle();
                if (!b.ok()) return b;
                phase = SessionPhase::Deployment;
            } else {
                phase = SessionPhase::Resolving;
            }
            return Status::success();
        };
        Status st = apply_campaign_command(env, ctx);
        if (!st.ok()) return st.error();
        ++s.revision;
        Receipt receipt;
        receipt.request_id = env.request_id;
        receipt.kind = env.kind;
        receipt.revision = s.revision;
        receipt.phase = s.phase;
        receipt.duplicate = false;
        s.receipts[env.request_id] = StoredReceipt{fingerprint, receipt};
        return receipt;
    }

    if (env.kind == "set_plan") {
        if (s.phase != SessionPhase::Planning) return wrong_phase();
        auto pv = env.payload.find("variant");
        if (pv == env.payload.end()) return make_err(ErrorCode::InvalidArgument, "variant", "missing_variant", "");
        if (s.loaded.plans_a.find(pv->second) == s.loaded.plans_a.end()) {
            return make_err(ErrorCode::InvalidReference, "variant", "unknown_plan_variant", pv->second);
        }
        // The variant changes only together with its battle: a failed rebuild leaves both as they were.
        auto rebuilt = tactics::Battle::create(s.loaded.spec, s.loaded.plans_a[pv->second], s.loaded.plans_b[pv->second]);
        if (!rebuilt.ok()) return rebuilt.error();
        s.variant = pv->second;
        s.battle = std::make_unique<tactics::Battle>(std::move(rebuilt.value()));
    } else if (env.kind == "commit_orders") {
        if (s.phase != SessionPhase::Planning) return wrong_phase();
        // Rebuild from tick 0 of the frozen plan so the encounter starts clean.
        auto created = tactics::Battle::create(s.loaded.spec, s.loaded.plans_a[s.variant], s.loaded.plans_b[s.variant]);
        if (!created.ok()) return created.error();
        s.battle = std::make_unique<tactics::Battle>(std::move(created.value()));
        s.phase = SessionPhase::Resolving;
    } else if (env.kind == "commit_plan" || env.kind == "auto_battle") {
        if (s.phase != SessionPhase::Deployment || !s.battle) return wrong_phase();
        s.phase = SessionPhase::Fighting;
    } else if (env.kind == "accept_report") {
        if (s.phase != SessionPhase::Report || !s.battle || !s.battle->finished()) return wrong_phase();
        s.phase = SessionPhase::Finished;
    } else {
        return make_err(ErrorCode::InvalidArgument, "kind", "unknown_command", env.kind);
    }

    ++s.revision;
    Receipt receipt;
    receipt.request_id = env.request_id;
    receipt.kind = env.kind;
    receipt.revision = s.revision;
    receipt.phase = s.phase;
    receipt.duplicate = false;
    s.receipts[env.request_id] = StoredReceipt{fingerprint, receipt};
    return receipt;
}

Result<Forecast> Session::preview(const std::vector<CommandEnvelope>& drafts) const {
    const Impl& s = *impl_;
    Forecast f;
    f.phase = s.phase;
    f.revision = s.revision;
    f.variant = s.variant;
    if (s.campaign_mode) {
        f.variant = "standard";
        auto cloned = s.campaign->clone();
        if (!cloned.ok()) return cloned.error();
        Campaign scratch = std::move(cloned.value());
        CampaignCommandContext ctx(scratch, f.phase);
        ctx.model_battle = false;  // battle-backed phases validate the phase only
        for (const CommandEnvelope& env : drafts) {
            auto fail = [&](Error e) {
                f.ok = false;
                f.error = std::move(e);
                return Result<Forecast>(f);
            };
            if (!env.session_id.empty() && env.session_id != s.session_id) {
                return fail(make_err(ErrorCode::StaleRevision, "session_id", "unknown_session", env.session_id));
            }
            if (env.request_id.empty()) return fail(make_err(ErrorCode::InvalidArgument, "request_id", "missing_request_id", ""));
            if (env.expected_revision != f.revision) {
                return fail(make_err(ErrorCode::StaleRevision, "expected_revision", "stale_revision",
                                     "expected " + std::to_string(env.expected_revision) + ", current " + std::to_string(f.revision)));
            }
            Status st = apply_campaign_command(env, ctx);
            if (!st.ok()) return fail(st.error());
            ++f.revision;
        }
        return Result<Forecast>(f);
    }
    for (const CommandEnvelope& env : drafts) {
        auto fail = [&](Error e) {
            f.ok = false;
            f.error = std::move(e);
            return Result<Forecast>(f);
        };
        if (!env.session_id.empty() && env.session_id != s.session_id) {
            return fail(make_err(ErrorCode::StaleRevision, "session_id", "unknown_session", env.session_id));
        }
        if (env.request_id.empty()) {
            return fail(make_err(ErrorCode::InvalidArgument, "request_id", "missing_request_id", ""));
        }
        if (env.expected_revision != f.revision) {
            return fail(make_err(ErrorCode::StaleRevision, "expected_revision", "stale_revision",
                                 "expected " + std::to_string(env.expected_revision) + ", current " +
                                     std::to_string(f.revision)));
        }
        auto wrong_phase = [&]() {
            return fail(make_err(ErrorCode::WrongPhase, "kind", "wrong_phase",
                                 env.kind + " is not allowed in phase " + to_string(f.phase)));
        };
        if (env.kind == "set_plan") {
            if (f.phase != SessionPhase::Planning) return wrong_phase();
            auto pv = env.payload.find("variant");
            if (pv == env.payload.end()) return fail(make_err(ErrorCode::InvalidArgument, "variant", "missing_variant", ""));
            if (s.loaded.plans_a.find(pv->second) == s.loaded.plans_a.end()) {
                return fail(make_err(ErrorCode::InvalidReference, "variant", "unknown_plan_variant", pv->second));
            }
            f.variant = pv->second;
        } else if (env.kind == "commit_orders") {
            if (f.phase != SessionPhase::Planning) return wrong_phase();
            f.phase = SessionPhase::Resolving;
        } else if (env.kind == "commit_plan" || env.kind == "auto_battle") {
            if (f.phase != SessionPhase::Deployment) return wrong_phase();
            f.phase = SessionPhase::Fighting;
        } else if (env.kind == "accept_report") {
            if (f.phase != SessionPhase::Report) return wrong_phase();
            f.phase = SessionPhase::Finished;
        } else {
            return fail(make_err(ErrorCode::InvalidArgument, "kind", "unknown_command", env.kind));
        }
        ++f.revision;
    }
    return Result<Forecast>(f);
}

namespace {

constexpr std::uint32_t kMetaSection = 1;
constexpr std::uint32_t kScenarioSection = 2;
constexpr std::uint32_t kReceiptsSection = 3;
constexpr std::uint32_t kCampaignSection = 4;
constexpr std::uint32_t kBattleSection = 5;

void put_u8(std::vector<std::uint8_t>& out, std::uint8_t v) { out.push_back(v); }
void put_u32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}
void put_u64(std::vector<std::uint8_t>& out, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}
void put_str(std::vector<std::uint8_t>& out, const std::string& s) {
    put_u32(out, static_cast<std::uint32_t>(s.size()));
    out.insert(out.end(), s.begin(), s.end());
}

struct Cursor {
    const std::uint8_t* p = nullptr;
    const std::uint8_t* end = nullptr;
    bool u8(std::uint8_t& v) {
        if (end - p < 1) return false;
        v = *p++;
        return true;
    }
    bool u32(std::uint32_t& v) {
        if (end - p < 4) return false;
        v = 0;
        for (int i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(p[i]) << (8 * i);
        p += 4;
        return true;
    }
    bool u64(std::uint64_t& v) {
        if (end - p < 8) return false;
        v = 0;
        for (int i = 0; i < 8; ++i) v |= static_cast<std::uint64_t>(p[i]) << (8 * i);
        p += 8;
        return true;
    }
    bool str(std::string& v) {
        std::uint32_t n = 0;
        if (!u32(n) || static_cast<std::size_t>(end - p) < n) return false;
        v.assign(reinterpret_cast<const char*>(p), n);
        p += n;
        return true;
    }
    bool done() const { return p == end; }
};

}  // namespace

Result<std::vector<std::uint8_t>> Session::snapshot() const {
    const Impl& s = *impl_;
    persistence::SaveWriter writer;

    std::vector<std::uint8_t> meta;
    put_u32(meta, s.campaign_mode ? 2 : 1);  // snapshot format version (1 battle, 2 campaign)
    put_u64(meta, s.seed);
    put_u32(meta, s.campaign_mode ? s.campaign->season() : s.season);
    put_u8(meta, static_cast<std::uint8_t>(s.phase));
    put_u32(meta, s.revision);
    put_u32(meta, s.battle ? static_cast<std::uint32_t>(s.battle->tick()) : 0u);
    put_str(meta, s.campaign_mode ? std::string() : s.variant);
    put_str(meta, s.scenario);
    writer.add_section(kMetaSection, 1, std::move(meta));

    writer.add_section(kScenarioSection, 1, std::vector<std::uint8_t>(s.scenario_json.begin(), s.scenario_json.end()));
    if (s.campaign_mode) {
        writer.add_section(kCampaignSection, 2, s.campaign->encode_state());
        if (s.battle) {
            std::vector<std::uint8_t> fought;
            put_u32(fought, kBattleRules);
            put_u32(fought, static_cast<std::uint32_t>(s.deeds.size()));
            for (const BattleDeed& d : s.deeds) {
                put_u32(fought, d.tick);
                put_str(fought, d.kind);
                put_str(fought, d.text);
            }
            writer.add_section(kBattleSection, 1, std::move(fought));
        }
    }

    std::vector<std::uint8_t> receipts;
    put_u32(receipts, static_cast<std::uint32_t>(s.receipts.size()));
    for (const auto& kv : s.receipts) {
        put_str(receipts, kv.first);
        put_str(receipts, kv.second.fingerprint);
        put_str(receipts, kv.second.receipt.kind);
        put_u32(receipts, kv.second.receipt.revision);
        put_u8(receipts, static_cast<std::uint8_t>(kv.second.receipt.phase));
    }
    writer.add_section(kReceiptsSection, 1, std::move(receipts));
    return writer.finish();
}

Result<std::unique_ptr<Session>> Session::restore(const std::vector<std::uint8_t>& image,
                                                  const std::string& new_session_id) {
    auto opened = persistence::SaveReader::open(image);
    if (!opened.ok()) return opened.error();
    const persistence::SaveReader& reader = opened.value();
    const auto* meta_sec = reader.find(kMetaSection);
    const auto* scenario_sec = reader.find(kScenarioSection);
    const auto* receipts_sec = reader.find(kReceiptsSection);
    if (!meta_sec || !scenario_sec || !receipts_sec) {
        return make_err(ErrorCode::InvalidArgument, "snapshot", "missing_section", "meta/scenario/receipts required");
    }

    Cursor mc{meta_sec->data, meta_sec->data + meta_sec->size};
    std::uint32_t format = 0;
    std::uint64_t seed = 0;
    std::uint32_t season = 1, revision = 0, battle_tick = 0;
    std::uint8_t phase_raw = 0;
    std::string variant, scenario;
    if (!mc.u32(format) || format != 1 || !mc.u64(seed) || !mc.u32(season) || !mc.u8(phase_raw) ||
        !mc.u32(revision) || !mc.u32(battle_tick) || !mc.str(variant) || !mc.str(scenario) || !mc.done() ||
        phase_raw > static_cast<std::uint8_t>(SessionPhase::Finished)) {
        return make_err(ErrorCode::InvalidArgument, "snapshot", "invalid_meta", "corrupted meta section");
    }

    StartSpec spec;
    spec.session_id = new_session_id;
    spec.scenario = scenario;
    spec.scenario_json.assign(reinterpret_cast<const char*>(scenario_sec->data), scenario_sec->size);
    spec.variant = variant;
    spec.seed = seed;
    auto created = create(spec);
    if (!created.ok()) return created.error();
    Impl& s = *created.value()->impl_;

    // Deterministic fast-forward of the battle to the stored tick.
    if (s.battle) {
        while (static_cast<std::uint32_t>(s.battle->tick()) < battle_tick && !s.battle->finished()) s.battle->step();
        if (static_cast<std::uint32_t>(s.battle->tick()) != battle_tick) {
            return make_err(ErrorCode::InvariantFailed, "snapshot", "battle_tick_mismatch",
                            "restored battle reached tick " + std::to_string(s.battle->tick()) + ", expected " +
                                std::to_string(battle_tick));
        }
    }
    const SessionPhase phase = static_cast<SessionPhase>(phase_raw);
    if ((phase == SessionPhase::Report || phase == SessionPhase::Finished) && (!s.battle || !s.battle->finished())) {
        return make_err(ErrorCode::InvariantFailed, "snapshot", "battle_not_finished", to_string(phase));
    }
    // Before Fighting the battle has not started: a later tick means the image is inconsistent.
    if (phase < SessionPhase::Fighting && battle_tick != 0) {
        return make_err(ErrorCode::InvariantFailed, "snapshot", "battle_started_early", to_string(phase));
    }
    s.phase = phase;
    s.revision = revision;
    s.season = season;

    Cursor rc{receipts_sec->data, receipts_sec->data + receipts_sec->size};
    std::uint32_t count = 0;
    if (!rc.u32(count) || count > 100000) {
        return make_err(ErrorCode::InvalidArgument, "snapshot", "invalid_receipts", "receipts section");
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        std::string id, fingerprint, kind;
        std::uint32_t rec_revision = 0;
        std::uint8_t rec_phase = 0;
        if (!rc.str(id) || !rc.str(fingerprint) || !rc.str(kind) || !rc.u32(rec_revision) || !rc.u8(rec_phase)) {
            return make_err(ErrorCode::InvalidArgument, "snapshot", "invalid_receipts", "truncated receipt");
        }
        if (rec_phase > static_cast<std::uint8_t>(SessionPhase::Finished) || rec_revision > revision) {
            return make_err(ErrorCode::InvalidArgument, "snapshot", "invalid_receipts", "receipt " + id);
        }
        Receipt r;
        r.request_id = id;
        r.kind = kind;
        r.revision = rec_revision;
        r.phase = static_cast<SessionPhase>(rec_phase);
        r.duplicate = false;
        s.receipts[id] = StoredReceipt{fingerprint, r};
    }
    if (!rc.done()) return make_err(ErrorCode::InvalidArgument, "snapshot", "invalid_receipts", "trailing bytes");
    return created;
}

Result<std::unique_ptr<Session>> Session::restore_campaign(const std::vector<std::uint8_t>& image,
                                                           const std::string& new_session_id,
                                                           const std::vector<EventDef>& events) {
    auto opened = persistence::SaveReader::open(image);
    if (!opened.ok()) return opened.error();
    const persistence::SaveReader& reader = opened.value();
    const auto* meta_sec = reader.find(kMetaSection);
    const auto* scenario_sec = reader.find(kScenarioSection);
    const auto* receipts_sec = reader.find(kReceiptsSection);
    const auto* campaign_sec = reader.find(kCampaignSection);
    if (!meta_sec || !scenario_sec || !receipts_sec || !campaign_sec) {
        return make_err(ErrorCode::InvalidArgument, "snapshot", "missing_section", "meta/scenario/receipts/campaign required");
    }
    if (campaign_sec->version != 2) {
        return make_err(ErrorCode::InvalidArgument, "snapshot", "unsupported_campaign_section", std::to_string(campaign_sec->version));
    }
    Cursor mc{meta_sec->data, meta_sec->data + meta_sec->size};
    std::uint32_t format = 0;
    std::uint64_t seed = 0;
    std::uint32_t season = 1, revision = 0, battle_tick = 0;
    std::uint8_t phase_raw = 0;
    std::string variant, scenario;
    if (!mc.u32(format) || format != 2 || !mc.u64(seed) || !mc.u32(season) || !mc.u8(phase_raw) ||
        !mc.u32(revision) || !mc.u32(battle_tick) || !mc.str(variant) || !mc.str(scenario) || !mc.done() ||
        phase_raw > static_cast<std::uint8_t>(SessionPhase::Finished)) {
        return make_err(ErrorCode::InvalidArgument, "snapshot", "invalid_meta", "corrupted campaign meta section");
    }
    const std::string scenario_json(reinterpret_cast<const char*>(scenario_sec->data), scenario_sec->size);
    std::vector<std::uint8_t> state(campaign_sec->data, campaign_sec->data + campaign_sec->size);
    auto decoded = Campaign::decode_state(scenario_json, seed, events, state);
    if (!decoded.ok()) return decoded.error();
    auto impl = std::make_unique<Impl>();
    impl->campaign_mode = true;
    impl->session_id = new_session_id;
    impl->scenario = scenario;
    impl->scenario_json = scenario_json;
    impl->seed = seed;
    impl->campaign = std::make_unique<Campaign>(std::move(decoded.value()));
    impl->phase = static_cast<SessionPhase>(phase_raw);
    impl->revision = revision;
    impl->season = static_cast<std::int32_t>(season);
    impl->campaign_battle_max_ticks = tactics::kMaxTicks;

    const CampaignView cv = impl->campaign->view();
    if (cv.season != season) {
        return make_err(ErrorCode::InvariantFailed, "snapshot", "season_mismatch",
                        "meta " + std::to_string(season) + ", campaign " + std::to_string(cv.season));
    }
    // A battle saved under other battle rules cannot be fought again to the same moment: it begins anew.
    std::vector<BattleDeed> deeds;
    if (impl->phase == SessionPhase::Fighting || impl->phase == SessionPhase::Report) {
        const auto* sec = reader.find(kBattleSection);
        std::uint32_t rules = 0, count = 0;
        if (sec) {
            Cursor bc{sec->data, sec->data + sec->size};
            if (!bc.u32(rules) || !bc.u32(count) || count > 100000) return make_err(ErrorCode::InvalidArgument, "snapshot", "invalid_battle_orders", "");
            for (std::uint32_t i = 0; i < count && rules == kBattleRules; ++i) {
                BattleDeed d;
                if (!bc.u32(d.tick) || !bc.str(d.kind) || !bc.str(d.text) || d.tick > battle_tick) {
                    return make_err(ErrorCode::InvalidArgument, "snapshot", "invalid_battle_orders", std::to_string(i));
                }
                deeds.push_back(std::move(d));
            }
            if (rules == kBattleRules && !bc.done()) return make_err(ErrorCode::InvalidArgument, "snapshot", "invalid_battle_orders", "trailing bytes");
        }
        if (rules != kBattleRules) {
            impl->phase = SessionPhase::Deployment;
            battle_tick = 0;
        }
    }
    const SessionPhase phase = impl->phase;
    if (phase == SessionPhase::Deployment || phase == SessionPhase::Fighting || phase == SessionPhase::Report) {
        if (!impl->campaign->battle_ready()) {
            return make_err(ErrorCode::InvariantFailed, "snapshot", "missing_pending_battle", to_string(phase));
        }
        Status b = impl->start_campaign_battle();
        if (!b.ok()) return b.error();
        impl->deeds = std::move(deeds);
        Status again = impl->replay(battle_tick);
        if (!again.ok()) return again.error();
        if (static_cast<std::uint32_t>(impl->battle->tick()) != battle_tick) {
            return make_err(ErrorCode::InvariantFailed, "snapshot", "battle_tick_mismatch",
                            "restored battle reached tick " + std::to_string(impl->battle->tick()) + ", expected " +
                                std::to_string(battle_tick));
        }
        if (phase == SessionPhase::Deployment && battle_tick != 0) {
            return make_err(ErrorCode::InvariantFailed, "snapshot", "battle_started_early", "deployment");
        }
        if (phase == SessionPhase::Fighting && impl->battle->finished()) {
            return make_err(ErrorCode::InvariantFailed, "snapshot", "battle_already_finished", "fighting");
        }
        if (phase == SessionPhase::Report && !impl->battle->finished()) {
            return make_err(ErrorCode::InvariantFailed, "snapshot", "battle_not_finished", "report");
        }
    } else {
        if (battle_tick != 0) {
            return make_err(ErrorCode::InvariantFailed, "snapshot", "battle_started_early", to_string(phase));
        }
        if (phase == SessionPhase::Planning && (cv.stage != SeasonStage::Planning || cv.finished)) {
            return make_err(ErrorCode::InvariantFailed, "snapshot", "invalid_phase_state", "planning");
        }
        if (phase == SessionPhase::Resolving && (cv.stage == SeasonStage::Planning || cv.finished)) {
            return make_err(ErrorCode::InvariantFailed, "snapshot", "invalid_phase_state", "resolving");
        }
        if (phase == SessionPhase::Finished && !cv.finished) {
            return make_err(ErrorCode::InvariantFailed, "snapshot", "invalid_phase_state", "finished");
        }
    }

    Cursor rc{receipts_sec->data, receipts_sec->data + receipts_sec->size};
    std::uint32_t count = 0;
    if (!rc.u32(count) || count > 100000) {
        return make_err(ErrorCode::InvalidArgument, "snapshot", "invalid_receipts", "receipts section");
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        std::string id, fingerprint, kind;
        std::uint32_t rec_revision = 0;
        std::uint8_t rec_phase = 0;
        if (!rc.str(id) || !rc.str(fingerprint) || !rc.str(kind) || !rc.u32(rec_revision) || !rc.u8(rec_phase)) {
            return make_err(ErrorCode::InvalidArgument, "snapshot", "invalid_receipts", "truncated receipt");
        }
        if (rec_phase > static_cast<std::uint8_t>(SessionPhase::Finished) || rec_revision > revision) {
            return make_err(ErrorCode::InvalidArgument, "snapshot", "invalid_receipts", "receipt " + id);
        }
        Receipt r;
        r.request_id = id;
        r.kind = kind;
        r.revision = rec_revision;
        r.phase = static_cast<SessionPhase>(rec_phase);
        r.duplicate = false;
        impl->receipts[id] = StoredReceipt{fingerprint, r};
    }
    if (!rc.done()) return make_err(ErrorCode::InvalidArgument, "snapshot", "invalid_receipts", "trailing bytes");
    return Result<std::unique_ptr<Session>>(std::unique_ptr<Session>(new Session(std::move(impl))));
}

const std::string& Session::session_id() const { return impl_->session_id; }
Session::Session(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Session::Session(Session&&) noexcept = default;
Session& Session::operator=(Session&&) noexcept = default;
Session::~Session() = default;

}  // namespace sim::imperium
