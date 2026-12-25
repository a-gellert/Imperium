// Diplomacy beyond pairs (scenario block "diplomacy"): the fear of a conqueror and coalitions
// against it, vassals and their tribute, non-aggression pacts, guarantees and gifts of gold.
// Without the block nothing here runs and older scenarios keep their results.

#include <algorithm>
#include <cstdlib>
#include <iterator>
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

Status derr(ErrorCode code, const std::string& field, const std::string& key, const std::string& detail = {}) {
    return Status::err(foundation::make_error(code, field, key, detail));
}

}  // namespace

// --- fear ---

std::int32_t Campaign::Impl::fear(u32 who, u32 of) const {
    if (!diplomacy.enabled || who == of || who == 0 || of == 0) return 0;
    return threat[(who - 1) * countries.size() + (of - 1)];
}

void Campaign::Impl::change_fear(u32 who, u32 of, std::int32_t delta) {
    if (!diplomacy.enabled || who == of) return;
    std::int32_t& v = threat[(who - 1) * countries.size() + (of - 1)];
    v = std::max(0, std::min(100, v + delta));
}

bool Campaign::Impl::borders(u32 a, u32 b) const {
    for (const CampaignProvinceState& p : provinces) {
        if (p.owner != a) continue;
        for (u32 nb : p.neighbors) {
            if (province(nb).owner == b) return true;
        }
    }
    return false;
}

// A conquest frightens the victim and everybody next to the conqueror or the victim; the rest half as much.
void Campaign::Impl::spread_fear(u32 aggressor, u32 victim, std::int32_t points) {
    if (!diplomacy.enabled || points <= 0) return;
    if (const PolGift* g = gift_of(aggressor)) points = points * g->fear_pct / 100;
    for (const CampaignCountryState& c : countries) {
        if (c.id == aggressor || c.eliminated || allied(c.id, aggressor)) continue;
        const bool near = c.id == victim || borders(c.id, aggressor) || borders(c.id, victim);
        if (!near && diplomacy.distant_calm) continue;  // on a map of the world the news does not get that far
        change_fear(c.id, aggressor, near ? points : points / 2);
    }
}

// --- who stands behind whom ---

std::int32_t Campaign::Impl::count_cities(u32 id) const {
    std::int32_t n = 0;
    for (const CampaignProvinceState& p : provinces) n += p.owner == id ? 1 : 0;
    return n;
}

std::vector<u32> Campaign::Impl::vassals_of(u32 id) const {
    std::vector<u32> out;
    for (const CampaignCountryState& c : countries) {
        if (c.overlord == id && !c.eliminated) out.push_back(c.id);
    }
    return out;
}

// Everybody who goes to war with `attacker` when it attacks `victim`.
std::vector<u32> Campaign::Impl::defenders_of(u32 victim, u32 attacker) const {
    std::vector<u32> out = allies_of(victim);
    if (diplomacy.enabled) {
        const CampaignCountryState& v = country(victim);
        for (const CampaignCountryState& c : countries) {
            const bool same_coalition = v.coalition == attacker && c.coalition == attacker;
            const bool bound = c.overlord == victim || v.overlord == c.id;
            if (same_coalition || bound) out.push_back(c.id);
        }
        for (const CampaignGuarantee& g : guarantees) {
            if (g.of == victim && season < g.until_season) out.push_back(g.by);
        }
        out.erase(std::remove_if(out.begin(), out.end(), [&](u32 id) {
            return id == victim || id == attacker || country(id).eliminated || country(id).overlord == attacker || country(attacker).overlord == id;
        }), out.end());
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
    }
    return out;
}

bool Campaign::Impl::pact_active(u32 a, u32 b) const {
    for (const CampaignPact& p : pacts) {
        if (p.a == std::min(a, b) && p.b == std::max(a, b) && season < p.until_season) return true;
    }
    return false;
}

// Is the war fought at all? Allies at the other end of the world only sent a letter.
bool Campaign::Impl::real_war(const CampaignWarState& w) const {
    if (!diplomacy.distant_calm || w.score != 0) return true;
    return borders(w.a, w.b);
}

// Land taken by a country or by those who fight under it.
bool Campaign::Impl::holds(u32 id, const CampaignProvinceState& p) const {
    return p.controller == id || (p.controller != p.owner && country(p.controller).overlord == id);
}

// --- the leader ---

