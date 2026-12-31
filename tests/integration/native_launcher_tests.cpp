#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include "launcher/native_launcher.h"
#include "platform/windows/launcher.h"
#include "assets/local_asset_pack.h"
#include "persistence/player_preferences.h"
#include "race/race_scene.h"
#include <fstream>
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
LRESULT CALLBACK procedure(HWND window,UINT kind,WPARAM key,LPARAM data){
    if(kind==WM_DRAWITEM&&activeView){
        const auto& item=*reinterpret_cast<DRAWITEMSTRUCT*>(data);
        const auto mode=GetBkMode(item.hDC);const auto colour=GetTextColor(item.hDC);const auto background=GetBkColor(item.hDC);
        activeView->drawButton(item);
        drawingStatePreserved&=GetBkMode(item.hDC)==mode&&GetTextColor(item.hDC)==colour&&GetBkColor(item.hDC)==background;
        return TRUE;
    }
    return DefWindowProcW(window,kind,key,data);
}
void snapshot(const std::filesystem::path& root,NativeLauncher& model,int width,int height,const wchar_t* name){
    WNDCLASSW type{};type.lpfnWndProc=procedure;type.hInstance=GetModuleHandleW(nullptr);type.lpszClassName=L"SCRLauncherTest";RegisterClassW(&type);
    const auto window=CreateWindowExW(WS_EX_TOOLWINDOW,type.lpszClassName,L"Launcher test",WS_POPUP,-30000,-30000,width,height,nullptr,nullptr,type.hInstance,nullptr);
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
        SendMessageW(raceView,CB_SETCURSEL,3,0);view.command(LauncherView,model);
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
        view.navigate(2,model);view.navigate(0,model);
        require(GetFocus()==cage&&GetNextDlgTabItem(window,raceView,FALSE)==cage&&SendMessageW(cage,CB_GETCURSEL,0,0)==1,
            "Launcher did not offer the enabled roll cage toggle after aspect ratio");
        SendMessageW(cage,CB_SETCURSEL,0,0);view.command(LauncherRollCage,model);
        require(!model.preferences().translucentRollCage,"Launcher did not select a solid cage");
        view.navigate(8,model);view.navigate(0,model);
        require(model.preferences().translucentRollCage&&SendMessageW(cage,CB_GETCURSEL,0,0)==1,"Controller did not restore cage translucency");
        model.resetPreferences();if(width<800){model.change(1);model.change(5);}view.sync(model);
    }
    view.focusInitial(model);
    if(width<800)view.command(LauncherDetails,model);
    const auto dc=CreateCompatibleDC(nullptr);BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=width;info.bmiHeader.biHeight=-height;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
    void* pixels{};const auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,nullptr,0);const auto previous=SelectObject(dc,bitmap);
    view.paint(dc,width,height,model);
    for(unsigned id=LauncherAdf;id<LauncherAdf+launcherControlCount;++id){const auto child=GetDlgItem(window,int(id));RECT rect{};GetWindowRect(child,&rect);MapWindowPoints(nullptr,window,reinterpret_cast<POINT*>(&rect),2);
        const auto saved=SaveDC(dc);SetViewportOrgEx(dc,rect.left,rect.top,nullptr);SendMessageW(child,WM_PRINT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT);RestoreDC(dc,saved);}
    GdiFlush();UINT count{},size{};Gdiplus::GetImageEncodersSize(&count,&size);std::vector<std::uint8_t> encoders(size);auto codec=reinterpret_cast<Gdiplus::ImageCodecInfo*>(encoders.data());Gdiplus::GetImageEncoders(count,size,codec);
    for(UINT n=0;n<count;++n)if(std::wstring(codec[n].MimeType)==L"image/png"){Gdiplus::Bitmap image(bitmap,nullptr);require(image.Save((root/name).c_str(),&codec[n].Clsid,nullptr)==Gdiplus::Ok,"Cannot save launcher preview");}
    SelectObject(dc,previous);DeleteObject(bitmap);DeleteDC(dc);DestroyWindow(window);activeView=nullptr;activeModel=nullptr;
    require(drawingStatePreserved,"Owner drawing changed the native control's drawing context");
}
}
int main(int argc,char** argv)try{
    if(argc<3||argc>4)throw std::invalid_argument("native_launcher_tests pack output [adf]");
    const std::filesystem::path root=argv[2];std::filesystem::create_directories(root);const std::filesystem::path adf=argc==4?argv[3]:"";
    assets(argv[1],root,adf);sharedInstallation(argv[1],root);managedSettings(root);preferences(root);recording(argv[1],root);
    ULONG_PTR token{};Gdiplus::GdiplusStartupInput input;require(Gdiplus::GdiplusStartup(&token,&input,nullptr)==Gdiplus::Ok,"Cannot initialize preview capture");
    {NativeLauncher ready(paths(root));snapshot(root,ready,960,720,L"launcher-ready.png");snapshot(root,ready,740,640,L"launcher-compact.png");
    NativeLauncher missing(paths(root/L"first-run"));snapshot(root,missing,960,720,L"launcher-first-run.png");}
    Gdiplus::GdiplusShutdown(token);
    std::cout<<"{\"status\":\"passed\",\"supported_import\":"<<(adf.empty()?"false":"true")<<",\"atomic_import_failure\":true,\"shared_preferences\":true,\"launch_overrides_transient\":true,\"recording_isolation_ticks\":96,\"recording_final_memory_identical\":true,\"controller_navigation\":true,\"rendered_states\":3}\n";
    return 0;
}catch(const std::exception& failure){std::cerr<<failure.what()<<'\n';return 1;}
