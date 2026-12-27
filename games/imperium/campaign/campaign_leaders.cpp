// Leaders and troops of the big campaign: traits of people (born with and earned), what a commander
// gives to his army, the ruler - his skills act on the state directly, his authority through votes,
// houses, cities and neighbours - and which troops a city can raise, mercenaries included.
// Everything is scenario data: politics.traits[].war/earn, politics.leaders, unit_types[].needs/....

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "campaign/campaign_internal.hpp"

namespace sim::imperium {

using foundation::ErrorCode;
using foundation::Rng;
using foundation::RngTask;
using foundation::Status;

using i64 = std::int64_t;
using u32 = std::uint32_t;

namespace {

constexpr u32 kTraitStream = 40000;
constexpr u32 kMercenaryStream = 60000;
constexpr std::size_t kMaxEarned = 3;

const char* const kWarEffects[kWarEffectCount] = {
    "morale", "infantry", "cavalry", "missiles", "defence", "charge", "discipline", "speed",
    "stamina", "rough", "siege", "march", "supply", "losses", "experience",
};

std::int32_t clamp32(i64 v, i64 lo, i64 hi) { return static_cast<std::int32_t>(std::max(lo, std::min(hi, v))); }

Status refuse(ErrorCode code, const std::string& field, const std::string& key, const std::string& detail) {
    return Status::err(foundation::make_error(code, field, key, detail));
}

}  // namespace

const char* war_effect_name(int index) { return kWarEffects[index]; }

WarEffects& operator+=(WarEffects& a, const WarEffects& b) {
    for (std::size_t i = 0; i < a.size(); ++i) a[i] += b[i];
    return a;
}

// --- traits ---

std::vector<const PolTrait*> Campaign::Impl::traits_of(const CampaignPerson& p) const {
    std::vector<const PolTrait*> out;
    if (const PolTrait* t = politics.trait(p.trait)) out.push_back(t);
    for (const std::string& key : p.earned) {
        if (const PolTrait* t = politics.trait(key)) out.push_back(t);
    }
    return out;
}

// Something happened to a person: a deed may leave its mark, one at a time and at most three in a life.
void Campaign::Impl::earn_trait(u32 person_id, const std::string& moment) {
    CampaignPerson* p = politics.leaders.enabled ? person(person_id) : nullptr;
    if (!p || p->earned.size() >= kMaxEarned) return;
    for (std::size_t i = 0; i < politics.traits.size(); ++i) {
        const PolTrait& t = politics.traits[i];
        if (t.on != moment) continue;
        bool barred = false;
        for (const PolTrait* own : traits_of(*p)) {
            barred = barred || own->key == t.key || std::find(t.bars.begin(), t.bars.end(), own->key) != t.bars.end();
        }
        if (barred) continue;
        Rng rng = Rng::derive(seed, RngTask::Ai, season, kTraitStream + 64 * p->id + static_cast<u32>(i));
        if (rng.bounded(100) >= static_cast<u32>(t.chance)) continue;
        p->earned.push_back(t.key);
        add_house_log(p->country, "trait:" + country(p->country).key + ":" + std::to_string(p->house) + ":" + std::to_string(p->name) + ":" + t.key);
        return;
    }
}

// Seasons in office shape people too.
void Campaign::Impl::run_traits(const CampaignCountryState& c) {
    if (!politics.leaders.enabled) return;
    std::vector<std::pair<u32, std::string>> moments;
    for (const CampaignPerson& p : people) {
        if (p.country != c.id || p.office == Office::None || minor(p)) continue;
        std::string moment = office_name(p.office);
        const u32 led = p.office == Office::General ? p.target : p.office == Office::Ruler ? c.ruler_army : 0;
        const CampaignArmyState* a = led != 0 ? army(led) : nullptr;
        if (p.office == Office::General) moment = a && !a->next_supplied ? "hunger" : "camp";
        else if (a && !a->next_supplied) moment = "hunger";
        moments.emplace_back(p.id, moment);
    }
    for (const auto& [id, moment] : moments) earn_trait(id, moment);
}

// --- commanders ---

const CampaignPerson* Campaign::Impl::commander(u32 army_id, u32 country_id) const {
    if (!politics.enabled) return nullptr;
    if (politics.leaders.enabled && country(country_id).ruler_army == army_id && army_id != 0) {
        if (const CampaignPerson* r = holder(country_id, Office::Ruler, 0)) return r;
    }
    return holder(country_id, Office::General, army_id);
}

WarEffects Campaign::Impl::person_war(const CampaignPerson& p) const {
    WarEffects sum{};
    for (const PolTrait* t : traits_of(p)) sum += t->war;
    const std::int32_t command = skill(p, kCommand);
    sum[static_cast<int>(WarEffect::Morale)] += 2 * command;
    if (politics.leaders.enabled) sum[static_cast<int>(WarEffect::Discipline)] += 2 * command;
    if (p.office == Office::Ruler) sum[static_cast<int>(WarEffect::Morale)] += politics.leaders.ruler_morale;
    return sum;
}

WarEffects Campaign::Impl::army_war(const CampaignArmyState& a) const {
    const CampaignPerson* p = commander(a.id, a.country);
    return p ? person_war(*p) : WarEffects{};
}

std::int32_t Campaign::Impl::march_points(const CampaignArmyState& a) const {
    return politics.leaders.enabled ? 4 + clamp32(army_war(a)[static_cast<int>(WarEffect::March)], -1, 2) : 4;
}

i64 Campaign::Impl::ration(const CampaignArmyState& a, const CampaignUnitType& u) const {
    i64 need = is_winter() ? u.grain_milli * 5 / 4 : u.grain_milli;
    if (politics.leaders.enabled) need = need * (100 - clamp32(army_war(a)[static_cast<int>(WarEffect::Supply)], -50, 50)) / 100;
    return need;
}

// How good a man is at the head of an army; used by the AI and the council.
i64 Campaign::Impl::command_worth(const CampaignPerson& p) const {
    i64 worth = 10 * skill(p, kCommand);
    if (!politics.leaders.enabled) return worth;
    static const std::int32_t kWorth[kWarEffectCount] = {10, 8, 4, 4, 8, 2, 4, 3, 3, 3, 40, 60, 4, 4, 2};
    for (const PolTrait* t : traits_of(p)) {
        for (std::size_t i = 0; i < t->war.size(); ++i) worth += t->war[i] * kWorth[i] / 10;
    }
    return worth;
}

// --- the ruler ---

RealmEffects Campaign::Impl::ruler_effects(const CampaignCountryState& c) const {
    RealmEffects sum{};
    const CampaignPerson* r = politics.leaders.enabled ? reigning(c.id) : nullptr;
    if (!r) return sum;
    auto at = [&](RealmEffect e) -> std::int32_t& { return sum[static_cast<std::size_t>(e)]; };
    const std::int32_t command = skill(*r, kCommand), stewardship = skill(*r, kStewardship), zeal = skill(*r, kZeal), charm = skill(*r, kCharm);
    // 3 is an ordinary ruler: he neither helps nor harms.
    at(RealmEffect::Morale) += command - 3;
    at(RealmEffect::RecruitXp) += 3 * std::max(0, command - 3);
    // A ruler at the head of an army governs from the saddle.
    at(RealmEffect::TaxPct) += (c.ruler_army != 0 ? std::min(0, stewardship - 5) : stewardship - 3) * 3;
    at(RealmEffect::BuildDiscount) += c.ruler_army != 0 ? 0 : 3 * std::max(0, stewardship - 3);
    at(RealmEffect::Piety) += zeal >= 5 ? 1 : zeal <= 1 ? -1 : 0;
    at(RealmEffect::Faith) += std::max(0, zeal - 3);
    at(RealmEffect::Loyalty) += charm >= 5 ? 1 : charm <= 1 ? -1 : 0;
    at(RealmEffect::Influence) += charm >= 4 ? 1 : 0;
    // Authority: what people and houses think a word of the ruler is worth.
    at(RealmEffect::TaxPct) += (c.authority - 50) / 8;
    at(RealmEffect::Loyalty) += c.authority >= 75 ? 1 : c.authority < 15 ? -2 : c.authority < 30 ? -1 : 0;
    at(RealmEffect::Influence) += c.authority >= 70 ? 1 : c.authority < 20 ? -1 : 0;
    return sum;
}

std::vector<std::pair<std::string, std::int32_t>> Campaign::Impl::authority_parts(const CampaignCountryState& c) const {
    std::vector<std::pair<std::string, std::int32_t>> parts;
    auto add = [&](const char* name, std::int32_t v) {
        if (v != 0) parts.emplace_back(name, v);
    };
    const CampaignPerson* r = reigning(c.id);
    add("base", politics.leaders.authority_base);
    if (r) {
        add("charm", 4 * skill(*r, kCharm));
        std::int32_t traits = 0;
        for (const PolTrait* t : traits_of(*r)) traits += t->authority;
        add("traits", traits);
        add("victories", std::min(12, 3 * r->victories));
    }
    add("concord", (c.concord - 50) / 4);
    add("army", c.ruler_army != 0 ? 5 : 0);
    add("exhaustion", -2 * c.war_exhaustion);
    if (c.crisis) add("crisis", -15);
    if (c.overlord != 0) add("vassal", -10);
    if (regency(c.id)) add("regency", -10);
    return parts;
}

void Campaign::Impl::change_authority(u32 country_id, std::int32_t delta, const char* why) {
    if (!politics.leaders.enabled || country_id == 0 || country_id > countries.size() || delta == 0) return;
    CampaignCountryState& c = country(country_id);
    if (!c.has_ruler) return;
    const std::int32_t before = c.authority;
    c.authority = clamp32(c.authority + delta, 0, 100);
    if (c.authority != before) add_house_log(c.id, "authority:" + c.key + ":" + std::to_string(c.authority - before) + ":" + why);
}

void Campaign::Impl::new_ruler_authority(CampaignCountryState& c) {
    const CampaignPerson* r = politics.leaders.enabled ? reigning(c.id) : nullptr;
    if (!r) return;
    const PolGovernment* g = politics.government(c.government);
    c.authority = clamp32(politics.leaders.authority_start + 3 * skill(*r, kCharm) + 2 * skill(*r, kCommand) + 2 * r->victories + (g && g->hereditary ? 5 : 0), 0, 100);
    c.ruler_army = 0;
}

// Each season authority moves one step towards what the ruler deserves.
void Campaign::Impl::run_authority(CampaignCountryState& c) {
    if (!politics.leaders.enabled) return;
    if (c.ruler_army != 0) {
        const CampaignArmyState* a = army(c.ruler_army);
        if (!a || a->country != c.id || !army_alive_check(*a)) c.ruler_army = 0;
    }
    std::int32_t target = 0;
    for (const auto& [name, v] : authority_parts(c)) target += v;
    target = clamp32(target, 0, 100);
    if (c.authority < target) c.authority += 1;
    else if (c.authority > target) c.authority -= 1;
}

// How a ruler is liked abroad: half of the relation between two states is the business of their rulers.
std::int32_t Campaign::Impl::ruler_fame(u32 country_id) const {
    const CampaignPerson* r = politics.leaders.enabled ? reigning(country_id) : nullptr;
    if (!r) return 0;
    std::int32_t v = 2 * (skill(*r, kCharm) - 3) + (country(country_id).authority - 50) / 10;
    for (const PolTrait* t : traits_of(*r)) v += t->relations;
    return clamp32(v, -15, 15);
}

// A warlike ruler attacks sooner: % off the strength his style asks for.
std::int32_t Campaign::Impl::ruler_boldness(u32 country_id) const {
    const CampaignPerson* r = politics.leaders.enabled ? reigning(country_id) : nullptr;
    if (!r) return 0;
    std::int32_t v = 3 * (skill(*r, kCommand) - 3);
    for (const PolTrait* t : traits_of(*r)) v += t->boldness;
    return clamp32(v, -20, 20);
}

// --- troops ---

// The national troops a country raises instead of a common kind ("" = the common one).
std::string Campaign::Impl::national_unit(u32 country_id, const std::string& unit_key) const {
    const CampaignCountryState& c = country(country_id);
    const CampaignUnitType* own = nullptr;
    for (const CampaignUnitType& u : unit_types) {
        if (u.replaces != unit_key || (u.cultures.empty() && u.countries.empty()) || !u.raised_by(c.key, c.culture)) continue;
        // What belongs to this very state comes before what it shares with its kin.
        if (!own || (own->countries.empty() && !u.countries.empty())) own = &u;
    }
    return own ? own->key : "";
}

bool CampaignUnitType::raised_by(const std::string& country, const std::string& culture) const {
    if (cultures.empty() && countries.empty()) return true;
    return std::find(cultures.begin(), cultures.end(), culture) != cultures.end() || std::find(countries.begin(), countries.end(), country) != countries.end();
}

// Mercenary bands come and go every six seasons; the same country hires a band of a kind once in ten.
bool Campaign::Impl::mercenary_offer(u32 actor, const CampaignUnitType& u) const {
    if (!u.mercenary) return false;
    const auto it = merc_ready.find(country(actor).key + ":" + u.key);
    if (it != merc_ready.end() && season < it->second) return false;
    const u32 index = static_cast<u32>(&u - unit_types.data());
    return Rng::derive(seed, RngTask::Ai, (season - 1) / 6, kMercenaryStream + index).bounded(100) < 55;
}

Status Campaign::Impl::can_raise(u32 actor, const CampaignProvinceState& p, const CampaignUnitType& u) const {
    const std::string& culture = country(actor).culture;
    auto has = [](const std::vector<std::string>& list, const std::string& key) { return std::find(list.begin(), list.end(), key) != list.end(); };
    if (const std::string own = national_unit(actor, u.key); !own.empty()) return refuse(ErrorCode::InvalidArgument, "unit", "replaced_by", own);
    if (!u.raised_by(country(actor).key, culture)) return refuse(ErrorCode::InvalidArgument, "unit", "foreign_troops", u.key);
    if (!u.regions.empty() && !has(u.regions, p.culture)) return refuse(ErrorCode::InvalidArgument, "unit", "region_required", u.regions.front());
    if (u.mercenary && !mercenary_offer(actor, u)) return refuse(ErrorCode::InvalidArgument, "unit", "no_mercenaries", u.key);
    if (u.mercenary && !p.coast && !u.via.empty() && u.via != culture && u.via != p.culture) {
        bool known = false;  // no port: somebody has to bring them
        for (const CampaignTradeState& t : trades) {
            if (t.active && (t.buyer == actor || t.seller == actor)) known = known || country(t.buyer == actor ? t.seller : t.buyer).culture == u.via;
        }
        if (!known) return refuse(ErrorCode::InvalidArgument, "unit", "contact_required", u.via);
    }
    if (!u.need_building.empty()) {
        if (!has_building(p, u.need_building.c_str())) return refuse(ErrorCode::InvalidArgument, "unit", "building_required", u.need_building);
        if (building_level(p, u.need_building) < u.need_level) {
            return refuse(ErrorCode::InvalidArgument, "unit", "building_level_required", u.need_building + ":" + std::to_string(u.need_level));
        }
    }
    if (!u.need_reform.empty() && !has_reform(country(actor), u.need_reform)) {
        return refuse(ErrorCode::InvalidArgument, "unit", "reform_required", u.need_reform);
    }
    // Peoples of riders breed their own horses.
    const bool herds = u.need_goods == "horses" && !realm.musters.empty() && arm_skill(actor, kHorse) >= 4;
    if (!herds && !u.need_goods.empty() && !has_good_access(actor, u.need_goods)) {
        return refuse(ErrorCode::InsufficientResource, "unit", "resource_required", u.need_goods);
    }
    return Status::success();
}

// Nobody serves for promises: mercenaries of a bankrupt state go home.
void Campaign::Impl::dismiss_mercenaries(const CampaignCountryState& c) {
    int left = 0;
    for (CampaignRegimentState& r : regiments) {
        const CampaignArmyState* a = r.men > 0 ? army(r.army) : nullptr;
        const CampaignUnitType* u = a && a->country == c.id ? unit(r.unit_key) : nullptr;
        if (!u || !u->mercenary) continue;
        r.men = 0;
        ++left;
    }
    if (left == 0) return;
    for (CampaignArmyState& a : armies) {
        if (a.country == c.id) a.alive = army_alive_check(a);
    }
    add_log("mercenaries_left:" + c.key + ":" + std::to_string(left));
}

}  // namespace sim::imperium
