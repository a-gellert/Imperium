#pragma once
// Runtime of data-driven events (architecture §10, part without the content compiler):
// conditions and effects combined in JSON by packages. Conditions only read a projection of the
// country; a chosen branch is checked again and applied atomically through the Ledger. This header
// has no dependency on the package resolver or the unit catalog, so the campaign and the native
// extension link only this slice; compile_events (events.hpp) validates definitions at load time.

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "foundation/result.hpp"
#include "strategy/ledger.hpp"

namespace sim::imperium {

// Architecture §10 starting limit.
constexpr std::size_t kMaxOpsPerEvent = 1024;

// What conditions may read.
struct CountryProjection {
    std::uint32_t country_id = 0;
    strategy::Money gold_milli = 0;
    std::int32_t capital_loyalty = 0;    // 0..100
    std::vector<std::string> unit_keys;  // unit types the country fields
};

struct Condition {
    enum class Op : std::uint8_t { HasUnit, GoldAtLeast, CapitalLoyaltyAtLeast, All, Any, Not };
    Op op = Op::All;
    std::string id;              // HasUnit
    std::int64_t amount = 0;     // GoldAtLeast (milli-gold), CapitalLoyaltyAtLeast (points)
    std::vector<Condition> of;   // All / Any / Not (one child)
};

struct Effect {
    enum class Op : std::uint8_t { SpendGold, AddGold, AddCapitalLoyalty };
    Op op = Op::SpendGold;
    std::int64_t amount = 0;  // milli-gold for gold, points for loyalty
};

struct EventChoice {
    std::string label_key;
    bool has_requires = false;
    Condition requires;
    std::vector<Effect> effects;
};

struct EventDef {
    std::string key;
    std::string package;
    std::string trigger;  // "season_start"
    std::string scope;    // "country"
    std::string title_key;
    std::uint32_t cooldown = 0;  // seasons before it may fire again
    std::int32_t priority = 0;   // higher first
    std::uint32_t weight = 1;    // weighted pick inside the top priority
    bool has_when = false;
    Condition when;
    std::vector<EventChoice> choices;
};

bool holds(const Condition& condition, const CountryProjection& country);

// Indices of the choices whose requirements hold now.
std::vector<std::size_t> available_choices(const EventDef& event, const CountryProjection& country);

// Cooldowns per (event, country): the first season the event may fire again. Part of the save.
class EventState {
public:
    bool ready(const std::string& event_key, std::uint32_t country_id, std::uint32_t season) const;
    void fired(const EventDef& event, std::uint32_t country_id, std::uint32_t season);
    std::size_t size() const { return next_season_.size(); }

    std::vector<std::uint8_t> encode() const;
    static foundation::Result<EventState> decode(const std::vector<std::uint8_t>& bytes);

private:
    std::map<std::pair<std::string, std::uint32_t>, std::uint32_t> next_season_;
};

// Season-boundary pick (architecture §10): candidates with the trigger, a true `when` and no
// running cooldown; the highest priority wins; inside it one weighted pick in key order through
// the events RNG stream (seed, season, country). nullptr when nothing is eligible or the weights
// sum to zero.
const EventDef* pick_event(const std::vector<EventDef>& events, const std::string& trigger,
                           const CountryProjection& country, const EventState& state, std::uint32_t season,
                           std::uint64_t seed);

// The changes of one choice, checked again against the projection. Loyalty is capped at 100;
// spending more gold than the country holds fails (nothing is applied).
struct EventChanges {
    strategy::Money gold_milli = 0;    // net change of the treasury
    std::int32_t capital_loyalty = 0;  // net change after the cap
};
foundation::Result<EventChanges> resolve_choice(const EventDef& event, std::size_t choice, const CountryProjection& country);

// Applies resolved changes: gold moves between the treasury and the system account of the Ledger
// (reason "event:<key>"), loyalty is updated. Nothing changes on error.
foundation::Status apply_changes(const EventDef& event, const EventChanges& changes, strategy::Ledger& ledger,
                                 strategy::AccountId treasury, std::int32_t& capital_loyalty, std::uint32_t season);

}  // namespace sim::imperium
