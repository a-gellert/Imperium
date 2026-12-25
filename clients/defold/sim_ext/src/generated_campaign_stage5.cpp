// Stage 5 ("game slice"): multi-country diplomacy (relations, claims, war declaration, defensive
// alliances, embassies, trade), construction/recruitment queues, AI development and P5 trade payments.

#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "campaign/campaign_internal.hpp"

namespace sim::imperium {

using foundation::Error;
using foundation::ErrorCode;
using foundation::Result;
using foundation::Status;

namespace {

Error s5err(ErrorCode code, const std::string& field, const std::string& key, const std::string& detail = {}) {
    return foundation::make_error(code, field, key, detail);
}

struct BuildInfo {
    const char* key;
    std::int64_t cost_milli;
    std::uint32_t seasons;
};

const BuildInfo* build_info(const std::string& key) {
    static const BuildInfo kBuilds[] = {
        {"farm", 24000, 2},
        {"market", 30000, 2},
        {"barracks", 36000, 2},
        {"walls", 40000, 3},
        {"temple", 28000, 2},
    };
    for (const BuildInfo& b : kBuilds) {
        if (key == b.key) return &b;
    }
    return nullptr;
}

bool is_cavalry_unit(const CampaignUnitType& u) { return (u.traits & tactics::kTraitCavalry) != 0; }

}  // namespace

std::int64_t Campaign::Impl::building_cost_milli(const std::string& building) const {
    if (realm.enabled) {
        const RealmChain* chain = realm.chain(building);
        return chain ? chain->levels.front().cost_milli : 0;
    }
    const BuildInfo* info = build_info(building);
    return info ? info->cost_milli : 0;
}

// --- relations ---

std::int32_t Campaign::Impl::relation_value(std::uint32_t a, std::uint32_t b) const {
    if (a == b) return 0;
    const std::uint32_t lo = std::min(a, b), hi = std::max(a, b);
    std::int32_t v = 0;
    auto it = base_relations.find({lo, hi});
    if (it != base_relations.end()) v = it->second;
    for (const CampaignRelationEffect& e : relation_effects) {
        if (e.a == lo && e.b == hi && season >= e.start_season && season < e.until_season) v += e.value;
    }
    const CampaignTradeState* tr = find_trade(lo, hi);
    if (tr && tr->active) v += 10;
    v += (ruler_fame(lo) + ruler_fame(hi)) / 2;
    v += kinship(lo, hi);
    return std::max<std::int32_t>(-100, std::min<std::int32_t>(100, v));
}

// One people, one faith, one order bring states closer; foreign gods keep them apart.
std::int32_t Campaign::Impl::kinship(std::uint32_t a, std::uint32_t b) const {
    if (!diplomacy.enabled) return 0;
    const CampaignCountryState& x = country(a);
    const CampaignCountryState& y = country(b);
    auto faith = [&](const CampaignCountryState& c) {
        const auto it = realm.culture_tradition.find(c.culture);
        return it != realm.culture_tradition.end() ? it->second : -1;
    };
    std::int32_t v = x.culture == y.culture ? diplomacy.kin_culture : 0;
    v += faith(x) == faith(y) ? diplomacy.kin_faith : diplomacy.kin_strangers;
    if (politics.enabled && x.government == y.government) v += diplomacy.kin_government;
    return v;
}

void Campaign::Impl::add_relation_effect(std::uint32_t a, std::uint32_t b, std::int32_t value, const std::string& kind,
                                         std::uint32_t start, std::uint32_t until) {
    if (a == b) return;
    const std::uint32_t lo = std::min(a, b), hi = std::max(a, b);
    for (CampaignRelationEffect& e : relation_effects) {
        if (e.a == lo && e.b == hi && e.kind == kind && season < e.until_season) {
            // Refresh semantics: extend the running effect without stacking its value.
            e.until_season = std::max(e.until_season, until);
            return;
        }
    }
    relation_effects.push_back(CampaignRelationEffect{lo, hi, value, start, until, kind});
    std::sort(relation_effects.begin(), relation_effects.end(), [](const CampaignRelationEffect& x, const CampaignRelationEffect& y) {
        if (x.a != y.a) return x.a < y.a;
        if (x.b != y.b) return x.b < y.b;
        if (x.kind != y.kind) return x.kind < y.kind;
        return x.until_season < y.until_season;
    });
}

void Campaign::Impl::remove_relation_effects(std::uint32_t a, std::uint32_t b, const std::string& kind) {
    const std::uint32_t lo = std::min(a, b), hi = std::max(a, b);
    relation_effects.erase(std::remove_if(relation_effects.begin(), relation_effects.end(),
                                          [&](const CampaignRelationEffect& e) {
                                              return e.a == lo && e.b == hi && e.kind == kind;
                                          }),
                           relation_effects.end());
}

// --- trade ---

CampaignTradeState* Campaign::Impl::find_trade(std::uint32_t a, std::uint32_t b) {
    for (CampaignTradeState& t : trades) {
        if ((t.buyer == a && t.seller == b) || (t.buyer == b && t.seller == a)) return &t;
    }
    return nullptr;
}
const CampaignTradeState* Campaign::Impl::find_trade(std::uint32_t a, std::uint32_t b) const {
    for (const CampaignTradeState& t : trades) {
        if ((t.buyer == a && t.seller == b) || (t.buyer == b && t.seller == a)) return &t;
    }
    return nullptr;
}

void Campaign::Impl::cancel_trade(CampaignTradeState& trade, bool violation) {
    if (!trade.active && !violation) return;
    const bool was_active = trade.active;
    trade.active = false;
    trade.blocked_seasons = 0;
    if (violation && was_active) {
        add_relation_effect(trade.buyer, trade.seller, -30, "violation", season, season + 12);
    }
}

bool Campaign::Impl::trade_route_exists(std::uint32_t buyer, std::uint32_t seller) const {
    std::set<std::uint32_t> allowed;
    allowed.insert(buyer);
    allowed.insert(seller);
    for (std::uint32_t a : allies_of(buyer)) allowed.insert(a);
    for (std::uint32_t a : allies_of(seller)) allowed.insert(a);
    // Lands open for trade (GDD §06): partners of either side let the caravans through.
    for (const CampaignTradeState& t : trades) {
        if (!t.active) continue;
        if (t.buyer == buyer || t.buyer == seller) allowed.insert(t.seller);
        if (t.seller == buyer || t.seller == seller) allowed.insert(t.buyer);
    }
    std::vector<std::uint8_t> seen(provinces.size() + 1, 0);
    std::vector<std::uint32_t> queue;
    for (const CampaignProvinceState& p : provinces) {
        if (p.owner == buyer || p.controller == buyer) {
            seen[p.id] = 1;
            queue.push_back(p.id);
        }
    }
    for (std::size_t qi = 0; qi < queue.size(); ++qi) {
        const CampaignProvinceState& p = province(queue[qi]);
        if (p.owner == seller || p.controller == seller) return true;
        for (std::uint32_t nb : p.neighbors) {
            if (seen[nb]) continue;
            const CampaignProvinceState& np = province(nb);
            const bool passable = allowed.count(np.owner) != 0 || allowed.count(np.controller) != 0;
            if (!passable) continue;
            seen[nb] = 1;
            queue.push_back(nb);
        }
    }
    return false;
}

bool Campaign::Impl::has_good_access(std::uint32_t country_id, const std::string& good) const {
    for (const CampaignProvinceState& p : provinces) {
        if (p.owner == country_id && p.controller == country_id && p.goods == good) return true;
    }
    // Imported goods are available only to the buyer after a successful payment and only
    // while the last payment is recent (a blockade stops both payment and access); never re-exported.
    for (const CampaignTradeState& t : trades) {
        // In the realm layer an agreement is an exchange: both sides get each other's goods.
        if (!t.active || !t.paid || (t.buyer != country_id && !(realm.enabled && t.seller == country_id))) continue;
        if (t.last_paid_season == 0 || season > t.last_paid_season + 1) continue;
        const std::uint32_t partner = t.buyer == country_id ? t.seller : t.buyer;
        for (const CampaignProvinceState& p : provinces) {
            if (p.owner == partner && p.controller == partner && p.goods == good) return true;
        }
    }
    return false;
}

// --- claims ---

bool Campaign::Impl::has_active_claim(std::uint32_t country_id, std::uint32_t province_id) const {
    for (const CampaignClaimState& c : claims) {
        if (c.country != country_id || c.province != province_id) continue;
        if (season >= c.active_from_season && season < c.until_season) return true;
    }
    return false;
}

std::int32_t Campaign::Impl::claim_cost_against(std::uint32_t country_id, std::uint32_t province_id) const {
    return has_active_claim(country_id, province_id) ? 20 : 30;
}

std::int32_t Campaign::Impl::city_price(std::uint32_t winner, std::uint32_t province_id) const {
    const PolGift* gift = gift_of(winner);
    const std::int32_t usual = province_id == country(province(province_id).owner).original_capital ? 40 : claim_cost_against(winner, province_id);
    return gift ? usual * gift->price_pct / 100 : usual;
}

// --- war score ---

void Campaign::Impl::apply_war_points(std::uint32_t a, std::uint32_t b, std::uint32_t winner, std::int32_t points,
                                      bool battle) {
    CampaignWarState* w = find_war(a, b);
    if (!w || !w->active || points <= 0) return;
    if (battle) {
        const std::int32_t sign = winner == w->a ? 1 : -1;
        const std::int32_t old_balance = w->battle_balance;
        const std::int32_t new_balance = std::max(-20, std::min(20, old_balance + sign * points));
        w->score = std::max(-100, std::min(100, w->score + (new_balance - old_balance)));
        w->battle_balance = new_balance;
    } else {
        if (winner == w->a) w->score = std::min(100, w->score + points);
        else w->score = std::max(-100, w->score - points);
    }
}

// --- Planning draft staging and P2 replay ---

std::string Campaign::Impl::pending_order_label(const CampaignPendingOrder& draft) const {
    auto prov_key = [&](std::uint32_t id) -> std::string {
        if (id >= 1 && id <= provinces.size()) return province(id).key;
        return std::to_string(id);
    };
    auto country_key = [&](std::uint32_t id) -> std::string {
        if (id >= 1 && id <= countries.size()) return country(id).key;
        return std::to_string(id);
    };
    switch (draft.kind) {
        case CampaignPendingOrder::Kind::OrderBuild:
            return "order_build:" + prov_key(draft.province) + ":" + draft.text;
        case CampaignPendingOrder::Kind::OrderRecruit:
            return "order_recruit:" + prov_key(draft.province) + ":" + draft.text;
        case CampaignPendingOrder::Kind::CancelBuild:
            return "cancel_build:" + prov_key(draft.province);
        case CampaignPendingOrder::Kind::CancelRecruit:
            return "cancel_recruit:" + prov_key(draft.province);
        case CampaignPendingOrder::Kind::SetClaim:
            return "set_claim:" + prov_key(draft.province);
        case CampaignPendingOrder::Kind::DeclareWar:
            return "declare_war:" + country_key(draft.enemy);
        case CampaignPendingOrder::Kind::Embassy:
            return "embassy:" + country_key(draft.enemy);
        case CampaignPendingOrder::Kind::ProposeTrade:
            return "propose_trade:" + country_key(draft.enemy) + ":" + std::to_string(draft.number);
        case CampaignPendingOrder::Kind::ProposeAlliance:
            return "propose_alliance:" + country_key(draft.enemy);
        case CampaignPendingOrder::Kind::ProposePeace:
            return "propose_peace:" + country_key(draft.enemy) +
                   (draft.cede ? ":cede:" + prov_key(draft.province) : draft.number == 1 ? ":gold" : draft.number == 2 ? ":vassal" : ":white");
        case CampaignPendingOrder::Kind::SetTax:
            return "set_tax:" + std::to_string(draft.number);
        case CampaignPendingOrder::Kind::SetPolicy:
            return "set_policy:" + prov_key(draft.province) + ":" + std::to_string(draft.number);
        case CampaignPendingOrder::Kind::SetReform:
            return "set_reform:" + draft.text;
        case CampaignPendingOrder::Kind::HoldRite:
            return "hold_rite:" + draft.text;
        case CampaignPendingOrder::Kind::Raze:
            return "raze:" + prov_key(draft.province) + ":" + draft.text;
        case CampaignPendingOrder::Kind::Appoint:
            return "appoint:" + std::to_string(draft.number) + ":" + draft.text + ":" + std::to_string(draft.enemy);
        case CampaignPendingOrder::Kind::GrantPrivilege:
            return "grant_privilege:" + std::to_string(draft.number) + ":" + draft.text;
        case CampaignPendingOrder::Kind::RevokePrivilege:
            return "revoke_privilege:" + std::to_string(draft.number) + ":" + draft.text;
        case CampaignPendingOrder::Kind::BackHouse:
            return "back_house:" + std::to_string(draft.number);
        case CampaignPendingOrder::Kind::HoldGames:
            return "hold_games";
        case CampaignPendingOrder::Kind::Marriage:
            return "marriage:" + country_key(draft.enemy);
        case CampaignPendingOrder::Kind::ProposeLaw:
            return "propose_law:" + draft.text + ":" + std::to_string(draft.number);
        case CampaignPendingOrder::Kind::Persuade:
            return std::string(draft.enemy == 2 ? "press_house:" : "gift_house:") + std::to_string(draft.number);
        case CampaignPendingOrder::Kind::TakeLoan:
            return "take_loan:" + std::to_string(draft.number);
        case CampaignPendingOrder::Kind::RepayLoan:
            return "repay_loan:" + std::to_string(draft.number);
        case CampaignPendingOrder::Kind::RepudiateLoan:
            return "repudiate_loan:" + std::to_string(draft.number);
        case CampaignPendingOrder::Kind::SendGift:
            return "send_gift:" + country_key(draft.enemy);
        case CampaignPendingOrder::Kind::ProposePact:
            return "propose_pact:" + country_key(draft.enemy);
        case CampaignPendingOrder::Kind::Guarantee:
            return "guarantee:" + country_key(draft.enemy);
        case CampaignPendingOrder::Kind::OfferVassal:
            return "offer_vassal:" + country_key(draft.enemy);
        case CampaignPendingOrder::Kind::ReleaseVassal:
            return "release_vassal:" + country_key(draft.enemy);
        case CampaignPendingOrder::Kind::JoinCoalition:
            return "join_coalition:" + country_key(draft.enemy);
        case CampaignPendingOrder::Kind::LeaveCoalition:
            return "leave_coalition:" + country_key(draft.enemy);
        case CampaignPendingOrder::Kind::ProposePassage:
            return "propose_passage:" + country_key(draft.enemy);
        case CampaignPendingOrder::Kind::CallAlly:
            return "call_ally:" + country_key(draft.enemy);
        case CampaignPendingOrder::Kind::BuildShips:
            return "build_ships:" + std::to_string(draft.number);
        case CampaignPendingOrder::Kind::ScrapShips:
            return "scrap_ships:" + std::to_string(draft.number);
        case CampaignPendingOrder::Kind::NameHeir:
            return "name_heir:" + std::to_string(draft.number);
        case CampaignPendingOrder::Kind::Disinherit:
            return "disinherit:" + std::to_string(draft.number);
        case CampaignPendingOrder::Kind::Disband:
            return "disband:" + std::to_string(draft.number);
        case CampaignPendingOrder::Kind::TeachHeir:
            return "teach_heir:" + std::to_string(draft.number) + ":" + draft.text;
        case CampaignPendingOrder::Kind::FleetTask:
            return "fleet_task:" + draft.text + (draft.enemy != 0 ? ":" + country_key(draft.enemy) : "");
    }
    return "unknown";
}

std::vector<std::string> Campaign::Impl::pending_order_labels() const {
    std::vector<std::string> out;
    out.reserve(pending_orders.size());
    for (const CampaignPendingOrder& draft : pending_orders) out.push_back(pending_order_label(draft));
    return out;
}

Status Campaign::Impl::execute_pending_order(const CampaignPendingOrder& draft) {
    switch (draft.kind) {
        case CampaignPendingOrder::Kind::OrderBuild:
            return exec_order_build(player_country, draft.province, draft.text);
        case CampaignPendingOrder::Kind::OrderRecruit:
            return exec_order_recruit(player_country, draft.province, draft.text);
        case CampaignPendingOrder::Kind::CancelBuild:
            return exec_cancel_build(draft.province);
        case CampaignPendingOrder::Kind::CancelRecruit:
            return exec_cancel_recruit(draft.province);
        case CampaignPendingOrder::Kind::SetClaim:
            return exec_set_claim(player_country, draft.province);
        case CampaignPendingOrder::Kind::DeclareWar:
            return exec_declare_war(player_country, draft.enemy);
        case CampaignPendingOrder::Kind::Embassy:
            return exec_embassy(player_country, draft.enemy);
        case CampaignPendingOrder::Kind::ProposeTrade:
            return exec_propose_trade(player_country, draft.enemy, draft.number);
        case CampaignPendingOrder::Kind::ProposeAlliance:
            return exec_propose_alliance(player_country, draft.enemy);
        case CampaignPendingOrder::Kind::ProposePeace:
            return exec_propose_peace(draft.enemy, draft.cede, draft.province, draft.number);
        case CampaignPendingOrder::Kind::SetTax:
            return exec_set_tax(player_country, draft.number);
        case CampaignPendingOrder::Kind::SetPolicy:
            return exec_set_policy(player_country, draft.province, draft.number);
        case CampaignPendingOrder::Kind::SetReform:
            return exec_set_reform(player_country, draft.text);
        case CampaignPendingOrder::Kind::HoldRite:
            return exec_hold_rite(player_country, draft.text);
        case CampaignPendingOrder::Kind::Raze:
            return exec_raze(player_country, draft.province, draft.text);
        case CampaignPendingOrder::Kind::Appoint:
            return exec_appoint(player_country, static_cast<std::uint32_t>(draft.number), draft.text, draft.enemy);
        case CampaignPendingOrder::Kind::GrantPrivilege:
        case CampaignPendingOrder::Kind::RevokePrivilege:
            return exec_privilege(player_country, static_cast<std::uint32_t>(draft.number), draft.text,
                                  draft.kind == CampaignPendingOrder::Kind::GrantPrivilege);
        case CampaignPendingOrder::Kind::BackHouse:
            return exec_back_house(player_country, static_cast<std::uint32_t>(draft.number));
        case CampaignPendingOrder::Kind::HoldGames:
            return exec_hold_games(player_country);
        case CampaignPendingOrder::Kind::NameHeir:
            return exec_name_heir(player_country, static_cast<std::uint32_t>(draft.number));
        case CampaignPendingOrder::Kind::Disinherit:
            return exec_disinherit(player_country, static_cast<std::uint32_t>(draft.number));
        case CampaignPendingOrder::Kind::TeachHeir:
            return exec_teach(player_country, static_cast<std::uint32_t>(draft.number), draft.text);
        case CampaignPendingOrder::Kind::Disband:
            return exec_disband(player_country, static_cast<std::uint32_t>(draft.number));
        case CampaignPendingOrder::Kind::Marriage:
            return exec_marriage(player_country, draft.enemy);
        case CampaignPendingOrder::Kind::ProposeLaw:
            return exec_propose_law(player_country, draft.text, draft.number);
        case CampaignPendingOrder::Kind::Persuade:
            return exec_persuade(player_country, static_cast<std::uint32_t>(draft.number), draft.enemy);
        case CampaignPendingOrder::Kind::TakeLoan:
            return exec_take_loan(player_country, static_cast<std::uint32_t>(draft.number));
        case CampaignPendingOrder::Kind::RepayLoan:
        case CampaignPendingOrder::Kind::RepudiateLoan:
            return exec_repay_loan(player_country, static_cast<std::uint32_t>(draft.number), draft.kind == CampaignPendingOrder::Kind::RepudiateLoan);
        case CampaignPendingOrder::Kind::SendGift:
        case CampaignPendingOrder::Kind::ProposePact:
        case CampaignPendingOrder::Kind::Guarantee:
        case CampaignPendingOrder::Kind::OfferVassal:
        case CampaignPendingOrder::Kind::ReleaseVassal:
        case CampaignPendingOrder::Kind::JoinCoalition:
        case CampaignPendingOrder::Kind::LeaveCoalition:
        case CampaignPendingOrder::Kind::ProposePassage:
        case CampaignPendingOrder::Kind::CallAlly:
            return exec_diplomacy(player_country, draft.kind, draft.enemy);
        case CampaignPendingOrder::Kind::BuildShips:
            return exec_build_ships(player_country, draft.number);
        case CampaignPendingOrder::Kind::ScrapShips:
            return exec_scrap_ships(player_country, draft.number);
        case CampaignPendingOrder::Kind::FleetTask:
            return exec_fleet_task(player_country, draft.text, draft.enemy);
    }
    return Status::err(s5err(ErrorCode::InvariantFailed, "draft", "unknown_draft_kind",
                             std::to_string(static_cast<int>(draft.kind))));
}

void Campaign::Impl::replay_pending_drafts() {
    for (const CampaignPendingOrder& draft : pending_orders) {
        (void)execute_pending_order(draft);
    }
}

void Campaign::Impl::apply_pending_orders() {
    for (const CampaignPendingOrder& draft : pending_orders) {
        Status st = execute_pending_order(draft);
        if (!st.ok()) add_log("draft_cancelled:" + pending_order_label(draft));
    }
    pending_orders.clear();
}

Status Campaign::Impl::stage_pending_order(const CampaignPendingOrder& draft) {
    if (stage != SeasonStage::Planning || finished) {
        return Status::err(s5err(ErrorCode::WrongPhase, "phase", "wrong_phase", to_string(stage)));
    }
    // Validate on a deep copy with all earlier drafts already applied, then record the draft
    // without touching the real campaign state (charging and effects happen at P2).
    std::unique_ptr<Impl> scratch(new Impl(*this));
    // Changing one's mind about the tax or the reform replaces the earlier draft.
    const bool replaces = draft.kind == CampaignPendingOrder::Kind::SetTax || draft.kind == CampaignPendingOrder::Kind::SetReform ||
                          draft.kind == CampaignPendingOrder::Kind::FleetTask;
    auto drop_same = [&](std::vector<CampaignPendingOrder>& list) {
        list.erase(std::remove_if(list.begin(), list.end(), [&](const CampaignPendingOrder& d) { return d.kind == draft.kind; }),
                   list.end());
    };
    if (replaces) drop_same(scratch->pending_orders);
    scratch->replay_pending_drafts();
    Status st = scratch->execute_pending_order(draft);
    if (!st.ok()) return st;
    if (replaces) drop_same(pending_orders);
    pending_orders.push_back(draft);
    return Status::success();
}

// --- public Planning command wrappers (append a validated draft) ---

Status Campaign::order_build(std::uint32_t province_id, const std::string& building) {
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::OrderBuild;
    draft.province = province_id;
    draft.text = building;
    return impl_->stage_pending_order(draft);
}

Status Campaign::cancel_build(std::uint32_t province_id) {
    Impl& s = *impl_;
    if (s.stage != SeasonStage::Planning || s.finished) {
        return Status::err(s5err(ErrorCode::WrongPhase, "phase", "wrong_phase", to_string(s.stage)));
    }
    // A construction ordered in this same Planning phase is a free draft: withdraw it without
    // charging or refunding anything (GDD §03 P1).
    for (std::size_t i = s.pending_orders.size(); i > 0; --i) {
        const CampaignPendingOrder& draft = s.pending_orders[i - 1];
        if (draft.kind == CampaignPendingOrder::Kind::OrderBuild && draft.province == province_id) {
            s.pending_orders.erase(s.pending_orders.begin() + static_cast<std::ptrdiff_t>(i - 1));
            return Status::success();
        }
    }
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::CancelBuild;
    draft.province = province_id;
    return s.stage_pending_order(draft);
}

Status Campaign::order_recruit(std::uint32_t province_id, const std::string& unit_key) {
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::OrderRecruit;
    draft.province = province_id;
    draft.text = unit_key;
    return impl_->stage_pending_order(draft);
}

Status Campaign::cancel_recruit(std::uint32_t province_id) {
    Impl& s = *impl_;
    if (s.stage != SeasonStage::Planning || s.finished) {
        return Status::err(s5err(ErrorCode::WrongPhase, "phase", "wrong_phase", to_string(s.stage)));
    }
    // A recruitment ordered in this same Planning phase is a free draft: withdraw it without
    // charging or refunding anything (GDD §03 P1).
    for (std::size_t i = s.pending_orders.size(); i > 0; --i) {
        const CampaignPendingOrder& draft = s.pending_orders[i - 1];
        if (draft.kind == CampaignPendingOrder::Kind::OrderRecruit && draft.province == province_id) {
            s.pending_orders.erase(s.pending_orders.begin() + static_cast<std::ptrdiff_t>(i - 1));
            return Status::success();
        }
    }
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::CancelRecruit;
    draft.province = province_id;
    return s.stage_pending_order(draft);
}

Status Campaign::set_claim(std::uint32_t province_id) {
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::SetClaim;
    draft.province = province_id;
    return impl_->stage_pending_order(draft);
}

Status Campaign::declare_war(std::uint32_t enemy_id) {
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::DeclareWar;
    draft.enemy = enemy_id;
    return impl_->stage_pending_order(draft);
}

Status Campaign::embassy(std::uint32_t enemy_id) {
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::Embassy;
    draft.enemy = enemy_id;
    return impl_->stage_pending_order(draft);
}

Status Campaign::propose_trade(std::uint32_t enemy_id, std::int32_t gold_per_season) {
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::ProposeTrade;
    draft.enemy = enemy_id;
    draft.number = gold_per_season;
    return impl_->stage_pending_order(draft);
}

Status Campaign::propose_alliance(std::uint32_t enemy_id) {
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::ProposeAlliance;
    draft.enemy = enemy_id;
    return impl_->stage_pending_order(draft);
}

Status Campaign::set_tax(std::int32_t rate_bp) {
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::SetTax;
    draft.number = rate_bp;
    return impl_->stage_pending_order(draft);
}

Status Campaign::set_policy(std::uint32_t province_id, std::int32_t policy) {
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::SetPolicy;
    draft.province = province_id;
    draft.number = policy;
    return impl_->stage_pending_order(draft);
}

Status Campaign::set_reform(const std::string& reform) {
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::SetReform;
    draft.text = reform;
    return impl_->stage_pending_order(draft);
}

Status Campaign::hold_rite(const std::string& god) {
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::HoldRite;
    draft.text = god;
    return impl_->stage_pending_order(draft);
}

Status Campaign::appoint(std::uint32_t person, const std::string& office, std::uint32_t target) {
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::Appoint;
    draft.number = static_cast<std::int32_t>(person);
    draft.text = office;
    draft.enemy = target;
    return impl_->stage_pending_order(draft);
}

Status Campaign::set_privilege(std::uint32_t house, const std::string& privilege, bool grant) {
    CampaignPendingOrder draft;
    draft.kind = grant ? CampaignPendingOrder::Kind::GrantPrivilege : CampaignPendingOrder::Kind::RevokePrivilege;
    draft.number = static_cast<std::int32_t>(house);
    draft.text = privilege;
    return impl_->stage_pending_order(draft);
}

Status Campaign::back_house(std::uint32_t house) {
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::BackHouse;
    draft.number = static_cast<std::int32_t>(house);
    return impl_->stage_pending_order(draft);
}

Status Campaign::name_heir(std::uint32_t person) {
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::NameHeir;
    draft.number = static_cast<std::int32_t>(person);
    return impl_->stage_pending_order(draft);
}

Status Campaign::disinherit(std::uint32_t person) {
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::Disinherit;
    draft.number = static_cast<std::int32_t>(person);
    return impl_->stage_pending_order(draft);
}

Status Campaign::disband_regiment(std::uint32_t regiment_id) {
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::Disband;
    draft.number = static_cast<std::int32_t>(regiment_id);
    return impl_->stage_pending_order(draft);
}

Status Campaign::teach_heir(std::uint32_t person, const std::string& skill) {
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::TeachHeir;
    draft.number = static_cast<std::int32_t>(person);
    draft.text = skill;
    return impl_->stage_pending_order(draft);
}

Status Campaign::hold_games() {
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::HoldGames;
    return impl_->stage_pending_order(draft);
}

Status Campaign::marriage(std::uint32_t country_id) {
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::Marriage;
    draft.enemy = country_id;
    return impl_->stage_pending_order(draft);
}

Status Campaign::propose_law(const std::string& law, std::int32_t option) {
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::ProposeLaw;
    draft.text = law;
    draft.number = option;
    return impl_->stage_pending_order(draft);
}

Status Campaign::persuade(std::uint32_t house, bool pressure) {
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::Persuade;
    draft.number = static_cast<std::int32_t>(house);
    draft.enemy = pressure ? 2 : 1;
    return impl_->stage_pending_order(draft);
}

Status Campaign::take_loan(std::uint32_t house) {
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::TakeLoan;
    draft.number = static_cast<std::int32_t>(house);
    return impl_->stage_pending_order(draft);
}

Status Campaign::repay_loan(std::uint32_t house, bool repudiate) {
    CampaignPendingOrder draft;
    draft.kind = repudiate ? CampaignPendingOrder::Kind::RepudiateLoan : CampaignPendingOrder::Kind::RepayLoan;
    draft.number = static_cast<std::int32_t>(house);
    return impl_->stage_pending_order(draft);
}

Status Campaign::order_ships(std::int32_t count) {
    CampaignPendingOrder draft;
    draft.kind = count < 0 ? CampaignPendingOrder::Kind::ScrapShips : CampaignPendingOrder::Kind::BuildShips;
    draft.number = count < 0 ? -count : count;
    return impl_->stage_pending_order(draft);
}

Status Campaign::set_fleet_task(const std::string& task, std::uint32_t target) {
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::FleetTask;
    draft.text = task;
    draft.enemy = target;
    return impl_->stage_pending_order(draft);
}

Status Campaign::raze_building(std::uint32_t province_id, const std::string& building) {
    CampaignPendingOrder draft;
    draft.kind = CampaignPendingOrder::Kind::Raze;
    draft.province = province_id;
    draft.text = building;
    return impl_->stage_pending_order(draft);
}

// --- Stage 5 immediate command workers (no Planning stage check) ---

Status Campaign::Impl::exec_order_build(std::uint32_t actor, std::uint32_t province_id, const std::string& building) {
    Impl& s = *this;
    if (realm.enabled) return exec_realm_build(actor, province_id, building);
    if (province_id == 0 || province_id > s.provinces.size()) {
        return Status::err(s5err(ErrorCode::InvalidReference, "province", "unknown_province", std::to_string(province_id)));
    }
    const BuildInfo* info = build_info(building);
    if (!info) return Status::err(s5err(ErrorCode::InvalidArgument, "building", "unknown_building", building));
    CampaignProvinceState& p = s.province(province_id);
    if (p.owner != actor || p.controller != actor) {
        return Status::err(s5err(ErrorCode::InvalidArgument, "province", "not_own_controlled", p.key));
    }
    if (s.has_building(p, building.c_str())) {
        return Status::err(s5err(ErrorCode::InvalidArgument, "building", "already_built", building));
    }
    const std::int32_t slots = s.effective_capital(actor) == province_id ? 4 : 3;
    if (static_cast<int32_t>(p.buildings.size()) >= slots) {
        return Status::err(s5err(ErrorCode::InvalidArgument, "building", "building_slots_full", p.key));
    }
    if (!p.build_type.empty()) return Status::err(s5err(ErrorCode::InvalidArgument, "building", "build_slot_busy", p.build_type));
    CampaignCountryState& c = s.country(actor);
    if (c.crisis) {
        return Status::err(s5err(ErrorCode::InsufficientResource, "country", "crisis_blocks_orders", "build"));
    }
    if (s.ledger.balance(c.gold_account) < info->cost_milli) {
        return Status::err(s5err(ErrorCode::InsufficientResource, "gold", "insufficient_gold", building));
    }
    (void)s.ledger.post(strategy::Currency::Gold, c.gold_account, s.ledger.system_account(strategy::Currency::Gold),
                        info->cost_milli, "build_order:" + p.key + ":" + building, s.season);
    p.build_type = building;
    p.build_left = info->seasons;
    s.add_house_log(actor, "build_order:" + p.key + ":" + building);
    return Status::success();
}

Status Campaign::Impl::exec_cancel_build(std::uint32_t province_id) {
    Impl& s = *this;
    if (province_id == 0 || province_id > s.provinces.size()) {
        return Status::err(s5err(ErrorCode::InvalidReference, "province", "unknown_province", std::to_string(province_id)));
    }
    CampaignProvinceState& p = s.province(province_id);
    if (p.owner != s.player_country || p.controller != s.player_country) {
        return Status::err(s5err(ErrorCode::InvalidArgument, "province", "not_own_controlled", p.key));
    }
    if (p.build_type.empty()) return Status::err(s5err(ErrorCode::InvalidArgument, "building", "no_build_order", p.key));
    const BuildInfo* info = build_info(p.build_type);
    if (info || s.realm.enabled) {
        const std::int64_t refund = (s.realm.enabled ? p.build_cost_milli : info->cost_milli) / 2;
        if (refund > 0) {
            (void)s.ledger.post(strategy::Currency::Gold, s.ledger.system_account(strategy::Currency::Gold),
                                s.country(s.player_country).gold_account, refund, "build_cancel:" + p.key, s.season);
        }
    }
    s.add_log("build_cancel:" + p.key + ":" + p.build_type);
    p.build_cost_milli = 0;
    p.build_type.clear();
    p.build_left = 0;
    return Status::success();
}

// --- recruitment queue ---

Status Campaign::Impl::exec_order_recruit(std::uint32_t actor, std::uint32_t province_id, const std::string& unit_key) {
    Impl& s = *this;
    if (province_id == 0 || province_id > s.provinces.size()) {
        return Status::err(s5err(ErrorCode::InvalidReference, "province", "unknown_province", std::to_string(province_id)));
    }
    const CampaignUnitType* u = s.unit(unit_key);
    if (!u) return Status::err(s5err(ErrorCode::InvalidReference, "unit", "unknown_unit", unit_key));
    CampaignProvinceState& p = s.province(province_id);
    if (p.owner != actor || p.controller != actor) {
        return Status::err(s5err(ErrorCode::InvalidArgument, "province", "not_own_controlled", p.key));
    }
    if (!p.recruit_unit.empty()) {
        return Status::err(s5err(ErrorCode::InvalidArgument, "province", "recruit_slot_busy", p.recruit_unit));
    }
    CampaignCountryState& c = s.country(actor);
    if (c.crisis) {
        return Status::err(s5err(ErrorCode::InsufficientResource, "country", "crisis_blocks_orders", "recruit"));
    }
    // Prerequisites (GDD §06, §09): militia and slingers anywhere; the rest need barracks;
    // heavy infantry also needs a forge and iron (the forge is not in the slice); cavalry needs horses.
    if (u->needs) {
        if (Status can = s.can_raise(actor, p, *u); !can.ok()) return can;
    } else if (unit_key == "base:heavy_infantry" && s.realm.enabled) {
        if (!s.has_building(p, "workshop")) {
            return Status::err(s5err(ErrorCode::InvalidArgument, "unit", "building_required", "workshop"));
        }
        if (!s.has_good_access(actor, "iron")) {
            return Status::err(s5err(ErrorCode::InsufficientResource, "unit", "resource_required", "iron"));
        }
    } else if (unit_key == "base:heavy_infantry") {
        return Status::err(s5err(ErrorCode::InvalidArgument, "unit", "building_required", "forge"));
    }
    const bool needs_barracks = !u->needs && unit_key != "base:militia" && unit_key != "base:slingers";
    if (needs_barracks && !s.has_building(p, "barracks")) {
        return Status::err(s5err(ErrorCode::InvalidArgument, "unit", "building_required", "barracks"));
    }
    if (!u->needs && is_cavalry_unit(*u) && !s.has_good_access(actor, "horses")) {
        return Status::err(s5err(ErrorCode::InsufficientResource, "unit", "resource_required", "horses"));
    }
    if (c.recruits < u->levy()) {
        return Status::err(s5err(ErrorCode::InsufficientResource, "recruits", "insufficient_recruits", unit_key));
    }
    // Spring recruitment discount: 10% off gold (GDD §03).
    std::int64_t cost_gold = u->cost_gold_milli;
    if (s.is_spring()) cost_gold = cost_gold * 9 / 10;
    if (s.realm.enabled && !u->mercenary) {
        cost_gold = cost_gold * (100 - std::min(50, s.city_effect(p, RealmEffect::RecruitDiscount))) / 100;
    }
    if (s.ledger.balance(c.gold_account) < cost_gold) {
        return Status::err(s5err(ErrorCode::InsufficientResource, "gold", "insufficient_gold", unit_key));
    }
    if (s.ledger.balance(c.grain_account) < u->grain_milli) {
        return Status::err(s5err(ErrorCode::InsufficientResource, "grain", "insufficient_grain", unit_key));
    }
    const strategy::AccountId sys_gold = s.ledger.system_account(strategy::Currency::Gold);
    const strategy::AccountId sys_grain = s.ledger.system_account(strategy::Currency::Grain);
    (void)s.ledger.post(strategy::Currency::Gold, c.gold_account, sys_gold, cost_gold,
                        "recruit_order:" + p.key + ":" + unit_key, s.season);
    (void)s.ledger.post(strategy::Currency::Grain, c.grain_account, sys_grain, u->grain_milli,
                        "recruit_ration:" + p.key + ":" + unit_key, s.season);
    c.recruits -= u->levy();
    if (u->mercenary) s.merc_ready[s.country(actor).key + ":" + unit_key] = s.season + 10;
    p.recruit_unit = unit_key;
    p.recruit_country = actor;
    p.recruit_cost_gold_milli = cost_gold;
    p.recruit_left = u->needs ? u->seasons : (is_cavalry_unit(*u) || unit_key == "base:heavy_infantry") ? 2u : 1u;
    s.add_house_log(actor, "recruit_order:" + p.key + ":" + unit_key);
    return Status::success();
}

Status Campaign::Impl::exec_cancel_recruit(std::uint32_t province_id) {
    Impl& s = *this;
    if (province_id == 0 || province_id > s.provinces.size()) {
        return Status::err(s5err(ErrorCode::InvalidReference, "province", "unknown_province", std::to_string(province_id)));
    }
    CampaignProvinceState& p = s.province(province_id);
    if (p.owner != s.player_country || p.controller != s.player_country) {
        return Status::err(s5err(ErrorCode::InvalidArgument, "province", "not_own_controlled", p.key));
    }
    if (p.recruit_unit.empty()) {
        return Status::err(s5err(ErrorCode::InvalidArgument, "recruit", "no_recruit_order", p.key));
    }
    const CampaignUnitType* u = s.unit(p.recruit_unit);
    const std::uint32_t owner_country = p.recruit_country != 0 ? p.recruit_country : s.player_country;
    if (u && owner_country <= s.countries.size()) {
        CampaignCountryState& c = s.country(owner_country);
        const strategy::AccountId sys_gold = s.ledger.system_account(strategy::Currency::Gold);
        const strategy::AccountId sys_grain = s.ledger.system_account(strategy::Currency::Grain);
        if (u->cost_gold_milli > 0) {
            const std::int64_t refund = p.recruit_cost_gold_milli > 0 ? p.recruit_cost_gold_milli : u->cost_gold_milli;
            (void)s.ledger.post(strategy::Currency::Gold, sys_gold, c.gold_account, refund,
                                "recruit_cancel:" + p.key, s.season);
        }
        if (u->grain_milli > 0) {
            (void)s.ledger.post(strategy::Currency::Grain, sys_grain, c.grain_account, u->grain_milli,
                                "recruit_cancel:" + p.key, s.season);
        }
        c.recruits += u->levy();
        if (u->mercenary) s.merc_ready.erase(c.key + ":" + u->key);
    }
    s.add_log("recruit_cancel:" + p.key + ":" + p.recruit_unit);
    p.recruit_unit.clear();
    p.recruit_left = 0;
    p.recruit_country = 0;
    p.recruit_cost_gold_milli = 0;
    return Status::success();
}

// --- claims and war declaration ---

Status Campaign::Impl::exec_set_claim(std::uint32_t actor, std::uint32_t province_id) {
    Impl& s = *this;
    if (province_id == 0 || province_id > s.provinces.size()) {
        return Status::err(s5err(ErrorCode::InvalidReference, "province", "unknown_province", std::to_string(province_id)));
    }
    const CampaignProvinceState& target = s.province(province_id);
    if (target.owner == actor) {
        return Status::err(s5err(ErrorCode::InvalidArgument, "province", "own_province", target.key));
    }
    bool adjacent = false;
    for (std::uint32_t nb : target.neighbors) {
        const CampaignProvinceState& np = s.province(nb);
        if (np.owner == actor && np.controller == actor) {
            adjacent = true;
            break;
        }
    }
    if (!adjacent) {
        return Status::err(s5err(ErrorCode::InvalidArgument, "province", "not_adjacent", target.key));
    }
    for (const CampaignClaimState& c : s.claims) {
        if (c.country == actor && c.province == province_id && s.season < c.until_season) {
            return Status::err(s5err(ErrorCode::InvalidArgument, "claim", "already_claimed", target.key));
        }
    }
    CampaignCountryState& c = s.country(actor);
    if (c.influence < 8) {
        return Status::err(s5err(ErrorCode::InsufficientResource, "influence", "insufficient_influence", "8"));
    }
    c.influence -= 8;
    CampaignClaimState cl;
    cl.country = actor;
    cl.province = province_id;
    cl.started_season = s.season;
    cl.active_from_season = s.season + 2;
    cl.until_season = s.season + 2 + 8;
    s.claims.push_back(cl);
    s.add_log(actor == s.player_country ? "claim:" + target.key : "claim_by:" + c.key + ":" + target.key);
    return Status::success();
}

void Campaign::Impl::call_allies_into_war(std::uint32_t defender, std::uint32_t attacker) {
    for (std::uint32_t ally : defenders_of(defender, attacker)) {
        if (ally == attacker || ally == defender) continue;
        if (ally > countries.size() || country(ally).eliminated) continue;
        if (at_war(ally, attacker)) continue;
        if (truce_active(ally, attacker)) continue;
        if (diplomacy.enabled) {
            // Whoever is bound to both sides picks the attacked one.
            const auto pair = std::make_pair(std::min(ally, attacker), std::max(ally, attacker));
            alliances.erase(std::remove(alliances.begin(), alliances.end(), pair), alliances.end());
        }
        start_war(ally, attacker);
        add_log("call_to_arms:" + country(ally).key + ":" + country(defender).key + ":" + country(attacker).key);
    }
}

Status Campaign::Impl::exec_declare_war(std::uint32_t actor, std::uint32_t enemy_id) {
    Impl& s = *this;
    if (enemy_id == 0 || enemy_id > s.countries.size() || enemy_id == actor) {
        return Status::err(s5err(ErrorCode::InvalidReference, "enemy", "unknown_country", std::to_string(enemy_id)));
    }
    if (s.country(enemy_id).eliminated) {
        return Status::err(s5err(ErrorCode::InvalidReference, "enemy", "eliminated_country", std::to_string(enemy_id)));
    }
    if (s.at_war(actor, enemy_id)) {
        return Status::err(s5err(ErrorCode::InvalidArgument, "enemy", "already_at_war", std::to_string(enemy_id)));
    }
    if (s.regency(actor)) return Status::err(s5err(ErrorCode::InvalidArgument, "enemy", "regency", ""));
    if (s.truce_active(actor, enemy_id)) {
        return Status::err(s5err(ErrorCode::InvalidArgument, "enemy", "truce_active", std::to_string(enemy_id)));
    }
    bool has_casus_belli = false;
    if (s.diplomacy.enabled) {
        const std::uint32_t lord = s.country(actor).overlord, its_lord = s.country(enemy_id).overlord;
        if (its_lord == actor) return Status::err(s5err(ErrorCode::InvalidArgument, "enemy", "own_vassal", std::to_string(enemy_id)));
        if (lord != 0 && lord != enemy_id) return Status::err(s5err(ErrorCode::InvalidArgument, "kind", "vassal_bound", ""));
        if (s.pact_active(actor, enemy_id)) return Status::err(s5err(ErrorCode::InvalidArgument, "enemy", "pact_active", std::to_string(enemy_id)));
        if (its_lord != 0 && s.truce_active(actor, its_lord)) return Status::err(s5err(ErrorCode::InvalidArgument, "enemy", "truce_active", std::to_string(its_lord)));
        if (lord == enemy_id) {
            // A war of freedom: the bond is broken and nobody calls it unjust.
            CampaignCountryState& c = s.country(actor);
            c.overlord = 0;
            s.remove_relation_effects(actor, enemy_id, "vassal");
            s.add_relation_effect(actor, enemy_id, -30, "violation", s.season, s.season + 12);
            s.add_log("freedom_war:" + c.key + ":" + s.country(enemy_id).key);
            has_casus_belli = true;
        }
        if (s.country(actor).coalition == enemy_id) has_casus_belli = true;
        if (std::any_of(s.guarantees.begin(), s.guarantees.end(), [&](const CampaignGuarantee& g) { return g.by == actor && g.of == enemy_id; })) {
            s.add_relation_effect(actor, enemy_id, -30, "violation", s.season, s.season + 12);
        }
    }
    for (const CampaignClaimState& cl : s.claims) {
        if (cl.country != actor) continue;
        if (s.season < cl.active_from_season || s.season >= cl.until_season) continue;
        if (s.province(cl.province).owner == enemy_id) {
            has_casus_belli = true;
            break;
        }
    }
    // Attacking an ally breaks the alliance with a violation penalty.
    if (s.allied(actor, enemy_id)) {
        const auto pair = std::make_pair(std::min(actor, enemy_id), std::max(actor, enemy_id));
        s.alliances.erase(std::remove(s.alliances.begin(), s.alliances.end(), pair), s.alliances.end());
        s.add_relation_effect(actor, enemy_id, -30, "violation", s.season, s.season + 12);
        s.add_log("alliance_broken:" + s.country(actor).key + ":" + s.country(enemy_id).key);
    }
    // War immediately terminates an active trade agreement as a violation.
    if (CampaignTradeState* tr = s.find_trade(actor, enemy_id); tr && tr->active) {
        s.cancel_trade(*tr, true);
        s.add_log("trade_cancelled_by_war:" + s.country(enemy_id).key);
    }
    if (!has_casus_belli) {
        for (CampaignProvinceState& p : s.provinces) {
            if (p.owner == actor && p.controller == actor) {
                p.loyalty = std::max<std::int32_t>(0, p.loyalty - 5);
            }
        }
        if (actor == s.player_country) s.add_log("war_without_claim:" + s.country(enemy_id).key);
        s.spread_fear(actor, enemy_id, s.diplomacy.threat_unjust_war);
    }
    s.start_war(actor, enemy_id);
    s.add_log("war_declared:" + s.country(actor).key + ":" + s.country(enemy_id).key);
    s.call_allies_into_war(enemy_id, actor);
    s.sync_vassal_wars();
    return Status::success();
}

// --- diplomacy: embassy, trade, alliance ---

Status Campaign::Impl::exec_embassy(std::uint32_t actor, std::uint32_t enemy_id) {
    Impl& s = *this;
    if (enemy_id == 0 || enemy_id > s.countries.size() || enemy_id == actor) {
        return Status::err(s5err(ErrorCode::InvalidReference, "enemy", "unknown_country", std::to_string(enemy_id)));
    }
    if (s.country(enemy_id).eliminated) {
        return Status::err(s5err(ErrorCode::InvalidReference, "enemy", "eliminated_country", std::to_string(enemy_id)));
    }
    const auto pair = std::make_pair(std::min(actor, enemy_id), std::max(actor, enemy_id));
    auto it = s.last_embassy.find(pair);
    if (it != s.last_embassy.end() && it->second != 0 && s.season < it->second + 4) {
        return Status::err(s5err(ErrorCode::InvalidArgument, "embassy", "embassy_cooldown", std::to_string(it->second + 4)));
    }
    CampaignCountryState& c = s.country(actor);
    if (c.influence < 4) {
        return Status::err(s5err(ErrorCode::InsufficientResource, "influence", "insufficient_influence", "4"));
    }
    c.influence -= 4;
    s.add_relation_effect(actor, enemy_id, 15, "embassy", s.season, s.season + 8);
    s.last_embassy[pair] = s.season;
    s.add_log(actor == s.player_country ? "embassy:" + s.country(enemy_id).key : "embassy_by:" + c.key + ":" + s.country(enemy_id).key);
    return Status::success();
}

Status Campaign::Impl::exec_propose_trade(std::uint32_t actor, std::uint32_t enemy_id, std::int32_t gold_per_season) {
    Impl& s = *this;
    if (enemy_id == 0 || enemy_id > s.countries.size() || enemy_id == actor) {
        return Status::err(s5err(ErrorCode::InvalidReference, "enemy", "unknown_country", std::to_string(enemy_id)));
    }
    if (s.country(enemy_id).eliminated) {
        return Status::err(s5err(ErrorCode::InvalidReference, "enemy", "eliminated_country", std::to_string(enemy_id)));
    }
    if (gold_per_season < 2 || gold_per_season > 8) {
        return Status::err(s5err(ErrorCode::InvalidArgument, "gold", "out_of_range", "2..8"));
    }
    if (s.at_war(actor, enemy_id)) {
        return Status::err(s5err(ErrorCode::InvalidArgument, "enemy", "at_war", std::to_string(enemy_id)));
    }
    if (const CampaignTradeState* existing = s.find_trade(actor, enemy_id); existing && existing->active) {
        return Status::err(s5err(ErrorCode::InvalidArgument, "trade", "trade_exists", std::to_string(enemy_id)));
    }
    if (!s.trade_route_exists(actor, enemy_id)) {
        return Status::err(s5err(ErrorCode::InvalidArgument, "trade", "no_trade_route", std::to_string(enemy_id)));
    }
    const std::int32_t rel = s.relation_value(actor, enemy_id);
    if (rel < -20) {
        return Status::err(s5err(ErrorCode::InsufficientResource, "trade", "trade_refused",
                                 "relations " + std::to_string(rel) + " < -20"));
    }
    // Replace a terminated record of this pair with the new agreement.
    s.trades.erase(std::remove_if(s.trades.begin(), s.trades.end(), [&](const CampaignTradeState& t) {
        return (t.buyer == actor && t.seller == enemy_id) || (t.buyer == enemy_id && t.seller == actor);
    }), s.trades.end());
    CampaignTradeState tr;
    tr.buyer = actor;
    tr.seller = enemy_id;
    tr.gold_per_season_milli = static_cast<std::int64_t>(gold_per_season) * strategy::kMoneyUnit;
    tr.start_season = s.season;
    tr.end_season = s.season + 8;
    tr.active = true;
    tr.paid = false;
    tr.blocked_seasons = 0;
    s.trades.push_back(tr);
    std::sort(s.trades.begin(), s.trades.end(), [](const CampaignTradeState& x, const CampaignTradeState& y) {
        if (x.buyer != y.buyer) return x.buyer < y.buyer;
        return x.seller < y.seller;
    });
    s.add_log((actor == s.player_country ? "trade_signed:" : "trade_by:" + s.country(actor).key + ":") + s.country(enemy_id).key + ":" +
              std::to_string(gold_per_season));
    return Status::success();
}

Status Campaign::Impl::exec_propose_alliance(std::uint32_t actor, std::uint32_t enemy_id) {
    Impl& s = *this;
    if (enemy_id == 0 || enemy_id > s.countries.size() || enemy_id == actor) {
        return Status::err(s5err(ErrorCode::InvalidReference, "enemy", "unknown_country", std::to_string(enemy_id)));
    }
    if (s.country(enemy_id).eliminated) {
        return Status::err(s5err(ErrorCode::InvalidReference, "enemy", "eliminated_country", std::to_string(enemy_id)));
    }
    if (s.at_war(actor, enemy_id)) {
        return Status::err(s5err(ErrorCode::InvalidArgument, "enemy", "at_war", std::to_string(enemy_id)));
    }
    if (s.allied(actor, enemy_id)) {
        return Status::err(s5err(ErrorCode::InvalidArgument, "enemy", "already_allied", std::to_string(enemy_id)));
    }
    if (s.country(actor).overlord != 0) return Status::err(s5err(ErrorCode::InvalidArgument, "kind", "vassal_bound", ""));
    if (s.country(enemy_id).overlord != 0) {
        return Status::err(s5err(ErrorCode::InvalidArgument, "enemy", "is_vassal", s.country(s.country(enemy_id).overlord).key));
    }
    if (s.allies_of(actor).size() >= 2) {
        return Status::err(s5err(ErrorCode::InsufficientResource, "alliance", "too_many_alliances", "player"));
    }
    if (s.allies_of(enemy_id).size() >= 2) {
        return Status::err(s5err(ErrorCode::InsufficientResource, "alliance", "too_many_alliances", s.country(enemy_id).key));
    }
    const std::int32_t rel = s.relation_value(actor, enemy_id);
    if (rel + s.common_cause(actor, enemy_id) < 35) {
        return Status::err(s5err(ErrorCode::InsufficientResource, "alliance", "alliance_refused",
                                 "relations " + std::to_string(rel) + " < 35"));
    }
    CampaignCountryState& c = s.country(actor);
    if (c.influence < 6) {
        return Status::err(s5err(ErrorCode::InsufficientResource, "influence", "insufficient_influence", "6"));
    }
    c.influence -= 6;
    s.alliances.emplace_back(std::min(actor, enemy_id), std::max(actor, enemy_id));
    std::sort(s.alliances.begin(), s.alliances.end());
    s.add_log(actor == s.player_country ? "alliance:" + s.country(enemy_id).key : "alliance_by:" + c.key + ":" + s.country(enemy_id).key);
    return Status::success();
}

// --- P5 trade payments ---

void Campaign::Impl::run_trade_payments() {
    const strategy::AccountId sys_gold = ledger.system_account(strategy::Currency::Gold);
    (void)sys_gold;
    for (CampaignTradeState& t : trades) {
        if (!t.active) continue;
        if (season < t.start_season) continue;
        bool end_it = false;
        if (country(t.buyer).eliminated || country(t.seller).eliminated || at_war(t.buyer, t.seller)) {
            end_it = true;
        } else if (!trade_route_exists(t.buyer, t.seller)) {
            t.blocked_seasons += 1;
            add_log("trade_blocked:" + country(t.buyer).key + ":" + country(t.seller).key);
            if (t.blocked_seasons >= 2) end_it = true;
        } else {
            const std::int64_t payment = t.gold_per_season_milli;
            const std::int64_t buyer_gold = ledger.balance(country(t.buyer).gold_account);
            if (buyer_gold < payment) {
                t.blocked_seasons += 1;
                add_log("trade_missed:" + country(t.buyer).key + ":" + country(t.seller).key);
                if (t.blocked_seasons >= 2) end_it = true;
            } else {
                (void)ledger.post(strategy::Currency::Gold, country(t.buyer).gold_account, country(t.seller).gold_account,
                                  payment, "trade:" + country(t.buyer).key + "-" + country(t.seller).key, season);
                t.blocked_seasons = 0;
                t.paid = true;
                t.last_paid_season = season;
                add_house_log(t.buyer == player_country ? t.buyer : t.seller, "trade_paid:" + country(t.buyer).key + ":" + country(t.seller).key);
            }
        }
        if (!end_it && season + 1 >= t.end_season) end_it = true;
        if (end_it) {
            t.active = false;
            t.blocked_seasons = 0;
            add_log("trade_ended:" + country(t.buyer).key + ":" + country(t.seller).key);
        }
    }
}

// --- P7 queues ---

// A new regiment in a city: it joins the troops that stand there or forms an army of its own.
std::uint32_t Campaign::Impl::place_regiment(std::uint32_t cid, std::uint32_t province_id, const CampaignUnitType& u, std::int32_t experience) {
    // max_regiments_per_army = 12: join the first own army in the province with a free slot,
    // otherwise a new army is raised.
    auto regiment_count = [&](std::uint32_t army_id) {
        std::uint32_t n = 0;
        for (const CampaignRegimentState& r : regiments) {
            if (r.army == army_id && r.men > 0) ++n;
        }
        return n;
    };
    CampaignArmyState* host = nullptr;
    for (CampaignArmyState& a : armies) {
        if (a.country != cid || a.province != province_id || !army_alive_check(a)) continue;
        if (regiment_count(a.id) >= 12) continue;
        host = &a;
        break;
    }
    if (!host) {
        CampaignArmyState na;
        na.id = next_army_id++;
        na.country = cid;
        na.province = province_id;
        na.key = "levy_" + std::to_string(na.id);
        na.name_key = "army.new";
        na.alive = true;
        na.supplied = true;
        na.next_supplied = true;
        na.baggage_milli = 0;
        na.baggage_account = ledger.open_account("army:" + na.key + ":baggage", strategy::Currency::Grain);
        na.retreated_this_season = false;
        na.fought_this_season = false;
        na.has_order = false;
        na.siege = true;
        na.priority = 0;
        na.path_index = 0;
        na.move_points_left = 4;
        na.order_done = true;
        armies.push_back(na);
        std::sort(armies.begin(), armies.end(), [](const CampaignArmyState& x, const CampaignArmyState& y) {
            return x.id < y.id;
        });
        host = army(na.id);
    }
    CampaignRegimentState nr;
    nr.id = next_regiment_id++;
    nr.army = host ? host->id : 0;
    nr.unit_key = u.key;
    nr.men = u.men;
    nr.experience = experience;
    nr.hunger_remainder_milli = 0;
    regiments.push_back(nr);
    std::sort(regiments.begin(), regiments.end(), [](const CampaignRegimentState& x, const CampaignRegimentState& y) {
        return x.id < y.id;
    });
    return nr.id;
}

void Campaign::Impl::run_queues() {
    const strategy::AccountId sys_gold = ledger.system_account(strategy::Currency::Gold);
    const strategy::AccountId sys_grain = ledger.system_account(strategy::Currency::Grain);
    // Construction queue: paused while occupied or besieged.
    for (CampaignProvinceState& p : provinces) {
        if (p.build_type.empty()) continue;
        if (p.controller != p.owner || p.besieged) continue;
        if (p.build_left > 1) {
            p.build_left -= 1;
            continue;
        }
        const std::string building = p.build_type;
        p.build_type.clear();
        p.build_left = 0;
        if (realm.enabled) {
            finish_realm_building(p, building);
            continue;
        }
        if (!has_building(p, building.c_str())) {
            p.buildings.push_back(building);
            std::sort(p.buildings.begin(), p.buildings.end());
        }
        if (building == "walls") {
            p.has_walls = true;
            p.max_resilience += 2;
            p.resilience = std::min<std::int32_t>(p.max_resilience, p.resilience + 2);
        }
        add_log("build_done:" + p.key + ":" + building);
    }
    // Recruitment queue: paused while occupied or besieged; completion creates a regiment at P7.
    for (CampaignProvinceState& p : provinces) {
        if (p.recruit_unit.empty()) continue;
        if (p.controller != p.owner || p.besieged) continue;
        if (p.recruit_left > 1) {
            p.recruit_left -= 1;
            continue;
        }
        const std::string unit_key = p.recruit_unit;
        const std::uint32_t cid = p.recruit_country != 0 ? p.recruit_country : p.owner;
        const CampaignUnitType* u = unit(unit_key);
        p.recruit_unit.clear();
        p.recruit_left = 0;
        p.recruit_country = 0;
        p.recruit_cost_gold_milli = 0;
        if (!u || cid == 0 || cid > countries.size()) {
            add_log("recruit_failed:" + p.key + ":" + unit_key);
            continue;
        }
        const std::int32_t experience = realm.enabled && !u->mercenary ? std::max(0, std::min(100, u->experience + city_effect(p, RealmEffect::RecruitXp))) : u->experience;
        const std::uint32_t id = place_regiment(cid, p.id, *u, experience);
        add_log("recruit_done:" + p.key + ":" + unit_key + ":" + std::to_string(id));
    }
    (void)sys_gold;
    (void)sys_grain;
}

// --- AI development ---

void Campaign::Impl::plan_ai_development() {
    for (CampaignCountryState& c : countries) {
        if (c.id == player_country || c.eliminated || c.crisis || style_of(c.id)) continue;
        bool built = false;
        for (CampaignProvinceState& p : provinces) {
            if (built) break;
            if (p.owner != c.id || p.controller != c.id || !p.build_type.empty()) continue;
            const std::int32_t slots = effective_capital(c.id) == p.id ? 4 : 3;
            if (static_cast<std::int32_t>(p.buildings.size()) >= slots) continue;
            static const char* const kOrder[] = {"market", "farm", "barracks", "temple", "walls"};
            for (const char* b : kOrder) {
                const BuildInfo* info = build_info(b);
                if (!info || has_building(p, b)) continue;
                if (b == std::string("walls") && p.has_walls) continue;
                const std::int64_t gold = ledger.balance(c.gold_account);
                if (gold < info->cost_milli + 10000) continue;  // keep a small reserve
                (void)ledger.post(strategy::Currency::Gold, c.gold_account, ledger.system_account(strategy::Currency::Gold),
                                  info->cost_milli, "build_order:" + p.key + ":" + b, season);
                p.build_type = b;
                p.build_left = info->seasons;
                add_log("ai_build:" + c.key + ":" + p.key + ":" + b);
                built = true;
                break;
            }
        }
        bool recruited = false;
        for (CampaignProvinceState& p : provinces) {
            if (recruited) break;
            if (p.owner != c.id || p.controller != c.id || !p.recruit_unit.empty()) continue;
            const bool has_barracks = has_building(p, "barracks");
            std::vector<std::string> candidates;
            if (has_barracks && has_good_access(c.id, "horses")) candidates.push_back("base:light_cavalry");
            if (has_barracks) {
                candidates.push_back("base:swordsmen");
                candidates.push_back("base:spearmen");
            }
            candidates.push_back("base:slingers");
            candidates.push_back("base:militia");
            for (const std::string& key : candidates) {
                const CampaignUnitType* u = unit(key);
                if (!u) continue;
                const bool needs_barracks = key != "base:militia" && key != "base:slingers";
                if (needs_barracks && !has_barracks) continue;
                if (is_cavalry_unit(*u) && !has_good_access(c.id, "horses")) continue;
                if (c.recruits < u->men) continue;
                std::int64_t cost_gold = u->cost_gold_milli;
                if (is_spring()) cost_gold = cost_gold * 9 / 10;
                const std::int64_t gold = ledger.balance(c.gold_account);
                if (gold < cost_gold + 10000) continue;
                if (ledger.balance(c.grain_account) < u->grain_milli) continue;
                (void)ledger.post(strategy::Currency::Gold, c.gold_account, ledger.system_account(strategy::Currency::Gold),
                                  cost_gold, "recruit_order:" + p.key + ":" + key, season);
                (void)ledger.post(strategy::Currency::Grain, c.grain_account, ledger.system_account(strategy::Currency::Grain),
                                  u->grain_milli, "recruit_ration:" + p.key + ":" + key, season);
                c.recruits -= u->men;
                p.recruit_unit = key;
                p.recruit_country = c.id;
                p.recruit_cost_gold_milli = cost_gold;
                p.recruit_left = (is_cavalry_unit(*u) || key == "base:heavy_infantry") ? 2u : 1u;
                add_log("ai_recruit:" + c.key + ":" + p.key + ":" + key);
                recruited = true;
                break;
            }
        }
    }
}

}  // namespace sim::imperium
