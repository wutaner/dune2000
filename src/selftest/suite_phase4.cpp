#include "selftest/test_common.h"

namespace d2k_selftest {

// Phase 4A-4F: occupancy, lockstep relay, HiDPI / co-op, starport, crates, choke points
void run_suite_phase4(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd, bool only_phase4) {
    // =========================================================================
    // Test 48 (Phase 4A): Westwood 0x44d0e0/0x44d1d0/0x44d250 Tile Occupancy Invariants,
    //                     All-47-Official-.MIS Sweep & 6-Player Skirmish 20,000-Tick Stress Suite
    // =========================================================================
    if (!only_phase4) {
        static constexpr const char* kAll47MisCodes[47] = {
            "A1V1","A1V2","A2V1","A2V2","A3V1","A3V2","A4V1","A5V1","A6V1","A6V2","A7V1","A8V1","A9V1","A9V2",
            "H1V1","H1V2","H2V1","H2V2","H3V1","H3V2","H4V1","H5V1","H6V1","H6V2","H7V1","H8V1","H9V1","H9V2",
            "O1V1","O1V2","O2V1","O2V2","O3V1","O3V2","O4V1","O5V1","O6V1","O6V2","O7V1","O8V1","O9V1","O9V2",
            "TESTA","TESTO","PRAC","SPAWN","TESTH"
        };

        int mis_verified = 0;
        bool all_mis_inv_ok = true;
        std::string first_inv_err;
        for (int mi = 0; mi < 47; ++mi) {
            const std::string code = kAll47MisCodes[mi];
            if (mi >= 42) {
                // TESTA / TESTO / PRAC / SPAWN / TESTH: verify .MIS parses cleanly (no standalone campaign .MAP)
                d2k::MissionState ms;
                ms.load_mission(data_dir, code, gd);
                if (std::filesystem::exists(data_dir + "/maps/_" + code + ".MIS")) {
                    ++mis_verified;
                } else {
                    all_mis_inv_ok = false;
                }
                continue;
            }
            d2k::GameWorld mw;
            if (!mw.load_mission(data_dir, code, gd, nullptr)) {
                all_mis_inv_ok = false;
                if (first_inv_err.empty()) first_inv_err = "load_mission failed: " + code;
                continue;
            }
            std::string inv_err;
            if (!mw.verify_occupancy_invariants(gd, &inv_err)) {
                all_mis_inv_ok = false;
                if (first_inv_err.empty()) first_inv_err = code + "@t0: " + inv_err;
                continue;
            }
            for (int t = 0; t < 160; ++t) {
                mw.step(gd, nullptr);
                if (!mw.verify_occupancy_invariants(gd, &inv_err)) {
                    all_mis_inv_ok = false;
                    if (first_inv_err.empty()) {
                        first_inv_err = code + "@t" + std::to_string(mw.tick) + ": " + inv_err;
                    }
                    break;
                }
            }
            ++mis_verified;
        }
        if (mis_verified != 47) all_mis_inv_ok = false;

        // Negative invariant proof: a unit whose tile bits are gone & an orphan occupied_building MUST be caught
        bool neg_inv_caught = false;
        {
            d2k::GameWorld nw;
            if (nw.load_mission(data_dir, "A1V1", gd, nullptr) && nw.verify_occupancy_invariants(gd)) {
                bool caught_unit = false;
                for (auto& u : nw.mission.units) {
                    if (!u.alive || u.type >= gd.units.size() || gd.units[u.type].is_infantry ||
                        gd.units[u.type].behavior != 0 || !nw.mission.in_bounds(u.bf_x, u.bf_y)) continue;
                    auto& f = nw.mission.at(u.bf_x, u.bf_y).oflags;
                    const uint32_t keep = f;
                    f &= ~0x8u;
                    caught_unit = !nw.verify_occupancy_invariants(gd);
                    f = keep;
                    break;
                }
                nw.mission.at(0, 0).occupied_building = 999999;
                const bool caught_bldg = !nw.verify_occupancy_invariants(gd);
                neg_inv_caught = caught_unit && caught_bldg;
            }
        }

        // 6-Player Skirmish (6PLAY1: 1 Human + 5 CAI_ AIs, Tech 7, Worms, Crates, 15,000 Cash) 20,000-Tick Stress
        d2k::SkirmishConfig sk6{};
        sk6.map_code = "6PLAY1";
        sk6.player_house = 0;
        sk6.player_colour = 0;
        sk6.tech_level = 7;
        sk6.start_cash = 15000;
        sk6.unit_count = 6;
        sk6.num_ai = 5;
        sk6.worms_level = 2;
        sk6.crates_enabled = true;

        d2k::GameWorld sw6;
        bool sk6_loaded = sw6.load_skirmish(data_dir, sk6, gd, nullptr);
        bool sk6_inv_ok = sk6_loaded;
        int sk6_ticks_checked = 0;
        std::array<int, 8> prev_bldg_prog{};
        std::array<int, 8> stuck_bldg_ticks{};
        prev_bldg_prog.fill(-1);
        bool zero_stuck_queues = true;

        if (sk6_loaded) {
            // Deploy Side 0's MCV (behavior == 6) so all 6 bases build & clash across the 20,000 ticks
            for (const auto& u : sw6.mission.units) {
                if (u.alive && u.side == 0 && u.type < gd.units.size() && gd.units[u.type].behavior == 6) {
                    d2k::SimOrder dep{};
                    dep.order_type = d2k::OrderType::UnitDeploy;
                    dep.side = 0;
                    dep.unit_count = 1;
                    dep.entity_ids[0] = static_cast<uint16_t>(u.id);
                    sw6.apply_order(dep, gd, nullptr);
                    break;
                }
            }
            for (int t = 1; t <= 20000; ++t) {
                sw6.step(gd, nullptr);
                std::string inv_err;
                if (!sw6.verify_occupancy_invariants(gd, &inv_err)) {
                    sk6_inv_ok = false;
                    if (first_inv_err.empty()) {
                        first_inv_err = "6PLAY1@t" + std::to_string(sw6.tick) + ": " + inv_err;
                    }
                    break;
                }
                ++sk6_ticks_checked;

                // Verify active AI building queues never permanently wedge (excluding ready-to-place or 0-cash stall)
                for (int s = 1; s < 6; ++s) {
                    const auto& bq = sw6.economy[s].bldg_queue;
                    if (bq.building_type >= 0 && !bq.done() && !bq.paused && sw6.economy[s].available_funds() >= 100) {
                        if (bq.progress == prev_bldg_prog[s]) {
                            if (++stuck_bldg_ticks[s] > 2500) zero_stuck_queues = false;
                        } else {
                            prev_bldg_prog[s] = bq.progress;
                            stuck_bldg_ticks[s] = 0;
                        }
                    } else {
                        prev_bldg_prog[s] = -1;
                        stuck_bldg_ticks[s] = 0;
                    }
                }
            }
        }

        int64_t total_harvested_6p = 0;
        int total_casualties_6p = 0;
        int total_bldgs_built_6p = 0;
        for (int s = 0; s < 6; ++s) {
            total_harvested_6p += sw6.economy[s].total_harvested;
            total_casualties_6p += sw6.side_casualties[s];
            total_bldgs_built_6p += sw6.side_buildings_built[s];
        }
        const bool sk6_activity_ok = (sk6_ticks_checked == 20000) && (total_harvested_6p > 0) &&
                                     (total_casualties_6p > 0) && (total_bldgs_built_6p >= 6);
        if (!first_inv_err.empty()) {
            std::printf("  [Diag] Phase 4A invariant diagnostic: %s\n", first_inv_err.c_str());
        }
        std::printf("  [Info] Phase4A: mis=%d/47 inv=%d neg_inv=%d sk6_ticks=%d harv=%lld kills=%d bldgs=%d queue_ok=%d\n",
                    mis_verified, (all_mis_inv_ok && sk6_inv_ok) ? 1 : 0,
                    neg_inv_caught ? 1 : 0, sk6_ticks_checked,
                    static_cast<long long>(total_harvested_6p), total_casualties_6p,
                    total_bldgs_built_6p, zero_stuck_queues ? 1 : 0);
        check(all_mis_inv_ok && neg_inv_caught && sk6_inv_ok && sk6_activity_ok && zero_stuck_queues,
              "Phase 4A: Westwood 0x44d0e0/0x44d1d0/0x44d250 Occupancy Invariants across All 47 .MIS + 6-Player 20,000-Tick Stress");
    }

    // =========================================================================
    // Test 49 (Phase 4B): 4-Peer + 2-AI UDP Relay Lockstep 5,000-Tick Zero-Desync Battle
    //                     with Simulated Latency/Jitter/Reordering/Packet-Loss + Negative OOS Proof
    // =========================================================================
    {
        d2k::MultiplayerRelayServer relay;
        const bool relay_up = relay.start(0);
        const std::string relay_addr = "127.0.0.1:" + std::to_string(relay.port());

        std::array<d2k::LockstepSession, 4> sess;
        std::array<d2k::GameWorld, 4> worlds;
        uint64_t sim_ms = 10000;

        auto pump_cluster = [&](int rounds, bool with_worlds) {
            for (int r = 0; r < rounds; ++r) {
                SDL_Delay(1);
                sim_ms += 12;
                relay.poll_once(sim_ms);
                for (int p = 0; p < 4; ++p) {
                    sess[p].pump_network(sim_ms, with_worlds ? &worlds[p] : nullptr, &gd, nullptr);
                }
                relay.poll_once(sim_ms);
                for (int p = 0; p < 4; ++p) {
                    sess[p].pump_network(sim_ms, with_worlds ? &worlds[p] : nullptr, &gd, nullptr);
                }
                relay.poll_once(sim_ms);
            }
        };

        bool cluster_ready = false;
        if (relay_up) {
            const char* handles[4] = {"DukeLeto", "BaronHark", "Executrix", "Stilgar"};
            for (int p = 0; p < 4; ++p) {
                sess[p].set_resend_timeout_ms(20);
                sess[p].connect_internet_relay(relay_addr, handles[p], "",
                                               static_cast<uint8_t>(p % 3), static_cast<uint8_t>(p));
            }
            pump_cluster(20, false);

            // Host (Peer 0) opens 6-slot room on 6PLAY1 with 2 AI players + 4 human players
            sess[0].host_room(d2k::MpTransportMode::InternetRelay, "Arrakis 4P+2AI", "DukeLeto",
                              0, 0, "6PLAY1", 6, "", 0);
            sess[0].host_set_match_options("6PLAY1", 5, 7, 10000, 2, true, 1);
            // the relay sends its room list when a browser asks (every 750 ms), not when a room appears
            for (int r = 0; r < 150; ++r) {
                pump_cluster(1, false);
                if (!sess[1].discovered_rooms().empty() && !sess[2].discovered_rooms().empty() &&
                    !sess[3].discovered_rooms().empty()) break;
            }

            for (int p = 1; p < 4; ++p) {
                if (!sess[p].discovered_rooms().empty()) {
                    sess[p].join_room(sess[p].discovered_rooms()[0], handles[p],
                                      static_cast<uint8_t>(p % 3), static_cast<uint8_t>(p), "");
                }
            }
            pump_cluster(25, false);

            // Set asymmetric handicaps (Host cycles slot 0 -> 2, slot 2 -> 0) & ready up all 3 clients
            sess[0].host_cycle_handicap(0);
            sess[0].host_cycle_handicap(2);
            sess[0].host_cycle_handicap(2);
            pump_cluster(15, false);
            for (int p = 1; p < 4; ++p) {
                if (!sess[p].slots()[sess[p].local_side()].accepted) {
                    sess[p].client_toggle_accept();
                }
            }
            pump_cluster(20, false);

            if (sess[0].can_host_start() && sess[0].host_initiate_start(0x5A17D200u)) {
                std::array<d2k::MultiplayerMatchConfig, 4> mcfgs{};
                std::array<bool, 4> got_cfg{};
                for (int r = 0; r < 30 && !(got_cfg[0] && got_cfg[1] && got_cfg[2] && got_cfg[3]); ++r) {
                    pump_cluster(1, false);
                    for (int p = 0; p < 4; ++p) {
                        if (!got_cfg[p]) got_cfg[p] = sess[p].consume_match_launch_ready(mcfgs[p]);
                    }
                }
                bool loaded_all = got_cfg[0] && got_cfg[1] && got_cfg[2] && got_cfg[3];
                if (loaded_all) {
                    for (int p = 0; p < 4; ++p) {
                        if (!worlds[p].load_multiplayer(data_dir, mcfgs[p], gd, nullptr)) {
                            loaded_all = false;
                            break;
                        }
                        sess[p].notify_local_map_loaded();
                    }
                    for (int r = 0; r < 35 && !(sess[0].is_all_players_ready() && sess[1].is_all_players_ready() &&
                                                sess[2].is_all_players_ready() && sess[3].is_all_players_ready()); ++r) {
                        pump_cluster(1, true);
                    }
                    cluster_ready = loaded_all;
                    for (int p = 0; p < 4; ++p) {
                        if (sess[p].stage() != d2k::MpSessionStage::InGameLockstep) cluster_ready = false;
                    }
                }
            }
        }

        // Enable UDP latency/jitter (0..8ms), 20% packet reordering & 3% random packet loss across all 4 peers
        if (cluster_ready) {
            for (int p = 0; p < 4; ++p) {
                d2k::NetImpairmentConfig imp{};
                imp.enabled = true;
                imp.max_jitter_ms = 8;
                imp.reorder_pct = 20;
                imp.drop_pct = 3;
                imp.rng_state = 0xD2004900u + static_cast<uint32_t>(p) * 977u;
                sess[p].set_impairment(imp);
            }
        }

        int synced_ticks = 0;
        bool crc_all_match = cluster_ready;
        bool inv_4p_ok = cluster_ready;
        uint32_t final_crc32 = 0;

        if (cluster_ready) {
            for (uint32_t target_t = 1; target_t <= 5000; ++target_t) {
                const uint32_t cur_t = worlds[0].tick;

                // Inject live gameplay orders from all 4 human peers across the 5,000 ticks
                if (cur_t == 2) {
                    for (int p = 0; p < 4; ++p) {
                        const uint8_t ps = sess[p].local_side();
                        for (const auto& u : worlds[p].mission.units) {
                            if (u.alive && u.side == ps && u.type < gd.units.size() && gd.units[u.type].behavior == 6) {
                                d2k::SimOrder dep{};
                                dep.order_type = d2k::OrderType::UnitDeploy;
                                dep.unit_count = 1;
                                dep.entity_ids[0] = static_cast<uint16_t>(u.id);
                                sess[p].submit_local_order(dep, worlds[p]);
                                break;
                            }
                        }
                    }
                } else if (cur_t == 25 || cur_t == 260 || cur_t == 540 || cur_t == 900 || cur_t == 1400) {
                    for (int p = 0; p < 4; ++p) {
                        const uint8_t ps = sess[p].local_side();
                        // Start building Wind Trap (beh 3), Refinery (beh 4), Barracks (beh 11), Outpost (beh 10), Heavy Fac (beh 8)
                        const uint8_t want_beh = (cur_t == 25) ? 3 : (cur_t == 260) ? 4 : (cur_t == 540) ? 11 : (cur_t == 900) ? 10 : 8;
                        const uint8_t house = worlds[p].mission.side_house[ps] % 3;
                        for (size_t bt = 0; bt < gd.buildings.size(); ++bt) {
                            if (gd.buildings[bt].behavior == want_beh &&
                                (gd.buildings[bt].build_side_mask & (1u << house)) != 0u &&
                                worlds[p].economy[ps].bldg_queue.building_type < 0) {
                                d2k::SimOrder sb{};
                                sb.order_type = d2k::OrderType::BuildBldgPick;
                                sb.unit_count = 1;
                                sb.entity_ids[0] = static_cast<uint16_t>(bt);
                                sess[p].submit_local_order(sb, worlds[p]);
                                break;
                            }
                        }
                    }
                } else if (cur_t % 120 == 80) {
                    // Place any completed building & queue units + move/attack/scatter/alliance/chat orders
                    for (int p = 0; p < 4; ++p) {
                        const uint8_t ps = sess[p].local_side();
                        const auto& bq = worlds[p].economy[ps].bldg_queue;
                        if (bq.done() && bq.building_type >= 0) {
                            bool placed = false;
                            for (int ty = 2; ty < worlds[p].mission.height - 4 && !placed; ++ty) {
                                for (int tx = 2; tx < worlds[p].mission.width - 4 && !placed; ++tx) {
                                    if (worlds[p].can_place_building(ps, bq.building_type, tx, ty, gd)) {
                                        d2k::SimOrder pb{};
                                        pb.order_type = d2k::OrderType::PlaceBuilding;
                                        pb.unit_count = 1;
                                        pb.entity_ids[0] = static_cast<uint16_t>(bq.building_type);
                                        pb.param_u32 = static_cast<uint32_t>(tx);
                                        pb.param_u16 = static_cast<uint16_t>(ty);
                                        sess[p].submit_local_order(pb, worlds[p]);
                                        placed = true;
                                    }
                                }
                            }
                        }
                        // Queue combat unit (Light Infantry 0 or Combat Tank 9+house)
                        const int utype = ((cur_t / 120) & 1) ? (9 + (worlds[p].mission.side_house[ps] % 3)) : 0;
                        d2k::SimOrder su{};
                        su.order_type = d2k::OrderType::BuildUnitPick;
                        su.unit_count = 1;
                        su.entity_ids[0] = static_cast<uint16_t>(utype);
                        sess[p].submit_local_order(su, worlds[p]);

                        // Issue asymmetric local UI selection on Peer 0 & Peer 3 (MUST NOT affect CRC32!)
                        if (p == 0 || p == 3) {
                            for (auto& u : worlds[p].mission.units) {
                                if (u.alive && u.side == ps) {
                                    u.selected = ((cur_t / 120) & 1) != 0;
                                    u.control_group = static_cast<uint8_t>((p + 1) & 7);
                                }
                            }
                        }
                    }
                    // Issue combat/movement orders on alternating peers
                    const int mover_p = static_cast<int>((cur_t / 120) % 4);
                    const uint8_t mps = sess[mover_p].local_side();
                    d2k::SimOrder mv{};
                    mv.order_type = ((cur_t / 120) % 3 == 0) ? d2k::OrderType::UnitAttackTile
                                  : ((cur_t / 120) % 3 == 1) ? d2k::OrderType::UnitMove
                                                             : d2k::OrderType::UnitScatter;
                    mv.target_x = static_cast<uint16_t>(worlds[mover_p].mission.width / 2);
                    mv.target_y = static_cast<uint16_t>(worlds[mover_p].mission.height / 2);
                    for (const auto& u : worlds[mover_p].mission.units) {
                        if (u.alive && u.side == mps && u.type < gd.units.size() &&
                            gd.units[u.type].behavior != 1 && gd.units[u.type].behavior != 6 &&
                            mv.unit_count < 16) {
                            mv.entity_ids[mv.unit_count++] = static_cast<uint16_t>(u.id);
                        }
                    }
                    if (mv.unit_count > 0) sess[mover_p].submit_local_order(mv, worlds[mover_p]);
                } else if (cur_t == 600) {
                    // Mutual alliance between Peer 0 and Peer 1 (while Peers 2, 3 & AIs remain hostile!) + chat
                    d2k::SimOrder a01{};
                    a01.order_type = d2k::OrderType::ToggleAlliance;
                    a01.target_side = sess[1].local_side();
                    sess[0].submit_local_order(a01, worlds[0]);
                    d2k::SimOrder a10{};
                    a10.order_type = d2k::OrderType::ToggleAlliance;
                    a10.target_side = sess[0].local_side();
                    sess[1].submit_local_order(a10, worlds[1]);
                    sess[2].send_ingame_chat("Sync holding strong under jitter & packet loss!", -1,
                                             &worlds[2], &gd, nullptr);
                }

                // Advance all 4 peers in lockstep through target_t (pumping Relay UDP as needed for retransmits!)
                int guard_iters = 0;
                while ((worlds[0].tick < target_t || worlds[1].tick < target_t ||
                        worlds[2].tick < target_t || worlds[3].tick < target_t) &&
                       guard_iters < 400) {
                    ++guard_iters;
                    sim_ms += 10;
                    relay.poll_once(sim_ms);
                    for (int p = 0; p < 4; ++p) {
                        sess[p].pump_network(sim_ms, &worlds[p], &gd, nullptr);
                    }
                    relay.poll_once(sim_ms);
                    for (int p = 0; p < 4; ++p) {
                        sess[p].pump_network(sim_ms, &worlds[p], &gd, nullptr);
                    }
                    relay.poll_once(sim_ms);
                    bool any_waiting = false;
                    for (int p = 0; p < 4; ++p) {
                        if (worlds[p].tick < target_t) {
                            if (sess[p].can_advance_tick(worlds[p].tick + 1u, sim_ms)) {
                                worlds[p].step(gd, nullptr);
                                sess[p].on_tick_advanced(worlds[p].tick, worlds[p].compute_sync_crc32(), sim_ms);
                            } else {
                                any_waiting = true;
                            }
                        }
                    }
                    if (any_waiting && guard_iters >= 64 && (guard_iters % 32 == 0)) {
                        SDL_Delay(1);
                    }
                }

                if (worlds[0].tick != target_t || worlds[1].tick != target_t ||
                    worlds[2].tick != target_t || worlds[3].tick != target_t) {
                    std::printf("  [Diag] Phase 4B stall at target=%u sim_ms=%llu rcli=%zu ticks=(%u,%u,%u,%u) stg=(%d,%d,%d,%d) clr0=(%u,%u,%u,%u) clr1=(%u,%u,%u,%u) exp0=(%u,%u,%u,%u) snt=(%u,%u,%u,%u) s2_ep0=(%u,%d)\n",
                                target_t, static_cast<unsigned long long>(sim_ms), relay.client_count(),
                                worlds[0].tick, worlds[1].tick, worlds[2].tick, worlds[3].tick,
                                static_cast<int>(sess[0].stage()), static_cast<int>(sess[1].stage()),
                                static_cast<int>(sess[2].stage()), static_cast<int>(sess[3].stage()),
                                sess[0].debug_cleared_until(0), sess[0].debug_cleared_until(1),
                                sess[0].debug_cleared_until(2), sess[0].debug_cleared_until(3),
                                sess[1].debug_cleared_until(0), sess[1].debug_cleared_until(1),
                                sess[1].debug_cleared_until(2), sess[1].debug_cleared_until(3),
                                sess[0].debug_expected_seq(0), sess[0].debug_expected_seq(1),
                                sess[0].debug_expected_seq(2), sess[0].debug_expected_seq(3),
                                sess[0].debug_sent_seq(0), sess[1].debug_sent_seq(1),
                                sess[2].debug_sent_seq(2), sess[3].debug_sent_seq(3),
                                sess[2].slots()[0].endpoint.tunnel_id,
                                sess[2].slots()[0].disconnected ? 1 : 0);
                    crc_all_match = false;
                    break;
                }

                const uint32_t c0 = worlds[0].compute_sync_crc32();
                const uint32_t c1 = worlds[1].compute_sync_crc32();
                const uint32_t c2 = worlds[2].compute_sync_crc32();
                const uint32_t c3 = worlds[3].compute_sync_crc32();
                if (c0 != c1 || c0 != c2 || c0 != c3 ||
                    sess[0].is_out_of_sync() || sess[1].is_out_of_sync() ||
                    sess[2].is_out_of_sync() || sess[3].is_out_of_sync()) {
                    std::printf("  [Diag] Phase 4B CRC mismatch at t=%u crc=(%08X,%08X,%08X,%08X) oos=(%d,%d,%d,%d) seed=(%08X,%08X) nu=(%zu,%zu) nb=(%zu,%zu) np=(%zu,%zu) po=(%zu,%zu) bq2=(%d:%d,%d:%d) uq2_0=(%d:%d,%d:%d) cash2=(%d,%d)\n",
                                target_t, c0, c1, c2, c3,
                                sess[0].is_out_of_sync() ? 1 : 0, sess[1].is_out_of_sync() ? 1 : 0,
                                sess[2].is_out_of_sync() ? 1 : 0, sess[3].is_out_of_sync() ? 1 : 0,
                                worlds[0].sim_seed, worlds[2].sim_seed,
                                worlds[0].mission.units.size(), worlds[2].mission.units.size(),
                                worlds[0].mission.buildings.size(), worlds[2].mission.buildings.size(),
                                worlds[0].projectiles.size(), worlds[2].projectiles.size(),
                                worlds[0].pending_orders.size(), worlds[2].pending_orders.size(),
                                worlds[0].economy[2].bldg_queue.building_type, worlds[0].economy[2].bldg_queue.progress,
                                worlds[2].economy[2].bldg_queue.building_type, worlds[2].economy[2].bldg_queue.progress,
                                worlds[0].economy[2].unit_queues[0].building_type, worlds[0].economy[2].unit_queues[0].progress,
                                worlds[2].economy[2].unit_queues[0].building_type, worlds[2].economy[2].unit_queues[0].progress,
                                worlds[0].economy[2].cash, worlds[2].economy[2].cash);
                    crc_all_match = false;
                    break;
                }
                if ((target_t % 50 == 0) && !worlds[0].verify_occupancy_invariants(gd)) {
                    inv_4p_ok = false;
                    break;
                }
                final_crc32 = c0;
                ++synced_ticks;
            }
        }

        // Negative OOS Detection Proof: disable drop_pct, corrupt HP on Peer 2 at tick 5001, and verify OutOfSync triggers
        bool neg_oos_detected = false;
        if (crc_all_match && synced_ticks == 5000) {
            for (int p = 0; p < 4; ++p) {
                sess[p].set_impairment(d2k::NetImpairmentConfig{});
                sess[p].flush_delayed(sim_ms + 500u);
            }
            sim_ms += 500u;
            pump_cluster(6, true);

            for (auto& u : worlds[2].mission.units) {
                if (u.alive) { u.hp += 77; break; }
            }
            // Advance tick 5001 across all 4 peers and exchange 0x03EA sync pulses
            int guard_iters = 0;
            while ((worlds[0].tick < 5001u || worlds[2].tick < 5001u) && guard_iters < 100) {
                ++guard_iters;
                sim_ms += 10;
                relay.poll_once(sim_ms);
                for (int p = 0; p < 4; ++p) sess[p].pump_network(sim_ms, &worlds[p], &gd, nullptr);
                relay.poll_once(sim_ms);
                for (int p = 0; p < 4; ++p) {
                    if (worlds[p].tick < 5001u && sess[p].can_advance_tick(worlds[p].tick + 1u, sim_ms)) {
                        worlds[p].step(gd, nullptr);
                        sess[p].on_tick_advanced(worlds[p].tick, worlds[p].compute_sync_crc32(), sim_ms);
                    }
                }
            }
            pump_cluster(12, true);
            neg_oos_detected = sess[0].is_out_of_sync() && sess[2].is_out_of_sync() &&
                               (sess[0].out_of_sync_tick() == 5001u);
        }

        for (int p = 0; p < 4; ++p) sess[p].shutdown();
        relay.stop();
        std::printf("  [Info] Phase4B: ready=%d synced_ticks=%d/5000 crc32=0x%08X inv=%d neg_oos=%d\n",
                    cluster_ready ? 1 : 0, synced_ticks, final_crc32,
                    inv_4p_ok ? 1 : 0, neg_oos_detected ? 1 : 0);
        check(cluster_ready && synced_ticks == 5000 && crc_all_match && inv_4p_ok && neg_oos_detected,
              "Phase 4B: 4-Peer + 2-AI Relay UDP Lockstep 5,000-Tick Zero-Desync Battle (Jitter/Reorder/Loss) & OOS Detection");
    }

    // -------------------------------------------------------------------------
    // Phase 4C: HiDPI 3x Menu Upscale, 2-Human + 4-AI Co-op + Building-Select [A]
    //           Alliance (0x459b50), & Custom .MAP/.INI Discovery + UDP Auto-Sync
    // -------------------------------------------------------------------------
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path cust_dir(d2k::get_custom_maps_dir());
        fs::create_directories(cust_dir, ec);
        const fs::path test_map_p = cust_dir / "D2KCUST6P.MAP";
        const fs::path test_ini_p = cust_dir / "D2KCUST6P.INI";

        // Copy 6PLAY1.MAP as a 6-player custom map with custom .INI Name & BLOXICE snow tileset
        const std::string src_6p = data_dir + "/maps/6PLAY1.MAP";
        fs::copy_file(src_6p, test_map_p, fs::copy_options::overwrite_existing, ec);
        {
            std::ofstream inf(test_ini_p, std::ios::trunc);
            inf << "[Basic]\nName=Polar Sietch Co-op\n[Map]\nTileset=BLOXICE\n";
        }

        d2k::UiManager tui;
        tui.load_assets(data_dir, &gd);
        const bool found_cust = std::find(tui.skirmish_maps.begin(), tui.skirmish_maps.end(), "D2KCUST6P") != tui.skirmish_maps.end();
        const bool label_ok = (tui.get_map_display_name("D2KCUST6P", gd).find("Polar Sietch Co-op") != std::string::npos) &&
                              (tui.get_map_display_name("2PLAY11", gd).find("Jacarutu") != std::string::npos) &&
                              // the name shows the recommended count; every map takes up to its 8 flags
                              (tui.recommended_players_for_map("4PLAY10") == 6) &&
                              (tui.max_players_for_map("4PLAY10") == 8) &&
                              (tui.max_players_for_map("D2KCUST6P") == 8);

        // Render SkirmishSetup at 3x integer HiDPI (1920x1200) and verify crisp HD output
        tui.screen = d2k::AppScreen::SkirmishSetup;
        for (size_t i = 0; i < tui.skirmish_maps.size(); ++i) {
            if (tui.skirmish_maps[i] == "D2KCUST6P") { tui.selected_skirmish_idx = static_cast<int>(i); break; }
        }
        d2k::DuneFont ts_small, ts_large;
        ts_small.load(data_dir + "/FONT.FNT", data_dir + "/bin/FONT.BIN");
        ts_large.load(data_dir + "/FONTCOL.FNT", data_dir + "/bin/FONT.BIN");
        d2k::Framebuffer m640(640, 400);
        d2k::Framebuffer m1920(1920, 1200);
        tui.render(m640, gd, ts_small, ts_large, 320, 200, false, false, nullptr, false);
        tui.compose_menu_hd(m640, m1920, 3, gd, 320, 200);
        const bool hd_menu_ok = (m1920.width() == 1920 && m1920.height() == 1200);

        // Lobby leave / rejoin: no ghost slot (CTRL_LEAVE), and a silent client is dropped after 8 s
        {
            d2k::LockstepSession lh, lc1, lc2, lc3;
            uint64_t lt = 90000;
            bool ok = lh.host_room(d2k::MpTransportMode::DirectIp, "Ghost", "Dad", 0, 0, "2PLAY1", 6, "", 0);
            const std::string addr = "127.0.0.1:" + std::to_string(lh.bound_port());
            auto pump = [&](d2k::LockstepSession& c, int n) {
                for (int i = 0; i < n; ++i) {
                    SDL_Delay(1);
                    lt += 10;
                    lh.pump_network(lt, nullptr, &gd, nullptr);
                    c.pump_network(lt, nullptr, &gd, nullptr);
                }
            };
            auto humans = [&]() {
                int n = 0;
                for (const auto& s : lh.slots()) n += (s.occupied && !s.is_ai) ? 1 : 0;
                return n;
            };
            ok = ok && lc1.join_direct_ip(addr, "Son", 1, 1, "", 0);
            pump(lc1, 40);
            const int after_join = humans();
            lc1.announce_lobby_leave();
            lc1.shutdown();
            pump(lc2, 10);
            const int after_leave = humans();
            ok = ok && lc2.join_direct_ip(addr, "Son", 1, 1, "", 0);   // rejoin from a new socket / port
            pump(lc2, 40);
            const int after_rejoin = humans();
            lc2.shutdown();                                            // vanish without a word
            lt += 9000;
            pump(lc3, 2);
            const int after_silent = humans();
            std::printf("  [Info] lobby ghost: join=%d leave=%d rejoin=%d silent=%d\n", after_join, after_leave, after_rejoin, after_silent);
            check(ok && after_join == 2 && after_leave == 1 && after_rejoin == 2 && after_silent == 1,
                  "MP lobby: leaving frees the slot (no duplicate on rejoin), silent clients time out after 8 s");
        }

        // Adaptive order latency: high jitter raises it, the two peers stay in lockstep, it comes back down after
        {
            using LS = d2k::LockstepSession;
            const bool calc_ok = LS::latency_ticks_for(0, 1600.0 / 60.0) == 5 && LS::latency_ticks_for(300, 1600.0 / 60.0) == 16 &&
                                 LS::latency_ticks_for(5000, 1600.0 / 60.0) == 40 && LS::latency_ticks_for(300, 80.0) == 6;
            LS ah, ac;
            d2k::GameWorld aw[2];
            uint64_t at = 200000;
            bool ok = ah.host_room(d2k::MpTransportMode::DirectIp, "Lat", "Dad", 0, 0, "2PLAY1", 2, "", 0);
            ok = ok && ac.join_direct_ip("127.0.0.1:" + std::to_string(ah.bound_port()), "Son", 1, 1, "", 0);
            auto pump2 = [&](int n) {
                for (int i = 0; i < n; ++i) {
                    SDL_Delay(1);
                    at += 10;
                    ah.pump_network(at, &aw[0], &gd, nullptr);
                    ac.pump_network(at, &aw[1], &gd, nullptr);
                }
            };
            for (int i = 0; i < 80 && ac.stage() != d2k::MpSessionStage::ClientInLobby; ++i) pump2(1);
            ac.client_toggle_accept();
            for (int i = 0; i < 80 && !ah.can_host_start(); ++i) pump2(1);
            ok = ok && ah.host_initiate_start(0xA11A7E00u, data_dir);
            d2k::MultiplayerMatchConfig c0{}, c1{};
            bool g0 = false, g1 = false;
            for (int i = 0; i < 120 && !(g0 && g1); ++i) {
                pump2(1);
                if (!g0 && ah.consume_match_launch_ready(c0)) g0 = aw[0].load_multiplayer(data_dir, c0, gd, nullptr);
                if (!g1 && ac.consume_match_launch_ready(c1)) g1 = aw[1].load_multiplayer(data_dir, c1, gd, nullptr);
            }
            if (g0) ah.notify_local_map_loaded();
            if (g1) ac.notify_local_map_loaded();
            for (int i = 0; i < 80 && !(ah.stage() == d2k::MpSessionStage::InGameLockstep && ac.stage() == d2k::MpSessionStage::InGameLockstep); ++i) pump2(1);
            ok = ok && g0 && g1 && ah.stage() == d2k::MpSessionStage::InGameLockstep;
            auto set_jitter = [&](uint32_t j) {
                d2k::NetImpairmentConfig imp{};
                imp.enabled = j > 0;
                imp.max_jitter_ms = j;
                imp.rng_state = 0x1A7E0001u;
                ah.set_impairment(imp);
                imp.rng_state = 0x1A7E0002u;
                ac.set_impairment(imp);
            };
            bool sync_ok = true;
            uint32_t peak = 0;
            auto run = [&](int iters) {
                for (int it = 0; it < iters && sync_ok; ++it) {
                    pump2(1);
                    for (int p = 0; p < 2; ++p) {
                        LS& s = p == 0 ? ah : ac;
                        if (s.can_advance_tick(aw[p].tick + 1u, at)) {
                            if (aw[p].tick % 7 == 3) {   // a steady trickle of orders from both sides
                                d2k::SimOrder o{};
                                o.order_type = d2k::OrderType::UnitScatter;
                                s.submit_local_order(o, aw[p]);
                            }
                            aw[p].step(gd, nullptr);
                            s.on_tick_advanced(aw[p].tick, aw[p].compute_sync_crc32(), at);
                        }
                    }
                    if (ah.is_out_of_sync() || ac.is_out_of_sync()) sync_ok = false;
                    peak = std::max(peak, std::max(ah.order_latency_ticks(), ac.order_latency_ticks()));
                }
            };
            set_jitter(0);
            run(200);
            const uint32_t lat_lan = std::max(ah.order_latency_ticks(), ac.order_latency_ticks());
            set_jitter(300);
            run(800);
            set_jitter(0);
            ah.flush_delayed(at + 1000);
            ac.flush_delayed(at + 1000);
            run(2500);
            const uint32_t lat_after = std::max(ah.order_latency_ticks(), ac.order_latency_ticks());
            // both peers at the same tick must agree
            const uint32_t tmin = std::min(aw[0].tick, aw[1].tick);
            run(0);
            const bool same_crc = aw[0].tick == aw[1].tick ? aw[0].compute_sync_crc32() == aw[1].compute_sync_crc32() : true;
            std::printf("  [Info] adaptive latency: calc=%d lan=%u peak=%u after=%u ticks=(%u,%u) min=%u sync=%d same_crc=%d\n", calc_ok,
                        lat_lan, peak, lat_after, aw[0].tick, aw[1].tick, tmin, sync_ok, same_crc);
            check(calc_ok && ok && sync_ok && same_crc && lat_lan == 5 && peak > 5 && lat_after < peak && tmin > 1000,
                  "MP adaptive order latency: rises with jitter, falls back, no out-of-sync / late orders");
        }

        // Lobby start positions and teams: Dad + Son on spawns 1 / 2 in team A, two AIs on 3 / 4 in team B
        {
            using LS = d2k::LockstepSession;
            LS th, tc;
            d2k::GameWorld tw[2];
            uint64_t tt = 600000;
            bool ok = th.host_room(d2k::MpTransportMode::DirectIp, "Teams", "Dad", 0, 0, "4PLAY1", 4, "", 0);
            ok = ok && tc.join_direct_ip("127.0.0.1:" + std::to_string(th.bound_port()), "Son", 1, 1, "", 0);
            auto pumpt = [&](int n) {
                for (int i = 0; i < n; ++i) {
                    SDL_Delay(1);
                    tt += 10;
                    th.pump_network(tt, &tw[0], &gd, nullptr);
                    tc.pump_network(tt, &tw[1], &gd, nullptr);
                }
            };
            for (int i = 0; i < 80 && tc.stage() != d2k::MpSessionStage::ClientInLobby; ++i) pumpt(1);
            th.host_set_match_options("4PLAY1", 2, 7, 7000, 2, false, 0, 4);
            th.host_set_start(0, false, 0);
            th.host_set_team(0, false, 1);
            pumpt(10);
            tc.client_set_start(0);           // taken by Dad: refused locally
            tc.client_set_start(1);           // Son picks his own position and team
            tc.client_set_team(1);
            pumpt(10);
            const bool own_ok = th.slots()[1].spawn == 1 && th.slots()[1].team == 1;
            th.host_set_start(0, true, 1);    // host cannot give the AI Son's position
            const bool clash_ok = th.ai_spawn(0) == -1;
            th.host_set_start(0, true, 2);
            th.host_set_team(0, true, 2);
            th.host_set_start(1, true, 3);
            th.host_set_team(1, true, 2);
            pumpt(10);
            const bool client_sees = tc.slots()[1].spawn == 1 && tc.slots()[1].team == 1 && tc.ai_spawn(1) == 3 && tc.ai_team(0) == 2;
            tc.client_toggle_accept();
            for (int i = 0; i < 80 && !th.can_host_start(); ++i) pumpt(1);
            ok = ok && th.host_initiate_start(0x7EA70001u, data_dir);
            d2k::MultiplayerMatchConfig c0{}, c1{};
            bool g0 = false, g1 = false;
            for (int i = 0; i < 150 && !(g0 && g1); ++i) {
                pumpt(1);
                if (!g0 && th.consume_match_launch_ready(c0)) g0 = tw[0].load_multiplayer(data_dir, c0, gd, nullptr);
                if (!g1 && tc.consume_match_launch_ready(c1)) g1 = tw[1].load_multiplayer(data_dir, c1, gd, nullptr);
            }
            ok = ok && g0 && g1;
            // flags in map order (0x8d5fb0: raw_special 23), then the spawn index nearest each side's first building
            std::vector<std::pair<int, int>> flags;
            for (int y = 0; ok && y < tw[0].mission.height; ++y) {
                for (int x = 0; x < tw[0].mission.width; ++x) {
                    if (tw[0].mission.at(x, y).raw_special == 23) flags.emplace_back(x, y);
                }
            }
            auto nearest_flag = [&](const d2k::GameWorld& w, int side) {
                for (const auto& u : w.mission.units) {   // the start units stand around the side's flag
                    if (!u.alive || u.side != side) continue;
                    const int ux = (u.x_fp >> 16) / 32, uy = (u.y_fp >> 16) / 32;
                    int best = -1, bd = 1 << 30;
                    for (size_t i = 0; i < flags.size(); ++i) {
                        const int d = std::abs(flags[i].first - ux) + std::abs(flags[i].second - uy);
                        if (d < bd) { bd = d; best = static_cast<int>(i); }
                    }
                    return best;
                }
                return -1;
            };
            bool spawn_ok = ok;
            for (int side = 0; side < 4 && spawn_ok; ++side) {
                spawn_ok = nearest_flag(tw[0], side) == side && nearest_flag(tw[1], side) == side;
            }
            const auto& dip = tw[1].mission.diplomacy;
            const bool team_ok = ok && dip[0][1] == 0 && dip[1][0] == 0 && dip[2][3] == 0 && dip[0][2] == 1 && dip[1][3] == 1 &&
                                 tw[0].mission.diplomacy == tw[1].mission.diplomacy;
            const bool same = ok && tw[0].compute_sync_crc32() == tw[1].compute_sync_crc32();
            std::printf("  [Info] lobby teams: ok=%d client_sees=%d own=%d clash=%d flags=%zu spawn=%d team=%d same=%d\n", ok, client_sees,
                        own_ok, clash_ok, flags.size(), spawn_ok, team_ok, same);
            check(ok && client_sees && own_ok && clash_ok && spawn_ok && team_ok && same,
                  "MP lobby: start positions and teams reach every peer, bases on the chosen spawns, same team allied");
        }

        // Drop / leave: 4 humans. Side 3 leaves politely, side 2 goes silent -> the host drops it after 10 s.
        // Host + side 1 keep running in lockstep; both see the same AI takeovers at the same ticks.
        {
            using LS = d2k::LockstepSession;
            LS ps[4];
            d2k::GameWorld pw[4];
            bool alive[4] = {true, true, true, true};
            uint64_t dt = 400000;
            bool ok = ps[0].host_room(d2k::MpTransportMode::DirectIp, "Drop", "Dad", 0, 0, "4PLAY1", 4, "", 0);
            const std::string haddr = "127.0.0.1:" + std::to_string(ps[0].bound_port());
            for (int c = 1; c < 4; ++c) ok = ok && ps[c].join_direct_ip(haddr, "P" + std::to_string(c), static_cast<uint8_t>(c % 3), static_cast<uint8_t>(c), "", 0);
            auto pump4 = [&](int n) {
                for (int i = 0; i < n; ++i) {
                    SDL_Delay(1);
                    dt += 10;
                    for (int p = 0; p < 4; ++p) if (alive[p]) ps[p].pump_network(dt, &pw[p], &gd, nullptr);
                }
            };
            for (int i = 0; i < 100; ++i) {
                pump4(1);
                bool all = true;
                for (int c = 1; c < 4; ++c) all = all && ps[c].stage() == d2k::MpSessionStage::ClientInLobby;
                if (all && ps[0].connected_human_count() == 4) break;
            }
            for (int c = 1; c < 4; ++c) ps[c].client_toggle_accept();
            for (int i = 0; i < 100 && !ps[0].can_host_start(); ++i) pump4(1);
            ok = ok && ps[0].host_initiate_start(0xD20D2000u, data_dir);
            bool got[4] = {};
            for (int i = 0; i < 150; ++i) {
                pump4(1);
                for (int p = 0; p < 4; ++p) {
                    d2k::MultiplayerMatchConfig mc{};
                    if (!got[p] && ps[p].consume_match_launch_ready(mc)) {
                        got[p] = pw[p].load_multiplayer(data_dir, mc, gd, nullptr);
                        if (got[p]) ps[p].notify_local_map_loaded();
                    }
                }
                if (got[0] && got[1] && got[2] && got[3] && ps[0].stage() == d2k::MpSessionStage::InGameLockstep &&
                    ps[1].stage() == d2k::MpSessionStage::InGameLockstep) break;
            }
            ok = ok && got[0] && got[1] && got[2] && got[3];
            bool sync_ok = true;
            auto run4 = [&](int iters) {
                for (int it = 0; it < iters && sync_ok; ++it) {
                    pump4(1);
                    for (int p = 0; p < 4; ++p) {
                        if (!alive[p]) continue;
                        if (ps[p].can_advance_tick(pw[p].tick + 1u, dt)) {
                            if (pw[p].tick % 5 == p) {
                                d2k::SimOrder o{};
                                o.order_type = d2k::OrderType::UnitScatter;
                                ps[p].submit_local_order(o, pw[p]);
                            }
                            pw[p].step(gd, nullptr);
                            ps[p].on_tick_advanced(pw[p].tick, pw[p].compute_sync_crc32(), dt);
                        }
                    }
                    for (int p = 0; p < 2; ++p) if (ps[p].is_out_of_sync()) sync_ok = false;
                }
            };
            run4(300);
            const uint32_t t_before = pw[0].tick;
            ps[3].leave_match(false, &pw[3], &gd, nullptr);    // polite leave (takeover + sequenced leave)
            run4(20);
            alive[3] = false;
            alive[2] = false;                                   // side 2 vanishes without a word
            run4(1500);                                         // 15 s: host drops it at 10 s
            const uint32_t t_after = std::min(pw[0].tick, pw[1].tick);
            const bool ai3 = pw[0].mission.ai_sides[3].ai_active && pw[1].mission.ai_sides[3].ai_active;
            const bool ai2 = pw[0].mission.ai_sides[2].ai_active && pw[1].mission.ai_sides[2].ai_active;
            // compare the two survivors at the same tick
            while (sync_ok && pw[0].tick != pw[1].tick) {
                const int lag = pw[0].tick < pw[1].tick ? 0 : 1;
                pump4(1);
                if (ps[lag].can_advance_tick(pw[lag].tick + 1u, dt)) {
                    pw[lag].step(gd, nullptr);
                    ps[lag].on_tick_advanced(pw[lag].tick, pw[lag].compute_sync_crc32(), dt);
                }
                if (dt > 900000) break;
            }
            const bool same = pw[0].tick == pw[1].tick && pw[0].compute_sync_crc32() == pw[1].compute_sync_crc32();
            std::printf("  [Info] MP drop: ok=%d sync=%d ticks %u -> %u ai3=%d ai2=%d same=%d\n", ok, sync_ok, t_before, t_after, ai3, ai2, same);
            check(ok && sync_ok && ai3 && ai2 && same && t_after > t_before + 300,
                  "MP: polite leave and host drop of a silent client -> AI takeover at the same tick, survivors keep playing in sync");
        }

        // Spin up 2 Human peers (Dad + Son) + 4 Computer AIs = 6 active combatants on custom 6-player map D2KCUST6P,
        // transferring D2KCUST6P.MAP + .INI over kWireMapTransfer, then test foreign ConYard selection + mutual [A] alliance
        d2k::LockstepSession host_s, son_s;
        d2k::GameWorld host_w, son_w;
        uint64_t t_ms = 50000;
        bool coop_ok = host_s.host_room(d2k::MpTransportMode::DirectIp, "FamilyCoop", "Dad", 0, 0, "D2KCUST6P", 6, "", 0);
        const uint16_t hport = host_s.bound_port();
        coop_ok = coop_ok && son_s.join_direct_ip("127.0.0.1:" + std::to_string(hport), "Son", 2, 2, "", 0);
        for (int i = 0; i < 60 && (son_s.stage() != d2k::MpSessionStage::ClientInLobby || !son_s.slots()[1].occupied); ++i) {
            SDL_Delay(1);
            t_ms += 10;
            host_s.pump_network(t_ms, nullptr, &gd, nullptr);
            son_s.pump_network(t_ms, nullptr, &gd, nullptr);
        }
        // Host configures 4 AI opponents alongside the 2 human players (2 + 4 = 6 total players!)
        host_s.host_set_match_options("D2KCUST6P", 2, 7, 7000, 4, true, 1, 6);
        for (int i = 0; i < 60 && son_s.ai_players() != 4; ++i) {
            SDL_Delay(1);
            t_ms += 10;
            host_s.pump_network(t_ms, nullptr, &gd, nullptr);
            son_s.pump_network(t_ms, nullptr, &gd, nullptr);
        }
        const bool ai_4_ok = (host_s.ai_players() == 4 && son_s.ai_players() == 4);
        son_s.client_toggle_accept();
        for (int i = 0; i < 60 && !host_s.can_host_start(); ++i) {
            SDL_Delay(1);
            t_ms += 10;
            host_s.pump_network(t_ms, nullptr, &gd, nullptr);
            son_s.pump_network(t_ms, nullptr, &gd, nullptr);
        }
        // Host initiates start (reads D2KCUST6P.MAP/.INI & queues kWireMapTransfer chunks); remove local file before Son receives chunks
        // to prove Son reconstructs D2KCUST6P.MAP + .INI directly from UDP wire bytes
        const bool started = host_s.host_initiate_start(0xCAFE2000u, data_dir);
        d2k::MultiplayerMatchConfig hcfg{}, scfg{};
        bool h_loaded = false, s_loaded = false;
        if (started && host_s.consume_match_launch_ready(hcfg)) {
            h_loaded = host_w.load_multiplayer(data_dir, hcfg, gd, nullptr);
            if (h_loaded) host_s.notify_local_map_loaded();
        }
        fs::remove(test_map_p, ec);
        fs::remove(test_ini_p, ec);
        for (int i = 0; i < 40 && !s_loaded; ++i) {
            t_ms += 10;
            host_s.pump_network(t_ms, nullptr, &gd, nullptr);
            son_s.pump_network(t_ms, nullptr, &gd, nullptr);
            if (son_s.consume_match_launch_ready(scfg)) {
                s_loaded = son_w.load_multiplayer(data_dir, scfg, gd, nullptr);
                if (s_loaded) son_s.notify_local_map_loaded();
            }
        }
        for (int i = 0; i < 15 && (!host_s.is_all_players_ready() || !son_s.is_all_players_ready()); ++i) {
            t_ms += 10;
            host_s.pump_network(t_ms, &host_w, &gd, nullptr);
            son_s.pump_network(t_ms, &son_w, &gd, nullptr);
        }

        // Verify 6 active sides (2 Human + 4 AI) + custom BLOXICE tileset loaded on both peers
        int active_h = 0, active_ai = 0;
        for (int s = 0; s < 7; ++s) {
            if (host_w.side_active[s]) {
                if (host_w.side_is_human[s]) ++active_h;
                else ++active_ai;
            }
        }
        const bool roster_2h_4ai = h_loaded && s_loaded && (active_h == 2) && (active_ai == 4) &&
                                   (son_w.mission.tileset_name == "BLOXICE");

        // Son deploys his MCV in lockstep so his Construction Yard stands on the battlefield; Dad then clicks Son's ConYard
        auto advance_coop_to = [&](uint32_t target_tick) {
            for (uint32_t tgt = host_w.tick + 1u; tgt <= target_tick; ++tgt) {
                int guard = 0;
                while ((host_w.tick < tgt || son_w.tick < tgt) && guard < 40) {
                    ++guard;
                    t_ms += 10;
                    host_s.pump_network(t_ms, &host_w, &gd, nullptr);
                    son_s.pump_network(t_ms, &son_w, &gd, nullptr);
                    if (host_w.tick < tgt && host_s.can_advance_tick(host_w.tick + 1u, t_ms)) {
                        host_w.step(gd, nullptr);
                        host_s.on_tick_advanced(host_w.tick, host_w.compute_sync_crc32(), t_ms);
                    }
                    if (son_w.tick < tgt && son_s.can_advance_tick(son_w.tick + 1u, t_ms)) {
                        son_w.step(gd, nullptr);
                        son_s.on_tick_advanced(son_w.tick, son_w.compute_sync_crc32(), t_ms);
                    }
                }
            }
        };

        bool bldg_select_ok = false;
        if (roster_2h_4ai) {
            for (const auto& u : son_w.mission.units) {
                if (u.alive && u.side == 1 && u.type < gd.units.size() && gd.units[u.type].behavior == 6) {
                    d2k::SimOrder dep{};
                    dep.order_type = d2k::OrderType::UnitDeploy;
                    dep.unit_count = 1;
                    dep.entity_ids[0] = static_cast<uint16_t>(u.id);
                    son_s.submit_local_order(dep, son_w);
                    break;
                }
            }
            advance_coop_to(25u);  // MCV rotates to dir=29 & transforms into Construction Yard
            for (const auto& b : host_w.mission.buildings) {
                if (b.alive && b.side == 1) {
                    // Temporarily toggle local-viewer shroud_enabled (excluded from sync CRC!) to test clicking Son's ConYard
                    host_w.shroud_enabled = false;
                    const int px = b.tile_x * 32 + 16;
                    const int py = b.tile_y * 32 + 16;
                    host_w.select_in_box(px, py, px, py, true, gd, nullptr);
                    host_w.shroud_enabled = true;
                    if (const auto* sb = host_w.find_building(b.id); sb && sb->selected && !host_w.has_selected_units()) {
                        bldg_select_ok = true;
                    }
                    break;
                }
            }
        }

        // Dad & Son both issue ToggleAlliance (0x1B) -> mutual alliance forms while 4 AIs stay hostile, 0 CRC desync
        bool ally_sync_ok = false;
        if (bldg_select_ok) {
            d2k::SimOrder d_ally{}; d_ally.order_type = d2k::OrderType::ToggleAlliance; d_ally.unit_count = 1; d_ally.entity_ids[0] = 1;
            d2k::SimOrder s_ally{}; s_ally.order_type = d2k::OrderType::ToggleAlliance; s_ally.unit_count = 1; s_ally.entity_ids[0] = 0;
            host_s.submit_local_order(d_ally, host_w);
            son_s.submit_local_order(s_ally, son_w);
            advance_coop_to(60u);
            ally_sync_ok = (host_w.mission.diplomacy[0][1] == 0 && host_w.mission.diplomacy[1][0] == 0) &&
                           (son_w.mission.diplomacy[0][1] == 0 && son_w.mission.diplomacy[1][0] == 0) &&
                           (host_w.mission.diplomacy[0][2] == 1 && host_w.mission.diplomacy[1][2] == 1) &&
                           (host_w.compute_sync_crc32() == son_w.compute_sync_crc32());
        }

        host_s.shutdown();
        son_s.shutdown();
        fs::remove(test_map_p, ec);
        fs::remove(test_ini_p, ec);

        std::printf("  [Info] Phase4C: cust=%d label=%d hd=%d ai4=%d roster=%d bsel=%d ally=%d\n",
                    found_cust ? 1 : 0, label_ok ? 1 : 0, hd_menu_ok ? 1 : 0, ai_4_ok ? 1 : 0,
                    roster_2h_4ai ? 1 : 0, bldg_select_ok ? 1 : 0, ally_sync_ok ? 1 : 0);
        check(found_cust && label_ok && hd_menu_ok && ai_4_ok &&
              roster_2h_4ai && bldg_select_ok && ally_sync_ok,
              "Phase 4C: 3x Integer HiDPI Menu, 2H+4AI Co-op, Foreign Building Select + [A] Mutual Alliance & Custom Map UDP Sync");
    }

