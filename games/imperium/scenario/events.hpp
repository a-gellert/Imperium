#pragma once
// Data-driven events (architecture §10): definitions compiled from packages plus the runtime
// registry. The runtime lives in events_runtime.hpp; this header adds the load-time compiler
// that validates every operation, argument and reference against the catalog.

#include <cstdint>
#include <string>
#include <vector>

#include "codecs/catalog.hpp"
#include "content/resolver.hpp"
#include "foundation/result.hpp"
#include "scenario/events_runtime.hpp"

namespace sim::imperium {

class EventCatalog {
public:
    const EventDef* find(const std::string& key) const;
    const std::vector<EventDef>& events() const { return events_; }

private:
    friend foundation::Result<EventCatalog> compile_events(const content::ResolvedContent&, const Catalog&);
    std::vector<EventDef> events_;  // sorted by key
};

// Compiles every "event" definition: operation names and arguments, references (has_unit must
// name a catalog unit), one choice without requirements, the operation budget.
foundation::Result<EventCatalog> compile_events(const content::ResolvedContent& resolved, const Catalog& catalog);

// Convenience overload of the runtime pick for the compiled catalog.
const EventDef* pick_event(const EventCatalog& events, const std::string& trigger, const CountryProjection& country,
                           const EventState& state, std::uint32_t season, std::uint64_t seed);

}  // namespace sim::imperium
