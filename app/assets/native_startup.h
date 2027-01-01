#pragma once
#include "assets/native_asset_initialization.h"
#include <filesystem>
#include <memory>
#include <vector>

namespace scr::runtime {
struct NativeStartupData {
    std::unique_ptr<NativeMemory> memory;
    std::vector<std::uint8_t> payload;
};
// Asset and game-data initialization shared by the native menus and direct race.
[[nodiscard]] std::unique_ptr<NativeMemory> freshGameMemory(const std::vector<std::uint8_t>& payload);
[[nodiscard]] NativeStartupData startNativeGame(const std::filesystem::path& pack);
// Build the direct Practice fixture on an initialized, privately owned world.
void initializeNativePractice(NativeMemory&,unsigned trackId);
// Fresh local Practice: validated pack -> native assets -> game data -> track
// construction -> vehicle placement. No capture/ROM/CPU is an input.
[[nodiscard]] NativeStartupData startNativeRace(const std::filesystem::path& pack,unsigned trackId=0);
} // namespace scr::runtime
