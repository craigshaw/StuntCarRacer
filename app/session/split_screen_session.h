#pragma once
#include "menus/multiplayer_menu.h"
#include "menus/native_menu_navigation.h"
#include "presentation/native_menu_render.h"
#include "race/split_screen_race.h"

namespace scr::runtime {
struct NativeGameInput;
struct NativeGameUpdate;
struct SplitDevices {
    std::array<DrivePad,4> pads{};
    std::array<bool,256> keys{};
    std::array<DriveBindings,2> bindings{defaultBindings(DriveControlPreset::Original),defaultBindings(DriveControlPreset::Modern)};
    bool blocked{};
    // Polling continues behind the pause overlay. Remember a missing device
    // even if a replacement occupies the same slot before the next update.
    unsigned disconnected{};
    void poll(const std::array<DrivePad,4>& next)noexcept{
        for(unsigned i=0;i<pads.size();++i)
            if(pads[i].connected&&!next[i].connected)disconnected|=1u<<i;
        pads=next;
    }
};

// A seat keeps its points and input device until the series ends.
// Losing a controller frees just that seat for a new join.
struct SplitSeries {
    static constexpr unsigned keyboard=4,empty=5;
    std::array<unsigned,2> devices{empty,empty};
    SingleRaceTotals totals{};
    bool detachMissing(const SplitDevices&)noexcept;
    bool full()const noexcept{return devices[0]!=empty&&devices[1]!=empty;}
    unsigned openSeat()const noexcept{return devices[0]==empty?0:1;}
};
class SplitScreenSession {
public:
    enum class Phase { Ready, Racing, Reconnect, Results };
    enum class Action { None, Setup, Multiplayer };
    SplitScreenSession(const LinkedFixture& fixture,SplitSeries& series)
        :fixture_(fixture),series_(series),choice_(series.openSeat()){}
    const SplitSeries& series()const noexcept{return series_;}
    Phase phase()const noexcept{return phase_;}
    const SplitScreenRace* race()const noexcept{return race_.get();}
    const LinkedFixture& fixture()const noexcept{return fixture_;}
    NativeMenuRenderState menuState()const;
    NativeMenuImage image(const NativeMemory&)const;
    Action update(double,const NativeGameInput&,NativeMenuInput,
                const std::vector<std::uint8_t>& payload,NativeGameUpdate&);
    void release()noexcept;
    const std::vector<std::uint32_t>& render(unsigned seat,bool smooth,NativeView view,bool translucent){
        return race_->render(seat,smooth,view,translucent);
    }
private:
    const LinkedFixture fixture_;
    SplitSeries& series_;
    Phase phase_{Phase::Ready};
    unsigned choice_,previousJoin_{};
    bool waitRelease_{true};
    std::array<LinkedInput,2> blockedInputs_{};
    std::unique_ptr<SplitScreenRace> race_;
    std::array<LinkedInput,2> controls(const SplitDevices&)const;
    bool neutral(const SplitDevices&)const;
};
} // namespace scr::runtime
