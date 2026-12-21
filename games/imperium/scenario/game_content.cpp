#include "scenario/game_content.hpp"

#include "codecs/package_source.hpp"

namespace sim::imperium {

foundation::Result<GameContent> load_game_content(const std::vector<std::string>& package_dirs) {
    auto loaded = load_packages(package_dirs);
    if (!loaded.ok()) return loaded.error();
    if (loaded.value().ordered.empty() || loaded.value().ordered.front().kind != "base") {
        return foundation::make_error(foundation::ErrorCode::ValidationFailed, "/packages", "missing_base_package",
                                      "the first package in load order must be a base package");
    }
    std::vector<std::string> keys;
    for (const content::Manifest& m : loaded.value().ordered) keys.push_back(m.key());
    auto catalog = compile_catalog(loaded.value().resolved, keys);
    if (!catalog.ok()) return catalog.error();
    auto events = compile_events(loaded.value().resolved, catalog.value());
    if (!events.ok()) return events.error();
    return GameContent{std::move(catalog.value()), std::move(events.value())};
}

}  // namespace sim::imperium
