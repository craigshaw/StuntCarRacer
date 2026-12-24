#pragma once
#include "assets/native_startup.h"
#include "track/track_sampling.h"
#include <array>
#include <map>
#include <memory>
#include <string>
#include <optional>
#include <utility>
#include <vector>

namespace scr::runtime {class NativeTrackPreview;class RaceScene;}

namespace scr::replay {
inline constexpr unsigned jumpApproachSegment=31,takeoffSegment=33,gapSegment=34,landingSegment=35;
inline constexpr unsigned pieceCount=44;
constexpr unsigned nextPiece(unsigned s){return (s+1)%pieceCount;}
constexpr unsigned previousPiece(unsigned s){return (s+pieceCount-1)%pieceCount;}
enum class Corner {BottomLeft,BottomRight,TopRight};
inline constexpr std::array corners{Corner::BottomLeft,Corner::BottomRight,Corner::TopRight};
struct GridCell {
    int column,row;
    bool operator==(GridCell other)const{return column==other.column&&row==other.row;}
};
struct CustomRoad;

// The two sides move inwards. The outside bends slide along the diagonal,
// consuming one flat approach piece per square. Keep the jump in place.
struct LittleRampLayout {
    unsigned bottomUp{},rightIn{};
    std::shared_ptr<const CustomRoad> road;
    unsigned shortening()const{return bottomUp+rightIn;}
    bool valid()const{return bottomUp<=2&&rightIn<=2&&shortening()<=2;}
    bool moved()const{return road||bottomUp||rightIn;}
    bool operator==(const LittleRampLayout&)const;
    bool canMove(Corner corner)const{
        return !road&&(corner!=Corner::BottomLeft||rightIn<2)&&(corner!=Corner::TopRight||bottomUp<2);
    }
    GridCell handle(Corner)const;
    std::optional<LittleRampLayout> destination(Corner,GridCell)const;

