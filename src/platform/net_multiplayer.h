#pragma once

#ifndef D2K_RELAY_ONLY
#include "game/world.h"
#endif

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "platform/relay_core.h"

namespace d2k {

inline constexpr uint16_t kDefaultMpGamePort = 27900;
inline constexpr uint16_t kDefaultMpRelayPort = 27901;

// Dual-stack IPv4 / IPv6 endpoint + optional 16-bit CnCNet5 / Internet Relay tunnel ID
struct NetEndpoint {
    bool is_ipv6 = false;
    std::array<uint8_t, 16> addr{};  // IPv4 in [0..3] or IPv6 in [0..15]
    uint16_t port = 0;
    uint16_t tunnel_id = 0;          // >0 when routed via [Tunnel] / MultiplayerRelayServer

    bool valid() const { return port != 0 || tunnel_id != 0; }
    bool operator==(const NetEndpoint& o) const {
        if (tunnel_id != 0 || o.tunnel_id != 0) return tunnel_id == o.tunnel_id;
        return is_ipv6 == o.is_ipv6 && port == o.port && addr == o.addr;
    }
    bool operator!=(const NetEndpoint& o) const { return !(*this == o); }
    std::string to_string() const;
    static bool parse(const std::string& host_port, uint16_t default_port, NetEndpoint& out);
};

// Optional deterministic packet jitter / reordering / loss injector for Phase 4 Lockstep Stress Verification
struct NetImpairmentConfig {
    bool enabled = false;
    uint32_t max_jitter_ms = 0;      // 0..100ms random per-packet delivery delay
    uint32_t reorder_pct = 0;        // 0..100% chance of extra +15ms reorder bump
    uint32_t drop_pct = 0;           // 0..50% unreliable/raw datagram drop (reliable 0x03E8 auto-retransmits!)
    uint32_t rng_state = 0xC0FFEE01u;
};

struct DelayedPacket {
    uint64_t deliver_ms = 0;
    NetEndpoint dest;
    std::vector<uint8_t> data;
};

// Non-blocking dual-stack IPv4 + IPv6 POSIX UDP socket with optional CnCNet5 4-byte [u16 src, u16 dst] tunnel framing
class DualUdpSocket {
public:
    DualUdpSocket() = default;
    ~DualUdpSocket();
    DualUdpSocket(const DualUdpSocket&) = delete;
    DualUdpSocket& operator=(const DualUdpSocket&) = delete;

    bool open(uint16_t port, bool enable_broadcast = true, bool reuse_port = false);
    void close();
    bool is_open() const { return fd4_ >= 0 || fd6_ >= 0; }
    uint16_t bound_port() const { return bound_port_; }

    void configure_tunnel(const NetEndpoint& relay_server, uint16_t local_tunnel_id);
    void clear_tunnel() { use_tunnel_ = false; local_tunnel_id_ = 0; routes_.clear(); }

    // Direct routes past the relay (hole punching): packets for tunnel id `tid` go straight to `ep` while
    // `send_direct`, and packets from `ep` come back as if from tunnel id `tid`, so the session above sees one
    // identity whichever way a packet went.
    struct DirectRoute {
        uint16_t tid = 0;
        NetEndpoint ep{};
        bool send_direct = false;
    };
    void set_direct_routes(std::vector<DirectRoute> routes) { routes_ = std::move(routes); }
    const NetEndpoint& last_raw_from() const { return last_raw_from_; }   // before tunnel / route mapping
    bool debug_block_direct = false;   // self-test: direct packets vanish both ways
    bool using_tunnel() const { return use_tunnel_; }
    uint16_t local_tunnel_id() const { return local_tunnel_id_; }

    void set_impairment(const NetImpairmentConfig& cfg) { impairment_ = cfg; }
    void flush_delayed(uint64_t now_ms);

    bool send_to(const NetEndpoint& ep, const uint8_t* data, size_t len, uint64_t now_ms = 0);
    // [modern MP] sends to the directed broadcast of every real LAN interface (lan_interfaces()), falling back to
    // 255.255.255.255 when there is none, plus 127.0.0.1 for a second copy on the same machine.
    bool broadcast_lan(uint16_t port, const uint8_t* data, size_t len);
    int recv_from(NetEndpoint& out_from, uint8_t* buf, size_t max_len, uint64_t now_ms = 0);

private:
    bool send_raw(const NetEndpoint& ep, const uint8_t* data, size_t len);

