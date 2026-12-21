#pragma once
// Portable 128-bit helpers used for wide intermediate products.
// GCC/Clang use the native type; MSVC x64 uses the compiler intrinsics.

#include <cstdint>
#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#endif

namespace sim::foundation {

struct U128 {
    uint64_t lo = 0;
    uint64_t hi = 0;
};

inline U128 mul_u64(uint64_t a, uint64_t b) {
#if defined(_MSC_VER) && !defined(__clang__)
    uint64_t hi = 0;
    uint64_t lo = _umul128(a, b, &hi);
    return U128{lo, hi};
#else
    unsigned __int128 p = static_cast<unsigned __int128>(a) * static_cast<unsigned __int128>(b);
    return U128{static_cast<uint64_t>(p), static_cast<uint64_t>(p >> 64)};
#endif
}

inline U128 mul_u128_u64(U128 a, uint64_t b) {
    U128 lo = mul_u64(a.lo, b);
    U128 hi = mul_u64(a.hi, b);
    U128 r;
    r.lo = lo.lo;
    r.hi = lo.hi + hi.lo;
    return r;
}

inline U128 add_u128(U128 a, U128 b) {
    U128 r;
    r.lo = a.lo + b.lo;
    r.hi = a.hi + b.hi + (r.lo < a.lo ? 1u : 0u);
    return r;
}

// Divides a 128-bit value by a 64-bit divisor. The quotient must fit in 64 bits.
inline uint64_t div_u128_u64(U128 n, uint64_t d, uint64_t* remainder) {
#if defined(_MSC_VER) && !defined(__clang__)
    return _udiv128(n.hi, n.lo, d, remainder);
#else
    unsigned __int128 v = (static_cast<unsigned __int128>(n.hi) << 64) | n.lo;
    *remainder = static_cast<uint64_t>(v % d);
    return static_cast<uint64_t>(v / d);
#endif
}

// Converts to 64 bits, saturating at UINT64_MAX when the high half is non-zero.
inline uint64_t clamp_u64(U128 v) {
    return v.hi != 0 ? UINT64_MAX : v.lo;
}

// Multiplies a chain of non-negative integers into a 128-bit accumulator.
// The caller guarantees that the mathematical result fits into 128 bits.
class U128Product {
public:
    U128Product& mul(uint64_t v) {
        value_ = mul_u128_u64(value_, v);
        return *this;
    }
    U128 value() const { return value_; }

private:
    U128 value_{1, 0};
};

}  // namespace sim::foundation
