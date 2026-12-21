#include "persistence/container.hpp"

#include <cstring>

namespace sim::persistence {

using foundation::ErrorCode;

namespace {
constexpr std::uint8_t kMagic[4] = {'I', 'M', 'P', 'S'};
constexpr std::size_t kHeaderSize = 8;      // magic(4) + format_version(2) + section_count(2)
constexpr std::size_t kDirectoryEntry = 32; // type(4) + version(4) + offset(8) + size(8) + crc(4) + reserved(4)
constexpr std::uint32_t kMaxSections = 4096;

void put_u16(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>(v));
    out.push_back(static_cast<std::uint8_t>(v >> 8));
}
void put_u32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}
void put_u64(std::vector<std::uint8_t>& out, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}
std::uint16_t get_u16(const std::uint8_t* p) {
    return static_cast<std::uint16_t>(p[0]) | static_cast<std::uint16_t>(static_cast<std::uint16_t>(p[1]) << 8);
}
std::uint32_t get_u32(const std::uint8_t* p) {
    std::uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(p[i]) << (8 * i);
    return v;
}
std::uint64_t get_u64(const std::uint8_t* p) {
    std::uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v |= static_cast<std::uint64_t>(p[i]) << (8 * i);
    return v;
}
}  // namespace

std::uint32_t crc32(const std::uint8_t* data, std::size_t size) {
    static std::uint32_t table[256];
    static bool ready = false;
    if (!ready) {
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            table[i] = c;
        }
        ready = true;
    }
    std::uint32_t crc = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < size; ++i) crc = table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

void SaveWriter::add_section(std::uint32_t type, std::uint32_t version, std::vector<std::uint8_t> data) {
    sections_.push_back(Section{type, version, std::move(data)});
}

std::vector<std::uint8_t> SaveWriter::finish() const {
    std::vector<std::uint8_t> out;
    const std::size_t dir_offset = kHeaderSize;
    const std::size_t payload_offset = kHeaderSize + sections_.size() * kDirectoryEntry;
    out.insert(out.end(), kMagic, kMagic + 4);
    put_u16(out, static_cast<std::uint16_t>(kContainerVersion));
    put_u16(out, static_cast<std::uint16_t>(sections_.size()));

    std::size_t cursor = payload_offset;
    for (const Section& s : sections_) {
        put_u32(out, s.type);
        put_u32(out, s.version);
        put_u64(out, static_cast<std::uint64_t>(cursor));
        put_u64(out, static_cast<std::uint64_t>(s.data.size()));
        put_u32(out, crc32(s.data.data(), s.data.size()));
        put_u32(out, 0);
        cursor += s.data.size();
    }
    (void)dir_offset;
    for (const Section& s : sections_) out.insert(out.end(), s.data.begin(), s.data.end());
    return out;
}

foundation::Result<SaveReader> SaveReader::open(const std::vector<std::uint8_t>& bytes) {
    if (bytes.size() < kHeaderSize) {
        return foundation::make_error(ErrorCode::InvalidArgument, "", "container_too_small", "save container truncated");
    }
    if (std::memcmp(bytes.data(), kMagic, 4) != 0) {
        return foundation::make_error(ErrorCode::InvalidArgument, "", "container_bad_magic", "not an Imperium save");
    }
    const std::uint16_t version = get_u16(bytes.data() + 4);
    if (version != kContainerVersion) {
        return foundation::make_error(ErrorCode::Unsupported, "", "container_version",
                                      "container version " + std::to_string(version) + " unsupported");
    }
    const std::uint16_t count = get_u16(bytes.data() + 6);
    if (count > kMaxSections) {
        return foundation::make_error(ErrorCode::InvalidArgument, "", "container_section_count", "too many sections");
    }
    const std::size_t dir_end = kHeaderSize + static_cast<std::size_t>(count) * kDirectoryEntry;
    if (bytes.size() < dir_end) {
        return foundation::make_error(ErrorCode::InvalidArgument, "", "container_directory_truncated", "directory truncated");
    }

    SaveReader reader;
    auto own = std::make_shared<const std::vector<std::uint8_t>>(bytes);
    reader.bytes_ = own;
    std::uint64_t prev_end = dir_end;
    for (std::uint16_t i = 0; i < count; ++i) {
        const std::uint8_t* e = bytes.data() + kHeaderSize + static_cast<std::size_t>(i) * kDirectoryEntry;
        SectionView v;
        v.type = get_u32(e);
        v.version = get_u32(e + 4);
        const std::uint64_t offset = get_u64(e + 8);
        const std::uint64_t size = get_u64(e + 16);
        const std::uint32_t expected_crc = get_u32(e + 24);
        if (offset < prev_end || offset > bytes.size() || size > bytes.size() - offset) {
            return foundation::make_error(ErrorCode::InvalidArgument, "", "container_section_bounds", "section out of bounds");
        }
        v.data = own->data() + offset;
        v.size = static_cast<std::size_t>(size);
        if (crc32(v.data, v.size) != expected_crc) {
            return foundation::make_error(ErrorCode::InvariantFailed, "", "container_checksum",
                                          "section checksum mismatch at index " + std::to_string(i));
        }
        reader.sections_.push_back(v);
        prev_end = offset + size;
    }
    return reader;
}

const SaveReader::SectionView* SaveReader::find(std::uint32_t type) const {
    for (const SectionView& s : sections_) {
        if (s.type == type) return &s;
    }
    return nullptr;
}

}  // namespace sim::persistence
