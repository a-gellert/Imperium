#include "tactics/battle.hpp"

#include <algorithm>
#include <climits>
#include <cstdlib>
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

bool overlaps(const Rect& a, const Rect& b) {
    const std::int64_t reach = a.half_w + a.half_d + b.half_w + b.half_d;
    return center_dist2(a.center, b.center) <= reach * reach && rects_overlap(a, b);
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

bool valid_order_type(OrderType t, bool extended) {
    return static_cast<std::uint8_t>(t) <= static_cast<std::uint8_t>(extended ? OrderType::Brace : OrderType::Reserve);
}
constexpr std::uint32_t kMounted = kTraitCavalry | kTraitChariot;

// Not every arm can do everything.
bool suits(OrderType t, std::uint32_t traits) {
    if (t == OrderType::Raid) return (traits & kMounted) != 0;
    if (t == OrderType::Skirmish) return (traits & kTraitRanged) != 0 && (traits & kTraitArtillery) == 0;
    if (t == OrderType::Brace) return (traits & (kMounted | kTraitRanged | kTraitElephant | kTraitDogs)) == 0;
    return true;
}
bool valid_formation(Formation f) {
    return static_cast<std::uint8_t>(f) <= static_cast<std::uint8_t>(Formation::Phalanx);
}

struct ShockRecord {
    std::int32_t routed = 0;
    std::int32_t apply_tick = 0;
};

// Where a regiment is when the field has a wall.
enum class Place : std::uint8_t { Outside = 0, OnWall = 1, Inside = 2, Gateway = 3 };
constexpr std::int32_t kNoWay = -1;
constexpr std::int32_t kLadders = 10;
constexpr std::int32_t kClimbDone = 100000;
constexpr std::int64_t kWallReachMm = 25000;  // an order given this near to the wall means the wall

// Who can climb ladders, man a wall and break a gate.
bool climbs(std::uint32_t traits) { return (traits & (kMounted | kTraitElephant | kTraitDogs | kTraitArtillery)) == 0; }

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
    std::int64_t armour_milli = 0;
    std::int64_t pierce_milli = 0;
    std::int32_t charge_pct = 0;
    std::int32_t mass = 0;
    std::int32_t discipline = 50;
    std::int32_t stamina = 100;
    std::int32_t agility = 100;
    Formation formation = Formation::Line;
    Ranks ranks = Ranks::Normal;
    OrderSpec order;
    int32_t focus_index = -1;
    int32_t screen_index = -1;
    int32_t watch_index = -1;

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
    bool reserve_free = false;  // went in on its own condition: fights whoever is near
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
    bool burning = false;  // burning arrows
    int shot_at = -1;      // whom the last volley went to
    bool has_fallback = false;
    Vec2 fallback_point{0, 0};

    // Per-tick flags.
    bool moved = false;
    bool backing = false;
    bool fought = false;
    bool pushed = false;

    // Extended rules.
    bool surrounded = false;
    bool broke_in = false;
    std::int32_t first_surrounded_tick = 0;
    std::int32_t men_at_rout = 0;
    std::uint64_t dealt_micro = 0;  // losses it caused, for the report only
    bool riding = false;        // passes the enemy by on its way and does not stop to fight
    bool broke_off = false;     // has already paid for leaving this fight
    std::int32_t blocked = 0;   // ticks without a way
    bool has_goal = false;      // draws back to this point
    Vec2 goal{0, 0};
    bool settle = false;        // has just come to its place: turns to the enemy
    std::uint8_t raid = 0;      // 0 rides at the enemy, 1 strikes, 2 rides off
    std::int32_t raid_since = 0;
    std::int32_t impetus = 0;   // % on top of the charge, from the order to charge
    std::int32_t reform_until = 0;
    bool manual_withdraw = false;  // maintain the file for an explicit withdrawal
    bool pending_withdraw = false;
    bool has_pending = false;   // an order on its way
    std::int32_t pending_at = 0;
    OrderSpec pending;
    std::int32_t pending_ranks = -1;

    // Charge: how far it has run since the last contact, and until when the impact lasts.
    std::int64_t run_mm = 0;
    std::int32_t charge_until = 0;
    // Thrown back by the shock: what is still to go, and where.
    std::int64_t recoil_mm = 0;
    Vec2 recoil_dir{0, 0};

    std::int32_t wakes_at = 0;  // a camp attacked by night: until then it only defends itself
    // At a wall.
    Place place = Place::Outside;
    Formation drawn = Formation::Line;  // the formation it returns to behind the gate
    bool siege_tower = false;
    std::int32_t way = kNoWay;          // a section to go through or to batter, kLadders, kNoWay
    std::int64_t ladder_x = 0;
    bool inwards = true;                // which way it passes the gate
    std::int32_t climb = 0;             // 0 on the ground, 100000 the ladders are won
    bool batters = false;
    std::int32_t aim = -1;              // the section its engines shoot at

    std::vector<MoraleChange> morale_log;
};

std::string token_text(std::uint64_t token) { return std::to_string(token); }

}  // namespace

FormationExtent formation_extent(Formation f, Ranks ranks) {
    FormationExtent e{20000, 4000};                                   // line, 40 x 8 m
    if (f == Formation::Column) e = FormationExtent{8000, 10000};     // 16 x 20 m
    if (f == Formation::Phalanx) e = FormationExtent{18000, 5000};    // 36 x 10 m
    if (ranks == Ranks::Wide) return FormationExtent{e.half_w * 7 / 5, e.half_d * 3 / 4};
    if (ranks == Ranks::Deep) return FormationExtent{e.half_w * 7 / 10, e.half_d * 3 / 2};
    return e;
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
    bool cache_stale = false;  // the report is put together only when somebody asks for it
    std::int32_t cheers_left[2] = {0, 0};
    bool sallied[2] = {false, false};  // the general has given up waiting

    // --- queries ---
    // Is the gap between two regiments at most `limit`? The exact distance is the dearest operation of a
    // battle: far regiments are told apart by their centres, and the gap of those that have not moved
    // since the last question is remembered.
    struct Gap {
        Rect a, b;
        std::int64_t mm = -1;
    };
    mutable std::vector<Gap> gaps;
    bool within(int i, int j, std::int64_t limit) const {
        if (spec.field.wall.enabled && limit == reach() && parted(i, j)) return false;
        const Rect& a = units[i].rect;
        const Rect& b = units[j].rect;
        const std::int64_t reach = limit + a.half_w + a.half_d + b.half_w + b.half_d;
        if (center_dist2(a.center, b.center) > reach * reach) return false;
        if (gaps.empty()) gaps.resize(units.size() * units.size());
        Gap& g = gaps[static_cast<std::size_t>(i) * units.size() + static_cast<std::size_t>(j)];
        auto same = [](const Rect& x, const Rect& y) { return x.center.x == y.center.x && x.center.y == y.center.y && x.heading_mdeg == y.heading_mdeg; };
        if (g.mm < 0 || !same(g.a, a) || !same(g.b, b)) g = Gap{a, b, rect_gap_mm(a, b)};
        return g.mm <= limit;
    }
    bool effective(int i) const { return units[i].status == UnitOutcome::Active && units[i].men > 0; }
    bool order_running(int i) const { return tick > units[i].order.delay_ticks && tick >= units[i].wakes_at; }

    bool any_enemy_in_contact(int i) const;
    bool los_clear(int shooter, int target) const;
    int nearest_effective_enemy(int i) const;
    int pick_chase_target(int i) const;
    std::int64_t speed_of(const Unit& u) const;
    // From where men strike each other: by the extended rules the ranks have to meet.
    std::int64_t reach() const { return spec.extended ? kTouchMm : kContactRangeMm; }
    void press(int i, int foe);
    void recoil();

    // --- a wall across the field (see WallSpec) ---
    std::int64_t gate_left = 0;
    std::int64_t section_left[kWallSections] = {};
    std::int32_t square_ticks = 0;
    bool square_entered = false;
    const WallSpec& wall() const { return spec.field.wall; }
    bool walled() const { return spec.field.wall.enabled; }
    std::int64_t outer_face() const { return wall().y_mm - wall().half_thickness_mm; }
    std::int64_t inner_face() const { return wall().y_mm + wall().half_thickness_mm; }
    std::int64_t section_x(int k) const { return spec.field.width_mm * (2 * k + 1) / (2 * kWallSections); }
    bool broken(int k) const { return (k == kGateSection ? gate_left : section_left[k]) <= 0; }
    bool passable(int k, Side side) const { return broken(k) || (k == kGateSection && side == Side::B); }
    // Men on the wall and men below it do not come to blows, except those on the ladders.
    bool parted(int i, int j) const {
        const Unit& a = units[i];
        const Unit& b = units[j];
        if (a.place == b.place) return false;
        if (a.place == Place::Gateway || b.place == Place::Gateway) return a.place == Place::OnWall || b.place == Place::OnWall;
        const bool out_a = a.place == Place::Outside, out_b = b.place == Place::Outside;
        if (out_a == out_b) return false;
        const Unit& below = out_a ? a : b;
        return below.climb == 0 || (out_a ? b : a).place == Place::Inside;
    }
    // The wall stands between them and nobody is on the ladders: no reason to fear or to chase.
    bool sheltered(int i, int j) const {
        return walled() && (units[i].place == Place::Outside) != (units[j].place == Place::Outside) && units[i].climb == 0 && units[j].climb == 0 &&
               units[i].place != Place::Gateway && units[j].place != Place::Gateway;
    }
    // Per cent of the missiles that find their men: half of them stay in the boards of a siege tower.
    static std::int64_t covered(const Unit& t) { return t.siege_tower && t.place == Place::Outside ? 50 : 100; }
    std::int64_t range_of(const Unit& u) const {
        // From above fire flies as far; in a sally the camp with its lamps is seen from the wall and within reach.
        if (walled() && u.place == Place::OnWall) return u.volley.range_mm * (sally() ? 6 : 5) / 4;
        return u.burning ? u.volley.range_mm * 85 / 100 : u.volley.range_mm;
    }
    void light(Unit& u, bool on);
    void choose_fire(Side side);
    std::int64_t foot_of_wall(const Unit& u) const { return outer_face() - u.rect.half_d - 500; }
    bool wall_allows(int i, const Rect& r) const;
    bool storm(int i, Vec2 to);
    void choose_way(int i, Vec2 to);
    bool step_to(int i, Vec2 to);
    void pass_gate(int i);
    void climb_on(int i);
    bool shoot_at_wall(int i);
    void settle_places();
    void collapse(int k);
    void shoot_from_towers();
    void hold_square();
    void lead_defence(Side side);
    void lead_storm(Side side);
    // --- a sally ---
    bool sally() const { return walled() && wall().sally; }
    Vec2 engines() const { return Vec2{spec.field.width_mm / 2, wall().camp_y_mm}; }
    void set_fire();
    void lead_sally(Side side);
    void lead_camp(Side side);

    // --- steps ---
    // Marksmen shoot when they stand; by the extended rules an advance halts to shoot as well.
    bool shoots_now(const Unit& u) const {
        if (spec.extended) {
            if (u.reform_until > tick) return false;
            switch (u.order.type) {
                case OrderType::Move:
                case OrderType::Withdraw: return false;  // until it has come to its place
                case OrderType::Reserve: return u.reserve_activated || (u.traits & kTraitSkirmisher);
                default: return !u.has_goal || (u.traits & kTraitSkirmisher);
            }
        }
        if (u.order.type == OrderType::Hold || (u.traits & kTraitSkirmisher)) return true;
        return spec.extended && (u.order.type == OrderType::Advance || u.order.type == OrderType::Flank ||
                                 (u.order.type == OrderType::Reserve && u.reserve_activated));
    }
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
        // By the extended rules a wing may stick out over the edge: otherwise nobody could turn round there.
        const std::int64_t mx = spec.extended ? std::min(ex, r.half_d) : ex;
        const std::int64_t my = spec.extended ? std::min(ey, r.half_d) : ey;
        if (r.center.x - mx < 0 || r.center.x + mx > spec.field.width_mm) return false;
        if (r.center.y - my < 0 || r.center.y + my > spec.field.height_mm) return false;
        if (walled() && !wall_allows(i, r)) return false;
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
        Rect solid = r;
        if (spec.extended) solid.half_w -= 1500, solid.half_d -= 1500;  // the first ranks mix
        for (int j = 0; j < static_cast<int>(units.size()); ++j) {
            if (j == i) continue;
            if (units[j].status != UnitOutcome::Active) continue;
            if (units[j].side == units[i].side) continue;  // allied overlap is allowed in the prototype
            if (walled() && parted(i, j)) continue;
            if (overlaps(solid, units[j].rect)) return false;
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
    bool turn_in_place(int i, std::int32_t desired, std::int32_t slower = 1) {
        Unit& u = units[i];
        std::int32_t turn_step = ((u.formation == Formation::Phalanx) ? 1125 : 2250) * u.agility / 100 / slower;
        if (u.ranks == Ranks::Wide) turn_step = turn_step * 7 / 10;
        bool reached = false;
        const std::int32_t next = rotate_toward(u.rect.heading_mdeg, desired, turn_step, reached);
        if (!can_rotate(i, next)) return false;
        u.rect.heading_mdeg = next;
        return reached;
    }
    // Turns towards `desired`; true when the regiment may step this tick. By the extended rules a small
    // correction does not stop the march, otherwise a chase after a moving enemy goes at half speed.
    bool face_and_go(int i, std::int32_t desired) {
        if (units[i].rect.heading_mdeg == desired) return true;
        turn_in_place(i, desired);
        if (!spec.extended) return false;
        std::int32_t off = normalize_heading(static_cast<std::int64_t>(desired) - units[i].rect.heading_mdeg);
        if (off > 180000) off = 360000 - off;
        return off <= 10000;
    }
    // Extended rules: what a regiment does this tick, and the orders given during the battle.
    void act(int i);
    void fight(int i, bool eager);
    void chase(int i);
    void raid(int i);
    bool lies_in_wait(int i);
    void loose(int i);
    bool along_the_route(int i);
    bool march(int i, Vec2 to, bool backwards = false);
    bool slide(int i, Vec2 dir, std::int64_t step);
    void fold(int i, Formation formation);
    bool draw_back(int i);
    Vec2 retreat_slot(int i, std::int64_t distance) const;
    void watch(int i);
    Vec2 behind_the_line(int i, bool& found) const;
    int choose_target(int i) const;
    bool attacks(const Unit& u) const {
        return u.order.type == OrderType::Advance || u.order.type == OrderType::Flank || u.order.type == OrderType::Raid ||
               u.order.type == OrderType::Charge || (u.order.type == OrderType::Reserve && u.reserve_activated);
    }
    void send(int i, const OrderSpec& order, std::int32_t ranks = -1);
    void deliver_orders();
    void obey(int i);
    bool reform(int i, Ranks ranks);
    void lead(Side side);
    void hearten(Side side, int i);
    Status check(const BattleCommand& c) const;
    // Engines ordered to a point at the wall shoot at that section of it.
    void aim_engines(Unit& u) const {
        u.aim = -1;
        if (!walled() || u.side != Side::A || !(u.traits & kTraitArtillery) || u.order.waypoints.empty()) return;
        const Vec2 at = u.order.waypoints.back();
        if (std::llabs(at.y - wall().y_mm) > kWallReachMm) return;
        u.aim = static_cast<std::int32_t>(std::min<std::int64_t>(kWallSections - 1, at.x * kWallSections / spec.field.width_mm));
    }
    void feel_surrounded();
    void cut_down_the_running();
    void record_breakthroughs(int mover, Vec2 prev);
    void accumulate_combat();
    void exhaust_ammo(int i);
    void push_back();
    bool skirmish(int i);
    void trample(int i);
    // Does `target` stand in front of `u` (within 60 degrees of where it looks)?
    static bool faces(const Unit& u, const Unit& target) { return position_multiplier_milli(target.rect, u.rect) == 1000; }
    static std::int64_t defence_against(const Unit& t, std::int64_t pierce_milli) {
        return t.defense_milli + std::max<std::int64_t>(0, t.armour_milli - pierce_milli);
    }
    // Losses of morale are felt the more the worse the discipline.
    static std::int64_t shaken(const Unit& u, std::int64_t delta) {
        if (u.ranks == Ranks::Deep) delta = delta * 4 / 5;
        return u.discipline == 50 ? delta : delta * (150 - u.discipline) / 100;
    }
    std::int64_t melee_attack(const Unit& u, const Unit& t, std::int64_t pos_milli) const;
    bool guarded(int i) const;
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
        if (within(i, j, reach())) return true;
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
    if (u.order.type == OrderType::Reserve && u.reserve_activated && !u.order.reserve.has_timer && !u.reserve_free) {
        // waiting for a breakthrough not yet recorded: stay
        if (u.reserve_chase_index < 0) return -1;
    }
    return nearest_effective_enemy(i);
}

std::int64_t Battle::Impl::speed_of(const Unit& u) const {
    if (spec.extended && attacks(u) && !u.siege_tower && !(u.traits & kTraitRanged) && u.target_index >= 0 && u.formation != Formation::Phalanx) {
        const Unit& t = units[u.target_index];
        if (t.status == UnitOutcome::Active && faces(t, u) && rect_gap_mm(u.rect, t.rect) <= kRushMm) {  // the last steps at a run
            return u.speed_mm * ((u.traits & kMounted) ? 130 : 160) / 100;
        }
    }
    if (u.siege_tower && u.place == Place::Outside) return u.speed_mm * 65 / 100;  // it pushes the tower
    if (u.order.type == OrderType::Charge) return u.speed_mm * ((u.traits & kMounted) ? 115 : 130) / 100;
    if (u.order.run) return u.speed_mm * ((u.traits & kMounted) ? 145 : 150) / 100;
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
        const bool aims = spec.extended && u.focus_index >= 0 && u.order.focus_token != 0 && effective(u.focus_index);

        // Ranged Hold: nearest visible enemy in range with an open line of fire.
        if ((u.traits & kTraitRanged) && shoots_now(u) && running && u.volleys_left > 0 &&
            !u.ammo_exhausted && !any_enemy_in_contact(i)) {
            int best = -1;
            std::int64_t best_d2 = LLONG_MAX;
            const std::int64_t range2 = range_of(u) * range_of(u);
            for (int j = 0; j < static_cast<int>(units.size()); ++j) {
                if (units[j].side == u.side || !effective(j)) continue;
                const std::int64_t d2 = center_dist2(u.rect.center, units[j].rect.center);
                if (d2 > range2) continue;
                if (!(u.traits & kTraitArtillery) && !spec.extended && !los_clear(i, j)) continue;
                if (aims && j == u.focus_index) {
                    best = j;
                    break;
                }
                if (d2 < best_d2 || (d2 == best_d2 && (best < 0 || j < best))) {
                    best_d2 = d2;
                    best = j;
                }
            }
            u.fire_target = best;
        }

        if (spec.extended) {
            if (running && attacks(u) && static_cast<std::size_t>(u.waypoint_index) >= u.order.waypoints.size()) u.target_index = choose_target(i);
            continue;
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
    if (storm(i, target)) return false;
    Unit& u = units[i];
    const std::int32_t desired = heading_between(u.rect.center, target);
    if (!face_and_go(i, desired)) return false;  // turning consumes the tick
    const std::int64_t dx = target.x - u.rect.center.x;
    const std::int64_t dy = target.y - u.rect.center.y;
    const std::int64_t d2 = dx * dx + dy * dy;
    if (d2 == 0) return false;
    const std::int64_t step = speed_of(u);
    const Vec2 dir = heading_vector(desired);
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
    Vec2 goal = units[target].rect.center;
    if (units[target].climb > 0 && u.place != Place::Outside) goal.y = wall().y_mm;  // meets him on the wall
    if (storm(i, goal)) return;
    const std::int32_t desired = heading_between(u.rect.center, goal);
    if (!face_and_go(i, desired)) return;
    if (center_dist2(u.rect.center, goal) == 0) return;
    const std::int64_t step = speed_of(u);
    const Vec2 dir = heading_vector(desired);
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
    if (walled() && !to_south && u.rect.center.y < outer_face() && u.rect.center.y > outer_face() - 16000 && std::llabs(u.rect.center.x - section_x(kGateSection)) > 5000) {
        const bool east = u.rect.center.x < section_x(kGateSection);  // along the wall to the gate
        u.rect.center.x += east ? u.speed_mm : -u.speed_mm;
        u.rect.heading_mdeg = east ? 0 : 180000;
        u.moved = true;
        return;
    }
    if (walled() && to_south && u.rect.center.y > inner_face()) {  // out of the city the way it came in
        int out = kNoWay;
        for (int k = 0; k < kWallSections; ++k) {
            if (broken(k) && (out < 0 || std::llabs(section_x(k) - u.rect.center.x) < std::llabs(section_x(out) - u.rect.center.x))) out = k;
        }
        const std::int64_t dx = out < 0 ? 0 : section_x(out) - u.rect.center.x;
        if (std::llabs(dx) > 4000) {
            u.rect.center.x += dx > 0 ? u.speed_mm : -u.speed_mm;
            u.rect.heading_mdeg = dx > 0 ? 0 : 180000;
            u.moved = true;
            return;
        }
    }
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
        if (spec.extended) {
            act(i);
            continue;
        }
        const bool can_act = order_running(i);
        if (can_act && (u.traits & kTraitSkirmisher) && skirmish(i)) continue;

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
                    if (within(i, u.target_index, reach())) break;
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
                    if (within(i, t, reach())) break;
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
            default: break;  // the other orders belong to the extended rules
        }
    }
}

