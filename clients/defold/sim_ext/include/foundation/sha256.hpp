#pragma once
// SHA-256 (FIPS 180-4) for content addressing: package content_id and data checksums
// (architecture §11). Not used for simulation state, which keeps the cheaper FNV-1a.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace sim::foundation {

class Sha256 {
public:
    Sha256();
    void update(const void* data, std::size_t size);
    void update(std::string_view s) { update(s.data(), s.size()); }
    // Finishes the hash; the object must not be updated afterwards.
    std::array<std::uint8_t, 32> digest();
    std::string hex_digest();

private:
    void block(const std::uint8_t* p);
    std::uint32_t h_[8];
    std::uint8_t buf_[64];
    std::size_t buf_len_ = 0;
    std::uint64_t total_ = 0;
};

std::string sha256_hex(std::string_view data);

}  // namespace sim::foundation
