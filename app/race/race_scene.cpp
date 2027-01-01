#include "race/race_scene.h"
#include "race/linked_race.h"
#include "session/native_multiplayer_state.h"
#include "presentation/scene_commands.h"
#include "state/track_mesh_adapter.h"
#include "input/drive_input.h"
#include "assets/native_startup.h"
#include "presentation/native_menu_render.h"
#include "state/replay_io.h"
#include "state/race_selection_adapter.h"
#include "state/near_track_geometry_adapter.h"
#include "state/opponent_car_adapter.h"
#include "state/wheel_animation_adapter.h"
#include "state/human_timing_adapter.h"
#include "race/hall_race_recording.h"
#include <algorithm>
#include <cmath>
#include <chrono>
#include <fstream>
#include <iterator>
#include <memory>
#include <sstream>
#include <stdexcept>

namespace scr::runtime {
namespace {
std::vector<std::uint8_t> readFile(const std::filesystem::path& path) {
    std::ifstream stream(path,std::ios::binary);
    if(!stream)throw std::runtime_error("Cannot read replay input: "+path.string());
    return {std::istreambuf_iterator<char>(stream),std::istreambuf_iterator<char>()};
}
std::vector<std::string> columns(std::string line) {
    if(!line.empty()&&line.back()=='\r')line.pop_back();
    std::vector<std::string> values;std::istringstream stream(line);std::string value;
    while(std::getline(stream,value,','))values.push_back(value);return values;
}
void writeTraceRow(std::ostream& out,const state::replay::Ram& ram,const RaceFrame& frame,bool quit) {
    state::replay::traceRow(out,ram,frame.tick,frame.controls,0,frame.action,frame.restarts,quit);
}
std::string formatTraceRow(const state::replay::Ram& ram,const RaceFrame& frame,bool quit) {
    std::ostringstream row;
    writeTraceRow(row,ram,frame,quit);
    return row.str();
}
void littleWord(std::ostream& out,std::uint16_t value){out.put(char(value));out.put(char(value>>8));}
void littleLong(std::ostream& out,std::uint32_t value){littleWord(out,std::uint16_t(value));littleWord(out,std::uint16_t(value>>16));}
int signedCarWord(std::uint16_t value){return value<32768?int(value):int(value)-65536;}
std::pair<int,int> rotateCarPoint(int x,int z,unsigned quarter){
    switch(quarter&3){case 1:return {-z,x};case 2:return {-x,-z};case 3:return {z,-x};default:return {x,z};}
}
OpponentCarInputs interpolateOpponent(const OpponentCarInputs& from,const OpponentCarInputs& to,
    const RenderProjectionCamera& camera,double fraction){
    auto result=from;result.camera=camera;
    const auto mix=[&](std::uint16_t a,std::uint16_t b){return std::uint16_t(int(a)+int(std::lround(signedCarWord(std::uint16_t(b-a))*fraction)));};
    for(unsigned n=0;n<4;++n){
        const auto a=rotateCarPoint(signedCarWord(from.relativeX[n]),signedCarWord(from.relativeZ[n]),4-(from.camera.quarterTurn>>14));
        const auto b=rotateCarPoint(signedCarWord(to.relativeX[n]),signedCarWord(to.relativeZ[n]),4-(to.camera.quarterTurn>>14));
        const auto p=rotateCarPoint(a.first+int(std::lround((b.first-a.first)*fraction)),a.second+int(std::lround((b.second-a.second)*fraction)),camera.quarterTurn>>14);
        result.relativeX[n]=std::uint16_t(p.first);result.relativeZ[n]=std::uint16_t(p.second);
        result.footprint[n]=mix(from.footprint[n],to.footprint[n]);
    }
    for(unsigned n=0;n<3;++n)result.bounds[n]=mix(from.bounds[n],to.bounds[n]);
    result.distance=mix(from.distance,to.distance);result.roadOffset=mix(from.roadOffset,to.roadOffset);
    return result;
}
} // namespace
struct RaceScene::History {
    scr::state::replay::Ram initial;
    NearTrackGeometryState geometry;
    NativeCockpitPresentation instruments;
    NativeRaceMessageFrame message;
    std::uint8_t flameFrame{};
    NativeChainState chains;
    NativeChainDraws chainDraws;
    unsigned chainRestarts{};
    WheelAnimationState wheels;
    std::array<WheelAnimationState,7> wheelTimeline{};
    unsigned wheelVblanks{};
    unsigned ticks{};
    EnhancedClockPresentation enhancedClock;
    explicit History(const NativeMemory& capture,bool fresh=false):initial(capture),
        geometry(state::nearGeometry::readState(capture)),instruments(capture,fresh),
        message(captureNativeRaceMessage(capture)),flameFrame(capture[0x1bb69]),
        wheels(state::wheelAnimation::readState(capture.data())){}
};
struct RaceScene::Simulation : History {
    scr::state::replay::NativeReplay native;
    unsigned outerRestarts{};
    DriveControlPreset preset{};
    LapTiming lapTiming;
    std::vector<LapTimingCompletion> timedCompletions;
    std::unique_ptr<LapRecorder> laps;
    std::unique_ptr<HallRaceRecording> hall;
    std::ofstream controls,trace;
    std::filesystem::path recording;
    explicit Simulation(const NativeMemory& capture):History(capture),native(capture),
        lapTiming(scr::timing::gate(native.progressData,capture[0x1ca32]),state::raceSelection::competitive(capture)){}
};
RaceScene::RaceScene()=default;
RaceScene::~RaceScene()=default;
void RaceScene::initialise(const std::filesystem::path& chip,const std::filesystem::path& payload){
    auto capture=scr::state::replay::loadCapture(chip.string().c_str());const auto original=readFile(payload);
    chipPath_=chip;payloadPath_=payload;nativePackPath_.clear();initialiseMemory(*capture,original);
}
void RaceScene::initialiseAssets(const NativeMemory& memory,const std::vector<std::uint8_t>& original){
    trackContentIdentity_=ghostTrackContentIdentity(original);
    assets_=decodeRaceRenderAssets(original.data(),original.size(),memory.data(),memory.size());
    wheelAssets_=decodeNativeWheelSprites(memory.data(),memory.size());
    particleData_=decodeNativeDrivingParticleData(memory);
    const auto meshData=scr::state::mesh::decodeTrackMesh(memory);mesh_=buildTrackMesh(meshData);
    far_.mesh=meshData;std::copy_n(memory.begin()+0x65e70,100,far_.projectionLimits.begin());
    segmentRenderFlags_.fill(0);std::array<bool,100> knownFlags{};
    for(const auto& section:meshData.sections)if(!knownFlags[section.segment]){
        segmentRenderFlags_[section.segment]=section.flags;knownFlags[section.segment]=true;
    }
    sides_=buildTrackSides(mesh_,{memory[0x691b3],memory[0x691b2],false});
    mountains_=decodeMountainHorizonData(original.data(),original.size());
    frames_.clear();cachedFrame_=~0u;
}
void RaceScene::initialiseMemory(const NativeMemory& memory,const std::vector<std::uint8_t>& original){
    initialiseAssets(memory,original);
    simulation_=std::make_unique<Simulation>(memory);
    auto& simulation=*simulation_;
    simulation.chains=captureNativeChainState(memory);
    if(memory[0x1bbdf]||simulation.chains.position!=0x60){
        auto initialChains=simulation.chains;
        simulation.chainDraws=advanceNativeChains(1,initialChains,captureCockpitFrame(memory.data(),memory.size()));
    }
    simulation.native.presentation=[this,&simulation](auto stage,const auto& ram,const auto& timing){
        simulation.instruments.update(stage,ram,timing);
        if(stage==scr::state::replay::ReplayPresentationStage::wheels){
            const bool recovery=simulation.native.restarts!=simulation.outerRestarts;
            const auto microseconds=(std::int64_t(simulation.ticks)+(recovery?1:0))*scr::timing::tickUs;
            const auto movement=state::readHumanTimingObservation(ram,microseconds,simulation.native.restarts,simulation.native.trackFound,recovery);
            simulation.lapTiming.observeMovement(movement);
            simulation.enhancedClock.observeMovement(simulation.lapTiming.clockBoundary());
            if(simulation.laps){
                namespace a=scr::state::audio;LapMovementObservation observation;
                observation.recovery=movement.recovery;
                observation.microseconds=movement.us;
                observation.pose.worldPosition=movement.position;
                observation.pose.pitch=a::word(ram.data(),0x1bce4);observation.pose.yaw=a::word(ram.data(),0x1bce6);observation.pose.roll=a::word(ram.data(),0x1bce8);
                observation.pose.averageWheelVelocity=a::word(ram.data(),0x1bd38);
                observation.segment=ram[0x1bb1c];observation.segmentLength=unsigned(ram[0x1bb6a])<<8;
                observation.lapSegment=ram[0x1ca32];observation.segmentCount=ram[0x1ca1a];observation.progress=a::word(ram.data(),0x1bb0a);
                observation.restarts=simulation.native.restarts;observation.preset=simulation.preset;
                // Native contact and the road-side flag, not mesh clearance.
                observation.grounded=observation.pose.averageWheelVelocity&&!ram[0x1bbd1];
                if(ram[0x1ca33]==5){
                    const auto data=scr::state::drawBridge::readData(ram);
                    observation.bridge=captureGhostBridgeShape(simulation.native.progressData.track,scr::state::mesh::decodeTrackMesh(ram),scr::state::drawBridge::geometryDataOffset(data.geometryOffset));
                }
                simulation.laps->observeMovement(std::move(observation));
            }
            if(simulation.chainRestarts!=simulation.native.restarts){
                simulation.chains=captureNativeChainState(ram);
                simulation.chainRestarts=simulation.native.restarts;
            }
            simulation.chainDraws=advanceNativeChains(ram[0x1bbdf],simulation.chains,captureCockpitFrame(ram.data(),ram.size()));
            advanceBoostFlames(ram[0x1bb62],simulation.flameFrame);
            simulation.message=captureNativeRaceMessage(ram);
        }
        if(stage==scr::state::replay::ReplayPresentationStage::timing){
            const auto human=state::readHumanRaceRecord(ram.data());
            auto completed=simulation.lapTiming.observeTiming(timing.humanLapCrossing,human?std::optional<PackedLapTime>(human->total):std::nullopt);
            const auto& boundary=simulation.lapTiming.lastBoundary();
            simulation.enhancedClock.observeTiming(simulation.lapTiming.clockBoundary(),timing.humanLapCrossing&&boundary?&*boundary:nullptr,
                completed?&*completed:nullptr,ram[0x1bbcc]!=0,ram[0x1bbaf]!=0);
            if(simulation.laps){
                const auto* enhanced=completed?&completed->enhanced:nullptr;
                const auto& line=simulation.lapTiming.lastBoundary();
                if(simulation.hall)simulation.laps->observeTiming(timing.humanLapCrossing,[&](LapCompletion completion){
                    if(human)simulation.hall->complete(std::move(completion),*human);
                },enhanced,line?&*line:nullptr);else simulation.laps->observeTiming(timing.humanLapCrossing,{},enhanced,line?&*line:nullptr);
            }
            if(completed)simulation.timedCompletions.push_back(std::move(*completed));
        }
        if(stage==scr::state::replay::ReplayPresentationStage::wait){
            const auto inputs=scr::state::wheelAnimation::readInputs(ram.data());
            simulation.wheels.framesToWait=ram[0x616d8];simulation.wheels.framesToWaitWhenFading=ram[0x616da];
            for(unsigned n=0;n<ram[0x616d8];++n){
                (void)updateWheelVblank(wheelAssets_.animation,inputs,simulation.wheels);
                ++simulation.wheelVblanks;
                if(simulation.wheelVblanks<=6)simulation.wheelTimeline[simulation.wheelVblanks]=simulation.wheels;
            }
        }
    };
    presentationTrack_=simulation_->native.progressData;trig_=simulation_->native.physicsData.trig;
    projection_.angleTable=presentationTrack_.angleTable;projection_.magnitudeTable=presentationTrack_.magnitudeTable;
}
void RaceScene::initialiseLinked(const LinkedSeat& seat,const std::vector<std::uint8_t>& payload){
    const auto& state=seat.state;
    initialiseAssets(state.ram,payload);
    linked_=std::make_unique<History>(state.ram,true);
    // The standalone grid skips the pre-race screen. Prime the fuel display
    // before the first consumption event using the seat's private HUD.
    linked_->instruments.update(state::replay::ReplayPresentationStage::fuel,state.ram,{});
    presentationTrack_=state.progressData;trig_=state.physicsData.trig;
    projection_.angleTable=presentationTrack_.angleTable;projection_.magnitudeTable=presentationTrack_.magnitudeTable;
    frames_.resize(2);
}
void RaceScene::linkedEvent(state::replay::ReplayPresentationStage stage,const NativeMemory& ram,const RaceTimingEffects& timing){
    auto& h=*linked_;
    h.instruments.update(stage,ram,timing);
    if(stage==state::replay::ReplayPresentationStage::wheels){
        h.chainDraws=advanceNativeChains(ram[0x1bbdf],h.chains,captureCockpitFrame(ram.data(),ram.size()));
        advanceBoostFlames(ram[0x1bb62],h.flameFrame);
        h.message=captureNativeRaceMessage(ram);
    }
}
void RaceScene::captureLinked(const LinkedSeat& seat){
    auto& h=*linked_;
    if(h.chainRestarts!=seat.state.restarts){
        h.chainRestarts=seat.state.restarts;
        h.chains=captureNativeChainState(seat.state.ram);
    }
    frames_[0]=std::move(frames_[1]);
    frames_[1]=captureFrame(h,seat.state,h.ticks++,seat.controls,&seat.frame);
}
void RaceScene::finishLinked(const LinkedSeat& seat){
    auto& h=*linked_;
    h.wheelTimeline=seat.frame.wheels;
    h.wheelVblanks=6;
    finishFrame(h,seat.state,frames_[1]);
    if(h.ticks==2)h.initial=seat.state.ram; // Audio starts after both placement swaps.
    if(h.ticks<=2||!canInterpolatePresentation(frames_[0].restarts,frames_[1].restarts,frames_[0].action,frames_[1].action))
        frames_[0]=frames_[1];
    cachedFrame_=~0u;
}
RaceFrame RaceScene::captureFrame(History& simulation,const state::replay::NativeReplay& state,unsigned tick,unsigned controls,const LinkedFrame* linked){
    namespace a=scr::state::audio;auto& geometry=simulation.geometry;
    RaceFrame frame;frame.tick=tick;frame.controls=controls;frame.presentationMicroseconds=std::int64_t(tick)*120000;
    if(state.ram[0x1ca33]==5){
        auto track=std::make_shared<TrackPresentationSnapshot>();track->progress=state.progressData;
        track->farTrack=far_;track->farTrack.mesh=scr::state::mesh::decodeTrackMesh(state.ram);track->mesh=buildTrackMesh(track->farTrack.mesh);
        track->sides=buildTrackSides(track->mesh,{state.ram[0x691b3],state.ram[0x691b2],false});
        track->bridgePhase=state.ram[0x1bbb0];track->bridgeActive=state.ram[0x1bb3f];
        frame.movingTrack=std::move(track);
    }
    const auto& presentation=frame.movingTrack?frame.movingTrack->progress:presentationTrack_;
    auto& camera=frame.pose;
    for(unsigned n=0;n<3;++n)camera.worldPosition[n]=a::longword(state.ram.data(),0x1bcd8+4*n);
    camera.pitch=a::word(state.ram.data(),0x1bce4);camera.yaw=a::word(state.ram.data(),0x1bce6);camera.roll=a::word(state.ram.data(),0x1bce8);
    camera.averageWheelVelocity=a::word(state.ram.data(),0x1bd38);
    frame.cameraYaw=camera.yaw;frame.camera=makeRenderProjectionCamera(camera,trig_);
    frame.camera.viewportCenterY=a::word(state.ram.data(),0x1bc42);
    frame.camera.sinRoll=a::word(state.ram.data(),0x1c250);frame.camera.cosRoll=a::word(state.ram.data(),0x1c252);
    auto& nearInputs=frame.nearInputs;
    nearInputs.progress=linked?linked->progress:scr::state::trackProgress::readState(state.ram);nearInputs.camera=frame.camera;
    // Original off-grid progress retains the near-render index which the
    // previous frame already cleared at0x65002. The native gameplay adapter
    // keeps renderer writes separate, so restore that presentation value here.
    if(!state.trackFound)nearInputs.progress.renderIndex=0;
    nearInputs.displayUpdate=state.ram[0x5d724];nearInputs.opponentSegment=state.ram[0x1bba6];nearInputs.opponentSubSegment=state.ram[0x1bc24];
    nearInputs.minimumBoundaryDistance=a::word(state.ram.data(),0x63ede);
    if(linked){
        // The second read overwrites scratch used by the original near road.
        nearInputs.opponentSegment=linked->behindSegment;
        nearInputs.opponentSubSegment=std::uint8_t(linked->behindProgress>>8);
        nearInputs.minimumBoundaryDistance=linked->minimumBoundary;
    }
    nearInputs.drawing.minimumQueueOffset=a::word(state.ram.data(),0x1bc1e);
    nearInputs.drawing.renderingOrderMode=state.ram[0x1bb9a];nearInputs.drawing.raceStartTimer=state.ram[0x1bbdf];
    nearInputs.drawing.offRoadSideFlags=nearInputs.progress.offRoadSide;nearInputs.drawing.offsetFromRoadCenter=nearInputs.progress.lateralOffset;
    nearInputs.drawing.sideEdgeColor=simulation.initial[0x691b3];nearInputs.drawing.alternateSideColor=simulation.initial[0x691b2];
    frame.nearSeed=geometry;frame.progressInputs=scr::state::trackProgress::readInputs(state.ram);
    auto near=buildNearTrackFrame(presentation,segmentRenderFlags_,nearInputs,geometry);
    frame.opponentEnabled=(state.ram[0x1ca22]&0x80)!=0;
    std::optional<OpponentCarInputs> opponent;
    if(frame.opponentEnabled){
        frame.opponent=scr::state::opponentCar::readInputs(state.ram.data());frame.opponent.camera=frame.camera;
        opponent=frame.opponent;
    }
    auto scene=buildSceneCommands(near,nearInputs.drawing,projection_,frame.movingTrack?frame.movingTrack->farTrack:far_,
        geometry,mountains_,frame.cameraYaw,frame.camera,opponent);
    geometry=std::move(scene.geometry);frame.nearTrack=std::move(scene.presentation);
    return frame;
}
void RaceScene::finishFrame(History& simulation,const state::replay::NativeReplay& state,RaceFrame& frame){
    namespace a=scr::state::audio;
    frame.restarts=state.restarts;frame.action=unsigned(state.outerAction);
    frame.cockpit=captureCockpitFrame(state.ram.data(),state.ram.size());
    frame.cockpit.flameFrame=simulation.flameFrame;
    frame.chains=simulation.chains;frame.chainDraws=simulation.chainDraws;
    frame.cockpit.wheelRotation=simulation.wheelTimeline[0].phase;
    frame.instrumentPixels=simulation.instruments.capture();
    frame.hundredthsInstrumentPixels=simulation.instruments.capture(true);
    frame.enhancedClock=simulation.enhancedClock.snapshot();
    frame.wheelSprites=captureNativeWheelSpriteFrame(wheelAssets_,state.ram.data(),state.ram.size());
    frame.wheelTimeline=simulation.wheelTimeline;frame.wheelVblanks=simulation.wheelVblanks;
    frame.forwardSpeed=a::word(state.ram.data(),0x1bd30);frame.lapCounter=state.ram[0x1bb20];frame.raceComplete=state.ram[0x1bbaf];
    frame.boostFuel=state.ram[0x1ca20];frame.damage=state.ram[0x1bb55];
    frame.gasOutput=a::word(state.ram.data(),0x1bd2a);frame.accelerationState=state.ram[0x1bba8];frame.boostActive=state.ram[0x1bb62];
    frame.particleDraws=state.particleDraws;frame.particleFrameCounter=state.particleFrameCounter;frame.message=simulation.message;
    frame.minutes=state.ram[0x1c908];frame.seconds=state.ram[0x1c920];frame.subseconds=state.ram[0x1c938];
    frame.audio.writes=state.audioWrites;frame.audio.restarts=state.restarts;frame.audio.action=frame.action;
    frame.audio.dmaControl=a::word(state.ram.data(),0x69ede);frame.audio.noiseFlag=state.ram[0x5b646];
    frame.audio.gameExit=state.ram[0x1bb63];
    frame.audio.forwardSpeed=a::word(state.ram.data(),0x1bd30);
    frame.audio.wheelMovement=state.ram[0x1bb7e];frame.audio.inputFlags=state.ram[0x1bb47];
}
RaceFrame RaceScene::advanceSimulation(Simulation& simulation,unsigned controls,bool quit,DriveControlPreset preset){
    if(controls>31)throw std::invalid_argument("Live controls exceed original digital mask");
    simulation.timedCompletions.clear();
    simulation.enhancedClock.beginFrame();
    auto& state=simulation.native;
    simulation.outerRestarts=state.restarts;simulation.preset=preset;
    simulation.wheelVblanks=0;
    simulation.wheels.framesToWait=state.ram[0x616d8];simulation.wheels.framesToWaitWhenFading=state.ram[0x616da];
    simulation.wheelTimeline.fill(simulation.wheels);
    state.begin(controls);state.ram[0xead6+0x45]=quit?0xb3:0;
    // Modern's optional input policy releases the recovered acceleration
    // latch before control processing. Neutral then produces zero engine
    // force rather than braking. Original executes the untouched path.
    if(preset==DriveControlPreset::Modern&&!(controls&1))state.ram[0x1bba8]=0;
    state.controlsStage();state.physicsStage();state.engineStage();state.progressStage();
    // Original rendering boundary: before effects, timing and outer transitions.
    auto frame=captureFrame(simulation,state,simulation.ticks,controls);
    state.groundStage();state.wheelsStage();state.bridgeStage();state.speedometerStage();state.damageStage();state.timingStage();state.distanceStage();state.outerStage();finishFrame(simulation,state,frame);
    ++simulation.ticks;
    return frame;
}
void RaceScene::load(const std::filesystem::path& chip,const std::filesystem::path& payload,
    const std::filesystem::path& inputs,const std::filesystem::path& referenceTrace,const std::filesystem::path& nativeTrace){
    namespace replay=scr::state::replay;initialise(chip,payload);
    const auto input=replay::loadInputs(inputs.string().c_str());
    std::ifstream reference(referenceTrace);if(!reference)throw std::runtime_error("Verified original trace is required");
    std::string line;std::getline(reference,line);const auto expectedHeader=columns(line);
    std::ostringstream header;replay::traceHeader(header);const auto nativeHeader=columns(header.str().substr(0,header.str().size()-1));
    if(expectedHeader!=nativeHeader)throw std::runtime_error("Original trace schema does not match native replay");
    std::ofstream trace(nativeTrace);if(!trace)throw std::runtime_error("Cannot write native viewer trace");trace<<header.str();
    frames_.reserve(input.size());
    for(unsigned tick=0;tick<input.size();++tick){
        auto frame=advanceSimulation(*simulation_,input[tick].controls,input[tick].quit);
        const auto row=formatTraceRow(simulation_->native.ram,frame,input[tick].quit);
        const auto values=columns(row.substr(0,row.size()-1));
        if(!std::getline(reference,line))throw std::runtime_error("Original trace ends before native replay");const auto expected=columns(line);
        if(expected.size()!=values.size())throw std::runtime_error("Malformed original trace row");
        for(unsigned n=0;n<values.size();++n)if(nativeHeader[n]!="original_instructions"&&values[n]!=expected[n])
            throw std::runtime_error("Viewer replay differs from original at tick "+std::to_string(tick)+", field "+nativeHeader[n]);
        trace<<row;frames_.push_back(std::move(frame));
        if(liveTerminal()&&tick+1<input.size())throw std::runtime_error("Replay controls continue after the race exit");
    }
    if(std::getline(reference,line))throw std::runtime_error("Original trace contains extra rows");
    if(frames_.empty())throw std::runtime_error("No native replay frames");
}
void RaceScene::loadLive(const std::filesystem::path& chip,const std::filesystem::path& payload,const std::filesystem::path& directory){
    initialise(chip,payload);beginLiveRecording(directory);
}
void RaceScene::loadNative(const std::filesystem::path& pack,const std::filesystem::path& directory,unsigned trackId){
    auto startup=startNativeRace(pack,trackId);initialiseMemory(*startup.memory,startup.payload);
    nativePackPath_=pack;nativeTrack_=trackId;chipPath_.clear();payloadPath_.clear();beginLiveRecording(directory);
}
void RaceScene::loadNativeState(const std::array<std::uint8_t,0x80000>& memory,
        const std::vector<std::uint8_t>& payload,const std::filesystem::path& directory,TrackProfileMode mode){
    initialiseMemory(memory,payload);nativePackPath_.clear();chipPath_.clear();payloadPath_.clear();
    simulation_->native.physicsData.track.profileMode=mode;
    simulation_->native.progressData.track.profileMode=mode;
    presentationTrack_.track.profileMode=mode;
    if(mode==TrackProfileMode::Edited)simulation_->geometry.capacity=TrackRenderCapacity::Detailed;
    beginLiveRecording(directory);
}
void RaceScene::quitLive(){
    if(!simulation_)throw std::logic_error("Race quit requires a live scene");
    simulation_->lapTiming.stop();
    if(simulation_->laps)simulation_->laps->stop();
    if(liveTerminal())return;
    namespace t=scr::state::transitions;auto& native=simulation_->native;
    auto state=t::readState(native.ram.data());
    native.outerAction=quitLocalRace(t::readInputs(native.ram.data()),state).action;
    t::writeState(native.ram.data(),state);
    frames_.back().action=unsigned(native.outerAction);frames_.back().audio.action=unsigned(native.outerAction);
    frames_.front()=frames_.back();cachedFrame_=~0u;
}
void RaceScene::finishLiveExit(std::array<std::uint8_t,0x80000>& sessionMemory){
    if(!liveTerminal())throw std::logic_error("Race exit requires a terminal transition");
    namespace t=scr::state::transitions;
    auto& memory=simulation_->native.ram;
    if(memory[0x5eb76]&&(memory[0x1ca22]&0x80))finishNativeMultiplayerRaceExit(memory);
    auto state=t::readState(memory.data());
    (void)finishLocalRaceExit(t::readInputs(memory.data()),state);t::writeState(memory.data(),state);
    sessionMemory=memory;
}
void RaceScene::copyLiveExit(std::array<std::uint8_t,0x80000>& memory)const{
    if(!liveTerminal())throw std::logic_error("Checkpoint exit requires a finished race");
    memory=simulation_->native.ram;
    if(memory[0x5eb76]&&(memory[0x1ca22]&0x80))finishNativeMultiplayerRaceExit(memory);
    namespace t=scr::state::transitions;
    auto state=t::readState(memory.data());(void)finishLocalRaceExit(t::readInputs(memory.data()),state);t::writeState(memory.data(),state);
}
void RaceScene::beginLiveRecording(const std::filesystem::path& directory){
    recordingsDirectory_=directory;
    if(!directory.empty()){
    std::filesystem::create_directories(directory);
    const auto stamp=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    auto base=directory/("drive-"+std::to_string(stamp));unsigned suffix=0;
    while(std::filesystem::exists(base.string()+"-controls.csv"))base=directory/("drive-"+std::to_string(stamp)+"-"+std::to_string(++suffix));
    auto& simulation=*simulation_;simulation.recording=base.string()+"-controls.csv";
    simulation.controls.open(simulation.recording);simulation.trace.open(base.string()+"-native.csv");
    if(!simulation.controls||!simulation.trace)throw std::runtime_error("Cannot create live input recording");
    simulation.controls<<"tick,controls,quit,hold_acceleration\n";scr::state::replay::traceHeader(simulation.trace);
    }
    auto& simulation=*simulation_;
    simulation.wheelTimeline.fill(simulation.wheels);
    const auto seed=simulation.geometry;auto frame=captureFrame(simulation,simulation.native,0,0);simulation.geometry=seed;finishFrame(simulation,simulation.native,frame);
    frame.presentationMicroseconds=-120000;
    frames_.push_back(frame);frames_.push_back(std::move(frame));
}
void RaceScene::resetLive(){
    const auto directory=recordingsDirectory_;
    if(!nativePackPath_.empty()){const auto pack=nativePackPath_;loadNative(pack,directory,nativeTrack_);}
    else{const auto chip=chipPath_,payload=payloadPath_;loadLive(chip,payload,directory);}
}
unsigned RaceScene::liveTicks()const noexcept{return simulation_?simulation_->ticks:0;}
bool RaceScene::liveTerminal()const noexcept{return simulation_&&(simulation_->native.outerAction==RaceTransitionAction::raceEnd||simulation_->native.outerAction==RaceTransitionAction::quit);}
const std::filesystem::path& RaceScene::liveRecording()const noexcept{return simulation_->recording;}
GameAudioSeed RaceScene::audioSeed()const{
    namespace a=scr::state::audio;const auto& ram=linked_?linked_->initial:simulation_->initial;GameAudioSeed seed;
    seed.samples.assign(ram.begin(),ram.end());seed.parameters=a::readData(ram.data());seed.playback=a::readState(ram.data());
    seed.engine={a::word(ram.data(),0x1bc34),a::word(ram.data(),0xf472)};seed.pitchDelta=a::word(ram.data(),0x1bbf4);
    seed.frame.forwardSpeed=a::word(ram.data(),0x1bd30);seed.frame.wheelMovement=ram[0x1bb7e];seed.frame.inputFlags=ram[0x1bb47];
    seed.frame.dmaControl=a::word(ram.data(),0x69ede);seed.frame.noiseFlag=ram[0x5b646];seed.frame.gameExit=ram[0x1bb63];
    return seed;
}
bool RaceScene::stepLive(unsigned controls,bool quit,DriveControlPreset preset){
    if(liveTerminal())return false;
    auto next=advanceSimulation(*simulation_,controls,quit,preset);auto& simulation=*simulation_;
    if(!recordingsDirectory_.empty()){
        simulation.controls<<next.tick<<','<<controls<<','<<(quit?1:0)<<','<<(preset==DriveControlPreset::Modern?1:0)<<'\n';
        writeTraceRow(simulation.trace,simulation.native.ram,next,quit);
        simulation.controls.flush();simulation.trace.flush();
        if(!simulation.controls||!simulation.trace)throw std::runtime_error("Live input recording write failed");
    }
    frames_[0]=std::move(frames_[1]);frames_[1]=std::move(next);
    if(liveTerminal()&&simulation.laps)simulation.laps->stop();
    if(liveTerminal())simulation.lapTiming.stop();
    if(!canInterpolatePresentation(frames_[0].restarts,frames_[1].restarts,frames_[0].action,frames_[1].action))frames_[0]=frames_[1];
    cachedFrame_=~0u;return true;
}
bool RaceScene::recordPersonalBestLaps(PersonalBestLaps& bests,GhostLapContext context,std::shared_ptr<const PinnedHallGhost> target){
    if(!simulation_)throw std::logic_error("Lap recording requires a live scene");
    const auto& ram=simulation_->native.ram;
    if(ram[0x5eb76])return false;
    if(context.key.track!=state::raceSelection::trackId(ram)||context.key.superLeague!=state::raceSelection::superLeague(ram)||
       (context.source==GhostLapSource::League)!=state::raceSelection::competitive(ram))throw std::invalid_argument("Lap context differs from native race");
    if(context.trackContentIdentity&&context.trackContentIdentity!=trackContentIdentity_)throw std::invalid_argument("Ghost track identity differs from native data");
    context.trackContentIdentity=trackContentIdentity_;
    simulation_->laps=std::make_unique<LapRecorder>(bests,std::move(context),trig_,std::move(target));return true;
}
const LapRecordingStatistics* RaceScene::lapRecordingStatistics()const noexcept{
    return simulation_&&simulation_->laps?&simulation_->laps->statistics():nullptr;
}
bool RaceScene::recordEnhancedPersonalBestLaps(EnhancedPersonalBests& bests,EnhancedBestKey key,std::shared_ptr<const PinnedEnhancedHallGhost> target){
    if(!simulation_)throw std::logic_error("Enhanced recording requires a live scene");const auto& ram=simulation_->native.ram;
    if(ram[0x5eb76])return false;
    if(!simulation_->laps||key.track!=state::raceSelection::trackId(ram)||key.superLeague!=state::raceSelection::superLeague(ram)||
       bests.catalog().trackContent!=trackContentIdentity_||bests.catalog().rules!=1)
        throw std::invalid_argument("Enhanced PB context differs from native race");
    simulation_->laps->configureEnhanced(bests,std::move(key),std::move(target));return true;
}
void RaceScene::recordHallAttempts(HallAttemptId run,bool competitive){
    if(!simulation_||simulation_->hall)throw std::logic_error("Hall capture requires a new live scene");
    const auto& ram=simulation_->native.ram;const auto track=state::raceSelection::trackId(ram);
    const auto league=state::raceSelection::superLeague(ram)?HallLeague::Super:HallLeague::Normal;
    if(!simulation_->laps)simulation_->laps=std::make_unique<LapRecorder>(track,trig_);
    simulation_->hall=std::make_unique<HallRaceRecording>(run,HallBoardKey{track,league,HallRecordKind::Lap},HallCatalog{trackContentIdentity_,1},competitive);
}
std::vector<HallSubmission> RaceScene::takeHallCompletions(){
    return simulation_&&simulation_->hall?simulation_->hall->take():std::vector<HallSubmission>{};
}
std::vector<EnhancedSubmission> RaceScene::takeEnhancedHallCompletions(){
    return simulation_&&simulation_->hall?simulation_->hall->takeEnhanced():std::vector<EnhancedSubmission>{};
}
std::vector<LapTimingCompletion> RaceScene::takeTimingCompletions(){
    if(!simulation_)return {};
    auto result=std::move(simulation_->timedCompletions);simulation_->timedCompletions.clear();return result;
}
const LapTimingStatistics* RaceScene::timingStatistics()const noexcept{return simulation_?&simulation_->lapTiming.statistics():nullptr;}
void RaceScene::clearPersonalBestLap(){if(simulation_&&simulation_->laps)simulation_->laps->clear();}
void RaceScene::clearEnhancedPersonalBestLap(){if(simulation_&&simulation_->laps)simulation_->laps->clearEnhanced();}
void RaceScene::setEnhancedRecordTargets(std::optional<EnhancedTime> lap,std::optional<EnhancedTime> race){
    if(!simulation_||simulation_->ticks)throw std::logic_error("Enhanced record targets require race entry");
    simulation_->enhancedClock.records(std::move(lap),std::move(race));
    for(auto& frame:frames_)frame.enhancedClock=simulation_->enhancedClock.seed();cachedFrame_=~0u;
}
EnhancedClockDisplay RaceScene::enhancedClock(double position,bool interpolate)const{
    if(!std::isfinite(position)||frames_.empty())throw std::invalid_argument("Invalid Enhanced clock presentation position");
    position=std::clamp(position,0.0,double(frames_.size()-1));const auto index=unsigned(position);const auto& from=frames_[index];const RaceFrame* next=nullptr;
    if(interpolate&&index+1<frames_.size()&&canInterpolatePresentation(from.restarts,frames_[index+1].restarts,from.action,frames_[index+1].action))next=&frames_[index+1];
    auto at=from.presentationMicroseconds;if(next)at+=std::llround((next->presentationMicroseconds-at)*(position-index));
    return queryEnhancedClock(from.enhancedClock,next?&next->enhancedClock:nullptr,at);
}
const std::vector<std::uint32_t>& RaceScene::renderPracticeGhost(double fraction,bool interpolate,NativeView view){
    const auto playback=lapGhostPlayback(interpolate?fraction:1,interpolate);
    if(!playback||playback->opacity<=0)return renderLive(fraction,false,interpolate,view);
    lastLiveFraction_=fraction;lastLiveInterpolate_=interpolate;
    CameraViewSettings camera;camera.view=view;GhostCarStyle style;style.opacity*=playback->opacity;
    return renderGhostView(interpolate?fraction:1,camera,playback->pose,style);
}
std::optional<GhostLapPlayback> RaceScene::lapGhostPlayback(double position,bool interpolate)const{
    if(!std::isfinite(position)||frames_.empty())throw std::invalid_argument("Invalid ghost presentation position");
    if(!simulation_->laps)return std::nullopt;
    position=std::clamp(position,0.0,double(frames_.size()-1));const auto index=unsigned(position);const auto fraction=position-index;
    const auto& from=frames_[index];auto time=from.presentationMicroseconds;
    if(interpolate&&index+1<frames_.size()&&canInterpolatePresentation(from.restarts,frames_[index+1].restarts,from.action,frames_[index+1].action))
        time+=std::llround((frames_[index+1].presentationMicroseconds-time)*fraction);
    return simulation_->laps->playback(time,interpolate,ghostTimingCategory_);
}
const std::vector<std::uint32_t>& RaceScene::renderLive(double fraction,bool wireframe,bool interpolate,NativeView view){
    fraction=std::clamp(fraction,0.0,1.0);lastLiveFraction_=fraction;lastLiveInterpolate_=interpolate;
    if(view!=NativeView::Original){CameraViewSettings settings;settings.view=view;return renderView(interpolate?fraction:1,settings,wireframe);}
    if(interpolate)return renderInterpolated(fraction,wireframe);
    const auto& frame=frames_[1];draw(frame,frame.nearTrack,wireframe,frame.movingTrack.get(),&frame,fraction);
    cachedFrame_=~0u;return pixels_;
}
const std::vector<std::uint32_t>& RaceScene::renderLiveMessage(unsigned index,unsigned mode,double fraction,
    bool interpolate,NativeView view,bool includeGhost){
    // Repaint the final snapshot before overlaying the original panel, so a
    // pause message never becomes part of a later interpolated race image.
    cachedFrame_=~0u;
    if(includeGhost)renderPracticeGhost(fraction,interpolate,view);
    else renderLive(fraction,false,interpolate,view);
    const auto& memory=simulation_->native.ram;
    const auto cockpit=captureCockpitFrame(memory.data(),memory.size());
    const bool wide=isWideView(view);
    if(wide)foreground_.assign(320*200,transparentPixel);
    auto& panel=wide?foreground_:pixels_;
    compositeMaskedObject(assets_,51,cockpit.objects[51],panel);
    drawNativeGameMessage(memory,panel,assets_.palette,index,mode,memory[0x1bb88]!=0);
    if(wide)compositeCentredFrame(panel,pixels_);
    cachedFrame_=~0u;return pixels_;
}
std::vector<std::uint16_t> RaceScene::captureLiveIndices(bool endMessage,NativeView view){
    const auto saved=assets_.palette;
    // Original fades use the four bitmap planes. The independent hardware
    // sprites have their own OCS palette and Sprite DMA is off for race fades.
    bitmapOnly_=true;
    try{
        // Preserve palette identity even when two original entries have the
        // same RGB. Palette fades can move those entries independently.
        for(unsigned i=0;i<assets_.palette.size();++i)assets_.palette[i]=i;
        cachedFrame_=~0u;
        CameraViewSettings settings;settings.view=view;
        const auto& frame=endMessage?renderLiveMessage(0x3c,4,lastLiveFraction_,lastLiveInterpolate_,view):
            view!=NativeView::Original?renderView(1,settings):render(1);
        std::vector<std::uint16_t> indices;indices.reserve(frame.size());
        for(auto pixel:frame){
            if(pixel>=16&&(!isWideView(view)||pixel<0x100||pixel>=0x300))throw std::logic_error("Native race renderer emitted a non-palette pixel");
            indices.push_back(std::uint16_t(pixel));
        }
        assets_.palette=saved;bitmapOnly_=false;cachedFrame_=~0u;return indices;
    }catch(...){assets_.palette=saved;bitmapOnly_=false;cachedFrame_=~0u;throw;}
}
unsigned RaceScene::verifyLiveReplay(const std::filesystem::path& inputs,const std::filesystem::path& referencePath,const std::filesystem::path& tracePath){
    namespace replay=scr::state::replay;const auto input=replay::loadInputs(inputs.string().c_str());
    std::ifstream reference(referencePath);std::ofstream trace(tracePath);
    if(!reference||!trace)throw std::runtime_error("Cannot open live verification trace");
    std::string line;std::getline(reference,line);const auto fields=columns(line);std::ostringstream header;replay::traceHeader(header);
    if(fields!=columns(header.str().substr(0,header.str().size()-1)))throw std::runtime_error("Live reference schema differs");trace<<header.str();
    FixedDriveClock clock;unsigned presentations=0;
    while(liveTicks()<input.size()){
        const auto steps=clock.advance(1.0/presentationHz);
        for(unsigned n=0;n<steps&&liveTicks()<input.size();++n){
            const auto tick=liveTicks();if(!stepLive(input[tick].controls,input[tick].quit))throw std::runtime_error("Live verification stopped before its last input");
            const auto row=formatTraceRow(simulation_->native.ram,frames_.back(),input[tick].quit);
            const auto values=columns(row.substr(0,row.size()-1));
            if(!std::getline(reference,line))throw std::runtime_error("Live reference ended early");const auto expected=columns(line);
            if(values.size()!=expected.size())throw std::runtime_error("Malformed live reference row");
            for(unsigned k=0;k<fields.size();++k)if(fields[k]!="original_instructions"&&values[k]!=expected[k])throw std::runtime_error("Live simulation differs at tick "+std::to_string(tick)+", field "+fields[k]);
            trace<<row;
        }
        renderLive(clock.fraction());++presentations;
    }
    if(std::getline(reference,line))throw std::runtime_error("Live reference contains extra rows");return presentations;
}
const std::vector<std::uint32_t>& RaceScene::render(unsigned index,bool wireframe) {
    if(index==cachedFrame_&&cachedFraction_==0&&wireframe==cachedWireframe_)return pixels_;
    const auto& frame=frames_.at(index);draw(frame,frame.nearTrack,wireframe,frame.movingTrack.get(),&frame);
    cachedFrame_=index;cachedFraction_=0;cachedWireframe_=wireframe;
    return pixels_;
}
const std::vector<std::uint32_t>& RaceScene::renderInterpolated(double position,bool wireframe){
    if(!std::isfinite(position)||frames_.empty())throw std::invalid_argument("Invalid replay presentation position");
    position=std::clamp(position,0.0,double(frames_.size()-1));
    const auto index=unsigned(position);const double fraction=position-index;
    const auto& from=frames_[index];
    if(fraction<1e-9||index+1==frames_.size())return render(index,wireframe);
    const auto& to=frames_[index+1];
    if(!canInterpolatePresentation(from.restarts,to.restarts,from.action,to.action))return render(index,wireframe);
    if(index==cachedFrame_&&fraction==cachedFraction_&&wireframe==cachedWireframe_)return pixels_;
    const auto visual=interpolatePresentation(from,to,fraction,trig_);
    std::optional<OpponentCarInputs> opponent;
    if(from.opponentEnabled&&to.opponentEnabled)opponent=interpolateOpponent(from.opponent,to.opponent,visual.camera,fraction);
    const auto commands=buildViewCommands(visual,from,opponent);
    draw(visual,commands,wireframe,from.movingTrack.get(),&from,fraction,true,NativeView::Original,&to);
    cachedFrame_=index;cachedFraction_=fraction;cachedWireframe_=wireframe;
    return pixels_;
}
NearTrackPresentation RaceScene::buildViewCommands(const PresentationPose& visual,const RaceFrame& from,
    const std::optional<OpponentCarInputs>& opponent,int padding,int topPadding,int bottomPadding)const{
    // All view queries rebuild from private presentation history. Track lookup
    // updates this local copy, independently of the driver's physics state.
    auto inputs=from.nearInputs;auto progress=from.progressInputs;auto seed=from.nearSeed;seed.horizontalPadding=padding;seed.topPadding=topPadding;seed.bottomPadding=bottomPadding;
    const auto& presentation=from.movingTrack?from.movingTrack->progress:presentationTrack_;
    inputs.progress.worldPosition=visual.pose.worldPosition;
    progress.pitch=visual.pose.pitch;progress.yaw=visual.pose.yaw;progress.averageWheelVelocity=visual.pose.averageWheelVelocity;
    if(!updateTrackProgress(presentation,progress,inputs.progress))inputs.progress.renderIndex=0;
    inputs.progress.cameraHeight=visual.camera.heightBaseline;inputs.camera=visual.camera;
    inputs.drawing.offRoadSideFlags=inputs.progress.offRoadSide;inputs.drawing.offsetFromRoadCenter=inputs.progress.lateralOffset;
    auto nearFrame=buildNearTrackFrame(presentation,segmentRenderFlags_,inputs,seed);
    return buildSceneCommands(nearFrame,inputs.drawing,projection_,from.movingTrack?from.movingTrack->farTrack:far_,
        seed,mountains_,visual.pose.yaw,visual.camera,opponent).presentation;
}
const std::vector<std::uint32_t>& RaceScene::renderView(double position,const CameraViewSettings& settings,bool wireframe){
    return renderViewImpl(position,settings,wireframe,nullptr,nullptr);
}
const std::vector<std::uint32_t>& RaceScene::renderGhostView(double position,const CameraViewSettings& settings,
    const GhostCarPose& ghost,const GhostCarStyle& style){
    return renderViewImpl(position,settings,false,&ghost,&style);
}
const std::vector<std::uint32_t>& RaceScene::renderViewImpl(double position,const CameraViewSettings& settings,
    bool wireframe,const GhostCarPose* ghost,const GhostCarStyle* ghostStyle){
    if(!ghost&&settings.view==NativeView::Original&&!settings.hasCameraOffset()&&settings.showCockpit)return renderInterpolated(position,wireframe);
    if(!std::isfinite(position)||frames_.empty())throw std::invalid_argument("Invalid presentation view position");
    position=std::clamp(position,0.0,double(frames_.size()-1));const auto index=unsigned(position);
    const auto& from=frames_[index];double fraction=position-index;
    if(index+1>=frames_.size()||!canInterpolatePresentation(from.restarts,frames_[index+1].restarts,from.action,frames_[index+1].action))fraction=0;
    auto visual=fraction>1e-9?interpolatePresentation(from,frames_[index+1],fraction,trig_):static_cast<const PresentationPose&>(from);
    visual=makeCameraView(visual,settings,trig_);cachedFrame_=~0u;
    if(settings.view==NativeView::Original&&!settings.hasCameraOffset()&&fraction<1e-9){
        draw(visual,from.nearTrack,wireframe,from.movingTrack.get(),&from,0,settings.showCockpit,
            NativeView::Original,nullptr,ghost,ghostStyle);return pixels_;
    }
    std::optional<OpponentCarInputs> opponent;
    if(from.opponentEnabled){
        const auto& to=fraction>1e-9?frames_[index+1]:from;
        if(to.opponentEnabled){
            opponent=interpolateOpponent(from.opponent,to.opponent,visual.camera,fraction);
            opponent->wideLinkedView=linked_&&isWideView(settings.view);
        }
    }
    const auto commands=buildViewCommands(visual,from,opponent,viewPadding(settings.view),settings.view!=NativeView::Original?16:0,isWideView(settings.view)?56:0);
    draw(visual,commands,wireframe,from.movingTrack.get(),&from,fraction,settings.showCockpit,settings.view,
        fraction>1e-9?&frames_[index+1]:nullptr,ghost,ghostStyle);
    return pixels_;
}
void RaceScene::draw(const PresentationPose& frame,const NearTrackPresentation& nearTrack,bool wireframe,const TrackPresentationSnapshot* movingTrack,const RaceFrame* discrete,double fraction,bool showCockpit,NativeView view,const RaceFrame* next,const GhostCarPose* ghost,const GhostCarStyle* ghostStyle){
    const bool wide=isWideView(view),extended=view!=NativeView::Original;
    const int padding=viewPadding(view),bottomPadding=wide?56:0;
    if(showCockpit&&!wide)makeRaceBackground(assets_,pixels_);else pixels_.assign(viewWidth(view)*200,0);
    const auto ghostRaster=ghost?std::optional{ghostRenderer_.rasterize(*ghost,*ghostStyle,frame.camera,projection_,padding,extended,bottomPadding)}:std::nullopt;
    const auto* silhouette=ghostRaster?ghostRaster->silhouette():nullptr;
    const bool captureDepth=ghostRaster&&ghostStyle->occlusion&&(silhouette||ghostStyle->auditTrackDepth);
    const auto* depthMask=captureDepth&&!ghostStyle->auditTrackDepth?silhouette:nullptr;
    const auto mountains=projectMountainHorizon(mountains_,frame.pose.yaw,frame.camera,padding);
    const auto ghostDepth=captureDepth?std::optional{refineGhostTrackDepth(nearTrack,movingTrack?movingTrack->progress:presentationTrack_,frame.pose,frame.camera)}:std::nullopt;
    statistics_=renderer_.drawFrame(movingTrack?movingTrack->mesh:mesh_,movingTrack?movingTrack->sides:sides_,mountains,frame.camera,projection_,assets_.palette,pixels_,wireframe,ghostDepth?&*ghostDepth:&nearTrack,padding,extended,bottomPadding,captureDepth,depthMask);
    ghostStatistics_={};
    if(ghostRaster)ghostStatistics_=ghostRenderer_.composite(*ghostRaster,pixels_,renderer_.worldCoverage(),
        captureDepth?&renderer_.worldInverseDepth():nullptr,!depthMask);
    if(extended&&showCockpit){
        if(wide){
            // A solid cage can go straight onto the world, including during
            // indexed fades. Only the blended version needs a separate layer.
            auto& cage=translucentRollCage_?cage_:pixels_;
            if(translucentRollCage_)cage.assign(pixels_.size(),transparentPixel);
            composeWidescreenFrame(assets_,cage);
            foreground_.assign(320*200,transparentPixel);composeCage(assets_,frame.cockpit,foreground_,true);
            compositeCentredFrame(foreground_,cage);
            if(translucentRollCage_)compositeUpperFrame(assets_,cage,pixels_,bitmapOnly_);
        }else composeCockpitFrame(assets_,pixels_);
    }
    if(wide)foreground_.assign(320*200,transparentPixel);
    auto& foreground=wide?foreground_:pixels_;
    if(discrete){
        const auto particles=next?interpolateNativeDrivingParticles(discrete->particleDraws,next->particleDraws,fraction):discrete->particleDraws;
        composeNativeDrivingParticles(assets_,particleData_,particles,discrete->particleFrameCounter,foreground);
    }
    if(discrete&&showCockpit){
        if(next)composeInterpolatedNativeChains(assets_,discrete->chainDraws,next->chainDraws,fraction,foreground);
        else composeNativeChains(assets_,discrete->chainDraws,foreground);
    }
    if(showCockpit)composeCockpit(assets_,frame.cockpit,foreground,extended,!wide);
    if(discrete&&showCockpit){
        auto instruments=runningLapHundredths_?discrete->hundredthsInstrumentPixels:discrete->instrumentPixels;
        if(ghostTimingCategory_==TimingCategory::Enhanced){
            auto at=discrete->presentationMicroseconds;if(next)at+=std::llround((next->presentationMicroseconds-at)*fraction);
            composeEnhancedClock(instruments,assets_.font,queryEnhancedClock(discrete->enhancedClock,next?&next->enhancedClock:nullptr,at));
        }
        for(unsigned n=0;n<instruments.size();++n)foreground[320*cockpitInstrumentTop+n]=assets_.palette[instruments[n]];
        const unsigned vblank=std::min(6u,unsigned(std::floor(fraction*6+1e-9)));
        const auto placements=next?interpolateNativeWheelSprites(discrete->wheelSprites,next->wheelSprites,discrete->cockpit,next->cockpit,fraction):discrete->wheelSprites;
        if(!bitmapOnly_)composeNativeWheelSprites(wheelAssets_,placements,discrete->wheelTimeline[vblank],foreground);
        drawNativeRaceMessage(linked_?linked_->initial:simulation_->initial,assets_,discrete->message,foreground);
    }
    if(wide)compositeCentredFrame(foreground,pixels_);
}
void RaceScene::saveBitmap(const std::filesystem::path& path) const {
    if(!isRaceCanvasSize(pixels_.size()))throw std::runtime_error("Render a frame before exporting");
    const auto width=std::uint32_t(pixels_.size()/200);
    std::ofstream out(path,std::ios::binary);if(!out)throw std::runtime_error("Cannot create rendered bitmap");
    const std::uint32_t size=54+width*200*4;out.put('B');out.put('M');littleLong(out,size);littleLong(out,0);littleLong(out,54);
    littleLong(out,40);littleLong(out,width);littleLong(out,std::uint32_t(-200));littleWord(out,1);littleWord(out,32);littleLong(out,0);
    littleLong(out,width*200*4);littleLong(out,2835);littleLong(out,2835);littleLong(out,0);littleLong(out,0);
    for(auto pixel:pixels_)littleLong(out,pixel);if(!out)throw std::runtime_error("Rendered bitmap write failed");
}
} // namespace scr::runtime
