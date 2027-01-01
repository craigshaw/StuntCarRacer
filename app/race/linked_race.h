#pragma once
#include "audio/engine_audio.h"
#include "race/linked_exchange.h"
#include "session/linked_fixture.h"
#include "state/native_race.h"
#include "render/wheel_animation.h"
#include <memory>

namespace scr::runtime {
enum class LinkedPhase { placement, secondPlacement, driving, paused, finished };
enum class LinkedBoundary { nearRoad, received, scene, timed };
enum class SeatOrder { firstThenSecond, secondThenFirst };
struct LinkedInput {
    unsigned mask{};
    bool pause{},quit{};
};
struct LinkedResult {
    std::uint8_t outcome{},winnerId{},fastestId{};
    std::uint8_t displayFlags{},bestLapHolder{},bestRaceHolder{};
    std::array<std::uint8_t,12> lapRecordName{},raceRecordName{};
    std::array<unsigned,2> points{},damageRemaining{};
    std::array<PackedLapTime,24> times{};
    RaceTransitionAction exit{};
    std::uint8_t outcomeFor(unsigned seat) const {
        return seat?std::uint8_t(outcome^0xc0):outcome;
    }
};
struct LinkedFrame {
    TrackProgressState progress{};
    std::uint16_t behindProgress{},minimumBoundary{};
    std::uint8_t behindSegment{},bridgePhase{},bridgeActive{};
    std::array<WheelAnimationState,7> wheels{};
};
struct LinkedSeat {
    using Simulation=state::replay::NativeReplay;
    explicit LinkedSeat(const NativeMemory& grid);
    Simulation state;
    LinkedPhase phase{LinkedPhase::placement};
    LinkedCar sent{};
    unsigned updates{},controls{},placementWaits{},fadeWaits{};
    LinkedFrame previous{},frame{};
    EngineAudioState engine{};
private:
    friend class LinkedRace;
    DriveInputLatch inputs;
    RaceTransitionState paused{};
    std::uint8_t spawn{};
    WheelAnimationState wheels{};
};
// Observers are synchronous and read-only. The scene boundary precedes
// effects and bridge animation, exactly where a viewport needs to capture.
using LinkedObserver=std::function<void(unsigned,LinkedBoundary,const LinkedSeat&)>;
// Compatibility of verified fresh imports, before track selection.
std::uint64_t linkedStartupIdentity(const NativeMemory& fresh);
// Stable diagnostics in role order, independent of the local camera.
struct LinkedDigest {
    std::uint64_t match{};
    std::array<std::uint64_t,2> memory{},driver{};
};
class LinkedRace {
public:
    LinkedRace(const NativeMemory& fresh,const LinkedFixture&,SeatOrder=SeatOrder::firstThenSecond);
    const LinkedSeat& seat(unsigned i) const {return *seats_.at(i);}
    // HUD consumers receive the same ordered, read-only events as local play.
    void setPresentation(unsigned i,state::replay::ReplayPresentationObserver observer) {
        seats_.at(i)->state.presentation=std::move(observer);
    }
    void clearInputs() noexcept {for(auto& s:seats_)s->inputs.clear();}
    void sample(unsigned i,unsigned mask){seats_.at(i)->inputs.sample(mask);}
    unsigned exchanges() const {return exchanges_;}
    bool paused() const;
    const std::optional<LinkedResult>& result() const {return result_;}
    // Pass the same pristine startup image used to construct this race.
    LinkedDigest digest(const NativeMemory& fresh)const;
    // One rendezvous, including placement. Each driving pass has the same
    // fixed 120 ms step as RaceScene. A stopped race consumes no inputs.
    bool step(const std::array<LinkedInput,2>&,const LinkedObserver& observer={});
    void resume();
private:
    void send(unsigned,LinkedInput);
    void receive(unsigned,const LinkedObserver&);
    void afterPause(LinkedSeat&);
    void finish();
    void interrupts(LinkedSeat&);
    LinkedFixture fixture_;
    std::array<unsigned,2> order_{{0,1}};
    std::array<std::unique_ptr<LinkedSeat>,2> seats_;
    EngineAudioData engineData_;
    WheelAnimationData wheelData_;
    unsigned exchanges_{};
    std::optional<LinkedResult> result_;
};
} // namespace scr::runtime
