#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "assets/native_startup.h"
#include "session/lan_race.h"
#include <fstream>
#include <future>
#include <iostream>

namespace {
using namespace scr::runtime;
using Cmd=LanCommand;
using Preset=DriveControlPreset;
namespace fs=std::filesystem;
void check(bool ok,const char* message){
    if(!ok)throw std::runtime_error(message);
}
template<class F> void blocked(F f){
    try{f();}catch(const std::logic_error&){return;}
    throw std::runtime_error("Unexpected permission to edit or start a race");
}
void capture(const fs::path& path,const NativeMenuImage& image){
    std::vector<std::uint32_t> pixels;
    packNativeMenuPixels(image,pixels);
    BITMAPINFOHEADER header{sizeof(BITMAPINFOHEADER),320,-200,1,32,BI_RGB};
    constexpr unsigned offset=sizeof(BITMAPFILEHEADER)+sizeof(header);
    BITMAPFILEHEADER file{0x4d42,offset+320*200*4,0,0,offset};
    std::ofstream stream(path,std::ios::binary);
    stream.write(reinterpret_cast<const char*>(&file),sizeof(file));
    stream.write(reinterpret_cast<const char*>(&header),sizeof(header));
    stream.write(reinterpret_cast<const char*>(pixels.data()),pixels.size()*4);
    check(bool(stream),"Could not write LAN menu image");
}
void exercise(LanSession session,const NativeStartupData& game,const fs::path& output){
    const auto& fresh=*game.memory;
    const auto seat=session.seat();
    const auto snap=[&](std::string label){
        capture(output/(label+(seat?"-guest.bmp":"-host.bmp")),session.setup().image(fresh,seat));
    };
    const auto gated=[&]{
        blocked([&]{session.confirmedFixture();});
        blocked([&]{session.exchangeInput(0,{1});});
    };
    gated();
    blocked([&]{session.beginSetup(fresh,"INVALID\n");});
    session.beginSetup(fresh,seat?"Guest Two":"Driver One");
    const auto& setup=session.setup();
    const auto& menu=setup.menu();
    check(setup.name(0)=="Driver One"&&setup.name(1)=="Guest Two","Driver order");
    const auto step=[&](Cmd host,Cmd guest=Cmd::idle){
        check(session.stepSetup(fresh,seat?guest:host),"Early departure");
    };
    gated();
    snap("gameplay");
    blocked([&]{session.stepSetup(fresh,Cmd::ready);});
    if(seat)blocked([&]{session.stepSetup(fresh,Cmd::select);});
    step(Cmd::down);
    check(menu.state().selected==2&&menu.state().disabledRows==2,"Championship must be disabled");
    step(Cmd::up);
    step(Cmd::select);
    if(seat)blocked([&]{session.stepSetup(fresh,Cmd::right);});
    for(unsigned track=1;track<=8;++track){
        step(Cmd::right);
        check(menu.fixture().track==track%8,"Mirrored track");
    }
    step(Cmd::left);
    step(Cmd::down);
    step(Cmd::right);
    step(Cmd::down);
    check(menu.state().selected==1&&menu.fixture().superLeague,"League or preset ownership");
    step(Cmd::preset,Cmd::preset);
    snap("settings");
    step(Cmd::select);
    check(setup.reviewing()&&!setup.ready(0)&&!setup.ready(1),"Host selection counted as Ready");
    step(Cmd::idle,Cmd::ready);
    check(!setup.ready(0)&&setup.ready(1),"Guest ready");
    snap("waiting");
    gated();
    step(Cmd::idle,Cmd::withdraw);
    check(!setup.ready(1),"Withdrawal ignored");
    step(Cmd::ready);
    const auto revision=setup.revision();
    step(Cmd::ready,Cmd::preset);
    check(setup.revision()>revision&&!setup.ready(0)&&!setup.ready(1),"Control edit retained Ready");
    gated();
    step(Cmd::idle,Cmd::ready);
    step(Cmd::back,Cmd::ready);
    check(!setup.reviewing()&&!setup.ready(1),"Back retained Ready");
    step(Cmd::up);
    step(Cmd::left);
    step(Cmd::left);
    step(Cmd::select);
    step(Cmd::ready);
    step(Cmd::idle);
    check(setup.ready(0)&&!setup.ready(1),"Waiting for guest");
    gated();
    step(Cmd::idle,Cmd::ready);
    const auto& fixture=session.confirmedFixture();
    check(setup.started()&&fixture.track==5&&fixture.superLeague&&fixture.drivers[0].preset==Preset::Modern&&
          fixture.drivers[1].preset==Preset::Modern,"Incorrect confirmed fixture");
    snap("confirmed");
    blocked([&]{session.stepSetup(fresh,Cmd::back);});
    blocked([&]{session.exchangeInput(1,{1});});
    LanRace race(game,session);
    blocked([&]{session.stepResults(LanVote::rematch);});
    check(!race.advance(session,{1,false,!seat})&&!race.race().exchanges(),"Peer pause advanced the grid");
    check(race.advance(session,{seat?2u:1u})&&race.advance(session,{}),"Placement");
    const auto before=race.race().digest(fresh);
    for(unsigned i=0;i<2;++i){
        check(!race.advance(session,{31,true,false,seat==i})&&race.linkPause(),"Delay ignored");
        check(!race.advance(session,{1,false,true})&&!race.linkPause(),"Lost pause");
        check(!race.advance(session,{1,false,seat==i}),"One driver resumed both");
    }
    const auto after=race.race().digest(fresh);
    check(after.match==before.match&&after.memory==before.memory&&after.driver==before.driver,"Pause changed simulation");
    GameAudio audio(race.audioSeed());
    check(!race.advance(session,{0,false,seat!=0})&&race.race().exchanges()==2,"Guest pause advanced the grid");
    for(unsigned n=0;!session.results()&&n<180;++n){
        check(race.advance(session,{1,seat!=0}),"Unexpected wait");
        audio.submit(race.audioFrame());
        check(!audio.renderFrames(5760).empty(),"Missing cockpit audio");
    }
    check(session.results()&&session.results()->score.exit==scr::RaceTransitionAction::quit&&
          session.results()->score.winnerId==11,"Guest retirement did not award P1");
    capture(output/(seat?"result-guest.bmp":"result-host.bmp"),session.results()->image(fresh,setup,seat));
    blocked([&]{race.advance(session,{});});
    blocked([&]{session.confirmExchange(race.race(),fresh);});
    if(seat)blocked([&]{session.stepResults(LanVote::edit);});
    session.stepResults(LanVote::rematch);
    check(!session.results()&&!setup.started()&&!setup.reviewing()&&!setup.ready(0)&&!setup.ready(1)&&
          menu.state().selected==0&&menu.fixture().track==5&&setup.totals()[0]==3,"Rematch missed track selection");
    step(Cmd::select);step(Cmd::ready,Cmd::ready);
    blocked([&]{race.advance(session,{});});
    // Corrupt one peer's first placement input after host ordering. Both
    // must reject the live state before another input or a result can pass.
    LinkedRace divergent(fresh,session.confirmedFixture());
    const auto pair=session.exchangeInput(0,{seat?2u:1u});
    check(pair[0].mask==1&&pair[1].mask==2,"Input after confirmation");
    blocked([&]{session.exchangeInput(0,{1});});
    divergent.step({{{seat?0u:1u},{2}}});
    bool refused=false;
    try{session.confirmExchange(divergent,fresh);}
    catch(const LanDisagreement& error){
        const std::string detail=error.what();
        refused=detail.find("Race state differs at revision ")==0&&detail.find("exchange 1 (P1 driver)")!=std::string::npos;
    }
    check(refused&&!session.results(),"Divergence did not stop both peers");
    gated();
}
}
int main(int argc,char** argv)try{
    using namespace std::chrono_literals;
    const LanPacing::Time start{};
    LanPacing pace{start};
    pace.complete(start+70ms);
    check(pace.due==start+120ms&&!pace.missed&&!pace.pending,"Delay added a tick");
    pace.complete(start+241ms);
    check(pace.due==start+361ms&&pace.missed==1&&!pace.pending,"Catch-up after a late tick");
    pace.complete(start+661ms);
    check(pace.due==start+781ms&&pace.missed==3&&pace.requestPause(pace.due),"Stall did not freeze play");
    pace.complete(pace.due);
    check(!pace.pending&&pace.requestPause(pace.due+240ms),"Late worker missed a stall");
    if(argc<3)throw std::invalid_argument("Expected primary pack, output and optional alternate pack");
    const auto first=startNativeGame(argv[1]),second=startNativeGame(argc>3?argv[3]:argv[1]);
    const auto firstId=linkedStartupIdentity(*first.memory),secondId=linkedStartupIdentity(*second.memory);
    LanHost host("127.0.0.1",0);
    const auto port=host.port();
    auto guest=std::async(std::launch::async,[&]{
        exercise(LanSession::join("127.0.0.1",port,*second.memory,Preset::Modern),second,argv[2]);
    });
    exercise(host.accept(*first.memory,Preset::Original),first,argv[2]);
    guest.get();
    check(firstId==linkedStartupIdentity(*first.memory)&&secondId==linkedStartupIdentity(*second.memory),
          "Setup mutated the fresh games");
    std::cout<<"Shared setup, pause, cockpit audio, retirement, rematch and divergence detection passed\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