u32 Campaign::Impl::glory_leader() const {
    if (!diplomacy.enabled || diplomacy.leader_from == 0 || season < diplomacy.leader_from) return 0;
    u32 leader = 0, second = 0;
    for (const CampaignCountryState& c : countries) {
        if (c.eliminated || c.minor) continue;
        if (leader == 0 || c.glory > country(leader).glory) second = leader, leader = c.id;
        else if (second == 0 || c.glory > country(second).glory) second = c.id;
    }
    if (second == 0 || static_cast<i64>(country(leader).glory) * 100 < static_cast<i64>(std::max(1, country(second).glory)) * diplomacy.leader_lead) return 0;
    return leader;
}

// --- passage and common wars ---

bool Campaign::Impl::passage_active(u32 a, u32 b) const {
    return std::any_of(passages.begin(), passages.end(), [&](const CampaignPact& p) {
        return p.a == std::min(a, b) && p.b == std::max(a, b) && season < p.until_season;
    });
}

bool Campaign::Impl::may_enter(u32 cid, u32 province_id) const {
    const CampaignProvinceState& p = province(province_id);
    for (u32 other : {p.controller, p.owner}) {
        if (other == cid || at_war(cid, other) || allied(cid, other)) return true;
    }
    return passage_active(cid, p.controller);
}

// An army that a peace found on foreign soil may always go on until it is out.
bool Campaign::Impl::border_closed(u32 cid, u32 from, u32 to) const {
    return diplomacy.enabled && diplomacy.passage_seasons > 0 && !may_enter(cid, to) && may_enter(cid, from);
}

bool Campaign::Impl::fight_together(u32 a, u32 b) const {
    return allied(a, b) || (country(a).coalition != 0 && country(a).coalition == country(b).coalition);
}

std::vector<u32> Campaign::Impl::ally_foes(u32 actor, u32 ally) const {
    std::vector<u32> out;
    for (u32 e : enemies_of(actor)) {
        if (e != ally && !at_war(ally, e) && !truce_active(ally, e) && !allied(ally, e) && !pact_active(ally, e) && country(e).overlord != ally) out.push_back(e);
    }
    return out;
}

void Campaign::Impl::start_war(u32 a, u32 b) {
    CampaignWarState& w = ensure_war(a, b);
    w.active = true;
    w.started_season = season;
    w.ended_season = 0;
    w.truce_until = 0;
    w.score = 0;
    w.battle_balance = 0;
    w.demand_season = 0;
    if (!diplomacy.enabled) return;
    // Friendship on paper ends with the first blow.
    pacts.erase(std::remove_if(pacts.begin(), pacts.end(), [&](const CampaignPact& p) { return p.a == std::min(a, b) && p.b == std::max(a, b); }), pacts.end());
    guarantees.erase(std::remove_if(guarantees.begin(), guarantees.end(), [&](const CampaignGuarantee& g) {
        return (g.by == a && g.of == b) || (g.by == b && g.of == a);
    }), guarantees.end());
    passages.erase(std::remove_if(passages.begin(), passages.end(), [&](const CampaignPact& p) { return p.a == std::min(a, b) && p.b == std::max(a, b); }), passages.end());
}

// An overlord and its vassals fight the same enemies.
void Campaign::Impl::sync_vassal_wars() {
    if (!diplomacy.enabled) return;
    for (std::size_t i = 0; i < countries.size(); ++i) {
        const u32 v = countries[i].id, o = countries[i].overlord;
        if (o == 0 || countries[i].eliminated) continue;
        auto join = [&](u32 who, u32 friend_of, u32 enemy) {
            if (enemy == who || at_war(who, enemy) || truce_active(who, enemy) || allied(who, enemy)) return;
            start_war(who, enemy);
            add_log("call_to_arms:" + country(who).key + ":" + country(friend_of).key + ":" + country(enemy).key);
        };
        for (u32 e : enemies_of(o)) join(v, o, e);
        for (u32 e : enemies_of(v)) join(o, v, e);
    }
}

// --- vassals ---

