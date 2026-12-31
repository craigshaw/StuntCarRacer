#include "persistence/player_data_layout.h"
#ifdef _WIN32
#include "launcher/native_launcher.h"
#endif
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace {
using namespace scr::runtime;
namespace fs=std::filesystem;
unsigned checks{};
void require(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
template<class F>void rejected(F f){bool caught=false;try{f();}catch(const std::invalid_argument&){caught=true;}require(caught,"Invalid layout/arguments accepted");}
struct WorkingDirectory {fs::path original=fs::current_path();~WorkingDirectory(){fs::current_path(original);}};
}
int main(int argc,char** argv)try{
    require(argc==2,"Usage: player_data_layout_tests isolated-output");
    const auto output=fs::absolute(argv[1]);
    const auto executable=output/"Install A"/"Game.exe";
    const auto layout=portablePlayerDataLayout(executable);
    require(!fs::exists(executable.parent_path())&&!fs::exists(layout.root),"Path resolution created data directories");
    require(layout.root==output/"Install A"/"data","Portable root did not follow executable directory");
    require(layout.pack==layout.root/"assets/stunt-car-racer.scr-assets"&&layout.settings==layout.root/"settings.ini","Portable assets/settings differ");
    require(layout.careers==layout.root/"careers"&&layout.multiplayer==layout.root/"multiplayer","Saved-game roots differ");
    require(layout.originalHall.root==layout.root/"hall-of-fame/original"&&layout.enhancedHall.root==layout.root/"hall-of-fame/enhanced","Category roots are not explicit");
    require(layout.originalHall.access==HallDirectoryAccess::Inherited&&layout.enhancedHall.access==HallDirectoryAccess::Inherited,"Portable Hall requests shared ACLs");
    require(portablePlayerDataLayout(executable.parent_path()/"Renamed.exe").root==layout.root,"EXE rename changed data root");
    require(portablePlayerDataLayout(output/"Install B"/"Game.exe").root!=layout.root,"Independent game folders share a root");
    rejected([]{playerDataLayout({});});rejected([&]{playerDataLayout(output.root_path());});
    rejected([]{portablePlayerDataLayout("relative.exe");});
    fs::create_directories(output/"cwd");WorkingDirectory cwd;fs::current_path(output/"cwd");
    require(portablePlayerDataLayout(executable).root==layout.root,"Working directory changed portable storage");
    require(playerDataLayout("relative-data").root==output/"cwd/relative-data","Explicit relative root used the wrong working directory");
    require(playerDataLayout(layout.root/".."/"data").root==layout.root,"Lexical root alias changed the layout");
#ifdef _WIN32
    const auto normal=parseNativeLaunchOptions(executable,{});
    require(normal.dataLayout.root==layout.root&&normal.paths.dataRoot==layout.root,"Normal launches are not portable");
    require(normal.mode==NativeLaunchMode::Launcher&&!normal.paths.managedSettings,"Standalone launch became managed");
    const auto environment=output/L"managed-\u8eca";
    const auto direct=parseNativeLaunchOptions(executable,{},environment);
    require(direct.mode==NativeLaunchMode::Launcher&&direct.paths.managedSettings&&direct.dataLayout.root==environment,
        "Environment override required an import or skipped the launcher");
    for(const auto* mode:{L"--prepare",L"--play"}){
        const auto viaEnvironment=parseNativeLaunchOptions(executable,{mode},environment);
        require(viaEnvironment.paths.dataRoot==environment&&viaEnvironment.paths.managedSettings,
            "Managed mode ignored the supplied environment");
    }
    const auto explicitRoot=parseNativeLaunchOptions(executable,{L"--data-dir",L"other"},environment);
    require(explicitRoot.paths.dataRoot==output/"cwd/other"&&!explicitRoot.paths.managedSettings,
        "Environment took precedence over explicit standalone storage");
    require(!fs::exists(environment)&&!fs::exists(explicitRoot.paths.dataRoot),"Override resolution created folders");
    const auto setup=parseNativeLaunchOptions(executable,{L"--prepare",L"--adf=Disk = 1.adf",L"--data-dir",L"managed"});
    require(setup.mode==NativeLaunchMode::Prepare&&setup.adf==output/"cwd"/"Disk = 1.adf"&&setup.paths.managedSettings,"Easy Setup arguments lost the disk or mode");
    const auto reuse=parseNativeLaunchOptions(executable,{L"--prepare",L"--data-dir",L"managed"});
    const auto play=parseNativeLaunchOptions(executable,{L"--play",L"--data-dir",L"managed"});
    require(play.mode==NativeLaunchMode::Play&&play.paths.managedSettings&&!reuse.adf&&play.paths.pack==setup.paths.pack&&
        reuse.paths.settings==play.paths.settings&&play.dataLayout.root!=normal.dataLayout.root,"Managed launch roots differ");
    rejected([&]{parseNativeLaunchOptions(executable,{L"--prepare"});});
    rejected([&]{parseNativeLaunchOptions(executable,{L"--play"});});
    rejected([&]{parseNativeLaunchOptions(executable,{L"--play",L"--prepare",L"--data-dir",L"managed"});});
    rejected([&]{parseNativeLaunchOptions(executable,{L"--prepare",L"--adf=",L"--data-dir",L"managed"});});
    rejected([&]{parseNativeLaunchOptions(executable,{L"--play",L"--adf=one",L"--data-dir",L"managed"});});
    rejected([&]{parseNativeLaunchOptions(executable,{L"--prepare",L"--adf=one",L"--adf=two",L"--data-dir",L"managed"});});
    const auto isolated=parseNativeLaunchOptions(executable,{L"--data-dir",L"relative-data",L"--fullscreen",L"--windowed",L"--interpolate"});
    require(isolated.dataLayout.root==isolated.paths.dataRoot&&isolated.paths.dataRoot==output/"cwd/relative-data","CLI root was not resolved once");
    const auto& paths=isolated.paths;
    require(paths.pack==isolated.dataLayout.pack&&paths.settings==isolated.dataLayout.settings,"Whole-root override leaked legacy paths");
    require(paths.recordings.empty()&&isolated.fullscreen==false&&isolated.interpolate==true,"CLI enabled recording or lost transient presentation overrides");
    const auto recorded=parseNativeLaunchOptions(executable,{L"--recordings-dir",L"recordings"});
    require(recorded.paths.recordings==output/"cwd/recordings","Recording option differs");
    for(const auto* retired:{L"--asset-pack",L"--settings-file",L"--save-file",L"--import-from",L"--import-hall-from"})rejected([&]{parseNativeLaunchOptions(executable,{retired,L"external"});});
    require(!fs::exists(paths.dataRoot),"Parsing arguments created the data root");
    rejected([&]{parseNativeLaunchOptions(executable,{L"--unknown"});});
    rejected([&]{parseNativeLaunchOptions(executable,{L"--data-dir"});});
    rejected([&]{parseNativeLaunchOptions(executable,{L"--data-dir",L""});});
#endif
    std::cout<<"{\"status\":\"passed\",\"checks\":"<<checks<<",\"resolution_without_writes\":true}\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