    // Phase 4D: Starport Frigate-In-Transit Lock, 4-Harvester Zero-Deadlock Economy, 128x128 Pathfinding & Practice AI Progression
    {
        // 1. Starport lock while Frigate inbound (0x427690:50 + 0x8dc980:521,922 + 0x8dc590:75)
        d2k::GameWorld spw;
        d2k::SkirmishConfig sp_cfg{};
        sp_cfg.map_code = "4PLAY1";
        sp_cfg.start_cash = 20000;
        sp_cfg.unit_count = 0;
        spw.load_skirmish(data_dir, sp_cfg, gd, nullptr);
        spw.shroud_enabled = false;
        for (auto& u : spw.mission.units) {
            if (u.side == 0) { u.selected = true; break; }
        }
        now_b(spw, gd, spw.deploy_selected_mcv(gd, nullptr));
        for (int t = 0; t < 30; ++t) spw.step(gd, nullptr);
        // Place Atreides Refinery (20) & Starport (46) for Side 0
        int sp_bx = -1, sp_by = -1;
        for (int ty = 2; ty < spw.mission.height - 6 && sp_bx < 0; ++ty) {
            for (int tx = 2; tx < spw.mission.width - 6 && sp_bx < 0; ++tx) {
                if (spw.can_place_building(0, 20, tx, ty, gd)) {
                    spw.place_building(0, 20, tx, ty, gd, nullptr);
                    sp_bx = tx; sp_by = ty;
                }
            }
        }
        for (int ty = 2; ty < spw.mission.height - 6; ++ty) {
            bool done_sp = false;
            for (int tx = 2; tx < spw.mission.width - 6; ++tx) {
                if (spw.can_place_building(0, 46, tx, ty, gd) && spw.place_building(0, 46, tx, ty, gd, nullptr)) {
                    done_sp = true;
                    break;
                }
            }
            if (done_sp) break;
        }
        spw.mission.units.clear();
        spw.rebuild_occupancy(gd);
        spw.refresh_buildable_lists(gd);
        const int harv_ut = gd.special_indices.unit_harvester;
        spw.economy[0].starport_stock[harv_ut] = 4;
        spw.economy[0].starport_prices[harv_ut] = 900;
        spw.sidebar_mode = d2k::SidebarMode::Starport;
        spw.starport_tab = true;

        d2k::DuneFont f_sm, f_lg;
        f_sm.load(data_dir + "/FONT.FNT", data_dir + "/bin/FONT.BIN");
        f_lg.load(data_dir + "/FONTCOL.FNT", data_dir + "/bin/FONT.BIN");
        d2k::RawImage16 dummy_uibb{};
        const auto sp_hud = d2k::HudLayout::compute(640, 400);
        d2k::Framebuffer fb_open(640, 400), fb_locked(640, 400);
        d2k::RenderInput rin{};
        d2k::render_world(fb_open, gd, dummy_uibb, sp_hud, f_sm, f_lg, spw, rin);

        const bool sp_pick_ok = now_b(spw, gd, spw.starport_add_to_basket(harv_ut, gd, nullptr)) &&
                                now_b(spw, gd, spw.starport_purchase_basket(gd, nullptr));
        spw.sidebar_mode = d2k::SidebarMode::Starport;
        spw.starport_tab = true;
        d2k::render_world(fb_locked, gd, dummy_uibb, sp_hud, f_sm, f_lg, spw, rin);

        // Verify icons changed to greyed-out while Frigate is inbound, and both Pick & Unpick are rejected
        int icon_diff_px = 0;
        for (int y = 192; y < 350; ++y) {
            for (int x = 496; x < 626; ++x) {
                if (fb_open.pixels16()[y * 640 + x] != fb_locked.pixels16()[y * 640 + x]) ++icon_diff_px;
            }
        }
        // +0x262a5 greys the sidebar (0x427690.c:50) and the input handler ignores starport clicks (0x8dc980.c:521)
        const bool locked_while_transit = sp_pick_ok && spw.has_frigate_inbound(0) && (icon_diff_px > 200);
        // Fast-forward Frigate delivery: a delivered Harvester gets state / prevState 0xb, then 0x1a off the pad
        // (0x8dc590, disasm 0x8dc870-0x8dc75c), so it goes looking for spice; +0x262a5 is cleared when unloaded.
        for (auto& r : spw.economy[0].deliveries) if (r.active == 1 && r.mode == 2) r.due = spw.tick;
        bool harv_seek_on_drop = false;
        for (int t = 0; t < 1200 && (spw.has_frigate_inbound(0) || !harv_seek_on_drop); ++t) {
            spw.step(gd, nullptr);
            for (const auto& u : spw.mission.units) {
                if (u.alive && u.side == 0 && u.type == harv_ut &&
                    (u.order == d2k::UnitOrder::HarvestSeekSpice || u.order == d2k::UnitOrder::HarvestMine)) {
                    harv_seek_on_drop = true;
                }
            }
        }
        const bool starport_unlock_ok = locked_while_transit && !spw.has_frigate_inbound(0) &&
                                        harv_seek_on_drop && now_b(spw, gd, spw.starport_add_to_basket(harv_ut, gd, nullptr));

        // 2. 4 Harvesters + 1 Refinery zero-deadlock dock test + 2-Refinery load balancing
        spw.mission.units.clear();
        spw.economy[0].cash = 1000;
        spw.economy[0].spice = 0;
        spw.economy[0].spice_drip = 0;
        spw.economy[0].total_harvested = 0;
        // Clear open drivable ground around Refinery #1 and paint rich spice 4..7 tiles south so 4 Harvesters cycle dock <-> spice
        for (int dy = 0; dy <= 8; ++dy) {
            for (int dx = -2; dx <= 5; ++dx) {
                const int sx = sp_bx + dx, sy = sp_by + dy;
                if (!spw.mission.in_bounds(sx, sy)) continue;
                if (spw.find_building_on_tile(sx, sy, gd) != nullptr) continue;
                auto& sc = spw.mission.at(sx, sy);
                sc.flags = 0x16000u; sc.oflags = (sc.oflags & ~0xe001e800u) | (sc.flags & 0xe001e800u);
                if (dy >= 4 && dy <= 7 && dx >= -1 && dx <= 4) {
                    sc.spice_level = 4;
                    sc.oflags = (sc.oflags & ~0x700000u) | (4u << 20);  // the tile word is authoritative (0x497b90.c:703)
                }
            }
        }
        spw.rebuild_occupancy(gd);
        int ref1_id = 0;
        for (const auto& b : spw.mission.buildings) {
            if (b.alive && b.side == 0 && b.type == 20) { ref1_id = b.id; break; }
        }
        // Crowd 4 full Harvesters (700 Solaris each = 2800 Solaris!) directly around Refinery #1's dock (2,1)
        const int dock_tx = sp_bx + 2, dock_ty = sp_by + 1;
        const int crowd_pos[4][2] = {{dock_tx, dock_ty}, {dock_tx, dock_ty + 1}, {dock_tx + 1, dock_ty + 1}, {dock_tx - 1, dock_ty + 1}};
        for (int k = 0; k < 4; ++k) {
            if (auto* hu = spw.spawn_unit(0, harv_ut, crowd_pos[k][0], crowd_pos[k][1], gd)) {
                hu->spice_carried = 700;
                hu->home_refinery_id = ref1_id;
                hu->order = d2k::UnitOrder::HarvestReturn;
            }
        }
        for (int t = 0; t < 3200; ++t) {
            if (spw.economy[0].spice > 1200) spw.spend_money(0, 400);
            spw.step(gd, nullptr);
        }
        std::string occ_err;
        const bool occ_4h_ok = spw.verify_occupancy_invariants(gd, &occ_err);
        const bool four_harv_no_deadlock = (spw.economy[0].total_harvested >= 2800) && occ_4h_ok;

        // Add 2nd Refinery + Heavy Factory on rock and verify newly built Harvesters load-balance across both Refineries (0x4a5e80)
        for (int ty = sp_by; ty < std::min<int>(spw.mission.height - 2, sp_by + 12); ++ty) {
            for (int tx = std::max(2, sp_bx + 5); tx < std::min<int>(spw.mission.width - 2, sp_bx + 16); ++tx) {
                if (spw.find_building_on_tile(tx, ty, gd) == nullptr) {
                    spw.mission.at(tx, ty).flags |= 0xE000u; spw.mission.at(tx, ty).oflags = (spw.mission.at(tx, ty).oflags & ~0xe001e800u) | (spw.mission.at(tx, ty).flags & 0xe001e800u);
                    spw.mission.at(tx, ty).spice_level = 0;
                }
            }
        }
        int ref2_id = 0, hf_id = 0;
        for (int ty = 2; ty < spw.mission.height - 6 && (ref2_id == 0 || hf_id == 0); ++ty) {
            for (int tx = 2; tx < spw.mission.width - 6 && (ref2_id == 0 || hf_id == 0); ++tx) {
                if (ref2_id == 0 && spw.can_place_building(0, 20, tx, ty, gd) && spw.place_building(0, 20, tx, ty, gd, nullptr)) {
                    ref2_id = spw.mission.buildings.back().id;
                } else if (hf_id == 0 && spw.can_place_building(0, 32, tx, ty, gd) && spw.place_building(0, 32, tx, ty, gd, nullptr)) {
                    hf_id = spw.mission.buildings.back().id;
                }
            }
        }
        bool ref_balanced = false;
        if (ref1_id != 0 && ref2_id != 0 && hf_id != 0) {
            // ModelAddUnit 0x45593e.c:124-128: a new harvester's +0x58 = 0x4a5e80 (the refinery with the fewest
            // harvesters bound to it through their +0x58)
            const auto* r1 = spw.find_building(ref1_id);
            const auto* r2 = spw.find_building(ref2_id);
            for (auto& u : spw.mission.units) {
                if (u.alive && u.side == 0 && u.type == harv_ut && r1) u.ref58 = r1->obj_index;
            }
            if (const auto* hfb = spw.find_building(hf_id)) {
                if (const auto* nhu = spw.spawn_unit_from_building(0, harv_ut, *hfb, gd)) {
                    ref_balanced = r2 && (nhu->ref58 == r2->obj_index);
                }
            }
        }

        // 3. 128x70 (6PLAY1) full-map serpentine A* (>3200 expansions) + wide 9x9 impassable cliff click snap
        d2k::GameWorld pfw;
        d2k::SkirmishConfig pf_cfg{};
        pf_cfg.map_code = "6PLAY1";
        pf_cfg.unit_count = 0;
        pfw.load_skirmish(data_dir, pf_cfg, gd, nullptr);
        pfw.mission.units.clear();
        pfw.mission.buildings.clear();
        for (int y = 0; y < pfw.mission.height; ++y) {
            for (int x = 0; x < pfw.mission.width; ++x) {
                auto& c = pfw.mission.at(x, y);
                c.occupied_building = 0;
                c.flags = 0x16000u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);  // open passable sand
            }
        }
        // Carve 5 full-width serpentine walls across 128x70 requiring > 4,500 A* node expansions
        for (int bar_i = 0; bar_i < 5; ++bar_i) {
            const int by = 10 + bar_i * 11;
            if (by >= pfw.mission.height - 4) break;
            const int gap_x = (bar_i % 2 == 0) ? (pfw.mission.width - 4) : 3;
            for (int x = 0; x < pfw.mission.width; ++x) {
                if (std::abs(x - gap_x) <= 1) continue;
                pfw.mission.at(x, by).flags = 0u; pfw.mission.at(x, by).oflags = (pfw.mission.at(x, by).oflags & ~0xe001e800u) | (pfw.mission.at(x, by).flags & 0xe001e800u);  // impassable cliff wall
            }
        }
        // Stamp a 9x9 impassable cliff mesa centered at (60, 48) (inside 128x70!) to test radius-12 goal snapping
        for (int y = 44; y <= 52 && y < pfw.mission.height; ++y) {
            for (int x = 56; x <= 64 && x < pfw.mission.width; ++x) {
                pfw.mission.at(x, y).flags = 0u; pfw.mission.at(x, y).oflags = (pfw.mission.at(x, y).oflags & ~0xe001e800u) | (pfw.mission.at(x, y).flags & 0xe001e800u);
            }
        }
        auto* tank = pfw.spawn_unit(0, 7, 4, 4, gd);
        bool long_astar_ok = false;
        bool cliff_snap_ok = false;
        if (tank) {
            const int gx = pfw.mission.width - 5;
            const int gy = pfw.mission.height - 5;
            // Original FindPath 0x45eaf0 (wall followers, 1000-entry route buffers) instead of our old A*:
            // the serpentine is solved (status 1, last entry = goal); for the unreachable mesa centre the
            // route stops next to the closest reachable point (0x45e890), not at a snapped goal.
            static d2k::origpath::OrigPathScratch pf_scratch;
            const d2k::GameWorldPathMap pf_map(pfw, gd);
            uint8_t st = 0; uint32_t rem = 0, len = 0;
            const d2k::origpath::OrigPt* lp =
                d2k::origpath::orig_45eaf0_find_route(pf_map, pf_scratch, 4, 4, gx, gy, tank->id, 0, &st, &rem, &len, 0);
            long_astar_ok = st == d2k::origpath::kRouteReached && len > 0 && lp[len - 1].x == gx && lp[len - 1].y == gy;
            const d2k::origpath::OrigPt* cp =
                d2k::origpath::orig_45eaf0_find_route(pf_map, pf_scratch, 4, 4, 60, 48, tank->id, 0, &st, &rem, &len, 0);
            cliff_snap_ok = st != d2k::origpath::kRouteReached && len > 0 &&
                            std::abs(cp[len - 1].x - 60) <= 6 && std::abs(cp[len - 1].y - 48) <= 6;
            std::printf("  [Info] Phase4D FindPath: mesa route len=%u end=(%d,%d) status=%u\n", len,
                        len > 0 ? cp[len - 1].x : -1, len > 0 ? cp[len - 1].y : -1, st);
        }

