#include "session/native_game_session.h"
#include "persistence/player_data_layout.h"
#include "state/race_selection_adapter.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>

namespace {
using namespace scr::runtime;
namespace fs=std::filesystem;
using Page=NativeMenuPage;

void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
void settle(NativeGameSession& game){
    for(unsigned i=0;i<12;++i){
        if(!game.transitioning()&&game.page()==Page::Race&&!game.raceEnded()){game.update(0,{});return;}
        game.update(1,{});
    }
    check(!game.transitioning(),"Menu fade did not finish");
}
void press(NativeGameSession& game,unsigned controls=16,unsigned number=0,bool back=false){
    NativeGameInput input;input.menu={std::uint8_t(controls),std::uint8_t(number),back};
    game.update(0,input);settle(game);
}
void choose(NativeGameSession& game,unsigned row){
    press(game,0,1u<<row);
    check(game.menuState().selected==row,"Menu number selected the wrong row");
    press(game);
}
void back(NativeGameSession& game){press(game,0,0,true);}
void text(NativeGameSession& game,const std::string& name){
    for(unsigned char ch:name){
        NativeGameInput key;key.rawKeys.push_back({*nativeAmigaRawKey(ch,0,false),true});
        game.update(0,key);key.rawKeys.front().pressed=false;game.update(0,key);
    }
}
void image(NativeGameSession& game,const fs::path& file){
    const auto& pixels=game.render();
    check(pixels.size()==320*200,"Wrong native screen size");
    std::ofstream out(file,std::ios::binary);out<<"P6\n320 200\n255\n";
    for(auto pixel:pixels)for(unsigned shift:{16u,8u,0u})out.put(char(pixel>>shift));
    check(bool(out),"Cannot save screen");
}
std::unique_ptr<NativeGameSession> open(const fs::path& pack,const fs::path& root,NativeMenuNavigation policy){
    fs::create_directories(root);
    auto game=std::make_unique<NativeGameSession>(pack,fs::path{});
    const auto layout=playerDataLayout(root/"data");
    game->enableCareers(layout.root,layout.originalHall,layout.enhancedHall);
    game->enableMultiplayerGames();game->setNavigation(policy);settle(*game);return game;
}
void leave(NativeGameSession& game){
    NativeGameInput quit;quit.leaveRace=true;
    game.update(0,quit);settle(game);
    check(game.page()==Page::Results,"Leave Race missed the result");
    press(game);if(game.page()==Page::Records)press(game);
    check(game.page()==Page::SingleFinish,"Leave Race reached season reports");
}
void run(const fs::path& pack,const fs::path& root,NativeMenuNavigation policy){
    auto session=open(pack,root,policy);auto& g=*session;
    check(g.menuState().count==1&&!g.menuState().disabledRows,"Expected only Single and Multi Player on opening menu");
    press(g,0,4);check(g.menuState().selected==0,"Computer Link was selectable");
    image(g,root/"mode.ppm");
    press(g);press(g);text(g,"CRAIG");press(g);press(g);
    check(g.page()==Page::Main&&g.activeCareer()&&g.menuState().count==3,"Missing career menu");
    const auto career=*g.activeCareer();
    press(g,0,4);image(g,root/"career.ppm");
    NativeGameInput held;held.menu.controls=16;
    for(unsigned n=0;n<80;++n)g.update(.02,held);
    check(g.page()==Page::SingleLeague,"Held fire skipped setup");settle(g);
    check(g.menuState().count==2&&!g.editingName(),"League menu exposed a driver editor");
    image(g,root/"league.ppm");
    choose(g,2);check(g.page()==Page::Main&&g.menuState().selected==2,"Cancel lost career selection");
    press(g);
    choose(g,0);check(g.page()==Page::Division,"Missing division choices");image(g,root/"division.ppm");
    choose(g,3);image(g,root/"track.ppm");choose(g,0);
    check(g.singleRace()&&g.competitive()&&!g.multiplayer()&&g.page()==Page::Matchup,"Missing fixture");
    const auto& m=g.memory();const auto name=m.begin()+0x1ecab+11*16;
    check(std::string(name,name+career.name.size())==career.name,"Missing career identity");
    image(g,root/"matchup.ppm");const auto first=g.render();
    std::set<unsigned> opponents;
    const auto original=std::make_unique<NativeMemory>(m);
    for(unsigned n=0;n<11;++n){
        check(m[0x1ca27]==11&&m[0x1ca28]==m[0x1ca29]&&m[0x1ca29]<11,"Portrait and AI differ");
        opponents.insert(m[0x1ca29]);press(g,8);
        if(n==0)check(g.render()!=first,"Portrait did not change");
    }
    check(opponents.size()==11&&m==*original&&g.render()==first,"Opponent wrap changed the fixture");
    press(g,4);press(g,8);check(m==*original,"Left and right were not inverse");
    press(g);check(g.page()==Page::Preview,"Missing track preview");
    const auto preview=g.render();image(g,root/"preview.ppm");press(g,8);
    check(g.render()!=preview,"Track preview did not rotate");
    back(g);check(g.page()==Page::Matchup,"Preview Back lost matchup");
    press(g);check(g.render()==preview,"Reopening preview changed its initial state");
    press(g);check(g.page()==Page::Race&&!g.canRestartPractice()&&g.race().lapRecordingStatistics(),"Missing competitive Hall capture");
    const auto grid=std::make_unique<NativeMemory>(m);
    image(g,root/"grid.ppm");
    for(unsigned tick=0;tick<4000&&!g.raceEnded();++tick)g.update(.12,{});
    check(g.raceEnded(),"Opponent did not finish a race");
    image(g,root/"finish.ppm");settle(g);press(g);
    check(g.page()==Page::Results,"Missing loss screen");image(g,root/"loss.ppm");
    press(g);if(g.page()==Page::Records)press(g);
    check(g.page()==Page::SingleFinish,"Missing post-race options");image(g,root/"options.ppm");
    choose(g,0);check(g.page()==Page::Preview,"Race Again missed preview");press(g);
    check(g.page()==Page::Race&&*grid==g.memory(),"Rematch did not restore pristine grid");
    leave(g);choose(g,1);check(g.page()==Page::Matchup,"Change Opponent lost fixture");
    press(g,4);const auto rival=m[0x1ca29];press(g);press(g);
    check(m[0x1ca29]==rival&&rival!=(*grid)[0x1ca29],"AI did not change");
    leave(g);choose(g,2);check(g.page()==Page::Division,"Change Circuit lost division menu");
    back(g);check(g.page()==Page::SingleLeague,"Division Back missed league");
    std::set<unsigned> tracks;
    for(unsigned league:{0u,11u}){
        choose(g,league?1:0);
        for(unsigned ordinal=0;ordinal<8;++ordinal){
            choose(g,3-ordinal/2);choose(g,ordinal%2);
            check(g.page()==Page::Matchup&&m[0x1ca29]==rival,"Circuit change lost opponent");
            if(league&&ordinal==7)image(g,root/"super.ppm");
            press(g);press(g);
            check(g.page()==Page::Race&&g.race().frames().back().opponentEnabled,"No AI on grid");
            check(m[0x1ca33]==m[0x648c2+ordinal]&&m[0x1c9ce]==ordinal/2&&m[0x1c9d0]==league&&
                  m[0x1ca21]==m[0x648ca+(ordinal^(league?1:0))],"Wrong circuit or league parameter");
            tracks.insert(m[0x1ca33]);
            NativeGameInput gas;gas.driveControls=1;
            for(unsigned tick=0;tick<24;++tick)g.update(.12,gas);
            check(g.race().liveTicks()==24,"Fresh race clock failed");
            leave(g);choose(g,2);
        }
        back(g);
    }
    check(tracks.size()==8,"Missing track");
    choose(g,0);choose(g,3);choose(g,0);back(g);check(g.page()==Page::Track,"Matchup Back missed track");
    back(g);back(g);back(g);
    check(g.page()==Page::Main&&g.menuState().selected==2,"Back did not return to career menu");
    choose(g,2);choose(g,0);choose(g,3);choose(g,0);press(g);press(g);leave(g);choose(g,3);
    check(g.page()==Page::Main&&!g.singleRace()&&g.activeCareer()->id==career.id&&!g.hasSuspendedSeason(),
          "Single Race changed career or started a season");
    check(g.requestClose(),"Single Race close failed");
}
}
int main(int argc,char** argv)try{
    check(argc==3,"Expected asset pack and output folder");
    const fs::path root=argv[2];
    run(argv[1],root/"responsive",NativeMenuNavigation::Responsive);
    run(argv[1],root/"original",NativeMenuNavigation::Original);
    std::cout<<"Single Race passed both navigation policies, 8 tracks, 2 leagues, 11 opponents\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
