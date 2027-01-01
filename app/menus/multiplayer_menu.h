#pragma once
#include "menus/native_menu_navigation.h"
#include "presentation/native_menu_render.h"
#include "session/linked_fixture.h"

namespace scr::runtime {
// The picker takes a snapshot of display names only. Empty means the
// default Player 1/2 label. A cancelled edit never changes the seat.
class DriverNameEditor {
public:
    explicit DriverNameEditor(std::vector<std::string> profiles);
    static bool valid(const std::string&);
    const std::string& nextName(const std::string& current,bool previous)const;
    void open(const std::string&);
    bool update(NativeMenuInput pulse,char typed,std::string& accepted);
    NativeMenuImage image(const NativeMemory&,const std::string& heading)const;
private:
    std::vector<std::string> choices_;
    std::string draft_;
    bool fresh_{},invalid_{};
};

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
