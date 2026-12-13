#pragma once
#include "assets/native_startup.h"
#include "render/near_track_geometry.h"
#include <array>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace scr::runtime {class NativeTrackPreview;}

namespace scr::replay {
inline constexpr unsigned jumpApproachSegment=31,takeoffSegment=33,gapSegment=34,landingSegment=35;
inline constexpr int maximumRampSteps=4,maximumHillSteps=4,hillStepHeight=5;
// Ground contact is 0x1000 in wheel units. updateWorldPosition caps car Y at 1000.
inline constexpr int groundHeight=16,maximumHeight=1000;
inline constexpr int legacyHillOffset=maximumHillSteps*hillStepHeight;
int stockHeight(unsigned segment);
std::pair<int,int> centreLimits(unsigned segment,unsigned sample);
int clampOffset(unsigned segment,unsigned sample,int offset);
bool elevationSegment(unsigned segment);
bool straightSegment(unsigned segment);
unsigned lastPoint(unsigned segment);
unsigned centrePoint(unsigned segment);
inline bool editableSegment(unsigned segment){
    return segment==takeoffSegment||segment==landingSegment||elevationSegment(segment);
}
struct LittleRampDraft {
    int takeoff{},landing{};
    // Signed native height offsets, indexed by segment and sample. Adjacent
    // pieces share one key at their join.
    using Point=std::pair<unsigned,unsigned>;
    std::map<Point,int> points;
    // Only the automatic samples that differ from ordinary interpolation.
    // They shape the road without creating extra orange pins.
    std::map<Point,int> samples;
    TrackRenderCapacity renderCapacity()const{
        return points.empty()&&samples.empty()?TrackRenderCapacity::Original:TrackRenderCapacity::Detailed;
    }
    bool pinned(unsigned segment,unsigned sample)const;
    bool modified(unsigned segment)const;
    std::vector<int> profile(unsigned segment)const;
    int height(unsigned segment,unsigned sample)const;
    void setHeight(unsigned segment,unsigned sample,int height);
    void release(unsigned segment,unsigned sample);
    void reset(unsigned segment);
    LittleRampDraft forJumpTest()const;
    bool operator==(const LittleRampDraft& other)const{
        return takeoff==other.takeoff&&landing==other.landing&&points==other.points&&samples==other.samples;
    }
};
LittleRampDraft readLittleRampDraft(const std::filesystem::path&);
void saveLittleRampDraft(const std::filesystem::path&,LittleRampDraft expected,LittleRampDraft draft);
runtime::NativeStartupData buildLittleRampDraft(const std::filesystem::path& pack,const LittleRampDraft&,
                                               runtime::NativeTrackPreview* preview=nullptr);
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

// A single piece can be inspected anywhere. A range stays within one
// uninterrupted run of editable road, in either selection direction.
class ElevationStretch {
public:
    explicit ElevationStretch(unsigned segment):anchor_(segment),tip_(segment){}
    bool extend(unsigned segment);
    unsigned tip()const{return tip_;}
    unsigned first()const{return anchor_<tip_?anchor_:tip_;}
    unsigned last()const{return anchor_>tip_?anchor_:tip_;}
    unsigned size()const{return last()-first()+1;}
    bool contains(unsigned segment)const{return segment>=first()&&segment<=last();}
    bool modified(const LittleRampDraft&)const;
    bool hasPins(const LittleRampDraft&)const;
    void unpinAll(LittleRampDraft&)const;
    void reset(LittleRampDraft&)const;
    void smooth(LittleRampDraft&)const;
    void flatten(LittleRampDraft&)const;
    void shape(LittleRampDraft&,unsigned segment,unsigned point,int height)const;
    // Count sample intervals in driving order. Each join appears once,
    // even where adjoining pieces have different numbers of points.
    unsigned lastIndex()const{return distanceTo(last()+1);}
    bool reversed(const LittleRampMap&)const;
    std::array<ProfileEnd,2> profileEnds(const LittleRampMap&)const;
    unsigned segmentAt(const LittleRampMap&,unsigned column)const;
    LittleRampDraft::Point pointAt(const LittleRampMap&,unsigned index)const;
    unsigned indexOf(const LittleRampMap&,unsigned segment,unsigned point)const;
private:
    unsigned distanceTo(unsigned segment)const;
    LittleRampDraft::Point atDistance(unsigned distance)const;
    unsigned anchor_,tip_;
};
// The draft contains only elevation adjustments. All geometry comes from the
// user's validated pack and is changed only in this direct Practice world.
runtime::NativeStartupData loadLittleRampDraft(const std::filesystem::path& pack,
                                              const std::filesystem::path& draft);
}
