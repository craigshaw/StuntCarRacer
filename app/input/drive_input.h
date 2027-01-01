#pragma once
#include "presentation/presentation_interpolation.h"
#include <cstdint>
#include <array>

namespace scr::runtime {
struct DriveKeys {bool accelerate{},brake{},left{},right{},boost{};};
struct DrivePad {
    bool connected{};
    std::int16_t x{},y{};
    std::uint8_t leftTrigger{},rightTrigger{};
    std::uint16_t buttons{};
};
// Original digital control mask: gas1,brake2,left4,right8,boost16.
enum class DriveControlPreset { Original, Modern };
// Each action has two slots, ordered like the five bits of the race mask.
// Zero is unassigned. Keyboard slots hold Windows virtual-key codes.
using DriveSlots=std::array<unsigned,10>;
enum PadInput : unsigned {
    PadA=1,PadB,PadX,PadY,PadLT,PadRT,PadLB,PadRB,
    PadUp,PadDown,PadLeft,PadRight,StickUp,StickDown,StickLeft,StickRight
};
struct DriveBindings {
    DriveSlots keyboard{'W',38,'S',40,'A',37,'D',39,32,0};
    DriveSlots gamepad{StickUp,PadUp,StickDown,PadDown,StickLeft,PadLeft,StickRight,PadRight,PadA,PadRB};
    bool operator==(const DriveBindings& other)const noexcept{return keyboard==other.keyboard&&gamepad==other.gamepad;}
};
constexpr DriveBindings defaultBindings(DriveControlPreset preset){
    DriveBindings bindings;
    if(preset==DriveControlPreset::Modern)bindings.gamepad={PadRT,0,PadLT,0,StickLeft,PadLeft,StickRight,PadRight,PadA,PadRB};
    return bindings;
}
bool bindableKey(unsigned key)noexcept;
bool validBindings(const DriveSlots&,bool gamepad)noexcept;
unsigned padInputs(const DrivePad&)noexcept;
unsigned mapBoundDriveControls(const std::array<bool,256>&,const DrivePad&,const DriveBindings&)noexcept;
// The development viewer retains its combined stick/trigger mapping.
unsigned mapDriveControls(const DriveKeys&,const DrivePad&) noexcept;
unsigned mapDriveControls(const DriveKeys&,const DrivePad&,DriveControlPreset) noexcept;
unsigned resolveDriveControls(unsigned mask) noexcept;
class DriveInputLatch {
public:
    void sample(unsigned mask) noexcept {held_=mask&31;pending_|=held_;}
    unsigned consume(DriveControlPreset preset=DriveControlPreset::Original) noexcept {
        // Modern gas follows the current held state. Retain short pulses for
        // other actions, but never replay gas after the trigger was released.
        const auto pending=pending_&(preset==DriveControlPreset::Modern?30u:31u);
        const auto result=resolveDriveControls(held_|pending);pending_=0;return result;
    }
    void clear() noexcept {held_=pending_=0;}
    unsigned held()const noexcept{return held_;}
    unsigned pending()const noexcept{return pending_;}
private:unsigned held_{},pending_{};
};
class FixedDriveClock {
public:
    // Long stalls admit at most8 ordinary ticks. No enlarged physics timestep.
    unsigned advance(double elapsed);
    double fraction() const noexcept {return accumulator_/gameplayTickSeconds;}
    void reset() noexcept {accumulator_=0;}
private:double accumulator_{};
};
} // namespace scr::runtime
