#include "Net.h"
#include <cstdio>
#include <cstdlib>

#if defined(_WIN32)
  #include <winsock2.h>
  #include <ws2tcpip.h>
  #pragma comment(lib, "ws2_32.lib")
  using sock_t = SOCKET;
  static bool WsInit() { static bool ok = [] { WSADATA d; return WSAStartup(MAKEWORD(2, 2), &d) == 0; }(); return ok; }
  static void CloseSock(sock_t s) { closesocket(s); }
  static bool SetNonBlock(sock_t s) { u_long m = 1; return ioctlsocket(s, FIONBIO, &m) == 0; }
#else
  #include <arpa/inet.h>
  #include <fcntl.h>
  #include <netdb.h>
  #include <netinet/in.h>
  #include <sys/socket.h>
  #include <unistd.h>
  using sock_t = int;
  static bool WsInit() { return true; }
  static void CloseSock(sock_t s) { close(s); }
  static bool SetNonBlock(sock_t s) { int f = fcntl(s, F_GETFL, 0); return f >= 0 && fcntl(s, F_SETFL, f | O_NONBLOCK) == 0; }
#endif

namespace net {

std::string ToString(const Addr& a) {
    char t[40]; std::snprintf(t, sizeof t, "%u.%u.%u.%u:%u", a.ip >> 24, (a.ip >> 16) & 255, (a.ip >> 8) & 255, a.ip & 255, unsigned(a.port));
    return t;
}

bool Parse(const std::string& text, Addr& out, uint16_t defPort) {
    std::string s; for (char ch : text) if (ch != ' ') s.push_back(ch);
    size_t sl = s.find("://"); if (sl != std::string::npos) s = s.substr(sl + 3);        // допускаем «udp://host:port»
    size_t sp = s.find('/'); if (sp != std::string::npos) s = s.substr(0, sp);
    std::string host = s; unsigned p = defPort;
    size_t c = s.rfind(':');
    if (c != std::string::npos) { host = s.substr(0, c); char* e = nullptr; p = unsigned(std::strtoul(s.c_str() + c + 1, &e, 10)); if (!e || *e || s.size() == c + 1) return false; }
    if (host.empty() || p == 0 || p > 65535) return false;
    if (host == "localhost" || host == "LOCALHOST") host = "127.0.0.1";
    unsigned a, b, cc, d; char tail;
    if (std::sscanf(host.c_str(), "%u.%u.%u.%u%c", &a, &b, &cc, &d, &tail) == 4 && a < 256 && b < 256 && cc < 256 && d < 256) {
        out.ip = (a << 24) | (b << 16) | (cc << 8) | d; out.port = uint16_t(p); return true;
    }
    // доменное имя (google.com, my-server.ru) — через DNS
    if (!WsInit()) return false;
    addrinfo hints{}; hints.ai_family = AF_INET; hints.ai_socktype = SOCK_DGRAM; addrinfo* res = nullptr;
    if (::getaddrinfo(host.c_str(), nullptr, &hints, &res) != 0 || !res) return false;
    bool ok = false;
    for (addrinfo* r = res; r; r = r->ai_next) if (r->ai_family == AF_INET) { out.ip = ntohl(reinterpret_cast<sockaddr_in*>(r->ai_addr)->sin_addr.s_addr); out.port = uint16_t(p); ok = true; break; }
    ::freeaddrinfo(res);
    return ok;
}

std::string LocalIp() {
    if (!WsInit()) return "127.0.0.1";
    sock_t s = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (s == (sock_t)-1) return "127.0.0.1";
    sockaddr_in to{}; to.sin_family = AF_INET; to.sin_port = htons(9); inet_pton(AF_INET, "8.8.8.8", &to.sin_addr);   // пакет не отправляется: connect у UDP только выбирает маршрут
    std::string res = "127.0.0.1";
    if (::connect(s, reinterpret_cast<sockaddr*>(&to), sizeof to) == 0) {
        sockaddr_in me{};
#if defined(_WIN32)
        int len = sizeof me;
#else
        socklen_t len = sizeof me;
#endif
        if (::getsockname(s, reinterpret_cast<sockaddr*>(&me), &len) == 0) {
            char buf[32]; if (inet_ntop(AF_INET, &me.sin_addr, buf, sizeof buf)) res = buf;
        }
    }
    CloseSock(s);
    return res;
}

bool Socket::Open(uint16_t port, bool broadcast) {
    Close();
    if (!WsInit()) return false;
    sock_t s = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (s == (sock_t)-1) return false;
    int yes = 1;
    ::setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof yes);
    if (broadcast) ::setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&yes), sizeof yes);
    sockaddr_in me{}; me.sin_family = AF_INET; me.sin_addr.s_addr = htonl(INADDR_ANY); me.sin_port = htons(port);
    if (::bind(s, reinterpret_cast<sockaddr*>(&me), sizeof me) != 0 || !SetNonBlock(s)) { CloseSock(s); return false; }
    sockaddr_in got{};
