#include "session/lan_player.h"
#include "session/native_game_session.h"
#include <algorithm>
#include <atomic>
#include <charconv>
#include <thread>

namespace scr::runtime {
namespace {
using namespace std::chrono_literals;
using Clock=LanPacing::Clock;
constexpr std::uint16_t port=28600;
struct Cancelled {};
// Native choice screens have 31 characters per line. Preserve the
// exchange number and the first differing checksum in drift reports.
std::string noticeLines(std::string text){
    for(std::size_t start=0;text.size()-start>31;){
        const auto space=text.rfind(' ',start+31);
        if(space==std::string::npos||space<start)break;
        text[space]='\n';
        start=space+1;
    }
    return text;
}
bool validAddress(const std::string& text){
    const auto* first=text.data();
    const auto* end=first+text.size();
    for(unsigned i=0;i<4;++i){
        unsigned n{};
        const auto parsed=std::from_chars(first,end,n);
        if(parsed.ec!=std::errc{}||n>255||(!i&&(!n||n>=224))||(first[0]=='0'&&parsed.ptr-first>1))return false;
        if(i==3)return parsed.ptr==end;
        if(parsed.ptr==end||*parsed.ptr!='.')return false;
        first=parsed.ptr+1;
    }
    return false;
}
void move(unsigned& choice,unsigned count,NativeMenuInput pulse){
    if((pulse.controls&1)&&choice)--choice;
    if((pulse.controls&2)&&choice<count)++choice;
    for(unsigned n=0;n<=count;++n)if(pulse.numberedKeys&(1u<<n))choice=n;
}
void cycle(unsigned& index,std::size_t count,unsigned controls){
    if(count<2)return;
    if(controls&4)index=index?index-1:unsigned(count)-1;
    if(controls&8)index=(index+1)%unsigned(count);
}
}
struct LanPlayer::Search {
    std::atomic_bool stop{},done{};
    LanSocket::Hosts found;
    bool failed{};
    std::thread worker;
    explicit Search(std::string address):worker([this,address]{
        try{found=LanHost::find(address,[this]{if(stop)throw Cancelled{};});}
        catch(const Cancelled&){}
        catch(const std::exception&){failed=true;}
        done=true;
    }){}
    ~Search(){stop=true;worker.join();}
};

struct LanPlayer::Connection {
    const NativeStartupData& game;
    const bool host;
    const std::string ip,name;
    const std::uint16_t service;
    const DriveControlPreset initial;
    const bool advertise;
    std::atomic_bool stop{},done{};
    std::mutex mutex;
    View latest;
    bool paired{},listening{},directOnly{},blocked{},recover{},retire{};
    std::string error,detail;
    LanCommand command{};
    LanVote vote{};
    std::uint32_t revision{};
    DriveInputLatch drive;
    std::vector<GameAudioFrame> audio;
    Clock::time_point started{};
    std::thread worker;

