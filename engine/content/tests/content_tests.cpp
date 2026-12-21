#include <fstream>
#include <sstream>

#include "content/json.hpp"
#include "content/manifest.hpp"
#include "content/resolver.hpp"
#include "content/version.hpp"
#include "foundation/test.hpp"

using namespace sim::content;

SIM_TEST(json_parse_and_dump) {
    auto r = Json::parse(R"({"a": 1, "b": [true, null, "x\n\u00e9"], "c": {"d": -2.5}})");
    SIM_CHECK(r.ok());
    const Json& j = r.value();
    SIM_CHECK_EQ(j["a"].as_int(), 1LL);
    SIM_CHECK(j["b"][0].as_bool());
    SIM_CHECK(j["b"][1].is_null());
    SIM_CHECK_EQ(j["b"][2].as_string(), std::string("x\n\xC3\xA9"));
    SIM_CHECK_EQ(j["c"]["d"].as_number(), -2.5);
    const std::string dumped = j.dump();
    auto again = Json::parse(dumped);
    SIM_CHECK(again.ok());
    SIM_CHECK_EQ(again.value().dump(), dumped);
}

SIM_TEST(json_rejects_invalid) {
    SIM_CHECK(!Json::parse("{").ok());
    SIM_CHECK(!Json::parse("{\"a\":1,}").ok());
    SIM_CHECK(!Json::parse("{\"a\":1}{\"b\":2}").ok());
    SIM_CHECK(!Json::parse("{\"a\":1,\"a\":2}").ok());
    SIM_CHECK(!Json::parse("[01]").ok());
    SIM_CHECK(!Json::parse("\"unterminated").ok());
    auto bad = Json::parse("{\"a\": tru}");
    SIM_CHECK(!bad.ok());
    SIM_CHECK(bad.error().code == sim::foundation::ErrorCode::ParseError);
}

SIM_TEST(versions_and_ranges) {
    auto v = parse_version("1.2.3");
    SIM_CHECK(v.ok());
    SIM_CHECK_EQ(v.value().major, 1);
    SIM_CHECK(parse_version("1.2").error().code == sim::foundation::ErrorCode::ValidationFailed);
    SIM_CHECK(parse_version("1.2.3.4").error().code == sim::foundation::ErrorCode::ValidationFailed);
    auto range = parse_range(">=1.0.0 <2.0.0");
    SIM_CHECK(range.ok());
    SIM_CHECK(satisfies(SemVersion{1, 0, 0}, range.value()));
    SIM_CHECK(satisfies(SemVersion{1, 9, 9}, range.value()));
    SIM_CHECK(!satisfies(SemVersion{2, 0, 0}, range.value()));
    SIM_CHECK(!satisfies(SemVersion{0, 9, 0}, range.value()));
    auto caret = parse_range("^1.2.0");
    SIM_CHECK(caret.ok() && satisfies(SemVersion{1, 5, 0}, caret.value()) && !satisfies(SemVersion{2, 0, 0}, caret.value()));
}

SIM_TEST(manifest_validation) {
    auto r = Json::parse(R"({
      "id": "campanian_guard", "version": "1.0.0", "mod_api": 1, "kind": "addon",
      "requires": [{"id":"base","version":">=1.0.0 <2.0.0"}],
      "files": ["units/guard.json", "locales/en.json"]
    })");
    SIM_CHECK(r.ok());
    auto m = parse_manifest(r.value());
    SIM_CHECK(m.ok());
    SIM_CHECK_EQ(m.value().id, std::string("campanian_guard"));
    SIM_CHECK_EQ(m.value().files.size(), 2U);

    // Unsafe path is rejected.
    auto bad_path = Json::parse(R"({"id":"x","version":"1.0.0","mod_api":1,"kind":"addon","files":["../evil.json"]})");
    SIM_CHECK(!parse_manifest(bad_path.value()).ok());
    // Wrong mod_api.
    auto bad_api = Json::parse(R"({"id":"x","version":"1.0.0","mod_api":2,"kind":"addon","files":[]})");
    SIM_CHECK(!parse_manifest(bad_api.value()).ok());
    // Duplicate file differing by case.
    auto dup = Json::parse(R"({"id":"x","version":"1.0.0","mod_api":1,"kind":"addon","files":["A.json","a.json"]})");
    SIM_CHECK(!parse_manifest(dup.value()).ok());
    // Uppercase package id.
    auto bad_id = Json::parse(R"({"id":"X","version":"1.0.0","mod_api":1,"kind":"addon","files":[]})");
    SIM_CHECK(!parse_manifest(bad_id.value()).ok());
}

