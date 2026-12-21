#pragma once
// Unified diagnostic record for tools (architecture §12) and package validation.

#include <string>

namespace sim::foundation {

struct Diagnostic {
    std::string code;
    std::string package;
    std::string file;
    std::string json_pointer;
    std::string entity;
    std::string expected;
    std::string actual;
    std::string severity = "error";  // error | warning

    std::string to_string() const {
        std::string s = severity + ": " + code;
        if (!package.empty()) s += " [" + package + "]";
        if (!file.empty()) s += " " + file;
        if (!json_pointer.empty()) s += "#" + json_pointer;
        if (!entity.empty()) s += " (" + entity + ")";
        if (!expected.empty()) s += " expected=" + expected;
        if (!actual.empty()) s += " actual=" + actual;
        return s;
    }
};

}  // namespace sim::foundation
