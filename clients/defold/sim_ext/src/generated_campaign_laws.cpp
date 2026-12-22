// Laws and loans (part of the scenario block "politics"): bills, votes of the houses and of the
// assembly, persuasion, a change of the constitution, and money borrowed from the great houses.
// A vote has no dice: the player sees how everybody stands and has until the end of the season
// after the proposal to change it.

#include <algorithm>
#include <string>
#include <vector>

#include "campaign/campaign_internal.hpp"

namespace sim::imperium {

using foundation::Error;
using foundation::ErrorCode;
using foundation::Status;
using i64 = std::int64_t;
using u32 = std::uint32_t;

namespace {

constexpr std::int32_t kStand = 30;      // for a house that likes the new law or hates the old one
constexpr std::int32_t kPersuaded = 35;
constexpr std::int32_t kOldOrder = 15;  // nobody changes the constitution lightly
constexpr std::size_t kMaxLoans = 2;

Error lerr(ErrorCode code, const std::string& field, const std::string& key, const std::string& detail = {}) {
    return foundation::make_error(code, field, key, detail);
}

bool has(const std::vector<std::int32_t>& v, std::int32_t x) { return std::find(v.begin(), v.end(), x) != v.end(); }

std::int32_t clamp32(i64 v, i64 lo, i64 hi) { return static_cast<std::int32_t>(std::max(lo, std::min(hi, v))); }

// +1 when the interest gains by the option, -1 when it loses.
std::int32_t stand(const PolLawOption& o, std::int32_t interest) { return (has(o.likes, interest) ? 1 : 0) - (has(o.dislikes, interest) ? 1 : 0); }

i64 cities_of(const std::vector<CampaignProvinceState>& provinces, u32 country_id) {
    i64 n = 0;
    for (const CampaignProvinceState& p : provinces) n += p.owner == country_id ? 1 : 0;
    return n;
}

}  // namespace

void Campaign::Impl::setup_laws() {
    for (CampaignCountryState& c : countries) {
        c.laws.resize(politics.laws.size(), 0);
        c.law_ready.assign(politics.laws.size(), 0);
        for (std::size_t i = 0; i < politics.laws.size(); ++i) {
            if (!politics.laws[i].constitution) continue;
            const std::vector<PolLawOption>& o = politics.laws[i].options;
            for (std::size_t k = 0; k < o.size(); ++k) {
                if (o[k].key == c.government) c.laws[i] = static_cast<std::int32_t>(k);
            }
        }
    }
}

// How the laws in force please a house, on top of its other reasons.
std::int32_t Campaign::Impl::law_content(const CampaignCountryState& c, std::int32_t interest) const {
    std::int32_t v = 0;
    for (std::size_t i = 0; i < politics.laws.size() && i < c.laws.size(); ++i) {
        v += 5 * stand(politics.laws[i].options[static_cast<std::size_t>(c.laws[i])], interest);
    }
    return clamp32(v, -15, 15);
}

CampaignVote Campaign::Impl::law_vote(const CampaignCountryState& c, std::int32_t law, std::int32_t option,
                                      const std::vector<std::uint8_t>& persuaded) const {
    CampaignVote v;
    const PolLaw& l = politics.laws[static_cast<std::size_t>(law)];
    const PolLawOption& now = l.options[static_cast<std::size_t>(c.laws[static_cast<std::size_t>(law)])];
    const PolLawOption& next = l.options[static_cast<std::size_t>(option)];
    const PolGovernment* gov = politics.government(c.government);
    auto count = [&](std::int32_t score, i64 weight) {
        if (score > 0) v.yes += static_cast<std::int32_t>(weight);
        if (score < 0) v.no += static_cast<std::int32_t>(weight);
    };
    for (std::size_t h = 0; h < c.houses.size(); ++h) {
        const CampaignHouse& house = c.houses[h];
        std::int32_t score = house.favour - 50 + kStand * stand(next, house.interest) - kStand / 2 * stand(now, house.interest);
        i64 weight = house.influence;
        if (c.has_ruler && h == c.ruling_house) {
            score += politics.leaders.enabled ? 5 + c.authority / 5 : 15;  // the ruler speaks for the bill
            if (gov) weight = weight * gov->ruler_voice / 100;
        }
        else if (politics.leaders.enabled) score += (c.authority - 50) / 5;
        if (l.constitution) score -= kOldOrder;
        if (h < persuaded.size() && persuaded[h] != 0) score += kPersuaded;
        v.scores.push_back(score);
        count(score, weight);
    }
    if (gov && gov->people_voice > 0) {
        auto gain = [&](RealmEffect e) { return next.effects[static_cast<std::size_t>(e)] - now.effects[static_cast<std::size_t>(e)]; };
        i64 loyalty = 0, cities = 0;
        for (const CampaignProvinceState& p : provinces) {
            if (p.owner != c.id) continue;
            loyalty += p.loyalty;
            ++cities;
        }
        v.people = static_cast<std::int32_t>(cities > 0 ? loyalty / cities : 0) - 65 + 15 * gain(RealmEffect::Loyalty) - 2 * gain(RealmEffect::TaxPct) +
                   gain(RealmEffect::Prosperity) + gain(RealmEffect::Tolerance) / 3;
        if (l.constitution) v.people -= kOldOrder;
        count(v.people, gov->people_voice);
    }
    v.passes = v.yes > 0 && 100 * v.yes > l.majority * (v.yes + v.no);
    return v;
}

i64 Campaign::Impl::gift_cost(const CampaignCountryState& c, u32 house) const {
    return (politics.gift_gold + c.houses[house].influence / 4) * 1000LL * (5 + cities_of(provinces, c.id)) / 10;
}

i64 Campaign::Impl::loan_offer(const CampaignCountryState& c, u32 house) const {
    if (politics.loan_base <= 0) return 0;
    return (politics.loan_base + politics.loan_per_city * cities_of(provinces, c.id) + c.houses[house].influence / 2) * 1000LL;
}

// --- the season (P8) ---

void Campaign::Impl::run_bill(CampaignCountryState& c) {
    if (c.bill.law < 0 || season < c.bill.vote_season) return;
    const CampaignBill bill = c.bill;
    c.bill = CampaignBill{};
    const std::size_t at = static_cast<std::size_t>(bill.law);
    const PolLaw& law = politics.laws[at];
    const PolLawOption& option = law.options[static_cast<std::size_t>(bill.option)];
    const CampaignVote v = law_vote(c, bill.law, bill.option, bill.persuaded);
    const std::string what = c.key + ":" + law.key + ":" + option.key + ":" + std::to_string(v.yes) + ":" + std::to_string(v.no);
    if (!v.passes) {
        c.concord = std::max(0, c.concord - 2);
        c.law_ready[at] = season + 1 + politics.law_lost_cooldown;
        add_house_log(c.id, "law_failed:" + what);
        change_authority(c.id, -4, "law_failed");
        return;
    }
    c.laws[at] = bill.option;
    c.law_ready[at] = season + 1 + politics.law_cooldown;
    for (CampaignHouse& h : c.houses) h.favour = clamp32(h.favour + 10 * stand(option, h.interest), 0, 100);
    c.concord = std::max(0, c.concord - (law.constitution ? 12 : 3));
    if (law.constitution) {
        c.government = option.key;
        const PolGovernment* gov = politics.government(c.government);
        c.next_election = gov && gov->term > 0 ? season + gov->term : 0;
        c.backed_house = -1;
    }
    change_authority(c.id, 2, "law");
    add_log("law_passed:" + what);
}

// Creditors are paid with the other expenses (run_realm_budget); here the debt goes down.
void Campaign::Impl::run_loans(CampaignCountryState& c) {
    for (std::size_t h = 0; h < c.houses.size(); ++h) {
        CampaignHouse& house = c.houses[h];
        if (house.loan_milli <= 0) continue;
        house.loan_milli = std::max<i64>(0, house.loan_milli - house.loan_payment_milli);
        if (house.loan_milli > 0) continue;
        house.loan_payment_milli = 0;
        house.favour = std::min(100, house.favour + 3);
        add_house_log(c.id, "loan_repaid:" + c.key + ":" + std::to_string(h));
    }
}

// --- orders ---

Status Campaign::Impl::exec_propose_law(u32 actor, const std::string& key, std::int32_t option) {
    if (politics.laws.empty()) return Status::err(lerr(ErrorCode::InvalidArgument, "kind", "politics_disabled"));
    CampaignCountryState& c = country(actor);
    std::size_t at = 0;
    while (at < politics.laws.size() && politics.laws[at].key != key) ++at;
    if (at == politics.laws.size()) return Status::err(lerr(ErrorCode::InvalidReference, "law", "unknown_law", key));
    const PolLaw& law = politics.laws[at];
    if (option < 0 || option >= static_cast<std::int32_t>(law.options.size())) {
        return Status::err(lerr(ErrorCode::InvalidArgument, "option", "out_of_range", std::to_string(option)));
    }
    if (c.bill.law >= 0) return Status::err(lerr(ErrorCode::InvalidArgument, "law", "bill_pending", politics.laws[static_cast<std::size_t>(c.bill.law)].key));
    if (c.laws[at] == option) return Status::err(lerr(ErrorCode::InvalidArgument, "option", "law_in_force", key));
    if (season < c.law_ready[at]) return Status::err(lerr(ErrorCode::InvalidArgument, "law", "law_cooldown", std::to_string(c.law_ready[at])));
    if (c.influence < law.influence) {
        return Status::err(lerr(ErrorCode::InsufficientResource, "influence", "insufficient_influence", std::to_string(law.influence)));
    }
    c.influence -= law.influence;
    c.bill.law = static_cast<std::int32_t>(at);
    c.bill.option = option;
    c.bill.vote_season = season + 1;
    c.bill.persuaded.assign(c.houses.size(), 0);
    return Status::success();
}

Status Campaign::Impl::exec_persuade(u32 actor, u32 house, u32 means) {
    if (politics.laws.empty()) return Status::err(lerr(ErrorCode::InvalidArgument, "kind", "politics_disabled"));
    CampaignCountryState& c = country(actor);
    if (c.bill.law < 0) return Status::err(lerr(ErrorCode::InvalidArgument, "house", "no_bill"));
    if (house >= c.houses.size()) return Status::err(lerr(ErrorCode::InvalidReference, "house", "unknown_house", std::to_string(house)));
    if (means != 1 && means != 2) return Status::err(lerr(ErrorCode::InvalidArgument, "means", "out_of_range", std::to_string(means)));
    if (c.bill.persuaded[house] != 0) return Status::err(lerr(ErrorCode::InvalidArgument, "house", "already_persuaded", std::to_string(house)));
    if (means == 1) {
        const i64 cost = gift_cost(c, house);
        if (ledger.balance(c.gold_account) < cost) return Status::err(lerr(ErrorCode::InsufficientResource, "gold", "insufficient_gold", "gift"));
        (void)ledger.post(strategy::Currency::Gold, c.gold_account, ledger.system_account(strategy::Currency::Gold), cost, "gift", season);
        c.houses[house].favour = std::min(100, c.houses[house].favour + 4);
    } else {
        if (c.influence < politics.pressure_influence) {
            return Status::err(lerr(ErrorCode::InsufficientResource, "influence", "insufficient_influence", std::to_string(politics.pressure_influence)));
        }
        c.influence -= politics.pressure_influence;
        c.houses[house].favour = std::max(0, c.houses[house].favour - 10);
    }
    c.bill.persuaded[house] = static_cast<std::uint8_t>(means);
    return Status::success();
}

Status Campaign::Impl::exec_take_loan(u32 actor, u32 house) {
    if (politics.loan_base <= 0) return Status::err(lerr(ErrorCode::InvalidArgument, "kind", "politics_disabled"));
    CampaignCountryState& c = country(actor);
    if (house >= c.houses.size()) return Status::err(lerr(ErrorCode::InvalidReference, "house", "unknown_house", std::to_string(house)));
    std::size_t open = 0;
    for (const CampaignHouse& h : c.houses) open += h.loan_milli > 0 ? 1 : 0;
    CampaignHouse& h = c.houses[house];
    if (h.loan_milli > 0) return Status::err(lerr(ErrorCode::InvalidArgument, "house", "loan_exists", std::to_string(house)));
    if (open >= kMaxLoans) return Status::err(lerr(ErrorCode::InvalidArgument, "house", "too_many_loans", std::to_string(kMaxLoans)));
    if (h.favour < politics.loan_favour) {
        return Status::err(lerr(ErrorCode::InsufficientResource, "favour", "loan_refused", std::to_string(politics.loan_favour)));
    }
    const i64 sum = loan_offer(c, house);
    (void)ledger.post(strategy::Currency::Gold, ledger.system_account(strategy::Currency::Gold), c.gold_account, sum, "loan", season);
    // Whole payments only, so that the last one closes the debt exactly.
    h.loan_payment_milli = sum * (100 + politics.loan_interest) / 100 / politics.loan_seasons;
    h.loan_milli = h.loan_payment_milli * politics.loan_seasons;
    add_house_log(c.id, "loan_taken:" + c.key + ":" + std::to_string(house) + ":" + std::to_string(sum / 1000));
    return Status::success();
}

Status Campaign::Impl::exec_repay_loan(u32 actor, u32 house, bool repudiate) {
    CampaignCountryState& c = country(actor);
    if (house >= c.houses.size()) return Status::err(lerr(ErrorCode::InvalidReference, "house", "unknown_house", std::to_string(house)));
    CampaignHouse& h = c.houses[house];
    if (h.loan_milli <= 0) return Status::err(lerr(ErrorCode::InvalidArgument, "house", "no_loan", std::to_string(house)));
    if (repudiate) {
        h.favour = std::max(0, h.favour - 45);
        h.influence = std::max(0, h.influence - 8);
        for (std::size_t i = 0; i < c.houses.size(); ++i) {
            if (i != house) c.houses[i].favour = std::max(0, c.houses[i].favour - 6);
        }
        c.concord = std::max(0, c.concord - 12);
        change_authority(c.id, -8, "debt");
        add_log("loan_repudiated:" + c.key + ":" + std::to_string(house));
    } else {
        if (ledger.balance(c.gold_account) < h.loan_milli) return Status::err(lerr(ErrorCode::InsufficientResource, "gold", "insufficient_gold", "loan"));
        (void)ledger.post(strategy::Currency::Gold, c.gold_account, ledger.system_account(strategy::Currency::Gold), h.loan_milli, "loan", season);
        h.favour = std::min(100, h.favour + 3);
    }
    h.loan_milli = h.loan_payment_milli = 0;
    return Status::success();
}

// --- AI ---

std::int32_t Campaign::Impl::law_wish(const CampaignCountryState& c, const CampaignAiStyle& style, std::int32_t law, std::int32_t option) const {
    const PolLawOption& o = politics.laws[static_cast<std::size_t>(law)].options[static_cast<std::size_t>(option)];
    auto effect = [&](RealmEffect e) { return o.effects[static_cast<std::size_t>(e)]; };
    std::int32_t wish = 0;
    for (const auto& [l, k] : style.laws) wish += l == law && k == option ? 30 : 0;
    for (const CampaignHouse& h : c.houses) wish += stand(o, h.interest) * h.influence / 2;
    if (ledger.balance(c.gold_account) < (style.gold_reserve + 30) * 1000LL) wish += 2 * effect(RealmEffect::TaxPct) + effect(RealmEffect::UpkeepDiscount);
    if (!enemies_of(c.id).empty()) wish += effect(RealmEffect::RecruitsPct) + 3 * effect(RealmEffect::Morale);
    i64 loyalty = 0, cities = 0;
    for (const CampaignProvinceState& p : provinces) {
        if (p.owner != c.id) continue;
        loyalty += p.loyalty;
        ++cities;
    }
    if (cities > 0 && loyalty / cities < 65) wish += 12 * effect(RealmEffect::Loyalty) + effect(RealmEffect::Tolerance) / 2;
    const u32 stream = 5000 + c.id * 100 + static_cast<u32>(law * 10 + option);
    return wish + static_cast<std::int32_t>(foundation::Rng::derive(seed, foundation::RngTask::Ai, 0, stream).bounded(41)) - 20;
}

void Campaign::Impl::run_ai_laws(u32 cid, const CampaignAiStyle& style) {
    CampaignCountryState& c = country(cid);
    const i64 reserve = style.gold_reserve * 1000LL;
    // Borrow when the treasury is empty in war, pay back early when it is full.
    if (politics.loan_base > 0) {
        const i64 gold = ledger.balance(c.gold_account);
        std::size_t lender = 0;
        for (std::size_t h = 1; h < c.houses.size(); ++h) {
            if (c.houses[h].favour > c.houses[lender].favour) lender = h;
        }
        if (gold < 0 || (gold < reserve && !enemies_of(cid).empty())) (void)exec_take_loan(cid, static_cast<u32>(lender));
        for (std::size_t h = 0; h < c.houses.size(); ++h) {
            if (c.houses[h].loan_milli > 0 && ledger.balance(c.gold_account) > c.houses[h].loan_milli + reserve + 120000) {
                (void)exec_repay_loan(cid, static_cast<u32>(h), false);
            }
        }
    }
    if (politics.laws.empty()) return;
    if (c.bill.law < 0 && season % 3 == cid % 3 && c.concord >= 35) {
        // The most wanted law that has a chance: at most one house has to be won over. Wishes come from the
        // style of the ruler, the needs of the day, the houses, and a taste that differs in every campaign.
        std::int32_t best = 0, best_law = -1, best_option = 0;
        for (std::size_t at = 0; at < politics.laws.size(); ++at) {
            const PolLaw& law = politics.laws[at];
            if (season < c.law_ready[at] || c.influence < law.influence + 4) continue;
            const std::int32_t now = law_wish(c, style, static_cast<std::int32_t>(at), c.laws[at]);
            for (std::size_t o = 0; o < law.options.size(); ++o) {
                const std::int32_t option = static_cast<std::int32_t>(o);
                if (c.laws[at] == option) continue;
                const std::int32_t gain = law_wish(c, style, static_cast<std::int32_t>(at), option) - now - (law.constitution ? 45 : 15);
                if (gain <= best) continue;
                bool chance = law_vote(c, static_cast<std::int32_t>(at), option, {}).passes;
                for (std::size_t h = 0; h < c.houses.size() && !chance; ++h) {
                    std::vector<std::uint8_t> one(c.houses.size(), 0);
                    one[h] = 1;
                    chance = law_vote(c, static_cast<std::int32_t>(at), option, one).passes;
                }
                if (!chance) continue;
                best = gain;
                best_law = static_cast<std::int32_t>(at);
                best_option = option;
            }
        }
        if (best_law >= 0) (void)exec_propose_law(cid, politics.laws[static_cast<std::size_t>(best_law)].key, best_option);
    }
    if (c.bill.law < 0 || law_vote(c, c.bill.law, c.bill.option, c.bill.persuaded).passes) return;
    for (std::size_t h = 0; h < c.houses.size(); ++h) {
        if (c.bill.persuaded[h] != 0) continue;
        std::vector<std::uint8_t> one = c.bill.persuaded;
        one[h] = 1;
        if (!law_vote(c, c.bill.law, c.bill.option, one).passes) continue;
        const bool rich = ledger.balance(c.gold_account) - gift_cost(c, static_cast<u32>(h)) > reserve + 20000;
        (void)exec_persuade(cid, static_cast<u32>(h), rich ? 1 : 2);
        break;
    }
}

}  // namespace sim::imperium