    // Draft keys stay with the original pieces. Native indices skip the
    // shortened ends of the right, bottom and two diagonal straights.
    struct Cut {unsigned first,length;};
    std::array<Cut,4> cuts()const{
        const auto n=shortening();
        return {{{8-n,n},{24-n,n},{29,bottomUp},{39-rightIn,rightIn}}};
    }
    unsigned count()const;
    bool active(unsigned piece)const;
    unsigned nativeIndex(unsigned piece)const;
    unsigned pieceAt(unsigned index)const;
    unsigned number(unsigned piece)const{return road?nativeIndex(piece)+1:piece+1;}
    unsigned next(unsigned s)const;
    unsigned previous(unsigned s)const;
};
inline constexpr int maximumRampSteps=4,maximumHillSteps=4,hillStepHeight=5;
// Ground contact is 0x1000 in wheel units. updateWorldPosition caps car Y at 1000.
inline constexpr int groundHeight=16,maximumHeight=1000;
inline constexpr int peakBank=19,bankStep=2;
inline constexpr int legacyHillOffset=maximumHillSteps*hillStepHeight;
int stockHeight(unsigned segment,unsigned sample);
bool elevationSegment(unsigned segment);
unsigned lastPoint(unsigned segment);
unsigned centrePoint(unsigned segment);
inline bool editableSegment(unsigned segment){
    return segment==takeoffSegment||segment==landingSegment||elevationSegment(segment);
}
struct LittleRampDraft {
    int takeoff{},landing{};
    // Offsets are exact multiples of 1/32 in editor units. Adjacent
    // pieces share one key at their join.
    using Point=std::pair<unsigned,unsigned>;
    std::map<Point,double> points;
    // Only the automatic samples that differ from ordinary interpolation.
    // They shape the road without creating extra orange pins.
    std::map<Point,double> samples;
    LittleRampLayout layout;
    // Generated cross slopes in lap order. Positive lifts the left edge.
    // Original banked pieces keep their own native profiles.
    using Bank=std::array<int,14>;
    std::map<unsigned,Bank> banks;
    std::pair<int,int> centreLimits(unsigned segment,unsigned sample)const;
    double clampOffset(unsigned segment,unsigned sample,double offset)const;
    TrackProfileMode profileMode()const{
        return !layout.moved()&&points.empty()&&samples.empty()?TrackProfileMode::Original:TrackProfileMode::Edited;
    }
    bool pinned(unsigned segment,unsigned sample)const;
    bool modified(unsigned segment)const;
    std::vector<double> profile(unsigned segment)const;
    double height(unsigned segment,unsigned sample)const;
    void setHeight(unsigned segment,unsigned sample,double height);
    void release(unsigned segment,unsigned sample);
    void reset(unsigned segment);
    LittleRampDraft forJumpTest()const;
    bool operator==(const LittleRampDraft& other)const{
        return layout==other.layout&&takeoff==other.takeoff&&landing==other.landing&&
               points==other.points&&samples==other.samples&&banks==other.banks;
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
    explicit LittleRampMap(const runtime::NativeMemory&,LittleRampLayout layout={});
    LittleRampLayout layout;
    std::vector<MapPiece> pieces;
    unsigned startLine{};
    std::optional<unsigned> at(int column,int row)const;
    std::array<ProfileEnd,2> profileEnds(unsigned segment)const;
};

enum class Gradient { Constant, Smooth };

// A single piece can be inspected anywhere. A range stays within one
// uninterrupted run of editable road, in either selection direction.
class ElevationStretch {
public:
    explicit ElevationStretch(unsigned segment,LittleRampLayout layout={}):layout_(layout),anchor_(segment),tip_(segment){}
    bool extend(unsigned segment);
    unsigned anchor()const{return anchor_;}
    unsigned tip()const{return tip_;}
    unsigned first()const{return order(anchor_)<order(tip_)?anchor_:tip_;}
    unsigned last()const{return order(anchor_)>order(tip_)?anchor_:tip_;}
    unsigned size()const{return order(last())-order(first())+1;}
    bool contains(unsigned s)const{return layout_.active(s)&&order(s)>=order(first())&&order(s)<=order(last());}
    unsigned pieceAt(unsigned i)const{return layout_.pieceAt((layout_.nativeIndex(first())+i)%layout_.count());}
    bool modified(const LittleRampDraft&)const;
    bool hasPins(const LittleRampDraft&)const;
    void unpinAll(LittleRampDraft&)const;
    void reset(LittleRampDraft&)const;
    void smooth(LittleRampDraft&)const;
    void flatten(LittleRampDraft&)const;
    // Absolute centre heights in driving order. Returns true if a bank
    // forced any intermediate height to the edge of its allowed range.
    bool applyGradient(LittleRampDraft&,double start,double end,Gradient)const;
    void shape(LittleRampDraft&,unsigned segment,unsigned point,double height)const;
    // Count sample intervals in driving order. Each join appears once,
    // even where adjoining pieces have different numbers of points.
    unsigned lastIndex()const{return distanceTo(last())+lastPoint(last());}
    bool reversed(const LittleRampMap&)const;
    std::array<ProfileEnd,2> profileEnds(const LittleRampMap&)const;
    unsigned segmentAt(const LittleRampMap&,unsigned column)const;
    LittleRampDraft::Point pointAt(const LittleRampMap&,unsigned index)const;
    unsigned indexOf(const LittleRampMap&,unsigned segment,unsigned point)const;
private:
    // The uninterrupted road begins after the landing and ends before
    // takeoff. The file's piece 44 / 1 boundary is an ordinary join.
    unsigned order(unsigned s)const{
        return (layout_.nativeIndex(s)+layout_.count()-layout_.nativeIndex(landingSegment)-1)%layout_.count();
    }
    unsigned distanceTo(unsigned segment)const;
    LittleRampDraft::Point atDistance(unsigned distance)const;
    LittleRampLayout layout_;
    unsigned anchor_,tip_;
};
// A retry replays the same short throttle run on a private Practice world.
struct SectionStart {
    runtime::NativeStartupData race;
    TrackProfileMode mode;
    unsigned ticks;
    void load(runtime::RaceScene&,const std::filesystem::path& recordings)const;
};
SectionStart prepareSectionStart(const std::filesystem::path& pack,const LittleRampDraft&,const ElevationStretch&);
// The draft contains layout and elevation adjustments. All geometry comes from the
// user's validated pack and is changed only in this direct Practice world.
runtime::NativeStartupData loadLittleRampDraft(const std::filesystem::path& pack,
                                              const std::filesystem::path& draft);
}
