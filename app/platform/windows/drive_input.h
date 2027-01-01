#pragma once
#include "input/drive_input.h"
#include <chrono>

namespace scr::runtime {
struct PolledDrivePad {DrivePad pad;bool pausePressed{},resetPressed{},disconnected{};};
struct SplitPads {std::array<DrivePad,4> pads{};bool pausePressed{};};
class WindowsDriveInput {
public:
    PolledDrivePad poll();
    SplitPads pollSplit();
private:
    std::array<DrivePad,4> previous_{};
    std::array<std::chrono::steady_clock::time_point,4> retry_{};
    unsigned slot_{4};std::uint16_t previousButtons_{};
    std::chrono::steady_clock::time_point nextSearch_{};
};
} // namespace scr::runtime
