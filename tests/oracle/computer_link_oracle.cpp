// Two independent MC68000 contexts. The test cable only moves queued bytes.
// The disk code builds and checks packets and runs both sides of the race.
#include "assets/native_asset_initialization.h"
#include "race/native_race_initialization.h"
#include "race/linked_race.h"
#include "state/linked_exchange_adapter.h"
#include "linked_inputs.h"
#include "state/draw_bridge_adapter.h"
#include "state/native_race.h" // Convert five-bit controls to joystick hardware.
#include "m68k.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Ram = scr::NativeMemory;
using Byte = std::uint8_t;
using Packet = std::array<Byte,28>;
using namespace scr::runtime;
constexpr unsigned stackBase=0x8f000, stackTop=0x90000, stopPc=0xa0000;
constexpr unsigned sent=0x573c4, received=0x576ca, loop=0x5d47e;
Ram initial;
unsigned instructions{},exchanges{},nativeExchanges{},offGrid{};
void check(bool ok,const char* message) {
    if(!ok)throw std::runtime_error(message);
}

struct Peer {
    Ram ram;
    std::array<Byte,stackTop-stackBase> stack{};
    std::vector<Byte> cpu;
    scr::ControllerHardware pad{};
    unsigned target{},pc{},fault{},starts{},updates{},placementWaits{},fadeWaits{};
    bool stopped{};
    void prepare(unsigned role,unsigned track,unsigned league);
    void start(unsigned entry);
    void runTo(unsigned address);
    Packet drain();
    void deliver(const Packet& packet);
};
Peer first,second;
Peer* current;

unsigned read(unsigned address) {
    auto& p=*current;
    if(address<p.ram.size())return p.ram[address];
    if(address>=stackBase&&address<stackTop)return p.stack[address-stackBase];
    if(address>=stopPc&&address<stopPc+4) {
        constexpr Byte stop[]{0x4e,0x72,0x27,0};
        return stop[address-stopPc];
    }
    switch(address) {
    case 0xbfe001:return p.pad.ciaPortA;
    case 0xbfe201:return p.pad.ciaDataDirection;
    case 0xbfd000:case 0xbfd200:return 0;
    case 0xdff00c:return p.pad.joy1dat>>8;
    case 0xdff00d:return Byte(p.pad.joy1dat);
    case 0xdff002:case 0xdff003:return 0; // Blitter idle.
    case 0xdff018:return 0; // Hold the serial transmitter until both peers yield.
    default:p.fault=address;return 0;
    }
}
void write(unsigned address,unsigned value) {
    auto& p=*current;
    if(address<p.ram.size())p.ram[address]=Byte(value);
    else if(address>=stackBase&&address<stackTop)p.stack[address-stackBase]=Byte(value);
    else if(address==0xbfe201)p.pad.ciaDataDirection=Byte(value);
    else if(address==0xbfd000||address==0xbfd200||address==0xbfdd00||address==0xbfde00||
            address==0xbfdf00||address==0xbfee01||address==0xbfef01||address==0xbfed01||
            address==0xbfe601||address==0xbfe701)return;
    else if(address<0xdff000||address>=0xdff200)p.fault=address;
}
void hook(unsigned address) {
    auto& p=*current;
    p.pc=address;
    // Save before executing the requested instruction. The STOP below only
    // terminates this slice. The next run restores the saved context.
    if(p.fault||address<0xe700||address>=0x722dc||address==p.target) {
        p.stopped=address==p.target&&!p.fault;
        m68k_get_context(p.cpu.data());
        m68k_set_reg(M68K_REG_PC,stopPc);
        m68k_end_timeslice();
        return;
    }
    ++instructions;
    if(address==0x5d402)++p.starts;
    if(address==0x64ea0)++offGrid;
    if(address==0x5d426||address==0x5d44a)p.placementWaits+=p.ram[0x616d8];
    if(address==0x5d464)p.fadeWaits+=p.ram[0x616d8];
    if(address==loop)++p.updates;
    if(address==0x57198)p.ram[0x571a8]=0; // Complete the CIA delay, no interrupt timing.
    // Headless frame and fade waits, including the entry palette fade.
    if(address==0x5dac0||address==0x5ba42||address==0x64470||address==0x64516) {
        p.ram[0x616d8]=0;
        p.ram[0x616da]=0;
    }
}

