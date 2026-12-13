#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "little_ramp_draft.h"
#include "persistence/career_file_io.h"
#include "persistence/windows_file_path.h"
#include "presentation/native_track_preview.h"
#include "race/native_race_initialization.h"
#include "state/draw_bridge_adapter.h"
#include "state/track_progress_adapter.h"
#include "render/near_track_geometry.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace scr::replay {
namespace {
namespace geometry=state::drawBridge;
// Each start below reserves enough consecutive unused profile bytes in
// Little Ramp's private database for two bytes per sample, including both
// edges of the banked approaches. Stock profile zero stays shared and intact.
struct StraightSlot {unsigned segment,profile,last;int height;};
constexpr StraightSlot straights[]={
    {6,0x2c,8,234},{7,0x2e,8,234},
    {16,0x30,8,40},{17,0x35,8,40},{18,0x37,8,40},{19,0x38,8,40},
    {20,0x3a,8,40},{21,0x3c,8,40},{22,0x3e,8,40},{23,0x40,8,40},
    {29,0x32,11,40},{30,0x42,11,40},{31,0x49,11,40},{37,0x4f,11,40},{38,0x5c,11,40}
};
// At the ends of a run, blend the shared height into the adjoining stock
// piece. Banked transitions need a separate private slot for each edge.
struct Transition {unsigned segment,left,right;};
constexpr Transition transitions[]={
    {5,0x44,0x44},{8,0x46,0x46},{15,0x5f,0x5f},{24,0x60,0x61},
    {28,0x54,0x56},{32,0x4c,0x4c},{36,0x59,0x59},{39,0x0b,0x11}
};

LittleRampDraft::Point pointKey(unsigned segment,unsigned sample){
    const auto last=lastPoint(segment);
    if(sample>last)throw std::invalid_argument("Point outside Little Ramp straight");
    if(sample==last&&straightSegment(segment+1))return {segment+1,0};
    return {segment,sample};
}
int interpolate(int a,int b,int t,int length){
    const int value=a*(length-t)+b*t;
    return (value+(value<0?-length/2:length/2))/length;
}

int readSteps(std::istream& in,const char* label){
    std::string key;
    int steps{};
    if(!(in>>key>>steps)||key!=label||steps<0||steps>maximumRampSteps)
        throw std::runtime_error(std::string("Little Ramp draft expects ")+label+" followed by 0..4");
    return steps;
}

// Little Ramp uses these profiles on both road edges of segments 33 and 35.
// Each profile has 12 samples. Keep both segment seams and the original gap
// flags. A height step is one 32-unit increment in the native compact encoding.
unsigned profileStart(const NativeMemory& memory,unsigned profile){
    return geometry::geometryAddress(geometry::readWord(memory,0x1efa2+2*profile));
}
int compactHeight(std::uint8_t sample){return ((sample&15)<<3)|((sample>>4)&7);}
std::uint8_t encodeSample(int height,bool edge){
    if(height<0||height>127)throw std::runtime_error("Little Ramp height exceeds the compact profile");
    return std::uint8_t((edge?0x80:0)|((height&7)<<4)|(height>>3));
}
void raiseSample(NativeMemory& memory,unsigned start,unsigned section,int steps){
    auto& sample=memory.at(start+section);
    sample=encodeSample(compactHeight(sample)+steps,(sample&0x80)!=0);
}
void validate(const LittleRampDraft& draft){
    if(draft.takeoff<0||draft.takeoff>maximumRampSteps||draft.landing<0||draft.landing>maximumRampSteps)
        throw std::invalid_argument("Little Ramp heights must be in the range 0..4");
    for(const auto& [key,value]:draft.points){
        const auto [segment,sample]=key;
        if(key!=pointKey(segment,sample)||value!=clampOffset(segment,value)||
           (!value&&(!sample||sample==lastPoint(segment))))
            throw std::invalid_argument("Invalid Little Ramp elevation point");
    }
    for(const auto& [key,value]:draft.samples){
        const auto [segment,sample]=key;
        if(!sample||sample>=lastPoint(segment)||draft.points.count(key)||value!=clampOffset(segment,value))
            throw std::invalid_argument("Invalid Little Ramp automatic sample");
    }
}
bool hasSamples(const LittleRampDraft& draft,unsigned segment){
    const auto it=draft.samples.lower_bound({segment,0});
    return it!=draft.samples.end()&&it->first.first==segment;
}
// A manual edit restores normal interpolation up to the next pin or join
// on either side. A shared end affects the two pieces that meet there.
void clearSpan(LittleRampDraft& draft,LittleRampDraft::Point key){
    if(draft.samples.empty())return;
    const auto clear=[&](unsigned s,unsigned p){
        draft.samples.erase({s,p});
        for(unsigned i=p;i>1&&!draft.pinned(s,i-1);--i)draft.samples.erase({s,i-1});
        for(unsigned i=p+1;i<lastPoint(s)&&!draft.pinned(s,i);++i)draft.samples.erase({s,i});
    };
    const auto [s,p]=key;
    clear(s,p);
    if(!p&&straightSegment(s-1))clear(s-1,lastPoint(s-1));
}
bool centreOnly(const LittleRampDraft& draft,unsigned segment){
    const auto centre=centrePoint(segment);
    for(unsigned i=0;i<=lastPoint(segment);++i)
        if(i!=centre&&draft.pinned(segment,i))return false;
    return draft.pinned(segment,centre);
}

void shapeStraights(NativeMemory& memory,const LittleRampDraft& draft){
    auto track=state::memory::decodeTrackGeometry(memory);
    TrackProfileMask retained{};
    if(track.segmentCount!=44)throw std::runtime_error("Unexpected Little Ramp layout");
    std::array<bool,128> used{};
    for(unsigned i=0;i<track.segmentCount;++i){
        used[track.primaryGeometry[i]&0x7f]=true;
        used[track.alternateGeometry[i]&0x7f]=true;
    }
    // Both edges use the format bit of the primary profile. Reserve them
    // together, checking every slot spanned by a wide (16-bit) profile.
    const auto reserve=[&](unsigned slot,unsigned bytes){
        const auto end=profileStart(memory,slot)+bytes;
        while(true){
            if(used.at(slot))throw std::runtime_error("Little Ramp height profile already in use");
            used[slot]=true;
            const auto next=profileStart(memory,slot+1);
            if(next<=profileStart(memory,slot))throw std::runtime_error("Invalid Little Ramp profile span");
            if(next>=end)break;
            ++slot;
        }
    };
    const auto apply=[&](unsigned segment,unsigned left,unsigned right,const std::vector<int>& delta){
        const auto c=loadTrackSegmentConfiguration(track,std::uint8_t(segment));
        if((c.format&0x80)||c.mode+1u!=delta.size()||(left==right&&c.primaryOffset!=c.alternateOffset))
            throw std::runtime_error("Unexpected Little Ramp edge geometry");
        const auto edgeHeights=[&](unsigned offset){
            std::vector<int> heights;
            for(unsigned i=0;i<delta.size();++i)
                heights.push_back(compactHeight(memory.at(offset+i))+delta[i]);
            return heights;
        };
        const auto primary=edgeHeights(geometry::geometryAddress(c.primaryOffset));
        const auto alternate=edgeHeights(geometry::geometryAddress(c.alternateOffset));
        const auto needsWords=[](const std::vector<int>& heights){
            const auto bounds=std::minmax_element(heights.begin(),heights.end());
            return *bounds.second-*bounds.first>127;
        };
        const bool wide=needsWords(primary)||needsWords(alternate);
        const auto bytes=unsigned(delta.size())*(wide?2:1);
        reserve(left,bytes);
        if(left!=right)reserve(right,bytes);
        const auto writeEdge=[&](unsigned slot,bool second,const std::vector<int>& heights){
            auto& id=(second?track.alternateGeometry:track.primaryGeometry)[segment];
            auto& base=(second?track.alternateBase:track.primaryBase)[segment];
            const auto old=profileStart(memory,id&0x7f);
            auto out=profileStart(memory,slot)-0x1ef82;
            const int floor=*std::min_element(heights.begin(),heights.end());
            for(unsigned i=0;i<heights.size();++i){
                const bool edge=(memory[old+i]&0x80)||(i>0&&i+1<heights.size());
                const int height=heights[i]-floor;
                const int absolute=base+32*heights[i];
                if(absolute<32*groundHeight||absolute>32*maximumHeight)
                    throw std::runtime_error("Little Ramp edge outside the driving height range");
                if(wide){
                    const unsigned word=(edge?0x8000u:0u)|unsigned(height*32);
                    track.geometry.at(out++)=std::uint8_t(word>>8);
                    track.geometry.at(out++)=std::uint8_t(word);
                }else track.geometry.at(out++)=encodeSample(height,edge);
            }
            id=std::uint8_t(slot|(second?(id&0x80):(wide?0x80:0)));
            base=std::uint16_t(base+32*floor);
        };
        writeEdge(left,false,primary);
        writeEdge(right,true,alternate);
    };
    for(const auto [segment,slot,last,height]:straights){
        if(!draft.modified(segment))continue;
        if(track.primaryBase[segment]!=height*32||track.alternateBase[segment]!=height*32)
            throw std::runtime_error("Unexpected Little Ramp straight height");
        const auto delta=draft.profile(segment);
        const bool shaped=hasSamples(draft,segment);
        for(unsigned i=1;i<last;++i)if(shaped||draft.pinned(segment,i))
            retained[segment]|=std::uint16_t(1u<<i);
        if(last%2&&centreOnly(draft,segment))retained[segment]|=std::uint16_t(1u<<(last/2));
        apply(segment,slot,slot,delta);
    }
    for(const auto [segment,left,right]:transitions){
        const int entry=straightSegment(segment-1)?draft.height(segment-1,lastPoint(segment-1)):0;
        const int exit=straightSegment(segment+1)?draft.height(segment+1,0):0;
        if(!entry&&!exit)continue;
        const int last=loadTrackSegmentConfiguration(track,std::uint8_t(segment)).mode;
        std::vector<int> delta;
        for(int i=0;i<=last;++i)delta.push_back(interpolate(entry,exit,i,last));
        // Preserve the cache's special sample for stock profile 0x25
        // after this edge moves to its private profile.
        if(track.primaryGeometry[segment]==0x25)retained[segment]|=1u<<6;
        apply(segment,left,right,delta);
    }
    state::memory::encodeTrackGeometry(memory,track);
    rebuildNativeTrackGeometryCache(memory,retained);
}
}

