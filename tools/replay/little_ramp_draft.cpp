#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "little_ramp_draft.h"
#include "persistence/career_file_io.h"
#include "persistence/windows_file_path.h"
#include "race/native_race_initialization.h"
#include "state/draw_bridge_adapter.h"
#include "state/track_progress_adapter.h"
#include "render/near_track_geometry.h"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string>

namespace scr::replay {
namespace {
namespace geometry=state::drawBridge;
// Profile zero is shared by the flat straights, bends and jump gap. Assign
// each solid flat straight its own unused slot in the private Little Ramp
// database. Axis-aligned pieces need 9 samples, diagonals need 12.
struct StraightSlot {unsigned segment,profile,last;};
constexpr StraightSlot straights[]={
    {6,0x2c,8},{7,0x2d,8},{16,0x2e,8},{17,0x2f,8},{18,0x30,8},{19,0x34,8},{20,0x35,8},
    {21,0x36,8},{22,0x38,8},{23,0x39,8},
    {29,0x31,11},{30,0x32,11},{31,0x33,11},{37,0x37,11},{38,0x42,11}
};
// At the ends of a run, blend the shared height into the adjoining stock
// piece. Banked transitions need a separate private slot for each edge.
struct Transition {unsigned segment,left,right;};
constexpr Transition transitions[]={
    {5,0x3a,0x3a},{8,0x3b,0x3b},{15,0x3c,0x3c},{24,0x3d,0x3e},
    {28,0x54,0x55},{32,0x4c,0x4c},{36,0x59,0x59},{39,0x5f,0x60}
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
        if(key!=pointKey(segment,sample)||value < -maximumOffset||value>maximumOffset||
           (!value&&(!sample||sample==lastPoint(segment))))
            throw std::invalid_argument("Invalid Little Ramp elevation point");
    }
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
    // Each sample is an unsigned value relative to a per-edge base. Rebase
    // each edge independently so dips and banked transitions stay in range.
    const auto writeEdge=[&](unsigned segment,unsigned slot,bool alternate,const std::vector<int>& delta){
        auto& ids=alternate?track.alternateGeometry:track.primaryGeometry;
        auto& base=(alternate?track.alternateBase:track.primaryBase)[segment];
        const unsigned old=profileStart(memory,ids[segment]&0x7f);
        const auto start=profileStart(memory,slot);
        if(profileStart(memory,slot+1)<start+delta.size())
            throw std::runtime_error("Little Ramp profile slot too short");
        std::vector<int> heights;
        for(unsigned i=0;i<delta.size();++i)
            heights.push_back(compactHeight(memory.at(old+i))+delta[i]);
        const int floor=*std::min_element(heights.begin(),heights.end());
        for(unsigned i=0;i<heights.size();++i){
            const bool edge=(memory[old+i]&0x80)||(i>0&&i+1<heights.size());
            track.geometry.at(start-0x1ef82+i)=encodeSample(heights[i]-floor,edge);
        }
        ids[segment]=std::uint8_t(slot|(ids[segment]&0x80));
        base=std::uint16_t(base+32*floor);
    };
    const auto apply=[&](unsigned segment,unsigned left,unsigned right,const std::vector<int>& delta){
        const auto c=loadTrackSegmentConfiguration(track,std::uint8_t(segment));
        if((c.format&0x80)||c.mode+1u!=delta.size()||(left==right&&c.primaryOffset!=c.alternateOffset))
            throw std::runtime_error("Unexpected Little Ramp edge geometry");
        if(used.at(left)||used.at(right))throw std::runtime_error("Little Ramp height profile already in use");
        used[left]=used[right]=true;
        writeEdge(segment,left,false,delta);
        writeEdge(segment,right,true,delta);
    };
    for(const auto [segment,slot,last]:straights){
        if(!draft.modified(segment))continue;
        const auto delta=draft.profile(segment);
        for(unsigned i=1;i<last;++i)if(draft.pinned(segment,i))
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
    if(value < -maximumOffset||value>maximumOffset)throw std::invalid_argument("Invalid straight height");
    if(!value){
        points.erase(key);
        if(!sample||sample==lastPoint(segment)||height(segment,sample)==0)return;
    }
    points[key]=value;
}
void LittleRampDraft::release(unsigned segment,unsigned sample){
    points.erase(pointKey(segment,sample));
}
void LittleRampDraft::reset(unsigned segment){
    if(!straightSegment(segment)){setHeight(segment,0,0);return;}
    for(unsigned i=0;i<=lastPoint(segment);++i)release(segment,i);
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
    if(!(in>>format)||(format!="little-ramp-v1"&&format!="little-ramp-v2"&&format!="little-ramp-v3"))
        throw std::runtime_error("Expected a Little Ramp v1, v2 or v3 draft");
    LittleRampDraft result{readSteps(in,"crest-steps"),readSteps(in,"landing-steps")};
    std::string key;
    while(in>>key){
        int piece{},point{},value{};
        if(!(in>>piece)||piece<1||!straightSegment(piece-1))throw std::runtime_error("Expected a straight piece number");
        const auto segment=unsigned(piece-1);
        if(format=="little-ramp-v2"&&key=="straight"){
            if(!(in>>value)||!value||value < -maximumHillSteps||value>maximumHillSteps)
                throw std::runtime_error("Expected a nonzero straight height in -4..4");
            point=int(centrePoint(segment))+1;
            value*=hillStepHeight;
        }else if(format!="little-ramp-v3"||key!="point"||!(in>>point>>value)||point<1)
            throw std::runtime_error("Invalid Little Ramp draft entry");
        if(!result.points.emplace(pointKey(segment,point-1),value).second)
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
    const bool legacy=std::all_of(draft.points.begin(),draft.points.end(),[](const auto& item){
        const auto [segment,sample]=item.first;
        return sample==centrePoint(segment)&&item.second&&item.second%hillStepHeight==0;
    });
    std::string text=draft.points.empty()?"little-ramp-v1\n":legacy?"little-ramp-v2\n":"little-ramp-v3\n";
    text+="crest-steps "+std::to_string(draft.takeoff)+"\nlanding-steps "+std::to_string(draft.landing)+"\n";
    for(const auto& [key,value]:draft.points){
        const auto [segment,sample]=key;
        if(legacy)text+="straight "+std::to_string(segment+1)+" "+std::to_string(value/hillStepHeight)+"\n";
        else text+="point "+std::to_string(segment+1)+" "+std::to_string(sample+1)+" "+std::to_string(value)+"\n";
    }
    std::string error;
    if(!runtime::career_files::atomicWrite(std::filesystem::absolute(path),{text.begin(),text.end()},error))
        throw std::runtime_error(error);
}

runtime::NativeStartupData buildLittleRampDraft(const std::filesystem::path& pack,const LittleRampDraft& draft){
    validate(draft);
    auto data=runtime::startNativeGame(pack);
    const auto crest=profileStart(*data.memory,0x29);
    const auto landing=profileStart(*data.memory,0x2a);
    for(unsigned section=1;section<=7;++section)
        raiseSample(*data.memory,crest,section,int(section)*draft.takeoff);
    for(unsigned section=1;section<=10;++section)
        raiseSample(*data.memory,landing,section,int(11-section)*draft.landing);
    if(!draft.points.empty()){
        // Install the private profiles before car placement and warm-up.
        initializeNativeTrack(*data.memory,0);
        shapeStraights(*data.memory,draft);
        runtime::initializeNativeRace(*data.memory);
    }else runtime::initializeNativePractice(*data.memory,0);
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
void ElevationStretch::reset(LittleRampDraft& draft)const{
    for(unsigned i=first();i<=last();++i)draft.reset(i);
}
void ElevationStretch::shape(LittleRampDraft& draft,unsigned segment,unsigned point,int height)const{
    // Shift-drag moves the existing shape, tapering the adjustment to zero
    // at the outer ends. Leave automatic samples free to follow their slope.
    const auto stride=lastPoint(first());
    const auto focus=(segment-first())*stride+point;
    const auto last=lastIndex();
    const int delta=height-draft.height(segment,point);
    if(!delta)return;
    for(unsigned i=1;i<last;++i){
        const auto s=first()+i/stride,p=i%stride;
        if(i==focus||(p&&!draft.pinned(s,p)))continue;
        const auto amount=i<focus?interpolate(0,delta,i,focus):interpolate(delta,0,i-focus,last-focus);
        if(!amount)continue;
        const int value=std::clamp(draft.height(s,p)+amount,-maximumOffset,maximumOffset);
        // A pin moved to zero must stay fixed while the next join moves.
        if(p)draft.points.at({s,p})=value;
        else draft.setHeight(s,p,value);
    }
    draft.setHeight(segment,point,height);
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