namespace {
Manifest mk(std::string id, std::string ver, std::vector<ManifestDependency> req = {},
            std::vector<std::string> after = {}, std::vector<std::string> conflicts = {}) {
    Manifest m;
    m.id = id;
    auto v = parse_version(ver);
    m.version = v.value();
    m.requires = std::move(req);
    m.after = std::move(after);
    m.conflicts = std::move(conflicts);
    return m;
}
}  // namespace

SIM_TEST(resolve_packages_order_and_errors) {
    const Manifest base = mk("base", "1.0.0");
    const Manifest guard = mk("campanian_guard", "1.0.0", {{"base", ">=1.0.0 <2.0.0"}}, {"italy"});
    const Manifest italy = mk("italy", "1.0.0", {{"base", ">=1.0.0"}});
    const std::vector<Manifest> available{base, guard, italy};

    auto r = resolve_packages(available, {"campanian_guard@1.0.0", "base@1.0.0", "italy@1.0.0"});
    SIM_CHECK(r.ok());
    SIM_CHECK_EQ(r.value().ordered.size(), 3U);
    SIM_CHECK_EQ(r.value().ordered[0].id, std::string("base"));
    SIM_CHECK_EQ(r.value().ordered[1].id, std::string("italy"));
    SIM_CHECK_EQ(r.value().ordered[2].id, std::string("campanian_guard"));

    // Missing dependency.
    SIM_CHECK(!resolve_packages(available, {"campanian_guard@1.0.0"}).ok());
    // Version mismatch.
    const Manifest old_base = mk("base", "2.0.0");
    SIM_CHECK(!resolve_packages({old_base, guard, italy}, {"campanian_guard@1.0.0", "base@2.0.0", "italy@1.0.0"}).ok());
    // Unknown package.
    SIM_CHECK(!resolve_packages(available, {"nope@1.0.0"}).ok());
    // Conflict.
    const Manifest c1 = mk("a", "1.0.0", {}, {}, {"b"});
    const Manifest c2 = mk("b", "1.0.0");
    auto conflict = resolve_packages({c1, c2}, {"a@1.0.0", "b@1.0.0"});
    SIM_CHECK(!conflict.ok());
    SIM_CHECK_EQ(conflict.error().key, std::string("conflict"));
    // Cycle: cycle_a after cycle_b, cycle_b after cycle_a.
    const Manifest ca = mk("cycle_a", "1.0.0", {}, {"cycle_b"});
    const Manifest cb = mk("cycle_b", "1.0.0", {}, {"cycle_a"});
    auto cyc = resolve_packages({ca, cb}, {"cycle_a@1.0.0", "cycle_b@1.0.0"});
    SIM_CHECK(!cyc.ok());
    SIM_CHECK_EQ(cyc.error().key, std::string("dependency_cycle"));
}

