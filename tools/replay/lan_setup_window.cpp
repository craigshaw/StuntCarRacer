#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "lan_setup_window.h"
#include "platform/windows/audio_output.h"
#include "platform/windows/drive_input.h"
#include "session/lan_race.h"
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
enum class Pause {running,local,remote};
struct View {
    LanSetup setup;
    std::shared_ptr<LanRace> race;
    std::optional<LanResults> results;
    Pause pause{};
};
struct Window {
    const NativeStartupData& game;
    const unsigned seat;
    View displayed;
    std::vector<std::uint32_t> pixels;
    WindowsDriveInput devices;
    std::array<bool,256> keys{};
    DrivePad pad{};
    bool smooth{true};

    // The window and network worker exchange only local input and completed
    // views. Neither rendering nor socket operations run under this mutex.
    std::mutex mutex;
    View latest;
    bool closing{},muted{},hold{},retire{};
    DriveInputLatch drive;
    Command pending{};
    LanVote vote{};
    std::uint32_t revision{};
    std::exception_ptr error;

    Window(const NativeStartupData& data,const LanSession& session)
        :game(data),seat(session.seat()),displayed{session.setup(),{},{}},latest(displayed){
        packNativeMenuPixels(displayed.setup.image(*game.memory,seat),pixels);
    }
    void update(HWND hwnd){
        const auto previous=displayed.race;
        {
            std::lock_guard<std::mutex> lock(mutex);
            displayed=latest;
        }
        if(previous!=displayed.race){keys.fill(false);pad={};}
        std::wstring title=seat?L"Computer Link - P2 Guest":L"Computer Link - P1 Host";
        if(displayed.race){
            if(displayed.pause==Pause::local)title+=L"   |   Paused - P to release your pause";
            else if(displayed.pause==Pause::remote)title+=L"   |   Paused - waiting for the other driver";
            else title+=L"   |   P Pause   R Retire   F Smoothing   M Audio";
            displayed.race->draw(pixels,smooth);
        }else if(displayed.results){
            packNativeMenuPixels(displayed.results->image(*game.memory,displayed.setup,seat),pixels);
        }else packNativeMenuPixels(displayed.setup.image(*game.memory,seat),pixels);
        SetWindowTextW(hwnd,title.c_str());
        InvalidateRect(hwnd,nullptr,FALSE);
    }
    void sample(){
        const auto preset=displayed.setup.menu().fixture().drivers[seat].preset;
        const auto mask=mapBoundDriveControls(keys,pad,defaultBindings(preset));
        std::lock_guard<std::mutex> lock(mutex);
        if(!hold&&displayed.race==latest.race)drive.sample(mask);
    }
    void tick(HWND hwnd){
        if(!displayed.race)return;
        const auto polled=devices.poll();
        pad=polled.pad;
        if(polled.disconnected||polled.pausePressed||polled.resetPressed){
            std::lock_guard<std::mutex> lock(mutex);
            if(polled.disconnected||polled.pausePressed){
                hold=polled.disconnected||!hold;drive.clear();
            }
            if(polled.resetPressed)retire=true;
        }
        sample();
        if(displayed.pause==Pause::running&&displayed.race->draw(pixels,smooth))InvalidateRect(hwnd,nullptr,FALSE);
    }
    void press(WPARAM code,bool down){
        if(displayed.race){
            if(code<keys.size())keys[code]=down;
            sample();
            if(!down)return;
            std::lock_guard<std::mutex> lock(mutex);
            if(code=='R')retire=true;
            if(code=='M')muted=!muted;
            if(code=='F')smooth=!smooth;
            if(code=='P'){hold=!hold;drive.clear();}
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
    void publish(HWND hwnd,const LanSession& session,std::shared_ptr<LanRace> race={},Pause pause=Pause::running){
        {
            std::lock_guard<std::mutex> lock(mutex);
            if(latest.race!=race){
                hold=retire=false;
                drive.clear();
                pending=Command::idle;vote=LanVote::idle;
            }
            latest={session.setup(),std::move(race),session.results(),pause};
        }
        PostMessageW(hwnd,refresh,0,0);
    }
    void play(HWND hwnd,LanSession& session){
        using Clock=std::chrono::steady_clock;
        auto race=std::make_shared<LanRace>(game,session);
        // Match Split Screen's initial two placement exchanges and audio seed.
        race->advance(session,{});
        race->advance(session,{});
        WindowsAudioOutput audio(race->audioSeed());
        const auto preset=session.confirmedFixture().drivers[seat].preset;
        {
            std::lock_guard<std::mutex> lock(mutex);
            audio.setMuted(muted);
        }
        audio.setPlaying(true);
        publish(hwnd,session,race);
        auto pause=Pause::running;
        auto due=Clock::now()+120ms;
        while(!session.results()){
            std::this_thread::sleep_until(due);
            LanDrive input;
            bool silence;
            {
                std::lock_guard<std::mutex> lock(mutex);
                if(closing)return;
                input={drive.consume(preset),retire,hold};
                retire=false;
                silence=muted;
            }
            audio.setMuted(silence);
            const bool advanced=race->advance(session,input);
            if(advanced)audio.submit(race->audioFrame());
            const auto next=advanced?Pause::running:input.hold?Pause::local:Pause::remote;
            if(pause!=next){
                if(advanced||pause==Pause::running)audio.setPlaying(advanced);
                pause=next;
                publish(hwnd,session,race,pause);
            }
            due+=120ms;
            // Never catch up a stalled connection with a burst of physics.
            if(due<Clock::now())due=Clock::now()+120ms;
        }
        audio.setPlaying(false);
        const auto& score=session.results()->score;
        std::cout<<"result "<<session.setup().revision()<<" "<<race->race().exchanges()<<" "
                 <<unsigned(score.winnerId)<<" "<<unsigned(score.fastestId)<<" "
                 <<score.points[0]<<" "<<score.points[1]<<std::endl;
        publish(hwnd,session);
    }
    void run(HWND hwnd,LanSession& session){
        try{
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
                if(session.results()){
                    const auto old=session.results()->votes;
                    session.stepResults(choice);
                    if(!session.results()||session.results()->votes!=old)publish(hwnd,session);
                }else if(!session.setup().started()){
                    if(!session.stepSetup(*game.memory,action))break;
                    const auto& updated=session.setup();
                    if(latest.setup.revision()!=updated.revision()||latest.setup.ready(0)!=updated.ready(0)||
                       latest.setup.ready(1)!=updated.ready(1))publish(hwnd,session);
                }
                if(session.setup().started()&&!session.results()){
                    reportLanSetup(session);
                    play(hwnd,session);
                }
                std::this_thread::sleep_for(33ms);
            }
            session.leave();
        }catch(const LanDeparture&){std::cout<<"Peer left."<<std::endl;}
        catch(...){error=std::current_exception();}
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
        std::lock_guard<std::mutex> lock(ui->mutex);
        ui->closing=true;
        return 0;
    }
    case WM_KEYDOWN:
        if(l&(1L<<30))return 0; // Require release before a new Ready press.
        if(w==VK_ESCAPE)PostMessageW(hwnd,WM_CLOSE,0,0);
        else ui->press(w,true);
        return 0;
    case WM_KEYUP:ui->press(w,false);return 0;
    case WM_KILLFOCUS:
        if(ui->displayed.race){
            ui->keys.fill(false);
            std::lock_guard<std::mutex> lock(ui->mutex);
            ui->hold=true;ui->drive.clear();ui->retire=false;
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
        return 0;
    }
    case finished:DestroyWindow(hwnd);return 0;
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
