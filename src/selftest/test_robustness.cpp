#include "selftest/test_common.h"
#include "platform/relay_core.h"

namespace d2k_selftest {

// Damaged or hostile input (save files, network orders): refused cleanly, the live game untouched.
void run_robustness_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd) {
    namespace fs = std::filesystem;
    std::error_code fec;
    const fs::path tmp_dir = fs::temp_directory_path(fec) / "d2k_selftest_robustness";
    fs::create_directories(tmp_dir, fec);

    d2k::SkirmishConfig cfg{};
    cfg.map_code = "2PLAY1";
    cfg.unit_count = 4;
    auto fresh = [&](d2k::GameWorld& w) { return w.load_skirmish(data_dir, cfg, gd, nullptr); };

    // 1. A save whose values would index past fixed tables is refused, and the live world is unchanged.
    {
        d2k::GameWorld live;
        bool ok = fresh(live);
        for (int t = 0; t < 40 && ok; ++t) live.step(gd, nullptr);
        const uint32_t live_crc = live.compute_sync_crc32();
        const uint32_t live_tick = live.tick;

        struct Bad {
            const char* name;
            void (*poison)(d2k::GameWorld&);
        };
        const Bad bads[] = {
            {"carryall_slots 200", [](d2k::GameWorld& w) { w.economy[3].carryall_slots = 200; }},
            {"bldg_list_n -1", [](d2k::GameWorld& w) { w.economy[0].bldg_list_n = -1; }},
            {"unit_list entry 250", [](d2k::GameWorld& w) { w.economy[1].unit_list[0] = 250; }},
            {"unit path_len74 200", [](d2k::GameWorld& w) { if (!w.mission.units.empty()) w.mission.units[0].path_len74 = 200; }},
            {"unit type 255", [](d2k::GameWorld& w) { if (!w.mission.units.empty()) w.mission.units[0].type = 255; }},
            {"next_entity_id 1", [](d2k::GameWorld& w) { w.mission.next_entity_id = 1; }},
        };
        const fs::path bad_path = tmp_dir / "bad.d2ks";
        int refused = 0;
        bool live_kept = true;
        for (const Bad& b : bads) {
            d2k::GameWorld src;
            if (!fresh(src)) { ok = false; break; }
            for (int t = 0; t < 10; ++t) src.step(gd, nullptr);
            b.poison(src);
            if (!d2k::save_game(bad_path.string(), src)) { ok = false; break; }
            if (!d2k::load_game(bad_path.string(), data_dir, gd, live, nullptr)) {
                ++refused;
            } else {
                std::printf("  [Info] robustness: save with %s was accepted\n", b.name);
            }
            live_kept = live_kept && live.compute_sync_crc32() == live_crc && live.tick == live_tick;
        }
        fs::remove(bad_path, fec);
        check(ok && refused == static_cast<int>(std::size(bads)) && live_kept,
              "robustness: saves with out-of-range values are refused, the live game is left as it was");
    }

    // 2. A truncated save is refused at every cut, the live world is unchanged; the whole file still loads.
    {
        d2k::GameWorld src, live;
        bool ok = fresh(src) && fresh(live);
        for (int t = 0; t < 60 && ok; ++t) src.step(gd, nullptr);
        const fs::path good = tmp_dir / "good.d2ks";
        const fs::path cut = tmp_dir / "cut.d2ks";
        ok = ok && d2k::save_game(good.string(), src);
        std::vector<char> bytes;
        if (ok) {
            std::ifstream in(good, std::ios::binary);
            bytes.assign(std::istreambuf_iterator<char>(in), {});
        }
        const uint32_t live_crc = live.compute_sync_crc32();
        int refused = 0, tried = 0;
        for (size_t frac = 1; frac < 10 && ok; ++frac) {
            const size_t n = bytes.size() * frac / 10;
            std::ofstream(cut, std::ios::binary | std::ios::trunc).write(bytes.data(), static_cast<std::streamsize>(n));
            ++tried;
            if (!d2k::load_game(cut.string(), data_dir, gd, live, nullptr)) ++refused;
        }
        const bool kept = live.compute_sync_crc32() == live_crc;
        d2k::GameWorld back;
        const bool whole = ok && d2k::load_game(good.string(), data_dir, gd, back, nullptr) &&
                           back.compute_sync_crc32() == src.compute_sync_crc32();
        fs::remove(good, fec);
        fs::remove(cut, fec);
        std::printf("  [Info] robustness: truncated saves refused %d/%d\n", refused, tried);
        check(ok && refused == tried && kept && whole,
              "robustness: a save cut short anywhere is refused and changes nothing; the whole file loads with the same CRC");
    }

    // 3. A building order for a type without a template (a network order may name any 0..99) is ignored.
    {
        d2k::GameWorld w;
        const bool ok = fresh(w);
        const int beyond = static_cast<int>(gd.buildings.size());
        const auto before = w.economy[0].bldg_queue.building_type;
        if (ok) d2k::origorders::orig_455fc0_bldg_pick(w, gd, nullptr, 0, beyond);
        for (int t = 0; t < 5 && ok; ++t) w.step(gd, nullptr);
        check(ok && beyond <= 99 && w.economy[0].bldg_queue.building_type == before,
              "robustness: BldgPick with a type past the loaded templates leaves the queue alone");
    }

    // 4. A client whose address changes is followed by the host only with the secret from its JOIN_ACK.
    {
        d2k::LockstepSession host, cli;
        uint64_t t = 50000;
        bool ok = host.host_room(d2k::MpTransportMode::DirectIp, "Move", "Dad", 0, 0, "2PLAY1", 2, "", 0);
        const std::string addr = "127.0.0.1:" + std::to_string(host.bound_port());
        auto pump = [&](int n) {
            for (int i = 0; i < n; ++i) {
                SDL_Delay(1);
                t += 10;
                host.pump_network(t, nullptr, &gd, nullptr);
                cli.pump_network(t, nullptr, &gd, nullptr);
            }
        };
        ok = ok && cli.join_direct_ip(addr, "Son", 1, 1, "", 0);
        pump(40);
        const bool joined = host.slots()[1].occupied && cli.stage() == d2k::MpSessionStage::ClientInLobby;
        // a stranger claims side 1 with a guessed secret
        d2k::DualUdpSocket evil;
        bool spoof_kept = false;
        if (joined && evil.open(0, false, false)) {
            const uint16_t before = host.slots()[1].endpoint.port;
            const uint8_t pkt[] = {'D', '2', 'M', 'L', 12, 1, 1, 2, 3, 4, 5, 6, 7, 8};
            d2k::NetEndpoint h{};
            d2k::NetEndpoint::parse(addr, 0, h);
            evil.send_to(h, pkt, sizeof(pkt));
            pump(5);
            spoof_kept = host.slots()[1].endpoint.port == before;
        }
        const bool moved_sock = cli.debug_reopen_socket();
        pump(200);   // rebind goes out every 750 ms
        const bool followed = host.slots()[1].endpoint.port == cli.bound_port();
        cli.client_toggle_accept();   // only counted if it comes from the slot's address
        pump(20);
        const bool still_talks = host.can_host_start();
        std::printf("  [Info] rebind: joined=%d spoof_kept=%d moved=%d followed=%d talks=%d\n", joined, spoof_kept,
                    moved_sock, followed, still_talks);
        check(ok && joined && spoof_kept && moved_sock && followed && still_talks,
              "MP: a player whose address changes is followed by the host (secret from JOIN_ACK); a guess is ignored");
    }

    // 5. Relay game with hole punching: direct once both sides hear each other, back to the relay when the
    //    direct path dies, direct again when it comes back; a player who turned it off stays on the relay.
    {
        d2k::MultiplayerRelayServer relay;
        bool ok = relay.start(0);
        const std::string raddr = "127.0.0.1:" + std::to_string(relay.port());
        d2k::LockstepSession host, cli, shy;
        uint64_t t = 70000;
        auto pump = [&](int n) {
            for (int i = 0; i < n; ++i) {
                SDL_Delay(1);
                t += 10;
                relay.poll_once(t);
                host.pump_network(t, nullptr, &gd, nullptr);
                cli.pump_network(t, nullptr, &gd, nullptr);
                shy.pump_network(t, nullptr, &gd, nullptr);
                relay.poll_once(t);
            }
        };
        shy.set_allow_direct(false);
        ok = ok && host.connect_internet_relay(raddr, "Host", "", 0, 0) && cli.connect_internet_relay(raddr, "Guest", "", 1, 1) &&
             shy.connect_internet_relay(raddr, "Shy", "", 2, 2);
        pump(20);
        ok = ok && host.host_room(d2k::MpTransportMode::InternetRelay, "Punch", "Host", 0, 0, "4PLAY1", 3);
        for (int i = 0; i < 150 && ok && (cli.discovered_rooms().empty() || shy.discovered_rooms().empty()); ++i) pump(1);
        ok = ok && !cli.discovered_rooms().empty() && !shy.discovered_rooms().empty();
        if (ok) {
            cli.join_room(cli.discovered_rooms()[0], "Guest", 1, 1);
            shy.join_room(shy.discovered_rooms()[0], "Shy", 2, 2);
        }
        for (int i = 0; i < 400 && ok && !(host.direct_link_active(1, t) && cli.direct_link_active(0, t)); ++i) pump(1);
        int guest_side = 0, shy_side = 0;
        for (int i = 1; i < 8; ++i) {
            if (host.slots()[i].name == "Guest") guest_side = i;
            if (host.slots()[i].name == "Shy") shy_side = i;
        }
        const bool direct = guest_side > 0 && host.direct_link_active(guest_side, t) && cli.direct_link_active(0, t);
        const bool shy_relay = shy_side > 0 && !host.direct_link_active(shy_side, t) && !shy.direct_link_active(0, t);
        pump(10);
        const uint64_t f0 = relay.forwarded_count();
        cli.client_toggle_accept();
        pump(100);
        const uint64_t direct_relayed = relay.forwarded_count() - f0;   // only the shy player's traffic
        const bool accepted_direct = guest_side > 0 && host.slots()[guest_side].accepted;
        // the direct path dies
        host.debug_socket().debug_block_direct = true;
        cli.debug_socket().debug_block_direct = true;
        pump(450);
        const bool fell_back = !host.direct_link_active(guest_side, t) && !cli.direct_link_active(0, t);
        cli.client_toggle_accept();
        pump(100);
        const bool works_relayed = guest_side > 0 && !host.slots()[guest_side].accepted &&
                                   cli.stage() == d2k::MpSessionStage::ClientInLobby;
        // and comes back
        host.debug_socket().debug_block_direct = false;
        cli.debug_socket().debug_block_direct = false;
        for (int i = 0; i < 400 && !(host.direct_link_active(guest_side, t) && cli.direct_link_active(0, t)); ++i) pump(1);
        const bool direct_again = host.direct_link_active(guest_side, t) && cli.direct_link_active(0, t);
        std::printf("  [Info] punch: direct=%d shy_relay=%d relayed_while_direct=%llu accepted=%d fell_back=%d "
                    "relayed_ok=%d direct_again=%d\n",
                    direct, shy_relay, static_cast<unsigned long long>(direct_relayed), accepted_direct, fell_back,
                    works_relayed, direct_again);
        check(ok && direct && shy_relay && accepted_direct && fell_back && works_relayed && direct_again,
              "MP relay: hole punching goes direct, falls back to the relay when the direct path dies and returns; opt-out stays relayed");
    }

    fs::remove_all(tmp_dir, fec);
    run_relay_core_tests(check);
}