void Campaign::Impl::make_vassal(u32 lord, u32 v) {
    CampaignCountryState& c = country(v);
    for (u32 own : vassals_of(v)) country(own).overlord = lord;
    c.overlord = lord;
    c.vassal_since = season;
    c.coalition = 0;
    alliances.erase(std::remove_if(alliances.begin(), alliances.end(), [&](const std::pair<u32, u32>& p) { return p.first == v || p.second == v; }), alliances.end());
    pacts.erase(std::remove_if(pacts.begin(), pacts.end(), [&](const CampaignPact& p) { return p.a == v || p.b == v; }), pacts.end());
    guarantees.erase(std::remove_if(guarantees.begin(), guarantees.end(), [&](const CampaignGuarantee& g) { return g.by == v || g.of == v; }), guarantees.end());
    if (at_war(lord, v)) end_war(lord, v);
    // Wars that are not the overlord's are over: nobody fights a vassal without its lord.
    for (u32 e : enemies_of(v)) {
        if (!at_war(lord, e)) end_war(v, e);
    }
    add_relation_effect(lord, v, diplomacy.vassal_relation_bonus, "vassal", season, season + 16);
    award_glory(lord, diplomacy.vassal_glory, "vassal", c.original_capital);
    add_log("vassal:" + country(lord).key + ":" + c.key);
    spread_fear(lord, v, diplomacy.threat_vassal);
}

// --- the season (P8) ---

void Campaign::Impl::run_diplomacy_season() {
    if (!diplomacy.enabled) return;
    const std::size_t n = countries.size();
    for (CampaignCountryState& c : countries) {
        if (c.eliminated) {
            c.overlord = c.coalition = 0;
            for (CampaignCountryState& o : countries) {
                if (o.overlord == c.id) o.overlord = 0;
                if (o.coalition == c.id) o.coalition = 0;
            }
        }
    }
    passages.erase(std::remove_if(passages.begin(), passages.end(), [&](const CampaignPact& p) {
        return season + 1 >= p.until_season || country(p.a).eliminated || country(p.b).eliminated;
    }), passages.end());
    std::vector<i64> strength;
    for (const CampaignCountryState& c : countries) strength.push_back(country_strength(c.id));
    // Far ahead in glory: the others see where it leads.
    const u32 leader = glory_leader();
    for (std::size_t of = 0; of < n; ++of) {
        const bool peace = enemies_of(static_cast<u32>(of + 1)).empty();
        for (std::size_t who = 0; who < n; ++who) {
            // A giant next door is frightening by itself.
            const u32 a = static_cast<u32>(who + 1), g = static_cast<u32>(of + 1);
            if (diplomacy.giant_pct > 0 && a != g && !countries[who].eliminated && !countries[of].eliminated && !allied(a, g) &&
                strength[of] * 100 >= strength[who] * diplomacy.giant_pct && borders(a, g)) {
                if (fear(a, g) < diplomacy.coalition_from + 10) change_fear(a, g, diplomacy.giant_step + (g == leader ? diplomacy.leader_step : 0));
                continue;
            }
            if (g == leader && a != g && !countries[who].eliminated && !countries[who].minor && !allied(a, g) && (!diplomacy.distant_calm || borders(a, g))) {
                if (fear(a, g) < diplomacy.coalition_from + 10) change_fear(a, g, diplomacy.leader_step);
                continue;
            }
            change_fear(static_cast<u32>(who + 1), static_cast<u32>(of + 1), -(peace ? diplomacy.threat_decay : diplomacy.threat_decay_war));
        }
    }
    pacts.erase(std::remove_if(pacts.begin(), pacts.end(), [&](const CampaignPact& p) {
        return season + 1 >= p.until_season || country(p.a).eliminated || country(p.b).eliminated;
    }), pacts.end());
    guarantees.erase(std::remove_if(guarantees.begin(), guarantees.end(), [&](const CampaignGuarantee& g) {
        return season + 1 >= g.until_season || country(g.by).eliminated || country(g.of).eliminated;
    }), guarantees.end());

    // Everybody stands against the one it fears most; of two equals, the stronger.
    auto most_feared = [&](u32 who) {
        u32 worst = 0;
        for (const CampaignCountryState& e : countries) {
            if (e.id == who || e.eliminated || allied(who, e.id) || pact_active(who, e.id)) continue;
            const std::int32_t more = worst == 0 ? 1 : fear(who, e.id) - fear(who, worst);
            if (more > 0 || (more == 0 && strength[e.id - 1] > strength[worst - 1])) worst = e.id;
        }
        return worst;
    };
    // Coalitions: the frightened leave when the fear is gone and gather when it is great.
    for (std::size_t t = 1; t <= n; ++t) {
        const u32 target = static_cast<u32>(t);
        const bool stood = std::any_of(countries.begin(), countries.end(), [&](const CampaignCountryState& c) { return c.coalition == target; });
        std::vector<u32> members, wishing;
        for (CampaignCountryState& c : countries) {
            if (c.coalition == target && (c.overlord != 0 || allied(c.id, target) || fear(c.id, target) < diplomacy.coalition_until)) c.coalition = 0;
            if (c.coalition == target) members.push_back(c.id);
            else if (!c.eliminated && c.coalition == 0 && c.overlord == 0 && style_of(c.id) && most_feared(c.id) == target &&
                     fear(c.id, target) >= diplomacy.coalition_from) wishing.push_back(c.id);
        }
        if (static_cast<std::int32_t>(members.size() + wishing.size()) >= diplomacy.coalition_min) {
            for (u32 id : wishing) {
                country(id).coalition = target;
                members.push_back(id);
            }
        }
        if (members.size() < 2) {
            for (u32 id : members) country(id).coalition = 0;
            members.clear();
        }
        if (!members.empty() && !stood) add_log("coalition:" + country(target).key + ":" + std::to_string(members.size()));
        if (members.empty() && stood) add_log("coalition_over:" + country(target).key);
    }
}

