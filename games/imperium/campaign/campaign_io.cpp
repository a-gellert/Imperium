// Campaign snapshot section: binary state (version 13; decodes versions 2-12 for older
// snapshots) with a trailing FNV-1a checksum. Static scenario data is rebuilt from the scenario
// JSON on restore; all mutable state (including dynamic armies/regiments/accounts, wars,
// relations, trade, claims, production queues, early-victory streaks and pending P1 drafts)
// is encoded here.

#include <algorithm>
#include <cstdint>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "campaign/campaign_internal.hpp"
#include "foundation/stable_hash.hpp"

namespace sim::imperium {

using foundation::Error;
using foundation::ErrorCode;
using foundation::Result;

namespace {

constexpr std::uint32_t kStateVersion = 18;
constexpr std::uint32_t kMinStateVersion = 2;

struct Writer {
    std::vector<std::uint8_t> out;
    void u8(std::uint8_t v) { out.push_back(v); }
    void u32(std::uint32_t v) {
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    }
    void i32(std::int32_t v) { u32(static_cast<std::uint32_t>(v)); }
    void u64(std::uint64_t v) {
        for (int i = 0; i < 8; ++i) out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    }
    void i64(std::int64_t v) { u64(static_cast<std::uint64_t>(v)); }
    void b(bool v) { u8(v ? 1 : 0); }
    void str(const std::string& s) {
        if (s.size() > 1000000u) return;
        u32(static_cast<std::uint32_t>(s.size()));
        out.insert(out.end(), s.begin(), s.end());
    }
    void bytes(const std::vector<std::uint8_t>& b) {
        u32(static_cast<std::uint32_t>(b.size()));
        out.insert(out.end(), b.begin(), b.end());
    }
};

struct Reader {
    const std::vector<std::uint8_t>& in;
    std::size_t pos = 0;
    bool ok = true;
    explicit Reader(const std::vector<std::uint8_t>& b) : in(b) {}
    bool need(std::size_t n) {
        if (!ok || in.size() - pos < n) {
            ok = false;
            return false;
        }
        return true;
    }
    std::uint8_t u8() {
        if (!need(1)) return 0;
        return in[pos++];
    }
    std::uint32_t u32() {
        if (!need(4)) return 0;
        std::uint32_t v = 0;
        for (int i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(in[pos + i]) << (8 * i);
        pos += 4;
        return v;
    }
    std::int32_t i32() { return static_cast<std::int32_t>(u32()); }
    std::uint64_t u64() {
        if (!need(8)) return 0;
        std::uint64_t v = 0;
        for (int i = 0; i < 8; ++i) v |= static_cast<std::uint64_t>(in[pos + i]) << (8 * i);
        pos += 8;
        return v;
    }
    std::int64_t i64() { return static_cast<std::int64_t>(u64()); }
    bool b() { return u8() != 0; }
    std::string str() {
        const std::uint32_t n = u32();
        if (!ok || n > 1000000u || in.size() - pos < n) {
            ok = false;
            return {};
        }
        std::string s(in.begin() + static_cast<std::ptrdiff_t>(pos), in.begin() + static_cast<std::ptrdiff_t>(pos + n));
        pos += n;
        return s;
    }
    std::vector<std::uint8_t> bytes() {
        const std::uint32_t n = u32();
        if (!ok || n > 10000000u || in.size() - pos < n) {
            ok = false;
            return {};
        }
        std::vector<std::uint8_t> b(in.begin() + static_cast<std::ptrdiff_t>(pos),
                                     in.begin() + static_cast<std::ptrdiff_t>(pos + n));
        pos += n;
        return b;
    }
};

Error io_error(const std::string& key, const std::string& detail = {}) {
    return foundation::make_error(ErrorCode::InvalidArgument, "campaign", key, detail);
}

}  // namespace

std::vector<std::uint8_t> Campaign::Impl::encode() const {
    Writer w;
    w.u32(kStateVersion);
    w.u32(season);
    w.u32(seasons_total);
    w.u32(player_country);
    w.u32(winner_country);
    w.b(finished);
    w.str(end_reason);
    w.u8(static_cast<std::uint8_t>(stage));

    w.u32(static_cast<std::uint32_t>(countries.size()));
    for (const CampaignCountryState& c : countries) {
        w.b(c.crisis);
        w.b(c.next_crisis);
        w.b(c.eliminated);
        w.i32(c.recruits);
        w.i32(c.influence);
        w.i32(c.glory);
        w.i32(c.tax_rate_bp);
        w.i32(c.war_exhaustion);
        w.i32(c.negative_streak);
        w.i32(c.pending_military_deaths);
        w.b(c.capital_lost_this_season);
        w.i32(c.early_victory_streak);
    }

    w.u32(static_cast<std::uint32_t>(provinces.size()));
    for (const CampaignProvinceState& p : provinces) {
        w.u32(p.owner);
        w.u32(p.controller);
        w.i32(p.population);
        w.i32(p.loyalty);
        w.i32(p.autonomy);
        w.i32(p.resilience);
        w.b(p.famine);
        w.b(p.besieged);
        w.u32(p.conquered_season);
        w.i32(p.growth_remainder_milli);
        w.i32(p.recruit_remainder_milli);
        w.i64(p.tax_remainder);
        w.str(p.build_type);
        w.u32(p.build_left);
        w.str(p.recruit_unit);
        w.u32(p.recruit_left);
        w.u32(p.recruit_country);
        w.i64(p.recruit_cost_gold_milli);
        w.u32(static_cast<std::uint32_t>(p.buildings.size()));
        for (const std::string& b : p.buildings) w.str(b);
        w.b(p.has_walls);
        w.i32(p.max_resilience);
    }

    w.u32(static_cast<std::uint32_t>(armies.size()));
    for (const CampaignArmyState& a : armies) {
        w.u32(a.id);
        w.u32(a.country);
        w.u32(a.province);
        w.str(a.key);
        w.str(a.name_key);
        w.b(a.alive);
        w.b(a.supplied);
        w.b(a.next_supplied);
        w.i64(a.baggage_milli);
        w.b(a.retreated_this_season);
        w.b(a.fought_this_season);
        w.b(a.has_order);
        w.b(a.siege);
        w.i32(a.priority);
        w.u32(static_cast<std::uint32_t>(a.path.size()));
        for (std::uint32_t p : a.path) w.u32(p);
        w.u32(a.path_index);
        w.i32(a.move_points_left);
        w.b(a.order_done);
    }
    w.u32(static_cast<std::uint32_t>(regiments.size()));
    for (const CampaignRegimentState& r : regiments) {
        w.u32(r.id);
        w.u32(r.army);
        w.str(r.unit_key);
        w.i32(r.men);
        w.i32(r.experience);
        w.i32(r.hunger_remainder_milli);
    }

    w.u32(static_cast<std::uint32_t>(ledger.account_count()));
    for (strategy::AccountId id = 0; id < ledger.account_count(); ++id) w.i64(ledger.balance(id));

    w.u32(static_cast<std::uint32_t>(wars.size()));
    for (const CampaignWarState& ws : wars) {
        w.u32(ws.a);
        w.u32(ws.b);
        w.b(ws.active);
        w.u32(ws.started_season);
        w.u32(ws.ended_season);
        w.u32(ws.truce_until);
        w.i32(ws.score);
        w.i32(ws.battle_balance);
    }
    w.u32(static_cast<std::uint32_t>(base_relations.size()));
    for (const auto& kv : base_relations) {
        w.u32(kv.first.first);
        w.u32(kv.first.second);
        w.i32(kv.second);
    }
    w.u32(static_cast<std::uint32_t>(relation_effects.size()));
    for (const CampaignRelationEffect& e : relation_effects) {
        w.u32(e.a);
        w.u32(e.b);
        w.i32(e.value);
        w.u32(e.start_season);
        w.u32(e.until_season);
        w.str(e.kind);
    }
    w.u32(static_cast<std::uint32_t>(alliances.size()));
    for (const auto& pr : alliances) {
        w.u32(pr.first);
        w.u32(pr.second);
    }
    w.u32(static_cast<std::uint32_t>(trades.size()));
    for (const CampaignTradeState& t : trades) {
        w.u32(t.buyer);
        w.u32(t.seller);
        w.i64(t.gold_per_season_milli);
        w.u32(t.start_season);
        w.u32(t.end_season);
        w.b(t.active);
        w.b(t.paid);
        w.u32(t.last_paid_season);
        w.i32(t.blocked_seasons);
    }
    w.u32(static_cast<std::uint32_t>(claims.size()));
    for (const CampaignClaimState& c : claims) {
        w.u32(c.country);
        w.u32(c.province);
        w.u32(c.started_season);
        w.u32(c.active_from_season);
        w.u32(c.until_season);
    }
    w.u32(static_cast<std::uint32_t>(last_embassy.size()));
    for (const auto& kv : last_embassy) {
        w.u32(kv.first.first);
        w.u32(kv.first.second);
        w.u32(kv.second);
    }
    w.u32(next_army_id);
    w.u32(next_regiment_id);
    w.b(ai_develop);

    w.bytes(event_state.encode());
    w.b(pending_event.active);
    w.str(pending_event.event_key);
    w.i32(pending_event.chosen);

    w.u64(world.next_encounter_id);
    w.u32(static_cast<std::uint32_t>(world.frozen_areas.size()));
    for (std::uint32_t a : world.frozen_areas) w.u32(a);
    w.u32(static_cast<std::uint32_t>(world.frozen_armies.size()));
    for (std::uint64_t a : world.frozen_armies) w.u64(a);
    w.u32(static_cast<std::uint32_t>(pending_encounters.size()));
    for (const strategy::EncounterRequest& req : pending_encounters) {
        w.u64(req.encounter_id);
        w.u32(req.area);
        w.b(req.edge_swap);
        w.b(req.defender_was_present);
        w.u32(req.attacker_country);
        w.u32(req.defender_country);
        w.u64(req.attacker_lead);
        w.u64(req.defender_lead);
        w.u32(static_cast<std::uint32_t>(req.attacker_allies.size()));
        for (std::uint64_t x : req.attacker_allies) w.u64(x);
        w.u32(static_cast<std::uint32_t>(req.defender_allies.size()));
        for (std::uint64_t x : req.defender_allies) w.u64(x);
    }
    w.u32(static_cast<std::uint32_t>(applied_encounters.size()));
    for (std::uint64_t id : applied_encounters) w.u64(id);
    w.u32(static_cast<std::uint32_t>(log.size()));
    for (const std::string& l : log) w.str(l);

    // Version 4: pending P1 drafts in submission order (applied at P2).
    w.u32(static_cast<std::uint32_t>(pending_orders.size()));
    for (const CampaignPendingOrder& d : pending_orders) {
        w.u8(static_cast<std::uint8_t>(d.kind));
        w.u32(d.province);
        w.u32(d.enemy);
        w.str(d.text);
        w.i32(d.number);
        w.b(d.cede);
    }
    // Version 5: the player's tactic for the pending battle.
    w.u8(battle_stance);
    // Version 6: announced peace demands, one per war in the order above.
    for (const CampaignWarState& ws : wars) w.u32(ws.demand_season);
    // Version 7: the realm layer.
    w.b(realm.enabled);
    if (realm.enabled) {
        for (const CampaignCountryState& c : countries) {
            w.str(c.reform);
            w.i32(c.reform_points);
            w.u32(static_cast<std::uint32_t>(c.reforms.size()));
            for (const std::string& key : c.reforms) w.str(key);
            w.i32(c.piety);
            w.str(c.rite);
            w.u32(c.rite_until);
        }
        for (const CampaignProvinceState& p : provinces) {
            for (const std::string& b : p.buildings) w.i32(building_level(p, b));
            w.i64(p.build_cost_milli);
            w.i32(p.prosperity);
            w.i32(p.policy);
            w.u32(p.policy_season);
            w.i32(p.unrest);
            for (std::int32_t f : p.faith) w.i32(f);
        }
    }
    // Version 8: politics.
    w.b(politics.enabled);
    if (politics.enabled) {
        auto list = [&](const std::vector<std::string>& v) {
            w.u32(static_cast<std::uint32_t>(v.size()));
            for (const std::string& s : v) w.str(s);
        };
        for (const CampaignCountryState& c : countries) {
            w.i32(c.concord);
            w.b(c.has_ruler);
            w.u32(c.ruling_house);
            w.u32(c.next_election);
            w.i32(c.backed_house);
            w.i32(c.victories);
            w.u32(c.games_season);
            w.str(c.demand);
            w.u32(c.demand_house);
            w.i32(c.demand_goal);
            w.u32(c.demand_until);
            list(c.ambitions);
            list(c.ambitions_done);
            w.str(c.event.key);
            w.u32(c.event.house);
            w.u32(c.event.person);
            w.u32(c.event.city);
            w.i32(c.event.chosen);
            w.u32(static_cast<std::uint32_t>(c.event_ready.size()));
            for (const auto& kv : c.event_ready) {
                w.str(kv.first);
                w.u32(kv.second);
            }
            for (const CampaignHouse& h : c.houses) {
                w.i32(h.influence);
                w.i32(h.favour);
                w.i32(h.plot);
                list(h.privileges);
            }
        }
        w.u32(next_person_id);
        w.u32(static_cast<std::uint32_t>(people.size()));
        for (const CampaignPerson& p : people) {
            w.u32(p.id);
            w.u32(p.country);
            w.u32(p.house);
            w.u32(p.name);
            w.i32(p.age);
            for (std::int32_t s : p.skills) w.i32(s);
            w.str(p.trait);
            w.u8(static_cast<std::uint8_t>(p.office));
            w.u32(p.target);
            w.i32(p.victories);
        }
    }
    // Version 9: market prices; laws, bills, stories and loans.
    w.u32(static_cast<std::uint32_t>(prices.size()));
    for (std::int32_t price : prices) w.i32(price);
    if (politics.enabled) {
        w.u32(static_cast<std::uint32_t>(politics.laws.size()));
        for (const CampaignCountryState& c : countries) {
            for (std::size_t i = 0; i < politics.laws.size(); ++i) {
                w.i32(c.laws[i]);
                w.u32(c.law_ready[i]);
            }
            w.i32(c.bill.law);
            w.i32(c.bill.option);
            w.u32(c.bill.vote_season);
            if (c.bill.law >= 0) {
                for (std::uint8_t p : c.bill.persuaded) w.u8(p);
            }
            w.str(c.chain_event);
            w.u32(c.chain_season);
            w.u32(c.chain_house);
            w.u32(c.chain_person);
            w.u32(c.chain_city);
            for (const CampaignHouse& house : c.houses) {
                w.i64(house.loan_milli);
                w.i64(house.loan_payment_milli);
            }
        }
    }
    // Version 10: fear, coalitions, vassals, pacts and guarantees.
    w.b(diplomacy.enabled);
    if (diplomacy.enabled) {
        for (std::int32_t t : threat) w.i32(t);
        for (const CampaignCountryState& c : countries) {
            w.u32(c.overlord);
            w.u32(c.vassal_since);
            w.u32(c.coalition);
        }
        w.u32(static_cast<std::uint32_t>(pacts.size()));
        for (const CampaignPact& p : pacts) {
            w.u32(p.a);
            w.u32(p.b);
            w.u32(p.until_season);
        }
        w.u32(static_cast<std::uint32_t>(guarantees.size()));
        for (const CampaignGuarantee& g : guarantees) {
            w.u32(g.by);
            w.u32(g.of);
            w.u32(g.until_season);
        }
    }
    // Version 11: authority of the rulers, earned traits, hired bands.
    w.b(politics.leaders.enabled);
    if (politics.leaders.enabled) {
        for (const CampaignCountryState& c : countries) {
            w.i32(c.authority);
            w.u32(c.ruler_army);
        }
        for (const CampaignPerson& p : people) {
            w.u32(static_cast<std::uint32_t>(p.earned.size()));
            for (const std::string& t : p.earned) w.str(t);
        }
        w.u32(static_cast<std::uint32_t>(merc_ready.size()));
        for (const auto& kv : merc_ready) {
            w.str(kv.first);
            w.u32(kv.second);
        }
    }
    // Version 12: orders of single regiments in the pending battle.
    w.str(battle_plan);
    w.b(old_battle_rules);
    // Version 13: characters of the powers, small states that have grown.
    w.b(characters.enabled);
    if (characters.enabled) {
        for (const CampaignCountryState& c : countries) {
            w.str(c.ai_style);
            w.b(c.minor);
        }
    }
    // Version 14: fleets, rights of passage, states that fell apart.
    w.b(naval.enabled);
    if (naval.enabled) {
        for (const CampaignCountryState& c : countries) {
            w.i32(c.ships);
            w.i32(c.ships_building);
            w.u32(c.ships_left);
            w.u8(static_cast<std::uint8_t>(c.fleet_task));
            w.u32(c.fleet_target);
            w.u32(c.blockaded_by);
        }
    }
    w.u32(static_cast<std::uint32_t>(passages.size()));
    for (const CampaignPact& p : passages) {
        w.u32(p.a);
        w.u32(p.b);
        w.u32(p.until_season);
    }
    w.b(politics.schism.cities > 0);
    if (politics.schism.cities > 0) {
        for (const CampaignCountryState& c : countries) {
            w.u32(c.original_capital);
            w.str(c.culture);
            w.str(c.government);
            w.b(c.contested);
        }
    }
    for (const CampaignCountryState& c : countries) w.b(c.character_known);
    // Version 15: storming cities.
    w.b(assault.enabled);
    for (const CampaignProvinceState& p : provinces) {
        if (!assault.enabled) break;
        w.i32(p.works);
        w.u32(p.works_by);
        w.i32(p.garrison_pct);
        w.b(p.storm);
        w.b(p.stormed);
    }
    // Version 16: sallies and plunder.
    for (const CampaignProvinceState& p : provinces) {
        if (!assault.enabled) break;
        w.b(p.sally);
        w.b(p.sallied);
        w.u32(p.spoils);
    }
    // Version 17: families, heirs and regents.
    w.b(politics.generations.enabled);
    if (politics.generations.enabled) {
        for (const CampaignCountryState& c : countries) {
            w.u32(c.named_heir);
            w.u32(c.regent);
        }
        for (const CampaignPerson& p : people) {
            w.u32(p.parent);
            w.u32(p.parent_name);
            w.b(p.barred);
            w.u8(static_cast<std::uint8_t>(p.teaching + 1));
        }
    }
    // Version 18: old dreams of the great houses.
    for (const CampaignCountryState& c : countries) {
        for (const CampaignHouse& house : c.houses) w.b(house.fulfilled);
    }

    foundation::Fnv1a64 h;
    h.update(w.out.data(), w.out.size());
    w.u64(h.value());
    return std::move(w.out);
}

std::vector<std::uint8_t> Campaign::encode_state() const { return impl_->encode(); }

Result<Campaign> Campaign::decode_state(const std::string& scenario_json, std::uint64_t seed,
                                        const std::vector<EventDef>& events,
                                        const std::vector<std::uint8_t>& bytes) {
    return Impl::decode(scenario_json, seed, events, bytes);
}

Result<Campaign> Campaign::Impl::decode(const std::string& scenario_json, std::uint64_t seed,
                                        const std::vector<EventDef>& events,
                                        const std::vector<std::uint8_t>& bytes) {
    auto created = Campaign::create(scenario_json, seed, events);
    if (!created.ok()) return created.error();
    std::unique_ptr<Impl> impl = std::move(created.value().impl_);
    Impl& s = *impl;

    if (bytes.size() < 12) return io_error("truncated_state");
    Reader r(bytes);
    const std::uint32_t version = r.u32();
    if (!r.ok || version < kMinStateVersion || version > kStateVersion) {
        return io_error("unsupported_state_version", std::to_string(version));
    }
    s.season = r.u32();
    s.seasons_total = r.u32();
    s.player_country = r.u32();
    s.winner_country = r.u32();
    s.finished = r.b();
    s.end_reason = r.str();
    const std::uint8_t stage_raw = r.u8();
    if (!r.ok || stage_raw < 1 || stage_raw > 9) return io_error("invalid_stage");
    s.stage = static_cast<SeasonStage>(stage_raw);
    if (s.season < 1 || s.season > s.seasons_total || s.player_country < 1 || s.player_country > s.countries.size() ||
        !s.country(s.player_country).is_player) {
        return io_error("invalid_meta");
    }

    const std::uint32_t country_count = r.u32();
    if (country_count != s.countries.size()) return io_error("country_count_mismatch");
    for (CampaignCountryState& c : s.countries) {
        c.crisis = r.b();
        c.next_crisis = r.b();
        c.eliminated = r.b();
        c.recruits = r.i32();
        c.influence = r.i32();
        c.glory = r.i32();
        c.tax_rate_bp = r.i32();
        c.war_exhaustion = r.i32();
        c.negative_streak = r.i32();
        c.pending_military_deaths = r.i32();
        c.capital_lost_this_season = r.b();
        c.early_victory_streak = version >= 3 ? r.i32() : 0;
        if (c.recruits < 0 || c.influence < 0 || c.negative_streak < 0 || c.early_victory_streak < 0 ||
            c.pending_military_deaths < 0 || c.glory < 0 || c.war_exhaustion < 0 || c.war_exhaustion > 100) {
            return io_error("invalid_country_state", c.key);
        }
    }

    const std::uint32_t province_count = r.u32();
    if (province_count != s.provinces.size()) return io_error("province_count_mismatch");
    for (CampaignProvinceState& p : s.provinces) {
        p.owner = r.u32();
        p.controller = r.u32();
        p.population = r.i32();
        p.loyalty = r.i32();
        p.autonomy = r.i32();
        p.resilience = r.i32();
        p.famine = r.b();
        p.besieged = r.b();
        p.conquered_season = r.u32();
        p.growth_remainder_milli = r.i32();
        p.recruit_remainder_milli = r.i32();
        p.tax_remainder = r.i64();
        p.build_type = r.str();
        p.build_left = r.u32();
        p.recruit_unit = r.str();
        p.recruit_left = r.u32();
        p.recruit_country = r.u32();
        p.recruit_cost_gold_milli = r.i64();
        const std::uint32_t building_count = r.u32();
        if (building_count > 16) return io_error("invalid_buildings", p.key);
        p.buildings.clear();
        for (std::uint32_t k = 0; k < building_count; ++k) {
            const std::string b = r.str();
            const bool known = s.building_cost_milli(b) > 0;
            if (!known || (!p.buildings.empty() && p.buildings.back() >= b)) return io_error("invalid_buildings", p.key);
            p.buildings.push_back(b);
        }
        p.has_walls = r.b();
        p.max_resilience = r.i32();
        if (!r.ok || p.owner < 1 || p.owner > s.countries.size() || p.controller < 1 ||
            p.controller > s.countries.size() || p.population < 0 || p.loyalty < 0 || p.loyalty > 100 ||
            p.autonomy < 0 || p.autonomy > 100 || p.resilience < 0 || p.resilience > p.max_resilience ||
            p.recruit_country > s.countries.size() || p.build_left > 100 || p.recruit_left > 100 ||
            p.recruit_cost_gold_milli < 0 || p.recruit_cost_gold_milli > 100000000LL ||
            p.max_resilience < 2 || p.max_resilience > (s.realm.enabled ? 12 : 4)) {
            return io_error("invalid_province_state", p.key);
        }
        const bool has_walls_b = std::find(p.buildings.begin(), p.buildings.end(), "walls") != p.buildings.end();
        if (p.has_walls != has_walls_b) return io_error("invalid_walls_state", p.key);
        if (!p.build_type.empty() && (!p.recruit_country || p.recruit_country > s.countries.size()) &&
            !p.build_type.empty()) {
            // build_type itself needs no country; nothing to check
        }
        if (!p.recruit_unit.empty() && (!s.unit(p.recruit_unit) || p.recruit_country == 0)) {
            return io_error("invalid_recruit_queue", p.key);
        }
        if (!p.build_type.empty()) {
            if (s.building_cost_milli(p.build_type) == 0) return io_error("invalid_build_queue", p.key);
        }
    }

    const std::uint32_t army_count = r.u32();
    if (army_count > 2048) return io_error("invalid_army_count");
    s.armies.clear();
    s.armies.reserve(army_count);
    for (std::uint32_t i = 0; i < army_count; ++i) {
        CampaignArmyState a;
        a.id = r.u32();
        a.country = r.u32();
        a.province = r.u32();
        a.key = r.str();
        a.name_key = r.str();
        a.alive = r.b();
        a.supplied = r.b();
        a.next_supplied = r.b();
        a.baggage_milli = r.i64();
        a.retreated_this_season = r.b();
        a.fought_this_season = r.b();
        a.has_order = r.b();
        a.siege = r.b();
        a.priority = r.i32();
        const std::uint32_t path_len = r.u32();
        if (!r.ok || path_len > s.provinces.size()) return io_error("invalid_army_path", a.key);
        for (std::uint32_t k = 0; k < path_len; ++k) a.path.push_back(r.u32());
        a.path_index = r.u32();
        a.move_points_left = r.i32();
        a.order_done = r.b();
        if (!r.ok || a.id == 0 || a.country < 1 || a.country > s.countries.size() || a.province < 1 ||
            a.province > s.provinces.size() || a.key.empty() || a.path_index > a.path.size() ||
            a.move_points_left < 0 || a.move_points_left > 6 || a.priority < -100 || a.priority > 100) {
            return io_error("invalid_army_state", a.key);
        }
        for (std::uint32_t pid : a.path) {
            if (pid < 1 || pid > s.provinces.size()) return io_error("invalid_army_path", a.key);
        }
        if (!s.armies.empty() && s.armies.back().id >= a.id) return io_error("army_ids_not_sorted", a.key);
        // Re-open the deterministic baggage account (existing scenario accounts keep their ids;
        // dynamic army accounts are appended in army id order, matching creation order).
        a.baggage_account = s.ledger.open_account("army:" + a.key + ":baggage", strategy::Currency::Grain);
        s.armies.push_back(std::move(a));
    }

    const std::uint32_t regiment_count = r.u32();
    if (regiment_count > 8192) return io_error("invalid_regiment_count");
    s.regiments.clear();
    s.regiments.reserve(regiment_count);
    for (std::uint32_t i = 0; i < regiment_count; ++i) {
        CampaignRegimentState reg;
        reg.id = r.u32();
        reg.army = r.u32();
        reg.unit_key = r.str();
        reg.men = r.i32();
        reg.experience = r.i32();
        reg.hunger_remainder_milli = r.i32();
        const CampaignUnitType* u = s.unit(reg.unit_key);
        if (!r.ok || reg.id == 0 || !u || reg.army == 0 || s.army(reg.army) == nullptr || reg.men < 0 ||
            reg.men > u->men || reg.experience < 0 || reg.experience > 100 || reg.hunger_remainder_milli < 0 ||
            reg.hunger_remainder_milli >= 1000) {
            return io_error("invalid_regiment_state", std::to_string(reg.id));
        }
        if (!s.regiments.empty() && s.regiments.back().id >= reg.id) return io_error("regiment_ids_not_sorted", std::to_string(reg.id));
        s.regiments.push_back(std::move(reg));
    }

    const std::uint32_t account_count = r.u32();
    if (!r.ok || account_count != s.ledger.account_count()) return io_error("account_count_mismatch");
    std::vector<strategy::Money> balances(account_count, 0);
    for (std::uint32_t i = 0; i < account_count; ++i) balances[i] = r.i64();
    if (!r.ok || !s.ledger.restore_balances(balances)) return io_error("unbalanced_ledger");
    for (CampaignArmyState& a : s.armies) a.baggage_milli = s.ledger.balance(a.baggage_account);

    const std::uint32_t wars_count = r.u32();
    if (wars_count > 1024) return io_error("invalid_wars");
    s.wars.clear();
    for (std::uint32_t i = 0; i < wars_count; ++i) {
        CampaignWarState ws;
        ws.a = r.u32();
        ws.b = r.u32();
        ws.active = r.b();
        ws.started_season = r.u32();
        ws.ended_season = r.u32();
        ws.truce_until = r.u32();
        ws.score = r.i32();
        ws.battle_balance = r.i32();
        if (!r.ok || ws.a == 0 || ws.b == 0 || ws.a >= ws.b || ws.b > s.countries.size() || ws.started_season > 100000 ||
            ws.ended_season > 100000 || ws.truce_until > 200000 || ws.score < -100 || ws.score > 100 ||
            ws.battle_balance < -20 || ws.battle_balance > 20) {
            return io_error("invalid_wars");
        }
        for (const CampaignWarState& other : s.wars) {
            if (other.a == ws.a && other.b == ws.b) return io_error("duplicate_war");
        }
        s.wars.push_back(ws);
    }
    std::sort(s.wars.begin(), s.wars.end(), [](const CampaignWarState& x, const CampaignWarState& y) {
        if (x.a != y.a) return x.a < y.a;
        return x.b < y.b;
    });

    const std::uint32_t base_rel_count = r.u32();
    if (base_rel_count > 1024) return io_error("invalid_relations");
    s.base_relations.clear();
    for (std::uint32_t i = 0; i < base_rel_count; ++i) {
        const std::uint32_t a = r.u32(), b = r.u32();
        const std::int32_t v = r.i32();
        if (!r.ok || a == 0 || b == 0 || a >= b || b > s.countries.size() || v < -100 || v > 100) {
            return io_error("invalid_relations");
        }
        if (!s.base_relations.emplace(std::make_pair(a, b), v).second) return io_error("duplicate_relation");
    }
    const std::uint32_t effects_count = r.u32();
    if (effects_count > 4096) return io_error("invalid_relation_effects");
    s.relation_effects.clear();
    for (std::uint32_t i = 0; i < effects_count; ++i) {
        CampaignRelationEffect e;
        e.a = r.u32();
        e.b = r.u32();
        e.value = r.i32();
        e.start_season = r.u32();
        e.until_season = r.u32();
        e.kind = r.str();
        if (!r.ok || e.a == 0 || e.b == 0 || e.a >= e.b || e.b > s.countries.size() || e.kind.empty() ||
            e.until_season > 200000 || e.value < -100 || e.value > 100) {
            return io_error("invalid_relation_effects");
        }
        s.relation_effects.push_back(std::move(e));
    }
    const std::uint32_t alliance_count = r.u32();
    if (alliance_count > 1024) return io_error("invalid_alliances");
    s.alliances.clear();
    for (std::uint32_t i = 0; i < alliance_count; ++i) {
        const std::uint32_t a = r.u32(), b = r.u32();
        if (!r.ok || a == 0 || b == 0 || a >= b || b > s.countries.size()) return io_error("invalid_alliances");
        s.alliances.emplace_back(a, b);
    }
    std::sort(s.alliances.begin(), s.alliances.end());
    s.alliances.erase(std::unique(s.alliances.begin(), s.alliances.end()), s.alliances.end());

    const std::uint32_t trade_count = r.u32();
    if (trade_count > 1024) return io_error("invalid_trades");
    s.trades.clear();
    for (std::uint32_t i = 0; i < trade_count; ++i) {
        CampaignTradeState t;
        t.buyer = r.u32();
        t.seller = r.u32();
        t.gold_per_season_milli = r.i64();
        t.start_season = r.u32();
        t.end_season = r.u32();
        t.active = r.b();
        t.paid = r.b();
        t.last_paid_season = r.u32();
        t.blocked_seasons = r.i32();
        if (!r.ok || t.buyer == 0 || t.seller == 0 || t.buyer == t.seller || t.buyer > s.countries.size() ||
            t.seller > s.countries.size() || t.gold_per_season_milli < 0 || t.gold_per_season_milli > 1000000LL ||
            t.start_season > 100000 || t.end_season > 200000 || t.last_paid_season > 200000 ||
            t.blocked_seasons < 0 || t.blocked_seasons > 100) {
            return io_error("invalid_trades");
        }
        s.trades.push_back(t);
    }
    const std::uint32_t claim_count = r.u32();
    if (claim_count > 4096) return io_error("invalid_claims");
    s.claims.clear();
    for (std::uint32_t i = 0; i < claim_count; ++i) {
        CampaignClaimState c;
        c.country = r.u32();
        c.province = r.u32();
        c.started_season = r.u32();
        c.active_from_season = r.u32();
        c.until_season = r.u32();
        if (!r.ok || c.country == 0 || c.country > s.countries.size() || c.province == 0 ||
            c.province > s.provinces.size() || c.started_season > 100000 || c.active_from_season > 200000 ||
            c.until_season > 200000) {
            return io_error("invalid_claims");
        }
        s.claims.push_back(c);
    }
    const std::uint32_t embassy_count = r.u32();
    if (embassy_count > 1024) return io_error("invalid_embassies");
    s.last_embassy.clear();
    for (std::uint32_t i = 0; i < embassy_count; ++i) {
        const std::uint32_t a = r.u32(), b = r.u32(), last = r.u32();
        if (!r.ok || a == 0 || b == 0 || a >= b || b > s.countries.size() || last > 100000) {
            return io_error("invalid_embassies");
        }
        s.last_embassy[{a, b}] = last;
    }
    s.next_army_id = r.u32();
    s.next_regiment_id = r.u32();
    s.ai_develop = r.b();
    if (!r.ok || s.next_army_id == 0 || s.next_regiment_id == 0) return io_error("invalid_ids");
    for (const CampaignArmyState& a : s.armies) {
        if (a.id >= s.next_army_id) return io_error("invalid_next_army_id");
    }
    for (const CampaignRegimentState& reg : s.regiments) {
        if (reg.id >= s.next_regiment_id) return io_error("invalid_next_regiment_id");
    }

    {
        const std::vector<std::uint8_t> ev = r.bytes();
        if (!r.ok) return io_error("invalid_event_state");
        auto decoded = EventState::decode(ev);
        if (!decoded.ok()) return io_error("invalid_event_state");
        s.event_state = std::move(decoded.value());
    }
    s.pending_event.active = r.b();
    s.pending_event.event_key = r.str();
    s.pending_event.chosen = r.i32();
    if (!r.ok || s.pending_event.chosen < -1) return io_error("invalid_pending_event");
    if (s.pending_event.active && !s.event(s.pending_event.event_key)) return io_error("unknown_pending_event");
    if (s.pending_event.active) {
        const EventDef* ev = s.event(s.pending_event.event_key);
        if (s.pending_event.chosen >= static_cast<std::int32_t>(ev->choices.size())) return io_error("invalid_event_choice");
    }

    s.world.next_encounter_id = r.u64();
    const std::uint32_t frozen_area_count = r.u32();
    if (frozen_area_count > s.provinces.size()) return io_error("invalid_frozen_areas");
    s.world.frozen_areas.clear();
    for (std::uint32_t i = 0; i < frozen_area_count; ++i) {
        const std::uint32_t a = r.u32();
        if (a >= s.provinces.size()) return io_error("invalid_frozen_areas");
        s.world.frozen_areas.insert(a);
    }
    const std::uint32_t frozen_army_count = r.u32();
    if (frozen_army_count > s.armies.size() * 4 + 16) return io_error("invalid_frozen_armies");
    s.world.frozen_armies.clear();
    for (std::uint32_t i = 0; i < frozen_army_count; ++i) s.world.frozen_armies.insert(r.u64());
    const std::uint32_t pending_count = r.u32();
    if (pending_count > 256) return io_error("invalid_pending_encounters");
    s.pending_encounters.clear();
    for (std::uint32_t i = 0; i < pending_count; ++i) {
        strategy::EncounterRequest req;
        req.encounter_id = r.u64();
        req.area = r.u32();
        req.edge_swap = r.b();
        req.defender_was_present = r.b();
        req.attacker_country = r.u32();
        req.defender_country = r.u32();
        req.attacker_lead = r.u64();
        req.defender_lead = r.u64();
        const std::uint32_t ally_count = r.u32();
        if (ally_count > 32) return io_error("invalid_pending_encounters");
        for (std::uint32_t k = 0; k < ally_count; ++k) req.attacker_allies.push_back(r.u64());
        const std::uint32_t def_ally_count = r.u32();
        if (def_ally_count > 32) return io_error("invalid_pending_encounters");
        for (std::uint32_t k = 0; k < def_ally_count; ++k) req.defender_allies.push_back(r.u64());
        if (!r.ok || req.area >= s.provinces.size() || req.attacker_country >= s.countries.size() ||
            req.defender_country >= s.countries.size() || req.encounter_id == 0) {
            return io_error("invalid_pending_encounters");
        }
        s.pending_encounters.push_back(std::move(req));
    }
    const std::uint32_t applied_count = r.u32();
    if (applied_count > 1000000) return io_error("invalid_applied_encounters");
    s.applied_encounters.clear();
    for (std::uint32_t i = 0; i < applied_count; ++i) s.applied_encounters.insert(r.u64());
    const std::uint32_t log_count = r.u32();
    if (log_count > 1000) return io_error("invalid_log");
    s.log.clear();
    for (std::uint32_t i = 0; i < log_count; ++i) s.log.push_back(r.str());
    if (version >= 4) {
        const std::uint32_t draft_count = r.u32();
        if (!r.ok || draft_count > 256) return io_error("invalid_pending_orders");
        s.pending_orders.clear();
        s.pending_orders.reserve(draft_count);
        for (std::uint32_t i = 0; i < draft_count; ++i) {
            CampaignPendingOrder d;
            const std::uint8_t kind_raw = r.u8();
            d.province = r.u32();
            d.enemy = r.u32();
            d.text = r.str();
            d.number = r.i32();
            d.cede = r.b();
            if (!r.ok || kind_raw < 1 || kind_raw > static_cast<std::uint8_t>(CampaignPendingOrder::kLastKind)) return io_error("invalid_pending_orders");
            d.kind = static_cast<CampaignPendingOrder::Kind>(kind_raw);
            const bool province_ok = d.province >= 1 && d.province <= s.provinces.size();
            const bool enemy_ok = d.enemy >= 1 && d.enemy <= s.countries.size() && d.enemy != s.player_country;
            bool valid = false;
            switch (d.kind) {
                case CampaignPendingOrder::Kind::OrderBuild: {
                    const bool known = s.building_cost_milli(d.text) > 0;
                    valid = province_ok && known && d.enemy == 0 && d.number == 0 && !d.cede;
                    break;
                }
                case CampaignPendingOrder::Kind::OrderRecruit:
                    valid = province_ok && s.unit(d.text) != nullptr && d.enemy == 0 && d.number == 0 && !d.cede;
                    break;
                case CampaignPendingOrder::Kind::CancelBuild:
                case CampaignPendingOrder::Kind::CancelRecruit:
                case CampaignPendingOrder::Kind::SetClaim:
                    valid = province_ok && d.enemy == 0 && d.text.empty() && d.number == 0 && !d.cede;
                    break;
                case CampaignPendingOrder::Kind::DeclareWar:
                case CampaignPendingOrder::Kind::Embassy:
                case CampaignPendingOrder::Kind::ProposeAlliance:
                    valid = enemy_ok && d.province == 0 && d.text.empty() && d.number == 0 && !d.cede;
                    break;
                case CampaignPendingOrder::Kind::ProposeTrade:
                    valid = enemy_ok && d.province == 0 && d.text.empty() && d.number >= 2 && d.number <= 8 && !d.cede;
                    break;
                case CampaignPendingOrder::Kind::ProposePeace:
                    valid = enemy_ok && d.text.empty() && d.number >= 0 && d.number <= 2 &&
                            ((d.cede && province_ok && d.number == 0) || (!d.cede && d.province == 0));
                    break;
                case CampaignPendingOrder::Kind::SetTax:
                    valid = d.province == 0 && d.enemy == 0 && d.text.empty() && !d.cede;
                    break;
                case CampaignPendingOrder::Kind::SetPolicy:
                    valid = province_ok && d.enemy == 0 && d.text.empty() && d.number >= 1 && d.number <= 3 && !d.cede;
                    break;
                case CampaignPendingOrder::Kind::SetReform:
                    valid = d.province == 0 && d.enemy == 0 && s.realm.reform(d.text) != nullptr && d.number == 0 && !d.cede;
                    break;
                case CampaignPendingOrder::Kind::HoldRite:
                    valid = d.province == 0 && d.enemy == 0 && s.realm.god(d.text) != nullptr && d.number == 0 && !d.cede;
                    break;
                case CampaignPendingOrder::Kind::Appoint: {
                    Office office = Office::None;
                    valid = d.province == 0 && d.number > 0 && office_from(d.text, office) && !d.cede;
                    break;
                }
                case CampaignPendingOrder::Kind::GrantPrivilege:
                case CampaignPendingOrder::Kind::RevokePrivilege:
                    valid = d.province == 0 && d.enemy == 0 && d.number >= 0 && s.politics.privilege(d.text) != nullptr && !d.cede;
                    break;
                case CampaignPendingOrder::Kind::BackHouse:
                    valid = d.province == 0 && d.enemy == 0 && d.number >= 0 && d.text.empty() && !d.cede;
                    break;
                case CampaignPendingOrder::Kind::NameHeir:
                case CampaignPendingOrder::Kind::Disinherit:
                    valid = s.politics.generations.enabled && d.province == 0 && d.enemy == 0 && d.number > 0 && d.text.empty() && !d.cede;
                    break;
                case CampaignPendingOrder::Kind::Disband:
                    valid = d.province == 0 && d.enemy == 0 && d.number > 0 && d.text.empty() && !d.cede;
                    break;
                case CampaignPendingOrder::Kind::TeachHeir:
                    valid = s.politics.generations.enabled && d.province == 0 && d.enemy == 0 && d.number > 0 && skill_from(d.text) >= 0 && !d.cede;
                    break;
                case CampaignPendingOrder::Kind::HoldGames:
                    valid = d.province == 0 && d.enemy == 0 && d.number == 0 && d.text.empty() && !d.cede;
                    break;
                case CampaignPendingOrder::Kind::Marriage:
                case CampaignPendingOrder::Kind::SendGift:
                case CampaignPendingOrder::Kind::ProposePact:
                case CampaignPendingOrder::Kind::Guarantee:
                case CampaignPendingOrder::Kind::OfferVassal:
                case CampaignPendingOrder::Kind::ReleaseVassal:
                case CampaignPendingOrder::Kind::JoinCoalition:
                case CampaignPendingOrder::Kind::LeaveCoalition:
                case CampaignPendingOrder::Kind::ProposePassage:
                case CampaignPendingOrder::Kind::CallAlly:
                    valid = enemy_ok && d.province == 0 && d.number == 0 && d.text.empty() && !d.cede;
                    break;
                case CampaignPendingOrder::Kind::ProposeLaw:
                    valid = d.province == 0 && d.enemy == 0 && !d.text.empty() && d.number >= 0 && !d.cede;
                    break;
                case CampaignPendingOrder::Kind::Persuade:
                    valid = d.province == 0 && (d.enemy == 1 || d.enemy == 2) && d.number >= 0 && d.text.empty() && !d.cede;
                    break;
                case CampaignPendingOrder::Kind::TakeLoan:
                case CampaignPendingOrder::Kind::RepayLoan:
                case CampaignPendingOrder::Kind::RepudiateLoan:
                    valid = d.province == 0 && d.enemy == 0 && d.number >= 0 && d.text.empty() && !d.cede;
                    break;
                case CampaignPendingOrder::Kind::BuildShips:
                case CampaignPendingOrder::Kind::ScrapShips:
                    valid = s.naval.enabled && d.province == 0 && d.enemy == 0 && d.number > 0 && d.text.empty() && !d.cede;
                    break;
                case CampaignPendingOrder::Kind::FleetTask: {
                    FleetTask task = FleetTask::Guard;
                    valid = s.naval.enabled && fleet_task_from(d.text, task) && d.province == 0 && d.number == 0 && !d.cede &&
                            (task == FleetTask::Guard ? d.enemy <= s.countries.size() : enemy_ok);
                    break;
                }
                case CampaignPendingOrder::Kind::Raze:
                    valid = province_ok && d.enemy == 0 && s.building_cost_milli(d.text) > 0 && d.number == 0 && !d.cede;
                    break;
            }
            if (!valid) return io_error("invalid_pending_orders");
            s.pending_orders.push_back(std::move(d));
        }
    } else {
        s.pending_orders.clear();
    }
    s.battle_stance = version >= 5 ? r.u8() : 0;
    if (s.battle_stance > (version >= 12 ? 4 : 3) || (s.battle_stance != 0 && s.pending_encounters.empty())) {
        return io_error("invalid_battle_stance");
    }
    for (CampaignWarState& ws : s.wars) {
        ws.demand_season = version >= 6 ? r.u32() : 0;
        if (ws.demand_season > s.season || (ws.demand_season != 0 && !ws.active)) return io_error("invalid_peace_demand");
    }
    const bool has_realm = version >= 7 && r.b();
    if (has_realm != s.realm.enabled) return io_error("realm_mismatch");
    if (has_realm) {
        for (CampaignCountryState& c : s.countries) {
            c.reform = r.str();
            c.reform_points = r.i32();
            const std::uint32_t count = r.u32();
            if (!r.ok || count > s.realm.reforms.size() || c.reform_points < 0) return io_error("invalid_reforms", c.key);
            c.reforms.clear();
            for (std::uint32_t i = 0; i < count; ++i) {
                const std::string key = r.str();
                if (!s.realm.reform(key) || (!c.reforms.empty() && c.reforms.back() >= key)) return io_error("invalid_reforms", c.key);
                c.reforms.push_back(key);
            }
            if (!c.reform.empty() && !s.realm.reform(c.reform)) return io_error("invalid_reforms", c.key);
            c.piety = r.i32();
            c.rite = r.str();
            c.rite_until = r.u32();
            if (c.piety < 0 || c.piety > 100 || (!c.rite.empty() && !s.realm.god(c.rite))) return io_error("invalid_piety", c.key);
        }
        for (CampaignProvinceState& p : s.provinces) {
            p.levels.clear();
            for (const std::string& b : p.buildings) {
                const std::int32_t level = r.i32();
                if (level < 1 || level > static_cast<std::int32_t>(s.realm.chain(b)->levels.size())) return io_error("invalid_building_level", p.key);
                p.levels[b] = level;
            }
            p.build_cost_milli = r.i64();
            p.prosperity = r.i32();
            p.policy = r.i32();
            p.policy_season = r.u32();
            p.unrest = r.i32();
            std::int32_t sum = 0;
            for (std::int32_t& f : p.faith) {
                f = r.i32();
                if (f < 0 || f > 100) return io_error("invalid_faith", p.key);
                sum += f;
            }
            if (!r.ok || sum != 100 || p.build_cost_milli < 0 || p.prosperity < 0 || p.prosperity > 200 || p.policy < 0 ||
                p.policy > 3 || p.unrest < 0 || p.unrest > 2) {
                return io_error("invalid_realm_state", p.key);
            }
        }
    }
    const bool has_politics = version >= 8 && r.b();
    if (has_politics != s.politics.enabled) return io_error("politics_mismatch");
    if (has_politics) {
        auto list = [&](std::vector<std::string>& v, std::uint32_t most, auto known) {
            const std::uint32_t n = r.u32();
            v.clear();
            if (!r.ok || n > most) return false;
            for (std::uint32_t i = 0; i < n; ++i) {
                v.push_back(r.str());
                if (!known(v.back())) return false;
            }
            return true;
        };
        auto percent = [](std::int32_t v) { return v >= 0 && v <= 100; };
        for (CampaignCountryState& c : s.countries) {
            c.concord = r.i32();
            c.has_ruler = r.b();
            c.ruling_house = r.u32();
            c.next_election = r.u32();
            c.backed_house = r.i32();
            c.victories = r.i32();
            c.games_season = r.u32();
            c.demand = r.str();
            c.demand_house = r.u32();
            c.demand_goal = r.i32();
            c.demand_until = r.u32();
            auto ambition = [&](const std::string& k) { return s.politics.ambition(k) != nullptr; };
            const std::uint32_t most = static_cast<std::uint32_t>(s.politics.ambitions.size());
            if (!list(c.ambitions, most, ambition) || !list(c.ambitions_done, most, ambition)) return io_error("invalid_ambitions", c.key);
            c.event.key = r.str();
            c.event.house = r.u32();
            c.event.person = r.u32();
            c.event.city = r.u32();
            c.event.chosen = r.i32();
            const std::uint32_t ready = r.u32();
            if (!r.ok || ready > s.politics.events.size()) return io_error("invalid_event_state", c.key);
            c.event_ready.clear();
            for (std::uint32_t i = 0; i < ready; ++i) {
                const std::string key = r.str();
                c.event_ready[key] = r.u32();
            }
            for (CampaignHouse& h : c.houses) {
                h.influence = r.i32();
                h.favour = r.i32();
                h.plot = r.i32();
                if (!list(h.privileges, 16, [&](const std::string& k) { return s.politics.privilege(k) != nullptr; }) || !percent(h.influence) ||
                    !percent(h.favour) || h.plot < 0 || h.plot > 4) {
                    return io_error("invalid_house", c.key + ":" + h.key);
                }
            }
            const PolEvent* event = c.event.key.empty() ? nullptr : s.politics.event(c.event.key);
            const std::uint32_t houses = static_cast<std::uint32_t>(c.houses.size());
            if (!percent(c.concord) || c.ruling_house >= houses || c.demand_house >= houses || c.backed_house >= static_cast<std::int32_t>(houses) ||
                (!c.demand.empty() && !s.politics.demand(c.demand)) || (!c.event.key.empty() && !event) ||
                (event && (c.event.house >= houses || c.event.city < 1 || c.event.city > s.provinces.size() ||
                           c.event.chosen >= static_cast<std::int32_t>(event->choices.size())))) {
                return io_error("invalid_politics", c.key);
            }
        }
        s.next_person_id = r.u32();
        const std::uint32_t count = r.u32();
        if (!r.ok || count > 5000) return io_error("invalid_people");
        s.people.clear();
        for (std::uint32_t i = 0; i < count; ++i) {
            CampaignPerson p;
            p.id = r.u32();
            p.country = r.u32();
            p.house = r.u32();
            p.name = r.u32();
            p.age = r.i32();
            for (std::int32_t& v : p.skills) v = r.i32();
            p.trait = r.str();
            const std::uint8_t office = r.u8();
            p.target = r.u32();
            p.victories = r.i32();
            if (!r.ok || p.id == 0 || p.id >= s.next_person_id || p.country < 1 || p.country > s.countries.size() ||
                p.house >= s.country(p.country).houses.size() || office > static_cast<std::uint8_t>(Office::Governor) || !s.politics.trait(p.trait) ||
                (office == static_cast<std::uint8_t>(Office::Governor) && (p.target < 1 || p.target > s.provinces.size()))) {
                return io_error("invalid_person", std::to_string(p.id));
            }
            p.office = static_cast<Office>(office);
            s.people.push_back(std::move(p));
        }
    }
    if (version >= 9) {
        if (r.u32() != static_cast<std::uint32_t>(s.prices.size())) return io_error("market_mismatch");
        for (std::int32_t& price : s.prices) {
            price = r.i32();
            if (price < 1 || price > 1000) return io_error("invalid_price");
        }
        if (has_politics) {
            const std::size_t laws = s.politics.laws.size();
            if (r.u32() != static_cast<std::uint32_t>(laws)) return io_error("politics_mismatch");
            for (CampaignCountryState& c : s.countries) {
                for (std::size_t i = 0; i < laws; ++i) {
                    c.laws[i] = r.i32();
                    c.law_ready[i] = r.u32();
                    if (!r.ok || c.laws[i] < 0 || c.laws[i] >= static_cast<std::int32_t>(s.politics.laws[i].options.size())) return io_error("invalid_laws", c.key);
                    if (s.politics.laws[i].constitution) c.government = s.politics.laws[i].options[static_cast<std::size_t>(c.laws[i])].key;
                }
                c.bill.law = r.i32();
                c.bill.option = r.i32();
                c.bill.vote_season = r.u32();
                c.bill.persuaded.clear();
                if (c.bill.law >= 0) {
                    if (static_cast<std::size_t>(c.bill.law) >= laws || c.bill.option < 0 ||
                        c.bill.option >= static_cast<std::int32_t>(s.politics.laws[static_cast<std::size_t>(c.bill.law)].options.size())) {
                        return io_error("invalid_bill", c.key);
                    }
                    for (std::size_t h = 0; h < c.houses.size(); ++h) c.bill.persuaded.push_back(r.u8());
                }
                c.chain_event = r.str();
                c.chain_season = r.u32();
                c.chain_house = r.u32();
                c.chain_person = r.u32();
                c.chain_city = r.u32();
                if (!c.chain_event.empty() && (!s.politics.event(c.chain_event) || c.chain_house >= c.houses.size() || c.chain_city > s.provinces.size())) {
                    return io_error("invalid_event_state", c.key);
                }
                for (CampaignHouse& h : c.houses) {
                    h.loan_milli = r.i64();
                    h.loan_payment_milli = r.i64();
                    if (h.loan_milli < 0 || h.loan_payment_milli < 0) return io_error("invalid_house", c.key + ":" + h.key);
                }
            }
        }
    }
    if (version >= 10) {
        if (r.b() != s.diplomacy.enabled) return io_error("diplomacy_mismatch");
        if (s.diplomacy.enabled) {
            const std::uint32_t n = static_cast<std::uint32_t>(s.countries.size());
            for (std::int32_t& t : s.threat) {
                t = r.i32();
                if (t < 0 || t > 100) return io_error("invalid_threat");
            }
            for (CampaignCountryState& c : s.countries) {
                c.overlord = r.u32();
                c.vassal_since = r.u32();
                c.coalition = r.u32();
                if (c.overlord > n || c.coalition > n || c.overlord == c.id || c.coalition == c.id) return io_error("invalid_vassal", c.key);
            }
            for (const CampaignCountryState& c : s.countries) {
                if (c.overlord != 0 && s.country(c.overlord).overlord != 0) return io_error("invalid_vassal", c.key);
            }
            auto pair_ok = [&](std::uint32_t a, std::uint32_t b) { return a >= 1 && a <= n && b >= 1 && b <= n && a != b; };
            s.pacts.clear();
            s.guarantees.clear();
            const std::uint32_t pact_count = r.u32();
            if (!r.ok || pact_count > n * n) return io_error("invalid_pacts");
            for (std::uint32_t i = 0; i < pact_count; ++i) {
                CampaignPact p;
                p.a = r.u32();
                p.b = r.u32();
                p.until_season = r.u32();
                if (!pair_ok(p.a, p.b) || p.a > p.b) return io_error("invalid_pacts");
                s.pacts.push_back(p);
            }
            const std::uint32_t guarantee_count = r.u32();
            if (!r.ok || guarantee_count > n * n) return io_error("invalid_guarantees");
            for (std::uint32_t i = 0; i < guarantee_count; ++i) {
                CampaignGuarantee g;
                g.by = r.u32();
                g.of = r.u32();
                g.until_season = r.u32();
                if (!pair_ok(g.by, g.of)) return io_error("invalid_guarantees");
                s.guarantees.push_back(g);
            }
        }
    }
    s.merc_ready.clear();
    if (version >= 11) {
        if (r.b() != s.politics.leaders.enabled) return io_error("leaders_mismatch");
        if (s.politics.leaders.enabled) {
            for (CampaignCountryState& c : s.countries) {
                c.authority = r.i32();
                c.ruler_army = r.u32();
                if (!r.ok || c.authority < 0 || c.authority > 100 || (c.ruler_army != 0 && !s.army(c.ruler_army))) return io_error("invalid_authority", c.key);
            }
            for (CampaignPerson& p : s.people) {
                const std::uint32_t count = r.u32();
                if (!r.ok || count > 8) return io_error("invalid_person", std::to_string(p.id));
                for (std::uint32_t i = 0; i < count; ++i) {
                    p.earned.push_back(r.str());
                    if (!s.politics.trait(p.earned.back())) return io_error("invalid_person", std::to_string(p.id));
                }
            }
            const std::uint32_t bands = r.u32();
            if (!r.ok || bands > s.unit_types.size() * s.countries.size()) return io_error("invalid_mercenaries");
            for (std::uint32_t i = 0; i < bands; ++i) {
                const std::string key = r.str();
                const std::size_t colon = key.find(':');
                if (!r.ok || colon == std::string::npos || !s.unit(key.substr(colon + 1))) return io_error("invalid_mercenaries", key);
                s.merc_ready[key] = r.u32();
            }
        }
    } else {
        for (CampaignCountryState& c : s.countries) s.new_ruler_authority(c);  // an older campaign: as if just elected
    }
    // Version 12: orders of the player's regiments in the pending battle.
    s.battle_plan.clear();
    s.old_battle_rules = version < 12 && !s.pending_encounters.empty();
    if (version >= 12) {
        s.battle_plan = r.str();
        s.old_battle_rules = r.b();
        if ((!s.battle_plan.empty() || s.old_battle_rules) && s.pending_encounters.empty()) return io_error("invalid_battle_plan");
    }
    if (version >= 13) {
        if (r.b() != s.characters.enabled) return io_error("characters_mismatch");
        if (s.characters.enabled) {
            for (CampaignCountryState& c : s.countries) {
                c.ai_style = r.str();
                const bool minor = r.b();
                const bool known = c.ai_home.empty() ? c.ai_style.empty()
                                                     : std::any_of(s.ai_styles.begin(), s.ai_styles.end(), [&](const CampaignAiStyle& st) { return st.key == c.ai_style; });
                if (!r.ok || !known || (minor && !c.minor)) return io_error("invalid_character", c.key);
                c.minor = minor;
            }
        }
    }
    if (version >= 14) {
        const std::uint32_t n = static_cast<std::uint32_t>(s.countries.size());
        if (r.b() != s.naval.enabled) return io_error("naval_mismatch");
        if (s.naval.enabled) {
            for (CampaignCountryState& c : s.countries) {
                c.ships = r.i32();
                c.ships_building = r.i32();
                c.ships_left = r.u32();
                const std::uint8_t task = r.u8();
                c.fleet_target = r.u32();
                c.blockaded_by = r.u32();
                if (!r.ok || c.ships < 0 || c.ships_building < 0 || task > static_cast<std::uint8_t>(FleetTask::Raid) || c.fleet_target > n || c.fleet_target == c.id || c.blockaded_by > n ||
                    (task != 0 && c.fleet_target == 0)) {
                    return io_error("invalid_fleet", c.key);
                }
                c.fleet_task = static_cast<FleetTask>(task);
            }
        }
        const std::uint32_t count = r.u32();
        if (!r.ok || count > n * n) return io_error("invalid_passages");
        s.passages.clear();
        for (std::uint32_t i = 0; i < count; ++i) {
            CampaignPact p;
            p.a = r.u32();
            p.b = r.u32();
            p.until_season = r.u32();
            if (!r.ok || p.a < 1 || p.a >= p.b || p.b > n) return io_error("invalid_passages");
            s.passages.push_back(p);
        }
        const bool schism = s.politics.schism.cities > 0;
        if (r.b() != schism) return io_error("schism_mismatch");
        for (CampaignCountryState& c : s.countries) {
            if (!schism) break;
            c.original_capital = r.u32();
            c.culture = r.str();
            c.government = r.str();
            c.contested = r.b();
            if (!r.ok || (!c.government.empty() && !s.politics.government(c.government)) || c.original_capital < 1 || c.original_capital > s.provinces.size()) return io_error("invalid_country", c.key);
        }
        for (CampaignCountryState& c : s.countries) c.character_known = r.b();
    }
    if (version >= 15) {  // storming cities; an older save goes on with nothing built
        if (r.b() != s.assault.enabled) return io_error("assault_mismatch");
        for (CampaignProvinceState& p : s.provinces) {
            if (!s.assault.enabled) break;
            p.works = r.i32();
            p.works_by = r.u32();
            p.garrison_pct = r.i32();
            p.storm = r.b();
            p.stormed = r.b();
            if (!r.ok || p.works < 0 || p.works > 3 || p.works_by > s.countries.size() || p.garrison_pct < 1 || p.garrison_pct > 100) return io_error("invalid_siege_works", p.key);
        }
    }
    if (version >= 16 && s.assault.enabled) {  // sallies and plunder
        for (CampaignProvinceState& p : s.provinces) {
            p.sally = r.b();
            p.sallied = r.b();
            p.spoils = r.u32();
            if (!r.ok || p.spoils > s.countries.size()) return io_error("invalid_spoils", p.key);
        }
    }
    if (version >= 17) {  // families; the people of an older save start with none
        if (r.b() != s.politics.generations.enabled) return io_error("generations_mismatch");
        if (s.politics.generations.enabled) {
            for (CampaignCountryState& c : s.countries) {
                c.named_heir = r.u32();
                c.regent = r.u32();
                if (!r.ok || c.named_heir >= s.next_person_id || c.regent >= s.next_person_id) return io_error("invalid_heir", c.key);
            }
            for (CampaignPerson& p : s.people) {
                p.parent = r.u32();
                p.parent_name = r.u32();
                p.barred = r.b();
                p.teaching = static_cast<std::int32_t>(r.u8()) - 1;
                if (!r.ok || p.parent >= s.next_person_id || p.teaching >= kSkillCount) return io_error("invalid_family", std::to_string(p.id));
            }
        }
    }
    if (version >= 18) {
        for (CampaignCountryState& c : s.countries) {
            for (CampaignHouse& h : c.houses) {
                h.fulfilled = r.b();
                if (h.fulfilled && !h.dreams) return io_error("invalid_house", c.key + ":" + h.key);
            }
        }
    }
    for (const strategy::EncounterRequest& req : s.pending_encounters) {
        if (s.is_assault(req) && (!s.assault.enabled || !s.army(static_cast<std::uint32_t>(req.attacker_lead)))) return io_error("invalid_pending_encounters");
    }
    if (!r.ok) return io_error("truncated_state");
    if (bytes.size() - r.pos != 8) return io_error("trailing_state_bytes");
    foundation::Fnv1a64 h;
    h.update(bytes.data(), r.pos);
    const std::uint64_t stored = r.u64();
    if (stored != h.value()) return io_error("state_checksum_mismatch");
    s.world_sync();
    return Result<Campaign>(Campaign(std::move(impl)));
}

}  // namespace sim::imperium
