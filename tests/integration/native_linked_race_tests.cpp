// Native-only exhibition. No CPU, capture, display, devices or profile.
#include "assets/native_startup.h"
#include "race/linked_race.h"
#include "linked_inputs.h"
#include <iostream>

namespace {
using namespace scr::runtime;
void check(bool ok,const char* message) {
    if(!ok)throw std::runtime_error(message);
}
template<class F> void rejects(F f) {
    try {f();}catch(const std::invalid_argument&){return;}
    throw std::runtime_error("Invalid linked race accepted");
}
void same(const LinkedRace& a,const LinkedRace& b) {
    for(unsigned i=0;i<2;++i){
        const auto& x=a.seat(i);
        const auto& y=b.seat(i);
        if(x.state.ram!=y.state.ram||x.phase!=y.phase||x.updates!=y.updates||
           x.controls!=y.controls||x.engine.pitchAccumulator!=y.engine.pitchAccumulator||
           x.frame.wheels.back().phase!=y.frame.wheels.back().phase) {
            std::cerr<<"exchange "<<a.exchanges()<<" seat "<<i<<'\n';
            throw std::runtime_error("Seat evaluation order affects simulation");
        }
    }
}
void race(const NativeMemory& fresh,const std::vector<scr::test::LinkedInputs>& rows) {
    LinkedRace normal(fresh,{}),reverse(fresh,{},SeatOrder::secondThenFirst);
    unsigned scenes=0;
    for(const auto& input:rows){
        check(normal.step(input),"Early finish");
        check(reverse.step(input,[&](unsigned,LinkedBoundary b,const LinkedSeat& s){
            if(b==LinkedBoundary::scene){
                ++scenes;
                check(s.frame.progress.playerSegment==s.state.ram[0x1bb1c],"Stale scene");
            }
        }),"Early reverse-order finish");
        same(normal,reverse);
    }
    check(scenes==2*rows.size()&&normal.result()&&reverse.result(),"Incomplete native race");
    const auto& r=*normal.result();
    check(r.exit==scr::RaceTransitionAction::raceEnd&&r.outcomeFor(0)==0x40&&r.outcomeFor(1)==0x80&&
          r.winnerId==11&&r.fastestId==10&&r.points==std::array<unsigned,2>{2,1},"Scoring");
    check(r.times[23].minutes&& !r.times[22].minutes&&!r.times[22].seconds&&!r.times[22].subseconds,
          "Finished and incomplete totals");
    check(!normal.step({})&&normal.exchanges()==rows.size()&&r.points==reverse.result()->points,"Repeated scoring");
    for(unsigned i=0;i<2;++i) {
        const auto& s=normal.seat(i);
        check(s.phase==LinkedPhase::finished&&s.updates+2==rows.size()&&s.state.restarts==1,"Placement schedule");
        check(s.placementWaits==6&&s.fadeWaits==6,"Initial placement and fade waits");
    }
}
void diagnostics(const NativeMemory& fresh) {
    LinkedRace race(fresh,{});
    const auto start=race.digest(fresh);
    LinkedFixture modern{};
    modern.drivers[1].preset=DriveControlPreset::Modern;
    check(start.match!=LinkedRace(fresh,modern).digest(fresh).match,"Fixture omitted from digest");
    // Both held masks are now zero, but the first driver has an unconsumed tap.
    race.sample(0,4);race.sample(0,0);
    const auto pending=race.digest(fresh);
    check(start.memory==pending.memory&&start.match==pending.match&&start.driver[0]!=pending.driver[0]&&
          start.driver[1]==pending.driver[1],"Missing or misattributed pending input");
    race.clearInputs();
    check(start.driver==race.digest(fresh).driver,"Clearing input changed the starting state");
    auto changed=std::make_unique<NativeMemory>(fresh);
    (*changed)[0xe716]^=1;
    try {race.digest(*changed);}catch(const std::logic_error&){return;}
    throw std::runtime_error("Unexpected change in import-specific memory ignored");
}
void controls(const NativeMemory& fresh) {
    LinkedFixture fixture{};
    fixture.drivers[1].preset=DriveControlPreset::Modern;
    LinkedRace pair(fresh,fixture);
    rejects([&]{pair.step({{{0},{32}}});});
    check(!pair.exchanges(),"Invalid input advanced simulation");
    pair.step({{{5},{9}}});
    pair.step({});
    check(!pair.seat(0).updates&&!pair.seat(1).updates,"Placement consumed controls");
    pair.step({});
    check(pair.seat(0).controls==5&&pair.seat(1).controls==8,"Placement input latches");
    for(int i=0;i<160;++i)pair.step({{{1},{1}}});
    pair.step({});
    check(pair.seat(0).state.ram[0x1bba8]&&!pair.seat(1).state.ram[0x1bba8],"Independent gas release");
    pair.step({{{0,true},{0,true}}});
    check(pair.seat(1).state.ram[0x1bba5]==0x80&&!pair.paused(),"Simultaneous pause ownership");
    pair.step({});
    check(pair.paused()&&!pair.step({}),"Pause freeze");
    pair.resume();
    check(pair.step({{{0,false,true},{0,false,true}}})&&pair.result()&&pair.result()->winnerId==10,
          "Simultaneous retirement");
    rejects([&]{LinkedRace invalid(fresh,{8});});
    fixture.drivers[0].damageRemaining=11;
    rejects([&]{LinkedRace invalid(fresh,fixture);});
    rejects([&]{auto local=std::make_unique<LinkedSeat::Simulation>(pair.seat(0).state.ram);});
}
void bridge(const NativeMemory& fresh) {
    LinkedRace pair(fresh,{5}),reverse(fresh,{5},SeatOrder::secondThenFirst);
    for(unsigned n=0;n<444;++n) {
        const scr::test::LinkedInputs inputs{{{n>=160?5u:1u},{2}}};
        check(pair.step(inputs)&&reverse.step(inputs),"Early bridge exit");
        same(pair,reverse);
        for(unsigned i=0;i<2;++i) {
            const auto& seat=pair.seat(i);
            check(!n||seat.frame.bridgePhase==seat.previous.bridgePhase||
                  seat.frame.bridgePhase==std::uint8_t(seat.previous.bridgePhase+1),"Bridge history");
        }
    }
    check(pair.result()&&reverse.result()&&pair.result()->outcome==0&&
          pair.seat(0).state.ram[0x1bbe2]==0x40&&pair.seat(0).state.restarts==2&&
          pair.seat(1).state.restarts==1,"Expected first driver lift and second driver wreck");
}
}
int main(int argc,char** argv)try {
    check(argc>=3,"Expected asset pack, paired inputs and optional alternate pack");
    const auto rows=scr::test::readLinkedInputs(argv[2],1614);
    for(int i=1;i<argc;++i)if(i!=2) {
        const auto game=startNativeGame(argv[i]);
        const auto initial=std::make_unique<NativeMemory>(*game.memory);
        diagnostics(*game.memory);
        race(*game.memory,rows);
        controls(*game.memory);
        bridge(*game.memory);
        check(*initial==*game.memory,"Exhibition mutated the source game");
    }
    std::cout<<"Linked native race, presets, pause, retirement, Draw Bridge and both seat orders passed\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
