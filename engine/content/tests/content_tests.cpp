#include "content/json.hpp"
#include "content/manifest.hpp"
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

SIM_TEST_MAIN("sim_content")
