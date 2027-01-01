#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "platform/windows/launcher_controls.h"
#include "platform/windows/game_display.h"
#include "race/race_scene.h"
#include "version/app_version.h"
#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace scr::runtime {
using namespace launcher;
namespace {
void fill(HDC dc,RECT rect,COLORREF colour){const auto brush=CreateSolidBrush(colour);FillRect(dc,&rect,brush);DeleteObject(brush);}
void text(HDC dc,HFONT font,RECT rect,const std::wstring& value,COLORREF colour,unsigned flags=DT_LEFT|DT_VCENTER|DT_SINGLELINE){
    const auto previous=SelectObject(dc,font);SetTextColor(dc,colour);SetBkMode(dc,TRANSPARENT);
    DrawTextW(dc,value.c_str(),int(value.size()),&rect,flags|DT_NOPREFIX);SelectObject(dc,previous);
}

constexpr auto centre=DT_CENTER|DT_VCENTER|DT_SINGLELINE;
constexpr auto alignRight=DT_RIGHT|DT_VCENTER|DT_SINGLELINE;
constexpr auto paragraph=DT_LEFT|DT_TOP|DT_WORDBREAK;
void frame(HDC dc,RECT rect,COLORREF colour){
    const auto brush=CreateSolidBrush(colour);
    FrameRect(dc,&rect,brush);
    DeleteObject(brush);
}
void icon(HDC dc,unsigned id,int x,int y,int size,COLORREF colour){
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.TranslateTransform(float(x),float(y-size/2));
    g.ScaleTransform(size/20.f,size/20.f);
    Gdiplus::Pen p(Gdiplus::Color(255,GetRValue(colour),GetGValue(colour),GetBValue(colour)),1.5f);
    if(id==DisplayTab){
        g.DrawRectangle(&p,1,2,18,12);g.DrawLine(&p,10,14,10,18);g.DrawLine(&p,6,18,14,18);
    }else if(id==ControlsTab){
        g.DrawBezier(&p,1,15,2,1,4,4,10,4);g.DrawBezier(&p,10,4,16,4,18,1,19,15);
        g.DrawBezier(&p,1,15,1,20,5,12,7,13);g.DrawBezier(&p,19,15,19,20,15,12,13,13);
        g.DrawLine(&p,7,13,13,13);g.DrawLine(&p,4,8,9,8);g.DrawLine(&p,6,6,6,10);
        g.DrawLine(&p,13,9,14,9);g.DrawLine(&p,15,7,16,7);
    }else if(id==GameplayTab){
        g.DrawLine(&p,2,2,2,19);
        for(int n=0;n<3;++n)g.DrawBezier(&p,2,2+n*5,7,n*5,11,6+n*5,17,2+n*5);
        for(int n=7;n<=17;n+=5)g.DrawLine(&p,n,3,n,13);
    }else if(id==LauncherDetails){
        g.DrawEllipse(&p,2,2,16,16);g.DrawLine(&p,10,9,10,14);g.DrawLine(&p,10,6,10,7);
    }else if(id==ResetKeys){
        g.DrawRectangle(&p,1,4,18,12);g.DrawLine(&p,6,13,14,13);
        for(int j=7;j<12;j+=3)for(int i=4;i<18;i+=4)g.DrawLine(&p,i,j,i+1,j);
    }else if(id==LauncherAdf){
        g.DrawEllipse(&p,1,1,18,18);g.DrawLine(&p,5,10,9,14);g.DrawLine(&p,9,14,15,7);
    }else{
        g.DrawArc(&p,3,3,14,14,205,315);g.DrawLine(&p,2,2,2,8);g.DrawLine(&p,2,8,8,8);
    }
}
}
struct WindowsLauncher::Artwork {
    ULONG_PTR token{};IStream* stream{};std::unique_ptr<Gdiplus::Image> image;
    Artwork(){
        Gdiplus::GdiplusStartupInput input;
        if(Gdiplus::GdiplusStartup(&token,&input,nullptr)!=Gdiplus::Ok)return;
        const auto module=GetModuleHandleW(nullptr);const auto resource=FindResourceW(module,MAKEINTRESOURCEW(101),MAKEINTRESOURCEW(10));
        if(!resource)return;
        const auto size=SizeofResource(module,resource);const auto loaded=LoadResource(module,resource);const auto bytes=LockResource(loaded);
        if(!size||!bytes)return;
        const auto memory=GlobalAlloc(GMEM_MOVEABLE,size);if(!memory)return;const auto target=GlobalLock(memory);
        if(!target){GlobalFree(memory);return;}std::memcpy(target,bytes,size);GlobalUnlock(memory);
        if(FAILED(CreateStreamOnHGlobal(memory,TRUE,&stream))){GlobalFree(memory);return;}
        image.reset(Gdiplus::Image::FromStream(stream));
        if(!image||image->GetLastStatus()!=Gdiplus::Ok)image.reset();
    }
    ~Artwork(){image.reset();if(stream)stream->Release();if(token)Gdiplus::GdiplusShutdown(token);}
};

