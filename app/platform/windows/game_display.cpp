#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "platform/windows/game_display.h"
#include "presentation/camera_view.h"
#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace scr::runtime {
WindowsBackBuffer::PaintState::PaintState(HDC dc):dc_(dc),saved_(SaveDC(dc)){
    if(!saved_)throw std::runtime_error("Cannot save native game paint state");
}
WindowsBackBuffer::PaintState::~PaintState(){RestoreDC(dc_,saved_);}

WindowsBackBuffer::~WindowsBackBuffer(){reset();}
void WindowsBackBuffer::reset() noexcept{
    if(stockBitmap_)SelectObject(dc_,stockBitmap_);
    if(dc_)DeleteDC(dc_);
    if(bitmap_)DeleteObject(bitmap_);
    dc_=nullptr;
    bitmap_=nullptr;
    stockBitmap_=nullptr;
    width_=height_=0;
}
HDC WindowsBackBuffer::acquire(HDC target,int width,int height){
    if(dc_&&width_==width&&height_==height)return dc_;
    if(width<=0||height<=0)throw std::invalid_argument("Invalid native game presentation size");
    reset();
    dc_=CreateCompatibleDC(target);
    if(dc_)bitmap_=CreateCompatibleBitmap(target,width,height);
    const auto previous=bitmap_?SelectObject(dc_,bitmap_):nullptr;
    if(!previous||previous==HGDI_ERROR){
        reset();
        throw std::runtime_error("Cannot allocate native game presentation buffer");
    }
    stockBitmap_=previous;
    width_=width;
    height_=height;
    return dc_;
}
void WindowsBackBuffer::present(HDC target) const{
    // Background, letterboxing and game pixels become visible together.
    if(!BitBlt(target,0,0,width_,height_,dc_,0,0,SRCCOPY))
        throw std::runtime_error("Cannot present the native game frame");
}