    intptr_t fd4_ = -1;
    intptr_t fd6_ = -1;
    uint16_t bound_port_ = 0;
    bool use_tunnel_ = false;
    NetEndpoint tunnel_ep_{};
    uint16_t local_tunnel_id_ = 0;
    NetImpairmentConfig impairment_{};
    std::vector<DelayedPacket> delayed_out_;
    std::vector<DirectRoute> routes_;
    NetEndpoint last_raw_from_{};
};

#ifndef D2K_RELAY_ONLY
// Discovered LAN or Internet Room entry (feeds IPXLobby.uil gameList & IntLobby.uil WOLlist)
// [modern MP] an IPv4 interface of this machine. `lan` = a real LAN card: up, broadcast-capable, not loopback,
// not point-to-point / tunnel (utun*, tun*, ppp*, ipsec*, Windows tunnel/PPP adapters) and not in the
// 198.18.0.0/15 range proxy apps (Surge, Clash, ...) give their virtual adapters.
struct LocalIfaceV4 {
    std::array<uint8_t, 4> addr{};
    std::array<uint8_t, 4> mask{};
    std::array<uint8_t, 4> bcast{};
    bool lan = false;
};
std::vector<LocalIfaceV4> local_ipv4_interfaces();
// [modern MP] where a joiner sends to for a LAN room: the announce's source if that is on one of our LAN subnets
// (or loopback / IPv6), else the first host address the announce lists that is, else the source anyway.
NetEndpoint pick_lan_host_endpoint(const NetEndpoint& from, const std::vector<std::array<uint8_t, 4>>& host_addrs,
                                   const std::vector<LocalIfaceV4>& mine);
bool lan_iface_name_is_virtual(const std::string& name);
bool ipv4_is_proxy_virtual(const std::array<uint8_t, 4>& a);

struct DiscoveredRoom {
    uint32_t room_id = 0;
    std::string room_name;
    std::string host_name;
    std::string map_code;
    uint8_t human_count = 1;
    uint8_t max_players = 4;
    bool has_password = false;
    bool in_progress = false;
    bool is_internet_room = false;
    uint16_t host_tunnel_id = 0;
    NetEndpoint host_ep{};
    uint64_t last_seen_ms = 0;
    std::vector<std::string> player_names;
};

struct LobbyPlayerSlot {
    bool occupied = false;
    bool is_ai = false;
    bool is_host = false;
    bool is_spectator = false;
    bool accepted = false;       // ClientMP.uil / CGameSes.uil "Accept" toggle (reset when Host changes options! 0x415b80)
    bool ready_loaded = false;   // WaitForPlayers (0x448230) 0x07 barrier
    bool disconnected = false;
    uint8_t house = 0;           // 0=Atreides, 1=Harkonnen, 2=Ordos
    uint8_t colour = 0;          // lobby: swatch 0..7 (kNetSwatchToCol); from the start on: COLOURS.BIN 0..7
    uint8_t handicap = 1;        // 0..2 (AlterHandicap 0x491c60)
    int8_t spawn = -1;           // [modern MP] start position: -1 random, n = n-th map spawn flag
    uint8_t team = 0;            // [modern MP] 0 none, 1..4 = A..D (same team = allied from the start)
    std::string name;
    NetEndpoint endpoint{};
    uint32_t next_send_rel_seq = 1;
    uint32_t recv_rel_base = 0;
    std::array<uint64_t, 4> recv_rel_mask{};
    uint32_t rtt_ms = 20;
    uint64_t last_heard_ms = 0;
    uint64_t rebind_token = 0;   // host side: secret given at join; a REBIND with it moves `endpoint`
    bool allow_direct = false;   // host side: the player allows a direct connection (JOIN_REQ flag)
    uint8_t intro_tries = 0;     // host side: INTRO_REQs sent to the relay for this player
    uint64_t last_intro_ms = 0;
    uint32_t acked_edit_seq = 0; // host side: latest CTRL_CLIENT_UPDATE edit_seq applied for this slot

