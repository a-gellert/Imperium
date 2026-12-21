#include "battle_rules/adapter.hpp"
#include "codecs/catalog.hpp"
#include "foundation/test.hpp"

using namespace sim::foundation;
using namespace sim::tactics;
using namespace sim::imperium;
using sim::math::Vec2;

namespace {
DeploymentEntry entry(std::uint64_t token, const char* unit, const char* school, int64_t x_mm, int64_t y_mm,
                      int32_t heading, OrderSpec order = OrderSpec{}) {
    DeploymentEntry e;
    e.token = token;
    e.unit_key = unit;
    e.school_key = school;
    e.pos = Vec2{x_mm, y_mm};
    e.heading_mdeg = heading;
    e.formation = Formation::Line;
    e.order = std::move(order);
    return e;
}
}  // namespace

SIM_TEST(base_catalog_loads_gdd_tables) {
    auto loaded = load_base_catalog(IMPERIUM_CONTENT_DIR "/base");
    SIM_CHECK(loaded.ok());
    const Catalog& c = loaded.value();
    SIM_CHECK_EQ(c.units().size(), 8U);
    SIM_CHECK_EQ(c.schools().size(), 5U);
    const UnitDef* spear = c.find_unit("base:spearmen");
    SIM_CHECK(spear != nullptr);
    SIM_CHECK_EQ(spear->men, 100);
    SIM_CHECK_EQ(spear->cost_gold_milli, 32000LL);
    SIM_CHECK_EQ(spear->upkeep_gold_milli, 2000LL);
    SIM_CHECK_EQ(spear->attack_milli, 8000LL);
    SIM_CHECK_EQ(spear->defense_milli, 10000LL);
    SIM_CHECK_EQ(spear->morale_milli, 60000LL);
    SIM_CHECK_EQ(spear->speed_mm_per_tick, 65LL);  // 1.3 m/s at 50 ms ticks
    SIM_CHECK_EQ(spear->traits, static_cast<std::uint32_t>(kTraitSpearmen));
    SIM_CHECK_EQ(c.find_unit("base:slingers")->speed_mm_per_tick, 85LL);
    SIM_CHECK_EQ(c.find_unit("base:light_cavalry")->speed_mm_per_tick, 160LL);
    const UnitDef* slingers = c.find_unit("base:slingers");
    SIM_CHECK(slingers->volley.enabled);
    SIM_CHECK_EQ(slingers->volley.range_mm, 70000LL);
    SIM_CHECK_EQ(slingers->volley.power_milli, 7000LL);
    SIM_CHECK_EQ(slingers->volley.volleys, 10);
    SIM_CHECK_EQ(slingers->volley.interval_ticks, 100);
    SIM_CHECK(c.find_unit("base:nope") == nullptr);
    SIM_CHECK(c.find_school("base:roman")->sword_reserve_morale);
    SIM_CHECK(c.find_school("base:samnite")->hill_infantry_speed);
    SIM_CHECK(c.find_school("base:greek")->phalanx_spearmen);
    SIM_CHECK(c.find_school("base:carthaginian")->mercenary_levy);
}

