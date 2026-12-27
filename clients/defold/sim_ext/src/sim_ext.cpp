// sim_ext — native bridge between the Defold client and Imperium's C++ core.
// The only file in the project allowed to depend on dmsdk (architecture §8).
//
// Lua module `sim` (prototype slice over games/imperium/session):
//   sim.open(profile, scenario, options) -> handle, view | nil, error
//   sim.query(handle, request)           -> view | nil, error
//   sim.submit(handle, envelope)         -> receipt | nil, error
//   sim.advance(handle, units)           -> progress | nil, error
//   sim.write_frame(handle)              -> flat array | nil, error
//   sim.battle_plan(handle)              -> the player's plan of a campaign battle | nil, error
//   sim.battle_orders(handle)            -> what the player's regiments are doing during the battle | nil, error
//   sim.battle_report(handle)            -> what every regiment has done | nil, error
//   sim.close(handle)                    -> true
//   sim.preview / sim.save / sim.restore -> nil, {code="UNSUPPORTED"} (next stages)
//
// Errors are tables { code, field, key, detail }; codes match architecture §4.
// 64-bit values (checksum, seed) are returned as strings to avoid Lua number loss.

#define LIB_NAME "SimExt"
#define MODULE_NAME "sim"

#include <dmsdk/sdk.h>

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>

#include "foundation/result.hpp"
#include "session/session.hpp"

namespace {

struct Registry {
    std::map<int, std::unique_ptr<sim::imperium::Session>> sessions;
    int next_handle = 1;
};

// One registry per engine context; cleared in Finalize.
Registry g_registry;

int push_error(lua_State* L, const char* code, const std::string& field, const std::string& key,
               const std::string& detail) {
    lua_pushnil(L);
    lua_newtable(L);
    lua_pushstring(L, code);
    lua_setfield(L, -2, "code");
    lua_pushstring(L, field.c_str());
    lua_setfield(L, -2, "field");
    lua_pushstring(L, key.c_str());
    lua_setfield(L, -2, "key");
    lua_pushstring(L, detail.c_str());
    lua_setfield(L, -2, "detail");
    return 2;
}

int push_foundation_error(lua_State* L, const sim::foundation::Error& e) {
    return push_error(L, sim::foundation::to_string(e.code), e.field, e.key, e.detail);
}

// Lua 5.1 numbers are doubles, and lua_isnumber/lua_isstring also accept numeric strings: every
// reader below checks lua_type first and range-checks before casting.

// An integral number in [lo, hi] (no NaN, no fraction).
bool read_integral(lua_State* L, int index, double lo, double hi, double& out) {
    if (lua_type(L, index) != LUA_TNUMBER) return false;
    const double v = lua_tonumber(L, index);
    if (!(v >= lo && v <= hi) || static_cast<double>(static_cast<long long>(v)) != v) return false;
    out = v;
    return true;
}

// Decimal digits only, no sign, no overflow (64-bit values travel as strings).
bool parse_u64(const char* s, std::uint64_t& out) {
    if (s == nullptr || *s == '\0') return false;
    std::uint64_t v = 0;
    for (; *s != '\0'; ++s) {
        if (*s < '0' || *s > '9') return false;
        const std::uint64_t d = static_cast<std::uint64_t>(*s - '0');
        if (v > (UINT64_MAX - d) / 10) return false;
        v = v * 10 + d;
    }
    out = v;
    return true;
}

// The string value at index without converting numbers in place (which breaks lua_next).
std::string scalar_to_string(lua_State* L, int index) {
    switch (lua_type(L, index)) {
        case LUA_TSTRING: {
            std::size_t len = 0;
            const char* s = lua_tolstring(L, index, &len);
            return std::string(s, len);
        }
        case LUA_TNUMBER: {
            const double v = lua_tonumber(L, index);
            char buf[64];
            if (v >= -9007199254740992.0 && v <= 9007199254740992.0 &&
                static_cast<double>(static_cast<long long>(v)) == v) {
                std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(v));
            } else {
                std::snprintf(buf, sizeof(buf), "%.17g", v);
            }
            return buf;
        }
        case LUA_TBOOLEAN:
            return lua_toboolean(L, index) ? "true" : "false";
        default:
            return std::string();
    }
}

sim::imperium::Session* get_session(lua_State* L, int index) {
    double h = 0;
    if (!read_integral(L, index, 1.0, 2147483647.0, h)) return nullptr;
    const int handle = static_cast<int>(h);
    auto it = g_registry.sessions.find(handle);
    return it == g_registry.sessions.end() ? nullptr : it->second.get();
}

void push_string_field(lua_State* L, const char* key, const std::string& value) {
    lua_pushstring(L, value.c_str());
    lua_setfield(L, -2, key);
}

void push_int_field(lua_State* L, const char* key, std::int64_t value) {
    lua_pushnumber(L, static_cast<lua_Number>(value));
    lua_setfield(L, -2, key);
}

