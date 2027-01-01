#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "session/native_game_session.h"
#include "persistence/player_data_layout.h"
#include <fstream>
#include <iostream>
#include <map>
#include <thread>

namespace {
using namespace scr::runtime;
using namespace std::chrono_literals;
namespace fs=std::filesystem;
using Page=LanPlayer::Page;
using Clock=std::chrono::steady_clock;
void check(bool ok,const char* what){if(!ok)throw std::runtime_error(what);}
void createDriver(const fs::path& pack,const fs::path& root){
    auto game=std::make_unique<NativeGameSession>(pack,fs::path{});
    const auto layout=playerDataLayout(root);
    game->enableCareers(root,layout.originalHall,layout.enhancedHall);
    game->setNavigation(NativeMenuNavigation::Responsive);
    auto enter=[&]{
        NativeGameInput key;key.menu.controls=16;
        game->update(0,{});game->update(0,key);game->update(0,{});
    };
    enter();enter();check(game->enteringName(),"Missing career name prompt");
    for(unsigned c:std::string("CRAIG")){
        NativeGameInput key;key.rawKeys.push_back({*nativeAmigaRawKey(c,0,false),true});
        game->update(0,key);key.rawKeys[0].pressed=false;game->update(0,key);
    }
    enter();enter();
    check(game->activeCareer()&&game->requestClose(),"Failed to create test career");
}
auto savedData(const fs::path& root){
    std::map<fs::path,std::string> snapshot;
    for(const auto& item:fs::recursive_directory_iterator(root))if(item.is_regular_file()){
        std::ifstream file(item.path(),std::ios::binary);
        snapshot[item.path()]=std::string(std::istreambuf_iterator<char>(file),{});
    }
    return snapshot;
}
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
        for(char c:text){NativeGameInput input;input.addressChar=c;tick(input);}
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
    createDriver(argv[1],out/"host");
    Player host(argv[1],out/"host"),guest(argc>3?argv[3]:argv[1],out/"guest");
    const auto before=savedData(out/"host");
    check(!before.empty(),"Missing test career data");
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
    check(host.game->menuState().count==2&&guest.game->menuState().count==2,"Expected Host, Join and Back");
    host.press(16);host.capture(out/"host.bmp");host.press(16);
    host.back();
    wait([&]{return both(Page::Lobby);},"Cannot cancel host");
    guest.press(2);
    host.press(16);host.press(16);
    guest.press(16);
    wait([&]{return guest.on(Page::Join)&&guest.game->menuState().count==3;},"No loopback advertisement");
    guest.capture(out/"join.bmp");
    guest.press(16);
    wait([&]{return both(Page::Setup);},"Unable to pair players");
    for(const auto* player:{&host,&guest}){
        check(player->lan().setup().name(0)=="Player 1"&&player->lan().setup().name(1)=="Player 2"&&
              !player->game->activeCareer(),"LAN did not use fixed player labels");
    }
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
    const auto originalHostPreset=host.lan().preset();
    host.press(8);
    wait([&]{return host.lan().preset()!=originalHostPreset&&!host.lan().setup().ready(1)&&
                    !guest.lan().setup().ready(1);},"Right did not change preset or clear votes");
    guest.press(16);
    wait([&]{return host.lan().setup().ready(1)&&guest.lan().setup().ready(1);},"Could not ready again");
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
    check(host.game->menuState().selected==2&&guest.game->menuState().selected==2&&
          host.game->menuState().disabledRows==3,"Expected Race Again below both scores");
    host.press(2);check(host.game->menuState().selected==3,"Missing End Session");host.press(1);
    check(host.lan().results()->score.points==guest.lan().results()->score.points&&
          host.lan().results()->score.points[0]==3&&host.exits==1&&guest.exits==1,"Incorrect result");
    host.press(16);
    wait([&]{return guest.lan().results()&&guest.lan().results()->votes[0];},"Single vote skipped results");
    host.press(16);
    wait([&]{return host.lan().results()&&guest.lan().results()&&!host.lan().results()->votes[0]&&
                    !guest.lan().results()->votes[0];},"Could not withdraw Race Again");
    host.press(16);guest.press(16);
    wait([&]{return both(Page::Setup)&&!host.lan().setup().reviewing()&&!guest.lan().setup().reviewing();},
         "Rematch bypassed track selection");
    check(host.lan().preset()!=originalHostPreset&&guest.lan().preset()!=preset&&
          !host.lan().setup().ready(0)&&!guest.lan().setup().ready(1),"Rematch reset controls or retained ready flags");
    host.press(8);
    wait([&]{return host.lan().setup().menu().fixture().track==1&&guest.lan().setup().menu().fixture().track==1;},
         "Rematch track did not change");
    host.press(16);
    wait([&]{return host.lan().setup().reviewing()&&guest.lan().setup().reviewing();},"Missing rematch review");
    host.press(16);guest.press(16);
    wait([&]{return both(Page::Race)&&host.starts==2&&guest.starts==2;},"Failed to start rematch");
    host.button(&NativeGameInput::quit);
    wait([&]{return both(Page::Results);},"Rematch did not finish");
    check(guest.lan().results()->score.points[1]==3,"Wrong rematch winner");
    check(guest.lan().setup().totals()==host.lan().setup().totals()&&host.lan().setup().totals()[0]==3&&
          host.lan().setup().totals()[1]==3,"Points were lost or counted twice");
    host.capture(out/"totals.bmp");
    host.button(&NativeGameInput::lanEdit);
    wait([&]{return both(Page::Setup);},"Could not change setup");
    check(host.lan().setup().totals()[1]==3&&guest.lan().setup().totals()[0]==3,"Editing lost the scores");
    host.button(&NativeGameInput::lanEdit);
    wait([&]{return host.lan().setup().menu().page()==MultiplayerMenu::Page::Gameplay&&
                    guest.lan().setup().menu().page()==MultiplayerMenu::Page::Gameplay;},"Cannot leave Single Race");
    check(host.lan().setup().totals()==std::array<std::uint32_t,2>{}&&
          guest.lan().setup().totals()==host.lan().setup().totals(),"Leaving Single Race retained points");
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
    check(host.lan().setup().totals()==std::array<std::uint32_t,2>{},"Scores crossed LAN sessions");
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
    check(before==savedData(out/"host"),"LAN changed saved player data");
    std::cout<<"Computer Link discovery, direct join, setup, racing, pause, rematch and departure passed\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
