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
constexpr unsigned roadKeyLimit=pieceCount+2*maxPieces*4;
constexpr unsigned gridLead=pieceCount+maxPieces*4;
struct CustomRoad {
    std::array<std::string,2> codes;
    std::array<RoadPath,2> paths;
    std::vector<unsigned> order;
    std::array<unsigned,roadKeyLimit> indices;
};
std::string roadCodes(const LittleRampLayout&,RoadRun);
RoadPath traceRoad(const LittleRampLayout&,RoadRun,const std::string& codes);
std::optional<std::string> joinRoad(const LittleRampLayout&,RoadRun,const std::string& prefix);
LittleRampLayout roadLayout(LittleRampLayout base,const std::string& toJump,const std::string& toGrid);
// Retain the surrounding heights and seed the join before grading the new run.
LittleRampDraft prepareRoad(const LittleRampDraft&,RoadRun,const LittleRampLayout&);
LittleRampDraft replaceRoad(const LittleRampDraft&,RoadRun,const std::string& codes);
void restoreRoad(LittleRampDraft&);

// Each target is a translation of the selected cells, independent of
// which piece the user grabs or which way they selected the stretch.
struct RoadMove {
    GridCell offset;
    LittleRampLayout layout;
    RoadRun run;
    unsigned first,last;
};
std::vector<RoadMove> roadMoves(const LittleRampMap&,const ElevationStretch&);
LittleRampDraft moveRoad(const LittleRampDraft&,const LittleRampMap&,const RoadMove&);
} // namespace scr::replay
