// Campaign season control, planning commands and P2/P3 (diplomacy/events and march).
// Rules of P4-P9 live in campaign_phases.cpp, battle assembly in campaign_battle.cpp.

#include <algorithm>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "campaign/campaign_internal.hpp"
#include "foundation/rng.hpp"
#include "foundation/stable_hash.hpp"
#include "strategy/world.hpp"

namespace sim::imperium {

using foundation::Error;
using foundation::ErrorCode;
using foundation::Result;
using foundation::Status;

const char* to_string(SeasonStage stage) {
    switch (stage) {
        case SeasonStage::Planning: return "planning";
        case SeasonStage::Diplomacy: return "diplomacy";
        case SeasonStage::March: return "march";
        case SeasonStage::Siege: return "siege";
        case SeasonStage::Budget: return "budget";
        case SeasonStage::Supply: return "supply";
        case SeasonStage::Recovery: return "recovery";
        case SeasonStage::Politics: return "politics";
        case SeasonStage::Summary: return "summary";
    }
    return "?";
}

namespace {

Error make_err(ErrorCode code, const std::string& field, const std::string& key, const std::string& detail = {}) {
    return foundation::make_error(code, field, key, detail);
}

class PendingPolicy : public strategy::IEncounterPolicy {
public:
    strategy::EncounterOutcome resolve(const strategy::EncounterRequest&) override {
        return strategy::EncounterOutcome{strategy::EncounterResult::Pending};
    }
};

}  // namespace

// --- lookups ---

CampaignCountryState& Campaign::Impl::country(std::uint32_t id) { return countries[id - 1]; }
const CampaignCountryState& Campaign::Impl::country(std::uint32_t id) const { return countries[id - 1]; }
CampaignProvinceState& Campaign::Impl::province(std::uint32_t id) { return provinces[id - 1]; }
const CampaignProvinceState& Campaign::Impl::province(std::uint32_t id) const { return provinces[id - 1]; }

CampaignArmyState* Campaign::Impl::army(std::uint32_t id) {
    auto it = std::lower_bound(armies.begin(), armies.end(), id,
                               [](const CampaignArmyState& a, std::uint32_t v) { return a.id < v; });
    return (it != armies.end() && it->id == id) ? &*it : nullptr;
}
const CampaignArmyState* Campaign::Impl::army(std::uint32_t id) const {
    auto it = std::lower_bound(armies.begin(), armies.end(), id,
                               [](const CampaignArmyState& a, std::uint32_t v) { return a.id < v; });
    return (it != armies.end() && it->id == id) ? &*it : nullptr;
}
CampaignRegimentState* Campaign::Impl::regiment(std::uint32_t id) {
    auto it = std::lower_bound(regiments.begin(), regiments.end(), id,
                               [](const CampaignRegimentState& r, std::uint32_t v) { return r.id < v; });
    return (it != regiments.end() && it->id == id) ? &*it : nullptr;
}
const CampaignRegimentState* Campaign::Impl::regiment(std::uint32_t id) const {
    auto it = std::lower_bound(regiments.begin(), regiments.end(), id,
                               [](const CampaignRegimentState& r, std::uint32_t v) { return r.id < v; });
    return (it != regiments.end() && it->id == id) ? &*it : nullptr;
}
const CampaignUnitType* Campaign::Impl::unit(const std::string& key) const {
    auto it = std::lower_bound(unit_types.begin(), unit_types.end(), key,
                               [](const CampaignUnitType& u, const std::string& k) { return u.key < k; });
    return (it != unit_types.end() && it->key == key) ? &*it : nullptr;
}
const EventDef* Campaign::Impl::event(const std::string& key) const {
    auto it = std::lower_bound(events.begin(), events.end(), key,
                               [](const EventDef& e, const std::string& k) { return e.key < k; });
    return (it != events.end() && it->key == key) ? &*it : nullptr;
}

// --- rules helpers ---

int Campaign::Impl::terrain_cost(const std::string& terrain) const {
    if (terrain == "plains") return 2;
    if (terrain == "forest") return 3;
    if (terrain == "hills") return 3;
    if (terrain == "mountains") return 4;
    return 2;
}

bool Campaign::Impl::is_spring() const { return ((season - 1) % 4) == 0; }
bool Campaign::Impl::is_autumn() const { return ((season - 1) % 4) == 2; }
bool Campaign::Impl::is_winter() const { return ((season - 1) % 4) == 3; }

std::int32_t Campaign::Impl::move_cost(std::uint32_t from, std::uint32_t to) const {
    std::int32_t cost = terrain_cost(province(to).terrain);
    const auto e = std::make_pair(std::min(from, to), std::max(from, to));
    if (river_edges.count(e) != 0) cost += 1;
    return cost;
}

bool Campaign::Impl::at_war(std::uint32_t a, std::uint32_t b) const {
    return a != b && war.active && a <= countries.size() && b <= countries.size();
}

bool Campaign::Impl::hostile_land(const CampaignArmyState& a, std::uint32_t province_id) const {
    const CampaignProvinceState& p = province(province_id);
    return at_war(a.country, p.owner) || at_war(a.country, p.controller);
}

bool Campaign::Impl::has_building(const CampaignProvinceState& p, const char* building) const {
    return std::find(p.buildings.begin(), p.buildings.end(), std::string(building)) != p.buildings.end();
}

std::uint32_t Campaign::Impl::effective_capital(std::uint32_t country_id) const {
    const CampaignCountryState& c = country(country_id);
    const CampaignProvinceState& orig = province(c.original_capital);
    if (orig.owner == country_id && orig.controller == country_id) return orig.id;
    std::uint32_t best_unoccupied = 0;
    std::uint32_t best_any = 0;
    for (const CampaignProvinceState& p : provinces) {
        if (p.owner != country_id) continue;
        if (p.controller == country_id) {
            if (best_unoccupied == 0 || p.population > province(best_unoccupied).population ||
                (p.population == province(best_unoccupied).population && p.id < best_unoccupied)) {
                best_unoccupied = p.id;
            }
        }
        if (best_any == 0 || p.population > province(best_any).population ||
            (p.population == province(best_any).population && p.id < best_any)) {
            best_any = p.id;
        }
    }
    return best_unoccupied != 0 ? best_unoccupied : best_any;
}

std::int32_t Campaign::Impl::gold_milli(std::uint32_t country_id) const {
    return static_cast<std::int32_t>(ledger.balance(country(country_id).gold_account));
}

std::int64_t Campaign::Impl::grain_milli(std::uint32_t country_id) const {
    return ledger.balance(country(country_id).grain_account);
}

CountryProjection Campaign::Impl::projection(std::uint32_t country_id) const {
    CountryProjection p;
    p.country_id = country_id;
    p.gold_milli = ledger.balance(country(country_id).gold_account);
    const std::uint32_t cap = effective_capital(country_id);
    p.capital_loyalty = cap != 0 ? province(cap).loyalty : 0;
    std::set<std::string> keys;
    for (const CampaignArmyState& a : armies) {
        if (a.country != country_id) continue;
        for (const CampaignRegimentState& r : regiments) {
            if (r.army != a.id || r.men <= 0) continue;
            keys.insert(r.unit_key);
        }
    }
    p.unit_keys.assign(keys.begin(), keys.end());
    return p;
}

bool Campaign::Impl::army_alive_check(const CampaignArmyState& a) const {
    if (!a.alive) return false;
    for (const CampaignRegimentState& r : regiments) {
        if (r.army == a.id && r.men > 0) return true;
    }
    return false;
}

std::int32_t Campaign::Impl::army_cavalry_share_bp(const CampaignArmyState& a) const {
    std::int64_t total = 0, cavalry = 0;
    for (const CampaignRegimentState& r : regiments) {
        if (r.army != a.id || r.men <= 0) continue;
        const CampaignUnitType* u = unit(r.unit_key);
        if (!u) continue;
        total += r.men;
        if ((u->traits & tactics::kTraitCavalry) != 0) cavalry += r.men;
    }
    if (total <= 0) return 0;
    return static_cast<std::int32_t>(cavalry * 10000 / total);
}

std::int64_t Campaign::Impl::army_strength(const CampaignArmyState& a) const {
    if (!a.alive) return 0;
    std::int64_t total = 0;
    for (const CampaignRegimentState& r : regiments) {
        if (r.army != a.id || r.men <= 0) continue;
        const CampaignUnitType* u = unit(r.unit_key);
        if (!u) continue;
        total += static_cast<std::int64_t>(r.men) * (u->attack_milli + u->defense_milli);
    }
    return total;
}

void Campaign::Impl::add_log(std::string entry) {
    log.push_back(std::move(entry));
    if (log.size() > 64) log.erase(log.begin());
}

std::uint32_t Campaign::Impl::other_country(std::uint32_t id) const { return id == 1 ? 2 : 1; }

void Campaign::Impl::setup_accounts_and_initial_posts() {
    // Canonical account order: system gold, system grain, countries, armies.
    const strategy::AccountId sys_gold = ledger.system_account(strategy::Currency::Gold);
    const strategy::AccountId sys_grain = ledger.system_account(strategy::Currency::Grain);
    for (CampaignCountryState& c : countries) {
        c.gold_account = ledger.open_account("country:" + c.key + ":gold", strategy::Currency::Gold);
        c.grain_account = ledger.open_account("country:" + c.key + ":grain", strategy::Currency::Grain);
    }
    for (CampaignArmyState& a : armies) {
        a.baggage_account = ledger.open_account("army:" + a.key + ":baggage", strategy::Currency::Grain);
    }
    for (CampaignCountryState& c : countries) {
        if (c.scenario_gold_milli > 0) {
            ledger.post(strategy::Currency::Gold, sys_gold, c.gold_account, c.scenario_gold_milli, "scenario", 1);
        }
        if (c.scenario_grain_milli > 0) {
            ledger.post(strategy::Currency::Grain, sys_grain, c.grain_account, c.scenario_grain_milli, "scenario", 1);
        }
    }
    for (CampaignArmyState& a : armies) {
        if (a.baggage_milli > 0) {
            ledger.post(strategy::Currency::Grain, sys_grain, a.baggage_account, a.baggage_milli, "scenario", 1);
        }
        a.baggage_milli = ledger.balance(a.baggage_account);
    }
}

void Campaign::Impl::pick_pending_event() {
    pending_event = CampaignPendingEvent{};
    if (events.empty()) return;
    const CountryProjection proj = projection(player_country);
    const EventDef* ev = pick_event(events, "season_start", proj, event_state, season, seed);
    if (ev != nullptr) {
        pending_event.active = true;
        pending_event.event_key = ev->key;
        pending_event.chosen = -1;
    }
}

void Campaign::Impl::open_season() {
    world.begin_season();
    pending_encounters.clear();
    for (CampaignArmyState& a : armies) {
        a.supplied = a.next_supplied;
        a.baggage_milli = ledger.balance(a.baggage_account);
        a.retreated_this_season = false;
        a.fought_this_season = false;
        a.has_order = false;
        a.siege = true;
        a.priority = 0;
        a.path.clear();
        a.path_index = 0;
        a.move_points_left = 4;
        a.order_done = true;
    }
    for (CampaignProvinceState& p : provinces) {
        p.famine = false;
        p.besieged = false;
    }
    for (CampaignCountryState& c : countries) {
        c.crisis = c.next_crisis;
        c.capital_lost_this_season = false;
    }
    pick_pending_event();
}

// --- planning commands ---

Status Campaign::Impl::apply_pending_event() {
    if (!pending_event.active) return Status::success();
    const EventDef* ev = event(pending_event.event_key);
    if (!ev) return Status::err(make_err(ErrorCode::InvariantFailed, "event", "unknown_event", pending_event.event_key));
    if (pending_event.chosen < 0) {
        return Status::err(make_err(ErrorCode::InvalidArgument, "event_choice", "event_choice_required", ev->key));
    }
    const CountryProjection proj = projection(player_country);
    auto changes = resolve_choice(*ev, static_cast<std::size_t>(pending_event.chosen), proj);
    if (!changes.ok()) return Status::err(changes.error());
    CampaignCountryState& c = country(player_country);
    const std::uint32_t cap = effective_capital(player_country);
    std::int32_t loyalty = cap != 0 ? province(cap).loyalty : 0;
    Status st = apply_changes(*ev, changes.value(), ledger, c.gold_account, loyalty, season);
    if (!st.ok()) return st;
    if (cap != 0) province(cap).loyalty = static_cast<std::int32_t>(std::min<std::int64_t>(100, std::max<std::int64_t>(0, loyalty)));
    event_state.fired(*ev, player_country, season);
    add_log("event:" + ev->key + ":choice=" + std::to_string(pending_event.chosen));
    pending_event = CampaignPendingEvent{};
    return Status::success();
}

Status Campaign::set_order(std::uint32_t army_id, const std::vector<std::uint32_t>& path, bool siege,
                           std::int32_t priority) {
    Impl& s = *impl_;
    if (s.stage != SeasonStage::Planning || s.finished) return Status::err(make_err(ErrorCode::WrongPhase, "phase", "wrong_phase", to_string(s.stage)));
    CampaignArmyState* a = s.army(army_id);
    if (!a || !s.army_alive_check(*a)) return Status::err(make_err(ErrorCode::InvalidReference, "army", "unknown_or_dead_army", std::to_string(army_id)));
    if (a->country != s.player_country) return Status::err(make_err(ErrorCode::InvalidReference, "army", "not_player_army", std::to_string(army_id)));
    if (priority < -100 || priority > 100) return Status::err(make_err(ErrorCode::InvalidArgument, "priority", "out_of_range", "-100..100"));
    std::uint32_t cur = a->province;
    std::set<std::uint32_t> seen;
    seen.insert(cur);
    std::int32_t total_cost = 0;
    int first_hostile = -1;
    for (std::size_t i = 0; i < path.size(); ++i) {
        const std::uint32_t next = path[i];
        if (next == 0 || next > s.provinces.size()) return Status::err(make_err(ErrorCode::InvalidReference, "path", "unknown_province", std::to_string(next)));
        const CampaignProvinceState& p = s.province(next);
        if (std::find(s.province(cur).neighbors.begin(), s.province(cur).neighbors.end(), next) == s.province(cur).neighbors.end()) {
            return Status::err(make_err(ErrorCode::InvalidArgument, "path", "not_adjacent", std::to_string(cur) + "->" + std::to_string(next)));
        }
        if (!seen.insert(next).second) return Status::err(make_err(ErrorCode::InvalidArgument, "path", "path_cycle", p.key));
        if (p.terrain == "mountains" && s.is_winter()) {
            return Status::err(make_err(ErrorCode::InvalidArgument, "path", "mountain_pass_closed", p.key));
        }
        total_cost += s.move_cost(cur, next);
        if (first_hostile < 0 && s.hostile_land(*a, next)) first_hostile = static_cast<int>(i);
        cur = next;
    }
    if (first_hostile >= 0 && first_hostile != static_cast<int>(path.size()) - 1) {
        return Status::err(make_err(ErrorCode::InvalidArgument, "path", "march_ends_on_hostile",
                                    std::to_string(first_hostile + 1) + " of " + std::to_string(path.size())));
    }
    if (total_cost > 4) {
        return Status::err(make_err(ErrorCode::InvalidArgument, "path", "insufficient_movement_points",
                                    std::to_string(total_cost) + " > 4"));
    }
    a->has_order = true;
    a->path = path;
    a->siege = siege;
    a->priority = priority;
    a->path_index = 0;
    a->order_done = path.empty();
    return Status::success();
}

Status Campaign::choose_event(std::size_t choice) {
    Impl& s = *impl_;
    if (s.stage != SeasonStage::Planning || s.finished) return Status::err(make_err(ErrorCode::WrongPhase, "phase", "wrong_phase", to_string(s.stage)));
    if (!s.pending_event.active) return Status::err(make_err(ErrorCode::InvalidArgument, "event", "no_pending_event", ""));
    const EventDef* ev = s.event(s.pending_event.event_key);
    if (!ev) return Status::err(make_err(ErrorCode::InvariantFailed, "event", "unknown_event", s.pending_event.event_key));
    if (choice >= ev->choices.size()) return Status::err(make_err(ErrorCode::InvalidArgument, "choice", "unknown_choice", std::to_string(choice)));
    const CountryProjection proj = s.projection(s.player_country);
    const std::vector<std::size_t> avail = available_choices(*ev, proj);
    if (std::find(avail.begin(), avail.end(), choice) == avail.end()) {
        return Status::err(make_err(ErrorCode::InsufficientResource, "choice", "requirements_not_met", ev->choices[choice].label_key));
    }
    s.pending_event.chosen = static_cast<std::int32_t>(choice);
    return Status::success();
}

void Campaign::Impl::plan_ai_orders() {
    const std::uint32_t opp = player_country;
    const int n = static_cast<int>(provinces.size());
    for (CampaignArmyState& a : armies) {
        if (a.country == opp || !army_alive_check(a)) continue;
        a.has_order = true;
        a.siege = true;
        a.priority = 0;
        a.path.clear();
        if (!war.active) continue;
        // If the army already stands in hostile land, stay and operate from there.
        if (hostile_land(a, a.province)) continue;
        // BFS to the nearest province owned or controlled by the opponent.
        std::vector<int> dist(n, -1), parent(n, -1);
        std::vector<std::uint32_t> queue;
        queue.push_back(a.province);
        dist[a.province - 1] = 0;
        std::uint32_t target = 0;
        for (std::size_t qi = 0; qi < queue.size() && target == 0; ++qi) {
            const std::uint32_t cur = queue[qi];
            for (std::uint32_t nb : provinces[cur - 1].neighbors) {
                if (dist[nb - 1] != -1) continue;
                dist[nb - 1] = dist[cur - 1] + 1;
                parent[nb - 1] = static_cast<int>(cur);
                const CampaignProvinceState& np = provinces[nb - 1];
                if (np.owner == opp || np.controller == opp) {
                    target = nb;
                    break;
                }
                queue.push_back(nb);
            }
        }
        if (target == 0) continue;
        std::vector<std::uint32_t> full;
        for (std::uint32_t cur = target; cur != a.province; cur = static_cast<std::uint32_t>(parent[cur - 1])) {
            full.push_back(cur);
        }
        std::reverse(full.begin(), full.end());
        std::uint32_t cur = a.province;
        std::int32_t budget = 4;
        for (std::uint32_t next : full) {
            if (provinces[next - 1].terrain == "mountains" && is_winter()) break;
            const std::int32_t cost = move_cost(cur, next);
            if (cost > budget) break;
            budget -= cost;
            cur = next;
            a.path.push_back(next);
            if (hostile_land(a, next)) break;  // entering hostile land ends the march
        }
    }
}

Status Campaign::commit_orders() {
    Impl& s = *impl_;
    if (s.stage != SeasonStage::Planning || s.finished) return Status::err(make_err(ErrorCode::WrongPhase, "phase", "wrong_phase", to_string(s.stage)));
    if (s.pending_event.active && s.pending_event.chosen < 0) {
        return Status::err(make_err(ErrorCode::InvalidArgument, "event_choice", "event_choice_required", s.pending_event.event_key));
    }
    s.plan_ai_orders();
    for (CampaignArmyState& a : s.armies) {
        if (!s.army_alive_check(a)) {
            a.alive = false;
            continue;
        }
        if (a.country == s.player_country && !a.has_order) {
            a.path.clear();
            a.siege = true;
            a.priority = 0;
        }
        a.path_index = 0;
        a.move_points_left = 4;
        a.order_done = a.path.empty();
    }
    s.stage = SeasonStage::Diplomacy;
    return Status::success();
}

Status Campaign::propose_peace(bool cede, std::uint32_t province_id) {
    Impl& s = *impl_;
    if (s.stage != SeasonStage::Planning || s.finished) return Status::err(make_err(ErrorCode::WrongPhase, "phase", "wrong_phase", to_string(s.stage)));
    if (!s.war.active) return Status::err(make_err(ErrorCode::InvalidArgument, "war", "no_active_war", ""));
    const std::uint32_t ai_id = s.other_country(s.player_country);
    const CampaignCountryState& ai = s.country(ai_id);
    int32_t cost = 0;
    if (cede) {
        if (province_id == 0 || province_id > s.provinces.size()) {
            return Status::err(make_err(ErrorCode::InvalidReference, "province", "unknown_province", std::to_string(province_id)));
        }
        const CampaignProvinceState& p = s.province(province_id);
        if (p.owner != ai_id || p.controller != s.player_country) {
            return Status::err(make_err(ErrorCode::InvalidArgument, "province", "province_not_occupied", p.key));
        }
        cost = province_id == ai.original_capital ? 40 : 30;
    }
    const std::int32_t ai_war_score = -s.war.score;  // positive: AI ahead
    std::int64_t ai_strength = 0, player_strength = 0;
    for (const CampaignArmyState& a : s.armies) {
        if (a.country == ai_id) ai_strength += s.army_strength(a);
        if (a.country == s.player_country) player_strength += s.army_strength(a);
    }
    int32_t limit = 2 * ai.war_exhaustion;
    if (ai_war_score > 0) limit -= ai_war_score;
    if (ai_war_score < 0) limit += -ai_war_score;
    if (ai_strength >= player_strength) limit -= 10;
    limit = std::max<int32_t>(0, std::min<int32_t>(100, limit));
    bool accepted = cost <= limit;
    if (!cede && ai_war_score >= 20 && ai.war_exhaustion < 5) accepted = false;  // AI ahead refuses white peace
    if (!accepted) {
        return Status::err(make_err(ErrorCode::InsufficientResource, "terms", "peace_refused",
                                    "cost " + std::to_string(cost) + " > ai_limit " + std::to_string(limit)));
    }
    if (cede) {
        CampaignProvinceState& p = s.province(province_id);
        p.owner = s.player_country;
        p.controller = s.player_country;
        p.loyalty = 35;
        p.autonomy = 40;
        p.conquered_season = s.season;
        p.resilience = p.max_resilience;
        s.add_log("peace:cede:" + p.key);
    } else {
        s.add_log("peace:white");
    }
    // Unclaimed occupied lands return to their owners.
    for (CampaignProvinceState& p : s.provinces) {
        if (p.controller != p.owner) {
            p.controller = p.owner;
            p.resilience = p.max_resilience;
            p.besieged = false;
        }
    }
    s.war.active = false;
    s.war.ended_season = s.season;
    s.war.truce_until = s.season + 8;
    return Status::success();
}

// --- P2 and P3 ---

Status Campaign::Impl::step_march() {
    world_sync();
    struct ClaimInfo {
        std::uint32_t army = 0;
        std::uint32_t dest = 0;
        std::int32_t cost = 0;
    };
    std::map<std::uint64_t, ClaimInfo> info;
    std::vector<strategy::MovementClaim> claims;
    for (const CampaignArmyState& a : armies) {
        if (!army_alive_check(a) || a.order_done || a.path_index >= a.path.size()) continue;
        const std::uint32_t next = a.path[a.path_index];
        if (next == 0 || next > provinces.size()) { continue; }
        if (std::find(provinces[a.province - 1].neighbors.begin(), provinces[a.province - 1].neighbors.end(), next) ==
            provinces[a.province - 1].neighbors.end()) {
            continue;
        }
        const std::int32_t cost = move_cost(a.province, next);
        if (a.move_points_left < cost) continue;
        claims.push_back(strategy::MovementClaim{a.id, next - 1});
        info[a.id] = ClaimInfo{a.id, next, cost};
    }
    if (claims.empty()) {
        stage = SeasonStage::Siege;
        return Status::success();
    }
    PendingPolicy policy;
    strategy::MovementStepReport report = strategy::resolve_movement_step(world, claims, policy);
    for (std::uint64_t id : report.moved) {
        auto it = info.find(id);
        CampaignArmyState* a = army(static_cast<std::uint32_t>(id));
        if (it == info.end() || !a) continue;
        a->move_points_left -= it->second.cost;
        a->path_index += 1;
        a->province = it->second.dest;
        if (hostile_land(*a, a->province) || a->path_index >= a->path.size()) {
            a->order_done = true;
        } else {
            const std::uint32_t nxt = a->path[a->path_index];
            const std::int32_t c2 = move_cost(a->province, nxt);
            if (a->move_points_left < c2) a->order_done = true;
        }
    }
    for (std::uint64_t id : report.cancelled) {
        if (CampaignArmyState* a = army(static_cast<std::uint32_t>(id))) a->order_done = true;
    }
    for (const strategy::EncounterRequest& req : report.encounters) {
        pending_encounters.push_back(req);
        auto mark = [&](std::uint64_t id) {
            if (CampaignArmyState* a = army(static_cast<std::uint32_t>(id))) {
                a->order_done = true;
                a->move_points_left = 0;
            }
        };
        mark(req.attacker_lead);
        mark(req.defender_lead);
        for (std::uint64_t id : req.attacker_allies) mark(id);
        for (std::uint64_t id : req.defender_allies) mark(id);
    }
    if (pending_encounters.empty()) {
        bool actionable = false;
        for (const CampaignArmyState& a : armies) {
            if (army_alive_check(a) && !a.order_done && a.path_index < a.path.size()) {
                actionable = true;
                break;
            }
        }
        if (!actionable) stage = SeasonStage::Siege;
    }
    return Status::success();
}

Status Campaign::advance_work() {
    Impl& s = *impl_;
    switch (s.stage) {
        case SeasonStage::Planning:
            return Status::err(make_err(ErrorCode::WrongPhase, "phase", "not_committed", "orders are not committed"));
        case SeasonStage::Diplomacy: {
            Status st = s.apply_pending_event();
            if (!st.ok()) return st;
            s.stage = SeasonStage::March;
            return Status::success();
        }
        case SeasonStage::March:
            return s.step_march();
        case SeasonStage::Siege:
            s.run_siege();
            s.stage = SeasonStage::Budget;
            return Status::success();
        case SeasonStage::Budget:
            s.run_budget();
            s.stage = SeasonStage::Supply;
            return Status::success();
        case SeasonStage::Supply:
            s.run_supply();
            s.stage = SeasonStage::Recovery;
            return Status::success();
        case SeasonStage::Recovery:
            s.run_recovery();
            s.stage = SeasonStage::Politics;
            return Status::success();
        case SeasonStage::Politics:
            s.run_politics();
            s.stage = SeasonStage::Summary;
            return Status::success();
        case SeasonStage::Summary:
            s.run_summary();
            return Status::success();
    }
    return Status::success();
}

// --- view and checksum ---

void Campaign::Impl::world_sync() {
    world.areas.resize(provinces.size());
    for (std::size_t i = 0; i < provinces.size(); ++i) {
        world.areas[i].owner = provinces[i].owner - 1;
        world.areas[i].controller = provinces[i].controller - 1;
        world.areas[i].neighbors.clear();
        for (std::uint32_t n : provinces[i].neighbors) world.areas[i].neighbors.push_back(n - 1);
        std::sort(world.areas[i].neighbors.begin(), world.areas[i].neighbors.end());
    }
    world.hostile.assign(countries.size(), std::vector<bool>(countries.size(), false));
    for (std::size_t a = 0; a < countries.size(); ++a) {
        for (std::size_t b = 0; b < countries.size(); ++b) {
            world.hostile[a][b] = war.active && a != b;
        }
    }
    world.armies.clear();
    for (const CampaignArmyState& a : armies) {
        if (!army_alive_check(a)) continue;
        strategy::Army wa;
        wa.id = a.id;
        wa.country = a.country - 1;
        wa.area = a.province - 1;
        wa.initiative = a.priority;
        wa.cavalry_share_bp = army_cavalry_share_bp(a);
        wa.strength = static_cast<std::int32_t>(std::min<std::int64_t>(army_strength(a), std::numeric_limits<std::int32_t>::max()));
        wa.alive = true;
        world.armies.push_back(wa);
    }
}

CampaignView Campaign::Impl::build_view() const {
    CampaignView v;
    v.finished = finished;
    v.winner_country = winner_country;
    v.end_reason = end_reason;
    v.season = season;
    v.seasons_total = seasons_total;
    {
        static const char* const kSeasonNames[4] = {"spring", "summer", "autumn", "winter"};
        v.season_name = kSeasonNames[(season - 1) % 4];
    }
    v.stage = stage;
    v.player_country = player_country;

    if (pending_event.active) {
        v.event.pending = true;
        v.event.event_key = pending_event.event_key;
        v.event.chosen_choice = pending_event.chosen;
        const EventDef* ev = event(pending_event.event_key);
        if (ev) {
            v.event.title_key = ev->title_key;
            const CountryProjection proj = projection(player_country);
            const std::vector<std::size_t> avail = available_choices(*ev, proj);
            for (std::size_t i = 0; i < ev->choices.size(); ++i) {
                v.event.choice_keys.push_back(ev->choices[i].label_key);
                v.event.choice_available.push_back(std::find(avail.begin(), avail.end(), i) != avail.end());
            }
        }
    }
    for (const CampaignCountryState& c : countries) {
        CampaignCountryView cv;
        cv.id = c.id;
        cv.key = c.key;
        cv.name_key = c.name_key;
        cv.school = c.school;
        cv.culture = c.culture;
        cv.original_capital = c.original_capital;
        cv.capital = effective_capital(c.id);
        cv.is_player = c.is_player;
        cv.crisis = c.crisis;
        cv.eliminated = c.eliminated;
        cv.gold_milli = ledger.balance(c.gold_account);
        cv.grain_milli = ledger.balance(c.grain_account);
        cv.recruits = c.recruits;
        cv.influence = c.influence;
        cv.glory = c.glory;
        cv.tax_rate_bp = c.tax_rate_bp;
        cv.war_exhaustion = c.war_exhaustion;
        cv.negative_streak = c.negative_streak;
        v.countries.push_back(std::move(cv));
    }
    for (const CampaignProvinceState& p : provinces) {
        CampaignProvinceView pv;
        pv.id = p.id;
        pv.key = p.key;
        pv.name_key = p.name_key;
        pv.terrain = p.terrain;
        pv.culture = p.culture;
        pv.goods = p.goods;
        pv.owner = p.owner;
        pv.controller = p.controller;
        pv.fortress = p.fortress;
        pv.occupied = p.owner != p.controller;
        pv.has_walls = p.has_walls;
        pv.famine = p.famine;
        pv.besieged = p.besieged;
        pv.population = p.population;
        pv.loyalty = p.loyalty;
        pv.autonomy = p.autonomy;
        pv.resilience = p.resilience;
        pv.max_resilience = p.max_resilience;
        pv.growth_remainder_milli = p.growth_remainder_milli;
        pv.recruit_remainder_milli = p.recruit_remainder_milli;
        pv.buildings = p.buildings;
        pv.neighbors = p.neighbors;
        v.provinces.push_back(std::move(pv));
    }
    for (const CampaignArmyState& a : armies) {
        CampaignArmyView av;
        av.id = a.id;
        av.country = a.country;
        av.province = a.province;
        av.key = a.key;
        av.name_key = a.name_key;
        av.alive = army_alive_check(a);
        av.supplied = a.supplied;
        av.retreated = a.retreated_this_season;
        av.fought = a.fought_this_season;
        av.has_order = a.has_order;
        av.siege = a.siege;
        av.priority = a.priority;
        av.path = a.path;
        av.path_index = a.path_index;
        av.move_points_left = a.move_points_left;
        av.baggage_grain_milli = ledger.balance(a.baggage_account);
        for (const CampaignRegimentState& r : regiments) {
            if (r.army != a.id) continue;
            const CampaignUnitType* u = unit(r.unit_key);
            CampaignRegimentView rv;
            rv.id = r.id;
            rv.unit_key = r.unit_key;
            rv.men = r.men;
            rv.max_men = u ? u->men : 0;
            rv.experience = r.experience;
            av.regiments.push_back(std::move(rv));
        }
        v.armies.push_back(std::move(av));
    }
    v.war.active = war.active;
    v.war.started_season = war.started_season;
    v.war.ended_season = war.ended_season;
    v.war.truce_until = war.truce_until;
    v.war.score = war.score;
    v.war.battle_balance = war.battle_balance;
    v.log = log;
    v.checksum = compute_checksum();
    return v;
}

std::uint64_t Campaign::Impl::compute_checksum() const {
    foundation::Fnv1a64 h;
    auto u32 = [&](std::uint32_t x) { h.update_u32(x); };
    auto i32 = [&](std::int32_t x) { h.update_u32(static_cast<std::uint32_t>(x)); };
    auto u64 = [&](std::uint64_t x) { h.update_u64(x); };
    auto i64 = [&](std::int64_t x) { h.update_i64(x); };
    auto str = [&](const std::string& x) { h.update_str(x); };
    auto boolean = [&](bool b) { h.update_u32(b ? 1u : 0u); };
    u32(season);
    u32(seasons_total);
    u32(static_cast<std::uint32_t>(stage));
    boolean(finished);
    u32(winner_country);
    str(end_reason);
    u32(player_country);
    for (const CampaignCountryState& c : countries) {
        u32(c.id);
        boolean(c.crisis);
        boolean(c.next_crisis);
        boolean(c.eliminated);
        i32(c.recruits);
        i32(c.influence);
        i32(c.glory);
        i32(c.tax_rate_bp);
        i32(c.war_exhaustion);
        i32(c.negative_streak);
        i32(c.pending_military_deaths);
        boolean(c.capital_lost_this_season);
        i64(ledger.balance(c.gold_account));
        i64(ledger.balance(c.grain_account));
    }
    for (const CampaignProvinceState& p : provinces) {
        u32(p.id);
        u32(p.owner);
        u32(p.controller);
        i32(p.population);
        i32(p.loyalty);
        i32(p.autonomy);
        i32(p.resilience);
        i32(p.max_resilience);
        boolean(p.famine);
        boolean(p.besieged);
        u32(p.conquered_season);
        i32(p.growth_remainder_milli);
        i32(p.recruit_remainder_milli);
        i64(p.tax_remainder);
    }
    for (const CampaignArmyState& a : armies) {
        u32(a.id);
        u32(a.country);
        u32(a.province);
        boolean(army_alive_check(a));
        boolean(a.supplied);
        boolean(a.next_supplied);
        boolean(a.retreated_this_season);
        boolean(a.fought_this_season);
        boolean(a.has_order);
        boolean(a.siege);
        i32(a.priority);
        u32(static_cast<std::uint32_t>(a.path.size()));
        for (std::uint32_t p : a.path) u32(p);
        u32(a.path_index);
        i32(a.move_points_left);
        boolean(a.order_done);
        i64(ledger.balance(a.baggage_account));
    }
    for (const CampaignRegimentState& r : regiments) {
        u32(r.id);
        u32(r.army);
        i32(r.men);
        i32(r.experience);
        i32(r.hunger_remainder_milli);
    }
    boolean(war.active);
    u32(war.started_season);
    u32(war.ended_season);
    u32(war.truce_until);
    i32(war.score);
    i32(war.battle_balance);
    boolean(pending_event.active);
    str(pending_event.event_key);
    i32(pending_event.chosen);
    const std::vector<std::uint8_t> ev = event_state.encode();
    u32(static_cast<std::uint32_t>(ev.size()));
    h.update(ev.data(), ev.size());
    u32(static_cast<std::uint32_t>(pending_encounters.size()));
    for (const strategy::EncounterRequest& req : pending_encounters) {
        u64(req.encounter_id);
        u32(req.area);
        boolean(req.edge_swap);
        boolean(req.defender_was_present);
        u32(req.attacker_country);
        u32(req.defender_country);
        u64(req.attacker_lead);
        u64(req.defender_lead);
        u32(static_cast<std::uint32_t>(req.attacker_allies.size()));
        for (std::uint64_t x : req.attacker_allies) u64(x);
        u32(static_cast<std::uint32_t>(req.defender_allies.size()));
        for (std::uint64_t x : req.defender_allies) u64(x);
    }
    u32(static_cast<std::uint32_t>(applied_encounters.size()));
    for (std::uint64_t id : applied_encounters) u64(id);
    return h.value();
}

}  // namespace sim::imperium