    bool accept_reliable_seq(uint32_t rel_seq) {
        if (rel_seq <= recv_rel_base) return false;
        const uint32_t delta = rel_seq - recv_rel_base - 1u;
        if (delta >= 256u) return false;
        const size_t word = delta >> 6;
        const uint64_t bit = 1ULL << (delta & 63u);
        if ((recv_rel_mask[word] & bit) != 0ULL) return false;
        recv_rel_mask[word] |= bit;
        while ((recv_rel_mask[0] & 1ULL) != 0ULL) {
            recv_rel_mask[0] = (recv_rel_mask[0] >> 1) | ((recv_rel_mask[1] & 1ULL) << 63);
            recv_rel_mask[1] = (recv_rel_mask[1] >> 1) | ((recv_rel_mask[2] & 1ULL) << 63);
            recv_rel_mask[2] = (recv_rel_mask[2] >> 1) | ((recv_rel_mask[3] & 1ULL) << 63);
            recv_rel_mask[3] >>= 1;
            ++recv_rel_base;
        }
        return true;
    }
};

struct PendingReliablePacket {
    uint8_t dest_slot = 0;
    uint32_t reliable_seq = 0;
    uint64_t last_sent_ms = 0;
    uint32_t retries = 0;
    std::vector<uint8_t> wire_bytes;
};

struct SyncRingEntry {
    uint32_t tick = 0xFFFFFFFFu;
    uint32_t crc32 = 0;
    uint16_t latency = 5;
};

enum class MpTransportMode : uint8_t {
    None = 0,
    Lan,
    DirectIp,
    InternetRelay,
    SpawnIni,
};

enum class MpSessionStage : uint8_t {
    Idle = 0,
    BrowsingLan,
    BrowsingInternet,
    HostingLobby,
    JoiningLobby,
    ClientInLobby,
    StartingHandshake,  // foundMP.uil: SetModelLatency (0x4470a0) + WaitForPlayers (0x448230)
    InGameLockstep,
    OutOfSync,          // oosync.uil
    PeerTimeout,        // mTimeout.uil / iTimeout.uil
    NetError,           // netError.uil
};

// Complete Section 2.2 spawn.ini schema (DUNE2000.DAT 0x8d2fe0 + CnCNet5 + MissionLauncher)
struct SpawnPeerDesc {
    bool present = false;
    std::string name;
    int side_house = 0;
    int color = 0;
    std::string ip;
    uint16_t port = 0;
};

struct SpawnIniConfig {
    std::string scenario = "2PLAY1";
    std::string scenario_name;
    uint32_t seed = 12345u;
    int game_speed = 100;
    int my_side_id = 0;
    bool is_single_player = false;
    int difficulty = 1;
    int mission_number = 0;
    std::string player_name = "Commander";
    int player_house = 0;
    int player_color = 0;
    int player_handicap = 1;
    int credits = 7000;
    int tech_level = 7;
    int unit_count = 2;
    int ai_players = 0;
    bool crates = true;
    int worms = 1;
    uint16_t local_port = kDefaultMpGamePort;
    bool is_host = true;
    bool is_lan = true;
    bool forced_alliances = false;
    bool random_spawns = true;

    std::array<int, 8> spawn_locations{-1, -1, -1, -1, -1, -1, -1, -1};
    std::array<int, 8> house_countries{-1, -1, -1, -1, -1, -1, -1, -1};
    std::array<int, 8> house_colors{-1, -1, -1, -1, -1, -1, -1, -1};
    std::array<int, 8> house_handicaps{1, 1, 1, 1, 1, 1, 1, 1};
    std::array<bool, 8> is_spectator{};
    std::array<std::array<uint8_t, 8>, 8> alliances{};
    std::array<SpawnPeerDesc, 8> others{};

    bool has_tunnel = false;
    std::string tunnel_ip;
    uint16_t tunnel_port = 0;
    uint16_t tunnel_id = 0;
};

bool parse_spawn_ini(const std::string& path, SpawnIniConfig& out);

// Binary big-endian 4-char tag writer for Westwood / CnCNet stats.dmp (0x8d3660)
// end_reason: 1 = normal win/loss, 2 = AI takeover, 3 = out-of-sync
bool write_stats_dmp(const std::string& path, const GameWorld& world, int end_reason,
                     int human_count, int ai_count, int start_credits, int start_units, int tech_level);

// Authoritative Westwood/Gruntmods Lockstep + Lobby Session Manager
class LockstepSession {
public:
    LockstepSession();
    ~LockstepSession();

    void shutdown();
    bool is_active() const { return stage_ != MpSessionStage::Idle; }
    MpSessionStage stage() const { return stage_; }
    MpTransportMode mode() const { return mode_; }
    bool is_host() const { return is_host_; }
    uint8_t local_side() const { return local_side_; }
    uint16_t bound_port() const { return sock_.bound_port(); }

