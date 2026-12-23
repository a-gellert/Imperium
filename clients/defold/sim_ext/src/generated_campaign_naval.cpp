// The sea (scenario block "naval"): squadrons, their one task a season, battles at sea, blockades and
// raids, crossings that a stronger fleet closes. Without the block nothing here runs.
//
// A country keeps one fleet and gives it one task: guard its own shores, blockade an enemy or raid him.
// The fleets sail at the end of P2, so a blockade is in force for the marches of the same season.

#include <algorithm>
#include <string>
#include <vector>

#include "campaign/campaign_internal.hpp"
#include "foundation/rng.hpp"

namespace sim::imperium {

using foundation::ErrorCode;
using foundation::Rng;
using foundation::RngTask;
using foundation::Status;
using i64 = std::int64_t;
using u32 = std::uint32_t;

namespace {

constexpr u32 kSeaStream = 12000;

Status nerr(ErrorCode code, const std::string& field, const std::string& key, const std::string& detail = {}) {
    return Status::err(foundation::make_error(code, field, key, detail));
}

}  // namespace

const char* fleet_task_name(FleetTask t) {
    static const char* const kNames[] = {"guard", "blockade", "raid"};
    return kNames[static_cast<int>(t)];
}

bool fleet_task_from(const std::string& name, FleetTask& out) {
    for (int i = 0; i <= static_cast<int>(FleetTask::Raid); ++i) {
        if (name != fleet_task_name(static_cast<FleetTask>(i))) continue;
        out = static_cast<FleetTask>(i);
        return true;
    }
    return false;
}

// How many squadrons the harbours can keep: every city on the coast a little, a port more with each level.
std::int32_t Campaign::Impl::ship_places(u32 cid) const {
    if (!naval.enabled) return 0;
    std::int32_t n = 0;
    for (const CampaignProvinceState& p : provinces) {
        if (p.owner != cid || p.controller != cid || !p.coast) continue;
        n += naval.per_coast + naval.per_port * building_level(p, "port");
    }
    return n;
}

std::int32_t Campaign::Impl::ship_yards(u32 cid) const {
    std::int32_t n = 0;
    for (const CampaignProvinceState& p : provinces) {
        if (p.owner == cid && p.controller == cid && p.coast && !p.besieged && building_level(p, "port") > 0) ++n;
    }
    return n;
}

// Strength at sea: squadrons, the skill of a seafaring people and what its reforms teach.
i64 Campaign::Impl::sea_power(u32 cid) const {
    if (!naval.enabled) return 0;
    const CampaignCountryState& c = country(cid);
    i64 pct = 100;
    const auto people = naval.cultures.find(c.culture);
    if (people != naval.cultures.end()) pct += people->second;
    for (const auto& [reform, bonus] : naval.reforms) {
        if (std::find(c.reforms.begin(), c.reforms.end(), reform) != c.reforms.end()) pct += bonus;
    }
    return static_cast<i64>(c.ships) * pct;
}

bool Campaign::Impl::sea_lane(u32 from, u32 to) const {
    return naval.enabled && naval.lanes.count({std::min(from, to), std::max(from, to)}) != 0;
}

// An army does not put to sea when its own harbours are blockaded, nor land where a much stronger fleet waits.
bool Campaign::Impl::sea_closed(u32 cid, u32 from, u32 to) const {
    if (!sea_lane(from, to)) return false;
    if (country(cid).blockaded_by != 0) return true;
    const i64 own = sea_power(cid);
    for (u32 pid : {from, to}) {
        const u32 holder = province(pid).controller;
        if (at_war(cid, holder) && sea_power(holder) > 0 && sea_power(holder) * 100 >= own * naval.landing_ratio) return true;
    }
    return false;
}

// --- the season at sea (end of P2) ---

// Losses are shares of the fleet: the beaten one is broken, the winner is not unhurt.
void Campaign::Impl::sea_battle(u32 attacker, u32 defender, Rng& rng) {
    CampaignCountryState& a = country(attacker);
    CampaignCountryState& d = country(defender);
    const i64 pa = sea_power(attacker) * (85 + static_cast<i64>(rng.bounded(31)));
    const i64 pd = sea_power(defender) * (85 + static_cast<i64>(rng.bounded(31))) * (100 + (d.fleet_task == FleetTask::Guard ? naval.guard_pct : 0)) / 100;
    const bool wins = pa > pd;
    CampaignCountryState& w = wins ? a : d;
    CampaignCountryState& l = wins ? d : a;
    const std::int32_t lost = std::min(l.ships, std::max(1, (l.ships * naval.loss_pct + 99) / 100));
    const i64 strong = std::max<i64>(1, std::max(pa, pd)), weak = std::min(pa, pd);
    const std::int32_t paid = std::min(w.ships - 1, static_cast<std::int32_t>(w.ships * naval.loss_pct * weak / strong / 200));
    l.ships -= lost;
    w.ships -= std::max(0, paid);
    add_log("sea_battle:" + w.key + ":" + l.key + ":" + std::to_string(std::max(0, paid)) + ":" + std::to_string(lost));
    award_glory(w.id, naval.battle_glory, "sea_battle", l.original_capital);
    apply_war_points(a.id, d.id, w.id, naval.war_points, true);
    change_authority(w.id, 2, "victory");
    change_authority(l.id, -2, "defeat");
}

void Campaign::Impl::run_fleets() {
    if (!naval.enabled) return;
    std::vector<u32> before;
    for (CampaignCountryState& c : countries) {
        before.push_back(c.blockaded_by);
        c.blockaded_by = 0;
        if (c.eliminated) {
            c.ships = c.ships_building = 0;
            c.ships_left = 0;
        }
        if (c.ships_building > 0 && --c.ships_left == 0) {
            c.ships += c.ships_building;
            add_house_log(c.id, "ships_ready:" + c.key + ":" + std::to_string(c.ships_building));
            c.ships_building = 0;
        }
        // Without harbours or pay the ships rot on the shore.
        if (c.ships > ship_places(c.id) || (c.crisis && c.ships > 0)) {
            c.ships -= 1;
            add_house_log(c.id, "ships_lost:" + c.key + ":1");
        }
        const bool target = c.fleet_target != 0 && at_war(c.id, c.fleet_target) && !country(c.fleet_target).eliminated && ship_places(c.fleet_target) > 0;
        if (c.fleet_task != FleetTask::Guard && (!target || c.ships == 0)) {
            c.fleet_task = FleetTask::Guard;
            c.fleet_target = 0;
        }
    }
    Rng rng = Rng::derive(seed, RngTask::Ai, season, kSeaStream);
    std::set<std::pair<u32, u32>> met;
    for (CampaignCountryState& c : countries) {
        if (c.eliminated || c.fleet_task == FleetTask::Guard) continue;
        // Who comes out to meet it: the enemy himself and those who fight beside him.
        std::vector<u32> foes{c.fleet_target};
        for (const CampaignCountryState& e : countries) {
            if (e.id != c.fleet_target && at_war(c.id, e.id) && allied(e.id, c.fleet_target)) foes.push_back(e.id);
        }
        for (u32 foe : foes) {
            const CampaignCountryState& f = country(foe);
            if (c.ships == 0) break;
            if (f.ships == 0 || met.count({std::min(c.id, foe), std::max(c.id, foe)}) != 0) continue;
            const bool ours = foe == c.fleet_target;
            if (!ours && f.fleet_task != FleetTask::Guard) continue;  // an ally busy elsewhere does not help
            const i64 share = sea_power(foe) * 100 / std::max<i64>(1, sea_power(c.id));
            // Ships in harbour come out when there is a chance; a raider has to be caught first.
            if (share < naval.sortie_pct && !(f.fleet_task != FleetTask::Guard && f.fleet_target == c.id)) continue;
            if (c.fleet_task == FleetTask::Raid && rng.bounded(100) >= static_cast<u32>(f.fleet_task == FleetTask::Guard ? naval.catch_pct : naval.catch_pct / 3)) continue;
            met.insert({std::min(c.id, foe), std::max(c.id, foe)});
            sea_battle(c.id, foe, rng);
        }
    }
    for (CampaignCountryState& c : countries) {
        if (c.eliminated || c.ships == 0 || c.fleet_task == FleetTask::Guard) continue;
        CampaignCountryState& t = country(c.fleet_target);
        if (c.fleet_task == FleetTask::Blockade) {
            if (sea_power(c.id) * 100 < std::max<i64>(1, sea_power(t.id)) * naval.control_ratio) continue;
            if (t.blockaded_by != 0 && sea_power(t.blockaded_by) >= sea_power(c.id)) continue;
            t.blockaded_by = c.id;
            continue;
        }
        const i64 have = std::max<i64>(0, ledger.balance(t.gold_account));
        const i64 loot = std::min<i64>(have / 5, static_cast<i64>(c.ships) * naval.raid_gold_milli) / 1000 * 1000;
        if (loot <= 0) continue;
        (void)ledger.post(strategy::Currency::Gold, t.gold_account, c.gold_account, loot, "sea_raid", season);
        add_log("sea_raid:" + c.key + ":" + t.key + ":" + std::to_string(loot / 1000));
    }
    for (const CampaignCountryState& c : countries) {
        if (c.blockaded_by == 0) continue;
        apply_war_points(c.id, c.blockaded_by, c.blockaded_by, 1, false);
        if (before[c.id - 1] != c.blockaded_by) add_log("blockade:" + country(c.blockaded_by).key + ":" + c.key);
    }
}

// --- orders ---

Status Campaign::Impl::exec_build_ships(u32 actor, std::int32_t count) {
    if (!naval.enabled) return nerr(ErrorCode::InvalidArgument, "kind", "naval_disabled");
    CampaignCountryState& c = country(actor);
    if (c.crisis) return nerr(ErrorCode::InvalidArgument, "kind", "crisis_blocks_orders");
    const std::int32_t yards = ship_yards(actor);
    if (yards == 0) return nerr(ErrorCode::InvalidArgument, "count", "no_port");
    if (c.ships_building > 0) return nerr(ErrorCode::InvalidArgument, "count", "yards_busy", std::to_string(c.ships_left));
    if (count < 1 || count > yards * 2) return nerr(ErrorCode::InvalidArgument, "count", "too_many_ships", std::to_string(yards * 2));
    if (c.ships + count > ship_places(actor)) return nerr(ErrorCode::InvalidArgument, "count", "harbours_full", std::to_string(ship_places(actor)));
    const i64 cost = naval.ship_gold_milli * count;
    if (ledger.balance(c.gold_account) < cost) return nerr(ErrorCode::InsufficientResource, "gold", "insufficient_gold", "ships");
    (void)ledger.post(strategy::Currency::Gold, c.gold_account, ledger.system_account(strategy::Currency::Gold), cost, "ships", season);
    c.ships_building = count;
    c.ships_left = naval.ship_seasons;
    add_house_log(c.id, "ships_ordered:" + c.key + ":" + std::to_string(count));
    return Status::success();
}

Status Campaign::Impl::exec_scrap_ships(u32 actor, std::int32_t count) {
    if (!naval.enabled) return nerr(ErrorCode::InvalidArgument, "kind", "naval_disabled");
    CampaignCountryState& c = country(actor);
    if (count < 1 || count > c.ships) return nerr(ErrorCode::InvalidArgument, "count", "no_ships", std::to_string(c.ships));
    c.ships -= count;
    add_house_log(c.id, "ships_lost:" + c.key + ":" + std::to_string(count));
    return Status::success();
}

Status Campaign::Impl::exec_fleet_task(u32 actor, const std::string& task, u32 target) {
    if (!naval.enabled) return nerr(ErrorCode::InvalidArgument, "kind", "naval_disabled");
    CampaignCountryState& c = country(actor);
    FleetTask t = FleetTask::Guard;
    if (!fleet_task_from(task, t)) return nerr(ErrorCode::InvalidArgument, "task", "unknown_action", task);
    if (t != FleetTask::Guard) {
        if (target == 0 || target > countries.size() || target == actor) return nerr(ErrorCode::InvalidReference, "enemy", "unknown_country", std::to_string(target));
        if (c.ships == 0) return nerr(ErrorCode::InvalidArgument, "count", "no_ships", "0");
        if (!at_war(actor, target)) return nerr(ErrorCode::InvalidArgument, "enemy", "not_at_war", std::to_string(target));
        if (ship_places(target) == 0) return nerr(ErrorCode::InvalidArgument, "enemy", "no_coast", std::to_string(target));
    }
    c.fleet_task = t;
    c.fleet_target = t == FleetTask::Guard ? 0 : target;
    return Status::success();
}

// --- AI ---

void Campaign::Impl::run_ai_fleet(u32 cid, const CampaignAiStyle& style) {
    if (!naval.enabled) return;
    CampaignCountryState& c = country(cid);
    const std::int32_t places = ship_places(cid);
    // The strongest enemy at sea decides both the size of the fleet and its task.
    u32 foe = 0;
    for (u32 e : enemies_of(cid)) {
        if (ship_places(e) > 0 && (foe == 0 || sea_power(e) > sea_power(foe))) foe = e;
    }
    std::int32_t wanted = places * style.fleet / 100;
    if (foe != 0 && sea_power(foe) > sea_power(cid)) wanted = places * std::min(100, style.fleet + 30) / 100;
    if (c.ships + c.ships_building < wanted && c.ships_building == 0 && !c.crisis) {
        const i64 spare = ledger.balance(c.gold_account) - style.gold_reserve * 1000LL - naval.ship_gold_milli;
        const i64 fits = spare <= 0 || gold_net_milli(cid) < 2 * naval.ship_upkeep_milli ? 0 : std::min<i64>(2, 1 + spare / (4 * naval.ship_gold_milli));
        const std::int32_t n = std::min({wanted - c.ships, ship_yards(cid) * 2, static_cast<std::int32_t>(fits)});
        if (n > 0) (void)exec_build_ships(cid, n);
    }
    c.fleet_task = FleetTask::Guard;
    c.fleet_target = 0;
    if (c.ships == 0) return;
    const i64 own = sea_power(cid);
    u32 prey = 0;
    for (u32 e : enemies_of(cid)) {
        if (ship_places(e) == 0) continue;
        if (own * 100 >= sea_power(e) * naval.control_ratio && (prey == 0 || ship_places(e) > ship_places(prey))) prey = e;
    }
    if (prey != 0) (void)exec_fleet_task(cid, "blockade", prey);
    else if (foe != 0 && style.fleet_raids && own * 100 >= sea_power(foe) * 30) (void)exec_fleet_task(cid, "raid", foe);
}

}  // namespace sim::imperium
