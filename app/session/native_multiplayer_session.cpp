#include "session/native_game_session.h"
#include "presentation/native_multiplayer_render.h"
#include <algorithm>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>

namespace scr::runtime {
namespace {
std::uint64_t playedNow(){static std::uint64_t previous{};const auto clock=std::uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());return previous=std::max(clock,previous+1);}
std::string summary(const SavedGameEntry& entry){
    if(entry.state==SavedGameFileState::Corrupt||entry.state==SavedGameFileState::Missing)return "Damaged - cannot continue";
    if(entry.state==SavedGameFileState::Unsupported)return "Unsupported save version";
    return std::to_string(entry.players)+"P D"+std::to_string(4-entry.division)+(entry.league?" Super C":" Normal C")+std::to_string(entry.championship)+
        (entry.competition?" R"+std::to_string(entry.race)+"/"+std::to_string(2*entry.players)+(entry.finish?" finish":entry.report?" report":" ready"):" ready");
}
bool usable(SavedGameFileState state){return state==SavedGameFileState::Valid||state==SavedGameFileState::Recovered;}
}
void NativeGameSession::enableMultiplayerGames(const std::filesystem::path& settings){
    if(!careerStore_||multiplayerStore_||!opening_||opening_->page()!=NativeOpeningPage::Mode)throw std::logic_error("Saved multiplayer starts at the mode chooser");
    multiplayerStore_=std::make_unique<NativeMultiplayerStore>(*careerStore_,*checkpointBaseline_,settings);lastMultiplayer_=multiplayerStore_->lastUsed();
}
void NativeGameSession::refreshMultiplayer(){
    multiplayerList_=multiplayerStore_->list();multiplayerActions_.clear();bool available=false;
    for(const auto& entry:multiplayerList_)if(entry.key()==lastMultiplayer_&&usable(entry.state))available=true;
    if(activeMultiplayer_&&activeMultiplayer_->key()==lastMultiplayer_&&!multiplayerCheckpoint_.empty())available=true;
    if(available)multiplayerActions_.push_back(HomeAction::Continue);multiplayerActions_.push_back(HomeAction::NewCareer);
    if(!multiplayerList_.empty())multiplayerActions_.push_back(HomeAction::Browse);if(multiplayerListChoice_>=multiplayerList_.size())multiplayerListChoice_=0;
}
void NativeGameSession::showMultiplayerPanel(MultiplayerPanel panel){
    if(panel==MultiplayerPanel::Select||panel==MultiplayerPanel::List)refreshMultiplayer();
    multiplayerPanel_=panel;multiplayerChoice_=0;releaseInput();
    if(panel==MultiplayerPanel::Title){multiplayerTextReady_=false;std::fill_n(multiplayerTextMemory_->begin()+0xead6,128,std::uint8_t{});}
}
NativeMenuRenderState NativeGameSession::multiplayerMenuState()const{
    NativeMenuRenderState state;state.selected=multiplayerPanel_==MultiplayerPanel::List?multiplayerListChoice_%3:multiplayerChoice_;state.division=(*data_.memory)[0x1c9ce];
    switch(multiplayerPanel_){
    case MultiplayerPanel::Menu:return multiplayerMenu_.state();
    case MultiplayerPanel::Lan:return lan_->menuState();
    case MultiplayerPanel::Select:state.count=unsigned(multiplayerActions_.size()-1);break;
    case MultiplayerPanel::Split:return split_->menuState();
    case MultiplayerPanel::Configuration:state.count=3;break;
    case MultiplayerPanel::Title:case MultiplayerPanel::CreateError:state.count=1;break;
    case MultiplayerPanel::Notice:state.count=0;break;
    case MultiplayerPanel::List:{const auto first=(multiplayerListChoice_/3)*3;state.count=multiplayerList_.empty()?0:unsigned(std::min<std::size_t>(3,multiplayerList_.size()-first))-1;break;}
    default:state.count=2;break;
    }return state;
}
NativeMenuImage NativeGameSession::multiplayerImage()const{
    std::string heading="Turn Based",detail;std::vector<std::string> rows;unsigned selected=multiplayerChoice_;
    switch(multiplayerPanel_){
    case MultiplayerPanel::Menu:return multiplayerMenu_.image(*data_.memory,splitSeries_.totals);
    case MultiplayerPanel::Lan:return lan_->image(*data_.memory);
    case MultiplayerPanel::Split:return split_->image(*data_.memory);
    case MultiplayerPanel::Select:
        for(auto action:multiplayerActions_)rows.push_back(action==HomeAction::Continue?"Continue":action==HomeAction::NewCareer?"New Game":"Browse Saved Games");
        for(const auto& entry:multiplayerList_)if(entry.key()==lastMultiplayer_)detail=entry.name;
        break;
    case MultiplayerPanel::Home:heading=activeMultiplayer_->name;rows={multiplayerSuspended_?"Resume Championship":"Start Championship","Practise","Saved Games"};detail=summary(*activeMultiplayer_);break;
    case MultiplayerPanel::Title:heading="Game name";rows={"Continue","Cancel"};detail=(multiplayerTitle_.size()>29?multiplayerTitle_.substr(multiplayerTitle_.size()-29):multiplayerTitle_)+"_\nType a name, then confirm";break;
    case MultiplayerPanel::Configuration:heading="Championship setup";rows={"Division: "+std::to_string(4-multiplayerDivision_),std::string("League: ")+(multiplayerLeague_?"Super":"Normal"),"Continue","Cancel"};break;
    case MultiplayerPanel::List:{heading="Browse Saved Games";const auto first=(multiplayerListChoice_/3)*3;
        for(unsigned n=first;n<multiplayerList_.size()&&n<first+3;++n)rows.push_back(multiplayerList_[n].name);
        if(rows.empty()){rows={"Back"};detail="No saved games";selected=0;}else{selected=multiplayerListChoice_-first;const auto& entry=multiplayerList_[multiplayerListChoice_];detail=summary(entry);}break;}
    case MultiplayerPanel::CreateError:heading="Game not created";rows={"Retry","Cancel"};detail="A first save is required";break;
    case MultiplayerPanel::Notice:heading="Multiplayer notice";rows={"OK"};detail=multiplayerNotice_;break;
    default:rows={"Back"};break;
    }return makeNativeChoiceImage(*data_.memory,heading,rows,selected,detail,saveStatus());
}
void NativeGameSession::beginMultiplayer(){
    multiplayerDraft_=true;multiplayerPractice_=false;multiplayerTitle_="New Game";multiplayerTextFresh_=true;multiplayerDivision_=multiplayerLeague_=0;
    multiplayerTextMemory_=std::make_unique<NativeMemory>(*checkpointBaseline_);newMultiplayer_.reset();newMultiplayerCheckpoint_.clear();showMultiplayerPanel(MultiplayerPanel::Title);
}
void NativeGameSession::beginMultiplayerRoster(){
    refreshCareerHome();
    rosterProfiles_.clear();
    for(const auto& career:careerList_){
        if(career.state!=CareerFileState::Valid&&career.state!=CareerFileState::Recovered)continue;
        if(validDriverName(career.name)&&std::find(rosterProfiles_.begin(),rosterProfiles_.end(),career.name)==rosterProfiles_.end())
            rosterProfiles_.push_back(career.name);
    }
    if(!rosterProfiles_.empty())rosterProfiles_.insert(rosterProfiles_.begin(),std::string{}); // Manual entry
    *data_.memory=*checkpointBaseline_;(*data_.memory)[0x1c9ce]=std::uint8_t(multiplayerDivision_);(*data_.memory)[0x1c9d0]=std::uint8_t(multiplayerLeague_);
    menu_.reset();opening_=std::make_unique<NativeOpeningFlow>(*data_.memory);opening_->setNavigation(navigation_);multiplayerSetup_=true;creatingCareer_=false;finishPending_=false;previewPrepared_=false;transition_=Transition::None;nameLengths_.fill(0);
    multiplayerPanel_=MultiplayerPanel::None;NativeGameUpdate ignored;handleOpeningAction(opening_->beginMultiplayerName(),makeNativeMenuFrame(*data_.memory,multiplayerDivision_),ignored);releaseInput();
}
void NativeGameSession::registerMultiplayer(){
    newMultiplayerCheckpoint_=captureMultiplayerCheckpoint();
    newMultiplayer_=multiplayerStore_->save({NativeCareerStore::newId(),multiplayerTitle_,playedNow()},newMultiplayerCheckpoint_,{});
    completeMultiplayerCreation();
}
void NativeGameSession::completeMultiplayerCreation(){
    if(!careerStore_->flush()){showMultiplayerPanel(MultiplayerPanel::CreateError);return;}
    multiplayerStore_->setLastUsed(newMultiplayer_->key());
    if(!careerStore_->flush()){showMultiplayerPanel(MultiplayerPanel::CreateError);return;}
    activeMultiplayer_=*newMultiplayer_;multiplayerCheckpoint_=std::move(newMultiplayerCheckpoint_);lastMultiplayer_=activeMultiplayer_->key();multiplayerSuspended_=false;multiplayerDraft_=false;newMultiplayer_.reset();
    activeCareer_.reset();checkpoint_.clear();suspendedSeason_.clear();multiplayerDirty_=false;showMultiplayerPanel(MultiplayerPanel::Home);
}
void NativeGameSession::cancelMultiplayerDraft(){
    try{if(newMultiplayer_)multiplayerStore_->cancelDraft(*newMultiplayer_,lastMultiplayer_);
        newMultiplayer_.reset();newMultiplayerCheckpoint_.clear();multiplayerDraft_=false;showMultiplayerPanel(MultiplayerPanel::Select);
    }catch(const std::exception& error){multiplayerNotice_=error.what();multiplayerNoticeReturn_=MultiplayerPanel::CreateError;showMultiplayerPanel(MultiplayerPanel::Notice);}
}
void NativeGameSession::loadMultiplayer(const std::string& id){
    try{
        const auto saved=multiplayerStore_->read(id);
        MultiplayerBytes bytes;SavedGameEntry entry;
        if(activeMultiplayer_&&activeMultiplayer_->key()==id&&!multiplayerCheckpoint_.empty()){bytes=multiplayerCheckpoint_;entry=*activeMultiplayer_;}
        else{if(!usable(saved.state))throw std::runtime_error(saved.state==SavedGameFileState::Unsupported?"Unsupported game version":"Saved game is unavailable");
            bytes=decodeNativeMultiplayerEnvelope(saved.data).checkpoint;for(const auto& item:multiplayerStore_->list())if(item.key()==id)entry=item;}
        restoreMultiplayerCheckpoint(bytes);
        multiplayerCheckpoint_=std::move(bytes);
        activeMultiplayer_=multiplayerStore_->save({entry.id,entry.name,playedNow()},multiplayerCheckpoint_,entry.folder);
        multiplayerSuspended_=activeMultiplayer_->competition;
        multiplayerDraft_=multiplayerPractice_=multiplayerDirty_=false;
        lastMultiplayer_=id;multiplayerStore_->setLastUsed(id);showMultiplayerPanel(MultiplayerPanel::Home);
        if(saved.state==SavedGameFileState::Recovered){multiplayerNotice_="Game recovery copy restored";multiplayerNoticeReturn_=MultiplayerPanel::Home;showMultiplayerPanel(MultiplayerPanel::Notice);}
    }catch(const std::exception& error){multiplayerNotice_=error.what();multiplayerNoticeReturn_=MultiplayerPanel::Select;showMultiplayerPanel(MultiplayerPanel::Notice);}
}
void NativeGameSession::showMultiplayerHome(){
    if(multiplayerPractice_){multiplayerPractice_=false;restoreMultiplayerCheckpoint(multiplayerCheckpoint_,{},errorAcknowledged_);}
    else if(multiplayerPanel_==MultiplayerPanel::None)saveMultiplayerCheckpoint(raceEnded());
    showMultiplayerPanel(MultiplayerPanel::Home);
}
void NativeGameSession::resumeMultiplayer(bool practice){
    multiplayerPractice_=false;restoreMultiplayerCheckpoint(multiplayerCheckpoint_,{},errorAcknowledged_);multiplayerPanel_=MultiplayerPanel::None;
    if(practice){multiplayerPractice_=true;menu_=std::make_unique<NativeMenuFlow>(*data_.memory);menu_->setNavigation(navigation_);(void)menu_->startPracticeSelection();}
    else if(!multiplayerSuspended_){(void)menu_->startCompetition();applyNativeMultiplayerScreenState(*data_.memory,NativeMultiplayerScreen::Matchup);multiplayerDirty_=true;saveMultiplayerCheckpoint();}
    releaseInput();
}
void NativeGameSession::saveMultiplayerCheckpoint(bool){
    if(!activeMultiplayer_||multiplayerDraft_||multiplayerPractice_||multiplayerPanel_!=MultiplayerPanel::None||careerPanel_!=CareerPanel::None||openingActive()||transitioning()||!multiplayer())return;
    multiplayerCheckpoint_=captureMultiplayerCheckpoint();
    activeMultiplayer_=multiplayerStore_->save({activeMultiplayer_->id,activeMultiplayer_->name,playedNow()},multiplayerCheckpoint_,activeMultiplayer_->folder);
    multiplayerSuspended_=activeMultiplayer_->competition;
    multiplayerDirty_=false;
}
void NativeGameSession::observeMultiplayerState(NativeMenuPage previous){
    if(!multiplayerStore_||!activeMultiplayer_||multiplayerDraft_||multiplayerPanel_!=MultiplayerPanel::None||careerPanel_!=CareerPanel::None||openingActive()||!menu_)return;
    if(multiplayerPractice_){if(!transitioning()&&menu_->page()==NativeMenuPage::Main)showMultiplayerHome();return;}
    if(page()!=previous)multiplayerDirty_=true;
    if(!transitioning()&&multiplayerDirty_&&menu_->page()!=NativeMenuPage::Race)saveMultiplayerCheckpoint();
    if(!transitioning()&&menu_->page()==NativeMenuPage::Main)showMultiplayerHome();
}
bool NativeGameSession::updateMultiplayer(double elapsed,const NativeGameInput& held,NativeGameUpdate& result){
    if(!multiplayerStore_||careerPanel_!=CareerPanel::None)return false;
    const auto pulse=multiplayerClock_.sample(held.menu,elapsed);
    if(multiplayerPanel_==MultiplayerPanel::Lan){
        const auto page=lan_->page();
        const auto revision=lan_->setup().revision();
        if(!lan_->update(held,pulse,result)){
            lan_.reset();
            showMultiplayerPanel(MultiplayerPanel::Menu);
            releaseInput(held.menu);
        }else if(page!=lan_->page()||revision!=lan_->setup().revision())multiplayerClock_.enterScreen(held.menu);
        return true;
    }
    if(multiplayerPanel_==MultiplayerPanel::Split){
        const auto previous=split_->phase();
        const auto action=split_->update(elapsed,held,pulse,data_.payload,result);
        if(action!=SplitScreenSession::Action::None){
            if(action==SplitScreenSession::Action::Multiplayer){
                splitSeries_={};
                multiplayerMenu_.returnFromRace();
            }else multiplayerMenu_.selectTrack();
            split_.reset();
            showMultiplayerPanel(MultiplayerPanel::Menu);
            releaseInput(held.menu);
        }else if(previous!=split_->phase())multiplayerClock_.enterScreen(held.menu);
        return true;
    }
    if(multiplayerPanel_!=MultiplayerPanel::None){
        if(storesFailed()&&!errorAcknowledged_&&!multiplayerDraft_&&multiplayerPanel_!=MultiplayerPanel::Notice){returnPanel_=CareerPanel::None;showCareerPanel(CareerPanel::SaveError);return false;}
        if(multiplayerPanel_==MultiplayerPanel::Menu){
            const auto previous=multiplayerMenu_.page();
            if(previous==MultiplayerMenu::Page::SingleRace)splitSeries_.detachMissing(held.split);
            const auto action=multiplayerMenu_.update(pulse,held.drivePreset);
            if(previous==MultiplayerMenu::Page::SingleRace&&multiplayerMenu_.page()!=previous)splitSeries_={};
            switch(action){
            case MultiplayerMenu::Action::Back:(void)depart(Departure::Mode);break;
            case MultiplayerMenu::Action::TurnBased:showMultiplayerPanel(MultiplayerPanel::Select);break;
            case MultiplayerMenu::Action::ComputerLink:
                lan_=std::make_unique<LanPlayer>(data_.payload);
                showMultiplayerPanel(MultiplayerPanel::Lan);
                break;
            case MultiplayerMenu::Action::StartRace:
                split_=std::make_unique<SplitScreenSession>(multiplayerMenu_.fixture(),splitSeries_);
                showMultiplayerPanel(MultiplayerPanel::Split);
                break;
            case MultiplayerMenu::Action::None:break;
            }
            if(previous!=multiplayerMenu_.page()||action!=MultiplayerMenu::Action::None)releaseInput(held.menu);
            return true;
        }
        auto selection=pulse;bool textConfirm=false;
        if(multiplayerPanel_==MultiplayerPanel::Title){
            for(const auto& key:held.rawKeys)setNativeRawKey(*multiplayerTextMemory_,key.code,key.pressed);
            if(!multiplayerTextReady_){if((held.menu.controls&16)||(*multiplayerTextMemory_)[0xead6+0x43]||(*multiplayerTextMemory_)[0xead6+0x44])return true;multiplayerTextReady_=true;}
            const auto scan=scanNativeNameInput(*multiplayerTextMemory_,0);if(scan.available){const auto c=std::uint8_t(scan.code);
                if(c==13)textConfirm=true;else if(c==8){if(multiplayerTextFresh_)multiplayerTitle_.clear();else if(!multiplayerTitle_.empty())multiplayerTitle_.pop_back();multiplayerTextFresh_=false;}
                else if(c>=32&&c<127){if(multiplayerTextFresh_)multiplayerTitle_.clear();multiplayerTextFresh_=false;if(multiplayerTitle_.size()<32)multiplayerTitle_+=char(c);}
                else if(scan.code==0x4c00)selection.controls|=1;else if(scan.code==0x4d00)selection.controls|=2;
            }
        }
        const auto state=multiplayerMenuState();const auto count=state.count+1;
        if(multiplayerPanel_==MultiplayerPanel::List){if((selection.controls&1)&&multiplayerListChoice_)--multiplayerListChoice_;if((selection.controls&2)&&multiplayerListChoice_+1<multiplayerList_.size())++multiplayerListChoice_;
            if((selection.controls&4)&&multiplayerListChoice_>=3)multiplayerListChoice_-=3;if((selection.controls&8)&&!multiplayerList_.empty())multiplayerListChoice_=std::min(multiplayerListChoice_+3,unsigned(multiplayerList_.size()-1));}
        else{if((selection.controls&1)&&multiplayerChoice_)--multiplayerChoice_;if((selection.controls&2)&&multiplayerChoice_+1<count)++multiplayerChoice_;for(unsigned n=0;n<count&&n<4;++n)if(selection.numberedKeys&(1u<<n))multiplayerChoice_=n;}
        if(selection.back){
            switch(multiplayerPanel_){
            case MultiplayerPanel::Select:(void)depart(Departure::MultiplayerMenu);break;
            case MultiplayerPanel::Home:(void)depart(Departure::MultiplayerSelect);break;
            case MultiplayerPanel::Title:cancelMultiplayerDraft();break;
            case MultiplayerPanel::Configuration:showMultiplayerPanel(MultiplayerPanel::Title);break;
            case MultiplayerPanel::List:showMultiplayerPanel(MultiplayerPanel::Select);break;
            case MultiplayerPanel::CreateError:cancelMultiplayerDraft();break;
            case MultiplayerPanel::Notice:showMultiplayerPanel(multiplayerNoticeReturn_);break;
            default:break;
            }releaseInput(held.menu);return true;
        }
        if(multiplayerPanel_==MultiplayerPanel::Configuration&&(selection.controls&12)&&multiplayerChoice_<2){if(multiplayerChoice_==0)multiplayerDivision_=(multiplayerDivision_+((selection.controls&4)?3:1))%4;else multiplayerLeague_=multiplayerLeague_?0:11;return true;}
        if(!(selection.controls&16)&&!textConfirm)return true;const auto choice=multiplayerChoice_;
        switch(multiplayerPanel_){
        case MultiplayerPanel::Select:
            switch(multiplayerActions_.at(choice)){
                case HomeAction::Continue:(void)depart(Departure::LoadMultiplayer,lastMultiplayer_);break;
                case HomeAction::NewCareer:(void)depart(Departure::NewMultiplayer);break;
                case HomeAction::Browse:showMultiplayerPanel(MultiplayerPanel::List);break;
            }
            break;
        case MultiplayerPanel::Home:if(choice<2)resumeMultiplayer(choice==1);else (void)depart(Departure::MultiplayerSelect);break;
        case MultiplayerPanel::Title:
            if(choice==1)cancelMultiplayerDraft();else{while(!multiplayerTitle_.empty()&&multiplayerTitle_.back()==' ')multiplayerTitle_.pop_back();while(!multiplayerTitle_.empty()&&multiplayerTitle_.front()==' ')multiplayerTitle_.erase(0,1);if(!multiplayerTitle_.empty())showMultiplayerPanel(MultiplayerPanel::Configuration);}break;
        case MultiplayerPanel::Configuration:if(choice==0)multiplayerDivision_=(multiplayerDivision_+1)%4;else if(choice==1)multiplayerLeague_=multiplayerLeague_?0:11;else if(choice==2)beginMultiplayerRoster();else cancelMultiplayerDraft();break;
        case MultiplayerPanel::List:if(multiplayerList_.empty())showMultiplayerPanel(MultiplayerPanel::Select);else (void)depart(Departure::LoadMultiplayer,multiplayerList_[multiplayerListChoice_].key());break;
        case MultiplayerPanel::CreateError:
            if(choice==0){careerStore_->retry();completeMultiplayerCreation();}
            else cancelMultiplayerDraft();
            break;
        case MultiplayerPanel::Notice:showMultiplayerPanel(multiplayerNoticeReturn_);break;
        default:break;
        }
        if(multiplayerPanel_==MultiplayerPanel::Title)for(const auto& key:held.rawKeys)setNativeRawKey(*multiplayerTextMemory_,key.code,key.pressed);
        releaseInput(held.menu);return true;
    }
    if(choosingRosterDriver()&&(held.menu.controls&12)&&!held.menu.back){
        if(pulse.controls&12){
            // Fill just the current original name field. Confirmation,
            // corrections and roster progression still use the disk rules.
            const unsigned seat=(*data_.memory)[0x5eb76];
            auto first=data_.memory->begin()+0x1ecab+(11-seat)*16;
            const std::string current(first,first+nameEntry_.state().position);
            const auto it=std::find(rosterProfiles_.begin(),rosterProfiles_.end(),current);
            const auto index=it==rosterProfiles_.end()?0:std::size_t(it-rosterProfiles_.begin());
            const auto step=(pulse.controls&4)?rosterProfiles_.size()-1:1;
            const auto& name=rosterProfiles_[(index+step)%rosterProfiles_.size()];
            std::fill_n(first,12,' ');
            std::copy(name.begin(),name.end(),first);
            nameLengths_.at(seat)=unsigned(name.size());
            (void)nameEntry_.beginResponsive(unsigned(name.size()));
            nameScreen_=std::make_unique<NativeOpeningNameScreen>(*data_.memory);
            nameScreen_->beginAttempt();
            for(unsigned char c:name)nameScreen_->drawCharacter(c);
        }
        return true;
    }
    if(multiplayerDraft_&&openingActive()&&pulse.back){
        if(opening_->page()==NativeOpeningPage::Name&&(*data_.memory)[0x5eb76]==0){showMultiplayerPanel(MultiplayerPanel::Configuration);return true;}
        const auto previous=menuImage();opening_->setNavigation(NativeMenuNavigation::Responsive);const auto action=opening_->back();opening_->setNavigation(navigation_);handleOpeningAction(action,previous,result);releaseInput(held.menu);return true;
    }
    if(activeMultiplayer_&&!multiplayerDraft_&&!transitioning()&&menu_){
        if(pulse.back&&(page()!=NativeMenuPage::Race||raceEnded())){
            if(multiplayerPractice_&&page()!=NativeMenuPage::Main&&page()!=NativeMenuPage::Race){menu_->setNavigation(NativeMenuNavigation::Responsive);(void)menu_->back();menu_->setNavigation(navigation_);if(menu_->page()!=NativeMenuPage::Main){releaseInput(held.menu);return true;}}
            showMultiplayerHome();releaseInput(held.menu);return true;
        }
        if(finishPending_&&!multiplayerPractice_){if(pulse.controls&16){finishPending_=false;saveMultiplayerCheckpoint();releaseInput(held.menu);result.raceExited=true;}return true;}
    }
    return false;
}
} // namespace scr::runtime
