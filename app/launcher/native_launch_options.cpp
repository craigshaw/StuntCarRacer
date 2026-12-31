#include "launcher/native_launcher.h"
#include "assets/local_asset_pack.h"
#include <stdexcept>

namespace scr::runtime {
namespace {
namespace fs=std::filesystem;
std::optional<PlayerDataLayout> importedLayout(const fs::path& directory){
    // Only probe the pack. The host locks the chosen root before reading
    // preferences or opening a session, and the launcher rechecks the pack.
    std::error_code error;
    if(!fs::is_directory(directory,error))return {};
    try{
        auto layout=playerDataLayout(directory);
        (void)loadLocalAssetPack(layout.pack);
        return layout;
    }catch(const std::runtime_error&){return {};}
    catch(const std::invalid_argument&){return {};}
}
}
NativeLaunchOptions parseNativeLaunchOptions(const fs::path& executable,const std::vector<std::wstring>& args,
    const fs::path& launcherData){
    NativeLaunchOptions options;
    std::optional<std::filesystem::path> root,recordings;
    for(std::size_t n=0;n<args.size();++n){
        const auto& key=args[n];
        if(key==L"--prepare"||key==L"--play"){
            if(options.mode!=NativeLaunchMode::Launcher)throw std::invalid_argument("Choose one launch mode.");
            options.mode=key==L"--prepare"?NativeLaunchMode::Prepare:NativeLaunchMode::Play;
            continue;
        }
        // The launcher drops this entire argument when reusing an imported pack.
        if(key.rfind(L"--adf=",0)==0){
            if(options.adf||key.size()==6)throw std::invalid_argument("Choose one ADF file.");
            options.adf=std::filesystem::absolute(key.substr(6)).lexically_normal();
            continue;
        }
        if(key==L"--interpolate"){options.interpolate=true;continue;}
        if(key==L"--fullscreen"){options.fullscreen=true;continue;}
        if(key==L"--windowed"){options.fullscreen=false;continue;}
        if(key!=L"--data-dir"&&key!=L"--recordings-dir")
            throw std::invalid_argument("Unknown game argument. Use --data-dir for the complete player-data folder.");
        if(++n==args.size()||args[n].empty())throw std::invalid_argument("Missing native game argument value");
        const auto value=std::filesystem::absolute(args[n]).lexically_normal();
        if(key==L"--data-dir"){
            if(root)throw std::invalid_argument("Specify only one data folder.");
            root=value;
        }
        else recordings=value;
    }
    if(options.adf&&options.mode!=NativeLaunchMode::Prepare)throw std::invalid_argument("--adf requires --prepare.");
    const auto shared=executable.parent_path()/"recompdata";
    bool managed=options.mode!=NativeLaunchMode::Launcher;
    if(root){
        options.dataLayout=playerDataLayout(*root);
        // An explicit path can also point straight at the shared installation.
        std::error_code error;
        managed=managed||fs::equivalent(options.dataLayout.root,shared,error);
    }else if(!launcherData.empty()){
        options.dataLayout=playerDataLayout(launcherData);
        managed=true;
    }else if(managed){
        throw std::invalid_argument("--prepare and --play require --data-dir or RECOMPLAUNCHER_DATA.");
    }else if(auto imported=importedLayout(shared)){
        options.dataLayout=*imported;
        managed=true;
    }else{
        options.dataLayout=portablePlayerDataLayout(executable);
    }
    const auto& layout=options.dataLayout;
    options.paths={layout.pack,layout.settings,{},layout.root,managed};
    if(recordings)options.paths.recordings=*recordings;
    return options;
}
} // namespace scr::runtime
