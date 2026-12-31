#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <aclapi.h>
#include <shobjidl.h>
#include <shellapi.h>
#include "platform/windows/launcher.h"
#include <map>
#include "platform/windows/player_data_ownership.h"
#include "persistence/player_data_layout.h"
#include "persistence/shared_hall_store.h"
#include "persistence/enhanced_hall_store.h"
#include <algorithm>
#include <array>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
using namespace scr::runtime;
namespace fs=std::filesystem;
unsigned checks{};
void require(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
template<class F>void rejected(F f,const char* message){bool caught=false;try{f();}catch(const std::exception&){caught=true;}require(caught,message);}
std::wstring executable(){std::wstring path(32768,L'\0');const auto n=GetModuleFileNameW(nullptr,path.data(),DWORD(path.size()));require(n&&n<path.size(),"Cannot locate test helper");path.resize(n);return path;}
// These fixture arguments never end in a slash or contain embedded quotes.
std::wstring quote(const std::wstring& value){return L"\""+value+L"\"";}
struct Process {
    PROCESS_INFORMATION info{};
    explicit Process(const std::wstring& args,const std::wstring& program=executable()){
        if(fs::path(program).extension()==L".lnk"){
            SHELLEXECUTEINFOW launch{};launch.cbSize=sizeof(launch);launch.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_FLAG_NO_UI;
            launch.lpFile=program.c_str();launch.lpParameters=args.c_str();launch.nShow=SW_HIDE;
            require(ShellExecuteExW(&launch)&&launch.hProcess,"Cannot launch portable shortcut");info.hProcess=launch.hProcess;return;
        }
        auto command=quote(program)+L" "+args;STARTUPINFOW startup{};startup.cb=sizeof(startup);startup.dwFlags=STARTF_USESHOWWINDOW;startup.wShowWindow=SW_HIDE;
        require(CreateProcessW(nullptr,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&info)!=0,"Cannot launch lock fixture");
    }
    ~Process(){if(WaitForSingleObject(info.hProcess,0)==WAIT_TIMEOUT){TerminateProcess(info.hProcess,99);WaitForSingleObject(info.hProcess,5000);}CloseHandle(info.hThread);CloseHandle(info.hProcess);}
    DWORD finish(){require(WaitForSingleObject(info.hProcess,10000)==WAIT_OBJECT_0,"Lock helper timed out");DWORD code{};require(GetExitCodeProcess(info.hProcess,&code)!=0,"Cannot read helper result");return code;}
};
void shortcut(const fs::path& target,const fs::path& file,const fs::path& working){
    IShellLinkW* link{};require(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link))),"Cannot create shortcut fixture");
    require(SUCCEEDED(link->SetPath(target.c_str()))&&SUCCEEDED(link->SetWorkingDirectory(working.c_str())),"Cannot configure shortcut fixture");
    IPersistFile* persist{};require(SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&persist))),"Cannot persist shortcut fixture");
    const auto saved=persist->Save(file.c_str(),TRUE);persist->Release();link->Release();require(SUCCEEDED(saved),"Cannot save shortcut fixture");
}
std::map<fs::path,std::string> contents(const fs::path& root){
    std::map<fs::path,std::string> result;
    for(const auto& file:fs::recursive_directory_iterator(root))if(file.is_regular_file()&&file.path().extension()!=L".lock"){
        std::ifstream input(file.path(),std::ios::binary);result[file.path().lexically_relative(root)]={std::istreambuf_iterator<char>(input),{}};require(bool(input)||input.eof(),"Cannot read portability fixture");}
    return result;
}
std::vector<BYTE> dacl(const fs::path& path){
    PACL acl{};PSECURITY_DESCRIPTOR sd{};
    require(GetNamedSecurityInfoW(path.c_str(),SE_FILE_OBJECT,DACL_SECURITY_INFORMATION,nullptr,nullptr,&acl,nullptr,&sd)==ERROR_SUCCESS,"Cannot inspect fixture ACL");
    std::vector<BYTE> result;if(acl){const auto first=reinterpret_cast<BYTE*>(acl);result.assign(first,first+acl->AclSize);}LocalFree(sd);return result;
}
struct DeniedDirectory {
    fs::path root;PSECURITY_DESCRIPTOR descriptor{};PACL original{},blocked{};bool active{};SECURITY_INFORMATION restoreFlags{DACL_SECURITY_INFORMATION};
    explicit DeniedDirectory(fs::path path):root(std::move(path)){
        require(GetNamedSecurityInfoW(root.c_str(),SE_FILE_OBJECT,DACL_SECURITY_INFORMATION,nullptr,nullptr,&original,nullptr,&descriptor)==ERROR_SUCCESS,"Cannot retain fixture permissions");
        SECURITY_DESCRIPTOR_CONTROL control{};DWORD revision{};
        require(GetSecurityDescriptorControl(descriptor,&control,&revision)!=0,"Cannot inspect fixture inheritance");
        restoreFlags|=(control&SE_DACL_PROTECTED)?PROTECTED_DACL_SECURITY_INFORMATION:UNPROTECTED_DACL_SECURITY_INFORMATION;
        std::array<BYTE,SECURITY_MAX_SID_SIZE> world{};DWORD size=DWORD(world.size());
        require(CreateWellKnownSid(WinWorldSid,nullptr,world.data(),&size)!=0,"Cannot create fixture SID");
        EXPLICIT_ACCESSW entry{};entry.grfAccessPermissions=FILE_GENERIC_WRITE;entry.grfAccessMode=DENY_ACCESS;entry.Trustee.TrusteeForm=TRUSTEE_IS_SID;entry.Trustee.ptstrName=reinterpret_cast<LPWSTR>(world.data());
        require(SetEntriesInAclW(1,&entry,original,&blocked)==ERROR_SUCCESS,"Cannot construct denied fixture");
        require(SetNamedSecurityInfoW(const_cast<LPWSTR>(root.c_str()),SE_FILE_OBJECT,DACL_SECURITY_INFORMATION|PROTECTED_DACL_SECURITY_INFORMATION,nullptr,nullptr,blocked,nullptr)==ERROR_SUCCESS,"Cannot deny fixture writes");active=true;
    }
    ~DeniedDirectory(){if(active)SetNamedSecurityInfoW(const_cast<LPWSTR>(root.c_str()),SE_FILE_OBJECT,restoreFlags,nullptr,nullptr,original,nullptr);if(blocked)LocalFree(blocked);if(descriptor)LocalFree(descriptor);}
    void restore(){if(active){require(SetNamedSecurityInfoW(const_cast<LPWSTR>(root.c_str()),SE_FILE_OBJECT,restoreFlags,nullptr,nullptr,original,nullptr)==ERROR_SUCCESS,"Cannot restore fixture permissions");active=false;}}
};
int helper(int argc,wchar_t** argv){
    PlayerDataOwnership owner(argv[2]);
    if(std::wstring(argv[1])==L"--probe")return owner.acquired()?0:23;
    require(argc==4&&owner.acquired(),"Crash fixture did not acquire the root");
    const auto ready=OpenEventW(EVENT_MODIFY_STATE,FALSE,argv[3]);require(ready!=nullptr,"Cannot signal fixture readiness");
    require(SetEvent(ready)!=0,"Cannot signal root ownership");CloseHandle(ready);Sleep(INFINITE);return 1;
}
}
int wmain(int argc,wchar_t** argv)try{
    if(argc>=3&&std::wstring(argv[1]).find(L"--")==0)return helper(argc,argv);
    require(argc==3||argc==4,"Usage: player_data_ownership_tests isolated-output player-executable [populated-data-fixture]");
    const auto com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);require(SUCCEEDED(com),"Cannot initialize shortcut fixture");
    struct ComLifetime {~ComLifetime(){CoUninitialize();}} comLifetime;
    const fs::path fixture=argc==4?fs::absolute(argv[3]):fs::path{};
    const auto source=fixture.empty()?std::map<fs::path,std::string>{}:contents(fixture);
    const auto output=fs::absolute(argv[1]);const auto root=output/L"data space-\u00e9-\u8eca";
    std::wstring identity;
    {
        PlayerDataOwnership owner(root);require(owner.acquired(),"First owner rejected");identity=owner.windowClassName();
        PlayerDataOwnership other(root);require(!other.acquired()&&other.windowClassName()==identity,"Same root accepted competing writer");
        PlayerDataOwnership alias(root/L".."/root.filename());require(!alias.acquired()&&alias.windowClassName()==identity,"Lexical alias escaped ownership");
        auto uppercase=root.wstring();std::transform(uppercase.begin(),uppercase.end(),uppercase.begin(),[](wchar_t c){return wchar_t(towupper(c));});
        PlayerDataOwnership upper(uppercase);require(!upper.acquired()&&upper.windowClassName()==identity,"Case alias escaped ownership");
        PlayerDataOwnership independent(output/L"other-data");require(independent.acquired()&&independent.windowClassName()!=identity,"Independent roots contend");
        require(!DeleteFileW((root/L"player.lock").c_str()),"Active lock filename could be replaced");
        Process probe(L"--probe "+quote(root.wstring()));require(probe.finish()==23,"Second process escaped ownership");
    }
    require(fs::exists(root/L"player.lock"),"Lock release deleted the shared lock object");
    {PlayerDataOwnership again(root);require(again.acquired(),"Stale lock filename blocked a new owner");}
    {Process clean(L"--probe "+quote(root.wstring()));require(clean.finish()==0,"Clean child failed to own the root");}
    const auto eventName=L"Local\\StuntCarRacerLockTest-"+std::to_wstring(GetCurrentProcessId());
    const auto ready=CreateEventW(nullptr,TRUE,FALSE,eventName.c_str());require(ready!=nullptr,"Cannot create crash-fixture event");
    {
        Process crashing(L"--hold "+quote(root.wstring())+L" "+quote(eventName));
        require(WaitForSingleObject(ready,10000)==WAIT_OBJECT_0,"Crash fixture did not become ready");
        {PlayerDataOwnership busy(root);require(!busy.acquired(),"Parent escaped helper's lock");}
        require(TerminateProcess(crashing.info.hProcess,77)!=0&&crashing.finish()==77,"Cannot interrupt owned fixture process");
    }
    CloseHandle(ready);
    {PlayerDataOwnership afterCrash(root);require(afterCrash.acquired(),"Process termination left an active lock");}
    const auto denied=output/L"denied";fs::create_directories(denied);const auto before=dacl(denied);
    std::ofstream(denied/L"player.lock")<<"existing lock";
    {DeniedDirectory fixture(denied);rejected([&]{PlayerDataOwnership invalid(denied);},"Unwritable directory accepted an owner");fixture.restore();}
    require(before==dacl(denied)&&fs::file_size(denied/L"player.lock")==13,"Ownership changed permissions or wrote into an unwritable root");
    std::ofstream(output/L"file-instead-of-root")<<"preserve";
    rejected([&]{PlayerDataOwnership invalid(output/L"file-instead-of-root");},"Regular file accepted as data root");
    rejected([&]{PlayerDataOwnership invalid(output.root_path());},"Drive root accepted as data folder");
    const auto layout=playerDataLayout(output/L"inherited");PlayerDataOwnership owner(layout.root);
    fs::create_directories(layout.root/L"control/nested");const auto inherited=dacl(layout.root/L"control/nested"),parent=dacl(layout.root);
    SharedHallArchive original(layout.originalHall,{1,1});EnhancedHallArchive enhanced(layout.enhancedHall,{1,1,1});
    require(original.root()==layout.originalHall.root&&enhanced.root()==layout.enhancedHall.root,"Explicit category roots were redirected");
    require(original.read().state==HallArchiveState::Missing&&enhanced.read().state==HallArchiveState::Missing,"Fresh category state differs");
    original.commit({});enhanced.commit({});
    require(dacl(original.root())==inherited&&dacl(enhanced.root())==inherited&&dacl(layout.root)==parent,"Portable Hall broadened inherited permissions");
    require(!fs::exists(enhancedHallRoot(original.root())),"Enhanced created a legacy sibling despite an explicit root");
    const auto startupRoot=output/L"player-startup";
    {
        Process player(L"--data-dir "+quote(startupRoot.wstring()),argv[2]);
        require(WaitForInputIdle(player.info.hProcess,10000)==0,"Player launcher did not become idle");
        HWND window{};
        {PlayerDataOwnership busy(startupRoot);require(!busy.acquired(),"Player did not hold data-root ownership");
            for(unsigned n=0;n<1000&&!window;++n){window=FindWindowW(busy.windowClassName().c_str(),nullptr);if(!window)Sleep(10);}
            require(window!=nullptr,"Player did not use the canonical root window identity");}
        require(SetWindowPos(window,nullptr,-30000,-30000,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE)!=0,"Cannot isolate fixture window from desktop");
        Process setup(L"--prepare --data-dir "+quote(startupRoot.wstring()),argv[2]);
        require(setup.finish()!=0&&WaitForSingleObject(player.info.hProcess,0)==WAIT_TIMEOUT,"Easy Setup reported success for a busy root");
        Process duplicate(L"--data-dir "+quote((startupRoot/L".."/startupRoot.filename()).wstring()),argv[2]);
        require(duplicate.finish()==0&&WaitForSingleObject(player.info.hProcess,0)==WAIT_TIMEOUT,"Duplicate player did not leave the first launcher active");
        require(PostMessageW(window,WM_CLOSE,0,0)!=0&&player.finish()==0,"Player did not close cleanly");
    }
    {PlayerDataOwnership afterClose(startupRoot);require(afterClose.acquired(),"Player close retained ownership");}
    require(!fs::exists(startupRoot/L"settings.ini")&&!fs::exists(startupRoot/L"assets"),"Closing the isolated launcher wrote settings/assets");
    // Exercise defaults in the real player from copied/moved/renamed installations,
    // while inheriting the test's unrelated working directory and no source ADF.
    auto install=output/L"portable-one-\u8eca";fs::create_directories(install);
    if(fixture.empty())fs::create_directories(install/L"data");
    else{
        require(fs::exists(fixture/L"assets/stunt-car-racer.scr-assets")&&fs::exists(fixture/L"settings.ini")&&fs::is_directory(fixture/L"careers")&&fs::is_directory(fixture/L"multiplayer")&&fs::is_directory(fixture/L"hall-of-fame"),"Expected a populated convention fixture");
        fs::copy(fixture,install/L"data",fs::copy_options::recursive);
    }
    fs::copy_file(argv[2],install/L"Game.exe");std::ofstream(install/L"data/keep.txt")<<"preserve";
    const auto expected=contents(install/L"data");
    for(unsigned step=0;step<5;++step){
        if(step==1)fs::rename(install/L"Game.exe",install/L"Renamed.exe");
        if(step==2){fs::rename(install,output/L"portable-moved");install=output/L"portable-moved";}
        if(step==3){fs::copy(install,output/L"portable-copy",fs::copy_options::recursive);install=output/L"portable-copy";}
        auto program=install/(step?L"Renamed.exe":L"Game.exe");const auto data=install/L"data";
        if(step==4){const auto working=output/L"other-working-directory";fs::create_directories(working);const auto link=output/L"Portable game.lnk";shortcut(program,link,working);program=link;}
        Process player(L"",program.wstring());require(WaitForInputIdle(player.info.hProcess,10000)==0,"Portable launcher did not become idle");HWND window{};
        {PlayerDataOwnership busy(data);require(!busy.acquired(),"Copied player default did not own executable-local data");
            for(unsigned n=0;n<1000&&!window;++n){window=FindWindowW(busy.windowClassName().c_str(),nullptr);if(!window)Sleep(10);}}
        require(window!=nullptr,"Portable default used the working directory or executable basename");
        require(GetDlgItem(window,LauncherAdf+launcherControlCount)==nullptr,"Saved-data management control leaked into launcher");
        if(!fixture.empty()){
            HWND play{};for(unsigned n=0;n<1000;++n){play=GetDlgItem(window,LauncherPlay);if(play&&IsWindowEnabled(play))break;Sleep(10);}
            require(play&&IsWindowEnabled(play),"Relocated player needs its original ADF or cannot read copied assets");
            require(PostMessageW(window,WM_COMMAND,LauncherPlay,0)!=0,"Cannot start populated portable player");
            for(unsigned n=0;n<1000&&(GetWindowLongPtrW(play,GWL_STYLE)&WS_VISIBLE);++n)Sleep(10);
            require(!(GetWindowLongPtrW(play,GWL_STYLE)&WS_VISIBLE)&&WaitForSingleObject(player.info.hProcess,0)==WAIT_TIMEOUT,"Populated portable player could not enter the game");
        }
        require(SetWindowPos(window,nullptr,-30000,-30000,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE)!=0,"Cannot isolate portable fixture window");
        require(PostMessageW(window,WM_CLOSE,0,0)!=0&&player.finish()==0,"Copied player did not close");
        require(contents(data)==expected&&!fs::exists(data/L"migration.scr-import"),"Relocated player changed saved games or required an import decision");
    }
    if(!fixture.empty())require(contents(fixture)==source,"Portable checks modified their source fixture");
    std::cout<<"{\"status\":\"passed\",\"checks\":"<<checks<<",\"cross_process\":true,\"crash_release\":true,\"inherited_acl\":true,\"player_startup\":true,\"copied_moved_renamed_player\":true,\"shortcut_other_working_directory\":true,\"populated_player_data\":"<<(!fixture.empty()?"true":"false")<<",\"real_second_account_tested\":false}\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