// --- orders ---

i64 Campaign::Impl::country_gift(u32 id) const {
    return std::max<i64>(diplomacy.gift_gold_milli, ledger.balance(country(id).gold_account) * diplomacy.gift_pct / 100 / 1000 * 1000);
}

// A ransom for peace: more from the rich, nothing from the penniless.
i64 Campaign::Impl::peace_gold(u32 loser) const {
    const i64 have = std::max<i64>(0, ledger.balance(country(loser).gold_account));
    const i64 gold = std::min(have, std::max<i64>(diplomacy.peace_gold_milli, have * diplomacy.peace_gold_pct / 100)) / 1000 * 1000;
    return gold >= 10000 ? gold : 0;
}

namespace {
struct DiplomacyOrder {
    const char* name;
    CampaignPendingOrder::Kind kind;
};
const DiplomacyOrder kOrders[] = {
    {"send_gift", CampaignPendingOrder::Kind::SendGift},           {"propose_pact", CampaignPendingOrder::Kind::ProposePact},
    {"guarantee", CampaignPendingOrder::Kind::Guarantee},          {"offer_vassal", CampaignPendingOrder::Kind::OfferVassal},
    {"release_vassal", CampaignPendingOrder::Kind::ReleaseVassal}, {"join_coalition", CampaignPendingOrder::Kind::JoinCoalition},
    {"leave_coalition", CampaignPendingOrder::Kind::LeaveCoalition}, {"propose_passage", CampaignPendingOrder::Kind::ProposePassage},
    {"call_ally", CampaignPendingOrder::Kind::CallAlly},
};
}  // namespace

bool Campaign::known_diplomacy_order(const std::string& kind) {
    return std::any_of(std::begin(kOrders), std::end(kOrders), [&](const DiplomacyOrder& o) { return kind == o.name; });
}

Status Campaign::diplomacy_order(const std::string& kind, u32 country_id) {
    for (const DiplomacyOrder& o : kOrders) {
        if (kind != o.name) continue;
        CampaignPendingOrder draft;
        draft.kind = o.kind;
        draft.enemy = country_id;
        return impl_->stage_pending_order(draft);
    }
    return derr(ErrorCode::InvalidArgument, "kind", "unknown_action", kind);
}

