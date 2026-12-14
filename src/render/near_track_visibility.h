#pragma once
#include "render/near_track_geometry.h"
#include <array>
#include <cstdint>
#include <functional>
#include <vector>

namespace scr {
struct NearTrackPoint {int x{},y{};double inverseDepth{};RenderCameraRelative source{};};
struct NearTrackEdge {
    NearTrackPoint from{},to{},clippedFrom{},clippedTo{};
    bool present{};
    std::uint8_t clipFlags{}; // original packed pointer high byte
    std::uint16_t originQueueOffset{};
    std::uint8_t originEdge{};
    std::uint16_t storageBytes{}; // original line buffer use, excluding raster work
};
struct NearTrackQueueEntry {
    // Original offsets0/4/8/12/16/20/24: upperR/L,lowerR/L,
    // current verticalR/L,current road cross-edge.
    std::array<NearTrackEdge,7> edges{};
    std::uint8_t segment{},edgeColor{},processedFlags{},steeringFlags{};
};
struct NearTrackQueueState {
    std::vector<NearTrackQueueEntry> entries=std::vector<NearTrackQueueEntry>(48);
    std::array<bool,100> coveredSegments{};
    std::uint16_t offset{32},opponentOffset{0xffff};
    std::uint16_t lineBytes{};
    std::uint8_t opponentSegment{},opponentSubSegment{},previousOffset{};
    std::uint16_t minimumBoundaryDistance{};
    int horizontalPadding{},topPadding{},bottomPadding{};
    TrackRenderCapacity capacity{TrackRenderCapacity::Original};
};
// Edited profiles can retain every sample even in the original viewport.
// Grow scratch storage independently of the camera and clipping bounds.
inline bool expandedTrackStorage(const NearTrackQueueState& q){
    return q.horizontalPadding||q.topPadding||q.bottomPadding||q.capacity==TrackRenderCapacity::Detailed;
}
constexpr unsigned trackPresentationLineLimit(int padding,int top,int bottom,TrackRenderCapacity capacity=TrackRenderCapacity::Original){
    // Scanline storage grows with the exposed area. Leave headroom below the
    // word counter's maximum for the final admitted line and horizon.
    const auto scaled=std::uint64_t(0x2328)*unsigned(256+2*padding)*unsigned(128+top+bottom)/(256*128);
    return capacity==TrackRenderCapacity::Detailed||scaled>60000?60000:unsigned(scaled);
}
inline unsigned trackPresentationLineLimit(const NearTrackQueueState& q){
    return trackPresentationLineLimit(q.horizontalPadding,q.topPadding,q.bottomPadding,q.capacity);
}
inline unsigned trackPresentationQueueLimit(const NearTrackQueueState& q){
    return expandedTrackStorage(q)?unsigned((q.entries.size()-1)*32):0x5e0;
}
// Exact clipping metadata needed by queue admission and viewport closure.
// Edge pixels and scanline coverage remain the native renderer's concern.
NearTrackEdge makeNearTrackEdge(NearTrackPoint from,NearTrackPoint to,int horizontalPadding=0,int topPadding=0,int bottomPadding=0);
void seedNearTrackCutEdges(const NearTrackGeometryState&,const std::array<NearTrackCutEdge,4>&,NearTrackQueueState&);
// segmentRenderFlags is the generated cache header's high byte, not steering
// flags. The callback materializes an upper-indexed ground vertex at raw512.
void processNearTrackVisibility(NearTrackGeometryState&,std::uint8_t segmentRenderFlags,
    NearTrackQueueState&,const std::function<void(std::uint8_t)>& materializeLower);
// Original processTrackSegments for first=true; generateTrackEdgeLines after
// each coordinate carry otherwise. Mutates original flags and depth counters.
void appendNearTrackSegment(NearTrackGeometryState&,NearTrackQueueState&,bool first);

enum class NearTrackCommandKind : std::uint8_t {fill,line};
enum class NearTrackSurface : std::uint8_t {rightSide,leftSide,road,opponent};
struct NearTrackDrawCommand {
    NearTrackCommandKind kind{};
    NearTrackSurface surface{};
    std::uint8_t color{};
    std::uint16_t originQueueOffset{},firstQueueOffset{};
    std::vector<NearTrackEdge> edges;
    // Unmerged source strips for auxiliary depth only. The recovered painter
    // may merge many non-coplanar strips into one colour fill.
    std::vector<std::array<RenderCameraRelative,4>> depthPatches;
    // Segment ownership survives painter merging and distance simplification.
    // Ghost queries can recover full height samples without changing the fill.
    std::vector<std::uint8_t> depthSegments;
};
struct NearTrackDrawInputs {
    std::uint16_t minimumQueueOffset{};
    std::uint8_t renderingOrderMode{},raceStartTimer{},offRoadSideFlags{};
    std::uint16_t offsetFromRoadCenter{};
    std::uint8_t sideEdgeColor{},alternateSideColor{};
    bool previewColorOverride{};
};
enum class NearTrackPainterSlot : std::uint8_t {ahead,behind,occluded};
using NearTrackPainter=std::function<void(NearTrackPainterSlot,std::uint16_t,
    std::vector<NearTrackDrawCommand>&)>;
// Ordered original near painter operations. Fill boundaries may merge many
// strips; viewport boundary edges close the initial cut. No runtime CPU state.
std::vector<NearTrackDrawCommand> drawNearTrackQueue(const NearTrackQueueState&,const NearTrackDrawInputs&,
    const NearTrackPainter& painter={},std::uint16_t* lineBytes=nullptr);
} // namespace scr
