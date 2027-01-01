#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <objidl.h>
#include <gdiplus.h>
#include "launcher/native_launcher.h"
#include "platform/windows/launcher.h"
#include "platform/windows/game_display.h"
#include "assets/local_asset_pack.h"
#include "persistence/player_preferences.h"
#include "race/race_scene.h"
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <stdexcept>

namespace {
using namespace scr::runtime;
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
std::string bytes(const std::filesystem::path& path){std::ifstream input(path,std::ios::binary);return {std::istreambuf_iterator<char>(input),{}};}
void write(const std::filesystem::path& path,const std::string& value){std::ofstream output(path,std::ios::binary);output.write(value.data(),std::streamsize(value.size()));}
NativeLaunchPaths paths(const std::filesystem::path& root){return {root/L"game.scr-assets",root/L"display.ini",root/L"game.scr-save",{}};}
void assets(const std::filesystem::path& pack,const std::filesystem::path& root,const std::filesystem::path& adf){
    auto files=paths(root);NativeLauncher missing(paths(root/L"never-imported"));require(!missing.ready(),"Missing data enabled Play");
    std::filesystem::copy_file(pack,files.pack,std::filesystem::copy_options::overwrite_existing);
    NativeLauncher ready(files);require(ready.ready(),"Verified pack did not enable Play");
    const auto before=bytes(files.pack);const auto unsupported=root/L"unsupported.adf";write(unsupported,std::string(901120,'x'));
    require(!ready.importDisk(unsupported)&&ready.ready()&&bytes(files.pack)==before,"Unsupported replacement destroyed good data");
    require(!ready.importDisk(root/L"absent.adf")&&ready.ready(),"Unreadable replacement disabled good data");
    write(files.pack,"damaged");ready.refreshAssets();require(!ready.ready()&&!ready.error().empty(),"Corrupt data did not enter recovery");
    std::filesystem::copy_file(pack,files.pack,std::filesystem::copy_options::overwrite_existing);
    if(!adf.empty()){
        const auto original=bytes(adf);importLocalAssetPack(adf,files.pack);
        require(bytes(files.pack)==before&&bytes(adf)==original,"Native import differs from Python pack or changed the ADF");
        require(localAssetSourceName(files.pack)==adf.filename().wstring(),"Imported source filename was lost");
        const auto unicodeSource=root/L"source-\u00e9-\u8eca.adf";std::filesystem::copy_file(adf,unicodeSource,std::filesystem::copy_options::overwrite_existing);
        importLocalAssetPack(unicodeSource,files.pack);require(localAssetSourceName(files.pack)==unicodeSource.filename().wstring(),"Unicode source metadata differs");
        std::filesystem::remove(unicodeSource);NativeLauncher retained(files);require(retained.ready(),"Imported assets still required the source disk");
        const auto metadataPending=std::filesystem::path(files.pack.wstring()+L".json.tmp");std::filesystem::create_directory(metadataPending);
        require(!retained.importDisk(adf)&&bytes(files.pack)==before&&retained.ready(),"Failed provenance write replaced a good pack");std::filesystem::remove(metadataPending);
        const auto locked=CreateFileW(files.pack.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);require(locked!=INVALID_HANDLE_VALUE,"Cannot lock test destination");
        require(!retained.importDisk(adf)&&bytes(files.pack)==before,"Failed atomic replacement changed a good pack");CloseHandle(locked);
        require(bytes(adf)==original,"Failure recovery modified the source ADF");
    }
}
void sharedInstallation(const std::filesystem::path& pack,const std::filesystem::path& root){
    namespace fs=std::filesystem;
    const auto exe=fs::absolute(root)/"install"/"Renamed.exe";
    const auto shared=playerDataLayout(exe.parent_path()/"recompdata");
    const auto standalone=portablePlayerDataLayout(exe);
    fs::create_directories(shared.root);
    require(parseNativeLaunchOptions(exe,{}).paths.dataRoot==standalone.root&&fs::is_empty(shared.root),
        "Empty recompdata displaced standalone storage or was modified");
    fs::create_directories(shared.pack.parent_path());
    fs::create_directories(standalone.pack.parent_path());
    const auto valid=bytes(pack);
    write(standalone.pack,valid);
    write(standalone.settings,"untouched");
    auto damaged=valid;damaged.back()^=1;
    write(shared.pack,damaged);
    const auto fallback=parseNativeLaunchOptions(exe,{});
    require(fallback.paths.pack==standalone.pack&&!fallback.paths.managedSettings&&bytes(shared.pack)==damaged,
        "Invalid payload displaced the standalone import or was modified");
    write(shared.pack,valid);
    write(shared.settings,"controls=modern\n");
    const auto direct=parseNativeLaunchOptions(exe,{});
    const auto play=parseNativeLaunchOptions(exe,{L"--play",L"--data-dir",shared.root.wstring()});
    require(direct.mode==NativeLaunchMode::Launcher&&direct.paths.managedSettings&&direct.paths.pack==play.paths.pack&&
        direct.paths.settings==play.paths.settings&&direct.paths.dataRoot==play.paths.dataRoot&&
        direct.dataLayout.careers==shared.careers&&direct.dataLayout.multiplayer==shared.multiplayer&&
        direct.dataLayout.originalHall.root==shared.originalHall.root&&direct.dataLayout.enhancedHall.root==shared.enhancedHall.root,
        "Direct launch did not share the complete installation");
    NativeLauncher launcher(direct.paths);
    require(launcher.preferences().controls==DriveControlPreset::Modern&&launcher.saveForPlay()&&
        bytes(shared.settings).rfind("SCR display 13\n",0)==0,"Direct launch lost managed settings compatibility");
    auto edited=bytes(shared.settings);
    edited.replace(edited.find("aspect=original"),15,"aspect=auto");
    write(shared.settings,edited);
    require(NativeLauncher(play.paths).preferences().view==NativeView::AutoNative&&bytes(standalone.settings)=="untouched",
        "Managed aspect edit failed or standalone settings changed");
    require(parseNativeLaunchOptions(exe,{L"--data-dir",shared.root.wstring()}).paths.managedSettings,
        "Explicit shared data path downgraded settings");
    require(parseNativeLaunchOptions(exe,{},standalone.root).paths.pack==standalone.pack&&
        parseNativeLaunchOptions(exe,{L"--data-dir",standalone.root.wstring()},shared.root).paths.pack==standalone.pack,
        "Automatic discovery displaced an override");
}
void managedSettings(const std::filesystem::path& root){
    auto files=paths(root);files.managedSettings=true;
    const auto& ini=files.settings;
    write(ini,"timing=original\naspect=auto\ncontrols=modern\ntranslucent-roll-cage=0\n");
    require(!readDisplayPreferences(ini),"Partial launcher settings weakened standalone validation");
    NativeLauncher first(files);
    require(first.preferences().controls==DriveControlPreset::Modern&&first.preferences().view==NativeView::AutoNative&&
        first.preferences().timing==TimingCategory::Original&&first.preferences().practiceGhost&&!first.preferences().translucentRollCage&&first.saveForPlay(),"First-run edits lost");
    require(savePlayerSelection(ini,"My Driver")&&savePlayerSelection(ini,"My Cup",true),"Cannot save managed selections");
    require(saveDisplayPreferences(ini,{},true),"Cannot return to 4:3");
    const auto original=bytes(ini);
    require(original.rfind("SCR display 13\n",0)==0,"Returning to 4:3 disabled launcher edits");
    NativeDisplayPreferences previous;previous.view=NativeView::AutoNative;
    require(saveDisplayPreferences(ini,previous),"Cannot seed v12 settings");
    write(ini,bytes(ini)+"translucent-roll-cage=0\n");
    NativeLauncher upgraded(files);
    require(upgraded.preferences().view==NativeView::AutoNative&&!upgraded.preferences().translucentRollCage&&
        upgraded.saveForPlay()&&!loadDisplayPreferences(ini).translucentRollCage,"Managed edit during upgrade failed");
    for(const auto& item:displayViews){
        auto text=original;
        text.replace(text.find("aspect=original"),15,std::string("aspect=")+item.key);
        write(ini,text);
        NativeLauncher edited(files);
        require(edited.preferences().view==item.view&&edited.saveForPlay(),"External aspect edit failed");
        const auto last=loadPlayerSelections(ini);
        require(last.career=="My Driver"&&last.multiplayer=="My Cup","Managed settings lost game selections");
    }
    for(const auto* bad:{"aspect=auto\naspect=extended\n","controls=bad\n","translucent-roll-cage=2\n","SCR display 99\naspect=original\n","other=0\n","last-career-folder=Other\n"}){
        write(ini,bad);NativeLauncher damaged(files);
        require(!damaged.saveForPlay()&&bytes(ini)==bad,"Invalid managed settings overwritten");
    }
    std::filesystem::remove(ini);
}
void preferences(const std::filesystem::path& root){
    const auto files=paths(root);const NativeDisplayPreferences original{};require(saveDisplayPreferences(files.settings,original),"Cannot seed settings");
    NativeLauncher staged(files);staged.change(0);staged.change(1);staged.change(2);staged.change(3);staged.change(rollCageRow);
    require(loadDisplayPreferences(files.settings)==original,"Launcher edits saved before Play");
    {NativeLauncher closed(files);require(closed.preferences()==original,"Closing did not discard pending changes");}
    const auto temporary=std::filesystem::path(files.settings.wstring()+L".tmp");std::filesystem::create_directory(temporary);
    require(!staged.saveForPlay()&&loadDisplayPreferences(files.settings)==original&&staged.preferences().interpolate,"Failed save lost staged values or replaced settings");
    std::filesystem::remove(temporary);require(staged.saveForPlay()&&loadDisplayPreferences(files.settings)==staged.preferences(),"Play did not save shared preferences");
    auto faithful=original;faithful.navigation=NativeMenuNavigation::Original;faithful.timing=TimingCategory::Original;
    staged.resetPreferences();require(staged.preferences()==faithful&&staged.ready(),"Restoring defaults changed assets or did not restore Original navigation");require(staged.saveForPlay(),"Cannot restore original preferences");
    NativeLauncher overridden(files,true,true);require(overridden.preferences().fullscreen&&overridden.preferences().interpolate,"Launch override not visible");
    require(overridden.saveForPlay()&&loadDisplayPreferences(files.settings)==faithful,"Play persisted a launch-only override");
    overridden.change(2);overridden.change(2);require(overridden.saveForPlay()&&loadDisplayPreferences(files.settings).interpolate,"Explicit preference edit did not override launch policy");
    const auto defaults=parseNativeLaunchOptions(nativeExecutablePath(),{});
    require(defaults.paths.pack.is_absolute()&&defaults.paths.recordings.empty(),"Player defaults depend on working directory or enable recording");
    write(files.settings,"SCR display 99\nfuture settings\n");NativeLauncher future(files);require(!future.saveForPlay()&&bytes(files.settings)=="SCR display 99\nfuture settings\n","Play silently overwrote unsupported settings");future.resetPreferences();require(future.saveForPlay(),"Explicit defaults could not replace preserved future settings");
    bool preserved=false;for(const auto& file:std::filesystem::directory_iterator(root))if(file.path().filename().wstring().find(L"display.ini.unsupported-")==0)preserved|=bytes(file.path())=="SCR display 99\nfuture settings\n";require(preserved,"Reset did not preserve unknown settings bytes");
}
void mappedPreferences(const std::filesystem::path& root){
    const auto file=root/L"bindings.ini";
    NativeDisplayPreferences custom;
    custom.bindings[0].keyboard[0]='Z';
    custom.bindings[1].keyboard[9]=VK_SHIFT;
    custom.bindings[0].gamepad[8]=PadB;
    custom.bindings[1].gamepad[1]=PadY;
    for(bool managed:{false,true}){
        require(saveDisplayPreferences(file,custom,managed),"Cannot save mappings");
        require(savePlayerSelection(file,"Example career",false),"Cannot save selection with custom bindings");
        require(readDisplayPreferences(file,managed)==custom&&bytes(file).rfind("SCR display 14\n",0)==0,"Preset maps failed to round trip");
        const auto valid=bytes(file);
        auto invalid=custom;invalid.bindings[1].gamepad[0]=PadA;
        require(!saveDisplayPreferences(file,invalid,managed)&&bytes(file)==valid,"Duplicate input overwrote bindings");
        for(auto invalidRow:{"0,0","90,90","80,38","256,38","-1,38","90,38,0"}){
            auto broken=valid;
            broken.replace(broken.find("90,38"),5,invalidRow);
            write(file,broken);
            require(!readDisplayPreferences(file,managed),"Malformed/duplicate/reserved key was accepted");
        }
        write(file,valid);
        require(saveDisplayPreferences(file,{},managed)&&loadPlayerSelections(file).career=="Example career","Reset discarded the selected career");
        require(loadDisplayPreferences(file,managed)==NativeDisplayPreferences{},"Legacy preferences failed to recover defaults");
    }
}
void recording(const std::filesystem::path& pack,const std::filesystem::path& root){
    RaceScene normal,recorded;normal.loadNative(pack,{});recorded.loadNative(pack,root/L"explicit-recording");
    require(normal.liveRecording().empty()&&!recorded.liveRecording().empty(),"Recording opt-in differs");
    for(unsigned tick=0;tick<96;++tick){const unsigned control=tick<16?0:17;
        require(normal.stepLive(control)==recorded.stepLive(control),"Recording affected race lifetime");
        require(normal.renderLive(.5)==recorded.renderLive(.5)&&normal.liveTicks()==recorded.liveTicks(),"Recording affected simulation or presentation");}
    for(unsigned tick=0;tick<600&&!normal.liveTerminal();++tick)
        require(normal.stepLive(0,true)==recorded.stepLive(0,true),"Recording affected the original quit gate");
    require(normal.liveTerminal()&&recorded.liveTerminal(),"Recording test did not reach race exit");
    auto normalMemory=std::make_unique<std::array<std::uint8_t,0x80000>>(),recordedMemory=std::make_unique<std::array<std::uint8_t,0x80000>>();
    normal.finishLiveExit(*normalMemory);recorded.finishLiveExit(*recordedMemory);
    require(*normalMemory==*recordedMemory,"Recording changed persistent simulation memory");
    normal.resetLive();require(normal.liveRecording().empty()&&normal.liveTicks()==0,"Reset enabled recording");
}
WindowsLauncher* activeView{};NativeLauncher* activeModel{};bool drawingStatePreserved=true;
HWND observedControl{};
unsigned bufferedDraws{},directDraws{};
// Final screenshots miss the native border shown between two paints. Watch
// the actual child messages, including synchronous selection changes.
struct Repaints {unsigned selections{},paints{};};
LRESULT CALLBACK watchControl(HWND window,UINT message,WPARAM key,LPARAM data,UINT_PTR,DWORD_PTR ref){
    auto& events=*reinterpret_cast<Repaints*>(ref);
    if(message==CB_SETCURSEL)++events.selections;
    if(message==WM_PAINT)++events.paints;
    return DefSubclassProc(window,message,key,data);
}
void checkIsolatedChange(HWND window,WindowsLauncher& view,NativeLauncher& model,LauncherControl setting,
    std::initializer_list<unsigned> unaffected){
    const auto target=GetDlgItem(window,setting);
    SetFocus(target);
    RedrawWindow(window,nullptr,nullptr,RDW_UPDATENOW|RDW_ALLCHILDREN);
    Repaints events;
    observedControl=target;bufferedDraws=directDraws=0;
    for(auto id:unaffected){
        auto control=GetDlgItem(window,id);
        require(IsWindowVisible(control)&&SetWindowSubclass(control,watchControl,1,reinterpret_cast<DWORD_PTR>(&events)),
            "Cannot observe the visible settings controls");
    }
    for(unsigned n=0;n<4;++n){
        if(setting==LauncherScaling){
            // Fit -> Integer -> Fit also replaces the adjacent control's choices.
            view.navigate(0,model);
            require(view.navigate(n%2?8:4,model)==LauncherAction::RefreshDisplay,"New sizing did not request a display update");
            require(view.navigate(0,model)==LauncherAction::None,"Navigation release requested a display update");
        }else SendMessageW(target,BM_CLICK,0,0);
        // F10 refreshes the game behind the controls after handling input.
        InvalidateRect(window,nullptr,FALSE);
        RedrawWindow(window,nullptr,nullptr,RDW_UPDATENOW|RDW_ALLCHILDREN);
    }
    for(auto id:unaffected)RemoveWindowSubclass(GetDlgItem(window,id),watchControl,1);
    observedControl=nullptr;
    if(bufferedDraws!=4||directDraws)throw std::runtime_error("Expected one buffered paint per change to "+std::to_string(setting)+
        ", observed "+std::to_string(bufferedDraws)+" buffered paints and "+std::to_string(directDraws)+" direct paints");
    if(events.selections||events.paints)throw std::runtime_error("Setting "+std::to_string(setting)+" caused "+std::to_string(events.selections)+
        " unrelated selection writes and "+std::to_string(events.paints)+" unrelated repaints");
    require(GetFocus()==target,"Changing a setting moved keyboard focus");
}
void checkBindingLights(HWND window,WindowsLauncher& view,NativeLauncher& model){
    const auto flush=[&]{RedrawWindow(window,nullptr,nullptr,RDW_UPDATENOW|RDW_ALLCHILDREN);};
    flush();
    Repaints key,pad,unrelated;
    for(unsigned id=BindingFirst;id<=BindingLast;++id){
        auto& counts=id==BindingFirst?key:id==BindingFirst+18?pad:unrelated;
        require(SetWindowSubclass(GetDlgItem(window,id),watchControl,1,reinterpret_cast<DWORD_PTR>(&counts)),
            "Cannot observe input indicators");
    }
    // Win32 sets the previous-state bit for both auto-repeat and key-up.
    view.key('W',true,false,model);flush();
    view.key('W',true,true,model);flush();
    view.key('W',false,true,model);flush();
    DrivePad held{true};held.buttons=0x1000;
    for(auto input:{DrivePad{},held,held,DrivePad{}}){
        require(view.poll(input,model)==LauncherAction::None,"Input test requested a display update");
        flush();
    }
    for(unsigned id=BindingFirst;id<=BindingLast;++id)RemoveWindowSubclass(GetDlgItem(window,id),watchControl,1);
    require(key.paints==2&&pad.paints==2&&!unrelated.paints,"Input tests must redraw only the pressed and released bindings");
}
LRESULT CALLBACK procedure(HWND window,UINT kind,WPARAM key,LPARAM data){
    if(kind==WM_COMMAND&&observedControl&&reinterpret_cast<HWND>(data)==observedControl&&HIWORD(key)==BN_CLICKED){
        activeView->command(LOWORD(key),*activeModel);
        return 0;
    }
    if(kind==WM_DRAWITEM&&activeView){
        const auto& item=*reinterpret_cast<DRAWITEMSTRUCT*>(data);
        // Owner-drawn buttons also receive ODA_SELECT and ODA_FOCUS hints.
        // Only the final, complete face should be drawn.
        if(observedControl&&item.hwndItem==observedControl&&(item.itemAction&ODA_DRAWENTIRE)){
            if(GetObjectType(item.hDC)==OBJ_MEMDC)++bufferedDraws;
            else ++directDraws;
        }
        const auto mode=GetBkMode(item.hDC);const auto colour=GetTextColor(item.hDC);const auto background=GetBkColor(item.hDC);
        activeView->drawButton(item);
        drawingStatePreserved&=GetBkMode(item.hDC)==mode&&GetTextColor(item.hDC)==colour&&GetBkColor(item.hDC)==background;
        return TRUE;
    }
    return DefWindowProcW(window,kind,key,data);
}
void snapshot(const std::filesystem::path& root,NativeLauncher& model,int width,int height,const wchar_t* name){
    WNDCLASSW type{};type.lpfnWndProc=procedure;type.hInstance=GetModuleHandleW(nullptr);type.lpszClassName=L"SCRLauncherTest";RegisterClassW(&type);
    const auto window=CreateWindowExW(WS_EX_TOOLWINDOW,type.lpszClassName,L"Launcher test",WS_POPUP|WS_CLIPCHILDREN,-30000,-30000,width,height,nullptr,nullptr,type.hInstance,nullptr);
    require(window!=nullptr,"Cannot create launcher test window");
    WindowsLauncher view;activeView=&view;activeModel=&model;view.create(window);view.sync(model);ShowWindow(window,SW_SHOWNOACTIVATE);view.focusInitial(model);
    require(GetFocus()==GetDlgItem(window,model.ready()?LauncherPlay:LauncherAdf),"Initial launcher focus differs");
    require(view.navigate(16,model)==LauncherAction::None,"Held confirm activated launcher");view.navigate(0,model);
    require(view.navigate(16,model)==(model.ready()?LauncherAction::Play:LauncherAction::ChooseAdf),"Fresh controller confirm differs");view.navigate(0,model);
    if(model.ready()){
        SetFocus(GetDlgItem(window,LauncherMotion));const bool previous=model.preferences().interpolate;
        view.navigate(8,model);view.navigate(8,model);require(model.preferences().interpolate!=previous,"Controller setting change or held-input gate differs");view.navigate(0,model);model.resetPreferences();view.sync(model);
        const auto sizing=GetDlgItem(window,LauncherScaling),detail=GetDlgItem(window,LauncherScaleDetail);
        require(GetNextDlgTabItem(window,sizing,FALSE)==detail,"Tab order skipped the dependent scale/filter control");
        SetFocus(sizing);view.navigate(2,model);view.navigate(0,model);require(GetFocus()==detail,"Controller focus skipped the dependent control");
        SendMessageW(detail,CB_SETCURSEL,3,0);view.command(LauncherScaleDetail,model);require(model.preferences().integerScale==3,"Launcher did not select a fixed integer scale");
        model.change(1);view.sync(model);require(SendMessageW(detail,CB_GETCOUNT,0,0)==2,"Fit did not expose the separate filter choices");
        SendMessageW(detail,CB_SETCURSEL,1,0);view.command(LauncherScaleDetail,model);require(model.preferences().filtering==NativeFiltering::Bilinear,"Launcher filter choice was not applied");
        model.change(1);model.change(1);view.sync(model);require(SendMessageW(detail,CB_GETCURSEL,0,0)==3,"Switching modes lost the chosen integer scale");
        const auto raceView=GetDlgItem(window,LauncherView);
        require(SendMessageW(raceView,CB_GETCOUNT,0,0)==6,"Aspect menu does not offer all six views");
        wchar_t aspectLabel[64]{};SendMessageW(raceView,CB_GETLBTEXT,0,reinterpret_cast<LPARAM>(aspectLabel));
        require(std::wstring(aspectLabel)==L"4:3 (Original)","Original aspect label differs");
        SendMessageW(raceView,CB_GETLBTEXT,1,reinterpret_cast<LPARAM>(aspectLabel));
        require(std::wstring(aspectLabel)==L"4:3 (Extended)","Extended aspect label differs");
        SendMessageW(raceView,CB_SETCURSEL,1,0);view.command(LauncherView,model);
        require(model.preferences().view==NativeView::Extended,"Launcher did not select Extended");
        SendMessageW(raceView,CB_GETLBTEXT,2,reinterpret_cast<LPARAM>(aspectLabel));
        require(std::wstring(aspectLabel)==L"16:9","Widescreen aspect label differs");
        SendMessageW(raceView,CB_SETCURSEL,2,0);view.command(LauncherView,model);
        require(model.preferences().view==NativeView::Widescreen,"Launcher did not select 16:9");
        SendMessageW(raceView,CB_GETLBTEXT,3,reinterpret_cast<LPARAM>(aspectLabel));
        require(std::wstring(aspectLabel)==L"21:9","21:9 aspect label differs");
        // A mouse selection can leave a native white inset with no pending
        // paint. The selection handler must request the buffered frame itself.
        SetFocus(raceView);
        SendMessageW(raceView,CB_SETCURSEL,3,0);
        ValidateRect(raceView,nullptr);
        observedControl=raceView;bufferedDraws=directDraws=0;
        view.command(LauncherView,model);
        UpdateWindow(raceView);
        observedControl=nullptr;
        if(!bufferedDraws||directDraws)throw std::runtime_error("Expected a buffered redraw after selection, observed "+
            std::to_string(bufferedDraws)+" buffered draws and "+std::to_string(directDraws)+" direct draws");
        require(GetFocus()==raceView,"Selecting an aspect ratio lost the outer focus outline");
        require(model.preferences().view==NativeView::Cinema,"Launcher did not select 21:9");
        SendMessageW(raceView,CB_GETLBTEXT,4,reinterpret_cast<LPARAM>(aspectLabel));
        require(std::wstring(aspectLabel)==L"32:9","Ultrawide aspect label differs");
        SendMessageW(raceView,CB_SETCURSEL,4,0);view.command(LauncherView,model);
        require(model.preferences().view==NativeView::Ultrawide,"Launcher did not select 32:9");
        SendMessageW(raceView,CB_GETLBTEXT,5,reinterpret_cast<LPARAM>(aspectLabel));
        require(std::wstring(aspectLabel)==L"Auto (Native)","Auto aspect label differs");
        SendMessageW(raceView,CB_SETCURSEL,5,0);view.command(LauncherView,model);
        require(model.preferences().view==NativeView::AutoNative,"Launcher did not select Auto");
        SetFocus(raceView);view.navigate(8,model);view.navigate(0,model);
        require(model.preferences().view==NativeView::Original&&SendMessageW(raceView,CB_GETCURSEL,0,0)==0,"Launcher wrap lost Original");
        const auto cage=GetDlgItem(window,LauncherRollCage);
        SetFocus(GetDlgItem(window,LauncherMotion));view.navigate(2,model);view.navigate(0,model);
        require(GetFocus()==cage&&GetNextDlgTabItem(window,GetDlgItem(window,LauncherMotion),FALSE)==cage,
            "Display did not offer the roll cage toggle after smoothing");
        view.command(LauncherRollCage,model);
        require(!model.preferences().translucentRollCage,"Launcher did not select a solid cage");
        view.navigate(8,model);view.navigate(0,model);
        require(model.preferences().translucentRollCage,"Controller did not restore cage translucency");
        model.resetPreferences();
        for(auto row:{1,2,3,4,6,6,8})model.change(row);
        view.sync(model);
    }
    view.focusInitial(model);

    const auto dc=CreateCompatibleDC(nullptr);BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=width;info.bmiHeader.biHeight=-height;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
    void* pixels{};const auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,nullptr,0);const auto previous=SelectObject(dc,bitmap);
    NativeDisplaySettings settings(model.preferences());
    const std::initializer_list<unsigned> displayNeighbours{LauncherDisplay,LauncherView,LauncherScaling,LauncherScaleDetail,GameplayTab};
    const std::initializer_list<unsigned> gameplayNeighbours{LauncherTiming,LauncherNavigation,DisplayTab,ControlsTab};
    const auto shot=[&](const std::filesystem::path& path){
    if(settings.blocksGame()){
        WindowsGameDisplay display;
        display.paint(dc,width,height,std::vector<std::uint32_t>(320*200,0x284160),model.preferences());
        display.overlay(dc,width,height,settings,L"");
    }
    view.paint(dc,width,height,model);
    for(unsigned id=LauncherAdf;id<LauncherAdf+launcherControlCount;++id){const auto child=GetDlgItem(window,int(id));if(!IsWindowVisible(child))continue;RECT rect{};GetWindowRect(child,&rect);MapWindowPoints(nullptr,window,reinterpret_cast<POINT*>(&rect),2);
        const auto saved=SaveDC(dc);SetViewportOrgEx(dc,rect.left,rect.top,nullptr);SendMessageW(child,WM_PRINT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT);RestoreDC(dc,saved);}
    GdiFlush();UINT count{},size{};Gdiplus::GetImageEncodersSize(&count,&size);std::vector<std::uint8_t> encoders(size);auto codec=reinterpret_cast<Gdiplus::ImageCodecInfo*>(encoders.data());Gdiplus::GetImageEncoders(count,size,codec);
    for(UINT n=0;n<count;++n)if(std::wstring(codec[n].MimeType)==L"image/png"){Gdiplus::Bitmap image(bitmap,nullptr);require(image.Save((root/path).c_str(),&codec[n].Clsid,nullptr)==Gdiplus::Ok,"Cannot save launcher preview");}
    };
    shot(name);
    if(model.ready()){
        auto capture=[&](const std::wstring& label){shot(label+(width<800?L"-compact.png":L".png"));};
        // Compare only the picture, excluding captions and control labels.
        const auto preview=[&]{
            std::vector<unsigned> result;
            const auto bits=static_cast<const unsigned*>(pixels);
            for(int y=height*43/100;y<height*62/100;++y)for(int x=width*68/100;x<width*95/100;++x)
                result.push_back(bits[y*width+x]&0xffffff);
            return result;
        };
        const auto translucent=preview();
        checkIsolatedChange(window,view,model,LauncherRollCage,displayNeighbours);
        checkIsolatedChange(window,view,model,LauncherMotion,displayNeighbours);
        checkIsolatedChange(window,view,model,LauncherScaling,{LauncherDisplay,LauncherView,GameplayTab});
        view.focusInitial(model);
        view.command(LauncherRollCage,model);capture(L"solid");
        require(preview()!=translucent,"Race preview did not update the cage");
        view.command(LauncherRollCage,model);
        SendMessageW(GetDlgItem(window,LauncherView),CB_SETCURSEL,4,0);
        view.command(LauncherView,model);capture(L"ultrawide");
        require(preview()!=translucent,"Aspect change did not reframe the race preview");
        SendMessageW(GetDlgItem(window,LauncherView),CB_SETCURSEL,2,0);
        view.command(LauncherView,model);
        view.command(ControlsTab,model);capture(L"controls");
        require(!IsWindowVisible(GetDlgItem(window,LauncherDisplay))&&IsWindowVisible(GetDlgItem(window,BindingLast)),"Tabs did not isolate their controls");
        view.command(BindingFirst,model);capture(L"binding");
        const auto press=[&](unsigned key){view.key(key,true,false,model);view.key(key,false,false,model);};
        press('P');require(model.activeBindings().keyboard[0]=='W',"Pause key was accepted");
        press('S');capture(L"conflict");
        require(model.activeBindings().keyboard[0]=='W',"Conflict silently replaced a binding");
        view.command(ConfirmBinding,model);
        require(model.activeBindings().keyboard[0]=='S'&&model.activeBindings().keyboard[2]=='W',"Keyboard swap failed");
        view.command(BindingFirst+17,model);press('S');view.command(ConfirmBinding,model);
        require(!model.activeBindings().keyboard[0]&&model.activeBindings().keyboard[9]=='S',"Move did not clear the source");
        view.command(BindingFirst+1,model);press(VK_DELETE);
        require(model.activeBindings().keyboard[1]==VK_UP,"Clear removed the last keyboard binding");
        view.releaseNavigation();
        require(!view.capturing(),"Loss of focus retained capture");
        view.command(BindingFirst+17,model);press(VK_DELETE);
        require(!model.activeBindings().keyboard[9],"Delete did not clear the second slot");
        view.command(BindingFirst+17,model);press(VK_UP);
        require(!IsWindowVisible(GetDlgItem(window,ConfirmBinding))&&model.activeBindings().keyboard[1]==VK_UP,"Move would leave an action unbound");
        view.cancelCapture();
        view.command(BindingFirst,model);press('S');
        SetFocus(GetDlgItem(window,LauncherControls));view.navigate(0,model);view.navigate(8,model);
        require(model.activeBindings().keyboard[0]=='W',"Original inherited Modern bindings");
        view.navigate(0,model);view.navigate(4,model);view.navigate(0,model);
        require(model.activeBindings().keyboard[0]=='S',"Changing presets lost pending edits");
        view.command(BindingFirst+2,model);capture(L"picker");
        view.poll({},model);
        DrivePad pad{true};pad.buttons=0x2000;
        view.poll(pad,model);view.poll(pad,model);
        require(model.activeBindings().gamepad[0]==PadB,"Controller B cancelled instead of binding");
        view.poll({},model);
        view.command(ResetKeys,model);
        require(model.activeBindings().keyboard[0]=='W'&&model.activeBindings().gamepad[0]==PadB,"Keyboard reset affected controller");
        view.command(ResetPad,model);
        view.command(TestInputs,model);
        checkBindingLights(window,view,model);
        pad.buttons=0x2200;
        require(view.poll(pad,model)==LauncherAction::None&&view.capturing()&&IsWindowVisible(GetDlgItem(window,BindingFirst)),"Input test handled B or RB as navigation");
        press(VK_ESCAPE);view.poll({},model);
        require(!view.capturing(),"Input test did not release navigation");
        view.command(GameplayTab,model);capture(L"gameplay");
        checkIsolatedChange(window,view,model,LauncherGhost,gameplayNeighbours);
        SetFocus(GetDlgItem(window,GameplayTab));
        const auto ghost=preview();
        view.command(LauncherGhost,model);capture(L"solo");
        require(ghost!=preview(),"Practice preview did not render the ghost");
        require(!model.preferences().practiceGhost,"Practice ghost toggle did not change");
        view.command(LauncherGhost,model);
        settings.openSettings();view.openSettings(settings,model);
        capture(L"f10-display");
        checkIsolatedChange(window,view,model,LauncherRollCage,displayNeighbours);
        checkIsolatedChange(window,view,model,LauncherScaling,{LauncherDisplay,LauncherView,GameplayTab});
        view.poll({},model);pad.buttons=0x0200;view.poll(pad,model);view.poll(pad,model);
        require(IsWindowVisible(GetDlgItem(window,BindingFirst))&&!IsWindowVisible(GetDlgItem(window,LauncherAdf)),"Shoulder button failed to select Controls");
        capture(L"f10-controls");
        view.command(BindingFirst,model);press('Z');
        require(settings.preferences().activeBindings().keyboard[0]=='Z'&&model.activeBindings().keyboard[0]=='W',"In-game edit leaked into launcher");
        view.command(GameplayTab,model);capture(L"f10-gameplay");
        checkIsolatedChange(window,view,model,LauncherGhost,gameplayNeighbours);
        view.command(LauncherGhost,model);
        require(view.command(LauncherQuit,model)==LauncherAction::Cancel,"F10 Cancel requested exit");
        settings.back();require(settings.preferences()==model.preferences(),"Cancel lost original bindings");
        settings.openSettings();view.openSettings(settings,model);
        view.command(ControlsTab,model);view.command(BindingFirst+2,model);view.command(PadFirst+PadY-1,model);
        require(view.command(LauncherPlay,model)==LauncherAction::Apply&&settings.blocksGame(),"Apply did not request save");
        settings.applied();require(settings.preferences().activeBindings().gamepad[0]==PadY,"In-game binding did not survive Apply");
    }
    SelectObject(dc,previous);DeleteObject(bitmap);DeleteDC(dc);DestroyWindow(window);activeView=nullptr;activeModel=nullptr;
    require(drawingStatePreserved,"Owner drawing changed the native control's drawing context");
}
}
int main(int argc,char** argv)try{
    if(argc<3||argc>4)throw std::invalid_argument("native_launcher_tests pack output [adf]");
    const std::filesystem::path root=argv[2];std::filesystem::create_directories(root);const std::filesystem::path adf=argc==4?argv[3]:"";
    assets(argv[1],root,adf);sharedInstallation(argv[1],root);managedSettings(root);preferences(root);mappedPreferences(root);recording(argv[1],root);
    ULONG_PTR token{};Gdiplus::GdiplusStartupInput input;require(Gdiplus::GdiplusStartup(&token,&input,nullptr)==Gdiplus::Ok,"Cannot initialize preview capture");
    {NativeLauncher ready(paths(root));snapshot(root,ready,960,720,L"launcher-ready.png");snapshot(root,ready,740,640,L"launcher-compact.png");
    NativeLauncher missing(paths(root/L"first-run"));snapshot(root,missing,960,720,L"launcher-first-run.png");}
    Gdiplus::GdiplusShutdown(token);
    std::cout<<"{\"status\":\"passed\",\"supported_import\":"<<(adf.empty()?"false":"true")<<",\"atomic_import_failure\":true,\"shared_preferences\":true,\"launch_overrides_transient\":true,\"recording_isolation_ticks\":96,\"recording_final_memory_identical\":true,\"controller_navigation\":true,\"rendered_states\":25}\n";
    return 0;
}catch(const std::exception& failure){std::cerr<<failure.what()<<'\n';return 1;}