Status Campaign::Impl::exec_diplomacy(u32 actor, CampaignPendingOrder::Kind kind, u32 other) {
    using Kind = CampaignPendingOrder::Kind;
    if (!diplomacy.enabled) return derr(ErrorCode::InvalidArgument, "kind", "diplomacy_disabled");
    if (other == 0 || other > countries.size() || other == actor) return derr(ErrorCode::InvalidReference, "enemy", "unknown_country", std::to_string(other));
    CampaignCountryState& c = country(actor);
    CampaignCountryState& o = country(other);
    if (o.eliminated) return derr(ErrorCode::InvalidReference, "enemy", "eliminated_country", std::to_string(other));
    const bool leaves = kind == Kind::ReleaseVassal || kind == Kind::LeaveCoalition;
    if (!leaves && kind != Kind::JoinCoalition && at_war(actor, other)) return derr(ErrorCode::InvalidArgument, "enemy", "at_war", std::to_string(other));
    if (kind != Kind::SendGift && kind != Kind::ProposePassage && c.overlord != 0) return derr(ErrorCode::InvalidArgument, "kind", "vassal_bound");
    if ((kind == Kind::ProposePact || kind == Kind::Guarantee || kind == Kind::OfferVassal) && o.overlord != 0) {
        return derr(ErrorCode::InvalidArgument, "enemy", "is_vassal", country(o.overlord).key);
    }
    const std::int32_t rel = relation_value(actor, other);
    auto spend = [&](std::int32_t influence) {
        if (c.influence < influence) return derr(ErrorCode::InsufficientResource, "influence", "insufficient_influence", std::to_string(influence));
        c.influence -= influence;
        return Status::success();
    };
    switch (kind) {
        case Kind::SendGift: {
            for (const CampaignRelationEffect& e : relation_effects) {
                if (e.a == std::min(actor, other) && e.b == std::max(actor, other) && e.kind == "gift" && season < e.start_season + 4) {
                    return derr(ErrorCode::InvalidArgument, "enemy", "gift_cooldown", std::to_string(e.start_season + 4));
                }
            }
            const i64 gold = country_gift(actor);
            if (ledger.balance(c.gold_account) < gold) return derr(ErrorCode::InsufficientResource, "gold", "insufficient_gold", "gift");
            (void)ledger.post(strategy::Currency::Gold, c.gold_account, o.gold_account, gold, "gift", season);
            remove_relation_effects(actor, other, "gift");
            add_relation_effect(actor, other, diplomacy.gift_relation, "gift", season, season + 8);
            change_fear(other, actor, -diplomacy.gift_calm);
            add_log("gift:" + c.key + ":" + o.key + ":" + std::to_string(gold / 1000));
            return Status::success();
        }
        case Kind::ProposePact: {
            if (pact_active(actor, other)) return derr(ErrorCode::InvalidArgument, "enemy", "pact_exists", std::to_string(other));
            if (allied(actor, other)) return derr(ErrorCode::InvalidArgument, "enemy", "already_allied", std::to_string(other));
            const PolGift* his = gift_of(other);
            if (rel < diplomacy.pact_relation || o.coalition == actor || c.coalition == other || fear(other, actor) >= diplomacy.coalition_from ||
                (his && his->wars > 0 && other != player_country)) {  // a genius of war promises peace to nobody
                return derr(ErrorCode::InsufficientResource, "enemy", "pact_refused", std::to_string(diplomacy.pact_relation));
            }
            if (Status st = spend(diplomacy.pact_influence); !st.ok()) return st;
            pacts.push_back(CampaignPact{std::min(actor, other), std::max(actor, other), season + diplomacy.pact_seasons});
            std::sort(pacts.begin(), pacts.end(), [](const CampaignPact& x, const CampaignPact& y) { return x.a != y.a ? x.a < y.a : x.b < y.b; });
            add_log("pact:" + c.key + ":" + o.key);
            return Status::success();
        }
        case Kind::Guarantee: {
            if (allied(actor, other)) return derr(ErrorCode::InvalidArgument, "enemy", "already_allied", std::to_string(other));
            for (const CampaignGuarantee& g : guarantees) {
                if (g.by == actor && g.of == other) return derr(ErrorCode::InvalidArgument, "enemy", "guarantee_exists", std::to_string(other));
            }
            if (Status st = spend(diplomacy.guarantee_influence); !st.ok()) return st;
            guarantees.push_back(CampaignGuarantee{actor, other, season + diplomacy.guarantee_seasons});
            std::sort(guarantees.begin(), guarantees.end(), [](const CampaignGuarantee& x, const CampaignGuarantee& y) { return x.by != y.by ? x.by < y.by : x.of < y.of; });
            add_relation_effect(actor, other, 10, "guarantee", season, season + diplomacy.guarantee_seasons);
            add_log("guarantee:" + c.key + ":" + o.key);
            return Status::success();
        }
        case Kind::OfferVassal: {
            if (count_cities(other) > diplomacy.vassal_cities) return derr(ErrorCode::InvalidArgument, "enemy", "vassal_too_big", std::to_string(diplomacy.vassal_cities));
            // A free people bows only to a friend who is far stronger. The player's country is never signed away.
            const PolGift* gift = gift_of(actor);
            const std::int32_t easier = gift ? gift->vassal : 0, wanted = diplomacy.vassal_relation - easier;
            if (other == player_country || !style_of(other) || rel < wanted || o.coalition == actor || allied(actor, other) ||
                country_strength(actor) * 10000 < country_strength(other) * diplomacy.vassal_ratio * (100 - easier)) {
                return derr(ErrorCode::InsufficientResource, "enemy", "vassal_refused", std::to_string(wanted));
            }
            if (Status st = spend(diplomacy.vassal_influence); !st.ok()) return st;
            make_vassal(actor, other);
            return Status::success();
        }
        case Kind::ProposePassage: {
            if (diplomacy.passage_seasons == 0) return derr(ErrorCode::InvalidArgument, "kind", "unknown_action", "propose_passage");
            if (allied(actor, other)) return derr(ErrorCode::InvalidArgument, "enemy", "already_allied", std::to_string(other));
            if (passage_active(actor, other)) return derr(ErrorCode::InvalidArgument, "enemy", "passage_exists", std::to_string(other));
            if (rel < diplomacy.passage_relation || o.coalition == actor || c.coalition == other || fear(other, actor) >= diplomacy.coalition_from) {
                return derr(ErrorCode::InsufficientResource, "enemy", "passage_refused", std::to_string(diplomacy.passage_relation));
            }
            if (Status st = spend(diplomacy.passage_influence); !st.ok()) return st;
            passages.push_back(CampaignPact{std::min(actor, other), std::max(actor, other), season + diplomacy.passage_seasons});
            std::sort(passages.begin(), passages.end(), [](const CampaignPact& x, const CampaignPact& y) { return x.a != y.a ? x.a < y.a : x.b < y.b; });
            add_log("passage:" + c.key + ":" + o.key);
            return Status::success();
        }
        case Kind::CallAlly: {
            if (diplomacy.call_influence == 0) return derr(ErrorCode::InvalidArgument, "kind", "unknown_action", "call_ally");
            if (!allied(actor, other) || o.overlord != 0) return derr(ErrorCode::InvalidArgument, "enemy", "not_allied", std::to_string(other));
            for (const CampaignRelationEffect& e : relation_effects) {
                if (e.a == std::min(actor, other) && e.b == std::max(actor, other) && e.kind == "called" && season < e.until_season) {
                    return derr(ErrorCode::InvalidArgument, "enemy", "call_cooldown", std::to_string(e.until_season));
                }
            }
            const std::vector<u32> foes = ally_foes(actor, other);
            if (foes.empty()) return derr(ErrorCode::InvalidArgument, "enemy", "no_common_foe", std::to_string(other));
            // Nobody decides for the player; a tired or cool friend stays at home.
            if (other == player_country || !style_of(other) || rel < diplomacy.call_relation || o.war_exhaustion >= 4 || o.crisis) {
                return derr(ErrorCode::InsufficientResource, "enemy", "call_refused", std::to_string(diplomacy.call_relation));
            }
            if (Status st = spend(diplomacy.call_influence); !st.ok()) return st;
            for (u32 e : foes) {
                start_war(other, e);
                add_log("call_to_arms:" + o.key + ":" + c.key + ":" + country(e).key);
            }
            add_relation_effect(actor, other, -10, "called", season, season + 12);
            return Status::success();
        }
        case Kind::ReleaseVassal: {
            if (o.overlord != actor) return derr(ErrorCode::InvalidArgument, "enemy", "not_our_vassal", std::to_string(other));
            o.overlord = 0;
            remove_relation_effects(actor, other, "vassal");
            add_relation_effect(actor, other, 30, "released", season, season + 16);
            for (const CampaignCountryState& x : countries) change_fear(x.id, actor, -diplomacy.threat_vassal);
            add_log("vassal_released:" + c.key + ":" + o.key);
            return Status::success();
        }
        case Kind::JoinCoalition: {
            if (c.coalition == other) return derr(ErrorCode::InvalidArgument, "enemy", "in_coalition", std::to_string(other));
            if (allied(actor, other)) return derr(ErrorCode::InvalidArgument, "enemy", "already_allied", std::to_string(other));
            if (pact_active(actor, other)) return derr(ErrorCode::InvalidArgument, "enemy", "pact_active", std::to_string(other));
            const bool stands = std::any_of(countries.begin(), countries.end(), [&](const CampaignCountryState& x) { return x.coalition == other; });
            if (!stands) return derr(ErrorCode::InvalidArgument, "enemy", "no_coalition", std::to_string(other));
            if (fear(actor, other) < diplomacy.coalition_until) return derr(ErrorCode::InsufficientResource, "enemy", "no_fear", std::to_string(diplomacy.coalition_until));
            c.coalition = other;
            add_log("coalition_joined:" + c.key + ":" + o.key);
            return Status::success();
        }
        case Kind::LeaveCoalition: {
            if (c.coalition != other) return derr(ErrorCode::InvalidArgument, "enemy", "no_coalition", std::to_string(other));
            c.coalition = 0;
            add_log("coalition_left:" + c.key + ":" + o.key);
            return Status::success();
        }
        default:
            return derr(ErrorCode::InvalidArgument, "kind", "unknown_action");
    }
}

