#pragma once
// Translation tables (architecture §9 "Перевод", §11 visual data): plain JSON objects at
// locales/<lang>.json in any package. Later packages override earlier ones per key, so a
// translation pack can replace texts. Lookup falls back to the fallback language, then to the key.
// Translations never reach the simulation: they are outside sim_fingerprint.

#include <map>
#include <string>
#include <vector>

#include "codecs/package_source.hpp"
#include "foundation/result.hpp"

namespace sim::imperium {

constexpr const char* kFallbackLanguage = "en";

class Localization {
public:
    // Text for the key in `lang`, else in the fallback language, else the key itself.
    const std::string& text(const std::string& lang, const std::string& key) const;
    bool has(const std::string& lang, const std::string& key) const;
    std::vector<std::string> languages() const;

private:
    friend foundation::Result<Localization> compile_locales(const LoadedContent& loaded);
    std::map<std::string, std::map<std::string, std::string>> tables_;  // lang -> key -> text
};

// Reads every locales/<lang>.json of the loaded packages and checks that each translation key
// used by game definitions (fields ending in "_key") has a text in the fallback language.
foundation::Result<Localization> compile_locales(const LoadedContent& loaded);

}  // namespace sim::imperium
