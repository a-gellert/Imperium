#include "foundation/rng.hpp"

namespace sim::foundation {

std::uint64_t splitmix64_mix(std::uint64_t z) {
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

Rng Rng::derive(std::uint64_t master_seed, RngTask task, std::uint32_t season, std::uint32_t entity_id) {
    std::uint64_t h = master_seed;
    h ^= static_cast<std::uint64_t>(task) << 56;
    h ^= static_cast<std::uint64_t>(season) << 24;
    h ^= static_cast<std::uint64_t>(entity_id);
    h = splitmix64_mix(h + 0x9E3779B97F4A7C15ULL);
    return Rng(h);
}

std::uint64_t Rng::next_u64() {
    state_ += 0x9E3779B97F4A7C15ULL;
    return splitmix64_mix(state_);
}

std::uint32_t Rng::bounded(std::uint32_t bound) {
    if (bound == 0) return 0;
    // Rejection sampling over 32-bit words to avoid modulo bias.
    const std::uint32_t threshold = static_cast<std::uint32_t>(-bound) % bound;
    for (;;) {
        const std::uint32_t r = static_cast<std::uint32_t>(next_u64() >> 32);
        if (r >= threshold) return r % bound;
    }
}

std::uint32_t Rng::weighted(const std::vector<std::uint32_t>& weights) {
    std::uint64_t total = 0;
    for (std::uint32_t w : weights) total += w;
    if (total == 0) return static_cast<std::uint32_t>(weights.size());
    const std::uint64_t pick = next_u64() % total;
    std::uint64_t acc = 0;
    for (std::size_t i = 0; i < weights.size(); ++i) {
        acc += weights[i];
        if (pick < acc) return static_cast<std::uint32_t>(i);
    }
    return static_cast<std::uint32_t>(weights.size() - 1);
}

}  // namespace sim::foundation
