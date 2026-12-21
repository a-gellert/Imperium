#pragma once
// Semantic versions and simple range expressions used by package manifests.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "foundation/result.hpp"

namespace sim::content {

struct SemVersion {
    std::int32_t major = 0;
    std::int32_t minor = 0;
    std::int32_t patch = 0;

    std::string to_string() const;
    friend bool operator==(const SemVersion& a, const SemVersion& b) {
        return a.major == b.major && a.minor == b.minor && a.patch == b.patch;
    }
    friend bool operator!=(const SemVersion& a, const SemVersion& b) { return !(a == b); }
    friend bool operator<(const SemVersion& a, const SemVersion& b);
    friend bool operator<=(const SemVersion& a, const SemVersion& b) { return !(b < a); }
};

foundation::Result<SemVersion> parse_version(std::string_view text);

struct VersionComparator {
    enum class Op { Eq, Lt, Le, Gt, Ge };
    Op op = Op::Eq;
    SemVersion version;
};

// Parses e.g. ">=1.0.0 <2.0.0" or "=1.2.3". An empty string matches everything.
foundation::Result<std::vector<VersionComparator>> parse_range(std::string_view text);
bool satisfies(const SemVersion& v, const std::vector<VersionComparator>& range);

}  // namespace sim::content
