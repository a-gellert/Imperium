// Campaign battles: deterministic deployment built from the participating campaign armies
// (battle_rules role: army -> BattleSpec/BattlePlan), and applying TacticsCore's BattleResult
// back to regiments, experience, retreat, war score and StrategyCore's encounter outcome.

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "campaign/campaign_internal.hpp"
#include "foundation/rng.hpp"
#include "strategy/world.hpp"

namespace sim::imperium {

using foundation::ErrorCode;
using foundation::Error;
using foundation::Result;
using foundation::Status;
using namespace sim::tactics;
using sim::math::Vec2;

namespace {

Error battle_err(const std::string& field, const std::string& key, const std::string& detail = {}) {
    return foundation::make_error(ErrorCode::ValidationFailed, field, key, detail);
}

std::vector<std::string> split(const std::string& text, char by) {
    std::vector<std::string> out(1);
    for (char c : text) {
        if (c == by) out.emplace_back();
        else out.back() += c;
    }
    return out;
}

bool read_uint(const std::string& text, std::int64_t most, std::int64_t& out) {
    if (text.empty() || text.size() > 12) return false;
    out = 0;
    for (char c : text) {
        if (c < '0' || c > '9') return false;
        out = out * 10 + (c - '0');
    }
    return out <= most;
}

bool read_points(const std::string& text, std::size_t most, std::vector<Vec2>& out) {
    if (text == "-") return true;
    for (const std::string& point : split(text, '/')) {
        const std::vector<std::string> xy = split(point, ',');
        std::int64_t x = 0, y = 0;
        if (xy.size() != 2 || !read_uint(xy[0], 1000000, x) || !read_uint(xy[1], 1000000, y)) return false;
        out.push_back(Vec2{x, y});
    }
    return out.size() <= most;
}

bool read_order(const std::string& word, OrderType& out) {
    for (OrderType t : {OrderType::Hold, OrderType::Advance, OrderType::Screen, OrderType::Reserve, OrderType::Move, OrderType::Withdraw,
                        OrderType::Skirmish, OrderType::Raid, OrderType::Charge, OrderType::Brace}) {
        if (word == to_string(t)) {
            out = t;
            return true;
        }
    }
    return false;
}

// The text of set_battle_plan. Headings, sides and the meaning of the tokens are left to build_battle.
bool parse_battle_plan(const std::string& text, std::vector<RegimentPlan>& out) {
    out.clear();
    if (text.empty()) return true;
    if (text.size() > 8000) return false;
    constexpr std::int64_t kFar = 1000000, kToken = 0xFFFFFFFFLL;
    for (const std::string& record : split(text, ';')) {
        const std::vector<std::string> f = split(record, ' ');
        if (f.size() != 9 && f.size() != 10) return false;  // the tenth word: where the front looks
        std::int64_t token = 0, x = 0, y = 0, ranks = 0, delay = 0, focus = 0, face = -1;
        if (!read_uint(f[0], kToken, token) || token == 0 || !read_uint(f[1], kFar, x) || !read_uint(f[2], kFar, y) ||
            !read_uint(f[3], 2, ranks) || !read_uint(f[5], 30, delay) || delay % 10 != 0 || !read_uint(f[7], kToken, focus) ||
            (f.size() == 10 && !read_uint(f[9], 359999, face))) {
            return false;
        }
        for (const RegimentPlan& other : out) if (other.token == static_cast<std::uint64_t>(token)) return false;
        RegimentPlan rp;
        rp.token = static_cast<std::uint64_t>(token);
        rp.pos = Vec2{x, y};
        rp.heading_mdeg = static_cast<std::int32_t>(face);
        rp.ranks = static_cast<Ranks>(ranks);
        rp.order.delay_ticks = static_cast<std::int32_t>(delay) * kTicksPerSecond;
        if (!read_points(f[8], 6, rp.order.waypoints)) return false;
        const std::string& when = f[6];
        if (!read_order(f[4], rp.order.type) || rp.order.type == OrderType::Withdraw || (rp.order.type == OrderType::Move && rp.order.waypoints.empty())) return false;
        rp.order.run = rp.order.type == OrderType::Move;
        if (rp.order.type == OrderType::Advance && !rp.order.waypoints.empty()) rp.order.type = OrderType::Flank;
        const OrderType type = rp.order.type;
        if (type == OrderType::Hold || type == OrderType::Brace) rp.order.face_mdeg = rp.heading_mdeg;
        if (type == OrderType::Advance || type == OrderType::Flank || type == OrderType::Raid || type == OrderType::Charge || type == OrderType::Skirmish) rp.order.focus_token = static_cast<std::uint64_t>(focus);
        else if (rp.order.type == OrderType::Screen) rp.order.screen_token = static_cast<std::uint64_t>(focus);
        else if (focus != 0) return false;
        if (type != OrderType::Flank && type != OrderType::Raid && type != OrderType::Move && !rp.order.waypoints.empty()) return false;
        if (rp.order.type == OrderType::Reserve) {
            ReserveSpec& r = rp.order.reserve;
            std::int64_t n = 0;
            if (when == "line") {
                r.has_line = true;
            } else if (when[0] == 't' && read_uint(when.substr(1), 90, n) && (n == 30 || n == 45 || n == 60 || n == 90)) {
                r.has_timer = true;
                r.timer_ticks = static_cast<std::int32_t>(n) * kTicksPerSecond;
            } else if (when.compare(0, 4, "ally") == 0 && read_uint(when.substr(4), kToken, n) && n > 0) {
                r.watch_token = static_cast<std::uint64_t>(n);
            } else if (when.compare(0, 4, "near") == 0 && read_uint(when.substr(4), 200, n) && n > 0) {
                r.near_mm = n * 1000;
            } else {
                return false;
            }
        } else if (when != "-") {
            return false;
        }
        out.push_back(std::move(rp));
    }
    return true;
}

}  // namespace

bool Campaign::parse_battle_orders(const std::string& text, std::vector<BattleCommand>& out) {
    out.clear();
    if (text.empty() || text.size() > 4000) return false;
    for (const std::string& record : split(text, ';')) {
        const std::vector<std::string> f = split(record, ' ');
        // the sixth word: where the front looks, or "-"; the seventh: "run"
        if (f.size() < 5 || f.size() > 7) return false;
        std::int64_t token = 0, focus = 0, ranks = -1, face = -1;
        BattleCommand c;
        if (!read_uint(f[0], 0xFFFFFFFFLL, token) || token == 0 || !read_order(f[1], c.order.type) || c.order.type == OrderType::Reserve ||
            !read_uint(f[2], 0xFFFFFFFFLL, focus) || (f[3] != "-" && !read_uint(f[3], 2, ranks)) || !read_points(f[4], 8, c.order.waypoints) ||
            (f.size() > 5 && f[5] != "-" && !read_uint(f[5], 359999, face)) || (f.size() > 6 && f[6] != "run")) {
            return false;
        }
        c.order.face_mdeg = static_cast<std::int32_t>(face);
        c.order.run = f.size() > 6;
        for (const BattleCommand& other : out) if (other.token == static_cast<std::uint64_t>(token)) return false;
        c.token = static_cast<std::uint64_t>(token);
        c.ranks = f[3] == "-" ? -1 : static_cast<std::int32_t>(ranks);
        (c.order.type == OrderType::Screen ? c.order.screen_token : c.order.focus_token) = static_cast<std::uint64_t>(focus);
        out.push_back(std::move(c));
    }
    return true;
}

namespace {

// How a general draws up an army: foot in the middle, horse on the wings, marksmen behind and the rest
// of the foot in reserve; the array decides who goes first and how deep they stand.
enum class Array : std::uint8_t { Line = 0, Oblique = 1, Crescent = 2, Wedge = 3, Wall = 4 };
constexpr const char* kArrayNames[] = {"line", "oblique", "crescent", "wedge", "wall"};

struct Drawn {
    RegimentPlan* plan = nullptr;
    const CampaignUnitType* unit = nullptr;
    std::int32_t men = 0;
};

void draw_up(std::vector<Drawn> all, Side side, Array array, bool attacks, bool mirrored) {
    constexpr std::int64_t kFieldW = 360000, kFieldH = 240000, kMid = kFieldW / 2, kStep = 46000;
    constexpr std::int64_t kSkirmish = 55000, kFront = 43000, kSecond = 27000, kThird = 11000;
    auto place = [&](Drawn& d, std::int64_t x, std::int64_t y) {
        d.plan->pos = Vec2{x, side == Side::A ? y : kFieldH - y};
        d.plan->ranks = Ranks::Normal;
        d.plan->order = OrderSpec{};
        d.plan->order.type = attacks ? OrderType::Advance : OrderType::Hold;
    };
    std::vector<Drawn> foot, horse, light, back;
    for (Drawn& d : all) {
        const std::uint32_t t = d.unit->traits;
        if (t & kTraitCavalry) horse.push_back(d);
        else if (t & kTraitSkirmisher) light.push_back(d);
        else if (t & (kTraitRanged | kTraitGuard)) back.push_back(d);
        else foot.push_back(d);
    }
    auto strength = [](const Drawn& d) { return static_cast<std::int64_t>(d.men) * (d.unit->attack_milli + d.unit->defense_milli + d.unit->armour_milli); };
    auto stronger = [&](const Drawn& a, const Drawn& b) {
        const std::int64_t x = strength(a), y = strength(b);
        return x != y ? x > y : a.plan->token < b.plan->token;
    };
    std::sort(foot.begin(), foot.end(), stronger);
    std::sort(horse.begin(), horse.end(), stronger);
    // Nobody but marksmen and horse: they make the line themselves.
    if (foot.empty()) {
        foot.swap(back);
        if (foot.empty()) foot.swap(light);
        if (foot.empty()) foot.swap(horse);
    }
    const std::size_t widest = horse.empty() ? 6 : 5;
    const std::size_t line = std::min(widest, foot.size() > 4 ? std::max<std::size_t>(3, foot.size() * 2 / 3) : foot.size());
    // Places of the line from the middle outwards; the oblique order fills it from the strong wing.
    std::vector<std::int64_t> xs(line);
    for (std::size_t i = 0; i < line; ++i) xs[i] = kMid + (static_cast<std::int64_t>(i) * 2 - static_cast<std::int64_t>(line) + 1) * kStep / 2;
    std::vector<std::size_t> order(line);
    for (std::size_t i = 0; i < line; ++i) order[i] = i;
    if (array == Array::Oblique) {
        if (!mirrored) std::reverse(order.begin(), order.end());
    } else {
        std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return std::llabs(xs[a] - kMid) < std::llabs(xs[b] - kMid); });
        if (array == Array::Crescent) std::reverse(order.begin(), order.end());
    }
    for (std::size_t i = 0; i < line; ++i) {
        Drawn& d = foot[i];
        place(d, xs[order[i]], kFront);
        const std::int32_t rank = static_cast<std::int32_t>(i);
        if (attacks && array == Array::Oblique) d.plan->order.delay_ticks = std::min(3, rank) * 200;
        if (attacks && array == Array::Crescent && i >= 2) d.plan->order.delay_ticks = 400;
        if (attacks && array == Array::Wedge) d.plan->order.delay_ticks = std::min(2, (rank + 1) / 2) * 200;
        if ((array == Array::Oblique && i < 2) || (array == Array::Wedge && i < 1)) d.plan->ranks = Ranks::Deep;
        if (array == Array::Wall && (d.unit->traits & kTraitPike) == 0 && line < widest) d.plan->ranks = Ranks::Wide;
    }
    if (array == Array::Wall) {  // the wide line needs more room
        for (std::size_t i = 0; i < line; ++i) {
            const std::int64_t gap = line < widest ? 60000 : kStep;
            foot[i].plan->pos.x = kMid + (static_cast<std::int64_t>(order[i]) * 2 - static_cast<std::int64_t>(line) + 1) * gap / 2;
        }
    }
    // The second line: every regiment watches the one in front of it.
    std::vector<std::int64_t> seconds;
    auto free_second = [&](std::int64_t want) {
        std::int64_t best = -1;
        for (std::int64_t x = kMid - 3 * kStep; x <= kMid + 3 * kStep; x += kStep / 2) {
            bool free = true;
            for (std::int64_t taken : seconds) free = free && std::llabs(taken - x) >= kStep;
            if (free && (best < 0 || std::llabs(x - want) < std::llabs(best - want))) best = x;
        }
        if (best >= 0) seconds.push_back(best);
        return best;
    };
    std::vector<Drawn> rest;
    auto second_line = [&](Drawn& d, const Drawn& ahead) {
        const std::int64_t x = free_second(ahead.plan->pos.x);
        if (x < 0) {
            rest.push_back(d);
            return;
        }
        place(d, x, kSecond);
        d.plan->order.type = OrderType::Reserve;
        d.plan->order.reserve.watch_token = ahead.plan->token;
        d.plan->order.reserve.near_mm = 30000;
        if (attacks) d.plan->order.reserve.has_timer = true, d.plan->order.reserve.timer_ticks = 1800;  // it does not stand idle for ever
    };
    for (std::size_t i = line; i < foot.size(); ++i) second_line(foot[i], foot[(i - line) % line]);
    for (Drawn& d : back) {
        if (d.unit->traits & kTraitGuard) {
            second_line(d, foot[0]);
            continue;
        }
        const std::int64_t x = free_second(kMid);
        if (x < 0) rest.push_back(d);
        else place(d, x, kSecond);
        if (x >= 0 && (d.unit->traits & kTraitArtillery)) d.plan->order.type = OrderType::Hold;
        else if (x >= 0 && attacks) d.plan->order.type = OrderType::Skirmish;
    }
    // Skirmishers in front of the line, in its gaps.
    for (std::size_t i = 0; i < light.size(); ++i) {
        if (i >= 6) {
            rest.push_back(light[i]);
            continue;
        }
        place(light[i], kMid + (static_cast<std::int64_t>(i) * 2 - static_cast<std::int64_t>(std::min<std::size_t>(6, light.size())) + 1) * 50000 / 2, kSkirmish);
    }
    // Horse on the wings, on the strong one only in the oblique order; two to a wing, the others behind.
    for (std::size_t i = 0; i < horse.size(); ++i) {
        const bool left = array == Array::Oblique ? (i % 4 < 2) == mirrored : i % 2 == 0;
        const std::int64_t y = (array == Array::Oblique ? i % 2 : (i / 2) % 2) == 0 ? kFront : kThird;
        if (i >= 4) {
            rest.push_back(horse[i]);
            continue;
        }
        place(horse[i], left ? 22000 : kFieldW - 22000, y);
        OrderSpec& o = horse[i].plan->order;
        if (attacks && (horse[i].unit->traits & kTraitSkirmisher) == 0) {
            const std::int64_t wing = left ? 24000 : kFieldW - 24000;
            o.type = OrderType::Raid;
            o.waypoints = {Vec2{wing, side == Side::A ? 140000 : 100000}, Vec2{wing + (left ? 50000 : -50000), side == Side::A ? 222000 : 18000}};
            if (array != Array::Oblique) o.delay_ticks = 200;
        } else if (!attacks) {
            o.type = OrderType::Reserve;
            o.reserve.near_mm = 70000;
        }
    }
    for (std::size_t i = 0; i < rest.size(); ++i) place(rest[i], kMid + (static_cast<std::int64_t>(i) * 2 - static_cast<std::int64_t>(rest.size()) + 1) * kStep / 2, kThird);
}

}  // namespace

