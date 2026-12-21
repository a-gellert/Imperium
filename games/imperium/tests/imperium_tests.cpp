#include <filesystem>
#include <fstream>
#include <sstream>

#include "battle_rules/adapter.hpp"
#include "codecs/catalog.hpp"
#include "codecs/package_lock.hpp"
#include "codecs/package_source.hpp"
#include "scenario/game_content.hpp"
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

namespace {
// One roman regiment (`unit`) advances on a samnite line; returns the battle checksum (0 on error).
std::uint64_t duel(const Catalog& c, const char* unit, std::string* error = nullptr) {
    OrderSpec advance;
    advance.type = OrderType::Advance;
    advance.waypoints = {Vec2{180000, 185000}};
    SideSetup a;
    a.side = Side::A;
    a.regiments.push_back(entry(1, unit, "base:roman", 180000, 50000, 90000, advance));
    SideSetup b;
    b.side = Side::B;
    b.regiments.push_back(entry(11, "base:swordsmen", "base:samnite", 180000, 190000, 270000));
    auto built = build_battle_spec(c, FieldSpec{}, 4800, 1, 42, a, b);
    if (!built.ok()) {
        if (error) *error = built.error().key;
        return 0;
    }
    auto plan = [](const SideSetup& s) {
        BattlePlan p;
        p.side = s.side;
        for (const DeploymentEntry& e : s.regiments) {
            RegimentPlan rp;
            rp.token = e.token; rp.pos = e.pos; rp.heading_mdeg = e.heading_mdeg; rp.formation = e.formation; rp.order = e.order;
            p.regiments.push_back(rp);
        }
        return p;
    };
    auto created = Battle::create(built.value(), plan(a), plan(b));
    if (!created.ok()) return 0;
    Battle battle = std::move(created.value());
    battle.run();
    return battle.finished() ? battle.result().checksum : 0;
}
}  // namespace

// Architecture §15 step 3: a new unit from a package, without rebuilding the game.
SIM_TEST(mod_package_adds_a_unit_to_the_real_catalog) {
    const std::string base_dir = IMPERIUM_CONTENT_DIR "/base";
    const std::string guard_dir = IMPERIUM_CONTENT_DIR "/examples/campanian_guard";
    auto base_only = load_base_catalog(base_dir);
    auto modded = load_catalog({base_dir, guard_dir});
    SIM_CHECK(base_only.ok());
    SIM_CHECK(modded.ok());
    const Catalog& b = base_only.value();
    const Catalog& m = modded.value();

    SIM_CHECK(b.find_unit("campanian_guard:guard") == nullptr);
    SIM_CHECK_EQ(m.packages().size(), 2U);
    SIM_CHECK_EQ(m.packages()[0], std::string("base@1.0.0"));
    SIM_CHECK_EQ(m.packages()[1], std::string("campanian_guard@1.0.0"));

    // Spec check (architecture §9): price 42, upkeep 3, morale 68, the rest from base:spearmen.
    const UnitDef* guard = m.find_unit("campanian_guard:guard");
    const UnitDef* spear = m.find_unit("base:spearmen");
    SIM_CHECK(guard != nullptr && spear != nullptr);
    SIM_CHECK_EQ(guard->cost_gold_milli, 42000LL);
    SIM_CHECK_EQ(guard->upkeep_gold_milli, 3000LL);
    SIM_CHECK_EQ(guard->morale_milli, 68000LL);
    SIM_CHECK_EQ(guard->men, spear->men);
    SIM_CHECK_EQ(guard->attack_milli, spear->attack_milli);
    SIM_CHECK_EQ(guard->defense_milli, spear->defense_milli);
    SIM_CHECK_EQ(guard->speed_mm_per_tick, spear->speed_mm_per_tick);
    SIM_CHECK_EQ(guard->traits, spear->traits);
    SIM_CHECK_EQ(guard->tactics_role, std::string("spearmen"));
    SIM_CHECK_EQ(guard->ai_role, std::string("line_infantry"));
    SIM_CHECK_EQ(guard->recruit_weight_bp, 11000);  // weight 1.10
    SIM_CHECK_EQ(guard->package, std::string("campanian_guard@1.0.0"));
    SIM_CHECK_EQ(guard->name_key, std::string("campanian_guard.guard"));

    // The roman roster lists the guard once; other schools do not get it.
    const RosterDef* roman = m.find_roster("base:roman_roster");
    SIM_CHECK(roman != nullptr);
    int guards = 0;
    for (const std::string& k : roman->unit_keys) guards += k == "campanian_guard:guard" ? 1 : 0;
    SIM_CHECK_EQ(guards, 1);
    SIM_CHECK(m.can_recruit("base:roman", "campanian_guard:guard"));
    SIM_CHECK(!m.can_recruit("base:samnite", "campanian_guard:guard"));
    SIM_CHECK(!b.can_recruit("base:roman", "campanian_guard:guard"));

    // Base units keep their dense ids when a mod is added after the base.
    for (const UnitDef& u : b.units()) SIM_CHECK_EQ(m.find_unit(u.key)->type_id, u.type_id);

    // The guard fights: deterministic, and its stats change the outcome against plain spearmen.
    const std::uint64_t with_guard = duel(m, "campanian_guard:guard");
    SIM_CHECK(with_guard != 0);
    SIM_CHECK_EQ(duel(m, "campanian_guard:guard"), with_guard);
    SIM_CHECK(duel(m, "base:spearmen") != with_guard);
    // Without the mod the unit is unknown; a school outside its roster cannot field it.
    std::string error;
    SIM_CHECK_EQ(duel(b, "campanian_guard:guard", &error), 0ULL);
    SIM_CHECK_EQ(error, std::string("unknown_unit"));
}

