#include "selftest/test_common.h"

namespace d2k_selftest {

// Phase 4G and later fixes (guard / idle, LAN, hotkeys, crates, battle chain, Phase E)
void run_suite_late(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd) {
    // =========================================================================
    // Phase 4G: 1:1 Original Idle vs Guard + CAIGroup Hate-Sharing (0x497b90 / 0x41f670 / 0x420140),
    //           Repair Pad Passability & Open-Corner Hit-Test (0x8d9e20:54 / 0x4a5640),
    //           Player Harvester Spice Move & Infantry Crush (0x497b90:658 / 0x457810 / 0x8dc980),
    //           AI Harvester Crush & <25% HP Retreat (0x421fa0 / 0x41c070), & Top-Edge ConYard + v5 Save/Load
    // =========================================================================
    {
        d2k::SkirmishConfig gsc{};
        gsc.map_code = "2PLAY1";
        gsc.crates_enabled = false;
        gsc.worms_level = 0;
        gsc.unit_count = 0;

        auto setup_flat_world = [&](d2k::GameWorld& w) {
            w.load_skirmish(data_dir, gsc, gd, nullptr);
            w.mission.units.clear();
            w.mission.buildings.clear();
            w.spice_blooms.clear();
            for (int y = 0; y < w.mission.height; ++y) {
                for (int x = 0; x < w.mission.width; ++x) {
                    auto& c = w.mission.at(x, y);
                    c.flags = 0x1E000u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);  // walkable + drivable + buildable + sand
                    c.spice_level = 0;
                    c.has_concrete = false;
                    c.occupied_building = 0;
                }
            }
        };
        auto add_b = [&](d2k::GameWorld& w, uint8_t s, int btype, int bx, int by) -> int {
            d2k::BuildingEntity b{};
            b.id = w.mission.next_entity_id++;
            b.side = s;
            b.type = static_cast<uint8_t>(btype);
            b.tile_x = bx;
            b.tile_y = by;
            b.x_fp = (bx * 32) << 16;
            b.y_fp = (by * 32 + gd.buildings[btype].y_pixel_offset) << 16;
            b.hp = b.max_hp = gd.buildings[btype].max_hp;
            b.alive = true;
            w.mission.buildings.push_back(b);
            return b.id;
        };

        // 1. Strict 1:1 Idle (range_px ONLY, no chase) vs Guard (GuardModeRadius = 160px chase & return to post)
        d2k::GameWorld igw;
        setup_flat_world(igw);
        add_b(igw, 0, 0, 6, 6);
        add_b(igw, 1, 1, 54, 54);
        igw.economy[1].cash = 0;
        igw.cai[1].set_u32(d2k::origai::off::kAttackTimer, 9999u);   // [8b] DoAttackBuildings 0x41c920 timer +0xf18
        // Player Raider (U6, 20MM range = 120px) in Idle at (20, 20) vs passive enemy Infantry at (25, 20) = 151px (> 120px, <= 192px GuardModeRadius)
        auto* idle_t = igw.spawn_unit(0, 6, 20, 20, gd);
        auto* far_e  = igw.spawn_unit(1, 0, 25, 20, gd);
        if (idle_t) idle_t->order = d2k::UnitOrder::Idle;
        if (far_e) { far_e->order = d2k::UnitOrder::Idle; far_e->fire_cooldown = 99999; }
        const int idle_t_id = idle_t ? idle_t->id : -1;
        const int far_e_id  = far_e ? far_e->id : -1;
        igw.rebuild_occupancy(gd);
        igw.reveal_all_sides_initial(gd);
        for (int t = 0; t < 50; ++t) igw.step(gd, nullptr);
        const auto* idle_after = igw.find_unit(idle_t_id);
        const auto* far_after  = igw.find_unit(far_e_id);
        // Idle Quad MUST NOT chase or shoot an enemy at 136px (proving zero 224px / +48px guessed inflation)
        const bool idle_strict_ok = idle_after && far_after && far_after->hp == far_after->max_hp &&
                                    ((idle_after->x_fp >> 16) / 32) == 20;
        // Switch same Quad to Guard ('G') -> GuardModeRadius (160px) acquires enemy at (24, 20), closes in, kills it, & returns to (20, 20)
        if (auto* gt = igw.find_unit(idle_t_id)) {
            gt->selected = true;
            (igw.command_guard(gd), flush_orders(igw, gd));
        }
        bool guard_chased = false;
        for (int t = 0; t < 360; ++t) {
            igw.step(gd, nullptr);
            if (const auto* gt = igw.find_unit(idle_t_id)) {
                if (((gt->x_fp >> 16) / 32) > 20) guard_chased = true;
            }
        }
        const auto* gt_end = igw.find_unit(idle_t_id);
        const bool guard_exact_ok = idle_strict_ok && guard_chased && (igw.find_unit(far_e_id) == nullptr) &&
                                    gt_end && std::abs(((gt_end->x_fp >> 16) / 32) - 20) <= 1;

        // 2. Repair Pad (B50, beh==6) passability for BOTH vehicles & infantry + open-corner click hit-test (0x8d9e20:54 / 0x4a5640)
        d2k::GameWorld rpw;
        setup_flat_world(rpw);
        add_b(rpw, 0, 0, 6, 6);
        add_b(rpw, 1, 1, 54, 54);
        const int rpad_id = add_b(rpw, 0, 50, 20, 20);  // 3x3 Repair Pad at (20..22, 20..22)
        // Flanking buildings at x=17..18 and x=24..25 leaving a narrow corridor right across the Repair Pad
        add_b(rpw, 0, 10, 17, 20);
        add_b(rpw, 0, 10, 24, 20);
        rpw.rebuild_occupancy(gd);
        rpw.reveal_all_for_side0(gd);
        // Open corners (20,20),(22,20),(20,22),(22,22) have impassable_mask == 0 -> find_building_at MUST return 0
        const bool rpad_hittest_ok =
            (rpw.find_building_at(20 * 32 + 16, 20 * 32 + 16, gd) == 0) &&
            (rpw.find_building_at(22 * 32 + 16, 22 * 32 + 16, gd) == 0) &&
            (rpw.find_building_at(21 * 32 + 16, 21 * 32 + 16, gd) == rpad_id);
        auto* rp_tank = rpw.spawn_unit(0, 9, 21, 18, gd);
        auto* rp_inf  = rpw.spawn_unit(0, 0, 20, 18, gd);
        const int rp_tank_id = rp_tank ? rp_tank->id : -1;
        const int rp_inf_id  = rp_inf ? rp_inf->id : -1;
        rpw.rebuild_occupancy(gd);
        if (rp_tank) rp_tank->selected = true;
        (rpw.command_move(21 * 32 + 16, 24 * 32 + 16, gd, nullptr, false), flush_orders(rpw, gd));
        rpw.deselect_all();
        if (rp_inf) rp_inf->selected = true;
        (rpw.command_move(20 * 32 + 16, 24 * 32 + 16, gd, nullptr, false), flush_orders(rpw, gd));
        bool tank_on_rpad_ramp = false;
        for (int t = 0; t < 260; ++t) {
            rpw.step(gd, nullptr);
            if (const auto* vt = rpw.find_unit(rp_tank_id)) {
                const int vtx = (vt->x_fp >> 16) / 32;
                const int vty = (vt->y_fp >> 16) / 32;
                if (rpw.mission.in_bounds(vtx, vty) && rpw.mission.at(vtx, vty).occupied_building == rpad_id) {
                    tank_on_rpad_ramp = true;
                }
            }
        }
        // Also test tight flush-walled Repair Pad (Wind Traps at x=18..19 & x=23..24), diagonal building gap,
        // 15-infantry narrow pass choke yield, and FUN_00434ea0 stippled Fremen dissolve pixel rendering
        bool diag_gap_inf_ok = false;
        bool tight_choke_15inf_ok = false;
        bool fremen_stipple_blit_ok = false;
        {
            d2k::GameWorld dgw;
            setup_flat_world(dgw);
            add_b(dgw, 0, 0, 6, 6);
            add_b(dgw, 1, 1, 54, 54);
            // Diagonal corner-touching Wind Traps at (20..21, 20..21) and (22..23, 22..23) -> infantry & trike cross diagonally
            add_b(dgw, 0, 10, 20, 20);
            add_b(dgw, 0, 10, 22, 22);
            dgw.rebuild_occupancy(gd);
            auto* d_inf = dgw.spawn_unit(0, 0, 22, 21, gd);
            const int d_inf_id = d_inf ? d_inf->id : -1;
            dgw.rebuild_occupancy(gd);
            if (d_inf) d_inf->selected = true;
            (dgw.command_move(21 * 32 + 16, 22 * 32 + 16, gd, nullptr, false), flush_orders(dgw, gd));
            for (int t = 0; t < 120; ++t) dgw.step(gd, nullptr);
            if (const auto* di = dgw.find_unit(d_inf_id)) {
                diag_gap_inf_ok = (((di->x_fp >> 16) / 32) == 21 && ((di->y_fp >> 16) / 32) == 22);
            }

            // 1-tile-wide cliff canyon (x=30, y=18..20) plugged by 15 friendly infantry (3 full 0x1F tiles) -> Tank crosses
            d2k::GameWorld ckw;
            setup_flat_world(ckw);
            add_b(ckw, 0, 0, 6, 6);
            add_b(ckw, 1, 1, 54, 54);
            for (int y = 18; y <= 20; ++y) {
                for (int x = 0; x < ckw.mission.width; ++x) {
                    if (x != 30) { ckw.mission.at(x, y).flags = 0u; ckw.mission.at(x, y).oflags = (ckw.mission.at(x, y).oflags & ~0xe001e800u) | (ckw.mission.at(x, y).flags & 0xe001e800u); }  // Impassable canyon walls
                }
            }
            for (int y = 18; y <= 20; ++y) {
                for (int s = 0; s < 5; ++s) ckw.spawn_unit(0, 0, 30, y, gd);
            }
            auto* ck_tank = ckw.spawn_unit(0, 9, 30, 15, gd);
            const int ck_tank_id = ck_tank ? ck_tank->id : -1;
            ckw.rebuild_occupancy(gd);
            if (ck_tank) ck_tank->selected = true;
            (ckw.command_move(30 * 32 + 16, 24 * 32 + 16, gd, nullptr, false), flush_orders(ckw, gd));
            // Original yielding (GetNextSquare 0x4936a0.c:190-212 -> MoveAside 0x497af0 -> state 9 0x497b90.c:592-636,
            // the infantry move one square aside at a time and pass the request on) is slower than our old 6-hop push
            // BFS: the tank is through the canyon at ~t=360 (old budget 320 ticks).
            // (with the infantry made by 0x455870, i.e. with their original start fields, it takes longer)
            int ck_through = -1;
            for (int t = 0; t < 720; ++t) {   // through at t = 588
                ckw.step(gd, nullptr);
                if (ck_through < 0) if (const auto* ct = ckw.find_unit(ck_tank_id)) if ((ct->y_fp >> 16) / 32 >= 23) ck_through = t;
            }
            (void)ck_through;
            if (const auto* ct = ckw.find_unit(ck_tank_id)) {
                tight_choke_15inf_ok = (((ct->y_fp >> 16) / 32) >= 23) && ckw.verify_occupancy_invariants(gd);
            }

            // Verify FUN_00434ea0 stippled unit-palette blit draws real colorful Fremen pixels onto bright/dark ground
            const auto* fspr = gd.get_unit_sprite(gd.units[21].body_art, 0, 0);
            if (fspr && gd.stealth_shimmer[0] && gd.unstealt_masks[2]) {
                d2k::Framebuffer tfb(64, 64);
                const d2k::ClipRect tclip{0, 0, 64, 64};
                const uint16_t bg_px = static_cast<uint16_t>((2 << 10) | (2 << 5) | 2);
                tfb.clear(bg_px);
                tfb.blit_sprite_stealth(16, 16, fspr, gd.stealth_shimmer[0], gd.unstealt_masks[2], tclip, 0, &gd.house_colours[0]);
                int bright_unit_px = 0;
                for (int pi = 0; pi < 64 * 64; ++pi) {
                    if (tfb.pixels16()[pi] > bg_px) ++bright_unit_px;  // Only real unit palette pixels can exceed bg_px
                }
                fremen_stipple_blit_ok = (bright_unit_px > 0);
            }
        }
        const auto* vt_done = rpw.find_unit(rp_tank_id);
        const auto* vi_done = rpw.find_unit(rp_inf_id);
        const bool repair_pad_pass_ok = rpad_hittest_ok && tank_on_rpad_ramp &&
                                        vt_done && ((vt_done->y_fp >> 16) / 32) >= 24 &&
                                        vi_done && ((vi_done->y_fp >> 16) / 32) >= 24 &&
                                        diag_gap_inf_ok && tight_choke_15inf_ok && fremen_stipple_blit_ok &&
                                        rpw.verify_occupancy_invariants(gd);

        // 3. Player Harvester: (A) clicking another spice tile while mining thick spice moves immediately & crushes enemy infantry;
        //                      (B) clicking directly on an enemy infantry with Harvester selected drives over & crushes it
        d2k::GameWorld hmw;
        setup_flat_world(hmw);
        add_b(hmw, 0, 0, 6, 6);
        add_b(hmw, 0, 20, 10, 10);  // Player Refinery
        add_b(hmw, 1, 1, 54, 54);
        hmw.side_is_human[1] = true;  // Keep passive Side-1 target infantry stationary on (25,25) & (27,26) instead of CAI::DoGather marching away
        hmw.economy[1].cash = 0;
        hmw.cai[1].set_u32(d2k::origai::off::kAttackTimer, 9999u);   // [8b] DoAttackBuildings 0x41c920 timer +0xf18
        for (int x = 18; x <= 28; ++x) {
            for (int y = 24; y <= 27; ++y) {
                hmw.mission.at(x, y).spice_level = 4;  // Thick spice across entire patch
                hmw.mission.at(x, y).oflags = (hmw.mission.at(x, y).oflags & ~0x700000u) | (4u << 20);  // the tile word is authoritative (0x497b90.c:703)
            }
        }
        hmw.mission.update_spice_tiles();
        auto* pharv = hmw.spawn_unit(0, 8, 20, 25, gd);
        const int pharv_id = pharv ? pharv->id : -1;
        if (pharv) pharv->order = d2k::UnitOrder::HarvestMine;
        auto* spice_inf1 = hmw.spawn_unit(1, 1, 25, 25, gd);  // Enemy Trooper standing on thick spice at (25, 25)
        if (spice_inf1) { spice_inf1->order = d2k::UnitOrder::Idle; spice_inf1->fire_cooldown = 99999; }
        const int spice_inf1_id = spice_inf1 ? spice_inf1->id : -1;
        hmw.rebuild_occupancy(gd);
        hmw.reveal_all_for_side0(gd);
        // Step 5 ticks so Harvester is actively mining thick spice, then click spice tile (25, 25)
        for (int t = 0; t < 5; ++t) hmw.step(gd, nullptr);
        if (auto* ph = hmw.find_unit(pharv_id)) ph->selected = true;
        (hmw.command_move(25 * 32 + 16, 25 * 32 + 16, gd, nullptr, false), flush_orders(hmw, gd));
        for (int t = 0; t < 240; ++t) hmw.step(gd, nullptr);
        const auto* ph_at_spice = hmw.find_unit(pharv_id);
        const bool harv_spice_move_ok = ph_at_spice &&
                                        std::abs(((ph_at_spice->x_fp >> 16) / 32) - 25) <= 1 &&
                                        std::abs(((ph_at_spice->y_fp >> 16) / 32) - 25) <= 1 &&
                                        (ph_at_spice->order == d2k::UnitOrder::HarvestMine ||
                                         ph_at_spice->order == d2k::UnitOrder::HarvestSeekSpice) &&
                                        (hmw.find_unit(spice_inf1_id) == nullptr);

        // Part B: Direct command_attack_unit on enemy infantry with Harvester selected -> crushes infantry
        auto* spice_inf2 = hmw.spawn_unit(1, 0, 27, 26, gd);
        if (spice_inf2) { spice_inf2->order = d2k::UnitOrder::Idle; spice_inf2->fire_cooldown = 99999; }
        const int spice_inf2_id = spice_inf2 ? spice_inf2->id : -1;
        hmw.rebuild_occupancy(gd);
        hmw.deselect_all();
        if (auto* ph = hmw.find_unit(pharv_id)) ph->selected = true;
        if (spice_inf2_id > 0) (hmw.command_attack_unit(spice_inf2_id, gd, nullptr), flush_orders(hmw, gd));
        for (int t = 0; t < 180; ++t) hmw.step(gd, nullptr);
        const bool player_harv_ok = harv_spice_move_ok && (hmw.find_unit(spice_inf2_id) == nullptr);

        // 4. AI Harvester Attacked Reactions (MonitorHarvesters_AI 0x421fa0 + DoProtection_AI 0x41c070):
        //    (A) Shot by enemy infantry -> crushes the infantry & resumes harvesting
        //    (B) Damaged below 25% HP by enemy tank -> flees to Refinery & dispatches AI defenders
        d2k::GameWorld aihw;
        setup_flat_world(aihw);
        add_b(aihw, 0, 0, 6, 6);
        add_b(aihw, 1, 1, 44, 40);
        const int ai_ref_id = add_b(aihw, 1, 21, 40, 40);  // AI Harkonnen Refinery
        aihw.economy[1].cash = 0;
        aihw.cai[1].set_u32(d2k::origai::off::kAttackTimer, 9999u);   // [8b] DoAttackBuildings 0x41c920 timer +0xf18
        for (int x = 28; x <= 34; ++x) {
            for (int y = 38; y <= 42; ++y) {
                aihw.mission.at(x, y).spice_level = 4;
                aihw.mission.at(x, y).oflags = (aihw.mission.at(x, y).oflags & ~0x700000u) | (4u << 20);  // the tile word is authoritative (0x497b90.c:703)
            }
        }
        aihw.mission.update_spice_tiles();
        auto* ai_harv = aihw.spawn_unit(1, 8, 30, 40, gd);
        const int ai_harv_id = ai_harv ? ai_harv->id : -1;
        if (ai_harv) {
            ai_harv->home_refinery_id = ai_ref_id;
            ai_harv->order = d2k::UnitOrder::HarvestMine;
        }
        auto* p_att_inf = aihw.spawn_unit(0, 0, 28, 40, gd);  // Player Light Infantry shooting AI Harvester from 2 tiles
        const int p_att_inf_id = p_att_inf ? p_att_inf->id : -1;
        aihw.rebuild_occupancy(gd);
        aihw.reveal_all_sides_initial(gd);
        if (p_att_inf && ai_harv_id > 0) {
            p_att_inf->selected = true;
            (aihw.command_attack_unit(ai_harv_id, gd, nullptr), flush_orders(aihw, gd));
        }
        bool ai_harv_crushed_inf = false;
        bool ai_harv_resumed_spice = false;
        for (int t = 0; t < 260; ++t) {
            aihw.step(gd, nullptr);
            if (aihw.find_unit(p_att_inf_id) == nullptr) ai_harv_crushed_inf = true;
            if (ai_harv_crushed_inf) {
                if (const auto* ah = aihw.find_unit(ai_harv_id)) {
                    if (ah->order == d2k::UnitOrder::HarvestSeekSpice || ah->order == d2k::UnitOrder::HarvestMine) {
                        ai_harv_resumed_spice = true;
                        break;
                    }
                }
            }
        }

        // Part B: <25% HP AI Harvester shot by Player Combat Tank -> retreats to Refinery & AI defender responds
        auto* ai_def = aihw.spawn_unit(1, 10, 42, 38, gd);  // Idle AI Harkonnen Combat Tank in reserveGroup
        const int ai_def_id = ai_def ? ai_def->id : -1;
        if (ai_def) ai_def->order = d2k::UnitOrder::Guard;
        if (auto* ah = aihw.find_unit(ai_harv_id)) {
            ah->hp = (ah->max_hp / 4) - 20;  // Below 25% HP once hit
            ah->order = d2k::UnitOrder::HarvestMine;
            ah->uflags &= ~8u;   // [8b] +0x08 & 8 (DoProtection 0x41c070)
            ah->last_attacker_id = 0;
        }
        auto* p_att_tank = aihw.spawn_unit(0, 9, 26, 40, gd);
        aihw.rebuild_occupancy(gd);
        aihw.deselect_all();
        if (p_att_tank && ai_harv_id > 0) {
            p_att_tank->selected = true;
            (aihw.command_attack_unit(ai_harv_id, gd, nullptr), flush_orders(aihw, gd));
        }
        bool ai_harv_fled = false;
        bool ai_def_dispatched = false;
        for (int t = 0; t < 120; ++t) {
            aihw.step(gd, nullptr);
            if (const auto* ah = aihw.find_unit(ai_harv_id)) {
                if (ah->order == d2k::UnitOrder::HarvestReturn || ah->order == d2k::UnitOrder::HarvestDockTip ||
                    ah->airlifted) {
                    ai_harv_fled = true;
                }
            }
            if (const auto* ad = aihw.find_unit(ai_def_id)) {
                if (ad->order == d2k::UnitOrder::AttackUnit || ad->order == d2k::UnitOrder::Move) {
                    ai_def_dispatched = true;
                }
            }
            if (ai_harv_fled && ai_def_dispatched) break;
        }
        const bool ai_harv_reaction_ok = ai_harv_crushed_inf && ai_harv_resumed_spice && ai_harv_fled && ai_def_dispatched;

        // 5. Top-Edge MCV Deploy (0x8fcb60: my==0 rejected, my==1 deploys at tile_y==0 with y_fp==96<<16) + v5 Save/Load CRC32 parity
        d2k::GameWorld tdw;
        setup_flat_world(tdw);
        add_b(tdw, 1, 1, 50, 50);
        auto* mcv0 = tdw.spawn_unit(0, 12, 20, 0, gd);  // my == 0 -> forbidden
        auto* mcv1 = tdw.spawn_unit(0, 12, 26, 1, gd);  // my == 1 -> deploys 3x3 ConYard at tile_y == 0
        tdw.rebuild_occupancy(gd);
        const bool my0_rejected = mcv0 && !tdw.can_deploy_mcv(*mcv0, gd);
        const bool my1_accepted = mcv1 && tdw.can_deploy_mcv(*mcv1, gd);
        if (mcv1) {
            tdw.deselect_all();
            mcv1->selected = true;
            now_b(tdw, gd, tdw.deploy_selected_mcv(gd, nullptr));
        }
        for (int t = 0; t < 80; ++t) tdw.step(gd, nullptr);
        bool top_cy_deployed = false;
        for (const auto& b : tdw.mission.buildings) {
            if (b.alive && b.side == 0 && b.type == 0 && b.tile_x == 25 && b.tile_y == 0 && (b.y_fp >> 16) == 96) {
                top_cy_deployed = true;
            }
        }
        const std::string tmp_v5_save = d2k::get_save_dir() + "/_selftest_v5_roundtrip.d2ks";
        const uint32_t crc_pre_save = aihw.compute_sync_crc32();
        bool v5_save_ok = d2k::save_game(tmp_v5_save, aihw, "V5Test");
        d2k::GameWorld aihw_loaded;
        v5_save_ok = v5_save_ok && d2k::load_game(tmp_v5_save, data_dir, gd, aihw_loaded, nullptr);
        std::filesystem::remove(tmp_v5_save);
        const uint32_t crc_post_load = aihw_loaded.compute_sync_crc32();
        const bool top_and_save_ok = my0_rejected && my1_accepted && top_cy_deployed &&
                                     v5_save_ok && (crc_pre_save == crc_post_load);

        std::printf("  [Info] Phase4G: guard_1to1=%d rpad_pass=%d pharv=%d aiharv=%d(crush=%d,res=%d,flee=%d,prot=%d) top_v5=%d\n",
                    guard_exact_ok ? 1 : 0, repair_pad_pass_ok ? 1 : 0, player_harv_ok ? 1 : 0,
                    ai_harv_reaction_ok ? 1 : 0, ai_harv_crushed_inf ? 1 : 0, ai_harv_resumed_spice ? 1 : 0,
                    ai_harv_fled ? 1 : 0, ai_def_dispatched ? 1 : 0, top_and_save_ok ? 1 : 0);
        check(guard_exact_ok && repair_pad_pass_ok && player_harv_ok && ai_harv_reaction_ok && top_and_save_ok,
              "Phase 4G: 1:1 Guard/Idle + CAIGroup Hate-Sharing, Repair Pad Passability, Harvester Spice Move/Crush, AI Harvester Reaction & Top-Edge ConYard");

        // =========================================================================
        // Phase 4H: S5 + S6 1:1 Renderer/HUD/Order/Save v6 Parity Verification
        //           (Turret 0x1D..0x1F, 11-Behavior Primary >=2, CenterBase MCV Select,
        //            0x46e3f0 Retreat Centroid, Sonic Edge Clipping & Save v6 + Globe Save)
        // =========================================================================
        {
            d2k::GameWorld hw;
            setup_flat_world(hw);
            const int cy1_id = add_b(hw, 0, 0, 10, 10);
            add_b(hw, 0, 10, 14, 10);  // Wind Trap #1
            add_b(hw, 0, 10, 14, 13);  // Wind Trap #2 (>=100% power)
            const int tur_id = add_b(hw, 0, 29, 20, 20);  // Rocket Turret (beh==16)
            hw.recalc_power(0, gd);
            auto* e_near = hw.spawn_unit(1, 9, 22, 20, gd);
            auto* e_prio = hw.spawn_unit(1, 9, 23, 21, gd);
            hw.rebuild_occupancy(gd);
            hw.reveal_all_for_side0(gd);

            // 1. Turret manual attack (0x1E) & stop (0x1D) via apply_order
            d2k::SimOrder t_atk{};
            t_atk.side = 0;
            t_atk.order_type = d2k::OrderType::BuildingAttackUnit;
            t_atk.unit_count = 1;
            t_atk.entity_ids[0] = static_cast<uint16_t>(tur_id);
            t_atk.target_idx = static_cast<uint16_t>(e_prio ? e_prio->id : 0);
            hw.apply_order(t_atk, gd, nullptr);
            const auto* tur_ptr = hw.find_building(tur_id);
            const bool tur_locked = tur_ptr && tur_ptr->manual_target_id == (e_prio ? e_prio->id : -1) && tur_ptr->bst == 4;
            d2k::SimOrder t_stp{};
            t_stp.side = 0;
            t_stp.order_type = d2k::OrderType::BuildingStop;
            t_stp.unit_count = 1;
            t_stp.entity_ids[0] = static_cast<uint16_t>(tur_id);
            hw.apply_order(t_stp, gd, nullptr);
            // 0x457710 -> 0x49e120(building, 2): only the state goes back to 2 (the target +0x2c is kept)
            const bool tur_stopped = tur_ptr && tur_ptr->bst == 2 && e_near != nullptr;
            const bool turret_ord_ok = tur_locked && tur_stopped;

            // 2. CanSetPrimaryBuilding (0x4432f0): false with 1 ConYard, true when >=2 ConYards
            if (auto* c1 = hw.find_building(cy1_id)) c1->is_primary = true;
            const int cy2_id = add_b(hw, 0, 0, 10, 15);
            const bool prim_single_false = !hw.can_set_primary_building(tur_id, gd);
            const bool prim_two_cy_true = hw.can_set_primary_building(cy2_id, gd);
            (hw.set_primary_building(cy2_id, gd, nullptr), flush_orders(hw, gd));
            const bool prim_11beh_ok = prim_single_false && prim_two_cy_true &&
                                       hw.find_building(cy2_id) && hw.find_building(cy2_id)->is_primary;

            // 3. CenterBase [H] (0x46cf10): never leaks to enemy base, prefers & selects player MCV
            d2k::GameWorld mcv_w;
            setup_flat_world(mcv_w);
            add_b(mcv_w, 1, 1, 50, 50);  // Enemy Harkonnen ConYard at (50, 50)
            mcv_w.spawn_unit(0, 0, 8, 8, gd);          // Player Infantry at (8, 8)
            auto* pmcv = mcv_w.spawn_unit(0, 12, 12, 12, gd);  // Player MCV at (12, 12)
            const auto hlay = d2k::HudLayout::compute(640, 400);
            int hcx = 9999, hcy = 9999;
            center_camera_on_base(mcv_w, gd, hlay, hcx, hcy, true);
            const bool center_mcv_ok = pmcv && pmcv->selected && (hcx < 400) && (hcy < 400);

            // 4. Retreat centroid (0x46e3f0) + Harvester Refinery return (0x1A)
            add_b(hw, 0, 20, 16, 16);  // Refinery
            int rtx = -1, rty = -1;
            const bool ret_pos_ok = hw.compute_retreat_tile(0, gd, rtx, rty) && rtx >= 8 && rtx <= 20;

            // 5. Sonic wave edge lens clipping (0x42ada0)
            d2k::Framebuffer edge_fb(640, 400);
            edge_fb.clear(0x3DEFu);
            edge_fb.pixels16()[22 * 640 + 2] = 0x7FE0u;
            // 0x42ada0.c:22-23: a lens image that would leave the surface is not refreshed (keeps its old pixels)
            d2k::SpriteR16 edge_lens;
            edge_lens.width = edge_lens.height = 16; edge_lens.bpp = 16; edge_lens.pixels16.assign(256, 0x1234u);
            const bool top_bar_untouched = !edge_fb.sample_lens_image(-4, 16, edge_lens) &&
                                           !edge_fb.sample_lens_image(625, 16, edge_lens) &&
                                           !edge_fb.sample_lens_image(0, 385, edge_lens) &&
                                           edge_lens.pixels16[0] == 0x1234u &&
                                           edge_fb.sample_lens_image(624, 384, edge_lens) &&
                                           edge_lens.pixels16[0] == 0x3DEFu;

            // 6. Save v6 round-trip (preserving manual_target_id & concrete tile_index) + Globe save round-trip
            if (auto* tp = hw.find_building(tur_id)) {
                tp->manual_target_id = e_near->id;
                tp->manual_target_is_bldg = false;
            }
            hw.mission.at(12, 12).has_concrete = true;
            hw.mission.at(12, 12).tile_index = 0x2B3u;
            hw.mission.at(12, 12).flags |= 0x800u; hw.mission.at(12, 12).oflags = (hw.mission.at(12, 12).oflags & ~0xe001e800u) | (hw.mission.at(12, 12).flags & 0xe001e800u);
            // Buildings above were inserted directly; in real play every save follows a tick-end sync of the
            // original tile flags (oflags), so do the same here before hashing.
            hw.rebuild_occupancy(gd);
            const uint32_t crc_v6_a = hw.compute_sync_crc32();
            const std::string tmp_v6 = d2k::get_save_dir() + "/_selftest_v6.d2ks";
            d2k::GameWorld hw_v6;
            const bool v6_ok = d2k::save_game(tmp_v6, hw, "V6Parity") &&
                               d2k::load_game(tmp_v6, data_dir, gd, hw_v6, nullptr) &&
                               (hw_v6.compute_sync_crc32() == crc_v6_a) &&
                               (hw_v6.mission.at(12, 12).tile_index == 0x2B3u);
            std::filesystem::remove(tmp_v6);

            const std::string tmp_globe = d2k::get_save_dir() + "/_selftest_globe.d2ks";
            uint8_t gh = 99; int gm = 0, gdf = 0;
            const bool globe_save_ok = d2k::save_globe_game(tmp_globe, 2, 6, 2, "OrdosMap6") &&
                                       d2k::is_globe_save_file(tmp_globe) &&
                                       d2k::load_globe_save_info(tmp_globe, gh, gm, gdf) &&
                                       (gh == 2 && gm == 6 && gdf == 2);
            std::filesystem::remove(tmp_globe);

            std::printf("  [Info] Phase4H: tur=%d prim11=%d mcv_h=%d ret=%d sonic_clip=%d v6=%d globe_sav=%d\n",
                        turret_ord_ok ? 1 : 0, prim_11beh_ok ? 1 : 0, center_mcv_ok ? 1 : 0,
                        ret_pos_ok ? 1 : 0, top_bar_untouched ? 1 : 0, v6_ok ? 1 : 0, globe_save_ok ? 1 : 0);
            check(turret_ord_ok && prim_11beh_ok && center_mcv_ok && ret_pos_ok &&
                  top_bar_untouched && v6_ok && globe_save_ok,
                  "Phase 4H: Turret Orders (0x1D..0x1F), 11-Behavior Primary, [H] MCV Select, Retreat Centroid, Sonic Edge Clip & Save v6 + Globe Save");
        }

        // =========================================================================
        // Phase 4I: 1:1 Cash Drip 15-Tick Cooldown + EVA Speech Ducking (0x46c7d0 + 0x46f820)
        //           & Building-less Endgame AI Harvester Crush / Resume / Idle Jink (0x41b610 + 0x421fa0 + 0x41f670)
        // =========================================================================
        {
            // 1. S_MONEYTICK (CASHTIK1.WAV): exact 15-tick (0x0f) cooldown & muted while EVA speech is active
            d2k::GameWorld cdw;
            setup_flat_world(cdw);
            add_b(cdw, 0, 0, 6, 6);
            add_b(cdw, 1, 1, 54, 54);
            d2k::origevents::orig_44f770_init_side_checks(cdw, gd);   // objects added after the load (0x44f770)
            cdw.economy[1].cash = 0;
            // 0x46c7d0.c:62/81 -> 0x46f820(S_MONEYTICK, 0, 15, 0): per-sample cooldown against DAT_005173f4 (the
            // audio clock, here tick + 100 so that the first stamp is non-zero), ch0 request path.
            d2k::AudioEngine c_aud;
            auto cstep = [&](double ms) {
                c_aud.set_sample_clock(cdw.tick + 100u);
                cdw.step(gd, &c_aud);
                c_aud.step_headless_speech(ms);
            };
            cdw.economy[0].cash_drip = 300;  // 30 ticks at 10 Solaris/tick -> requests pass at the first tick and 15 later
            for (int t = 0; t < 30; ++t) cstep(1000.0);
            const bool cd_15tick_ok = (c_aud.sfx_play_count("CASHTIK1.WAV") == 2);

            c_aud.clear_play_counts();
            c_aud.reset_sample_cooldowns();
            c_aud.play_sample("AI_BLDC.AUD", true);   // forced EVA line now on ch0 (headless 600 ms)
            c_aud.step_headless_speech(0.0);
            cdw.economy[0].cash_drip = 300;
            const bool speech_was_active = c_aud.channel_playing(0);
            // 0x46f886-0x46f895: non-forced S_MONEYTICK while ch0 plays -> dropped
            for (int t = 0; t < 30; ++t) cstep(0.0);
            const bool cd_ducked_ok = speech_was_active && (c_aud.sfx_play_count("CASHTIK1.WAV") == 0);

            c_aud.clear_eva_queue();
            c_aud.step_headless_speech(20000.0);
            c_aud.reset_sample_cooldowns();
            cdw.economy[0].cash_drip = 200;
            for (int t = 0; t < 16; ++t) cstep(1000.0);
            c_aud.step_headless_speech(1000.0);
            const bool cd_resumed_ok = !c_aud.is_speech_playing() && (c_aud.sfx_play_count("CASHTIK1.WAV") == 2);

            // 2. Building-less AI (0 ConYards, 0 Refineries, plus sand-stranded MCV) Harvester crushes Infantry,
            //    resumes mining spice while bay < max, and jinks 1 tile aside when Idle & hit by Tank
            d2k::GameWorld endw;
            setup_flat_world(endw);
            add_b(endw, 0, 0, 6, 6);  // Player ConYard ONLY — AI Side 1 has ZERO buildings
            endw.economy[1].cash = 0;
            endw.cai[1].set_u32(d2k::origai::off::kAttackTimer, 9999u);   // [8b] DoAttackBuildings 0x41c920 timer +0xf18
            // Make entire map around (52, 52) non-buildable sand (no 0x8000 rock) so AI MCV stays undeployed (!cy && mcv_count > 0)
            for (int y = 35; y < endw.mission.height; ++y) {
                for (int x = 35; x < endw.mission.width; ++x) {
                    endw.mission.at(x, y).flags = 0x16000u; endw.mission.at(x, y).oflags = (endw.mission.at(x, y).oflags & ~0xe001e800u) | (endw.mission.at(x, y).flags & 0xe001e800u);
                }
            }
            endw.spawn_unit(1, 12, 52, 52, gd);  // Sand-stranded AI MCV (previously triggered `if (!cy) continue;`!)
            for (int x = 28; x <= 33; ++x) {
                for (int y = 28; y <= 32; ++y) {
                    endw.mission.at(x, y).spice_level = 4;
                    endw.mission.at(x, y).oflags = (endw.mission.at(x, y).oflags & ~0x700000u) | (4u << 20);  // the tile word is authoritative (0x497b90.c:703)
                }
            }
            endw.mission.update_spice_tiles();
            auto* end_harv = endw.spawn_unit(1, 8, 30, 30, gd);
            const int end_harv_id = end_harv ? end_harv->id : -1;
            if (end_harv) end_harv->order = d2k::UnitOrder::HarvestMine;
            auto* end_inf = endw.spawn_unit(0, 0, 28, 30, gd);
            const int end_inf_id = end_inf ? end_inf->id : -1;
            endw.rebuild_occupancy(gd);
            endw.reveal_all_sides_initial(gd);
            if (end_inf && end_harv_id > 0) {
                end_inf->selected = true;
                (endw.command_attack_unit(end_harv_id, gd, nullptr), flush_orders(endw, gd));
            }
            bool bldgless_crushed = false;
            bool bldgless_resumed = false;
            for (int t = 0; t < 260; ++t) {
                endw.step(gd, nullptr);
                if (endw.find_unit(end_inf_id) == nullptr) bldgless_crushed = true;
                if (bldgless_crushed) {
                    if (const auto* eh = endw.find_unit(end_harv_id)) {
                        if (eh->order == d2k::UnitOrder::HarvestSeekSpice || eh->order == d2k::UnitOrder::HarvestMine) {
                            bldgless_resumed = true;
                            break;
                        }
                    }
                }
            }

            // Fill bay to max -> Harvester enters Idle (0 Refineries); shoot once with Tank -> jinks off starting tile
            int jink_start_x = -1, jink_start_y = -1;
            if (auto* eh = endw.find_unit(end_harv_id)) {
                eh->spice_carried = 7 * std::max(1, gd.vars.harvest_blob_value);
                eh->order = d2k::UnitOrder::HarvestReturn;
                eh->last_attacker_id = 0;
                eh->last_attacker_side = 0xFF;
            }
            endw.step(gd, nullptr);  // HarvestReturn with 0 Refineries -> Idle
            if (const auto* eh = endw.find_unit(end_harv_id)) {
                jink_start_x = (eh->x_fp >> 16) / 32;
                jink_start_y = (eh->y_fp >> 16) / 32;
            }
            auto* end_tank = endw.spawn_unit(0, 9, std::max(2, jink_start_x - 3), jink_start_y, gd);
            const int end_tank_id = end_tank ? end_tank->id : -1;
            endw.rebuild_occupancy(gd);
            endw.deselect_all();
            if (end_tank && end_harv_id > 0) {
                end_tank->selected = true;
                (endw.command_attack_unit(end_harv_id, gd, nullptr), flush_orders(endw, gd));
            }
            bool bldgless_jinked = false;
            bool stopped_tank = false;
            for (int t = 0; t < 90; ++t) {
                endw.step(gd, nullptr);
                if (const auto* eh = endw.find_unit(end_harv_id)) {
                    if (!stopped_tank && eh->last_attacker_id > 0) {
                        if (auto* tk = endw.find_unit(end_tank_id)) {
                            tk->order = d2k::UnitOrder::Idle;
                            tk->target_entity_id = 0;
                        }
                        stopped_tank = true;
                    }
                    // [8b] original semantics: GroupNewUnits 0x41c3e0 (disasm 0x41c555) never puts a harvester
                    // (behaviour 1) in a group, so DoStopStartStuff 0x41f670 never moves it aside; the pre-8b AI's
                    // "jink" had no source. The check is now that the harvester stays ungrouped and is not moved
                    // by an AI order while it is hit.
                    (void)jink_start_x;
                    (void)jink_start_y;
                    bldgless_jinked = (t == 0 || bldgless_jinked) && eh->group28 == 0xffu && eh->order != d2k::UnitOrder::Move;
                }
            }

            // 3. Curated 52-Map Roster (36 Official Westwood + 16 Classic Community CPLAY01..CPLAY16):
            //    Verify exact ordering (2PLAY1 first, CPLAY01..CPLAY16 after 8PLAY6) & max-AI MCV deploy + occupancy on ALL 16
            d2k::UiManager map52_ui;
            map52_ui.allow_hs_persist = false;
            map52_ui.load_assets(data_dir, &gd);
            bool roster_52_ok = (map52_ui.skirmish_maps.size() == 52u) &&
                                (map52_ui.skirmish_maps[0] == "2PLAY1") &&
                                (map52_ui.skirmish_maps[35] == "8PLAY6") &&
                                (map52_ui.skirmish_maps[36] == "CPLAY01") &&
                                (map52_ui.skirmish_maps[51] == "CPLAY16");
            bool all_cplay_deploy_ok = roster_52_ok;
            for (int ci = 1; ci <= 16 && all_cplay_deploy_ok; ++ci) {
                char code_buf[16];
                std::snprintf(code_buf, sizeof(code_buf), "CPLAY%02d", ci);
                const std::string ccode = code_buf;
                const int max_ai = map52_ui.max_ai_for_map_code(ccode);
                d2k::GameWorld cmw;
                d2k::SkirmishConfig cmcfg{};
                cmcfg.map_code = ccode;
                cmcfg.num_ai = max_ai;
                cmcfg.unit_count = 0;
                cmcfg.crates_enabled = false;
                cmcfg.worms_level = 0;
                cmcfg.random_seed = 0x13579BDFu + static_cast<uint32_t>(ci * 97);
                if (!cmw.load_skirmish(data_dir, cmcfg, gd, nullptr) || !cmw.mission.buildings.empty()) {
                    all_cplay_deploy_ok = false;
                    break;
                }
                for (int t = 0; t < 400; ++t) cmw.step(gd, nullptr);   // an AI MCV may have to move first (CPLAY06: 226)
                int deployed_cys = 0;
                for (const auto& b : cmw.mission.buildings) {
                    if (b.alive && b.type < gd.buildings.size() && gd.buildings[b.type].behavior == 2) {
                        ++deployed_cys;
                    }
                }
                // Player MCV waits for player click, while all `max_ai` AI sides must autonomously deploy Construction Yards
                if (deployed_cys < max_ai || !cmw.verify_occupancy_invariants(gd)) {
                    std::printf("  [FAIL-Detail] %s max_ai=%d deployed_cys=%d\n", ccode.c_str(), max_ai, deployed_cys);
                    all_cplay_deploy_ok = false;
                }
            }

            // 4. HD In-Game ESC Overlay Scaling & Map List Focus / Keyboard Navigation:
            map52_ui.screen = d2k::AppScreen::SkirmishSetup;
            map52_ui.edit_focus = d2k::UiEditFocus::SkirmishName;
            map52_ui.selected_skirmish_idx = 0;
            map52_ui.skirmish_map_scroll = 0;
            map52_ui.handle_wheel(-20);  // Wheel scrolls viewport ONLY, keeping selection on row 0
            const bool wheel_view_only = (map52_ui.skirmish_map_scroll == 20 && map52_ui.selected_skirmish_idx == 0);
            map52_ui.handle_click(250, 120 + 2 * 14 + 4, 640, 400, nullptr);  // Click row 2 in scrolled view -> idx 22 & unfocus Name
            const bool click_unfocused = (map52_ui.selected_skirmish_idx == 22 && map52_ui.edit_focus == d2k::UiEditFocus::None);
            for (int i = 0; i < 6; ++i) map52_ui.handle_key_down(SDLK_DOWN, nullptr);  // 22 -> 28, auto-scrolls 20 -> 22
            const bool key_autoscroll = (map52_ui.selected_skirmish_idx == 28 && map52_ui.skirmish_map_scroll == 22);
            for (int i = 0; i < 4; ++i) map52_ui.handle_key_down(SDLK_PAGEDOWN, nullptr);  // Clamps at 51 (CPLAY16), scroll 45
            const bool pgdn_clamp = (map52_ui.selected_skirmish_idx == 51 && map52_ui.skirmish_map_scroll == 45);
            map52_ui.handle_click(100, 65, 640, 400, nullptr);  // Click Name box -> restores SkirmishName focus
            const bool refocus_name_ok = (map52_ui.edit_focus == d2k::UiEditFocus::SkirmishName);

            // Verify 1280x720 HD OptionsOverlay scales dialog & hit-test proportionally (scale = 1.8, ox = 64)
            d2k::DuneFont ov_sm, ov_lg;
            ov_sm.load(data_dir + "/FONT.FNT", data_dir + "/bin/FONT.BIN");
            ov_lg.load(data_dir + "/FONTCOL.FNT", data_dir + "/bin/FONT.BIN");
            d2k::Framebuffer hd_ov_fb(1280, 720);
            hd_ov_fb.clear(0x2108u);
            map52_ui.in_game_overlay = true;
            map52_ui.in_game_is_skirmish = true;
            map52_ui.in_game_is_multiplayer = false;
            map52_ui.screen = d2k::AppScreen::OptionsOverlay;
            map52_ui.render(hd_ov_fb, gd, ov_sm, ov_lg, 640, 360, false, false, nullptr, false);
            // Outer battlefield corner (10, 10) is darkened 1x (0x2108 >> 1 == 0x1084), while scaled dialog interior draws UI art
            const bool hd_bg_darkened = (hd_ov_fb.pixels16()[10 * 1280 + 10] == 0x1084u);
            int hd_dialog_px = 0;
            for (int y = 120; y < 600; ++y) {
                for (int x = 420; x < 860; ++x) {
                    if (hd_ov_fb.pixels16()[y * 1280 + x] != 0x1084u) ++hd_dialog_px;
                }
            }
            // Click "Game Settings" button (UI 300, 195 -> 1280x720 px = 64 + 300*1.8 = 604, 195*1.8 = 351)
            map52_ui.handle_click(604, 351, 1280, 720, nullptr);
            const bool hd_gs_open = (map52_ui.screen == d2k::AppScreen::GameSettings);
            // Click "Music" button (UI 252, 254 -> 64 + 252*1.8 = 518, 254*1.8 = 457), verify 3-button SoundJukebox (no 4th Single/Loop at UI 372, 302 -> 734, 544), then Done (UI 288, 302 -> 582, 544)
            map52_ui.handle_click(518, 457, 1280, 720, nullptr);
            const bool jukebox_open = (map52_ui.screen == d2k::AppScreen::SoundJukebox);
            const auto noop_act = map52_ui.handle_click(734, 544, 1280, 720, nullptr);
            const bool no_fourth_btn = (noop_act.type == d2k::UiActionType::None) &&
                                       (map52_ui.screen == d2k::AppScreen::SoundJukebox) && !map52_ui.repeat_track;
            map52_ui.handle_click(582, 544, 1280, 720, nullptr);
            const bool jukebox_done = (map52_ui.screen == d2k::AppScreen::GameSettings);
            const bool hd_ov_ok = hd_bg_darkened && (hd_dialog_px > 90000) &&
                                  hd_gs_open && jukebox_open && no_fourth_btn && jukebox_done;
            // Verify fastest default game speed (100 -> 36 Hz) across single-player & multiplayer,
            // MpGameSettings drag dedup, and symmetric MP match-end CRC-32 (Victory vs Defeat)
            d2k::UiManager def_ui;
            d2k::LockstepSession def_mp;
            const bool default_fastest_ok = (def_ui.settings.game_speed == 100 && def_ui.settings.game_speed_hz == 60 &&   // 0x45b610: 100 -> LMPS
                                             def_mp.synced_game_speed() == 100);
            def_ui.mp_session = &def_mp;
            def_ui.in_game_overlay = true;
            def_ui.screen = d2k::AppScreen::MpGameSettings;
            const auto click_same_gs = def_ui.handle_click(382, 136, 640, 400, nullptr);
            const auto drag_same_gs = def_ui.handle_drag(382, 136, 640, 400, nullptr);
            const bool mp_drag_dedup_ok = (click_same_gs.type == d2k::UiActionType::None &&
                                           drag_same_gs.type == d2k::UiActionType::None);
            d2k::GameWorld crc_w0, crc_w1;
            d2k::MultiplayerMatchConfig crc_cfg0{}, crc_cfg1{};
            crc_cfg0.map_code = crc_cfg1.map_code = "2PLAY1";
            crc_cfg0.random_seed = crc_cfg1.random_seed = 0x55AA1234u;
            crc_cfg0.local_viewer_side = 0; crc_cfg1.local_viewer_side = 1;
            crc_cfg0.slots[0] = {true, true, false, 0, 0, 1, -1, "Mac"};
            crc_cfg0.slots[1] = {true, true, false, 1, 1, 1, -1, "Win"};
            crc_cfg1.slots = crc_cfg0.slots;
            crc_w0.load_multiplayer(data_dir, crc_cfg0, gd, nullptr);
            crc_w1.load_multiplayer(data_dir, crc_cfg1, gd, nullptr);
            crc_w0.outcome = d2k::MissionOutcome::Victory;
            crc_w1.outcome = d2k::MissionOutcome::Defeat;
            const bool mp_end_crc_sym = (crc_w0.compute_sync_crc32() == crc_w1.compute_sync_crc32());
            const bool ux_4i_ok = wheel_view_only && click_unfocused && key_autoscroll && pgdn_clamp &&
                                  refocus_name_ok && hd_ov_ok && default_fastest_ok && mp_drag_dedup_ok && mp_end_crc_sym;

            std::printf("  [Info] Phase4I: cash15=%d duck=%d resume_sfx=%d bldgless_crush=%d bldgless_mine=%d jink=%d maps52=%d(%zu) ux=%d\n",
                        cd_15tick_ok ? 1 : 0, cd_ducked_ok ? 1 : 0, cd_resumed_ok ? 1 : 0,
                        bldgless_crushed ? 1 : 0, bldgless_resumed ? 1 : 0, bldgless_jinked ? 1 : 0,
                        all_cplay_deploy_ok ? 1 : 0, map52_ui.skirmish_maps.size(), ux_4i_ok ? 1 : 0);
            check(cd_15tick_ok && cd_ducked_ok && cd_resumed_ok &&
                  bldgless_crushed && bldgless_resumed && bldgless_jinked && all_cplay_deploy_ok && ux_4i_ok,
                  "Phase 4I: S_MONEYTICK 15-Tick Cooldown + EVA Ducking, Building-less AI Harvester, 52-Map Spawn & HD Overlay + Key Nav");
        }
    }

