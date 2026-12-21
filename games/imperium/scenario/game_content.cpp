#include "scenario/game_content.hpp"

namespace sim::imperium {

foundation::Result<GameContent> compile_game_content(const LoadedContent& loaded) {
    if (loaded.ordered.empty() || loaded.ordered.front().kind != "base") {
        return foundation::make_error(foundation::ErrorCode::ValidationFailed, "/packages", "missing_base_package",
                                      "the first package in load order must be a base package");
    }
    std::vector<std::string> keys;
    for (const content::Manifest& m : loaded.ordered) keys.push_back(m.key());
    auto catalog = compile_catalog(loaded.resolved, keys);
    if (!catalog.ok()) return catalog.error();
    auto events = compile_events(loaded.resolved, catalog.value());
    if (!events.ok()) return events.error();
    auto texts = compile_locales(loaded);
    if (!texts.ok()) return texts.error();
    return GameContent{std::move(catalog.value()), std::move(events.value()), std::move(texts.value())};
}

foundation::Result<GameContent> load_game_content(const std::vector<std::string>& package_dirs,
                                                  const std::vector<content::ConflictResolution>& resolutions) {
    auto loaded = load_packages(package_dirs, resolutions);
    if (!loaded.ok()) return loaded.error();
    return compile_game_content(loaded.value());
}

}  // namespace sim::imperium
