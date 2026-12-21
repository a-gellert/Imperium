#include <algorithm>

#include "foundation/test.hpp"
#include "strategy/ledger.hpp"
#include "strategy/world.hpp"

using namespace sim::foundation;
using namespace sim::strategy;

namespace {
class FixedPolicy : public IEncounterPolicy {
public:
    explicit FixedPolicy(EncounterResult r) : result_(r) {}
    EncounterOutcome resolve(const EncounterRequest& req) override {
        requests.push_back(req);
        return EncounterOutcome{result_};
    }
    EncounterResult result_;
    std::vector<EncounterRequest> requests;
};

World make_chain3() {
    // Areas 0 - 1 - 2; country 0 owns area 0, country 1 owns area 1, country 2 owns area 2.
    World w;
    w.areas.resize(3);
    w.areas[0].owner = w.areas[0].controller = 0;
    w.areas[1].owner = w.areas[1].controller = 1;
    w.areas[2].owner = w.areas[2].controller = 2;
    w.areas[0].neighbors = {1};
    w.areas[1].neighbors = {0, 2};
    w.areas[2].neighbors = {1};
    w.hostile = {{false, true, false}, {true, false, false}, {false, false, false}};
    w.finalize();
    return w;
}

Army make_army(std::uint64_t id, CountryIndex country, AreaIndex area, std::int32_t initiative, std::int32_t cav_bp) {
    Army a;
    a.id = id;
    a.country = country;
    a.area = area;
    a.initiative = initiative;
    a.cavalry_share_bp = cav_bp;
    return a;
}
}  // namespace

SIM_TEST(ledger_double_entry_and_limits) {
    Ledger l;
    const AccountId a = l.open_account("country:a:gold", Currency::Gold);
    const AccountId b = l.open_account("country:b:gold", Currency::Gold);
    const AccountId sys = l.system_account(Currency::Gold);
    SIM_CHECK_EQ(l.open_account("country:a:gold", Currency::Gold), a);  // idempotent
    SIM_CHECK(l.balanced());
    // Mint taxes to A.
    SIM_CHECK(l.post(Currency::Gold, sys, a, 100000, "tax", 1).ok());
    SIM_CHECK_EQ(l.balance(a), 100000);
    SIM_CHECK_EQ(l.balance(sys), -100000);
    SIM_CHECK(l.balanced());
    // Transfer to B.
    SIM_CHECK(l.post(Currency::Gold, a, b, 40000, "tribute", 1).ok());
    SIM_CHECK_EQ(l.balance(a), 60000);
    SIM_CHECK_EQ(l.balance(b), 40000);
    // Overdraft on a state account is rejected without side effects.
    const std::size_t before = l.postings().size();
    const Status overdraft = l.post(Currency::Gold, b, a, 50000, "army", 1);
    SIM_CHECK(!overdraft.ok());
    SIM_CHECK(overdraft.error().code == ErrorCode::InsufficientResource);
    SIM_CHECK_EQ(l.balance(b), 40000);
    SIM_CHECK_EQ(l.balance(a), 60000);
    SIM_CHECK_EQ(l.postings().size(), before);
    // Invalid amounts and mismatched currencies.
    SIM_CHECK(!l.post(Currency::Gold, a, b, 0, "x", 1).ok());
    SIM_CHECK(!l.post(Currency::Gold, a, b, -5, "x", 1).ok());
    SIM_CHECK(!l.post(Currency::Grain, a, b, 10, "x", 1).ok());
    // System accounts may go negative (creation/destruction of resources).
    const AccountId grain = l.open_account("country:a:grain", Currency::Grain);
    const AccountId grain_sys = l.system_account(Currency::Grain);
    SIM_CHECK(l.post(Currency::Grain, grain_sys, grain, 12000, "harvest", 1).ok());
    SIM_CHECK_EQ(l.balance(grain), 12000);
    SIM_CHECK(l.balanced());
    SIM_CHECK(l.balanced());
}