// A private scene supplies stills from the imported assets. Keep the original
// race, its RNG, recording directory and the player's lap history out of setup.
struct WindowsLauncher::Preview {
    std::unique_ptr<RaceScene> scene;
    GhostCarPose ghost;
    WindowsGameDisplay display;
    std::wstring source;
    std::vector<std::uint32_t> pixels;
    NativeView view{};
    bool cage{},rival{};
    void load(const NativeLauncher& model){
        source=model.sourceName();
        scene.reset();
        pixels.clear();
        auto sample=std::make_unique<RaceScene>();
        sample->loadNative(model.paths().pack,{},0);
        const auto run=[&](unsigned end){
            for(unsigned tick=0;tick<=end;++tick)
                sample->stepLive(1|(tick%40<8?16:0)|(tick>100&&tick%40<4?4:0));
        };
        run(130);
        ghost=makeGhostCarPose(sample->frames().back().pose);
        sample->resetLive();
        run(128);
        scene=std::move(sample);
    }
    void render(HDC dc,int width,int height,NativeDisplayPreferences p,bool practice){
        // Auto uses the sample's 16:9 aperture. Practice uses a fixed wide
        // framing so the two ghost states can be compared directly.
        if(practice||p.view==NativeView::AutoNative)p.view=NativeView::Widescreen;
        if(p.scaling==NativeScaling::Integer)p.filtering=NativeFiltering::NearestNeighbour;
        p.scaling=NativeScaling::Fit;
        if(pixels.empty()||view!=p.view||cage!=p.translucentRollCage||rival!=(practice&&p.practiceGhost)){
            view=p.view;cage=p.translucentRollCage;rival=practice&&p.practiceGhost;
            scene->setTranslucentRollCage(cage);
            CameraViewSettings camera;camera.view=view;
            pixels=rival?scene->renderGhostView(1,camera,ghost):scene->renderLive(0,false,false,view);
        }
        display.paint(dc,width,height,pixels,p);
    }
};
void WindowsLauncher::drawPreview(HDC dc,RECT rect,const NativeLauncher& model){
    if(!model.ready()){
        preview_.reset();
        fill(dc,rect,panel);text(dc,fonts_[2],rect,L"Choose an ADF to see the preview.",muted,centre);
        return;
    }
    const int state=SaveDC(dc);
    try{
        if(!preview_||preview_->source!=model.sourceName()){
            preview_=std::make_unique<Preview>();
            preview_->load(model);
        }
        if(preview_->scene){
            SetViewportOrgEx(dc,rect.left,rect.top,nullptr);
            preview_->render(dc,rect.right-rect.left,rect.bottom-rect.top,prefs(model),tab_==GameplayTab);
            RestoreDC(dc,state);
            return;
        }
    }catch(const std::exception&){if(preview_)preview_->scene.reset();}
    RestoreDC(dc,state);
    fill(dc,rect,panel);text(dc,fonts_[2],rect,L"Preview unavailable",muted,centre);
}
WindowsLauncher::WindowsLauncher():artwork_(std::make_unique<Artwork>()),inputBrush_(CreateSolidBrush(background)){}
WindowsLauncher::~WindowsLauncher(){for(auto font:fonts_)if(font)DeleteObject(font);DeleteObject(inputBrush_);}

