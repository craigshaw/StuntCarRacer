#include "race/linked_exchange.h"

namespace scr {
namespace {
using Word=std::uint16_t;
using Byte=std::uint8_t;
Word positive(Word v) noexcept {return v&0x8000?0:v;}
Word asr(Word v,unsigned bits) noexcept {
    return Word((v>>bits)|((v&0x8000)?(0xffffu<<(16-bits)):0));
}
Byte owner(Byte local,Byte remote) noexcept {
    if(remote!=0x80&&remote!=0x40)return local;
    return local&&local!=remote?0x80:remote;
}
}
std::array<Word,3> linkedWheelPositions(const LinkedSurface& surface) noexcept {
    // ADD.W wraps before the signed shift. In each long sample only the
    // low word of the shifted result survives, so sign fill is immaterial.
    const auto offset=positive(asr(Word(asr(surface.verticalMotion,1)+surface.averageWheelVelocity),3));
    auto height=[&](unsigned i){return positive(Word((surface.samples[i]>>3)+offset));};
    const auto left=height(0),right=height(1),centre=height(2);
    const auto half=asr(Word(right-left),1);
    return {Word(centre-half),Word(centre+half),Word((left+right)>>1)};
}
Word linkedLateralOffset(Word road) noexcept {
    const int signedRoad=road&0x8000?int(road)-65536:int(road);
    return Word((std::uint32_t(signedRoad*0x5555)<<1)>>16);
}
LinkedRequests mergeLinkedRequests(LinkedRequests a,const LinkedRequests& b,Byte role,bool started) noexcept {
    a.pause=owner(a.pause,b.pause);
    a.quit=owner(a.quit,b.quit);
    a.wreck=owner(a.wreck,b.wreck);
    if(b.blink&&((b.blink&0x80)||!a.blink||b.blink<a.blink))a.blink=b.blink;
    if(role==0x40&&!started&&a.startTimer<0xe4&&b.startTimer<0xe4)a.startTimer=b.startTimer;
    return a;
}
} // namespace scr
