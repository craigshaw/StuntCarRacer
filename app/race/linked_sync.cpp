#include "race/linked_race.h"
#include "state/native_checkpoint_io.h"
#include <algorithm>

namespace scr::runtime {
namespace {
using state::checkpoint::Writer;
using state::checkpoint::hash;

void fields(Writer& w,std::initializer_list<std::uint32_t> values){
    for(auto value:values)w.u32(value);
}
void time(Writer& w,PackedLapTime t){
    fields(w,{t.minutes,t.seconds,t.subseconds});
}
void suspended(Writer& w,const RaceTransitionState& s){
    fields(w,{s.frameBufferSyncMask,s.frameBufferToggle,s.restartCountdown,s.blinkCountdown,
        s.raceCompletionCheckFlag,s.outcomeFlags,s.gameExitFlag,s.networkInputSyncEnabled,
        s.pauseState,s.disableWheelUpdateFlag,s.messageActive,s.messageMode,s.messageIndex,s.resultsIcon,
        s.savedMessageActive,s.savedMessageMode,s.savedMessageIndex,s.bufferSelector,s.framesToWait,
        s.bufferToggleMirror,s.copperUpdatePending,s.displayUpdateFlag,s.holePosition,s.enginePitchDelta,
        s.wheelSpeed,s.dmaControl,s.frameBuffers,s.displayFrameBuffer,s.renderFrameBuffer,
        s.renderFrameBufferInset,s.pendingDisplayFrameBuffer,s.savedRandomSeed});
}
void encodeResult(Writer& w,const LinkedResult& r){
    fields(w,{unsigned(r.exit),r.outcome,r.winnerId,r.fastestId,r.displayFlags,r.bestLapHolder,
              r.bestRaceHolder,r.points[0],r.points[1],r.damageRemaining[0],r.damageRemaining[1]});
    w.bytes(r.lapRecordName.data(),r.lapRecordName.size());
    w.bytes(r.raceRecordName.data(),r.raceRecordName.size());
    for(auto t:r.times)time(w,t);
}
std::uint64_t memoryDigest(const NativeMemory& ram,const NativeMemory& fresh,NativeMemory& scratch){
    scratch=ram;
    // QTX and Woodpecker differ in loader code and preview text. Only
    // normalize the unchanged bytes at these exact loaded addresses. The
    // remaining ten payload differences at 0x1c09d are reset at startup
    // and are included verbatim, as are both RNGs and mutable bridge data.
    struct Range{unsigned start,size;};
    constexpr Range variants[]={{0xe716,2},{0xe71b,1},{0x5c966,8},{0x5ce94,5},{0x64383,23}};
    for(auto r:variants){
        if(!std::equal(ram.data()+r.start,ram.data()+r.start+r.size,fresh.data()+r.start))
            throw std::logic_error("Unexpected race write in import-specific data");
        std::fill_n(scratch.data()+r.start,r.size,std::uint8_t{});
    }
    return hash(scratch.data(),scratch.size());
}
} // namespace

std::uint64_t linkedStartupIdentity(const NativeMemory& fresh){
    auto scratch=std::make_unique<NativeMemory>();
    return memoryDigest(fresh,fresh,*scratch);
}

LinkedDigest LinkedRace::digest(const NativeMemory& fresh)const{
    // Diagnostics only. No C++ object representation, addresses, timers
    // from the host, local devices or renderer caches enter the comparison.
    LinkedDigest digest;
    Writer match;
    fields(match,{1,exchanges_,fixture_.track,fixture_.superLeague,bool(result_)});
    for(const auto& d:fixture_.drivers)
        fields(match,{unsigned(d.preset),d.damageRemaining,bool(d.savedSeed),d.savedSeed.value_or(0)});
    if(result_)encodeResult(match,*result_);
    digest.match=hash(match.data.data(),match.data.size());

    auto scratch=std::make_unique<NativeMemory>();
    for(unsigned i=0;i<2;++i){
        const auto& s=seat(i);
        const auto& sim=s.state;
        digest.memory[i]=memoryDigest(sim.ram,fresh,*scratch);
        Writer w;
        fields(w,{i,unsigned(s.phase),s.updates,s.controls,s.placementWaits,s.fadeWaits,s.spawn,
            s.inputs.held(),s.inputs.pending(),sim.restarts,sim.waitVblanks,unsigned(sim.outerAction),
            sim.trackFound,sim.controller.joy1dat,sim.controller.ciaPortA,sim.controller.ciaDataDirection,
            s.engine.pitchAccumulator,s.engine.savedPeriod,s.wheels.accumulator,s.wheels.phase,
            s.wheels.spritePointers[0],s.wheels.spritePointers[1],s.wheels.framesToWait,s.wheels.framesToWaitWhenFading});
        if(s.phase==LinkedPhase::paused)suspended(w,s.paused);
        const auto& car=s.sent;
        fields(w,{car.segment,car.progress,car.wheels[0],car.wheels[1],car.wheels[2],car.speed,car.roadPosition,
            car.requests.pause,car.requests.quit,car.requests.blink,car.requests.wreck,car.requests.startTimer,
            car.damageAndSide,car.displayDuration,car.frame});
        time(w,car.time);
        // Compare generated effects before either host mixes sound or draws.
        w.u32(std::uint32_t(sim.audioWrites.size()));
        for(const auto& write:sim.audioWrites)fields(w,{write.address,write.value});
        fields(w,{sim.particleFrameCounter,std::uint32_t(sim.particleDraws.size())});
        for(const auto& p:sim.particleDraws)fields(w,{p.x,p.y,p.index,p.dust,p.spawned});
        digest.driver[i]=hash(w.data.data(),w.data.size());
    }
    return digest;
}
} // namespace scr::runtime