// What two countries have in common beyond their relations: a feared neighbour, an enemy in the field.
std::int32_t Campaign::Impl::common_cause(u32 a, u32 b) const {
    if (!diplomacy.enabled) return 0;
    std::int32_t fear_both = 0;
    bool enemy = false;
    for (const CampaignCountryState& x : countries) {
        if (x.id == a || x.id == b || x.eliminated) continue;
        fear_both = std::max(fear_both, std::min(fear(a, x.id), fear(b, x.id)));
        enemy = enemy || (at_war(a, x.id) && at_war(b, x.id));
    }
    return std::min(25, fear_both / 2) + (enemy ? 10 : 0);
}

// --- AI ---

// The coalition strikes when it is stronger than its target. Returns true when the war was declared.
bool Campaign::Impl::ai_coalition_war(u32 cid) {
    const u32 target = country(cid).coalition;
    if (!diplomacy.enabled || target == 0 || at_war(cid, target) || truce_active(cid, target) || season + 4 > seasons_total) return false;
    i64 ours = 0, theirs = country_strength(target);
    for (const CampaignCountryState& c : countries) {
        if (c.coalition != target || truce_active(c.id, target)) continue;
        ours += country_strength(c.id) * (enemies_of(c.id).empty() || at_war(c.id, target) ? 100 : 60) / 100;
    }
    for (u32 d : defenders_of(target, cid)) theirs += country_strength(d) / 2;
    if (ours * 100 < theirs * diplomacy.coalition_ratio) return false;
    return exec_declare_war(cid, target).ok();
}