bool straightSegment(unsigned segment){
    for(const auto& slot:straights)if(slot.segment==segment)return true;
    return false;
}
int stockHeight(unsigned segment){
    for(const auto& slot:straights)if(slot.segment==segment)return slot.height;
    throw std::invalid_argument("Expected an editable Little Ramp straight");
}
int clampOffset(unsigned segment,int offset){
    const int base=stockHeight(segment);
    return std::clamp(offset,groundHeight-base,maximumHeight-base);
}
unsigned lastPoint(unsigned segment){
    for(const auto& slot:straights)if(slot.segment==segment)return slot.last;
    throw std::invalid_argument("Expected an editable Little Ramp straight");
}
unsigned centrePoint(unsigned segment){return (lastPoint(segment)+1)/2;}

bool LittleRampDraft::pinned(unsigned segment,unsigned sample)const{
    return points.count(pointKey(segment,sample))!=0;
}
bool LittleRampDraft::modified(unsigned segment)const{
    if(segment==takeoffSegment)return takeoff!=0;
    if(segment==landingSegment)return landing!=0;
    if(hasSamples(*this,segment))return true;
    if(straightSegment(segment))
        for(unsigned i=0;i<=lastPoint(segment);++i)if(pinned(segment,i))return true;
    return false;
}
std::vector<int> LittleRampDraft::profile(unsigned segment)const{
    const auto last=lastPoint(segment);
    std::vector<int> result(last+1);
    unsigned previous=0;
    for(unsigned i=0;i<=last;++i){
        const auto it=points.find(pointKey(segment,i));
        if(it!=points.end())result[i]=it->second;
        else if(i!=last)continue;
        for(unsigned k=previous+1;k<i;++k)
            result[k]=interpolate(result[previous],result[i],k-previous,i-previous);
        previous=i;
    }
    // A lone centre handle keeps the exact rounded v2 hill or dip. Other
    // profiles interpolate between the authored points in driving order.
    if(centreOnly(*this,segment)){
        const int rise=result[centrePoint(segment)];
        const int span=int(last/2)-1,denominator=span*span*span;
        for(unsigned i=0;i<=last;++i){
            const int t=std::max(0,int(std::min(i,last-i))-1);
            const int weight=t*t*(3*span-2*t);
            const int magnitude=(std::abs(rise)*weight+denominator/2)/denominator;
            result[i]=rise<0?-magnitude:magnitude;
        }
    }
    for(auto it=samples.lower_bound({segment,0});it!=samples.end()&&it->first.first==segment;++it)
        result.at(it->first.second)=it->second;
    return result;
}
int LittleRampDraft::height(unsigned segment,unsigned sample)const{
    if(segment==takeoffSegment)return takeoff;
    if(segment==landingSegment)return landing;
    return profile(segment).at(sample);
}
void LittleRampDraft::setHeight(unsigned segment,unsigned sample,int value){
    if(segment==takeoffSegment||segment==landingSegment){
        if(value<0||value>maximumRampSteps)throw std::invalid_argument("Invalid ramp height");
        (segment==takeoffSegment?takeoff:landing)=value;
        return;
    }
    const auto key=pointKey(segment,sample);
    if(value!=clampOffset(segment,value))throw std::invalid_argument("Invalid straight height");
    clearSpan(*this,key);
    if(!value){
        points.erase(key);
        if(!sample||sample==lastPoint(segment)||height(segment,sample)==0)return;
    }
    points[key]=value;
}
void LittleRampDraft::release(unsigned segment,unsigned sample){
    const auto key=pointKey(segment,sample);
    if(points.erase(key))clearSpan(*this,key);
}
void LittleRampDraft::reset(unsigned segment){
    if(!straightSegment(segment)){setHeight(segment,0,0);return;}
    for(unsigned i=0;i<=lastPoint(segment);++i){
        samples.erase({segment,i});
        release(segment,i);
    }
}
LittleRampDraft LittleRampDraft::forJumpTest()const{
    // Include the join into E10 in the recorded approach. Leave its
    // interior and the rest of the edited road available for the driver.
    auto jump=*this;
    for(unsigned i=16;i<jumpApproachSegment;++i)if(straightSegment(i))jump.reset(i);
    return jump;
}

