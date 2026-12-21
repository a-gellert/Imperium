#include "codecs/package_lock.hpp"

#include <filesystem>
#include <fstream>

#include "tactics/battle.hpp"

namespace sim::imperium {

namespace fs = std::filesystem;
using content::Json;
using foundation::ErrorCode;

namespace {

foundation::Error lock_error(ErrorCode code, const std::string& field, const std::string& key, const std::string& detail) {
    return foundation::make_error(code, field, key, detail);
}

bool is_hex64(const std::string& s) {
    if (s.size() != 64) return false;
    for (char c : s) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

bool write_file(const fs::path& path, const std::string& bytes) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    if (ec) return false;
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(f.flush());
}

}  // namespace

ModsLock make_lock(const LoadedContent& loaded) {
    ModsLock lock;
    lock.mod_api = 1;
    lock.rules_version = tactics::kTacticsRulesVersion;
    for (const LoadedPackage& p : loaded.packages) {
        lock.packages.push_back(LockedPackage{p.manifest.id, p.manifest.version.to_string(), p.manifest.kind, p.content_id});
    }
    lock.resolutions = loaded.resolved.resolutions();
    lock.sim_fingerprint = loaded.sim_fingerprint;
    return lock;
}

Json lock_to_json(const ModsLock& lock) {
    Json::Array packages;
    for (const LockedPackage& p : lock.packages) {
        packages.push_back(Json(Json::Object{{"id", Json(p.id)},
                                             {"version", Json(p.version)},
                                             {"kind", Json(p.kind)},
                                             {"content_id", Json(p.content_id)}}));
    }
    Json::Array resolutions;
    for (const content::ConflictResolution& r : lock.resolutions) {
        resolutions.push_back(Json(Json::Object{{"target", Json(r.target)}, {"path", Json(r.path)}, {"author", Json(r.author)}}));
    }
    return Json(Json::Object{{"lock_version", Json(kLockVersion)},
                             {"mod_api", Json(lock.mod_api)},
                             {"rules_version", Json(lock.rules_version)},
                             {"packages", Json(std::move(packages))},
                             {"resolutions", Json(std::move(resolutions))},
                             {"sim_fingerprint", Json(lock.sim_fingerprint)}});
}

foundation::Result<ModsLock> lock_from_json(const Json& j) {
    auto bad = [](const std::string& field, const std::string& detail) {
        return lock_error(ErrorCode::ValidationFailed, field, "invalid_lock", detail);
    };
    if (!j.is_object() || j["lock_version"].as_int(0) != kLockVersion) return bad("/lock_version", "unsupported lock version");
    ModsLock lock;
    lock.mod_api = static_cast<int>(j["mod_api"].as_int(0));
    lock.rules_version = static_cast<int>(j["rules_version"].as_int(0));
    lock.sim_fingerprint = j["sim_fingerprint"].as_string();
    if (!is_hex64(lock.sim_fingerprint)) return bad("/sim_fingerprint", "expected 64 hex digits");
    const Json& packages = j["packages"];
    if (!packages.is_array() || packages.size() == 0) return bad("/packages", "expected a non-empty array");
    for (std::size_t i = 0; i < packages.size(); ++i) {
        const Json& p = packages[i];
        LockedPackage lp{p["id"].as_string(), p["version"].as_string(), p["kind"].as_string(), p["content_id"].as_string()};
        if (lp.id.empty() || lp.version.empty() || !is_hex64(lp.content_id)) {
            return bad("/packages/" + std::to_string(i), "id, version and content_id required");
        }
        lock.packages.push_back(std::move(lp));
    }
    const Json& resolutions = j["resolutions"];
    for (std::size_t i = 0; i < resolutions.size(); ++i) {
        const Json& r = resolutions[i];
        lock.resolutions.push_back(content::ConflictResolution{r["target"].as_string(), r["path"].as_string(), r["author"].as_string()});
    }
    return lock;
}

foundation::Status archive_packages(const LoadedContent& loaded, const std::string& store_root) {
    for (const LoadedPackage& p : loaded.packages) {
        const fs::path final_dir = fs::path(store_root) / p.content_id;
        std::error_code ec;
        if (fs::exists(final_dir, ec)) {
            // Already archived (maybe by another campaign): check, never rewrite.
            auto existing = read_package_dir(final_dir.string());
            if (!existing.ok() || existing.value().content_id != p.content_id) {
                return foundation::Status::err(lock_error(ErrorCode::InvariantFailed, final_dir.string(), "archive_corrupted",
                                                          p.manifest.key()));
            }
            continue;
        }
        const fs::path tmp = fs::path(store_root) / (p.content_id + ".tmp");
        fs::remove_all(tmp, ec);
        bool ok = write_file(tmp / "manifest.json", p.manifest_bytes);
        for (std::size_t i = 0; ok && i < p.files.size(); ++i) ok = write_file(tmp / p.files[i].path, p.file_bytes[i]);
        if (!ok) {
            fs::remove_all(tmp, ec);
            return foundation::Status::err(lock_error(ErrorCode::IoError, tmp.string(), "archive_write_failed", p.manifest.key()));
        }
        auto check = read_package_dir(tmp.string());
        if (!check.ok() || check.value().content_id != p.content_id) {
            fs::remove_all(tmp, ec);
            return foundation::Status::err(lock_error(ErrorCode::IoError, tmp.string(), "archive_verify_failed", p.manifest.key()));
        }
        fs::rename(tmp, final_dir, ec);
        if (ec) {
            fs::remove_all(tmp, ec);
            return foundation::Status::err(lock_error(ErrorCode::IoError, final_dir.string(), "archive_rename_failed", p.manifest.key()));
        }
    }
    return foundation::Status::success();
}

foundation::Result<LoadedContent> load_locked(const ModsLock& lock, const std::string& store_root,
                                              const std::vector<std::string>& installed_dirs) {
    if (lock.mod_api != 1) {
        return lock_error(ErrorCode::Unsupported, "mod_api", "unsupported_mod_api", std::to_string(lock.mod_api));
    }
    if (lock.rules_version != tactics::kTacticsRulesVersion) {
        return lock_error(ErrorCode::Unsupported, "rules_version", "rules_version_mismatch",
                          "lock " + std::to_string(lock.rules_version) + ", build " + std::to_string(tactics::kTacticsRulesVersion));
    }
    std::vector<std::string> dirs;
    for (const LockedPackage& lp : lock.packages) {
        std::string found;
        const fs::path archived = fs::path(store_root) / lp.content_id;
        std::error_code ec;
        if (!store_root.empty() && fs::exists(archived, ec)) {
            auto pkg = read_package_dir(archived.string());
            if (pkg.ok() && pkg.value().content_id == lp.content_id) found = archived.string();
        }
        for (std::size_t i = 0; found.empty() && i < installed_dirs.size(); ++i) {
            auto pkg = read_package_dir(installed_dirs[i]);
            if (pkg.ok() && pkg.value().content_id == lp.content_id) found = installed_dirs[i];
        }
        if (found.empty()) {
            // Never substitute another copy: name what is missing.
            return lock_error(ErrorCode::NotFound, lp.id, "package_unavailable",
                              lp.id + "@" + lp.version + " content " + lp.content_id.substr(0, 12));
        }
        dirs.push_back(found);
    }
    auto loaded = load_packages(dirs, lock.resolutions);
    if (!loaded.ok()) return loaded.error();
    for (std::size_t i = 0; i < lock.packages.size(); ++i) {
        if (loaded.value().packages[i].content_id != lock.packages[i].content_id) {
            return lock_error(ErrorCode::InvariantFailed, lock.packages[i].id, "load_order_mismatch", "");
        }
    }
    if (loaded.value().sim_fingerprint != lock.sim_fingerprint) {
        return lock_error(ErrorCode::ContentMismatch, "sim_fingerprint", "fingerprint_mismatch",
                          loaded.value().sim_fingerprint.substr(0, 12) + " != " + lock.sim_fingerprint.substr(0, 12));
    }
    return loaded;
}

}  // namespace sim::imperium
