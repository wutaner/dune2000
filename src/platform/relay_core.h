#pragma once

// Room directory + UDP relay logic, shared by the public relay (tools/d2k_relay_server.cpp, runs on a VPS)
// and the in-game relay (MultiplayerRelayServer, --relay-server). Pure logic: the caller owns the socket,
// passes every datagram to on_datagram() and calls prune() now and then.
//
// Protocol (control packets start with "D2ML", then a type byte; tunnel packets start with the big-endian
// [u16 src tunnel id][u16 dst tunnel id] header, then the game packet):
//   HELLO    20  client -> relay  [str handle][str password][u32 cookie, 0 until the relay sent one]
//                                 [u32 flags: bit 0 = may be introduced for a direct connection]
//   WELCOME  21  relay -> client  [u16 tunnel id][u32 cookie][u32 key]; tunnel id 0 = "send HELLO again with
//                                 this cookie" (key 0)
//   REBIND   29  client -> relay  [u16 tunnel id][u32 cookie][u32 key], every second: if the client's address
//                                 changed (NAT rebinding, a phone switching networks), the relay moves its
//                                 entry to the new address and the tunnel id stays, so a running game goes on
//   REG_ROOM 22  client -> relay  [u32 cookie][u32 room id][u8 humans][u8 max players][u8 password?]
//                                 [u8 in progress][str room name][str host name][str map code]
//   LIST_REQ 23  client -> relay  [u32 cookie]
//   CHAT     25  client -> relay  [u32 cookie][str text]
//   ROOMS    26  relay -> client  [u8 page][u8 pages][u8 n] n x [u32 room id][u16 host tunnel id][u8 humans]
//                                 [u8 max players][u8 password?][u8 in progress][str name][str host][str map]
//   USERS    27  relay -> client  [u16 total][u8 n] n x [str handle]
//   CHATLOG  28  relay -> client  [u8 n] n x [str "handle: text"]
//   INTRO_REQ 30 host -> relay    [u32 cookie][u16 player tunnel id]: introduce us to a player in our room
//   INTRO    31  relay -> both    [u16 other tunnel id][u8 ipv6?][16 address][u16 port]; the two then try to
//                                 reach each other directly (hole punching) and fall back to the tunnel
//
// Safety rules (a public relay must not be usable against its own players or against third parties):
// - The relay keeps nothing for an address until it has proved it receives there: the first WELCOME carries
//   a cookie computed from the address and a secret, and only a HELLO that returns it makes a client entry.
//   A WELCOME (15 bytes) is never larger than the HELLO that caused it (shorter HELLOs are ignored).
// - Only cookie + key (64 bits, seen only by the client) move an entry to another address.
// - An address is told only to someone playing with its owner, and only when both allowed it: the asker owns
//   a room, the other side last sent tunnel packets to the asker, and both HELLOs had flag bit 0.
// - Every other control packet must carry the cookie of the entry for its address.
// - A tunnel packet is forwarded only from the address that owns its source tunnel id, to a known client,
//   within a per-client packet rate.
// - Clients (in total and per IP address), rooms, room list size, list and chat rates are all capped.
// - A room id belongs to the client that registered it first; chat lines carry the relay's own handle.

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