int WindowsLauncher::px(int n)const{return int(std::lround(n*scale_));}
void WindowsLauncher::rebuildFonts(){
    const int heights[]{36,15,13,14,16};
    const auto previous=fonts_;
    for(unsigned n=0;n<fonts_.size();++n)fonts_[n]=CreateFontW(-px(heights[n]),0,0,0,
        n==0?FW_HEAVY:n==1||n==4?FW_SEMIBOLD:FW_NORMAL,n==0,FALSE,FALSE,DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,n==0?L"Segoe UI Black":L"Segoe UI");
    for(auto control:controls_)SendMessageW(control,WM_SETFONT,reinterpret_cast<WPARAM>(fonts_[3]),FALSE);
    for(auto font:previous)if(font)DeleteObject(font);
}
void WindowsLauncher::layout(HWND window){
    if(!parent_||!visible_)return;
    RECT client{};GetClientRect(window,&client);
    const int w=client.right,h=client.bottom;
    if(w<=0||h<=0)return;
    const auto next=std::max(.32,std::min({double(w)/784,double(h)/(editing_?530:674),
        std::max(GetDpiForWindow(window)/96.,std::min(w/1060.,h/810.))}));
    if(!fonts_[0]||std::abs(next-scale_)>.01){scale_=next;rebuildFonts();}
    left_=std::max(0,(w-px(editing_?940:1080))/2);
    right_=w-left_;
    top_=std::max(0,(h-px(editing_?610:800))/2);
    bottom_=h-top_;
    margin_=px(w<px(900)?26:36);
    const int x=left_+margin_,r=right_-margin_,width=r-x;
    assetY_=top_+px(97);
    tabsY_=top_+px(editing_?54:175);
    footerY_=bottom_-px(76);
    const int body=tabsY_+px(54);
    rowsY_=body+px(20);
    end_=x+width*59/100;
    split_=end_+width*4/100;
    std::array<bool,launcherControlCount> show{};
    const auto place=[&](unsigned id,int xx,int y,int ww,int hh){
        show[id-LauncherAdf]=true;
        if(isCombo(id)){
            SendMessageW(child(id),CB_SETITEMHEIGHT,WPARAM(-1),hh-6);
            SendMessageW(child(id),CB_SETITEMHEIGHT,0,px(31));
            hh=px(270);
        }
        MoveWindow(child(id),xx,y,ww,hh,FALSE);
    };
    if(!editing_){
        place(LauncherAdf,r-px(140),assetY_+px(16),px(123),px(36));
        place(LauncherDetails,r-px(227),assetY_+px(16),px(80),px(36));
    }
    place(DisplayTab,x,tabsY_,px(101),px(54));
    place(ControlsTab,x+px(126),tabsY_,px(113),px(54));
    place(GameplayTab,x+px(260),tabsY_,px(123),px(54));
    place(LauncherReset,r-px(176),tabsY_+px(9),px(176),px(36));
    place(LauncherQuit,r-px(224),footerY_+px(18),px(84),px(40));
    place(LauncherPlay,r-px(128),footerY_+px(18),px(128),px(40));
    if(tab_!=ControlsTab){
        const int count=tab_==DisplayTab?6:3;
        rowHeight_=(footerY_-px(17)-rowsY_)/count;
        const int box=std::min(px(200),(end_-x)*41/100);
        for(int n=0;n<count;++n){
            const unsigned id=tab_==DisplayTab?displayIds[n]:gameplayIds[n];
            const int size=toggle(id)?px(85):box;
            const int y=rowsY_+n*rowHeight_+(tab_==DisplayTab?(rowHeight_-px(36))/2:px(9));
            place(id,end_-size,y,size,px(36));
        }
    }else{
        place(LauncherControls,r-width/4,body+px(21),width/4,px(36));
        const int col=x+width*27/100,gap=px(9);
        padColumn_=x+width*64/100;
        const int cell=(r-padColumn_-gap)/2,keyCell=(width*34/100-gap)/2;
        grid_=body+px(128);
        hintY_=footerY_-px(54);
        rowHeight_=(hintY_-grid_)/5;
        place(ResetKeys,col+keyCell*2+gap-px(62),grid_-px(42),px(62),px(34));
        const bool picker=padSlot(capture_)&&!conflict_;
        if(!picker)place(ResetPad,r-px(62),grid_-px(42),px(62),px(34));
        for(unsigned i=0;i<20;++i){
            const bool pad=i%4>=2;
            if(pad&&picker)continue;
            const int cw=pad?cell:keyCell,ch=std::min(px(34),rowHeight_-px(6));
            place(BindingFirst+i,(pad?padColumn_:col)+int(i%2)*(cw+gap),grid_+int(i/4)*rowHeight_+(rowHeight_-ch)/2,cw,ch);
        }
        if(picker){
            picker_={padColumn_-px(8),grid_-px(47),r+px(8),hintY_};
            const int cw=(r-padColumn_+px(4))/4;
            for(int i=0;i<16;++i)place(PadFirst+i,padColumn_+i%4*cw,grid_+(i/4)*rowHeight_,cw-px(4),rowHeight_-px(6));
        }
        if(!capture_)place(TestInputs,r-px(102),hintY_+px(10),px(102),px(33));
        else{
            const auto y=hintY_+px(10);
            place(CancelBinding,r-px(76),y,px(76),px(33));
            if(conflict_)place(ConfirmBinding,r-px(160),y,px(76),px(33));
            else if(codeAt(displayed_,capture_)&&codeAt(displayed_,BindingFirst+((capture_-BindingFirst)^1)))
                place(ClearBinding,r-px(160),y,px(76),px(33));
        }
    }
    for(unsigned n=0;n<controls_.size();++n){
        ShowWindow(controls_[n],show[n]?SW_SHOWNA:SW_HIDE);
        InvalidateRect(controls_[n],nullptr,FALSE);
    }
    InvalidateRect(window,nullptr,FALSE);
}

