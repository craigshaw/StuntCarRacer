#pragma once
#include "assets/native_asset_initialization.h"
#include "input/drive_input.h"
#include "platform/windows/lan_socket.h"

namespace scr::runtime {
// One worker owns the connection. These calls wait for the other peer and
// must stay off the window, audio and simulation threads.
class LanSession {
public:
    static LanSession join(const std::string& address,std::uint16_t port,const NativeMemory& fresh,
                           DriveControlPreset local);
    std::uint64_t id()const noexcept{return id_;}
    unsigned seat()const noexcept{return seat_;}
    const std::array<DriveControlPreset,2>& presets()const noexcept{return presets_;}
    bool heartbeat(); // false on an orderly departure
    void leave();
    // Numbered drive masks for the two-process transport proof.
    unsigned exchangeInput(std::uint32_t exchange,unsigned localMask);
private:
    friend class LanHost;
    LanSession(LanSocket::Ptr,unsigned seat,const NativeMemory&,DriveControlPreset);
    LanSocket::Ptr peer_;
    unsigned seat_;
    std::uint64_t id_{};
    std::array<DriveControlPreset,2> presets_{};
    std::uint32_t next_{};
};

class LanHost {
public:
    LanHost(const std::string& address,std::uint16_t port);
    std::uint16_t port()const;
    LanSession accept(const NativeMemory& fresh,DriveControlPreset local,
                      std::chrono::milliseconds wait=std::chrono::seconds(120));
private:
    LanSocket::Ptr listener_;
};
} // namespace scr::runtime
