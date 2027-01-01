#pragma once
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace scr::runtime {
// Worker-side TCP I/O. One absolute deadline covers all fragments of an
// operation, including waits for the remainder of a partial header or body.
class LanSocket {
public:
    using Hosts=std::set<std::pair<std::string,std::uint16_t>>;
    using Deadline=std::chrono::steady_clock::time_point;
    using Ptr=std::unique_ptr<LanSocket>;
    static Ptr listen(const std::string& address,std::uint16_t port);
    static std::vector<std::string> localAddresses();
    static Ptr connect(const std::string& address,std::uint16_t port,Deadline,std::function<void()> onWait={});
    Ptr accept(Deadline,std::function<void()> onWait={})const;
    void advertise(std::uint32_t protocol);
    static Hosts find(const std::string& address,std::uint32_t protocol,Deadline,const std::function<void()>& onWait={});
    std::uint16_t port()const;
    void write(const std::uint8_t*,std::size_t,Deadline);
    void read(std::uint8_t*,std::size_t,Deadline);
    void finish(Deadline)noexcept;
    // Optional worker callback for responsive cancellation during a long wait.
    void onWait(std::function<void()> f){onWait_=std::move(f);}
    ~LanSocket();
    LanSocket(const LanSocket&)=delete;
    LanSocket& operator=(const LanSocket&)=delete;
private:
    explicit LanSocket(std::uintptr_t handle);
    std::uintptr_t socket_;
    std::function<void()> onWait_;
};
} // namespace scr::runtime
