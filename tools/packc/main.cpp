// packc — package validator (architecture §12 diagnostics).
// Usage:
//   packc validate --package <dir>
//   packc validate --packages <content-dir> [--profile <profile.json>]
//   packc resolve --packages <content-dir> --profile <profile.json>
//   packc lock <package-dir>... [--choose <target> <path> <author>]...

#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <string>
#include <vector>

#include "content/json.hpp"
#include "content/manifest.hpp"
#include "codecs/package_lock.hpp"
#include "content/resolver.hpp"
#include "foundation/string_id.hpp"
#include "scenario/game_content.hpp"

using namespace sim::content;

namespace {

bool read_text(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::string line;
    while (std::getline(f, line)) {
        out += line;
        out.push_back('\n');
    }
    return true;
}

std::string join_path(const std::string& dir, const std::string& file) {
    if (dir.empty()) return file;
    const char last = dir.back();
    if (last == '/' || last == '\\') return dir + file;
    return dir + "/" + file;
}

// Loads and validates <dir>/manifest.json plus presence/parseability of declared JSON files.
bool load_package(const std::string& dir, Manifest& out) {
    std::string text;
    if (!read_text(join_path(dir, "manifest.json"), text)) {
        std::fprintf(stderr, "error: %s/manifest.json not found\n", dir.c_str());
        return false;
    }
    auto parsed = sim::content::Json::parse(text);
    if (!parsed.ok()) {
        std::fprintf(stderr, "error: %s/manifest.json: %s %s\n", dir.c_str(), parsed.error().field.c_str(),
                     parsed.error().detail.c_str());
        return false;
    }
    auto manifest = parse_manifest(parsed.value());
    if (!manifest.ok()) {
        std::fprintf(stderr, "error: %s/manifest.json#%s: %s (%s)\n", dir.c_str(), manifest.error().field.c_str(),
                     manifest.error().key.c_str(), manifest.error().detail.c_str());
        return false;
    }
    out = manifest.value();
    bool ok = true;
    for (const std::string& f : out.files) {
        if (!is_safe_relative_path(f)) {
            std::fprintf(stderr, "error: %s: unsafe path '%s'\n", out.key().c_str(), f.c_str());
            ok = false;
            continue;
        }
        std::string content;
        if (!read_text(join_path(dir, f), content)) {
            std::fprintf(stderr, "error: %s: declared file missing: %s\n", out.key().c_str(), f.c_str());
            ok = false;
            continue;
        }
        const std::size_t dot = f.rfind('.');
        if (dot != std::string::npos && f.substr(dot) == ".json") {
            auto doc = sim::content::Json::parse(content);
            if (!doc.ok()) {
                std::fprintf(stderr, "error: %s: %s: %s %s\n", out.key().c_str(), f.c_str(), doc.error().field.c_str(),
                             doc.error().detail.c_str());
                ok = false;
            }
        }
    }
    return ok;
}

int validate_single(const std::string& dir) {
    Manifest m;
    if (!load_package(dir, m)) return 2;
    std::printf("ok %s (%s, %zu files)\n", m.key().c_str(), m.kind.c_str(), m.files.size());
    return 0;
}

int validate_packages(const std::string& content_dir, const std::string& profile_path) {
    // Discover direct sub-directories that contain manifest.json by reading the profile
    // or probing the conventional names used by the repository. The package loader will
    // gain a proper directory enumerator together with user mods.
    std::vector<std::string> dirs;
    if (!profile_path.empty()) {
        std::string text;
        if (!read_text(profile_path, text)) {
            std::fprintf(stderr, "error: cannot read profile %s\n", profile_path.c_str());
            return 2;
        }
        auto profile = sim::content::Json::parse(text);
        if (!profile.ok() || !profile.value()["enabled"].is_array()) {
            std::fprintf(stderr, "error: profile must contain an 'enabled' array of id@version keys\n");
            return 2;
        }
        for (std::size_t i = 0; i < profile.value()["enabled"].size(); ++i) {
            const std::string key = profile.value()["enabled"][i].as_string();
            const std::size_t at = key.find('@');
            dirs.push_back(join_path(content_dir, at == std::string::npos ? key : key.substr(0, at)));
        }
    } else {
        dirs = {join_path(content_dir, "base")};
    }
    std::vector<Manifest> available;
    std::vector<std::string> enabled;
    for (const std::string& dir : dirs) {
        Manifest m;
        if (!load_package(dir, m)) return 2;
        available.push_back(m);
        enabled.push_back(m.key());
    }
    auto resolved = resolve_packages(available, enabled);
    if (!resolved.ok()) {
        std::fprintf(stderr, "error: %s: %s (%s) at %s\n", resolved.error().key.c_str(), resolved.error().detail.c_str(),
                     resolved.error().field.c_str(), resolved.error().key.c_str());
        return 2;
    }
    std::printf("ok %zu packages in load order:", resolved.value().ordered.size());
    for (const Manifest& m : resolved.value().ordered) std::printf(" %s", m.key().c_str());
    std::printf("\n");
    return 0;
}

// Loads a package directory into a Manifest and its parsed JSON files.
bool load_package_full(const std::string& dir, Manifest& out, std::vector<PackageFile>& files) {
    if (!load_package(dir, out)) return false;
    for (const std::string& f : out.files) {
        std::string content;
        if (!read_text(join_path(dir, f), content)) return false;
        auto doc = sim::content::Json::parse(content);
        if (!doc.ok()) return false;
        files.push_back(PackageFile{out.id, f, doc.value()});
    }
    return true;
}

// packc resolve --packages <root> --profile <profile.json>
// Resolves the profile, registers definitions, expands `extends`, applies patches and
// prints the load order, definitions and patch audit trail.
int resolve_profile(const std::string& content_dir, const std::string& profile_path) {
    if (profile_path.empty()) {
        std::fprintf(stderr, "error: resolve requires --profile <file>\n");
        return 2;
    }
    std::string text;
    if (!read_text(profile_path, text)) {
        std::fprintf(stderr, "error: cannot read profile %s\n", profile_path.c_str());
        return 2;
    }
    auto profile = sim::content::Json::parse(text);
    if (!profile.ok() || !profile.value()["enabled"].is_array()) {
        std::fprintf(stderr, "error: profile must contain an 'enabled' array of id@version keys\n");
        return 2;
    }
    std::vector<Manifest> available;
    std::vector<std::string> enabled;
    std::map<std::string, std::vector<PackageFile>> files;
    for (std::size_t i = 0; i < profile.value()["enabled"].size(); ++i) {
        const std::string key = profile.value()["enabled"][i].as_string();
        const std::size_t at = key.find('@');
        const std::string id = at == std::string::npos ? key : key.substr(0, at);
        Manifest m;
        std::vector<PackageFile> pfiles;
        if (!load_package_full(join_path(content_dir, id), m, pfiles)) return 2;
        available.push_back(m);
        enabled.push_back(key);
        files[m.key()] = std::move(pfiles);
    }
    auto resolved = resolve_packages(available, enabled);
    if (!resolved.ok()) {
        std::fprintf(stderr, "error: %s: %s (%s)\n", resolved.error().key.c_str(), resolved.error().detail.c_str(),
                     resolved.error().field.c_str());
        return 2;
    }
    auto content = resolve_content(resolved.value().ordered, files);
    if (!content.ok()) {
        std::fprintf(stderr, "error: %s: %s (%s)\n", content.error().key.c_str(), content.error().detail.c_str(),
                     content.error().field.c_str());
        return 2;
    }
    std::printf("load order:");
    for (const Manifest& m : resolved.value().ordered) std::printf(" %s", m.key().c_str());
    std::printf("\n");
    std::printf("definitions (%zu):\n", content.value().definitions().size());
    for (const ResolvedDefinition& d : content.value().definitions()) {
        std::printf("  %-6s %-32s from %s\n", d.type.c_str(), d.id.c_str(), d.package.c_str());
    }
    std::printf("patches (%zu):\n", content.value().patch_audit().size());
    for (const PatchAudit& p : content.value().patch_audit()) {
        std::printf("  %-12s %s%s by %s\n", p.op.c_str(), p.target.c_str(), p.path.c_str(), p.author.c_str());
    }
    return 0;
}

// packc lock <dirs...>: full game check (catalog, events, translations) of the packages in this
// order, then their content ids, the sim_fingerprint and the mods.lock document.
int lock_packages(const std::vector<std::string>& dirs, const std::vector<ConflictResolution>& choices) {
    auto loaded = sim::imperium::load_packages(dirs, choices);
    if (!loaded.ok()) {
        std::fprintf(stderr, "error: %s: %s (%s)\n", loaded.error().key.c_str(), loaded.error().detail.c_str(),
                     loaded.error().field.c_str());
        return 2;
    }
    auto game = sim::imperium::compile_game_content(loaded.value());
    if (!game.ok()) {
        std::fprintf(stderr, "error: %s: %s (%s)\n", game.error().key.c_str(), game.error().detail.c_str(),
                     game.error().field.c_str());
        return 2;
    }
    for (const sim::imperium::LoadedPackage& p : loaded.value().packages) {
        std::fprintf(stderr, "%-28s %s\n", p.manifest.key().c_str(), p.content_id.c_str());
    }
    std::fprintf(stderr, "sim_fingerprint              %s\n", loaded.value().sim_fingerprint.c_str());
    std::fprintf(stderr, "units %zu, schools %zu, events %zu\n", game.value().catalog.units().size(),
                 game.value().catalog.schools().size(), game.value().events.events().size());
    std::printf("%s\n", sim::imperium::lock_to_json(sim::imperium::make_lock(loaded.value())).dump(2).c_str());
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr,
                     "usage: packc validate --package <dir> | --packages <content-dir> [--profile <file>]\n"
                     "       packc resolve --packages <content-dir> --profile <file>\n"
                     "       packc lock <package-dir>... [--choose <target> <path> <author>]...\n");
        return 2;
    }
    const std::string cmd = argv[1];
    if (cmd == "lock") {
        std::vector<std::string> dirs;
        std::vector<ConflictResolution> choices;
        for (int i = 2; i < argc; ++i) {
            const std::string a = argv[i];
            if (a == "--choose") {
                if (i + 3 >= argc) {
                    std::fprintf(stderr, "error: --choose needs <target> <path> <author>\n");
                    return 2;
                }
                choices.push_back(ConflictResolution{argv[i + 1], argv[i + 2], argv[i + 3]});
                i += 3;
            } else {
                dirs.push_back(a);
            }
        }
        if (dirs.empty()) {
            std::fprintf(stderr, "error: lock needs at least the base package directory\n");
            return 2;
        }
        return lock_packages(dirs, choices);
    }
    if (cmd != "validate" && cmd != "resolve") {
        std::fprintf(stderr, "error: unknown command '%s'\n", cmd.c_str());
        return 2;
    }
    std::string package_dir, packages_dir, profile_path;
    for (int i = 2; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--package" && i + 1 < argc) package_dir = argv[++i];
        else if (a == "--packages" && i + 1 < argc) packages_dir = argv[++i];
        else if (a == "--profile" && i + 1 < argc) profile_path = argv[++i];
        else {
            std::fprintf(stderr, "error: unknown or incomplete argument '%s'\n", a.c_str());
            return 2;
        }
    }
    if (cmd == "resolve") {
        if (packages_dir.empty()) {
            std::fprintf(stderr, "error: resolve requires --packages <content-dir>\n");
            return 2;
        }
        return resolve_profile(packages_dir, profile_path);
    }
    if (!package_dir.empty()) return validate_single(package_dir);
    if (!packages_dir.empty()) return validate_packages(packages_dir, profile_path);
    std::fprintf(stderr, "error: specify --package <dir> or --packages <dir>\n");
    return 2;
}