    // Discovery & Internet Relay browsing
    bool start_lan_browser(const std::string& player_name, uint8_t house, uint8_t colour,
                           uint16_t discovery_port = kDefaultMpGamePort);
    bool connect_internet_relay(const std::string& relay_host_port, const std::string& handle,
                                const std::string& password, uint8_t house, uint8_t colour);

    // Hosting & Joining
    bool host_room(MpTransportMode mode, const std::string& room_name, const std::string& host_name,
                   uint8_t house, uint8_t colour, const std::string& map_code, uint8_t max_players = 6,
                   const std::string& password = "", uint16_t listen_port = kDefaultMpGamePort);
    bool join_room(const DiscoveredRoom& room, const std::string& player_name,
                   uint8_t house, uint8_t colour, const std::string& password = "");
    bool join_direct_ip(const std::string& host_port, const std::string& player_name,
                        uint8_t house, uint8_t colour, const std::string& password = "",
                        uint16_t local_bind_port = 0);
    bool start_from_spawn_ini(const SpawnIniConfig& sp_cfg, MultiplayerMatchConfig& out_match_cfg);

    // Pre-game Lobby mutations (0x415b80 / 0x413d60 / 0x491c60)
    void set_local_identity(const std::string& name, uint8_t house, uint8_t colour);
    void host_set_match_options(const std::string& map_code, int unit_count, int tech_level,
                                int credits, int ai_players, bool crates, int worms,
                                int map_max_players = 0);
    void host_set_ai_mode(bool use_modern_ai, int ai_difficulty);
    void host_cycle_handicap(int slot_idx);
    void host_kick_slot(int slot_idx);
    // start position / team of a human slot (is_ai_row false) or of the k-th AI player (is_ai_row true)
    void host_set_start(int row, bool is_ai_row, int8_t spawn);
    void host_set_team(int row, bool is_ai_row, uint8_t team);
    // [modern MP] AI house per AI row: 0=Atreides, 1=Harkonnen, 2=Ordos, 0xFF=Random
    void host_set_ai_house(int ai_row, uint8_t house);
    // a client choosing its own start position / team (sent to the host, which refuses a taken position)
    void client_set_start(int8_t spawn);
    void client_set_team(uint8_t team);
    bool spawn_taken(int8_t spawn, int except_slot, int except_ai) const;
    int8_t ai_spawn(int k) const { return (k >= 0 && k < 8) ? ai_spawn_[k] : -1; }
    uint8_t ai_team(int k) const { return (k >= 0 && k < 8) ? ai_team_[k] : 0; }
    uint8_t ai_house(int k) const { return (k >= 0 && k < 8) ? ai_house_[k] : 0xFFu; }
    void client_toggle_accept();
    bool can_host_start() const;
    bool host_initiate_start(uint32_t explicit_seed = 0, const std::string& data_dir = "");
    void send_lobby_chat(const std::string& text);

    // Lockstep Match Lifecycle
    bool consume_match_launch_ready(MultiplayerMatchConfig& out_cfg);
    void notify_local_map_loaded();
    bool is_all_players_ready() const;

    // Gameplay Order Queueing & Turn Barrier (0x457810, 0x45ca20, 0x45aab0)
    void submit_local_order(SimOrder ord, GameWorld& world);
    void broadcast_game_speed(int game_speed_pct);
    void send_ingame_chat(const std::string& msg, int target_side = -1, GameWorld* local_world = nullptr,
                          const GameData* gd = nullptr, AudioEngine* audio = nullptr);
    void leave_match(bool surrender_destroy, GameWorld* world = nullptr,
                     const GameData* gd = nullptr, AudioEngine* audio = nullptr);
    // Lobby: tell the host (or, as host, the clients) that we are gone. Does not shut down.
    void announce_lobby_leave();
    // Leave whatever stage we are in (lobby CTRL_LEAVE, in-game PlayerLeave flushed up to 400 ms), then shutdown.
    void leave_and_flush(GameWorld* world, const GameData* gd, AudioEngine* audio, uint64_t (*now_fn)());

    void pump_network(uint64_t now_ms, GameWorld* world = nullptr,
                      const GameData* gd = nullptr, AudioEngine* audio = nullptr);
    bool can_advance_tick(uint32_t next_tick, uint64_t now_ms);
    void on_tick_advanced(uint32_t completed_tick, uint32_t sync_crc32, uint64_t now_ms);

