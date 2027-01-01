#pragma once
#include "menus/native_menu_navigation.h"
#include "presentation/native_menu_render.h"
#include "session/linked_fixture.h"

namespace scr::runtime {
struct LinkedResult;
using SingleRaceTotals=std::array<std::uint32_t,2>;
unsigned multiplayerChoice(const NativeMenuRenderState&,NativeMenuInput pulse);

enum class ResultAction { None, Again, End };
constexpr unsigned raceAgainRow=2;
NativeMenuRenderState resultMenuState(unsigned selected);
ResultAction updateResultMenu(unsigned& selected,NativeMenuInput pulse);
NativeMenuImage singleRaceResults(const NativeMemory&,const LinkedResult&,
    const std::array<std::string,2>& names,const SingleRaceTotals&,
    unsigned selected,const std::string& help,bool voted=false);

bool validDriverName(const std::string&);

// The host owns navigation. A confirmed fixture contains gameplay settings
// only. Device assignment and transport belong to the selected session.
class MultiplayerMenu {
public:
    enum class Page { Modes, Gameplay, SingleRace };
    enum class Action { None, Back, TurnBased, ComputerLink, StartRace };

    Page page()const noexcept{return page_;}
    const LinkedFixture& fixture()const noexcept{return fixture_;}
    NativeMenuRenderState state()const noexcept;
    NativeMenuImage image(const NativeMemory&,const SingleRaceTotals& totals={})const;
    std::vector<std::string> raceRows(const NativeMemory&,const std::array<std::string,2>& labels)const;
    Action update(NativeMenuInput pulse,DriveControlPreset preset);
    void returnFromRace()noexcept;
    void selectTrack()noexcept{select(Page::SingleRace);}
    void beginLan(const std::array<DriveControlPreset,2>& presets);
    void togglePreset(unsigned seat);
private:
    bool lan_{};
    Page page_{Page::Modes};
    unsigned choice_{};
    LinkedFixture fixture_;
    void select(Page page,unsigned choice=0)noexcept{page_=page;choice_=choice;}
};
} // namespace scr::runtime