WindowsGameDisplay::WindowsGameDisplay(){Gdiplus::GdiplusStartupInput input;if(Gdiplus::GdiplusStartup(&token_,&input,nullptr)!=Gdiplus::Ok)throw std::runtime_error("Cannot initialise display filtering");}
WindowsGameDisplay::~WindowsGameDisplay(){Gdiplus::GdiplusShutdown(token_);}
void WindowsGameDisplay::fullscreen(HWND window,bool enabled){
    if(enabled==fullscreen_)return;
    if(enabled){
        windowStyle_=GetWindowLongPtrW(window,GWL_STYLE);placement_.length=sizeof(placement_);
        if(!GetWindowPlacement(window,&placement_))throw std::runtime_error("Cannot save window placement");
        SetWindowLongPtrW(window,GWL_STYLE,windowStyle_&~WS_OVERLAPPEDWINDOW);fullscreen_=true;monitorChanged(window);
    }else{
        fullscreen_=false;SetWindowLongPtrW(window,GWL_STYLE,windowStyle_);
        SetWindowPlacement(window,&placement_);
        SetWindowPos(window,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOOWNERZORDER|SWP_FRAMECHANGED);
    }
}
void WindowsGameDisplay::monitorChanged(HWND window){
    if(!fullscreen_)return;
    MONITORINFO monitor{sizeof(MONITORINFO)};
    if(!GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&monitor))throw std::runtime_error("Cannot find fullscreen monitor");
    const auto& r=monitor.rcMonitor;
    if(!SetWindowPos(window,HWND_TOP,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_NOOWNERZORDER|SWP_FRAMECHANGED))throw std::runtime_error("Cannot enter fullscreen");
}
void WindowsGameDisplay::apply(HWND window,const NativeDisplayPreferences& preferences,bool forceWindowScale){
    const bool resized=forceWindowScale||!windowedPreferencesApplied_||
        preferences.scaling!=windowedPreferences_.scaling||preferences.integerScale!=windowedPreferences_.integerScale||preferences.view!=windowedPreferences_.view;
    fullscreen(window,preferences.fullscreen);
    if(forceWindowScale&&fullscreen_)monitorChanged(window);
    if(resized&&!fullscreen_&&preferences.scaling==NativeScaling::Integer&&preferences.integerScale){
        MONITORINFO monitor{sizeof(MONITORINFO)};
        if(!GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&monitor))throw std::runtime_error("Cannot find window work area");
        RECT client{};GetClientRect(window,&client);
        const auto scaledWidth=[&](unsigned scale){return displayWidthAtScale(preferences.view,scale,client.right,client.bottom);};
        const int sourceWidth=scaledWidth(1);
        RECT extent{0,0,sourceWidth,originalDisplayHeight};
        AdjustWindowRectExForDpi(&extent,DWORD(GetWindowLongPtrW(window,GWL_STYLE)),FALSE,DWORD(GetWindowLongPtrW(window,GWL_EXSTYLE)),GetDpiForWindow(window));
        const int borderWidth=extent.right-extent.left-sourceWidth,borderHeight=extent.bottom-extent.top-originalDisplayHeight;
        const auto& work=monitor.rcWork;
        // Keep the current client proportions for Auto even when the monitor's
        // work area is a different shape.
        int scale=int(preferences.integerScale);
        while(scale>1&&(scaledWidth(scale)+borderWidth>work.right-work.left||
            originalDisplayHeight*scale+borderHeight>work.bottom-work.top))--scale;
        const int width=scaledWidth(scale)+borderWidth,height=originalDisplayHeight*scale+borderHeight;
        if(IsZoomed(window))ShowWindow(window,SW_RESTORE);
        RECT current{};GetWindowRect(window,&current);
        const int x=std::clamp(int(current.left),int(work.left),std::max(int(work.left),int(work.right)-width));
        const int y=std::clamp(int(current.top),int(work.top),std::max(int(work.top),int(work.bottom)-height));
        if(!SetWindowPos(window,nullptr,x,y,width,height,SWP_NOZORDER|SWP_NOACTIVATE))throw std::runtime_error("Cannot resize integer-scaled game window");
    }
    if(!fullscreen_){windowedPreferences_=preferences;windowedPreferencesApplied_=true;}
}
void WindowsGameDisplay::beginSettings(HWND window){
    settingsFullscreen_=fullscreen_;settingsWindowedPlacement_=placement_;
    if(!GetWindowPlacement(window,&settingsPlacement_))throw std::runtime_error("Cannot save settings window placement");
}
void WindowsGameDisplay::endSettings(HWND window,bool applied){
    if(applied)return;
    placement_=settingsWindowedPlacement_;
    if(!settingsFullscreen_&&!SetWindowPlacement(window,&settingsPlacement_))throw std::runtime_error("Cannot restore settings window placement");
}
void WindowsGameDisplay::filter(const std::vector<std::uint32_t>& pixels,int width,int height,unsigned sourceWidth){
    const bool resized=filterWidth_!=sourceWidth||columns_.size()!=std::size_t(width)||rows_.size()!=std::size_t(height);
    if(!resized&&filterSource_==pixels)return;
    if(resized){
        const auto axis=[](unsigned source,unsigned target){
            std::vector<Sample> samples;samples.reserve(target);
            for(unsigned n=0;n<target;++n){
                const double coordinate=(double(n)+0.5)*source/target-0.5;const int first=int(std::floor(coordinate));
                samples.push_back({unsigned(std::clamp(first,0,int(source)-1)),unsigned(std::clamp(first+1,0,int(source)-1)),unsigned(std::lround((coordinate-first)*256))});
            }
            return samples;
        };
        filterWidth_=sourceWidth;columns_=axis(sourceWidth,unsigned(width));rows_=axis(200,unsigned(height));
        horizontal_.resize(std::size_t(width)*200);filtered_.resize(std::size_t(width)*height);
    }
    // Separable, fixed-point bilinear filtering. Packed channel arithmetic
    // keeps the full-resolution pass inexpensive; edge samples clamp to the
    // source image so letterboxing never bleeds into the picture.
    const auto blend=[](std::uint32_t a,std::uint32_t b,unsigned weight){
        const auto inverse=256-weight;
        return ((((a&0xff00ff)*inverse+(b&0xff00ff)*weight)>>8)&0xff00ff)|
            ((((a&0x00ff00)*inverse+(b&0x00ff00)*weight)>>8)&0x00ff00);
    };
    for(unsigned y=0;y<200;++y)for(int x=0;x<width;++x){const auto& sample=columns_[x];horizontal_[y*width+x]=blend(pixels[y*sourceWidth+sample.first],pixels[y*sourceWidth+sample.second],sample.weight);}
    for(int y=0;y<height;++y){const auto& sample=rows_[y];const auto* first=horizontal_.data()+sample.first*width;const auto* second=horizontal_.data()+sample.second*width;
        auto* target=filtered_.data()+y*width;for(int x=0;x<width;++x)target[x]=blend(first[x],second[x],sample.weight);
    }
    filterSource_=pixels;
}
void WindowsGameDisplay::paint(HDC dc,int width,int height,const std::vector<std::uint32_t>& pixels,const NativeDisplayPreferences& preferences){
    if(!isRaceCanvasSize(pixels.size()))throw std::invalid_argument("Invalid native display canvas");
    const int sourceWidth=int(pixels.size()/200);
    RECT client{0,0,width,height};FillRect(dc,&client,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
    const auto fit=displayRectangle(width,height,preferences,sourceWidth);
    if(fit.width<=0||fit.height<=0)return;
    const auto canvas=displayCanvas(fit,sourceWidth,preferences);
    const auto saved=SaveDC(dc);IntersectClipRect(dc,fit.x,fit.y,fit.x+fit.width,fit.y+fit.height);
    const bool smooth=preferences.scaling!=NativeScaling::Integer&&preferences.filtering==NativeFiltering::Bilinear;
    if(smooth)filter(pixels,canvas.width,canvas.height,unsigned(sourceWidth));
    {
        BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=sourceWidth;
        info.bmiHeader.biHeight=-200;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
        if(smooth){info.bmiHeader.biWidth=canvas.width;info.bmiHeader.biHeight=-canvas.height;}
        SetStretchBltMode(dc,COLORONCOLOR);
        const auto drawn=StretchDIBits(dc,canvas.x,canvas.y,canvas.width,canvas.height,0,0,smooth?canvas.width:sourceWidth,smooth?canvas.height:200,
            smooth?filtered_.data():pixels.data(),&info,DIB_RGB_COLORS,SRCCOPY);
        RestoreDC(dc,saved);
        if(drawn==GDI_ERROR||!drawn)throw std::runtime_error("Cannot scale native game image");
    }
}
void WindowsGameDisplay::paintSplit(HDC dc,int width,int height,
        const std::array<const std::vector<std::uint32_t>*,2>& frames,const NativeDisplayPreferences& prefs){
    const auto views=splitViewports(width,height);
    for(unsigned i=0;i<2;++i){
        const auto& r=views[i];
        if(!r.width||!r.height)continue;
        const auto saved=SaveDC(dc);
        SetViewportOrgEx(dc,r.x,r.y,nullptr);
        IntersectClipRect(dc,0,0,r.width,r.height);
        paint(dc,r.width,r.height,*frames[i],prefs);
        // Five-row pixel labels stay outside the centre of the windscreen.
        const int unit=std::clamp(r.height/180,1,5);
        const int x=r.width-14*unit,y=3*unit;
        RECT badge{x,y,x+11*unit,y+9*unit};
        FillRect(dc,&badge,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        constexpr unsigned labels[2][5]={{0x72,0x56,0x72,0x42,0x47},{0x77,0x51,0x77,0x44,0x47}};
        for(int row=0;row<5;++row)for(int col=0;col<7;++col)if(labels[i][row]&(64>>col)){
            const int left=x+(col+2)*unit,top=y+(row+2)*unit;
            RECT dot{left,top,left+unit,top+unit};
            FillRect(dc,&dot,static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
        }
        RestoreDC(dc,saved);
    }
    RECT line=views[1].x?RECT{views[1].x-1,0,views[1].x+1,height}:RECT{0,views[1].y-1,width,views[1].y+1};
    FillRect(dc,&line,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
}
void WindowsGameDisplay::fpsOverlay(HDC dc,int width,int height,double framesPerSecond){
    const double scale=std::clamp(std::min(double(width)/960,double(height)/720),0.75,1.5);
    const auto px=[&](int value){return int(std::lround(value*scale));};
    std::wostringstream label;label<<std::fixed<<std::setprecision(1)<<framesPerSecond<<L" FPS";
    const auto value=label.str();const auto saved=SaveDC(dc);
    const auto font=CreateFontW(-px(14),0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Consolas");
    SelectObject(dc,font);
    const int margin=px(8),padding=px(6);
    SetTextColor(dc,RGB(241,242,235));SetBkMode(dc,TRANSPARENT);
    TextOutW(dc,margin+padding,margin+padding,value.c_str(),int(value.size()));
    RestoreDC(dc,saved);DeleteObject(font);
}
namespace {
// Paint and hit testing use the same scaled row rectangles on every page.
struct OverlayLayout {
    int rows,help,panelWidth,panelHeight,left,top;
    double scale;
    int px(int n)const{return int(std::lround(n*scale));}
    OverlayLayout(int width,int height,const NativeDisplaySettings& settings){
        const bool confirmation=settings.page()!=NativeDisplayPage::Pause;
        rows=confirmation?166:settings.practiceGhostContext()?112:64;
        help=confirmation?262:rows+int(settings.optionCount())*36+18;
        const int baseHeight=confirmation?334:help+94;
        scale=std::max(0.3,std::min({1.5,double(width)/800,double(height)/(baseHeight+24)}));
        panelWidth=px(560);panelHeight=px(baseHeight);
        left=(width-panelWidth)/2;top=(height-panelHeight)/2;
    }
    int label(unsigned n)const{return rows+int(n)*36;}
    RECT row(unsigned n)const{
        const auto y=label(n);
        return {left+px(16),top+px(y-3),left+panelWidth-px(16),top+px(y+30)};
    }
};
}
std::optional<unsigned> WindowsGameDisplay::overlayHit(int width,int height,const NativeDisplaySettings& settings,POINT point){
    if(!settings.optionCount()||width<=0||height<=0)return {};
    const OverlayLayout layout(width,height,settings);
    for(unsigned i=0;i<settings.optionCount();++i){
        const auto row=layout.row(i);
        if(PtInRect(&row,point))return i;
    }
    return {};
}
void WindowsGameDisplay::overlay(HDC dc,int width,int height,const NativeDisplaySettings& settings,const std::wstring& error){
    if(!settings.blocksGame())return;
    {Gdiplus::Graphics graphics(dc);Gdiplus::SolidBrush dim(Gdiplus::Color(176,0,0,0));graphics.FillRectangle(&dim,0,0,width,height);}
    if(settings.page()==NativeDisplayPage::Settings)return;
    const bool clear=settings.page()==NativeDisplayPage::ClearGhostConfirmation;
    const bool confirmation=settings.page()==NativeDisplayPage::QuitConfirmation||clear;
    const OverlayLayout layout(width,height,settings);
    const auto px=[&](int n){return layout.px(n);};
    const int left=layout.left,top=layout.top,panelWidth=layout.panelWidth,panelHeight=layout.panelHeight,help=layout.help;
    const auto fill=[&](RECT r,COLORREF colour){const auto brush=CreateSolidBrush(colour);FillRect(dc,&r,brush);DeleteObject(brush);};
    RECT panel{left,top,left+panelWidth,top+panelHeight};fill(panel,RGB(19,25,35));
    const auto border=CreateSolidBrush(RGB(78,103,130));FrameRect(dc,&panel,border);DeleteObject(border);
    const auto font=CreateFontW(-px(19),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
    const auto old=SelectObject(dc,font);SetBkMode(dc,TRANSPARENT);
    const auto text=[&](int x,int y,const wchar_t* value,COLORREF colour){SetTextColor(dc,colour);TextOutW(dc,left+px(x),top+px(y),value,int(wcslen(value)));};
    text(24,18,clear?(settings.practiceTiming()==TimingCategory::Enhanced?L"Clear Enhanced PB?":L"Clear Original PB?"):confirmation?L"Quit to Desktop?":L"Game menu",RGB(245,247,250));
    std::vector<const wchar_t*> actions{L"Resume",L"Settings"};
    if(settings.canRestartPractice())actions.push_back(L"Restart Practice");
    if(settings.canLeaveRace())actions.push_back(L"Leave Race");
    if(settings.canClearGhost())actions.push_back(settings.practiceTiming()==TimingCategory::Enhanced?L"Clear Enhanced PB...":L"Clear career PB...");actions.push_back(L"Quit to Desktop");
    const wchar_t* confirmActions[]{L"Cancel",clear?(settings.practiceTiming()==TimingCategory::Enhanced?L"Clear Enhanced PB":L"Clear career PB"):L"Quit to Desktop"};
    const auto best=(settings.practiceTiming()==TimingCategory::Enhanced?L"Enhanced PB: ":L"Original PB: ")+settings.bestTime();
    if(!confirmation&&settings.practiceGhostContext()){
        const auto target=L"Target: "+settings.practiceTarget();text(24,48,target.c_str(),RGB(148,213,243));
        text(24,72,best.c_str(),RGB(148,213,243));
    }
    if(confirmation){
        const wchar_t* message=L"Close Stunt Car Racer?";
        if(clear)message=settings.practiceTiming()==TimingCategory::Enhanced?
            L"Clear Enhanced PB and ghost for this circuit and league?\nThis lap will not replace it.\nOriginal PB, Hall records and the rival stay unchanged.":
            L"Clear Original PB and ghost for this circuit and league?\nThis lap will not replace it.\nEnhanced PB, Hall records and the rival stay unchanged.";
        else if(settings.quitContext()==NativeQuitContext::Career)message=L"Your career, records and ghosts will be saved before closing.";
        else if(settings.quitContext()==NativeQuitContext::CareerRace)message=L"Your career and best laps will be saved.\nThis unfinished race will restart from its matchup.";
        else if(settings.quitContext()==NativeQuitContext::Multiplayer)message=L"Progress since your last manual save will be lost.";
        RECT warning{left+px(24),top+px(64),left+panelWidth-px(24),top+px(150)};SetTextColor(dc,RGB(167,180,197));
        DrawTextW(dc,message,-1,&warning,DT_LEFT|DT_TOP|DT_WORDBREAK|DT_NOPREFIX);
    }
    for(unsigned n=0;n<settings.optionCount();++n){
        if(n==settings.selected())fill(layout.row(n),RGB(35,65,91));
        text(28,layout.label(n),confirmation?confirmActions[n]:actions[n],RGB(237,242,247));
    }
    text(24,help,L"Click an option or use the arrows / D-pad",RGB(167,180,197));
    text(24,help+25,confirmation?L"Enter / A: confirm    Esc / B: cancel":L"Enter / A: confirm    Esc / B: back",RGB(167,180,197));
    if(!confirmation)text(24,help+50,error.empty()?L"Esc / P / Start: resume    F11: fullscreen":error.c_str(),error.empty()?RGB(167,180,197):RGB(255,170,130));
    SelectObject(dc,old);DeleteObject(font);
}
void WindowsGameDisplay::ghostFeedback(HDC dc,int width,int height,const std::wstring& value,bool warning){
    if(value.empty()||width<80||height<80)return;
    const int padding=12,boxWidth=std::min(width-24,760);
    const auto font=CreateFontW(-int(18*std::clamp(double(height)/720,0.7,1.4)),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,
        DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
    const auto old=SelectObject(dc,font);RECT area{0,0,boxWidth-2*padding,0};
    DrawTextW(dc,value.c_str(),-1,&area,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);
    const int left=(width-boxWidth)/2;RECT box{left,8,left+boxWidth,8+area.bottom+2*padding};
    const auto brush=CreateSolidBrush(RGB(19,25,35));FillRect(dc,&box,brush);DeleteObject(brush);
    const auto border=CreateSolidBrush(warning?RGB(214,145,83):RGB(83,168,185));FrameRect(dc,&box,border);DeleteObject(border);
    SetBkMode(dc,TRANSPARENT);SetTextColor(dc,warning?RGB(255,195,131):RGB(183,239,234));
    area={box.left+padding,box.top+padding,box.right-padding,box.bottom-padding};DrawTextW(dc,value.c_str(),-1,&area,DT_WORDBREAK|DT_NOPREFIX);
    SelectObject(dc,old);DeleteObject(font);
}
} // namespace scr::runtime
