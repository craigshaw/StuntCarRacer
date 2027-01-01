#pragma once
#include "race/linked_race.h"
#include "race/race_scene.h"

namespace scr::runtime {
// A pair of cars always advances together. A local session needs both
// cockpits, while a peer owns just the view for its assigned seat.
class PresentedLinkedRace {
public:
    PresentedLinkedRace(const NativeMemory& fresh,const std::vector<std::uint8_t>& payload,
                        const LinkedFixture&,std::optional<unsigned> localSeat=std::nullopt);
    PresentedLinkedRace(const PresentedLinkedRace&)=delete;
    PresentedLinkedRace& operator=(const PresentedLinkedRace&)=delete;
    const LinkedRace& race()const noexcept{return race_;}
    const RaceScene& scene(unsigned i)const;
    void clearInputs()noexcept{race_.clearInputs();}
    void sample(unsigned i,unsigned mask){race_.sample(i,mask);}
    bool step(const std::array<LinkedInput,2>&);
    const std::vector<std::uint32_t>& render(unsigned i,double fraction,bool smooth,NativeView,bool translucent);
private:
    std::array<std::unique_ptr<RaceScene>,2> scenes_;
    LinkedRace race_;
};
} // namespace scr::runtime
