// packc — package validator (architecture §12 diagnostics).
// Usage:
//   packc validate --package <dir>
//   packc validate --packages <content-dir> [--profile <profile.json>]

#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "content/json.hpp"
#include "content/manifest.hpp"
#include "foundation/string_id.hpp"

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

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: packc validate --package <dir> | --packages <content-dir> [--profile <file>]\n");
        return 2;
    }
    const std::string cmd = argv[1];
    if (cmd != "validate") {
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
    if (!package_dir.empty()) return validate_single(package_dir);
    if (!packages_dir.empty()) return validate_packages(packages_dir, profile_path);
    std::fprintf(stderr, "error: specify --package <dir> or --packages <dir>\n");
    return 2;
}
