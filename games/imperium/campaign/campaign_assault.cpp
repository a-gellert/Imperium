// Assaults on cities (scenario block "assault"). While an army stands under the walls it builds ladders and
// a ram, later towers. The player decides when to storm; his own cities are stormed by the AI. The battle
// is fought at the wall by the garrison: citizens under arms, no army on the map. Between two countries of
// the AI cities fall by the old count of the siege (run_siege).

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#include "campaign/campaign_internal.hpp"

namespace sim::imperium {

using foundation::ErrorCode;
using foundation::make_error;
using foundation::Status;
using namespace sim::tactics;
using sim::math::Vec2;

namespace {
constexpr std::uint64_t kGarrisonToken = 0xF0000000ULL;  // regiments of the campaign never come this far
constexpr std::int32_t kMostWorks = 3;
}  // namespace

// Citizens under arms: more of them in a great city and behind great walls, fewer when it starves.
std::vector<CampaignRegimentState> Campaign::Impl::garrison_of(const CampaignProvinceState& p) const {
    std::vector<CampaignRegimentState> out;
    if (!assault.enabled) return out;
    const std::int32_t walls = std::max(0, (p.max_resilience - 2) / 2);
    const std::int32_t n = std::max(1, std::min(assault.most, assault.base + p.population / std::max(1, assault.people) + walls / 2));
    const std::int32_t fed = 60 + 40 * std::max(0, p.resilience) / std::max(1, p.max_resilience);
    for (std::int32_t i = 0; i < n; ++i) {
        const std::string& key = i % 3 == 1 ? assault.missiles : assault.foot;
        const CampaignUnitType* u = unit(key);
        if (!u) continue;
        CampaignRegimentState r;
        r.id = static_cast<std::uint32_t>(kGarrisonToken + p.id * 16 + static_cast<std::uint32_t>(i) + 1);
        r.unit_key = key;
        r.men = std::max(1, u->men * fed / 100 * p.garrison_pct / 100);
        r.experience = std::min(100, 15 * walls);
        out.push_back(std::move(r));
    }
    return out;
}

bool Campaign::Impl::is_assault(const strategy::EncounterRequest& req) const { return req.defender_lead == 0; }

bool Campaign::Impl::may_storm(std::uint32_t cid, const CampaignProvinceState& p, std::vector<std::uint32_t>* who) const {
    if (!assault.enabled || p.controller == cid || !at_war(cid, p.controller) || p.works < 1 || p.works_by != cid) return false;
    bool any = false;
    for (const CampaignArmyState& a : armies) {
        if (a.province != p.id || !army_alive_check(a)) continue;
        if (a.country == p.controller) return false;  // first the army that defends the city
        if (a.country != cid || a.retreated_this_season) continue;
        any = true;
        if (who) who->push_back(a.id);
    }
    return any;
}

// Would the general of the AI rather storm than wait? Only against the player, and only with a clear advantage.
bool Campaign::Impl::ai_storms(std::uint32_t cid, const CampaignProvinceState& p, const std::vector<std::uint32_t>& who) const {
    if (assault.ai_ratio <= 0 || p.controller != player_country || cid == player_country || autoplay || p.resilience <= 2) return false;
    std::int64_t mine = 0, his = 0;
    for (std::uint32_t id : who) mine += army_strength(*army(id));
    for (const CampaignRegimentState& r : garrison_of(p)) {
        const CampaignUnitType* u = unit(r.unit_key);
        his += static_cast<std::int64_t>(r.men) * (u->attack_milli + u->defense_milli);
    }
    return mine * 100 >= his * (assault.ai_ratio + 20 * std::max(0, (p.max_resilience - 2) / 2));
}

// The next city to be stormed this turn becomes an encounter; false when there is none.
bool Campaign::Impl::begin_assault() {
    if (!assault.enabled) return false;
    for (CampaignProvinceState& p : provinces) {
        if (p.stormed || p.works < 1) continue;
        std::vector<std::uint32_t> who;
        const std::uint32_t by = p.works_by;
        if (!may_storm(by, p, &who)) continue;
        if (by == player_country && !autoplay ? !p.storm : !ai_storms(by, p, who)) continue;
        p.stormed = true;
        strategy::EncounterRequest req;
        req.encounter_id = world.next_encounter_id++;
        req.area = p.id - 1;
        req.defender_was_present = true;
        req.attacker_country = by - 1;
        req.defender_country = p.controller - 1;
        std::sort(who.begin(), who.end(), [&](std::uint32_t a, std::uint32_t b) {
            const std::int64_t x = army_strength(*army(a)), y = army_strength(*army(b));
            return x != y ? x > y : a < b;
        });
        req.attacker_lead = who.front();
        for (std::size_t i = 1; i < who.size() && i < 32; ++i) req.attacker_allies.push_back(who[i]);
        pending_encounters.push_back(std::move(req));
        return true;
    }
    return false;
}

// The field, the wall and the places of both sides. The plans come from build_battle in its usual rows.
void Campaign::Impl::set_the_walls(const strategy::EncounterRequest& req, CampaignBattle& battle) const {
    const CampaignProvinceState& p = province(req.area + 1);
    const std::int64_t level = std::max(0, (p.max_resilience - 2) / 2);
    WallSpec& w = battle.spec.field.wall;
    w.enabled = true;
    w.ram = w.ladders = p.works >= 1;
    w.gate_hp = (assault.gate_work + assault.gate_step * level) * 1000;
    w.section_hp = assault.wall_work + assault.wall_step * level;
    w.tower_power_milli = p.has_walls || level > 0 ? assault.tower_power_milli + assault.tower_step_milli * level : 0;
    battle.spec.max_ticks = kMaxAssaultTicks;

    auto spec_of = [&](std::uint64_t token) -> RegimentSpec& {
        return *std::find_if(battle.spec.regiments.begin(), battle.spec.regiments.end(), [&](const RegimentSpec& r) { return r.token == token; });
    };
    const std::int64_t mid = w.y_mm, inside = w.y_mm + w.half_thickness_mm;
    // Attackers: marksmen and engines in front, foot behind them, horse in the rear.
    std::vector<RegimentPlan*> foot, engines, shots, horse;
    for (RegimentPlan& rp : battle.plan_a.regiments) {
        const std::uint32_t t = spec_of(rp.token).traits;
        if (t & kTraitArtillery) engines.push_back(&rp);
        else if (t & kTraitCavalry) horse.push_back(&rp);
        else if (t & kTraitRanged) shots.push_back(&rp);
        else foot.push_back(&rp);
    }
    static const std::int64_t kMiddleOut[] = {180000, 134000, 226000, 88000, 272000, 42000, 318000};
    auto place = [&](RegimentPlan& rp, std::int64_t x, std::int64_t y, OrderType order) {
        rp.pos = Vec2{x, y};
        rp.ranks = Ranks::Normal;
        rp.order = OrderSpec{};
        rp.order.type = order;
    };
    std::vector<std::int64_t> front(std::begin(kMiddleOut), std::end(kMiddleOut)), middle = front, rear = front;
    auto take = [](std::vector<std::int64_t>& row, std::int64_t want) {
        auto best = row.begin();
        for (auto it = row.begin(); it != row.end(); ++it) if (std::llabs(*it - want) < std::llabs(*best - want)) best = it;
        const std::int64_t x = *best;
        row.erase(best);
        return x;
    };
    std::vector<std::pair<std::vector<std::int64_t>*, std::int64_t>> rows = {{&front, 54000}, {&middle, 40000}, {&rear, 26000}};
    auto draw_up = [&](std::vector<RegimentPlan*>& all, std::size_t from, OrderType order) {
        for (RegimentPlan* rp : all) {
            for (std::size_t k = 0; k < rows.size(); ++k) {
                auto& row = rows[(from + k) % rows.size()];
                if (row.first->empty()) continue;
                place(*rp, take(*row.first, 180000), row.second, order);
                break;
            }
        }
    };
    for (RegimentPlan* rp : engines) {
        place(*rp, take(front, 108000), 54000, OrderType::Flank);
        rp->order.waypoints = {Vec2{108000, mid}};
    }
    draw_up(shots, 0, OrderType::Skirmish);
    // The heaviest foot goes with the towers.
    auto weight = [&](const RegimentPlan* rp) {
        const RegimentSpec& r = spec_of(rp->token);
        return static_cast<std::int64_t>(r.men) * (r.attack_milli + r.defense_milli + r.armour_milli);
    };
    std::sort(foot.begin(), foot.end(), [&](const RegimentPlan* a, const RegimentPlan* b) {
        const std::int64_t x = weight(a), y = weight(b);
        return x != y ? x > y : a->token < b->token;
    });
    draw_up(foot, 1, OrderType::Advance);
    std::int32_t towers = std::max(0, p.works - 1);
    for (RegimentPlan* rp : foot) {
        RegimentSpec& r = spec_of(rp->token);
        if (towers <= 0) break;
        if (rp == foot.front() && foot.size() > 1) continue;  // the best regiment has the ram
        if (r.traits & (kTraitElephant | kTraitDogs)) continue;
        r.siege_tower = true;
        --towers;
    }
    draw_up(horse, 2, OrderType::Hold);

    // The city: marksmen and half of the foot on the wall, the others behind the gate.
    static const std::int64_t kOnWall[] = {132000, 228000, 84000, 276000, 36000, 324000};
    static const std::int64_t kBehind[] = {180000, 134000, 226000, 88000, 272000};
    std::size_t up = 0, down = 0, foot_seen = 0;
    for (int pass = 0; pass < 2; ++pass) {
        for (RegimentPlan& rp : battle.plan_b.regiments) {
            const bool shoots = (spec_of(rp.token).traits & kTraitRanged) != 0;
            if (shoots != (pass == 0)) continue;
            const bool wall = shoots || foot_seen++ % 2 == 0;
            if (wall && up < 6) place(rp, kOnWall[up++], mid, OrderType::Hold);
            else place(rp, kBehind[down % 5], inside + 14000 + 14000 * static_cast<std::int64_t>(down / 5), OrderType::Hold), ++down;
        }
    }
    battle.enemy_array = battle.player_side == 0 ? "city" : "storm";
}

void Campaign::Impl::finish_assault(const strategy::EncounterRequest& req, const std::vector<std::uint32_t>& attackers, const BattleResult& result) {
    CampaignProvinceState& p = province(req.area + 1);
    const std::uint32_t by = req.attacker_country + 1, city = req.defender_country + 1;
    std::int32_t before[2] = {0, 0}, left[2] = {0, 0}, standing = 0;
    for (const RegimentOutcome& o : result.outcomes) {
        const int side = static_cast<int>(o.side);
        before[side] += o.initial_men;
        left[side] += o.remaining;
        if (side == 0 && o.status == UnitOutcome::Active) standing += o.remaining;
    }
    p.garrison_pct = std::max(10, p.garrison_pct * left[1] / std::max(1, before[1]));
    p.population = std::max(1, p.population - (before[1] - left[1]));
    p.storm = false;
    for (std::uint32_t id : attackers) {
        if (CampaignArmyState* a = army(id)) a->fought_this_season = true;
    }
    const std::uint32_t number = static_cast<std::uint32_t>(req.encounter_id);
    if (result.winner == 0) {
        politics_after_battle(attackers, {}, number, false, p.id);
        add_log("assault:" + std::to_string(req.encounter_id) + ":" + country(by).key + ":" + p.key);
        capture_city(p, by, {}, {});
        p.garrison_pct = std::min(p.garrison_pct, 40);
        return;
    }
    p.resilience = std::min(p.max_resilience, p.resilience + 1);
    p.works = std::min(p.works, 1);
    politics_after_battle({}, attackers, number, false, p.id);
    apply_war_points(by, city, city, 5, true);
    add_log("assault:" + std::to_string(req.encounter_id) + ":" + country(city).key + ":" + p.key);
    // Who still stands goes on with the siege; a broken army leaves.
    if (standing * 3 >= before[0]) return;
    for (std::uint32_t id : attackers) {
        if (CampaignArmyState* a = army(id); a && army_alive_check(*a)) retreat_army(*a, p.id);
    }
}

// Once a turn: the besiegers build, a city left in peace arms its citizens again.
void Campaign::Impl::build_siege_works(CampaignProvinceState& p, std::uint32_t besieger) {
    if (!assault.enabled) return;
    if (besieger == 0) {
        p.works = 0;
        p.works_by = 0;
        p.storm = false;
        p.garrison_pct = std::min(100, p.garrison_pct + 20);
        return;
    }
    if (p.works_by != besieger) p.works = 0, p.storm = false;
    p.works_by = besieger;
    std::int32_t gain = 1;
    for (const CampaignRegimentState& r : regiments) {
        const CampaignArmyState* a = r.men > 0 ? army(r.army) : nullptr;
        const CampaignUnitType* u = a && a->country == besieger && a->province == p.id ? unit(r.unit_key) : nullptr;
        if (u && u->siege > 0) gain = 2;  // engineers know how
    }
    p.works = std::min(kMostWorks, p.works + gain);
}

Status Campaign::storm_city(std::uint32_t province_id, bool on) {
    Impl& s = *impl_;
    if (s.stage != SeasonStage::Planning || s.finished) return Status::err(make_error(ErrorCode::WrongPhase, "phase", "wrong_phase", to_string(s.stage)));
    if (!s.assault.enabled) return Status::err(make_error(ErrorCode::InvalidArgument, "kind", "assault_disabled", ""));
    if (province_id == 0 || province_id > s.provinces.size()) return Status::err(make_error(ErrorCode::InvalidReference, "province", "unknown_province", std::to_string(province_id)));
    CampaignProvinceState& p = s.province(province_id);
    if (on && !s.may_storm(s.player_country, p)) return Status::err(make_error(ErrorCode::ValidationFailed, "province", "cannot_storm", p.key));
    p.storm = on;
    return Status::success();
}

}  // namespace sim::imperium
