#pragma once
#include "presentation/presentation_interpolation.h"
#include <chrono>
#include <cstdint>
#include <optional>

namespace scr::replay {

// Time between completed timer-driven presentations. A gap of 1.5 target
// periods is closer to two refreshes than one, allowing normal timer jitter.
struct FrameIntervals {
    static constexpr double slowMs=1500.0/runtime::presentationHz;
    std::uint64_t count{},slow{};
    double elapsedMs{},longestMs{};
    unsigned longestTick{};

    void add(double ms,unsigned tick){
        ++count;
        elapsedMs+=ms;
        if(ms>=slowMs)++slow;
        if(ms>longestMs){longestMs=ms;longestTick=tick;}
    }
    double averageMs()const{return count?elapsedMs/count:0;}
    double fps()const{return elapsedMs>0?1000.0*count/elapsedMs:0;}
};

class FrameTiming {
public:
    using Clock=std::chrono::steady_clock;
    void presented(Clock::time_point now,unsigned tick){
        ++frames_;
        if(previous_){
            const auto gap=now-*previous_;
            const double ms=std::chrono::duration<double,std::milli>(gap).count();
            total_.add(ms,tick);
            pending_.add(ms,tick);
        }
        previous_=now;
        if(!start_)start_=now;
        if(now-*start_>=std::chrono::seconds(1)){
            recent_=pending_;
            pending_={};
            start_=now;
        }
    }
    // Keep the drive totals but never time across a pause, edit or seek.
    void interrupt(){
        start_.reset();
        previous_.reset();
        pending_={};
        recent_={};
    }
    unsigned frames()const{return frames_;}
    const FrameIntervals& recent()const{return recent_;}
    const FrameIntervals& total()const{return total_;}
private:
    unsigned frames_{};
    std::optional<Clock::time_point> start_,previous_;
    FrameIntervals pending_,recent_,total_;
};

} // namespace scr::replay
