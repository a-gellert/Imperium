#include <algorithm>
#include <chrono>
#include <cmath>
#include <set>

#include "foundation/test.hpp"
#include "tactics/battle.hpp"

using namespace sim::foundation;
using namespace sim::math;
using namespace sim::tactics;

namespace {

constexpr std::int64_t kM = 1000;

RegimentSpec unit(std::uint64_t token, Side side, int type) {
    RegimentSpec r;
    r.token = token;
    r.side = side;
    switch (type) {
        case 0:  // spearmen
            r.men = 100; r.attack_milli = 8000; r.defense_milli = 10000; r.start_morale_milli = 60000;
            r.speed_mm_per_tick = 65; r.traits = kTraitSpearmen;
            break;
        case 1:  // Roman swordsmen
            r.men = 100; r.attack_milli = 11000; r.defense_milli = 9000; r.start_morale_milli = 65000;
            r.speed_mm_per_tick = 75; r.traits = kTraitRomanReserveMorale | kTraitSamniteHillSpeed;
            break;
        case 2:  // slingers
            r.men = 80; r.attack_milli = 5000; r.defense_milli = 4000; r.start_morale_milli = 45000;
            r.speed_mm_per_tick = 85; r.traits = kTraitRanged;
            r.volley = VolleySpec{true, 70000, 7000, 10, 100};
            break;
        default:  // light cavalry
            r.men = 60; r.attack_milli = 9000; r.defense_milli = 6000; r.start_morale_milli = 60000;
            r.speed_mm_per_tick = 160; r.traits = kTraitCavalry;
            break;
    }
    return r;
}

OrderSpec hold_order() { return OrderSpec{}; }

OrderSpec advance_order(std::int32_t delay = 0) {
    OrderSpec o;
    o.type = OrderType::Advance;
    o.delay_ticks = delay;
    return o;
}

OrderSpec advance_via(std::initializer_list<Vec2> pts, std::int32_t delay = 0, std::uint64_t focus = 0) {
    OrderSpec o = advance_order(delay);
    for (Vec2 p : pts) o.waypoints.push_back(p);
    o.focus_token = focus;
    return o;
}

struct TwoFords {
    BattleSpec spec;
    BattlePlan plan_a;
    BattlePlan plan_b;
};

// GDD §18 control setup, IDs 1-6 Rome (side A), 7-12 enemy (side B).
TwoFords make_two_fords(bool east_reserve) {
    TwoFords f;
    f.spec.field.width_mm = 360000;
    f.spec.field.height_mm = 240000;
    f.spec.field.deployment_depth_mm = 60000;
    RiverBarrier river;
    river.y_mm = 120000;
    river.half_thickness_mm = 500;
    river.fords = {Ford{80000, 130000}, Ford{245000, 295000}};
    f.spec.field.rivers.push_back(river);
    f.spec.max_ticks = 4800;
    f.spec.defender_side = 1;
    f.spec.seed = 42;

    const int types[12] = {0, 0, 1, 1, 2, 2, 0, 0, 1, 1, 2, 3};
    const Side sides[12] = {Side::A, Side::A, Side::A, Side::A, Side::A, Side::A,
                            Side::B, Side::B, Side::B, Side::B, Side::B, Side::B};
    for (int i = 0; i < 12; ++i) f.spec.regiments.push_back(unit(static_cast<std::uint64_t>(i + 1), sides[i], types[i]));

    auto add = [&](BattlePlan& plan, std::uint64_t token, Vec2 pos, std::int32_t heading, OrderSpec order) {
        RegimentPlan rp;
        rp.token = token;
        rp.pos = pos;
        rp.heading_mdeg = heading;
        rp.formation = Formation::Line;
        rp.order = std::move(order);
        plan.regiments.push_back(rp);
    };
    f.plan_a.side = Side::A;
    f.plan_b.side = Side::B;
    add(f.plan_a, 1, {82 * kM, 54 * kM}, 90000, hold_order());
    add(f.plan_a, 2, {128 * kM, 54 * kM}, 90000, hold_order());
    add(f.plan_a, 3, {165 * kM, 30 * kM}, 90000, advance_via({{105 * kM, 120 * kM}, {105 * kM, 186 * kM}}));
    OrderSpec fourth = advance_via({{105 * kM, 120 * kM}, {105 * kM, 186 * kM}});
    if (east_reserve) {
        fourth = OrderSpec{};
        fourth.type = OrderType::Reserve;
        fourth.delay_ticks = 0;
        fourth.reserve.has_line = true;
        fourth.reserve.line_a = Vec2{245 * kM, 120 * kM};
        fourth.reserve.line_b = Vec2{295 * kM, 120 * kM};
        fourth.reserve.sector_heading_mdeg = 90000;
    }
    add(f.plan_a, 4, {270 * kM, 54 * kM}, 90000, fourth);
    add(f.plan_a, 5, {60 * kM, 16 * kM}, 90000, hold_order());
    add(f.plan_a, 6, {110 * kM, 16 * kM}, 90000, hold_order());

    add(f.plan_b, 7, {82 * kM, 186 * kM}, 270000, advance_via({{105 * kM, 120 * kM}, {82 * kM, 54 * kM}}));
    add(f.plan_b, 8, {128 * kM, 186 * kM}, 270000, advance_via({{105 * kM, 120 * kM}, {128 * kM, 54 * kM}}));
    add(f.plan_b, 9, {82 * kM, 205 * kM}, 270000, advance_via({{105 * kM, 120 * kM}, {82 * kM, 54 * kM}}));
    add(f.plan_b, 10, {128 * kM, 205 * kM}, 270000, advance_via({{105 * kM, 120 * kM}, {128 * kM, 54 * kM}}));
    OrderSpec screen;
    screen.type = OrderType::Screen;
    screen.screen_token = 9;
    add(f.plan_b, 11, {105 * kM, 227 * kM}, 270000, screen);
    add(f.plan_b, 12, {270 * kM, 186 * kM}, 270000,
        advance_via({{270 * kM, 120 * kM}, {270 * kM, 45 * kM}}, 200, 6));
    return f;
}

Battle run_to_end(const TwoFords& f) {
    auto created = Battle::create(f.spec, f.plan_a, f.plan_b);
    SIM_CHECK(created.ok());
    Battle b = std::move(created.value());
    b.run();
    return b;
}

const RegimentOutcome& outcome_of(const BattleResult& r, std::uint64_t token) {
    for (const RegimentOutcome& o : r.outcomes) {
        if (o.token == token) return o;
    }
    static RegimentOutcome dummy;
    return dummy;
}

bool has_event(const BattleResult& r, std::int32_t tick, std::uint64_t token, const char* kind) {
    for (const BattleEvent& e : r.events) {
        if (e.tick == tick && e.token == token && e.kind == kind) return true;
    }
    return false;
}

const BattleEvent* first_rout_event(const BattleResult& r) {
    const BattleEvent* best = nullptr;
    for (const BattleEvent& e : r.events) {
        if (e.kind == "rout" && (best == nullptr || e.tick < best->tick)) best = &e;
    }
    return best;
}

}  // namespace