// --------------------------------------------------------------------------- extended rules: behaviour

namespace {
constexpr std::int64_t kSwapGapMm = 32000;       // marksmen leave when slow foot is this near...
constexpr std::int64_t kSwapGapFastMm = 60000;   // ...or horse this near
constexpr std::int32_t kStrikeTicks = 180;       // a raid: 9 s of fighting, then away
constexpr std::int32_t kRideOffTicks = 280;
constexpr std::int32_t kAmbushTicks = 1500;
constexpr std::int32_t kReformTicks = 100;

// Angle between two headings, 0..180 degrees.
std::int32_t angle_between(std::int32_t a, std::int32_t b) {
    const std::int32_t off = normalize_heading(static_cast<std::int64_t>(a) - b);
    return off > 180000 ? 360000 - off : off;
}

bool is_foot(const Unit& u) {
    return (u.traits & (kMounted | kTraitRanged | kTraitElephant | kTraitDogs)) == 0;
}

// Foot and dismounted shooters can walk backwards into the rear sector.
bool can_backstep(const Unit& u, Vec2 to) {
    return !(u.traits & (kMounted | kTraitDogs | kTraitElephant | kTraitArtillery)) &&
           angle_between(u.rect.heading_mdeg, heading_between(u.rect.center, to)) >= 120000;
}
}  // namespace

// Moves without turning, straight or along one of the axes.
bool Battle::Impl::slide(int i, Vec2 dir, std::int64_t step) {
    Unit& u = units[i];
    const Vec2 options[3] = {dir, Vec2{dir.x, 0}, Vec2{0, dir.y}};
    for (const Vec2& d : options) {
        const Vec2 cand{u.rect.center.x + (d.x * step) / kDirS, u.rect.center.y + (d.y * step) / kDirS};
        if ((cand.x == u.rect.center.x && cand.y == u.rect.center.y) || !can_place(i, cand)) continue;
        const Vec2 prev = u.rect.center;
        u.rect.center = cand;
        u.moved = true;
        record_breakthroughs(i, prev);
        return true;
    }
    return false;
}

// Horse rides in a column and draws up in a line before it strikes, where there is room.
void Battle::Impl::fold(int i, Formation formation) {
    Unit& u = units[i];
    if (u.formation == formation || !(u.traits & kMounted)) return;
    const FormationExtent e = formation_extent(formation, u.ranks);
    Rect r = u.rect;
    r.half_w = e.half_w;
    r.half_d = e.half_d;
    if (!can_fit(i, r)) return;
    u.rect = r;
    u.formation = formation;
}

// The nearest foe among those in contact; -1 without one.
static int nearest_of(const std::vector<Unit>& units, int i, const std::vector<int>& list) {
    int best = -1;
    std::int64_t dist = LLONG_MAX;
    for (int j : list) {
        const std::int64_t d2 = center_dist2(units[i].rect.center, units[j].rect.center);
        if (d2 < dist) dist = d2, best = j;
    }
    return best;
}

// Shield against shield: who attacks does not let the enemy step out of reach.
void Battle::Impl::press(int i, int foe) {
    Unit& u = units[i];
    if ((u.traits & kTraitRanged) || !faces(u, units[foe])) return;
    const bool moved = u.moved;
    std::int64_t len = 0;
    slide(i, unit_dir(units[foe].rect.center - u.rect.center, len), u.charge_until > tick ? 400 : std::max<std::int64_t>(60, u.speed_mm / 2));
    u.moved = moved;
}

// The shock of a charge throws a regiment back step by step.
void Battle::Impl::recoil() {
    for (int i = 0; i < static_cast<int>(units.size()); ++i) {
        Unit& u = units[i];
        if (u.climb > 0) u.recoil_mm = 0;
        if (u.recoil_mm <= 0 || u.status != UnitOutcome::Active) continue;
        const std::int64_t step = std::min<std::int64_t>(400, u.recoil_mm);
        u.recoil_mm -= step;
        const Vec2 cand{u.rect.center.x + (u.recoil_dir.x * step) / kDirS, u.rect.center.y + (u.recoil_dir.y * step) / kDirS};
        if (!can_place(i, cand)) {
            u.recoil_mm = 0;
            continue;
        }
        const Vec2 prev = u.rect.center;
        u.rect.center = cand;
        u.pushed = true;
        record_breakthroughs(i, prev);
    }
}

// In contact. A regiment that looks at an enemy fights him; caught from the side or from behind it turns:
// one that stood still slowly, one that has come to attack at once. With no room to turn it steps aside.
void Battle::Impl::fight(int i, bool eager) {
    Unit& u = units[i];
    std::vector<int> near;
    for (int j = 0; j < static_cast<int>(units.size()); ++j) {
        if (units[j].side != u.side && effective(j) && within(i, j, reach())) near.push_back(j);
    }
    int foe = nearest_of(units, i, near);
    if (foe < 0) return;
    const bool aimed = eager && std::find(near.begin(), near.end(), u.target_index) != near.end();
    if (aimed) foe = u.target_index;
    const std::int32_t to_foe = heading_between(u.rect.center, units[foe].rect.center);
    if (!eager) {
        if (std::none_of(near.begin(), near.end(), [&](int j) { return faces(u, units[j]); })) turn_in_place(i, to_foe, 8);
        return;
    }
    fold(i, Formation::Line);
    if (angle_between(u.rect.heading_mdeg, to_foe) <= 12000) {
        press(i, foe);
        return;
    }
    const std::int32_t before = u.rect.heading_mdeg;
    turn_in_place(i, to_foe, (u.traits & kMounted) ? 1 : 3);
    // Half of the front at work is enough where there is no room.
    if (u.rect.heading_mdeg != before || (faces(u, units[foe]) && lateral_share_bp(u.rect, units[foe].rect) >= 5000)) {
        press(i, foe);
        return;
    }
    std::int64_t len = 0;
    slide(i, unit_dir(u.rect.center - units[foe].rect.center, len), u.speed_mm / 2);
}

// Goes to a point past the enemy. While there is a way the regiment does not stop to fight (u.riding).
bool Battle::Impl::march(int i, Vec2 to, bool backwards) {
    if (storm(i, to)) {
        units[i].blocked = 0;
        return true;
    }
    Unit& u = units[i];
    const bool contact = any_enemy_in_contact(i);
    if (contact && !u.broke_off && u.fatigue_milli > 0 && u.charge_until + 200 > tick && u.charge_until > 0) u.broke_off = true;  // horse after its strike rides off in order
    if (contact && !u.broke_off && (u.order.type == OrderType::Withdraw || u.order.type == OrderType::Move || u.has_goal)) {
        u.broke_off = true;
        add_morale(u, shaken(u, -4000), "broke_off", "");
    }
    const std::int32_t heading = u.rect.heading_mdeg;
    const Vec2 from = u.rect.center;
    std::int64_t len = 0;
    const Vec2 way = unit_dir(to - u.rect.center, len);
    fold(i, Formation::Column);
    if (backwards) {
        // Light missile troops need their normal pace to clear the front.
        const auto pace = (u.traits & kTraitRanged) ? speed_of(u) : speed_of(u) * 2 / 3;
        u.backing = slide(i, way, std::min(len, pace));
    } else {
        move_toward_point(i, to, true);
        if (!u.moved && u.rect.heading_mdeg == heading) slide(i, way, std::min(len, speed_of(u) / 2));  // no room to turn
        if (!u.moved && u.rect.heading_mdeg == heading && contact) {
            const int foe = nearest_effective_enemy(i);
            std::int64_t gap = 0;
            if (foe >= 0) slide(i, unit_dir(u.rect.center - units[foe].rect.center, gap), speed_of(u) / 2);
        }
    }
    // Shuffling sideways before an enemy is no way forward.
    std::int64_t left = 0;
    (void)unit_dir(to - u.rect.center, left);
    const bool nearer = len - left >= u.speed_mm / 4 || (u.rect.center.x == from.x && u.rect.center.y == from.y && u.rect.heading_mdeg != heading);
    u.blocked = nearer ? std::max(0, u.blocked - 1) : u.blocked + 1;
    u.riding = u.blocked < 12;
    return u.riding;
}

// Follows the waypoints; false when they are behind or something bars the way. Horse rides past the enemy,
// foot stops for him.
bool Battle::Impl::along_the_route(int i) {
    Unit& u = units[i];
    if (static_cast<std::size_t>(u.waypoint_index) >= u.order.waypoints.size()) return false;
    const Vec2 wp = u.order.waypoints[u.waypoint_index];
    const bool backwards = u.order.type == OrderType::Move && !u.order.run && can_backstep(u, wp) &&
                           (u.order.face_mdeg < 0 || angle_between(u.rect.heading_mdeg, u.order.face_mdeg) <= 60000);
    // Barred from the front or met by an enemy who has come for it: it has to fight its way through.
    if (!backwards && any_enemy_in_contact(i)) {
        if (u.blocked >= 12) return false;
        for (int j = 0; j < static_cast<int>(units.size()); ++j) {
            if (units[j].side != u.side && effective(j) && units[j].target_index == i && within(i, j, reach()) && faces(u, units[j]) && faces(units[j], u)) return false;
        }
    }
    if ((u.traits & kMounted) == 0 && u.order.type != OrderType::Move && any_enemy_in_contact(i)) return false;
    const std::int64_t step = speed_of(u);
    const bool on_way = march(i, wp, backwards);
    // A corner is passed when it is near enough: nobody walks back for the last metre.
    const std::int64_t near = u.waypoint_index + 1 == static_cast<std::int32_t>(u.order.waypoints.size()) ? step : 4000;
    if (center_dist2(u.rect.center, wp) <= near * near) u.waypoint_index += 1;
    else if (!on_way && !any_enemy_in_contact(i) && u.blocked > 40) u.waypoint_index += 1;  // there is no getting there
    return on_way;
}

