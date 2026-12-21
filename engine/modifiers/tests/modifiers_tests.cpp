#include "foundation/test.hpp"
#include "modifiers/modifiers.hpp"

using namespace sim::modifiers;

SIM_TEST(modifiers_gdd_example_17_25) {
    Registry r;
    StatSpec spec;
    spec.key = "defense";
    spec.min_milli = 0;
    spec.max_milli = 1000000;
    const StatId defense = r.add_stat(spec);
    r.add_group({"stack_default", StackMode::Stack, {}});
    const ModifierDef* add = r.add_def({"base:shield_wall_add", defense, Op::Add, 2000, "stack_default", 10, kPhaseCombat});
    const ModifierDef* pct = r.add_def({"base:shield_wall_pct", defense, Op::PctBp, 2500, "stack_default", 5, kPhaseCombat});
    const ModifierDef* mul = r.add_def({"base:height_defense", defense, Op::MulBp, 11500, "stack_default", 10, kPhaseCombat});
    std::vector<ActiveModifier> mods = {
        {add, "unit:swordsmen", "reg:1", 1, 0, 0, false},
        {pct, "unit:swordsmen", "reg:1", 2, 0, 0, false},
        {mul, "terrain:hill", "reg:1", 3, 0, 0, false},
    };
    const StatExplanation ex = evaluate(r, defense, 10000, mods, kPhaseCombat, 0);
    SIM_CHECK_EQ(ex.value, 17250LL);  // (10 + 2) * 1.25 * 1.15 = 17.25
    // Reading the same modifiers in a different order gives the same result.
    std::vector<ActiveModifier> reversed(mods.rbegin(), mods.rend());
    SIM_CHECK_EQ(evaluate(r, defense, 10000, reversed, kPhaseCombat, 0).value, 17250LL);
    // Applied order: adds first, then pct, then mul regardless of input order.
    SIM_CHECK_EQ(ex.applied[0].def_id, std::string("base:shield_wall_add"));
    SIM_CHECK_EQ(ex.applied[1].def_id, std::string("base:shield_wall_pct"));
    SIM_CHECK_EQ(ex.applied[2].def_id, std::string("base:height_defense"));
    SIM_CHECK_EQ(ex.applied[2].before, 15000LL);
    SIM_CHECK_EQ(ex.applied[2].after, 17250LL);
}

SIM_TEST(modifiers_unique_group_priority_and_tiebreak) {
    Registry r;
    StatId s = r.add_stat({"speed", 0, 1000000});
    r.add_group({"terrain_speed", StackMode::Unique, {}});
    const ModifierDef* low = r.add_def({"base:forest_slow", s, Op::MulBp, 8000, "terrain_speed", 5, kPhaseCombat});
    const ModifierDef* high = r.add_def({"base:river_slow", s, Op::MulBp, 7000, "terrain_speed", 10, kPhaseCombat});
    const ModifierDef* same = r.add_def({"base:aaa_slow", s, Op::MulBp, 9000, "terrain_speed", 10, kPhaseCombat});
    std::vector<ActiveModifier> mods = {
        {low, "t", "u", 1, 0, 0, false},
        {high, "t", "u", 2, 0, 0, false},
        {same, "t", "u", 3, 0, 0, false},
    };
    const StatExplanation ex = evaluate(r, s, 100000, mods, kPhaseCombat, 0);
    // Same priority 10: smaller definition id ("base:aaa_slow") wins.
    SIM_CHECK_EQ(ex.value, 90000LL);
    SIM_CHECK_EQ(ex.applied.size(), 1U);
    SIM_CHECK_EQ(ex.excluded.size(), 2U);
    SIM_CHECK_EQ(ex.excluded[0].reason, std::string("unique_shadowed"));
}

SIM_TEST(modifiers_refresh_extends_without_stacking) {
    Registry r;
    StatId s = r.add_stat({"relations", -100000, 100000});
    r.add_group({"diplomacy", StackMode::Refresh, {}});
    const ModifierDef* d = r.add_def({"base:embassy", s, Op::Add, 15000, "diplomacy", 0, kPhaseCampaign});
    std::vector<ActiveModifier> mods = {
        {d, "rome->carthage", "pair", 1, 1, 9, true},   // active seasons [1, 9)
        {d, "rome->carthage", "pair", 2, 5, 13, true},  // refresh in season 5 extends to 13
    };
    SIM_CHECK_EQ(evaluate(r, s, 0, mods, kPhaseCampaign, 6).value, 15000LL);
    SIM_CHECK_EQ(evaluate(r, s, 0, mods, kPhaseCampaign, 6).applied.size(), 1U);
    // Before expiration the effect is still live.
    SIM_CHECK_EQ(evaluate(r, s, 0, mods, kPhaseCampaign, 12).value, 15000LL);
    // After the extended end [1,13) it disappears.
    SIM_CHECK_EQ(evaluate(r, s, 0, mods, kPhaseCampaign, 13).value, 0LL);
    // Without refresh stacking it would have summed to +30.
    SIM_CHECK(evaluate(r, s, 0, mods, kPhaseCampaign, 12).applied.size() == 1U);
}

