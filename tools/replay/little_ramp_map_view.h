#pragma once
#include "little_ramp_road.h"
#include <string>
#include <windows.h>

namespace scr::replay {
class LittleRampMapView {
public:
    void draw(HDC,RECT bounds,const LittleRampMap&,const ElevationStretch*,unsigned selected,
              std::optional<unsigned> hover,std::optional<LittleRampDraft::Point> marker,
              const LittleRampMap* original=nullptr,std::optional<GridCell> pen={});
    void drawStroke(HDC,const std::vector<GridCell>&,std::optional<GridCell> hover,
                    bool preview,bool exact,bool invalid,bool finished=false)const;
    void drawControls(HDC,const std::vector<GridCell>&,std::optional<GridCell> hover,
                      std::optional<GridCell> moving)const;
    void drawJoins(HDC,const std::vector<RoadJoin>&,std::size_t active)const;
    void drawMoves(HDC,const LittleRampMap&,const ElevationStretch&,const std::vector<RoadMove>&,
                   GridCell grip,GridCell delta,bool invalid,bool whole)const;
    void drawEnds(HDC,const LittleRampMap&,const ElevationStretch&)const;
    void drawRoad(HDC,RECT,const LittleRampMap&,RoadRun,const RoadPath&,const RoadPath&);
    void drawCorners(HDC,LittleRampLayout,std::optional<Corner> hover)const;
    std::optional<Corner> cornerAt(LittleRampLayout,POINT)const;
    std::optional<GridCell> cellAt(POINT)const;
    std::optional<unsigned> hit(const LittleRampMap&,POINT)const;
private:
    RECT bounds_{};
    int cell_{};
};

std::wstring pieceName(const LittleRampMap&,unsigned segment);
std::wstring cellName(const MapPiece&);
std::wstring heightLabel(double height);
void drawElevation(HDC,RECT,const LittleRampMap&,const ElevationStretch&,const LittleRampDraft&,
                   unsigned segment,unsigned selected,HFONT labelFont);
LittleRampDraft::Point elevationPointAt(RECT,const LittleRampMap&,const ElevationStretch&,int x);
struct ElevationScale {
    static constexpr int initialExtent=20;
    int low{},high{};
    int yAt(RECT,double height)const;
    double heightAt(RECT,int y)const;
};
ElevationScale elevationScale(const LittleRampMap&,const ElevationStretch&);
} // namespace scr::replay