SIM_TEST(validation_rejects_bad_plans) {
    // Overlapping deployment.
    {
        TwoFords f = make_two_fords(false);
        f.plan_a.regiments[1].pos = f.plan_a.regiments[0].pos;  // token 2 on token 1
        auto r = Battle::create(f.spec, f.plan_a, f.plan_b);
        SIM_CHECK(!r.ok());
        SIM_CHECK_EQ(r.error().key, std::string("overlapping_deployment"));
    }
    // Missing plan entry.
    {
        TwoFords f = make_two_fords(false);
        f.plan_a.regiments.pop_back();
        auto r = Battle::create(f.spec, f.plan_a, f.plan_b);
        SIM_CHECK(!r.ok());
        SIM_CHECK_EQ(r.error().key, std::string("missing_plan_entry"));
    }
    // Invalid delay (not one of 0/10/20/30 s).
    {
        TwoFords f = make_two_fords(false);
        f.plan_a.regiments[0].order.delay_ticks = 123;
        auto r = Battle::create(f.spec, f.plan_a, f.plan_b);
        SIM_CHECK(!r.ok());
        SIM_CHECK_EQ(r.error().key, std::string("invalid_delay"));
    }
    // Screen cycle 7 -> 8 -> 7.
    {
        TwoFords f = make_two_fords(false);
        f.plan_b.regiments[1].order.type = OrderType::Screen;
        f.plan_b.regiments[1].order.screen_token = 7;
        f.plan_b.regiments[0].order.type = OrderType::Screen;
        f.plan_b.regiments[0].order.screen_token = 8;
        auto r = Battle::create(f.spec, f.plan_a, f.plan_b);
        SIM_CHECK(!r.ok());
        SIM_CHECK_EQ(r.error().key, std::string("screen_cycle"));
    }
    // Deployment outside the zone and on the river.
    {
        TwoFords f = make_two_fords(false);
        f.plan_a.regiments[0].pos = Vec2{82 * kM, 100 * kM};
        auto r = Battle::create(f.spec, f.plan_a, f.plan_b);
        SIM_CHECK(!r.ok());
    }
    // Zero starting strength.
    {
        TwoFords f = make_two_fords(false);
        f.spec.regiments[0].men = 0;
        auto r = Battle::create(f.spec, f.plan_a, f.plan_b);
        SIM_CHECK(!r.ok());
        SIM_CHECK_EQ(r.error().key, std::string("zero_strength"));
    }
}

SIM_TEST(two_fords_reserve_activation_and_tick_613) {
    TwoFords f = make_two_fords(true);
    auto created = Battle::create(f.spec, f.plan_a, f.plan_b);
    SIM_CHECK(created.ok());
    Battle b = std::move(created.value());

    // IDs 1..12 map to indices 0..11.
    while (b.tick() < 612) b.step();
    SIM_CHECK_EQ(b.unit_view(11).y_mm, 120080);  // cavalry token 12 at tick 612
    bool activation_before = false;
    for (const BattleEvent& e : b.result().events) {
        if (e.kind == "reserve_activated") activation_before = true;
    }
    SIM_CHECK(!activation_before);
    b.step();  // tick 613
    SIM_CHECK_EQ(b.tick(), 613);
    SIM_CHECK_EQ(b.unit_view(11).y_mm, 119920);
    SIM_CHECK_EQ(b.unit_view(3).morale_milli, 73000);  // 65 + 8 Roman reserve bonus, before any casualties
    SIM_CHECK(b.unit_view(3).reserve_activated);
    bool breakthrough = false, activated = false;
    for (const BattleEvent& e : b.result().events) {
        if (e.tick == 613 && e.token == 4 && e.kind == "breakthrough") breakthrough = true;
        if (e.tick == 613 && e.token == 4 && e.kind == "reserve_activated") activated = true;
    }
    SIM_CHECK(breakthrough);
    SIM_CHECK(activated);
    SIM_CHECK_EQ(b.result().outcomes[3].reserve_activation_tick, 613);
}

SIM_TEST(two_fords_plan_b_observations) {
    TwoFords f = make_two_fords(true);
    Battle b = run_to_end(f);
    const BattleResult& r = b.result();
    SIM_CHECK(b.finished());
    SIM_CHECK_EQ(r.ticks, 4800);
    SIM_CHECK_EQ(r.winner, 1);
    SIM_CHECK(r.reason == BattleEndReason::TimeoutDefender);

    // First contact is the reserve intercepting the cavalry at tick 817.
    SIM_CHECK(has_event(r, 613, 4, "reserve_activated"));
    const BattleEvent* fr = first_rout_event(r);
    SIM_CHECK(fr != nullptr);
    SIM_CHECK_EQ(fr->tick, 1080);
    SIM_CHECK_EQ(fr->token, 12ULL);
    SIM_CHECK(fr->detail.find("casualties(-4000)") != std::string::npos);

    const RegimentOutcome& cav = outcome_of(r, 12);
    SIM_CHECK_EQ(cav.dead, 27);
    SIM_CHECK_EQ(cav.remaining, 33);
    SIM_CHECK(cav.status == UnitOutcome::Escaped);
    SIM_CHECK_EQ(cav.first_rout_tick, 1080);

    // Roman slingers were never reached and keep full strength.
    for (std::uint64_t tok : {5ULL, 6ULL}) {
        const RegimentOutcome& s = outcome_of(r, tok);
        SIM_CHECK_EQ(s.initial_men, 80);
        SIM_CHECK_EQ(s.dead, 0);
        SIM_CHECK_EQ(s.remaining, 80);
        SIM_CHECK(s.status == UnitOutcome::Active);
        SIM_CHECK_EQ(s.volleys_fired, 0);
    }
    // The Roman centre (leading swordsmen, token 3) paid half its strength and routed late.
    const RegimentOutcome& centre = outcome_of(r, 3);
    SIM_CHECK_EQ(centre.dead, 50);
    SIM_CHECK_EQ(centre.first_rout_tick, 3940);
    SIM_CHECK(centre.status == UnitOutcome::Routed || centre.status == UnitOutcome::Escaped);
    // Enemy spearmen routed and left the field; enemy swordsmen still hold the field.
    const RegimentOutcome& e7 = outcome_of(r, 7);
    SIM_CHECK_EQ(e7.first_rout_tick, 2080);
    SIM_CHECK(e7.status == UnitOutcome::Escaped);
    SIM_CHECK(outcome_of(r, 9).status == UnitOutcome::Active);
    SIM_CHECK(outcome_of(r, 10).status == UnitOutcome::Active);
    // Ally-rout shocks: enemy slingers lost morale on the ticks after allied routs.
    bool slack_shock = false;
    for (const MoraleChange& c : outcome_of(r, 11).morale_log) {
        if (c.reason == "ally_routed" && c.delta_milli == -8000) slack_shock = true;
    }
    SIM_CHECK(slack_shock);
    // Sanity of outcomes: dead + remaining == initial for every regiment.
    for (const RegimentOutcome& o : r.outcomes) SIM_CHECK_EQ(o.dead + o.remaining, o.initial_men);
}

SIM_TEST(two_fords_plan_a_changes_outcome) {
    TwoFords a = make_two_fords(false);
    TwoFords b = make_two_fords(true);
    Battle ra = run_to_end(a);
    Battle rb = run_to_end(b);
    const BattleResult& x = ra.result();
    const BattleResult& y = rb.result();
    SIM_CHECK(x.checksum != y.checksum);

    // Plan A: no reserve exists; the same cavalry charge fights at the coast and routs later.
    bool any_activation = false;
    for (const BattleEvent& e : x.events) {
        if (e.kind == "reserve_activated") any_activation = true;
    }
    SIM_CHECK(!any_activation);
    const BattleEvent* fr = first_rout_event(x);
    SIM_CHECK(fr != nullptr && fr->tick == 2080 && fr->token == 7);
    const RegimentOutcome& cav = outcome_of(x, 12);
    SIM_CHECK_EQ(cav.first_rout_tick, 2600);
    SIM_CHECK_EQ(cav.dead, 29);
    SIM_CHECK(fr->detail.find("casualties") != std::string::npos);
    const RegimentOutcome& cav_rout = outcome_of(x, 12);
    bool causes_5 = false;
    for (const MoraleChange& c : cav_rout.morale_log) {
        if (c.tick == 2600 && c.reason == "casualties" && c.delta_milli == -5000) causes_5 = true;
    }
    SIM_CHECK(causes_5);
    SIM_CHECK(ra.finished());
    SIM_CHECK_EQ(x.ticks, 4542);
    SIM_CHECK_EQ(x.winner, 0);
    SIM_CHECK(x.reason == BattleEndReason::Elimination);
    // Slingers survive in plan A as well (the spearmen guard intercepted the raid).
    SIM_CHECK_EQ(outcome_of(x, 6).dead, 0);
    SIM_CHECK_EQ(outcome_of(x, 5).dead, 0);
}

