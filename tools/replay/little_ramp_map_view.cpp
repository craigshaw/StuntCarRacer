#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "little_ramp_map_view.h"
#include <algorithm>
#include <cmath>

namespace scr::replay {
namespace {
constexpr auto honey=RGB(255,186,96),teal=RGB(99,207,192),asphalt=RGB(23,34,43);
void rectangle(HDC dc,RECT rect,COLORREF colour){
    SetDCBrushColor(dc,colour);
    FillRect(dc,&rect,HBRUSH(GetStockObject(DC_BRUSH)));
}
void line(HDC dc,const std::vector<POINT>& points,int width,COLORREF colour){
    const auto pen=CreatePen(PS_SOLID,width,colour);
    const auto old=SelectObject(dc,pen);
    Polyline(dc,points.data(),int(points.size()));
    SelectObject(dc,old);DeleteObject(pen);
}
}

std::wstring cellName(const MapPiece& piece){
    return std::wstring(1,wchar_t(L'A'+piece.column))+std::to_wstring(piece.row+1);
}
std::wstring pieceName(const LittleRampMap& map,unsigned segment){
    if(segment==takeoffSegment)return L"Takeoff";
    if(segment==landingSegment)return L"Landing";
    if(segment==gapSegment)return L"Jump gap";
    if(segment==map.startLine)return L"Start / finish";
    const auto& piece=map.pieces.at(segment);
    if(piece.bend)return piece.banked?L"Banked bend":L"Bend";
    if(piece.banked)return L"Banked straight";
    if(piece.profile.front()<piece.profile.back())return L"Uphill";
    if(piece.profile.front()>piece.profile.back())return L"Downhill";
    return L"Straight";
}
std::optional<unsigned> LittleRampMapView::hit(const LittleRampMap& map,POINT p)const{
    if(!cell_||!PtInRect(&bounds_,p))return std::nullopt;
    return map.at((p.x-bounds_.left)/cell_,(p.y-bounds_.top)/cell_);
}
void LittleRampMapView::draw(HDC dc,RECT bounds,const LittleRampMap& map,unsigned selected,std::optional<unsigned> hover){
    bounds_=bounds;
    cell_=(bounds.right-bounds.left)/16;
    if(cell_<=0)return;
    const auto tile=[&](const MapPiece& piece){
        const LONG x=bounds.left+piece.column*cell_,y=bounds.top+piece.row*cell_;
        return RECT{x,y,x+cell_,y+cell_};
    };
    rectangle(dc,bounds,asphalt);
    for(unsigned i=0;i<map.pieces.size();++i){
        const auto background=i==selected?RGB(141,76,38):i==hover?RGB(71,93,109):
            editableSegment(i)?RGB(35,91,89):RGB(38,53,66);
        rectangle(dc,tile(map.pieces[i]),background);
    }
    for(int i=0;i<=16;++i){
        const auto colour=i%4==0?RGB(60,78,90):RGB(39,54,66);
        const LONG x=bounds.left+i*cell_,y=bounds.top+i*cell_;
        rectangle(dc,{x,bounds.top,x+1,bounds.bottom+1},colour);
        rectangle(dc,{bounds.left,y,bounds.right+1,y+1},colour);
    }
    // The detailed centre line follows the native bends and diagonals.
    const int width=std::max(5,cell_*2/5);
    for(unsigned i=0;i<map.pieces.size();++i){
        const auto& piece=map.pieces[i];
        const auto colour=i==selected?honey:editableSegment(i)?teal:RGB(197,213,221);
        std::vector<POINT> path;
        for(const auto& sample:piece.samples){
            path.push_back({bounds.left+std::lround(sample.x*cell_),bounds.top+std::lround(sample.y*cell_)});
        }
        if(i==gapSegment){
            for(unsigned j=0;j+1<path.size();j+=3)line(dc,{path[j],path[j+1]},2,colour);
            continue;
        }
        line(dc,path,width,colour);
    }
    for(unsigned i=0;i<map.pieces.size();++i){
        const auto rect=tile(map.pieces[i]);
        const LONG x=rect.left+cell_/2,y=rect.top+cell_/2;
        if(i==map.startLine){
            const int square=std::max(2,width/3);
            for(int col=0;col<2;++col)for(int row=0;row<4;++row){
                const LONG left=x+(col-1)*square,top=y+(row-2)*square;
                rectangle(dc,{left,top,left+square,top+square},(row+col)%2?RGB(250,250,250):asphalt);
            }
        }else if(i!=gapSegment){
            const int radius=std::max(1,width/6);
            rectangle(dc,{x-radius,y-radius,x+radius+1,y+radius+1},asphalt);
        }
        if(i==selected||i==hover){
            auto frame=rect;
            SetDCBrushColor(dc,i==selected?honey:RGB(243,245,247));
            FrameRect(dc,&frame,HBRUSH(GetStockObject(DC_BRUSH)));
            InflateRect(&frame,-1,-1);
            FrameRect(dc,&frame,HBRUSH(GetStockObject(DC_BRUSH)));
        }
    }
}

void drawElevation(HDC dc,RECT rect,const MapPiece& piece){
    rectangle(dc,rect,RGB(16,23,30));
    if(piece.profile.empty())return;
    const auto limits=std::minmax_element(piece.profile.begin(),piece.profile.end());
    // Leave room for the maximum landing rise (90) without rescaling on each edit.
    const double floor=std::max(0.0,*limits.first-10);
    const double range=std::max(110.0,*limits.second-floor+8);
    const LONG left=rect.left+9,right=rect.right-9,base=rect.bottom-4;
    std::vector<POINT> points;
    for(unsigned i=0;i<piece.profile.size();++i){
        const LONG x=left+MulDiv(right-left,int(i),int(piece.profile.size()-1));
        const LONG y=base-std::lround((base-rect.top-3)*(piece.profile[i]-floor)/range);
        points.push_back({x,y});
    }
    points.push_back({right,base});points.push_back({left,base});
    const auto oldBrush=SelectObject(dc,GetStockObject(DC_BRUSH));
    const auto oldPen=SelectObject(dc,GetStockObject(NULL_PEN));
    SetDCBrushColor(dc,RGB(112,66,45));
    Polygon(dc,points.data(),int(points.size()));
    SelectObject(dc,oldBrush);SelectObject(dc,oldPen);
    points.resize(points.size()-2);
    line(dc,points,2,honey);
}
} // namespace scr::replay