SIM_TEST(adapter_assigns_school_traits_and_validates) {
    auto loaded = load_base_catalog(IMPERIUM_CONTENT_DIR "/base");
    SIM_CHECK(loaded.ok());
    const Catalog& c = loaded.value();

    SideSetup a;
    a.side = Side::A;
    a.regiments.push_back(entry(1, "base:spearmen", "base:roman", 100000, 50000, 90000));
    a.regiments.push_back(entry(2, "base:swordsmen", "base:roman", 150000, 50000, 90000));
    SideSetup b;
    b.side = Side::B;
    b.regiments.push_back(entry(11, "base:spearmen", "base:samnite", 100000, 190000, 270000));
    b.regiments.push_back(entry(12, "base:swordsmen", "base:samnite", 150000, 190000, 270000));
    b.regiments.push_back(entry(13, "base:slingers", "base:samnite", 100000, 220000, 270000));

    FieldSpec field;
    auto built = build_battle_spec(c, field, 4800, 1, 42, a, b);
    SIM_CHECK(built.ok());
    const BattleSpec& spec = built.value();
    SIM_CHECK_EQ(spec.regiments.size(), 5U);
    // Roman swordsmen gain the reserve morale trait from the school.
    const RegimentSpec& rs = spec.regiments[1];
    SIM_CHECK_EQ(rs.token, 2ULL);
    SIM_CHECK((rs.traits & kTraitRomanReserveMorale) != 0);
    // Roman spearmen get no reserve trait.
    SIM_CHECK((spec.regiments[0].traits & kTraitRomanReserveMorale) == 0);
    // Samnite swordsmen and spearmen keep speed on hills; slingers are not infantry.
    SIM_CHECK((spec.regiments[3].traits & kTraitSamniteHillSpeed) != 0);
    SIM_CHECK((spec.regiments[2].traits & kTraitSamniteHillSpeed) != 0);
    SIM_CHECK((spec.regiments[4].traits & kTraitSamniteHillSpeed) == 0);
    SIM_CHECK((spec.regiments[4].traits & kTraitRanged) != 0);

    // Validation errors: unknown unit, unknown school, duplicate token.
    SideSetup bad_unit;
    bad_unit.side = Side::A;
    bad_unit.regiments.push_back(entry(1, "base:nope", "base:roman", 100000, 50000, 90000));
    auto r1 = build_battle_spec(c, field, 4800, 1, 42, bad_unit, b);
    SIM_CHECK(!r1.ok());
    SIM_CHECK_EQ(r1.error().key, std::string("unknown_unit"));
    SideSetup bad_school;
    bad_school.side = Side::A;
    bad_school.regiments.push_back(entry(1, "base:spearmen", "base:nope", 100000, 50000, 90000));
    SIM_CHECK(!build_battle_spec(c, field, 4800, 1, 42, bad_school, b).ok());
    SideSetup dup;
    dup.side = Side::A;
    dup.regiments.push_back(entry(11, "base:spearmen", "base:roman", 100000, 50000, 90000));
    auto r3 = build_battle_spec(c, field, 4800, 1, 42, dup, b);
    SIM_CHECK(!r3.ok());
    SIM_CHECK_EQ(r3.error().key, std::string("duplicate_token"));
}

SIM_TEST(adapter_roundtrip_hold_battle_and_losses) {
    auto loaded = load_base_catalog(IMPERIUM_CONTENT_DIR "/base");
    SIM_CHECK(loaded.ok());
    const Catalog& c = loaded.value();
    SideSetup a;
    a.side = Side::A;
    a.regiments.push_back(entry(1, "base:spearmen", "base:roman", 100000, 50000, 90000));
    a.regiments.push_back(entry(2, "base:swordsmen", "base:roman", 150000, 50000, 90000));
    a.regiments.push_back(entry(3, "base:slingers", "base:roman", 100000, 20000, 90000));
    SideSetup b;
    b.side = Side::B;
    b.regiments.push_back(entry(11, "base:spearmen", "base:samnite", 100000, 190000, 270000));
    b.regiments.push_back(entry(12, "base:swordsmen", "base:samnite", 150000, 190000, 270000));
    b.regiments.push_back(entry(13, "base:slingers", "base:samnite", 100000, 220000, 270000));

    auto built = build_battle_spec(c, FieldSpec{}, 4800, 1, 42, a, b);
    SIM_CHECK(built.ok());
    BattlePlan pa;
    pa.side = Side::A;
    for (const DeploymentEntry& e : a.regiments) {
        RegimentPlan rp;
        rp.token = e.token; rp.pos = e.pos; rp.heading_mdeg = e.heading_mdeg; rp.formation = e.formation; rp.order = e.order;
        pa.regiments.push_back(rp);
    }
    BattlePlan pb;
    pb.side = Side::B;
    for (const DeploymentEntry& e : b.regiments) {
        RegimentPlan rp;
        rp.token = e.token; rp.pos = e.pos; rp.heading_mdeg = e.heading_mdeg; rp.formation = e.formation; rp.order = e.order;
        pb.regiments.push_back(rp);
    }
    auto created = Battle::create(built.value(), pa, pb);
    SIM_CHECK(created.ok());
    Battle battle = std::move(created.value());
    battle.run();
    const BattleResult& res = battle.result();
    SIM_CHECK(battle.finished());
    SIM_CHECK_EQ(res.ticks, 4800);
    SIM_CHECK_EQ(res.winner, 1);  // defender wins on time
    SIM_CHECK(res.reason == BattleEndReason::TimeoutDefender);
    const std::vector<RegimentLoss> losses = summarize_losses(a, b, res);
    SIM_CHECK_EQ(losses.size(), 6U);
    for (const RegimentLoss& l : losses) {
        SIM_CHECK_EQ(l.dead, 0);
        SIM_CHECK_EQ(l.remaining, c.find_unit(l.unit_key)->men);
        SIM_CHECK(l.status == UnitOutcome::Active);
        SIM_CHECK(!l.unit_key.empty());
    }
}

SIM_TEST_MAIN("sim_imperium")