SIM_TEST(determinism_and_step_equivalence) {
    TwoFords f1 = make_two_fords(true);
    TwoFords f2 = make_two_fords(true);
    Battle b1 = run_to_end(f1);
    auto created = Battle::create(f2.spec, f2.plan_a, f2.plan_b);
    SIM_CHECK(created.ok());
    Battle b2 = std::move(created.value());
    int guard = 0;
    while (!b2.finished() && guard < 6000) {
        b2.step();
        ++guard;
    }
    SIM_CHECK(b2.finished());
    SIM_CHECK_EQ(b1.result().checksum, b2.result().checksum);
    SIM_CHECK_EQ(b1.result().ticks, b2.result().ticks);
    SIM_CHECK_EQ(b1.result().winner, b2.result().winner);
    SIM_CHECK_EQ(b1.result().outcomes.size(), b2.result().outcomes.size());
    for (std::size_t i = 0; i < b1.result().outcomes.size(); ++i) {
        SIM_CHECK_EQ(b1.result().outcomes[i].dead, b2.result().outcomes[i].dead);
        SIM_CHECK_EQ(b1.result().outcomes[i].remaining, b2.result().outcomes[i].remaining);
        SIM_CHECK(b1.result().outcomes[i].status == b2.result().outcomes[i].status);
        SIM_CHECK_EQ(b1.result().outcomes[i].morale_milli, b2.result().outcomes[i].morale_milli);
    }
    // Stepping after the end changes nothing.
    const std::uint64_t before = b2.result().checksum;
    b2.step();
    SIM_CHECK_EQ(b2.result().checksum, before);
}

SIM_TEST(frame_output_at_613) {
    TwoFords f = make_two_fords(true);
    auto created = Battle::create(f.spec, f.plan_a, f.plan_b);
    SIM_CHECK(created.ok());
    Battle b = std::move(created.value());
    while (b.tick() < 613) b.step();
    Frame frame;
    b.write_frame(frame);
    SIM_CHECK_EQ(frame.tick, 613);
    SIM_CHECK(!frame.finished);
    SIM_CHECK_EQ(frame.items.size(), 12U);  // nobody destroyed or escaped yet at tick 613
    bool found12 = false;
    for (const FrameItem& it : frame.items) {
        if (it.token == 12) {
            found12 = true;
            SIM_CHECK_EQ(it.y_mm, 119920);
            SIM_CHECK_EQ(it.side, Side::B);
            SIM_CHECK_EQ(it.men, 60);
        }
    }
    SIM_CHECK(found12);
}

// --- extended qualities: charge, pikes, elephants, skirmishers, pushing, bodyguards ---

namespace {
// Two regiments (or more) face to face; the caller changes what it wants to see.
struct Duel {
    BattleSpec spec;
    BattlePlan a, b;
    Duel() {
        spec.max_ticks = 4800;
        spec.field.deployment_depth_mm = 120000;  // half of the field: they may start close
        spec.defender_side = 1;
        spec.seed = 7;
        a.side = Side::A;
        b.side = Side::B;
    }
    RegimentSpec& add(Side side, int type, Vec2 pos, OrderSpec order, std::int32_t heading = -1) {
        const std::uint64_t token = spec.regiments.size() + 1;
        spec.regiments.push_back(unit(token, side, type));
        RegimentPlan rp;
        rp.token = token;
        rp.pos = pos;
        rp.heading_mdeg = heading >= 0 ? heading : side == Side::A ? 90000 : 270000;
        rp.formation = Formation::Line;
        rp.order = std::move(order);
        (side == Side::A ? a : b).regiments.push_back(rp);
        return spec.regiments.back();
    }
    Battle start() const {
        auto created = Battle::create(spec, a, b);
        SIM_CHECK(created.ok());
        return std::move(created.value());
    }
    // Men lost by regiment `index` after `ticks`.
    std::int32_t losses(std::size_t index, int ticks) const {
        Battle battle = start();
        for (int i = 0; i < ticks && !battle.finished(); ++i) battle.step();
        return spec.regiments[index].men - battle.unit_view(index).men;
    }
};
}  // namespace

SIM_TEST(charge_hits_harder_and_spears_blunt_it) {
    auto lost = [](int target, std::int32_t charge) {
        Duel d;
        d.add(Side::A, 3, {150 * kM, 80 * kM}, advance_order()).charge_pct = charge;
        d.add(Side::B, target, {150 * kM, 140 * kM}, hold_order());
        return d.losses(1, 700);
    };
    SIM_CHECK(lost(1, 100) > lost(1, 0));
    SIM_CHECK_EQ(lost(0, 100), lost(0, 0));  // horses do not run into spears
}

SIM_TEST(pikes_are_strong_in_front_and_weak_behind) {
    auto lost = [](std::int32_t heading) {
        Duel d;
        d.add(Side::A, 1, {150 * kM, 100 * kM}, advance_order());
        RegimentSpec& pikes = d.add(Side::B, 0, {150 * kM, 140 * kM}, hold_order(), heading);
        pikes.traits = kTraitPike;
        pikes.agility = 25;
        d.b.regiments.back().formation = Formation::Phalanx;
        return d.losses(1, 1000);
    };
    SIM_CHECK(lost(90000) > lost(270000));
}

SIM_TEST(maddened_elephants_trample_their_own) {
    Duel d;
    RegimentSpec& beasts = d.add(Side::A, 1, {150 * kM, 100 * kM}, advance_order());
    beasts.men = 30;
    beasts.traits = kTraitElephant;
    beasts.start_morale_milli = 40000;
    d.add(Side::A, 1, {150 * kM, 78 * kM}, advance_order());
    d.add(Side::B, 1, {150 * kM, 140 * kM}, advance_order());
    d.add(Side::B, 2, {110 * kM, 160 * kM}, hold_order());
    Battle battle = d.start();
    battle.run();
    bool trampled = false;
    for (const BattleEvent& e : battle.result().events) trampled = trampled || (e.kind == "trample" && e.token == 1);
    SIM_CHECK(trampled);
}

SIM_TEST(skirmishers_draw_back_and_shoot) {
    Duel d;
    RegimentSpec& light = d.add(Side::A, 2, {150 * kM, 105 * kM}, advance_order());
    light.traits |= kTraitSkirmisher;
    d.add(Side::B, 0, {150 * kM, 160 * kM}, advance_order());
    Battle battle = d.start();
    std::int32_t back = 100000;
    bool caught = false;
    while (!battle.finished() && battle.unit_view(0).volleys_left > 4) {
        battle.step();
        back = std::min(back, battle.unit_view(0).y_mm);
        caught = caught || battle.unit_view(0).in_contact;
    }
    SIM_CHECK(!caught);
    SIM_CHECK(back < 95000);
    SIM_CHECK(battle.unit_view(1).men < 100);
    SIM_CHECK_EQ(battle.unit_view(0).men, 80);
}