namespace {
struct LoadedPkg {
    Manifest manifest;
    std::vector<PackageFile> files;
};

bool read_text_file(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

bool load_pkg_dir(const std::string& dir, LoadedPkg& out) {
    std::string text;
    if (!read_text_file(dir + "/manifest.json", text)) return false;
    auto doc = Json::parse(text);
    if (!doc.ok()) return false;
    auto m = parse_manifest(doc.value());
    if (!m.ok()) return false;
    out.manifest = m.value();
    for (const std::string& f : out.manifest.files) {
        std::string body;
        if (!read_text_file(dir + "/" + f, body)) return false;
        auto fd = Json::parse(body);
        if (!fd.ok()) return false;
        out.files.push_back(PackageFile{out.manifest.id, f, fd.value()});
    }
    return true;
}

Manifest make_manifest(const std::string& json) {
    auto d = Json::parse(json);
    return parse_manifest(d.value()).value();
}

PackageFile make_pf(const std::string& pkg, const std::string& path, const std::string& json) {
    auto d = Json::parse(json);
    return PackageFile{pkg, path, d.value()};
}

// Resolves packages in the given order and runs content resolution.
sim::foundation::Result<ResolvedContent> resolve_pkgs(const std::vector<LoadedPkg>& pkgs,
                                                    const std::vector<ConflictResolution>& resolutions = {}) {
    std::vector<Manifest> available;
    std::vector<std::string> enabled;
    std::map<std::string, std::vector<PackageFile>> files;
    for (const LoadedPkg& p : pkgs) {
        available.push_back(p.manifest);
        enabled.push_back(p.manifest.key());
        files[p.manifest.key()] = p.files;
    }
    auto profile = resolve_packages(available, enabled);
    if (!profile.ok()) return profile.error();
    return resolve_content(profile.value().ordered, files, resolutions);
}
}  // namespace

SIM_TEST(mod_example_resolves_guard_and_roster_patch) {
    const std::string root = std::string(SIM_TESTS_DIR) + "/fixtures/packages/";
    LoadedPkg base_pkg, italy_pkg, guard_pkg;
    SIM_CHECK(load_pkg_dir(root + "base", base_pkg));
    SIM_CHECK(load_pkg_dir(root + "italy", italy_pkg));
    SIM_CHECK(load_pkg_dir(root + "campanian_guard", guard_pkg));

    const std::vector<LoadedPkg> pkgs = {base_pkg, italy_pkg, guard_pkg};
    auto resolved_res = resolve_pkgs(pkgs);
    SIM_CHECK(resolved_res.ok());
    const ResolvedContent& rc = resolved_res.value();

    // Guard inherits base:spearmen (nested stats merge) and overrides three fields.
    const ResolvedDefinition* guard = rc.find("unit", "campanian_guard:guard");
    SIM_CHECK(guard != nullptr);
    SIM_CHECK_EQ(guard->data["name_key"].as_string(), std::string("campanian_guard.guard"));
    SIM_CHECK_EQ(guard->data["visual"].as_string(), std::string("base:spearmen"));
    SIM_CHECK_EQ(guard->data["stats"]["morale"].as_int(), 68LL);
    SIM_CHECK_EQ(guard->data["stats"]["cost_gold"].as_int(), 42LL);
    SIM_CHECK_EQ(guard->data["stats"]["upkeep_gold"].as_int(), 3LL);
    SIM_CHECK_EQ(guard->data["stats"]["attack"].as_int(), 8LL);   // inherited
    SIM_CHECK_EQ(guard->data["stats"]["defense"].as_int(), 10LL); // inherited
    SIM_CHECK_EQ(guard->data["stats"]["men"].as_int(), 100LL);    // inherited
    SIM_CHECK_EQ(guard->data["ai"]["role"].as_string(), std::string("line_infantry"));
    SIM_CHECK_EQ(guard->data["ai"]["recruit_weight_bp"].as_int(), 11000LL);
    SIM_CHECK(guard->data.contains("extends") == false);  // resolved child keeps no extends
    // The parent is untouched by the child's overrides.
    const ResolvedDefinition* parent = rc.find("unit", "base:spearmen");
    SIM_CHECK(parent != nullptr);
    SIM_CHECK_EQ(parent->data["stats"]["morale"].as_int(), 60LL);
    SIM_CHECK_EQ(parent->data["stats"]["cost_gold"].as_int(), 32LL);

    // The roster patch added the guard exactly once.
    const ResolvedDefinition* roster = rc.find("roster", "base:roman_roster");
    SIM_CHECK(roster != nullptr);
    SIM_CHECK_EQ(roster->data["unit_ids"].size(), 2U);
    SIM_CHECK_EQ(roster->data["unit_ids"][0].as_string(), std::string("base:spearmen"));
    SIM_CHECK_EQ(roster->data["unit_ids"][1].as_string(), std::string("campanian_guard:guard"));

    // Event definition from the example is present and structurally readable.
    const ResolvedDefinition* ev = rc.find("event", "campanian_guard:veterans");
    SIM_CHECK(ev != nullptr);
    SIM_CHECK_EQ(ev->data["trigger"].as_string(), std::string("season_start"));
    SIM_CHECK_EQ(ev->data["cooldown"].as_int(), 8LL);
    SIM_CHECK_EQ(ev->data["choices"].size(), 2U);
    SIM_CHECK_EQ(ev->data["choices"][0]["requires"]["op"].as_string(), std::string("gold_at_least"));
    SIM_CHECK_EQ(ev->data["choices"][0]["requires"]["amount"].as_int(), 15LL);
    SIM_CHECK_EQ(ev->data["choices"][0]["effects"].size(), 2U);
    SIM_CHECK_EQ(ev->data["choices"][0]["effects"][0]["op"].as_string(), std::string("spend_gold"));
    SIM_CHECK_EQ(ev->data["choices"][0]["effects"][1]["op"].as_string(), std::string("add_capital_loyalty"));
    SIM_CHECK_EQ(ev->data["choices"][0]["effects"][1]["amount"].as_int(), 5LL);

    // Audit trail records the patch author.
    SIM_CHECK_EQ(rc.patch_audit().size(), 1U);
    SIM_CHECK_EQ(rc.patch_audit()[0].op, std::string("add_unique"));
    SIM_CHECK_EQ(rc.patch_audit()[0].author, std::string("campanian_guard@1.0.0"));

    // Repeating the same add_unique patch is idempotent: the guard is still inserted once.
    LoadedPkg guard_twice = guard_pkg;
    guard_twice.files.push_back(guard_pkg.files[1]);  // same patch document again
    auto again = resolve_pkgs({base_pkg, italy_pkg, guard_twice});
    SIM_CHECK(again.ok());
    const ResolvedDefinition* roster2 = again.value().find("roster", "base:roman_roster");
    SIM_CHECK_EQ(roster2->data["unit_ids"].size(), 2U);
    SIM_CHECK_EQ(again.value().patch_audit().size(), 2U);
}

SIM_TEST(mod_resolution_conflicts_cycles_and_references) {
    LoadedPkg base;
    base.manifest = make_manifest(R"({"id":"base","version":"1.0.0","mod_api":1,"kind":"base","files":["u.json","r.json","c.json"]})");
    base.files = {
        make_pf("base", "u.json", R"({"type":"unit","id":"base:spear","stats":{"attack":8}})"),
        make_pf("base", "r.json", R"({"type":"roster","id":"base:roster","unit_ids":["base:spear"]})"),
        make_pf("base", "c.json", R"({"type":"config","id":"base:config","value":10})"),
    };
    LoadedPkg addon_a;
    addon_a.manifest = make_manifest(R"({"id":"a","version":"1.0.0","mod_api":1,"kind":"addon","requires":[{"id":"base","version":">=1.0.0"}],"files":["x.json"]})");
    addon_a.files = {make_pf("a", "x.json", R"({"type":"unit","id":"a:x","stats":{"attack":1}})")};
    LoadedPkg addon_b;
    addon_b.manifest = make_manifest(R"({"id":"b","version":"1.0.0","mod_api":1,"kind":"addon","requires":[{"id":"base","version":">=1.0.0"}],"files":["y.json"]})");
    addon_b.files = {make_pf("b", "y.json", R"({"type":"unit","id":"b:y","stats":{"attack":2}})")};

    auto expect_error = [&](const std::vector<LoadedPkg>& pkgs, const char* key) {
        auto r = resolve_pkgs(pkgs);
        if (r.ok()) return false;
        return r.error().key == key;
    };

    // Baseline resolves.
    SIM_CHECK(resolve_pkgs({base, addon_a, addon_b}).ok());

    // extends cycle: a:x -> a:y -> a:x
    LoadedPkg cyc = addon_a;
    cyc.files = {make_pf("a", "x.json", R"({"type":"unit","id":"a:x","extends":"a:y"})"),
                 make_pf("a", "y.json", R"({"type":"unit","id":"a:y","extends":"a:x"})")};
    SIM_CHECK(expect_error({base, cyc}, "extends_cycle"));
    // Missing parent.
    LoadedPkg miss = addon_a;
    miss.files = {make_pf("a", "x.json", R"({"type":"unit","id":"a:x","extends":"base:nope"})")};
    SIM_CHECK(expect_error({base, miss}, "extends_missing"));
    // Foreign namespace.
    LoadedPkg foreign = base;
    foreign.files = {make_pf("base", "u.json", R"({"type":"unit","id":"other:x"})")};
    SIM_CHECK(expect_error({foreign}, "foreign_namespace"));
    // Duplicate definition.
    LoadedPkg dup = base;
    dup.files = {make_pf("base", "u.json", R"({"type":"unit","id":"base:spear"})"),
                 make_pf("base", "u2.json", R"({"type":"unit","id":"base:spear"})")};
    SIM_CHECK(expect_error({dup}, "duplicate_definition"));

    // Two packages set different values on the same scalar path -> conflict.
    LoadedPkg set1 = addon_a;
    set1.files = {make_pf("a", "x.json", R"({"target":"base:config","op":"set","path":"/value","value":1})")};
    LoadedPkg set2 = addon_b;
    set2.files = {make_pf("b", "y.json", R"({"target":"base:config","op":"set","path":"/value","value":2})")};
    SIM_CHECK(expect_error({base, set1, set2}, "patch_conflict"));
    // Identical value from both packages is allowed.
    LoadedPkg set2_same = addon_b;
    set2_same.files = {make_pf("b", "y.json", R"({"target":"base:config","op":"set","path":"/value","value":1})")};
    auto same = resolve_pkgs({base, set1, set2_same});
    SIM_CHECK(same.ok());
    SIM_CHECK_EQ(same.value().find("config", "base:config")->data["value"].as_int(), 1LL);
    // Patches cannot change id or type.
    LoadedPkg bad_field = addon_a;
    bad_field.files = {make_pf("a", "x.json", R"({"target":"base:config","op":"set","path":"/id","value":"base:hacked"})")};
    SIM_CHECK(expect_error({base, bad_field}, "forbidden_patch_field"));

    // Removing an element added by another package is a conflict.
    LoadedPkg adder = addon_a;
    adder.files = {make_pf("a", "x.json", R"({"type":"unit","id":"a:x","stats":{"attack":1}})"),
                   make_pf("a", "p.json", R"({"target":"base:roster","op":"add_unique","path":"/unit_ids","value":"a:x"})")};
    LoadedPkg remover = addon_b;
    remover.files = {make_pf("b", "p.json", R"({"target":"base:roster","op":"remove_value","path":"/unit_ids","value":"a:x"})")};
    SIM_CHECK(expect_error({base, adder, remover}, "patch_conflict"));
    // Removing a base value is allowed.
    LoadedPkg remover_base = addon_b;
    remover_base.files = {make_pf("b", "p.json", R"({"target":"base:roster","op":"remove_value","path":"/unit_ids","value":"base:spear"})")};
    auto removed = resolve_pkgs({base, remover_base});
    SIM_CHECK(removed.ok());
    SIM_CHECK_EQ(removed.value().find("roster", "base:roster")->data["unit_ids"].size(), 0U);
    // Removing a missing value is an error.
    LoadedPkg remover_missing = addon_b;
    remover_missing.files = {make_pf("b", "p.json", R"({"target":"base:roster","op":"remove_value","path":"/unit_ids","value":"base:nope"})")};
    SIM_CHECK(expect_error({base, remover_missing}, "remove_missing_value"));

    // Dangling roster reference is rejected after patches.
    LoadedPkg dangling = base;
    dangling.files = {make_pf("base", "u.json", R"({"type":"unit","id":"base:spear"})"),
                      make_pf("base", "r.json", R"({"type":"roster","id":"base:roster","unit_ids":["base:missing"]})")};
    SIM_CHECK(expect_error({dangling}, "dangling_reference"));

    // Unknown patch target.
    LoadedPkg bad_target = addon_a;
    bad_target.files = {make_pf("a", "x.json", R"({"target":"base:nope","op":"set","path":"/value","value":1})")};
    SIM_CHECK(expect_error({base, bad_target}, "patch_target_missing"));
}

SIM_TEST(json_integers_and_many_keys) {
    // Out-of-range integers are an error, not a silently rounded double.
    SIM_CHECK(!Json::parse("[18446744073709551615]").ok());
    SIM_CHECK(Json::parse("[9223372036854775807]").ok());
    SIM_CHECK(Json::parse("[1.5e300]").ok());
    // Many keys parse quickly; a late duplicate is still found.
    std::string big = "{";
    for (int i = 0; i < 20000; ++i) big += (i ? ",\"k" : "\"k") + std::to_string(i) + "\":0";
    SIM_CHECK(Json::parse(big + "}").ok());
    SIM_CHECK(!Json::parse(big + ",\"k7\":1}").ok());
}

SIM_TEST(mod_resolution_edge_cases) {
    LoadedPkg base;
    base.manifest = make_manifest(R"({"id":"base","version":"1.0.0","mod_api":1,"kind":"base","files":["u.json","r.json","c.json"]})");
    base.files = {
        make_pf("base", "u.json", R"({"type":"unit","id":"base:spear","stats":{"attack":8}})"),
        make_pf("base", "r.json", R"({"type":"roster","id":"base:roster","unit_ids":["base:spear"],"tags":[{"a":1,"b":2}]})"),
        make_pf("base", "c.json", R"({"type":"config","id":"base:config","value":10,"limits":{"min":1,"max":5},"a/b":1})"),
    };
    auto addon = [&](const char* id, std::vector<PackageFile> files) {
        LoadedPkg p;
        p.manifest = make_manifest(std::string(R"({"id":")") + id +
                                   R"(","version":"1.0.0","mod_api":1,"kind":"addon","requires":[{"id":"base","version":">=1.0.0"}],"files":["x.json"]})");
        p.files = std::move(files);
        return p;
    };
    auto error_key = [&](const std::vector<LoadedPkg>& pkgs) {
        auto r = resolve_pkgs(pkgs);
        return r.ok() ? std::string("ok") : r.error().key;
    };

