#include "selftest/test_common.h"

namespace d2k_selftest {

// Roadmap 12: sound system, music filter, scoring, statistics, saved options
void run_suite_sound_score(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd) {
    // =========================================================================
    // Roadmap 12: original sound system (0x46eda0 / 0x46f210 / 0x46f540 / 0x46f820 / 0x46faa0), music
    //             filter (0x481700 / 0x8d4860), scoring (0x43ec70 / 0x43dcb0), statistics, saved options
    // =========================================================================
    {
        bool ok_pos = true, ok_ch = true, ok_ring = true, ok_voice = true, ok_mus = true, ok_score = true,
             ok_cnt = true, ok_opts = true;
        // --- positional volume 0x46f540: 50 on screen, max(5, 35 - 35 d / mapW) off screen, then * SFXVolume / 100
        {
            d2k::GameWorld pw;
            pw.mission.width = 64;
            pw.mission.height = 64;
            pw.listener_valid = true;
            pw.listener_cam_x = 10 * 32;     // view 20 x 12 tiles -> centre tile (10 + 10, 5 + 6)
            pw.listener_cam_y = 5 * 32;
            pw.listener_view_w = 20 * 32;
            pw.listener_view_h = 12 * 32;
            auto vol_at = [&](int tx, int ty, float sfx) {
                d2k::AudioEngine pa;
                pa.set_sfx_volume(sfx);
                pw.play_sfx_at(&pa, "EXPLHG1.WAV", tx * 32 + 16, ty * 32 + 16);
                return std::make_pair(pa.channel_volume(1), pa.channel_pan(1));
            };
            const auto in_scr = vol_at(20, 11, 1.0f);
            // F15: the tile column right of the view (dx = 10 = half_w) is still "on screen" by the tile test
            const auto edge = vol_at(30, 11, 1.0f);
            const auto off1 = vol_at(31, 11, 1.0f);    // dx = 11: 35 - 385 / 64 = 29, pan 0x80 - (0x40 - 704/64) = 0x4b
            const auto far_d = vol_at(20, 63, 1.0f);     // dy = 52: 35 - 1820 / 64 = 7
            const auto half = vol_at(20, 11, 0.5f);    // 50 * 50 / 100
            ok_pos = in_scr.first == 50 && in_scr.second == 0x40 && edge.first == 50 && off1.first == 29 &&
                     off1.second == 0x4b && far_d.first == 7 && half.first == 25;
            std::printf("  [Info] R12 pos: in=%d edge=%d off=%d/pan %d far=%d half=%d\n", in_scr.first, edge.first,
                        off1.first, off1.second, far_d.first, half.first);
        }
        // --- channels: 6 handles, positional only on ch1..5; 0x46f210 steals only a strictly quieter one (F14)
        {
            d2k::AudioEngine ca;
            ca.add_test_clip("LONG1.WAV", 22050 * 30);
            for (int i = 0; i < 5; ++i) ca.play_positional("LONG1.WAV", 0x40, 40);
            const bool five = ca.channel_playing(1) && ca.channel_playing(5) && !ca.channel_playing(0);
            const int eq = ca.play_on_channels("LONG1.WAV", 0x40, 40, 1, 5, 2);       // equal volume: no steal
            const int lo = ca.play_on_channels("LONG1.WAV", 0x40, 10, 1, 5, 2);       // quieter: no steal
            const int hi = ca.play_on_channels("LONG1.WAV", 0x40, 41, 1, 5, 2);       // louder: lowest quiet channel
            const int ui_steal = ca.play_on_channels("LONG1.WAV", 0x40, 5, 0, 5, 0);  // 0x4762f0 mode 0: ch0 is free
            const int ui_steal2 = ca.play_on_channels("LONG1.WAV", 0x40, 5, 0, 5, 0); // all busy: steals quietest
            ok_ch = five && eq == -1 && lo == -1 && hi == 1 && ui_steal == 0 && ui_steal2 == 0;
            std::printf("  [Info] R12 ch: five=%d eq=%d lo=%d hi=%d ui=%d/%d\n", five ? 1 : 0, eq, lo, hi, ui_steal, ui_steal2);
        }
        // --- request rings 0x46f820: non-forced only when both rings are empty; forced de-dup; 4 usable slots;
        //     cooldown against the clock; ring 1 first; MONEYTICK rules
        {
            d2k::AudioEngine ra;
            ra.add_test_clip("AI_A.AUD", 22050);
            ra.play_sample("AI_BUILD.AUD", false);
            ra.play_sample("AI_TRAIN.AUD", false);                     // ring not empty -> dropped
            const bool nf = ra.ring_count(0) == 1;
            ra.play_sample("AI_ULOST.AUD", true);
            ra.play_sample("AI_ULOST.AUD", true);                      // same ring holds it -> dropped
            ra.play_sample("AI_BLOST.AUD", true);
            ra.play_sample("AI_CAPT.AUD", true);
            ra.play_sample("AI_MWIN.AUD", true);                       // 5th entry: ring full (4 usable)
            const bool cap4 = ra.ring_count(0) == 4;
            ra.play_sample("AI_REINF.AUD", true, 0, 1);
            ra.step_headless_speech(0.0);                              // 0x46faa0: ring 1 first
            const bool prio = ra.channel_key(0) == "AI_REINF" && ra.voice_play_count("AI_REINF.AUD") == 1;
            ra.play_sample("AI_REINF.AUD", true, 0, 1);                // forced, the id ch0 plays -> dropped
            const bool same_ch0 = ra.ring_count(1) == 0;
            ra.clear_eva_queue();
            ra.set_sample_clock(1000);
            ra.play_sample("AI_ATACK.AUD", true, 300);
            ra.set_sample_clock(1299);
            ra.play_sample("AI_ATACK.AUD", true, 300);                 // 1000 + 300 > 1299 -> dropped
            const bool cd1 = ra.ring_count(0) == 1;
            ra.clear_eva_queue();
            ra.set_sample_clock(1300);
            ra.play_sample("AI_ATACK.AUD", true, 300);                 // 1300 is not < 1300 -> queued
            const bool cd2 = ra.ring_count(0) == 1;
            ra.clear_eva_queue();
            ra.step_headless_speech(100000.0);
            ra.play_sample("CASHTIK1.WAV", false, 15);
            ra.step_headless_speech(0.0);                              // MONEYTICK now on ch0
            ra.play_sample("AI_BUILD.AUD", false);                     // ch0 plays MONEYTICK -> dropped
            const bool mt1 = ra.ring_count(0) == 0 && ra.channel_key(0) == "CASHTIK1";
            ra.step_headless_speech(100000.0);
            ra.play_sample("AI_ULOST.AUD", true);
            ra.step_headless_speech(0.0);
            ra.set_sample_clock(5000);
            ra.play_sample("CASHTIK1.WAV", false, 15);                 // ch0 busy and the request is MONEYTICK
            const bool mt2 = ra.ring_count(0) == 0;
            ok_ring = nf && cap4 && prio && same_ch0 && cd1 && cd2 && mt1 && mt2;
            std::printf("  [Info] R12 ring: nf=%d cap4=%d prio=%d same=%d cd=%d/%d mt=%d/%d\n", nf, cap4, prio, same_ch0,
                        cd1, cd2, mt1, mt2);
        }
        // --- unit replies: ch0 request path, centred, SFXVolume; tick % 3; house > 2 -> the Ordos column (F8);
        //     EVA prefix house >= 2 -> O (F21); EVA arguments per sample (F9 / F10)
        {
            d2k::GameWorld vw;
            vw.load_mission(data_dir, "A1V1", gd, nullptr);
            int vtype = -1;
            for (size_t ti = 0; ti < gd.units.size() && vtype < 0; ++ti) {
                bool all = true;
                for (int k = 0; k < 3; ++k) all = all && gd.units[ti].select_voices[2][k] >= 0 && !gd.get_sample_name(gd.units[ti].select_voices[2][k]).empty();
                if (all && gd.units[ti].select_voices[2][0] != gd.units[ti].select_voices[2][1]) vtype = static_cast<int>(ti);
            }
            d2k::UnitEntity* vu = vtype >= 0 ? vw.spawn_unit(vw.player_side(), vtype, 20, 20, gd) : nullptr;
            bool col_ok = vu != nullptr;
            if (vu) {
                const uint8_t ps = vw.player_side();
                vw.mission.side_house[ps] = 4;
                for (uint32_t t = 0; t < 3; ++t) {
                    vw.tick = 30 + t;
                    std::string want = gd.get_sample_name(gd.units[vu->type].select_voices[2][(30 + t) % 3u]);
                    for (char& c : want) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                    if (!want.empty() && want.find('.') == std::string::npos) want += ".AUD";
                    col_ok = col_ok && (vw.resolve_unit_voice_clip(*vu, false, gd) == want);
                }
                d2k::AudioEngine va;
                va.set_sfx_volume(0.6f);
                vw.play_unit_voice(*vu, false, gd, &va);
                const bool queued = va.ring_count(0) == 1;
                va.step_headless_speech(0.0);
                col_ok = col_ok && queued && va.channel_pan(0) == 0x40 && va.channel_volume(0) == 60;
                d2k::AudioEngine ea;
                vw.mission.side_house[ps] = 3;
                vw.play_eva_voice("ULOST", &ea);                        // forced
                vw.play_eva_voice("BUILD", &ea);                        // non-forced: rings not empty -> dropped
                ea.step_headless_speech(0.0);
                col_ok = col_ok && ea.voice_play_count("OI_ULOST.AUD") == 1 && ea.ring_count(0) == 0;
                vw.mission.side_house[ps] = 0;
            }
            ok_voice = col_ok;
        }
        // --- music: 0x481700 whitelist, side id > 2 -> nothing (then 0x8d4810 any), Music=* random over all but
        //     SCORE / OPTIONS (0x8d4700 / 0x8d4980)
        {
            d2k::AudioEngine ma;
            ma.set_test_music_files({"AMBUSH", "ATREGAIN", "CUSTOM1", "HARK_BAT", "OPTIONS", "PLOTTING", "SCORE", "WAITGAME"});
            ma.set_player_house(0);
            const auto c0 = ma.combat_candidates();
            ma.set_player_house(1);
            const auto c1 = ma.combat_candidates();
            ma.set_player_house(4);
            const auto c4 = ma.combat_candidates();
            const bool wl = c0 == std::vector<std::string>{"AMBUSH", "ATREGAIN", "PLOTTING", "WAITGAME"} &&
                            c1 == std::vector<std::string>{"AMBUSH", "HARK_BAT", "PLOTTING", "WAITGAME"} && c4.empty() &&
                            !d2k::is_house_combat_track(0, "CUSTOM1") && !d2k::is_house_combat_track(3, "AMBUSH");
            ma.set_player_house(0);
            bool star_ok = true, saw_custom = false;
            ma.play_combat_music("*");
            star_ok = ma.music_random_all();
            for (int k = 0; k < 60; ++k) {
                const std::string nm = ma.current_track_name();
                if (nm == "SCORE" || nm == "OPTIONS") star_ok = false;
                if (nm == "CUSTOM1") saw_custom = true;
                ma.next_music_track();
            }
            ma.play_combat_music("");
            bool filt_ok = !ma.music_random_all();
            for (int k = 0; k < 40; ++k) {
                const std::string nm = ma.current_track_name();
                if (!d2k::is_house_combat_track(0, nm)) filt_ok = false;
                ma.next_music_track();
            }
            ma.set_player_house(5);
            ma.play_combat_music("");
            const std::string any = ma.current_track_name();
            ok_mus = wl && star_ok && saw_custom && filt_ok && any != "SCORE" && any != "OPTIONS" && !any.empty();
            std::printf("  [Info] R12 music: wl=%d star=%d custom=%d filt=%d any=%s\n", wl, star_ok, saw_custom, filt_ok, any.c_str());
        }
        // --- scoring: campaign pools over all live sides (0x43ec70, F16); skirmish / MP 0x43dcb0 (F17)
        {
            d2k::UiManager su;
            su.load_assets(data_dir, &gd);
            d2k::ScoreSummary cs{};
            cs.victory = true;
            cs.score_mult = 1.0f;
            cs.units_lost = 5;  cs.total_units_lost = 40;  cs.enemy_units_destroyed = 1;   // (40 - 5) * 150 / 40 = 131
            cs.bldgs_lost = 1;  cs.total_bldgs_lost = 3;   cs.enemy_bldgs_destroyed = 0;   // (3 - 1) * 100 / 3 = 66
            cs.spice_harvested = 300; cs.total_spice = 900;                               // 50 * 300 / 900 = 16
            su.begin_score_screen(cs);
            su.skip_score_anim();
            const int camp = su.compute_campaign_final_score();
            std::array<d2k::MpScoreSide, 8> ms{};
            ms[0] = {true, 10, 2, 1000, 5, 1, 0xff};
            ms[1] = {true, 20, 3, 500, 8, 2, 1};
            ms[2] = {true, 0, 0, 0, 0, 0, 0};
            std::array<int32_t, 8> sc{};
            std::vector<int> order;
            d2k::orig_43dcb0_mp_scores(ms, sc, order);
            const bool mp1 = sc[0] == 688 && sc[1] == 310 && sc[2] == 675 && order == std::vector<int>{0, 1, 2};
            ms[0].rank = 0; ms[1].rank = 0xff; ms[2].rank = 1;
            d2k::orig_43dcb0_mp_scores(ms, sc, order);
            const bool mp2 = order == std::vector<int>{1, 2, 0};
            ok_score = camp == 131 + 66 + 16 && mp1 && mp2;
            std::printf("  [Info] R12 score: camp=%d mp=%d/%d/%d order2=%d%d%d\n", camp, sc[0], sc[1], sc[2],
                        order.size() > 0 ? order[0] : -1, order.size() > 1 ? order[1] : -1, order.size() > 2 ? order[2] : -1);
        }
        // --- statistics: 0x49ca10 counts nothing; 0x46d6d0 -> 0x4563ef counts +0x24784 / +0x24878 of the new side;
        //     count_building_kill = +0x24a0c victim, +0x25418 / +0x24c94 killer
        {
            d2k::GameWorld kw;
            kw.load_mission(data_dir, "A1V1", gd, nullptr);
            {
                d2k::BuildingEntity b{};                                // an enemy building to capture
                b.id = kw.mission.next_entity_id++;
                b.side = static_cast<uint8_t>((kw.player_side() + 1u) & 7u);
                b.type = 1;
                b.tile_x = 40;
                b.tile_y = 40;
                b.x_fp = (40 * 32) << 16;
                b.y_fp = (40 * 32 + gd.buildings[1].y_pixel_offset) << 16;
                b.hp = b.max_hp = gd.buildings[1].max_hp;
                b.alive = true;
                kw.mission.buildings.push_back(b);
            }
            int bi = -1;
            for (size_t i = 0; i < kw.mission.buildings.size(); ++i) {
                const auto& b = kw.mission.buildings[i];
                if (b.alive && b.side != kw.player_side() && b.type < gd.buildings.size()) { bi = static_cast<int>(i); break; }
            }
            bool c_ok = bi >= 0;
            if (c_ok) {
                const uint8_t vs = kw.mission.buildings[static_cast<size_t>(bi)].side & 7u;
                const uint8_t ns = kw.player_side();
                const int bt = kw.mission.buildings[static_cast<size_t>(bi)].type;
                const int lost0 = kw.side_buildings_lost[vs], built0 = kw.side_buildings_built[ns];
                const int typ0 = kw.type_stats.bldgs_built[ns][static_cast<size_t>(bt)];
                const bool cap = d2k::origbldg::orig_46d6d0_capture(kw, gd, nullptr, bi, ns);
                c_ok = cap && kw.side_buildings_lost[vs] == lost0 && kw.side_buildings_built[ns] == built0 + 1 &&
                       kw.type_stats.bldgs_built[ns][static_cast<size_t>(bt)] == typ0 + 1;
                const uint32_t crc_a = kw.compute_sync_crc32();
                const int k0 = kw.side_enemy_bldgs_killed[ns];
                const int t0 = kw.type_stats.bldgs_killed[ns][static_cast<size_t>(bt) * 8u + vs];
                kw.count_building_kill(vs, ns, bt, true);
                c_ok = c_ok && kw.side_buildings_lost[vs] == lost0 + 1 && kw.side_enemy_bldgs_killed[ns] == k0 + 1 &&
                       kw.type_stats.bldgs_killed[ns][static_cast<size_t>(bt) * 8u + vs] == t0 + 1 &&
                       kw.compute_sync_crc32() != crc_a;
                kw.count_building_kill(vs, ns, bt, false);              // spice blast: victim only
                c_ok = c_ok && kw.side_buildings_lost[vs] == lost0 + 2 && kw.side_enemy_bldgs_killed[ns] == k0 + 1;
                int bj = -1;
                for (size_t i = 0; i < kw.mission.buildings.size(); ++i) {
                    const auto& b = kw.mission.buildings[i];
                    if (b.alive && b.bst != 0x11 && b.type < gd.buildings.size()) { bj = static_cast<int>(i); break; }
                }
                if (bj >= 0) {
                    const uint8_t s2 = kw.mission.buildings[static_cast<size_t>(bj)].side & 7u;
                    const int l2 = kw.side_buildings_lost[s2];
                    kw.kill_building(kw.mission.buildings[static_cast<size_t>(bj)], s2, gd, nullptr);   // event path
                    c_ok = c_ok && kw.side_buildings_lost[s2] == l2;
                }
            }
            ok_cnt = c_ok;
        }
        // --- saved options F20 (0x441550.c:27-31 / 0x4418b0.c:81-84): GameSpeed, ScrollRate, SFX, Music
        {
            d2k::GameWorld ow;
            ow.load_mission(data_dir, "A1V1", gd, nullptr);
            const std::string op = (std::filesystem::temp_directory_path() / "d2k_r12_opts.sav").string();
            d2k::SaveOptions so{55, 12, 40, 30};
            d2k::SaveOptions lo{};
            d2k::GameWorld ow2;
            const bool sv = d2k::save_game(op, ow, "r12", &so);
            const bool ld = sv && d2k::load_game(op, data_dir, gd, ow2, nullptr, &lo);
            const std::string op2 = (std::filesystem::temp_directory_path() / "d2k_r12_noopts.sav").string();
            d2k::SaveOptions lo2{};
            d2k::GameWorld ow3;
            const bool sv2 = d2k::save_game(op2, ow, "r12b");
            const bool ld2 = sv2 && d2k::load_game(op2, data_dir, gd, ow3, nullptr, &lo2);
            ok_opts = ld && lo.present && lo.game_speed == 55 && lo.scroll_rate == 12 && lo.sfx_volume == 40 &&
                      lo.music_volume == 30 && ld2 && !lo2.present;
            std::error_code ec;
            std::filesystem::remove(op, ec);
            std::filesystem::remove(op2, ec);
        }
        std::printf("  [Info] Roadmap12: pos=%d ch=%d ring=%d voice=%d music=%d score=%d counters=%d options=%d\n",
                    ok_pos, ok_ch, ok_ring, ok_voice, ok_mus, ok_score, ok_cnt, ok_opts);
        check(ok_pos && ok_ch && ok_ring && ok_voice && ok_mus && ok_score && ok_cnt && ok_opts,
              "Roadmap 12: 6-handle sound system (0x46f210/0x46f540/0x46f820/0x46faa0), music filter & Music=*, "
              "0x43ec70 / 0x43dcb0 scores, building statistics, saved options");
    }
}

}  // namespace d2k_selftest
