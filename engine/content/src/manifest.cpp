#include "content/manifest.hpp"

#include <algorithm>
#include <map>
#include <set>

#include "foundation/string_id.hpp"

namespace sim::content {

using foundation::Error;
using foundation::ErrorCode;

bool is_safe_relative_path(std::string_view path) {
    if (path.empty() || path.size() > 512) return false;
    if (path.front() == '/' || path.front() == '\\') return false;
    if (path.find('\\') != std::string_view::npos) return false;
    if (path.size() >= 2 && path[1] == ':') return false;
    std::size_t start = 0;
    while (start <= path.size()) {
        const std::size_t slash = path.find('/', start);
        const std::string_view part =
            path.substr(start, slash == std::string_view::npos ? std::string_view::npos : slash - start);
        if (part.empty() || part == "." || part == "..") return false;
        if (slash == std::string_view::npos) break;
        start = slash + 1;
    }
    return true;
}

namespace {
std::string lower_ascii(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

Error manifest_error(const std::string& pointer, const std::string& key, const std::string& detail) {
    return foundation::make_error(ErrorCode::ValidationFailed, pointer, key, detail);
}

foundation::Result<std::vector<std::string>> parse_string_list(const Json& m, const std::string& field) {
    std::vector<std::string> out;
    if (!m.contains(field)) return out;
    const Json& v = m[field];
    if (!v.is_array()) return manifest_error("/" + field, "expected_array", field);
    for (std::size_t i = 0; i < v.size(); ++i) {
        if (!v[i].is_string()) {
            return manifest_error("/" + field + "/" + std::to_string(i), "expected_string", field);
        }
        out.push_back(v[i].as_string());
    }
    return out;
}
}  // namespace

foundation::Result<Manifest> parse_manifest(const Json& json) {
    if (!json.is_object()) return manifest_error("", "expected_object", "manifest must be an object");
    Manifest m;

    const Json& id = json["id"];
    if (!id.is_string() || !foundation::is_valid_local_component(id.as_string())) {
        return manifest_error("/id", "invalid_package_id", "id must match [a-z][a-z0-9_]*");
    }
    m.id = id.as_string();

    const Json& ver = json["version"];
    if (!ver.is_string()) return manifest_error("/version", "invalid_version", "version must be a string");
    auto parsed_version = parse_version(ver.as_string());
    if (!parsed_version.ok()) return parsed_version.error();
    m.version = parsed_version.value();

    if (!json.contains("mod_api")) return manifest_error("/mod_api", "missing_field", "mod_api");
    const Json& api = json["mod_api"];
    if (!api.is_int() || api.as_int() != 1) {
        return manifest_error("/mod_api", "unsupported_mod_api",
                              "mod_api=" + std::to_string(api.as_int()) + " (supported: 1)");
    }
    m.mod_api = 1;

    if (!json.contains("kind")) return manifest_error("/kind", "missing_field", "kind");
    if (!json["kind"].is_string()) return manifest_error("/kind", "expected_string", "kind");
    m.kind = json["kind"].as_string();
    if (m.kind != "base" && m.kind != "addon" && m.kind != "scenario" && m.kind != "conversion") {
        return manifest_error("/kind", "invalid_kind", m.kind);
    }

    // requires: [{"id":"base","version":">=1.0.0 <2.0.0"}]
    if (json.contains("requires")) {
        const Json& req = json["requires"];
        if (!req.is_array()) return manifest_error("/requires", "expected_array", "requires");
        std::set<std::string> seen;
        for (std::size_t i = 0; i < req.size(); ++i) {
            const Json& r = req[i];
            const std::string ptr = "/requires/" + std::to_string(i);
            if (!r.is_object() || !r["id"].is_string() || !r["version"].is_string()) {
                return manifest_error(ptr, "invalid_requires", "requires entries need id and version range");
            }
            ManifestDependency dep{r["id"].as_string(), r["version"].as_string()};
            if (dep.id == m.id) return manifest_error(ptr, "self_dependency", dep.id);
            if (!seen.insert(dep.id).second) return manifest_error(ptr, "duplicate_requires", dep.id);
            auto range = parse_range(dep.range);
            if (!range.ok()) {
                return manifest_error(ptr + "/version", "invalid_range", dep.range);
            }
            m.requires.push_back(std::move(dep));
        }
    }

    {
        auto after = parse_string_list(json, "after");
        if (!after.ok()) return after.error();
        m.after = after.value();
    }
    {
        auto conflicts = parse_string_list(json, "conflicts");
        if (!conflicts.ok()) return conflicts.error();
        m.conflicts = conflicts.value();
    }
    if (json.contains("conflicts")) {
        for (std::size_t i = 0; i < m.conflicts.size(); ++i) {
            if (m.conflicts[i] == m.id) {
                return manifest_error("/conflicts/" + std::to_string(i), "self_conflict", m.id);
            }
        }
    }

    if (!json.contains("files")) return manifest_error("/files", "missing_field", "files");
    {
        auto files = parse_string_list(json, "files");
        if (!files.ok()) return files.error();
        m.files = files.value();
        std::set<std::string> folded;
        for (std::size_t i = 0; i < m.files.size(); ++i) {
            const std::string ptr = "/files/" + std::to_string(i);
            if (!is_safe_relative_path(m.files[i])) {
                return manifest_error(ptr, "unsafe_path", m.files[i]);
            }
            if (!folded.insert(lower_ascii(m.files[i])).second) {
                return manifest_error(ptr, "duplicate_file", m.files[i]);
            }
        }
    }
    return m;
}

foundation::Result<ResolvedProfile> resolve_packages(const std::vector<Manifest>& available,
                                                     const std::vector<std::string>& enabled) {
    // Index available packages by key and profile order by package id.
    std::map<std::string, const Manifest*> by_key;
    for (const Manifest& m : available) by_key[m.key()] = &m;

    std::vector<const Manifest*> chosen;
    std::map<std::string, std::size_t> profile_pos;
    for (std::size_t i = 0; i < enabled.size(); ++i) {
        auto it = by_key.find(enabled[i]);
        if (it == by_key.end()) {
            return foundation::make_error(ErrorCode::NotFound, "/profile/" + std::to_string(i), "package_not_found",
                                          enabled[i]);
        }
        const Manifest* m = it->second;
        if (profile_pos.count(m->id)) {
            return foundation::make_error(ErrorCode::ValidationFailed, "/profile/" + std::to_string(i),
                                          "duplicate_package_id", m->id);
        }
        profile_pos[m->id] = i;
        chosen.push_back(m);
    }

    // Requirements and conflicts.
    for (const Manifest* m : chosen) {
        for (const auto& dep : m->requires) {
            auto it = profile_pos.find(dep.id);
            if (it == profile_pos.end()) {
                return foundation::make_error(ErrorCode::ValidationFailed, m->key(), "missing_dependency",
                                              "requires " + dep.id + " " + dep.range);
            }
            auto range = parse_range(dep.range);
            if (!range.ok()) return range.error();
            const SemVersion& have = chosen[it->second]->version;
            if (!satisfies(have, range.value())) {
                return foundation::make_error(ErrorCode::ValidationFailed, m->key(), "version_mismatch",
                                              dep.id + " requires " + dep.range + " but profile has " +
                                                  have.to_string());
            }
        }
        for (const std::string& c : m->conflicts) {
            if (profile_pos.count(c)) {
                return foundation::make_error(ErrorCode::ValidationFailed, m->key(), "conflict", m->id + " conflicts " + c);
            }
        }
    }
    // A conflict declared by either side blocks the combination (symmetric in effect).

    // Precedence edges: dependency before dependent, after-a before-a.
    const std::size_t n = chosen.size();
    std::vector<std::set<std::size_t>> out_edges(n);
    std::vector<int> indegree(n, 0);
    auto add_edge = [&](std::size_t from, std::size_t to) {
        if (from == to) return;
        if (out_edges[from].insert(to).second) ++indegree[to];
    };
    for (std::size_t i = 0; i < n; ++i) {
        for (const auto& dep : chosen[i]->requires) add_edge(profile_pos[dep.id], i);
        for (const std::string& a : chosen[i]->after) {
            auto it = profile_pos.find(a);
            if (it != profile_pos.end()) add_edge(it->second, i);
        }
    }

    // Kahn with deterministic selection: profile order, then lexicographic ID.
    std::vector<std::size_t> ready;
    for (std::size_t i = 0; i < n; ++i) {
        if (indegree[i] == 0) ready.push_back(i);
    }
    std::sort(ready.begin(), ready.end(), [&](std::size_t a, std::size_t b) {
        if (profile_pos[chosen[a]->id] != profile_pos[chosen[b]->id])
            return profile_pos[chosen[a]->id] < profile_pos[chosen[b]->id];
        return chosen[a]->id < chosen[b]->id;
    });
    ResolvedProfile result;
    while (!ready.empty()) {
        const std::size_t u = ready.front();
        ready.erase(ready.begin());
        result.ordered.push_back(*chosen[u]);
        for (std::size_t v : out_edges[u]) {
            if (--indegree[v] == 0) {
                ready.push_back(v);
                std::sort(ready.begin(), ready.end(), [&](std::size_t a, std::size_t b) {
                    if (profile_pos[chosen[a]->id] != profile_pos[chosen[b]->id])
                        return profile_pos[chosen[a]->id] < profile_pos[chosen[b]->id];
                    return chosen[a]->id < chosen[b]->id;
                });
            }
        }
    }
    if (result.ordered.size() != n) {
        // Report a concrete cycle chain among the remaining nodes.
        std::string chain;
        for (std::size_t i = 0; i < n; ++i) {
            if (indegree[i] > 0) {
                chain = chosen[i]->id;
                std::size_t cur = i;
                for (int guard = 0; guard < static_cast<int>(n) + 1; ++guard) {
                    std::size_t next = n;
                    for (std::size_t v : out_edges[cur]) {
                        if (indegree[v] > 0) {
                            next = v;
                            break;
                        }
                    }
                    if (next == n) break;
                    chain += " -> " + chosen[next]->id;
                    cur = next;
                    if (cur == i || guard > static_cast<int>(n)) break;
                }
                break;
            }
        }
        return foundation::make_error(ErrorCode::ValidationFailed, "/profile", "dependency_cycle", chain);
    }
    return result;
}

}  // namespace sim::content
