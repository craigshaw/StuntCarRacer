#pragma once
#include "session/lan_setup.h"
#include "platform/windows/lan_socket.h"

namespace scr::runtime {
struct LanDisagreement : std::runtime_error {using std::runtime_error::runtime_error;};
struct LanDeparture : std::runtime_error {
    LanDeparture():std::runtime_error("Peer left the session"){}
};
struct LanDrive {
    unsigned mask{};
    bool retire{},hold{},stall{};
};
enum class LanVote : std::uint32_t {idle,rematch,withdraw,edit};
struct LanResults {
    LinkedResult score;
    std::array<bool,2> votes{};
    std::uint32_t round{};
    NativeMenuImage image(const NativeMemory&,const LanSetup&,unsigned local,unsigned selected=raceAgainRow)const;
};
// One worker owns the connection. These calls wait for the other peer and
// must stay off the window and audio threads.
class LanSession {
public:
    static LanSession join(const std::string& address,std::uint16_t port,const NativeMemory& fresh,
                           DriveControlPreset local,std::function<void()> onWait={});
    std::uint64_t id()const noexcept{return id_;}
    unsigned seat()const noexcept{return seat_;}
    const std::array<DriveControlPreset,2>& presets()const noexcept{return presets_;}
    bool heartbeat(); // false on an orderly departure
    void onWait(std::function<void()> f){
        if(!peer_)throw std::logic_error("No connected peer");
        peer_->onWait(std::move(f));
    }
    void leave();
    void beginSetup(const NativeMemory& fresh,const std::string& name);
    const LanSetup& setup()const{return setup_.value();}
    bool stepSetup(const NativeMemory& fresh,LanCommand local);
    const LinkedFixture& confirmedFixture()const;
    std::array<LanDrive,2> exchangeInput(std::uint32_t exchange,LanDrive local);
    void confirmExchange(const LinkedRace&,const NativeMemory& fresh);
    const std::optional<LanResults>& results()const noexcept{return results_;}
    void stepResults(LanVote);
private:
    friend class LanHost;
    LanSession(LanSocket::Ptr,unsigned seat,const NativeMemory&,DriveControlPreset);
    LanSocket::Ptr peer_;
    unsigned seat_;
    std::uint64_t id_{};
    std::array<DriveControlPreset,2> presets_{};
    std::optional<LanSetup> setup_;
    std::optional<LanResults> results_;
    bool awaitingState_{};
    LanSocket::Deadline exchangeDeadline_{};
    std::uint32_t next_{},poll_{};
};

class LanHost {
public:
    LanHost(const std::string& address,std::uint16_t port);
    void advertise();
    static LanSocket::Hosts find(const std::string& address,const std::function<void()>& onWait={});
    std::uint16_t port()const;
    LanSession accept(const NativeMemory& fresh,DriveControlPreset local,
                      std::chrono::milliseconds wait=std::chrono::seconds(120),std::function<void()> onWait={});
private:
    LanSocket::Ptr listener_;
};
} // namespace scr::runtime