SIM_TEST(edge_swap_priority_and_control_transfer) {
    World w = make_chain3();
    // A army id 10 in area 0 (cav 2000), B army id 20 in area 1 (cav 6000).
    w.armies.push_back(make_army(10, 0, 0, 5, 2000));
    w.armies.push_back(make_army(20, 1, 1, 5, 6000));
    FixedPolicy policy(EncounterResult::AttackerWins);
    const MovementStepReport rep = resolve_movement_step(w, {{10, 1}, {20, 0}}, policy);
    SIM_CHECK_EQ(rep.encounters.size(), 1U);
    const EncounterRequest& req = rep.encounters[0];
    SIM_CHECK(req.edge_swap);
    SIM_CHECK(req.defender_was_present);
    // B has the larger cavalry share, so the fight is at B's destination (area 0); B attacks.
    SIM_CHECK_EQ(req.area, 0U);
    SIM_CHECK_EQ(req.attacker_lead, 20ULL);
    SIM_CHECK_EQ(req.defender_lead, 10ULL);
    SIM_CHECK_EQ(req.attacker_country, 1U);
    SIM_CHECK_EQ(req.defender_country, 0U);
    SIM_CHECK_EQ(policy.requests.size(), 1U);
    // Control of area 0 passes to B; owner is preserved (GDD §08: owner stays until peace).
    SIM_CHECK_EQ(w.areas[0].controller, 1U);
    SIM_CHECK_EQ(w.areas[0].owner, 0U);
    SIM_CHECK_EQ(w.areas[1].controller, 1U);
    // Winners enter, loser is destroyed.
    SIM_CHECK(!w.find_army(10)->alive);
    SIM_CHECK(w.find_army(20)->alive);
    SIM_CHECK_EQ(w.find_army(20)->area, 0U);
    SIM_CHECK(w.frozen_areas.count(0) == 1);
    SIM_CHECK(w.frozen_armies.count(20) == 1 && w.frozen_armies.count(10) == 1);
    SIM_CHECK_EQ(w.next_encounter_id, 2ULL);
}

SIM_TEST(swap_site_tie_uses_destination_of_smaller_id) {
    World w = make_chain3();
    w.armies.push_back(make_army(10, 0, 0, 5, 3000));
    w.armies.push_back(make_army(20, 1, 1, 5, 3000));
    FixedPolicy policy(EncounterResult::Draw);
    const MovementStepReport rep = resolve_movement_step(w, {{10, 1}, {20, 0}}, policy);
    SIM_CHECK_EQ(rep.encounters.size(), 1U);
    // Equal cavalry share: the destination of the smaller army ID (10 -> area 1) hosts the fight.
    SIM_CHECK_EQ(rep.encounters[0].area, 1U);
    SIM_CHECK_EQ(rep.encounters[0].attacker_lead, 10ULL);
    SIM_CHECK_EQ(rep.encounters[0].defender_lead, 20ULL);
    // Draw: no control change, nobody destroyed or moved.
    SIM_CHECK_EQ(w.areas[1].controller, 1U);
    SIM_CHECK(w.find_army(10)->alive && w.find_army(20)->alive);
    SIM_CHECK_EQ(w.find_army(10)->area, 0U);
    SIM_CHECK_EQ(w.find_army(20)->area, 1U);
}

SIM_TEST(empty_area_simultaneous_entry_has_no_defence_advantage) {
    World w = make_chain3();
    w.areas[2].owner = w.areas[2].controller = 2;
    w.hostile[1][2] = w.hostile[2][1] = true;
    w.finalize();
    // B (id 20, initiative 3) and C (id 30, initiative 5) enter empty area 2 simultaneously.
    w.armies.push_back(make_army(20, 1, 1, 3, 0));
    w.armies.push_back(make_army(30, 2, 1, 5, 0));
    FixedPolicy policy(EncounterResult::AttackerWins);
    const MovementStepReport rep = resolve_movement_step(w, {{20, 2}, {30, 2}}, policy);
    SIM_CHECK_EQ(rep.encounters.size(), 1U);
    const EncounterRequest& req = rep.encounters[0];
    SIM_CHECK(!req.edge_swap);
    SIM_CHECK(!req.defender_was_present);
    // Higher initiative (30, country C) becomes the first side; the hostile entrant (20, country B) attacks.
    SIM_CHECK_EQ(req.defender_lead, 30ULL);
    SIM_CHECK_EQ(req.attacker_lead, 20ULL);
    SIM_CHECK_EQ(req.attacker_country, 1U);
    SIM_CHECK_EQ(policy.requests.size(), 1U);
    // Attacker wins: area 2 is now controlled by B, B's army entered, C's army was destroyed.
    SIM_CHECK_EQ(w.areas[2].controller, 1U);
    SIM_CHECK_EQ(w.areas[2].owner, 2U);
    SIM_CHECK_EQ(w.find_army(20)->area, 2U);
    SIM_CHECK(!w.find_army(30)->alive);
}