    Connection(const NativeStartupData& data,bool hosting,const std::string& address,std::uint16_t number,
               const std::string& driver,DriveControlPreset preset,bool announce)
        :game(data),host(hosting),ip(address),name(driver),service(number),initial(preset),advertise(announce),
         worker([this]{run();}){}
    ~Connection(){stop=true;worker.join();}
    void clear(){
        drive.clear();
        retire=false;
        command=LanCommand::idle;
        vote=LanVote::idle;
    }
    void check()const{if(stop)throw Cancelled{};}
    void waiting(){
        check();
        if(Clock::now()-started<LanPacing::stall)return;
        std::lock_guard<std::mutex> lock(mutex);
        latest.waiting=true;
        clear();
    }
    LanSession pair(){
        const auto cancel=[this]{check();};
        if(!host)return LanSession::join(ip,service,*game.memory,initial,cancel);
        LanHost server(ip,service);
        bool unavailable=false;
        if(advertise){
            try{server.advertise();}
            catch(const std::runtime_error&){unavailable=true;}
        }
        {
            std::lock_guard<std::mutex> lock(mutex);
            listening=true;
            directOnly=!advertise||unavailable;
        }
        return server.accept(*game.memory,initial,120s,cancel);
    }
    void publish(const LanSession& session,std::shared_ptr<LanRace> race={}){
        auto seed=race?std::make_shared<GameAudioSeed>(race->audioSeed()):nullptr;
        std::lock_guard<std::mutex> lock(mutex);
        if(latest.race!=race||latest.setup.revision()!=session.setup().revision()){
            clear();
            audio.clear();
            recover=false;
        }
        latest={session.setup(),std::move(race),std::move(seed),session.results()};
        paired=true;
    }
    void play(LanSession& session){
        started=Clock::now();
        auto race=std::make_shared<LanRace>(game,session);
        race->advance(session,{});
        race->advance(session,{});
        const auto preset=session.confirmedFixture().drivers[session.seat()].preset;
        LanPacing pace{Clock::now()+LanPacing::tick};
        pace.pending=Clock::now()-started>=LanPacing::stall;
        publish(session,race);
        while(!session.results()){
            std::this_thread::sleep_until(pace.due);
            if(stop)return;
            LanDrive input;
            started=Clock::now();
            {
                std::lock_guard<std::mutex> lock(mutex);
                input={drive.consume(preset),retire,blocked||recover,pace.requestPause(started)};
                retire=false;
            }
            const bool advanced=race->advance(session,input);
            pace.complete(Clock::now());
            auto frame=advanced?race->audioFrame():GameAudioFrame{};
            std::lock_guard<std::mutex> lock(mutex);
            latest.waiting=pace.pending;
            latest.paused=!advanced;
            if(race->linkPause())recover=true;
            if(!advanced||pace.pending)clear();
            if(advanced&&audio.size()<8)audio.push_back(std::move(frame));
        }
        publish(session);
    }
    void connected(LanSession& session){
        session.beginSetup(*game.memory,name);
        session.onWait([this]{waiting();});
        publish(session);
        while(!stop){
            LanCommand action{};
            LanVote choice{};
            {
                std::lock_guard<std::mutex> lock(mutex);
                if(revision==session.setup().revision()){
                    if(session.setup().allows(session.seat(),command))action=command;
                    choice=vote;
                }
                command=LanCommand::idle;
                vote=LanVote::idle;
            }
            started=Clock::now();
            if(session.results())session.stepResults(choice);
            else if(!session.stepSetup(*game.memory,action))return;
            if(session.setup().started()&&!session.results())play(session);
            else publish(session);
            std::this_thread::sleep_for(33ms);
        }
        session.leave();
    }
    void run(){
        try{
            auto session=pair();
            connected(session);
        }catch(const Cancelled&){}
        catch(const LanDeparture&){error="Peer left";}
        catch(const LanDisagreement& ex){
            error=paired?"Out of sync":"Incompatible game";
            detail=ex.what();
            const auto colon=detail.find(": ");
            if(colon!=std::string::npos)detail.erase(0,colon+2);
        }catch(const std::exception& ex){
            if(paired)error="Connection lost";
            else if(host)error=listening?"Could not pair":"Cannot host here";
            else error="Cannot join game";
            if(std::string(ex.what())=="LAN deadline expired")detail="Connection timed out";
            else if(!paired)detail=host?"Check IP and TCP port 28600":"Check host IP and firewall";
        }
        done=true;
    }
};

LanPlayer::LanPlayer(const std::vector<std::uint8_t>& payload,std::vector<std::string> profiles)
    :game_{freshGameMemory(payload),payload},driver_(std::move(profiles)),interfaces_(LanSocket::localAddresses()){}
LanPlayer::~LanPlayer()=default;
bool LanPlayer::disconnected()const noexcept{return link_&&link_->done;}
void LanPlayer::show(Page page,unsigned choice){
    page_=page;
    choice_=choice;
    detail_.clear();
}
void LanPlayer::browse(){
    show(Page::Join);
    hostIndex_=0;
    hosts_.clear();
    search_.reset();
    search_=std::make_unique<Search>(address());
}
void LanPlayer::connect(bool host,const std::string& ip,std::uint16_t number,DriveControlPreset preset){
    search_.reset();
    seat_=host?0:1;
    endpoint_=ip;
    const auto driver=name_.empty()?(host?"Player 1":"Player 2"):name_;
    link_=std::make_unique<Connection>(game_,host,ip,number,driver,preset,advertise_);
    show(Page::Connecting);
}
void LanPlayer::cancel(){
    link_->stop=true;
    show(Page::Leaving);
}
void LanPlayer::suspend(){
    if(!link_)return;
    std::lock_guard<std::mutex> lock(link_->mutex);
    link_->blocked=true;
    link_->clear();
}
void LanPlayer::release(){
    if(!link_)return;
    std::lock_guard<std::mutex> lock(link_->mutex);
    link_->clear();
}
std::string LanPlayer::status()const{
    switch(page_){
    case Page::Lobby:return "Host or join";
    case Page::Host:return "Host Game";
    case Page::Join:return "Join Game";
    case Page::Name:return "Driver name";
    case Page::Address:return "Host IP address";
    case Page::Connecting:return seat_?"Joining":"Hosting";
    case Page::Setup:
        if(shown_.waiting)return "Waiting for connection";
        if(shown_.setup.reviewing())return shown_.setup.ready(seat_)?"Ready":"Review single race";
        return shown_.setup.menu().page()==MultiplayerMenu::Page::Gameplay?"Gameplay":"Single Race";
    case Page::Results:return shown_.waiting?"Waiting for connection":"Results";
    case Page::Notice:return notice_;
    case Page::Leaving:return "Leaving";
    case Page::Race:break;
    }
    if(shown_.waiting)return "Waiting for connection";
    if(shown_.paused)return "Waiting for other driver";
    return seat_?"P2 Guest":"P1 Host";
}
NativeMenuRenderState LanPlayer::menuState()const{
    NativeMenuRenderState state;
    state.selected=choice_;
    switch(page_){
    case Page::Lobby:case Page::Host:break;
    case Page::Join:state.count=hosts_.empty()?2:3;break;
    case Page::Setup:
        if(!shown_.setup.reviewing())return shown_.setup.menu().state();
        state.selected=2+seat_;state.confirmed=shown_.setup.ready(seat_);break;
    case Page::Results:state.count=2;state.selected=2;break;
    default:state.count=0;break;
    }
    return state;
}
NativeMenuImage LanPlayer::image(const NativeMemory& m)const{
    if(shown_.waiting&&(page_==Page::Setup||page_==Page::Results))
        return makeNativeChoiceImage(m,"Computer Link",{"Waiting for connection"},0,"Esc or B to leave");
    const std::string network=address()=="127.0.0.1"?"This PC   127.0.0.1":"Local IP   "+address();
    const std::string arrows=interfaces_.size()>1?"\nLeft / Right changes network":"";
    switch(page_){
    case Page::Lobby:
        return makeNativeChoiceImage(m,"Computer Link",{"Host Game","Join Game","Driver   "+(name_.empty()?"Auto":name_),"Back"},
            choice_,choice_==2?"Choose a profile or type a name\nAuto uses Player 1 or Player 2":
                network+arrows+"\nUse a trusted LAN");
    case Page::Host:
        return makeNativeChoiceImage(m,"Host Game",{"Start Hosting",std::string("Advertise   ")+(advertise_?"On":"Off"),
            "IP   "+address(),"Back"},choice_,"TCP port 28600\nLeft / Right changes options\nShare the IP with player 2");
    case Page::Join:{
        std::vector<std::string> rows;
        std::string info=detail_;
        if(!hosts_.empty()){
            const auto& host=hosts_[hostIndex_];
            rows.push_back("Join "+host.first+(host.second==port?"":" "+std::to_string(host.second)));
            info=hosts_.size()>1?"Left / Right changes host":"Game found";
        }else if(search_)info="Searching for games...";
        rows.insert(rows.end(),{"Enter IP Address","Search Again","Back"});
        return makeNativeChoiceImage(m,"Join Game",rows,choice_,info+"\n"+network);
    }
    case Page::Name:return driver_.image(m,"Driver name");
    case Page::Address:{
        return makeNativeChoiceImage(m,"Host IP address",{text_+"_" },0,
            (detail_.empty()?"Enter IPv4 address":detail_)+
            "\nBackspace to delete\nEnter accepts   Esc cancels");
    }
    case Page::Connecting:
        return makeNativeChoiceImage(m,seat_?"Joining game":"Hosting game",{"Cancel"},0,
            detail_+"\n"+endpoint_+"\nEsc or B to cancel");
    case Page::Setup:return shown_.setup.image(m,seat_);
    case Page::Results:return shown_.results->image(m,shown_.setup,seat_);
    case Page::Leaving:return makeNativeChoiceImage(m,"Computer Link",{"Leaving game"},0);
    case Page::Notice:return makeNativeChoiceImage(m,notice_,{"Back to Computer Link"},0,detail_);
    default:throw std::logic_error("Expected LAN menu");
    }
}
void LanPlayer::render(std::vector<std::uint32_t>& pixels,bool smooth,NativeView view,bool translucent){
    shown_.race->draw(pixels,smooth,view,paused()?1.:-1.,nullptr,translucent);
    if(!paused()||pixels.empty())return;
    // Keep the last agreed cockpit behind a centred notice in fullscreen too.
    const auto text=status();
    NativeMenuImage mask{};
    NativeMenuTextCursor cursor{0,1};
    for(auto c:text)drawNativeMenuCharacter(*game_.memory,mask,cursor,c);
    const auto width=unsigned(pixels.size()/200);
    const auto span=unsigned(text.size()*7+1);
    for(unsigned y=0;y<14;++y)for(unsigned x=0;x<span+12;++x){
        const bool ink=y>=3&&y<11&&x>=6&&x<span+6&&mask.indices[(y-3)*320+x-6];
        pixels[(y+68)*width+(width-span-12)/2+x]=ink?0xffffff:0;
    }
}
bool LanPlayer::poll(const NativeGameInput& held,NativeMenuInput pulse,NativeGameUpdate& result){
    if(link_->done){
        const bool exit=page_==Page::Leaving||link_->error.empty();
        result.raceExited=racing();
        notice_=link_->error;
        const auto reason=noticeLines(link_->detail);
        const bool confirmed=link_->latest.results.has_value();
        const bool unfinished=racing();
        shown_={};
        link_.reset();
        show(exit?Page::Lobby:Page::Notice,exit?seat_:0);
        detail_=reason;
        if(confirmed)detail_+="\nRace already confirmed\nRematch unavailable";
        else if(unfinished)detail_+="\nRace abandoned\nNo points awarded";
        return true;
    }
    if(page_==Page::Leaving)return true;
    if(held.leaveRace||(!racing()&&pulse.back)){
        result.raceExited=racing();
        cancel();
        return true;
    }
    auto& link=*link_;
    std::lock_guard<std::mutex> lock(link.mutex);
    link.blocked=false;
    if(!link.paired){
        detail_=link.listening?(link.directOnly?"Waiting   Direct IP only":"Waiting for player 2"):
                                 (seat_?"Checking host...":"Opening connection...");
        if(pulse.controls&16)cancel();
        return true;
    }
    const auto previous=page_;
    const auto revision=shown_.setup.revision();
    const auto oldRace=shown_.race;
    shown_=link.latest;
    const auto next=shown_.race?Page::Race:shown_.results?Page::Results:Page::Setup;
    if(page_!=next)show(next);
    result.raceExited=oldRace&&!shown_.race;
    if(shown_.race&&oldRace!=shown_.race){
        result.raceStarted=true;
        result.lanSeed=shown_.seed;
    }
    const bool toggle=held.lanPreset&&!toggleHeld_,edit=held.lanEdit&&!editHeld_,retire=held.quit&&!retireHeld_;
    toggleHeld_=held.lanPreset;editHeld_=held.lanEdit;retireHeld_=held.quit;
    if(racing()){
        result.audio.swap(link.audio);
        if(link.recover){
            link.recover=false;
            link.blocked=true;
            result.lanPause=true;
        }else if(!shown_.waiting&&!result.raceStarted){
            link.drive.sample(held.driveControls);
            if(retire&&!paused())link.retire=true;
        }
        return true;
    }
    if(previous!=page_||revision!=shown_.setup.revision()||shown_.waiting)return true;
    link.revision=revision;
    if(shown_.results){
        if(edit&&!seat_)link.vote=LanVote::edit;
        else if(pulse.controls&16)link.vote=shown_.results->votes[seat_]?LanVote::withdraw:LanVote::rematch;
        return true;
    }
    auto command=LanCommand::idle;
    if(edit)command=LanCommand::back;
    else if(toggle||(shown_.setup.reviewing()&&(pulse.controls&12)))command=LanCommand::preset;
    else if(pulse.controls&16)command=shown_.setup.reviewing()?
        (shown_.setup.ready(seat_)?LanCommand::withdraw:LanCommand::ready):LanCommand::select;
    else if(pulse.controls&1)command=LanCommand::up;
    else if(pulse.controls&2)command=LanCommand::down;
    else if(pulse.controls&4)command=LanCommand::left;
    else if(pulse.controls&8)command=LanCommand::right;
    // Only the first action against an agreed screen can be applied.
    // A quick confirm must not overwrite a pending change to the fixture.
    if(link.command==LanCommand::idle&&shown_.setup.allows(seat_,command))link.command=command;
    return true;
}
bool LanPlayer::update(const NativeGameInput& held,NativeMenuInput pulse,NativeGameUpdate& result){
    if(link_)return poll(held,pulse,result);
    if(pulse.back){
        if(page_==Page::Lobby)return false;
        search_.reset();
        if(page_==Page::Address)browse();
        else show(Page::Lobby,page_==Page::Name?2:page_==Page::Join?1:0);
        return true;
    }
    const bool confirm=pulse.controls&16;
    if(page_==Page::Name){
        if(driver_.update(pulse,held.textChar,name_))show(Page::Lobby,2);
        return true;
    }
    if(page_==Page::Address){
        const char c=held.textChar;
        if(c){
            detail_.clear();
            if(c==8){if(!text_.empty())text_.pop_back();fresh_=false;}
            else if((c>='0'&&c<='9')||c=='.'){
                if(fresh_)text_.clear();
                fresh_=false;
                if(text_.size()<15)text_+=c;
            }
        }
        if(confirm){
            if(!validAddress(text_))detail_="Invalid IPv4 address";
            else{ip_=text_;connect(false,ip_,port,held.drivePreset);}
        }
        return true;
    }
    if(search_&&search_->done){
        hosts_.assign(search_->found.begin(),search_->found.end());
        detail_=search_->failed?"Use direct IP to join":"No games found";
        search_.reset();
        // A late discovery must never redirect an in-flight confirmation.
        if(!hosts_.empty()&&(choice_||confirm))++choice_;
    }
    move(choice_,menuState().count,pulse);
    switch(page_){
    case Page::Lobby:
        if(choice_<2)cycle(adapter_,interfaces_.size(),pulse.controls);
        if(confirm){
            if(!choice_)show(Page::Host);
            else if(choice_==1)browse();
            else if(choice_==2){driver_.open(name_);show(Page::Name);}
            else return false;
        }
        break;
    case Page::Host:
        if(choice_==1&&(pulse.controls&28))advertise_=!advertise_;
        if(choice_==2)cycle(adapter_,interfaces_.size(),confirm?8:pulse.controls);
        if(confirm&&!choice_)connect(true,address(),port,held.drivePreset);
        if(confirm&&choice_==3)show(Page::Lobby);
        break;
    case Page::Join:
        if(!choice_)cycle(hostIndex_,hosts_.size(),pulse.controls);
        if(confirm){
            if(!choice_&&!hosts_.empty())connect(false,hosts_[hostIndex_].first,hosts_[hostIndex_].second,held.drivePreset);
            else if(choice_==unsigned(!hosts_.empty())){search_.reset();text_=ip_;fresh_=true;show(Page::Address);}
            else if(choice_==1+unsigned(!hosts_.empty()))browse();
            else{search_.reset();show(Page::Lobby,1);}
        }
        break;
    case Page::Notice:if(confirm)show(Page::Lobby,seat_);break;
    default:break;
    }
    return true;
}
} // namespace scr::runtime