bool Campaign::battle_involves_player() const {
    const Impl& s = *impl_;
    if (s.pending_encounters.empty()) return false;
    const strategy::EncounterRequest& req = s.pending_encounters.front();
    auto involves = [&](std::uint64_t lead, const std::vector<std::uint64_t>& allies) {
        const CampaignArmyState* a = s.army(static_cast<std::uint32_t>(lead));
        if (a && a->country == s.player_country) return true;
        for (std::uint64_t x : allies) {
            const CampaignArmyState* b = s.army(static_cast<std::uint32_t>(x));
            if (b && b->country == s.player_country) return true;
        }
        return false;
    };
    if (s.is_assault(req) && req.defender_country + 1 == s.player_country) return true;
    return involves(req.attacker_lead, req.attacker_allies) || involves(req.defender_lead, req.defender_allies);
}

void Campaign::Impl::prune_pending_encounters() {
    while (!pending_encounters.empty()) {
        const strategy::EncounterRequest req = pending_encounters.front();
        auto has_side = [&](std::uint64_t lead, const std::vector<std::uint64_t>& allies) {
            const CampaignArmyState* a = army(static_cast<std::uint32_t>(lead));
            if (a && army_alive_check(*a)) return true;
            for (std::uint64_t x : allies) {
                const CampaignArmyState* b = army(static_cast<std::uint32_t>(x));
                if (b && army_alive_check(*b)) return true;
            }
            return false;
        };
        if (has_side(req.attacker_lead, req.attacker_allies) && (is_assault(req) || has_side(req.defender_lead, req.defender_allies))) break;
        add_log("encounter_skipped:" + std::to_string(req.encounter_id));
        pending_encounters.erase(pending_encounters.begin());
    }
}