void WindowsLauncher::paint(HDC dc,int width,int height,const NativeLauncher& model,const std::wstring& error){
    const int x=left_+margin_,r=right_-margin_,span=r-x;
    if(editing_){
        fill(dc,{left_,top_,right_,bottom_},background);
        text(dc,fonts_[4],{x,top_+px(8),r,tabsY_},L"Settings",ink);
        text(dc,fonts_[2],{x,top_+px(8),r,tabsY_},L"Game paused",muted,alignRight);
    }else{
        fill(dc,{0,0,width,height},background);
        if(artwork_->image){
            const int header=assetY_-top_;
            Gdiplus::Graphics graphics(dc);
            graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            const auto iw=artwork_->image->GetWidth(),ih=artwork_->image->GetHeight();
            const int w=int(double(iw)*header/ih);
            Gdiplus::ColorMatrix matrix{{{1,0,0,0,0},{0,1,0,0,0},{0,0,1,0,0},{0,0,0,0.35f,0},{0,0,0,0,1}}};
            Gdiplus::ImageAttributes attributes;attributes.SetColorMatrix(&matrix);
            graphics.DrawImage(artwork_->image.get(),Gdiplus::Rect(r-w,top_,w,header),0,0,int(iw),int(ih),Gdiplus::UnitPixel,&attributes);
            Gdiplus::LinearGradientBrush fade(Gdiplus::Point(0,top_),Gdiplus::Point(0,assetY_),Gdiplus::Color(0,16,21,28),Gdiplus::Color(190,16,21,28));
            graphics.FillRectangle(&fade,r-w,top_,w,header);
        }
        text(dc,fonts_[0],{x,top_,r,assetY_},L"STUNT CAR RACER",ink);
        fill(dc,{x,assetY_,r,assetY_+px(69)},panel);
        icon(dc,model.ready()?LauncherAdf:LauncherDetails,x+px(18),assetY_+px(34),px(20),model.ready()?green:amber);
        text(dc,fonts_[1],{x+px(53),assetY_+px(12),r-px(234),assetY_+px(37)},model.ready()?L"Game data ready":L"Original game data needed",model.ready()?green:ink);
        text(dc,fonts_[2],{x+px(53),assetY_+px(34),r-px(234),assetY_+px(56)},model.ready()?model.sourceName():L"Choose your supported Amiga ADF to get started.",muted,DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS);
    }
    const int body=tabsY_+px(54);
    const auto rule=[&](int y,int end){fill(dc,{x,y,end,y+1},line);};
    rule(body-1,r);
    const auto& p=prefs(model);
    if(tab_==ControlsTab){
        text(dc,fonts_[1],{x,body+px(17),r,body+px(41)},L"Driving preset",ink);
        text(dc,fonts_[2],{x,body+px(40),r,body+px(63)},p.controls==DriveControlPreset::Modern?
            L"Hold the accelerator to drive. Release it to coast.":L"The accelerator stays on until you brake.",muted);
        const auto col=x+span*27/100;
        rule(body+px(79),r);
        text(dc,fonts_[3],{x,grid_-px(49),col,grid_},L"Driving action",muted);
        icon(dc,ResetKeys,col,grid_-px(24),px(17),muted);
        text(dc,fonts_[3],{col+px(25),grid_-px(49),padColumn_,grid_},L"Keyboard",muted);
        if(!padSlot(capture_)||conflict_){
            icon(dc,ControlsTab,padColumn_,grid_-px(24),px(17),muted);
            text(dc,fonts_[3],{padColumn_+px(25),grid_-px(49),r,grid_},L"Gamepad",muted);
        }
        for(int n=0;n<5;++n){
            const auto y=grid_+rowHeight_*n;
            rule(y,r);
            bool lit=false;
            for(unsigned i=BindingFirst+n*4;i<BindingFirst+n*4+4;++i){
                const auto code=codeAt(displayed_,i);
                lit|=i==capture_||(code&&(padSlot(i)?(padDown_&(1u<<code))!=0:keys_[code]));
            }
            text(dc,fonts_[1],{x,y,col,y+rowHeight_},actions[n],lit?amber:ink);
        }
        if(padSlot(capture_)&&!conflict_){
            fill(dc,picker_,panel);frame(dc,picker_,line);
            text(dc,fonts_[1],{padColumn_,picker_.top,r,grid_},std::wstring(actions[slot(capture_)/2])+L"  ·  Gamepad",ink);
            text(dc,fonts_[2],{padColumn_,grid_+4*rowHeight_,r,hintY_},L"LS = Left stick",muted);
        }
        rule(hintY_,r);
        icon(dc,LauncherDetails,x,(hintY_+footerY_)/2,px(17),capturing()?amber:muted);
        text(dc,fonts_[2],{x+px(25),hintY_,r-px(capture_?168:112),footerY_},
            testing_?L"Try your keys and gamepad. Press Esc or Start to finish.":capture_?hint_:
            L"Select a binding to change it. Press a mapped key to test it.",capturing()?amber:muted,DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS);
    }else{
        const bool integer=p.scaling==NativeScaling::Integer,enhanced=p.timing==TimingCategory::Enhanced,practice=tab_==GameplayTab;
        const wchar_t* names[]{L"Display mode",L"Aspect ratio",L"Image sizing",integer?L"Integer scale":L"Filtering",L"60 FPS smoothing",L"Translucent roll cage",
            L"Timing",L"Practice ghost",L"Menu navigation"};
        const wchar_t* help[]{L"Press F11 to switch while playing.",L"Choose how much of the track you see.",
            integer?L"Use whole steps to keep pixels sharp.":p.scaling==NativeScaling::Fit?L"Fit the image without stretching.":L"Stretch the picture to fill the screen.",
            integer?(p.integerScale?L"Use this scale when it fits.":L"Use the largest scale that fits."):
                p.filtering==NativeFiltering::Bilinear?L"Blend pixels for softer edges.":L"Keep pixel edges crisp.",
            p.interpolate?L"Smooth motion at the original game speed.":L"Use the original stepped motion.",
            isWideView(p.view)?L"Turn off for a solid frame in widescreen.":L"Both 4:3 views always use a solid frame.",
            enhanced?L"Show milliseconds and keep separate Enhanced records.":L"Use the original clock and Original records.",
            L"Chase your best lap or a Hall of Fame rival. Your best laps still save with the ghost hidden.",
            p.navigation==NativeMenuNavigation::Responsive?L"Move through menus immediately. Press Esc or B to go back.":L"Use the original menu timing and button behaviour."};
        for(int n=0;n<(practice?3:6);++n){
            const int k=practice?n+6:n,y=rowsY_+n*rowHeight_,labelY=y+(practice?px(8):rowHeight_/2-px(22));
            if(n)rule(y,end_);
            text(dc,fonts_[1],{x,labelY,end_,labelY+px(23)},names[k],ink);
            const auto edge=end_-std::min(px(200),(end_-x)*41/100)-px(10);
            text(dc,fonts_[2],{x,labelY+px(25),k==7?end_-px(95):edge,y+rowHeight_},help[k],muted,paragraph);
            if(k==6)text(dc,fonts_[2],{x,y+rowHeight_-px(38),edge,y+rowHeight_-px(8)},enhanced?L"Sample lap   0:59.143":L"Sample lap   0:59.14",ink);
        }
        const int start=split_+span*35/1000,yy=rowsY_+px(9),iy=yy+px(36),bottom=iy+(r-start)*9/16;
        fill(dc,{split_,yy,split_+1,footerY_-px(28)},line);
        const auto index=displayViewIndex(p.view);
        const wchar_t* ratios[]{L"4:3",L"4:3",L"16:9",L"21:9",L"32:9",L"Auto · 16:9 sample"};
        const wchar_t* views[]{L"Original view",L"Extended view",L"Widescreen",L"Ultrawide",L"Super ultrawide",L"Native aspect ratio"};
        const wchar_t* captions[]{L"The original cockpit and view of the track.",L"See more of the sky and scenery around the frame at 4:3.",
            L"See more of the track on either side. The car stays the same size.",L"A wider view of the scenery on 21:9 displays.",
            L"The widest view, with the original cockpit centred.",L"The view follows the window from 4:3 to 32:9. Choose Fit to fill it."};
        text(dc,fonts_[1],{start,yy,r,yy+px(22)},practice?L"Practice preview":L"Race preview",ink);
        text(dc,fonts_[2],{start,yy,r,yy+px(22)},practice?(p.practiceGhost?L"Ghost on":L"Ghost off"):ratios[index],muted,alignRight);
        drawPreview(dc,{start,iy,r,bottom},model);
        text(dc,fonts_[1],{start,bottom+px(13),r,bottom+px(39)},practice?(p.practiceGhost?L"Chase a rival":L"Solo practice"):views[index],ink);
        text(dc,fonts_[2],{start,bottom+px(44),r,footerY_-px(4)},practice?(p.practiceGhost?
            L"Pick a lap marked Ready in the Hall of Fame to race that driver’s ghost.":L"The track is clear. Turn the ghost back on during Practice with F10."):captions[index],muted,paragraph);
    }
    fill(dc,{left_,footerY_,right_,bottom_},panel);
    fill(dc,{left_,footerY_,right_,footerY_+1},line);
    const auto& message=editing_?error:model.error();
    if(message.empty()){
        text(dc,fonts_[3],{x,footerY_+px(15),r-px(230),footerY_+px(39)},editing_?L"Apply saves your changes. Cancel discards them.":L"Choices are saved when you press Play.",ink);
        text(dc,fonts_[2],{x,footerY_+px(39),r-px(230),footerY_+px(61)},editing_?L"Tab / LB / RB   Switch tabs      Enter / A   Select      Esc / B   Back":L"Tab to navigate     Enter to select     Esc to cancel",muted);
        if(!editing_&&span>px(800))text(dc,fonts_[2],{x,footerY_,r-px(245),bottom_},applicationVersionLabel,muted,alignRight);
    }else text(dc,fonts_[2],{x,footerY_+px(7),r-px(235),bottom_-px(4)},message,RGB(255,177,156),paragraph|DT_END_ELLIPSIS);
}