SIM_TEST(burning_arrows_frighten_but_kill_less_and_fly_shorter) {
    // After a while: men lost and morale of the target.
    struct Hit { std::int32_t lost; std::int64_t morale; std::int32_t left; };
    auto shoot = [](bool burning, std::int64_t range, std::uint32_t traits) {
        Duel d;
        d.spec.extended = true;
        RegimentSpec& bows = d.add(Side::A, 2, {150 * kM, 60 * kM}, hold_order());
        bows.volley.range_mm = range;
        bows.volley.fire = true;
        RegimentSpec& target = d.add(Side::B, 1, {150 * kM, 130 * kM}, hold_order());
        target.traits = traits;
        Battle battle = d.start();
        SIM_CHECK(!battle.burn_arrows(Side::B, 1, true).ok());
        SIM_CHECK(!battle.burn_arrows(Side::B, 2, true).ok());
        SIM_CHECK(battle.burn_arrows(Side::A, 1, burning).ok());
        SIM_CHECK_EQ(battle.order_view(0).burning, burning);
        SIM_CHECK(battle.order_view(0).can_burn);
        for (int i = 0; i < 900; ++i) battle.step();
        return Hit{100 - battle.unit_view(1).men, battle.unit_view(1).morale_milli, battle.unit_view(0).volleys_left};
    };
    const std::uint32_t foot = Duel{}.add(Side::B, 1, {150 * kM, 130 * kM}, hold_order()).traits;
    const Hit plain = shoot(false, 90 * kM, foot), fire = shoot(true, 90 * kM, foot), horse = shoot(true, 90 * kM, foot | kTraitCavalry);
    SIM_CHECK(plain.lost > fire.lost && fire.lost > 0);
    SIM_CHECK(fire.morale < plain.morale);
    SIM_CHECK(horse.morale < fire.morale);
    const Hit far = shoot(false, 75 * kM, foot), short_of = shoot(true, 75 * kM, foot);  // 70 m between them, fire carries 64
    SIM_CHECK(far.lost > 0);
    SIM_CHECK(short_of.lost == 0);
}

SIM_TEST(the_frame_tells_who_shoots_at_whom) {
    Duel d;
    d.spec.extended = true;
    d.add(Side::A, 2, {150 * kM, 60 * kM}, hold_order()).volley.range_mm = 90 * kM;
    d.add(Side::B, 1, {250 * kM, 220 * kM}, hold_order());
    d.add(Side::B, 1, {150 * kM, 130 * kM}, hold_order());
    Battle battle = d.start();
    Frame frame;
    battle.write_frame(frame);
    SIM_CHECK_EQ(frame.items[0].flags >> 16, 0u);
    const std::int32_t full = battle.unit_view(0).volleys_left;
    for (int i = 0; i < 700; ++i) battle.step();
    battle.write_frame(frame);
    const std::int32_t shot = full - battle.unit_view(0).volleys_left;
    SIM_CHECK(shot > 0);
    SIM_CHECK_EQ((frame.items[0].flags >> 16) & 15u, static_cast<std::uint32_t>(shot & 15));
    SIM_CHECK_EQ((frame.items[0].flags >> 20) & 255u, 3u);
}

SIM_TEST(heavy_regiments_push_the_light_back) {
    auto place = [](std::int32_t mass) {
        Duel d;
        d.add(Side::A, 0, {150 * kM, 100 * kM}, advance_order()).mass = mass;
        d.add(Side::B, 0, {150 * kM, 135 * kM}, hold_order()).mass = 50;
        Battle battle = d.start();
        for (int i = 0; i < 900; ++i) battle.step();
        return battle.unit_view(1).y_mm;
    };
    SIM_CHECK_EQ(place(50), 135000);
    SIM_CHECK(place(150) > 136000);
}

SIM_TEST(bodyguard_keeps_neighbours_in_line) {
    auto routed_at = [](bool guard) {
        Duel d;
        d.add(Side::A, 0, {150 * kM, 100 * kM}, hold_order()).start_morale_milli = 40000;
        RegimentSpec& g = d.add(Side::A, 0, {200 * kM, 100 * kM}, hold_order());
        if (guard) g.traits |= kTraitGuard;
        d.add(Side::B, 1, {150 * kM, 140 * kM}, advance_order());
        Battle battle = d.start();
        while (!battle.finished() && battle.unit_view(0).status == UnitOutcome::Active) battle.step();
        return battle.tick();
    };
    SIM_CHECK(routed_at(true) > routed_at(false));
}

// --- extended rules: ranks, conditions of a reserve, encirclement, the running ---

SIM_TEST(ranks_trade_width_for_weight) {
    SIM_CHECK_EQ(formation_extent(Formation::Line, Ranks::Wide).half_w, 28000);
    SIM_CHECK_EQ(formation_extent(Formation::Line, Ranks::Deep).half_w, 14000);
    auto duel = [](Ranks ranks) {
        Duel d;
        d.spec.extended = true;
        d.add(Side::A, 0, {150 * kM, 100 * kM}, advance_order()).mass = 100;
        d.a.regiments.back().ranks = ranks;
        d.add(Side::B, 0, {150 * kM, 135 * kM}, hold_order()).mass = 100;
        Battle battle = d.start();
        for (int i = 0; i < 700; ++i) battle.step();
        return std::make_pair(battle.unit_view(1).men, battle.unit_view(1).y_mm);
    };
    const auto normal = duel(Ranks::Normal), wide = duel(Ranks::Wide), deep = duel(Ranks::Deep);
    SIM_CHECK(wide.first < normal.first);      // laps round and kills more
    SIM_CHECK(deep.first > normal.first);      // fewer men strike
    SIM_CHECK(deep.second > normal.second);    // but they push the enemy off his place
}

SIM_TEST(reserve_helps_the_regiment_it_watches) {
    for (int by = 0; by < 2; ++by) {
        Duel d;
        d.spec.extended = true;
        d.add(Side::A, 0, {150 * kM, 100 * kM}, hold_order());
        OrderSpec wait;
        wait.type = OrderType::Reserve;
        if (by == 0) wait.reserve.watch_token = 1;
        else wait.reserve.near_mm = 60000;
        d.add(Side::A, 1, {150 * kM, 60 * kM}, wait);
        d.add(Side::B, 1, {150 * kM, 200 * kM}, advance_order());
        d.add(Side::B, 1, {200 * kM, 200 * kM}, advance_order());
        Battle battle = d.start();
        while (!battle.finished() && !battle.unit_view(1).reserve_activated) battle.step();
        SIM_CHECK(battle.unit_view(1).reserve_activated);
        SIM_CHECK(has_event(battle.result(), battle.tick(), 2, "reserve_activated"));
        const bool wavers = battle.unit_view(0).morale_milli < 40000 || battle.unit_view(0).status != UnitOutcome::Active;
        SIM_CHECK_EQ(wavers, by == 0);
        for (int i = 0; i < 300; ++i) battle.step();
        SIM_CHECK(battle.unit_view(1).y_mm != 60 * kM);
    }
    Duel wrong;
    wrong.add(Side::A, 0, {150 * kM, 100 * kM}, hold_order());
    wrong.add(Side::B, 0, {150 * kM, 200 * kM}, hold_order());
    wrong.a.regiments[0].order.type = OrderType::Reserve;
    wrong.a.regiments[0].order.reserve.watch_token = 2;  // an enemy
    SIM_CHECK(!Battle::create(wrong.spec, wrong.a, wrong.b).ok());
}

SIM_TEST(surrounded_regiment_breaks_sooner_and_the_running_are_cut_down) {
    auto fight = [](bool extended) {
        Duel d;
        d.spec.extended = extended;
        d.spec.field.deployment_depth_mm = 120000;
        d.add(Side::A, 0, {150 * kM, 100 * kM}, hold_order());
        d.add(Side::B, 0, {150 * kM, 135 * kM}, advance_order());
        OrderSpec round = advance_via({{230 * kM, 100 * kM}, {200 * kM, 60 * kM}, {150 * kM, 60 * kM}});
        d.add(Side::B, 3, {230 * kM, 135 * kM}, round);
        Battle battle = d.start();
        battle.run();
        return battle;
    };
    const Battle plain = fight(false), full = fight(true);
    const RegimentOutcome& a = plain.result().outcomes[0];
    const RegimentOutcome& b = full.result().outcomes[0];
    SIM_CHECK(b.first_surrounded_tick > 0);
    SIM_CHECK(b.first_rout_tick > 0);
    SIM_CHECK(b.first_rout_tick < a.first_rout_tick);
    SIM_CHECK_EQ(a.first_surrounded_tick, 0);
    const std::int32_t kills = full.result().outcomes[1].kills + full.result().outcomes[2].kills;
    SIM_CHECK(kills >= b.dead - 2 && kills <= b.dead + 2);
}

