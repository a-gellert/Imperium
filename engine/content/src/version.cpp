#include "content/version.hpp"

#include <cctype>

namespace sim::content {

bool operator<(const SemVersion& a, const SemVersion& b) {
    if (a.major != b.major) return a.major < b.major;
    if (a.minor != b.minor) return a.minor < b.minor;
    return a.patch < b.patch;
}

std::string SemVersion::to_string() const {
    return std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(patch);
}

namespace {
bool parse_uint(std::string_view t, std::int32_t& out) {
    if (t.empty() || t.size() > 9) return false;
    std::int64_t v = 0;
    for (char c : t) {
        if (c < '0' || c > '9') return false;
        v = v * 10 + (c - '0');
    }
    if (v > 0x7FFFFFFF) return false;
    out = static_cast<std::int32_t>(v);
    return true;
}
}  // namespace

foundation::Result<SemVersion> parse_version(std::string_view text) {
    const std::size_t p1 = text.find('.');
    const std::size_t p2 = p1 == std::string_view::npos ? std::string_view::npos : text.find('.', p1 + 1);
    if (p1 == std::string_view::npos || p2 == std::string_view::npos || text.find('.', p2 + 1) != std::string_view::npos) {
        return foundation::make_error(foundation::ErrorCode::ValidationFailed, "version", "invalid_version",
                                      std::string(text));
    }
    SemVersion v;
    if (!parse_uint(text.substr(0, p1), v.major) || !parse_uint(text.substr(p1 + 1, p2 - p1 - 1), v.minor) ||
        !parse_uint(text.substr(p2 + 1), v.patch)) {
        return foundation::make_error(foundation::ErrorCode::ValidationFailed, "version", "invalid_version",
                                      std::string(text));
    }
    return v;
}

foundation::Result<std::vector<VersionComparator>> parse_range(std::string_view text) {
    std::vector<VersionComparator> out;
    std::size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i]))) ++i;
        if (i >= text.size()) break;
        VersionComparator cmp;
        if (text[i] == '>') {
            if (i + 1 < text.size() && text[i + 1] == '=') {
                cmp.op = VersionComparator::Op::Ge;
                i += 2;
            } else {
                cmp.op = VersionComparator::Op::Gt;
                i += 1;
            }
        } else if (text[i] == '<') {
            if (i + 1 < text.size() && text[i + 1] == '=') {
                cmp.op = VersionComparator::Op::Le;
                i += 2;
            } else {
                cmp.op = VersionComparator::Op::Lt;
                i += 1;
            }
        } else if (text[i] == '=') {
            cmp.op = VersionComparator::Op::Eq;
            i += 1;
        } else if (text[i] == '^') {
            // Caret range: >=v <next major.
            ++i;
            std::size_t j = i;
            while (j < text.size() && !std::isspace(static_cast<unsigned char>(text[j]))) ++j;
            auto v = parse_version(text.substr(i, j - i));
            if (!v.ok()) return v.error();
            out.push_back(VersionComparator{VersionComparator::Op::Ge, v.value()});
            out.push_back(VersionComparator{VersionComparator::Op::Lt, SemVersion{v.value().major + 1, 0, 0}});
            i = j;
            continue;
        } else {
            cmp.op = VersionComparator::Op::Eq;
        }
        std::size_t j = i;
        while (j < text.size() && !std::isspace(static_cast<unsigned char>(text[j]))) ++j;
        auto v = parse_version(text.substr(i, j - i));
        if (!v.ok()) return v.error();
        cmp.version = v.value();
        out.push_back(cmp);
        i = j;
    }
    return out;
}

bool satisfies(const SemVersion& v, const std::vector<VersionComparator>& range) {
    for (const auto& c : range) {
        switch (c.op) {
            case VersionComparator::Op::Eq: if (!(v == c.version)) return false; break;
            case VersionComparator::Op::Lt: if (!(v < c.version)) return false; break;
            case VersionComparator::Op::Le: if (!(v <= c.version)) return false; break;
            case VersionComparator::Op::Gt: if (!(c.version < v)) return false; break;
            case VersionComparator::Op::Ge: if (!(c.version <= v)) return false; break;
        }
    }
    return true;
}

}  // namespace sim::content
