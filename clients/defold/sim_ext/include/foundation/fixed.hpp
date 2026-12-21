#pragma once
// Fixed-point conventions for the simulation.
// Money/grain are stored in thousandths (Milli). Shares are stored in
// ten-thousandths (basis points, Bp). Division truncates toward zero; callers
// keep the remainders explicitly where accumulation is required.

#include <cstdint>
#include <limits>

#include "foundation/wide.hpp"

namespace sim::foundation {

using Milli = std::int64_t;  // 1/1000 of a unit
using Bp = std::int64_t;     // 1/10000 of a unit

constexpr std::int64_t kMilli = 1000;
constexpr std::int64_t kBpOne = 10000;

constexpr Milli milli_from_int(std::int64_t v) { return v * kMilli; }
constexpr Bp bp_from_percent(std::int64_t p) { return p * 100; }

// Checked multiplication. Returns false on signed overflow.
inline bool checked_mul(std::int64_t a, std::int64_t b, std::int64_t& out) {
#if defined(_MSC_VER) && !defined(__clang__)
    if (a == 0 || b == 0) {
        out = 0;
        return true;
    }
    constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();
    constexpr std::int64_t kMin = std::numeric_limits<std::int64_t>::min();
    if (a == -1 && b == kMin) return false;
    if (b == -1 && a == kMin) return false;
    if (a > 0) {
        if (b > 0) {
            if (a > kMax / b) return false;
        } else {
            if (b < kMin / a) return false;
        }
    } else {
        if (b > 0) {
            if (a < kMin / b) return false;
        } else {
            if (a != 0 && b < kMax / a) return false;
        }
    }
    out = a * b;
    return true;
#else
    return !__builtin_mul_overflow(a, b, &out);
#endif
}

inline bool checked_add(std::int64_t a, std::int64_t b, std::int64_t& out) {
#if defined(_MSC_VER) && !defined(__clang__)
    if ((b > 0 && a > std::numeric_limits<std::int64_t>::max() - b) ||
        (b < 0 && a < std::numeric_limits<std::int64_t>::min() - b)) {
        return false;
    }
    out = a + b;
    return true;
#else
    return !__builtin_add_overflow(a, b, &out);
#endif
}

// Exact floor(a * b / d) for non-negative values (d > 0), using 128-bit math.
inline std::uint64_t mul_div_floor_u64(std::uint64_t a, std::uint64_t b, std::uint64_t d) {
    U128Product p;
    p.mul(a).mul(b);
    // Divide 128-bit by 64-bit; quotient is assumed to fit in 64 bits.
    U128 n = p.value();
    // First divide the high half, then fold the remainder into the low half.
    std::uint64_t r_hi = 0;
    std::uint64_t q_hi = div_u128_u64(U128{0, n.hi}, d, &r_hi);
    std::uint64_t r_lo = 0;
    U128 low_with_rem{(n.lo), r_hi};
    // Combine remainder with low half: value = r_hi * 2^64 + n.lo
    // div_u128_u64 handles the full 128-bit numerator directly when it fits.
    (void)q_hi;
    (void)low_with_rem;
    return div_u128_u64(n, d, &r_lo);
}

// Signed value * Bp share, truncating toward zero. Result is in the same unit as value.
inline std::int64_t apply_bp(std::int64_t value, Bp share) {
    std::int64_t out = 0;
    if (!checked_mul(value, share, out)) return 0;
    return out / kBpOne;
}

// value * (10000 + pct_bp) / 10000, truncating toward zero.
inline std::int64_t apply_pct_bp(std::int64_t value, std::int64_t pct_sum_bp) {
    std::int64_t mul = 0;
    if (!checked_mul(value, kBpOne + pct_sum_bp, mul)) return 0;
    return mul / kBpOne;
}

// value * mul_bp / 10000, truncating toward zero.
inline std::int64_t apply_mul_bp(std::int64_t value, std::int64_t mul_bp) {
    std::int64_t mul = 0;
    if (!checked_mul(value, mul_bp, mul)) return 0;
    return mul / kBpOne;
}

inline std::int64_t clamp_i64(std::int64_t v, std::int64_t lo, std::int64_t hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

}  // namespace sim::foundation
