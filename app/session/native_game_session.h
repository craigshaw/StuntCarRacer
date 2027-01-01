#pragma once
#include "assets/native_startup.h"
#include "menus/native_menu_flow.h"
#include "presentation/native_track_preview.h"
#include "race/race_scene.h"
#include "input/drive_input.h"
#include "presentation/native_palette_fade.h"
#include "menus/native_opening_flow.h"
#include "presentation/native_opening_render.h"
#include "menus/native_player_name.h"
#include "input/native_keyboard_input.h"
#include "menus/native_save_menu.h"
#include "persistence/native_save_state.h"
#include "persistence/native_save_store.h"
#include "persistence/native_career_checkpoint.h"
#include "persistence/native_multiplayer_checkpoint.h"
#include "persistence/native_multiplayer_store.h"
#include "menus/hall_browser.h"
#include "menus/multiplayer_menu.h"
#include "session/split_screen_session.h"
#include "session/lan_player.h"
#include <optional>

namespace scr::runtime {
struct NativeGameInput {
    NativeMenuInput menu;
    unsigned driveControls{};
    bool quit{};
    std::vector<NativeRawKeyEvent> rawKeys;
    DriveControlPreset drivePreset{DriveControlPreset::Original};
    // Host Game menu command; independent of the original keyboard quit gates.
    bool leaveRace{},restartPractice{};
    SplitDevices split;
    char textChar{};
    bool lanPreset{},lanEdit{};
};
enum class NativeGameUnavailable { none,menuRoute };
enum class NativeGameStart { OriginalOpening,EstablishedMenu };
struct NativeGameUpdate {
    bool raceStarted{},raceExited{};
    NativeGameUnavailable unavailable{};
    std::vector<GameAudioFrame> audio;
    std::vector<SplitScreenRace::AudioPair> splitAudio;
    std::shared_ptr<const GameAudioSeed> lanSeed;
    bool lanPause{};
};
// Original opening -> names -> roster -> menu -> selection -> race -> menu.
// The memory belongs to the session; leaving a race retains the recovered RNG,
// player and track-selection state instead of constructing another saved game.
class NativeGameSession {
public:
    NativeGameSession(const std::filesystem::path& pack,const std::filesystem::path& recordings,
        NativeGameStart start=NativeGameStart::OriginalOpening,const std::filesystem::path& saveFile={});
    NativeGameUpdate update(double elapsed,const NativeGameInput&);
    void enableCareers(const std::filesystem::path& dataRoot,const std::filesystem::path& sharedHallRoot={});
    void enableCareers(const std::filesystem::path& dataRoot,HallArchiveLocation original,HallArchiveLocation enhanced,
        const std::filesystem::path& settings={});
    bool requestClose();
    void enableMultiplayerGames(const std::filesystem::path& settings={});
    const MultiplayerMenu* multiplayerMenu()const noexcept{
        return multiplayerPanel_==MultiplayerPanel::Menu?&multiplayerMenu_:nullptr;
    }
    bool multiplayerHome()const noexcept{return multiplayerPanel_==MultiplayerPanel::Home;}
    bool multiplayerSelection()const noexcept{return multiplayerPanel_==MultiplayerPanel::Select;}
    const std::optional<SavedGameEntry>& activeMultiplayer()const noexcept{return activeMultiplayer_;}
    bool hasSuspendedChampionship()const noexcept{return multiplayerSuspended_;}
    // Restore validates on private memory before replacing the active session.
    // allowUnsaved is reserved for explicitly acknowledged retained-RAM Resume.
    MultiplayerBytes captureMultiplayerCheckpoint();
    void restoreMultiplayerCheckpoint(const MultiplayerBytes&,const NativeMenuInput& held={},bool allowUnsaved=false);
    bool closeReady()const noexcept{return closeReady_;}
    bool closePending()const noexcept{return departure_==Departure::Close;}
    bool multiplayer()const noexcept{return (*data_.memory)[0x5eb76]!=0;}
    const SplitScreenSession* splitScreen()const noexcept{return split_.get();}
    const LanPlayer* lanPlayer()const noexcept{return lan_.get();}
    void suspendLan(){if(lan_)lan_->suspend();}
    bool lanRacing()const noexcept{return lan_&&lan_->racing();}
    bool splitScreenMode()const noexcept{
        return split_||(multiplayerMenu()&&multiplayerMenu_.page()!=MultiplayerMenu::Page::Modes);
    }
    bool splitRacing()const noexcept{return split_&&split_->phase()==SplitScreenSession::Phase::Racing;}
    bool competitive()const noexcept{return lanRacing()||splitRacing()||(menu_&&menu_->competitive());}
    bool singleRace()const noexcept{return menu_&&menu_->singleRace();}
    std::string saveStatus()const;
    bool careerHome()const noexcept{return careerPanel_==CareerPanel::Home;}
    bool hasSuspendedSeason()const noexcept{return !suspendedSeason_.empty();}
    const std::optional<NativeCareerInfo>& activeCareer()const noexcept{return activeCareer_;}
    void setNavigation(NativeMenuNavigation);
    const std::vector<std::uint32_t>& render(bool interpolate=false,bool paused=false,NativeView view=NativeView::Original,unsigned seat=0);
    NativeMenuPage page()const noexcept{
        if(careerPanel_!=CareerPanel::None)return NativeMenuPage::Opening;
        if(splitRacing()||lanRacing())return NativeMenuPage::Race;
        if(multiplayerPanel_!=MultiplayerPanel::None)return NativeMenuPage::Opening;
        if(finishPending_)return NativeMenuPage::Race;
        if(openingActive())return NativeMenuPage::Opening;
        if(saveReturn_==SaveReturn::Roster)return NativeMenuPage::Roster;
        if(saveReturn_==SaveReturn::Standings)return NativeMenuPage::Standings;
        return menu_->page();
    }
    NativeMenuRenderState menuState()const{
        if(careerPanel_==CareerPanel::None&&multiplayerPanel_!=MultiplayerPanel::None)return multiplayerMenuState();
        if(careerPanel_!=CareerPanel::None){
            NativeMenuRenderState state;state.selected=careerPanel_==CareerPanel::List?listSelection_%3:careerSelection_;state.division=(*data_.memory)[0x1c9ce];
            if(careerPanel_==CareerPanel::Notice)state.count=0;
            else if(careerPanel_==CareerPanel::Home)state.count=unsigned(homeActions_.size()-1);
            else if(careerPanel_==CareerPanel::SaveError||careerPanel_==CareerPanel::CreateError)state.count=1;
            else if(careerPanel_==CareerPanel::List){const auto first=(listSelection_/3)*3;state.count=careerList_.empty()?0:unsigned(std::min<std::size_t>(3,careerList_.size()-first))-1;}
            else state.count=2;
            return state;
        }
        if(!openingActive())return menu_->renderState();
        auto state=opening_->renderState();
        // The player groups all modes under Multi Player. Leave the recovered
        // menu bounds in RAM intact for input, checkpoints and original tests.
        if(multiplayerStore_&&openingPage()==NativeOpeningPage::Mode){state.count=1;state.disabledRows=0;}
        return state;
    }
    bool openingActive()const noexcept{return careerPanel_==CareerPanel::None&&multiplayerPanel_==MultiplayerPanel::None&&opening_&&!opening_->complete();}
    NativeOpeningPage openingPage()const noexcept{return opening_?opening_->page():NativeOpeningPage::Complete;}
    bool enteringName()const noexcept{return openingActive()&&opening_->page()==NativeOpeningPage::Name;}
    bool choosingRosterDriver()const noexcept{return multiplayerDraft_&&enteringName()&&rosterProfiles_.has_value();}
    bool editingMultiplayerText()const noexcept{return (lan_&&lan_->editing())||(split_&&split_->editing());}
    bool editingName()const noexcept{return editingMultiplayerText()||enteringName()||multiplayerPanel_==MultiplayerPanel::Title||savePhase()==NativeSaveMenuPhase::SaveName;}
    bool usingTextInput()const noexcept{return editingName()||bool(saveMenu_);}
    std::optional<NativeSaveMenuPhase> savePhase()const noexcept{return saveMenu_?std::optional{saveMenu_->phase()}:std::nullopt;}
    const NativeMemory& memory()const noexcept{return *data_.memory;}
    const RaceScene& race()const noexcept{return race_;}
    const PersonalBestLaps& personalBestLaps()const noexcept{return personalBestLaps_;}
    const EnhancedPersonalBests* enhancedPersonalBests()const noexcept{return enhancedBests_.get();}
    void setTimingCategory(TimingCategory);
    TimingCategory effectiveTimingCategory()const noexcept;
    // Stage-5 browsing supplies a validated, immutable rival loaded off-thread.
    void startEnhancedHallChallenge(std::shared_ptr<const PinnedEnhancedHallGhost>,const NativeMenuInput& held={});
    void requestEnhancedHallChallenge(const EnhancedHallAttempt&);
    void setPracticeGhostVisible(bool visible)noexcept{practiceGhostVisible_=visible;}
    void setTranslucentRollCage(bool enabled)noexcept{translucent_=enabled;race_.setTranslucentRollCage(enabled);}
    bool practiceGhostActive()const noexcept;
    bool canClearPracticeGhost()const;
    std::string practiceGhostTime()const;
    std::string practiceGhostTarget()const;
    bool clearPracticeGhost();
    std::string ghostFeedback()const;
    bool ghostFeedbackWarning()const;
    HallArchiveRead sharedHall()const;
    EnhancedHallRead enhancedHall()const;
    bool flushRecords();
    const HallBrowser* hallBrowser()const noexcept{return hallBrowserActive_?&hallBrowser_:nullptr;}
    bool raceEnded()const noexcept{return !lanRacing()&&!splitRacing()&&page()==NativeMenuPage::Race&&(finishPending_||race_.liveTerminal());}
    bool canRestartPractice()const noexcept{return page()==NativeMenuPage::Race&&!transitioning()&&!competitive()&&!raceEnded();}
    bool transitioning()const noexcept{return transition_!=Transition::None;}
    void releaseInput(const NativeMenuInput& held={})noexcept;
private:
    enum class CareerPanel {None,Home,List,Notice,SaveError,CreateError,Departure};
    enum class Departure {None,Close,NewCareer,LoadCareer,Multiplayer,MultiplayerMenu,MultiplayerSelect,NewMultiplayer,LoadMultiplayer,Mode};
    enum class HomeAction {Continue,NewCareer,Browse};
    std::unique_ptr<NativeMemory> checkpointBaseline_;
    MultiplayerBytes multiplayerRaceCheckpoint_;
    bool multiplayerCheckpointEnabled_{};
    NativeMultiplayerCheckpoint multiplayerContinuation()const;
    void retainMultiplayerMatchup();
    bool updateMultiplayerFinish(double,const NativeGameInput&,NativeGameUpdate&);
    std::unique_ptr<NativeMemory> careerDraft_;
    unsigned draftNameLength_{};
    std::unique_ptr<NativeCareerStore> careerStore_;
    std::unique_ptr<NativeMultiplayerStore> multiplayerStore_;
    enum class MultiplayerPanel {None,Menu,Select,Home,List,Title,Configuration,CreateError,Notice,Split,Lan};
    MultiplayerMenu multiplayerMenu_;
    std::vector<std::string> driverProfiles();
    std::optional<DriverNameEditor> rosterProfiles_;
    SplitSeries splitSeries_;
    std::unique_ptr<LanPlayer> lan_;
    std::unique_ptr<SplitScreenSession> split_;
    bool translucent_{true};
    MultiplayerPanel multiplayerPanel_{MultiplayerPanel::None};
    MultiplayerPanel multiplayerNoticeReturn_{MultiplayerPanel::Select};
    std::optional<SavedGameEntry> activeMultiplayer_,newMultiplayer_;
    MultiplayerBytes multiplayerCheckpoint_,newMultiplayerCheckpoint_;
    bool multiplayerSuspended_{},multiplayerDraft_{},multiplayerPractice_{},multiplayerDirty_{},multiplayerTextFresh_{},multiplayerTextReady_{};
    unsigned multiplayerChoice_{},multiplayerListChoice_{},multiplayerDivision_{},multiplayerLeague_{};
    std::string multiplayerTitle_,lastMultiplayer_,multiplayerNotice_;
    std::vector<SavedGameEntry> multiplayerList_;
    std::vector<HomeAction> multiplayerActions_;
    NativeMenuInputClock multiplayerClock_;
    std::unique_ptr<NativeMemory> multiplayerTextMemory_;
    void showMultiplayerPanel(MultiplayerPanel);
    void refreshMultiplayer();
    NativeMenuImage multiplayerImage()const;
    NativeMenuRenderState multiplayerMenuState()const;
    bool updateMultiplayer(double,const NativeGameInput&,NativeGameUpdate&);
    void beginMultiplayer();
    void beginMultiplayerRoster();
    void registerMultiplayer();
    void completeMultiplayerCreation();
    void cancelMultiplayerDraft();
    void loadMultiplayer(const std::string&);
    void showMultiplayerHome();
    void resumeMultiplayer(bool practice=false);
    void saveMultiplayerCheckpoint(bool terminal=false);
    void observeMultiplayerState(NativeMenuPage);
    std::unique_ptr<SharedHallStore> sharedHallStore_;
    std::unique_ptr<EnhancedHallStore> enhancedHallStore_;
    std::unique_ptr<EnhancedPersonalBests> enhancedBests_;
    TimingCategory timingCategory_{TimingCategory::Original};
    HallBrowser hallBrowser_;
    bool hallBrowserActive_{},hallResolving_{};
    std::uint64_t hallBrowserRequest_{},hallBrowserApplied_{};
    std::optional<std::uint64_t> enhancedChallengeRequest_;
    struct HallChallenge {
        NativeCareerCheckpoint continuation;
        std::shared_ptr<const PinnedHallGhost> target;
        std::shared_ptr<const PinnedEnhancedHallGhost> enhancedTarget;
        HallBoardKey board()const noexcept{return target?target->attempt.board:enhancedTarget->attempt.board;}
    };
    std::optional<HallChallenge> hallChallenge_;
    void openHallBrowser(const NativeMenuInput&);
    bool updateHallBrowser(double,const NativeGameInput&,NativeGameUpdate&);
    void requestHallBrowser();
    void startHallChallenge(std::shared_ptr<const PinnedHallGhost>,const NativeMenuInput&);
    void enterHallChallenge(HallChallenge,const NativeMenuInput&);
    void returnHallChallenge(const NativeMenuInput& held={});
    NativeMenuImage hallPreviewImage()const;
    bool creatingCareer_{},finishPending_{},closeReady_{},errorAcknowledged_{},multiplayerSetup_{};
    CareerPanel careerPanel_{CareerPanel::None},returnPanel_{CareerPanel::None},departureReturnPanel_{CareerPanel::None};
    Departure departure_{Departure::None};
    bool discardOnDeparture_{};
    unsigned careerSelection_{},listSelection_{};
    std::vector<NativeCareerInfo> careerList_;
    std::optional<NativeCareerInfo> activeCareer_,newCareer_;
    CareerBytes checkpoint_,newCheckpoint_,suspendedSeason_;
    std::vector<HomeAction> homeActions_;
    std::string recentCareerName_;
    void resetPlayerMode();
    std::vector<std::uint32_t> finishPixels_;
    std::optional<EnhancedClockDisplay> finishTiming_;
    NativeMenuInputClock careerClock_;
    std::string lastCareer_,notice_,loadCareer_;
    void showCareerPanel(CareerPanel);
    void showCareerHome();
    void refreshCareerHome();
    void openSinglePlayerMenu(bool captureSeason=true);
    void resumeSeason();
    NativeMenuImage careerImage()const;
    bool updateCareers(double,const NativeGameInput&,NativeGameUpdate&);
    void observeCareerState(NativeMenuPage previous);
    void saveCheckpoint(bool terminal=false);
    void restoreCheckpoint(const CareerBytes&);
    bool loadCareer(const std::string&);
    void beginCareer();
    void registerCareer();
    void completeCareerCreation();
    void cancelCareerCreation();
    void observeHallCompletions();
    bool storesFailed()const;
    bool flushStores(bool retry=false);
    std::string storeFailureSummary()const;
    bool depart(Departure,const std::string& id={});
    void completeDeparture();
    void checkSaveFailure();
    NativeStartupData data_;
    std::unique_ptr<NativeMenuFlow> menu_;
    std::unique_ptr<NativeOpeningFlow> opening_;
    NativePlayerNameEntry nameEntry_;
    std::unique_ptr<NativeOpeningNameScreen> nameScreen_;
    NativeSaveStore saveStore_;
    std::unique_ptr<NativeSaveMenu> saveMenu_;
    std::optional<NativeSavePayload> pendingSave_;
    enum class SaveReturn {None,Roster,Standings};
    SaveReturn saveReturn_{SaveReturn::None};
    NativeFireWait saveReturnFire_;
    bool saveLoaded_{};
    bool saveWriting_{};
    NativeTrackPreview preview_;
    PersonalBestLaps personalBestLaps_;
    std::optional<GhostLapKey> lapKey_;
    CareerFileState ghostFileState_{CareerFileState::Missing};
    unsigned lapImprovements_{},lapOverflows_{};
    unsigned enhancedImprovements_{};
    std::optional<EnhancedRecordNotice> enhancedRecordNotice_;
    std::optional<std::int64_t> enhancedLapRecord_,enhancedRaceRecord_;
    CareerFileState enhancedBestFileState_{CareerFileState::Missing};
    bool practiceGhostVisible_{true},ghostConditionsDiffer_{};
    double ghostNoticeSeconds_{};
    std::string ghostNotice_;
    void observePersonalBest();
    void prepareEnhancedRecords();
    void prepareEnhancedRecordDisplay();
    void observeEnhancedPersonalBest();
    void observeEnhancedRecord(const EnhancedHallAttempt&);
    RaceScene race_;
    FixedDriveClock driveClock_;
    DriveInputLatch driveLatch_;
    std::filesystem::path recordings_;
    std::vector<std::uint32_t> pixels_;
    NativeFireWait endFireWait_;
    bool quitPending_{};
    NativeView presentationView_{NativeView::Original};
    NativeMenuNavigation navigation_{NativeMenuNavigation::Original};
    NativeMenuInputClock navigationClock_;
    std::array<unsigned,8> nameLengths_{};
    bool previewPrepared_{};
    unsigned preparedTrack_{},preparedLeague_{};
    bool preparedCompetitive_{};
    enum class Transition {None,InitialMenu,OutPreview,InPreview,OutRace,RaceDelay,InRace,OutMenu,InMenu,OutCompetition,InCompetition,OutOpening,InOpening,OutHall,InHall,OutHallMenu,InHallMenu,OutSaveRoster,InSaveRoster,OutReplayFrame,InReplayFrame,OutRestartOpening,SaveDelay};
    Transition transition_{Transition::InitialMenu};
    NativePaletteFade fade_;
    std::vector<std::uint16_t> transitionIndices_;
    double raceDelay_{};
    void advanceTransition(double,NativeGameUpdate&);
    void preparePreview();
    void startRace();
    void startRaceAttempt();
    void leaveRace();
    NativeMenuImage menuImage()const;
    void updateOpening(const NativeGameInput&,double,NativeGameUpdate&);
    void handleOpeningAction(NativeOpeningAction,const NativeMenuImage&,NativeGameUpdate&);
    void handleSaveAction(const NativeSaveMenuResult&);
    void finishSave(bool cancelled=false);
    void showSaveReturn(const NativeMenuImage&);
    void replayGame(const NativeMenuImage&);
    NativeGameUpdate updateImpl(double,const NativeGameInput&);
    void finishResponsiveTransitions(NativeGameUpdate&);
    unsigned navigationScreen()const noexcept;
};
} // namespace scr::runtime
