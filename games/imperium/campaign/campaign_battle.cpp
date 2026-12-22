// Campaign battles: deterministic deployment built from the participating campaign armies
// (battle_rules role: army -> BattleSpec/BattlePlan), and applying TacticsCore's BattleResult
// back to regiments, experience, retreat, war score and StrategyCore's encounter outcome.

#include <algorithm>
#include <cstdint>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "campaign/campaign_internal.hpp"
#include "foundation/rng.hpp"
#include "strategy/world.hpp"

namespace sim::imperium {

using foundation::ErrorCode;
using foundation::Error;
using foundation::Result;
using foundation::Status;
using namespace sim::tactics;
using sim::math::Vec2;

namespace {

Error battle_err(const std::string& field, const std::string& key, const std::string& detail = {}) {
    return foundation::make_error(ErrorCode::ValidationFailed, field, key, detail);
}

}  // namespace

bool Campaign::battle_involves_player() const {
    const Impl& s = *impl_;
    if (s.pending_encounters.empty()) return false;
    const strategy::EncounterRequest& req = s.pending_encounters.front();
    auto involves = [&](std::uint64_t lead, const std::vector<std::uint64_t>& allies) {
        const CampaignArmyState* a = s.army(static_cast<std::uint32_t>(lead));
        if (a && a->country == s.player_country) return true;
        for (std::uint64_t x : allies) {
            const CampaignArmyState* b = s.army(static_cast<std::uint32_t>(x));
            if (b && b->country == s.player_country) return true;
        }
        return false;
    };
    return involves(req.attacker_lead, req.attacker_allies) || involves(req.defender_lead, req.defender_allies);
}

void Campaign::Impl::prune_pending_encounters() {
    while (!pending_encounters.empty()) {
        const strategy::EncounterRequest req = pending_encounters.front();
        auto has_side = [&](std::uint64_t lead, const std::vector<std::uint64_t>& allies) {
            const CampaignArmyState* a = army(static_cast<std::uint32_t>(lead));
            if (a && army_alive_check(*a)) return true;
            for (std::uint64_t x : allies) {
                const CampaignArmyState* b = army(static_cast<std::uint32_t>(x));
                if (b && army_alive_check(*b)) return true;
            }
            return false;
        };
        if (has_side(req.attacker_lead, req.attacker_allies) && has_side(req.defender_lead, req.defender_allies)) break;
        add_log("encounter_skipped:" + std::to_string(req.encounter_id));
        pending_encounters.erase(pending_encounters.begin());
    }
}

Result<CampaignBattle> Campaign::build_battle() const {
    const Impl& s = *impl_;
    if (s.pending_encounters.empty()) {
        return foundation::make_error(ErrorCode::WrongPhase, "phase", "no_pending_battle", "campaign has no encounter");
    }
    const strategy::EncounterRequest& req = s.pending_encounters.front();

    struct Slot {
        const CampaignRegimentState* reg = nullptr;
        const CampaignArmyState* army = nullptr;
        Side side = Side::A;
        int group = 0;
    };
    std::vector<Slot> a_slots, b_slots;
    auto collect_side = [&](std::uint64_t lead, const std::vector<std::uint64_t>& allies, Side side,
                            std::vector<Slot>& out) {
        std::vector<std::uint32_t> ids;
        ids.push_back(static_cast<std::uint32_t>(lead));
        for (std::uint64_t x : allies) ids.push_back(static_cast<std::uint32_t>(x));
        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        for (std::uint32_t id : ids) {
            const CampaignArmyState* a = s.army(id);
            if (!a || !s.army_alive_check(*a)) continue;
            for (const CampaignRegimentState& r : s.regiments) {
                if (r.army != a->id || r.men <= 0) continue;
                const CampaignUnitType* u = s.unit(r.unit_key);
                if (!u) continue;
                int group = 0;
                if ((u->traits & kTraitRanged) != 0) group = 1;
                else if ((u->traits & kTraitCavalry) != 0) group = 2;
                out.push_back(Slot{&r, a, side, group});
            }
        }
    };
    collect_side(req.attacker_lead, req.attacker_allies, Side::A, a_slots);
    collect_side(req.defender_lead, req.defender_allies, Side::B, b_slots);
    if (a_slots.empty() || b_slots.empty()) {
        auto info = [&](std::uint32_t id) {
            const CampaignArmyState* a = s.army(id);
            if (!a) return std::to_string(id) + ":missing";
            int men = 0;
            for (const CampaignRegimentState& r : s.regiments) if (r.army == id) men += r.men;
            return std::to_string(id) + ":" + a->key + ":c" + std::to_string(a->country) + ":alive" +
                   std::to_string(a->alive ? 1 : 0) + ":men" + std::to_string(men);
        };
        return battle_err("/encounter", "empty_battle_side",
                          "enc " + std::to_string(req.encounter_id) + " A=" + info(static_cast<std::uint32_t>(req.attacker_lead)) +
                              " B=" + info(static_cast<std::uint32_t>(req.defender_lead)) + " area=" + std::to_string(req.area + 1));
    }
    // max_deployed_per_side: up to 12 regiments per side take the field; the surplus waits
    // off-field (no battle losses) and travels with its army (GDD §09).
    auto trim_side = [](std::vector<Slot>& slots) {
        if (slots.size() <= static_cast<std::size_t>(kMaxRegimentsPerSide)) return;
        std::sort(slots.begin(), slots.end(), [](const Slot& x, const Slot& y) { return x.reg->id < y.reg->id; });
        slots.resize(static_cast<std::size_t>(kMaxRegimentsPerSide));
    };
    trim_side(a_slots);
    trim_side(b_slots);
    auto by_slot = [](const Slot& x, const Slot& y) {
        if (x.group != y.group) return x.group < y.group;
        return x.reg->id < y.reg->id;
    };
    std::sort(a_slots.begin(), a_slots.end(), by_slot);
    std::sort(b_slots.begin(), b_slots.end(), by_slot);

    CampaignBattle out;
    out.spec.field = FieldSpec{};  // 360 x 240 m, deployment depth 60 m
    out.spec.max_ticks = kMaxTicks;
    out.spec.defender_side = 1;  // side B defends
    out.spec.rules_version = kTacticsRulesVersion;
    out.spec.seed = foundation::Rng::derive(s.seed, foundation::RngTask::Battle, s.season,
                                            static_cast<std::uint32_t>(req.encounter_id))
                        .next_u64();

    constexpr std::int32_t kNoMorale = -1000000;
    std::vector<std::int32_t> realm_morale(s.countries.size() + 1, kNoMorale);  // by country, computed once
    std::map<std::uint32_t, WarEffects> war;  // what the commanders give, by army
    const bool rough = s.province(req.area + 1).terrain != "plains";
    const std::int64_t xs[6] = {60000, 110000, 160000, 210000, 260000, 310000};
    auto fill_side = [&](const std::vector<Slot>& slots, Side side, BattlePlan& plan) {
        plan.side = side;
        int front_used = 0, back_used = 0;
        for (const Slot& sl : slots) {
            const CampaignUnitType* u = s.unit(sl.reg->unit_key);
            const CampaignCountryState& c = s.country(sl.army->country);
            bool front = false;
            int x_index = 0;
            if (sl.group == 0) {  // melee: front row first, overflow to the back
                if (front_used < 6) {
                    front = true;
                    x_index = front_used++;
                } else {
                    x_index = back_used++;
                }
            } else {  // ranged and cavalry: back row first, overflow to the front
                if (back_used < 6) {
                    x_index = back_used++;
                } else {
                    front = true;
                    x_index = front_used++;
                }
            }
            if (x_index >= 6 || (side == Side::A && front_used > 6) || back_used > 6) continue;
            RegimentSpec rs;
            rs.token = sl.reg->id;
            rs.side = side;
            rs.men = sl.reg->men;
            rs.attack_milli = u->attack_milli;
            rs.defense_milli = u->defense_milli;
            rs.speed_mm_per_tick = u->speed_mm_per_tick;
            rs.traits = u->traits;
            rs.volley = u->volley;
            rs.armour_milli = u->armour_milli;
            rs.pierce_milli = u->pierce_milli;
            rs.charge_pct = u->charge_pct;
            rs.mass = u->mass;
            rs.discipline = u->discipline;
            rs.stamina = u->stamina;
            rs.agility = u->agility;
            if (s.politics.leaders.enabled) {
                if (war.count(sl.army->id) == 0) war[sl.army->id] = s.army_war(*sl.army);
                const WarEffects& w = war[sl.army->id];
                const auto gives = [&](WarEffect e) { return static_cast<std::int64_t>(w[static_cast<int>(e)]); };
                const std::int64_t ground = rough ? u->rough_pct + gives(WarEffect::Rough) : 0;
                const std::int64_t arm = gives(sl.group == 1 ? WarEffect::Missiles : (u->traits & kTraitCavalry) != 0 ? WarEffect::Cavalry : WarEffect::Infantry);
                rs.attack_milli = rs.attack_milli * (100 + arm + ground) / 100;
                rs.volley.power_milli = rs.volley.power_milli * (100 + (sl.group == 1 ? arm : 0)) / 100;
                rs.defense_milli = rs.defense_milli * (100 + gives(WarEffect::Defence) + ground) / 100;
                if (rs.charge_pct > 0) rs.charge_pct = static_cast<std::int32_t>(std::max<std::int64_t>(0, rs.charge_pct + gives(WarEffect::Charge)));
                rs.speed_mm_per_tick = static_cast<std::int32_t>(rs.speed_mm_per_tick * (100 + gives(WarEffect::Speed)) / 100);
                rs.discipline = static_cast<std::int32_t>(std::max<std::int64_t>(0, std::min<std::int64_t>(100, rs.discipline + sl.reg->experience / 10 + gives(WarEffect::Discipline))));
                rs.stamina = static_cast<std::int32_t>(std::max<std::int64_t>(50, rs.stamina + gives(WarEffect::Stamina)));
            }
            // School features become tactical traits for the matching roles.
            if (c.sword_reserve_morale && u->tactics_role == "swordsmen") rs.traits |= kTraitRomanReserveMorale;
            if (c.hill_infantry_speed && (u->tactics_role == "spearmen" || u->tactics_role == "swordsmen")) {
                rs.traits |= kTraitSamniteHillSpeed;
            }
            // Start morale: base + experience (every 25 points give +2 morale), then campaign
            // modifiers (hunger status at P0 and crisis each -15); TacticsCore clamps 25..100 once.
            std::int64_t morale = u->start_morale_milli + static_cast<std::int64_t>(sl.reg->experience / 25) * 2000;
            if (!sl.army->supplied) morale -= 15000;
            if (c.crisis) morale -= 15000;
            if (s.realm.enabled) {
                if (realm_morale[c.id] == kNoMorale) realm_morale[c.id] = s.country_effects(c.id)[static_cast<int>(RealmEffect::Morale)];
                const CampaignPerson* leader = s.commander(sl.army->id, c.id);
                morale += static_cast<std::int64_t>(realm_morale[c.id] + (leader ? s.person_war(*leader)[static_cast<int>(WarEffect::Morale)] : 0)) * 1000;
            }
            rs.start_morale_milli = morale;
            out.spec.regiments.push_back(rs);

            RegimentPlan rp;
            rp.token = sl.reg->id;
            rp.pos = Vec2{xs[x_index], front ? (side == Side::A ? 54000 : 186000) : (side == Side::A ? 24000 : 216000)};
            rp.heading_mdeg = side == Side::A ? 90000 : 270000;
            rp.formation = (u->traits & kTraitPike) != 0 ? Formation::Phalanx : Formation::Line;
            const bool forward = sl.group == 0 || (u->traits & kTraitSkirmisher) != 0;  // skirmishers go with the line
            if (side == Side::A && forward) {
                rp.order.type = OrderType::Advance;  // chases the nearest enemy; ranged and cavalry hold
            } else {
                rp.order.type = OrderType::Hold;
            }
            // The player's tactic and the AI's battle style replace the default orders of their own
            // regiments only.
            const CampaignAiStyle* style = s.style_of(sl.army->country);
            const std::uint8_t tactic = sl.army->country == s.player_country && !style ? s.battle_stance : style ? style->battle : 0;
            if (tactic != 0) {
                const bool cavalry = (u->traits & kTraitCavalry) != 0;
                if (tactic == 1) {  // attack: the whole line advances
                    rp.order.type = OrderType::Advance;
                } else if (tactic == 2) {  // hold: everyone stands and receives the attack
                    rp.order.type = OrderType::Hold;
                } else if (tactic == 3) {  // flank: infantry advances, cavalry rides around a wing
                    if (cavalry) {
                        const std::int64_t wing_x = xs[x_index] < 185000 ? 15000 : 345000;
                        const std::int64_t enemy_y = side == Side::A ? 200000 : 40000;
                        rp.order.type = OrderType::Flank;
                        rp.order.waypoints = {Vec2{wing_x, rp.pos.y}, Vec2{wing_x, enemy_y}};
                    } else if (forward) {
                        rp.order.type = OrderType::Advance;
                    } else {
                        rp.order.type = OrderType::Hold;
                    }
                }
            }
            plan.regiments.push_back(rp);
        }
    };
    fill_side(a_slots, Side::A, out.plan_a);
    fill_side(b_slots, Side::B, out.plan_b);
    if (out.plan_a.regiments.size() != a_slots.size() || out.plan_b.regiments.size() != b_slots.size()) {
        return battle_err("/encounter", "deployment_overflow", std::to_string(req.encounter_id));
    }
    return out;
}

bool Campaign::Impl::retreat_army(CampaignArmyState& a, std::uint32_t battle_province) {
    const std::uint32_t cid = a.country;
    const int n = static_cast<int>(provinces.size());
    std::vector<int> dist(n + 1, -1);
    std::vector<std::uint32_t> queue{battle_province};
    dist[battle_province] = 0;
    for (std::size_t qi = 0; qi < queue.size(); ++qi) {
        const std::uint32_t cur = queue[qi];
        for (std::uint32_t nb : provinces[cur - 1].neighbors) {
            if (dist[nb] != -1) continue;
            dist[nb] = dist[cur] + 1;
            queue.push_back(nb);
        }
    }
    int best_dist = std::numeric_limits<int>::max();
    std::uint32_t target = 0;
    for (std::uint32_t id = 1; id <= provinces.size(); ++id) {
        if (id == battle_province || dist[id] < 0) continue;
        const CampaignProvinceState& p = provinces[id - 1];
        if (p.owner != cid && p.controller != cid && !allied(cid, p.owner) && !allied(cid, p.controller)) continue;
        if (dist[id] < best_dist || (dist[id] == best_dist && (target == 0 || id < target))) {
            best_dist = dist[id];
            target = id;
        }
    }
    a.retreated_this_season = true;
    if (target != 0) {
        a.province = target;
        add_log("retreat:" + std::to_string(a.id) + ":" + province(target).key);
        return true;
    }
    // No retreat route: the army surrenders; its men are lost (counted as war losses).
    a.alive = false;
    CampaignCountryState& c = country(cid);
    for (CampaignRegimentState& r : regiments) {
        if (r.army != a.id || r.men <= 0) continue;
        c.pending_military_deaths += r.men;
        r.men = 0;
    }
    add_log("surrender:" + std::to_string(a.id));
    return false;
}

bool Campaign::known_battle_stance(const std::string& stance) {
    return stance == "standard" || stance == "attack" || stance == "hold" || stance == "flank";
}

Status Campaign::set_battle_stance(const std::string& stance) {
    Impl& s = *impl_;
    if (s.pending_encounters.empty() || !battle_involves_player()) {
        return Status::err(foundation::make_error(ErrorCode::WrongPhase, "phase", "no_pending_battle", ""));
    }
    if (!known_battle_stance(stance)) {
        return Status::err(foundation::make_error(ErrorCode::InvalidArgument, "stance", "unknown_stance", stance));
    }
    s.battle_stance = stance == "attack" ? 1 : stance == "hold" ? 2 : stance == "flank" ? 3 : 0;
    return Status::success();
}

Status Campaign::accept_battle(const BattleResult& result) {
    Impl& s = *impl_;
    if (s.pending_encounters.empty()) {
        return Status::err(foundation::make_error(ErrorCode::WrongPhase, "phase", "no_pending_battle", ""));
    }
    s.battle_stance = 0;  // the tactic belongs to one battle
    const strategy::EncounterRequest req = s.pending_encounters.front();
    if (s.applied_encounters.count(req.encounter_id) != 0) {
        s.pending_encounters.erase(s.pending_encounters.begin());
        return Status::success();
    }
    const std::uint32_t ac = req.attacker_country + 1;
    const std::uint32_t dc = req.defender_country + 1;
    strategy::EncounterResult outcome = strategy::EncounterResult::Draw;
    int winning_side = -1;
    if (result.winner == 0) {
        outcome = strategy::EncounterResult::AttackerWins;
        winning_side = 0;
    } else if (result.winner == 1) {
        outcome = strategy::EncounterResult::DefenderWins;
        winning_side = 1;
    }

    // Strength before the battle, for the glory of the victory.
    std::int64_t side_men[2] = {0, 0}, side_power[2] = {0, 0};

    // 1. Regiment losses and experience (applied once: guarded by applied_encounters).
    for (const RegimentOutcome& o : result.outcomes) {
        if (o.token == 0 || o.token > 0xFFFFFFFFULL) continue;
        CampaignRegimentState* r = s.regiment(static_cast<std::uint32_t>(o.token));
        if (!r || r->men <= 0) continue;
        const std::int32_t old = r->men;
        if (const CampaignUnitType* u = s.unit(r->unit_key)) {
            side_men[static_cast<int>(o.side)] += old;
            side_power[static_cast<int>(o.side)] += static_cast<std::int64_t>(old) * (u->attack_milli + u->defense_milli);
        }
        std::int32_t remaining = std::max<std::int32_t>(0, std::min<std::int32_t>(old, o.remaining));
        CampaignArmyState* a = s.army(r->army);
        WarEffects led{};
        if (a && s.politics.leaders.enabled) led = s.army_war(*a);
        // A caring commander gathers the wounded.
        const std::int32_t saved = std::max(0, std::min(60, led[static_cast<int>(WarEffect::Losses)]));
        if (remaining > 0) remaining += (old - remaining) * saved / 100;
        r->men = remaining;
        if (!a) continue;
        const std::int32_t dead = old - remaining;
        const CampaignUnitType* kind = s.unit(r->unit_key);
        if (dead > 0 && !(kind && kind->mercenary)) s.country(a->country).pending_military_deaths += dead;
        if (remaining > 0) {
            const std::int32_t gain = 10 + ((winning_side >= 0 && static_cast<int>(o.side) == winning_side) ? 5 : 0) +
                                      std::max(-5, led[static_cast<int>(WarEffect::Experience)]);
            r->experience = std::min<std::int32_t>(100, r->experience + gain);
        }
    }

    auto side_ids = [&](std::uint64_t lead, const std::vector<std::uint64_t>& allies) {
        std::vector<std::uint32_t> ids;
        ids.push_back(static_cast<std::uint32_t>(lead));
        for (std::uint64_t x : allies) ids.push_back(static_cast<std::uint32_t>(x));
        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        return ids;
    };
    const std::vector<std::uint32_t> attackers = side_ids(req.attacker_lead, req.attacker_allies);
    const std::vector<std::uint32_t> defenders = side_ids(req.defender_lead, req.defender_allies);
    for (std::uint32_t id : attackers) {
        if (CampaignArmyState* a = s.army(id)) a->alive = s.army_alive_check(*a);
    }
    for (std::uint32_t id : defenders) {
        if (CampaignArmyState* a = s.army(id)) a->alive = s.army_alive_check(*a);
    }

    // 2. Positions, retreat or surrender. Controller changes only through sieges (P4).
    const std::uint32_t battle_province = req.area + 1;
    if (outcome == strategy::EncounterResult::AttackerWins) {
        for (std::uint32_t id : attackers) {
            if (CampaignArmyState* a = s.army(id); a && s.army_alive_check(*a)) a->province = battle_province;
        }
        for (std::uint32_t id : defenders) {
            if (CampaignArmyState* a = s.army(id); a && s.army_alive_check(*a)) s.retreat_army(*a, battle_province);
        }
    } else if (outcome == strategy::EncounterResult::DefenderWins) {
        for (std::uint32_t id : defenders) {
            if (CampaignArmyState* a = s.army(id); a && s.army_alive_check(*a)) a->province = battle_province;
        }
        for (std::uint32_t id : attackers) {
            if (CampaignArmyState* a = s.army(id); a && s.army_alive_check(*a)) s.retreat_army(*a, battle_province);
        }
    }
    for (std::uint32_t id : attackers) {
        if (CampaignArmyState* a = s.army(id)) a->fought_this_season = true;
    }
    for (std::uint32_t id : defenders) {
        if (CampaignArmyState* a = s.army(id)) a->fought_this_season = true;
    }

    // 3. War score: field victory +5, net battle balance capped at +-20 for the pair.
    const bool outnumbered = winning_side >= 0 && side_power[1 - winning_side] * 4 >= side_power[winning_side] * 5;
    if (winning_side >= 0) {
        const std::uint32_t winner_country = winning_side == 0 ? ac : dc;
        s.apply_war_points(ac, dc, winner_country, 5, true);
        const int beaten = 1 - winning_side;
        if (side_men[beaten] >= s.glory.battle_min_men) {
            s.award_glory(winner_country, s.glory.battle + (outnumbered ? s.glory.outnumbered : 0),
                          outnumbered ? "outnumbered" : "battle", battle_province);
        }
    }

    if (winning_side >= 0) {
        s.politics_after_battle(winning_side == 0 ? attackers : defenders, winning_side == 0 ? defenders : attackers,
                                static_cast<std::uint32_t>(req.encounter_id), outnumbered, battle_province);
    }

    // 4. Mirror the outcome in StrategyCore (the campaign remains the authority for control).
    s.world_sync();
    (void)strategy::apply_encounter_outcome(s.world, req, strategy::EncounterOutcome{outcome});
    s.world_sync();

    const std::string winner_key = winning_side == 0 ? s.country(ac).key : winning_side == 1 ? s.country(dc).key : "draw";
    s.add_log("battle:" + std::to_string(req.encounter_id) + ":" + winner_key + ":" + s.province(battle_province).key);
    s.applied_encounters.insert(req.encounter_id);
    s.pending_encounters.erase(s.pending_encounters.begin());
    s.prune_pending_encounters();
    return Status::success();
}

}  // namespace sim::imperium
