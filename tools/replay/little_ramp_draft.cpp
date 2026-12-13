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
struct StraightSlot {unsigned segment,profile;};
constexpr StraightSlot straights[]={
    {6,0x2c},{7,0x2d},{16,0x2e},{17,0x2f},{18,0x30},{19,0x34},{20,0x35},
    {21,0x36},{22,0x38},{23,0x39},
    {29,0x31},{30,0x32},{31,0x33},{37,0x37},{38,0x42}
};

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
    for(unsigned i=0;i<draft.hills.size();++i)
        if(draft.hills[i]&&(!straightSegment(i)||draft.hills[i]<-maximumHillSteps||draft.hills[i]>maximumHillSteps))
            throw std::invalid_argument("Expected a flat Little Ramp straight and a height in the range -4..4");
}
bool hasHills(const LittleRampDraft& draft){
    return std::any_of(draft.hills.begin(),draft.hills.end(),[](int h){return h!=0;});
}

void shapeStraights(NativeMemory& memory,const LittleRampDraft& draft){
    auto track=state::memory::decodeTrackGeometry(memory);
    std::array<bool,100> retainMidpoints{};
    if(track.segmentCount!=draft.hills.size())throw std::runtime_error("Unexpected Little Ramp layout");
    for(const auto [segment,profile]:straights){
        const int steps=draft.hills[segment];
        if(!steps)continue;
        const auto c=loadTrackSegmentConfiguration(track,std::uint8_t(segment));
        const auto start=profileStart(memory,profile);
        const auto end=profileStart(memory,profile+1);
        if(c.format||(track.alternateGeometry[segment]&0x7f)||c.primaryBase!=c.alternateBase||
           (c.steeringFlags&0x80)||(c.mode!=8&&c.mode!=11)||end<start+c.mode+1)
            throw std::runtime_error("Unexpected Little Ramp straight geometry");
        for(unsigned i=0;i<track.segmentCount;++i)
            if((track.primaryGeometry[i]&0x7fu)==profile||(track.alternateGeometry[i]&0x7fu)==profile)
                throw std::runtime_error("Little Ramp height profile already in use");

        // Pin both ends and their immediate neighbours to the original road.
        // Mirror a smoothstep rise about the centre (two equal peaks on a
        // diagonal). Compact samples are unsigned, so lower the base for dips.
        const int rise=steps*hillStepHeight,base=std::min(0,rise);
        const int span=c.mode/2-1,denominator=span*span*span;
        for(int section=0;section<=c.mode;++section){
            const int t=std::max(0,std::min(section,c.mode-section)-1);
            const int weight=t*t*(3*span-2*t);
            const int magnitude=(std::abs(rise)*weight+denominator/2)/denominator;
            const int height=(rise<0?-magnitude:magnitude)-base;
            track.geometry.at(start-0x1ef82+section)=encodeSample(height,section>0&&section<c.mode);
        }
        track.primaryGeometry[segment]=std::uint8_t(profile);
        track.alternateGeometry[segment]=std::uint8_t(profile|(track.alternateGeometry[segment]&0x80));
        track.primaryBase[segment]=track.alternateBase[segment]=std::uint16_t(c.primaryBase+32*base);
        retainMidpoints[segment]=true;
    }
    state::memory::encodeTrackGeometry(memory,track);
    rebuildNativeTrackGeometryCache(memory,retainMidpoints);
}
}

bool straightSegment(unsigned segment){
    for(const auto& slot:straights)if(slot.segment==segment)return true;
    return false;
}
int& LittleRampDraft::steps(unsigned segment){
    if(segment==takeoffSegment)return takeoff;
    if(segment==landingSegment)return landing;
    if(!straightSegment(segment))throw std::invalid_argument("Read-only Little Ramp piece");
    return hills.at(segment);
}
LittleRampDraft LittleRampDraft::forJumpTest()const{
    // Recorded steering relies on the original run from the line to E10.
    // Keep the handoff piece itself and everything ahead of the driver.
    auto jump=*this;
    std::fill(jump.hills.begin()+16,jump.hills.begin()+jumpApproachSegment,0);
    return jump;
}

LittleRampDraft readLittleRampDraft(const std::filesystem::path& draft){
    std::ifstream in(draft);
    if(!in)throw std::runtime_error("Cannot open the Little Ramp draft file");
    std::string format;
    if(!(in>>format)||(format!="little-ramp-v1"&&format!="little-ramp-v2"))
        throw std::runtime_error("Expected a Little Ramp v1 or v2 draft");
    LittleRampDraft result{readSteps(in,"crest-steps"),readSteps(in,"landing-steps")};
    std::string key;
    while(in>>key){
        int piece{},steps{};
        if(format!="little-ramp-v2"||key!="straight"||!(in>>piece>>steps)||
           piece<1||piece>int(result.hills.size())||!straightSegment(piece-1)||!steps||result.hills[piece-1])
            throw std::runtime_error("Expected a unique straight piece number and a nonzero height");
        result.hills[piece-1]=steps;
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
    std::string text=hasHills(draft)?"little-ramp-v2\n":"little-ramp-v1\n";
    text+="crest-steps "+std::to_string(draft.takeoff)+"\nlanding-steps "+std::to_string(draft.landing)+"\n";
    for(unsigned i=0;i<draft.hills.size();++i)if(draft.hills[i])
        text+="straight "+std::to_string(i+1)+" "+std::to_string(draft.hills[i])+"\n";
    std::string error;
    if(!runtime::career_files::atomicWrite(std::filesystem::absolute(path),{text.begin(),text.end()},error))
        throw std::runtime_error(error);
}

runtime::NativeStartupData buildLittleRampDraft(const std::filesystem::path& pack,LittleRampDraft draft){
    validate(draft);
    auto data=runtime::startNativeGame(pack);
    const auto crest=profileStart(*data.memory,0x29);
    const auto landing=profileStart(*data.memory,0x2a);
    for(unsigned section=1;section<=7;++section)
        raiseSample(*data.memory,crest,section,int(section)*draft.takeoff);
    for(unsigned section=1;section<=10;++section)
        raiseSample(*data.memory,landing,section,int(11-section)*draft.landing);
    if(hasHills(draft)){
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
} // namespace scr::replay
