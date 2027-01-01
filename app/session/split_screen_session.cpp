#include "session/native_game_session.h"

namespace scr::runtime {
namespace {
using Phase=SplitScreenSession::Phase;
std::string preset(DriveControlPreset p){return p==DriveControlPreset::Original?"Original":"Modern";}
unsigned joinButtons(const SplitDevices& d){
    unsigned bits=d.keys[13]?16:0;
    for(unsigned i=0;i<4;++i)if(d.pads[i].connected&&(d.pads[i].buttons&0x1000))bits|=1u<<i;
    return bits;
}
}
SplitScreenSession::SplitScreenSession(DriveControlPreset p){
    for(auto& driver:fixture_.drivers)driver.preset=p;
}
NativeMenuRenderState SplitScreenSession::menuState()const{
    NativeMenuRenderState state;
    state.count=phase_==Phase::Setup?3:phase_==Phase::Results?2:1;
    state.selected=choice_;
    return state;
}
NativeMenuImage SplitScreenSession::image(const NativeMemory& m)const{
    if(phase_==Phase::Setup){
        const auto first=m.begin()+0x1edaa+16*fixture_.track;
        std::string track(first,first+15);
        return makeNativeChoiceImage(m,"Split Screen",{"Track   "+track,
            fixture_.superLeague?"League  Super":"League  Normal",
            "P1 controls   "+preset(fixture_.drivers[0].preset),"P2 controls   "+preset(fixture_.drivers[1].preset)},
            choice_,"Left / Right to change\nEnter or A to choose seats\nEsc or B to go back");
    }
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
void SplitScreenSession::prepare(Phase next){
    race_.reset();
    devices_.fill(empty);
    choice_=0;
    phase_=next;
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
bool SplitScreenSession::update(double elapsed,const NativeGameInput& held,NativeMenuInput pulse,
                                const std::vector<std::uint8_t>& payload,NativeGameUpdate& result){
    const auto& d=held.split;
    if(phase_==Phase::Setup||phase_==Phase::Results){
        if(pulse.back)return true;
        const auto last=menuState().count;
        if((pulse.controls&1)&&choice_)--choice_;
        if((pulse.controls&2)&&choice_<last)++choice_;
        for(unsigned i=0;i<=last;++i)if(pulse.numberedKeys&(1u<<i))choice_=i;
        if(phase_==Phase::Setup&&(pulse.controls&12)){
            if(choice_==0)fixture_.track=(fixture_.track+(pulse.controls&4?7:1))%8;
            else if(choice_==1)fixture_.superLeague=!fixture_.superLeague;
            else{
                auto& p=fixture_.drivers[choice_-2].preset;
                p=p==DriveControlPreset::Original?DriveControlPreset::Modern:DriveControlPreset::Original;
            }
        }
        if(pulse.controls&16){
            if(phase_==Phase::Results&&choice_==2)return true;
            prepare(phase_==Phase::Results&&choice_==1?Phase::Setup:Phase::Ready);
        }
        return false;
    }
    if(held.leaveRace||(phase_!=Phase::Racing&&pulse.back)){
        result.raceExited=bool(race_);
        prepare(Phase::Setup);
        return false;
    }
    for(auto& slot:devices_)if(slot<keyboard&&(!d.pads[slot].connected||(d.disconnected&(1u<<slot)))){
        slot=empty;
        if(race_)phase_=Phase::Reconnect;
        release();
    }
    if(d.blocked){release();return false;}
    if(phase_!=Phase::Racing){
        const auto down=joinButtons(d);
        const auto pressed=down&~previousJoin_;
        previousJoin_=down;
        // A pad that returns with A held must release before it can join.
        for(unsigned i=0;i<4;++i)if(!d.pads[i].connected)previousJoin_|=1u<<i;
        if(waitRelease_){
            if(!down&&neutral(d))waitRelease_=false;
            return false;
        }
        for(unsigned slot=0;slot<=keyboard;++slot)if(pressed&(1u<<slot)){
            if(slot!=keyboard&&(devices_[0]==slot||devices_[1]==slot))continue;
            if(devices_[0]==empty)devices_[0]=slot;
            else if(devices_[1]==empty)devices_[1]=slot;
        }
        if(devices_[0]==empty||devices_[1]==empty||!neutral(d))return false;
        if(!race_){
            race_=std::make_unique<SplitScreenRace>(*freshGameMemory(payload),payload,fixture_);
            result.raceStarted=true;
        }
        phase_=Phase::Racing;
        return false;
    }
    if(waitRelease_){
        if(neutral(d))waitRelease_=false;
        return false;
    }
    result.splitAudio=race_->advance(elapsed,controls(d));
    if(race_->race().result()){
        phase_=Phase::Results;
        choice_=0;
        result.raceExited=true;
    }
    return false;
}
} // namespace scr::runtime
