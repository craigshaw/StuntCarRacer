#pragma once
#include "little_ramp_draft.h"
#include <string>
#include <windows.h>

namespace scr::replay {
class LittleRampMapView {
public:
    void draw(HDC,RECT bounds,const LittleRampMap&,const ElevationStretch&,unsigned selected,std::optional<unsigned> hover);
    std::optional<unsigned> hit(const LittleRampMap&,POINT)const;
private:
    RECT bounds_{};
    int cell_{};
};

std::wstring pieceName(const LittleRampMap&,unsigned segment);
std::wstring cellName(const MapPiece&);
void drawElevation(HDC,RECT,const LittleRampMap&,const ElevationStretch&,const LittleRampDraft&,
                   unsigned segment,unsigned selected,HFONT labelFont);
LittleRampDraft::Point elevationPointAt(RECT,const LittleRampMap&,const ElevationStretch&,int x);
int elevationOffsetAt(RECT,int y);
} // namespace scr::replay