    // [modern MP] LAN: real-interface filter, host address choice, own chat echo dropped (2026-11-30)
    {
        const bool names_ok = d2k::lan_iface_name_is_virtual("utun4") && d2k::lan_iface_name_is_virtual("ppp0") &&
                              !d2k::lan_iface_name_is_virtual("en0") && !d2k::lan_iface_name_is_virtual("eth0");
        const bool proxy_ok = d2k::ipv4_is_proxy_virtual({198, 18, 0, 1}) && d2k::ipv4_is_proxy_virtual({198, 19, 255, 1}) &&
                              !d2k::ipv4_is_proxy_virtual({198, 20, 0, 1}) && !d2k::ipv4_is_proxy_virtual({192, 168, 31, 5});
        d2k::LocalIfaceV4 en{};
        en.addr = {192, 168, 31, 10}; en.mask = {255, 255, 255, 0}; en.bcast = {192, 168, 31, 255}; en.lan = true;
        d2k::NetEndpoint via_tun{};
        via_tun.addr[0] = 198; via_tun.addr[1] = 18; via_tun.addr[2] = 0; via_tun.addr[3] = 7; via_tun.port = 27900;
        const auto picked = d2k::pick_lan_host_endpoint(via_tun, {{10, 0, 0, 2}, {192, 168, 31, 20}}, {en});
        d2k::NetEndpoint direct = via_tun;
        direct.addr[0] = 192; direct.addr[1] = 168; direct.addr[2] = 31; direct.addr[3] = 30;
        const auto kept = d2k::pick_lan_host_endpoint(direct, {{192, 168, 31, 20}}, {en});
        const bool pick_ok = picked.addr[0] == 192 && picked.addr[3] == 20 && picked.port == 27900 && kept == direct;
        bool ifaces_ok = true;
        for (const auto& f : d2k::local_ipv4_interfaces()) {
            if (f.lan && (f.addr[0] == 127 || d2k::ipv4_is_proxy_virtual(f.addr))) ifaces_ok = false;
        }

        // a LAN browser's own line appears once (its broadcast / loopback copies are dropped), while a line
        // from another program on this machine (different source port) is still taken
        d2k::LockstepSession la;
        d2k::DualUdpSocket ext;
        bool echo_ok = false;
        const uint16_t disc = 27961;
        if (la.start_lan_browser("EchoA", 0, 0, disc) && ext.open(0, true, false)) {
            uint64_t t = 5000;
            auto pump = [&](int n) { for (int i = 0; i < n; ++i) { SDL_Delay(2); t += 20; la.pump_network(t, nullptr, &gd, nullptr); } };
            pump(3);
            la.send_lobby_chat("hi");
            const std::string other = "Other: yo";
            std::vector<uint8_t> pk = {0x44, 0x32, 0x4D, 0x4C, 8, static_cast<uint8_t>(other.size())};   // "D2ML" CTRL_LOBBY_CHAT
            pk.insert(pk.end(), other.begin(), other.end());
            d2k::NetEndpoint lo{};
            const bool lo_ok = d2k::NetEndpoint::parse("127.0.0.1:" + std::to_string(disc), disc, lo);
            if (lo_ok) ext.send_to(lo, pk.data(), pk.size());
            pump(15);
            auto count = [](const std::deque<std::string>& lg, const std::string& l) {
                return static_cast<int>(std::count(lg.begin(), lg.end(), l));
            };
            echo_ok = count(la.lobby_chat_log(), "EchoA: hi") == 1 && count(la.lobby_chat_log(), other) == 1;
            std::printf("  [Info] LAN chat: own=%d other=%d\n", count(la.lobby_chat_log(), "EchoA: hi"),
                        count(la.lobby_chat_log(), other));
        }
        check(names_ok && proxy_ok && pick_ok && ifaces_ok && echo_ok,
              "Modern MP LAN: utun / 198.18.0.0/15 filtered, announced real host address used, own chat echo dropped");
    }

