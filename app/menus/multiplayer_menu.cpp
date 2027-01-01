#include "menus/multiplayer_menu.h"

namespace scr::runtime {
namespace {
constexpr unsigned turnBased=0,splitScreen=1,lan=2;
constexpr unsigned singleRace=0,championship=1;
std::string presetName(DriveControlPreset preset){
    return preset==DriveControlPreset::Original?"Original":"Modern";
}
}
void MultiplayerMenu::beginLan(const std::array<DriveControlPreset,2>& presets){
    lan_=true;
    fixture_={};
    for(unsigned i=0;i<2;++i)fixture_.drivers[i].preset=presets[i];
    select(Page::Gameplay);
}
void MultiplayerMenu::togglePreset(unsigned seat){
    auto& p=fixture_.drivers.at(seat).preset;
    p=p==DriveControlPreset::Original?DriveControlPreset::Modern:DriveControlPreset::Original;
}
NativeMenuRenderState MultiplayerMenu::state()const noexcept{
    NativeMenuRenderState result;
    result.selected=choice_;
    switch(page_){
    case Page::Modes:result.count=3;break;
    case Page::Gameplay:result.count=2;result.disabledRows=1u<<championship;break;
    case Page::SingleRace:
        result.count=3;
        if(lan_)result.disabledRows=0xc; // Each driver changes their own preset.
        break;
    }
    return result;
}
NativeMenuImage MultiplayerMenu::image(const NativeMemory& m)const{
    if(page_==Page::Modes){
        const auto detail=choice_==turnBased?"2-8 drivers take turns":
                          choice_==splitScreen?"2 players on this PC":
                          choice_==lan?"Race on two PCs over LAN":"Return to player selection";
        return makeNativeChoiceImage(m,"Multiplayer",{"Turn Based","Split Screen","Computer Link - LAN","Back"},
                                     choice_,detail,{},false,state().disabledRows);
    }
    if(page_==Page::Gameplay){
        const auto detail=choice_==singleRace?"Race head to head on any track":lan_?"Leave this connection":"Return to multiplayer";
        return makeNativeChoiceImage(m,lan_?"Computer Link":"Split Screen",{"Single Race","Championship","Back"},choice_,
            lan_?std::string(detail)+"\nHost chooses with Enter":detail,"",false,state().disabledRows);
    }
    const auto first=m.begin()+0x1edaa+16*fixture_.track;
    return makeNativeChoiceImage(m,"Single Race",{"Track   "+std::string(first,first+15),
        fixture_.superLeague?"League  Super":"League  Normal",
        "P1 controls   "+presetName(fixture_.drivers[0].preset),
        "P2 controls   "+presetName(fixture_.drivers[1].preset)},
        choice_,lan_?"Host arrows change settings\nC changes your controls\nHost Enter to review\nBackspace back   Esc leave":
        "Left / Right to change\nEnter or A to choose seats\nEsc or B to go back","",false,state().disabledRows);
}
void MultiplayerMenu::returnFromRace()noexcept{
    lan_=false;
    select(Page::Modes,splitScreen);
}
MultiplayerMenu::Action MultiplayerMenu::update(NativeMenuInput pulse,DriveControlPreset preset){
    const auto menu=state();
    if(pulse.controls&3){
        const int step=pulse.controls&1?-1:1;
        for(int row=int(choice_)+step;row>=0&&row<=int(menu.count);row+=step){
            if(!(menu.disabledRows&(1u<<row))){choice_=unsigned(row);break;}
        }
    }
    for(unsigned row=0;row<=menu.count;++row)
        if(pulse.numberedKeys&~menu.disabledRows&(1u<<row))choice_=row;

    const bool confirm=pulse.controls&16;
    if(page_==Page::Modes){
        if(pulse.back||(confirm&&choice_==menu.count))return Action::Back;
        if(confirm&&choice_==turnBased)return Action::TurnBased;
        if(confirm&&choice_==lan)return Action::ComputerLink;
        if(confirm&&choice_==splitScreen){
            fixture_={};
            for(auto& driver:fixture_.drivers)driver.preset=preset;
            select(Page::Gameplay);
        }
    }else if(page_==Page::Gameplay){
        if(pulse.back||(confirm&&choice_==menu.count)){
            if(lan_)return Action::Back;
            returnFromRace();
        }
        else if(confirm&&choice_==singleRace)select(Page::SingleRace);
    }else if(pulse.back){
        select(Page::Gameplay,singleRace);
    }else{
        if(pulse.controls&12){
            if(choice_==0)fixture_.track=(fixture_.track+(pulse.controls&4?7:1))%8;
            else if(choice_==1)fixture_.superLeague=!fixture_.superLeague;
            else togglePreset(choice_-2);
        }
        if(confirm)return Action::StartRace;
    }
    return Action::None;
}
} // namespace scr::runtime
