// Standalone LAN development host. No player directories or saves.
#include "assets/native_startup.h"
#include "session/lan_race.h"
#include "lan_setup_window.h"
#include <charconv>
#include <conio.h>
#include <iostream>
#include <thread>

namespace {
using namespace scr::runtime;
const char* name(DriveControlPreset p){return p==DriveControlPreset::Original?"original":"modern";}
void lobby(LanSession session,const NativeStartupData& game,const std::string& driver,bool check){
    const auto& fresh=*game.memory;
    std::cout<<"connected "<<session.id()<<" P"<<session.seat()+1<<" "
             <<name(session.presets()[0])<<" "<<name(session.presets()[1])<<std::endl;
    if(!driver.empty()){
        session.beginSetup(fresh,driver);
        if(!check){
            runLanSetupWindow(session,game);
            return;
        }
        // Unattended check of default Single Race selection and both ready votes.
        for(unsigned step=0;step<3;++step){
            const auto command=step==2?LanCommand::ready:session.seat()?LanCommand::idle:LanCommand::select;
            if(!session.stepSetup(fresh,command))throw std::runtime_error("Setup cancelled");
        }
        reportLanSetup(session);
        // A quick end-to-end check without a window, audio device or replay.
        // Alternate the retiring driver to catch reuse of the previous result.
        for(unsigned round=0;round<2;++round){
            LanRace race(game,session);
            for(unsigned n=0;n<180&&!session.results();++n)
                race.advance(session,{1,n>=3&&session.seat()!=round});
            if(!session.results()||session.results()->score.exit!=scr::RaceTransitionAction::quit||
               session.results()->score.winnerId!=11-round)throw std::runtime_error("Unexpected retirement result");
            std::cout<<"scored "<<session.setup().revision()<<" "<<unsigned(session.results()->score.winnerId)<<std::endl;
            if(!round){
                session.stepResults(LanVote::rematch);
                if(session.setup().started()||session.setup().reviewing()||
                   !session.stepSetup(fresh,session.seat()?LanCommand::idle:LanCommand::select)||
                   !session.stepSetup(fresh,LanCommand::ready))throw std::runtime_error("Missing rematch review");
            }
        }
    }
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
    if(argc==3&&std::wstring(argv[1])==L"find"){
        for(const auto& [address,port]:LanHost::find(std::filesystem::path(argv[2]).string()))
            std::cout<<"found "<<address<<" "<<port<<std::endl;
        return 0;
    }
    const bool check=argc>1&&std::wstring(argv[argc-1])==L"--check";
    if(check)--argc;
    const bool advertise=argc>1&&std::wstring(argv[argc-1])==L"--advertise";
    if(advertise)--argc;
    std::string driver;
    if(argc>=7&&std::wstring(argv[argc-2])==L"--setup"){
        const std::wstring value=argv[argc-1];
        for(auto c:value)driver.push_back(c<128?char(c):'?');
        if(!LanSetup::validName(driver))throw std::invalid_argument("Use 1-12 letters, digits, spaces or hyphens for the driver name");
        argc-=2;
    }
    if(argc<5||argc>6)throw std::invalid_argument(
        "Usage: native_lan host|join IPv4 PORT ASSET_PACK [original|modern] [--setup NAME] [--advertise] [--check] or find LOCAL_IP");
    const std::wstring role=argv[1],preset=argc==6?argv[5]:L"original";
    if(role!=L"host"&&role!=L"join")throw std::invalid_argument("Expected host or join");
    if(advertise&&role!=L"host")throw std::invalid_argument("Only hosts can advertise");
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
        if(advertise)host.advertise();
        std::cout<<"listening "<<address<<" "<<host.port()<<std::endl;
        lobby(host.accept(*game.memory,local),game,driver,check);
    }else lobby(LanSession::join(address,port,*game.memory,local),game,driver,check);
    return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