// Whom to attack: the nearest, but horse looks for marksmen and for backs turned to it and keeps away
// from spears; nobody crowds where two already fight. The target is not changed for a trifle.
int Battle::Impl::choose_target(int i) const {
    const Unit& u = units[i];
    // Nobody turns his back on the one he is at blows with.
    const int now = u.target_index;
    if (now >= 0 && effective(now) && faces(units[now], u) && within(i, now, 16000)) return now;
    if (u.order.type == OrderType::Reserve && u.reserve_chase_index >= 0 && effective(u.reserve_chase_index)) return u.reserve_chase_index;
    if (u.focus_index >= 0 && u.order.focus_token != 0 && effective(u.focus_index)) return u.focus_index;
    if (u.order.type == OrderType::Reserve && !u.reserve_free && !u.order.reserve.has_timer && u.reserve_chase_index < 0) return -1;
    const bool horse = (u.traits & kMounted) != 0;
    int best = -1;
    std::int64_t least = LLONG_MAX;
    for (int j = 0; j < static_cast<int>(units.size()); ++j) {
        const Unit& t = units[j];
        if (t.side == u.side || !effective(j)) continue;
        if (u.side == (sally() ? Side::A : Side::B) && sheltered(i, j)) continue;  // nobody leaves the city without a word; in a sally nobody runs against the wall
        std::int64_t len = 0;
        (void)unit_dir(t.rect.center - u.rect.center, len);
        std::int64_t cost = len;
        if (walled() && t.place == Place::OnWall && !climbs(u.traits)) cost += 200000;
        std::int32_t busy = 0;
        for (int k = 0; k < static_cast<int>(units.size()); ++k) {
            if (k == i || units[k].side != u.side || !effective(k)) continue;
            if (units[k].target_index == j && within(k, j, reach())) ++busy;
        }
        const bool front = faces(t, u);
        if (horse) {
            if ((t.traits & (kTraitSpearmen | kTraitPike)) != 0 || t.order.type == OrderType::Brace) cost += front ? 90000 : 10000;
            else if (front && is_foot(t)) cost += 40000;
            if (t.traits & kTraitRanged) cost -= 50000;
            if (busy > 0 && !front) cost -= 50000;
            if (t.traits & kTraitElephant) cost += 60000;
        } else if (busy >= 2) {
            cost += 30000;
        }
        if (j == now) cost -= within(i, j, 16000) ? 50000 : 15000;
        if (cost < least) least = cost, best = j;
    }
    return best;
}

void Battle::Impl::chase(int i) {
    Unit& u = units[i];
    if (u.target_index < 0 || !effective(u.target_index)) u.target_index = choose_target(i);
    const int t = u.target_index;
    if (any_enemy_in_contact(i)) {
        // Horse does not let itself be held by one who stands beside its way.
        bool caught = t < 0 || within(i, t, reach()) || (u.traits & kMounted) == 0;
        if (!caught && u.blocked >= 6) {  // he stands in the way: then it is him
            std::vector<int> near;
            for (int j = 0; j < static_cast<int>(units.size()); ++j) {
                if (units[j].side != u.side && effective(j) && within(i, j, reach())) near.push_back(j);
            }
            u.target_index = nearest_of(units, i, near);
            caught = true;
        }
        for (int j = 0; j < static_cast<int>(units.size()) && !caught; ++j) {
            const bool meets = units[j].side != u.side && effective(j) && within(i, j, reach()) && faces(units[j], u) && (faces(u, units[j]) || units[j].target_index == i);
            if (meets) caught = true, u.target_index = j;
        }
        if (caught) {
            if (u.blocked > 0 && tick % 20 == 0) u.blocked = 0;
            if (u.order.type == OrderType::Charge) u.order.type = OrderType::Advance;  // the run is over
            fight(i, true);
            return;
        }
        march(i, units[t].rect.center);
        return;
    }
    u.blocked = 0;
    if (t < 0) return;
    fold(i, within(i, t, 28000) ? Formation::Line : Formation::Column);
    move_toward_enemy(i, t);
}

// Before the last leg of its way round a raid waits, out of reach, until the lines have met: horse that
// comes first finds everybody turned to it.
bool Battle::Impl::lies_in_wait(int i) {
    Unit& u = units[i];
    if (u.waypoint_index == 0 || static_cast<std::size_t>(u.waypoint_index) + 1 != u.order.waypoints.size()) return false;
    if (u.raid_since == 0) u.raid_since = tick;
    if (tick - u.raid_since >= kAmbushTicks) return false;
    for (int j = 0; j < static_cast<int>(units.size()); ++j) {
        if (!effective(j)) continue;
        if (units[j].side != u.side ? within(i, j, 22000) && faces(units[j], u) : is_foot(units[j]) && any_enemy_in_contact(j) && tick - u.raid_since >= 20) {
            u.raid_since = tick - kAmbushTicks;  // no more waiting
            return false;
        }
    }
    return true;
}

void Battle::Impl::raid(int i) {
    Unit& u = units[i];
    if (lies_in_wait(i)) {
        watch(i);
        return;
    }
    if (along_the_route(i)) return;
    const bool contact = any_enemy_in_contact(i);
    if (u.raid == 2) {
        const bool there = center_dist2(u.rect.center, u.goal) <= 8000LL * 8000LL;
        if (there || tick - u.raid_since >= kRideOffTicks || (u.blocked >= 8 && !contact)) {
            u.raid = 0;
            u.has_goal = false;
            u.target_index = -1;
            u.blocked = 0;
            u.broke_off = false;
        } else if (march(i, u.goal)) {
            return;
        } else {
            fight(i, true);  // held fast
            return;
        }
    }
    // Being pushed off for a moment does not begin the strike anew.
    const int foe_near = nearest_effective_enemy(i);
    if (u.raid == 1 && (foe_near < 0 || !within(i, foe_near, 18000))) u.raid = 0;
    chase(i);
    if (u.raid == 0) {
        if (contact && !u.riding) u.raid = 1, u.raid_since = tick;
        return;
    }
    const int foe = nearest_effective_enemy(i);
    if (foe < 0) return;
    // Against foot that has turned to it horse does not stay for long.
    const bool met = is_foot(units[foe]) && faces(units[foe], u);
    if (tick - u.raid_since < (met ? kStrikeTicks / 2 : kStrikeTicks)) return;
    // The charge is spent: away to where there is room for another run.
    if (units[foe].morale_milli < 30000 && u.morale_milli > 40000) return;  // a little more and he runs
    if ((units[foe].traits & kMounted) != 0) return;  // from other horse there is no riding off
    std::int64_t len = 0;
    const std::int32_t away = heading_between(units[foe].rect.center, u.rect.center);
    std::int64_t best = -1;
    for (std::int32_t off : {0, 40000, -40000, 80000, -80000}) {
        const Vec2 dir = heading_vector(normalize_heading(static_cast<std::int64_t>(away) + off));
        Vec2 at{u.rect.center.x + (dir.x * 70000) / kDirS, u.rect.center.y + (dir.y * 70000) / kDirS};
        at.x = clamp_i64(at.x, 24000, spec.field.width_mm - 24000);
        at.y = clamp_i64(at.y, 24000, spec.field.height_mm - 24000);
        std::int64_t room = LLONG_MAX;
        for (int j = 0; j < static_cast<int>(units.size()); ++j) {
            if (units[j].side == u.side || !effective(j)) continue;
            (void)unit_dir(units[j].rect.center - at, len);
            room = std::min(room, len);
        }
        const std::int64_t worth = std::min<std::int64_t>(room, 60000) - (off < 0 ? -off : off) / 10;
        if (worth > best) best = worth, u.goal = at;
    }
    u.has_goal = true;
    u.raid = 2;
    u.raid_since = tick;
    u.run_mm = 0;
}

// Allies may pass through each other, but must not
// finish on top of a stationary regiment or another withdrawal destination.
Vec2 Battle::Impl::retreat_slot(int i, std::int64_t distance) const {
    const Unit& u = units[i];
    const auto from = u.rect.center;
    const int home = u.side == Side::A ? -1 : 1;
    const auto room = (home < 0 ? from.y : spec.field.height_mm - from.y) - 14000;
    if (room <= 0 || distance <= 0) return from;
    distance = std::min(distance, room);
    Rect slot = u.rect;
    slot.half_d += 4000;  // room between the last rank and the next line
    auto free = [&](std::int64_t d) {
        slot.center.y = from.y + home * d;
        for (int j = 0; j < static_cast<int>(units.size()); ++j) {
            const Unit& v = units[j];
            if (j == i || v.side != u.side || !effective(j)) continue;
            Rect other = v.rect;
            if (v.has_goal) other.center = v.goal;
            else if (v.has_fallback) other.center = v.fallback_point;
            if (overlaps(slot, other)) return false;
        }
        return can_place(i, slot.center);
    };
    // Prefer a second line farther back; shorten the withdrawal near the edge.
    for (auto d = distance; d <= std::min(room, distance + 36000); d += 2000)
        if (free(d)) return slot.center;
    for (auto d = distance - 2000; d > 0; d -= 2000)
        if (free(d)) return slot.center;
    return from;
}

// Behind the nearest foot of its own; without any, a good way back.
Vec2 Battle::Impl::behind_the_line(int i, bool& found) const {
    const Unit& u = units[i];
    const std::int64_t home = u.side == Side::A ? -1 : 1;
    int best = -1;
    std::int64_t least = LLONG_MAX;
    for (int j = 0; j < static_cast<int>(units.size()); ++j) {
        const Unit& v = units[j];
        if (j == i || v.side != u.side || v.status != UnitOutcome::Active || !is_foot(v)) continue;
        std::int64_t cost = center_dist2(u.rect.center, v.rect.center);
        if (v.order.type == OrderType::Reserve && !v.reserve_activated) cost *= 2;  // rather behind the front
        if (cost < least) least = cost, best = j;
    }
    found = best >= 0;
    Vec2 at{u.rect.center.x, u.rect.center.y + home * 45000};
    if (found) at = Vec2{units[best].rect.center.x, units[best].rect.center.y + home * (units[best].rect.half_d + u.rect.half_d + 12000)};
    at.x = clamp_i64(at.x, u.rect.half_w + 1000, spec.field.width_mm - u.rect.half_w - 1000);
    at.y = clamp_i64(at.y, 14000, spec.field.height_mm - 14000);
    return at;
}

// On its way back; true while it is busy with that.
bool Battle::Impl::draw_back(int i) {
    Unit& u = units[i];
    if (!u.has_goal) return false;
    const std::int64_t step = speed_of(u);
    if (center_dist2(u.rect.center, u.goal) <= step * step * 4 || (u.blocked > 20 && !any_enemy_in_contact(i))) {
        u.has_goal = false;
        const int foe = nearest_effective_enemy(i);
        u.settle = !u.manual_withdraw || (foe >= 0 && !faces(u, units[foe]));
        u.manual_withdraw = false;
        u.broke_off = false;
        u.blocked = 0;
        u.riding = false;
        return false;
    }
    // Keep the front throughout a rearward withdrawal, including archers and
    // slingers. Crossing a range threshold must not trigger an about-face.
    const int foe = nearest_effective_enemy(i);
    const bool facing = u.manual_withdraw ? can_backstep(u, u.goal)
        : foe >= 0 && is_foot(u) && faces(u, units[foe]) && within(i, foe, 60000);
    if (!facing) turn_in_place(i, heading_between(u.rect.center, u.goal));  // turning tail is quick
    if (march(i, u.goal, facing)) return true;
    fight(i, false);
    return true;
}

// Standing: turns to the enemy after it has come to its place; later only when nobody is in front.
void Battle::Impl::watch(int i) {
    Unit& u = units[i];
    if (u.order.face_mdeg >= 0) {
        if (u.rect.heading_mdeg != u.order.face_mdeg) turn_in_place(i, u.order.face_mdeg);
        return;
    }
    const int foe = nearest_effective_enemy(i);
    if (foe < 0) return;
    std::int32_t to_foe = heading_between(u.rect.center, units[foe].rect.center);
    if (walled() && u.side == Side::B && (u.place == Place::OnWall || sheltered(i, foe))) to_foe = 270000;  // looks over the battlements
    if (u.settle) {
        if (angle_between(u.rect.heading_mdeg, to_foe) <= 3000) u.settle = false;
        else turn_in_place(i, to_foe);
        return;
    }
    if (faces(u, units[foe]) || !within(i, foe, 70000)) return;
    for (int j = 0; j < static_cast<int>(units.size()); ++j) {
        if (units[j].side != u.side && effective(j) && faces(u, units[j]) && within(i, j, 100000)) return;
    }
    turn_in_place(i, to_foe, 6);
}

// Marksmen: into range, shoot, away before the enemy comes.
void Battle::Impl::loose(int i) {
    Unit& u = units[i];
    if (draw_back(i)) return;
    const bool contact = any_enemy_in_contact(i);
    const int foe = nearest_effective_enemy(i);
    if (foe < 0) return;
    const Unit& e = units[foe];
    const std::int64_t limit = e.speed_mm > u.speed_mm * 5 / 4 ? kSwapGapFastMm : kSwapGapMm;
    if (!u.settle && (contact ? !u.broke_off : !sheltered(i, foe) && within(i, foe, limit) && !any_enemy_in_contact(foe))) {
        bool found = false;
        const Vec2 at = behind_the_line(i, found);
        if (center_dist2(u.rect.center, at) > 12000LL * 12000LL) {
            u.goal = at;
            u.has_goal = true;
            draw_back(i);
            return;
        }
    }
    if (contact) {
        fight(i, false);
        return;
    }
    if (u.settle || (u.fire_target >= 0 && effective(u.fire_target))) {
        watch(i);
        return;
    }
    if (u.volleys_left > 0) move_toward_enemy(i, foe);
}

