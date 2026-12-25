#pragma once
// TacticsCore public contract (architecture §7): autonomous real-time battle.
// The engine is game-agnostic: regiments carry opaque external tokens, no
// economy, camera or catalog state is visible here.

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "foundation/result.hpp"
#include "math/geometry.hpp"

namespace sim::tactics {

using foundation::ErrorCode;
using foundation::Result;
using foundation::Status;

constexpr std::int32_t kTickMs = 50;
constexpr std::int32_t kTicksPerSecond = 20;
constexpr std::int32_t kMaxTicks = 4800;  // 240 s
constexpr std::int32_t kMaxAssaultTicks = 7200;  // 360 s for a battle at a city wall
constexpr std::int32_t kMaxRegimentsPerSide = 12;
constexpr std::uint32_t kTacticsRulesVersion = 1;

constexpr std::int64_t kContactRangeMm = 10000;   // contact radius 10 m
constexpr std::int64_t kTouchMm = 2000;           // extended rules: man to man, shields touch
constexpr std::int64_t kRushMm = 25000;           // extended rules: the last run before the clash
constexpr std::int64_t kHoldPursuitLimitMm = 15000;
constexpr std::int64_t kScreenDistanceMm = 15000; // 15 m behind the covered regiment
constexpr std::int64_t kAllyRoutRadiusMm = 30000; // 30 m
constexpr std::int64_t kChargeRunMm = 20000;      // run needed before a charge
constexpr std::int32_t kChargeTicks = 160;        // 8 s
constexpr std::int64_t kSkirmishGapMm = 28000;    // skirmishers keep this far from the enemy
constexpr std::int64_t kGuardRadiusMm = 45000;

enum class Side : std::uint8_t { A = 0, B = 1 };

enum class Formation : std::uint8_t { Line = 0, Column = 1, Phalanx = 2 };

// How deep the men stand: Wide laps round the enemy's flanks and strikes with more men, Deep pushes
// harder and bears shocks better but fights on a narrow front.
enum class Ranks : std::uint8_t { Normal = 0, Wide = 1, Deep = 2 };

struct FormationExtent {
    std::int64_t half_w = 20000;
    std::int64_t half_d = 4000;
};

// Line 40x8 m, column 16x20 m, phalanx 36x10 m (GDD §11); Wide takes 7/5 of the front, Deep 7/10.
FormationExtent formation_extent(Formation f, Ranks ranks = Ranks::Normal);

// Trait flags used by the prototype rules. They describe behaviour, not unit names.
enum TraitFlags : std::uint32_t {
    kTraitSpearmen = 1u << 0,
    kTraitCavalry = 1u << 1,
    kTraitRanged = 1u << 2,
    // Roman swordsmen: +8 morale once on the first reserve activation.
    kTraitRomanReserveMorale = 1u << 3,
    // Samnite infantry keeps its speed on hills (no hills in the reference field).
    kTraitSamniteHillSpeed = 1u << 4,
    // Dense front of long pikes: hard to beat from the front, helpless from the flank.
    kTraitPike = 1u << 5,
    // Shoots on any order, also on the move, and draws back from a slower enemy while it has missiles.
    kTraitSkirmisher = 1u << 6,
    // Frightens horses; breaks early and then tramples friend and foe around.
    kTraitElephant = 1u << 7,
    // Rides down marksmen, stops at spears.
    kTraitChariot = 1u << 8,
    kTraitDogs = 1u << 9,
    // Bodyguards: regiments nearby stand longer; their rout is a heavier blow.
    kTraitGuard = 1u << 10,
    // Shoots over the heads of its own; deadly to dense formations.
    kTraitArtillery = 1u << 11,
};

struct Ford {
    std::int64_t x_min_mm = 0;
    std::int64_t x_max_mm = 0;
};

struct RiverBarrier {
    std::int64_t y_mm = 0;
    std::int64_t half_thickness_mm = 500;
    std::vector<Ford> fords;

