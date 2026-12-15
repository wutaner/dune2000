#include "platform/net_multiplayer.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <random>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#ifndef D2K_RELAY_ONLY
#include "game/save_load.h"
#endif

namespace d2k {

namespace {

void ensure_net_subsystem_init() {
#ifdef _WIN32
    static bool initialized = false;
    if (!initialized) {
        WSADATA wsa{};
        WSAStartup(MAKEWORD(2, 2), &wsa);
        initialized = true;
    }
#endif
}

void close_raw_socket(intptr_t& fd) {
    if (fd >= 0) {
#ifdef _WIN32
        ::closesocket(static_cast<SOCKET>(fd));
#else
        ::close(static_cast<int>(fd));
#endif
        fd = -1;
    }
}

void set_socket_nonblocking(intptr_t fd) {
#ifdef _WIN32
    u_long nb = 1;
    ::ioctlsocket(static_cast<SOCKET>(fd), FIONBIO, &nb);
#else
    const int flags = ::fcntl(static_cast<int>(fd), F_GETFL, 0);
    ::fcntl(static_cast<int>(fd), F_SETFL, flags | O_NONBLOCK);
#endif
}

void sleep_short_ms(uint32_t ms) {
#ifdef _WIN32
    ::Sleep(ms);
#else
    ::usleep(ms * 1000u);
#endif
}

constexpr uint32_t kD2kControlMagic = 0x4C4D3244u;  // "D2ML" Lobby/Discovery/Relay control packet
constexpr uint32_t kD2kWireMagic    = 0x574D3244u;  // "D2MW" Westwood 168B lockstep frame packet

enum CtrlPktType : uint8_t {
    CTRL_LAN_QUERY       = 1,
    CTRL_LAN_ANNOUNCE    = 2,
    CTRL_JOIN_REQ        = 3,
    CTRL_JOIN_ACK        = 4,
    CTRL_JOIN_DENY       = 5,
    CTRL_LOBBY_STATE     = 6,
    CTRL_CLIENT_UPDATE   = 7,
    CTRL_LOBBY_CHAT      = 8,
    CTRL_KICK            = 9,
    CTRL_LEAVE           = 10,  // client -> host: free my slot; host -> clients: room closed
    CTRL_KEEPALIVE       = 11,  // client -> host lobby heartbeat (older builds ignore it)
    CTRL_REBIND          = 12,  // client -> host: [u8 side][u64 token] from JOIN_ACK; host moves the slot here
    CTRL_PUNCH           = 13,  // host <-> relayed player, sent directly: [u8 player side][u64 token][u8 heard]
    CTRL_RELAY_HELLO     = 20,
    CTRL_RELAY_WELCOME   = 21,
    CTRL_RELAY_REG_ROOM  = 22,
    CTRL_RELAY_LIST_REQ  = 23,
    CTRL_RELAY_CHAT      = 25,
    CTRL_RELAY_ROOMS     = 26,
    CTRL_RELAY_USERS     = 27,
    CTRL_RELAY_CHATLOG   = 28,
    CTRL_RELAY_REBIND    = 29,
    CTRL_RELAY_INTRO_REQ = 30,
    CTRL_RELAY_INTRO     = 31,
};

#ifndef D2K_RELAY_ONLY
// Westwood wire_msg_type constants (0x45bcc0 / 0x45c0e0, D7 Section 1.1)
constexpr uint16_t kWireStandardOrder = 0x03E8u;  // 1000
constexpr uint16_t kWireReliableAck   = 0x03E9u;  // 1001
constexpr uint16_t kWireSyncPulse     = 0x03EAu;  // 1002 (compact 0x0C)
constexpr uint16_t kWirePingEcho      = 0x03EDu;  // 1005 (compact 0x0D)
constexpr uint16_t kWireMapTransfer   = 0x03EEu;  // Custom .MAP + .INI auto-sync chunk over reliable link
constexpr uint16_t kWireRosterSnapshot = 0x03EFu; // [modern MP] final lobby roster (AI slots, spawns, teams), reliable

// System/Misc order types < 0x13 (0x45bb50 / 0x4470a0 / 0x45c740)
constexpr uint8_t kSysStartModel      = 0x05u;
constexpr uint8_t kSysWaitReadyAck    = 0x07u;
constexpr uint8_t kSysPlayerLeave     = 0x09u;
constexpr uint8_t kSysSetGameSpeed    = 0x0Bu;
constexpr uint8_t kSysDropPlayer      = 0x0Cu;   // [modern MP] host drops a silent client: side, final seq, takeover tick
constexpr uint8_t kSysInGameChatMsg   = 0x12u;
#endif  // D2K_RELAY_ONLY

void wr_u8(std::vector<uint8_t>& b, uint8_t v) { b.push_back(v); }
void wr_u16(std::vector<uint8_t>& b, uint16_t v) {
    b.push_back(static_cast<uint8_t>(v & 0xFFu));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}
void wr_u32(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back(static_cast<uint8_t>(v & 0xFFu));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    b.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    b.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}
void wr_str(std::vector<uint8_t>& b, const std::string& s, size_t max_n = 64) {
    const uint8_t n = static_cast<uint8_t>(std::min(s.size(), max_n));
    b.push_back(n);
    b.insert(b.end(), s.begin(), s.begin() + n);
}

bool rd_u8(const uint8_t* d, size_t len, size_t& off, uint8_t& out) {
    if (off + 1 > len) return false;
    out = d[off++];
    return true;
}
#ifndef D2K_RELAY_ONLY
bool rd_u16(const uint8_t* d, size_t len, size_t& off, uint16_t& out) {
    if (off + 2 > len) return false;
    out = static_cast<uint16_t>(d[off]) | (static_cast<uint16_t>(d[off + 1]) << 8);
    off += 2;
    return true;
}
#endif  // D2K_RELAY_ONLY
bool rd_u32(const uint8_t* d, size_t len, size_t& off, uint32_t& out) {
    if (off + 4 > len) return false;
    out = static_cast<uint32_t>(d[off]) |
          (static_cast<uint32_t>(d[off + 1]) << 8) |
          (static_cast<uint32_t>(d[off + 2]) << 16) |
          (static_cast<uint32_t>(d[off + 3]) << 24);
    off += 4;
    return true;
}
bool rd_str(const uint8_t* d, size_t len, size_t& off, std::string& out) {
    uint8_t n = 0;
    if (!rd_u8(d, len, off, n) || off + n > len) return false;
    out.assign(reinterpret_cast<const char*>(d + off), n);
    off += n;
    return true;
}

uint32_t step_impair_rng(uint32_t& s) {
    s = s * 1664525u + 1013904223u;
    return s;
}

std::string trim_ini(std::string s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

#ifndef D2K_RELAY_ONLY
std::string lower_ini(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool ini_bool(const std::string& v, bool def_v) {
    const std::string l = lower_ini(trim_ini(v));
    if (l == "yes" || l == "true" || l == "1" || l == "on") return true;
    if (l == "no" || l == "false" || l == "0" || l == "off") return false;
    return def_v;
}

int ini_int(const std::string& v, int def_v) {
    const std::string t = trim_ini(v);
    if (t.empty()) return def_v;
    char* end = nullptr;
    const long r = std::strtol(t.c_str(), &end, 10);
    return (end != t.c_str()) ? static_cast<int>(r) : def_v;
}
#endif  // D2K_RELAY_ONLY

#ifndef D2K_RELAY_ONLY
// Pack exact 168-byte Westwood order frame (40 + count*2 bytes on wire, Section 1.1)
std::vector<uint8_t> pack_westwood_order_frame(uint32_t rel_seq, uint16_t wire_type, const SimOrder& ord,
                                               const std::string* opt_str = nullptr) {
    std::vector<uint8_t> b;
    b.reserve(64);
    wr_u32(b, kD2kWireMagic);
    wr_u32(b, rel_seq);                                   // +0x00 reliable_seq
    wr_u16(b, wire_type);                                 // +0x04 wire_msg_type
    wr_u16(b, 0);                                         // +0x06 wire_aux
    wr_u32(b, ord.exec_tick);                             // +0x08 exec_tick / seed
    wr_u32(b, ord.order_seq);                             // +0x0C order_seq
    wr_u32(b, ord.side);                                  // +0x10 sender_dpid
    wr_u32(b, ord.param_u32);                             // +0x14 param_u32
    uint16_t count = std::min<uint16_t>(ord.unit_count, 64);
    if (opt_str) {
        count = static_cast<uint16_t>(std::min<size_t>((opt_str->size() + 2) / 2, 64));
    }
    wr_u16(b, count);                                     // +0x18 unit_count
    wr_u16(b, ord.param_u16);                             // +0x1A param_u16
    wr_u16(b, ord.target_x);                              // +0x1C target_x
    wr_u16(b, ord.target_y);                              // +0x1E target_y
    wr_u16(b, ord.target_idx);                            // +0x20 target_idx
    wr_u8(b, ord.target_side);                            // +0x22 target_side
    wr_u8(b, static_cast<uint8_t>(ord.order_type));       // +0x23 order_type
    wr_u8(b, ord.side);                                   // +0x24 side
    wr_u8(b, 0);                                          // +0x25 _pad
    if (opt_str) {
        const size_t nbytes = static_cast<size_t>(count) * 2;
        for (size_t i = 0; i < nbytes; ++i) {
            b.push_back((i < opt_str->size()) ? static_cast<uint8_t>((*opt_str)[i]) : 0u);
        }
    } else {
        for (uint16_t i = 0; i < count; ++i) {
            wr_u16(b, ord.entity_ids[i]);
        }
    }
    return b;
}
#endif  // D2K_RELAY_ONLY

}  // namespace

std::string NetEndpoint::to_string() const {
    if (tunnel_id != 0) {
        return "tunnel#" + std::to_string(tunnel_id);
    }
    ensure_net_subsystem_init();
    char ip_buf[INET6_ADDRSTRLEN] = {};
    if (is_ipv6) {
        inet_ntop(AF_INET6, addr.data(), ip_buf, sizeof(ip_buf));
        return "[" + std::string(ip_buf) + "]:" + std::to_string(port);
    }
    inet_ntop(AF_INET, addr.data(), ip_buf, sizeof(ip_buf));
    return std::string(ip_buf) + ":" + std::to_string(port);
}

bool NetEndpoint::parse(const std::string& host_port, uint16_t default_port, NetEndpoint& out) {
    ensure_net_subsystem_init();
    out = NetEndpoint{};
    std::string s = trim_ini(host_port);
    if (s.empty()) return false;

    std::string host = s;
    uint16_t p = default_port;
    if (s.front() == '[') {
        const size_t rb = s.find(']');
        if (rb == std::string::npos) return false;
        host = s.substr(1, rb - 1);
        if (rb + 1 < s.size() && s[rb + 1] == ':') {
            p = static_cast<uint16_t>(std::clamp(std::atoi(s.substr(rb + 2).c_str()), 1, 65535));
        }
    } else {
        const size_t first_col = s.find(':');
        const size_t last_col = s.rfind(':');
        if (first_col != std::string::npos && first_col == last_col) {
            host = s.substr(0, first_col);
            p = static_cast<uint16_t>(std::clamp(std::atoi(s.substr(first_col + 1).c_str()), 1, 65535));
        }
    }
    if (host.empty()) host = "127.0.0.1";

    in_addr a4{};
    if (inet_pton(AF_INET, host.c_str(), &a4) == 1) {
        out.is_ipv6 = false;
        std::memcpy(out.addr.data(), &a4, 4);
        out.port = p;
        return true;
    }
    in6_addr a6{};
    if (inet_pton(AF_INET6, host.c_str(), &a6) == 1) {
        out.is_ipv6 = true;
        std::memcpy(out.addr.data(), &a6, 16);
        out.port = p;
        return true;
    }

    addrinfo hints{};
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_family = AF_UNSPEC;
    addrinfo* res = nullptr;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &res) != 0 || !res) {
        return false;
    }
    bool ok = false;
    for (addrinfo* cur = res; cur != nullptr; cur = cur->ai_next) {
        if (cur->ai_family == AF_INET) {
            const auto* sin = reinterpret_cast<const sockaddr_in*>(cur->ai_addr);
            out.is_ipv6 = false;
            std::memcpy(out.addr.data(), &sin->sin_addr, 4);
            out.port = p;
            ok = true;
            break;
        } else if (cur->ai_family == AF_INET6 && !ok) {
            const auto* sin6 = reinterpret_cast<const sockaddr_in6*>(cur->ai_addr);
            out.is_ipv6 = true;
            std::memcpy(out.addr.data(), &sin6->sin6_addr, 16);
            out.port = p;
            ok = true;
        }
    }
    freeaddrinfo(res);
    return ok;
}

DualUdpSocket::~DualUdpSocket() {
    close();
}

void DualUdpSocket::close() {
    close_raw_socket(fd4_);
    close_raw_socket(fd6_);
    bound_port_ = 0;
    delayed_out_.clear();
}

bool DualUdpSocket::open(uint16_t port, bool enable_broadcast, bool reuse_port) {
    ensure_net_subsystem_init();
    close();
#ifdef _WIN32
    const SOCKET s4 = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s4 == INVALID_SOCKET) return false;
    fd4_ = static_cast<intptr_t>(s4);
#else
    fd4_ = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd4_ < 0) return false;
#endif

    int one = 1;
#ifdef _WIN32
    const auto raw4 = static_cast<SOCKET>(fd4_);
    setsockopt(raw4, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&one), sizeof(one));
    (void)reuse_port;
    if (enable_broadcast) setsockopt(raw4, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&one), sizeof(one));
