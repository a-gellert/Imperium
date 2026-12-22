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

// Divides a 128-bit value by a 64-bit divisor. A quotient that does not fit in 64 bits saturates
// to UINT64_MAX (remainder 0) on every compiler: MSVC's _udiv128 would trap and the GCC/Clang
// path would truncate, so the two builds could not agree.
inline uint64_t div_u128_u64(U128 n, uint64_t d, uint64_t* remainder) {
    if (n.hi >= d) {
        *remainder = 0;
        return UINT64_MAX;
    }
#if defined(_MSC_VER) && !defined(__clang__)
    return _udiv128(n.hi, n.lo, d, remainder);
#elif defined(_WIN32) && defined(__clang__)
    // Defold's Windows linker does not ship the Clang __udivti3 runtime.
    if (n.hi == 0) {
        *remainder = n.lo % d;
        return n.lo / d;
    }
    // n.hi < d. Bring down each low bit, preserving the carry of the
    // 65-bit partial remainder. One subtraction restores r < d.
    uint64_t r = n.hi;
    uint64_t q = 0;
    for (int bit = 63; bit >= 0; --bit) {
        const bool carry = (r >> 63) != 0;
        r = (r << 1) | ((n.lo >> bit) & 1u);
        if (carry || r >= d) {
            r -= d;
            q |= uint64_t{1} << bit;
        }
    }
    *remainder = r;
    return q;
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
