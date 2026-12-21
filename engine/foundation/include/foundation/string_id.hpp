#pragma once
// Stable identifier validation: "namespace:local_id" with both components
// matching [a-z][a-z0-9_]* (architecture §9).

#include <string>
#include <string_view>

namespace sim::foundation {

inline bool is_valid_local_component(std::string_view s) {
    if (s.empty()) return false;
    if (s[0] < 'a' || s[0] > 'z') return false;
    for (char c : s) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        if (!ok) return false;
    }
    return true;
}

inline bool is_valid_qualified_key(std::string_view s) {
    const std::size_t pos = s.find(':');
    if (pos == std::string_view::npos) return false;
    if (s.find(':', pos + 1) != std::string_view::npos) return false;
    return is_valid_local_component(s.substr(0, pos)) && is_valid_local_component(s.substr(pos + 1));
}

inline bool split_qualified_key(std::string_view s, std::string_view& ns, std::string_view& local) {
    const std::size_t pos = s.find(':');
    if (pos == std::string_view::npos || s.find(':', pos + 1) != std::string_view::npos) return false;
    ns = s.substr(0, pos);
    local = s.substr(pos + 1);
    return is_valid_local_component(ns) && is_valid_local_component(local);
}

}  // namespace sim::foundation
