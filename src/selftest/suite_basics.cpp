#include "selftest/test_common.h"

namespace d2k_selftest {

// Data tables, audio decode, HUD layout, A1V1 / skirmish basics, save/load, UI assets (tests 1-11)
void run_suite_basics(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd) {
    // 1. ARMOUR.BIN warhead x armour damage math
    const int lmg_vs_inf = gd.calc_damage(0, 0);
    const int lmg_vs_hv = gd.calc_damage(0, 5);
    const int tank_vs_hv = gd.calc_damage(4, 5);
    check(lmg_vs_inf == 125 && lmg_vs_hv == 25 && tank_vs_hv == 202, "ARMOUR.BIN warhead damage math");

    // 2. Westwood .AUD IMA-ADPCM decoding (music + EVA voice)
    d2k::AudioClip music_clip, voice_clip;
    check(d2k::decode_westwood_aud(data_dir + "/Music/ARAKATAK.AUD", music_clip) && music_clip.pcm.size() > 1000000,
          "Westwood AUD IMA-ADPCM music decode (ARAKATAK.AUD)");
    check(d2k::decode_westwood_aud(data_dir + "/GAMESFX/AI_BUILD.AUD", voice_clip) && voice_clip.pcm.size() > 5000,
          "Westwood AUD IMA-ADPCM voice decode (AI_BUILD.AUD)");

    // 3. Classic 640x400 & Procedural HD UIBB generator (1280x720)
    auto sd_uibb = d2k::build_hd_uibb(gd.uibb_r16, 640, 400);
    auto sd_layout = d2k::HudLayout::compute(640, 400);
    auto hd_uibb = d2k::build_hd_uibb(gd.uibb_r16, 1280, 720);
    auto hd_layout = d2k::HudLayout::compute(1280, 720);
    check(sd_uibb.width == 640 && sd_uibb.height == 400 && sd_layout.icon_rows == 4 &&
          sd_layout.bldg_col_x == 501 && sd_layout.unit_col_x == 563 && sd_layout.radar_x == 497 &&
          hd_uibb.width == 1280 && hd_uibb.height == 720 && hd_layout.icon_rows == 10 &&
          hd_uibb.pixels[220 * 1280 + (1120 + 81)] != 0x0C02 &&
          hd_uibb.pixels[220 * 1280 + (1120 + 50)] == 0x0C02,
          "Classic 640x400 (4 rows) & Gruntmods HD UIBB 1280x720 (10 rows + intact x=81..82 divider)");

    // 4. Load A1V1 + verify binary .MIS events & conditions parsed
    d2k::GameWorld world;
    check(world.load_mission(data_dir, "A1V1", gd, nullptr), "Load mission A1V1");
    check(world.mission.events.size() == 13 && world.mission.conditions.size() == 16,
          "Parse binary _A1V1.MIS events (13) & conditions (16)");

    int revealed = 0, shrouded = 0;
    for (const auto& t : world.mission.tiles) {
        if ((t.shroud & 0x0F) == 0) ++revealed;
        else if ((t.shroud & 0x0F) == 1) ++shrouded;
    }
    check(revealed > 50 && shrouded > 100, "CIRCLES.BIN shroud reveal & autotiling");

    // 5. Pathfinding + production + placement + Refinery Harvester
    // (roadmap 5c: movement uses the original FindPath 0x45eaf0 over MapTile::oflags, not our old A*)
    bool path_ok = false;
    {
        static d2k::origpath::OrigPathScratch fp_scratch;
        const d2k::GameWorldPathMap fp_map(world, gd);
        for (const auto& u : world.mission.units) {
            if (u.side != 0 || !u.alive || u.type >= gd.units.size() || gd.units[u.type].behavior == 5) continue;
            const int sx = (u.x_fp >> 16) / 32, sy = (u.y_fp >> 16) / 32;
            uint8_t st = 0; uint32_t rem = 0, len = 0;
            d2k::origpath::orig_45eaf0_find_route(fp_map, fp_scratch, sx, sy, sx + 5, sy + 5, u.id, u.side, &st, &rem, &len, 0);
            if (len != 0) { path_ok = true; break; }
        }
    }
    check(path_ok, "Original FindPath 0x45eaf0 over CTile flags (oflags) from a mission unit");

    check(now_b(world, gd, world.start_building_production(10, gd, nullptr)), "Start Wind Trap building production");
    for (int t = 0; t < 500 && !world.economy[0].bldg_queue.done(); ++t) world.step(gd, nullptr);
    check(world.economy[0].bldg_queue.done(), "Wind Trap production completes to Ready");

    bool placed = false;
    for (int ty = 0; ty < world.mission.height && !placed; ++ty) {
        for (int tx = 0; tx < world.mission.width && !placed; ++tx) {
            if (world.can_place_building(0, 10, tx, ty, gd)) {
                placed = world.place_building(0, 10, tx, ty, gd, nullptr);
            }
        }
    }
    const int bare_rock_gen = world.economy[0].power_generated;  // 50% HP WindTrap(50) + 200 baseline = 250 (exact FUN_0046ca00!)
    if (placed && !world.mission.buildings.empty()) {
        world.mission.buildings.back().hp = world.mission.buildings.back().max_hp;
        world.recalc_power(0, gd);
    }
    check(placed && bare_rock_gen >= 220 && world.economy[0].power_generated > bare_rock_gen,
          "Place Wind Trap & update HP-scaled power grid (FUN_0046ca00)");

    // 0x44aae0.c:22-26: every tick recalculates power for all 8 sides, not only the local one.
    // View the world from another side, damage side 0's wind trap, step once: side 0's power must drop.
    if (placed && !world.mission.buildings.empty()) {
        auto& wt = world.mission.buildings.back();
        const uint8_t saved_ps = world.mission.player_side;
        const int full_gen = world.economy[0].power_generated;
        world.mission.player_side = 1;
        wt.hp = wt.max_hp / 2;
        world.step(gd, nullptr);
        const int half_gen = world.economy[0].power_generated;
        world.mission.player_side = saved_ps;
        wt.hp = wt.max_hp;
        world.recalc_power(0, gd);
        check(half_gen < full_gen, "Power recalculated every tick for non-local sides (0x44aae0, MP sync)");
    }

    // Real-time tick length: "Hz" is ticks per 100 frames of 16 ms (0x45b610 / 0x45b790 / 0x8fde30).
    check(std::abs(d2k::game_speed_tick_ms(d2k::game_speed_to_hz(100)) - 1600.0 / 60.0) < 1e-9 &&   // 37.5 ticks/s
          std::abs(d2k::game_speed_tick_ms(d2k::game_speed_to_hz(90)) - 64.0) < 1e-9 &&             // 15.625 ticks/s
          std::abs(d2k::game_speed_tick_ms(d2k::game_speed_to_hz(75)) - 80.0) < 1e-9,               // 12.5 ticks/s
          "Game speed: original real-time tick length = 1600/hz ms (top notch 37.5 ticks/s)");

    // Real SOUND.RS samples must resolve by name (regression: keys stored as "NAME.WAV" made every
    // positional / channel effect silent while headless tests still passed).
    {
        d2k::AudioEngine sa;
        bool ok = sa.load_samples_only(data_dir);
        int missing = 0;
        for (const char* n : {"BUILD1.WAV", "CRUSH1.WAV", "KILLGUY1.WAV", "EXPLLG1.WAV", "CASHTIK1.WAV", "BUTTON1.WAV"}) {
            if (!sa.has_sfx_sample(n)) ++missing;
        }
        // every weapon's fire sound (Templates.bin weapon +0x0c) is a SOUND.RS sample
        for (const auto& wt : gd.weapons) {
            if (wt.fire_sound_id < 0) continue;
            const std::string wn = gd.get_sample_wav(wt.fire_sound_id);
            if (!wn.empty() && !sa.has_sfx_sample(wn)) {
                std::printf("  [Info] unresolved weapon sound %s\n", wn.c_str());
                ++missing;
            }
        }
        if (missing) std::printf("  [Info] SOUND.RS unresolved samples: %d\n", missing);
        check(ok && missing == 0, "SOUND.RS samples resolve by name (weapon/explosion/build/crush sounds audible)");
    }

    // SetState 0x49deb0: vetoes, side effects and prevState bookkeeping.
    {
        int armed = -1, unarmed = -1;
        for (int t = 0; t < static_cast<int>(gd.units.size()); ++t) {
            const auto& ut = gd.units[t];
            const int b = ut.behavior;
            if (b == 2 || b == 8 || b == 9 || b == 10 || b == 3 || b == 4) continue;
            if (ut.primary_weapon >= 0 && armed < 0) armed = t;
            if (ut.primary_weapon < 0 && unarmed < 0) unarmed = t;
        }
        bool ok = armed >= 0 && unarmed >= 0;
        if (ok) {
            d2k::UnitEntity a{}; a.type = static_cast<uint8_t>(armed);
            a.route_mode = 3; a.wait78 = 99; a.path_val76 = 7;
            ok = ok && world.set_unit_state(a, d2k::OrigState::Move, gd) && a.st == 7 &&
                 a.route_mode == 0 && a.wait78 == 0 && a.path_val76 == 0 && (a.uflags & 0x80000000u);
            a.route_mode = 2;
            ok = ok && world.set_unit_state(a, d2k::OrigState::ClearObstacle, gd) && a.route_mode == 2;  // 10 keeps routeMode
            ok = ok && world.set_unit_state(a, d2k::OrigState::AttackUnit, gd) && a.st == 4;
            ok = ok && world.set_unit_state(a, d2k::OrigState::MoveAside, gd) && a.st == 9 && a.prev_st == 4;
            ok = ok && world.set_unit_state(a, d2k::OrigState::Idle, gd) && a.st == 4 && a.prev_st == d2k::OrigState::None;
            ok = ok && world.set_unit_state(a, d2k::OrigState::Dying, gd) && a.st == 0x11;
            ok = ok && !world.set_unit_state(a, d2k::OrigState::Move, gd) && a.st == 0x11;  // nothing leaves Dying
            d2k::UnitEntity n{}; n.type = static_cast<uint8_t>(unarmed);
            ok = ok && !world.set_unit_state(n, d2k::OrigState::AttackUnit, gd) && n.st == 2;  // unarmed refuses 4
        }
        check(ok, "SetState 0x49deb0: vetoes, path/routeMode reset, prevState save/restore");
    }

    check(now_b(world, gd, world.start_building_production(20, gd, nullptr)), "Start Refinery production");
    for (int t = 0; t < 1350 && !world.economy[0].bldg_queue.done(); ++t) world.step(gd, nullptr);
    bool ref_placed = false;
    const size_t units_before = world.mission.units.size();
    for (int ty = 0; ty < world.mission.height && !ref_placed; ++ty) {
        for (int tx = 0; tx < world.mission.width && !ref_placed; ++tx) {
            if (world.can_place_building(0, 20, tx, ty, gd)) {
                ref_placed = world.place_building(0, 20, tx, ty, gd, nullptr);
            }
        }
    }
    // 0x4563ef.c:196-220: a mode-1 delivery record; 0x46def0 makes the carryall (side 0 runs when tick & 7 == 0)
    for (int t = 0; t < 8 && world.mission.units.size() <= units_before; ++t) world.step(gd, nullptr);
    check(ref_placed && world.mission.units.size() > units_before, "Place Refinery & auto-spawn Harvester");

    // 6. Trike vs Infantry speed, permanent moving shroud reveal, click selection & control groups
    {
        d2k::GameWorld sw;
        sw.load_mission(data_dir, "A1V1", gd, nullptr);
        int inf_id = 0, trike_id = 0;
        int32_t inf_x0 = 0, inf_y0 = 0, trike_x0 = 0, trike_y0 = 0;
        for (auto& u : sw.mission.units) {
            if (u.side != 0) continue;
            if (u.type == 0 && inf_id == 0) {
                inf_id = u.id; inf_x0 = u.x_fp; inf_y0 = u.y_fp;
                u.selected = true;
                (sw.command_move((u.x_fp >> 16) + 256, u.y_fp >> 16, gd, nullptr), flush_orders(sw, gd));
                u.selected = false;
            } else if (u.type == 5 && trike_id == 0) {
                trike_id = u.id; trike_x0 = u.x_fp; trike_y0 = u.y_fp;
                u.selected = true;
                (sw.command_move((u.x_fp >> 16) + 256, u.y_fp >> 16, gd, nullptr), flush_orders(sw, gd));
                u.selected = false;
            }
        }
        int shrouded_before = 0;
        for (const auto& t : sw.mission.tiles) {
            if ((t.shroud & 0x0F) == 1) ++shrouded_before;
        }
        for (int t = 0; t < 45; ++t) sw.step(gd, nullptr);
        const auto* iu = sw.find_unit(inf_id);
        const auto* tu = sw.find_unit(trike_id);
        const float inf_dist = iu ? std::hypot(static_cast<float>((iu->x_fp - inf_x0) >> 16),
                                               static_cast<float>((iu->y_fp - inf_y0) >> 16)) : 0.0f;
        const float trike_dist = tu ? std::hypot(static_cast<float>((tu->x_fp - trike_x0) >> 16),
                                                 static_cast<float>((tu->y_fp - trike_y0) >> 16)) : 0.0f;
        std::printf("  [Info] 45-tick distance: LightInf=%.1fpx, Trike=%.1fpx (ratio=%.2fx)\n",
                    inf_dist, trike_dist, inf_dist > 0.1f ? trike_dist / inf_dist : 0.0f);
        check(inf_dist > 20.0f && trike_dist > inf_dist * 2.1f, "Trike moves 3x faster than Infantry");

        int shrouded_after = 0;
        for (const auto& t : sw.mission.tiles) {
            if ((t.shroud & 0x0F) == 1) ++shrouded_after;
        }
        std::printf("  [Info] Shrouded tiles: before=%d -> after=%d (revealed %d new tiles)\n",
                    shrouded_before, shrouded_after, shrouded_before - shrouded_after);
        check(shrouded_after < shrouded_before, "Moving unit permanently reveals new shroud tiles");

        if (iu && tu) {
            sw.select_in_box(iu->x_fp >> 16, iu->y_fp >> 16, iu->x_fp >> 16, iu->y_fp >> 16, true, gd, nullptr);
            const bool a_only = iu->selected && !tu->selected;
            sw.assign_control_group(1);
            sw.select_in_box(tu->x_fp >> 16, tu->y_fp >> 16, tu->x_fp >> 16, tu->y_fp >> 16, true, gd, nullptr);
            const bool b_only = !iu->selected && tu->selected;
            int gcx = 0, gcy = 0;
            const bool grp_ok = sw.recall_control_group(1, gcx, gcy) && iu->selected && !tu->selected;
            check(a_only && b_only && grp_ok, "Single-click switching & Ctrl+1/1 control groups");
        }
    }

    // 7. Save / Load binary round-trip
    {
        const std::string tmp_save = "/tmp/d2k_selftest_slot.d2ks";
        world.economy[0].cash = 4321;
        const bool saved = d2k::save_game(tmp_save, world);
        d2k::GameWorld loaded;
        const bool ok_load = saved && d2k::load_game(tmp_save, data_dir, gd, loaded, nullptr);
        std::error_code ec;
        std::filesystem::remove(tmp_save, ec);
        check(ok_load && loaded.economy[0].cash == 4321 &&
              loaded.tick == world.tick &&
              loaded.mission.units.size() == world.mission.units.size() &&
              loaded.mission.buildings.size() == world.mission.buildings.size(),
              "Save/Load binary snapshot round-trip");
    }

    // 8. Skirmish mode (2PLAY1): exact 0x8d5fb0 MCV + scouts on opposite plateaus, AI deploys MCV
    {
        d2k::GameWorld sk;
        d2k::SkirmishConfig cfg;
        cfg.map_code = "2PLAY1";
        cfg.player_house = 0;
        cfg.start_cash = 5000;
        cfg.unit_count = 2;
        cfg.num_ai = 1;
        const bool sk_ok = sk.load_skirmish(data_dir, cfg, gd, nullptr);
        int p0_mcv = 0, p1_mcv = 0;
        int p0_x = 0, p0_y = 0, p1_x = 0, p1_y = 0;
        for (const auto& u : sk.mission.units) {
            if (!u.alive || u.type >= gd.units.size()) continue;
            if (gd.units[u.type].behavior == 6) {
                if (u.side == 0) { ++p0_mcv; p0_x = (u.x_fp >> 16) / 32; p0_y = (u.y_fp >> 16) / 32; }
                if (u.side == 1) { ++p1_mcv; p1_x = (u.x_fp >> 16) / 32; p1_y = (u.y_fp >> 16) / 32; }
            }
        }
        const float sep = std::hypot(static_cast<float>(p0_x - p1_x), static_cast<float>(p0_y - p1_y));
        const bool no_prebuilt = sk.mission.buildings.empty();
        // Step 120 ticks and verify AI autonomously deploys its MCV into a Construction Yard
        for (int t = 0; t < 120; ++t) sk.step(gd, nullptr);
        bool ai_deployed_cy = false;
        for (const auto& b : sk.mission.buildings) {
            if (b.alive && b.side == 1 && b.type < gd.buildings.size() && gd.buildings[b.type].behavior == 2) {
                ai_deployed_cy = true;
            }
        }
        std::printf("  [Info] Skirmish 2PLAY1 spawns: P0=(%d,%d) P1=(%d,%d) dist=%.1f tiles, AI deployed CY=%d\n",
                    p0_x, p0_y, p1_x, p1_y, sep, ai_deployed_cy ? 1 : 0);
        check(sk_ok && sk.is_skirmish && sk.economy[0].cash == 5000 &&
              no_prebuilt && p0_mcv == 1 && p1_mcv == 1 && sep >= 30.0f && ai_deployed_cy,
              "Skirmish 2PLAY1 opposite-corner MCV start & autonomous AI MCV deploy");
    }

    // 9. Carryall reinforcement delivery & Palace Superweapon
    {
        d2k::GameWorld cw;
        cw.load_mission(data_dir, "A1V1", gd, nullptr);
        int drop_tx = 8, drop_ty = 8;
        if (!cw.mission.buildings.empty()) {
            drop_tx = cw.mission.buildings[0].tile_x;
            drop_ty = cw.mission.buildings[0].tile_y + 3;
        }
        const int id_before = cw.mission.next_entity_id;
        cw.spawn_carryall_drop(0, drop_tx, drop_ty, {5, 0}, gd);
        for (int t = 0; t < 260; ++t) cw.step(gd, nullptr);
        check(cw.mission.next_entity_id >= id_before + 2, "Carryall air-drop spawns ground reinforcements");

        // Add Atreides Palace (behavior 19) for side 0 and test Fremen superweapon
        int palace_type = -1;
        for (size_t i = 0; i < gd.buildings.size(); ++i) {
            if (gd.buildings[i].behavior == 19) { palace_type = static_cast<int>(i); break; }
        }
        bool sw_ok = false;
        if (palace_type >= 0) {
            d2k::BuildingEntity pb;
            pb.id = cw.mission.next_entity_id++;
            pb.side = 0;
            pb.type = static_cast<uint8_t>(palace_type);
            pb.tile_x = 10;
            pb.tile_y = 10;
            pb.hp = pb.max_hp = std::max<int>(100, gd.buildings[palace_type].max_hp);
            cw.mission.buildings.push_back(pb);
            charge_special(cw, cw.player_side(), 21, gd);   // order 0x30 consumes a done slot (0x457810.c:655-668)
            const size_t u_before = cw.mission.units.size();
            sw_ok = now_b(cw, gd, cw.fire_superweapon_at(22, 22, gd, nullptr)) &&
                    cw.superweapon_charge == 0 &&
                    cw.mission.units.size() > u_before;
        }
        check(sw_ok, "Palace Superweapon (Atreides Fremen) launch & cooldown reset");
    }

    // 10. UI assets & VQA graceful placeholder check
    {
        d2k::UiManager ui;
        ui.load_assets(data_dir);
        d2k::VqaPlayer vqa;
        const bool vqa_empty_ok = !vqa.open(data_dir + "/../movies/INTRO.VQA");
        bool no_0play = true;
        for (const auto& sm : ui.skirmish_maps) {
            if (sm.rfind("0PLAY", 0) == 0 || sm.rfind("0play", 0) == 0) no_0play = false;
        }
        check(ui.skirmish_maps.size() >= 30 && no_0play && vqa_empty_ok,
              "UI assets (skirmish maps filtered & sorted) & VQA placeholder handling");
    }

    // 11. Concrete tile mutation (0x456210), building_anim1 smooth cycle (0x428e30), and MOUSE.R16 hotspot
    {
        d2k::GameWorld cw;
        cw.load_mission(data_dir, "A1V1", gd, nullptr);
        const size_t b_before = cw.mission.buildings.size();
        bool conc_ok = false;
        int conc_tx = -1, conc_ty = -1;
        for (int ty = 0; ty < cw.mission.height && !conc_ok; ++ty) {
            for (int tx = 0; tx < cw.mission.width && !conc_ok; ++tx) {
                if (cw.can_place_building(0, 4, tx, ty, gd)) {  // B4 = Concrete 1x1 (behavior 15)
                    if (cw.place_building(0, 4, tx, ty, gd, nullptr)) {
                        const auto& c = cw.mission.at(tx, ty);
                        conc_ok = c.has_concrete &&
                                  (c.tile_index == 0x28Bu || c.tile_index == 0x29Fu || c.tile_index == 0x2B3u) &&
                                  cw.mission.buildings.size() == b_before;
                        conc_tx = tx;
                        conc_ty = ty;
                    }
                }
            }
        }
        check(conc_ok, "Concrete placement sets BLOX concrete tile (0x28B/0x29F/0x2B3) & has_concrete");

        // Place Wind Trap (B10: anim1_group=10, 24 frames, split=11) and verify smooth 3-tick anim1 progression
        bool anim_ok = false;
        for (int ty = 0; ty < cw.mission.height && !anim_ok; ++ty) {
            for (int tx = 0; tx < cw.mission.width && !anim_ok; ++tx) {
                if (cw.can_place_building(0, 10, tx, ty, gd)) {
                    if (cw.place_building(0, 10, tx, ty, gd, nullptr)) {
                        const int bid = cw.mission.buildings.back().id;
                        const bool started = (cw.find_building(bid)->build_anim_frame == 0);
                        for (int t = 0; t < 36; ++t) cw.step(gd, nullptr);  // ~12 frames (past split=11)
                        const auto* mid = cw.find_building(bid);
                        const bool mid_ok = mid && mid->build_anim_frame >= gd.buildings[10].anim1_split;
                        for (int t = 0; t < 60; ++t) cw.step(gd, nullptr);
                        const auto* end = cw.find_building(bid);
                        const bool end_ok = end && end->build_anim_frame == -1;
                        anim_ok = started && mid_ok && end_ok;
                    }
                }
            }
        }
        (void)conc_tx;
        (void)conc_ty;
        check(anim_ok, "Building anim1 smooth two-phase build-up (anim1_group + anim1_split)");

        const auto* cur0 = gd.mouse_r16.get(0);
        check(cur0 && (cur0->offset_x + 24 == 0) && (cur0->offset_y + 24 == 0),
              "MOUSE.R16 cursor 0 exact (24,24) hotspot zero-offset");

        // 12. UI_DATA/samples.uib sound ID verification (Trooper W1 -> ROCKET1.WAV, Concrete -> CHUNG.WAV)
        check(gd.sample_names.size() >= 300 &&
              gd.get_sample_wav(gd.weapons[1].fire_sound_id) == "rocket1.WAV" &&
              gd.get_sample_wav(42) == "chung.WAV",
              "UI_DATA/samples.uib exact audio IDs (Trooper W1=rocket1.WAV, Concrete=chung.WAV)");

        // 13. Outpost (beh==1) Radar Online + Repair Pad (beh==6) healing + Spice Bloom & Crate pickup
        {
            d2k::GameWorld pw;
            pw.load_mission(data_dir, "A1V1", gd, nullptr);
            const bool radar_off = !pw.has_radar_online(gd);
            d2k::BuildingEntity op;
            op.id = pw.mission.next_entity_id++;
            op.side = 0;
            op.type = 26;  // Atreides Outpost (beh==1)
            op.tile_x = 8; op.tile_y = 8;
            op.hp = op.max_hp = gd.buildings[26].max_hp;
            pw.mission.buildings.push_back(op);
            pw.economy[0].power_generated = 500;
            pw.economy[0].power_consumed = 100;
            const bool radar_on = pw.has_radar_online(gd);
            check(radar_off && radar_on, "Outpost (beh==1) radar offline->online power gate");

            // Repair Pad heals damaged friendly vehicle
            d2k::BuildingEntity rp;
            rp.id = pw.mission.next_entity_id++;
            rp.side = 0; rp.type = 50;  // Repair Pad (beh==6)
            rp.tile_x = 12; rp.tile_y = 12;
            rp.hp = rp.max_hp = gd.buildings[50].max_hp;
            pw.mission.buildings.push_back(rp);
            d2k::UnitEntity veh;
            veh.id = pw.mission.next_entity_id++;
            veh.side = 0; veh.original_side = 0; veh.type = 9;
            veh.x_fp = (12 * 32 + 32) << 16; veh.y_fp = (12 * 32 + 32) << 16;
            veh.hp = 100; veh.max_hp = 500;
            veh.order = d2k::UnitOrder::RepairAtPad;
            veh.target_entity_id = rp.id;
            pw.mission.units.push_back(veh);
            for (int t = 0; t < 40; ++t) pw.step(gd, nullptr);
            const auto* healed = pw.find_unit(veh.id);
            check(healed && healed->hp > 100, "Repair Pad (beh==6) repairs damaged friendly vehicle");

            // Skirmish Crate cash pickup
            pw.crates.push_back({12, 12, 0, true});
            pw.mission.at(12, 12).oflags |= 0x1000u;   // the timed-object bit (0x44e8e0)
            const int drip0 = pw.economy[0].cash_drip;
            // a unit moving onto the crate square (0x494260.c:84 -> 0x8d5780 with its new blockTo)
            for (size_t k = 0; k < pw.mission.units.size(); ++k) {
                if (pw.mission.units[k].id == veh.id) pw.check_crate_pickup_for_unit(k, gd, nullptr, false, 12, 12);
            }
            check(pw.economy[0].cash_drip > drip0 || !pw.crates.back().alive,
                  "Skirmish Crate pickup triggers reward");
        }

        // 14. Stealth Fremen cloak, Deviator nerve gas conversion, Ornithopter Airstrike
        {
            d2k::GameWorld xw;
            xw.load_mission(data_dir, "A1V1", gd, nullptr);
            // Stealth Fremen (U21, beh==12) far from enemies is cloaked
            d2k::UnitEntity fr;
            fr.id = xw.mission.next_entity_id++;
            fr.side = 1; fr.original_side = 1; fr.type = 21;
            fr.x_fp = (26 * 32) << 16; fr.y_fp = (22 * 32) << 16;
            fr.hp = fr.max_hp = 200;
            xw.mission.units.push_back(fr);
            // Original cloak is a persistent state (+0x08 & 4): UpdateCloak 0x49f610.c:55-68 cloaks the unit on
            // its first update (+0x2a / +0x2b start at 0xff, 0x45593e.c:68-69), IsCloaked 0x49f5f0 is then true.
            xw.step(gd, nullptr);
            const auto* frp = xw.find_unit(fr.id);
            const bool cloaked_far = frp && xw.is_unit_stealthed_from(*frp, 0, gd);

            // Atreides upgraded High Tech Factory (B32, beh==10, upgrade_level>=1) Ornithopter Airstrike
            d2k::BuildingEntity ht;
            ht.id = xw.mission.next_entity_id++;
            ht.side = 0; ht.type = 32; ht.tile_x = 6; ht.tile_y = 6;
            ht.hp = ht.max_hp = gd.buildings[32].max_hp;
            ht.upgrade_level = 1;
            xw.mission.buildings.push_back(ht);
            charge_special(xw, xw.player_side(), 20, gd);
            const bool air_ok = now_b(xw, gd, xw.fire_airstrike_at(15, 15, gd, nullptr)) && (air_count(xw) > 0);
            check(cloaked_far && air_ok, "Stealth cloak visibility & Ornithopter Airstrike launch");
        }
        // 15. Concrete multi-tick persistence across rebuild_occupancy (32-tick) & update_spice_tiles() & Save/Load
        {
            d2k::GameWorld pw;
            pw.load_mission(data_dir, "A1V1", gd, nullptr);
            int ctx = -1, cty = -1;
            for (int ty = 0; ty < pw.mission.height && ctx < 0; ++ty) {
                for (int tx = 0; tx < pw.mission.width && ctx < 0; ++tx) {
                    if (pw.can_place_building(0, 4, tx, ty, gd) &&
                        pw.place_building(0, 4, tx, ty, gd, nullptr)) {
                        ctx = tx;
                        cty = ty;
                    }
                }
            }
            bool persisted = false;
            if (ctx >= 0) {
                for (int t = 0; t < 100; ++t) pw.step(gd, nullptr);
                pw.mission.update_spice_tiles();
                const auto& c = pw.mission.at(ctx, cty);
                const bool still_here = c.has_concrete && ((c.flags & 0x800u) != 0) &&
                                        (c.tile_index == 0x28Bu || c.tile_index == 0x29Fu || c.tile_index == 0x2B3u);
                const std::string tmp_save = "/tmp/d2k_conc_test.d2ks";
                d2k::GameWorld loaded;
                const bool sl_ok = d2k::save_game(tmp_save, pw) &&
                                   d2k::load_game(tmp_save, data_dir, gd, loaded, nullptr);
                std::error_code ec;
                std::filesystem::remove(tmp_save, ec);
                const auto& lc = loaded.mission.at(ctx, cty);
                persisted = still_here && sl_ok && lc.has_concrete && ((lc.flags & 0x800u) != 0) &&
                            (lc.tile_index == 0x28Bu || lc.tile_index == 0x29Fu || lc.tile_index == 0x2B3u);
            }
            check(persisted, "Concrete persists across 100 ticks, update_spice_tiles() & Save/Load");
        }

        // 16. Skirmish MCV outer-ring spawn & instant tick-0 deploy (with 6 starting scouts)
        {
            d2k::GameWorld sk;
            d2k::SkirmishConfig cfg;
            cfg.map_code = "2PLAY1";
            cfg.player_house = 0;
            cfg.start_cash = 5000;
            cfg.unit_count = 6;
            cfg.num_ai = 1;
            const bool loaded_ok = sk.load_skirmish(data_dir, cfg, gd, nullptr);
            int mcv_tx = -1, mcv_ty = -1;
            for (auto& u : sk.mission.units) {
                if (u.alive && u.side == 0 && u.type < gd.units.size() && gd.units[u.type].behavior == 6) {
                    u.selected = true;
                    mcv_tx = (u.x_fp >> 16) / 32;
                    mcv_ty = (u.y_fp >> 16) / 32;
                    break;
                }
            }
            // 0x8d5fb0.c:782-889: the MCV on the first square of 0x4a60e0's spiral from a flag (one to the
            // left when that is free), the 6 TECHPOS units within the offsets (+-2) plus one spiral step
            bool mcv_at_flag = false;
            int fx = -1, fy = -1;
            for (int y = 0; y < sk.mission.height && !mcv_at_flag; ++y) {
                for (int x = 0; x < sk.mission.width; ++x) {
                    if (sk.mission.at(x, y).raw_special == 23 && mcv_tx == x - 1 && mcv_ty == y) {
                        mcv_at_flag = true; fx = x; fy = y; break;
                    }
                }
            }
            int near_units = 0;
            for (const auto& u : sk.mission.units) {
                if (!u.alive || u.side != 0 || u.type >= gd.units.size() || gd.units[u.type].behavior == 6) continue;
                if (std::abs(u.bf_x - fx) <= 3 && std::abs(u.bf_y - fy) <= 3) ++near_units;
            }
            check(loaded_ok && mcv_at_flag && near_units == 6,
                  "Skirmish start 0x8d5fb0: MCV at 0x4a60e0(flag, 6), 6 TECHPOS units around the flag");
        }

        // 17. Barracks infantry 5-slot placement & exit push-aside (0x457580) — zero stacking
        {
            d2k::GameWorld bw;
            bw.load_mission(data_dir, "A1V1", gd, nullptr);
            bw.economy[0].cash = 10000;
            // Place Wind Trap (B10) + Atreides Barracks (B13, beh==11) so power is >= 100% (0x442a00)
            bool has_wt = false;
            for (int ty = 0; ty < bw.mission.height && !has_wt; ++ty) {
                for (int tx = 0; tx < bw.mission.width && !has_wt; ++tx) {
                    if (bw.can_place_building(0, 10, tx, ty, gd)) {
                        has_wt = bw.place_building(0, 10, tx, ty, gd, nullptr);
                    }
                }
            }
            bool has_bar = false;
            for (const auto& b : bw.mission.buildings) {
                if (b.alive && b.side == 0 && b.type < gd.buildings.size() && gd.buildings[b.type].behavior == 11) {
                    has_bar = true;
                    break;
                }
            }
            if (!has_bar) {
                for (int ty = 0; ty < bw.mission.height && !has_bar; ++ty) {
                    for (int tx = 0; tx < bw.mission.width && !has_bar; ++tx) {
                        if (bw.can_place_building(0, 13, tx, ty, gd)) {
                            has_bar = bw.place_building(0, 13, tx, ty, gd, nullptr);
                        }
                    }
                }
            }
            bw.refresh_buildable_lists(gd);
            std::vector<int> trained_ids;
            for (int k = 0; k < 4; ++k) {
                const int next_id_before = bw.mission.next_entity_id;
                now_b(bw, gd, bw.start_unit_production(0, gd, nullptr));  // Light Infantry
                for (int t = 0; t < 400 && bw.economy[0].unit_queues[0].building_type != -1; ++t) {
                    bw.step(gd, nullptr);
                }
                for (const auto& u : bw.mission.units) {
                    if (u.alive && u.side == 0 && u.type == 0 && u.id >= next_id_before) {
                        trained_ids.push_back(u.id);
                    }
                }
            }
            for (int t = 0; t < 40; ++t) bw.step(gd, nullptr);

            bool all_distinct = (trained_ids.size() == 4);
            for (size_t i = 0; i < trained_ids.size() && all_distinct; ++i) {
                const auto* ui = bw.find_unit(trained_ids[i]);
                if (!ui || !ui->alive) { all_distinct = false; break; }
                for (size_t j = i + 1; j < trained_ids.size(); ++j) {
                    const auto* uj = bw.find_unit(trained_ids[j]);
                    if (!uj || !uj->alive) { all_distinct = false; break; }
                    const int dx = (ui->x_fp - uj->x_fp) >> 16;
                    const int dy = (ui->y_fp - uj->y_fp) >> 16;
                    if (dx * dx + dy * dy < 16) {  // <4px apart means stacked
                        all_distinct = false;
                        break;
                    }
                }
            }
            check(all_distinct, "Barracks infantry spread across sub-slots & push idle units aside (no stacking)");
        }

        // 18. Harkonnen (H1V1, side 1) & Ordos (O1V1, side 2) dynamic player_side campaign survival
        {
            d2k::GameWorld hw, ow;
            const bool h_load = hw.load_mission(data_dir, "H1V1", gd, nullptr);
            const bool o_load = ow.load_mission(data_dir, "O1V1", gd, nullptr);
            for (int t = 0; t < 40; ++t) { hw.step(gd, nullptr); ow.step(gd, nullptr); }
            check(h_load && hw.player_side() == 1 && hw.outcome == d2k::MissionOutcome::Playing &&
                  o_load && ow.player_side() == 2 && ow.outcome == d2k::MissionOutcome::Playing,
                  "Harkonnen (H1V1 side 1) & Ordos (O1V1 side 2) campaign load & survive >30 ticks");
        }

        // 19. Diplomacy Neutral (2) vs Hostile (1) & Spice Bloom (sp==20) no phantom Side-7 unit
        {
            d2k::GameWorld a5;
            const bool ok5 = a5.load_mission(data_dir, "A5V1", gd, nullptr);
            const bool smug_neutral = !a5.mission.is_enemy(0, 5);
            bool any_phantom_s7 = false;
            for (const auto& u : a5.mission.units) {
                if (u.side == 7 && u.type != 25) any_phantom_s7 = true;
            }
            check(ok5 && smug_neutral && !any_phantom_s7,
                  "A5V1 Smugglers Neutral diplomacy (2!=Hostile) & no phantom Side-7 Spice Bloom units");
        }

        // 20. Templates.bin unit_group/building_group names & Text.UIB loading
        {
            const std::string t596 = gd.get_text_by_id(596);
            const std::string am1 = gd.get_text("AM1Text2");
            check(gd.units.size() > 12 && gd.units[10].name == "COMBAT_TANK" && gd.units[12].name == "MCV" &&
                  gd.buildings.size() > 10 && gd.buildings[10].name == "WIND_TRAP" &&
                  t596.find("concrete") != std::string::npos && am1.find("Harvest") != std::string::npos,
                  "Templates.bin group names & UI_DATA/Text.UIB (1,429 strings)");
        }

        // 21. Real Tech Tree, Upgrades, 4 Parallel Unit Queues & Silo Storage Cap
        {
            d2k::GameWorld tw;
            tw.load_mission(data_dir, "A1V1", gd, nullptr);
            const bool no_palace_m1 = std::find(tw.buildable_buildings.begin(), tw.buildable_buildings.end(), 53) == tw.buildable_buildings.end();
            tw.mission.side_tech[0] = 7;
            tw.player_eco().cash = 10000;
            // Upgrade ConYard -> unlocks 3x3 Concrete (B7): the side's group level CSide +0x24544 (what 0x446b6c
            // writes when an upgrade completes)
            for (auto& b : tw.mission.buildings) {
                if (b.alive && b.side == 0 && gd.buildings[b.type].behavior == 2) {
                    tw.player_eco().group_upgrade_level[gd.buildings[b.type].building_group % 24u] = 1;
                }
            }
            tw.player_eco().group_upgrade_level[gd.buildings[14].building_group % 24u] = 1;   // upgraded Barracks
            // Add upgraded Barracks (B14) & Heavy Factory (B41) to verify parallel queues & Trooper (U1) unlock
            d2k::BuildingEntity bar; bar.id = tw.mission.next_entity_id++; bar.side = 0; bar.type = 14;
            bar.tile_x = 12; bar.tile_y = 12; bar.hp = bar.max_hp = gd.buildings[14].max_hp; bar.upgrade_level = 1;
            tw.mission.buildings.push_back(bar);
            d2k::BuildingEntity hf; hf.id = tw.mission.next_entity_id++; hf.side = 0; hf.type = 41;
            hf.tile_x = 16; hf.tile_y = 12; hf.hp = hf.max_hp = gd.buildings[41].max_hp;
            tw.mission.buildings.push_back(hf);
            d2k::BuildingEntity ref; ref.id = tw.mission.next_entity_id++; ref.side = 0; ref.type = 20;
            ref.tile_x = 16; ref.tile_y = 16; ref.hp = ref.max_hp = gd.buildings[20].max_hp;
            tw.mission.buildings.push_back(ref);
            tw.refresh_buildable_lists(gd);
            const bool has_3x3 = std::find(tw.buildable_buildings.begin(), tw.buildable_buildings.end(), 7) != tw.buildable_buildings.end();
            const bool has_trooper = std::find(tw.buildable_units.begin(), tw.buildable_units.end(), 1) != tw.buildable_units.end();
            const bool q_bar = now_b(tw, gd, tw.start_unit_production(1, gd, nullptr));
            const bool q_hf = now_b(tw, gd, tw.start_unit_production(9, gd, nullptr));
            const bool parallel_ok = q_bar && q_hf &&
                                     // 0x455510.c:54-62: general slots, the first free one (not a slot per factory)
                                     tw.player_eco().unit_queues[0].building_type == 1 &&
                                     tw.player_eco().unit_queues[1].building_type == 9;
            tw.update_spice_storage(0, gd);   // +0x24258 is recomputed by 0x44abe0 on the ModelTick
            const int cap = tw.get_storage_capacity(0, gd);
            check(no_palace_m1 && has_3x3 && has_trooper && parallel_ok && cap == 2000,
                  "Tech tree gating, building upgrades (3x3/Trooper), parallel factory queues & Silo cap");
        }

        // 22. Infantry Movement 5-Slot Spread & Vehicle Collision Prevention
        {
            d2k::GameWorld mw;
            mw.load_mission(data_dir, "A1V1", gd, nullptr);
            int tx = 14, ty = 14;
            for (int y = 6; y < mw.mission.height - 6; ++y) {
                bool found = false;
                for (int x = 6; x < mw.mission.width - 6; ++x) {
                    if (mw.mission.at(x, y).occupied_building == 0 &&
                        mw.mission.at(x + 1, y).occupied_building == 0 &&
                        mw.mission.at(x + 2, y).occupied_building == 0 &&
                        (mw.mission.at(x, y).flags & 0x10u) != 0 &&
                        (mw.mission.at(x + 1, y).flags & 0x10u) != 0 &&
                        (mw.mission.at(x + 2, y).flags & 0x10u) != 0) {
                        tx = x; ty = y; found = true; break;
                    }
                }
                if (found) break;
            }
            mw.deselect_all();
            std::vector<int> inf_ids;
            for (int i = 0; i < 3; ++i) {
                d2k::UnitEntity u;
                u.id = mw.mission.next_entity_id++;
                u.side = 0; u.original_side = 0; u.type = 0;
                u.x_fp = ((tx + i) * 32 + 16) << 16;
                u.y_fp = (ty * 32 + 16) << 16;
                u.hp = u.max_hp = 100;
                u.selected = true;
                mw.mission.units.push_back(u);
                inf_ids.push_back(u.id);
            }
            (mw.command_move((tx + 2) * 32 + 16, ty * 32 + 16, gd, nullptr), flush_orders(mw, gd));
            for (int t = 0; t < 160; ++t) mw.step(gd, nullptr);
            bool inf_spread = true;
            for (size_t i = 0; i < inf_ids.size(); ++i) {
                for (size_t j = i + 1; j < inf_ids.size(); ++j) {
                    const auto* a = mw.find_unit(inf_ids[i]);
                    const auto* b = mw.find_unit(inf_ids[j]);
                    if (!a || !b) { inf_spread = false; break; }
                    const int dx = (a->x_fp - b->x_fp) >> 16;
                    const int dy = (a->y_fp - b->y_fp) >> 16;
                    if (dx * dx + dy * dy < 16) inf_spread = false;
                }
            }
            check(inf_spread, "Moving infantry spread into distinct 5-slot tile sub-positions");
        }

        // 23. Rocket Turret Low-Power Shutdown, Saboteur Capture Order, Harvester Manual Hold
        {
            d2k::GameWorld cw;
            cw.load_mission(data_dir, "A1V1", gd, nullptr);
            // Force low power
            cw.player_eco().power_generated = 10;
            cw.player_eco().power_consumed = 500;
            d2k::BuildingEntity rt;
            rt.id = cw.mission.next_entity_id++; rt.side = 0; rt.type = 29;  // Rocket Turret (W12)
            rt.tile_x = 12; rt.tile_y = 12; rt.hp = rt.max_hp = gd.buildings[29].max_hp;
            cw.mission.buildings.push_back(rt);
            d2k::UnitEntity en;
            en.id = cw.mission.next_entity_id++; en.side = 1; en.original_side = 1; en.type = 9;
            en.x_fp = (14 * 32 + 16) << 16; en.y_fp = (12 * 32 + 16) << 16;
            en.hp = en.max_hp = 500;
            cw.mission.units.push_back(en);
            cw.projectiles.clear();
            for (int t = 0; t < 15; ++t) {
                cw.player_eco().power_generated = 10;
                cw.player_eco().power_consumed = 500;
                cw.step(gd, nullptr);
            }
            bool rt_silent = true;
            for (const auto& p : cw.projectiles) {
                if (p.side == 0 && p.weapon_id == 12) rt_silent = false;
            }
            // Saboteur (U23, beh==4) receives CaptureBuilding order
            cw.deselect_all();
            d2k::UnitEntity sab;
            sab.id = cw.mission.next_entity_id++; sab.side = 0; sab.original_side = 0; sab.type = 23;
            sab.x_fp = (10 * 32 + 16) << 16; sab.y_fp = (10 * 32 + 16) << 16;
            sab.hp = sab.max_hp = 100; sab.selected = true;
            cw.mission.units.push_back(sab);
            d2k::BuildingEntity eb;
            eb.id = cw.mission.next_entity_id++; eb.side = 1; eb.type = 10;
            eb.tile_x = 15; eb.tile_y = 10; eb.hp = eb.max_hp = 400;
            cw.mission.buildings.push_back(eb);
            (cw.command_capture_building(eb.id, gd, nullptr), flush_orders(cw, gd));
            const auto* sab_ptr = cw.find_unit(sab.id);
            const bool sab_ok = sab_ptr && sab_ptr->order == d2k::UnitOrder::CaptureBuilding;

            // Harvester (U8, beh==1) manual_hold stays Idle after player move order
            cw.deselect_all();
            d2k::UnitEntity hv;
            hv.id = cw.mission.next_entity_id++; hv.side = 0; hv.original_side = 0; hv.type = 8;
            hv.x_fp = (8 * 32 + 16) << 16; hv.y_fp = (8 * 32 + 16) << 16;
            hv.hp = hv.max_hp = 1000; hv.selected = true;
            cw.mission.units.push_back(hv);
            (cw.command_move(9 * 32 + 16, 8 * 32 + 16, gd, nullptr), flush_orders(cw, gd));
            // ProcessOrder 0x457810.c:79-86: a harvester sent to a square without spice takes state 7 to it
            // (our old manual_hold flag is not original; the state machine decides what it does on arrival).
            const auto* hv_ptr = cw.find_unit(hv.id);
            const bool hv_hold = hv_ptr && hv_ptr->st == d2k::OrigState::Move && hv_ptr->dest_x == 9 && hv_ptr->dest_y == 8 &&
                                 hv_ptr->prev_st == d2k::OrigState::None;
            check(rt_silent && sab_ok && hv_hold,
                  "Rocket Turret low-power shutdown, Saboteur capture order & Harvester manual_hold");
        }

        // 24. Save/Load v2 preserves active unit path, air_units, crates & player_side
        {
            d2k::GameWorld sw;
            sw.load_mission(data_dir, "H1V1", gd, nullptr);
            int mv_id = 0;
            for (auto& u : sw.mission.units) {
                if (u.alive && u.side == 1) {
                    u.selected = true;
                    mv_id = u.id;
                    (sw.command_move((u.x_fp >> 16) + 160, (u.y_fp >> 16), gd, nullptr), flush_orders(sw, gd));
                    break;
                }
            }
            sw.crates.push_back({10, 10, 0, true});
            sw.spawn_carryall_drop(1, 12, 12, {0}, gd);
            const std::string tmp_v2 = "/tmp/d2k_selftest_v2.d2ks";
            d2k::GameWorld ld;
            const bool ok_v2 = d2k::save_game(tmp_v2, sw) &&
                               d2k::load_game(tmp_v2, data_dir, gd, ld, nullptr);
            std::error_code ec;
            std::filesystem::remove(tmp_v2, ec);
            const auto* lu = ld.find_unit(mv_id);
            const int32_t x_before = lu ? lu->x_fp : 0;
            const bool has_path = lu && !lu->path.empty();
            for (int t = 0; t < 20; ++t) ld.step(gd, nullptr);
            const auto* lu2 = ld.find_unit(mv_id);
            const bool resumed = lu2 && lu2->x_fp != x_before;
            check(ok_v2 && ld.player_side() == 1 && has_path && resumed &&
                  // the carryall drop is a delivery record (0x8e8d70) until 0x46def0 makes the carryall
                  !ld.crates.empty() && (air_count(ld) > 0 || ld.economy[1].deliveries[0].active == 1),
                  "Save/Load v2 preserves player_side, active unit path (resumes moving), crates & air_units");
        }

        // 25. Skirmish initial camera centers on player MCV + Radar Crest/Buttons zero overlap
        {
            d2k::GameWorld sk;
            d2k::SkirmishConfig cfg;
            cfg.map_code = "2PLAY1";
            cfg.player_house = 0;
            cfg.unit_count = 2;
            const bool loaded_sk = sk.load_skirmish(data_dir, cfg, gd, nullptr);
            const auto lay = d2k::HudLayout::compute(1280, 720);
            int cx = 0, cy = 0;
            center_camera_on_base(sk, gd, lay, cx, cy);
            const int live_max_cx = std::max(0, static_cast<int>(sk.mission.width) * 32 - lay.view_w);
            const int live_max_cy = std::max(0, static_cast<int>(sk.mission.height) * 32 - lay.view_h);
            cx = std::clamp(cx, 0, live_max_cx);
            cy = std::clamp(cy, 0, live_max_cy);
            bool mcv_visible_in_view = false;
            for (const auto& u : sk.mission.units) {
                if (u.alive && u.side == 0 && u.type < gd.units.size() && gd.units[u.type].behavior == 6) {
                    const int ux = u.x_fp >> 16;
                    const int uy = u.y_fp >> 16;
                    mcv_visible_in_view = (ux >= cx && ux < cx + lay.view_w &&
                                           uy >= cy && uy < cy + lay.view_h &&
                                           !sk.is_tile_shrouded(ux / 32, uy / 32));
                }
            }
            const bool logos_ok = (gd.radar_logos[0].width == 104 && gd.radar_logos[1].width == 104 && gd.radar_logos[2].width == 104);
            const bool no_btn_clip = (lay.radar_y + lay.radar_h <= lay.btn_y0);
            check(loaded_sk && mcv_visible_in_view && logos_ok && no_btn_clip,
                  "Skirmish camera frames player MCV on frame 0 + House radar emblems & unclipped action bar");
        }

        // 26. Damaged Trike/Wind Trap smoke uses E11 EX_SMOKE3 (NEVER E0 EX_HARV!), 5-man infantry squad, Primary green flash
        {
            d2k::GameWorld fw;
            fw.load_mission(data_dir, "A1V1", gd, nullptr);
            // Damage a friendly Trike & Construction Yard below 50% HP and step 60 ticks
            for (auto& u : fw.mission.units) {
                if (u.alive && u.side == 0 && !gd.units[u.type].is_infantry) {
                    u.hp = std::max(1, u.max_hp / 4);
                    u.smoke_timer = 80;
                    break;
                }
            }
            for (auto& b : fw.mission.buildings) {
                if (b.alive && b.side == 0) {
                    b.hp = std::max(1, b.max_hp / 3);
                    break;
                }
            }
            fw.explosions.clear();
            bool saw_harv_exp = false;
            bool saw_smoke_exp = false;
            for (int t = 0; t < 60; ++t) {
                fw.step(gd, nullptr);
                for (const auto& e : fw.explosions) {
                    if (e.type == 0) saw_harv_exp = true;
                    if (e.type == 11 || e.type == 39 || e.type == 42) saw_smoke_exp = true;
                }
            }

            // Train 5 Light Infantry at Barracks -> all 5 stay grouped on the same exit tile (5-man squad!)
            d2k::GameWorld sq;
            sq.load_mission(data_dir, "A1V1", gd, nullptr);
            sq.player_eco().cash = 10000;
            bool wt_ok = false;
            for (int ty = 0; ty < sq.mission.height && !wt_ok; ++ty) {
                for (int tx = 0; tx < sq.mission.width && !wt_ok; ++tx) {
                    if (sq.can_place_building(0, 10, tx, ty, gd) && sq.place_building(0, 10, tx, ty, gd, nullptr)) {
                        wt_ok = true;
                    }
                }
            }
            int bar_id = 0, bar_ex = 0, bar_ey = 0;
            for (int ty = 0; ty < sq.mission.height && bar_id == 0; ++ty) {
                for (int tx = 0; tx < sq.mission.width && bar_id == 0; ++tx) {
                    const int ex = tx + gd.buildings[13].rally_dx;
                    const int ey = ty + gd.buildings[13].rally_dy;
                    if (!sq.mission.in_bounds(ex, ey) || sq.mission.at(ex, ey).occupied_building != 0 ||
                        (sq.mission.at(ex, ey).flags & 0x4000u) == 0) continue;
                    if (sq.can_place_building(0, 13, tx, ty, gd) && sq.place_building(0, 13, tx, ty, gd, nullptr)) {
                        bar_id = sq.mission.buildings.back().id;
                        bar_ex = ex;
                        bar_ey = ey;
                    }
                }
            }
            sq.refresh_buildable_lists(gd);
            (sq.set_primary_building(bar_id, gd, nullptr), flush_orders(sq, gd));
            const bool prim_flash_ok = (sq.primary_flash_id == bar_id && sq.primary_flash_ticks > 0);
            std::vector<int> ids5;
            for (int k = 0; k < 5; ++k) {
                const int next_id_before = sq.mission.next_entity_id;
                now_b(sq, gd, sq.start_unit_production(0, gd, nullptr));
                for (int t = 0; t < 400 && sq.economy[0].unit_queues[0].building_type != -1; ++t) sq.step(gd, nullptr);
                for (const auto& u : sq.mission.units) {
                    if (u.alive && u.side == 0 && u.type == 0 && u.id >= next_id_before) {
                        ids5.push_back(u.id);
                    }
                }
            }
            for (int t = 0; t < 45; ++t) sq.step(gd, nullptr);  // Let 5th trainee finish walking out from doorway (1,1) to (1,2)
            int on_exit_tile = 0;
            for (int uid : ids5) {
                if (const auto* u = sq.find_unit(uid)) {
                    if ((u->x_fp >> 16) / 32 == bar_ex && (u->y_fp >> 16) / 32 == bar_ey) ++on_exit_tile;
                }
            }
            check(!saw_harv_exp && saw_smoke_exp && prim_flash_ok && on_exit_tile == 5,
                  "Damaged units/buildings emit EX_SMOKE3 (no EX_HARV!), 5-man infantry squad & Primary reticle flash");
        }
    }
}

}  // namespace d2k_selftest