#if defined(_WIN32)
    int len = sizeof got;
#else
    socklen_t len = sizeof got;
#endif
    port_ = port;
    if (::getsockname(s, reinterpret_cast<sockaddr*>(&got), &len) == 0) port_ = ntohs(got.sin_port);
    fd_ = static_cast<long long>(s);
    return true;
}

void Socket::Close() { if (fd_ >= 0) { CloseSock(static_cast<sock_t>(fd_)); fd_ = -1; } port_ = 0; }

int Socket::Recv(uint8_t* buf, int cap, Addr& from) {
    for (int guard = 0; guard < 64; ++guard) {
        int n = RecvRaw(buf, cap, from);
        if (n <= 0) return 0;
        if (!relayOn_ || from != relay_) return n;
        if (n >= 3 && buf[0] == 'R' && buf[1] == 'L') {
            const char t = char(buf[2]);
            if (t == 'K') { code_.assign(reinterpret_cast<char*>(buf) + 3, size_t(n - 3)); ready_ = true; }
            else if (t == 'A') ready_ = true;
            else if (t == 'N') err_ = 1;
            else if (t == 'F' && relayHost_ && n >= 5) { uint16_t id = uint16_t(buf[3] | (buf[4] << 8)); std::memmove(buf, buf + 5, size_t(n - 5)); from.ip = kVirt | id; from.port = id; return n - 5; }
            else if (t == 'D' && !relayHost_) { std::memmove(buf, buf + 3, size_t(n - 3)); from.ip = kVirt; from.port = 1; return n - 3; }
        }
    }
    return 0;
}

void Socket::RelayTick(float dt) {
    if (!relayOn_ || fd_ < 0) return;
    waitT_ = ready_ ? 0.0f : waitT_ + dt;
    relayT_ -= dt; if (relayT_ > 0) return;
    relayT_ = ready_ ? 4.0f : 1.0f;
    uint8_t b[24]; int n = 0; b[n++] = 'R'; b[n++] = 'L'; b[n++] = relayHost_ ? 'H' : 'J';
    for (char c : code_) if (n < 20) b[n++] = uint8_t(c);
    SendRaw(relay_, b, n);
}

int Socket::RecvRaw(uint8_t* buf, int cap, Addr& from) {
    if (fd_ < 0) return 0;
    sockaddr_in src{};
#if defined(_WIN32)
    int len = sizeof src;
#else
    socklen_t len = sizeof src;
#endif
    int n = int(::recvfrom(static_cast<sock_t>(fd_), reinterpret_cast<char*>(buf), cap, 0, reinterpret_cast<sockaddr*>(&src), &len));
    if (n <= 0) return 0;
    from.ip = ntohl(src.sin_addr.s_addr); from.port = ntohs(src.sin_port);
    return n;
}

bool Socket::Send(const Addr& to, const void* data, int size) {
    if (relayOn_ && (to.ip & 0xFF000000u) == kVirt) {          // через сервер связи
        std::vector<uint8_t> p; p.push_back('R'); p.push_back('L');
        if (relayHost_) { p.push_back('T'); p.push_back(uint8_t(to.port & 255)); p.push_back(uint8_t(to.port >> 8)); } else p.push_back('D');
        p.insert(p.end(), static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
        return SendRaw(relay_, p.data(), int(p.size()));
    }
    return SendRaw(to, data, size);
}

bool Socket::SendRaw(const Addr& to, const void* data, int size) {
    if (fd_ < 0 || !to.Valid()) return false;
    sockaddr_in dst{}; dst.sin_family = AF_INET; dst.sin_addr.s_addr = htonl(to.ip); dst.sin_port = htons(to.port);
    return ::sendto(static_cast<sock_t>(fd_), reinterpret_cast<const char*>(data), size, 0, reinterpret_cast<sockaddr*>(&dst), sizeof dst) == size;
}

bool Socket::Broadcast(uint16_t port, const void* data, int size) {
    Addr a; a.ip = 0xFFFFFFFFu; a.port = port;
    return Send(a, data, size);
}

} // namespace net