    // Equal objects with a different key order are one value: no conflict, no duplicate.
    auto set_a = addon("a", {make_pf("a", "x.json", R"({"target":"base:config","op":"set","path":"/limits","value":{"min":2,"max":6}})")});
    auto set_b = addon("b", {make_pf("b", "x.json", R"({"target":"base:config","op":"set","path":"/limits","value":{"max":6,"min":2}})")});
    SIM_CHECK_EQ(error_key({base, set_a, set_b}), std::string("ok"));
    auto add_reordered = addon("a", {make_pf("a", "x.json", R"({"target":"base:roster","op":"add_unique","path":"/tags","value":{"b":2,"a":1}})")});
    auto r = resolve_pkgs({base, add_reordered});
    SIM_CHECK(r.ok() && r.value().find("roster", "base:roster")->data["tags"].size() == 1U);

    // Re-adding a value the base already has authors nothing: another package may remove it.
    auto readd = addon("a", {make_pf("a", "x.json", R"({"target":"base:roster","op":"add_unique","path":"/unit_ids","value":"base:spear"})")});
    auto remove = addon("b", {make_pf("b", "x.json", R"({"target":"base:roster","op":"remove_value","path":"/unit_ids","value":"base:spear"})")});
    SIM_CHECK_EQ(error_key({base, readd, remove}), std::string("ok"));

