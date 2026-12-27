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

CampaignWarState* Campaign::Impl::find_war(std::uint32_t a, std::uint32_t b) {
    if (a == b || a == 0 || b == 0) return nullptr;
    const std::uint32_t lo = std::min(a, b), hi = std::max(a, b);
    for (CampaignWarState& w : wars) {
        if (w.a == lo && w.b == hi) return &w;
    }
    return nullptr;
}
const CampaignWarState* Campaign::Impl::find_war(std::uint32_t a, std::uint32_t b) const {
    if (a == b || a == 0 || b == 0) return nullptr;
    const std::uint32_t lo = std::min(a, b), hi = std::max(a, b);
    for (const CampaignWarState& w : wars) {
        if (w.a == lo && w.b == hi) return &w;
    }
    return nullptr;
}
CampaignWarState& Campaign::Impl::ensure_war(std::uint32_t a, std::uint32_t b) {
    if (CampaignWarState* w = find_war(a, b)) return *w;
    CampaignWarState nw;
    nw.a = std::min(a, b);
    nw.b = std::max(a, b);
    nw.active = false;
    nw.started_season = 0;
    wars.push_back(nw);
    std::sort(wars.begin(), wars.end(), [](const CampaignWarState& x, const CampaignWarState& y) {
        if (x.a != y.a) return x.a < y.a;
        return x.b < y.b;
    });
    return *find_war(a, b);
}

bool Campaign::Impl::at_war(std::uint32_t a, std::uint32_t b) const {
    const CampaignWarState* w = find_war(a, b);
    return w != nullptr && w->active;
}

bool Campaign::Impl::truce_active(std::uint32_t a, std::uint32_t b) const {
    const CampaignWarState* w = find_war(a, b);
    return w != nullptr && !w->active && w->ended_season != 0 && season < w->truce_until;
}

bool Campaign::Impl::allied(std::uint32_t a, std::uint32_t b) const {
    if (a == b) return false;
    // A lord and its vassals march through each other's land and fight side by side.
    if (diplomacy.enabled) {
        const std::uint32_t la = country(a).overlord, lb = country(b).overlord;
        if (la == b || lb == a || (la != 0 && la == lb)) return true;
    }
    const auto pair = std::make_pair(std::min(a, b), std::max(a, b));
    return std::find(alliances.begin(), alliances.end(), pair) != alliances.end();
}