LittleRampDraft readLittleRampDraft(const std::filesystem::path& draft){
    std::ifstream in(draft);
    if(!in)throw std::runtime_error("Cannot open the Little Ramp draft file");
    std::string format;
    if(!(in>>format)||(format!="little-ramp-v1"&&format!="little-ramp-v2"&&
                       format!="little-ramp-v3"&&format!="little-ramp-v4"))
        throw std::runtime_error("Expected a Little Ramp v1 to v4 draft");
    LittleRampDraft result{readSteps(in,"crest-steps"),readSteps(in,"landing-steps")};
    std::string key;
    while(in>>key){
        int piece{},point{},value{};
        if(!(in>>piece)||piece<1||!straightSegment(piece-1))throw std::runtime_error("Expected a straight piece number");
        const auto segment=unsigned(piece-1);
        const bool automatic=format=="little-ramp-v4"&&key=="auto";
        if(format=="little-ramp-v2"&&key=="straight"){
            if(!(in>>value)||!value||value < -maximumHillSteps||value>maximumHillSteps)
                throw std::runtime_error("Expected a nonzero straight height in -4..4");
            point=int(centrePoint(segment))+1;
            value*=hillStepHeight;
        }else if((format!="little-ramp-v3"&&format!="little-ramp-v4")||
                 (!automatic&&key!="point")||!(in>>point>>value)||point<1)
            throw std::runtime_error("Invalid Little Ramp draft entry");
        auto& entries=automatic?result.samples:result.points;
        if(!entries.emplace(pointKey(segment,point-1),value).second)
            throw std::runtime_error("Duplicate Little Ramp elevation point or join");
    }
    validate(result);
    return result;
}

