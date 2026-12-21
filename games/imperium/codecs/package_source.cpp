#include "codecs/package_source.hpp"

#include <fstream>
#include <map>

#include "foundation/sha256.hpp"

namespace sim::imperium {

using foundation::ErrorCode;

namespace {

foundation::Error pkg_error(ErrorCode code, const std::string& field, const std::string& key, const std::string& detail) {
    return foundation::make_error(code, field, key, detail);
}

std::string join_path(const std::string& dir, const std::string& file) {
    if (dir.empty()) return file;
    const char last = dir.back();
    return (last == '/' || last == '\\') ? dir + file : dir + "/" + file;
}

// Reads a file with the size checked before the buffer is allocated.
foundation::Result<std::string> read_limited(const std::string& path) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return pkg_error(ErrorCode::NotFound, path, "file_not_found", path);
    const std::streamoff size = f.tellg();
    if (size < 0) return pkg_error(ErrorCode::InvalidArgument, path, "file_unreadable", path);
    if (static_cast<std::uint64_t>(size) > kMaxJsonBytes) {
        return pkg_error(ErrorCode::ValidationFailed, path, "file_too_large",
                         std::to_string(size) + " bytes > " + std::to_string(kMaxJsonBytes));
    }
    std::string text(static_cast<std::size_t>(size), '\0');
    f.seekg(0);
    if (size > 0 && !f.read(&text[0], size)) return pkg_error(ErrorCode::InvalidArgument, path, "file_unreadable", path);
    return text;
}

foundation::Result<content::Json> parse_json(const std::string& path, const std::string& text) {
    auto parsed = content::Json::parse(text);
    if (!parsed.ok()) {
        foundation::Error e = parsed.error();
        e.field = path + (e.field.empty() ? "" : "#" + e.field);
        return e;
    }
    return parsed;
}

bool ends_with(const std::string& s, const char* suffix) {
    const std::string suf(suffix);
    return s.size() >= suf.size() && s.compare(s.size() - suf.size(), suf.size(), suf) == 0;
}

}  // namespace

foundation::Result<LoadedPackage> read_package_dir(const std::string& dir) {
    const std::string manifest_path = join_path(dir, "manifest.json");
    auto manifest_text = read_limited(manifest_path);
    if (!manifest_text.ok()) return manifest_text.error();
    auto manifest_doc = parse_json(manifest_path, manifest_text.value());
    if (!manifest_doc.ok()) return manifest_doc.error();
    auto manifest = content::parse_manifest(manifest_doc.value());
    if (!manifest.ok()) {
        foundation::Error e = manifest.error();
        e.field = join_path(dir, "manifest.json") + "#" + e.field;
        return e;
    }
    LoadedPackage pkg;
    pkg.dir = dir;
    pkg.manifest = manifest.value();
    pkg.manifest_bytes = manifest_text.value();
    foundation::Sha256 id;
    auto field = [&](const std::string& s) {
        id.update(std::to_string(s.size()) + ":");
        id.update(s);
    };
    field("imperium.package/1");
    field(pkg.manifest_bytes);
    for (const std::string& rel : pkg.manifest.files) {
        if (!content::is_safe_relative_path(rel)) {
            return pkg_error(ErrorCode::ValidationFailed, pkg.manifest.key(), "unsafe_path", rel);
        }
        if (!ends_with(rel, ".json")) {
            return pkg_error(ErrorCode::ValidationFailed, pkg.manifest.key(), "unsupported_file", rel);
        }
        const std::string path = join_path(dir, rel);
        auto text = read_limited(path);
        if (!text.ok()) return text.error();
        auto doc = parse_json(path, text.value());
        if (!doc.ok()) return doc.error();
        field(rel);
        field(text.value());
        pkg.files.push_back(content::PackageFile{pkg.manifest.id, rel, doc.value()});
        pkg.file_bytes.push_back(std::move(text.value()));
    }
    pkg.content_id = id.hex_digest();
    return pkg;
}

foundation::Result<LoadedContent> load_packages(const std::vector<std::string>& dirs,
                                                const std::vector<content::ConflictResolution>& resolutions) {
    if (dirs.empty()) return pkg_error(ErrorCode::InvalidArgument, "packages", "no_packages", "");
    std::vector<content::Manifest> available;
    std::vector<std::string> enabled;
    std::map<std::string, std::vector<content::PackageFile>> files;
    std::map<std::string, LoadedPackage> by_key;
    for (const std::string& dir : dirs) {
        auto pkg = read_package_dir(dir);
        if (!pkg.ok()) return pkg.error();
        const std::string key = pkg.value().manifest.key();
        if (files.count(key) != 0) return pkg_error(ErrorCode::ValidationFailed, dir, "duplicate_package", key);
        available.push_back(pkg.value().manifest);
        enabled.push_back(key);
        files[key] = pkg.value().files;
        by_key[key] = std::move(pkg.value());
    }
    auto profile = content::resolve_packages(available, enabled);
    if (!profile.ok()) return profile.error();
    auto resolved = content::resolve_content(profile.value().ordered, files, resolutions);
    if (!resolved.ok()) return resolved.error();
    LoadedContent out;
    out.ordered = profile.value().ordered;
    for (const content::Manifest& m : out.ordered) out.packages.push_back(std::move(by_key[m.key()]));
    out.resolved = std::move(resolved.value());
    out.sim_fingerprint = content::sim_fingerprint(out.resolved);
    return out;
}

}  // namespace sim::imperium
