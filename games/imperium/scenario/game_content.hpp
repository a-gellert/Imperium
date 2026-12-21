#pragma once
// Everything a new game reads from its packages, built in one pass: the unit/school catalog and
// the events. Nothing is returned when any package fails (architecture §9 step 7).

#include <string>
#include <vector>

#include "codecs/catalog.hpp"
#include "codecs/locales.hpp"
#include "codecs/package_source.hpp"
#include "foundation/result.hpp"
#include "scenario/events.hpp"

namespace sim::imperium {

struct GameContent {
    Catalog catalog;
    EventCatalog events;
    Localization texts;
};

// From content already loaded (for example through load_locked).
foundation::Result<GameContent> compile_game_content(const LoadedContent& loaded);

// package_dirs: the base package first, then mods in profile order.
foundation::Result<GameContent> load_game_content(const std::vector<std::string>& package_dirs,
                                                  const std::vector<content::ConflictResolution>& resolutions = {});

}  // namespace sim::imperium
