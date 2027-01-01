#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "lan_setup_window.h"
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
struct Window {
    const NativeMemory& fresh;
    const unsigned seat;
    LanSetup displayed;
    std::vector<std::uint32_t> pixels;

    std::mutex mutex;
    LanSetup latest;
    bool closing{};
    Command pending{};
    std::uint32_t revision{};
    std::exception_ptr error;

    Window(const NativeMemory& memory,const LanSession& session)
        :fresh(memory),seat(session.seat()),displayed(session.setup()),latest(displayed){render();}
    void render(){packNativeMenuPixels(displayed.image(fresh,seat),pixels);}
    void post(Command action){
        if(action==Command::idle||!displayed.allows(seat,action))return;
        std::lock_guard<std::mutex> lock(mutex);
        pending=action;
        revision=displayed.revision();
    }
    void run(HWND hwnd,LanSession& session){
        try{
            for(;;){
                Command action=Command::idle;
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    if(closing)break;
                    // Ignore presses made while an older revision was on screen.
                    if(revision==latest.revision()&&latest.allows(seat,pending))action=pending;
                    pending=Command::idle;
                }
                if(session.setup().started()){
                    if(!session.heartbeat())break;
                }else{
                    if(!session.stepSetup(fresh,action))break;
                    const auto& updated=session.setup();
                    if(updated.started())reportLanSetup(session);
                    std::lock_guard<std::mutex> lock(mutex);
                    if(latest.revision()!=updated.revision()||latest.ready(0)!=updated.ready(0)||
                       latest.ready(1)!=updated.ready(1)){
                        latest=updated;
                        PostMessageW(hwnd,refresh,0,0);
                    }
                }
                std::this_thread::sleep_for(33ms);
            }
            session.leave();
        }catch(...){error=std::current_exception();}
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
        else ui->post(key(ui->displayed,ui->seat,w));
        return 0;
    case refresh:
        {
            std::lock_guard<std::mutex> lock(ui->mutex);
            ui->displayed=ui->latest;
        }
        ui->render();
        InvalidateRect(hwnd,nullptr,FALSE);
        return 0;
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
void runLanSetupWindow(LanSession& session,const NativeMemory& fresh){
    Window ui(fresh,session);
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
