// The realm layer (scenario "realm"): building chains with levels, city slots, prosperity, taxes,
// goods, provincial policies, uprisings, reforms, traditions of faith, temples, piety and rites.
// Every number is scenario data; a scenario without the block keeps the simple stage-5 economy.

#include <algorithm>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "campaign/campaign_internal.hpp"

namespace sim::imperium {

using foundation::Error;
using foundation::ErrorCode;
using foundation::Rng;
using foundation::RngTask;
using foundation::Status;

namespace {

using i64 = std::int64_t;
using u32 = std::uint32_t;

const char* const kEffectNames[kRealmEffectCount] = {
    "gold",       "grain",      "loyalty",       "growth",          "prosperity",       "defence",
    "recruit_xp", "faith",      "research",      "influence",       "piety",            "trade",
    "tax_pct",    "recruits_pct", "tolerance",   "build_discount",  "recruit_discount", "upkeep_discount",
    "morale",     "foot_xp",    "horse_xp",      "foot_discount",   "horse_discount",
};

Error rerr(ErrorCode code, const std::string& field, const std::string& key, const std::string& detail = {}) {
    return foundation::make_error(code, field, key, detail);
}

bool contains(const std::vector<std::string>& v, const std::string& key) {
    return std::find(v.begin(), v.end(), key) != v.end();
}

std::int32_t clamp32(i64 v, i64 lo, i64 hi) { return static_cast<std::int32_t>(std::max(lo, std::min(hi, v))); }

// Sums over a whole country rather than per city.
bool country_wide(RealmEffect e) {
    switch (e) {
        case RealmEffect::Research:
        case RealmEffect::Influence:
        case RealmEffect::Piety:
        case RealmEffect::Trade:
            return true;
        default:
            return false;
    }
}

}  // namespace

const char* realm_effect_name(int index) { return kEffectNames[index]; }

int arm_of(const CampaignUnitType& u) {
    if (u.siege > 0 || (u.traits & (tactics::kTraitElephant | tactics::kTraitArtillery)) != 0) return -1;
    if ((u.traits & (tactics::kTraitCavalry | tactics::kTraitChariot)) != 0) return kHorse;
    return (u.traits & tactics::kTraitRanged) != 0 ? kMissile : kFoot;
}
int arm_from(const std::string& name) { return name == "foot" ? kFoot : name == "missile" ? kMissile : name == "horse" ? kHorse : -1; }

RealmEffects& operator+=(RealmEffects& a, const RealmEffects& b) {
    for (std::size_t i = 0; i < a.size(); ++i) a[i] += b[i];
    return a;
}

// --- lookups ---

const RealmChain* CampaignRealm::chain(const std::string& key) const {
    for (const RealmChain& c : chains) {
        if (c.key == key) return &c;
    }
    return nullptr;
}
const RealmReform* CampaignRealm::reform(const std::string& key) const {
    for (const RealmReform& r : reforms) {
        if (r.key == key) return &r;
    }
    return nullptr;
}
const RealmGod* CampaignRealm::god(const std::string& key) const {
    for (const RealmGod& g : gods) {
        if (g.key == key) return &g;
    }
    return nullptr;
}
int CampaignRealm::tradition_of(const std::string& culture) const {
    auto it = culture_tradition.find(culture);
    return it == culture_tradition.end() ? 0 : it->second;
}

std::int32_t Campaign::Impl::building_level(const CampaignProvinceState& p, const std::string& key) const {
    if (!has_building(p, key.c_str())) return 0;
    auto it = p.levels.find(key);
    return it == p.levels.end() ? 1 : it->second;
}

std::int32_t Campaign::Impl::city_slots(const CampaignProvinceState& p) const {
    std::int32_t slots = 3;
    for (const auto& [population, count] : realm.slots) {
        if (p.population >= population) slots = count;
    }
    return slots + (effective_capital(p.owner) == p.id ? 1 : 0);
}

RealmEffects Campaign::Impl::country_effects(u32 country_id) const {
    const CampaignCountryState& c = country(country_id);
    RealmEffects sum{};
    for (const std::string& key : c.reforms) {
        if (const RealmReform* r = realm.reform(key)) sum += r->effects;
    }
    if (!c.rite.empty() && season < c.rite_until) {
        if (const RealmGod* g = realm.god(c.rite)) sum += g->rite;
    }
    if (politics.enabled) sum += politics_effects(c);
    // Own land and partners of recent paid agreements (the rule of has_good_access, in one pass).
    std::vector<std::uint8_t> source(countries.size() + 1, 0);
    source[country_id] = 1;
    for (const CampaignTradeState& t : trades) {
        if (!t.active || !t.paid || t.last_paid_season == 0 || season > t.last_paid_season + 1) continue;
        if (t.buyer == country_id) source[t.seller] = 1;
        if (t.seller == country_id) source[t.buyer] = 1;
    }
    for (const auto& [goods, effects] : realm.goods) {
        for (const CampaignProvinceState& p : provinces) {
            if (p.owner != p.controller || !source[p.owner] || p.goods != goods) continue;
            sum += effects;
            break;
        }
    }
    if (c.piety >= realm.piety_high) sum[static_cast<int>(RealmEffect::Loyalty)] += 1;
    if (c.piety <= realm.piety_low) sum[static_cast<int>(RealmEffect::Loyalty)] -= 1;
    for (const CampaignProvinceState& p : provinces) {
        if (p.owner != country_id || p.controller != country_id) continue;
        const RealmEffects local = building_effects(p);
        for (int i = 0; i < kRealmEffectCount; ++i) {
            if (country_wide(static_cast<RealmEffect>(i))) sum[i] += local[i];
        }
    }
    sum += country_id == player_country ? realm.difficulty.player : realm.difficulty.others;
    return sum;
}

RealmEffects Campaign::Impl::building_effects(const CampaignProvinceState& p) const {
    RealmEffects sum{};
    for (const std::string& key : p.buildings) {
        const RealmChain* chain = realm.chain(key);
        if (!chain) continue;
        const std::int32_t level = std::min<std::int32_t>(building_level(p, key), static_cast<std::int32_t>(chain->levels.size()));
        sum += chain->levels[static_cast<std::size_t>(level - 1)].effects;
    }
    return sum;
}

// What acts in one city: its own buildings plus everything the country grants to each city.
RealmEffects Campaign::Impl::city_effects(const CampaignProvinceState& p, const RealmEffects& of_country) const {
    RealmEffects sum = building_effects(p);
    for (int i = 0; i < kRealmEffectCount; ++i) {
        if (!country_wide(static_cast<RealmEffect>(i))) sum[i] += of_country[i];
    }
    if (politics.enabled) {
        if (const CampaignPerson* g = holder(p.owner, Office::Governor, p.id)) sum[static_cast<int>(RealmEffect::Gold)] += skill(*g, kStewardship);
    }
    return sum;
}

std::int32_t Campaign::Impl::city_effect(const CampaignProvinceState& p, RealmEffect e) const {
    return city_effects(p, country_effects(p.owner))[static_cast<int>(e)];
}

// --- budget: one calculation for the season, the AI and the interface ---

RealmBudget Campaign::Impl::realm_budget(u32 country_id) const {
    const CampaignCountryState& c = country(country_id);
    const RealmEffects ce = country_effects(country_id);
    auto of = [&](RealmEffect e) { return static_cast<i64>(ce[static_cast<int>(e)]); };
    RealmBudget b;
    b.city_gold.assign(provinces.size() + 1, 0);
    b.city_grain.assign(provinces.size() + 1, 0);
    std::vector<u32> monopoly(realm.goods.size(), 0);
    for (std::size_t g = 0; realm.market && g < monopoly.size(); ++g) {
        std::int32_t share = 0;
        const u32 leader = market_leader(g, share);
        if (share >= realm.monopoly_share) monopoly[g] = leader;
    }
    for (const CampaignHouse& h : c.houses) b.loans += std::min(h.loan_milli, h.loan_payment_milli);
    i64 controlled = 0;
    for (const CampaignProvinceState& p : provinces) {
        if (p.owner != c.id || p.controller != c.id) continue;
        ++controlled;
        const RealmEffects e = city_effects(p, ce);
        const i64 base = std::min<i64>(p.population, 20000) + std::max<i64>(p.population - 20000, 0) / 4;
        i64 tax = base * c.tax_rate_bp / 10000 * (100 - p.autonomy) / 100 * p.loyalty / 100;
        tax = tax * p.prosperity / 100 * (100 + e[static_cast<int>(RealmEffect::TaxPct)]) / 100;
        const i64 industry = static_cast<i64>(e[static_cast<int>(RealmEffect::Gold)]) * 1000;
        i64 goods = 0;
        if (const int g = realm.market ? goods_index(p.goods) : -1; g >= 0) {
            const std::size_t at = static_cast<std::size_t>(g);
            goods = goods_output(p) * realm.goods_price[at] / 10000 * prices[at] / 100;
            if (monopoly[at] == c.id) goods = goods * (100 + realm.monopoly_pct) / 100;
        }
        // Goods that wait in a blockaded harbour are not sold.
        if (c.blockaded_by != 0 && p.coast) goods = goods * (100 - naval.blockade_pct) / 100;
        i64 upkeep = 0;
        for (const std::string& key : p.buildings) {
            const RealmChain* chain = realm.chain(key);
            if (chain) upkeep += chain->levels[static_cast<std::size_t>(building_level(p, key) - 1)].upkeep_milli;
        }
        i64 grain = 2000 + static_cast<i64>(e[static_cast<int>(RealmEffect::Grain)]) * 1000 + (p.goods == "grain" ? 3000 : 0);
        if (is_autumn()) grain += 2000 * building_level(p, "farm");
        grain = std::max<i64>(0, grain);
        const i64 eaten = p.population / 5;
        b.taxes += tax;
        b.industry += industry;
        b.goods += goods;
        b.buildings += upkeep;
        b.harvest += grain;
        b.cities += eaten;
        b.city_gold[p.id] = tax + industry + goods - upkeep;
        b.city_grain[p.id] = grain - eaten;
    }
    b.administration = (controlled + 2 * std::max<i64>(0, controlled - 8)) * 1000;
    for (const CampaignTradeState& t : trades) {
        if (!t.active || (t.buyer != c.id && t.seller != c.id)) continue;
        b.trade += trade_gain(c.id, t.buyer == c.id ? t.seller : t.buyer, ce[static_cast<int>(RealmEffect::Trade)]) + (t.seller == c.id ? t.gold_per_season_milli : -t.gold_per_season_milli);
    }
    b.fleet = naval.enabled ? c.ships * naval.ship_upkeep_milli / (c.crisis ? 2 : 1) : 0;
    std::vector<std::pair<i64, u32>> pay;
    for (const CampaignRegimentState& r : regiments) {
        const CampaignArmyState* a = r.men > 0 ? army(r.army) : nullptr;
        const CampaignUnitType* u = a && a->country == c.id ? unit(r.unit_key) : nullptr;
        if (!u) continue;
        pay.emplace_back(u->upkeep_gold_milli, r.id);
        b.rations += ration(*a, *u);
    }
    std::sort(pay.begin(), pay.end(), [](const auto& x, const auto& y) {
        return x.first != y.first ? x.first > y.first : x.second < y.second;
    });
    for (std::size_t i = 0; i < pay.size(); ++i) b.army += pay[i].first * (static_cast<i64>(i) < 4 + 2 * controlled ? 1 : 2);
    b.army = b.army * (100 - std::min<i64>(50, of(RealmEffect::UpkeepDiscount))) / 100;
    if (c.crisis) b.army /= 2;
    if (realm.hoard_from > 0) {
        b.waste = std::max<i64>(0, ledger.balance(c.gold_account) - realm.hoard_from * 1000LL) * realm.hoard_loss_pct / 100;
    }
    if (realm.granary_from > 0) {
        b.spoiled = std::max<i64>(0, ledger.balance(c.grain_account) - realm.granary_from * 1000LL) * realm.granary_loss_pct / 100;
    }
    if (diplomacy.enabled) {
        if (c.overlord != 0) b.tribute = -b.taxes * diplomacy.vassal_tribute_pct / 100;
        for (u32 v : vassals_of(c.id)) b.tribute += realm_budget(v).taxes * diplomacy.vassal_tribute_pct / 100;
    }
    b.research = std::max<i64>(1, realm.research_base + of(RealmEffect::Research));
    b.influence = 2 + of(RealmEffect::Influence);
    const u32 cap = effective_capital(c.id);
    if (cap != 0 && province(cap).owner == c.id && province(cap).controller == c.id) b.influence += 1;
    b.piety = std::min<i64>(realm.piety_gain_cap, of(RealmEffect::Piety)) - realm.piety_decay;
    return b;
}

std::int32_t Campaign::Impl::reform_cost(const CampaignCountryState& c, const RealmReform& r) const {
    return r.cost * (100 + realm.reform_step_pct * static_cast<std::int32_t>(c.reforms.size())) / 100;
}

bool Campaign::Impl::has_reform(const CampaignCountryState& c, const std::string& any_of) const {
    for (std::size_t from = 0; from <= any_of.size();) {
        const std::size_t to = std::min(any_of.find('|', from), any_of.size());
        if (contains(c.reforms, any_of.substr(from, to - from))) return true;
        from = to + 1;
    }
    return false;
}

const RealmReform* Campaign::Impl::reform_against(const CampaignCountryState& c, const RealmReform& r) const {
    if (r.pair.empty()) return nullptr;
    for (const std::string& key : c.reforms) {
        const RealmReform* other = realm.reform(key);
        if (other && other->pair == r.pair && other->key != r.key) return other;
    }
    return nullptr;
}

bool Campaign::Impl::reform_ours(const CampaignCountryState& c, const RealmReform& r) const {
    return (r.cultures.empty() && r.countries.empty()) || contains(r.cultures, c.culture) || contains(r.countries, c.key);
}

bool Campaign::Impl::reform_settled(const CampaignCountryState& c, const std::string& key) const {
    const RealmReform* r = realm.reform(key);
    return contains(c.reforms, key) || (r && reform_against(c, *r) != nullptr);
}

// --- how the peoples fight ---

const RealmMuster* Campaign::Impl::muster_of(u32 country_id) const {
    const CampaignCountryState& c = country(country_id);
    for (const RealmMuster& m : realm.musters) {
        if (contains(m.countries, c.key)) return &m;
    }
    for (const RealmMuster& m : realm.musters) {
        if (contains(m.cultures, c.culture)) return &m;
    }
    return nullptr;
}

std::int32_t Campaign::Impl::arm_skill(u32 country_id, int arm) const {
    const RealmMuster* m = arm >= 0 ? muster_of(country_id) : nullptr;
    return m ? m->skill[static_cast<std::size_t>(arm)] : 3;
}

std::int32_t Campaign::Impl::school_limit(u32 country_id, const RealmChain& chain) const {
    const std::int32_t all = static_cast<std::int32_t>(chain.levels.size());
    if (chain.arm < 0 || realm.musters.empty()) return all;
    return std::min(all, realm.muster_level[static_cast<std::size_t>(arm_skill(country_id, chain.arm) - 1)]);
}

// What the regiment costs in this city: the custom of the people, the season, the schools of the city, the reforms.
i64 Campaign::Impl::recruit_cost(u32 actor, const CampaignProvinceState& p, const CampaignUnitType& u) const {
    i64 cost = u.cost_gold_milli;
    if (is_spring()) cost = cost * 9 / 10;
    if (!realm.enabled || u.mercenary) return cost;
    const RealmEffects e = city_effects(p, country_effects(p.owner));
    const int arm = arm_of(u);
    std::int32_t off = e[static_cast<int>(RealmEffect::RecruitDiscount)];
    if (arm == kHorse) off += e[static_cast<int>(RealmEffect::HorseDiscount)];
    else if (arm >= 0) off += e[static_cast<int>(RealmEffect::FootDiscount)];
    if (!realm.musters.empty() && arm >= 0) cost = cost * realm.muster_cost[static_cast<std::size_t>(arm_skill(actor, arm) - 1)] / 100;
    return cost * (100 - std::min(50, off)) / 100;
}

std::int32_t Campaign::Impl::recruit_experience(u32 country_id, const CampaignProvinceState& p, const CampaignUnitType& u) const {
    if (!realm.enabled || u.mercenary) return u.experience;
    const RealmEffects e = city_effects(p, country_effects(p.owner));
    const int arm = arm_of(u);
    std::int32_t xp = u.experience + e[static_cast<int>(RealmEffect::RecruitXp)];
    if (arm == kHorse) xp += e[static_cast<int>(RealmEffect::HorseXp)];
    else if (arm >= 0) xp += e[static_cast<int>(RealmEffect::FootXp)];
    if (!realm.musters.empty() && arm >= 0) xp += realm.muster_xp[static_cast<std::size_t>(arm_skill(country_id, arm) - 1)];
    return clamp32(xp, 0, 100);
}

void Campaign::Impl::run_realm_budget() {
    const strategy::AccountId sys_gold = ledger.system_account(strategy::Currency::Gold);
    const strategy::AccountId sys_grain = ledger.system_account(strategy::Currency::Grain);
    for (CampaignCountryState& c : countries) {
        if (c.eliminated) continue;
        const RealmBudget b = realm_budget(c.id);
        auto gain = [&](i64 v, const char* why) {
            if (v > 0) (void)ledger.post(strategy::Currency::Gold, sys_gold, c.gold_account, v, why, season);
        };
        // Mandatory expenses may leave the treasury in debt (GDD §05).
        auto pay = [&](i64 v, const char* why) {
            if (v > 0) (void)ledger.post(strategy::Currency::Gold, c.gold_account, sys_gold, v, why, season, true);
        };
        gain(b.taxes, "taxes");
        gain(b.industry, "industry");
        pay(-b.industry, "industry");
        gain(b.goods, "goods");
        gain(b.tribute, "tribute");
        pay(-b.tribute, "tribute");
        pay(b.loans, "creditors");
        pay(b.administration, "administration");
        pay(b.buildings, "buildings");
        pay(b.army, "upkeep");
        pay(b.fleet, "fleet");
        pay(b.waste, "embezzled");
        if (b.spoiled > 0) (void)ledger.post(strategy::Currency::Grain, c.grain_account, sys_grain, b.spoiled, "spoiled", season);
        if (b.harvest > 0) (void)ledger.post(strategy::Currency::Grain, sys_grain, c.grain_account, b.harvest, "harvest", season);
        c.influence = clamp32(static_cast<i64>(c.influence) + b.influence, 0, 50);
        c.piety = clamp32(static_cast<i64>(c.piety) + b.piety, 0, 100);
        if (!c.rite.empty() && season + 1 >= c.rite_until) {
            add_house_log(c.id, "rite_ended:" + c.key + ":" + c.rite);
            c.rite.clear();
            c.rite_until = 0;
        }
        // Reforms: progress is kept while no reform is chosen, up to the price of one season's work.
        c.reform_points += static_cast<std::int32_t>(b.research);
        const RealmReform* r = c.reform.empty() ? nullptr : realm.reform(c.reform);
        if (!r) {
            c.reform_points = std::min<std::int32_t>(c.reform_points, static_cast<std::int32_t>(2 * b.research));
        } else if (c.reform_points >= reform_cost(c, *r)) {
            c.reform_points -= reform_cost(c, *r);
            c.reforms.push_back(r->key);
            std::sort(c.reforms.begin(), c.reforms.end());
            c.reform.clear();
            add_house_log(c.id, "reform_done:" + c.key + ":" + r->key);
            for (CampaignProvinceState& p : provinces) {
                if (p.owner == c.id) refresh_defence(p);
            }
        }
    }
    run_trade_payments();
    // Merchants of both partners earn on every agreement that worked this season.
    for (const CampaignTradeState& t : trades) {
        if (t.last_paid_season != season) continue;
        for (u32 id : {t.buyer, t.seller}) {
            const i64 v = trade_gain(id, id == t.buyer ? t.seller : t.buyer, country_effects(id)[static_cast<int>(RealmEffect::Trade)]);
            if (v > 0) (void)ledger.post(strategy::Currency::Gold, sys_gold, country(id).gold_account, v, "merchants", season);
        }
    }
    run_market();
}

// --- the market ---

int Campaign::Impl::goods_index(const std::string& key) const {
    for (std::size_t i = 0; i < realm.goods.size(); ++i) {
        if (realm.goods[i].first == key) return static_cast<int>(i);
    }
    return -1;
}

i64 Campaign::Impl::goods_output(const CampaignProvinceState& p) const {
    if (p.goods.empty() || p.owner != p.controller || p.besieged) return 0;
    return static_cast<i64>(p.population) * p.prosperity / 100;
}

// Every few years something is short or plentiful everywhere; which and how depends on the seed only.
std::int32_t Campaign::Impl::market_shock(std::size_t good, u32 at_season) const {
    if (!realm.market || realm.shock_seasons == 0 || at_season <= realm.shock_seasons) return 0;
    Rng rng = Rng::derive(seed, RngTask::Events, at_season / realm.shock_seasons, 9000);
    const u32 up = rng.bounded(static_cast<u32>(realm.goods.size()));
    const u32 down = rng.bounded(static_cast<u32>(realm.goods.size()));
    if (good == up) return realm.shock_pct;
    return good == down ? -realm.shock_pct / 2 : 0;
}

// Scarce goods are dear: the price follows the usual share of a good over its present one, wars and shocks.
std::int32_t Campaign::Impl::price_target(std::size_t good) const {
    i64 all = 0, own = 0;
    for (const CampaignProvinceState& p : provinces) {
        const i64 out = goods_output(p);
        all += out;
        if (p.goods == realm.goods[good].first) own += out;
    }
    const i64 fair = all / std::max<i64>(1, static_cast<i64>(realm.goods.size()));
    i64 pct = own > 0 ? 50 + 50 * fair / own : 200;
    i64 fought = 0;
    for (const CampaignWarState& w : wars) fought += w.active ? 1 : 0;
    pct += realm.goods_war[good] * std::min<i64>(4, fought) + market_shock(good, season);
    return clamp32(pct, 50, 220);
}

u32 Campaign::Impl::market_leader(std::size_t good, std::int32_t& share) const {
    std::vector<i64> by(countries.size() + 1, 0);
    i64 all = 0;
    for (const CampaignProvinceState& p : provinces) {
        if (p.goods != realm.goods[good].first) continue;
        const i64 out = goods_output(p);
        by[p.owner] += out;
        all += out;
    }
    u32 best = 0;
    for (u32 id = 1; id < by.size(); ++id) {
        if (by[id] > 0 && (best == 0 || by[id] > by[best])) best = id;
    }
    share = best != 0 ? static_cast<std::int32_t>(100 * by[best] / all) : 0;
    return best;
}

// What the merchants of a country bring home: more for every good the partner does not have.
i64 Campaign::Impl::trade_gain(u32 country_id, u32 partner, std::int32_t trade_effect) const {
    i64 v = (realm.trade_base + std::min(realm.trade_cap, trade_effect)) * 1000LL;
    for (std::size_t g = 0; realm.market && g < realm.goods.size(); ++g) {
        bool own = false, theirs = false;
        for (const CampaignProvinceState& p : provinces) {
            if (p.goods != realm.goods[g].first || p.owner != p.controller) continue;
            own = own || p.owner == country_id;
            theirs = theirs || p.owner == partner;
        }
        if (own && !theirs) v += realm.export_milli * prices[g] / 100;
    }
    if (naval.enabled && (country(country_id).blockaded_by != 0 || country(partner).blockaded_by != 0)) v = v * (100 - naval.blockade_pct) / 100;
    return v;
}

void Campaign::Impl::run_market() {
    if (!realm.market) return;
    for (std::size_t g = 0; g < prices.size(); ++g) {
        prices[g] += clamp32(price_target(g) - prices[g], -realm.market_step, realm.market_step);
        const std::int32_t next = market_shock(g, season + 1);
        if (next != 0 && next != market_shock(g, season)) add_log("market:" + realm.goods[g].first + ":" + std::to_string(next));
    }
}

// --- P6: growth and recruits ---

void Campaign::Impl::run_realm_growth(CampaignCountryState& c) {
    const RealmEffects ce = country_effects(c.id);
    i64 eligible = 0;
    for (CampaignProvinceState& p : provinces) {
        if (p.owner != c.id || p.controller != c.id) continue;
        if (p.famine || p.loyalty >= 50) {
            const i64 rate = p.famine ? -10 : std::max<i64>(0, 3 + city_effects(p, ce)[static_cast<int>(RealmEffect::Growth)]);
            const i64 total = static_cast<i64>(p.population) * (rate < 0 ? -rate : rate) + p.growth_remainder_milli;
            const std::int32_t delta = static_cast<std::int32_t>(std::min<i64>(total / 1000, p.famine ? p.population : 1000000));
            p.growth_remainder_milli = static_cast<std::int32_t>(total % 1000);
            p.population += p.famine ? -delta : delta;
        }
        if (p.loyalty < 50) continue;
        eligible += p.population;
        const i64 total = static_cast<i64>(p.population) * (100 + ce[static_cast<int>(RealmEffect::RecruitsPct)]) / 100 + p.recruit_remainder_milli;
        c.recruits += static_cast<std::int32_t>(total / 1000);
        p.recruit_remainder_milli = static_cast<std::int32_t>(total % 1000);
    }
    c.recruits = static_cast<std::int32_t>(std::min<i64>(c.recruits, eligible * 5 / 100));
}

// --- P8: loyalty, prosperity, faith, uprisings ---

std::vector<std::pair<std::string, std::int32_t>> Campaign::Impl::loyalty_parts(const CampaignProvinceState& p,
                                                                                const RealmEffects& of_country) const {
    const CampaignCountryState& c = country(p.owner);
    std::vector<std::pair<std::string, std::int32_t>> parts;
    auto add = [&](const char* key, i64 v) {
        if (v != 0) parts.emplace_back(key, static_cast<std::int32_t>(v));
    };
    static const std::int32_t kPolicy[] = {1, 4, 1, -2};  // scenario default, self-rule, ordinary, direct rule
    add("policy", kPolicy[p.policy]);
    add("buildings", building_effects(p)[static_cast<int>(RealmEffect::Loyalty)]);
    add("realm", of_country[static_cast<int>(RealmEffect::Loyalty)]);
    int garrison = 0;
    for (const CampaignArmyState& a : armies) {
        if (a.country != c.id || a.province != p.id || !army_alive_check(a)) continue;
        for (const CampaignRegimentState& r : regiments) garrison += r.army == a.id && r.men > 0 ? 1 : 0;
    }
    if (garrison >= 2) add("garrison", 2);
    if (politics.enabled) {
        if (const CampaignPerson* g = holder(c.id, Office::Governor, p.id)) add("governor", 1 + skill(*g, kCharm) / 2);
        // The city of a great house loves the state as much as the house does.
        i64 home = 0;
        for (const CampaignHouse& h : c.houses) {
            if (h.seat == p.id) home += h.plot > 0 ? -4 : house_content(h) ? 2 : h.favour < 30 ? -2 : 0;
        }
        add("house", home);
    }
    if (c.tax_rate_bp <= 7500) add("taxes", 2);
    else if (c.tax_rate_bp >= 12500) add("taxes", -2);
    const std::int32_t foreign = 100 - p.faith[static_cast<std::size_t>(realm.tradition_of(c.culture))];
    const i64 tolerance = std::min<i64>(100, of_country[static_cast<int>(RealmEffect::Tolerance)]);
    add("faith", -(foreign * (100 - tolerance) / 100 / 20));
    if (p.conquered_season != 0 && season < p.conquered_season + 4) add("conquest", -3);
    if (p.famine) add("famine", -5);
    if (c.war_exhaustion >= 5) add("war", -2);
    if (p.prosperity < 60) add("poverty", -1);
    add("crowding", -std::max(0, (p.population - 20000) / 10000));
    // People get used to a good life: the happier the city, the more it takes to please it further.
    if (p.loyalty > 60) add("expectations", -((p.loyalty - 60 + realm.expectation_step - 1) / realm.expectation_step));
    if (realm.hoard_from > 0) add("luxury", -std::max(0, (p.prosperity - 100) / 15));  // riches breed envy in a long campaign
    return parts;
}

std::int32_t Campaign::Impl::prosperity_target(const CampaignProvinceState& p, const RealmEffects& of_country) const {
    const CampaignCountryState& c = country(p.owner);
    i64 v = 85 + city_effects(p, of_country)[static_cast<int>(RealmEffect::Prosperity)];
    if (c.tax_rate_bp <= 7500) v += 10;
    else if (c.tax_rate_bp >= 12500) v -= 15;
    if (!p.goods.empty()) v += 5;
    if (p.famine) v -= 25;
    if (p.besieged) v -= 20;
    v -= 2 * c.war_exhaustion;
    return clamp32(v, 20, 200);
}

void Campaign::Impl::run_realm_politics(const CampaignCountryState& c) {
    const RealmEffects ce = country_effects(c.id);
    const std::size_t state = static_cast<std::size_t>(realm.tradition_of(c.culture));
    for (CampaignProvinceState& p : provinces) {
        if (p.owner != c.id) continue;
        if (p.controller != c.id) {
            p.prosperity = std::max(20, p.prosperity - 6);  // occupation ruins the city
            continue;
        }
        std::int32_t delta = 0;
        for (const auto& part : loyalty_parts(p, ce)) delta += part.second;
        p.loyalty = clamp32(static_cast<i64>(p.loyalty) + delta, 0, 100);

        const std::int32_t target = prosperity_target(p, ce);
        p.prosperity += std::max(-6, std::min(4, target - p.prosperity));

        static const std::int32_t kAutonomy[] = {-1, 60, 30, 10};
        if (kAutonomy[p.policy] >= 0) p.autonomy += std::max(-10, std::min(10, kAutonomy[p.policy] - p.autonomy));

        // The faith of the rulers spreads on its own, much faster from temples.
        i64 spread = 1 + city_effects(p, ce)[static_cast<int>(RealmEffect::Faith)] + (p.policy == 3 ? 2 : 0) - (p.policy == 1 ? 1 : 0);
        while (spread > 0 && p.faith[state] < 100) {
            std::size_t from = state == 0 ? 1 : 0;
            for (std::size_t i = 0; i < p.faith.size(); ++i) {
                if (i != state && p.faith[i] > p.faith[from]) from = i;
            }
            const std::int32_t take = static_cast<std::int32_t>(std::min<i64>(spread, p.faith[from]));
            if (take <= 0) break;
            p.faith[from] -= take;
            p.faith[state] += take;
            spread -= take;
        }

        p.unrest = p.loyalty < 25 ? p.unrest + 1 : 0;
        if (p.unrest >= 2) uprising(p);
        else if (p.unrest == 1) add_log("unrest:" + p.key);
    }
}

// Two seasons below 25 loyalty (GDD §13). A strong garrison puts the uprising down; otherwise the
// city joins the living country of its own culture, or is left devastated when there is none.
void Campaign::Impl::uprising(CampaignProvinceState& p) {
    int garrison = 0;
    for (const CampaignArmyState& a : armies) {
        if (a.country != p.owner || a.province != p.id || !army_alive_check(a)) continue;
        for (const CampaignRegimentState& r : regiments) garrison += r.army == a.id && r.men >= 50 ? 1 : 0;
    }
    const u32 owner = p.owner;
    p.unrest = 0;
    p.prosperity = std::max(20, p.prosperity - 25);
    u32 kin = 0;
    for (const CampaignCountryState& o : countries) {
        if (o.id != owner && !o.eliminated && o.culture == p.culture) kin = o.id;
    }
    int owned = 0;
    for (const CampaignProvinceState& q : provinces) owned += q.owner == owner ? 1 : 0;
    if (garrison >= 3 || kin == 0 || owned <= 1) {
        p.loyalty = 40;
        add_log("uprising_crushed:" + p.key + ":" + country(owner).key);
        return;
    }
    add_log("uprising:" + p.key + ":" + country(owner).key + ":" + country(kin).key);
    transfer_city(p, kin);
    p.loyalty = 60;
    p.autonomy = 30;
    p.conquered_season = 0;
}

void Campaign::Impl::refresh_defence(CampaignProvinceState& p) {
    if (!realm.enabled) return;
    const std::int32_t before = p.max_resilience;
    p.max_resilience = clamp32(2 + city_effect(p, RealmEffect::Defence), 2, 12);
    p.resilience = std::max(0, std::min(p.max_resilience, p.resilience + std::max(0, p.max_resilience - before)));
}

// --- orders ---

i64 Campaign::Impl::realm_build_cost(const CampaignProvinceState& p, const std::string& key) const {
    const RealmChain* chain = realm.chain(key);
    const std::size_t level = static_cast<std::size_t>(building_level(p, key));
    if (!chain || level >= chain->levels.size()) return 0;
    const i64 off = std::min(50, country_effects(p.owner)[static_cast<int>(RealmEffect::BuildDiscount)]);
    return chain->levels[level].cost_milli * (100 - off) / 100;
}

Status Campaign::Impl::exec_realm_build(u32 actor, u32 province_id, const std::string& building) {
    if (province_id == 0 || province_id > provinces.size()) {
        return Status::err(rerr(ErrorCode::InvalidReference, "province", "unknown_province", std::to_string(province_id)));
    }
    const RealmChain* chain = realm.chain(building);
    if (!chain) return Status::err(rerr(ErrorCode::InvalidArgument, "building", "unknown_building", building));
    CampaignProvinceState& p = province(province_id);
    CampaignCountryState& c = country(actor);
    if (p.owner != actor || p.controller != actor) {
        return Status::err(rerr(ErrorCode::InvalidArgument, "province", "not_own_controlled", p.key));
    }
    const std::int32_t level = building_level(p, building);
    if (level >= static_cast<std::int32_t>(chain->levels.size())) {
        return Status::err(rerr(ErrorCode::InvalidArgument, "building", "already_built", building));
    }
    if (level >= school_limit(actor, *chain)) return Status::err(rerr(ErrorCode::InvalidArgument, "building", "not_our_way", building));
    if (!p.build_type.empty()) return Status::err(rerr(ErrorCode::InvalidArgument, "building", "build_slot_busy", p.build_type));
    if (level == 0) {
        for (const std::string& other : p.buildings) {
            const RealmChain* oc = realm.chain(other);
            if (oc && !chain->group.empty() && oc->group == chain->group) {
                return Status::err(rerr(ErrorCode::InvalidArgument, "building", "group_occupied", other));
            }
        }
        if (static_cast<std::int32_t>(p.buildings.size()) >= city_slots(p)) {
            return Status::err(rerr(ErrorCode::InvalidArgument, "building", "building_slots_full", p.key));
        }
        if (chain->coast && !p.coast) return Status::err(rerr(ErrorCode::InvalidArgument, "building", "coast_required", p.key));
    }
    const RealmLevel& next = chain->levels[static_cast<std::size_t>(level)];
    if (p.population < next.population) {
        return Status::err(rerr(ErrorCode::InsufficientResource, "building", "population_required", std::to_string(next.population)));
    }
    if (!next.reform.empty() && !has_reform(c, next.reform)) {
        return Status::err(rerr(ErrorCode::InsufficientResource, "building", "reform_required", next.reform));
    }
    if (!next.goods.empty() && !has_good_access(actor, next.goods)) {
        return Status::err(rerr(ErrorCode::InsufficientResource, "building", "resource_required", next.goods));
    }
    if (c.crisis) return Status::err(rerr(ErrorCode::InsufficientResource, "country", "crisis_blocks_orders", "build"));
    const i64 cost = realm_build_cost(p, building);
    if (ledger.balance(c.gold_account) < cost) {
        return Status::err(rerr(ErrorCode::InsufficientResource, "gold", "insufficient_gold", building));
    }
    (void)ledger.post(strategy::Currency::Gold, c.gold_account, ledger.system_account(strategy::Currency::Gold), cost,
                      "build_order:" + p.key + ":" + building, season);
    p.build_type = building;
    p.build_left = next.seasons;
    p.build_cost_milli = cost;
    add_house_log(actor, "build_order:" + p.key + ":" + building);
    return Status::success();
}

std::int32_t Campaign::Impl::great_works(u32 country_id) const {
    std::int32_t n = 0;
    for (const CampaignProvinceState& p : provinces) {
        if (p.owner != country_id) continue;
        for (const auto& [key, level] : p.levels) n += level >= 3 ? 1 : 0;
    }
    return n;
}

void Campaign::Impl::finish_realm_building(CampaignProvinceState& p, const std::string& building) {
    const std::int32_t level = building_level(p, building) + 1;
    if (level == 1) {
        p.buildings.push_back(building);
        std::sort(p.buildings.begin(), p.buildings.end());
    }
    p.levels[building] = level;
    p.build_cost_milli = 0;
    if (building == "walls") p.has_walls = true;
    refresh_defence(p);
    if (level >= 3 && (glory.great_works_max == 0 || great_works(p.owner) <= glory.great_works_max)) award_glory(p.owner, glory.great_work, "great_work", p.id);
    add_house_log(p.owner, "build_done:" + p.key + ":" + building + ":" + std::to_string(level));
}

Status Campaign::Impl::exec_raze(u32 actor, u32 province_id, const std::string& building) {
    if (!realm.enabled) return Status::err(rerr(ErrorCode::InvalidArgument, "kind", "realm_disabled", ""));
    if (province_id == 0 || province_id > provinces.size()) {
        return Status::err(rerr(ErrorCode::InvalidReference, "province", "unknown_province", std::to_string(province_id)));
    }
    CampaignProvinceState& p = province(province_id);
    if (p.owner != actor || p.controller != actor) {
        return Status::err(rerr(ErrorCode::InvalidArgument, "province", "not_own_controlled", p.key));
    }
    if (!has_building(p, building.c_str())) return Status::err(rerr(ErrorCode::InvalidArgument, "building", "not_built", building));
    if (p.build_type == building) return Status::err(rerr(ErrorCode::InvalidArgument, "building", "build_slot_busy", building));
    p.buildings.erase(std::find(p.buildings.begin(), p.buildings.end(), building));
    p.levels.erase(building);
    if (building == "walls") p.has_walls = false;
    const RealmChain* chain = realm.chain(building);
    if (chain && chain->group == "temple") {  // tearing down a temple offends the gods
        country(actor).piety = std::max(0, country(actor).piety - 15);
        p.loyalty = std::max(0, p.loyalty - 5);
    }
    refresh_defence(p);
    add_house_log(actor, "razed:" + p.key + ":" + building);
    return Status::success();
}

Status Campaign::Impl::exec_set_tax(u32 actor, std::int32_t rate_bp) {
    if (!realm.enabled) return Status::err(rerr(ErrorCode::InvalidArgument, "kind", "realm_disabled", ""));
    if (rate_bp != 7500 && rate_bp != 10000 && rate_bp != 12500) {
        return Status::err(rerr(ErrorCode::InvalidArgument, "rate", "out_of_range", std::to_string(rate_bp)));
    }
    country(actor).tax_rate_bp = rate_bp;
    return Status::success();
}

Status Campaign::Impl::exec_set_policy(u32 actor, u32 province_id, std::int32_t policy) {
    if (!realm.enabled) return Status::err(rerr(ErrorCode::InvalidArgument, "kind", "realm_disabled", ""));
    if (province_id == 0 || province_id > provinces.size()) {
        return Status::err(rerr(ErrorCode::InvalidReference, "province", "unknown_province", std::to_string(province_id)));
    }
    if (policy < 1 || policy > 3) return Status::err(rerr(ErrorCode::InvalidArgument, "policy", "out_of_range", std::to_string(policy)));
    CampaignProvinceState& p = province(province_id);
    CampaignCountryState& c = country(actor);
    if (p.owner != actor || p.controller != actor) {
        return Status::err(rerr(ErrorCode::InvalidArgument, "province", "not_own_controlled", p.key));
    }
    if (p.policy == policy) return Status::err(rerr(ErrorCode::InvalidArgument, "policy", "policy_unchanged", p.key));
    if (p.policy_season != 0 && season < p.policy_season + 4) {
        return Status::err(rerr(ErrorCode::InvalidArgument, "policy", "policy_cooldown", std::to_string(p.policy_season + 4)));
    }
    // The first choice for newly gained land is free (GDD §13).
    const std::int32_t cost = p.conquered_season != 0 && p.policy_season == 0 ? 0 : 3;
    if (c.influence < cost) return Status::err(rerr(ErrorCode::InsufficientResource, "influence", "insufficient_influence", "3"));
    c.influence -= cost;
    p.policy = policy;
    p.policy_season = season;
    return Status::success();
}

Status Campaign::Impl::exec_set_reform(u32 actor, const std::string& key) {
    if (!realm.enabled) return Status::err(rerr(ErrorCode::InvalidArgument, "kind", "realm_disabled", ""));
    const RealmReform* r = realm.reform(key);
    if (!r) return Status::err(rerr(ErrorCode::InvalidReference, "reform", "unknown_reform", key));
    CampaignCountryState& c = country(actor);
    if (contains(c.reforms, key)) return Status::err(rerr(ErrorCode::InvalidArgument, "reform", "reform_adopted", key));
    if (!reform_ours(c, *r)) return Status::err(rerr(ErrorCode::InvalidArgument, "reform", "foreign_reform", key));
    if (const RealmReform* other = reform_against(c, *r)) return Status::err(rerr(ErrorCode::InvalidArgument, "reform", "reform_closed", other->key));
    for (const std::string& need : r->requires_reforms) {
        if (!reform_settled(c, need)) return Status::err(rerr(ErrorCode::InvalidArgument, "reform", "reform_required", need));
    }
    c.reform = key;
    return Status::success();
}

Status Campaign::Impl::exec_hold_rite(u32 actor, const std::string& key) {
    if (!realm.enabled) return Status::err(rerr(ErrorCode::InvalidArgument, "kind", "realm_disabled", ""));
    const RealmGod* g = realm.god(key);
    if (!g) return Status::err(rerr(ErrorCode::InvalidReference, "god", "unknown_god", key));
    CampaignCountryState& c = country(actor);
    if (!c.rite.empty()) return Status::err(rerr(ErrorCode::InvalidArgument, "god", "rite_active", c.rite));
    bool temple = false;
    for (const CampaignProvinceState& p : provinces) {
        temple = temple || (p.owner == actor && p.controller == actor && has_building(p, g->temple.c_str()));
    }
    if (!temple) return Status::err(rerr(ErrorCode::InsufficientResource, "god", "temple_required", g->temple));
    if (c.piety < realm.rite_piety) {
        return Status::err(rerr(ErrorCode::InsufficientResource, "piety", "insufficient_piety", std::to_string(realm.rite_piety)));
    }
    if (ledger.balance(c.gold_account) < realm.rite_gold_milli) {
        return Status::err(rerr(ErrorCode::InsufficientResource, "gold", "insufficient_gold", key));
    }
    (void)ledger.post(strategy::Currency::Gold, c.gold_account, ledger.system_account(strategy::Currency::Gold), realm.rite_gold_milli,
                      "rite:" + key, season);
    c.piety -= realm.rite_piety;
    c.rite = key;
    c.rite_until = season + realm.rite_seasons;
    add_log("rite:" + c.key + ":" + key);
    return Status::success();
}

// --- AI ---

void Campaign::Impl::run_ai_realm(u32 cid, const CampaignAiStyle& style) {
    CampaignCountryState& c = country(cid);
    if (c.reform.empty()) {
        bool chosen = false;
        // Every third step goes the way of the people, the others the way of the ruler.
        const RealmMuster* own = c.reforms.size() % 3 == 1 ? muster_of(cid) : nullptr;
        for (std::size_t i = 0; own && i < own->reforms.size() && !chosen; ++i) chosen = exec_set_reform(cid, own->reforms[i]).ok();
        for (const std::string& key : style.reforms) chosen = chosen || exec_set_reform(cid, key).ok();
        // Lists end one day: then the cheapest one available.
        const RealmReform* cheapest = nullptr;
        if (!chosen) {
            for (const RealmReform& r : realm.reforms) {
                bool open = !contains(c.reforms, r.key) && !reform_against(c, r) && reform_ours(c, r);
                for (const std::string& need : r.requires_reforms) open = open && reform_settled(c, need);
                if (open && (!cheapest || r.cost < cheapest->cost)) cheapest = &r;
            }
            if (cheapest) (void)exec_set_reform(cid, cheapest->key);
        }
    }
    i64 loyalty = 0, cities = 0;
    for (CampaignProvinceState& p : provinces) {
        if (p.owner != cid || p.controller != cid) continue;
        loyalty += p.loyalty;
        ++cities;
        // Calm restless land first, tax it like the rest once it has settled.
        if (p.loyalty < 40 && p.policy != 1) (void)exec_set_policy(cid, p.id, 1);
        else if (p.loyalty > 75 && p.policy == 1) (void)exec_set_policy(cid, p.id, 2);
    }
    if (cities == 0) return;
    loyalty /= cities;
    const i64 gold = ledger.balance(c.gold_account);
    std::int32_t rate = 10000;
    if (loyalty < 50) rate = 7500;
    else if (loyalty > 85 && gold < (style.gold_reserve + 60) * 1000LL) rate = 12500;
    (void)exec_set_tax(cid, rate);
    if (c.rite.empty() && gold > realm.rite_gold_milli + (style.gold_reserve + 30) * 1000LL) (void)exec_hold_rite(cid, style.god);
}

// The next construction of the style: found what is missing, then raise what stands.
void Campaign::Impl::run_ai_realm_building(u32 cid, const CampaignAiStyle& style) {
    CampaignCountryState& c = country(cid);
    const i64 reserve = static_cast<i64>(style.gold_reserve) * 1000;
    const RealmBudget b = realm_budget(cid);
    std::vector<std::string> plan;
    if (b.harvest < b.cities + b.rations + 2000) plan.push_back("farm");
    for (const std::string& key : style.build) plan.push_back(key);
    // The schools of the arms the people lives by come early, those it has little use for stay few.
    std::map<std::string, int> schools;
    if (const RealmMuster* m = muster_of(cid)) {
        std::vector<const RealmChain*> order;
        for (const RealmChain& chain : realm.chains) {
            if (chain.arm >= 0) order.push_back(&chain);
        }
        std::stable_sort(order.begin(), order.end(), [&](const RealmChain* x, const RealmChain* y) { return m->mix[static_cast<std::size_t>(x->arm)] < m->mix[static_cast<std::size_t>(y->arm)]; });
        for (const RealmChain* chain : order) {
            const std::int32_t share = m->mix[static_cast<std::size_t>(chain->arm)];
            plan.erase(std::remove(plan.begin(), plan.end(), chain->key), plan.end());
            if (share < 5) continue;
            plan.insert(plan.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(plan.size(), share >= 40 ? 1 : 3)), chain->key);
            int owned = 0;
            for (const CampaignProvinceState& p : provinces) owned += p.owner == cid ? 1 : 0;
            schools[chain->key] = 1 + owned * share / 100;
        }
    }
    std::vector<const CampaignProvinceState*> cities;
    for (const CampaignProvinceState& p : provinces) {
        if (p.owner == cid && p.controller == cid && !p.besieged && p.build_type.empty()) cities.push_back(&p);
    }
    const u32 capital = effective_capital(cid);
    std::sort(cities.begin(), cities.end(), [&](const CampaignProvinceState* x, const CampaignProvinceState* y) {
        if ((x->id == capital) != (y->id == capital)) return x->id == capital;
        return x->population != y->population ? x->population > y->population : x->id < y->id;
    });
    int orders = 0;
    const i64 off = std::min(50, country_effects(cid)[static_cast<int>(RealmEffect::BuildDiscount)]);
    for (std::int32_t step = 0; step < 3 && orders < 2; ++step) {
        const std::int32_t level = style.tall ? 2 - step : step;
        for (const std::string& key : plan) {
            bool placed = false;
            if (const auto most = schools.find(key); level == 0 && most != schools.end()) {
                int stand = 0;
                for (const CampaignProvinceState& p : provinces) stand += p.owner == cid && (has_building(p, key.c_str()) || p.build_type == key) ? 1 : 0;
                if (stand >= most->second) continue;
            }
            for (const CampaignProvinceState* p : cities) {
                if (building_level(*p, key) != level || !p->build_type.empty()) continue;
                const RealmChain* chain = realm.chain(key);
                if (!chain || level >= static_cast<std::int32_t>(chain->levels.size())) continue;
                const RealmLevel& next = chain->levels[static_cast<std::size_t>(level)];
                // Cheap checks first; exec_realm_build decides.
                if (ledger.balance(c.gold_account) - next.cost_milli * (100 - off) / 100 < reserve || p->population < next.population) continue;
                if (!next.reform.empty() && !has_reform(c, next.reform)) continue;
                if (exec_realm_build(cid, p->id, key).ok()) {
                    placed = true;
                    break;
                }
            }
            if (placed && ++orders >= 2) break;
        }
    }
}

}  // namespace sim::imperium