    // [modern, 2026-11-30] B / U / Q hotkeys go through the original icon click; double click = same type on screen
    {
        bool letters_ok = true;
        for (size_t b = 0; b < gd.buildings.size(); ++b) {
            if (d2k::modern::bldg_letter(gd, static_cast<int>(b)) == 0) letters_ok = false;
        }
        const int wind = 10, cy_grp_letter = d2k::modern::bldg_letter(gd, 0);
        letters_ok = letters_ok && d2k::modern::bldg_letter(gd, wind) == 'W' && cy_grp_letter == 'Y' &&
                     d2k::modern::bldg_letter(gd, 46) == 'M' && d2k::modern::bldg_letter(gd, 17) == 'Z' &&
                     d2k::modern::bldg_letter(gd, 20) == 'R' && d2k::modern::bldg_letter(gd, 41) == 'F';
        d2k::GameWorld mw;
        d2k::SkirmishConfig mc;
        mc.map_code = "2PLAY1";
        mc.player_house = 0;
        mc.start_cash = 10000;
        mc.tech_level = 7;
        mc.unit_count = 0;   // 2PLAY1 flag near the bottom edge: 5+ TECHPOS units end next to the MCV
        mc.num_ai = 1;
        bool build_ok = false, place_ok = false, dbl_ok = false, dbl_add_ok = false;
        if (mw.load_skirmish(data_dir, mc, gd, nullptr)) {
            const uint8_t mps = mw.player_side();
            mw.shroud_enabled = false;
            for (auto& u : mw.mission.units) {
                if (u.alive && u.side == mps && u.type < gd.units.size() && gd.units[u.type].behavior == 6) {
                    mw.deselect_all();
                    u.selected = true;
                    mw.deploy_selected_mcv(gd, nullptr);
                    flush_orders(mw, gd);
                    break;
                }
            }
            for (int t = 0; t < 40; ++t) mw.step(gd, nullptr);   // the yard unpacks over a few ticks
            mw.refresh_buildable_lists(gd);
            const bool sent = d2k::modern::build_hotkey(mw, gd, 'W');
            flush_orders(mw, gd);
            const auto& bq = mw.economy[mps].bldg_queue;
            build_ok = sent && bq.building_type >= 0 && d2k::modern::bldg_letter(gd, bq.building_type) == 'W' &&
                       !d2k::modern::build_hotkey(mw, gd, 'J');   // no building has J
            mw.economy[mps].bldg_queue.progress = 0x5a00;
            place_ok = !d2k::modern::upgrade_hotkey(mw, gd, 'B') &&   // not in the upgrade panel
                       d2k::modern::place_ready_building(mw) &&
                       d2k::originput::mouse_mode(mw) == d2k::originput::kModePlace;
            d2k::originput::set_mouse_mode(mw, d2k::originput::kModeNormal);

            // two light infantry and a trooper next to each other in open sand
            int sx = -1, sy = -1;
            for (int y = 4; y < mw.mission.height - 4 && sx < 0; ++y)
                for (int x = 4; x < mw.mission.width - 6 && sx < 0; ++x) {
                    bool ok = true;
                    for (int d = 0; d < 3 && ok; ++d) {
                        const auto& c = mw.mission.at(x + d, y);
                        if ((c.flags & 0x2000u) == 0 || c.occupied_building != 0 || c.has_concrete) ok = false;
                    }
                    if (ok) { sx = x; sy = y; }
                }
            d2k::UnitEntity* i1 = (sx >= 0) ? mw.spawn_unit(mps, 0, sx, sy, gd) : nullptr;
            const int i1_id = i1 ? i1->id : 0;
            d2k::UnitEntity* i2 = (sx >= 0) ? mw.spawn_unit(mps, 0, sx + 1, sy, gd) : nullptr;
            const int i2_id = i2 ? i2->id : 0;
            d2k::UnitEntity* tr = (sx >= 0) ? mw.spawn_unit(mps, 1, sx + 2, sy, gd) : nullptr;
            const int tr_id = tr ? tr->id : 0;
            if (i1_id && i2_id && tr_id) {
                for (int t = 0; t < 4; ++t) mw.step(gd, nullptr);
                const auto* a = mw.find_unit(i1_id);
                const int px = a->x_fp >> 16, py = a->y_fp >> 16;
                const int vw = mw.mission.width * 32, vh = mw.mission.height * 32;
                mw.deselect_all();
                const bool hit = d2k::modern::select_same_type(mw, gd, px, py, 0, 0, vw, vh, false);
                int sel_inf = 0, sel_other = 0;
                for (const auto& u : mw.mission.units) {
                    if (!u.selected) continue;
                    if (u.type == 0) ++sel_inf; else ++sel_other;
                }
                dbl_ok = hit && sel_inf >= 2 && sel_other == 0 && mw.find_unit(i2_id)->selected;
                mw.deselect_all();
                mw.find_unit(tr_id)->selected = true;
                d2k::modern::select_same_type(mw, gd, px, py, 0, 0, vw, vh, true);
                dbl_add_ok = mw.find_unit(tr_id)->selected && mw.find_unit(i1_id)->selected && mw.find_unit(i2_id)->selected;
            }
        }
        std::printf("  [Info] Modern keys: letters=%d build=%d place=%d dbl=%d dbl_add=%d\n", letters_ok ? 1 : 0,
                    build_ok ? 1 : 0, place_ok ? 1 : 0, dbl_ok ? 1 : 0, dbl_add_ok ? 1 : 0);
        check(letters_ok && build_ok && place_ok && dbl_ok && dbl_add_ok,
              "Modern input: B/U letters by building group, B+W picks a wind trap, Q enters placement, double click = same type");
    }