SIM_TEST(adapter_rejects_units_outside_the_school_roster) {
    auto loaded = load_catalog({IMPERIUM_CONTENT_DIR "/base", IMPERIUM_CONTENT_DIR "/examples/campanian_guard"});
    SIM_CHECK(loaded.ok());
    SideSetup a;
    a.side = Side::A;
    a.regiments.push_back(entry(1, "campanian_guard:guard", "base:samnite", 100000, 50000, 90000));
    SideSetup b;
    b.side = Side::B;
    b.regiments.push_back(entry(11, "base:spearmen", "base:roman", 100000, 190000, 270000));
    auto r = build_battle_spec(loaded.value(), FieldSpec{}, 4800, 1, 42, a, b);
    SIM_CHECK(!r.ok());
    SIM_CHECK_EQ(r.error().key, std::string("not_in_roster"));
}

SIM_TEST(catalog_load_errors_leave_nothing_behind) {
    // A mod alone, without its base, is rejected by the dependency check.
    auto no_base = load_catalog({IMPERIUM_CONTENT_DIR "/examples/campanian_guard"});
    SIM_CHECK(!no_base.ok());
    // A missing directory names the file.
    auto missing = load_catalog({IMPERIUM_CONTENT_DIR "/no_such_package"});
    SIM_CHECK(!missing.ok());
    SIM_CHECK_EQ(missing.error().key, std::string("file_not_found"));
    // The same package twice.
    auto twice = load_catalog({IMPERIUM_CONTENT_DIR "/base", IMPERIUM_CONTENT_DIR "/base"});
    SIM_CHECK(!twice.ok());
}