// A vassal that hates its lord, or has outgrown it, rises.
void Campaign::Impl::run_ai_vassal(u32 cid) {
    const CampaignCountryState& c = country(cid);
    if (c.overlord == 0 || season < c.vassal_since + 8 || season + 4 > seasons_total) return;
    i64 lord = country_strength(c.overlord);
    if (enemies_of(c.overlord).size() >= 2) lord = lord * 6 / 10;
    const i64 own = country_strength(cid);
    const bool hates = relation_value(cid, c.overlord) < diplomacy.freedom_relation;
    if (hates ? own * 100 >= lord * 60 : own * 100 >= lord * 110) (void)exec_declare_war(cid, c.overlord);
}

void Campaign::Impl::run_ai_treaties(u32 cid, const CampaignAiStyle& style) {
    if (!diplomacy.enabled) return;
    using Kind = CampaignPendingOrder::Kind;
    CampaignCountryState& c = country(cid);
    const i64 reserve = style.gold_reserve * 1000LL;
    // The one we fear most.
    u32 feared = 0;
    for (const CampaignCountryState& e : countries) {
        if (!e.eliminated && fear(cid, e.id) >= 20 && (feared == 0 || fear(cid, e.id) > fear(cid, feared))) feared = e.id;
    }
    // Idle gold makes friends of those who matter: whoever fights our enemies, the one we fear, our
    // vassals. Only a very full treasury is generous to the rest.
    const i64 full = std::max<i64>(diplomacy.gift_from_milli, reserve + 2 * country_gift(cid));
    if (ledger.balance(c.gold_account) >= full) {
        const bool generous = ledger.balance(c.gold_account) >= 4 * diplomacy.gift_from_milli;
        u32 best = 0;
        i64 best_score = 0;
        for (const CampaignCountryState& e : countries) {
            if (e.id == cid || e.eliminated || at_war(cid, e.id) || (allied(cid, e.id) && e.overlord != cid)) continue;
            const i64 theirs = ledger.balance(e.gold_account);
            i64 score = (generous && 2 * theirs < ledger.balance(c.gold_account) ? 100 : 0) - theirs / 20000 - std::abs(relation_value(cid, e.id) - 20);
            if (e.id == feared) score += 60;
            for (u32 foe : enemies_of(e.id)) score += at_war(cid, foe) || foe == feared ? 100 : 0;
            if (e.overlord == cid) score += 60;
            if (score <= best_score) continue;
            bool lately = false;
            for (const CampaignRelationEffect& r : relation_effects) {
                lately = lately || (r.kind == "gift" && r.a == std::min(cid, e.id) && r.b == std::max(cid, e.id) && season < r.start_season + 8);
            }
            if (lately) continue;
            best = e.id;
            best_score = score;
        }
        if (best != 0) (void)exec_diplomacy(cid, Kind::SendGift, best);
    }
    if (c.overlord != 0) return;
    // Peaceful protection of a small friend.
    if (style.vassals && c.influence >= diplomacy.vassal_influence + 6) {
        for (const CampaignCountryState& e : countries) {
            if (e.id != cid && !e.eliminated && borders(cid, e.id) && exec_diplomacy(cid, Kind::OfferVassal, e.id).ok()) break;
        }
    }
    // Quiet borders. The player is asked by nobody: a pact with the player is the player's order.
    int have = 0;
    for (const CampaignPact& p : pacts) have += p.a == cid || p.b == cid ? 1 : 0;
    // Hands are free only when a war elsewhere or a feared neighbour makes a quiet border worth it.
    if (have < style.pacts && (feared != 0 || !enemies_of(cid).empty()) && c.influence >= diplomacy.pact_influence + 6) {
        for (const CampaignCountryState& e : countries) {
            if (e.id == cid || !style_of(e.id) || e.eliminated || !borders(cid, e.id)) continue;
            if (exec_diplomacy(cid, Kind::ProposePact, e.id).ok()) break;
        }
    }
    // A way to an enemy beyond the lands of others.
    if (diplomacy.passage_seasons > 0 && c.influence >= diplomacy.passage_influence + 3) {
        for (u32 foe : enemies_of(cid)) {
            if (borders(cid, foe)) continue;
            bool asked = false;
            for (const CampaignCountryState& e : countries) {
                if (e.id == cid || e.id == foe || e.eliminated || !style_of(e.id) || passage_active(cid, e.id) || !borders(cid, e.id) || !borders(e.id, foe)) continue;
                asked = exec_diplomacy(cid, Kind::ProposePassage, e.id).ok();
                if (asked) break;
            }
            if (asked) break;
        }
    }
    // Friends are called when the war is too great for one.
    if (diplomacy.call_influence > 0 && c.influence >= diplomacy.call_influence) {
        i64 against = 0;
        for (u32 foe : enemies_of(cid)) against += country_strength(foe);
        if (against * 10 > country_strength(cid) * 12) {
            for (u32 friend_of : allies_of(cid)) {
                if (exec_diplomacy(cid, Kind::CallAlly, friend_of).ok()) break;
            }
        }
    }
    // A shield for a weak neighbour of the one we fear.
    if (style.guarantees && feared != 0 && c.influence >= diplomacy.guarantee_influence + 6 && country_strength(cid) * 100 >= country_strength(feared) * 70) {
        u32 weak = 0;
        for (const CampaignCountryState& e : countries) {
            if (e.id == cid || e.id == feared || e.eliminated || e.overlord != 0 || at_war(e.id, feared) || relation_value(cid, e.id) < 0) continue;
            if (borders(e.id, feared) && (weak == 0 || country_strength(e.id) < country_strength(weak))) weak = e.id;
        }
        const bool has = std::any_of(guarantees.begin(), guarantees.end(), [&](const CampaignGuarantee& g) { return g.by == cid; });
        if (weak != 0 && !has) (void)exec_diplomacy(cid, Kind::Guarantee, weak);
    }
}

