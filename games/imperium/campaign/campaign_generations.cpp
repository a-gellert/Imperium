// Generations (scenario block "politics.generations"): between two campaign years several years pass, so
// people grow old, children are born and grow up in their houses, crowns go to heirs whose claim may be
// strong or weak, and a child on the throne means a regency. Without the block nobody has children and
// people age by a season a turn, as before.

#include <algorithm>
#include <string>
#include <utility>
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

constexpr u32 kBirthStream = 15000;
constexpr std::int32_t kDisinheritAuthority = 10;
constexpr std::int32_t kNameHeirInfluence = 5;

const char* const kSkillNames[kSkillCount] = {"command", "stewardship", "zeal", "charm"};

Status refuse(ErrorCode code, const std::string& field, const std::string& key, const std::string& detail) {
    return Status::err(foundation::make_error(code, field, key, detail));
}

}  // namespace

int skill_from(const std::string& name) {
    for (int i = 0; i < kSkillCount; ++i) {
        if (name == kSkillNames[i]) return i;
    }
    return -1;
}

const char* skill_name(int index) { return kSkillNames[index]; }

const char* claim_grade(std::int32_t claim) { return claim >= 65 ? "strong" : claim >= 40 ? "normal" : "weak"; }

std::int32_t Campaign::Impl::calendar_year() const {
    const PolGenerations& g = politics.generations;
    if (!g.enabled) return 0;
    const std::int32_t year = g.year - static_cast<std::int32_t>((season - 1) / 4) * g.years;
    return year > 0 ? year : year - 1;  // 1 BC is followed by 1 AD
}

bool Campaign::Impl::minor(const CampaignPerson& p) const { return politics.generations.enabled && p.age / 4 < politics.generations.adult; }

// Who really governs: the ruler, or the regent of a child.
const CampaignPerson* Campaign::Impl::reigning(u32 country_id) const {
    const CampaignPerson* r = holder(country_id, Office::Ruler, 0);
    if (!r || !minor(*r)) return r;
    const CampaignPerson* regent = person(country(country_id).regent);
    return regent && regent->country == country_id ? regent : r;
}

bool Campaign::Impl::regency(u32 country_id) const {
    if (!politics.generations.enabled) return false;
    const CampaignPerson* r = holder(country_id, Office::Ruler, 0);
    return r && minor(*r);
}

i64 Campaign::Impl::merit(const CampaignPerson& p) const { return skill(p, kCharm) * 2 + skill(p, kStewardship) + skill(p, kCommand); }

// --- children ---

void Campaign::Impl::add_child(u32 parent_id, std::int32_t age, Rng& rng) {
    const CampaignPerson parent = *person(parent_id);
    add_person(parent.country, parent.house, age, rng);
    CampaignPerson& child = people.back();
    child.parent = parent.id;
    child.parent_name = parent.name;
    for (std::size_t i = 0; i < child.skills.size(); ++i) {
        // The gifts of the parent show in the child more often than not.
        const u32 roll = rng.bounded(100);
        if (parent.skills[i] >= 4 && roll < 50) child.skills[i] = std::min(5, child.skills[i] + 1);
        if (parent.skills[i] <= 1 && roll < 35) child.skills[i] = std::max(1, child.skills[i] - 1);
    }
    if (rng.bounded(100) < 35) child.trait = parent.trait;
}

// Families of the first day: grown people have children of every age.
void Campaign::Impl::setup_generations(const CampaignCountryState& c) {
    const PolGenerations& g = politics.generations;
    if (!g.enabled) return;
    Rng rng = Rng::derive(seed, RngTask::Worldgen, 0, kBirthStream + c.id);
    std::vector<u32> parents;
    for (const CampaignPerson& p : people) {
        if (p.country == c.id) parents.push_back(p.id);
    }
    for (u32 id : parents) {
        const CampaignPerson p = *person(id);
        const std::int32_t years = p.age / 4;
        const std::int32_t oldest = std::min(years - 20, 24);
        if (oldest < 1) continue;
        const bool ruler = p.office == Office::Ruler;
        for (int i = 0; i < 2; ++i) {
            const bool born = rng.bounded(100) < (ruler ? 70U : 30U);
            const std::int32_t age = 1 + static_cast<std::int32_t>(rng.bounded(static_cast<u32>(oldest)));
            if (born && house_size(c.id, p.house) < g.house) add_child(id, 4 * age, rng);
        }
    }
}

