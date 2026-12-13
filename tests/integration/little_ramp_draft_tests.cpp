#include "little_ramp_draft.h"
#include "presentation/native_track_preview.h"
#include "race/race_scene.h"
#include "state/replay_io.h"
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>

namespace {
using namespace scr::runtime;
namespace fs=std::filesystem;
using scr::replay::loadLittleRampDraft;
using scr::state::replay::ReplayInput;

void check(bool value,const char* what){if(!value)throw std::runtime_error(what);}
void writeDraft(const fs::path& path,int crest,int landing){
    std::ofstream(path)<<"little-ramp-v1\ncrest-steps "<<crest<<"\nlanding-steps "<<landing<<'\n';
}
void savePreview(const fs::path& path,const NativeTrackPreview& preview){
    std::ofstream out(path,std::ios::binary);out<<"P6\n320 200\n255\n";
    for(auto pixel:preview.pixels())for(unsigned shift:{16u,8u,0u})out.put(char(pixel>>shift));
    check(bool(out),"Could not save track preview");
}
unsigned segment(const RaceFrame& frame){return frame.nearInputs.progress.playerSegment;}
bool onRoad(const RaceFrame& frame){
    return frame.pose.averageWheelVelocity!=0&&!frame.nearInputs.progress.offRoadSide;
}
struct Flight {
    unsigned takeoff{},landing{},landingSegment{};
    std::array<std::uint32_t,3> landingPosition{};
    void observe(const RaceFrame& before,const RaceFrame& after,unsigned tick){
        if(!takeoff&&segment(after)==33&&onRoad(before)&&!onRoad(after))takeoff=tick;
        if(takeoff&&!landing&&onRoad(after)){
            landing=tick;
            landingSegment=segment(after);
            landingPosition=after.pose.worldPosition;
        }
    }
};
void drive(const NativeStartupData& stock,const NativeStartupData& copy,const NativeStartupData& draft,
           const std::vector<ReplayInput>& inputs,const fs::path& out){
    RaceScene original,unchanged,edited;
    original.loadNativeState(*stock.memory,stock.payload,{});
    unchanged.loadNativeState(*copy.memory,copy.payload,{});
    edited.loadNativeState(*draft.memory,draft.payload,{});
    Flight stockFlight,draftFlight;
    std::optional<LapTimingCompletion> lap;
    bool approached=false;
    std::ofstream telemetry(out/"jump.csv");
    telemetry<<"tick,variant,segment,speed,x,y,z,grounded,restarts\n";
    for(const auto& input:inputs){
        for(auto* scene:{&original,&unchanged,&edited})
            check(scene->stepLive(input.controls),"Drive ended before the authored input");
        const auto& stockFrame=original.frames().back();
        const auto& copyFrame=unchanged.frames().back();
        const auto& draftFrame=edited.frames().back();
        check(stockFrame.pose.worldPosition==copyFrame.pose.worldPosition&&stockFrame.pose.pitch==copyFrame.pose.pitch&&
              stockFrame.pose.yaw==copyFrame.pose.yaw&&stockFrame.pose.roll==copyFrame.pose.roll&&
              stockFrame.forwardSpeed==copyFrame.forwardSpeed&&stockFrame.restarts==copyFrame.restarts,"Zero-edit drive diverged");
        if(!approached){
            check(stockFrame.pose.worldPosition==draftFrame.pose.worldPosition&&stockFrame.forwardSpeed==draftFrame.forwardSpeed,
                  "Edited approach diverged before the ramp");
            approached=segment(draftFrame)==32;
        }
        const unsigned tick=edited.liveTicks();
        stockFlight.observe(original.frames().front(),stockFrame,tick);
        draftFlight.observe(edited.frames().front(),draftFrame,tick);
        if(stockFlight.landing==tick){
            original.renderLive(1,false,false);
            original.saveBitmap(out/"stock-landing.bmp");
            edited.renderLive(1,false,false);
            edited.saveBitmap(out/"draft-same-tick.bmp");
        }
        if(segment(draftFrame)>=32&&segment(draftFrame)<=36){
            for(const auto* frame:{&stockFrame,&draftFrame})
                telemetry<<tick<<','<<(frame==&stockFrame?"stock":"draft")<<','<<segment(*frame)<<','<<frame->forwardSpeed
                         <<','<<frame->pose.worldPosition[0]<<','<<frame->pose.worldPosition[1]<<','<<frame->pose.worldPosition[2]
                         <<','<<onRoad(*frame)<<','<<frame->restarts<<'\n';
        }
        for(const auto& completion:edited.takeTimingCompletions()){
            check(!lap.has_value(),"Unexpected duplicate lap");
            lap=completion;
        }
    }
    check(approached&&stockFlight.landing>stockFlight.takeoff&&draftFlight.landing>draftFlight.takeoff,"Missing takeoff or landing");
    check(stockFlight.takeoff==draftFlight.takeoff&&draftFlight.landing>stockFlight.landing&&
          stockFlight.landingSegment==35&&draftFlight.landingSegment==35,"Expected a longer jump onto the landing ramp");
    check(stockFlight.landingPosition!=draftFlight.landingPosition,"Raised crest produced the stock landing");
    const auto* timing=edited.timingStatistics();
    check(timing&&timing->crossings==2&&timing->completions==1&&timing->recoveries==0,"Expected two crossings and one clean lap");
    check(lap&&lap->counter==2&&lap->enhanced.lap.rankable()&&lap->enhanced.lap.recoveries==0&&
          lap->enhanced.lap.elapsedMicroseconds==lap->enhanced.finish.crossingMicroseconds-lap->enhanced.start.crossingMicroseconds&&
          lap->enhanced.lap.milliseconds()>0,"Enhanced lap timing did not follow the two crossings");
    check(lap->original.minutes==0x01&&lap->original.seconds==0x02&&lap->original.subseconds==0x99&&
          lap->enhanced.lap.milliseconds()==58021,"Recorded lap clocks changed for the raised-crest fixture");
    std::cout<<"Jump (120 ms updates, takeoff to landing): stock "<<stockFlight.takeoff<<".."<<stockFlight.landing
             <<", draft "<<draftFlight.takeoff<<".."<<draftFlight.landing<<"; Enhanced lap "<<lap->enhanced.lap.milliseconds()
             <<" ms, Original lap "<<std::hex<<unsigned(lap->original.minutes)<<':'<<std::setfill('0')<<std::setw(2)
             <<unsigned(lap->original.seconds)<<'.'<<std::setw(2)<<unsigned(lap->original.subseconds)<<std::dec<<'\n';
}
void recovery(const NativeStartupData& draft,const std::vector<ReplayInput>& inputs,const fs::path& out){
    RaceScene scene;scene.loadNativeState(*draft.memory,draft.payload,{});
    for(const auto& input:inputs){
        scene.stepLive(input.controls);
        if(segment(scene.frames().back())==32)break;
    }
    check(segment(scene.frames().back())==32,"Recovery fixture missed the ramp approach");
    unsigned fallTick=0,liftTick=0,releaseTick=0;
    std::ofstream trace(out/"recovery.csv");
    trace<<"tick,segment,speed,contact,side,flags,restarts,timer,recoveries\n";
    for(unsigned n=0;n<600;++n){
        const auto& message=scene.frames().back().message;
        const bool pressFire=liftTick&&message.index==0x3c&&message.visible();
        // Accelerate, steer left and boost off the approach. Straighten at pickup
        // and press Fire when prompted, as in the interactive Practice runner.
        const unsigned controls=liftTick?(pressFire?17u:1u):21u;
        check(scene.stepLive(controls),"Recovery drive ended early");
        const auto& frame=scene.frames().back();
        trace<<scene.liveTicks()<<','<<segment(frame)<<','<<frame.forwardSpeed<<','<<frame.pose.averageWheelVelocity<<','
             <<unsigned(frame.nearInputs.progress.offRoadSide)<<','<<unsigned(frame.nearInputs.progress.offTrackFlags)<<','
             <<frame.restarts<<','<<unsigned(frame.nearInputs.drawing.raceStartTimer)<<','<<scene.timingStatistics()->recoveries<<'\n';
        const bool offTrack=(frame.nearInputs.progress.offTrackFlags&0x80)!=0;
        const bool craneActive=frame.nearInputs.drawing.raceStartTimer!=0;
        if(!fallTick&&offTrack&&!frame.restarts)fallTick=scene.liveTicks();
        if(!liftTick&&frame.restarts==1&&craneActive)liftTick=scene.liveTicks();
        if(pressFire&&!craneActive&&!releaseTick)releaseTick=scene.liveTicks();
        if(releaseTick&&onRoad(frame)&&!offTrack&&frame.forwardSpeed>1024&&frame.forwardSpeed<0x8000){
            check(fallTick&&fallTick<liftTick&&liftTick<releaseTick&&frame.restarts==1&&
                  scene.timingStatistics()->recoveries==1,"Crane did not recover a genuine fall");
            check(scene.timingStatistics()->completions==0,"Crane manufactured a completed lap");
            std::cout<<"Fall at "<<fallTick<<", crane pickup at "<<liftTick<<", Fire release at "<<releaseTick
                     <<", driving again on segment "<<segment(frame)<<" at update "<<scene.liveTicks()<<'\n';
            return;
        }
    }
    throw std::runtime_error("No return to driving after the fall");
}
}
int main(int argc,char** argv)try{
    check(argc==5,"Expected pack, draft, controls and output directory");
    const fs::path out=argv[4];fs::create_directories(out);
    const auto local=out/"editable-copy.txt";
    writeDraft(local,0,0);
    const auto stock=startNativeRace(argv[1],0),copy=loadLittleRampDraft(argv[1],local),draft=loadLittleRampDraft(argv[1],argv[2]);
    std::ofstream(out/"draft-entry.bin",std::ios::binary).write(reinterpret_cast<const char*>(draft.memory->data()),draft.memory->size());
    check(*stock.memory==*copy.memory&&stock.payload==copy.payload&&stock.payload==draft.payload,
          "Draft changed stock startup or source assets");
    const auto inputs=scr::state::replay::loadInputs(argv[3]);
    NativeTrackPreview baseline,raised;
    baseline.load(*stock.memory);raised.load(*draft.memory);
    check(baseline.pixels()!=raised.pixels(),"Raised crest was absent from the track preview");
    savePreview(out/"stock.ppm",baseline);savePreview(out/"raised.ppm",raised);
    drive(stock,copy,draft,inputs,out);
    recovery(draft,inputs,out);
    writeDraft(local,2,1);
    const auto revised=loadLittleRampDraft(argv[1],local);
    using scr::replay::LittleRampMap;
    const LittleRampMap map(*draft.memory),changed(*revised.memory);
    check(map.pieces.size()==44&&map.startLine==16,"Map did not cover the Little Ramp course");
    for(unsigned i=0;i<map.pieces.size();++i){
        const auto& piece=map.pieces[i];
        check(map.at(piece.column,piece.row)==i,"Piece lookup did not round-trip through its grid cell");
        check(piece.profile.empty()==(i==34),"Missing elevation or a solid road across the jump gap");
        const auto& middle=piece.samples[piece.samples.size()/2];
        check(int(middle.x)==piece.column&&int(middle.y)==piece.row,"Road drawn outside its selectable cell");
        const auto& end=piece.samples.back();
        const auto& next=map.pieces[(i+1)%map.pieces.size()].samples.front();
        check(std::abs(end.x-next.x)<0.01&&std::abs(end.y-next.y)<0.01,"Map has a disconnected seam");
    }
    check(map.at(6,7)==33&&map.at(8,5)==35&&!map.at(0,0)&&!map.at(16,0),"Incorrect map coordinates");
    check(changed.pieces[33].profile==map.pieces[33].profile,
          "Editing the landing changed the displayed takeoff profile");
    const auto& before=map.pieces[35].profile;
    const auto& after=changed.pieces[35].profile;
    check(after.front()==before.front()+10&&after.back()==before.back(),"Landing profile missed the raised lip or moved its seam");
    bool stale=false;
    scr::replay::saveLittleRampDraft(local,{2,1},{3,1});
    try{scr::replay::saveLittleRampDraft(local,{2,0},{3,0});}catch(const std::runtime_error&){stale=true;}
    check(stale&&scr::replay::readLittleRampDraft(local)==scr::replay::LittleRampDraft{3,1},"Stale editor overwrote a newer draft");
    NativeTrackPreview landing;landing.load(*revised.memory);
    check(landing.pixels()!=raised.pixels(),"Reopened landing edit did not reach the preview");
    writeDraft(local,5,0);
    bool rejected=false;try{(void)loadLittleRampDraft(argv[1],local);}catch(const std::runtime_error&){rejected=true;}
    check(rejected,"Out-of-range draft was accepted");
    return 0;
}catch(const std::exception& failure){std::cerr<<failure.what()<<'\n';return 1;}