Result<CampaignBattle> Campaign::build_battle() const {
    const Impl& s = *impl_;
    if (s.pending_encounters.empty()) {
        return foundation::make_error(ErrorCode::WrongPhase, "phase", "no_pending_battle", "campaign has no encounter");
    }
    const strategy::EncounterRequest& req = s.pending_encounters.front();

    struct Slot {
        const CampaignRegimentState* reg = nullptr;
        const CampaignArmyState* army = nullptr;
        Side side = Side::A;
        int group = 0;
    };
    std::vector<Slot> a_slots, b_slots;
    auto collect_side = [&](std::uint64_t lead, const std::vector<std::uint64_t>& allies, Side side,
                            std::vector<Slot>& out) {
        std::vector<std::uint32_t> ids;
        ids.push_back(static_cast<std::uint32_t>(lead));
        for (std::uint64_t x : allies) ids.push_back(static_cast<std::uint32_t>(x));
        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        for (std::uint32_t id : ids) {
            const CampaignArmyState* a = s.army(id);
            if (!a || !s.army_alive_check(*a)) continue;
            for (const CampaignRegimentState& r : s.regiments) {
                if (r.army != a->id || r.men <= 0) continue;
                const CampaignUnitType* u = s.unit(r.unit_key);
                if (!u) continue;
                int group = 0;
                if ((u->traits & kTraitRanged) != 0) group = 1;
                else if ((u->traits & kTraitCavalry) != 0) group = 2;
                out.push_back(Slot{&r, a, side, group});
            }
        }
    };
    collect_side(req.attacker_lead, req.attacker_allies, Side::A, a_slots);
    collect_side(req.defender_lead, req.defender_allies, Side::B, b_slots);
    // A storm: the citizens stand for the army that is not there.
    std::vector<CampaignRegimentState> citizens;
    CampaignArmyState garrison;
    if (s.is_assault(req)) {
        garrison.country = req.defender_country + 1;
        garrison.province = req.area + 1;
        citizens = s.garrison_of(s.province(req.area + 1));
        for (const CampaignRegimentState& r : citizens) {
            const CampaignUnitType* u = s.unit(r.unit_key);
            b_slots.push_back(Slot{&r, &garrison, Side::B, (u->traits & kTraitRanged) != 0 ? 1 : 0});
        }
    }
    if (a_slots.empty() || b_slots.empty()) {
        auto info = [&](std::uint32_t id) {
            const CampaignArmyState* a = s.army(id);
            if (!a) return std::to_string(id) + ":missing";
            int men = 0;
            for (const CampaignRegimentState& r : s.regiments) if (r.army == id) men += r.men;
            return std::to_string(id) + ":" + a->key + ":c" + std::to_string(a->country) + ":alive" +
                   std::to_string(a->alive ? 1 : 0) + ":men" + std::to_string(men);
        };
        return battle_err("/encounter", "empty_battle_side",
                          "enc " + std::to_string(req.encounter_id) + " A=" + info(static_cast<std::uint32_t>(req.attacker_lead)) +
                              " B=" + info(static_cast<std::uint32_t>(req.defender_lead)) + " area=" + std::to_string(req.area + 1));
    }
    // max_deployed_per_side: up to 12 regiments per side take the field; the surplus waits
    // off-field (no battle losses) and travels with its army (GDD §09).
    auto trim_side = [](std::vector<Slot>& slots) {
        if (slots.size() <= static_cast<std::size_t>(kMaxRegimentsPerSide)) return;
        std::sort(slots.begin(), slots.end(), [](const Slot& x, const Slot& y) { return x.reg->id < y.reg->id; });
        slots.resize(static_cast<std::size_t>(kMaxRegimentsPerSide));
    };
    trim_side(a_slots);
    trim_side(b_slots);
    auto by_slot = [](const Slot& x, const Slot& y) {
        if (x.group != y.group) return x.group < y.group;
        return x.reg->id < y.reg->id;
    };
    std::sort(a_slots.begin(), a_slots.end(), by_slot);
    std::sort(b_slots.begin(), b_slots.end(), by_slot);

    CampaignBattle out;
    out.spec.field = FieldSpec{};  // 360 x 240 m, deployment depth 60 m
    out.spec.max_ticks = kMaxTicks;
    out.spec.defender_side = 1;  // side B defends
    const bool generals = s.politics.leaders.enabled && !s.old_battle_rules;
    out.spec.extended = generals;
    out.spec.rules_version = kTacticsRulesVersion;
    out.spec.seed = foundation::Rng::derive(s.seed, foundation::RngTask::Battle, s.season,
                                            static_cast<std::uint32_t>(req.encounter_id))
                        .next_u64();

    constexpr std::int32_t kNoMorale = -1000000;
    std::vector<std::int32_t> realm_morale(s.countries.size() + 1, kNoMorale);  // by country, computed once
    std::map<std::uint32_t, WarEffects> war;  // what the commanders give, by army
    const bool rough = s.province(req.area + 1).terrain != "plains";
    const std::int64_t xs[6] = {60000, 110000, 160000, 210000, 260000, 310000};
    // What the two armies are made of: a general with wits picks his tactic by it.
    struct Make { std::int64_t men = 0, horse = 0, shot = 0; };
    auto make_of = [&](const std::vector<Slot>& slots) {
        Make m;
        for (const Slot& sl : slots) {
            const CampaignUnitType* u = s.unit(sl.reg->unit_key);
            m.men += sl.reg->men;
            if ((u->traits & kTraitCavalry) != 0) m.horse += sl.reg->men;
            else if ((u->traits & kTraitSkirmisher) != 0) m.shot += sl.reg->men;
        }
        return m;
    };
    const Make make_a = make_of(a_slots), make_b = make_of(b_slots);
    auto fill_side = [&](const std::vector<Slot>& slots, Side side, BattlePlan& plan) {
        plan.side = side;
        int front_used = 0, back_used = 0;
        for (const Slot& sl : slots) {
            const CampaignUnitType* u = s.unit(sl.reg->unit_key);
            const CampaignCountryState& c = s.country(sl.army->country);
            bool front = false;
            int x_index = 0;
            if (sl.group == 0) {  // melee: front row first, overflow to the back
                if (front_used < 6) {
                    front = true;
                    x_index = front_used++;
                } else {
                    x_index = back_used++;
                }
            } else {  // ranged and cavalry: back row first, overflow to the front
                if (back_used < 6) {
                    x_index = back_used++;
                } else {
                    front = true;
                    x_index = front_used++;
                }
            }
            if (x_index >= 6 || (side == Side::A && front_used > 6) || back_used > 6) continue;
            RegimentSpec rs;
            rs.token = sl.reg->id;
            rs.side = side;
            rs.men = sl.reg->men;
            rs.attack_milli = u->attack_milli;
            rs.defense_milli = u->defense_milli;
            rs.speed_mm_per_tick = u->speed_mm_per_tick;
            rs.traits = u->traits;
            rs.volley = u->volley;
            rs.armour_milli = u->armour_milli;
            rs.pierce_milli = u->pierce_milli;
            rs.charge_pct = u->charge_pct;
            rs.mass = u->mass;
            rs.discipline = u->discipline;
            rs.stamina = u->stamina;
            rs.agility = u->agility;
            if (s.politics.leaders.enabled) {
                if (war.count(sl.army->id) == 0) war[sl.army->id] = s.army_war(*sl.army);
                const WarEffects& w = war[sl.army->id];
                const auto gives = [&](WarEffect e) { return static_cast<std::int64_t>(w[static_cast<int>(e)]); };
                const std::int64_t ground = rough ? u->rough_pct + gives(WarEffect::Rough) : 0;
                const std::int64_t arm = gives(sl.group == 1 ? WarEffect::Missiles : (u->traits & kTraitCavalry) != 0 ? WarEffect::Cavalry : WarEffect::Infantry);
                rs.attack_milli = rs.attack_milli * (100 + arm + ground) / 100;
                rs.volley.power_milli = rs.volley.power_milli * (100 + (sl.group == 1 ? arm : 0)) / 100;
                rs.defense_milli = rs.defense_milli * (100 + gives(WarEffect::Defence) + ground) / 100;
                if (rs.charge_pct > 0) rs.charge_pct = static_cast<std::int32_t>(std::max<std::int64_t>(0, rs.charge_pct + gives(WarEffect::Charge)));
                rs.speed_mm_per_tick = static_cast<std::int32_t>(rs.speed_mm_per_tick * (100 + gives(WarEffect::Speed)) / 100);
                rs.discipline = static_cast<std::int32_t>(std::max<std::int64_t>(0, std::min<std::int64_t>(100, rs.discipline + sl.reg->experience / 10 + gives(WarEffect::Discipline))));
                rs.stamina = static_cast<std::int32_t>(std::max<std::int64_t>(50, rs.stamina + gives(WarEffect::Stamina)));
            }
            // School features become tactical traits for the matching roles.
            if (c.sword_reserve_morale && u->tactics_role == "swordsmen") rs.traits |= kTraitRomanReserveMorale;
            if (c.hill_infantry_speed && (u->tactics_role == "spearmen" || u->tactics_role == "swordsmen")) {
                rs.traits |= kTraitSamniteHillSpeed;
            }
            // Start morale: base + experience (every 25 points give +2 morale), then campaign
            // modifiers (hunger status at P0 and crisis each -15); TacticsCore clamps 25..100 once.
            std::int64_t morale = u->start_morale_milli + static_cast<std::int64_t>(sl.reg->experience / 25) * 2000;
            if (!sl.army->supplied) morale -= 15000;
            if (c.crisis) morale -= 15000;
            if (s.realm.enabled) {
                if (realm_morale[c.id] == kNoMorale) realm_morale[c.id] = s.country_effects(c.id)[static_cast<int>(RealmEffect::Morale)];
                const CampaignPerson* leader = s.commander(sl.army->id, c.id);
                morale += static_cast<std::int64_t>(realm_morale[c.id] + (leader ? s.person_war(*leader)[static_cast<int>(WarEffect::Morale)] : 0)) * 1000;
            }
            rs.start_morale_milli = morale;
            out.spec.regiments.push_back(rs);

            RegimentPlan rp;
            rp.token = sl.reg->id;
            rp.pos = Vec2{xs[x_index], front ? (side == Side::A ? 54000 : 186000) : (side == Side::A ? 24000 : 216000)};
            rp.heading_mdeg = side == Side::A ? 90000 : 270000;
            rp.formation = (u->traits & kTraitPike) != 0 ? Formation::Phalanx : Formation::Line;
            const bool forward = sl.group == 0 || (u->traits & kTraitSkirmisher) != 0;  // skirmishers go with the line
            if (side == Side::A && forward) {
                rp.order.type = OrderType::Advance;  // chases the nearest enemy; ranged and cavalry hold
            } else {
                rp.order.type = OrderType::Hold;
            }
            if (generals && (u->traits & kTraitCavalry) != 0 && !forward) {  // horse does not stand idle
                rp.order.type = side == Side::A ? OrderType::Raid : OrderType::Reserve;
                if (side == Side::A) rp.order.delay_ticks = 400;
                else rp.order.reserve.near_mm = 70000;
            }
            // The player's tactic and the AI's battle style replace the default orders of their own
            // regiments only.
            const CampaignAiStyle* style = s.style_of(sl.army->country);
            std::uint8_t tactic = sl.army->country == s.player_country && !style ? s.battle_stance : style ? style->battle : 0;
            if (style && style->wits) {
                const Make& own = side == Side::A ? make_a : make_b;
                const Make& foe = side == Side::A ? make_b : make_a;
                if (own.horse * 6 >= own.men && own.horse * 4 >= foe.horse * 5) tactic = 3;         // the wings are ours
                else if (own.men * 4 >= foe.men * 5) tactic = 1;                                    // weight of numbers
                else if (side == Side::B && own.shot >= foe.shot) tactic = 2;                       // let them come under the missiles
            }
            if (tactic != 0 && tactic != 4) {
                const bool cavalry = (u->traits & kTraitCavalry) != 0;
                if (tactic == 1) {  // attack: the whole line advances
                    rp.order.type = OrderType::Advance;
                } else if (tactic == 2) {  // hold: everyone stands and receives the attack
                    rp.order.type = OrderType::Hold;
                } else if (tactic == 3) {  // flank: infantry advances, cavalry rides around a wing
                    if (cavalry) {
                        const std::int64_t wing_x = xs[x_index] < 185000 ? 15000 : 345000;
                        const std::int64_t enemy_y = side == Side::A ? 200000 : 40000;
                        rp.order.type = generals && (u->traits & kTraitSkirmisher) == 0 ? OrderType::Raid : OrderType::Flank;
                        rp.order.waypoints = {Vec2{wing_x, rp.pos.y}, Vec2{wing_x, enemy_y}};
                    } else if (forward) {
                        rp.order.type = OrderType::Advance;
                    } else {
                        rp.order.type = OrderType::Hold;
                    }
                }
            }
            plan.regiments.push_back(rp);
        }
    };
    fill_side(a_slots, Side::A, out.plan_a);
    fill_side(b_slots, Side::B, out.plan_b);
    if (out.plan_a.regiments.size() != a_slots.size() || out.plan_b.regiments.size() != b_slots.size()) {
        return battle_err("/encounter", "deployment_overflow", std::to_string(req.encounter_id));
    }
    if (!battle_involves_player()) {
        if (s.is_assault(req)) s.set_the_walls(req, out);
        return out;
    }

    for (int side = 0; side < 2; ++side) {
        for (const Slot& sl : side == 0 ? a_slots : b_slots) {
            if (sl.army->country != s.player_country) continue;
            out.player_side = side;
            out.player_regiments.push_back(sl.reg->id);
        }
    }
    if (generals && out.player_side >= 0) {
        // The player commands his army himself unless he has left it to his general.
        out.spec.led_sides = s.battle_stance == 4 && s.battle_plan.empty() ? 3u : 1u << (1 - out.player_side);
        for (int side = 0; side < 2; ++side) {
            const CampaignArmyState& a = *(side == 0 ? a_slots : b_slots).front().army;
            const CampaignPerson* leader = s.commander(a.id, a.country);
            out.spec.cheers[side] = leader && s.skill(*leader, kCommand) >= 4 ? 2 : 1;
        }
    }
    // Against the player the generals draw up the enemy's army; in balance runs both sides fight as usual.
    auto by_general = [&](int side, Array array, bool attacks, std::uint64_t dice) {
        std::vector<Drawn> all;
        const std::vector<Slot>& slots = side == 0 ? a_slots : b_slots;
        BattlePlan& plan = side == 0 ? out.plan_a : out.plan_b;
        for (std::size_t i = 0; i < slots.size(); ++i) all.push_back(Drawn{&plan.regiments[i], s.unit(slots[i].reg->unit_key), slots[i].reg->men});
        draw_up(std::move(all), side == 0 ? Side::A : Side::B, array, attacks, dice % 2 == 1);
    };
    if (s.is_assault(req)) {
        s.set_the_walls(req, out);
        if (out.player_side < 0) out.spec.led_sides = 3;
    } else if (generals && out.player_side >= 0 && !s.style_of(s.player_country)) {
        const int enemy = 1 - out.player_side;
        const std::uint64_t dice = out.spec.seed / 16;
        const CampaignAiStyle* style = s.style_of((enemy == 0 ? a_slots : b_slots).front().army->country);
        const std::uint8_t taste = style ? style->battle : 0;
        Array array = static_cast<Array>(dice / 2 % 4);
        bool attacks = enemy == 0;
        if (enemy == 1) {  // the defender may wait: time is on his side
            attacks = taste == 1;
            if (!attacks) array = taste == 2 || dice / 2 % 2 == 0 ? Array::Wall : Array::Line;
        } else if (taste == 3 && dice / 8 % 2 == 0) {
            array = Array::Crescent;
        }
        by_general(enemy, array, attacks, dice);
        out.enemy_array = kArrayNames[static_cast<int>(array)];
        if (s.battle_stance == 4) {
            const bool forward = out.player_side == 0;
            by_general(out.player_side, forward ? static_cast<Array>(dice / 32 % 4) : Array::Line, forward, dice / 128);
        }
    }

    // The player's own orders.
    std::vector<RegimentPlan> orders;
    if (!parse_battle_plan(s.battle_plan, orders)) return battle_err("/plan", "invalid_battle_plan", "");
    if (!orders.empty() && out.player_side < 0) return battle_err("/plan", "not_your_regiment", "");
    BattlePlan& mine = out.player_side == 1 ? out.plan_b : out.plan_a;
    const std::vector<std::uint64_t>& own = out.player_regiments;
    for (RegimentPlan& o : orders) {
        const std::string ptr = "/plan/" + std::to_string(o.token);
        if (std::find(own.begin(), own.end(), o.token) == own.end()) return battle_err(ptr, "not_your_regiment", "");
        if (o.order.focus_token != 0) {
            const bool foe = std::any_of(out.spec.regiments.begin(), out.spec.regiments.end(), [&](const RegimentSpec& r) {
                return r.token == o.order.focus_token && static_cast<int>(r.side) != out.player_side;
            });
            if (!foe) return battle_err(ptr, "invalid_battle_target", std::to_string(o.order.focus_token));
        }
        for (RegimentPlan& rp : mine.regiments) {
            if (rp.token != o.token) continue;
            if (o.heading_mdeg < 0) o.heading_mdeg = rp.heading_mdeg;
            o.formation = rp.formation;
            o.order.reserve.sector_heading_mdeg = rp.heading_mdeg;
            if (o.order.reserve.has_line) {
                const std::int64_t y = out.player_side == 0 ? out.spec.field.deployment_depth_mm : out.spec.field.height_mm - out.spec.field.deployment_depth_mm;
                o.order.reserve.line_a = Vec2{0, y};
                o.order.reserve.line_b = Vec2{out.spec.field.width_mm, y};
            }
            rp = o;
        }
    }
    return out;
}

