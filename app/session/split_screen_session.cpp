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
    state.count=editing()?0:1;
    state.selected=editing()?0:choice_;
    return state;
}
NativeMenuImage SplitScreenSession::image(const NativeMemory& m)const{
    if(editing())return driver_.image(m,"Player "+std::to_string(choice_+1)+" driver");
    if(phase_==Phase::Results){
        const auto& r=*race_->race().result();
        const unsigned winner=(r.outcome>>7)&1,fastest=(r.outcome>>6)&1;
        const auto detail=r.exit==RaceTransitionAction::quit?series_.name(1-winner)+" retired":
            "Fastest lap   "+series_.name(fastest);
        const auto score=[&](unsigned i){
            return series_.name(i)+"   "+std::to_string(series_.totals[i])+"  +"+std::to_string(r.points[i]);
        };
        return makeNativeChoiceImage(m,series_.name(winner)+" wins",{"Rematch","Multiplayer"},
            choice_,detail+"\nTotal points   + this race\n"+score(0)+"\n"+score(1));
    }
    std::vector<std::string> rows;
    for(unsigned i=0;i<2;++i){
        const auto slot=devices_[i];
        rows.push_back(series_.name(i)+"  "+(slot==empty?"Join now":slot==keyboard?"Keyboard":"Controller "+std::to_string(slot+1)));
    }
    const bool full=devices_[0]!=empty&&devices_[1]!=empty;
    const std::string help=phase_==Phase::Reconnect?"":"Up/Down seat   Left/Right name\n";
    return makeNativeChoiceImage(m,phase_==Phase::Reconnect?"Paused - rejoin":"Choose seats",
        rows,choice_,full?"Release controls to race":
        help+"Press A on each controller\nEnter once per keyboard seat\nShared P1   WASD + Space\nShared P2   Arrow keys + Ctrl",
        phase_==Phase::Reconnect?"Esc or B to end race":"Esc or B for setup",full);
}
void SplitScreenSession::release()noexcept{
    waitRelease_=true;
    blockedInputs_={};
    if(race_)race_->release();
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
    if(editing()){
        if(pulse.back||driver_.update(pulse,held.textChar,series_.names[choice_])){
            phase_=Phase::Ready;
            release();
        }
        return Action::None;
    }
    if(phase_==Phase::Results){
        if(pulse.back)return Action::Multiplayer;
        const auto last=menuState().count;
        if((pulse.controls&1)&&choice_)--choice_;
        if((pulse.controls&2)&&choice_<last)++choice_;
        for(unsigned i=0;i<=last;++i)if(pulse.numberedKeys&(1u<<i))choice_=i;
        if(pulse.controls&16)return choice_?Action::Multiplayer:Action::Setup;
        return Action::None;
    }
    if(held.leaveRace||(phase_!=Phase::Racing&&pulse.back)){
        result.raceExited=bool(race_);
        return Action::Setup;
    }
    for(auto& slot:devices_)if(slot<keyboard&&(!d.pads[slot].connected||(d.disconnected&(1u<<slot)))){
        slot=empty;
        choice_=devices_[0]==empty?0:1;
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
        if(phase_==Phase::Ready&&(devices_[0]==empty||devices_[1]==empty)){
            if((pulse.controls&1)||(pulse.numberedKeys&1))choice_=0;
            if((pulse.controls&2)||(pulse.numberedKeys&2))choice_=1;
            if(pulse.controls&12){
                driver_.open(series_.names[choice_]);
                phase_=Phase::Name;
                return Action::None;
            }
        }
        for(unsigned slot=0;slot<=keyboard;++slot)if(pressed&(1u<<slot)){
            if(slot!=keyboard&&(devices_[0]==slot||devices_[1]==slot))continue;
            if(devices_[choice_]!=empty)choice_=1-choice_;
            if(devices_[choice_]==empty)devices_[choice_]=slot;
            if(devices_[1-choice_]==empty)choice_=1-choice_;
        }
        if(devices_[0]==empty||devices_[1]==empty||!neutral(d))return Action::None;
        if(!race_){
            race_=std::make_unique<SplitScreenRace>(*freshGameMemory(payload),payload,fixture_);
            result.raceStarted=true;
        }
        phase_=Phase::Racing;
        return Action::None;
    }
    // Resume both clocks even if one driver is holding a trigger or the
    // menu confirm button. Each held action rearms on its own release.
    auto input=controls(d);
    if(waitRelease_){blockedInputs_=input;waitRelease_=false;}
    for(unsigned i=0;i<2;++i){
        auto& blocked=blockedInputs_[i];
        blocked.mask&=input[i].mask;
        blocked.quit=blocked.quit&&input[i].quit;
        input[i].mask&=~blocked.mask;
        input[i].quit=input[i].quit&&!blocked.quit;
    }
    result.splitAudio=race_->advance(elapsed,input);
    if(const auto& score=race_->race().result()){
        for(unsigned i=0;i<2;++i)series_.totals[i]+=score->points[i];
        phase_=Phase::Results;
        choice_=0;
        result.raceExited=true;
    }
    return Action::None;
}
} // namespace scr::runtime
