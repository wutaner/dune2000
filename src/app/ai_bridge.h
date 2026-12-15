#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace d2k {

struct GameData;
struct GameWorld;
class AudioEngine;

namespace ai_bridge {

struct BridgeConfig {
    uint16_t port = 27910;
    uint8_t controlled_side_mask = 0;  // bit s = side s is controlled by external AI (original CAI disabled)
    bool headless_stepping = false;    // true => allow {"cmd":"step","ticks":N}
    // Optional callback to dump a battlefield screenshot (path -> ok).
    std::function<bool(const std::string& path)> dump_screen_fn;
};

// Parse a comma-separated side list like "1" or "0,1,2" into a bitmask (bits 0..7).
uint8_t parse_side_mask(const std::string& csv);

// Disable original CAI on every side present in side_mask so external AI has exclusive control.
void apply_external_ai_sides(GameWorld& world, uint8_t side_mask);

// Pure JSON-line request dispatcher (usable directly in unit tests without opening sockets).
std::string handle_request(const std::string& json_line,
                           GameWorld& world,
                           const GameData& gd,
                           AudioEngine* audio,
                           const BridgeConfig& cfg);

// Non-blocking localhost-only (127.0.0.1) NDJSON TCP server.
class BridgeServer {
public:
    BridgeServer() = default;
    ~BridgeServer();

    BridgeServer(const BridgeServer&) = delete;
    BridgeServer& operator=(const BridgeServer&) = delete;

    bool start(uint16_t port);
    void stop();
    bool is_running() const { return listen_fd_ >= 0; }
    uint16_t port() const { return bound_port_; }

    // Non-blocking poll: accept new clients, read complete lines, execute commands, write responses.
    // Returns number of requests processed.
    int poll(GameWorld& world, const GameData& gd, AudioEngine* audio, const BridgeConfig& cfg, int wait_ms = 0);

private:
    struct ClientConn {
        intptr_t fd = -1;
        std::string rx_buf;
    };

    intptr_t listen_fd_ = -1;
    uint16_t bound_port_ = 0;
#ifdef _WIN32
    bool wsa_started_ = false;
#endif
    std::vector<ClientConn> clients_;
};

}  // namespace ai_bridge
}  // namespace d2k
