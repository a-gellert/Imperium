#include <fstream>
#include <sstream>

#include "battle_rules/adapter.hpp"
#include "codecs/catalog.hpp"
#include "foundation/test.hpp"
#include "session/session.hpp"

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

namespace {
std::string read_file_text(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

CommandEnvelope envelope(std::string session, std::uint32_t expected_revision, std::string request_id,
                         std::string kind, std::map<std::string, std::string> payload = {}) {
    CommandEnvelope e;
    e.session_id = std::move(session);
    e.expected_revision = expected_revision;
    e.request_id = std::move(request_id);
    e.kind = std::move(kind);
    e.payload = std::move(payload);
    return e;
}

const sim::tactics::FrameItem* find_item(const sim::tactics::Frame& frame, std::uint64_t token) {
    for (const auto& it : frame.items) {
        if (it.token == token) return &it;
    }
    return nullptr;
}
}  // namespace

SIM_TEST(session_create_validation) {
    auto bad_json = Session::create(StartSpec{"s1", "two_fords", "", "", 42});
    SIM_CHECK(!bad_json.ok());
    SIM_CHECK_EQ(bad_json.error().key, std::string("missing_scenario_data"));
    const std::string text = read_file_text(IMPERIUM_CONTENT_DIR "/scenarios/two_fords/two_fords.json");
    SIM_CHECK(!text.empty());
    auto bad_variant = Session::create(StartSpec{"s1", "two_fords", text, "nope", 42});
    SIM_CHECK(!bad_variant.ok());
    SIM_CHECK_EQ(bad_variant.error().key, std::string("unknown_plan_variant"));
    auto ok = Session::create(StartSpec{"s1", "two_fords", text, "", 42});
    SIM_CHECK(ok.ok());
    auto view = ok.value()->query();
    SIM_CHECK(view.ok());
    SIM_CHECK(view.value().phase == SessionPhase::Planning);
    SIM_CHECK_EQ(view.value().revision, 0U);
    SIM_CHECK_EQ(view.value().variant, std::string("west_advance"));  // first declared variant
    SIM_CHECK_EQ(view.value().variants.size(), 2U);
}

SIM_TEST(session_lifecycle_contract_and_two_fords) {
    const std::string text = read_file_text(IMPERIUM_CONTENT_DIR "/scenarios/two_fords/two_fords.json");
    auto created = Session::create(StartSpec{"s7", "two_fords", text, "east_reserve", 42});
    SIM_CHECK(created.ok());
    auto session = std::move(created.value());

    // --- Planning: set_plan, idempotency, conflicts, stale revision, wrong phase ---
    auto r = session->submit(envelope("s7", 0, "s7-1", "set_plan", {{"variant", "west_advance"}}));
    SIM_CHECK(r.ok());
    SIM_CHECK_EQ(r.value().revision, 1U);
    SIM_CHECK(r.value().phase == SessionPhase::Planning);
    SIM_CHECK(!r.value().duplicate);
    SIM_CHECK_EQ(session->query().value().variant, std::string("west_advance"));

    // Identical repeat returns the original receipt without a revision bump.
    auto dup = session->submit(envelope("s7", 0, "s7-1", "set_plan", {{"variant", "west_advance"}}));
    SIM_CHECK(dup.ok());
    SIM_CHECK(dup.value().duplicate);
    SIM_CHECK_EQ(dup.value().revision, 1U);
    SIM_CHECK_EQ(session->query().value().revision, 1U);

    // Same request_id with a changed body: REQUEST_CONFLICT.
    auto conflict = session->submit(envelope("s7", 0, "s7-1", "set_plan", {{"variant", "east_reserve"}}));
    SIM_CHECK(!conflict.ok());
    SIM_CHECK(conflict.error().code == ErrorCode::RequestConflict);

    // Old revision with a fresh request id: STALE_REVISION.
    auto stale = session->submit(envelope("s7", 0, "s7-x", "set_plan", {{"variant", "east_reserve"}}));
    SIM_CHECK(!stale.ok());
    SIM_CHECK(stale.error().code == ErrorCode::StaleRevision);

    // Command not allowed in this phase: WRONG_PHASE.
    auto wrong = session->submit(envelope("s7", 1, "s7-y", "commit_plan"));
    SIM_CHECK(!wrong.ok());
    SIM_CHECK(wrong.error().code == ErrorCode::WrongPhase);

    // Other session_id is rejected.
    auto foreign = session->submit(envelope("s8", 1, "s8-1", "commit_orders"));
    SIM_CHECK(!foreign.ok());

    // --- commit_orders -> Resolving ---
    auto commit = session->submit(envelope("s7", 1, "s7-2", "commit_orders"));
    SIM_CHECK(commit.ok());
    SIM_CHECK_EQ(commit.value().revision, 2U);
    SIM_CHECK(commit.value().phase == SessionPhase::Resolving);

    // --- advance: Resolving -> Deployment (revision bumps on phase change) ---
    auto adv = session->advance(1);
    SIM_CHECK(adv.ok());
    SIM_CHECK(adv.value().phase == SessionPhase::Deployment);
    SIM_CHECK_EQ(adv.value().revision, 3U);
    SIM_CHECK_EQ(adv.value().battle_tick, 0);
    // Advance in Deployment changes nothing while waiting for the plan.
    auto adv_wait = session->advance(50);
    SIM_CHECK(adv_wait.ok());
    SIM_CHECK(adv_wait.value().phase == SessionPhase::Deployment);
    SIM_CHECK_EQ(adv_wait.value().revision, 3U);
    // Frame is available from the moment the encounter exists.
    sim::tactics::Frame frame;
    SIM_CHECK(session->write_frame(frame).ok());
    SIM_CHECK_EQ(frame.tick, 0);
    SIM_CHECK_EQ(frame.items.size(), 12U);

    // --- commit_plan -> Fighting ---
    auto plan = session->submit(envelope("s7", 3, "s7-3", "commit_plan"));
    SIM_CHECK(plan.ok());
    SIM_CHECK_EQ(plan.value().revision, 4U);
    SIM_CHECK(plan.value().phase == SessionPhase::Fighting);

    // advance(612) runs 612 battle ticks, no revision bump while fighting.
    auto a612 = session->advance(612);
    SIM_CHECK(a612.ok());
    SIM_CHECK_EQ(a612.value().battle_tick, 612);
    SIM_CHECK_EQ(a612.value().revision, 4U);
    SIM_CHECK(session->write_frame(frame).ok());
    const auto* cav612 = find_item(frame, 12);
    SIM_CHECK(cav612 != nullptr && cav612->y_mm == 120080);
    auto a1 = session->advance(1);
    SIM_CHECK(a1.ok());
    SIM_CHECK_EQ(a1.value().battle_tick, 613);
    SIM_CHECK(session->write_frame(frame).ok());
    const auto* cav613 = find_item(frame, 12);
    SIM_CHECK(cav613 != nullptr && cav613->y_mm == 119920);

    // Run the rest of the battle; reaching the end moves to Report with a revision bump.
    auto a_end = session->advance(100000);
    SIM_CHECK(a_end.ok());
    SIM_CHECK(a_end.value().battle_finished);
    SIM_CHECK(a_end.value().phase == SessionPhase::Report);
    SIM_CHECK_EQ(a_end.value().revision, 5U);
    SIM_CHECK_EQ(a_end.value().battle_tick, 4542);

    // --- Report: winner, checksum match battle_lab (west_advance, seed 42), accept_report -> Finished ---
    auto v = session->query();
    SIM_CHECK(v.ok());
    SIM_CHECK_EQ(v.value().winner, 0);  // side A wins by elimination in the west_advance plan
    SIM_CHECK_EQ(v.value().end_reason, std::string("elimination"));
    SIM_CHECK_EQ(v.value().checksum, 0xd4f96218e10d1be5ULL);

    auto accept = session->submit(envelope("s7", 5, "s7-4", "accept_report"));
    SIM_CHECK(accept.ok());
    SIM_CHECK_EQ(accept.value().revision, 6U);
    SIM_CHECK(accept.value().phase == SessionPhase::Finished);
    // Finished is terminal for this slice.
    auto late = session->submit(envelope("s7", 6, "s7-5", "commit_orders"));
    SIM_CHECK(!late.ok());
    SIM_CHECK(late.error().code == ErrorCode::WrongPhase);
}

SIM_TEST_MAIN("sim_imperium")
