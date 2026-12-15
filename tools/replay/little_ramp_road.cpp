#include "little_ramp_road.h"
#include <algorithm>
#include <bitset>
#include <cstdlib>
#include <deque>
#include <queue>
#include <stdexcept>
#include <string_view>

namespace scr::replay {
bool LittleRampLayout::operator==(const LittleRampLayout& other)const{
    return bottomUp==other.bottomUp&&rightIn==other.rightIn&&
        (road==other.road||(road&&other.road&&road->codes==other.road->codes&&road->details==other.road->details));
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

namespace {
// A bend banks and levels out across several pieces. Keep it as a unit
// only if every cell and heading still matches the original alignment.
struct Detail {unsigned flag,first,last;};
constexpr Detail details[]={{LowerBank,24,28},{TopBank,39,43},{RightBank,10,13},{Drop,0,3}};
void retainDetails(const LittleRampLayout& base,CustomRoad& road){
    for(auto run:{RoadRun::ToJump,RoadRun::ToGrid}){
        const bool lower=run==RoadRun::ToJump;
        if(!(road.details&(lower?LowerBank:TopBank|RightBank|Drop)))continue;
        const auto original=traceRoad(base,run,roadCodes(base,run));
        auto& tiles=road.paths[unsigned(run)].tiles;
        const auto startIndex=base.nativeIndex(base.next(lower?16:36));
        for(auto [flag,first,last]:details){
            if(!(road.details&flag)||lower!=(flag==LowerBank))continue;
            const auto offset=(base.nativeIndex(first)+base.count()-startIndex)%base.count();
            const auto begin=original.tiles.begin()+offset;
            const auto match=std::search(tiles.begin(),tiles.end(),begin,begin+(last-first+1),
                [](const RoadTile& a,const RoadTile& b){return a.cell==b.cell&&a.properties==b.properties;});
            if(match==tiles.end()){road.details&=~flag;continue;}
            if(flag==Drop)road.dropStart=match->id;
            else for(unsigned i=first;i<=last;++i)match[i-first].id=bankKey+i;
        }
    }
}
}
LittleRampLayout roadLayout(LittleRampLayout base,const std::string& toJump,const std::string& toGrid,
                            std::optional<unsigned> requested){
    if(!base.valid())throw std::invalid_argument("Invalid Little Ramp grid position");
    auto road=std::make_shared<CustomRoad>();
    if(requested)road->details=*requested;
    else if(base.road){
        if(toJump==base.road->codes[0])road->details|=base.road->details&lowerDetails;
        if(toGrid==base.road->codes[1])road->details|=base.road->details&upperDetails;
    }
    base.road.reset();
    auto used=fixedCells(base);
    for(auto run:{RoadRun::ToJump,RoadRun::ToGrid}){
        const auto& codes=run==RoadRun::ToJump?toJump:toGrid;
        auto& path=road->paths[unsigned(run)];
        path=trace(base,run,codes,used);
        if(!path.joined())throw std::invalid_argument("The road must reconnect in the direction of the lap");
        if(codes!=roadCodes(base,run)||(road->details&(run==RoadRun::ToJump?ShapedLower:ShapedUpper)))
            road->codes[unsigned(run)]=codes;
    }
    retainDetails(base,*road);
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
    draft.banks.erase(draft.banks.lower_bound(first),draft.banks.lower_bound(first+maxPieces*4));
    for(auto* values:{&draft.points,&draft.samples})
        values->erase(values->lower_bound({first,0}),values->lower_bound({first+maxPieces*4,0}));
    for(auto [flag,a,b]:details)if(flag!=Drop&&(flag==LowerBank)==(run==RoadRun::ToJump))
        for(auto* values:{&draft.points,&draft.samples})
            values->erase(values->lower_bound({bankKey+a,0}),values->lower_bound({bankKey+b+1,0}));
}

// A 45-degree command includes a diagonal extension (descriptor 4).
// Only the curved part holds the bank. The extension gives it room to roll.
int turnDirection(const RoadTile& tile,const std::string& codes){
    switch(tile.properties&15){
    case 1:case 3:case 6:case 7:
        return codes[tile.step]=='L'||codes[tile.step]=='l'?-1:1;
    default:return 0;
    }
}

void bankSection(LittleRampDraft& draft,const std::vector<RoadTile>& tiles,const std::string& codes,
                 unsigned first,unsigned end){
    // Form one continuous profile including the shared sample at each seam.
    std::vector<unsigned> starts{0};
    for(unsigned i=first;i<end;++i)starts.push_back(starts.back()+lastPoint(tiles[i].id));
    const int length=int(starts.back());
    std::vector<int> bank(length+1);
    for(unsigned i=first;i<end;){
        const int turn=turnDirection(tiles[i],codes);
        const int a=starts[i-first];
        ++i;
        if(!turn)continue;
        while(i<end&&turnDirection(tiles[i],codes)==turn)++i;
        const int b=starts[i-first];
        // Little Ramp's P14–N16 turn rolls from 0 to 16 over the eight
        // samples before entry, then 18 and 19. Mirror that at the exit.
        for(int p=std::max(0,a-8);p<=std::min(length,b+8);++p){
            const int amount=std::min(peakBank,16+bankStep*std::min(p-a,b-p));
            if(turn*bank[p]>=0)bank[p]=turn*std::max(amount,std::abs(bank[p]));
            else bank[p]+=turn*amount;
        }
    }
    // Match both edges of the untouched road. At a change of direction,
    // pass through level and limit roll from both sides of the crossover.
    const auto before=draft.layout.previous(tiles[first].id),after=draft.layout.next(tiles[end-1].id);
    bank.front()=draft.banks.count(before)?draft.banks.at(before)[lastPoint(before)]:0;
    bank.back()=draft.banks.count(after)?draft.banks.at(after)[0]:0;
    for(int p=1;p<length;++p)if(bank[p-1]*bank[p]<0)bank[p]=0;
    const auto ease=[&](int p,int neighbour,int distance,int anchor){
        const int limit=std::abs(bank[neighbour])+bankStep;
        bank[p]=std::clamp(bank[p],-limit,limit);
        bank[p]=std::clamp(bank[p],anchor-bankStep*distance,anchor+bankStep*distance);
    };
    for(int p=1;p<length;++p)ease(p,p-1,p,bank.front());
    for(int p=length-1;p>0;--p)ease(p,p+1,length-p,bank.back());
    for(unsigned i=first;i<end;++i){
        const auto begin=bank.begin()+starts[i-first],finish=bank.begin()+starts[i-first+1]+1;
        if(std::any_of(begin,finish,[](int v){return v!=0;}))
            std::copy(begin,finish,draft.banks[tiles[i].id].begin());
    }
}

void bankRoad(LittleRampDraft& draft,const LittleRampDraft& source,RoadRun run,const ElevationStretch* changed){
    const auto& road=*draft.layout.road;
    const auto& tiles=road.paths[unsigned(run)].tiles;
    const auto editable=[&](unsigned s){return s<bankKey&&(!changed||changed->contains(s));};
    // A local redraw can renumber the entire tail. Transfer the old profiles
    // by cell before generating any cross slope inside the selected stretch.
    if(changed&&source.layout.road&&!source.banks.empty()){
        const auto& old=source.layout.road->paths[unsigned(run)].tiles;
        for(const auto& t:tiles)if(t.id<bankKey&&!editable(t.id)){
            const auto it=std::find_if(old.begin(),old.end(),[&](const auto& a){
                return a.cell==t.cell&&a.properties==t.properties;
            });
            if(it!=old.end()&&source.banks.count(it->id))draft.banks[t.id]=source.banks.at(it->id);
        }
    }
    for(unsigned i=0;i<tiles.size();){
        if(!editable(tiles[i].id)){++i;continue;}
        const auto start=i;
        while(i<tiles.size()&&editable(tiles[i].id))++i;
        bankSection(draft,tiles,road.codes[unsigned(run)],start,i);
    }
}
}
void restoreRoad(LittleRampDraft& draft){
    clearRun(draft,RoadRun::ToJump);
    clearRun(draft,RoadRun::ToGrid);
    draft.layout={};
}
LittleRampDraft prepareRoad(const LittleRampDraft& source,RoadRun run,const LittleRampLayout& layout,
                            const ElevationStretch* changed){
    auto draft=source;
    clearRun(draft,run);
    draft.layout=layout;
    if(layout.road&&!layout.road->codes[unsigned(run)].empty()){
        bankRoad(draft,source,run,changed);
        // Seed the new join before grading so setting it doesn't clear
        // high-precision samples on the retained piece just before it.
        const auto entry=run==RoadRun::ToJump?16u:36u;
        const auto from=source.height(entry,lastPoint(entry));
        if(from)draft.points[{layout.next(entry),0}]=from;
    }
    return draft;
}
LittleRampDraft replaceRoad(const LittleRampDraft& source,RoadRun run,const std::string& codes){
    if(codes==roadCodes(source.layout,run))return source;
    const bool lower=run==RoadRun::ToJump;
    const auto layout=roadLayout(source.layout,lower?codes:roadCodes(source.layout,RoadRun::ToJump),
                                  lower?roadCodes(source.layout,RoadRun::ToGrid):codes);
    auto draft=prepareRoad(source,run,layout);
    if(layout.road&&!layout.road->codes[unsigned(run)].empty()){
        const auto entry=lower?16u:36u;
        const auto from=source.height(entry,lastPoint(entry));
        const auto to=source.height(lower?31:16,0);
        ElevationStretch stretch(layout.next(entry),layout);
        stretch.extend(layout.previous(lower?31:16));
        stretch.applyGradient(draft,40+from,40+to,Gradient::Constant);
    }
    return draft;
}
namespace {
// Build a directed grid once using the same native turn rules as the
// piece palette. A state is the next cell and the heading into it.
constexpr unsigned states=256*8;
unsigned state(GridCell cell,unsigned heading){return index(cell)*8+heading;}
struct Link {
    unsigned from,to;
    char code;
    Occupied used;
    unsigned lastCell;
};
const std::vector<Link>& links(){
    static const auto all=[]{
        std::vector<Link> result;
        RoadPath path;
        for(int y=0;y<16;++y)for(int x=0;x<16;++x)for(unsigned h=0;h<8;++h){
            for(char code:std::string_view(h%2?"Drl":"SrlRL")){
                path.cursor={x,y};path.heading=h;path.tiles.clear();
                Occupied used;
                if(append(path,RoadRun::ToJump,code,0,used))
                    result.push_back({state({x,y},h),state(path.cursor,path.heading),code,used,index(path.tiles.back().cell)});
            }
        }
        return result;
    }();
    return all;
}
struct Route {
    static constexpr int unreachable=100000;
    int cost=unreachable;
    std::string codes;
};
using Routes=std::vector<Route>;
struct Step {unsigned to;int cost;char code;unsigned lastCell{};};
using Graph=std::vector<std::vector<Step>>;
Routes connections(const Graph& graph,unsigned start,bool backwards,const std::vector<unsigned>& via={}){
    // Track how many controls each path has visited, so a shortcut can't
    // displace a valid path through a required square at the same heading.
    Routes routes(states*(via.size()+1));
    using Visit=std::pair<int,unsigned>;
    std::priority_queue<Visit,std::vector<Visit>,std::greater<Visit>> queue;
    routes[start].cost=0;
    queue.push({0,start});
    while(!queue.empty()){
        const auto [cost,from]=queue.top();
        queue.pop();
        if(cost!=routes[from].cost)continue;
        const auto at=from%states;
        for(auto step:graph[at]){
            unsigned count=from/states;
            if(count<via.size()){
                const auto first=(backwards?step.to:at)/8;
                const auto visit=[&](unsigned cell){if(count<via.size()&&cell==via[count])++count;};
                visit(backwards?step.lastCell:first);
                if(first!=step.lastCell)visit(backwards?first:step.lastCell);
            }
            const auto to=count*states+step.to;
            auto& next=routes[to];
            if(next.cost<=cost+step.cost)continue;
            next.cost=cost+step.cost;
            next.codes=backwards?step.code+routes[from].codes:routes[from].codes+step.code;
            queue.push({next.cost,to});
        }
    }
    return routes;
}
GridCell position(const MapPiece& p){return {p.column,p.row};}
GridCell shift(GridCell p,GridCell delta){return {p.column+delta.column,p.row+delta.row};}

// Prefer sliding the whole side when possible. Those six alignments
// preserve the stock banking, feature pieces and existing draft keys.
void sideMoves(const LittleRampMap& map,const ElevationStretch& stretch,std::vector<RoadMove>& moves){
    const auto& layout=map.layout;
    // A custom return road can have arbitrary corners on either side of
    // the grid. Leave its anchors to the general connector search below.
    if(layout.road&&!layout.road->codes[1].empty())return;
    const auto first=stretch.first(),last=stretch.last();
    const auto original=position(map.pieces[first]);
    bool bottom=true;
    for(unsigned i=0;i<stretch.size();++i)
        if(map.pieces[stretch.pieceAt(i)].row!=15-int(layout.bottomUp))bottom=false;
    for(unsigned up=0;up<=2;++up)for(unsigned left=0;left+up<=2;++left){
        LittleRampLayout target{up,left};
        const int dx=int(left)-int(layout.rightIn),dy=int(up)-int(layout.bottomUp);
        GridCell delta{};
        if(bottom&&left==std::min(layout.rightIn,2-up))delta={0,-dy};
        else if(first<=10&&last<=10&&first<=last&&dy==0)delta={-dx,0};
        else if(first>=17&&last>=25&&last<=30&&first<=last&&dx==0)delta={dy,-dy};
        else if(first>=37&&first<44&&((last>=39&&last<44)||last<=10)&&dy==0)delta={-dx,dx};
        else if(first>=10&&first<=13&&last>=first&&last<=13)delta={-dx,-dy};
        else continue;
        if(delta==GridCell{})continue;
        if(layout.road){
            auto lower=layout.road->codes[0];
            // A lateral grid shift just changes the leading straights.
            // For a higher row retain the approach until its first turn
            // and ask the same builder for a way back to the fixed jump.
            if(dx<0)lower.insert(0,unsigned(-dx),'S');
            if(dx>0){
                if(lower.substr(0,dx)!=std::string(dx,'S'))continue;
                lower.erase(0,dx);
            }
            try{
                if(dy){
                    const auto bend=lower.find_first_not_of('S');
                    const auto joined=joinRoad(target,RoadRun::ToJump,lower.substr(0,bend));
                    if(!joined)continue;
                    lower=*joined;
                }
                target=roadLayout(target,lower,roadCodes(target,RoadRun::ToGrid));
            }catch(const std::invalid_argument&){continue;}
        }
        // Match by position. Moving a bend can replace the last straight
        // in a selection with its new neighbour.
        const auto lower=traceRoad(target,RoadRun::ToJump,roadCodes(target,RoadRun::ToJump));
        const auto upper=traceRoad(target,RoadRun::ToGrid,roadCodes(target,RoadRun::ToGrid));
        const auto locate=[&](GridCell cell)->std::optional<unsigned>{
            const int row=15-int(up),col=10-int(left);
            if(cell==GridCell{col,row})return 16;
            if(cell==GridCell{col+1,row})return 15;
            for(auto side:{&lower,&upper}){
                unsigned s=target.next(side==&lower?16:36);
                for(const auto& part:side->tiles){
                    if(part.cell==cell)return s;
                    s=target.next(s);
                }
            }
            return {};
        };
        const auto a=locate(shift(original,delta));
        if(!a)continue;
        unsigned s=*a,i=1;
        for(;i<stretch.size();++i){
            s=target.next(s);
            if(locate(shift(position(map.pieces[stretch.pieceAt(i)]),delta))!=s)break;
        }
        if(i==stretch.size())moves.push_back({delta,target,RoadRun::ToJump,*a,s});
    }
}
}

std::vector<RoadMove> roadMoves(const LittleRampMap& map,const ElevationStretch& stretch){
    std::vector<RoadMove> result;
    if(!map.layout.active(stretch.first())||!elevationSegment(stretch.first()))return result;
    sideMoves(map,stretch,result);
    const auto& layout=map.layout;
    if(stretch.contains(16)||stretch.contains(layout.previous(16))||
       stretch.contains(31)||stretch.contains(32)||stretch.contains(36))return result;
    const auto run=layout.nativeIndex(stretch.first())>layout.nativeIndex(16)&&
        layout.nativeIndex(stretch.first())<layout.nativeIndex(31)?RoadRun::ToJump:RoadRun::ToGrid;
    const auto codes=roadCodes(layout,run);
    const auto old=traceRoad(layout,run,codes);
    const auto first=position(map.pieces[stretch.first()]);
    const auto tile=std::find_if(old.tiles.begin(),old.tiles.end(),[&](auto t){return t.cell==first;});
    if(tile==old.tiles.end()||unsigned(old.tiles.end()-tile)<stretch.size())return result;
    const auto a=tile->step,b=(tile+stretch.size()-1)->step+1;
    const auto core=codes.substr(a,b-a);
    const auto blocked=otherRun(layout,run);
    auto path=start(layout,run);
    const auto entry=state(path.cursor,path.heading),exit=state(path.target,path.exit);
    std::array<char,states> original{};
    RoadPath before,after;
    Occupied used;
    for(unsigned i=0;i<codes.size();++i){
        if(i==a)before=path;
        if(i<a||i>=b)original[state(path.cursor,path.heading)]=codes[i];
        append(path,run,codes[i],i,used);
        if(i+1==b)after=path;
    }
    Graph forward(states),reverse(states);
    for(const auto& link:links()){
        if((link.used.cells&blocked.cells).any()||(link.used.vertices&blocked.vertices).any())continue;
        const int cost=original[link.from]==link.code?1:link.code=='S'||link.code=='D'?6:18;
        forward[link.from].push_back({link.to,cost,link.code,link.lastCell});
        reverse[link.to].push_back({link.from,cost,link.code,link.lastCell});
    }
    const auto prefix=connections(forward,entry,false),suffix=connections(reverse,exit,true);
    // A rigid translation is preferred. A different entry/exit curve
    // is also possible if it goes through every selected cell in order.
    std::array<Route,256> best;
    for(const auto& move:result)best[index(shift(first,move.offset))].cost=0;
    const auto offer=[&](GridCell cell,const Route& left,const std::string& middle,const Route& right,int penalty){
        if(cell==first||!inside(cell))return;
        auto& choice=best[index(cell)];
        const auto cost=left.cost+right.cost+penalty;
        if(cost>=choice.cost)return;
        const auto candidate=left.codes+middle+right.codes;
        if(candidate==codes)return;
        auto check=start(layout,run);
        auto mask=blocked;
        for(unsigned i=0;i<candidate.size();++i)
            if(check.joined()||!append(check,run,candidate[i],i,mask))return;
        if(!check.joined()||mask.cells.count()>maxPieces)return;
        const auto begin=std::find_if(check.tiles.begin(),check.tiles.end(),[&](auto t){return t.cell==cell;});
        if(unsigned(check.tiles.end()-begin)<stretch.size())return;
        const GridCell delta{cell.column-first.column,cell.row-first.row};
        for(unsigned i=0;i<stretch.size();++i)
            if(!(shift(tile[i].cell,delta)==begin[i].cell))return;
        choice={cost,candidate};
    };
    for(int y=0;y<16;++y)for(int x=0;x<16;++x){
        const GridCell delta{x-first.column,y-first.row};
        const auto in=shift(before.cursor,delta),out=shift(after.cursor,delta);
        if(inside(in)&&inside(out))
            offer({x,y},prefix[state(in,before.heading)],core,suffix[state(out,after.heading)],0);
    }
    for(unsigned from=0;from<states;++from){
        const auto angle=(from%8+8-before.heading)%8;
        if(angle>1&&angle<7)continue;
        for(const auto& step:forward[from])
            offer({int(from/8%16),int(from/128)},prefix[from],std::string(1,step.code),suffix[step.to],40+step.cost);
    }
    for(unsigned i=0;i<best.size();++i){
        const auto& candidate=best[i].codes;
        if(candidate.empty())continue;
        const GridCell cell{int(i%16),int(i/16)};
        const auto target=roadLayout(layout,run==RoadRun::ToJump?candidate:roadCodes(layout,RoadRun::ToJump),
                                     run==RoadRun::ToGrid?candidate:roadCodes(layout,RoadRun::ToGrid));
        const auto candidatePath=traceRoad(target,run,candidate);
        unsigned s=target.next(run==RoadRun::ToJump?16:36);
        for(auto t:candidatePath.tiles){
            if(t.cell==cell)break;
            s=target.next(s);
        }
        const auto end=(target.nativeIndex(s)+stretch.size()-1)%target.count();
        result.push_back({{cell.column-first.column,cell.row-first.row},target,run,s,target.pieceAt(end)});
    }
    return result;
}

namespace {
// Both drawing and point edits must keep the position and direction of
// each join, including any partly selected bend.
struct RoadSection {
    unsigned begin,end,entry,exit,retain,required;
    Occupied blocked,selected;
    std::array<char,states> original{};
    std::string left,right;
};
std::optional<RoadSection> sectionFor(const LittleRampLayout& layout,const ElevationStretch& stretch,
                                      RoadRun run,const RoadPath& old){
    const bool lower=run==RoadRun::ToJump;
    const auto codes=roadCodes(layout,run);
    const auto& tiles=old.tiles;
    // A bank or drop that straddles a selection boundary has to stay
    // intact. Fix it before routing, so a cheaper path through it cannot
    // displace a valid alternative. Keep the user's original end markers.
    unsigned retain=layout.road?layout.road->details:0,required=0;
    if(!layout.road||layout.road->codes[unsigned(run)].empty())retain|=lower?lowerDetails:upperDetails;
    retain|=lower?ShapedLower:ShapedUpper;
    std::bitset<maxPieces> fixed;
    for(auto [flag,startPiece,lastPiece]:details){
        if(!(retain&flag)||lower!=(flag==LowerBank))continue;
        auto id=layout.active(startPiece)?startPiece:flag==Drop?layout.road->dropStart:bankKey+startPiece;
        std::bitset<maxPieces> group;
        for(unsigned j=startPiece;j<=lastPiece;++j,id=layout.next(id)){
            group.set(layout.nativeIndex(id));
            if(!stretch.contains(id))required|=flag;
        }
        if(required&flag)fixed|=group;
    }
    unsigned a=unsigned(tiles.size()),b=0;
    auto s=layout.next(lower?16:36);
    for(unsigned i=0;i<tiles.size();++i,s=layout.next(s)){
        if(stretch.contains(s)&&!fixed[layout.nativeIndex(s)]){a=std::min(a,i);b=i+1;}
    }
    if(a>=b)return {};
    if(a&&tiles[a-1].step==tiles[a].step)++a;
    if(b<tiles.size()&&tiles[b].step==tiles[b-1].step)--b;
    if(a+2>=b)return {};
    const auto first=tiles[a].step,end=tiles[b-1].step+1;
    RoadSection section{};
    section.begin=a;section.end=b;
    section.retain=retain;section.required=required;
    section.left=codes.substr(0,first);section.right=codes.substr(end);
    section.blocked=otherRun(layout,run);
    auto path=start(layout,run);
    for(unsigned i=0;i<codes.size();++i){
        const auto from=state(path.cursor,path.heading);
        if(i==first)section.entry=from;
        if(i>=first&&i<end){
            section.original[from]=codes[i];
            append(path,run,codes[i],i,section.selected);
        }else append(path,run,codes[i],i,section.blocked);
        if(i+1==end)section.exit=state(path.cursor,path.heading);
    }
    return section;
}

std::optional<RoadMove> reconnect(const LittleRampMap& map,const ElevationStretch& stretch,RoadRun run,
                                  const RoadSection& section,const std::string& candidate,GridCell offset){
    const auto& layout=map.layout;
    const auto target=roadLayout(layout,run==RoadRun::ToJump?candidate:roadCodes(layout,RoadRun::ToJump),
                                run==RoadRun::ToGrid?candidate:roadCodes(layout,RoadRun::ToGrid),section.retain);
    if((target.road->details&section.required)!=section.required)return {};
    const auto locate=[&](unsigned piece){
        const auto cell=position(map.pieces[piece]);
        for(const auto& t:target.road->paths[unsigned(run)].tiles)if(t.cell==cell)return t.id;
        return piece==layout.previous(16)?target.previous(16):piece;
    };
    return RoadMove{offset,target,run,locate(stretch.first()),locate(stretch.last())};
}
}

std::vector<RoadMove> pointMoves(const LittleRampMap& map,const ElevationStretch& stretch,unsigned grip,
                                 const std::vector<GridCell>& controls){
    std::vector<RoadMove> result;
    const auto& layout=map.layout;
    if(!stretch.contains(grip)||grip==stretch.first()||grip==stretch.last())return result;
    const auto origin=position(map.pieces[grip]);
    const auto run=layout.nativeIndex(grip)>layout.nativeIndex(16)&&
        layout.nativeIndex(grip)<layout.nativeIndex(31)?RoadRun::ToJump:RoadRun::ToGrid;
    const auto old=traceRoad(layout,run,roadCodes(layout,run));
    const auto section=sectionFor(layout,stretch,run,old);
    if(!section)return result;
    const auto& tiles=old.tiles;
    const auto a=section->begin,b=section->end;
    unsigned g=a+1;
    while(g+1<b&&!(tiles[g].cell==origin))++g;
    if(g+1>=b)return result;
    std::vector<unsigned> before,after;
    for(unsigned i=a;i<b;++i){
        if(i==g||std::find(controls.begin(),controls.end(),tiles[i].cell)==controls.end())continue;
        (i<g?before:after).push_back(index(tiles[i].cell));
    }
    std::reverse(after.begin(),after.end());
    const auto& blocked=section->blocked;
    const auto entry=section->entry,exit=section->exit;
    Graph forward(states),reverse(states);
    for(const auto& link:links()){
        if((link.used.cells&blocked.cells).any()||(link.used.vertices&blocked.vertices).any())continue;
        const int cost=section->original[link.from]==link.code?5:(link.code=='S'||link.code=='D'?10:26);
        forward[link.from].push_back({link.to,cost,link.code,link.lastCell});
        reverse[link.to].push_back({link.from,cost,link.code,link.lastCell});
    }
    const auto prefix=connections(forward,entry,false,before),suffix=connections(reverse,exit,true,after);
    std::array<Route,256> best;
    // Any link on the new road can pass through the handle, including
    // the second half of a turn. Reject joins that cross or double back.
    for(unsigned from=0;from<states;++from)for(const auto& step:forward[from]){
        // A two-cell bend may carry both the grip and a neighbouring pin.
        const bool entryPin=!before.empty()&&before.back()==from/8;
        const bool exitPin=!after.empty()&&after.back()==step.lastCell;
        if((entryPin&&exitPin)||((entryPin||exitPin)&&from/8==step.lastCell))continue;
        const auto& p=prefix[(before.size()-entryPin)*states+from];
        const auto& q=suffix[(after.size()-exitPin)*states+step.to];
        const int cost=p.cost+step.cost+q.cost;
        if(cost>=Route::unreachable)continue;
        auto check=start(layout,run);
        check.cursor=tiles[a].cell;
        check.heading=entry%8;
        auto mask=blocked;
        const auto middle=p.codes+step.code+q.codes;
        bool valid=true;
        for(unsigned i=0;i<middle.size();++i)if(!append(check,run,middle[i],i,mask)){
            valid=false;break;
        }
        if(!valid||mask.cells.count()>maxPieces||state(check.cursor,check.heading)!=exit)continue;
        // Do not offer a shortcut somewhere else that leaves the piece
        // under the user's finger untouched.
        if(std::any_of(check.tiles.begin(),check.tiles.end(),[&](const auto& part){
            return part.cell==origin&&part.properties==tiles[g].properties;
        }))continue;
        const int length=int(check.tiles.size());
        for(int i=1;i+1<length;++i){
            const auto& tile=check.tiles[i];
            if(tile.step!=p.codes.size()||section->selected.cells[index(tile.cell)])continue;
            // Limit excessive detours by length and progress along the
            // road. A bend may swing past the point to line up with a join.
            const int dx=tile.cell.column-origin.column,dy=tile.cell.row-origin.row;
            const int reach=std::max(std::abs(dx),std::abs(dy));
            if(length>int(b-a)+2*reach+2)continue;
            const int drift=std::abs(i*int(b-a-1)-int(g-a)*(length-1))/(length-1);
            if(drift>reach+1)continue;
            const int score=cost+12*drift;
            auto& choice=best[index(tile.cell)];
            if(score<choice.cost)choice={score,section->left+middle+section->right};
        }
    }
    for(unsigned i=0;i<best.size();++i){
        const auto& candidate=best[i].codes;
        if(candidate.empty())continue;
        const GridCell delta{int(i%16)-origin.column,int(i/16)-origin.row};
        if(const auto move=reconnect(map,stretch,run,*section,candidate,delta))result.push_back(*move);
    }
    return result;
}

void extendStroke(std::vector<GridCell>& stroke,GridCell to){
    if(!inside(to))return;
    if(stroke.empty()){stroke.push_back(to);return;}
    // Mouse events may skip cells. Round absolute coordinates so drawing
    // the same line backwards visits the same squares in reverse order.
    const auto from=stroke.back();
    const int steps=std::max(std::abs(to.column-from.column),std::abs(to.row-from.row));
    for(int i=1;i<=steps;++i){
        const auto lerp=[&](int a,int b){return ((steps-i)*a+i*b+steps/2)/steps;};
        const GridCell cell{lerp(from.column,to.column),lerp(from.row,to.row)};
        const auto found=std::find(stroke.begin(),stroke.end(),cell);
        if(found==stroke.end())stroke.push_back(cell);
        else stroke.erase(found+1,stroke.end());
    }
}

namespace {
// Match a native straight or paired bend to consecutive painted cells.
// Exact matches cost zero. A rounded corner may skip or add a square,
// but both lines must stay within the requested distance of each other.
int separation(GridCell a,GridCell b){
    return std::max(std::abs(a.column-b.column),std::abs(a.row-b.row));
}
using FitCosts=std::array<int,7>; // at most three painted cells per tile
FitCosts fitStep(const std::vector<GridCell>& stroke,unsigned matched,const RoadPath& step,int tolerance){
    FitCosts costs;
    costs.fill(Route::unreachable);
    costs[0]=0;
    for(const auto& tile:step.tiles){
        FitCosts next;
        next.fill(Route::unreachable);
        for(unsigned i=0;i<costs.size();++i){
            if(costs[i]==Route::unreachable)continue;
            const auto pos=matched+i;
            if(pos&&separation(tile.cell,stroke[pos-1])<=tolerance)next[i]=std::min(next[i],costs[i]+4);
            int cost=costs[i];
            for(unsigned j=0;j<3&&pos+j<stroke.size()&&i+j+1<next.size();++j){
                const int d=separation(tile.cell,stroke[pos+j]);
                if(d>tolerance)break;
                cost+=d*d+(j?3:0);
                next[i+j+1]=std::min(next[i+j+1],cost);
            }
        }
        costs=next;
    }
    return costs;
}

Route fitStroke(const RoadSection& section,RoadRun run,const std::vector<GridCell>& stroke,int tolerance){
    struct Visit {
        unsigned at,matched;
        int cost;
        Occupied used;
        std::string codes;
        bool operator<(const Visit& other)const{return cost>other.cost;}
    };
    // Include progress along the stroke in the search state. A shortcut
    // across a drawn chicane must not count as visiting its two ends.
    std::vector<int> best(states*(stroke.size()+1),Route::unreachable);
    std::priority_queue<Visit> queue;
    best[section.entry]=0;
    queue.push({section.entry,0,0,section.blocked,{}});
    RoadPath step;
    while(!queue.empty()){
        const auto here=queue.top();queue.pop();
        if(here.cost!=best[here.matched*states+here.at])continue;
        if(here.at==section.exit){
            if(here.matched==stroke.size())return {here.cost,section.left+here.codes+section.right};
            continue;
        }
        for(char code:std::string_view(here.at%2?"Drl":"SrlRL")){
            step.tiles.clear();
            step.cursor={int(here.at/8%16),int(here.at/128)};
            step.heading=here.at%8;
            auto used=here.used;
            if(!append(step,run,code,0,used)||used.cells.count()>maxPieces)continue;
            const auto to=state(step.cursor,step.heading);
            const auto costs=fitStep(stroke,here.matched,step,tolerance);
            for(unsigned i=0;i<costs.size();++i){
                if(costs[i]==Route::unreachable)continue;
                const auto matched=here.matched+i;
                auto& previous=best[matched*states+to];
                if(here.cost+costs[i]>=previous)continue;
                previous=here.cost+costs[i];
                queue.push({to,matched,previous,used,here.codes+code});
            }
        }
    }
    return {};
}
}

DrawnRoad drawRoad(const LittleRampDraft& draft,const LittleRampMap& map,std::vector<GridCell> stroke){
    const auto& layout=map.layout;
    if(stroke.size()<3)throw std::invalid_argument("Draw a longer section between two road squares.");
    const auto from=map.at(stroke.front().column,stroke.front().row);
    const auto to=map.at(stroke.back().column,stroke.back().row);
    if(!from||!to||!elevationSegment(*from)||!elevationSegment(*to)||*from==*to)
        throw std::invalid_argument("Start and finish on two different pieces of solid road.");
    ElevationStretch stretch(*from,layout);
    stretch.extend(*to);
    const bool forward=stretch.first()==*from;
    if(!forward)std::reverse(stroke.begin(),stroke.end());
    const auto lead=layout.previous(16);
    if((stretch.contains(lead)&&stretch.last()!=lead)||(stretch.contains(16)&&stretch.first()!=16)||
       stretch.contains(previousPiece(takeoffSegment)))
        throw std::invalid_argument("Keep both ends on the same side of the start line and jump.");
    const auto run=layout.nativeIndex(stretch.first())>=layout.nativeIndex(16)&&
                   layout.nativeIndex(stretch.first())<layout.nativeIndex(jumpApproachSegment)?RoadRun::ToJump:RoadRun::ToGrid;
    const auto codes=roadCodes(layout,run);
    const auto old=traceRoad(layout,run,codes);
    const auto section=sectionFor(layout,stretch,run,old);
    if(!section)throw std::invalid_argument("Leave more room for turns. Include the whole banked bend or drop.");

    std::bitset<256> seen;
    for(const auto cell:stroke){
        const auto part=map.at(cell.column,cell.row);
        if(!inside(cell)||seen[index(cell)]||(part&&!stretch.contains(*part)))
            throw std::invalid_argument("The line crosses itself or the road outside this section.");
        seen.set(index(cell));
    }
    // A partial turn has a fixed lead-in or exit. Include those cells in
    // the fit instead of requiring the mouse to trace them exactly.
    unsigned first=0,last=unsigned(stroke.size());
    int fixedDistance=0;
    const auto cellAt=[&](unsigned i){return position(map.pieces[stretch.pieceAt(i)]);};
    while(first<stretch.size()&&first<last&&!(cellAt(first)==old.tiles[section->begin].cell)){
        fixedDistance=std::max(fixedDistance,separation(stroke[first],cellAt(first)));
        ++first;
    }
    for(unsigned i=stretch.size();i&&last>first&&!(cellAt(i-1)==old.tiles[section->end-1].cell);--i){
        fixedDistance=std::max(fixedDistance,separation(stroke[last-1],cellAt(i-1)));
        --last;
    }
    if(last<=first||fixedDistance>2)
        throw std::invalid_argument("Follow the fixed road at each end or include the whole bend.");
    const std::vector<GridCell> drawn(stroke.begin()+first,stroke.begin()+last);
    int tolerance=std::max(1,fixedDistance);
    auto route=fitStroke(*section,run,drawn,tolerance);
    if(route.codes.empty()&&tolerance==1){
        tolerance=2;
        route=fitStroke(*section,run,drawn,tolerance);
    }
    if(route.codes.empty())throw std::invalid_argument("The turns do not fit. Try wider corners or move the ends farther apart.");
    if(route.codes==codes)throw std::invalid_argument("That follows the existing road. Draw farther away from it.");
    const auto move=reconnect(map,stretch,run,*section,route.codes,{});
    if(!move)throw std::invalid_argument("The new section would break a fixed bend.");
    auto result=reshapeStretch(draft,map,stretch,*move);
    ElevationStretch selection(forward?move->first:move->last,result.layout);
    selection.extend(forward?move->last:move->first);
    return {std::move(result),selection,route.cost||fixedDistance?tolerance:0};
}

std::vector<RoadJoin> roadJoins(const LittleRampDraft& draft,const LittleRampMap& map,
                                const std::vector<GridCell>& stroke){
    std::vector<RoadJoin> joins;
    if(stroke.size()<2)return joins;
    const auto tip=stroke.back();
    for(unsigned i=0;i<map.layout.count();++i){
        const auto id=map.layout.pieceAt(i);
        if(!elevationSegment(id)||id==previousPiece(takeoffSegment))continue;
        const auto cell=position(map.pieces[id]);
        if(cell==stroke.front())continue;
        auto line=stroke;
        extendStroke(line,cell);
        // Dragging back erases cells. A suggested extension must never do so.
        if(line.size()<3||line.size()<stroke.size()||!std::equal(stroke.begin(),stroke.end(),line.begin()))continue;
        try{
            joins.push_back({cell,drawRoad(draft,map,std::move(line))});
        }catch(const std::invalid_argument&){
            // No legal road through these squares to this particular join.
        }
    }
    // Prefer a close join. Allow one extra square of travel for each
    // square of rounding it avoids. Break ties by straight-line distance.
    const auto rank=[&](const RoadJoin& join){
        const int dx=join.cell.column-tip.column,dy=join.cell.row-tip.row;
        return std::pair{join.cell==tip?0:separation(join.cell,tip)+join.road.tolerance,dx*dx+dy*dy};
    };
    const auto best=std::min_element(joins.begin(),joins.end(),[&](const auto& a,const auto& b){return rank(a)<rank(b);});
    if(best!=joins.begin())std::iter_swap(joins.begin(),best);
    return joins;
}
} // namespace scr::replay
