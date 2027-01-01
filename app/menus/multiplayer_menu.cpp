#include "menus/multiplayer_menu.h"
#include "race/linked_race.h"
#include <string_view>

namespace scr::runtime {
namespace {
constexpr unsigned turnBased=0,splitScreen=1,lan=2;
constexpr unsigned singleRace=0,championship=1;
std::string presetName(DriveControlPreset preset){
    return preset==DriveControlPreset::Original?"Original":"Modern";
}
}
unsigned multiplayerChoice(const NativeMenuRenderState& menu,NativeMenuInput pulse){
    auto choice=menu.selected;
    if(pulse.controls&3){
        const int step=pulse.controls&1?-1:1;
        for(int row=int(choice)+step;row>=0&&row<=int(menu.count);row+=step){
            if(!(menu.disabledRows&(1u<<row))){choice=unsigned(row);break;}
        }
    }
    for(unsigned row=0;row<=menu.count;++row)
        if(pulse.numberedKeys&~menu.disabledRows&(1u<<row))choice=row;
    return choice;
}
NativeMenuRenderState resultMenuState(unsigned selected){
    NativeMenuRenderState state;
    state.count=3;
    state.disabledRows=3; // The first two rows show the scores.
    state.selected=selected;
    return state;
}
ResultAction updateResultMenu(unsigned& selected,NativeMenuInput pulse){
    if(pulse.back)return ResultAction::End;
    selected=multiplayerChoice(resultMenuState(selected),pulse);
    if(!(pulse.controls&16))return ResultAction::None;
    return selected==raceAgainRow?ResultAction::Again:ResultAction::End;
}
NativeMenuImage singleRaceResults(const NativeMemory& m,const LinkedResult& score,
    const std::array<std::string,2>& names,const SingleRaceTotals& totals,
    unsigned selected,const std::string& help,bool voted){
    const unsigned winner=(score.outcome>>7)&1,fastest=(score.outcome>>6)&1;
    std::vector<std::string> rows;
    for(unsigned i=0;i<2;++i){
        auto row=names[i];
        row.resize(14,' ');
        rows.push_back(row+std::to_string(totals[i])+(totals[i]==1?" pt   +":" pts  +")+std::to_string(score.points[i]));
    }
    rows.push_back(voted?"Withdraw vote":"Race Again");
    rows.push_back("End Session");
    const auto detail=score.exit==RaceTransitionAction::quit?names[1-winner]+" retired":"Fastest lap   "+names[fastest];
    return makeNativeChoiceImage(m,names[winner]+" wins",rows,selected,
        "Total points   + this race\n"+detail+"\n"+help,"",voted&&selected==raceAgainRow);
}
bool validDriverName(const std::string& name){
    constexpr std::string_view driverCharacters="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 -./:";
    return !name.empty()&&name.size()<=12&&name.front()!=' '&&name.back()!=' '&&
        name.find_first_not_of(driverCharacters)==std::string::npos;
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
NativeMenuImage MultiplayerMenu::image(const NativeMemory& m,const SingleRaceTotals& totals)const{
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
    const auto points="Points   P1 "+std::to_string(totals[0])+"    P2 "+std::to_string(totals[1]);
    return makeNativeChoiceImage(m,"Single Race",raceRows(m,{"P1 controls","P2 controls"}),choice_,
        points+(lan_?"\nHost edits   Enter to review\nBksp back  C controls  Esc exit":"\nLeft / Right to change"),
        lan_?"":"Enter / A to Start Race",false,state().disabledRows);
}
std::vector<std::string> MultiplayerMenu::raceRows(const NativeMemory& m,const std::array<std::string,2>& labels)const{
    const auto first=m.begin()+0x1edaa+16*fixture_.track;
    return {"Track   "+std::string(first,first+15),fixture_.superLeague?"League  Super":"League  Normal",
            labels[0]+"   "+presetName(fixture_.drivers[0].preset),
            labels[1]+"   "+presetName(fixture_.drivers[1].preset)};
}
void MultiplayerMenu::returnFromRace()noexcept{
    lan_=false;
    select(Page::Modes,splitScreen);
}
MultiplayerMenu::Action MultiplayerMenu::update(NativeMenuInput pulse,DriveControlPreset preset){
    const auto menu=state();
    choice_=multiplayerChoice(menu,pulse);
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