// Architecture §9 example check of the reward event, on the real base plus the example mod.
SIM_TEST(guard_reward_event_follows_the_spec) {
    auto loaded = load_game_content({IMPERIUM_CONTENT_DIR "/base", IMPERIUM_CONTENT_DIR "/examples/campanian_guard"});
    SIM_CHECK(loaded.ok());
    const GameContent& gc = loaded.value();
    const EventDef* veterans = gc.events.find("campanian_guard:veterans");
    SIM_CHECK(veterans != nullptr);
    SIM_CHECK_EQ(veterans->cooldown, 8U);
    SIM_CHECK_EQ(veterans->choices.size(), 2U);

    CountryProjection rome;
    rome.country_id = 1;
    rome.capital_loyalty = 98;
    rome.unit_keys = {"base:swordsmen"};
    EventState state;
    // No guard in the army: the event does not fire.
    rome.gold_milli = 15000;
    SIM_CHECK(pick_event(gc.events, "season_start", rome, state, 3, 42) == nullptr);
    rome.unit_keys.push_back("campanian_guard:guard");
    SIM_CHECK(pick_event(gc.events, "season_start", rome, state, 3, 42) == veterans);
    SIM_CHECK(pick_event(gc.events, "season_end", rome, state, 3, 42) == nullptr);

    // 14 gold: paying is unavailable, declining always is.
    rome.gold_milli = 14000;
    std::vector<std::size_t> avail = available_choices(*veterans, rome);
    SIM_CHECK_EQ(avail.size(), 1U);
    SIM_CHECK_EQ(avail[0], 1U);
    auto refused = resolve_choice(*veterans, 0, rome);
    SIM_CHECK(!refused.ok());
    SIM_CHECK(refused.error().code == ErrorCode::InsufficientResource);
    auto declined = resolve_choice(*veterans, 1, rome);
    SIM_CHECK(declined.ok() && declined.value().gold_milli == 0 && declined.value().capital_loyalty == 0);

    // 15 gold: after paying 0 is left; loyalty grows by 5 but stops at 100.
    rome.gold_milli = 15000;
    SIM_CHECK_EQ(available_choices(*veterans, rome).size(), 2U);
    auto paid = resolve_choice(*veterans, 0, rome);
    SIM_CHECK(paid.ok());
    SIM_CHECK_EQ(paid.value().gold_milli, -15000LL);
    SIM_CHECK_EQ(paid.value().capital_loyalty, 2);
    sim::strategy::Ledger ledger;
    const auto treasury = ledger.open_account("country:1:gold", sim::strategy::Currency::Gold);
    const auto mint = ledger.system_account(sim::strategy::Currency::Gold);
    SIM_CHECK(ledger.post(sim::strategy::Currency::Gold, mint, treasury, 15000, "start", 3).ok());
    std::int32_t loyalty = rome.capital_loyalty;
    SIM_CHECK(apply_changes(*veterans, paid.value(), ledger, treasury, loyalty, 3).ok());
    SIM_CHECK_EQ(ledger.balance(treasury), 0LL);
    SIM_CHECK_EQ(loyalty, 100);
    SIM_CHECK(ledger.balanced());
    SIM_CHECK_EQ(ledger.postings().back().reason_id, std::string("event:campanian_guard:veterans"));
    // Applying the same payment again would overdraw: the Ledger refuses and loyalty stays.
    loyalty = 50;
    SIM_CHECK(!apply_changes(*veterans, paid.value(), ledger, treasury, loyalty, 3).ok());
    SIM_CHECK_EQ(loyalty, 50);

    // Cooldown 8: fired in season 3, back in season 11; the term survives a save and reload.
    state.fired(*veterans, rome.country_id, 3);
    auto reloaded = EventState::decode(state.encode());
    SIM_CHECK(reloaded.ok());
    SIM_CHECK_EQ(reloaded.value().size(), 1U);
    for (std::uint32_t season = 3; season <= 11; ++season) {
        const bool expect = season >= 11;
        SIM_CHECK_EQ(reloaded.value().ready(veterans->key, 1, season), expect);
        SIM_CHECK_EQ(pick_event(gc.events, "season_start", rome, reloaded.value(), season, 42) != nullptr, expect);
    }
    SIM_CHECK(reloaded.value().ready(veterans->key, 2, 4));  // other countries are not affected
    std::vector<std::uint8_t> broken = state.encode();
    broken.pop_back();
    SIM_CHECK(!EventState::decode(broken).ok());

    // Without the mod there is no event.
    auto base_only = load_game_content({IMPERIUM_CONTENT_DIR "/base"});
    SIM_CHECK(base_only.ok() && base_only.value().events.events().empty());
}

