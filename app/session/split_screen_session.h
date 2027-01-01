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

// Names and totals follow the two seats across track changes. Device
// assignments still belong to a single start.
struct SplitSeries {
    std::array<std::string,2> names{};
    std::array<std::uint32_t,2> totals{};
    std::string name(unsigned i)const{return names[i].empty()?"Player "+std::to_string(i+1):names[i];}
};
class SplitScreenSession {
public:
    enum class Phase { Ready, Name, Racing, Reconnect, Results };
    enum class Action { None, Setup, Multiplayer };
    explicit SplitScreenSession(const LinkedFixture& fixture,SplitSeries series={},std::vector<std::string> profiles={})
        :fixture_(fixture),series_(std::move(series)),driver_(std::move(profiles)){}
    const SplitSeries& series()const noexcept{return series_;}
    bool editing()const noexcept{return phase_==Phase::Name;}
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
    static constexpr unsigned keyboard=4,empty=5;
    std::array<unsigned,2> devices_{empty,empty};
    const LinkedFixture fixture_;
    SplitSeries series_;
    DriverNameEditor driver_;
    Phase phase_{Phase::Ready};
    unsigned choice_{},previousJoin_{};
    bool waitRelease_{true};
    std::array<LinkedInput,2> blockedInputs_{};
    std::unique_ptr<SplitScreenRace> race_;
    std::array<LinkedInput,2> controls(const SplitDevices&)const;
    bool neutral(const SplitDevices&)const;
};
} // namespace scr::runtime