namespace d2k::relaycore {

constexpr uint32_t kControlMagic = 0x4C4D3244u;   // "D2ML"
constexpr uint32_t kWireMagic = 0x574D3244u;      // "D2MW"

enum CtrlType : uint8_t {
    kHello = 20,
    kWelcome = 21,
    kRegRoom = 22,
    kListReq = 23,
    kChat = 25,
    kRooms = 26,
    kUsers = 27,
    kChatLog = 28,
    kRebind = 29,
    kIntroReq = 30,
    kIntro = 31,
};

constexpr size_t kMaxClients = 4096;
constexpr size_t kMaxClientsPerIp = 16;          // one address (a household, a café behind one NAT)
constexpr size_t kMaxRooms = 1024;
constexpr uint64_t kClientTtlMs = 30000;
constexpr uint64_t kRoomTtlMs = 6000;            // hosts refresh every 750 ms
constexpr uint64_t kSecretRotateMs = 600000;     // cookie secret changes every 10 min (the previous one still counts)
constexpr uint64_t kListIntervalMs = 500;        // browsers ask every 750 ms
constexpr uint64_t kListCacheMs = 250;           // list replies are rebuilt at most 4 times a second
constexpr uint64_t kChatIntervalMs = 1000;
constexpr uint64_t kIntroIntervalMs = 250;
constexpr size_t kChatKept = 32;
constexpr size_t kChatSent = 10;
constexpr size_t kMaxRoomsListed = 128;
constexpr size_t kRoomsPerPacket = 16;           // 16 x <= 71 bytes: one packet stays under 1200 bytes
constexpr size_t kMaxUsersListed = 64;
constexpr uint32_t kTunnelRatePerSec = 1500;     // an 8-player host sends a few hundred per second
constexpr uint32_t kTunnelBurst = 1500;
constexpr size_t kMaxHandle = 14;
constexpr size_t kWelcomeSize = 15;
constexpr size_t kMaxChatText = 80;

struct Addr {
    bool v6 = false;
    std::array<uint8_t, 16> a{};
    uint16_t port = 0;
    bool operator==(const Addr& o) const { return v6 == o.v6 && port == o.port && a == o.a; }
};

inline uint64_t mix64(uint64_t z) {
    z += 0x9e3779b97f4a7c15ull;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return z ^ (z >> 31);
}

inline uint64_t hash_addr(const Addr& x, bool with_port) {
    uint64_t h = x.v6 ? 0x6ull : 0x4ull;
    for (int k = 0; k < 16; k += 8) {
        uint64_t w = 0;
        for (int j = 0; j < 8; ++j) w |= static_cast<uint64_t>(x.a[static_cast<size_t>(k + j)]) << (8 * j);
        h = mix64(h ^ w);
    }
    if (with_port) h = mix64(h ^ x.port);
    return h;
}

struct AddrHash {
    size_t operator()(const Addr& x) const { return static_cast<size_t>(hash_addr(x, true)); }
};

class RelayCore {
public:
    using SendFn = std::function<void(const Addr& to, const uint8_t* data, size_t len)>;

    explicit RelayCore(SendFn send, uint64_t seed = 0) : send_(std::move(send)) {
        if (seed == 0) {
            std::random_device rd;
            seed = (static_cast<uint64_t>(rd()) << 32) ^ rd();
        }
        rng_state_ = seed;
        secret_ = next_rand();
        prev_secret_ = secret_;
    }

    size_t client_count() const { return clients_.size(); }
    size_t room_count() const { return rooms_.size(); }
    uint64_t forwarded() const { return forwarded_; }   // tunnel packets passed on

    void on_datagram(const Addr& from, const uint8_t* d, size_t n, uint64_t now) {
        if (n < 5) return;
        if (now >= secret_ms_ + kSecretRotateMs) {
            prev_secret_ = secret_;
            secret_ = next_rand();
            secret_ms_ = now;
        }
        const uint32_t magic = rd32(d);
        if (magic == kWireMagic) return;                 // game packets reach the relay only inside a tunnel
        if (magic != kControlMagic) {
            on_tunnel(from, d, n, now);
            return;
        }
        const uint8_t type = d[4];
        size_t off = 5;
        if (type == kHello) {
            on_hello(from, d, n, off, now);
            return;
        }
        if (type == kRebind) {
            on_rebind(from, d, n, off, now);
            return;
        }
        auto it = clients_.find(from);
        uint32_t cookie = 0;
        if (it == clients_.end() || !rd_u32(d, n, off, cookie) || cookie != it->second.cookie) return;
        Client& c = it->second;
        c.last_seen = now;
        if (type == kRegRoom) on_reg_room(c, d, n, off, now);
        else if (type == kListReq) on_list_req(c, now);
        else if (type == kChat) on_chat(c, d, n, off, now);
        else if (type == kIntroReq) on_intro_req(c, d, n, off, now);
    }