namespace {
// Compiles the base package plus in-memory addon files; returns the error key or "ok".
std::string compile_with_events(const std::vector<std::string>& event_docs, GameContent* out = nullptr) {
    auto base = read_package_dir(IMPERIUM_CONTENT_DIR "/base");
    if (!base.ok()) return "base:" + base.error().key;
    std::string list;
    std::vector<sim::content::PackageFile> addon;
    for (std::size_t i = 0; i < event_docs.size(); ++i) {
        const std::string name = "e" + std::to_string(i) + ".json";
        list += (i ? ",\"" : "\"") + name + "\"";
        auto edoc = sim::content::Json::parse(event_docs[i]);
        if (!edoc.ok()) return "json";
        addon.push_back(sim::content::PackageFile{"t", name, edoc.value()});
    }
    auto mdoc = sim::content::Json::parse(
        R"({"id":"t","version":"1.0.0","mod_api":1,"kind":"addon","requires":[{"id":"base","version":">=1.0.0"}],"files":[)" + list + "]}");
    auto manifest = sim::content::parse_manifest(mdoc.value());
    std::map<std::string, std::vector<sim::content::PackageFile>> files;
    files[base.value().manifest.key()] = base.value().files;
    files[manifest.value().key()] = addon;
    auto profile = sim::content::resolve_packages({base.value().manifest, manifest.value()},
                                                  {base.value().manifest.key(), manifest.value().key()});
    if (!profile.ok()) return profile.error().key;
    auto resolved = sim::content::resolve_content(profile.value().ordered, files);
    if (!resolved.ok()) return resolved.error().key;
    auto catalog = compile_catalog(resolved.value(), {});
    if (!catalog.ok()) return catalog.error().key;
    auto events = compile_events(resolved.value(), catalog.value());
    if (!events.ok()) return events.error().key;
    if (out) *out = GameContent{catalog.value(), events.value(), Localization{}};
    return "ok";
}

std::string compile_with_event(const std::string& event_json, GameContent* out = nullptr) {
    return compile_with_events({event_json}, out);
}

std::string simple_event(const char* id, int priority, int weight) {
    return std::string(R"({"type":"event","id":")") + id + R"(","trigger":"season_start","scope":"country","title_key":"t.x","cooldown":2,"priority":)" +
           std::to_string(priority) + R"(,"weight":)" + std::to_string(weight) + R"(,"choices":[{"label_key":"t.ok","effects":[]}]})";
}
}  // namespace

SIM_TEST(event_definitions_are_validated) {
    const std::string head = R"({"type":"event","id":"t:e","trigger":"season_start","scope":"country","title_key":"t.e",)";
    auto ev = [&](const std::string& rest) { return compile_with_event(head + rest + "}"); };
    SIM_CHECK_EQ(ev(R"("choices":[{"label_key":"t.ok","effects":[]}])"), std::string("ok"));
    // Unknown operations block the package.
    SIM_CHECK_EQ(ev(R"("when":{"op":"has_wonder"},"choices":[{"label_key":"t.ok","effects":[]}])"), std::string("unknown_condition"));
    SIM_CHECK_EQ(ev(R"("choices":[{"label_key":"t.ok","effects":[{"op":"add_wonder","amount":1}]}])"), std::string("unknown_effect"));
    // References and arguments.
    SIM_CHECK_EQ(ev(R"("when":{"op":"has_unit","id":"t:ghost"},"choices":[{"label_key":"t.ok","effects":[]}])"), std::string("unknown_unit"));
    SIM_CHECK_EQ(ev(R"("choices":[{"label_key":"t.ok","effects":[{"op":"spend_gold","amount":-3}]}])"), std::string("out_of_range"));
    SIM_CHECK_EQ(ev(R"("choices":[{"label_key":"t.ok","effects":[{"op":"spend_gold","amount":1.5}]}])"), std::string("out_of_range"));
    // A fired event can always be answered.
    SIM_CHECK_EQ(ev(R"("choices":[{"label_key":"t.pay","requires":{"op":"gold_at_least","amount":1},"effects":[]}])"),
                 std::string("no_unconditional_choice"));
    SIM_CHECK_EQ(ev(R"("choices":[])"), std::string("invalid_choices"));
    SIM_CHECK_EQ(compile_with_event(R"({"type":"event","id":"t:e","trigger":"on_battle","scope":"country","title_key":"t.e","choices":[{"label_key":"t.ok","effects":[]}]})"),
                 std::string("unsupported_trigger"));
    // Operation budget: 1 025 effects.
    std::string many = R"("choices":[{"label_key":"t.ok","effects":[)";
    for (int i = 0; i < 1025; ++i) many += std::string(i ? "," : "") + R"({"op":"add_gold","amount":1})";
    SIM_CHECK_EQ(ev(many + "]}]"), std::string("too_many_operations"));
    // Nested conditions evaluate as written.
    GameContent gc;
    SIM_CHECK_EQ(compile_with_event(head + R"("when":{"op":"all","of":[{"op":"has_unit","id":"base:slingers"},{"op":"not","of":{"op":"capital_loyalty_at_least","amount":50}}]},"choices":[{"label_key":"t.ok","effects":[]}]})", &gc),
                 std::string("ok"));
    CountryProjection p;
    p.unit_keys = {"base:slingers"};
    p.capital_loyalty = 40;
    SIM_CHECK(holds(gc.events.find("t:e")->when, p));
    p.capital_loyalty = 50;
    SIM_CHECK(!holds(gc.events.find("t:e")->when, p));
}

SIM_TEST(event_pick_is_deterministic_and_weighted) {
    // Two events of one priority, weights 1 and 3, plus a lower-priority one that never wins.
    GameContent gc;
    SIM_CHECK_EQ(compile_with_events({simple_event("t:b", 5, 3), simple_event("t:a", 5, 1), simple_event("t:low", 0, 1000)}, &gc),
                 std::string("ok"));
    CountryProjection p;
    p.country_id = 7;
    EventState state;
    int a = 0, b = 0, other = 0;
    for (std::uint32_t season = 1; season <= 400; ++season) {
        const EventDef* e = pick_event(gc.events, "season_start", p, state, season, 99);
        // Same inputs, same pick.
        SIM_CHECK(e == pick_event(gc.events, "season_start", p, state, season, 99));
        if (e == gc.events.find("t:a")) ++a;
        else if (e == gc.events.find("t:b")) ++b;
        else ++other;
    }
    SIM_CHECK_EQ(other, 0);
    SIM_CHECK(a + b == 400 && b > 2 * a && a > 50);  // about 1:3
    // A cooldown on the top events lets the lower priority through.
    state.fired(*gc.events.find("t:a"), 7, 1);
    state.fired(*gc.events.find("t:b"), 7, 1);
    SIM_CHECK(pick_event(gc.events, "season_start", p, state, 1, 99) == gc.events.find("t:low"));
    // Weight 0 everywhere: nothing fires.
    GameContent zero;
    SIM_CHECK_EQ(compile_with_event(R"({"type":"event","id":"t:z","trigger":"season_start","scope":"country","title_key":"t.z","weight":0,"choices":[{"label_key":"t.ok","effects":[]}]})", &zero),
                 std::string("ok"));
    SIM_CHECK(pick_event(zero.events, "season_start", p, state, 1, 99) == nullptr);
}

namespace {
namespace fs = std::filesystem;

// A scratch directory for one test, emptied first.
fs::path scratch(const char* name) {
    const fs::path dir = fs::temp_directory_path() / (std::string("imperium_tests_") + name);
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    return dir;
}

void replace_in_file(const fs::path& file, const std::string& from, const std::string& to) {
    std::string text = read_file_text(file.string());
    const std::size_t at = text.find(from);
    if (at != std::string::npos) text.replace(at, from.size(), to);
    std::ofstream(file, std::ios::binary | std::ios::trunc) << text;
}
}  // namespace

SIM_TEST(content_id_follows_exact_bytes) {
    const fs::path tmp = scratch("content_id");
    fs::copy(IMPERIUM_CONTENT_DIR "/examples/campanian_guard", tmp / "guard", fs::copy_options::recursive);
    auto original = read_package_dir(IMPERIUM_CONTENT_DIR "/examples/campanian_guard");
    auto copy = read_package_dir((tmp / "guard").string());
    SIM_CHECK(original.ok() && copy.ok());
    // The folder does not matter, the bytes do.
    SIM_CHECK_EQ(copy.value().content_id, original.value().content_id);
    SIM_CHECK_EQ(original.value().content_id.size(), 64U);
    // Same version number, one changed translation: another content id.
    replace_in_file(tmp / "guard" / "locales" / "en.json", "Campanian Guard", "Campanian Guards");
    auto edited = read_package_dir((tmp / "guard").string());
    SIM_CHECK(edited.ok() && edited.value().manifest.key() == original.value().manifest.key());
    SIM_CHECK(edited.value().content_id != original.value().content_id);
    // ...but the same game data: translations do not change the sim fingerprint.
    auto a = load_packages({IMPERIUM_CONTENT_DIR "/base", IMPERIUM_CONTENT_DIR "/examples/campanian_guard"});
    auto b = load_packages({IMPERIUM_CONTENT_DIR "/base", (tmp / "guard").string()});
    SIM_CHECK(a.ok() && b.ok());
    SIM_CHECK_EQ(a.value().sim_fingerprint, b.value().sim_fingerprint);
    // A balance change does.
    replace_in_file(tmp / "guard" / "units" / "guard.json", "\"cost_gold\": 42", "\"cost_gold\": 41");
    auto c = load_packages({IMPERIUM_CONTENT_DIR "/base", (tmp / "guard").string()});
    SIM_CHECK(c.ok());
    SIM_CHECK(c.value().sim_fingerprint != a.value().sim_fingerprint);
    auto base_only = load_packages({IMPERIUM_CONTENT_DIR "/base"});
    SIM_CHECK(base_only.ok() && base_only.value().sim_fingerprint != a.value().sim_fingerprint);
}

SIM_TEST(campaign_opens_from_the_archive_after_the_mod_is_gone) {
    const fs::path tmp = scratch("archive");
    const fs::path mods = tmp / "mods";
    const fs::path store = tmp / "package_store";
    fs::create_directories(mods);
    fs::copy(IMPERIUM_CONTENT_DIR "/examples/campanian_guard", mods / "campanian_guard", fs::copy_options::recursive);
    const std::string base_dir = IMPERIUM_CONTENT_DIR "/base";
    const std::string guard_dir = (mods / "campanian_guard").string();

    auto loaded = load_packages({base_dir, guard_dir});
    SIM_CHECK(loaded.ok());
    const ModsLock lock = make_lock(loaded.value());
    SIM_CHECK_EQ(lock.packages.size(), 2U);
    SIM_CHECK_EQ(lock.packages[0].id, std::string("base"));
    SIM_CHECK_EQ(lock.packages[1].id, std::string("campanian_guard"));
    SIM_CHECK_EQ(lock.sim_fingerprint, loaded.value().sim_fingerprint);

    // The lock survives its JSON form.
    auto text = lock_to_json(lock).dump(2);
    auto reparsed = sim::content::Json::parse(text);
    SIM_CHECK(reparsed.ok());
    auto lock2 = lock_from_json(reparsed.value());
    SIM_CHECK(lock2.ok());
    SIM_CHECK_EQ(lock2.value().packages[1].content_id, lock.packages[1].content_id);
    SIM_CHECK_EQ(lock2.value().sim_fingerprint, lock.sim_fingerprint);

    // Archive, twice: the second time only checks.
    SIM_CHECK(archive_packages(loaded.value(), store.string()).ok());
    SIM_CHECK(archive_packages(loaded.value(), store.string()).ok());
    SIM_CHECK(fs::exists(store / lock.packages[1].content_id / "units" / "guard.json"));
    SIM_CHECK(!fs::exists(store / (lock.packages[1].content_id + ".tmp")));

    // The mod is removed from the mods folder: the campaign still opens from the archive.
    fs::remove_all(mods / "campanian_guard");
    auto reopened = load_locked(lock2.value(), store.string(), {});
    SIM_CHECK(reopened.ok());
    auto game = compile_game_content(reopened.value());
    SIM_CHECK(game.ok() && game.value().catalog.find_unit("campanian_guard:guard") != nullptr);
    SIM_CHECK(game.value().events.find("campanian_guard:veterans") != nullptr);

    // No archive: an installed copy with the same bytes is accepted...
    auto from_installed = load_locked(lock, "", {base_dir, IMPERIUM_CONTENT_DIR "/examples/campanian_guard"});
    SIM_CHECK(from_installed.ok());
    // ...an updated copy of the same version is not substituted.
    fs::copy(IMPERIUM_CONTENT_DIR "/examples/campanian_guard", mods / "campanian_guard", fs::copy_options::recursive);
    replace_in_file(mods / "campanian_guard" / "units" / "guard.json", "\"morale\": 68", "\"morale\": 70");
    auto substituted = load_locked(lock, "", {base_dir, guard_dir});
    SIM_CHECK(!substituted.ok());
    SIM_CHECK_EQ(substituted.error().key, std::string("package_unavailable"));
    SIM_CHECK_EQ(substituted.error().field, std::string("campanian_guard"));

    // A damaged archive entry is reported, never rewritten.
    replace_in_file(store / lock.packages[1].content_id / "units" / "guard.json", "\"morale\": 68", "\"morale\": 99");
    auto damaged = archive_packages(loaded.value(), store.string());
    SIM_CHECK(!damaged.ok());
    SIM_CHECK_EQ(damaged.error().key, std::string("archive_corrupted"));
    // ...and is not used to open the campaign.
    SIM_CHECK(!load_locked(lock, store.string(), {base_dir}).ok());

    // A lock with another fingerprint (data changed under the same bytes is impossible, so
    // tamper the lock itself) is refused.
    ModsLock wrong = lock;
    wrong.sim_fingerprint = std::string(64, '0');
    auto mismatch = load_locked(wrong, "", {base_dir, IMPERIUM_CONTENT_DIR "/examples/campanian_guard"});
    SIM_CHECK(!mismatch.ok());
    SIM_CHECK_EQ(mismatch.error().key, std::string("fingerprint_mismatch"));
    fs::remove_all(tmp);
}

SIM_TEST(translations_fall_back_and_never_touch_the_simulation) {
    auto game = load_game_content({IMPERIUM_CONTENT_DIR "/base", IMPERIUM_CONTENT_DIR "/examples/campanian_guard"});
    SIM_CHECK(game.ok());
    const Localization& t = game.value().texts;
    const UnitDef* guard = game.value().catalog.find_unit("campanian_guard:guard");
    SIM_CHECK_EQ(t.text("ru", guard->name_key), std::string("Кампанская стража"));
    SIM_CHECK_EQ(t.text("en", guard->name_key), std::string("Campanian Guard"));
    SIM_CHECK_EQ(t.text("de", guard->name_key), std::string("Campanian Guard"));  // fallback language
    SIM_CHECK_EQ(t.text("ru", "unit.spearmen"), std::string("Копейщики"));
    SIM_CHECK_EQ(t.text("ru", "no.such.key"), std::string("no.such.key"));
    SIM_CHECK_EQ(t.text("ru", game.value().events.find("campanian_guard:veterans")->title_key),
                 std::string("Стража просит награду"));
    // Every school has its name and description in both languages.
    for (const SchoolDef& s : game.value().catalog.schools()) {
        SIM_CHECK(t.has("ru", s.name_key) && t.has("ru", s.description_key));
        SIM_CHECK(t.has("en", s.name_key) && t.has("en", s.description_key));
    }

    // A translation pack loaded later replaces texts and keeps the sim fingerprint.
    const fs::path tmp = scratch("locales");
    fs::create_directories(tmp / "lang_fix" / "locales");
    std::ofstream(tmp / "lang_fix" / "manifest.json")
        << R"({"id":"lang_fix","version":"1.0.0","mod_api":1,"kind":"addon","requires":[{"id":"base","version":">=1.0.0"}],"files":["locales/ru.json","locales/pt_BR.json"]})";
    std::ofstream(tmp / "lang_fix" / "locales" / "ru.json") << R"({"unit.spearmen":"Гастаты"})";
    std::ofstream(tmp / "lang_fix" / "locales" / "pt_BR.json") << R"({"unit.spearmen":"Lanceiros"})";
    auto with_pack = load_packages({IMPERIUM_CONTENT_DIR "/base", (tmp / "lang_fix").string()});
    auto plain = load_packages({IMPERIUM_CONTENT_DIR "/base"});
    SIM_CHECK(with_pack.ok() && plain.ok());
    SIM_CHECK_EQ(with_pack.value().sim_fingerprint, plain.value().sim_fingerprint);
    auto packed = compile_game_content(with_pack.value());
    SIM_CHECK(packed.ok());
    SIM_CHECK_EQ(packed.value().texts.text("ru", "unit.spearmen"), std::string("Гастаты"));
    SIM_CHECK_EQ(packed.value().texts.text("pt_BR", "unit.spearmen"), std::string("Lanceiros"));
    SIM_CHECK_EQ(packed.value().texts.text("ru", "unit.swordsmen"), std::string("Мечники"));

    // A unit without a fallback text blocks the package; so does a malformed table.
    fs::create_directories(tmp / "untranslated" / "units");
    std::ofstream(tmp / "untranslated" / "manifest.json")
        << R"({"id":"untranslated","version":"1.0.0","mod_api":1,"kind":"addon","requires":[{"id":"base","version":">=1.0.0"}],"files":["units/x.json"]})";
    std::ofstream(tmp / "untranslated" / "units" / "x.json")
        << R"({"type":"unit","id":"untranslated:x","extends":"base:spearmen","name_key":"untranslated.x"})";
    auto missing = load_game_content({IMPERIUM_CONTENT_DIR "/base", (tmp / "untranslated").string()});
    SIM_CHECK(!missing.ok());
    SIM_CHECK_EQ(missing.error().key, std::string("missing_translation"));
    std::ofstream(tmp / "lang_fix" / "locales" / "ru.json", std::ios::trunc) << R"({"unit.spearmen":5})";
    auto malformed = load_game_content({IMPERIUM_CONTENT_DIR "/base", (tmp / "lang_fix").string()});
    SIM_CHECK(!malformed.ok());
    SIM_CHECK_EQ(malformed.error().key, std::string("expected_string"));
    fs::remove_all(tmp);
}

SIM_TEST_MAIN("sim_imperium")
