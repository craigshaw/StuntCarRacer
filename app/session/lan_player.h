#pragma once
#include "session/lan_race.h"

namespace scr::runtime {
struct NativeGameInput;
struct NativeGameUpdate;

// Owned by the Multiplayer panel. The window polls completed snapshots only.
// The worker owns the socket, both simulations and the 120 ms race clock.
class LanPlayer {
public:
    enum class Page {Lobby,Host,Join,Address,Name,Connecting,Setup,Race,Results,Leaving,Notice};
    explicit LanPlayer(const std::vector<std::uint8_t>& payload,std::vector<std::string> profiles={});
    ~LanPlayer();
    Page page()const noexcept{return page_;}
    bool racing()const noexcept{return page_==Page::Race;}
    bool disconnected()const noexcept;
    bool editing()const noexcept{return page_==Page::Address||page_==Page::Name;}
    bool paused()const noexcept{return shown_.paused||shown_.waiting;}
    DriveControlPreset preset()const noexcept{return shown_.setup.menu().fixture().drivers[seat_].preset;}
    const LanSetup& setup()const noexcept{return shown_.setup;}
    const std::optional<LanResults>& results()const noexcept{return shown_.results;}
    const std::string& address()const{return interfaces_[adapter_];}
    std::string status()const;
    NativeMenuRenderState menuState()const;
    NativeMenuImage image(const NativeMemory&)const;
    void render(std::vector<std::uint32_t>& pixels,bool smooth,NativeView view,bool translucent);
    bool update(const NativeGameInput&,NativeMenuInput,NativeGameUpdate&);
    void suspend();
    void release();
private:
    struct View {
        LanSetup setup;
        std::shared_ptr<LanRace> race;
        std::shared_ptr<const GameAudioSeed> seed;
        std::optional<LanResults> results;
        bool paused{},waiting{};
    };
    struct Connection;
    struct Search;
    NativeStartupData game_;
    DriverNameEditor driver_;
    std::unique_ptr<Connection> link_;
    std::unique_ptr<Search> search_;
    View shown_;
    Page page_{Page::Lobby};
    unsigned choice_{},adapter_{},seat_{},hostIndex_{};
    std::vector<std::string> interfaces_;
    std::vector<std::pair<std::string,std::uint16_t>> hosts_;
    std::string name_,ip_,text_,detail_,notice_,endpoint_;
    bool advertise_{true},fresh_{},toggleHeld_{},editHeld_{},retireHeld_{};
    void show(Page,unsigned choice=0);
    void browse();
    void connect(bool host,const std::string& ip,std::uint16_t port,DriveControlPreset);
    void cancel();
    bool poll(const NativeGameInput&,NativeMenuInput,NativeGameUpdate&);
};
} // namespace scr::runtime
