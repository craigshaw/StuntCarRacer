#include "session/lan_race.h"
#include <algorithm>

namespace scr::runtime {
using Clock=std::chrono::steady_clock;

LanRace::LanRace(const NativeStartupData& game,const LanSession& session)
    :fresh_(*game.memory),session_(session.id()),revision_(session.setup().revision()),local_(session.seat()),
     pair_(fresh_,game.payload,session.confirmedFixture(),local_){}

bool LanRace::advance(LanSession& session,LanDrive drive,LanFrameTimes times){
    if(session.id()!=session_||session.seat()!=local_||session.setup().revision()!=revision_)
        throw std::logic_error("Wrong LAN race");
    const auto inputs=session.exchangeInput(race().exchanges(),drive);
    linkPause_=inputs[0].stall||inputs[1].stall;
    if(linkPause_||inputs[0].hold||inputs[1].hold)return false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        drawable_=false;
        const auto input=[](LanDrive d){return LinkedInput{d.mask,false,d.retire};};
        if(!pair_.step({input(inputs[0]),input(inputs[1])}))throw std::logic_error("Unexpected stopped race");
    }
    session.confirmExchange(race(),fresh_);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        committed_=Clock::now();
        frameTimes_=times;
        drawable_=true;
    }
    return true;
}
GameAudioSeed LanRace::audioSeed()const{return pair_.scene(local_).audioSeed();}
GameAudioFrame LanRace::audioFrame()const{
    std::lock_guard<std::mutex> lock(mutex_);
    return pair_.scene(local_).frames().back().audio;
}
bool LanRace::draw(std::vector<std::uint32_t>& pixels,bool smooth,NativeView view,double fraction,LanFrameTimes* times,bool translucent){
    std::lock_guard<std::mutex> lock(mutex_);
    if(!drawable_)return false;
    if(fraction<0)fraction=std::clamp(std::chrono::duration<double>(Clock::now()-committed_).count()/gameplayTickSeconds,0.,1.);
    pixels=pair_.render(local_,smooth?fraction:1.,smooth,view,translucent&&view!=NativeView::Original);
    if(times)*times=frameTimes_;
    return true;
}

NativeMenuImage LanResults::image(const NativeMemory& fresh,const LanSetup& setup,unsigned local)const{
    const unsigned winner=(score.outcome>>7)&1,fastest=(score.outcome>>6)&1;
    const auto driver=[&](unsigned i){
        return setup.name(i)+"   "+std::to_string(setup.totals()[i])+"  +"+std::to_string(score.points[i]);
    };
    const auto detail=score.exit==RaceTransitionAction::quit?setup.name(1-winner)+" retired":
        "Fastest lap   "+setup.name(fastest);
    const auto status=[](bool yes){return yes?"Yes":"Waiting";};
    const auto votesLine=std::string("P1 ")+status(votes[0])+"    P2 "+status(votes[1]);
    return makeNativeChoiceImage(fresh,setup.name(winner)+" wins",
        {driver(0),driver(1),votes[local]?"Withdraw rematch vote":"Vote for rematch"},2,
        "Total points   + this race\n"+detail+"\n"+votesLine+"\nEnter to vote   Esc to leave"+
        (local?"":"\nBackspace to change setup"),"",votes[local]);
}
} // namespace scr::runtime