// Public relay (platform/relay_core.h), driven directly: no sockets, made-up addresses.
void run_relay_core_tests(const CheckFn& check) {
    namespace rc = d2k::relaycore;
    struct Sent {
        rc::Addr to;
        std::vector<uint8_t> d;
    };
    std::vector<Sent> out;
    rc::RelayCore core([&](const rc::Addr& to, const uint8_t* d, size_t n) { out.push_back({to, {d, d + n}}); },
                       0x1234567u);
    auto addr = [](uint8_t a, uint8_t b, uint16_t port) {
        rc::Addr x;
        x.a[0] = 10;
        x.a[1] = a;
        x.a[2] = b;
        x.a[3] = 1;
        x.port = port;
        return x;
    };
    auto head = [](std::vector<uint8_t>& p, uint8_t type) {
        for (int k = 0; k < 4; ++k) p.push_back(static_cast<uint8_t>(rc::kControlMagic >> (8 * k)));
        p.push_back(type);
    };
    auto u32 = [](std::vector<uint8_t>& p, uint32_t v) {
        for (int k = 0; k < 4; ++k) p.push_back(static_cast<uint8_t>(v >> (8 * k)));
    };
    auto str = [](std::vector<uint8_t>& p, const std::string& s) {
        p.push_back(static_cast<uint8_t>(s.size()));
        p.insert(p.end(), s.begin(), s.end());
    };
    auto rd32 = [](const std::vector<uint8_t>& d, size_t o) {
        return static_cast<uint32_t>(d[o]) | (static_cast<uint32_t>(d[o + 1]) << 8) |
               (static_cast<uint32_t>(d[o + 2]) << 16) | (static_cast<uint32_t>(d[o + 3]) << 24);
    };
    uint64_t now = 1000;
    uint32_t hello_flags = 1;   // HELLO flag bit 0: may be introduced for a direct connection
    auto hello = [&](const rc::Addr& a, const std::string& name, uint32_t cookie) {
        std::vector<uint8_t> p;
        head(p, rc::kHello);
        str(p, name);
        str(p, "");
        u32(p, cookie);
        u32(p, hello_flags);
        out.clear();
        core.on_datagram(a, p.data(), p.size(), now);
        return p.size();
    };
    struct Joined {
        rc::Addr a;
        uint16_t tid = 0;
        uint32_t cookie = 0;
        uint32_t key = 0;
    };
    // full handshake; tid 0 if refused
    auto join = [&](const rc::Addr& a, const std::string& name) {
        Joined j{a};
        hello(a, name, 0);
        if (out.size() != 1 || out[0].d.size() != rc::kWelcomeSize) return j;
        const uint32_t ck = rd32(out[0].d, 7);
        hello(a, name, ck);
        if (out.size() != 1 || out[0].d.size() != rc::kWelcomeSize) return j;
        j.tid = static_cast<uint16_t>(out[0].d[5] | (out[0].d[6] << 8));
        j.cookie = rd32(out[0].d, 7);
        j.key = rd32(out[0].d, 11);
        return j;
    };
    auto rebind = [&](const rc::Addr& from, const Joined& j, uint32_t key) {
        std::vector<uint8_t> p;
        head(p, rc::kRebind);
        p.push_back(static_cast<uint8_t>(j.tid));
        p.push_back(static_cast<uint8_t>(j.tid >> 8));
        u32(p, j.cookie);
        u32(p, key);
        out.clear();
        core.on_datagram(from, p.data(), p.size(), now);
        return out.size();
    };
    auto ctl = [&](const Joined&, uint8_t type, uint32_t cookie) {
        std::vector<uint8_t> p;
        head(p, type);
        u32(p, cookie);
        return p;
    };
    auto tunnel = [&](const rc::Addr& from, uint16_t src, uint16_t dst) {
        std::vector<uint8_t> p = {static_cast<uint8_t>(src >> 8), static_cast<uint8_t>(src), static_cast<uint8_t>(dst >> 8),
                                  static_cast<uint8_t>(dst), 'D', '2', 'M', 'W', 0, 0};
        out.clear();
        core.on_datagram(from, p.data(), p.size(), now);
        return out;
    };
    auto reg_room = [&](const Joined& j, uint32_t room_id, const std::string& name) {
        std::vector<uint8_t> p = ctl(j, rc::kRegRoom, j.cookie);
        u32(p, room_id);
        p.insert(p.end(), {1, 4, 0, 0});
        str(p, name);
        str(p, "host");
        str(p, "2PLAY1");
        core.on_datagram(j.a, p.data(), p.size(), now);
    };
    auto list = [&](const Joined& j) {
        std::vector<uint8_t> p = ctl(j, rc::kListReq, j.cookie);
        out.clear();
        core.on_datagram(j.a, p.data(), p.size(), now);
        return out;
    };

    // 1. A HELLO from any address (maybe forged) gets one reply no bigger than itself and leaves no entry.
    {
        const size_t req = hello(addr(1, 1, 5000), "", 0);
        const bool ok = out.size() == 1 && out[0].d.size() <= req && core.client_count() == 0 &&
                        out[0].d[5] == 0 && out[0].d[6] == 0;
        hello(addr(1, 1, 5000), "x", 0x5eed);   // a guessed cookie
        std::vector<uint8_t> tiny;
        head(tiny, rc::kHello);
        str(tiny, "");
        str(tiny, "");
        out.clear();
        core.on_datagram(addr(1, 1, 5000), tiny.data(), tiny.size(), now);   // shorter than a WELCOME
        const bool tiny_ignored = out.empty();
        check(ok && tiny_ignored && core.client_count() == 0,
              "relay: a HELLO is answered with a WELCOME no larger than it, and keeps nothing until the cookie comes back");
    }

    // 2. Handshake, cookie-checked requests, tunnel source must be the sender's own id.
    Joined a = join(addr(2, 1, 6000), "Alice");
    Joined b = join(addr(2, 2, 6001), "Bob");
    {
        const bool joined = a.tid != 0 && b.tid != 0 && a.tid != b.tid && core.client_count() == 2;
        auto bad_list = ctl(a, rc::kListReq, a.cookie ^ 1);
        out.clear();
        core.on_datagram(a.a, bad_list.data(), bad_list.size(), now);
        const bool wrong_cookie_ignored = out.empty();
        auto fwd = tunnel(a.a, a.tid, b.tid);
        const bool forwarded = fwd.size() == 1 && fwd[0].to == b.a;
        const bool spoof_src = tunnel(a.a, b.tid, a.tid).empty();                // A claims to be B
        const bool stranger = tunnel(addr(9, 9, 9), a.tid, b.tid).empty();      // unknown address
        const bool no_reflect = tunnel(a.a, a.tid, 0x7777).empty();             // no such tunnel id
        check(joined && wrong_cookie_ignored && forwarded && spoof_src && stranger && no_reflect,
              "relay: requests need the cookie; tunnel packets only from their owner, only to known ids");
    }

    // 3. A room id stays with the client that registered it; chat carries the relay's name for the sender.
    {
        reg_room(a, 77, "Alice room");
        reg_room(b, 77, "Stolen");
        auto l = list(b);
        bool own = false;
        for (const auto& s : l) {
            if (s.d[4] == rc::kRooms && s.d[7] == 1) {
                const std::string name(s.d.begin() + 19, s.d.begin() + 19 + s.d[18]);
                own = rd32(s.d, 8) == 77 && name == "Alice room" &&
                      static_cast<uint16_t>(s.d[12] | (s.d[13] << 8)) == a.tid;
            }
        }
        std::vector<uint8_t> chat = ctl(b, rc::kChat, b.cookie);
        str(chat, "hi");
        core.on_datagram(b.a, chat.data(), chat.size(), now);
        core.on_datagram(b.a, chat.data(), chat.size(), now);   // flood: same second
        now += 600;
        l = list(a);
        bool chat_ok = false;
        for (const auto& s : l) {
            if (s.d[4] == rc::kChatLog) chat_ok = s.d[5] == 1 && std::string(s.d.begin() + 7, s.d.end()) == "Bob: hi";
        }
        const bool rate = list(a).empty();   // asked again at once
        check(own && chat_ok && rate,
              "relay: another client can't take over a room id; chat is named by the relay and rate-limited; lists too");
    }

    // 4. Many rooms: the list comes in pages under 1200 bytes, capped at 128 rooms; clients per IP capped.
    {
        std::vector<Joined> hosts;
        for (int i = 0; i < 200; ++i) {
            Joined h = join(addr(static_cast<uint8_t>(100 + i / 10), static_cast<uint8_t>(i % 10), 7000), "H");
            if (h.tid == 0) break;
            reg_room(h, 1000u + static_cast<uint32_t>(i), std::string(28, 'r'));
            hosts.push_back(h);
        }
        now += 600;
        auto l = list(b);
        size_t rooms = 0, pages = 0, biggest = 0;
        bool order = true;
        for (const auto& s : l) {
            biggest = std::max(biggest, s.d.size());
            if (s.d[4] != rc::kRooms) continue;
            order = order && s.d[5] == pages;
            ++pages;
            rooms += s.d[7];
        }
        int same_ip = 0;
        for (int i = 0; i < 20; ++i) same_ip += join(addr(3, 3, static_cast<uint16_t>(8000 + i)), "N").tid != 0 ? 1 : 0;
        std::printf("  [Info] relay: %zu hosts, list %zu rooms in %zu pages, biggest packet %zu B, same IP %d\n",
                    hosts.size(), rooms, pages, biggest, same_ip);
        check(hosts.size() == 200 && rooms == rc::kMaxRoomsListed && pages == 8 && order && biggest <= 1200 &&
                  same_ip == static_cast<int>(rc::kMaxClientsPerIp),
              "relay: 200 rooms listed as 128 in 8 pages under 1200 bytes; at most 16 clients per IP address");
    }

    // 4b. A client whose address changes keeps its tunnel id, but only with cookie + key.
    {
        const rc::Addr b2 = addr(2, 2, 6555);
        rebind(b2, b, b.key ^ 1u);
        const bool guess_ignored = tunnel(b2, b.tid, a.tid).empty();
        rebind(b2, b, b.key);
        auto to_a = tunnel(b2, b.tid, a.tid);
        auto to_b = tunnel(a.a, a.tid, b.tid);
        const bool moved = to_a.size() == 1 && to_a[0].to == a.a && to_b.size() == 1 && to_b[0].to == b2;
        const bool old_dead = tunnel(b.a, b.tid, a.tid).empty();
        b.a = b2;
        const bool same_count = core.client_count() >= 2;
        check(guess_ignored && moved && old_dead && same_count,
              "relay: a client that changes address keeps its tunnel id with cookie + key; a wrong key moves nothing");
    }

    // 4c. Introductions (hole punching): only a room owner, only to a player who is talking to it, only when
    //     both allowed it; each side gets the other's address.
    {
        Joined h = join(addr(4, 1, 4000), "Host");
        Joined p = join(addr(4, 2, 4001), "Guest");
        hello_flags = 0;
        Joined shy = join(addr(4, 3, 4002), "Shy");
        hello_flags = 1;
        Joined other = join(addr(4, 4, 4003), "Other");
        auto intro_req = [&](const Joined& from, uint16_t peer) {
            std::vector<uint8_t> q = ctl(from, rc::kIntroReq, from.cookie);
            q.push_back(static_cast<uint8_t>(peer));
            q.push_back(static_cast<uint8_t>(peer >> 8));
            out.clear();
            now += 300;   // past the per-client rate limit
            core.on_datagram(from.a, q.data(), q.size(), now);
            return out;
        };
        tunnel(p.a, p.tid, h.tid);       // the guest joins the host's room through the tunnel
        tunnel(shy.a, shy.tid, h.tid);
        const bool no_room = intro_req(h, p.tid).empty();   // not a host yet
        reg_room(h, 4242, "Punch");
        auto both = intro_req(h, p.tid);
        bool host_got = false, guest_got = false;
        for (const auto& m : both) {
            if (m.d.size() != 26 || m.d[4] != rc::kIntro) continue;
            const uint16_t t = static_cast<uint16_t>(m.d[5] | (m.d[6] << 8));
            const uint16_t port = static_cast<uint16_t>(m.d[24] | (m.d[25] << 8));
            if (m.to == h.a) host_got = t == p.tid && port == p.a.port && m.d[8] == p.a.a[0] && m.d[10] == p.a.a[2];
            if (m.to == p.a) guest_got = t == h.tid && port == h.a.port && m.d[10] == h.a.a[2];
        }
        const bool shy_refused = intro_req(h, shy.tid).empty();       // its HELLO did not allow it
        const bool stranger_refused = intro_req(h, other.tid).empty(); // never talked to this host
        const bool guest_cannot_ask = intro_req(p, h.tid).empty();     // owns no room
        check(no_room && host_got && guest_got && shy_refused && stranger_refused && guest_cannot_ask,
              "relay: addresses are introduced only host -> its own player, both allowing it; nobody else learns them");
    }

    // 5. Tunnel packets per client are rate-limited; silent clients and their rooms expire.
    {
        now += 2000;   // bucket full again
        int passed = 0;
        for (int i = 0; i < 3000; ++i) passed += tunnel(a.a, a.tid, b.tid).empty() ? 0 : 1;
        now += 1000;
        const bool refilled = !tunnel(a.a, a.tid, b.tid).empty();
        now += rc::kClientTtlMs + 1;
        tunnel(b.a, b.tid, a.tid);   // b stays
        core.prune(now);
        const bool a_gone = tunnel(b.a, b.tid, a.tid).empty();
        std::printf("  [Info] relay: tunnel burst passed %d of 3000, clients after expiry %zu, rooms %zu\n", passed,
                    core.client_count(), core.room_count());
        check(passed == static_cast<int>(rc::kTunnelBurst) && refilled && a_gone && core.client_count() == 1 &&
                  core.room_count() == 0,
              "relay: tunnel packets limited per client, refilled over time; silent clients and their rooms expire");
    }
}

}  // namespace d2k_selftest
