// Campaign scenario loader (small campaign, stage 4): parses the self-contained scenario JSON
// (countries, provinces, armies, unit types, victory rules), opens Ledger accounts and starts
// season 1 in Planning (P0/P1).

#include <algorithm>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "campaign/campaign_internal.hpp"
#include "content/json.hpp"
#include "foundation/result.hpp"

namespace sim::imperium {

using content::Json;
using foundation::Error;
using foundation::ErrorCode;
using foundation::Result;

namespace {

Error err(const std::string& field, const std::string& key, const std::string& detail = {}) {
    return foundation::make_error(ErrorCode::ValidationFailed, field, key, detail);
}

bool read_int(const Json& obj, const char* name, std::int64_t lo, std::int64_t hi, std::int64_t& out);

// What makes a great house more than its interest: gifts, claims, temper, an old dream. The city of
// their fathers and the places they dream of are looked up later, when the map has been read.
Error read_house(const Json& o, const CampaignRealm& realm, const CampaignPolitics& politics, const std::string& ptr, CampaignHouse& h) {
    std::int64_t v = 0;
    std::size_t found = 0;
    for (int i = 0; i < kRealmEffectCount; ++i) {
        const char* name = realm_effect_name(i);
        if (!o["perk"].contains(name)) continue;
        if (!read_int(o["perk"], name, -1000, 1000, v)) return err(ptr + "/perk/" + name, "out_of_range", "");
        h.perk[static_cast<std::size_t>(i)] = static_cast<std::int32_t>(v);
        ++found;
    }
    if (o["perk"].is_object() && found != o["perk"].size()) return err(ptr + "/perk", "unknown_effect", "");
    if (o.contains("office") && (!office_from(o["office"].as_string(), h.claim) || h.claim == Office::Ruler)) return err(ptr + "/office", "unknown_office", o["office"].as_string());
    if (o.contains("skill") && (h.lean = skill_from(o["skill"].as_string())) < 0) return err(ptr + "/skill", "unknown_skill", o["skill"].as_string());
    if (o.contains("trait")) {
        h.temper = o["trait"].as_string();
        const PolTrait* t = politics.trait(h.temper);
        if (!t || !t->on.empty() || t->gift.given) return err(ptr + "/trait", "unknown_trait", h.temper);
    }
    if (o.contains("dream")) {
        const Json& dj = o["dream"];
        h.dreams = true;
        h.dream.key = h.key;
        h.dream.type = dj["type"].as_string();
        h.dream.param = dj["param"].is_string() ? dj["param"].as_string() : "";
        for (std::size_t i = 0; i < dj["list"].size(); ++i) h.dream.list.push_back(dj["list"][i].as_string());
        h.dream.count = static_cast<std::int32_t>(dj["count"].as_int(static_cast<std::int64_t>(std::max<std::size_t>(1, h.dream.list.size()))));
        static const char* const kDreams[] = {"build", "own", "cities", "capitals", "flourishing", "great_works", "reforms", "trades", "alliances", "victories", "treasury", "piety", "concord"};
        bool known = false;
        for (const char* k : kDreams) known = known || h.dream.type == k;
        if (!known) return err(ptr + "/dream/type", "unknown_goal", h.dream.type);
        if (h.dream.type == "build" && !realm.chain(h.dream.param)) return err(ptr + "/dream/param", "unknown_building", h.dream.param);
        if ((h.dream.type == "own") == h.dream.list.empty() || h.dream.count < 1) return err(ptr + "/dream", "out_of_range", "list/count");
        auto give = [&](PolOut k, std::int32_t x) { h.dream.reward[static_cast<std::size_t>(k)] = x; };
        give(PolOut::Favour, 30);
        give(PolOut::Concord, 6);
        give(PolOut::Glory, 8);
        give(PolOut::HouseInfluence, 5);
    }
    return Error{};
}

bool read_int(const Json& obj, const char* name, std::int64_t lo, std::int64_t hi, std::int64_t& out) {
    const Json* v = obj.find(name);
    if (v == nullptr || !v->is_int()) return false;
    out = v->as_int();
    return out >= lo && out <= hi;
}

bool parse_traits(const Json& arr, std::uint32_t& out, std::string& bad) {
    out = 0;
    if (arr.is_null()) return true;
    if (!arr.is_array()) { bad = "traits must be an array"; return false; }
    for (std::size_t i = 0; i < arr.size(); ++i) {
        if (!arr[i].is_string()) { bad = "trait must be a string"; return false; }
        const std::string t = arr[i].as_string();
        if (t == "spearmen") out |= tactics::kTraitSpearmen;
        else if (t == "cavalry") out |= tactics::kTraitCavalry;
        else if (t == "ranged") out |= tactics::kTraitRanged;
        else if (t == "roman_reserve_morale") out |= tactics::kTraitRomanReserveMorale;
        else if (t == "samnite_hill_speed") out |= tactics::kTraitSamniteHillSpeed;
        else if (t == "shock_cavalry") { /* a name only: the charge is a number of the unit */ }
        else if (t == "pike") out |= tactics::kTraitPike;
        else if (t == "skirmisher") out |= tactics::kTraitSkirmisher;
        else if (t == "elephant") out |= tactics::kTraitElephant;
        else if (t == "chariot") out |= tactics::kTraitChariot;
        else if (t == "dogs") out |= tactics::kTraitDogs;
        else if (t == "guard") out |= tactics::kTraitGuard;
        else if (t == "artillery") out |= tactics::kTraitArtillery;
        else { bad = t; return false; }
    }
    return true;
}

bool valid_terrain(const std::string& t) {
    return t == "plains" || t == "forest" || t == "hills" || t == "mountains";
}

bool valid_building(const std::string& b) {
    return b == "farm" || b == "market" || b == "barracks" || b == "walls" || b == "temple";
}

}  // namespace

Result<Campaign> Campaign::create(const std::string& scenario_json, std::uint64_t seed,
                                  const std::vector<EventDef>& events) {
    auto parsed = Json::parse(scenario_json);
    if (!parsed.ok()) return parsed.error();
    const Json& j = parsed.value();
    if (!j.is_object() || j["format"].as_string() != "imperium_campaign/1") {
        return err("/format", "unsupported_format", "expected imperium_campaign/1");
    }

    auto impl = std::make_unique<Impl>();
    impl->seed = seed;
    impl->events = events;
    std::sort(impl->events.begin(), impl->events.end(), [](const EventDef& a, const EventDef& b) { return a.key < b.key; });

    // --- unit types (inline battle statistics; mirrors content/base definitions) ---
    const Json& ut = j["unit_types"];
    if (!ut.is_object() || ut.members().empty()) return err("/unit_types", "expected_object", "unit_types");
    for (const auto& kv : ut.members()) {
        const std::string& key = kv.first;
        const Json& u = kv.second;
        const std::string ptr = "/unit_types/" + key;
        if (!u.is_object()) return err(ptr, "expected_object", "");
        CampaignUnitType t;
        t.key = key;
        std::int64_t v = 0;
        if (!read_int(u, "men", 1, 10000, v)) return err(ptr + "/men", "out_of_range", "1..10000");
        t.men = static_cast<std::int32_t>(v);
        if (!read_int(u, "attack_milli", 1, 1000000, v)) return err(ptr + "/attack_milli", "out_of_range", "1..1000000");
        t.attack_milli = v;
        if (!read_int(u, "defense_milli", 1, 1000000, v)) return err(ptr + "/defense_milli", "out_of_range", "1..1000000");
        t.defense_milli = v;
        if (!read_int(u, "start_morale_milli", 1, 100000, v)) return err(ptr + "/start_morale_milli", "out_of_range", "1..100000");
        t.start_morale_milli = v;
        if (!read_int(u, "speed_mm_per_tick", 1, 100000, v)) return err(ptr + "/speed_mm_per_tick", "out_of_range", "1..100000");
        t.speed_mm_per_tick = static_cast<std::int32_t>(v);
        if (!read_int(u, "cost_gold_milli", 0, 100000000, v)) return err(ptr + "/cost_gold_milli", "out_of_range", "");
        t.cost_gold_milli = v;
        if (!read_int(u, "upkeep_gold_milli", 1, 100000000, v)) return err(ptr + "/upkeep_gold_milli", "out_of_range", "");
        t.upkeep_gold_milli = v;
        if (!read_int(u, "grain_milli", 1, 100000000, v)) return err(ptr + "/grain_milli", "out_of_range", "");
        t.grain_milli = v;
        if (!u["tactics_role"].is_string()) return err(ptr + "/tactics_role", "expected_string", "");
        t.tactics_role = u["tactics_role"].as_string();
        static const char* const kRoles[] = {"", "spearmen", "swordsmen", "slingers", "light_cavalry", "light_infantry", "heavy_infantry", "pikemen",
                                             "archers", "javelins", "heavy_cavalry", "horse_archers", "elephants", "chariots", "dogs", "guard",
                                             "engineers", "ballista"};
        bool role_ok = false;
        for (const char* r : kRoles) role_ok = role_ok || t.tactics_role == r;
        if (!role_ok) return err(ptr + "/tactics_role", "unknown_tactics_role", t.tactics_role);
        std::string bad;
        if (!parse_traits(u["traits"], t.traits, bad)) return err(ptr + "/traits", "unknown_trait", bad);
        if (u.contains("volley") && u["volley"].is_object()) {
            const Json& vj = u["volley"];
            std::int64_t range = 0, power = 0, volleys = 0, interval = 0;
            if (!read_int(vj, "range_mm", 1, 100000000, range) || !read_int(vj, "power_milli", 1, 1000000, power) ||
                !read_int(vj, "volleys", 1, 1000, volleys) || !read_int(vj, "interval_ticks", 1, 10000, interval)) {
                return err(ptr + "/volley", "invalid_volley", "");
            }
            t.volley.enabled = true;
            t.volley.range_mm = range;
            t.volley.power_milli = power;
            t.volley.volleys = static_cast<std::int32_t>(volleys);
            t.volley.interval_ticks = static_cast<std::int32_t>(interval);
            if (vj.contains("fire")) {
                if (!vj["fire"].is_bool()) return err(ptr + "/volley/fire", "expected_bool", "");
                t.volley.fire = vj["fire"].as_bool();
            }
        }
        const auto quality = [&](const char* name, std::int64_t lo, std::int64_t hi, auto& out) {
            std::int64_t x = 0;
            if (!u.contains(name)) return true;
            if (!read_int(u, name, lo, hi, x)) return false;
            out = static_cast<std::remove_reference_t<decltype(out)>>(x);
            return true;
        };
        for (const auto& [name, ok] : {std::pair<const char*, bool>{"armour_milli", quality("armour_milli", 0, 100000, t.armour_milli)},
                                       {"pierce_milli", quality("pierce_milli", 0, 100000, t.pierce_milli)},
                                       {"charge_pct", quality("charge_pct", 0, 300, t.charge_pct)},
                                       {"mass", quality("mass", 0, 1000, t.mass)},
                                       {"discipline", quality("discipline", 0, 100, t.discipline)},
                                       {"stamina", quality("stamina", 50, 200, t.stamina)},
                                       {"agility", quality("agility", 50, 200, t.agility)},
                                       {"rough_pct", quality("rough_pct", -50, 50, t.rough_pct)},
                                       {"siege", quality("siege", 0, 5, t.siege)},
                                       {"seasons", quality("seasons", 1, 8, t.seasons)},
                                       {"experience", quality("experience", 0, 100, t.experience)}}) {
            if (!ok) return err(ptr + "/" + name, "out_of_range", "");
        }
        if (u.contains("needs")) {
            const Json& nj = u["needs"];
            if (!nj.is_object()) return err(ptr + "/needs", "expected_object", "");
            t.needs = true;
            const auto text = [](const Json& v) { return v.is_string() ? v.as_string() : std::string(); };
            for (std::size_t i = 0; i < nj["cultures"].size(); ++i) t.cultures.push_back(nj["cultures"][i].as_string());
            for (std::size_t i = 0; i < nj["countries"].size(); ++i) t.countries.push_back(nj["countries"][i].as_string());
            for (std::size_t i = 0; i < nj["regions"].size(); ++i) t.regions.push_back(nj["regions"][i].as_string());
            t.need_building = text(nj["building"]);
            t.need_level = static_cast<std::int32_t>(nj["level"].as_int(1));
            t.need_reform = text(nj["reform"]);
            t.need_goods = text(nj["goods"]);
            t.via = text(nj["via"]);
            t.replaces = text(u["replaces"]);
            t.mercenary = u["mercenary"].as_bool(false);
        }
        impl->unit_types.push_back(std::move(t));
    }
    std::sort(impl->unit_types.begin(), impl->unit_types.end(),
              [](const CampaignUnitType& a, const CampaignUnitType& b) { return a.key < b.key; });

    // --- realm layer: building chains, reforms, gods, traditions, goods ---
    if (j.contains("realm")) {
        const Json& rj = j["realm"];
        CampaignRealm& realm = impl->realm;
        if (!rj.is_object()) return err("/realm", "expected_object", "");
        realm.enabled = true;
        auto read_effects = [&](const Json& ej, const std::string& ptr, RealmEffects& out) -> Error {
            if (ej.is_null()) return Error{};
            if (!ej.is_object()) return err(ptr, "expected_object", "");
            int found = 0;
            for (int i = 0; i < kRealmEffectCount; ++i) {
                const char* name = realm_effect_name(i);
                if (!ej.contains(name)) continue;
                std::int64_t v = 0;
                if (!read_int(ej, name, -1000, 1000, v)) return err(ptr + "/" + name, "out_of_range", "");
                out[static_cast<std::size_t>(i)] = static_cast<std::int32_t>(v);
                ++found;
            }
            if (found != static_cast<int>(ej.size())) return err(ptr, "unknown_effect", "");
            return Error{};
        };
        auto failed = [](const Error& e) { return !e.key.empty(); };
        auto int_field = [&](const Json& o, const char* name, std::int64_t lo, std::int64_t hi, std::int64_t def, const std::string& ptr,
                             std::int64_t& out) -> Error {
            out = def;
            if (o.contains(name) && !read_int(o, name, lo, hi, out)) return err(ptr + "/" + name, "out_of_range", "");
            return Error{};
        };
        if (j.contains("difficulty")) {
            const Json& levels = j["difficulty_levels"];
            bool found = false;
            for (std::size_t i = 0; i < levels.size(); ++i) {
                if (levels[i]["key"].as_string() != j["difficulty"].as_string()) continue;
                const std::string ptr = "/difficulty_levels/" + std::to_string(i);
                std::int64_t v = 0;
                found = true;
                if (Error e = read_effects(levels[i]["player"], ptr + "/player", realm.difficulty.player); failed(e)) return e;
                if (Error e = read_effects(levels[i]["others"], ptr + "/others", realm.difficulty.others); failed(e)) return e;
                if (Error e = int_field(levels[i], "caution", 10, 1000, 100, ptr, v); failed(e)) return e;
                realm.difficulty.caution = static_cast<std::int32_t>(v);
                if (Error e = int_field(levels[i], "gold", 0, 100000, 0, ptr, v); failed(e)) return e;
                realm.difficulty.gold_milli = v * strategy::kMoneyUnit;
            }
            if (!found) return err("/difficulty", "unknown_difficulty", j["difficulty"].as_string());
        }
        const Json& tj = rj["traditions"];
        for (std::size_t i = 0; i < tj.size(); ++i) {
            realm.traditions.push_back(tj[i]["key"].as_string());
            for (std::size_t k = 0; k < tj[i]["cultures"].size(); ++k) {
                realm.culture_tradition[tj[i]["cultures"][k].as_string()] = static_cast<int>(i);
            }
        }
        if (realm.traditions.size() < 2 || realm.traditions.size() > 8) return err("/realm/traditions", "out_of_range", "2..8");
        for (std::size_t i = 0; i < rj["reforms"].size(); ++i) {
            const Json& o = rj["reforms"][i];
            const std::string ptr = "/realm/reforms/" + std::to_string(i);
            RealmReform r;
            r.key = o["key"].as_string();
            if (r.key.empty() || realm.reform(r.key)) return err(ptr + "/key", "duplicate_or_empty_key", r.key);
            std::int64_t v = 0;
            if (!read_int(o, "cost", 1, 10000, v)) return err(ptr + "/cost", "out_of_range", "");
            r.cost = static_cast<std::int32_t>(v);
            r.pair = o["pair"].is_string() ? o["pair"].as_string() : "";
            for (std::size_t k = 0; k < o["cultures"].size(); ++k) r.cultures.push_back(o["cultures"][k].as_string());
            for (std::size_t k = 0; k < o["countries"].size(); ++k) r.countries.push_back(o["countries"][k].as_string());
            // Only earlier reforms can be required, so the tree has no cycles.
            for (std::size_t k = 0; k < o["requires"].size(); ++k) {
                const std::string need = o["requires"][k].as_string();
                if (!realm.reform(need)) return err(ptr + "/requires", "unknown_reform", need);
                r.requires_reforms.push_back(need);
            }
            if (Error e = read_effects(o["effects"], ptr + "/effects", r.effects); failed(e)) return e;
            realm.reforms.push_back(std::move(r));
        }
        for (std::size_t i = 0; i < rj["buildings"].size(); ++i) {
            const Json& o = rj["buildings"][i];
            const std::string ptr = "/realm/buildings/" + std::to_string(i);
            RealmChain c;
            c.key = o["key"].as_string();
            if (c.key.empty() || realm.chain(c.key)) return err(ptr + "/key", "duplicate_or_empty_key", c.key);
            c.group = o["group"].is_string() ? o["group"].as_string() : "";
            c.coast = o["coast"].as_bool(false);
            if (o.contains("arm") && (c.arm = arm_from(o["arm"].as_string())) < 0) return err(ptr + "/arm", "unknown_arm", o["arm"].as_string());
            const Json& lj = o["levels"];
            if (!lj.is_array() || lj.size() < 1 || lj.size() > 5) return err(ptr + "/levels", "out_of_range", "1..5");
            for (std::size_t k = 0; k < lj.size(); ++k) {
                const std::string lp = ptr + "/levels/" + std::to_string(k);
                RealmLevel l;
                std::int64_t v = 0;
                if (!read_int(lj[k], "gold", 1, 100000, v)) return err(lp + "/gold", "out_of_range", "");
                l.cost_milli = v * strategy::kMoneyUnit;
                if (!read_int(lj[k], "seasons", 1, 40, v)) return err(lp + "/seasons", "out_of_range", "");
                l.seasons = static_cast<std::uint32_t>(v);
                if (Error e = int_field(lj[k], "upkeep", 0, 1000, 1, lp, v); failed(e)) return e;
                l.upkeep_milli = v * strategy::kMoneyUnit;
                if (Error e = int_field(lj[k], "population", 0, 10000000, 0, lp, v); failed(e)) return e;
                l.population = static_cast<std::int32_t>(v);
                l.reform = lj[k]["reform"].is_string() ? lj[k]["reform"].as_string() : "";
                for (std::size_t from = 0; !l.reform.empty() && from <= l.reform.size();) {  // "a" or "a|b"
                    const std::size_t to = std::min(l.reform.find('|', from), l.reform.size());
                    if (!realm.reform(l.reform.substr(from, to - from))) return err(lp + "/reform", "unknown_reform", l.reform);
                    from = to + 1;
                }
                l.goods = lj[k]["goods"].is_string() ? lj[k]["goods"].as_string() : "";
                if (Error e = read_effects(lj[k]["effects"], lp + "/effects", l.effects); failed(e)) return e;
                c.levels.push_back(std::move(l));
            }
            realm.chains.push_back(std::move(c));
        }
        if (realm.chains.empty()) return err("/realm/buildings", "expected_non_empty_array", "");
        const Json& ms = rj["musters"];
        for (std::size_t i = 0; i < ms["peoples"].size(); ++i) {
            const Json& o = ms["peoples"][i];
            const std::string ptr = "/realm/musters/peoples/" + std::to_string(i);
            RealmMuster m;
            m.key = o["key"].as_string();
            for (std::size_t k = 0; k < o["cultures"].size(); ++k) m.cultures.push_back(o["cultures"][k].as_string());
            for (std::size_t k = 0; k < o["countries"].size(); ++k) m.countries.push_back(o["countries"][k].as_string());
            std::int32_t all = 0;
            for (std::size_t k = 0; k < kArmCount; ++k) {
                m.skill[k] = static_cast<std::int32_t>(o["skill"][k].as_int(0));
                m.mix[k] = static_cast<std::int32_t>(o["mix"][k].as_int(-1));
                all += m.mix[k];
                if (m.skill[k] < 1 || m.skill[k] > 5 || m.mix[k] < 0) return err(ptr, "out_of_range", "skill 1..5, mix 0..100");
            }
            if (m.key.empty() || all != 100) return err(ptr, "out_of_range", "the mix must make 100");
            for (std::size_t k = 0; k < o["reforms"].size(); ++k) {
                m.reforms.push_back(o["reforms"][k].as_string());
                if (!realm.reform(m.reforms.back())) return err(ptr + "/reforms", "unknown_reform", m.reforms.back());
            }
            realm.musters.push_back(std::move(m));
        }
        if (!realm.musters.empty()) {
            const std::tuple<const char*, std::array<std::int32_t, 5>*, std::int64_t, std::int64_t> scales[] = {
                {"cost", &realm.muster_cost, 20, 500}, {"xp", &realm.muster_xp, 0, 100}, {"level", &realm.muster_level, 0, 5}};
            for (const auto& [name, out, lo, hi] : scales) {
                if (ms[name].size() != out->size()) return err(std::string("/realm/musters/") + name, "out_of_range", "5 numbers");
                for (std::size_t k = 0; k < out->size(); ++k) {
                    const std::int64_t x = ms[name][k].as_int(-1);
                    if (x < lo || x > hi) return err(std::string("/realm/musters/") + name, "out_of_range", std::to_string(x));
                    (*out)[k] = static_cast<std::int32_t>(x);
                }
            }
        }
        for (std::size_t i = 0; i < rj["gods"].size(); ++i) {
            const Json& o = rj["gods"][i];
            const std::string ptr = "/realm/gods/" + std::to_string(i);
            RealmGod g;
            g.key = o["key"].as_string();
            g.temple = o["temple"].as_string();
            if (g.key.empty() || realm.god(g.key)) return err(ptr + "/key", "duplicate_or_empty_key", g.key);
            if (!realm.chain(g.temple)) return err(ptr + "/temple", "unknown_building", g.temple);
            if (Error e = read_effects(o["rite"], ptr + "/rite", g.rite); failed(e)) return e;
            realm.gods.push_back(std::move(g));
        }
        for (std::size_t i = 0; i < rj["goods"].size(); ++i) {
            RealmEffects effects{};
            if (Error e = read_effects(rj["goods"][i]["effects"], "/realm/goods/" + std::to_string(i), effects); failed(e)) return e;
            realm.goods.emplace_back(rj["goods"][i]["key"].as_string(), effects);
            realm.goods_price.push_back(rj["goods"][i]["price"].as_int(10) * 100);  // tenths of gold
            realm.goods_war.push_back(static_cast<std::int32_t>(rj["goods"][i]["war"].as_int(0)));
            if (realm.goods_price.back() < 0 || realm.goods_price.back() > 100000 || realm.goods_war.back() < -50 || realm.goods_war.back() > 50) {
                return err("/realm/goods/" + std::to_string(i), "out_of_range", "price/war");
            }
        }
        if (rj.contains("market")) {
            const Json& mj = rj["market"];
            std::int64_t x = 0;
            const std::pair<const char*, std::int32_t*> fields[] = {
                {"step", &realm.market_step}, {"monopoly_share", &realm.monopoly_share}, {"monopoly_pct", &realm.monopoly_pct}, {"shock_pct", &realm.shock_pct},
            };
            realm.market = true;
            for (const auto& [name, value] : fields) {
                if (Error e = int_field(mj, name, 1, 100, *value, "/realm/market", x); failed(e)) return e;
                *value = static_cast<std::int32_t>(x);
            }
            if (Error e = int_field(mj, "export", 0, 100, 0, "/realm/market", x); failed(e)) return e;
            realm.export_milli = x * 100;  // tenths of gold
            if (Error e = int_field(mj, "shock_seasons", 0, 100, 0, "/realm/market", x); failed(e)) return e;
            realm.shock_seasons = static_cast<std::uint32_t>(x);
            impl->prices.assign(realm.goods.size(), 100);
        }
        for (std::size_t i = 0; i < rj["slots"].size(); ++i) {
            realm.slots.emplace_back(static_cast<std::int32_t>(rj["slots"][i][0].as_int()), static_cast<std::int32_t>(rj["slots"][i][1].as_int()));
            if (realm.slots.back().second < 1 || realm.slots.back().second > 14 || (i > 0 && realm.slots[i - 1].first >= realm.slots[i].first)) {
                return err("/realm/slots", "out_of_range", std::to_string(i));
            }
        }
        const std::pair<const char*, std::int32_t*> numbers[] = {
            {"research_base", &realm.research_base}, {"trade_base", &realm.trade_base},     {"trade_cap", &realm.trade_cap},
            {"piety_start", &realm.piety_start},     {"piety_decay", &realm.piety_decay},   {"piety_gain_cap", &realm.piety_gain_cap},
            {"piety_high", &realm.piety_high},       {"piety_low", &realm.piety_low},       {"rite_piety", &realm.rite_piety},
            {"hoard_loss_pct", &realm.hoard_loss_pct}, {"granary_loss_pct", &realm.granary_loss_pct},
            {"reform_step_pct", &realm.reform_step_pct}, {"expectation_step", &realm.expectation_step},
        };
        std::int64_t v = 0;
        for (const auto& [name, value] : numbers) {
            if (Error e = int_field(rj, name, 0, 100, *value, "/realm", v); failed(e)) return e;
            *value = static_cast<std::int32_t>(v);
        }
        if (realm.expectation_step < 1) return err("/realm/expectation_step", "out_of_range", "1..100");
        if (Error e = int_field(rj, "hoard_from", 0, 1000000, 0, "/realm", v); failed(e)) return e;
        realm.hoard_from = static_cast<std::int32_t>(v);
        if (Error e = int_field(rj, "granary_from", 0, 1000000, 0, "/realm", v); failed(e)) return e;
        realm.granary_from = static_cast<std::int32_t>(v);
        if (Error e = int_field(rj, "rite_gold", 0, 10000, 25, "/realm", v); failed(e)) return e;
        realm.rite_gold_milli = v * strategy::kMoneyUnit;
        if (Error e = int_field(rj, "rite_seasons", 1, 40, 4, "/realm", v); failed(e)) return e;
        realm.rite_seasons = static_cast<std::uint32_t>(v);

        // --- politics: governments, traits, privileges, demands, ambitions, events ---
        if (j.contains("politics")) {
            const Json& pj = j["politics"];
            CampaignPolitics& pol = impl->politics;
            pol.enabled = true;
            auto read_outcome = [&](const Json& ej, const std::string& ptr, PolOutcome& out, bool story) -> Error {
                if (ej.is_null()) return Error{};
                int found = 0;
                for (int i = 0; i < kPolOutcomeCount; ++i) {
                    const char* name = pol_outcome_name(i);
                    if (!ej.contains(name)) continue;
                    std::int64_t x = 0;
                    if (!read_int(ej, name, -10000, 10000, x)) return err(ptr + "/" + name, "out_of_range", "");
                    out[static_cast<std::size_t>(i)] = static_cast<std::int32_t>(x);
                    ++found;
                }
                for (const char* name : {"next", "after"}) found += story && ej.contains(name) ? 1 : 0;
                if (found != static_cast<int>(ej.size())) return err(ptr, "unknown_effect", "");
                return Error{};
            };
            auto strings = [](const Json& a) {
                std::vector<std::string> out;
                for (std::size_t i = 0; i < a.size(); ++i) out.push_back(a[i].as_string());
                return out;
            };
            auto num = [](const Json& o, const char* name, std::int64_t def) { return static_cast<std::int32_t>(o[name].as_int(def)); };
            for (std::size_t i = 0; i < pj["interests"].size(); ++i) {
                pol.interests.push_back(pj["interests"][i]["key"].as_string());
                pol.interest_effects.emplace_back();
                if (Error e = read_effects(pj["interests"][i]["effects"], "/politics/interests/" + std::to_string(i), pol.interest_effects.back()); failed(e)) return e;
            }
            for (std::size_t i = 0; i < pj["traits"].size(); ++i) {
                const Json& o = pj["traits"][i];
                PolTrait t;
                t.key = o["key"].as_string();
                for (std::size_t k = 0; k < t.skills.size(); ++k) t.skills[k] = static_cast<std::int32_t>(o["skills"][k].as_int(0));
                if (Error e = read_effects(o["effects"], "/politics/traits/" + std::to_string(i), t.effects); failed(e)) return e;
                int known = 0;
                for (int k = 0; k < kWarEffectCount; ++k) {
                    if (!o["war"].contains(war_effect_name(k))) continue;
                    t.war[static_cast<std::size_t>(k)] = num(o["war"], war_effect_name(k), 0);
                    ++known;
                }
                if (o["war"].is_object() && known != static_cast<int>(o["war"].size())) {
                    return err("/politics/traits/" + std::to_string(i) + "/war", "unknown_effect", "");
                }
                t.on = o["on"].is_string() ? o["on"].as_string() : "";
                t.chance = num(o, "chance", 0);
                t.bars = strings(o["bars"]);
                t.authority = num(o, "authority", 0);
                t.relations = num(o, "relations", 0);
                t.boldness = num(o, "boldness", 0);
                if (o.contains("gift")) {
                    const Json& gj = o["gift"];
                    PolGift& g = t.gift;
                    g.given = true;
                    struct Field { const char* name; std::int32_t* value; std::int64_t lo, hi; };
                    const Field fields[] = {
                        {"chance", &g.chance, 0, 1000},       {"small", &g.small, 0, 1000},        {"oldest", &g.oldest, 16, 100},     {"will", &g.will, 0, 100},
                        {"dread", &g.dread, 0, 100},          {"price_pct", &g.price_pct, 10, 100}, {"mercy", &g.mercy, 0, 65},        {"weary", &g.weary, 1, 100},
                        {"fear_pct", &g.fear_pct, 0, 300},    {"vassal", &g.vassal, 0, 90},        {"legacy", &g.legacy, 0, 100},      {"attack_pct", &g.attack_pct, 20, 300},
                        {"war_pct", &g.war_pct, 20, 300},     {"army_pct", &g.army_pct, 20, 300},  {"wars", &g.wars, 0, 20},           {"relation", &g.relation, -100, 200},
                        {"exhaustion", &g.exhaustion, 0, 20}, {"truce", &g.truce, 0, 100},         {"empire", &g.empire, 0, 100},      {"walls", &g.walls, 0, 10},
                        {"guard", &g.guard, 0, 20},           {"purse", &g.purse, 0, 1000},        {"surrender", &g.surrender, 0, 5},  {"spoils", &g.spoils, 0, 100},
                        {"levy", &g.levy, 0, 5},              {"unity", &g.unity, 0, 100},         {"intrigue", &g.intrigue, 0, 100},  {"bribe", &g.bribe, 0, 100},
                    };
                    const std::string where = "/politics/traits/" + std::to_string(i) + "/gift";
                    if (!gj.is_object() || !t.on.empty()) return err(where, "expected_object", t.key);
                    std::int64_t v = 0;
                    for (const Field& f : fields) {
                        if (!gj.contains(f.name)) continue;
                        if (!read_int(gj, f.name, f.lo, f.hi, v)) return err(where + "/" + f.name, "out_of_range", std::to_string(f.lo) + ".." + std::to_string(f.hi));
                        *f.value = static_cast<std::int32_t>(v);
                    }
                    g.style = gj["style"].is_string() ? gj["style"].as_string() : "";
                }
                pol.traits.push_back(std::move(t));
            }
            if (pj.contains("leaders")) {
                pol.leaders.enabled = true;
                pol.leaders.authority_base = num(pj["leaders"], "authority_base", 25);
                pol.leaders.authority_start = num(pj["leaders"], "authority_start", 30);
                pol.leaders.ruler_morale = num(pj["leaders"], "ruler_morale", 4);
            }
            for (std::size_t i = 0; i < pj["governments"].size(); ++i) {
                const Json& o = pj["governments"][i];
                PolGovernment g;
                g.key = o["key"].as_string();
                g.term = static_cast<std::uint32_t>(num(o, "term", 0));
                g.hereditary = o["hereditary"].as_bool(false);
                g.ruler_voice = num(o, "ruler_voice", 100);
                g.people_voice = num(o, "people_voice", 0);
                if (Error e = read_effects(o["effects"], "/politics/governments/" + std::to_string(i), g.effects); failed(e)) return e;
                pol.governments.push_back(std::move(g));
            }
            for (std::size_t i = 0; i < pj["privileges"].size(); ++i) {
                const Json& o = pj["privileges"][i];
                PolPrivilege p;
                p.key = o["key"].as_string();
                p.influence = num(o, "influence", 5);
                p.favour = num(o, "favour", 10);
                if (Error e = read_effects(o["effects"], "/politics/privileges/" + std::to_string(i), p.effects); failed(e)) return e;
                pol.privileges.push_back(std::move(p));
            }
            static const char* const kGoals[] = {"build", "own", "cities", "capitals", "flourishing", "great_works", "reforms", "trades", "alliances",
                                                 "victories", "treasury", "piety", "concord", "low_tax", "war", "peace", "council", "law"};
            for (std::size_t i = 0; i < pj["laws"].size(); ++i) {
                const Json& o = pj["laws"][i];
                const std::string ptr = "/politics/laws/" + std::to_string(i);
                PolLaw law;
                law.key = o["key"].as_string();
                law.constitution = o["constitution"].as_bool(false);
                law.influence = num(o, "influence", 4);
                law.majority = num(o, "majority", 50);
                if (law.key.empty() || law.influence < 0 || law.majority < 0 || law.majority > 100) return err(ptr, "out_of_range", "influence/majority");
                if (o["options"].size() < 2 || o["options"].size() > 6) return err(ptr + "/options", "out_of_range", "2..6");
                for (std::size_t k = 0; k < o["options"].size(); ++k) {
                    const Json& oj = o["options"][k];
                    const std::string op = ptr + "/options/" + std::to_string(k);
                    PolLawOption option;
                    option.key = oj["key"].as_string();
                    if (law.constitution && !pol.government(option.key)) return err(op + "/key", "unknown_government", option.key);
                    for (const auto& [name, side] : {std::pair<const char*, std::vector<std::int32_t>*>{"likes", &option.likes}, {"dislikes", &option.dislikes}}) {
                        for (const std::string& who : strings(oj[name])) {
                            const auto it = std::find(pol.interests.begin(), pol.interests.end(), who);
                            if (it == pol.interests.end()) return err(op + "/" + name, "unknown_interest", who);
                            side->push_back(static_cast<std::int32_t>(it - pol.interests.begin()));
                        }
                    }
                    if (Error e = read_effects(oj["effects"], op + "/effects", option.effects); failed(e)) return e;
                    law.options.push_back(std::move(option));
                }
                pol.laws.push_back(std::move(law));
            }
            auto law_option = [&](const std::string& text, std::pair<std::int32_t, std::int32_t>& out) {  // "land:great_estates"
                for (std::size_t i = 0; i < pol.laws.size(); ++i) {
                    for (std::size_t k = 0; k < pol.laws[i].options.size(); ++k) {
                        if (pol.laws[i].key + ":" + pol.laws[i].options[k].key != text) continue;
                        out = {static_cast<std::int32_t>(i), static_cast<std::int32_t>(k)};
                        return true;
                    }
                }
                return false;
            };
            for (const char* section : {"demands", "ambitions"}) {
                std::vector<PolGoal>& out = section == std::string("demands") ? pol.demands : pol.ambitions;
                for (std::size_t i = 0; i < pj[section].size(); ++i) {
                    const Json& o = pj[section][i];
                    const std::string ptr = std::string("/politics/") + section + "/" + std::to_string(i);
                    PolGoal g;
                    g.key = o["key"].as_string();
                    g.type = o["type"].as_string();
                    g.param = o["param"].is_string() ? o["param"].as_string() : "";
                    g.list = strings(o["list"]);
                    g.count = num(o, "count", 1);
                    g.relative = o["relative"].as_bool(false);
                    g.countries = strings(o["countries"]);
                    bool known = false;
                    for (const char* k : kGoals) known = known || g.type == k;
                    if (!known) return err(ptr + "/type", "unknown_goal", g.type);
                    if (g.type == "build" && !realm.chain(g.param)) return err(ptr + "/param", "unknown_building", g.param);
                    if (std::pair<std::int32_t, std::int32_t> at; g.type == "law" && !law_option(g.param, at)) return err(ptr + "/param", "unknown_law", g.param);
                    if (o["interest"].is_string()) {
                        const auto it = std::find(pol.interests.begin(), pol.interests.end(), o["interest"].as_string());
                        if (it == pol.interests.end()) return err(ptr + "/interest", "unknown_interest", o["interest"].as_string());
                        g.interest = static_cast<std::int32_t>(it - pol.interests.begin());
                    }
                    if (Error e = read_outcome(o["reward"], ptr + "/reward", g.reward, false); failed(e)) return e;
                    out.push_back(std::move(g));
                }
            }
            for (std::size_t i = 0; i < pj["events"].size(); ++i) {
                const Json& o = pj["events"][i];
                const std::string ptr = "/politics/events/" + std::to_string(i);
                PolEvent ev;
                ev.key = o["key"].as_string();
                ev.weight = static_cast<std::uint32_t>(num(o, "weight", 10));
                ev.min_season = static_cast<std::uint32_t>(num(o, "min_season", 2));
                ev.concord_min = num(o, "concord_min", 0);
                ev.concord_max = num(o, "concord_max", 100);
                ev.favour_min = num(o, "favour_min", 0);
                ev.favour_max = num(o, "favour_max", 100);
                ev.war = num(o, "war", 0);
                ev.person = o["person"].as_bool(false);
                ev.governments = strings(o["governments"]);
                ev.countries = strings(o["countries"]);
                ev.cultures = strings(o["cultures"]);
                ev.once = o["once"].as_bool(false);
                ev.max_season = static_cast<std::uint32_t>(num(o, "max_season", 0));
                ev.with = o["with"].is_string() ? o["with"].as_string() : "";
                ev.with_war = num(o, "with_war", 0);
                if (o["choices"].size() < 2 || o["choices"].size() > 4) return err(ptr + "/choices", "out_of_range", "2..4");
                bool free_choice = false;
                for (std::size_t k = 0; k < o["choices"].size(); ++k) {
                    ev.choices.emplace_back();
                    if (Error e = read_outcome(o["choices"][k], ptr + "/choices/" + std::to_string(k), ev.choices.back(), true); failed(e)) return e;
                    const Json& cj = o["choices"][k];
                    ev.next.push_back(cj["next"].is_string() ? cj["next"].as_string() : "");
                    ev.after.push_back(static_cast<std::uint32_t>(num(cj, "after", 3)));
                    const PolOutcome& c = ev.choices.back();
                    free_choice = free_choice || (c[static_cast<std::size_t>(PolOut::Gold)] >= 0 && c[static_cast<std::size_t>(PolOut::Influence)] >= 0 &&
                                                  c[static_cast<std::size_t>(PolOut::Piety)] >= 0);
                }
                // The player must always be able to answer.
                if (!free_choice) return err(ptr + "/choices", "no_free_choice", ev.key);
                pol.events.push_back(std::move(ev));
            }
            for (std::size_t i = 0; i < pol.events.size(); ++i) {
                for (const std::string& next : pol.events[i].next) {
                    if (!next.empty() && !pol.event(next)) return err("/politics/events/" + std::to_string(i), "unknown_event", next);
                }
            }
            pol.law_cooldown = static_cast<std::uint32_t>(num(pj, "law_cooldown", 10));
            pol.law_lost_cooldown = static_cast<std::uint32_t>(num(pj, "law_lost_cooldown", 4));
            pol.gift_gold = num(pj, "gift_gold", pol.gift_gold);
            pol.pressure_influence = num(pj, "pressure_influence", pol.pressure_influence);
            if (pj.contains("loans")) {
                const Json& lj = pj["loans"];
                pol.loan_base = num(lj, "base", 0);
                pol.loan_per_city = num(lj, "per_city", 0);
                pol.loan_interest = num(lj, "interest", 25);
                pol.loan_favour = num(lj, "favour", 35);
                pol.loan_seasons = static_cast<std::uint32_t>(num(lj, "seasons", 8));
                if (pol.loan_base < 0 || pol.loan_per_city < 0 || pol.loan_interest < 0 || pol.loan_seasons < 1) return err("/politics/loans", "out_of_range", "");
            }
            if (pj.contains("schism")) {
                const Json& sj = pj["schism"];
                pol.schism.cities = num(sj, "cities", 0);
                pol.schism.concord = num(sj, "concord", pol.schism.concord);
                pol.schism.chance = num(sj, "chance", pol.schism.chance);
                pol.schism.share = num(sj, "share", pol.schism.share);
                if (pol.schism.cities < 0 || (pol.schism.cities > 0 && pol.schism.cities < 4) || pol.schism.chance < 0 || pol.schism.chance > 100 || pol.schism.share < 1 || pol.schism.share > 80) {
                    return err("/politics/schism", "out_of_range", "cities 4.., share 1..80");
                }
            }
            if (pj.contains("generations")) {
                const Json& gj = pj["generations"];
                PolGenerations& g = pol.generations;
                g.enabled = true;
                g.year = num(gj, "year", g.year);
                g.years = num(gj, "years", g.years);
                g.adult = num(gj, "adult", g.adult);
                g.birth = num(gj, "birth", g.birth);
                g.ruler_birth = num(gj, "ruler_birth", g.ruler_birth);
                g.house = num(gj, "house", g.house);
                g.mortality = num(gj, "mortality", g.mortality);
                g.teach_gold = num(gj, "teach_gold", g.teach_gold);
                if (g.year < 1 || g.year > 3000 || g.years < 1 || g.years > 12 || g.adult < 10 || g.adult > 21 || g.birth < 0 || g.birth > 33 || g.ruler_birth < 0 ||
                    g.ruler_birth > 33 || g.house < 3 || g.house > 12 || g.mortality < 0 || g.mortality > 100 || g.teach_gold < 0 || g.teach_gold > 1000) {
                    return err("/politics/generations", "out_of_range", "years 1..12, adult 10..21, house 3..12");
                }
            }
            pol.concord_start = num(pj, "concord_start", pol.concord_start);
            pol.event_chance = num(pj, "event_chance", pol.event_chance);
            pol.ambition_count = num(pj, "ambition_count", pol.ambition_count);
            pol.event_cooldown = static_cast<std::uint32_t>(num(pj, "event_cooldown", 14));
            pol.demand_seasons = static_cast<std::uint32_t>(num(pj, "demand_seasons", 6));
            if (pol.interests.empty() || pol.traits.empty() || pol.governments.empty()) return err("/politics", "missing_field", "interests/traits/governments");
        }
    }

    // --- countries (2..64, small states included) ---
    const Json& countries = j["countries"];
    if (!countries.is_array() || countries.size() < 2 || countries.size() > 64) {
        return err("/countries", "expected_countries", "2..64 countries");
    }
    std::map<std::string, std::uint32_t> country_by_key;
    for (std::size_t i = 0; i < countries.size(); ++i) {
        const Json& cj = countries[i];
        const std::string ptr = "/countries/" + std::to_string(i);
        if (!cj.is_object()) return err(ptr, "expected_object", "");
        CampaignCountryState c;
        c.id = static_cast<std::uint32_t>(i + 1);
        if (!cj["key"].is_string() || !cj["name_key"].is_string() || !cj["school"].is_string() || !cj["culture"].is_string()) {
            return err(ptr, "missing_field", "key/name_key/school/culture");
        }
        c.key = cj["key"].as_string();
        c.name_key = cj["name_key"].as_string();
        c.school = cj["school"].as_string();
        c.culture = cj["culture"].as_string();
        if (c.key.empty() || country_by_key.count(c.key)) return err(ptr + "/key", "duplicate_or_empty_key", c.key);
        c.is_player = cj["player"].as_bool(false);
        c.minor = cj["minor"].as_bool(false);
        if (c.minor && c.is_player) return err(ptr + "/minor", "player_country", c.key);
        c.reserve = cj["reserve"].as_bool(false);  // a flag for rebels: no land until a schism
        if (c.reserve && (!c.minor || !impl->politics.enabled)) return err(ptr + "/reserve", "expected_minor", c.key);
        c.eliminated = c.reserve;
        if (cj.contains("ships")) {
            std::int64_t ships = 0;
            if (!read_int(cj, "ships", 0, 1000, ships)) return err(ptr + "/ships", "out_of_range", "0..1000");
            c.ships = static_cast<std::int32_t>(ships);
        }
        if (cj.contains("ai_style")) {
            if (!cj["ai_style"].is_string()) return err(ptr + "/ai_style", "expected_string", "");
            c.ai_style = c.ai_home = cj["ai_style"].as_string();
        }
        c.sword_reserve_morale = cj["sword_reserve_morale"].as_bool(false);
        c.hill_infantry_speed = cj["hill_infantry_speed"].as_bool(false);
        std::int64_t v = 0;
        if (cj.contains("tax_rate_bp")) {
            if (!read_int(cj, "tax_rate_bp", 1000, 20000, v)) return err(ptr + "/tax_rate_bp", "out_of_range", "");
            c.tax_rate_bp = static_cast<std::int32_t>(v);
        }
        if (!read_int(cj, "recruits", 0, 1000000, v)) return err(ptr + "/recruits", "out_of_range", "");
        c.recruits = static_cast<std::int32_t>(v);
        if (!read_int(cj, "influence", 0, 1000000, v)) return err(ptr + "/influence", "out_of_range", "");
        c.influence = static_cast<std::int32_t>(v);
        c.next_crisis = cj["crisis"].as_bool(false);  // optional starting crisis (tests/scenarios)
        c.piety = impl->realm.enabled ? impl->realm.piety_start : 0;
        if (impl->politics.enabled) {
            if (impl->politics.generations.enabled) impl->politics.names[c.culture] = static_cast<std::uint32_t>(j["politics"]["names"][c.culture.c_str()]["en"].size());
            c.government = cj["government"].as_string();
            if (!impl->politics.government(c.government)) return err(ptr + "/government", "unknown_government", c.government);
            for (const PolLaw& law : impl->politics.laws) {  // the start of the country, otherwise the old custom
                const Json& start = cj["laws"][law.key.c_str()];
                std::int32_t option = start.is_string() ? -1 : 0;
                for (std::size_t k = 0; k < law.options.size(); ++k) {
                    if (start.is_string() && law.options[k].key == start.as_string()) option = static_cast<std::int32_t>(k);
                }
                if (option < 0) return err(ptr + "/laws", "unknown_law", law.key + ":" + start.as_string());
                c.laws.push_back(option);
            }
            const Json& hj = cj["houses"];
            if (hj.size() < 2 || hj.size() > 6) return err(ptr + "/houses", "out_of_range", "2..6");
            for (std::size_t k = 0; k < hj.size(); ++k) {
                CampaignHouse h;
                h.key = hj[k]["key"].as_string();
                const std::vector<std::string>& all = impl->politics.interests;
                const auto it = std::find(all.begin(), all.end(), hj[k]["interest"].as_string());
                if (it == all.end()) return err(ptr + "/houses/" + std::to_string(k), "unknown_interest", hj[k]["interest"].as_string());
                h.interest = static_cast<std::int32_t>(it - all.begin());
                if (Error e = read_house(hj[k], impl->realm, impl->politics, ptr + "/houses/" + std::to_string(k), h); !e.key.empty()) return e;
                c.houses.push_back(std::move(h));
            }
            for (std::size_t k = 0; k < hj.size(); ++k) {  // who stands against whom and with whom
                for (const auto& [name, out] : {std::pair<const char*, std::int32_t*>{"rival", &c.houses[k].rival}, {"friend", &c.houses[k].kin}}) {
                    if (!hj[k].contains(name)) continue;
                    for (std::size_t o = 0; o < c.houses.size(); ++o) {
                        if (o != k && c.houses[o].key == hj[k][name].as_string()) *out = static_cast<std::int32_t>(o);
                    }
                    if (*out < 0) return err(ptr + "/houses/" + std::to_string(k) + "/" + name, "unknown_house", hj[k][name].as_string());
                }
            }
            if (cj.contains("ruler")) {  // a ruler known to history
                const Json& rj = cj["ruler"];
                std::int64_t n = 0;
                if (!rj.is_object() || !read_int(rj, "name", 0, 999, n)) return err(ptr + "/ruler/name", "out_of_range", "0..999");
                c.start_ruler = static_cast<std::int32_t>(n);
                const auto of = std::find_if(c.houses.begin(), c.houses.end(), [&](const CampaignHouse& h) { return h.key == rj["house"].as_string(); });
                if (of == c.houses.end()) return err(ptr + "/ruler/house", "unknown_house", rj["house"].as_string());
                c.start_ruler_house = static_cast<std::uint32_t>(of - c.houses.begin());
                if (rj.contains("years")) {
                    if (!read_int(rj, "years", 16, 90, n)) return err(ptr + "/ruler/years", "out_of_range", "16..90");
                    c.start_ruler_years = static_cast<std::int32_t>(n);
                }
                if (rj.contains("gift")) {
                    c.start_ruler_gift = rj["gift"].as_string();
                    const PolTrait* t = impl->politics.trait(c.start_ruler_gift);
                    if (!t || !t->gift.given) return err(ptr + "/ruler/gift", "unknown_trait", c.start_ruler_gift);
                }
                if (rj["skills"].size() != c.start_ruler_skills.size()) return err(ptr + "/ruler/skills", "out_of_range", "4");
                for (std::size_t k = 0; k < c.start_ruler_skills.size(); ++k) {
                    const std::int64_t skill = rj["skills"][k].as_int(0);
                    if (skill < 1 || skill > 6) return err(ptr + "/ruler/skills", "out_of_range", "1..6");
                    c.start_ruler_skills[k] = static_cast<std::int32_t>(skill);
                }
            }
        }
        if (!read_int(cj, "gold", 0, 100000000, v)) return err(ptr + "/gold", "out_of_range", "");
        c.scenario_gold_milli = v * strategy::kMoneyUnit + (c.is_player ? impl->realm.difficulty.gold_milli : 0);
        if (!read_int(cj, "grain", 0, 100000000, v)) return err(ptr + "/grain", "out_of_range", "");
        c.scenario_grain_milli = v * strategy::kMoneyUnit;
        country_by_key[c.key] = c.id;
        impl->countries.push_back(std::move(c));
    }

    for (std::size_t i = 0; i < impl->politics.events.size(); ++i) {
        const PolEvent& ev = impl->politics.events[i];
        for (const std::string& key : ev.countries) {
            if (!country_by_key.count(key)) return err("/politics/events/" + std::to_string(i) + "/countries", "unknown_country", key);
        }
        if (!ev.with.empty() && !country_by_key.count(ev.with)) return err("/politics/events/" + std::to_string(i) + "/with", "unknown_country", ev.with);
    }

    // --- provinces (2..200) ---
    const Json& provinces = j["provinces"];
    if (!provinces.is_array() || provinces.size() < 2 || provinces.size() > 200) {
        return err("/provinces", "expected_provinces", "2..200 provinces");
    }
    std::map<std::string, std::uint32_t> province_by_key;
    for (std::size_t i = 0; i < provinces.size(); ++i) {
        const Json& pj = provinces[i];
        const std::string ptr = "/provinces/" + std::to_string(i);
        if (!pj.is_object()) return err(ptr, "expected_object", "");
        CampaignProvinceState p;
        p.id = static_cast<std::uint32_t>(i + 1);
        if (!pj["key"].is_string() || !pj["name_key"].is_string() || !pj["terrain"].is_string() ||
            !pj["culture"].is_string() || !pj["owner"].is_string() || !pj["controller"].is_string() ||
            !pj["goods"].is_string()) {
            return err(ptr, "missing_field", "key/name_key/terrain/culture/owner/controller/goods");
        }
        p.key = pj["key"].as_string();
        p.name_key = pj["name_key"].as_string();
        p.terrain = pj["terrain"].as_string();
        p.culture = pj["culture"].as_string();
        p.goods = pj["goods"].as_string();
        if (p.key.empty() || province_by_key.count(p.key)) return err(ptr + "/key", "duplicate_or_empty_key", p.key);
        if (!valid_terrain(p.terrain)) return err(ptr + "/terrain", "unknown_terrain", p.terrain);
        auto owner_it = country_by_key.find(pj["owner"].as_string());
        auto ctrl_it = country_by_key.find(pj["controller"].as_string());
        if (owner_it == country_by_key.end()) return err(ptr + "/owner", "unknown_country", pj["owner"].as_string());
        if (ctrl_it == country_by_key.end()) return err(ptr + "/controller", "unknown_country", pj["controller"].as_string());
        p.owner = owner_it->second;
        p.controller = ctrl_it->second;
        p.fortress = pj["fortress"].as_bool(false);
        std::int64_t v = 0;
        if (!read_int(pj, "population", 0, 100000000, v)) return err(ptr + "/population", "out_of_range", "");
        p.population = static_cast<std::int32_t>(v);
        if (!read_int(pj, "loyalty", 0, 100, v)) return err(ptr + "/loyalty", "out_of_range", "0..100");
        p.loyalty = static_cast<std::int32_t>(v);
        if (!read_int(pj, "autonomy", 0, 100, v)) return err(ptr + "/autonomy", "out_of_range", "0..100");
        p.autonomy = static_cast<std::int32_t>(v);
        const Json& buildings = pj["buildings"];
        if (!buildings.is_null() && !buildings.is_array()) return err(ptr + "/buildings", "expected_array", "");
        for (std::size_t b = 0; b < buildings.size(); ++b) {
            const std::string name = buildings[b].as_string();
            if (impl->realm.enabled ? !impl->realm.chain(name) : !valid_building(name)) return err(ptr + "/buildings/" + std::to_string(b), "unknown_building", name);
            if (std::find(p.buildings.begin(), p.buildings.end(), name) != p.buildings.end()) {
                return err(ptr + "/buildings", "duplicate_building", name);
            }
            p.buildings.push_back(name);
        }
        std::sort(p.buildings.begin(), p.buildings.end());
        if (impl->realm.enabled) {
            p.coast = pj["coast"].as_bool(false);
            if (pj.contains("prosperity")) {
                if (!read_int(pj, "prosperity", 20, 200, v)) return err(ptr + "/prosperity", "out_of_range", "20..200");
                p.prosperity = static_cast<std::int32_t>(v);
            }
            const Json& levels = pj["levels"];
            std::size_t used = 0;
            for (const std::string& b : p.buildings) {
                if (!levels.contains(b)) continue;
                const std::int64_t top = static_cast<std::int64_t>(impl->realm.chain(b)->levels.size());
                if (!read_int(levels, b.c_str(), 1, top, v)) return err(ptr + "/levels/" + b, "out_of_range", "");
                p.levels[b] = static_cast<std::int32_t>(v);
                ++used;
            }
            if (used != levels.size()) return err(ptr + "/levels", "unknown_building", "");
            p.faith.assign(impl->realm.traditions.size(), 0);
            p.faith[static_cast<std::size_t>(impl->realm.tradition_of(p.culture))] = 100;
        }
        p.has_walls = std::find(p.buildings.begin(), p.buildings.end(), "walls") != p.buildings.end();
        p.max_resilience = p.has_walls ? 4 : 2;
        p.resilience = p.max_resilience;
        province_by_key[p.key] = p.id;
        impl->provinces.push_back(std::move(p));
    }
    // Neighbors (second pass: keys resolve to ids) and symmetry.
    for (std::size_t i = 0; i < provinces.size(); ++i) {
        const Json& nb = provinces[i]["neighbors"];
        if (!nb.is_array() || nb.size() == 0) return err("/provinces/" + std::to_string(i) + "/neighbors", "expected_non_empty_array", "");
        auto& p = impl->provinces[i];
        for (std::size_t k = 0; k < nb.size(); ++k) {
            auto it = province_by_key.find(nb[k].as_string());
            if (it == province_by_key.end()) return err("/provinces/" + std::to_string(i) + "/neighbors/" + std::to_string(k), "unknown_province", nb[k].as_string());
            if (it->second == p.id) return err("/provinces/" + std::to_string(i) + "/neighbors", "self_neighbor", p.key);
            if (std::find(p.neighbors.begin(), p.neighbors.end(), it->second) != p.neighbors.end()) {
                return err("/provinces/" + std::to_string(i) + "/neighbors", "duplicate_neighbor", nb[k].as_string());
            }
            p.neighbors.push_back(it->second);
        }
        std::sort(p.neighbors.begin(), p.neighbors.end());
    }
    for (const auto& p : impl->provinces) {
        for (std::uint32_t n : p.neighbors) {
            const auto& q = impl->provinces[n - 1];
            if (std::find(q.neighbors.begin(), q.neighbors.end(), p.id) == q.neighbors.end()) {
                return err("/provinces/" + p.key + "/neighbors", "asymmetric_neighbors", q.key);
            }
        }
    }
    // Connected graph check.
    {
        std::set<std::uint32_t> seen;
        std::vector<std::uint32_t> queue{1};
        seen.insert(1);
        for (std::size_t qi = 0; qi < queue.size(); ++qi) {
            for (std::uint32_t n : impl->provinces[queue[qi] - 1].neighbors) {
                if (seen.insert(n).second) queue.push_back(n);
            }
        }
        if (seen.size() != impl->provinces.size()) return err("/provinces", "disconnected_map", "");
    }
    // River edges (optional, +1 movement cost).
    if (j.contains("river_edges")) {
        const Json& re = j["river_edges"];
        if (!re.is_array()) return err("/river_edges", "expected_array", "");
        for (std::size_t i = 0; i < re.size(); ++i) {
            const Json& e = re[i];
            if (!e.is_array() || e.size() != 2 || !e[0].is_string() || !e[1].is_string()) {
                return err("/river_edges/" + std::to_string(i), "expected_pair", "");
            }
            auto a = province_by_key.find(e[0].as_string());
            auto b = province_by_key.find(e[1].as_string());
            if (a == province_by_key.end() || b == province_by_key.end() || a->second == b->second) {
                return err("/river_edges/" + std::to_string(i), "unknown_province", "");
            }
            const auto& pa = impl->provinces[a->second - 1];
            if (std::find(pa.neighbors.begin(), pa.neighbors.end(), b->second) == pa.neighbors.end()) {
                return err("/river_edges/" + std::to_string(i), "river_edge_not_adjacent", pa.key + "-" + e[1].as_string());
            }
            impl->river_edges.insert({std::min(a->second, b->second), std::max(a->second, b->second)});
        }
    }

    // --- countries: capitals (province keys) ---
    for (std::size_t i = 0; i < countries.size(); ++i) {
        auto& c = impl->countries[i];
        const Json& cap = countries[i]["capital"];
        if (!cap.is_string()) return err("/countries/" + std::to_string(i) + "/capital", "missing_field", "capital");
        auto it = province_by_key.find(cap.as_string());
        if (it == province_by_key.end()) return err("/countries/" + std::to_string(i) + "/capital", "unknown_province", cap.as_string());
        c.original_capital = it->second;
        if (c.reserve != std::none_of(impl->provinces.begin(), impl->provinces.end(), [&](const CampaignProvinceState& p) { return p.owner == c.id; })) {
            return err("/countries/" + std::to_string(i) + "/reserve", "reserve_owns_land", c.key);
        }
        if (!c.reserve && impl->provinces[c.original_capital - 1].owner != c.id) {
            return err("/countries/" + std::to_string(i) + "/capital", "capital_not_owned", cap.as_string());
        }
        for (std::size_t k = 0; k < c.houses.size(); ++k) {
            const std::string ptr = "/countries/" + std::to_string(i) + "/houses/" + std::to_string(k);
            const Json& seat = countries[i]["houses"][k]["seat"];
            if (seat.is_string()) {
                const auto at = province_by_key.find(seat.as_string());
                if (at == province_by_key.end()) return err(ptr + "/seat", "unknown_province", seat.as_string());
                c.houses[k].seat = at->second;
            }
            for (const std::string& place : c.houses[k].dream.list) {
                if (!province_by_key.count(place)) return err(ptr + "/dream/list", "unknown_province", place);
            }
        }
    }
    {
        int players = 0;
        for (const auto& c : impl->countries) players += c.is_player ? 1 : 0;
        if (players != 1) return err("/countries", "expected_one_player", std::to_string(players));
        for (const auto& c : impl->countries) if (c.is_player) impl->player_country = c.id;
    }

    // --- armies and regiments ---
    const Json& armies = j["armies"];
    if (!armies.is_array() || armies.empty()) return err("/armies", "expected_non_empty_array", "");
    std::set<std::uint32_t> regiment_ids;
    std::vector<std::int32_t> country_regiments(impl->countries.size(), 0);
    for (std::size_t i = 0; i < armies.size(); ++i) {
        const Json& aj = armies[i];
        const std::string ptr = "/armies/" + std::to_string(i);
        if (!aj.is_object()) return err(ptr, "expected_object", "");
        CampaignArmyState a;
        a.id = static_cast<std::uint32_t>(i + 1);
        if (!aj["key"].is_string() || !aj["name_key"].is_string() || !aj["country"].is_string() || !aj["province"].is_string()) {
            return err(ptr, "missing_field", "key/name_key/country/province");
        }
        a.key = aj["key"].as_string();
        a.name_key = aj["name_key"].as_string();
        auto ci = country_by_key.find(aj["country"].as_string());
        auto pi = province_by_key.find(aj["province"].as_string());
        if (ci == country_by_key.end()) return err(ptr + "/country", "unknown_country", aj["country"].as_string());
        if (pi == province_by_key.end()) return err(ptr + "/province", "unknown_province", aj["province"].as_string());
        a.country = ci->second;
        a.province = pi->second;
        a.supplied = aj["supplied"].as_bool(true);
        a.next_supplied = a.supplied;
        std::int64_t v = 0;
        if (!read_int(aj, "baggage_grain", 0, 1000000, v)) return err(ptr + "/baggage_grain", "out_of_range", "");
        a.baggage_milli = v * strategy::kMoneyUnit;
        const Json& regs = aj["regiments"];
        if (!regs.is_array() || regs.empty()) return err(ptr + "/regiments", "expected_non_empty_array", "");
        for (std::size_t r = 0; r < regs.size(); ++r) {
            const Json& rj = regs[r];
            const std::string rptr = ptr + "/regiments/" + std::to_string(r);
            if (!rj.is_object() || !rj["unit"].is_string()) return err(rptr, "expected_object", "unit");
            CampaignRegimentState reg;
            reg.army = a.id;
            std::int64_t rid = 0;
            if (!read_int(rj, "id", 1, 4294967295LL, rid)) return err(rptr + "/id", "out_of_range", "");
            reg.id = static_cast<std::uint32_t>(rid);
            if (!regiment_ids.insert(reg.id).second) return err(rptr + "/id", "duplicate_regiment_id", std::to_string(reg.id));
            reg.unit_key = rj["unit"].as_string();
            const CampaignUnitType* utdef = impl->unit(reg.unit_key);
            if (!utdef) return err(rptr + "/unit", "unknown_unit", reg.unit_key);
            std::int64_t men = utdef->men;
            if (!read_int(rj, "men", 1, utdef->men, men)) return err(rptr + "/men", "out_of_range", "1..max");
            reg.men = static_cast<std::int32_t>(men);
            std::int64_t exp = 0;
            if (rj.contains("experience") && !read_int(rj, "experience", 0, 100, exp)) {
                return err(rptr + "/experience", "out_of_range", "0..100");
            }
            reg.experience = static_cast<std::int32_t>(exp);
            impl->regiments.push_back(std::move(reg));
            country_regiments[a.country - 1] += 1;
        }
        impl->armies.push_back(std::move(a));
    }
    std::sort(impl->regiments.begin(), impl->regiments.end(),
              [](const CampaignRegimentState& a, const CampaignRegimentState& b) { return a.id < b.id; });
    impl->next_army_id = static_cast<std::uint32_t>(impl->armies.size()) + 1;
    impl->next_regiment_id = impl->regiments.empty() ? 1 : impl->regiments.back().id + 1;
    impl->ai_develop = j["ai_develop"].as_bool(false);
    impl->autoplay = j["autoplay"].as_bool(false);
    {
        std::int64_t v = 0;
        if (j.contains("truce_seasons")) {
            if (!read_int(j, "truce_seasons", 1, 100, v)) return err("/truce_seasons", "out_of_range", "1..100");
            impl->truce_seasons = static_cast<std::uint32_t>(v);
        }
        if (j.contains("grain_price_milli")) {
            if (!read_int(j, "grain_price_milli", 0, 100000, v)) return err("/grain_price_milli", "out_of_range", "0..100000");
            impl->grain_price_milli = v;
        }
    }

    // --- fear, coalitions, vassals, pacts ---
    if (j.contains("diplomacy")) {
        const Json& dj = j["diplomacy"];
        if (!dj.is_object()) return err("/diplomacy", "expected_object", "");
        if (!impl->realm.enabled) return err("/diplomacy", "realm_required", "");
        CampaignDiplomacy& d = impl->diplomacy;
        d.enabled = true;
        struct Field {
            const char* name;
            std::int32_t* value;
            std::int64_t lo, hi;
        };
        const Field fields[] = {
            {"threat_city", &d.threat_city, 0, 100},           {"threat_capital", &d.threat_capital, 0, 100},
            {"threat_unjust_war", &d.threat_unjust_war, 0, 100}, {"threat_vassal", &d.threat_vassal, 0, 100},
            {"threat_decay", &d.threat_decay, 0, 100},         {"threat_decay_war", &d.threat_decay_war, 0, 100},
            {"giant_pct", &d.giant_pct, 0, 1000},              {"giant_step", &d.giant_step, 0, 100},
            {"coalition_from", &d.coalition_from, 1, 100},     {"coalition_until", &d.coalition_until, 0, 100},
            {"coalition_min", &d.coalition_min, 2, 16},        {"coalition_ratio", &d.coalition_ratio, 10, 1000},
            {"pact_influence", &d.pact_influence, 0, 50},      {"pact_relation", &d.pact_relation, -100, 100},
            {"guarantee_influence", &d.guarantee_influence, 0, 50}, {"gift_relation", &d.gift_relation, 0, 100},
            {"gift_calm", &d.gift_calm, 0, 100}, {"gift_pct", &d.gift_pct, 0, 100},               {"vassal_cities", &d.vassal_cities, 1, 100},
            {"vassal_cost", &d.vassal_cost, 0, 100},           {"vassal_tribute_pct", &d.vassal_tribute_pct, 0, 100},
            {"vassal_influence", &d.vassal_influence, 0, 50},  {"vassal_relation", &d.vassal_relation, -100, 100},
            {"vassal_ratio", &d.vassal_ratio, 10, 1000},       {"vassal_glory", &d.vassal_glory, 0, 100},
            {"vassal_season_glory", &d.vassal_season_glory, 0, 100}, {"vassal_relation_bonus", &d.vassal_relation_bonus, -100, 100},
            {"freedom_relation", &d.freedom_relation, -100, 100}, {"peace_gold_pct", &d.peace_gold_pct, 0, 100},
            {"peace_gold_cost", &d.peace_gold_cost, 0, 100},
            {"kin_culture", &d.kin_culture, -50, 50},          {"kin_faith", &d.kin_faith, -50, 50},
            {"kin_strangers", &d.kin_strangers, -50, 50},      {"kin_government", &d.kin_government, -50, 50},
            {"passage_influence", &d.passage_influence, 0, 50}, {"passage_relation", &d.passage_relation, -100, 100},
            {"call_influence", &d.call_influence, 0, 50},      {"call_relation", &d.call_relation, -100, 100},
            {"leader_lead", &d.leader_lead, 100, 1000},        {"leader_step", &d.leader_step, 0, 100},
            {"leader_prize", &d.leader_prize, 0, 400},         {"held_city", &d.held_city, 0, 100}, {"broken_army", &d.broken_army, 0, 100},
        };
        std::int64_t v = 0;
        for (const Field& f : fields) {
            if (!dj.contains(f.name)) continue;
            if (!read_int(dj, f.name, f.lo, f.hi, v)) return err(std::string("/diplomacy/") + f.name, "out_of_range", "");
            *f.value = static_cast<std::int32_t>(v);
        }
        d.joint_sieges = dj["joint_sieges"].as_bool(false);
        d.distant_calm = dj["distant_calm"].as_bool(false);
        for (const auto& [name, value] : {std::pair<const char*, std::uint32_t*>{"pact_seasons", &d.pact_seasons}, {"guarantee_seasons", &d.guarantee_seasons},
                                          {"passage_seasons", &d.passage_seasons}, {"leader_from", &d.leader_from}}) {
            if (!dj.contains(name)) continue;
            if (!read_int(dj, name, 1, 1000, v)) return err(std::string("/diplomacy/") + name, "out_of_range", "");
            *value = static_cast<std::uint32_t>(v);
        }
        for (const auto& [name, value] : {std::pair<const char*, std::int64_t*>{"gift_gold", &d.gift_gold_milli}, {"gift_from", &d.gift_from_milli}, {"peace_gold", &d.peace_gold_milli}}) {
            if (!dj.contains(name)) continue;
            if (!read_int(dj, name, 1, 100000, v)) return err(std::string("/diplomacy/") + name, "out_of_range", "");
            *value = v * 1000;
        }
        if (d.coalition_until > d.coalition_from) return err("/diplomacy/coalition_until", "out_of_range", "above coalition_from");
        // Vassals from the start: [["lord", "vassal"], ...]
        for (std::size_t i = 0; i < dj["vassals"].size(); ++i) {
            const Json& pair = dj["vassals"][i];
            const std::string ptr = "/diplomacy/vassals/" + std::to_string(i);
            auto lord = pair.size() == 2 ? country_by_key.find(pair[0].as_string()) : country_by_key.end();
            auto vassal = pair.size() == 2 ? country_by_key.find(pair[1].as_string()) : country_by_key.end();
            if (lord == country_by_key.end() || vassal == country_by_key.end() || lord == vassal || vassal->second == impl->player_country) {
                return err(ptr, "invalid_pair", "");
            }
            impl->country(vassal->second).overlord = lord->second;
        }
        for (const CampaignCountryState& c : impl->countries) {
            if (c.overlord != 0 && impl->country(c.overlord).overlord != 0) return err("/diplomacy/vassals", "vassal_of_vassal", c.key);
        }
        impl->threat.assign(impl->countries.size() * impl->countries.size(), 0);
    }

    // --- the sea ---
    if (j.contains("naval")) {
        const Json& nj = j["naval"];
        if (!nj.is_object() || !impl->realm.enabled) return err("/naval", "realm_required", "");
        CampaignNaval& n = impl->naval;
        n.enabled = true;
        for (std::size_t i = 0; i < nj["lanes"].size(); ++i) {
            const Json& pair = nj["lanes"][i];
            const std::string ptr = "/naval/lanes/" + std::to_string(i);
            auto a = pair.size() == 2 ? province_by_key.find(pair[0].as_string()) : province_by_key.end();
            auto b = pair.size() == 2 ? province_by_key.find(pair[1].as_string()) : province_by_key.end();
            if (a == province_by_key.end() || b == province_by_key.end()) return err(ptr, "unknown_province", "");
            const CampaignProvinceState& from = impl->provinces[a->second - 1];
            if (std::find(from.neighbors.begin(), from.neighbors.end(), b->second) == from.neighbors.end()) return err(ptr, "not_adjacent", from.key + "-" + b->first);
            if (!from.coast || !impl->provinces[b->second - 1].coast) return err(ptr, "no_coast", from.key + "-" + b->first);
            n.lanes.insert({std::min(a->second, b->second), std::max(a->second, b->second)});
        }
        std::int64_t v = 0;
        for (const auto& [name, value, lo, hi] : {std::tuple<const char*, std::int32_t*, std::int64_t, std::int64_t>{"per_coast", &n.per_coast, 0, 20},
                 {"per_port", &n.per_port, 0, 20}, {"landing_ratio", &n.landing_ratio, 50, 1000}, {"control_ratio", &n.control_ratio, 50, 1000}, {"guard_pct", &n.guard_pct, 0, 100},
                 {"sortie_pct", &n.sortie_pct, 0, 1000}, {"catch_pct", &n.catch_pct, 0, 100}, {"loss_pct", &n.loss_pct, 1, 100}, {"battle_glory", &n.battle_glory, 0, 100},
                 {"war_points", &n.war_points, 0, 100}, {"blockade_pct", &n.blockade_pct, 0, 100}, {"siege_pct", &n.siege_pct, 0, 100}}) {
            if (!nj.contains(name)) continue;
            if (!read_int(nj, name, lo, hi, v)) return err(std::string("/naval/") + name, "out_of_range", "");
            *value = static_cast<std::int32_t>(v);
        }
        if (nj.contains("ship_seasons")) {
            if (!read_int(nj, "ship_seasons", 1, 40, v)) return err("/naval/ship_seasons", "out_of_range", "1..40");
            n.ship_seasons = static_cast<std::uint32_t>(v);
        }
        for (const auto& [name, value, unit] : {std::tuple<const char*, std::int64_t*, std::int64_t>{"ship_gold", &n.ship_gold_milli, 1000}, {"ship_upkeep_milli", &n.ship_upkeep_milli, 1}, {"raid_gold", &n.raid_gold_milli, 1000}}) {
            if (!nj.contains(name)) continue;
            if (!read_int(nj, name, 0, 1000000, v)) return err(std::string("/naval/") + name, "out_of_range", "");
            *value = v * unit;
        }
        if (nj["cultures"].is_object()) {
            for (const auto& kv : nj["cultures"].members()) n.cultures[kv.first] = static_cast<std::int32_t>(kv.second.as_int(0));
        }
        if (nj["reforms"].is_object()) {
            for (const auto& kv : nj["reforms"].members()) {
                if (!impl->realm.reform(kv.first)) return err("/naval/reforms", "unknown_reform", kv.first);
                n.reforms.emplace_back(kv.first, static_cast<std::int32_t>(kv.second.as_int(0)));
            }
        }
    }

    // --- storming cities ---
    if (j.contains("assault")) {
        const Json& aj = j["assault"];
        if (!aj.is_object() || !impl->politics.leaders.enabled) return err("/assault", "leaders_required", "");
        CampaignAssault& a = impl->assault;
        a.enabled = true;
        for (const auto& [name, value] : {std::pair<const char*, std::string*>{"foot", &a.foot}, {"missiles", &a.missiles}}) {
            const CampaignUnitType* u = aj[name].is_string() ? impl->unit(aj[name].as_string()) : nullptr;
            if (!u) return err(std::string("/assault/") + name, "unknown_unit", "");
            if ((u->traits & (sim::tactics::kTraitCavalry | sim::tactics::kTraitElephant | sim::tactics::kTraitArtillery)) != 0) return err(std::string("/assault/") + name, "cannot_man_a_wall", u->key);
            *value = u->key;
        }
        std::int64_t v = 0;
        for (const auto& [name, value, lo, hi] : {std::tuple<const char*, std::int32_t*, std::int64_t, std::int64_t>{"base", &a.base, 0, 11}, {"people", &a.people, 1000, 10000000},
                 {"most", &a.most, 1, 11}, {"ai_ratio", &a.ai_ratio, 0, 10000}, {"city_ammo", &a.city_ammo, 1, 10}, {"ai_sally", &a.ai_sally, 0, 10000},
                 {"sack_people", &a.sack_people, 0, 90}, {"sack_prosperity", &a.sack_prosperity, 0, 200}, {"sack_loyalty", &a.sack_loyalty, 0, 100},
                 {"sack_fear", &a.sack_fear, 0, 100}, {"sack_relation", &a.sack_relation, -100, 0}}) {
            if (!aj.contains(name)) continue;
            if (!read_int(aj, name, lo, hi, v)) return err(std::string("/assault/") + name, "out_of_range", "");
            *value = static_cast<std::int32_t>(v);
        }
        for (const auto& [name, value, lo, hi] : {std::tuple<const char*, std::int64_t*, std::int64_t, std::int64_t>{"gate_work", &a.gate_work, 1, 10000}, {"gate_step", &a.gate_step, 0, 5000},
                 {"wall_work", &a.wall_work, 1, 1000000}, {"wall_step", &a.wall_step, 0, 1000000}, {"tower_power_milli", &a.tower_power_milli, 0, 50000}, {"tower_step_milli", &a.tower_step_milli, 0, 20000},
                 {"sack_gold_milli", &a.sack_gold_milli, 0, 100000}}) {
            if (!aj.contains(name)) continue;
            if (!read_int(aj, name, lo, hi, v)) return err(std::string("/assault/") + name, "out_of_range", "");
            *value = v;
        }
    }

    // --- ruling styles of the AI ---
    if (j.contains("ai_styles")) {
        const Json& styles = j["ai_styles"];
        if (!styles.is_array()) return err("/ai_styles", "expected_array", "");
        for (std::size_t i = 0; i < styles.size(); ++i) {
            const Json& sj = styles[i];
            const std::string ptr = "/ai_styles/" + std::to_string(i);
            CampaignAiStyle st;
            if (!sj.is_object() || !sj["key"].is_string() || sj["key"].as_string().empty()) return err(ptr, "missing_field", "key");
            st.key = sj["key"].as_string();
            for (const CampaignAiStyle& other : impl->ai_styles) {
                if (other.key == st.key) return err(ptr + "/key", "duplicate_or_empty_key", st.key);
            }
            struct Field {
                const char* name;
                std::int32_t* value;
                std::int64_t lo, hi;
            };
            const Field fields[] = {
                {"pacts", &st.pacts, 0, 8},
                {"attack_ratio", &st.attack_ratio, 10, 1000},     {"war_ratio", &st.war_ratio, 10, 1000},
                {"war_relation", &st.war_relation, -100, 100},    {"max_wars", &st.max_wars, 0, 8},
                {"war_exhaustion_limit", &st.war_exhaustion_limit, 0, 10}, {"opportunism", &st.opportunism, 0, 90},
                {"peace_exhaustion", &st.peace_exhaustion, 0, 10}, {"garrison", &st.garrison, 0, 100},
                {"capital_value", &st.capital_value, 0, 100},     {"weak_value", &st.weak_value, 0, 100},
                {"regiments_per_province", &st.regiments_per_province, 0, 1000}, {"gold_reserve", &st.gold_reserve, 0, 1000},
                {"trades", &st.trades, 0, 8},                     {"alliances", &st.alliances, 0, 2},
                {"fleet", &st.fleet, 0, 100},                     {"siege_train", &st.siege_train, 0, 16},
            };
            for (const Field& f : fields) {
                if (!sj.contains(f.name)) continue;
                std::int64_t v = 0;
                if (!read_int(sj, f.name, f.lo, f.hi, v)) return err(ptr + "/" + f.name, "out_of_range", "");
                *f.value = static_cast<std::int32_t>(v);
            }
            st.vassals = sj["vassals"].as_bool(false);
            st.guarantees = sj["guarantees"].as_bool(false);
            st.careful = sj["careful"].as_bool(false);
            st.embassies = sj["embassies"].as_bool(false);
            st.claims = sj["claims"].as_bool(false);
            st.sacks = sj["sacks"].as_bool(false);
            st.tall = sj["tall"].as_bool(false);
            st.wits = sj["wits"].as_bool(false);
            st.fleet_raids = sj["fleet_raids"].as_bool(false);
            if (sj.contains("battle")) {
                const std::string& b = sj["battle"].as_string();
                if (!Campaign::known_battle_stance(b) || b == "generals") return err(ptr + "/battle", "unknown_stance", b);
                st.battle = b == "attack" ? 1 : b == "hold" ? 2 : b == "flank" ? 3 : 0;
            }
            for (std::size_t k = 0; k < sj["build"].size(); ++k) {
                const std::string& b = sj["build"][k].as_string();
                if (impl->building_cost_milli(b) == 0) return err(ptr + "/build", "unknown_building", b);
                st.build.push_back(b);
            }
            for (std::size_t k = 0; k < sj["units"].size(); ++k) {
                const std::string& u = sj["units"][k].as_string();
                if (!impl->unit(u)) return err(ptr + "/units", "unknown_unit", u);
                st.units.push_back(u);
            }
            if (impl->realm.enabled) {
                for (std::size_t k = 0; k < sj["reforms"].size(); ++k) {
                    st.reforms.push_back(sj["reforms"][k].as_string());
                    if (!impl->realm.reform(st.reforms.back())) return err(ptr + "/reforms", "unknown_reform", st.reforms.back());
                }
                st.god = sj["god"].is_string() ? sj["god"].as_string() : "";
                if (!st.god.empty() && !impl->realm.god(st.god)) return err(ptr + "/god", "unknown_god", st.god);
            }
            for (std::size_t k = 0; k < sj["laws"].size(); ++k) {
                const std::string text = sj["laws"][k].as_string();
                const std::size_t colon = text.find(':');
                bool found = false;
                for (std::size_t l = 0; l < impl->politics.laws.size() && !found; ++l) {
                    const PolLaw& law = impl->politics.laws[l];
                    for (std::size_t o = 0; o < law.options.size() && !found; ++o) {
                        if (colon == std::string::npos || law.key != text.substr(0, colon) || law.options[o].key != text.substr(colon + 1)) continue;
                        st.laws.emplace_back(static_cast<std::int32_t>(l), static_cast<std::int32_t>(o));
                        found = true;
                    }
                }
                if (!found) return err(ptr + "/laws", "unknown_law", text);
            }
            if (sj.contains("taste")) {
                const Json& tj = sj["taste"];
                if (!impl->politics.enabled || !tj.is_object()) return err(ptr + "/taste", "expected_object", "politics");
                for (std::size_t k = 0; k < st.taste_skills.size() && k < tj["skills"].size(); ++k) {
                    st.taste_skills[k] = static_cast<std::int32_t>(tj["skills"][k].as_int(0));
                }
                if (tj["traits"].is_object()) {
                    for (const auto& kv : tj["traits"].members()) {
                        if (!impl->politics.trait(kv.first)) return err(ptr + "/taste/traits", "unknown_trait", kv.first);
                        st.taste_traits.emplace_back(kv.first, static_cast<std::int32_t>(kv.second.as_int(0)));
                    }
                }
                if (tj.contains("interest")) {
                    const std::vector<std::string>& all = impl->politics.interests;
                    const auto it = std::find(all.begin(), all.end(), tj["interest"].as_string());
                    if (it == all.end()) return err(ptr + "/taste/interest", "unknown_interest", tj["interest"].as_string());
                    st.taste_interest = static_cast<std::int32_t>(it - all.begin());
                }
            }
            impl->ai_styles.push_back(std::move(st));
        }
    }
    // --- characters of the powers: how much history, chance and the ruler decide ---
    if (j.contains("ai_character")) {
        const Json& cj = j["ai_character"];
        if (!cj.is_object() || impl->ai_styles.empty() || !impl->politics.enabled) return err("/ai_character", "expected_object", "ai_styles/politics");
        CampaignCharacters& ch = impl->characters;
        ch.enabled = true;
        auto read = [&](const Json& o, const std::string& ptr) -> std::string {
            for (const auto& [name, value] : {std::pair<const char*, std::int32_t*>{"home", &ch.home}, {"lot", &ch.lot}, {"ruler", &ch.ruler}, {"settled", &ch.settled},
                                              {"rise_cities", &ch.rise_cities}, {"minor_ambition", &ch.minor_ambition}, {"drive", &ch.drive}}) {
                if (!o.contains(name)) continue;
                std::int64_t v = 0;
                if (!read_int(o, name, 0, 1000, v)) return ptr + "/" + name;
                *value = static_cast<std::int32_t>(v);
            }
            return "";
        };
        if (const std::string bad = read(cj, "/ai_character"); !bad.empty()) return err(bad, "out_of_range", "0..1000");
        if (j.contains("characters")) {  // the choice made for this game
            bool found = false;
            for (std::size_t i = 0; i < cj["modes"].size(); ++i) {
                if (cj["modes"][i]["key"].as_string() != j["characters"].as_string()) continue;
                found = true;
                if (const std::string bad = read(cj["modes"][i], "/ai_character/modes/" + std::to_string(i)); !bad.empty()) return err(bad, "out_of_range", "0..1000");
            }
            if (!found) return err("/characters", "unknown_characters", j["characters"].as_string());
        }
    }
    for (const CampaignCountryState& c : impl->countries) {
        bool known = c.ai_style.empty();
        for (const CampaignAiStyle& st : impl->ai_styles) known = known || st.key == c.ai_style;
        if (!known) return err("/countries/" + std::to_string(c.id - 1) + "/ai_style", "unknown_ai_style", c.ai_style);
    }
    for (std::size_t i = 0; i < impl->politics.traits.size(); ++i) {
        const std::string& style = impl->politics.traits[i].gift.style;
        bool known = style.empty() || impl->ai_styles.empty();
        for (const CampaignAiStyle& st : impl->ai_styles) known = known || st.key == style;
        if (!known) return err("/politics/traits/" + std::to_string(i) + "/gift/style", "unknown_ai_style", style);
    }

    // --- wars: "wars" array (multi-country) or legacy single "war" object ---
    {
        auto add_war = [&](const Json& wj, const std::string& ptr) -> Error {
            if (!wj.is_object() || !wj["a"].is_string() || !wj["b"].is_string()) {
                return err(ptr, "expected_object", "a/b");
            }
            auto wa = country_by_key.find(wj["a"].as_string());
            auto wb = country_by_key.find(wj["b"].as_string());
            if (wa == country_by_key.end() || wb == country_by_key.end() || wa->second == wb->second) {
                return err(ptr, "invalid_belligerents", "");
            }
            CampaignWarState ws;
            ws.a = std::min(wa->second, wb->second);
            ws.b = std::max(wa->second, wb->second);
            ws.active = wj["active"].as_bool(true);
            std::int64_t started = 1;
            if (!read_int(wj, "started_season", 1, 100000, started)) return err(ptr + "/started_season", "out_of_range", "");
            ws.started_season = static_cast<std::uint32_t>(started);
            for (const CampaignWarState& existing : impl->wars) {
                if (existing.a == ws.a && existing.b == ws.b) return err(ptr, "duplicate_war", wj["a"].as_string() + "-" + wj["b"].as_string());
            }
            impl->wars.push_back(ws);
            return Error{};
        };
        if (j.contains("wars")) {
            const Json& ws = j["wars"];
            if (!ws.is_array()) return err("/wars", "expected_array", "");
            for (std::size_t i = 0; i < ws.size(); ++i) {
                Error e = add_war(ws[i], "/wars/" + std::to_string(i));
                if (!e.key.empty() || !e.field.empty()) return e;
            }
        } else if (j.contains("war")) {
            Error e = add_war(j["war"], "/war");
            if (!e.key.empty() || !e.field.empty()) return e;
        }
        std::sort(impl->wars.begin(), impl->wars.end(), [](const CampaignWarState& x, const CampaignWarState& y) {
            if (x.a != y.a) return x.a < y.a;
            return x.b < y.b;
        });
    }

    // --- base relations (optional): [{a,b,value}] ---
    if (j.contains("relations")) {
        const Json& rel = j["relations"];
        if (!rel.is_array()) return err("/relations", "expected_array", "");
        for (std::size_t i = 0; i < rel.size(); ++i) {
            const Json& rj = rel[i];
            const std::string ptr = "/relations/" + std::to_string(i);
            if (!rj.is_object() || !rj["a"].is_string() || !rj["b"].is_string()) return err(ptr, "expected_object", "a/b/value");
            auto ca = country_by_key.find(rj["a"].as_string());
            auto cb = country_by_key.find(rj["b"].as_string());
            if (ca == country_by_key.end() || cb == country_by_key.end() || ca->second == cb->second) {
                return err(ptr, "invalid_pair", "");
            }
            std::int64_t val = 0;
            if (!read_int(rj, "value", -100, 100, val)) return err(ptr + "/value", "out_of_range", "-100..100");
            const std::uint32_t a = std::min(ca->second, cb->second);
            const std::uint32_t b = std::max(ca->second, cb->second);
            if (impl->base_relations.count({a, b}) != 0) return err(ptr, "duplicate_relation", "");
            impl->base_relations[{a, b}] = static_cast<std::int32_t>(val);
        }
    }
    // Old start season field check follows victory parsing (needs seasons_total).

    // --- initial defensive alliances (optional): [["a","b"], ...] ---
    if (j.contains("alliances")) {
        const Json& al = j["alliances"];
        if (!al.is_array()) return err("/alliances", "expected_array", "");
        for (std::size_t i = 0; i < al.size(); ++i) {
            const Json& pair = al[i];
            const std::string ptr = "/alliances/" + std::to_string(i);
            if (!pair.is_array() || pair.size() != 2 || !pair[0].is_string() || !pair[1].is_string()) {
                return err(ptr, "expected_pair", "");
            }
            auto ca = country_by_key.find(pair[0].as_string());
            auto cb = country_by_key.find(pair[1].as_string());
            if (ca == country_by_key.end() || cb == country_by_key.end() || ca->second == cb->second) {
                return err(ptr, "invalid_pair", "");
            }
            const auto key = std::make_pair(std::min(ca->second, cb->second), std::max(ca->second, cb->second));
            if (std::find(impl->alliances.begin(), impl->alliances.end(), key) != impl->alliances.end()) {
                return err(ptr, "duplicate_alliance", "");
            }
            impl->alliances.push_back(key);
        }
        std::sort(impl->alliances.begin(), impl->alliances.end());
    }

    // --- victory rules ---
    const Json& vic = j["victory"];
    if (!vic.is_object()) return err("/victory", "expected_object", "");
    auto vp = country_by_key.find(vic["player_country"].as_string());
    if (vp == country_by_key.end() || vp->second != impl->player_country) {
        return err("/victory/player_country", "wrong_player_country", vic["player_country"].as_string());
    }
    std::int64_t seasons = 0;
    if (!read_int(vic, "seasons", 1, 1000, seasons)) return err("/victory/seasons", "out_of_range", "1..1000");
    impl->victory.seasons = static_cast<std::uint32_t>(seasons);
    impl->seasons_total = impl->victory.seasons;
    impl->victory.player_country = impl->player_country;
    if (vic.contains("mode")) {
        if (!vic["mode"].is_string()) return err("/victory/mode", "expected_string", "");
        impl->victory.mode = vic["mode"].as_string();
        if (impl->victory.mode != "objectives" && impl->victory.mode != "glory") {
            return err("/victory/mode", "unknown_mode", impl->victory.mode);
        }
    } else {
        impl->victory.mode = "objectives";
    }
    impl->victory.require_original_capital = vic["require_original_capital"].as_bool(impl->victory.mode == "objectives");
    impl->victory.original_capital = impl->country(impl->player_country).original_capital;
    const Json& fortresses = vic["fortresses"];
    if (!fortresses.is_null() && !fortresses.is_array()) return err("/victory/fortresses", "expected_array", "");
    for (std::size_t i = 0; i < fortresses.size(); ++i) {
        auto it = province_by_key.find(fortresses[i].as_string());
        if (it == province_by_key.end()) return err("/victory/fortresses/" + std::to_string(i), "unknown_province", fortresses[i].as_string());
        impl->victory.fortresses.push_back(it->second);
    }
    std::int64_t needed = 0;
    if (vic.contains("fortresses_needed")) {
        if (!read_int(vic, "fortresses_needed", 0, static_cast<std::int64_t>(impl->victory.fortresses.size()), needed)) {
            return err("/victory/fortresses_needed", "out_of_range", "");
        }
    } else if (impl->victory.mode == "objectives") {
        return err("/victory/fortresses_needed", "missing_field", "");
    }
    impl->victory.fortresses_needed = static_cast<std::uint32_t>(needed);
    if (vic.contains("glory")) {
        const Json& gj = vic["glory"];
        if (!gj.is_object()) return err("/victory/glory", "expected_object", "");
        CampaignGloryRules& g = impl->glory;
        g.enabled = true;
        const std::pair<const char*, std::int32_t*> fields[] = {
            {"battle", &g.battle},   {"outnumbered", &g.outnumbered},   {"battle_min_men", &g.battle_min_men},
            {"city", &g.city},       {"capital", &g.capital},           {"annexed_city", &g.annexed_city},
            {"annexed_capital", &g.annexed_capital}, {"great_work", &g.great_work},
            {"flourishing_max", &g.flourishing_max}, {"flourishing_from", &g.flourishing_from},
            {"conquest", &g.conquest}, {"conquest_max", &g.conquest_max}, {"great_works_max", &g.great_works_max},
        };
        for (const auto& [name, value] : fields) {
            std::int64_t v = 0;
            if (gj.contains(name) && !read_int(gj, name, 0, 100000, v)) {
                return err(std::string("/victory/glory/") + name, "out_of_range", "");
            }
            *value = static_cast<std::int32_t>(v);
        }
        // These keep the usual rules when they are left out.
        std::int64_t v = 0;
        for (const auto& [name, value] : {std::pair<const char*, std::int32_t*>{"trades_max", &g.trades_max}, {"stable", &g.stable}}) {
            if (!gj.contains(name)) continue;
            if (!read_int(gj, name, 0, 1000, v)) return err(std::string("/victory/glory/") + name, "out_of_range", "0..1000");
            *value = static_cast<std::int32_t>(v);
        }
        if (gj.contains("early_capitals")) {
            const auto great = std::count_if(impl->countries.begin(), impl->countries.end(), [](const CampaignCountryState& c) { return !c.minor; });
            if (!read_int(gj, "early_capitals", 2, great, v)) return err("/victory/glory/early_capitals", "out_of_range", "2.." + std::to_string(great));
            g.early_capitals = static_cast<std::uint32_t>(v);
        }
        if (gj.contains("early_seasons")) {
            if (!read_int(gj, "early_seasons", 1, 1000, v)) return err("/victory/glory/early_seasons", "out_of_range", "1..1000");
            g.early_seasons = static_cast<std::uint32_t>(v);
        }
        if (g.conquest > 0) {
            impl->start_cities.assign(impl->countries.size(), 0);
            for (const CampaignProvinceState& p : impl->provinces) ++impl->start_cities[p.owner - 1];
        }
    }
    {
        std::int64_t start_season = 1;
        if (j.contains("start_season") && !read_int(j, "start_season", 1, 1000, start_season)) {
            return err("/start_season", "out_of_range", "1..1000");
        }
        if (start_season > static_cast<std::int64_t>(impl->seasons_total)) {
            return err("/start_season", "after_campaign_end", std::to_string(start_season));
        }
        impl->season = static_cast<std::uint32_t>(start_season);
    }

    // --- graph and Ledger accounts ---
    impl->graph.resize(static_cast<std::uint32_t>(impl->provinces.size()));
    for (const auto& p : impl->provinces) {
        for (std::uint32_t n : p.neighbors) impl->graph.add_edge(p.id - 1, n - 1, 1);
    }
    impl->graph.finalize();
    impl->setup_accounts_and_initial_posts();
    if (impl->realm.enabled) {
        // Borderlands start mixed: a tenth of the people keep the faith of each neighbouring tradition.
        std::vector<std::vector<std::int32_t>> mixed;
        for (const auto& p : impl->provinces) {
            const std::size_t own = static_cast<std::size_t>(impl->realm.tradition_of(p.culture));
            std::vector<std::int32_t> faith = p.faith;
            for (std::uint32_t n : p.neighbors) {
                const std::size_t t = static_cast<std::size_t>(impl->realm.tradition_of(impl->provinces[n - 1].culture));
                if (t == own || faith[t] != 0 || faith[own] <= 70) continue;
                faith[t] = 10;
                faith[own] -= 10;
            }
            mixed.push_back(std::move(faith));
        }
        for (std::size_t i = 0; i < mixed.size(); ++i) {
            impl->provinces[i].faith = std::move(mixed[i]);
            impl->refresh_defence(impl->provinces[i]);
            impl->provinces[i].resilience = impl->provinces[i].max_resilience;
        }
    }
    impl->setup_politics();
    impl->open_season();
    impl->world_sync();
    return Result<Campaign>(Campaign(std::move(impl)));
}

Campaign::Campaign(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Campaign::Campaign(Campaign&&) noexcept = default;
Campaign& Campaign::operator=(Campaign&&) noexcept = default;
Campaign::~Campaign() = default;

CampaignView Campaign::view() const {
    // The real state holds only the queued P1 drafts; project them as if applied at P2 so the
    // UI and tests see the resulting queues, treasury, relations, claims and wars. The checksum
    // stays that of the real state (including its pending draft list).
    if (impl_->pending_orders.empty()) return impl_->build_view();
    std::unique_ptr<Impl> copy(new Impl(*impl_));
    copy->replay_pending_drafts();
    copy->pending_orders.clear();
    CampaignView v = copy->build_view();
    v.pending_orders = impl_->pending_order_labels();
    v.log = impl_->log;  // journal only records effects once they are applied at P2
    v.checksum = impl_->compute_checksum();
    return v;
}
Result<Campaign> Campaign::clone() const {
    auto copy = std::make_unique<Impl>(*impl_);
    return Result<Campaign>(Campaign(std::move(copy)));
}
std::uint32_t Campaign::season() const { return impl_->season; }
SeasonStage Campaign::stage() const { return impl_->stage; }
bool Campaign::finished() const { return impl_->finished; }
bool Campaign::battle_ready() const { return !impl_->pending_encounters.empty(); }
std::uint64_t Campaign::checksum() const { return impl_->compute_checksum(); }
std::int32_t Campaign::relation_value(std::uint32_t a, std::uint32_t b) const { return impl_->relation_value(a, b); }
bool Campaign::allied(std::uint32_t a, std::uint32_t b) const { return impl_->allied(a, b); }

}  // namespace sim::imperium