void Battle::Impl::act(int i) {
    Unit& u = units[i];
    u.riding = false;
    const bool contact = any_enemy_in_contact(i);
    if (!contact && u.raid == 0 && !u.has_goal) u.broke_off = false;
    if (u.reform_until > tick) {  // the men are changing places
        if (contact) fight(i, false);
        return;
    }
    if (!order_running(i)) {
        if (contact) {
            u.wakes_at = 0;  // no need of a trumpet any more
            fight(i, false);
        }
        return;
    }
    if (walled()) {
        u.batters = false;
        if (u.climb > 0) {
            climb_on(i);
            return;
        }
        if (u.aim >= 0 && !contact && shoot_at_wall(i)) return;
        if (u.formation != u.drawn && u.place != Place::Gateway && !(u.traits & kMounted) && u.way == kNoWay) {  // draws up again behind the gate
            const FormationExtent e = formation_extent(u.drawn, u.ranks);
            Rect r = u.rect;
            r.half_w = e.half_w;
            r.half_d = e.half_d;
            if (can_fit(i, r)) u.rect = r, u.formation = u.drawn;
        }
    }
    const OrderType type = u.order.type;
    if ((u.traits & kTraitSkirmisher) && type != OrderType::Move && type != OrderType::Withdraw && type != OrderType::Charge && skirmish(i)) return;
    if ((u.traits & kTraitRanged) && !contact && type != OrderType::Move && type != OrderType::Withdraw && type != OrderType::Charge && !u.has_goal) {
        const bool aims = u.focus_index >= 0 && u.order.focus_token != 0 && effective(u.focus_index);
        if (attacks(u) && u.fire_target >= 0 && effective(u.fire_target) && (!aims || u.fire_target == u.focus_index)) return;  // stands and shoots
        if (u.ammo_exhausted && u.has_fallback) {
            if (center_dist2(u.rect.center, u.fallback_point) > 4000000) move_toward_point(i, u.fallback_point);
            else watch(i);
            return;
        }
    }

    switch (type) {
        case OrderType::Hold:
        case OrderType::Brace:
            fold(i, Formation::Line);
            if (contact) fight(i, false);
            else watch(i);
            break;
        case OrderType::Move:
            if (static_cast<std::size_t>(u.waypoint_index) >= u.order.waypoints.size()) {
                u.order.type = OrderType::Hold;
                u.order.run = false;
                u.settle = true;
            } else if (!along_the_route(i) && contact) {
                fight(i, true);
            }
            break;
        case OrderType::Withdraw:
            if (!draw_back(i)) u.order.type = OrderType::Hold;
            break;
        case OrderType::Skirmish: loose(i); break;
        case OrderType::Raid: raid(i); break;
        case OrderType::Advance:
        case OrderType::Flank:
        case OrderType::Charge:
            if (!along_the_route(i)) chase(i);
            break;
        case OrderType::Reserve:
            if (!u.reserve_activated) {
                if (contact) fight(i, false);
                break;
            }
            if (u.target_index < 0 && nearest_effective_enemy(i) >= 0) u.target_index = choose_target(i);
            if (u.target_index < 0 && !contact) {
                const Vec2 dir = heading_vector(u.order.reserve.sector_heading_mdeg);
                move_toward_point(i, Vec2{u.rect.center.x + (dir.x * 50000) / kDirS, u.rect.center.y + (dir.y * 50000) / kDirS});
                break;
            }
            chase(i);
            break;
        case OrderType::Screen: {
            if (contact) {
                fight(i, false);
                break;
            }
            const int t = u.screen_index;
            if (t < 0 || !effective(t)) break;
            const Unit& tg = units[t];
            const Vec2 fwd = heading_vector(tg.rect.heading_mdeg);
            const std::int64_t behind = tg.rect.half_d + u.rect.half_d + kScreenDistanceMm;
            const Vec2 at{tg.rect.center.x - (fwd.x * behind) / kDirS, tg.rect.center.y - (fwd.y * behind) / kDirS};
            const std::int64_t step = speed_of(u);
            if (center_dist2(u.rect.center, at) <= step * step) {
                if (angle_between(u.rect.heading_mdeg, tg.rect.heading_mdeg) > 3000) turn_in_place(i, tg.rect.heading_mdeg);
            } else {
                move_toward_point(i, at);
            }
            break;
        }
    }
}

// --------------------------------------------------------------------------- a city to storm

bool Battle::Impl::wall_allows(int i, const Rect& r) const {
    const Unit& u = units[i];
    // A wing of a regiment that turns near the wall may brush it, as at the edge of the field.
    const std::int64_t ey = std::min(support_radius_mm(r, Vec2{0, kDirS}), r.half_d + 500);
    const bool clear = u.side == Side::A || u.place == Place::Outside ? r.center.y + ey <= outer_face() || r.center.y - ey >= inner_face() : r.center.y - ey >= inner_face();
    switch (u.place) {
        case Place::Outside: return r.center.y + ey <= outer_face();
        case Place::Gateway: {
            if (r.center.y + ey <= outer_face() || r.center.y - ey >= inner_face()) return true;
            const std::int64_t ex = support_radius_mm(r, Vec2{kDirS, 0});
            if (u.way < 0 || u.way >= kWallSections || std::llabs(r.center.x - section_x(u.way)) + ex > kGateHalfMm + 1000) return false;
            for (int j = 0; j < static_cast<int>(units.size()); ++j) {  // one regiment after another
                const Unit& v = units[j];
                if (j == i || v.side != u.side || v.status != UnitOutcome::Active || v.place != Place::Gateway || v.way != u.way) continue;
                const bool ahead = u.inwards ? v.rect.center.y > u.rect.center.y : v.rect.center.y < u.rect.center.y;
                if (ahead && overlaps(r, v.rect)) return false;
            }
            return true;
        }
        default: break;
    }
    if (clear) return true;
    if (!climbs(u.traits)) return false;
    // Up the stairs from within; those who came by ladders start at the battlements.
    return r.center.y >= (u.side == Side::A ? foot_of_wall(u) : wall().y_mm);
}

// How a regiment gets to the other side: through an opening, by breaking the gate or by ladders.
void Battle::Impl::choose_way(int i, Vec2 to) {
    Unit& u = units[i];
    const bool inwards = u.place == Place::Outside;
    const bool foot = climbs(u.traits) && !(u.traits & kTraitRanged);
    // Where the order points; without a place in it everybody goes straight ahead.
    std::int64_t x = u.rect.center.x;
    bool pointed = std::llabs(to.y - wall().y_mm) <= kWallReachMm && u.order.focus_token != 0;
    if (pointed) x = to.x;
    if (!u.order.waypoints.empty() && std::llabs(u.order.waypoints.back().y - wall().y_mm) <= kWallReachMm) x = u.order.waypoints.back().x, pointed = true;
    const std::int64_t far = pointed ? 3 : 1;
    const bool to_gate = pointed && std::llabs(x - section_x(kGateSection)) <= 22000;

    std::int32_t best = kNoWay;
    std::int64_t least = LLONG_MAX, ladder = 0;
    auto offer = [&](std::int32_t way, std::int64_t cost, std::int64_t at) {
        if (u.way == way && (way != kLadders || u.ladder_x == at)) cost -= 15000;
        if (cost < least) least = cost, best = way, ladder = at;
    };
    bool party = false;
    std::vector<std::int64_t> taken;
    int queue[kWallSections] = {};
    for (int j = 0; j < static_cast<int>(units.size()); ++j) {
        const Unit& v = units[j];
        if (j == i || v.side != u.side || !effective(j) || v.place == Place::Inside) continue;
        if (v.way >= 0 && v.way < kWallSections) ++queue[v.way], party = party || v.way == kGateSection;
        if (v.way == kLadders) taken.push_back(v.ladder_x);
    }
    for (int k = 0; k < kWallSections; ++k) {
        if (!passable(k, u.side)) continue;
        offer(k, far * std::llabs(x - section_x(k)) + 12000 * queue[k], 0);
    }
    if (inwards && u.side == Side::A && !sally()) {
        const bool strong = foot || (u.traits & kTraitElephant) != 0;
        if (!broken(kGateSection) && strong && !u.siege_tower && (!party || to_gate)) {
            offer(kGateSection, far * std::llabs(x - section_x(kGateSection)) + (wall().ram || (u.traits & kTraitElephant) ? 15000 : 90000) - (to_gate ? 200000 : 0), 0);
        }
        if (foot && (wall().ladders || u.siege_tower)) {
            for (std::int64_t at = 24000; at <= spec.field.width_mm - 24000; at += 4000) {
                if (std::llabs(at - section_x(kGateSection)) < 36000) continue;
                bool hole = false;
                for (int k = 0; k < kWallSections; ++k) hole = hole || (k != kGateSection && broken(k) && std::llabs(at - section_x(k)) < 34000);
                if (hole || std::any_of(taken.begin(), taken.end(), [&](std::int64_t other) { return std::llabs(other - at) < 42000; })) continue;
                offer(kLadders, far * std::llabs(x - at) + (u.siege_tower ? 0 : 20000), at);
            }
        }
    }
    u.way = best;
    u.ladder_x = best == kLadders ? ladder : 0;
    u.inwards = inwards;
}

// A plain step on its own side of the wall; true when it has come.
bool Battle::Impl::step_to(int i, Vec2 to) {
    Unit& u = units[i];
    const std::int64_t step = speed_of(u);
    const std::int64_t d2 = center_dist2(u.rect.center, to);
    if (d2 == 0) return true;
    const std::int32_t desired = heading_between(u.rect.center, to);
    if (d2 > 2500LL * 2500LL && !face_and_go(i, desired)) return false;  // the last steps are taken sideways
    std::int64_t len = 0;
    const Vec2 dir = unit_dir(to - u.rect.center, len);
    if (d2 <= step * step) {
        if (!can_place(i, to)) return false;
        u.rect.center = to;
        u.moved = true;
        return true;
    }
    if (!slide(i, dir, step)) side_step(i, to);
    return false;
}

void Battle::Impl::pass_gate(int i) {
    Unit& u = units[i];
    const std::int32_t ahead = u.inwards ? 90000 : 270000;
    if (u.rect.heading_mdeg != ahead) {
        turn_in_place(i, ahead);
        return;
    }
    slide(i, Vec2{0, u.inwards ? kDirS : -kDirS}, speed_of(u));
}

// Goes to a point beyond the wall. False when no wall is in the way: then the regiment goes as usual.
bool Battle::Impl::storm(int i, Vec2 to) {
    if (!walled()) return false;
    Unit& u = units[i];
    if (u.place == Place::Gateway) {
        pass_gate(i);
        return true;
    }
    const bool out = to.y < outer_face();
    if ((u.place == Place::Outside) == out) {
        u.way = kNoWay;
        return false;
    }
    if (u.way == kNoWay || tick % 20 == 0 || (u.way < kWallSections && !passable(u.way, u.side) && u.side == Side::B)) choose_way(i, to);
    const int away = u.place == Place::Outside ? -1 : 1;
    if (u.place == Place::OnWall && u.side == Side::A && u.way == kNoWay) {  // back down the ladders
        if (u.rect.center.y <= foot_of_wall(u) + 200) u.place = Place::Outside;
        else slide(i, Vec2{0, -kDirS}, u.speed_mm / 2);
        return true;
    }
    if (u.way == kNoWay) {
        // Horse, engines and marksmen wait out of the worst of the arrows until there is a way.
        const std::int64_t y = u.place == Place::Outside ? wall().y_mm - 70000 : u.rect.center.y;
        if (u.rect.center.y < y - 1000) step_to(i, Vec2{u.rect.center.x, y});
        else watch(i);
        return true;
    }
    if (u.way == kLadders) {
        const Vec2 ladders{u.ladder_x, foot_of_wall(u)};
        if (std::llabs(u.rect.center.x - ladders.x) > 1500 && u.rect.center.y > ladders.y - 12000 - u.rect.half_w / 2 && u.rect.center.y > ladders.y - 30000) {
            step_to(i, Vec2{ladders.x, u.rect.center.y});  // along the wall
            return true;
        }
        const bool near = std::llabs(u.rect.center.x - ladders.x) <= 1500;
        if (!step_to(i, near ? ladders : Vec2{ladders.x, ladders.y - 14000})) return true;
        if (!near) return true;
        if (u.rect.heading_mdeg != 90000 && !turn_in_place(i, 90000)) return true;
        u.climb = 1;
        u.run_mm = 0;
        u.charge_until = 0;
        events.push_back(BattleEvent{tick, u.token, "ladders", "", u.siege_tower ? 1 : 0});
        return true;
    }
    const std::int64_t x = section_x(u.way);
    const bool shut = !passable(u.way, u.side);
    if (shut) {
        const Vec2 at{x, foot_of_wall(u)};
        const bool near = std::llabs(u.rect.center.x - x) <= 1500;
        if (!step_to(i, near ? at : Vec2{x, at.y - 14000}) || !near) return true;
        if (u.rect.heading_mdeg != 90000 && !turn_in_place(i, 90000)) return true;
        u.batters = true;
        u.fought = true;
        u.run_mm = 0;
        gate_left -= static_cast<std::int64_t>(u.men) * ((u.traits & kTraitElephant) ? 60 : wall().ram ? 10 : 1);
        if (gate_left <= 0) collapse(kGateSection);
        return true;
    }
    // Forms a column before the opening and goes in.
    const std::int64_t face = u.place == Place::Outside ? outer_face() : inner_face();
    const Vec2 before{x, face + away * 13000};
    if (u.formation != Formation::Column) {
        const FormationExtent e = formation_extent(Formation::Column, u.ranks == Ranks::Wide ? Ranks::Normal : u.ranks);
        Rect r = u.rect;
        r.half_w = e.half_w;
        r.half_d = e.half_d;
        if (std::llabs(u.rect.center.x - x) < 30000 && can_fit(i, r)) {
            if (u.ranks == Ranks::Wide) u.ranks = Ranks::Normal;
            u.rect = r;
            u.formation = Formation::Column;
        }
    }
    if (!step_to(i, before) || u.formation != Formation::Column) return true;
    u.place = Place::Gateway;
    u.inwards = away < 0;
    pass_gate(i);
    return true;
}

// On the ladders: up at once where nobody defends the wall, by blows where somebody does.
void Battle::Impl::climb_on(int i) {
    Unit& u = units[i];
    bool held = false;
    for (int j = 0; j < static_cast<int>(units.size()); ++j) {
        held = held || (units[j].side != u.side && effective(j) && units[j].place == Place::OnWall && within(i, j, reach()));
    }
    const std::int32_t step = u.siege_tower ? 1000 : 400;
    u.climb = std::min(kClimbDone, u.climb + (held && !u.siege_tower ? step / 3 : step));
    if (!held) u.fought = true;  // a climb tires as a fight does
    if (u.climb < kClimbDone) return;
    u.place = Place::OnWall;
    u.climb = 0;
    u.way = kNoWay;
    add_morale(u, 5000, "on_wall", "");
    events.push_back(BattleEvent{tick, u.token, "on_wall", "", 0});
}

// Engines sent against the wall come into range and shoot at their section until it falls.
bool Battle::Impl::shoot_at_wall(int i) {
    Unit& u = units[i];
    if (broken(u.aim) || u.volleys_left <= 0 || u.ammo_exhausted) {
        u.aim = -1;
        u.order.waypoints.clear();
        u.waypoint_index = 0;
        u.order.type = OrderType::Hold;
        return false;
    }
    const Vec2 at{section_x(u.aim), wall().y_mm};
    if (center_dist2(u.rect.center, at) > (u.volley.range_mm - 1000) * (u.volley.range_mm - 1000)) step_to(i, Vec2{at.x, at.y - 60000});
    else turn_in_place(i, heading_between(u.rect.center, at));
    return true;
}

// Where everybody stands after the moves, pushes and shocks of this tick.
void Battle::Impl::settle_places() {
    for (int i = 0; i < static_cast<int>(units.size()); ++i) {
        Unit& u = units[i];
        const std::int64_t y = u.rect.center.y;
        if (u.status == UnitOutcome::Routed) {
            u.climb = 0;
            u.place = y < outer_face() ? Place::Outside : Place::Inside;
            continue;
        }
        if (u.status != UnitOutcome::Active) continue;
        switch (u.place) {
            case Place::Gateway:
                if (y + u.rect.half_d <= outer_face() - (u.inwards ? 6000 : 0)) u.place = Place::Outside, u.way = kNoWay;
                else if (y - u.rect.half_d >= inner_face() + (u.inwards ? 0 : 6000)) u.place = Place::Inside, u.way = kNoWay;
                break;
            case Place::OnWall:
                if (y > inner_face() + 1000) u.place = Place::Inside;
                break;
            case Place::Inside:
                if (y <= inner_face() && climbs(u.traits)) u.place = Place::OnWall;
                break;
            case Place::Outside: break;
        }
    }
}

