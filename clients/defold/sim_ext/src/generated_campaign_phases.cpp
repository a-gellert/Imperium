// Campaign season phases P4-P9 (GDD §03): sieges, budget, supply and population, recovery,
// internal politics, summary and publication.

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "campaign/campaign_internal.hpp"

namespace sim::imperium {

namespace {
using i64 = std::int64_t;
}

GrowthStep apply_growth(std::int32_t population, bool famine, std::int32_t remainder_milli) {
    GrowthStep out;
    out.population = population;
    out.remainder_milli = remainder_milli;
    if (famine) {
        const i64 total = static_cast<i64>(population) * 10 + remainder_milli;
        i64 loss = total / 1000;
        out.remainder_milli = static_cast<std::int32_t>(total % 1000);
        if (loss > population) loss = population;
        out.population -= static_cast<std::int32_t>(loss);
    } else {
        const i64 total = static_cast<i64>(population) * 3 + remainder_milli;
        const i64 add = total / 1000;
        out.remainder_milli = static_cast<std::int32_t>(total % 1000);
        out.population += static_cast<std::int32_t>(add);
    }
    return out;
}

RecruitStep apply_recruit_base(std::int32_t population, std::int32_t remainder_milli) {
    RecruitStep out;
    const i64 total = static_cast<i64>(population) + remainder_milli;
    out.gained = static_cast<std::int32_t>(total / 1000);
    out.remainder_milli = static_cast<std::int32_t>(total % 1000);
    return out;
}

// --- P4: sieges ---

// The city changes hands, after a siege or a storm.
void Campaign::Impl::capture_city(CampaignProvinceState& p, std::uint32_t besieger, const std::vector<std::uint32_t>& helpers, const std::map<std::uint32_t, int>& strength_of) {
    const std::uint32_t old_ctrl = p.controller;
    p.controller = besieger;
    p.resilience = p.max_resilience;
    p.besieged = false;
    p.works = 0;
    p.works_by = 0;
    p.storm = p.sally = false;
    p.spoils = 0;
    add_log("capture:" + p.key + ":" + country(besieger).key);
    change_authority(besieger, 3, "city");
    change_authority(old_ctrl, p.id == country(old_ctrl).original_capital ? -10 : -4, "lost_city");
    if (politics.leaders.enabled) {
        for (const CampaignArmyState& a : armies) {
            if (a.country != besieger || a.province != p.id || !a.siege || !army_alive_check(a)) continue;
            if (const CampaignPerson* leader = commander(a.id, besieger)) earn_trait(leader->id, "storm");
        }
    }
    if (p.owner == besieger) return;
    if (assault.enabled && assault.sack_gold_milli > 0 && at_war(besieger, p.owner)) {
        const CampaignAiStyle* style = style_of(besieger);
        if (!style) p.spoils = besieger;  // the player decides when the turn is over
        else if (style->sacks) sack(p, besieger);
    }
    take_spoils(besieger, p);
    const bool capital = !country(p.owner).minor && p.id == country(p.owner).original_capital;
    const std::int32_t pts = capital ? 25 : 10;
    award_glory(besieger, (capital ? glory.capital : glory.city) * (100 + (p.owner == glory_leader() ? diplomacy.leader_prize : 0)) / 100, capital ? "capital" : "city", p.id);
    for (std::uint32_t helper : helpers) {
        if (strength_of.at(helper) > 0) award_glory(helper, (capital ? glory.capital : glory.city) / 2, "joint_siege", p.id);
    }
    std::uint32_t target = p.owner;
    if (!at_war(besieger, target) && at_war(besieger, old_ctrl)) target = old_ctrl;
    apply_war_points(besieger, target, besieger, pts, false);
    if (p.id == country(p.owner).original_capital) country(p.owner).capital_lost_this_season = true;
    open_gates(besieger, p, old_ctrl);
}

void Campaign::Impl::run_siege() {
    for (CampaignProvinceState& p : provinces) {
        const bool stormed = p.stormed;
        p.stormed = false;
        const bool burnt = p.sallied && p.works == 0;
        p.sallied = p.sally = false;
        p.besieged = false;
        const std::uint32_t ctrl = p.controller;
        if (ctrl == 0 || ctrl > countries.size()) continue;
        std::vector<std::uint32_t> hostile;
        bool defender_present = false;
        for (const CampaignArmyState& a : armies) {
            if (!army_alive_check(a) || a.province != p.id) continue;
            if (a.country == ctrl) {
                defender_present = true;
            } else if (at_war(a.country, ctrl)) {
                if (std::find(hostile.begin(), hostile.end(), a.country) == hostile.end()) hostile.push_back(a.country);
            }
        }
        if (hostile.empty()) {
            if (p.resilience < p.max_resilience) p.resilience += 1;
            build_siege_works(p, 0);
            continue;
        }
        std::sort(hostile.begin(), hostile.end());
        p.besieged = true;  // a hostile army in the province blocks the city's supply
        if (defender_present) continue;  // field defence prevents the siege until the battle is fought
        // Different hostile countries do not pool their besieging regiments: the strongest
        // contributor (tie: smaller country id) conducts the siege (GDD §08).
        std::uint32_t besieger = hostile.front();
        int qualifying = -1;
        std::map<std::uint32_t, int> strength_of;
        for (std::uint32_t candidate : hostile) {
            int count = 0;
            for (const CampaignArmyState& a : armies) {
                if (a.country != candidate || a.province != p.id || !army_alive_check(a)) continue;
                if (a.retreated_this_season || !a.siege || !a.supplied) continue;
                for (const CampaignRegimentState& r : regiments) {
                    if (r.army != a.id || r.men <= 0) continue;
                    const CampaignUnitType* u = unit(r.unit_key);
                    if (!u) continue;
                    if (static_cast<i64>(r.men) * 2 >= u->men) count += 1 + u->siege;
                }
                if (politics.leaders.enabled) count += std::max(0, std::min(3, army_war(a)[static_cast<int>(WarEffect::Siege)]));
            }
            strength_of[candidate] = count;
            if (count > qualifying) {
                qualifying = count;
                besieger = candidate;
            }
        }
        // Allies under the same walls work together; the city still falls to the strongest of them.
        std::vector<std::uint32_t> helpers;
        if (diplomacy.joint_sieges) {
            for (std::uint32_t other : hostile) {
                if (other == besieger || !fight_together(other, besieger)) continue;
                helpers.push_back(other);
                qualifying += strength_of[other];
            }
        }
        if (stormed || burnt) continue;  // the assault was the deed of this turn; or there is everything to be built again
        build_siege_works(p, besieger);
        // A harbour that nobody blockades feeds the city.
        if (naval.enabled && p.coast && country(ctrl).blockaded_by == 0 && sea_power(ctrl) > sea_power(besieger)) qualifying = qualifying * naval.siege_pct / 100;
        // Great walls of the realm layer call for great armies.
        if (realm.enabled && qualifying >= 6) p.resilience -= 2 + std::min(4, (qualifying - 3) / 3);
        else if (qualifying >= 4) p.resilience -= 2;
        else if (qualifying >= 2) p.resilience -= 1;
        else p.resilience += 1;
        if (const PolGift* g = qualifying >= 4 ? gift_of(besieger) : nullptr) p.resilience -= g->walls;
        if (p.resilience > p.max_resilience) p.resilience = p.max_resilience;
        if (p.resilience < 0) p.resilience = 0;
        if (p.resilience == 0) capture_city(p, besieger, helpers, strength_of);
    }
}

// --- P5: budget ---

void Campaign::Impl::run_budget() {
    if (realm.enabled) {
        run_realm_budget();
        return;
    }
    const strategy::AccountId sys_gold = ledger.system_account(strategy::Currency::Gold);
    const strategy::AccountId sys_grain = ledger.system_account(strategy::Currency::Grain);
    for (CampaignCountryState& c : countries) {
        if (c.eliminated) continue;
        int32_t own_controlled = 0;
        for (CampaignProvinceState& p : provinces) {
            if (p.owner != c.id || p.controller != c.id) continue;
            ++own_controlled;
            // Tax base in milli-gold: min(P, 20 000) + max(P - 20 000, 0) / 4.
            const i64 base_milli = std::min<i64>(p.population, 20000) + std::max<i64>(p.population - 20000, 0) / 4;
            const i64 num = base_milli * c.tax_rate_bp * (100 - p.autonomy) * p.loyalty;
            const i64 total = num + p.tax_remainder;
            const i64 tax = total / 100000000LL;
            p.tax_remainder = total % 100000000LL;
            if (tax > 0) {
                (void)ledger.post(strategy::Currency::Gold, sys_gold, c.gold_account, tax, "tax:" + p.key, season);
            }
            if (has_building(p, "market")) {
                (void)ledger.post(strategy::Currency::Gold, sys_gold, c.gold_account, 3000, "market:" + p.key, season);
            }
            i64 farms = 0;
            for (const std::string& b : p.buildings) farms += b == "farm" ? 1 : 0;
            i64 produced = 2000 + 4000 * farms + (p.goods == "grain" ? 3000 : 0);
            if (is_autumn()) produced += 2000 * farms;
            (void)ledger.post(strategy::Currency::Grain, sys_grain, c.grain_account, produced, "harvest:" + p.key, season);
        }
        // Mandatory expenses may leave the treasury in debt (GDD §05).
        const i64 admin = (static_cast<i64>(own_controlled) + 2 * std::max(0, own_controlled - 8)) * 1000;
        if (admin > 0) {
            (void)ledger.post(strategy::Currency::Gold, c.gold_account, sys_gold, admin, "administration", season, true);
        }
        i64 building_count = 0;
        for (const CampaignProvinceState& p : provinces) {
            if (p.owner == c.id && p.controller == c.id) building_count += static_cast<i64>(p.buildings.size());
        }
        if (building_count > 0) {
            (void)ledger.post(strategy::Currency::Gold, c.gold_account, sys_gold, building_count * 1000, "buildings", season, true);
        }
        // Army upkeep: first L = 4 + 2*C regiments at normal rate sorted by upkeep desc, id asc; rest double.
        std::vector<std::pair<i64, std::uint32_t>> upkeeps;
        for (const CampaignRegimentState& r : regiments) {
            if (r.men <= 0) continue;
            const CampaignArmyState* a = army(r.army);
            if (!a || a->country != c.id) continue;
            const CampaignUnitType* u = unit(r.unit_key);
            if (!u) continue;
            upkeeps.emplace_back(u->upkeep_gold_milli, r.id);
        }
        std::sort(upkeeps.begin(), upkeeps.end(), [](const auto& x, const auto& y) {
            if (x.first != y.first) return x.first > y.first;
            return x.second < y.second;
        });
        const i64 limit = 4 + 2 * static_cast<i64>(own_controlled);
        i64 upkeep = 0;
        for (std::size_t i = 0; i < upkeeps.size(); ++i) {
            upkeep += upkeeps[i].first * (static_cast<i64>(i) < limit ? 1 : 2);
        }
        if (c.crisis) upkeep /= 2;  // crisis halves upkeep after the surcharge (architecture §6)
        if (upkeep > 0) {
            (void)ledger.post(strategy::Currency::Gold, c.gold_account, sys_gold, upkeep, "upkeep", season, true);
        }
        // Influence: +2 per season and +1 for an effective capital (cap 50).
        const std::uint32_t cap = effective_capital(c.id);
        const bool cap_ok = cap != 0 && province(cap).owner == c.id && province(cap).controller == c.id;
        c.influence = std::min<std::int32_t>(50, c.influence + 2 + (cap_ok ? 1 : 0));
    }
    run_trade_payments();
}

// --- P6: supply and population ---

bool Campaign::Impl::in_supply_network(const CampaignArmyState& a) const {
    const std::uint32_t cid = a.country;
    std::vector<int> depth(provinces.size() + 1, -1);
    std::vector<std::uint32_t> queue;
    queue.push_back(a.province);
    depth[a.province] = 0;
    for (std::size_t qi = 0; qi < queue.size(); ++qi) {
        const std::uint32_t cur = queue[qi];
        const CampaignProvinceState& p = province(cur);
        const bool own_source = p.owner == cid && p.controller == cid && !p.besieged;
        const bool allied_source = allied(cid, p.owner) && p.controller == p.owner && !p.besieged;
        if (own_source || allied_source) return true;
        if (depth[cur] >= 3) continue;
        for (std::uint32_t nb : p.neighbors) {
            if (depth[nb] != -1) continue;
            const CampaignProvinceState& np = province(nb);
            const bool passable = np.owner == cid || np.controller == cid || allied(cid, np.owner) ||
                                  allied(cid, np.controller) || passage_active(cid, np.controller);
            if (!passable) continue;  // only friendly or own-occupied land
            depth[nb] = depth[cur] + 1;
            queue.push_back(nb);
        }
    }
    return false;
}

void Campaign::Impl::distribute_deaths(CampaignCountryState& c, std::int32_t deaths_in) {
    if (deaths_in <= 0) return;
    std::vector<std::uint32_t> ids;
    i64 total_pop = 0;
    for (const CampaignProvinceState& p : provinces) {
        if (p.owner != c.id) continue;
        ids.push_back(p.id);
        total_pop += p.population;
    }
    if (ids.empty() || total_pop <= 0) {
        add_log("deaths_unallocated:" + c.key + ":" + std::to_string(deaths_in));
        return;
    }
    const i64 deaths = std::min<i64>(deaths_in, total_pop);
    struct Remainder {
        std::uint32_t id;
        i64 rem;
    };
    std::vector<Remainder> rems;
    i64 given = 0;
    for (std::uint32_t id : ids) {
        CampaignProvinceState& p = province(id);
        const i64 num = deaths * p.population;
        const i64 base = num / total_pop;
        p.population -= static_cast<std::int32_t>(base);
        given += base;
        rems.push_back(Remainder{id, num % total_pop});
    }
    std::sort(rems.begin(), rems.end(), [](const Remainder& x, const Remainder& y) {
        if (x.rem != y.rem) return x.rem > y.rem;
        return x.id < y.id;
    });
    i64 left = deaths - given;
    for (const Remainder& r : rems) {
        if (left <= 0) break;
        CampaignProvinceState& p = province(r.id);
        if (p.population <= 0) continue;
        p.population -= 1;
        --left;
    }
    add_house_log(c.id, "military_losses:" + c.key + ":" + std::to_string(deaths));
}

// Grain merchants (scenario grain_price_milli): what the granary lacks for this season's cities and
// connected armies is bought with the gold at hand. Debt is never taken for it.
void Campaign::Impl::buy_missing_grain() {
    for (CampaignCountryState& c : countries) {
        if (c.eliminated) continue;
        i64 need = 0;
        for (const CampaignProvinceState& p : provinces) {
            if (p.owner == c.id && p.controller == c.id) need += p.population / 5;
        }
        for (const CampaignArmyState& a : armies) {
            if (a.country != c.id || !army_alive_check(a) || !in_supply_network(a)) continue;
            for (const CampaignRegimentState& r : regiments) {
                const CampaignUnitType* u = r.army == a.id && r.men > 0 ? unit(r.unit_key) : nullptr;
                if (u) need += is_winter() ? u->grain_milli * 5 / 4 : u->grain_milli;
            }
        }
        const i64 gold = std::max<i64>(0, ledger.balance(c.gold_account));
        const i64 amount = std::min(need - ledger.balance(c.grain_account), gold * 1000 / grain_price_milli);
        if (amount <= 0) continue;
        const i64 price = amount * grain_price_milli / 1000;
        if (price > 0) {
            (void)ledger.post(strategy::Currency::Gold, c.gold_account, ledger.system_account(strategy::Currency::Gold), price,
                              "grain_market", season);
        }
        (void)ledger.post(strategy::Currency::Grain, ledger.system_account(strategy::Currency::Grain), c.grain_account, amount,
                          "grain_market", season);
        add_house_log(c.id, "grain_bought:" + c.key + ":" + std::to_string(amount / 1000) + ":" + std::to_string(price / 1000));
    }
}

void Campaign::Impl::run_supply() {
    if (grain_price_milli > 0) buy_missing_grain();
    const strategy::AccountId sys_grain = ledger.system_account(strategy::Currency::Grain);

    // 1. Civilian consumption of own controlled cities (province id order).
    for (CampaignCountryState& c : countries) {
        if (c.eliminated) continue;
        for (CampaignProvinceState& p : provinces) {
            if (p.owner != c.id || p.controller != c.id) continue;
            const i64 need = p.population / 5;  // population / 5000 grain, milli-grain
            if (need <= 0) {
                p.famine = false;
                continue;
            }
            const i64 bal = ledger.balance(c.grain_account);
            if (bal >= need) {
                (void)ledger.post(strategy::Currency::Grain, c.grain_account, sys_grain, need, "ration_city:" + p.key, season);
                p.famine = false;
            } else {
                if (bal > 0) {
                    (void)ledger.post(strategy::Currency::Grain, c.grain_account, sys_grain, bal, "ration_city:" + p.key, season);
                }
                p.famine = true;
            }
        }
    }

    // 2. Army feeding order: higher priority first, then smaller army id.
    std::vector<CampaignArmyState*> order;
    for (CampaignArmyState& a : armies) {
        if (army_alive_check(a)) order.push_back(&a);
    }
    std::sort(order.begin(), order.end(), [](const CampaignArmyState* x, const CampaignArmyState* y) {
        if (x->priority != y->priority) return x->priority > y->priority;
        return x->id < y->id;
    });
    std::vector<bool> connected(armies.size(), false);
    for (const CampaignArmyState* a : order) connected[a->id - 1] = in_supply_network(*a);

    for (CampaignArmyState* a : order) {
        CampaignCountryState& c = country(a->country);
        bool full = true;
        const bool net = connected[a->id - 1];
        for (CampaignRegimentState& r : regiments) {
            if (r.army != a->id || r.men <= 0) continue;
            const CampaignUnitType* u = unit(r.unit_key);
            if (!u) continue;
            const i64 need = ration(*a, *u);
            const i64 treasury = net ? std::max<i64>(0, ledger.balance(c.grain_account)) : 0;
            const i64 baggage = std::max<i64>(0, ledger.balance(a->baggage_account));
            if (treasury + baggage >= need) {
                const i64 from_t = std::min(treasury, need);
                const i64 from_b = need - from_t;
                if (from_t > 0) {
                    (void)ledger.post(strategy::Currency::Grain, c.grain_account, sys_grain, from_t, "ration:" + std::to_string(a->id), season);
                }
                if (from_b > 0) {
                    (void)ledger.post(strategy::Currency::Grain, a->baggage_account, sys_grain, from_b, "ration_baggage:" + std::to_string(a->id), season);
                }
            } else {
                if (treasury > 0) {
                    (void)ledger.post(strategy::Currency::Grain, c.grain_account, sys_grain, treasury, "ration:" + std::to_string(a->id), season);
                }
                if (baggage > 0) {
                    (void)ledger.post(strategy::Currency::Grain, a->baggage_account, sys_grain, baggage, "ration_baggage:" + std::to_string(a->id), season);
                }
                // Partial ration: 5% hunger attrition with an accumulated fraction.
                const i64 total = static_cast<i64>(r.men) * 50 + r.hunger_remainder_milli;
                std::int32_t deaths = static_cast<std::int32_t>(total / 1000);
                r.hunger_remainder_milli = static_cast<std::int32_t>(total % 1000);
                if (deaths > r.men) deaths = r.men;
                r.men -= deaths;
                c.pending_military_deaths += deaths;
                full = false;
                if (deaths > 0) add_house_log(c.id, "hunger:" + std::to_string(a->id) + ":" + std::to_string(r.id) + ":-" + std::to_string(deaths));
            }
        }
        a->next_supplied = full;
        a->baggage_milli = ledger.balance(a->baggage_account);
    }

    // 3. Refill baggage trains of connected armies from the remaining treasury grain.
    for (CampaignArmyState* a : order) {
        if (!army_alive_check(*a)) continue;
        if (!connected[a->id - 1]) continue;
        CampaignCountryState& c = country(a->country);
        i64 capacity = 0;
        for (const CampaignRegimentState& r : regiments) {
            if (r.army != a->id || r.men <= 0) continue;
            const CampaignUnitType* u = unit(r.unit_key);
            if (u) capacity += 2 * u->grain_milli;
        }
        const i64 current = ledger.balance(a->baggage_account);
        if (current < capacity) {
            const i64 avail = std::max<i64>(0, ledger.balance(c.grain_account));
            const i64 fill = std::min(capacity - current, avail);
            if (fill > 0) {
                (void)ledger.post(strategy::Currency::Grain, c.grain_account, a->baggage_account, fill, "baggage:" + std::to_string(a->id), season);
            }
        }
        a->baggage_milli = ledger.balance(a->baggage_account);
    }

    // 4. Military deaths reduce the population of all owned provinces (including occupied ones) once.
    for (CampaignCountryState& c : countries) {
        const std::int32_t deaths = c.pending_military_deaths;
        c.pending_military_deaths = 0;
        if (deaths > 0) distribute_deaths(c, deaths);
    }

    // 5. Growth / famine, then the recruit base and its 5% cap.
    for (CampaignCountryState& c : countries) {
        if (c.eliminated) continue;
        if (realm.enabled) {
            run_realm_growth(c);
            continue;
        }
        for (CampaignProvinceState& p : provinces) {
            if (p.owner != c.id) continue;
            if (p.controller != p.owner) continue;  // occupied cities neither eat nor grow
            if (p.famine || p.loyalty >= 50) {
                const GrowthStep g = apply_growth(p.population, p.famine, p.growth_remainder_milli);
                p.population = g.population;
                p.growth_remainder_milli = g.remainder_milli;
            }
        }
        i64 eligible_pop = 0;
        for (CampaignProvinceState& p : provinces) {
            if (p.owner != c.id || p.controller != c.id || p.loyalty < 50) continue;
            eligible_pop += p.population;
            const RecruitStep r = apply_recruit_base(p.population, p.recruit_remainder_milli);
            p.recruit_remainder_milli = r.remainder_milli;
            c.recruits += r.gained;
        }
        const std::int32_t cap = static_cast<std::int32_t>(eligible_pop * 5 / 100);
        if (c.recruits > cap) {
            c.recruits = cap;
            for (CampaignProvinceState& p : provinces) {
                if (p.owner == c.id && p.controller == c.id && p.loyalty >= 50) p.recruit_remainder_milli = 0;
            }
        }
    }
}

// --- P7: replenishment ---

void Campaign::Impl::run_recovery() {
    for (CampaignCountryState& c : countries) {
        if (c.eliminated || c.crisis) continue;
        const strategy::AccountId sys_gold = ledger.system_account(strategy::Currency::Gold);
        for (const CampaignArmyState& a : armies) {
            if (a.country != c.id || !army_alive_check(a)) continue;
            if (a.retreated_this_season || a.fought_this_season || !a.next_supplied) continue;
            const CampaignProvinceState& p = province(a.province);
            if (p.owner != c.id || p.controller != c.id || p.besieged) continue;
            for (CampaignRegimentState& r : regiments) {
                if (r.army != a.id || r.men <= 0) continue;
                const CampaignUnitType* u = unit(r.unit_key);
                if (!u || u->mercenary) continue;  // hired men are not replaced
                const std::int32_t desired = std::min(u->men - r.men, u->men * 10 / 100);
                if (desired <= 0) continue;
                std::int32_t add = std::min(desired, c.recruits);
                if (add <= 0) continue;
                auto cost_for = [&](std::int32_t men) -> i64 {
                    i64 cost = u->cost_gold_milli * men / u->men;
                    if (is_spring()) cost = cost * 9 / 10;  // spring recruitment discount 10%
                    return cost;
                };
                const i64 gold = ledger.balance(c.gold_account);
                while (add > 0 && cost_for(add) > gold) --add;
                if (add <= 0) continue;
                const i64 cost = cost_for(add);
                if (cost > 0) {
                    (void)ledger.post(strategy::Currency::Gold, c.gold_account, sys_gold, cost, "replenish:" + std::to_string(r.id), season);
                }
                c.recruits -= add;
                const std::int32_t old_men = r.men;
                const std::int32_t old_exp = r.experience;
                r.experience = static_cast<std::int32_t>(static_cast<i64>(old_exp) * old_men / (old_men + add));
                r.men += add;
                add_house_log(c.id, "replenish:" + std::to_string(r.id) + ":+" + std::to_string(add));
            }
        }
    }
    run_queues();
}

// --- P8: loyalty, war exhaustion, crisis ---

void Campaign::Impl::run_politics() {
    for (const CampaignCountryState& c : countries) {
        if (c.eliminated) continue;
        if (realm.enabled) {
            run_realm_politics(c);
            continue;
        }
        for (CampaignProvinceState& p : provinces) {
            if (p.owner != c.id || p.controller != c.id) continue;
            std::int32_t delta = 1;  // normal management policy (+1 loyalty)
            if (has_building(p, "temple")) delta += 2;
            int garrison = 0;
            for (const CampaignArmyState& a : armies) {
                if (a.country != c.id || a.province != p.id || !army_alive_check(a)) continue;
                for (const CampaignRegimentState& r : regiments) {
                    if (r.army == a.id && r.men > 0) ++garrison;
                }
            }
            if (garrison >= 2) delta += 2;
            if (p.conquered_season != 0 && season < p.conquered_season + 4) delta -= 3;
            if (p.culture != c.culture) delta -= 2;
            if (p.famine) delta -= 5;
            if (c.war_exhaustion >= 5) delta -= 2;
            if (c.tax_rate_bp <= 7500) delta += 2;
            else if (c.tax_rate_bp >= 12500) delta -= 2;
            p.loyalty = std::max<std::int32_t>(0, std::min<std::int32_t>(100, p.loyalty + delta));
        }
    }
    for (CampaignCountryState& c : countries) {
        if (c.eliminated) {
            c.capital_lost_this_season = false;
            continue;
        }
        std::uint32_t earliest_war = 0;
        bool in_war = false;
        for (const CampaignWarState& w : wars) {
            if (!w.active || (w.a != c.id && w.b != c.id) || !real_war(w)) continue;
            if (!in_war || w.started_season < earliest_war) earliest_war = w.started_season;
            in_war = true;
        }
        if (in_war) {
            const std::uint32_t war_seasons = season >= earliest_war ? season - earliest_war + 1 : 1;
            const PolGift* gift = gift_of(c.id);
            if (war_seasons % static_cast<std::uint32_t>(gift ? gift->weary : 2) == 0) c.war_exhaustion = std::min<std::int32_t>(10, c.war_exhaustion + 1);
            if (c.capital_lost_this_season) c.war_exhaustion = std::min<std::int32_t>(10, c.war_exhaustion + 1);
        } else if (c.war_exhaustion > 0) {
            c.war_exhaustion -= 1;
        }
        c.capital_lost_this_season = false;
        const i64 gold = ledger.balance(c.gold_account);
        if (gold < 0) {
            c.negative_streak += 1;
            c.next_crisis = c.crisis || c.negative_streak >= 2;
            if (c.next_crisis) dismiss_mercenaries(c);
        } else {
            c.negative_streak = 0;
            c.next_crisis = false;
        }
    }
    if (politics.enabled) {
        for (CampaignCountryState& c : countries) {
            if (!c.eliminated) run_political_season(c);
        }
    }
}

// --- P9: summary, victory check, publication ---

void Campaign::Impl::run_summary() {
    // Elimination is decided before glory scoring: a country that lost its last province gets
    // no further points this season (GDD §02, §03).
    for (CampaignCountryState& c : countries) {
        bool any_owned = false;
        for (const CampaignProvinceState& p : provinces) any_owned = any_owned || p.owner == c.id;
        c.eliminated = !any_owned;
    }
    raise_small_states();
    if (season % 4 == 0) {
        for (CampaignCountryState& c : countries) {
            if (c.eliminated || (c.minor && !characters.enabled)) continue;
            std::int32_t pts = 0;
            for (const CampaignCountryState& cap_owner : countries) {
                if (cap_owner.minor) continue;
                const CampaignProvinceState& p = province(cap_owner.original_capital);
                if (p.owner == c.id && p.controller == c.id) pts += 2;
            }
            int32_t own_controlled = 0;
            i64 loyalty_sum = 0;
            for (const CampaignProvinceState& p : provinces) {
                if (p.owner == c.id && p.controller == c.id) {
                    ++own_controlled;
                    loyalty_sum += p.loyalty;
                }
            }
            if (own_controlled >= 3 && loyalty_sum >= static_cast<i64>(own_controlled) * 70) pts += glory.stable;
            int32_t active_trades = 0;
            for (const CampaignTradeState& t : trades) {
                // A trade earns its glory point only in a season whose P5 payment succeeded;
                // it still counts in the season it expires after the final payment.
                if (t.last_paid_season == season && (t.buyer == c.id || t.seller == c.id)) ++active_trades;
            }
            pts += std::min(glory.trades_max, active_trades);
            if (glory.conquest > 0) {
                pts += std::min(glory.conquest_max, glory.conquest * std::max(0, own_controlled - start_cities[c.id - 1]));
            }
            if (realm.enabled) {
                std::int32_t flourishing = 0;
                for (const CampaignProvinceState& p : provinces) {
                    if (p.owner == c.id && p.controller == c.id && p.prosperity >= glory.flourishing_from) ++flourishing;
                }
                pts += std::min(glory.flourishing_max, flourishing);
            }
            if (diplomacy.enabled) pts += diplomacy.vassal_season_glory * static_cast<std::int32_t>(vassals_of(c.id).size());
            c.glory += pts;
        }
    }
    // An eliminated country leaves its wars, alliances and agreements.
    for (CampaignCountryState& c : countries) {
        if (!c.eliminated) continue;
        for (CampaignWarState& w : wars) {
            if (w.active && (w.a == c.id || w.b == c.id)) {
                w.active = false;
                w.ended_season = season;
                w.truce_until = 0;
            }
        }
        for (CampaignTradeState& t : trades) {
            if (t.active && (t.buyer == c.id || t.seller == c.id)) {
                t.active = false;
                t.blocked_seasons = 0;
            }
        }
        alliances.erase(std::remove_if(alliances.begin(), alliances.end(),
                                       [&](const std::pair<std::uint32_t, std::uint32_t>& pr) {
                                           return pr.first == c.id || pr.second == c.id;
                                       }),
                        alliances.end());
    }
    run_diplomacy_season();
    // Early victory (glory mode, GDD §02; small states stand aside): every non-eliminated country counts the regional
    // capitals (each country's original capital province) it both owns and controls. Holding at
    // least ceil(2/3 * country_count) for 8 consecutive seasons wins immediately.
    auto capitals_held = [&](std::uint32_t country_id) {
        int32_t n = 0;
        for (const CampaignCountryState& cap_owner : countries) {
            if (cap_owner.minor) continue;
            const CampaignProvinceState& p = province(cap_owner.original_capital);
            if (p.owner == country_id && p.controller == country_id) ++n;
        }
        return n;
    };
    if (victory.mode == "glory") {
        const int32_t capitals_total = static_cast<int32_t>(
            std::count_if(countries.begin(), countries.end(), [](const CampaignCountryState& c) { return !c.minor; }));
        const int32_t capitals_needed = glory.early_capitals > 0 ? static_cast<int32_t>(glory.early_capitals)
                                                                : (2 * capitals_total + 2) / 3;  // ceil(2/3 * N)
        for (CampaignCountryState& c : countries) {
            if (c.eliminated || c.minor || capitals_held(c.id) < capitals_needed) {
                c.early_victory_streak = 0;
            } else {
                c.early_victory_streak += 1;
            }
        }
    }
    auto leader_by_glory = [&]() -> std::uint32_t {
        std::uint32_t best = 0;
        for (const CampaignCountryState& c : countries) {
            if (c.eliminated || c.minor) continue;
            if (best == 0) {
                best = c.id;
                continue;
            }
            const CampaignCountryState& b = country(best);
            if (c.glory != b.glory) {
                if (c.glory > b.glory) best = c.id;
            } else if (capitals_held(c.id) != capitals_held(b.id)) {
                if (capitals_held(c.id) > capitals_held(b.id)) best = c.id;
            } else if (ledger.balance(c.gold_account) != ledger.balance(b.gold_account)) {
                if (ledger.balance(c.gold_account) > ledger.balance(b.gold_account)) best = c.id;
            } else if (c.id < b.id) {
                best = c.id;
            }
        }
        return best;
    };
    const CampaignCountryState& player = country(player_country);
    const std::uint32_t enemy_id = other_country(player_country);
    const CampaignCountryState& enemy = country(enemy_id);
    auto finish = [&](std::uint32_t winner, const std::string& reason) {
        finished = true;
        winner_country = winner;
        end_reason = reason;
        add_log("finished:" + reason + ":" + country(winner).key);
    };
    if (played_on()) {
        // The result stands; only the fall of the player's own state ends a game that is played on.
        if (player.eliminated) {
            const std::uint32_t leader = leader_by_glory();
            finish(leader != 0 ? leader : enemy_id, "elimination");
        }
    } else if (victory.mode == "glory") {
        if (player.eliminated) {
            std::uint32_t leader = leader_by_glory();
            if (leader == 0) leader = enemy_id;
            finish(leader, "elimination");
        } else {
            std::uint32_t early = 0;
            for (const CampaignCountryState& c : countries) {
                if (c.eliminated || c.early_victory_streak < static_cast<std::int32_t>(glory.early_seasons)) continue;
                if (early == 0) {
                    early = c.id;
                    continue;
                }
                const CampaignCountryState& b = country(early);
                if (capitals_held(c.id) != capitals_held(b.id)) {
                    if (capitals_held(c.id) > capitals_held(b.id)) early = c.id;
                } else if (ledger.balance(c.gold_account) != ledger.balance(b.gold_account)) {
                    if (ledger.balance(c.gold_account) > ledger.balance(b.gold_account)) early = c.id;
                } else if (c.id < b.id) {
                    early = c.id;
                }
            }
            if (early != 0) {
                finish(early, "early_victory");
            } else if (season >= seasons_total) {
                const std::uint32_t leader = leader_by_glory();
                finish(leader != 0 ? leader : player_country, "glory");
            }
        }
    } else if (player.eliminated) {
        finish(enemy_id, "elimination");
    } else if (enemy.eliminated) {
        finish(player_country, "elimination");
    } else if (victory.require_original_capital && province(victory.original_capital).owner != player_country) {
        finish(enemy_id, "capital_lost");
    } else if (season >= seasons_total) {
        bool ok = true;
        if (victory.require_original_capital) {
            const CampaignProvinceState& cap = province(victory.original_capital);
            ok = ok && cap.owner == player_country && cap.controller == player_country;
        }
        int fort = 0;
        for (std::uint32_t pid : victory.fortresses) {
            const CampaignProvinceState& fp = province(pid);
            if (fp.owner == player_country && fp.controller == player_country) ++fort;
        }
        ok = ok && fort >= static_cast<int>(victory.fortresses_needed);
        finish(ok ? player_country : enemy_id, ok ? "objective" : "objective_failed");
    }
    if (finished) {
        stage = SeasonStage::Summary;
        return;
    }
    next_season();
}

void Campaign::Impl::next_season() {
    season += 1;
    add_log("season:" + std::to_string(season));
    open_season();
    stage = SeasonStage::Planning;
}

// After the last turn: the winner stays on record, and the turns go on without a limit.
foundation::Status Campaign::play_on() {
    Impl& s = *impl_;
    if (!s.finished || s.country(s.player_country).eliminated) {
        return foundation::Status::err(foundation::make_error(foundation::ErrorCode::WrongPhase, "phase", "wrong_phase", "play_on"));
    }
    s.finished = false;
    s.seasons_total = kEndlessSeasons;
    s.add_log("played_on");
    s.next_season();
    return foundation::Status::success();
}

}  // namespace sim::imperium
