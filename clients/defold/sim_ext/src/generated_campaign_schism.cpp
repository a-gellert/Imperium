// States that fall apart (scenario block "politics.schism"): when a house that has plotted long enough
// breaks with a wide state, or a crown passes on in the middle of discord, part of the cities leave under
// a flag of their own. A people whose state had perished gets it back; otherwise one of the reserve
// countries of the scenario ("reserve": true, without cities at the start) appears on the map.

#include <algorithm>
#include <string>
#include <vector>

#include "campaign/campaign_internal.hpp"
#include "foundation/rng.hpp"

namespace sim::imperium {

using foundation::Rng;
using foundation::RngTask;
using i64 = std::int64_t;
using u32 = std::uint32_t;

namespace {
constexpr u32 kSchismStream = 13000;
}

// Under whose flag the rebels gather: 0 = there is nobody left to lead them.
u32 Campaign::Impl::rebel_flag(u32 cid, const std::string& culture) const {
    u32 reserve = 0;
    for (const CampaignCountryState& r : countries) {
        if (!r.eliminated || r.id == cid || r.id == player_country) continue;
        if (r.reserve) {
            if (reserve == 0) reserve = r.id;
        } else if (r.culture == culture && culture != country(cid).culture) {
            return r.id;  // a lost state rises again
        }
    }
    return reserve;
}

std::int32_t Campaign::Impl::break_away(u32 cid, u32 house) {
    const PolSchism& rules = politics.schism;
    if (rules.cities <= 0 || !diplomacy.enabled) return 0;
    CampaignCountryState& c = country(cid);
    const u32 capital = effective_capital(cid);
    const std::int32_t owned = count_cities(cid);
    if (owned < rules.cities) return 0;
    const std::size_t wanted = static_cast<std::size_t>(std::max(2, owned * rules.share / 100));
    auto may_leave = [&](const CampaignProvinceState& p) { return p.owner == cid && p.controller == cid && p.id != capital; };
    // The least loyal go first; those of another people sooner.
    auto sooner = [&](const CampaignProvinceState& x, const CampaignProvinceState& y) {
        const std::int32_t mx = x.loyalty - (x.culture != c.culture ? 20 : 0), my = y.loyalty - (y.culture != c.culture ? 20 : 0);
        return mx != my ? mx < my : x.id < y.id;
    };
    std::vector<u32> hearts;
    for (const CampaignProvinceState& p : provinces) {
        if (may_leave(p)) hearts.push_back(p.id);
    }
    std::sort(hearts.begin(), hearts.end(), [&](u32 x, u32 y) { return sooner(province(x), province(y)); });
    // The revolt spreads from city to city; one that stays alone is only a riot.
    std::vector<u32> taken;
    for (u32 heart : hearts) {
        std::vector<u32> region{heart};
        while (region.size() < wanted) {
            const CampaignProvinceState* next = nullptr;
            for (u32 t : region) {
                for (u32 nb : province(t).neighbors) {
                    const CampaignProvinceState& p = province(nb);
                    if (may_leave(p) && std::find(region.begin(), region.end(), nb) == region.end() && (!next || sooner(p, *next))) next = &p;
                }
            }
            if (!next) break;
            region.push_back(next->id);
        }
        if (region.size() > taken.size()) taken = std::move(region);
        if (taken.size() >= wanted) break;
    }
    if (taken.size() < 2) return 0;
    const u32 flag = rebel_flag(cid, province(taken.front()).culture);
    if (flag == 0) return 0;

    CampaignCountryState& r = country(flag);
    const bool restored = !r.reserve;
    r.eliminated = false;
    r.crisis = r.next_crisis = false;
    r.minor = r.minor || !restored;
    r.overlord = r.coalition = 0;
    r.war_exhaustion = r.negative_streak = r.pending_military_deaths = 0;
    r.ships = r.ships_building = 0;
    r.recruits = 200;
    r.influence = 10;
    r.named_heir = r.regent = 0;
    r.concord = 65;
    if (!restored) {
        r.culture = c.culture;
        r.government = c.government;
        r.laws = c.laws;
    }
    for (CampaignHouse& h : r.houses) h.plot = 0, h.favour = std::max(h.favour, 55);
    u32 seat = taken.front();
    for (u32 t : taken) {
        CampaignProvinceState& p = province(t);
        transfer_city(p, flag);
        p.loyalty = 75;
        p.autonomy = 25;
        p.conquered_season = 0;
        if (p.population > province(seat).population) seat = t;
    }
    // A state that has its old capital back keeps it.
    if (std::find(taken.begin(), taken.end(), r.original_capital) == taken.end()) r.original_capital = seat;

    // The head of the house leads the revolt; a people that rises again follows its own.
    for (CampaignPerson& p : people) {
        if (p.country == flag) p.office = Office::None, p.target = 0;
    }
    if (!restored) {
        CampaignPerson* head = nullptr;
        for (CampaignPerson& p : people) {
            if (p.country != cid || p.house != house || p.office == Office::Ruler || minor(p)) continue;
            if (!head || skill(p, kCommand) + skill(p, kCharm) > skill(*head, kCommand) + skill(*head, kCharm)) head = &p;
        }
        if (head) {
            head->country = flag;
            head->house = 0;
            head->office = Office::Ruler;
            head->target = 0;
            r.has_ruler = true;
            r.ruling_house = 0;
        }
    }
    for (std::size_t h = 0; h < r.houses.size(); ++h) {
        Rng rng = Rng::derive(seed, RngTask::Ai, season, kSchismStream + 100 * flag + static_cast<u32>(h));
        std::int32_t members = 0;
        for (const CampaignPerson& p : people) members += p.country == flag && p.house == h && !minor(p) ? 1 : 0;
        for (; members < 2; ++members) add_person(flag, static_cast<u32>(h), 4 * (25 + static_cast<std::int32_t>(rng.bounded(25))), rng);
    }
    if (!holder(flag, Office::Ruler, 0)) {
        choose_ruler(r, true);
        r.contested = false;
    } else {
        new_ruler_authority(r);
        choose_character(r);
    }

    // Soldiers: garrisons of the lost cities go over, every city raises a regiment.
    for (CampaignArmyState& a : armies) {
        if (a.country != cid || !army_alive_check(a) || std::find(taken.begin(), taken.end(), a.province) == taken.end()) continue;
        if (c.ruler_army == a.id) c.ruler_army = 0;
        for (CampaignPerson& p : people) {
            if (p.country == cid && p.office == Office::General && p.target == a.id) p.office = Office::None, p.target = 0;
        }
        a.country = flag;
    }
    const CampaignAiStyle* style = style_of(flag);
    CampaignArmyState na;
    na.id = next_army_id++;
    na.country = flag;
    na.province = seat;
    na.key = "rebels_" + std::to_string(na.id);
    na.name_key = "army.new";
    na.baggage_account = ledger.open_account("army:" + na.key + ":baggage", strategy::Currency::Grain);
    armies.push_back(na);
    for (std::size_t i = 0; i < std::min<std::size_t>(6, taken.size() + 1); ++i) {
        std::string key = style && !style->units.empty() ? style->units[i % style->units.size()] : unit_types.front().key;
        const std::string own = national_unit(flag, key);
        if (!own.empty()) key = own;
        if (const std::string field = field_unit(flag, i); !field.empty()) key = field;
        const CampaignUnitType* u = unit(key);
        CampaignRegimentState nr;
        nr.id = next_regiment_id++;
        nr.army = na.id;
        nr.unit_key = key;
        nr.men = u->men;
        nr.experience = 20;
        regiments.push_back(nr);
    }
    // Part of the treasury and of the fleet.
    const i64 loot = std::max<i64>(0, ledger.balance(c.gold_account)) * static_cast<i64>(taken.size()) / std::max(1, owned);
    if (loot > 0) (void)ledger.post(strategy::Currency::Gold, c.gold_account, r.gold_account, loot, "schism", season);
    (void)ledger.post(strategy::Currency::Gold, ledger.system_account(strategy::Currency::Gold), r.gold_account, 60000, "schism", season);
    (void)ledger.post(strategy::Currency::Grain, ledger.system_account(strategy::Currency::Grain), r.grain_account, 40000, "schism", season);
    if (naval.enabled) {
        const std::int32_t left = std::min(c.ships / 2, ship_places(flag));
        c.ships -= left;
        r.ships = left;
    }
    for (std::size_t i = 0; i < countries.size(); ++i) {
        threat[(flag - 1) * countries.size() + i] = 0;
        threat[i * countries.size() + (flag - 1)] = 0;
    }
    if (restored) refill_ambitions(r);
    remove_relation_effects(flag, cid, "violation");
    add_relation_effect(flag, cid, -40, "violation", season, season + 16);
    start_war(flag, cid);
    add_log(std::string(restored ? "restored:" : "civil_war:") + c.key + ":" + r.key + ":" + std::to_string(taken.size()) + ":" + province(seat).key);
    return static_cast<std::int32_t>(taken.size());
}

// The crown of a wide realm passes on in the middle of discord: the generals divide it.
void Campaign::Impl::contested_succession(CampaignCountryState& c) {
    const PolSchism& rules = politics.schism;
    if (rules.cities <= 0 || season < 4 || c.concord >= rules.concord || count_cities(c.id) < rules.cities || c.houses.size() < 2) return;
    Rng rng = Rng::derive(seed, RngTask::Ai, season, kSchismStream + c.id);
    // An empire that one man put together rarely outlives him.
    if (rng.bounded(100) >= static_cast<u32>(rules.chance + (count_cities(c.id) >= 24 ? 25 : 0))) return;
    u32 rival = c.ruling_house == 0 ? 1 : 0;
    for (std::size_t h = 0; h < c.houses.size(); ++h) {
        if (h != c.ruling_house && c.houses[h].influence - c.houses[h].favour > c.houses[rival].influence - c.houses[rival].favour) rival = static_cast<u32>(h);
    }
    // The wider the realm, the more generals want a crown of their own.
    for (std::int32_t parts = 1 + (count_cities(c.id) >= 24 ? 1 : 0) + (count_cities(c.id) >= 40 ? 1 : 0); parts > 0; --parts) {
        if (break_away(c.id, rival) == 0) break;
        c.concord = std::max(0, c.concord - 10);
    }
}

}  // namespace sim::imperium