// The gate gives way or a part of the wall comes down, with those who stood on it.
void Battle::Impl::collapse(int k) {
    (k == kGateSection ? gate_left : section_left[k]) = 0;
    events.push_back(BattleEvent{tick, 0, k == kGateSection ? "gate_broken" : "breach", "", k});
    for (int i = 0; i < static_cast<int>(units.size()); ++i) {
        Unit& u = units[i];
        if (!effective(i)) continue;
        if (u.side == Side::B) add_morale(u, shaken(u, -3000), k == kGateSection ? "gate_broken" : "breach", "");
        if (k == kGateSection || std::llabs(u.rect.center.x - section_x(k)) > kGateHalfMm + 14000) continue;
        if (u.place == Place::OnWall) {
            u.pending_damage_micro += static_cast<std::uint64_t>(u.men) * 100000ULL;
            add_morale(u, shaken(u, -8000), "breach", "");
            u.rect.center.y = inner_face() + u.rect.half_d + 1500;
            u.place = Place::Inside;
        }
        if (u.climb > 0) u.climb = 0;
    }
}

// The archers in the towers shoot at whoever is nearest below, until the wall beside them is lost.
void Battle::Impl::shoot_from_towers() {
    if (wall().tower_power_milli <= 0) return;
    for (int k = 1; k < kWallSections; ++k) {
        const Vec2 at{spec.field.width_mm * k / kWallSections, wall().y_mm};
        int best = -1;
        std::int64_t least = 90000LL * 90000LL;
        bool lost = false;
        for (int j = 0; j < static_cast<int>(units.size()); ++j) {
            const Unit& u = units[j];
            if (u.side != Side::A || !effective(j)) continue;
            lost = lost || (u.place == Place::OnWall && std::llabs(u.rect.center.x - at.x) < 40000);
            const std::int64_t d2 = center_dist2(at, u.rect.center);
            if (u.place != Place::Inside && u.place != Place::OnWall && d2 < least) least = d2, best = j;
        }
        if (lost || best < 0) continue;
        Unit& t = units[best];
        t.pending_damage_micro += volley_damage_micro(30, wall().tower_power_milli * covered(t) / 100, defence_against(t, 0), 0);
        events.push_back(BattleEvent{tick, t.token, "tower_shot", "", k});
    }
}

void Battle::Impl::hold_square() {
    const Vec2 square{spec.field.width_mm / 2, wall().square_y_mm};
    bool mine = false, his = false;
    for (int i = 0; i < static_cast<int>(units.size()); ++i) {
        const Unit& u = units[i];
        if (!effective(i)) continue;
        const std::int64_t dx = std::llabs(u.rect.center.x - square.x), dy = std::llabs(u.rect.center.y - square.y);
        if (u.side == Side::A) mine = mine || (dx <= 24000 && dy <= 15000);
        else his = his || (dx <= 34000 && dy <= 24000);
    }
    if (mine && !his) {
        if (!square_entered) events.push_back(BattleEvent{tick, 0, "square", "", 1});
        square_entered = true;
        ++square_ticks;
    } else if (!mine) {
        square_entered = false;
        square_ticks = std::max(0, square_ticks - 2);
    }
}

// The general of the city: men to the ladders, to the breach and to whoever has got in.
void Battle::Impl::lead_defence(Side side) {
    const int n = static_cast<int>(units.size());
    std::vector<int> free;
    for (int i = 0; i < n; ++i) {
        const Unit& u = units[i];
        if (u.side != side || !effective(i) || !is_foot(u) || u.has_pending || !order_running(i) || any_enemy_in_contact(i)) continue;
        if (u.order.type == OrderType::Move && static_cast<std::size_t>(u.waypoint_index) < u.order.waypoints.size()) continue;  // on its way
        if (attacks(u) && u.target_index >= 0 && effective(u.target_index)) continue;
        free.push_back(i);
    }
    auto nearest = [&](Vec2 at) {
        int best = -1;
        std::int64_t least = LLONG_MAX;
        for (int k = 0; k < static_cast<int>(free.size()); ++k) {
            const std::int64_t d2 = center_dist2(units[free[k]].rect.center, at);
            if (d2 < least) least = d2, best = k;
        }
        return best;
    };
    auto dispatch = [&](int k, const OrderSpec& o) {
        send(free[k], o);
        free.erase(free.begin() + k);
    };
    // First those who are in, then those on the ladders.
    for (int pass = 0; pass < 2; ++pass) {
        for (int j = 0; j < n && !free.empty(); ++j) {
            const Unit& e = units[j];
            if (e.side == side || !effective(j) || (pass == 0 ? e.place == Place::Outside : e.climb == 0)) continue;
            int on_him = 0;
            for (int k = 0; k < n; ++k) {
                if (units[k].side != side || !effective(k)) continue;
                const bool sent = units[k].has_pending && units[k].pending.focus_token == e.token;
                if (sent || (units[k].target_index == j && attacks(units[k])) || within(k, j, reach())) ++on_him;
            }
            if (on_him >= (pass == 0 ? 2 : 1)) continue;
            const int k = nearest(e.rect.center);
            if (center_dist2(units[free[k]].rect.center, e.rect.center) > 150000LL * 150000LL) continue;
            OrderSpec o;
            o.type = OrderType::Advance;
            o.focus_token = e.token;
            dispatch(k, o);
        }
    }
    auto post = [&](Vec2 at) {  // somebody has to stand here
        for (int k = 0; k < n; ++k) {
            const Unit& u = units[k];
            if (u.side != side || !effective(k) || !is_foot(u)) continue;
            const OrderSpec& o = u.has_pending ? u.pending : u.order;
            const Vec2 will = o.type == OrderType::Move && !o.waypoints.empty() ? o.waypoints.back() : u.rect.center;
            if (std::llabs(will.x - at.x) < 26000 && std::llabs(will.y - at.y) < 12000) return;
        }
        if (free.empty()) return;
        OrderSpec o;
        o.type = OrderType::Move;
        o.waypoints = {at};
        o.face_mdeg = 270000;
        dispatch(nearest(at), o);
    };
    if (gate_left * 10 < wall().gate_hp * 7) post(Vec2{section_x(kGateSection), inner_face() + 9000});
    for (int k = 0; k < kWallSections; ++k) {
        if (k != kGateSection && section_left[k] * 10 < wall().section_hp * 4) post(Vec2{section_x(k), inner_face() + 9000});
    }
    for (int j = 0; j < n; ++j) {
        const Unit& e = units[j];
        if (e.side != side && effective(j) && e.way == kLadders && e.place == Place::Outside && e.climb == 0 && e.rect.center.y > wall().y_mm - 60000) post(Vec2{e.ladder_x, wall().y_mm});
    }
}

// The general of the storm: those who are in and have nobody to fight go for the square, the others follow
// through the first opening.
void Battle::Impl::lead_storm(Side side) {
    const int n = static_cast<int>(units.size());
    const Vec2 square{spec.field.width_mm / 2, wall().square_y_mm};
    bool open = false;
    for (int k = 0; k < kWallSections; ++k) open = open || broken(k);
    int going = 0;
    for (int i = 0; i < n; ++i) {
        const Unit& u = units[i];
        const OrderSpec& o = u.has_pending ? u.pending : u.order;
        if (u.side == side && effective(i) && !o.waypoints.empty() && center_dist2(o.waypoints.back(), square) < 4000000) ++going;
        if (u.side == side && effective(i) && u.place == Place::Inside && center_dist2(u.rect.center, square) < 15000LL * 15000LL) ++going;
    }
    for (int i = 0; i < n; ++i) {
        const Unit& u = units[i];
        if (u.side != side || !effective(i) || u.has_pending || !order_running(i) || any_enemy_in_contact(i)) continue;
        if (u.place == Place::Inside && (is_foot(u) || (u.traits & kMounted)) && going < 1) {
            OrderSpec o;
            o.type = OrderType::Move;
            o.waypoints = {square};
            o.face_mdeg = 90000;
            send(i, o);
            ++going;
        } else if (open && u.place == Place::Outside && !attacks(u) && u.order.type != OrderType::Move && !(u.traits & kTraitArtillery) &&
                   (!(u.traits & kTraitRanged) || u.volleys_left <= 0)) {
            OrderSpec o;
            o.type = OrderType::Advance;
            send(i, o);
        }
    }
}

// ---- a sally ----

// The engines burn while a regiment of the city stands among them and has no enemy at its throat.
void Battle::Impl::set_fire() {
    const Vec2 at = engines();
    bool torches = false;
    for (int i = 0; i < static_cast<int>(units.size()) && !torches; ++i) {
        const Unit& u = units[i];
        torches = u.side == Side::B && effective(i) && u.place == Place::Outside && std::llabs(u.rect.center.x - at.x) <= 30000 &&
                  std::llabs(u.rect.center.y - at.y) <= 16000 && !any_enemy_in_contact(i);
    }
    if (torches) {
        if (square_ticks == 0) events.push_back(BattleEvent{tick, 0, "fire", "", 0});
        square_entered = true;
        ++square_ticks;
    } else {
        square_entered = false;
        if (tick % 2 == 0) square_ticks = std::max(0, square_ticks - 1);
    }
}

// The leader of a sally: two regiments for the engines, the others against whoever stands in the way. When too
// many have fallen, or the camp is awake and the fire is far, everybody goes home.
void Battle::Impl::lead_sally(Side side) {
    const int n = static_cast<int>(units.size());
    const Vec2 at = engines();
    std::int32_t men = 0, left = 0;
    int torches = 0;
    for (int i = 0; i < n; ++i) {
        const Unit& u = units[i];
        if (u.side != side) continue;
        men += u.initial_men;
        if (!effective(i)) continue;
        left += u.men;
        const OrderSpec& o = u.has_pending ? u.pending : u.order;
        if (o.type == OrderType::Move && !o.waypoints.empty() && center_dist2(o.waypoints.back(), at) < 25000LL * 25000LL) ++torches;
    }
    const bool home = square_ticks * 3 < kFireTicks && (left * 100 < men * 50 || tick > kSallyTicks * 3 / 4);
    for (int i = 0; i < n; ++i) {
        const Unit& u = units[i];
        if (u.side != side || !effective(i) || u.place != Place::Outside || u.has_pending || !order_running(i)) continue;
        const Vec2 gate{section_x(kGateSection), inner_face() + 20000};
        if (home) {
            if (u.order.type == OrderType::Move && !u.order.waypoints.empty() && u.order.waypoints.back().y > outer_face()) continue;
            OrderSpec o;
            o.type = OrderType::Move;
            o.waypoints = {gate};
            o.run = true;
            o.face_mdeg = 270000;
            send(i, o);
            continue;
        }
        if (any_enemy_in_contact(i) || torches >= 2 || (u.traits & kTraitRanged)) continue;
        if (u.order.type == OrderType::Move || (attacks(u) && u.target_index >= 0 && effective(u.target_index) && center_dist2(units[u.target_index].rect.center, at) < 45000LL * 45000LL)) continue;
        OrderSpec o;
        o.type = OrderType::Move;
        o.waypoints = {at};
        o.face_mdeg = 270000;
        send(i, o);
        ++torches;
    }
}

// The camp: whoever is awake meets the enemies nearest to the engines, but does not follow them under the towers.
void Battle::Impl::lead_camp(Side side) {
    const int n = static_cast<int>(units.size());
    const Vec2 at = engines();
    for (int i = 0; i < n; ++i) {
        const Unit& u = units[i];
        if (u.side != side || !effective(i) || u.has_pending || !order_running(i) || any_enemy_in_contact(i) || (u.traits & kTraitRanged)) continue;
        int best = -1;
        std::int64_t least = LLONG_MAX;
        for (int j = 0; j < n; ++j) {
            const Unit& e = units[j];
            if (e.side == side || !effective(j) || e.place != Place::Outside || e.rect.center.y > wall().y_mm - 45000) continue;
            int on_him = 0;
            for (int k = 0; k < n; ++k) {
                if (k == i || units[k].side != side || !effective(k)) continue;
                const std::uint64_t aim = units[k].has_pending ? units[k].pending.focus_token : units[k].order.focus_token;
                if (aim == e.token || within(k, j, reach())) ++on_him;
            }
            const std::int64_t cost = static_cast<std::int64_t>(sim::math::isqrt_u64(static_cast<std::uint64_t>(center_dist2(u.rect.center, e.rect.center)))) +
                                      static_cast<std::int64_t>(sim::math::isqrt_u64(static_cast<std::uint64_t>(center_dist2(at, e.rect.center)))) + 45000LL * on_him;
            if (cost < least) least = cost, best = j;
        }
        OrderSpec o;
        if (best >= 0) {
            if (attacks(u) && u.order.focus_token == units[best].token) continue;
            if (attacks(u) && u.focus_index >= 0 && effective(u.focus_index) && units[u.focus_index].place == Place::Outside && tick % 100 != 0) continue;
            o.type = OrderType::Advance;
            o.focus_token = units[best].token;
        } else {
            if (u.order.type != OrderType::Advance || u.rect.center.y < at.y + 30000) continue;
            o.type = OrderType::Move;
            o.waypoints = {Vec2{u.rect.center.x, at.y + 8000}};
            o.face_mdeg = 90000;
        }
        send(i, o);
    }
}

// --------------------------------------------------------------------------- orders during the battle

Status Battle::Impl::check(const BattleCommand& c) const {
    auto refuse = [](const char* field, const char* key, const std::string& detail) {
        return Status::err(make_error(ErrorCode::ValidationFailed, field, key, detail));
    };
    if (!spec.extended || finished) return refuse("battle", "no_orders_now", "");
    auto it = token_index.find(c.token);
    if (it == token_index.end() || !effective(it->second)) return refuse("token", "regiment_out_of_battle", std::to_string(c.token));
    const int i = it->second;
    const OrderSpec& o = c.order;
    if (!valid_order_type(o.type, true) || o.type == OrderType::Reserve || o.delay_ticks != 0 || c.ranks < -1 || c.ranks > 2) {
        return refuse("order", "invalid_enum", to_string(o.type));
    }
    if (!suits(o.type, units[i].traits)) return refuse("order", "order_not_for_this_arm", to_string(o.type));
    if (o.waypoints.size() > 8) return refuse("order", "too_many_waypoints", "");
    if (o.type == OrderType::Move && o.waypoints.empty()) return refuse("order", "missing_waypoint", "");
    const bool stands = o.type == OrderType::Hold || o.type == OrderType::Brace || o.type == OrderType::Move;
    if (o.face_mdeg < -1 || o.face_mdeg >= 360000 || (o.face_mdeg >= 0 && !stands)) return refuse("order", "invalid_facing", "");
    if (o.run && o.type != OrderType::Move) return refuse("order", "only_a_march_can_run", "");
    for (const Vec2& p : o.waypoints) {
        if (p.x < 0 || p.x > spec.field.width_mm || p.y < 0 || p.y > spec.field.height_mm) return refuse("order", "waypoint_out_of_field", "");
    }
    if (o.focus_token != 0) {
        auto f = token_index.find(o.focus_token);
        if (f == token_index.end() || units[f->second].side == units[i].side) return refuse("focus", "unknown_token", std::to_string(o.focus_token));
    }
    if (o.type == OrderType::Screen) {
        auto f = token_index.find(o.screen_token);
        if (f == token_index.end() || f->second == i || units[f->second].side != units[i].side) return refuse("focus", "invalid_screen_target", "");
        int at = f->second;
        for (std::size_t guard = 0; guard <= units.size() && at >= 0; ++guard) {
            if (at == i) return refuse("focus", "screen_cycle", "");
            const Unit& v = units[at];
            const OrderSpec& next = v.has_pending ? v.pending : v.order;
            at = next.type == OrderType::Screen ? token_index.at(next.screen_token) : -1;
        }
    }
    return Status::success();
}

