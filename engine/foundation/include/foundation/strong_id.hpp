#pragma once
// Strongly typed entity identifiers. 32-bit dense-allocated identifiers that
// are never reused inside a campaign (architecture §3).

#include <cstdint>
#include <functional>

namespace sim::foundation {

template <typename Tag>
struct StrongId {
    std::uint32_t value = 0;

    constexpr StrongId() = default;
    explicit constexpr StrongId(std::uint32_t v) : value(v) {}

    constexpr bool valid() const { return value != 0; }
    constexpr std::uint32_t raw() const { return value; }

    friend constexpr bool operator==(StrongId a, StrongId b) { return a.value == b.value; }
    friend constexpr bool operator!=(StrongId a, StrongId b) { return a.value != b.value; }
    friend constexpr bool operator<(StrongId a, StrongId b) { return a.value < b.value; }
    friend constexpr bool operator<=(StrongId a, StrongId b) { return a.value <= b.value; }
    friend constexpr bool operator>(StrongId a, StrongId b) { return a.value > b.value; }
    friend constexpr bool operator>=(StrongId a, StrongId b) { return a.value >= b.value; }
};

struct CountryTag;
struct ProvinceTag;
struct ArmyTag;
struct RegimentTag;
struct UnitTypeTag;
struct BuildingTypeTag;
struct TreatyTag;
struct WarTag;
struct EventTag;
struct EncounterTag;

using CountryId = StrongId<CountryTag>;
using ProvinceId = StrongId<ProvinceTag>;
using ArmyId = StrongId<ArmyTag>;
using RegimentId = StrongId<RegimentTag>;
using UnitTypeId = StrongId<UnitTypeTag>;
using BuildingTypeId = StrongId<BuildingTypeTag>;
using TreatyId = StrongId<TreatyTag>;
using WarId = StrongId<WarTag>;
using EventId = StrongId<EventTag>;
using EncounterId = StrongId<EncounterTag>;

}  // namespace sim::foundation

namespace std {
template <typename Tag>
struct hash<sim::foundation::StrongId<Tag>> {
    std::size_t operator()(sim::foundation::StrongId<Tag> id) const noexcept {
        return std::hash<std::uint32_t>{}(id.value);
    }
};
}  // namespace std
