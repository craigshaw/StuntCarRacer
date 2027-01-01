#pragma once
#include <windows.h>
#include "launcher/native_launcher.h"
#include <array>
#include <memory>

namespace scr::runtime {
// Keep the existing IDs stable for native commands and automation.
enum LauncherControl : unsigned { LauncherAdf=1001,LauncherDetails,LauncherDisplay,LauncherScaling,
    LauncherMotion,LauncherControls,LauncherNavigation,LauncherReset,LauncherQuit,LauncherPlay,LauncherScaleDetail,
    LauncherView,LauncherTiming,LauncherRollCage,LauncherGhost,DisplayTab,ControlsTab,GameplayTab,
    ResetKeys,ResetPad,BindingFirst,BindingLast=BindingFirst+19,ConfirmBinding,CancelBinding,ClearBinding,
    PadFirst,PadLast=PadFirst+StickRight-1,TestInputs };
constexpr unsigned launcherControlCount=TestInputs-LauncherAdf+1;
enum class LauncherAction { None, ChooseAdf, Play, Quit, Apply, Cancel, RefreshDisplay };

// The launcher and paused F10 editor use the same child windows. Their
// transactions belong to NativeLauncher and NativeDisplaySettings respectively.
class WindowsLauncher {
public:
    WindowsLauncher();
    ~WindowsLauncher();
    void create(HWND);
    void visible(bool);
    void openSettings(NativeDisplaySettings&,const NativeLauncher&);
    void sync(const NativeLauncher&);
    void layout(HWND);
    void paint(HDC,int,int,const NativeLauncher&,const std::wstring& error={});
    void drawButton(const DRAWITEMSTRUCT&);
    HBRUSH controlColour(HDC);
    LauncherAction command(unsigned,NativeLauncher&);
    LauncherAction navigate(unsigned,NativeLauncher&);
    LauncherAction poll(const DrivePad&,NativeLauncher&);
    bool key(unsigned,bool down,bool repeat,NativeLauncher&);
    void cancelCapture();
    bool capturing()const noexcept{return capture_!=0||testing_;}
    void releaseNavigation();
    void focusInitial(const NativeLauncher&);
    static constexpr UINT navigationMessage=WM_APP+32;
private:
    struct Artwork;
    struct Preview;
    std::unique_ptr<Artwork> artwork_;
    std::unique_ptr<Preview> preview_;
    HWND parent_{};
    std::array<HWND,launcherControlCount> controls_{};
    HWND child(unsigned id)const{return controls_[id-LauncherAdf];}
    std::array<HFONT,5> fonts_{};
    HBRUSH inputBrush_{};
    NativeDisplaySettings* editing_{};
    unsigned tab_{DisplayTab};
    bool visible_{true};
    unsigned previous_{~0u},padDown_{},capture_{},conflict_{};
    bool waitPad_{true},testing_{};
    std::array<bool,256> keys_{};
    DriveBindings displayed_;
    std::wstring hint_;
    double scale_{1};
    int left_{},top_{},right_{},bottom_{},margin_{},assetY_{},tabsY_{},rowsY_{},rowHeight_{},footerY_{},split_{},end_{},grid_{},padColumn_{},hintY_{};
    RECT picker_{};
    int px(int)const;
    void rebuildFonts();
    void selectFocus(int);
    void selectTab(unsigned,const NativeLauncher&);
    void change(NativeLauncher&,unsigned,int direction=1);
    const NativeDisplayPreferences& prefs(const NativeLauncher& model)const{return editing_?editing_->preferences():model.preferences();}
    DriveBindings& bindings(NativeLauncher& model){return editing_?editing_->draft().activeBindings():model.activeBindings();}
    void assign(unsigned,NativeLauncher&,bool confirmed=false);
    void refreshLights(unsigned key=0,unsigned changedPad=0);
    void drawPreview(HDC,RECT,const NativeLauncher&);
};
} // namespace scr::runtime