    // A rectangle blocks the river unless it crosses inside a single ford.
    bool allows(const math::Rect& r) const;
};

// A city to storm (extended rules only). Side B holds it: the wall runs across the whole field with a gate in
// the middle section, a square lies behind it. The wall is no obstacle for missiles, only a cover.
constexpr int kWallSections = 5;
constexpr int kGateSection = 2;
constexpr std::int64_t kGateHalfMm = 13000;      // a column of 16 m passes
constexpr std::int32_t kSquareTicks = 600;       // the square held for 30 s: the city is taken
constexpr std::int32_t kFireTicks = 300;         // a sally: 15 s of a regiment that nobody disturbs burn the engines
constexpr std::int32_t kSallyTicks = 4800;       // 240 s: then the whole camp is under arms
constexpr std::int64_t kSallyFromMm = 105000;    // side B may stand this far out when a sally begins
struct WallSpec {
    bool enabled = false;
    std::int64_t y_mm = 160000;
    std::int64_t half_thickness_mm = 4000;       // a regiment in line fits on it
    std::int64_t gate_hp = 0;                    // work of the ram: men * 10 a tick, of bare hands a tenth of it
    std::int64_t section_hp = 0;                 // men * shot power of the engines
    bool ram = false;
    bool ladders = false;
    std::int64_t tower_power_milli = 0;          // archers in the towers of the city
    std::int64_t square_y_mm = 208000;
    // A sally: side B comes out to burn the engines of the besiegers, who can neither climb nor break the gate.
    // It wins with the fire set; side A when the time is over or everybody is back behind the wall.
    bool sally = false;
    std::int64_t camp_y_mm = 50000;
};

struct FieldSpec {
    std::int64_t width_mm = 360000;
    std::int64_t height_mm = 240000;
    std::int64_t deployment_depth_mm = 60000;
    std::vector<RiverBarrier> rivers;
    WallSpec wall;
};

struct VolleySpec {
    bool enabled = false;
    std::int64_t range_mm = 0;
    std::int64_t power_milli = 0;  // shot power, thousandths (7 -> 7000)
    std::int32_t volleys = 0;
    std::int32_t interval_ticks = 100;  // 5 s
    bool fire = false;  // extended rules: bowmen who can shoot burning arrows when told to
};

struct RegimentSpec {
    std::uint64_t token = 0;  // opaque external token
    Side side = Side::A;
    std::int32_t men = 0;
    std::int64_t attack_milli = 0;
    std::int64_t defense_milli = 0;
    // Morale before battle modifiers, thousandths. Clamped to 25..100 once at init.
    std::int64_t start_morale_milli = 0;
    std::int64_t speed_mm_per_tick = 0;
    std::uint32_t traits = 0;
    VolleySpec volley;
    // Extended qualities. The defaults are neutral: a battle that does not set them is fought by the
    // rules of the reference set.
    std::int64_t armour_milli = 0;    // added to the defence, less the attacker's piercing
    std::int64_t pierce_milli = 0;
    std::int32_t charge_pct = 0;      // extra attack at the first impact after a run, fades in 8 s
    std::int32_t mass = 0;            // pushing in melee; 0 = the regiment takes no part in it
    std::int32_t discipline = 50;     // 0..100: how well it bears flank attacks, pushing and routs nearby
    std::int32_t stamina = 100;       // %: 200 tires half as fast
    std::int32_t agility = 100;       // % of the usual turning speed
    std::int32_t wakes_at_ticks = 0;  // surprised in its camp: until then it only defends itself
    bool siege_tower = false;         // storms a wall from a tower on wheels: slow on the way, a whole front on the wall
};

enum class OrderType : std::uint8_t {
    Hold = 0,
    Advance = 1,
    Flank = 2,
    Screen = 3,
    Reserve = 4,
    // Extended rules only.
    Move = 5,      // goes to the points, past the enemy if it can, and stands there
    Withdraw = 6,  // leaves the fight in its own file unless an explicit destination was given
    Skirmish = 7,  // marksmen: into range, shoot, draw back behind the line before the enemy comes
    Raid = 8,      // horse: strikes, rides off when the charge is spent, strikes again
    Charge = 9,    // a run at the enemy: faster and harder, but it tires
    Brace = 10,    // foot: shields together, hard to break from the front, does not move
};

struct ReserveSpec {
    // Trigger line: a breakthrough is recorded when an enemy centre properly
    // crosses this segment towards the reserve owner's rear.
    bool has_line = false;
    math::Vec2 line_a{0, 0};
    math::Vec2 line_b{0, 0};
    // Optional timer counted from the moment the delay expires. Without a
    // timer the reserve waits for a breakthrough or a direct attack.
    bool has_timer = false;
    std::int32_t timer_ticks = 0;
    // Direction of the counter-advance when activated by the timer.
    std::int32_t sector_heading_mdeg = 90000;
    // The reserve also goes in when this friendly regiment wavers, is surrounded or runs (0 = none)...
    std::uint64_t watch_token = 0;
    // ...or when an enemy comes this close (0 = never).
    std::int64_t near_mm = 0;
};

struct OrderSpec {
    OrderType type = OrderType::Hold;
    std::int32_t delay_ticks = 0;  // 0, 10, 20 or 30 seconds
    std::vector<math::Vec2> waypoints;
    std::uint64_t focus_token = 0;   // optional target after the waypoints
    std::uint64_t screen_token = 0;  // covered regiment for Screen
    ReserveSpec reserve;
    // Extended rules. Hold, Brace and Move: the regiment turns its front here once it stands and keeps it
    // until somebody comes to blows with it; -1 = it looks at the enemy by itself.
    std::int32_t face_mdeg = -1;
    bool run = false;  // Move: at a run, faster and more tiring
};

struct RegimentPlan {
    std::uint64_t token = 0;
    math::Vec2 pos;
    std::int32_t heading_mdeg = 0;
    Formation formation = Formation::Line;
    OrderSpec order;
    Ranks ranks = Ranks::Normal;
};

struct BattlePlan {
    Side side = Side::A;
    std::vector<RegimentPlan> regiments;
};

struct BattleSpec {
    FieldSpec field;
    std::vector<RegimentSpec> regiments;
    std::int32_t max_ticks = kMaxTicks;
    std::int32_t defender_side = -1;  // -1 meeting engagement, 0 = A defends, 1 = B defends
    std::uint64_t seed = 0;
    std::uint32_t rules_version = kTacticsRulesVersion;
    // Rules beyond the reference set: surrounded regiments lose heart, the running are cut down,
    // marksmen shoot over their own and halt to shoot on the advance, a regiment caught from behind
    // turns round.
    bool extended = false;
    // Extended rules: sides (bit 0 = A, bit 1 = B) whose general gives orders during the battle by himself,
    // and how many times each general can hearten his men.
    std::uint32_t led_sides = 0;
    std::int32_t cheers[2] = {0, 0};
};

// An order given during the battle (extended rules). A messenger carries it: the regiment goes on as before
// for a second or two, longer when it is unruly or in a fight.
struct BattleCommand {
    std::uint64_t token = 0;
    OrderSpec order;
    std::int32_t ranks = -1;  // new depth, -1 = as it stands
};

// What a regiment is doing, for the player who commands it.
struct OrderView {
    std::uint64_t token = 0;
    OrderType type = OrderType::Hold;  // the last order given, also when it is still on its way
    bool on_the_way = false;
    Ranks ranks = Ranks::Normal;
    std::uint64_t focus_token = 0;
    std::vector<math::Vec2> waypoints;  // still ahead
    std::int32_t face_mdeg = -1;
    bool run = false;
    std::int32_t volleys_left = 0;
    std::int64_t fatigue_milli = 0;
    bool can_burn = false;  // has burning arrows
    bool burning = false;   // shoots them now
};

enum class UnitOutcome : std::uint8_t {
    Active = 0,     // still combat-capable at the end
    Routed = 1,     // routing on the field when the battle ended
    Escaped = 2,    // routed and left the field (alive)
    Destroyed = 3,  // zero men remaining
};

struct MoraleChange {
    std::int32_t tick = 0;
    std::int32_t delta_milli = 0;
    std::string reason;
    std::string source;
};

struct RegimentOutcome {
    std::uint64_t token = 0;
    Side side = Side::A;
    std::int32_t initial_men = 0;
    std::int32_t dead = 0;
    std::int32_t remaining = 0;
    UnitOutcome status = UnitOutcome::Active;
    std::int64_t morale_milli = 0;
    std::int64_t fatigue_milli = 0;
    std::int32_t first_rout_tick = 0;
    std::int32_t first_flank_tick = 0;
    std::int32_t first_rear_tick = 0;
    std::int32_t reserve_activation_tick = 0;
    std::int32_t volleys_fired = 0;
    std::int32_t kills = 0;                // men it struck down (rounded down)
    std::int32_t first_surrounded_tick = 0;
    std::vector<MoraleChange> morale_log;
};

enum class BattleEndReason : std::uint8_t {
    None = 0,
    Elimination = 1,       // one side has no combat-capable regiments left
    MutualRout = 2,        // both sides lost all combat-capable regiments
    TimeoutDefender = 3,   // time expired, defender wins
    TimeoutMeeting = 4,    // time expired in a meeting engagement
    TimeoutAttacker = 5,   // extended rules: time expired, but the attacker has half as many men again in line
    CityTaken = 6,         // the attacker has held the square of the city
    EnginesBurnt = 7,      // a sally: the besiegers have lost their engines
    SallyOver = 8,         // a sally: everybody is back in the city and nothing is burnt
};

struct BattleEvent {
    std::int32_t tick = 0;
    std::uint64_t token = 0;
    // breakthrough, reserve_activated, rout, destroyed, escaped, trample; extended rules: surrounded, broke_in,
    // charge_home (a charge into the flank or the rear), cheer; at a wall: ladders, on_wall, gate_broken, breach
    // (value = section), square (value = 1 entered)
    std::string kind;
    std::string detail;
    std::int64_t value = 0;
};

struct BattleResult {
    std::int32_t winner = -1;  // -1 none/draw, 0 = A, 1 = B
    BattleEndReason reason = BattleEndReason::None;
    std::int32_t ticks = 0;
    std::vector<RegimentOutcome> outcomes;
    std::vector<BattleEvent> events;
    std::uint64_t checksum = 0;
};

// Single presentation frame (adapter converts it to its own buffer layout).
struct FrameItem {
    std::uint64_t token = 0;
    std::int32_t x_mm = 0;
    std::int32_t y_mm = 0;
    std::int32_t heading_mdeg = 0;
    Formation formation = Formation::Line;
    Side side = Side::A;
    UnitOutcome status = UnitOutcome::Active;
    std::int32_t men = 0;
    std::int32_t morale_milli = 0;
    // bit 0: in contact, bit 1: moved this tick, bit 2: charging, bit 3: pushed back, bit 4: surrounded,
    // bit 5: still waits for its moment (a delay or a reserve), bit 6: an order is on its way to it,
    // bit 7: shields together, bit 8: stepping back in formation, bit 9: on the wall, bit 10: climbs,
    // bit 11: breaks the gate, bit 12: has a siege tower, bit 13: passes through the gate or a breach,
    // bit 14: shoots burning arrows, bits 16-19: how many volleys it has shot, modulo 16, bits 20-27: at whom
    // the last one went, his place among the items of this frame counted from 1 (0 = at the wall or he is gone)
    std::uint32_t flags = 0;
    Ranks ranks = Ranks::Normal;
};

// What is left of the wall, in per cent; the gate stands in its own section.
struct WallFrame {
    bool enabled = false;
    std::int32_t sections[kWallSections] = {100, 100, 100, 100, 100};
    std::int32_t square = 0;  // how much of the time needed the attacker has held the square; in a sally: how far the fire has got
    bool sally = false;
};

struct Frame {
    std::int32_t tick = 0;
    bool finished = false;
    std::vector<FrameItem> items;
    WallFrame wall;
};

class Battle {
public:
    // Validates the spec and both plans, builds initial state.
    static Result<Battle> create(const BattleSpec& spec, const BattlePlan& plan_a, const BattlePlan& plan_b);