// The promise of the game: 600 men beat 900 of the same kind when they are drawn up better, and lose to
// them in plain rows. The plans were found by a search over random deployments (1-2 of a hundred win).
SIM_TEST(six_hundred_beat_nine_hundred_by_deployment) {
    struct Post { std::int64_t x, y; Ranks ranks; OrderSpec order; };
    auto wing = [](std::int64_t x, std::int64_t y, std::int32_t delay) {
        OrderSpec o = advance_via({{x * kM, y * kM}}, delay);
        o.type = OrderType::Flank;
        return o;
    };
    auto wait = [](std::int64_t near_m) {
        OrderSpec o;
        o.type = OrderType::Reserve;
        o.reserve.near_mm = near_m * kM;
        return o;
    };
    auto fight = [&](const std::vector<Post>& posts, bool enemy_comes) {
        Duel d;
        d.spec.extended = true;
        d.spec.field.deployment_depth_mm = 60000;
        auto dress = [](RegimentSpec& r, int kind) {  // the real qualities of the campaign troops
            r.volley = VolleySpec{};
            if (kind == 0) r.men = 100, r.attack_milli = 11000, r.defense_milli = 7000, r.start_morale_milli = 65000, r.speed_mm_per_tick = 75, r.traits = 0, r.armour_milli = 2000, r.pierce_milli = 2000, r.charge_pct = 10, r.mass = 90, r.discipline = 60, r.stamina = 110;
            if (kind == 1) r.men = 100, r.attack_milli = 8000, r.defense_milli = 9000, r.start_morale_milli = 60000, r.speed_mm_per_tick = 65, r.traits = kTraitSpearmen, r.armour_milli = 1000, r.mass = 100, r.discipline = 60, r.agility = 90;
            if (kind == 2) r.men = 60, r.attack_milli = 10000, r.defense_milli = 7000, r.start_morale_milli = 62000, r.speed_mm_per_tick = 160, r.traits = kTraitCavalry, r.charge_pct = 60, r.mass = 90, r.stamina = 120, r.agility = 130;
            if (kind == 3) r.men = 80, r.attack_milli = 6000, r.defense_milli = 5000, r.start_morale_milli = 50000, r.speed_mm_per_tick = 80, r.traits = kTraitRanged, r.pierce_milli = 1000, r.mass = 45, r.discipline = 45, r.volley = VolleySpec{true, 100000, 8000, 12, 100};
        };
        for (std::size_t i = 0; i < 7; ++i) {
            dress(d.add(Side::A, 0, {posts[i].x * kM, posts[i].y * kM}, posts[i].order), i < 4 ? 0 : i < 6 ? 2 : 3);
            d.a.regiments.back().ranks = posts[i].ranks;
        }
        for (int i = 0; i < 9; ++i) {
            const std::int64_t x = 60 + (i % 6) * 50 + (i > 5 ? 50 : 0);
            dress(d.add(Side::B, 0, {x * kM, (i < 6 ? 186 : 216) * kM}, enemy_comes ? advance_order() : hold_order()), i % 2);
        }
        Battle battle = d.start();
        battle.run();
        std::int32_t men[2] = {0, 0};
        for (const RegimentSpec& r : d.spec.regiments) men[static_cast<int>(r.side)] += r.men;
        SIM_CHECK_EQ(men[0], 600);
        SIM_CHECK_EQ(men[1], 900);
        return battle;
    };
    const std::vector<Post> plain = {{110, 54, Ranks::Normal, advance_order()}, {160, 54, Ranks::Normal, advance_order()}, {210, 54, Ranks::Normal, advance_order()},
                                     {260, 54, Ranks::Normal, advance_order()}, {60, 24, Ranks::Normal, hold_order()}, {310, 24, Ranks::Normal, hold_order()}, {160, 24, Ranks::Normal, hold_order()}};
    SIM_CHECK_EQ(fight(plain, false).result().winner, 1);
    SIM_CHECK_EQ(fight(plain, true).result().winner, 1);
    const std::vector<Post> one_wing = {{116, 50, Ranks::Deep, advance_order(200)}, {162, 34, Ranks::Deep, wait(60)}, {162, 18, Ranks::Deep, advance_order(400)},
                                        {116, 34, Ranks::Normal, advance_order()}, {199, 18, Ranks::Normal, wing(22, 155, 600)}, {336, 34, Ranks::Deep, wing(22, 155, 200)}, {71, 50, Ranks::Normal, advance_order(200)}};
    const Battle won = fight(one_wing, false);
    SIM_CHECK_EQ(won.result().winner, 0);
    SIM_CHECK(won.result().reason == BattleEndReason::TimeoutAttacker);
    auto raid = [](std::int64_t x, std::int64_t y) {
        OrderSpec o = advance_via({{x * kM, y * kM}}, 0);
        o.type = OrderType::Raid;
        return o;
    };
    OrderSpec brace, skirmish;
    brace.type = OrderType::Brace;
    skirmish.type = OrderType::Skirmish;
    const std::vector<Post> both_wings = {{100, 18, Ranks::Normal, wait(60)}, {198, 18, Ranks::Wide, wait(60)}, {156, 50, Ranks::Normal, brace}, {114, 50, Ranks::Deep, wait(40)},
                                          {24, 50, Ranks::Deep, raid(24, 90)}, {336, 50, Ranks::Normal, raid(336, 135)}, {254, 34, Ranks::Wide, skirmish}};
    SIM_CHECK_EQ(fight(both_wings, true).result().winner, 0);
}

namespace {
// The real qualities of campaign troops: swords, spears, horse, archers.
RegimentSpec& arm(RegimentSpec& r, char kind) {
    r.volley = VolleySpec{};
    r.traits = 0;
    if (kind == 's') r.men = 100, r.attack_milli = 11000, r.defense_milli = 7000, r.start_morale_milli = 65000, r.speed_mm_per_tick = 75, r.armour_milli = 2000, r.pierce_milli = 2000, r.charge_pct = 10, r.mass = 90, r.discipline = 60;
    if (kind == 'p') r.men = 100, r.attack_milli = 8000, r.defense_milli = 9000, r.start_morale_milli = 60000, r.speed_mm_per_tick = 65, r.traits = kTraitSpearmen, r.armour_milli = 1000, r.mass = 100, r.discipline = 60;
    if (kind == 'h') r.men = 60, r.attack_milli = 10000, r.defense_milli = 7000, r.start_morale_milli = 62000, r.speed_mm_per_tick = 160, r.traits = kTraitCavalry, r.charge_pct = 60, r.mass = 90, r.stamina = 120, r.agility = 130;
    if (kind == 'a') r.men = 80, r.attack_milli = 6000, r.defense_milli = 5000, r.start_morale_milli = 50000, r.speed_mm_per_tick = 80, r.traits = kTraitRanged, r.pierce_milli = 1000, r.mass = 45, r.discipline = 45, r.volley = VolleySpec{true, 100000, 8000, 12, 100};
    return r;
}
OrderSpec order_of(OrderType t, std::vector<Vec2> way = {}, std::uint64_t focus = 0) {
    OrderSpec o;
    o.type = t;
    o.waypoints = std::move(way);
    o.focus_token = focus;
    return o;
}
int count_events(const Battle& b, const std::string& kind, std::uint64_t token) {
    int n = 0;
    for (const BattleEvent& e : b.result().events) n += e.kind == kind && e.token == token ? 1 : 0;
    return n;
}
}  // namespace

// Ranks meet man to man; the reference rules keep their ten metres.
SIM_TEST(extended_melee_is_fought_shield_to_shield) {
    for (bool extended : {false, true}) {
        Duel d;
        d.spec.extended = extended;
        arm(d.add(Side::A, 0, {180 * kM, 100 * kM}, advance_order()), 's');
        arm(d.add(Side::B, 0, {180 * kM, 140 * kM}, hold_order()), 's');
        Battle b = d.start();
        while (!b.unit_view(0).in_contact && b.tick() < 2000) b.step();
        for (int i = 0; i < 40; ++i) b.step();
        SIM_CHECK(b.unit_view(0).in_contact);
        const std::int64_t gap = b.unit_view(1).y_mm - b.unit_view(0).y_mm - 8000;  // two lines, 8 m deep each
        SIM_CHECK(extended ? gap <= 2000 && gap >= -3000 : gap > 5000);
    }
}

