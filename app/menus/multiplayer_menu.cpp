#include "menus/multiplayer_menu.h"
#include "race/linked_race.h"
#include <algorithm>
#include <string_view>

namespace scr::runtime {
namespace {
constexpr unsigned turnBased=0,splitScreen=1,lan=2;
constexpr unsigned singleRace=0,championship=1;
// Keep the LAN character set plus the original name editor's . / :
constexpr std::string_view driverCharacters="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 -./:";
std::string presetName(DriveControlPreset preset){
    return preset==DriveControlPreset::Original?"Original":"Modern";
}
}
std::string pointsSummary(const SingleRaceTotals& totals){
    return "Points   P1 "+std::to_string(totals[0])+"    P2 "+std::to_string(totals[1]);
}
NativeMenuImage singleRaceResults(const NativeMemory& m,const LinkedResult& score,
    const std::array<std::string,2>& names,const SingleRaceTotals& totals,
    const std::vector<std::string>& actions,unsigned selected,const std::string& help,bool confirmed){
    const unsigned winner=(score.outcome>>7)&1,fastest=(score.outcome>>6)&1;
    std::vector<std::string> rows;
    for(unsigned i=0;i<2;++i){
        auto row=names[i];
        row.resize(14,' ');
        rows.push_back(row+std::to_string(totals[i])+(totals[i]==1?" pt   +":" pts  +")+std::to_string(score.points[i]));
    }
    rows.insert(rows.end(),actions.begin(),actions.end());
    const auto detail=score.exit==RaceTransitionAction::quit?names[1-winner]+" retired":"Fastest lap   "+names[fastest];
    return makeNativeChoiceImage(m,names[winner]+" wins",rows,selected,
        "Total points   + this race\n"+detail+(help.empty()?"":"\n"+help),"",confirmed);
}
DriverNameEditor::DriverNameEditor(std::vector<std::string> profiles):choices_(std::move(profiles)){
    choices_.insert(choices_.begin(),std::string{});
}
bool DriverNameEditor::valid(const std::string& name){
    return !name.empty()&&name.size()<=12&&name.front()!=' '&&name.back()!=' '&&
        name.find_first_not_of(driverCharacters)==std::string::npos;
}
void DriverNameEditor::open(const std::string& name){
    draft_=name;
    fresh_=true;
    invalid_=false;
}
const std::string& DriverNameEditor::nextName(const std::string& current,bool previous)const{
    const auto it=std::find(choices_.begin(),choices_.end(),current);
    const auto index=it==choices_.end()?0:std::size_t(it-choices_.begin());
    const auto step=previous?choices_.size()-1:1;
    return choices_[(index+step)%choices_.size()];
}
bool DriverNameEditor::update(NativeMenuInput pulse,char typed,std::string& accepted){
    if((pulse.controls&12)&&choices_.size()>1)open(nextName(draft_,(pulse.controls&4)!=0));
    if(typed==8){
        if(!draft_.empty())draft_.pop_back();
        fresh_=invalid_=false;
    }else if(typed&&driverCharacters.find(typed)!=std::string_view::npos){
        if(fresh_)draft_.clear();
        if(draft_.size()<12)draft_+=typed;
        fresh_=invalid_=false;
    }
    if(!(pulse.controls&16))return false;
    invalid_=!draft_.empty()&&!valid(draft_);
    if(invalid_)return false;
    accepted=draft_;
    return true;
}
NativeMenuImage DriverNameEditor::image(const NativeMemory& m,const std::string& heading)const{
    const std::string help=choices_.size()>1?"Left / Right selects profile":"No saved drivers";
    return makeNativeChoiceImage(m,heading,{draft_.empty()?"Auto":draft_+"_" },0,
        help+"\nType a name up to 12 characters\nBackspace to delete\nEnter/A accepts   Esc/B back",
        invalid_?"Check spaces in name":"");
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
    const auto first=m.begin()+0x1edaa+16*fixture_.track;
    return makeNativeChoiceImage(m,"Single Race",{"Track   "+std::string(first,first+15),
        fixture_.superLeague?"League  Super":"League  Normal",
        "P1 controls   "+presetName(fixture_.drivers[0].preset),
        "P2 controls   "+presetName(fixture_.drivers[1].preset)},
        choice_,pointsSummary(totals)+(lan_?"\nHost edits   Enter to review\nBksp back  C controls  Esc exit":
        "\nLeft / Right to change\nEnter / A for driver setup"),"",false,state().disabledRows);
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
