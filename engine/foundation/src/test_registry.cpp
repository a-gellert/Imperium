#include "foundation/test.hpp"

namespace sim::test {

namespace {
std::vector<Case>& cases() {
    static std::vector<Case> list;
    return list;
}
int g_checks = 0;
int g_failures = 0;
}  // namespace

void register_case(const char* name, CaseFn fn) { cases().push_back(Case{name, fn}); }

void note_check() { ++g_checks; }

void report_failure(const char* file, int line, const std::string& message) {
    ++g_failures;
    std::fprintf(stderr, "    FAIL %s:%d: %s\n", file, line, message.c_str());
}

int run_all(const char* suite, const char* filter) {
    g_checks = 0;
    g_failures = 0;
    std::printf("== %s\n", suite);
    int ran = 0;
    // "#2/6" runs the second of six parts of the suite, so that a slow suite may run in parallel.
    int part = 0, parts = 0, index = 0;
    if (filter != nullptr && filter[0] == '#') {
        if (std::sscanf(filter, "#%d/%d", &part, &parts) != 2 || part < 1 || part > parts) {
            std::fprintf(stderr, "%s: wrong part %s\n", suite, filter);
            return 1;
        }
        filter = nullptr;
    }
    for (const Case& c : cases()) {
        if (parts > 0 && index++ % parts != part - 1) continue;
        if (filter != nullptr && std::strstr(c.name, filter) == nullptr) continue;
        ++ran;
        const int before = g_failures;
        c.fn();
        if (g_failures == before) {
            std::printf("  [ OK ] %s\n", c.name);
        } else {
            std::printf("  [FAIL] %s\n", c.name);
        }
    }
    std::printf("%s: %d cases, %d checks, %d failed\n", suite, ran, g_checks, g_failures);
    // A filter that matches nothing (or an empty suite) must not pass silently.
    if (ran == 0) {
        std::fprintf(stderr, "%s: no test cases ran\n", suite);
        return 1;
    }
    return g_failures == 0 ? 0 : 1;
}

}  // namespace sim::test
