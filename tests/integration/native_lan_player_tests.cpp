#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "session/native_game_session.h"
#include "persistence/player_data_layout.h"
#include <fstream>
#include <iostream>
#include <thread>

namespace {
using namespace scr::runtime;
using namespace std::chrono_literals;
namespace fs=std::filesystem;
using Page=LanPlayer::Page;
using Clock=std::chrono::steady_clock;
void check(bool ok,const char* what){if(!ok)throw std::runtime_error(what);}
struct Player {
    std::unique_ptr<NativeGameSession> game;
    unsigned starts{},exits{},frames{};
    Player(const fs::path& pack,const fs::path& root):game(std::make_unique<NativeGameSession>(pack,fs::path{})){
        const auto layout=playerDataLayout(root);
        game->enableCareers(root,layout.originalHall,layout.enhancedHall,{});
        game->enableMultiplayerGames();
        game->setNavigation(NativeMenuNavigation::Responsive);
        for(int i=0;i<4;++i)game->update(1,{});
        press(0,2);
        NativeGameInput input;
        input.menu.controls=16;
        for(int i=0;i<120&&!game->multiplayerMenu();++i)tick(input);
        tick();
        press(0,4);press(16);
        check(on(Page::Lobby),"Computer Link missing");
        press(4);
        check(lan().address()=="127.0.0.1","Loopback selection failed");
    }
    const LanPlayer& lan()const{return *game->lanPlayer();}
    bool on(Page page)const{return game->lanPlayer()&&lan().page()==page;}
    void tick(NativeGameInput input={}){
        const auto change=game->update(1./60,input);
        if(change.raceStarted){
            check(change.lanSeed&&game->lanRacing()&&game->competitive(),"Missing player audio or race context");
            ++starts;
        }
        if(change.raceExited)++exits;
        frames+=unsigned(change.audio.size());
        check(!change.lanPause,"Unexpected network stall");
    }
    void press(unsigned control,unsigned number=0){
        NativeGameInput input;
        input.menu={std::uint8_t(control),std::uint8_t(number)};
        tick(input);tick();
    }
    void button(bool NativeGameInput::*key){
        NativeGameInput input;
        input.*key=true;tick(input);tick();
    }
    void type(const std::string& text){
        for(char c:text){NativeGameInput input;input.lanChar=c;tick(input);}
    }
    void back(){NativeGameInput input;input.menu.back=true;tick(input);tick();}
    void capture(const fs::path& path,NativeView view=NativeView::Original){
        const auto& pixels=game->render(true,false,view);
        const int width=int(pixels.size()/200);
        check(view==NativeView::Original?width==320:width>320,"Unexpected LAN frame size");
        BITMAPINFOHEADER header{sizeof(BITMAPINFOHEADER),width,-200,1,32,BI_RGB};
        constexpr unsigned offset=sizeof(BITMAPFILEHEADER)+sizeof(header);
        BITMAPFILEHEADER file{0x4d42,offset+unsigned(pixels.size()*4),0,0,offset};
        std::ofstream stream(path,std::ios::binary);
        stream.write(reinterpret_cast<const char*>(&file),sizeof(file));
        stream.write(reinterpret_cast<const char*>(&header),sizeof(header));
        stream.write(reinterpret_cast<const char*>(pixels.data()),pixels.size()*4);
        check(bool(stream),"Could not save LAN screenshot");
    }
};
}
int main(int argc,char** argv)try{
    check(argc>=3,"Expected asset pack, output and optional alternate pack");
    const fs::path out=argv[2];
    fs::create_directories(out);
    Player host(argv[1],out/"host"),guest(argc>3?argv[3]:argv[1],out/"guest");
    const auto originalHost=std::make_unique<NativeMemory>(host.game->memory());
    const auto originalGuest=std::make_unique<NativeMemory>(guest.game->memory());
    auto both=[&](Page p){return host.on(p)&&guest.on(p);};
    auto wait=[&](auto condition,const char* message,bool suspendHost=false){
        const auto until=Clock::now()+6s;
        while(!condition()){
            if(Clock::now()>=until){
                host.capture(out/"failed-host.bmp");guest.capture(out/"failed-guest.bmp");
                throw std::runtime_error(message);
            }
            std::this_thread::sleep_for(12ms);
            if(!suspendHost)host.tick();
            guest.tick();
        }
    };
    host.capture(out/"lobby.bmp");
    host.press(16);host.capture(out/"host.bmp");host.press(16);
    host.back();
    wait([&]{return both(Page::Lobby);},"Cannot cancel host");
    guest.press(2);guest.press(2);guest.press(16);
    check(guest.game->usingTextInput(),"Name entry shortcuts active");
    guest.type("DRIVER TWO");guest.press(16);guest.press(1);
    host.press(16);host.press(16);
    guest.press(16);
    wait([&]{return guest.on(Page::Join)&&guest.game->menuState().count==3;},"No loopback advertisement");
    guest.capture(out/"join.bmp");
    guest.press(16);
    wait([&]{return both(Page::Setup);},"Unable to pair players");
    check(host.lan().setup().name(1)=="DRIVER TWO","Lost guest name");
    host.press(16);
    wait([&]{return guest.lan().setup().menu().page()==MultiplayerMenu::Page::SingleRace&&
                     host.lan().setup().menu().page()==MultiplayerMenu::Page::SingleRace;},"Missing Single Race");
    const auto preset=guest.lan().preset();
    guest.button(&NativeGameInput::lanPreset);
    wait([&]{return host.lan().setup().menu().fixture().drivers[1].preset!=preset&&guest.lan().preset()!=preset;},
         "Lost guest preset");
    host.press(16);
    wait([&]{return host.lan().setup().reviewing()&&guest.lan().setup().reviewing();},"Missing shared review");
    guest.capture(out/"review.bmp");
    guest.press(16);
    wait([&]{return host.lan().setup().ready(1)&&guest.lan().setup().ready(1);},"Ready state lost");
    guest.press(16);
    wait([&]{return !host.lan().setup().ready(1)&&!guest.lan().setup().ready(1);},"Unable to withdraw");
    host.press(16);guest.press(16);
    wait([&]{return both(Page::Race)&&host.frames>=3&&guest.frames>=3;},"Missing cockpit or audio");
    host.capture(out/"race.bmp",NativeView::Widescreen);
    guest.capture(out/"guest.bmp");
    host.game->suspendLan();
    wait([&]{return guest.lan().paused();},"Peer did not pause",true);
    const auto frozen=guest.frames;
    guest.capture(out/"waiting.bmp",NativeView::Ultrawide);
    for(int i=0;i<20;++i){guest.tick();std::this_thread::sleep_for(16ms);}
    check(guest.frames==frozen&&guest.lan().paused(),"Advanced while suspended");
    wait([&]{return !host.lan().paused()&&!guest.lan().paused()&&guest.frames>frozen;},"Failed to resume");
    guest.button(&NativeGameInput::quit);
    wait([&]{return both(Page::Results);},"Retirement did not reach results");
    host.capture(out/"result.bmp");
    check(host.lan().results()->score.points==guest.lan().results()->score.points&&
          host.lan().results()->score.points[0]==3&&host.exits==1&&guest.exits==1,"Incorrect result");
    host.press(16);
    wait([&]{return guest.lan().results()&&guest.lan().results()->votes[0];},"Single vote skipped results");
    guest.press(16);
    wait([&]{return both(Page::Race)&&host.starts==2&&guest.starts==2;},"Failed to start rematch");
    host.button(&NativeGameInput::quit);
    wait([&]{return both(Page::Results);},"Rematch did not finish");
    check(guest.lan().results()->score.points[1]==3,"Wrong rematch winner");
    host.button(&NativeGameInput::lanEdit);
    wait([&]{return both(Page::Setup);},"Could not change setup");
    guest.back();
    wait([&]{return guest.on(Page::Lobby)&&(host.on(Page::Lobby)||host.on(Page::Notice));},"Cannot leave setup");
    if(host.on(Page::Notice))host.press(16);
    host.press(16);host.press(2);host.press(16);host.press(1);host.press(16);
    guest.press(16);guest.press(16);
    check(guest.on(Page::Address),"Direct join missing");
    guest.type("999");guest.press(16);
    check(guest.on(Page::Address),"Invalid address accepted");
    guest.type("\b\b\b127.0.0.1");guest.press(16);
    wait([&]{return both(Page::Setup);},"Manual join failed");
    host.press(16);
    wait([&]{return host.lan().setup().menu().page()==MultiplayerMenu::Page::SingleRace;},"New setup missing");
    host.press(16);
    wait([&]{return host.lan().setup().reviewing()&&guest.lan().setup().reviewing();},"Missing review after rejoin");
    host.press(16);guest.press(16);
    wait([&]{return both(Page::Race);},"Rejoin failed to race");
    guest.button(&NativeGameInput::leaveRace);
    wait([&]{return guest.on(Page::Lobby)&&host.on(Page::Notice);},"Missing disconnect notice");
    check(!host.lan().results()&&!guest.lan().results(),"Abandoned race scored");
    host.capture(out/"disconnect.bmp");
    host.press(16);host.back();guest.back();
    check(!host.game->lanPlayer()&&!guest.game->lanPlayer()&&host.game->menuState().selected==2,"Failed to return to modes");
    check(host.game->memory()==*originalHost&&guest.game->memory()==*originalGuest,"LAN changed the local games");
    std::cout<<"Computer Link discovery, direct join, setup, racing, pause, rematch and departure passed\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