// The ride round the wing used to end beside the first enemy: the horse stood there and was cut down.
SIM_TEST(horse_rides_round_and_strikes_from_behind) {
    Duel d;
    d.spec.extended = true;
    arm(d.add(Side::A, 0, {150 * kM, 100 * kM}, advance_order()), 's');
    arm(d.add(Side::A, 1, {210 * kM, 100 * kM}, advance_order()), 's');
    arm(d.add(Side::A, 2, {40 * kM, 50 * kM}, order_of(OrderType::Raid, {{40 * kM, 160 * kM}, {80 * kM, 222 * kM}})), 'h');
    const std::uint64_t horse = d.spec.regiments.back().token;
    arm(d.add(Side::B, 0, {150 * kM, 190 * kM}, hold_order()), 'p');
    arm(d.add(Side::B, 1, {210 * kM, 190 * kM}, hold_order()), 's');
    Battle b = d.start();
    b.run();
    SIM_CHECK_EQ(b.result().winner, 0);
    SIM_CHECK(count_events(b, "charge_home", horse) >= 1);
    for (const RegimentOutcome& o : b.result().outcomes) {
        if (o.token != horse) continue;
        SIM_CHECK(o.status == UnitOutcome::Active);
        SIM_CHECK(o.dead <= 6);
    }
}

// The player's own example: archers stand in front, shoot, fall back in time, and the foot goes forward.
SIM_TEST(withdraw_keeps_archers_in_separate_files) {
    for (Side side : {Side::A, Side::B}) {
        const auto y = [side](int metres) { return (side == Side::A ? metres : 240 - metres) * kM; };
        Duel d;
        d.spec.extended = true;
        d.add(side, 2, {128 * kM, y(110)}, hold_order());
        d.add(side, 2, {172 * kM, y(110)}, hold_order());
        d.add(side, 0, {150 * kM, y(65)}, hold_order());
        d.add(side == Side::A ? Side::B : Side::A, 0, {150 * kM, y(130)}, hold_order());
        Battle b = d.start();
        for (auto token : {1ULL, 2ULL})
            SIM_CHECK(b.command({token, order_of(OrderType::Withdraw), -1}).ok());
        Frame f;
        for (int t = 0; t < 810; ++t) {
            b.step();
            b.write_frame(f);
            for (int i = 0; i < 2; ++i) {
                SIM_CHECK_EQ(b.unit_view(i).x_mm, (128 + i * 44) * kM);
                SIM_CHECK_EQ(b.unit_view(i).heading_mdeg, side == Side::A ? 90000 : 270000);
                if (t == 100) SIM_CHECK((f.items[i].flags & 256u) != 0);
            }
        }
        for (int i = 0; i < 2; ++i) {
            // Two 4 m half-depths + 4 m clearance, within the two-step stopping distance.
            SIM_CHECK(std::abs(b.unit_view(i).y_mm - y(53)) <= 170);
            SIM_CHECK(b.order_view(i).type == OrderType::Hold);
        }
    }
}

SIM_TEST(rear_move_keeps_front_in_contact) {
    Duel d;
    d.spec.extended = true;
    d.add(Side::A, 0, {180 * kM, 115 * kM}, hold_order());
    d.add(Side::B, 0, {180 * kM, 125 * kM}, hold_order());
    Battle b = d.start();
    SIM_CHECK(b.unit_view(0).in_contact);
    SIM_CHECK(b.command({1, order_of(OrderType::Move, {{180 * kM, 90 * kM}}), -1}).ok());
    for (int t = 0; t < 750; ++t) {
        b.step();
        SIM_CHECK_EQ(b.unit_view(0).heading_mdeg, 90000);
    }
    SIM_CHECK(!b.unit_view(0).in_contact);
    SIM_CHECK(std::abs(b.unit_view(0).y_mm - 90 * kM) <= 65);
}

// "Go there and look that way", "turn on the spot", "run": what the player draws on the field.
SIM_TEST(front_is_kept_where_the_player_turned_it) {
    Duel d;
    d.spec.extended = true;
    for (int i = 0; i < 3; ++i) arm(d.add(Side::A, 0, {(138 + i * 42) * kM, 50 * kM}, hold_order()), 'p');
    arm(d.add(Side::B, 0, {180 * kM, 225 * kM}, hold_order()), 's');
    Battle b = d.start();
    const auto towards = [](OrderType t, std::vector<Vec2> way, std::int32_t face, bool run = false) {
        OrderSpec o = order_of(t, std::move(way));
        o.face_mdeg = face;
        o.run = run;
        return o;
    };
    // a line looking east: the regiments stand one behind another along it, all with the same front
    for (int i = 0; i < 3; ++i) {
        SIM_CHECK(b.command({static_cast<std::uint64_t>(i + 1), towards(OrderType::Move, {{200 * kM, (110 - i * 42) * kM}}, 0), -1}).ok());
        SIM_CHECK_EQ(b.order_view(i).face_mdeg, 0);
    }
    for (int t = 0; t < 2600; ++t) b.step();
    for (int i = 0; i < 3; ++i) {
        SIM_CHECK(b.order_view(i).type == OrderType::Hold);
        SIM_CHECK_EQ(b.unit_view(i).heading_mdeg, 0);
        SIM_CHECK(std::abs(b.unit_view(i).x_mm - 200 * kM) <= 70 && std::abs(b.unit_view(i).y_mm - (110 - i * 42) * kM) <= 70);
    }
    // turns without a step
    SIM_CHECK(b.command({1, towards(OrderType::Hold, {}, 135000), -1}).ok());
    const std::int32_t x = b.unit_view(0).x_mm;
    for (int t = 0; t < 200; ++t) b.step();
    SIM_CHECK_EQ(b.unit_view(0).heading_mdeg, 135000);
    SIM_CHECK_EQ(b.unit_view(0).x_mm, x);

    // running is faster and tires more
    std::int64_t way[2], tired[2];
    for (int run = 0; run < 2; ++run) {
        Duel e;
        e.spec.extended = true;
        arm(e.add(Side::A, 0, {60 * kM, 40 * kM}, hold_order()), 's');
        arm(e.add(Side::B, 0, {300 * kM, 225 * kM}, hold_order()), 's');
        Battle f = e.start();
        SIM_CHECK(f.command({1, towards(OrderType::Move, {{60 * kM, 220 * kM}}, -1, run == 1), -1}).ok());
        for (int t = 0; t < 400; ++t) f.step();
        way[run] = f.unit_view(0).y_mm - 40 * kM;
        tired[run] = f.unit_view(0).fatigue_milli;
    }
    SIM_CHECK(way[1] * 10 >= way[0] * 14);
    SIM_CHECK(tired[1] > tired[0] * 2);

    SIM_CHECK_EQ(b.command({1, towards(OrderType::Hold, {}, 360000), -1}).error().key, std::string("invalid_facing"));
    SIM_CHECK_EQ(b.command({1, towards(OrderType::Charge, {}, 90000), -1}).error().key, std::string("invalid_facing"));
    SIM_CHECK_EQ(b.command({1, towards(OrderType::Hold, {}, -1, true), -1}).error().key, std::string("only_a_march_can_run"));
}

SIM_TEST(withdraw_reserves_space_at_field_edge) {
    Duel d;
    d.spec.extended = true;
    d.add(Side::A, 2, {180 * kM, 45 * kM}, hold_order());
    d.add(Side::A, 2, {180 * kM, 58 * kM}, hold_order());
    d.add(Side::B, 0, {180 * kM, 190 * kM}, hold_order());
    Battle b = d.start();
    for (auto token : {1ULL, 2ULL})
        SIM_CHECK(b.command({token, order_of(OrderType::Withdraw), -1}).ok());
    for (int t = 0; t < 650; ++t) b.step();
    SIM_CHECK(b.unit_view(0).y_mm >= 14000);
    SIM_CHECK(b.unit_view(1).y_mm - b.unit_view(0).y_mm >= 11000);
    SIM_CHECK(b.unit_view(1).y_mm < 40000);
}

