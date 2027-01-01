#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include "session/lan_session.h"
#include "race/linked_race.h"
#include "state/native_checkpoint_io.h"
#include <algorithm>

namespace scr::runtime {
namespace {
using namespace std::chrono_literals;
using Clock=std::chrono::steady_clock;
using state::checkpoint::Bytes;
using state::checkpoint::Reader;
using state::checkpoint::Writer;
constexpr auto limit=5s;
constexpr std::uint32_t magic=0x4c524353; // SCRL in little-endian byte order
constexpr std::uint32_t protocol=5; // Confirm series totals and reopen track selection on rematch.
constexpr std::uint32_t rules=1;    // Simulation or scoring changes.
enum class Kind : std::uint32_t {hello=1,offer,confirm,accepted,reject,heartbeat,leave,input,
                                 driver,command,settings,start,startAck,ordered,stateCheck,
                                 result,resultAck,resultCommit,vote,votes,resultSeen};
constexpr unsigned helloSize=20,proofSize=8+2*40; // Two presets and two five-part digests.
unsigned bodySize(Kind type){
    switch(type){
    case Kind::hello:return helloSize;
    case Kind::offer:return helloSize+proofSize;
    case Kind::confirm:return proofSize;
    case Kind::reject:return 4;
    case Kind::driver:return 20;
    case Kind::input:case Kind::ordered:return 20;
    case Kind::command:case Kind::vote:case Kind::votes:return 16;
    case Kind::stateCheck:return 52;
    case Kind::result:case Kind::resultAck:case Kind::resultCommit:case Kind::resultSeen:return 56;
    case Kind::settings:return 120;
    case Kind::start:case Kind::startAck:return 12;
    case Kind::accepted:case Kind::heartbeat:case Kind::leave:return 0;
    }
    throw std::logic_error("Unknown local frame type");
}
enum class Reason : std::uint32_t {frame=1,version,ruleset,data,role,preset,grid,session,controls,simulation,
                                   driver,command,settings,start,drift,score,vote};
const char* message(Reason reason){
    switch(reason){
    case Reason::version:return "Incompatible LAN protocol";
    case Reason::ruleset:return "Incompatible race rules";
    case Reason::data:return "Incompatible game data";
    case Reason::role:return "Invalid peer role";
    case Reason::preset:return "Invalid control preset";
    case Reason::grid:return "Different initial race state";
    case Reason::simulation:return "Incompatible race simulation";
    case Reason::session:return "Invalid session ID";
    case Reason::controls:return "Invalid numbered input";
    case Reason::driver:return "Invalid driver name or seed";
    case Reason::command:return "Invalid or stale setup command";
    case Reason::settings:return "Different race settings or starting grid";
    case Reason::start:return "Unconfirmed race start";
    case Reason::drift:return "Race state differs";
    case Reason::score:return "Race result differs";
    case Reason::vote:return "Invalid or stale rematch vote";
    default:return "Invalid LAN frame";
    }
}
struct Mismatch : LanDisagreement {
    Reason reason;
    explicit Mismatch(Reason why,const std::string& detail={}):LanDisagreement(message(why)+detail),reason(why){}
};
std::uint64_t newSession(){
    std::uint64_t value{};
    if(BCryptGenRandom(nullptr,reinterpret_cast<PUCHAR>(&value),sizeof(value),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0||!value)
        throw std::runtime_error("Could not create LAN session ID");
    return value;
}
void sendFrame(LanSocket& peer,LanSocket::Deadline until,Kind kind,std::uint64_t id,const Bytes& body={}){
    if(body.size()!=bodySize(kind))throw std::logic_error("Incorrect local LAN payload size");
    Writer w;
    w.u32(magic);w.u32(protocol);w.u32(unsigned(kind));w.u32(unsigned(body.size()));w.u64(id);
    w.bytes(body.data(),body.size());
    peer.write(w.data.data(),w.data.size(),until);
}
struct Frame {
    std::uint64_t id;
    Bytes data;
    bool left{};
};
// The payload length must match this exact phase before any allocation.
// Only an offer may supply a new session ID.
Frame receive(LanSocket& peer,LanSocket::Deadline until,Kind expected,std::uint64_t id){
    Bytes header(24);
    peer.read(header.data(),header.size(),until);
    Reader r{header};
    if(r.u32()!=magic)throw Mismatch(Reason::frame);
    if(r.u32()!=protocol)throw Mismatch(Reason::version);
    const auto kind=Kind(r.u32());
    const auto length=r.u32();
    const auto session=r.u64();
    if(kind==Kind::reject&&length==bodySize(kind)&&session==id){
        Bytes body(length);
        peer.read(body.data(),body.size(),until);
        throw LanDisagreement(std::string("Peer refused connection: ")+message(Reason(Reader{body}.u32())));
    }
    if(expected==Kind::offer ? session==0 : session!=id)throw Mismatch(Reason::session);
    if((expected==Kind::heartbeat||expected==Kind::command)&&kind==Kind::leave&&!length)return {session,{},true};
    if(kind==Kind::leave&&!length)throw LanDeparture();
    if(kind!=expected||length!=bodySize(expected))throw Mismatch(Reason::frame);
    Frame frame{session,Bytes(length)};
    peer.read(frame.data.data(),length,until);
    return frame;
}
Writer hello(unsigned seat,DriveControlPreset preset,std::uint64_t data){
    Writer w;
    w.u32(seat);w.u32(rules);w.u64(data);w.u32(unsigned(preset));
    return w;
}
DriveControlPreset readHello(Reader& r,unsigned expected,std::uint64_t data){
    if(r.u32()!=expected)throw Mismatch(Reason::role);
    if(r.u32()!=rules)throw Mismatch(Reason::ruleset);
    if(r.u64()!=data)throw Mismatch(Reason::data);
    const auto preset=r.u32();
    if(preset>1)throw Mismatch(Reason::preset);
    return DriveControlPreset(preset);
}
void appendDigest(Writer& w,const LinkedDigest& digest){
    w.u64(digest.match);
    for(unsigned i=0;i<2;++i){w.u64(digest.memory[i]);w.u64(digest.driver[i]);}
}
// Reconstruct a disposable comparison grid, then drive through the release
// as in the paired 68000 grid test. No race state carries into actual play.
Bytes proof(const NativeMemory& fresh,const std::array<DriveControlPreset,2>& presets){
    LinkedFixture fixture;
    Writer w;
    for(unsigned i=0;i<2;++i){
        fixture.drivers[i].preset=presets[i];
        w.u32(unsigned(presets[i]));
    }
    LinkedRace race(fresh,fixture);
    appendDigest(w,race.digest(fresh));
    for(unsigned i=0;i<155;++i)
        if(!race.step({{{1},{2}}}))throw std::logic_error("Compatibility race ended early");
    appendDigest(w,race.digest(fresh));
    return std::move(w.data);
}
void verify(const Bytes& local,const Bytes& remote){
    // Both Offer and Confirm end with the same fixed-size proof.
    const auto start=remote.end()-proofSize;
    const auto first=std::mismatch(local.begin(),local.end(),start).first;
    if(first!=local.end())throw Mismatch(first<local.end()-40?Reason::grid:Reason::simulation);
}
void confirmStart(LanSocket& peer,LanSocket::Deadline until,std::uint64_t id,unsigned seat,
                  unsigned revision,const Bytes& settings){
    Writer start;
    start.u32(revision);
    start.u64(state::checkpoint::hash(settings.data(),settings.size()));
    if(!seat)sendFrame(peer,until,Kind::start,id,start.data);
    if(receive(peer,until,seat?Kind::start:Kind::startAck,id).data!=start.data)
        throw Mismatch(Reason::start);
    if(seat)sendFrame(peer,until,Kind::startAck,id,start.data);
}
void refuse(LanSocket& peer,LanSocket::Deadline until,std::uint64_t id,Reason reason){
    Writer rejection;
    rejection.u32(unsigned(reason));
    try{sendFrame(peer,until,Kind::reject,id,rejection.data);}catch(const std::runtime_error&){}
    peer.finish(std::min(until,Clock::now()+250ms));
}
} // namespace

LanHost::LanHost(const std::string& address,std::uint16_t port):listener_(LanSocket::listen(address,port)){}
void LanHost::advertise(){
    if(!listener_)throw std::logic_error("Host already paired");
    listener_->advertise(protocol);
}
LanSocket::Hosts LanHost::find(const std::string& address,const std::function<void()>& onWait){
    return LanSocket::find(address,protocol,Clock::now()+2s,onWait);
}
std::uint16_t LanHost::port()const{
    if(!listener_)throw std::logic_error("Host already paired");
    return listener_->port();
}
LanSession LanHost::accept(const NativeMemory& fresh,DriveControlPreset local,std::chrono::milliseconds wait,std::function<void()> onWait){
    if(!listener_)throw std::logic_error("Host already paired");
    LanSession session(listener_->accept(Clock::now()+wait,std::move(onWait)),0,fresh,local);
    listener_.reset();
    return session;
}
LanSession LanSession::join(const std::string& address,std::uint16_t port,const NativeMemory& fresh,
                            DriveControlPreset local,std::function<void()> onWait){
    return LanSession(LanSocket::connect(address,port,Clock::now()+limit,std::move(onWait)),1,fresh,local);
}
LanSession::LanSession(LanSocket::Ptr peer,unsigned seat,const NativeMemory& fresh,DriveControlPreset local)
    :peer_(std::move(peer)),seat_(seat){
    if(local!=DriveControlPreset::Original&&local!=DriveControlPreset::Modern)
        throw std::invalid_argument("Invalid local preset");
    const auto until=Clock::now()+limit;
    const auto data=linkedStartupIdentity(fresh);
    auto introduction=hello(seat_,local,data);
    presets_[seat_]=local;
    try {
        if(!seat_){
            const auto request=receive(*peer_,until,Kind::hello,0);
            Reader r{request.data};
            presets_[1]=readHello(r,1,data);
            id_=newSession();
            const auto start=proof(fresh,presets_);
            introduction.bytes(start.data(),start.size());
            sendFrame(*peer_,until,Kind::offer,id_,introduction.data);
            verify(start,receive(*peer_,until,Kind::confirm,id_).data);
            sendFrame(*peer_,until,Kind::accepted,id_);
        }else{
            sendFrame(*peer_,until,Kind::hello,0,introduction.data);
            const auto offer=receive(*peer_,until,Kind::offer,0);
            id_=offer.id;
            Reader r{offer.data};
            presets_[0]=readHello(r,0,data);
            const auto start=proof(fresh,presets_);
            verify(start,offer.data);
            sendFrame(*peer_,until,Kind::confirm,id_,start);
            receive(*peer_,until,Kind::accepted,id_);
        }
    }catch(const Mismatch& error){
        refuse(*peer_,until,id_,error.reason);
        throw;
    }
}
bool LanSession::heartbeat(){
    if(!peer_)return false;
    const auto until=Clock::now()+limit;
    auto peer=std::move(peer_);
    sendFrame(*peer,until,Kind::heartbeat,id_);
    if(receive(*peer,until,Kind::heartbeat,id_).left)return false;
    peer_=std::move(peer);
    return true;
}
void LanSession::leave(){
    if(!peer_)return;
    auto peer=std::move(peer_);
    sendFrame(*peer,Clock::now()+limit,Kind::leave,id_);
    peer->finish(Clock::now()+1s);
}
void LanSession::beginSetup(const NativeMemory& fresh,const std::string& name){
    if(!peer_||setup_)throw std::logic_error("Expected a new LAN session");
    if(!LanSetup::validName(name))throw std::invalid_argument("Invalid LAN driver name");
    const auto until=Clock::now()+limit;
    auto peer=std::move(peer_);
    try{
        LanSetup setup;
        setup.menu_.beginLan(presets_);
        setup.seed_=state::memory::readLong(fresh,0x636b8);
        setup.names_[seat_]=name;
        Writer w;
        w.u32(seat_);w.u32(setup.seed_);
        w.data.insert(w.data.end(),name.begin(),name.end());
        w.data.resize(bodySize(Kind::driver),0);
        sendFrame(*peer,until,Kind::driver,id_,w.data);
        const auto frame=receive(*peer,until,Kind::driver,id_);
        Reader r{frame.data};
        if(r.u32()!=1-seat_||r.u32()!=setup.seed_)throw Mismatch(Reason::driver);
        std::string other(frame.data.begin()+r.position,frame.data.end());
        while(!other.empty()&&!other.back())other.pop_back();
        if(!LanSetup::validName(other))throw Mismatch(Reason::driver);
        setup.names_[1-seat_]=other;
        const auto initial=setup.snapshot();
        sendFrame(*peer,until,Kind::settings,id_,initial);
        if(receive(*peer,until,Kind::settings,id_).data!=initial)throw Mismatch(Reason::settings);
        setup_=std::move(setup);
        peer_=std::move(peer);
    }catch(const Mismatch& error){
        refuse(*peer,until,id_,error.reason);
        throw;
    }
}
bool LanSession::stepSetup(const NativeMemory& fresh,LanCommand local){
    if(!peer_||!setup_||setup_->started())throw std::logic_error("No active LAN setup");
    if(!setup_->allows(seat_,local))throw std::invalid_argument("Invalid local setup command");
    const auto until=Clock::now()+limit;
    auto peer=std::move(peer_);
    try{
        auto next=*setup_;
        Writer w;
        w.u32(next.round_);w.u32(next.revision_);w.u32(seat_);w.u32(unsigned(local));
        sendFrame(*peer,until,Kind::command,id_,w.data);
        const auto frame=receive(*peer,until,Kind::command,id_);
        if(frame.left)return false;
        Reader r{frame.data};
        if(r.u32()!=next.round_||r.u32()!=next.revision_||r.u32()!=1-seat_)throw Mismatch(Reason::command);
        const auto remote=LanCommand(r.u32());
        if(!next.allows(1-seat_,remote))throw Mismatch(Reason::command);
        std::array<LanCommand,2> actions{};
        actions[seat_]=local;
        actions[1-seat_]=remote;
        if(!next.apply(fresh,actions))return false;

        // Compare locally reconstructed settings before publishing any change.
        const auto settings=next.snapshot();
        sendFrame(*peer,until,Kind::settings,id_,settings);
        if(receive(*peer,until,Kind::settings,id_).data!=settings)throw Mismatch(Reason::settings);
        if(next.ready(0)&&next.ready(1)){
            confirmStart(*peer,until,id_,seat_,next.revision_,settings);
            next.started_=true;
        }
        setup_=std::move(next);
        peer_=std::move(peer);
        return true;
    }catch(const Mismatch& error){
        refuse(*peer,until,id_,error.reason);
        throw;
    }
}
const LinkedFixture& LanSession::confirmedFixture()const{
    if(!peer_||!setup_||!setup_->started())throw std::logic_error("LAN race has not been confirmed");
    return setup_->menu().fixture();
}
namespace {
unsigned bits(LanDrive drive){
    return drive.mask|(drive.retire?32u:0u)|(drive.hold?64u:0u)|(drive.stall?128u:0u);
}
LanDrive unpack(unsigned value){
    if(value>255)throw Mismatch(Reason::controls);
    return {value&31u,bool(value&32),bool(value&64),bool(value&128)};
}
Bytes resultReceipt(unsigned revision,unsigned exchanges,const LinkedResult& r,std::uint64_t match,
                    const std::array<std::uint32_t,2>& totals){
    // The match checksum includes all clocks, record names and display flags.
    Writer w;
    w.u32(revision);w.u32(exchanges);w.u64(match);
    w.u32(unsigned(r.exit));w.u32(r.outcome);w.u32(r.winnerId);w.u32(r.fastestId);
    for(auto points:r.points)w.u32(points);
    for(auto damage:r.damageRemaining)w.u32(damage);
    for(auto total:totals)w.u32(total);
    return std::move(w.data);
}
} // namespace

std::array<LanDrive,2> LanSession::exchangeInput(std::uint32_t exchange,LanDrive local){
    (void)confirmedFixture();
    if(awaitingState_||results_)throw std::logic_error("Unexpected LAN race input");
    if(exchange!=next_||local.mask>31)throw std::invalid_argument("Invalid local input");
    const auto until=Clock::now()+limit;
    auto peer=std::move(peer_);
    try{
        const auto rev=setup_->revision();
        Writer w;
        // Polls continue while paused. An old drive packet for a frozen
        // exchange must not resume the race or replay a retirement request.
        w.u32(rev);w.u32(exchange);w.u32(poll_);
        if(seat_){
            w.u32(seat_);w.u32(bits(local));
            sendFrame(*peer,until,Kind::input,id_,w.data);
        }
        const auto frame=receive(*peer,until,seat_?Kind::ordered:Kind::input,id_);
        Reader r{frame.data};
        if(r.u32()!=rev||r.u32()!=exchange||r.u32()!=poll_)throw Mismatch(Reason::controls);
        std::array<LanDrive,2> pair{};
        pair[seat_]=local;
        if(!seat_){
            if(r.u32()!=1)throw Mismatch(Reason::controls);
            pair[1]=unpack(r.u32());
            w.u32(bits(pair[0]));w.u32(bits(pair[1]));
            sendFrame(*peer,until,Kind::ordered,id_,w.data);
        }else{
            pair[0]=unpack(r.u32());
            if(r.u32()!=bits(local))throw Mismatch(Reason::controls);
        }
        ++poll_;
        awaitingState_=!pair[0].hold&&!pair[1].hold&&!pair[0].stall&&!pair[1].stall;
        exchangeDeadline_=until;
        peer_=std::move(peer);
        return pair;
    }catch(const Mismatch& error){
        refuse(*peer,until,id_,error.reason);
        throw;
    }
}
void LanSession::confirmExchange(const LinkedRace& race,const NativeMemory& fresh){
    if(!peer_||!awaitingState_||race.exchanges()!=next_+1)throw std::logic_error("Unexpected LAN checkpoint");
    // A single deadline covers input, the state comparison and the finish.
    const auto until=exchangeDeadline_;
    auto peer=std::move(peer_);
    try{
        const auto digest=race.digest(fresh);
        Writer state;
        state.u32(setup_->revision());state.u32(race.exchanges());
        appendDigest(state,digest);
        state.u32(bool(race.result()));
        sendFrame(*peer,until,Kind::stateCheck,id_,state.data);
        const auto remote=receive(*peer,until,Kind::stateCheck,id_).data;
        if(remote!=state.data){
            const auto byte=std::mismatch(state.data.begin(),state.data.end(),remote.begin()).first-state.data.begin();
            constexpr const char* domains[]={"fixture/exchange","match","P1 memory","P1 driver","P2 memory","P2 driver","finish"};
            throw Mismatch(Reason::drift," at revision "+std::to_string(setup_->revision())+
                           " exchange "+std::to_string(race.exchanges())+" ("+domains[byte/8]+")");
        }
        if(race.result()){
            auto totals=setup_->totals_;
            for(unsigned i=0;i<2;++i)totals[i]+=race.result()->points[i];
            const auto receipt=resultReceipt(setup_->revision(),race.exchanges(),*race.result(),digest.match,totals);
            if(!seat_)sendFrame(*peer,until,Kind::result,id_,receipt);
            if(receive(*peer,until,seat_?Kind::result:Kind::resultAck,id_).data!=receipt)
                throw Mismatch(Reason::score);
            if(seat_){
                sendFrame(*peer,until,Kind::resultAck,id_,receipt);
                if(receive(*peer,until,Kind::resultCommit,id_).data!=receipt)throw Mismatch(Reason::score);
                sendFrame(*peer,until,Kind::resultSeen,id_,receipt);
            }else{
                sendFrame(*peer,until,Kind::resultCommit,id_,receipt);
                if(receive(*peer,until,Kind::resultSeen,id_).data!=receipt)throw Mismatch(Reason::score);
            }
            // Commit exactly once, after both sides have checked the same result.
            setup_->totals_=totals;
            results_.emplace().score=*race.result();
        }
        ++next_;
        awaitingState_=false;
        peer_=std::move(peer);
    }catch(const Mismatch& error){
        refuse(*peer,until,id_,error.reason);
        throw;
    }
}

void LanSession::stepResults(LanVote local){
    if(!peer_||!results_)throw std::logic_error("No confirmed result");
    if(local>LanVote::edit||(seat_&&local==LanVote::edit))throw std::invalid_argument("Invalid local vote");
    const auto until=Clock::now()+limit;
    auto peer=std::move(peer_);
    try{
        const auto rev=setup_->revision();
        auto next=*results_;
        Writer w;
        w.u32(rev);w.u32(next.round);w.u32(seat_);w.u32(unsigned(local));
        sendFrame(*peer,until,Kind::vote,id_,w.data);
        const auto frame=receive(*peer,until,Kind::vote,id_);
        Reader r{frame.data};
        if(r.u32()!=rev||r.u32()!=next.round||r.u32()!=1-seat_)throw Mismatch(Reason::vote);
        std::array<LanVote,2> actions{};
        actions[seat_]=local;actions[1-seat_]=LanVote(r.u32());
        if(actions[0]>LanVote::edit||actions[1]>LanVote::withdraw)throw Mismatch(Reason::vote);
        for(unsigned i=0;i<2;++i){
            if(actions[i]==LanVote::rematch)next.votes[i]=true;
            if(actions[i]==LanVote::withdraw)next.votes[i]=false;
        }
        const bool edit=actions[0]==LanVote::edit;
        Writer decision;
        decision.u32(rev);decision.u32(next.round++);
        decision.u32(unsigned(next.votes[0])|(unsigned(next.votes[1])<<1));decision.u32(edit);
        sendFrame(*peer,until,Kind::votes,id_,decision.data);
        if(receive(*peer,until,Kind::votes,id_).data!=decision.data)throw Mismatch(Reason::vote);
        if(edit||(next.votes[0]&&next.votes[1])){
            auto setup=*setup_;
            ++setup.revision_;
            setup.round_=0;
            setup.started_=false;
            setup.ready_.fill(false);
            setup.grid_.reset();
            setup.menu_.selectTrack();
            const auto snapshot=setup.snapshot();
            sendFrame(*peer,until,Kind::settings,id_,snapshot);
            if(receive(*peer,until,Kind::settings,id_).data!=snapshot)throw Mismatch(Reason::settings);
            setup_=std::move(setup);
            results_.reset();
            next_=poll_=0;
        }else results_=next;
        peer_=std::move(peer);
    }catch(const Mismatch& error){
        refuse(*peer,until,id_,error.reason);
        throw;
    }
}
} // namespace scr::runtime
