#include "race/presented_linked_race.h"

namespace scr::runtime {
PresentedLinkedRace::PresentedLinkedRace(const NativeMemory& fresh,const std::vector<std::uint8_t>& payload,
                                         const LinkedFixture& fixture,std::optional<unsigned> localSeat):race_(fresh,fixture){
    if(localSeat&&*localSeat>1)throw std::invalid_argument("Invalid linked seat");
    for(unsigned i=0;i<2;++i){
        if(localSeat&&*localSeat!=i)continue;
        auto& scene=scenes_[i];
        scene=std::make_unique<RaceScene>();
        scene->initialiseLinked(race_.seat(i),payload);
        scene->setRunningLapHundredths(true);
        race_.setPresentation(i,[view=scene.get()](auto stage,const auto& ram,const auto& effects){
            view->linkedEvent(stage,ram,effects);
        });
    }
}
bool PresentedLinkedRace::step(const std::array<LinkedInput,2>& inputs){
    const bool moved=race_.step(inputs,[this](unsigned i,LinkedBoundary b,const LinkedSeat& seat){
        if(scenes_[i]&&b==LinkedBoundary::scene)scenes_[i]->captureLinked(seat);
    });
    if(!moved)return false;
    for(unsigned i=0;i<2;++i)if(scenes_[i])scenes_[i]->finishLinked(race_.seat(i));
    return true;
}
const RaceScene& PresentedLinkedRace::scene(unsigned i)const{
    if(!scenes_.at(i))throw std::invalid_argument("No local cockpit for this seat");
    return *scenes_[i];
}
const std::vector<std::uint32_t>& PresentedLinkedRace::render(unsigned i,double fraction,bool smooth,NativeView view,bool translucent){
    if(!scenes_.at(i)||!race_.exchanges())throw std::logic_error("No completed local frame");
    auto& scene=*scenes_[i];
    scene.setTranslucentRollCage(translucent);
    return scene.renderLive(fraction,false,smooth,view);
}
} // namespace scr::runtime
