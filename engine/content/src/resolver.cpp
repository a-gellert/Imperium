#include "content/resolver.hpp"

#include <algorithm>
#include <set>
#include <tuple>

#include "foundation/sha256.hpp"
#include "foundation/string_id.hpp"

namespace sim::content {

using foundation::Error;
using foundation::ErrorCode;

namespace {

Error rerr(const std::string& key, const std::string& field, const std::string& detail) {
    return foundation::make_error(ErrorCode::ValidationFailed, field, key, detail);
}

// Object members sorted by key at every level: {"a":1,"b":2} and {"b":2,"a":1} are one value.
Json canonicalize(const Json& v) {
    if (v.is_object()) {
        Json::Object members;
        for (const auto& kv : v.members()) members.emplace_back(kv.first, canonicalize(kv.second));
        std::sort(members.begin(), members.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
        return Json(std::move(members));
    }
    if (v.is_array()) {
        Json::Array items;
        for (const Json& item : v.items()) items.push_back(canonicalize(item));
        return Json(std::move(items));
    }
    return v;
}

std::string canonical_dump(const Json& v) { return canonicalize(v).dump(); }

bool json_equals(const Json& a, const Json& b) { return canonical_dump(a) == canonical_dump(b); }

// "/a" and "/a/b": a set of one replaces the value the other writes.
bool paths_overlap(const std::string& a, const std::string& b) {
    if (a == b) return true;
    const std::string& shorter = a.size() < b.size() ? a : b;
    const std::string& longer = a.size() < b.size() ? b : a;
    return longer.compare(0, shorter.size(), shorter) == 0 && longer[shorter.size()] == '/';
}

// Deep merge: nested objects merge by field; arrays and scalars from `child` replace the parent value.
Json merge_definitions(const Json& parent, const Json& child) {
    if (!parent.is_object() || !child.is_object()) return child;
    Json out = parent;
    for (const auto& kv : child.members()) {
        const Json* existing = out.find(kv.first);
        if (existing != nullptr && existing->is_object() && kv.second.is_object()) {
            out.set(kv.first, merge_definitions(*existing, kv.second));
        } else {
            out.set(kv.first, kv.second);
        }
    }
    return out;
}

std::vector<std::string> split_pointer(const std::string& path) {
    std::vector<std::string> parts;
    if (path.empty() || path[0] != '/') return parts;
    std::size_t start = 1;
    while (start <= path.size()) {
        const std::size_t slash = path.find('/', start);
        const std::string raw = path.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
        if (raw.empty()) return {};  // invalid pointer
        // RFC 6901 escapes: ~1 is "/", ~0 is "~"; any other "~" is invalid.
        std::string seg;
        for (std::size_t i = 0; i < raw.size(); ++i) {
            if (raw[i] != '~') {
                seg += raw[i];
            } else if (i + 1 < raw.size() && (raw[i + 1] == '0' || raw[i + 1] == '1')) {
                seg += raw[i + 1] == '0' ? '~' : '/';
                ++i;
            } else {
                return {};
            }
        }
        parts.push_back(seg);
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    return parts;
}

struct RawDef {
    std::string type;
    std::string id;
    std::string package_key;
    std::string package_id;
    Json raw;
};

}  // namespace

const ResolvedDefinition* ResolvedContent::find(const std::string& type, const std::string& id) const {
    for (const ResolvedDefinition& d : definitions_) {
        if (d.type == type && d.id == id) return &d;
    }
    return nullptr;
}

foundation::Result<ResolvedContent> resolve_content(const std::vector<Manifest>& ordered,
                                                    const std::map<std::string, std::vector<PackageFile>>& files,
                                                    const std::vector<ConflictResolution>& resolutions) {
    // ---- 1. Registration (in package load order, files in manifest order) ----
    std::vector<RawDef> raw_defs;
    struct RawPatch {
        std::string target;
        std::string op;
        std::string path;
        Json value;
        std::string package_key;
        std::string package_id;
        std::string file;
    };
    std::vector<RawPatch> patches;

    for (const Manifest& m : ordered) {
        auto it = files.find(m.key());
        if (it == files.end()) continue;
        for (const PackageFile& f : it->second) {
            const Json& doc = f.json;
            if (!doc.is_object()) continue;
            const bool looks_like_def = doc.contains("type") || doc.contains("id");
            const bool looks_like_patch = doc.contains("target") || doc.contains("op");
            if (looks_like_def && !(doc["type"].is_string() && doc["id"].is_string())) {
                return rerr("invalid_definition", f.path, "type and id must both be strings");
            }
            if (looks_like_def && doc.contains("extends") && !doc["extends"].is_string()) {
                return rerr("invalid_definition", f.path, "extends must be a string");
            }
            if (!looks_like_def && looks_like_patch &&
                !(doc["target"].is_string() && doc["op"].is_string() && doc["path"].is_string())) {
                return rerr("invalid_patch", f.path, "target, op and path must all be strings");
            }
            if (looks_like_def) {
                RawDef d;
                d.type = doc["type"].as_string();
                d.id = doc["id"].as_string();
                d.package_key = m.key();
                d.package_id = m.id;
                d.raw = doc;
                if (d.type.empty()) return rerr("invalid_definition", f.path, "missing type");
                std::string_view ns, local;
                if (!foundation::split_qualified_key(d.id, ns, local)) {
                    return rerr("invalid_definition_id", f.path, d.id);
                }
                if (ns != m.id) {
                    return rerr("foreign_namespace", f.path, d.id + " defined in package " + m.id);
                }
                for (const RawDef& other : raw_defs) {
                    if (other.type == d.type && other.id == d.id) {
                        return rerr("duplicate_definition", f.path, d.type + " " + d.id + " already in " + other.package_key);
                    }
                    // Patches name their target by id alone, so an id belongs to one definition.
                    if (other.id == d.id) {
                        return rerr("duplicate_definition", f.path,
                                    d.id + " is already a " + other.type + " in " + other.package_key);
                    }
                }
                raw_defs.push_back(std::move(d));
            } else if (looks_like_patch) {
                RawPatch p;
                p.target = doc["target"].as_string();
                p.op = doc["op"].as_string();
                p.path = doc["path"].as_string();
                p.value = doc.contains("value") ? doc["value"] : Json();
                p.package_key = m.key();
                p.package_id = m.id;
                p.file = f.path;
                if (p.op != "set" && p.op != "add_unique" && p.op != "remove_value") {
                    return rerr("unsupported_patch_op", f.path, p.op);
                }
                patches.push_back(std::move(p));
            }
            // Other documents (locales, payloads) are ignored by the definition resolver.
        }
    }

    // ---- 2. extends expansion (before any patch; a later parent change never affects a child) ----
    std::map<std::pair<std::string, std::string>, Json> expanded;
    std::map<std::pair<std::string, std::string>, int> state;  // 0 = new, 1 = visiting, 2 = done
    struct Expander {
        const std::vector<RawDef>& defs;
        std::map<std::pair<std::string, std::string>, Json>& out;
        std::map<std::pair<std::string, std::string>, int>& state;
        std::string chain;
        // Returns the expanded definition or an error.
        foundation::Result<Json> run(const std::string& type, const std::string& id) {
            const auto key = std::make_pair(type, id);
            const RawDef* raw = nullptr;
            for (const RawDef& d : defs) {
                if (d.type == type && d.id == id) { raw = &d; break; }
            }
            if (!raw) {
                return rerr("extends_missing", "extends", "no parent " + type + " " + id +
                                                       (chain.empty() ? "" : " (chain " + chain + ")"));
            }
            if (state[key] == 2) return out[key];
            if (state[key] == 1) {
                return rerr("extends_cycle", "extends", chain.empty() ? id : chain + " -> " + id);
            }
            state[key] = 1;
            const std::string previous_chain = chain;
            chain = chain.empty() ? id : chain + " -> " + id;
            Json result;
            if (raw->raw["extends"].is_string()) {
                const std::string parent_id = raw->raw["extends"].as_string();
                // Type change is forbidden: the parent is looked up with the same type.
                auto parent = run(type, parent_id);
                if (!parent.ok()) return parent.error();
                Json own = raw->raw;
                own.erase("extends");
                result = merge_definitions(parent.value(), own);
            } else {
                result = raw->raw;
            }
            result.set("type", Json(type));
            result.set("id", Json(id));
            chain = previous_chain;
            state[key] = 2;
            out[key] = result;
            return result;
        }
    };
    Expander expander{raw_defs, expanded, state, ""};
    for (const RawDef& d : raw_defs) {
        if (state[std::make_pair(d.type, d.id)] == 2) continue;
        auto r = expander.run(d.type, d.id);
        if (!r.ok()) return r.error();
    }

    ResolvedContent resolved;
    resolved.definitions_.reserve(raw_defs.size());
    for (const RawDef& d : raw_defs) {
        ResolvedDefinition rd;
        rd.type = d.type;
        rd.id = d.id;
        rd.package = d.package_key;
        rd.data = expanded[std::make_pair(d.type, d.id)];
        resolved.definitions_.push_back(std::move(rd));
    }
    auto find_def = [&](const std::string& id) -> ResolvedDefinition* {
        for (ResolvedDefinition& d : resolved.definitions_) {
            if (d.id == id) return &d;
        }
        return nullptr;
    };

    // ---- 3. Patches in load order with conflict detection ----
    struct SetRecord {
        std::string value;
        std::string author;
    };
    std::map<std::pair<std::string, std::string>, SetRecord> set_records;  // (target, path) -> last set
    struct AddedRecord {
        std::string author;
    };
    std::map<std::tuple<std::string, std::string, std::string>, AddedRecord> added_records;  // (target,path,value)

    // Profile choices: one author per (target, path); the author must exist and patch that pair.
    std::map<std::pair<std::string, std::string>, std::string> chosen;
    for (const ConflictResolution& r : resolutions) {
        if (!chosen.emplace(std::make_pair(r.target, r.path), r.author).second) {
            return rerr("duplicate_resolution", "profile", r.target + r.path);
        }
        bool authored = false;
        for (const RawPatch& p : patches) authored = authored || (p.target == r.target && p.path == r.path && p.package_id == r.author);
        if (!authored) {
            return rerr("resolution_without_patch", "profile", r.author + " has no patch on " + r.target + r.path);
        }
    }
    std::set<std::string> contributors;
    for (const RawDef& d : raw_defs) contributors.insert(d.package_key);

    for (const RawPatch& p : patches) {
        auto choice = chosen.find(std::make_pair(p.target, p.path));
        if (choice != chosen.end() && choice->second != p.package_id) {
            PatchAudit skipped{p.target, p.path, p.op, p.package_key, canonical_dump(p.value)};
            skipped.overridden = true;
            resolved.audit_.push_back(std::move(skipped));
            continue;
        }
        const bool resolved_pair = choice != chosen.end();
        contributors.insert(p.package_key);
        ResolvedDefinition* def = find_def(p.target);
        if (!def) return rerr("patch_target_missing", p.file, p.target);
        // The target definition itself cannot be renamed or retyped.
        if (p.path == "/id" || p.path == "/type") return rerr("forbidden_patch_field", p.file, p.path);
        const std::vector<std::string> parts = split_pointer(p.path);
        if (parts.empty()) return rerr("invalid_patch_path", p.file, p.path);
        // Navigate to the container that owns the last path segment.
        Json* container = &def->data;
        for (std::size_t i = 0; i + 1 < parts.size(); ++i) {
            const Json* next = container->find(parts[i]);
            if (!next) return rerr("invalid_patch_path", p.file, p.path);
            container = const_cast<Json*>(next);
        }
        const std::string& field = parts.back();
        const std::string canonical = canonical_dump(p.value);

        if (p.op == "set") {
            if (parts.size() == 1 && (field == "id" || field == "type")) {
                return rerr("forbidden_patch_field", p.file, p.path);
            }
            const auto key = std::make_pair(p.target, p.path);
            for (const auto& rec : set_records) {
                if (resolved_pair || rec.first.first != p.target || rec.second.author == p.package_key) continue;
                const bool same_path = rec.first.second == p.path;
                if (same_path ? rec.second.value != canonical : paths_overlap(rec.first.second, p.path)) {
                    return rerr("patch_conflict", p.file,
                                p.target + p.path + ": " + rec.second.author + " (" + rec.first.second + ") and " +
                                    p.package_key + " set overlapping values");
                }
            }
            if (!container->is_object()) return rerr("invalid_patch_path", p.file, p.path);
            container->set(field, p.value);
            set_records[key] = SetRecord{canonical, p.package_key};
        } else {
            const Json* arr_const = container->find(field);
            if (!arr_const || !arr_const->is_array()) return rerr("invalid_patch_path", p.file, p.target + p.path);
            Json* arr = const_cast<Json*>(arr_const);
            if (p.op == "add_unique") {
                bool exists = false;
                for (std::size_t i = 0; i < arr->size(); ++i) {
                    if (json_equals((*arr)[i], p.value)) { exists = true; break; }
                }
                // Only a real insertion has an author: re-adding an existing value changes nothing.
                if (!exists) {
                    arr->push_back(p.value);
                    added_records[std::make_tuple(p.target, p.path, canonical)] = AddedRecord{p.package_key};
                }
            } else {  // remove_value
                std::size_t found = arr->size();
                for (std::size_t i = 0; i < arr->size(); ++i) {
                    if (json_equals((*arr)[i], p.value)) { found = i; break; }
                }
                if (found == arr->size()) {
                    return rerr("remove_missing_value", p.file, p.target + p.path + " has no " + canonical);
                }
                const auto key = std::make_tuple(p.target, p.path, canonical);
                auto rec = added_records.find(key);
                if (!resolved_pair && rec != added_records.end() && rec->second.author != p.package_key) {
                    return rerr("patch_conflict", p.file,
                                "removal of an element added by " + rec->second.author + ": " + p.target + p.path);
                }
                Json::Array& items = arr->items();
                items.erase(items.begin() + static_cast<std::ptrdiff_t>(found));
                if (rec != added_records.end()) added_records.erase(rec);
            }
        }
        resolved.audit_.push_back(PatchAudit{p.target, p.path, p.op, p.package_key, canonical});
    }

    resolved.resolutions_ = resolutions;
    std::sort(resolved.resolutions_.begin(), resolved.resolutions_.end(), [](const auto& a, const auto& b) {
        return std::tie(a.target, a.path, a.author) < std::tie(b.target, b.path, b.author);
    });
    for (const Manifest& m : ordered) {
        if (contributors.count(m.key()) != 0) resolved.game_packages_.push_back(m.key());
    }

    // ---- 4. Reference checks (roster unit_ids must point to existing unit definitions) ----
    for (const ResolvedDefinition& d : resolved.definitions_) {
        if (d.type == "roster" && d.data.contains("unit_ids")) {
            if (!d.data["unit_ids"].is_array()) return rerr("invalid_reference_field", d.id, "unit_ids must be an array");
            for (std::size_t i = 0; i < d.data["unit_ids"].size(); ++i) {
                const std::string ref = d.data["unit_ids"][i].as_string();
                if (!resolved.find("unit", ref)) {
                    return rerr("dangling_reference", d.id, "unit_ids references unknown unit " + ref);
                }
            }
        }
    }
    return resolved;
}

namespace {

bool ends_with(const std::string& s, const char* suffix) {
    const std::size_t n = std::char_traits<char>::length(suffix);
    return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

// Game fields only: translation keys and visual templates never change the simulation.
Json strip_presentation(const Json& v) {
    if (v.is_object()) {
        Json::Object members;
        for (const auto& kv : v.members()) {
            if (kv.first == "visual" || ends_with(kv.first, "_key")) continue;
            members.emplace_back(kv.first, strip_presentation(kv.second));
        }
        return Json(std::move(members));
    }
    if (v.is_array()) {
        Json::Array items;
        for (const Json& item : v.items()) items.push_back(strip_presentation(item));
        return Json(std::move(items));
    }
    return v;
}

}  // namespace

std::string sim_fingerprint(const ResolvedContent& content) {
    foundation::Sha256 h;
    auto field = [&](const std::string& s) {
        // Length-prefixed, so no two different sequences of fields hash the same text.
        const std::string len = std::to_string(s.size()) + ":";
        h.update(len);
        h.update(s);
    };
    field("imperium.sim_fingerprint/1");
    field("packages");
    for (const std::string& key : content.game_packages()) field(key.substr(0, key.find('@')));
    std::vector<const ResolvedDefinition*> defs;
    for (const ResolvedDefinition& d : content.definitions()) defs.push_back(&d);
    std::sort(defs.begin(), defs.end(), [](const ResolvedDefinition* a, const ResolvedDefinition* b) {
        return std::tie(a->type, a->id) < std::tie(b->type, b->id);
    });
    field("definitions");
    for (const ResolvedDefinition* d : defs) {
        field(d->type);
        field(d->id);
        field(canonical_dump(strip_presentation(d->data)));
    }
    field("resolutions");
    for (const ConflictResolution& r : content.resolutions()) {
        field(r.target);
        field(r.path);
        field(r.author);
    }
    return h.hex_digest();
}

}  // namespace sim::content
