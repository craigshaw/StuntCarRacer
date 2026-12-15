#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "little_ramp_map_view.h"
#include <algorithm>
#include <cmath>
#include <sstream>

namespace scr::replay {
namespace {
constexpr auto honey=RGB(255,186,96),teal=RGB(99,207,192),asphalt=RGB(23,34,43);
constexpr auto green=RGB(145,245,149);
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
// A crest can sit above both ends even on a net descent. Give the
// larger interior feature priority over the overall grade on the map.
double excursion(const MapPiece& piece){
    const auto& p=piece.profile;
    const auto limits=std::minmax_element(p.begin(),p.end());
    const auto up=*limits.second-std::max(p.front(),p.back());
    const auto down=std::min(p.front(),p.back())-*limits.first;
    return up>=down?up:-down;
}
constexpr int graphInset=9;
constexpr int graphPadding=8;
}

std::wstring cellName(const MapPiece& piece){
    return std::wstring(1,wchar_t(L'A'+piece.column))+std::to_wstring(piece.row+1);
}
std::wstring heightLabel(double height){
    std::wostringstream label;
    label.precision(8);
    label<<height;
    return label.str();
}
std::wstring pieceName(const LittleRampMap& map,unsigned segment){
    if(segment==takeoffSegment)return L"Takeoff";
    if(segment==landingSegment)return L"Landing";
    if(segment==gapSegment)return L"Jump gap";
    const auto& piece=map.pieces.at(segment);
    if(segment==map.startLine)return L"Start / finish";
    if(piece.bend)return piece.banked?L"Banked bend":L"Bend";
    if(piece.banked)return L"Banked straight";
    if(elevationSegment(segment)){
        const auto feature=excursion(piece);
        if(feature>0)return L"Hill";
        if(feature<0)return L"Dip";
    }
    if(piece.profile.front()<piece.profile.back())return L"Uphill";
    if(piece.profile.front()>piece.profile.back())return L"Downhill";
    return L"Straight";
}
std::optional<GridCell> LittleRampMapView::cellAt(POINT p)const{
    if(!cell_||!PtInRect(&bounds_,p))return {};
    return GridCell{int(p.x-bounds_.left)/cell_,int(p.y-bounds_.top)/cell_};
}
std::optional<unsigned> LittleRampMapView::hit(const LittleRampMap& map,POINT p)const{
    const auto cell=cellAt(p);
    return cell?map.at(cell->column,cell->row):std::nullopt;
}
std::optional<Corner> LittleRampMapView::cornerAt(LittleRampLayout layout,POINT p)const{
    const auto cell=cellAt(p);
    if(cell)for(auto corner:corners){
        const auto handle=layout.handle(corner);
        if(cell->column==handle.column&&cell->row==handle.row&&layout.canMove(corner))return corner;
    }
    return {};
}
void LittleRampMapView::drawRoad(HDC dc,RECT bounds,const LittleRampMap& map,RoadRun run,
                                 const RoadPath& placed,const RoadPath& suggestion){
    bounds_=bounds;
    cell_=(bounds.right-bounds.left)/16;
    rectangle(dc,bounds,asphalt);
    const auto tile=[&](GridCell c){
        const LONG x=bounds.left+c.column*cell_,y=bounds.top+c.row*cell_;
        return RECT{x,y,x+cell_,y+cell_};
    };
    const auto centre=[&](GridCell c){
        const auto r=tile(c);
        return POINT{r.left+cell_/2,r.top+cell_/2};
    };
    const auto drawPiece=[&](const MapPiece& piece,COLORREF colour){
        std::vector<POINT> points;
        for(auto p:piece.samples)points.push_back({bounds.left+std::lround(p.x*cell_),bounds.top+std::lround(p.y*cell_)});
        line(dc,points,std::max(3,cell_/3),colour);
    };
    for(unsigned i=0;i<suggestion.tiles.size();++i)
        rectangle(dc,tile(suggestion.tiles[i].cell),i<placed.tiles.size()?RGB(92,65,41):RGB(31,74,76));
    for(int i=0;i<=16;++i){
        const auto colour=i%4?RGB(39,54,66):RGB(60,78,90);
        const LONG x=bounds.left+i*cell_,y=bounds.top+i*cell_;
        rectangle(dc,{x,bounds.top,x+1,bounds.bottom+1},colour);
        rectangle(dc,{bounds.left,y,bounds.right+1,y+1},colour);
    }
    const auto& layout=map.layout;
    const bool lower=run==RoadRun::ToJump;
    // Keep the opposite run and both fixed ends visible. A pending road
    // without a join is just a sketch and has no native geometry yet.
    const auto lead=layout.previous(16);
    const auto end=lower?16u:36u;
    for(auto s=lower?31u:lead;;s=layout.next(s)){
        if(s!=gapSegment)drawPiece(map.pieces[s],RGB(140,159,173));
        if(s==end)break;
    }
    if(suggestion.joined()){
        auto s=layout.next(end);
        for(unsigned i=0;i<suggestion.tiles.size();++i,s=layout.next(s))
            drawPiece(map.pieces[s],i<placed.tiles.size()?honey:teal);
    }else{
        const auto from=map.pieces[end].samples.back();
        std::vector<POINT> points{{bounds.left+std::lround(from.x*cell_),bounds.top+std::lround(from.y*cell_)}};
        for(auto t:placed.tiles)points.push_back(centre(t.cell));
        points.push_back(centre(placed.cursor));
        line(dc,points,std::max(3,cell_/3),honey);
    }
    const auto frame=[&](GridCell cell,COLORREF colour){
        RECT r=tile(cell);
        SetDCBrushColor(dc,colour);
        for(int i=0;i<2;++i){
            FrameRect(dc,&r,HBRUSH(GetStockObject(DC_BRUSH)));
            InflateRect(&r,-1,-1);
        }
    };
    frame(placed.target,teal);
    frame(placed.cursor,RGB(255,255,255));
}
void LittleRampMapView::drawCorners(HDC dc,LittleRampLayout layout,std::optional<Corner> hover)const{
    const auto centre=[&](GridCell cell){
        return POINT{bounds_.left+cell.column*cell_+cell_/2,bounds_.top+cell.row*cell_+cell_/2};
    };
    const int r=(cell_-3)/2;
    if(r<4)return;
    // A destination can lie over the road being moved. Outline it on top
    // of the road, leaving the current alignment visible through the middle.
    if(hover){
        for(unsigned up=0;up<=2;++up)for(unsigned left=0;left<=2-up;++left){
            const LittleRampLayout candidate{up,left};
            const auto cell=candidate.handle(*hover);
            if(candidate==layout||!(layout.destination(*hover,cell)==candidate))continue;
            const auto [x,y]=centre(cell);
            const std::vector<POINT> box{{x-r,y-r},{x+r,y-r},{x+r,y+r},{x-r,y+r},{x-r,y-r}};
            line(dc,box,4,asphalt);
            line(dc,box,2,honey);
            rectangle(dc,{x-2,y-2,x+3,y+3},honey);
        }
    }
    // Only the empty square outside each bend starts a layout gesture.
    for(auto corner:corners){
        if(!layout.canMove(corner))continue;
        const auto [x,y]=centre(layout.handle(corner));
        rectangle(dc,{x-r,y-r,x+r+1,y+r+1},hover==corner?RGB(255,247,213):honey);
        const int a=r-2;
        if(corner==Corner::BottomRight){
            line(dc,{{x-a,y},{x+a+1,y}},2,asphalt);
            line(dc,{{x,y-a},{x,y+a+1}},2,asphalt);
        }else{
            line(dc,{{x-a,y+a},{x+a,y-a}},2,asphalt);
            line(dc,{{x-a,y},{x-a,y+a},{x,y+a}},2,asphalt);
            line(dc,{{x,y-a},{x+a,y-a},{x+a,y}},2,asphalt);
        }
    }
}
void LittleRampMapView::draw(HDC dc,RECT bounds,const LittleRampMap& map,const ElevationStretch* stretch,
                             unsigned selected,std::optional<unsigned> hover,std::optional<LittleRampDraft::Point> marker,
                             const LittleRampMap* original,std::optional<GridCell> pen){
    bounds_=bounds;
    cell_=(bounds.right-bounds.left)/16;
    if(cell_<=0)return;
    const auto tile=[&](const MapPiece& piece){
        const LONG x=bounds.left+piece.column*cell_,y=bounds.top+piece.row*cell_;
        return RECT{x,y,x+cell_,y+cell_};
    };
    // Split the fitted road at the pen. On rounded turns the closest
    // fitted cell can be a square or two away from the painted one.
    std::optional<ElevationStretch> suggestion;
    if(pen&&stretch&&stretch->size()>1){
        const bool forward=stretch->anchor()==stretch->first();
        const auto piece=[&](unsigned i){return stretch->pieceAt(forward?i:stretch->size()-1-i);};
        unsigned nearest=0;
        int distance=16*16*2;
        for(unsigned i=0;i+1<stretch->size();++i){
            const auto& p=map.pieces[piece(i)];
            const int dx=p.column-pen->column,dy=p.row-pen->row;
            if(dx*dx+dy*dy<distance){distance=dx*dx+dy*dy;nearest=i;}
        }
        suggestion.emplace(stretch->tip(),map.layout);
        suggestion->extend(piece(nearest+1));
    }
    rectangle(dc,bounds,asphalt);
    for(unsigned n=0;n<map.layout.count();++n){
        const auto i=map.layout.pieceAt(n);
        const auto background=suggestion&&suggestion->contains(i)?RGB(37,74,51):
            i==selected?RGB(141,76,38):stretch&&stretch->contains(i)?RGB(93,63,40):i==hover?RGB(71,93,109):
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
    const auto screenPoint=[&](const MapSample& sample){
        return POINT{bounds.left+std::lround(sample.x*cell_),bounds.top+std::lround(sample.y*cell_)};
    };
    const int width=std::max(5,cell_*2/5);
    if(original)for(unsigned n=0;n<original->layout.count();++n){
        std::vector<POINT> path;
        for(auto sample:original->pieces[original->layout.pieceAt(n)].samples)path.push_back(screenPoint(sample));
        line(dc,path,std::max(2,width/2),RGB(96,112,124));
    }
    for(unsigned n=0;n<map.layout.count();++n){
        const auto i=map.layout.pieceAt(n);
        const auto& piece=map.pieces[i];
        const auto colour=suggestion&&suggestion->contains(i)?green:
            stretch&&stretch->contains(i)?honey:editableSegment(i)?teal:RGB(197,213,221);
        std::vector<POINT> path;
        for(const auto& sample:piece.samples)path.push_back(screenPoint(sample));
        if(i==gapSegment){
            for(unsigned j=0;j+1<path.size();j+=3)line(dc,{path[j],path[j+1]},2,colour);
            continue;
        }
        line(dc,path,width,colour);
    }
    for(unsigned n=0;n<map.layout.count();++n){
        const auto i=map.layout.pieceAt(n);
        // Leave cell centres clear for the stroke and joins in Draw road.
        if(selected==roadKeyLimit&&i!=map.startLine)continue;
        const auto rect=tile(map.pieces[i]);
        const LONG x=rect.left+cell_/2,y=rect.top+cell_/2;
        const auto& piece=map.pieces[i];
        double rise=0;
        if(i!=map.startLine&&elevationSegment(i)){
            rise=excursion(piece);
            if(!rise)rise=piece.profile.back()-piece.profile.front();
        }
        if(rise){
            const int direction=rise>0?1:-1;
            const int radius=std::max(3,cell_/5);
            line(dc,{{x-radius,y+direction*radius/2},{x,y-direction*radius/2},
                     {x+radius,y+direction*radius/2}},3,asphalt);
        }else if(i==map.startLine){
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
    if(marker){
        const auto [segment,sample]=*marker;
        const auto pos=screenPoint(map.pieces.at(segment).samples.at(sample));
        const int radius=std::clamp(cell_/4,4,7);
        const auto oldBrush=SelectObject(dc,GetStockObject(DC_BRUSH));
        const auto oldPen=SelectObject(dc,GetStockObject(NULL_PEN));
        const auto dot=[&](int r,COLORREF colour){
            SetDCBrushColor(dc,colour);
            Ellipse(dc,pos.x-r,pos.y-r,pos.x+r+1,pos.y+r+1);
        };
        dot(radius+2,asphalt);
        dot(radius,RGB(255,255,255));
        SelectObject(dc,oldBrush);SelectObject(dc,oldPen);
    }
}

void LittleRampMapView::drawStroke(HDC dc,const std::vector<GridCell>& stroke,std::optional<GridCell> hover,
                                   bool preview,bool exact,bool invalid,bool finished)const{
    const auto frame=[&](GridCell c,COLORREF colour,int width){
        const auto x=bounds_.left+c.column*cell_,y=bounds_.top+c.row*cell_;
        RECT r{x+1,y+1,x+cell_,y+cell_};
        SetDCBrushColor(dc,colour);
        for(int n=0;n<width;++n){
            FrameRect(dc,&r,HBRUSH(GetStockObject(DC_BRUSH)));
            InflateRect(&r,-1,-1);
        }
    };
    const auto colour=invalid?RGB(255,118,105):honey;
    std::vector<POINT> path;
    for(auto cell:stroke){
        const LONG x=bounds_.left+cell.column*cell_+cell_/2,y=bounds_.top+cell.row*cell_+cell_/2;
        if(!preview){
            frame(cell,colour,1);
            path.push_back({x,y});
        }else if(!exact){
            rectangle(dc,{x-3,y-3,x+4,y+4},asphalt);
            rectangle(dc,{x-2,y-2,x+3,y+3},RGB(164,223,255));
        }
    }
    if(path.size()>1){
        line(dc,path,std::max(6,cell_/3+4),asphalt);
        line(dc,path,std::max(3,cell_/3),colour);
    }
    if(!finished&&!stroke.empty()){
        frame(stroke.front(),honey,3);
        frame(stroke.back(),invalid?colour:RGB(255,255,255),3);
    }
    if(hover&&!preview)frame(*hover,RGB(255,255,255),2);
}
void LittleRampMapView::drawControls(HDC dc,const std::vector<GridCell>& points,std::optional<GridCell> hover,
                                     std::optional<GridCell> moving)const{
    const auto brush=SelectObject(dc,GetStockObject(DC_BRUSH));
    const auto pen=SelectObject(dc,GetStockObject(NULL_PEN));
    const auto mark=[&](GridCell c,bool add){
        const int x=bounds_.left+c.column*cell_+cell_/2,y=bounds_.top+c.row*cell_+cell_/2;
        const int r=std::clamp(cell_/4,4,8);
        const auto circle=[&](int radius,COLORREF colour){
            SetDCBrushColor(dc,colour);
            Ellipse(dc,x-radius,y-radius,x+radius+1,y+radius+1);
        };
        circle(r+2,asphalt);
        circle(r,c==hover?RGB(164,223,255):RGB(255,255,255));
        if(add){
            rectangle(dc,{x-r+2,y-1,x+r-1,y+2},asphalt);
            rectangle(dc,{x-1,y-r+2,x+2,y+r-1},asphalt);
        }
    };
    for(auto c:points)if(!(c==moving))mark(c,false);
    if(hover&&std::find(points.begin(),points.end(),*hover)==points.end())mark(*hover,true);
    SelectObject(dc,pen);SelectObject(dc,brush);
}
void LittleRampMapView::drawJoins(HDC dc,const std::vector<RoadJoin>& joins,std::size_t active)const{
    const auto brush=SelectObject(dc,GetStockObject(DC_BRUSH));
    const auto pen=SelectObject(dc,GetStockObject(NULL_PEN));
    for(std::size_t i=0;i<joins.size();++i){
        const auto cell=joins[i].cell;
        const auto x=bounds_.left+cell.column*cell_+cell_/2,y=bounds_.top+cell.row*cell_+cell_/2;
        const auto dot=[&](int r,COLORREF colour){
            SetDCBrushColor(dc,colour);
            Ellipse(dc,x-r,y-r,x+r+1,y+r+1);
        };
        const int r=std::clamp(cell_/6,3,7);
        if(i==active){
            dot(r+5,asphalt);
            dot(r+3,green);
        }
        dot(r+(cell_>=24?2:1),asphalt);
        dot(r,green);
    }
    SelectObject(dc,pen);SelectObject(dc,brush);
}
void LittleRampMapView::drawEnds(HDC dc,const LittleRampMap& map,const ElevationStretch& stretch)const{
    if(stretch.size()<3)return;
    const int r=std::clamp(cell_/4,4,7);
    for(auto s:{stretch.first(),stretch.last()}){
        const auto& piece=map.pieces[s];
        const auto x=bounds_.left+piece.column*cell_+cell_/2,y=bounds_.top+piece.row*cell_+cell_/2;
        rectangle(dc,{x-r-2,y-r-2,x+r+3,y+r+3},asphalt);
        rectangle(dc,{x-r,y-r,x+r+1,y+r+1},honey);
        rectangle(dc,{x-r+2,y-r+2,x+r-1,y+r-1},asphalt);
    }
}
void LittleRampMapView::drawMoves(HDC dc,const LittleRampMap& original,const ElevationStretch& stretch,
                                  const std::vector<RoadMove>& moves,GridCell grip,GridCell delta,bool invalid,bool whole)const{
    const auto centre=[&](GridCell offset){
        return POINT{bounds_.left+(grip.column+offset.column)*cell_+cell_/2,
                     bounds_.top+(grip.row+offset.row)*cell_+cell_/2};
    };
    if(!whole)drawEnds(dc,original,stretch);
    if(invalid&&whole){
        const int saved=SaveDC(dc);
        IntersectClipRect(dc,bounds_.left,bounds_.top,bounds_.right,bounds_.bottom);
        for(unsigned i=0;i<stretch.size();++i){
            std::vector<POINT> path;
            for(auto p:original.pieces[stretch.pieceAt(i)].samples)
                path.push_back({bounds_.left+std::lround((p.x+delta.column)*cell_),
                                bounds_.top+std::lround((p.y+delta.row)*cell_)});
            line(dc,path,std::max(4,cell_/3),RGB(255,100,92));
        }
        RestoreDC(dc,saved);
    }
    const auto brush=SelectObject(dc,GetStockObject(DC_BRUSH));
    const auto pen=SelectObject(dc,GetStockObject(NULL_PEN));
    const auto dot=[&](GridCell offset,int radius,COLORREF colour){
        const auto [x,y]=centre(offset);
        SetDCBrushColor(dc,asphalt);
        Ellipse(dc,x-radius-1,y-radius-1,x+radius+2,y+radius+2);
        SetDCBrushColor(dc,colour);
        Ellipse(dc,x-radius,y-radius,x+radius+1,y+radius+1);
    };
    for(const auto& move:moves)
        dot(move.offset,std::clamp(cell_/7,2,4),RGB(164,223,255));
    if(!moves.empty()){
        if(!(delta==GridCell{}))dot({},3,RGB(164,223,255));
        dot(invalid?GridCell{}:delta,std::clamp(cell_/4,4,7),RGB(255,255,255));
        if(invalid&&!whole)dot(delta,std::clamp(cell_/4,4,7),RGB(255,100,92));
    }
    SelectObject(dc,pen);SelectObject(dc,brush);
}

LittleRampDraft::Point elevationPointAt(RECT rect,const LittleRampMap& map,const ElevationStretch& stretch,int x){
    const auto segment=stretch.first();
    const auto& piece=map.pieces.at(segment);
    const bool editable=elevationSegment(segment);
    const auto last=editable?int(stretch.lastIndex()):int(piece.profile.size())-1;
    const int index=MulDiv(x-rect.left-graphInset,last,rect.right-rect.left-2*graphInset);
    const auto point=unsigned(std::clamp(index,0,last));
    if(editable)return stretch.pointAt(map,point);
    // The landing profile omits the gap sample before its lip.
    return {segment,piece.graphIndex(point)+(segment==landingSegment?1u:0u)};
}
ElevationScale elevationScale(const LittleRampMap& map,const ElevationStretch& stretch){
    if(!elevationSegment(stretch.first()))return {};
    // Keep one vertical scale through changes of stock grade and banking.
    const int base=stockHeight(stretch.first(),0),extent=ElevationScale::initialExtent;
    ElevationScale scale{base-extent,base+extent};
    for(unsigned i=0;i<stretch.size();++i){
        const auto s=stretch.pieceAt(i);
        for(auto h:map.pieces[s].profile){
            scale.low=std::min(scale.low,int(std::floor(h)));
            scale.high=std::max(scale.high,int(std::ceil(h)));
        }
    }
    // Leave some headroom once the road outgrows the fine-editing view.
    const int margin=std::max(4,(scale.high-scale.low)/10);
    if(scale.high>base+extent)scale.high+=margin;
    if(scale.low<base-extent)scale.low-=margin;
    return scale;
}
int ElevationScale::yAt(RECT rect,double height)const{
    return rect.top+graphPadding+MulDiv(int((high-height)*32),rect.bottom-rect.top-2*graphPadding,(high-low)*32);
}
double ElevationScale::heightAt(RECT rect,int y)const{
    const int top=rect.top+graphPadding,bottom=rect.bottom-graphPadding;
    const double linear=high-MulDiv(y-top,(high-low)*32,bottom-top)/32.0;
    // Mouse capture lets a single pull reach the full road height range.
    // Keep the normal resolution inside the graph, accelerating outside it.
    const int beyond=std::clamp(std::clamp(y,top,bottom)-y,-320,320);
    return linear+beyond*std::abs(beyond)/80;
}

void drawElevation(HDC dc,RECT rect,const LittleRampMap& map,const ElevationStretch& stretch,
                   const LittleRampDraft& draft,unsigned segment,unsigned selected,HFONT labelFont){
    rectangle(dc,rect,RGB(16,23,30));
    const auto& piece=map.pieces[segment];
    if(piece.profile.empty())return;
    const bool editable=elevationSegment(segment);
    const auto limits=std::minmax_element(piece.profile.begin(),piece.profile.end());
    // Leave room for the maximum landing rise (90) without rescaling on each edit.
    const double floor=std::max(0.0,*limits.first-10);
    const double range=std::max(110.0,*limits.second-floor+8);
    const LONG left=rect.left+graphInset,right=rect.right-graphInset,base=rect.bottom-4;
    const auto scale=elevationScale(map,stretch);
    const auto last=editable?stretch.lastIndex():unsigned(piece.profile.size()-1);
    const auto graphX=[&](unsigned index){return left+MulDiv(right-left,int(index),int(last));};
    const bool reversed=stretch.reversed(map);
    if(stretch.size()>1){
        const auto old=SelectObject(dc,labelFont);
        SetBkMode(dc,TRANSPARENT);
        const bool showHeights=graphX(8)-left>=64;
        unsigned start=0;
        for(unsigned column=0;column<stretch.size();++column){
            const auto part=stretch.segmentAt(map,column);
            const auto a=graphX(start),b=graphX(start+lastPoint(part));
            const bool active=part==segment;
            RECT label{a,rect.top-23,b,rect.top-2};
            rectangle(dc,label,active?RGB(85,57,37):RGB(35,47,58));
            if(active)rectangle(dc,{a,rect.top,b,base},RGB(32,33,34));
            auto name=(b-a<28?L"":L"#")+std::to_wstring(map.layout.number(part));
            if(b-a>=110)name+=L"  "+cellName(map.pieces[part]);
            SetTextColor(dc,active?honey:RGB(205,220,228));
            DrawTextW(dc,name.c_str(),-1,&label,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
            if(column&&showHeights){
                const auto [s,p]=stretch.pointAt(map,start);
                const auto height=heightLabel(map.pieces[s].profile[p]);
                const int half=height.size()>4?34:18;
                if(half==18||graphX(8)-left>=150){
                    RECT value{a-half,label.top,a+half,label.bottom};
                    rectangle(dc,value,asphalt);
                    SetTextColor(dc,teal);
                    DrawTextW(dc,height.c_str(),-1,&value,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
                }
            }
            start+=lastPoint(part);
        }
        SelectObject(dc,old);
    }
    if(editable){
        int spacing=hillStepHeight;
        while(scale.high-scale.low>spacing*10)spacing*=2;
        const int origin=stockHeight(stretch.first(),0);
        for(int i=(scale.low-origin)/spacing*spacing;i<=scale.high-origin;i+=spacing){
            const LONG y=scale.yAt(rect,origin+i);
            rectangle(dc,{left,y,right,y+1},i?RGB(33,45,54):RGB(80,99,111));
        }
    }
    std::vector<POINT> points;
    for(unsigned column=0;column<stretch.size();++column){
        const auto part=stretch.segmentAt(map,column);
        const auto& road=map.pieces[part];
        // The preceding column already emitted our first sample.
        for(unsigned i=column?1:0;i<road.profile.size();++i){
            const auto sample=reversed?unsigned(road.profile.size()-1)-i:i;
            const LONG y=editable?scale.yAt(rect,road.profile[sample])
                                :base-std::lround((base-rect.top-3)*(road.profile[sample]-floor)/range);
            points.push_back({graphX(unsigned(points.size())),y});
        }
    }
    points.push_back({points.back().x,base});
    points.push_back({points.front().x,base});
    const auto oldBrush=SelectObject(dc,GetStockObject(DC_BRUSH));
    const auto oldPen=SelectObject(dc,GetStockObject(NULL_PEN));
    SetDCBrushColor(dc,RGB(112,66,45));
    Polygon(dc,points.data(),int(points.size()));
    SelectObject(dc,oldBrush);SelectObject(dc,oldPen);
    points.resize(points.size()-2);
    const auto activeIndex=editable?stretch.indexOf(map,segment,selected):0;
    if(editable){
        for(unsigned i=1;i<stretch.size();++i){
            const auto x=graphX(stretch.indexOf(map,stretch.pieceAt(i),0));
            rectangle(dc,{x,rect.top,x+1,rect.bottom-2},RGB(71,139,135));
        }
        const auto x=points.at(activeIndex).x;
        rectangle(dc,{x,rect.top+2,x+1,rect.bottom-2},RGB(221,151,90));
    }
    line(dc,points,2,honey);
    if(editable){
        const bool dense=right-left<LONG(last*13),crowded=right-left<LONG(last*7);
        const auto handle=[&](unsigned i){
            const auto [x,y]=points[i];
            const auto [part,sample]=stretch.pointAt(map,i);
            const bool join=sample==0||sample==lastPoint(part);
            const bool set=draft.pinned(part,sample);
            const auto color=join?teal:set?honey:RGB(191,205,218);
            // P10 to E10 fits 227 handles into the graph. Keep automatic
            // points small enough for the slope and joins to remain visible.
            if(crowded&&!set&&!join&&i!=activeIndex){
                rectangle(dc,{x-1,y-1,x+1,y+2},color);
                return;
            }
            const int r=(i==activeIndex?5:join?4:3)-(dense?1:0);
            if(i==activeIndex)rectangle(dc,{x-r-2,y-r-2,x+r+3,y+r+3},RGB(252,242,223));
            rectangle(dc,{x-r-1,y-r-1,x+r+2,y+r+2},asphalt);
            rectangle(dc,{x-r,y-r,x+r+1,y+r+1},color);
            if(!set&&!join)rectangle(dc,{x-r+2,y-r+2,x+r-1,y+r-1},asphalt);
        };
        for(unsigned i=0;i<points.size();++i)if(i!=activeIndex)handle(i);
        handle(activeIndex);
    }
}
} // namespace scr::replay
