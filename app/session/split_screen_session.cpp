#include "session/native_game_session.h"

namespace scr::runtime {
namespace {
constexpr unsigned keyboard=SplitSeries::keyboard,empty=SplitSeries::empty;
unsigned joinButtons(const SplitDevices& d){
    unsigned bits=d.keys[13]?16:0;
    for(unsigned i=0;i<4;++i)if(d.pads[i].connected&&(d.pads[i].buttons&0x1000))bits|=1u<<i;
    return bits;
}
}
bool SplitSeries::detachMissing(const SplitDevices& d)noexcept{
    bool lost=false;
    for(auto& slot:devices)if(slot<keyboard&&(!d.pads[slot].connected||(d.disconnected&(1u<<slot)))){
        slot=empty;
        lost=true;
    }
    return lost;
}
NativeMenuRenderState SplitScreenSession::menuState()const{
    if(phase_==Phase::Results)return resultMenuState(choice_);
    NativeMenuRenderState state;
    state.count=1;
    state.selected=choice_;
    return state;
}
NativeMenuImage SplitScreenSession::image(const NativeMemory& m)const{
    if(phase_==Phase::Results)
        return singleRaceResults(m,*race_->race().result(),{"Player 1","Player 2"},series_.totals,choice_,
            choice_==raceAgainRow?"Return to track selection":"End session and clear points");
    const auto& devices=series_.devices;
    std::vector<std::string> rows;
    for(unsigned i=0;i<2;++i){
        const auto slot=devices[i];
        rows.push_back("Player "+std::to_string(i+1)+"  "+(slot==empty?"Join now":slot==keyboard?"Keyboard":"Controller "+std::to_string(slot+1)));
    }
    const bool full=series_.full();
    const std::string help=phase_==Phase::Reconnect?"":"Up / Down selects a seat\n";
    return makeNativeChoiceImage(m,full?"Ready to race":phase_==Phase::Reconnect?"Paused - rejoin":"Choose seats",
        rows,choice_,full?"Release controls to race":
        help+"Press A on each controller\nEnter once per keyboard seat\nShared P1   WASD + Space\nShared P2   Arrow keys + Ctrl",
        phase_==Phase::Reconnect?"Esc or B to end race":"Esc or B for track selection",full);
}
void SplitScreenSession::release()noexcept{
    waitRelease_=true;
    blockedInputs_={};
    if(race_)race_->release();
}
std::array<LinkedInput,2> SplitScreenSession::controls(const SplitDevices& d)const{
    const auto& devices=series_.devices;
    std::array<LinkedInput,2> input{};
    for(unsigned i=0;i<2;++i){
        const auto slot=devices[i];
        if(slot==empty)continue;
        const auto& bindings=d.bindings[unsigned(fixture_.drivers[i].preset)];
        if(slot!=keyboard){
            input[i].mask=mapBoundDriveControls({},d.pads[slot],bindings);
            input[i].quit=(d.pads[slot].buttons&0x20)!=0;
        }else if(devices[1-i]==keyboard){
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
    for(auto slot:series_.devices)if(slot<keyboard&&(padInputs(d.pads[slot])||(d.pads[slot].buttons&0x30)))return false;
    for(auto input:controls(d))if(input.mask||input.quit)return false;
    return true;
}
SplitScreenSession::Action SplitScreenSession::update(double elapsed,const NativeGameInput& held,NativeMenuInput pulse,
                                const std::vector<std::uint8_t>& payload,NativeGameUpdate& result){
    const auto& d=held.split;
    auto& devices=series_.devices;
    if(series_.detachMissing(d)&&phase_!=Phase::Results){
        choice_=series_.openSeat();
        if(race_)phase_=Phase::Reconnect;
        release();
    }
    if(phase_==Phase::Results){
        switch(updateResultMenu(choice_,pulse)){
        case ResultAction::Again:return Action::Setup;
        case ResultAction::End:return Action::Multiplayer;
        case ResultAction::None:return Action::None;
        }
    }
    if(held.leaveRace||(phase_!=Phase::Racing&&pulse.back)){
        result.raceExited=bool(race_);
        return Action::Setup;
    }
    if(d.blocked){release();return Action::None;}
    if(phase_!=Phase::Racing){
        const auto down=joinButtons(d);
        const auto pressed=down&~previousJoin_;
        previousJoin_=down;
        // A pad that returns with A held must release before it can join.
        for(unsigned i=0;i<4;++i)if(!d.pads[i].connected)previousJoin_|=1u<<i;
        if(waitRelease_){
            if(down||!neutral(d))return Action::None;
            waitRelease_=false;
        }
        if(phase_==Phase::Ready&&!series_.full())choice_=multiplayerChoice(menuState(),pulse);
        for(unsigned slot=0;slot<=keyboard;++slot)if(pressed&(1u<<slot)){
            if(slot!=keyboard&&(devices[0]==slot||devices[1]==slot))continue;
            if(devices[choice_]!=empty)choice_=1-choice_;
            if(devices[choice_]==empty)devices[choice_]=slot;
            if(devices[1-choice_]==empty)choice_=1-choice_;
        }
        if(!series_.full()||!neutral(d))return Action::None;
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
        choice_=raceAgainRow;
        result.raceExited=true;
    }
    return Action::None;
}
} // namespace scr::runtime
