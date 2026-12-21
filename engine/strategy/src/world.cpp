#include "strategy/world.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <set>
#include <utility>

namespace sim::strategy {

void World::finalize() {
    for (Area& a : areas) {
        std::sort(a.neighbors.begin(), a.neighbors.end());
        a.neighbors.erase(std::unique(a.neighbors.begin(), a.neighbors.end()), a.neighbors.end());
    }
    const std::size_t n = std::max(hostile.size(), [&] {
        std::size_t m = 0;
        for (const Area& a : areas) {
            m = std::max<std::size_t>(m, std::max(a.owner, a.controller) + 1);
        }
        for (const Army& a : armies) m = std::max<std::size_t>(m, a.country + 1);
        return m;
    }());
    hostile.resize(n);
    for (auto& row : hostile) row.resize(n, false);
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = 0; j < n; ++j) {
            if (hostile[i][j]) hostile[j][i] = true;
        }
    }
}

void World::begin_season() {
    frozen_areas.clear();
    frozen_armies.clear();
}

bool World::is_adjacent(AreaIndex a, AreaIndex b) const {
    if (a >= areas.size() || b >= areas.size()) return false;
    const auto& n = areas[a].neighbors;
    return std::binary_search(n.begin(), n.end(), b);
}

bool World::are_hostile(CountryIndex a, CountryIndex b) const {
    if (a == b) return false;
    if (a >= hostile.size() || b >= hostile.size()) return false;
    return hostile[a][b];
}

Army* World::find_army(std::uint64_t id) {
    for (Army& a : armies) {
        if (a.id == id) return &a;
    }
    return nullptr;
}

const Army* World::find_army(std::uint64_t id) const {
    for (const Army& a : armies) {
        if (a.id == id) return &a;
    }
    return nullptr;
}

ArmyIndex World::army_index(std::uint64_t id) const {
    for (ArmyIndex i = 0; i < armies.size(); ++i) {
        if (armies[i].id == id) return i;
    }
    return std::numeric_limits<ArmyIndex>::max();
}

namespace {

struct ValidClaim {
    ArmyIndex ai = 0;
    AreaIndex from = 0;
    AreaIndex to = 0;
    std::int32_t initiative = 0;
    CountryIndex country = 0;
    std::uint64_t id = 0;
};

void destroy_army(World& w, std::uint64_t id, MovementStepReport& report) {
    Army* a = w.find_army(id);
    if (!a || !a->alive) return;
    a->alive = false;
    report.destroyed.push_back(id);
}

void freeze_encounter(World& w, const EncounterRequest& req) {
    w.frozen_areas.insert(req.area);
    w.frozen_armies.insert(req.attacker_lead);
    w.frozen_armies.insert(req.defender_lead);
    for (std::uint64_t id : req.attacker_allies) w.frozen_armies.insert(id);
    for (std::uint64_t id : req.defender_allies) w.frozen_armies.insert(id);
}

void apply_outcome(World& world, const EncounterRequest& req, const EncounterOutcome& outcome,
                   MovementStepReport& report, std::vector<std::uint64_t>& moved_now) {
    Area& area = world.areas[req.area];
    auto enter = [&](std::uint64_t id) {
        Army* a = world.find_army(id);
        if (!a || !a->alive) return;
        a->area = req.area;
        moved_now.push_back(id);
    };
    switch (outcome.result) {
        case EncounterResult::AttackerWins: {
            area.controller = req.attacker_country;
            enter(req.attacker_lead);
            for (std::uint64_t id : req.attacker_allies) enter(id);
            // The defender lead is destroyed/captured; unengaged defender allies stay put.
            destroy_army(world, req.defender_lead, report);
            break;
        }
        case EncounterResult::DefenderWins: {
            if (!req.defender_was_present) {
                area.controller = req.defender_country;
                enter(req.defender_lead);
                for (std::uint64_t id : req.defender_allies) enter(id);
            }
            // With a present defender the controller is unchanged and the defender stays in place.
            destroy_army(world, req.attacker_lead, report);
            break;
        }
        case EncounterResult::Draw:
        case EncounterResult::Pending: {
            // Nobody moves, no control change, leaders survive at their origins.
            break;
        }
    }
}

void finish_report(MovementStepReport& report) {
    std::sort(report.moved.begin(), report.moved.end());
    std::sort(report.cancelled.begin(), report.cancelled.end());
    report.cancelled.erase(std::unique(report.cancelled.begin(), report.cancelled.end()), report.cancelled.end());
    std::sort(report.destroyed.begin(), report.destroyed.end());
    report.destroyed.erase(std::unique(report.destroyed.begin(), report.destroyed.end()), report.destroyed.end());
}

}  // namespace

