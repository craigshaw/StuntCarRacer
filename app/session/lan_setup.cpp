#include "session/lan_setup.h"
#include "state/native_checkpoint_io.h"

namespace scr::runtime {
using Command=LanCommand;
using Page=MultiplayerMenu::Page;

bool LanSetup::validName(const std::string& name){
    return !name.empty()&&name.size()<=12&&name.front()!=' '&&name.back()!=' '&&
        name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 -")==std::string::npos;
}
bool LanSetup::allows(unsigned seat,Command command)const{
    if(started_||seat>1)return false;
    switch(command){
    case Command::idle:return true;
    case Command::preset:return menu_.page()==Page::SingleRace;
    case Command::ready:case Command::withdraw:return reviewing();
    case Command::back:return seat==0;
    case Command::up:case Command::down:case Command::left:case Command::right:case Command::select:
        return seat==0&&!reviewing();
    }
    return false;
}
bool LanSetup::apply(const NativeMemory& fresh,const std::array<Command,2>& actions){
    ++round_;
    const auto page=menu_.page();
    const auto row=menu_.state().selected;
    const auto track=menu_.fixture().track;
    const bool league=menu_.fixture().superLeague;
    bool review=reviewing(),edited=false;
    if(review){
        if(actions[0]==Command::back)review=false;
    }else{
        NativeMenuInput input{};
        switch(actions[0]){
        case Command::up:input.controls=1;break;
        case Command::down:input.controls=2;break;
        case Command::left:input.controls=4;break;
        case Command::right:input.controls=8;break;
        case Command::select:input.controls=16;break;
        case Command::back:input.back=true;break;
        default:break;
        }
        const auto action=menu_.update(input,menu_.fixture().drivers[0].preset);
        if(action==MultiplayerMenu::Action::Back)return false;
        review=action==MultiplayerMenu::Action::StartRace;
    }
    for(unsigned i=0;i<2;++i)if(actions[i]==Command::preset){
        menu_.togglePreset(i);
        edited=true;
    }
    // Edits take priority over a simultaneous Ready for the previous settings.
    if(edited||page!=menu_.page()||row!=menu_.state().selected||track!=menu_.fixture().track||
       league!=menu_.fixture().superLeague||review!=reviewing()){
        ++revision_;
        ready_.fill(false);
        grid_.reset();
        if(review)grid_=LinkedRace(fresh,menu_.fixture()).digest(fresh);
    }else if(review){
        for(unsigned i=0;i<2;++i){
            if(actions[i]==Command::ready)ready_[i]=true;
            if(actions[i]==Command::withdraw)ready_[i]=false;
        }
    }
    return true;
}
std::vector<std::uint8_t> LanSetup::snapshot()const{
    state::checkpoint::Writer w;
    w.u32(round_);w.u32(revision_);w.u32(unsigned(menu_.page()));w.u32(menu_.state().selected);
    w.u32(reviewing());w.u32(unsigned(ready_[0])|(unsigned(ready_[1])<<1));
    const auto& fixture=menu_.fixture();
    w.u32(fixture.track);w.u32(fixture.superLeague);
    for(unsigned i=0;i<2;++i){
        const auto& d=fixture.drivers[i];
        w.u32(unsigned(d.preset));w.u32(d.damageRemaining);w.u32(d.savedSeed.value_or(seed_));
        for(unsigned n=0;n<12;++n)w.data.push_back(n<names_[i].size()?std::uint8_t(names_[i][n]):0);
    }
    const auto digest=grid_.value_or(LinkedDigest{});
    w.u64(digest.match);
    for(unsigned i=0;i<2;++i){w.u64(digest.memory[i]);w.u64(digest.driver[i]);}
    return std::move(w.data);
}
NativeMenuImage LanSetup::image(const NativeMemory& m,unsigned local)const{
    if(!reviewing())return menu_.image(m);
    const auto& fixture=menu_.fixture();
    const auto track=m.begin()+0x1edaa+16*fixture.track;
    const auto driver=[&](unsigned i){
        const auto preset=fixture.drivers[i].preset==DriveControlPreset::Original?"Original":"Modern";
        return (i?"P2 ":"P1 ")+names_[i]+"  "+preset;
    };
    const auto status=[&](unsigned i){
        return std::string(i?"P2":"P1")+(ready_[i]?" Ready":" Waiting");
    };
    const auto help=started_?"Esc to close":ready_[local]?"Enter to withdraw":"Enter to get ready";
    const auto detail=status(0)+"    "+status(1)+"\n"+(local?"P2  ":"P1  ")+help;
    return makeNativeChoiceImage(m,started_?"Race confirmed":"Review single race",
        {"Track   "+std::string(track,track+15),fixture.superLeague?"League  Super":"League  Normal",
         driver(0),driver(1)},2+local,started_?detail:detail+"\nC changes your controls\n"+
         (local?"Esc to leave":"Backspace edit   Esc leave"),"",ready_[local]);
}
} // namespace scr::runtime
