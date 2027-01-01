#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "lan_setup_window.h"
#include "platform/windows/audio_output.h"
#include "platform/windows/drive_input.h"
#include "platform/windows/game_display.h"
#include "session/lan_race.h"
#include <algorithm>
#include <iostream>
#include <mutex>
#include <thread>

namespace scr::runtime {
namespace {
using namespace std::chrono_literals;
constexpr UINT refresh=WM_APP+1,finished=WM_APP+2;
using Command=LanCommand;

Command key(const LanSetup& setup,unsigned seat,WPARAM code){
    switch(code){
    case VK_UP:return Command::up;
    case VK_DOWN:return Command::down;
    case VK_LEFT:return setup.reviewing()?Command::preset:Command::left;
    case VK_RIGHT:return setup.reviewing()?Command::preset:Command::right;
    case VK_BACK:return Command::back;
    case 'C':return Command::preset;
    case VK_RETURN:
        if(setup.reviewing())return setup.ready(seat)?Command::withdraw:Command::ready;
        return Command::select;
    default:return Command::idle;
    }
}
enum class Pause {running,local,remote,recovery};
using Time=LanPacing::Time;
using Clock=LanPacing::Clock;
struct Cancelled {};
// Use the player's presentation cadence. A 16 ms WM_TIMER can slip to
// two scheduler ticks. Never catch up a late paint with a burst of frames.
struct PresentationClock {
    HANDLE timer=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                        TIMER_MODIFY_STATE|SYNCHRONIZE);
    Time next=Clock::now();
    PresentationClock(){
        if(!timer)timer=CreateWaitableTimerW(nullptr,FALSE,nullptr);
        if(!timer)throw std::runtime_error("Cannot create LAN presentation timer");
    }
    PresentationClock(const PresentationClock&)=delete;
    PresentationClock& operator=(const PresentationClock&)=delete;
    ~PresentationClock(){CloseHandle(timer);}
    void arm(){
        const auto period=std::chrono::duration_cast<Clock::duration>(1s)/60;
        const auto now=Clock::now();
        next+=period;
        if(next<=now)next=now+period;
        LARGE_INTEGER due{};
        due.QuadPart=-std::max<LONGLONG>(1,std::chrono::duration_cast<std::chrono::nanoseconds>(next-now).count()/100);
        if(!SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE))
            throw std::runtime_error("Cannot arm LAN presentation timer");
    }
};
struct View {
    LanSetup setup;
    std::shared_ptr<LanRace> race;
    std::optional<LanResults> results;
    Pause pause{};
    bool waiting{};
};
struct Samples {
    unsigned count{},maximum{};
    std::uint64_t total{};
    void record(Time from,Time to){
        const auto ms=unsigned(std::chrono::duration_cast<std::chrono::milliseconds>(to-from).count());
        ++count;
        total+=ms;
        maximum=std::max(maximum,ms);
    }
    unsigned mean()const{return count?unsigned(total/count):0;}
};
struct Window {
    const NativeStartupData& game;
    const unsigned seat;
    unsigned resultChoice{raceAgainRow};
    View displayed;
    std::vector<std::uint32_t> pixels;
    WindowsGameDisplay display;
    WindowsBackBuffer buffer;
    HMONITOR monitor{};
    std::exception_ptr displayError;
    WindowsDriveInput devices;
    std::array<bool,256> keys{};
    DrivePad pad{};
    bool smooth{true},ended{};
    LanFrameTimes drawn;
    Time lastPaint{},lastTick{};

    // Only the worker touches the socket, audio device and operation clock.
    std::unique_ptr<WindowsAudioOutput> audio;
    Time started{};
    std::exception_ptr error;
    std::string notice;

    // The window and network worker exchange local input, timings and
    // completed views. No rendering or socket operations under this mutex.
    std::mutex mutex;
    View latest;
    bool closing{},muted{},hold{},retire{};
    DriveInputLatch drive;
    Time changed{};
    Samples paints,edges;
    Samples cadence;
    unsigned lateFrames{};
    Command pending{};
    LanVote vote{};
    std::uint32_t revision{};