void saveLittleRampDraft(const std::filesystem::path& path,LittleRampDraft expected,LittleRampDraft draft){
    validate(draft);
    // Hold the transaction across the compare and atomic rename. Windows
    // removes this sidecar even if the editor exits in the middle of a save.
    const auto lockPath=runtime::windowsFilePath(path).wstring()+L".edit-lock";
    const auto handle=CreateFileW(lockPath.c_str(),GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,
        FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr);
    if(handle==INVALID_HANDLE_VALUE)throw std::runtime_error("Cannot lock the draft for saving. Check file access and retry.");
    const std::unique_ptr<void,decltype(&CloseHandle)> lock(handle,CloseHandle);
    if(!(readLittleRampDraft(path)==expected))
        throw std::runtime_error("The draft file changed. Choose Back and press R to reload it before editing.");
    const bool legacy=draft.samples.empty()&&std::all_of(draft.points.begin(),draft.points.end(),[](const auto& item){
        const auto [segment,sample]=item.first;
        return sample==centrePoint(segment)&&item.second&&std::abs(item.second)<=legacyHillOffset&&item.second%hillStepHeight==0;
    });
    std::string text=!draft.samples.empty()?"little-ramp-v4\n":draft.points.empty()?"little-ramp-v1\n":
                     legacy?"little-ramp-v2\n":"little-ramp-v3\n";
    text+="crest-steps "+std::to_string(draft.takeoff)+"\nlanding-steps "+std::to_string(draft.landing)+"\n";
    for(const auto& [key,value]:draft.points){
        const auto [segment,sample]=key;
        if(legacy)text+="straight "+std::to_string(segment+1)+" "+std::to_string(value/hillStepHeight)+"\n";
        else text+="point "+std::to_string(segment+1)+" "+std::to_string(sample+1)+" "+std::to_string(value)+"\n";
    }
    for(const auto& [key,value]:draft.samples)
        text+="auto "+std::to_string(key.first+1)+" "+std::to_string(key.second+1)+" "+std::to_string(value)+"\n";
    std::string error;
    if(!runtime::career_files::atomicWrite(std::filesystem::absolute(path),{text.begin(),text.end()},error))
        throw std::runtime_error(error);
}