void WindowsLauncher::drawButton(const DRAWITEMSTRUCT& item){
    // BUTTON sends synchronous press/release and focus draws before the
    // click handler can update the value. Let WM_PAINT combine those changes.
    if(item.CtlType==ODT_BUTTON&&!(item.itemAction&ODA_DRAWENTIRE)){
        if(!toggle(item.CtlID))InvalidateRect(item.hwndItem,nullptr,FALSE);
        return;
    }
    auto dc=item.hDC;
    const auto saved=SaveDC(dc);
    const auto id=item.CtlID;
    RECT rect=item.rcItem;
    const int w=rect.right-rect.left,h=rect.bottom-rect.top;
    const bool focus=(item.itemState&ODS_FOCUS)!=0,disabled=(item.itemState&ODS_DISABLED)!=0,pressed=(item.itemState&ODS_SELECTED)!=0;
    const bool tab=id>=DisplayTab&&id<=GameplayTab,reset=id==LauncherReset||id==ResetKeys||id==ResetPad;
    const bool primary=id==LauncherPlay||id==ConfirmBinding;
    const auto surface=id==LauncherDetails||id==LauncherQuit||id==LauncherPlay?panel:background;
    const auto highlight=RGB(46,57,70);
    wchar_t buffer[128]{};
    GetWindowTextW(item.hwndItem,buffer,128);
    std::wstring label=buffer;
    if(isCombo(id)){
        int index=int(item.itemID);
        if(index<0)index=int(SendMessageW(item.hwndItem,CB_GETCURSEL,0,0));
        if(index>=0)SendMessageW(item.hwndItem,CB_GETLBTEXT,index,reinterpret_cast<LPARAM>(buffer));
        const bool list=(item.itemState&ODS_COMBOBOXEDIT)==0;
        fill(dc,rect,list&&pressed?highlight:panel);
        rect.left+=px(10);
        text(dc,fonts_[3],rect,buffer,list&&pressed?amber:ink);
    }else if(tab){
        const auto colour=id==tab_?amber:focus?ink:muted;
        fill(dc,rect,pressed?highlight:background);
        icon(dc,id,px(5),h/2,px(18),colour);
        rect.left=px(33);
        text(dc,fonts_[4],rect,label,colour);
        fill(dc,{0,h-(id==tab_?px(3):1),w,h},id==tab_?amber:line);
    }else if(reset||id==LauncherDetails){
        fill(dc,rect,pressed?highlight:surface);
        icon(dc,reset?LauncherReset:id,px(4),h/2,px(16),muted);
        rect.left=px(25);
        text(dc,fonts_[2],rect,id==ResetKeys||id==ResetPad?L"Reset":label,focus?amber:muted);
    }else if(toggle(id)){
        const bool on=label.size()>=2&&label.substr(label.size()-2)==L"On";
        fill(dc,rect,background);
        rect.right-=px(48);
        text(dc,fonts_[3],rect,on?L"On":L"Off",ink,alignRight);
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        const int rad=px(10),y=h/2-rad,x=w-px(38)-1;
        Gdiplus::SolidBrush track(on?Gdiplus::Color(239,186,75):Gdiplus::Color(83,98,114));
        Gdiplus::SolidBrush knob(on?Gdiplus::Color(16,21,28):Gdiplus::Color(241,242,235));
        g.FillEllipse(&track,x,y,rad*2,rad*2);
        g.FillRectangle(&track,x+rad,y,w-x-2*rad-1,rad*2);
        g.FillEllipse(&track,w-2*rad-1,y,rad*2,rad*2);
        const int inset=px(3);
        g.FillEllipse(&knob,(on?w-rad*2-1:x)+inset,y+inset,(rad-inset)*2,(rad-inset)*2);
    }else if(binding(id)||(id>=PadFirst&&id<=PadLast)){
        const bool pick=id>=PadFirst,pad=pick||padSlot(id);
        const auto code=pick?id-PadFirst+1:codeAt(displayed_,id);
        const bool active=pick?capture_&&codeAt(displayed_,capture_)==code:id==capture_||(code&&(pad?(padDown_&(1u<<code))!=0:keys_[code]));
        fill(dc,rect,active?RGB(53,45,32):pressed?highlight:code?panel:background);
        if(!code&&!active){
            for(int i=0;i<w;i+=px(6))for(auto y:{0,h-1})fill(dc,{i,y,i+px(3),y+1},line);
            for(int i=0;i<h;i+=px(6))for(auto x:{0,w-1})fill(dc,{x,i,x+1,i+px(3)},line);
        }else frame(dc,rect,active?amber:RGB(59,73,90));
        label=inputName(code,pad);
        if(id==capture_&&!conflict_&&!pad)label=L"Press key…";
        if(pick&&code>=StickUp)label=L"LS "+label.substr(label.size()-1);
        if(pad&&code&&code<=PadY){
            constexpr COLORREF colours[]{green,RGB(248,154,152),RGB(143,193,247),RGB(248,213,115)};
            const int d=px(19);
            auto brush=CreateSolidBrush(colours[code-1]);
            const auto old=SelectObject(dc,brush),pen=SelectObject(dc,GetStockObject(NULL_PEN));
            Ellipse(dc,(w-d)/2,(h-d)/2,(w+d)/2,(h+d)/2);
            SelectObject(dc,pen);SelectObject(dc,old);DeleteObject(brush);
            text(dc,fonts_[2],rect,label,background,centre);
        }else text(dc,code&&!pick?fonts_[1]:fonts_[2],rect,label,active?amber:code?ink:muted,centre);
    }else{
        fill(dc,rect,primary?(disabled?RGB(84,76,54):pressed?RGB(220,158,49):amber):pressed?highlight:panel);
        if(!primary)frame(dc,rect,line);
        if(id==LauncherPlay&&!editing_)label+=L"   →";
        text(dc,fonts_[1],rect,label,primary&&!disabled?background:disabled?muted:ink,centre);
    }
    if(focus&&!isCombo(id)){
        RECT ring=item.rcItem;
        if(primary)InflateRect(&ring,-px(3),-px(3));
        frame(dc,ring,primary?RGB(181,129,36):amber);
    }
    RestoreDC(dc,saved);
}
HBRUSH WindowsLauncher::controlColour(HDC dc){SetTextColor(dc,ink);SetBkColor(dc,background);return inputBrush_;}
} // namespace scr::runtime