SIM_TEST(orders_during_the_battle) {
    auto make = [] {
        Duel d;
        d.spec.extended = true;
        d.spec.cheers[0] = 1;
        arm(d.add(Side::A, 0, {180 * kM, 55 * kM}, order_of(OrderType::Skirmish)), 'a');
        arm(d.add(Side::A, 1, {180 * kM, 25 * kM}, hold_order()), 'p');
        arm(d.add(Side::B, 0, {180 * kM, 190 * kM}, advance_order()), 's');
        return d;
    };
    auto fight = [&](bool swap) {
        Duel d = make();
        const std::uint64_t bows = d.spec.regiments[0].token, foot = d.spec.regiments[1].token, foe = d.spec.regiments[2].token;
        Battle b = d.start();
        auto near = [&] { return b.unit_view(2).y_mm - b.unit_view(0).y_mm < 60 * kM; };
        while (!near() && !b.finished()) b.step();
        SIM_CHECK(!b.finished());
        if (swap) {
            const std::uint64_t before = b.result().checksum;
            // Wrong orders change nothing.
            SIM_CHECK_EQ(b.command({bows, order_of(OrderType::Brace), -1}).error().key, std::string("order_not_for_this_arm"));
            SIM_CHECK_EQ(b.command({foot, order_of(OrderType::Skirmish), -1}).error().key, std::string("order_not_for_this_arm"));
            SIM_CHECK_EQ(b.command({foot, order_of(OrderType::Raid), -1}).error().key, std::string("order_not_for_this_arm"));
            SIM_CHECK_EQ(b.command({foot, order_of(OrderType::Move), -1}).error().key, std::string("missing_waypoint"));
            SIM_CHECK(!b.command({foot, order_of(OrderType::Advance, {}, bows), -1}).ok());
            SIM_CHECK(!b.command({12345, hold_order(), -1}).ok());
            SIM_CHECK_EQ(b.result().checksum, before);
            SIM_CHECK(b.command({bows, order_of(OrderType::Withdraw), -1}).ok());
            SIM_CHECK(b.command({foot, order_of(OrderType::Advance, {}, foe), 2}).ok());
            SIM_CHECK(b.order_view(0).on_the_way && b.order_view(0).type == OrderType::Withdraw);
            const std::int64_t y = b.unit_view(0).y_mm;
            for (int i = 0; i < 160; ++i) b.step();
            SIM_CHECK(!b.order_view(0).on_the_way);
            SIM_CHECK(b.unit_view(0).y_mm < y - 3 * kM);
            SIM_CHECK(b.order_view(1).ranks == Ranks::Deep);
            while (!b.unit_view(1).in_contact && !b.finished()) b.step();
            SIM_CHECK(!b.unit_view(0).in_contact);  // the foot met him, not the archers
            SIM_CHECK(b.cheer(Side::A, foot).ok());
            SIM_CHECK_EQ(b.cheers_left(Side::A), 0);
            SIM_CHECK(!b.cheer(Side::A, foot).ok());
        }
        b.run();
        return b;
    };
    const Battle one = fight(true), two = fight(true);
    SIM_CHECK_EQ(one.result().checksum, two.result().checksum);
    SIM_CHECK_EQ(one.result().winner, 0);
    // By the reference rules there is nobody to carry an order.
    Duel old = make();
    old.spec.extended = false;
    old.a.regiments[0].order = hold_order();
    Battle b = old.start();
    SIM_CHECK_EQ(b.command({old.spec.regiments[1].token, hold_order(), -1}).error().key, std::string("no_orders_now"));
}

// Shields together break a charge from the front but not from the side.
SIM_TEST(locked_shields_against_horse) {
    auto losses = [](OrderType stand, bool from_side) {
        Duel d;
        d.spec.extended = true;
        d.spec.max_ticks = 700;
        arm(d.add(Side::A, 2, from_side ? Vec2{60 * kM, 190 * kM} : Vec2{180 * kM, 60 * kM}, order_of(OrderType::Charge)), 'h');
        if (from_side) d.a.regiments.back().heading_mdeg = 0, d.spec.field.deployment_depth_mm = 240 * kM / 2;
        arm(d.add(Side::B, 0, {180 * kM, 190 * kM}, order_of(stand)), 's');
        if (from_side) d.a.regiments.back().pos = {60 * kM, 100 * kM}, d.b.regiments.back().pos = {180 * kM, 140 * kM};
        Battle b = d.start();
        b.run();
        return b.result().outcomes[1].dead;
    };
    SIM_CHECK(losses(OrderType::Brace, false) < losses(OrderType::Hold, false));
}

SIM_TEST(archers_shoot_over_their_own) {
    auto volleys = [](bool extended) {
        Duel d;
        d.spec.extended = extended;
        d.add(Side::A, 0, {150 * kM, 100 * kM}, hold_order());
        d.add(Side::A, 2, {150 * kM, 85 * kM}, hold_order());
        d.add(Side::B, 0, {150 * kM, 140 * kM}, hold_order());
        d.spec.max_ticks = 600;
        Battle battle = d.start();
        battle.run();
        return battle.result().outcomes[1].volleys_fired;
    };
    SIM_CHECK_EQ(volleys(false), 0);
    SIM_CHECK(volleys(true) > 3);
}

// ---- a city to storm ----
namespace {
Duel city(std::int64_t towers = 0) {
    Duel d;
    d.spec.extended = true;
    d.spec.max_ticks = kMaxAssaultTicks;
    d.spec.field.deployment_depth_mm = 60 * kM;
    WallSpec& w = d.spec.field.wall;
    w.enabled = w.ram = w.ladders = true;
    w.gate_hp = 800000;
    w.section_hp = 9000;
    w.tower_power_milli = towers;
    return d;
}
}  // namespace

SIM_TEST(a_wall_stands_until_somebody_opens_it) {
    // Horse cannot do anything to a wall: the city holds until the time is over.
    Duel d = city();
    arm(d.add(Side::A, 3, {180 * kM, 40 * kM}, advance_order()), 'h');
    arm(d.add(Side::B, 0, {180 * kM, 200 * kM}, hold_order()), 'p');
    Battle b = d.start();
    b.run();
    SIM_CHECK_EQ(b.result().winner, 1);
    SIM_CHECK(b.result().reason == BattleEndReason::TimeoutDefender);
    SIM_CHECK_EQ(b.unit_view(1).men, 100);
    SIM_CHECK(b.unit_view(0).y_mm < 156 * kM);
}

SIM_TEST(ram_opens_the_gate_and_the_square_decides) {
    Duel d = city();
    arm(d.add(Side::A, 1, {180 * kM, 50 * kM}, order_of(OrderType::Move, {{180 * kM, 208 * kM}})), 's');
    arm(d.add(Side::B, 0, {40 * kM, 160 * kM}, hold_order()), 'p');  // far away on the wall and stays there
    Battle b = d.start();
    b.run();
    SIM_CHECK_EQ(count_events(b, "gate_broken", 0), 1);
    SIM_CHECK_EQ(b.result().winner, 0);
    SIM_CHECK(b.result().reason == BattleEndReason::CityTaken);
    Frame f;
    b.write_frame(f);
    SIM_CHECK(f.wall.enabled && f.wall.sections[kGateSection] == 0 && f.wall.sections[0] == 100 && f.wall.square == 100);
}