    Battle(Battle&&) noexcept;
    Battle& operator=(Battle&&) noexcept;
    ~Battle();

    Battle(const Battle&) = delete;
    Battle& operator=(const Battle&) = delete;

    const BattleSpec& spec() const;
    std::int32_t tick() const;
    bool finished() const;

    // Extended rules: orders during the battle. Nothing changes when the command is refused.
    Status check(const BattleCommand& command) const;
    Status command(const BattleCommand& command);
    // The general heartens this regiment and those around it.
    Status cheer(Side side, std::uint64_t token);
    std::int32_t cheers_left(Side side) const;
    // Burning arrows: shorter (not from a wall) and weaker shots that frighten, horse and beasts most of all, everybody more by
    // night; the boards of a siege tower are no cover from them. Lighting the first ones takes a few seconds.
    Status burn_arrows(Side side, std::uint64_t token, bool on);
    // Hands a side over to its general, or takes it back.
    Status let_general_lead(Side side, bool on);
    bool led_by_general(Side side) const;
    OrderView order_view(std::size_t index) const;

    // Advances by one tick unless finished. Step order follows architecture §7.
    void step();
    // Advances until finished (bounded by max_ticks).
    void run();

    // Final (or current-so-far) result; checksum is final once finished.
    const BattleResult& result() const;

    // Fills `out` with the current presentation frame.
    void write_frame(Frame& out) const;

    struct UnitView {
        std::uint64_t token = 0;
        Side side = Side::A;
        std::int32_t x_mm = 0;
        std::int32_t y_mm = 0;
        std::int32_t heading_mdeg = 0;
        std::int32_t men = 0;
        std::int64_t morale_milli = 0;
        std::int64_t fatigue_milli = 0;
        UnitOutcome status = UnitOutcome::Active;
        bool in_contact = false;
        bool reserve_activated = false;
        std::int32_t waypoint_index = 0;
        std::int64_t target_token = 0;
        std::int32_t volleys_left = 0;
    };

    std::size_t unit_count() const;
    const UnitView unit_view(std::size_t index) const;

private:
    struct Impl;
    explicit Battle(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

const char* to_string(UnitOutcome outcome);
const char* to_string(BattleEndReason reason);
const char* to_string(OrderType type);
const char* to_string(Formation formation);

}  // namespace sim::tactics