runtime::NativeStartupData buildLittleRampDraft(const std::filesystem::path& pack,const LittleRampDraft& draft,
                                               runtime::NativeTrackPreview* preview){
    validate(draft);
    auto data=runtime::startNativeGame(pack);
    const auto crest=profileStart(*data.memory,0x29);
    const auto landing=profileStart(*data.memory,0x2a);
    for(unsigned section=1;section<=7;++section)
        raiseSample(*data.memory,crest,section,int(section)*draft.takeoff);
    for(unsigned section=1;section<=10;++section)
        raiseSample(*data.memory,landing,section,int(11-section)*draft.landing);
    initializeNativeTrack(*data.memory,0);
    if(!draft.points.empty()||!draft.samples.empty())shapeStraights(*data.memory,draft);
    // As in the Practice menu, render before car placement. The overview
    // retains the low position bits, so a grid start would skip column A.
    if(preview)preview->load(*data.memory);
    runtime::initializeNativeRace(*data.memory);
    return data;
}
runtime::NativeStartupData loadLittleRampDraft(const std::filesystem::path& pack,const std::filesystem::path& path){
    return buildLittleRampDraft(pack,readLittleRampDraft(path));
}

LittleRampMap::LittleRampMap(const runtime::NativeMemory& memory){
    const auto data=state::trackProgress::readData(memory);
    startLine=memory[0x1ca32];
    // A centred, unrotated view keeps all grid coordinates in the signed
    // camera range. Detailed strips include pieces omitted by the far mesh.
    TrackProgressState camera{};
    camera.viewX=8;camera.viewZ=8;
    for(unsigned i=0;i<data.track.segmentCount;++i){
        const int cell=data.segmentCoordinates[i];
        const auto config=loadTrackSegmentConfiguration(data.track,std::uint8_t(i));
        MapPiece piece{cell%16,15-cell/16,(config.steeringFlags&0x80)!=0,false,{},{}};
        const auto strips=buildDetailedTrackDepth(data,camera,std::uint8_t(i));
        if(strips.empty())throw std::runtime_error("Missing Little Ramp map geometry");
        const auto append=[&](const RenderCameraRelative& left,const RenderCameraRelative& right){
            // One cell spans 128 world units. The renderer halves vertical distances.
            piece.samples.push_back({8+(left.side+right.side)/256,8-(left.forward+right.forward)/256,
                                     -(left.down+right.down)});
            if(left.down!=right.down)piece.banked=true;
        };
        append(strips.front()[0],strips.front()[1]);
        for(const auto& strip:strips)append(strip[3],strip[2]);
        // Keep the logical jump cells clickable across the gap, but display
        // only solid road in the profile, ending and starting at the two lips.
        if(i!=gapSegment){
            const unsigned first=i==landingSegment?1:0;
            const unsigned last=i==takeoffSegment?7:config.mode;
            for(unsigned section=first;section<=last;++section)
                piece.profile.push_back(piece.samples.at(section).elevation);
        }
        pieces.push_back(std::move(piece));
    }
}

