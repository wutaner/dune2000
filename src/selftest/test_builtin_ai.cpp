#include "selftest/test_common.h"

#include "ai_league/builtin_ai.h"
#include "app/ai_bridge.h"
#include "game/orig_ai.h"
#include "game/save_load.h"
#include "game/ui_screens.h"
#include "platform/net_multiplayer.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

namespace d2k_selftest {

void run_builtin_ai_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd) {
    using d2k::ai_league::BotActionList;
    using d2k::ai_league::BotActionOp;
    using d2k::ai_league::BotBldgInfo;
    using d2k::ai_league::BotObs;
    using d2k::ai_league::BotUnitInfo;
    using d2k::ai_league::BuiltinAiManager;

    // 1. Default config is Classic AI (false) & user config persists Modern AI toggle
    {
        d2k::SkirmishConfig def_cfg;
        check(!def_cfg.use_modern_ai, "builtin_ai: SkirmishConfig defaults to Classic AI (use_modern_ai=false)");

        const std::string tmp_cfg =
            (std::filesystem::temp_directory_path() / "d2k_test_modern_ai.cfg").string();
        d2k::UiManager u1, u2;
        check(!u1.skirmish_modern_ai, "builtin_ai: UiManager defaults to Classic AI");
        u1.skirmish_modern_ai = true;
        int rw = 1280, rh = 720;
        bool fs = false;
        const bool ok_on = u1.save_user_config(tmp_cfg, rw, rh, fs) &&
                           u2.load_user_config(tmp_cfg, rw, rh, fs) &&
                           u2.skirmish_modern_ai &&
                           u2.get_skirmish_config().use_modern_ai;
        u2.skirmish_modern_ai = false;
        d2k::UiManager u3;
        u3.skirmish_modern_ai = true;
        const bool ok_off = u2.save_user_config(tmp_cfg, rw, rh, fs) &&
                            u3.load_user_config(tmp_cfg, rw, rh, fs) &&
                            !u3.skirmish_modern_ai;
        std::error_code ec;
        std::filesystem::remove(tmp_cfg, ec);
        check(ok_on && ok_off, "builtin_ai: SkirmishModernAI persists cleanly across save/load_user_config");
    }

    // 2. Deterministic personality assignment (1v1 weights + 5-AI all-distinct + 7-AI full coverage)
    {
        const auto a1 = BuiltinAiManager::assign_personalities(7777u, 1);
        const auto a2 = BuiltinAiManager::assign_personalities(7777u, 1);
        check(a1.size() == 1 && a1 == a2 && a1[0] < BuiltinAiManager::kPersonalityCount,
              "builtin_ai: 1v1 personality assignment is deterministic");

        int apex_hits = 0;
        std::array<int, 5> counts{};
        for (uint32_t s = 1; s <= 2000; ++s) {
            const auto p = BuiltinAiManager::assign_personalities(s, 1);
            if (p.size() == 1 && p[0] < 5) {
                ++counts[p[0]];
                if (p[0] == 0) ++apex_hits;
            }
        }
        check(apex_hits >= 600 && apex_hits <= 800 &&
                  counts[1] > 200 && counts[2] > 200 && counts[3] > 200 && counts[4] > 200,
              "builtin_ai: 1v1 distribution matches ~35% s3_v6_apex + 65% uniform other 4");

        std::set<size_t> apex_positions;
        bool all5_unique = true;
        for (uint32_t s = 100; s < 140; ++s) {
            const auto p5 = BuiltinAiManager::assign_personalities(s, 5);
            std::set<uint8_t> uniq(p5.begin(), p5.end());
            if (p5.size() != 5 || uniq.size() != 5) {
                all5_unique = false;
                break;
            }
            for (size_t i = 0; i < p5.size(); ++i) {
                if (p5[i] == 0) apex_positions.insert(i);
            }
        }
        check(all5_unique && apex_positions.size() >= 4,
              "builtin_ai: 5-AI skirmish guarantees all 5 unique personalities and shuffles s3_v6_apex slot");

        const auto p7 = BuiltinAiManager::assign_personalities(12345u, 7);
        std::set<uint8_t> uniq7(p7.begin(), p7.end());
        check(p7.size() == 7 && uniq7.size() == 5,
              "builtin_ai: 7-AI skirmish covers all 5 personalities plus second-round draw");
    }

    // 3. 5-AI Skirmish setup + Campaign isolation + LLM Bridge non-interference
    {
        d2k::GameWorld w;
        d2k::SkirmishConfig cfg;
        cfg.map_code = "6PLAY1";
        cfg.num_ai = 5;
        cfg.difficulty = 2;
        cfg.use_modern_ai = true;
        cfg.random_seed = 98765u;
        const bool loaded = w.load_skirmish(data_dir, cfg, gd, nullptr);
        std::set<uint8_t> bots;
        bool cai_disabled_all = (loaded && w.builtin_ai && w.builtin_ai->any_active());
        for (uint8_t s = 1; s <= 5; ++s) {
            if (!w.builtin_ai || !w.builtin_ai->seat(s).active) {
                cai_disabled_all = false;
                break;
            }
            bots.insert(w.builtin_ai->seat(s).bot_id);
            if (w.cai[s].u8(d2k::origai::off::kActive) != 0) cai_disabled_all = false;
        }
        check(cai_disabled_all && bots.size() == 5 && bots.count(0) == 1,
              "builtin_ai: 5-AI skirmish assigns 5 unique sealed bots and disables original CAI");

        // Campaign load must strictly reset builtin_ai
        const bool camp_ok = w.load_mission(data_dir, "A1V1", gd, nullptr);
        check(camp_ok && !w.builtin_ai,
              "builtin_ai: campaign load_mission keeps builtin_ai disabled (100% Classic CAI)");

        // External LLM Bridge coexistence: sides 1..2 external, sides 3..5 Modern AI
        cfg.llm_ai_count = 2;
        const bool mix_ok = w.load_skirmish(data_dir, cfg, gd, nullptr);
        bool split_ok = mix_ok && w.builtin_ai &&
                        !w.builtin_ai->seat(1).active && !w.builtin_ai->seat(2).active &&
                        w.builtin_ai->seat(3).active && w.builtin_ai->seat(4).active &&
                        w.builtin_ai->seat(5).active;
        d2k::ai_bridge::apply_external_ai_sides(w, static_cast<uint8_t>(1u << 3));
        split_ok = split_ok && !w.builtin_ai->seat(3).active && w.builtin_ai->seat(4).active;
        check(split_ok,
              "builtin_ai: external LLM Bridge sides do not conflict with builtin Modern AI seats");
    }

    // 4. 1v1 Modern AI runs 1,000 ticks cleanly (MCV deploy + build) and is 100% CRC deterministic
    {
        auto run_pair = [&](uint32_t seed, uint32_t& out_crc, int& out_bldgs, bool& out_cai_off) -> bool {
            d2k::GameWorld w;
            d2k::SkirmishConfig cfg;
            cfg.map_code = "2PLAY1";
            cfg.num_ai = 1;
            cfg.difficulty = 2;
            cfg.use_modern_ai = true;
            cfg.random_seed = seed;
            if (!w.load_skirmish(data_dir, cfg, gd, nullptr)) return false;
            out_cai_off = (w.cai[1].u8(d2k::origai::off::kActive) == 0);
            for (int t = 0; t < 1000; ++t) {
                w.step(gd, nullptr);
            }
            out_crc = w.compute_sync_crc32();
            out_bldgs = 0;
            for (const auto& b : w.mission.buildings) {
                if (b.alive && b.side == 1) ++out_bldgs;
            }
            return true;
        };
        uint32_t crc1 = 0, crc2 = 0;
        int bldgs1 = 0, bldgs2 = 0;
        bool cai_off1 = false, cai_off2 = false;
        const bool ok1 = run_pair(424242u, crc1, bldgs1, cai_off1);
        const bool ok2 = run_pair(424242u, crc2, bldgs2, cai_off2);
        check(ok1 && ok2 && cai_off1 && cai_off2 && bldgs1 >= 2 && crc1 == crc2,
              "builtin_ai: 1v1 1000 ticks deploys MCV, constructs base, and matches sync CRC32 identically");
    }

    // 5. Outer 3-tier difficulty controller action pruning & anti-stall essential pass-through
    {
        int ref_type = -1, hf_type = -1;
        for (size_t i = 0; i < gd.buildings.size(); ++i) {
            if (ref_type < 0 && gd.buildings[i].behavior == 4) ref_type = static_cast<int>(i);
            if (hf_type < 0 && gd.buildings[i].behavior == 8) hf_type = static_cast<int>(i);
        }

        BotObs obs;
        obs.tick = 1000;
        obs.side = 1;
        obs.base_x = 10;
        obs.base_y = 10;
        obs.bldg_queue_ready = true;
        obs.bldg_queue_type = 0;

        BotBldgInfo r1; r1.id = 1; r1.side = 1; r1.behavior = 4; r1.x = 12; r1.y = 10;
        BotBldgInfo r2; r2.id = 2; r2.side = 1; r2.behavior = 4; r2.x = 14; r2.y = 10;
        BotBldgInfo h1; h1.id = 3; h1.side = 1; h1.behavior = 8; h1.x = 10; h1.y = 13;
        obs.own_bldgs = {r1, r2, h1};

        BotUnitInfo my_t1; my_t1.id = 10; my_t1.side = 1; my_t1.weapon_id = 1; my_t1.x = 12; my_t1.y = 12;
        BotUnitInfo my_t2; my_t2.id = 11; my_t2.side = 1; my_t2.weapon_id = 1; my_t2.x = 13; my_t2.y = 12;
        obs.own_units = {my_t1, my_t2};

        BotUnitInfo far_harv; far_harv.id = 200; far_harv.side = 0; far_harv.behavior = 1; far_harv.x = 40; far_harv.y = 10;
        BotUnitInfo near_harv; near_harv.id = 201; near_harv.side = 0; near_harv.behavior = 1; near_harv.x = 20; near_harv.y = 10;
        BotUnitInfo far_tank; far_tank.id = 202; far_tank.side = 0; far_tank.behavior = 0; far_tank.x = 45; far_tank.y = 10;
        obs.enemy_units = {far_harv, near_harv, far_tank};

        BotBldgInfo far_cy; far_cy.id = 300; far_cy.side = 0; far_cy.x = 50; far_cy.y = 10;
        obs.enemy_bldgs = {far_cy};

        BotActionList raw;
        raw.place_building_auto(0);
        raw.sell_building(1);
        raw.attack_unit({10, 11}, 200);   // far harvester (>20)
        raw.attack_unit({10, 11}, 201);   // near harvester (<=20)
        raw.attack_unit({10, 11}, 202);   // far combat unit (>24)
        raw.attack_building({10, 11}, 300); // far enemy building (>24)
        raw.move({10, 11}, 45, 45);       // far combat squad expedition (>24)
        if (ref_type >= 0) raw.start_building(ref_type);
        if (hf_type >= 0) raw.start_building(hf_type);

        BotActionList ess, norm;
        // Hard: zero filtering
        BuiltinAiManager::filter_actions_for_difficulty(obs, gd, 2, raw, ess, norm);
        check(ess.actions.empty() && norm.actions.size() == raw.actions.size(),
              "builtin_ai: Hard difficulty passes all actions unfiltered");

        // Normal: essential PlaceBuildingAuto passes free; SellBuilding + far harvester pruned; far combat kept
        BuiltinAiManager::filter_actions_for_difficulty(obs, gd, 1, raw, ess, norm);
        bool norm_has_sell = false, norm_has_far_harv = false, norm_has_near_harv = false, norm_has_far_cy = false;
        for (const auto& a : norm.actions) {
            if (a.op == BotActionOp::SellBuilding) norm_has_sell = true;
            if (a.op == BotActionOp::AttackUnit && a.param == 200) norm_has_far_harv = true;
            if (a.op == BotActionOp::AttackUnit && a.param == 201) norm_has_near_harv = true;
            if (a.op == BotActionOp::AttackBuilding && a.param == 300) norm_has_far_cy = true;
        }
        check(ess.actions.size() == 1 && ess.actions[0].op == BotActionOp::PlaceBuildingAuto &&
                  !norm_has_sell && !norm_has_far_harv && norm_has_near_harv && norm_has_far_cy,
              "builtin_ai: Normal difficulty prunes SellBuilding & far harvester snipe, keeps anti-stall place");

        // Easy (tick=1000 < 9000): also prunes 3rd ref, 2nd HF, and far expeditions (>24 tiles)
        BuiltinAiManager::filter_actions_for_difficulty(obs, gd, 0, raw, ess, norm);
        bool easy_bad = false, easy_has_near_harv = false;
        for (const auto& a : norm.actions) {
            if (a.op == BotActionOp::SellBuilding) easy_bad = true;
            if (a.op == BotActionOp::AttackUnit && (a.param == 200 || a.param == 202)) easy_bad = true;
            if (a.op == BotActionOp::AttackBuilding && a.param == 300) easy_bad = true;
            if (a.op == BotActionOp::Move) easy_bad = true;
            if (a.op == BotActionOp::StartBuilding && (a.param == ref_type || a.param == hf_type)) easy_bad = true;
            if (a.op == BotActionOp::AttackUnit && a.param == 201) easy_has_near_harv = true;
        }
        check(ess.actions.size() == 1 && !easy_bad && easy_has_near_harv,
              "builtin_ai: Easy difficulty caps refs/HFs, blocks <9000t expeditions, keeps anti-stall place");

        // Easy after 9,000 ticks allows distant attack
        obs.tick = 9500;
        BuiltinAiManager::filter_actions_for_difficulty(obs, gd, 0, raw, ess, norm);
        bool easy_late_can_attack = false;
        for (const auto& a : norm.actions) {
            if (a.op == BotActionOp::AttackBuilding && a.param == 300) easy_late_can_attack = true;
        }
        check(easy_late_can_attack,
              "builtin_ai: Easy difficulty unlocks distant attacks after 9,000 ticks");

        // Easy live skirmish sanity: MCV deploys & builds without stalling
        d2k::GameWorld ew;
        d2k::SkirmishConfig ecfg;
        ecfg.map_code = "2PLAY1";
        ecfg.num_ai = 1;
        ecfg.difficulty = 0;
        ecfg.use_modern_ai = true;
        ecfg.random_seed = 55555u;
        const bool e_ok = ew.load_skirmish(data_dir, ecfg, gd, nullptr);
        for (int t = 0; e_ok && t < 1200; ++t) ew.step(gd, nullptr);
        int eb = 0;
        for (const auto& b : ew.mission.buildings) {
            if (b.alive && b.side == 1) ++eb;
        }
        check(e_ok && eb >= 2,
              "builtin_ai: Easy skirmish deploys MCV and places buildings without stalling");
    }

    // 6. Save/Load MBAI tail round-trip, SaveOptions coexistence, truncation robustness, Classic compatibility
    {
        const std::string tmp_sav =
            (std::filesystem::temp_directory_path() / "d2k_test_mbai_save.sav").string();
        const std::string tmp_trunc =
            (std::filesystem::temp_directory_path() / "d2k_test_mbai_trunc.sav").string();
        const std::string tmp_classic =
            (std::filesystem::temp_directory_path() / "d2k_test_classic_save.sav").string();

        d2k::GameWorld w;
        d2k::SkirmishConfig cfg;
        cfg.map_code = "6PLAY1";
        cfg.num_ai = 3;
        cfg.difficulty = 1;
        cfg.use_modern_ai = true;
        cfg.random_seed = 314159u;
        const bool loaded = w.load_skirmish(data_dir, cfg, gd, nullptr);
        for (int t = 0; loaded && t < 500; ++t) w.step(gd, nullptr);

        d2k::SaveOptions sopts;
        sopts.present = true;
        sopts.game_speed = 80;
        sopts.scroll_rate = 30;
        sopts.sfx_volume = 75;
        sopts.music_volume = 60;
        const bool saved = loaded && d2k::save_game(tmp_sav, w, "MBAI Test", &sopts);

        d2k::GameWorld w2;
        d2k::SaveOptions ropts;
        const bool reloaded = saved && d2k::load_game(tmp_sav, data_dir, gd, w2, nullptr, &ropts);

        bool match_ok = reloaded && w2.builtin_ai && w2.builtin_ai->any_active() &&
                        ropts.present && ropts.game_speed == 80 && ropts.music_volume == 60;
        for (uint8_t s = 0; match_ok && s < 8; ++s) {
            const auto& s1 = w.builtin_ai->seat(s);
            const auto& s2 = w2.builtin_ai->seat(s);
            if (s1.active != s2.active) match_ok = false;
            if (s1.active) {
                if (s1.bot_id != s2.bot_id || s1.difficulty != s2.difficulty ||
                    s1.act_hist != s2.act_hist ||
                    w2.cai[s].u8(d2k::origai::off::kActive) != 0) {
                    match_ok = false;
                }
            }
        }
        // Step restored world further to verify zero crashes & active decisions
        for (int t = 0; match_ok && t < 200; ++t) w2.step(gd, nullptr);
        check(match_ok && w2.tick == 700,
              "builtin_ai: save_game -> load_game preserves MBAI seats, difficulty, CAI off, SaveOptions, and steps cleanly");

        // Truncate inside MBAI/OPTS tail: must safely fail without crashing
        bool trunc_rejected = false;
        {
            std::ifstream in(tmp_sav, std::ios::binary);
            std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (bytes.size() > 28) {
                // Chop off last 26 bytes (lands inside MBAI payload before OPTS)
                bytes.resize(bytes.size() - 26);
                std::ofstream out(tmp_trunc, std::ios::binary | std::ios::trunc);
                out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
                out.close();
                d2k::GameWorld w_bad;
                trunc_rejected = !d2k::load_game(tmp_trunc, data_dir, gd, w_bad, nullptr, nullptr);
            }
        }
        check(trunc_rejected, "builtin_ai: truncated MBAI tail is safely rejected by load_game");

        // Classic save (no MBAI tail) loaded over a Modern world must clear builtin_ai
        cfg.use_modern_ai = false;
        d2k::GameWorld wc;
        const bool cl_ok = wc.load_skirmish(data_dir, cfg, gd, nullptr) &&
                           !wc.builtin_ai &&
                           d2k::save_game(tmp_classic, wc, "Classic Test", &sopts) &&
                           d2k::load_game(tmp_classic, data_dir, gd, w2, nullptr, &ropts) &&
                           !w2.builtin_ai && ropts.present && ropts.game_speed == 80;
        check(cl_ok, "builtin_ai: loading Classic save clears builtin_ai and stays backward-compatible");

        std::error_code ec;
        std::filesystem::remove(tmp_sav, ec);
        std::filesystem::remove(tmp_trunc, ec);
        std::filesystem::remove(tmp_classic, ec);
    }

    // 7. LAN/Internet Multiplayer: Modern AI + difficulty lobby sync, allied Lockstep CRC determinism, & Route-A LLM Bridge
    {
        d2k::LockstepSession host, client;
        const bool hosted = host.host_room(d2k::MpTransportMode::DirectIp, "Modern MP Test", "Host", 0, 0, "4PLAY1", 4, "", 0);
        const uint16_t hport = host.bound_port();
        const bool joined = hosted && hport != 0 &&
                            client.join_direct_ip("127.0.0.1:" + std::to_string(hport), "Guest", 1, 1, "", 0);
        uint64_t t_ms = 1000;
        for (int i = 0; joined && i < 60; ++i) {
            t_ms += 25;
            host.pump_network(t_ms);
            client.pump_network(t_ms);
            if (client.stage() == d2k::MpSessionStage::ClientInLobby) break;
        }
        host.host_set_match_options("4PLAY1", 2, 7, 7000, 2, true, 1, 4);
        host.host_set_ai_mode(true, 2);
        host.host_set_team(0, false, 1);  // Host = Team A
        host.host_set_team(0, true, 1);   // AI 0 = Team A (allied with Host!)
        host.host_set_team(1, false, 2);  // Client = Team B
        host.host_set_team(1, true, 2);   // AI 1 = Team B (allied with Client!)
        for (int i = 0; joined && i < 40; ++i) {
            t_ms += 25;
            host.pump_network(t_ms);
            client.pump_network(t_ms);
        }
        const bool lobby_synced = joined && client.stage() == d2k::MpSessionStage::ClientInLobby &&
                                  client.use_modern_ai() && client.ai_difficulty() == 2 && client.ai_players() == 2;
        check(lobby_synced, "builtin_ai: MP lobby syncs use_modern_ai & ai_difficulty from host to client");

        client.client_toggle_accept();
        for (int i = 0; lobby_synced && i < 40; ++i) {
            t_ms += 25;
            host.pump_network(t_ms);
            client.pump_network(t_ms);
            if (host.can_host_start()) break;
        }
        const bool started = lobby_synced && host.host_initiate_start(24681357u, data_dir);
        d2k::MultiplayerMatchConfig hcfg{}, ccfg{};
        bool got_h = false, got_c = false;
        for (int i = 0; started && i < 80 && !(got_h && got_c); ++i) {
            t_ms += 25;
            host.pump_network(t_ms);
            client.pump_network(t_ms);
            if (!got_h && host.consume_match_launch_ready(hcfg)) got_h = true;
            if (!got_c && client.consume_match_launch_ready(ccfg)) got_c = true;
        }
        bool mp_crc_ok = false;
        if (got_h && got_c && hcfg.use_modern_ai && ccfg.use_modern_ai &&
            hcfg.ai_difficulty == 2 && ccfg.ai_difficulty == 2) {
            d2k::GameWorld hw, cw;
            if (hw.load_multiplayer(data_dir, hcfg, gd, nullptr) &&
                cw.load_multiplayer(data_dir, ccfg, gd, nullptr) &&
                hw.builtin_ai && cw.builtin_ai) {
                bool same_seats = true;
                for (uint8_t s = 0; s < 8; ++s) {
                    const auto& hs = hw.builtin_ai->seat(s);
                    const auto& cs = cw.builtin_ai->seat(s);
                    if (hs.active != cs.active || hs.bot_id != cs.bot_id || hs.difficulty != cs.difficulty) {
                        same_seats = false;
                    }
                }
                // Attach live Lockstep order_sink on both peers (exact main.cpp:1307 setup) to ensure
                // builtin Modern AI uses submit_ai_order() and is NEVER hijacked by order_sink!
                int sink_hijacks = 0;
                hw.order_sink = [&](const d2k::SimOrder& o) { ++sink_hijacks; host.submit_local_order(o, hw); };
                cw.order_sink = [&](const d2k::SimOrder& o) { ++sink_hijacks; client.submit_local_order(o, cw); };
                for (int t = 0; t < 400; ++t) {
                    hw.step(gd, nullptr);
                    cw.step(gd, nullptr);
                }
                int ai_bldgs = 0;
                for (const auto& b : hw.mission.buildings) {
                    if (b.alive && !hw.side_is_human[b.side]) ++ai_bldgs;
                }
                mp_crc_ok = same_seats && sink_hijacks == 0 && ai_bldgs >= 2 &&
                            hw.compute_sync_crc32() == cw.compute_sync_crc32();
            }
        }
        check(mp_crc_ok, "builtin_ai: MP 2v2 allied Modern AI matches seats & sync CRC32 across host/client");

        // Solo LAN host + 3 Modern AI (exact user repro: 1 human + 3 AI with active Lockstep order_sink)
        {
            d2k::LockstepSession lan_host;
            bool solo_lan_ok = false;
            if (lan_host.host_room(d2k::MpTransportMode::Lan, "Solo LAN", "Host", 0, 0, "4PLAY1", 4, "", 0)) {
                lan_host.host_set_match_options("4PLAY1", 2, 7, 7000, 3, true, 1, 4);
                lan_host.host_set_ai_mode(true, 1);
                d2k::MultiplayerMatchConfig lcfg{};
                if (lan_host.host_initiate_start(13579246u, data_dir) &&
                    lan_host.consume_match_launch_ready(lcfg)) {
                    d2k::GameWorld lw;
                    if (lw.load_multiplayer(data_dir, lcfg, gd, nullptr) && lw.builtin_ai) {
                        int hijacks = 0;
                        lw.order_sink = [&](const d2k::SimOrder& o) {
                            ++hijacks;
                            lan_host.submit_local_order(o, lw);
                        };
                        for (int t = 0; t < 600; ++t) lw.step(gd, nullptr);
                        int active_ais = 0;
                        for (uint8_t s = 1; s <= 3; ++s) {
                            int bcnt = 0;
                            for (const auto& b : lw.mission.buildings) {
                                if (b.alive && b.side == s) ++bcnt;
                            }
                            if (bcnt >= 2) ++active_ais;
                        }
                        solo_lan_ok = (hijacks == 0 && active_ais == 3);
                    }
                }
                lan_host.shutdown();
            }
            check(solo_lan_ok, "builtin_ai: Solo LAN host + 3 Modern AI deploys & builds all 3 AIs with active order_sink");
        }

        // Route-A: external LLM Bridge submits local side orders via world.order_sink in MP
        {
            d2k::GameWorld mw;
            bool sink_ok = false;
            if (got_h && mw.load_multiplayer(data_dir, hcfg, gd, nullptr)) {
                int sink_calls = 0;
                uint8_t sink_side = 0xFF;
                mw.order_sink = [&](const d2k::SimOrder& o) {
                    ++sink_calls;
                    sink_side = o.side;
                };
                int mcv_id = 0;
                for (const auto& u : mw.mission.units) {
                    if (u.alive && u.side == mw.player_side() && u.type < gd.units.size() && gd.units[u.type].behavior == 6) {
                        mcv_id = u.id;
                        break;
                    }
                }
                d2k::ai_bridge::BridgeConfig bcfg;
                bcfg.controlled_side_mask = static_cast<uint8_t>(1u << mw.player_side());
                if (mcv_id > 0) {
                    const std::string req = "{\"cmd\":\"orders\",\"side\":" + std::to_string(mw.player_side()) +
                                            ",\"actions\":[{\"op\":\"deploy\",\"unit_id\":" + std::to_string(mcv_id) + "}]}";
                    (void)d2k::ai_bridge::handle_request(req, mw, gd, nullptr, bcfg);
                    sink_ok = (sink_calls >= 1 && sink_side == mw.player_side());
                }
            }
            check(sink_ok, "builtin_ai: MP Route-A local LLM Bridge routes orders through Lockstep order_sink");
        }
        host.shutdown();
        client.shutdown();
    }

    // 8. High-unit-count (10 units) & ally-blocked MCV deploy unblocking (DealWithMCV parity)
    {
        d2k::GameWorld w;
        d2k::SkirmishConfig cfg;
        cfg.map_code = "4PLAY1";
        cfg.num_ai = 3;
        cfg.unit_count = 10;
        cfg.difficulty = 2;
        cfg.use_modern_ai = true;
        cfg.random_seed = 777777u;
        const bool loaded = w.load_skirmish(data_dir, cfg, gd, nullptr);
        for (int t = 0; loaded && t < 350; ++t) w.step(gd, nullptr);
        int deployed_ais = 0;
        for (uint8_t s = 1; loaded && s <= 3; ++s) {
            for (const auto& b : w.mission.buildings) {
                if (b.alive && b.side == s && b.type < gd.buildings.size() && gd.buildings[b.type].behavior == 2) {
                    ++deployed_ais;
                    break;
                }
            }
        }
        check(loaded && deployed_ais == 3,
              "builtin_ai: 10-starting-unit skirmish clears blockers and deploys all 3 Modern AI MCVs promptly");

        // Ally unit parked right beside AI's MCV: AI cannot kick ally, must relocate MCV & deploy
        d2k::GameWorld aw;
        d2k::MultiplayerMatchConfig mcfg{};
        mcfg.map_code = "4PLAY1";
        mcfg.random_seed = 888888u;
        mcfg.unit_count = 0;
        mcfg.use_modern_ai = true;
        mcfg.ai_difficulty = 2;
        mcfg.has_forced_alliances = true;
        for (int a = 0; a < 8; ++a) {
            for (int b = 0; b < 8; ++b) {
                mcfg.alliances[a][b] = ((a <= 1 && b <= 1) || a == b) ? 0u : 1u;  // side 0 & side 1 allied
            }
        }
        mcfg.slots[0] = {true, true, false, 0, 0, 1, 0, "Human"};
        mcfg.slots[1] = {true, false, false, 0, 1, 1, 1, "AllyAI"};
        mcfg.slots[2] = {true, false, false, 1, 2, 1, 2, "EnemyAI"};
        const bool aloaded = aw.load_multiplayer(data_dir, mcfg, gd, nullptr);
        bool ally_parked = false;
        if (aloaded) {
            for (const auto& u : aw.mission.units) {
                if (u.alive && u.side == 1 && u.type < gd.units.size() && gd.units[u.type].behavior == 6) {
                    const int bx = static_cast<int>(u.bf_x) + 1;
                    const int by = static_cast<int>(u.bf_y);
                    // Spawn an allied tank (side 0) right inside side 1 MCV's 3x3 footprint!
                    for (size_t ut = 0; ut < gd.units.size(); ++ut) {
                        if (!gd.units[ut].is_infantry && gd.units[ut].behavior == 0 && gd.units[ut].primary_weapon >= 0) {
                            ally_parked = (aw.spawn_unit(0, static_cast<int>(ut), bx, by, gd) != nullptr);
                            break;
                        }
                    }
                    break;
                }
            }
            for (int t = 0; t < 400; ++t) aw.step(gd, nullptr);
        }
        bool ally_ai_deployed = false;
        for (const auto& b : aw.mission.buildings) {
            if (b.alive && b.side == 1 && b.type < gd.buildings.size() && gd.buildings[b.type].behavior == 2) {
                ally_ai_deployed = true;
                break;
            }
        }
        check(aloaded && ally_parked && ally_ai_deployed,
              "builtin_ai: ally unit blocking MCV 3x3 triggers MCV relocation and clean ConYard deploy");
    }

    // 14. MP Lobby sync invariants: AI house selection, routine tweaks keep client choices/Accept, map switch keeps house/team, and race-free client edits
    {
        d2k::LockstepSession host, client;
        const bool hosted = host.host_room(d2k::MpTransportMode::DirectIp, "LobbyTest", "HostP0", 0, 0, "4PLAY1", 4, "", 0);
        const bool joined = hosted && client.join_direct_ip("127.0.0.1:" + std::to_string(host.bound_port()), "ClientP1", 2, 2);
        uint64_t t_ms = 100;
        auto pump_both = [&](int n = 12) {
            for (int i = 0; i < n; ++i) {
                t_ms += 25;
                host.pump_network(t_ms);
                client.pump_network(t_ms + 5);
                SDL_Delay(1);
            }
        };
        if (joined) pump_both(16);

        // Client chooses house=Ordos(2), color=3, spawn=1, team=B(2), and clicks Accept
        client.set_local_identity("ClientP1", 2, 3);
        client.client_set_start(1);
        client.client_set_team(2);
        client.client_toggle_accept();
        pump_both(16);

        // Host makes routine tweaks: AI count, AI house, AI start/team, AI mode/diff, crates, worms, credits/units/tech, host identity
        host.host_set_match_options("4PLAY1", 5, 6, 5500, 2, false, 2, 4);
        host.host_set_ai_mode(true, 2);
        host.host_set_ai_house(0, 1);     // Harkonnen
        host.host_set_ai_house(1, 0xFFu); // Random
        host.host_set_start(0, true, 3);
        host.host_set_team(0, true, 2);   // AI 0 on Team B
        host.set_local_identity("HostP0", 1, 0);
        pump_both(16);

        const bool routine_preserved =
            joined &&
            client.slots()[1].house == 2 &&
            client.slots()[1].colour == 3 &&
            client.slots()[1].spawn == 1 &&
            client.slots()[1].team == 2 &&
            client.slots()[1].accepted &&
            host.can_host_start() &&
            client.ai_house(0) == 1 &&
            client.ai_house(1) == 0xFFu;

        // Race-free edit: client changes team to A(1) & spawn to 2; simulate a stale host broadcast arriving BEFORE client's update reaches host
        host.host_set_ai_house(1, 0);  // host broadcasts before pumping client's upcoming packet
        client.client_set_team(1);
        client.client_set_start(2);
        // Pump ONLY client first so client receives the stale host broadcast while its edit is in-flight
        for (int i = 0; i < 4; ++i) {
            t_ms += 10;
            client.pump_network(t_ms);
            SDL_Delay(1);
        }
        const bool no_revert_in_flight = (client.slots()[1].team == 1 && client.slots()[1].spawn == 2);
        pump_both(16);
        const bool converged = (host.slots()[1].team == 1 && host.slots()[1].spawn == 2 &&
                                client.slots()[1].team == 1 && client.slots()[1].spawn == 2);

        // Map switch: clears spawns & resets Accept, while strictly preserving human house / colour / team
        client.client_toggle_accept();
        pump_both(12);
        const bool acc_before_map = host.can_host_start();
        host.host_set_match_options("2PLAY1", 5, 6, 5500, 1, false, 2, 4);
        pump_both(16);
        const bool map_switch_ok =
            acc_before_map &&
            !host.can_host_start() &&
            !client.slots()[1].accepted &&
            client.slots()[1].spawn == -1 &&
            client.slots()[1].house == 2 &&
            client.slots()[1].colour == 3 &&
            client.slots()[1].team == 1;

        check(routine_preserved && no_revert_in_flight && converged && map_switch_ok,
              "builtin_ai: MP lobby syncs AI house, preserves choices/Accept on tweaks, avoids stale revert, and keeps house/team on map switch");
        host.shutdown();
        client.shutdown();
    }
}

}  // namespace d2k_selftest
