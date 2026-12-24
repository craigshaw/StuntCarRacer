#include "little_ramp_draft.h"
#include "little_ramp_road.h"
#include "presentation/native_track_preview.h"
#include "race/native_race_initialization.h"
#include "race/race_scene.h"
#include "state/replay_io.h"
#include "state/track_mesh_adapter.h"
#include "state/track_progress_adapter.h"
#include "render/near_track_geometry.h"
#include "track/track_sampling.h"
#include "track/track_initialization.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>

namespace {
using namespace scr::runtime;
namespace fs=std::filesystem;
using scr::replay::loadLittleRampDraft;
using scr::replay::buildLittleRampDraft;
using scr::replay::readLittleRampDraft;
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
// The original fifteen pieces supported by v2 straight edits.
bool flatStraightSegment(unsigned s){
    return (s>=6&&s<=7)||(s>=16&&s<=23)||(s>=29&&s<=31)||(s>=37&&s<=38);
}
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
void recovery(const NativeStartupData& draft,const std::vector<ReplayInput>& inputs,const fs::path& tracePath,
              unsigned driveOffAt=32,scr::TrackProfileMode mode=scr::TrackProfileMode::Original){
    RaceScene scene;scene.loadNativeState(*draft.memory,draft.payload,{},mode);
    for(const auto& input:inputs){
        scene.stepLive(input.controls);
        if(segment(scene.frames().back())==driveOffAt)break;
    }
    check(segment(scene.frames().back())==driveOffAt,"Recovery fixture missed the selected piece");
    unsigned fallTick=0,liftTick=0,releaseTick=0;
    std::ofstream trace(tracePath);
    trace<<"tick,segment,speed,contact,side,flags,restarts,timer,recoveries\n";
    for(unsigned n=0;n<600;++n){
        const auto& message=scene.frames().back().message;
        const bool pressFire=liftTick&&message.index==0x3c&&message.visible();
        // Accelerate, steer left and boost off the road. Straighten at pickup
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
void graphOrientation(const fs::path& pack){
    using namespace scr::replay;
    LittleRampDraft draft{2,1};
    // Pieces 18 and 19 run right to left across the bottom of the map.
    draft.setHeight(17,0,-11);
    draft.setHeight(18,8,-3);
    const LittleRampMap map(*buildLittleRampDraft(pack,draft).memory);
    const auto [jLeft,jRight]=map.profileEnds(17);
    const auto [iLeft,iRight]=map.profileEnds(18);
    check(jLeft.neighbour==18&&jLeft.height==40&&jRight.neighbour==16&&jRight.height==29,
          "J16 should show piece 19 on the left and piece 17 on the right");
    check(iLeft.neighbour==19&&iLeft.height==37&&iRight.neighbour==17&&iRight.height==jLeft.height,
          "I16 should share its right end with J16's left end");
    draft.setHeight(17,map.pieces[17].graphIndex(0),-11);
    const LittleRampMap changed(*buildLittleRampDraft(pack,draft).memory);
    check(changed.profileEnds(17)[0].height==29&&changed.profileEnds(18)[1].height==29&&
          changed.profileEnds(18)[0].height==37,"Height edit moved the wrong end of I16");

    check(map.pieces[6].vertical()&&!map.pieces[6].profileReversed(),"Vertical straight should read top to bottom");
    check(!map.pieces[37].profileReversed()&&map.pieces[37].graphIndex(9)==9,"Diagonal should read left to right");
    const auto gap=map.profileEnds(gapSegment);
    check(gap[0].height==map.pieces[takeoffSegment].profile.back()&&gap[1].height==map.pieces[landingSegment].profile.front(),
          "Gap labels should use the two lip heights");
    const auto count=unsigned(map.pieces.size());
    for(unsigned i=0;i<count;++i){
        const auto& piece=map.pieces[i];
        if(piece.profile.empty())continue;
        const auto ends=map.profileEnds(i);
        for(unsigned side=0;side<2;++side){
            const auto sample=piece.graphIndex(side?unsigned(piece.profile.size()-1):0);
            check(ends[side].height==piece.profile[sample]&&ends[side].neighbour==(sample?i+1:i+count-1)%count,
                  "Graph label disagrees with the displayed endpoint");
        }
        for(unsigned k=0;k<piece.profile.size();++k)
            check(piece.graphIndex(piece.graphIndex(k))==k,"Graph selection did not round trip");
    }
}
void stretchSelection(const scr::replay::LittleRampMap& map){
    using namespace scr::replay;
    for(const auto [first,last]:{LittleRampDraft::Point{6,31},{37,38},{43,0},{36,32}}){
        ElevationStretch forward(first),backward(last);
        check(forward.extend(last)&&backward.extend(first),"Cannot select full run of road");
        check(!forward.extend(takeoffSegment)&&!backward.extend(landingSegment),"Selection crossed a ramp lip");
        check(forward.first()==first&&forward.last()==last&&backward.tip()==first,"Invalid extension lost range");
        unsigned length=0;
        for(unsigned s=first;s!=nextPiece(last);s=nextPiece(s))length+=unsigned(map.pieces[s].profile.size()-1);
        check(forward.lastIndex()==length,"Incorrect stretch length");
        const bool mirror=map.pieces[first].profileReversed()!=map.pieces[last].profileReversed();
        for(unsigned i=0;i<=forward.lastIndex();++i){
            const auto [segment,sample]=forward.pointAt(map,i);
            check(forward.contains(segment)&&sample<=lastPoint(segment)&&forward.indexOf(map,segment,sample)==i,
                  "Stretch handle did not round trip");
            check(forward.pointAt(map,i)==backward.pointAt(map,mirror?length-i:i),"Graph ignored the first piece");
        }
        for(unsigned i=first;i!=last;i=nextPiece(i))
            check(forward.indexOf(map,i,lastPoint(i))==forward.indexOf(map,nextPiece(i),0),"Duplicated join on stretch");
        check(forward.extend(first)&&forward.size()==1,"Cannot shrink to the anchor");
    }
    ElevationStretch range(17);
    check(!range.extend(takeoffSegment)&&!range.extend(landingSegment)&&!range.extend(gapSegment),"Selection crossed the jump");
    check(range.extend(21)&&range.segmentAt(map,0)==21&&range.segmentAt(map,4)==17,"Wrong bottom-row order");
    LittleRampDraft changes;
    changes.setHeight(16,2,-7);
    changes.setHeight(22,4,9);
    const auto outside=changes;
    check(!range.modified(changes),"Unrelated edit marked the stretch as modified");
    changes.setHeight(17,0,5);
    changes.setHeight(19,2,-10);
    changes.setHeight(21,8,15);
    check(range.modified(changes),"Did not detect modified stretch");
    range.reset(changes);
    check(changes==outside,"Reset left a join or erased an adjacent interior point");
    range.shape(changes,19,4,15);
    check(changes.height(17,0)==0&&changes.height(18,0)==6&&changes.height(19,0)==12&&
          changes.height(19,4)==15&&changes.height(20,0)==12&&changes.height(21,0)==6&&changes.height(21,8)==0,
          "Stretch drag should form a single hill between the outer edges");
    check(changes.points.size()==outside.points.size()+5,"Stretch drag pinned automatic samples");
    range.reset(changes);
    changes.setHeight(17,4,5);
    changes.setHeight(21,3,-23);
    range.shape(changes,17,8,-10);
    check(changes.pinned(17,4)&&changes.height(17,4)==0&&changes.height(21,3)==groundHeight-stockHeight(21,3),
          "Lost a pin or exceeded height limits");
    range.reset(changes);
    range.shape(changes,21,8,-15);
    check(changes.height(17,0)==0&&changes.height(18,0)==-3&&changes.height(21,8)==-15,
          "Dragging the outer end did not give a continuous grade");
    range.reset(changes);
    check(changes==outside,"Stretch shaping moved an outside point");
    changes.setHeight(17,0,25);
    changes.setHeight(19,0,160);
    changes.setHeight(19,8,80);
    changes.setHeight(21,8,30);
    const auto joins=changes;
    check(!range.hasPins(changes),"Shared joins counted as interior pins");
    changes.setHeight(17,4,10);
    changes.setHeight(19,4,250);
    changes.setHeight(21,7,0);
    check(range.hasPins(changes),"Missed interior pins");
    range.unpinAll(changes);
    check(!range.hasPins(changes)&&changes==joins&&changes.height(19,4)==120,
          "Unpin all must release only interior points and restore interpolation");
    range.shape(changes,19,0,240);
    check(!range.hasPins(changes)&&changes.height(19,4)==186.6875,"Released points did not follow a stretch edit");
}
void bottomLeftBend(const fs::path& pack,const NativeStartupData& stock,
                    const std::vector<ReplayInput>& inputs,const fs::path& out){
    using namespace scr::replay;
    const LittleRampMap original(*stock.memory);
    ElevationStretch fromJ(17),fromB(28); // J16 to D16, then extend round the bend to B13
    check(original.at(9,15)==17&&original.at(1,12)==28&&fromJ.extend(23)&&fromJ.reversed(original),
          "J16 to D16 should face left");
    const auto handle=fromJ.indexOf(original,18,3);
    check(fromJ.extend(28)&&fromJ.reversed(original)&&fromJ.lastIndex()==103&&
          fromJ.indexOf(original,18,3)==handle+47&&fromJ.pointAt(original,0)==LittleRampDraft::Point{28,13}&&
          fromJ.pointAt(original,103)==LittleRampDraft::Point{17,0},"Extending to B13 should add road on the left");
    check(fromJ.extend(23)&&fromJ.reversed(original)&&fromJ.indexOf(original,18,3)==handle,
          "Shrinking to D16 moved the original handle");
    check(fromB.extend(17)&&!fromB.reversed(original)&&fromB.pointAt(original,0)==LittleRampDraft::Point{17,0},
          "A new selection from B13 should face right");
    ElevationStretch turn(23),reverse(29); // D16 through A15 to C12
    check(turn.extend(29)&&reverse.extend(23)&&turn.lastIndex()==66&&turn.reversed(original)&&!reverse.reversed(original),
          "Expected 67 handles oriented by the first piece");
    check(original.at(3,15)==23&&original.at(0,14)==26&&original.at(2,11)==29,
          "Turn endpoints or apex moved on the map");
    unsigned offset=0;
    for(unsigned s=23;s<=29;++s){
        check(turn.segmentAt(original,29-s)==s&&reverse.segmentAt(original,s-23)==s,
              "Bend columns did not match the first piece");
        for(unsigned p=0;p<lastPoint(s);++p){
            const LittleRampDraft::Point point{s,p};
            check(turn.pointAt(original,66-offset)==point&&reverse.pointAt(original,offset)==point&&
                  turn.indexOf(original,s,p)==66-offset,"Incorrect sample or duplicated turn join");
            ++offset;
        }
    }
    const auto file=out/"bend.txt";
    std::ofstream(file)<<"little-ramp-v3\ncrest-steps 0\nlanding-steps 0\npoint 24 9 16\npoint 30 1 13\n";
    const auto legacy=readLittleRampDraft(file);
    check(legacy.height(24,0)==16&&legacy.height(24,4)==8&&legacy.height(28,12)==12,
          "Old draft changed at a banked approach");
    check(legacy.centreLimits(24,0)==std::make_pair(16,1000)&&legacy.centreLimits(24,8)==std::make_pair(32,984)&&
          legacy.centreLimits(26,4)==std::make_pair(35,981),"Incorrect centre limits on a banked piece");
    LittleRampDraft hill;
    hill.setHeight(23,0,2);
    hill.setHeight(29,11,4);
    turn.shape(hill,26,4,20);
    check(hill.height(25,9)==17.25&&hill.height(26,0)==17.25&&hill.height(28,13)==5.9375,
          "Shift-drag did not taper by sample distance around the bend");
    turn.smooth(hill);
    check(hill.height(26,4)==20&&hill.pinned(26,4)&&hill.forJumpTest()==LittleRampDraft{},
          "Smooth lost a pin or the jump approach retained a bend edit");
    saveLittleRampDraft(file,legacy,hill);
    check(readLittleRampDraft(file)==hill,"Bend draft did not round-trip");
    NativeTrackPreview preview;
    const auto edited=buildLittleRampDraft(pack,readLittleRampDraft(file),&preview);
    savePreview(out/"bend.ppm",preview);
    const LittleRampMap map(*edited.memory);
    const auto ends=turn.profileEnds(map),other=reverse.profileEnds(map);
    check(ends[0].neighbour==30&&ends[0].height==44&&ends[1].neighbour==22&&ends[1].height==42&&
          other[0].neighbour==22&&other[0].height==42&&other[1].neighbour==30&&other[1].height==44,
          "Mixed-direction graph labels do not match its ends");
    for(unsigned s=23;s<=29;++s){
        const auto& piece=map.pieces[s];
        check(piece.bend==original.pieces[s].bend&&piece.banked==original.pieces[s].banked,"Turn shape changed");
        for(unsigned p=0;p<=lastPoint(s);++p)
            check(piece.profile[p]==40+hill.height(s,p),"Edited centre height differs from rendered bend");
    }
    RaceScene scene,baseline;
    scene.loadNativeState(*edited.memory,edited.payload,{},hill.profileMode());
    baseline.loadNativeState(*stock.memory,stock.payload,{});
    bool climbed=false,exited=false;
    std::ofstream trace(out/"bend.csv");
    trace<<"tick,segment,stock_y,edited_y,grounded,speed,offroad,crossings\n";
    for(const auto& input:inputs){
        check(scene.stepLive(input.controls)&&baseline.stepLive(input.controls),"Bend drive ended early");
        const auto& frame=scene.frames().back();
        const auto& flat=baseline.frames().back();
        check(!frame.restarts,"Edited bend caused a restart");
        if(segment(frame)>=22&&segment(frame)<=31)
            trace<<scene.liveTicks()<<','<<segment(frame)<<','<<flat.pose.worldPosition[1]/65536.0<<','
                 <<frame.pose.worldPosition[1]/65536.0<<','<<onRoad(frame)<<','
                 <<frame.forwardSpeed<<','<<unsigned(frame.nearInputs.progress.offRoadSide)<<','<<scene.timingStatistics()->crossings<<'\n';
        // The recorded line hugs the low edge of the bank, below its centre.
        if(segment(frame)==26&&segment(flat)==26&&onRoad(frame)&&
           frame.pose.worldPosition[1]>flat.pose.worldPosition[1]+15*65536)climbed=true;
        if(segment(frame)==30&&onRoad(frame)){exited=true;break;}
    }
    check(climbed&&exited&&scene.timingStatistics()->crossings==1,"Did not drive over the edited bend onto the diagonal");
    reverse.flatten(hill);
    check(!turn.hasPins(hill),"Flatten left a bend pin");
    for(unsigned i=0;i<=66;++i){
        const auto [s,p]=reverse.pointAt(original,i);
        check(hill.height(s,p)==std::round((2+2.0*i/66)*32)/32,"Grade broke at a change in piece length");
    }
    turn.reset(hill);
    check(hill==LittleRampDraft{},"Bend reset left a join or automatic point");

    // Exercise all private profiles together, including both edges of the
    // banked sections and the reversed geometry in A15.
    LittleRampDraft extremes;
    for(unsigned s=0;s<44;++s)if(elevationSegment(s)){
        for(unsigned p=0;p<=lastPoint(s);++p)
            extremes.setHeight(s,p,extremes.clampOffset(s,p,p%2?1000:-1000));
    }
    const auto seed=buildLittleRampDraft(pack,extremes);
    const auto before=scr::state::trackProgress::readData(*stock.memory);
    const auto after=scr::state::trackProgress::readData(*seed.memory);
    scr::TrackProgressState camera{};camera.viewX=8;camera.viewZ=8;
    for(unsigned s=0;s<pieceCount;++s)if(elevationSegment(s)){
        const auto a=scr::buildDetailedTrackDepth(before,camera,std::uint8_t(s));
        const auto b=scr::buildDetailedTrackDepth(after,camera,std::uint8_t(s));
        const auto next=scr::buildDetailedTrackDepth(after,camera,std::uint8_t(nextPiece(s)));
        for(unsigned edge=0;edge<2;++edge){
            for(unsigned p=0;p<b.size();++p){
                check(b[p][edge].down==a[p][edge].down-extremes.height(s,p)/2.0,"Bend edge lost its bank");
                check(b[p][edge].down<=-groundHeight/2.0&&b[p][edge].down>=-maximumHeight/2.0,"Bank outside road limits");
            }
            check(b.back()[3-edge].down==next.front()[edge].down,"Open seam through the bend");
        }
    }
    const auto invalid=out/"invalid-bend.txt";
    for(const char* rows:{"point 27 3 -6","auto 27 3 942","point 26 11 2","point 28 9 1\npoint 29 1 2","point 33 1 4"}){
        std::ofstream(invalid)<<"little-ramp-v5\ncrest-steps 0\nlanding-steps 0\n"<<rows<<'\n';
        bool rejected=false;
        try{(void)readLittleRampDraft(invalid);}catch(const std::exception&){rejected=true;}
        check(rejected,"Accepted an invalid bend sample or duplicated join");
    }
}
void wheelContact(const NativeStartupData& race,const scr::replay::ElevationStretch& stretch,
                  scr::replay::LittleRampLayout layout={}){
    auto data=scr::state::trackProgress::readData(*race.memory);
    data.track.profileMode=scr::TrackProfileMode::Edited;
    scr::TrackProgressState camera{};camera.viewX=8;camera.viewZ=8;
    for(unsigned i=0;i<stretch.size();++i){
        const auto s=layout.nativeIndex(stretch.pieceAt(i));
        const auto strips=scr::buildDetailedTrackDepth(data,camera,std::uint8_t(s));
        // Compare wheel contact halfway along every rendered strip, including
        // the banked, reversed A15. Local axes reverse together on that piece.
        for(unsigned p=0;p<strips.size();++p){
            scr::TrackSamplingInputs input{};
            input.playerSegment=std::uint8_t(s);
            input.forwardOrigin=std::uint16_t(p*256+128);
            input.lateralOrigin=128;
            scr::TrackSamplingState state{};
            for(const auto& wheel:scr::sampleTrackWheelHeights(data.track,input,state)){
                const auto& quad=strips[wheel.reverseDirection?strips.size()-1-p:p];
                const double left=-(quad[0].down+quad[3].down),right=-(quad[1].down+quad[2].down);
                const int weight=wheel.reverseDirection?256-wheel.lateral:wheel.lateral;
                check(wheel.rawHeight==std::uint32_t(std::lround(left*(256-weight)+right*weight)),
                      "Wheel height disagrees with the fractional road surface");
            }
        }
    }
}
void preciseGradients(const fs::path& pack,const fs::path& out){
    using namespace scr::replay;
    const auto path=out/"precision.txt";
    // The old editor recorded only exceptions to its rounded interpolation.
    // Reopening such a hill must not introduce a backwards step at an exception.
    std::ofstream(path)<<"little-ramp-v5\ncrest-steps 0\nlanding-steps 0\n"
                       <<"point 17 1 3\npoint 18 1 5\nauto 17 3 3\nauto 17 7 4\nauto 17 8 4\npoint 32 12 30\n";
    const auto old=readLittleRampDraft(path);
    check(old.profile(16)==std::vector<double>{3,3,3,4,4,4,4,4,5},"Old automatic samples introduced a dip");

    ElevationStretch climb(16);
    check(climb.extend(31)&&climb.lastIndex()==144,"Expected 144 intervals from K16 to E10");
    auto grade=old;
    climb.flatten(grade);
    check(grade.samples.empty()&&!climb.hasPins(grade),"A constant slope needs only its joins");
    LittleRampDraft applied;
    applied.setHeight(23,4,100);
    applied.setHeight(27,0,50);
    ElevationStretch reverse(31);
    check(reverse.extend(16)&&!reverse.applyGradient(applied,43,70,Gradient::Constant)&&applied==grade,
          "Apply Gradient depends on selection order, pins or old joins");
    saveLittleRampDraft(path,old,grade);
    check(readLittleRampDraft(path)==grade,"Lost fractional joins on reload");
    const auto race=loadLittleRampDraft(pack,path);
    const LittleRampMap road(*race.memory);
    wheelContact(race,climb);
    unsigned distance=0;
    for(unsigned s=16;s<=31;++s){
        for(unsigned p=0;p<=lastPoint(s);++p){
            const auto rise=3+(distance+p)*6.0/32;
            check(grade.height(s,p)==rise&&road.pieces[s].profile[p]==40+rise,
                  "K16 to E10 lost the constant 6/32 rise");
        }
        distance+=lastPoint(s);
    }
    // A smooth transition fits a single curve through the two ends, even
    // when an earlier edit put a crest or an automatic sample in its way.
    applied.setHeight(25,3,90);
    check(!climb.applyGradient(applied,70,43,Gradient::Smooth)&&!climb.hasPins(applied),
          "A two-end transition retained a pin or hit a bank limit");
    saveLittleRampDraft(path,grade,applied);
    check(readLittleRampDraft(path)==applied,"Smooth transition changed on reload");
    const auto eased=loadLittleRampDraft(pack,path);
    const LittleRampMap downhill(*eased.memory);
    distance=0;
    for(unsigned s=16;s<=31;++s){
        for(unsigned p=0;p<=lastPoint(s);++p){
            const double t=(distance+p)/144.0;
            const double expected=std::round((70-27*t*t*(3-2*t))*32)/32;
            check(downhill.pieces[s].profile[p]==expected,"Smooth transition broke at a join");
        }
        distance+=lastPoint(s);
    }
    climb.applyGradient(applied,70,43,Gradient::Smooth);
    check(applied==readLittleRampDraft(path),"Repeat application changed the slope");
    check(climb.applyGradient(applied,16,16,Gradient::Constant)&&applied.height(26,4)==-5,
          "A low gradient failed to report the bank limit");
    const auto safe=applied;
    bool invalid=false;
    try{ElevationStretch(26).applyGradient(applied,40,982,Gradient::Smooth);}
    catch(const std::invalid_argument&){invalid=true;}
    check(invalid&&applied==safe,"An invalid end changed the road");

    LittleRampDraft adjacent;
    ElevationStretch(6).applyGradient(adjacent,234,235.125,Gradient::Smooth);
    const auto original=adjacent.profile(6);
    ElevationStretch(7).applyGradient(adjacent,235.125,240.5,Gradient::Constant);
    check(adjacent.profile(6)==original&&adjacent.height(7,0)==1.125&&adjacent.height(7,8)==6.5,
          "Editing the high straight moved an unchanged neighbour or used offsets as heights");
    // A constant fractional offset fits in the base of a compact profile.
    LittleRampDraft lowered;
    lowered.setHeight(17,0,-0.03125);
    lowered.setHeight(17,8,-0.03125);
    saveLittleRampDraft(path,readLittleRampDraft(path),lowered);
    check(readLittleRampDraft(path)==lowered,"Lost a negative 1/32 edit");
    const auto dip=loadLittleRampDraft(pack,path);
    auto track=scr::state::trackProgress::readData(*dip.memory).track;
    check(!(track.primaryGeometry[17]&0x80),"Uniform offset wasted a wide profile");
    scr::TrackSamplingState sampling{};
    scr::TrackSamplingInputs input{};
    input.playerSegment=17;
    track.profileMode=lowered.profileMode();
    check(scr::sampleTrackWheelHeights(track,input,sampling)[0].rawHeight==40*256-8,
          "Compact base lost its fractional height");
    for(const char* row:{"point 17 2 0.01","auto 18 3 -0.1","point 27 5 941.03125","point 12 6 1","auto 9 2 1"}){
        std::ofstream(path)<<"little-ramp-v6\ncrest-steps 0\nlanding-steps 0\n"<<row<<'\n';
        bool rejected=false;
        try{(void)readLittleRampDraft(path);}catch(const std::exception&){rejected=true;}
        check(rejected,"Accepted an unrepresentable v6 edit");
    }
}
void bottomRightBend(const fs::path& pack,const NativeStartupData& stock,
                     const std::vector<ReplayInput>& inputs,const fs::path& out){
    using namespace scr::replay;
    const LittleRampMap original(*stock.memory);
    ElevationStretch run(6),back(31);
    check(original.at(15,9)==6&&original.at(4,9)==31&&run.extend(31)&&back.extend(6)&&
          run.size()==26&&run.lastIndex()==226&&!run.reversed(original),"Expected 227 handles from P10 to E10");
    const auto ends=run.profileEnds(original);
    check(ends[0].height==234&&ends[1].height==40&&ends[0].neighbour==5&&ends[1].neighbour==32,
          "Incorrect endpoints across the descent");
    const auto path=out/"descent.txt";
    // Formerly read-only P12 and L16 tapered the neighbouring end edits.
    std::ofstream(path)<<"little-ramp-v6\ncrest-steps 2\nlanding-steps 0\npoint 8 9 -2.5\npoint 17 1 4.25\n";
    const auto old=readLittleRampDraft(path);
    check(old.height(8,0)==-2.5&&old.height(8,4)==-1.25&&old.height(15,4)==2.125&&old.height(15,8)==4.25,
          "The descent changed an old draft's joins");
    auto grade=old;
    for(const auto mode:{Gradient::Constant,Gradient::Smooth}){
        const auto saved=grade;
        check(!back.applyGradient(grade,239.75,70.25,mode),"Unexpected bank limit on the descent");
        saveLittleRampDraft(path,saved,grade);
        check(readLittleRampDraft(path)==grade,"Lost descent samples on reload");
        const auto race=loadLittleRampDraft(pack,path);
        const LittleRampMap map(*race.memory);
        wheelContact(race,run);
        for(unsigned s=run.first();s<=run.last();++s){
            for(unsigned p=0;p<=lastPoint(s);++p){
                const double t=run.indexOf(original,s,p)/226.0;
                const double fraction=mode==Gradient::Constant?t:t*t*(3-2*t);
                const auto expected=std::round((239.75-169.5*fraction)*32)/32;
                check(map.pieces[s].profile[p]==expected&&stockHeight(s,p)==original.pieces[s].profile[p],
                      "Original downhill grade leaked into a full stretch gradient");
            }
        }
        if(mode==Gradient::Constant){
            auto flattened=grade;
            run.flatten(flattened);
            check(flattened==grade,"Flatten changed a constant descent");
        }
        const auto jump=grade.forJumpTest();
        check(!jump.modified(15)&&!jump.modified(16)&&!jump.modified(30)&&jump.height(31,0)==0&&
              jump.height(31,11)==30.25&&jump.profile(11)==grade.profile(11),"Incorrect Test Jump run-up");
    }
    run.reset(grade);
    check(grade==LittleRampDraft{2,0},"Reset left part of the descent behind");
    // Lift the bank by one unit and drive it with the raised-ramp lap inputs.
    ElevationStretch turn(10);
    check(turn.extend(13),"Cannot select the right-hand bank");
    turn.shape(grade,11,5,1);
    const auto edited=buildLittleRampDraft(pack,grade);
    RaceScene scene;
    scene.loadNativeState(*edited.memory,edited.payload,{},grade.profileMode());
    bool crossed=false;
    for(const auto& input:inputs){
        check(scene.stepLive(input.controls),"Descent drive ended early");
        const auto& frame=scene.frames().back();
        if(segment(frame)==12&&onRoad(frame))crossed=true;
    }
    const auto* timing=scene.timingStatistics();
    check(crossed&&timing->crossings==2&&timing->completions==1&&timing->recoveries==0,
          "Did not finish a clean lap through the edited bottom-right bend");
    run.smooth(grade);
    check(grade.height(11,5)==1&&grade.pinned(11,5),"Smooth moved a pin on the descent");
    const auto smoothed=buildLittleRampDraft(pack,grade);
    const LittleRampMap map(*smoothed.memory);
    double previous=234;
    for(unsigned s=6;s<=31;++s)for(double value:map.pieces[s].profile){
        check(value<=previous&&value>=40,"Smooth introduced a rise through the descent");
        previous=value;
    }
}
void fullRoad(const fs::path& pack,const std::vector<ReplayInput>& inputs,const fs::path& out){
    using namespace scr::replay;
    LittleRampDraft draft{2,1};
    const auto raised=buildLittleRampDraft(pack,draft);
    const LittleRampMap original(*raised.memory);
    ElevationStretch road(36),reverse(32);
    check(original.at(9,4)==36&&original.at(5,8)==32&&road.extend(32)&&reverse.extend(36)&&
          road.first()==36&&road.last()==32&&road.size()==41&&road.lastIndex()==365,
          "Expected 366 handles from J5 to F9");
    for(unsigned s=0;s<pieceCount;++s)
        check(road.contains(s)==(s<33||s>35),"Full stretch crossed the jump or missed a road piece");
    const auto path=out/"whole-road.txt";
    writeDraft(path,2,1);
    const auto before=draft;
    check(!reverse.applyGradient(draft,55.25,100.875,Gradient::Constant),"Unexpected bank limit on full grade");
    saveLittleRampDraft(path,before,draft);
    check(readLittleRampDraft(path)==draft,"Wrapped stretch changed on reload");
    const auto race=loadLittleRampDraft(pack,path);
    const LittleRampMap map(*race.memory);
    wheelContact(race,road);
    unsigned distance=0;
    for(unsigned s=36;s!=takeoffSegment;s=nextPiece(s)){
        const auto& piece=map.pieces[s];
        for(unsigned p=0;p<=lastPoint(s);++p){
            check(stockHeight(s,p)==original.pieces[s].profile[p],"Unexpected stock centre height");
            check(piece.profile[p]==55.25+(distance+p)/8.0,"Grade broke across a numbered join");
        }
        distance+=lastPoint(s);
    }
    check(map.pieces[35].profile.back()==55.25&&map.pieces[33].profile.front()==100.875,
          "Open join between the road and the ramps");
    for(unsigned s:{takeoffSegment,gapSegment,landingSegment}){
        const auto& piece=map.pieces[s];
        for(unsigned p=0;p<piece.samples.size();++p){
            if((s==takeoffSegment&&p<7)||(s==landingSegment&&p>1))continue;
            check(piece.samples[p].elevation==original.pieces[s].samples[p].elevation,
                  "A graded ramp approach moved the lip or filled in the gap");
        }
    }
    const auto grade=draft;
    road.shape(draft,0,0,40);
    check(draft.height(43,8)==40&&draft.height(0,0)==40,"Wrapped shift-drag split the 44 / 1 join");
    road.smooth(draft);
    check(draft.height(43,8)==40,"Smooth lost a shared crest at the numbering boundary");
    road.flatten(draft);
    check(draft==grade,"Flatten left a kink across the top bend");
    road.reset(draft);
    check(draft==before&&*buildLittleRampDraft(pack,draft).memory==*raised.memory,
          "Whole-road reset changed the ramps or kept a private profile");
    LittleRampDraft dip{2,0};
    dip.setHeight(43,8,-0.5);
    const auto lowered=buildLittleRampDraft(pack,dip);
    RaceScene scene;
    scene.loadNativeState(*lowered.memory,lowered.payload,{},dip.profileMode());
    bool crossed=false;
    for(const auto& input:inputs){
        check(scene.stepLive(input.controls),"Drive ended before the top bend");
        const auto& frames=scene.frames();
        if(segment(frames.front())==43&&segment(frames.back())==0)crossed=true;
    }
    check(crossed&&scene.timingStatistics()->completions==1&&!scene.timingStatistics()->recoveries,
          "Edited 44 / 1 join interrupted a timed lap");
    for(const char* rows:{"point 44 9 1\npoint 1 1 2","point 41 4 -6","point 35 1 1","auto 40 15 2"}){
        std::ofstream(path)<<"little-ramp-v8\ncrest-steps 0\nlanding-steps 0\n"<<rows<<'\n';
        bool rejected=false;
        try{(void)readLittleRampDraft(path);}catch(const std::exception&){rejected=true;}
        check(rejected,"Accepted an invalid v8 road edit");
    }
}
// Adjust just the recorded controls to drive each shorter circuit. A
// negative cut on the approach holds the throttle for extra updates.
struct CornerDrive {
    scr::replay::LittleRampLayout layout;
    int approach;
    unsigned exit,descent;
};
void movedCorners(const fs::path& pack,const std::vector<ReplayInput>& inputs,const fs::path& out,
                  CornerDrive drive){
    using namespace scr::replay;
    LittleRampDraft draft{2,0};
    const auto original=buildLittleRampDraft(pack,draft);
    const LittleRampMap old(*original.memory);
    const auto layout=drive.layout;
    draft.layout=layout;
    const int up=int(layout.bottomUp),left=int(layout.rightIn);
    const auto name=std::string(1,char('P'-left))+std::to_string(16-up);
    const auto n=layout.shortening();
    NativeTrackPreview preview;
    const auto race=buildLittleRampDraft(pack,draft,&preview);
    savePreview(out/(name+".ppm"),preview);
    const LittleRampMap map(*race.memory);
    const auto data=scr::state::trackProgress::readData(*race.memory);
    check(map.layout==layout&&map.at(10-left,15-up)==map.startLine&&map.at(15-left,14-up)==11&&
          map.at(up,14-up)==26&&map.at(1+up,12-up)==28&&map.at(4,9)==31&&map.at(15-left,1+left)==42,
          "Misplaced corner, jump approach or start line");
    check(data.track.segmentCount==44-3*n&&
          std::count_if(data.grid.begin(),data.grid.end(),[](auto i){return i!=0xff;})==44-3*n,
          "Grid overlaps or stale cells");
    check(scr::state::memory::readWord(*race.memory,0x1ca1e)+27*32*n==
          scr::state::memory::readWord(*original.memory,0x1ca1e),"Lap length still includes removed road");
    for(auto addr:{0x1ca1b,0x1ca1d,0x1c8e9})
        check((*race.memory)[addr]==layout.nativeIndex((*original.memory)[addr]),
              "Grid, finish or recovery still references the old layout");
    for(auto corner:corners){
        const auto cell=layout.handle(corner);
        check(!map.at(cell.column,cell.row)&&layout.destination(corner,cell)==layout,
              "Corner handle overlaps the road or rejects its own cell");
        unsigned targets=0;
        for(int x=0;x<16;++x)for(int y=0;y<16;++y)if(layout.destination(corner,{x,y}))++targets;
        check(targets==(corner==Corner::BottomRight?6:corner==Corner::BottomLeft?3-left:3-up)&&
              layout.canMove(corner)==(targets>1),"Unexpected corner destinations");
    }
    for(unsigned i=0;i<layout.count();++i){
        const auto s=layout.pieceAt(i);
        const auto& piece=map.pieces[s];
        const auto& a=piece.samples.back();
        const auto& b=map.pieces[layout.next(s)].samples.front();
        check(layout.nativeIndex(s)==i&&data.grid[(15-piece.row)*16+piece.column]==i&&
              piece.profile==old.pieces[s].profile,"Track lookup or elevation changed on a retained piece");
        check(std::abs(a.x-b.x)<0.01&&std::abs(a.y-b.y)<0.01&&a.elevation==b.elevation,
              "Disconnected road after moving the straight");
    }
    const auto path=out/(name+".txt");
    writeDraft(path,2,0);
    LittleRampDraft edited{2,0};
    for(unsigned s=0;s<pieceCount;++s)if(!layout.active(s))edited.setHeight(s,4,12.125);
    const auto hills=edited;
    edited.layout=layout;
    ElevationStretch run(36,layout);
    check(run.extend(32)&&run.size()==41-3*n&&run.lastIndex()==365-27*n&&!run.contains(23)&&!run.extend(7),
          "Omitted pieces appeared in the graph");
    check(!run.applyGradient(edited,50,50+run.lastIndex()/8.0,Gradient::Constant),"Unexpected bank limit on moved layout");
    saveLittleRampDraft(path,{2,0},edited);
    check(readLittleRampDraft(path)==edited,"Layout edits did not round-trip");
    const auto graded=loadLittleRampDraft(pack,path);
    const LittleRampMap grade(*graded.memory);
    wheelContact(graded,run,layout);
    for(unsigned d=0;d<=run.lastIndex();++d){
        const auto [s,p]=run.pointAt(grade,d);
        check(run.indexOf(grade,s,p)==d&&grade.pieces[s].profile[p]==50+d/8.0,"Discontinuous moved gradient");
    }
    for(unsigned i=1;i<run.size();++i){
        check(grade.pieces[run.pieceAt(i-1)].profile.back()==grade.pieces[run.pieceAt(i)].profile.front(),
              "New neighbours disagree on the join height");
    }
    run.reset(edited);
    edited.layout={};
    check(edited==hills,"Restoring the straight lost a stored hill");

    RaceScene scene;
    scene.loadNativeState(*race.memory,race.payload,{},draft.profileMode());
    std::array<bool,pieceCount> visited{};
    for(unsigned i=0;i<inputs.size();++i){
        if(i==275)for(int j=drive.approach;j<0;++j)check(scene.stepLive(1),"Approach ended early");
        if((i>=202-8*n&&i<202)||(int(i)>=285-drive.approach&&i<285)||
           (i>=382-drive.exit&&i<382)||(i>=490&&i<490+drive.descent))continue;
        check(scene.stepLive(inputs[i].controls),"Moved drive ended early");
        const auto& frame=scene.frames().back();
        const auto piece=layout.pieceAt(segment(frame));
        if(piece==17&&!visited[piece]){
            scene.renderLive(1,false,false);
            scene.saveBitmap(out/(name+"-drive.bmp"));
        }
        visited[piece]=true;
    }
    for(int i=0;i<40&&!scene.timingStatistics()->completions;++i)check(scene.stepLive(1),"Finish ended early");
    for(unsigned s=0;s<pieceCount;++s)check(visited[s]==layout.active(s),"Moved lap missed a piece");
    const auto* timing=scene.timingStatistics();
    check(timing->crossings==2&&timing->completions==1&&timing->recoveries==0,"Moved lap timing or recovery failed");
    recovery(race,inputs,out/(name+"-recovery.csv"),layout.nativeIndex(17),draft.profileMode());
}
void cornerLayouts(const fs::path& pack,const std::vector<ReplayInput>& inputs,const fs::path& out){
    const CornerDrive drives[]={
        {{1,0},10,0,13},{{2,0},21,2,24},{{0,1},-3,12,13},{{0,2},-2,22,20},{{1,1},8,12,26}
    };
    for(auto drive:drives)movedCorners(pack,inputs,out,drive);
    const auto invalid=out/"invalid-layout.txt";
    constexpr std::pair<int,const char*> badLayouts[]={
        {9,"bottom-row 14"},{9,"bottom-row 15\npoint 23 9 1\npoint 25 1 2"},{9,"point 8 1 2"},
        {10,"bottom-row 14\nright-column O"},{10,"bottom-row 15\nright-column N"},
        {10,"bottom-row 13\nright-column P"},{10,"bottom-row 16\nright-column Q"},
        {10,"bottom-row 15"},{10,"bottom-row 16\nright-column N\npoint 37 12 1\npoint 40 1 2"}
    };
    for(const auto& [version,rows]:badLayouts){
        std::ofstream(invalid)<<"little-ramp-v"<<version<<"\ncrest-steps 0\nlanding-steps 0\n"<<rows<<'\n';
        bool rejected=false;
        try{(void)readLittleRampDraft(invalid);}catch(const std::exception&){rejected=true;}
        check(rejected,"Accepted an invalid layout or a duplicate join");
    }
}
void sectionStarts(const fs::path& pack){
    using namespace scr::replay;
    const auto exercise=[&](const LittleRampDraft& draft,const ElevationStretch& span,unsigned approach,bool reach){
        const auto start=prepareSectionStart(pack,draft,span);
        const auto& layout=draft.layout;
        check(start.mode==draft.profileMode()&&(*start.race.memory)[0x1ca1a]==layout.count(),
              "Section test substituted a different track");
        auto scene=std::make_unique<RaceScene>();
        start.load(*scene,{});
        const auto& frame=scene->frames().back();
        const auto position=frame.pose.worldPosition;
        const auto speed=frame.forwardSpeed;
        check(segment(frame)==layout.nativeIndex(approach)&&!span.contains(approach)&&
              onRoad(frame)&&!frame.nearInputs.drawing.raceStartTimer&&!(frame.nearInputs.progress.offTrackFlags&0x80)&&
              speed>=0x900&&speed<0x8000&&!frame.restarts&&!frame.damage,"Unsafe section start");
        scene->renderLive(0.5,false,true);
        if(reach){
            const auto target=layout.nativeIndex(span.first());
            for(unsigned tick=0;tick<60&&segment(scene->frames().back())!=target;++tick){
                check(scene->stepLive(1)&&!scene->frames().back().restarts,"Section approach failed");
                check(!scene->frames().back().nearInputs.progress.offRoadSide,"Approach left the road");
            }
            check(segment(scene->frames().back())==target,"Missed the start of the selection");
        }
        check(!scene->timingStatistics()->completions,"Section test fabricated a timed lap");
        auto retry=std::make_unique<RaceScene>();
        start.load(*retry,{});
        const auto& again=retry->frames().back();
        check(again.pose.worldPosition==position&&again.forwardSpeed==speed&&retry->liveTicks()==start.ticks,
              "Retry changed the section handoff");
    };
    LittleRampDraft stock;
    for(bool reverse:{false,true}){
        ElevationStretch straight(reverse?21:17);
        straight.extend(reverse?17:21);
        exercise(stock,straight,15,true); // Through the lap gate on the way to J16.
    }
    exercise(stock,ElevationStretch(1),43,true);   // Cross the 44 / 1 seam.
    exercise(stock,ElevationStretch(0),43,true);   // The second preceding piece is a bend.
    exercise(stock,ElevationStretch(27),24,false); // Back up past the entire bank.
    ElevationStretch full(32);full.extend(36);
    exercise(stock,full,35,true);                  // Only the landing is available.
    bool rejected=false;
    try{(void)prepareSectionStart(pack,stock,ElevationStretch(gapSegment));}
    catch(const std::invalid_argument&){rejected=true;}
    check(rejected,"Section test accepted the jump gap");

    auto custom=replaceRoad(stock,RoadRun::ToGrid,"DDrRSrlSSlrSRSS");
    const auto world=buildLittleRampDraft(pack,custom);
    const LittleRampMap map(*world.memory,custom.layout);
    // M7 is part of the turn. M8 is the restartable straight before M9.
    const auto approach=map.at(12,7).value();
    ElevationStretch bend(map.at(15,12).value(),custom.layout);
    bend.extend(map.at(12,8).value());
    exercise(custom,bend,approach,true);
}
void localRoadEdits(const fs::path& pack,const fs::path& out){
    using namespace scr::replay;
    const auto verify=[&](const NativeStartupData& before,const LittleRampMap& map,const ElevationStretch& selection,
                          const LittleRampDraft& result,const ElevationStretch& shown){
        const auto& old=map.layout;
        const auto& layout=result.layout;
        check(layout.bottomUp==old.bottomUp&&layout.rightIn==old.rightIn,"Road edit shifted the start grid");
        const auto file=out/"local-road.txt";
        writeDraft(file,2,0);
        saveLittleRampDraft(file,{2,0},result);
        check(readLittleRampDraft(file)==result,"Lost shape or banking on reload");
        const auto after=loadLittleRampDraft(pack,file);
        LittleRampMap changed(*after.memory,layout);
        const auto original=scr::state::trackProgress::readData(*before.memory);
        const auto edited=scr::state::trackProgress::readData(*after.memory);
        scr::TrackProgressState camera{};camera.viewX=8;camera.viewZ=8;
        for(unsigned i=0;i<old.count();++i){
            const auto s=old.pieceAt(i);
            const auto& piece=map.pieces[s];
            if(selection.contains(s)){
                if(s==selection.first()||s==selection.last())
                    check(changed.at(piece.column,piece.row)==(s==selection.first()?shown.first():shown.last()),
                          "The shape moved an endpoint");
                continue;
            }
            const auto id=changed.at(piece.column,piece.row).value();
            check(!shown.contains(id)&&piece.profile==changed.pieces[id].profile,"Unselected profile changed");
            const auto a=scr::buildDetailedTrackDepth(original,camera,std::uint8_t(i));
            const auto b=scr::buildDetailedTrackDepth(edited,camera,std::uint8_t(layout.nativeIndex(id)));
            check(a.size()==b.size(),"Unselected piece changed length");
            for(unsigned j=0;j<a.size();++j)for(unsigned k=0;k<4;++k)
                check(a[j][k].down==b[j][k].down&&a[j][k].side==b[j][k].side&&a[j][k].forward==b[j][k].forward,
                      "Road edit changed a road edge outside selection");
        }
        for(unsigned i=0;i<layout.count();++i){
            const auto s=layout.pieceAt(i);
            check(!changed.pieces[s].bend||changed.pieces[s].banked,"Drawing or reshaping left a flat bend");
            const auto& a=changed.pieces[s].samples.back();
            const auto& b=changed.pieces[layout.next(s)].samples.front();
            check(std::abs(a.x-b.x)<0.01&&std::abs(a.y-b.y)<0.01&&a.elevation==b.elevation,
                  "Road edit broke the circuit");
        }
        ElevationStretch all(36,layout);all.extend(32);
        wheelContact(after,all,layout);
        return changed;
    };
    const auto pull=[&](const LittleRampDraft& source,GridCell first,GridCell handle,GridCell last,GridCell target){
        const auto before=buildLittleRampDraft(pack,source);
        const LittleRampMap map(*before.memory,source.layout);
        ElevationStretch selection(map.at(first.column,first.row).value(),source.layout);
        check(selection.extend(map.at(last.column,last.row).value()),"Cannot select control point span");
        check(pointMoves(map,selection,selection.first()).empty()&&pointMoves(map,selection,selection.last()).empty(),
              "An end of the selection was draggable");
        const auto grip=map.at(handle.column,handle.row).value();
        const auto moves=pointMoves(map,selection,grip);
        const auto chosen=std::find_if(moves.begin(),moves.end(),[&](const auto& m){
            return m.offset==GridCell{target.column-handle.column,target.row-handle.row};
        });
        check(chosen!=moves.end(),"No route through the requested point");
        auto result=reshapeStretch(source,map,selection,*chosen,grip);
        ElevationStretch shown(chosen->first,result.layout);
        check(shown.extend(chosen->last),"Lost the reshaped selection");
        const auto changed=verify(before,map,selection,result,shown);
        check(shown.contains(changed.at(target.column,target.row).value()),"New road missed the control point");
        return result;
    };
    LittleRampDraft stock{2,0};
    stock.setHeight(25,4,3.125);
    stock.setHeight(11,4,6.25);
    stock.setHeight(20,4,22.375);
    const auto lower=pull(stock,{9,15},{6,15},{3,15},{6,12});
    check(lower==pull(stock,{3,15},{6,15},{9,15},{6,12}),"Point edit depends on selection direction");
    const auto both=pull(lower,{15,3},{15,8},{15,12},{12,8});
    // A second point lengthens the approach to an existing hill. Only
    // the road between the held points should stretch, in either direction.
    auto graded=lower;
    graded.setHeight(5,4,31.625);
    graded.setHeight(3,4,23.25);
    const auto firstFit=pull(graded,{15,3},{15,8},{15,12},{12,8});
    const auto refine=[&](const LittleRampDraft& source,GridCell grip,GridCell target){
        const auto world=buildLittleRampDraft(pack,source);
        LittleRampMap shape(*world.memory,source.layout);
        ElevationStretch selection(shape.at(15,12).value(),shape.layout);
        selection.extend(shape.at(15,3).value());
        const auto piece=shape.at(grip.column,grip.row).value();
        const std::vector<GridCell> fixed{{12,8},{14,11},grip};
        const auto choices=pointMoves(shape,selection,piece,fixed);
        for(const auto& m:choices)if(m.offset==GridCell{target.column-grip.column,target.row-grip.row}){
            auto result=reshapeStretch(source,shape,selection,m,piece,fixed);
            ElevationStretch shown(m.last,result.layout);
            shown.extend(m.first);
            const auto changed=verify(world,shape,selection,result,shown);
            const auto centre=[](const LittleRampMap& map,GridCell cell){
                const auto id=map.at(cell.column,cell.row).value();
                return map.pieces[id].profile[centrePoint(id)];
            };
            for(auto cell:fixed)
                check(centre(shape,cell)==centre(changed,cell==grip?target:cell),"Refining a bend shifted a control's height");
            return result;
        }
        throw std::runtime_error("Missing destination for second point");
    };
    const auto secondFit=refine(firstFit,{14,6},{12,6});
    const auto backAgain=refine(secondFit,{12,6},{14,6});
    check(firstFit.layout==backAgain.layout,"Moving the second point back missed the first route");
    check((both.layout.road->details&(LowerBank|TopBank|RightBank))==(LowerBank|TopBank|RightBank),
          "Reshaping both sides discarded an original bend");
    auto restored=both;restoreRoad(restored);
    check(restored==stock,"Restore layout kept temporary point edits");
    LittleRampDraft shortRoad{2,0};
    shortRoad.layout={0,2};
    shortRoad=replaceRoad(shortRoad,RoadRun::ToJump,"SSrrr");
    // N6-N15 ends halfway through the banked turn. Its fixed N14-N15
    // tail must not hide any destinations available on N6-N13.
    const auto race=buildLittleRampDraft(pack,shortRoad);
    const LittleRampMap map(*race.memory,shortRoad.layout);
    ElevationStretch span(map.at(13,5).value(),shortRoad.layout);
    const auto handle=map.at(13,10).value();
    span.extend(map.at(13,12).value());
    const auto straight=pointMoves(map,span,handle);
    span.extend(map.at(13,14).value());
    const auto moves=pointMoves(map,span,handle);
    check(moves.size()>=65,"Missing control point destinations on N6-N15");
    for(const auto& move:moves)
        check(move.layout.road->details&RightBank,"Point routing clipped a partly selected bank");
    for(const auto& expected:straight)
        check(std::any_of(moves.begin(),moves.end(),[&](const auto& m){return m.offset==expected.offset;}),
              "Extending the selection into a fixed turn hid a valid destination");
    // The bend through L11 needs to swing past the handle to column K.
    const auto through=pull(shortRoad,{13,5},{13,10},{13,14},{11,10});
    check(through==pull(shortRoad,{13,14},{13,10},{13,5},{11,10}),"Reversing the bank selection changed the route");
    const auto right=pull(shortRoad,{13,5},{13,9},{13,12},{10,9});
    (void)pull(right,{13,5},{10,9},{13,12},{13,9});
    (void)pull(shortRoad,{7,15},{5,15},{3,10},{2,15});

    const auto paint=[](std::initializer_list<GridCell> points){
        std::vector<GridCell> cells;
        for(auto point:points)extendStroke(cells,point);
        return cells;
    };
    const auto draw=[&](std::vector<GridCell> cells,int tolerance){
        const auto drawn=drawRoad(shortRoad,map,cells);
        check(drawn.tolerance==tolerance,"Incorrect grid drawing fit");
        ElevationStretch original(map.at(cells.front().column,cells.front().row).value(),map.layout);
        original.extend(map.at(cells.back().column,cells.back().row).value());
        const auto& shown=drawn.selection;
        const auto changed=verify(race,map,original,drawn.draft,shown);
        if(!tolerance){
            check(shown.size()==cells.size(),"Changed the length of an exact stroke");
            for(unsigned i=0;i<cells.size();++i)
                check(changed.at(cells[i].column,cells[i].row)==shown.pieceAt(i),"Skipped a painted square");
        }else for(auto c:cells){
            bool close=false;
            for(unsigned i=0;i<shown.size();++i){
                const auto& p=changed.pieces[shown.pieceAt(i)];
                if(std::abs(c.column-p.column)<=tolerance&&std::abs(c.row-p.row)<=tolerance)close=true;
            }
            check(close,"Rounded bend left the painted route");
        }
        std::reverse(cells.begin(),cells.end());
        const auto reverse=drawRoad(shortRoad,map,cells);
        check(reverse.draft==drawn.draft&&reverse.tolerance==tolerance&&
              reverse.selection.anchor()==shown.tip()&&reverse.selection.tip()==shown.anchor(),
              "Drawing in reverse changed the road or lost the selection");
        return drawn.draft;
    };
    const auto diagonal=paint({{13,5},{10,8},{10,9},{13,12}});
    check(diagonal.size()==8&&paint({{13,5},{10,8},{9,7},{10,8},{10,9},{13,12}})==diagonal,
          "Fast diagonal or backtracking lost a square");
    const auto direct=draw(diagonal,0);
    // Hold M7 and M12 on the fitted road while pulling K9. The grid
    // coordinates survive renumbering when an intermediate turn changes.
    const auto previewRace=buildLittleRampDraft(pack,direct);
    const LittleRampMap preview(*previewRace.memory,direct.layout);
    const auto grip=preview.at(10,8).value();
    for(bool reverse:{false,true}){
        ElevationStretch span(preview.at(13,reverse?12:5).value(),direct.layout);
        span.extend(preview.at(13,reverse?5:12).value());
        const auto fixed=std::vector<GridCell>{diagonal[6],diagonal[3],diagonal[1]};
        const auto choices=pointMoves(preview,span,grip,fixed);
        bool tested=false;
        for(const auto& move:choices){
            const GridCell target{10+move.offset.column,8+move.offset.row};
            const auto& tiles=move.layout.road->paths[unsigned(move.run)].tiles;
            auto pos=tiles.begin();
            for(const auto cell:{diagonal.front(),diagonal[1],target,diagonal[6],diagonal.back()}){
                pos=std::find_if(pos,tiles.end(),[&](const auto& t){return t.cell==cell;});
                check(pos!=tiles.end(),"A move missed a fixed join or reordered preview points");
                ++pos;
            }
            if(!(target==GridCell{9,8}))continue;
            const auto anchor=reverse?12:5,tip=reverse?5:12;
            ElevationStretch original(map.at(13,anchor).value(),map.layout);
            original.extend(map.at(13,tip).value());
            const auto refined=reshapeStretch(shortRoad,map,original,move);
            ElevationStretch shown(reverse?move.last:move.first,move.layout);
            shown.extend(reverse?move.first:move.last);
            const auto changed=verify(race,map,original,refined,shown);
            check(changed.at(13,anchor)==shown.anchor()&&changed.at(13,tip)==shown.tip()&&changed.at(9,8),
                  "Refinement moved an endpoint or lost the direction of the stroke");
            tested=true;
        }
        check(tested,"Missing J9 destination between two fixed controls");
    }
    check(roadJoins(shortRoad,map,{}).empty()&&roadJoins(shortRoad,map,{diagonal.front()}).empty(),
          "Offered a join before drawing a line");
    for(bool reverse:{false,true}){
        auto line=diagonal;
        if(reverse)std::reverse(line.begin(),line.end());
        const auto finish=line.back();
        const auto complete=roadJoins(shortRoad,map,line);
        check(!complete.empty()&&complete.front().cell==finish&&complete.front().road.draft==direct,
              "Live preview replaced the finish under the pen");
        line.resize(5);
        const auto joins=roadJoins(shortRoad,map,line);
        check(std::any_of(joins.begin(),joins.end(),[&](const auto& j){return j.cell==finish&&j.road.draft==direct;}),
              "Live preview missed the exact diagonal finish");
        for(const auto& join:joins){
            auto extended=line;
            extendStroke(extended,join.cell);
            check(map.at(join.cell.column,join.cell.row)&&extended.size()>=line.size()&&
                  std::equal(line.begin(),line.end(),extended.begin()),"Suggested a join that erased part of the line");
            const auto result=drawRoad(shortRoad,map,extended);
            check(result.draft==join.road.draft&&result.tolerance==join.road.tolerance&&
                  result.selection.anchor()==join.road.selection.anchor()&&result.selection.tip()==join.road.selection.tip(),
                  "Finishing a suggested join changed the preview");
        }
    }
    const auto rounded=draw(paint({{13,5},{9,5},{9,12},{13,12}}),1);
    check(!(direct.layout==rounded.layout),"Different strokes between the same joins gave the same route");
    check(draw(paint({{13,5},{10,8},{10,9},{13,12},{13,14}}),0)==direct,
          "Drawing onto a fixed bend changed the editable section");
    (void)draw(paint({{7,15},{2,15},{1,14},{1,12},{3,10}}),0);
    // N6-J11-N15 leaves the pen off the fixed bank on the way in.
    const auto wider=draw(paint({{13,5},{9,10},{13,14}}),2);
    check(wider.layout.road->details&RightBank,"Fitting a wider stroke lost the fixed bank");
    for(const auto& invalid:{paint({{13,5},{8,6}}),paint({{13,5},{13,12}}),
                             paint({{13,5},{6,7},{13,12}}),paint({{13,5},{7,15}})}){
        bool rejected=false;
        try{(void)drawRoad(shortRoad,map,invalid);}catch(const std::invalid_argument&){rejected=true;}
        check(rejected,"Accepted a loose end, unchanged road, jump crossing or grid crossing");
    }
}
void drawnBend(const fs::path& pack){
    using namespace scr::replay;
    LittleRampDraft draft;
    draft.layout=roadLayout({0,2},"SSrrr","rRSSSRSSSSllSLlrSSRSRSS");
    const auto& layout=draft.layout;
    ElevationStretch hill(layout.pieceAt(23),layout);
    hill.extend(layout.pieceAt(43));
    hill.applyGradient(draft,60,220,Gradient::Constant);
    const auto race=buildLittleRampDraft(pack,draft);
    const LittleRampMap map(*race.memory,layout);
    auto data=scr::state::trackProgress::readData(*race.memory);
    // The E14-F15 bend passes through a corner of E15. That cell
    // belongs to another, much lower, part of the circuit.
    const auto lower=layout.nativeIndex(map.at(4,14).value());
    const auto entry=layout.nativeIndex(map.at(4,13).value());
    const auto exit=layout.nativeIndex(map.at(5,14).value());
    scr::TrackProgressState car{};
    car.playerSegment=std::uint8_t(entry);
    const scr::TrackProgressInputs heading{0,0x6000};
    const auto position=[](double x,double z,double height){
        return std::array<std::uint32_t,3>{std::uint32_t(x*8388608),std::uint32_t(height*65536),std::uint32_t(z*8388608)};
    };
    car.worldPosition=position(4.92,1.98,180);
    auto original=car;
    check(scr::updateTrackProgress(data,heading,original)&&original.playerSegment==lower&&original.offRoadSide,
          "Expected the unmodified grid lookup to select E15");
    data.track.profileMode=draft.profileMode();
    check(scr::updateTrackProgress(data,heading,car)&&car.playerSegment==entry&&!car.offRoadSide,
          "Lost the bend at the edge of the lower road cell");
    car.worldPosition=position(4.96,1.93,180);
    check(scr::updateTrackProgress(data,heading,car)&&car.playerSegment==exit&&!car.offTrackFlags&&!car.offRoadSide,
          "Car fell onto the lower road instead of following the bend");
    scr::TrackSamplingInputs wheels{};
    wheels.playerSegment=car.playerSegment;wheels.forwardOrigin=car.forwardOrigin;wheels.lateralOrigin=car.lateralOrigin;
    scr::TrackSamplingState sample{};
    for(const auto& wheel:scr::sampleTrackWheelHeights(data.track,wheels,sample))
        check(wheel.rawHeight>120*256,"Upper bend sampled the lower road height");
    car.worldPosition=position(4.5,1.5,40);
    check(scr::updateTrackProgress(data,heading,car)&&car.playerSegment==lower,
          "Nearby bend captured a car on the lower road");

    // Look down the N8 approach. The road exits on the right before the
    // raised return straight crosses the driver's field of view again.
    scr::OpponentFarTrackData far;
    far.mesh=scr::state::mesh::decodeTrackMesh(*race.memory);
    far.projectionLimits.fill(120);
    std::array<std::uint8_t,100> flags{};
    for(auto it=far.mesh.sections.rbegin();it!=far.mesh.sections.rend();++it)flags[it->segment]=it->flags;
    const scr::RenderProjectionTables tables{data.angleTable,data.magnitudeTable};
    scr::RenderCameraInputs pose{position(13.43,8.65,62),0,0x8b00,0,320};
    scr::NearTrackFrameInputs in{};
    in.progress.worldPosition=pose.worldPosition;
    in.progress.playerSegment=23;
    check(scr::updateTrackProgress(data,{pose.pitch,pose.yaw,pose.averageWheelVelocity},in.progress),
          "Missing drawn approach");
    in.camera=scr::makeRenderProjectionCamera(pose,scr::state::physics::readData(*race.memory).trig);
    const auto visible=[&](scr::TrackRenderCapacity capacity){
        scr::NearTrackGeometryState geometry{};
        geometry.capacity=capacity;
        const auto near=scr::buildNearTrackFrame(data,flags,in,geometry);
        const auto distant=scr::buildOpponentFarTrack(far,tables,geometry,near.queue);
        check(distant.vertexEnd<=4*(far.mesh.sections.size()+1),"Distant road exceeded one circuit");
        for(const auto& command:scr::drawOpponentFarTrack(distant,in.drawing))
            for(auto segment:command.depthSegments)if(segment>=40&&segment<=43)return true;
        return false;
    };
    check(!visible(scr::TrackRenderCapacity::Original)&&visible(scr::TrackRenderCapacity::Detailed),
          "Lost the return road after the first off-screen bend");

    // At the grid the lower bend is visible straight ahead. Its red
    // side must disappear behind the white G15 wall on the right.
    RaceScene start;
    start.loadNativeState(*race.memory,race.payload,{},draft.profileMode());
    const auto assets=decodeRaceRenderAssets(race.payload.data(),race.payload.size(),race.memory->data(),race.memory->size());
    for(bool smooth:{false,true}){
        const auto& pixels=start.renderLive(0.5,false,smooth);
        const auto colour=[&](unsigned x){return pixels[(16+61)*320+32+x];};
        check(colour(180)==assets.palette[10]&&colour(201)==assets.palette[15]&&colour(224)==assets.palette[15],
              "Lower road painted through the higher return wall at the grid");
    }
}
void reshapeRoad(const fs::path& pack,const fs::path& out){
    using namespace scr::replay;
    const auto move=[&](const LittleRampDraft& source,GridCell first,GridCell last,GridCell offset){
        const auto before=buildLittleRampDraft(pack,source);
        const LittleRampMap map(*before.memory,source.layout);
        ElevationStretch selection(map.at(first.column,first.row).value(),source.layout);
        check(selection.extend(map.at(last.column,last.row).value()),"Cannot select road to reshape");
        const auto moves=roadMoves(map,selection);
        const auto found=std::find_if(moves.begin(),moves.end(),[&](auto& m){return m.offset==offset;});
        check(found!=moves.end(),"Missing connected drag destination");
        auto result=moveRoad(source,map,*found);
        check(result.layout==found->layout,"Drag preview and committed road disagree");
        const auto after=buildLittleRampDraft(pack,result);
        const LittleRampMap moved(*after.memory,result.layout);
        ElevationStretch range(found->first,result.layout);
        check(range.extend(found->last)&&range.size()==selection.size(),"Drag changed the selection length");
        for(unsigned i=0;i<selection.size();++i){
            const auto& a=map.pieces[selection.pieceAt(i)];
            const auto& b=moved.pieces[range.pieceAt(i)];
            check(b.column==a.column+offset.column&&b.row==a.row+offset.row,"Only part of the selection moved");
        }
        for(unsigned i=0;i<result.layout.count();++i){
            const auto s=result.layout.pieceAt(i);
            const auto& a=moved.pieces[s].samples.back();
            const auto& b=moved.pieces[result.layout.next(s)].samples.front();
            check(std::abs(a.x-b.x)<0.01&&std::abs(a.y-b.y)<0.01&&a.elevation==b.elevation,
                  "Reshape left a broken seam");
        }
        wheelContact(after,range,result.layout);
        return result;
    };
    LittleRampDraft draft{2,0};
    draft.setHeight(19,4,8.25);
    draft.setHeight(25,4,3.125);
    const auto raised=move(draft,{9,15},{3,15},{0,-1});
    check(raised.layout==LittleRampLayout{1,0}&&raised.points==draft.points,"Straight lost the original heights");
    check(move(raised,{3,14},{9,14},{0,1})==draft,"Reversed drag did not return to the original layout");

    const auto bend=move(draft,{1,15},{0,14},{1,0});
    check(bend==move(draft,{0,14},{1,15},{1,0}),"Drag depended on selection direction");
    const auto race=buildLittleRampDraft(pack,bend);
    const LittleRampMap map(*race.memory,bend.layout);
    const auto relocated=map.at(2,15).value();
    check(bend.pinned(relocated,4)&&bend.height(relocated,4)==3.125&&
          bend.height(map.at(7,15).value(),4)==8.25,"Reshape lost a moved or retained height");
    check(roadMoves(map,ElevationStretch(jumpApproachSegment,bend.layout)).empty(),
          "Offered to move the fixed jump approach");
    const auto path=out/"reshape.txt";
    writeDraft(path,2,0);
    saveLittleRampDraft(path,{2,0},bend);
    check(readLittleRampDraft(path)==bend,"Reshaped road did not round-trip");
    LittleRampDraft shortRoad;
    shortRoad.layout={0,2};
    shortRoad=replaceRoad(shortRoad,RoadRun::ToJump,"SSrrr");
    const auto shifted=move(shortRoad,{7,15},{6,15},{0,-1});
    check(shifted.layout.bottomUp==1,"Grid did not follow a custom straight");
    (void)move(draft,{15,9},{15,10},{-3,0});
}
void automaticBanks(const fs::path& pack){
    using namespace scr::replay;
    scr::TrackProgressState camera{};camera.viewX=8;camera.viewZ=8;
    const auto geometry=[&](const LittleRampDraft& draft){
        const auto race=buildLittleRampDraft(pack,draft);
        return scr::state::trackProgress::readData(*race.memory);
    };
    // Compare both halves and both approaches of a new 90 degree turn
    // against the original P14–N16 bank, independent of the centre grade.
    const auto stock=geometry({});
    const auto rebuilt=roadLayout({},roadCodes({},RoadRun::ToJump),roadCodes({},RoadRun::ToGrid),ShapedUpper);
    const auto right=prepareRoad({},RoadRun::ToGrid,rebuilt);
    const auto level=geometry(right);
    const auto& tiles=rebuilt.road->paths[1].tiles;
    for(unsigned i=0;i<4;++i){
        const auto a=scr::buildDetailedTrackDepth(stock,camera,std::uint8_t(10+i));
        const auto index=rebuilt.nativeIndex(tiles[tiles.size()-5+i].id);
        const auto b=scr::buildDetailedTrackDepth(level,camera,std::uint8_t(index));
        check(a.size()==b.size(),"Incorrect bank approach length");
        for(unsigned p=0;p<a.size();++p)for(unsigned k:{0u,2u})
            check(a[p][k].down-a[p][k+1].down==b[p][k].down-b[p][k+1].down,
                  "Generated bank differs from the original Little Ramp turn");
    }
    // Include immediate reversals, a 180-degree left and a 45-degree exit.
    auto chicane=replaceRoad({},RoadRun::ToJump,"SSRLLRRrDD");
    const auto& layout=chicane.layout;
    const auto& path=layout.road->paths[0];
    const auto banked=geometry(chicane);
    for(const auto& tile:path.tiles){
        const auto s=layout.nativeIndex(tile.id);
        const auto a=scr::buildDetailedTrackDepth(banked,camera,std::uint8_t(s));
        const auto b=scr::buildDetailedTrackDepth(banked,camera,std::uint8_t(s+1));
        for(unsigned k:{0u,1u})check(a.back()[3-k].down==b.front()[k].down,"Split seam in generated bank");
        if(!(scr::loadTrackSegmentConfiguration(banked.track,std::uint8_t(s)).steeringFlags&0x80))continue;
        const auto& mid=a[a.size()/2];
        const auto slope=mid[1].down-mid[0].down;
        check(layout.road->codes[0][tile.step]=='L'?slope<0:slope>0,"Wrong outside edge on a bend");
        check(-(mid[0].down+mid[1].down)==40,"Banking moved the centre line");
    }
    const auto left=path.tiles[5].id;
    check(chicane.centreLimits(left,4)==std::make_pair(35,981),"Left bend missed the full bank");
    ElevationStretch stretch(layout.next(16),layout);
    stretch.extend(layout.previous(31));
    for(double limit:{16.,1000.}){
        check(stretch.applyGradient(chicane,limit,limit,Gradient::Constant),"New bank ignored the road height limits");
        const auto data=geometry(chicane);
        for(const auto& tile:path.tiles)
            for(const auto& strip:scr::buildDetailedTrackDepth(data,camera,std::uint8_t(layout.nativeIndex(tile.id))))
                for(const auto& v:strip)check(-2*v.down>=groundHeight&&-2*v.down<=maximumHeight,
                                             "Generated bank exceeded the driving range");
    }
}
void buildRoads(const fs::path& pack,const std::vector<ReplayInput>& inputs,const fs::path& out){
    using namespace scr::replay;
    constexpr auto lower=RoadRun::ToJump,upper=RoadRun::ToGrid;
    for(unsigned up=0;up<=2;++up)for(unsigned left=0;left+up<=2;++left){
        const LittleRampLayout layout{up,left};
        const auto before=roadCodes(layout,lower),after=roadCodes(layout,upper);
        check(roadLayout(layout,before,after)==layout,"Rebuilding a corner layout replaced its banked road");
        for(auto run:{lower,upper}){
            const auto codes=joinRoad(layout,run,"");
            check(codes&&traceRoad(layout,run,*codes).joined(),"Missing join on an empty stretch");
            const auto moved=roadLayout(layout,run==lower?*codes:before,run==upper?*codes:after);
            LittleRampDraft draft{2,0};
            draft.layout=moved;
            const auto race=buildLittleRampDraft(pack,draft);
            const LittleRampMap map(*race.memory,moved);
            check(map.at(10-left,15-up)==16&&map.at(4,9)==31,"Inserted road moved the start or approach");
        }
    }
    LittleRampDraft original{2,0};
    original.setHeight(17,0,12.25);
    original.setHeight(21,4,7.25);
    original.setHeight(31,0,4.125);
    original.setHeight(39,0,5.25);
    const auto shortRoad=replaceRoad(original,lower,"SSSSrrr");
    check(shortRoad.layout.count()==40&&shortRoad.forJumpTest()==original.forJumpTest(),
          "Removing road broke the rolling start");
    const auto longRoad=replaceRoad(original,lower,"SSRLLRRrDD");
    check(longRoad.layout.count()==46,"Could not insert bends and diagonals");
    const auto both=replaceRoad(shortRoad,upper,"DDrRSSrllrrr");
    const auto file=out/"build-road.txt";
    for(auto draft:{shortRoad,longRoad,both}){
        const auto layout=draft.layout;
        const auto race=buildLittleRampDraft(pack,draft);
        const LittleRampMap map(*race.memory,layout);
        check(map.pieces[16].profile.back()==52.25&&map.pieces[31].profile.front()==44.125,
              "Replacement did not respect the retained heights");
        const auto data=scr::state::trackProgress::readData(*race.memory);
        for(unsigned i=0;i<layout.count();++i){
            const auto s=layout.pieceAt(i);
            const auto& piece=map.pieces[s];
            const auto& a=piece.samples.back();
            const auto& b=map.pieces[layout.next(s)].samples.front();
            check(layout.nativeIndex(s)==i&&data.grid[(15-piece.row)*16+piece.column]==i&&
                  layout.previous(layout.next(s))==s,"Custom road grid and lap order disagree");
            check(std::abs(a.x-b.x)<0.01&&std::abs(a.y-b.y)<0.01&&a.elevation==b.elevation,
                  "Disconnected road on a custom layout");
        }
        writeDraft(file,2,0);
        saveLittleRampDraft(file,{2,0},draft);
        check(readLittleRampDraft(file)==draft,"Layout or stored heights did not round-trip");
        auto restored=draft;
        restoreRoad(restored);
        check(restored==original,"Building road discarded an original elevation");
        ElevationStretch stretch(36,layout);
        check(stretch.extend(32)&&stretch.size()==layout.count()-3,"New pieces omitted from selection");
        stretch.applyGradient(draft,50,50+stretch.lastIndex()/8.0,Gradient::Constant);
        saveLittleRampDraft(file,readLittleRampDraft(file),draft);
        const auto graded=loadLittleRampDraft(pack,file);
        const LittleRampMap grade(*graded.memory,layout);
        wheelContact(graded,stretch,layout);
        for(unsigned p=0;p<=stretch.lastIndex();++p){
            const auto [s,k]=stretch.pointAt(grade,p);
            check(grade.pieces[s].profile[k]==50+p/8.0,"Broken gradient on a new piece");
        }
    }
    for(const auto invalid:{"S","D","SSSSSSSSSSSSSSSS","SSSSrrrR","SSSSrrrX","SSrrRRSSRrrr","RRRRRR"}){
        std::ofstream(file)<<"little-ramp-v11\ncrest-steps 0\nlanding-steps 0\nbottom-row 16\nright-column P\n"
                           <<"to-jump "<<invalid<<"\nto-grid DDrRSSSSSSSSSSSSRSS\n";
        bool rejected=false;
        try{(void)readLittleRampDraft(file);}catch(const std::exception&){rejected=true;}
        check(rejected,"Accepted a disconnected, overlapping or off-grid road");
    }
    auto drive=replaceRoad({2,0},lower,"SSSSSSSRSrD");
    const auto race=buildLittleRampDraft(pack,drive);
    const auto layout=drive.layout;
    recovery(race,inputs,out/"custom-recovery.csv",layout.nativeIndex(layout.next(16)),drive.profileMode());

    // Keep the old flat-road lap as a compatibility check, then use a
    // higher cruising speed on the new banked route.
    std::ofstream(file)<<"little-ramp-v11\ncrest-steps 2\nlanding-steps 0\nbottom-row 16\nright-column P\n"
                       <<"to-jump SSSSSSSRSrD\nto-grid "<<roadCodes({},upper)<<"\n";
    const auto flat=readLittleRampDraft(file);
    check(flat.banks.empty()&&flat.layout==layout&&!drive.banks.empty(),"Legacy custom bends changed on load");
    const auto lap=[&](const NativeStartupData& start,int cruise){
        RaceScene scene;
        scene.loadNativeState(*start.memory,start.payload,{},drive.profileMode());
        const LittleRampMap map(*start.memory,layout);
        std::vector<MapSample> line;
        for(unsigned i=0;i<layout.count();++i){
            const auto& points=map.pieces[layout.pieceAt(i)].samples;
            line.insert(line.end(),points.begin(),points.end());
        }
        const auto approach=layout.nativeIndex(layout.previous(layout.previous(jumpApproachSegment)));
        std::vector<bool> visited(layout.count());
        for(unsigned tick=0;tick<1000&&!scene.timingStatistics()->completions;++tick){
            const auto& frame=scene.frames().back();
            const auto s=segment(frame);
            visited.at(s)=true;
            const auto x=frame.pose.worldPosition[0]/8388608.0,y=16-frame.pose.worldPosition[2]/8388608.0;
            unsigned nearest=0;
            double distance=100;
            for(unsigned i=0;i<line.size();++i){
                const auto d=std::hypot(x-line[i].x,y-line[i].y);
                if(d<distance){nearest=i;distance=d;}
            }
            const auto& ahead=line[(nearest+6)%line.size()];
            const auto heading=std::lround(std::atan2(ahead.x-x,y-ahead.y)*65536/(2*std::acos(-1.0)));
            const auto delta=std::int16_t(heading-frame.pose.yaw);
            const bool jump=s>=approach&&s<=layout.nativeIndex(36);
            unsigned controls=frame.forwardSpeed>(jump?16300:cruise)?2:1;
            if(tick>=62)controls|=delta>420?8:delta<-420?4:0;
            check(scene.stepLive(controls)&&!scene.frames().back().restarts,"Custom Practice lap left the track");
        }
        const auto& time=*scene.timingStatistics();
        check(time.crossings==2&&time.completions==1&&!time.recoveries&&
              std::all_of(visited.begin(),visited.end(),[](bool b){return b;}),"Incomplete custom Practice lap");
    };
    lap(buildLittleRampDraft(pack,flat),10100);
    lap(race,12000);
}
void longClimbVisibility(const fs::path& pack,const fs::path& out){
    using namespace scr::replay;
    LittleRampDraft grade;
    check(grade.profileMode()==scr::TrackProfileMode::Original,"An empty draft changed the stock renderer");
    // The long climb from K16 to E10 used to clip the far side of the bend.
    // From the grid the bend is visible beyond all three original scratch limits.
    ElevationStretch climb(16);
    check(climb.extend(31),"Cannot select the full climb");
    grade.setHeight(16,0,3);
    grade.setHeight(31,lastPoint(31),30);
    climb.flatten(grade);
    const auto race=buildLittleRampDraft(pack,grade);
    RaceScene detailed,original;
    detailed.loadNativeState(*race.memory,race.payload,{},grade.profileMode());
    original.loadNativeState(*race.memory,race.payload,{});
    const auto showsBendExit=[](const RaceFrame& frame){
        for(const auto& cmd:frame.nearTrack.commands)
            if(cmd.kind==scr::NearTrackCommandKind::fill&&cmd.surface==scr::NearTrackSurface::road&&
               std::find(cmd.depthSegments.begin(),cmd.depthSegments.end(),28)!=cmd.depthSegments.end())return true;
        return false;
    };
    for(unsigned tick=0;tick<=60;++tick){
        check(detailed.stepLive(0)&&original.stepLive(0),"Grid drop ended early");
        const auto& frame=detailed.frames().back();
        const auto& reference=original.frames().back();
        check(frame.pose.worldPosition==reference.pose.worldPosition,"Rendering detail moved the car");
        if(tick!=0&&tick!=60)continue;
        check(showsBendExit(frame)&&!showsBendExit(reference),"Long grade cut off the visible bend");
        for(bool interpolate:{false,true}){
            const auto& pixels=detailed.renderLive(0.5,false,interpolate);
            check(pixels!=original.renderLive(0.5,false,interpolate),"Distant road missing from the cockpit view");
        }
        detailed.saveBitmap(out/("long-climb-"+std::to_string(tick)+".bmp"));
    }
}
void terrainTools(const fs::path& pack,const std::vector<ReplayInput>& inputs,const fs::path& out){
    using namespace scr::replay;
    ElevationStretch run(21);
    check(run.extend(17),"Could not select a reversed stretch");
    LittleRampDraft hill;
    hill.setHeight(18,0,-15);
    hill.setHeight(19,4,60);
    hill.setHeight(20,0,96);
    run.smooth(hill);
    check(hill.height(17,4)==6.25&&hill.height(18,0)==21.125&&hill.height(19,0)==53.75&&hill.height(19,4)==60,
          "Smooth missed the pin or left a kink at an old join");
    check(hill.points.size()==5&&!hill.samples.empty(),"Smooth created extra pins");
    for(unsigned i=0;i<=20;++i){
        const auto y=hill.height(17+i/8,i%8);
        check(y>=0&&y<=60&&y==hill.height(21-i/8,8-i%8),"Asymmetric or overshooting crest");
    }
    const auto once=hill;
    run.smooth(hill);
    check(hill==once,"Repeated smoothing changed the curve");
    const auto path=out/"smooth.txt";
    writeDraft(path,0,0);
    saveLittleRampDraft(path,{},hill);
    check(readLittleRampDraft(path)==hill,"Smooth lost its curve or gained pins on reload");
    const auto edited=loadLittleRampDraft(pack,path);
    const LittleRampMap road(*edited.memory);
    for(unsigned s=17;s<=21;++s)for(unsigned p=0;p<=8;++p)
        check(road.pieces[s].profile.at(p)==40+hill.height(s,p),"Practice did not use the smoothed profile");
    RaceScene scene;
    scene.loadNativeState(*edited.memory,edited.payload,{},hill.profileMode());
    bool climbed=false,returned=false;
    for(const auto& input:inputs){
        check(scene.stepLive(input.controls),"Smoothed drive stopped");
        const auto& frame=scene.frames().back();
        check(!frame.restarts,"Smoothed hill caused a restart");
        if(segment(frame)==19&&frame.pose.worldPosition[1]>=95*65536)climbed=true;
        if(segment(frame)==23&&onRoad(frame)&&!frame.nearInputs.progress.offRoadSide){returned=true;break;}
    }
    check(climbed&&returned&&scene.timingStatistics()->crossings==1,"Did not drive over smoothed crest");

    run.shape(hill,19,4,80);
    check(hill.height(17,4)==10.25&&!hill.pinned(17,4),"Shift-drag lost the curve or pinned it");
    run.unpinAll(hill);
    const auto joins=hill.points;
    run.smooth(hill);
    check(joins==hill.points&&!run.hasPins(hill)&&hill.height(19,0)>0,"Smooth erased a hill made of joins");
    hill.setHeight(17,4,11);
    hill.release(17,4);
    check(!hill.pinned(17,4)&&hill.height(17,4)==std::round(hill.height(18,0)*16)/32,"Edited point did not return to automatic");
    run.reset(hill);
    check(hill==LittleRampDraft{},"Reset left generated samples");

    LittleRampDraft grade{1,2};
    grade.setHeight(16,4,20);
    grade.setHeight(17,0,-7);
    grade.setHeight(21,8,12);
    grade.setHeight(22,4,-10);
    const auto outside=grade;
    grade.setHeight(17,5,960);
    grade.setHeight(18,2,950);
    grade.setHeight(19,3,-24);
    grade.setHeight(20,5,0);
    grade.setHeight(21,2,200);
    run.smooth(grade);
    for(unsigned s=17;s<=21;++s)for(double y:grade.profile(s))
        check(y>=-24&&y<=960,"Smoothed road exceeded the driving limits");
    check(grade.height(17,5)==960&&grade.height(19,3)==-24&&grade.height(21,2)==200,"Smooth moved a pin");
    run.flatten(grade);
    check(!run.hasPins(grade)&&grade.profile(16)==outside.profile(16)&&grade.profile(22)==outside.profile(22)&&
          grade.takeoff==1&&grade.landing==2,"Flatten moved a neighbour, modified a ramp or kept a pin");
    for(unsigned s=17;s<=21;++s)for(unsigned p=0;p<=8;++p){
        const auto distance=(s-17)*8+p;
        check(grade.height(s,p)==std::round((-280+19*int(distance))*32.0/40)/32,"Uneven grade across a join");
    }
    saveLittleRampDraft(path,once,grade);
    check(readLittleRampDraft(path)==grade,"Fractional grade lost precision on reload");
    run.flatten(grade);
    check(readLittleRampDraft(path)==grade,"Repeated Flatten changed the grade");
    ElevationStretch diagonal(31);
    check(diagonal.extend(29),"Could not select diagonals");
    grade.setHeight(30,3,48);
    diagonal.smooth(grade);
    check(grade.height(30,3)==48&&grade.height(31,1)>0&&grade.forJumpTest().height(31,0)==0,
          "Smoothed diagonal did not respect the jump handoff");
    diagonal.flatten(grade);
    check(readLittleRampDraft(path)==grade,"Level flatten left a bump or touched another stretch");
    for(const char* rows:{"auto 20 1 8","auto 20 9 8","auto 20 3 961","auto 20 3 -25","auto 20 3 1\nauto 20 3 2",
                          "auto 20 4 7\npoint 20 4 9","auto 35 4 1","auto 20 4"}){
        std::ofstream(path)<<"little-ramp-v4\ncrest-steps 0\nlanding-steps 0\n"<<rows<<'\n';
        bool rejected=false;
        try{(void)readLittleRampDraft(path);}catch(const std::exception&){rejected=true;}
        check(rejected,"Invalid shaped sample was accepted");
    }
}
void tallHills(const fs::path& pack,const std::vector<ReplayInput>& inputs,const fs::path& out){
    using namespace scr::replay;
    const auto path=out/"tall-hill.txt";
    writeDraft(path,0,0);
    LittleRampDraft high;
    high.setHeight(19,4,250);
    saveLittleRampDraft(path,{},high);
    check(readLittleRampDraft(path)==high,"Large centre elevation did not survive reload");
    const auto seed=loadLittleRampDraft(pack,path);
    const LittleRampMap road(*seed.memory);
    const auto mesh=scr::state::mesh::decodeTrackMesh(*seed.memory);
    check(road.pieces[19].profile.at(4)==290&&std::any_of(mesh.sections.begin(),mesh.sections.end(),[](const auto& s){
        return s.segment==19&&s.points[0][2]==290*32;
    }),"Tall peak missing from the graph or distant mesh");
    const auto data=scr::state::trackProgress::readData(*seed.memory);
    scr::TrackSamplingState sampling{};
    scr::TrackSamplingInputs peak{};
    peak.playerSegment=19;
    peak.forwardOrigin=4*256;
    for(const auto& wheel:scr::sampleTrackWheelHeights(data.track,peak,sampling))
        check(wheel.rawHeight==290*256,"Wheel contact missed the wide height profile");

    LittleRampDraft hill;
    ElevationStretch run(16);
    check(run.extend(23),"Unable to select the start straight");
    run.shape(hill,20,0,60);
    const auto edited=buildLittleRampDraft(pack,hill);
    RaceScene scene;
    scene.loadNativeState(*edited.memory,edited.payload,{},hill.profileMode());
    bool climbed=false,returned=false;
    for(const auto& input:inputs){
        check(scene.stepLive(input.controls),"Tall hill drive stopped");
        const auto& frame=scene.frames().back();
        check(!frame.restarts,"Tall hill caused a restart");
        if(segment(frame)==20&&frame.pose.worldPosition[1]>=95*65536)climbed=true;
        if(segment(frame)==23&&onRoad(frame)&&!frame.nearInputs.progress.offRoadSide){returned=true;break;}
    }
    check(climbed&&returned&&scene.timingStatistics()->crossings==1,"Did not drive over the tall hill");
}
void freeform(const fs::path& pack,const NativeStartupData& stock,const std::vector<ReplayInput>& inputs,const fs::path& out){
    using namespace scr::replay;
    const LittleRampMap original(*stock.memory);
    stretchSelection(original);
    ElevationStretch stretch(17);
    check(stretch.extend(21)&&stretch.lastIndex()==40,"Expected 41 handles for pieces 18 to 22");
    LittleRampDraft climb;
    for(const auto [index,offset]:{std::pair<unsigned,int>{32,5},{24,10},{21,13},{16,7}}){
        const auto [segment,sample]=stretch.pointAt(original,index);
        climb.setHeight(segment,sample,offset);
    }
    check(climb.height(18,0)==5&&climb.height(19,0)==10&&climb.height(20,0)==7,"Missing shared endpoint");
    check(climb.height(19,5)<13&&climb.height(19,3)==13,"Off-centre peak was mirrored");
    auto reverse=climb;
    reverse.setHeight(19,0,4);
    check(reverse.height(18,8)==4&&reverse.points.size()==climb.points.size(),"Entry did not update preceding exit");
    reverse.release(19,3);
    check(reverse.height(19,3)==5.125,"Released point did not follow the slope");
    reverse.reset(19);
    check(!reverse.modified(19)&&!reverse.height(18,8)&&!reverse.height(20,0)&&reverse.height(18,0)==5,
          "Reset must clear linked ends without moving the far join");
    const auto local=out/"freeform.txt";
    writeDraft(local,0,0);
    saveLittleRampDraft(local,{},climb);
    check(readLittleRampDraft(local)==climb,"Lost freeform elevation on reload");
    const auto edited=loadLittleRampDraft(pack,local);
    const auto mesh=scr::state::mesh::decodeTrackMesh(*edited.memory);
    check(std::any_of(mesh.sections.begin(),mesh.sections.end(),[](const auto& s){
        return s.segment==19&&s.points[0][2]==53*32;
    }),"Off-centre peak missing from distant mesh");
    const LittleRampMap road(*edited.memory);
    for(unsigned i=0;i<road.pieces.size();++i){
        const auto& after=road.pieces[i].profile;
        const auto& before=original.pieces[i].profile;
        if(i<17||i>20){check(after==before,"Climb escaped the selected stretch");continue;}
        for(unsigned j=0;j<after.size();++j)
            check(after[j]==before[j]+climb.height(i,j),"Graph and native road differ");
    }
    RaceScene scene;
    scene.loadNativeState(*edited.memory,edited.payload,{},climb.profileMode());
    bool climbed=false,returned=false;
    for(const auto& input:inputs){
        check(scene.stepLive(input.controls),"Freeform drive stopped");
        const auto& frame=scene.frames().back();
        check(!frame.restarts,"Freeform climb caused a restart");
        if(segment(frame)==19&&frame.pose.worldPosition[1]>45*65536)climbed=true;
        if(segment(frame)==21&&onRoad(frame)&&!frame.nearInputs.progress.offRoadSide){returned=true;break;}
    }
    check(climbed&&returned&&scene.timingStatistics()->crossings==1,"Did not drive over the multi-piece climb");
    std::cout<<"Freeform climb over J16 to G16, back on flat road at update "<<scene.liveTicks()<<'\n';

    const auto baseline=scr::state::trackProgress::readData(*stock.memory);
    for(int sign:{-1,1}){
        LittleRampDraft all;
        for(unsigned i=0;i<original.pieces.size();++i)if(flatStraightSegment(i)){
            const int limit=(sign>0?maximumHeight:groundHeight)-stockHeight(i,0);
            all.setHeight(i,0,limit);
            all.setHeight(i,lastPoint(i),limit);
            all.setHeight(i,2,sign*7);
            all.setHeight(i,lastPoint(i)-1,0);
        }
        const auto jump=all.forJumpTest();
        check(jump.height(31,0)==0&&jump.height(31,2)==sign*7&&!jump.modified(30)&&!jump.modified(16),
              "Jump run-up retained an edited join or lost a later point");
        NativeTrackPreview preview;
        const auto seed=buildLittleRampDraft(pack,all,&preview);
        const auto data=scr::state::trackProgress::readData(*seed.memory);
        scr::TrackProgressState camera{};camera.viewX=8;camera.viewZ=8;
        for(unsigned i=0;i<original.pieces.size();++i){
            const auto a=scr::buildDetailedTrackDepth(data,camera,std::uint8_t(i));
            const auto b=scr::buildDetailedTrackDepth(baseline,camera,std::uint8_t(i));
            for(unsigned j=0;j<a.size();++j)for(unsigned side=0;side<2;++side){
                const auto k=2*side;
                check(a[j][k].down-a[j][k+1].down==b[j][k].down-b[j][k+1].down,"Join changed banking");
            }
            if(flatStraightSegment(i)||flatStraightSegment(i+1)){
                const auto next=scr::buildDetailedTrackDepth(data,camera,std::uint8_t(i+1));
                for(unsigned side=0;side<2;++side){
                    const auto end=a.back()[3-side].down;
                    check(end==next.front()[side].down&&end==-(sign>0?maximumHeight:groundHeight)/2.0,
                          "Discontinuous road edge at a straight join");
                }
            }
        }
    }
    const auto bad=out/"invalid-freeform.txt";
    for(const char* entries:{"point 20 10 1","point 20 0 3","point 20 2 -25","point 20 2 961","point 35 1 2",
                             "point 7 2 -219","point 7 2 767","point 20 2 2147483647","point 8 1 -2147483648",
                             "point 20 9 1\npoint 21 1 2","point 20 3 2\npoint 20 3 3","point 20 1","point 20 9 0"}){
        std::ofstream(bad)<<"little-ramp-v3\ncrest-steps 0\nlanding-steps 0\n"<<entries<<'\n';
        bool rejected=false;
        try{(void)readLittleRampDraft(bad);}catch(const std::exception&){rejected=true;}
        check(rejected,"Malformed freeform profile was accepted");
    }
}
void straights(const fs::path& pack,const NativeStartupData& stock,const std::vector<ReplayInput>& inputs,
               const fs::path& out,const NativeTrackPreview& flat){
    using namespace scr::replay;
    const LittleRampMap original(*stock.memory);
    const auto local=out/"hill.txt";
    writeDraft(local,0,0);
    LittleRampDraft hill;
    const unsigned target=original.at(7,15).value(); // H16, on the start straight
    hill.setHeight(target,centrePoint(target),3*hillStepHeight);
    saveLittleRampDraft(local,{},hill);
    check(readLittleRampDraft(local)==hill,"Lost hill on reload");
    NativeTrackPreview raised;
    const auto edited=buildLittleRampDraft(pack,readLittleRampDraft(local),&raised);
    const LittleRampMap map(*edited.memory);
    const auto hillMesh=scr::state::mesh::decodeTrackMesh(*edited.memory);
    check(std::any_of(hillMesh.sections.begin(),hillMesh.sections.end(),[&](const auto& section){
        return section.segment==target&&section.points[0][2]==map.pieces[target].profile[4]*32;
    }),"Shallow hill missing from distant mesh");
    for(unsigned i=0;i<map.pieces.size();++i)if(i!=target)
        check(map.pieces[i].profile==original.pieces[i].profile,"A shared straight profile changed");
    check(edited.payload==stock.payload,"Hill changed the supplied payload");
    check(flat.pixels()!=raised.pixels(),"Hill missing from the preview");
    check(*edited.memory==*loadLittleRampDraft(pack,local).memory,"Preview changed the edited race state");
    savePreview(out/"hill.ppm",raised);
    auto dip=hill;
    dip.setHeight(target,centrePoint(target),-2*hillStepHeight);
    const auto lowered=buildLittleRampDraft(pack,dip);
    RaceScene baseline,climb,descent;
    baseline.loadNativeState(*stock.memory,stock.payload,{});
    climb.loadNativeState(*edited.memory,edited.payload,{},hill.profileMode());
    descent.loadNativeState(*lowered.memory,lowered.payload,{},dip.profileMode());
    bool entered=false,passed=false,dipped=false;
    std::uint32_t flatPeak{},hillPeak{};
    std::ofstream trace(out/"hill.csv");
    trace<<"tick,segment,stock_y,hill_y,dip_y,contact,speed,restarts\n";
    for(const auto& input:inputs){
        check(baseline.stepLive(input.controls)&&climb.stepLive(input.controls)&&descent.stepLive(input.controls),
              "Hill drive ended early");
        const auto& a=baseline.frames().back();
        const auto& b=climb.frames().back();
        const auto& c=descent.frames().back();
        if(segment(c)==target&&c.pose.worldPosition[1]<a.pose.worldPosition[1])dipped=true;
        if(segment(b)==target-2&&!entered)check(a.pose.worldPosition==b.pose.worldPosition,"Approach changed before hill");
        if(segment(b)==target&&!entered){
            entered=true;
            climb.renderLive(1,false,false);
            climb.saveBitmap(out/"hill-drive.bmp");
        }
        if(entered){
            flatPeak=std::max(flatPeak,a.pose.worldPosition[1]);
            hillPeak=std::max(hillPeak,b.pose.worldPosition[1]);
            trace<<climb.liveTicks()<<','<<segment(b)<<','<<a.pose.worldPosition[1]<<','<<b.pose.worldPosition[1]<<','<<c.pose.worldPosition[1]
                 <<','<<onRoad(b)<<','<<b.forwardSpeed<<','<<b.restarts<<'\n';
            check(!b.restarts&&!b.nearInputs.progress.offRoadSide,"Car left the road on the hill");
            if(segment(b)>=target+2&&onRoad(b)){passed=true;break;}
        }
    }
    check(passed&&hillPeak>flatPeak+5*65536,"Car did not climb and return to the flat road");
    check(dipped&&!descent.frames().back().restarts&&segment(descent.frames().back())>target,"Car did not traverse the dip");
    check(climb.timingStatistics()->crossings==1&&descent.timingStatistics()->crossings==1,"Hill changed the start crossing");
    std::cout<<"Hill H16, flat peak "<<flatPeak<<", edited peak "<<hillPeak<<", back on road at update "<<climb.liveTicks()<<'\n';

    LittleRampDraft all{2,1};
    unsigned count=0;
    for(unsigned i=0;i<original.pieces.size();++i)if(flatStraightSegment(i)){
        all.setHeight(i,centrePoint(i),++count%2?legacyHillOffset:-legacyHillOffset);
    }
    check(count==15,"Expected fifteen flat straights");
    saveLittleRampDraft(local,hill,all);
    check(readLittleRampDraft(local)==all,"Lost concurrent hill and ramp adjustments");
    const auto combined=loadLittleRampDraft(pack,local);
    const auto mesh=scr::state::mesh::decodeTrackMesh(*combined.memory);
    check(mesh.segmentCount==44,"Broken hill mesh");
    const LittleRampMap both(*combined.memory);
    const LittleRampMap ramps(*buildLittleRampDraft(pack,{2,1}).memory);
    for(unsigned i=0;i<both.pieces.size();++i){
        const auto& before=ramps.pieces[i].profile;
        const auto& after=both.pieces[i].profile;
        if(!flatStraightSegment(i)){check(before==after,"Hill changed a bend, gap or ramp");continue;}
        check(!both.pieces[i].banked&&!both.pieces[i].bend&&before.size()==after.size(),"Hill changed the road type");
        for(unsigned j=0;j<after.size();++j){
            check(after[j]==after[after.size()-1-j],"Asymmetric hill");
            if(j<2)check(before[j]==after[j],"Hill moved a seam");
        }
        check(after[after.size()/2]==before.front()+all.height(i,centrePoint(i)),"Wrong hill or dip height");
        const auto peaks=std::count_if(mesh.sections.begin(),mesh.sections.end(),[&](const auto& section){
            return section.segment==i&&section.points[0][2]==after[after.size()/2]*32&&
                   section.points[1][2]==section.points[0][2];
        });
        check(peaks==(after.size()%2?1:2),"Distant mesh lost a hill or dip");
    }
    saveLittleRampDraft(local,all,{});
    check(*loadLittleRampDraft(pack,local).memory==*stock.memory,"Reset left a modified road");
    const auto jump=all.forJumpTest();
    check(jump.takeoff==2&&jump.landing==1,"Jump test dropped ramp edits");
    for(unsigned i=0;i<original.pieces.size();++i)
        check(jump.modified(i)==(i>=original.startLine&&i<jumpApproachSegment?false:all.modified(i)),
              "Test Jump must isolate only the recorded run-up");
    const auto bad=out/"invalid-hill.txt";
    for(const char* invalid:{"straight 35 2","straight 34 1","straight 12 1","straight 20 5","straight 20 -5",
                             "straight 20 2\nstraight 20 3","straight 0 1","straight 45 1","straight 20"}){
        std::ofstream(bad)<<"little-ramp-v2\ncrest-steps 0\nlanding-steps 0\n"<<invalid<<'\n';
        bool rejected=false;
        try{(void)readLittleRampDraft(bad);}catch(const std::exception&){rejected=true;}
        check(rejected,"Invalid straight edit was accepted");
    }
}
}
int main(int argc,char** argv)try{
    check(argc==5,"Expected pack, draft, controls and output directory");
    const fs::path out=argv[4];fs::create_directories(out);
    const auto local=out/"editable-copy.txt";
    writeDraft(local,0,0);
    NativeTrackPreview baseline,raised;
    const auto stock=startNativeRace(argv[1],0);
    const auto copy=buildLittleRampDraft(argv[1],readLittleRampDraft(local),&baseline);
    const auto draft=buildLittleRampDraft(argv[1],readLittleRampDraft(argv[2]),&raised);
    std::ofstream(out/"draft-entry.bin",std::ios::binary).write(reinterpret_cast<const char*>(draft.memory->data()),draft.memory->size());
    check(*stock.memory==*copy.memory&&stock.payload==copy.payload&&stock.payload==draft.payload,
          "Draft changed stock startup or source assets");
    const auto inputs=scr::state::replay::loadInputs(argv[3]);
    // Match the original Practice menu framing, including the bend in column A.
    const auto menu=startNativeGame(argv[1]);
    initializeNativePlayerConfiguration(*menu.memory);
    scr::initializeNativeTrack(*menu.memory,0);
    NativeTrackPreview overview;
    overview.load(*menu.memory);
    check(baseline.pixels()==overview.pixels(),"Draft preview differs from the Little Ramp menu overview");
    check(baseline.pixels()!=raised.pixels(),"Raised crest was absent from the track preview");
    savePreview(out/"stock.ppm",baseline);savePreview(out/"raised.ppm",raised);
    drive(stock,copy,draft,inputs,out);
    recovery(draft,inputs,out/"recovery.csv");
    straights(argv[1],stock,inputs,out,baseline);
    graphOrientation(argv[1]);
    freeform(argv[1],stock,inputs,out);
    tallHills(argv[1],inputs,out);
    terrainTools(argv[1],inputs,out);
    preciseGradients(argv[1],out);
    longClimbVisibility(argv[1],out);
    bottomLeftBend(argv[1],stock,inputs,out);
    bottomRightBend(argv[1],stock,inputs,out);
    fullRoad(argv[1],inputs,out);
    cornerLayouts(argv[1],inputs,out);
    automaticBanks(argv[1]);
    buildRoads(argv[1],inputs,out);
    reshapeRoad(argv[1],out);
    sectionStarts(argv[1]);
    localRoadEdits(argv[1],out);
    drawnBend(argv[1]);
    writeDraft(local,2,1);
    NativeTrackPreview landing;
    const auto revised=buildLittleRampDraft(argv[1],readLittleRampDraft(local),&landing);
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
    check(landing.pixels()!=raised.pixels(),"Reopened landing edit did not reach the preview");
    writeDraft(local,5,0);
    bool rejected=false;try{(void)loadLittleRampDraft(argv[1],local);}catch(const std::runtime_error&){rejected=true;}
    check(rejected,"Out-of-range draft was accepted");
    return 0;
}catch(const std::exception& failure){std::cerr<<failure.what()<<'\n';return 1;}
