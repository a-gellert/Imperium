#pragma once
// mods.lock and the package archive (architecture §11 "Фиксация профиля", "Архив версий пакетов").
//
// The lock pins the exact content of a campaign: packages in load order with their content_id,
// the conflict choices of the profile and the sim_fingerprint. The archive keeps the verified bytes
// of every pinned package in <store>/<content_id>/ so a campaign still opens after a mod is updated
// or removed from the mods folder. Nothing is ever overwritten in the archive.

#include <string>
#include <vector>

#include "codecs/package_source.hpp"
#include "content/json.hpp"
#include "foundation/result.hpp"

namespace sim::imperium {

constexpr int kLockVersion = 1;

struct LockedPackage {
    std::string id;
    std::string version;
    std::string kind;
    std::string content_id;
};

struct ModsLock {
    int mod_api = 1;
    int rules_version = 0;
    std::vector<LockedPackage> packages;  // load order
    std::vector<content::ConflictResolution> resolutions;
    std::string sim_fingerprint;
};

ModsLock make_lock(const LoadedContent& loaded);
content::Json lock_to_json(const ModsLock& lock);
foundation::Result<ModsLock> lock_from_json(const content::Json& json);

// Copies the verified bytes of every package of `loaded` into <store_root>/<content_id>/.
// A package already archived is checked, not rewritten. Writes go to a temporary directory that
// is read back and checked before it takes its final name.
foundation::Status archive_packages(const LoadedContent& loaded, const std::string& store_root);

// Opens the exact content a lock describes: each package from the archive, otherwise from an
// installed directory with the same bytes; never a different copy of the same version. Then the
// profile is resolved again and the sim_fingerprint must match the lock.
foundation::Result<LoadedContent> load_locked(const ModsLock& lock, const std::string& store_root,
                                              const std::vector<std::string>& installed_dirs);

}  // namespace sim::imperium
