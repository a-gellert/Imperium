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

private:
    friend foundation::Result<ResolvedContent> resolve_content(
        const std::vector<Manifest>&, const std::map<std::string, std::vector<PackageFile>>&);
    std::vector<ResolvedDefinition> definitions_;
    std::vector<PatchAudit> audit_;
};

// `ordered` is the load order returned by resolve_packages(); files are keyed by
// Manifest::key(). Files without "type"+"id" or "target"+"op" are ignored here
// (locales and other payloads are handled by their consumers).
foundation::Result<ResolvedContent> resolve_content(const std::vector<Manifest>& ordered,
                                                    const std::map<std::string, std::vector<PackageFile>>& files);

}  // namespace sim::content