    // Accessors for UI & Tests
    bool is_colour_taken(uint8_t swatch, int ignore_slot = -1) const;
    uint8_t local_colour() const { return local_colour_; }
    const std::vector<DiscoveredRoom>& discovered_rooms() const { return rooms_; }
    const std::vector<std::string>& lobby_users() const { return relay_users_; }
    uint16_t lobby_users_total() const { return relay_users_total_; }   // on the relay; lobby_users() lists 64 at most
    const std::deque<std::string>& lobby_chat_log() const { return lobby_chat_; }
    const std::array<LobbyPlayerSlot, 8>& slots() const { return slots_; }
    const std::string& room_name() const { return room_name_; }
    const std::string& map_code() const { return map_code_; }
    int unit_count() const { return unit_count_; }
    int tech_level() const { return tech_level_; }
    int start_credits() const { return credits_; }
    int ai_players() const { return ai_players_; }
    bool crates_enabled() const { return crates_; }
    int worms_level() const { return worms_; }
    bool use_modern_ai() const { return use_modern_ai_; }
    int ai_difficulty() const { return ai_difficulty_; }
    int max_players() const { return max_players_; }
    int synced_game_speed() const { return synced_game_speed_; }
    uint32_t order_latency_ticks() const { return order_latency_ticks_; }
    uint32_t random_seed() const { return random_seed_; }
    bool is_out_of_sync() const { return stage_ == MpSessionStage::OutOfSync; }
    uint32_t out_of_sync_tick() const { return oos_tick_; }
    uint8_t out_of_sync_reason() const { return oos_reason_; }  // 1=CRC mismatch, 2=Late order arrival
    uint8_t out_of_sync_peer() const { return oos_peer_side_; }
    uint32_t out_of_sync_local_crc32() const { return oos_local_crc32_; }
    uint32_t out_of_sync_remote_crc32() const { return oos_remote_crc32_; }
    uint64_t stall_elapsed_ms() const { return stall_elapsed_ms_; }
    uint32_t debug_cleared_until(int s) const { return cleared_until_tick_[s & 7]; }
    uint32_t debug_expected_seq(int s) const { return expected_order_seq_[s & 7]; }
    uint32_t debug_sent_seq(int s) const { return sent_order_seq_[s & 7]; }
    int connected_human_count() const;
    int ready_human_count() const;
    void set_impairment(const NetImpairmentConfig& cfg) { sock_.set_impairment(cfg); }
    void flush_delayed(uint64_t now_ms) { sock_.flush_delayed(now_ms); }
    void set_resend_timeout_ms(uint32_t ms) { resend_timeout_ms_ = ms; }
    // relay games: try a direct connection to the host / players first (default on)
    void set_allow_direct(bool on) { allow_direct_ = on; }
    // relay games: packets to this slot (host: a player; client: 0 = the host) currently go direct
    bool direct_link_active(int slot, uint64_t now_ms) const {
        if (slot < 0 || slot >= 8) return false;
        const auto& p = punch_[static_cast<size_t>(slot)];
        return p.validated && p.last_heard_ms != 0 && now_ms < p.last_heard_ms + 3000;
    }
    DualUdpSocket& debug_socket() { return sock_; }
    // self-test hook: reopen our socket on a new port, which is how a NAT rebinding looks to the host
    bool debug_reopen_socket() { sock_.close(); return sock_.open(0, false, false); }
    // Real-time length of one sim tick at the current game speed (used to turn RTT into latency ticks)
    void set_tick_interval_ms(double ms) { tick_ms_hint_ = ms; }
    // Adaptive order latency: one-way delay to the slowest peer -> ticks, clamped to [5, 40]
    static uint32_t latency_ticks_for(uint32_t one_way_ms, double tick_ms);
    static constexpr uint32_t kMinLatencyTicks = 5;
    static constexpr uint32_t kMaxLatencyTicks = 40;

private:
    void reset_client_accepts();
    void broadcast_lobby_state(uint64_t now_ms);
    void write_lobby_state_body(std::vector<uint8_t>& p) const;
    void write_lan_announce(std::vector<uint8_t>& a) const;   // CTRL_LAN_ANNOUNCE (+ trailing host LAN addresses)
    bool is_own_lan_echo(const NetEndpoint& from) const;      // our own broadcast / loopback copy coming back
    void send_client_update(uint64_t now_ms = 0);
    bool read_lobby_state_body(const uint8_t* data, size_t len, size_t& off);
    void send_reliable_wire(uint8_t dest_slot, const std::vector<uint8_t>& payload, uint64_t now_ms);
    void broadcast_reliable_wire(const std::vector<uint8_t>& payload, uint64_t now_ms);
    void retransmit_unacked(uint64_t now_ms);
    void handle_packet(const NetEndpoint& from, const uint8_t* data, size_t len, uint64_t now_ms,
                       GameWorld* world, const GameData* gd, AudioEngine* audio);
    void handle_westwood_frame(const NetEndpoint& from, const uint8_t* data, size_t len, uint64_t now_ms,
                               GameWorld* world, const GameData* gd, AudioEngine* audio);
    void build_match_config(MultiplayerMatchConfig& out_cfg) const;
    bool lookup_sync_ring(uint32_t tick, uint32_t& out_crc32) const;
    void reset_latency_state();
    void mark_leaving(uint8_t side, uint32_t final_seq);
    void apply_drop(GameWorld& world, uint8_t side, uint32_t final_seq, uint32_t takeover_tick);
    void host_drop_silent_peers(GameWorld& world, uint64_t now_ms);
    uint32_t desired_latency_ticks() const;
    void adapt_latency(uint64_t now_ms);
    void write_sync_pulse(std::vector<uint8_t>& pulse, uint32_t tick, uint32_t crc32, uint64_t now_ms) const;

