#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "platform/windows/launcher_controls.h"
#include "platform/windows/game_display.h"
#include "assets/local_asset_pack.h"
#include <commctrl.h>
#include <algorithm>
#include <vector>

namespace scr::runtime {
using namespace launcher;
namespace {
unsigned preferenceRow(unsigned id){
    switch(id){
    case LauncherScaleDetail:return 5;
    case LauncherView:return 6;
    case LauncherGhost:return 7;
    case LauncherTiming:return 8;
    case LauncherRollCage:return rollCageRow;
    default:return id-LauncherDisplay;
    }
}
void fill(HDC dc,RECT rect,COLORREF colour){const auto brush=CreateSolidBrush(colour);FillRect(dc,&rect,brush);DeleteObject(brush);}
void syncLabel(HWND control,const std::wstring& label){
    wchar_t current[128]{};
    GetWindowTextW(control,current,128);
    if(label==current)return;
    SetWindowTextW(control,label.c_str());
}
void comboFrame(HWND child,HDC dc,RECT rect){
    for(unsigned n=0;n<3;++n){
        const auto brush=CreateSolidBrush(n?panel:GetFocus()==child?amber:line);
        FrameRect(dc,&rect,brush);DeleteObject(brush);InflateRect(&rect,-1,-1);
    }
    RECT arrow=rect;arrow.left=arrow.right-24;fill(dc,arrow,panel);
    const auto pen=CreatePen(PS_SOLID,1,muted);const auto old=SelectObject(dc,pen);
    const int x=(arrow.left+arrow.right)/2,y=(arrow.top+arrow.bottom)/2;
    MoveToEx(dc,x-4,y-2,nullptr);LineTo(dc,x,y+2);LineTo(dc,x+4,y-2);
    SelectObject(dc,old);DeleteObject(pen);
}
LRESULT CALLBACK controlProcedure(HWND child,UINT message,WPARAM key,LPARAM data,UINT_PTR,DWORD_PTR){
    const auto id=GetDlgCtrlID(child);
    const bool combo=isCombo(id);
    if(!combo&&message==WM_SETTEXT){
        // BUTTON clears and draws synchronously on a caption change. Store
        // the accessible caption, then paint with the final button state.
        const auto result=DefWindowProcW(child,message,key,data);
        InvalidateRect(child,nullptr,FALSE);
        return result;
    }
    if(message==WM_SETFOCUS||message==WM_KILLFOCUS||
        (combo&&(message==CB_SETCURSEL||message==CB_RESETCONTENT||message==WM_COMMAND))){
        // The combo writes a white inset straight to its window DC during
        // selection changes, including notifications from its popup list.
        const bool defer=combo&&IsWindowVisible(child);
        if(defer)DefSubclassProc(child,WM_SETREDRAW,FALSE,0);
        const auto result=DefSubclassProc(child,message,key,data);
        if(defer)DefSubclassProc(child,WM_SETREDRAW,TRUE,0);
        InvalidateRect(child,nullptr,FALSE);return result;
    }
    if(message==WM_ERASEBKGND)return 1; // Each owner-drawn face covers the client.
    if(message==WM_PAINT||message==WM_PRINT||message==WM_PRINTCLIENT){
        RECT rect{};GetClientRect(child,&rect);
        if(message!=WM_PAINT||key){
            const auto result=DefSubclassProc(child,message,key,data);
            if(combo)comboFrame(child,reinterpret_cast<HDC>(key),rect);
            return result;
        }
        // Present the complete face (including text, switch and focus ring)
        // in one blit, just like the background and preview.
        PAINTSTRUCT paint{};
        if(const auto target=BeginPaint(child,&paint)){
            if(!IsRectEmpty(&rect)){
                const auto draw=[&](HDC dc){SendMessageW(child,WM_PRINT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT);};
                WindowsBackBuffer buffer;
                try{
                    buffer.paint(target,rect.right,rect.bottom,draw);
                }catch(const std::runtime_error&){
                    draw(target);
                }
            }
            EndPaint(child,&paint);
        }
        return 0;
    }
    if(message==WM_KEYDOWN||message==WM_KEYUP){
        if(combo&&SendMessageW(child,CB_GETDROPPEDSTATE,0,0))return DefSubclassProc(child,message,key,data);
        unsigned nav=key==VK_UP?1:key==VK_DOWN?2:key==VK_LEFT?4:key==VK_RIGHT?8:(key==VK_RETURN||key==VK_SPACE)?16:key==VK_ESCAPE?32:0;
        if(nav){if(message==WM_KEYDOWN&&(data&0x40000000))return 0;if(message==WM_KEYUP)nav=0;SendMessageW(GetParent(child),WindowsLauncher::navigationMessage,nav,0);return 0;}
    }
    return DefSubclassProc(child,message,key,data);
}
unsigned valueAt(const NativeDisplayPreferences& value,unsigned row){
    if(row==rollCageRow)return unsigned(value.translucentRollCage);
    if(row==7)return unsigned(value.practiceGhost);
    if(row==8)return unsigned(value.timing);
    if(row==6)return displayViewIndex(value.view);
    if(row==5)return value.scaling==NativeScaling::Integer?value.integerScale:unsigned(value.filtering);
    return row==0?unsigned(value.fullscreen):row==1?unsigned(value.scaling):row==2?unsigned(value.interpolate):
        row==3?unsigned(value.controls==DriveControlPreset::Modern):unsigned(value.navigation==NativeMenuNavigation::Original);
}
}

std::wstring launcher::inputName(unsigned code,bool pad){
    if(!code)return L"+ Add";
    if(pad){
        static constexpr const wchar_t* names[]{L"",L"A",L"B",L"X",L"Y",L"LT",L"RT",L"LB",L"RB",
            L"D-pad  ↑",L"D-pad  ↓",L"D-pad  ←",L"D-pad  →",L"Left stick  ↑",L"Left stick  ↓",L"Left stick  ←",L"Left stick  →"};
        return names[code];
    }
    if(code==VK_SPACE)return L"Space";
    if(code>=VK_LEFT&&code<=VK_DOWN)return std::wstring(1,L"←↑→↓"[code-VK_LEFT]);
    if((code>='A'&&code<='Z')||(code>='0'&&code<='9'))return std::wstring(1,wchar_t(code));
    auto scan=MapVirtualKeyW(code,MAPVK_VK_TO_VSC);
    if(code==VK_INSERT||code==VK_DIVIDE||(code>=VK_PRIOR&&code<=VK_HOME))scan|=0x100;
    wchar_t label[64]{};
    if(GetKeyNameTextW(LONG(scan<<16),label,64))return label;
    return L"Key "+std::to_wstring(code);
}
void WindowsLauncher::create(HWND parent){
    parent_=parent;
    std::vector<unsigned> order{LauncherAdf,LauncherDetails,DisplayTab,ControlsTab,GameplayTab,LauncherReset};
    order.insert(order.end(),std::begin(displayIds),std::end(displayIds));
    order.insert(order.end(),{LauncherControls,ResetKeys,ResetPad});
    for(unsigned id=BindingFirst;id<=TestInputs;++id)order.push_back(id);
    order.insert(order.end(),std::begin(gameplayIds),std::end(gameplayIds));
    order.insert(order.end(),{LauncherQuit,LauncherPlay});
    for(auto id:order){
        controls_[id-LauncherAdf]=CreateWindowExW(0,isCombo(id)?L"COMBOBOX":L"BUTTON",L"",WS_CHILD|WS_TABSTOP|
            (isCombo(id)?(CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS|WS_VSCROLL):BS_OWNERDRAW),0,0,10,10,parent,
            reinterpret_cast<HMENU>(UINT_PTR(id)),GetModuleHandleW(nullptr),nullptr);
        if(!child(id))throw std::runtime_error("Cannot create launcher controls.");
        SetWindowSubclass(child(id),controlProcedure,1,0);
    }
    const auto add=[&](unsigned id,const wchar_t* label){SendMessageW(child(id),CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label));};
    for(auto name:{L"Windowed",L"Borderless fullscreen"})add(LauncherDisplay,name);
    for(auto mode:{NativeScaling::Integer,NativeScaling::Fit,NativeScaling::Stretch})add(LauncherScaling,scalingName(mode));
    for(auto name:{L"Original",L"Modern"})add(LauncherControls,name);
    for(auto name:{L"Responsive",L"Original"})add(LauncherNavigation,name);
    for(auto name:{L"Original",L"Enhanced"})add(LauncherTiming,name);
    for(const auto& choice:displayViews)add(LauncherView,choice.label);
    SetWindowTextW(child(LauncherDetails),L"Details");
    SetWindowTextW(child(LauncherReset),L"Restore original defaults");
    SetWindowTextW(child(DisplayTab),L"Display");
    SetWindowTextW(child(ControlsTab),L"Controls");
    SetWindowTextW(child(GameplayTab),L"Gameplay");
    SetWindowTextW(child(ResetKeys),L"Reset keyboard");
    SetWindowTextW(child(ResetPad),L"Reset gamepad");
    SetWindowTextW(child(CancelBinding),L"Cancel");
    SetWindowTextW(child(ClearBinding),L"Clear");
    SetWindowTextW(child(TestInputs),L"Test inputs");
    for(unsigned id=PadFirst;id<=PadLast;++id)SetWindowTextW(child(id),inputName(id-PadFirst+1,true).c_str());
    layout(parent);
}
void WindowsLauncher::visible(bool enabled){
    visible_=enabled;
    if(!enabled){
        editing_=nullptr;
        releaseNavigation();
        for(auto control:controls_)ShowWindow(control,SW_HIDE);
    }else layout(parent_);
}
void WindowsLauncher::openSettings(NativeDisplaySettings& settings,const NativeLauncher& model){
    editing_=&settings;
    tab_=DisplayTab;
    releaseNavigation();
    visible_=true;
    sync(model);
    layout(parent_);
    SetFocus(child(DisplayTab));
}
void WindowsLauncher::sync(const NativeLauncher& model){
    if(!parent_)return;
    const auto& value=prefs(model);
    displayed_=value.activeBindings();
    syncLabel(child(LauncherAdf),model.ready()?L"Change ADF…":L"Choose ADF…");
    syncLabel(child(LauncherQuit),editing_?L"Cancel":L"Quit");
    syncLabel(child(LauncherPlay),editing_?L"Apply":L"Play");
    const bool canPlay=editing_||model.ready();
    if(bool(IsWindowEnabled(child(LauncherPlay)))!=canPlay)EnableWindow(child(LauncherPlay),canPlay);
    const auto detail=child(LauncherScaleDetail);
    const bool integer=value.scaling==NativeScaling::Integer;
    const int count=integer?int(maximumIntegerScale+1):2;
    if(SendMessageW(detail,CB_GETCOUNT,0,0)!=count){
        SendMessageW(detail,CB_RESETCONTENT,0,0);
        for(int n=0;n<count;++n){
            const auto label=integer?integerScaleName(unsigned(n)):std::wstring(filteringName(NativeFiltering(n)));
            SendMessageW(detail,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
        }
    }
    for(unsigned id=LauncherAdf;id<=LauncherGhost;++id){
        if(isCombo(id)){
            const auto selection=valueAt(value,preferenceRow(id));
            if(SendMessageW(child(id),CB_GETCURSEL,0,0)!=LRESULT(selection)){
                SendMessageW(child(id),CB_SETCURSEL,selection,0);
            }
        }
        if(toggle(id)){
            const auto label=id==LauncherMotion?L"60 FPS smoothing":id==LauncherGhost?L"Practice ghost":L"Translucent roll cage";
            syncLabel(child(id),std::wstring(label)+(valueAt(value,preferenceRow(id))?L" On":L" Off"));
        }
    }
    for(unsigned id=BindingFirst;id<=BindingLast;++id){
        auto name=std::wstring(actions[(id-BindingFirst)/4])+(padSlot(id)?L" gamepad":L" keyboard")+
            ((id-BindingFirst)%2?L" alternate":L" primary")+L" · "+inputName(codeAt(value.activeBindings(),id),padSlot(id));
        syncLabel(child(id),name);
    }
    // Refresh descriptions and previews without disturbing unrelated children.
    RedrawWindow(parent_,nullptr,nullptr,RDW_INVALIDATE|RDW_NOCHILDREN);
}
void WindowsLauncher::focusInitial(const NativeLauncher& model){SetFocus(child(model.ready()?LauncherPlay:LauncherAdf));previous_=~0u;}
void WindowsLauncher::change(NativeLauncher& model,unsigned id,int direction){
    if(editing_)changeDisplayPreference(editing_->draft(),preferenceRow(id),direction);
    else model.change(preferenceRow(id),direction);
}
void WindowsLauncher::selectTab(unsigned id,const NativeLauncher& model){
    cancelCapture();
    if(tab_!=id){
        tab_=id;
        layout(parent_);
        sync(model);
    }
    SetFocus(child(id));
}
void WindowsLauncher::cancelCapture(){
    if(testing_){
        testing_=false;
        waitPad_=true;
        SetWindowTextW(child(TestInputs),L"Test inputs");
        InvalidateRect(parent_,nullptr,FALSE);
    }
    if(!capture_)return;
    const auto target=capture_;
    capture_=conflict_=0;
    hint_.clear();
    if(visible_){layout(parent_);SetFocus(child(target));}
}
void WindowsLauncher::releaseNavigation(){
    previous_=~0u;
    waitPad_=true;
    padDown_=0;
    keys_.fill(false);
    cancelCapture();
    refreshLights();
}
void WindowsLauncher::refreshLights(unsigned key,unsigned changedPad){
    if(!visible_||tab_!=ControlsTab)return;
    bool changed=false;
    for(unsigned id=BindingFirst;id<=BindingLast;++id){
        const auto code=codeAt(displayed_,id);
        if(key&&(padSlot(id)||code!=key))continue;
        if(changedPad&&(!padSlot(id)||!(changedPad&(1u<<code))))continue;
        InvalidateRect(child(id),nullptr,FALSE);
        changed=true;
    }
    if(changed)RedrawWindow(parent_,nullptr,nullptr,RDW_INVALIDATE|RDW_NOCHILDREN);
}
void WindowsLauncher::assign(unsigned code,NativeLauncher& model,bool confirmed){
    const bool pad=padSlot(capture_);
    auto& slots=pad?bindings(model).gamepad:bindings(model).keyboard;
    const auto index=slot(capture_),old=slots[index];
    const auto other=unsigned(std::find(slots.begin(),slots.end(),code)-slots.begin());
    if(code==old){cancelCapture();return;}
    if(!code&&!slots[index^1])hint_=L"Keep one binding for "+std::wstring(actions[index/2])+L". Choose another input.";
    else if(code&&other<slots.size()&&other/2!=index/2&&!confirmed){
        const auto action=std::wstring(actions[other/2]);
        if(!old&&!slots[other^1])hint_=inputName(code,pad)+L" is the only binding for "+action+L". Add another there first.";
        else{
            conflict_=code;
            hint_=inputName(code,pad)+L" is assigned to "+action+(old?L". Swap with "+inputName(old,pad)+L"?":L". Move it here?");
            SetWindowTextW(child(ConfirmBinding),old?L"Swap":L"Move");
            layout(parent_);
            SetFocus(child(ConfirmBinding));
        }
    }else{
        if(code&&other<slots.size())slots[other]=old;
        slots[index]=code;
        cancelCapture();
        sync(model);
    }
    InvalidateRect(parent_,nullptr,FALSE);
}
LauncherAction WindowsLauncher::command(unsigned id,NativeLauncher& model){
    if(testing_){
        cancelCapture();
        if(id==TestInputs)return LauncherAction::None;
    }
    if(capture_){
        if(id==ConfirmBinding&&conflict_)assign(conflict_,model,true);
        else if(id==ClearBinding)assign(0,model);
        else if(id>=PadFirst&&id<=PadLast&&padSlot(capture_))assign(id-PadFirst+1,model);
        else if(id==CancelBinding||id==capture_)cancelCapture();
        else{cancelCapture();return command(id,model);}
        return LauncherAction::None;
    }
    if(id==TestInputs){
        testing_=true;
        SetWindowTextW(child(TestInputs),L"Done");
        InvalidateRect(parent_,nullptr,FALSE);
        return LauncherAction::None;
    }
    if(id==LauncherAdf&&!editing_)return LauncherAction::ChooseAdf;
    if(id==LauncherPlay)return editing_?LauncherAction::Apply:model.ready()?LauncherAction::Play:LauncherAction::None;
    if(id==LauncherQuit)return editing_?LauncherAction::Cancel:LauncherAction::Quit;
    if(id==LauncherDetails&&!editing_){
        const auto info=L"Supported ADFs\n"+supportedAdfNames()+L"\n\nGame data\n"+model.paths().pack.wstring();
        MessageBoxW(parent_,info.c_str(),L"Game data details",MB_OK|MB_ICONINFORMATION);
        releaseNavigation();
    }else if(id>=DisplayTab&&id<=GameplayTab){
        selectTab(id,model);
        return LauncherAction::None;
    }else if(id==LauncherReset){
        if(editing_)editing_->draft()=originalPreferences();
        else model.resetPreferences();
    }else if(id==ResetKeys||id==ResetPad){
        const auto defaults=defaultBindings(prefs(model).controls);
        if(id==ResetKeys)bindings(model).keyboard=defaults.keyboard;
        else bindings(model).gamepad=defaults.gamepad;
    }else if(binding(id)){
        capture_=id;
        waitPad_=padDown_!=0;
        hint_=padSlot(id)?L"Press a gamepad input or choose one above. Esc or Start cancels.":
            L"Press a key for "+std::wstring(actions[slot(id)/2])+L". Esc cancels.";
        layout(parent_);
        SetFocus(child(padSlot(id)?PadFirst:id));
        return LauncherAction::None;
    }else if(toggle(id))change(model,id);
    else if(isCombo(id)){
        const auto chosen=SendMessageW(child(id),CB_GETCURSEL,0,0);
        for(unsigned n=0;n<=maximumIntegerScale&&chosen>=0&&valueAt(prefs(model),preferenceRow(id))!=unsigned(chosen);++n)change(model,id);
        // The selected index already matches, so sync skips this combo.
        InvalidateRect(child(id),nullptr,FALSE);
    }
    sync(model);
    return id==LauncherReset||toggle(id)||isCombo(id)?LauncherAction::RefreshDisplay:LauncherAction::None;
}

bool WindowsLauncher::key(unsigned key,bool down,bool repeat,NativeLauncher& model){
    if(key>=keys_.size())return false;
    if(keys_[key]!=down){
        keys_[key]=down;
        refreshLights(key);
    }
    if(!down)return false;
    if(testing_){
        if(key==VK_ESCAPE)cancelCapture();
        return true;
    }
    if(capture_){
        if(repeat)return true;
        if(key==VK_ESCAPE){cancelCapture();return true;}
        if(key==VK_TAB){
            if(conflict_)SetFocus(child(GetFocus()==child(ConfirmBinding)?CancelBinding:ConfirmBinding));
            else if(padSlot(capture_)){
                const auto current=unsigned(GetDlgCtrlID(GetFocus()));
                const auto last=IsWindowVisible(child(ClearBinding))?ClearBinding:CancelBinding;
                if(keys_[VK_SHIFT])SetFocus(child(current==CancelBinding?PadLast:current==PadFirst?last:current-1));
                else SetFocus(child(current==PadLast?CancelBinding:current==last?PadFirst:current+1));
            }else cancelCapture();
            return true;
        }
        if(key==VK_DELETE&&!conflict_){assign(0,model);return true;}
        if(!conflict_&&!padSlot(capture_)){
            if(bindableKey(key))assign(key,model);
            else{hint_=L"That key is reserved. Try another key or press Esc.";InvalidateRect(parent_,nullptr,FALSE);}
            return true;
        }
        return key!=VK_RETURN&&key!=VK_SPACE&&(key<VK_LEFT||key>VK_DOWN);
    }
    if(key==VK_TAB&&(keys_[VK_CONTROL]||editing_)){
        if(!repeat)selectTab(DisplayTab+(tab_-DisplayTab+(keys_[VK_SHIFT]?2:1))%3,model);
        return true;
    }
    if(key==VK_DELETE&&binding(GetDlgCtrlID(GetFocus()))){
        if(!repeat){capture_=GetDlgCtrlID(GetFocus());assign(0,model);if(capture_)layout(parent_);}
        return true;
    }
    // Testing an assigned letter must not invoke native combo type-ahead.
    return tab_==ControlsTab&&key!=VK_RETURN&&key!=VK_SPACE&&(key<VK_LEFT||key>VK_DOWN)&&
        std::find(displayed_.keyboard.begin(),displayed_.keyboard.end(),key)!=displayed_.keyboard.end();
}
void WindowsLauncher::selectFocus(int direction){
    const auto next=GetNextDlgTabItem(parent_,GetFocus(),direction<0);
    if(next)SetFocus(next);
}
LauncherAction WindowsLauncher::navigate(unsigned navigation,NativeLauncher& model){
    const unsigned pressed=navigation&~previous_;
    previous_=navigation;
    if(!pressed||testing_)return LauncherAction::None;
    const auto id=unsigned(GetDlgCtrlID(GetFocus()));
    if(capture_){
        if(pressed&32)cancelCapture();
        else if(pressed&16){
            if(id==ConfirmBinding||id==CancelBinding||id==ClearBinding||(id>=PadFirst&&id<=PadLast))return command(id,model);
        }else if(pressed&15){
            if(conflict_)SetFocus(child(id==ConfirmBinding?CancelBinding:ConfirmBinding));
            else if(padSlot(capture_)){
                const auto delta=pressed&1?12:pressed&2?4:pressed&4?15:1;
                SetFocus(child(PadFirst+(id-PadFirst+delta)%16));
            }
        }
        return LauncherAction::None;
    }
    if(pressed&32)return editing_?LauncherAction::Cancel:LauncherAction::Quit;
    if(pressed&192)selectTab(DisplayTab+(tab_-DisplayTab+(pressed&64?2:1))%3,model);
    else if(id>=DisplayTab&&id<=GameplayTab&&(pressed&12))selectTab(DisplayTab+(id-DisplayTab+(pressed&4?2:1))%3,model);
    else if(id>=DisplayTab&&id<=GameplayTab&&(pressed&(2|16))){
        if(id!=tab_)selectTab(id,model);
        else SetFocus(child(tab_==DisplayTab?LauncherDisplay:tab_==ControlsTab?LauncherControls:LauncherTiming));
    }
    else if(id>=DisplayTab&&id<=GameplayTab&&(pressed&1))SetFocus(child(LauncherReset));
    else if(id==LauncherReset&&(pressed&2))SetFocus(child(tab_));
    else if(id==LauncherReset&&(pressed&1))SetFocus(child(editing_?LauncherPlay:LauncherDetails));
    else if((id==LauncherDisplay||id==LauncherControls||id==LauncherTiming)&&(pressed&1))SetFocus(child(tab_));
    else if(binding(id)&&(pressed&15)){
        int next=int(id)+(pressed&1?-4:pressed&2?4:pressed&4?-1:1);
        SetFocus(child(next<BindingFirst?(padSlot(id)?ResetPad:ResetKeys):next>BindingLast?TestInputs:unsigned(next)));
    }else if((id==ResetKeys||id==ResetPad)&&(pressed&14)){
        SetFocus(child(pressed&2?BindingFirst+(id==ResetPad?2:0):id==ResetPad?ResetKeys:ResetPad));
    }else if(pressed&1)selectFocus(-1);
    else if(pressed&2)selectFocus(1);
    else if((isCombo(id)||toggle(id))&&(pressed&(4|8|16))){
        change(model,id,(pressed&4)?-1:1);
        sync(model);
        return LauncherAction::RefreshDisplay;
    }
    else if(pressed&16)return command(id,model);
    return LauncherAction::None;
}
LauncherAction WindowsLauncher::poll(const DrivePad& pad,NativeLauncher& model){
    const auto down=padInputs(pad),fresh=down&~padDown_;
    if(down!=padDown_){
        const auto changed=down^padDown_;
        padDown_=down;
        refreshLights(0,changed);
    }
    const auto nav=displayPadNavigation(pad)|((down&(1u<<PadLB))?64:0)|((down&(1u<<PadRB))?128:0);
    if(waitPad_){previous_=nav;if(!down)waitPad_=false;return LauncherAction::None;}
    if(capture_&&padSlot(capture_)&&!conflict_){
        previous_=nav;
        for(unsigned code=1;code<=StickRight;++code)if(fresh&(1u<<code)){
            assign(code,model);
            waitPad_=true;
            break;
        }
        return LauncherAction::None;
    }
    return navigate(nav,model);
}
} // namespace scr::runtime
