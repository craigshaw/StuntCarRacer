#pragma once
#include "menus/native_menu_navigation.h"
#include "presentation/native_menu_render.h"
#include "session/linked_fixture.h"

namespace scr::runtime {
// The host owns navigation. A confirmed fixture contains gameplay settings
// only. Device assignment and transport belong to the selected session.
class MultiplayerMenu {
public:
    enum class Page { Modes, Gameplay, SingleRace };
    enum class Action { None, Back, TurnBased, ComputerLink, StartRace };

    Page page()const noexcept{return page_;}
    const LinkedFixture& fixture()const noexcept{return fixture_;}
    NativeMenuRenderState state()const noexcept;
    NativeMenuImage image(const NativeMemory&)const;
    Action update(NativeMenuInput pulse,DriveControlPreset preset);
    void returnFromRace()noexcept;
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
