#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "little_ramp_draft.h"
#include "persistence/career_file_io.h"
#include "persistence/windows_file_path.h"
#include "state/draw_bridge_adapter.h"
#include "state/track_progress_adapter.h"
#include "render/near_track_geometry.h"
#include <fstream>
#include <stdexcept>
#include <string>

namespace scr::replay {
namespace {
namespace geometry=state::drawBridge;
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
void raiseSample(NativeMemory& memory,unsigned start,unsigned section,int steps){
    auto& sample=memory.at(start+section);
    const int raised=compactHeight(sample)+steps;
    if(raised>127)throw std::runtime_error("Little Ramp height exceeds the compact profile");
    sample=std::uint8_t((sample&0x80)|((raised&7)<<4)|(raised>>3));
}
void validate(LittleRampDraft draft){
    if(draft.takeoff<0||draft.takeoff>maximumRampSteps||draft.landing<0||draft.landing>maximumRampSteps)
        throw std::invalid_argument("Little Ramp heights must be in the range 0..4");
}
}

LittleRampDraft readLittleRampDraft(const std::filesystem::path& draft){
    std::ifstream in(draft);
    if(!in)throw std::runtime_error("Cannot open the Little Ramp draft file");
    std::string format;
    if(!(in>>format)||format!="little-ramp-v1")throw std::runtime_error("Expected a little-ramp-v1 draft");
    const int crest=readSteps(in,"crest-steps");
    const int landing=readSteps(in,"landing-steps");
    if(in>>format)throw std::runtime_error("Unexpected data after Little Ramp landing height");
    return {crest,landing};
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
    const auto text="little-ramp-v1\ncrest-steps "+std::to_string(draft.takeoff)+
                    "\nlanding-steps "+std::to_string(draft.landing)+"\n";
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
    runtime::initializeNativePractice(*data.memory,0);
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
