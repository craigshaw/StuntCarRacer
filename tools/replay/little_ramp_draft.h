#pragma once
#include "assets/native_startup.h"

namespace scr::replay {
enum class RampPiece { Takeoff, Landing };
struct LittleRampDraft {
    int takeoff{},landing{};
    int height(RampPiece piece)const{return piece==RampPiece::Takeoff?takeoff:landing;}
    bool operator==(const LittleRampDraft& other)const{return takeoff==other.takeoff&&landing==other.landing;}
};
inline constexpr int maximumRampSteps=4;
LittleRampDraft readLittleRampDraft(const std::filesystem::path&);
void saveLittleRampDraft(const std::filesystem::path&,LittleRampDraft expected,LittleRampDraft draft);
runtime::NativeStartupData buildLittleRampDraft(const std::filesystem::path& pack,LittleRampDraft);
// Samples of the solid road edge, in native height steps above the common base.
std::vector<int> littleRampProfile(const runtime::NativeMemory&,RampPiece);
// The draft contains only authored adjustments. All geometry comes from the
// user's validated pack and is changed only in this direct Practice world.
runtime::NativeStartupData loadLittleRampDraft(const std::filesystem::path& pack,
                                              const std::filesystem::path& draft);
}
