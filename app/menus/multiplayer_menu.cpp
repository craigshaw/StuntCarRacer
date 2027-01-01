#include "menus/multiplayer_menu.h"

namespace scr::runtime {
namespace {
constexpr unsigned turnBased=0,splitScreen=1,lan=2;
constexpr unsigned singleRace=0,championship=1;
std::string presetName(DriveControlPreset preset){
    return preset==DriveControlPreset::Original?"Original":"Modern";
}
}
NativeMenuRenderState MultiplayerMenu::state()const noexcept{
    NativeMenuRenderState result;
    result.selected=choice_;
    switch(page_){
    case Page::Modes:result.count=3;result.disabledRows=1u<<lan;break;
    case Page::Gameplay:result.count=2;result.disabledRows=1u<<championship;break;
    case Page::SingleRace:result.count=3;break;
    }
    return result;
}
NativeMenuImage MultiplayerMenu::image(const NativeMemory& m)const{
    if(page_==Page::Modes){
        const auto detail=choice_==turnBased?"2-8 drivers take turns":
                          choice_==splitScreen?"2 players on this PC":"Return to player selection";
        return makeNativeChoiceImage(m,"Multiplayer",{"Turn Based","Split Screen","Computer Link - LAN","Back"},
                                     choice_,detail,{},false,state().disabledRows);
    }
    if(page_==Page::Gameplay){
        return makeNativeChoiceImage(m,"Split Screen",{"Single Race","Championship","Back"},choice_,
            choice_==singleRace?"Race head to head on any track":"Return to multiplayer",{},false,state().disabledRows);
    }
    const auto first=m.begin()+0x1edaa+16*fixture_.track;
    return makeNativeChoiceImage(m,"Single Race",{"Track   "+std::string(first,first+15),
        fixture_.superLeague?"League  Super":"League  Normal",
        "P1 controls   "+presetName(fixture_.drivers[0].preset),
        "P2 controls   "+presetName(fixture_.drivers[1].preset)},
        choice_,"Left / Right to change\nEnter or A to choose seats\nEsc or B to go back");
}
void MultiplayerMenu::returnFromRace()noexcept{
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
        if(confirm&&choice_==splitScreen){
            fixture_={};
            for(auto& driver:fixture_.drivers)driver.preset=preset;
            select(Page::Gameplay);
        }
    }else if(page_==Page::Gameplay){
        if(pulse.back||(confirm&&choice_==menu.count))returnFromRace();
        else if(confirm&&choice_==singleRace)select(Page::SingleRace);
    }else if(pulse.back){
        select(Page::Gameplay,singleRace);
    }else{
        if(pulse.controls&12){
            if(choice_==0)fixture_.track=(fixture_.track+(pulse.controls&4?7:1))%8;
            else if(choice_==1)fixture_.superLeague=!fixture_.superLeague;
            else{
                auto& p=fixture_.drivers[choice_-2].preset;
                p=p==DriveControlPreset::Original?DriveControlPreset::Modern:DriveControlPreset::Original;
            }
        }
        if(confirm)return Action::StartRace;
    }
    return Action::None;
}
} // namespace scr::runtime