void Battle::Impl::send(int i, const OrderSpec& order, std::int32_t ranks) {
    Unit& u = units[i];
    u.has_pending = true;
    u.pending_withdraw = false;
    u.pending = order;
    if (ranks >= 0) u.pending_ranks = ranks;
    u.pending_at = tick + 10 + (100 - u.discipline) / 2 + (any_enemy_in_contact(i) ? 20 : 0);
}

void Battle::Impl::deliver_orders() {
    for (int i = 0; i < static_cast<int>(units.size()); ++i) {
        if (units[i].has_pending && tick >= units[i].pending_at) obey(i);
    }
}

void Battle::Impl::obey(int i) {
    Unit& u = units[i];
    u.has_pending = false;
    if (u.status != UnitOutcome::Active) return;
    u.order = std::move(u.pending);
    u.manual_withdraw = u.pending_withdraw;
    if (u.pending_ranks >= 0) reform(i, static_cast<Ranks>(u.pending_ranks));
    u.pending_ranks = -1;
    if (u.order.type == OrderType::Advance && !u.order.waypoints.empty()) u.order.type = OrderType::Flank;
    u.focus_index = u.order.focus_token != 0 ? token_index.at(u.order.focus_token) : -1;
    u.screen_index = u.order.type == OrderType::Screen ? token_index.at(u.order.screen_token) : -1;
    u.watch_index = -1;
    u.waypoint_index = 0;
    u.target_index = -1;
    u.fire_target = -1;
    u.reserve_activated = u.reserve_free = false;
    u.reserve_chase_index = -1;
    u.has_goal = u.settle = u.broke_off = u.has_fallback = false;
    u.climb = 0;
    if (u.place != Place::Gateway) u.way = kNoWay;
    aim_engines(u);
    u.blocked = 0;
    u.raid = 0;
    u.raid_since = 0;
    u.impetus = u.order.type == OrderType::Charge ? 25 : 0;
    if (u.order.type == OrderType::Hold) u.settle = !any_enemy_in_contact(i);
    if (u.order.type == OrderType::Withdraw) {
        bool found = false;
        const std::int64_t home = u.side == Side::A ? -1 : 1;
        if (!u.order.waypoints.empty()) u.goal = u.order.waypoints.back();
        else if (u.manual_withdraw) u.goal = retreat_slot(i, 45000);
        else if (u.traits & kTraitRanged) u.goal = behind_the_line(i, found);
        else u.goal = Vec2{u.rect.center.x, clamp_i64(u.rect.center.y + home * 45000, 14000, spec.field.height_mm - 14000)};
        u.has_goal = true;
    }
}

// Fewer or more rows. Not in a fight and not without room for them.
bool Battle::Impl::reform(int i, Ranks ranks) {
    Unit& u = units[i];
    if (u.ranks == ranks || any_enemy_in_contact(i)) return false;
    const FormationExtent e = formation_extent(u.formation, ranks);
    Rect r = u.rect;
    r.half_w = e.half_w;
    r.half_d = e.half_d;
    if (!can_fit(i, r)) return false;
    u.rect = r;
    u.ranks = ranks;
    u.reform_until = tick + kReformTicks * (150 - u.discipline) / 100;
    return true;
}

void Battle::Impl::light(Unit& u, bool on) {
    if (u.burning == on) return;
    u.burning = on;
    if (on) u.next_volley_tick = std::max(u.next_volley_tick, tick + 3 * kTicksPerSecond);
}

// The general at a wall: fire by night, and by day against towers on wheels, horse and beasts.
void Battle::Impl::choose_fire(Side side) {
    for (Unit& u : units) {
        if (u.side != side || !u.volley.fire || u.status != UnitOutcome::Active || u.fire_target < 0) continue;
        const Unit& t = units[u.fire_target];
        light(u, sally() || t.siege_tower || (t.traits & (kMounted | kTraitElephant | kTraitDogs)) != 0);
    }
}

void Battle::Impl::hearten(Side side, int i) {
    cheers_left[static_cast<int>(side)] -= 1;
    events.push_back(BattleEvent{tick, units[i].token, "cheer", "", 0});
    for (int j = 0; j < static_cast<int>(units.size()); ++j) {
        if (units[j].side != side || !effective(j) || (j != i && !within(i, j, 60000))) continue;
        add_morale(units[j], 12000, "general", "");
        units[j].morale_milli = std::min<std::int64_t>(units[j].morale_milli, 100000);
    }
}

// The general of a side looks over the field every two seconds. What he orders goes the same way as the
// orders of the player.
void Battle::Impl::lead(Side side) {
    const int n = static_cast<int>(units.size());
    auto mine = [&](int i) { return units[i].side == side && effective(i); };
    auto foe_of = [&](int i, bool foot_only) {
        int best = -1;
        std::int64_t least = LLONG_MAX;
        for (int j = 0; j < n; ++j) {
            if (units[j].side == side || !effective(j) || (foot_only && !is_foot(units[j]))) continue;
            const std::int64_t d2 = center_dist2(units[i].rect.center, units[j].rect.center);
            if (d2 < least) least = d2, best = j;
        }
        return best;
    };
    auto order = [&](OrderType type, int focus = -1) {
        OrderSpec o;
        o.type = type;
        if (focus >= 0) o.focus_token = units[focus].token;
        return o;
    };

    if (walled()) choose_fire(side);
    // Shot at from afar without an answer: no use standing any longer.
    if (sally()) {
        if (side == Side::A) lead_camp(side);
        else lead_sally(side);
    } else if (walled()) {
        if (side == Side::A) lead_storm(side);
        else lead_defence(side);
    } else if (!sallied[static_cast<int>(side)]) {
        std::int32_t men = 0, lost = 0;
        bool fighting = false, close = false, volleys = false;
        for (int i = 0; i < n; ++i) {
            if (units[i].side != side) continue;
            men += units[i].initial_men;
            lost += units[i].initial_men - units[i].men;
            if (!effective(i)) continue;
            fighting = fighting || any_enemy_in_contact(i);
            volleys = volleys || units[i].volleys_left > 0;
            const int foe = foe_of(i, true);
            close = close || (foe >= 0 && within(i, foe, 50000));
        }
        if (!fighting && !close && lost * 100 >= men * (volleys ? 9 : 5)) {
            sallied[static_cast<int>(side)] = true;
            for (int i = 0; i < n; ++i) {
                if (!mine(i) || attacks(units[i]) || (units[i].traits & kTraitArtillery)) continue;
                send(i, order((units[i].traits & kTraitRanged) ? OrderType::Skirmish : (units[i].traits & kMounted) ? OrderType::Raid : OrderType::Advance));
            }
            return;
        }
    }

    for (int i = 0; i < n; ++i) {
        const Unit& u = units[i];
        if (!mine(i) || u.has_pending || !order_running(i)) continue;
        const bool contact = any_enemy_in_contact(i);
        const int foe = nearest_effective_enemy(i);
        if (foe < 0) return;
        const Unit& e = units[foe];
        if ((u.traits & kTraitRanged) && !(u.traits & (kTraitArtillery | kTraitSkirmisher)) && u.order.type == OrderType::Hold && !contact &&
            !sheltered(i, foe) && within(i, foe, e.speed_mm > u.speed_mm * 5 / 4 ? kSwapGapFastMm : kSwapGapMm) && !any_enemy_in_contact(foe)) {
            bool found = false;
            const Vec2 at = behind_the_line(i, found);
            if (found && center_dist2(at, u.rect.center) > 15000LL * 15000LL) send(i, order(OrderType::Withdraw));
            continue;
        }
        if (!is_foot(u)) continue;
        // A tired line changes places with a fresh one.
        if (contact && !(walled() && side == Side::A) && u.morale_milli > 20000 && u.morale_milli < 32000 && !u.surrounded && u.order.type != OrderType::Withdraw) {
            for (int j = 0; j < n; ++j) {
                const Unit& v = units[j];
                if (j == i || !mine(j) || !is_foot(v) || v.has_pending || v.morale_milli < 50000 || any_enemy_in_contact(j) || !within(i, j, 45000)) continue;
                send(j, order(OrderType::Advance, foe));
                send(i, order(OrderType::Withdraw));
                break;
            }
            continue;
        }
        if (contact || (u.order.type != OrderType::Hold && u.order.type != OrderType::Brace)) continue;
        const bool horse_comes = (e.traits & kMounted) != 0 && !sheltered(i, foe) && within(i, foe, 60000) && faces(u, e);
        if (horse_comes != (u.order.type == OrderType::Brace)) {
            send(i, order(horse_comes ? OrderType::Brace : OrderType::Hold));
            continue;
        }
        if (horse_comes) continue;
        // Help for a neighbour who fights alone.
        for (int j = 0; j < n; ++j) {
            if (j == i || !mine(j) || !any_enemy_in_contact(j) || !within(i, j, 40000)) continue;
            const int his = foe_of(j, false);
            if (his < 0 || sheltered(i, his) || !within(i, his, 60000)) continue;
            int on_him = 0;
            for (int k = 0; k < n; ++k) if (mine(k) && within(k, his, reach())) ++on_him;
            if (on_him >= 2) continue;
            send(i, order(OrderType::Advance, his));
            break;
        }
    }

    if (cheers_left[static_cast<int>(side)] <= 0) return;
    int where = -1, most = 1;
    for (int i = 0; i < n; ++i) {
        if (!mine(i) || !any_enemy_in_contact(i)) continue;
        int weary = 0;
        for (int j = 0; j < n; ++j) if (mine(j) && units[j].morale_milli < 36000 && any_enemy_in_contact(j) && (j == i || within(i, j, 60000))) ++weary;
        if (weary > most) most = weary, where = i;
    }
    if (where >= 0) hearten(side, where);
}

// Once a second: enemies on opposite sides of a regiment take its heart away.
void Battle::Impl::feel_surrounded() {
    const int n = static_cast<int>(units.size());
    std::vector<Vec2> dirs;
    for (int i = 0; i < n; ++i) {
        Unit& u = units[i];
        u.surrounded = false;
        if (!effective(i)) continue;
        dirs.clear();
        for (int j = 0; j < n; ++j) {
            if (units[j].side == u.side || !effective(j) || units[j].climb > 0 || !within(i, j, reach())) continue;
            std::int64_t len = 0;
            dirs.push_back(unit_dir(units[j].rect.center - u.rect.center, len));
        }
        for (std::size_t a = 0; a < dirs.size() && !u.surrounded; ++a) {
            for (std::size_t b = a + 1; b < dirs.size(); ++b) {
                if (dot(dirs[a], dirs[b]) / kDirS <= -420000000LL) u.surrounded = true;  // 115 degrees and more
            }
        }
        if (!u.surrounded) continue;
        if (u.first_surrounded_tick == 0) {
            u.first_surrounded_tick = tick;
            events.push_back(BattleEvent{tick, u.token, "surrounded", "", 0});
        }
        add_morale(u, shaken(u, -1200), "surrounded", "");
    }
}

// Once a second those who run past the enemy lose men, most of all to the horse.
void Battle::Impl::cut_down_the_running() {
    const int n = static_cast<int>(units.size());
    for (int i = 0; i < n; ++i) {
        Unit& u = units[i];
        if (u.status != UnitOutcome::Routed || u.men <= 0) continue;
        if (u.men_at_rout == 0) u.men_at_rout = u.men;
        const std::int32_t safe = u.men_at_rout * 3 / 5;  // the rest get away
        for (int j = 0; j < n && u.men > safe; ++j) {
            Unit& e = units[j];
            if (e.side == u.side || !effective(j) || !within(i, j, reach())) continue;
            const std::int32_t pct = (e.traits & (kTraitCavalry | kTraitDogs)) != 0 ? 4 : 1;
            const std::int32_t loss = std::min(u.men - safe, std::max(1, u.initial_men * pct / 100));
            u.men -= loss;
            e.dealt_micro += static_cast<std::uint64_t>(loss) * 1000000ULL;
        }
    }
}

