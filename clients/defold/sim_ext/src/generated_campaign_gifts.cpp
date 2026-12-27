// Great rulers (politics.traits[].gift): once in a while a man of genius comes to power. A genius of war
// ends wars on his own terms and marches on; a cunning one takes cities with gold and sets his rivals
// against each other. What such a man built seldom outlives him. Also here: regiments sent home.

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

constexpr u32 kGiftStream = 17000, kIntrigueStream = 18000;
constexpr std::int32_t kDiscordInfluence = 5;

Status refuse(ErrorCode code, const std::string& field, const std::string& key, const std::string& detail) {
    return Status::err(foundation::make_error(code, field, key, detail));
}

}  // namespace

const PolGift* Campaign::Impl::gift_of_person(const CampaignPerson& p) const {
    for (const std::string& key : p.earned) {
        const PolTrait* t = politics.trait(key);
        if (t && t->gift.given) return &t->gift;
    }
    return nullptr;
}

// The gift of the one who governs: a regent rules for a child, but no genius of his own is told about him.
const PolGift* Campaign::Impl::gift_of(u32 country_id) const {
    if (!politics.leaders.enabled || country_id == 0) return nullptr;
    const CampaignPerson* r = holder(country_id, Office::Ruler, 0);
    return r && !minor(*r) ? gift_of_person(*r) : nullptr;
}

// Power shows what a man is made of. One genius of a kind in the world at a time, and only a young one:
// great deeds take years.
void Campaign::Impl::reveal_gift(CampaignCountryState& c) {
    if (!politics.leaders.enabled || season < 2) return;
    const CampaignPerson* now = holder(c.id, Office::Ruler, 0);
    if (!now || minor(*now) || gift_of_person(*now)) return;
    const u32 id = now->id;
    const PolGovernment* gov = politics.government(c.government);
    for (std::size_t i = 0; i < politics.traits.size(); ++i) {
        const PolTrait& t = politics.traits[i];
        if (!t.gift.given || t.gift.chance <= 0 || now->age / 4 > t.gift.oldest) continue;
        const bool taken = std::any_of(people.begin(), people.end(), [&](const CampaignPerson& p) {
            return p.office == Office::Ruler && std::find(p.earned.begin(), p.earned.end(), t.key) != p.earned.end();
        });
        if (taken) continue;
        // Where rulers change every few years, each of them has a smaller share of the luck.
        i64 chance = t.gift.chance;
        if (c.minor) chance = chance * t.gift.small / 100;
        if (gov && gov->term > 0) chance = chance / 3;
        Rng rng = Rng::derive(seed, RngTask::Ai, season, kGiftStream + 8 * c.id + static_cast<u32>(i % 8));
        if (rng.bounded(1000) >= static_cast<u32>(chance)) continue;
        CampaignPerson* r = person(id);
        r->earned.insert(r->earned.begin(), t.key);
        add_log("genius:" + c.key + ":" + t.key + ":" + std::to_string(r->house) + ":" + std::to_string(r->name));
        country(c.id).war_exhaustion = 0;  // men forget the old wars and look at him
        // Veterans of his father's wars and a full chest stand ready for him.
        const u32 capital = effective_capital(c.id);
        if (t.gift.guard > 0 && capital != 0 && province(capital).controller == c.id) levy_plain(c.id, capital, t.gift.guard);
        if (t.gift.purse > 0) {
            (void)ledger.post(strategy::Currency::Gold, ledger.system_account(strategy::Currency::Gold), c.gold_account, t.gift.purse * 1000LL, "inheritance", season);
        }
        return;
    }
}

// --- intrigues of a cunning ruler (AI only: nobody plots in the name of the player) ---

