#pragma once
// Minimal dependency-free unit test harness.
// Usage:
//   SIM_TEST(my_case) { SIM_CHECK_EQ(1 + 1, 2); }
//   SIM_TEST_MAIN("suite_name")

#include <cstdio>
#include <cstring>
#include <sstream>
#include <string>
#include <type_traits>
#include <vector>

namespace sim::test {

using CaseFn = void (*)();

struct Case {
    const char* name;
    CaseFn fn;
};

void register_case(const char* name, CaseFn fn);
int run_all(const char* suite, const char* filter);
void report_failure(const char* file, int line, const std::string& message);
void note_check();

struct Registrar {
    Registrar(const char* name, CaseFn fn) { register_case(name, fn); }
};

// a == b without the usual arithmetic conversions turning -1 into a huge unsigned value.
template <typename A, typename B>
inline bool values_equal(const A& a, const B& b) {
    if constexpr (std::is_integral<A>::value && std::is_integral<B>::value &&
                  !std::is_same<A, bool>::value && !std::is_same<B, bool>::value &&
                  std::is_signed<A>::value != std::is_signed<B>::value) {
        if constexpr (std::is_signed<A>::value) {
            return a >= 0 && static_cast<std::make_unsigned_t<A>>(a) == b;
        } else {
            return b >= 0 && a == static_cast<std::make_unsigned_t<B>>(b);
        }
    } else {
        return a == b;
    }
}

inline bool check_impl(bool cond, const char* expr, const char* file, int line) {
    note_check();
    if (!cond) report_failure(file, line, std::string("check failed: ") + expr);
    return cond;
}

template <typename A, typename B>
inline bool check_eq_impl(const A& a, const B& b, const char* ea, const char* eb, const char* file, int line) {
    note_check();
    if (values_equal(a, b)) return true;
    std::ostringstream os;
    os << "check failed: " << ea << " == " << eb;
    if constexpr (std::is_arithmetic<A>::value && std::is_arithmetic<B>::value) {
        os << " (actual " << a << " vs " << b << ")";
    }
    report_failure(file, line, os.str());
    return false;
}

}  // namespace sim::test

#define SIM_TEST(name)                                                            \
    static void sim_test_fn_##name();                                             \
    static ::sim::test::Registrar sim_test_reg_##name(#name, &sim_test_fn_##name); \
    static void sim_test_fn_##name()

#define SIM_CHECK(cond) ::sim::test::check_impl(static_cast<bool>(cond), #cond, __FILE__, __LINE__)

#define SIM_CHECK_EQ(a, b) ::sim::test::check_eq_impl((a), (b), #a, #b, __FILE__, __LINE__)

#define SIM_TEST_MAIN(suite)                                       \
    int main(int argc, char** argv) {                              \
        const char* filter = argc > 1 ? argv[1] : nullptr;         \
        return ::sim::test::run_all(suite, filter);                \
    }
