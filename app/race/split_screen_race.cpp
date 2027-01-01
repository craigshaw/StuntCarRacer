#include "race/split_screen_race.h"

namespace scr::runtime {
SplitScreenRace::SplitScreenRace(const NativeMemory& fresh,const std::vector<std::uint8_t>& payload,
                                 const LinkedFixture& fixture):race_(fresh,fixture) {
    for(unsigned i=0;i<2;++i) {
        auto& scene=scenes_[i];
        scene=std::make_unique<RaceScene>();
        scene->initialiseLinked(race_.seat(i),payload);
        scene->setRunningLapHundredths(true);
        race_.setPresentation(i,[view=scene.get()](auto stage,const auto& ram,const auto& effects){
            view->linkedEvent(stage,ram,effects);
        });
    }
    // The grid is displayed after both original placement frames.
    exchange({});exchange({});
}
bool SplitScreenRace::exchange(const std::array<LinkedInput,2>& inputs) {
    const bool moved=race_.step(inputs,[this](unsigned i,LinkedBoundary b,const LinkedSeat& seat){
        if(b==LinkedBoundary::scene)scenes_[i]->captureLinked(seat);
    });
    if(!moved)return false;
    for(unsigned i=0;i<2;++i)scenes_[i]->finishLinked(race_.seat(i));
    return true;
}
void SplitScreenRace::release()noexcept {
    race_.clearInputs();
    retire_.fill(false);
}
std::vector<SplitScreenRace::AudioPair> SplitScreenRace::advance(double elapsed,const std::array<LinkedInput,2>& inputs) {
    std::vector<AudioPair> audio;
    if(race_.result())return audio;
    for(unsigned i=0;i<2;++i) {
        race_.sample(i,inputs[i].mask);
        retire_[i]|=inputs[i].quit;
    }
    // The host Game menu suspends both views without injecting pause keys.
    for(unsigned n=clock_.advance(elapsed);n&&!race_.result();--n){
        std::array<LinkedInput,2> step{};
        for(unsigned i=0;i<2;++i)step[i]={inputs[i].mask,false,retire_[i]};
        if(!exchange(step))break;
        retire_.fill(false);
        audio.push_back({scene(0).frames().back().audio,scene(1).frames().back().audio});
    }
    return audio;
}
const std::vector<std::uint32_t>& SplitScreenRace::render(unsigned i,bool smooth,NativeView view,bool translucent) {
    auto& scene=*scenes_.at(i);
    scene.setTranslucentRollCage(translucent);
    return scene.renderLive(clock_.fraction(),false,smooth,view);
}
} // namespace scr::runtime