std::int32_t Campaign::Impl::house_size(u32 cid, u32 house) const {
    std::int32_t n = 0;
    for (const CampaignPerson& p : people) n += p.country == cid && p.house == house ? 1 : 0;
    return n;
}

// Births, coming of age, and the regent of a child on the throne. Ageing and deaths: run_political_season.
void Campaign::Impl::run_generations(CampaignCountryState& c) {
    const PolGenerations& g = politics.generations;
    Rng rng = Rng::derive(seed, RngTask::Events, season, kBirthStream + c.id);
    std::vector<u32> parents;
    for (CampaignPerson& p : people) {
        if (p.country != c.id) continue;
        const std::int32_t years = p.age / 4;
        if (years >= g.adult && p.age - g.years < 4 * g.adult && p.parent != 0) {
            if (p.teaching >= 0) {
                std::int32_t& s = p.skills[static_cast<std::size_t>(p.teaching)];
                s = std::min(6, s + 1);
            }
            p.teaching = -1;
            add_house_log(c.id, "came_of_age:" + c.key + ":" + std::to_string(p.house) + ":" + std::to_string(p.name));
        }
        if (years < 18 || years > 50) continue;
        std::int32_t children = 0;
        for (const CampaignPerson& q : people) children += q.parent == p.id ? 1 : 0;
        const bool ruler = p.office == Office::Ruler;
        // A house without an heir hurries.
        const std::int32_t chance = (ruler ? g.ruler_birth * (children == 0 ? 2 : 1) : g.birth) * g.years / 4;
        const bool born = rng.bounded(100) < static_cast<u32>(chance);
        if (born && children < 3) parents.push_back(p.id);
    }
    for (u32 id : parents) {
        const CampaignPerson p = *person(id);
        if (house_size(c.id, p.house) >= g.house) continue;
        add_child(id, 0, rng);
        if (p.office == Office::Ruler) add_house_log(c.id, "born:" + c.key + ":" + std::to_string(p.house) + ":" + std::to_string(people.back().name));
    }
}

void Campaign::Impl::run_regency(CampaignCountryState& c) {
    if (!politics.generations.enabled) return;
    const CampaignPerson* r = holder(c.id, Office::Ruler, 0);
    if (!r || !minor(*r)) {
        if (c.regent != 0 && r) {
            c.regent = 0;
            reveal_gift(c);
            new_ruler_authority(c);
            choose_character(c);
            add_house_log(c.id, "regency_over:" + c.key + ":" + std::to_string(r->house) + ":" + std::to_string(r->name));
        }
        c.regent = 0;
        return;
    }
    const CampaignPerson* now = person(c.regent);
    if (now && now->country == c.id && !minor(*now)) return;
    const CampaignPerson* best = nullptr;
    for (int pass = 0; pass < 2 && !best; ++pass) {
        for (const CampaignPerson& p : people) {
            if (p.country != c.id || minor(p) || (pass == 0 && p.house != r->house)) continue;
            if (!best || merit(p) > merit(*best)) best = &p;
        }
    }
    c.regent = best ? best->id : 0;
    c.ruler_army = 0;
    if (best) add_house_log(c.id, "regency:" + c.key + ":" + std::to_string(best->house) + ":" + std::to_string(best->name));
}

// --- heirs ---

// The next by custom: the eldest child, then the eldest brother, then the ablest of the house.
u32 Campaign::Impl::natural_heir(const CampaignCountryState& c) const {
    const PolGovernment* gov = politics.government(c.government);
    const CampaignPerson* r = politics.generations.enabled && gov && gov->hereditary ? holder(c.id, Office::Ruler, 0) : nullptr;
    if (!r) return 0;
    const CampaignPerson *child = nullptr, *brother = nullptr, *kin = nullptr;
    for (const CampaignPerson& p : people) {
        if (p.country != c.id || p.house != r->house || p.id == r->id || p.barred) continue;
        if (p.parent == r->id) {
            if (!child || p.age > child->age) child = &p;
        } else if (p.parent != 0 && p.parent == r->parent) {
            if (!brother || p.age > brother->age) brother = &p;
        } else if (!minor(p)) {
            if (!kin || merit(p) > merit(*kin)) kin = &p;
        }
    }
    const CampaignPerson* next = child ? child : brother ? brother : kin;
    return next ? next->id : 0;
}

