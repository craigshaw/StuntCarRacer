#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "platform/windows/game_display.h"
#include "session/native_game_session.h"
#include "persistence/player_data_layout.h"
#include "assets/native_startup.h"
#include "race/split_screen_race.h"
#include "linked_inputs.h"
#include <chrono>
#include <iostream>
#include <string>

namespace {
using namespace scr::runtime;
using scr::test::LinkedInputs;
namespace fs=std::filesystem;
using Clock=std::chrono::steady_clock;
void check(bool ok,const char* what){if(!ok)throw std::runtime_error(what);}
void identical(const LinkedRace& expected,const LinkedRace& actual) {
    for(unsigned i=0;i<2;++i) {
        const auto& x=expected.seat(i);
        const auto& y=actual.seat(i);
        if(x.state.ram!=y.state.ram||x.phase!=y.phase||x.updates!=y.updates||
           x.state.outerAction!=y.state.outerAction||x.state.restarts!=y.state.restarts||
           x.controls!=y.controls||x.engine.pitchAccumulator!=y.engine.pitchAccumulator||
           x.engine.savedPeriod!=y.engine.savedPeriod||x.frame.wheels.back().phase!=y.frame.wheels.back().phase){
            auto diff=std::mismatch(x.state.ram.begin(),x.state.ram.end(),y.state.ram.begin());
            std::cerr<<"Exchange "<<actual.exchanges()<<" seat "<<i<<" first RAM difference "
                     <<std::hex<<(diff.first-x.state.ram.begin())<<'\n';
            throw std::runtime_error("Rendering changed the simulation");
        }
    }
    check(expected.exchanges()==actual.exchanges()&&bool(expected.result())==bool(actual.result()),"Different schedules");
    if(expected.result())check(expected.result()->points==actual.result()->points&&
        expected.result()->outcome==actual.result()->outcome,"Score changed");
}
void bitmap(const fs::path& path,const std::uint32_t* pixels,int w,int h){
    BITMAPINFOHEADER header{sizeof(BITMAPINFOHEADER),w,-h,1,32,BI_RGB};
    constexpr unsigned offset=sizeof(BITMAPFILEHEADER)+sizeof(header);
    BITMAPFILEHEADER file{0x4d42,offset+unsigned(w*h*4),0,0,offset};
    std::ofstream stream(path,std::ios::binary);
    stream.write(reinterpret_cast<const char*>(&file),sizeof(file));
    stream.write(reinterpret_cast<const char*>(&header),sizeof(header));
    stream.write(reinterpret_cast<const char*>(pixels),w*h*4);
    check(bool(stream),"Could not save test image");
}
void composed(NativeGameSession& game,const fs::path& out,int w,int h,NativeView expected,unsigned repeats=1,
              NativeView requested=NativeView::AutoNative){
    WindowsGameDisplay display;
    auto dc=CreateCompatibleDC(nullptr);
    BITMAPINFO info{};
    info.bmiHeader={sizeof(BITMAPINFOHEADER),w,-h,1,32,BI_RGB};
    void* data=nullptr;
    auto target=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&data,nullptr,0);
    check(target&&data,"Cannot create display test target");
    auto old=SelectObject(dc,target);
    NativeDisplayPreferences prefs;
    prefs.view=requested;
    prefs.scaling=NativeScaling::Fit;
    const auto boxes=splitViewports(w,h);
    const auto begin=Clock::now();
    for(unsigned frame=0;frame<repeats;++frame){
        std::array<const std::vector<std::uint32_t>*,2> pixels{};
        for(unsigned i=0;i<2;++i){
            const auto& box=boxes[i];
            const auto view=raceViewForDisplay(prefs.view,box.width,box.height);
            check(view==expected,"Wrong view for a split viewport");
            pixels[i]=&game.render(true,false,view,i);
        }
        check(pixels[0]!=pixels[1]&&*pixels[0]!=*pixels[1],"Cameras shared a buffer or pose");
        display.paintSplit(dc,w,h,pixels,prefs);
        GdiFlush();
    }
    std::cout<<"Offscreen "<<w<<"x"<<h<<" two views and GDI ms/frame="
             <<std::chrono::duration<double,std::milli>(Clock::now()-begin).count()/repeats<<'\n';
    const auto* image=static_cast<const std::uint32_t*>(data);
    for(auto box:boxes){
        const auto* row=image+(box.y+box.height/3)*w+box.x;
        check(std::any_of(row,row+box.width,[](auto p){return (p&0xffffff)!=0;}),"Empty viewport");
    }
    bitmap(out/("split-"+std::to_string(w)+".bmp"),image,w,h);
    if(w==959){
        NativeDisplaySettings pause(prefs);
        pause.suspendRace();
        check(pause.blocksGame()&&pause.canLeaveRace()&&!pause.canRestartPractice(),"Shared focus suspension");
        display.overlay(dc,w,h,pause,{});
        GdiFlush();
        bitmap(out/"pause.bmp",image,w,h);
    }
    SelectObject(dc,old);DeleteObject(target);DeleteDC(dc);
}
void checkAudio(SplitScreenRace& split,const std::vector<LinkedInputs>& rows){
    auto a=split.scene(0).audioSeed(),b=split.scene(1).audioSeed();
    GameAudio first(a),second(b);
    GameAudioMix mix(a,&b);
    bool audible=false,different=false;
    for(unsigned n=2;n<360;++n){
        split.advance(gameplayTickSeconds,rows[n]);
        first.submit(split.scene(0).frames().back().audio);
        second.submit(split.scene(1).frames().back().audio);
        for(unsigned i=0;i<2;++i)mix.submit(split.scene(i).frames().back().audio,i);
        const bool muted=n>=180&&n<=200;
        auto x=first.renderFrames(5760),y=second.renderFrames(5760),actual=mix.renderFrames(5760,muted);
        for(unsigned j=0;j<actual.size();++j){
            audible|=actual[j]!=0;different|=x[j]!=y[j];
            check(actual[j]==(muted?0:(int(x[j])+y[j])*3/8),"Incorrect mix or mute changed playback position");
        }
    }
    check(audible,"Expected audible engines");
    check(different,"Expected independent engine outputs");
}
void session(const fs::path& pack,const fs::path& out,const NativeStartupData& fresh,const std::vector<LinkedInputs>& rows){
    using Phase=SplitScreenSession::Phase;
    const auto root=out/"players";
    const auto layout=playerDataLayout(root);
    auto game=std::make_unique<NativeGameSession>(pack,fs::path{});
    game->enableCareers(root,layout.originalHall,layout.enhancedHall,{});
    game->enableMultiplayerGames();
    game->setNavigation(NativeMenuNavigation::Responsive);
    NativeGameInput input;
    auto tick=[&](double elapsed=0){return game->update(elapsed,input);};
    auto press=[&](unsigned control,unsigned number=0){
        input.menu={std::uint8_t(control),std::uint8_t(number)};tick();
        input.menu={};tick();
    };
    auto image=[&](const char* name){bitmap(out/name,game->render().data(),320,200);};
    auto back=[&]{input.menu.back=true;tick();input.menu.back=false;tick();};
    using Page=MultiplayerMenu::Page;
    auto on=[&](Page page){return game->multiplayerMenu()&&game->multiplayerMenu()->page()==page;};
    for(unsigned i=0;i<4;++i)tick(1);
    image("opening.bmp");
    press(0,2);
    input.menu.controls=16;
    for(unsigned i=0;i<120&&!on(Page::Modes);++i)tick(1./60);
    input.menu={};tick();
    check(on(Page::Modes)&&!game->menuState().disabledRows,"Missing mode selection");
    image("multiplayer.bmp");
    press(0,4);check(game->menuState().selected==2,"LAN missed number 3");
    press(16);check(game->lanPlayer()&&!game->splitScreenMode(),"LAN entered Split Screen");
    back();check(on(Page::Modes)&&game->menuState().selected==2,"Back forgot Computer Link");
    press(1);check(game->menuState().selected==1,"Up missed Split Screen");
    image("choice.bmp");
    input.menu.controls=16;tick();tick(.5);input.menu={};tick();
    check(on(Page::Gameplay)&&game->menuState().disabledRows==2&&!game->splitScreen(),"Held confirm skipped gameplay");
    image("gameplay.bmp");
    press(0,2);check(game->menuState().selected==0,"Unavailable championship selected");
    press(2);check(game->menuState().selected==2,"Down did not skip championship");
    press(16);check(on(Page::Modes)&&game->menuState().selected==1,"Back forgot Split Screen");
    press(16);press(16);
    check(on(Page::SingleRace)&&!game->splitScreen(),"Missing single race setup");
    image("setup.bmp");
    const auto original=std::make_unique<NativeMemory>(game->memory());
    const auto& fixture=game->multiplayerMenu()->fixture();
    press(4);check(fixture.track==7,"Track selection");
    press(0,2);press(8);check(fixture.superLeague,"League selection");
    press(0,8);press(8);check(fixture.drivers[1].preset==DriveControlPreset::Modern,"Preset selection");
    press(16);
    check(game->splitScreen()&&game->splitScreen()->fixture().track==7&&game->splitScreen()->fixture().superLeague&&
          game->splitScreen()->fixture().drivers[1].preset==DriveControlPreset::Modern,"Setup lost on handoff");
    back();check(on(Page::SingleRace)&&!game->splitScreen()&&fixture.track==7,"Seat cancellation discarded setup");
    back();check(on(Page::Gameplay),"Setup skipped gameplay on Back");
    press(16);check(fixture.track==7&&fixture.superLeague,"Setup reset while choosing gameplay");
    press(8);press(0,2);press(4);press(0,8);press(4);
    input.split.keys[13]=true;press(16);tick();
    auto split=game->splitScreen();
    check(split&&split->phase()==Phase::Ready&&!game->usingTextInput(),"Single Race did not go straight to seats");
    input.split.keys[13]=false;tick();
    check(split->series().devices==SplitSeries{}.devices,"Held Enter claimed a seat");
    image("ready.bmp");
    auto& keys=input.split.keys;
    auto& pads=input.split.pads;
    auto join=[&](unsigned i){
        if(i==4)keys[13]=true;
        else{pads[i].connected=true;tick();pads[i].buttons=0x1000;}
        tick();
        if(i==4)keys[13]=false;else pads[i].buttons=0;
        return tick();
    };
    check(!join(1).raceStarted&&!join(1).raceStarted&&join(3).raceStarted,"Duplicate pad took both seats");
    check(game->splitRacing()&&game->competitive()&&!game->canRestartPractice(),"Wrong host pause menu");
    LinkedRace headless(*fresh.memory,{});
    headless.step({});headless.step({});
    auto& race=split->race()->race();
    identical(headless,race);
    auto drive=[&](unsigned n){
        for(unsigned i=0;i<2;++i){
            const auto mask=rows[n][i].mask;
            pads[1+2*i].buttons=std::uint16_t((mask&15)|(mask&16?0x1000:0));
        }
        const auto update=tick(gameplayTickSeconds);
        check(update.splitAudio.size()==1&&update.audio.empty(),"Audio routes");
    };
    for(unsigned n=2;n<rows.size();++n){
        drive(n);
        check(headless.step(rows[n]),"Unexpected early headless finish");
        if(n==180){
            composed(*game,out,1920,1080,NativeView::Ultrawide,60);
            composed(*game,out,1280,360,NativeView::Widescreen);
            composed(*game,out,959,541,NativeView::Ultrawide);
        }
        if(n==280)composed(*game,out,1920,1080,NativeView::Ultrawide,1,NativeView::Ultrawide);
        identical(headless,race);
    }
    check(split->phase()==Phase::Results&&race.result()->winnerId==11,"Incorrect shared result");
    image("result.bmp");
    auto points=race.result()->points;
    check(points[0]==2&&points[1]==1&&split->series().totals==points&&game->menuState().selected==2,
          "Points for race win and fastest lap missing on results");
    pads[1].buttons=pads[3].buttons=0;tick();
    press(2);check(game->menuState().selected==3,"Cannot select End Session");
    press(1);press(16);
    check(on(Page::SingleRace)&&!game->menuState().selected,"Race Again bypassed track selection");
    image("rematch.bmp");
    pads[3].buttons=0x1000;press(16);split=game->splitScreen();
    check(split&&split->phase()==Phase::Ready&&!split->race(),"Held A started rematch");
    pads[3].buttons=0;
    check(tick().raceStarted&&split->series().devices==std::array<unsigned,2>{1,3},"Rematch lost controllers");
    for(unsigned n=2;n<rows.size();++n)drive(n);
    check(split->phase()==Phase::Results&&split->race()->race().result()->points==points,
          "A natural rematch changed the points award");
    for(auto& value:points)value*=2;
    check(split->series().totals==points,"Two full races did not add up to 4-2");
    image("full-rematch.bmp");
    pads[1].buttons=pads[3].buttons=0;tick();press(16);
    // A replacement at the same slot during track selection must join.
    const auto before=pads;
    auto missing=pads;missing[1]={};
    input.split.poll(missing);input.split.poll(before);tick();input.split.disconnected=0;
    press(8);press(16);split=game->splitScreen();
    check(split&&!split->race()&&split->fixture().track==1&&split->phase()==Phase::Ready&&
          split->series().totals==points&&split->series().devices==std::array<unsigned,2>{SplitSeries::empty,3},
          "Track change lost points or released the wrong pad");
    check(!join(3).raceStarted&&join(1).raceStarted,"Only the missing controller should need to rejoin");
    auto& rematch=split->race()->race();
    pads[1].buttons=4;pads[3].buttons=8;tick();
    game->releaseInput();input.split.blocked=true;tick(1);
    input.split.blocked=false;tick();
    pads[1].buttons=pads[3].buttons=0;tick();
    check(rematch.exchanges()==2,"Advanced during suspension or release");
    tick(gameplayTickSeconds);
    check(!rematch.seat(0).controls&&!rematch.seat(1).controls,"Stale controls after focus loss");
    pads[1].buttons=1;pads[3].buttons=2;tick(gameplayTickSeconds);
    check(rematch.seat(0).controls==1&&rematch.seat(1).controls==2,"Crossed pads");
    pads[1]={};tick(1);image("rejoin.bmp");
    pads[3].buttons=0;pads[1].connected=true;pads[1].buttons=0x1000;tick(1);pads[1].buttons=0;tick(1);
    check(rematch.exchanges()==4&&split->phase()==Phase::Reconnect,"Disconnect automatically resumed");
    join(0);
    check(game->splitRacing()&&rematch.exchanges()==4,"Reassignment restarted race");
    game->releaseInput();
    const auto connected=pads;
    auto absent=pads;absent[3]={};
    input.split.poll(absent);
    input.split.poll(connected);
    tick(1);input.split.disconnected=0;
    check(split->phase()==Phase::Reconnect,"Missed controller loss behind pause menu");
    join(3);
    check(game->splitRacing()&&rematch.exchanges()==4,"Lost pause state during reassignment");
    pads[0].buttons=0x1001;
    const auto initialFuel=rematch.seat(0).state.ram[0x1ca20];
    for(unsigned i=0;i<160;++i)tick(gameplayTickSeconds);
    check(rematch.seat(0).state.ram[0x1ca20]<initialFuel&&rematch.seat(1).state.ram[0x1ca20]==initialFuel,
          "Boost consumption crossed seats");
    pads[0].buttons=0x20;
    // On a different rematch track the car may still be recovering.
    for(unsigned i=0;i<180&&game->splitRacing();++i)tick(gameplayTickSeconds);
    check(split->phase()==Phase::Results&&rematch.result()->winnerId==10,"Retirement did not use P1's new pad");
    pads={};tick();tick();
    for(unsigned i=0;i<2;++i)check(split->series().totals[i]==points[i]+rematch.result()->points[i],"Incorrect cumulative score");
    image("totals.bmp");
    check(split->phase()==Phase::Results&&game->menuState().selected==2,"Pad loss interrupted results");
    press(16);press(16);split=game->splitScreen();
    join(4);check(join(4).raceStarted,"Shared keyboard rematch");
    keys['W']=true;keys['A']=true;keys[40]=true;keys[39]=true;keys[17]=true;
    tick(gameplayTickSeconds);
    check(split->race()->race().seat(0).controls==5&&split->race()->race().seat(1).controls==26,"Shared keys leaked");
    input.leaveRace=true;check(tick().raceExited&&on(Page::SingleRace)&&!game->splitScreen(),"Leave Race");
    input={};tick();press(16);
    check(game->splitRacing()&&game->splitScreen()->series().devices==std::array<unsigned,2>{4,4},
          "Shared keyboard assignments were lost");
    input.leaveRace=true;tick();
    input={};tick();back();back();
    check(on(Page::Modes)&&game->menuState().selected==1&&!game->splitScreen()&&game->memory()==*original&&
          !game->activeMultiplayer()&&!game->activeCareer(),"Exhibition changed saved-game state");
    // A new Single Race series has fresh seats and totals.
    input.drivePreset=DriveControlPreset::Modern;
    press(16);press(16);
    check(on(Page::SingleRace)&&fixture.drivers[0].preset==DriveControlPreset::Modern&&
          fixture.drivers[1].preset==DriveControlPreset::Modern,"New setup ignored the preferred controls");
    press(8);
    for(unsigned row:{0u,1u}){
        press(16);
        if(!row){
            check(game->splitScreen()->series().totals==SingleRaceTotals{}&&game->splitScreen()->series().devices==SplitSeries{}.devices,
                  "New series kept previous points or devices");
            join(0);check(join(4).raceStarted,"Mixed device start failed");
        }else check(game->splitRacing()&&game->splitScreen()->series().devices==std::array<unsigned,2>{0,4},
                   "Mixed device rematch asked for another join");
        pads[0].buttons=0x20;
        for(unsigned i=0;i<180&&game->splitRacing();++i)tick(gameplayTickSeconds);
        check(game->splitScreen()&&game->splitScreen()->phase()==Phase::Results,"Result route missing after retirement");
        pads[0].buttons=0;tick();press(0,1u<<(row+2));press(16);
        if(!row)check(on(Page::SingleRace)&&fixture.track==1&&!game->splitScreen(),"Rematch lost the selected circuit");
        else check(on(Page::Modes)&&game->menuState().selected==1&&!game->splitScreen(),"End Session missed the mode chooser");
    }
    press(0,8);press(16);
    check(game->openingActive()&&game->openingPage()==NativeOpeningPage::Mode,"Back did not return to player selection");
}
void wideOpponent(const NativeStartupData& data,const fs::path& out){
    // Track, first P2 braking step, final step, beyond the disk cutoff, visible pixels.
    struct Sample {unsigned track,brake,last;bool distant;unsigned pixels;};
    const Sample samples[]={{0,2,213,false,1},{0,2,225,false,0},{0,140,256,true,1},{6,2,227,true,0}};
    for(const auto& sample:samples){
        const LinkedFixture fixture{sample.track};
        auto split=std::make_unique<SplitScreenRace>(*data.memory,data.payload,fixture);
        auto peer=std::make_unique<PresentedLinkedRace>(*data.memory,data.payload,fixture,1);
        peer->step({});peer->step({});
        std::array<LinkedInput,2> input{{{1},{1}}};
        for(unsigned n=2;n<=sample.last;++n){
            if(n==sample.brake)input[1].mask=2;
            split->advance(gameplayTickSeconds,input);
            peer->step(input);
        }
        const auto& view=split->scene(1);
        split->render(1,false,NativeView::Extended,true);
        check(!view.statistics().opponentPixels,"Expected a car outside the narrow view");
        const auto& screen=split->render(1,false,NativeView::Ultrawide,true);
        check(screen==peer->render(1,1,false,NativeView::Ultrawide,true),"LAN and split 32:9 views differ");
        // A nearer wall can cover the car's only pixel. The renderer must
        // still submit the original geometry, even past the distance cutoff.
        check((view.frames().back().opponent.distance>=0xc80)==sample.distant&&view.statistics().opponentPolygons,
              "Unexpected distance or early opponent cull");
        check(view.statistics().opponentPixels==sample.pixels,"Wrong 32:9 car size or wall occlusion");
        if(sample.pixels){
            view.saveBitmap(out/(sample.distant?"beyond-cutoff.bmp":"distant-right.bmp"));
            split->advance(gameplayTickSeconds*.5,input);
            split->render(1,true,NativeView::Ultrawide,true);
            check(view.statistics().opponentPixels>0,"Smoothing lost the outer opponent");
        }
        identical(peer->race(),split->race());
    }
}
void mixedResume(const NativeStartupData& data){
    LinkedFixture fixture{};
    fixture.drivers[1].preset=DriveControlPreset::Modern;
    SplitSeries series;
    SplitScreenSession session(fixture,series);
    NativeGameInput held;
    auto& keyboard=held.split.keys;
    auto& pad=held.split.pads[0];
    pad.connected=true;
    auto tick=[&](double elapsed=0){
        NativeGameUpdate update;
        session.update(elapsed,held,{},data.payload,update);
        return update.splitAudio.size();
    };
    tick();keyboard[13]=true;tick();keyboard[13]=false;tick();
    pad.buttons=0x1000;tick();pad.buttons=0;tick();
    check(session.phase()==SplitScreenSession::Phase::Racing,"Mixed device start");
    const auto& race=session.race()->race();
    for(unsigned attempt=0;attempt<10;++attempt){
        const auto before=race.exchanges();
        session.release();
        held.split.blocked=true;tick(1);
        keyboard['W']=true;pad.rightTrigger=255;pad.buttons=0x1020;
        held.split.blocked=false;tick();
        check(before==race.exchanges(),"Pause time advanced the clocks");
        // Hold inputs across Resume for 5.4 seconds. A menu button or one
        // driver's throttle must never keep both cars from advancing.
        unsigned audio=0;
        for(unsigned frame=0;frame<324;++frame){
            if(frame==20)keyboard['W']=false;
            if(frame==25)keyboard['W']=true;
            audio+=unsigned(tick(1./60));
        }
        check(race.exchanges()==before+45&&audio==45,"Held controls froze both cars after Resume");
        check(race.seat(0).controls==1&&!race.seat(1).controls,"Held menu input leaked or blocked the other seat");
        pad.buttons=0;pad.rightTrigger=0;keyboard['W']=false;tick();
        pad.rightTrigger=255;tick(gameplayTickSeconds);
        check(race.seat(1).controls==1,"Trigger failed after release");
    }
}
void playback(const NativeStartupData& game,const fs::path& out,const std::vector<LinkedInputs>& rows,unsigned track,
              const std::string& name,unsigned mode) {
    LinkedFixture fixture{track};
    LinkedRace headless(*game.memory,fixture);
    auto split=std::make_unique<SplitScreenRace>(*game.memory,game.payload,fixture);
    headless.step({});headless.step({});
    split->advance(gameplayTickSeconds/2,{});
    identical(headless,split->race());
    unsigned visible[2]{},contacts=0,draws=0;
    double drawMs=0;
    for(unsigned n=2;n<rows.size();++n){
        const auto& inputs=rows[n];
        check(headless.step(inputs),"Headless race ended early");
        const auto audio=split->advance(gameplayTickSeconds,inputs);
        check(audio.size()==1,"Expected a single exchange");
        const bool impact=headless.seat(0).state.ram[0x1bb46]||headless.seat(1).state.ram[0x1bb46];
        const auto view=NativeView((n/30)%5);
        const auto begin=Clock::now();
        for(unsigned k=0;k<2;++k) {
            const auto i=mode==4?1-k:k;
            if(mode==0||(mode<3&&i+1!=mode))continue;
            const auto& pixels=split->render(i,n%2,view,n%3!=0);
            check(pixels.size()==viewWidth(view)*200,"Incorrect race canvas");
            const auto& scene=split->scene(i);
            const bool seen=scene.statistics().opponentPixels>0;
            if(seen)++visible[i];
            const auto& frame=scene.frames().back();
            check(frame.lapCounter==headless.seat(i).state.ram[0x1bb20]&&frame.opponentEnabled,"Incorrect seat HUD");
            if(track==5)check(frame.movingTrack&&frame.movingTrack->bridgePhase==headless.seat(i).frame.bridgePhase,"Stale bridge");
            if(mode==3&&(n==155||n==240||(impact&&!contacts)||(seen&&visible[i]==5)))
                scene.saveBitmap(out/(name+"-"+std::to_string(n)+"-"+std::to_string(i)+".bmp"));
            ++draws;
        }
        drawMs+=std::chrono::duration<double,std::milli>(Clock::now()-begin).count();
        contacts+=impact;
        identical(headless,split->race());
    }
    if(name=="finish")check(split->race().result()&&split->race().result()->winnerId==11,"Expected finish");
    if(name=="wreck")check(contacts==38&&visible[0]&&visible[1],"Missing linked contact or visible car");
    if(name=="bridge")check(split->race().seat(0).state.restarts==2&&split->race().result(),"Missing lift or bridge exit");
    std::cout<<name<<" mode="<<mode<<" exchanges="<<rows.size()<<" draws="<<draws
             <<" visible="<<visible[0]<<"/"<<visible[1]<<" ms per exchange drawing="<<drawMs/(rows.size()-2)<<'\n';
}
}
int main(int argc,char** argv)try {
    check(argc==5,"Expected pack, output, finish and wreck inputs");
    const auto game=startNativeGame(argv[1]);
    mixedResume(game);
    const fs::path out=argv[2];
    wideOpponent(game,out);
    const auto finish=scr::test::readLinkedInputs(argv[3],1614);
    auto audio=std::make_unique<SplitScreenRace>(*game.memory,game.payload,LinkedFixture{});
    checkAudio(*audio,finish);
    session(argv[1],out,game,finish);
    for(unsigned mode=0;mode<=4;++mode)playback(game,out,finish,0,"finish",mode);
    playback(game,out,scr::test::readLinkedInputs(argv[4],788),0,"wreck",3);
    std::vector<LinkedInputs> bridge(444);
    for(unsigned n=0;n<bridge.size();++n)bridge[n]={{{n>=160?5u:1u},{2}}};
    playback(game,out,bridge,5,"bridge",3);
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