    // Setting a whole object and one of its fields from two packages overlaps.
    auto set_field = addon("b", {make_pf("b", "x.json", R"({"target":"base:config","op":"set","path":"/limits/max","value":9})")});
    SIM_CHECK_EQ(error_key({base, set_a, set_field}), std::string("patch_conflict"));
    // ...but not for one author.
    auto both = addon("a", {make_pf("a", "x.json", R"({"target":"base:config","op":"set","path":"/limits","value":{"min":2,"max":6}})"),
                            make_pf("a", "y.json", R"({"target":"base:config","op":"set","path":"/limits/max","value":9})")});
    SIM_CHECK_EQ(error_key({base, both}), std::string("ok"));

    // RFC 6901 escape: "/a~1b" names the field "a/b".
    auto escaped = addon("a", {make_pf("a", "x.json", R"({"target":"base:config","op":"set","path":"/a~1b","value":7})")});
    r = resolve_pkgs({base, escaped});
    SIM_CHECK(r.ok() && r.value().find("config", "base:config")->data["a/b"].as_int() == 7);
    auto bad_escape = addon("a", {make_pf("a", "x.json", R"({"target":"base:config","op":"set","path":"/a~2b","value":7})")});
    SIM_CHECK_EQ(error_key({base, bad_escape}), std::string("invalid_patch_path"));