// Skirmishers: draw back from a slower enemy that comes close, stand and shoot while there is a target.
// Returns true when the regiment is busy with it and does not follow its order this tick.
bool Battle::Impl::skirmish(int i) {
    Unit& u = units[i];
    if (u.volleys_left <= 0 || u.ammo_exhausted) return false;
    const int foe = nearest_effective_enemy(i);
    if (foe < 0) return false;
    const Unit& e = units[foe];
    const std::int64_t gap = rect_gap_mm(u.rect, e.rect);
    const bool safe = sheltered(i, foe);
    if (gap <= reach() && !safe) return false;  // caught: it has to fight
    if (gap < kSkirmishGapMm && !safe && u.speed_mm > e.speed_mm) {
        // Without turning: riders shoot over the shoulder.
        std::int64_t len = 0;
        const Vec2 away = unit_dir(u.rect.center - e.rect.center, len);
        const std::int64_t step = speed_of(u);
        const Vec2 options[3] = {away, Vec2{away.x, 0}, Vec2{0, away.y}};
        for (const Vec2& dir : options) {
            const Vec2 cand{u.rect.center.x + (dir.x * step) / kDirS, u.rect.center.y + (dir.y * step) / kDirS};
            if ((cand.x == u.rect.center.x && cand.y == u.rect.center.y) || !can_place(i, cand)) continue;
            const Vec2 prev = u.rect.center;
            u.rect.center = cand;
            u.moved = true;
            record_breakthroughs(i, prev);
            break;
        }
        return true;
    }
    return u.fire_target >= 0 && effective(u.fire_target);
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

std::int64_t Battle::Impl::melee_attack(const Unit& u, const Unit& t, std::int64_t pos_milli) const {
    std::int64_t atk = u.attack_milli;
    const bool shields = t.order.type == OrderType::Brace && pos_milli == 1000;
    if (u.order.type == OrderType::Brace) atk = atk * 80 / 100;
    if ((u.traits & kTraitSpearmen) && (t.traits & kTraitCavalry)) {
        atk = (atk * 1500) / 1000;  // spearmen holding front get x1.5 attack vs cavalry
    }
    const bool wall = pos_milli == 1000 && (t.traits & (kTraitPike | kTraitSpearmen)) != 0;  // runs into spears
    if (u.charge_pct + u.impetus > 0 && u.charge_until > tick && !shields && !(wall && (u.traits & (kTraitCavalry | kTraitChariot)))) {
        atk += atk * (u.charge_pct + u.impetus) * (u.charge_until - tick) / (100 * kChargeTicks);
    }
    if (shields) atk = atk * 78 / 100;
    if ((u.traits & kTraitPike) && faces(u, t)) atk = atk * 130 / 100;
    if (t.traits & kTraitPike) atk = pos_milli == 1000 ? atk * 65 / 100 : atk * 125 / 100;
    if ((t.traits & kTraitElephant) && (u.traits & kTraitCavalry)) atk = atk * 65 / 100;
    const bool rides_down = (u.traits & (kTraitChariot | kTraitDogs)) != 0 || ((u.traits & kTraitCavalry) && u.charge_pct > 0);
    if (rides_down && (t.traits & kTraitRanged)) atk = atk * 150 / 100;
    if ((u.traits & kTraitChariot) && wall) atk = atk * 60 / 100;
    // Few can fight from the ladders, and they are struck from above; from a tower the whole front steps over.
    if (u.climb > 0 && !u.siege_tower) atk = atk * (35 + 65 * static_cast<std::int64_t>(u.climb) / kClimbDone) / 100;
    if (t.climb > 0 && !t.siege_tower) atk = atk * (125 - 25 * static_cast<std::int64_t>(t.climb) / kClimbDone) / 100;
    return atk;
}

bool Battle::Impl::guarded(int i) const {
    for (int j = 0; j < static_cast<int>(units.size()); ++j) {
        if (j == i || units[j].side != units[i].side || !(units[j].traits & kTraitGuard) || !effective(j)) continue;
        if (within(i, j, kGuardRadiusMm)) return true;
    }
    return false;
}

// Once a second the heavier side of a melee gains ground, up to a metre.
void Battle::Impl::push_back() {
    const int n = static_cast<int>(units.size());
    std::vector<Vec2> shift(units.size(), Vec2{0, 0});
    auto weight = [&](const Unit& u) {
        std::int64_t w = static_cast<std::int64_t>(u.men) * u.mass * (200000 - clamp_i64(u.fatigue_milli, 0, 100000)) / 200000;
        if (u.ranks != Ranks::Normal) w = u.ranks == Ranks::Deep ? w * 3 / 2 : w * 4 / 5;
        if (u.order.type == OrderType::Brace) w = w * 13 / 10;
        if (u.climb > 0) w = w * u.climb / kClimbDone;
        return u.charge_until > tick ? w * 3 / 2 : w;
    };
    for (int i = 0; i < n; ++i) {
        const Unit& u = units[i];
        if (u.mass <= 0 || !effective(i) || u.climb > 0) continue;
        std::int64_t against = 0, strongest = 0;
        int by = -1;
        for (int j = 0; j < n; ++j) {
            const Unit& e = units[j];
            if (e.side == u.side || e.mass <= 0 || !effective(j) || !within(i, j, reach())) continue;
            if (!faces(e, u)) continue;
            const std::int64_t w = weight(e);
            against += w;
            if (w > strongest) strongest = w, by = j;
        }
        const std::int64_t own = std::max<std::int64_t>(1, weight(u));
        if (by < 0 || against * 100 < own * 130) continue;
        std::int64_t len = 0;
        const Vec2 dir = unit_dir(u.rect.center - units[by].rect.center, len);
        const std::int64_t step = std::min<std::int64_t>(1000, 1000 * (against - own) / own);
        shift[static_cast<std::size_t>(i)] = Vec2{(dir.x * step) / kDirS, (dir.y * step) / kDirS};
    }
    for (int i = 0; i < n; ++i) {
        const Vec2 s = shift[static_cast<std::size_t>(i)];
        if (s.x == 0 && s.y == 0) continue;
        Unit& u = units[i];
        u.pushed = true;
        add_morale(u, shaken(u, -300), "pushed", "");
        const Vec2 cand{u.rect.center.x + s.x, u.rect.center.y + s.y};
        if (!can_place(i, cand)) continue;
        const Vec2 prev = u.rect.center;
        u.rect.center = cand;
        record_breakthroughs(i, prev);
    }
}

// Maddened elephants run through everybody around them.
void Battle::Impl::trample(int i) {
    for (int j = 0; j < static_cast<int>(units.size()); ++j) {
        if (j == i || !effective(j) || !within(i, j, kAllyRoutRadiusMm)) continue;
        units[j].pending_damage_micro += 6000000ULL;
        add_morale(units[j], shaken(units[j], -7000), "trampled", token_text(units[i].token));
    }
    events.push_back(BattleEvent{tick, units[i].token, "trample", "", 0});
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
        if (u.riding) continue;  // on its way past the enemy
        engaged.clear();
        std::int64_t sum_share = 0;
        for (int j = 0; j < static_cast<int>(units.size()); ++j) {
            if (j == i) continue;
            const Unit& tj = units[j];
            if (tj.side == u.side || tj.status != UnitOutcome::Active) continue;
            if (!within(i, j, reach())) continue;
            const std::int64_t share = lateral_share_bp(u.rect, tj.rect);
            if (share <= 0) continue;
            const std::int64_t pos = position_multiplier_milli(u.rect, tj.rect);
            engaged.push_back(Engaged{j, share, pos});
            sum_share += share;
        }
        if (engaged.empty()) continue;
        u.fought = true;
        if (u.charge_pct + u.impetus > 0) {
            if (u.run_mm >= kChargeRunMm) {
                u.charge_until = tick + kChargeTicks;
                if (spec.extended) {  // the shock itself: from the side or from behind it shakes the bravest
                    for (const Engaged& e : engaged) {
                        Unit& t = units[e.j];
                        const bool stopped = e.pos_milli == 1000 && ((t.traits & (kTraitPike | kTraitSpearmen)) != 0 || t.order.type == OrderType::Brace);
                        if (!stopped) {  // the first moment of the impact
                            const std::uint64_t micro = static_cast<std::uint64_t>(u.men) * static_cast<std::uint64_t>(u.charge_pct + u.impetus) * static_cast<std::uint64_t>(e.pos_milli);
                            t.pending_damage_micro += micro;
                            u.dealt_micro += micro;
                            // Weight and speed throw him back, up to six metres.
                            const std::int64_t blow = static_cast<std::int64_t>(u.men) * std::max(1, u.mass) * (100 + 2 * (u.charge_pct + u.impetus)) / 100;
                            const std::int64_t stand = std::max<std::int64_t>(1, static_cast<std::int64_t>(t.men) * std::max(1, t.mass)) * (t.ranks == Ranks::Deep ? 3 : 2) / 2;
                            std::int64_t far = 0;
                            t.recoil_dir = unit_dir(t.rect.center - u.rect.center, far);
                            t.recoil_mm = std::min<std::int64_t>(6000, 3000 * blow / stand);
                        }
                        events.push_back(BattleEvent{tick, u.token, "clash", token_text(t.token), stopped ? 0 : 1});
                        if (e.pos_milli == 1000) continue;
                        const std::int64_t shock = std::min<std::int64_t>(12000, 100 * (u.charge_pct + u.impetus)) * (e.pos_milli == 1600 ? 3 : 2) / 3;
                        add_morale(t, shaken(t, -shock), "charged", token_text(u.token));
                        if (shock >= 4000) events.push_back(BattleEvent{tick, u.token, "charge_home", token_text(t.token), e.pos_milli == 1600 ? 2 : 1});
                    }
                }
            }
            u.run_mm = 0;
        }
        for (const Engaged& e : engaged) {
            Unit& t = units[e.j];
            std::int64_t share = sum_share > 10000 ? (e.share_bp * 10000) / sum_share : e.share_bp;
            // The part of a wide front that meets nobody laps round the enemy with half of its men.
            if (u.ranks == Ranks::Wide) {
                if (sum_share < 10000) share += (10000 - sum_share) / 2 * e.share_bp / sum_share;
                share = share * 7 / 5;
            } else if (u.ranks == Ranks::Deep) {
                share = share * 7 / 10;
            }
            if (share <= 0) continue;
            const std::int64_t atk = melee_attack(u, t, e.pos_milli);
            std::uint64_t micro = melee_damage_micro(u.men, atk, defence_against(t, u.pierce_milli), e.pos_milli, u.fatigue_milli, share);
            // Foot cannot do much to horse that rides past or away.
            const bool gone = t.riding && (t.traits & kMounted) != 0 && (u.traits & kMounted) == 0;
            if (gone) micro /= 3;
            if (micro > 0) {
                t.pending_damage_micro += micro;
                u.dealt_micro += micro;
                if (e.pos_milli == 1300 && !gone) t.pending_flank = true;
                if (e.pos_milli == 1600 && !gone) t.pending_rear = true;
            }
        }
    }

    // Ranged volleys: readiness is checked every 100 ticks (5 s interval in the base set).
    if (tick % 100 == 0) {
        for (int i = 0; i < static_cast<int>(units.size()); ++i) {
            Unit& u = units[i];
            if (u.status != UnitOutcome::Active || u.men <= 0) continue;
            if ((u.traits & kTraitRanged) == 0 || u.volleys_left <= 0 || u.ammo_exhausted) continue;
            if (!shoots_now(u) || tick <= u.order.delay_ticks) continue;
            if (spec.extended && u.moved && !(u.traits & kTraitSkirmisher)) continue;
            if (tick < u.next_volley_tick) continue;
            if (u.aim >= 0) {
                if (u.moved || broken(u.aim)) continue;
                const std::int64_t dy = wall().y_mm - u.rect.center.y, dx = section_x(u.aim) - u.rect.center.x;
                if (dx * dx + dy * dy > u.volley.range_mm * u.volley.range_mm) continue;
                const std::int64_t blow = u.men * u.volley.power_milli / 1000;
                if (u.aim == kGateSection) gate_left -= blow * wall().gate_hp / std::max<std::int64_t>(1, wall().section_hp);
                else section_left[u.aim] -= blow;
                events.push_back(BattleEvent{tick, u.token, "wall_hit", "", u.aim});
                if (broken(u.aim)) collapse(u.aim);
                u.volleys_left -= 1;
                u.volleys_fired += 1;
                u.shot_at = -1;
                u.next_volley_tick = tick + u.volley.interval_ticks;
                u.fought = true;
                if (u.volleys_left <= 0) exhaust_ammo(i);
                continue;
            }
            if (u.fire_target < 0) continue;
            Unit& t = units[u.fire_target];
            if (t.status != UnitOutcome::Active) continue;
            if (any_enemy_in_contact(i)) continue;  // in contact marksmen fight in melee
            if (center_dist2(u.rect.center, t.rect.center) > range_of(u) * range_of(u)) continue;
            const bool open = (u.traits & kTraitArtillery) || (walled() && u.place == Place::OnWall) || los_clear(i, u.fire_target);
            if (!open && !spec.extended) continue;
            std::int64_t power = u.volley.power_milli;
            if (!open) power = power * 3 / 5;  // over the heads of its own, by guess
            if (walled() && u.place == Place::Outside && t.place != Place::Outside) power = power * (t.place == Place::OnWall ? 55 : 35) / 100;  // battlements
            power = u.burning ? power * 7 / 10 : power * covered(t) / 100;
            if (t.ranks != Ranks::Normal) power = t.ranks == Ranks::Deep ? power * 5 / 4 : power * 4 / 5;
            if ((u.traits & kTraitArtillery) && (t.formation != Formation::Line || (t.traits & (kTraitPike | kTraitElephant)))) power = power * 3 / 2;
            if (t.order.type == OrderType::Brace) power = power * 13 / 20;
            const std::uint64_t micro = volley_damage_micro(u.men, power, defence_against(t, u.pierce_milli), u.fatigue_milli);
            t.pending_damage_micro += micro;
            u.dealt_micro += micro;
            if (t.traits & kTraitElephant) add_morale(t, -1500, "missiles", token_text(u.token));
            if (u.burning) add_morale(t, -((sally() ? 1500 : 1000) + ((t.traits & (kMounted | kTraitElephant | kTraitDogs)) ? 1500 : 0)), "fire", token_text(u.token));
            u.shot_at = u.fire_target;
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
        if (u.fought) u.fatigue_milli += 5000 / u.stamina;        // fighting: +1 per second
        else if (u.moved) u.fatigue_milli += (u.order.type == OrderType::Charge ? 9000 : u.order.run ? 5000 : 1500) / u.stamina;  // marching: +0.3 per second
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
            add_morale(t, shaken(t, -10000), "flank_hit", "");
        }
        if (t.pending_rear && !t.rear_hit_taken) {
            t.rear_hit_taken = true;
            t.first_rear_tick = tick;
            add_morale(t, shaken(t, -20000), "rear_hit", "");
        }
        // By the extended rules men struck from the side or from behind go on losing heart.
        if (spec.extended && t.pending_rear) add_morale(t, shaken(t, -1500), "rear", "");
        else if (spec.extended && t.pending_flank) add_morale(t, shaken(t, -700), "flank", "");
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
            if (!within(a, rec.routed, kAllyRoutRadiusMm)) continue;
            ally_shock_done.insert(std::make_pair(rec.routed, a));
            add_morale(al, shaken(al, (r.traits & kTraitGuard) ? -14000 : -8000), "ally_routed", token_text(r.token));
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
        std::int64_t breaks_at = (u.traits & kTraitElephant) ? 30000 : 15000;
        if (u.morale_milli <= breaks_at && guarded(i)) breaks_at -= 7000;
        if (u.morale_milli <= breaks_at) {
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
            if (u.traits & kTraitElephant) trample(i);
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
        const char* cause = "timer";
        if (chosen < 0 && !by_timer) {
            // Its own conditions: the watched regiment is in trouble, or an enemy has come close.
            Vec2 at = u.rect.center;
            if (u.watch_index >= 0) {
                const Unit& w = units[u.watch_index];
                if (w.status != UnitOutcome::Active || w.surrounded || w.morale_milli < 40000) u.reserve_free = true, at = w.rect.center, cause = "ally";
            }
            const int foe = nearest_effective_enemy(i);
            if (!u.reserve_free && u.order.reserve.near_mm > 0 && foe >= 0 && within(i, foe, u.order.reserve.near_mm)) {
                u.reserve_free = true, cause = "near";
            }
            if (!u.reserve_free) continue;
            for (int j = 0; j < static_cast<int>(units.size()); ++j) {
                if (units[j].side == u.side || !effective(j)) continue;
                const std::int64_t d2 = center_dist2(at, units[j].rect.center);
                if (d2 < best_d2) best_d2 = d2, chosen = j;
            }
        }

        u.reserve_activated = true;
        u.reserve_activation_tick = tick;
        u.reserve_chase_index = chosen;
        u.target_index = chosen;
        events.push_back(BattleEvent{tick, u.token, "reserve_activated",
                                     u.reserve_free ? std::string(cause) : chosen >= 0 ? "breakthrough:" + token_text(units[chosen].token) : std::string("timer"),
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
    if (sally()) {
        bool out = tick <= 600;
        for (int i = 0; i < static_cast<int>(units.size()); ++i) out = out || (units[i].side == Side::B && effective(i) && (units[i].place == Place::Outside || units[i].place == Place::Gateway));
        if (square_ticks >= kFireTicks || !out || tick >= spec.max_ticks) {
            finished = true;
            winner = square_ticks >= kFireTicks ? 1 : 0;
            end_reason = winner == 1 ? BattleEndReason::EnginesBurnt : BattleEndReason::SallyOver;
        }
        return;
    }
    if (square_ticks >= kSquareTicks) {
        finished = true;
        winner = 0;
        end_reason = BattleEndReason::CityTaken;
        return;
    }
    if (tick >= spec.max_ticks) {
        finished = true;
        if (spec.defender_side == 0 || spec.defender_side == 1) {
            winner = spec.defender_side;
            end_reason = BattleEndReason::TimeoutDefender;
            std::int64_t standing[2] = {0, 0};
            for (const Unit& u : units) {
                if (u.status == UnitOutcome::Active) standing[static_cast<int>(u.side)] += u.men;
            }
            if (spec.extended && !walled() && standing[1 - winner] * 2 >= standing[winner] * 3) {
                winner = 1 - winner;
                end_reason = BattleEndReason::TimeoutAttacker;
            }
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
        o.kills = static_cast<std::int32_t>(u.dealt_micro / 1000000ULL);
        o.first_surrounded_tick = u.first_surrounded_tick;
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
    if (walled()) {
        h.update_i64(gate_left);
        for (std::int64_t left : section_left) h.update_i64(left);
        h.update_u32(static_cast<std::uint32_t>(square_ticks));
        for (const Unit& u : units) {
            h.update_u32(static_cast<std::uint32_t>(u.place));
            h.update_u32(static_cast<std::uint32_t>(u.climb));
            h.update_i64(u.way);
        }
    }
    r.checksum = h.value();
    cache = std::move(r);
}

void Battle::Impl::step() {
    if (finished) return;
    ++tick;
    for (Unit& u : units) {
        u.moved = false;
        u.backing = false;
        u.fought = false;
        if (tick % kTicksPerSecond == 1) u.pushed = false;
    }

    // 1. Delayed orders become active implicitly through tick > delay (checked in steps below).
    if (spec.extended) deliver_orders();
    // 2. Target selection every 0.5 s.
    if (tick == 1 || tick % 10 == 0) select_targets();
    // 3. Movement, rotation, breakthrough recording.
    move_units();
    for (Unit& u : units) {
        if (u.charge_pct + u.impetus > 0 && u.moved) u.run_mm += u.speed_mm;
        else if (u.charge_pct + u.impetus > 0 && !u.fought && tick % kTicksPerSecond == 0) u.run_mm = 0;  // stood still: no run
    }
    // 4. Fatigue and losses (damage is applied simultaneously once per second).
    accumulate_combat();
    if (spec.extended) recoil();
    if (walled()) {
        if (tick % 100 == 50) shoot_from_towers();
        settle_places();
        if (sally()) set_fire();
        else hold_square();
    }
    update_fatigue();
    if (tick % kTicksPerSecond == 0) {
        apply_damage();
        push_back();
        if (spec.extended) {
            feel_surrounded();
            cut_down_the_running();
            for (Unit& u : units) {
                if (u.broke_in || u.status != UnitOutcome::Active) continue;
                const std::int64_t zone = spec.field.deployment_depth_mm;
                if (u.side == Side::A ? u.rect.center.y > spec.field.height_mm - zone : u.rect.center.y < zone) {
                    u.broke_in = true;
                    events.push_back(BattleEvent{tick, u.token, "broke_in", "", 0});
                }
            }
        }
    }
    // 5. Ally-rout influence (from the previous tick), rout checks, reserve activation at end of tick.
    apply_ally_rout_shocks();
    check_routs();
    activate_reserves();
    if (spec.extended && tick % 40 == 20) {
        for (int s = 0; s < 2; ++s) {
            if (spec.led_sides & (1u << s)) lead(static_cast<Side>(s));
        }
    }
    // 6. Victory / time-out.
    check_end();
    cache_stale = true;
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
    const WallSpec& wall = spec.field.wall;
    if (wall.enabled && (!spec.extended || spec.defender_side != 1 || !spec.field.rivers.empty() || wall.half_thickness_mm < 3000 || wall.half_thickness_mm > 10000 ||
                         wall.y_mm - 40000 < spec.field.deployment_depth_mm || wall.square_y_mm < wall.y_mm + 20000 || wall.square_y_mm > spec.field.height_mm - 10000 ||
                         wall.gate_hp <= 0 || wall.gate_hp > 100000000 || wall.section_hp <= 0 || wall.section_hp > 100000000 ||
                         wall.tower_power_milli < 0 || wall.tower_power_milli > kMaxStatMilli ||
                         (wall.sally && (wall.ram || wall.ladders || wall.camp_y_mm < 20000 || wall.camp_y_mm > spec.field.deployment_depth_mm)))) {
        return fail(ErrorCode::ValidationFailed, "/field/wall", "invalid_wall", "");
    }
    if (spec.max_ticks <= 0 || spec.max_ticks > (wall.enabled ? kMaxAssaultTicks : kMaxTicks)) {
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
        if (r.armour_milli < 0 || r.armour_milli > kMaxStatMilli || r.pierce_milli < 0 || r.pierce_milli > kMaxStatMilli ||
            r.charge_pct < 0 || r.charge_pct > 1000 || r.mass < 0 || r.mass > 10000 || r.discipline < 0 || r.discipline > 100 ||
            r.stamina < 25 || r.stamina > 400 || r.agility < 25 || r.agility > 400) {
            return fail(ErrorCode::ValidationFailed, ptr, "invalid_stats", "armour, charge, mass, discipline, stamina and agility out of range");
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
            if (!valid_formation(rp.formation) || !valid_order_type(rp.order.type, spec.extended) || static_cast<std::uint8_t>(rp.ranks) > 2) {
                return fail(ErrorCode::ValidationFailed, ptr, "invalid_enum", "formation or order");
            }
            if (!suits(rp.order.type, spec.regiments[idx].traits)) {
                return fail(ErrorCode::ValidationFailed, ptr + "/order", "order_not_for_this_arm", to_string(rp.order.type));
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
            if (o.reserve.near_mm < 0 || o.reserve.near_mm > kMaxFieldMm) {
                return fail(ErrorCode::ValidationFailed, ptr + "/reserve/near_mm", "invalid_reserve_distance", "");
            }
            if (o.reserve.watch_token != 0) {
                auto it = token_index.find(o.reserve.watch_token);
                if (it == token_index.end() || it->second == static_cast<int>(i) || spec.regiments[it->second].side != spec.regiments[i].side) {
                    return fail(ErrorCode::ValidationFailed, ptr + "/reserve/watch_token", "invalid_reserve_watch", std::to_string(o.reserve.watch_token));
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
    impl->cheers_left[0] = spec.extended ? spec.cheers[0] : 0;
    impl->cheers_left[1] = spec.extended ? spec.cheers[1] : 0;
    impl->token_index = token_index;
    impl->units.resize(spec.regiments.size());
    impl->gate_left = wall.gate_hp;
    for (std::int64_t& left : impl->section_left) left = wall.section_hp;

    // Placement validation and unit initialisation.
    for (std::size_t i = 0; i < spec.regiments.size(); ++i) {
        const RegimentSpec& rs = spec.regiments[i];
        const RegimentPlan& rp = *by_index[i];
        const FormationExtent ext = formation_extent(rp.formation, rp.ranks);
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
        } else if (wall.enabled) {  // the whole city, and the wall itself for those who can climb it; in a sally the ground before it
            const bool before = wall.sally && y0 >= kSallyFromMm && y1 <= wall.y_mm - wall.half_thickness_mm - 500;
            if (!before && rect.center.y < (climbs(rs.traits) ? wall.y_mm : wall.y_mm + wall.half_thickness_mm + ey)) {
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
            if (overlaps(rect, impl->units[j].rect)) {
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
        u.armour_milli = rs.armour_milli;
        u.pierce_milli = rs.pierce_milli;
        u.charge_pct = rs.charge_pct;
        u.mass = rs.mass;
        u.discipline = rs.discipline;
        u.stamina = rs.stamina;
        u.agility = rs.agility;
        u.formation = rp.formation;
        u.drawn = rp.formation;
        u.ranks = rp.ranks;
        u.rect = rect;
        u.order = rp.order;
        u.siege_tower = wall.enabled && rs.siege_tower && rs.side == Side::A && climbs(rs.traits);
        if (wall.enabled && rs.side == Side::B) u.place = y1 < wall.y_mm - wall.half_thickness_mm ? Place::Outside : rect.center.y <= wall.y_mm + wall.half_thickness_mm ? Place::OnWall : Place::Inside;
        u.wakes_at = rs.wakes_at_ticks;
        impl->aim_engines(u);
        u.morale_milli = clamp_i64(rs.start_morale_milli, 25000, 100000);  // clamp 25..100 only once at init
        u.fatigue_milli = 0;
        u.volleys_left = rs.volley.enabled ? rs.volley.volleys : 0;
        u.focus_index = rp.order.focus_token != 0 ? token_index[rp.order.focus_token] : -1;
        u.screen_index = rp.order.type == OrderType::Screen ? token_index[rp.order.screen_token] : -1;
        u.watch_index = rp.order.type == OrderType::Reserve && rp.order.reserve.watch_token != 0 ? token_index[rp.order.reserve.watch_token] : -1;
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

Status Battle::check(const BattleCommand& c) const { return impl_->check(c); }

Status Battle::command(const BattleCommand& c) {
    Status st = impl_->check(c);
    if (st.ok()) {
        const int i = impl_->token_index.at(c.token);
        impl_->send(i, c.order, c.ranks);
        impl_->units[i].pending_withdraw = c.order.type == OrderType::Withdraw;
    }
    return st;
}

Status Battle::cheer(Side side, std::uint64_t token) {
    Impl& s = *impl_;
    auto it = s.token_index.find(token);
    if (s.finished || it == s.token_index.end() || s.units[it->second].side != side || !s.effective(it->second)) {
        return Status::err(make_error(ErrorCode::InvalidReference, "token", "regiment_out_of_battle", std::to_string(token)));
    }
    if (s.cheers_left[static_cast<int>(side)] <= 0) return Status::err(make_error(ErrorCode::ValidationFailed, "cheer", "no_cheers_left", ""));
    s.hearten(side, it->second);
    return Status::success();
}

Status Battle::burn_arrows(Side side, std::uint64_t token, bool on) {
    Impl& s = *impl_;
    auto it = s.token_index.find(token);
    if (!s.spec.extended || s.finished || it == s.token_index.end() || s.units[it->second].side != side || !s.effective(it->second)) {
        return Status::err(make_error(ErrorCode::InvalidReference, "token", "regiment_out_of_battle", std::to_string(token)));
    }
    Unit& u = s.units[it->second];
    if (!u.volley.fire) return Status::err(make_error(ErrorCode::ValidationFailed, "flame", "order_not_for_this_arm", ""));
    s.light(u, on);
    return Status::success();
}

Status Battle::let_general_lead(Side side, bool on) {
    if (!impl_->spec.extended || impl_->finished) return Status::err(make_error(ErrorCode::ValidationFailed, "battle", "no_orders_now", ""));
    const std::uint32_t bit = 1u << static_cast<int>(side);
    impl_->spec.led_sides = on ? impl_->spec.led_sides | bit : impl_->spec.led_sides & ~bit;
    return Status::success();
}

bool Battle::led_by_general(Side side) const { return (impl_->spec.led_sides >> static_cast<int>(side)) & 1u; }

std::int32_t Battle::cheers_left(Side side) const { return impl_->cheers_left[static_cast<int>(side)]; }

OrderView Battle::order_view(std::size_t index) const {
    const Unit& u = impl_->units[index];
    const OrderSpec& o = u.has_pending ? u.pending : u.order;
    OrderView v;
    v.token = u.token;
    v.type = o.type;
    v.on_the_way = u.has_pending;
    v.ranks = u.has_pending && u.pending_ranks >= 0 ? static_cast<Ranks>(u.pending_ranks) : u.ranks;
    v.focus_token = o.type == OrderType::Screen ? o.screen_token : o.focus_token;
    const std::size_t passed = u.has_pending ? 0 : static_cast<std::size_t>(u.waypoint_index);
    for (std::size_t k = passed; k < o.waypoints.size(); ++k) v.waypoints.push_back(o.waypoints[k]);
    if (!u.has_pending && u.has_goal) v.waypoints.push_back(u.goal);
    v.volleys_left = u.volleys_left;
    v.fatigue_milli = u.fatigue_milli;
    v.face_mdeg = o.face_mdeg;
    v.run = o.run;
    v.can_burn = u.volley.fire && u.volleys_left > 0;
    v.burning = u.burning;
    return v;
}

void Battle::run() {
    if (!impl_) return;
    while (!impl_->finished) impl_->step();
}

const BattleResult& Battle::result() const {
    if (impl_->cache_stale) {
        impl_->refresh_cache();
        impl_->cache_stale = false;
    }
    return impl_->cache;
}

void Battle::write_frame(Frame& out) const {
    out.tick = impl_->tick;
    out.finished = impl_->finished;
    out.items.clear();
    std::vector<std::uint32_t> place(impl_->units.size(), 0);
    std::uint32_t shown = 0;
    for (std::size_t i = 0; i < impl_->units.size(); ++i) {
        const UnitOutcome st = impl_->units[i].status;
        if (st != UnitOutcome::Destroyed && st != UnitOutcome::Escaped) place[i] = ++shown;
    }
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
        it.flags = (impl_->any_enemy_in_contact(i) ? 1u : 0u) | (u.moved ? 2u : 0u) |
                   (u.charge_until > impl_->tick ? 4u : 0u) | (u.pushed ? 8u : 0u) | (u.surrounded ? 16u : 0u) |
                   (!impl_->order_running(i) || (u.order.type == OrderType::Reserve && !u.reserve_activated) ? 32u : 0u) |
                   (u.has_pending ? 64u : 0u) | (u.order.type == OrderType::Brace ? 128u : 0u) |
                   (u.backing ? 256u : 0u);
        if (impl_->walled() && u.status == UnitOutcome::Active) {
            it.flags |= (u.place == Place::OnWall ? 512u : 0u) | (u.climb > 0 ? 1024u : 0u) | (u.batters ? 2048u : 0u) | (u.siege_tower ? 4096u : 0u) | (u.place == Place::Gateway ? 8192u : 0u);
        }
        it.flags |= (u.burning ? 16384u : 0u) | (static_cast<std::uint32_t>(u.volleys_fired & 15) << 16);
        if (u.shot_at >= 0 && place[u.shot_at] < 256) it.flags |= place[u.shot_at] << 20;
        it.ranks = u.ranks;
        out.items.push_back(it);
    }
    out.wall = WallFrame{};
    out.wall.enabled = impl_->walled();
    if (out.wall.enabled) {
        const WallSpec& w = impl_->wall();
        for (int k = 0; k < kWallSections; ++k) {
            const std::int64_t left = k == kGateSection ? impl_->gate_left : impl_->section_left[k];
            const std::int64_t all = k == kGateSection ? w.gate_hp : w.section_hp;
            out.wall.sections[k] = left <= 0 ? 0 : static_cast<std::int32_t>(std::max<std::int64_t>(1, left * 100 / all));
        }
        out.wall.square = impl_->square_ticks * 100 / (w.sally ? kFireTicks : kSquareTicks);
        out.wall.sally = w.sally;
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
        case BattleEndReason::TimeoutAttacker: return "timeout_attacker";
        case BattleEndReason::CityTaken: return "city_taken";
        case BattleEndReason::EnginesBurnt: return "engines_burnt";
        case BattleEndReason::SallyOver: return "sally_over";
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
        case OrderType::Move: return "move";
        case OrderType::Withdraw: return "withdraw";
        case OrderType::Skirmish: return "skirmish";
        case OrderType::Raid: return "raid";
        case OrderType::Charge: return "charge";
        case OrderType::Brace: return "brace";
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
