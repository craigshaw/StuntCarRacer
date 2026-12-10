#include "little_ramp_draft.h"
#include "state/draw_bridge_adapter.h"
#include <fstream>
#include <stdexcept>
#include <string>

namespace scr::replay {
namespace {
namespace geometry=state::drawBridge;
int readSteps(std::istream& in,const char* label){
    std::string key;
    int steps{};
    if(!(in>>key>>steps)||key!=label||steps<0||steps>4)
        throw std::runtime_error(std::string("Little Ramp draft expects ")+label+" followed by 0..4");
    return steps;
}

// Little Ramp uses these profiles on both road edges of segments 33 and 35.
// Each profile has 12 samples. Keep both segment seams and the original gap
// flags. A height step is one 32-unit increment in the native compact encoding.
void raiseSample(NativeMemory& memory,unsigned profile,unsigned section,int steps){
    const auto start=geometry::geometryAddress(geometry::readWord(memory,0x1efa2+2*profile));
    auto& sample=memory.at(start+section);
    const int height=((sample&15)<<3)|((sample>>4)&7);
    const int raised=height+steps;
    if(raised>127)throw std::runtime_error("Little Ramp height exceeds the compact profile");
    sample=std::uint8_t((sample&0x80)|((raised&7)<<4)|(raised>>3));
}
}

runtime::NativeStartupData loadLittleRampDraft(const std::filesystem::path& pack,const std::filesystem::path& draft){
    std::ifstream in(draft);
    if(!in)throw std::runtime_error("Cannot open the Little Ramp draft file");
    std::string format;
    if(!(in>>format)||format!="little-ramp-v1")throw std::runtime_error("Expected a little-ramp-v1 draft");
    const int crest=readSteps(in,"crest-steps");
    const int landing=readSteps(in,"landing-steps");
    if(in>>format)throw std::runtime_error("Unexpected data after Little Ramp landing height");

    auto data=runtime::startNativeGame(pack);
    for(unsigned section=1;section<=7;++section)
        raiseSample(*data.memory,0x29,section,int(section)*crest);
    for(unsigned section=1;section<=10;++section)
        raiseSample(*data.memory,0x2a,section,int(11-section)*landing);
    runtime::initializeNativePractice(*data.memory,0);
    return data;
}
} // namespace scr::replay