    // Unit crate (0x8d4ce0.c:148-188): every unit added by 0x455870 exactly on the crate square, rolled from
    // DAT_006d9b50 unit groups, no aircraft / worm; picking it up neither talks nor shows a message
    {
        d2k::GameWorld cw;
        d2k::SkirmishConfig cc;
        cc.map_code = "2PLAY1";
        cc.player_house = 0;
        cc.tech_level = 7;
        cc.unit_count = 4;
        cc.num_ai = 1;
        bool crate_ok = false;
        int added_total = 0, runs = 0;
        if (cw.load_skirmish(data_dir, cc, gd, nullptr)) {
            const uint8_t cps = cw.player_side();
            crate_ok = true;
            for (int k = 0; k < 12 && crate_ok; ++k) {
                const int tx = 8 + k * 3, ty = 50;
                d2k::UnitEntity* car = cw.spawn_unit(cps, 9, tx, ty, gd);   // a vehicle on the crate square
                if (!car) continue;
                const int car_id = car->id;
                cw.mission.at(tx, ty).oflags &= ~8u;   // a moving vehicle reserves its square after 0x8d4ce0's check
                cw.crates.push_back({tx, ty, 1, true});
                cw.mission.at(tx, ty).oflags |= 0x1000u;   // the timed-object bit (0x44e8e0)
                const size_t before = cw.mission.units.size();
                size_t ui = 0;
                for (size_t i = 0; i < cw.mission.units.size(); ++i) if (cw.mission.units[i].id == car_id) ui = i;
                cw.check_crate_pickup_for_unit(ui, gd, nullptr, false, tx, ty);
                const size_t after = cw.mission.units.size();
                const int added = static_cast<int>(after - before);
                ++runs;
                added_total += added;
                if (added != 1 && added != 5) crate_ok = false;
                for (size_t i = before; i < after; ++i) {
                    const auto& nu = cw.mission.units[i];
                    const uint8_t beh = gd.units[nu.type].behavior;
                    const bool inf = gd.units[nu.type].is_infantry != 0;   // infantry take the square's sub-positions
                    const bool placed = inf ? ((nu.x_fp >> 16) / 32 == tx && (nu.y_fp >> 16) / 32 == ty)
                                            : ((nu.x_fp >> 16) == tx * 32 + 16 && (nu.y_fp >> 16) == ty * 32 + 16);
                    if (!placed || nu.side != cps ||
                        beh == 2 || beh == 5 || beh == 8 || beh == 9 || beh == 10) crate_ok = false;
                    if (added == 5 && gd.units[nu.type].is_infantry == 0) crate_ok = false;
                }
            }
            crate_ok = crate_ok && runs > 0 && gd.num_unit_groups > 0;
        }
        std::printf("  [Info] Unit crate: runs=%d added=%d groups=%d\n", runs, added_total, gd.num_unit_groups);
        check(crate_ok, "Unit crate 0x8d4ce0: units added on the crate square by 0x455870 (vehicle centred), groups DAT_006d9b50, no aircraft/worm, silent");
    }

