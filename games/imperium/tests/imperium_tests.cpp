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

SIM_TEST(session_preview_has_no_side_effects) {
    const std::string text = read_file_text(IMPERIUM_CONTENT_DIR "/scenarios/two_fords/two_fords.json");
    auto created = Session::create(StartSpec{"s9", "two_fords", text, "east_reserve", 42});
    SIM_CHECK(created.ok());
    auto session = std::move(created.value());
    const View before = session->query().value();

    // A valid two-step draft: set_plan(west_advance) then commit_orders.
    std::vector<CommandEnvelope> valid = {
        envelope("s9", 0, "d1", "set_plan", {{"variant", "west_advance"}}),
        envelope("s9", 1, "d2", "commit_orders"),
    };
    auto forecast = session->preview(valid);
    SIM_CHECK(forecast.ok());
    SIM_CHECK(forecast.value().ok);
    SIM_CHECK(forecast.value().phase == SessionPhase::Resolving);
    SIM_CHECK_EQ(forecast.value().revision, 2U);
    SIM_CHECK_EQ(forecast.value().variant, std::string("west_advance"));

    // A draft with a wrong phase at step 3 reports the first error at simulated state (rev 2, resolving).
    std::vector<CommandEnvelope> bad = valid;
    bad.push_back(envelope("s9", 2, "d3", "commit_plan"));
    auto bad_forecast = session->preview(bad);
    SIM_CHECK(bad_forecast.ok());
    SIM_CHECK(!bad_forecast.value().ok);
    SIM_CHECK(bad_forecast.value().error.code == ErrorCode::WrongPhase);
    SIM_CHECK(bad_forecast.value().phase == SessionPhase::Resolving);
    SIM_CHECK_EQ(bad_forecast.value().revision, 2U);
    SIM_CHECK_EQ(bad_forecast.value().variant, std::string("west_advance"));

    // Stale revision and unknown variant are reported by preview just like by submit.
    auto stale = session->preview({envelope("s9", 5, "d4", "commit_orders")});
    SIM_CHECK(!stale.value().ok && stale.value().error.code == ErrorCode::StaleRevision);
    auto unknown = session->preview({envelope("s9", 0, "d5", "set_plan", {{"variant", "nope"}})});
    SIM_CHECK(!unknown.value().ok && unknown.value().error.code == ErrorCode::InvalidReference);

    // 100 previews do not bump revision, variant, receipts or the battle frame.
    for (int i = 0; i < 100; ++i) {
        auto r = session->preview(valid);
        SIM_CHECK(r.ok() && r.value().ok);
    }
    const View after = session->query().value();
    SIM_CHECK_EQ(after.revision, before.revision);
    SIM_CHECK_EQ(after.variant, before.variant);
    SIM_CHECK(after.phase == before.phase);
    sim::tactics::Frame frame;
    SIM_CHECK(session->write_frame(frame).ok());
    SIM_CHECK_EQ(frame.tick, 0);
    // And the same valid batch submitted for real now succeeds from the original revision 0.
    auto receipt = session->submit(valid[0]);
    SIM_CHECK(receipt.ok() && receipt.value().revision == 1U);
    auto receipt2 = session->submit(valid[1]);
    SIM_CHECK(receipt2.ok() && receipt2.value().revision == 2U);
}