std::vector<std::uint32_t> Campaign::Impl::allies_of(std::uint32_t country_id) const {
    std::vector<std::uint32_t> out;
    for (const auto& pr : alliances) {
        if (pr.first == country_id) out.push_back(pr.second);
        else if (pr.second == country_id) out.push_back(pr.first);
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::vector<std::uint32_t> Campaign::Impl::enemies_of(std::uint32_t country_id) const {
    std::vector<std::uint32_t> out;
    for (const CampaignWarState& w : wars) {
        if (!w.active) continue;
        if (w.a == country_id) out.push_back(w.b);
        else if (w.b == country_id) out.push_back(w.a);
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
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
    if (a.country == 0 || a.country > countries.size() || countries[a.country - 1].eliminated) return false;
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

void Campaign::Impl::add_house_log(std::uint32_t country_id, std::string entry) {
    if (ai_styles.empty() || country_id == player_country) add_log(std::move(entry));
}

void Campaign::Impl::add_log(std::string entry) {
    log.push_back(std::move(entry));
    // Six active countries write far more per season than the short scenario does.
    if (log.size() > (ai_styles.empty() ? 64U : 400U)) log.erase(log.begin());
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
        a.move_points_left = march_points(a);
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
    if (politics.enabled) {
        for (CampaignCountryState& c : countries) {
            if (!c.eliminated) (void)pick_political_event(c);
        }
    }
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
    // Orders are validated together with pending Planning drafts (GDD §03): validate on a copy
    // with the drafts applied, then write the movement order itself onto the real army.
    std::unique_ptr<Impl> projected;
    const Impl* state = &s;
    if (!s.pending_orders.empty()) {
        projected = std::make_unique<Impl>(s);
        projected->replay_pending_drafts();
        state = projected.get();
    }
    const Impl& c = *state;
    if (c.stage != SeasonStage::Planning || c.finished) return Status::err(make_err(ErrorCode::WrongPhase, "phase", "wrong_phase", to_string(c.stage)));
    const CampaignArmyState* a = c.army(army_id);
    if (!a || !c.army_alive_check(*a)) return Status::err(make_err(ErrorCode::InvalidReference, "army", "unknown_or_dead_army", std::to_string(army_id)));
    if (a->country != c.player_country) return Status::err(make_err(ErrorCode::InvalidReference, "army", "not_player_army", std::to_string(army_id)));
    if (priority < -100 || priority > 100) return Status::err(make_err(ErrorCode::InvalidArgument, "priority", "out_of_range", "-100..100"));
    std::uint32_t cur = a->province;
    std::set<std::uint32_t> seen;
    seen.insert(cur);
    std::int32_t total_cost = 0;
    int first_hostile = -1;
    for (std::size_t i = 0; i < path.size(); ++i) {
        const std::uint32_t next = path[i];
        if (next == 0 || next > c.provinces.size()) return Status::err(make_err(ErrorCode::InvalidReference, "path", "unknown_province", std::to_string(next)));
        const CampaignProvinceState& p = c.province(next);
        if (std::find(c.province(cur).neighbors.begin(), c.province(cur).neighbors.end(), next) == c.province(cur).neighbors.end()) {
            return Status::err(make_err(ErrorCode::InvalidArgument, "path", "not_adjacent", std::to_string(cur) + "->" + std::to_string(next)));
        }
        if (!seen.insert(next).second) return Status::err(make_err(ErrorCode::InvalidArgument, "path", "path_cycle", p.key));
        if (p.terrain == "mountains" && c.is_winter()) {
            return Status::err(make_err(ErrorCode::InvalidArgument, "path", "mountain_pass_closed", p.key));
        }
        if (c.sea_closed(a->country, cur, next)) return Status::err(make_err(ErrorCode::InvalidArgument, "path", "sea_closed", p.key));
        if (c.border_closed(a->country, cur, next)) {
            return Status::err(make_err(ErrorCode::InvalidArgument, "path", "border_closed", c.country(p.controller).key));
        }
        total_cost += c.move_cost(cur, next);
        if (first_hostile < 0 && c.hostile_land(*a, next)) first_hostile = static_cast<int>(i);
        cur = next;
    }
    if (first_hostile >= 0 && first_hostile != static_cast<int>(path.size()) - 1) {
        return Status::err(make_err(ErrorCode::InvalidArgument, "path", "march_ends_on_hostile",
                                    std::to_string(first_hostile + 1) + " of " + std::to_string(path.size())));
    }
    const std::int32_t points = c.march_points(*a);
    if (total_cost > points) {
        return Status::err(make_err(ErrorCode::InvalidArgument, "path", "insufficient_movement_points",
                                    std::to_string(total_cost) + " > " + std::to_string(points)));
    }
    CampaignArmyState* real = s.army(army_id);
    if (!real) return Status::err(make_err(ErrorCode::InvalidReference, "army", "unknown_or_dead_army", std::to_string(army_id)));
    real->has_order = true;
    real->path = path;
    real->siege = siege;
    real->priority = priority;
    real->path_index = 0;
    real->order_done = path.empty();
    return Status::success();
}

Status Campaign::choose_event(std::size_t choice) {
    Impl& s = *impl_;
    if (s.stage != SeasonStage::Planning || s.finished) return Status::err(make_err(ErrorCode::WrongPhase, "phase", "wrong_phase", to_string(s.stage)));
    if (!s.pending_event.active && s.politics.enabled) {
        CampaignCountryState& me = s.country(s.player_country);
        const PolEvent* pe = s.politics.event(me.event.key);
        if (pe) {
            if (choice >= pe->choices.size()) return Status::err(make_err(ErrorCode::InvalidArgument, "choice", "unknown_choice", std::to_string(choice)));
            if (!s.outcome_affordable(me, pe->choices[choice])) {
                return Status::err(make_err(ErrorCode::InsufficientResource, "choice", "requirements_not_met", me.event.key));
            }
            me.event.chosen = static_cast<std::int32_t>(choice);
            return Status::success();
        }
    }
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
    const int n = static_cast<int>(provinces.size());
    for (CampaignArmyState& a : armies) {
        if (a.country == player_country || !army_alive_check(a) || style_of(a.country)) continue;
        a.has_order = true;
        a.siege = true;
        a.priority = 0;
        a.path.clear();
        const std::vector<std::uint32_t> enemies = enemies_of(a.country);
        if (enemies.empty()) continue;
        // If the army already stands in hostile land, stay and operate from there.
        if (hostile_land(a, a.province)) continue;
        // BFS to the nearest province owned or controlled by an enemy.
        std::vector<int> dist(n, -1), parent(n, -1);
        std::vector<std::uint32_t> queue;
        queue.push_back(a.province);
        dist[a.province - 1] = 0;
        std::uint32_t target = 0;
        auto is_enemy_land = [&](const CampaignProvinceState& np) {
            return std::find(enemies.begin(), enemies.end(), np.owner) != enemies.end() ||
                   std::find(enemies.begin(), enemies.end(), np.controller) != enemies.end();
        };
        for (std::size_t qi = 0; qi < queue.size() && target == 0; ++qi) {
            const std::uint32_t cur = queue[qi];
            for (std::uint32_t nb : provinces[cur - 1].neighbors) {
                if (dist[nb - 1] != -1) continue;
                dist[nb - 1] = dist[cur - 1] + 1;
                parent[nb - 1] = static_cast<int>(cur);
                if (is_enemy_land(provinces[nb - 1])) {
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
    const CampaignPoliticalEvent& political = s.country(s.player_country).event;
    if (!political.key.empty() && political.chosen < 0 && !s.style_of(s.player_country)) {
        return Status::err(make_err(ErrorCode::InvalidArgument, "event_choice", "event_choice_required", political.key));
    }
    s.plan_ai_orders();
    s.plan_styled_orders();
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
        a.move_points_left = s.march_points(a);
        a.order_done = a.path.empty();
    }
    s.stage = SeasonStage::Diplomacy;
    return Status::success();
}

Status Campaign::propose_peace(bool cede, std::uint32_t province_id) {
    Impl& s = *impl_;
    // Resolve the target against the projected state (real state + pending drafts), preserving
    // the original order in which target errors precede the stage check.
    std::unique_ptr<Impl> projected(new Impl(s));
    projected->replay_pending_drafts();
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::ProposePeace;
    draft.cede = cede;
    if (cede) {
        if (province_id == 0 || province_id > projected->provinces.size()) {
            return Status::err(make_err(ErrorCode::InvalidReference, "province", "unknown_province", std::to_string(province_id)));
        }
        const std::uint32_t owner = projected->province(province_id).owner;
        if (owner == projected->player_country || owner == 0 || owner > projected->countries.size()) {
            return Status::err(make_err(ErrorCode::InvalidArgument, "province", "province_not_occupied", projected->province(province_id).key));
        }
        draft.enemy = owner;
        draft.province = province_id;
    } else {
        const std::vector<std::uint32_t> enemies = projected->enemies_of(projected->player_country);
        if (enemies.empty()) return Status::err(make_err(ErrorCode::InvalidArgument, "war", "no_active_war", ""));
        draft.enemy = enemies.front();
    }
    return s.stage_pending_order(draft);
}

Status Campaign::propose_peace(std::uint32_t enemy_id, bool cede, std::uint32_t province_id) {
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::ProposePeace;
    draft.enemy = enemy_id;
    draft.cede = cede;
    draft.province = cede ? province_id : 0;
    return impl_->stage_pending_order(draft);
}

Status Campaign::demand_peace(std::uint32_t enemy_id, bool submission) {
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::ProposePeace;
    draft.enemy = enemy_id;
    draft.number = submission ? 2 : 1;
    return impl_->stage_pending_order(draft);
}

Status Campaign::Impl::exec_propose_peace(std::uint32_t enemy_id, bool cede, std::uint32_t province_id, std::int32_t terms) {
    Impl& s = *this;
    if (enemy_id == 0 || enemy_id > s.countries.size() || enemy_id == s.player_country) {
        return Status::err(make_err(ErrorCode::InvalidReference, "enemy", "unknown_country", std::to_string(enemy_id)));
    }
    CampaignWarState* w = s.find_war(s.player_country, enemy_id);
    if (!w || !w->active) return Status::err(make_err(ErrorCode::InvalidArgument, "war", "no_active_war", std::to_string(enemy_id)));
    if (s.lord_decides(s.player_country, enemy_id)) {
        const std::uint32_t lord = s.country(enemy_id).overlord;
        return Status::err(make_err(ErrorCode::InvalidArgument, "enemy", "lord_decides", lord != 0 ? s.country(lord).key : ""));
    }
    const CampaignCountryState& ai = s.country(enemy_id);
    if (terms != 0) {
        if (!s.diplomacy.enabled) return Status::err(make_err(ErrorCode::InvalidArgument, "terms", "diplomacy_disabled", ""));
        if (terms == 2) {
            if (s.count_cities(enemy_id) > s.diplomacy.vassal_cities) {
                return Status::err(make_err(ErrorCode::InvalidArgument, "enemy", "vassal_too_big", std::to_string(s.diplomacy.vassal_cities)));
            }
            if (!s.can_subjugate(s.player_country, enemy_id)) {
                return Status::err(make_err(ErrorCode::InsufficientResource, "terms", "peace_refused",
                                            "cost " + std::to_string(s.diplomacy.vassal_cost) + " > ai_limit " + std::to_string(s.peace_limit(enemy_id, s.player_country))));
            }
            s.make_vassal(s.player_country, enemy_id);
            return Status::success();
        }
        const std::int32_t most = s.peace_limit(enemy_id, s.player_country);
        const std::int64_t gold = s.peace_gold(enemy_id);
        if (gold == 0 || most < s.diplomacy.peace_gold_cost) {
            return Status::err(make_err(ErrorCode::InsufficientResource, "terms", "peace_refused",
                                        "cost " + std::to_string(s.diplomacy.peace_gold_cost) + " > ai_limit " + std::to_string(most)));
        }
        (void)s.ledger.post(strategy::Currency::Gold, ai.gold_account, s.country(s.player_country).gold_account, gold, "contribution", s.season);
        s.add_log("peace_gold:" + s.country(s.player_country).key + ":" + ai.key + ":" + std::to_string(gold / 1000));
        s.end_war(s.player_country, enemy_id);
        return Status::success();
    }
    int32_t cost = 0;
    if (cede) {
        if (province_id == 0 || province_id > s.provinces.size()) {
            return Status::err(make_err(ErrorCode::InvalidReference, "province", "unknown_province", std::to_string(province_id)));
        }
        const CampaignProvinceState& p = s.province(province_id);
        if (p.owner != enemy_id || !s.holds(s.player_country, p)) {
            return Status::err(make_err(ErrorCode::InvalidArgument, "province", "province_not_occupied", p.key));
        }
        if (province_id == ai.original_capital) cost = 40;
        else cost = s.has_active_claim(s.player_country, province_id) ? 20 : 30;
    }
    const std::int32_t ai_war_score = w->a == s.player_country ? -w->score : w->score;  // positive: AI ahead
    const std::int32_t limit = s.peace_limit(enemy_id, s.player_country);
    bool accepted = cost <= limit;
    if (!cede && ai_war_score >= 20 && ai.war_exhaustion < 5) accepted = false;  // AI ahead refuses white peace
    if (!accepted) {
        return Status::err(make_err(ErrorCode::InsufficientResource, "terms", "peace_refused",
                                    "cost " + std::to_string(cost) + " > ai_limit " + std::to_string(limit)));
    }
    if (cede) {
        const CampaignProvinceState& p = s.province(province_id);
        // With ruling styles the AI keeps every occupied city its victim can be made to give up;
        // the player gets the same: the named province first, then the rest within the limit.
        std::vector<std::uint32_t> also;
        if (!s.ai_styles.empty()) {
            std::int32_t spent = cost;
            for (std::uint32_t other : s.peace_demands(s.player_country, enemy_id)) {
                const std::int32_t price = s.city_price(s.player_country, other);
                if (other == province_id || spent + price > limit) continue;
                spent += price;
                also.push_back(other);
            }
        }
        s.cede_province(province_id, s.player_country);
        s.add_log("peace:cede:" + p.key);
        for (std::uint32_t other : also) {
            s.cede_province(other, s.player_country);
            s.add_log("peace:cede:" + s.province(other).key);
        }
    } else {
        s.add_log("peace:white:" + ai.key);
    }
    s.end_war(s.player_country, enemy_id);
    return Status::success();
}

void Campaign::Impl::transfer_city(CampaignProvinceState& p, std::uint32_t to) {
    const std::uint32_t from = p.owner;
    // Ownership changes: the old owner's queues are cancelled. Construction gold is not
    // refunded; reserved recruits return to the country that had paid for them (GDD §08).
    if (!p.build_type.empty()) {
        add_log("build_cancelled_by_cession:" + p.key + ":" + p.build_type);
        p.build_type.clear();
        p.build_left = 0;
    }
    if (!p.recruit_unit.empty()) {
        const std::uint32_t payer = p.recruit_country != 0 ? p.recruit_country : from;
        const CampaignUnitType* u = unit(p.recruit_unit);
        if (u && payer >= 1 && payer <= countries.size()) country(payer).recruits += u->levy();
        add_log("recruit_cancelled_by_cession:" + p.key + ":" + p.recruit_unit);
        p.recruit_unit.clear();
        p.recruit_left = 0;
        p.recruit_country = 0;
        p.recruit_cost_gold_milli = 0;
    }
    p.build_cost_milli = 0;
    p.owner = to;
    p.controller = to;
    p.policy = 0;
    p.policy_season = 0;
    p.unrest = 0;
    refresh_defence(p);
    p.resilience = p.max_resilience;
}

void Campaign::Impl::cede_province(std::uint32_t province_id, std::uint32_t to) {
    CampaignProvinceState& p = province(province_id);
    bool regional_capital = false;
    for (const CampaignCountryState& c : countries) regional_capital = regional_capital || (!c.minor && c.original_capital == p.id);
    if (diplomacy.enabled) {
        const std::int32_t points = diplomacy.threat_city + (regional_capital ? diplomacy.threat_capital : 0);
        spread_fear(to, p.owner, has_active_claim(to, province_id) ? points / 2 : points);
    }
    const std::int32_t prize = 100 + (p.owner == glory_leader() ? diplomacy.leader_prize : 0);
    transfer_city(p, to);
    const PolGift* gift = gift_of(to);
    p.loyalty = 35 + (gift ? gift->mercy : 0);
    p.autonomy = 40;
    p.conquered_season = season;
    p.resilience = p.max_resilience;
    // The claim was consumed by the settlement.
    claims.erase(std::remove_if(claims.begin(), claims.end(), [&](const CampaignClaimState& c) {
        return c.country == to && c.province == province_id;
    }), claims.end());
    raise_beaten(to, p);
    award_glory(to, (regional_capital ? glory.annexed_capital : glory.annexed_city) * prize / 100, "annexed", province_id);
}

void Campaign::Impl::end_war(std::uint32_t a, std::uint32_t b) {
    if (diplomacy.enabled) {
        // Vassals lay down arms with their lords.
        const std::vector<std::uint32_t> of_a = vassals_of(a), of_b = vassals_of(b);
        for (std::uint32_t v : of_a) {
            if (v != b && at_war(v, b)) end_war(v, b);
            for (std::uint32_t u : of_b) {
                if (at_war(v, u)) end_war(v, u);
            }
        }
        for (std::uint32_t u : of_b) {
            if (u != a && at_war(a, u)) end_war(a, u);
        }
    }
    // Occupied lands between the two belligerents return to their owners.
    for (CampaignProvinceState& p : provinces) {
        if ((p.owner == a && p.controller == b) || (p.owner == b && p.controller == a)) {
            p.controller = p.owner;
            p.resilience = p.max_resilience;
            p.besieged = false;
        }
    }
    if (CampaignTradeState* tr = find_trade(a, b); tr && tr->active) cancel_trade(*tr, false);
    // Alliances with the enemy are not possible while at war; nothing else to unwind here.
    CampaignWarState* w = find_war(a, b);
    w->active = false;
    w->ended_season = season;
    std::uint32_t truce = truce_seasons;
    for (std::uint32_t id : {a, b}) {
        if (const PolGift* g = gift_of(id); g && g->truce > 0) truce = std::min(truce, static_cast<std::uint32_t>(g->truce));
    }
    w->truce_until = season + truce;
    w->demand_season = 0;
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
    std::vector<strategy::MovementClaim> movement_claims;
    for (CampaignArmyState& a : armies) {
        if (!army_alive_check(a) || a.order_done || a.path_index >= a.path.size()) continue;
        const std::uint32_t next = a.path[a.path_index];
        if (next == 0 || next > provinces.size()) { continue; }
        if (std::find(provinces[a.province - 1].neighbors.begin(), provinces[a.province - 1].neighbors.end(), next) ==
            provinces[a.province - 1].neighbors.end()) {
            continue;
        }
        // A blockade or a broken treaty since the order was given: the army stays where it is.
        if (sea_closed(a.country, a.province, next) || border_closed(a.country, a.province, next)) {
            a.order_done = true;
            if (a.country == player_country) add_log("halted:" + a.key + ":" + province(next).key);
            continue;
        }
        const std::int32_t cost = move_cost(a.province, next);
        if (a.move_points_left < cost) continue;
        movement_claims.push_back(strategy::MovementClaim{a.id, next - 1});
        info[a.id] = ClaimInfo{a.id, next, cost};
    }
    if (movement_claims.empty()) {
        stage = SeasonStage::Siege;
        return Status::success();
    }
    PendingPolicy policy;
    strategy::MovementStepReport report = strategy::resolve_movement_step(world, movement_claims, policy);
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
            // P2 (GDD §03): chosen event effects, then the player's queued diplomacy/orders,
            // then AI development, before movement opens in March.
            for (CampaignProvinceState& p : s.provinces) p.spoils = 0;  // too late for plunder
            Status st = s.apply_pending_event();
            if (!st.ok()) return st;
            if (s.politics.enabled && !s.style_of(s.player_country) && s.country(s.player_country).event.chosen >= 0) {
                s.resolve_political_event(s.country(s.player_country), static_cast<std::size_t>(s.country(s.player_country).event.chosen));
            }
            s.apply_pending_orders();
            if (s.ai_develop) s.plan_ai_development();
            s.run_ai_policy();
            s.run_fleets();
            s.stage = SeasonStage::March;
            return Status::success();
        }
        case SeasonStage::March:
            return s.step_march();
        case SeasonStage::Siege:
            if (s.begin_sally() || s.begin_assault()) return Status::success();  // one battle after another, then the count of the sieges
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
            world.hostile[a][b] = a != b && at_war(static_cast<std::uint32_t>(a + 1), static_cast<std::uint32_t>(b + 1));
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
    v.played_on = played_on();
    v.winner_country = winner_country;
    v.end_reason = end_reason;
    static const char* const kStances[] = {"standard", "attack", "hold", "flank", "generals"};
    v.battle_stance = kStances[battle_stance <= 4 ? battle_stance : 0];
    v.battle_orders = !battle_plan.empty();
    v.assaults = assault.enabled;
    v.battle_city = !pending_encounters.empty() && is_assault(pending_encounters.front()) ? pending_encounters.front().area + 1 : 0;
    v.battle_sally = v.battle_city != 0 && is_sally(pending_encounters.front());
    v.season = season;
    v.seasons_total = seasons_total;
    {
        static const char* const kSeasonNames[4] = {"spring", "summer", "autumn", "winter"};
        v.season_name = kSeasonNames[(season - 1) % 4];
        v.year = calendar_year();
        v.teach_gold = politics.generations.enabled ? politics.generations.teach_gold : 0;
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
    std::vector<RealmBudget> budgets;  // realm layer, by country
    std::vector<RealmEffects> effects;
    if (politics.enabled && !pending_event.active) {
        const CampaignCountryState& me = country(player_country);
        if (const PolEvent* pe = politics.event(me.event.key)) {
            v.event.pending = me.event.chosen < 0;
            v.event.event_key = pe->key;
            v.event.title_key = "pol.event." + pe->key;
            v.event.chosen_choice = me.event.chosen;
            v.event.house = me.event.house;
            v.event.person = me.event.person;
            v.event.city = me.event.city;
            for (std::size_t i = 0; i < pe->choices.size(); ++i) {
                v.event.choice_keys.push_back("pol.event." + pe->key + "." + std::to_string(i + 1));
                v.event.choice_available.push_back(outcome_affordable(me, pe->choices[i]));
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
        cv.ai_style = c.ai_style;
        if (characters.enabled) cv.ambition = ambition(c.id);
        if (c.id != player_country) cv.kinship = kinship(c.id, player_country);
        if (const auto it = realm.culture_tradition.find(c.culture); it != realm.culture_tradition.end()) cv.faith = realm.traditions[static_cast<std::size_t>(it->second)];
        cv.original_capital = c.original_capital;
        cv.capital = effective_capital(c.id);
        cv.is_player = c.is_player;
        cv.minor = c.minor;
        if (naval.enabled) {
            cv.ships = c.ships;
            cv.ships_building = c.ships_building;
            cv.ships_left = c.ships_left;
            cv.ship_places = ship_places(c.id);
            cv.ship_yards = ship_yards(c.id);
            cv.sea_power = sea_power(c.id) / 10;
            cv.fleet_task = fleet_task_name(c.fleet_task);
            cv.fleet_target = c.fleet_target;
            cv.blockaded_by = c.blockaded_by;
        }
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
        if (realm.enabled) {
            cv.reform = c.reform;
            cv.reform_points = c.reform_points;
            cv.reforms = c.reforms;
            cv.piety = c.piety;
            cv.rite = c.rite;
            cv.rite_until = c.rite_until;
            const RealmBudget& b = budgets.emplace_back(realm_budget(c.id));
            effects.push_back(country_effects(c.id));
            cv.build_discount = std::min(50, effects.back()[static_cast<int>(RealmEffect::BuildDiscount)]);
            cv.budget.taxes = b.taxes;
            cv.budget.industry = b.industry;
            cv.budget.trade = b.trade;
            cv.budget.administration = b.administration;
            cv.budget.buildings = b.buildings;
            cv.budget.army = b.army;
            cv.budget.gold = b.gold();
            cv.budget.harvest = b.harvest;
            cv.budget.cities = b.cities;
            cv.budget.rations = b.rations;
            cv.budget.grain = b.grain();
            cv.budget.research = b.research;
            cv.budget.influence = b.influence;
            cv.budget.piety = b.piety;
            cv.budget.waste = b.waste;
            cv.budget.goods = b.goods;
            cv.budget.loans = b.loans;
            cv.budget.tribute = b.tribute;
            cv.budget.fleet = b.fleet;
            cv.budget.spoiled = b.spoiled;
            if (const RealmReform* r = realm.reform(c.reform)) cv.reform_cost = reform_cost(c, *r);
        }
        if (politics.enabled) {
            cv.government = c.government;
            cv.concord = c.concord;
            cv.next_election = c.next_election;
            cv.backed_house = c.backed_house;
            cv.games_cost_milli = games_cost(c);
            cv.games_ready = c.games_season == 0 ? 0 : c.games_season + 4;
            for (const CampaignHouse& h : c.houses) {
                cv.houses.emplace_back();
                CampaignHouseView& hv = cv.houses.back();
                hv.key = h.key;
                hv.interest = politics.interests[static_cast<std::size_t>(h.interest)];
                hv.influence = h.influence;
                hv.favour = h.favour;
                hv.plot = h.plot;
                hv.privileges = h.privileges;
                const std::uint32_t index = static_cast<std::uint32_t>(cv.houses.size() - 1);
                hv.gift_milli = gift_cost(c, index);
                hv.loan_milli = h.loan_milli;
                hv.loan_payment_milli = h.loan_payment_milli;
                hv.loan_offer_milli = loan_offer(c, index);
                hv.seat = h.seat;
                hv.claim = house_claim(c, index);
                hv.content = house_content(h);
                hv.fulfilled = h.fulfilled;
                if (h.dreams) {
                    hv.dream = goal_progress(c, h.dream);
                    hv.dream_goal = h.dream.count;
                }
                if (c.is_player) hv.mood = house_mood(c, index);
            }
            auto vote_view = [](const CampaignVote& vote) { return CampaignVoteView{vote.scores, vote.people, vote.yes, vote.no, vote.passes}; };
            for (std::size_t i = 0; i < politics.laws.size(); ++i) {
                CampaignLawView lv;
                lv.key = politics.laws[i].key;
                lv.option = c.laws[i];
                lv.ready = c.law_ready[i];
                for (std::size_t k = 0; c.is_player && k < politics.laws[i].options.size(); ++k) {
                    lv.options.push_back(vote_view(law_vote(c, static_cast<std::int32_t>(i), static_cast<std::int32_t>(k), {})));
                }
                cv.laws.push_back(std::move(lv));
            }
            if (c.bill.law >= 0) {
                cv.bill.law = politics.laws[static_cast<std::size_t>(c.bill.law)].key;
                cv.bill.option = c.bill.option;
                cv.bill.vote_season = c.bill.vote_season;
                cv.bill.persuaded.assign(c.bill.persuaded.begin(), c.bill.persuaded.end());
                cv.bill.vote = vote_view(law_vote(c, c.bill.law, c.bill.option, c.bill.persuaded));
            }
            for (const CampaignPerson& p : people) {
                if (p.country != c.id) continue;
                CampaignPersonView pv;
                pv.id = p.id;
                pv.house = p.house;
                pv.name = p.name;
                pv.target = p.target;
                pv.years = p.age / 4;
                pv.victories = p.victories;
                for (int k = 0; k < kSkillCount; ++k) pv.skills.push_back(skill(p, k));
                pv.trait = p.trait;
                for (const PolTrait* t : traits_of(p)) pv.traits.push_back(t->key);
                pv.office = office_name(p.office);
                pv.parent = p.parent;
                pv.parent_name = p.parent_name;
                pv.minor = minor(p);
                pv.barred = p.barred;
                if (p.teaching >= 0) pv.teaching = skill_name(p.teaching);
                cv.people.push_back(std::move(pv));
            }
            if (const PolGoal* g = politics.demand(c.demand)) {
                cv.demand = CampaignGoalView{c.demand, goal_progress(c, *g), c.demand_goal};
                cv.demand_house = c.demand_house;
                cv.demand_until = c.demand_until;
            }
            for (const std::string& key : c.ambitions) {
                const PolGoal* g = politics.ambition(key);
                if (g) cv.ambitions.push_back(CampaignGoalView{key, goal_progress(c, *g), g->count});
            }
            cv.ambitions_done = c.ambitions_done;
            if (politics.leaders.enabled) {
                cv.authority = c.authority;
                cv.authority_parts = authority_parts(c);
                cv.ruler_army = c.ruler_army;
                cv.ruler_fame = ruler_fame(c.id);
                cv.regent = regency(c.id) ? c.regent : 0;
                cv.heir = heir_of(c);
                cv.heir_named = cv.heir != 0 && cv.heir != natural_heir(c);
                if (cv.heir != 0) {
                    cv.claim = heir_claim(c, cv.heir);
                    cv.claim_grade = claim_grade(cv.claim);
                    cv.claim_parts = claim_parts(c, cv.heir);
                }
                const RealmEffects given = ruler_effects(c);
                for (int k = 0; k < kRealmEffectCount; ++k) {
                    if (given[static_cast<std::size_t>(k)] != 0) cv.ruler_effects.emplace_back(realm_effect_name(k), given[static_cast<std::size_t>(k)]);
                }
            }
        }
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
        pv.build_queued = p.build_type;
        pv.build_left = static_cast<std::int32_t>(p.build_left);
        pv.recruit_queued = p.recruit_unit;
        pv.recruit_left = static_cast<std::int32_t>(p.recruit_left);
        pv.buildings = p.buildings;
        pv.neighbors = p.neighbors;
        if (realm.enabled) {
            for (const std::string& b : p.buildings) pv.levels.push_back(building_level(p, b));
            pv.slots = city_slots(p);
            pv.coast = p.coast;
            pv.prosperity = p.prosperity;
            pv.policy = p.policy;
            pv.policy_season = p.policy_season;
            pv.faith = p.faith;
            pv.prosperity_target = prosperity_target(p, effects[p.owner - 1]);
            pv.loyalty_parts = loyalty_parts(p, effects[p.owner - 1]);
            pv.gold_milli = budgets[p.owner - 1].city_gold[p.id];
            pv.grain_milli = budgets[p.owner - 1].city_grain[p.id];
            if (p.owner == player_country && p.controller == player_country) {
                for (const CampaignUnitType& u : unit_types) {
                    if (!u.needs) continue;
                    const Status can = can_raise(player_country, p, u);
                    if (can.ok()) pv.troops.push_back(u.key);
                    else if (can.error().key != "foreign_troops" && can.error().key != "replaced_by") {
                        pv.troops.push_back(u.key + "|" + can.error().key + "|" + can.error().detail);
                    } else continue;
                    pv.troop_gold.push_back(static_cast<std::int32_t>(recruit_cost(player_country, p, u)));
                    pv.troop_xp.push_back(recruit_experience(player_country, p, u));
                }
            }
        }
        if (assault.enabled) {
            for (const CampaignRegimentState& r : garrison_of(p)) {
                const CampaignUnitType* u = unit(r.unit_key);
                pv.garrison.push_back(CampaignRegimentView{r.id, r.unit_key, r.men, u ? u->men : 0, r.experience});
            }
            pv.works = p.works;
            pv.works_by = p.works_by;
            pv.can_storm = may_storm(player_country, p);
            pv.storm = p.storm;
            pv.can_sally = may_sally(player_country, p);
            pv.sally = p.sally;
            pv.sack_gold = p.spoils == player_country ? static_cast<std::int32_t>(std::max<std::int64_t>(1, sack_gold(p) / 1000)) : 0;
        }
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
        av.move_points_left = stage == SeasonStage::Planning && av.alive ? march_points(a) : a.move_points_left;
        if (const CampaignPerson* leader = politics.leaders.enabled && av.alive ? commander(a.id, a.country) : nullptr) av.commander = leader->id;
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
    for (const CampaignWarState& w : wars) {
        CampaignWarView wv;
        wv.active = w.active;
        wv.a = w.a;
        wv.b = w.b;
        wv.started_season = w.started_season;
        wv.ended_season = w.ended_season;
        wv.truce_until = w.truce_until;
        wv.score = w.score;
        wv.battle_balance = w.battle_balance;
        if (w.active && (w.a == player_country || w.b == player_country)) {
            // Exactly what exec_propose_peace and run_ai_peace will decide by.
            const std::uint32_t enemy = w.a == player_country ? w.b : w.a;
            const PeaceMood m = peace_mood(enemy, player_country);
            wv.ours = true;
            wv.yields = m.sum();
            wv.weariness = m.weariness;
            wv.defeats = m.defeats;
            wv.cities = m.cities;
            wv.strength = m.strength;
            wv.dread = m.dread;
            if (const PolGift* g = gift_of(player_country)) wv.price_pct = g->price_pct;
            const std::int32_t ahead = w.a == enemy ? w.score : -w.score;
            wv.white_peace = ahead < 20 || country(enemy).war_exhaustion >= 5;
            if (ahead > 0 && !ai_styles.empty()) wv.demands = peace_demands(enemy, player_country);
            if (w.demand_season != 0) wv.demand_left = w.demand_season + 2 > season ? w.demand_season + 2 - season : 1;
        }
        v.wars.push_back(wv);
    }
    // Legacy primary war summary: the first war of the player (active preferred), player perspective.
    {
        CampaignWarView legacy;
        bool found = false;
        for (const CampaignWarState& w : wars) {
            if (w.a != player_country && w.b != player_country) continue;
            const bool active = w.active;
            if (!found || active) {
                legacy.active = w.active;
                legacy.a = w.a;
                legacy.b = w.b;
                legacy.started_season = w.started_season;
                legacy.ended_season = w.ended_season;
                legacy.truce_until = w.truce_until;
                legacy.score = w.a == player_country ? w.score : -w.score;
                legacy.battle_balance = w.a == player_country ? w.battle_balance : -w.battle_balance;
                found = true;
                if (active) break;
            }
        }
        v.war = legacy;
    }
    for (std::uint32_t a = 1; a <= countries.size(); ++a) {
        for (std::uint32_t b = a + 1; b <= countries.size(); ++b) {
            CampaignRelationView rv;
            rv.a = a;
            rv.b = b;
            rv.value = relation_value(a, b);
            v.relations.push_back(rv);
        }
    }
    for (const auto& pr : alliances) {
        v.alliances.push_back(CampaignAllianceView{pr.first, pr.second});
    }
    if (diplomacy.enabled) {
        v.diplomacy = true;
        v.coalition_from = diplomacy.coalition_from;
        v.gift_milli = country_gift(player_country);
        for (const CampaignPact& p : pacts) v.pacts.push_back(CampaignPactView{p.a, p.b, p.until_season});
        for (const CampaignGuarantee& g : guarantees) v.guarantees.push_back(CampaignGuaranteeView{g.by, g.of, g.until_season});
        for (const CampaignPact& p : passages) v.passages.push_back(CampaignPactView{p.a, p.b, p.until_season});
        v.passage = diplomacy.passage_seasons > 0;
        v.call_ally = diplomacy.call_influence > 0;
        for (CampaignCountryView& c : v.countries) {
            c.overlord = country(c.id).overlord;
            c.coalition = country(c.id).coalition;
            c.fears_us = fear(c.id, player_country);
            c.feared = fear(player_country, c.id);
            c.peace_gold_milli = peace_gold(c.id);
        }
    }
    for (const CampaignTradeState& tr : trades) {
        CampaignTradeView tv;
        tv.buyer = tr.buyer;
        tv.seller = tr.seller;
        tv.gold_per_season_milli = tr.gold_per_season_milli;
        tv.start_season = tr.start_season;
        tv.end_season = tr.end_season;
        tv.active = tr.active;
        tv.paid = tr.paid;
        tv.last_paid_season = tr.last_paid_season;
        tv.blocked_seasons = tr.blocked_seasons;
        v.trades.push_back(tv);
    }
    for (const CampaignClaimState& c : claims) {
        CampaignClaimView cv;
        cv.country = c.country;
        cv.province = c.province;
        cv.active_from_season = c.active_from_season;
        cv.until_season = c.until_season;
        cv.active_now = season >= c.active_from_season && season < c.until_season;
        v.claims.push_back(cv);
    }
    if (realm.market) {
        for (std::size_t g = 0; g < realm.goods.size(); ++g) {
            CampaignMarketView m;
            m.goods = realm.goods[g].first;
            m.price = prices[g];
            m.target = price_target(g);
            m.shock = market_shock(g, season);
            m.price_milli = realm.goods_price[g] * prices[g] / 100;
            for (const CampaignProvinceState& p : provinces) {
                if (p.goods == m.goods) m.output += goods_output(p);
            }
            m.leader = market_leader(g, m.share);
            m.monopoly = m.share >= realm.monopoly_share;
            v.market.push_back(std::move(m));
        }
        const std::int32_t trade = effects[player_country - 1][static_cast<int>(RealmEffect::Trade)];
        for (CampaignCountryView& c : v.countries) {
            if (c.id != player_country && !c.eliminated) c.trade_value_milli = trade_gain(player_country, c.id, trade);
        }
    }
    if (naval.enabled) {
        v.naval = true;
        v.ship_gold_milli = naval.ship_gold_milli;
        v.ship_upkeep_milli = naval.ship_upkeep_milli;
        v.ship_seasons = naval.ship_seasons;
        for (const auto& [a, b] : naval.lanes) {
            if (sea_closed(player_country, a, b)) v.closed_lanes.emplace_back(a, b);
        }
    }
    v.log = log;
    v.pending_orders = pending_order_labels();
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
        if (characters.enabled) {
            str(c.ai_style);
            boolean(c.minor);
        }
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
    // Legacy primary war projection (keeps the stage-4 checksum for single-war scenarios).
    const CampaignWarState* lw = nullptr;
    for (const CampaignWarState& w : wars) {
        if (w.a != player_country && w.b != player_country) continue;
        if (!lw || w.active) {
            lw = &w;
            if (w.active) break;
        }
    }
    boolean(lw ? lw->active : false);
    u32(lw ? lw->started_season : 0);
    u32(lw ? lw->ended_season : 0);
    u32(lw ? lw->truce_until : 0);
    i32(lw ? (lw->a == player_country ? lw->score : -lw->score) : 0);
    i32(lw ? (lw->a == player_country ? lw->battle_balance : -lw->battle_balance) : 0);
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
    bool extended = ai_develop || wars.size() != 1 || !base_relations.empty() || !relation_effects.empty() ||
                    !alliances.empty() || !trades.empty() || !claims.empty() || !last_embassy.empty() ||
                    victory.mode == "glory" || !pending_orders.empty();
    if (!extended) {
        for (const CampaignProvinceState& p : provinces) {
            if (!p.build_type.empty() || !p.recruit_unit.empty() || p.build_left != 0 || p.recruit_left != 0) extended = true;
        }
    }
    if (extended) {
        u32(1);  // extended section marker
        u32(static_cast<std::uint32_t>(wars.size()));
        for (const CampaignWarState& w : wars) {
            u32(w.a); u32(w.b); boolean(w.active); u32(w.started_season); u32(w.ended_season);
            u32(w.truce_until); i32(w.score); i32(w.battle_balance);
        }
        u32(static_cast<std::uint32_t>(relation_effects.size()));
        for (const CampaignRelationEffect& e : relation_effects) {
            u32(e.a); u32(e.b); i32(e.value); u32(e.start_season); u32(e.until_season); str(e.kind);
        }
        u32(static_cast<std::uint32_t>(alliances.size()));
        for (const auto& pr : alliances) { u32(pr.first); u32(pr.second); }
        u32(static_cast<std::uint32_t>(trades.size()));
        for (const CampaignTradeState& t : trades) {
            u32(t.buyer); u32(t.seller); i64(t.gold_per_season_milli); u32(t.start_season); u32(t.end_season);
            boolean(t.active); boolean(t.paid); u32(t.last_paid_season); i32(t.blocked_seasons);
        }
        u32(static_cast<std::uint32_t>(claims.size()));
        for (const CampaignClaimState& c : claims) {
            u32(c.country); u32(c.province); u32(c.started_season); u32(c.active_from_season); u32(c.until_season);
        }
        for (const CampaignProvinceState& p : provinces) {
            str(p.build_type); u32(p.build_left); str(p.recruit_unit); u32(p.recruit_left); u32(p.recruit_country);
            i64(p.recruit_cost_gold_milli);
            u32(static_cast<std::uint32_t>(p.buildings.size()));
            for (const std::string& b : p.buildings) str(b);
            boolean(p.has_walls); i32(p.max_resilience);
        }
        u32(static_cast<std::uint32_t>(base_relations.size()));
        for (const auto& kv : base_relations) { u32(kv.first.first); u32(kv.first.second); i32(kv.second); }
        u32(static_cast<std::uint32_t>(last_embassy.size()));
        for (const auto& kv : last_embassy) { u32(kv.first.first); u32(kv.first.second); u32(kv.second); }
        u32(next_army_id); u32(next_regiment_id); boolean(ai_develop);
        for (const CampaignCountryState& c : countries) i32(c.early_victory_streak);
        u32(static_cast<std::uint32_t>(pending_orders.size()));
        for (const CampaignPendingOrder& d : pending_orders) {
            u32(static_cast<std::uint32_t>(d.kind));
            u32(d.province);
            u32(d.enemy);
            str(d.text);
            i32(d.number);
            boolean(d.cede);
        }
    }
    // Only a chosen tactic enters the checksum, so default battles keep their pinned values.
    if (battle_stance != 0) {
        u32(0x5354414eU);
        u32(battle_stance);
    }
    if (!battle_plan.empty()) {
        u32(0x504c414eU);
        str(battle_plan);
    }
    if (assault.enabled) {
        u32(0x53544f52U);
        for (const CampaignProvinceState& p : provinces) {
            i32(p.works);
            u32(p.works_by);
            i32(p.garrison_pct);
            boolean(p.storm);
            boolean(p.stormed);
            boolean(p.sally);
            boolean(p.sallied);
            u32(p.spoils);
        }
    }
    if (realm.enabled) {
        u32(0x5245414cU);
        for (const CampaignCountryState& c : countries) {
            str(c.reform);
            i32(c.reform_points);
            u32(static_cast<std::uint32_t>(c.reforms.size()));
            for (const std::string& r : c.reforms) str(r);
            i32(c.piety);
            str(c.rite);
            u32(c.rite_until);
        }
        for (const CampaignProvinceState& p : provinces) {
            for (const std::string& b : p.buildings) i32(building_level(p, b));
            i64(p.build_cost_milli);
            i32(p.prosperity);
            i32(p.policy);
            u32(p.policy_season);
            i32(p.unrest);
            for (std::int32_t f : p.faith) i32(f);
        }
    }
    if (politics.enabled) {
        u32(0x504f4c49U);
        u32(next_person_id);
        for (const CampaignCountryState& c : countries) {
            i32(c.concord);
            boolean(c.has_ruler);
            u32(c.ruling_house);
            u32(c.next_election);
            i32(c.backed_house);
            i32(c.victories);
            u32(c.games_season);
            str(c.demand);
            u32(c.demand_house);
            i32(c.demand_goal);
            u32(c.demand_until);
            for (const std::string& a : c.ambitions) str(a);
            for (const std::string& a : c.ambitions_done) str(a);
            str(c.event.key);
            u32(c.event.house);
            u32(c.event.person);
            u32(c.event.city);
            i32(c.event.chosen);
            for (const auto& kv : c.event_ready) { str(kv.first); u32(kv.second); }
            for (const CampaignHouse& house : c.houses) {
                i32(house.influence);
                i32(house.favour);
                i32(house.plot);
                for (const std::string& p : house.privileges) str(p);
            }
        }
        for (const CampaignPerson& p : people) {
            u32(p.id); u32(p.country); u32(p.house); u32(p.name); i32(p.age);
            for (std::int32_t s : p.skills) i32(s);
            str(p.trait);
            u32(static_cast<std::uint32_t>(p.office));
            u32(p.target);
            i32(p.victories);
        }
    }
    for (const CampaignCountryState& c : countries) {
        for (const CampaignHouse& house : c.houses) {
            if (house.fulfilled) u32(0x44524d00U + house.seat);  // nothing of it in the sums of older campaigns
        }
    }
    if (politics.generations.enabled) {
        u32(0x47454e45U);
        for (const CampaignCountryState& c : countries) { u32(c.named_heir); u32(c.regent); }
        for (const CampaignPerson& p : people) { u32(p.parent); u32(p.parent_name); boolean(p.barred); i32(p.teaching); }
    }
    if (politics.leaders.enabled) {
        u32(0x4c454144U);
        for (const CampaignCountryState& c : countries) { i32(c.authority); u32(c.ruler_army); }
        for (const CampaignPerson& p : people) {
            u32(static_cast<std::uint32_t>(p.earned.size()));
            for (const std::string& t : p.earned) str(t);
        }
        for (const auto& kv : merc_ready) { str(kv.first); u32(kv.second); }
    }
    for (const CampaignWarState& w : wars) {
        if (w.demand_season == 0) continue;
        u32(0x44454d41U);
        u32(w.a);
        u32(w.b);
        u32(w.demand_season);
    }
    if (realm.market) {
        u32(0x4d41524bU);
        for (std::int32_t price : prices) i32(price);
    }
    if (!politics.laws.empty() || politics.loan_base > 0) {
        u32(0x4c415753U);
        for (const CampaignCountryState& c : countries) {
            for (std::size_t i = 0; i < c.laws.size(); ++i) { i32(c.laws[i]); u32(c.law_ready[i]); }
            i32(c.bill.law);
            i32(c.bill.option);
            u32(c.bill.vote_season);
            for (std::uint8_t p : c.bill.persuaded) u32(p);
            str(c.chain_event);
            u32(c.chain_season);
            u32(c.chain_house);
            u32(c.chain_person);
            u32(c.chain_city);
            for (const CampaignHouse& house : c.houses) { i64(house.loan_milli); i64(house.loan_payment_milli); }
        }
    }
    if (diplomacy.enabled) {
        u32(0x4449504cU);
        for (std::int32_t t : threat) i32(t);
        for (const CampaignCountryState& c : countries) { u32(c.overlord); u32(c.vassal_since); u32(c.coalition); }
        u32(static_cast<std::uint32_t>(pacts.size()));
        for (const CampaignPact& p : pacts) { u32(p.a); u32(p.b); u32(p.until_season); }
        u32(static_cast<std::uint32_t>(guarantees.size()));
        for (const CampaignGuarantee& g : guarantees) { u32(g.by); u32(g.of); u32(g.until_season); }
        if (diplomacy.passage_seasons > 0) {
            u32(static_cast<std::uint32_t>(passages.size()));
            for (const CampaignPact& p : passages) { u32(p.a); u32(p.b); u32(p.until_season); }
        }
    }
    if (naval.enabled) {
        u32(0x53454131U);
        for (const CampaignCountryState& c : countries) {
            i32(c.ships);
            i32(c.ships_building);
            u32(c.ships_left);
            u32(static_cast<std::uint32_t>(c.fleet_task));
            u32(c.fleet_target);
            u32(c.blockaded_by);
        }
    }
    if (politics.schism.cities > 0) {
        u32(0x53434849U);
        for (const CampaignCountryState& c : countries) {
            u32(c.original_capital);
            str(c.culture);
            boolean(c.contested);
        }
    }
    return h.value();
}

}  // namespace sim::imperium