SIM_TEST(third_hostile_side_stays_at_origin) {
    World w = make_chain3();
    w.hostile = {{false, true, true}, {true, false, true}, {true, true, false}};
    w.finalize();
    // A(0), B(1), C(2) all hostile to each other enter empty area 2 from area 1: not adjacent to 0/2?
    w.areas[1].neighbors = {0, 2};
    w.areas[0].neighbors = {1};
    w.areas[2].neighbors = {1};
    w.armies.push_back(make_army(100, 0, 1, 8, 0));
    w.armies.push_back(make_army(200, 1, 1, 6, 0));
    w.armies.push_back(make_army(300, 2, 1, 4, 0));
    FixedPolicy policy(EncounterResult::AttackerWins);
    const MovementStepReport rep = resolve_movement_step(w, {{100, 2}, {200, 2}, {300, 2}}, policy);
    SIM_CHECK_EQ(rep.encounters.size(), 1U);
    SIM_CHECK_EQ(rep.encounters[0].defender_lead, 100ULL);  // highest initiative
    SIM_CHECK_EQ(rep.encounters[0].attacker_lead, 200ULL);  // first hostile to side 1
    SIM_CHECK(std::find(rep.cancelled.begin(), rep.cancelled.end(), 300ULL) != rep.cancelled.end());
    // The third hostile army (300) stays in its origin area, alive.
    SIM_CHECK(w.find_army(300)->alive);
    SIM_CHECK_EQ(w.find_army(300)->area, 1U);
    SIM_CHECK_EQ(w.areas[2].controller, 1U);  // B won
}

SIM_TEST(present_defender_holds_and_frozen_area_blocks_later_entry) {
    World w = make_chain3();
    w.armies.push_back(make_army(10, 0, 0, 9, 0));   // A attacker
    w.armies.push_back(make_army(20, 1, 1, 1, 0));   // B stationary defender in area 1
    w.armies.push_back(make_army(11, 0, 0, 5, 0));   // second A army left behind
    FixedPolicy policy(EncounterResult::DefenderWins);
    const MovementStepReport rep = resolve_movement_step(w, {{10, 1}}, policy);
    SIM_CHECK_EQ(rep.encounters.size(), 1U);
    const EncounterRequest& req = rep.encounters[0];
    SIM_CHECK(req.defender_was_present);
    SIM_CHECK_EQ(req.defender_lead, 20ULL);
    SIM_CHECK_EQ(req.attacker_lead, 10ULL);
    // Defender wins: control unchanged, attacker destroyed, defender stays.
    SIM_CHECK_EQ(w.areas[1].controller, 1U);
    SIM_CHECK(!w.find_army(10)->alive);
    SIM_CHECK_EQ(w.find_army(20)->area, 1U);
    SIM_CHECK(w.frozen_areas.count(1) == 1);

    // Same season: a new hostile entry into the frozen area is cancelled.
    const MovementStepReport rep2 = resolve_movement_step(w, {{11, 1}}, policy);
    SIM_CHECK_EQ(rep2.encounters.size(), 0U);
    SIM_CHECK_EQ(rep2.cancelled.size(), 1U);
    SIM_CHECK_EQ(w.find_army(11)->area, 0U);
    SIM_CHECK_EQ(policy.requests.size(), 1U);

    // Next season the freeze is lifted: a new hostile entry creates a fresh encounter (and loses again).
    w.begin_season();
    SIM_CHECK(w.frozen_areas.empty() && w.frozen_armies.empty());
    const MovementStepReport rep3 = resolve_movement_step(w, {{11, 1}}, policy);
    SIM_CHECK_EQ(rep3.encounters.size(), 1U);
    SIM_CHECK_EQ(policy.requests.size(), 2U);
    SIM_CHECK(!w.find_army(11)->alive);
    SIM_CHECK_EQ(w.areas[1].controller, 1U);
}

SIM_TEST(plain_friendly_entry_moves_without_encounter) {
    World w = make_chain3();
    w.armies.push_back(make_army(10, 0, 0, 5, 0));
    FixedPolicy policy(EncounterResult::Draw);
    const MovementStepReport rep = resolve_movement_step(w, {{10, 1}}, policy);
    SIM_CHECK_EQ(rep.encounters.size(), 0U);
    SIM_CHECK_EQ(rep.moved.size(), 1U);
    SIM_CHECK_EQ(w.find_army(10)->area, 1U);
    SIM_CHECK_EQ(w.areas[1].owner, 1U);  // owner never changes from movement alone
}

