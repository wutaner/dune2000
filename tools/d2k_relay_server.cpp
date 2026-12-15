// ============================================================================
// d2k-relay: Standalone Zero-Dependency Public Room Directory & UDP NAT Relay
// ============================================================================
// Single-file C++20 server (POSIX + Winsock2, IPv4 + IPv6 dual-stack).
// Speaks:
//   1. Dune 2000 Online Room Directory & Global Lobby Chat ("D2ML" 0x4C4D3244)
//   2. CnCNet5-compatible 4-byte [u16 src_id_be, u16 dst_id_be] UDP NAT Relay
//
// Standalone build on any Linux/macOS VPS:
//   g++ -std=c++20 -O2 tools/d2k_relay_server.cpp -o d2k-relay   (needs src/platform/relay_core.h)
// Windows MinGW-w64 build:
//   x86_64-w64-mingw32-g++ -std=c++20 -O2 tools/d2k_relay_server.cpp -lws2_32 -o d2k-relay.exe

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

#include "../src/platform/relay_core.h"

namespace {

constexpr uint16_t kDefaultRelayPort  = 27901;
volatile std::sig_atomic_t g_stop_requested = 0;

void on_sigint(int) {
    g_stop_requested = 1;
}

uint64_t monotonic_ms() {
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

using Endpoint = d2k::relaycore::Addr;

void set_nonblocking(intptr_t fd) {
#ifdef _WIN32
    u_long nb = 1;
    ::ioctlsocket(static_cast<SOCKET>(fd), FIONBIO, &nb);
#else
    const int flags = ::fcntl(static_cast<int>(fd), F_GETFL, 0);
    ::fcntl(static_cast<int>(fd), F_SETFL, flags | O_NONBLOCK);
#endif
}

void close_sock(intptr_t& fd) {
    if (fd >= 0) {
#ifdef _WIN32
        ::closesocket(static_cast<SOCKET>(fd));
#else
        ::close(static_cast<int>(fd));
#endif
        fd = -1;
    }
}

class StandaloneRelayDaemon {
public:
    ~StandaloneRelayDaemon() {
        close_sock(fd4_);
        close_sock(fd6_);
    }

    bool bind_dual_stack(uint16_t port) {
#ifdef _WIN32
        WSADATA wsa{};
        WSAStartup(MAKEWORD(2, 2), &wsa);
        const SOCKET s4 = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (s4 == INVALID_SOCKET) return false;
        fd4_ = static_cast<intptr_t>(s4);
#else
        fd4_ = ::socket(AF_INET, SOCK_DGRAM, 0);
        if (fd4_ < 0) return false;
#endif
        int one = 1;
#ifdef _WIN32
        setsockopt(static_cast<SOCKET>(fd4_), SOL_SOCKET, SO_REUSEADDR,
                   reinterpret_cast<const char*>(&one), sizeof(one));
#else
        setsockopt(static_cast<int>(fd4_), SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
#endif
        set_nonblocking(fd4_);

        sockaddr_in sin4{};
        sin4.sin_family = AF_INET;
        sin4.sin_addr.s_addr = htonl(INADDR_ANY);
        sin4.sin_port = htons(port);
#ifdef _WIN32
        if (::bind(static_cast<SOCKET>(fd4_), reinterpret_cast<const sockaddr*>(&sin4), sizeof(sin4)) < 0) {
            close_sock(fd4_);
            return false;
        }
        socklen_t slen = sizeof(sin4);
        if (::getsockname(static_cast<SOCKET>(fd4_), reinterpret_cast<sockaddr*>(&sin4), &slen) == 0) {
            bound_port_ = ntohs(sin4.sin_port);
        } else {
            bound_port_ = port;
        }
        const SOCKET s6 = ::socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
        if (s6 != INVALID_SOCKET) fd6_ = static_cast<intptr_t>(s6);
#else
        if (::bind(static_cast<int>(fd4_), reinterpret_cast<const sockaddr*>(&sin4), sizeof(sin4)) < 0) {
            close_sock(fd4_);
            return false;
        }
        socklen_t slen = sizeof(sin4);
        if (::getsockname(static_cast<int>(fd4_), reinterpret_cast<sockaddr*>(&sin4), &slen) == 0) {
            bound_port_ = ntohs(sin4.sin_port);
        } else {
            bound_port_ = port;
        }
        fd6_ = ::socket(AF_INET6, SOCK_DGRAM, 0);
#endif
        if (fd6_ >= 0) {
#ifdef _WIN32
            setsockopt(static_cast<SOCKET>(fd6_), IPPROTO_IPV6, IPV6_V6ONLY,
                       reinterpret_cast<const char*>(&one), sizeof(one));
            setsockopt(static_cast<SOCKET>(fd6_), SOL_SOCKET, SO_REUSEADDR,
                       reinterpret_cast<const char*>(&one), sizeof(one));
#else
            setsockopt(static_cast<int>(fd6_), IPPROTO_IPV6, IPV6_V6ONLY, &one, sizeof(one));
            setsockopt(static_cast<int>(fd6_), SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
#endif
            set_nonblocking(fd6_);
            sockaddr_in6 sin6{};
            sin6.sin6_family = AF_INET6;
            sin6.sin6_addr = in6addr_any;
            sin6.sin6_port = htons(bound_port_);
#ifdef _WIN32
            if (::bind(static_cast<SOCKET>(fd6_), reinterpret_cast<const sockaddr*>(&sin6), sizeof(sin6)) < 0) {
                close_sock(fd6_);
            }
#else
            if (::bind(static_cast<int>(fd6_), reinterpret_cast<const sockaddr*>(&sin6), sizeof(sin6)) < 0) {
                close_sock(fd6_);
            }
#endif
        }
        return true;
    }

    int run(uint16_t port) {
        if (!bind_dual_stack(port)) {
            std::fprintf(stderr, "d2k-relay: failed to bind UDP port %u\n", port);
            return 1;
        }
        std::printf("d2k-relay: Dune 2000 Room Directory & UDP NAT Relay listening on UDP port %u (IPv4%s)\n",
                    bound_port_, (fd6_ >= 0) ? " + IPv6" : "");
        std::fflush(stdout);

        while (!g_stop_requested) {
            wait_readable(10);
            const uint64_t now_ms = monotonic_ms();
            drain_socket(false, now_ms);
            if (fd6_ >= 0) drain_socket(true, now_ms);
            prune_expired(now_ms);
        }
        std::printf("\nd2k-relay: shutting down cleanly.\n");
        return 0;
    }

private:
    void wait_readable(int timeout_ms) {
#ifdef _WIN32
        WSAPOLLFD pfds[2]{};
        ULONG nfds = 0;
        if (fd4_ >= 0) { pfds[nfds].fd = static_cast<SOCKET>(fd4_); pfds[nfds].events = POLLRDNORM; ++nfds; }
        if (fd6_ >= 0) { pfds[nfds].fd = static_cast<SOCKET>(fd6_); pfds[nfds].events = POLLRDNORM; ++nfds; }
        if (nfds > 0) WSAPoll(pfds, nfds, timeout_ms);
#else
        pollfd pfds[2]{};
        nfds_t nfds = 0;
        if (fd4_ >= 0) { pfds[nfds].fd = static_cast<int>(fd4_); pfds[nfds].events = POLLIN; ++nfds; }
        if (fd6_ >= 0) { pfds[nfds].fd = static_cast<int>(fd6_); pfds[nfds].events = POLLIN; ++nfds; }
        if (nfds > 0) ::poll(pfds, nfds, timeout_ms);
#endif
    }

    void send_datagram(const Endpoint& ep, const uint8_t* data, size_t len) {
        if (ep.v6) {
            if (fd6_ < 0) return;
            sockaddr_in6 sin6{};
            sin6.sin6_family = AF_INET6;
            std::memcpy(&sin6.sin6_addr, ep.a.data(), 16);
            sin6.sin6_port = htons(ep.port);
#ifdef _WIN32
            ::sendto(static_cast<SOCKET>(fd6_), reinterpret_cast<const char*>(data), static_cast<int>(len), 0,
                     reinterpret_cast<const sockaddr*>(&sin6), sizeof(sin6));
#else
            ::sendto(static_cast<int>(fd6_), data, len, 0,
                     reinterpret_cast<const sockaddr*>(&sin6), sizeof(sin6));
#endif
            return;
        }
        if (fd4_ < 0) return;
        sockaddr_in sin4{};
        sin4.sin_family = AF_INET;
        std::memcpy(&sin4.sin_addr, ep.a.data(), 4);
        sin4.sin_port = htons(ep.port);
#ifdef _WIN32
        ::sendto(static_cast<SOCKET>(fd4_), reinterpret_cast<const char*>(data), static_cast<int>(len), 0,
                 reinterpret_cast<const sockaddr*>(&sin4), sizeof(sin4));
#else
        ::sendto(static_cast<int>(fd4_), data, len, 0,
                 reinterpret_cast<const sockaddr*>(&sin4), sizeof(sin4));
#endif
    }

    void drain_socket(bool v6, uint64_t now_ms) {
        uint8_t buf[1500];
        for (int iter = 0; iter < 128; ++iter) {
            Endpoint from{};
            int n = -1;
            if (v6) {
                sockaddr_in6 sin6{};
                socklen_t slen = sizeof(sin6);
#ifdef _WIN32
                n = ::recvfrom(static_cast<SOCKET>(fd6_), reinterpret_cast<char*>(buf), sizeof(buf), 0,
                               reinterpret_cast<sockaddr*>(&sin6), &slen);
#else
                n = static_cast<int>(::recvfrom(static_cast<int>(fd6_), buf, sizeof(buf), 0,
                                                reinterpret_cast<sockaddr*>(&sin6), &slen));
#endif
                if (n > 0) {
                    from.v6 = true;
                    std::memcpy(from.a.data(), &sin6.sin6_addr, 16);
                    from.port = ntohs(sin6.sin6_port);
                }
            } else {
                sockaddr_in sin4{};
                socklen_t slen = sizeof(sin4);
#ifdef _WIN32
                n = ::recvfrom(static_cast<SOCKET>(fd4_), reinterpret_cast<char*>(buf), sizeof(buf), 0,
                               reinterpret_cast<sockaddr*>(&sin4), &slen);
#else
                n = static_cast<int>(::recvfrom(static_cast<int>(fd4_), buf, sizeof(buf), 0,
                                                reinterpret_cast<sockaddr*>(&sin4), &slen));
#endif
                if (n > 0) {
                    from.v6 = false;
                    std::memcpy(from.a.data(), &sin4.sin_addr, 4);
                    from.port = ntohs(sin4.sin_port);
                }
            }
            if (n <= 0) break;
            handle_datagram(from, buf, static_cast<size_t>(n), now_ms);
        }
    }

    void handle_datagram(const Endpoint& from, const uint8_t* buf, size_t len, uint64_t now_ms) {
        core_.on_datagram(from, buf, len, now_ms);
    }

    void prune_expired(uint64_t now_ms) {
        if (now_ms < last_prune_ms_ + 500) return;
        last_prune_ms_ = now_ms;
        core_.prune(now_ms);
    }

    intptr_t fd4_ = -1;
    intptr_t fd6_ = -1;
    uint16_t bound_port_ = 0;
    uint64_t last_prune_ms_ = 0;
    d2k::relaycore::RelayCore core_{[this](const Endpoint& to, const uint8_t* d, size_t n) { send_datagram(to, d, n); }};
};

}  // namespace

int main(int argc, char** argv) {
    std::signal(SIGINT, on_sigint);
#ifndef _WIN32
    std::signal(SIGTERM, on_sigint);
#endif

    uint16_t port = kDefaultRelayPort;
    for (int i = 1; i < argc; ++i) {
        if ((std::strcmp(argv[i], "--port") == 0 || std::strcmp(argv[i], "-p") == 0) && i + 1 < argc) {
            port = static_cast<uint16_t>(std::clamp(std::atoi(argv[++i]), 1, 65535));
        } else if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0) {
            std::printf("Usage: d2k-relay [--port <udp_port>]  (default: %u)\n", kDefaultRelayPort);
            return 0;
        } else if (argv[i][0] != '-') {
            port = static_cast<uint16_t>(std::clamp(std::atoi(argv[i]), 1, 65535));
        }
    }

    StandaloneRelayDaemon daemon;
    return daemon.run(port);
}