    void prune(uint64_t now) {
        for (auto it = clients_.begin(); it != clients_.end();) {
            if (now > it->second.last_seen + kClientTtlMs) {
                drop_client_index(it->second);
                it = clients_.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = rooms_.begin(); it != rooms_.end();) {
            if (now > it->second.last_seen + kRoomTtlMs || by_tid_.find(it->second.owner_tid) == by_tid_.end())
                it = rooms_.erase(it);
            else
                ++it;
        }
    }

private:
    struct Client {
        uint16_t tid = 0;
        uint32_t cookie = 0;
        uint32_t key = 0;
        std::string handle;
        Addr ep{};
        uint64_t last_seen = 0;
        uint64_t last_list = 0;
        uint64_t last_chat = 0;
        uint64_t last_intro = 0;
        uint16_t talking_to = 0;     // destination of its last tunnel packet
        bool allow_intro = false;    // HELLO flag bit 0
        uint32_t tokens = kTunnelBurst;
        uint64_t token_ms = 0;
    };
    struct Room {
        uint32_t id = 0;
        uint16_t owner_tid = 0;
        uint8_t humans = 1;
        uint8_t max_players = 2;
        bool password = false;
        bool in_progress = false;
        std::string name, host, map;
        uint64_t created = 0;
        uint64_t last_seen = 0;
    };

    static uint32_t rd32(const uint8_t* d) {
        return static_cast<uint32_t>(d[0]) | (static_cast<uint32_t>(d[1]) << 8) |
               (static_cast<uint32_t>(d[2]) << 16) | (static_cast<uint32_t>(d[3]) << 24);
    }
    static bool rd_u8(const uint8_t* d, size_t n, size_t& off, uint8_t& v) {
        if (off + 1 > n) return false;
        v = d[off++];
        return true;
    }
    static bool rd_u32(const uint8_t* d, size_t n, size_t& off, uint32_t& v) {
        if (off + 4 > n) return false;
        v = rd32(d + off);
        off += 4;
        return true;
    }
    // length-prefixed string; control characters dropped, cut to max_len
    static bool rd_str(const uint8_t* d, size_t n, size_t& off, std::string& out, size_t max_len) {
        uint8_t len = 0;
        if (!rd_u8(d, n, off, len) || off + len > n) return false;
        out.clear();
        for (size_t i = 0; i < len && out.size() < max_len; ++i) {
            const uint8_t ch = d[off + i];
            if (ch >= 0x20 && ch != 0x7f) out.push_back(static_cast<char>(ch));
        }
        off += len;
        return true;
    }
    static void wr_u8(std::vector<uint8_t>& b, uint8_t v) { b.push_back(v); }
    static void wr_u16(std::vector<uint8_t>& b, uint16_t v) {
        b.push_back(static_cast<uint8_t>(v));
        b.push_back(static_cast<uint8_t>(v >> 8));
    }
    static void wr_u32(std::vector<uint8_t>& b, uint32_t v) {
        for (int k = 0; k < 4; ++k) b.push_back(static_cast<uint8_t>(v >> (8 * k)));
    }
    static void wr_str(std::vector<uint8_t>& b, const std::string& s, size_t max_len) {
        const size_t len = std::min(s.size(), max_len);
        b.push_back(static_cast<uint8_t>(len));
        b.insert(b.end(), s.begin(), s.begin() + static_cast<std::ptrdiff_t>(len));
    }
    static void wr_head(std::vector<uint8_t>& b, uint8_t type) {
        wr_u32(b, kControlMagic);
        wr_u8(b, type);
    }

    uint64_t next_rand() { return mix64(rng_state_ += 0x9e3779b97f4a7c15ull); }

    static uint32_t cookie_for(const Addr& a, uint64_t secret) {
        const uint64_t h = mix64(mix64(hash_addr(a, true) ^ secret) ^ (secret >> 17));
        const uint32_t c = static_cast<uint32_t>(h ^ (h >> 32));
        return c == 0 ? 1u : c;
    }

    void drop_client_index(const Client& c) {
        by_tid_.erase(c.tid);
        auto pit = per_ip_.find(hash_addr(c.ep, false));
        if (pit != per_ip_.end() && --pit->second == 0) per_ip_.erase(pit);
    }

    // A tunnel id is random, unused, never 0, and never one whose big-endian bytes start like a magic
    // ("D2" = 0x4432), so a tunnel packet can't be taken for a control or wire packet.
    uint16_t new_tunnel_id() {
        for (;;) {
            const uint16_t t = static_cast<uint16_t>(next_rand());
            if (t == 0 || t == 0x4432 || by_tid_.count(t)) continue;
            return t;
        }
    }

    void send_welcome(const Addr& to, uint16_t tid, uint32_t cookie, uint32_t key) {
        std::vector<uint8_t> w;
        wr_head(w, kWelcome);
        wr_u16(w, tid);
        wr_u32(w, cookie);
        wr_u32(w, key);
        send_(to, w.data(), w.size());
    }

    void on_rebind(const Addr& from, const uint8_t* d, size_t n, size_t off, uint64_t now) {
        if (off + 10 > n) return;
        const uint16_t tid = static_cast<uint16_t>(d[off] | (d[off + 1] << 8));
        off += 2;
        uint32_t cookie = 0, key = 0;
        rd_u32(d, n, off, cookie);
        rd_u32(d, n, off, key);
        auto bt = by_tid_.find(tid);
        if (bt == by_tid_.end()) return;
        auto it = clients_.find(bt->second);
        if (it == clients_.end() || it->second.cookie != cookie || it->second.key != key) return;
        if (bt->second == from) {
            it->second.last_seen = now;
            return;
        }
        if (clients_.count(from)) return;        // the new address already belongs to another entry
        const uint64_t new_ip = hash_addr(from, false);
        const uint64_t old_ip = hash_addr(it->second.ep, false);
        if (new_ip != old_ip) {
            auto np = per_ip_.find(new_ip);
            if (np != per_ip_.end() && np->second >= kMaxClientsPerIp) return;
        }
        Client c = std::move(it->second);
        drop_client_index(c);
        clients_.erase(it);
        ++per_ip_[new_ip];
        c.ep = from;
        c.last_seen = now;
        by_tid_[c.tid] = from;
        clients_.emplace(from, std::move(c));
    }

    void on_hello(const Addr& from, const uint8_t* d, size_t n, size_t off, uint64_t now) {
        if (n < kWelcomeSize) return;
        std::string handle, password;
        if (!rd_str(d, n, off, handle, kMaxHandle) || !rd_str(d, n, off, password, 24)) return;
        uint32_t cookie = 0, flags = 0;
        const bool has_cookie = rd_u32(d, n, off, cookie);
        rd_u32(d, n, off, flags);
        auto it = clients_.find(from);
        if (it != clients_.end()) {               // already known: the WELCOME was lost, send it again
            if (has_cookie && cookie == it->second.cookie) {
                it->second.allow_intro = (flags & 1u) != 0;
                if (!handle.empty() && handle != it->second.handle) {
                    it->second.handle = handle;
                    list_cache_ms_ = 0;
                }
            }
            send_welcome(from, it->second.tid, it->second.cookie, it->second.key);
            return;
        }
        const bool proved = has_cookie &&
                            (cookie == cookie_for(from, secret_) || cookie == cookie_for(from, prev_secret_));
        if (!proved) {                            // stateless: nothing is kept for this address yet
            send_welcome(from, 0, cookie_for(from, secret_), 0);
            return;
        }
        if (clients_.size() >= kMaxClients) return;
        const uint64_t ip = hash_addr(from, false);
        auto pit = per_ip_.find(ip);
        if (pit != per_ip_.end() && pit->second >= kMaxClientsPerIp) return;
        ++per_ip_[ip];
        Client c;
        c.tid = new_tunnel_id();
        c.cookie = cookie;
        c.key = static_cast<uint32_t>(next_rand() >> 16);
        c.ep = from;
        c.last_seen = now;
        c.token_ms = now;
        c.handle = handle.empty() ? ("Player" + std::to_string(c.tid)) : handle;
        c.allow_intro = (flags & 1u) != 0;
        by_tid_[c.tid] = from;
        const uint16_t tid = c.tid;
        const uint32_t key = c.key;
        clients_.emplace(from, std::move(c));
        list_cache_ms_ = 0;
        send_welcome(from, tid, cookie, key);
    }

    void on_tunnel(const Addr& from, const uint8_t* d, size_t n, uint64_t now) {
        auto it = clients_.find(from);
        if (it == clients_.end()) return;
        Client& c = it->second;
        const uint16_t src = static_cast<uint16_t>((d[0] << 8) | d[1]);
        const uint16_t dst = static_cast<uint16_t>((d[2] << 8) | d[3]);
        if (src != c.tid) return;                         // the header must name the sender itself
        if (now > c.token_ms) {
            const uint64_t add = (now - c.token_ms) * kTunnelRatePerSec / 1000;
            if (add > 0) {
                c.tokens = static_cast<uint32_t>(std::min<uint64_t>(kTunnelBurst, c.tokens + add));
                c.token_ms = now;
            }
        }
        if (c.tokens == 0) return;
        --c.tokens;
        c.last_seen = now;
        c.talking_to = dst;
        auto dt = by_tid_.find(dst);
        if (dt == by_tid_.end()) return;
        ++forwarded_;
        send_(dt->second, d, n);
    }

    void send_intro(const Addr& to, uint16_t other_tid, const Addr& other) {
        std::vector<uint8_t> b;
        wr_head(b, kIntro);
        wr_u16(b, other_tid);
        wr_u8(b, other.v6 ? 1 : 0);
        b.insert(b.end(), other.a.begin(), other.a.end());
        wr_u16(b, other.port);
        send_(to, b.data(), b.size());
    }

    void on_intro_req(Client& c, const uint8_t* d, size_t n, size_t off, uint64_t now) {
        if (off + 2 > n || !c.allow_intro) return;
        if (c.last_intro != 0 && now < c.last_intro + kIntroIntervalMs) return;
        c.last_intro = now == 0 ? 1 : now;
        const uint16_t peer_tid = static_cast<uint16_t>(d[off] | (d[off + 1] << 8));
        bool owns_room = false;
        for (const auto& kv : rooms_) owns_room = owns_room || kv.second.owner_tid == c.tid;
        if (!owns_room) return;
        auto bt = by_tid_.find(peer_tid);
        if (bt == by_tid_.end()) return;
        auto pt = clients_.find(bt->second);
        if (pt == clients_.end() || !pt->second.allow_intro || pt->second.talking_to != c.tid) return;
        send_intro(c.ep, peer_tid, pt->second.ep);
        send_intro(pt->second.ep, c.tid, c.ep);
    }

    void on_reg_room(Client& c, const uint8_t* d, size_t n, size_t off, uint64_t now) {
        Room r;
        uint8_t pw = 0, prog = 0;
        if (!rd_u32(d, n, off, r.id) || !rd_u8(d, n, off, r.humans) || !rd_u8(d, n, off, r.max_players) ||
            !rd_u8(d, n, off, pw) || !rd_u8(d, n, off, prog) || !rd_str(d, n, off, r.name, 28) ||
            !rd_str(d, n, off, r.host, kMaxHandle) || !rd_str(d, n, off, r.map, 16)) {
            return;
        }
        r.owner_tid = c.tid;
        r.max_players = std::clamp<uint8_t>(r.max_players, 2, 8);
        r.humans = std::clamp<uint8_t>(r.humans, 1, r.max_players);
        r.password = pw != 0;
        r.in_progress = prog != 0;
        r.last_seen = now;
        auto it = rooms_.find(r.id);
        if (it != rooms_.end()) {
            if (it->second.owner_tid != c.tid) return;   // somebody else's room id
            r.created = it->second.created;
            it->second = std::move(r);
            return;
        }
        // one room per client: a host that starts a new room drops its old one
        for (auto ot = rooms_.begin(); ot != rooms_.end();) {
            if (ot->second.owner_tid == c.tid) ot = rooms_.erase(ot);
            else ++ot;
        }
        if (rooms_.size() >= kMaxRooms) return;
        r.created = now;
        rooms_.emplace(r.id, std::move(r));
        list_cache_ms_ = 0;
    }

    void rebuild_list(uint64_t now) {
        list_cache_.clear();
        // open rooms first (oldest first, so the list doesn't jump about), then games in progress
        std::vector<const Room*> list;
        list.reserve(rooms_.size());
        for (const auto& kv : rooms_) list.push_back(&kv.second);
        std::sort(list.begin(), list.end(), [](const Room* a, const Room* b) {
            if (a->in_progress != b->in_progress) return !a->in_progress;
            if (a->created != b->created) return a->created < b->created;
            return a->id < b->id;
        });
        if (list.size() > kMaxRoomsListed) list.resize(kMaxRoomsListed);
        const size_t pages = std::max<size_t>(1, (list.size() + kRoomsPerPacket - 1) / kRoomsPerPacket);
        for (size_t p = 0; p < pages; ++p) {
            std::vector<uint8_t> b;
            wr_head(b, kRooms);
            wr_u8(b, static_cast<uint8_t>(p));
            wr_u8(b, static_cast<uint8_t>(pages));
            const size_t lo = p * kRoomsPerPacket;
            const size_t hi = std::min(list.size(), lo + kRoomsPerPacket);
            wr_u8(b, static_cast<uint8_t>(hi > lo ? hi - lo : 0));
            for (size_t i = lo; i < hi; ++i) {
                const Room& r = *list[i];
                wr_u32(b, r.id);
                wr_u16(b, r.owner_tid);
                wr_u8(b, r.humans);
                wr_u8(b, r.max_players);
                wr_u8(b, r.password ? 1 : 0);
                wr_u8(b, r.in_progress ? 1 : 0);
                wr_str(b, r.name, 28);
                wr_str(b, r.host, kMaxHandle);
                wr_str(b, r.map, 16);
            }
            list_cache_.push_back(std::move(b));
        }
        std::vector<uint8_t> u;
        wr_head(u, kUsers);
        wr_u16(u, static_cast<uint16_t>(std::min<size_t>(clients_.size(), 0xffff)));
        const size_t nu = std::min(clients_.size(), kMaxUsersListed);
        wr_u8(u, static_cast<uint8_t>(nu));
        size_t k = 0;
        for (const auto& kv : clients_) {
            if (k++ >= nu) break;
            wr_str(u, kv.second.handle, kMaxHandle);
        }
        list_cache_.push_back(std::move(u));
        std::vector<uint8_t> ch;
        wr_head(ch, kChatLog);
        const size_t nc = std::min(chat_.size(), kChatSent);
        wr_u8(ch, static_cast<uint8_t>(nc));
        for (size_t i = chat_.size() - nc; i < chat_.size(); ++i) wr_str(ch, chat_[i], 96);
        list_cache_.push_back(std::move(ch));
        list_cache_ms_ = now == 0 ? 1 : now;
    }

    void on_list_req(Client& c, uint64_t now) {
        if (c.last_list != 0 && now < c.last_list + kListIntervalMs) return;
        c.last_list = now == 0 ? 1 : now;
        if (list_cache_ms_ == 0 || now >= list_cache_ms_ + kListCacheMs) rebuild_list(now);
        for (const auto& b : list_cache_) send_(c.ep, b.data(), b.size());
    }

    void on_chat(Client& c, const uint8_t* d, size_t n, size_t off, uint64_t now) {
        std::string text;
        if (!rd_str(d, n, off, text, kMaxChatText) || text.empty()) return;
        if (c.last_chat != 0 && now < c.last_chat + kChatIntervalMs) return;
        c.last_chat = now == 0 ? 1 : now;
        chat_.push_back(c.handle + ": " + text);
        while (chat_.size() > kChatKept) chat_.pop_front();
        list_cache_ms_ = 0;
    }

    SendFn send_;
    uint64_t rng_state_ = 0;
    uint64_t secret_ = 0, prev_secret_ = 0, secret_ms_ = 0;
    std::unordered_map<Addr, Client, AddrHash> clients_;
    std::unordered_map<uint16_t, Addr> by_tid_;
    std::unordered_map<uint64_t, size_t> per_ip_;
    std::unordered_map<uint32_t, Room> rooms_;
    std::deque<std::string> chat_;
    std::vector<std::vector<uint8_t>> list_cache_;
    uint64_t list_cache_ms_ = 0;
    uint64_t forwarded_ = 0;
};

}  // namespace d2k::relaycore
