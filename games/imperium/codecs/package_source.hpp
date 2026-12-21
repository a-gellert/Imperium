#pragma once
// Reads package directories from disk (architecture §9 PackageSource, filesystem variant).
// The content library stays free of file access: this module hands it parsed documents.

#include <string>
#include <vector>

#include "content/manifest.hpp"
#include "content/resolver.hpp"
#include "foundation/result.hpp"

namespace sim::imperium {

// Architecture §10 starting limit for one JSON document.
constexpr std::size_t kMaxJsonBytes = 4u * 1024u * 1024u;

struct LoadedPackage {
    std::string dir;
    content::Manifest manifest;
    std::vector<content::PackageFile> files;  // every declared .json file, in manifest order
    std::string manifest_bytes;               // exact bytes as read
    std::vector<std::string> file_bytes;      // parallel to files
    // SHA-256 of the exact bytes of the manifest and every declared file (with their paths):
    // the same version number published twice with other bytes gets another id (architecture §11).
    std::string content_id;
};

// Reads <dir>/manifest.json and every declared file. Paths must stay inside the package root;
// declared files must exist; only .json files are accepted in mod_api 1.
foundation::Result<LoadedPackage> read_package_dir(const std::string& dir);

struct LoadedContent {
    std::vector<content::Manifest> ordered;  // load order
    std::vector<LoadedPackage> packages;     // load order, with their bytes and content ids
    content::ResolvedContent resolved;
    std::string sim_fingerprint;
};

// Reads the given package directories, enables all of them in this order (the profile order),
// resolves dependencies and resolves the definitions with the profile's conflict choices.
// Nothing is returned on any error.
foundation::Result<LoadedContent> load_packages(const std::vector<std::string>& dirs,
                                                const std::vector<content::ConflictResolution>& resolutions = {});

}  // namespace sim::imperium