    // One id is one definition, whatever the type (patches name targets by id).
    auto same_id = addon("a", {make_pf("a", "x.json", R"({"type":"unit","id":"a:x"})"),
                               make_pf("a", "y.json", R"({"type":"roster","id":"a:x","unit_ids":[]})")});
    SIM_CHECK_EQ(error_key({base, same_id}), std::string("duplicate_definition"));

    // Malformed documents are errors, not silently skipped.
    auto bad_patch = addon("a", {make_pf("a", "x.json", R"({"target":"base:config","op":"set"})")});
    SIM_CHECK_EQ(error_key({base, bad_patch}), std::string("invalid_patch"));
    auto bad_extends = addon("a", {make_pf("a", "x.json", R"({"type":"unit","id":"a:x","extends":5})")});
    SIM_CHECK_EQ(error_key({base, bad_extends}), std::string("invalid_definition"));
    auto bad_def = addon("a", {make_pf("a", "x.json", R"({"type":"unit","id":7})")});
    SIM_CHECK_EQ(error_key({base, bad_def}), std::string("invalid_definition"));
}

SIM_TEST(profile_resolves_a_conflict_explicitly) {
    LoadedPkg base;
    base.manifest = make_manifest(R"({"id":"base","version":"1.0.0","mod_api":1,"kind":"base","files":["c.json","r.json","u.json"]})");
    base.files = {make_pf("base", "c.json", R"({"type":"config","id":"base:config","value":10})"),
                  make_pf("base", "u.json", R"({"type":"unit","id":"base:spear"})"),
                  make_pf("base", "r.json", R"({"type":"roster","id":"base:roster","unit_ids":["base:spear"]})")};
    auto addon = [](const char* id, const char* patch) {
        LoadedPkg p;
        p.manifest = make_manifest(std::string(R"({"id":")") + id +
                                   R"(","version":"1.0.0","mod_api":1,"kind":"addon","requires":[{"id":"base","version":">=1.0.0"}],"files":["x.json"]})");
        p.files = {make_pf(id, "x.json", patch)};
        return p;
    };
    auto a = addon("a", R"({"target":"base:config","op":"set","path":"/value","value":1})");
    auto b = addon("b", R"({"target":"base:config","op":"set","path":"/value","value":2})");
    // Load order alone does not settle it.
    auto plain = resolve_pkgs({base, a, b});
    SIM_CHECK(!plain.ok() && plain.error().key == "patch_conflict");
    // The profile names the author, whatever the order.
    auto pick_a = resolve_pkgs({base, a, b}, {ConflictResolution{"base:config", "/value", "a"}});
    SIM_CHECK(pick_a.ok());
    SIM_CHECK_EQ(pick_a.value().find("config", "base:config")->data["value"].as_int(), 1LL);
    bool overridden_b = false;
    for (const PatchAudit& au : pick_a.value().patch_audit()) overridden_b = overridden_b || (au.author == "b@1.0.0" && au.overridden);
    SIM_CHECK(overridden_b);
    auto pick_b = resolve_pkgs({base, a, b}, {ConflictResolution{"base:config", "/value", "b"}});
    SIM_CHECK(pick_b.ok() && pick_b.value().find("config", "base:config")->data["value"].as_int() == 2);
    // The choice is part of the game data: it changes the fingerprint.
    SIM_CHECK(sim_fingerprint(pick_a.value()) != sim_fingerprint(pick_b.value()));
    // A resolution must name a package that patches that pair, once.
    auto stray = resolve_pkgs({base, a, b}, {ConflictResolution{"base:config", "/value", "base"}});
    SIM_CHECK(!stray.ok() && stray.error().key == "resolution_without_patch");
    auto twice = resolve_pkgs({base, a, b}, {ConflictResolution{"base:config", "/value", "a"},
                                             ConflictResolution{"base:config", "/value", "b"}});
    SIM_CHECK(!twice.ok() && twice.error().key == "duplicate_resolution");
    // b removes the unit a added: a conflict until the profile names the author of the list.
    auto add = addon("a", R"({"target":"base:roster","op":"add_unique","path":"/unit_ids","value":"a:x"})");
    add.files.push_back(make_pf("a", "u.json", R"({"type":"unit","id":"a:x"})"));
    auto rem = addon("b", R"({"target":"base:roster","op":"remove_value","path":"/unit_ids","value":"a:x"})");
    auto fight = resolve_pkgs({base, add, rem});
    SIM_CHECK(!fight.ok() && fight.error().key == "patch_conflict");
    auto keep = resolve_pkgs({base, add, rem}, {ConflictResolution{"base:roster", "/unit_ids", "a"}});
    SIM_CHECK(keep.ok() && keep.value().find("roster", "base:roster")->data["unit_ids"].size() == 2U);
    // Choosing b skips a's insertion, so b's removal has nothing to remove: reported, not hidden.
    auto drop = resolve_pkgs({base, add, rem}, {ConflictResolution{"base:roster", "/unit_ids", "b"}});
    SIM_CHECK(!drop.ok() && drop.error().key == "remove_missing_value");
}

