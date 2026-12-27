// Politics (scenario "politics", on top of the realm layer): great houses and their people, offices,
// concord, elections and succession, privileges, demands of the houses, plots and civil strife,
// grand ambitions and political events. All numbers are scenario data; chance comes only from
// streams derived from the seed, the season and the country, so a campaign replays exactly.

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "campaign/campaign_internal.hpp"
#include "foundation/rng.hpp"

namespace sim::imperium {

using foundation::Error;
using foundation::ErrorCode;
using foundation::Rng;
using foundation::RngTask;
using foundation::Status;

namespace {

using i64 = std::int64_t;
using u32 = std::uint32_t;

constexpr u32 kPeopleStream = 5000, kSeasonStream = 6000, kEventStream = 7000, kBattleStream = 8000;

const char* const kOutcomeNames[kPolOutcomeCount] = {
    "gold", "grain", "concord", "influence", "piety", "glory", "recruits", "favour", "rivals", "house_influence",
    "loyalty", "city_loyalty", "prosperity", "city_prosperity", "reform_points", "command", "death",
    "relation", "authority", "exhaustion", "ships",
};

Error perr(ErrorCode code, const std::string& field, const std::string& key, const std::string& detail = {}) {
    return foundation::make_error(code, field, key, detail);
}

std::int32_t clamp32(i64 v, i64 lo, i64 hi) { return static_cast<std::int32_t>(std::max(lo, std::min(hi, v))); }
std::int32_t step(std::int32_t value, i64 target, std::int32_t by) {
    return value + clamp32(target - value, -by, by);
}
bool council(Office o) { return o == Office::Treasurer || o == Office::Priest || o == Office::Envoy; }

int skill_for(Office o) {
    switch (o) {
        case Office::Treasurer: return kStewardship;
        case Office::Priest: return kZeal;
        case Office::Envoy: return kCharm;
        case Office::General: return kCommand;
        case Office::Governor: return kStewardship;
        default: return kCharm;
    }
}

}  // namespace

const char* pol_outcome_name(int index) { return kOutcomeNames[index]; }

const char* office_name(Office o) {
    static const char* const kNames[] = {"none", "ruler", "treasurer", "priest", "envoy", "general", "governor"};
    return kNames[static_cast<int>(o)];
}
bool office_from(const std::string& name, Office& out) {
    for (int i = 0; i <= static_cast<int>(Office::Governor); ++i) {
        if (name == office_name(static_cast<Office>(i))) {
            out = static_cast<Office>(i);
            return true;
        }
    }
    return false;
}

template <class T>
static const T* by_key(const std::vector<T>& list, const std::string& key) {
    for (const T& it : list) {
        if (it.key == key) return &it;
    }
    return nullptr;
}
const PolTrait* CampaignPolitics::trait(const std::string& key) const { return by_key(traits, key); }
const PolGovernment* CampaignPolitics::government(const std::string& key) const { return by_key(governments, key); }
const PolPrivilege* CampaignPolitics::privilege(const std::string& key) const { return by_key(privileges, key); }
const PolGoal* CampaignPolitics::demand(const std::string& key) const { return by_key(demands, key); }
const PolGoal* CampaignPolitics::ambition(const std::string& key) const { return by_key(ambitions, key); }
const PolEvent* CampaignPolitics::event(const std::string& key) const { return by_key(events, key); }

// --- people ---

CampaignPerson* Campaign::Impl::person(u32 id) {
    for (CampaignPerson& p : people) {
        if (p.id == id) return &p;
    }
    return nullptr;
}
const CampaignPerson* Campaign::Impl::person(u32 id) const { return const_cast<Impl*>(this)->person(id); }

const CampaignPerson* Campaign::Impl::holder(u32 country_id, Office office, u32 target) const {
    for (const CampaignPerson& p : people) {
        if (p.country == country_id && p.office == office && p.target == target) return &p;
    }
    return nullptr;
}

std::int32_t Campaign::Impl::skill(const CampaignPerson& p, int which) const {
    std::int32_t v = p.skills[static_cast<std::size_t>(which)];
    if (const PolTrait* t = politics.trait(p.trait)) v += t->skills[static_cast<std::size_t>(which)];
    for (const std::string& key : p.earned) {
        if (const PolTrait* t = politics.trait(key)) v += t->skills[static_cast<std::size_t>(which)];
    }
    return clamp32(v, 0, 7);
}

void Campaign::Impl::add_person(u32 country_id, u32 house, std::int32_t age, Rng& rng) {
    CampaignPerson p;
    p.id = next_person_id++;
    p.country = country_id;
    p.house = house;
    p.name = rng.bounded(1000);
    p.age = age;
    // Kinsmen of one house go by different names while there are enough of them.
    const auto known = politics.names.find(country(country_id).culture);
    const u32 names = known == politics.names.end() ? 0 : known->second;
    for (u32 i = 1; i < names; ++i) {
        const bool taken = std::any_of(people.begin(), people.end(), [&](const CampaignPerson& q) { return q.country == country_id && q.house == house && q.name % names == p.name % names; });
        if (!taken) break;
        p.name = (p.name + 1) % names;
    }
    for (std::int32_t& s : p.skills) {
        // One draw per statement: operands have no fixed order, and compilers must agree on every campaign.
        s = 1 + static_cast<std::int32_t>(rng.bounded(3));
        if (rng.bounded(5) == 0) s += 1;
    }
    p.skills[rng.bounded(4)] += 1;
    const CampaignHouse& home = country(country_id).houses[house];
    if (home.lean >= 0 && rng.bounded(100) < 60) p.skills[static_cast<std::size_t>(home.lean)] += 1;  // what fathers teach
    std::vector<const PolTrait*> born;
    for (const PolTrait& t : politics.traits) {
        if (t.on.empty() && !t.gift.given) born.push_back(&t);
    }
    if (!born.empty()) p.trait = born[rng.bounded(static_cast<u32>(born.size()))]->key;
    if (!home.temper.empty() && rng.bounded(100) < 40) p.trait = home.temper;
    people.push_back(std::move(p));
}

void Campaign::Impl::remove_person(u32 id, const std::string& why) {
    const auto it = std::find_if(people.begin(), people.end(), [&](const CampaignPerson& p) { return p.id == id; });
    if (it == people.end()) return;
    const CampaignPerson gone = *it;
    people.erase(it);
    CampaignCountryState& c = country(gone.country);
    // The line of succession is read while the ruler is still in it.
    people.insert(people.begin(), gone);
    const u32 heir = gone.office == Office::Ruler ? heir_of(c) : 0;
    const std::int32_t claim = heir != 0 ? heir_claim(c, heir) : 0;
    const PolGift* gift = gone.office == Office::Ruler ? gift_of_person(gone) : nullptr;
    people.erase(people.begin());
    if (c.named_heir == id) c.named_heir = 0;
    add_house_log(c.id, "died:" + c.key + ":" + std::to_string(gone.house) + ":" + std::to_string(gone.name) + ":" + why);
    if (gone.office == Office::Ruler) choose_ruler(c, true, heir, claim);
    if (gift && gift->legacy > 0) {
        // Everything hung on one man.
        c.concord = std::max(0, c.concord - gift->legacy);
        c.contested = politics.schism.cities > 0;
        add_log("great_death:" + c.key + ":" + std::to_string(gone.house) + ":" + std::to_string(gone.name));
    }
}

void Campaign::Impl::setup_politics() {
    if (!politics.enabled) return;
    setup_laws();
    for (CampaignCountryState& c : countries) {
        Rng rng = Rng::derive(seed, RngTask::Worldgen, 0, kPeopleStream + c.id);
        c.concord = politics.concord_start;
        for (std::size_t h = 0; h < c.houses.size(); ++h) {
            CampaignHouse& house = c.houses[h];
            house.influence = 25 + static_cast<std::int32_t>(rng.bounded(16));
            house.favour = 42 + static_cast<std::int32_t>(rng.bounded(17));
            const u32 count = 3 + rng.bounded(2);
            for (u32 i = 0; i < count; ++i) add_person(c.id, static_cast<u32>(h), 4 * (22 + static_cast<std::int32_t>(rng.bounded(30))), rng);
        }
        if (c.start_ruler >= 0) {
            // The first of that house steps into the shoes of the ruler history knows.
            const auto it = std::find_if(people.begin(), people.end(), [&](const CampaignPerson& p) { return p.country == c.id && p.house == c.start_ruler_house; });
            it->name = static_cast<u32>(c.start_ruler);
            it->skills = c.start_ruler_skills;
            if (c.start_ruler_years > 0) it->age = 4 * c.start_ruler_years;
            if (!c.start_ruler_gift.empty()) it->earned.push_back(c.start_ruler_gift);
            it->office = Office::Ruler;
            c.ruling_house = it->house;
            c.has_ruler = true;
            new_ruler_authority(c);
            choose_character(c);
            if (const PolGovernment* gov = politics.government(c.government)) c.next_election = gov->term > 0 ? season + gov->term : 0;
        } else {
            choose_ruler(c, false);
        }
        setup_generations(c);
        run_regency(c);
        fill_offices(c.id, true);
        refill_ambitions(c);
    }
}

// --- what politics gives to the realm ---

RealmEffects Campaign::Impl::politics_effects(const CampaignCountryState& c) const {
    RealmEffects sum{};
    auto at = [&](RealmEffect e) -> std::int32_t& { return sum[static_cast<std::size_t>(e)]; };
    if (const PolGovernment* g = politics.government(c.government)) sum += g->effects;
    for (std::size_t i = 0; i < politics.laws.size() && i < c.laws.size(); ++i) sum += politics.laws[i].options[static_cast<std::size_t>(c.laws[i])].effects;
    if (c.concord >= 75) {
        at(RealmEffect::Loyalty) += 1;
        at(RealmEffect::TaxPct) += 5;
    } else if (c.concord < 30) {
        at(RealmEffect::Loyalty) -= c.concord < 15 ? 3 : 1;
        at(RealmEffect::TaxPct) -= c.concord < 15 ? 20 : 8;
    }
    const CampaignPerson* lord = reigning(c.id);
    for (const CampaignPerson& p : people) {
        if (p.country != c.id) continue;
        if (&p == lord || council(p.office)) {
            for (const PolTrait* t : traits_of(p)) sum += t->effects;
        }
        const std::int32_t s = skill(p, skill_for(p.office));
        if (p.office == Office::Treasurer) at(RealmEffect::TaxPct) += 2 * s;
        if (p.office == Office::Priest) {
            at(RealmEffect::Piety) += s / 2;
            at(RealmEffect::Research) += s / 2;
        }
        if (p.office == Office::Envoy) at(RealmEffect::Influence) += s / 2;
        if (p.office == Office::Ruler && !politics.leaders.enabled) at(RealmEffect::Loyalty) += s >= 5 ? 1 : 0;
    }
    sum += ruler_effects(c);
    for (const CampaignHouse& h : c.houses) {
        if (house_content(h)) sum += h.perk;
        const RealmEffects& e = politics.interest_effects[static_cast<std::size_t>(h.interest)];
        const int sign = h.favour >= 60 ? 1 : h.favour < 30 ? -1 : 0;
        const int weight = h.influence >= 45 ? 2 : 1;
        for (std::size_t i = 0; i < sum.size(); ++i) sum[i] += sign * weight * e[i];
        for (const std::string& key : h.privileges) {
            if (const PolPrivilege* p = politics.privilege(key)) sum += p->effects;
        }
    }
    return sum;
}

// --- rulers ---

// Elections weigh the houses by influence, favour of the state and chance; the player may back one.
// A hereditary throne stays in the house and costs concord when another house is stronger.
// With generations it goes to the heir, and what it costs depends on his claim.
void Campaign::Impl::choose_ruler(CampaignCountryState& c, bool after_death, u32 heir, std::int32_t claim) {
    const PolGovernment* gov = politics.government(c.government);
    const CampaignPerson* old = holder(c.id, Office::Ruler, 0);
    const u32 old_house = old ? old->house : c.ruling_house;
    const u32 old_id = old ? old->id : 0;
    Rng rng = Rng::derive(seed, RngTask::Ai, season, kPeopleStream + 100 * c.id + (after_death ? 1 : 0));
    u32 winner = 0;
    CampaignPerson* chosen = heir != 0 && gov && gov->hereditary ? person(heir) : nullptr;
    // Nobody votes against a living legend.
    if (!chosen && !after_death && old && gift_of_person(*old)) {
        chosen = person(old_id);
    } else if (chosen) {
        const std::string grade = claim_grade(claim);
        if (grade != "strong") c.concord = std::max(0, c.concord - (grade == "weak" ? 20 : 6));
        add_house_log(c.id, "crown:" + c.key + ":" + std::to_string(chosen->house) + ":" + std::to_string(chosen->name) + ":" + grade);
    } else if (gov && gov->hereditary && c.has_ruler) {
        winner = old_house;
        for (const CampaignHouse& h : c.houses) {
            if (h.influence > c.houses[winner].influence + 10) {
                c.concord = std::max(0, c.concord - 15);
                add_house_log(c.id, "succession:" + c.key);
                break;
            }
        }
    } else {
        i64 best = -1;
        for (std::size_t h = 0; h < c.houses.size(); ++h) {
            i64 votes = c.houses[h].influence * (70 + static_cast<i64>(rng.bounded(61))) / 100;
            if (static_cast<std::int32_t>(h) == c.backed_house) votes += 18;
            if (c.has_ruler && h == old_house) votes = votes * 3 / 4;  // nobody likes a dynasty in a republic
            if (votes > best) {
                best = votes;
                winner = static_cast<u32>(h);
            }
        }
    }
    for (int pass = 0; pass < 3 && !chosen; ++pass) {
        for (CampaignPerson& p : people) {
            if (p.country != c.id || (pass == 0 && p.house != winner) || (pass < 2 && minor(p))) continue;
            if (!chosen || merit(p) > merit(*chosen)) chosen = &p;
        }
    }
    for (CampaignPerson& p : people) {
        if (p.country == c.id && p.office == Office::Ruler) p.office = Office::None;
    }
    c.named_heir = 0;
    if (chosen) {
        chosen->office = Office::Ruler;
        chosen->target = 0;
        const u32 ruler_id = chosen->id;
        c.regent = 0;
        run_regency(c);
        if (c.has_ruler) {
            for (std::size_t h = 0; h < c.houses.size(); ++h) {
                const bool own = h == chosen->house;
                c.houses[h].favour = clamp32(c.houses[h].favour + (own ? 8 : -3), 0, 100);
                if (own) c.houses[h].influence = clamp32(c.houses[h].influence + 4, 0, 100);
            }
            add_house_log(c.id, "ruler:" + c.key + ":" + std::to_string(chosen->house) + ":" + std::to_string(chosen->name));
        }
        c.ruling_house = chosen->house;
        c.has_ruler = true;
        if (chosen->id != old_id) {
            reveal_gift(c);
            chosen = person(ruler_id);
            new_ruler_authority(c);
            if (heir != 0) c.authority = clamp32(c.authority + (claim - 50) / 5, 0, 100);
            choose_character(c);
        }
        else change_authority(c.id, 6, "elected");
    }
    if (after_death && old_id == 0 && politics.schism.cities > 0 && (!gov || gov->term == 0) && (heir == 0 || claim < 65)) c.contested = true;
    c.backed_house = -1;
    c.next_election = gov && gov->term > 0 ? season + gov->term : 0;
}

// Fills empty offices with the ablest; houses with little favour are courted.
void Campaign::Impl::fill_offices(u32 cid, bool all) {
    const CampaignCountryState& c = country(cid);
    auto appoint = [&](Office office, u32 target) {
        if (holder(cid, office, target)) return;
        CampaignPerson* best = nullptr;
        i64 best_score = -1000;
        for (CampaignPerson& p : people) {
            if (p.country != cid || p.office != Office::None || minor(p)) continue;
            const CampaignHouse& h = c.houses[p.house];
            const i64 score = (office == Office::General ? command_worth(p) : 10 * skill(p, skill_for(office))) + std::max(0, 55 - h.favour) / 2 - std::max(0, h.influence - 45) / 2 +
                              (h.claim == office && (office != Office::Governor || target == h.seat) ? 9 : 0);
            if (score > best_score) {
                best_score = score;
                best = &p;
            }
        }
        if (best) {
            best->office = office;
            best->target = target;
        }
    };
    for (Office o : {Office::Treasurer, Office::Priest, Office::Envoy}) appoint(o, 0);
    std::vector<const CampaignArmyState*> own;
    for (const CampaignArmyState& a : armies) {
        if (a.country == cid && army_alive_check(a)) own.push_back(&a);
    }
    std::sort(own.begin(), own.end(), [&](const CampaignArmyState* x, const CampaignArmyState* y) {
        const i64 sx = army_strength(*x), sy = army_strength(*y);
        return sx != sy ? sx > sy : x->id < y->id;
    });
    for (std::size_t i = 0; i < own.size() && i < 3; ++i) {
        if (c.ruler_army != own[i]->id) appoint(Office::General, own[i]->id);
    }
    if (!all) return;
    const u32 capital = effective_capital(cid);
    int governors = 0;
    for (const CampaignPerson& p : people) governors += p.country == cid && p.office == Office::Governor ? 1 : 0;
    for (const CampaignProvinceState& p : provinces) {
        if (governors >= 2) break;
        if (p.owner != cid || p.controller != cid || p.id == capital || holder(cid, Office::Governor, p.id)) continue;
        appoint(Office::Governor, p.id);
        ++governors;
    }
}

// --- goals: demands of the houses and grand ambitions ---

std::int32_t Campaign::Impl::goal_progress(const CampaignCountryState& c, const PolGoal& g) const {
    std::int32_t n = 0;
    auto own = [&](const CampaignProvinceState& p) { return p.owner == c.id && p.controller == c.id; };
    if (g.type == "build") {
        for (const CampaignProvinceState& p : provinces) n += own(p) ? building_level(p, g.param) : 0;
    } else if (g.type == "own") {
        for (const CampaignProvinceState& p : provinces) n += own(p) && std::find(g.list.begin(), g.list.end(), p.key) != g.list.end() ? 1 : 0;
    } else if (g.type == "cities") {
        for (const CampaignProvinceState& p : provinces) n += own(p) ? 1 : 0;
    } else if (g.type == "capitals") {
        for (const CampaignCountryState& o : countries) n += !o.minor && own(province(o.original_capital)) ? 1 : 0;
    } else if (g.type == "flourishing") {
        for (const CampaignProvinceState& p : provinces) n += own(p) && p.prosperity >= glory.flourishing_from ? 1 : 0;
    } else if (g.type == "great_works") {
        for (const CampaignProvinceState& p : provinces) {
            if (!own(p)) continue;
            for (const std::string& b : p.buildings) n += building_level(p, b) >= 3 ? 1 : 0;
        }
    } else if (g.type == "reforms") {
        n = static_cast<std::int32_t>(c.reforms.size());
    } else if (g.type == "trades") {
        for (const CampaignTradeState& t : trades) n += t.active && (t.buyer == c.id || t.seller == c.id) ? 1 : 0;
    } else if (g.type == "alliances") {
        n = static_cast<std::int32_t>(allies_of(c.id).size());
    } else if (g.type == "victories") {
        n = c.victories;
    } else if (g.type == "treasury") {
        n = clamp32(ledger.balance(c.gold_account) / 1000, 0, 1000000);
    } else if (g.type == "piety") {
        n = c.piety;
    } else if (g.type == "concord") {
        n = c.concord;
    } else if (g.type == "law") {
        for (std::size_t i = 0; i < politics.laws.size(); ++i) {
            const PolLaw& law = politics.laws[i];
            if (law.key + ":" + law.options[static_cast<std::size_t>(c.laws[i])].key == g.param) return 1;
        }
        return 0;
    } else if (g.type == "low_tax") {
        n = c.tax_rate_bp <= 7500 ? 1 : 0;
    } else if (g.type == "war") {
        n = enemies_of(c.id).empty() ? 0 : 1;
    } else if (g.type == "peace") {
        n = enemies_of(c.id).empty() ? 1 : 0;
    } else if (g.type == "council") {
        for (const CampaignPerson& p : people) {
            n += p.country == c.id && p.house == c.demand_house && (council(p.office) || p.office == Office::General) ? 1 : 0;
        }
    }
    return n;
}

void Campaign::Impl::refill_ambitions(CampaignCountryState& c) {
    if (c.minor) return;
    Rng rng = Rng::derive(seed, RngTask::Worldgen, season, kSeasonStream + c.id);
    while (static_cast<std::int32_t>(c.ambitions.size()) < politics.ambition_count) {
        std::vector<const PolGoal*> pool;
        for (const PolGoal& g : politics.ambitions) {
            if (!g.countries.empty() && std::find(g.countries.begin(), g.countries.end(), c.key) == g.countries.end()) continue;
            if (std::find(c.ambitions.begin(), c.ambitions.end(), g.key) != c.ambitions.end()) continue;
            if (std::find(c.ambitions_done.begin(), c.ambitions_done.end(), g.key) != c.ambitions_done.end()) continue;
            if (goal_progress(c, g) >= g.count) continue;  // too easy: already true
            // An ambition of one's own is more likely than a common one.
            for (int i = 0; i < (g.countries.empty() ? 1 : 3); ++i) pool.push_back(&g);
        }
        if (pool.empty()) return;
        c.ambitions.push_back(pool[rng.bounded(static_cast<u32>(pool.size()))]->key);
    }
}

// --- outcomes of events, demands and ambitions ---

void Campaign::Impl::apply_outcome(CampaignCountryState& c, const PolOutcome& o, u32 house, u32 person_id, u32 city, u32 with) {
    auto v = [&](PolOut k) { return o[static_cast<std::size_t>(k)]; };
    const i64 gold = outcome_gold(c, o);
    const strategy::AccountId sys_gold = ledger.system_account(strategy::Currency::Gold);
    if (gold > 0) (void)ledger.post(strategy::Currency::Gold, sys_gold, c.gold_account, gold, "politics", season);
    if (gold < 0) (void)ledger.post(strategy::Currency::Gold, c.gold_account, sys_gold, -gold, "politics", season, true);
    if (v(PolOut::Grain) > 0) {
        (void)ledger.post(strategy::Currency::Grain, ledger.system_account(strategy::Currency::Grain), c.grain_account,
                          v(PolOut::Grain) * 1000LL, "politics", season);
    } else if (v(PolOut::Grain) < 0) {
        const i64 take = std::min<i64>(ledger.balance(c.grain_account), -v(PolOut::Grain) * 1000LL);
        if (take > 0) {
            (void)ledger.post(strategy::Currency::Grain, c.grain_account, ledger.system_account(strategy::Currency::Grain), take, "politics", season);
        }
    }
    c.concord = clamp32(c.concord + v(PolOut::Concord), 0, 100);
    c.influence = clamp32(c.influence + v(PolOut::Influence), 0, 50);
    c.piety = clamp32(c.piety + v(PolOut::Piety), 0, 100);
    c.recruits = std::max(0, c.recruits + v(PolOut::Recruits));
    c.reform_points = std::max(0, c.reform_points + v(PolOut::ReformPoints));
    if (v(PolOut::Glory) > 0 && (!c.minor || characters.enabled)) {
        c.glory += v(PolOut::Glory);
        add_log("glory:" + c.key + ":" + std::to_string(v(PolOut::Glory)) + ":politics:" + province(c.original_capital).key);
    }
    for (std::size_t h = 0; h < c.houses.size(); ++h) {
        const bool own = h == house;
        c.houses[h].favour = clamp32(c.houses[h].favour + (own ? v(PolOut::Favour) : v(PolOut::Rivals)), 0, 100);
        if (own) c.houses[h].influence = clamp32(c.houses[h].influence + v(PolOut::HouseInfluence), 0, 100);
    }
    for (CampaignProvinceState& p : provinces) {
        if (p.owner != c.id) continue;
        const bool here = p.id == city;
        p.loyalty = clamp32(p.loyalty + v(PolOut::Loyalty) + (here ? v(PolOut::CityLoyalty) : 0), 0, 100);
        p.prosperity = clamp32(p.prosperity + v(PolOut::Prosperity) + (here ? v(PolOut::CityProsperity) : 0), 20, 200);
    }
    if (with != 0 && with != c.id && v(PolOut::Relation) != 0) {
        remove_relation_effects(c.id, with, "event");
        add_relation_effect(c.id, with, v(PolOut::Relation), "event", season, season + 12);
    }
    if (v(PolOut::Authority) != 0) change_authority(c.id, v(PolOut::Authority), "event");
    c.war_exhaustion = clamp32(c.war_exhaustion + v(PolOut::Exhaustion), 0, 10);
    if (naval.enabled && v(PolOut::Ships) != 0) c.ships = clamp32(c.ships + v(PolOut::Ships), 0, std::max(c.ships, ship_places(c.id)));
    if (CampaignPerson* who = person(person_id)) {
        who->skills[kCommand] = clamp32(who->skills[kCommand] + v(PolOut::Command), 0, 6);
        if (v(PolOut::Death) > 0) remove_person(person_id, "event");
    }
}

// Money in politics grows with the state: the listed sum is meant for five cities.
i64 Campaign::Impl::outcome_gold(const CampaignCountryState& c, const PolOutcome& o) const {
    i64 cities = 0;
    for (const CampaignProvinceState& p : provinces) cities += p.owner == c.id ? 1 : 0;
    return o[static_cast<std::size_t>(PolOut::Gold)] * 1000LL * (5 + cities) / 10;
}

bool Campaign::Impl::outcome_affordable(const CampaignCountryState& c, const PolOutcome& o) const {
    // Only what a choice costs is checked: a state in debt can still answer for free.
    const i64 gold = outcome_gold(c, o);
    const std::int32_t influence = o[static_cast<std::size_t>(PolOut::Influence)], piety = o[static_cast<std::size_t>(PolOut::Piety)];
    return (gold >= 0 || ledger.balance(c.gold_account) + gold >= 0) && (influence >= 0 || c.influence + influence >= 0) &&
           (piety >= 0 || c.piety + piety >= 0);
}

// --- events ---

u32 Campaign::Impl::country_by_key(const std::string& key) const {
    for (const CampaignCountryState& c : countries) {
        if (c.key == key) return c.id;
    }
    return 0;
}

bool Campaign::Impl::pick_political_event(CampaignCountryState& c) {
    c.event = CampaignPoliticalEvent{};
    // A story goes on: the same house and city, the same man if he is still alive.
    if (!c.chain_event.empty() && season >= c.chain_season) {
        const std::string key = c.chain_event;
        c.chain_event.clear();
        const PolEvent* e = politics.event(key);
        const CampaignPerson* who = person(c.chain_person);
        if (!who || who->country != c.id || who->office == Office::Ruler || minor(*who)) {
            who = nullptr;
            for (const CampaignPerson& p : people) {
                if (!who && p.country == c.id && p.house == c.chain_house && p.office != Office::Ruler && !minor(p)) who = &p;
            }
        }
        u32 city = c.chain_city;
        if (city == 0 || province(city).owner != c.id || province(city).controller != c.id) city = effective_capital(c.id);
        if (e && (who || !e->person) && city != 0 && c.chain_house < c.houses.size()) {
            c.event.key = key;
            c.event.house = c.chain_house;
            c.event.person = who ? who->id : 0;
            c.event.city = city;
            return true;
        }
    }
    Rng rng = Rng::derive(seed, RngTask::Events, season, kEventStream + c.id);
    if (rng.bounded(100) >= static_cast<u32>(politics.event_chance)) return false;
    const bool war = !enemies_of(c.id).empty();
    std::vector<const PolEvent*> pool;
    u32 total = 0;
    for (const PolEvent& e : politics.events) {
        if (e.weight == 0) continue;  // only as a part of a story
        const auto cd = c.event_ready.find(e.key);
        if (cd != c.event_ready.end() && season < cd->second) continue;
        if (season < e.min_season || c.concord < e.concord_min || c.concord > e.concord_max) continue;
        if (e.max_season != 0 && season > e.max_season) continue;
        if ((e.war == 1 && !war) || (e.war == 2 && war)) continue;
        if (!e.countries.empty() && std::find(e.countries.begin(), e.countries.end(), c.key) == e.countries.end()) continue;
        if (!e.cultures.empty() && std::find(e.cultures.begin(), e.cultures.end(), c.culture) == e.cultures.end()) continue;
        if (!e.with.empty()) {
            const u32 other = country_by_key(e.with);
            if (other == 0 || other == c.id || country(other).eliminated) continue;
            if (e.with_war != 0 && (e.with_war == 1) != at_war(c.id, other)) continue;
        }
        if (!e.governments.empty() && std::find(e.governments.begin(), e.governments.end(), c.government) == e.governments.end()) continue;
        pool.push_back(&e);
        total += e.weight;
    }
    if (total == 0) return false;
    u32 roll = rng.bounded(total);
    const PolEvent* chosen = nullptr;
    for (const PolEvent* e : pool) {
        if (roll < e->weight) {
            chosen = e;
            break;
        }
        roll -= e->weight;
    }
    // Who and where: a house with the wanted mood, one of its people, one of the cities.
    std::vector<u32> houses, members, cities;
    for (std::size_t h = 0; h < c.houses.size(); ++h) {
        const std::int32_t f = c.houses[h].favour;
        if (f >= chosen->favour_min && f <= chosen->favour_max) houses.push_back(static_cast<u32>(h));
    }
    if (houses.empty()) return false;
    c.event.house = houses[rng.bounded(static_cast<u32>(houses.size()))];
    for (const CampaignPerson& p : people) {
        if (p.country == c.id && p.house == c.event.house && p.office != Office::Ruler && !minor(p)) members.push_back(p.id);
    }
    if (chosen->person && members.empty()) return false;
    if (!members.empty()) c.event.person = members[rng.bounded(static_cast<u32>(members.size()))];
    for (const CampaignProvinceState& p : provinces) {
        if (p.owner == c.id && p.controller == c.id) cities.push_back(p.id);
    }
    if (cities.empty()) return false;
    c.event.city = cities[rng.bounded(static_cast<u32>(cities.size()))];
    c.event.key = chosen->key;
    c.event_ready[chosen->key] = season + (chosen->once ? 1000000U : politics.event_cooldown);
    return true;
}

void Campaign::Impl::resolve_political_event(CampaignCountryState& c, std::size_t choice) {
    const PolEvent* e = politics.event(c.event.key);
    if (!e || choice >= e->choices.size()) return;
    const CampaignPoliticalEvent at = c.event;
    c.event = CampaignPoliticalEvent{};
    apply_outcome(c, e->choices[choice], at.house, at.person, at.city, e->with.empty() ? 0 : country_by_key(e->with));
    if (choice < e->next.size() && !e->next[choice].empty()) {
        c.chain_event = e->next[choice];
        c.chain_season = season + e->after[choice];
        c.chain_house = at.house;
        c.chain_person = at.person;
        c.chain_city = at.city;
    }
    add_house_log(c.id, "pol_event:" + e->key + ":" + std::to_string(choice));
}

void Campaign::Impl::ai_political_event(CampaignCountryState& c) {
    const PolEvent* e = politics.event(c.event.key);
    if (!e) return;
    Rng rng = Rng::derive(seed, RngTask::Ai, season, kEventStream + c.id);
    std::size_t best = 0;
    i64 best_score = -1000000;
    static const std::int32_t kWorth[kPolOutcomeCount] = {1, 1, 4, 3, 1, 12, 0, 2, 5, 1, 5, 1, 4, 1, 3, 8, -25, 1, 3, -8, 12};
    for (std::size_t i = 0; i < e->choices.size(); ++i) {
        const PolOutcome& o = e->choices[i];
        if (!outcome_affordable(c, o)) continue;
        i64 score = rng.bounded(30);
        for (std::size_t k = 0; k < o.size(); ++k) score += static_cast<i64>(o[k]) * kWorth[k];
        if (score > best_score) {
            best_score = score;
            best = i;
        }
    }
    resolve_political_event(c, best);
}

// --- the great houses ---

// A house that got what it dreamt of asks for less afterwards.
bool Campaign::Impl::house_content(const CampaignHouse& h) const { return h.favour >= (h.fulfilled ? 50 : 60); }

int Campaign::Impl::house_claim(const CampaignCountryState& c, u32 h) const {
    const CampaignHouse& house = c.houses[h];
    if (house.claim == Office::None) return 0;
    int found = 0;
    for (const CampaignPerson& p : people) {
        if (p.country != c.id || p.office != house.claim || (house.claim == Office::Governor && p.target != house.seat)) continue;
        if (p.house == h) return 1;
        if (static_cast<std::int32_t>(p.house) == house.rival) found = -1;
    }
    return found;
}

// Where the favour of a house is heading; the parts are shown to the player as they are.
std::vector<std::pair<std::string, std::int32_t>> Campaign::Impl::house_mood(const CampaignCountryState& c, u32 h) const {
    const CampaignHouse& house = c.houses[h];
    std::vector<std::pair<std::string, std::int32_t>> parts;
    auto add = [&](const char* key, i64 v) {
        if (v != 0) parts.emplace_back(key, static_cast<std::int32_t>(v));
    };
    // Moods of a house come and go: a new wind every two years.
    Rng wind = Rng::derive(seed, RngTask::Ai, season / 8, kSeasonStream + 100 * c.id + h);
    add("base", 42);
    add("wind", static_cast<std::int32_t>(wind.bounded(41)) - 20);
    i64 posts = 0, rights = 0;
    for (const CampaignPerson& p : people) {
        if (p.country != c.id || p.house != h) continue;
        posts += p.office == Office::Ruler ? 14 : council(p.office) ? 9 : p.office != Office::None ? 6 : 0;
    }
    for (const std::string& key : house.privileges) {
        if (const PolPrivilege* p = politics.privilege(key)) rights += p->favour;
    }
    add("offices", posts);
    add("privileges", rights);
    if (house.loan_milli > 0) add("creditor", 4);
    add("laws", law_content(c, house.interest));
    add("strength", -(std::max(0, house.influence - 25) * 2 / 3));
    add("concord", (c.concord - 50) / 10);
    add("claim", 7 * house_claim(c, h));
    const CampaignPerson* lord = reigning(c.id);
    if (lord && static_cast<std::int32_t>(lord->house) == house.rival) add("rival", -8);
    if (lord && static_cast<std::int32_t>(lord->house) == house.kin) add("kin", 5);
    if (house.seat != 0) {
        const CampaignProvinceState& home = province(house.seat);
        if (home.owner != c.id) add("seat_lost", -12);
        else if (home.controller != c.id) add("seat_taken", -6);
        else add("seat", home.prosperity >= 110 ? 4 : home.prosperity < 60 ? -4 : 0);
    }
    if (house.fulfilled) add("dream", 14);
    return parts;
}

void Campaign::Impl::run_dreams(CampaignCountryState& c) {
    for (std::size_t h = 0; h < c.houses.size(); ++h) {
        CampaignHouse& house = c.houses[h];
        if (!house.dreams || house.fulfilled || goal_progress(c, house.dream) < house.dream.count) continue;
        house.fulfilled = true;
        add_house_log(c.id, "dream:" + c.key + ":" + std::to_string(h));
        change_authority(c.id, 4, "dream");
        apply_outcome(c, house.dream.reward, static_cast<u32>(h), 0, house.seat != 0 ? house.seat : effective_capital(c.id));
    }
}

// --- the political season (P8) ---

void Campaign::Impl::run_political_season(CampaignCountryState& c) {
    run_bill(c);  // first, while everything stands as the player saw it
    run_loans(c);
    Rng rng = Rng::derive(seed, RngTask::Events, season, kSeasonStream + c.id);

    // People: a season older, or as many as the calendar of the scenario says; old age, and the young who come of age.
    const PolGenerations& gen = politics.generations;
    const std::int32_t quarters = gen.enabled ? gen.years : 1;
    std::vector<u32> dead;
    for (CampaignPerson& p : people) {
        if (p.country != c.id) continue;
        p.age += quarters;
        const std::int32_t years = p.age / 4;
        if (gen.enabled) {
            const std::int32_t risk = (years < gen.adult ? 1 : gen.mortality) + std::max(0, years - 50) * 12;
            if (rng.bounded(4000) < static_cast<u32>(risk * quarters)) dead.push_back(p.id);
        } else if (years > 50 && rng.bounded(1000) < static_cast<u32>((years - 50) * 3)) {
            dead.push_back(p.id);
        }
        // Posts that no longer exist.
        if (p.office == Office::General) {
            const CampaignArmyState* a = army(p.target);
            if (!a || a->country != c.id || !army_alive_check(*a)) p.office = Office::None;
        } else if (p.office == Office::Governor && (province(p.target).owner != c.id)) {
            p.office = Office::None;
        }
        if (p.office == Office::None) p.target = 0;
    }
    for (u32 id : dead) {
        const CampaignPerson* p = person(id);
        remove_person(id, p && p->age / 4 > 50 ? "age" : "illness");
    }
    if (gen.enabled) run_generations(c);
    for (std::size_t h = 0; h < c.houses.size(); ++h) {
        int count = 0;
        for (const CampaignPerson& p : people) count += p.country == c.id && p.house == h && !minor(p) ? 1 : 0;
        if (count < 2 || (count < (gen.enabled ? 3 : 5) && rng.bounded(100) < 8)) {
            add_person(c.id, static_cast<u32>(h), 4 * (18 + static_cast<std::int32_t>(rng.bounded(4))), rng);
            add_house_log(c.id, "came_of_age:" + c.key + ":" + std::to_string(h) + ":" + std::to_string(people.back().name));
        }
    }

    // Houses: offices and privileges make them strong, strength makes them demanding.
    i64 mood = 0;
    for (std::size_t h = 0; h < c.houses.size(); ++h) {
        CampaignHouse& house = c.houses[h];
        std::int32_t strength = 15, content = 0;
        for (const auto& part : house_mood(c, static_cast<u32>(h))) content += part.second;
        for (const CampaignPerson& p : people) {
            if (p.country != c.id || p.house != h) continue;
            if (p.office == Office::Ruler) strength += 18;
            else if (council(p.office)) strength += 9;
            else if (p.office != Office::None) strength += 7;
            strength += std::min(6, 2 * p.victories);
        }
        for (const std::string& key : house.privileges) {
            if (const PolPrivilege* p = politics.privilege(key)) strength += p->influence;
        }
        if (house.loan_milli > 0) strength += 6;  // a creditor is listened to
        if (house.seat != 0) {  // the wealth of the city of their fathers is their strength
            const CampaignProvinceState& home = province(house.seat);
            strength += home.owner != c.id ? -8 : home.controller != c.id ? -4 : std::min(5, home.prosperity / 40);
        }
        house.influence = step(house.influence, std::min(100, strength), 2);
        house.favour = step(house.favour, clamp32(content, 0, 100), 3);
        mood += house.favour;
    }
    if (!c.houses.empty()) mood /= static_cast<i64>(c.houses.size());

    // Concord follows the mood of the houses, wars wear it down, a wide state is hard to hold together.
    int cities = 0;
    for (const CampaignProvinceState& p : provinces) cities += p.owner == c.id ? 1 : 0;
    run_traits(c);
    run_authority(c);
    const PolGift* gift = gift_of(c.id);
    const i64 harmony = 50 + (mood - 50) * 3 / 4 - 3 * c.war_exhaustion - 2 * std::max(0, cities - 7) * (100 - (gift ? gift->unity : 0)) / 100 + (c.piety - 40) / 8 +
                        (politics.leaders.enabled ? (c.authority - 50) / 8 : 0);
    c.concord = step(c.concord, std::max<i64>(0, std::min<i64>(100, harmony)), 3);

    run_demand(c, rng);
    run_dreams(c);
    for (std::size_t i = 0; i < c.ambitions.size();) {
        const PolGoal* g = politics.ambition(c.ambitions[i]);
        if (g && goal_progress(c, *g) < g->count) {
            ++i;
            continue;
        }
        if (g) {
            add_log("ambition:" + c.key + ":" + g->key);
            change_authority(c.id, 8, "ambition");
            apply_outcome(c, g->reward, c.ruling_house, 0, effective_capital(c.id));
        }
        c.ambitions_done.push_back(c.ambitions[i]);
        c.ambitions.erase(c.ambitions.begin() + static_cast<std::ptrdiff_t>(i));
    }
    refill_ambitions(c);

    // Plots: a strong house without favour. Three seasons of plotting end in strife.
    for (std::size_t h = 0; h < c.houses.size(); ++h) {
        CampaignHouse& house = c.houses[h];
        // Fewer dare against a ruler of authority.
        const std::int32_t dares = 28 - (politics.leaders.enabled ? (c.authority - 50) / 8 : 0);
        if (house.favour < dares && house.influence >= 32) {
            house.plot += 1;
            if (house.plot >= 4) civil_strife(c, static_cast<u32>(h));
            else add_house_log(c.id, "plot:" + c.key + ":" + std::to_string(h) + ":" + std::to_string(4 - house.plot));
        } else {
            house.plot = std::max(0, house.plot - 1);
        }
    }
    if (c.next_election != 0 && season + 1 >= c.next_election) choose_ruler(c, false);
    if (!holder(c.id, Office::Ruler, 0)) choose_ruler(c, true);
    run_regency(c);
    if (c.contested) {
        c.contested = false;
        contested_succession(c);
    }
}

void Campaign::Impl::run_demand(CampaignCountryState& c, Rng& rng) {
    if (!c.demand.empty()) {
        const PolGoal* g = politics.demand(c.demand);
        if (!g || c.demand_house >= c.houses.size()) {
            c.demand.clear();
            return;
        }
        CampaignHouse& house = c.houses[c.demand_house];
        if (goal_progress(c, *g) >= c.demand_goal) {
            add_house_log(c.id, "demand_met:" + c.key + ":" + std::to_string(c.demand_house) + ":" + g->key);
            apply_outcome(c, g->reward, c.demand_house, 0, 0);
            c.demand.clear();
            c.demand_until = season + 2 + rng.bounded(4);
        } else if (season >= c.demand_until) {
            add_house_log(c.id, "demand_failed:" + c.key + ":" + std::to_string(c.demand_house) + ":" + g->key);
            house.favour = std::max(0, house.favour - 15);
            change_authority(c.id, -3, "demand");
            c.demand.clear();
            c.demand_until = season + 2 + rng.bounded(4);
        }
        return;
    }
    if (season < std::max<u32>(3, c.demand_until) || c.houses.empty()) return;
    // The house speaks for its interest; the strongest are heard more often.
    u32 total = 0;
    for (const CampaignHouse& h : c.houses) total += static_cast<u32>(h.influence) + 5;
    u32 roll = rng.bounded(total);
    u32 who = 0;
    for (std::size_t h = 0; h < c.houses.size(); ++h) {
        const u32 w = static_cast<u32>(c.houses[h].influence) + 5;
        if (roll < w) {
            who = static_cast<u32>(h);
            break;
        }
        roll -= w;
    }
    c.demand_house = who;
    std::vector<const PolGoal*> pool;
    for (const PolGoal& g : politics.demands) {
        if (g.interest >= 0 && g.interest != c.houses[who].interest) continue;
        const std::int32_t now = goal_progress(c, g);
        if (!g.relative && now >= g.count) continue;
        pool.push_back(&g);
    }
    if (pool.empty()) return;
    const PolGoal* g = pool[rng.bounded(static_cast<u32>(pool.size()))];
    c.demand = g->key;
    c.demand_goal = g->count + (g->relative ? goal_progress(c, *g) : 0);
    c.demand_until = season + politics.demand_seasons;
    add_house_log(c.id, "demand:" + c.key + ":" + std::to_string(who) + ":" + g->key);
}

// The house breaks with the state: its generals leave with half of their men, its cities and one
// more turn away, the treasury is looted; then the house is spent.
void Campaign::Impl::civil_strife(CampaignCountryState& c, u32 h) {
    CampaignHouse& house = c.houses[h];
    add_log("civil_strife:" + c.key + ":" + std::to_string(h));
    c.concord = std::max(0, c.concord - 30);
    change_authority(c.id, -12, "strife");
    const i64 loot = std::max<i64>(0, ledger.balance(c.gold_account)) / 3;
    if (loot > 0) {
        (void)ledger.post(strategy::Currency::Gold, c.gold_account, ledger.system_account(strategy::Currency::Gold), loot, "civil_strife", season);
    }
    for (CampaignPerson& p : people) {
        if (p.country != c.id || p.house != h) continue;
        if (p.office == Office::General) {
            for (CampaignRegimentState& r : regiments) {
                if (r.army != p.target || r.men <= 1) continue;
                r.men -= r.men / 2;
            }
        }
        if (p.office == Office::Governor && province(p.target).owner == c.id) {
            CampaignProvinceState& city = province(p.target);
            city.loyalty = std::max(0, city.loyalty - 45);
        }
        if (p.office != Office::Ruler) p.office = Office::None, p.target = 0;
    }
    CampaignProvinceState* weakest = nullptr;
    // The city of their fathers rises first.
    if (house.seat != 0 && province(house.seat).owner == c.id && house.seat != effective_capital(c.id)) weakest = &province(house.seat);
    for (CampaignProvinceState& p : provinces) {
        if (house.seat != 0 && weakest && weakest->id == house.seat) break;
        if (p.owner == c.id && p.id != effective_capital(c.id) && (!weakest || p.loyalty < weakest->loyalty)) weakest = &p;
    }
    if (weakest) weakest->loyalty = std::max(0, weakest->loyalty - 35);
    (void)break_away(c.id, h);
    house.influence = std::max(10, house.influence / 3);
    house.favour = 40;
    house.plot = 0;
    house.privileges.clear();
    house.loan_milli = house.loan_payment_milli = 0;
}

// A victory makes the general and his house famous; a lost battle may cost him his life.
void Campaign::Impl::politics_after_battle(const std::vector<u32>& winners, const std::vector<u32>& losers, u32 encounter,
                                           bool outnumbered, u32 battle_province) {
    if (!politics.enabled) return;
    Rng rng = Rng::derive(seed, RngTask::Ai, season, kBattleStream + encounter);
    for (u32 id : winners) {
        const CampaignArmyState* a = army(id);
        if (!a) continue;
        if (id == winners.front()) country(a->country).victories += 1;
        const CampaignPerson* leader = commander(id, a->country);
        if (id == winners.front()) change_authority(a->country, leader && leader->office == Office::Ruler ? 6 : 2, "victory");
        if (!leader) continue;
        CampaignPerson& p = *person(leader->id);
        p.victories += 1;
        if (p.victories % 2 == 0) p.skills[kCommand] = std::min(6, p.skills[kCommand] + 1);
        CampaignHouse& h = country(a->country).houses[p.house];
        h.influence = std::min(100, h.influence + 3);
        h.favour = std::min(100, h.favour + 2);
        // The rarest deed is remembered first.
        if (outnumbered) earn_trait(p.id, "outnumbered");
        if (army_cavalry_share_bp(*a) >= 3000) earn_trait(p.id, "cavalry");
        if (province(battle_province).terrain != "plains") earn_trait(p.id, "rough");
        earn_trait(p.id, "victory");
    }
    std::vector<u32> fallen;
    for (u32 id : losers) {
        const CampaignArmyState* a = army(id);
        if (!a) continue;
        const CampaignPerson* leader = commander(id, a->country);
        const bool ruler = leader && leader->office == Office::Ruler;
        if (id == losers.front()) change_authority(a->country, ruler ? -8 : -3, "defeat");
        if (!leader) continue;
        if (rng.bounded(100) < (ruler ? 12U : 20U)) fallen.push_back(leader->id);
        else earn_trait(leader->id, "defeat");
    }
    for (u32 id : fallen) remove_person(id, "battle");
}

// --- orders ---

Status Campaign::Impl::exec_appoint(u32 actor, u32 person_id, const std::string& office_key, u32 target) {
    if (!politics.enabled) return Status::err(perr(ErrorCode::InvalidArgument, "kind", "politics_disabled", ""));
    CampaignPerson* p = person(person_id);
    if (!p || p->country != actor) return Status::err(perr(ErrorCode::InvalidReference, "person", "unknown_person", std::to_string(person_id)));
    Office office = Office::None;
    if (!office_from(office_key, office) || office == Office::Ruler) {
        return Status::err(perr(ErrorCode::InvalidArgument, "office", "unknown_office", office_key));
    }
    if (minor(*p)) return Status::err(perr(ErrorCode::InvalidArgument, "person", "too_young", std::to_string(person_id)));
    if (p->office == Office::Ruler) {
        // The ruler may take one army himself, or come home.
        CampaignCountryState& c = country(actor);
        if (!politics.leaders.enabled || (office != Office::General && office != Office::None)) {
            return Status::err(perr(ErrorCode::InvalidArgument, "person", "ruler_is_busy", std::to_string(person_id)));
        }
        if (office == Office::None) {
            c.ruler_army = 0;
            return Status::success();
        }
        const CampaignArmyState* a = army(target);
        if (!a || a->country != actor || !army_alive_check(*a)) {
            return Status::err(perr(ErrorCode::InvalidReference, "target", "unknown_or_dead_army", std::to_string(target)));
        }
        c.ruler_army = target;
        // The general steps aside without offence.
        for (CampaignPerson& other : people) {
            if (other.country == actor && other.office == Office::General && other.target == target) other.office = Office::None, other.target = 0;
        }
        return Status::success();
    }
    if (office == Office::General) {
        const CampaignArmyState* a = army(target);
        if (!a || a->country != actor || !army_alive_check(*a)) {
            return Status::err(perr(ErrorCode::InvalidReference, "target", "unknown_or_dead_army", std::to_string(target)));
        }
    } else if (office == Office::Governor) {
        if (target == 0 || target > provinces.size() || province(target).owner != actor) {
            return Status::err(perr(ErrorCode::InvalidReference, "target", "not_own_controlled", std::to_string(target)));
        }
    } else {
        target = 0;
    }
    if (office != Office::None) {
        for (CampaignPerson& other : people) {
            if (other.country != actor || other.office != office || other.target != target || other.id == person_id) continue;
            other.office = Office::None;  // dismissal hurts
            other.target = 0;
            CampaignHouse& h = country(actor).houses[other.house];
            h.favour = std::max(0, h.favour - 6);
        }
    } else if (p->office != Office::None) {
        CampaignHouse& h = country(actor).houses[p->house];
        h.favour = std::max(0, h.favour - 6);
    }
    p->office = office;
    p->target = target;
    return Status::success();
}

Status Campaign::Impl::exec_privilege(u32 actor, u32 house, const std::string& key, bool grant) {
    if (!politics.enabled) return Status::err(perr(ErrorCode::InvalidArgument, "kind", "politics_disabled", ""));
    CampaignCountryState& c = country(actor);
    const PolPrivilege* p = politics.privilege(key);
    if (!p) return Status::err(perr(ErrorCode::InvalidReference, "privilege", "unknown_privilege", key));
    if (house >= c.houses.size()) return Status::err(perr(ErrorCode::InvalidReference, "house", "unknown_house", std::to_string(house)));
    std::vector<std::string>& own = c.houses[house].privileges;
    const auto it = std::find(own.begin(), own.end(), key);
    if (grant) {
        for (const CampaignHouse& h : c.houses) {
            if (std::find(h.privileges.begin(), h.privileges.end(), key) != h.privileges.end()) {
                return Status::err(perr(ErrorCode::InvalidArgument, "privilege", "privilege_taken", key));
            }
        }
        if (own.size() >= 2) return Status::err(perr(ErrorCode::InvalidArgument, "house", "too_many_privileges", std::to_string(house)));
        own.push_back(key);
        std::sort(own.begin(), own.end());
        c.houses[house].favour = std::min(100, c.houses[house].favour + 15);
        for (std::size_t h = 0; h < c.houses.size(); ++h) {
            if (h == house) continue;
            // Rivals take it as an insult, friends are glad.
            const std::int32_t by = static_cast<std::int32_t>(h) == c.houses[house].rival ? -8 : static_cast<std::int32_t>(h) == c.houses[house].kin ? 3 : -3;
            c.houses[h].favour = clamp32(c.houses[h].favour + by, 0, 100);
        }
    } else {
        if (it == own.end()) return Status::err(perr(ErrorCode::InvalidArgument, "privilege", "privilege_not_held", key));
        if (c.concord < 10) return Status::err(perr(ErrorCode::InsufficientResource, "concord", "insufficient_concord", "10"));
        own.erase(it);
        c.concord -= 8;
        c.houses[house].favour = std::max(0, c.houses[house].favour - 25);
    }
    return Status::success();
}

Status Campaign::Impl::exec_back_house(u32 actor, u32 house) {
    if (!politics.enabled) return Status::err(perr(ErrorCode::InvalidArgument, "kind", "politics_disabled", ""));
    CampaignCountryState& c = country(actor);
    if (house >= c.houses.size()) return Status::err(perr(ErrorCode::InvalidReference, "house", "unknown_house", std::to_string(house)));
    if (c.next_election == 0) return Status::err(perr(ErrorCode::InvalidArgument, "house", "no_election", ""));
    if (c.backed_house >= 0) return Status::err(perr(ErrorCode::InvalidArgument, "house", "already_backed", std::to_string(c.backed_house)));
    if (c.influence < 5) return Status::err(perr(ErrorCode::InsufficientResource, "influence", "insufficient_influence", "5"));
    c.influence -= 5;
    c.backed_house = static_cast<std::int32_t>(house);
    return Status::success();
}

Status Campaign::Impl::exec_hold_games(u32 actor) {
    if (!politics.enabled) return Status::err(perr(ErrorCode::InvalidArgument, "kind", "politics_disabled", ""));
    CampaignCountryState& c = country(actor);
    if (c.games_season != 0 && season < c.games_season + 4) {
        return Status::err(perr(ErrorCode::InvalidArgument, "games", "games_cooldown", std::to_string(c.games_season + 4)));
    }
    const i64 cost = games_cost(c);
    if (ledger.balance(c.gold_account) < cost) return Status::err(perr(ErrorCode::InsufficientResource, "gold", "insufficient_gold", "games"));
    (void)ledger.post(strategy::Currency::Gold, c.gold_account, ledger.system_account(strategy::Currency::Gold), cost, "games", season);
    c.games_season = season;
    change_authority(c.id, 3, "games");
    c.concord = std::min(100, c.concord + 10);
    return Status::success();
}

i64 Campaign::Impl::games_cost(const CampaignCountryState& c) const {
    i64 cities = 0;
    for (const CampaignProvinceState& p : provinces) cities += p.owner == c.id ? 1 : 0;
    return (20 + 6 * cities) * 1000;
}

// A marriage between ruling houses: sixteen seasons of better relations.
Status Campaign::Impl::exec_marriage(u32 actor, u32 other) {
    if (!politics.enabled) return Status::err(perr(ErrorCode::InvalidArgument, "kind", "politics_disabled", ""));
    if (other == 0 || other > countries.size() || other == actor || country(other).eliminated) {
        return Status::err(perr(ErrorCode::InvalidReference, "enemy", "unknown_country", std::to_string(other)));
    }
    if (at_war(actor, other)) return Status::err(perr(ErrorCode::InvalidArgument, "enemy", "at_war", std::to_string(other)));
    const u32 lo = std::min(actor, other), hi = std::max(actor, other);
    for (const CampaignRelationEffect& e : relation_effects) {
        if (e.a == lo && e.b == hi && e.kind == "marriage" && season < e.until_season) {
            return Status::err(perr(ErrorCode::InvalidArgument, "enemy", "already_related", std::to_string(other)));
        }
    }
    if (relation_value(actor, other) < -10) return Status::err(perr(ErrorCode::InsufficientResource, "enemy", "marriage_refused", std::to_string(other)));
    CampaignCountryState& c = country(actor);
    if (c.influence < 6) return Status::err(perr(ErrorCode::InsufficientResource, "influence", "insufficient_influence", "6"));
    c.influence -= 6;
    add_relation_effect(actor, other, 25, "marriage", season, season + 16);
    if (c.ruling_house < c.houses.size()) c.houses[c.ruling_house].favour = std::min(100, c.houses[c.ruling_house].favour + 5);
    add_log("marriage:" + c.key + ":" + country(other).key);
    return Status::success();
}

// --- AI ---

void Campaign::Impl::run_ai_politics(u32 cid, const CampaignAiStyle& style) {
    CampaignCountryState& c = country(cid);
    if (!c.event.key.empty()) ai_political_event(c);
    run_ai_generations(cid, style);
    if (const CampaignPerson* r = politics.leaders.enabled ? holder(cid, Office::Ruler, 0) : nullptr) {
        // A soldier on the throne goes to war himself and comes home with the peace.
        const bool war = !enemies_of(cid).empty();
        if (!war) {
            c.ruler_army = 0;
        } else if (c.ruler_army == 0 && skill(*r, kCommand) >= 4) {
            const CampaignArmyState* best = nullptr;
            for (const CampaignArmyState& a : armies) {
                if (a.country == cid && army_alive_check(a) && (!best || army_strength(a) > army_strength(*best))) best = &a;
            }
            if (best) (void)exec_appoint(cid, r->id, "general", best->id);
        }
    }
    fill_offices(cid, true);
    run_ai_laws(cid, style);
    // Buy off the most dangerous house, take a useless privilege back when all is calm.
    const CampaignHouse* worst = nullptr;
    for (const CampaignHouse& h : c.houses) {
        if (h.influence >= 30 && h.favour < 30 && (!worst || h.favour < worst->favour)) worst = &h;
    }
    if (worst) {
        const u32 house = static_cast<u32>(worst - c.houses.data());
        // Rulers do not always see the danger in time.
        const bool notices = Rng::derive(seed, RngTask::Ai, season, kSeasonStream + 10 + cid).bounded(100) < 30;
        for (const PolPrivilege& p : politics.privileges) {
            if (!notices) break;
            if (exec_privilege(cid, house, p.key, true).ok()) break;
        }
    }
    const i64 gold = ledger.balance(c.gold_account);
    if (c.concord < 45 && gold > games_cost(c) + (style.gold_reserve + 20) * 1000LL) (void)exec_hold_games(cid);
    if (style.embassies && c.influence >= 20 && season % 4 == cid % 4) {
        u32 best = 0;
        for (const CampaignCountryState& o : countries) {
            if (o.id == cid || o.eliminated || at_war(cid, o.id)) continue;
            if (best == 0 || relation_value(cid, o.id) > relation_value(cid, best)) best = o.id;
        }
        if (best != 0) (void)exec_marriage(cid, best);
    }
}

}  // namespace sim::imperium