    // Battle chain as in the original (2026-12-01): crush 0x49fa50/0x49f8f0 from the infantry's side, KillUnit
    // keeps no score, aircraft death explosions step once by their velocity, zero-distance bullets dropped
    {
        d2k::GameWorld bw;
        d2k::SkirmishConfig bc;
        bc.map_code = "2PLAY1";
        bc.player_house = 0;
        bc.tech_level = 7;
        bc.unit_count = 4;
        bc.num_ai = 1;
        bool crush_ok = false, nokill_score_ok = false, drift_ok = false, zero_ok = false;
        if (bw.load_skirmish(data_dir, bc, gd, nullptr)) {
            const uint8_t a = bw.player_side();
            const uint8_t b = static_cast<uint8_t>((a + 1) & 7u);
            int ix = -1, iy = -1;
            for (int y = 40; y < bw.mission.height - 4 && ix < 0; ++y)
                for (int x = 4; x < bw.mission.width - 8 && ix < 0; ++x) {
                    const auto& c = bw.mission.at(x, y);
                    if ((c.flags & 0x2000u) != 0 && c.occupied_building == 0 && (c.oflags & 0x8u) == 0 && (c.oflags & 0x3e0u) == 0) { ix = x; iy = y; }
                }
            d2k::UnitEntity* inf = (ix >= 0) ? bw.spawn_unit(b, 0, ix, iy, gd) : nullptr;
            if (inf) { inf->bf_x = inf->bt_x = static_cast<uint8_t>(ix); inf->bf_y = inf->bt_y = static_cast<uint8_t>(iy); }
            const int inf_id = inf ? inf->id : 0;
            d2k::UnitEntity* tank = (ix >= 0) ? bw.spawn_unit(a, 9, ix + 3, iy, gd) : nullptr;
            const int tank_id = tank ? tank->id : 0;
            if (inf_id && tank_id) {
                d2k::UnitEntity* t = bw.find_unit(tank_id);
                const d2k::UnitEntity* in = bw.find_unit(inf_id);
                t->bf_x = in->bf_x; t->bf_y = in->bf_y;
                t->x_fp = in->x_fp + (5 << 16); t->y_fp = in->y_fp;
                auto& of = bw.mission.at(in->bf_x, in->bf_y).oflags;
                of = (of & ~7u) | 8u | a;                                 // vehicle square owned by side a
                const auto dip_before = bw.mission.diplomacy;
                const int cas_b = bw.side_casualties[b], kill_a = bw.side_enemy_units_killed[a];
                const int ksame = bw.type_stats.units_killed[a][0 * 8u + a];
                int ii = -1;
                for (size_t k = 0; k < bw.mission.units.size(); ++k) if (bw.mission.units[k].id == inf_id) ii = static_cast<int>(k);
                const bool hit = d2k::origcombat::orig_49fa50_crush_test(bw, gd, nullptr, ii);
                const d2k::UnitEntity* dead = nullptr;   // find_unit skips units in state 0x11
                for (const auto& uu : bw.mission.units) if (uu.id == inf_id) dead = &uu;
                const bool slot_freed = dead && (bw.mission.at(dead->bf_x, dead->bf_y).oflags & (0x20u << (dead->sub_slot & 0x1fu))) == 0;   // 0x49f8f0.c:32-34
                crush_ok = hit && dead && dead->st == 0x11 && (dead->uflags & 0x400000u) != 0 && slot_freed &&
                           bw.side_casualties[b] == cas_b + 1 && bw.side_enemy_units_killed[a] == kill_a + 1 &&
                           bw.type_stats.units_killed[a][0 * 8u + a] == ksame + 1 &&   // the killer's own index (0x49f8f0.c:21-23)
                           bw.mission.diplomacy == dip_before;
            }
            // a death that is not a weapon kill or a crush counts nothing (KillUnit 0x49cde0 keeps no score)
            if (d2k::UnitEntity* v = (ix >= 0) ? bw.spawn_unit(b, 1, ix, iy + 2, gd) : nullptr) {
                const int cas_b = bw.side_casualties[b];
                bw.kill_unit(*v, a, -1, false, gd, nullptr);
                nokill_score_ok = bw.side_casualties[b] == cas_b;
            }
            // 0x456df0 / 0x49dd80: an explosion with 0x1000 moves once by its velocity, the others never
            const size_t e0 = bw.explosions.size();
            bw.spawn_explosion(1, a, 100 << 16, 100 << 16, gd, nullptr, 0, 0x1000u, 0, 3 << 16, -(2 << 16));
            bw.spawn_explosion(1, a, 100 << 16, 100 << 16, gd, nullptr, 0, 0u, 0, 3 << 16, -(2 << 16));
            if (bw.explosions.size() == e0 + 2) {
                bw.step_explosion_one(e0, gd, nullptr, -1);
                bw.step_explosion_one(e0, gd, nullptr, -1);
                bw.step_explosion_one(e0 + 1, gd, nullptr, -1);
                const auto& ea = bw.explosions[e0];
                const auto& eb = bw.explosions[e0 + 1];
                drift_ok = (ea.x_fp >> 16) == 103 && (ea.y_fp >> 16) == 98 && (eb.x_fp >> 16) == 100 && (eb.y_fp >> 16) == 100;
            }
            // 0x456a30.c:77-81: a zero-distance shot of the Sonic Tank (0x800) is dropped
            const size_t p0 = bw.projectiles.size();
            bw.fire_weapon(a, 6, 200 << 16, 200 << 16, 200 << 16, 200 << 16, 0, false, gd, nullptr, false, -1, 0, 0, 0);
            zero_ok = bw.projectiles.size() == p0;
            // 0x456a30: a Sonic wave keeps its aimed point in +0x1c / +0x1e (it goes off there when the counter
            // ends, 0x49be60.c:378-393); the velocity is (imul speed, d) idiv distance in 32 bits
            const int bi = bw.spawn_bullet(a, 6, 200 << 16, 200 << 16, 260 << 16, 200 << 16, 0, false, gd, 0, 0x60000, 0);
            // LMG (351.5625 px / tick) over 100 px: speed * 100 wraps past 2^31 in the original product
            const int bl = bw.spawn_bullet(a, 0, 200 << 16, 200 << 16, 300 << 16, 200 << 16, 0, false, gd, 0, 0x60000, 0);
            // 0x49be60.c:176-185: the homing direction is 0x49e160(trunc(x - tx), trunc(ty - y)) / 0x80 with the
            // target as a pixel word; the velocity words are not touched
            {
                const int bh = bw.spawn_bullet(a, 12, 200 << 16, 200 << 16, 199 << 16, 198 << 16, 0, false, gd, 0, 0x60000, 0);
                if (bh >= 0) {
                    auto& hb = bw.projectiles[static_cast<size_t>(bh)];
                    hb.x_fp = (200 << 16) | 0x8000;                    // 200.5 px: x - tx = 1.5 -> 1 (not floor(-1.5))
                    const int want = static_cast<int>(d2k::angle4096_vec(-1, -2)) / 0x80;
                    const int wrong = static_cast<int>(d2k::angle4096_vec(-2, -2)) / 0x80;
                    hb.dir = static_cast<uint8_t>(want);
                    hb.ticks_left = 50;
                    const int32_t vx0 = hb.vx_fp;
                    bw.step_projectile_one(static_cast<size_t>(bh), gd, nullptr, -1);
                    const auto& hb2 = bw.projectiles[static_cast<size_t>(bh)];
                    zero_ok = zero_ok && want != wrong && hb2.dir == want && hb2.vx_fp == vx0;
                }
            }
            zero_ok = zero_ok && bi >= 0 && bl >= 0 && (bw.projectiles[static_cast<size_t>(bi)].target_x_fp >> 16) == 260 &&
                      bw.projectiles[static_cast<size_t>(bl)].vx_fp ==
                          static_cast<int32_t>(static_cast<uint32_t>(gd.weapons[0].speed_fp) * 100u) / 100;
        }
        std::printf("  [Info] Battle chain: crush=%d nokill_score=%d drift=%d zero=%d\n", crush_ok ? 1 : 0, nokill_score_ok ? 1 : 0,
                    drift_ok ? 1 : 0, zero_ok ? 1 : 0);
        check(crush_ok && nokill_score_ok && drift_ok && zero_ok,
              "Battle chain: 0x49fa50/0x49f8f0 crush, KillUnit keeps no score, 0x1000 explosion steps once, zero-distance shot dropped");
    }