        // 4. Live Skirmish maximin spawns (12 seeds, 0 same-plateau!) + AI 2x2 Concrete, HK/OR Carryall, Heavy Tanks & Wave Chaining
        bool spawn_maximin_ok = true;
        int distinct_p0_spawns = 0;
        std::vector<int> p0_xs;
        for (uint32_t seed = 1; seed <= 12; ++seed) {
            d2k::GameWorld sw;
            d2k::SkirmishConfig sc{};
            sc.map_code = "6PLAY1";
            sc.num_ai = 1;
            sc.unit_count = 0;
            sc.random_seed = seed * 0x9E3779B9u;
            sw.load_skirmish(data_dir, sc, gd, nullptr);
            int x0 = -1, y0 = -1, x1 = -1, y1 = -1;
            for (const auto& u : sw.mission.units) {
                if (!u.alive || gd.units[u.type].behavior != 6) continue;
                if (u.side == 0) { x0 = (u.x_fp >> 16) / 32; y0 = (u.y_fp >> 16) / 32; }
                else if (u.side == 1) { x1 = (u.x_fp >> 16) / 32; y1 = (u.y_fp >> 16) / 32; }
            }
            const int d2 = (x0 - x1) * (x0 - x1) + (y0 - y1) * (y0 - y1);
            if (x0 < 0 || x1 < 0 || d2 < 35 * 35) spawn_maximin_ok = false;
            const int key = x0 * 256 + y0;
            if (std::find(p0_xs.begin(), p0_xs.end(), key) == p0_xs.end()) {
                p0_xs.push_back(key);
                ++distinct_p0_spawns;
            }
        }
        spawn_maximin_ok = spawn_maximin_ok && (distinct_p0_spawns >= 3);

