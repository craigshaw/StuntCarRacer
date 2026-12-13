#pragma once
#include "assets/native_startup.h"
#include <array>
#include <optional>
#include <vector>

namespace scr::replay {
inline constexpr unsigned jumpApproachSegment=31,takeoffSegment=33,gapSegment=34,landingSegment=35;
inline constexpr int maximumRampSteps=4,maximumHillSteps=4,hillStepHeight=5;
bool straightSegment(unsigned segment);
inline bool editableSegment(unsigned segment){
    return segment==takeoffSegment||segment==landingSegment||straightSegment(segment);
}
struct LittleRampDraft {
    int takeoff{},landing{};
    std::array<int,44> hills{};
    int& steps(unsigned segment);
    LittleRampDraft forJumpTest()const;
    bool operator==(const LittleRampDraft& other)const{
        return takeoff==other.takeoff&&landing==other.landing&&hills==other.hills;
    }
};
LittleRampDraft readLittleRampDraft(const std::filesystem::path&);
void saveLittleRampDraft(const std::filesystem::path&,LittleRampDraft expected,LittleRampDraft draft);
runtime::NativeStartupData buildLittleRampDraft(const std::filesystem::path& pack,LittleRampDraft);
struct MapSample {
    double x,y; // Grid units from the top left, independent of the window size.
    double elevation; // Centre of the road in native height steps.
};
struct MapPiece {
    int column,row;
    bool bend,banked;
    std::vector<MapSample> samples;
    std::vector<double> profile;
};
struct LittleRampMap {
    explicit LittleRampMap(const runtime::NativeMemory&);
    std::vector<MapPiece> pieces;
    unsigned startLine{};
    std::optional<unsigned> at(int column,int row)const;
};
// The draft contains only authored adjustments. All geometry comes from the
// user's validated pack and is changed only in this direct Practice world.
runtime::NativeStartupData loadLittleRampDraft(const std::filesystem::path& pack,
                                              const std::filesystem::path& draft);
}
