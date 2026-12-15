#include "selftest/test_common.h"

namespace d2k_selftest {

// Modules 1-6 (tests 27-33b)
void run_suite_modules_1_6(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd) {
    // the HUD layouts the first suite builds (pure functions of the data tables)
    [[maybe_unused]] const auto sd_uibb = d2k::build_hd_uibb(gd.uibb_r16, 640, 400);
    [[maybe_unused]] const auto sd_layout = d2k::HudLayout::compute(640, 400);
    [[maybe_unused]] const auto hd_uibb = d2k::build_hd_uibb(gd.uibb_r16, 1280, 720);
    [[maybe_unused]] const auto hd_layout = d2k::HudLayout::compute(1280, 720);
    // 27. Authentic UI_ENG.R16, EX_PUFF move puff, primary_star_green, Upgrade sub-panel, Starport CHOAM basket & campaign.uib
    {
        const bool ui_r16_ok = (gd.ui_r16.power_green && gd.ui_r16.power_green->width == 10 && gd.ui_r16.power_green->height == 200 &&
                                gd.ui_r16.mission_accomplished && gd.ui_r16.mission_accomplished->width == 133 &&
                                gd.ui_r16.radar_crests[0] && gd.ui_r16.radar_crests[0]->width == 128 &&
                                gd.ui_r16.buttons[11].up && gd.ui_r16.buttons[11].up->width == 62);
        const bool data_r16_ok = (gd.primary_star_green != nullptr && gd.primary_star_green->width == 16 &&
                                  gd.guard_arrow_green != nullptr && gd.ex_puff_type >= 0);
        d2k::UiManager uim;
        const bool uil_ok = uim.load_assets(data_dir) && (uim.campaign_uib.size() == 7800);

        d2k::GameWorld uw;
        d2k::SkirmishConfig ucfg;
        ucfg.map_code = uim.skirmish_maps.empty() ? "2PLAY1" : uim.skirmish_maps[0];
        ucfg.player_house = 0;
        ucfg.start_cash = 10000;
        ucfg.tech_level = 7;
        ucfg.unit_count = 2;
        ucfg.num_ai = 1;
        bool puff_ok = false, upg_ok = false, sp_ok = false;
        if (uw.load_skirmish(data_dir, ucfg, gd, nullptr)) {
            const uint8_t ups = uw.player_side();
            uw.shroud_enabled = false;
            for (auto& u : uw.mission.units) {
                if (u.alive && u.side == ups) { u.selected = true; break; }
            }
            (uw.command_move(256, 256, gd, nullptr), flush_orders(uw, gd));
            puff_ok = (uw.move_puffs[0].frame == 0);

            // Deploy starting MCV into Construction Yard, then place base tech buildings around it
            for (auto& u : uw.mission.units) {
                if (u.alive && u.side == ups && u.type < gd.units.size() && gd.units[u.type].behavior == 6) {
                    uw.deselect_all();
                    u.selected = true;
                    deploy_mcv_and_wait(uw, gd);
                    break;
                }
            }
            auto place_any = [&](int bt) {
                for (int ty = 2; ty < uw.mission.height - 4; ++ty) {
                    for (int tx = 2; tx < uw.mission.width - 4; ++tx) {
                        if (uw.can_place_building(ups, bt, tx, ty, gd)) {
                            uw.place_building(ups, bt, tx, ty, gd, nullptr);
                            return true;
                        }
                    }
                }
                return false;
            };
            place_any(10);
            place_any(13);
            place_any(20);
            place_any(26);
            place_any(41);
            place_any(46);
            uw.refresh_buildable_lists(gd);
            if (!uw.upgradeable_buildings.empty()) {
                const int ubt = uw.upgradeable_buildings[0];
                const bool started = now_b(uw, gd, uw.start_upgrade_building_type(ubt, gd, nullptr));
                const bool paused = now_b(uw, gd, uw.pause_or_cancel_upgrade(gd, nullptr)) && uw.upgrade_paused;
                const bool cancelled = now_b(uw, gd, uw.pause_or_cancel_upgrade(gd, nullptr)) && (uw.player_eco().upgrade_bldg_id == 0);
                upg_ok = started && paused && cancelled;
            }
            if (!uw.starport_units.empty()) {
                const int su = uw.starport_units[0];
                uw.step_starport_for_side(0, gd);
                uw.player_eco().starport_stock[su] = 3;
                const int cash0 = uw.player_eco().available_funds();
                const bool added = now_b(uw, gd, uw.starport_add_to_basket(su, gd, nullptr)) && (uw.player_eco().starport_basket[su] == 1);
                const bool added2 = now_b(uw, gd, uw.starport_add_to_basket(su, gd, nullptr)) && (uw.player_eco().starport_basket[su] == 2);
                const bool rem1 = now_b(uw, gd, uw.starport_remove_from_basket(su, gd, nullptr)) && (uw.player_eco().starport_basket[su] == 1);
                const bool purchased = now_b(uw, gd, uw.starport_purchase_basket(gd, nullptr));
                sp_ok = added && added2 && rem1 && purchased && (uw.player_eco().starport_basket[su] == 0) &&
                        (uw.player_eco().available_funds() < cash0);
            }
        }
        check(ui_r16_ok && data_r16_ok && uil_ok && puff_ok && upg_ok && sp_ok,
              "Authentic UI_ENG.R16, EX_PUFF move puff, primary_star_green, Upgrade sub-panel, Starport CHOAM basket & campaign.uib");
    }

    // 28. Module 1: Complete binary data tables (ROF/turret_turn_delay, multi-tier BuildingTemplate, VARS.BIN/rules.ini, BUILEXP, TECHPOS, FONTCOL.FPL)
    {
        const bool rof_ok = (gd.units[15].rate_of_fire == 80 && gd.units[15].turret_turn_delay == 1 &&   // Siege Tank
                             gd.units[16].rate_of_fire == 90 && gd.units[16].turret_turn_delay == 1 &&   // Sonic Tank
                             gd.units[17].rate_of_fire == 75 && gd.units[17].turret_turn_delay == 1 &&   // Devastator
                             gd.units[14].rate_of_fire == 160 && gd.units[14].turret_turn_delay == 1 &&  // Deviator
                             gd.units[20].rate_of_fire == 10 && gd.units[20].turret_turn_delay == 2);    // Ornithopter
        const bool prereq_ok = (gd.units[12].prereq1_bldg_grp == 15 && gd.units[12].prereq2_bldg_grp == 17 && // MCV -> HF + RepairPad
                                gd.units[16].prereq2_bldg_grp == 18 && gd.units[17].prereq2_bldg_grp == 18 && // Sonic/Devastator -> IX
                                gd.units[27].is_multiplayer_only == 1 && gd.units[28].is_multiplayer_only == 1);
        const bool bldg_ok = (gd.buildings[41].costs[3] == 200 && gd.buildings[41].build_speeds[1] == 24 &&
                              gd.buildings[20].foundation_mask == 0x777u && gd.buildings[20].impassable_mask == 0x36u &&
                              gd.buildings[20].tiles_w == 3 && gd.buildings[20].tiles_h == 3 &&
                              gd.buildings[4].tiles_w == 2 && gd.buildings[4].tiles_h == 2 &&
                              gd.buildings[7].tiles_w == 3 && gd.buildings[7].tiles_h == 3 &&
                              gd.buildings[0].has_anim2() && !gd.buildings[13].has_anim2() &&
                              gd.buildings[57].rally_dx == 60 && gd.buildings[57].rally_dy == -9);
        const bool weap_exp_ok = (gd.num_weapon_art == 34 &&
                                  gd.weapons[12].can_target_air == 1 && gd.weapons[14].can_target_air == 1 &&
                                  (gd.explosion_default_flags[2] & 0x200u) != 0 &&
                                  (gd.explosion_default_flags[14] & 0x08u) != 0 &&
                                  (gd.explosion_default_flags[0] & 0x08u) == 0 &&
                                  gd.special_indices.weap_spice_expl == 21 &&
                                  gd.special_indices.exp_ref == 49 &&
                                  gd.unstealt_masks[0] != nullptr && gd.unstealt_masks[11] != nullptr);
        const bool vars_tables_ok = (gd.vars.harvest_unload_delay == 60 && gd.vars.harvest_blob_value == 100 &&
                                     gd.vars.starport_frigate_delay == 1500 && gd.vars.refinery_explosion_offset_x == 62 &&
                                     gd.vars.refinery_explosion_offset_y == -79 && gd.vars.sandworm_appetite == 3 &&
                                     gd.vars.devastator_explode_delay == 100 && gd.vars.crate_cash == 1000 &&
                                     gd.vars.guard_mode_radius == 192 && gd.vars.cost_percentage_easy == 75 &&
                                     gd.builexp[0].count == 5 && gd.techpos[1][0].at_unit_grp == 0 &&
                                     gd.get_sample_id("S_ONHOLD") >= 0);
        d2k::DuneFont fcol, fstd;
        const bool fnt_ok = fcol.load(data_dir + "/FONTCOL.FNT", data_dir + "/bin/FONT.BIN") &&
                            fstd.load(data_dir + "/FONT.FNT", data_dir + "/bin/FONT.BIN") &&
                            fcol.char_spacing() == 0 && fstd.char_spacing() == 1 &&
                            fcol.has_colour_palette() && fcol.base_palette()[1] == 0x0000 &&
                            fcol.base_palette()[2] == 0x7C00;
        check(rof_ok && prereq_ok && bldg_ok && weap_exp_ok && vars_tables_ok && fnt_ok,
              "Module 1 binary loaders: uint8 ROF/TTD, multi-tier BuildingTemplate, VARS.BIN/rules.ini, BUILEXP, TECHPOS & FONTCOL.FPL");
    }

    // 29. Module 2: TILEDATA MyVersionOfBuilding/Unit, .ini/TILEATR tooltips, extended .MIS, exact Event/Condition engine, Spice Blooms & Save v3
    {
        d2k::GameWorld a5, f18;
        const bool a5_loaded = a5.load_mission(data_dir, "A5V1", gd, nullptr);
        bool has_f18_fan_mis = false;
        {
            std::error_code ec;
            for (const auto& ent : std::filesystem::directory_iterator(data_dir + "/Missions", ec)) {
                std::string fn = ent.path().filename().string();
                for (char& ch : fn) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
                if (fn == "_FEYS18V1.MIS") { has_f18_fan_mis = true; break; }
            }
        }
        const bool f18_ok = !has_f18_fan_mis ||
                            (f18.load_mission(data_dir, "FEYS18V1", gd, nullptr) && f18.mission.events.size() > 64);

        // Verify A5V1 spawns real Smuggler Starport (B49), Harkonnen Walls (B18), Atreides Wind Traps (B10), airborne Carryall (U19),
        // concrete foundation slabs under pre-placed non-wall buildings, mission_timer == 15000, 9 sp==45 blooms, and .ini metadata
        int smug_sp49 = 0, hk_walls = 0, at_wt = 0, hk_carryall = 0, conc_tiles = 0;
        for (const auto& b : a5.mission.buildings) {
            if (b.side == 5 && b.type == 49) ++smug_sp49;
            if (b.side == 1 && b.type == 18) ++hk_walls;
            if (b.side == 0 && b.type == 10) ++at_wt;
        }
        for (const auto& au : a5.mission.units) {
            if (au.alive && (au.uflags & 0x40u) != 0 && au.side == 1 && au.type == 19) ++hk_carryall;
        }
        for (const auto& t : a5.mission.tiles) {
            if (t.has_concrete && (t.flags & 0x800u) != 0) ++conc_tiles;
        }
        bool any_tooltip = false;
        for (int32_t tid : a5.mission.tile_tooltip_ids) {
            if (tid >= 0) { any_tooltip = true; break; }
        }
        const bool map_mis_ok = a5_loaded && smug_sp49 == 1 && hk_walls == 22 && at_wt == 2 &&
                                hk_carryall == 1 && conc_tiles >= 20 && any_tooltip &&
                                a5.mission.mission_timer == 15000 && a5.spice_blooms.size() == 9 &&
                                !a5.mission.ai_init_bldgs[1].empty() &&
                                a5.mission.briefing_key == "AM5Text2" &&
                                f18_ok;

        // Verify exact BUILDINGEXISTS (B49 != B46!), 1-tick REVEALED (--arg2), full-map REVEAL(num_units=0), & paired FLAG snapshot
        d2k::GameWorld evw;
        evw.load_mission(data_dir, "A5V1", gd, nullptr);
        d2k::MissionCondition c_b49{}; c_b49.type = 0; c_b49.side = 0; c_b49.bldg_type = 49;
        d2k::BuildingEntity fake_sp{}; fake_sp.id = evw.mission.next_entity_id++; fake_sp.side = 0; fake_sp.type = 46; // Atreides Starport != B49
        fake_sp.tile_x = 4; fake_sp.tile_y = 4; fake_sp.hp = fake_sp.max_hp = 1000;
        evw.mission.buildings.push_back(fake_sp);
        d2k::pack_raw(c_b49);
        evw.mission.conditions = {c_b49};
        d2k::MissionEvent hide_tmr{}; hide_tmr.type = 16; hide_tmr.num_conds = 1; hide_tmr.cond_ids[0] = 0;
        d2k::pack_raw(hide_tmr);
        evw.mission.events = {hide_tmr};
        evw.step(gd, nullptr);
        const bool exact_b49_rejected_b46 = (evw.mission.mission_timer == 14999);  // 15000 -> 14999 on step, NOT hidden (-1)
        evw.mission.buildings.back().type = 49;  // Captured Smuggler Starport B49
        evw.step(gd, nullptr);
        const bool exact_b49_matched = (evw.mission.mission_timer == -1);

        // Verify 1-tick REVEALED + paired FLAG snapshot + full-map REVEAL(num_units=0)
        d2k::MissionCondition c_rev{}; c_rev.type = 7; c_rev.x = 30; c_rev.y = 30; c_rev.arg2 = 1;
        d2k::MissionCondition c_flg{}; c_flg.type = 9; c_flg.arg2 = 1; c_flg.flag_value = true;
        evw.mission.at(30, 30).shroud = 0;  // Reveal (30,30)
        evw.mission.conditions = {c_rev, c_flg};
        // Paired events: E0 sets cash += 500 when C1(flag)==1, E1 sets C1(flag)=0 on same tick — BOTH must fire
        // E2 reveals full map (num_units=0) when C0(revealed) fires once
        d2k::MissionEvent e0{}; e0.type = 8; e0.side = 0; e0.allegiance = 1; e0.value = 500; e0.num_conds = 1; e0.cond_ids[0] = 1;
        d2k::MissionEvent e1{}; e1.type = 19; e1.side = 1; e1.value = 0; e1.num_conds = 1; e1.cond_ids[0] = 1;
        d2k::MissionEvent e2{}; e2.type = 14; e2.num_units = 0; e2.num_conds = 1; e2.cond_ids[0] = 0;
        for (auto* pc : {&c_rev, &c_flg}) d2k::pack_raw(*pc);
        for (auto* pe : {&e0, &e1, &e2}) d2k::pack_raw(*pe);
        evw.mission.conditions = {c_rev, c_flg};
        evw.mission.events = {e0, e1, e2};
        // 0x8d5fb0 zeroes FLAG +0x08 at mission start: set the flag in the run-time record afterwards
        d2k::origevents::orig_8d5fb0_setup(evw);
        { const int32_t one = 1; std::memcpy(evw.evs.cond[1].data() + 8, &one, 4); }
        const int cash_before = evw.economy[0].available_funds();
        evw.step(gd, nullptr);
        const int cash_after_t1 = evw.economy[0].available_funds();
        evw.step(gd, nullptr);
        const int cash_after_t2 = evw.economy[0].available_funds();
        bool all_revealed = true;
        for (const auto& t : evw.mission.tiles) {
            if ((t.shroud & 0x0F) != 0) { all_revealed = false; break; }
        }
        const bool ev_engine_ok = exact_b49_rejected_b46 && exact_b49_matched &&
                                  (cash_after_t1 == cash_before + 500) && (cash_after_t2 == cash_after_t1) &&
                                  (evw.evs.cond[0][8] == 0) && all_revealed;   // REVEALED +0x08 counted down

        // Verify matured Spice Bloom pops when stepped on & re-buries with decremented respawns
        bool bloom_ok = false;
        if (!a5.spice_blooms.empty()) {
            // a type-10 bloom entered by a unit (0x8d4ce0 types 8..10): 0x44f110 back to 7 with one respawn less,
            // then the 0x44ef10 spice blob bullets
            auto& sb = a5.spice_blooms[0];
            sb.matured = true;
            sb.stage = 10;
            sb.respawns = 5;
            sb.timer = 9999;
            d2k::UnitEntity scout{}; scout.id = a5.mission.next_entity_id++; scout.side = 0; scout.type = 0;
            scout.x_fp = (sb.tile_x * 32 + 16) << 16; scout.y_fp = (sb.tile_y * 32 + 16) << 16;
            scout.hp = scout.max_hp = 100;
            a5.mission.units.push_back(scout);
            const size_t pj0 = a5.projectiles.size();
            a5.check_crate_pickup_for_unit(a5.mission.units.size() - 1, gd, nullptr, false, sb.tile_x, sb.tile_y);
            bloom_ok = (!sb.matured && sb.stage == 7 && sb.respawns == 4 && a5.projectiles.size() > pj0);
        }

        // Verify Save/Load v3 preserves custom save_name, mission_timer, starport_basket, projectiles & clears skirmish events
        for (auto& b : a5.mission.buildings) {
            if (b.type == 49) b.side = 0;  // Player captured Smuggler Starport -> owns Starport
        }
        a5.player_eco().starport_basket[5] = 2;
        a5.upgrade_paused = true;
        d2k::Projectile pj{}; pj.id = 77; pj.side = 0; pj.weapon_id = 1; pj.ticks_left = 25; pj.alive = true;
        a5.projectiles.push_back(pj);
        const std::string tmp_v3 = "/tmp/d2k_selftest_v3.d2ks";
        d2k::GameWorld a5_ld;
        const bool v3_camp_ok = d2k::save_game(tmp_v3, a5, "ATR MISSION 5") &&
                                d2k::load_game(tmp_v3, data_dir, gd, a5_ld, nullptr) &&
                                a5_ld.player_eco().starport_basket[5] == 2 && a5_ld.upgrade_paused &&
                                a5_ld.mission.mission_timer == a5.mission.mission_timer &&
                                !a5_ld.projectiles.empty() && a5_ld.projectiles.back().id == 77;
        // Also verify Skirmish save/load clears any .MIS events & timers
        d2k::GameWorld sk_sv, sk_ld;
        sk_sv.load_skirmish(data_dir, "2PLAY1", 0, 5000, gd, nullptr);
        const bool v3_sk_ok = d2k::save_game(tmp_v3, sk_sv, "SKIRMISH TEST") &&
                              d2k::load_game(tmp_v3, data_dir, gd, sk_ld, nullptr) &&
                              sk_ld.is_skirmish && sk_ld.mission.events.empty() &&
                              sk_ld.mission.conditions.empty() && sk_ld.mission.mission_timer == -1;
        std::error_code ec;
        std::filesystem::remove(tmp_v3, ec);
        const bool v3_ok = v3_camp_ok && v3_sk_ok;

        std::printf("  [Info] Module2: map_mis=%d ev_engine=%d bloom=%d v3=%d\n", map_mis_ok, ev_engine_ok, bloom_ok, v3_ok);
        check(map_mis_ok && ev_engine_ok && bloom_ok && v3_ok,
              "Module 2: TILEDATA MyVersionOfBuilding/Unit, extended .MIS, exact Event/Condition engine, Spice Blooms & Save v3");
    }

    // 30. Module 3: 20Hz speed table, split cash/spice + Silo overflow, 1.5x/2.0x multi-factory + group upgrades + prereq-loss refund,
    //     CHOAM Starport stock/price/Frigate delay/loss-refund, 100/60t Harvester + Carryall RepairPad, MCV 3x3 concrete, bare-rock decay & $150 Refinery sell
    {
        // 30a. 0x45b610 GameSpeed (0..100) -> Hz table (default 75 -> 20 Hz!)
        const bool hz_ok = (d2k::game_speed_to_hz(7) == 8 && d2k::game_speed_to_hz(20) == 10 &&
                            d2k::game_speed_to_hz(35) == 12 && d2k::game_speed_to_hz(50) == 15 &&
                            d2k::game_speed_to_hz(75) == 20 && d2k::game_speed_to_hz(90) == 25 &&
                            // 0x45b610 (audit S6-F1): GameSpeed > 0x5e runs at min(LMPS, LMPS) = 60 Hz
                            d2k::game_speed_to_hz(94) == 25 && d2k::game_speed_to_hz(95) == 60 &&
                            d2k::game_speed_to_hz(100) == 60 && d2k::game_speed_to_hz(100, 30) == 30 &&
                            d2k::game_speed_to_hz(50, 10) == 10);

        // 30b. Split cash vs spice: SpendMoney drains spice first, UpdateSpiceStorage caps spice at 2000*Ref+1500*Silo without touching cash
        d2k::GameWorld ew;
        ew.load_mission(data_dir, "A1V1", gd, nullptr);
        d2k::BuildingEntity ref{}; ref.id = ew.mission.next_entity_id++; ref.side = 0; ref.type = 20;
        ref.tile_x = 10; ref.tile_y = 10; ref.hp = ref.max_hp = gd.buildings[20].max_hp;
        ew.mission.buildings.push_back(ref);
        int silo_type = 59;
        for (size_t bi = 0; bi < gd.buildings.size(); ++bi) {
            if (gd.buildings[bi].behavior == 5) { silo_type = static_cast<int>(bi); break; }
        }
        d2k::BuildingEntity silo{}; silo.id = ew.mission.next_entity_id++; silo.side = 0; silo.type = static_cast<uint8_t>(silo_type);
        silo.tile_x = 14; silo.tile_y = 10; silo.hp = silo.max_hp = gd.buildings[silo_type].max_hp;
        ew.mission.buildings.push_back(silo);
        ew.update_spice_storage(0, gd);                       // +0x24258 as 0x44abe0 leaves it after a ModelTick
        const int cap_both = ew.get_storage_capacity(0, gd);  // 2000 + 1500 = 3500
        ew.economy[0].cash = 1000;
        ew.economy[0].cash_drip = 0;
        ew.economy[0].spice = 3200;
        ew.economy[0].spice_drip = 0;
        ew.mission.events.clear();
        const bool spent_ok = ew.spend_money(0, 500) &&
                              (ew.economy[0].spice + ew.economy[0].spice_drip) == 2700 &&
                              ew.economy[0].cash == 1000 && ew.economy[0].cash_drip == 0;
        for (int t = 0; t < 50; ++t) ew.step(gd, nullptr);  // Let UpdateCashDrip settle spice_drip -> spice == 2700
        // Destroy Silo -> storage drops to 2000 -> excess 700 spice lost, while 1000 cash stays intact
        ew.mission.buildings.back().alive = false;
        ew.update_spice_storage(0, gd);
        const bool spice_loss_ok = (cap_both == 3500 && spent_ok &&
                                    ew.economy[0].spice == 2000 && ew.economy[0].cash == 1000 &&
                                    ew.economy[0].total_credits() == 3000);

        // 30c. Multi-factory speed (1.0x / 1.5x / 2.0x), per-group upgrade sharing, & prerequisite-loss auto-refund
        d2k::GameWorld qw;
        qw.load_mission(data_dir, "A1V1", gd, nullptr);
        qw.mission.events.clear();
        qw.mission.side_tech[0] = 7;
        qw.economy[0].cash = 50000;
        for (int k = 0; k < 4; ++k) {
            d2k::BuildingEntity wt{}; wt.id = qw.mission.next_entity_id++; wt.side = 0; wt.type = 10;
            wt.tile_x = 4 + k * 2; wt.tile_y = 4; wt.hp = wt.max_hp = gd.buildings[10].max_hp;
            qw.mission.buildings.push_back(wt);
        }
        d2k::BuildingEntity b1{}; b1.id = qw.mission.next_entity_id++; b1.side = 0; b1.type = 13;  // Barracks #1
        b1.tile_x = 12; b1.tile_y = 12; b1.hp = b1.max_hp = gd.buildings[13].max_hp;
        qw.mission.buildings.push_back(b1);
        qw.recalc_power(0, gd);
        qw.refresh_buildable_lists(gd);
        now_b(qw, gd, qw.start_unit_production(0, gd, nullptr));
        qw.step(gd, nullptr);
        const int prog_1fac = qw.economy[0].unit_queues[0].progress;

        qw.economy[0].unit_queues[0] = d2k::ProductionQueue{};
        d2k::BuildingEntity b2 = b1; b2.id = qw.mission.next_entity_id++; b2.tile_x = 16;  // Barracks #2
        qw.mission.buildings.push_back(b2);
        qw.recalc_power(0, gd);
        now_b(qw, gd, qw.start_unit_production(0, gd, nullptr));
        qw.step(gd, nullptr);
        const int prog_2fac = qw.economy[0].unit_queues[0].progress;

        qw.economy[0].unit_queues[0] = d2k::ProductionQueue{};
        d2k::BuildingEntity b3 = b1; b3.id = qw.mission.next_entity_id++; b3.tile_x = 20;  // Barracks #3
        qw.mission.buildings.push_back(b3);
        qw.recalc_power(0, gd);
        now_b(qw, gd, qw.start_unit_production(0, gd, nullptr));
        qw.step(gd, nullptr);
        const int prog_3fac = qw.economy[0].unit_queues[0].progress;

        // Prereq-loss auto-refund: destroy all Barracks while mid-training -> cost_paid refunded & queue cleared
        for (int t = 0; t < 10; ++t) qw.step(gd, nullptr);
        const int paid_before = qw.economy[0].unit_queues[0].cost_paid;
        const int funds_before = qw.economy[0].available_funds();
        for (auto& b : qw.mission.buildings) {
            if (b.type == 13) b.alive = false;
        }
        qw.refresh_buildable_lists(gd);
        const bool multi_fac_ok = (prog_1fac > 0 && prog_2fac == (prog_1fac * 3) / 2 && prog_3fac == prog_1fac * 2 &&
                                   paid_before > 0 && qw.economy[0].unit_queues[0].building_type == -1 &&
                                   qw.economy[0].available_funds() == funds_before + paid_before);

        // 30d. Starport CHOAM stock/price/FrigateDelay + Starport-destruction order refund (0x46eac0)
        d2k::GameWorld spw;
        spw.load_mission(data_dir, "A1V1", gd, nullptr);
        spw.mission.events.clear();
        spw.mission.side_tech[0] = 7;
        spw.economy[0].cash = 10000;
        // a starport made the original way (0x4563b0 -> 0x4563ef: the primary starport slot, the lists)
        spw.create_building_4563b0(0, 46, 10, 10, true, false, false, gd);
        spw.refresh_buildable_lists(gd);
        const uint8_t init_stock0 = spw.player_eco().starport_stock[9];  // 0x46e7a0: 0 at match start
        spw.step_starport_for_side(0, gd);
        spw.player_eco().starport_stock[9] = 3;
        const int sp_price = spw.player_eco().starport_prices[9];
        const int fac_cost = spw.unit_cost_for_side(9, 0, gd);
        const bool price_band_ok = (init_stock0 == 0 && sp_price >= (fac_cost * 75) / 100 && sp_price < fac_cost);
        const int funds0 = spw.economy[0].available_funds();
        const bool bought_ok = now_b(spw, gd, spw.starport_add_to_basket(9, gd, nullptr)) &&
                               spw.player_eco().starport_stock[9] == 2 &&
                               now_b(spw, gd, spw.starport_purchase_basket(gd, nullptr)) &&
                               spw.economy[0].starport_basket_cost == sp_price &&
                               // 0x457140: a mode-2 delivery record due in StarportFrigateDelay ticks, +0x262a5 set
                               spw.economy[0].deliveries[0].active == 1 && spw.economy[0].deliveries[0].mode == 2 &&
                               spw.economy[0].deliveries[0].due == spw.tick + static_cast<uint32_t>(gd.vars.starport_frigate_delay) &&
                               spw.economy[0].deliveries[0].units[0] == 9 && spw.has_frigate_inbound(0);
        // Destroy Starport while Frigate is still inbound -> full refund & Frigate cancelled: the end of the dying
        // state (0x49b7f0.c:185-187 0x46d9a0: the starport slot left empty -> Gruntmods 0x8fc860), then 0x458e90
        {
            const auto& sb = spw.mission.buildings.back();
            d2k::origbldg::orig_46d9a0_remove_primary(spw, gd, 0, sb.type, sb.id);
        }
        d2k::origbldg::orig_458e90_building_removed(spw, gd, nullptr, static_cast<int>(spw.mission.buildings.size()) - 1);
        spw.refresh_buildable_lists(gd);
        const bool sp_cancel_ok = price_band_ok && bought_ok &&
                                  spw.economy[0].starport_basket_cost == 0 &&
                                  spw.economy[0].available_funds() == funds0 &&
                                  !spw.has_frigate_inbound(0);

        // 30e. MCV 3x3 concrete + bare-rock 50% HP / -1 HP per 16t decay + $150 Refinery sell + building survivors (0 for Walls)
        d2k::GameWorld mcvw;
        d2k::SkirmishConfig mcfg;
        mcfg.map_code = "2PLAY1"; mcfg.player_house = 0; mcfg.start_cash = 10000; mcfg.unit_count = 0; mcfg.num_ai = 1;
        mcvw.load_skirmish(data_dir, mcfg, gd, nullptr);
        int mcv_tx = -1, mcv_ty = -1;
        for (auto& u : mcvw.mission.units) {
            if (u.alive && u.side == 0 && gd.units[u.type].behavior == 6) {
                u.hp = u.max_hp / 2;  // 50% damaged MCV -> ConYard should deploy at 50% HP on 3x3 concrete
                u.selected = true;
                mcv_tx = (u.x_fp >> 16) / 32;
                mcv_ty = (u.y_fp >> 16) / 32;
                break;
            }
        }
        const bool mcv_dep = deploy_mcv_and_wait(mcvw, gd);
        int cy_conc = 0, cy_hp = 0, cy_max = 1;
        for (const auto& b : mcvw.mission.buildings) {
            if (b.alive && b.side == 0 && gd.buildings[b.type].behavior == 2) {
                cy_hp = b.hp; cy_max = b.max_hp;
                for (int dy = 0; dy < 3; ++dy)
                    for (int dx = 0; dx < 3; ++dx)
                        if (mcvw.mission.in_bounds(b.tile_x + dx, b.tile_y + dy) &&
                            mcvw.mission.at(b.tile_x + dx, b.tile_y + dy).has_concrete) ++cy_conc;
            }
        }
        (void)mcv_tx; (void)mcv_ty;
        // Place Refinery on bare rock -> starts at 50% HP (degrades_no_concrete), boost HP to 80%, step 32 ticks -> decays -2 HP
        mcvw.shroud_enabled = false;
        int ref_tx = -1, ref_ty = -1;
        for (int ty = 1; ty < mcvw.mission.height - 2 && ref_tx < 0; ++ty) {
            for (int tx = 1; tx < mcvw.mission.width - 2 && ref_tx < 0; ++tx) {
                if (!mcvw.can_place_building(0, 20, tx, ty, gd)) continue;
                bool any_conc = false;
                for (int dy = 0; dy < 3; ++dy)
                    for (int dx = 0; dx < 3; ++dx)
                        if (mcvw.mission.in_bounds(tx + dx, ty + dy) && mcvw.mission.at(tx + dx, ty + dy).has_concrete)
                            any_conc = true;
                if (!any_conc && mcvw.place_building(0, 20, tx, ty, gd, nullptr)) {
                    ref_tx = tx;
                    ref_ty = ty;
                }
            }
        }
        bool decay_sell_ok = false;
        if (ref_tx >= 0) {
            auto& rb = mcvw.mission.buildings.back();
            const bool init_half = (rb.hp == rb.max_hp / 2 && rb.degrades_no_concrete);
            rb.build_anim_frame = -1;
            rb.bflags &= ~d2k::origbldg::kFBuildAnim;   // skip the build-up (a sale during it is undone at its end, 0x49b7f0.c:53-60)
            rb.hp = (rb.max_hp * 80) / 100;
            const int hp80 = rb.hp;
            for (int t = 0; t < 32; ++t) mcvw.step(gd, nullptr);
            const bool decayed = (mcvw.find_building(rb.id) && mcvw.find_building(rb.id)->hp == hp80 - 2);
            const int drip_pre_sell = mcvw.economy[0].cash_drip;
            int inf_pre = 0;
            for (const auto& u : mcvw.mission.units) if (u.alive && u.side == 0 && gd.units[u.type].is_infantry) ++inf_pre;
            const int rb_id = rb.id;
            const bool sold = now_b(mcvw, gd, mcvw.sell_building_at(ref_tx + 1, ref_ty, gd, nullptr));
            // 0x456ee0 only starts the backwards anim1; the refund (1500 - 1200) / 2 = 150 is paid when the
            // building is removed (0x458e90.c:97-109), its survivors come at the anim1_split frame (0x49b7f0.c:82-91)
            (void)drip_pre_sell;
            int sell_refund = -1;
            for (int t = 0; t < 400 && mcvw.find_building(rb_id); ++t) {
                const int32_t f0 = mcvw.economy[0].available_funds();
                mcvw.step(gd, nullptr);
                if (!mcvw.find_building(rb_id)) sell_refund = mcvw.economy[0].available_funds() - f0;
            }
            int inf_post = 0;
            for (const auto& u : mcvw.mission.units) if (u.alive && u.side == 0 && gd.units[u.type].is_infantry) ++inf_post;
            decay_sell_ok = init_half && decayed && sold && (sell_refund == 150) && (inf_post > inf_pre);
        }

        // 30f. Harvester 100/60t mining & unloading + Carryall RepairAtPad airlift
        d2k::GameWorld hw;
        hw.load_mission(data_dir, "A1V1", gd, nullptr);
        hw.mission.events.clear();
        hw.mission.units.clear();
        d2k::BuildingEntity href{}; href.id = hw.mission.next_entity_id++; href.side = 0; href.type = 20;
        href.tile_x = 12; href.tile_y = 12; href.x_fp = (12 * 32) << 16;
        href.y_fp = (12 * 32 + gd.buildings[20].y_pixel_offset) << 16;
        href.hp = href.max_hp = gd.buildings[20].max_hp;
        hw.mission.buildings.push_back(href);
        hw.rebuild_occupancy(gd);
        // Put thick spice (spice_level=4) at (12, 16) and spawn Harvester right on it
        hw.mission.at(12, 16).flags |= 0x10000u; hw.mission.at(12, 16).oflags = (hw.mission.at(12, 16).oflags & ~0xe001e800u) | (hw.mission.at(12, 16).flags & 0xe001e800u);
        hw.mission.at(12, 16).spice_level = 4;
        hw.mission.at(12, 16).oflags = (hw.mission.at(12, 16).oflags & ~0x700000u) | (4u << 20);  // the tile word is authoritative (0x497b90.c:703)
        d2k::UnitEntity hv{}; hv.id = hw.mission.next_entity_id++; hv.side = 0; hv.original_side = 0; hv.type = 8;
        hv.x_fp = (12 * 32 + 16) << 16; hv.y_fp = (16 * 32 + 16) << 16;
        hv.hp = hv.max_hp = gd.units[8].max_hp;
        hv.order = d2k::UnitOrder::HarvestMine;
        hv.home_refinery_id = href.id;
        hw.mission.units.push_back(hv);
        for (int t = 0; t < 61; ++t) hw.step(gd, nullptr);
        const auto* hv_mined = hw.find_unit(hv.id);
        const bool mined_100 = hv_mined && (hv_mined->spice_carried == 100) && (hw.mission.at(12, 16).spice_level == 3);

        // Dock Harvester with 100 spice at Refinery and step 61 ticks -> +100 spice_drip/spice & EX_REF spawned
        // State 0xf unloads only on the dock square (refinery square + template +0x60/+0x61 = (14, 13),
        // 0x497b90.c:957-969); our old test put it on (13, 15).
        if (auto* hvp = hw.find_unit(hv.id)) {
            hvp->x_fp = (14 * 32 + 16) << 16;
            hvp->y_fp = (13 * 32 + 16) << 16;
            hvp->order = d2k::UnitOrder::HarvestUnload;
            hvp->harvest_timer = 0;
        }
        const int32_t harv_tot0 = hw.economy[0].total_harvested;
        bool saw_ex_ref = false;
        for (int t = 0; t < 62; ++t) {
            hw.step(gd, nullptr);
            for (const auto& e : hw.explosions) {
                if (e.type == gd.special_indices.exp_ref) saw_ex_ref = true;
            }
        }
        const bool unload_ok = mined_100 && (hw.economy[0].total_harvested == harv_tot0 + 100) && saw_ex_ref;

        // Carryall RepairAtPad airlift when damaged vehicle is > 64px from Repair Pad
        d2k::BuildingEntity rpad{}; rpad.id = hw.mission.next_entity_id++; rpad.side = 0; rpad.type = 50;
        rpad.tile_x = 6; rpad.tile_y = 6; rpad.hp = rpad.max_hp = gd.buildings[50].max_hp;
        hw.mission.buildings.push_back(rpad);
        // an idle carryall (ModelAddUnit, then state 2 over square (8, 8))
        const int idle_ca_i = d2k::origair::orig_455870_add_unit(hw, gd, 0, 18, 8, 8, 8, 8);
        const int idle_ca_id = (idle_ca_i >= 0) ? hw.mission.units[static_cast<size_t>(idle_ca_i)].id : 0;
        if (idle_ca_i >= 0) {
            auto& ca = hw.mission.units[static_cast<size_t>(idle_ca_i)];
            ca.x_fp = (8 * 32 + 16) << 16; ca.y_fp = (8 * 32 + 16) << 16;
            ca.bf_x = ca.bt_x = ca.dest_x = 8; ca.bf_y = ca.bt_y = ca.dest_y = 8;
            ca.st = d2k::OrigState::Idle;
        }
        d2k::UnitEntity dmg_tk{}; dmg_tk.id = hw.mission.next_entity_id++; dmg_tk.side = 0; dmg_tk.original_side = 0; dmg_tk.type = 9;
        dmg_tk.x_fp = (20 * 32 + 16) << 16; dmg_tk.y_fp = (20 * 32 + 16) << 16;
        dmg_tk.hp = 100; dmg_tk.max_hp = gd.units[9].max_hp; dmg_tk.selected = true;
        hw.deselect_all();
        dmg_tk.selected = true;
        hw.mission.units.push_back(dmg_tk);
        (hw.command_repair_at_pad(rpad.id, gd, nullptr), flush_orders(hw, gd));
        // state 0x18 asks for a carryall when the pad is farther than RepairDriveDistance (0x497b90.c:1509-1516,
        // 0x8daa40 + 0x46cd00 -> state 0x12) once a step is over (+0x4f == 0); the idle carryall takes the job in
        // its state 2 (0x46ce00).
        bool ca_dispatched_repair = false;
        for (int t = 0; t < 120 && !ca_dispatched_repair; ++t) {
            hw.step(gd, nullptr);
            const auto* ca = hw.find_unit(idle_ca_id);
            const auto* tk = hw.find_unit(dmg_tk.id);
            ca_dispatched_repair = ca && tk && (ca->uflags & 0x200u) != 0 && ca->target_entity_id == dmg_tk.id &&
                                   tk->st == d2k::OrigState::WaitCarryall && ca->carry_state26 == 0x18;
        }

        std::printf("  [Info] Mod3: hz=%d sp_loss=%d mfac=%d sp_canc=%d mcv=%d(conc=%d,hp=%d/%d) dec_sell=%d(rtx=%d) unld=%d(m100=%d,exref=%d) ca_rep=%d\n",
                    hz_ok ? 1 : 0, spice_loss_ok ? 1 : 0, multi_fac_ok ? 1 : 0, sp_cancel_ok ? 1 : 0,
                    mcv_dep ? 1 : 0, cy_conc, cy_hp, cy_max, decay_sell_ok ? 1 : 0, ref_tx,
                    unload_ok ? 1 : 0, mined_100 ? 1 : 0, saw_ex_ref ? 1 : 0, ca_dispatched_repair ? 1 : 0);
        check(hz_ok && spice_loss_ok && multi_fac_ok && sp_cancel_ok &&
              mcv_dep && cy_conc == 9 && cy_hp == cy_max / 2 &&
              decay_sell_ok && unload_ok && ca_dispatched_repair,
              "Module 3: 20Hz speed, cash/spice split & Silo cap, 1.5x/2x factories, Starport stock/delay/refund, 100/60t Harvester, MCV concrete & $150 Ref sell");
    }

    // 31. Module 4: 1.1x concrete & HP slowdown, friendly pushing, passable Refinery apron, dual-weapon & unattenuated splash,
    //     wall-blocked 80MM shells, cumulative concrete cracking, 100% HP Engineer capture + spice theft, 100t Devastator,
    //     1920t Deviator, traveling Sonic wave, <48px stealth reveal, Sardaukar/Grenadier death blasts, immediate Palace Fremen/Saboteur,
    //     flying Death Hand cluster airburst, 3 shootable Ornithopters + anti-air Rocket Turret, shootable U25 Sandworm + Thumper lure,
    //     6-type Crates, TECHPOS.BIN Skirmish squads & AI ai_init_bldgs rebuild-in-place
    {
        // 31a. 1.1x concrete road speed, <33% HP slowdown, friendly blocker pushing & passable Refinery apron (0x0036)
        d2k::GameWorld mv;
        mv.load_mission(data_dir, "A1V1", gd, nullptr);
        mv.mission.events.clear();
        mv.mission.units.clear();
        mv.mission.buildings.clear();
        // Prepare two clean rock lanes at y=10 (bare rock) and y=12 (concrete) and y=14 (<33% HP on rock)
        for (int x = 6; x <= 22; ++x) {
            for (int y : {10, 12, 14, 16, 17}) {
                auto& c = mv.mission.at(x, y);
                c.flags = (c.flags & ~0x10000u) | 0xE000u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);  // buildable/walkable/drivable rock
                c.has_concrete = (y == 12);
                if (y == 12) { c.flags |= 0x800u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u); }
                c.occupied_building = 0;
            }
        }
        d2k::UnitEntity u_rock{}; u_rock.id = mv.mission.next_entity_id++; u_rock.side = 0; u_rock.type = 9;
        u_rock.x_fp = (8 * 32 + 16) << 16; u_rock.y_fp = (10 * 32 + 16) << 16; u_rock.hp = u_rock.max_hp = gd.units[9].max_hp;
        u_rock.order = d2k::UnitOrder::Move; u_rock.path = {{9,10},{10,10},{11,10},{12,10},{13,10},{14,10}};
        d2k::UnitEntity u_conc = u_rock; u_conc.id = mv.mission.next_entity_id++; u_conc.y_fp = (12 * 32 + 16) << 16;
        u_conc.path = {{9,12},{10,12},{11,12},{12,12},{13,12},{14,12}};
        d2k::UnitEntity u_dmg = u_rock; u_dmg.id = mv.mission.next_entity_id++; u_dmg.y_fp = (14 * 32 + 16) << 16;
        u_dmg.hp = gd.units[9].max_hp / 4;  // <33% HP -> 2/3 speed
        u_dmg.path = {{9,14},{10,14},{11,14},{12,14},{13,14},{14,14}};
        // Friendly blocker at (9,16) in front of mover at (8,16) heading to (11,16)
        d2k::UnitEntity u_push = u_rock; u_push.id = mv.mission.next_entity_id++; u_push.y_fp = (16 * 32 + 16) << 16;
        u_push.path = {{9,16},{10,16},{11,16}};
        d2k::UnitEntity u_blk = u_rock; u_blk.id = mv.mission.next_entity_id++; u_blk.x_fp = (9 * 32 + 16) << 16; u_blk.y_fp = (16 * 32 + 16) << 16;
        u_blk.order = d2k::UnitOrder::Idle; u_blk.path.clear();
        mv.mission.units = {u_rock, u_conc, u_dmg, u_push, u_blk};
        // Place Refinery at (18, 15) -> impassable_mask = 0x0036 -> bottom apron row y=17 (dy=2) is passable
        d2k::BuildingEntity refb{}; refb.id = mv.mission.next_entity_id++; refb.side = 0; refb.type = 20;
        refb.tile_x = 18; refb.tile_y = 15; refb.hp = refb.max_hp = gd.buildings[20].max_hp;
        mv.mission.buildings.push_back(refb);
        mv.rebuild_occupancy(gd);
        const bool apron_passable = (mv.mission.at(19, 16).occupied_building == refb.id) &&
                                    (mv.mission.at(19, 17).occupied_building == 0) &&
                                    (mv.find_building_on_tile(19, 17, gd) != nullptr);
        for (int t = 0; t < 45; ++t) mv.step(gd, nullptr);
        const int x_rock = mv.find_unit(u_rock.id)->x_fp;
        const int x_conc = mv.find_unit(u_conc.id)->x_fp;
        const int x_dmg  = mv.find_unit(u_dmg.id)->x_fp;
        for (int t = 0; t < 60; ++t) mv.step(gd, nullptr);
        const int push_tx = (mv.find_unit(u_push.id)->x_fp >> 16) / 32;
        const bool move_ok = (x_conc > x_rock) && (x_rock > x_dmg) && (push_tx >= 10) && apron_passable;