void Campaign::Impl::run_ai_intrigue(u32 cid, const CampaignAiStyle& style) {
    const PolGift* gift = gift_of(cid);
    if (!gift || gift->intrigue <= 0 || !diplomacy.enabled || season % static_cast<u32>(gift->intrigue) != cid % static_cast<u32>(gift->intrigue)) return;
    CampaignCountryState& c = country(cid);
    if (c.overlord != 0) return;
    // No wall is high enough for a donkey laden with gold: an unhappy city without soldiers next to us.
    CampaignProvinceState* prize = nullptr;
    auto price = [](const CampaignProvinceState& p) { return (30 + p.population / 600) * 1000LL; };
    for (CampaignProvinceState& p : provinces) {
        const u32 whose = p.owner;
        if (whose == cid || whose == 0 || p.controller != whose || p.besieged || p.loyalty > (whose == player_country ? std::min(gift->bribe, 45) : gift->bribe)) continue;
        if (allied(cid, whose) || pact_active(cid, whose) || country(whose).overlord == cid || p.id == effective_capital(whose)) continue;
        if (ledger.balance(c.gold_account) < price(p) + style.gold_reserve * 1000LL) continue;
        const bool near = std::any_of(p.neighbors.begin(), p.neighbors.end(), [&](u32 nb) { return province(nb).owner == cid && province(nb).controller == cid; });
        const bool guarded = std::any_of(armies.begin(), armies.end(), [&](const CampaignArmyState& a) { return a.province == p.id && army_alive_check(a); });
        if (!near || guarded) continue;
        if (!prize || p.loyalty < prize->loyalty || (p.loyalty == prize->loyalty && p.population > prize->population)) prize = &p;
    }
    if (prize) {
        const u32 victim = prize->owner;
        const i64 gold = price(*prize);
        (void)ledger.post(strategy::Currency::Gold, c.gold_account, ledger.system_account(strategy::Currency::Gold), gold, "bribe", season);
        spread_fear(cid, victim, diplomacy.threat_city / 2);
        transfer_city(*prize, cid);
        prize->loyalty = 55;
        prize->autonomy = 30;
        prize->conquered_season = season;
        add_relation_effect(cid, victim, -30, "intrigue", season, season + 16);
        add_log("bribed:" + c.key + ":" + country(victim).key + ":" + prize->key + ":" + std::to_string(gold / 1000));
        return;
    }
    // Otherwise a rival is kept busy at home, or two of them with each other.
    if (c.influence < kDiscordInfluence + 5) return;
    std::vector<u32> rivals;
    for (const CampaignCountryState& e : countries) {
        if (e.id != cid && !e.eliminated && e.overlord != cid && !allied(cid, e.id) && borders(cid, e.id)) rivals.push_back(e.id);
    }
    std::sort(rivals.begin(), rivals.end(), [&](u32 x, u32 y) {
        const i64 sx = country_strength(x), sy = country_strength(y);
        return sx != sy ? sx > sy : x < y;
    });
    if (rivals.empty()) return;
    Rng rng = Rng::derive(seed, RngTask::Ai, season, kIntrigueStream + cid);
    c.influence -= kDiscordInfluence;
    if (rivals.size() >= 2 && rng.bounded(2) == 0) {
        add_relation_effect(rivals[0], rivals[1], -30, "intrigue", season, season + 16);
        add_log("quarrel:" + c.key + ":" + country(rivals[0]).key + ":" + country(rivals[1]).key);
        return;
    }
    CampaignCountryState& victim = country(rivals[0]);
    victim.concord = std::max(0, victim.concord - 12);
    for (CampaignHouse& h : victim.houses) h.favour = std::max(0, h.favour - 6);
    add_log("discord:" + c.key + ":" + victim.key);
}

// --- the war feeds itself ---

void Campaign::Impl::take_spoils(u32 cid, const CampaignProvinceState& p) {
    const PolGift* gift = gift_of(cid);
    if (!gift || gift->spoils <= 0) return;
    const i64 gold = p.population / 1000 * gift->spoils * 1000LL;
    if (gold <= 0) return;
    (void)ledger.post(strategy::Currency::Gold, ledger.system_account(strategy::Currency::Gold), country(cid).gold_account, gold, "spoils", season);
    add_log("spoils:" + country(cid).key + ":" + p.key + ":" + std::to_string(gold / 1000));
}

// News of a fallen city runs ahead of him: neighbouring towns of the same enemy open their gates,
// unless an army stands there. A capital always has to be taken.
void Campaign::Impl::open_gates(u32 cid, const CampaignProvinceState& taken, u32 enemy) {
    const PolGift* gift = gift_of(cid);
    if (!gift || gift->surrender <= 0 || opening_gates || !at_war(cid, enemy)) return;
    std::int32_t left = gift->surrender;
    opening_gates = true;  // a city that opened its gates frightens nobody further
    for (u32 nb : taken.neighbors) {
        CampaignProvinceState& p = province(nb);
        if (left == 0) break;
        if (p.controller != enemy || p.owner != enemy || p.id == country(enemy).original_capital) continue;
        const bool held = std::any_of(armies.begin(), armies.end(), [&](const CampaignArmyState& a) { return a.province == nb && a.country != cid && army_alive_check(a) && !at_war(a.country, enemy); });
        if (held) continue;
        add_log("gates:" + p.key + ":" + country(cid).key);
        capture_city(p, cid, {}, {});
        --left;
    }
    opening_gates = false;
}

