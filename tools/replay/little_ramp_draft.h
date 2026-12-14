#pragma once
#include "assets/native_startup.h"
#include "track/track_sampling.h"
#include <array>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace scr::runtime {class NativeTrackPreview;}

namespace scr::replay {
inline constexpr unsigned jumpApproachSegment=31,takeoffSegment=33,gapSegment=34,landingSegment=35;
inline constexpr unsigned pieceCount=44;
constexpr unsigned nextPiece(unsigned s){return (s+1)%pieceCount;}
constexpr unsigned previousPiece(unsigned s){return (s+pieceCount-1)%pieceCount;}
// Draft keys stay with the original pieces. The native race uses consecutive
// indices, omitting P11, D16 and C12 when the bottom straight moves up.
struct LittleRampLayout {
    bool moved{};
    static constexpr std::array<unsigned,3> omitted{7,23,29};
    unsigned count()const{return moved?pieceCount-unsigned(omitted.size()):pieceCount;}
    bool active(unsigned piece)const{
        if(moved)for(auto skip:omitted)if(piece==skip)return false;
        return piece<pieceCount;
    }
    unsigned nativeIndex(unsigned piece)const{
        auto index=piece;
        if(moved)for(auto skip:omitted)if(piece>skip)--index;
        return index;
    }
    unsigned pieceAt(unsigned index)const{
        if(moved)for(auto skip:omitted)if(index>=skip)++index;
        return index;
    }
    unsigned next(unsigned s)const{
        do{s=nextPiece(s);}while(!active(s));
        return s;
    }
    unsigned previous(unsigned s)const{
        do{s=previousPiece(s);}while(!active(s));
        return s;
    }
};
inline constexpr int maximumRampSteps=4,maximumHillSteps=4,hillStepHeight=5;
// Ground contact is 0x1000 in wheel units. updateWorldPosition caps car Y at 1000.
inline constexpr int groundHeight=16,maximumHeight=1000;
inline constexpr int legacyHillOffset=maximumHillSteps*hillStepHeight;
int stockHeight(unsigned segment,unsigned sample);
std::pair<int,int> centreLimits(unsigned segment,unsigned sample);
double clampOffset(unsigned segment,unsigned sample,double offset);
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
    TrackProfileMode profileMode()const{
        return !layout.moved&&points.empty()&&samples.empty()?TrackProfileMode::Original:TrackProfileMode::Edited;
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
        return layout.moved==other.layout.moved&&takeoff==other.takeoff&&landing==other.landing&&
               points==other.points&&samples==other.samples;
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
// The draft contains only elevation adjustments. All geometry comes from the
// user's validated pack and is changed only in this direct Practice world.
runtime::NativeStartupData loadLittleRampDraft(const std::filesystem::path& pack,
                                              const std::filesystem::path& draft);
}
