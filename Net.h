#pragma once
// ===========================================================================
// Net — минимальный UDP-транспорт без внешних библиотек (Winsock / POSIX; Android — POSIX).
// Сокет неблокирующий. Используется игрой для P2P: один игрок — «хост», остальные подключаются к нему по IP:порт
// или находят его в локальной сети (UDP-broadcast).
// ===========================================================================
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace net {

struct Addr {
    uint32_t ip = 0;          // IPv4, порядок хоста (a.b.c.d -> a<<24|b<<16|c<<8|d)
    uint16_t port = 0;
    bool operator==(const Addr& o) const { return ip == o.ip && port == o.port; }
    bool operator!=(const Addr& o) const { return !(*this == o); }
    bool Valid() const { return ip != 0 && port != 0; }
};

std::string ToString(const Addr& a);                                   // "192.168.0.5:27015"
bool Parse(const std::string& text, Addr& out, uint16_t defPort);      // "192.168.0.5" или "192.168.0.5:27015"
std::string LocalIp();                                                 // адрес этого устройства в локальной сети ("127.0.0.1", если сети нет)

class Socket {
public:
    ~Socket() { Close(); }
    // port = 0 — любой свободный порт (для клиента). broadcast — разрешить рассылку в локальную сеть.
    bool Open(uint16_t port, bool broadcast = true);
    void Close();
    bool IsOpen() const { return fd_ >= 0; }
    uint16_t Port() const { return port_; }
    // Принять один датаграмм. Возвращает размер (0 — ничего нет).
    int Recv(uint8_t* buf, int cap, Addr& from);
    bool Send(const Addr& to, const void* data, int size);
    bool Broadcast(uint16_t port, const void* data, int size);

    // ---- Режим «сервер связи» (ретранслятор): оба участника сами подключаются к серверу-домену, проброс портов не нужен.
    // Хост регистрирует комнату (код выдаёт сервер), клиенты входят по коду. Адреса участников — «виртуальные» (ip = 254.x.x.x).
    static constexpr uint32_t kVirt = 0xFE000000u;
    void SetRelay(const Addr& relay, bool host, const std::string& code) { relay_ = relay; relayHost_ = host; code_ = code; relayT_ = 0; ready_ = false; err_ = 0; relayOn_ = true; }
    void ClearRelay() { relayOn_ = false; ready_ = false; err_ = 0; }
    bool RelayOn() const { return relayOn_; }
    bool RelayReady() const { return ready_; }
    int RelayError() const { return err_; }                    // 1 — комната не найдена
    const std::string& RelayCode() const { return code_; }
    float RelayWait() const { return waitT_; }                 // сколько секунд нет ответа от сервера связи
    void RelayTick(float dt);                                  // раз в кадр: поддерживает связь с сервером

private:
    int RecvRaw(uint8_t* buf, int cap, Addr& from);
    bool SendRaw(const Addr& to, const void* data, int size);
    Addr relay_; bool relayHost_ = false, relayOn_ = false, ready_ = false; int err_ = 0; float relayT_ = 0, waitT_ = 0; std::string code_;
    long long fd_ = -1;       // SOCKET на Windows
    uint16_t port_ = 0;
};

// ----- сериализация -----
struct Writer {
    std::vector<uint8_t> b;
    void U8(uint8_t v) { b.push_back(v); }
    void U16(uint16_t v) { U8(uint8_t(v)); U8(uint8_t(v >> 8)); }
    void U32(uint32_t v) { U16(uint16_t(v)); U16(uint16_t(v >> 16)); }
    void F32(float v) { uint32_t u; std::memcpy(&u, &v, 4); U32(u); }
    void Str(const std::string& s, size_t fixed) { for (size_t i = 0; i < fixed; ++i) U8(i < s.size() ? uint8_t(s[i]) : 0); }
};
struct Reader {
    const uint8_t* p; int n; int pos = 0; bool ok = true;
    Reader(const uint8_t* d, int size) : p(d), n(size) {}
    uint8_t U8() { if (pos + 1 > n) { ok = false; return 0; } return p[pos++]; }
    uint16_t U16() { uint16_t a = U8(); uint16_t b = U8(); return uint16_t(a | (b << 8)); }
    uint32_t U32() { uint32_t a = U16(); uint32_t b = U16(); return a | (b << 16); }
    float F32() { uint32_t u = U32(); float f; std::memcpy(&f, &u, 4); return f; }
    std::string Str(size_t fixed) { std::string s; for (size_t i = 0; i < fixed; ++i) { char c = char(U8()); if (c) s.push_back(c); } return s; }
};

} // namespace net