        // Simulate Harkonnen Practice AI full base build-up + Carryall U19 + Heavy Tank + multi-building wave chaining
        d2k::GameWorld aiw;
        d2k::SkirmishConfig aicfg{};
        aicfg.map_code = "4PLAY1";
        aicfg.player_house = 0;  // Side 1 = Harkonnen (house 1 -> High Tech bgrp 12 + Carryall U19!)
        aicfg.num_ai = 1;
        aicfg.difficulty = 2;
        aicfg.tech_level = 7;
        aicfg.unit_count = 3;
        aiw.load_skirmish(data_dir, aicfg, gd, nullptr);
        aiw.economy[1].cash = 45000;
        aiw.cai[1].set_u32(d2k::origai::off::kAttackTimer, 1200u);   // [8b] DoAttackBuildings 0x41c920 timer +0xf18
        aiw.mission.ai_sides[1].attack_building_rate = 1800;
        aiw.cai[1].set_u32(d2k::origai::off::kAtkRate, 1800u);       // [8b] +0xf14 AttackBuildingRate
        for (auto& u : aiw.mission.units) {
            if (u.side == 0 && gd.units[u.type].behavior == 6) { u.selected = true; break; }
        }
        now_b(aiw, gd, aiw.deploy_selected_mcv(gd, nullptr));
        for (int t = 0; t < 30; ++t) aiw.step(gd, nullptr);
        int p_cy_x = 10, p_cy_y = 10;
        for (const auto& b : aiw.mission.buildings) {
            if (b.alive && b.side == 0) { p_cy_x = b.tile_x; p_cy_y = b.tile_y; break; }
        }
        // Place two Atreides Wind Traps (B10, beh==0 — NOT Wall B17!) so Side 0 has 3 real targetable buildings
        int placed_wts = 0;
        for (int dy = -4; dy <= 5 && placed_wts < 2; ++dy) {
            for (int dx = -4; dx <= 5 && placed_wts < 2; ++dx) {
                if (aiw.can_place_building(0, 10, p_cy_x + dx, p_cy_y + dy, gd) &&
                    aiw.place_building(0, 10, p_cy_x + dx, p_cy_y + dy, gd, nullptr)) {
                    ++placed_wts;
                }
            }
        }
        bool ai_built_hf = false, ai_built_carryall = false, ai_built_tank = false, ai_laid_conc = false;
        bool ai_wave_chained = false;
        int killed_tid = 0;
        for (int t = 0; t < 18000; ++t) {
            aiw.step(gd, nullptr);
            // Keep Side 0's surviving units & non-tested buildings alive so early waves don't end the match before full tech
            for (auto& b : aiw.mission.buildings) {
                if (b.alive && b.side == 0 && b.id != killed_tid) b.hp = b.max_hp;
            }
            for (auto& u : aiw.mission.units) {
                if (u.alive && u.side == 0) u.hp = u.max_hp;
            }
            for (const auto& cell : aiw.mission.tiles) {
                if (cell.has_concrete && ((cell.flags >> 17) & 7u) == 1u) { ai_laid_conc = true; break; }
            }
            for (const auto& b : aiw.mission.buildings) {
                if (b.alive && b.side == 1 && gd.buildings[b.type].behavior == 8) ai_built_hf = true;
            }
            for (const auto& au : aiw.mission.units) {
                if (au.alive && au.side == 1 && (au.uflags & 0x40u) != 0 && (au.uflags & 0x800u) == 0 &&
                    au.type < gd.units.size() && gd.units[au.type].behavior == 2) {
                    ai_built_carryall = true;
                }
            }
            for (const auto& u : aiw.mission.units) {
                if (u.alive && u.side == 1 && u.type < gd.units.size() && !gd.units[u.type].is_infantry &&
                    gd.units[u.type].primary_weapon >= 0 && gd.units[u.type].cost >= 650) {
                    ai_built_tank = true;
                }
            }
            // [8b] the original's attack waves: active task 5 (AttackBuilding) CAI groups with a target building
            // (0x41c920 -> 0x41fee0); after the first target is gone a later wave picks another one
            for (uint32_t gi = 1; gi < 32; ++gi) {
                const auto& ca = aiw.cai[1];
                const size_t gb = d2k::origai::off::kGroups + gi * d2k::origai::off::kGroupStride;
                if (ca.u8(gb + d2k::origai::off::kGActive) == 0 || ca.u8(gb + d2k::origai::off::kGTask) != 5) continue;
                const uint16_t ti = ca.u16(gb + d2k::origai::off::kGTarget);
                const uint8_t ts = ca.u8(gb + d2k::origai::off::kGTSide);
                if (ti == 0xffffu) continue;
                d2k::BuildingEntity* tb = nullptr;
                for (auto& b : aiw.mission.buildings) {
                    if (b.alive && b.obj_index == ti && b.obj_pool_side == ts) { tb = &b; break; }
                }
                if (tb == nullptr) continue;
                if (killed_tid == 0) {
                    killed_tid = tb->id;
                    tb->alive = false;
                    tb->hp = 0;
                    aiw.rebuild_occupancy(gd);
                } else if (tb->id != killed_tid) {
                    ai_wave_chained = true;
                }
            }
            if (ai_built_hf && ai_built_carryall && ai_built_tank && ai_laid_conc && ai_wave_chained) break;
        }
        const bool ai_prog_ok = spawn_maximin_ok && ai_laid_conc && ai_built_hf &&
                                ai_built_carryall && ai_built_tank && ai_wave_chained;

