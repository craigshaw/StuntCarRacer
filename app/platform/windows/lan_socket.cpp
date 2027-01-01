#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include "platform/windows/lan_socket.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>

namespace scr::runtime {
namespace {
[[noreturn]] void failed(const char* operation,int error=WSAGetLastError()){
    throw std::runtime_error(std::string(operation)+" failed (Winsock "+std::to_string(error)+")");
}
struct Winsock {
    Winsock(){
        WSADATA data{};
        if(int error=WSAStartup(MAKEWORD(2,2),&data))failed("Winsock startup",error);
    }
    ~Winsock(){WSACleanup();}
};
sockaddr_in endpoint(const std::string& address,std::uint16_t port){
    static const Winsock winsock;
    sockaddr_in value{};
    value.sin_family=AF_INET;
    value.sin_port=htons(port);
    if(address.find('\0')!=std::string::npos||InetPtonA(AF_INET,address.c_str(),&value.sin_addr)!=1||
       !value.sin_addr.s_addr||ntohl(value.sin_addr.s_addr)>=0xe0000000u)
        throw std::invalid_argument("Expected a specific IPv4 address");
    return value;
}
void ready(SOCKET socket,bool writing,LanSocket::Deadline deadline,const std::function<void()>& onWait={}){
    using namespace std::chrono;
    for(;;){
        const auto left=duration_cast<microseconds>(deadline-steady_clock::now()).count();
        if(left<=0)throw std::runtime_error("LAN deadline expired");
        const auto wait=onWait?std::min<std::int64_t>(left,25000):left;
        timeval timeout{long(wait/1000000),long(wait%1000000)};
        fd_set io{},errors{};
        FD_SET(socket,&io);
        FD_SET(socket,&errors);
        const int count=select(0,writing?nullptr:&io,writing?&io:nullptr,&errors,&timeout);
        if(count==SOCKET_ERROR)failed("Waiting for peer");
        if(FD_ISSET(socket,&errors)){
            int code=0,size=sizeof(code);
            if(getsockopt(socket,SOL_SOCKET,SO_ERROR,reinterpret_cast<char*>(&code),&size))failed("Socket status");
            failed("Peer connection",code);
        }
        if(count)return;
        if(onWait)onWait();
    }
}
void option(SOCKET socket,int level,int name){
    const int enabled=1;
    if(setsockopt(socket,level,name,reinterpret_cast<const char*>(&enabled),sizeof(enabled)))failed("Socket option");
}
// Discovery is opt-in. The sender advertises only its TCP port and wire
// version. Loopback trials stay on the selected address without multicast.
constexpr unsigned short discoveryPort=28601;
constexpr unsigned long group=0xefff6f53; // 239.255.111.83
bool loopback(in_addr ip){return (ntohl(ip.s_addr)>>24)==127;}
using Beacon=std::array<std::uint8_t,10>;
Beacon beacon(std::uint32_t protocol,std::uint16_t port){
    Beacon bytes{'S','C','R','L'};
    const auto version=htonl(protocol);
    const auto service=htons(port);
    std::memcpy(bytes.data()+4,&version,4);
    std::memcpy(bytes.data()+8,&service,2);
    return bytes;
}
} // namespace

LanSocket::LanSocket(std::uintptr_t handle):socket_(handle){
    if(socket_==INVALID_SOCKET)failed("Opening socket");
    u_long nonblocking=1;
    if(ioctlsocket(socket_,FIONBIO,&nonblocking)){
        const auto code=WSAGetLastError();
        closesocket(socket_);
        failed("Setting socket mode",code);
    }
}
LanSocket::~LanSocket(){closesocket(socket_);}
std::vector<std::string> LanSocket::localAddresses(){
    // Prefer an active interface with a gateway, then a direct cable.
    // Loopback stays available for two installations on a single machine.
    std::vector<std::pair<unsigned,std::string>> addresses;
    ULONG bytes=15000;
    for(unsigned attempt=0;attempt<3;++attempt){
        std::vector<std::uint8_t> storage(bytes);
        auto* first=reinterpret_cast<IP_ADAPTER_ADDRESSES*>(storage.data());
        const auto status=GetAdaptersAddresses(AF_INET,GAA_FLAG_INCLUDE_GATEWAYS|GAA_FLAG_SKIP_DNS_SERVER|
            GAA_FLAG_SKIP_ANYCAST|GAA_FLAG_SKIP_MULTICAST,nullptr,first,&bytes);
        if(status==ERROR_BUFFER_OVERFLOW)continue;
        if(status!=NO_ERROR)break;
        for(auto* adapter=first;adapter;adapter=adapter->Next){
            if(adapter->OperStatus!=IfOperStatusUp||adapter->IfType==IF_TYPE_SOFTWARE_LOOPBACK||
               adapter->IfType==IF_TYPE_TUNNEL)continue;
            for(auto* entry=adapter->FirstUnicastAddress;entry;entry=entry->Next){
                if(!entry->Address.lpSockaddr||entry->Address.lpSockaddr->sa_family!=AF_INET||
                   entry->DadState!=IpDadStatePreferred)continue;
                auto ip=reinterpret_cast<const sockaddr_in*>(entry->Address.lpSockaddr)->sin_addr;
                char text[INET_ADDRSTRLEN]{};
                if(!ip.s_addr||loopback(ip)||!InetNtopA(AF_INET,&ip,text,sizeof(text)))continue;
                const unsigned priority=adapter->FirstGatewayAddress?0:0x80000000u;
                addresses.emplace_back(priority|adapter->Ipv4Metric,text);
            }
        }
        break;
    }
    std::sort(addresses.begin(),addresses.end());
    std::vector<std::string> result;
    for(const auto& address:addresses)result.push_back(address.second);
    result.emplace_back("127.0.0.1");
    return result;
}
LanSocket::Ptr LanSocket::listen(const std::string& address,std::uint16_t port){
    const auto local=endpoint(address,port);
    Ptr listener(new LanSocket(socket(AF_INET,SOCK_STREAM,IPPROTO_TCP)));
    option(listener->socket_,SOL_SOCKET,SO_EXCLUSIVEADDRUSE);
    if(bind(listener->socket_,reinterpret_cast<const sockaddr*>(&local),sizeof(local)))failed("Binding host address");
    if(::listen(listener->socket_,1))failed("Listening");
    return listener;
}
std::uint16_t LanSocket::port()const{
    sockaddr_in local{};
    int size=sizeof(local);
    if(getsockname(socket_,reinterpret_cast<sockaddr*>(&local),&size))failed("Reading host address");
    return ntohs(local.sin_port);
}
LanSocket::Ptr LanSocket::accept(Deadline deadline,std::function<void()> onWait)const{
    if(onWait)ready(socket_,false,deadline,[&]{onWait();if(onWait_)onWait_();});
    else ready(socket_,false,deadline,onWait_);
    Ptr peer(new LanSocket(::accept(socket_,nullptr,nullptr)));
    peer->onWait(std::move(onWait));
    option(peer->socket_,IPPROTO_TCP,TCP_NODELAY);
    return peer;
}
void LanSocket::advertise(std::uint32_t protocol){
    sockaddr_in local{};
    int size=sizeof(local);
    if(getsockname(socket_,reinterpret_cast<sockaddr*>(&local),&size))failed("Host address");
    auto destination=local;
    destination.sin_port=htons(discoveryPort);
    const auto message=beacon(protocol,ntohs(local.sin_port));
    local.sin_port=0;
    std::shared_ptr<LanSocket> sender(new LanSocket(socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP)));
    if(bind(sender->socket_,reinterpret_cast<sockaddr*>(&local),sizeof(local)))failed("Discovery address");
    if(!loopback(local.sin_addr)){
        destination.sin_addr.s_addr=htonl(group);
        const int ttl=1;
        if(setsockopt(sender->socket_,IPPROTO_IP,IP_MULTICAST_IF,reinterpret_cast<char*>(&local.sin_addr),4)||
           setsockopt(sender->socket_,IPPROTO_IP,IP_MULTICAST_TTL,reinterpret_cast<const char*>(&ttl),sizeof(ttl)))
            failed("Discovery interface");
    }
    onWait_=[sender,message,destination,next=Deadline{}]()mutable{
        const auto now=std::chrono::steady_clock::now();
        if(now<next)return;
        next=now+std::chrono::milliseconds(500);
        // A missed advertisement must not prevent a direct connection.
        sendto(sender->socket_,reinterpret_cast<const char*>(message.data()),int(message.size()),0,
               reinterpret_cast<const sockaddr*>(&destination),sizeof(destination));
    };
}
LanSocket::Hosts LanSocket::find(const std::string& address,std::uint32_t protocol,Deadline deadline,const std::function<void()>& onWait){
    auto local=endpoint(address,discoveryPort);
    const auto adapter=local.sin_addr;
    LanSocket receiver(socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP));
    option(receiver.socket_,SOL_SOCKET,SO_EXCLUSIVEADDRUSE);
    if(!loopback(adapter))local.sin_addr.s_addr=INADDR_ANY;
    if(bind(receiver.socket_,reinterpret_cast<sockaddr*>(&local),sizeof(local)))failed("Finding hosts");
    if(!loopback(adapter)){
        ip_mreq membership{};
        membership.imr_multiaddr.s_addr=htonl(group);
        membership.imr_interface=adapter;
        if(setsockopt(receiver.socket_,IPPROTO_IP,IP_ADD_MEMBERSHIP,
                      reinterpret_cast<char*>(&membership),sizeof(membership)))failed("Discovery group");
    }
    Hosts hosts;
    const auto expected=beacon(protocol,0);
    while(hosts.size()<32&&std::chrono::steady_clock::now()<deadline){
        if(onWait)onWait();
        sockaddr_in from{};
        int size=sizeof(from);
        Beacon data{};
        const int n=recvfrom(receiver.socket_,reinterpret_cast<char*>(data.data()),int(data.size()),0,
                             reinterpret_cast<sockaddr*>(&from),&size);
        if(n==SOCKET_ERROR){
            const auto code=WSAGetLastError();
            if(code==WSAEMSGSIZE)continue;
            if(code!=WSAEWOULDBLOCK)failed("Receiving host details",code);
            Sleep(25);
            continue;
        }
        if(n!=int(data.size())||!std::equal(expected.begin(),expected.begin()+8,data.begin()))continue;
        const auto port=std::uint16_t((data[8]<<8)|data[9]);
        char ip[INET_ADDRSTRLEN]{};
        if(port&&InetNtopA(AF_INET,&from.sin_addr,ip,sizeof(ip)))hosts.emplace(ip,port);
    }
    return hosts;
}
LanSocket::Ptr LanSocket::connect(const std::string& address,std::uint16_t port,Deadline deadline,std::function<void()> onWait){
    if(!port)throw std::invalid_argument("Expected a nonzero host port");
    const auto remote=endpoint(address,port);
    Ptr peer(new LanSocket(socket(AF_INET,SOCK_STREAM,IPPROTO_TCP)));
    if(::connect(peer->socket_,reinterpret_cast<const sockaddr*>(&remote),sizeof(remote))){
        if(WSAGetLastError()!=WSAEWOULDBLOCK)failed("Connecting to host");
        ready(peer->socket_,true,deadline,onWait);
    }
    peer->onWait(std::move(onWait));
    option(peer->socket_,IPPROTO_TCP,TCP_NODELAY);
    return peer;
}
void LanSocket::write(const std::uint8_t* data,std::size_t count,Deadline deadline){
    while(count){
        ready(socket_,true,deadline,onWait_);
        const int n=send(socket_,reinterpret_cast<const char*>(data),int(count),0);
        if(n==SOCKET_ERROR&&WSAGetLastError()==WSAEWOULDBLOCK)continue;
        if(n==SOCKET_ERROR)failed("Sending to peer");
        if(!n)throw std::runtime_error("Peer disconnected");
        data+=n;count-=n;
    }
}
void LanSocket::read(std::uint8_t* data,std::size_t count,Deadline deadline){
    while(count){
        ready(socket_,false,deadline,onWait_);
        const int n=recv(socket_,reinterpret_cast<char*>(data),int(count),0);
        if(n==SOCKET_ERROR&&WSAGetLastError()==WSAEWOULDBLOCK)continue;
        if(n==SOCKET_ERROR)failed("Receiving from peer");
        if(!n)throw std::runtime_error("Peer disconnected");
        data+=n;count-=n;
        if(count&&onWait_)onWait_();
    }
}
void LanSocket::finish(Deadline deadline)noexcept{
    // An immediate close with an unread body can reset the connection
    // before the peer sees a refusal. Half-close, then discard at most
    // one small pending frame within a bounded grace period.
    if(shutdown(socket_,SD_SEND))return;
    char pending[128];
    int remaining=sizeof(pending);
    while(remaining>0){
        try{ready(socket_,false,deadline);}catch(const std::runtime_error&){return;}
        const int n=recv(socket_,pending,remaining,0);
        if(n<=0)return;
        remaining-=n;
    }
}
} // namespace scr::runtime
