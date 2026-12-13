#pragma once
#include "assets/native_startup.h"
#include <array>
#include <map>
#include <optional>
#include <vector>

namespace scr::replay {
inline constexpr unsigned jumpApproachSegment=31,takeoffSegment=33,gapSegment=34,landingSegment=35;
inline constexpr int maximumRampSteps=4,maximumHillSteps=4,hillStepHeight=5;
inline constexpr int maximumOffset=maximumHillSteps*hillStepHeight;
bool straightSegment(unsigned segment);
unsigned lastPoint(unsigned segment);
unsigned centrePoint(unsigned segment);
inline bool editableSegment(unsigned segment){
    return segment==takeoffSegment||segment==landingSegment||straightSegment(segment);
}
struct LittleRampDraft {
    int takeoff{},landing{};
    // Signed native height offsets, indexed by segment and sample. Adjacent
    // straights share one key at their join. Unset interior samples interpolate.
    using Point=std::pair<unsigned,unsigned>;
    std::map<Point,int> points;
    bool pinned(unsigned segment,unsigned sample)const;
    bool modified(unsigned segment)const;
    std::vector<int> profile(unsigned segment)const;
    int height(unsigned segment,unsigned sample)const;
    void setHeight(unsigned segment,unsigned sample,int height);
    void release(unsigned segment,unsigned sample);
    void reset(unsigned segment);
    LittleRampDraft forJumpTest()const;
    bool operator==(const LittleRampDraft& other)const{
        return takeoff==other.takeoff&&landing==other.landing&&points==other.points;
    }
};
LittleRampDraft readLittleRampDraft(const std::filesystem::path&);
void saveLittleRampDraft(const std::filesystem::path&,LittleRampDraft expected,LittleRampDraft draft);
runtime::NativeStartupData buildLittleRampDraft(const std::filesystem::path& pack,const LittleRampDraft&);
struct MapSample {
    double x,y; // Grid units from the top left, independent of the window size.
    double elevation; // Centre of the road in native height steps.
};
struct MapPiece {
    int column,row;
    bool bend,banked;
    std::vector<MapSample> samples;
    std::vector<double> profile;
    // The graph follows map X, or map Y from top to bottom on vertical roads.
    // The stored profile and point numbers always follow driving order.
    bool vertical()const{return samples.front().x==samples.back().x;}
    bool profileReversed()const;
    // A reflection is its own inverse, so drawing and hit testing share this conversion.
    unsigned graphIndex(unsigned index)const;
};
struct ProfileEnd {unsigned neighbour;double height;};
struct LittleRampMap {
    explicit LittleRampMap(const runtime::NativeMemory&);
    std::vector<MapPiece> pieces;
    unsigned startLine{};
    std::optional<unsigned> at(int column,int row)const;
    std::array<ProfileEnd,2> profileEnds(unsigned segment)const;
};
// The draft contains only authored adjustments. All geometry comes from the
// user's validated pack and is changed only in this direct Practice world.
runtime::NativeStartupData loadLittleRampDraft(const std::filesystem::path& pack,
                                              const std::filesystem::path& draft);
}