u32 Campaign::Impl::heir_of(const CampaignCountryState& c) const {
    const u32 natural = natural_heir(c);
    const CampaignPerson* named = c.named_heir != 0 ? person(c.named_heir) : nullptr;
    const CampaignPerson* r = holder(c.id, Office::Ruler, 0);
    if (natural != 0 && named && r && named->country == c.id && named->house == r->house && named->id != r->id && !named->barred) return named->id;
    return natural;
}

std::vector<std::pair<std::string, std::int32_t>> Campaign::Impl::claim_parts(const CampaignCountryState& c, u32 heir) const {
    std::vector<std::pair<std::string, std::int32_t>> parts;
    const CampaignPerson* h = person(heir);
    const CampaignPerson* r = holder(c.id, Office::Ruler, 0);
    if (!h || !r) return parts;
    auto add = [&](const char* name, std::int32_t v) {
        if (v != 0) parts.emplace_back(name, v);
    };
    const u32 natural = natural_heir(c);
    if (h->parent == r->id) add("child", 65);
    else if (h->parent != 0 && h->parent == r->parent) add("brother", 50);
    else add("kin", 40);
    add("passed_over", natural != h->id && natural != 0 ? -15 : 0);
    add("minor", minor(*h) ? -15 : 0);
    add("charm", 3 * (skill(*h, kCharm) - 3));
    add("office", h->office != Office::None ? 5 : 0);
    add("victories", std::min(10, 3 * h->victories));
    add("authority", (c.authority - 50) / 4);
    bool rival = false;
    for (const CampaignHouse& other : c.houses) rival = rival || other.influence > c.houses[r->house].influence + 10;
    add("rival", rival ? -15 : 0);
    return parts;
}

std::int32_t Campaign::Impl::heir_claim(const CampaignCountryState& c, u32 heir) const {
    std::int32_t sum = 0;
    for (const auto& [name, v] : claim_parts(c, heir)) sum += v;
    return std::max(0, std::min(100, sum));
}

// --- orders ---

Status Campaign::Impl::exec_name_heir(u32 actor, u32 person_id) {
    if (!politics.generations.enabled) return refuse(ErrorCode::InvalidArgument, "kind", "politics_disabled", "");
    CampaignCountryState& c = country(actor);
    const u32 now = heir_of(c);
    const CampaignPerson* p = person(person_id);
    const CampaignPerson* r = holder(actor, Office::Ruler, 0);
    if (!p || p->country != actor || !r || p->id == r->id) return refuse(ErrorCode::InvalidReference, "person", "unknown_person", std::to_string(person_id));
    const PolGovernment* gov = politics.government(c.government);
    if (!gov || !gov->hereditary) return refuse(ErrorCode::InvalidArgument, "person", "not_hereditary", "");
    if (regency(actor)) return refuse(ErrorCode::InvalidArgument, "person", "regency", "");
    if (p->house != r->house) return refuse(ErrorCode::InvalidArgument, "person", "not_of_the_dynasty", std::to_string(person_id));
    if (p->barred) return refuse(ErrorCode::InvalidArgument, "person", "disinherited", std::to_string(person_id));
    if (now == person_id) return refuse(ErrorCode::InvalidArgument, "person", "already_heir", std::to_string(person_id));
    if (c.influence < kNameHeirInfluence) return refuse(ErrorCode::InsufficientResource, "influence", "insufficient_influence", std::to_string(kNameHeirInfluence));
    c.influence -= kNameHeirInfluence;
    c.named_heir = natural_heir(c) == person_id ? 0 : person_id;
    add_house_log(actor, "heir:" + c.key + ":" + std::to_string(p->house) + ":" + std::to_string(p->name));
    return Status::success();
}

