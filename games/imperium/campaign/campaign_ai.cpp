// Ruling styles of the AI countries (scenario "ai_styles"): army objectives in P1 and, in P2,
// peace, war, trade, alliances, construction and recruitment. The AI issues the same orders and
// pays the same prices as the player. Countries without a style keep the stage-4/5 behaviour.

#include <algorithm>
#include <cstdlib>
#include <cstdint>
#include <limits>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "campaign/campaign_internal.hpp"
#include "foundation/rng.hpp"

namespace sim::imperium {

namespace {

using i64 = std::int64_t;
using u32 = std::uint32_t;

constexpr std::int32_t kSeasonMove = 4;
constexpr u32 kAmbitionStream = 1U << 20, kCharacterStream = 1U << 21;
constexpr std::int32_t kUnreachable = std::numeric_limits<std::int32_t>::max();

// Cheapest marches from one province. Hostile land can only be the last step.
struct Routes {
    std::vector<std::int32_t> cost;  // by province id
    std::vector<u32> prev;
};

std::vector<u32> path_to(const Routes& r, u32 from, u32 to) {
    std::vector<u32> path;
    if (to == from || r.cost[to] == kUnreachable) return path;
    for (u32 cur = to; cur != from; cur = r.prev[cur]) path.push_back(cur);
    std::reverse(path.begin(), path.end());
    return path;
}

struct AiArmy {
    CampaignArmyState* army = nullptr;
    i64 strength = 0;
    int fit = 0;  // regiments able to besiege
    bool resting = false;
    bool reserve = false;  // home guard: defends own land only
    bool assigned = false;
    Routes routes;
};

struct AiTarget {
    u32 province = 0;
    i64 value = 0;
    i64 defence = 0;
    int regiments = 2;
    bool own = false;
};

}  // namespace

const CampaignAiStyle* Campaign::Impl::style_of(u32 country_id) const {
    if (country_id == player_country && !autoplay) return nullptr;
    const std::string& key = country(country_id).ai_style;
    if (key.empty()) return nullptr;
    for (const CampaignAiStyle& s : ai_styles) {
        if (s.key == key) return &s;
    }
    return nullptr;
}

// Every campaign has other rulers: boldness differs by up to 15% either way for the whole game.
CampaignAiStyle Campaign::Impl::tempered(const CampaignAiStyle& style, u32 country_id) const {
    if (characters.enabled) {
        // The ambition of the ruler and the strength of the state beside its neighbours.
        CampaignAiStyle out = style;
        const std::int32_t will = ambition(country_id);
        const std::int32_t caution = 100 + (50 - will) * 2 / 5;
        out.attack_ratio = out.attack_ratio * caution / 100;
        out.war_ratio = out.war_ratio * caution / 100;
        out.regiments_per_province = out.regiments_per_province * (90 + will / 5) / 100;
        if (country(country_id).minor && will >= characters.minor_ambition) {
            out.regiments_per_province = out.regiments_per_province * 14 / 10;  // everything for the army
            out.attack_ratio = out.attack_ratio * 8 / 10;
            out.war_ratio = out.war_ratio * 6 / 10;  // or it will never be more than a town
            out.gold_reserve /= 2;
        }
        std::vector<u32> near;
        for (const CampaignProvinceState& p : provinces) {
            if (p.owner != country_id) continue;
            for (u32 nb : p.neighbors) near.push_back(province(nb).owner);
        }
        std::sort(near.begin(), near.end());
        near.erase(std::unique(near.begin(), near.end()), near.end());
        i64 strongest = 0;
        for (u32 id : near) {
            if (id != 0 && id != country_id && !allied(id, country_id)) strongest = std::max(strongest, country_strength(id));
        }
        const i64 own = country_strength(country_id);
        const bool weak = own * 100 < strongest * 60, strong = own * 100 > strongest * 160;
        if (will >= 70) {
            out.war_relation += 10;
            out.garrison = out.garrison * 2 / 3;
            out.gold_reserve = out.gold_reserve * 2 / 3;
            if (strong) out.max_wars += 1;
            if (!weak) out.careful = false;
        } else if (will <= 30) {
            out.war_relation -= 10;
            out.garrison = std::min(80, out.garrison + 15);
            out.trades += 1;
            out.careful = true;
        }
        if (weak) {
            // Next to a giant one looks for friends first.
            out.alliances = std::min(2, out.alliances + 1);
            out.pacts += 1;
            out.embassies = true;
            if (will < 70) out.careful = true;
        }
        if (will >= 55) {
            out.peace_exhaustion += characters.drive / 2;
            out.war_exhaustion_limit += characters.drive / 4;
        }
        if (const PolGift* g = gift_of(country_id)) {
            out.attack_ratio = out.attack_ratio * g->attack_pct / 100;
            out.war_ratio = out.war_ratio * g->war_pct / 100;
            out.regiments_per_province = out.regiments_per_province * g->army_pct / 100;
            out.max_wars += g->wars;
            out.war_relation += g->relation;
            out.peace_exhaustion += g->exhaustion;
            out.war_exhaustion_limit += g->exhaustion;
            out.careful = false;
            if (g->wars > 0) {
                // He wants the land itself, and now, and signs nothing that would tie his hands.
                out.claims = out.vassals = out.embassies = false;
                out.alliances = out.pacts = 0;
                out.capital_value += 40;
            }
        }
        return out;
    }
    foundation::Rng rng = foundation::Rng::derive(seed, foundation::RngTask::Ai, 0, country_id);
    const std::int32_t boldness = 85 + static_cast<std::int32_t>(rng.bounded(31));
    CampaignAiStyle out = style;
    const std::int32_t ruler = 100 - ruler_boldness(country_id);
    out.attack_ratio = out.attack_ratio * boldness / 100 * ruler / 100;
    out.war_ratio = out.war_ratio * boldness / 100 * ruler / 100;
    return out;
}

// How much the ruler wants: his command, his temper, and what only he knows about himself.
std::int32_t Campaign::Impl::ambition(u32 country_id) const {
    const CampaignPerson* r = politics.enabled ? reigning(country_id) : nullptr;
    if (!r) return 40;
    if (const PolGift* g = gift_of(country_id)) return g->will;
    std::int32_t v = 33 + 5 * (skill(*r, kCommand) - 3);
    for (const PolTrait* t : traits_of(*r)) v += 3 * t->boldness;
    foundation::Rng rng = foundation::Rng::derive(seed, foundation::RngTask::Ai, 0, kAmbitionStream + r->id);
    v += static_cast<std::int32_t>(rng.bounded(36));
    return std::max(0, std::min(100, v));
}

// A new ruler, a new character: history, chance and the person himself have their say. The lot is
// the same for the same seed, so a campaign can be played again as it was.
void Campaign::Impl::choose_character(CampaignCountryState& c) {
    if (!characters.enabled || c.ai_home.empty() || ai_styles.empty()) return;
    const CampaignPerson* r = politics.enabled ? reigning(c.id) : nullptr;
    if (!r) return;
    const PolGovernment* gov = politics.government(c.government);
    const bool elected = gov && gov->term > 0 && c.character_known;
    std::vector<std::int32_t> weights;
    std::int32_t total = 0;
    for (const CampaignAiStyle& s : ai_styles) {
        std::int32_t taste = 0;
        for (std::size_t i = 0; i < s.taste_skills.size(); ++i) taste += s.taste_skills[i] * (skill(*r, static_cast<int>(i)) - 3);
        for (const PolTrait* t : traits_of(*r)) {
            for (const auto& [key, points] : s.taste_traits) taste += key == t->key ? points : 0;
        }
        if (s.taste_interest >= 0 && c.houses[r->house].interest == s.taste_interest) taste += 10;
        std::int32_t w = characters.lot + (s.key == c.ai_home ? characters.home : 0) + taste * characters.ruler / 100;
        if (elected && s.key == c.ai_style) w += characters.settled;
        weights.push_back(std::max(0, w));
        total += weights.back();
    }
    std::string chosen = c.ai_home;
    if (total > 0) {
        foundation::Rng rng = foundation::Rng::derive(seed, foundation::RngTask::Ai, season, kCharacterStream + c.id);
        std::int32_t at = static_cast<std::int32_t>(rng.bounded(static_cast<u32>(total)));
        for (std::size_t i = 0; i < weights.size(); ++i) {
            if (at < weights[i]) {
                chosen = ai_styles[i].key;
                break;
            }
            at -= weights[i];
        }
    }
    if (const PolGift* g = gift_of(c.id); g && !g->style.empty()) chosen = g->style;
    if (c.character_known && chosen != c.ai_style) add_log("character:" + c.key + ":" + chosen);
    c.character_known = true;
    c.ai_style = chosen;
}

// A small state that has gathered enough land becomes a power like the others: it contends for glory with
// all it has earned so far, and its capital counts among the capitals.
void Campaign::Impl::raise_small_states() {
    if (!characters.enabled) return;
    for (CampaignCountryState& c : countries) {
        if (!c.minor || c.eliminated || c.overlord != 0) continue;
        std::int32_t cities = 0;
        for (const CampaignProvinceState& p : provinces) cities += p.owner == c.id && p.controller == c.id ? 1 : 0;
        if (cities < characters.rise_cities) continue;
        c.minor = false;
        add_log("risen:" + c.key);
        change_authority(c.id, 10, "risen");
        if (politics.enabled) refill_ambitions(c);
    }
}

i64 Campaign::Impl::country_strength(u32 country_id) const {
    i64 total = 0;
    for (const CampaignArmyState& a : armies) {
        if (a.country == country_id) total += army_strength(a);
    }
    return total;
}

void Campaign::Impl::award_glory(u32 country_id, std::int32_t points, const std::string& reason, u32 province_id) {
    if (!glory.enabled || points <= 0 || country_id == 0) return;
    CampaignCountryState& c = country(country_id);
    if (c.eliminated || (c.minor && !characters.enabled)) return;
    c.glory += points;
    add_log("glory:" + c.key + ":" + std::to_string(points) + ":" + reason + ":" + province(province_id).key);
}

// --- economy forecast ---

i64 Campaign::Impl::gold_net_milli(u32 country_id) const {
    if (realm.enabled) return realm_budget(country_id).gold();
    const CampaignCountryState& c = country(country_id);
    i64 net = 0;
    int controlled = 0;
    for (const CampaignProvinceState& p : provinces) {
        if (p.owner != c.id || p.controller != c.id) continue;
        ++controlled;
        const i64 base = std::min<i64>(p.population, 20000) + std::max<i64>(p.population - 20000, 0) / 4;
        net += base * c.tax_rate_bp * (100 - p.autonomy) * p.loyalty / 100000000LL;
        if (has_building(p, "market")) net += 3000;
        net -= static_cast<i64>(p.buildings.size()) * 1000;
    }
    net -= (static_cast<i64>(controlled) + 2 * std::max(0, controlled - 8)) * 1000;
    int count = 0;
    for (const CampaignRegimentState& r : regiments) {
        const CampaignArmyState* a = r.men > 0 ? army(r.army) : nullptr;
        const CampaignUnitType* u = a && a->country == c.id ? unit(r.unit_key) : nullptr;
        if (!u) continue;
        net -= u->upkeep_gold_milli * (++count > 4 + 2 * controlled ? 2 : 1);
    }
    for (const CampaignTradeState& t : trades) {
        if (!t.active) continue;
        if (t.buyer == c.id) net -= t.gold_per_season_milli;
        if (t.seller == c.id) net += t.gold_per_season_milli;
    }
    return net;
}

i64 Campaign::Impl::grain_net_milli(u32 country_id) const {
    if (realm.enabled) return realm_budget(country_id).grain();
    i64 net = 0;
    for (const CampaignProvinceState& p : provinces) {
        if (p.owner != country_id || p.controller != country_id) continue;
        net += 2000 + (has_building(p, "farm") ? 4500 : 0) + (p.goods == "grain" ? 3000 : 0);  // farms: yearly average
        net -= p.population / 5;
    }
    for (const CampaignRegimentState& r : regiments) {
        const CampaignArmyState* a = r.men > 0 ? army(r.army) : nullptr;
        const CampaignUnitType* u = a && a->country == country_id ? unit(r.unit_key) : nullptr;
        if (u) net -= u->grain_milli;
    }
    return net;
}

// --- P1: army objectives ---

void Campaign::Impl::plan_styled_orders() {
    for (const CampaignCountryState& c : countries) {
        const CampaignAiStyle* style = c.eliminated ? nullptr : style_of(c.id);
        if (style) plan_country_armies(c.id, tempered(*style, c.id));
    }
}

void Campaign::Impl::plan_country_armies(u32 cid, const CampaignAiStyle& style) {
    foundation::Rng rng = foundation::Rng::derive(seed, foundation::RngTask::Ai, season, cid);
    const std::size_t n = provinces.size();
    const u32 capital = effective_capital(cid);

    // Enemy field strength per province.
    std::vector<i64> enemy(n + 1, 0);
    for (const CampaignArmyState& a : armies) {
        if (army_alive_check(a) && at_war(cid, a.country)) enemy[a.province] += army_strength(a);
    }
    auto enemy_nearby = [&](u32 pid) {
        i64 sum = 0;
        for (u32 nb : province(pid).neighbors) sum += enemy[nb];
        return sum;
    };

    std::vector<AiArmy> units;
    i64 total = 0;
    for (CampaignArmyState& a : armies) {
        if (a.country != cid || !army_alive_check(a)) continue;
        a.has_order = true;
        a.siege = true;
        a.priority = 0;
        a.path.clear();
        AiArmy u;
        u.army = &a;
        u.strength = army_strength(a);
        i64 men = 0, full = 0;
        for (const CampaignRegimentState& r : regiments) {
            const CampaignUnitType* t = r.army == a.id && r.men > 0 ? unit(r.unit_key) : nullptr;
            if (!t) continue;
            men += r.men;
            full += t->men;
            if (r.men * 2 >= t->men) ++u.fit;
        }
        if (!a.supplied) u.fit = 0;
        u.resting = men * 2 < full || (!a.supplied && hostile_land(a, a.province));
        total += u.strength;

        Routes& rt = u.routes;
        rt.cost.assign(n + 1, kUnreachable);
        rt.prev.assign(n + 1, 0);
        rt.cost[a.province] = 0;
        const std::int32_t reach = march_points(a);
        std::set<std::pair<std::int32_t, u32>> open{{0, a.province}};
        while (!open.empty()) {
            const auto [d, cur] = *open.begin();
            open.erase(open.begin());
            if (d > rt.cost[cur] || (cur != a.province && hostile_land(a, cur))) continue;
            for (u32 nb : province(cur).neighbors) {
                if (is_winter() && province(nb).terrain == "mountains") continue;
                if (sea_closed(cid, cur, nb) || border_closed(cid, cur, nb)) continue;
                const std::int32_t step = move_cost(cur, nb);
                if (step > reach || d + step >= rt.cost[nb]) continue;
                rt.cost[nb] = d + step;
                rt.prev[nb] = cur;
                open.insert({d + step, nb});
            }
        }
        units.push_back(std::move(u));
    }

    // This season's part of a march; `stop_before` keeps the army out of the target itself.
    auto march = [&](AiArmy& u, u32 to, bool stop_before) {
        std::int32_t budget = march_points(*u.army);
        u32 cur = u.army->province;
        u.army->path.clear();
        for (u32 next : path_to(u.routes, cur, to)) {
            const std::int32_t cost = move_cost(cur, next);
            if (cost > budget || (stop_before && next == to)) break;
            budget -= cost;
            cur = next;
            u.army->path.push_back(next);
        }
    };

    // Home guard: the armies closest to the capital.
    if (style.garrison > 0 && capital != 0) {
        std::vector<AiArmy*> near;
        for (AiArmy& u : units) near.push_back(&u);
        std::sort(near.begin(), near.end(), [&](const AiArmy* x, const AiArmy* y) {
            if (x->routes.cost[capital] != y->routes.cost[capital]) return x->routes.cost[capital] < y->routes.cost[capital];
            return x->army->id < y->army->id;
        });
        i64 kept = 0;
        for (AiArmy* u : near) {
            if (kept * 100 >= total * style.garrison) break;
            u->reserve = true;
            kept += u->strength;
        }
    }

    // Objectives: own land under attack or occupied first, then enemy cities by value.
    std::vector<AiTarget> targets;
    for (const CampaignProvinceState& p : provinces) {
        const bool is_capital = p.id == country(p.owner).original_capital;
        AiTarget t;
        t.province = p.id;
        t.defence = enemy[p.id] + enemy_nearby(p.id) / 3;
        t.regiments = p.max_resilience > 6 ? 9 : p.max_resilience > 4 ? 6 : p.max_resilience > 2 ? 4 : 2;
        if (p.owner == cid) {
            if (p.controller != cid) {
                if (!at_war(cid, p.controller)) continue;
                t.value = is_capital ? 70 : 32;
            } else if (enemy[p.id] > 0) {
                t.value = is_capital ? 80 : 36;
                t.regiments = 0;
            } else {
                continue;
            }
            t.own = true;
        } else {
            if (p.controller == cid || !at_war(cid, p.owner) || allied(cid, p.controller)) continue;
            t.value = 14 + p.population / 4000 + (p.goods.empty() ? 0 : 3);
            if (is_capital) t.value += style.capital_value;
            if (has_active_claim(cid, p.id)) t.value += 8;
            if (enemy[p.id] == 0 && p.max_resilience <= 2) t.value += style.weak_value;
            if (style.wits && !allied(cid, p.owner)) {
                // Finish the war that is nearly won, and keep the ring round a city that is about to fall.
                t.value += std::min(12, peace_limit(p.owner, cid) / 4);
                if (p.resilience < p.max_resilience) t.value += 6;
            }
            if (diplomacy.joint_sieges && !country(cid).is_player) {
                // A friend is already under the walls.
                for (const CampaignArmyState& a : armies) {
                    if (a.country == cid || a.province != p.id || !army_alive_check(a) || !fight_together(cid, a.country) || !at_war(a.country, p.controller)) continue;
                    t.value += 10;
                    t.regiments = std::max(2, t.regiments - 2);
                    break;
                }
            }
        }
        t.value = t.value * (75 + static_cast<i64>(rng.bounded(51)));  // ±25%: campaigns differ by seed
        if (t.value > 0) targets.push_back(t);
    }

    for (;;) {
        const AiTarget* best = nullptr;
        i64 best_score = 0;
        std::vector<AiArmy*> best_group;
        for (const AiTarget& t : targets) {
            if (t.province == 0) continue;
            std::vector<AiArmy*> cand;
            for (AiArmy& u : units) {
                if (u.assigned || u.resting || (u.reserve && !t.own)) continue;
                if (u.routes.cost[t.province] > 3 * kSeasonMove) continue;
                cand.push_back(&u);
            }
            std::sort(cand.begin(), cand.end(), [&](const AiArmy* x, const AiArmy* y) {
                const std::int32_t cx = x->routes.cost[t.province], cy = y->routes.cost[t.province];
                if (cx != cy) return cx < cy;
                return x->army->id < y->army->id;
            });
            const i64 ratio = t.own ? std::min(style.attack_ratio, 100) : style.attack_ratio;
            std::vector<AiArmy*> group;
            i64 strength = 0;
            int fit = 0;
            std::int32_t far = 0;
            bool enough = false;
            for (AiArmy* u : cand) {
                group.push_back(u);
                strength += u->strength;
                fit += u->fit;
                far = std::max(far, u->routes.cost[t.province]);
                enough = strength * 100 >= ratio * t.defence && fit >= t.regiments;
                if (enough) break;
            }
            // Two regiments can still starve out a walled city, only slower.
            const bool slow = !enough && strength * 100 >= ratio * t.defence && fit >= std::min(2, t.regiments);
            if (group.empty() || (!enough && !slow)) continue;
            i64 score = t.value * 100 / (3 + far);
            if (slow) score = score * 2 / 3;
            const CampaignProvinceState& p = province(t.province);
            if (group.front()->routes.cost[t.province] == 0 && p.resilience < p.max_resilience) score = score * 3 / 2;
            if (score > best_score) {
                best_score = score;
                best = &t;
                best_group = std::move(group);
            }
        }
        if (!best) break;
        // Enter together: only when what arrives this season is strong enough, otherwise gather next door.
        i64 now = 0;
        int fit = 0;
        for (const AiArmy* u : best_group) {
            if (u->routes.cost[best->province] > march_points(*u->army)) continue;
            now += u->strength;
            fit += u->fit;
        }
        const i64 ratio = best->own ? std::min(style.attack_ratio, 100) : style.attack_ratio;
        const bool go = now * 100 >= ratio * best->defence && fit >= std::min(2, best->regiments);
        for (AiArmy* u : best_group) {
            u->assigned = true;
            march(*u, best->province, !(go && u->routes.cost[best->province] <= march_points(*u->army)));
        }
        const u32 taken = best->province;
        for (AiTarget& t : targets) {
            if (t.province == taken) t.province = 0;
        }
    }

    // Everyone else covers the most threatened border, or rests at the nearest safe own city.
    u32 post = capital;
    i64 danger = 0;
    for (const CampaignProvinceState& p : provinces) {
        if (p.owner != cid || p.controller != cid || enemy[p.id] > 0) continue;
        const i64 near = enemy_nearby(p.id) * (p.id == capital ? 2 : 1);
        if (near > danger) {
            danger = near;
            post = p.id;
        }
    }
    for (AiArmy& u : units) {
        if (u.assigned) continue;
        u32 to = post;
        if (u.resting) {
            std::int32_t best_cost = kUnreachable;
            for (const CampaignProvinceState& p : provinces) {
                if (p.owner != cid || p.controller != cid || enemy[p.id] > 0) continue;
                if (u.routes.cost[p.id] < best_cost) {
                    best_cost = u.routes.cost[p.id];
                    to = p.id;
                }
            }
        }
        if (to != 0) march(u, to, false);
    }
}

// --- P2: peace ---

PeaceMood Campaign::Impl::peace_mood(u32 loser, u32 winner) const {
    const CampaignWarState* w = find_war(loser, winner);
    PeaceMood m;
    m.weariness = 2 * country(loser).war_exhaustion;
    m.defeats = w == nullptr ? 0 : (w->a == loser ? -w->score : w->score);
    if (diplomacy.held_city > 0) {
        for (const CampaignProvinceState& p : provinces) {
            if (p.owner == loser && holds(winner, p)) m.cities += diplomacy.held_city;
        }
    }
    const i64 own = country_strength(loser), other = country_strength(winner);
    if (own >= other) m.strength = -10;
    else if (own * 2 < other) m.strength = diplomacy.broken_army;
    if (const PolGift* g = gift_of(winner)) m.dread = g->dread;
    return m;
}

std::int32_t Campaign::Impl::peace_limit(u32 loser, u32 winner) const { return peace_mood(loser, winner).sum(); }

// The war cannot be won any more: behind in it and in soldiers.
bool Campaign::Impl::losing_war(u32 loser, u32 winner) const {
    const CampaignWarState* w = find_war(loser, winner);
    if (!w) return false;
    const std::int32_t ahead = w->a == loser ? w->score : -w->score;
    return ahead <= -10 && country_strength(loser) * 10 < country_strength(winner) * 7;
}

// Occupied cities the winner can demand within the loser's limit: the capital first, then by size.
std::vector<u32> Campaign::Impl::peace_demands(u32 winner, u32 loser) const {
    std::vector<const CampaignProvinceState*> held;
    int owned = 0;
    for (const CampaignProvinceState& p : provinces) {
        if (p.owner != loser) continue;
        ++owned;
        if (holds(winner, p)) held.push_back(&p);
    }
    const u32 capital = country(loser).original_capital;
    std::sort(held.begin(), held.end(), [&](const CampaignProvinceState* x, const CampaignProvinceState* y) {
        if ((x->id == capital) != (y->id == capital)) return x->id == capital;
        if (x->population != y->population) return x->population > y->population;
        return x->id < y->id;
    });
    const bool total_defeat = owned > 0 && static_cast<int>(held.size()) == owned;
    std::int32_t limit = total_defeat ? 100 : peace_limit(loser, winner);
    // Whoever sits in a city for years keeps it, whatever the tally of battles says.
    if (characters.enabled && characters.drive > 0 && loser != player_country && !held.empty() && winner != player_country) {
        const CampaignWarState* w = find_war(loser, winner);
        const PolGift* gift = gift_of(winner);
        if (gift && gift->wars > 0) limit = std::max(limit, 60);
        else if (w && season - w->started_season >= 4) limit = std::max(limit, city_price(winner, held.back()->id));
    }
    std::vector<u32> out;
    std::int32_t cost = 0;
    for (const CampaignProvinceState* p : held) {
        const std::int32_t price = city_price(winner, p->id);
        if (cost + price > limit) continue;
        cost += price;
        out.push_back(p->id);
    }
    return out;
}

void Campaign::Impl::conclude_peace(u32 winner, u32 loser, const std::vector<u32>& ceded) {
    for (u32 pid : ceded) {
        cede_province(pid, winner);
        add_log("treaty:" + country(winner).key + ":" + country(loser).key + ":" + province(pid).key);
    }
    if (ceded.empty()) add_log("treaty_white:" + country(winner).key + ":" + country(loser).key);
    end_war(winner, loser);
}

void Campaign::Impl::run_ai_peace() {
    std::vector<std::pair<u32, u32>> active;
    for (const CampaignWarState& w : wars) {
        if (w.active) active.emplace_back(w.a, w.b);
    }
    for (const auto& [a, b] : active) {
        CampaignWarState& w = *find_war(a, b);
        if (!w.active || lord_decides(a, b)) continue;
        const CampaignAiStyle* sa = style_of(a);
        const CampaignAiStyle* sb = style_of(b);
        if (!sa && !sb) continue;
        // The members of a coalition forget their quarrels for a while.
        if (sa && sb && country(a).coalition != 0 && country(a).coalition == country(b).coalition) {
            conclude_peace(a, b, {});
            continue;
        }
        const u32 duration = season - w.started_season;
        auto tired = [&](u32 id, const CampaignAiStyle* s) { return s && country(id).war_exhaustion >= s->peace_exhaustion; };
        u32 winner = w.score >= 0 ? a : b;
        if (characters.enabled && characters.drive > 0) {
            // Cities in hand weigh more than a lost skirmish.
            std::int32_t of_a = 0, of_b = 0;
            for (const CampaignProvinceState& p : provinces) {
                of_a += p.owner == b && holds(a, p);
                of_b += p.owner == a && holds(b, p);
            }
            if (of_a != of_b && std::abs(w.score) < 30) winner = of_a > of_b ? a : b;
        }
        const u32 loser = winner == a ? b : a;
        const CampaignAiStyle* ws = winner == a ? sa : sb;
        std::vector<u32> demands = ws && (w.score != 0 || characters.drive > 0) ? peace_demands(winner, loser) : std::vector<u32>{};
        const bool has_capital = std::find(demands.begin(), demands.end(), country(loser).original_capital) != demands.end();
        const bool lost = diplomacy.enabled && (loser == a ? sa : sb) && (loser == a ? sa : sb)->wits && losing_war(loser, winner);
        const PolGift* genius = gift_of(winner);
        const std::int32_t drive = characters.enabled ? characters.drive : 0;
        // A conqueror is not bought off with a border town: he wants all of it, or as much as eight seasons bring.
        const bool greedy = genius && genius->wars > 0;
        const bool all = static_cast<std::int32_t>(demands.size()) == count_cities(loser);
        // The capital is his and the army is broken: the whole realm bows to the new master.
        // The player is never handed over like that and may go on fighting.
        const bool bows = genius && genius->empire > 0 && loser != player_country && has_capital &&
                          country_strength(loser) * 100 <= country_strength(winner) * genius->empire;
        if (bows) {
            bool more = false;
            for (const CampaignProvinceState& p : provinces) {
                if (p.owner != loser || (p.controller != loser && p.controller != winner)) continue;
                if (std::find(demands.begin(), demands.end(), p.id) != demands.end()) continue;
                demands.push_back(p.id);
                more = true;
            }
            if (more) add_log("bows:" + country(loser).key + ":" + country(winner).key);
        }
        const bool settle = bows || (!demands.empty() && (greedy ? all || demands.size() >= 6 || duration >= 8 || (duration >= 4 && tired(winner, ws)) : has_capital || demands.size() >= (drive > 0 ? 3U : 2U) || duration >= static_cast<u32>(6 + drive) || tired(winner, ws)));
        // One vassal is worth more than a pile of burnt cities to some rulers.
        if (ws && ws->vassals && !(genius && genius->wars > 0) && w.score != 0 && duration >= 2 && can_subjugate(winner, loser)) {
            make_vassal(winner, loser);
            continue;
        }
        if (sa && sb) {
            // Whoever sees that the war is lost offers gold early; a victor with another war to fight takes it.
            const bool pays = diplomacy.enabled && !(greedy && duration < 10) && demands.empty() && w.score != 0 &&
                              ((duration >= 4 && tired(winner, ws)) || (lost && duration >= 2 && (tired(winner, ws) || enemies_of(winner).size() >= 2 || duration >= 6))) &&
                              peace_limit(loser, winner) >= diplomacy.peace_gold_cost && peace_gold(loser) > 0;
            if (settle) conclude_peace(winner, loser, demands);
            else if (pays) {
                const i64 gold = peace_gold(loser);
                (void)ledger.post(strategy::Currency::Gold, country(loser).gold_account, country(winner).gold_account, gold, "contribution", season);
                add_log("peace_gold:" + country(winner).key + ":" + country(loser).key + ":" + std::to_string(gold / 1000));
                end_war(winner, loser);
            } else if (duration >= 4 && (demands.empty() || drive == 0) && tired(a, sa) && tired(b, sb)) conclude_peace(winner, loser, {});
            continue;
        }
        // A war with the player: the demand is announced and enforced only if it still stands
        // after the player had a full season to retake the city.
        const u32 ai = sa ? a : b;
        if (settle && loser == player_country) {
            if (w.demand_season != 0 && season >= w.demand_season + 2) {
                conclude_peace(winner, loser, demands);
            } else if (w.demand_season == 0) {
                w.demand_season = season;
                add_log("peace_demand:" + country(ai).key + ":" + province(demands.front()).key);
            }
            continue;
        }
        w.demand_season = 0;
        // Same condition as exec_propose_peace: the offer would really be accepted.
        const std::int32_t ahead = w.a == ai ? w.score : -w.score;
        const bool accepts = ahead < 20 || country(ai).war_exhaustion >= 5;
        const bool asks = tired(ai, sa ? sa : sb) || (lost && ai == loser);
        if (duration >= (lost ? 2 : 3) && duration % 2 == 1 && accepts && asks) add_log("peace_sought:" + country(ai).key);
    }
}

// --- P2: war, trade, alliances ---

void Campaign::Impl::run_ai_war(u32 cid, const CampaignAiStyle& style, u32 roll) {
    const CampaignCountryState& c = country(cid);
    std::vector<u32> foes = enemies_of(cid);
    if (diplomacy.distant_calm) {
        // A war on paper with somebody's faraway ally ties no hands.
        foes.erase(std::remove_if(foes.begin(), foes.end(), [&](u32 e) { const CampaignWarState* w = find_war(cid, e); return w && !real_war(*w); }), foes.end());
    }
    if (c.overlord != 0 || regency(cid) || (c.minor && (!characters.enabled || ambition(cid) < characters.minor_ambition))) return;
    if (foes.size() < 2 && c.war_exhaustion <= 5 && !c.crisis && ai_coalition_war(cid)) return;
    const bool busy = static_cast<int>(foes.size()) >= style.max_wars;  // still has a hand free for a small state
    if (static_cast<int>(foes.size()) > style.max_wars || (style.careful && feared_too_much(cid)) || c.war_exhaustion > style.war_exhaustion_limit) return;
    if (c.crisis || season < 3 || season + 3 > seasons_total) return;

    i64 own = country_strength(cid);
    const PolGift* gift = gift_of(cid);
    if (!foes.empty() && !(gift && gift->wars > 0)) own = own * 6 / 10;
    u32 target = 0;
    i64 best = std::numeric_limits<i64>::min();
    for (const CampaignCountryState& e : countries) {
        if (e.id == cid || e.eliminated || at_war(cid, e.id) || truce_active(cid, e.id) || allied(cid, e.id) || pact_active(cid, e.id)) continue;
        if (busy && !e.minor) continue;
        if (c.coalition != 0 && c.coalition == e.coalition) continue;
        const std::int32_t rel = relation_value(cid, e.id);
        if (rel > style.war_relation + (e.minor && !c.minor ? 40 : 0)) continue;  // a small neighbour is a temptation
        const std::size_t its_wars = enemies_of(e.id).size();
        if (e.id == player_country && its_wars >= 2) continue;  // no pile-on against the player
        bool border = false;
        const bool ruled_sea = naval.enabled && sea_power(e.id) > 0 && sea_power(e.id) * 100 >= sea_power(cid) * naval.landing_ratio;
        for (const CampaignProvinceState& p : provinces) {
            if (p.owner != e.id) continue;
            for (u32 nb : p.neighbors) {
                if (ruled_sea && sea_lane(nb, p.id)) continue;  // no landing in the face of a stronger fleet
                border = border || (province(nb).owner == cid && province(nb).controller == cid);
            }
        }
        if (!border) continue;
        i64 against = country_strength(e.id);
        if (its_wars > 0) against = against * (100 - style.opportunism) / 100;
        for (u32 ally : defenders_of(e.id, cid)) {
            if (!at_war(cid, ally) && !truce_active(ally, cid)) against += country_strength(ally) / (e.overlord == ally ? 1 : 2);
        }
        const i64 ratio = std::min<i64>(400, own * 100 / std::max<i64>(against, 1));
        if (ratio < static_cast<i64>(style.war_ratio) * (e.id == player_country ? realm.difficulty.caution : 100) / 100) continue;
        const i64 score = ratio - rel + static_cast<i64>((roll + e.id * 337) % 150);
        if (score > best) {
            best = score;
            target = e.id;
        }
    }
    if (target == 0) return;
    if (style.claims) {
        // Prepare a just cause first: the claim becomes active two seasons later.
        u32 wanted = 0;
        for (const CampaignClaimState& cl : claims) {
            if (cl.country != cid || season >= cl.until_season || province(cl.province).owner != target) continue;
            if (season < cl.active_from_season) return;  // wait for it
            wanted = cl.province;
        }
        if (wanted == 0) {
            i64 value = -1;
            for (const CampaignProvinceState& p : provinces) {
                if (p.owner != target) continue;
                bool border = false;
                for (u32 nb : p.neighbors) border = border || (province(nb).owner == cid && province(nb).controller == cid);
                const i64 v = p.population + (p.id == country(target).original_capital ? 100000 : 0);
                if (border && v > value) {
                    value = v;
                    wanted = p.id;
                }
            }
            if (wanted != 0 && exec_set_claim(cid, wanted).ok()) return;
            if (country(cid).influence < 8 && season + 6 < seasons_total) return;  // save influence for the claim
        }
    }
    (void)exec_declare_war(cid, target);
}

void Campaign::Impl::run_ai_diplomacy(u32 cid, const CampaignAiStyle& style) {
    std::vector<u32> friends;
    for (const CampaignCountryState& e : countries) {
        if (e.id != cid && !e.eliminated && !at_war(cid, e.id)) friends.push_back(e.id);
    }
    std::sort(friends.begin(), friends.end(), [&](u32 x, u32 y) {
        const std::int32_t rx = relation_value(cid, x), ry = relation_value(cid, y);
        if (rx != ry) return rx > ry;
        return x < y;
    });
    int active_trades = 0;
    for (const CampaignTradeState& t : trades) active_trades += t.active && (t.buyer == cid || t.seller == cid) ? 1 : 0;
    if (active_trades < style.trades && ledger.balance(country(cid).gold_account) >= (style.gold_reserve + 6) * 1000LL) {
        for (u32 e : friends) {
            if (exec_propose_trade(cid, e, 2).ok()) break;
        }
    }
    // Alliances bind both sides, so the player is never signed up automatically.
    if (static_cast<int>(allies_of(cid).size()) < style.alliances) {
        for (u32 e : friends) {
            const CampaignAiStyle* other = style_of(e);
            if (!other || static_cast<int>(allies_of(e).size()) >= other->alliances) continue;
            if (exec_propose_alliance(cid, e).ok()) break;
        }
    }
    // Influence that would be lost at the ceiling: a claim for the next war, else a friend at the border.
    if (style.wits && country(cid).influence >= 36 && country(cid).overlord == 0) {
        bool claimed = false;
        for (const CampaignClaimState& cl : claims) claimed = claimed || (cl.country == cid && season < cl.until_season);
        if (!claimed && !(country(cid).minor && ambition(cid) < 40)) {
            u32 wanted = 0;
            i64 value = std::numeric_limits<i64>::min();
            for (const CampaignProvinceState& p : provinces) {
                const u32 whose = p.owner;
                if (whose == 0 || whose == cid || allied(cid, whose) || pact_active(cid, whose)) continue;
                bool border = false;
                for (u32 nb : p.neighbors) border = border || (province(nb).owner == cid && province(nb).controller == cid);
                const i64 v = p.population / 1000 - relation_value(cid, whose) - country_strength(whose) * 40 / std::max<i64>(1, country_strength(cid));
                if (border && v > value) {
                    value = v;
                    wanted = p.id;
                }
            }
            claimed = wanted != 0 && exec_set_claim(cid, wanted).ok();
        }
        if (country(cid).influence >= 40) {
            for (u32 e : friends) {
                const std::int32_t rel = relation_value(cid, e);
                if (rel > -30 && rel < 60 && exec_embassy(cid, e).ok()) break;
            }
        }
    }
    // Embassies serve a purpose: a missing ally or trade partner. Keep influence for an alliance and a claim.
    const bool lonely = static_cast<int>(allies_of(cid).size()) < style.alliances || active_trades < style.trades;
    if (style.embassies && lonely && country(cid).influence >= (style.claims ? 18 : 10)) {
        for (u32 e : friends) {
            const std::int32_t rel = relation_value(cid, e);
            if (rel < -20 || rel >= 45) continue;
            if (exec_embassy(cid, e).ok()) break;
        }
    }
}

// --- armies in the custom of the people ---

std::array<int, kArmCount> Campaign::Impl::arms_under_flag(u32 cid) const {
    std::array<int, kArmCount> have{};
    auto count = [&](const std::string& key) {
        const CampaignUnitType* u = unit(key);
        const int arm = u ? arm_of(*u) : -1;
        if (arm >= 0) ++have[static_cast<std::size_t>(arm)];
    };
    for (const CampaignProvinceState& p : provinces) {
        if (p.owner == cid && !p.recruit_unit.empty()) count(p.recruit_unit);
    }
    for (const CampaignRegimentState& r : regiments) {
        const CampaignArmyState* a = r.men > 0 ? army(r.army) : nullptr;
        if (a && a->country == cid) count(r.unit_key);
    }
    return have;
}

// The arm that is furthest behind its share; `tried` = bits of those that cannot be raised now.
int Campaign::Impl::scarce_arm(u32 cid, const std::array<int, kArmCount>& have, unsigned tried) const {
    const RealmMuster* m = muster_of(cid);
    int all = 1, best = -1;
    for (int n : have) all += n;
    std::int32_t most = std::numeric_limits<std::int32_t>::min();
    for (int arm = 0; m && arm < kArmCount; ++arm) {
        const std::size_t i = static_cast<std::size_t>(arm);
        const std::int32_t lack = m->mix[i] * all - 100 * have[i];
        if ((tried >> arm & 1U) != 0 || m->mix[i] == 0 || lack <= most) continue;
        most = lack;
        best = arm;
    }
    return best;
}

std::vector<const CampaignUnitType*> Campaign::Impl::own_troops(u32 cid, int arm) const {
    const CampaignCountryState& c = country(cid);
    std::vector<const CampaignUnitType*> out;
    for (const CampaignUnitType& u : unit_types) {
        if (u.mercenary || arm_of(u) != arm || !u.needs || !u.raised_by(c.key, c.culture) || !national_unit(cid, u.key).empty()) continue;
        out.push_back(&u);
    }
    std::stable_sort(out.begin(), out.end(), [](const CampaignUnitType* x, const CampaignUnitType* y) { return x->cost_gold_milli > y->cost_gold_milli; });
    return out;
}

std::string Campaign::Impl::field_unit(u32 cid, std::size_t index) const {
    std::array<int, kArmCount> have{};
    std::string key;
    for (std::size_t i = 0; i <= index; ++i) {
        const int arm = scarce_arm(cid, have, 0);
        if (arm < 0) return "";
        ++have[static_cast<std::size_t>(arm)];
        const std::vector<const CampaignUnitType*> list = own_troops(cid, arm);
        key = list.empty() ? "" : list[(i + 1) % list.size()]->key;
    }
    return key;
}

// --- P2: construction and recruitment ---

void Campaign::Impl::run_ai_economy(u32 cid, const CampaignAiStyle& style) {
    CampaignCountryState& c = country(cid);
    run_ai_disband(cid);
    if (c.crisis) return;
    const i64 reserve = static_cast<i64>(style.gold_reserve) * 1000;
    auto gold = [&]() { return ledger.balance(c.gold_account); };
    const i64 grain_net = grain_net_milli(cid);

    // Recruit up to the size the style wants, as long as treasury and granary can feed the army.
    int owned = 0, count = 0;
    std::vector<u32> cities;
    for (const CampaignProvinceState& p : provinces) {
        if (p.owner != cid) continue;
        ++owned;
        if (!p.recruit_unit.empty()) ++count;
        else if (p.controller == cid && !p.besieged) cities.push_back(p.id);
    }
    for (const CampaignRegimentState& r : regiments) {
        const CampaignArmyState* a = r.men > 0 ? army(r.army) : nullptr;
        if (a && a->country == cid) ++count;
    }
    const bool fighting = !enemies_of(cid).empty();
    // Idle gold becomes soldiers: the richer the treasury, the larger the army.
    const i64 idle_from = style.wits ? 70 : 150, idle_step = style.wits ? 25 : 40;
    const int rich = realm.hoard_from > 0 ? static_cast<int>(std::min<i64>(3 * owned, std::max<i64>(0, gold() / 1000 - idle_from) / idle_step)) : 0;
    const int wanted = owned * style.regiments_per_province / 100 + (fighting ? 2 : 0) + rich;
    const int orders_max = 2 + rich / 4;
    std::stable_sort(cities.begin(), cities.end(), [&](u32 x, u32 y) {
        return building_level(province(x), "barracks") > building_level(province(y), "barracks");  // the best troops first
    });
    const i64 income = gold_net_milli(cid);
    i64 upkeep = 0, rations = 0;
    int ordered = 0;
    // A rich state raises its best troops, one regiment a season.
    if (count < wanted && gold() >= 150000 + reserve) {
        std::vector<const CampaignUnitType*> best;
        for (const CampaignUnitType& u : unit_types) {
            if (!u.needs || u.mercenary || u.siege != 0 || u.cost_gold_milli < 50000) continue;
            if (!realm.musters.empty() && (!u.raised_by(c.key, c.culture) || arm_skill(cid, arm_of(u)) < 3)) continue;
            best.push_back(&u);
        }
        for (std::size_t i = 0; i < best.size() && ordered == 0; ++i) {
            const CampaignUnitType& u = *best[(i + season + cid) % best.size()];
            if (income < u.upkeep_gold_milli || (grain_price_milli == 0 && grain_net < u.grain_milli)) continue;
            for (u32 pid : cities) {
                if (!exec_order_recruit(cid, pid, u.key).ok()) continue;
                upkeep += u.upkeep_gold_milli;
                rations += u.grain_milli;
                ++count;
                ++ordered;
                break;
            }
        }
    }
    // Those who mean to take walls keep a siege train.
    if (style.siege_train > 0 && ordered < orders_max) {
        int train = 0;
        auto counts = [&](const std::string& key) {
            const CampaignUnitType* u = unit(key);
            return u && u->siege > 0;
        };
        for (const CampaignProvinceState& p : provinces) train += p.owner == cid && counts(p.recruit_unit);
        for (const CampaignRegimentState& r : regiments) {
            const CampaignArmyState* a = r.men > 0 ? army(r.army) : nullptr;
            train += a && a->country == cid && counts(r.unit_key);
        }
        for (std::size_t i = 0; i < unit_types.size() && train < style.siege_train; ++i) {
            const CampaignUnitType& u = unit_types[(i + season + cid) % unit_types.size()];
            if (!u.needs || u.mercenary || u.siege == 0 || gold() - u.cost_gold_milli < reserve) continue;
            if (income < u.upkeep_gold_milli || (grain_price_milli == 0 && grain_net < u.grain_milli)) continue;
            bool raised = false;
            for (std::size_t k = 0; k < cities.size() && !raised; ++k) raised = exec_order_recruit(cid, cities[k], u.key).ok();
            if (!raised) continue;
            upkeep += u.upkeep_gold_milli;
            rations += u.grain_milli;
            ++count;
            ++ordered;
            break;
        }
    }
    // Can the treasury and the granary bear one more regiment of this kind?
    const auto affordable = [&](const CampaignUnitType& u, i64 price) {
        if (gold() - price < reserve) return false;
        const i64 grain_left = grain_net - rations - u.grain_milli;
        const i64 bought = grain_price_milli > 0 && grain_left < 0 ? -grain_left * grain_price_milli / 1000 : 0;
        const i64 balance = income - upkeep - u.upkeep_gold_milli - bought;
        return gold() - price + 6 * std::min<i64>(balance, 0) >= reserve && (grain_price_milli > 0 || ledger.balance(c.grain_account) + 8 * grain_left >= 0);
    };
    // Peoples with a custom of war raise the arm that is behind its share, good and plain troops by turns.
    const bool custom = muster_of(cid) != nullptr;
    unsigned tried = 0;
    while (custom && count < wanted && ordered < orders_max) {
        const int arm = scarce_arm(cid, arms_under_flag(cid), tried);
        if (arm < 0) break;
        const std::vector<const CampaignUnitType*> list = own_troops(cid, arm);
        bool raised = false;
        for (std::size_t i = 0; i < list.size() && !raised; ++i) {
            // The three best kinds by turns; the others when these are beyond the means.
            const std::size_t top = std::min<std::size_t>(3, list.size());
            const CampaignUnitType& u = *list[i < top ? (i + static_cast<std::size_t>(count)) % top : i];
            for (u32 pid : cities) {
                if (!province(pid).recruit_unit.empty() || !affordable(u, recruit_cost(cid, province(pid), u)) || !exec_order_recruit(cid, pid, u.key).ok()) continue;
                upkeep += u.upkeep_gold_milli;
                rations += u.grain_milli;
                ++count;
                ++ordered;
                raised = true;
                break;
            }
        }
        if (!raised) tried |= 1U << arm;
    }
    for (u32 pid : cities) {
        if (custom || count >= wanted || ordered >= orders_max) break;
        if (!province(pid).recruit_unit.empty()) continue;
        for (std::size_t i = 0; i < style.units.size(); ++i) {
            // Rotate the list so that armies are mixed.
            const std::string& common = style.units[(i + static_cast<std::size_t>(count)) % style.units.size()];
            const std::string own = national_unit(cid, common);
            const std::string& key = own.empty() ? common : own;
            const CampaignUnitType* u = unit(key);
            if (!u || gold() - u->cost_gold_milli < reserve) continue;
            // Missing grain is bought when the scenario has a market, otherwise the granary must last.
            const i64 grain_left = grain_net - rations - u->grain_milli;
            const i64 bought = grain_price_milli > 0 && grain_left < 0 ? -grain_left * grain_price_milli / 1000 : 0;
            const i64 balance = income - upkeep - u->upkeep_gold_milli - bought;
            if (gold() - u->cost_gold_milli + 6 * std::min<i64>(balance, 0) < reserve) continue;
            if (grain_price_milli == 0 && ledger.balance(c.grain_account) + 8 * grain_left < 0) continue;
            if (!exec_order_recruit(cid, pid, key).ok()) continue;
            upkeep += u->upkeep_gold_milli;
            rations += u->grain_milli;
            ++count;
            ++ordered;
            break;
        }
    }

    // At war a full treasury hires whoever is on offer, one band a season.
    if (fighting && ordered < orders_max && income - upkeep > 0) {
        bool hired = false;
        for (std::size_t i = 0; i < unit_types.size() && !hired; ++i) {
            const CampaignUnitType& u = unit_types[(i + season + cid) % unit_types.size()];
            if (!u.mercenary || gold() - u.cost_gold_milli < reserve + 120000) continue;
            if (custom && arm_of(u) != scarce_arm(cid, arms_under_flag(cid), 0)) continue;  // strangers only fill the gaps
            for (u32 pid : cities) {
                hired = exec_order_recruit(cid, pid, u.key).ok();
                if (hired) break;
            }
        }
    }

    if (realm.enabled) {
        run_ai_realm_building(cid, style);
        return;
    }
    std::vector<std::string> plan = style.build;
    if (grain_net < 2000) plan.insert(plan.begin(), "farm");
    for (const std::string& building : plan) {
        // Walls go to the capital first, everything else to the biggest city that lacks it.
        std::vector<const CampaignProvinceState*> sites;
        for (const CampaignProvinceState& p : provinces) {
            if (p.owner == cid && p.controller == cid && !p.besieged && !has_building(p, building.c_str())) sites.push_back(&p);
        }
        const u32 capital = effective_capital(cid);
        std::sort(sites.begin(), sites.end(), [&](const CampaignProvinceState* x, const CampaignProvinceState* y) {
            if (building == "walls" && (x->id == capital) != (y->id == capital)) return x->id == capital;
            if (x->population != y->population) return x->population > y->population;
            return x->id < y->id;
        });
        for (const CampaignProvinceState* p : sites) {
            const i64 before = gold();
            if (before < reserve + 24000) return;
            const u32 pid = p->id;
            if (before - building_cost_milli(building) < reserve) break;
            if (exec_order_build(cid, pid, building).ok()) return;
        }
    }
}

void Campaign::Impl::run_ai_policy() {
    if (ai_styles.empty()) return;
    run_ai_peace();
    for (std::size_t i = 0; i < countries.size(); ++i) {
        const u32 cid = static_cast<u32>(i + 1);
        const CampaignAiStyle* own = countries[i].eliminated ? nullptr : style_of(cid);
        if (!own) continue;
        const CampaignAiStyle now = characters.enabled ? tempered(*own, cid) : *own;
        const CampaignAiStyle* style = &now;
        // A different stream from the one P1 used for this country and season.
        foundation::Rng rng = foundation::Rng::derive(seed, foundation::RngTask::Ai, season, 1000 + cid);
        if (politics.enabled) run_ai_politics(cid, *style);
        run_ai_vassal(cid);
        const std::uint32_t roll = rng.bounded(1000);
        run_ai_war(cid, characters.enabled ? now : tempered(now, cid), roll);
        // A genius of war opens a second front in the same breath.
        if (const PolGift* g = gift_of(cid); g && g->wars > 0) run_ai_war(cid, now, roll + 500);
        run_ai_diplomacy(cid, *style);
        run_ai_treaties(cid, *style);
        run_ai_intrigue(cid, *style);
        if (realm.enabled) run_ai_realm(cid, *style);
        run_ai_fleet(cid, *style);
        run_ai_economy(cid, *style);
    }
    sync_vassal_wars();
}

}  // namespace sim::imperium