bool Campaign::Impl::retreat_army(CampaignArmyState& a, std::uint32_t battle_province) {
    const std::uint32_t cid = a.country;
    const int n = static_cast<int>(provinces.size());
    std::vector<int> dist(n + 1, -1);
    std::vector<std::uint32_t> queue{battle_province};
    dist[battle_province] = 0;
    for (std::size_t qi = 0; qi < queue.size(); ++qi) {
        const std::uint32_t cur = queue[qi];
        for (std::uint32_t nb : provinces[cur - 1].neighbors) {
            if (dist[nb] != -1) continue;
            dist[nb] = dist[cur] + 1;
            queue.push_back(nb);
        }
    }
    int best_dist = std::numeric_limits<int>::max();
    std::uint32_t target = 0;
    for (std::uint32_t id = 1; id <= provinces.size(); ++id) {
        if (id == battle_province || dist[id] < 0) continue;
        const CampaignProvinceState& p = provinces[id - 1];
        if (p.owner != cid && p.controller != cid && !allied(cid, p.owner) && !allied(cid, p.controller)) continue;
        if (dist[id] < best_dist || (dist[id] == best_dist && (target == 0 || id < target))) {
            best_dist = dist[id];
            target = id;
        }
    }
    a.retreated_this_season = true;
    if (target != 0) {
        a.province = target;
        add_log("retreat:" + std::to_string(a.id) + ":" + province(target).key);
        return true;
    }
    // No retreat route: the army surrenders; its men are lost (counted as war losses).
    a.alive = false;
    CampaignCountryState& c = country(cid);
    for (CampaignRegimentState& r : regiments) {
        if (r.army != a.id || r.men <= 0) continue;
        c.pending_military_deaths += r.men;
        r.men = 0;
    }
    add_log("surrender:" + std::to_string(a.id));
    return false;
}

