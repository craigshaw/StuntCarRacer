#include "input/drive_input.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace scr::runtime {
bool bindableKey(unsigned key)noexcept{
    // Keep host shortcuts, window management and capture commands available.
    if(key=='F'||key=='I'||key=='M'||key=='P'||key==0x70||key==0x79||key==0x7a)return false;
    return (key>='A'&&key<='Z')||(key>='0'&&key<='9')||(key>=0x60&&key<=0x87)||
        (key>=0x20&&key<=0x28)||(key>=0xba&&key<=0xc0)||(key>=0xdb&&key<=0xdf)||
        key==0xe2||key==0x10||key==0x11||key==8||key==13||key==0x2d;
}
bool validBindings(const DriveSlots& slots,bool gamepad)noexcept{
    for(unsigned i=0;i<slots.size();++i){
        const auto code=slots[i];
        if(!code){if(!slots[i^1])return false;continue;}
        if(gamepad?code>StickRight:!bindableKey(code))return false;
        for(unsigned n=0;n<i;++n)if(slots[n]==code)return false;
    }
    return true;
}
unsigned padInputs(const DrivePad& pad)noexcept{
    if(!pad.connected)return 0;
    const auto buttons=pad.buttons;
    unsigned mask=((buttons>>12)&15)<<PadA|((buttons>>8)&3)<<PadLB|(buttons&15)<<PadUp;
    if(pad.leftTrigger>30)mask|=1u<<PadLT;
    if(pad.rightTrigger>30)mask|=1u<<PadRT;
    if(pad.y>7849)mask|=1u<<StickUp;
    if(pad.y<-7849)mask|=1u<<StickDown;
    if(pad.x<-7849)mask|=1u<<StickLeft;
    if(pad.x>7849)mask|=1u<<StickRight;
    return mask;
}
unsigned mapBoundDriveControls(const std::array<bool,256>& keys,const DrivePad& pad,const DriveBindings& bindings)noexcept{
    unsigned mask=0;
    const auto down=padInputs(pad);
    for(unsigned i=0;i<bindings.keyboard.size();++i){
        const auto key=bindings.keyboard[i],button=bindings.gamepad[i];
        if((key&&key<keys.size()&&keys[key])||(button<=StickRight&&(down&(1u<<button))))mask|=1u<<(i/2);
    }
    return resolveDriveControls(mask);
}
unsigned resolveDriveControls(unsigned mask) noexcept {
    mask&=31;if(mask&2)mask&=~1u;if((mask&12)==12)mask&=~12u;return mask;
}
namespace {
unsigned mapControls(const DriveKeys& keys,const DrivePad& pad,bool stickThrottle,bool triggerThrottle) noexcept {
    bool gas=keys.accelerate,brake=keys.brake,left=keys.left,right=keys.right,boost=keys.boost;
    if(pad.connected){
        gas=gas||(triggerThrottle&&pad.rightTrigger>30)||(stickThrottle&&(pad.y>7849||(pad.buttons&1)));
        brake=brake||(triggerThrottle&&pad.leftTrigger>30)||(stickThrottle&&(pad.y<-7849||(pad.buttons&2)));
        left=left||pad.x<-7849||(pad.buttons&4);right=right||pad.x>7849||(pad.buttons&8);
        boost=boost||(pad.buttons&0x1200);
    }
    return resolveDriveControls((gas?1u:0u)|(brake?2u:0u)|(left?4u:0u)|(right?8u:0u)|(boost?16u:0u));
}
}
unsigned mapDriveControls(const DriveKeys& keys,const DrivePad& pad) noexcept {
    return mapControls(keys,pad,true,true);
}
unsigned mapDriveControls(const DriveKeys& keys,const DrivePad& pad,DriveControlPreset preset) noexcept {
    return mapControls(keys,pad,preset==DriveControlPreset::Original,preset==DriveControlPreset::Modern);
}
unsigned FixedDriveClock::advance(double elapsed){
    if(!std::isfinite(elapsed)||elapsed<0)throw std::invalid_argument("Live elapsed time must be finite and nonnegative");
    accumulator_+=std::min(elapsed,8*gameplayTickSeconds);
    const auto steps=unsigned(std::floor((accumulator_+1e-12)/gameplayTickSeconds));
    accumulator_=std::max(0.0,accumulator_-steps*gameplayTickSeconds);return steps;
}
} // namespace scr::runtime