    // Crates and blooms as in the original (2026-12-01): picked up only by a unit moving onto the square,
    // 0x8d4ce0 returns 1 only for a unit crate, a type-7 bloom does nothing, reveal only for the picker's side
    {
        d2k::GameWorld cw;
        d2k::SkirmishConfig cc;
        cc.map_code = "2PLAY1";
        cc.player_house = 0;
        cc.tech_level = 7;
        cc.unit_count = 4;
        cc.num_ai = 1;
        bool stand_ok = false, ret_ok = false, seed_ok = false, reveal_ok = false;
        if (cw.load_skirmish(data_dir, cc, gd, nullptr)) {
            cw.crates_enabled = false;
            const uint8_t a = cw.player_side();
            int ix = -1, iy = -1;
            for (int y = 40; y < cw.mission.height - 4 && ix < 0; ++y)
                for (int x = 4; x < cw.mission.width - 8 && ix < 0; ++x) {
                    bool ok = true;
                    for (int d = 0; d < 5 && ok; ++d) {
                        const auto& c = cw.mission.at(x + d, y);
                        if ((c.flags & 0x2000u) == 0 || c.occupied_building != 0 || (c.oflags & 0x8u) != 0 || (c.oflags & 0x3e0u) != 0) ok = false;
                    }
                    if (ok) { ix = x; iy = y; }
                }
            d2k::UnitEntity* tk = (ix >= 0) ? cw.spawn_unit(a, 9, ix, iy, gd) : nullptr;
            if (tk) {
                const int tid = tk->id;
                tk->bf_x = tk->bt_x = static_cast<uint8_t>(ix); tk->bf_y = tk->bt_y = static_cast<uint8_t>(iy);
                size_t ti = 0;
                for (size_t k = 0; k < cw.mission.units.size(); ++k) if (cw.mission.units[k].id == tid) ti = k;
                // standing on a cash crate: nothing happens over ticks
                cw.crates.push_back({ix, iy, 0, true});
                cw.mission.at(ix, iy).oflags |= 0x1000u;   // the timed-object bit (0x44e8e0)
                const size_t ci = cw.crates.size() - 1;
                for (int t = 0; t < 3; ++t) cw.step(gd, nullptr);
                stand_ok = cw.crates[ci].alive;
                // entering it: taken, result 0; a unit crate on the next square: result 1
                const bool r_cash = cw.check_crate_pickup_for_unit(ti, gd, nullptr, false, ix, iy);
                cw.crates.push_back({ix + 2, iy, 1, true});
                cw.mission.at(ix + 2, iy).oflags |= 0x1000u;   // the timed-object bit (0x44e8e0)
                const bool r_unit = cw.check_crate_pickup_for_unit(ti, gd, nullptr, false, ix + 2, iy);
                ret_ok = !cw.crates[ci].alive && !r_cash && r_unit;
                // a seed bloom (type 7) entered: nothing
                d2k::SpiceBloom seed{};
                seed.tile_x = ix + 4; seed.tile_y = iy; seed.timer = 9999; seed.respawns = 3; seed.stage = 7; seed.alive = true;
                cw.spice_blooms.push_back(seed);
                const size_t pj0 = cw.projectiles.size();
                cw.check_crate_pickup_for_unit(ti, gd, nullptr, false, ix + 4, iy);
                seed_ok = cw.spice_blooms.back().alive && cw.spice_blooms.back().stage == 7 && cw.spice_blooms.back().respawns == 3 &&
                          cw.projectiles.size() == pj0;
                // a reveal crate: the picker's bit only
                const uint8_t other = static_cast<uint8_t>((a + 1) & 7u);
                cw.crates.push_back({ix + 1, iy, 2, true});
                cw.mission.at(ix + 1, iy).oflags |= 0x1000u;   // the timed-object bit (0x44e8e0)
                cw.check_crate_pickup_for_unit(ti, gd, nullptr, false, ix + 1, iy);
                const auto& corner = cw.mission.at(cw.mission.width - 1, cw.mission.height - 1);
                reveal_ok = (corner.explored_mask & (1u << a)) != 0 && (corner.explored_mask & (1u << other)) == 0;
            }
        }
        std::printf("  [Info] Crates: stand=%d ret=%d seed=%d reveal=%d\n", stand_ok ? 1 : 0, ret_ok ? 1 : 0, seed_ok ? 1 : 0, reveal_ok ? 1 : 0);
        check(stand_ok && ret_ok && seed_ok && reveal_ok,
              "Crates 0x8d4ce0 / 0x44ea70: pickup only on entering, result 1 only for a unit crate, seed bloom inert, reveal for the picker only");
        {
            // 0x44ea70.c:17-30: every crate timer counts down (0x7fffffff too) and a crate goes only when it reaches
            // exactly 0; 0x8d5780 needs the square's timed-object bit 0x1000
            d2k::GameWorld tw;
            bool tok = tw.load_mission(data_dir, "A1V1", gd, nullptr);
            if (tok) {
                tw.crates.push_back({5, 5, 0, true, 50, 0x7fffffff, 0, 0});
                tw.crates.push_back({6, 5, 0, true, 50, 1, 0, 0});
                tw.crates.push_back({7, 5, 0, true, 50, 0, 0, 0});
                tw.step_crates_and_blooms(gd, nullptr);
                tok = tw.crates[0].timer == 0x7ffffffe && tw.crates[0].alive && !tw.crates[1].alive && tw.crates[2].alive;
                tw.mission.at(8, 5).oflags &= ~0x1000u;
                tw.crates.push_back({8, 5, 0, true, 50, 5000, 0, 0});
                d2k::UnitEntity* tu = tw.spawn_unit(0, 9, 30, 30, gd);
                if (tu) {
                    const int32_t drip = tw.economy[0].cash_drip;
                    for (size_t k = 0; k < tw.mission.units.size(); ++k)
                        if (tw.mission.units[k].id == tu->id) tw.check_crate_pickup_for_unit(k, gd, nullptr, false, 8, 5);
                    tok = tok && tw.crates.back().alive && tw.economy[0].cash_drip == drip;
                }
            }
            check(tok, "0x44ea70 crate timers (0x7fffffff counts, == 0 expires), 0x8d5780 needs the 0x1000 square bit");
        }
        {
            // 0x46ddc0: the timers are the delay >> 3 (0 stays 0: the prices roll again next time), one sim_rand
            // per icon slot for the prices
            d2k::GameWorld tw;
            bool tok = tw.load_mission(data_dir, "A1V1", gd, nullptr);
            if (tok) {
                auto& gv = const_cast<d2k::GameData&>(gd).vars;
                const int32_t keep = gv.starport_update_delay;
                gv.starport_update_delay = 7;                         // >> 3 = 0
                auto& ec = tw.economy[0];
                ec.starport_basket.fill(0);
                ec.starport_price_timer = 0;
                ec.starport_stock_timer = 3;
                uint32_t seed = tw.sim_seed;
                for (int k = 0; k < 8; ++k) seed = seed * 0x343FDu + 0x269EC3u;
                tw.step_starport_for_side(0, gd);
                gv.starport_update_delay = keep;
                tok = ec.starport_price_timer == 0 && ec.starport_stock_timer == 2 && tw.sim_seed == seed;
            }
            check(tok, "0x46ddc0 starport: timers delay >> 3 without a floor, 8 price draws");
        }
        {
            // 0x8d5fb0 map objects: every TILEDATA building (groups 200..202 skipped) is made by 0x4563b0(.., 1, 0, 0)
            // in list order; its hp follows 0x44dac0's concrete count; TILEDATA sandworms are made in a campaign
            d2k::GameWorld mw;
            bool ok = mw.load_mission(data_dir, "A5V1", gd, nullptr);
            size_t want_b = 0;
            for (const auto& d : mw.mission.map_tiledata)
                if ((d.td & 0x80000000u) != 0 && static_cast<uint32_t>((d.td & 0xffffu) - 200u) >= 3u) ++want_b;
            ok = ok && mw.mission.buildings.size() == want_b && want_b > 0;
            for (const auto& b : mw.mission.buildings) {
                const auto& bt = gd.buildings[b.type];
                if ((bt.default_bldg_flags & 0x400000u) != 0) continue;
                int total = 0, conc = 0;
                for (int k = 0; k < 16; ++k) {
                    if ((bt.impassable_mask & (1u << k)) == 0) continue;
                    ++total;
                    const int cx = b.tile_x + (k & 3), cy = b.tile_y + (k >> 2);
                    if (mw.mission.in_bounds(cx, cy) && (mw.mission.at(cx, cy).oflags & 0x800u) != 0) ++conc;
                }
                if (total > 0) ok = ok && b.hp == ((conc * bt.max_hp) >> 1) / total + bt.max_hp / 2 &&
                                     b.degrades_no_concrete == (conc != total);
            }
            int map_worms = 0, made_worms = 0;
            for (const auto& d : mw.mission.map_tiledata) {
                if ((d.td & 0x80000000u) != 0) continue;
                const uint8_t sd = static_cast<uint8_t>((d.td >> 16) & 7u);
                const int t = d2k::MissionState::resolve_unit_for_house(static_cast<uint8_t>(d.td & 0xffu), mw.mission.side_house[sd] & 7u, gd);
                if (t >= 0 && gd.units[static_cast<size_t>(t)].behavior == 5) ++map_worms;
            }
            for (const auto& u : mw.mission.units) if (u.alive && gd.units[u.type].behavior == 5) ++made_worms;
            ok = ok && made_worms == map_worms;
            check(ok, "0x8d5fb0 map objects: TILEDATA buildings through 0x4563b0 (concrete count -> hp / 0x8000), worms from TILEDATA");
        }
        {
            // Layer 4 phase D fixes. 0x456a30.c:101-110: +0x44 / +0x45 = direction / (32 / frames), 0 for < 2 frames or
            // flag 0x80; 0x49be60.c:338: only a landing bullet lays spice (a crate / impact with that weapon does not)
            d2k::GameWorld dw;
            bool ok = dw.load_mission(data_dir, "A1V1", gd, nullptr);
            const int i16 = dw.spawn_bullet(0, 17, 100 << 16, 100 << 16, 300 << 16, 100 << 16, 0, false, gd, 0, 0x60000, 0);
            const int i1 = dw.spawn_bullet(0, 0, 100 << 16, 100 << 16, 300 << 16, 100 << 16, 0, false, gd, 0, 0x60000, 0);
            ok = ok && i16 >= 0 && i1 >= 0 && gd.weapon_art_frames[17] == 16 && gd.weapon_art_frames[0] == 1;
            ok = ok && dw.projectiles[static_cast<size_t>(i16)].dir == 4 && dw.projectiles[static_cast<size_t>(i16)].frame == 4 &&
                 dw.projectiles[static_cast<size_t>(i1)].dir == 0 && dw.projectiles[static_cast<size_t>(i1)].frame == 0;
            int sx = -1, sy = -1;
            for (int y = 2; y < dw.mission.height - 2 && sx < 0; ++y)
                for (int x = 2; x < dw.mission.width - 2 && sx < 0; ++x)
                    if ((dw.mission.at(x, y).oflags & 0x710000u) == 0x10000u) { sx = x; sy = y; }
            ok = ok && sx >= 0;
            if (sx >= 0) {
                const uint32_t before = dw.mission.at(sx, sy).oflags & 0x700000u;
                dw.apply_weapon_impact(0, gd.special_indices.weap_spice_expl, (sx * 32 + 16) << 16, (sy * 32 + 16) << 16, 0,
                                       false, gd, nullptr, false, 0, 0, false);
                ok = ok && (dw.mission.at(sx, sy).oflags & 0x700000u) == before;
            }
            check(ok, "Phase D: 0x456a30 bullet frame = dir / (32 / frames); spice laid only by a landing bullet (0x49be60.c:338)");
        }
        {
            // Phase D batch 2. 0x44ea70: a growing bloom's explosion belongs to side tick & 7 (disasm 0x44ebbe), not the
            // side the loop found. 0x46be50 / 0x46bff0: the base rectangle +0x262e8 is stored when the lists are rebuilt
            // and stays while the units move (a side without buildings).
            d2k::GameWorld dw;
            bool ok = dw.load_mission(data_dir, "A1V1", gd, nullptr);
            int bx = -1, by = -1;
            for (int y = 2; y < dw.mission.height - 2 && bx < 0; ++y)
                for (int x = 2; x < dw.mission.width - 2 && bx < 0; ++x)
                    if ((dw.mission.at(x, y).oflags & 0x7013f8u) == 0) { bx = x; by = y; }
            ok = ok && bx >= 0;
            if (bx >= 0) {
                dw.spice_blooms.clear();
                d2k::SpiceBloom sb{};
                sb.tile_x = bx; sb.tile_y = by; sb.timer = 1; sb.stage = 7;
                dw.spice_blooms.push_back(sb);
                dw.side_present.fill(0);
                dw.side_present[(dw.tick + 3u) & 7u] = 1;             // the loop would stop at tick + 3
                const size_t ne = dw.explosions.size();
                dw.step_crates_and_blooms(gd, nullptr);
                ok = ok && dw.explosions.size() == ne + 1 && dw.explosions.back().side == static_cast<uint8_t>(dw.tick & 7u) &&
                     dw.spice_blooms[0].stage == 8;
            }
            d2k::GameWorld rw;
            ok = rw.load_mission(data_dir, "A1V1", gd, nullptr) && ok;
            const uint8_t rs = 5;
            for (auto& b : rw.mission.buildings) if ((b.side & 7u) == rs) b.alive = false;
            d2k::UnitEntity* ru = rw.spawn_unit(rs, 0, 10, 10, gd);
            ok = ok && ru != nullptr;
            if (ru) {
                const int ux = (ru->x_fp >> 16) >> 5, uy = (ru->y_fp >> 16) >> 5;   // where spawn_unit put it
                rw.validate_side_queues_and_prereqs(rs, gd);
                const auto r0 = rw.economy[rs].base_rect_262e8;
                ok = ok && r0[2] == ux && r0[0] == uy && r0[3] == ux + 1 && r0[1] == uy + 1;
                ru->x_fp += (5 * 32) << 16;                           // the unit moves five squares east
                ok = ok && rw.economy[rs].base_rect_262e8 == r0;
                rw.validate_side_queues_and_prereqs(rs, gd);
                ok = ok && rw.economy[rs].base_rect_262e8[2] == ux + 5 && rw.economy[rs].base_rect_262e8[3] == ux + 6;
            }
            check(ok, "Phase D: 0x44ea70 bloom explosion side = tick & 7; 0x46be50 base rectangle stored until the next rebuild");
        }
        {
            // Phase D batch 2: 0x4563ef -> 0x44dac0.c:22-24 resets the damage byte (+9) of every +0x50 square for a
            // building placed by its owner, not only for the map's buildings
            d2k::GameWorld pw;
            bool ok = pw.load_mission(data_dir, "A1V1", gd, nullptr);
            int wt = -1;
            for (size_t i = 0; i < gd.buildings.size(); ++i)
                if (gd.buildings[i].behavior == 1 && (gd.buildings[i].default_bldg_flags & 0x400000u) == 0) { wt = static_cast<int>(i); break; }
            ok = ok && wt >= 0;
            if (wt >= 0) {
                const auto& bt = gd.buildings[static_cast<size_t>(wt)];
                const int tx = 20, ty = 20;
                for (int k = 0; k < 16; ++k) if (pw.mission.in_bounds(tx + (k & 3), ty + (k >> 2))) pw.mission.at(tx + (k & 3), ty + (k >> 2)).tile_damage = 7;
                pw.place_building(0, wt, tx, ty, gd, nullptr, true);
                for (int k = 0; k < 16; ++k) {
                    const int cx = tx + (k & 3), cy = ty + (k >> 2);
                    if (!pw.mission.in_bounds(cx, cy)) continue;
                    const uint8_t want = ((bt.foundation_mask >> k) & 1u) != 0 ? 0 : 7;
                    if (pw.mission.at(cx, cy).tile_damage != want) ok = false;
                }
            }
            check(ok, "Phase D: 0x44dac0 damage byte reset on the +0x50 squares of a placed building");
        }
        {
            // Phase D batch 3: the Deviator takeover is DamageTiles parameter 7 (bullet +0x04 & 0x40); a crate / event
            // explosion with the Deviator weapon passes 0 and converts nobody (0x8fc8c0.c:114)
            int tank = -1;
            for (size_t i = 0; i < gd.units.size(); ++i)
                if (gd.units[i].is_infantry == 0 && gd.units[i].behavior == 0 && gd.units[i].max_hp > 200) { tank = static_cast<int>(i); break; }
            bool ok = tank >= 0 && gd.weapons.size() > 16 && (gd.weapons[16].flags & 0x40u) != 0;
            for (int pass = 0; pass < 2 && ok; ++pass) {
                d2k::GameWorld vw;
                ok = vw.load_mission(data_dir, "A1V1", gd, nullptr) && ok;
                d2k::UnitEntity* v = vw.spawn_unit(1, tank, 12, 12, gd);
                ok = ok && v != nullptr;
                if (!v) break;
                const int vx = v->x_fp >> 16, vy = v->y_fp >> 16;
                size_t mine0 = 0;
                for (const auto& u : vw.mission.units) if (u.alive && u.side == 0) ++mine0;
                vw.damage_tiles_49d2e0(vx, vy, 0, 16, 0, 0, gd, nullptr, pass == 1);
                size_t mine1 = 0;
                for (const auto& u : vw.mission.units) if (u.alive && u.side == 0) ++mine1;
                ok = ok && (pass == 0 ? mine1 == mine0 : mine1 == mine0 + 1);
            }
            check(ok, "Phase D: Deviator takeover only with DamageTiles parameter 7 (a bullet's 0x40), not from other callers");
        }
        {
            // Phase D batch 4: a unit in state 0x11 is still in its side list: 0x4a5270 finds it on its square and
            // 0x49f4a0 lets it through (only a null object fails there)
            d2k::GameWorld kw;
            bool ok = kw.load_mission(data_dir, "A1V1", gd, nullptr);
            int tank = -1;
            for (size_t i = 0; i < gd.units.size(); ++i)
                if (gd.units[i].is_infantry == 0 && gd.units[i].behavior == 0 && gd.units[i].max_hp > 200) { tank = static_cast<int>(i); break; }
            d2k::UnitEntity* v = (tank >= 0) ? kw.spawn_unit(1, tank, 14, 14, gd) : nullptr;
            ok = ok && v != nullptr;
            if (v) {
                const int vid = v->id;
                d2k::origmap::orig_sync_objects(kw, gd);
                kw.kill_unit(*v, 0xff, -1, false, gd, nullptr);
                int vi = -1;
                for (size_t i = 0; i < kw.mission.units.size(); ++i) if (kw.mission.units[i].id == vid) vi = static_cast<int>(i);
                ok = ok && vi >= 0;
                if (vi >= 0) {
                    const auto& du = kw.mission.units[static_cast<size_t>(vi)];
                    ok = ok && !du.alive && du.st == 0x11;
                    uint8_t os = 0;
                    const int k = d2k::origmove::orig_4a5270_unit_on_tile(kw, gd, static_cast<uint32_t>(du.bf_x) << 5,
                                                                         static_cast<uint32_t>(du.bf_y) << 5, &os);
                    ok = ok && k == vi && d2k::origmove::orig_49f4a0_can_take_order(du, 0);
                }
            }
            check(ok, "Phase D: a unit in state 0x11 is found by 0x4a5270 and passes 0x49f4a0 (still in its side list)");
        }
        {
            // Phase D batch 5: state 0x17 finds its building with 0x4a4740 (one in state 0x11 too) and only a sale stops
            // it; a saboteur reaching a dying building runs 0x49ca10 again (+0x3b back to 0x1e)
            d2k::GameWorld sw;
            bool ok = sw.load_mission(data_dir, "A5V1", gd, nullptr);
            int sab = -1;
            for (size_t i = 0; i < gd.units.size(); ++i) if (gd.units[i].behavior == 4) { sab = static_cast<int>(i); break; }
            int bi = -1;
            for (size_t i = 0; i < sw.mission.buildings.size(); ++i)
                if (sw.mission.buildings[i].alive && (sw.mission.buildings[i].side & 7u) != 0) { bi = static_cast<int>(i); break; }
            ok = ok && sab >= 0 && bi >= 0;
            if (ok) {
                const int bid = sw.mission.buildings[static_cast<size_t>(bi)].id;
                sw.kill_building(sw.mission.buildings[static_cast<size_t>(bi)], 0, gd, nullptr);
                sw.mission.buildings[static_cast<size_t>(bi)].death3b = 5;
                d2k::UnitEntity* u = sw.spawn_unit(0, sab, 3, 3, gd);
                ok = ok && u != nullptr && sw.mission.buildings[static_cast<size_t>(bi)].bst == 0x11;
                if (u) {
                    const int uid = u->id;
                    u->dest_x = u->bf_x; u->dest_y = u->bf_y; u->move_steps = 0;
                    u->target_entity_id = bid;
                    u->st = 0x17;
                    int ui = -1;
                    for (size_t i = 0; i < sw.mission.units.size(); ++i) if (sw.mission.units[i].id == uid) ui = static_cast<int>(i);
                    d2k::origstates::orig_dispatch_state(sw, gd, nullptr, ui);
                    ok = ok && sw.mission.buildings[static_cast<size_t>(bi)].death3b == 0x1e;
                }
            }
            check(ok, "Phase D: state 0x17 acts on a building in state 0x11 too (0x4a4740), the saboteur re-runs 0x49ca10");
        }
        {
            // Phase D batch 6: 0x8d5fb0 pass 2. A crate / bloom exists only with one of the 0x1e timed-object slots
            // (0x44e790 -1 makes nothing); a 0x29..0x2d bloom sets spice 2 on its square even on concrete and
            // without a slot (.c:565-566). Custom copy of 2PLAY1: the first free squares get a concrete 0x29
            // bloom, 35 cash crates (6), then a 0x2a bloom.
            namespace fs = std::filesystem;
            std::error_code ec;
            const fs::path cdir(d2k::get_custom_maps_dir());
            fs::create_directories(cdir, ec);
            const fs::path mp = cdir / "D2KPHD30.MAP";
            std::vector<char> buf;
            {
                std::ifstream in(data_dir + "/maps/2PLAY1.MAP", std::ios::binary);
                buf.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            }
            bool ok = buf.size() > 4;
            std::vector<size_t> picked;
            if (ok) {
                uint16_t w = 0, h = 0;
                std::memcpy(&w, buf.data(), 2);
                std::memcpy(&h, buf.data() + 2, 2);
                const size_t n = static_cast<size_t>(w) * h;
                for (size_t i = 0; i < n && picked.size() < 37; ++i) {
                    uint16_t sp = 0;
                    std::memcpy(&sp, buf.data() + 4 + i * 4 + 2, 2);
                    if (sp == 0) picked.push_back(i);
                }
                ok = picked.size() == 37;
                auto put = [&](size_t i, uint16_t sp) { std::memcpy(buf.data() + 4 + i * 4 + 2, &sp, 2); };
                if (ok) {
                    uint16_t t = 0;
                    std::memcpy(&t, buf.data() + 4 + picked[0] * 4, 2);
                    t = static_cast<uint16_t>((t & 0x0fffu) | 0x1000u);          // concrete, owner side 0
                    std::memcpy(buf.data() + 4 + picked[0] * 4, &t, 2);
                    put(picked[0], 41);
                    for (size_t k = 1; k < 36; ++k) put(picked[k], 6);
                    put(picked[36], 42);
                    std::ofstream out(mp, std::ios::binary | std::ios::trunc);
                    out.write(buf.data(), static_cast<std::streamsize>(buf.size()));
                    ok = static_cast<bool>(out);
                }
            }
            d2k::GameWorld tw;
            d2k::SkirmishConfig c;
            c.map_code = "D2KPHD30";
            c.num_ai = 1;
            c.unit_count = 0;
            ok = ok && tw.load_skirmish(data_dir, c, gd, nullptr);
            if (ok) {
                const int W = tw.mission.width;
                const auto& b0 = tw.mission.tiles[picked[0]];
                const auto& b1 = tw.mission.tiles[picked[36]];
                ok = tw.crates.size() + tw.spice_blooms.size() == 30;
                ok = ok && (b0.oflags & 0x800u) != 0 && ((b0.oflags >> 20) & 7u) == 2u && b0.spice_level == 2;
                ok = ok && ((b1.oflags >> 20) & 7u) == 2u && b1.spice_level == 2 && (b1.oflags & 0x1000u) == 0;
                bool bloom0 = false, bloom36 = false;
                for (const auto& s : tw.spice_blooms) {
                    if (s.tile_y * W + s.tile_x == static_cast<int>(picked[0])) bloom0 = true;
                    if (s.tile_y * W + s.tile_x == static_cast<int>(picked[36])) bloom36 = true;
                }
                ok = ok && bloom0 && !bloom36;
            }
            fs::remove(mp, ec);
            check(ok, "Phase D: 0x8d5fb0 map crates / blooms take one of 0x1e slots; 0x29..0x2d spice 2 on concrete and without a slot");
        }
        {
            // Phase D batch 7: the main loop's game start (0x448550, disasm 0x4485f8 / 0x4485ff) sets DAT_006b63c8 = 0
            // and DAT_006b7050 = 1; a campaign mission never recomputes them, so a lost mission keeps its end delay
            d2k::GameWorld cw;
            bool ok = cw.load_mission(data_dir, "A1V1", gd, nullptr);
            ok = ok && cw.evs.game_over == 0 && cw.evs.non_ai_alive == 1;
            for (int t = 0; t < 40 && ok; ++t) cw.step(gd, nullptr);
            ok = ok && cw.evs.game_over == 0 && cw.evs.non_ai_alive == 1;
            check(ok, "Phase D: 0x448550 game start sets game_over 0 / non_ai_alive 1 (campaign keeps them)");
        }
        {
            // Phase E: a wall / turret stores its connection frame in +0x20 (0x4563ef.c:224-228 for itself,
            // 0x44e6d0 for the 8 neighbours, also after every removal 0x44df60.c:56); event condition 0x8f8200
            // reads that byte (bldg_byte -> rawx[0x20])
            bool found = false, ok = true;
            for (const char* code : {"A1V1", "H6V2", "O8V1", "A9V1", "H9V1", "O9V1"}) {
                d2k::GameWorld w;
                if (!w.load_mission(data_dir, code, gd, nullptr)) continue;
                d2k::origmap::orig_sync_objects(w, gd);
                auto& bs = w.mission.buildings;
                auto is_wall = [&](const d2k::BuildingEntity& b) {
                    return b.alive && b.type < gd.buildings.size() &&
                           (gd.buildings[b.type].behavior == 14 || gd.buildings[b.type].behavior == 16);
                };
                int walls = 0;
                for (const auto& b : bs) {
                    if (!is_wall(b)) continue;
                    ++walls;
                    ok = ok && b.rawx[0x20] == d2k::origrender::orig_44e580_wall_frame(w.mission, b.tile_x, b.tile_y);
                }
                // remove a wall that has a wall to its east: that neighbour loses its west link
                int victim = -1, east = -1;
                for (size_t i = 0; i < bs.size() && victim < 0; ++i) {
                    if (!is_wall(bs[i]) || gd.buildings[bs[i].type].behavior != 14) continue;
                    for (size_t j = 0; j < bs.size(); ++j) {
                        if (is_wall(bs[j]) && bs[j].tile_x == bs[i].tile_x + 1 && bs[j].tile_y == bs[i].tile_y) {
                            victim = static_cast<int>(i);
                            east = static_cast<int>(j);
                            break;
                        }
                    }
                }
                if (walls == 0 || victim < 0) continue;
                found = true;
                const uint8_t before = bs[static_cast<size_t>(east)].rawx[0x20];
                bs[static_cast<size_t>(victim)].alive = false;
                d2k::origmap::orig_sync_objects(w, gd);
                const auto& e = bs[static_cast<size_t>(east)];
                const uint8_t after = e.rawx[0x20];
                ok = ok && after == d2k::origrender::orig_44e580_wall_frame(w.mission, e.tile_x, e.tile_y) && after != before;
                std::printf("  [Info] %s walls %d: +0x20 east neighbour %u -> %u after removal\n", code, walls,
                            static_cast<unsigned>(before), static_cast<unsigned>(after));
                break;
            }
            check(found && ok, "Phase E: walls / turrets keep their connection frame in +0x20 (0x4563ef, 0x44e6d0 after place / remove)");
        }
    }
}

}  // namespace d2k_selftest