bool Campaign::known_battle_stance(const std::string& stance) {
    return stance == "standard" || stance == "attack" || stance == "hold" || stance == "flank" || stance == "generals";
}

const std::string& Campaign::battle_plan() const { return impl_->battle_plan; }

Status Campaign::set_battle_plan(const std::string& plan) {
    Impl& s = *impl_;
    if (s.pending_encounters.empty() || !battle_involves_player()) {
        return Status::err(foundation::make_error(ErrorCode::WrongPhase, "phase", "no_pending_battle", ""));
    }
    std::vector<RegimentPlan> orders;
    if (!parse_battle_plan(plan, orders)) return Status::err(battle_err("plan", "invalid_battle_plan", ""));
    s.battle_plan = plan;
    return Status::success();
}

Status Campaign::let_generals_decide() {
    impl_->battle_plan.clear();
    impl_->battle_stance = impl_->politics.leaders.enabled && !impl_->old_battle_rules ? 4 : 0;
    return Status::success();
}

Status Campaign::set_battle_stance(const std::string& stance) {
    Impl& s = *impl_;
    if (s.pending_encounters.empty() || !battle_involves_player()) {
        return Status::err(foundation::make_error(ErrorCode::WrongPhase, "phase", "no_pending_battle", ""));
    }
    if (!known_battle_stance(stance)) {
        return Status::err(foundation::make_error(ErrorCode::InvalidArgument, "stance", "unknown_stance", stance));
    }
    s.battle_stance = stance == "attack" ? 1 : stance == "hold" ? 2 : stance == "flank" ? 3 : stance == "generals" ? 4 : 0;
    return Status::success();
}

