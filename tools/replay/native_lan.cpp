// Standalone connection check. No player directories, saves or UI threads.
#include "assets/native_startup.h"
#include "session/lan_session.h"
#include <charconv>
#include <conio.h>
#include <iostream>
#include <thread>

namespace {
using namespace scr::runtime;
const char* name(DriveControlPreset p){return p==DriveControlPreset::Original?"original":"modern";}
void lobby(LanSession session,bool check){
    std::cout<<"connected "<<session.id()<<" P"<<session.seat()+1<<" "
             <<name(session.presets()[0])<<" "<<name(session.presets()[1])<<std::endl;
    if(check){
        if(!session.heartbeat())throw std::runtime_error("Peer left during connection check");
        session.leave();
        std::cout<<"verified"<<std::endl;
        return;
    }
    std::cout<<"Press Enter to disconnect."<<std::endl;
    while(session.heartbeat()){
        if(_kbhit()&&_getch()=='\r'){
            session.leave();
            std::cout<<"Disconnected."<<std::endl;
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    std::cout<<"Peer left."<<std::endl;
}
}
int wmain(int argc,wchar_t** argv)try{
    const bool check=argc>1&&std::wstring(argv[argc-1])==L"--check";
    if(check)--argc;
    if(argc<5||argc>6)throw std::invalid_argument(
        "Usage: native_lan host|join IPv4 PORT ASSET_PACK [original|modern] [--check]");
    const std::wstring role=argv[1],preset=argc==6?argv[5]:L"original";
    if(role!=L"host"&&role!=L"join")throw std::invalid_argument("Expected host or join");
    if(preset!=L"original"&&preset!=L"modern")throw std::invalid_argument("Expected original or modern");
    const auto local=preset==L"original"?DriveControlPreset::Original:DriveControlPreset::Modern;
    const auto address=std::filesystem::path(argv[2]).string();
    const auto portText=std::filesystem::path(argv[3]).string();
    std::uint16_t port{};
    const auto end=portText.data()+portText.size();
    const auto result=std::from_chars(portText.data(),end,port);
    if(result.ec!=std::errc{}||result.ptr!=end||(!port&&role==L"join"))
        throw std::invalid_argument("Invalid TCP port");
    const auto game=startNativeGame(argv[4]);
    if(role==L"host"){
        LanHost host(address,port);
        std::cout<<"listening "<<address<<" "<<host.port()<<std::endl;
        lobby(host.accept(*game.memory,local),check);
    }else lobby(LanSession::join(address,port,*game.memory,local),check);
    return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