SIM_TEST(modifiers_incompatible_groups_and_phases) {
    Registry r;
    StatId s = r.add_stat({"defense", 0, 1000000});
    r.add_group({"terrain_height", StackMode::Unique, {}});
    r.add_group({"terrain_forest", StackMode::Unique, {"terrain_height"}});
    const ModifierDef* height = r.add_def({"base:height_defense", s, Op::MulBp, 11500, "terrain_height", 10, kPhaseCombat});
    const ModifierDef* forest = r.add_def({"base:forest_cover", s, Op::MulBp, 11000, "terrain_forest", 20, kPhaseCombat});
    const ModifierDef* camp = r.add_def({"base:law_bonus", s, Op::Add, 1000, "terrain_height", 99, kPhaseCampaign});
    std::vector<ActiveModifier> mods = {
        {height, "hill", "u", 1, 0, 0, false},
        {forest, "woods", "u", 2, 0, 0, false},
        {camp, "law", "u", 3, 0, 0, false},
    };
    const StatExplanation ex = evaluate(r, s, 10000, mods, kPhaseCombat, 0);
    // Higher priority forest wins the incompatible pair; campaign effect is excluded by phase.
    SIM_CHECK_EQ(ex.value, 11000LL);
    SIM_CHECK_EQ(ex.applied.size(), 1U);
    bool phase_excluded = false, incompatible_excluded = false;
    for (const auto& e : ex.excluded) {
        if (e.def_id == "base:law_bonus" && e.reason == "phase") phase_excluded = true;
        if (e.def_id == "base:height_defense" && e.reason == "incompatible_group") incompatible_excluded = true;
    }
    SIM_CHECK(phase_excluded);
    SIM_CHECK(incompatible_excluded);
    // In the campaign phase only the campaign law applies; combat terrain effects are excluded by phase.
    SIM_CHECK_EQ(evaluate(r, s, 10000, mods, kPhaseCampaign, 0).value, 11000LL);
    SIM_CHECK_EQ(evaluate(r, s, 10000, mods, kPhaseCampaign, 0).applied.size(), 1U);
}

SIM_TEST(modifiers_duplicate_instance_counted_once) {
    Registry r;
    StatId s = r.add_stat({"morale", 0, 100000});
    r.add_group({"flat", StackMode::Stack, {}});
    const ModifierDef* d = r.add_def({"base:feast", s, Op::Add, 5000, "flat", 0, kPhaseCombat});
    std::vector<ActiveModifier> mods = {
        {d, "event:feast", "army", 77, 0, 0, false},
        {d, "event:feast", "army", 77, 0, 0, false},
    };
    const StatExplanation ex = evaluate(r, s, 50000, mods, kPhaseCombat, 0);
    SIM_CHECK_EQ(ex.value, 55000LL);
    SIM_CHECK_EQ(ex.excluded.size(), 1U);
    SIM_CHECK_EQ(ex.excluded[0].reason, std::string("duplicate_instance"));
}

SIM_TEST(modifiers_clamp_limits) {
    Registry r;
    StatId s = r.add_stat({"start_morale", 25000, 100000});
    r.add_group({"flat", StackMode::Stack, {}});
    const ModifierDef* down = r.add_def({"base:hunger", s, Op::Add, -15000, "flat", 0, kPhaseCombat});
    const ModifierDef* down2 = r.add_def({"base:crisis", s, Op::Add, -15000, "flat", 0, kPhaseCombat});
    std::vector<ActiveModifier> mods = {
        {down, "supply", "u", 1, 0, 0, false},
        {down2, "crisis", "u", 2, 0, 0, false},
    };
    // Slingers: base 45, hunger -15, crisis -15 => 15 before clamp => 25.
    SIM_CHECK_EQ(evaluate(r, s, 45000, mods, kPhaseCombat, 0).value, 25000LL);
    SIM_CHECK_EQ(evaluate(r, s, 100000, mods, kPhaseCombat, 0).value, 70000LL);
}

SIM_TEST_MAIN("sim_modifiers")