Status Campaign::accept_battle(const BattleResult& result) {
    Impl& s = *impl_;
    if (s.pending_encounters.empty()) {
        return Status::err(foundation::make_error(ErrorCode::WrongPhase, "phase", "no_pending_battle", ""));
    }
    s.battle_stance = 0;  // the tactic belongs to one battle
    s.battle_plan.clear();
    s.old_battle_rules = false;
    const strategy::EncounterRequest req = s.pending_encounters.front();
    if (s.applied_encounters.count(req.encounter_id) != 0) {
        s.pending_encounters.erase(s.pending_encounters.begin());
        return Status::success();
    }
    const std::uint32_t ac = req.attacker_country + 1;
    const std::uint32_t dc = req.defender_country + 1;
    strategy::EncounterResult outcome = strategy::EncounterResult::Draw;
    int winning_side = -1;
    if (result.winner == 0) {
        outcome = strategy::EncounterResult::AttackerWins;
        winning_side = 0;
    } else if (result.winner == 1) {
        outcome = strategy::EncounterResult::DefenderWins;
        winning_side = 1;
    }

    // Strength before the battle, for the glory of the victory.
    std::int64_t side_men[2] = {0, 0}, side_power[2] = {0, 0};

    // 1. Regiment losses and experience (applied once: guarded by applied_encounters).
    for (const RegimentOutcome& o : result.outcomes) {
        if (o.token == 0 || o.token > 0xFFFFFFFFULL) continue;
        CampaignRegimentState* r = s.regiment(static_cast<std::uint32_t>(o.token));
        if (!r || r->men <= 0) continue;
        const std::int32_t old = r->men;
        if (const CampaignUnitType* u = s.unit(r->unit_key)) {
            side_men[static_cast<int>(o.side)] += old;
            side_power[static_cast<int>(o.side)] += static_cast<std::int64_t>(old) * (u->attack_milli + u->defense_milli);
        }
        std::int32_t remaining = std::max<std::int32_t>(0, std::min<std::int32_t>(old, o.remaining));
        CampaignArmyState* a = s.army(r->army);
        WarEffects led{};
        if (a && s.politics.leaders.enabled) led = s.army_war(*a);
        // A caring commander gathers the wounded.
        const std::int32_t saved = std::max(0, std::min(60, led[static_cast<int>(WarEffect::Losses)]));
        if (remaining > 0) remaining += (old - remaining) * saved / 100;
        r->men = remaining;
        if (!a) continue;
        const std::int32_t dead = old - remaining;
        const CampaignUnitType* kind = s.unit(r->unit_key);
        if (dead > 0 && !(kind && kind->mercenary)) s.country(a->country).pending_military_deaths += dead;
        if (remaining > 0) {
            const std::int32_t gain = 10 + ((winning_side >= 0 && static_cast<int>(o.side) == winning_side) ? 5 : 0) +
                                      std::max(-5, led[static_cast<int>(WarEffect::Experience)]);
            r->experience = std::min<std::int32_t>(100, r->experience + gain);
        }
    }

    auto side_ids = [&](std::uint64_t lead, const std::vector<std::uint64_t>& allies) {
        std::vector<std::uint32_t> ids;
        ids.push_back(static_cast<std::uint32_t>(lead));
        for (std::uint64_t x : allies) ids.push_back(static_cast<std::uint32_t>(x));
        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        return ids;
    };
    const std::vector<std::uint32_t> attackers = side_ids(req.attacker_lead, req.attacker_allies);
    const std::vector<std::uint32_t> defenders = side_ids(req.defender_lead, req.defender_allies);
    for (std::uint32_t id : attackers) {
        if (CampaignArmyState* a = s.army(id)) a->alive = s.army_alive_check(*a);
    }
    for (std::uint32_t id : defenders) {
        if (CampaignArmyState* a = s.army(id)) a->alive = s.army_alive_check(*a);
    }

    if (s.is_assault(req)) {
        s.finish_assault(req, attackers, result);
        s.applied_encounters.insert(req.encounter_id);
        s.pending_encounters.erase(s.pending_encounters.begin());
        s.prune_pending_encounters();
        s.world_sync();
        return Status::success();
    }

    // 2. Positions, retreat or surrender. Controller changes only through sieges (P4) and storms.
    const std::uint32_t battle_province = req.area + 1;
    if (outcome == strategy::EncounterResult::AttackerWins) {
        for (std::uint32_t id : attackers) {
            if (CampaignArmyState* a = s.army(id); a && s.army_alive_check(*a)) a->province = battle_province;
        }
        for (std::uint32_t id : defenders) {
            if (CampaignArmyState* a = s.army(id); a && s.army_alive_check(*a)) s.retreat_army(*a, battle_province);
        }
    } else if (outcome == strategy::EncounterResult::DefenderWins) {
        for (std::uint32_t id : defenders) {
            if (CampaignArmyState* a = s.army(id); a && s.army_alive_check(*a)) a->province = battle_province;
        }
        for (std::uint32_t id : attackers) {
            if (CampaignArmyState* a = s.army(id); a && s.army_alive_check(*a)) s.retreat_army(*a, battle_province);
        }
    }
    for (std::uint32_t id : attackers) {
        if (CampaignArmyState* a = s.army(id)) a->fought_this_season = true;
    }
    for (std::uint32_t id : defenders) {
        if (CampaignArmyState* a = s.army(id)) a->fought_this_season = true;
    }

    // 3. War score: field victory +5, net battle balance capped at +-20 for the pair.
    const bool outnumbered = winning_side >= 0 && side_power[1 - winning_side] * 4 >= side_power[winning_side] * 5;
    if (winning_side >= 0) {
        const std::uint32_t winner_country = winning_side == 0 ? ac : dc;
        s.apply_war_points(ac, dc, winner_country, 5, true);
        const int beaten = 1 - winning_side;
        if (side_men[beaten] >= s.glory.battle_min_men) {
            s.award_glory(winner_country, s.glory.battle + (outnumbered ? s.glory.outnumbered : 0),
                          outnumbered ? "outnumbered" : "battle", battle_province);
        }
    }

    if (winning_side >= 0) {
        s.politics_after_battle(winning_side == 0 ? attackers : defenders, winning_side == 0 ? defenders : attackers,
                                static_cast<std::uint32_t>(req.encounter_id), outnumbered, battle_province);
    }

    // 4. Mirror the outcome in StrategyCore (the campaign remains the authority for control).
    s.world_sync();
    (void)strategy::apply_encounter_outcome(s.world, req, strategy::EncounterOutcome{outcome});
    s.world_sync();

    const std::string winner_key = winning_side == 0 ? s.country(ac).key : winning_side == 1 ? s.country(dc).key : "draw";
    s.add_log("battle:" + std::to_string(req.encounter_id) + ":" + winner_key + ":" + s.province(battle_province).key);
    s.applied_encounters.insert(req.encounter_id);
    s.pending_encounters.erase(s.pending_encounters.begin());
    s.prune_pending_encounters();
    return Status::success();
}

}  // namespace sim::imperium