void Peer::start(unsigned entry) {
    current=this;
    cpu.resize(m68k_context_size());
    m68k_pulse_reset();
    for(unsigned i=0;i<15;++i)m68k_set_reg(static_cast<m68k_register_t>(M68K_REG_D0+i),0);
    m68k_set_reg(M68K_REG_SR,0x2700);
    m68k_set_reg(M68K_REG_SP,stackTop-4);
    for(unsigned i=0;i<4;++i)stack[stack.size()-4+i]=Byte(stopPc>>(24-i*8));
    m68k_set_reg(M68K_REG_PC,entry);
    m68k_get_context(cpu.data());
}
void Peer::prepare(unsigned role,unsigned track,unsigned league) {
    ram=initial;
    stack.fill(0);
    starts=updates=fault=placementWaits=fadeWaits=0;
    pad=scr::state::replay::hardware(0);
    ram[0x5eb76]=1;
    // Exhibition fixture, equivalent to the track reset at 0x5d038.
    std::fill_n(ram.begin()+0x1c908,72,0);
    std::fill_n(ram.begin()+0x1c908,16,9);
    ram[0x57c3c]=Byte(role);
    ram[0x1c9d0]=Byte(league);
    start(0x5ab46);
    runTo(stopPc);
    ram[0x1ca29]=ram[0x1ca28];
    ram[0x1ca22]=0x80;
    ram[0x57c5b]=ram[0x57c63]=0;
    std::fill_n(ram.begin()+0xf254,4,0);
    scr::initializeNativeTrack(ram,track);
    if(scr::state::drawBridge::animate(ram).geometryUpdated)scr::rebuildNativeTrackGeometryCache(ram);
    start(0x5d326);
}
void Peer::runTo(unsigned address) {
    current=this;
    target=address;
    stopped=false;
    m68k_set_context(cpu.data());
    m68k_execute(30000000);
    if(!stopped||(address==stopPc&&m68k_get_reg(cpu.data(),M68K_REG_SP)!=stackTop)) {
        std::cerr<<"Role "<<std::hex<<unsigned(ram[0x57c3c])<<" pc="<<pc<<" target="<<address
                 <<" bus="<<fault<<std::dec<<" exchange="<<exchanges<<'\n';
        throw std::runtime_error("Computer Link boundary missed");
    }
}
Packet Peer::drain() {
    auto& cursor=ram[0xf257];
    Packet packet{};
    check(Byte(ram[0xf256]-cursor)==packet.size(),"Unexpected serial queue length");
    for(auto& byte:packet)byte=ram[0xec56+cursor++];
    unsigned sum=0;
    for(unsigned i=0;i<26;++i)sum+=packet[i]+1;
    check(packet[3]==0x87&&packet[4]==0x65&&sum==(unsigned(packet[26])<<8|packet[27]),
          "Unexpected frame marker or sum");
    check(packet[0]==ram[0x1bb1c]&&packet[1]==ram[0x1bb0a]&&packet[2]==ram[0x1bb0b]&&
          packet[11]==ram[0x1bd30]&&packet[12]==ram[0x1bd31]&&packet[25]==ram[0x1bbc9],
          "Unexpected sender fields");
    return packet;
}
void Peer::deliver(const Packet& packet) {
    check(ram[0xf254]==ram[0xf255],"Unread serial data");
    for(auto byte:packet)ram[0xeb56+ram[0xf254]++]=byte;
}
void pairUp(unsigned track,unsigned league=0) {
    first.prepare(0x80,track,league);
    second.prepare(0x40,track,league);
}
void schedule() {
    pairUp(0);
    // Recover the period and seat swap from original fixture selection,
    // independently of any assumption about the order of the pair table.
    for(unsigned n=2;n<=8;++n) {
        const unsigned period=n*(n-1)/2;
        bool seen[12][12]{};
        unsigned order[28]{};
        unsigned perTrack[12]{};
        for(unsigned i=0;i<period*2;++i) {
            for(auto* p:{&first,&second}) {
                p->ram[0x5eb76]=Byte(n-1);
                p->ram[0x57c72]=0;
                p->ram[0x57c73]=Byte(i);
                p->start(0x5ab46);
                p->runTo(stopPc);
            }
            const unsigned a=first.ram[0x5eb79], b=second.ram[0x5eb79];
            check(a!=b&&a>=12-n&&a<12&&b>=12-n&&b<12,"Invalid linked fixture");
            check(a==second.ram[0x1ca28]&&b==first.ram[0x1ca28],"Role swap mismatch");
            if(n==2)check(a==11&&b==10,"Two-driver assignment changed");
            if(i<period)order[i]=12*a+b;
            else check(order[i-period]==12*a+b,"Fixture orientation changed on wrap");
            if(i%period==0)for(auto& row:seen)std::fill_n(row,12,false);
            check(!seen[a][b],"Repeated pairing");
            seen[a][b]=seen[b][a]=true;
            ++perTrack[a];
            ++perTrack[b];
            if(n>2&&(i+1)%n==0) {
                for(unsigned id=12-n;id<12;++id)check(perTrack[id]==2,"Unbalanced track");
                std::fill_n(perTrack,12,0);
            }
        }
    }
}
Packet encode(const scr::LinkedCar& car) {
    Packet p{};
    unsigned n=0;
    auto word=[&](unsigned w){p[n++]=Byte(w>>8);p[n++]=Byte(w);};
    p[n++]=car.segment;word(car.progress);word(0x8765);
    for(auto wheel:car.wheels)word(wheel);
    word(car.speed);word(car.roadPosition);
    const auto& r=car.requests;
    for(auto b:{r.pause,r.quit,r.blink,r.wreck,r.startTimer,car.damageAndSide,car.time.minutes,
                car.time.seconds,car.time.subseconds,car.displayDuration,car.frame})p[n++]=b;
    unsigned sum=0;
    for(unsigned i=0;i<n;++i)sum+=p[i]+1;
    word(sum);
    return p;
}
void compare(const Ram& original,const LinkedSeat& seat,unsigned at,unsigned count,const char* field) {
    const auto& r=seat.state.ram;
    for(unsigned a=at;a<at+count;++a)if(original[a]!=r[a]){
        std::cerr<<"exchange="<<exchanges<<" phase="<<unsigned(seat.phase)<<" track="<<unsigned(r[0x1ca33])
                 <<" role="<<std::hex<<unsigned(r[0x57c3c])<<" field="<<field<<" at="<<a
                 <<" original="<<unsigned(original[a])<<" native="<<unsigned(r[a])<<std::dec<<'\n';
        throw std::runtime_error("Linked state mismatch");
    }
}
void compareBoundary(Peer& p,const Packet& packet,LinkedBoundary boundary,const LinkedSeat& seat) {
    auto match=[&](unsigned at,unsigned n,const char* name){compare(p.ram,seat,at,n,name);};
    if(boundary==LinkedBoundary::nearRoad){
        const auto sentNative=encode(seat.sent);
        for(unsigned i=0;i<packet.size();++i)if(packet[i]!=sentNative[i]){
            std::cerr<<"exchange="<<exchanges<<" role="<<unsigned(p.ram[0x57c3c])
                     <<" phase="<<unsigned(seat.phase)<<" packet["<<i<<"] original="
                     <<unsigned(packet[i])<<" native="<<unsigned(sentNative[i])<<'\n';
            throw std::runtime_error("Linked sender mismatch");
        }
        p.runTo(0x64f80);
        match(0x1bb1c,2,"segments");match(0x1bb0a,4,"progress");
        match(0x1bba6,1,"near segment");match(0x1bc24,2,"near progress");
        match(0x1bb0e,1,"near progress offset");match(0x1bc26,2,"near visibility");
        match(0x63ede,2,"near minimum");match(0x1bb58,1,"near depth");
        match(0x1bb9c,1,"off track");match(0x1bb9b,1,"valid segment");
        match(0x1bcd8,18,"position and angles");match(0x1bd2c,6,"velocity");
        match(0x1bb47,1,"controls");match(0x1bb62,1,"boost");match(0x1bb95,1,"fuel");
        match(0x625a2,5,"pre-contact RNG");
    } else if(boundary==LinkedBoundary::received) {
        p.runTo(received);
        match(0x1bd66,6,"wheel heights");match(0x1bbec,4,"offset and speed");
        match(0x1bbdf,4,"timer, damage, side and wreck");match(0x1bb6c,1,"blink");
        match(0x1bb64,1,"quit");match(0x1bba5,1,"pause");match(0x57c61,1,"remote damage");
        match(0x1bb76,1,"remote display");match(0x1c908,72,"received clocks");
    } else if(boundary==LinkedBoundary::scene) {
        p.runTo(0x576ec);
        match(0x1bf64,8,"footprint");match(0x1bc3e,2,"signed distance");match(0x1bc38,2,"distance");
        match(0x1bd54,6,"forces");match(0x1bb46,1,"collision");match(0x1bbeb,1,"contact latch");
        match(0x1bbc3,1,"collision timer");match(0x1bbc7,1,"drafting");
        match(0x1bb4f,3,"accumulated damage");match(0x1bb54,1,"damage active");
        match(0x1bd86,8,"opponent bounds");
        match(0x1bd96,8,"opponent X");match(0x1bdb6,8,"opponent Z");
    } else {
        p.runTo(seat.phase==LinkedPhase::placement?0x5d420:seat.phase==LinkedPhase::secondPlacement?0x5d43e:0x5d4b4);
        match(0x625a2,5,"RNG");match(0x1bbc9,1,"frame");match(0x1bbcd,1,"throttle");
        match(0x1c908,72,"time banks");match(0x57c6b,3,"buffered clock");
        match(0x1bb1e,4,"lap gates");match(0x1bbcc,1,"display duration");
        match(0x1ca23,2,"holders");match(0x1bbaf,1,"completion");match(0x1bbb4,1,"outcome");
        match(0x1bbb1,2,"record flags");match(0x5ec48,12,"lap name");match(0x5ec55,12,"race name");
        match(0x1bb6c,1,"blink");match(0x1bb6f,1,"exit gate");match(0x1c9cf,1,"holes");
        match(0x1bb55,1,"damage strip");match(0x1bb73,1,"impact cooldown");
        match(0x1bb3f,1,"bridge hold");match(0x1bbb0,1,"bridge phase");
        if(p.ram[0x1ca33]==5){
            namespace bridge=scr::state::drawBridge;
            match(0x1c982,5,"bridge guidance");
            match(bridge::geometryAddress(bridge::readData(p.ram).geometryOffset),0x48,"bridge geometry");
        }
    }
}
void exchange(LinkedRace* race=nullptr,std::array<LinkedInput,2> inputs={}) {
    if(race)for(unsigned i=0;i<2;++i) {
        auto& p=i?second:first;
        p.pad=scr::state::replay::hardware(inputs[i].mask);
        p.ram[0xead6+0x19]=inputs[i].pause?0xb3:0;
        p.ram[0xead6+0x45]=inputs[i].quit?0xb3:0;
    }
    first.runTo(sent);
    second.runTo(sent);
    const auto a=first.drain(),b=second.drain();
    first.deliver(b);
    second.deliver(a);
    if(race){
        check(race->step(inputs,[&](unsigned i,LinkedBoundary boundary,const LinkedSeat& seat){
            compareBoundary(i?second:first,i?b:a,boundary,seat);
        }),"Native simulation stopped early");
        if(!race->result())for(unsigned i=0;i<2;++i){
            auto& p=i?second:first;
            const auto& s=race->seat(i);
            const auto next=s.phase==LinkedPhase::placement?0x5d402:
                            s.phase==LinkedPhase::secondPlacement?0x5d42c:
                            s.phase==LinkedPhase::paused?0x57b86:loop;
            p.runTo(next);
            compare(p.ram,s,0x1bb41,1,"restart countdown");
            compare(p.ram,s,0x1bb75,1,"completion check");
            compare(p.ram,s,0x1bba4,2,"pause");
            compare(p.ram,s,0x1bbc8,1,"swap");
            check(s.updates==p.updates&&s.state.restarts==p.starts,"Phase count mismatch");
            check(s.placementWaits==p.placementWaits&&s.fadeWaits==p.fadeWaits,"Placement wait mismatch");
        }
        ++nativeExchanges;
        ++exchanges;
        return;
    }
    for(auto* p:{&first,&second}) {
        p->runTo(received);
        const auto& packet=p==&first?b:a;
        const auto& r=p->ram;
        check(r[0x1bb1d]==packet[0]&&r[0x1bb0c]==packet[1]&&r[0x1bb0d]==packet[2]&&
              std::equal(packet.begin()+5,packet.begin()+11,r.begin()+0x1bd66)&&
              r[0x1bbee]==packet[11]&&r[0x1bbef]==packet[12]&&r[0x1bbe0]==packet[20]&&
              r[0x57c61]==(packet[20]&15)&&r[0x1c909]==packet[21]&&r[0x1c921]==packet[22]&&
              r[0x1c939]==packet[23]&&r[0x1bb76]==packet[24]&&!r[0x57c3a]&&!r[0x57c6e],
              "Peer state differs from packet");
    }
    ++exchanges;
}
// Move a complete control frame or result block between the original rings.
void transfer(Peer& from,Peer& to,unsigned count) {
    auto& src=from.ram;
    auto& dst=to.ram;
    check(Byte(src[0xf256]-src[0xf257])==count&&dst[0xf254]==dst[0xf255],"Serial block size");
    for(unsigned n=0;n<count;++n)dst[0xeb56+dst[0xf254]++]=src[0xec56+src[0xf257]++];
}
void handshake(unsigned senderEnd,unsigned receiverEnd) {
    // Both commands, then the repeated command and acknowledgement. Leave the
    // final unsolicited acknowledgement queued during the quiet interval.
    first.runTo(0x57a5e);
    second.runTo(0x579da);
    transfer(first,second,9);
    transfer(second,first,9);
    first.runTo(0x57a58);
    first.runTo(0x57a5e);
    second.runTo(0x57a28);
    transfer(first,second,9);
    transfer(second,first,9);
    first.runTo(senderEnd);
    second.runTo(receiverEnd);
    check(first.ram[0x57c5e]==0xaa,"Missing control acknowledgement");
}
void connect() {
    pairUp(0);
    for(auto* p:{&first,&second}) {
        p->ram[0x57c3c]=0;
        p->start(0x57c78);
        p->runTo(0x57cae);
    }
    first.runTo(0x57d1e);
    transfer(first,second,1);
    second.runTo(0x57d3c);
    transfer(second,first,6);
    first.runTo(0x57d3c);
    check(first.ram[0x57c3c]==0x80&&second.ram[0x57c3c]==0x40,"Pairing failed");
    for(auto* p:{&first,&second}) {
        p->ram[0x57c5b]=0x80;
        p->pad=scr::state::replay::hardware(p==&first?4:8);
        p->start(0x60bae);
    }
    handshake(stopPc,stopPc);
    check(first.ram[0x1bb47]==4&&second.ram[0x1bb47]==4,"Shared menu controls");
}
void roster() {
    pairUp(0);
    first.ram[0x5eb76]=7;
    for(unsigned i=0;i<192;++i)first.ram[0x1ecaa+i]=Byte(i);
    first.start(0x57ef8);
    second.start(0x57e62);
    first.runTo(0x579b0);
    transfer(first,second,198);
    second.runTo(0x579b0);
    handshake(0x57f32,0x57ea0);
    check(second.ram[0x5eb76]==7&&std::equal(first.ram.begin()+0x1ecaa,first.ram.begin()+0x1ed6a,
          second.ram.begin()+0x1ecaa),"Roster transfer");
    for(unsigned additional:{1,2}) {
        pairUp(0);
        first.ram[0xead6+0x50]=0xb3;
        for(auto* p:{&first,&second}) {
            p->ram[0x5eb76]=Byte(additional);
            p->start(0x58580);
            if(additional==1)p->runTo(stopPc);
        }
        if(additional==2)handshake(stopPc,stopPc);
        const unsigned expected=additional==1?0x80:0;
        check(first.ram[0x57c68]==expected&&second.ram[0x57c68]==expected,"F1 ownership");
    }
}
void transferResult() {
    first.start(0x5867a);
    second.start(0x5867a);
    first.runTo(0x579b0);
    transfer(first,second,105);
    second.runTo(0x579b0);
    check(second.ram[0x57c65]==0x33,"Result block rejected");
    handshake(stopPc,stopPc);
}
void results() {
    for(unsigned flags:{0,0x40,0x80,0xc0}) {
        pairUp(0);
        auto& a=first.ram;
        auto& b=second.ram;
        a[0x1bbb4]=Byte(flags);
        a[0x1ca23]=10;
        a[0x1ca24]=11;
        a[0x1bbb1]=0xc0;
        a[0x1c938]=0x55;
        a[0x5ec48]='A';
        a[0x5ec55]='B';
        b[0x1ca40]=3;
        transferResult();
        check(b[0x1bbb4]==(flags^0xc0)&&b[0x1bbb1]==0xc0&&b[0x1ca23]==10&&b[0x1ca24]==11&&
              b[0x5ec48]=='A'&&b[0x5ec55]=='B'&&b[0x1ca40]==3&&
              std::equal(a.begin()+0x1c908,a.begin()+0x1c950,b.begin()+0x1c908),"Result import");
        for(auto* p:{&first,&second}) {
            p->start(0x5aa84);
            p->runTo(stopPc);
            check(p->ram[0x1c9de + ((flags&0x80)?10:11)]==1&&
                  p->ram[0x1c9ea+((flags&0x40)?10:11)]==1,"Award mismatch");
        }
    }
}
void finish() {
    pairUp(0);
    for(auto* p:{&first,&second}) {
        auto& r=p->ram;
        scr::runtime::initializeNativePlayerConfiguration(r);
        r[0x1bb1c]=r[0x1bb1d]=r[0x1ca32];
        r[0x1bb20]=r[0x1bb21]=3;
        r[0x1c908]=r[0x1c909]=1;
        r[0x1bb76]=0;
        r[0x57c3a]=0;
        auto native=std::make_unique<LinkedSeat>(r);
        native->state.timingStage();
        p->start(0x5db34);
        p->runTo(stopPc);
        compare(r,*native,0x1c908,72,"equal clocks");
        compare(r,*native,0x1bbb4,1,"tie outcome");
        compare(r,*native,0x1ca23,2,"equal record holders");
        check(r[0x1ca23]==r[0x1ca29],"First (remote) equal lap must keep its credit");
        check(r[0x1bb20]==4&&r[0x1bb21]==4&&r[0x1bbaf]==4,"Simultaneous finish");
        check((r[0x1bbb4]&0x80)==(p==&first?0:0x80),"Exact tie must favour role 80");
    }
}
void remoteClock() {
    // A held display already carries a corrected clock. A missing packet
    // suppresses even the crossing that the visible segment would cause.
    for(bool missing:{false,true})for(bool displaying:{false,true}){
        pairUp(0);
        auto& r=first.ram;
        initializeNativePlayerConfiguration(r);
        r[0x1bb1c]=r[0x1ca1b];
        r[0x1bb1d]=r[0x1ca32];
        r[0x1bb21]=1;
        r[0x1bb0d]=5;
        r[0x1c909]=0;r[0x1c921]=0x51;r[0x1c939]=0x12;
        r[0x1bb76]=displaying?2:0;
        r[0x57c3a]=missing?0x80:0;
        auto native=std::make_unique<LinkedSeat>(r);
        native->state.timingStage();
        first.start(0x5db34);
        first.runTo(stopPc);
        compare(r,*native,0x1c908,72,"remote clock gate");
        compare(r,*native,0x1bb1e,4,"remote lap gate");
        check(r[0x1bb21]==(missing?1:2),"Incorrect remote crossing");
        if(displaying&&!missing)check(r[0x1c938+10]==0x12,"Double clock correction");
    }
}
void checkExit(const LinkedRace& race) {
    check(race.result().has_value(),"Missing native result");
    for(unsigned i=0;i<2;++i) {
        auto& p=i?second:first;
        const auto& seat=race.seat(i);
        if(race.result()->exit==scr::RaceTransitionAction::raceEnd){
            p.runTo(0x5d58a);
            // Skip the serial menu control and physical wait for fire.
            p.start(0x5d674);
        } else p.runTo(0x5d674);
        p.runTo(stopPc);
        compare(p.ram,seat,0x1bbb4,1,"exit outcome");
        compare(p.ram,seat,0x1ca40,2,"both damage allowances");
        compare(p.ram,seat,0x1c908,72,"final time banks");
        compare(p.ram,seat,0x636b8,4,"saved RNG");
    }
    check(race.result()->outcome==first.ram[0x1bbb4],"Authoritative result");
    transferResult();
    const auto& result=*race.result();
    for(auto* p:{&first,&second}) {
        const auto& r=p->ram;
        check(result.outcomeFor(p==&first?0:1)==r[0x1bbb4]&&result.displayFlags==r[0x1bbb1]&&
              result.bestLapHolder==r[0x1ca23]&&result.bestRaceHolder==r[0x1ca24],"Result header");
        check(std::equal(result.lapRecordName.begin(),result.lapRecordName.end(),r.begin()+0x5ec48)&&
              std::equal(result.raceRecordName.begin(),result.raceRecordName.end(),r.begin()+0x5ec55),"Result names");
        for(unsigned n=0;n<24;++n) {
            const auto& t=result.times[n];
            check(t.minutes==r[0x1c908+n]&&t.seconds==r[0x1c920+n]&&t.subseconds==r[0x1c938+n],"Result clock");
        }
        p->start(0x5aa84);
        p->runTo(stopPc);
        for(unsigned i=0;i<2;++i) {
            const auto id=11-i;
            check(result.points[i]==2u*r[0x1c9de + id]+r[0x1c9ea+id],"Original points");
        }
    }
}
void threeLaps(const char* path) {
    pairUp(0);
    LinkedRace race(initial,{});
    for(const auto& inputs:scr::test::readLinkedInputs(path,1614))exchange(&race,inputs);
    check(race.exchanges()==1614&&first.ram[0x1bb20]==4&&second.ram[0x1bb20]==3,
          "Expected a driven Little Ramp finish");
    checkExit(race);
    std::cout<<"Three laps in "<<race.exchanges()<<" exchanges, winner="<<unsigned(race.result()->winnerId)
             <<" fastest="<<unsigned(race.result()->fastestId)<<'\n';
}
void wreck(const char* path) {
    pairUp(0);
    LinkedRace race(initial,{});
    unsigned contacts=0;
    for(const auto& inputs:scr::test::readLinkedInputs(path,788)) {
        exchange(&race,inputs);
        if(first.ram[0x1bb46]||second.ram[0x1bb46])++contacts;
    }
    check(!first.ram[0x1bbaf]&&first.ram[0x1bbe2]&&contacts,"Expected contact and a wreck");
    checkExit(race);
    check(race.result()->outcome==(first.ram[0x1bbe2]==0x80?0xc0:0),"Wreck ownership");
    std::cout<<"Wreck after "<<contacts<<" contact exchanges, owner="<<unsigned(first.ram[0x1bbe2])<<'\n';
}
void grid() {
    for(unsigned league:{0,11})for(unsigned track=0;track<8;++track) {
        pairUp(track,league);
        LinkedRace race(initial,{track,league!=0});
        for(unsigned i=0;i<155;++i)exchange(&race,{{{1},{2}}});
        const auto& a=first.ram;
        const auto& b=second.ram;
        check(a[0x1bbc4]&&b[0x1bbc4]&&!a[0x1bbdf]&&!b[0x1bbdf],"Start did not release");
        check(a[0x1bb47]==1&&b[0x1bb47]==2&&a[0x1bd30]>0&&a[0x1bd30]<128&&b[0x1bd30]>=128,
              "Expected independent forward and reverse motion");
        check(first.updates==153&&second.updates==153,"Expected two placement exchanges");
    }
}
void drive() {
    pairUp(0);
    LinkedRace race(initial,{});
    const auto& a=first.ram;
    const auto& b=second.ram;
    for(unsigned i=0;i<460;++i) {
        exchange(&race,{{{i<160?1u:i<430?5u:17u},{}}});
        if(i==0)check((a[0x1bbe1]&0x80)==0&&(b[0x1bbe1]&0x80)!=0,"Grid sides");
        if(i==180)check(a[0x1bb20]==1&&b[0x1bb21]==1&&!b[0x1bb20],"First crossing");
        if(i==429)check(a[0x1bbdf]==1&&!b[0x1bbdf],"Recovery should wait for fire");
    }
    check(first.starts==2&&second.starts==1&&!a[0x1bbdf]&&a[0x1bd30],"Independent restart");
    check(first.updates==456&&second.updates==458,"Asymmetric warm-up schedule");
    std::cout<<"460 exchanges, ordinary loop entries "<<first.updates<<" / "<<second.updates<<'\n';
    exchange(&race,{{{17},{0,false,true}}});
    checkExit(race);
    check(a[0x1bbb4]==0&&b[0x1bbb4]==0xc0,"Remote quit ownership");
    check(race.result()&&race.result()->outcome==0&&race.result()->winnerId==11,"Native remote quit");
}
void reversedDrive() {
    pairUp(0);
    LinkedFixture fixture{};
    fixture.drivers[0].savedSeed=0x17283940;
    fixture.drivers[1].savedSeed=0xaf4702bc;
    fixture.drivers[0].damageRemaining=7;
    fixture.drivers[1].damageRemaining=4;
    for(auto* p:{&first,&second}){
        const auto& driver=fixture.drivers[p==&first?0:1];
        scr::state::memory::writeLong(p->ram,0x636b8,*driver.savedSeed);
        p->ram[0x1ca41]=7;p->ram[0x1ca40]=4;
    }
    LinkedRace race(initial,fixture,SeatOrder::secondThenFirst);
    for(unsigned i=0;i<460;++i)exchange(&race,{{{},{i<160?1u:i<430?5u:17u}}});
    check(first.starts==1&&second.starts>=2,"Reversed controls should lift the second driver");
    exchange(&race,{{{0,false,true},{17}}});
    checkExit(race);
    check(race.result()->outcome==0xc0&&race.result()->winnerId==10,"First driver retirement");
}
void pauseRace() {
    pairUp(0);
    LinkedRace race(initial,{});
    for(unsigned i=0;i<3;++i)exchange(&race);
    exchange(&race,{{{0,true},{}}});
    check(first.ram[0x1bba5]==0x80&&second.ram[0x1bba5]==0x80,"Pause propagation");
    check(first.ram[0x1bba4]==0x80&&!race.paused(),"Pause must arm first");
    exchange(&race);
    check(race.paused()&&!race.step({})&&race.exchanges()==5,"Pause must freeze both seats");
    for(auto* p:{&first,&second}) {
        p->ram[0xead6+0x18]=0xb3; // Both press O.
    }
    handshake(0x57be4,0x57be4);
    // The second handshake drains any pending acknowledgement on entry.
    transfer(second,first,9);
    handshake(0x5da84,0x5da84);
    check(!first.ram[0x1bba5]&&!second.ram[0x1bba5],"Pause must clear on resume");
    race.resume();
    // The final unsolicited acknowledgement expires during the quiet wait.
    check(Byte(second.ram[0xf256]-second.ram[0xf257])==9,"Missing final pause acknowledgement");
    second.ram[0xf257]=second.ram[0xf256];
    for(auto* p:{&first,&second})p->ram[0xead6+0x18]=0;
    exchange(&race,{{{1},{2}}});
}
void bridge() {
    pairUp(5);
    LinkedRace race(initial,{5});
    for(unsigned n=0;n<444;++n)exchange(&race,{{{n>=160?5u:1u},{2}}});
    check(first.starts==2&&second.starts==1&&first.ram[0x1bbe2]==0x40,"Bridge lift and wreck");
    checkExit(race);
    for(bool reversed:{false,true})for(bool lifting:{false,true}){
        pairUp(5);
        for(auto* p:{&first,&second}) {
            auto& r=p->ram;
            const bool approaching=(p==&first)!=reversed;
            r[0x1bb1c]=approaching?0x31:0x38;
            r[0x1bb1d]=approaching?0x38:0x31;
            r[0x1bb3f]=12;
            r[0x1bbb0]=5;
            r[0x1bbcd]=0;
            r[0x1bbdf]=lifting&&approaching?0xe6:0;
            auto native=std::make_unique<LinkedSeat>(r);
            native->state.bridgeStage();
            p->start(0x5a794);
            p->runTo(stopPc);
            check(r[0x1bbb0]==(approaching?6:5),"Opponent-only bridge hold");
            compare(r,*native,0x1bbb0,1,"bridge phase");
            compare(r,*native,0x1c982,5,"bridge guidance");
            namespace bridge=scr::state::drawBridge;
            compare(r,*native,bridge::geometryAddress(bridge::readData(r).geometryOffset),0x48,"bridge shape");
        }
    }
}
void contact() {
    pairUp(0);
    std::array<std::unique_ptr<LinkedSeat>,2> seats;
    for(auto* p:{&first,&second}) {
        auto& r=p->ram;
        scr::runtime::initializeNativePlayerConfiguration(r);
        r[0x1bb1c]=r[0x1ca1b];
        r[0x1bbc4]=0x80;
        r[0x1bba1]=0x7f;
        r[0x1bc5f]=0xc0;
        r[0x1bd30]=p==&first?12:10;
        auto& seat=seats[p==&first?0:1];
        seat=std::make_unique<LinkedSeat>(r);
        seat->sent=scr::state::link::capture(seat->state.ram,false,false);
        p->start(0x571ce);
        p->runTo(sent);
    }
    first.deliver(second.drain());
    second.deliver(first.drain());
    for(auto* p:{&first,&second}) {
        auto& seat=*seats[p==&first?0:1];
        const auto& car=seats[p==&first?1:0]->sent;
        scr::state::link::importProgress(seat.state,car);
        scr::state::link::importCar(seat.state.ram,car);
        scr::state::link::positionOpponent(seat.state);
        p->runTo(stopPc);
        p->start(0x57440);
        p->runTo(0x576e6);
        const auto& r=p->ram;
        check(r[0x1bb46]&&r[0x1bb54]&&r[0x1bb4f],"Contact should produce damage");
        const unsigned impulse=(r[0x1bd58]<<8)|r[0x1bd59];
        check(impulse==(p==&first?0xfefd:0x103),"Forward collision impulse");
        compare(r,seat,0x1bd54,6,"overlap impulse");compare(r,seat,0x1bb4f,3,"overlap damage");
        p->start(0x63e2e);
        p->runTo(stopPc);
        namespace effects=scr::state::effects;
        auto collision=effects::readState(seat.state.ram.data());
        (void)scr::applyOpponentCollisionForces(collision);
        effects::writeState(seat.state.ram.data(),collision);
        compare(r,seat,0x1bd54,6,"consumed forces");compare(r,seat,0x1bd40,6,"springs");
        compare(r,seat,0x1bb46,1,"consumed collision");
        check(!r[0x1bb46]&&!r[0x1bd58]&&!r[0x1bd59],"Suspension consumes contact once");
    }
}
void missingGrid() {
    // Force lookup failure before entering 0x64e4c. This outer path still
    // runs opponent dynamics between the two reads even with AI disabled.
    pairUp(0);
    std::array<std::unique_ptr<LinkedSeat>,2> seats;
    std::array<Packet,2> packets;
    const auto before=offGrid;
    for(unsigned i=0;i<2;++i) {
        auto& p=i?second:first;
        auto& r=p.ram;
        prepareNativeRaceGrid(r);
        r[0x1bb1c]=r[0x1ca1b];
        r[0x1bbc4]=0x80;
        r[0x1bb9f]=2;r[0x1bb9e]=0x1d;r[0x1bc29]=0x1d;
        std::fill_n(r.begin()+0x1c280,256,0xff);
        seats[i]=std::make_unique<LinkedSeat>(r);
        auto& seat=*seats[i];
        seat.state.playerProgressStage();
        check(!seat.state.trackFound,"Expected missing grid cell");
        seat.sent=scr::state::link::capture(seat.state.ram,false,false);
        p.start(0x64e4c);
        p.runTo(sent);
        packets[i]=p.drain();
    }
    for(unsigned i=0;i<2;++i){
        auto& p=i?second:first;
        p.deliver(packets[1-i]);
        auto& seat=*seats[i];
        const auto& remote=seats[1-i]->sent;
        scr::state::link::importProgress(seat.state,remote);
        compareBoundary(p,packets[i],LinkedBoundary::nearRoad,seat);
        scr::state::link::importCar(seat.state.ram,remote);
        compareBoundary(p,packets[i],LinkedBoundary::received,seat);
        scr::state::link::positionOpponent(seat.state);
        compareBoundary(p,packets[i],LinkedBoundary::scene,seat);
    }
    check(offGrid==before+2,"Original lookup should miss on both sides");
}
void frameSkew() {
    // Counter arithmetic wraps in a byte. The lagging receiver marks its
    // next read for omission. Its peer immediately sends the same frame again.
    pairUp(0);
    first.runTo(0x571ce);
    second.runTo(0x571ce);
    first.ram[0x1bbc9]=255;
    second.ram[0x1bbc9]=0;
    first.runTo(sent);
    second.runTo(sent);
    const auto a=first.drain(),b=second.drain();
    first.deliver(b);
    second.deliver(a);
    first.runTo(received);
    check(first.ram[0x57c6e]==0x80,"Ahead packet did not arm read suppression");
    second.runTo(0x576a8);
    second.runTo(sent);
    check(second.drain()==b,"Unexpected retransmission");
    first.runTo(sent);
    first.runTo(0x5743e);
    check(first.ram[0x57c3a]==0x80&&!first.ram[0x57c6e],"Read suppression not consumed");
}
void damagedPacket() {
    pairUp(0);
    first.runTo(sent);
    second.runTo(sent);
    auto packet=second.drain();
    check(packet[0]!=0,"Need a distinguishable prior segment");
    packet[0]=0;
    packet[27]^=0x80;
    first.deliver(packet);
    const Byte previous=first.ram[0x1bb1d];
    first.ram[0x1bb76]=2;
    first.runTo(0x57738);
    check(previous&&first.ram[0x1bb1d]==previous&&first.ram[0x57c3a]==0x80&&
          first.ram[0x1bb76]==1,"Bad frame should restore previous progress");
}
void countdown() {
    // Only the follower adopts the peer's late initial timer. During a
    // restart the countdown belongs to the recovering driver.
    for(bool recovering:{false,true}) {
        pairUp(0);
        for(auto* p:{&first,&second}) {
            p->runTo(0x571ce);
            p->ram[0x1bbdf]=p==&first?0xa3:0xaf;
            p->ram[0x1bbc4]=recovering?0x80:0;
        }
        const auto a=scr::state::link::requests(first.ram),b=scr::state::link::requests(second.ram);
        exchange();
        check(scr::mergeLinkedRequests(a,b,0x80,recovering).startTimer==first.ram[0x1bbdf]&&
              scr::mergeLinkedRequests(b,a,0x40,recovering).startTimer==second.ram[0x1bbdf],"Native countdown");
        check(first.ram[0x1bbdf]==0xa3&&second.ram[0x1bbdf]==(recovering?0xaf:0xa3),
              "Start countdown ownership");
    }
}
} // namespace