SIM_TEST(ladders_are_dear_where_the_wall_is_held) {
    auto climb = [](bool held, bool tower) {
        Duel d = city();
        arm(d.add(Side::A, 1, {108 * kM, 50 * kM}, order_of(OrderType::Flank, {{108 * kM, 160 * kM}})), 's').siege_tower = tower;
        arm(d.add(Side::B, 0, {held ? 108 * kM : 320 * kM, 160 * kM}, hold_order()), 'p');
        Battle b = d.start();
        int started = 0, up = 0;
        for (int i = 0; i < 5000 && !b.finished(); ++i) {
            b.step();
            Frame f;
            b.write_frame(f);
            for (const FrameItem& it : f.items) {
                if (it.side != Side::A) continue;
                if ((it.flags & 1024u) && started == 0) started = b.tick();
                if ((it.flags & 512u) && up == 0) up = b.tick();
            }
            if (up > 0) break;
        }
        SIM_CHECK(started > 0 && up > 0);
        return std::pair<int, int>{up - started, 100 - b.unit_view(0).men};
    };
    const auto free = climb(false, false), held = climb(true, false), tower = climb(true, true);
    SIM_CHECK(held.first > free.first * 2);
    SIM_CHECK(held.second > free.second + 5);
    SIM_CHECK(tower.first < free.first);
    SIM_CHECK(tower.second < held.second);
}

SIM_TEST(engines_make_a_breach_for_the_horse) {
    Duel d = city();
    RegimentSpec& gun = arm(d.add(Side::A, 2, {108 * kM, 45 * kM}, order_of(OrderType::Flank, {{108 * kM, 160 * kM}})), 'a');
    gun.traits |= kTraitArtillery;
    gun.men = 30;
    gun.volley = VolleySpec{true, 130000, 38000, 15, 160};
    arm(d.add(Side::A, 3, {180 * kM, 40 * kM}, advance_order()), 'h');
    arm(d.add(Side::B, 0, {320 * kM, 160 * kM}, hold_order()), 'p');
    Battle b = d.start();
    while (!b.finished() && b.unit_view(1).y_mm < 170 * kM) b.step();
    SIM_CHECK_EQ(count_events(b, "breach", 0), 1);
    SIM_CHECK(!b.finished());
}

SIM_TEST(towers_and_battlements) {
    auto lost = [](std::int64_t power) {
        Duel d = city(power);
        arm(d.add(Side::A, 1, {180 * kM, 55 * kM}, advance_order()), 's');
        arm(d.add(Side::B, 0, {320 * kM, 200 * kM}, hold_order()), 'p');
        return d.losses(0, 1400);
    };
    SIM_CHECK_EQ(lost(0), 0);
    SIM_CHECK(lost(8000) > 5);
    // Archers do less to men behind battlements than to men in the open.
    auto shot = [](bool walls) {
        Duel d = city();
        d.spec.field.wall.enabled = walls;
        d.spec.max_ticks = 1500;
        arm(d.add(Side::A, 2, {180 * kM, 59 * kM - 5 * kM}, order_of(OrderType::Skirmish)), 'a');
        arm(d.add(Side::B, 0, {180 * kM, walls ? 160 * kM : 185 * kM}, hold_order()), 'p');
        return d.losses(1, 1500);
    };
    SIM_CHECK(shot(true) > 0);
    SIM_CHECK(shot(true) * 3 < shot(false) * 2);
}

SIM_TEST(storm_led_by_generals_is_the_same_every_time) {
    auto fight = [](int attackers) {
        Duel d = city(5000);
        d.spec.led_sides = 3;
        for (int i = 0; i < attackers; ++i) arm(d.add(Side::A, 1, {(60 + 46 * i) * kM, 50 * kM}, advance_order()), 's');
        arm(d.add(Side::B, 0, {130 * kM, 160 * kM}, hold_order()), 'p');
        arm(d.add(Side::B, 0, {230 * kM, 160 * kM}, hold_order()), 'p');
        arm(d.add(Side::B, 1, {180 * kM, 190 * kM}, hold_order()), 's');
        Battle b = d.start();
        b.run();
        return b;
    };
    const Battle one = fight(6), two = fight(6), few = fight(2);
    SIM_CHECK_EQ(one.result().checksum, two.result().checksum);
    SIM_CHECK_EQ(one.result().winner, 0);
    SIM_CHECK_EQ(few.result().winner, 1);
}

namespace {
Duel sally() {
    Duel d = city();
    WallSpec& w = d.spec.field.wall;
    w.sally = true;
    w.ram = w.ladders = false;
    d.spec.max_ticks = kSallyTicks;
    return d;
}
OrderSpec to_the_engines() {
    OrderSpec o = order_of(OrderType::Move, {{180 * kM, 44 * kM}});
    o.run = true;
    return o;
}
}  // namespace

SIM_TEST(a_sally_burns_the_engines_of_a_sleeping_camp) {
    auto fight = [](std::int32_t asleep) {
        Duel d = sally();
        for (int x : {130, 230}) arm(d.add(Side::A, 1, {x * kM, 30 * kM}, advance_order()), 's').wakes_at_ticks = asleep;
        arm(d.add(Side::B, 0, {180 * kM, 115 * kM}, to_the_engines()), 'p');
        Battle b = d.start();
        b.run();
        return b;
    };
    const Battle surprised = fight(2000), ready = fight(0);
    SIM_CHECK_EQ(surprised.result().winner, 1);
    SIM_CHECK(surprised.result().reason == BattleEndReason::EnginesBurnt);
    SIM_CHECK_EQ(count_events(surprised, "fire", 0), 1);
    SIM_CHECK_EQ(ready.result().winner, 0);
}

SIM_TEST(a_sally_ends_when_everybody_is_back) {
    Duel d = sally();
    arm(d.add(Side::A, 1, {60 * kM, 30 * kM}, hold_order()), 's');
    OrderSpec home = order_of(OrderType::Move, {{180 * kM, 190 * kM}});
    arm(d.add(Side::B, 0, {150 * kM, 120 * kM}, home), 'p');
    Battle b = d.start();
    b.run();
    SIM_CHECK_EQ(b.result().winner, 0);
    SIM_CHECK(b.result().reason == BattleEndReason::SallyOver);
    SIM_CHECK(b.tick() < kSallyTicks);
    SIM_CHECK(b.unit_view(1).y_mm > 164 * kM);  // in by the gate, which does not let the enemy in
    SIM_CHECK(b.unit_view(0).y_mm < 156 * kM);
}

SIM_TEST(the_besiegers_do_not_run_against_the_wall_in_a_sally) {
    Duel d = sally();
    arm(d.add(Side::A, 1, {180 * kM, 50 * kM}, advance_order()), 's');
    arm(d.add(Side::B, 0, {180 * kM, 190 * kM}, hold_order()), 'p');
    Battle b = d.start();
    b.run();
    SIM_CHECK(b.unit_view(0).y_mm < 100 * kM);
    Frame f;
    b.write_frame(f);
    SIM_CHECK(f.wall.sally && f.wall.sections[kGateSection] == 100);
    d.spec.field.wall.ladders = true;
    SIM_CHECK_EQ(Battle::create(d.spec, d.a, d.b).error().key, std::string("invalid_wall"));
}

SIM_TEST(a_wall_needs_the_extended_rules) {
    Duel d = city();
    arm(d.add(Side::A, 1, {180 * kM, 50 * kM}, advance_order()), 's');
    arm(d.add(Side::B, 0, {180 * kM, 150 * kM}, hold_order()), 'p');  // before the wall
    SIM_CHECK_EQ(Battle::create(d.spec, d.a, d.b).error().key, std::string("outside_deployment_zone"));
    d.b.regiments[0].pos.y = 160 * kM;
    d.spec.extended = false;
    SIM_CHECK_EQ(Battle::create(d.spec, d.a, d.b).error().key, std::string("invalid_wall"));
}

SIM_TEST(full_battle_runtime_is_bounded) {
    TwoFords f = make_two_fords(true);
    const auto t0 = std::chrono::steady_clock::now();
    Battle b = run_to_end(f);
    const auto t1 = std::chrono::steady_clock::now();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();
    SIM_CHECK(b.finished());
    // Generous bound for unoptimised CI machines; the game budget is many times smaller.
    SIM_CHECK(ms < 10000);
}

SIM_TEST_MAIN("sim_tactics")
