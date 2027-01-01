#pragma once
#include "race/linked_exchange.h"
#include "state/native_race.h"

namespace scr::state::link {
using memory::readWord;
using memory::writeWord;
using memory::readLong;
using Ram=memory::ChipRam;
inline LinkedRequests requests(const Ram& r) {
    return {r[0x1bba5],r[0x1bb64],r[0x1bb6c],r[0x1bbe2],r[0x1bbdf]};
}
inline LinkedCar capture(Ram& r,bool pause,bool quit) {
    if(pause&&!r[0x1bba5])r[0x1bba5]=r[0x57c3c];
    if(quit&&!r[0x1bb64])r[0x1bb64]=r[0x57c3c];
    const LinkedSurface surface{{readLong(r,0x1bc94),readLong(r,0x1bc98),readLong(r,0x1bc9c)},
                                readWord(r,0x1bcec),readWord(r,0x1bd38)};
    auto road=readWord(r,0x1bc5e);
    if(r[0x1bc32]&0x80)road=std::uint16_t(0x180-road);
    const auto flags=std::uint8_t(r[0x1c9cf]|(r[0x1bbdf]?0x80:0)|((r[0x1bbe1]&0x80)?0x40:0));
    return {r[0x1bb1c],readWord(r,0x1bb0a),linkedWheelPositions(surface),readWord(r,0x1bd30),road,
            requests(r),flags,{r[0x57c6b],r[0x57c6c],r[0x57c6d]},r[0x1bbcc],r[0x1bbc9]};
}
// 0x57404. Preserve this intermediate position for near-road drawing, even
// though final opponent geometry will subsequently reuse the same scratch.
inline void importProgress(replay::NativeReplay& seat,const LinkedCar& car) {
    auto& r=seat.ram;
    r[0x1bb1d]=car.segment;
    writeWord(r,0x1bb0c,car.progress);
    auto opponentState=opponent::readState(r);
    locateLinkedOpponent(seat.opponentData,opponentState);
    opponent::writeState(r,opponentState);
    if(!seat.trackFound) {
        opponent::logic(r,seat.opponentData);
        opponent::geometry(r,seat.opponentData);
        r[0x1bb0e]=r[0x1bb9f];
        writeWord(r,0x1bc26,readWord(r,0x1bc28));
        r[0x1bb58]=r[0x1bb9e];
    }
}
inline void importCar(Ram& r,const LinkedCar& car) {
    const auto merged=mergeLinkedRequests(requests(r),car.requests,r[0x57c3c],(r[0x1bbc4]&0x80)!=0);
    r[0x57c3a]=0;
    writeWord(r,0x63ede,0);
    for(unsigned i=0;i<3;++i)writeWord(r,0x1bd66+2*i,car.wheels[i]);
    writeWord(r,0x1bbee,car.speed);
    writeWord(r,0x1bbec,linkedLateralOffset(car.roadPosition));
    r[0x1bba5]=merged.pause;r[0x1bb64]=merged.quit;r[0x1bbe2]=merged.wreck;
    r[0x1bb6c]=merged.blink;r[0x1bbdf]=merged.startTimer;
    r[0x1bbe0]=car.damageAndSide;r[0x57c61]=car.damageAndSide&15;
    r[0x1c909]=car.time.minutes;r[0x1c921]=car.time.seconds;r[0x1c939]=car.time.subseconds;
    r[0x1bb76]=car.displayDuration;
}
inline void positionOpponent(replay::NativeReplay& seat) {
    auto s=opponent::readState(seat.ram);
    buildOpponentFootprint(s);
    opponent::writeState(seat.ram,s);
    seat.contactStage();
    opponent::geometry(seat.ram,seat.opponentData);
}
// Competitive exit at 0x5d6ac. The peer's last *sent* damage nibble is
// authoritative here, even if it changes locally after that exchange.
inline void saveExit(Ram& r) {
    const auto local=r[0x5eb79],remote=r[0x1ca29];
    r[0x1ca36+local]=r[0x1c9cf];
    r[0x1ca36+remote]=r[0x57c61];
    auto times=timing::readState(r.data());
    if(times.lapCounter[0]!=4)times.times[local+12]={};
    if(times.lapCounter[1]!=4)times.times[remote+12]={};
    timing::writeState(r.data(),times);
    auto s=transitions::readState(r.data());
    finishLocalRaceExit(transitions::readInputs(r.data()),s);
    s.holePosition=r[0x1bbb5];
    transitions::writeState(r.data(),s);
}
} // namespace scr
