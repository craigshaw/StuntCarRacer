#pragma once
#include "input/drive_input.h"
#include <optional>

namespace scr::runtime {
// A standalone exhibition starts from startNativeGame, before selecting a
// track. Index 0 is role 0x80 (ID 11), index 1 is role 0x40 (ID 10).
struct LinkedDriver {
    DriveControlPreset preset{DriveControlPreset::Original};
    unsigned damageRemaining{10};
    // The disk restores a four-byte seed with an overlapping tail byte.
    // Absent an override use the fresh game's saved seed on this machine.
    std::optional<std::uint32_t> savedSeed;
};
struct LinkedFixture {
    unsigned track{};
    bool superLeague{};
    std::array<LinkedDriver,2> drivers{};
};
} // namespace scr::runtime
