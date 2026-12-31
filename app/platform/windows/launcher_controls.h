#pragma once
#include "platform/windows/launcher.h"

namespace scr::runtime::launcher {
constexpr COLORREF background=RGB(16,21,28),panel=RGB(28,35,44),ink=RGB(241,242,235),muted=RGB(172,184,197),
    line=RGB(53,65,79),amber=RGB(239,186,75),green=RGB(146,211,168);
constexpr unsigned displayIds[]{LauncherDisplay,LauncherView,LauncherScaling,LauncherScaleDetail,LauncherMotion,LauncherRollCage};
constexpr unsigned gameplayIds[]{LauncherTiming,LauncherGhost,LauncherNavigation};
constexpr const wchar_t* actions[]{L"Accelerate",L"Brake",L"Steer left",L"Steer right",L"Boost"};
inline bool toggle(unsigned id){return id==LauncherMotion||id==LauncherRollCage||id==LauncherGhost;}
inline bool isCombo(unsigned id){
    return id==LauncherDisplay||id==LauncherScaling||id==LauncherControls||id==LauncherNavigation||
        id==LauncherView||id==LauncherTiming||id==LauncherScaleDetail;
}
inline bool binding(unsigned id){return id>=BindingFirst&&id<=BindingLast;}
inline bool padSlot(unsigned id){return binding(id)&&(id-BindingFirst)%4>=2;}
inline unsigned slot(unsigned id){return (id-BindingFirst)/4*2+(id-BindingFirst)%2;}
inline unsigned codeAt(const DriveBindings& bindings,unsigned id){
    return (padSlot(id)?bindings.gamepad:bindings.keyboard)[slot(id)];
}
std::wstring inputName(unsigned code,bool pad);
} // namespace scr::runtime::launcher