SIM_TEST(deferred_encounter_pending_and_applied_later) {
    World w = make_chain3();
    w.armies.push_back(make_army(10, 0, 0, 5, 0));  // A attacker
    w.armies.push_back(make_army(20, 1, 1, 1, 0));  // B stationary defender
    struct PendingPolicy : IEncounterPolicy {
        EncounterOutcome resolve(const EncounterRequest&) override {
            return EncounterOutcome{EncounterResult::Pending};
        }
    } policy;
    const MovementStepReport rep = resolve_movement_step(w, {{10, 1}}, policy);
    SIM_CHECK_EQ(rep.encounters.size(), 1U);
    const EncounterRequest req = rep.encounters[0];
    SIM_CHECK_EQ(req.area, 1U);
    SIM_CHECK(req.defender_was_present);
    SIM_CHECK_EQ(req.attacker_lead, 10ULL);
    SIM_CHECK_EQ(req.defender_lead, 20ULL);
    // Frozen and not yet applied: nobody moved or lost.
    SIM_CHECK_EQ(w.areas[1].controller, 1U);
    SIM_CHECK(w.find_army(10)->alive && w.find_army(20)->alive);
    SIM_CHECK_EQ(w.find_army(10)->area, 0U);
    SIM_CHECK(w.frozen_areas.count(1) == 1 && w.frozen_armies.count(10) == 1 && w.frozen_armies.count(20) == 1);
    SIM_CHECK(rep.moved.empty() && rep.destroyed.empty());
    // Later the game returns the outcome of the played battle.
    const MovementStepReport applied = apply_encounter_outcome(w, req, EncounterOutcome{EncounterResult::AttackerWins});
    SIM_CHECK_EQ(w.areas[1].controller, 0U);
    SIM_CHECK_EQ(w.find_army(10)->area, 1U);
    SIM_CHECK(w.find_army(10)->alive && !w.find_army(20)->alive);
    SIM_CHECK_EQ(applied.moved.size(), 1U);
    SIM_CHECK_EQ(applied.destroyed.size(), 1U);
    // A pending outcome is not an application.
    World w2 = make_chain3();
    w2.armies.push_back(make_army(10, 0, 0, 5, 0));
    w2.armies.push_back(make_army(20, 1, 1, 1, 0));
    const MovementStepReport noop = resolve_movement_step(w2, {{10, 1}}, policy);
    SIM_CHECK(apply_encounter_outcome(w2, noop.encounters[0], EncounterOutcome{EncounterResult::Pending}).moved.empty());
    SIM_CHECK_EQ(w2.areas[1].controller, 1U);
    SIM_CHECK(w2.find_army(10)->alive && w2.find_army(20)->alive);
}

SIM_TEST(ledger_mandatory_expense_can_overdraft) {
    Ledger l;
    const AccountId treasury = l.open_account("country:a:gold", Currency::Gold);
    const AccountId sys = l.system_account(Currency::Gold);
    SIM_CHECK(l.post(Currency::Gold, sys, treasury, 1000, "start", 1).ok());
    // Voluntary spending beyond the balance is still refused.
    SIM_CHECK(!l.post(Currency::Gold, treasury, sys, 2000, "voluntary", 1).ok());
    SIM_CHECK_EQ(l.balance(treasury), 1000);
    // A mandatory expense may leave the treasury in debt; double entry stays balanced.
    SIM_CHECK(l.post(Currency::Gold, treasury, sys, 2500, "upkeep", 1, true).ok());
    SIM_CHECK_EQ(l.balance(treasury), -1500);
    SIM_CHECK_EQ(l.balance(sys), 1500);
    SIM_CHECK(l.balanced());
    // Snapshot restore validates the full balance vector (accounts: treasury, system).
    SIM_CHECK(l.restore_balances({-1500, 1500}));
    SIM_CHECK_EQ(l.balance(treasury), -1500);
    SIM_CHECK(!l.restore_balances({-1500, 1400}));
    SIM_CHECK(!l.restore_balances({-1500}));
}

SIM_TEST_MAIN("sim_strategy")