    DualUdpSocket sock_;
    DualUdpSocket lan_disc_sock_;
    MpTransportMode mode_ = MpTransportMode::None;
    MpSessionStage stage_ = MpSessionStage::Idle;
    bool is_host_ = false;
    uint8_t local_side_ = 0;
    uint32_t room_id_ = 0;
    std::string room_name_ = "Arrakis Battle";
    std::string password_;
    std::string local_name_ = "Commander";
    uint8_t local_house_ = 0;
    uint8_t local_colour_ = 0;

    NetEndpoint host_ep_{};
    NetEndpoint relay_ep_{};
    uint32_t relay_cookie_ = 0;            // from the relay's WELCOME; every request to the relay carries it
    uint32_t relay_key_ = 0;               // also from the WELCOME; with the cookie, lets the relay follow us
    uint64_t rebind_token_ = 0;            // client: from JOIN_ACK, lets the host follow us to a new address
    std::string relay_password_;
    std::vector<DiscoveredRoom> relay_pages_;   // room list pages being collected
    uint8_t relay_next_page_ = 0;
    uint16_t relay_users_total_ = 0;
    void relay_head(std::vector<uint8_t>& p, uint8_t type) const;   // magic, type, cookie
    void send_relay_hello(uint64_t now_ms);
    void send_relay_room(uint8_t humans, bool in_progress, uint64_t now_ms);

    // Hole punching past the relay (relay_core.h INTRO): host <-> each relayed player. A PUNCH carries the
    // player's side and JOIN_ACK secret, so only the two of them can make one; a side sends straight to the
    // other only while the other confirms hearing its PUNCHes (`heard`), otherwise the tunnel is used.
    struct PunchState {
        uint16_t tid = 0;          // the other side's tunnel id
        NetEndpoint cand{};        // address the relay told us
        NetEndpoint via{};         // address a valid PUNCH came from
        bool validated = false;
        uint64_t start_ms = 0, last_tx_ms = 0, last_rx_ms = 0, last_heard_ms = 0;
    };
    std::array<PunchState, 8> punch_{};   // host: per player slot; client: [0] = the host
    bool allow_direct_ = true;
    void send_punch(int idx, uint64_t now_ms);
    void update_punching(uint64_t now_ms);
    uint16_t discovery_port_ = kDefaultMpGamePort;