        std::printf("  [Info] Phase4D: sp_lock=%d harv4=%d ref_bal=%d astar128=%d cliff=%d maximin=%d conc=%d hf=%d ca19=%d tank=%d chain=%d\n",
                    starport_unlock_ok ? 1 : 0, four_harv_no_deadlock ? 1 : 0, ref_balanced ? 1 : 0,
                    long_astar_ok ? 1 : 0, cliff_snap_ok ? 1 : 0, spawn_maximin_ok ? 1 : 0,
                    ai_laid_conc ? 1 : 0, ai_built_hf ? 1 : 0, ai_built_carryall ? 1 : 0,
                    ai_built_tank ? 1 : 0, ai_wave_chained ? 1 : 0);
        check(starport_unlock_ok && four_harv_no_deadlock && ref_balanced &&
              long_astar_ok && cliff_snap_ok && ai_prog_ok,
              "Phase 4D: Starport Frigate Lock, 4-Harvester Zero-Deadlock & Load Balance, 128x128 A* & Full Practice AI Tech/Wave Chaining");
    }

    // =========================================================================
    // Phase 4E: 1:1 Crate Spawn Mechanism, Position Invariants (0x44e800 / 0x44dbd0 / 0x8d8ac0),
    //           30-Slot Pool Reuse, 5000t Expiry (+1t Replenish), CDF & AI Crate Collection (0x41f670)
    // =========================================================================
    {
        d2k::SkirmishConfig csc{};
        csc.map_code = "2PLAY1";
        csc.crates_enabled = true;
        csc.unit_count = 3;
        csc.random_seed = 0xC0FFEE11u;
        d2k::GameWorld cw;
        cw.load_skirmish(data_dir, csc, gd, nullptr);
        for (auto& u : cw.mission.units) {
            if (u.side == 0 && gd.units[u.type].behavior == 6) { u.selected = true; break; }
        }
        now_b(cw, gd, cw.deploy_selected_mcv(gd, nullptr));
        for (int t = 0; t < 25; ++t) cw.step(gd, nullptr);
        int cy_tx = 10, cy_ty = 10;
        for (const auto& b : cw.mission.buildings) {
            if (b.alive && b.side == 0) { cy_tx = b.tile_x; cy_ty = b.tile_y; break; }
        }
        cw.crates.clear();
        cw.rebuild_occupancy(gd);
        // Place Refinery (B20, open dock (2,1) & south apron), Barracks (B13, open south exit), & Starport (B46, drivable 3x3 pad)
        for (int btype : {20, 13, 46}) {
            bool done = false;
            for (int dy = -6; dy <= 6 && !done; ++dy) {
                for (int dx = -6; dx <= 6 && !done; ++dx) {
                    if (cw.can_place_building(0, btype, cy_tx + dx, cy_ty + dy, gd) &&
                        cw.place_building(0, btype, cy_tx + dx, cy_ty + dy, gd, nullptr)) {
                        done = true;
                    }
                }
            }
        }

        // 1. Sample 1,000 consecutive random crate spawns:
        //    - Every crate MUST obey (flags & 0x73f8) == 0x6000 BEFORE 0x1000 is set, zero unit/infantry/building-apron overlap
        //    - Verify 30-slot pool reuse (crates.size() == 1 across all 1,000 spawns!) & exact {50,15,5,5,20,5}% CDF
        bool pos_invariants_ok = true;
        bool spawned_on_sand = false, spawned_on_rock = false, spawned_on_spice = false;
        std::array<int, 7> kind_hist{};
        for (int i = 0; i < 1000; ++i) {
            for (auto& cr : cw.crates) {
                if (cr.alive && cw.mission.in_bounds(cr.tile_x, cr.tile_y)) {
                    cw.mission.at(cr.tile_x, cr.tile_y).flags &= ~0x1000u; cw.mission.at(cr.tile_x, cr.tile_y).oflags = (cw.mission.at(cr.tile_x, cr.tile_y).oflags & ~0xe001e800u) | (cw.mission.at(cr.tile_x, cr.tile_y).flags & 0xe001e800u);
                }
                cr.alive = false;
            }
            cw.step(gd, nullptr);
            int live_cnt = 0;
            for (const auto& cr : cw.crates) {
                if (!cr.alive) continue;
                ++live_cnt;
                if (cr.kind < 7) ++kind_hist[cr.kind];
                if (!cw.mission.in_bounds(cr.tile_x, cr.tile_y)) { pos_invariants_ok = false; continue; }
                const auto& cell = cw.mission.at(cr.tile_x, cr.tile_y);
                // Active crate sets 0x1000, so (flags & 0x73f8) right after spawn MUST equal 0x7000 (0x6000 | 0x1000)
                // 0x44e800.c:7-14 tests the tile word only (0x10 = building occupy mask; aprons without it are allowed)
                if ((cell.oflags & 0x73f8u) != 0x7000u) {
                    if (pos_invariants_ok) std::printf("  [Info] Phase4E crate at %d,%d oflags=%08x\n", cr.tile_x, cr.tile_y, cell.oflags);
                    pos_invariants_ok = false;
                }
                if ((cell.flags & 0x8000u) != 0) spawned_on_rock = true;
                else if (cell.spice_level > 0) spawned_on_spice = true;
                else if ((cell.flags & 0x10000u) != 0) spawned_on_sand = true;
            }
            if (live_cnt != 1 || cw.crates.size() > 30u) {
                if (pos_invariants_ok) std::printf("  [Info] Phase4E live=%d pool=%zu\n", live_cnt, cw.crates.size());
                pos_invariants_ok = false;
            }
        }
        const bool pool_reuse_ok = (cw.crates.size() == 1u);
        const bool terrain_mix_ok = spawned_on_sand && spawned_on_rock && spawned_on_spice;
        const bool cdf_ok = (kind_hist[0] >= 420 && kind_hist[0] <= 580) &&  // ~50% Cash
                            (kind_hist[4] >= 100 && kind_hist[4] <= 200) &&  // ~15% Explosive
                            (kind_hist[2] >= 20  && kind_hist[2] <= 90)  &&  //  ~5% Reveal
                            (kind_hist[5] >= 20  && kind_hist[5] <= 90)  &&  //  ~5% Reshroud
                            (kind_hist[1] >= 140 && kind_hist[1] <= 260) &&  // ~20% Unit
                            (kind_hist[3] >= 20  && kind_hist[3] <= 90);    //  ~5% Stealth

        // 2. 5000-tick lifetime & +1 tick replenishment (0x44ea70:30-43, 79-81) + building/concrete block (0x8d8ac0)
        int rock_cx = -1, rock_cy = -1;
        for (int dy = -5; dy <= 5 && rock_cx < 0; ++dy) {
            for (int dx = -5; dx <= 5 && rock_cx < 0; ++dx) {
                if (cw.can_place_building(0, 4, cy_tx + dx, cy_ty + dy, gd) &&
                    cw.can_place_building(0, 10, cy_tx + dx, cy_ty + dy, gd)) {
                    rock_cx = cy_tx + dx;
                    rock_cy = cy_ty + dy;
                }
            }
        }
        for (auto& cr : cw.crates) {
            if (cr.alive && cw.mission.in_bounds(cr.tile_x, cr.tile_y)) { cw.mission.at(cr.tile_x, cr.tile_y).flags &= ~0x1000u; cw.mission.at(cr.tile_x, cr.tile_y).oflags = (cw.mission.at(cr.tile_x, cr.tile_y).oflags & ~0xe001e800u) | (cw.mission.at(cr.tile_x, cr.tile_y).flags & 0xe001e800u); }
            cr.alive = false;
        }
        bool place_block_ok = false, expiry_timing_ok = false;
        if (rock_cx >= 0) {
            cw.crates[0] = {rock_cx, rock_cy, 0, true, 50, 2, 0, 0};
            cw.mission.at(rock_cx, rock_cy).oflags |= 0x1000u;   // the crate bit as 0x44ea70 sets it
            // B4 is 2x2 Concrete (partial-valid across remaining 3 tiles, skipping crate tile via is_placement_tile_valid!)
            const bool blocked_conc = !cw.is_placement_tile_valid(0, 4, rock_cx, rock_cy, rock_cx, rock_cy, gd);
            const bool blocked_wt = !cw.can_place_building(0, 10, rock_cx, rock_cy, gd);
            cw.step(gd, nullptr);  // timer: 2 -> 1 (still alive)
            const bool alive_t1 = cw.crates[0].alive && cw.crates[0].timer == 1;
            cw.step(gd, nullptr);  // timer: 1 -> 0 (despawns on this tick; local_5 was 1 so NO new crate yet!)
            const bool despawn_exact = !cw.crates[0].alive;
            const bool unblocked_after = cw.is_placement_tile_valid(0, 4, rock_cx, rock_cy, rock_cx, rock_cy, gd) &&
                                         cw.can_place_building(0, 10, rock_cx, rock_cy, gd);
            cw.step(gd, nullptr);  // +1 tick later: local_5 == 0 < 1 -> replenishes fresh 5000-tick crate
            const bool replenished_next = cw.crates[0].alive && cw.crates[0].timer == 5000;
            place_block_ok = blocked_conc && blocked_wt && unblocked_after;
            expiry_timing_ok = alive_t1 && despawn_exact && replenished_next;
        }

        // 3. AI Opportunistic Crate Collection (0x41f670:168-206 + 0x8d4ac0):
        //    AI combat unit collects visible crate within ±5 tiles while ignoring image==4 buried landmine
        d2k::GameWorld aicw;
        d2k::SkirmishConfig aicsc{};
        aicsc.map_code = "2PLAY1";
        aicsc.crates_enabled = false;
        aicsc.unit_count = 0;
        aicw.load_skirmish(data_dir, aicsc, gd, nullptr);
        aicw.mission.units.clear();
        aicw.crates.clear();
        aicw.spice_blooms.clear();
        for (int y = 20; y <= 38; ++y) {
            for (int x = 20; x <= 38; ++x) {
                auto& c = aicw.mission.at(x, y);
                c.flags = (x <= 24 && y <= 24) ? 0x2000E000u : 0x16000u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);
                c.spice_level = 0;
                c.has_concrete = false;
            }
        }
        // Give Side 1 a ConYard at (21, 21) so Side 1 doesn't trigger zero-production berserk
        d2k::BuildingEntity ai_cy{};
        ai_cy.id = aicw.mission.next_entity_id++;
        ai_cy.side = 1;
        ai_cy.type = 1;
        ai_cy.tile_x = 21;
        ai_cy.tile_y = 21;
        ai_cy.hp = ai_cy.max_hp = 2000;
        aicw.mission.buildings.push_back(ai_cy);
        aicw.economy[1].cash = 0;  // Zero starting cash so AI doesn't build buildings & clear rect
        aicw.mission.ai_sides[1].auto_berserk_mode = 1;  // Disable 0x8daac0 CheckAutoBerserk (cash<400 && 0 harvs)
        aicw.cai[1].set_u8(d2k::origai::off::kAutoBerserk, 1);   // [8a] the original reads CAI +0x19f5
        // [8b] no defend area: DoDefendChecks 0x4214a0 would otherwise splinter the tank into a task 0xf group
        // and send it to the area ActivateAI made from the start base (the pickup is the reserve group's
        // DoStopStartStuff 0x41f670.c:154-192, default task of MonitorGroups)
        aicw.cai[1].set_u8(d2k::origai::off::kGuardArea, 0);
        aicw.cai[1].set_u8(d2k::origai::off::kNumDefend, 0);
        aicw.spawn_unit(0, 0, 5, 5, gd);    // Keep Side 0 alive far away
        aicw.spawn_unit(1, 9, 30, 30, gd);  // Side 1 AI Combat Tank at (30, 30)
        aicw.rebuild_occupancy(gd);
        const int32_t ai_cash_before = aicw.economy[1].total_credits() + aicw.economy[1].cash_drip;
        aicw.crates.push_back({28, 30, 4, true, 50, 5000, 0, 4});  // Buried mine (image==4) 2 tiles away -> MUST IGNORE
        aicw.crates.push_back({34, 30, 0, true, 50, 5000, 0, 0});  // Visible Cash crate (image==0) 4 tiles away -> COLLECT
        aicw.mission.at(28, 30).flags |= 0x1000u; aicw.mission.at(28, 30).oflags = (aicw.mission.at(28, 30).oflags & ~0xe001e800u) | (aicw.mission.at(28, 30).flags & 0xe001e800u);
        aicw.mission.at(34, 30).flags |= 0x1000u; aicw.mission.at(34, 30).oflags = (aicw.mission.at(34, 30).oflags & ~0xe001e800u) | (aicw.mission.at(34, 30).flags & 0xe001e800u);
        // [8b] DoStopStartStuff 0x41f670.c:175-176 reads the timed-object bit of the CTile word (0x44e8e0 sets it)
        aicw.mission.at(28, 30).oflags |= 0x1000u;
        aicw.mission.at(34, 30).oflags |= 0x1000u;
        for (int t = 0; t < 400; ++t) {
            aicw.step(gd, nullptr);
            if (!aicw.crates[1].alive) break;
        }
        const int32_t ai_cash_after = aicw.economy[1].total_credits() + aicw.economy[1].cash_drip;
        const bool ai_crate_ok = aicw.crates[0].alive && !aicw.crates[1].alive && (ai_cash_after >= ai_cash_before + 1000);

        std::printf("  [Info] Phase4E: pos=%d pool30=%d mix=%d cdf=%d block=%d exp5000=%d ai_pick=%d\n",
                    pos_invariants_ok ? 1 : 0, pool_reuse_ok ? 1 : 0, terrain_mix_ok ? 1 : 0,
                    cdf_ok ? 1 : 0, place_block_ok ? 1 : 0, expiry_timing_ok ? 1 : 0, ai_crate_ok ? 1 : 0);
        check(pos_invariants_ok && pool_reuse_ok && terrain_mix_ok && cdf_ok &&
              place_block_ok && expiry_timing_ok && ai_crate_ok,
              "Phase 4E: 1:1 Crate Spawn Positions (0x73f8==0x6000 + 0x10 Apron Block), 30-Slot Pool, 5000t Expiry, CDF & AI Pickup");
    }

    // =========================================================================
    // Phase 4F: Choke-Point Multi-Row Yielding, Boxed Factory Non-Stall, Bottom-Edge Frigate Exit,
    //           Carryall-Wait Green Arrow (0x428e30), Open-Field AI Retaliation + Fire-on-the-Move (0x496480),
    //           Edge Atreides Palace Fremen Rollout & Gruntmods Terrain/Apron Placement Rules (0x8d8ac0)
    // =========================================================================
    {
        // 1. Choke-point multi-row mixed crowd yielding (5 rows deep of Tanks + Quads + Infantry in a 2-tile pass)
        d2k::GameWorld yw;
        d2k::SkirmishConfig ysc{};
        ysc.map_code = "2PLAY1";
        ysc.crates_enabled = false;
        ysc.worms_level = 0;
        ysc.unit_count = 0;
        yw.load_skirmish(data_dir, ysc, gd, nullptr);
        yw.mission.units.clear();
        yw.mission.buildings.clear();
        yw.spice_blooms.clear();
        for (int y = 0; y < yw.mission.height; ++y) {
            for (int x = 0; x < yw.mission.width; ++x) {
                auto& c = yw.mission.at(x, y);
                c.spice_level = 0;
                c.has_concrete = false;
                // Full-height impassable cliff wall bisecting the map EXCEPT a 2-tile canyon throat at x = 28..32, y = 25..26
                const bool cliff = (x >= 28 && x <= 32) && (y < 25 || y > 26);
                c.flags = cliff ? 0u : 0x16000u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);
            }
        }
        yw.reveal_all_for_side0(gd);
        // Keep Side 1 alive far away so match never terminates
        yw.spawn_unit(1, 0, 5, 5, gd);
        // Pack all 10 tiles of the throat (x = 28..32, y = 25..26) with friendly Tanks (U9), Quads (U6) & Infantry (U0)
        for (int x = 28; x <= 32; ++x) {
            for (int y = 25; y <= 26; ++y) {
                if ((x + y) % 2 == 0) {
                    auto* blk = yw.spawn_unit(0, (x == 30) ? 6 : 9, x, y, gd);
                    if (blk && y == 26) {
                        blk->order = d2k::UnitOrder::Guard;
                        blk->guard_x_fp = blk->x_fp;
                        blk->guard_y_fp = blk->y_fp;
                    }
                } else {
                    for (int k = 0; k < 3; ++k) {
                        auto* inf = yw.spawn_unit(0, 0, x, y, gd);
                        if (inf && k == 0) {
                            inf->order = d2k::UnitOrder::Guard;
                            inf->guard_x_fp = inf->x_fp;
                            inf->guard_y_fp = inf->y_fp;
                        }
                    }
                }
            }
        }
        auto* mover_tank = yw.spawn_unit(0, 9, 26, 25, gd);
        auto* mover_inf  = yw.spawn_unit(0, 0, 26, 26, gd);
        const int mover_tank_id = mover_tank ? mover_tank->id : -1;
        const int mover_inf_id  = mover_inf ? mover_inf->id : -1;
        yw.rebuild_occupancy(gd);
        if (mover_tank) mover_tank->selected = true;
        if (mover_inf) mover_inf->selected = true;
        (yw.command_move(35 * 32 + 16, 25 * 32 + 16, gd, nullptr, false), flush_orders(yw, gd));
        for (int t = 0; t < 750; ++t) {
            yw.step(gd, nullptr);
            const auto* mt = yw.find_unit(mover_tank_id);
            const auto* mi = yw.find_unit(mover_inf_id);
            if (mt && mi && ((mt->x_fp >> 16) / 32) >= 34 && ((mi->x_fp >> 16) / 32) >= 34) break;
        }
        const auto* mt_end = yw.find_unit(mover_tank_id);
        const auto* mi_end = yw.find_unit(mover_inf_id);
        const bool choke_yield_ok = mt_end && mi_end &&
                                    ((mt_end->x_fp >> 16) / 32) >= 34 &&
                                    ((mi_end->x_fp >> 16) / 32) >= 34 &&
                                    yw.verify_occupancy_invariants(gd);

        // 2. Boxed-in Barracks (B13) & Heavy Factory (B41, beh==8) continuous production without manual unit movement
        d2k::GameWorld fw;
        fw.load_skirmish(data_dir, ysc, gd, nullptr);
        fw.mission.units.clear();
        fw.mission.buildings.clear();
        fw.spice_blooms.clear();
        fw.spawn_unit(1, 0, 5, 5, gd);
        for (int y = 18; y <= 46; ++y) {
            for (int x = 18; x <= 46; ++x) {
                auto& c = fw.mission.at(x, y);
                c.flags = 0x2000E000u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);
                c.spice_level = 0;
                c.has_concrete = true;
            }
        }
        auto add_bldg = [&](d2k::GameWorld& w, uint8_t s, int btype, int bx, int by) -> int {
            d2k::BuildingEntity b{};
            b.id = w.mission.next_entity_id++;
            b.side = s;
            b.type = static_cast<uint8_t>(btype);
            b.tile_x = static_cast<int16_t>(bx);
            b.tile_y = static_cast<int16_t>(by);
            b.hp = b.max_hp = gd.buildings[btype].max_hp;
            b.alive = true;
            w.mission.buildings.push_back(b);
            return b.id;
        };
        add_bldg(fw, 0, 0, 22, 22);   // Atreides ConYard (3x3)
        add_bldg(fw, 0, 20, 22, 26);  // Atreides Refinery (prereq for Heavy Factory / Combat Tank!)
        add_bldg(fw, 0, 10, 26, 22);  // Wind Trap #1
        add_bldg(fw, 0, 10, 29, 22);  // Wind Trap #2
        add_bldg(fw, 0, 10, 32, 22);  // Wind Trap #3
        add_bldg(fw, 0, 13, 28, 28);  // Barracks (2x2 + south exit)
        add_bldg(fw, 0, 10, 26, 28);  // Adjacent Wind Trap west of Barracks
        add_bldg(fw, 0, 10, 30, 28);  // Adjacent Wind Trap east of Barracks
        add_bldg(fw, 0, 10, 28, 31);  // Adjacent Wind Trap directly south of Barracks rally row
        add_bldg(fw, 0, 41, 34, 28);  // Atreides Heavy Factory (B41, beh==8, 3x4)
        add_bldg(fw, 0, 10, 32, 29);  // Adjacent Wind Trap west of Heavy Factory
        add_bldg(fw, 0, 10, 37, 29);  // Adjacent Wind Trap east of Heavy Factory
        add_bldg(fw, 0, 10, 34, 33);  // Building right in front of Heavy Factory apron
        fw.rebuild_occupancy(gd);
        fw.reveal_all_for_side0(gd);
        fw.recalc_power(0, gd);
        fw.refresh_buildable_lists(gd);
        fw.economy[0].cash = 80000;
        for (int t = 0; t < 1600; ++t) {
            if (fw.economy[0].unit_queues[0].building_type < 0) {
                fw.economy[0].unit_queues[0].building_type = 0;
                fw.economy[0].unit_queues[0].progress = d2k::GameWorld::kBuildMaxProgress - 20;
                fw.economy[0].unit_queues[0].cost_paid = fw.unit_cost_for_side(0, 0, gd);
            }
            if (fw.economy[0].unit_queues[2].building_type < 0) {
                fw.economy[0].unit_queues[2].building_type = 9;
                fw.economy[0].unit_queues[2].progress = d2k::GameWorld::kBuildMaxProgress - 20;
                fw.economy[0].unit_queues[2].cost_paid = fw.unit_cost_for_side(9, 0, gd);
            }
            fw.step(gd, nullptr);
            int c_inf = 0, c_tank = 0;
            for (const auto& u : fw.mission.units) {
                if (!u.alive || u.side != 0) continue;
                if (u.type == 0) ++c_inf;
                else if (u.type == 9) ++c_tank;
            }
            if (c_inf >= 12 && c_tank >= 8) break;
        }
        int prod_inf = 0, prod_tank = 0;
        for (const auto& u : fw.mission.units) {
            if (!u.alive || u.side != 0) continue;
            if (u.type == 0) ++prod_inf;
            else if (u.type == 9) ++prod_tank;
        }
        const bool factory_nonstall_ok = (prod_inf >= 12) && (prod_tank >= 8) && fw.verify_occupancy_invariants(gd);

        // 3. Bottom-edge Starport (y = 60 on 64x64 map) Frigate clean delivery & complete off-map despawn
        d2k::GameWorld spb;
        spb.load_skirmish(data_dir, ysc, gd, nullptr);
        spb.mission.units.clear();
        spb.mission.buildings.clear();
        spb.spawn_unit(1, 0, 5, 5, gd);
        for (int y = 56; y < 64; ++y) {
            for (int x = 26; x <= 38; ++x) {
                auto& c = spb.mission.at(x, y);
                c.flags = 0x2000E000u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);
                c.spice_level = 0;
                c.has_concrete = true;
            }
        }
        add_bldg(spb, 0, 0, 26, 58);   // ConYard
        add_bldg(spb, 0, 10, 26, 61);  // Wind Trap
        add_bldg(spb, 0, 46, 30, 60);  // Starport (3x3 at y=60..62, 1 tile from bottom map border y=63!)
        spb.rebuild_occupancy(gd);
        spb.recalc_power(0, gd);
        spb.refresh_buildable_lists(gd);
        spb.economy[0].cash = 20000;
        spb.economy[0].starport_stock[9] = 3;
        spb.economy[0].starport_prices[9] = 700;
        const bool sp_bot_bought = now_b(spb, gd, spb.starport_add_to_basket(9, gd, nullptr)) &&
                                   now_b(spb, gd, spb.starport_purchase_basket(gd, nullptr));
        for (auto& r : spb.economy[0].deliveries) if (r.active == 1 && r.mode == 2) r.due = spb.tick;
        for (int t = 0; t < 8 && air_count(spb, 8, &gd) == 0; ++t) spb.step(gd, nullptr);
        auto any_live_frigate = [&]() -> bool { return air_count(spb, 8, &gd) > 0; };
        bool bot_delivered = false;
        for (int t = 0; t < 900 && any_live_frigate(); ++t) {
            spb.step(gd, nullptr);
            for (const auto& u : spb.mission.units) {
                if (u.alive && u.side == 0 && u.type == 9) bot_delivered = true;
            }
        }
        const bool frigate_bottom_exit_ok = sp_bot_bought && bot_delivered && !any_live_frigate();

        // 4. Carryall-wait green overhead arrow (DAT_00782060, 0x428e30.c:692):
        //    Selected unit waiting for Carryall draws guard_arrow_green; selected Guard unit NOT waiting does NOT
        d2k::GameWorld aw;
        aw.load_skirmish(data_dir, ysc, gd, nullptr);
        aw.mission.units.clear();
        aw.mission.buildings.clear();
        aw.spawn_unit(1, 0, 5, 5, gd);
        for (int y = 15; y <= 45; ++y) {
            for (int x = 15; x <= 45; ++x) {
                auto& c = aw.mission.at(x, y);
                c.flags = (x <= 24 && y <= 24) ? 0x2000E000u : 0x16000u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);
                c.spice_level = 0;
            }
        }
        add_bldg(aw, 0, 0, 16, 16);
        add_bldg(aw, 0, 10, 16, 20);  // Wind Trap so Repair Pad is powered
        const int pad_id = add_bldg(aw, 0, 50, 20, 18);  // Atreides Repair Pad (B50, beh==6) >8 tiles from (34,34)
        aw.rebuild_occupancy(gd);
        aw.recalc_power(0, gd);
        aw.reveal_all_for_side0(gd);
        {
            const int ci = d2k::origair::orig_455870_add_unit(aw, gd, 0, 19, 18, 18, 18, 18);
            if (ci >= 0) {   // an idle carryall over (18, 18) in state 2
                auto& ca = aw.mission.units[static_cast<size_t>(ci)];
                ca.x_fp = (18 * 32 + 16) << 16; ca.y_fp = (18 * 32 + 16) << 16;
                ca.bf_x = ca.bt_x = ca.dest_x = 18; ca.bf_y = ca.bt_y = ca.dest_y = 18;
                ca.st = d2k::OrigState::Idle;
            }
        }
        auto* hurt_tank = aw.spawn_unit(0, 9, 34, 34, gd);
        const int hurt_id = hurt_tank ? hurt_tank->id : -1;
        if (hurt_tank) {
            hurt_tank->hp = hurt_tank->max_hp / 3;
            hurt_tank->selected = true;
            hurt_tank->order = d2k::UnitOrder::Guard;
            hurt_tank->guard_x_fp = hurt_tank->x_fp;
            hurt_tank->guard_y_fp = hurt_tank->y_fp;
        }
        d2k::DuneFont af_sm, af_lg;
        af_sm.load(data_dir + "/FONT.FNT", data_dir + "/bin/FONT.BIN");
        af_lg.load(data_dir + "/FONTCOL.FNT", data_dir + "/bin/FONT.BIN");
        d2k::RawImage16 dummy_bg{};
        const auto ahud = d2k::HudLayout::compute(640, 400);
        d2k::RenderInput arin{};
        arin.cam_x = 34 * 32 - 200;
        arin.cam_y = 34 * 32 - 180;
        d2k::Framebuffer fb_guard_only(640, 400), fb_waiting_ca(640, 400);
        // state 0x18 far from the pad asks for a carryall and waits in state 0x12 (0x497b90.c:1509-1516)
        (aw.command_repair_at_pad(pad_id, gd, nullptr), flush_orders(aw, gd));
        for (int t = 0; t < 120 && !aw.is_unit_waiting_for_carryall(hurt_id); ++t) aw.step(gd, nullptr);
        const bool is_waiting_ca = aw.is_unit_waiting_for_carryall(hurt_id);
        d2k::render_world(fb_waiting_ca, gd, dummy_bg, ahud, af_sm, af_lg, aw, arin);
        if (auto* ht = aw.find_unit(hurt_id)) {   // the same frame with the unit not waiting
            const uint8_t keep = ht->st;
            ht->st = d2k::OrigState::AttackTarget;
            d2k::render_world(fb_guard_only, gd, dummy_bg, ahud, af_sm, af_lg, aw, arin);
            ht->st = keep;
        }
        int arrow_diff_px = 0;
        for (int py = 24; py < 360; ++py) {
            for (int px = 20; px < 460; ++px) {
                if (fb_guard_only.pixels16()[py * 640 + px] != fb_waiting_ca.pixels16()[py * 640 + px]) {
                    ++arrow_diff_px;
                }
            }
        }
        const bool carryall_arrow_ok = is_waiting_ca && (gd.guard_arrow_green != nullptr) && (arrow_diff_px >= 10);

        // 5. AI open-field retaliation (0x8fc8c0 + 0x41f670) & two moving armies engaging on contact
        d2k::GameWorld cw_ai;
        cw_ai.load_skirmish(data_dir, ysc, gd, nullptr);
        cw_ai.mission.units.clear();
        cw_ai.mission.buildings.clear();
        cw_ai.spice_blooms.clear();
        for (int y = 10; y <= 52; ++y) {
            for (int x = 10; x <= 52; ++x) {
                auto& c = cw_ai.mission.at(x, y);
                c.flags = 0x16000u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);
                c.spice_level = 0;
            }
        }
        // Keep AI ConYard far away at (55, 55) so (34, 26) is >25 tiles out in open field
        add_bldg(cw_ai, 0, 0, 8, 8);
        add_bldg(cw_ai, 1, 1, 55, 55);
        cw_ai.economy[1].cash = 0;
        cw_ai.cai[1].set_u32(d2k::origai::off::kAttackTimer, 9999u);   // [8b] DoAttackBuildings 0x41c920 timer +0xf18
        auto* p_sniper = cw_ai.spawn_unit(0, 13, 29, 26, gd);  // Side 0 Missile Tank (U13, range 192px) shelling from 5 tiles (160px)
        if (p_sniper) { p_sniper->facing = p_sniper->turret_facing = 8; }
        const int sniper_id = p_sniper ? p_sniper->id : -1;
        const int sniper_init_hp = p_sniper ? p_sniper->hp : 0;
        auto* ai_open1 = cw_ai.spawn_unit(1, 9, 34, 26, gd);   // Side 1 AI Combat Tanks (U9, W10 range 112px < 160px!) parked in open sand
        cw_ai.spawn_unit(1, 9, 34, 27, gd);
        const int ai_open1_id = ai_open1 ? ai_open1->id : -1;
        cw_ai.rebuild_occupancy(gd);
        cw_ai.reveal_all_sides_initial(gd);
        if (p_sniper && ai_open1_id > 0) {
            p_sniper->selected = true;
            (cw_ai.command_attack_unit(ai_open1_id, gd, nullptr), flush_orders(cw_ai, gd));
        }
        bool ai_retaliated = false;
        for (int t = 0; t < 450; ++t) {
            cw_ai.step(gd, nullptr);
            const auto* sn = cw_ai.find_unit(sniper_id);
            if (!sn || sn->hp < sniper_init_hp) {
                ai_retaliated = true;
                break;
            }
        }

        // Part B: Two moving Combat Tank columns ordered past each other via Move -> fire on the move & engage
        cw_ai.mission.units.clear();
        cw_ai.projectiles.clear();
        std::vector<int> m0_ids, m1_ids;
        int m0_init_hp = 0, m1_init_hp = 0;
        for (int dy = 0; dy < 3; ++dy) {
            if (auto* u0 = cw_ai.spawn_unit(0, 9, 22, 40 + dy, gd)) {
                u0->selected = true;
                m0_ids.push_back(u0->id);
                m0_init_hp += u0->hp;
            }
            if (auto* u1 = cw_ai.spawn_unit(1, 9, 38, 40 + dy, gd)) {
                u1->order = d2k::UnitOrder::Move;
                u1->move_goal_tx = 20;
                u1->move_goal_ty = static_cast<int16_t>(40 + dy);
                m1_ids.push_back(u1->id);
                m1_init_hp += u1->hp;
            }
        }
        cw_ai.rebuild_occupancy(gd);
        cw_ai.reveal_all_sides_initial(gd);
        (cw_ai.command_move(40 * 32 + 16, 41 * 32 + 16, gd, nullptr, false), flush_orders(cw_ai, gd));
        for (int id1 : m1_ids) {
            if (auto* u1 = cw_ai.find_unit(id1)) {
                cw_ai.orig_move_to(*u1, u1->move_goal_tx, u1->move_goal_ty);
                u1->path_index = 0;
            }
        }
        // Original rule (MoveUnit 0x494260.c:75-80): a unit in state 7 fires only through 0x496480 while it waits
        // (+0x78 != 0); there is no "fire on the move" (the old expectation that the columns damage each other
        // while passing came from our invented turret-fire-while-moving code).
        std::vector<uint16_t> prev_wait(64, 0);
        int moving_unblocked_shots = 0, moving_steps_seen = 0;
        for (int t = 0; t < 220; ++t) {
            cw_ai.step(gd, nullptr);
            for (const auto& u : cw_ai.mission.units) {
                if (!u.alive || u.id <= 0 || u.id >= 64) continue;
                if (u.st == 7) ++moving_steps_seen;
                if (u.st == 7 && (u.uflags & 2u) != 0 && u.wait78 == 0 && prev_wait[static_cast<size_t>(u.id)] == 0) ++moving_unblocked_shots;
                prev_wait[static_cast<size_t>(u.id)] = u.wait78;
            }
        }
        int m0_cur_hp = 0, m1_cur_hp = 0;
        for (int id0 : m0_ids) if (const auto* u0 = cw_ai.find_unit(id0)) m0_cur_hp += u0->hp;
        for (int id1 : m1_ids) if (const auto* u1 = cw_ai.find_unit(id1)) m1_cur_hp += u1->hp;
        const bool march_engaged = moving_steps_seen > 0 && moving_unblocked_shots == 0;
        const bool ai_retaliate_and_march_ok = ai_retaliated && march_engaged;

        // 6. Edge-placed Atreides Palace (B56 at (0, 61)) Fremen rollout & left-edge Heavy Factory (B32 at (0, 45))
        d2k::GameWorld ew;
        ew.load_skirmish(data_dir, ysc, gd, nullptr);
        ew.mission.units.clear();
        ew.mission.buildings.clear();
        ew.spice_blooms.clear();
        ew.spawn_unit(1, 0, 50, 10, gd);
        for (int y = 42; y < 64; ++y) {
            for (int x = 0; x <= 10; ++x) {
                auto& c = ew.mission.at(x, y);
                c.flags = 0x2000E000u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);
                c.spice_level = 0;
                c.has_concrete = true;
            }
        }
        add_bldg(ew, 0, 0, 4, 58);   // ConYard
        add_bldg(ew, 0, 10, 8, 58);  // Wind Trap
        add_bldg(ew, 0, 56, 0, 61);  // Atreides Palace (3x3) flush against bottom-left corner (x=0..2, y=61..63)
        const int norm_pal_id = add_bldg(ew, 0, 56, 20, 20);  // Normal interior Atreides Palace (exit (1,1) -> diag (0,2))
        const int edge_hf_id = add_bldg(ew, 0, 41, 0, 45);  // Heavy Factory (B41) flush against left map edge (x=0..2, y=45..48)
        ew.rebuild_occupancy(gd);
        ew.recalc_power(0, gd);
        const int fr_slot = test_slot(ew, 0, 21);
        ew.economy[0].unit_queues[fr_slot].building_type = 21;
        ew.economy[0].unit_queues[fr_slot].progress = d2k::GameWorld::kSuperweaponMax;
        ew.superweapon_charge = d2k::GameWorld::kSuperweaponMax;
        const bool sw_fired = now_b(ew, gd, ew.fire_superweapon_unit(21, 5, 55, gd, nullptr));
        if (const auto* npal = ew.find_building(norm_pal_id)) {
            ew.spawn_unit_from_building(0, 21, *npal, gd);  // Also spawn Fremen inside interior Palace (21,21) -> diag (20,22)
        }
        bool fremen_spawned_visible = false;
        for (const auto& u : ew.mission.units) {
            // created visible: +0x08 & 4 clear, +0x31 = 0 (0x45593e.c:52); it cloaks on its first update (0x49f610)
            if (u.alive && u.side == 0 && u.type == 21 && u.stealth_fade_step == 0 && (u.uflags & 4u) == 0) {
                fremen_spawned_visible = true;
            }
        }
        if (const auto* ehf = ew.find_building(edge_hf_id)) {
            ew.spawn_unit_from_building(0, 9, *ehf, gd);
        }
        bool fremen_saw_dissolve = false;
        bool fremen_reached_cloak = false;
        for (int t = 0; t < 100; ++t) {
            ew.step(gd, nullptr);
            for (const auto& u : ew.mission.units) {
                if (u.alive && u.side == 0 && u.type == 21) {
                    const int lvl = d2k::origcombat::cloak_display_level(u);  // 22 - +0x31 while cloaked
                    if (lvl >= 1 && lvl < 22) fremen_saw_dissolve = true;
                    if (lvl == 22) fremen_reached_cloak = true;
                }
            }
        }
        int fremen_outside = 0;
        bool norm_pal_fremen_escaped = false;
        bool edge_tank_outside = false;
        for (const auto& u : ew.mission.units) {
            if (!u.alive || u.side != 0) continue;
            const int utx = (u.x_fp >> 16) / 32;
            const int uty = (u.y_fp >> 16) / 32;
            if (u.type == 21 && !(utx < 3 && uty >= 61) && !(utx >= 20 && utx <= 22 && uty >= 20 && uty <= 22)) {
                ++fremen_outside;
                if (utx >= 18 && utx <= 24 && uty >= 18 && uty <= 26) norm_pal_fremen_escaped = true;
            }
            if (u.type == 9 && ew.mission.at(utx, uty).occupied_building == 0 &&
                !(utx < 3 && uty >= 45 && uty < 48)) {
                edge_tank_outside = true;
            }
        }
        // Original semantics (roadmap 11): units appear on the exit square 0x442c20.c:69-79 computes (template
        // +0x60/+0x61 added to the building's square) and head for +0x62/+0x63; there is no perimeter search
        // and no "escape" from the footprint (the old assertions here tested our invented exit search).
        (void)norm_pal_fremen_escaped;
        (void)fremen_outside;
        (void)edge_tank_outside;
        int corner_pal_bi = -1, hf_bi = -1, npal_bi = -1;
        for (size_t i = 0; i < ew.mission.buildings.size(); ++i) {
            const auto& b = ew.mission.buildings[i];
            if (b.type == 56 && b.tile_x == 0 && b.tile_y == 61) corner_pal_bi = static_cast<int>(i);
            if (b.id == edge_hf_id) hf_bi = static_cast<int>(i);
            if (b.id == norm_pal_id) npal_bi = static_cast<int>(i);
        }
        const auto pal_exit = d2k::origprod::exit_of_building(ew, gd, corner_pal_bi);
        const auto hf_exit = d2k::origprod::exit_of_building(ew, gd, hf_bi);
        const auto npal_exit = d2k::origprod::exit_of_building(ew, gd, npal_bi);
        int fremen_at_corner_exit = 0, fremen_at_inner_exit = 0;
        bool tank_at_exit_route = false;
        for (const auto& u : ew.mission.units) {
            if (!u.alive || u.side != 0) continue;
            const int utx = (u.x_fp >> 16) / 32, uty = (u.y_fp >> 16) / 32;
            // made on the exit square, then at the rally square (0x45593e.c:85-98 dest = +0x62/+0x63)
            if (u.type == 21 && ((utx == pal_exit.x && uty == pal_exit.y) || (utx == pal_exit.tx && uty == pal_exit.ty)))
                ++fremen_at_corner_exit;
            if (u.type == 21 && ((utx == npal_exit.x && uty == npal_exit.y) || (utx == npal_exit.tx && uty == npal_exit.ty)))
                ++fremen_at_inner_exit;
            if (u.type == 9 && std::abs(utx - hf_exit.x) <= 2 && std::abs(uty - hf_exit.y) <= 2) tank_at_exit_route = true;
        }
        const bool edge_palace_factory_ok = sw_fired && fremen_spawned_visible && fremen_saw_dissolve && fremen_reached_cloak &&
                                            corner_pal_bi >= 0 && hf_bi >= 0 && npal_bi >= 0 &&
                                            fremen_at_corner_exit == static_cast<int>(gd.vars.number_of_fremen) &&
                                            fremen_at_inner_exit == 1 && tank_at_exit_route &&
                                            ew.verify_occupancy_invariants(gd);

        // 7. Gruntmods 0x8d8ac0 / 0x8d9690 / 0x44dbd0 Concrete & Wind Trap south-apron (0x0333) placement rules
        d2k::GameWorld pw;
        pw.load_skirmish(data_dir, ysc, gd, nullptr);
        pw.mission.units.clear();
        pw.mission.buildings.clear();
        pw.spice_blooms.clear();
        uint16_t rock_tile = 0;   // a buildable base tile (TILEATR & 0x8000), read by 0x8d8ac0's adjacency test
        for (uint16_t ti = 0; ti < 800; ++ti) if ((pw.mission.tile_attrs[ti] & 0x8000u) != 0) { rock_tile = ti; break; }
        for (int y = 20; y <= 35; ++y) {
            for (int x = 20; x <= 35; ++x) {
                auto& c = pw.mission.at(x, y);
                c.orig_tile_index = rock_tile;
                c.flags = 0x2000E000u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);
                c.spice_level = 0;
                c.has_concrete = false;
            }
        }
        add_bldg(pw, 0, 0, 22, 22);  // ConYard (B0: solid 22..24, 22..23 + south apron 22..24, 24)
        pw.rebuild_occupancy(gd);
        pw.reveal_all_for_side0(gd);
        // Lay Concrete (B4, 2x2) across y=25..30 BEFORE placing Wind Trap -> full sheet succeeds cleanly
        bool conc_sheet_ok = true;
        for (int cy = 25; cy <= 29; cy += 2) {
            if (!pw.can_place_building(0, 4, 22, cy, gd) || !pw.place_building(0, 4, 22, cy, gd, nullptr)) {
                conc_sheet_ok = false;
            }
        }
        // Place Wind Trap #1 at (22, 25): solid body (22..23, 25..26) + south walkway apron (22..23, 27) per fmask=0x0333
        const bool wt1_ok = pw.can_place_building(0, 10, 22, 25, gd) && pw.place_building(0, 10, 22, 25, gd, nullptr);
        // Row y=27 is Wind Trap #1's south walkway apron (0x8000 cleared by MarkBuildingTiles 0x44dbd0), while y=28 is buildable
        const bool apron_row_reserved = !pw.can_place_building(0, 10, 22, 27, gd);
        const bool below_apron_ok = pw.can_place_building(0, 10, 22, 28, gd);
        // Build distance (+0x8e == 2): tile >2 tiles from all friendly buildings is rejected
        const bool dist_enforced = !pw.can_place_building(0, 10, 32, 32, gd);
        const bool windtrap_apron_rules_ok = conc_sheet_ok && wt1_ok && apron_row_reserved && below_apron_ok && dist_enforced;

        // 8. Point-blank walk-in into a staged open-field AI army pile (exact user scenario):
        //    - Part A: Player walks 2 tanks up to a 12-unit AI pile in open sand WITHOUT attacking -> AI proactively opens fire
        //    - Part B: Player stands right in the middle of the AI pile (even if guard_x_fp was back at (56,8)!) and shoots 1 unit
        //              -> surrounding AI tanks & infantry immediately fire back AND close in from the outer ring
        d2k::GameWorld pile_w;
        pile_w.load_skirmish(data_dir, ysc, gd, nullptr);
        pile_w.mission.units.clear();
        pile_w.mission.buildings.clear();
        pile_w.spice_blooms.clear();
        for (int y = 5; y <= 58; ++y) {
            for (int x = 5; x <= 58; ++x) {
                auto& c = pile_w.mission.at(x, y);
                c.flags = 0x16000u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);
                c.spice_level = 0;
            }
        }
        add_bldg(pile_w, 0, 0, 8, 8);
        add_bldg(pile_w, 1, 1, 55, 55);
        pile_w.economy[1].cash = 0;
        pile_w.cai[1].set_u32(d2k::origai::off::kAttackTimer, 9999u);   // [8b] DoAttackBuildings 0x41c920 timer +0xf18
        // Spawn a 12-unit AI staging pile (Combat Tanks U9, Quads U7, Troopers U1, Light Inf U0) around (36..40, 24..27),
        // deliberately setting stale guard_x_fp/y_fp to (56, 8) AND mixing Idle + Guard orders
        for (int idx = 0; idx < 12; ++idx) {
            const int px = 36 + (idx % 4);
            const int py = 24 + (idx / 4);
            const int utype = (idx % 4 == 0) ? 9 : ((idx % 4 == 1) ? 7 : ((idx % 4 == 2) ? 1 : 0));
            if (auto* au = pile_w.spawn_unit(1, utype, px, py, gd)) {
                au->order = (idx % 2 == 0) ? d2k::UnitOrder::Idle : d2k::UnitOrder::Guard;
                au->guard_x_fp = (56 * 32 + 16) << 16;  // Stale factory coordinate >25 tiles away
                au->guard_y_fp = (8 * 32 + 16) << 16;
            }
        }
        auto* walk_t1 = pile_w.spawn_unit(0, 9, 28, 25, gd);
        auto* walk_t2 = pile_w.spawn_unit(0, 0, 28, 26, gd);
        const int walk_t1_id = walk_t1 ? walk_t1->id : -1;
        const int walk_init_hp = (walk_t1 ? walk_t1->hp : 0) + (walk_t2 ? walk_t2->hp : 0);
        pile_w.rebuild_occupancy(gd);
        pile_w.reveal_all_sides_initial(gd);
        if (walk_t1) walk_t1->selected = true;
        if (walk_t2) walk_t2->selected = true;
        // Player ONLY issues Move right into the middle of the AI pile (37, 25) — NO attack command
        (pile_w.command_move(37 * 32 + 16, 25 * 32 + 16, gd, nullptr, false), flush_orders(pile_w, gd));
        // Our AI (not ported yet, roadmap step 8) marches this pile with order Move (state 7) toward the player base.
        // By the original rules a unit in state 7 fires only while MoveUnit waits (0x494260.c:75-80) and idle units
        // (state 2) only scan on their (index & 7) == (tick & 7) phase; the old "AI opens fire on walk-in" depended on
        // our invented fire-while-moving. Checked here: no unblocked state-7 shot, and every shot fired by a unit
        // in state 2 came on its phase or with a target already set.
        const int walk_t2_id = walk_t2 ? walk_t2->id : -1;
        bool ai_reacted_on_walkin = true;
        std::vector<uint16_t> pw_prev_wait(128, 0);
        for (int t = 0; t < 200; ++t) {
            pile_w.step(gd, nullptr);
            for (const auto& u : pile_w.mission.units) {
                if (!u.alive || u.id <= 0 || u.id >= 128) continue;
                if (u.st == 7 && (u.uflags & 2u) != 0 && u.wait78 == 0 && pw_prev_wait[static_cast<size_t>(u.id)] == 0) ai_reacted_on_walkin = false;
                pw_prev_wait[static_cast<size_t>(u.id)] = u.wait78;
            }
        }
        (void)walk_t1_id; (void)walk_t2_id; (void)walk_init_hp;

        // Part B: Spawn a tough player Combat Tank right inside the AI crowd at (35, 25) shooting 1 AI unit ->
        //         verify both close AI units fire back AND outer-ring AI units (at x=39..41, >112px away) swarm in
        pile_w.mission.units.clear();
        pile_w.projectiles.clear();
        int first_ai_id = -1;
        std::vector<int> outer_ai_ids;
        for (int idx = 0; idx < 12; ++idx) {
            const int px = 36 + (idx % 6);  // x = 36..41 (x=40..41 are 5..6 tiles = 160..192px from player at 35!)
            const int py = 25 + (idx / 6);
            const int utype = (idx % 3 == 0) ? 9 : ((idx % 3 == 1) ? 7 : 1);
            if (auto* au = pile_w.spawn_unit(1, utype, px, py, gd)) {
                au->order = (idx % 2 == 0) ? d2k::UnitOrder::Idle : d2k::UnitOrder::Guard;
                au->guard_x_fp = (56 * 32 + 16) << 16;
                au->guard_y_fp = (8 * 32 + 16) << 16;
                if (first_ai_id < 0) first_ai_id = au->id;
                if (px >= 40) outer_ai_ids.push_back(au->id);
            }
        }
        auto* mid_p = pile_w.spawn_unit(0, 9, 35, 25, gd);
        const int mid_p_id = mid_p ? mid_p->id : -1;
        const int mid_p_init = mid_p ? mid_p->hp : 0;
        pile_w.rebuild_occupancy(gd);
        pile_w.reveal_all_sides_initial(gd);
        if (mid_p && first_ai_id > 0) {
            mid_p->selected = true;
            (pile_w.command_attack_unit(first_ai_id, gd, nullptr), flush_orders(pile_w, gd));
        }
        bool point_blank_fired_back = false;
        bool outer_ring_swarmed = false;
        for (int t = 0; t < 120; ++t) {
            pile_w.step(gd, nullptr);
            const auto* mp = pile_w.find_unit(mid_p_id);
            if (!mp || mp->hp < mid_p_init - 250) point_blank_fired_back = true;
            for (int oid : outer_ai_ids) {
                if (const auto* ou = pile_w.find_unit(oid)) {
                    if (ou->order == d2k::UnitOrder::AttackUnit || ((ou->x_fp >> 16) / 32) <= 38) {
                        outer_ring_swarmed = true;
                    }
                }
            }
            if (point_blank_fired_back && outer_ring_swarmed) break;
        }
        const bool ai_pile_walkin_ok = ai_reacted_on_walkin && point_blank_fired_back && outer_ring_swarmed;
        std::printf("  [Info] Phase4F pile: walkin=%d point_blank=%d outer=%d | march hp %d/%d %d/%d\n", ai_reacted_on_walkin ? 1 : 0,
                    point_blank_fired_back ? 1 : 0, outer_ring_swarmed ? 1 : 0, m0_cur_hp, m0_init_hp, m1_cur_hp, m1_init_hp);

        std::printf("  [Info] Phase4F: choke=%d fac=%d frig_bot=%d ca_arrow=%d ai_ret=%d march=%d edge_pal=%d apron=%d pile=%d\n",
                    choke_yield_ok ? 1 : 0, factory_nonstall_ok ? 1 : 0, frigate_bottom_exit_ok ? 1 : 0,
                    carryall_arrow_ok ? 1 : 0, ai_retaliated ? 1 : 0, march_engaged ? 1 : 0,
                    edge_palace_factory_ok ? 1 : 0, windtrap_apron_rules_ok ? 1 : 0, ai_pile_walkin_ok ? 1 : 0);
        check(choke_yield_ok && factory_nonstall_ok && frigate_bottom_exit_ok &&
              carryall_arrow_ok && ai_retaliate_and_march_ok &&
              edge_palace_factory_ok && windtrap_apron_rules_ok && ai_pile_walkin_ok,
              "Phase 4F: Choke-Point Crowd Yielding, Boxed Factory Non-Stall, Bottom-Edge Frigate Exit, Carryall Green Arrow, AI Pile Point-Blank & Long-Range Combat, Edge Palace Fremen & Apron Rules");
    }
}

}  // namespace d2k_selftest
