#pragma once
// Package content resolution (architecture §9): definition registration,
// `extends` inheritance, patches (set / add_unique / remove_value), conflict
// detection and reference checks. Filesystem access stays in the callers.

#include <map>
#include <string>
#include <vector>

#include "content/json.hpp"
#include "content/manifest.hpp"
#include "foundation/result.hpp"

namespace sim::content {

struct PackageFile {
    std::string package_id;
    std::string path;  // relative to the package root
    Json json;
};

struct PatchAudit {
    std::string target;
    std::string path;
    std::string op;
    std::string author;  // package key that applied the patch
    std::string value;   // canonical JSON of the value
    bool overridden = false;  // skipped: the profile chose another author for target + path
};

// Architecture §9 step 6: the profile names the single author of a (target, path) record.
// Patches of other packages on that pair are skipped; the choice goes into mods.lock.
struct ConflictResolution {
    std::string target;
    std::string path;
    std::string author;  // package id
};

struct ResolvedDefinition {
    std::string type;
    std::string id;
    std::string package;  // package that registered the definition
    Json data;            // expanded (extends resolved) and patched
};

class ResolvedContent {
public:
    const ResolvedDefinition* find(const std::string& type, const std::string& id) const;
    const std::vector<ResolvedDefinition>& definitions() const { return definitions_; }
    const std::vector<PatchAudit>& patch_audit() const { return audit_; }
    const std::vector<ConflictResolution>& resolutions() const { return resolutions_; }
    // Packages that registered a definition or applied a patch, in load order (keys). Packages
    // outside this list are cosmetic (translations only) and do not affect the simulation.
    const std::vector<std::string>& game_packages() const { return game_packages_; }

private:
    friend foundation::Result<ResolvedContent> resolve_content(const std::vector<Manifest>&,
                                                               const std::map<std::string, std::vector<PackageFile>>&,
                                                               const std::vector<ConflictResolution>&);
    std::vector<ResolvedDefinition> definitions_;
    std::vector<PatchAudit> audit_;
    std::vector<ConflictResolution> resolutions_;
    std::vector<std::string> game_packages_;
};

// `ordered` is the load order returned by resolve_packages(); files are keyed by
// Manifest::key(). Files without "type"+"id" or "target"+"op" are ignored here
// (locales and other payloads are handled by their consumers).
foundation::Result<ResolvedContent> resolve_content(const std::vector<Manifest>& ordered,
                                                    const std::map<std::string, std::vector<PackageFile>>& files,
                                                    const std::vector<ConflictResolution>& resolutions = {});

// sim_fingerprint (architecture §11): SHA-256 of the normalized game data — definitions in
// (type, id) order with sorted keys, without visual fields and translation keys (*_key, visual),
// the ids of the game packages in load order and the conflict resolutions. File paths, versions,
// translations and purely cosmetic packages do not change it.
std::string sim_fingerprint(const ResolvedContent& content);

}  // namespace sim::content