    std::string map_code_ = "2PLAY1";
    int unit_count_ = 2;
    int tech_level_ = 7;
    int credits_ = 7000;
    int ai_players_ = 0;
    bool crates_ = true;
    int worms_ = 1;
    bool use_modern_ai_ = false;
    int ai_difficulty_ = 1;
    int max_players_ = 6;
    int synced_game_speed_ = 100;
    uint32_t random_seed_ = 12345u;
    bool match_launch_pending_ = false;
    bool pending_start_received_ = false;
    uint16_t expected_map_chunks_ = 0;
    std::string rx_map_code_;
    std::vector<std::vector<uint8_t>> rx_map_chunks_;
    void try_finalize_client_start();
    bool has_forced_alliances_ = false;
    std::array<std::array<uint8_t, 8>, 8> forced_alliances_{};
    std::array<int8_t, 8> fixed_spawns_{-1, -1, -1, -1, -1, -1, -1, -1};

    std::array<LobbyPlayerSlot, 8> slots_{};
    std::vector<DiscoveredRoom> rooms_;
    std::vector<std::string> relay_users_;
    std::deque<std::string> lobby_chat_;
    std::vector<PendingReliablePacket> unacked_;

    // Lockstep execution & sync state (0x4e3ae8, 0x6b9210, 0x6b8af0)
    uint32_t order_latency_ticks_ = 5;
    uint32_t resend_timeout_ms_ = 120;
    std::array<uint32_t, 8> sent_order_seq_{};
    std::array<uint32_t, 8> expected_order_seq_{};
    std::array<uint32_t, 8> cleared_until_tick_{};
    std::array<std::vector<SimOrder>, 8> remote_out_of_order_{};
    std::array<SyncRingEntry, 150> sync_ring_{};
    size_t sync_ring_head_ = 0;
    uint32_t last_completed_tick_ = 0;
    uint32_t oos_tick_ = 0;
    uint8_t oos_reason_ = 0;
    uint8_t oos_peer_side_ = 0;
    uint32_t oos_local_crc32_ = 0;
    uint32_t oos_remote_crc32_ = 0;
    uint64_t last_beacon_ms_ = 0;
    uint64_t last_pulse_ms_ = 0;
    uint64_t stall_start_ms_ = 0;
    uint64_t stall_elapsed_ms_ = 0;
    uint64_t last_lobby_state_ms_ = 0;
    bool roster_snapshot_ok_ = false;
    std::array<int8_t, 8> ai_spawn_{-1, -1, -1, -1, -1, -1, -1, -1};
    std::array<uint8_t, 8> ai_team_{};
    std::array<uint8_t, 8> ai_house_{0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu};
    // [modern MP] race-free client lobby edits: monotonic edit_seq + host ack + rules revision
    uint32_t lobby_rules_rev_ = 0;         // incremented only on major rule/map changes that clear Accept
    uint32_t client_edit_seq_ = 0;         // client: bumped on each local lobby edit
    uint32_t client_acked_seq_ = 0;        // client: highest edit_seq confirmed by host CTRL_LOBBY_STATE
    uint64_t last_client_update_ms_ = 0;   // client: last resend time while edit_seq > acked_seq
    uint32_t promised_until_ = 4;          // highest tick we told the others holds no further orders of ours
    uint32_t last_exec_tick_ = 0;
    uint64_t lat_lower_since_ms_ = 0;
    uint32_t host_max_rtt_ms_ = 0;         // client: worst client RTT reported by the host
    double tick_ms_hint_ = 1600.0 / 60.0;
    std::array<bool, 8> leave_pending_{};
    std::array<uint32_t, 8> leave_final_seq_{};
    std::array<bool, 8> drop_applied_{};
public:
    static constexpr uint64_t kInGameDropMs = 10000;   // host drops a client silent this long
private:
    static constexpr uint64_t kLobbyPeerTimeoutMs = 8000;
};
#endif  // D2K_RELAY_ONLY

// Embeddable / CLI-runnable Public Internet Room Directory + CnCNet5-Compatible UDP NAT Relay Server
class MultiplayerRelayServer {
public:
    bool start(uint16_t port = kDefaultMpRelayPort);
    void stop();
    bool is_running() const { return sock_.is_open(); }
    uint16_t port() const { return sock_.bound_port(); }
    size_t client_count() const { return core_ ? core_->client_count() : 0; }
    size_t room_count() const { return core_ ? core_->room_count() : 0; }
    uint64_t forwarded_count() const { return core_ ? core_->forwarded() : 0; }
    void poll_once(uint64_t now_ms);
    int run_blocking_daemon(uint16_t port = kDefaultMpRelayPort);

private:
    DualUdpSocket sock_;
    std::unique_ptr<relaycore::RelayCore> core_;
    uint64_t last_prune_ms_ = 0;
};

}  // namespace d2k
