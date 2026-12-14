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
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace scr::replay {
namespace {
namespace geometry=state::drawBridge;
// Slots span enough unused bytes for both compact and wide profiles.
// Each bank value is the vertical distance from the stock centre line
// to either road edge. Both arrays follow the direction of the lap.
using Heights=std::array<int,14>;
constexpr Heights level(int height){
    Heights values{};
    for(auto& value:values)value=height;
    return values;
}
struct ElevationSlot {
    unsigned segment,left,right,last;
    Heights centre,bank{};
};
constexpr ElevationSlot road[]={
    {6,0x2c,0x2c,8,level(234)},{7,0x2e,0x2e,8,level(234)},
    {8,0x46,0x46,8,{234,234,234,234,234,234,234,233,231}},
    {9,0x02,0x02,8,{231,229,227,224,221,217,213,209,205}},
    {10,0x07,0x75,8,{205,201,197,193,189,185,181,177,173},{0,2,4,6,8,10,12,14,16}},
    {11,0x20,0x6e,9,{173,169,165,161,157,153,149,145,141,137},{16,18,19,19,19,19,19,19,19,19}},
    {12,0x70,0x72,9,{137,133,129,125,121,117,113,109,105,101},{19,19,19,19,19,19,19,19,18,16}},
    {13,0x26,0x52,8,{101,97,93,89,85,81,77,73,69},{16,14,12,10,8,6,4,2,0}},
    {14,0x62,0x62,8,{69,65,61,57,53,50,47,45,43}},
    {15,0x5f,0x5f,8,{43,41,40,40,40,40,40,40,40}},
    {16,0x30,0x30,8,level(40)},{17,0x35,0x35,8,level(40)},{18,0x37,0x37,8,level(40)},{19,0x38,0x38,8,level(40)},
    {20,0x3a,0x3a,8,level(40)},{21,0x3c,0x3c,8,level(40)},{22,0x3e,0x3e,8,level(40)},{23,0x40,0x40,8,level(40)},
    {24,0x60,0x61,8,level(40),{0,2,4,6,8,10,12,14,16}},
    {25,0x05,0x0e,9,level(40),{16,18,19,19,19,19,19,19,19,19}},
    {26,0x10,0x10,9,level(40),{19,19,19,19,19,19,19,19,19,19}},
    {27,0x1c,0x1e,8,level(40),{19,19,19,19,19,19,19,18,16}},
    {28,0x54,0x56,13,level(40),{16,14,12,10,8,6,4,2,0,0,0,0,0,0}},
    {29,0x32,0x32,11,level(40)},{30,0x42,0x42,11,level(40)},{31,0x49,0x49,11,level(40)},
    {37,0x4f,0x4f,11,level(40)},{38,0x5c,0x5c,11,level(40)}
};
// A long stretch repeatedly looks up each sample's piece while dragging.
constexpr auto bySegment=[]{
    std::array<const ElevationSlot*,44> slots{};
    for(const auto& slot:road)slots[slot.segment]=&slot;
    return slots;
}();
const ElevationSlot& slotFor(unsigned segment){
    if(elevationSegment(segment))return *bySegment[segment];
    throw std::invalid_argument("Expected an editable Little Ramp road piece");
}
int firstDraftVersion(unsigned segment){
    if(segment>=8&&segment<=15)return 7; // P12 through L16
    if(segment>=24&&segment<=28)return 5; // C16 through B13
    return 2;
}
int draftVersion(const LittleRampDraft& draft){
    int version=draft.samples.empty()?1:6;
    for(const auto& entry:draft.samples)version=std::max(version,firstDraftVersion(entry.first.first));
    for(const auto& [key,value]:draft.points){
        const auto [s,p]=key;
        version=std::max(version,firstDraftVersion(s));
        if(value!=std::trunc(value))version=std::max(version,6);
        else if(p!=centrePoint(s)||!value||std::abs(value)>legacyHillOffset||int(value)%hillStepHeight)
            version=std::max(version,3);
    }
    return version;
}
// Blend the shared height into the adjoining read-only piece.
struct Transition {unsigned segment,left,right;};
constexpr Transition transitions[]={
    {5,0x44,0x44},{32,0x4c,0x4c},{36,0x59,0x59},{39,0x0b,0x11}
};

LittleRampDraft::Point pointKey(unsigned segment,unsigned sample){
    const auto last=lastPoint(segment);
    if(sample>last)throw std::invalid_argument("Point outside Little Ramp road piece");
    if(sample==last&&elevationSegment(segment+1))return {segment+1,0};
    return {segment,sample};
}
// Keep all five native fractional bits, including at shared joins.
double quantize(double height,bool wholeUnits=false){
    return wholeUnits?std::round(height):std::round(height*32)/32;
}
std::string heightText(double height){
    // A 1/32 multiple needs at most five decimal places. Keep the file
    // readable and independent of the machine's decimal separator.
    char buffer[24];
    const auto end=std::to_chars(buffer,buffer+sizeof(buffer),height==0?0.0:height,std::chars_format::fixed);
    return {buffer,end.ptr};
}
double interpolate(double a,double b,int t,int length,bool wholeUnits=false){
    return quantize((a*(length-t)+b*t)/length,wholeUnits);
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
        if(key!=pointKey(segment,sample)||value!=clampOffset(segment,sample,value)||
           (!value&&(!sample||sample==lastPoint(segment))))
            throw std::invalid_argument("Invalid Little Ramp elevation point");
    }
    for(const auto& [key,value]:draft.samples){
        const auto [segment,sample]=key;
        if(!sample||sample>=lastPoint(segment)||draft.points.count(key)||value!=clampOffset(segment,sample,value))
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
    if(!p&&elevationSegment(s-1))clear(s-1,lastPoint(s-1));
}
bool centreOnly(const LittleRampDraft& draft,unsigned segment){
    const auto centre=centrePoint(segment);
    for(unsigned i=0;i<=lastPoint(segment);++i)
        if(i!=centre&&draft.pinned(segment,i))return false;
    return draft.pinned(segment,centre);
}

void shapeElevations(NativeMemory& memory,const LittleRampDraft& draft){
    auto track=state::memory::decodeTrackGeometry(memory);
    TrackProfileMask retained{};
    if(track.segmentCount!=bySegment.size())throw std::runtime_error("Unexpected Little Ramp layout");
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
            if(used.at(slot))throw std::runtime_error("Little Ramp height profile "+std::to_string(slot)+" already in use");
            used[slot]=true;
            const auto next=profileStart(memory,slot+1);
            if(next<=profileStart(memory,slot))throw std::runtime_error("Invalid Little Ramp profile span");
            if(next>=end)break;
            ++slot;
        }
    };
    const auto apply=[&](unsigned segment,unsigned left,unsigned right,const std::vector<double>& delta){
        const auto c=loadTrackSegmentConfiguration(track,std::uint8_t(segment));
        if((c.format&0x80)||c.mode+1u!=delta.size()||(left==right&&c.primaryOffset!=c.alternateOffset))
            throw std::runtime_error("Unexpected Little Ramp edge geometry");
        const auto edgeHeights=[&](unsigned offset){
            std::vector<int> heights;
            for(unsigned i=0;i<delta.size();++i)
                heights.push_back(32*compactHeight(memory.at(offset+i))+int(delta[i]*32));
            return heights;
        };
        const auto primary=edgeHeights(geometry::geometryAddress(c.primaryOffset));
        const auto alternate=edgeHeights(geometry::geometryAddress(c.alternateOffset));
        const auto needsWords=[](const std::vector<int>& heights){
            const auto bounds=std::minmax_element(heights.begin(),heights.end());
            // A common fractional offset fits in the base. Only the
            // residuals must be integral steps to use a compact profile.
            return *bounds.second-*bounds.first>127*32||
                std::any_of(heights.begin(),heights.end(),[&](int h){return (h-*bounds.first)%32!=0;});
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
                const int absolute=base+heights[i];
                if(absolute<32*groundHeight||absolute>32*maximumHeight)
                    throw std::runtime_error("Little Ramp edge outside the driving height range");
                if(wide){
                    const unsigned word=(edge?0x8000u:0u)|unsigned(height);
                    track.geometry.at(out++)=std::uint8_t(word>>8);
                    track.geometry.at(out++)=std::uint8_t(word);
                }else track.geometry.at(out++)=encodeSample(height/32,edge);
            }
            id=std::uint8_t(slot|(second?(id&0x80):(wide?0x80:0)));
            base=std::uint16_t(base+floor);
        };
        writeEdge(left,false,primary);
        writeEdge(right,true,alternate);
    };
    for(const auto& slot:road){
        const auto segment=slot.segment,last=slot.last;
        if(!draft.modified(segment))continue;
        // Check the stock geometry before using its per-point bank limits.
        const auto config=loadTrackSegmentConfiguration(track,std::uint8_t(segment));
        const auto left=geometry::geometryAddress(config.primaryOffset);
        const auto right=geometry::geometryAddress(config.alternateOffset);
        for(unsigned p=0;p<=last;++p){
            const auto a=track.primaryBase[segment]+32*compactHeight(memory.at(left+p));
            const auto b=track.alternateBase[segment]+32*compactHeight(memory.at(right+p));
            if(a!=32*(slot.centre[p]+slot.bank[p])||b!=32*(slot.centre[p]-slot.bank[p]))
                throw std::runtime_error("Unexpected Little Ramp banking or height");
        }
        const auto delta=draft.profile(segment);
        const bool shaped=hasSamples(draft,segment);
        for(unsigned i=1;i<last;++i)if(shaped||draft.pinned(segment,i))
            retained[segment]|=std::uint16_t(1u<<i);
        if(last%2&&centreOnly(draft,segment))retained[segment]|=std::uint16_t(1u<<(last/2));
        apply(segment,slot.left,slot.right,delta);
    }
    for(const auto [segment,left,right]:transitions){
        const auto entry=elevationSegment(segment-1)?draft.height(segment-1,lastPoint(segment-1)):0;
        const auto exit=elevationSegment(segment+1)?draft.height(segment+1,0):0;
        if(!entry&&!exit)continue;
        const int last=loadTrackSegmentConfiguration(track,std::uint8_t(segment)).mode;
        std::vector<double> delta;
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

bool elevationSegment(unsigned segment){
    return segment<bySegment.size()&&bySegment[segment];
}
int stockHeight(unsigned segment,unsigned sample){return slotFor(segment).centre.at(sample);}
std::pair<int,int> centreLimits(unsigned segment,unsigned sample){
    const auto bank=slotFor(segment).bank.at(sample);
    return {groundHeight+bank,maximumHeight-bank};
}
double clampOffset(unsigned segment,unsigned sample,double offset){
    const auto [low,high]=centreLimits(segment,sample);
    const auto base=stockHeight(segment,sample);
    return std::clamp(quantize(offset),double(low-base),double(high-base));
}
unsigned lastPoint(unsigned segment){return slotFor(segment).last;}
unsigned centrePoint(unsigned segment){return (lastPoint(segment)+1)/2;}

bool LittleRampDraft::pinned(unsigned segment,unsigned sample)const{
    return points.count(pointKey(segment,sample))!=0;
}
bool LittleRampDraft::modified(unsigned segment)const{
    if(segment==takeoffSegment)return takeoff!=0;
    if(segment==landingSegment)return landing!=0;
    if(hasSamples(*this,segment))return true;
    if(elevationSegment(segment))
        for(unsigned i=0;i<=lastPoint(segment);++i)if(pinned(segment,i))return true;
    return false;
}
namespace {
std::vector<double> interpolatedProfile(const LittleRampDraft& draft,unsigned segment,bool wholeUnits=false){
    const auto last=lastPoint(segment);
    std::vector<double> result(last+1);
    unsigned previous=0;
    for(unsigned i=0;i<=last;++i){
        const auto it=draft.points.find(pointKey(segment,i));
        if(it!=draft.points.end())result[i]=it->second;
        else if(i!=last)continue;
        for(unsigned k=previous+1;k<i;++k)
            result[k]=interpolate(result[previous],result[i],k-previous,i-previous,wholeUnits);
        previous=i;
    }
    // A lone centre handle keeps the rounded v2 hill or dip shape. Other
    // profiles interpolate between the authored points in driving order.
    if(centreOnly(draft,segment)){
        const auto rise=result[centrePoint(segment)];
        const int span=int(last/2)-1,denominator=span*span*span;
        for(unsigned i=0;i<=last;++i){
            const int t=std::max(0,int(std::min(i,last-i))-1);
            const int weight=t*t*(3*span-2*t);
            result[i]=quantize(rise*weight/denominator,wholeUnits);
        }
    }
    for(unsigned i=1;i<last;++i)result[i]=clampOffset(segment,i,result[i]);
    return result;
}
}
std::vector<double> LittleRampDraft::profile(unsigned segment)const{
    auto result=interpolatedProfile(*this,segment);
    for(auto it=samples.lower_bound({segment,0});it!=samples.end()&&it->first.first==segment;++it)
        result.at(it->first.second)=it->second;
    return result;
}
double LittleRampDraft::height(unsigned segment,unsigned sample)const{
    if(segment==takeoffSegment)return takeoff;
    if(segment==landingSegment)return landing;
    return profile(segment).at(sample);
}
void LittleRampDraft::setHeight(unsigned segment,unsigned sample,double value){
    if(segment==takeoffSegment||segment==landingSegment){
        if(value<0||value>maximumRampSteps||value!=std::trunc(value))throw std::invalid_argument("Invalid ramp height");
        (segment==takeoffSegment?takeoff:landing)=int(value);
        return;
    }
    const auto key=pointKey(segment,sample);
    if(value!=clampOffset(segment,sample,value))throw std::invalid_argument("Invalid road height");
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
    if(!elevationSegment(segment)){setHeight(segment,0,0);return;}
    for(unsigned i=0;i<=lastPoint(segment);++i){
        samples.erase({segment,i});
        release(segment,i);
    }
}
LittleRampDraft LittleRampDraft::forJumpTest()const{
    // Restore the grid piece just before the line through the join into
    // E10. Keep the rest of the edited lap available after the handoff.
    auto jump=*this;
    for(unsigned i=15;i<jumpApproachSegment;++i)jump.reset(i);
    return jump;
}

LittleRampDraft readLittleRampDraft(const std::filesystem::path& draft){
    std::ifstream in(draft);
    if(!in)throw std::runtime_error("Cannot open the Little Ramp draft file");
    const std::string prefix="little-ramp-v";
    std::string format;
    if(!(in>>format)||format.size()!=prefix.size()+1||format.find(prefix)!=0||format.back()<'1'||format.back()>'7')
        throw std::runtime_error("Expected a Little Ramp v1 to v7 draft");
    LittleRampDraft result{readSteps(in,"crest-steps"),readSteps(in,"landing-steps")};
    const int version=format.back()-'0';
    std::string key;
    while(in>>key){
        int piece{},point{};
        double value{};
        if(!(in>>piece)||piece<1||!elevationSegment(piece-1)||version<firstDraftVersion(piece-1))
            throw std::runtime_error("Expected an editable piece number for this draft version");
        const auto segment=unsigned(piece-1);
        const bool automatic=version>=4&&key=="auto";
        if(version==2&&key=="straight"){
            if(!(in>>value)||value!=std::trunc(value)||!value||value < -maximumHillSteps||value>maximumHillSteps)
                throw std::runtime_error("Expected a nonzero straight height in -4..4");
            point=int(centrePoint(segment))+1;
            value*=hillStepHeight;
        }else if(version<3||
                 (!automatic&&key!="point")||!(in>>point>>value)||point<1||(version<6&&value!=std::trunc(value)))
            throw std::runtime_error("Invalid Little Ramp draft entry");
        auto& entries=automatic?result.samples:result.points;
        if(!entries.emplace(pointKey(segment,point-1),value).second)
            throw std::runtime_error("Duplicate Little Ramp elevation point or join");
    }
    validate(result);
    // v4/v5 stored only deviations from a whole-unit profile. Mixing those
    // corrections with fractional neighbours can turn a climb into dips.
    // Recover the old automatic samples on shaped pieces, leaving them
    // unpinned so the next Smooth or Flatten can replace them in one go.
    if(version<6&&!result.samples.empty())for(const auto& slot:road){
        const auto s=slot.segment;
        if(!hasSamples(result,s))continue;
        const auto old=interpolatedProfile(result,s,true);
        const auto current=interpolatedProfile(result,s);
        for(unsigned p=1;p<slot.last;++p)
            if(old[p]!=current[p])result.samples.emplace(LittleRampDraft::Point{s,p},old[p]);
    }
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
    const int version=draftVersion(draft);
    std::string text="little-ramp-v"+std::to_string(version)+"\n";
    text+="crest-steps "+std::to_string(draft.takeoff)+"\nlanding-steps "+std::to_string(draft.landing)+"\n";
    for(const auto& [key,value]:draft.points){
        const auto [segment,sample]=key;
        if(version==2)text+="straight "+std::to_string(segment+1)+" "+std::to_string(int(value)/hillStepHeight)+"\n";
        else text+="point "+std::to_string(segment+1)+" "+std::to_string(sample+1)+" "+heightText(value)+"\n";
    }
    for(const auto& [key,value]:draft.samples)
        text+="auto "+std::to_string(key.first+1)+" "+std::to_string(key.second+1)+" "+heightText(value)+"\n";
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
    if(!draft.points.empty()||!draft.samples.empty())shapeElevations(*data.memory,draft);
    // As in the Practice menu, render before car placement. The overview
    // retains the low position bits, so a grid start would skip column A.
    if(preview)preview->load(*data.memory);
    runtime::initializeNativeRace(*data.memory,draft.profileMode());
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
    if(!elevationSegment(anchor_)||!elevationSegment(segment))return false;
    for(unsigned i=std::min(anchor_,segment);i<=std::max(anchor_,segment);++i)
        if(!elevationSegment(i))return false;
    tip_=segment;
    return true;
}
bool ElevationStretch::modified(const LittleRampDraft& draft)const{
    for(unsigned i=first();i<=last();++i)if(draft.modified(i))return true;
    return false;
}
bool ElevationStretch::hasPins(const LittleRampDraft& draft)const{
    if(!elevationSegment(first()))return false;
    for(const auto& [point,value]:draft.points)
        if(contains(point.first)&&point.second&&point.second<lastPoint(point.first))return true;
    return false;
}
void ElevationStretch::unpinAll(LittleRampDraft& draft)const{
    if(!elevationSegment(first()))return;
    for(unsigned i=first();i<=last();++i)
        for(unsigned p=1;p<lastPoint(i);++p)draft.release(i,p);
}
void ElevationStretch::reset(LittleRampDraft& draft)const{
    for(unsigned i=first();i<=last();++i)draft.reset(i);
}
namespace {
struct Knot {int x;double y,slope{};};

// Monotone cubic Hermite interpolation. Use a shared tangent through
// climbs, and ease to horizontal at the ends, peaks and valleys. The
// weighted harmonic mean handles uneven spacing without overshooting.
std::vector<double> smoothHeights(std::vector<Knot> knots){
    for(std::size_t i=1;i+1<knots.size();++i){
        auto& k=knots[i];
        const double left=k.x-knots[i-1].x,right=knots[i+1].x-k.x;
        const double a=(k.y-knots[i-1].y)/left,b=(knots[i+1].y-k.y)/right;
        if(a*b>0)k.slope=3*(left+right)/((left+2*right)/a+(2*left+right)/b);
    }
    std::vector<double> values(knots.back().x+1);
    for(std::size_t i=1;i<knots.size();++i){
        const auto& a=knots[i-1];
        const auto& b=knots[i];
        const double length=b.x-a.x;
        for(int x=a.x;x<=b.x;++x){
            const double t=(x-a.x)/length;
            const double rise=(b.y-a.y)*t*t*(3-2*t);
            const double tangent=length*t*(1-t)*((1-t)*a.slope-t*b.slope);
            values[x]=quantize(a.y+rise+tangent);
        }
    }
    return values;
}
bool replaceSamples(LittleRampDraft& draft,unsigned segment,const std::vector<double>& values,unsigned offset=0){
    const auto last=lastPoint(segment);
    bool limited=false;
    for(unsigned p=1;p<last;++p)draft.samples.erase({segment,p});
    const auto ordinary=draft.profile(segment);
    for(unsigned p=1;p<last;++p){
        const auto target=values.at(offset+p);
        const auto value=clampOffset(segment,p,target);
        if(value!=target)limited=true;
        if(!draft.pinned(segment,p)&&value!=ordinary[p])draft.samples[{segment,p}]=value;
    }
    return limited;
}
bool applyHeights(const ElevationStretch& stretch,LittleRampDraft& draft,std::vector<double> values){
    // Fit in absolute road heights, then store deltas from each stock
    // sample. Otherwise the original descent gets added to the new grade.
    unsigned index=0;
    for(unsigned s=stretch.first();s<=stretch.last();++s){
        const auto& slot=slotFor(s);
        for(unsigned p=0;p<slot.last;++p)values.at(index++)-=slot.centre[p];
    }
    values.back()-=stockHeight(stretch.last(),lastPoint(stretch.last()));
    // Recalculate each shared join exactly once, before fitting the interiors.
    bool limited=false;
    unsigned offset=0;
    for(unsigned s=stretch.first();s<stretch.last();++s){
        offset+=lastPoint(s);
        const auto target=values.at(offset);
        const auto value=clampOffset(s+1,0,target);
        if(value!=target)limited=true;
        draft.setHeight(s+1,0,value);
    }
    offset=0;
    for(unsigned s=stretch.first();s<=stretch.last();++s){
        if(replaceSamples(draft,s,values,offset))limited=true;
        offset+=lastPoint(s);
    }
    return limited;
}
}
void ElevationStretch::smooth(LittleRampDraft& draft)const{
    if(!elevationSegment(first()))return;
    const auto length=lastIndex();
    const bool useJoins=!hasPins(draft);
    const auto centre=[&](unsigned s,unsigned p){return stockHeight(s,p)+draft.height(s,p);};
    std::vector<Knot> knots{{0,centre(first(),0)}};
    for(unsigned i=1;i<length;++i){
        const auto [s,p]=atDistance(i);
        // Keep a hill built entirely from joins when there are no orange pins.
        if(p==0?useJoins:draft.pinned(s,p))knots.push_back({int(i),centre(s,p)});
    }
    knots.push_back({int(length),centre(last(),lastPoint(last()))});
    applyHeights(*this,draft,smoothHeights(std::move(knots)));
}
void ElevationStretch::flatten(LittleRampDraft& draft)const{
    if(!elevationSegment(first()))return;
    const auto finish=lastPoint(last());
    applyGradient(draft,stockHeight(first(),0)+draft.height(first(),0),
                  stockHeight(last(),finish)+draft.height(last(),finish),Gradient::Constant);
}
bool ElevationStretch::applyGradient(LittleRampDraft& draft,double start,double end,Gradient mode)const{
    const auto finish=lastPoint(last());
    const auto a=start-stockHeight(first(),0),b=end-stockHeight(last(),finish);
    if(a!=clampOffset(first(),0,a)||b!=clampOffset(last(),finish,b))
        throw std::invalid_argument("Invalid gradient endpoint");
    const int length=int(lastIndex());
    // Fit just the two ends, so an old crest or a join cannot kink the new slope.
    std::vector<double> values;
    if(mode==Gradient::Smooth)values=smoothHeights({{0,start},{length,end}});
    else for(int i=0;i<=length;++i)values.push_back(interpolate(start,end,i,length));
    // Rewriting an unchanged shared endpoint would discard automatic
    // samples on the neighbouring piece outside the selection.
    if(a!=draft.height(first(),0))draft.setHeight(first(),0,a);
    if(b!=draft.height(last(),finish))draft.setHeight(last(),finish,b);
    unpinAll(draft);
    return applyHeights(*this,draft,std::move(values));
}
void ElevationStretch::shape(LittleRampDraft& draft,unsigned segment,unsigned point,double height)const{
    // Shift-drag moves the existing shape, tapering the adjustment to zero
    // at the outer ends. Leave automatic samples free to follow their slope.
    const auto focus=distanceTo(segment)+point;
    const auto length=lastIndex();
    const auto delta=height-draft.height(segment,point);
    if(!delta)return;
    const auto adjustment=[&](unsigned i){
        if(i==focus)return delta;
        return i<focus?interpolate(0,delta,i,focus):interpolate(delta,0,i-focus,length-focus);
    };
    // Carry previously sculpted curves along with a Shift-drag.
    std::map<unsigned,std::vector<double>> curves;
    for(unsigned s=first();s<=last();++s)if(hasSamples(draft,s)){
        auto& values=curves[s];
        values=draft.profile(s);
        const auto offset=distanceTo(s);
        for(unsigned p=1;p<lastPoint(s);++p)
            values[p]=clampOffset(s,p,values[p]+adjustment(offset+p));
    }
    for(unsigned i=1;i<length;++i){
        const auto [s,p]=atDistance(i);
        if(i==focus||(p&&!draft.pinned(s,p)))continue;
        const auto amount=adjustment(i);
        if(!amount)continue;
        const auto value=clampOffset(s,p,draft.height(s,p)+amount);
        // A pin moved to zero must stay fixed while the next join moves.
        if(p)draft.points.at({s,p})=value;
        else draft.setHeight(s,p,value);
    }
    draft.setHeight(segment,point,height);
    for(const auto& [s,values]:curves)replaceSamples(draft,s,values);
}
unsigned ElevationStretch::distanceTo(unsigned segment)const{
    unsigned index=0;
    for(unsigned s=first();s<segment;++s)index+=lastPoint(s);
    return index;
}
LittleRampDraft::Point ElevationStretch::atDistance(unsigned distance)const{
    // Joins belong to the following piece. The final handle stays in the selection.
    for(unsigned s=first();s<=last();++s){
        const auto length=lastPoint(s);
        if(distance<length||(s==last()&&distance==length))return {s,distance};
        distance-=length;
    }
    throw std::out_of_range("Point outside the elevation stretch");
}
bool ElevationStretch::reversed(const LittleRampMap& map)const{
    // Extending around a bend or moving the active point must not mirror the graph.
    return map.pieces.at(anchor_).profileReversed();
}
std::array<ProfileEnd,2> ElevationStretch::profileEnds(const LittleRampMap& map)const{
    if(size()==1)return map.profileEnds(first());
    ProfileEnd entry{first()-1,map.pieces[first()].profile.front()};
    ProfileEnd exit{last()+1,map.pieces[last()].profile.back()};
    if(reversed(map))std::swap(entry,exit);
    return {entry,exit};
}
unsigned ElevationStretch::segmentAt(const LittleRampMap& map,unsigned column)const{
    return reversed(map)?last()-column:first()+column;
}
LittleRampDraft::Point ElevationStretch::pointAt(const LittleRampMap& map,unsigned index)const{
    return atDistance(reversed(map)?lastIndex()-index:index);
}
unsigned ElevationStretch::indexOf(const LittleRampMap& map,unsigned segment,unsigned point)const{
    const auto distance=distanceTo(segment)+point;
    return reversed(map)?lastIndex()-distance:distance;
}
} // namespace scr::replay