        // 31b. Dual-weapon selection, wall-blocked 80MM shell, cumulative concrete cracking & Neutral->Hostile flip
        d2k::GameWorld cw;
        cw.load_mission(data_dir, "A5V1", gd, nullptr);  // Side 5 Smugglers start Neutral (2) to Side 0
        cw.mission.events.clear();
        cw.mission.units.clear();
        cw.mission.buildings.clear();
        for (int x = 6; x <= 20; ++x) {
            for (int y = 8; y <= 14; ++y) {
                auto& c = cw.mission.at(x, y);
                c.flags = (c.flags & ~0x10000u) | 0xE800u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);
                c.has_concrete = true;
                c.tile_damage = 0;
                c.occupied_building = 0;
            }
        }
        // Fremen U21 (w1=9 FREMEN_S vs inf, w2=10 FREMEN_L vs heavy armour=2)
        d2k::UnitEntity frem{}; frem.id = cw.mission.next_entity_id++; frem.side = 0; frem.type = 21;
        const int w_vs_inf = cw.choose_best_weapon(frem, 64, 0, false, gd);
        const int w_vs_tnk = cw.choose_best_weapon(frem, 100, 2, false, gd);
        // Place Wall (B23/B68 beh==14) at (12, 10) between Side 0 Combat Tank at (9, 10) and Side 5 target at (15, 10)
        int wall_type = 68;
        for (size_t bi = 0; bi < gd.buildings.size(); ++bi) {
            if (gd.buildings[bi].behavior == 14) { wall_type = static_cast<int>(bi); break; }
        }
        d2k::BuildingEntity wall{}; wall.id = cw.mission.next_entity_id++; wall.side = 5; wall.type = static_cast<uint8_t>(wall_type);
        wall.tile_x = 12; wall.tile_y = 10; wall.hp = wall.max_hp = gd.buildings[wall_type].max_hp;
        cw.mission.buildings.push_back(wall);
        d2k::UnitEntity smg{}; smg.id = cw.mission.next_entity_id++; smg.side = 5; smg.original_side = 5; smg.type = 9;
        smg.x_fp = (13 * 32 + 16) << 16; smg.y_fp = (10 * 32 + 16) << 16; smg.hp = smg.max_hp = gd.units[9].max_hp;
        smg.fire_cooldown = 999;  // Passive target dummy behind wall so it doesn't shoot its own wall & self-splash
        cw.mission.units.push_back(smg);
        d2k::UnitEntity shooter{}; shooter.id = cw.mission.next_entity_id++; shooter.side = 0; shooter.original_side = 0; shooter.type = 9;
        shooter.x_fp = (10 * 32 + 16) << 16; shooter.y_fp = (10 * 32 + 16) << 16; shooter.hp = shooter.max_hp = gd.units[9].max_hp;
        shooter.facing = shooter.turret_facing = 8;  // East
        shooter.order = d2k::UnitOrder::AttackUnit; shooter.target_entity_id = smg.id;
        cw.mission.units.push_back(shooter);
        cw.rebuild_occupancy(gd);
        const bool pre_neutral = !cw.mission.is_enemy(5, 0);
        for (int t = 0; t < 25; ++t) cw.step(gd, nullptr);
        const bool wall_blocked = (cw.find_building(wall.id) && cw.find_building(wall.id)->hp < wall.max_hp) &&
                                  (cw.find_unit(smg.id) && cw.find_unit(smg.id)->hp == smg.max_hp);
        const bool flipped_hostile = pre_neutral && cw.mission.is_enemy(5, 0);
        // Bomb bare concrete at (16, 12) with 3 Siege shells (W5) -> cumulative tile_damage > 16 cracks concrete
        cw.deselect_all();
        cw.mission.units.back().selected = true;
        for (int k = 0; k < 4; ++k) {
            // Fire W18/W5 ground impact via AttackGround with Siege Tank
            d2k::UnitEntity sg{}; sg.id = cw.mission.next_entity_id++; sg.side = 0; sg.type = 15;
            sg.x_fp = (14 * 32 + 16) << 16; sg.y_fp = (12 * 32 + 16) << 16; sg.hp = sg.max_hp = 1200;
            sg.facing = sg.turret_facing = 8;
            sg.order = d2k::UnitOrder::AttackGround;
            sg.target_ground_x_fp = (16 * 32 + 16) << 16; sg.target_ground_y_fp = (12 * 32 + 16) << 16;
            if (k == 0) cw.mission.units.push_back(sg);
        }
        for (int t = 0; t < 260; ++t) cw.step(gd, nullptr);
        const bool conc_cracked = !cw.mission.at(16, 12).has_concrete || cw.mission.at(16, 12).tile_damage > 0;
        const bool combat_ok = (w_vs_inf == 9 && w_vs_tnk == 10) && wall_blocked && flipped_hostile && conc_cracked;

        // 31c. Engineer 100% HP instant capture + proportional spice theft + docked Harvester conversion
        d2k::GameWorld engw;
        engw.load_mission(data_dir, "A1V1", gd, nullptr);
        engw.mission.events.clear();
        engw.mission.units.clear();
        engw.mission.buildings.clear();
        d2k::BuildingEntity eref{}; eref.id = engw.mission.next_entity_id++; eref.side = 1; eref.type = 21;  // Harkonnen Refinery at 100% HP
        eref.tile_x = 12; eref.tile_y = 12; eref.hp = eref.max_hp = gd.buildings[21].max_hp;
        engw.mission.buildings.push_back(eref);
        engw.economy[1].spice = 1600;
        engw.economy[0].spice = 0; engw.economy[0].spice_drip = 0;
        d2k::UnitEntity dharv{}; dharv.id = engw.mission.next_entity_id++; dharv.side = 1; dharv.original_side = 1; dharv.type = 8;
        // on the dock square (12 + 2, 12 + 1): 0x46d6d0.c:72-82 converts harvesters in state 0xf of this refinery
        dharv.x_fp = (14 * 32 + 16) << 16; dharv.y_fp = (13 * 32 + 16) << 16; dharv.hp = dharv.max_hp = 4500;
        dharv.spice_carried = 300; dharv.order = d2k::UnitOrder::HarvestUnload; dharv.home_refinery_id = eref.id;
        engw.mission.units.push_back(dharv);
        d2k::UnitEntity eng{}; eng.id = engw.mission.next_entity_id++; eng.side = 0; eng.original_side = 0; eng.type = 2;  // Engineer
        eng.x_fp = (12 * 32 + 16) << 16; eng.y_fp = (15 * 32 + 8) << 16; eng.hp = eng.max_hp = 500; eng.selected = true;
        engw.mission.units.push_back(eng);
        engw.rebuild_occupancy(gd);
        (engw.command_capture_building(eref.id, gd, nullptr), flush_orders(engw, gd));
        // entry: walk until adjacent (0x4a47f0), then MoveUnitSimple onto the building square (state 0x17)
        for (int t = 0; t < 250; ++t) engw.step(gd, nullptr);
        // The original captures into a new building object and re-creates the docked harvester in the new
        // side's list (0x46d6d0.c:44-58, 0x46d2e0): look them up by square, not by the old ids.
        const d2k::BuildingEntity* cap_b = nullptr;
        for (const auto& b : engw.mission.buildings) if (b.alive && b.tile_x == 12 && b.tile_y == 12 && b.type == 21) cap_b = &b;
        const d2k::UnitEntity* cap_h = nullptr;
        for (const auto& u : engw.mission.units) if (u.alive && u.type == 8) cap_h = &u;
        const auto* old_h = engw.find_unit(dharv.id);
        const bool eng_cap_ok = cap_b && cap_b->side == 0 && cap_b->hp == eref.max_hp && cap_b->id != eref.id &&
                                (engw.economy[0].spice + engw.economy[0].spice_drip >= 1600) &&
                                cap_h && cap_h->side == 0 && (!old_h || !old_h->alive);

        // 31d. Special units: 100t Devastator meltdown, 1920t Deviator, traveling Sonic wave, <48px stealth reveal, Sardaukar W28 & Grenadier W33
        d2k::GameWorld spu;
        spu.load_mission(data_dir, "A1V1", gd, nullptr);
        spu.mission.events.clear();
        spu.mission.units.clear();
        spu.mission.buildings.clear();
        // Devastator (U17) deploy -> 100t countdown -> explodes & kills nearby enemy tank
        d2k::UnitEntity dev{}; dev.id = spu.mission.next_entity_id++; dev.side = 0; dev.type = 17;
        dev.x_fp = (10 * 32 + 16) << 16; dev.y_fp = (10 * 32 + 16) << 16; dev.hp = dev.max_hp = 5000; dev.selected = true;
        d2k::UnitEntity vic{}; vic.id = spu.mission.next_entity_id++; vic.side = 1; vic.type = 9;
        vic.x_fp = (11 * 32 + 16) << 16; vic.y_fp = (10 * 32 + 16) << 16; vic.hp = vic.max_hp = 2100;
        spu.mission.units = {dev, vic};
        const bool dev_trig = now_b(spu, gd, spu.deploy_selected_mcv(gd, nullptr)) && spu.find_unit(dev.id)->explode_countdown == gd.vars.devastator_explode_delay;
        for (int t = 0; t < 105; ++t) spu.step(gd, nullptr);
        const bool dev_boom_ok = dev_trig && !spu.find_unit(dev.id) && !spu.find_unit(vic.id);

        // Deviator (U14) hits enemy Combat Tank -> converts for 1920 ticks while original side is alive
        spu.mission.units.clear();
        d2k::BuildingEntity side1_anchor{}; side1_anchor.id = spu.mission.next_entity_id++;
        side1_anchor.side = 1; side1_anchor.type = 11; side1_anchor.tile_x = 2; side1_anchor.tile_y = 2;
        side1_anchor.hp = side1_anchor.max_hp = 800;
        spu.mission.buildings.push_back(side1_anchor);
        d2k::UnitEntity dvr{}; dvr.id = spu.mission.next_entity_id++; dvr.side = 0; dvr.type = 14;
        dvr.x_fp = (10 * 32 + 16) << 16; dvr.y_fp = (12 * 32 + 16) << 16; dvr.hp = dvr.max_hp = 1100;
        dvr.facing = dvr.turret_facing = 8; dvr.order = d2k::UnitOrder::AttackUnit;
        d2k::UnitEntity etnk{}; etnk.id = spu.mission.next_entity_id++; etnk.side = 1; etnk.original_side = 1; etnk.type = 9;
        etnk.x_fp = (12 * 32 + 16) << 16; etnk.y_fp = (12 * 32 + 16) << 16; etnk.hp = etnk.max_hp = 2100;
        dvr.target_entity_id = etnk.id;
        spu.mission.units = {dvr, etnk};
        for (int t = 0; t < 20; ++t) spu.step(gd, nullptr);
        // 0x46d2e0: the deviated tank is a new object at the tail of side 0's list (the old one is in 0x11)
        const d2k::UnitEntity* etnk_p = nullptr;
        for (const auto& u : spu.mission.units) if (u.alive && u.type == 9) etnk_p = &u;
        // 0x8fc8c0.c:131-133: the converted unit gets +0x2e = 0xf0 (8-tick units: 1920 ticks) and +0x08 |= 0x1000;
        // UpdateUnit 0x497b90.c:222-226 counts it down by 1 on the unit's (index & 7) phase.
        const bool deviate_1920_ok = etnk_p && etnk_p->side == 0 && (etnk_p->uflags & 0x1000u) != 0 &&
                                     etnk_p->deviate_timer > 0xf0 - 4 && etnk_p->deviate_timer <= 0xf0;
        spu.mission.buildings.pop_back();

        // Sonic Tank (U16) traveling wave damages enemy in front WITHOUT damaging the firing Sonic Tank itself
        spu.mission.units.clear();
        spu.projectiles.clear();
        d2k::UnitEntity son{}; son.id = spu.mission.next_entity_id++; son.side = 0; son.type = 16;
        son.x_fp = (10 * 32 + 16) << 16; son.y_fp = (14 * 32 + 16) << 16; son.hp = son.max_hp = 3000;
        son.facing = son.turret_facing = 8; son.order = d2k::UnitOrder::AttackUnit;
        d2k::UnitEntity stgt{}; stgt.id = spu.mission.next_entity_id++; stgt.side = 1; stgt.type = 9;
        stgt.x_fp = (13 * 32 + 16) << 16; stgt.y_fp = (14 * 32 + 16) << 16; stgt.hp = stgt.max_hp = 2100;
        stgt.fire_cooldown = 99999;  // Isolate Sonic self-wave check from stgt cannon return fire
        son.target_entity_id = stgt.id;
        spu.mission.units = {son, stgt};
        for (int t = 0; t < 35; ++t) spu.step(gd, nullptr);
        const bool sonic_ok = spu.find_unit(son.id) && (spu.find_unit(son.id)->hp == 3000) &&
                              spu.find_unit(stgt.id) && (spu.find_unit(stgt.id)->hp < 2100);

        // Stealth reveal: enemy tank at 40px does NOT reveal Fremen, enemy infantry at 40px DOES reveal Fremen
        spu.mission.units.clear();
        d2k::UnitEntity st_fr{}; st_fr.id = 1; st_fr.side = 0; st_fr.type = 21;
        st_fr.x_fp = (10 * 32) << 16; st_fr.y_fp = (10 * 32) << 16; st_fr.hp = st_fr.max_hp = 700;
        d2k::UnitEntity near_tnk{}; near_tnk.id = 2; near_tnk.side = 1; near_tnk.type = 9;
        near_tnk.x_fp = (10 * 32 + 40) << 16; near_tnk.y_fp = (10 * 32) << 16; near_tnk.hp = near_tnk.max_hp = 2100;
        // Original cloak (0x49f610): persistent +0x08 & 4 set on the first update; the 3x3 detector 0x49f750 only
        // sees infantry (or armed wall/turret corners) whose square has another side's bits; every flip locks
        // +0x31 for 22 ticks, and IsCloaked 0x49f5f0 stays true while +0x31 > 1 after the uncloak.
        st_fr.id = spu.mission.next_entity_id++;
        near_tnk.id = spu.mission.next_entity_id++;
        near_tnk.fire_cooldown = 200;
        spu.mission.units = {st_fr, near_tnk};
        spu.step(gd, nullptr);
        const bool hidden_from_tank = spu.find_unit(st_fr.id) && spu.is_unit_stealthed_from(*spu.find_unit(st_fr.id), 1, gd);
        for (int t = 0; t < 30; ++t) spu.step(gd, nullptr);  // the tank next to it never reveals it
        const bool still_hidden = spu.find_unit(st_fr.id) && spu.is_unit_stealthed_from(*spu.find_unit(st_fr.id), 1, gd);
        d2k::UnitEntity near_inf = near_tnk; near_inf.id = spu.mission.next_entity_id++; near_inf.type = 0;
        near_inf.hp = near_inf.max_hp = gd.units[0].max_hp;
        // on its own square next to the Fremen (on the tank's pixel the 0x49fa50 test would crush it)
        near_inf.x_fp = (10 * 32) << 16; near_inf.y_fp = (10 * 32 + 40) << 16;
        spu.mission.units.push_back(near_inf);
        for (int t = 0; t < 50; ++t) spu.step(gd, nullptr);   // lock (<= 22) + uncloak fade (22)
        const bool seen_by_inf = spu.find_unit(st_fr.id) && !spu.is_unit_stealthed_from(*spu.find_unit(st_fr.id), 1, gd);
        const bool stealth_rule_ok = hidden_from_tank && still_hidden && seen_by_inf;

        // Grenadier (U27) corpse delayed W33 blast damages adjacent enemy
        spu.mission.units.clear();
        spu.corpses.clear();
        d2k::UnitEntity grn{}; grn.id = 10; grn.side = 0; grn.type = 27;
        grn.x_fp = (10 * 32 + 16) << 16; grn.y_fp = (10 * 32 + 16) << 16; grn.hp = 10; grn.max_hp = 600;
        d2k::UnitEntity adj{}; adj.id = 11; adj.side = 1; adj.type = 0;
        adj.x_fp = (10 * 32 + 28) << 16; adj.y_fp = (10 * 32 + 16) << 16; adj.hp = adj.max_hp = 600;
        d2k::UnitEntity snp{}; snp.id = 12; snp.side = 1; snp.type = 0;
        snp.x_fp = (12 * 32 + 16) << 16; snp.y_fp = (10 * 32 + 16) << 16; snp.hp = snp.max_hp = 600;
        snp.facing = 24; snp.order = d2k::UnitOrder::AttackUnit; snp.target_entity_id = grn.id;
        spu.mission.units = {grn, adj, snp};
        for (int t = 0; t < 30; ++t) spu.step(gd, nullptr);
        const bool gren_blast_ok = (!spu.find_unit(grn.id)) && (!spu.find_unit(adj.id) || spu.find_unit(adj.id)->hp < 600);

        // 31e. Immediate Palace Fremen/Saboteur spawn (B56 beh==19!), Harkonnen Death Hand cluster missile, 3 shootable Ornithopters + Rocket Turret AA
        d2k::GameWorld sww;
        sww.load_mission(data_dir, "H1V1", gd, nullptr);
        sww.mission.events.clear();
        sww.mission.units.clear();
        sww.mission.buildings.clear();
        // Harkonnen Palace (B57 beh==17) at (10, 10) -> launches flying DeathHandMissile from roof (+60, -9 px)
        d2k::BuildingEntity hpal{}; hpal.id = sww.mission.next_entity_id++; hpal.side = 1; hpal.type = 57;
        hpal.tile_x = 10; hpal.tile_y = 10; hpal.hp = hpal.max_hp = gd.buildings[57].max_hp;
        sww.mission.buildings.push_back(hpal);
        charge_special(sww, sww.player_side(), 24, gd);
        // ModelAddUnit(side, DH, palace square, offsets template +0x62 / +0x63) (0x49e860.c:23-30)
        const bool dh_launched = now_b(sww, gd, sww.fire_superweapon_at(18, 18, gd, nullptr)) &&
                                 static_cast<size_t>(air_count(sww)) == 1 && first_air(sww, 10, gd) != nullptr &&
                                 (first_air(sww, 10, gd)->x_fp >> 16) == (10 * 32 + 16 + gd.buildings[57].rally_dx);
        bool dh_exploded = false;
        for (int t = 0; t < 260; ++t) {   // 21-tick launch delay, north to y < -2 squares, then south (7.5 px/tick)
            sww.step(gd, nullptr);
            for (const auto& e : sww.explosions) {
                if (e.type == gd.special_indices.exp_deathhand) dh_exploded = true;
            }
        }
        // Atreides Ornithopter airstrike spawns 3 Ornithopters, and enemy Rocket Turret (W12, can_target_air=1) shoots at them
        d2k::GameWorld aaw;
        aaw.load_mission(data_dir, "A1V1", gd, nullptr);
        aaw.mission.events.clear();
        aaw.mission.units.clear();
        aaw.mission.buildings.clear();
        for (int x = 5; x <= 12; ++x)
            for (int y = 9; y <= 15; ++y)
                { aaw.mission.at(x, y).flags |= 0x6000u; aaw.mission.at(x, y).oflags = (aaw.mission.at(x, y).oflags & ~0xe001e800u) | (aaw.mission.at(x, y).flags & 0xe001e800u); }
        d2k::BuildingEntity aht{}; aht.id = aaw.mission.next_entity_id++; aht.side = 0; aht.type = 32;
        aht.tile_x = 6; aht.tile_y = 6; aht.hp = aht.max_hp = 1000; aht.upgrade_level = 1;
        d2k::BuildingEntity apal{}; apal.id = aaw.mission.next_entity_id++; apal.side = 0; apal.type = 56;  // B56 = ATREIDES PALACE
        apal.tile_x = 6; apal.tile_y = 10; apal.hp = apal.max_hp = 1000;
        // Enemy Harkonnen Wind Traps + Rocket Turret (B66, W12)
        int rtur_type = 65;
        for (size_t bi = 0; bi < gd.buildings.size(); ++bi) {
            if (gd.buildings[bi].behavior == 16 && gd.buildings[bi].primary_weapon == 12) { rtur_type = static_cast<int>(bi); break; }
        }
        d2k::BuildingEntity ewt{}; ewt.id = aaw.mission.next_entity_id++; ewt.side = 1; ewt.type = 11;
        ewt.tile_x = 14; ewt.tile_y = 14; ewt.hp = ewt.max_hp = 1000;
        d2k::BuildingEntity ert{}; ert.id = aaw.mission.next_entity_id++; ert.side = 1; ert.type = static_cast<uint8_t>(rtur_type);
        ert.tile_x = 12; ert.tile_y = 14; ert.hp = ert.max_hp = 1000;
        aaw.mission.buildings = {aht, apal, ewt, ert};
        aaw.rebuild_occupancy(gd);   // the cleared A1V1 units' tile bits (0x442c20 reads the exit square)
        aaw.recalc_power(0, gd);
        aaw.recalc_power(1, gd);
        // Immediate Palace Fremen spawn on start_unit_production(21) without target click
        charge_special(aaw, aaw.player_side(), 21, gd);
        const bool imm_fremen_ok = now_b(aaw, gd, aaw.start_unit_production(21, gd, nullptr)) &&
                                   aaw.superweapon_charge == 0 && aaw.mission.units.size() == gd.vars.number_of_fremen;
        charge_special(aaw, aaw.player_side(), 20, gd);
        const bool three_orni = now_b(aaw, gd, aaw.fire_airstrike_at(12, 14, gd, nullptr)) && static_cast<size_t>(air_count(aaw)) == 3;
        bool aa_damaged = false;
        for (int t = 0; t < 600 && !aa_damaged; ++t) {
            aaw.step(gd, nullptr);
            for (const auto& au : aaw.mission.units) {
                if (au.type == 20 && ((au.uflags & 0x40u) != 0) && (au.hp < au.max_hp || !au.alive)) aa_damaged = true;
            }
        }

        // 31f. Real U25 Sandworm: ignores walking infantry on sand, hunts deployed Thumper, & retreats at <50% HP
        d2k::GameWorld wmw;
        wmw.load_mission(data_dir, "A1V1", gd, nullptr);
        wmw.mission.events.clear();
        wmw.mission.units.clear();
        wmw.mission.buildings.clear();
        wmw.worms_level = 1;
        for (int x = 8; x <= 20; ++x)
            for (int y = 8; y <= 20; ++y) {
                wmw.mission.at(x, y).flags |= 0x10000u; wmw.mission.at(x, y).oflags = (wmw.mission.at(x, y).oflags & ~0xe001e800u) | (wmw.mission.at(x, y).flags & 0xe001e800u);
                wmw.mission.at(x, y).has_concrete = false;
                wmw.mission.at(x, y).occupied_building = 0;
            }
        // ModelAddUnit worm (state 0x1d, +0x25 = initial sleep); woken at once for the test (+0x25 = 0)
        const int wrm_i = d2k::origair::orig_455870_add_unit(wmw, gd, 7, 25, 10, 10, 10, 10);
        const int wrm_id = (wrm_i >= 0) ? wmw.mission.units[static_cast<size_t>(wrm_i)].id : 0;
        if (wrm_i >= 0) wmw.mission.units[static_cast<size_t>(wrm_i)].f25 = 0;
        d2k::UnitEntity winf{}; winf.id = wmw.mission.next_entity_id++; winf.side = 0; winf.type = 0;
        winf.x_fp = (12 * 32 + 16) << 16; winf.y_fp = (10 * 32 + 16) << 16; winf.hp = winf.max_hp = 600;
        wmw.mission.units.push_back(winf);
        wmw.rebuild_occupancy(gd);
        for (int t = 0; t < 10; ++t) wmw.step(gd, nullptr);
        // 0x44d630 only looks at vehicle squares (0x8): infantry is no prey (0x497b90.c:1647-1652)
        uint8_t qx = 0, qy = 0;
        const auto* wrm0 = wmw.find_unit(wrm_id);
        const bool worm_ignored_inf = wrm0 && !d2k::origair::orig_44d630_unit(wmw, wrm0->bf_x, wrm0->bf_y, &qx, &qy) &&
                                      wmw.find_unit(winf.id) != nullptr;
        // Deploy Thumper (U3 beh==14) on sand -> state 0x1c finds it with 0x44d500 (0x497b90.c:1762-1786)
        d2k::UnitEntity thmp{}; thmp.id = wmw.mission.next_entity_id++; thmp.side = 0; thmp.type = 3;
        thmp.x_fp = (15 * 32 + 16) << 16; thmp.y_fp = (10 * 32 + 16) << 16; thmp.hp = thmp.max_hp = 375; thmp.selected = true;
        wmw.deselect_all(); thmp.selected = true;
        wmw.mission.units.push_back(thmp);
        wmw.rebuild_occupancy(gd);
        const bool thmp_deployed = now_b(wmw, gd, wmw.deploy_selected_mcv(gd, nullptr)) && wmw.find_unit(thmp.id)->st == d2k::OrigState::Thumper;
        {
            auto* wm = wmw.find_unit(wrm_id);
            wm->st = d2k::OrigState::Worm1C;   // between two hunts
            wm->f25 = 0;
        }
        wmw.step(gd, nullptr);
        const auto* wm1 = wmw.find_unit(wrm_id);
        const bool worm_hunted_thmp = wm1 && wm1->st == d2k::OrigState::Worm1B && wm1->dest_x == 15 && wm1->dest_y == 10;
        // Below half hp in state 0x1b -> state 0x1d with +0x25 = SandWormShotSleep, submerged (+0x08 & 4)
        wmw.find_unit(wrm_id)->hp = 4000;
        wmw.step(gd, nullptr);
        wmw.step(gd, nullptr);
        const auto* wm2 = wmw.find_unit(wrm_id);
        const bool worm_retreated = wm2 && wm2->st == d2k::OrigState::Worm1D && (wm2->uflags & 4u) != 0 &&
                                    wm2->f25 == gd.vars.sandworm_shot_sleep;
        const bool worm_ok = worm_ignored_inf && thmp_deployed && worm_hunted_thmp && worm_retreated;

        // 31g. Campaign AI ai_init_bldgs rebuild-in-place (A5V1 Side 1 Harkonnen base) + TECHPOS.BIN 6-player Skirmish spawns
        d2k::GameWorld aiw;
        aiw.load_mission(data_dir, "A5V1", gd, nullptr);
        aiw.mission.events.clear();
        aiw.mission.units.clear();
        aiw.economy[1].cash = 20000;
        // Ensure Side 1 owns a ConYard + adequate Wind Trap power and destroy one of its pre-placed ai_init_bldgs
        d2k::BuildingEntity aicy{}; aicy.id = aiw.mission.next_entity_id++; aicy.side = 1; aicy.type = 1;
        aicy.tile_x = 4; aicy.tile_y = 4; aicy.hp = aicy.max_hp = gd.buildings[1].max_hp;
        aiw.mission.buildings.push_back(aicy);
        for (int wk = 0; wk < 4; ++wk) {
            d2k::BuildingEntity wtb{}; wtb.id = aiw.mission.next_entity_id++; wtb.side = 1; wtb.type = 11;
            wtb.tile_x = 8 + wk * 2; wtb.tile_y = 4; wtb.hp = wtb.max_hp = gd.buildings[11].max_hp;
            aiw.mission.buildings.push_back(wtb);
        }
        int destroyed_tx = -1, destroyed_ty = -1, destroyed_type = -1;
        for (const auto& ib : aiw.mission.ai_init_bldgs[1]) {
            if (ib.bldg_type < gd.buildings.size() && gd.buildings[ib.bldg_type].behavior != 14 && gd.buildings[ib.bldg_type].behavior != 15) {
                destroyed_tx = ib.tile_x; destroyed_ty = ib.tile_y; destroyed_type = ib.bldg_type;
                break;
            }
        }
        for (auto& b : aiw.mission.buildings) {
            if (b.alive && b.side == 1 && b.tile_x == destroyed_tx && b.tile_y == destroyed_ty) b.alive = false;
        }
        aiw.rebuild_occupancy(gd);
        aiw.recalc_power(1, gd);
        bool ai_rebuilt_inplace = false;
        for (int t = 0; t < 900 && !ai_rebuilt_inplace; ++t) {
            aiw.step(gd, nullptr);
            for (const auto& b : aiw.mission.buildings) {
                if (b.alive && b.side == 1 && b.tile_x == destroyed_tx && b.tile_y == destroyed_ty && b.type == destroyed_type) {
                    ai_rebuilt_inplace = (t > 40);  // Must build through real bldg_queue, never instant tick-0 spawn
                    break;
                }
            }
        }
        d2k::GameWorld sk6;
        d2k::SkirmishConfig cfg6;
        cfg6.map_code = "6PLAY1"; cfg6.player_house = 0; cfg6.start_cash = 5000; cfg6.unit_count = 5; cfg6.num_ai = 5;
        const bool sk6_ok = sk6.load_skirmish(data_dir, cfg6, gd, nullptr);
        int active_mcvs = 0;
        for (const auto& u : sk6.mission.units) {
            if (u.alive && u.type < gd.units.size() && gd.units[u.type].behavior == 6) ++active_mcvs;
        }

        std::printf("  [Info] Mod4: move=%d comb=%d(w=%d/%d,wall=%d,flip=%d,crack=%d) eng=%d dev=%d dev1920=%d son=%d stl=%d grn=%d dh=%d/%d aa=%d/%d/%d worm=%d ai_reb=%d sk6=%d(mcvs=%d)\n",
                    move_ok ? 1 : 0, combat_ok ? 1 : 0, w_vs_inf, w_vs_tnk, wall_blocked ? 1 : 0, flipped_hostile ? 1 : 0, conc_cracked ? 1 : 0,
                    eng_cap_ok ? 1 : 0, dev_boom_ok ? 1 : 0, deviate_1920_ok ? 1 : 0, sonic_ok ? 1 : 0, stealth_rule_ok ? 1 : 0, gren_blast_ok ? 1 : 0,
                    dh_launched ? 1 : 0, dh_exploded ? 1 : 0, imm_fremen_ok ? 1 : 0, three_orni ? 1 : 0, aa_damaged ? 1 : 0,
                    worm_ok ? 1 : 0, ai_rebuilt_inplace ? 1 : 0, sk6_ok ? 1 : 0, active_mcvs);
        check(move_ok && combat_ok && eng_cap_ok && dev_boom_ok && deviate_1920_ok && sonic_ok &&
              stealth_rule_ok && gren_blast_ok && dh_launched && dh_exploded && imm_fremen_ok &&
              three_orni && aa_damaged && worm_ok && ai_rebuilt_inplace && sk6_ok && active_mcvs >= 4,
              "Module 4: 1.1x concrete/pushing, dual-weapon/wall-block/concrete-crack, 100% Engineer capture, Devastator/Deviator/Sonic/Stealth, Death Hand/Ornithopter AA, U25 Sandworm & AI rebuild");
    }

    // 32. Module 5: RGB555 additive/translucent50/white_add/grey/stealth/silhouette/sonic-lens blitters,
    //     BUILEXP multi-point emitters & one-shot anim2_ticks, B7 3x3 Concrete unlock, 1x1 tactical Radar,
    //     Refinery/Silo/Harvester/Saboteur pips, FONTCOL Ready/Timer, and 640x400 + 1280x720 render_world pass
    {
        d2k::Framebuffer tfb(96, 96);
        const d2k::ClipRect tclip{0, 0, 96, 96};
        // Fill gradient pattern for sonic lens & blend tests
        for (int y = 0; y < 96; ++y) {
            for (int x = 0; x < 96; ++x) {
                tfb.pixels16()[y * 96 + x] = static_cast<uint16_t>((((x & 31) << 10) | ((y & 31) << 5) | ((x + y) & 31)));
            }
        }
        // 0x42ada0 writes the refracted surface into the lens image: (6,6) -> d=-2 -> 8 + (-4)/3 = 7 -> (23,23)
        d2k::SpriteR16 lens_img;
        lens_img.width = lens_img.height = 16; lens_img.bpp = 16; lens_img.pixels16.assign(256, 0);
        const uint16_t pre_lens = tfb.pixels16()[22 * 96 + 22];
        const bool lens_refracted = tfb.sample_lens_image(16, 16, lens_img) &&
                                    lens_img.pixels16[6 * 16 + 6] == tfb.pixels16()[23 * 96 + 23] &&
                                    lens_img.pixels16[6 * 16 + 6] != pre_lens &&
                                    tfb.pixels16()[22 * 96 + 22] == pre_lens;   // the surface itself is not written

        tfb.clear(static_cast<uint16_t>((16u << 10) | (16u << 5) | 16u));
        d2k::SpriteR16 test_spr;
        test_spr.width = 8; test_spr.height = 8; test_spr.bpp = 16;
        test_spr.pixels16.assign(64, static_cast<uint16_t>((20u << 10) | (10u << 5) | 4u));
        tfb.blit_sprite_additive(0, 0, &test_spr, tclip, nullptr);
        const uint16_t p_add = tfb.pixels16()[0];  // r = min(31, 16+20) = 31, g = 26, b = 20
        tfb.blit_sprite_translucent50(10, 0, &test_spr, tclip, nullptr);
        const uint16_t p_50 = tfb.pixels16()[10];  // 50/50 blend between (16,16,16) and (20,10,4) -> (18,13,10)
        tfb.blit_sprite_silhouette_shadow(20, 0, &test_spr, tclip);
        const uint16_t p_shd = tfb.pixels16()[20]; // 50% darken of (16,16,16) -> (8,8,8)
        tfb.blit_sprite_grey(30, 0, &test_spr, tclip, false, nullptr);
        const uint16_t p_gry = tfb.pixels16()[30]; // (20+10+4)/6 + 3 = 8 -> (8,8,8)
        const bool blitters_ok = (((p_add >> 10) & 31u) == 31u) &&
                                 (((p_50 >> 10) & 31u) == 18u) &&
                                 (((p_shd >> 10) & 31u) == 8u) &&
                                 (((p_gry >> 10) & 31u) == ((p_gry >> 5) & 31u));

        // BUILEXP multi-point emitters + ConYard one-shot anim2_ticks + B7 3x3 Concrete unlock on upgraded ConYard
        d2k::GameWorld rw;
        rw.load_mission(data_dir, "A1V1", gd, nullptr);
        rw.mission.events.clear();
        rw.shroud_enabled = false;
        rw.mission.side_tech[0] = 7;
        rw.economy[0].cash = 10000;
        rw.economy[0].spice = 1800;
        rw.mission.mission_timer = 3750;  // 02:30 countdown
        for (auto& b : rw.mission.buildings) {
            if (b.alive && b.side == 0 && b.type == 0) {
                b.hp = b.max_hp / 5;      // <25% HP -> BUILEXP multi-point fire & smoke
                b.upgrade_level = 1;      // Upgraded ConYard -> unlocks B7 (3x3 Concrete)
            }
        }
        rw.economy[0].group_upgrade_level[0] = 1;
        rw.refresh_buildable_lists(gd);
        const bool has_conc_2x2 = std::find(rw.buildable_buildings.begin(), rw.buildable_buildings.end(), 4) != rw.buildable_buildings.end();
        const bool has_conc_3x3 = std::find(rw.buildable_buildings.begin(), rw.buildable_buildings.end(), 7) != rw.buildable_buildings.end();

        // Start building production so ConYard triggers one-shot anim2_ticks
        now_b(rw, gd, rw.start_building_production(10, gd, nullptr));
        for (int t = 0; t < 55; ++t) rw.step(gd, nullptr);
        // The yard's crane (anim2 once, +0x28 |= 0x20) is started by placing a building (0x4563ef.c:185-189), not by
        // production (our old invented "active_op" trigger): none while producing, one cycle after a placement.
        bool crane_while_producing = false;
        for (const auto& b : rw.mission.buildings) {
            if (b.alive && b.side == 0 && b.type == 0 && (b.bflags & d2k::origbldg::kFAnim2Once) != 0) crane_while_producing = true;
        }
        bool placed_one = false;
        for (int r = 1; r < 12 && !placed_one; ++r) {
            for (int dy = -r; dy <= r && !placed_one; ++dy) {
                for (int dx = -r; dx <= r && !placed_one; ++dx) {
                    const int cpi = d2k::origbldg::primary_building(rw, gd, 0, 2);
                    if (cpi < 0) break;
                    const auto& cyb = rw.mission.buildings[static_cast<size_t>(cpi)];
                    if (rw.can_place_building(0, 10, cyb.tile_x + dx, cyb.tile_y + dy, gd)) {
                        placed_one = rw.place_building(0, 10, cyb.tile_x + dx, cyb.tile_y + dy, gd, nullptr);
                    }
                }
            }
        }
        rw.step(gd, nullptr);
        bool saw_anim2 = false;
        {
            const int cpi = d2k::origbldg::primary_building(rw, gd, 0, 2);
            if (cpi >= 0) {
                const auto& cyb = rw.mission.buildings[static_cast<size_t>(cpi)];
                // (+0x3f advances only at >= half hp, 0x49b7f0.c:32: the yard here is at 20%)
                saw_anim2 = placed_one && !crane_while_producing && (cyb.bflags & d2k::origbldg::kFAnim2Once) != 0;
            }
        }
        // Add selected Refinery, Silo, Harvester, Saboteur, matured SpiceBloom,Crate & Sonic projectile, then render at 640x400 & 1280x720
        d2k::BuildingEntity r_ref{}; r_ref.id = rw.mission.next_entity_id++; r_ref.side = 0; r_ref.type = 20;
        r_ref.tile_x = 10; r_ref.tile_y = 10; r_ref.x_fp = (10 * 32) << 16; r_ref.y_fp = (10 * 32 + 96) << 16;
        r_ref.hp = r_ref.max_hp = 2000; r_ref.selected = true; r_ref.upgrade_level = 1;
        d2k::BuildingEntity r_sil{}; r_sil.id = rw.mission.next_entity_id++; r_sil.side = 0; r_sil.type = 23;
        r_sil.tile_x = 14; r_sil.tile_y = 10; r_sil.x_fp = (14 * 32) << 16; r_sil.y_fp = (14 * 32 + 64) << 16;
        r_sil.hp = r_sil.max_hp = 1000; r_sil.selected = true;
        rw.mission.buildings.push_back(r_ref);
        rw.mission.buildings.push_back(r_sil);
        d2k::UnitEntity r_sab{}; r_sab.id = rw.mission.next_entity_id++; r_sab.side = 0; r_sab.type = 23;
        r_sab.x_fp = (11 * 32 + 16) << 16; r_sab.y_fp = (13 * 32 + 16) << 16;
        r_sab.hp = r_sab.max_hp = 500; r_sab.saboteur_cloaked = true; r_sab.cloak_energy = 128; r_sab.selected = true;
        rw.mission.units.push_back(r_sab);
        rw.crates.push_back({12, 13, 4, true, 50});  // kind==4 trap crate -> still renders crate_sprites[0]
        rw.spice_blooms.push_back({13, 13, 400, 255, true, true});
        d2k::Projectile son_p{}; son_p.id = 999; son_p.side = 0; son_p.weapon_id = 17;
        son_p.x_fp = (12 * 32) << 16; son_p.y_fp = (12 * 32) << 16; son_p.sonic_wave = true; son_p.alive = true;
        rw.projectiles.push_back(son_p);

        d2k::DuneFont fs, fl;
        fs.load(data_dir + "/FONT.FNT", data_dir + "/bin/FONT.BIN");
        fl.load(data_dir + "/FONTCOL.FNT", data_dir + "/bin/FONT.BIN");
        fl.load_palette(data_dir + "/FONTCOL.FPL");

        d2k::Framebuffer fb640(640, 400), fb720(1280, 720);
        d2k::RenderInput rin{};
        rin.cam_x = 8 * 32; rin.cam_y = 8 * 32; rin.mouse_x = 200; rin.mouse_y = 200;
        rin.mouse_in_window = true; rin.mouse_still_ticks = 25;
        d2k::render_world(fb640, gd, sd_uibb, sd_layout, fs, fl, rw, rin);
        d2k::render_world(fb720, gd, hd_uibb, hd_layout, fs, fl, rw, rin);
        const bool render_ok = (fb640.pixels16()[24 * 640 + 425] != 0 || fb640.pixels16()[28 * 640 + 425] != 0) &&
                               (fb720.pixels16()[200 * 1280 + 200] != 0);

        std::printf("  [Info] Mod5: lens=%d blit=%d conc2=%d conc3=%d anim2=%d render=%d\n",
                    lens_refracted ? 1 : 0, blitters_ok ? 1 : 0, has_conc_2x2 ? 1 : 0,
                    has_conc_3x3 ? 1 : 0, saw_anim2 ? 1 : 0, render_ok ? 1 : 0);
        check(lens_refracted && blitters_ok && has_conc_2x2 && has_conc_3x3 && saw_anim2 && render_ok,
              "Module 5: RGB555 blend modes & Sonic lens, BUILEXP & anim2_ticks, 2x2+3x3 Concrete, 1x1 Radar, 4 Pips, FONTCOL Timer & 640x400/1280x720 HUD");
    }

    // 33. Module 6: Indexed 8-bit BMP transparency/shadow, runtime .uil Mentat parser (all 27 missions),
    //     Rank1..12 formula, 5-AI + NetColour Skirmish setup, MCV deploy check, Next-Unit & additive groups
    {
        d2k::UiImage tick_bmp, cross_bmp, dagger_bmp;
        const bool tick_ok = d2k::UiManager::load_bmp8(data_dir + "/UI_GFX/TICK.BMP", tick_bmp) &&
                             d2k::UiManager::load_bmp8(data_dir + "/UI_GFX/CROSS.BMP", cross_bmp) &&
                             tick_bmp.is_indexed8 && !tick_bmp.has_shadow_idx1 &&
                             tick_bmp.is_transparent_at(2, 2) && !tick_bmp.is_transparent_at(0, 0) &&
                             cross_bmp.is_transparent_at(0, 0);
        const bool dag_ok = d2k::UiManager::load_bmp8(data_dir + "/UI_GFX/ATPOINT.BMP", dagger_bmp) &&
                            dagger_bmp.is_indexed8 && dagger_bmp.has_shadow_idx1 &&
                            dagger_bmp.is_transparent_at(0, 0);

        d2k::UiManager tui;
        tui.load_assets(data_dir, &gd);
        int valid_mentat = 0;
        for (uint8_t h = 0; h < 3; ++h) {
            for (int m = 1; m <= 9; ++m) {
                if (tui.load_mentat_briefing_pages(h, m) && !tui.mentat_pages[0].body_key.empty()) {
                    ++valid_mentat;
                }
            }
        }
        tui.load_mentat_briefing_pages(0, 1);
        const bool a1_lore_ok = (tui.mentat_pages.size() == 7 && tui.mentat_pages[1].gfx_name == "a_harv");
        const bool rank_ok = (d2k::UiManager::compute_rank_index(100) == 0 &&
                              d2k::UiManager::compute_rank_index(250) == 1 &&
                              d2k::UiManager::compute_rank_index(300) == 2 &&
                              d2k::UiManager::compute_rank_index(350) == 3 &&
                              d2k::UiManager::compute_rank_index(500) == 4 &&
                              d2k::UiManager::compute_rank_index(650) == 5 &&
                              d2k::UiManager::compute_rank_index(800) == 6 &&
                              d2k::UiManager::compute_rank_index(950) == 7 &&
                              d2k::UiManager::compute_rank_index(1100) == 8 &&
                              d2k::UiManager::compute_rank_index(1200) == 9 &&
                              d2k::UiManager::compute_rank_index(1300) == 10 &&
                              d2k::UiManager::compute_rank_index(1350) == 11 &&
                              tui.get_campaign_enemy_house(0, 1, false) == 1 &&
                              tui.get_campaign_enemy_house(0, 3, false) == 2);

        d2k::SkirmishConfig sk6;
        sk6.map_code = "6PLAY1";
        sk6.player_house = 0;
        sk6.player_colour = 3;  // Purple -> COLOURS.BIN[3]
        sk6.num_ai = 5;
        d2k::GameWorld sw6;
        const bool sk6_loaded = sw6.load_skirmish(data_dir, sk6, gd, nullptr);
        uint8_t col_mask = 0;
        int mcv_count = 0;
        for (int s = 0; s < 6; ++s) col_mask |= static_cast<uint8_t>(1u << (sw6.mission.side_color[s] & 7u));
        for (const auto& u : sw6.mission.units) {
            if (u.alive && u.type < gd.units.size() && gd.units[u.type].behavior == 6) ++mcv_count;
        }
        const bool sk6_ok = sk6_loaded && sw6.mission.side_color[0] == 3 && col_mask == 0x6Fu && mcv_count == 6;

        // Test can_deploy_mcv, select_next_unit, center_on_selected & additive recall_control_group
        bool ctrl_ok = false;
        if (sk6_loaded) {
            int cx = 0, cy = 0;
            const bool n1 = sw6.select_next_unit(cx, cy, gd, nullptr);
            sw6.assign_control_group(1);
            const bool n2 = sw6.select_next_unit(cx, cy, gd, nullptr);
            sw6.assign_control_group(2);
            sw6.deselect_all();
            sw6.recall_control_group(1, cx, cy, false);
            sw6.recall_control_group(2, cx, cy, true);
            int sel_cnt = 0;
            bool mcv_check = false;
            for (const auto& u : sw6.mission.units) {
                if (u.alive && u.side == 0 && u.selected) ++sel_cnt;
                if (u.alive && u.side == 0 && u.type < gd.units.size() && gd.units[u.type].behavior == 6) {
                    mcv_check = sw6.can_deploy_mcv(u, gd);
                }
            }
            ctrl_ok = n1 && n2 && (sel_cnt == 2) && sw6.center_on_selected(cx, cy) && mcv_check;
        }

        std::printf("  [Info] Mod6: tick=%d dag=%d mentat=%d/27 a1lore=%d rank=%d sk6=%d ctrl=%d credits=%zu\n",
                    tick_ok ? 1 : 0, dag_ok ? 1 : 0, valid_mentat, a1_lore_ok ? 1 : 0,
                    rank_ok ? 1 : 0, sk6_ok ? 1 : 0, ctrl_ok ? 1 : 0, tui.credit_lines.size());
        check(tick_ok && dag_ok && valid_mentat == 27 && a1_lore_ok && rank_ok && sk6_ok && ctrl_ok && tui.credit_lines.size() > 300,
              "Module 6: 8-bit BMP transparency & shadow, 27-mission .uil Mentat briefings, Rank1..12, 6-player NetColour Skirmish & hotkeys");
    }

    // 33b. 8 sides (user decision 2026-12-03; the original's map set-up takes 8, the 6 was its network host code)
    {
        auto mcvs = [&](const d2k::GameWorld& w) {
            int n = 0;
            for (const auto& u : w.mission.units)
                if (u.alive && u.type < gd.units.size() && gd.units[u.type].behavior == 6) ++n;
            return n;
        };
        // skirmish, test seed: 1 human + 7 AI, every colour once
        d2k::SkirmishConfig sk8;
        sk8.map_code = "6PLAY1";
        sk8.player_colour = 3;
        sk8.num_ai = 7;
        d2k::GameWorld w8;
        const bool sk8_loaded = w8.load_skirmish(data_dir, sk8, gd, nullptr);
        uint8_t mask8 = 0;
        int active8 = 0;
        for (int s = 0; s < 8; ++s) {
            mask8 |= static_cast<uint8_t>(1u << (w8.mission.side_color[s] & 7u));
            active8 += w8.side_active[s] ? 1 : 0;
        }
        const bool sk8_ok = sk8_loaded && active8 == 8 && mask8 == 0xFFu && mcvs(w8) == 8;

        // skirmish, live seed: sides 1..5 draw their colours exactly as in a 6-side game, sides 7 / 8 take 4 / 7
        d2k::SkirmishConfig a = sk8, b = sk8;
        a.random_seed = b.random_seed = 777u;
        a.num_ai = 5;
        d2k::GameWorld wa, wb;
        bool col_ok = wa.load_skirmish(data_dir, a, gd, nullptr) && wb.load_skirmish(data_dir, b, gd, nullptr);
        for (int s = 0; s < 6; ++s) col_ok = col_ok && wa.mission.side_color[s] == wb.mission.side_color[s];
        col_ok = col_ok && wb.mission.side_color[6] == 4 && wb.mission.side_color[7] == 7 && mcvs(wb) == 8;

        // MP lobby: host + 7 AI through host_set_match_options / host_initiate_start, then two peers' worlds in step
        d2k::LockstepSession hs;
        d2k::MultiplayerMatchConfig mc{};
        bool mp_ok = hs.host_room(d2k::MpTransportMode::DirectIp, "Eight", "Host", 0, 6, "6PLAY1", 8, "", 0);
        if (mp_ok) {
            hs.host_set_match_options("6PLAY1", 2, 7, 7000, 7, true, 1, 8);
            mp_ok = hs.ai_players() == 7 && hs.host_initiate_start(4242u, data_dir) && hs.consume_match_launch_ready(mc);
        }
        hs.shutdown();
        uint8_t mp_mask = 0;
        int mp_active = 0;
        for (int s = 0; s < 8; ++s) {
            if (!mc.slots[s].active) continue;
            ++mp_active;
            mp_mask |= static_cast<uint8_t>(1u << (mc.slots[s].colour & 7u));
        }
        d2k::GameWorld p1, p2;
        mp_ok = mp_ok && mp_active == 8 && mp_mask == 0xFFu && mc.slots[0].colour == 4 &&
                p1.load_multiplayer(data_dir, mc, gd, nullptr) && p2.load_multiplayer(data_dir, mc, gd, nullptr) &&
                mcvs(p1) == 8;
        int mp_sides = 0;
        for (int s = 0; s < 8; ++s) mp_sides += p1.side_active[s] ? 1 : 0;
        bool sync_ok = mp_ok && mp_sides == 8;
        for (int t = 0; t < 1500 && sync_ok; ++t) {
            p1.step(gd, nullptr);
            p2.step(gd, nullptr);
            w8.step(gd, nullptr);
            sync_ok = p1.compute_sync_crc32() == p2.compute_sync_crc32();
        }
        int yards = 0;
        for (const auto& bl : p1.mission.buildings)
            if (bl.alive && bl.type < gd.buildings.size() && gd.buildings[bl.type].behavior == 2) ++yards;
        std::printf("  [Info] 8 sides: sk8=%d col=%d mp=%d sides=%d sync=%d yards=%d\n", sk8_ok ? 1 : 0, col_ok ? 1 : 0,
                    mp_ok ? 1 : 0, mp_sides, sync_ok ? 1 : 0, yards);
        check(sk8_ok && col_ok && mp_ok && sync_ok && yards >= 7,
              "8 sides: skirmish 1+7 AI and MP lobby host+7 AI, every colour once, 1500 ticks in sync");
    }
}

}  // namespace d2k_selftest
