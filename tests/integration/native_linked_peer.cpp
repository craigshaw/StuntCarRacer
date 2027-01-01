// One native game process. Only this driver's script and the local asset
// import exist in its working directory. Get the other input either from
// the reference pipe relay or directly over a paired LAN session.
#include "assets/native_startup.h"
#include "persistence/player_data_layout.h"
#include "platform/windows/player_data_ownership.h"
#include "race/presented_linked_race.h"
#include "session/lan_race.h"
#include <fstream>
#include <iostream>
#include <process.h>

int main(int argc,char** argv)try{
    using namespace scr::runtime;
    if(argc!=3&&argc!=4)throw std::invalid_argument("Expected local seat, track and optional TCP port");
    const unsigned local=std::stoul(argv[1]),track=std::stoul(argv[2]);
    if(local>1||track>=8)throw std::invalid_argument("Invalid seat or track");
    const auto data=playerDataLayout(std::filesystem::current_path());
    PlayerDataOwnership lock(data.root);
    if(!lock.acquired())throw std::runtime_error("Peer data root already in use");
    const auto game=startNativeGame(data.pack);
    std::ifstream script(data.root/"controls.txt");
    if(!script)throw std::runtime_error("Missing local driver inputs");
    std::optional<LanSession> lan;
    LinkedFixture fixture{track};
    if(argc==4){
        constexpr auto preset=DriveControlPreset::Original;
        const auto port=std::stoul(argv[3]);
        if(port>65535||(!port&&local))throw std::invalid_argument("Invalid test port");
        if(local)lan.emplace(LanSession::join("127.0.0.1",std::uint16_t(port),*game.memory,preset));
        else{
            LanHost host("127.0.0.1",std::uint16_t(port));
            std::cout<<"listening "<<host.port()<<std::endl;
            lan.emplace(host.accept(*game.memory,preset));
        }
        lan->beginSetup(*game.memory,local?"Guest":"Host");
        while(!lan->setup().started()){
            const auto& setup=lan->setup();
            auto command=LanCommand::idle;
            if(setup.reviewing())command=LanCommand::ready;
            else if(!local){
                const bool change=setup.menu().page()==MultiplayerMenu::Page::SingleRace&&
                                  setup.menu().fixture().track!=track;
                command=change?LanCommand::right:LanCommand::select;
            }
            if(!lan->stepSetup(*game.memory,command))throw std::runtime_error("Setup cancelled");
        }
        fixture=lan->confirmedFixture();
    }
#ifdef _DEBUG
    constexpr auto build="Debug";
#else
    constexpr auto build="Release";
#endif
    std::cout<<"ready "<<_getpid()<<' '<<local<<' '<<build;
    if(lan)std::cout<<' '<<lan->id();
    std::cout<<std::endl;
    const auto play=[&]{
        std::optional<PresentedLinkedRace> baseline;
        std::optional<LanRace> live;
        if(lan){
            live.emplace(game,*lan);
            std::cout<<"fixture "<<lan->setup().revision()<<std::endl;
        }else baseline.emplace(*game.memory,game.payload,fixture,local);
        const auto& race=lan?live->race():baseline->race();
        std::vector<std::uint32_t> pixels;
        unsigned contacts=0,draws=0;
        for(;;){
            const auto n=race.exchanges();
            unsigned index=0,mask=0;
            if(!race.result()&&(!(script>>index>>mask)||index!=n||mask>31))
                throw std::runtime_error("Missing or invalid local input at "+std::to_string(n));
            const auto digest=race.digest(*game.memory);
            std::cout<<n<<' '<<(race.result()?-1:int(mask))<<' '<<digest.match;
            for(unsigned i=0;i<2;++i)std::cout<<' '<<digest.memory[i]<<' '<<digest.driver[i];
            std::cout<<std::endl;
            if(race.result())break;
            if(lan){
                if(!live->advance(*lan,{mask}))throw std::runtime_error("Unexpected stall");
            }else{
                unsigned remote=0;
                if(!(std::cin>>index>>remote)||index!=n||remote>31)
                    throw std::runtime_error("Missing or invalid remote input at "+std::to_string(n));
                std::array<LinkedInput,2> pair{};
                pair[local].mask=mask;
                pair[1-local].mask=remote;
                if(!baseline->step(pair))throw std::runtime_error("Unexpected stopped race");
            }
            if(race.exchanges()!=n+1)throw std::runtime_error("Unexpected exchange schedule");
            contacts+=race.seat(0).state.ram[0x1bb46]||race.seat(1).state.ram[0x1bb46];
            // Deliberately different local views, interpolation, and draw counts.
            // Rendering happens before computing the next shared digest.
            if(!local||n%3){
                const auto view=!local?NativeView::Original:(n/80%2?NativeView::Ultrawide:NativeView::Widescreen);
                if(lan){
                    if(!live->draw(pixels,local!=0,view,0.375))throw std::runtime_error("Unconfirmed view");
                }else pixels=baseline->render(local,local?0.375:1.,local!=0,view,local!=0);
                if(pixels.size()!=viewWidth(view)*200)throw std::runtime_error("Invalid local race frame");
                ++draws;
            }
        }
        unsigned extra=0;
        if(script>>extra)throw std::runtime_error("Race ended before the local script");
        if(lan&&!lan->results())throw std::runtime_error("Score was not confirmed");
        const auto& r=lan?lan->results()->score:*race.result();
        std::cout<<"result "<<unsigned(r.exit)<<' '<<unsigned(r.outcome)<<' '<<unsigned(r.winnerId)<<' '
                 <<unsigned(r.fastestId)<<' '<<r.points[0]<<' '<<r.points[1]<<' '<<contacts;
        for(unsigned i=0;i<2;++i)std::cout<<' '<<race.seat(i).state.restarts<<' '<<race.seat(i).updates;
        std::cout<<' '<<draws<<std::endl;
    };
    play();
    if(lan){
        const auto revision=lan->setup().revision();
        lan->stepResults(local?LanVote::idle:LanVote::rematch);
        if(!lan->results()||!lan->results()->votes[0])throw std::runtime_error("One vote started a rematch");
        lan->stepResults(local?LanVote::rematch:LanVote::withdraw);
        if(!lan->results()||lan->results()->votes[0])throw std::runtime_error("Failed to withdraw vote");
        lan->stepResults(local?LanVote::idle:LanVote::rematch);
        const auto first=lan->setup().totals();
        if(lan->results()||lan->setup().revision()!=revision+1||lan->setup().started()||lan->setup().reviewing()||
           !lan->stepSetup(*game.memory,local?LanCommand::idle:LanCommand::select)||
           !lan->stepSetup(*game.memory,LanCommand::ready))throw std::runtime_error("Rematch did not reset");
        script.clear();script.seekg(0);
        play();
        for(unsigned i=0;i<2;++i)
            if(lan->setup().totals()[i]!=first[i]*2)throw std::runtime_error("Rematch points did not accumulate");
        lan->stepResults(local?LanVote::rematch:LanVote::edit);
        if(lan->results()||lan->setup().started()||lan->setup().ready(0)||lan->setup().ready(1))
            throw std::runtime_error("Change setup did not reset agreement");
    }
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
