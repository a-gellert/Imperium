// strategy_lab — autonomous StrategyCore client without TacticsCore or Imperium.
// Minimal campaign: two abstract sides (A, B), three areas, a predefined encounter
// policy outcome; verifies control transfer and Ledger wiring (architecture §2, §15).

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "strategy/ledger.hpp"
#include "strategy/world.hpp"

using namespace sim::strategy;
using sim::foundation::Status;

namespace {

class LabPolicy : public IEncounterPolicy {
public:
    explicit LabPolicy(EncounterResult r) : result_(r) {}
    EncounterOutcome resolve(const EncounterRequest& request) override {
        ++calls;
        last = request;
        return EncounterOutcome{result_};
    }
    EncounterResult result_;
    int calls = 0;
    EncounterRequest last;
};

const char* controller_name(const World& w, AreaIndex a) {
    static const char* names[3] = {"A", "B", "C"};
    return names[w.areas[a].controller];
}

}  // namespace

int main(int argc, char** argv) {
    std::string case_name = "swap";
    std::string outcome = "attacker_wins";
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--case" && i + 1 < argc) case_name = argv[++i];
        else if (a == "--outcome" && i + 1 < argc) outcome = argv[++i];
        else if (a == "--help" || a == "-h") {
            std::printf("strategy_lab [--case swap] [--outcome attacker_wins|defender_wins|draw]\n");
            return 0;
        } else {
            std::fprintf(stderr, "error: unknown or incomplete argument '%s'\n", a.c_str());
            return 2;
        }
    }
    if (case_name != "swap") {
        std::fprintf(stderr, "error: unknown case '%s'\n", case_name.c_str());
        return 2;
    }
    EncounterResult want = EncounterResult::AttackerWins;
    if (outcome == "attacker_wins") want = EncounterResult::AttackerWins;
    else if (outcome == "defender_wins") want = EncounterResult::DefenderWins;
    else if (outcome == "draw") want = EncounterResult::Draw;
    else {
        std::fprintf(stderr, "error: unknown outcome '%s'\n", outcome.c_str());
        return 2;
    }

    // Two abstract sides A (country 0) and B (country 1), plus unaligned country C (2).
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

    Army a10;
    a10.id = 10; a10.country = 0; a10.area = 0; a10.initiative = 5; a10.cavalry_share_bp = 2000;
    Army b20;
    b20.id = 20; b20.country = 1; b20.area = 1; b20.initiative = 5; b20.cavalry_share_bp = 6000;
    w.armies = {a10, b20};

    Ledger ledger;
    const AccountId acc_a = ledger.open_account("country:a:gold", Currency::Gold);
    const AccountId acc_b = ledger.open_account("country:b:gold", Currency::Gold);
    const AccountId acc_c = ledger.open_account("country:c:gold", Currency::Gold);

    std::printf("case=%s outcome=%s\n", case_name.c_str(), outcome.c_str());
    LabPolicy policy(want);
    // Head-on swap along the edge 0-1: A(10) goes 0->1, B(20) goes 1->0.
    const MovementStepReport rep = resolve_movement_step(w, {{10, 1}, {20, 0}}, policy);
    std::printf("encounters=%zu policy_calls=%d\n", rep.encounters.size(), policy.calls);
    if (!rep.encounters.empty()) {
        const EncounterRequest& r = rep.encounters[0];
        std::printf("  encounter id=%llu area=%u edge_swap=%d attacker=%s:%llu defender=%s:%llu defender_present=%d\n",
                    static_cast<unsigned long long>(r.encounter_id), r.area, r.edge_swap ? 1 : 0,
                    r.attacker_country == 0 ? "A" : "B", static_cast<unsigned long long>(r.attacker_lead),
                    r.defender_country == 0 ? "A" : "B", static_cast<unsigned long long>(r.defender_lead),
                    r.defender_was_present ? 1 : 0);
        // Site of the fight is decided by cavalry share (B has 60% vs 20% -> B's destination, area 0).
    }
    for (const std::string& n : rep.notes) std::printf("  note: %s\n", n.c_str());

    // Tax collection for the season: controlled areas pay 5 gold each from the system mint.
    const AccountId sys = ledger.system_account(Currency::Gold);
    const AccountId by_country[3] = {acc_a, acc_b, acc_c};
    for (AreaIndex area = 0; area < w.areas.size(); ++area) {
        const CountryIndex c = w.areas[area].controller;
        const Status st = ledger.post(Currency::Gold, sys, by_country[c], 5 * kMoneyUnit,
                                      "tax:area" + std::to_string(area), 1);
        if (!st.ok()) {
            std::fprintf(stderr, "error: ledger post failed: %s\n", st.error().detail.c_str());
            return 4;
        }
    }

    for (AreaIndex area = 0; area < w.areas.size(); ++area) {
        std::printf("area %u: owner=%s controller=%s%s\n", area,
                    w.areas[area].owner == 0 ? "A" : (w.areas[area].owner == 1 ? "B" : "C"),
                    controller_name(w, area), w.frozen_areas.count(area) ? " (frozen)" : "");
    }
    for (const Army& a : w.armies) {
        std::printf("army %llu (%s): alive=%d area=%u\n", static_cast<unsigned long long>(a.id),
                    a.country == 0 ? "A" : "B", a.alive ? 1 : 0, a.area);
    }
    std::printf("ledger: balanced=%d postings=%zu\n", ledger.balanced() ? 1 : 0, ledger.postings().size());
    std::printf("  gold A=%lld B=%lld C=%lld system=%lld (milli)\n", static_cast<long long>(ledger.balance(acc_a)),
                static_cast<long long>(ledger.balance(acc_b)), static_cast<long long>(ledger.balance(acc_c)),
                static_cast<long long>(ledger.balance(sys)));
    return ledger.balanced() ? 0 : 4;
}