// Too many neighbours are afraid already: a careful ruler waits.
bool Campaign::Impl::feared_too_much(u32 cid) const {
    if (!diplomacy.enabled) return false;
    std::int32_t afraid = 0;
    for (const CampaignCountryState& c : countries) {
        if (!c.eliminated && fear(c.id, cid) >= diplomacy.coalition_from - 12) ++afraid;
    }
    return afraid + 1 >= diplomacy.coalition_min;
}

// The loser becomes a vassal instead of losing its cities one by one.
bool Campaign::Impl::can_subjugate(u32 winner, u32 loser) const {
    if (!diplomacy.enabled || loser == player_country || country(loser).overlord != 0 || country(winner).overlord != 0) return false;
    const std::int32_t cities = count_cities(loser);
    if (cities == 0 || cities > diplomacy.vassal_cities) return false;
    std::int32_t held = 0;
    for (const CampaignProvinceState& p : provinces) held += p.owner == loser && holds(winner, p) ? 1 : 0;
    return held == cities || peace_limit(loser, winner) >= diplomacy.vassal_cost;
}

// A vassal's part of a war ends with its lord's.
bool Campaign::Impl::lord_decides(u32 a, u32 b) const {
    if (!diplomacy.enabled) return false;
    const u32 la = country(a).overlord, lb = country(b).overlord;
    return (la != 0 && la != b && at_war(la, b)) || (lb != 0 && lb != a && at_war(a, lb)) || (la != 0 && lb != 0 && la != lb && at_war(la, lb));
}

}  // namespace sim::imperium