MovementStepReport resolve_movement_step(World& world, const std::vector<MovementClaim>& claims,
                                         IEncounterPolicy& policy) {
    MovementStepReport report;

    // --- Validate and canonicalize claims ---
    std::map<std::uint64_t, AreaIndex> raw;
    for (const MovementClaim& c : claims) {
        const Army* a = world.find_army(c.army);
        if (!a || !a->alive) {
            report.notes.push_back("ignore unknown/dead army " + std::to_string(c.army));
            continue;
        }
        if (raw.count(c.army)) {
            report.notes.push_back("duplicate claim for army " + std::to_string(c.army));
            continue;
        }
        if (!world.is_adjacent(a->area, c.to)) {
            report.notes.push_back("not adjacent: army " + std::to_string(c.army));
            report.cancelled.push_back(c.army);
            continue;
        }
        raw[c.army] = c.to;
    }

    std::vector<ValidClaim> valid;
    for (const auto& kv : raw) {
        const Army& a = *world.find_army(kv.first);
        if (world.frozen_armies.count(a.id) || world.frozen_areas.count(a.area)) {
            report.cancelled.push_back(a.id);  // frozen until the next season
            continue;
        }
        if (world.frozen_areas.count(kv.second)) {
            report.cancelled.push_back(a.id);  // no new entry into an area frozen this season
            continue;
        }
        valid.push_back(ValidClaim{world.army_index(a.id), a.area, kv.second, a.initiative, a.country, a.id});
    }
    auto claim_of = [&](std::uint64_t id) -> const ValidClaim* {
        for (const ValidClaim& v : valid) {
            if (v.id == id) return &v;
        }
        return nullptr;
    };

    std::set<std::uint64_t> consumed;  // armies already committed to an edge-swap or cancelled

    // --- 1. Head-on edge swaps ---
    std::vector<std::pair<std::uint64_t, std::uint64_t>> swap_pairs;
    for (std::size_t i = 0; i < valid.size(); ++i) {
        for (std::size_t j = i + 1; j < valid.size(); ++j) {
            const ValidClaim& a = valid[i];
            const ValidClaim& b = valid[j];
            if (a.from == b.to && a.to == b.from && world.are_hostile(a.country, b.country)) {
                swap_pairs.emplace_back(std::min(a.id, b.id), std::max(a.id, b.id));
            }
        }
    }
    std::sort(swap_pairs.begin(), swap_pairs.end());
    struct PendingEncounter {
        EncounterRequest req;
    };
    std::vector<PendingEncounter> pending;
    for (const auto& pr : swap_pairs) {
        if (consumed.count(pr.first) || consumed.count(pr.second)) continue;
        const ValidClaim& a = *claim_of(pr.first);
        const ValidClaim& b = *claim_of(pr.second);
        const Army* aa = world.find_army(a.id);
        const Army* ba = world.find_army(b.id);
        if (!aa || !ba || !aa->alive || !ba->alive) continue;
        // The fight happens at the destination of the army with the larger cavalry share;
        // on a tie, at the destination of the smaller army ID.
        const bool a_attacks = (aa->cavalry_share_bp > ba->cavalry_share_bp) ||
                               (aa->cavalry_share_bp == ba->cavalry_share_bp && a.id < b.id);
        const ValidClaim& atk = a_attacks ? a : b;
        const ValidClaim& def = a_attacks ? b : a;
        EncounterRequest req;
        req.encounter_id = world.next_encounter_id++;
        req.area = atk.to;
        req.edge_swap = true;
        req.defender_was_present = true;
        req.attacker_country = atk.country;
        req.defender_country = def.country;
        req.attacker_lead = atk.id;
        req.defender_lead = def.id;
        pending.push_back(PendingEncounter{req});
        consumed.insert(a.id);
        consumed.insert(b.id);
    }

    // --- 2. Entries into one area ---
    std::map<AreaIndex, std::vector<ValidClaim>> by_dest;
    for (const ValidClaim& v : valid) {
        if (consumed.count(v.id)) continue;
        by_dest[v.to].push_back(v);
    }
    std::vector<std::uint64_t> moved_now;
    for (auto& kv : by_dest) {
        const AreaIndex area = kv.first;
        std::vector<ValidClaim>& entrants = kv.second;
        if (world.frozen_areas.count(area)) {
            for (const ValidClaim& v : entrants) report.cancelled.push_back(v.id);
            continue;
        }
        // Sort entrants: higher initiative first, then smaller (actually ascending) army ID.
        std::sort(entrants.begin(), entrants.end(), [](const ValidClaim& x, const ValidClaim& y) {
            if (x.initiative != y.initiative) return x.initiative > y.initiative;
            return x.id < y.id;
        });

        // Stationary field army defends first (lowest ID among armies staying in the area).
        const Army* stationary = nullptr;
        std::set<std::uint64_t> entrant_ids;
        for (const ValidClaim& v : entrants) entrant_ids.insert(v.id);
        for (const Army& a : world.armies) {
            if (!a.alive || a.area != area) continue;
            if (entrant_ids.count(a.id) || consumed.count(a.id)) continue;  // this army is leaving / already fought
            if (!stationary || a.id < stationary->id) stationary = &a;
        }

        const bool defender_present = stationary != nullptr;
        // Side 1 is the existing defender, or the first (highest initiative) entrant into an empty area.
        const ValidClaim* side1_entrant = nullptr;
        CountryIndex c1 = 0;
        std::uint64_t lead1 = 0;
        if (defender_present) {
            c1 = stationary->country;
            lead1 = stationary->id;
        } else {
            side1_entrant = &entrants[0];
            c1 = side1_entrant->country;
            lead1 = side1_entrant->id;
        }
        // Side 2: the first entrant hostile to side 1, by initiative then ID.
        const ValidClaim* side2 = nullptr;
        for (const ValidClaim& v : entrants) {
            if (v.id == lead1) continue;
            if (world.are_hostile(v.country, c1)) {
                side2 = &v;
                break;
            }
        }
        if (!side2) {
            // No hostile entrant: everyone simply enters.
            for (const ValidClaim& v : entrants) {
                if (Army* a = world.find_army(v.id)) a->area = area;
                moved_now.push_back(v.id);
            }
            continue;
        }
        const CountryIndex c2 = side2->country;

        EncounterRequest req;
        req.encounter_id = world.next_encounter_id++;
        req.area = area;
        req.edge_swap = false;
        req.defender_was_present = defender_present;
        req.defender_country = c1;
        req.attacker_country = c2;
        req.defender_lead = lead1;
        req.attacker_lead = side2->id;

        std::set<std::uint64_t> selected;
        selected.insert(req.defender_lead);
        selected.insert(req.attacker_lead);
        for (const ValidClaim& v : entrants) {
            if (selected.count(v.id)) continue;
            const bool h1 = world.are_hostile(v.country, c1);
            const bool h2 = world.are_hostile(v.country, c2);
            if (h1 && h2) {
                // Hostile to both sides: the third hostile side stays at its origin.
                report.cancelled.push_back(v.id);
                report.notes.push_back("third hostile side stays: army " + std::to_string(v.id));
            } else if (h1 && !h2) {
                req.attacker_allies.push_back(v.id);  // friendly to side 2, hostile to side 1
                selected.insert(v.id);
            } else if (!h1 && h2) {
                req.defender_allies.push_back(v.id);  // friendly to side 1, hostile to side 2
                selected.insert(v.id);
            } else if (!h1 && !h2) {
                if (v.country == c1) {
                    req.defender_allies.push_back(v.id);
                    selected.insert(v.id);
                } else if (v.country == c2) {
                    req.attacker_allies.push_back(v.id);
                    selected.insert(v.id);
                } else {
                    report.cancelled.push_back(v.id);  // unaligned entrant waits outside
                }
            }
        }
        pending.push_back(PendingEncounter{req});
    }

    // --- 3. Freeze areas/armies and resolve encounters in deterministic order ---
    std::sort(pending.begin(), pending.end(), [](const PendingEncounter& x, const PendingEncounter& y) {
        if (x.req.area != y.req.area) return x.req.area < y.req.area;
        return x.req.attacker_lead < y.req.attacker_lead;
    });
    for (const PendingEncounter& pe : pending) {
        freeze_encounter(world, pe.req);
        report.encounters.push_back(pe.req);
        const EncounterOutcome outcome = policy.resolve(pe.req);
        if (outcome.result == EncounterResult::Pending) {
            report.notes.push_back("encounter pending " + std::to_string(pe.req.encounter_id));
            continue;
        }
        apply_outcome(world, pe.req, outcome, report, moved_now);
    }

    // --- 4. Plain moves ---
    for (std::uint64_t id : moved_now) {
        Army* a = world.find_army(id);
        if (!a || !a->alive) continue;
        if (std::find(report.moved.begin(), report.moved.end(), id) == report.moved.end()) report.moved.push_back(id);
        (void)a;
    }
    finish_report(report);
    return report;
}

MovementStepReport apply_encounter_outcome(World& world, const EncounterRequest& request, EncounterOutcome outcome) {
    MovementStepReport report;
    if (outcome.result == EncounterResult::Pending) return report;
    std::vector<std::uint64_t> moved_now;
    apply_outcome(world, request, outcome, report, moved_now);
    for (std::uint64_t id : moved_now) {
        const Army* a = world.find_army(id);
        if (!a || !a->alive) continue;
        report.moved.push_back(id);
    }
    finish_report(report);
    return report;
}

}  // namespace sim::strategy