void push_string_list(lua_State* L, const char* key, const std::vector<std::string>& list) {
    lua_newtable(L);
    for (std::size_t i = 0; i < list.size(); ++i) {
        lua_pushstring(L, list[i].c_str());
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setfield(L, -2, key);
}

static void push_bool_field(lua_State* L, const char* name, bool value) {
    lua_pushboolean(L, value ? 1 : 0);
    lua_setfield(L, -2, name);
}
static void push_int_list(lua_State* L, const char* name, const std::vector<std::int32_t>& list) {
    lua_newtable(L);
    for (std::size_t i = 0; i < list.size(); ++i) {
        lua_pushinteger(L, static_cast<lua_Integer>(list[i]));
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setfield(L, -2, name);
}

// Leaves the table of a vote on the stack.
static void push_vote(lua_State* L, const sim::imperium::CampaignVoteView& v) {
    lua_newtable(L);
    push_int_list(L, "scores", v.scores);
    push_int_field(L, "people", v.people);
    push_int_field(L, "yes", v.yes);
    push_int_field(L, "no", v.no);
    lua_pushboolean(L, v.passes ? 1 : 0);
    lua_setfield(L, -2, "passes");
}

void push_goal(lua_State* L, const sim::imperium::CampaignGoalView& g) {
    lua_newtable(L);
    push_string_field(L, "key", g.key);
    push_int_field(L, "progress", g.progress);
    push_int_field(L, "count", g.count);
}

void push_hex64(lua_State* L, const char* key, std::uint64_t value) {
    char hex[32];
    std::snprintf(hex, sizeof(hex), "0x%016llx", static_cast<unsigned long long>(value));
    lua_pushstring(L, hex);
    lua_setfield(L, -2, key);
}

void push_campaign_view(lua_State* L, const sim::imperium::CampaignView& cv) {
    lua_newtable(L);
    lua_pushboolean(L, cv.finished ? 1 : 0);
    lua_setfield(L, -2, "finished");
    lua_pushboolean(L, cv.played_on ? 1 : 0);
    lua_setfield(L, -2, "played_on");
    lua_pushinteger(L, static_cast<lua_Integer>(cv.winner_country));
    lua_setfield(L, -2, "winner_country");
    push_string_field(L, "end_reason", cv.end_reason);
    push_string_field(L, "battle_stance", cv.battle_stance);
    lua_pushboolean(L, cv.assaults ? 1 : 0);
    lua_setfield(L, -2, "assaults");
    push_int_field(L, "battle_city", cv.battle_city);
    lua_pushboolean(L, cv.battle_sally ? 1 : 0);
    lua_setfield(L, -2, "battle_sally");
    lua_pushboolean(L, cv.battle_orders ? 1 : 0);
    lua_setfield(L, -2, "battle_orders");
    lua_pushinteger(L, static_cast<lua_Integer>(cv.season));
    lua_setfield(L, -2, "season");
    lua_pushinteger(L, static_cast<lua_Integer>(cv.seasons_total));
    lua_setfield(L, -2, "seasons_total");
    push_string_field(L, "season_name", cv.season_name);
    push_int_field(L, "year", cv.year);
    push_int_field(L, "teach_gold", cv.teach_gold);
    push_string_field(L, "stage", sim::imperium::to_string(cv.stage));
    lua_pushinteger(L, static_cast<lua_Integer>(cv.player_country));
    lua_setfield(L, -2, "player_country");
    push_hex64(L, "checksum", cv.checksum);

    lua_newtable(L);  // event
    lua_pushboolean(L, cv.event.pending ? 1 : 0);
    lua_setfield(L, -2, "pending");
    push_string_field(L, "event_key", cv.event.event_key);
    push_string_field(L, "title_key", cv.event.title_key);
    push_int_field(L, "house", cv.event.house);
    push_int_field(L, "person", cv.event.person);
    push_int_field(L, "city", cv.event.city);
    lua_pushinteger(L, static_cast<lua_Integer>(cv.event.chosen_choice));
    lua_setfield(L, -2, "chosen_choice");
    lua_newtable(L);
    for (std::size_t i = 0; i < cv.event.choice_keys.size(); ++i) {
        lua_pushstring(L, cv.event.choice_keys[i].c_str());
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setfield(L, -2, "choice_keys");
    lua_newtable(L);
    for (std::size_t i = 0; i < cv.event.choice_available.size(); ++i) {
        lua_pushboolean(L, cv.event.choice_available[i] ? 1 : 0);
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setfield(L, -2, "choice_available");
    lua_setfield(L, -2, "event");

    lua_newtable(L);  // countries
    for (std::size_t i = 0; i < cv.countries.size(); ++i) {
        const sim::imperium::CampaignCountryView& c = cv.countries[i];
        lua_newtable(L);
        lua_pushinteger(L, static_cast<lua_Integer>(c.id));
        lua_setfield(L, -2, "id");
        push_string_field(L, "key", c.key);
        push_string_field(L, "name_key", c.name_key);
        push_string_field(L, "school", c.school);
        push_string_field(L, "culture", c.culture);
        lua_pushinteger(L, static_cast<lua_Integer>(c.original_capital));
        lua_setfield(L, -2, "original_capital");
        lua_pushinteger(L, static_cast<lua_Integer>(c.capital));
        lua_setfield(L, -2, "capital");
        lua_pushboolean(L, c.is_player ? 1 : 0);
        lua_setfield(L, -2, "is_player");
        lua_pushboolean(L, c.minor ? 1 : 0);
        lua_setfield(L, -2, "minor");
        lua_pushboolean(L, c.crisis ? 1 : 0);
        lua_setfield(L, -2, "crisis");
        push_string_field(L, "ai_style", c.ai_style);
        push_int_field(L, "ambition", c.ambition);
        push_int_field(L, "kinship", c.kinship);
        push_string_field(L, "faith", c.faith);
        push_string_field(L, "reform", c.reform);
        push_int_field(L, "reform_points", c.reform_points);
        lua_newtable(L);
        for (std::size_t k = 0; k < c.reforms.size(); ++k) {
            lua_pushstring(L, c.reforms[k].c_str());
            lua_rawseti(L, -2, static_cast<int>(k + 1));
        }
        lua_setfield(L, -2, "reforms");
        push_int_field(L, "piety", c.piety);
        push_string_field(L, "rite", c.rite);
        push_int_field(L, "rite_until", c.rite_until);
        push_int_field(L, "build_discount", c.build_discount);
        push_int_field(L, "reform_cost", c.reform_cost);
        push_string_field(L, "government", c.government);
        push_int_field(L, "concord", c.concord);
        push_int_field(L, "next_election", c.next_election);
        push_int_field(L, "backed_house", c.backed_house);
        push_int_field(L, "games_cost_milli", c.games_cost_milli);
        push_int_field(L, "games_ready", c.games_ready);
        push_int_field(L, "trade_value_milli", c.trade_value_milli);
        push_int_field(L, "ships", c.ships);
        push_int_field(L, "ships_building", c.ships_building);
        push_int_field(L, "ships_left", c.ships_left);
        push_int_field(L, "ship_places", c.ship_places);
        push_int_field(L, "ship_yards", c.ship_yards);
        push_int_field(L, "sea_power", c.sea_power);
        push_string_field(L, "fleet_task", c.fleet_task);
        push_int_field(L, "fleet_target", c.fleet_target);
        push_int_field(L, "blockaded_by", c.blockaded_by);
        push_int_field(L, "overlord", c.overlord);
        push_int_field(L, "coalition", c.coalition);
        push_int_field(L, "fears_us", c.fears_us);
        push_int_field(L, "feared", c.feared);
        push_int_field(L, "peace_gold_milli", c.peace_gold_milli);
        lua_newtable(L);
        for (std::size_t k = 0; k < c.laws.size(); ++k) {
            lua_newtable(L);
            push_string_field(L, "key", c.laws[k].key);
            push_int_field(L, "option", c.laws[k].option);
            push_int_field(L, "ready", c.laws[k].ready);
            lua_newtable(L);
            for (std::size_t o = 0; o < c.laws[k].options.size(); ++o) {
                push_vote(L, c.laws[k].options[o]);
                lua_rawseti(L, -2, static_cast<int>(o + 1));
            }
            lua_setfield(L, -2, "options");
            lua_rawseti(L, -2, static_cast<int>(k + 1));
        }
        lua_setfield(L, -2, "laws");
        lua_newtable(L);
        push_string_field(L, "law", c.bill.law);
        push_int_field(L, "option", c.bill.option);
        push_int_field(L, "vote_season", c.bill.vote_season);
        push_int_list(L, "persuaded", c.bill.persuaded);
        push_vote(L, c.bill.vote);
        lua_setfield(L, -2, "vote");
        lua_setfield(L, -2, "bill");
        push_int_field(L, "demand_house", c.demand_house);
        push_int_field(L, "demand_until", c.demand_until);
        push_goal(L, c.demand);
        lua_setfield(L, -2, "demand");
        lua_newtable(L);
        for (std::size_t k = 0; k < c.ambitions.size(); ++k) {
            push_goal(L, c.ambitions[k]);
            lua_rawseti(L, -2, static_cast<int>(k + 1));
        }
        lua_setfield(L, -2, "ambitions");
        push_string_list(L, "ambitions_done", c.ambitions_done);
        lua_newtable(L);
        for (std::size_t k = 0; k < c.houses.size(); ++k) {
            const auto& h = c.houses[k];
            lua_newtable(L);
            push_string_field(L, "key", h.key);
            push_string_field(L, "interest", h.interest);
            push_int_field(L, "influence", h.influence);
            push_int_field(L, "favour", h.favour);
            push_int_field(L, "plot", h.plot);
            push_string_list(L, "privileges", h.privileges);
            push_int_field(L, "gift_milli", h.gift_milli);
            push_int_field(L, "loan_milli", h.loan_milli);
            push_int_field(L, "loan_payment_milli", h.loan_payment_milli);
            push_int_field(L, "loan_offer_milli", h.loan_offer_milli);
            push_int_field(L, "seat", h.seat);
            push_int_field(L, "claim", h.claim);
            push_bool_field(L, "content", h.content);
            push_bool_field(L, "fulfilled", h.fulfilled);
            push_int_field(L, "dream", h.dream);
            push_int_field(L, "dream_goal", h.dream_goal);
            lua_newtable(L);
            for (std::size_t m = 0; m < h.mood.size(); ++m) {
                lua_newtable(L);
                push_string_field(L, "key", h.mood[m].first);
                push_int_field(L, "value", h.mood[m].second);
                lua_rawseti(L, -2, static_cast<int>(m + 1));
            }
            lua_setfield(L, -2, "mood");
            lua_rawseti(L, -2, static_cast<int>(k + 1));
        }
        lua_setfield(L, -2, "houses");
        lua_newtable(L);
        for (std::size_t k = 0; k < c.people.size(); ++k) {
            const auto& p = c.people[k];
            lua_newtable(L);
            push_int_field(L, "id", p.id);
            push_int_field(L, "house", p.house);
            push_int_field(L, "name", p.name);
            push_int_field(L, "target", p.target);
            push_int_field(L, "years", p.years);
            push_int_field(L, "victories", p.victories);
            push_string_field(L, "trait", p.trait);
            push_string_list(L, "traits", p.traits);
            push_string_field(L, "office", p.office);
            push_int_field(L, "parent", p.parent);
            push_int_field(L, "parent_name", p.parent_name);
            lua_pushboolean(L, p.minor);
            lua_setfield(L, -2, "minor");
            lua_pushboolean(L, p.barred);
            lua_setfield(L, -2, "barred");
            push_string_field(L, "teaching", p.teaching);
            lua_newtable(L);
            for (std::size_t s = 0; s < p.skills.size(); ++s) {
                lua_pushinteger(L, static_cast<lua_Integer>(p.skills[s]));
                lua_rawseti(L, -2, static_cast<int>(s + 1));
            }
            lua_setfield(L, -2, "skills");
            lua_rawseti(L, -2, static_cast<int>(k + 1));
        }
        lua_setfield(L, -2, "people");
        push_int_field(L, "authority", c.authority);
        push_int_field(L, "ruler_army", c.ruler_army);
        push_int_field(L, "ruler_fame", c.ruler_fame);
        push_int_field(L, "regent", c.regent);
        push_int_field(L, "heir", c.heir);
        push_int_field(L, "claim", c.claim);
        push_string_field(L, "claim_grade", c.claim_grade);
        lua_pushboolean(L, c.heir_named);
        lua_setfield(L, -2, "heir_named");
        lua_newtable(L);
        for (std::size_t k = 0; k < c.claim_parts.size(); ++k) {
            lua_newtable(L);
            push_string_field(L, "key", c.claim_parts[k].first);
            push_int_field(L, "value", c.claim_parts[k].second);
            lua_rawseti(L, -2, static_cast<int>(k + 1));
        }
        lua_setfield(L, -2, "claim_parts");
        lua_newtable(L);
        for (const auto& e : c.ruler_effects) push_int_field(L, e.first.c_str(), e.second);
        lua_setfield(L, -2, "ruler_effects");
        lua_newtable(L);
        for (std::size_t k = 0; k < c.authority_parts.size(); ++k) {
            lua_newtable(L);
            push_string_field(L, "key", c.authority_parts[k].first);
            push_int_field(L, "value", c.authority_parts[k].second);
            lua_rawseti(L, -2, static_cast<int>(k + 1));
        }
        lua_setfield(L, -2, "authority_parts");
        lua_newtable(L);
        const std::pair<const char*, std::int64_t> budget[] = {
            {"taxes", c.budget.taxes},       {"industry", c.budget.industry},   {"trade", c.budget.trade},
            {"administration", c.budget.administration}, {"buildings", c.budget.buildings}, {"army", c.budget.army},
            {"gold", c.budget.gold},         {"harvest", c.budget.harvest},     {"cities", c.budget.cities},
            {"rations", c.budget.rations},   {"grain", c.budget.grain},         {"research", c.budget.research},
            {"influence", c.budget.influence}, {"piety", c.budget.piety}, {"waste", c.budget.waste}, {"spoiled", c.budget.spoiled},
            {"goods", c.budget.goods},       {"loans", c.budget.loans},
            {"tribute", c.budget.tribute}, {"fleet", c.budget.fleet},
        };
        for (const auto& line : budget) push_int_field(L, line.first, line.second);
        lua_setfield(L, -2, "budget");
        lua_pushboolean(L, c.eliminated ? 1 : 0);
        lua_setfield(L, -2, "eliminated");
        lua_pushinteger(L, static_cast<lua_Integer>(c.gold_milli));
        lua_setfield(L, -2, "gold_milli");
        lua_pushinteger(L, static_cast<lua_Integer>(c.grain_milli));
        lua_setfield(L, -2, "grain_milli");
        lua_pushinteger(L, static_cast<lua_Integer>(c.recruits));
        lua_setfield(L, -2, "recruits");
        lua_pushinteger(L, static_cast<lua_Integer>(c.influence));
        lua_setfield(L, -2, "influence");
        lua_pushinteger(L, static_cast<lua_Integer>(c.glory));
        lua_setfield(L, -2, "glory");
        lua_pushinteger(L, static_cast<lua_Integer>(c.tax_rate_bp));
        lua_setfield(L, -2, "tax_rate_bp");
        lua_pushinteger(L, static_cast<lua_Integer>(c.war_exhaustion));
        lua_setfield(L, -2, "war_exhaustion");
        lua_pushinteger(L, static_cast<lua_Integer>(c.negative_streak));
        lua_setfield(L, -2, "negative_streak");
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setfield(L, -2, "countries");

    lua_newtable(L);  // provinces
    for (std::size_t i = 0; i < cv.provinces.size(); ++i) {
        const sim::imperium::CampaignProvinceView& p = cv.provinces[i];
        lua_newtable(L);
        lua_pushinteger(L, static_cast<lua_Integer>(p.id));
        lua_setfield(L, -2, "id");
        push_string_field(L, "key", p.key);
        push_string_field(L, "name_key", p.name_key);
        push_string_field(L, "terrain", p.terrain);
        push_string_field(L, "culture", p.culture);
        push_string_field(L, "goods", p.goods);
        lua_pushinteger(L, static_cast<lua_Integer>(p.owner));
        lua_setfield(L, -2, "owner");
        lua_pushinteger(L, static_cast<lua_Integer>(p.controller));
        lua_setfield(L, -2, "controller");
        lua_pushboolean(L, p.fortress ? 1 : 0);
        lua_setfield(L, -2, "fortress");
        lua_pushboolean(L, p.occupied ? 1 : 0);
        lua_setfield(L, -2, "occupied");
        lua_pushboolean(L, p.has_walls ? 1 : 0);
        lua_setfield(L, -2, "has_walls");
        lua_pushboolean(L, p.famine ? 1 : 0);
        lua_setfield(L, -2, "famine");
        lua_pushboolean(L, p.besieged ? 1 : 0);
        lua_setfield(L, -2, "besieged");
        push_string_field(L, "build_queued", p.build_queued);
        lua_pushinteger(L, static_cast<lua_Integer>(p.build_left));
        lua_setfield(L, -2, "build_left");
        push_string_field(L, "recruit_queued", p.recruit_queued);
        lua_pushinteger(L, static_cast<lua_Integer>(p.recruit_left));
        lua_setfield(L, -2, "recruit_left");
        lua_pushinteger(L, static_cast<lua_Integer>(p.growth_remainder_milli));
        lua_setfield(L, -2, "growth_remainder_milli");
        lua_pushinteger(L, static_cast<lua_Integer>(p.recruit_remainder_milli));
        lua_setfield(L, -2, "recruit_remainder_milli");
        lua_pushinteger(L, static_cast<lua_Integer>(p.population));
        lua_setfield(L, -2, "population");
        lua_pushinteger(L, static_cast<lua_Integer>(p.loyalty));
        lua_setfield(L, -2, "loyalty");
        lua_pushinteger(L, static_cast<lua_Integer>(p.autonomy));
        lua_setfield(L, -2, "autonomy");
        lua_pushinteger(L, static_cast<lua_Integer>(p.resilience));
        lua_setfield(L, -2, "resilience");
        lua_pushinteger(L, static_cast<lua_Integer>(p.max_resilience));
        lua_setfield(L, -2, "max_resilience");
        lua_newtable(L);
        for (std::size_t b = 0; b < p.buildings.size(); ++b) {
            lua_pushstring(L, p.buildings[b].c_str());
            lua_rawseti(L, -2, static_cast<int>(b + 1));
        }
        lua_setfield(L, -2, "buildings");
        lua_newtable(L);
        for (std::size_t b = 0; b < p.levels.size(); ++b) {
            lua_pushinteger(L, static_cast<lua_Integer>(p.levels[b]));
            lua_rawseti(L, -2, static_cast<int>(b + 1));
        }
        lua_setfield(L, -2, "levels");
        push_int_field(L, "slots", p.slots);
        lua_pushboolean(L, p.coast ? 1 : 0);
        lua_setfield(L, -2, "coast");
        push_int_field(L, "prosperity", p.prosperity);
        push_int_field(L, "prosperity_target", p.prosperity_target);
        push_int_field(L, "policy", p.policy);
        push_int_field(L, "policy_season", p.policy_season);
        push_int_field(L, "gold_milli", p.gold_milli);
        push_int_field(L, "grain_milli", p.grain_milli);
        lua_newtable(L);
        for (std::size_t f = 0; f < p.faith.size(); ++f) {
            lua_pushinteger(L, static_cast<lua_Integer>(p.faith[f]));
            lua_rawseti(L, -2, static_cast<int>(f + 1));
        }
        lua_setfield(L, -2, "faith");
        lua_newtable(L);
        for (std::size_t k = 0; k < p.loyalty_parts.size(); ++k) {
            lua_newtable(L);
            push_string_field(L, "key", p.loyalty_parts[k].first);
            push_int_field(L, "value", p.loyalty_parts[k].second);
            lua_rawseti(L, -2, static_cast<int>(k + 1));
        }
        lua_setfield(L, -2, "loyalty_parts");
        push_string_list(L, "troops", p.troops);
        push_int_list(L, "troop_gold", p.troop_gold);
        push_int_list(L, "troop_xp", p.troop_xp);
        if (cv.assaults) {
            lua_newtable(L);
            for (std::size_t k = 0; k < p.garrison.size(); ++k) {
                const sim::imperium::CampaignRegimentView& r = p.garrison[k];
                lua_newtable(L);
                push_int_field(L, "id", r.id);
                push_string_field(L, "unit_key", r.unit_key);
                push_int_field(L, "men", r.men);
                push_int_field(L, "max_men", r.max_men);
                push_int_field(L, "experience", r.experience);
                lua_rawseti(L, -2, static_cast<int>(k + 1));
            }
            lua_setfield(L, -2, "garrison");
            push_int_field(L, "works", p.works);
            push_int_field(L, "works_by", p.works_by);
            lua_pushboolean(L, p.can_storm ? 1 : 0);
            lua_setfield(L, -2, "can_storm");
            lua_pushboolean(L, p.storm ? 1 : 0);
            lua_setfield(L, -2, "storm");
            lua_pushboolean(L, p.can_sally ? 1 : 0);
            lua_setfield(L, -2, "can_sally");
            lua_pushboolean(L, p.sally ? 1 : 0);
            lua_setfield(L, -2, "sally");
            push_int_field(L, "sack_gold", p.sack_gold);
        }
        lua_newtable(L);
        for (std::size_t n = 0; n < p.neighbors.size(); ++n) {
            lua_pushinteger(L, static_cast<lua_Integer>(p.neighbors[n]));
            lua_rawseti(L, -2, static_cast<int>(n + 1));
        }
        lua_setfield(L, -2, "neighbors");
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setfield(L, -2, "provinces");

    lua_newtable(L);  // armies
    for (std::size_t i = 0; i < cv.armies.size(); ++i) {
        const sim::imperium::CampaignArmyView& a = cv.armies[i];
        lua_newtable(L);
        lua_pushinteger(L, static_cast<lua_Integer>(a.id));
        lua_setfield(L, -2, "id");
        lua_pushinteger(L, static_cast<lua_Integer>(a.country));
        lua_setfield(L, -2, "country");
        lua_pushinteger(L, static_cast<lua_Integer>(a.province));
        lua_setfield(L, -2, "province");
        push_string_field(L, "key", a.key);
        push_string_field(L, "name_key", a.name_key);
        lua_pushboolean(L, a.alive ? 1 : 0);
        lua_setfield(L, -2, "alive");
        lua_pushboolean(L, a.supplied ? 1 : 0);
        lua_setfield(L, -2, "supplied");
        lua_pushboolean(L, a.retreated ? 1 : 0);
        lua_setfield(L, -2, "retreated");
        lua_pushboolean(L, a.fought ? 1 : 0);
        lua_setfield(L, -2, "fought");
        lua_pushboolean(L, a.siege ? 1 : 0);
        lua_setfield(L, -2, "siege");
        lua_pushboolean(L, a.has_order ? 1 : 0);
        lua_setfield(L, -2, "has_order");
        lua_pushinteger(L, static_cast<lua_Integer>(a.priority));
        lua_setfield(L, -2, "priority");
        lua_newtable(L);
        for (std::size_t p = 0; p < a.path.size(); ++p) {
            lua_pushinteger(L, static_cast<lua_Integer>(a.path[p]));
            lua_rawseti(L, -2, static_cast<int>(p + 1));
        }
        lua_setfield(L, -2, "path");
        lua_pushinteger(L, static_cast<lua_Integer>(a.path_index));
        lua_setfield(L, -2, "path_index");
        lua_pushinteger(L, static_cast<lua_Integer>(a.move_points_left));
        lua_setfield(L, -2, "move_points_left");
        lua_pushinteger(L, static_cast<lua_Integer>(a.baggage_grain_milli));
        lua_setfield(L, -2, "baggage_grain_milli");
        push_int_field(L, "commander", a.commander);
        push_int_field(L, "march_points", a.move_points_left);
        lua_newtable(L);
        for (std::size_t r = 0; r < a.regiments.size(); ++r) {
            const sim::imperium::CampaignRegimentView& rr = a.regiments[r];
            lua_newtable(L);
            lua_pushinteger(L, static_cast<lua_Integer>(rr.id));
            lua_setfield(L, -2, "id");
            push_string_field(L, "unit_key", rr.unit_key);
            lua_pushinteger(L, static_cast<lua_Integer>(rr.men));
            lua_setfield(L, -2, "men");
            lua_pushinteger(L, static_cast<lua_Integer>(rr.max_men));
            lua_setfield(L, -2, "max_men");
            lua_pushinteger(L, static_cast<lua_Integer>(rr.experience));
            lua_setfield(L, -2, "experience");
            lua_rawseti(L, -2, static_cast<int>(r + 1));
        }
        lua_setfield(L, -2, "regiments");
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setfield(L, -2, "armies");

    lua_newtable(L);  // war
    lua_pushboolean(L, cv.war.active ? 1 : 0);
    lua_setfield(L, -2, "active");
    lua_pushinteger(L, static_cast<lua_Integer>(cv.war.started_season));
    lua_setfield(L, -2, "started_season");
    lua_pushinteger(L, static_cast<lua_Integer>(cv.war.ended_season));
    lua_setfield(L, -2, "ended_season");
    lua_pushinteger(L, static_cast<lua_Integer>(cv.war.truce_until));
    lua_setfield(L, -2, "truce_until");
    lua_pushinteger(L, static_cast<lua_Integer>(cv.war.score));
    lua_setfield(L, -2, "score");
    lua_pushinteger(L, static_cast<lua_Integer>(cv.war.battle_balance));
    lua_setfield(L, -2, "battle_balance");
    lua_setfield(L, -2, "war");

    lua_newtable(L);  // wars
    for (std::size_t i = 0; i < cv.wars.size(); ++i) {
        const sim::imperium::CampaignWarView& w = cv.wars[i];
        lua_newtable(L);
        lua_pushinteger(L, static_cast<lua_Integer>(w.a));
        lua_setfield(L, -2, "a");
        lua_pushinteger(L, static_cast<lua_Integer>(w.b));
        lua_setfield(L, -2, "b");
        lua_pushboolean(L, w.active ? 1 : 0);
        lua_setfield(L, -2, "active");
        lua_pushinteger(L, static_cast<lua_Integer>(w.started_season));
        lua_setfield(L, -2, "started_season");
        lua_pushinteger(L, static_cast<lua_Integer>(w.ended_season));
        lua_setfield(L, -2, "ended_season");
        lua_pushinteger(L, static_cast<lua_Integer>(w.truce_until));
        lua_setfield(L, -2, "truce_until");
        lua_pushinteger(L, static_cast<lua_Integer>(w.score));
        lua_setfield(L, -2, "score");
        lua_pushinteger(L, static_cast<lua_Integer>(w.battle_balance));
        lua_setfield(L, -2, "battle_balance");
        if (w.ours) {
            const std::pair<const char*, std::int32_t> mood[] = {{"yields", w.yields}, {"weariness", w.weariness}, {"defeats", w.defeats},
                                                                 {"cities", w.cities}, {"strength", w.strength}, {"dread", w.dread}, {"price_pct", w.price_pct}, {"demand_left", static_cast<std::int32_t>(w.demand_left)}};
            for (const auto& [name, value] : mood) {
                lua_pushinteger(L, static_cast<lua_Integer>(value));
                lua_setfield(L, -2, name);
            }
            lua_pushboolean(L, w.white_peace ? 1 : 0);
            lua_setfield(L, -2, "white_peace");
            lua_newtable(L);
            for (std::size_t k = 0; k < w.demands.size(); ++k) {
                lua_pushinteger(L, static_cast<lua_Integer>(w.demands[k]));
                lua_rawseti(L, -2, static_cast<int>(k + 1));
            }
            lua_setfield(L, -2, "demands");
        }
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setfield(L, -2, "wars");

    lua_newtable(L);  // relations
    for (std::size_t i = 0; i < cv.relations.size(); ++i) {
        const sim::imperium::CampaignRelationView& r = cv.relations[i];
        lua_newtable(L);
        lua_pushinteger(L, static_cast<lua_Integer>(r.a));
        lua_setfield(L, -2, "a");
        lua_pushinteger(L, static_cast<lua_Integer>(r.b));
        lua_setfield(L, -2, "b");
        lua_pushinteger(L, static_cast<lua_Integer>(r.value));
        lua_setfield(L, -2, "value");
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setfield(L, -2, "relations");

    lua_pushboolean(L, cv.diplomacy ? 1 : 0);
    lua_setfield(L, -2, "diplomacy");
    push_int_field(L, "coalition_from", cv.coalition_from);
    push_int_field(L, "gift_milli", cv.gift_milli);
    lua_newtable(L);  // pacts
    for (std::size_t i = 0; i < cv.pacts.size(); ++i) {
        lua_newtable(L);
        push_int_field(L, "a", cv.pacts[i].a);
        push_int_field(L, "b", cv.pacts[i].b);
        push_int_field(L, "until_season", cv.pacts[i].until_season);
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setfield(L, -2, "pacts");
    lua_newtable(L);  // guarantees
    for (std::size_t i = 0; i < cv.guarantees.size(); ++i) {
        lua_newtable(L);
        push_int_field(L, "by", cv.guarantees[i].by);
        push_int_field(L, "of", cv.guarantees[i].of);
        push_int_field(L, "until_season", cv.guarantees[i].until_season);
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setfield(L, -2, "guarantees");
    lua_newtable(L);  // rights of passage
    for (std::size_t i = 0; i < cv.passages.size(); ++i) {
        lua_newtable(L);
        push_int_field(L, "a", cv.passages[i].a);
        push_int_field(L, "b", cv.passages[i].b);
        push_int_field(L, "until_season", cv.passages[i].until_season);
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setfield(L, -2, "passages");
    lua_pushboolean(L, cv.passage ? 1 : 0);
    lua_setfield(L, -2, "passage");
    lua_pushboolean(L, cv.call_ally ? 1 : 0);
    lua_setfield(L, -2, "call_ally");
    lua_pushboolean(L, cv.naval ? 1 : 0);
    lua_setfield(L, -2, "naval");
    push_int_field(L, "ship_gold_milli", cv.ship_gold_milli);
    push_int_field(L, "ship_upkeep_milli", cv.ship_upkeep_milli);
    push_int_field(L, "ship_seasons", cv.ship_seasons);
    lua_newtable(L);  // closed sea crossings
    for (std::size_t i = 0; i < cv.closed_lanes.size(); ++i) {
        lua_newtable(L);
        push_int_field(L, "a", cv.closed_lanes[i].first);
        push_int_field(L, "b", cv.closed_lanes[i].second);
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setfield(L, -2, "closed_lanes");

    lua_newtable(L);  // alliances
    for (std::size_t i = 0; i < cv.alliances.size(); ++i) {
        const sim::imperium::CampaignAllianceView& al = cv.alliances[i];
        lua_newtable(L);
        lua_pushinteger(L, static_cast<lua_Integer>(al.a));
        lua_setfield(L, -2, "a");
        lua_pushinteger(L, static_cast<lua_Integer>(al.b));
        lua_setfield(L, -2, "b");
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setfield(L, -2, "alliances");

    lua_newtable(L);  // trades
    for (std::size_t i = 0; i < cv.trades.size(); ++i) {
        const sim::imperium::CampaignTradeView& t = cv.trades[i];
        lua_newtable(L);
        lua_pushinteger(L, static_cast<lua_Integer>(t.buyer));
        lua_setfield(L, -2, "buyer");
        lua_pushinteger(L, static_cast<lua_Integer>(t.seller));
        lua_setfield(L, -2, "seller");
        lua_pushinteger(L, static_cast<lua_Integer>(t.gold_per_season_milli));
        lua_setfield(L, -2, "gold_per_season_milli");
        lua_pushinteger(L, static_cast<lua_Integer>(t.start_season));
        lua_setfield(L, -2, "start_season");
        lua_pushinteger(L, static_cast<lua_Integer>(t.end_season));
        lua_setfield(L, -2, "end_season");
        lua_pushboolean(L, t.active ? 1 : 0);
        lua_setfield(L, -2, "active");
        lua_pushboolean(L, t.paid ? 1 : 0);
        lua_setfield(L, -2, "paid");
        lua_pushinteger(L, static_cast<lua_Integer>(t.last_paid_season));
        lua_setfield(L, -2, "last_paid_season");
        lua_pushinteger(L, static_cast<lua_Integer>(t.blocked_seasons));
        lua_setfield(L, -2, "blocked_seasons");
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setfield(L, -2, "trades");

    lua_newtable(L);  // market
    for (std::size_t i = 0; i < cv.market.size(); ++i) {
        const sim::imperium::CampaignMarketView& m = cv.market[i];
        lua_newtable(L);
        lua_pushstring(L, m.goods.c_str());
        lua_setfield(L, -2, "goods");
        lua_pushinteger(L, m.price);
        lua_setfield(L, -2, "price");
        lua_pushinteger(L, m.target);
        lua_setfield(L, -2, "target");
        lua_pushinteger(L, m.shock);
        lua_setfield(L, -2, "shock");
        lua_pushnumber(L, static_cast<double>(m.price_milli));
        lua_setfield(L, -2, "price_milli");
        lua_pushinteger(L, static_cast<int>(m.leader));
        lua_setfield(L, -2, "leader");
        lua_pushinteger(L, m.share);
        lua_setfield(L, -2, "share");
        lua_pushboolean(L, m.monopoly);
        lua_setfield(L, -2, "monopoly");
        lua_rawseti(L, -2, static_cast<int>(i) + 1);
    }
    lua_setfield(L, -2, "market");

    lua_newtable(L);  // claims
    for (std::size_t i = 0; i < cv.claims.size(); ++i) {
        const sim::imperium::CampaignClaimView& cl = cv.claims[i];
        lua_newtable(L);
        lua_pushinteger(L, static_cast<lua_Integer>(cl.country));
        lua_setfield(L, -2, "country");
        lua_pushinteger(L, static_cast<lua_Integer>(cl.province));
        lua_setfield(L, -2, "province");
        lua_pushinteger(L, static_cast<lua_Integer>(cl.active_from_season));
        lua_setfield(L, -2, "active_from_season");
        lua_pushinteger(L, static_cast<lua_Integer>(cl.until_season));
        lua_setfield(L, -2, "until_season");
        lua_pushboolean(L, cl.active_now ? 1 : 0);
        lua_setfield(L, -2, "active_now");
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setfield(L, -2, "claims");

    lua_newtable(L);  // pending_orders (P1 drafts in submission order)
    for (std::size_t i = 0; i < cv.pending_orders.size(); ++i) {
        lua_pushstring(L, cv.pending_orders[i].c_str());
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setfield(L, -2, "pending_orders");

    lua_newtable(L);
    for (std::size_t i = 0; i < cv.log.size(); ++i) {
        lua_pushstring(L, cv.log[i].c_str());
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setfield(L, -2, "log");
}

void push_view(lua_State* L, const sim::imperium::View& v) {
    lua_newtable(L);
    push_string_field(L, "session_id", v.session_id);
    push_string_field(L, "scenario", v.scenario);
    push_string_field(L, "phase", sim::imperium::to_string(v.phase));
    lua_pushinteger(L, static_cast<lua_Integer>(v.revision));
    lua_setfield(L, -2, "revision");
    lua_pushinteger(L, static_cast<lua_Integer>(v.season));
    lua_setfield(L, -2, "season");
    push_string_field(L, "variant", v.variant);
    lua_newtable(L);
    for (std::size_t i = 0; i < v.variants.size(); ++i) {
        lua_pushstring(L, v.variants[i].c_str());
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setfield(L, -2, "variants");
    lua_newtable(L);
    for (const auto& kv : v.variant_descriptions) {
        lua_pushstring(L, kv.second.c_str());
        lua_setfield(L, -2, kv.first.c_str());
    }
    lua_setfield(L, -2, "variant_descriptions");
    lua_pushinteger(L, static_cast<lua_Integer>(v.battle_tick));
    lua_setfield(L, -2, "battle_tick");
    lua_pushinteger(L, static_cast<lua_Integer>(v.battle_max_ticks));
    lua_setfield(L, -2, "battle_max_ticks");
    lua_pushboolean(L, v.battle_finished ? 1 : 0);
    lua_setfield(L, -2, "battle_finished");
    lua_pushinteger(L, static_cast<lua_Integer>(v.winner));
    lua_setfield(L, -2, "winner");
    push_string_field(L, "end_reason", v.end_reason);
    char hex[32];
    std::snprintf(hex, sizeof(hex), "0x%016llx", static_cast<unsigned long long>(v.checksum));
    push_string_field(L, "checksum", hex);
    char seed[32];
    std::snprintf(seed, sizeof(seed), "%llu", static_cast<unsigned long long>(v.seed));
    push_string_field(L, "seed", seed);
    lua_pushboolean(L, v.is_campaign ? 1 : 0);
    lua_setfield(L, -2, "is_campaign");
    if (v.is_campaign) {
        push_campaign_view(L, v.campaign);
        lua_setfield(L, -2, "campaign");
    }
}

void push_progress(lua_State* L, const sim::imperium::Progress& p) {
    lua_newtable(L);
    push_string_field(L, "phase", sim::imperium::to_string(p.phase));
    lua_pushinteger(L, static_cast<lua_Integer>(p.revision));
    lua_setfield(L, -2, "revision");
    lua_pushinteger(L, static_cast<lua_Integer>(p.battle_tick));
    lua_setfield(L, -2, "battle_tick");
    lua_pushinteger(L, static_cast<lua_Integer>(p.battle_max_ticks));
    lua_setfield(L, -2, "battle_max_ticks");
    lua_pushboolean(L, p.battle_finished ? 1 : 0);
    lua_setfield(L, -2, "battle_finished");
}

int l_open(lua_State* L) {
    // (profile, scenario, options)
    if (!lua_isstring(L, 2)) return push_error(L, "INVALID_ARGUMENT", "scenario", "expected_string", "");
    sim::imperium::StartSpec spec;
    spec.scenario = lua_tostring(L, 2);
    if (lua_istable(L, 3)) {
        lua_getfield(L, 3, "scenario_json");
        if (lua_type(L, -1) == LUA_TSTRING) spec.scenario_json = scalar_to_string(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, 3, "variant");
        if (lua_isstring(L, -1)) spec.variant = lua_tostring(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, 3, "session_id");
        if (lua_isstring(L, -1)) spec.session_id = lua_tostring(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, 3, "player");
        if (lua_type(L, -1) == LUA_TSTRING) spec.player = lua_tostring(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, 3, "difficulty");
        if (lua_type(L, -1) == LUA_TSTRING) spec.difficulty = lua_tostring(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, 3, "characters");
        if (lua_type(L, -1) == LUA_TSTRING) spec.characters = lua_tostring(L, -1);
        lua_pop(L, 1);
        // A seed is a number up to 2^53 or a decimal string (as query() returns it).
        lua_getfield(L, 3, "seed");
        const int seed_type = lua_type(L, -1);
        bool seed_ok = true;
        double seed_num = 0;
        if (seed_type == LUA_TSTRING) {
            seed_ok = parse_u64(lua_tostring(L, -1), spec.seed);
        } else if (seed_type == LUA_TNUMBER) {
            seed_ok = read_integral(L, -1, 0.0, 9007199254740992.0, seed_num);
            spec.seed = static_cast<std::uint64_t>(seed_num);
        } else if (seed_type != LUA_TNIL) {
            seed_ok = false;
        }
        lua_pop(L, 1);
        if (!seed_ok) return push_error(L, "INVALID_ARGUMENT", "seed", "invalid_seed", "");
    }
    auto created = sim::imperium::Session::create(spec);
    if (!created.ok()) return push_foundation_error(L, created.error());
    const int handle = g_registry.next_handle++;
    auto view = created.value()->query();
    g_registry.sessions[handle] = std::move(created.value());
    lua_pushinteger(L, static_cast<lua_Integer>(handle));
    if (view.ok()) push_view(L, view.value());
    else lua_pushnil(L);
    return 2;
}

int l_query(lua_State* L) {
    sim::imperium::Session* s = get_session(L, 1);
    if (!s) return push_error(L, "INVALID_REFERENCE", "handle", "unknown_handle", "");
    auto view = s->query();
    if (!view.ok()) return push_foundation_error(L, view.error());
    push_view(L, view.value());
    return 1;
}

// Reads one command envelope table at stack index `idx`. Returns false on malformed input.
bool read_envelope(lua_State* L, int idx, sim::imperium::CommandEnvelope& env) {
    if (idx < 0) idx = lua_gettop(L) + idx + 1;  // the stack grows below; keep an absolute index
    if (!lua_istable(L, idx)) return false;
    lua_getfield(L, idx, "session_id");
    if (lua_isstring(L, -1)) env.session_id = lua_tostring(L, -1);
    lua_pop(L, 1);
    lua_getfield(L, idx, "expected_revision");
    double revision = 0;
    const bool revision_ok = read_integral(L, -1, 0.0, 4294967295.0, revision);
    lua_pop(L, 1);
    if (!revision_ok) return false;
    env.expected_revision = static_cast<std::uint32_t>(revision);
    lua_getfield(L, idx, "request_id");
    if (lua_isstring(L, -1)) env.request_id = lua_tostring(L, -1);
    lua_pop(L, 1);
    lua_getfield(L, idx, "kind");
    if (lua_isstring(L, -1)) env.kind = lua_tostring(L, -1);
    lua_pop(L, 1);
    lua_getfield(L, idx, "payload");
    if (lua_istable(L, -1)) {
        lua_pushnil(L);
        while (lua_next(L, -2) != 0) {
            const std::string key = scalar_to_string(L, -2);
            const std::string value = scalar_to_string(L, -1);
            if (!key.empty()) env.payload[key] = value;
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    return true;
}

int l_submit(lua_State* L) {
    sim::imperium::Session* s = get_session(L, 1);
    if (!s) return push_error(L, "INVALID_REFERENCE", "handle", "unknown_handle", "");
    sim::imperium::CommandEnvelope env;
    if (!read_envelope(L, 2, env)) return push_error(L, "INVALID_ARGUMENT", "envelope", "expected_table", "");
    auto res = s->submit(env);
    if (!res.ok()) return push_foundation_error(L, res.error());
    const sim::imperium::Receipt& r = res.value();
    lua_newtable(L);
    push_string_field(L, "request_id", r.request_id);
    push_string_field(L, "kind", r.kind);
    lua_pushinteger(L, static_cast<lua_Integer>(r.revision));
    lua_setfield(L, -2, "revision");
    push_string_field(L, "phase", sim::imperium::to_string(r.phase));
    lua_pushboolean(L, r.duplicate ? 1 : 0);
    lua_setfield(L, -2, "duplicate");
    return 1;
}

// sim.preview(handle, batch) -> forecast { ok, phase, revision, variant, error? }
// batch is an array of envelope tables; the session is never mutated.
int l_preview(lua_State* L) {
    sim::imperium::Session* s = get_session(L, 1);
    if (!s) return push_error(L, "INVALID_REFERENCE", "handle", "unknown_handle", "");
    std::vector<sim::imperium::CommandEnvelope> drafts;
    if (lua_istable(L, 2)) {
        const int n = static_cast<int>(lua_objlen(L, 2));
        for (int i = 1; i <= n; ++i) {
            lua_rawgeti(L, 2, i);
            sim::imperium::CommandEnvelope env;
            if (!read_envelope(L, -1, env)) {
                lua_pop(L, 1);
                return push_error(L, "INVALID_ARGUMENT", "batch", "expected_envelope_tables", "");
            }
            lua_pop(L, 1);
            drafts.push_back(std::move(env));
        }
    } else {
        return push_error(L, "INVALID_ARGUMENT", "batch", "expected_table", "");
    }
    auto res = s->preview(drafts);
    if (!res.ok()) return push_foundation_error(L, res.error());
    const sim::imperium::Forecast& f = res.value();
    lua_newtable(L);
    lua_pushboolean(L, f.ok ? 1 : 0);
    lua_setfield(L, -2, "ok");
    push_string_field(L, "phase", sim::imperium::to_string(f.phase));
    lua_pushinteger(L, static_cast<lua_Integer>(f.revision));
    lua_setfield(L, -2, "revision");
    push_string_field(L, "variant", f.variant);
    if (!f.ok) {
        lua_newtable(L);
        push_string_field(L, "code", sim::foundation::to_string(f.error.code));
        push_string_field(L, "field", f.error.field);
        push_string_field(L, "key", f.error.key);
        push_string_field(L, "detail", f.error.detail);
        lua_setfield(L, -2, "error");
    } else {
        lua_pushnil(L);
        lua_setfield(L, -2, "error");
    }
    return 1;
}

// sim.save(handle) -> binary string (snapshot container) | nil, error
int l_save(lua_State* L) {
    sim::imperium::Session* s = get_session(L, 1);
    if (!s) return push_error(L, "INVALID_REFERENCE", "handle", "unknown_handle", "");
    auto res = s->snapshot();
    if (!res.ok()) return push_foundation_error(L, res.error());
    const std::vector<std::uint8_t>& bytes = res.value();
    lua_pushlstring(L, reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return 1;
}

// sim.restore(profile, blob, options) -> handle, view | nil, error
// options.session_id sets the new session id (a restored session never keeps its old id).
int l_restore(lua_State* L) {
    if (!lua_isstring(L, 2)) return push_error(L, "INVALID_ARGUMENT", "blob", "expected_string", "");
    std::size_t size = 0;
    const char* data = lua_tolstring(L, 2, &size);
    std::vector<std::uint8_t> bytes(reinterpret_cast<const std::uint8_t*>(data),
                                    reinterpret_cast<const std::uint8_t*>(data) + size);
    std::string new_id = "restored";
    if (lua_istable(L, 3)) {
        lua_getfield(L, 3, "session_id");
        if (lua_isstring(L, -1)) new_id = lua_tostring(L, -1);
        lua_pop(L, 1);
    }
    auto restored = sim::imperium::Session::restore(bytes, new_id);
    std::unique_ptr<sim::imperium::Session> session;
    if (restored.ok()) {
        session = std::move(restored.value());
    } else {
        // Campaign snapshots are handled by restore_campaign (the client carries no mod events).
        static const std::vector<sim::imperium::EventDef> kNoEvents;
        auto campaign = sim::imperium::Session::restore_campaign(bytes, new_id, kNoEvents);
        if (!campaign.ok()) return push_foundation_error(L, campaign.error());
        session = std::move(campaign.value());
    }
    const int handle = g_registry.next_handle++;
    auto view = session->query();
    g_registry.sessions[handle] = std::move(session);
    lua_pushinteger(L, static_cast<lua_Integer>(handle));
    if (view.ok()) push_view(L, view.value());
    else lua_pushnil(L);
    return 2;
}

int l_advance(lua_State* L) {
    sim::imperium::Session* s = get_session(L, 1);
    if (!s) return push_error(L, "INVALID_REFERENCE", "handle", "unknown_handle", "");
    std::uint32_t units = 0;
    if (lua_type(L, 2) == LUA_TNUMBER) {
        const double v = lua_tonumber(L, 2);
        // !(v > 0) also catches NaN.
        units = !(v > 0.0) ? 0u : (v > 100000000.0 ? 100000000u : static_cast<std::uint32_t>(v));
    }
    auto res = s->advance(units);
    if (!res.ok()) return push_foundation_error(L, res.error());
    push_progress(L, res.value());
    return 1;
}

// Returns a flat array: { tick, finished, count, token, x_mm, y_mm, heading_mdeg,
//   formation + 4 * ranks, side, status, men, morale_milli, flags, ... } with 10 values per item. A storm of a
// city adds seven more: what is left of the wall in per cent (five sections, the gate is the third), of the
// time the square has been held (in a sally: how far the engines have burnt), and 1 for a sally.
int l_write_frame(lua_State* L) {
    sim::imperium::Session* s = get_session(L, 1);
    if (!s) return push_error(L, "INVALID_REFERENCE", "handle", "unknown_handle", "");
    sim::tactics::Frame frame;
    const sim::foundation::Status st = s->write_frame(frame);
    if (!st.ok()) return push_foundation_error(L, st.error());
    lua_newtable(L);
    int n = 1;
    lua_pushinteger(L, static_cast<lua_Integer>(frame.tick));
    lua_rawseti(L, -2, n++);
    lua_pushinteger(L, frame.finished ? 1 : 0);
    lua_rawseti(L, -2, n++);
    lua_pushinteger(L, static_cast<lua_Integer>(frame.items.size()));
    lua_rawseti(L, -2, n++);
    for (const sim::tactics::FrameItem& it : frame.items) {
        lua_pushnumber(L, static_cast<lua_Number>(it.token));
        lua_rawseti(L, -2, n++);
        lua_pushinteger(L, static_cast<lua_Integer>(it.x_mm));
        lua_rawseti(L, -2, n++);
        lua_pushinteger(L, static_cast<lua_Integer>(it.y_mm));
        lua_rawseti(L, -2, n++);
        lua_pushinteger(L, static_cast<lua_Integer>(it.heading_mdeg));
        lua_rawseti(L, -2, n++);
        lua_pushinteger(L, static_cast<lua_Integer>(it.formation) + 4 * static_cast<lua_Integer>(it.ranks));
        lua_rawseti(L, -2, n++);
        lua_pushinteger(L, static_cast<lua_Integer>(it.side));
        lua_rawseti(L, -2, n++);
        lua_pushinteger(L, static_cast<lua_Integer>(it.status));
        lua_rawseti(L, -2, n++);
        lua_pushinteger(L, static_cast<lua_Integer>(it.men));
        lua_rawseti(L, -2, n++);
        lua_pushinteger(L, static_cast<lua_Integer>(it.morale_milli));
        lua_rawseti(L, -2, n++);
        lua_pushinteger(L, static_cast<lua_Integer>(it.flags));
        lua_rawseti(L, -2, n++);
    }
    if (frame.wall.enabled) {
        for (std::int32_t part : frame.wall.sections) {
            lua_pushinteger(L, part);
            lua_rawseti(L, -2, n++);
        }
        lua_pushinteger(L, frame.wall.square);
        lua_rawseti(L, -2, n++);
        lua_pushinteger(L, frame.wall.sally ? 1 : 0);
        lua_rawseti(L, -2, n++);
    }
    return 1;
}

// sim.battle_plan(handle) -> { player_side, enemy_array, width, height, depth, regiments = { { token, x, y,
//   ranks, order, delay, condition, focus, waypoints = { x, y, ... } }, ... } } | nil, error
// The words are those of the "deploy" command (see Campaign::set_battle_plan).
int l_battle_plan(lua_State* L) {
    sim::imperium::Session* s = get_session(L, 1);
    if (!s) return push_error(L, "INVALID_REFERENCE", "handle", "unknown_handle", "");
    auto res = s->battle_plan();
    if (!res.ok()) return push_foundation_error(L, res.error());
    const sim::imperium::BattlePlanView& v = res.value();
    lua_newtable(L);
    push_int_field(L, "player_side", v.player_side);
    push_string_field(L, "enemy_array", v.enemy_array);
    push_int_field(L, "width", v.field.width_mm);
    push_int_field(L, "height", v.field.height_mm);
    push_int_field(L, "depth", v.field.deployment_depth_mm);
    if (v.field.wall.enabled) {
        push_int_field(L, "wall_y", v.field.wall.y_mm);
        if (v.field.wall.sally) push_int_field(L, "sally_y", sim::tactics::kSallyFromMm);
        push_int_field(L, "square_y", v.field.wall.square_y_mm);
        lua_newtable(L);
        for (std::size_t k = 0; k < v.siege_towers.size(); ++k) {
            lua_pushnumber(L, static_cast<lua_Number>(v.siege_towers[k]));
            lua_rawseti(L, -2, static_cast<int>(k + 1));
        }
        lua_setfield(L, -2, "siege_towers");
    }
    lua_newtable(L);
    int n = 1;
    for (const sim::tactics::RegimentPlan& rp : v.regiments) {
        const sim::tactics::OrderSpec& o = rp.order;
        lua_newtable(L);
        push_int_field(L, "token", static_cast<std::int64_t>(rp.token));
        push_int_field(L, "x", rp.pos.x);
        push_int_field(L, "y", rp.pos.y);
        push_int_field(L, "heading", rp.heading_mdeg);
        push_int_field(L, "ranks", static_cast<std::int64_t>(rp.ranks));
        push_string_field(L, "order", o.type == sim::tactics::OrderType::Flank ? "advance" : sim::tactics::to_string(o.type));
        push_int_field(L, "delay", o.delay_ticks / sim::tactics::kTicksPerSecond);
        std::string when = "-";
        if (o.type == sim::tactics::OrderType::Reserve) {
            const sim::tactics::ReserveSpec& r = o.reserve;
            if (r.watch_token != 0) when = "ally" + std::to_string(r.watch_token);
            else if (r.near_mm > 0) when = "near" + std::to_string(r.near_mm / 1000);
            else if (r.has_line) when = "line";
            else when = "t" + std::to_string(r.timer_ticks / sim::tactics::kTicksPerSecond);
        }
        push_string_field(L, "condition", when);
        push_int_field(L, "focus", static_cast<std::int64_t>(o.type == sim::tactics::OrderType::Screen ? o.screen_token : o.focus_token));
        lua_newtable(L);
        int k = 1;
        for (const sim::math::Vec2& w : o.waypoints) {
            lua_pushnumber(L, static_cast<lua_Number>(w.x));
            lua_rawseti(L, -2, k++);
            lua_pushnumber(L, static_cast<lua_Number>(w.y));
            lua_rawseti(L, -2, k++);
        }
        lua_setfield(L, -2, "waypoints");
        lua_rawseti(L, -2, n++);
    }
    lua_setfield(L, -2, "regiments");
    return 1;
}

// sim.battle_orders(handle) -> { open, general_leads, cheers, regiments = { { token, order, on_the_way, ranks,
//   focus, volleys, fatigue, waypoints = { x, y, ... } }, ... } } | nil, error
int l_battle_orders(lua_State* L) {
    sim::imperium::Session* s = get_session(L, 1);
    if (!s) return push_error(L, "INVALID_REFERENCE", "handle", "unknown_handle", "");
    auto res = s->battle_orders();
    if (!res.ok()) return push_foundation_error(L, res.error());
    const sim::imperium::BattleOrdersView& v = res.value();
    lua_newtable(L);
    lua_pushboolean(L, v.open ? 1 : 0);
    lua_setfield(L, -2, "open");
    lua_pushboolean(L, v.general_leads ? 1 : 0);
    lua_setfield(L, -2, "general_leads");
    push_int_field(L, "cheers", v.cheers);
    lua_newtable(L);
    int n = 1;
    for (const sim::tactics::OrderView& o : v.regiments) {
        lua_newtable(L);
        push_int_field(L, "token", static_cast<std::int64_t>(o.token));
        push_string_field(L, "order", o.type == sim::tactics::OrderType::Flank ? "advance" : sim::tactics::to_string(o.type));
        lua_pushboolean(L, o.on_the_way ? 1 : 0);
        lua_setfield(L, -2, "on_the_way");
        push_int_field(L, "ranks", static_cast<std::int64_t>(o.ranks));
        push_int_field(L, "focus", static_cast<std::int64_t>(o.focus_token));
        push_int_field(L, "volleys", o.volleys_left);
        push_int_field(L, "fatigue", o.fatigue_milli);
        push_int_field(L, "face", o.face_mdeg);  // -1 = looks at the enemy by itself
        lua_pushboolean(L, o.run ? 1 : 0);
        lua_setfield(L, -2, "run");
        lua_pushboolean(L, o.can_burn ? 1 : 0);
        lua_setfield(L, -2, "can_burn");
        lua_pushboolean(L, o.burning ? 1 : 0);
        lua_setfield(L, -2, "burning");
        lua_newtable(L);
        int k = 1;
        for (const sim::math::Vec2& w : o.waypoints) {
            lua_pushnumber(L, static_cast<lua_Number>(w.x));
            lua_rawseti(L, -2, k++);
            lua_pushnumber(L, static_cast<lua_Number>(w.y));
            lua_rawseti(L, -2, k++);
        }
        lua_setfield(L, -2, "waypoints");
        lua_rawseti(L, -2, n++);
    }
    lua_setfield(L, -2, "regiments");
    return 1;
}

// sim.battle_report(handle) -> { regiments = { { token, side, men, dead, kills, status, morale, fatigue, rout,
//   flank, rear, surrounded, reserve, causes = { reason = lost morale } }, ... }, events = { { tick, token,
//   kind, detail }, ... } } | nil, error. Moments are ticks, 0 = never.
int l_battle_report(lua_State* L) {
    sim::imperium::Session* s = get_session(L, 1);
    if (!s) return push_error(L, "INVALID_REFERENCE", "handle", "unknown_handle", "");
    const sim::tactics::BattleResult* r = s->battle_result();
    if (!r) return push_error(L, "WRONG_PHASE", "phase", "no_battle_yet", "");
    lua_newtable(L);
    lua_newtable(L);
    int n = 1;
    for (const sim::tactics::RegimentOutcome& o : r->outcomes) {
        lua_newtable(L);
        push_int_field(L, "token", static_cast<std::int64_t>(o.token));
        push_int_field(L, "side", static_cast<std::int64_t>(o.side));
        push_int_field(L, "men", o.initial_men);
        push_int_field(L, "dead", o.dead);
        push_int_field(L, "kills", o.kills);
        push_string_field(L, "status", sim::tactics::to_string(o.status));
        push_int_field(L, "morale", o.morale_milli);
        push_int_field(L, "fatigue", o.fatigue_milli);
        push_int_field(L, "rout", o.first_rout_tick);
        push_int_field(L, "flank", o.first_flank_tick);
        push_int_field(L, "rear", o.first_rear_tick);
        push_int_field(L, "surrounded", o.first_surrounded_tick);
        push_int_field(L, "reserve", o.reserve_activation_tick);
        std::map<std::string, std::int64_t> causes;
        for (const sim::tactics::MoraleChange& c : o.morale_log) {
            if (c.delta_milli < 0) causes[c.reason] -= c.delta_milli;
        }
        lua_newtable(L);
        for (const auto& kv : causes) push_int_field(L, kv.first.c_str(), kv.second);
        lua_setfield(L, -2, "causes");
        lua_rawseti(L, -2, n++);
    }
    lua_setfield(L, -2, "regiments");
    lua_newtable(L);
    n = 1;
    for (const sim::tactics::BattleEvent& e : r->events) {
        lua_newtable(L);
        push_int_field(L, "tick", e.tick);
        push_int_field(L, "token", static_cast<std::int64_t>(e.token));
        push_string_field(L, "kind", e.kind);
        push_string_field(L, "detail", e.detail);
        lua_rawseti(L, -2, n++);
    }
    lua_setfield(L, -2, "events");
    return 1;
}

int l_close(lua_State* L) {
    double handle = 0;
    if (read_integral(L, 1, 1.0, 2147483647.0, handle)) {
        g_registry.sessions.erase(static_cast<int>(handle));  // repeated close is safe
    }
    lua_pushboolean(L, 1);
    return 1;
}

const luaL_reg Module_methods[] = {
    {"open", l_open},         {"query", l_query},     {"preview", l_preview},
    {"submit", l_submit},     {"advance", l_advance}, {"write_frame", l_write_frame},
    {"save", l_save},         {"restore", l_restore}, {"close", l_close},
    {"battle_plan", l_battle_plan}, {"battle_orders", l_battle_orders}, {"battle_report", l_battle_report},
    {0, 0},
};

void LuaInit(lua_State* L) {
    const int top = lua_gettop(L);
    luaL_register(L, MODULE_NAME, Module_methods);
    lua_pop(L, 1);
    assert(top == lua_gettop(L));
}

dmExtension::Result InitializeSim(dmExtension::Params* params) {
    LuaInit(params->m_L);
    return dmExtension::RESULT_OK;
}

dmExtension::Result FinalizeSim(dmExtension::Params* params) {
    (void)params;
    g_registry.sessions.clear();
    return dmExtension::RESULT_OK;
}

}  // namespace

// Defold SDK macro order: (symbol, name, app_init, app_final, init, update, on_event, final).
DM_DECLARE_EXTENSION(SimExt, "sim_ext", 0, 0, InitializeSim, 0, 0, FinalizeSim)