    Window(const NativeStartupData& data,const LanSession& session)
        :game(data),seat(session.seat()),displayed{session.setup(),{},{}},latest(displayed){
        packNativeMenuPixels(displayed.setup.image(*game.memory,seat),pixels);
    }
    void clearInput(){
        drive.clear();
        changed={};
        retire=false;
    }
    void paint(HWND hwnd,HDC target){
        RECT client{};
        GetClientRect(hwnd,&client);
        if(client.right<=0||client.bottom<=0||!target)return;
        NativeDisplayPreferences prefs;
        prefs.scaling=NativeScaling::Fit;
        // Only the completed, scaled 4:3 image reaches the window DC.
        buffer.paint(target,client.right,client.bottom,[&](HDC dc){
            display.paint(dc,client.right,client.bottom,pixels,prefs);
        });
    }
    void painted(){
        if(!displayed.race||drawn.sampled<=lastPaint)return;
        lastPaint=drawn.sampled;
        const auto now=Clock::now();
        std::lock_guard<std::mutex> lock(mutex);
        if(displayed.race!=latest.race)return;
        paints.record(drawn.sampled,now);
        if(drawn.changed!=Time{})edges.record(drawn.changed,now);
    }
    void draw(){
        // If the next state is awaiting confirmation, present the same
        // complete pixels and timestamp again on this refresh.
        displayed.race->draw(pixels,smooth,NativeView::Original,-1,&drawn);
    }
    void update(HWND hwnd){
        if(ended)return;
        const auto previous=displayed.race;
        {
            std::lock_guard<std::mutex> lock(mutex);
            displayed=latest;
        }
        if(!displayed.results)resultChoice=raceAgainRow;
        if(previous!=displayed.race){keys.fill(false);pad={};drawn={};lastTick={};}
        std::wstring title=seat?L"Computer Link - P2 Guest":L"Computer Link - P1 Host";
        if(displayed.waiting){
            title+=L"   |   Waiting for connection - Esc to leave";
            keys.fill(false);
        }else if(displayed.race){
            if(displayed.pause==Pause::recovery)title+=L"   |   Link paused - P to resume";
            else if(displayed.pause==Pause::local)title+=L"   |   Paused - P to release your pause";
            else if(displayed.pause==Pause::remote)title+=L"   |   Paused - waiting for the other driver";
            else{
                title+=L"   |   P Pause   R Retire   F Smoothing ";
                title+=smooth?L"on":L"off";
                title+=L"   M Audio";
            }
            draw();
        }else if(displayed.results){
            packNativeMenuPixels(displayed.results->image(*game.memory,displayed.setup,seat,resultChoice),pixels);
        }else packNativeMenuPixels(displayed.setup.image(*game.memory,seat),pixels);
        SetWindowTextW(hwnd,title.c_str());
        InvalidateRect(hwnd,nullptr,FALSE);
    }
    void finish(HWND hwnd){
        {
            std::lock_guard<std::mutex> lock(mutex);
            ended=!closing&&!notice.empty();
            displayed=latest;
        }
        if(!ended){DestroyWindow(hwnd);return;}
        const std::string detail=displayed.results?"Race already confirmed\nRematch unavailable":
            displayed.setup.started()?"Race abandoned\nNo points awarded":"Setup cancelled";
        packNativeMenuPixels(makeNativeChoiceImage(*game.memory,notice,{"Close"},0,
            detail+"\nEnter or Esc to close","",false),pixels);
        SetWindowTextW(hwnd,(L"Computer Link - "+std::wstring(notice.begin(),notice.end())).c_str());
        InvalidateRect(hwnd,nullptr,FALSE);
    }
    void sample(){
        const auto preset=displayed.setup.menu().fixture().drivers[seat].preset;
        const auto mask=mapBoundDriveControls(keys,pad,defaultBindings(preset));
        std::lock_guard<std::mutex> lock(mutex);
        if(hold||latest.waiting||displayed.race!=latest.race)return;
        if(mask!=drive.held()&&changed==Time{})changed=Clock::now();
        drive.sample(mask);
    }
    void tick(HWND hwnd){
        if(ended||!displayed.race||displayed.waiting){lastTick={};return;}
        const auto polled=devices.poll();
        pad=polled.pad;
        if(polled.disconnected||polled.pausePressed||polled.resetPressed){
            std::lock_guard<std::mutex> lock(mutex);
            if(polled.disconnected||polled.pausePressed){
                hold=polled.disconnected||!hold;clearInput();
            }
            if(polled.resetPressed&&!hold&&displayed.pause==Pause::running)retire=true;
        }
        sample();
        if(displayed.pause!=Pause::running||IsIconic(hwnd)){lastTick={};return;}
        const auto now=Clock::now();
        {
            std::lock_guard<std::mutex> lock(mutex);
            if(lastTick!=Time{}&&latest.race==displayed.race){
                cadence.record(lastTick,now);
                if(now-lastTick>25ms)++lateFrames;
            }
        }
        lastTick=now;
        draw();
        InvalidateRect(hwnd,nullptr,FALSE);
        UpdateWindow(hwnd);
    }
    void press(HWND hwnd,WPARAM code,bool down){
        if(ended||displayed.waiting)return;
        if(displayed.race){
            if(code<keys.size())keys[code]=down;
            sample();
            if(!down)return;
            std::lock_guard<std::mutex> lock(mutex);
            if(code=='R'&&!hold&&displayed.pause==Pause::running)retire=true;
            if(code=='M')muted=!muted;
            if(code=='F')smooth=!smooth;
            if(code=='P'){hold=!hold;clearInput();}
            return;
        }
        if(!down)return;
        std::lock_guard<std::mutex> lock(mutex);
        revision=displayed.setup.revision();
        if(displayed.results){
            NativeMenuInput pulse;
            if(code==VK_UP||code=='3')pulse.controls=1;
            if(code==VK_DOWN||code=='4')pulse.controls=2;
            if(code==VK_RETURN)pulse.controls=16;
            const auto action=updateResultMenu(resultChoice,pulse);
            if(action==ResultAction::End)PostMessageW(hwnd,WM_CLOSE,0,0);
            if(action==ResultAction::Again)vote=displayed.results->votes[seat]?LanVote::withdraw:LanVote::rematch;
            if(code==VK_BACK&&!seat)vote=LanVote::edit;
        }else{
            const auto action=key(displayed.setup,seat,code);
            if(action!=Command::idle&&displayed.setup.allows(seat,action))pending=action;
        }
    }
    void waiting(HWND hwnd){
        {
            std::lock_guard<std::mutex> lock(mutex);
            if(closing)throw Cancelled{};
            if(latest.waiting||Clock::now()-started<LanPacing::stall)return;
            latest.waiting=true;
            clearInput();
            pending=Command::idle;vote=LanVote::idle;
        }
        if(audio)audio->setPlaying(false);
        PostMessageW(hwnd,refresh,0,0);
    }
    void publish(HWND hwnd,const LanSession& session,std::shared_ptr<LanRace> race={},Pause pause=Pause::running){
        {
            std::lock_guard<std::mutex> lock(mutex);
            if(latest.race!=race){
                hold=false;
                clearInput();
                pending=Command::idle;vote=LanVote::idle;
                if(race){paints={};edges={};cadence={};lateFrames=0;}
            }
            if(pause==Pause::recovery){hold=true;clearInput();}
            latest={session.setup(),std::move(race),session.results(),pause};
        }
        PostMessageW(hwnd,refresh,0,0);
    }
    void play(HWND hwnd,LanSession& session){
        auto race=std::make_shared<LanRace>(game,session);
        started=Clock::now();
        race->advance(session,{});
        race->advance(session,{});
        LanPacing pace{Clock::now()+LanPacing::tick};
        pace.pending=Clock::now()-started>=LanPacing::stall;
        audio=std::make_unique<WindowsAudioOutput>(race->audioSeed());
        {
            std::lock_guard<std::mutex> lock(mutex);
            audio->setMuted(muted);
        }
        audio->setPlaying(!pace.pending);
        publish(hwnd,session,race);
        unsigned stalls=0;
        Samples exchanges;
        const auto rev=session.setup().revision();
        try{
            driveRace(hwnd,session,race,pace,stalls,exchanges);
        }catch(...){
            reportTiming(rev,false,pace,stalls,exchanges);
            throw;
        }
        audio.reset();
        reportTiming(rev,bool(session.results()),pace,stalls,exchanges);
        if(!session.results())return;
        const auto& score=session.results()->score;
        std::cout<<"result "<<rev<<" "<<race->race().exchanges()<<" "
                 <<unsigned(score.winnerId)<<" "<<unsigned(score.fastestId)<<" "
                 <<score.points[0]<<" "<<score.points[1]<<std::endl;
        publish(hwnd,session);
    }
    void driveRace(HWND hwnd,LanSession& session,const std::shared_ptr<LanRace>& race,
                   LanPacing& pace,unsigned& stalls,Samples& exchanges){
        const auto preset=session.confirmedFixture().drivers[seat].preset;
        auto pause=Pause::running;
        while(!session.results()){
            std::this_thread::sleep_until(pace.due);
            LanDrive input;
            LanFrameTimes times;
            bool silence;
            {
                std::lock_guard<std::mutex> lock(mutex);
                if(closing)break;
                started=Clock::now();
                times={started,changed};
                changed={};
                input={drive.consume(preset),retire,hold,pace.requestPause(started)};
                retire=false;
                silence=muted;
            }
            audio->setMuted(silence);
            const bool advanced=race->advance(session,input,times);
            const auto now=Clock::now();
            pace.complete(now);
            if(advanced){
                exchanges.record(started,now);
                audio->submit(race->audioFrame());
            }
            // A slow exchange can finish once. Before any fresh controls
            // are used, the next ordered poll installs a hold on both PCs.
            if(pace.pending&&!session.results()){
                waiting(hwnd);
                continue;
            }
            if(race->linkPause())++stalls;
            const auto next=advanced?Pause::running:race->linkPause()?Pause::recovery:
                input.hold?(pause==Pause::recovery?pause:Pause::local):Pause::remote;
            if(pause!=next||latest.waiting||race->linkPause()){
                audio->setPlaying(advanced);
                pause=next;
                publish(hwnd,session,race,pause);
            }
        }
    }
    void reportTiming(unsigned rev,bool complete,const LanPacing& pace,unsigned stalls,const Samples& exchanges){
        Samples frames,changes,intervals;
        unsigned late;
        {
            std::lock_guard<std::mutex> lock(mutex);
            frames=paints;changes=edges;intervals=cadence;late=lateFrames;
        }
        std::cout<<(complete?"timing ":"partial ")<<rev<<" steps "<<exchanges.count<<" missed "<<pace.missed<<" stalls "<<stalls
                 <<" exchange_ms "<<exchanges.mean()<<" "<<exchanges.maximum
                 <<" paint_ms "<<frames.count<<" "<<frames.mean()<<" "<<frames.maximum
                 <<" input_ms "<<changes.count<<" "<<changes.mean()<<" "<<changes.maximum
                 <<" refresh_ms "<<intervals.count<<" "<<intervals.mean()<<" "<<intervals.maximum
                 <<" over_25ms "<<late<<std::endl;
    }
    void run(HWND hwnd,LanSession& session){
        std::string message;
        try{
            session.onWait([&]{waiting(hwnd);});
            for(;;){
                Command action=Command::idle;
                LanVote choice=LanVote::idle;
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    if(closing)break;
                    if(revision==session.setup().revision()){
                        if(session.setup().allows(seat,pending))action=pending;
                        choice=vote;
                    }
                    pending=Command::idle;vote=LanVote::idle;
                }
                started=Clock::now();
                if(session.results()){
                    const auto old=session.results()->votes;
                    session.stepResults(choice);
                    if(latest.waiting||!session.results()||session.results()->votes!=old)publish(hwnd,session);
                }else if(!session.setup().started()){
                    if(!session.stepSetup(*game.memory,action))break;
                    const auto& updated=session.setup();
                    if(latest.waiting||latest.setup.revision()!=updated.revision()||latest.setup.ready(0)!=updated.ready(0)||
                       latest.setup.ready(1)!=updated.ready(1))publish(hwnd,session);
                }
                if(session.setup().started()&&!session.results()){
                    reportLanSetup(session);
                    play(hwnd,session);
                }
                std::this_thread::sleep_for(33ms);
            }
            session.leave();
        }catch(const Cancelled&){}
        catch(const LanDeparture&){message="Peer left";std::cout<<"Peer left."<<std::endl;}
        catch(const LanDisagreement&){message="Out of sync";error=std::current_exception();}
        catch(...){message="Connection lost";error=std::current_exception();}
        audio.reset();
        {
            std::lock_guard<std::mutex> lock(mutex);
            notice=std::move(message);
        }
        PostMessageW(hwnd,finished,0,0);
    }
};
LRESULT CALLBACK procedure(HWND hwnd,UINT message,WPARAM w,LPARAM l){
    if(message==WM_NCCREATE){
        const auto create=reinterpret_cast<CREATESTRUCTW*>(l);
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto* ui=reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if(!ui)return DefWindowProcW(hwnd,message,w,l);
    switch(message){
    case WM_CLOSE:{
        if(ui->ended){DestroyWindow(hwnd);return 0;}
        std::lock_guard<std::mutex> lock(ui->mutex);
        ui->closing=true;
        return 0;
    }
    case WM_KEYDOWN:
        if(l&(1L<<30))return 0; // Require release before a new Ready press.
        if(w==VK_ESCAPE||(ui->ended&&w==VK_RETURN))PostMessageW(hwnd,WM_CLOSE,0,0);
        else{
            ui->press(hwnd,w,true);
            if((w=='F'&&ui->displayed.race)||ui->displayed.results)ui->update(hwnd);
        }
        return 0;
    case WM_KEYUP:ui->press(hwnd,w,false);return 0;
    case WM_KILLFOCUS:
        if(ui->displayed.race){
            ui->keys.fill(false);
            std::lock_guard<std::mutex> lock(ui->mutex);
            ui->hold=true;ui->clearInput();
        }
        return 0;
    case WM_ERASEBKGND:return 1;
    case WM_MOVE:{
        const auto monitor=MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST);
        if(monitor!=ui->monitor){ui->monitor=monitor;ui->buffer.reset();}
        return 0;
    }
    case WM_DISPLAYCHANGE:ui->buffer.reset();InvalidateRect(hwnd,nullptr,FALSE);return 0;
    case refresh:ui->update(hwnd);return 0;
    case WM_PAINT:{
        PAINTSTRUCT paint{};
        const auto dc=BeginPaint(hwnd,&paint);
        try{ui->paint(hwnd,dc);}
        catch(...){ui->displayError=std::current_exception();PostMessageW(hwnd,WM_CLOSE,0,0);}
        EndPaint(hwnd,&paint);
        if(!ui->ended&&!ui->displayError)ui->painted();
        return 0;
    }
    case finished:ui->finish(hwnd);return 0;
    case WM_DESTROY:PostQuitMessage(0);return 0;
    default:return DefWindowProcW(hwnd,message,w,l);
    }
}
} // namespace

