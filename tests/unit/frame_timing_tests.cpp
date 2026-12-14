#include "frame_timing.h"
#include <cmath>
#include <iostream>
#include <stdexcept>

int main()try{
    using scr::replay::FrameTiming;
    using namespace std::chrono;
    const auto check=[](bool ok,const char* message){if(!ok)throw std::runtime_error(message);};
    const auto close=[](double a,double b){return std::abs(a-b)<0.0001;};
    FrameTiming timer;
    FrameTiming::Clock::time_point start{};
    timer.presented(start,0);
    check(timer.frames()==1&&!timer.total().count&&!timer.total().fps(),"First paint fabricated an interval");
    for(unsigned i=1;i<=60;++i)timer.presented(start+microseconds(i*1000000/60),i/7);
    check(timer.frames()==61&&timer.recent().count==60&&close(timer.recent().fps(),60)&&
          close(timer.recent().averageMs(),1000./60)&&!timer.recent().slow,"Steady driving rate incorrect");

    // Sixty frames can still contain a hitch. Keep that gap visible even
    // when the other intervals bring the average back to exactly 60 FPS.
    start+=seconds(1);
    timer.presented(start+milliseconds(40),9);
    for(unsigned i=1;i<=59;++i)timer.presented(start+microseconds(40000+i*960000/59),9+i/7);
    check(close(timer.recent().fps(),60)&&timer.recent().slow==1&&close(timer.recent().longestMs,40)&&
          timer.recent().longestTick==9,"Long gap hidden by average FPS");

    timer.interrupt();
    start+=seconds(30);
    timer.presented(start,18);
    check(!timer.recent().count&&timer.total().count==120,"Pause counted as a frame or lost drive history");
    for(unsigned i=1;i<=50;++i)timer.presented(start+milliseconds(i*20),18+i/7);
    check(close(timer.recent().fps(),50)&&!timer.recent().slow&&close(timer.recent().longestMs,20),
          "Missed frames were counted or previous peak leaked into the next second");
    check(timer.total().count==170&&close(timer.total().fps(),170./3)&&timer.total().slow==1&&
          timer.total().longestTick==9,"Run statistics include paused time");
    timer.presented(start+milliseconds(1025),26);
    check(timer.total().slow==2,"A 25 ms gap should be flagged");
    timer={};
    check(!timer.frames()&&!timer.total().count&&!timer.recent().count,"Restart carried over old timings");
    return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
