#pragma once
#include "race/presented_linked_race.h"

namespace scr::runtime {
// One race advances both cameras. Drawing only reads completed snapshots.
class SplitScreenRace {
public:
    SplitScreenRace(const NativeMemory& fresh,const std::vector<std::uint8_t>& payload,const LinkedFixture&);
    SplitScreenRace(const SplitScreenRace&)=delete;
    SplitScreenRace& operator=(const SplitScreenRace&)=delete;
    const LinkedRace& race()const noexcept{return pair_.race();}
    const RaceScene& scene(unsigned i)const{return pair_.scene(i);}
    void release()noexcept;
    using AudioPair=std::array<GameAudioFrame,2>;
    std::vector<AudioPair> advance(double elapsed,const std::array<LinkedInput,2>&);
    const std::vector<std::uint32_t>& render(unsigned seat,bool smooth,NativeView view,bool translucent=true);
private:
    PresentedLinkedRace pair_;
    FixedDriveClock clock_;
    std::array<bool,2> retire_{};
};
} // namespace scr::runtime
