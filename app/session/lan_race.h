#pragma once
#include "assets/native_startup.h"
#include "race/presented_linked_race.h"
#include "session/lan_session.h"
#include <chrono>
#include <mutex>

namespace scr::runtime {
// Local wall time is never put into a simulation checkpoint.
struct LanPacing {
    using Clock=std::chrono::steady_clock;
    using Time=Clock::time_point;
    static constexpr std::chrono::milliseconds tick{120},stall{240};
    Time due;
    unsigned missed{};
    bool pending{};
    bool requestPause(Time now)const{return pending||now>=due+stall;}
    void complete(Time now){
        pending=now>=due+stall;
        if(now>=due+tick){
            missed+=unsigned((now-due)/tick);
            due=now+tick;
        }else due+=tick;
    }
};
struct LanFrameTimes {
    LanPacing::Time sampled{},changed{};
};
// The session worker advances one confirmed fixture. The window can keep
// painting the last frame while the peer is late. No socket work under lock.
class LanRace {
public:
    LanRace(const NativeStartupData&,const LanSession&);
    bool advance(LanSession&,LanDrive,LanFrameTimes times={});
    bool linkPause()const noexcept{return linkPause_;}
    // Worker-side observations, valid until the next advance.
    const LinkedRace& race()const noexcept{return pair_.race();}
    GameAudioSeed audioSeed()const;
    GameAudioFrame audioFrame()const;
    // Render on the window thread. A negative fraction uses the local clock.
    bool draw(std::vector<std::uint32_t>& pixels,bool smooth,NativeView view=NativeView::Original,
              double fraction=-1,LanFrameTimes* times=nullptr,bool translucent=true);
private:
    const NativeMemory& fresh_;
    const std::uint64_t session_;
    const unsigned revision_,local_;
    PresentedLinkedRace pair_;
    mutable std::mutex mutex_;
    std::chrono::steady_clock::time_point committed_{};
    LanFrameTimes frameTimes_;
    bool drawable_{},linkPause_{};
};
} // namespace scr::runtime