SIM_TEST(sim_fingerprint_tracks_game_data_only) {
    auto make_base = [](const char* spear_json, const char* order) {
        LoadedPkg base;
        base.manifest = make_manifest(std::string(R"({"id":"base","version":"1.0.0","mod_api":1,"kind":"base","files":[)") + order + "]}");
        base.files = {make_pf("base", "u.json", spear_json),
                      make_pf("base", "r.json", R"({"type":"roster","id":"base:roster","unit_ids":["base:spear"]})"),
                      make_pf("base", "l.json", R"({"base.spear":"Spearmen"})")};
        return base;
    };
    const char* spear = R"({"type":"unit","id":"base:spear","name_key":"base.spear","visual":"v1","stats":{"attack":8,"defense":10}})";
    auto fp = [](const std::vector<LoadedPkg>& pkgs) {
        auto r = resolve_pkgs(pkgs);
        return r.ok() ? sim_fingerprint(r.value()) : std::string("error:") + r.error().key;
    };
    const std::string ref = fp({make_base(spear, R"("u.json","r.json","l.json")")});
    SIM_CHECK_EQ(ref.size(), 64U);
    // Same game data: other file order, key order, visual template, translation key or text.
    SIM_CHECK_EQ(fp({make_base(spear, R"("r.json","l.json","u.json")")}), ref);
    SIM_CHECK_EQ(fp({make_base(R"({"stats":{"defense":10,"attack":8},"id":"base:spear","type":"unit","name_key":"x.y","visual":"v2"})",
                               R"("u.json","r.json","l.json")")}), ref);
    LoadedPkg base_text = make_base(spear, R"("u.json","r.json","l.json")");
    base_text.files[2] = make_pf("base", "l.json", R"({"base.spear":"Копейщики"})");
    SIM_CHECK_EQ(fp({base_text}), ref);
    // A translation-only package and another version number do not count either.
    LoadedPkg lang;
    lang.manifest = make_manifest(R"({"id":"lang_de","version":"1.0.0","mod_api":1,"kind":"addon","requires":[{"id":"base","version":">=1.0.0"}],"files":["de.json"]})");
    lang.files = {make_pf("lang_de", "de.json", R"({"base.spear":"Speerträger"})")};
    SIM_CHECK_EQ(fp({make_base(spear, R"("u.json","r.json","l.json")"), lang}), ref);
    LoadedPkg v2 = make_base(spear, R"("u.json","r.json","l.json")");
    v2.manifest = make_manifest(R"({"id":"base","version":"1.0.1","mod_api":1,"kind":"base","files":["u.json","r.json","l.json"]})");
    SIM_CHECK_EQ(fp({v2}), ref);
    // A changed statistic or an added unit does.
    SIM_CHECK(fp({make_base(R"({"type":"unit","id":"base:spear","stats":{"attack":9,"defense":10}})", R"("u.json","r.json","l.json")")}) != ref);
    LoadedPkg extra;
    extra.manifest = make_manifest(R"({"id":"x","version":"1.0.0","mod_api":1,"kind":"addon","requires":[{"id":"base","version":">=1.0.0"}],"files":["x.json"]})");
    extra.files = {make_pf("x", "x.json", R"({"type":"unit","id":"x:new","extends":"base:spear"})")};
    SIM_CHECK(fp({make_base(spear, R"("u.json","r.json","l.json")"), extra}) != ref);
}

SIM_TEST_MAIN("sim_content")