extern "C" {
unsigned m68k_read_memory_8(unsigned a){return read(a);}
unsigned m68k_read_memory_16(unsigned a){return read(a)<<8|read(a+1);}
unsigned m68k_read_memory_32(unsigned a){return m68k_read_memory_16(a)<<16|m68k_read_memory_16(a+2);}
void m68k_write_memory_8(unsigned a,unsigned v){write(a,v);}
void m68k_write_memory_16(unsigned a,unsigned v){write(a,v>>8);write(a+1,v);}
void m68k_write_memory_32(unsigned a,unsigned v){m68k_write_memory_16(a,v>>16);m68k_write_memory_16(a+2,v);}
}
int main(int argc,char** argv) try {
    check(argc==4,"Usage: computer_link_oracle payload.bin little-ramp.csv wreck.csv");
    std::ifstream file(argv[1],std::ios::binary);
    const std::vector<Byte> payload{std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
    check(payload.size()==408540,"Expected the Quartex payload");
    std::copy(payload.begin(),payload.end(),initial.begin()+0xe700);
    scr::runtime::initializeNativeAssets(initial);
    scr::runtime::initializeNativeLoadState(initial);
    scr::runtime::initializeNativeGameData(initial);
    m68k_init();
    m68k_set_cpu_type(M68K_CPU_TYPE_68000);
    m68k_set_instr_hook_callback(hook);
    missingGrid();
    bridge();
    wreck(argv[3]);
    schedule();
    connect();
    roster();
    countdown();
    results();
    finish();
    remoteClock();
    damagedPacket();
    frameSkew();
    pauseRace();
    contact();
    drive();
    reversedDrive();
    grid();
    threeLaps(argv[2]);
    std::cout<<"7 roster sizes, staggered pairing, menu input, roster transfer, F1, countdown, "
             <<"4 result transfers and scoring, "
             <<"tie, damaged packet, frame skew, pause, impact, bridge, recovery, quit, 16 grids\n"
             <<"validated paired exchanges="<<exchanges<<" native comparisons="<<nativeExchanges
             <<" off-grid calls="<<offGrid<<" instructions="<<instructions<<'\n';
    return 0;
} catch(const std::exception& e) {
    std::cerr<<e.what()<<'\n';return 1;
}
