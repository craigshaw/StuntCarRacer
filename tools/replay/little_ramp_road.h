#pragma once
#include "little_ramp_draft.h"

namespace scr::replay {
// Two editable runs meet the fixed grid straight and the jump. Each code
// represents one user gesture, including both halves of a native bend.
enum class RoadRun {ToJump,ToGrid};
struct RoadTile {
    GridCell cell;
    unsigned properties;
    unsigned step;
    unsigned id;
};
struct RoadPath {
    std::vector<RoadTile> tiles;
    GridCell cursor{},target{};
    unsigned heading{},exit{};
    bool joined()const{return cursor==target&&heading==exit;}
};
constexpr unsigned maxPieces=100;
// Stable keys encode a run, the piece's position, and its sample count.
// The original 44 keys remain available when restoring the original road.
// Local edits keep the original cross slopes where complete banked turns
// survive. Their height offsets use the same level datum as new pieces.
constexpr unsigned bankKey=pieceCount+2*maxPieces*4;
constexpr unsigned roadKeyLimit=bankKey+pieceCount;
constexpr unsigned gridLead=pieceCount+maxPieces*4;
enum RoadDetail : unsigned {
    ShapedLower=1,ShapedUpper=2,LowerBank=4,TopBank=8,RightBank=16,Drop=32
};
constexpr unsigned lowerDetails=ShapedLower|LowerBank,upperDetails=ShapedUpper|TopBank|RightBank|Drop;
struct CustomRoad {
    unsigned details{};
    unsigned dropStart{};
    std::array<std::string,2> codes;
    std::array<RoadPath,2> paths;
    std::vector<unsigned> order;
    std::array<unsigned,roadKeyLimit> indices;
};
std::string roadCodes(const LittleRampLayout&,RoadRun);
RoadPath traceRoad(const LittleRampLayout&,RoadRun,const std::string& codes);
std::optional<std::string> joinRoad(const LittleRampLayout&,RoadRun,const std::string& prefix);
LittleRampLayout roadLayout(LittleRampLayout base,const std::string& toJump,const std::string& toGrid,
                            std::optional<unsigned> details={});
// Retain the surrounding heights and seed the join before grading the new run.
LittleRampDraft prepareRoad(const LittleRampDraft&,RoadRun,const LittleRampLayout&,
                            const ElevationStretch* changed=nullptr);
LittleRampDraft replaceRoad(const LittleRampDraft&,RoadRun,const std::string& codes);
void restoreRoad(LittleRampDraft&);

// Offsets are relative to the piece under the mouse. A point edit fixes
// both joins, while an explicit move translates the whole selection.
struct RoadMove {
    GridCell offset;
    LittleRampLayout layout;
    RoadRun run;
    unsigned first,last;
};
std::vector<RoadMove> roadMoves(const LittleRampMap&,const ElevationStretch&);
LittleRampDraft moveRoad(const LittleRampDraft&,const LittleRampMap&,const RoadMove&);
// Other control points must remain on the route in the same lap order.
std::vector<RoadMove> pointMoves(const LittleRampMap&,const ElevationStretch&,unsigned grip,
                                 const std::vector<GridCell>& controls={});
LittleRampDraft reshapeStretch(const LittleRampDraft&,const LittleRampMap&,const ElevationStretch&,
                               const RoadMove&,std::optional<unsigned> grip={},
                               const std::vector<GridCell>& controls={});

// A stroke is independent of the draft until both ends can be joined.
void extendStroke(std::vector<GridCell>&,GridCell);
struct DrawnRoad {
    LittleRampDraft draft;
    ElevationStretch selection;
    int tolerance; // 0 for an exact match, otherwise the fit radius in squares.
};
DrawnRoad drawRoad(const LittleRampDraft&,const LittleRampMap&,std::vector<GridCell> stroke);

// Each join continues the stroke straight to an existing road square.
// The first is the current endpoint if valid, otherwise a suggested fit.
struct RoadJoin {
    GridCell cell;
    DrawnRoad road;
};
std::vector<RoadJoin> roadJoins(const LittleRampDraft&,const LittleRampMap&,const std::vector<GridCell>& stroke);
} // namespace scr::replay
