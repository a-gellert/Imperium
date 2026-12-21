#pragma once
// Deterministic pseudo-random streams (SplitMix64).
// Streams are derived only from stable explicit keys: master seed, task type,
// season number and entity ID. No system clocks or addresses are used.

#include <cstdint>
#include <vector>

namespace sim::foundation {

enum class RngTask : std::uint16_t {
    Battle = 1,
    Events = 2,
    Ai = 3,
    Worldgen = 4,
};

class Rng {
public:
    Rng() = default;

    explicit Rng(std::uint64_t state) : state_(state) {}

    static Rng from_seed(std::uint64_t master_seed) { return Rng(master_seed); }

    static Rng derive(std::uint64_t master_seed, RngTask task, std::uint32_t season, std::uint32_t entity_id);

    std::uint64_t next_u64();

    // Uniform integer in [0, bound). Returns 0 when bound == 0.
    std::uint32_t bounded(std::uint32_t bound);

    // Chooses an index from non-negative integer weights. Returns weights.size()
    // when the total weight is zero.
    std::uint32_t weighted(const std::vector<std::uint32_t>& weights);

    std::uint64_t state() const { return state_; }
    void set_state(std::uint64_t s) { state_ = s; }

private:
    std::uint64_t state_ = 0;
};

// The mixing function used by SplitMix64. Exposed for stable stream derivation.
std::uint64_t splitmix64_mix(std::uint64_t z);

}  // namespace sim::foundation
