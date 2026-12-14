#include "little_ramp_road.h"
#include <algorithm>
#include <bitset>
#include <deque>
#include <stdexcept>
#include <string_view>

namespace scr::replay {
bool LittleRampLayout::operator==(const LittleRampLayout& other)const{
    return bottomUp==other.bottomUp&&rightIn==other.rightIn&&
        (road==other.road||(road&&other.road&&road->codes==other.road->codes));
}
unsigned LittleRampLayout::count()const{return road?unsigned(road->order.size()):pieceCount-3*shortening();}
bool LittleRampLayout::active(unsigned piece)const{
    if(road)return piece<roadKeyLimit&&road->indices[piece]<count();
    for(auto cut:cuts())if(piece>=cut.first&&piece<cut.first+cut.length)return false;
    return piece<pieceCount;
}
unsigned LittleRampLayout::nativeIndex(unsigned piece)const{
    if(road)return road->indices.at(piece);
    auto index=piece;
    for(auto cut:cuts())if(piece>=cut.first+cut.length)index-=cut.length;
    return index;
}
unsigned LittleRampLayout::pieceAt(unsigned index)const{
    if(road)return road->order.at(index);
    for(auto cut:cuts())if(index>=cut.first)index+=cut.length;
    return index;
}
unsigned LittleRampLayout::next(unsigned s)const{
    if(road&&active(s))return pieceAt((nativeIndex(s)+1)%count());
    if(s>=pieceCount)return 16;
    do{s=nextPiece(s);}while(!active(s));
    return s;
}
unsigned LittleRampLayout::previous(unsigned s)const{
    if(road&&active(s))return pieceAt((nativeIndex(s)+count()-1)%count());
    if(s>=pieceCount)return 16;
    do{s=previousPiece(s);}while(!active(s));
    return s;
}

std::string roadCodes(const LittleRampLayout& layout,RoadRun run){
    if(layout.road&&!layout.road->codes[unsigned(run)].empty())return layout.road->codes[unsigned(run)];
    if(run==RoadRun::ToJump)
        return std::string(8-layout.shortening(),'S')+"Rr"+std::string(2-layout.bottomUp,'D');
    return std::string(2-layout.rightIn,'D')+"rR"+std::string(12-layout.shortening(),'S')+"RSS";
}

namespace {
struct Occupied {
    std::bitset<256> cells,vertices;
};
bool inside(GridCell c){return c.column>=0&&c.column<16&&c.row>=0&&c.row<16;}
unsigned index(GridCell c){return unsigned(16*c.row+c.column);}
GridCell advance(GridCell c,unsigned dir){
    constexpr GridCell delta[]={{0,-1},{1,-1},{1,0},{1,1},{0,1},{-1,1},{-1,0},{-1,-1}};
    return {c.column+delta[dir].column,c.row+delta[dir].row};
}
RoadPath start(const LittleRampLayout& layout,RoadRun run){
    const int row=15-int(layout.bottomUp),left=int(layout.rightIn);
    if(run==RoadRun::ToJump)return {{},{9-left,row},{4,9},6,1};
    return {{},{10,3},{11-left,row},1,6};
}
// Heading is in clockwise eighth turns from north. A 90 degree bend
// pairs descriptors 6 and 7. A 45 joins descriptor 1 or 3 to a diagonal
// extension (4). Reversed pieces take their rotation from the other end.
bool append(RoadPath& path,RoadRun run,char code,unsigned step,Occupied& occupied){
    auto& c=path.cursor;
    auto& h=path.heading;
    const bool diagonal=h%2!=0;
    const auto put=[&](unsigned descriptor,unsigned kind){
        if(!inside(c)||occupied.cells[index(c)])return false;
        occupied.cells.set(index(c));
        const unsigned id=(run==RoadRun::ToJump?pieceCount:gridLead+4)+unsigned(path.tiles.size())*4+kind;
        path.tiles.push_back({c,(descriptor&255)|0x20,step,id});
        return true;
    };
    // Two diagonals can meet at the same grid vertex without sharing a
    // cell. Reserve the vertex for each diagonal join and each bend apex.
    const auto move=[&](GridCell to){
        if(!inside(to))return false;
        if(to.column!=c.column&&to.row!=c.row){
            const auto vertex=index({std::max(c.column,to.column),std::max(c.row,to.row)});
            if(occupied.vertices[vertex])return false;
            occupied.vertices.set(vertex);
        }
        c=to;
        return true;
    };
    const auto rotation=h/2*64;
    if(code==(diagonal?'D':'S')){
        if(!put(rotation+(diagonal?10:0),diagonal?2:0))return false;
        return move(advance(c,h));
    }else if(!diagonal&&(code=='R'||code=='L')){
        const bool right=code=='R';
        const auto turn=(h+(right?2:6))%8;
        if(!put(rotation+(right?6:7),1))return false;
        if(!move(advance(advance(c,h),turn)))return false;
        if(!put(rotation+(right?0xd7:0x56),1))return false;
        h=turn;
        return move(advance(c,h));
    }else if(code=='r'||code=='l'){
        const bool right=code=='r';
        const auto turn=(h+(right?1:7))%8;
        if(!put(rotation+(diagonal?4:right?1:3),diagonal?3:0))return false;
        if(!move(advance(c,diagonal?h:turn)))return false;
        const unsigned reverse=diagonal?(right?0xd3:0x91):(right?0x94:0x54);
        if(!put(rotation+reverse,diagonal?0:3))return false;
        h=turn;
        return move(advance(c,h));
    }
    return false;
}

Occupied fixedCells(const LittleRampLayout& layout){
    Occupied used;
    const int row=15-int(layout.bottomUp),left=int(layout.rightIn);
    for(int x=10-left;x<=11-left;++x)used.cells.set(index({x,row}));
    for(int x=4;x<=9;++x){
        used.cells.set(index({x,13-x}));
        used.vertices.set(index({x+1,13-x}));
    }
    return used;
}
RoadPath trace(const LittleRampLayout& layout,RoadRun run,const std::string& codes,Occupied& used){
    auto path=start(layout,run);
    for(unsigned i=0;i<codes.size();++i){
        if(path.joined()||!append(path,run,codes[i],i,used))
            throw std::invalid_argument("Road leaves the grid, overlaps or turns the wrong way");
        if(used.cells.count()>maxPieces)throw std::invalid_argument("The circuit is limited to 100 pieces");
    }
    return path;
}
Occupied otherRun(const LittleRampLayout& layout,RoadRun run){
    auto used=fixedCells(layout);
    const auto other=run==RoadRun::ToJump?RoadRun::ToGrid:RoadRun::ToJump;
    trace(layout,other,roadCodes(layout,other),used);
    return used;
}
}

RoadPath traceRoad(const LittleRampLayout& layout,RoadRun run,const std::string& codes){
    auto used=otherRun(layout,run);
    return trace(layout,run,codes,used);
}

std::optional<std::string> joinRoad(const LittleRampLayout& layout,RoadRun run,const std::string& prefix){
    struct Candidate {RoadPath path;Occupied used;std::string codes;};
    auto used=otherRun(layout,run);
    auto path=trace(layout,run,prefix,used);
    // Only search on a build gesture. Visit each cell and heading once,
    // keeping the occupied squares for that candidate so it cannot cross itself.
    std::bitset<256*8> seen;
    std::deque<Candidate> queue;
    queue.push_back({std::move(path),used,prefix});
    while(!queue.empty()){
        auto here=std::move(queue.front());
        queue.pop_front();
        if(here.path.joined())return here.codes;
        const auto key=index(here.path.cursor)*8+here.path.heading;
        if(seen[key]||here.used.cells[index(here.path.cursor)])continue;
        seen.set(key);
        for(char code:std::string_view(here.path.heading%2?"Drl":"SrlRL")){
            auto next=here;
            if(!append(next.path,run,code,unsigned(next.codes.size()),next.used)||next.used.cells.count()>maxPieces)continue;
            next.codes+=code;
            queue.push_back(std::move(next));
        }
    }
    return {};
}

LittleRampLayout roadLayout(LittleRampLayout base,const std::string& toJump,const std::string& toGrid){
    if(!base.valid())throw std::invalid_argument("Invalid Little Ramp grid position");
    base.road.reset();
    auto road=std::make_shared<CustomRoad>();
    auto used=fixedCells(base);
    for(auto run:{RoadRun::ToJump,RoadRun::ToGrid}){
        const auto& codes=run==RoadRun::ToJump?toJump:toGrid;
        auto& path=road->paths[unsigned(run)];
        path=trace(base,run,codes,used);
        if(!path.joined())throw std::invalid_argument("The road must reconnect in the direction of the lap");
        if(codes!=roadCodes(base,run))road->codes[unsigned(run)]=codes;
    }
    const bool lower=!road->codes[0].empty(),upper=!road->codes[1].empty();
    if(!lower&&!upper)return base;
    auto& order=road->order;
    const auto original=[&](unsigned first,unsigned last){
        for(unsigned i=first;i<=last;++i)if(base.active(i))order.push_back(i);
    };
    if(upper)order.push_back(gridLead);
    else original(0,15);
    order.push_back(16);
    if(lower)for(auto tile:road->paths[0].tiles)order.push_back(tile.id);
    else original(17,30);
    original(31,36);
    if(upper)for(auto tile:road->paths[1].tiles)order.push_back(tile.id);
    else original(37,43);
    road->indices.fill(maxPieces);
    for(unsigned i=0;i<order.size();++i)road->indices[order[i]]=i;
    base.road=std::move(road);
    return base;
}

namespace {
void clearRun(LittleRampDraft& draft,RoadRun run){
    const auto first=run==RoadRun::ToJump?pieceCount:gridLead;
    for(auto* values:{&draft.points,&draft.samples})
        values->erase(values->lower_bound({first,0}),values->lower_bound({first+maxPieces*4,0}));
}
}
void restoreRoad(LittleRampDraft& draft){
    clearRun(draft,RoadRun::ToJump);
    clearRun(draft,RoadRun::ToGrid);
    draft.layout={};
}
LittleRampDraft replaceRoad(const LittleRampDraft& source,RoadRun run,const std::string& codes){
    auto draft=source;
    if(codes==roadCodes(source.layout,run))return draft;
    const bool lower=run==RoadRun::ToJump;
    auto layout=roadLayout(source.layout,lower?codes:roadCodes(source.layout,RoadRun::ToJump),
                           lower?roadCodes(source.layout,RoadRun::ToGrid):codes);
    const auto entry=lower?16u:36u;
    const auto from=source.height(entry,lastPoint(entry));
    const auto to=source.height(lower?31:16,0);
    clearRun(draft,run);
    draft.layout=layout;
    if(layout.road&&!layout.road->codes[unsigned(run)].empty()){
        // Seed the new join before grading so setting it doesn't clear
        // high-precision samples on the retained piece just before it.
        if(from)draft.points[{layout.next(entry),0}]=from;
        ElevationStretch stretch(layout.next(entry),layout);
        stretch.extend(layout.previous(lower?31:16));
        stretch.applyGradient(draft,40+from,40+to,Gradient::Constant);
    }
    return draft;
}
} // namespace scr::replay
