#include "tactics/battle.hpp"

#include <algorithm>
#include <climits>
#include <cstdio>
#include <limits>
#include <set>
#include <unordered_map>
#include <utility>

#include "foundation/fixed.hpp"
#include "foundation/stable_hash.hpp"
#include "foundation/wide.hpp"

namespace sim::tactics {

using namespace sim::math;
using namespace sim::foundation;

namespace {

constexpr std::int64_t kDirS = kDirScale;

std::int64_t center_dist2(Vec2 a, Vec2 b) {
    const std::int64_t dx = a.x - b.x;
    const std::int64_t dy = a.y - b.y;
    return dx * dx + dy * dy;
}

Vec2 right_of(std::int32_t heading_mdeg) {
    // Forward rotated by -90 degrees: (fy, -fx).
    return heading_vector(normalize_heading(static_cast<std::int64_t>(heading_mdeg) - 90000));
}

// Fraction (in basis points) of the attacker's frontage that laterally overlaps the target.
std::int64_t lateral_share_bp(const Rect& attacker, const Rect& target) {
    const Vec2 right = right_of(attacker.heading_mdeg);
    const Vec2 t_fwd = heading_vector(target.heading_mdeg);
    const Vec2 t_right = right_of(target.heading_mdeg);
    std::int64_t tmin = LLONG_MAX;
    std::int64_t tmax = LLONG_MIN;
    for (int sx = -1; sx <= 1; sx += 2) {
        for (int sy = -1; sy <= 1; sy += 2) {
            const std::int64_t ox = (t_right.x * (sx * target.half_w) + t_fwd.x * (sy * target.half_d)) / kDirS;
            const std::int64_t oy = (t_right.y * (sx * target.half_w) + t_fwd.y * (sy * target.half_d)) / kDirS;
            const Vec2 point{target.center.x + ox, target.center.y + oy};
            const std::int64_t lateral = dot(point - attacker.center, right) / kDirS;  // mm along attacker's right
            tmin = std::min(tmin, lateral);
            tmax = std::max(tmax, lateral);
        }
    }
    const std::int64_t lo = std::max(-attacker.half_w, tmin);
    const std::int64_t hi = std::min(attacker.half_w, tmax);
    if (hi <= lo) return 0;
    const std::int64_t share = ((hi - lo) * 10000) / (2 * attacker.half_w);
    return std::max<std::int64_t>(0, std::min<std::int64_t>(10000, share));
}

// Position multiplier of the attacker as seen by the target:
// front (<=60 deg) 1.0, flank (60..120 deg) 1.3, rear (>120 deg) 1.6.
std::int64_t position_multiplier_milli(const Rect& attacker, const Rect& target) {
    const Vec2 delta = attacker.center - target.center;
    std::int64_t len = 0;
    const Vec2 dir = unit_dir(delta, len);
    if (len == 0) return 1000;
    const Vec2 fwd = heading_vector(target.heading_mdeg);
    const std::int64_t c = dot(dir, fwd) / kDirS;  // Q1e9 cosine
    if (c >= 500000000LL) return 1000;            // angle <= 60 degrees
    if (c < -500000000LL) return 1600;            // angle > 120 degrees
    return 1300;
}

// Per-tick fractional losses in micro-men (1e-6 man) for one melee attacker->target pair.
// losses/s = 0.012 * men * attack/defense * position * fatigue * contact
std::uint64_t melee_damage_micro(std::int32_t men, std::int64_t attack_milli, std::int64_t defense_milli,
                                 std::int64_t pos_milli, std::int64_t fatigue_milli, std::int64_t share_bp) {
    if (men <= 0 || share_bp <= 0 || attack_milli <= 0) return 0;
    const std::int64_t fat = 250000 - clamp_i64(fatigue_milli, 0, 100000);  // (250000 - fatigue) / 250000
    if (fat <= 0) return 0;
    const std::int64_t def = defense_milli < 1000 ? 1000 : defense_milli;
    // micro/tick = 12 * men * attack * pos * fat * share / (def * 5e13)
    U128Product num;
    num.mul(12)
        .mul(static_cast<std::uint64_t>(men))
        .mul(static_cast<std::uint64_t>(attack_milli))
        .mul(static_cast<std::uint64_t>(pos_milli))
        .mul(static_cast<std::uint64_t>(fat))
        .mul(static_cast<std::uint64_t>(share_bp));
    std::uint64_t rem = 0;
    const std::uint64_t first = div_u128_u64(num.value(), static_cast<std::uint64_t>(def), &rem);
    // 5e10 = (1000 * 1000 * 250000 * 10000 * 20) / 1e6: micro-men per tick conversion.
    return first / 50000000000ULL;
}

// Fractional losses in micro-men for one ranged volley (position 1, contact 1).
// losses = 0.035 * shooters * shot_power/defense * fatigue
std::uint64_t volley_damage_micro(std::int32_t shooters, std::int64_t power_milli, std::int64_t defense_milli,
                                  std::int64_t fatigue_milli) {
    if (shooters <= 0 || power_milli <= 0) return 0;
    const std::int64_t fat = 250000 - clamp_i64(fatigue_milli, 0, 100000);
    if (fat <= 0) return 0;
    const std::int64_t def = defense_milli < 1000 ? 1000 : defense_milli;
    // micro = 140 * shooters * power * fat / (1000 * def)
    U128Product num;
    num.mul(140)
        .mul(static_cast<std::uint64_t>(shooters))
        .mul(static_cast<std::uint64_t>(power_milli))
        .mul(static_cast<std::uint64_t>(fat));
    U128Product den;
    den.mul(1000).mul(static_cast<std::uint64_t>(def));
    std::uint64_t rem = 0;
    return div_u128_u64(num.value(), den.value().lo, &rem);
}

bool valid_order_type(OrderType t) {
    return static_cast<std::uint8_t>(t) <= static_cast<std::uint8_t>(OrderType::Reserve);
}
bool valid_formation(Formation f) {
    return static_cast<std::uint8_t>(f) <= static_cast<std::uint8_t>(Formation::Phalanx);
}

struct ShockRecord {
    std::int32_t routed = 0;
    std::int32_t apply_tick = 0;
};

struct Unit {
    // Static data from BattleSpec.
    std::uint64_t token = 0;
    Side side = Side::A;
    std::int32_t initial_men = 0;
    std::int64_t attack_milli = 0;
    std::int64_t defense_milli = 0;
    std::int64_t speed_mm = 0;
    std::uint32_t traits = 0;
    VolleySpec volley;
    Formation formation = Formation::Line;
    OrderSpec order;
    int32_t focus_index = -1;
    int32_t screen_index = -1;

    // Dynamic state.
    Rect rect;
    std::int32_t men = 0;
    std::int64_t morale_milli = 0;
    std::int64_t fatigue_milli = 0;
    UnitOutcome status = UnitOutcome::Active;
    std::int32_t waypoint_index = 0;
    std::int32_t target_index = -1;
    std::int32_t fire_target = -1;
    bool reserve_activated = false;
    std::int32_t reserve_activation_tick = 0;
    std::int32_t reserve_timer_start = -1;
    std::int32_t reserve_chase_index = -1;
    std::vector<std::int32_t> breakthrough_crossers;
    bool roman_bonus_applied = false;

    // Combat accumulators (fractions accumulate until the next second boundary).
    std::uint64_t pending_damage_micro = 0;  // integer part applied; remainder carries over
    bool pending_flank = false;
    bool pending_rear = false;
    bool flank_hit_taken = false;
    bool rear_hit_taken = false;
    std::int32_t first_flank_tick = 0;
    std::int32_t first_rear_tick = 0;
    std::int32_t applied_percent = 0;
    std::int32_t first_rout_tick = 0;

