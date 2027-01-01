#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include "platform/windows/lan_socket.h"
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
void ready(SOCKET socket,bool writing,LanSocket::Deadline deadline){
    using namespace std::chrono;
    const auto left=duration_cast<microseconds>(deadline-steady_clock::now()).count();
    if(left<=0)throw std::runtime_error("LAN deadline expired");
    timeval timeout{long(left/1000000),long(left%1000000)};
    fd_set io{},errors{};
    FD_SET(socket,&io);
    FD_SET(socket,&errors);
    const int count=select(0,writing?nullptr:&io,writing?&io:nullptr,&errors,&timeout);
    if(count==SOCKET_ERROR)failed("Waiting for peer");
    if(!count)throw std::runtime_error("LAN deadline expired");
    if(FD_ISSET(socket,&errors)){
        int code=0,size=sizeof(code);
        if(getsockopt(socket,SOL_SOCKET,SO_ERROR,reinterpret_cast<char*>(&code),&size))failed("Socket status");
        failed("Peer connection",code);
    }
}
void option(SOCKET socket,int level,int name){
    const int enabled=1;
    if(setsockopt(socket,level,name,reinterpret_cast<const char*>(&enabled),sizeof(enabled)))failed("Socket option");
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
LanSocket::Ptr LanSocket::accept(Deadline deadline)const{
    ready(socket_,false,deadline);
    Ptr peer(new LanSocket(::accept(socket_,nullptr,nullptr)));
    option(peer->socket_,IPPROTO_TCP,TCP_NODELAY);
    return peer;
}
LanSocket::Ptr LanSocket::connect(const std::string& address,std::uint16_t port,Deadline deadline){
    if(!port)throw std::invalid_argument("Expected a nonzero host port");
    const auto remote=endpoint(address,port);
    Ptr peer(new LanSocket(socket(AF_INET,SOCK_STREAM,IPPROTO_TCP)));
    if(::connect(peer->socket_,reinterpret_cast<const sockaddr*>(&remote),sizeof(remote))){
        if(WSAGetLastError()!=WSAEWOULDBLOCK)failed("Connecting to host");
        ready(peer->socket_,true,deadline);
    }
    option(peer->socket_,IPPROTO_TCP,TCP_NODELAY);
    return peer;
}
void LanSocket::write(const std::uint8_t* data,std::size_t count,Deadline deadline){
    while(count){
        ready(socket_,true,deadline);
        const int n=send(socket_,reinterpret_cast<const char*>(data),int(count),0);
        if(n==SOCKET_ERROR&&WSAGetLastError()==WSAEWOULDBLOCK)continue;
        if(n==SOCKET_ERROR)failed("Sending to peer");
        if(!n)throw std::runtime_error("Peer disconnected");
        data+=n;count-=n;
    }
}
void LanSocket::read(std::uint8_t* data,std::size_t count,Deadline deadline){
    while(count){
        ready(socket_,false,deadline);
        const int n=recv(socket_,reinterpret_cast<char*>(data),int(count),0);
        if(n==SOCKET_ERROR&&WSAGetLastError()==WSAEWOULDBLOCK)continue;
        if(n==SOCKET_ERROR)failed("Receiving from peer");
        if(!n)throw std::runtime_error("Peer disconnected");
        data+=n;count-=n;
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
