#include "race/split_screen_race.h"

namespace scr::runtime {
SplitScreenRace::SplitScreenRace(const NativeMemory& fresh,const std::vector<std::uint8_t>& payload,
                                 const LinkedFixture& fixture):pair_(fresh,payload,fixture) {
    // The grid is displayed after both original placement frames.
    pair_.step({});pair_.step({});
}
void SplitScreenRace::release()noexcept {
    pair_.clearInputs();
    retire_.fill(false);
}
std::vector<SplitScreenRace::AudioPair> SplitScreenRace::advance(double elapsed,const std::array<LinkedInput,2>& inputs) {
    std::vector<AudioPair> audio;
    if(race().result())return audio;
    for(unsigned i=0;i<2;++i) {
        pair_.sample(i,inputs[i].mask);
        retire_[i]|=inputs[i].quit;
    }
    // The host Game menu suspends both views without injecting pause keys.
    for(unsigned n=clock_.advance(elapsed);n&&!race().result();--n){
        std::array<LinkedInput,2> step{};
        for(unsigned i=0;i<2;++i)step[i]={inputs[i].mask,false,retire_[i]};
        if(!pair_.step(step))break;
        retire_.fill(false);
        audio.push_back({scene(0).frames().back().audio,scene(1).frames().back().audio});
    }
    return audio;
}
const std::vector<std::uint32_t>& SplitScreenRace::render(unsigned i,bool smooth,NativeView view,bool translucent) {
    return pair_.render(i,clock_.fraction(),smooth,view,translucent);
}
} // namespace scr::runtime