#else
    const int raw4 = static_cast<int>(fd4_);
    setsockopt(raw4, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
#ifdef SO_REUSEPORT
    if (reuse_port) setsockopt(raw4, SOL_SOCKET, SO_REUSEPORT, &one, sizeof(one));
#endif
    if (enable_broadcast) setsockopt(raw4, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
#endif
    set_socket_nonblocking(fd4_);

    sockaddr_in sin4{};
    sin4.sin_family = AF_INET;
    sin4.sin_addr.s_addr = htonl(INADDR_ANY);
    sin4.sin_port = htons(port);
    if (::bind(raw4, reinterpret_cast<const sockaddr*>(&sin4), sizeof(sin4)) < 0) {
        close();
        return false;
    }

    socklen_t slen = sizeof(sin4);
    if (::getsockname(raw4, reinterpret_cast<sockaddr*>(&sin4), &slen) == 0) {
        bound_port_ = ntohs(sin4.sin_port);
    } else {
        bound_port_ = port;
    }

    // Best-effort companion IPv6 socket on the same port (IPV6_V6ONLY = 1)
#ifdef _WIN32
    const SOCKET s6 = ::socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
    if (s6 != INVALID_SOCKET) fd6_ = static_cast<intptr_t>(s6);
#else
    fd6_ = ::socket(AF_INET6, SOCK_DGRAM, 0);
#endif
    if (fd6_ >= 0) {
#ifdef _WIN32
        const auto raw6 = static_cast<SOCKET>(fd6_);
        setsockopt(raw6, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char*>(&one), sizeof(one));
        setsockopt(raw6, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&one), sizeof(one));
#else
        const int raw6 = static_cast<int>(fd6_);
        setsockopt(raw6, IPPROTO_IPV6, IPV6_V6ONLY, &one, sizeof(one));
        setsockopt(raw6, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
#ifdef SO_REUSEPORT
        if (reuse_port) setsockopt(raw6, SOL_SOCKET, SO_REUSEPORT, &one, sizeof(one));
#endif
#endif
        set_socket_nonblocking(fd6_);
        sockaddr_in6 sin6{};
        sin6.sin6_family = AF_INET6;
        sin6.sin6_addr = in6addr_any;
        sin6.sin6_port = htons(bound_port_);
        if (::bind(raw6, reinterpret_cast<const sockaddr*>(&sin6), sizeof(sin6)) < 0) {
            close_raw_socket(fd6_);
        }
    }
    return true;
}

void DualUdpSocket::configure_tunnel(const NetEndpoint& relay_server, uint16_t local_tunnel_id) {
    tunnel_ep_ = relay_server;
    tunnel_ep_.tunnel_id = 0;
    local_tunnel_id_ = local_tunnel_id;
    use_tunnel_ = (local_tunnel_id != 0 && tunnel_ep_.port != 0);
}

bool DualUdpSocket::send_raw(const NetEndpoint& ep, const uint8_t* data, size_t len) {
    if (!data || len == 0) return false;
    // CnCNet5 4-byte [u16 sender_id, u16 dest_id] network-byte-order tunnel header (Section 2.2)
    if (use_tunnel_ && ep.tunnel_id != 0) {
        for (const auto& r : routes_) {
            if (r.tid == ep.tunnel_id && r.send_direct) {
                if (debug_block_direct) return true;
                return send_raw(r.ep, data, len);   // r.ep has no tunnel id: sent as it is
            }
        }
        std::vector<uint8_t> wrapped(4 + len);
        const uint16_t s_be = htons(local_tunnel_id_);
        const uint16_t d_be = htons(ep.tunnel_id);
        std::memcpy(wrapped.data() + 0, &s_be, 2);
        std::memcpy(wrapped.data() + 2, &d_be, 2);
        std::memcpy(wrapped.data() + 4, data, len);
        return send_raw(tunnel_ep_, wrapped.data(), wrapped.size());
    }
    if (ep.is_ipv6) {
        if (fd6_ < 0) return false;
        sockaddr_in6 sin6{};
        sin6.sin6_family = AF_INET6;
        std::memcpy(&sin6.sin6_addr, ep.addr.data(), 16);
        sin6.sin6_port = htons(ep.port);
#ifdef _WIN32
        return ::sendto(static_cast<SOCKET>(fd6_), reinterpret_cast<const char*>(data), static_cast<int>(len), 0,
                        reinterpret_cast<const sockaddr*>(&sin6), sizeof(sin6)) >= 0;
#else
        return ::sendto(static_cast<int>(fd6_), data, len, 0,
                        reinterpret_cast<const sockaddr*>(&sin6), sizeof(sin6)) >= 0;
#endif
    }
    if (fd4_ < 0) return false;
    sockaddr_in sin4{};
    sin4.sin_family = AF_INET;
    std::memcpy(&sin4.sin_addr, ep.addr.data(), 4);
    sin4.sin_port = htons(ep.port);
#ifdef _WIN32
    return ::sendto(static_cast<SOCKET>(fd4_), reinterpret_cast<const char*>(data), static_cast<int>(len), 0,
                    reinterpret_cast<const sockaddr*>(&sin4), sizeof(sin4)) >= 0;
#else
    return ::sendto(static_cast<int>(fd4_), data, len, 0,
                    reinterpret_cast<const sockaddr*>(&sin4), sizeof(sin4)) >= 0;
#endif
}

void DualUdpSocket::flush_delayed(uint64_t now_ms) {
    if (delayed_out_.empty()) return;
    for (size_t i = 0; i < delayed_out_.size();) {
        if (now_ms >= delayed_out_[i].deliver_ms) {
            send_raw(delayed_out_[i].dest, delayed_out_[i].data.data(), delayed_out_[i].data.size());
            delayed_out_.erase(delayed_out_.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
}

bool DualUdpSocket::send_to(const NetEndpoint& ep, const uint8_t* data, size_t len, uint64_t now_ms) {
    if (impairment_.enabled && now_ms > 0) {
        if (impairment_.drop_pct > 0 && (step_impair_rng(impairment_.rng_state) % 100u) < impairment_.drop_pct) {
            return true;
        }
        uint64_t delay = 0;
        if (impairment_.max_jitter_ms > 0) {
            delay += step_impair_rng(impairment_.rng_state) % (impairment_.max_jitter_ms + 1u);
        }
        if (impairment_.reorder_pct > 0 && (step_impair_rng(impairment_.rng_state) % 100u) < impairment_.reorder_pct) {
            delay += 15u;
        }
        if (delay > 0) {
            delayed_out_.push_back(DelayedPacket{now_ms + delay, ep, std::vector<uint8_t>(data, data + len)});
            return true;
        }
    }
    return send_raw(ep, data, len);
}

bool lan_iface_name_is_virtual(const std::string& name) {
    static const char* kPrefixes[] = {"utun", "tun", "tap", "ppp", "ipsec", "gif", "stf", "wg", "zt", "awdl", "llw"};
    for (const char* p : kPrefixes) {
        if (name.compare(0, std::strlen(p), p) == 0) return true;
    }
    return false;
}

bool ipv4_is_proxy_virtual(const std::array<uint8_t, 4>& a) {
    return a[0] == 198 && (a[1] & 0xfeu) == 18;   // 198.18.0.0/15 (benchmark range used by proxy TUN adapters)
}

std::vector<LocalIfaceV4> local_ipv4_interfaces() {
    std::vector<LocalIfaceV4> out;
    auto add = [&](uint32_t addr_be, uint32_t mask_be, bool lan_capable) {
        LocalIfaceV4 f;
        const uint32_t bc_be = addr_be | ~mask_be;
        std::memcpy(f.addr.data(), &addr_be, 4);
        std::memcpy(f.mask.data(), &mask_be, 4);
        std::memcpy(f.bcast.data(), &bc_be, 4);
        f.lan = lan_capable && f.addr[0] != 127 && !ipv4_is_proxy_virtual(f.addr) && mask_be != 0xffffffffu;
        for (const auto& e : out) {
            if (e.addr == f.addr) return;
        }
        out.push_back(f);
    };
#ifdef _WIN32
    ensure_net_subsystem_init();
    ULONG sz = 16 * 1024;
    std::vector<uint8_t> buf;
    ULONG rc = ERROR_BUFFER_OVERFLOW;
    for (int tries = 0; tries < 3 && rc == ERROR_BUFFER_OVERFLOW; ++tries) {
        buf.resize(sz);
        rc = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                  nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()), &sz);
    }
    if (rc != NO_ERROR) return out;
    for (auto* ad = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()); ad; ad = ad->Next) {
        if (ad->OperStatus != IfOperStatusUp) continue;
        const bool lan_type = ad->IfType != IF_TYPE_SOFTWARE_LOOPBACK && ad->IfType != IF_TYPE_TUNNEL &&
                              ad->IfType != IF_TYPE_PPP && ad->IfType != IF_TYPE_PROP_VIRTUAL;
        for (auto* ua = ad->FirstUnicastAddress; ua; ua = ua->Next) {
            if (!ua->Address.lpSockaddr || ua->Address.lpSockaddr->sa_family != AF_INET) continue;
            const auto* sin = reinterpret_cast<const sockaddr_in*>(ua->Address.lpSockaddr);
            const unsigned pl = std::min<unsigned>(32u, ua->OnLinkPrefixLength);
            const uint32_t mask_host = (pl == 0) ? 0u : (0xffffffffu << (32u - pl));
            add(sin->sin_addr.s_addr, htonl(mask_host), lan_type);
        }
    }
#else
    ifaddrs* ifs = nullptr;
    if (::getifaddrs(&ifs) != 0) return out;
    for (ifaddrs* it = ifs; it; it = it->ifa_next) {
        if (!it->ifa_addr || it->ifa_addr->sa_family != AF_INET || !it->ifa_netmask) continue;
        if ((it->ifa_flags & IFF_UP) == 0) continue;
        const bool lan_flags = (it->ifa_flags & IFF_BROADCAST) != 0 && (it->ifa_flags & IFF_LOOPBACK) == 0 &&
                               (it->ifa_flags & IFF_POINTOPOINT) == 0 && (it->ifa_flags & IFF_RUNNING) != 0 &&
                               !lan_iface_name_is_virtual(it->ifa_name ? it->ifa_name : "");
        add(reinterpret_cast<const sockaddr_in*>(it->ifa_addr)->sin_addr.s_addr,
            reinterpret_cast<const sockaddr_in*>(it->ifa_netmask)->sin_addr.s_addr, lan_flags);
    }
    ::freeifaddrs(ifs);
#endif
    return out;
}

bool DualUdpSocket::broadcast_lan(uint16_t port, const uint8_t* data, size_t len) {
    if (fd4_ < 0 || !data || len == 0) return false;
    auto send4 = [&](uint32_t addr_be) {
        sockaddr_in to{};
        to.sin_family = AF_INET;
        to.sin_addr.s_addr = addr_be;
        to.sin_port = htons(port);
#ifdef _WIN32
        return ::sendto(static_cast<SOCKET>(fd4_), reinterpret_cast<const char*>(data), static_cast<int>(len), 0,
                        reinterpret_cast<const sockaddr*>(&to), sizeof(to)) >= 0;
#else
        return ::sendto(static_cast<int>(fd4_), data, len, 0, reinterpret_cast<const sockaddr*>(&to), sizeof(to)) >= 0;
#endif
    };
    // Directed broadcast on each real LAN card: with a proxy's TUN adapter holding the default route,
    // 255.255.255.255 would go into the tunnel and never reach the other machines.
    int sent = 0;
    for (const auto& f : local_ipv4_interfaces()) {
        if (!f.lan) continue;
        uint32_t bc = 0;
        std::memcpy(&bc, f.bcast.data(), 4);
        if (send4(bc)) ++sent;
    }
    if (sent == 0) send4(htonl(INADDR_BROADCAST));
    return send4(htonl(INADDR_LOOPBACK));
}

int DualUdpSocket::recv_from(NetEndpoint& out_from, uint8_t* buf, size_t max_len, uint64_t now_ms) {
    if (now_ms > 0) flush_delayed(now_ms);
    auto unwrap_tunnel_if_needed = [&](int n) -> int {
        last_raw_from_ = out_from;
        for (const auto& r : routes_) {
            if (out_from == r.ep) {
                if (debug_block_direct) return 0;
                out_from = NetEndpoint{};
                out_from.tunnel_id = r.tid;
                out_from.port = tunnel_ep_.port;
                return n;
            }
        }
        if (use_tunnel_ && out_from == tunnel_ep_ && n > 4) {
            uint32_t m0 = 0;
            std::memcpy(&m0, buf, 4);
            if (m0 != kD2kControlMagic && m0 != kD2kWireMagic) {
                uint16_t src_be = 0;
                std::memcpy(&src_be, buf, 2);
                out_from = NetEndpoint{};
                out_from.tunnel_id = ntohs(src_be);
                out_from.port = tunnel_ep_.port;
                std::memmove(buf, buf + 4, static_cast<size_t>(n - 4));
                return n - 4;
            }
        }
        return n;
    };
    if (fd4_ >= 0) {
        sockaddr_in sin4{};
        socklen_t slen = sizeof(sin4);
#ifdef _WIN32
        const int n = ::recvfrom(static_cast<SOCKET>(fd4_), reinterpret_cast<char*>(buf), static_cast<int>(max_len), 0,
                                 reinterpret_cast<sockaddr*>(&sin4), &slen);
#else
        const int n = static_cast<int>(::recvfrom(static_cast<int>(fd4_), buf, max_len, 0,
                                                  reinterpret_cast<sockaddr*>(&sin4), &slen));
#endif
        if (n > 0) {
            out_from = NetEndpoint{};
            out_from.is_ipv6 = false;
            std::memcpy(out_from.addr.data(), &sin4.sin_addr, 4);
            out_from.port = ntohs(sin4.sin_port);
            return unwrap_tunnel_if_needed(n);
        }
    }
    if (fd6_ >= 0) {
        sockaddr_in6 sin6{};
        socklen_t slen = sizeof(sin6);
#ifdef _WIN32
        const int n = ::recvfrom(static_cast<SOCKET>(fd6_), reinterpret_cast<char*>(buf), static_cast<int>(max_len), 0,
                                 reinterpret_cast<sockaddr*>(&sin6), &slen);
#else
        const int n = static_cast<int>(::recvfrom(static_cast<int>(fd6_), buf, max_len, 0,
                                                  reinterpret_cast<sockaddr*>(&sin6), &slen));
#endif
        if (n > 0) {
            out_from = NetEndpoint{};
            out_from.is_ipv6 = true;
            std::memcpy(out_from.addr.data(), &sin6.sin6_addr, 16);
            out_from.port = ntohs(sin6.sin6_port);
            return unwrap_tunnel_if_needed(n);
        }
    }
    return -1;
}

#ifndef D2K_RELAY_ONLY
// ============================================================================
// Section 2.2 & 2.3: spawn.ini Parser & stats.dmp Writer (0x8d2fe0 / 0x8d3660)
// ============================================================================
bool parse_spawn_ini(const std::string& path, SpawnIniConfig& out) {
    std::ifstream f(path);
    if (!f) return false;
    out = SpawnIniConfig{};
    for (int a = 0; a < 8; ++a) {
        for (int b = 0; b < 8; ++b) {
            out.alliances[a][b] = (a == b) ? 0u : 1u;
        }
    }

    std::string sec;
    std::string line;
    while (std::getline(f, line)) {
        const size_t semi = line.find(';');
        if (semi != std::string::npos) line.erase(semi);
        line = trim_ini(line);
        if (line.empty()) continue;
        if (line.front() == '[' && line.back() == ']') {
            sec = lower_ini(trim_ini(line.substr(1, line.size() - 2)));
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = lower_ini(trim_ini(line.substr(0, eq)));
        const std::string val = trim_ini(line.substr(eq + 1));

        auto multi_idx = [&]() -> int {
            if (key.size() == 6 && key.rfind("multi", 0) == 0 && key[5] >= '1' && key[5] <= '8') {
                return key[5] - '1';
            }
            return -1;
        };

        if (sec == "settings") {
            if (key == "scenario") {
                std::string s = val;
                const size_t slash = s.find_last_of("/\\");
                if (slash != std::string::npos) s = s.substr(slash + 1);
                const size_t dot = s.rfind('.');
                if (dot != std::string::npos) s = s.substr(0, dot);
                if (!s.empty() && s.front() == '_') s.erase(0, 1);
                for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                if (s == "SPAWN") s = "2PLAY1";
                out.scenario = s.empty() ? "2PLAY1" : s;
            } else if (key == "scenarioname") out.scenario_name = val;
            else if (key == "seed") out.seed = static_cast<uint32_t>(ini_int(val, 12345));
            else if (key == "gamespeed") {
                const int gs = ini_int(val, 75);
                static constexpr int kCncSpeedMap[7] = {100, 90, 75, 60, 45, 30, 20};
                out.game_speed = (gs >= 0 && gs <= 6) ? kCncSpeedMap[gs] : std::clamp(gs, 15, 100);
            } else if (key == "mysideid" || key == "sideid") out.my_side_id = std::clamp(ini_int(val, 0), 0, 7);
            else if (key == "issingleplayer") out.is_single_player = ini_bool(val, false);
            else if (key == "difficultylevel") out.difficulty = std::clamp(ini_int(val, 1), 0, 2);
            else if (key == "missionnumber") out.mission_number = std::clamp(ini_int(val, 0), 0, 9);
            else if (key == "name") out.player_name = val.substr(0, 14);
            else if (key == "side" || key == "house") out.player_house = std::clamp(ini_int(val, 0), 0, 2);
            else if (key == "color") out.player_color = std::clamp(ini_int(val, 0), 0, 7);
            else if (key == "handicap") out.player_handicap = std::clamp(ini_int(val, 1), 0, 2);
            else if (key == "credits" || key == "startingcredits") out.credits = std::clamp(ini_int(val, 7000), 0, 50000);
            else if (key == "techlevel") out.tech_level = std::clamp(ini_int(val, 7), 1, 7);
            else if (key == "unitcount") out.unit_count = std::clamp(ini_int(val, 2), 0, 10);
            else if (key == "aiplayers") out.ai_players = std::clamp(ini_int(val, 0), 0, 7);
            else if (key == "crates") out.crates = ini_bool(val, true);
            else if (key == "worms") out.worms = std::clamp(ini_int(val, 1), 0, 3);
            else if (key == "port") out.local_port = static_cast<uint16_t>(std::clamp(ini_int(val, kDefaultMpGamePort), 1, 65535));
            else if (key == "host") out.is_host = ini_bool(val, true);
            else if (key == "islan") out.is_lan = ini_bool(val, true);
            else if (key == "forcedalliances" || key == "allowaialliances") out.forced_alliances = ini_bool(val, false);
            else if (key == "randomspawns") out.random_spawns = ini_bool(val, true);
        } else if (sec == "spawnlocations") {
            const int m = multi_idx();
            if (m >= 0) out.spawn_locations[m] = std::clamp(ini_int(val, -1), -1, 7);
        } else if (sec == "housecountries") {
            const int m = multi_idx();
            if (m >= 0) out.house_countries[m] = std::clamp(ini_int(val, 0), 0, 2);
        } else if (sec == "housecolors") {
            const int m = multi_idx();
            if (m >= 0) out.house_colors[m] = std::clamp(ini_int(val, m), 0, 7);
        } else if (sec == "househandicaps") {
            const int m = multi_idx();
            if (m >= 0) out.house_handicaps[m] = std::clamp(ini_int(val, 1), 0, 2);
        } else if (sec == "isspectator") {
            const int m = multi_idx();
            if (m >= 0) out.is_spectator[m] = ini_bool(val, false);
        } else if (sec == "tunnel") {
            if (key == "ip") { out.tunnel_ip = val; out.has_tunnel = !val.empty(); }
            else if (key == "port") out.tunnel_port = static_cast<uint16_t>(std::clamp(ini_int(val, 0), 0, 65535));
            else if (key == "id") out.tunnel_id = static_cast<uint16_t>(std::clamp(ini_int(val, 0), 0, 65535));
        } else if (sec.size() == 6 && sec.rfind("other", 0) == 0 && sec[5] >= '1' && sec[5] <= '7') {
            const int idx = sec[5] - '1';
            auto& o = out.others[idx];
            o.present = true;
            if (key == "name") o.name = val.substr(0, 14);
            else if (key == "side" || key == "house") o.side_house = std::clamp(ini_int(val, 0), 0, 2);
            else if (key == "color") o.color = std::clamp(ini_int(val, 0), 0, 7);
            else if (key == "ip") o.ip = val;
            else if (key == "port") o.port = static_cast<uint16_t>(std::clamp(ini_int(val, 0), 0, 65535));
        } else if (sec.size() == 16 && sec.rfind("multi", 0) == 0 && sec.substr(6) == "_alliances" &&
                   sec[5] >= '1' && sec[5] <= '8') {
            const int a = sec[5] - '1';
            const int b = ini_int(val, -1);
            if (b >= 0 && b < 8) {
                out.forced_alliances = true;
                out.alliances[a][b] = 0u;
                out.alliances[b][a] = 0u;
            }
        }
    }
    return true;
}

bool write_stats_dmp(const std::string& path, const GameWorld& world, int end_reason,
                     int human_count, int ai_count, int start_credits, int start_units, int tech_level) {
    std::ofstream os(path, std::ios::binary);
    if (!os) return false;

    // 4-byte Westwood stats packet version header (0x00000001 big-endian)
    const uint8_t hdr[4] = {0, 0, 0, 1};
    os.write(reinterpret_cast<const char*>(hdr), 4);

    auto write_be16 = [&](uint16_t v) {
        const uint8_t b[2] = {static_cast<uint8_t>((v >> 8) & 0xFFu), static_cast<uint8_t>(v & 0xFFu)};
        os.write(reinterpret_cast<const char*>(b), 2);
    };
    auto write_be32 = [&](uint32_t v) {
        const uint8_t b[4] = {
            static_cast<uint8_t>((v >> 24) & 0xFFu),
            static_cast<uint8_t>((v >> 16) & 0xFFu),
            static_cast<uint8_t>((v >> 8) & 0xFFu),
            static_cast<uint8_t>(v & 0xFFu),
        };
        os.write(reinterpret_cast<const char*>(b), 4);
    };
    auto tag_u32 = [&](const char tag[4], uint32_t v) {
        os.write(tag, 4);
        write_be16(6);   // Westwood FIELDTYPE_UNSIGNED_LONG = 6
        write_be16(4);
        write_be32(v);
    };
    auto tag_str = [&](const char tag[4], const std::string& s) {
        os.write(tag, 4);
        write_be16(7);   // Westwood FIELDTYPE_STRING = 7
        const uint16_t raw_len = static_cast<uint16_t>(s.size() + 1);
        write_be16(raw_len);
        os.write(s.c_str(), static_cast<std::streamsize>(raw_len));
        const size_t pad = (4u - (raw_len & 3u)) & 3u;
        for (size_t k = 0; k < pad; ++k) os.put('\0');
    };

    tag_u32("TIME", world.tick / 20u);
    tag_u32("GMTP", world.is_multiplayer ? 2u : (world.is_skirmish ? 1u : 0u));
    tag_u32("GSID", world.player_side());
    tag_u32("PLRS", static_cast<uint32_t>(std::max(1, human_count)));
    tag_u32("AIPL", static_cast<uint32_t>(std::max(0, ai_count)));
    tag_u32("FINI", (world.outcome != MissionOutcome::Playing) ? 1u : 0u);
    tag_u32("ENDS", static_cast<uint32_t>(end_reason));
    tag_u32("CMPN", static_cast<uint32_t>(std::max(0, world.mission.mission_number)));
    tag_str("SCRN", world.mission.mission_name.empty() ? world.mission.mission_id : world.mission.mission_name);
    tag_u32("CRED", static_cast<uint32_t>(std::max(0, start_credits)));
    tag_u32("UNIT", static_cast<uint32_t>(std::max(0, start_units)));
    tag_u32("TECH", static_cast<uint32_t>(std::max(1, tech_level)));
    tag_u32("CRAT", world.crates_enabled ? 1u : 0u);
    tag_u32("WORM", static_cast<uint32_t>(std::max(0, world.worms_level)));
    tag_str("ACCN", world.side_names[world.player_side()].empty() ? "Commander" : world.side_names[world.player_side()]);

    for (int i = 0; i < 8; ++i) {
        if (!world.side_active[i] && world.side_units_total[i] == 0 && world.side_buildings_built[i] == 0) continue;
        const char ch = static_cast<char>('0' + i);
        auto mk = [&](const char pfx[3]) {
            char t[4] = {pfx[0], pfx[1], pfx[2], ch};
            return std::array<char, 4>{t[0], t[1], t[2], t[3]};
        };
        const std::string sname = !world.side_names[i].empty()
                                      ? world.side_names[i]
                                      : (world.side_is_human[i] ? ("Player" + std::to_string(i + 1)) : "Computer");
        tag_str(mk("NAM").data(), sname);
        tag_u32(mk("SID").data(), world.mission.side_house[i] % 3u);
        tag_u32(mk("COL").data(), world.mission.side_color[i] & 7u);
        tag_u32(mk("HND").data(), world.side_handicap[i] % 3u);
        tag_u32(mk("UNL").data(), static_cast<uint32_t>(world.side_casualties[i]));
        tag_u32(mk("UNK").data(), static_cast<uint32_t>(world.side_enemy_units_killed[i]));
        tag_u32(mk("UNB").data(), static_cast<uint32_t>(world.side_units_built[i]));
        tag_u32(mk("BLL").data(), static_cast<uint32_t>(world.side_buildings_lost[i]));
        tag_u32(mk("BLK").data(), static_cast<uint32_t>(world.side_enemy_bldgs_killed[i]));
        tag_u32(mk("BLB").data(), static_cast<uint32_t>(world.side_buildings_built[i]));
        tag_u32(mk("CRD").data(), static_cast<uint32_t>(std::max<int32_t>(0, world.economy[i].total_credits())));
        tag_u32(mk("HRV").data(), static_cast<uint32_t>(std::max<int32_t>(0, world.economy[i].total_harvested)));
    }
    return static_cast<bool>(os);
}

// ============================================================================
// LockstepSession Implementation
// ============================================================================
LockstepSession::LockstepSession() = default;
LockstepSession::~LockstepSession() {
    shutdown();
}

void LockstepSession::shutdown() {
    sock_.close();
    lan_disc_sock_.close();
    mode_ = MpTransportMode::None;
    stage_ = MpSessionStage::Idle;
    is_host_ = false;
    local_side_ = 0;
    match_launch_pending_ = false;
    pending_start_received_ = false;
    expected_map_chunks_ = 0;
    rx_map_code_.clear();
    rx_map_chunks_.clear();
    has_forced_alliances_ = false;
    use_modern_ai_ = false;
    ai_difficulty_ = 1;
    fixed_spawns_.fill(-1);
    slots_ = {};
    rooms_.clear();
    relay_users_.clear();
    relay_users_total_ = 0;
    rebind_token_ = 0;
    punch_ = {};
    sock_.set_direct_routes({});
    relay_pages_.clear();
    relay_next_page_ = 0;
    lobby_chat_.clear();
    unacked_.clear();
    sent_order_seq_.fill(0);
    expected_order_seq_.fill(1);
    cleared_until_tick_.fill(0);
    for (auto& v : remote_out_of_order_) v.clear();
    sync_ring_.fill(SyncRingEntry{});
    sync_ring_head_ = 0;
    last_completed_tick_ = 0;
    oos_tick_ = 0;
    oos_reason_ = 0;
    oos_peer_side_ = 0;
    oos_local_crc32_ = 0;
    oos_remote_crc32_ = 0;
    stall_start_ms_ = 0;
    stall_elapsed_ms_ = 0;
    last_lobby_state_ms_ = 0;
    roster_snapshot_ok_ = false;
    ai_spawn_.fill(-1);
    ai_team_.fill(0);
    ai_house_.fill(0xFFu);
    lobby_rules_rev_ = 0;
    client_edit_seq_ = 0;
    client_acked_seq_ = 0;
    last_client_update_ms_ = 0;
}

void LockstepSession::announce_lobby_leave() {
    if (!sock_.is_open()) return;
    std::vector<uint8_t> p;
    wr_u32(p, kD2kControlMagic);
    wr_u8(p, CTRL_LEAVE);
    for (int rep = 0; rep < 3; ++rep) {   // unreliable control packet: send a few copies
        if (is_host_ && stage_ == MpSessionStage::HostingLobby) {
            for (int i = 1; i < 8; ++i) {
                if (slots_[i].occupied && !slots_[i].is_ai && slots_[i].endpoint.valid()) {
                    sock_.send_to(slots_[i].endpoint, p.data(), p.size());
                }
            }
        } else if (!is_host_ && (stage_ == MpSessionStage::ClientInLobby || stage_ == MpSessionStage::JoiningLobby) &&
                   host_ep_.valid()) {
            sock_.send_to(host_ep_, p.data(), p.size());
        }
    }
}

void LockstepSession::leave_and_flush(GameWorld* world, const GameData* gd, AudioEngine* audio,
                                      uint64_t (*now_fn)()) {
    if (stage_ == MpSessionStage::Idle) return;
    if (stage_ == MpSessionStage::InGameLockstep || stage_ == MpSessionStage::StartingHandshake) {
        leave_match(false, world, gd, audio);
        // give the reliable leave a moment to be acknowledged so the others do not stall for 30 s
        if (now_fn) {
            const uint64_t t0 = now_fn();
            while (!unacked_.empty() && now_fn() < t0 + 400u) {
                pump_network(now_fn(), nullptr, nullptr, nullptr);
                sleep_short_ms(5);
            }
        }
    } else {
        announce_lobby_leave();
    }
    shutdown();
}

bool LockstepSession::is_colour_taken(uint8_t swatch, int ignore_slot) const {
    const uint8_t sw = swatch % 8u;
    for (int i = 0; i < 8; ++i) {
        if (i == ignore_slot) continue;
        if (slots_[i].occupied && !slots_[i].is_ai && (slots_[i].colour % 8u) == sw) {
            return true;
        }
    }
    return false;
}

void LockstepSession::set_local_identity(const std::string& name, uint8_t house, uint8_t colour) {
    local_name_ = name.empty() ? "Commander" : name.substr(0, 14);
    local_house_ = house % 3u;
    uint8_t req_col = colour % 8u;
    if (local_side_ < 8 && slots_[local_side_].occupied) {
        if ((stage_ == MpSessionStage::HostingLobby || stage_ == MpSessionStage::ClientInLobby) &&
            is_colour_taken(req_col, static_cast<int>(local_side_))) {
            req_col = slots_[local_side_].colour % 8u;
        }
        local_colour_ = req_col;
        slots_[local_side_].name = local_name_;
        slots_[local_side_].house = local_house_;
        slots_[local_side_].colour = local_colour_;
        if (!is_host_ && stage_ == MpSessionStage::ClientInLobby && host_ep_.valid()) {
            ++client_edit_seq_;
            send_client_update();
        } else if (is_host_ && stage_ == MpSessionStage::HostingLobby) {
            broadcast_lobby_state(0);
        }
    } else {
        local_colour_ = req_col;
    }
}

bool LockstepSession::start_lan_browser(const std::string& player_name, uint8_t house, uint8_t colour,
                                        uint16_t discovery_port) {
    shutdown();
    local_name_ = player_name.empty() ? "Commander" : player_name.substr(0, 14);
    local_house_ = house % 3u;
    local_colour_ = colour % 8u;
    discovery_port_ = discovery_port;
    if (!sock_.open(0, true, true)) return false;
    lan_disc_sock_.open(discovery_port, true, true);
    mode_ = MpTransportMode::Lan;
    stage_ = MpSessionStage::BrowsingLan;

    std::vector<uint8_t> q;
    wr_u32(q, kD2kControlMagic);
    wr_u8(q, CTRL_LAN_QUERY);
    sock_.broadcast_lan(discovery_port_, q.data(), q.size());
    return true;
}

bool LockstepSession::connect_internet_relay(const std::string& relay_host_port, const std::string& handle,
                                             const std::string& password, uint8_t house, uint8_t colour) {
    shutdown();
    local_name_ = handle.empty() ? "Commander" : handle.substr(0, 14);
    local_house_ = house % 3u;
    local_colour_ = colour % 8u;
    if (!NetEndpoint::parse(relay_host_port, kDefaultMpRelayPort, relay_ep_)) return false;
    if (!sock_.open(0, false, false)) return false;

    mode_ = MpTransportMode::InternetRelay;
    stage_ = MpSessionStage::BrowsingInternet;
    relay_cookie_ = 0;
    relay_key_ = 0;
    relay_password_ = password.substr(0, 24);
    send_relay_hello(0);
    return true;
}

// Relay protocol: platform/relay_core.h. HELLO is repeated (with the cookie once the relay sent one) until a
// WELCOME brings the tunnel id.
void LockstepSession::relay_head(std::vector<uint8_t>& p, uint8_t type) const {
    wr_u32(p, kD2kControlMagic);
    wr_u8(p, type);
    wr_u32(p, relay_cookie_);
}

void LockstepSession::send_relay_hello(uint64_t now_ms) {
    std::vector<uint8_t> p;
    wr_u32(p, kD2kControlMagic);
    wr_u8(p, CTRL_RELAY_HELLO);
    wr_str(p, local_name_, 14);
    wr_str(p, relay_password_, 24);
    wr_u32(p, relay_cookie_);   // 0 at first
    wr_u32(p, allow_direct_ ? 1u : 0u);   // flags; also keeps a HELLO as big as the WELCOME it asks for
    sock_.send_to(relay_ep_, p.data(), p.size(), now_ms);
}

void LockstepSession::send_relay_room(uint8_t humans, bool in_progress, uint64_t now_ms) {
    std::vector<uint8_t> r;
    relay_head(r, CTRL_RELAY_REG_ROOM);
    wr_u32(r, room_id_);
    wr_u8(r, humans);
    wr_u8(r, static_cast<uint8_t>(max_players_));
    wr_u8(r, password_.empty() ? 0u : 1u);
    wr_u8(r, in_progress ? 1u : 0u);
    wr_str(r, room_name_, 28);
    wr_str(r, local_name_, 14);
    wr_str(r, map_code_, 16);
    sock_.send_to(relay_ep_, r.data(), r.size(), now_ms);
}

bool LockstepSession::host_room(MpTransportMode mode, const std::string& room_name, const std::string& host_name,
                                uint8_t house, uint8_t colour, const std::string& map_code, uint8_t max_players,
                                const std::string& password, uint16_t listen_port) {
    const NetEndpoint saved_relay = relay_ep_;
    const uint16_t saved_tid = sock_.local_tunnel_id();
    const bool keep_relay_sock = (mode == MpTransportMode::InternetRelay && sock_.is_open() && saved_tid != 0);

    if (!keep_relay_sock) {
        shutdown();
        if (!sock_.open(listen_port, true, true)) {
            if (listen_port != 0 && !sock_.open(0, true, true)) return false;
        }
        if (mode == MpTransportMode::Lan && sock_.bound_port() != kDefaultMpGamePort) {
            lan_disc_sock_.open(kDefaultMpGamePort, true, true);
        }
    } else {
        rooms_.clear();
        unacked_.clear();
        slots_ = {};
        ai_spawn_.fill(-1);
        ai_team_.fill(0);
        ai_house_.fill(0xFFu);
        lobby_rules_rev_ = 0;
    }

    mode_ = mode;
    if (keep_relay_sock) {
        relay_ep_ = saved_relay;
        sock_.configure_tunnel(relay_ep_, saved_tid);
    }
    stage_ = MpSessionStage::HostingLobby;
    is_host_ = true;
    local_side_ = 0;
    {
        // a relay keeps a room id for the host that registered it first, so make clashes unlikely
        std::random_device rd;
        room_id_ = rd() ^ static_cast<uint32_t>(std::time(nullptr)) ^ (static_cast<uint32_t>(sock_.bound_port()) << 16);
    }
    room_name_ = room_name.empty() ? (host_name + "'s Game") : room_name.substr(0, 28);
    password_ = password;
    local_name_ = host_name.empty() ? "Commander" : host_name.substr(0, 14);
    local_house_ = house % 3u;
    local_colour_ = colour % 8u;
    map_code_ = map_code.empty() ? "2PLAY1" : map_code;
    use_modern_ai_ = false;
    ai_difficulty_ = 1;
    max_players_ = std::clamp<int>(max_players, 2, 8);
    discovery_port_ = kDefaultMpGamePort;

    auto& hs = slots_[0];
    hs.occupied = true;
    hs.is_host = true;
    hs.accepted = true;
    hs.house = local_house_;
    hs.colour = local_colour_;
    hs.handicap = 1;
    hs.name = local_name_;

    if (mode_ == MpTransportMode::InternetRelay && relay_ep_.valid()) send_relay_room(1, false, 0);
    return true;
}

bool LockstepSession::join_room(const DiscoveredRoom& room, const std::string& player_name,
                                uint8_t house, uint8_t colour, const std::string& password) {
    if (room.is_internet_room && mode_ == MpTransportMode::InternetRelay && sock_.using_tunnel()) {
        host_ep_ = NetEndpoint{};
        host_ep_.tunnel_id = room.host_tunnel_id;
        host_ep_.port = relay_ep_.port;
    } else {
        shutdown();
        if (!sock_.open(0, true, false)) return false;
        mode_ = MpTransportMode::Lan;
        host_ep_ = room.host_ep;
    }

    is_host_ = false;
    local_name_ = player_name.empty() ? "Commander" : player_name.substr(0, 14);
    local_house_ = house % 3u;
    local_colour_ = colour % 8u;
    password_ = password;
    lobby_rules_rev_ = 0;
    client_edit_seq_ = 0;
    client_acked_seq_ = 0;
    last_client_update_ms_ = 0;
    stage_ = MpSessionStage::JoiningLobby;

    std::vector<uint8_t> req;
    wr_u32(req, kD2kControlMagic);
    wr_u8(req, CTRL_JOIN_REQ);
    wr_u8(req, local_house_);
    wr_u8(req, local_colour_);
    wr_str(req, local_name_, 14);
    wr_str(req, password_, 24);
    wr_u8(req, allow_direct_ ? 1u : 0u);
    sock_.send_to(host_ep_, req.data(), req.size());
    return true;
}

bool LockstepSession::join_direct_ip(const std::string& host_port, const std::string& player_name,
                                     uint8_t house, uint8_t colour, const std::string& password,
                                     uint16_t local_bind_port) {
    shutdown();
    if (!NetEndpoint::parse(host_port, kDefaultMpGamePort, host_ep_)) return false;
    if (!sock_.open(local_bind_port, false, false)) return false;
    mode_ = MpTransportMode::DirectIp;
    is_host_ = false;
    local_name_ = player_name.empty() ? "Commander" : player_name.substr(0, 14);
    local_house_ = house % 3u;
    local_colour_ = colour % 8u;
    password_ = password;
    lobby_rules_rev_ = 0;
    client_edit_seq_ = 0;
    client_acked_seq_ = 0;
    last_client_update_ms_ = 0;
    stage_ = MpSessionStage::JoiningLobby;

    std::vector<uint8_t> req;
    wr_u32(req, kD2kControlMagic);
    wr_u8(req, CTRL_JOIN_REQ);
    wr_u8(req, local_house_);
    wr_u8(req, local_colour_);
    wr_str(req, local_name_, 14);
    wr_str(req, password_, 24);
    wr_u8(req, allow_direct_ ? 1u : 0u);
    sock_.send_to(host_ep_, req.data(), req.size());
    return true;
}

bool LockstepSession::start_from_spawn_ini(const SpawnIniConfig& sp, MultiplayerMatchConfig& out_cfg) {
    shutdown();
    if (!sock_.open(sp.has_tunnel ? 0 : sp.local_port, sp.is_lan, false)) return false;
    if (sp.has_tunnel) {
        NetEndpoint tep{};
        if (!NetEndpoint::parse(sp.tunnel_ip, sp.tunnel_port, tep)) return false;
        tep.port = sp.tunnel_port;
        sock_.configure_tunnel(tep, sp.tunnel_id);
    }

    mode_ = MpTransportMode::SpawnIni;
    is_host_ = sp.is_host;
    local_side_ = static_cast<uint8_t>(std::clamp(sp.my_side_id, 0, 7));
    local_name_ = sp.player_name;
    local_house_ = static_cast<uint8_t>(sp.player_house % 3);
    local_colour_ = static_cast<uint8_t>(sp.player_color & 7);
    map_code_ = sp.scenario;
    unit_count_ = sp.unit_count;
    tech_level_ = sp.tech_level;
    credits_ = sp.credits;
    ai_players_ = sp.ai_players;
    crates_ = sp.crates;
    worms_ = sp.worms;
    synced_game_speed_ = sp.game_speed;
    random_seed_ = sp.seed;
    has_forced_alliances_ = sp.forced_alliances;
    forced_alliances_ = sp.alliances;
    for (int i = 0; i < 8; ++i) fixed_spawns_[i] = static_cast<int8_t>(sp.spawn_locations[i]);

    // Populate local slot
    auto& my = slots_[local_side_];
    my.occupied = true;
    my.is_host = (local_side_ == 0);
    my.is_spectator = sp.is_spectator[local_side_];
    my.accepted = true;
    my.ready_loaded = true;
    my.house = (sp.house_countries[local_side_] >= 0) ? static_cast<uint8_t>(sp.house_countries[local_side_] % 3) : local_house_;
    my.colour = (sp.house_colors[local_side_] >= 0) ? static_cast<uint8_t>(sp.house_colors[local_side_] & 7) : local_colour_;
    my.handicap = static_cast<uint8_t>(sp.house_handicaps[local_side_] % 3);
    my.name = sp.player_name;

    // Populate [Other1..7] remote human peers
    int next_slot = 0;
    for (int o = 0; o < 7; ++o) {
        if (!sp.others[o].present) continue;
        while (next_slot < 8 && slots_[next_slot].occupied) ++next_slot;
        if (next_slot >= 8) break;
        auto& rs = slots_[next_slot];
        rs.occupied = true;
        rs.is_ai = false;
        rs.is_spectator = sp.is_spectator[next_slot];
        rs.accepted = true;
        rs.ready_loaded = false;
        rs.house = (sp.house_countries[next_slot] >= 0)
                       ? static_cast<uint8_t>(sp.house_countries[next_slot] % 3)
                       : static_cast<uint8_t>(sp.others[o].side_house % 3);
        rs.colour = (sp.house_colors[next_slot] >= 0)
                        ? static_cast<uint8_t>(sp.house_colors[next_slot] & 7)
                        : static_cast<uint8_t>(sp.others[o].color & 7);
        rs.handicap = static_cast<uint8_t>(sp.house_handicaps[next_slot] % 3);
        rs.name = sp.others[o].name.empty() ? ("Player" + std::to_string(next_slot + 1)) : sp.others[o].name;
        if (sp.has_tunnel) {
            rs.endpoint.tunnel_id = sp.others[o].port;  // CnCNet5 stores peer tunnel ID in Other*.Port
            rs.endpoint.port = sp.tunnel_port;
        } else {
            NetEndpoint::parse(sp.others[o].ip, sp.others[o].port, rs.endpoint);
            rs.endpoint.port = sp.others[o].port;
        }
        ++next_slot;
    }

    // Append AI slots
    for (int a = 0; a < sp.ai_players; ++a) {
        while (next_slot < 8 && slots_[next_slot].occupied) ++next_slot;
        if (next_slot >= 7) break;  // Side 7 reserved for neutral Sandworms
        auto& as = slots_[next_slot];
        as.occupied = true;
        as.is_ai = true;
        as.accepted = true;
        as.ready_loaded = true;
        as.house = (sp.house_countries[next_slot] >= 0) ? static_cast<uint8_t>(sp.house_countries[next_slot] % 3) : 0xFFu;
        as.colour = (sp.house_colors[next_slot] >= 0) ? static_cast<uint8_t>(sp.house_colors[next_slot] & 7) : static_cast<uint8_t>(next_slot);
        as.handicap = static_cast<uint8_t>(sp.house_handicaps[next_slot] % 3);
        as.name = "Computer";
        ++next_slot;
    }

    order_latency_ticks_ = 5;
    sent_order_seq_.fill(0);
    expected_order_seq_.fill(1);
    cleared_until_tick_.fill(order_latency_ticks_ - 1);
    reset_latency_state();
    build_match_config(out_cfg);
    stage_ = MpSessionStage::StartingHandshake;
    notify_local_map_loaded();
    return true;
}

void LockstepSession::reset_client_accepts() {
    for (int i = 1; i < 8; ++i) {
        if (slots_[i].occupied && !slots_[i].is_ai) {
            slots_[i].accepted = false;
        }
    }
}

void LockstepSession::host_set_match_options(const std::string& map_code, int unit_count, int tech_level,
                                             int credits, int ai_players, bool crates, int worms,
                                             int map_max_players) {
    if (!is_host_) return;
    int humans = 0;
    for (int i = 0; i < 8; ++i) {
        if (slots_[i].occupied && !slots_[i].is_ai) ++humans;
    }
    if (map_max_players > 0) {
        max_players_ = std::clamp(map_max_players, std::max(2, humans), kMaxMatchSides);
    }
    const int max_ai = std::max(0, std::min(kMaxMatchSides, max_players_) - humans);
    const int new_u = std::clamp(unit_count, 0, 10);
    const int new_t = std::clamp(tech_level, 1, 7);
    const int new_c = std::clamp(credits, 2500, 7000);
    const int new_ai = std::clamp(ai_players, 0, max_ai);
    const int new_w = std::clamp(worms, 0, 3);
    const bool map_changed = (map_code != map_code_);
    if (map_changed) {   // [modern MP lobby] start positions belong to the old map (preserve house/colour/team!)
        for (auto& sl : slots_) sl.spawn = -1;
        ai_spawn_.fill(-1);
    }
    map_code_ = map_code;
    unit_count_ = new_u;
    tech_level_ = new_t;
    credits_ = new_c;
    ai_players_ = new_ai;
    crates_ = crates;
    worms_ = new_w;
    // Only switching maps clears client Accepts (since start positions reset); all other tweaks preserve Accept
    if (map_changed) {
        ++lobby_rules_rev_;
        reset_client_accepts();
    }
    broadcast_lobby_state(0);
}

void LockstepSession::host_set_ai_mode(bool use_modern_ai, int ai_difficulty) {
    if (!is_host_) return;
    use_modern_ai_ = use_modern_ai;
    ai_difficulty_ = std::clamp(ai_difficulty, 0, 2);
    broadcast_lobby_state(0);
}

void LockstepSession::host_set_ai_house(int ai_row, uint8_t house) {
    if (!is_host_ || stage_ != MpSessionStage::HostingLobby || ai_row < 0 || ai_row >= 8) return;
    ai_house_[static_cast<size_t>(ai_row)] = (house < 3u) ? house : 0xFFu;
    broadcast_lobby_state(0);
}

void LockstepSession::host_cycle_handicap(int slot_idx) {
    if (!is_host_ || slot_idx < 0 || slot_idx >= 8 || !slots_[slot_idx].occupied) return;
    slots_[slot_idx].handicap = static_cast<uint8_t>((slots_[slot_idx].handicap + 1) % 3);
    if (slot_idx > 0 && !slots_[slot_idx].is_ai) {
        slots_[slot_idx].accepted = false;
    }
    broadcast_lobby_state(0);
}

void LockstepSession::host_kick_slot(int slot_idx) {
    if (!is_host_ || slot_idx <= 0 || slot_idx >= 8 || !slots_[slot_idx].occupied) return;
    if (!slots_[slot_idx].is_ai && slots_[slot_idx].endpoint.valid()) {
        std::vector<uint8_t> k;
        wr_u32(k, kD2kControlMagic);
        wr_u8(k, CTRL_KICK);
        sock_.send_to(slots_[slot_idx].endpoint, k.data(), k.size());
    }
    slots_[slot_idx] = LobbyPlayerSlot{};
    broadcast_lobby_state(0);
}

void LockstepSession::client_toggle_accept() {
    if (is_host_ || stage_ != MpSessionStage::ClientInLobby || local_side_ >= 8) return;
    slots_[local_side_].accepted = !slots_[local_side_].accepted;
    ++client_edit_seq_;
    send_client_update();
}

void LockstepSession::send_client_update(uint64_t now_ms) {
    if (is_host_ || local_side_ >= 8 || !host_ep_.valid()) return;
    std::vector<uint8_t> p;
    wr_u32(p, kD2kControlMagic);
    wr_u8(p, CTRL_CLIENT_UPDATE);
    wr_u8(p, local_side_);
    wr_u8(p, local_house_);
    wr_u8(p, local_colour_);
    wr_u8(p, slots_[local_side_].accepted ? 1u : 0u);
    wr_str(p, local_name_, 14);
    wr_u8(p, static_cast<uint8_t>(slots_[local_side_].spawn + 1));   // [modern MP] own start position / team
    wr_u8(p, slots_[local_side_].team);
    wr_u32(p, client_edit_seq_);                                     // [modern MP] race-free edit sequence
    wr_u32(p, lobby_rules_rev_);                                     // [modern MP] rules rev seen by client
    sock_.send_to(host_ep_, p.data(), p.size(), now_ms);
    last_client_update_ms_ = now_ms;
}

bool LockstepSession::spawn_taken(int8_t spawn, int except_slot, int except_ai) const {
    if (spawn < 0) return false;
    for (int i = 0; i < 8; ++i) {
        if (i != except_slot && slots_[i].occupied && !slots_[i].is_ai && slots_[i].spawn == spawn) return true;
    }
    for (int k = 0; k < ai_players_ && k < 8; ++k) {
        if (k != except_ai && ai_spawn_[k] == spawn) return true;
    }
    return false;
}

void LockstepSession::client_set_start(int8_t spawn) {
    if (is_host_ || stage_ != MpSessionStage::ClientInLobby || local_side_ >= 8) return;
    if (spawn_taken(spawn, local_side_, -1)) return;
    slots_[local_side_].spawn = spawn;
    slots_[local_side_].accepted = false;   // changing your own position withdraws your Accept
    ++client_edit_seq_;
    send_client_update();
}

void LockstepSession::client_set_team(uint8_t team) {
    if (is_host_ || stage_ != MpSessionStage::ClientInLobby || local_side_ >= 8) return;
    slots_[local_side_].team = team % 5u;
    slots_[local_side_].accepted = false;
    ++client_edit_seq_;
    send_client_update();
}

bool LockstepSession::can_host_start() const {
    if (!is_host_ || stage_ != MpSessionStage::HostingLobby) return false;
    int humans = 0;
    for (int i = 0; i < 8; ++i) {
        if (!slots_[i].occupied || slots_[i].is_ai) continue;
        ++humans;
        if (i != 0 && !slots_[i].accepted) return false;
    }
    return (humans + ai_players_) >= 2;
}

void LockstepSession::write_lan_announce(std::vector<uint8_t>& a) const {
    uint8_t hcnt = 0;
    for (const auto& sl : slots_) if (sl.occupied && !sl.is_ai) ++hcnt;
    wr_u32(a, kD2kControlMagic);
    wr_u8(a, CTRL_LAN_ANNOUNCE);
    wr_u32(a, room_id_);
    wr_u16(a, sock_.bound_port());
    wr_u8(a, hcnt);
    wr_u8(a, static_cast<uint8_t>(max_players_));
    wr_u8(a, password_.empty() ? 0u : 1u);
    wr_str(a, room_name_, 28);
    wr_str(a, local_name_, 14);
    wr_str(a, map_code_, 16);
    for (int i = 0; i < 8; ++i) {
        if (slots_[i].occupied && !slots_[i].is_ai) wr_str(a, slots_[i].name, 14);
    }
    // [modern MP] real LAN addresses of this host, so a joiner can reach it even if the packet's source
    // address is a proxy's virtual one
    std::vector<std::array<uint8_t, 4>> lan;
    for (const auto& f : local_ipv4_interfaces()) {
        if (f.lan && lan.size() < 8) lan.push_back(f.addr);
    }
    wr_u8(a, static_cast<uint8_t>(lan.size()));
    for (const auto& a4 : lan) a.insert(a.end(), a4.begin(), a4.end());
}

NetEndpoint pick_lan_host_endpoint(const NetEndpoint& from, const std::vector<std::array<uint8_t, 4>>& host_addrs,
                                   const std::vector<LocalIfaceV4>& mine) {
    auto same_subnet = [&](const uint8_t* a) {
        for (const auto& f : mine) {
            if (!f.lan) continue;
            bool eq = true;
            for (int k = 0; k < 4; ++k) eq = eq && ((a[k] & f.mask[k]) == (f.addr[k] & f.mask[k]));
            if (eq) return true;
        }
        return false;
    };
    if (from.is_ipv6 || from.addr[0] == 127 || same_subnet(from.addr.data())) return from;   // it reached us: fine
    for (const auto& a4 : host_addrs) {
        if (same_subnet(a4.data())) {
            NetEndpoint ep = from;
            std::memcpy(ep.addr.data(), a4.data(), 4);
            return ep;
        }
    }
    return from;
}

bool LockstepSession::is_own_lan_echo(const NetEndpoint& from) const {
    if (from.is_ipv6 || from.port != sock_.bound_port()) return false;
    if (from.addr[0] == 127) return true;
    for (const auto& f : local_ipv4_interfaces()) {
        if (std::memcmp(f.addr.data(), from.addr.data(), 4) == 0) return true;
    }
    return false;
}

void LockstepSession::send_lobby_chat(const std::string& text) {
    if (text.empty()) return;
    const std::string line = local_name_ + ": " + text.substr(0, 80);
    if (stage_ == MpSessionStage::BrowsingInternet && relay_ep_.valid()) {
        std::vector<uint8_t> p;   // the relay adds the name it knows us by
        relay_head(p, CTRL_RELAY_CHAT);
        wr_str(p, text, 80);
        sock_.send_to(relay_ep_, p.data(), p.size());
        return;
    }
    lobby_chat_.push_back(line);
    if (lobby_chat_.size() > 32) lobby_chat_.pop_front();

    std::vector<uint8_t> p;
    wr_u32(p, kD2kControlMagic);
    wr_u8(p, CTRL_LOBBY_CHAT);
    wr_str(p, line, 96);
    if (stage_ == MpSessionStage::BrowsingLan) {
        sock_.broadcast_lan(discovery_port_, p.data(), p.size());
    } else if (is_host_) {
        for (int i = 1; i < 8; ++i) {
            if (slots_[i].occupied && !slots_[i].is_ai && slots_[i].endpoint.valid()) {
                sock_.send_to(slots_[i].endpoint, p.data(), p.size());
            }
        }
    } else if (host_ep_.valid()) {
        sock_.send_to(host_ep_, p.data(), p.size());
    }
}

void LockstepSession::write_lobby_state_body(std::vector<uint8_t>& p) const {
    wr_str(p, room_name_, 28);
    wr_str(p, map_code_, 16);
    wr_u8(p, static_cast<uint8_t>(unit_count_));
    wr_u8(p, static_cast<uint8_t>(tech_level_));
    wr_u16(p, static_cast<uint16_t>(credits_));
    wr_u8(p, static_cast<uint8_t>(ai_players_));
    wr_u8(p, crates_ ? 1u : 0u);
    wr_u8(p, static_cast<uint8_t>(worms_));
    wr_u8(p, static_cast<uint8_t>(max_players_));
    for (int i = 0; i < 8; ++i) {
        const auto& s = slots_[i];
        uint8_t flags = 0;
        if (s.occupied) flags |= 1u;
        if (s.is_ai) flags |= 2u;
        if (s.accepted) flags |= 4u;
        if (s.is_spectator) flags |= 8u;
        wr_u8(p, flags);
        wr_u8(p, s.house);
        wr_u8(p, s.colour);
        wr_u8(p, s.handicap);
        wr_str(p, s.name, 14);
    }
    // [modern MP] start position (0 = random, n = flag n-1) and team (0 = none) per slot, then per AI player;
    // older builds stop reading after the slots
    for (int i = 0; i < 8; ++i) {
        wr_u8(p, static_cast<uint8_t>(slots_[i].spawn + 1));
        wr_u8(p, slots_[i].team);
    }
    for (int k = 0; k < 8; ++k) {
        wr_u8(p, static_cast<uint8_t>(ai_spawn_[k] + 1));
        wr_u8(p, ai_team_[k]);
    }
    // [modern MP] AI engine mode & difficulty; older builds stop reading above.
    wr_u8(p, use_modern_ai_ ? 1u : 0u);
    wr_u8(p, static_cast<uint8_t>(std::clamp(ai_difficulty_, 0, 2)));
    // [modern MP] AI house per row (0..2 or 0xFF random) + rules rev + per-slot acked client edit_seq
    for (int k = 0; k < 8; ++k) {
        wr_u8(p, ai_house_[static_cast<size_t>(k)]);
    }
    wr_u32(p, lobby_rules_rev_);
    for (int i = 0; i < 8; ++i) {
        wr_u32(p, slots_[i].acked_edit_seq);
    }
}

bool LockstepSession::read_lobby_state_body(const uint8_t* data, size_t len, size_t& off) {
    const std::string prev_map = map_code_;
    const uint32_t prev_rev = lobby_rules_rev_;
    const bool had_local = (!is_host_ && local_side_ < 8 && slots_[local_side_].occupied);
    const LobbyPlayerSlot saved_local = had_local ? slots_[local_side_] : LobbyPlayerSlot{};

    uint8_t uc = 2, tl = 7, ai = 0, cr = 1, wm = 1, mp = 4;
    uint16_t cred = 7000;
    if (!rd_str(data, len, off, room_name_) || !rd_str(data, len, off, map_code_) ||
        !rd_u8(data, len, off, uc) || !rd_u8(data, len, off, tl) ||
        !rd_u16(data, len, off, cred) || !rd_u8(data, len, off, ai) ||
        !rd_u8(data, len, off, cr) || !rd_u8(data, len, off, wm) ||
        !rd_u8(data, len, off, mp)) return false;
    unit_count_ = uc;
    tech_level_ = tl;
    credits_ = cred;
    ai_players_ = ai;
    crates_ = (cr != 0);
    worms_ = wm;
    max_players_ = mp;
    for (int i = 0; i < 8; ++i) {
        uint8_t flg = 0, h = 0, c = 0, hnd = 1;
        std::string nm;
        if (!rd_u8(data, len, off, flg) || !rd_u8(data, len, off, h) ||
            !rd_u8(data, len, off, c) || !rd_u8(data, len, off, hnd) ||
            !rd_str(data, len, off, nm)) return false;
        auto& s = slots_[i];
        s.occupied = (flg & 1u) != 0;
        s.is_ai = (flg & 2u) != 0;
        s.accepted = (flg & 4u) != 0;
        s.is_spectator = (flg & 8u) != 0;
        s.house = h;
        s.colour = c;
        s.handicap = hnd;
        s.name = nm;
        if (i == 0) { s.is_host = true; s.endpoint = host_ep_; }
    }
    for (int i = 0; i < 8; ++i) {
        uint8_t sp = 0, tm = 0;
        if (!rd_u8(data, len, off, sp) || !rd_u8(data, len, off, tm)) { sp = 0; tm = 0; }
        slots_[i].spawn = static_cast<int8_t>(static_cast<int>(sp) - 1);
        slots_[i].team = tm;
    }
    for (int k = 0; k < 8; ++k) {
        uint8_t sp = 0, tm = 0;
        if (!rd_u8(data, len, off, sp) || !rd_u8(data, len, off, tm)) { sp = 0; tm = 0; }
        ai_spawn_[k] = static_cast<int8_t>(static_cast<int>(sp) - 1);
        ai_team_[k] = tm;
    }
    {
        uint8_t mod_ai = 0, ai_diff = 1;
        if (rd_u8(data, len, off, mod_ai) && rd_u8(data, len, off, ai_diff)) {
            use_modern_ai_ = (mod_ai != 0);
            ai_difficulty_ = std::clamp<int>(ai_diff, 0, 2);
        } else {
            use_modern_ai_ = false;
            ai_difficulty_ = 1;
        }
    }
    ai_house_.fill(0xFFu);
    bool has_ai_house = true;
    for (int k = 0; k < 8; ++k) {
        uint8_t ah = 0xFFu;
        if (!rd_u8(data, len, off, ah)) { has_ai_house = false; break; }
        ai_house_[static_cast<size_t>(k)] = (ah < 3u) ? ah : 0xFFu;
    }
    bool has_rev = false;
    uint32_t new_rev = prev_rev;
    std::array<uint32_t, 8> acked{};
    bool has_acked = false;
    if (has_ai_house && rd_u32(data, len, off, new_rev)) {
        has_rev = true;
        lobby_rules_rev_ = new_rev;
        has_acked = true;
        for (int i = 0; i < 8; ++i) {
            if (!rd_u32(data, len, off, acked[static_cast<size_t>(i)])) { has_acked = false; break; }
        }
    }
    // Race-free merge for client's own slot: never revert in-flight local edits when an older host broadcast arrives
    if (!is_host_ && local_side_ < 8 && slots_[local_side_].occupied) {
        if (has_acked) {
            client_acked_seq_ = std::max(client_acked_seq_, acked[local_side_]);
        }
        const bool map_changed = had_local && (map_code_ != prev_map);
        const bool major_change = map_changed || (had_local && has_rev && new_rev != prev_rev);
        if (had_local && client_edit_seq_ > client_acked_seq_) {
            auto& me = slots_[local_side_];
            me.name = saved_local.name;
            me.house = saved_local.house;
            me.team = saved_local.team;
            if (!is_colour_taken(saved_local.colour, static_cast<int>(local_side_))) {
                me.colour = saved_local.colour;
            }
            if (!map_changed && !spawn_taken(saved_local.spawn, static_cast<int>(local_side_), -1)) {
                me.spawn = saved_local.spawn;
            }
            if (!major_change) {
                me.accepted = saved_local.accepted;
            }
        }
        local_house_ = slots_[local_side_].house % 3u;
        local_colour_ = slots_[local_side_].colour % 8u;
    }
    return true;
}

void LockstepSession::broadcast_lobby_state(uint64_t now_ms) {
    if (!is_host_) return;
    std::vector<uint8_t> p;
    wr_u32(p, kD2kControlMagic);
    wr_u8(p, CTRL_LOBBY_STATE);
    write_lobby_state_body(p);
    for (int i = 1; i < 8; ++i) {
        if (slots_[i].occupied && !slots_[i].is_ai && slots_[i].endpoint.valid()) {
            sock_.send_to(slots_[i].endpoint, p.data(), p.size(), now_ms);
        }
    }
}

void LockstepSession::host_set_start(int row, bool is_ai_row, int8_t spawn) {
    if (!is_host_ || stage_ != MpSessionStage::HostingLobby || row < 0 || row >= 8) return;
    if (spawn_taken(spawn, is_ai_row ? -1 : row, is_ai_row ? row : -1)) return;
    if (is_ai_row) {
        ai_spawn_[row] = spawn;
    } else {
        slots_[row].spawn = spawn;
        if (row > 0 && !slots_[row].is_ai) slots_[row].accepted = false;
    }
    broadcast_lobby_state(0);
}

void LockstepSession::host_set_team(int row, bool is_ai_row, uint8_t team) {
    if (!is_host_ || stage_ != MpSessionStage::HostingLobby || row < 0 || row >= 8) return;
    if (is_ai_row) {
        ai_team_[row] = team;
    } else {
        slots_[row].team = team;
        if (row > 0 && !slots_[row].is_ai) slots_[row].accepted = false;
    }
    broadcast_lobby_state(0);
}

bool LockstepSession::host_initiate_start(uint32_t explicit_seed, const std::string& data_dir) {
    if (!can_host_start()) return false;

    // 0x448550: resolve duplicate NetColour swatches (lobby swatch 0..7 -> COLOURS.BIN, kNetSwatchToCol
    // in world.h; the original's six plus 4 / 7 for the 7th and 8th seat) across active slots
    std::array<bool, 8> used_col{};
    for (int i = 0; i < 8; ++i) {
        if (!slots_[i].occupied || slots_[i].is_ai) continue;
        uint8_t col = kNetSwatchToCol[slots_[i].colour % 8u];
        if (used_col[col]) {
            for (uint8_t c : kNetSwatchToCol) {
                if (!used_col[c]) { col = c; break; }
            }
        }
        used_col[col] = true;
        slots_[i].colour = col;
    }

    // Fill configured AI slots immediately after human slots
    for (int i = 0; i < 8; ++i) {
        if (slots_[i].is_ai) slots_[i] = LobbyPlayerSlot{};
    }
    int added_ai = 0;
    for (int i = 0; i < 8 && added_ai < ai_players_; ++i) {
        if (slots_[i].occupied) continue;
        uint8_t col = static_cast<uint8_t>(i);
        for (uint8_t c : kNetSwatchToCol) {
            if (!used_col[c]) { col = c; break; }
        }
        used_col[col] = true;
        slots_[i].occupied = true;
        slots_[i].is_ai = true;
        slots_[i].accepted = true;
        slots_[i].ready_loaded = true;
        slots_[i].house = ai_house_[static_cast<size_t>(added_ai)];  // 0..2 fixed or 0xFF deterministic random
        slots_[i].colour = col;
        slots_[i].handicap = 1;
        slots_[i].name = "Computer";
        slots_[i].spawn = ai_spawn_[static_cast<size_t>(added_ai)];
        slots_[i].team = ai_team_[static_cast<size_t>(added_ai)];
        ++added_ai;
    }

    random_seed_ = (explicit_seed != 0)
                       ? explicit_seed
                       : (static_cast<uint32_t>(std::time(nullptr)) * 214013u + 2531011u);
    if (random_seed_ == 0) random_seed_ = 1u;

    // Broadcast updated roster + optional custom .MAP/.INI auto-sync chunks + SML_StartModel (0x05)
    broadcast_lobby_state(0);
    {
        // the final roster (AI slots, start positions, teams) decides the world: send it reliably too
        std::vector<uint8_t> snap;
        wr_u32(snap, kD2kWireMagic);
        wr_u32(snap, 0);   // filled by send_reliable_wire
        wr_u16(snap, kWireRosterSnapshot);
        wr_u16(snap, 0);
        write_lobby_state_body(snap);
        broadcast_reliable_wire(snap, 0);
    }

    uint16_t map_chunk_count = 0;
    if (connected_human_count() > 1) {
        auto find_icase_in = [](const std::string& dir, const std::string& target) -> std::string {
            std::error_code ec;
            std::string tup = target;
            std::transform(tup.begin(), tup.end(), tup.begin(),
                           [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
            for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
                if (!entry.is_regular_file()) continue;
                std::string fn = entry.path().filename().string();
                std::transform(fn.begin(), fn.end(), fn.begin(),
                               [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
                if (fn == tup) return entry.path().string();
            }
            return {};
        };
        std::string custom_map_path, custom_ini_path;
        for (const auto& dir : get_extra_map_search_dirs(data_dir)) {
            custom_map_path = find_icase_in(dir, map_code_ + ".MAP");
            if (!custom_map_path.empty()) {
                custom_ini_path = find_icase_in(dir, map_code_ + ".INI");
                break;
            }
        }
        // Also transfer if map_code_ is a non-stock map placed directly inside data_dir/maps
        if (custom_map_path.empty() && !data_dir.empty()) {
            std::string up = map_code_;
            std::transform(up.begin(), up.end(), up.begin(),
                           [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
            const bool looks_stock = (up.size() >= 6 &&
                                      (up[0] == '0' || up[0] == '2' || up[0] == '3' ||
                                       up[0] == '4' || up[0] == '6' || up[0] == '8') &&
                                      up.substr(1, 4) == "PLAY");
            if (!looks_stock) {
                custom_map_path = find_icase_in(data_dir + "/maps", map_code_ + ".MAP");
                if (!custom_map_path.empty()) {
                    custom_ini_path = find_icase_in(data_dir + "/maps", map_code_ + ".INI");
                }
            }
        }
        if (!custom_map_path.empty()) {
            auto read_bin = [](const std::string& p, size_t max_sz) -> std::vector<uint8_t> {
                if (p.empty()) return {};
                std::ifstream f(p, std::ios::binary | std::ios::ate);
                if (!f) return {};
                const auto sz = static_cast<size_t>(f.tellg());
                if (sz == 0 || sz > max_sz) return {};
                f.seekg(0);
                std::vector<uint8_t> buf(sz);
                if (!f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(sz))) return {};
                return buf;
            };
            const auto map_bytes = read_bin(custom_map_path, 65540u);
            const auto ini_bytes = read_bin(custom_ini_path, 8192u);
            if (!map_bytes.empty()) {
                std::vector<uint8_t> blob;
                blob.reserve(8 + map_bytes.size() + ini_bytes.size());
                wr_u32(blob, static_cast<uint32_t>(map_bytes.size()));
                wr_u32(blob, static_cast<uint32_t>(ini_bytes.size()));
                blob.insert(blob.end(), map_bytes.begin(), map_bytes.end());
                blob.insert(blob.end(), ini_bytes.begin(), ini_bytes.end());

                constexpr size_t kChunkMax = 1180u;
                const size_t total_c = (blob.size() + kChunkMax - 1u) / kChunkMax;
                if (total_c > 0 && total_c <= 62u) {
                    map_chunk_count = static_cast<uint16_t>(total_c);
                    for (uint16_t ci = 0; ci < map_chunk_count; ++ci) {
                        const size_t c_off = static_cast<size_t>(ci) * kChunkMax;
                        const uint16_t c_len = static_cast<uint16_t>(std::min(kChunkMax, blob.size() - c_off));
                        std::vector<uint8_t> pkt;
                        pkt.reserve(32 + c_len);
                        wr_u32(pkt, kD2kWireMagic);
                        wr_u32(pkt, 0);  // filled by send_reliable_wire
                        wr_u16(pkt, kWireMapTransfer);
                        wr_u16(pkt, ci);
                        wr_u16(pkt, map_chunk_count);
                        wr_u8(pkt, local_side_);
                        wr_str(pkt, map_code_, 32);
                        wr_u16(pkt, c_len);
                        pkt.insert(pkt.end(), blob.begin() + static_cast<std::ptrdiff_t>(c_off),
                                   blob.begin() + static_cast<std::ptrdiff_t>(c_off + c_len));
                        broadcast_reliable_wire(pkt, 0);
                    }
                }
            }
        }
    }

    order_latency_ticks_ = 5;
    sent_order_seq_.fill(0);
    expected_order_seq_.fill(1);
    cleared_until_tick_.fill(order_latency_ticks_ - 1);
    reset_latency_state();
    slots_[0].ready_loaded = false;

    SimOrder sml{};
    sml.exec_tick = random_seed_;
    sml.param_u32 = static_cast<uint32_t>(synced_game_speed_);
    sml.param_u16 = map_chunk_count;
    sml.order_type = static_cast<OrderType>(kSysStartModel);
    sml.side = 0;
    const auto wire = pack_westwood_order_frame(0, kWireStandardOrder, sml);
    broadcast_reliable_wire(wire, 0);

    stage_ = MpSessionStage::StartingHandshake;
    match_launch_pending_ = true;
    return true;
}

void LockstepSession::build_match_config(MultiplayerMatchConfig& out_cfg) const {
    out_cfg = MultiplayerMatchConfig{};
    out_cfg.map_code = map_code_;
    out_cfg.local_viewer_side = local_side_;
    out_cfg.random_seed = random_seed_;
    out_cfg.start_cash = credits_;
    out_cfg.unit_count = unit_count_;
    out_cfg.tech_level = tech_level_;
    out_cfg.worms_level = worms_;
    out_cfg.crates_enabled = crates_;
    out_cfg.use_modern_ai = use_modern_ai_;
    out_cfg.ai_difficulty = ai_difficulty_;
    out_cfg.has_forced_alliances = has_forced_alliances_;
    out_cfg.alliances = forced_alliances_;
    if (mode_ != MpTransportMode::SpawnIni) {
        // lobby start positions and teams: same team = allied (diplomacy 0), everyone else enemy (1)
        bool any_team = false;
        for (int i = 0; i < 8; ++i) any_team = any_team || (slots_[i].occupied && slots_[i].team != 0);
        out_cfg.has_forced_alliances = any_team;
        for (int a = 0; a < 8; ++a) {
            for (int b = 0; b < 8; ++b) {
                const bool same = a != b && slots_[a].team != 0 && slots_[a].team == slots_[b].team;
                out_cfg.alliances[a][b] = (a == b || same) ? 0u : 1u;
            }
        }
    }
    for (int i = 0; i < 8; ++i) {
        if (!slots_[i].occupied) continue;
        auto& dst = out_cfg.slots[i];
        dst.active = true;
        dst.is_human = !slots_[i].is_ai;
        dst.is_spectator = slots_[i].is_spectator;
        dst.house = slots_[i].house;
        dst.colour = slots_[i].colour;
        dst.handicap = slots_[i].handicap;
        dst.fixed_spawn_idx = (mode_ == MpTransportMode::SpawnIni) ? fixed_spawns_[i] : slots_[i].spawn;
        dst.name = slots_[i].name;
    }
}

bool LockstepSession::consume_match_launch_ready(MultiplayerMatchConfig& out_cfg) {
    if (!match_launch_pending_) return false;
    match_launch_pending_ = false;
    build_match_config(out_cfg);
    return true;
}

void LockstepSession::try_finalize_client_start() {
    if (is_host_ || !pending_start_received_ || !roster_snapshot_ok_) return;
    if (expected_map_chunks_ > 0) {
        if (rx_map_chunks_.size() < expected_map_chunks_) return;
        for (uint16_t i = 0; i < expected_map_chunks_; ++i) {
            if (rx_map_chunks_[i].empty()) return;
        }
        std::vector<uint8_t> blob;
        for (uint16_t i = 0; i < expected_map_chunks_; ++i) {
            blob.insert(blob.end(), rx_map_chunks_[i].begin(), rx_map_chunks_[i].end());
        }
        size_t boff = 0;
        uint32_t mlen = 0, ilen = 0;
        if (rd_u32(blob.data(), blob.size(), boff, mlen) &&
            rd_u32(blob.data(), blob.size(), boff, ilen) &&
            mlen > 0 && mlen <= 65540u && ilen <= 8192u &&
            boff + mlen + ilen <= blob.size()) {
            // Sanitize map_code strictly to alphanumeric / '_' / '-' / ' ' (no path separators!)
            std::string safe_stem;
            const std::string& raw_code = !rx_map_code_.empty() ? rx_map_code_ : map_code_;
            for (unsigned char ch : raw_code) {
                if (std::isalnum(ch) || ch == '_' || ch == '-' || ch == ' ') {
                    safe_stem.push_back(static_cast<char>(ch));
                }
            }
            if (!safe_stem.empty()) {
                const std::filesystem::path dst_dir(get_custom_maps_dir());
                std::error_code ec;
                std::filesystem::create_directories(dst_dir, ec);
                {
                    std::ofstream mf(dst_dir / (safe_stem + ".MAP"), std::ios::binary | std::ios::trunc);
                    if (mf) mf.write(reinterpret_cast<const char*>(blob.data() + boff), static_cast<std::streamsize>(mlen));
                }
                if (ilen > 0) {
                    std::ofstream inf(dst_dir / (safe_stem + ".INI"), std::ios::binary | std::ios::trunc);
                    if (inf) inf.write(reinterpret_cast<const char*>(blob.data() + boff + mlen), static_cast<std::streamsize>(ilen));
                }
            }
        }
        rx_map_chunks_.clear();
    }
    pending_start_received_ = false;
    stage_ = MpSessionStage::StartingHandshake;
    match_launch_pending_ = true;
}

void LockstepSession::notify_local_map_loaded() {
    if (local_side_ < 8) {
        slots_[local_side_].ready_loaded = true;
    }
    SimOrder rdy{};
    rdy.order_type = static_cast<OrderType>(kSysWaitReadyAck);
    rdy.side = local_side_;
    const auto wire = pack_westwood_order_frame(0, kWireStandardOrder, rdy);
    broadcast_reliable_wire(wire, 0);
    if (is_all_players_ready()) {
        stage_ = MpSessionStage::InGameLockstep;
    }
}

bool LockstepSession::is_all_players_ready() const {
    for (int i = 0; i < 8; ++i) {
        if (!slots_[i].occupied || slots_[i].is_ai || slots_[i].disconnected) continue;
        if (!slots_[i].ready_loaded) return false;
    }
    return true;
}

int LockstepSession::connected_human_count() const {
    int n = 0;
    for (int i = 0; i < 8; ++i) {
        if (slots_[i].occupied && !slots_[i].is_ai && !slots_[i].disconnected) ++n;
    }
    return n;
}

int LockstepSession::ready_human_count() const {
    int n = 0;
    for (int i = 0; i < 8; ++i) {
        if (slots_[i].occupied && !slots_[i].is_ai && !slots_[i].disconnected && slots_[i].ready_loaded) ++n;
    }
    return n;
}

void LockstepSession::send_reliable_wire(uint8_t dest_slot, const std::vector<uint8_t>& payload, uint64_t now_ms) {
    if (dest_slot >= 8 || !slots_[dest_slot].occupied || slots_[dest_slot].is_ai || slots_[dest_slot].disconnected) return;
    if (!slots_[dest_slot].endpoint.valid() || payload.size() < 8) return;

    std::vector<uint8_t> pkt = payload;
    const uint32_t seq = slots_[dest_slot].next_send_rel_seq++;
    pkt[4] = static_cast<uint8_t>(seq & 0xFFu);
    pkt[5] = static_cast<uint8_t>((seq >> 8) & 0xFFu);
    pkt[6] = static_cast<uint8_t>((seq >> 16) & 0xFFu);
    pkt[7] = static_cast<uint8_t>((seq >> 24) & 0xFFu);

    sock_.send_to(slots_[dest_slot].endpoint, pkt.data(), pkt.size(), now_ms);
    unacked_.push_back(PendingReliablePacket{dest_slot, seq, now_ms, 0, std::move(pkt)});
}

void LockstepSession::broadcast_reliable_wire(const std::vector<uint8_t>& payload, uint64_t now_ms) {
    for (uint8_t i = 0; i < 8; ++i) {
        if (i == local_side_) continue;
        send_reliable_wire(i, payload, now_ms);
    }
}

void LockstepSession::retransmit_unacked(uint64_t now_ms) {
    for (size_t i = 0; i < unacked_.size();) {
        auto& p = unacked_[i];
        if (p.dest_slot >= 8 || !slots_[p.dest_slot].occupied || slots_[p.dest_slot].disconnected) {
            unacked_.erase(unacked_.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        if (p.last_sent_ms == 0) {
            p.last_sent_ms = now_ms;
            ++i;
            continue;
        }
        if (now_ms >= p.last_sent_ms + resend_timeout_ms_) {
            p.last_sent_ms = now_ms;
            ++p.retries;
            sock_.send_to(slots_[p.dest_slot].endpoint, p.wire_bytes.data(), p.wire_bytes.size(), now_ms);
        }
        ++i;
    }
}

void LockstepSession::reset_latency_state() {
    // Every peer starts with the same 5-tick latency and the implicit promise "no orders through tick 4"
    // (cleared_until_tick_ is filled with latency - 1 on all peers at match start).
    promised_until_ = order_latency_ticks_ - 1;
    last_exec_tick_ = 0;
    leave_pending_.fill(false);
    leave_final_seq_.fill(0);
    drop_applied_.fill(false);
    lat_lower_since_ms_ = 0;
    host_max_rtt_ms_ = 0;
}

uint32_t LockstepSession::desired_latency_ticks() const {
    // One-way delay an order of ours needs to reach the slowest peer. Clients only link to the host, which
    // forwards to the others, so a client's path is (client -> host) + (host -> other client); the host
    // tells the clients its worst client RTT in the sync pulse.
    uint32_t worst_rtt = 0;
    for (int i = 0; i < 8; ++i) {
        if (i == local_side_ || !slots_[i].occupied || slots_[i].is_ai || slots_[i].disconnected) continue;
        worst_rtt = std::max(worst_rtt, slots_[i].rtt_ms);
    }
    uint32_t one_way_ms = worst_rtt / 2u;
    if (!is_host_) one_way_ms = slots_[0].rtt_ms / 2u + host_max_rtt_ms_ / 2u;
    return latency_ticks_for(one_way_ms, tick_ms_hint_);
}

uint32_t LockstepSession::latency_ticks_for(uint32_t one_way_ms, double tick_ms) {
    // 25 % jitter headroom + 35 ms for frame-paced pumping on both ends
    const double need_ms = static_cast<double>(one_way_ms) * 1.25 + 35.0;
    const double t = std::max(1.0, tick_ms);
    const uint32_t ticks = static_cast<uint32_t>(need_ms / t) + 1u;
    return std::clamp<uint32_t>(ticks, kMinLatencyTicks, kMaxLatencyTicks);
}

void LockstepSession::adapt_latency(uint64_t now_ms) {
    if (stage_ != MpSessionStage::InGameLockstep) return;
    const uint32_t want = desired_latency_ticks();
    if (want > order_latency_ticks_) {
        order_latency_ticks_ = want;          // raising is always safe: later orders only get later ticks
        lat_lower_since_ms_ = 0;
    } else if (want < order_latency_ticks_) {
        if (lat_lower_since_ms_ == 0) lat_lower_since_ms_ = now_ms;
        if (now_ms >= lat_lower_since_ms_ + 1000u) {   // come down one tick per second of good network
            --order_latency_ticks_;
            lat_lower_since_ms_ = now_ms;
        }
    } else {
        lat_lower_since_ms_ = 0;
    }
}

void LockstepSession::submit_local_order(SimOrder ord, GameWorld& world) {
    ord.side = local_side_;
    // Never schedule before a tick we already told the others is order-free (promised_until_), so a
    // lowered latency cannot make an order late on another peer.
    ord.exec_tick = std::max({world.tick + order_latency_ticks_, promised_until_ + 1u, last_exec_tick_});
    last_exec_tick_ = ord.exec_tick;
    ord.order_seq = ++sent_order_seq_[local_side_];
    world.enqueue_order(ord);
    cleared_until_tick_[local_side_] = std::max(cleared_until_tick_[local_side_], ord.exec_tick);

    const auto wire = pack_westwood_order_frame(0, kWireStandardOrder, ord);
    broadcast_reliable_wire(wire, 0);
}

void LockstepSession::broadcast_game_speed(int game_speed_pct) {
    const int clamped = std::clamp(game_speed_pct, 15, 100);
    if (clamped == synced_game_speed_) return;
    synced_game_speed_ = clamped;
    SimOrder spd{};
    spd.param_u32 = static_cast<uint32_t>(synced_game_speed_);
    spd.order_type = static_cast<OrderType>(kSysSetGameSpeed);
    spd.side = local_side_;
    const auto wire = pack_westwood_order_frame(0, kWireStandardOrder, spd);
    broadcast_reliable_wire(wire, 0);
}

void LockstepSession::send_ingame_chat(const std::string& msg, int target_side, GameWorld* local_world,
                                       const GameData* gd, AudioEngine* audio) {
    if (msg.empty()) return;
    const std::string full_msg = local_name_ + ": " + msg.substr(0, 64);
    if (local_world) {
        const uint8_t col_idx = local_world->mission.side_color[local_side_ & 7u] & 7u;
        // Prefix ^<hex> color code if supported, or display cleanly
        (void)col_idx;
        local_world->add_hud_message(full_msg, 400);
    }
    if (audio && gd) {
        const std::string wav = gd->get_sample_wav(gd->get_sample_id("S_CHATMSG"));
        if (!wav.empty()) audio->play_sample(wav, false);   // S_CHATMSG: 0x454120.c:121 / 0x45c740 (0, 0, 0)
    }

    SimOrder chat{};
    chat.order_type = static_cast<OrderType>(kSysInGameChatMsg);
    chat.side = local_side_;
    chat.target_side = (target_side >= 0 && target_side < 8) ? static_cast<uint8_t>(target_side) : 0xFFu;
    const auto wire = pack_westwood_order_frame(0, kWireStandardOrder, chat, &full_msg);
    if (target_side >= 0 && target_side < 8) {
        send_reliable_wire(static_cast<uint8_t>(target_side), wire, 0);
    } else {
        broadcast_reliable_wire(wire, 0);
    }
}

void LockstepSession::leave_match(bool surrender_destroy, GameWorld* world,
                                  const GameData* gd, AudioEngine* audio) {
    if (world && stage_ == MpSessionStage::InGameLockstep) {
        SimOrder ord{};
        ord.order_type = surrender_destroy ? OrderType::Surrender : OrderType::LetAITakeOver;
        submit_local_order(ord, *world);
        (void)gd;
        (void)audio;
    }
    SimOrder lv{};
    lv.order_type = static_cast<OrderType>(kSysPlayerLeave);
    lv.side = local_side_;
    lv.param_u32 = surrender_destroy ? 1u : 0u;
    // The receivers keep waiting for our ticks until every order up to this seq (the takeover above) has
    // arrived, so a reordered leave can no longer let them run past the takeover's tick.
    lv.order_seq = sent_order_seq_[local_side_];
    const auto wire = pack_westwood_order_frame(0, kWireStandardOrder, lv);
    broadcast_reliable_wire(wire, 0);
}

void LockstepSession::mark_leaving(uint8_t side, uint32_t final_seq) {
    if (side >= 8 || slots_[side].disconnected) return;
    if (expected_order_seq_[side] > final_seq) {
        slots_[side].disconnected = true;
        leave_pending_[side] = false;
        remote_out_of_order_[side].clear();
    } else {
        leave_pending_[side] = true;
        leave_final_seq_[side] = final_seq;
    }
}

void LockstepSession::apply_drop(GameWorld& world, uint8_t side, uint32_t final_seq, uint32_t takeover_tick) {
    // Every peer queues the same AI takeover for the dropped side at the same tick, after the side's last
    // order the host received (all of which the host forwarded to us) - the original runs LetAITakeOver
    // 0x46e9c0 from the sequenced, tick-scheduled leave order in 0x45cda0 the same way.
    if (side >= 8 || slots_[side].disconnected || drop_applied_[side]) return;
    drop_applied_[side] = true;
    SimOrder take{};
    take.order_type = OrderType::LetAITakeOver;
    take.side = side;
    take.exec_tick = takeover_tick;
    take.order_seq = final_seq + 1u;
    world.enqueue_order(take);
    mark_leaving(side, final_seq);
}

void LockstepSession::host_drop_silent_peers(GameWorld& world, uint64_t now_ms) {
    if (!is_host_ || stage_ != MpSessionStage::InGameLockstep) return;
    for (uint8_t i = 1; i < 8; ++i) {
        auto& s = slots_[i];
        if (!s.occupied || s.is_ai || s.disconnected || drop_applied_[i] || leave_pending_[i]) continue;
        if (s.last_heard_ms == 0 || now_ms < s.last_heard_ms + kInGameDropMs) continue;
        // Nobody can be past min(our promise, what we saw of side i): clients only learn of side i through us.
        const uint32_t takeover = std::max(promised_until_, cleared_until_tick_[i]) + 1u;
        const uint32_t final_seq = expected_order_seq_[i] - 1u;
        SimOrder d{};
        d.order_type = static_cast<OrderType>(kSysDropPlayer);
        d.side = i;
        d.order_seq = final_seq;
        d.exec_tick = takeover;
        const auto wire = pack_westwood_order_frame(0, kWireStandardOrder, d);
        broadcast_reliable_wire(wire, now_ms);
        apply_drop(world, i, final_seq, takeover);
        if (s.endpoint.valid()) {
            std::vector<uint8_t> k;
            wr_u32(k, kD2kControlMagic);
            wr_u8(k, CTRL_KICK);
            for (int rep = 0; rep < 3; ++rep) sock_.send_to(s.endpoint, k.data(), k.size(), now_ms);
        }
        std::fprintf(stderr, "[MP] dropped silent peer %u at takeover tick %u (final seq %u)\n", static_cast<unsigned>(i),
                     takeover, final_seq);
    }
}

bool LockstepSession::lookup_sync_ring(uint32_t tick, uint32_t& out_crc32) const {
    for (const auto& e : sync_ring_) {
        if (e.tick == tick) {
            out_crc32 = e.crc32;
            return true;
        }
    }
    return false;
}

bool LockstepSession::can_advance_tick(uint32_t next_tick, uint64_t now_ms) {
    if (stage_ != MpSessionStage::InGameLockstep) return false;
    for (int i = 0; i < 8; ++i) {
        if (i == local_side_) continue;
        if (!slots_[i].occupied || slots_[i].is_ai || slots_[i].disconnected) continue;
        if (cleared_until_tick_[i] < next_tick) {
            if (stall_start_ms_ == 0) stall_start_ms_ = now_ms;
            stall_elapsed_ms_ = (now_ms >= stall_start_ms_) ? (now_ms - stall_start_ms_) : 0;
            if (stall_elapsed_ms_ > 30000u) {
                stage_ = MpSessionStage::PeerTimeout;
            }
            return false;
        }
    }
    stall_start_ms_ = 0;
    stall_elapsed_ms_ = 0;
    return true;
}

void LockstepSession::write_sync_pulse(std::vector<uint8_t>& pulse, uint32_t tick, uint32_t crc32, uint64_t now_ms) const {
    // rem_lat is chosen so that the receiver's proof rem_tick + rem_lat - 1 equals our promise
    const uint32_t lat_field = (promised_until_ >= tick) ? (promised_until_ - tick + 1u) : 1u;
    uint32_t worst_rtt = 0;
    if (is_host_) {
        for (int i = 1; i < 8; ++i) {
            if (slots_[i].occupied && !slots_[i].is_ai && !slots_[i].disconnected) worst_rtt = std::max(worst_rtt, slots_[i].rtt_ms);
        }
    }
    pulse.clear();
    pulse.reserve(32);
    wr_u32(pulse, kD2kWireMagic);
    wr_u32(pulse, 0);  // unreliable fast heartbeat
    wr_u16(pulse, kWireSyncPulse);
    wr_u16(pulse, static_cast<uint16_t>(crc32 & 0xFFFFu));
    wr_u32(pulse, tick);
    wr_u32(pulse, sent_order_seq_[local_side_]);
    wr_u16(pulse, static_cast<uint16_t>(std::min<uint32_t>(lat_field, 0xFFFFu)));
    wr_u8(pulse, local_side_);
    wr_u8(pulse, static_cast<uint8_t>(std::min<uint32_t>(worst_rtt / 4u, 255u)));   // host: worst client RTT / 4
    wr_u32(pulse, static_cast<uint32_t>(now_ms & 0xFFFFFFFFu));
    wr_u32(pulse, crc32);
}

void LockstepSession::on_tick_advanced(uint32_t completed_tick, uint32_t sync_crc32, uint64_t now_ms) {
    last_completed_tick_ = completed_tick;
    adapt_latency(now_ms);
    promised_until_ = std::max(promised_until_, completed_tick + order_latency_ticks_ - 1u);
    cleared_until_tick_[local_side_] = std::max(cleared_until_tick_[local_side_],
                                                completed_tick + order_latency_ticks_);
    sync_ring_[sync_ring_head_] = SyncRingEntry{completed_tick, sync_crc32,
                                                static_cast<uint16_t>(order_latency_ticks_)};
    sync_ring_head_ = (sync_ring_head_ + 1) % sync_ring_.size();

    // Send 0x03EA compact SyncPulseAndPing (0x4498f0) with full 32-bit IEEE CRC-32 fingerprint
    std::vector<uint8_t> pulse;
    write_sync_pulse(pulse, completed_tick, sync_crc32, now_ms);

    for (int i = 0; i < 8; ++i) {
        if (i == local_side_ || !slots_[i].occupied || slots_[i].is_ai || slots_[i].disconnected) continue;
        if (slots_[i].endpoint.valid()) {
            sock_.send_to(slots_[i].endpoint, pulse.data(), pulse.size(), now_ms);
        }
    }
    last_pulse_ms_ = now_ms;
}

void LockstepSession::send_punch(int idx, uint64_t now_ms) {
    auto& p = punch_[static_cast<size_t>(idx)];
    const NetEndpoint target = p.validated ? p.via : p.cand;
    if (!target.valid() || target.tunnel_id != 0) return;
    const uint8_t side = is_host_ ? static_cast<uint8_t>(idx) : local_side_;
    const uint64_t token = is_host_ ? slots_[static_cast<size_t>(idx)].rebind_token : rebind_token_;
    if (token == 0) return;
    std::vector<uint8_t> pk;
    wr_u32(pk, kD2kControlMagic);
    wr_u8(pk, CTRL_PUNCH);
    wr_u8(pk, side);
    wr_u32(pk, static_cast<uint32_t>(token));
    wr_u32(pk, static_cast<uint32_t>(token >> 32));
    wr_u8(pk, (p.validated && now_ms < p.last_rx_ms + 3000) ? 1u : 0u);
    sock_.send_to(target, pk.data(), pk.size(), now_ms);
    p.last_tx_ms = now_ms;
}

void LockstepSession::update_punching(uint64_t now_ms) {
    if (mode_ != MpTransportMode::InternetRelay || !sock_.using_tunnel()) return;
    std::vector<DualUdpSocket::DirectRoute> routes;
    for (int idx = 0; idx < 8; ++idx) {
        auto& p = punch_[static_cast<size_t>(idx)];
        if (p.tid == 0) continue;
        const bool owner_here =
            is_host_ ? (idx >= 1 && slots_[idx].occupied && !slots_[idx].is_ai && !slots_[idx].disconnected &&
                        slots_[idx].endpoint.tunnel_id == p.tid)
                     : (idx == 0 && host_ep_.tunnel_id == p.tid);
        if (!owner_here || !allow_direct_) {
            p = PunchState{};
            continue;
        }
        // fast for 5 s after an introduction, then once a second to keep the NAT mappings open;
        // never reached within 10 s: stop (the tunnel carries on)
        const uint64_t gap = (now_ms < p.start_ms + 5000) ? 200u : 1000u;
        const bool gave_up = !p.validated && now_ms > p.start_ms + 10000;
        if (!gave_up && now_ms >= p.last_tx_ms + gap) send_punch(idx, now_ms);
        if (p.validated) routes.push_back({p.tid, p.via, direct_link_active(idx, now_ms)});
    }
    sock_.set_direct_routes(std::move(routes));
}

void LockstepSession::pump_network(uint64_t now_ms, GameWorld* world,
                                   const GameData* gd, AudioEngine* audio) {
    if (stage_ == MpSessionStage::Idle) return;
    sock_.flush_delayed(now_ms);
    retransmit_unacked(now_ms);

    uint8_t buf[1500];
    NetEndpoint from{};
    for (int iter = 0; iter < 64; ++iter) {
        const int n = sock_.recv_from(from, buf, sizeof(buf), now_ms);
        if (n <= 0) break;
        handle_packet(from, buf, static_cast<size_t>(n), now_ms, world, gd, audio);
    }
    for (int iter = 0; lan_disc_sock_.is_open() && iter < 16; ++iter) {
        const int n = lan_disc_sock_.recv_from(from, buf, sizeof(buf), now_ms);
        if (n <= 0) break;
        handle_packet(from, buf, static_cast<size_t>(n), now_ms, world, gd, audio);
    }
    update_punching(now_ms);

    // Idle/stall lockstep heartbeat (0x4498f0): re-broadcast latest 0x03EA SyncPulse every 25ms so UDP packet loss never deadlocks CanAdvanceTick
    if (stage_ == MpSessionStage::InGameLockstep && last_completed_tick_ > 0 && now_ms >= last_pulse_ms_ + 25u) {
        uint32_t latest_crc = 0;
        if (lookup_sync_ring(last_completed_tick_, latest_crc)) {
            std::vector<uint8_t> pulse;
            write_sync_pulse(pulse, last_completed_tick_, latest_crc, now_ms);
            for (int i = 0; i < 8; ++i) {
                if (i == local_side_ || !slots_[i].occupied || slots_[i].is_ai || slots_[i].disconnected) continue;
                if (slots_[i].endpoint.valid()) {
                    sock_.send_to(slots_[i].endpoint, pulse.data(), pulse.size(), now_ms);
                }
            }
            last_pulse_ms_ = now_ms;
        }
    }

    // Retry unacknowledged client lobby edits every 200ms so UDP loss never drops a player's choice
    if (!is_host_ && stage_ == MpSessionStage::ClientInLobby && host_ep_.valid() &&
        client_edit_seq_ > client_acked_seq_ &&
        (last_client_update_ms_ == 0 || now_ms >= last_client_update_ms_ + 200u)) {
        send_client_update(now_ms);
    }

    // Periodic LAN beacons / Internet Relay room refresh
    if (now_ms >= last_beacon_ms_ + 750u) {
        last_beacon_ms_ = now_ms;
        // Our address may change mid-game (NAT rebinding, a phone switching networks): tell whoever forwards
        // to us, with the secret only we got, so they follow us instead of dropping us.
        if (mode_ == MpTransportMode::InternetRelay && relay_ep_.valid() && sock_.using_tunnel() && relay_cookie_ != 0) {
            std::vector<uint8_t> rb;
            wr_u32(rb, kD2kControlMagic);
            wr_u8(rb, CTRL_RELAY_REBIND);
            wr_u16(rb, sock_.local_tunnel_id());
            wr_u32(rb, relay_cookie_);
            wr_u32(rb, relay_key_);
            sock_.send_to(relay_ep_, rb.data(), rb.size(), now_ms);
        }
        // host: ask the relay to introduce each player who allows a direct connection (3 tries, 5 s apart)
        if (is_host_ && mode_ == MpTransportMode::InternetRelay && allow_direct_ && relay_ep_.valid() &&
            sock_.using_tunnel()) {
            for (int i = 1; i < 8; ++i) {
                auto& s = slots_[i];
                if (!s.occupied || s.is_ai || s.disconnected || !s.allow_direct || s.endpoint.tunnel_id == 0) continue;
                if (punch_[i].validated || s.intro_tries >= 3) continue;
                if (s.intro_tries > 0 && now_ms < s.last_intro_ms + 5000) continue;
                ++s.intro_tries;
                s.last_intro_ms = now_ms;
                std::vector<uint8_t> iq;
                relay_head(iq, CTRL_RELAY_INTRO_REQ);
                wr_u16(iq, s.endpoint.tunnel_id);
                sock_.send_to(relay_ep_, iq.data(), iq.size(), now_ms);
            }
        }
        if (!is_host_ && rebind_token_ != 0 && host_ep_.valid() && mode_ != MpTransportMode::SpawnIni &&
            mode_ != MpTransportMode::InternetRelay &&   // through the relay our tunnel id never changes
            (stage_ == MpSessionStage::ClientInLobby || stage_ == MpSessionStage::StartingHandshake ||
             stage_ == MpSessionStage::InGameLockstep)) {
            std::vector<uint8_t> rb;
            wr_u32(rb, kD2kControlMagic);
            wr_u8(rb, CTRL_REBIND);
            wr_u8(rb, local_side_);
            wr_u32(rb, static_cast<uint32_t>(rebind_token_));
            wr_u32(rb, static_cast<uint32_t>(rebind_token_ >> 32));
            sock_.send_to(host_ep_, rb.data(), rb.size(), now_ms);
        }
        if (is_host_ && mode_ == MpTransportMode::InternetRelay && relay_ep_.valid() &&
            (stage_ == MpSessionStage::StartingHandshake || stage_ == MpSessionStage::InGameLockstep)) {
            // keep the room listed, flagged "in progress", so others see the game instead of it vanishing
            uint8_t hcnt = 0;
            for (const auto& s : slots_) if (s.occupied && !s.is_ai && !s.disconnected) ++hcnt;
            send_relay_room(hcnt, true, now_ms);
        }
        if (stage_ == MpSessionStage::BrowsingLan) {
            std::vector<uint8_t> q;
            wr_u32(q, kD2kControlMagic);
            wr_u8(q, CTRL_LAN_QUERY);
            sock_.broadcast_lan(discovery_port_, q.data(), q.size());
        } else if (stage_ == MpSessionStage::BrowsingInternet && relay_ep_.valid()) {
            if (!sock_.using_tunnel()) {
                send_relay_hello(now_ms);   // HELLO or its WELCOME was lost
            } else {
                std::vector<uint8_t> q;
                relay_head(q, CTRL_RELAY_LIST_REQ);
                sock_.send_to(relay_ep_, q.data(), q.size(), now_ms);
            }
        } else if (is_host_ && stage_ == MpSessionStage::HostingLobby) {
            uint8_t hcnt = 0;
            for (const auto& s : slots_) if (s.occupied && !s.is_ai) ++hcnt;
            if (mode_ == MpTransportMode::Lan) {
                std::vector<uint8_t> a;
                write_lan_announce(a);
                sock_.broadcast_lan(discovery_port_, a.data(), a.size());
            } else if (mode_ == MpTransportMode::InternetRelay && relay_ep_.valid()) {
                send_relay_room(hcnt, false, now_ms);
            }
            broadcast_lobby_state(now_ms);
        } else if (stage_ == MpSessionStage::ClientInLobby && host_ep_.valid()) {
            std::vector<uint8_t> ka;
            wr_u32(ka, kD2kControlMagic);
            wr_u8(ka, CTRL_KEEPALIVE);
            wr_u8(ka, local_side_);
            sock_.send_to(host_ep_, ka.data(), ka.size(), now_ms);
        } else if (stage_ == MpSessionStage::JoiningLobby && host_ep_.valid()) {
            std::vector<uint8_t> req;
            wr_u32(req, kD2kControlMagic);
            wr_u8(req, CTRL_JOIN_REQ);
            wr_u8(req, local_house_);
            wr_u8(req, local_colour_);
            wr_str(req, local_name_, 14);
            wr_str(req, password_, 24);
            wr_u8(req, allow_direct_ ? 1u : 0u);
            sock_.send_to(host_ep_, req.data(), req.size(), now_ms);
        }
    }

    if (stage_ == MpSessionStage::InGameLockstep && now_ms >= last_pulse_ms_ + 50u) {
        uint32_t crc = 0;
        lookup_sync_ring(last_completed_tick_, crc);
        on_tick_advanced(last_completed_tick_, crc, now_ms);
    }

    if (world) host_drop_silent_peers(*world, now_ms);

    // Lobby liveness: the host drops clients it has not heard from (closed window, crash, lost link) and
    // a client gives up on a host that stopped broadcasting the lobby state.
    if (is_host_ && stage_ == MpSessionStage::HostingLobby) {
        bool dropped = false;
        for (int i = 1; i < 8; ++i) {
            auto& s = slots_[i];
            if (s.occupied && !s.is_ai && s.last_heard_ms != 0 && now_ms > s.last_heard_ms + kLobbyPeerTimeoutMs) {
                s = LobbyPlayerSlot{};
                dropped = true;
            }
        }
        if (dropped) broadcast_lobby_state(now_ms);
    } else if (!is_host_ && stage_ == MpSessionStage::ClientInLobby) {
        if (last_lobby_state_ms_ == 0) last_lobby_state_ms_ = now_ms;
        if (now_ms > last_lobby_state_ms_ + kLobbyPeerTimeoutMs) stage_ = MpSessionStage::NetError;
    }

    // Expire stale LAN rooms (> 4s)
    if (stage_ == MpSessionStage::BrowsingLan) {
        rooms_.erase(std::remove_if(rooms_.begin(), rooms_.end(), [&](const DiscoveredRoom& r) {
            return r.last_seen_ms > 0 && now_ms > r.last_seen_ms + 4000u;
        }), rooms_.end());
    }
}

void LockstepSession::handle_packet(const NetEndpoint& from, const uint8_t* data, size_t len, uint64_t now_ms,
                                    GameWorld* world, const GameData* gd, AudioEngine* audio) {
    if (len < 5) return;
    size_t off = 0;
    uint32_t magic = 0;
    rd_u32(data, len, off, magic);
    if (magic == kD2kWireMagic) {
        handle_westwood_frame(from, data + 4, len - 4, now_ms, world, gd, audio);
        return;
    }
    if (magic != kD2kControlMagic) return;

    uint8_t ptype = 0;
    if (!rd_u8(data, len, off, ptype)) return;

    if (ptype == CTRL_LAN_QUERY) {
        if (is_host_ && stage_ == MpSessionStage::HostingLobby && mode_ == MpTransportMode::Lan) {
            std::vector<uint8_t> a;
            write_lan_announce(a);
            sock_.send_to(from, a.data(), a.size(), now_ms);
        }
    } else if (ptype == CTRL_LAN_ANNOUNCE && stage_ == MpSessionStage::BrowsingLan) {
        DiscoveredRoom r{};
        uint16_t game_port = kDefaultMpGamePort;
        uint8_t has_pw = 0;
        if (!rd_u32(data, len, off, r.room_id) ||
            !rd_u16(data, len, off, game_port) ||
            !rd_u8(data, len, off, r.human_count) ||
            !rd_u8(data, len, off, r.max_players) ||
            !rd_u8(data, len, off, has_pw) ||
            !rd_str(data, len, off, r.room_name) ||
            !rd_str(data, len, off, r.host_name) ||
            !rd_str(data, len, off, r.map_code)) {
            return;
        }
        r.has_password = (has_pw != 0);
        r.last_seen_ms = now_ms;
        for (int i = 0; i < r.human_count; ++i) {
            std::string pn;
            if (rd_str(data, len, off, pn)) r.player_names.push_back(std::move(pn));
        }
        // [modern MP] the host's real LAN addresses (trailing, absent from older builds)
        std::vector<std::array<uint8_t, 4>> host_addrs;
        uint8_t n_addr = 0;
        if (rd_u8(data, len, off, n_addr)) {
            for (uint8_t i = 0; i < n_addr && off + 4 <= len; ++i, off += 4) {
                std::array<uint8_t, 4> a4{};
                std::memcpy(a4.data(), data + off, 4);
                host_addrs.push_back(a4);
            }
        }
        r.host_ep = pick_lan_host_endpoint(from, host_addrs, local_ipv4_interfaces());
        r.host_ep.port = game_port;
        for (auto& ex : rooms_) {
            if (ex.room_id == r.room_id) { ex = std::move(r); return; }
        }
        rooms_.push_back(std::move(r));
    } else if (ptype == CTRL_JOIN_REQ && is_host_ && stage_ == MpSessionStage::HostingLobby) {
        uint8_t house = 0, col = 0;
        std::string name, pw;
        if (!rd_u8(data, len, off, house) || !rd_u8(data, len, off, col) ||
            !rd_str(data, len, off, name) || !rd_str(data, len, off, pw)) return;
        uint8_t wants_direct = 0;
        rd_u8(data, len, off, wants_direct);
        if (!password_.empty() && pw != password_) {
            std::vector<uint8_t> d;
            wr_u32(d, kD2kControlMagic);
            wr_u8(d, CTRL_JOIN_DENY);
            sock_.send_to(from, d.data(), d.size(), now_ms);
            return;
        }
        int assigned = -1;
        bool already_joined = false;
        for (int i = 1; i < 8; ++i) {
            if (slots_[i].occupied && !slots_[i].is_ai && slots_[i].endpoint == from) {
                assigned = i;
                already_joined = true;
                break;
            }
        }
        if (assigned < 0) {
            int cur_h = 0;
            for (int i = 0; i < 8; ++i) if (slots_[i].occupied && !slots_[i].is_ai) ++cur_h;
            if (cur_h >= max_players_) {
                std::vector<uint8_t> d;
                wr_u32(d, kD2kControlMagic);
                wr_u8(d, CTRL_JOIN_DENY);
                sock_.send_to(from, d.data(), d.size(), now_ms);
                return;
            }
            for (int i = 1; i < 8; ++i) {
                if (!slots_[i].occupied || slots_[i].is_ai) { assigned = i; break; }
            }
        }
        if (assigned < 0) return;

        auto& s = slots_[assigned];
        if (!already_joined) {
            uint8_t chosen_col = col % 8u;
            if (is_colour_taken(chosen_col, assigned)) {
                for (uint8_t c = 0; c < 8u; ++c) {
                    if (!is_colour_taken(c, assigned)) { chosen_col = c; break; }
                }
            }
            s = LobbyPlayerSlot{};
            s.occupied = true;
            s.is_ai = false;
            s.accepted = false;
            s.house = house % 3u;
            s.colour = chosen_col;
            s.handicap = 1;
            s.name = name.empty() ? ("Player" + std::to_string(assigned + 1)) : name.substr(0, 14);
            s.endpoint = from;
            std::random_device rd;
            do {
                s.rebind_token = (static_cast<uint64_t>(rd()) << 32) ^ rd();
            } while (s.rebind_token == 0);
        }
        s.last_heard_ms = now_ms;
        s.allow_direct = wants_direct != 0;

        // Clamp ai_players_ so human + ai <= max_players_ (euimAIPlayers 0x48e820)
        int cur_h = 0;
        for (int i = 0; i < 8; ++i) if (slots_[i].occupied && !slots_[i].is_ai) ++cur_h;
        ai_players_ = std::min(ai_players_, std::max(0, max_players_ - cur_h));

        std::vector<uint8_t> ack;
        wr_u32(ack, kD2kControlMagic);
        wr_u8(ack, CTRL_JOIN_ACK);
        wr_u8(ack, static_cast<uint8_t>(assigned));
        wr_u32(ack, static_cast<uint32_t>(s.rebind_token));
        wr_u32(ack, static_cast<uint32_t>(s.rebind_token >> 32));
        sock_.send_to(from, ack.data(), ack.size(), now_ms);
        broadcast_lobby_state(now_ms);
    } else if (ptype == CTRL_JOIN_ACK && !is_host_ && stage_ == MpSessionStage::JoiningLobby &&
               (from == host_ep_ || (mode_ == MpTransportMode::Lan && from.port == host_ep_.port))) {
        uint8_t assigned = 1;
        if (!rd_u8(data, len, off, assigned)) return;
        local_side_ = assigned & 7u;
        uint32_t tok_lo = 0, tok_hi = 0;
        rebind_token_ = (rd_u32(data, len, off, tok_lo) && rd_u32(data, len, off, tok_hi))
                            ? (static_cast<uint64_t>(tok_hi) << 32 | tok_lo) : 0;
        slots_[0].occupied = true;
        slots_[0].is_host = true;
        slots_[0].endpoint = from;
        host_ep_ = from;
        stage_ = MpSessionStage::ClientInLobby;
    } else if (ptype == CTRL_JOIN_DENY && !is_host_ && stage_ == MpSessionStage::JoiningLobby && from == host_ep_) {
        stage_ = MpSessionStage::NetError;
    } else if (ptype == CTRL_LOBBY_STATE && !is_host_ && from == host_ep_) {
        last_lobby_state_ms_ = now_ms;
        if (roster_snapshot_ok_ || pending_start_received_ || stage_ != MpSessionStage::ClientInLobby) return;
        read_lobby_state_body(data, len, off);
    } else if (ptype == CTRL_CLIENT_UPDATE && is_host_ && stage_ == MpSessionStage::HostingLobby) {
        uint8_t sid = 0, h = 0, c = 0, acc = 0;
        std::string nm;
        if (!rd_u8(data, len, off, sid) || !rd_u8(data, len, off, h) ||
            !rd_u8(data, len, off, c) || !rd_u8(data, len, off, acc) ||
            !rd_str(data, len, off, nm)) return;
        if (sid > 0 && sid < 8 && slots_[sid].occupied && slots_[sid].endpoint == from) {
            slots_[sid].last_heard_ms = now_ms;
            uint8_t sp = 0, tm = 0;
            const bool has_sp_tm = rd_u8(data, len, off, sp) && rd_u8(data, len, off, tm);
            uint32_t edit_seq = 0, seen_rev = lobby_rules_rev_;
            const bool has_seq = has_sp_tm && rd_u32(data, len, off, edit_seq);
            const bool has_rev = has_seq && rd_u32(data, len, off, seen_rev);
            if (has_seq && edit_seq != 0 && edit_seq < slots_[sid].acked_edit_seq) {
                return;  // drop stale out-of-order client edit
            }
            slots_[sid].house = h % 3u;
            if (!is_colour_taken(c % 8u, sid)) {
                slots_[sid].colour = c % 8u;
            }
            // Ignore a stale Accept from before the latest major rule/map change
            if (!has_rev || seen_rev >= lobby_rules_rev_) {
                slots_[sid].accepted = (acc != 0);
            }
            if (!nm.empty()) slots_[sid].name = nm.substr(0, 14);
            if (has_sp_tm) {   // [modern MP] own position / team
                const int8_t want = static_cast<int8_t>(static_cast<int>(sp) - 1);
                if (!spawn_taken(want, sid, -1)) slots_[sid].spawn = want;   // first come, first served
                slots_[sid].team = tm % 5u;
            }
            if (has_seq && edit_seq != 0) {
                slots_[sid].acked_edit_seq = edit_seq;
            }
            broadcast_lobby_state(now_ms);
        }
    } else if (ptype == CTRL_LOBBY_CHAT) {
        // LAN browser: our own broadcast comes back over the broadcast and the loopback copy; the line is
        // already in the log (send_lobby_chat), so drop the echoes
        if (stage_ == MpSessionStage::BrowsingLan && is_own_lan_echo(from)) return;
        // in a room, chat comes from the host (client) or from a player in the room (host)
        if (!is_host_ && stage_ == MpSessionStage::ClientInLobby && from != host_ep_) return;
        if (is_host_ && stage_ == MpSessionStage::HostingLobby) {
            bool member = false;
            for (int i = 1; i < 8; ++i) member = member || (slots_[i].occupied && !slots_[i].is_ai && slots_[i].endpoint == from);
            if (!member) return;
        }
        std::string line;
        if (rd_str(data, len, off, line) && !line.empty()) {
            lobby_chat_.push_back(line);
            if (lobby_chat_.size() > 32) lobby_chat_.pop_front();
            if (is_host_ && stage_ == MpSessionStage::HostingLobby) {
                for (int i = 1; i < 8; ++i) {
                    if (slots_[i].occupied && !slots_[i].is_ai && slots_[i].endpoint != from) {
                        sock_.send_to(slots_[i].endpoint, data, len, now_ms);
                    }
                }
            }
        }
    } else if (ptype == CTRL_REBIND && is_host_ && mode_ != MpTransportMode::SpawnIni) {
        uint8_t side = 0;
        uint32_t lo = 0, hi = 0;
        if (!rd_u8(data, len, off, side) || !rd_u32(data, len, off, lo) || !rd_u32(data, len, off, hi)) return;
        const uint64_t token = static_cast<uint64_t>(hi) << 32 | lo;
        if (side == 0 || side >= 8) return;
        auto& s = slots_[side];
        if (!s.occupied || s.is_ai || s.disconnected || s.rebind_token == 0 || s.rebind_token != token) return;
        if (s.endpoint != from) {
            std::fprintf(stderr, "[MP] side %u moved %s -> %s\n", static_cast<unsigned>(side),
                         s.endpoint.to_string().c_str(), from.to_string().c_str());
            s.endpoint = from;
        }
        s.last_heard_ms = now_ms;
    } else if (ptype == CTRL_RELAY_INTRO && mode_ == MpTransportMode::InternetRelay && from == relay_ep_ &&
               allow_direct_) {
        uint16_t tid = 0;
        uint8_t v6 = 0;
        if (!rd_u16(data, len, off, tid) || !rd_u8(data, len, off, v6) || off + 18 > len) return;
        NetEndpoint cand{};
        cand.is_ipv6 = v6 != 0;
        std::memcpy(cand.addr.data(), data + off, 16);
        off += 16;
        if (!rd_u16(data, len, off, cand.port) || cand.port == 0) return;
        int idx = -1;
        if (is_host_) {
            for (int i = 1; i < 8 && idx < 0; ++i) {
                const auto& s = slots_[i];
                if (s.occupied && !s.is_ai && s.allow_direct && s.endpoint.tunnel_id == tid) idx = i;
            }
        } else if (tid != 0 && tid == host_ep_.tunnel_id) {
            idx = 0;
        }
        if (idx < 0) return;
        auto& p = punch_[idx];
        if (p.tid != tid) p = PunchState{};
        p.tid = tid;
        p.cand = cand;
        p.start_ms = now_ms;   // (re)start the fast punching window
        send_punch(idx, now_ms);
    } else if (ptype == CTRL_PUNCH && mode_ == MpTransportMode::InternetRelay && allow_direct_) {
        uint8_t side = 0, heard = 0;
        uint32_t lo = 0, hi = 0;
        if (!rd_u8(data, len, off, side) || !rd_u32(data, len, off, lo) || !rd_u32(data, len, off, hi) ||
            !rd_u8(data, len, off, heard)) return;
        const uint64_t token = static_cast<uint64_t>(hi) << 32 | lo;
        const NetEndpoint raw = sock_.last_raw_from();
        if (raw.tunnel_id != 0 || raw == relay_ep_ || token == 0) return;   // must come directly
        int idx = -1;
        uint16_t tid = 0;
        if (is_host_) {
            if (side >= 1 && side < 8) {
                const auto& s = slots_[side];
                if (s.occupied && !s.is_ai && !s.disconnected && s.allow_direct && s.endpoint.tunnel_id != 0 &&
                    s.rebind_token == token) {
                    idx = side;
                    tid = s.endpoint.tunnel_id;
                }
            }
        } else if (side == local_side_ && token == rebind_token_ && host_ep_.tunnel_id != 0) {
            idx = 0;
            tid = host_ep_.tunnel_id;
        }
        if (idx < 0) return;
        auto& p = punch_[idx];
        if (p.tid != tid) p = PunchState{};
        p.tid = tid;
        if (p.start_ms == 0) p.start_ms = now_ms;
        p.via = raw;
        p.validated = true;
        p.last_rx_ms = now_ms;
        if (heard != 0) p.last_heard_ms = now_ms;
        if (now_ms >= p.last_tx_ms + 100) send_punch(idx, now_ms);
    } else if (ptype == CTRL_KICK && !is_host_ && from == host_ep_) {
        stage_ = MpSessionStage::NetError;
    } else if (ptype == CTRL_KEEPALIVE && is_host_ && stage_ == MpSessionStage::HostingLobby) {
        for (int i = 1; i < 8; ++i) {
            if (slots_[i].occupied && !slots_[i].is_ai && slots_[i].endpoint == from) slots_[i].last_heard_ms = now_ms;
        }
    } else if (ptype == CTRL_LEAVE && is_host_ && stage_ == MpSessionStage::HostingLobby) {
        bool freed = false;
        for (int i = 1; i < 8; ++i) {
            if (slots_[i].occupied && !slots_[i].is_ai && slots_[i].endpoint == from) {
                slots_[i] = LobbyPlayerSlot{};
                freed = true;
            }
        }
        if (freed) broadcast_lobby_state(now_ms);
    } else if (ptype == CTRL_LEAVE && !is_host_ && from == host_ep_ &&
               (stage_ == MpSessionStage::ClientInLobby || stage_ == MpSessionStage::JoiningLobby)) {
        stage_ = MpSessionStage::NetError;
    } else if (ptype == CTRL_RELAY_WELCOME && mode_ == MpTransportMode::InternetRelay && from == relay_ep_) {
        uint16_t tid = 0;
        uint32_t cookie = 0, key = 0;
        if (!rd_u16(data, len, off, tid) || !rd_u32(data, len, off, cookie) || cookie == 0) return;
        rd_u32(data, len, off, key);
        relay_cookie_ = cookie;
        if (tid != 0) relay_key_ = key;
        if (tid == 0) {
            send_relay_hello(now_ms);   // prove we receive at this address
        } else if (!sock_.using_tunnel() || sock_.local_tunnel_id() != tid) {
            sock_.configure_tunnel(relay_ep_, tid);
            std::vector<uint8_t> q;
            relay_head(q, CTRL_RELAY_LIST_REQ);
            sock_.send_to(relay_ep_, q.data(), q.size(), now_ms);
        }
    } else if (ptype == CTRL_RELAY_ROOMS && mode_ == MpTransportMode::InternetRelay && from == relay_ep_) {
        uint8_t page = 0, pages = 0, n_rooms = 0;
        if (!rd_u8(data, len, off, page) || !rd_u8(data, len, off, pages) || !rd_u8(data, len, off, n_rooms) ||
            pages == 0 || page >= pages) {
            return;
        }
        if (page == 0) {
            relay_pages_.clear();
            relay_next_page_ = 0;
        }
        if (page != relay_next_page_) return;   // a page went missing: wait for the next full list
        for (uint8_t i = 0; i < n_rooms; ++i) {
            DiscoveredRoom r{};
            uint8_t pw = 0, prog = 0;
            if (!rd_u32(data, len, off, r.room_id) ||
                !rd_u16(data, len, off, r.host_tunnel_id) ||
                !rd_u8(data, len, off, r.human_count) ||
                !rd_u8(data, len, off, r.max_players) ||
                !rd_u8(data, len, off, pw) ||
                !rd_u8(data, len, off, prog) ||
                !rd_str(data, len, off, r.room_name) ||
                !rd_str(data, len, off, r.host_name) ||
                !rd_str(data, len, off, r.map_code)) break;
            r.has_password = (pw != 0);
            r.in_progress = (prog != 0);
            r.is_internet_room = true;
            r.last_seen_ms = now_ms;
            relay_pages_.push_back(std::move(r));
        }
        if (++relay_next_page_ == pages) {
            rooms_ = std::move(relay_pages_);
            relay_pages_.clear();
            relay_next_page_ = 0;
        }
    } else if (ptype == CTRL_RELAY_USERS && mode_ == MpTransportMode::InternetRelay && from == relay_ep_) {
        uint16_t total = 0;
        uint8_t n_users = 0;
        if (!rd_u16(data, len, off, total) || !rd_u8(data, len, off, n_users)) return;
        relay_users_total_ = total;
        relay_users_.clear();
        for (uint8_t i = 0; i < n_users; ++i) {
            std::string u;
            if (!rd_str(data, len, off, u)) break;
            relay_users_.push_back(std::move(u));
        }
    } else if (ptype == CTRL_RELAY_CHATLOG && mode_ == MpTransportMode::InternetRelay && from == relay_ep_) {
        uint8_t n_chats = 0;
        if (!rd_u8(data, len, off, n_chats)) return;
        lobby_chat_.clear();
        for (uint8_t i = 0; i < n_chats; ++i) {
            std::string c;
            if (!rd_str(data, len, off, c)) break;
            lobby_chat_.push_back(std::move(c));
        }
    }
}

void LockstepSession::handle_westwood_frame(const NetEndpoint& from, const uint8_t* data, size_t len, uint64_t now_ms,
                                            GameWorld* world, const GameData* gd, AudioEngine* audio) {
    if (len < 8) return;
    size_t off = 0;
    uint32_t rel_seq = 0;
    uint16_t wire_type = 0, wire_aux = 0;
    rd_u32(data, len, off, rel_seq);
    rd_u16(data, len, off, wire_type);
    rd_u16(data, len, off, wire_aux);

    // Star modes (LAN, direct IP, internet relay): a client hears only the host, the host only the players in
    // its room, and each player speaks only for its own side (the host forwards the others). Only spawn.ini
    // (mesh, addresses given by the file) still learns a peer's address from its packets.
    const bool star = mode_ != MpTransportMode::SpawnIni;
    int link = -1;   // slot of the physical sender
    if (star) {
        if (!is_host_) {
            if (!host_ep_.valid() || from != host_ep_) return;
            link = 0;
        } else {
            for (int i = 1; i < 8 && link < 0; ++i) {
                if (slots_[i].occupied && !slots_[i].is_ai && slots_[i].endpoint == from) link = i;
            }
            if (link < 0) return;
        }
    }
    auto speaks_for = [&](uint8_t side) { return !star || !is_host_ || static_cast<int>(side) == link; };

    // Map physical packet sender endpoint to slot index (without clobbering peer slots on hub-forwarded packets!)
    auto find_sender_slot = [&](uint8_t side_hint) -> int {
        if (star) return link;
        for (int i = 0; i < 8; ++i) {
            if (slots_[i].occupied && !slots_[i].is_ai && slots_[i].endpoint == from) return i;
        }
        if ((is_host_ || !host_ep_.valid() || from != host_ep_) &&
            side_hint < 8 && slots_[side_hint].occupied && !slots_[side_hint].is_ai) {
            slots_[side_hint].endpoint = from;
            return side_hint;
        }
        return -1;
    };

    if (wire_type == kWireReliableAck) {
        uint32_t acked_seq = 0;
        uint8_t acker_side = 0;
        if (!rd_u32(data, len, off, acked_seq) || !rd_u8(data, len, off, acker_side)) return;
        if (star && static_cast<int>(acker_side) != link) return;
        unacked_.erase(std::remove_if(unacked_.begin(), unacked_.end(), [&](const PendingReliablePacket& p) {
            return p.dest_slot == acker_side && p.reliable_seq == acked_seq;
        }), unacked_.end());
        return;
    }

    if (wire_type == kWireSyncPulse) {
        uint32_t rem_tick = 0, rem_sent_seq = 0, ping_ts = 0, rem_crc32 = 0;
        uint16_t rem_lat = 5;
        uint8_t rem_side = 0, pad = 0;
        if (!rd_u32(data, len, off, rem_tick) ||
            !rd_u32(data, len, off, rem_sent_seq) ||
            !rd_u16(data, len, off, rem_lat) ||
            !rd_u8(data, len, off, rem_side) ||
            !rd_u8(data, len, off, pad) ||
            !rd_u32(data, len, off, ping_ts)) return;
        const bool has_full_crc32 = rd_u32(data, len, off, rem_crc32);
        if (rem_side >= 8 || rem_side == local_side_ || slots_[rem_side].disconnected || !speaks_for(rem_side)) return;
        slots_[rem_side].last_heard_ms = now_ms;
        if (!is_host_ && rem_side == 0) host_max_rtt_ms_ = static_cast<uint32_t>(pad) * 4u;   // older hosts send 0

        // Echo ping timestamp (0x03ED) only on direct hop
        const int link_sender = find_sender_slot(rem_side);
        if (ping_ts != 0 && link_sender == static_cast<int>(rem_side)) {
            std::vector<uint8_t> echo;
            wr_u32(echo, kD2kWireMagic);
            wr_u32(echo, 0);
            wr_u16(echo, kWirePingEcho);
            wr_u16(echo, 0);
            wr_u32(echo, ping_ts);
            wr_u8(echo, local_side_);
            sock_.send_to(from, echo.data(), echo.size(), now_ms);
        }

        // Hub-and-spoke sync pulse relay: Host forwards Client i's 0x03EA pulse to all other human clients
        if (is_host_) {
            std::vector<uint8_t> fwd(4 + len);
            const uint32_t wm = kD2kWireMagic;
            std::memcpy(fwd.data(), &wm, 4);
            std::memcpy(fwd.data() + 4, data, len);
            for (uint8_t dst = 1; dst < 8; ++dst) {
                if (dst != rem_side && slots_[dst].occupied && !slots_[dst].is_ai &&
                    !slots_[dst].disconnected && slots_[dst].endpoint.valid()) {
                    sock_.send_to(slots_[dst].endpoint, fwd.data(), fwd.size(), now_ms);
                }
            }
        }

        // 0x45ca20 CanAdvanceTick proof: if all orders up to rem_sent_seq have already arrived,
        // then rem_side has issued NO further orders up through rem_tick + rem_lat - 1
        if (expected_order_seq_[rem_side] > rem_sent_seq) {
            const uint32_t proven_clear = rem_tick + std::max<uint32_t>(1, rem_lat) - 1;
            cleared_until_tick_[rem_side] = std::max(cleared_until_tick_[rem_side], proven_clear);
        }

        // 0x45aab0 150-tick circular full 32-bit CRC-32 sync verification
        uint32_t our_crc32 = 0;
        if (rem_tick > 0 && lookup_sync_ring(rem_tick, our_crc32)) {
            const bool mismatch = has_full_crc32
                                      ? (our_crc32 != rem_crc32)
                                      : (static_cast<uint16_t>(our_crc32 & 0xFFFFu) != wire_aux);
            if (mismatch) {
                oos_tick_ = rem_tick;
                oos_reason_ = 1u;
                oos_peer_side_ = rem_side;
                oos_local_crc32_ = our_crc32;
                oos_remote_crc32_ = has_full_crc32 ? rem_crc32 : wire_aux;
                std::fprintf(stderr,
                             "[MP OOS] CRC mismatch at tick %u vs peer %u: local=%08X remote=%08X\n",
                             rem_tick, static_cast<unsigned>(rem_side), oos_local_crc32_, oos_remote_crc32_);
                stage_ = MpSessionStage::OutOfSync;
            }
        }
        return;
    }

    if (wire_type == kWirePingEcho) {
        uint32_t orig_ts = 0;
        uint8_t rem_side = 0;
        if (rd_u32(data, len, off, orig_ts) && rd_u8(data, len, off, rem_side) && rem_side < 8 &&
            (!star || static_cast<int>(rem_side) == link)) {
            const uint32_t now32 = static_cast<uint32_t>(now_ms & 0xFFFFFFFFu);
            if (now32 >= orig_ts) {
                slots_[rem_side].rtt_ms = (slots_[rem_side].rtt_ms * 3u + (now32 - orig_ts)) / 4u;
            }
        }
        return;
    }

    if (wire_type == kWireRosterSnapshot) {
        const int sslot = find_sender_slot(0);
        if (rel_seq != 0) {
            const int link_slot = (sslot >= 0 && sslot < 8) ? sslot : 0;
            auto& st = slots_[link_slot];
            if (rel_seq > st.recv_rel_base + 256u) return;
            std::vector<uint8_t> ack;
            wr_u32(ack, kD2kWireMagic);
            wr_u32(ack, 0);
            wr_u16(ack, kWireReliableAck);
            wr_u16(ack, 0);
            wr_u32(ack, rel_seq);
            wr_u8(ack, local_side_);
            sock_.send_to(from, ack.data(), ack.size(), now_ms);
            if (!st.accept_reliable_seq(rel_seq)) return;
        }
        if (!is_host_ && from == host_ep_ && read_lobby_state_body(data, len, off)) {
            roster_snapshot_ok_ = true;
            try_finalize_client_start();
        }
        return;
    }

    if (wire_type == kWireMapTransfer) {
        uint16_t total_c = 0, c_len = 0;
        uint8_t sender_side = 0;
        std::string mcode;
        if (!rd_u16(data, len, off, total_c) || !rd_u8(data, len, off, sender_side) ||
            !rd_str(data, len, off, mcode) || !rd_u16(data, len, off, c_len) ||
            off + c_len > len || total_c == 0 || total_c > 64u || wire_aux >= total_c) {
            return;
        }
        const int sslot = find_sender_slot(sender_side);
        if (sslot >= 0) slots_[sslot].last_heard_ms = now_ms;
        if (rel_seq != 0 && sender_side < 8) {
            const int link_slot = (sslot >= 0 && sslot < 8) ? sslot : static_cast<int>(sender_side);
            auto& st = slots_[link_slot];
            if (rel_seq > st.recv_rel_base + 256u) return;  // Out of 256-slot window: withhold ACK so sender retries
            std::vector<uint8_t> ack;
            wr_u32(ack, kD2kWireMagic);
            wr_u32(ack, 0);
            wr_u16(ack, kWireReliableAck);
            wr_u16(ack, 0);
            wr_u32(ack, rel_seq);
            wr_u8(ack, local_side_);
            sock_.send_to(from, ack.data(), ack.size(), now_ms);

            if (!st.accept_reliable_seq(rel_seq)) return;
        }
        if (!is_host_ && host_ep_.valid() && from == host_ep_) {   // the map comes only from the host
            if (rx_map_code_ != mcode || rx_map_chunks_.size() != total_c) {
                rx_map_code_ = mcode;
                rx_map_chunks_.assign(total_c, {});
            }
            rx_map_chunks_[wire_aux].assign(data + off, data + off + c_len);
            try_finalize_client_start();
        }
        return;
    }

    if (wire_type != kWireStandardOrder || len < 36) return;

    SimOrder ord{};
    uint32_t sender_dpid = 0;
    uint8_t raw_otype = 0, pad = 0;
    rd_u32(data, len, off, ord.exec_tick);
    rd_u32(data, len, off, ord.order_seq);
    rd_u32(data, len, off, sender_dpid);
    rd_u32(data, len, off, ord.param_u32);
    rd_u16(data, len, off, ord.unit_count);
    rd_u16(data, len, off, ord.param_u16);
    rd_u16(data, len, off, ord.target_x);
    rd_u16(data, len, off, ord.target_y);
    rd_u16(data, len, off, ord.target_idx);
    rd_u8(data, len, off, ord.target_side);
    rd_u8(data, len, off, raw_otype);
    rd_u8(data, len, off, ord.side);
    rd_u8(data, len, off, pad);
    ord.order_type = static_cast<OrderType>(raw_otype);

    const uint16_t cnt = std::min<uint16_t>(ord.unit_count, 64);
    const size_t str_off = off;
    for (uint16_t i = 0; i < cnt; ++i) {
        uint16_t v = 0;
        if (rd_u16(data, len, off, v)) ord.entity_ids[i] = v;
    }

    if (ord.side >= 8 || !speaks_for(ord.side)) return;
    const int sslot = find_sender_slot(ord.side);
    if (sslot >= 0) slots_[sslot].last_heard_ms = now_ms;
    if (ord.side < 8) slots_[ord.side].last_heard_ms = now_ms;

    // Reliable ACK & per-physical-link 256-slot sliding-window duplicate filter (0x45ad80)
    if (rel_seq != 0 && ord.side < 8) {
        const int link_slot = (sslot >= 0 && sslot < 8) ? sslot : static_cast<int>(ord.side);
        auto& st = slots_[link_slot];
        if (rel_seq > st.recv_rel_base + 256u) {
            return;  // Out of 256-slot window: withhold ACK so sender retransmits after gap closes
        }
        std::vector<uint8_t> ack;
        wr_u32(ack, kD2kWireMagic);
        wr_u32(ack, 0);
        wr_u16(ack, kWireReliableAck);
        wr_u16(ack, 0);
        wr_u32(ack, rel_seq);
        wr_u8(ack, local_side_);
        sock_.send_to(from, ack.data(), ack.size(), now_ms);

        if (!st.accept_reliable_seq(rel_seq)) {
            return;  // Already processed on this physical link
        }

        // Hub-and-spoke relay: if Host receives from Client i in multi-peer lobby, forward to other clients
        if (is_host_ && !(raw_otype >= 0x13u && raw_otype <= 0x34u && slots_[ord.side].disconnected)) {
            std::vector<uint8_t> fwd(4 + len);
            const uint32_t wm = kD2kWireMagic;
            std::memcpy(fwd.data(), &wm, 4);
            std::memcpy(fwd.data() + 4, data, len);
            for (uint8_t dst = 1; dst < 8; ++dst) {
                if (dst != ord.side && slots_[dst].occupied && !slots_[dst].is_ai && !slots_[dst].disconnected) {
                    send_reliable_wire(dst, fwd, now_ms);
                }
            }
        }
    }

    // System opcodes < 0x13
    // start and drop come only from the host (a client never sends them)
    const bool from_host = !is_host_ && host_ep_.valid() && from == host_ep_;
    if (raw_otype == kSysStartModel && !is_host_) {
        if (!from_host) return;
        random_seed_ = ord.exec_tick;
        synced_game_speed_ = std::clamp(static_cast<int>(ord.param_u32), 15, 100);
        expected_map_chunks_ = ord.param_u16;
        pending_start_received_ = true;
        order_latency_ticks_ = 5;
        sent_order_seq_.fill(0);
        expected_order_seq_.fill(1);
        cleared_until_tick_.fill(order_latency_ticks_ - 1);
    reset_latency_state();
        try_finalize_client_start();
        return;
    }
    if (raw_otype == kSysWaitReadyAck && ord.side < 8) {
        slots_[ord.side].ready_loaded = true;
        if (stage_ == MpSessionStage::StartingHandshake && is_all_players_ready()) {
            stage_ = MpSessionStage::InGameLockstep;
        }
        return;
    }
    if (raw_otype == kSysSetGameSpeed) {
        synced_game_speed_ = std::clamp(static_cast<int>(ord.param_u32), 15, 100);
        return;
    }
    if (raw_otype == kSysPlayerLeave && ord.side < 8 && ord.side != local_side_) {
        mark_leaving(ord.side, ord.order_seq);   // older builds send seq 0: immediate, as before
        return;
    }
    if (raw_otype == kSysDropPlayer && ord.side < 8 && ord.side != local_side_ && !is_host_ && world) {
        if (!from_host) return;
        apply_drop(*world, ord.side, ord.order_seq, ord.exec_tick);
        return;
    }
    if (raw_otype == kSysInGameChatMsg) {
        const size_t max_chars = std::min<size_t>(cnt * 2, len - str_off);
        size_t slen = 0;
        while (slen < max_chars && data[str_off + slen] != 0) ++slen;
        const std::string text(reinterpret_cast<const char*>(data + str_off), slen);
        if (!text.empty() && (ord.target_side == 0xFFu || ord.target_side == local_side_)) {
            if (world) world->add_hud_message(text, 400);
            if (audio && gd) {
                const std::string wav = gd->get_sample_wav(gd->get_sample_id("S_CHATMSG"));
                if (!wav.empty()) audio->play_sample(wav, false);   // S_CHATMSG: 0x454120.c:121 / 0x45c740 (0, 0, 0)
            }
        }
        return;
    }

    // Gameplay order 0x13..0x34: enforce contiguous order_seq reassembly (0x45d120 / 0x8fcb00)
    if (raw_otype >= 0x13u && raw_otype <= 0x34u && ord.side < 8 && world && !slots_[ord.side].disconnected) {
        auto& ooo = remote_out_of_order_[ord.side];
        // a real peer is never far ahead of the next expected order; anything else would only pile up here
        constexpr uint32_t kMaxOrderLookahead = 4096;
        if (ord.order_seq > expected_order_seq_[ord.side] + kMaxOrderLookahead || ooo.size() >= kMaxOrderLookahead) return;
        ooo.push_back(ord);
        std::sort(ooo.begin(), ooo.end(), [](const SimOrder& a, const SimOrder& b) {
            return a.order_seq < b.order_seq;
        });
        while (!ooo.empty() && ooo.front().order_seq <= expected_order_seq_[ord.side] &&
               !(leave_pending_[ord.side] && ooo.front().order_seq > leave_final_seq_[ord.side])) {
            if (ooo.front().order_seq == expected_order_seq_[ord.side]) {
                const SimOrder& ready_ord = ooo.front();
                if (ready_ord.exec_tick <= world->tick) {
                    // Late arrival before tick barrier cleared -> causality violation
                    oos_tick_ = ready_ord.exec_tick;
                    oos_reason_ = 2u;
                    oos_peer_side_ = ord.side;
                    oos_local_crc32_ = world->tick;
                    oos_remote_crc32_ = ready_ord.exec_tick;
                    std::fprintf(stderr,
                                 "[MP OOS] Late order from peer %u: exec_tick=%u <= world.tick=%u (seq=%u)\n",
                                 static_cast<unsigned>(ord.side), ready_ord.exec_tick, world->tick, ready_ord.order_seq);
                    stage_ = MpSessionStage::OutOfSync;
                    return;
                }
                world->enqueue_order(ready_ord);
                cleared_until_tick_[ord.side] = std::max(cleared_until_tick_[ord.side], ready_ord.exec_tick - 1u);
                ++expected_order_seq_[ord.side];
            }
            ooo.erase(ooo.begin());
        }
        if (leave_pending_[ord.side] && expected_order_seq_[ord.side] > leave_final_seq_[ord.side]) {
            leave_pending_[ord.side] = false;
            slots_[ord.side].disconnected = true;
            ooo.clear();
        }
    }
}
#endif  // D2K_RELAY_ONLY

// ============================================================================
// Lightweight Public Internet Room Directory + UDP NAT Relay Server
// ============================================================================
// The relay logic is relaycore::RelayCore (platform/relay_core.h), shared with tools/d2k_relay_server.cpp.
bool MultiplayerRelayServer::start(uint16_t port) {
    stop();
    if (!sock_.open(port, false, false)) return false;
    core_ = std::make_unique<relaycore::RelayCore>([this](const relaycore::Addr& to, const uint8_t* d, size_t n) {
        NetEndpoint ep{};
        ep.is_ipv6 = to.v6;
        ep.addr = to.a;
        ep.port = to.port;
        sock_.send_to(ep, d, n);
    });
    last_prune_ms_ = 0;
    return true;
}

void MultiplayerRelayServer::stop() {
    sock_.close();
    core_.reset();
}

void MultiplayerRelayServer::poll_once(uint64_t now_ms) {
    if (!sock_.is_open() || !core_) return;
    uint8_t buf[1500];
    NetEndpoint from{};
    for (int iter = 0; iter < 256; ++iter) {
        const int n = sock_.recv_from(from, buf, sizeof(buf), now_ms);
        if (n <= 0) break;
        relaycore::Addr a{};
        a.v6 = from.is_ipv6;
        a.a = from.addr;
        a.port = from.port;
        core_->on_datagram(a, buf, static_cast<size_t>(n), now_ms);
    }
    if (now_ms >= last_prune_ms_ + 500) {
        last_prune_ms_ = now_ms;
        core_->prune(now_ms);
    }
}

int MultiplayerRelayServer::run_blocking_daemon(uint16_t port) {
    if (!start(port)) {
        std::fprintf(stderr, "MultiplayerRelayServer: failed to bind UDP port %u\n", port);
        return 1;
    }
    std::printf("Dune 2000 Internet Room Directory & UDP NAT Relay listening on port %u...\n", sock_.bound_port());
    uint64_t tick_ms = 1000;
    for (;;) {
        poll_once(tick_ms);
        sleep_short_ms(5);
        tick_ms += 5;
    }
}

}  // namespace d2k