Status Campaign::Impl::exec_disinherit(u32 actor, u32 person_id) {
    if (!politics.generations.enabled) return refuse(ErrorCode::InvalidArgument, "kind", "politics_disabled", "");
    CampaignCountryState& c = country(actor);
    CampaignPerson* p = person(person_id);
    const CampaignPerson* r = holder(actor, Office::Ruler, 0);
    if (!p || p->country != actor || !r || p->id == r->id) return refuse(ErrorCode::InvalidReference, "person", "unknown_person", std::to_string(person_id));
    const PolGovernment* gov = politics.government(c.government);
    if (!gov || !gov->hereditary) return refuse(ErrorCode::InvalidArgument, "person", "not_hereditary", "");
    if (regency(actor)) return refuse(ErrorCode::InvalidArgument, "person", "regency", "");
    if (p->house != r->house) return refuse(ErrorCode::InvalidArgument, "person", "not_of_the_dynasty", std::to_string(person_id));
    if (p->barred) return refuse(ErrorCode::InvalidArgument, "person", "disinherited", std::to_string(person_id));
    if (c.authority < kDisinheritAuthority) return refuse(ErrorCode::InsufficientResource, "authority", "insufficient_authority", std::to_string(kDisinheritAuthority));
    p->barred = true;
    if (c.named_heir == person_id) c.named_heir = 0;
    add_house_log(actor, "disinherited:" + c.key + ":" + std::to_string(p->house) + ":" + std::to_string(p->name));
    change_authority(actor, -kDisinheritAuthority, "disinherit");
    return Status::success();
}

Status Campaign::Impl::exec_teach(u32 actor, u32 person_id, const std::string& skill_name) {
    if (!politics.generations.enabled) return refuse(ErrorCode::InvalidArgument, "kind", "politics_disabled", "");
    CampaignCountryState& c = country(actor);
    CampaignPerson* p = person(person_id);
    if (!p || p->country != actor) return refuse(ErrorCode::InvalidReference, "person", "unknown_person", std::to_string(person_id));
    const int which = skill_from(skill_name);
    if (which < 0) return refuse(ErrorCode::InvalidArgument, "skill", "unknown_skill", skill_name);
    if (!minor(*p)) return refuse(ErrorCode::InvalidArgument, "person", "grown_up", std::to_string(person_id));
    if (p->teaching >= 0) return refuse(ErrorCode::InvalidArgument, "person", "already_taught", std::to_string(person_id));
    const i64 cost = politics.generations.teach_gold * 1000LL;
    if (ledger.balance(c.gold_account) < cost) return refuse(ErrorCode::InsufficientResource, "gold", "insufficient_gold", "teacher");
    (void)ledger.post(strategy::Currency::Gold, c.gold_account, ledger.system_account(strategy::Currency::Gold), cost, "teacher", season);
    p->teaching = which;
    CampaignHouse& h = c.houses[p->house];
    h.favour = std::min(100, h.favour + 3);
    return Status::success();
}

// The AI looks after its dynasty: teachers for the heir, and a grown kinsman instead of a child when the ruler is old.
void Campaign::Impl::run_ai_generations(u32 cid, const CampaignAiStyle& style) {
    if (!politics.generations.enabled) return;
    const CampaignCountryState& c = country(cid);
    const CampaignPerson* r = holder(cid, Office::Ruler, 0);
    if (!r) return;
    const CampaignPerson* heir = person(minor(*r) ? r->id : heir_of(c));
    if (!heir || !minor(*heir)) return;
    if (heir->teaching < 0 && ledger.balance(c.gold_account) > (style.gold_reserve + 2 * politics.generations.teach_gold) * 1000LL) {
        (void)exec_teach(cid, heir->id, r->skills[kCommand] >= 4 ? "command" : heir->id % 2 == 0 ? "charm" : "stewardship");
    }
    if (minor(*r) || r->age / 4 < 54 || heir->age / 4 >= politics.generations.adult - 4) return;
    if (Rng::derive(seed, RngTask::Ai, season, kBirthStream + 100 + cid).bounded(100) >= 15) return;
    const CampaignPerson* best = nullptr;
    for (const CampaignPerson& p : people) {
        if (p.country != cid || p.house != r->house || p.id == r->id || p.barred || minor(p)) continue;
        if (!best || merit(p) > merit(*best)) best = &p;
    }
    if (best) (void)exec_name_heir(cid, best->id);
}

}  // namespace sim::imperium
