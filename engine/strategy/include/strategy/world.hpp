#pragma once
// StrategyCore prototype: abstraction of warring sides, areas, armies, movement
// claims and encounter requests. No game-specific names or formulas live here:
// concrete rules (sieges, supply, treaties) are supplied by the Imperium layer
// through policies and the opaque encounter id (architecture §1, §6).

#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace sim::strategy {

using AreaIndex = std::uint32_t;
using CountryIndex = std::uint32_t;
using ArmyIndex = std::uint32_t;

struct Area {
    CountryIndex owner = 0;
    CountryIndex controller = 0;
    std::vector<AreaIndex> neighbors;  // sorted ascending after finalize()
};

struct Army {
    std::uint64_t id = 0;  // opaque stable ID, tie-breaks use it
    CountryIndex country = 0;
    AreaIndex area = 0;
    std::int32_t initiative = 0;         // higher moves first in contention
    std::int32_t cavalry_share_bp = 0;   // decides the site of an edge-swap fight
    std::int32_t strength = 100;         // abstract strength for the prototype
    bool alive = true;
};

enum class EncounterResult : std::uint8_t {
    AttackerWins = 0,
    DefenderWins = 1,
    Draw = 2,
    // The encounter is frozen and returned to the caller; the outcome is applied later
    // through apply_encounter_outcome() (the game plays a tactical battle in between).
    Pending = 3,
};

struct EncounterRequest {
    std::uint64_t encounter_id = 0;
    AreaIndex area = 0;
    bool edge_swap = false;           // head-on crossing of one edge
    bool defender_was_present = false; // false: simultaneous entry into an empty area
    CountryIndex attacker_country = 0;
    CountryIndex defender_country = 0;
    std::uint64_t attacker_lead = 0;  // army ids
    std::uint64_t defender_lead = 0;
    std::vector<std::uint64_t> attacker_allies;
    std::vector<std::uint64_t> defender_allies;
};

struct EncounterOutcome {
    EncounterResult result = EncounterResult::Draw;
};

// Policy supplied by the game (or by a lab test double). Returns the outcome
// for the frozen encounter; StrategyCore applies control transfer itself.
class IEncounterPolicy {
public:
    virtual ~IEncounterPolicy() = default;
    virtual EncounterOutcome resolve(const EncounterRequest& request) = 0;
};

class World {
public:
    std::vector<Area> areas;
    std::vector<Army> armies;
    // Symmetric hostility matrix by country index. Countries beyond the matrix are peaceful.
    std::vector<std::vector<bool>> hostile;
    std::set<AreaIndex> frozen_areas;      // frozen until the next begin_season()
    std::set<std::uint64_t> frozen_armies; // frozen until the next begin_season()
    std::uint64_t next_encounter_id = 1;

    void finalize();  // sorts adjacency lists and makes the hostility matrix symmetric
    void begin_season();

    bool is_adjacent(AreaIndex a, AreaIndex b) const;
    bool are_hostile(CountryIndex a, CountryIndex b) const;
    Army* find_army(std::uint64_t id);
    const Army* find_army(std::uint64_t id) const;
    ArmyIndex army_index(std::uint64_t id) const;  // max() when absent
};

struct MovementClaim {
    std::uint64_t army = 0;
    AreaIndex to = 0;
};

struct MovementStepReport {
    std::vector<EncounterRequest> encounters;
    std::vector<std::uint64_t> moved;      // armies that ended in their destination
    std::vector<std::uint64_t> cancelled;  // claims that did not move the army
    std::vector<std::uint64_t> destroyed;  // armies removed from the game
    std::vector<std::string> notes;
};

// Resolves one movement step of P3 (GDD §04):
//  1) head-on edge swaps (priority, both armies are consumed);
//  2) entries into one area: existing stationary field army defends first, the first two
//     hostile sides by initiative then army ID are selected, a third hostile side stays;
//  3) simultaneous entry into an empty area has no defence advantage;
//  4) the area and participating armies are frozen for the rest of the season;
//  5) the encounter policy outcome is applied: control transfer, movement, losses.
MovementStepReport resolve_movement_step(World& world, const std::vector<MovementClaim>& claims,
                                         IEncounterPolicy& policy);

// Applies the outcome of an encounter returned from resolve_movement_step with
// EncounterResult::Pending: control transfer, entering armies and elimination of the losing lead.
// The area and participating armies stay frozen until the next begin_season().
MovementStepReport apply_encounter_outcome(World& world, const EncounterRequest& request, EncounterOutcome outcome);

}  // namespace sim::strategy