// Regiments that any people can put into the field.
void Campaign::Impl::levy_plain(u32 cid, u32 province_id, std::int32_t number) {
    std::vector<const CampaignUnitType*> plain;
    const CampaignCountryState& c = country(cid);
    for (const CampaignUnitType& u : unit_types) {
        // Where the peoples fight each in its own way, everybody brings his own arms.
        const bool known = realm.musters.empty() ? u.cultures.empty() : u.raised_by(c.key, c.culture) && national_unit(cid, u.key).empty();
        if (!u.mercenary && u.siege == 0 && known && u.need_goods.empty() && u.need_reform.empty() && u.cost_gold_milli > 0 && u.upkeep_gold_milli <= 4000) plain.push_back(&u);
    }
    if (plain.empty()) return;
    for (std::int32_t i = 0; i < number; ++i) (void)place_regiment(cid, province_id, *plain[(province_id + season + static_cast<u32>(i)) % plain.size()], 20);
}

// The beaten follow a man who never loses: every ceded city gives him soldiers.
void Campaign::Impl::raise_beaten(u32 cid, const CampaignProvinceState& p) {
    const PolGift* gift = gift_of(cid);
    if (!gift || gift->levy <= 0) return;
    levy_plain(cid, p.id, gift->levy);
    add_log("beaten_join:" + country(cid).key + ":" + p.key + ":" + std::to_string(gift->levy));
}

// --- regiments sent home ---

// Soldiers go back to their fields and may be called up again; hired men simply leave.
Status Campaign::Impl::exec_disband(u32 actor, u32 regiment_id) {
    const auto it = std::find_if(regiments.begin(), regiments.end(), [&](const CampaignRegimentState& r) { return r.id == regiment_id; });
    CampaignArmyState* a = it != regiments.end() && it->men > 0 ? army(it->army) : nullptr;
    if (!a || a->country != actor || !army_alive_check(*a)) return refuse(ErrorCode::InvalidReference, "regiment", "unknown_regiment", std::to_string(regiment_id));
    const CampaignProvinceState& p = province(a->province);
    if (p.owner != actor || p.controller != actor || p.besieged) return refuse(ErrorCode::InvalidArgument, "regiment", "not_at_home", p.key);
    const CampaignUnitType* u = unit(it->unit_key);
    if (u && !u->mercenary) country(actor).recruits += it->men;
    add_house_log(actor, "disbanded:" + country(actor).key + ":" + it->unit_key + ":" + std::to_string(it->men));
    it->men = 0;
    a->alive = army_alive_check(*a);
    return Status::success();
}

// A state that cannot pay its army sends part of it home before the money is gone: the least useful for
// their pay first, never the last who can still guard the cities.
void Campaign::Impl::run_ai_disband(u32 cid) {
    const CampaignCountryState& c = country(cid);
    for (int left = 4; left > 0; --left) {
        const i64 net = gold_net_milli(cid);
        if (net >= 0 || ledger.balance(c.gold_account) + 5 * net >= 0) return;
        int count = 0;
        const CampaignRegimentState* worst = nullptr;
        i64 worst_worth = 0;
        for (const CampaignRegimentState& r : regiments) {
            const CampaignArmyState* a = r.men > 0 ? army(r.army) : nullptr;
            const CampaignUnitType* u = a && a->country == cid ? unit(r.unit_key) : nullptr;
            if (!u) continue;
            ++count;
            const CampaignProvinceState& p = province(a->province);
            if (p.owner != cid || p.controller != cid || p.besieged) continue;
            const i64 worth = (u->attack_milli + u->defense_milli) * r.men * (100 + r.experience) / std::max<i64>(1000, u->upkeep_gold_milli);
            if (!worst || worth < worst_worth) worst = &r, worst_worth = worth;
        }
        if (!worst || count <= std::max(3, 2 * count_cities(cid))) return;
        if (!exec_disband(cid, worst->id).ok()) return;
    }
}

}  // namespace sim::imperium
