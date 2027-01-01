#pragma once
#include "input/drive_input.h"
#include "menus/native_menu_navigation.h"
#include "presentation/camera_view.h"
#include "records/enhanced_time.h"
#include <filesystem>
#include <iterator>
#include <string>
#include <optional>

namespace scr::runtime {
enum class NativeScaling { Integer, Fit, Stretch };
enum class NativeFiltering { NearestNeighbour, Bilinear };
constexpr unsigned maximumIntegerScale=32;
// 320x200 bitmap pixels are displayed with the original 4:3 proportions.
constexpr int originalDisplayHeight=240;
struct NativeDisplayPreferences {
    bool fullscreen{},interpolate{};
    NativeScaling scaling{NativeScaling::Integer};
    DriveControlPreset controls{DriveControlPreset::Original};
    NativeMenuNavigation navigation{NativeMenuNavigation::Responsive};
    NativeFiltering filtering{NativeFiltering::NearestNeighbour};
    unsigned integerScale{}; // Zero selects the largest fitting integer scale.
    NativeView view{NativeView::Original};
    bool practiceGhost{true};
    TimingCategory timing{TimingCategory::Enhanced};
    bool translucentRollCage{true};
    std::array<DriveBindings,2> bindings{defaultBindings(DriveControlPreset::Original),defaultBindings(DriveControlPreset::Modern)};
    const DriveBindings& activeBindings()const noexcept{return bindings[unsigned(controls)];}
    DriveBindings& activeBindings()noexcept{return bindings[unsigned(controls)];}
    bool operator==(const NativeDisplayPreferences& other)const noexcept {
        return fullscreen==other.fullscreen&&interpolate==other.interpolate&&scaling==other.scaling&&controls==other.controls&&
            navigation==other.navigation&&filtering==other.filtering&&integerScale==other.integerScale&&view==other.view&&
            practiceGhost==other.practiceGhost&&timing==other.timing&&translucentRollCage==other.translucentRollCage&&bindings==other.bindings;
    }
};
NativeDisplayPreferences loadDisplayPreferences(const std::filesystem::path&,bool managed=false);
// Migration distinguishes a supported document from fallback display defaults.
std::optional<NativeDisplayPreferences> readDisplayPreferences(const std::filesystem::path&,bool managed=false);
bool saveDisplayPreferences(const std::filesystem::path&,const NativeDisplayPreferences&,bool managed=false);
const wchar_t* scalingName(NativeScaling)noexcept;
const wchar_t* filteringName(NativeFiltering)noexcept;
std::wstring integerScaleName(unsigned);
// Menu order is independent of the render-view IDs in verification reports.
struct DisplayViewChoice {NativeView view;const wchar_t* label;const char* key;unsigned firstVersion;};
inline constexpr DisplayViewChoice displayViews[]{
    {NativeView::Original,L"4:3 (Original)","original",6},
    {NativeView::Extended,L"4:3 (Extended)","extended",6},
    {NativeView::Widescreen,L"16:9","widescreen",7},
    {NativeView::Cinema,L"21:9","21x9",12},
    {NativeView::Ultrawide,L"32:9","ultrawide",8},
    {NativeView::AutoNative,L"Auto (Native)","auto",12}
};
unsigned displayViewIndex(NativeView)noexcept;
const wchar_t* viewName(NativeView)noexcept;
// Resolve Auto before rendering. The host clips the spare scenery to the client.
NativeView raceViewForDisplay(NativeView,int width,int height)noexcept;
std::array<PresentationRectangle,2> splitViewports(int width,int height)noexcept;
int displayWidthAtScale(NativeView,unsigned scale,int width=0,int height=0)noexcept;
PresentationRectangle displayRectangle(int width,int height,const NativeDisplayPreferences&,int sourceWidth=0);
PresentationRectangle displayCanvas(const PresentationRectangle&,int sourceWidth,const NativeDisplayPreferences&);
// Stable preference IDs are independent of tab and focus order.
constexpr unsigned rollCageRow=9;
constexpr unsigned displayPreferenceCount=10;
NativeDisplayPreferences originalPreferences()noexcept;
void changeDisplayPreference(NativeDisplayPreferences&,unsigned row,int direction=1);
// Bits shared by keyboard and controller navigation: up/down/left/right/A/B.
unsigned displayPadNavigation(const DrivePad&)noexcept;
bool gameMenuShortcut(unsigned virtualKey,bool textEntry,bool raceScreen,bool modeChooser)noexcept;
enum class NativeDisplayPage { Closed, Pause, Settings, QuitConfirmation, ClearGhostConfirmation };
enum class NativeDisplayAction { None, RestartPractice, LeaveRace, Quit, ClearGhost };
enum class NativeRaceMenu { None, Practice, Competitive };
enum class NativeQuitContext { General, Career, CareerRace, Multiplayer };
class NativeDisplaySettings {
public:
    explicit NativeDisplaySettings(NativeDisplayPreferences preferences={}):preferences_(preferences){}
    const NativeDisplayPreferences& preferences()const noexcept{return preferences_;}
    NativeDisplayPreferences& draft(){return preferences_;}
    NativeDisplayPage page()const noexcept{return page_;}
    bool blocksGame()const noexcept{return page_!=NativeDisplayPage::Closed;}
    unsigned selected()const noexcept{return selected_;}
    unsigned optionCount()const noexcept;
    bool canLeaveRace()const noexcept{return raceMenu_!=NativeRaceMenu::None;}
    bool canRestartPractice()const noexcept{return raceMenu_==NativeRaceMenu::Practice;}
    NativeQuitContext quitContext()const noexcept{return quitContext_;}
    void setPracticeGhostContext(bool active,std::wstring time={},bool canClear=false,std::wstring target=L"Career PB",TimingCategory timing=TimingCategory::Original){practice_=active;bestTime_=std::move(time);target_=std::move(target);practiceTiming_=timing;clearGhost_=active&&canClear;if(page_==NativeDisplayPage::Pause&&selected_>=optionCount())selected_=0;}
    TimingCategory practiceTiming()const noexcept{return practiceTiming_;}
    bool practiceGhostContext()const noexcept{return practice_;}
    bool canClearGhost()const noexcept{return clearGhost_;}
    const std::wstring& bestTime()const noexcept{return bestTime_;}
    const std::wstring& practiceTarget()const noexcept{return target_;}
    NativeDisplayAction takeAction()noexcept{const auto action=action_;action_=NativeDisplayAction::None;return action;}
    void openSettings(unsigned held=0);
    void openGameMenu(NativeRaceMenu,unsigned held=0,NativeQuitContext context=NativeQuitContext::General);
    void pause(unsigned held=0);
    void suspendRace(unsigned held=0,NativeRaceMenu race=NativeRaceMenu::Competitive,NativeQuitContext context=NativeQuitContext::General);
    void back();
    void navigate(unsigned controls);
    void pointAt(unsigned row){if(row<optionCount())selected_=row;}
    void activate();
    // Commit the draft only after a successful atomic save.
    void applied();
    void releaseNavigation()noexcept{previous_=0;waitForRelease_=true;}
    void toggleFullscreen()noexcept{preferences_.fullscreen=!preferences_.fullscreen;}
    void toggleInterpolation()noexcept{preferences_.interpolate=!preferences_.interpolate;}
private:
    NativeDisplayPreferences preferences_,before_;
    NativeDisplayPage page_{NativeDisplayPage::Closed},returnPage_{NativeDisplayPage::Closed};
    unsigned selected_{},previous_{};
    bool waitForRelease_{};
    NativeRaceMenu raceMenu_{NativeRaceMenu::None};
    bool practice_{},clearGhost_{};
    std::wstring bestTime_,target_;
    TimingCategory practiceTiming_{TimingCategory::Original};
    NativeDisplayAction action_{NativeDisplayAction::None};
    NativeQuitContext quitContext_{NativeQuitContext::General};
};
} // namespace scr::runtime
