#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "lan_setup_window.h"
#include "platform/windows/audio_output.h"
#include "platform/windows/drive_input.h"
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
    case VK_LEFT:return Command::left;
    case VK_RIGHT:return Command::right;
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
    View displayed;
    std::vector<std::uint32_t> pixels;
    WindowsDriveInput devices;
    std::array<bool,256> keys{};
    DrivePad pad{};
    bool smooth{true},ended{};
    LanFrameTimes drawn;
    Time lastPaint{};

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
    void painted(){
        if(!displayed.race||drawn.sampled<=lastPaint)return;
        lastPaint=drawn.sampled;
        const auto now=Clock::now();
        std::lock_guard<std::mutex> lock(mutex);
        if(displayed.race!=latest.race)return;
        paints.record(drawn.sampled,now);
        if(drawn.changed!=Time{})edges.record(drawn.changed,now);
    }
    bool draw(){
        return displayed.race->draw(pixels,smooth,NativeView::Original,-1,&drawn);
    }
    void update(HWND hwnd){
        if(ended)return;
        const auto previous=displayed.race;
        {
            std::lock_guard<std::mutex> lock(mutex);
            displayed=latest;
        }
        if(previous!=displayed.race){keys.fill(false);pad={};drawn={};}
        std::wstring title=seat?L"Computer Link - P2 Guest":L"Computer Link - P1 Host";
        if(displayed.waiting){
            title+=L"   |   Waiting for connection - Esc to leave";
            keys.fill(false);
        }else if(displayed.race){
            if(displayed.pause==Pause::recovery)title+=L"   |   Link paused - P to resume";
            else if(displayed.pause==Pause::local)title+=L"   |   Paused - P to release your pause";
            else if(displayed.pause==Pause::remote)title+=L"   |   Paused - waiting for the other driver";
            else title+=L"   |   P Pause   R Retire   F Smoothing   M Audio";
            draw();
        }else if(displayed.results){
            packNativeMenuPixels(displayed.results->image(*game.memory,displayed.setup,seat),pixels);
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
        if(ended||!displayed.race||displayed.waiting)return;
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
        if(displayed.pause==Pause::running&&draw())InvalidateRect(hwnd,nullptr,FALSE);
    }
    void press(WPARAM code,bool down){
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
            if(code==VK_RETURN)vote=displayed.results->votes[seat]?LanVote::withdraw:LanVote::rematch;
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
                if(race){paints={};edges={};}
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
        const auto preset=session.confirmedFixture().drivers[seat].preset;
        {
            std::lock_guard<std::mutex> lock(mutex);
            audio->setMuted(muted);
        }
        audio->setPlaying(!pace.pending);
        publish(hwnd,session,race);
        auto pause=Pause::running;
        unsigned stalls=0;
        Samples exchanges;
        while(!session.results()){
            std::this_thread::sleep_until(pace.due);
            LanDrive input;
            LanFrameTimes times;
            bool silence;
            {
                std::lock_guard<std::mutex> lock(mutex);
                if(closing)return;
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
        audio.reset();
        const auto& score=session.results()->score;
        const auto rev=session.setup().revision();
        Samples frames,changes;
        {
            std::lock_guard<std::mutex> lock(mutex);
            frames=paints;changes=edges;
        }
        std::cout<<"timing "<<rev<<" steps "<<exchanges.count<<" missed "<<pace.missed<<" stalls "<<stalls
                 <<" exchange_ms "<<exchanges.mean()<<" "<<exchanges.maximum
                 <<" paint_ms "<<frames.count<<" "<<frames.mean()<<" "<<frames.maximum
                 <<" input_ms "<<changes.count<<" "<<changes.mean()<<" "<<changes.maximum<<std::endl;
        std::cout<<"result "<<rev<<" "<<race->race().exchanges()<<" "
                 <<unsigned(score.winnerId)<<" "<<unsigned(score.fastestId)<<" "
                 <<score.points[0]<<" "<<score.points[1]<<std::endl;
        publish(hwnd,session);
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
        else ui->press(w,true);
        return 0;
    case WM_KEYUP:ui->press(w,false);return 0;
    case WM_KILLFOCUS:
        if(ui->displayed.race){
            ui->keys.fill(false);
            std::lock_guard<std::mutex> lock(ui->mutex);
            ui->hold=true;ui->clearInput();
        }
        return 0;
    case WM_TIMER:ui->tick(hwnd);return 0;
    case refresh:ui->update(hwnd);return 0;
    case WM_PAINT:{
        PAINTSTRUCT paint{};
        const auto dc=BeginPaint(hwnd,&paint);
        RECT client{};
        GetClientRect(hwnd,&client);
        BITMAPINFO info{};
        info.bmiHeader={sizeof(BITMAPINFOHEADER),320,-200,1,32,BI_RGB};
        StretchDIBits(dc,0,0,client.right,client.bottom,0,0,320,200,ui->pixels.data(),&info,DIB_RGB_COLORS,SRCCOPY);
        EndPaint(hwnd,&paint);
        if(!ui->ended)ui->painted();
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
    if(!SetTimer(hwnd,1,16,nullptr))throw std::runtime_error("Could not start LAN presentation clock");
    ShowWindow(hwnd,SW_SHOW);
    std::thread worker(&Window::run,&ui,hwnd,std::ref(session));
    MSG message{};
    while(GetMessageW(&message,nullptr,0,0)>0){
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    {
        std::lock_guard<std::mutex> lock(ui.mutex);
        ui.closing=true;
    }
    worker.join();
    if(ui.error)std::rethrow_exception(ui.error);
}
} // namespace scr::runtime
