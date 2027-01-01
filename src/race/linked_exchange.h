#pragma once
#include "race/race_timing.h"

namespace scr {
// The information a human car exports at 0x571ce. Marker and serial checksum
// belong to the test cable. There is no transport or byte stream in the race.
struct LinkedRequests {
    std::uint8_t pause{},quit{},blink{},wreck{},startTimer{};
};
struct LinkedCar {
    std::uint8_t segment{};
    std::uint16_t progress{};
    std::array<std::uint16_t,3> wheels{};
    std::uint16_t speed{},roadPosition{};
    LinkedRequests requests{};
    std::uint8_t damageAndSide{};
    PackedLapTime time{};
    std::uint8_t displayDuration{},frame{};
};
struct LinkedSurface {
    std::array<std::uint32_t,3> samples{};
    std::uint16_t verticalMotion{},averageWheelVelocity{};
};
std::array<std::uint16_t,3> linkedWheelPositions(const LinkedSurface&) noexcept;
std::uint16_t linkedLateralOffset(std::uint16_t road) noexcept;
LinkedRequests mergeLinkedRequests(LinkedRequests local,const LinkedRequests& remote,
                                   std::uint8_t role,bool started) noexcept;
} // namespace scr
