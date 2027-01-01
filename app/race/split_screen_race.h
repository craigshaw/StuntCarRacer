#pragma once
#include "race/linked_race.h"
#include "race/race_scene.h"

namespace scr::runtime {
// One race advances both cameras. Drawing only reads completed snapshots.
class SplitScreenRace {
public:
    SplitScreenRace(const NativeMemory& fresh,const std::vector<std::uint8_t>& payload,const LinkedFixture&);
    SplitScreenRace(const SplitScreenRace&)=delete;
    SplitScreenRace& operator=(const SplitScreenRace&)=delete;
    const LinkedRace& race()const noexcept{return race_;}
    const RaceScene& scene(unsigned i)const{return *scenes_.at(i);}
    void release()noexcept;
    using AudioPair=std::array<GameAudioFrame,2>;
    std::vector<AudioPair> advance(double elapsed,const std::array<LinkedInput,2>&);
    const std::vector<std::uint32_t>& render(unsigned seat,bool smooth,NativeView view,bool translucent=true);
private:
    bool exchange(const std::array<LinkedInput,2>&);
    std::array<std::unique_ptr<RaceScene>,2> scenes_;
    LinkedRace race_;
    FixedDriveClock clock_;
    std::array<bool,2> retire_{};
};
} // namespace scr::runtime
