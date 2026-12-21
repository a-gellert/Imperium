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

void report_failure(const char* file, int line, const std::string& message) {
    ++g_failures;
    std::fprintf(stderr, "    FAIL %s:%d: %s\n", file, line, message.c_str());
}

int run_all(const char* suite, const char* filter) {
    g_checks = 0;
    g_failures = 0;
    std::printf("== %s\n", suite);
    int ran = 0;
    for (const Case& c : cases()) {
        if (filter != nullptr && std::strstr(c.name, filter) == nullptr) continue;
        ++ran;
        const int before = g_failures;
        c.fn();
        ++g_checks;
        if (g_failures == before) {
            std::printf("  [ OK ] %s\n", c.name);
        } else {
            std::printf("  [FAIL] %s\n", c.name);
        }
    }
    std::printf("%s: %d cases, %d failed checks\n", suite, ran, g_failures);
    return g_failures == 0 ? 0 : 1;
}

}  // namespace sim::test

#define SIM_TEST_MAIN_DEFINED_ELSEWHERE 1