void reportLanSetup(const LanSession& session){
    const auto& fixture=session.confirmedFixture();
    std::cout<<"confirmed "<<session.setup().revision()<<" "<<fixture.track<<" "
             <<fixture.superLeague<<" "<<session.setup().name(0)<<" / "<<session.setup().name(1)<<std::endl;
}
void runLanSetupWindow(LanSession& session,const NativeStartupData& game){
    PresentationClock clock;
    Window ui(game,session);
    WNDCLASSW wc{};
    wc.lpfnWndProc=procedure;
    wc.hInstance=GetModuleHandleW(nullptr);
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    wc.lpszClassName=L"ScrLanSetup";
    if(!RegisterClassW(&wc))throw std::runtime_error("Could not register LAN setup window");
    constexpr DWORD style=WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX;
    RECT area{0,0,800,600};
    AdjustWindowRect(&area,style,FALSE);
    const auto title=ui.seat?L"Computer Link - P2 Guest":L"Computer Link - P1 Host";
    const auto hwnd=CreateWindowW(wc.lpszClassName,title,style,CW_USEDEFAULT,CW_USEDEFAULT,
        area.right-area.left,area.bottom-area.top,nullptr,nullptr,wc.hInstance,&ui);
    if(!hwnd)throw std::runtime_error("Could not create LAN setup window");
    ShowWindow(hwnd,SW_SHOW);
    std::thread worker(&Window::run,&ui,hwnd,std::ref(session));
    try{
        clock.arm();
        bool done=false;
        while(!done){
            const auto wake=MsgWaitForMultipleObjectsEx(1,&clock.timer,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
            if(wake==WAIT_FAILED)throw std::runtime_error("LAN presentation wait failed");
            MSG message{};
            while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){
                if(message.message==WM_QUIT){done=true;break;}
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            if(!done&&wake==WAIT_OBJECT_0){
                ui.tick(hwnd);
                clock.arm();
            }
        }
    }catch(...){ui.displayError=std::current_exception();}
    {
        std::lock_guard<std::mutex> lock(ui.mutex);
        ui.closing=true;
    }
    worker.join();
    if(ui.displayError)std::rethrow_exception(ui.displayError);
    if(ui.error)std::rethrow_exception(ui.error);
}
} // namespace scr::runtime
