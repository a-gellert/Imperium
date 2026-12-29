#include "foundation/fixed.hpp"
#include "foundation/rng.hpp"
#include "foundation/stable_hash.hpp"
#include "foundation/string_id.hpp"
#include "foundation/sha256.hpp"
#include "foundation/test.hpp"
#include "foundation/wide.hpp"

using namespace sim::foundation;

SIM_TEST(fixed_truncation_and_shares) {
    // C++ integer division truncates toward zero; remainders are kept by callers.
    SIM_CHECK_EQ(7 / 3, 2);
    SIM_CHECK_EQ(-7 / 3, -2);
    SIM_CHECK_EQ(apply_bp(1000, 3333), 333);
    SIM_CHECK_EQ(apply_bp(-1000, 3333), -333);
    SIM_CHECK_EQ(apply_pct_bp(1000, 2500), 1250);
    SIM_CHECK_EQ(apply_mul_bp(1250, 11500), 1437);
}

SIM_TEST(fixed_checked_multiplication) {
    std::int64_t out = 0;
    SIM_CHECK(checked_mul(1000000000LL, 1000000000LL, out));
    SIM_CHECK_EQ(out, 1000000000000000000LL);
    SIM_CHECK(!checked_mul(4000000000LL, 4000000000LL, out));
    SIM_CHECK(!checked_mul(std::numeric_limits<std::int64_t>::min(), -1, out));
    SIM_CHECK(checked_mul(0, std::numeric_limits<std::int64_t>::min(), out));
    SIM_CHECK_EQ(out, 0);
}

SIM_TEST(wide_products) {
    // 0.012 * 100 men * 11 attack / 9 defense per second, trivially exact with 128-bit math.
    const std::uint64_t micro = mul_div_floor_u64(12 * 100 * 11000, 1000, 9000);
    SIM_CHECK_EQ(micro, 1466666);  // 1.466666 micro-men per second (= 1.4667 men/s)
    U128Product p;
    p.mul(1000).mul(1000).mul(1000).mul(250000);
    SIM_CHECK_EQ(p.value().hi != 0 || p.value().lo != 0, true);
    uint64_t rem = 0;
    const uint64_t q = div_u128_u64(mul_u64(1000000000000ULL, 1000000000000ULL), 1000000ULL, &rem);
    SIM_CHECK_EQ(q, 1000000000000000000ULL);
    SIM_CHECK_EQ(rem, 0ULL);
    // A quotient wider than 64 bits saturates instead of trapping (MSVC) or truncating (GCC/Clang).
    rem = 7;
    SIM_CHECK_EQ(div_u128_u64(mul_u64(UINT64_MAX, UINT64_MAX), 3ULL, &rem), UINT64_MAX);
    SIM_CHECK_EQ(rem, 0ULL);
    SIM_CHECK_EQ(div_u128_u64(mul_u64(1ULL << 40, 1ULL << 40), 1ULL << 17, &rem), 1ULL << 63);
}

SIM_TEST(wide_carries) {
    const U128 square = mul_u64(UINT64_MAX, UINT64_MAX);
    SIM_CHECK_EQ(square.lo, 1ULL);
    SIM_CHECK_EQ(square.hi, UINT64_MAX - 1);

    // The first shift of the high word needs a 65th bit.
    uint64_t rem = 0;
    const U128 numerator{0, UINT64_MAX - 1};
    SIM_CHECK_EQ(div_u128_u64(numerator, UINT64_MAX, &rem), UINT64_MAX - 1);
    SIM_CHECK_EQ(rem, UINT64_MAX - 1);
}

SIM_TEST(rng_published_sequence) {
    // Published SplitMix64 test vector for state 0.
    Rng r = Rng::from_seed(0);
    SIM_CHECK_EQ(r.next_u64(), 0xE220A8397B1DCDAFULL);
    SIM_CHECK_EQ(r.next_u64(), 0x6E789E6AA1B965F4ULL);
    SIM_CHECK_EQ(r.next_u64(), 0x06C45D188009454FULL);
    SIM_CHECK_EQ(r.next_u64(), 0xF88BB8A8724C81ECULL);
    SIM_CHECK_EQ(r.next_u64(), 0x1B39896A51A8749BULL);
}

SIM_TEST(rng_derived_streams) {
    const Rng a = Rng::derive(42, RngTask::Events, 7, 73);
    SIM_CHECK_EQ(a.state(), 0x1AD6B0F1CAA68E54ULL);
    const Rng b = Rng::derive(42, RngTask::Battle, 1, 12);
    SIM_CHECK_EQ(b.state(), 0x0A9930685FCB8A36ULL);
    SIM_CHECK(Rng::derive(42, RngTask::Events, 8, 73).state() != a.state());
    SIM_CHECK(Rng::derive(42, RngTask::Ai, 7, 73).state() != a.state());

    Rng c = Rng::derive(42, RngTask::Events, 7, 73);
    SIM_CHECK_EQ(c.next_u64(), a.state() == 0 ? 0ULL : [&] {
        Rng t(0x1AD6B0F1CAA68E54ULL);
        return t.next_u64();
    }());
}

SIM_TEST(rng_bounded_and_weighted) {
    Rng r(12345);
    for (int i = 0; i < 1000; ++i) {
        SIM_CHECK(r.bounded(7) < 7);
    }
    SIM_CHECK_EQ(r.bounded(0), 0U);
    SIM_CHECK_EQ(r.weighted({0, 0, 0}), 3U);
    SIM_CHECK_EQ(r.weighted({0, 5, 0}), 1U);
}

SIM_TEST(qualified_keys) {
    SIM_CHECK(is_valid_qualified_key("base:spearmen"));
    SIM_CHECK(is_valid_qualified_key("campanian_guard:guard_2"));
    SIM_CHECK(!is_valid_qualified_key("base:Spearmen"));
    SIM_CHECK(!is_valid_qualified_key("base:"));
    SIM_CHECK(!is_valid_qualified_key(":spearmen"));
    SIM_CHECK(!is_valid_qualified_key("base:spear-men"));
    SIM_CHECK(!is_valid_qualified_key("base:spear:men"));
    SIM_CHECK(!is_valid_qualified_key("1base:spear"));
}

SIM_TEST(fnv1a_stable) {
    SIM_CHECK_EQ(fnv1a64(""), 0xCBF29CE484222325ULL);
    SIM_CHECK_EQ(fnv1a64("foobar"), 0x85944171F73967E8ULL);
}

SIM_TEST(sha256_published_vectors) {
    // FIPS 180-4 examples.
    SIM_CHECK_EQ(sha256_hex(""), std::string("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    SIM_CHECK_EQ(sha256_hex("abc"), std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    SIM_CHECK_EQ(sha256_hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
                 std::string("248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
    // One million 'a', fed in uneven pieces.
    Sha256 h;
    const std::string chunk(997, 'a');
    std::size_t left = 1000000;
    while (left > 0) {
        const std::size_t n = left < chunk.size() ? left : chunk.size();
        h.update(chunk.data(), n);
        left -= n;
    }
    SIM_CHECK_EQ(h.hex_digest(), std::string("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
}

SIM_TEST_MAIN("sim_foundation")