    // Ranged.
    std::int32_t volleys_left = 0;
    std::int32_t next_volley_tick = 0;
    std::int32_t volleys_fired = 0;
    bool ammo_exhausted = false;
    bool has_fallback = false;
    Vec2 fallback_point{0, 0};

    // Per-tick flags.
    bool moved = false;
    bool fought = false;

    std::vector<MoraleChange> morale_log;
};

std::string token_text(std::uint64_t token) { return std::to_string(token); }

}  // namespace

FormationExtent formation_extent(Formation f) {
    switch (f) {
        case Formation::Line: return FormationExtent{20000, 4000};       // 40 x 8 m
        case Formation::Column: return FormationExtent{8000, 10000};     // 16 x 20 m
        case Formation::Phalanx: return FormationExtent{18000, 5000};    // 36 x 10 m
    }
    return FormationExtent{20000, 4000};
}

bool RiverBarrier::allows(const Rect& r) const {
    const std::int64_t ext_y = support_radius_mm(r, Vec2{0, kDirS});
    const std::int64_t y_min = r.center.y - ext_y;
    const std::int64_t y_max = r.center.y + ext_y;
    if (y_max < y_mm - half_thickness_mm || y_min > y_mm + half_thickness_mm) return true;  // does not touch the band
    const std::int64_t ext_x = support_radius_mm(r, Vec2{kDirS, 0});
    const std::int64_t x_min = r.center.x - ext_x;
    const std::int64_t x_max = r.center.x + ext_x;
    for (const Ford& f : fords) {
        if (x_min >= f.x_min_mm && x_max <= f.x_max_mm) return true;
    }
    return false;
}

struct Battle::Impl {
    BattleSpec spec;
    std::vector<Unit> units;
    std::unordered_map<std::uint64_t, int> token_index;
    std::int32_t tick = 0;
    bool finished = false;
    int winner = -1;
    BattleEndReason end_reason = BattleEndReason::None;
    std::vector<BattleEvent> events;
    std::vector<ShockRecord> shock_queue;
    std::set<std::pair<int, int>> ally_shock_done;
    BattleResult cache;

    // --- queries ---
    bool effective(int i) const { return units[i].status == UnitOutcome::Active && units[i].men > 0; }
    bool order_running(int i) const { return tick > units[i].order.delay_ticks; }

    bool any_enemy_in_contact(int i) const;
    bool los_clear(int shooter, int target) const;
    int nearest_effective_enemy(int i) const;
    int pick_chase_target(int i) const;
    std::int64_t speed_of(const Unit& u) const;

