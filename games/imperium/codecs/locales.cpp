#include "codecs/locales.hpp"

namespace sim::imperium {

using content::Json;
using foundation::ErrorCode;

namespace {

foundation::Error loc_error(const std::string& field, const std::string& key, const std::string& detail) {
    return foundation::make_error(ErrorCode::ValidationFailed, field, key, detail);
}

// "locales/ru.json" -> "ru"; empty when the path is not a locale table. Languages: "ru", "pt_BR".
std::string language_of(const std::string& path) {
    const std::string prefix = "locales/", suffix = ".json";
    if (path.size() <= prefix.size() + suffix.size() || path.compare(0, prefix.size(), prefix) != 0 ||
        path.compare(path.size() - suffix.size(), suffix.size(), suffix) != 0) {
        return "";
    }
    const std::string lang = path.substr(prefix.size(), path.size() - prefix.size() - suffix.size());
    const bool base = lang.size() >= 2 && lang[0] >= 'a' && lang[0] <= 'z' && lang[1] >= 'a' && lang[1] <= 'z';
    const bool region = lang.size() == 2 || (lang.size() == 5 && lang[2] == '_' && lang[3] >= 'A' && lang[3] <= 'Z' &&
                                             lang[4] >= 'A' && lang[4] <= 'Z');
    return base && region ? lang : "#invalid";
}

void collect_keys(const Json& v, std::vector<std::string>& out) {
    if (v.is_object()) {
        for (const auto& kv : v.members()) {
            const std::string& name = kv.first;
            if (name.size() > 4 && name.compare(name.size() - 4, 4, "_key") == 0 && kv.second.is_string()) {
                out.push_back(kv.second.as_string());
            } else {
                collect_keys(kv.second, out);
            }
        }
    } else if (v.is_array()) {
        for (const Json& item : v.items()) collect_keys(item, out);
    }
}

}  // namespace

const std::string& Localization::text(const std::string& lang, const std::string& key) const {
    for (const std::string& l : {lang, std::string(kFallbackLanguage)}) {
        auto t = tables_.find(l);
        if (t == tables_.end()) continue;
        auto it = t->second.find(key);
        if (it != t->second.end()) return it->second;
    }
    return key;
}

bool Localization::has(const std::string& lang, const std::string& key) const {
    auto t = tables_.find(lang);
    return t != tables_.end() && t->second.count(key) != 0;
}

std::vector<std::string> Localization::languages() const {
    std::vector<std::string> out;
    for (const auto& kv : tables_) out.push_back(kv.first);
    return out;
}

foundation::Result<Localization> compile_locales(const LoadedContent& loaded) {
    Localization loc;
    for (const LoadedPackage& p : loaded.packages) {
        for (const content::PackageFile& f : p.files) {
            const std::string lang = language_of(f.path);
            if (lang.empty()) continue;
            const std::string where = p.manifest.key() + "/" + f.path;
            if (lang == "#invalid") return loc_error(where, "invalid_language", f.path);
            if (!f.json.is_object()) return loc_error(where, "expected_object", "locale table");
            auto& table = loc.tables_[lang];
            for (const auto& kv : f.json.members()) {
                if (kv.first.empty() || !kv.second.is_string()) return loc_error(where + "#" + kv.first, "expected_string", "");
                table[kv.first] = kv.second.as_string();  // later packages win
            }
        }
    }
    // Architecture §9 step 7: every key the game shows has a fallback text.
    for (const content::ResolvedDefinition& d : loaded.resolved.definitions()) {
        std::vector<std::string> keys;
        collect_keys(d.data, keys);
        for (const std::string& key : keys) {
            if (!loc.has(kFallbackLanguage, key)) {
                return loc_error(d.package + " " + d.id, "missing_translation", key + " has no " + kFallbackLanguage + " text");
            }
        }
    }
    return loc;
}

}  // namespace sim::imperium
