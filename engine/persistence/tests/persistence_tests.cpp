#include "foundation/test.hpp"
#include "persistence/container.hpp"

using namespace sim::persistence;

SIM_TEST(container_roundtrip_and_crc) {
    SaveWriter w;
    w.add_section(1, 1, {1, 2, 3, 4});
    w.add_section(2, 3, {});
    const std::vector<std::uint8_t> bytes = w.finish();
    auto r = SaveReader::open(bytes);
    SIM_CHECK(r.ok());
    SIM_CHECK_EQ(r.value().section_count(), 2U);
    const auto* s1 = r.value().find(1);
    SIM_CHECK(s1 != nullptr);
    SIM_CHECK_EQ(s1->version, 1U);
    SIM_CHECK_EQ(s1->size, 4U);
    SIM_CHECK_EQ(s1->data[2], 3);
    const auto* s2 = r.value().find(2);
    SIM_CHECK(s2 != nullptr && s2->size == 0U);
    SIM_CHECK(r.value().find(99) == nullptr);
}

SIM_TEST(container_detects_corruption_and_truncation) {
    SaveWriter w;
    w.add_section(7, 1, {9, 8, 7, 6, 5});
    std::vector<std::uint8_t> bytes = w.finish();
    // Flip one payload byte.
    std::vector<std::uint8_t> corrupt = bytes;
    corrupt.back() ^= 0xFF;
    auto bad = SaveReader::open(corrupt);
    SIM_CHECK(!bad.ok());
    SIM_CHECK_EQ(bad.error().key, std::string("container_checksum"));
    // Truncate.
    std::vector<std::uint8_t> cut(bytes.begin(), bytes.begin() + 10);
    SIM_CHECK(!SaveReader::open(cut).ok());
    // Bad magic.
    std::vector<std::uint8_t> magic = bytes;
    magic[0] = 'X';
    SIM_CHECK(!SaveReader::open(magic).ok());
}

SIM_TEST(crc32_vector) {
    const std::uint8_t data[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    SIM_CHECK_EQ(crc32(data, sizeof(data)), 0xCBF43926u);
}

SIM_TEST(reader_owns_its_image) {
    // The caller's buffer is gone before the sections are read; copies of the reader stay valid.
    auto make = [] {
        SaveWriter w;
        w.add_section(7, 1, {9, 8, 7});
        return w.finish();
    };
    auto r = SaveReader::open(make());
    SIM_CHECK(r.ok());
    const SaveReader copy = r.value();
    const auto* s = copy.find(7);
    SIM_CHECK(s != nullptr && s->size == 3U && s->data[0] == 9 && s->data[2] == 7);
}

SIM_TEST_MAIN("sim_persistence")
