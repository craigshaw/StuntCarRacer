#include "menus/native_menu_flow.h"
#include "race/native_race_initialization.h"
#include <algorithm>
#include <stdexcept>

namespace scr::runtime {
void NativeMenuFlow::startSingleRace(const std::string& driver){
    single_=std::make_unique<SingleRace>();
    single_->fresh=memory_;
    finishDriverEntry(driver);
}

void NativeMenuFlow::finishDriverEntry(const std::string& driver){
    if(driver.empty()||driver.size()>12)throw std::invalid_argument("Invalid single race name");
    auto destination=single_->fresh.begin()+0x1ecab+11*16;
    std::fill_n(destination,12,' ');
    std::copy(driver.begin(),driver.end(),destination);
    memory_=single_->fresh;
    openPage(NativeMenuPage::SingleLeague,0,3,competitionContext_?1:0,0);
}

void NativeMenuFlow::openSingleMatch(){
    // Restore the same undamaged grid and RNG for each fixture. Scrolling
    // portraits never enters a season, simulates fixtures or advances the AI.
    memory_=single_->fresh;
    competitionDivision_=single_->division;
    prepareNativeSingleRace(memory_,competitionDivision_,single_->slot,competitionContext_,single_->rival);
    competitive_=true;
    single_->directionHeld=false;
    openCompetitionPage(NativeMenuPage::Matchup,0x11);
}

void NativeMenuFlow::openSingleFinish(){
    competitive_=false;
    memory_[0x57c62]=0x10;
    openPage(NativeMenuPage::SingleFinish,0,3,0,0);
}

NativeMenuAction NativeMenuFlow::confirmSingleChoice(unsigned choice){
    if(choice==3)return NativeMenuAction::ReturnToMode;
    if(page_==NativeMenuPage::SingleLeague){
        if(choice==2){
            page_=NativeMenuPage::SingleName;
            return NativeMenuAction::EditDriver;
        }
        competitionContext_=choice?11:0;
        memory_[0x1c9d0]=std::uint8_t(competitionContext_);
        openPractice();
    }else if(choice==2){
        memory_=single_->fresh;
        memory_[0x1c9d0]=std::uint8_t(competitionContext_);
        openPage(NativeMenuPage::Division,0x18,3,single_->division^3,0x80);
    }else{
        openSingleMatch();
        if(choice==0)return enterRacePreview();
    }
    return NativeMenuAction::Changed;
}

NativeMenuAction NativeMenuFlow::singleBack(){
    switch(page_){
    case NativeMenuPage::SingleLeague:case NativeMenuPage::SingleFinish:
        return NativeMenuAction::ReturnToMode;
    case NativeMenuPage::Division:
        openPage(NativeMenuPage::SingleLeague,0,3,competitionContext_?1:0,0);
        break;
    case NativeMenuPage::Track:
        openPage(NativeMenuPage::Division,0x18,3,memory_[0x5eb7c]^3,0x80);
        break;
    case NativeMenuPage::Matchup:
        competitive_=false;
        memory_[0x57c62]=0x10;
        openPage(NativeMenuPage::Track,0x1c,2,single_->slot,0x40);
        break;
    case NativeMenuPage::Preview:
        openSingleMatch();
        break;
    case NativeMenuPage::Results:case NativeMenuPage::Records:
        openSingleFinish();
        return NativeMenuAction::ShowCompetitionPage;
    default:return NativeMenuAction::None;
    }
    return NativeMenuAction::Changed;
}
} // namespace scr::runtime
