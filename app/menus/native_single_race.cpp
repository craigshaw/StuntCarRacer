#include "menus/native_menu_flow.h"
#include "race/native_race_initialization.h"
#include <algorithm>
#include <stdexcept>

namespace scr::runtime {
void NativeMenuFlow::startSingleRace(const NativeMemory& baseline){
    if(!careerMenu_||page_!=NativeMenuPage::Main||single_)throw std::logic_error("Single Race needs an open career");
    single_=std::make_unique<SingleRace>();
    single_->career=memory_;
    single_->previous=continuation();
    // Carry just the human driver into the fresh roster. The season's damage,
    // standings, record tables and RNG remain in the career copy.
    auto& fresh=single_->fresh;
    fresh=baseline;
    constexpr auto driver=0x1ecaa+11*16;
    std::copy_n(memory_.begin()+driver,16,fresh.begin()+driver);
    fresh[0x58b20+11]=memory_[0x58b20+11];
    initializeNativeMenuSession(fresh);
    memory_=fresh;
    competitionContext_=0;
    divisionSelection_=-1;trackSelections_.fill(-1);
    openPage(NativeMenuPage::SingleLeague,0,2,0,0);
}

NativeMenuAction NativeMenuFlow::returnToCareer(){
    memory_=single_->career;
    const auto previous=single_->previous;
    single_.reset();
    competitionDivision_=previous.division;competitionContext_=previous.context;
    divisionSelection_=previous.divisionSelection;trackSelections_=previous.trackSelections;
    openPage(NativeMenuPage::Main,0,3,2,0);
    return NativeMenuAction::ReturnToCareer;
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
    if(choice==3)return returnToCareer();
    if(page_==NativeMenuPage::SingleLeague){
        if(choice==2)return returnToCareer();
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
        return returnToCareer();
    case NativeMenuPage::Division:
        openPage(NativeMenuPage::SingleLeague,0,2,competitionContext_?1:0,0);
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