std::optional<unsigned> LittleRampMap::at(int column,int row)const{
    for(unsigned i=0;i<pieces.size();++i)
        if(pieces[i].column==column&&pieces[i].row==row)return i;
    return std::nullopt;
}

bool MapPiece::profileReversed()const{
    const auto& entry=samples.front();
    const auto& exit=samples.back();
    return vertical()?entry.y>exit.y:entry.x>exit.x;
}
unsigned MapPiece::graphIndex(unsigned index)const{
    return profileReversed()?unsigned(profile.size()-1)-index:index;
}
std::array<ProfileEnd,2> LittleRampMap::profileEnds(unsigned segment)const{
    const auto& piece=pieces.at(segment);
    const auto count=unsigned(pieces.size());
    const auto previous=(segment+count-1)%count,next=(segment+1)%count;
    // The gap has no road surface. Its two labels describe the separate lips.
    const bool gap=segment==gapSegment;
    ProfileEnd entry{previous,gap?pieces[previous].profile.back():piece.profile.front()};
    ProfileEnd exit{next,gap?pieces[next].profile.front():piece.profile.back()};
    if(piece.profileReversed())std::swap(entry,exit);
    return {entry,exit};
}

bool ElevationStretch::extend(unsigned segment){
    if(!straightSegment(anchor_)||!straightSegment(segment))return false;
    for(unsigned i=std::min(anchor_,segment);i<=std::max(anchor_,segment);++i)
        if(!straightSegment(i)||lastPoint(i)!=lastPoint(anchor_))return false;
    tip_=segment;
    return true;
}
bool ElevationStretch::modified(const LittleRampDraft& draft)const{
    for(unsigned i=first();i<=last();++i)if(draft.modified(i))return true;
    return false;
}
bool ElevationStretch::hasPins(const LittleRampDraft& draft)const{
    if(!straightSegment(first()))return false;
    for(const auto& [point,value]:draft.points)
        if(contains(point.first)&&point.second&&point.second<lastPoint(point.first))return true;
    return false;
}
void ElevationStretch::unpinAll(LittleRampDraft& draft)const{
    if(!straightSegment(first()))return;
    for(unsigned i=first();i<=last();++i)
        for(unsigned p=1;p<lastPoint(i);++p)draft.release(i,p);
}
void ElevationStretch::reset(LittleRampDraft& draft)const{
    for(unsigned i=first();i<=last();++i)draft.reset(i);
}
namespace {
struct Knot {int x,y;double slope{};};

// Monotone cubic Hermite interpolation. Use a shared tangent through
// climbs, and ease to horizontal at the ends, peaks and valleys. The
// weighted harmonic mean handles uneven spacing without overshooting.
std::vector<int> smoothHeights(std::vector<Knot> knots){
    for(std::size_t i=1;i+1<knots.size();++i){
        auto& k=knots[i];
        const double left=k.x-knots[i-1].x,right=knots[i+1].x-k.x;
        const double a=(k.y-knots[i-1].y)/left,b=(knots[i+1].y-k.y)/right;
        if(a*b>0)k.slope=3*(left+right)/((left+2*right)/a+(2*left+right)/b);
    }
    std::vector<int> values(knots.back().x+1);
    for(std::size_t i=1;i<knots.size();++i){
        const auto& a=knots[i-1];
        const auto& b=knots[i];
        const double length=b.x-a.x;
        for(int x=a.x;x<=b.x;++x){
            const double t=(x-a.x)/length;
            const double rise=(b.y-a.y)*t*t*(3-2*t);
            const double tangent=length*t*(1-t)*((1-t)*a.slope-t*b.slope);
            values[x]=int(std::lround(a.y+rise+tangent));
        }
    }
    return values;
}
void replaceSamples(LittleRampDraft& draft,unsigned segment,const std::vector<int>& values,unsigned offset=0){
    const auto last=lastPoint(segment);
    for(unsigned p=1;p<last;++p)draft.samples.erase({segment,p});
    const auto ordinary=draft.profile(segment);
    for(unsigned p=1;p<last;++p){
        const auto value=values.at(offset+p);
        if(!draft.pinned(segment,p)&&value!=ordinary[p])draft.samples[{segment,p}]=value;
    }
}
void applyHeights(const ElevationStretch& stretch,LittleRampDraft& draft,const std::vector<int>& values){
    const auto stride=lastPoint(stretch.first());
    // Recalculate each shared join exactly once, before fitting the interiors.
    for(unsigned s=stretch.first()+1;s<=stretch.last();++s)
        draft.setHeight(s,0,values.at((s-stretch.first())*stride));
    for(unsigned s=stretch.first();s<=stretch.last();++s)
        replaceSamples(draft,s,values,(s-stretch.first())*stride);
}
}
void ElevationStretch::smooth(LittleRampDraft& draft)const{
    if(!straightSegment(first()))return;
    const auto stride=lastPoint(first());
    const bool useJoins=!hasPins(draft);
    std::vector<Knot> knots{{0,draft.height(first(),0)}};
    for(unsigned i=1;i<lastIndex();++i){
        const auto s=first()+i/stride,p=i%stride;
        // Keep a hill built entirely from joins when there are no orange pins.
        if(p==0?useJoins:draft.pinned(s,p))knots.push_back({int(i),draft.height(s,p)});
    }
    knots.push_back({int(lastIndex()),draft.height(last(),stride)});
    applyHeights(*this,draft,smoothHeights(std::move(knots)));
}
void ElevationStretch::flatten(LittleRampDraft& draft)const{
    if(!straightSegment(first()))return;
    const int a=draft.height(first(),0),b=draft.height(last(),lastPoint(last()));
    const int length=int(lastIndex());
    // Round once across the whole run, even when the grade is fractional.
    std::vector<int> values;
    for(int i=0;i<=length;++i)values.push_back(interpolate(a,b,i,length));
    unpinAll(draft);
    applyHeights(*this,draft,values);
}
void ElevationStretch::shape(LittleRampDraft& draft,unsigned segment,unsigned point,int height)const{
    // Shift-drag moves the existing shape, tapering the adjustment to zero
    // at the outer ends. Leave automatic samples free to follow their slope.
    const auto stride=lastPoint(first());
    const auto focus=(segment-first())*stride+point;
    const auto length=lastIndex();
    const int delta=height-draft.height(segment,point);
    if(!delta)return;
    const auto adjustment=[&](unsigned i){
        if(i==focus)return delta;
        return i<focus?interpolate(0,delta,i,focus):interpolate(delta,0,i-focus,length-focus);
    };
    // Carry previously sculpted curves along with a Shift-drag.
    std::map<unsigned,std::vector<int>> curves;
    for(unsigned s=first();s<=last();++s)if(hasSamples(draft,s)){
        auto& values=curves[s];
        values=draft.profile(s);
        for(unsigned p=1;p<stride;++p)
            values[p]=clampOffset(s,values[p]+adjustment((s-first())*stride+p));
    }
    for(unsigned i=1;i<length;++i){
        const auto s=first()+i/stride,p=i%stride;
        if(i==focus||(p&&!draft.pinned(s,p)))continue;
        const auto amount=adjustment(i);
        if(!amount)continue;
        const int value=clampOffset(s,draft.height(s,p)+amount);
        // A pin moved to zero must stay fixed while the next join moves.
        if(p)draft.points.at({s,p})=value;
        else draft.setHeight(s,p,value);
    }
    draft.setHeight(segment,point,height);
    for(const auto& [s,values]:curves)replaceSamples(draft,s,values);
}
unsigned ElevationStretch::segmentAt(const LittleRampMap& map,unsigned column)const{
    return map.pieces[first()].profileReversed()?last()-column:first()+column;
}
LittleRampDraft::Point ElevationStretch::pointAt(const LittleRampMap& map,unsigned index)const{
    // Count each shared join once, as the entry of the next piece in
    // driving order. Keep both outer handles inside the selected run.
    const auto stride=lastPoint(first());
    const auto distance=map.pieces[first()].profileReversed()?lastIndex()-index:index;
    const auto offset=std::min(distance/stride,size()-1);
    return {first()+offset,distance-offset*stride};
}
unsigned ElevationStretch::indexOf(const LittleRampMap& map,unsigned segment,unsigned point)const{
    const auto distance=(segment-first())*lastPoint(first())+point;
    return map.pieces[first()].profileReversed()?lastIndex()-distance:distance;
}
} // namespace scr::replay