    // --- steps ---
    void select_targets();
    void move_units();
    void move_routed(int i);
    // Moves one step toward `target`. With snap=false an intermediate waypoint
    // is passed through at full speed (no stop at the waypoint).
    bool move_toward_point(int i, Vec2 target, bool snap = true);
    void move_toward_enemy(int i, int target);
    // --- helpers ---
    static bool touches_river_band(const Rect& r, const RiverBarrier& river) {
        const std::int64_t ey = support_radius_mm(r, Vec2{0, kDirS});
        return !(r.center.y + ey < river.y_mm - river.half_thickness_mm ||
                 r.center.y - ey > river.y_mm + river.half_thickness_mm);
    }
    // Movement collision model for the prototype:
    //  - field bounds and rivers always block;
    //  - a ford passes one formation of a side at a time (Ford gate);
    //  - enemy formations block each other physically (contact also stops movement sooner);
    //  - friendly formations may pass through each other in the open (simplified ally priority,
    //    architecture §7 "разрешить пересечения, узкие проходы и приоритет союзников").
    bool can_fit(int i, const Rect& r) const {
        const std::int64_t ex = support_radius_mm(r, Vec2{kDirS, 0});
        const std::int64_t ey = support_radius_mm(r, Vec2{0, kDirS});
        if (r.center.x - ex < 0 || r.center.x + ex > spec.field.width_mm) return false;
        if (r.center.y - ey < 0 || r.center.y + ey > spec.field.height_mm) return false;
        for (const RiverBarrier& river : spec.field.rivers) {
            if (!river.allows(r)) return false;
            if (touches_river_band(r, river)) {
                // Narrow passage: while a friendly formation occupies the ford crossing, others wait.
                for (int j = 0; j < static_cast<int>(units.size()); ++j) {
                    if (j == i) continue;
                    if (units[j].side != units[i].side || units[j].status != UnitOutcome::Active) continue;
                    if (touches_river_band(units[j].rect, river)) return false;
                }
            }
        }
        for (int j = 0; j < static_cast<int>(units.size()); ++j) {
            if (j == i) continue;
            if (units[j].status != UnitOutcome::Active) continue;
            if (units[j].side == units[i].side) continue;  // allied overlap is allowed in the prototype
            if (rects_overlap(r, units[j].rect)) return false;
        }
        return true;
    }
    // Local obstacle avoidance: when the direct step is blocked, slide sideways
    // toward the objective (heading unchanged) by a rotated direction, preferring
    // the smallest deviation that still reduces the distance to the goal.
    bool side_step(int i, Vec2 target) {
        Unit& u = units[i];
        const std::int64_t step = speed_of(u);
        const std::int64_t before = center_dist2(u.rect.center, target);
        static const std::int32_t kOffsets[] = {-22500, 22500, -45000, 45000, -67500, 67500, -90000, 90000};
        for (std::int32_t off : kOffsets) {
            const std::int32_t h = normalize_heading(static_cast<std::int64_t>(u.rect.heading_mdeg) + off);
            const Vec2 dir = heading_vector(h);
            const Vec2 cand{u.rect.center.x + (dir.x * step) / kDirS, u.rect.center.y + (dir.y * step) / kDirS};
            if (!can_place(i, cand)) continue;
            if (center_dist2(cand, target) >= before) continue;
            const Vec2 prev = u.rect.center;
            u.rect.center = cand;
            u.moved = true;
            record_breakthroughs(i, prev);
            return true;
        }
        return false;
    }
    bool can_place(int i, Vec2 center) const {
        Rect r = units[i].rect;
        r.center = center;
        return can_fit(i, r);
    }
    bool can_rotate(int i, std::int32_t heading) const {
        Rect r = units[i].rect;
        r.heading_mdeg = normalize_heading(heading);
        return can_fit(i, r);
    }
    // Rotates in place if the swept position stays clear. Returns true when reached.
    bool turn_in_place(int i, std::int32_t desired) {
        Unit& u = units[i];
        const std::int32_t turn_step = (u.formation == Formation::Phalanx) ? 1125 : 2250;
        bool reached = false;
        const std::int32_t next = rotate_toward(u.rect.heading_mdeg, desired, turn_step, reached);
        if (!can_rotate(i, next)) return false;
        u.rect.heading_mdeg = next;
        return reached;
    }
    void record_breakthroughs(int mover, Vec2 prev);
    void accumulate_combat();
    void exhaust_ammo(int i);
    void update_fatigue();
    void apply_damage();
    void add_morale(Unit& u, std::int64_t delta, const char* reason, const std::string& source);
    void apply_ally_rout_shocks();
    void check_routs();
    void activate_reserves();
    void check_end();
    void refresh_cache();
    void step();
};

bool Battle::Impl::any_enemy_in_contact(int i) const {
    const Unit& u = units[i];
    for (int j = 0; j < static_cast<int>(units.size()); ++j) {
        if (j == i) continue;
        const Unit& t = units[j];
        if (t.side == u.side || t.status != UnitOutcome::Active) continue;
        if (rect_gap_mm(u.rect, t.rect) <= kContactRangeMm) return true;
    }
    return false;
}

bool Battle::Impl::los_clear(int shooter, int target) const {
    const Vec2 a = units[shooter].rect.center;
    const Vec2 b = units[target].rect.center;
    for (int k = 0; k < static_cast<int>(units.size()); ++k) {
        if (k == shooter || k == target) continue;
        const Unit& u = units[k];
        if (u.side != units[shooter].side || u.status != UnitOutcome::Active) continue;
        if (segment_intersects_rect(a, b, u.rect)) return false;
    }
    return true;
}

int Battle::Impl::nearest_effective_enemy(int i) const {
    const Unit& u = units[i];
    int best = -1;
    std::int64_t best_d2 = LLONG_MAX;
    for (int j = 0; j < static_cast<int>(units.size()); ++j) {
        if (units[j].side == u.side || !effective(j)) continue;
        const std::int64_t d2 = center_dist2(u.rect.center, units[j].rect.center);
        if (d2 < best_d2 || (d2 == best_d2 && (best < 0 || j < best))) {
            best_d2 = d2;
            best = j;
        }
    }
    return best;
}

int Battle::Impl::pick_chase_target(int i) const {
    const Unit& u = units[i];
    if (u.order.type == OrderType::Reserve && u.reserve_chase_index >= 0 && effective(u.reserve_chase_index)) {
        return u.reserve_chase_index;  // closest breakthrough regiment recorded at activation
    }
    if (u.focus_index >= 0 && u.order.focus_token != 0 && effective(u.focus_index)) return u.focus_index;
    if (u.order.type == OrderType::Reserve && u.reserve_activated && u.order.reserve.has_timer == false) {
        // waiting for a breakthrough not yet recorded: stay
        if (u.reserve_chase_index < 0) return -1;
    }
    return nearest_effective_enemy(i);
}

std::int64_t Battle::Impl::speed_of(const Unit& u) const {
    if (u.formation == Formation::Column) return (u.speed_mm * 115) / 100;
    return u.speed_mm;
}

void Battle::Impl::add_morale(Unit& u, std::int64_t delta, const char* reason, const std::string& source) {
    u.morale_milli += delta;
    MoraleChange c;
    c.tick = tick;
    c.delta_milli = static_cast<std::int32_t>(delta);
    c.reason = reason;
    c.source = source;
    u.morale_log.push_back(std::move(c));
}

void Battle::Impl::select_targets() {
    for (int i = 0; i < static_cast<int>(units.size()); ++i) {
        Unit& u = units[i];
        u.fire_target = -1;
        if (u.status != UnitOutcome::Active) continue;
        const bool running = order_running(i);

        // Ranged Hold: nearest visible enemy in range with an open line of fire.
        if ((u.traits & kTraitRanged) && u.order.type == OrderType::Hold && running && u.volleys_left > 0 &&
            !u.ammo_exhausted && !any_enemy_in_contact(i)) {
            int best = -1;
            std::int64_t best_d2 = LLONG_MAX;
            const std::int64_t range2 = u.volley.range_mm * u.volley.range_mm;
            for (int j = 0; j < static_cast<int>(units.size()); ++j) {
                if (units[j].side == u.side || !effective(j)) continue;
                const std::int64_t d2 = center_dist2(u.rect.center, units[j].rect.center);
                if (d2 > range2) continue;
                if (!los_clear(i, j)) continue;
                if (d2 < best_d2 || (d2 == best_d2 && (best < 0 || j < best))) {
                    best_d2 = d2;
                    best = j;
                }
            }
            u.fire_target = best;
        }

        // Chase targets are refreshed every 0.5 s (tick 1 and multiples of 10).
        if (u.order.type == OrderType::Advance || u.order.type == OrderType::Flank) {
            if (running && static_cast<std::size_t>(u.waypoint_index) >= u.order.waypoints.size())
                u.target_index = pick_chase_target(i);
        } else if (u.order.type == OrderType::Reserve && u.reserve_activated) {
            u.target_index = pick_chase_target(i);
        }
    }
}

// can_place is provided inline in Impl above.

void Battle::Impl::record_breakthroughs(int mover, Vec2 prev) {
    const Unit& m = units[mover];
    const Vec2 cur = m.rect.center;
    for (int r = 0; r < static_cast<int>(units.size()); ++r) {
        Unit& ru = units[r];
        if (ru.side == m.side) continue;
        if (ru.order.type != OrderType::Reserve || !ru.order.reserve.has_line || ru.reserve_activated) continue;
        const ReserveSpec& line = ru.order.reserve;
        const Vec2 ab = line.line_b - line.line_a;
        const std::int64_t c0 = cross(ab, prev - line.line_a);
        const std::int64_t c1 = cross(ab, cur - line.line_a);
        // Direction from the line towards the reserve owner's home edge (own rear).
        const Vec2 mid{(line.line_a.x + line.line_b.x) / 2, (line.line_a.y + line.line_b.y) / 2};
        const Vec2 home = ru.side == Side::A ? Vec2{mid.x, -10000} : Vec2{mid.x, spec.field.height_mm + 10000};
        const std::int64_t rear = cross(ab, home - line.line_a);
        if (rear == 0) continue;
        const bool before_rear = c0 != 0 && ((c0 > 0) == (rear > 0));
        const bool after_rear = c1 != 0 && ((c1 > 0) == (rear > 0));
        if (!before_rear && after_rear && segment_crosses_segment(prev, cur, line.line_a, line.line_b)) {
            if (std::find(ru.breakthrough_crossers.begin(), ru.breakthrough_crossers.end(), mover) ==
                ru.breakthrough_crossers.end()) {
                ru.breakthrough_crossers.push_back(mover);
            }
            BattleEvent ev;
            ev.tick = tick;
            ev.token = ru.token;
            ev.kind = "breakthrough";
            ev.detail = "crosser=" + token_text(m.token);
            ev.value = static_cast<std::int64_t>(m.token);
            events.push_back(std::move(ev));
        }
    }
}

bool Battle::Impl::move_toward_point(int i, Vec2 target, bool snap) {
    Unit& u = units[i];
    const std::int32_t desired = heading_between(u.rect.center, target);
    if (u.rect.heading_mdeg != desired) {
        turn_in_place(i, desired);  // turning consumes the tick
        return false;
    }
    const std::int64_t dx = target.x - u.rect.center.x;
    const std::int64_t dy = target.y - u.rect.center.y;
    const std::int64_t d2 = dx * dx + dy * dy;
    if (d2 == 0) return false;
    const std::int64_t step = speed_of(u);
    const Vec2 dir = heading_vector(u.rect.heading_mdeg);
    Vec2 cand{u.rect.center.x + (dir.x * step) / kDirS, u.rect.center.y + (dir.y * step) / kDirS};
    if (snap && d2 <= step * step) cand = target;
    if (!can_place(i, cand)) return side_step(i, target);
    const Vec2 prev = u.rect.center;
    u.rect.center = cand;
    u.moved = true;
    record_breakthroughs(i, prev);
    return true;
}

void Battle::Impl::move_toward_enemy(int i, int target) {
    Unit& u = units[i];
    const Vec2 goal = units[target].rect.center;
    const std::int32_t desired = heading_between(u.rect.center, goal);
    if (u.rect.heading_mdeg != desired) {
        turn_in_place(i, desired);
        return;
    }
    if (center_dist2(u.rect.center, goal) == 0) return;
    const std::int64_t step = speed_of(u);
    const Vec2 dir = heading_vector(u.rect.heading_mdeg);
    const Vec2 cand{u.rect.center.x + (dir.x * step) / kDirS, u.rect.center.y + (dir.y * step) / kDirS};
    if (!can_place(i, cand)) {
        side_step(i, goal);
        return;
    }
    const Vec2 prev = u.rect.center;
    u.rect.center = cand;
    u.moved = true;
    record_breakthroughs(i, prev);
}

void Battle::Impl::move_routed(int i) {
    Unit& u = units[i];
    const bool to_south = u.side == Side::A;
    u.rect.heading_mdeg = to_south ? 270000 : 90000;
    u.rect.center.y += to_south ? -u.speed_mm : u.speed_mm;
    u.moved = true;
    if (to_south && u.rect.center.y < -10000) {
        u.status = UnitOutcome::Escaped;
        events.push_back(BattleEvent{tick, u.token, "escaped", "", 0});
    } else if (!to_south && u.rect.center.y > spec.field.height_mm + 10000) {
        u.status = UnitOutcome::Escaped;
        events.push_back(BattleEvent{tick, u.token, "escaped", "", 0});
    }
}

void Battle::Impl::move_units() {
    for (int i = 0; i < static_cast<int>(units.size()); ++i) {
        Unit& u = units[i];
        if (u.status == UnitOutcome::Routed) {
            move_routed(i);
            continue;
        }
        if (u.status != UnitOutcome::Active) continue;
        const bool can_act = order_running(i);

        switch (u.order.type) {
            case OrderType::Hold: {
                if (!can_act) break;
                if (u.ammo_exhausted && u.has_fallback && !any_enemy_in_contact(i)) {
                    if (center_dist2(u.rect.center, u.fallback_point) != 0) move_toward_point(i, u.fallback_point);
                }
                break;
            }
            case OrderType::Advance:
            case OrderType::Flank: {
                if (!can_act) break;
                if (any_enemy_in_contact(i)) break;  // contact interrupts the march
                if (static_cast<std::size_t>(u.waypoint_index) < u.order.waypoints.size()) {
                    const Vec2 wp = u.order.waypoints[u.waypoint_index];
                    const std::int64_t step = speed_of(u);
                    const bool last = static_cast<std::size_t>(u.waypoint_index) + 1 == u.order.waypoints.size();
                    if (center_dist2(u.rect.center, wp) <= step * step) {
                        // Last waypoint: snap and stop. Intermediate: pass through at full speed.
                        if (move_toward_point(i, wp, last)) u.waypoint_index += 1;
                    } else {
                        move_toward_point(i, wp, false);
                    }
                    break;
                }
                if (u.target_index < 0 || !effective(u.target_index)) u.target_index = pick_chase_target(i);
                if (u.target_index >= 0 && effective(u.target_index)) {
                    if (rect_gap_mm(u.rect, units[u.target_index].rect) <= kContactRangeMm) break;
                    move_toward_enemy(i, u.target_index);
                }
                break;
            }
            case OrderType::Screen: {
                if (!can_act) break;
                if (any_enemy_in_contact(i)) break;
                const int t = u.screen_index;
                if (t < 0 || !effective(t)) break;  // after the covered regiment's rout: hold last position
                const Unit& tg = units[t];
                const Vec2 fwd = heading_vector(tg.rect.heading_mdeg);
                const std::int64_t behind = tg.rect.half_d + u.rect.half_d + kScreenDistanceMm;
                const Vec2 desired{tg.rect.center.x - (fwd.x * behind) / kDirS,
                                   tg.rect.center.y - (fwd.y * behind) / kDirS};
                const std::int64_t step = speed_of(u);
                if (center_dist2(u.rect.center, desired) <= step * step) {
                    if (can_place(i, desired)) {
                        const Vec2 prev = u.rect.center;
                        u.rect.center = desired;
                        u.moved = true;
                        record_breakthroughs(i, prev);
                    } else {
                        move_toward_point(i, desired);
                    }
                } else {
                    move_toward_point(i, desired);
                }
                break;
            }
            case OrderType::Reserve: {
                if (!u.reserve_activated) break;  // waiting reserves only defend if attacked directly
                if (any_enemy_in_contact(i)) break;
                int t = u.target_index;
                if (t < 0 || !effective(t)) {
                    t = pick_chase_target(i);
                    u.target_index = t;
                }
                if (t >= 0 && effective(t)) {
                    if (rect_gap_mm(u.rect, units[t].rect) <= kContactRangeMm) break;
                    move_toward_enemy(i, t);
                } else {
                    // Timer activation with no target: advance into the assigned sector direction.
                    const Vec2 dir = heading_vector(u.order.reserve.sector_heading_mdeg);
                    const Vec2 far{u.rect.center.x + (dir.x * 50000) / kDirS,
                                   u.rect.center.y + (dir.y * 50000) / kDirS};
                    move_toward_point(i, far);
                }
                break;
            }
        }
    }
}

void Battle::Impl::exhaust_ammo(int i) {
    Unit& u = units[i];
    u.ammo_exhausted = true;
    // Fall back behind the nearest friendly infantry regiment (no cavalry/ranged traits).
    int best = -1;
    std::int64_t best_d2 = LLONG_MAX;
    for (int j = 0; j < static_cast<int>(units.size()); ++j) {
        if (j == i) continue;
        const Unit& v = units[j];
        if (v.side != u.side || v.status != UnitOutcome::Active) continue;
        if (v.traits & (kTraitCavalry | kTraitRanged)) continue;
        const std::int64_t d2 = center_dist2(u.rect.center, v.rect.center);
        if (d2 < best_d2 || (d2 == best_d2 && (best < 0 || j < best))) {
            best_d2 = d2;
            best = j;
        }
    }
    if (best < 0) {
        u.has_fallback = false;
        return;
    }
    const Rect& inf = units[best].rect;
    const Vec2 fwd = heading_vector(inf.heading_mdeg);
    const std::int64_t behind = inf.half_d + u.rect.half_d + 15000;
    u.fallback_point = Vec2{inf.center.x - (fwd.x * behind) / kDirS, inf.center.y - (fwd.y * behind) / kDirS};
    u.fallback_point.x = clamp_i64(u.fallback_point.x, 30000, spec.field.width_mm - 30000);
    u.fallback_point.y = clamp_i64(u.fallback_point.y, 30000, spec.field.height_mm - 30000);
    u.has_fallback = true;
}

void Battle::Impl::accumulate_combat() {
    struct Engaged {
        int j;
        std::int64_t share_bp;
        std::int64_t pos_milli;
    };
    std::vector<Engaged> engaged;

    // Melee: every active regiment fights enemies in contact (delayed and waiting reserves defend immediately).
    for (int i = 0; i < static_cast<int>(units.size()); ++i) {
        Unit& u = units[i];
        if (u.status != UnitOutcome::Active || u.men <= 0) continue;
        engaged.clear();
        std::int64_t sum_share = 0;
        for (int j = 0; j < static_cast<int>(units.size()); ++j) {
            if (j == i) continue;
            const Unit& tj = units[j];
            if (tj.side == u.side || tj.status != UnitOutcome::Active) continue;
            if (rect_gap_mm(u.rect, tj.rect) > kContactRangeMm) continue;
            const std::int64_t share = lateral_share_bp(u.rect, tj.rect);
            if (share <= 0) continue;
            const std::int64_t pos = position_multiplier_milli(u.rect, tj.rect);
            engaged.push_back(Engaged{j, share, pos});
            sum_share += share;
        }
        if (engaged.empty()) continue;
        u.fought = true;
        for (const Engaged& e : engaged) {
            Unit& t = units[e.j];
            const std::int64_t share = sum_share > 10000 ? (e.share_bp * 10000) / sum_share : e.share_bp;
            if (share <= 0) continue;
            std::int64_t atk = u.attack_milli;
            if ((u.traits & kTraitSpearmen) && (t.traits & kTraitCavalry)) {
                atk = (atk * 1500) / 1000;  // spearmen holding front get x1.5 attack vs cavalry
            }
            const std::uint64_t micro = melee_damage_micro(u.men, atk, t.defense_milli, e.pos_milli, u.fatigue_milli, share);
            if (micro > 0) {
                t.pending_damage_micro += micro;
                if (e.pos_milli == 1300) t.pending_flank = true;
                if (e.pos_milli == 1600) t.pending_rear = true;
            }
        }
    }

    // Ranged volleys: readiness is checked every 100 ticks (5 s interval in the base set).
    if (tick % 100 == 0) {
        for (int i = 0; i < static_cast<int>(units.size()); ++i) {
            Unit& u = units[i];
            if (u.status != UnitOutcome::Active || u.men <= 0) continue;
            if ((u.traits & kTraitRanged) == 0 || u.volleys_left <= 0 || u.ammo_exhausted) continue;
            if (u.order.type != OrderType::Hold || tick <= u.order.delay_ticks) continue;
            if (tick < u.next_volley_tick) continue;
            if (u.fire_target < 0) continue;
            const Unit& t = units[u.fire_target];
            if (t.status != UnitOutcome::Active) continue;
            if (any_enemy_in_contact(i)) continue;  // in contact marksmen fight in melee
            if (center_dist2(u.rect.center, t.rect.center) > u.volley.range_mm * u.volley.range_mm) continue;
            if (!los_clear(i, u.fire_target)) continue;
            const std::uint64_t micro = volley_damage_micro(u.men, u.volley.power_milli, t.defense_milli, u.fatigue_milli);
            if (micro > 0) units[u.fire_target].pending_damage_micro += micro;
            u.volleys_left -= 1;
            u.volleys_fired += 1;
            u.next_volley_tick = tick + u.volley.interval_ticks;
            u.fought = true;
            if (u.volleys_left <= 0) exhaust_ammo(i);
        }
    }
}

void Battle::Impl::update_fatigue() {
    for (Unit& u : units) {
        if (u.status != UnitOutcome::Active) continue;
        if (u.fought) u.fatigue_milli += 50;        // fighting: +1 per second
        else if (u.moved) u.fatigue_milli += 15;    // marching: +0.3 per second
        else u.fatigue_milli -= 50;                 // resting: -1 per second
        u.fatigue_milli = clamp_i64(u.fatigue_milli, 0, 100000);
    }
}

void Battle::Impl::apply_damage() {
    for (int j = 0; j < static_cast<int>(units.size()); ++j) {
        Unit& t = units[j];
        if (t.status != UnitOutcome::Active) {
            t.pending_damage_micro = 0;
            t.pending_flank = false;
            t.pending_rear = false;
            continue;
        }
        const std::uint64_t whole = t.pending_damage_micro / 1000000ULL;
        t.pending_damage_micro %= 1000000ULL;  // fractional remainder carries to the next second
        if (whole == 0) {
            t.pending_flank = false;
            t.pending_rear = false;
            continue;
        }
        const std::int32_t loss = whole > static_cast<std::uint64_t>(t.men) ? t.men : static_cast<std::int32_t>(whole);
        t.men -= loss;
        // Every full percent of cumulative losses from the initial strength costs 1 morale.
        const std::int32_t pct =
            static_cast<std::int32_t>((static_cast<std::int64_t>(t.initial_men - t.men) * 100) / t.initial_men);
        if (pct > t.applied_percent) {
            const std::int32_t delta = pct - t.applied_percent;
            add_morale(t, -static_cast<std::int64_t>(delta) * 1000, "casualties", "");
            t.applied_percent = pct;
        }
        if (t.pending_flank && !t.flank_hit_taken) {
            t.flank_hit_taken = true;
            t.first_flank_tick = tick;
            add_morale(t, -10000, "flank_hit", "");
        }
        if (t.pending_rear && !t.rear_hit_taken) {
            t.rear_hit_taken = true;
            t.first_rear_tick = tick;
            add_morale(t, -20000, "rear_hit", "");
        }
        t.pending_flank = false;
        t.pending_rear = false;
    }
}

void Battle::Impl::apply_ally_rout_shocks() {
    for (const ShockRecord& rec : shock_queue) {
        if (rec.apply_tick != tick) continue;
        const Unit& r = units[rec.routed];
        for (int a = 0; a < static_cast<int>(units.size()); ++a) {
            if (a == rec.routed) continue;
            Unit& al = units[a];
            if (al.side != r.side || al.status != UnitOutcome::Active) continue;
            if (ally_shock_done.count(std::make_pair(rec.routed, a)) != 0) continue;
            if (rect_gap_mm(al.rect, r.rect) > kAllyRoutRadiusMm) continue;
            ally_shock_done.insert(std::make_pair(rec.routed, a));
            add_morale(al, -8000, "ally_routed", token_text(r.token));
        }
    }
    shock_queue.erase(std::remove_if(shock_queue.begin(), shock_queue.end(),
                                     [&](const ShockRecord& rec) { return rec.apply_tick <= tick; }),
                      shock_queue.end());
}

void Battle::Impl::check_routs() {
    for (int i = 0; i < static_cast<int>(units.size()); ++i) {
        Unit& u = units[i];
        if (u.status != UnitOutcome::Active) continue;
        if (u.men <= 0) {
            u.men = 0;
            u.status = UnitOutcome::Destroyed;
            events.push_back(BattleEvent{tick, u.token, "destroyed", "", 0});
            continue;
        }
        if (u.morale_milli <= 15000) {
            u.status = UnitOutcome::Routed;
            u.first_rout_tick = tick;
            // Record the morale changes that led to the rout in this tick.
            std::string causes;
            for (const MoraleChange& c : u.morale_log) {
                if (c.tick != tick) continue;
                if (!causes.empty()) causes += ";";
                causes += c.reason;
                if (!c.source.empty()) causes += ":" + c.source;
                causes += "(" + std::to_string(c.delta_milli) + ")";
            }
            if (causes.empty()) causes = "unknown";
            events.push_back(BattleEvent{tick, u.token, "rout", causes, u.morale_milli});
            shock_queue.push_back(ShockRecord{i, tick + 1});
        }
    }
}

void Battle::Impl::activate_reserves() {
    for (int i = 0; i < static_cast<int>(units.size()); ++i) {
        Unit& u = units[i];
        if (u.order.type != OrderType::Reserve || u.status != UnitOutcome::Active || u.reserve_activated) continue;
        if (tick <= u.order.delay_ticks) continue;
        if (u.reserve_timer_start < 0) u.reserve_timer_start = tick;

        // "Перехватывает ближайшую прорвавшуюся часть": closest effective recorded crosser.
        int chosen = -1;
        std::int64_t best_d2 = LLONG_MAX;
        for (int c : u.breakthrough_crossers) {
            if (c < 0 || !effective(c)) continue;
            const std::int64_t d2 = center_dist2(u.rect.center, units[c].rect.center);
            if (d2 < best_d2 || (d2 == best_d2 && (chosen < 0 || c < chosen))) {
                best_d2 = d2;
                chosen = c;
            }
        }
        bool by_timer = false;
        if (chosen < 0 && u.order.reserve.has_timer &&
            tick >= u.reserve_timer_start + u.order.reserve.timer_ticks) {
            by_timer = true;
        }
        if (chosen < 0 && !by_timer) continue;

        u.reserve_activated = true;
        u.reserve_activation_tick = tick;
        u.reserve_chase_index = chosen;
        u.target_index = chosen;
        events.push_back(BattleEvent{tick, u.token, "reserve_activated",
                                     chosen >= 0 ? "breakthrough:" + token_text(units[chosen].token) : std::string("timer"),
                                     chosen >= 0 ? static_cast<std::int64_t>(units[chosen].token) : 0});
        // Roman swordsmen: +8 morale once, at reserve activation, before the next rout check.
        if ((u.traits & kTraitRomanReserveMorale) && !u.roman_bonus_applied) {
            u.roman_bonus_applied = true;
            add_morale(u, 8000, "roman_reserve_bonus", token_text(u.token));
        }
    }
}

void Battle::Impl::check_end() {
    int alive_a = 0;
    int alive_b = 0;
    for (const Unit& u : units) {
        if (u.status != UnitOutcome::Active) continue;
        if (u.side == Side::A) ++alive_a;
        else ++alive_b;
    }
    if (alive_a == 0 || alive_b == 0) {
        finished = true;
        if (alive_a == 0 && alive_b == 0) {
            winner = -1;
            end_reason = BattleEndReason::MutualRout;
        } else {
            winner = alive_a == 0 ? 1 : 0;
            end_reason = BattleEndReason::Elimination;
        }
        return;
    }
    if (tick >= spec.max_ticks) {
        finished = true;
        if (spec.defender_side == 0 || spec.defender_side == 1) {
            winner = spec.defender_side;
            end_reason = BattleEndReason::TimeoutDefender;
        } else {
            winner = -1;
            end_reason = BattleEndReason::TimeoutMeeting;
        }
    }
}

void Battle::Impl::refresh_cache() {
    BattleResult r;
    r.winner = finished ? winner : -1;
    r.reason = finished ? end_reason : BattleEndReason::None;
    r.ticks = tick;
    r.events = events;
    r.outcomes.reserve(units.size());
    for (const Unit& u : units) {
        RegimentOutcome o;
        o.token = u.token;
        o.side = u.side;
        o.initial_men = u.initial_men;
        o.dead = u.initial_men - u.men;
        o.remaining = u.men;
        o.status = u.status;
        o.morale_milli = u.morale_milli;
        o.fatigue_milli = u.fatigue_milli;
        o.first_rout_tick = u.first_rout_tick;
        o.first_flank_tick = u.first_flank_tick;
        o.first_rear_tick = u.first_rear_tick;
        o.reserve_activation_tick = u.reserve_activation_tick;
        o.volleys_fired = u.volleys_fired;
        o.morale_log = u.morale_log;
        r.outcomes.push_back(std::move(o));
    }
    // State checksum (stable across compilers: explicit little-endian style hashing of integers).
    Fnv1a64 h;
    h.update_u32(static_cast<std::uint32_t>(kTickMs));
    h.update_u32(kTacticsRulesVersion);
    h.update_u32(static_cast<std::uint32_t>(tick));
    h.update_u32(finished ? 1u : 0u);
    h.update_i64(r.winner);
    h.update_u32(static_cast<std::uint32_t>(r.reason));
    h.update_u32(static_cast<std::uint32_t>(units.size()));
    for (const Unit& u : units) {
        h.update_u64(u.token);
        h.update_i64(u.rect.center.x);
        h.update_i64(u.rect.center.y);
        h.update_i64(u.rect.heading_mdeg);
        h.update_u32(static_cast<std::uint32_t>(u.men));
        h.update_i64(u.morale_milli);
        h.update_i64(u.fatigue_milli);
        h.update_u32(static_cast<std::uint32_t>(u.status));
        h.update_u32(static_cast<std::uint32_t>(u.applied_percent));
        h.update_u32(static_cast<std::uint32_t>(u.volleys_left));
        h.update_u32(u.reserve_activated ? 1u : 0u);
    }
    h.update_u32(static_cast<std::uint32_t>(events.size()));
    for (const BattleEvent& e : events) {
        h.update_u32(static_cast<std::uint32_t>(e.tick));
        h.update_u64(e.token);
        h.update_str(e.kind);
        h.update_str(e.detail);
        h.update_i64(e.value);
    }
    r.checksum = h.value();
    cache = std::move(r);
}

void Battle::Impl::step() {
    if (finished) return;
    ++tick;
    for (Unit& u : units) {
        u.moved = false;
        u.fought = false;
    }

    // 1. Delayed orders become active implicitly through tick > delay (checked in steps below).
    // 2. Target selection every 0.5 s.
    if (tick == 1 || tick % 10 == 0) select_targets();
    // 3. Movement, rotation, breakthrough recording.
    move_units();
    // 4. Fatigue and losses (damage is applied simultaneously once per second).
    accumulate_combat();
    update_fatigue();
    if (tick % kTicksPerSecond == 0) apply_damage();
    // 5. Ally-rout influence (from the previous tick), rout checks, reserve activation at end of tick.
    apply_ally_rout_shocks();
    check_routs();
    activate_reserves();
    // 6. Victory / time-out.
    check_end();
    refresh_cache();
}

// ---------------------------------------------------------------------------
// Public Battle facade
// ---------------------------------------------------------------------------

Result<Battle> Battle::create(const BattleSpec& spec, const BattlePlan& plan_a, const BattlePlan& plan_b) {
    auto fail = [](ErrorCode code, const std::string& field, const std::string& key, const std::string& detail) {
        return Result<Battle>(make_error(code, field, key, detail));
    };

    if (spec.rules_version != kTacticsRulesVersion) {
        return fail(ErrorCode::Unsupported, "/rules_version", "unsupported_rules_version",
                    "rules_version=" + std::to_string(spec.rules_version));
    }
    // Upper bounds keep squared distances and the damage products inside 64/128 bits.
    constexpr std::int64_t kMaxFieldMm = 1000000000;   // 1000 km
    constexpr std::int32_t kMaxMen = 100000;
    constexpr std::int64_t kMaxStatMilli = 1000000;    // 1000.0
    constexpr std::int64_t kMaxSpeedMmPerTick = 100000;
    if (spec.field.width_mm <= 0 || spec.field.height_mm <= 0 || spec.field.deployment_depth_mm <= 0 ||
        spec.field.width_mm > kMaxFieldMm || spec.field.height_mm > kMaxFieldMm ||
        spec.field.deployment_depth_mm * 2 > spec.field.height_mm) {
        return fail(ErrorCode::ValidationFailed, "/field", "invalid_field", "field size or deployment depth");
    }
    if (spec.max_ticks <= 0 || spec.max_ticks > kMaxTicks) {
        return fail(ErrorCode::ValidationFailed, "/max_ticks", "invalid_max_ticks", std::to_string(spec.max_ticks));
    }
    if (spec.defender_side < -1 || spec.defender_side > 1) {
        return fail(ErrorCode::ValidationFailed, "/defender_side", "invalid_defender", std::to_string(spec.defender_side));
    }
    if (spec.regiments.empty()) {
        return fail(ErrorCode::ValidationFailed, "/regiments", "empty_roster", "no regiments");
    }
    if (spec.regiments.size() > static_cast<std::size_t>(kMaxRegimentsPerSide * 2)) {
        return fail(ErrorCode::ValidationFailed, "/regiments", "roster_limit", "more than 24 regiments");
    }

    std::unordered_map<std::uint64_t, int> token_index;
    int per_side[2] = {0, 0};
    for (std::size_t i = 0; i < spec.regiments.size(); ++i) {
        const RegimentSpec& r = spec.regiments[i];
        const std::string ptr = "/regiments/" + std::to_string(i);
        if (r.token == 0) return fail(ErrorCode::ValidationFailed, ptr + "/token", "zero_token", "token must be non-zero");
        if (!token_index.emplace(r.token, static_cast<int>(i)).second) {
            return fail(ErrorCode::ValidationFailed, ptr + "/token", "duplicate_token", std::to_string(r.token));
        }
        if (static_cast<std::uint8_t>(r.side) > 1) {
            return fail(ErrorCode::ValidationFailed, ptr + "/side", "invalid_side", "");
        }
        if (++per_side[static_cast<int>(r.side)] > kMaxRegimentsPerSide) {
            return fail(ErrorCode::ValidationFailed, ptr, "roster_limit", "more than 12 regiments on a side");
        }
        if (r.men <= 0) return fail(ErrorCode::ValidationFailed, ptr + "/men", "zero_strength", "starting strength must be positive");
        if (r.men > kMaxMen) return fail(ErrorCode::ValidationFailed, ptr + "/men", "strength_limit", std::to_string(r.men));
        if (r.attack_milli < 0 || r.defense_milli <= 0 || r.speed_mm_per_tick <= 0 ||
            r.attack_milli > kMaxStatMilli || r.defense_milli > kMaxStatMilli ||
            r.speed_mm_per_tick > kMaxSpeedMmPerTick) {
            return fail(ErrorCode::ValidationFailed, ptr, "invalid_stats", "attack, defense and speed out of range");
        }
        if (r.volley.enabled) {
            if (r.volley.range_mm <= 0 || r.volley.power_milli <= 0 || r.volley.volleys <= 0 ||
                r.volley.interval_ticks <= 0 || r.volley.power_milli > kMaxStatMilli ||
                r.volley.range_mm > kMaxFieldMm) {
                return fail(ErrorCode::ValidationFailed, ptr + "/volley", "invalid_volley", "volley parameters");
            }
            if ((r.traits & kTraitRanged) == 0) {
                return fail(ErrorCode::ValidationFailed, ptr + "/volley", "volley_without_ranged_trait", "");
            }
        }
    }

    // Plans must be complete, side-consistent and cover every regiment exactly once.
    if (plan_a.side == plan_b.side) {
        return fail(ErrorCode::ValidationFailed, "/plans", "duplicate_plan_side", "both plans claim the same side");
    }
    const BattlePlan* plans[2] = {plan_a.side == Side::A ? &plan_a : &plan_b, plan_a.side == Side::B ? &plan_a : &plan_b};

    std::vector<const RegimentPlan*> by_index(spec.regiments.size(), nullptr);
    for (int s = 0; s < 2; ++s) {
        const BattlePlan& plan = *plans[s];
        for (std::size_t k = 0; k < plan.regiments.size(); ++k) {
            const RegimentPlan& rp = plan.regiments[k];
            const std::string ptr = std::string(s == 0 ? "/plan_a/" : "/plan_b/") + std::to_string(k);
            auto it = token_index.find(rp.token);
            if (it == token_index.end()) {
                return fail(ErrorCode::InvalidReference, ptr + "/token", "unknown_token", std::to_string(rp.token));
            }
            const int idx = it->second;
            if (static_cast<int>(spec.regiments[idx].side) != s) {
                return fail(ErrorCode::ValidationFailed, ptr + "/token", "wrong_side", std::to_string(rp.token));
            }
            if (by_index[idx] != nullptr) {
                return fail(ErrorCode::ValidationFailed, ptr + "/token", "duplicate_plan_entry", std::to_string(rp.token));
            }
            if (!valid_formation(rp.formation) || !valid_order_type(rp.order.type)) {
                return fail(ErrorCode::ValidationFailed, ptr, "invalid_enum", "formation or order");
            }
            by_index[idx] = &rp;
        }
    }
    for (std::size_t i = 0; i < by_index.size(); ++i) {
        if (by_index[i] == nullptr) {
            return fail(ErrorCode::ValidationFailed, "/regiments/" + std::to_string(i), "missing_plan_entry",
                        std::to_string(spec.regiments[i].token));
        }
    }

    // Validate orders.
    for (std::size_t i = 0; i < by_index.size(); ++i) {
        const OrderSpec& o = by_index[i]->order;
        const std::string ptr = "/regiment/" + std::to_string(spec.regiments[i].token) + "/order";
        if (o.delay_ticks != 0 && o.delay_ticks != 200 && o.delay_ticks != 400 && o.delay_ticks != 600) {
            return fail(ErrorCode::ValidationFailed, ptr + "/delay_ticks", "invalid_delay", std::to_string(o.delay_ticks));
        }
        if (o.waypoints.size() > 32) return fail(ErrorCode::ValidationFailed, ptr + "/waypoints", "too_many_waypoints", "");
        for (std::size_t w = 0; w < o.waypoints.size(); ++w) {
            const Vec2& p = o.waypoints[w];
            if (p.x < 0 || p.x > spec.field.width_mm || p.y < 0 || p.y > spec.field.height_mm) {
                return fail(ErrorCode::ValidationFailed, ptr + "/waypoints/" + std::to_string(w), "waypoint_out_of_field", "");
            }
        }
        if (o.focus_token != 0 && token_index.find(o.focus_token) == token_index.end()) {
            return fail(ErrorCode::InvalidReference, ptr + "/focus_token", "unknown_token", std::to_string(o.focus_token));
        }
        if (o.type == OrderType::Screen) {
            auto it = token_index.find(o.screen_token);
            if (o.screen_token == 0 || it == token_index.end()) {
                return fail(ErrorCode::ValidationFailed, ptr + "/screen_token", "invalid_screen_target",
                            std::to_string(o.screen_token));
            }
            if (it->second == static_cast<int>(i)) {
                return fail(ErrorCode::ValidationFailed, ptr + "/screen_token", "self_screen", "");
            }
            if (spec.regiments[it->second].side != spec.regiments[i].side) {
                return fail(ErrorCode::ValidationFailed, ptr + "/screen_token", "screen_wrong_side", "");
            }
        }
        if (o.type == OrderType::Reserve) {
            if (o.reserve.has_line) {
                const Vec2 a = o.reserve.line_a;
                const Vec2 b = o.reserve.line_b;
                if ((a.x == b.x && a.y == b.y) || a.x < 0 || a.x > spec.field.width_mm || a.y < 0 ||
                    a.y > spec.field.height_mm || b.x < 0 || b.x > spec.field.width_mm || b.y < 0 ||
                    b.y > spec.field.height_mm) {
                    return fail(ErrorCode::ValidationFailed, ptr + "/reserve/line", "invalid_reserve_line", "");
                }
            }
            if (o.reserve.has_timer) {
                const std::int32_t t = o.reserve.timer_ticks;
                if (t != 600 && t != 900 && t != 1200 && t != 1800) {
                    return fail(ErrorCode::ValidationFailed, ptr + "/reserve/timer_ticks", "invalid_reserve_timer",
                                std::to_string(t));
                }
            }
        }
    }
    // Screen chains must not contain cycles.
    {
        std::unordered_map<int, int> next;
        for (std::size_t i = 0; i < by_index.size(); ++i) {
            if (by_index[i]->order.type == OrderType::Screen) {
                next[static_cast<int>(i)] = token_index[by_index[i]->order.screen_token];
            }
        }
        for (const auto& kv : next) {
            int cur = kv.first;
            for (std::size_t guard = 0; guard <= next.size(); ++guard) {
                auto it = next.find(cur);
                if (it == next.end()) break;
                cur = it->second;
                if (cur == kv.first) {
                    return fail(ErrorCode::ValidationFailed, "/plan", "screen_cycle",
                                "regiment " + std::to_string(spec.regiments[kv.first].token));
                }
            }
        }
    }

    auto impl = std::make_unique<Impl>();
    impl->spec = spec;
    impl->token_index = token_index;
    impl->units.resize(spec.regiments.size());

    // Placement validation and unit initialisation.
    for (std::size_t i = 0; i < spec.regiments.size(); ++i) {
        const RegimentSpec& rs = spec.regiments[i];
        const RegimentPlan& rp = *by_index[i];
        const FormationExtent ext = formation_extent(rp.formation);
        const Rect rect = make_rect(rp.pos.x, rp.pos.y, ext.half_w, ext.half_d, rp.heading_mdeg);
        const std::string ptr = "/regiment/" + std::to_string(rs.token) + "/placement";
        const std::int64_t ex = support_radius_mm(rect, Vec2{kDirS, 0});
        const std::int64_t ey = support_radius_mm(rect, Vec2{0, kDirS});
        const std::int64_t x0 = rect.center.x - ex;
        const std::int64_t x1 = rect.center.x + ex;
        const std::int64_t y0 = rect.center.y - ey;
        const std::int64_t y1 = rect.center.y + ey;
        if (x0 < 0 || x1 > spec.field.width_mm || y0 < 0 || y1 > spec.field.height_mm) {
            return fail(ErrorCode::ValidationFailed, ptr, "outside_field", std::to_string(rs.token));
        }
        if (rs.side == Side::A) {
            if (y1 > spec.field.deployment_depth_mm) {
                return fail(ErrorCode::ValidationFailed, ptr, "outside_deployment_zone", std::to_string(rs.token));
            }
        } else {
            if (y0 < spec.field.height_mm - spec.field.deployment_depth_mm) {
                return fail(ErrorCode::ValidationFailed, ptr, "outside_deployment_zone", std::to_string(rs.token));
            }
        }
        for (const RiverBarrier& river : spec.field.rivers) {
            if (!river.allows(rect)) {
                return fail(ErrorCode::ValidationFailed, ptr, "on_river_barrier", std::to_string(rs.token));
            }
        }
        for (std::size_t j = 0; j < i; ++j) {
            if (rects_overlap(rect, impl->units[j].rect)) {
                return fail(ErrorCode::ValidationFailed, ptr, "overlapping_deployment",
                            std::to_string(rs.token) + " overlaps " + std::to_string(spec.regiments[j].token));
            }
        }

        Unit& u = impl->units[i];
        u.token = rs.token;
        u.side = rs.side;
        u.initial_men = rs.men;
        u.men = rs.men;
        u.attack_milli = rs.attack_milli;
        u.defense_milli = rs.defense_milli;
        u.speed_mm = rs.speed_mm_per_tick;
        u.traits = rs.traits;
        u.volley = rs.volley;
        u.formation = rp.formation;
        u.rect = rect;
        u.order = rp.order;
        u.morale_milli = clamp_i64(rs.start_morale_milli, 25000, 100000);  // clamp 25..100 only once at init
        u.fatigue_milli = 0;
        u.volleys_left = rs.volley.enabled ? rs.volley.volleys : 0;
        u.focus_index = rp.order.focus_token != 0 ? token_index[rp.order.focus_token] : -1;
        u.screen_index = rp.order.type == OrderType::Screen ? token_index[rp.order.screen_token] : -1;
    }

    Battle battle(std::move(impl));
    battle.impl_->refresh_cache();
    return Result<Battle>(std::move(battle));
}

Battle::Battle(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Battle::Battle(Battle&&) noexcept = default;
Battle& Battle::operator=(Battle&&) noexcept = default;
Battle::~Battle() = default;

const BattleSpec& Battle::spec() const { return impl_->spec; }
std::int32_t Battle::tick() const { return impl_->tick; }
bool Battle::finished() const { return impl_->finished; }

void Battle::step() {
    if (!impl_) return;
    impl_->step();
}

void Battle::run() {
    if (!impl_) return;
    while (!impl_->finished) impl_->step();
}

const BattleResult& Battle::result() const { return impl_->cache; }

void Battle::write_frame(Frame& out) const {
    out.tick = impl_->tick;
    out.finished = impl_->finished;
    out.items.clear();
    for (int i = 0; i < static_cast<int>(impl_->units.size()); ++i) {
        const Unit& u = impl_->units[i];
        if (u.status == UnitOutcome::Destroyed || u.status == UnitOutcome::Escaped) continue;
        FrameItem it;
        it.token = u.token;
        it.x_mm = static_cast<std::int32_t>(u.rect.center.x);
        it.y_mm = static_cast<std::int32_t>(u.rect.center.y);
        it.heading_mdeg = u.rect.heading_mdeg;
        it.formation = u.formation;
        it.side = u.side;
        it.status = u.status;
        it.men = u.men;
        it.morale_milli = static_cast<std::int32_t>(u.morale_milli);
        it.flags = (impl_->any_enemy_in_contact(i) ? 1u : 0u) | (u.moved ? 2u : 0u);
        out.items.push_back(it);
    }
}

std::size_t Battle::unit_count() const { return impl_->units.size(); }

const Battle::UnitView Battle::unit_view(std::size_t index) const {
    UnitView v;
    const Unit& u = impl_->units[index];
    v.token = u.token;
    v.side = u.side;
    v.x_mm = static_cast<std::int32_t>(u.rect.center.x);
    v.y_mm = static_cast<std::int32_t>(u.rect.center.y);
    v.heading_mdeg = u.rect.heading_mdeg;
    v.men = u.men;
    v.morale_milli = u.morale_milli;
    v.fatigue_milli = u.fatigue_milli;
    v.status = u.status;
    v.in_contact = u.status == UnitOutcome::Active && impl_->any_enemy_in_contact(static_cast<int>(index));
    v.reserve_activated = u.reserve_activated;
    v.waypoint_index = u.waypoint_index;
    v.volleys_left = u.volleys_left;
    if (u.target_index >= 0 && u.target_index < static_cast<int>(impl_->units.size()) &&
        impl_->effective(u.target_index)) {
        v.target_token = impl_->units[u.target_index].token;
    }
    return v;
}

const char* to_string(UnitOutcome outcome) {
    switch (outcome) {
        case UnitOutcome::Active: return "active";
        case UnitOutcome::Routed: return "routed";
        case UnitOutcome::Escaped: return "escaped";
        case UnitOutcome::Destroyed: return "destroyed";
    }
    return "?";
}
const char* to_string(BattleEndReason reason) {
    switch (reason) {
        case BattleEndReason::None: return "none";
        case BattleEndReason::Elimination: return "elimination";
        case BattleEndReason::MutualRout: return "mutual_rout";
        case BattleEndReason::TimeoutDefender: return "timeout_defender";
        case BattleEndReason::TimeoutMeeting: return "timeout_meeting";
    }
    return "?";
}
const char* to_string(OrderType type) {
    switch (type) {
        case OrderType::Hold: return "hold";
        case OrderType::Advance: return "advance";
        case OrderType::Flank: return "flank";
        case OrderType::Screen: return "screen";
        case OrderType::Reserve: return "reserve";
    }
    return "?";
}
const char* to_string(Formation formation) {
    switch (formation) {
        case Formation::Line: return "line";
        case Formation::Column: return "column";
        case Formation::Phalanx: return "phalanx";
    }
    return "?";
}

}  // namespace sim::tactics
