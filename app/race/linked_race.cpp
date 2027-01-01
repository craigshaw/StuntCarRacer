#include "race/linked_race.h"
#include "race/native_race_initialization.h"
#include "session/native_multiplayer_state.h"
#include "state/linked_exchange_adapter.h"
#include "state/wheel_animation_adapter.h"
#include <algorithm>

namespace scr::runtime {
namespace {
namespace trans=state::transitions;
using state::memory::readWord;
using Byte=std::uint8_t;
using Action=RaceTransitionAction;
void grid(NativeMemory& r,const LinkedFixture& fixture,unsigned index) {
    // Fresh championship-style time banks, with no career or Hall import.
    r[0x5eb76]=1;
    initializeNativeMultiplayerTrack(r);
    r[0x57c3c]=index?0x40:0x80;
    r[0x1c9d0]=fixture.superLeague?11:0;
    r[0x1ca27]=r[0x5eb79]=index?10:11;
    r[0x1ca28]=r[0x1ca29]=index?11:10;
    r[0x1ca22]=0x80;
    for(unsigned i=0;i<2;++i)r[0x1ca36+11-i]=Byte(fixture.drivers[i].damageRemaining);
    const auto seed=fixture.drivers[index].savedSeed;
    if(seed)state::memory::writeLong(r,0x636b8,*seed);
    initializeNativeTrack(r,fixture.track);
    if(state::drawBridge::animate(r).geometryUpdated)rebuildNativeTrackGeometryCache(r);
    prepareNativeRaceGrid(r);
}
}
LinkedSeat::LinkedSeat(const NativeMemory& grid)
    :state(grid,Simulation::Mode::linked),engine{readWord(grid,0x1bc34),readWord(grid,0xf472)},
     spawn(grid[0x1ca1b]),wheels(state::wheelAnimation::readState(grid.data())) {}

LinkedRace::LinkedRace(const NativeMemory& fresh,const LinkedFixture& fixture,SeatOrder order)
    :fixture_(fixture) {
    if(fixture.track>=8||fresh[0x57c3c]||fresh[0x5eb76])throw std::invalid_argument("Expected fresh game and original circuit");
    for(const auto& d:fixture.drivers) {
        if(d.damageRemaining>10)throw std::invalid_argument("Invalid damage allowance");
        if(d.preset!=DriveControlPreset::Original&&d.preset!=DriveControlPreset::Modern)
            throw std::invalid_argument("Invalid control preset");
    }
    if(order==SeatOrder::secondThenFirst)std::swap(order_[0],order_[1]);
    engineData_=generateEngineSamples(fresh.data()+originalEngineSampleAddress,originalEngineSampleBytes);
    wheelData_=state::wheelAnimation::readData(fresh.data());
    for(auto i:order_){
        auto memory=std::make_unique<NativeMemory>(fresh);
        grid(*memory,fixture,i);
        seats_[i]=std::make_unique<LinkedSeat>(*memory);
    }
}
bool LinkedRace::paused() const {
    return seat(0).phase==LinkedPhase::paused||seat(1).phase==LinkedPhase::paused;
}
void LinkedRace::send(unsigned i,LinkedInput input) {
    auto& seat=*seats_[i];
    auto& sim=seat.state;
    seat.inputs.sample(input.mask);
    if(seat.phase!=LinkedPhase::driving)sim.audioWrites.clear();
    sim.outerAction=Action::continueTick;
    if(seat.phase==LinkedPhase::placement)sim.beginPlacement(seat.spawn);
    else if(seat.phase==LinkedPhase::secondPlacement)sim.physicsStage();
    else {
        const auto preset=fixture_.drivers[i].preset;
        seat.controls=seat.inputs.consume(preset);
        ++seat.updates;
        sim.begin(seat.controls);
        if(preset==DriveControlPreset::Modern&&!(seat.controls&1))sim.ram[0x1bba8]=0;
        sim.controlsStage();
        sim.physicsStage();
        sim.engineStage();
    }
    sim.playerProgressStage();
    seat.sent=state::link::capture(sim.ram,input.pause,input.quit);
}
void LinkedRace::interrupts(LinkedSeat& seat) {
    // Like RaceScene, keep all presentation interrupts off the gameplay RAM.
    const auto& r=seat.state.ram;
    const auto inputs=state::wheelAnimation::readInputs(r.data());
    seat.wheels.framesToWait=r[0x616d8];
    seat.wheels.framesToWaitWhenFading=r[0x616da];
    seat.frame.wheels[0]=seat.wheels;
    auto pitch=state::effects::readInputs(r);
    pitch.enginePitchAccumulator=seat.engine.pitchAccumulator;
    DrivingEffectsState effects{};
    updateEnginePitch(pitch,effects);
    const EngineAudioInputs engine{effects.enginePitchDelta,readWord(r,0x69ede),r[0x5b646],r[0x1bb63]};
    for(unsigned n=1;n<=6;++n) {
        (void)updateWheelVblank(wheelData_,inputs,seat.wheels);
        (void)updateEngineAudio(engineData_,engine,seat.engine);
        seat.frame.wheels[n]=seat.wheels;
    }
}
void LinkedRace::receive(unsigned i,const LinkedObserver& observe) {
    auto& seat=*seats_[i];
    auto& sim=seat.state;
    auto& r=sim.ram;
    const auto& other=seats_[1-i]->sent;
    state::link::importProgress(sim,other);
    seat.previous=seat.frame;
    auto& frame=seat.frame;
    frame.progress=state::trackProgress::readState(r);
    if(!sim.trackFound)frame.progress.renderIndex=0;
    frame.behindSegment=r[0x1bba6];
    frame.behindProgress=readWord(r,0x1bc24);
    frame.minimumBoundary=readWord(r,0x63ede);
    frame.bridgePhase=r[0x1bbb0];frame.bridgeActive=r[0x1bb3f];
    if(observe)observe(i,LinkedBoundary::nearRoad,seat);
    state::link::importCar(r,other);
    if(observe)observe(i,LinkedBoundary::received,seat);
    state::link::positionOpponent(sim);
    if(observe)observe(i,LinkedBoundary::scene,seat);
    sim.groundStage();
    sim.wheelsStage();
    const bool driving=seat.phase==LinkedPhase::driving;
    if(driving){sim.bridgeStage();sim.speedometerStage();sim.damageStage();}
    sim.timingStage();
    if(observe)observe(i,LinkedBoundary::timed,seat);
    if(!driving) {
        frame.wheels.fill(seat.wheels);
        const bool second=seat.phase==LinkedPhase::secondPlacement;
        --r[0x1bbac];
        if(second)sim.speedometerStage();
        seat.placementWaits+=r[0x616d8];
        sim.swapStage();
        if(second){seat.fadeWaits+=r[0x616d8];sim.finishPlacement();}
        seat.phase=second?LinkedPhase::driving:LinkedPhase::secondPlacement;
        return;
    }
    sim.distanceStage();
    interrupts(seat);
    auto in=trans::readInputs(r.data());
    auto s=trans::readState(r.data());
    const auto end=inspectRaceEnd(in,s);
    trans::writeState(r.data(),s);
    sim.swapStage();
    s=trans::readState(r.data());
    if(end.action==Action::raceEnd) {
        sim.outerAction=finishRaceEnd(s).action;
        trans::writeState(r.data(),s);
        sim.disableAudio();
        return;
    }
    in.pausePressed=r[0x1bba5]!=0;
    const auto pause=beginRacePause(in,s);
    trans::writeState(r.data(),s);
    if(pause.action==Action::pauseWait) {
        seat.paused=s;
        seat.phase=LinkedPhase::paused;
        sim.outerAction=Action::pauseWait;
        sim.disableAudio();
    } else afterPause(seat);
}
void LinkedRace::afterPause(LinkedSeat& seat) {
    auto& sim=seat.state;
    auto& r=sim.ram;
    auto in=trans::readInputs(r.data());
    in.quitPressed=r[0x1bb64]!=0;
    auto s=trans::readState(r.data());
    const auto e=continueRaceTransition(in,s);
    trans::writeState(r.data(),s);
    sim.outerAction=e.action;
    if(e.action==Action::restartRace) {
        sim.disableAudio();
        seat.phase=LinkedPhase::placement;
        seat.spawn=e.restartSegment;
    }
}
void LinkedRace::resume() {
    if(!paused()||result_)return;
    for(auto& seat:seats_) {
        auto& sim=seat->state;
        sim.ram[0x1bba5]=0;
        sim.ram[0x1bba4]=0;
        seat->inputs.clear();
        if(seat->phase!=LinkedPhase::paused)continue;
        resumeRacePause(seat->paused);
        trans::writeState(sim.ram.data(),seat->paused);
        sim.sounds({7});sim.engineStage();
        seat->phase=LinkedPhase::driving;
        afterPause(*seat);
    }
    finish();
}
bool LinkedRace::step(const std::array<LinkedInput,2>& inputs,const LinkedObserver& observe) {
    if(paused()||result_)return false;
    for(auto input:inputs)if(input.mask>31)throw std::invalid_argument("Invalid linked control mask");
    for(auto i:order_)send(i,inputs[i]);
    for(auto i:order_)receive(i,observe);
    ++exchanges_;
    finish();
    return true;
}
void LinkedRace::finish() {
    const auto action=seat(0).state.outerAction;
    if(action!=Action::raceEnd&&action!=Action::quit)return;
    for(auto& seat:seats_) {
        state::link::saveExit(seat->state.ram);
        seat->state.disableAudio();
        seat->phase=LinkedPhase::finished;
    }
    // Keep the two pre-transfer exit states for inspection. Consumers get
    // one score and one set of record data, always from role 0x80.
    const auto& a=seat(0).state.ram;
    const auto times=state::timing::readState(a.data());
    auto& result=result_.emplace();
    result.exit=action;
    result.outcome=times.outcomeFlags;
    result.times=times.times;
    result.displayFlags=times.displayFlags;
    result.bestLapHolder=times.bestLapHolder;
    result.bestRaceHolder=times.bestRaceHolder;
    result.lapRecordName=times.lapRecordName;
    result.raceRecordName=times.raceRecordName;
    const unsigned winner=(result.outcome>>7)&1,fastest=(result.outcome>>6)&1;
    result.winnerId=seat(winner).state.ram[0x5eb79];
    result.fastestId=seat(fastest).state.ram[0x5eb79];
    result.points[winner]+=2;
    ++result.points[fastest];
    result.damageRemaining={a[0x1ca41],a[0x1ca40]};
}
} // namespace scr
