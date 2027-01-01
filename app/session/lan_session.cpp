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
constexpr std::uint32_t protocol=1; // Wire format and message order.
constexpr std::uint32_t rules=1;    // Simulation or scoring changes.
enum class Kind : std::uint32_t {hello=1,offer,confirm,accepted,reject,heartbeat,leave,input};
constexpr unsigned helloSize=20,proofSize=8+2*40; // Two presets and two five-part digests.
unsigned bodySize(Kind type){
    switch(type){
    case Kind::hello:return helloSize;
    case Kind::offer:return helloSize+proofSize;
    case Kind::confirm:return proofSize;
    case Kind::reject:return 4;
    case Kind::input:return 12;
    case Kind::accepted:case Kind::heartbeat:case Kind::leave:return 0;
    }
    throw std::logic_error("Unknown local frame type");
}
enum class Reason : std::uint32_t {frame=1,version,ruleset,data,role,preset,grid,session,controls,simulation};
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
    default:return "Invalid LAN frame";
    }
}
struct Mismatch : std::runtime_error {
    Reason reason;
    explicit Mismatch(Reason why):std::runtime_error(message(why)),reason(why){}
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
        throw std::runtime_error(std::string("Peer refused connection: ")+message(Reason(Reader{body}.u32())));
    }
    if(expected==Kind::offer ? session==0 : session!=id)throw Mismatch(Reason::session);
    if(expected==Kind::heartbeat&&kind==Kind::leave&&!length)return {session,{},true};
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
} // namespace

LanHost::LanHost(const std::string& address,std::uint16_t port):listener_(LanSocket::listen(address,port)){}
std::uint16_t LanHost::port()const{
    if(!listener_)throw std::logic_error("Host already paired");
    return listener_->port();
}
LanSession LanHost::accept(const NativeMemory& fresh,DriveControlPreset local,std::chrono::milliseconds wait){
    if(!listener_)throw std::logic_error("Host already paired");
    LanSession session(listener_->accept(Clock::now()+wait),0,fresh,local);
    listener_.reset();
    return session;
}
LanSession LanSession::join(const std::string& address,std::uint16_t port,const NativeMemory& fresh,
                            DriveControlPreset local){
    return LanSession(LanSocket::connect(address,port,Clock::now()+limit),1,fresh,local);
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
        Writer rejection;
        rejection.u32(unsigned(error.reason));
        try{sendFrame(*peer_,until,Kind::reject,id_,rejection.data);}catch(const std::runtime_error&){}
        peer_->finish(std::min(until,Clock::now()+250ms));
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
unsigned LanSession::exchangeInput(std::uint32_t exchange,unsigned localMask){
    if(!peer_)throw std::logic_error("No active session");
    if(exchange!=next_||localMask>31)throw std::invalid_argument("Invalid local input");
    Writer w;
    w.u32(exchange);w.u32(seat_);w.u32(localMask);
    const auto until=Clock::now()+limit;
    auto peer=std::move(peer_);
    sendFrame(*peer,until,Kind::input,id_,w.data);
    const auto frame=receive(*peer,until,Kind::input,id_);
    Reader r{frame.data};
    if(r.u32()!=exchange||r.u32()!=1-seat_)throw Mismatch(Reason::controls);
    const unsigned mask=r.u32();
    if(mask>31)throw Mismatch(Reason::controls);
    peer_=std::move(peer);
    ++next_;
    return mask;
}
} // namespace scr::runtime
