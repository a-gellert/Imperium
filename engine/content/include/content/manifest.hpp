#pragma once
// Package manifest parsing and profile resolution (architecture §9).
// This first stage covers manifest validation, dependency matching, ordering,
// cycle detection and conflict checks. Data patching is added in a later stage.

#include <string>
#include <vector>

#include "content/json.hpp"
#include "content/version.hpp"
#include "foundation/diagnostic.hpp"

namespace sim::content {

struct ManifestDependency {
    std::string id;
    std::string range;
};

struct Manifest {
    std::string id;
    SemVersion version;
    std::int32_t mod_api = 1;
    std::string kind = "addon";
    std::vector<ManifestDependency> requires;
    std::vector<std::string> after;
    std::vector<std::string> conflicts;
    std::vector<std::string> files;

    std::string key() const { return id + "@" + version.to_string(); }
};

// Validates a manifest document against mod_api 1 rules.
foundation::Result<Manifest> parse_manifest(const Json& json);

// Whether a relative package path stays inside the package root.
bool is_safe_relative_path(std::string_view path);

// Resolves the enabled packages. `available` holds every installed package;
// `enabled` is the profile's list of "id@version" keys (profile order matters
// for topological tie-breaking). Returns manifests in load order (dependencies
// and `after` predecessors first).
struct ResolvedProfile {
    std::vector<Manifest> ordered;
};

foundation::Result<ResolvedProfile> resolve_packages(const std::vector<Manifest>& available,
                                                     const std::vector<std::string>& enabled);

}  // namespace sim::content
