#include "session/native_game_session.h"

namespace scr::runtime {
namespace {
using Phase=SplitScreenSession::Phase;
unsigned joinButtons(const SplitDevices& d){
    unsigned bits=d.keys[13]?16:0;
    for(unsigned i=0;i<4;++i)if(d.pads[i].connected&&(d.pads[i].buttons&0x1000))bits|=1u<<i;
    return bits;
}
}
NativeMenuRenderState SplitScreenSession::menuState()const{
    NativeMenuRenderState state;
    state.count=phase_==Phase::Results?2:1;
    state.selected=choice_;
    return state;
}
NativeMenuImage SplitScreenSession::image(const NativeMemory& m)const{
    if(phase_==Phase::Results){
        const auto& r=*race_->race().result();
        const auto winner=1+((r.outcome>>7)&1),fastest=1+((r.outcome>>6)&1);
        const auto detail=r.exit==RaceTransitionAction::quit?"P"+std::to_string(3-winner)+" retired":
            "Fastest lap   P"+std::to_string(fastest);
        return makeNativeChoiceImage(m,"Player "+std::to_string(winner)+" wins",{"Rematch","Change setup","Multiplayer"},
            choice_,detail+"\nPoints   P1 "+std::to_string(r.points[0])+"   P2 "+std::to_string(r.points[1]));
    }
    std::vector<std::string> rows;
    for(auto slot:devices_)rows.push_back(slot==empty?"Press to join":slot==keyboard?"Keyboard":"Controller "+std::to_string(slot+1));
    const bool full=devices_[0]!=empty&&devices_[1]!=empty;
    return makeNativeChoiceImage(m,phase_==Phase::Reconnect?"Paused - rejoin":"Choose seats",
        rows,devices_[0]==empty?0:1,full?"Release controls to race":
        "Press A on each controller\nEnter once per keyboard seat\nShared P1   WASD + Space\nShared P2   Arrow keys + Ctrl",
        phase_==Phase::Reconnect?"Esc or B to end race":"Esc or B for setup",full);
}
void SplitScreenSession::release()noexcept{
    waitRelease_=true;
    if(race_)race_->release();
}
void SplitScreenSession::rematch(){
    race_.reset();
    devices_.fill(empty);
    choice_=0;
    phase_=Phase::Ready;
    release();
}
std::array<LinkedInput,2> SplitScreenSession::controls(const SplitDevices& d)const{
    std::array<LinkedInput,2> input{};
    for(unsigned i=0;i<2;++i){
        const auto slot=devices_[i];
        if(slot==empty)continue;
        const auto& bindings=d.bindings[unsigned(fixture_.drivers[i].preset)];
        if(slot!=keyboard){
            input[i].mask=mapBoundDriveControls({},d.pads[slot],bindings);
            input[i].quit=(d.pads[slot].buttons&0x20)!=0;
        }else if(devices_[1-i]==keyboard){
            const auto& k=d.keys;
            const DriveKeys keys=i?DriveKeys{k[38],k[40],k[37],k[39],k[17]}:
                                   DriveKeys{k['W'],k['S'],k['A'],k['D'],k[32]};
            input[i].mask=mapDriveControls(keys,{});
        }else input[i].mask=mapBoundDriveControls(d.keys,{},bindings);
    }
    return input;
}
bool SplitScreenSession::neutral(const SplitDevices& d)const{
    if(d.blocked||d.keys[13])return false;
    for(auto slot:devices_)if(slot<keyboard&&(padInputs(d.pads[slot])||(d.pads[slot].buttons&0x30)))return false;
    for(auto input:controls(d))if(input.mask||input.quit)return false;
    return true;
}
SplitScreenSession::Action SplitScreenSession::update(double elapsed,const NativeGameInput& held,NativeMenuInput pulse,
                                const std::vector<std::uint8_t>& payload,NativeGameUpdate& result){
    const auto& d=held.split;
    if(phase_==Phase::Results){
        if(pulse.back)return Action::Multiplayer;
        const auto last=menuState().count;
        if((pulse.controls&1)&&choice_)--choice_;
        if((pulse.controls&2)&&choice_<last)++choice_;
        for(unsigned i=0;i<=last;++i)if(pulse.numberedKeys&(1u<<i))choice_=i;
        if(pulse.controls&16){
            if(choice_==2)return Action::Multiplayer;
            if(choice_==1)return Action::Setup;
            rematch();
        }
        return Action::None;
    }
    if(held.leaveRace||(phase_!=Phase::Racing&&pulse.back)){
        result.raceExited=bool(race_);
        return Action::Setup;
    }
    for(auto& slot:devices_)if(slot<keyboard&&(!d.pads[slot].connected||(d.disconnected&(1u<<slot)))){
        slot=empty;
        if(race_)phase_=Phase::Reconnect;
        release();
    }
    if(d.blocked){release();return Action::None;}
    if(phase_!=Phase::Racing){
        const auto down=joinButtons(d);
        const auto pressed=down&~previousJoin_;
        previousJoin_=down;
        // A pad that returns with A held must release before it can join.
        for(unsigned i=0;i<4;++i)if(!d.pads[i].connected)previousJoin_|=1u<<i;
        if(waitRelease_){
            if(!down&&neutral(d))waitRelease_=false;
            return Action::None;
        }
        for(unsigned slot=0;slot<=keyboard;++slot)if(pressed&(1u<<slot)){
            if(slot!=keyboard&&(devices_[0]==slot||devices_[1]==slot))continue;
            if(devices_[0]==empty)devices_[0]=slot;
            else if(devices_[1]==empty)devices_[1]=slot;
        }
        if(devices_[0]==empty||devices_[1]==empty||!neutral(d))return Action::None;
        if(!race_){
            race_=std::make_unique<SplitScreenRace>(*freshGameMemory(payload),payload,fixture_);
            result.raceStarted=true;
        }
        phase_=Phase::Racing;
        return Action::None;
    }
    if(waitRelease_){
        if(neutral(d))waitRelease_=false;
        return Action::None;
    }
    result.splitAudio=race_->advance(elapsed,controls(d));
    if(race_->race().result()){
        phase_=Phase::Results;
        choice_=0;
        result.raceExited=true;
    }
    return Action::None;
}
} // namespace scr::runtime