SIM_TEST(session_snapshot_restore_continues_identically) {
    const std::string text = read_file_text(IMPERIUM_CONTENT_DIR "/scenarios/two_fords/two_fords.json");
    auto created = Session::create(StartSpec{"s7", "two_fords", text, "west_advance", 42});
    SIM_CHECK(created.ok());
    auto session = std::move(created.value());
    // Advance to tick 150 of the battle: commit_orders (rev 0->1), resolving->deployment (rev 2),
    // commit_plan (rev 2->3), then 150 battle ticks without revision changes.
    auto r1 = session->submit(envelope("s7", 0, "s7-1", "commit_orders"));
    SIM_CHECK(r1.ok());
    SIM_CHECK_EQ(r1.value().revision, 1U);
    auto dep = session->advance(1);
    SIM_CHECK(dep.ok() && dep.value().phase == SessionPhase::Deployment && dep.value().revision == 2U);
    auto r2 = session->submit(envelope("s7", 2, "s7-2", "commit_plan"));
    SIM_CHECK(r2.ok());
    auto mid = session->advance(150);
    SIM_CHECK(mid.ok());
    SIM_CHECK(mid.value().phase == SessionPhase::Fighting);
    SIM_CHECK_EQ(mid.value().battle_tick, 150);
    SIM_CHECK_EQ(mid.value().revision, 3U);

    sim::tactics::Frame frame_before;
    SIM_CHECK(session->write_frame(frame_before).ok());
    auto snap = session->snapshot();
    SIM_CHECK(snap.ok());
    SIM_CHECK(!snap.value().empty());

    // Restore into a new session id.
    auto restored_res = Session::restore(snap.value(), "s7-restored");
    SIM_CHECK(restored_res.ok());
    auto restored = std::move(restored_res.value());
    const View rv = restored->query().value();
    SIM_CHECK_EQ(rv.session_id, std::string("s7-restored"));
    SIM_CHECK(rv.phase == SessionPhase::Fighting);
    SIM_CHECK_EQ(rv.revision, 3U);
    SIM_CHECK_EQ(rv.variant, std::string("west_advance"));
    SIM_CHECK_EQ(rv.battle_tick, 150);
    SIM_CHECK_EQ(rv.seed, 42ULL);
    // Same frame right after restore.
    sim::tactics::Frame frame_after;
    SIM_CHECK(restored->write_frame(frame_after).ok());
    SIM_CHECK_EQ(frame_after.tick, frame_before.tick);
    SIM_CHECK_EQ(frame_after.items.size(), frame_before.items.size());
    for (std::size_t i = 0; i < frame_before.items.size(); ++i) {
        SIM_CHECK_EQ(frame_after.items[i].token, frame_before.items[i].token);
        SIM_CHECK_EQ(frame_after.items[i].x_mm, frame_before.items[i].x_mm);
        SIM_CHECK_EQ(frame_after.items[i].y_mm, frame_before.items[i].y_mm);
        SIM_CHECK_EQ(frame_after.items[i].men, frame_before.items[i].men);
        SIM_CHECK_EQ(frame_after.items[i].morale_milli, frame_before.items[i].morale_milli);
    }
    // Receipts survive the snapshot: repeating an already accepted request returns the stored receipt.
    auto dup = restored->submit(envelope("s7-restored", 0, "s7-1", "commit_orders"));
    SIM_CHECK(dup.ok());
    SIM_CHECK(dup.value().duplicate);
    SIM_CHECK_EQ(dup.value().revision, 1U);
    SIM_CHECK_EQ(restored->query().value().revision, 3U);
    // Continue the restored session to the end: the result matches the original plan checksum.
    auto end = restored->advance(100000);
    SIM_CHECK(end.ok());
    SIM_CHECK(end.value().phase == SessionPhase::Report);
    SIM_CHECK_EQ(end.value().battle_tick, 4542);
    SIM_CHECK_EQ(end.value().revision, 4U);
    const View rv_end = restored->query().value();
    SIM_CHECK_EQ(rv_end.checksum, 0xd4f96218e10d1be5ULL);
    SIM_CHECK_EQ(rv_end.winner, 0);
    auto accept = restored->submit(envelope("s7-restored", 4, "s7-3", "accept_report"));
    SIM_CHECK(accept.ok() && accept.value().phase == SessionPhase::Finished && accept.value().revision == 5U);
    // A tampered image is rejected by the container checksum before any state is created.
    std::vector<std::uint8_t> broken = snap.value();
    broken.back() ^= 0x5A;
    SIM_CHECK(!Session::restore(broken, "s8").ok());
}

SIM_TEST_MAIN("sim_imperium")
