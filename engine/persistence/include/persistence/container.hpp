#pragma once
// Binary save container: header, section directory and per-section CRC32.
// All integers are explicit little-endian; no C++ object images are stored.

#include <cstdint>
#include <vector>

#include "foundation/result.hpp"

namespace sim::persistence {

constexpr std::uint32_t kContainerVersion = 1;

struct Section {
    std::uint32_t type = 0;
    std::uint32_t version = 0;
    std::vector<std::uint8_t> data;
};

std::uint32_t crc32(const std::uint8_t* data, std::size_t size);

class SaveWriter {
public:
    void add_section(std::uint32_t type, std::uint32_t version, std::vector<std::uint8_t> data);
    std::vector<std::uint8_t> finish() const;

private:
    std::vector<Section> sections_;
};

class SaveReader {
public:
    struct SectionView {
        std::uint32_t type = 0;
        std::uint32_t version = 0;
        const std::uint8_t* data = nullptr;
        std::size_t size = 0;
    };

    // Validates header, directory bounds and CRC32 of every section.
    static foundation::Result<SaveReader> open(const std::vector<std::uint8_t>& bytes);

    std::size_t section_count() const { return sections_.size(); }
    const SectionView* find(std::uint32_t type) const;

private:
    std::vector<std::uint8_t> bytes_;
    std::vector<SectionView> sections_;
};

}  // namespace sim::persistence
