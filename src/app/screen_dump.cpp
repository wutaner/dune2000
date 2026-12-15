#include "app/screen_dump.h"

#include "assets/font.h"
#include "assets/templates.h"
#include "assets/vqa.h"
#include "game/hud_layout.h"
#include "game/orig_ai.h"
#include "game/orig_air.h"
#include "game/orig_building.h"
#include "game/orig_combat.h"
#include "game/orig_move.h"
#include "game/orig_orders.h"
#include "game/orig_input.h"
#include "game/modern_input.h"
#include "game/orig_render.h"
#include "game/orig_production.h"
#include "game/orig_path.h"
#include "game/orig_states.h"
#include "game/renderer.h"
#include "game/save_load.h"
#include "game/ui_screens.h"
#include "game/world.h"
#include "game/orig_events.h"
#include "platform/audio.h"
#include "platform/net_multiplayer.h"
#include "platform/video.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <functional>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "app/app_util.h"
#include "selftest/test_common.h"

using namespace d2k::app;
using d2k_selftest::flush_orders;

namespace d2k::app {

// --dump-ppm <file> [--dump-screen <name>]: render one menu screen or game frame headless and save it as PPM.
int run_screen_dump(ScreenDumpContext& c) {
    const std::string& data_dir = c.data_dir;
    const std::string& mission_code = c.mission_code;
    const std::string& dump_ppm = c.dump_ppm;
    const std::string& dump_screen = c.dump_screen;
    const bool explicit_res = c.explicit_res;
    const bool demo_placement = c.demo_placement;
    const int res_w = c.res_w;
    const int res_h = c.res_h;
    const int sim_ticks = c.sim_ticks;
    auto& gd = c.gd;
    auto& font_small = c.font_small;
    auto& font_large = c.font_large;
    auto& ui = c.ui;
    auto& mp_session = c.mp_session;
    auto& world = c.world;
    auto& hud = c.hud;
    auto& hd_uibb = c.hd_uibb;
    auto& fb = c.fb;
    auto& menu_fb = c.menu_fb;
    auto& menu_hd_fb = c.menu_hd_fb;
    int& cam_x = c.cam_x;
    int& cam_y = c.cam_y;
    if (!dump_screen.empty() && dump_screen.rfind("hud_", 0) == 0) {
        d2k::SkirmishConfig hcfg = ui.get_skirmish_config();
        hcfg.map_code = ui.skirmish_maps.empty() ? "2PLAY1" : ui.skirmish_maps[0];
        hcfg.player_house = 0;
        hcfg.start_cash = 10000;
        hcfg.tech_level = 7;
        hcfg.unit_count = 4;
        hcfg.num_ai = 1;
        world.load_skirmish(data_dir, hcfg, gd, nullptr);
        const uint8_t dps = world.player_side();
        world.shroud_enabled = false;
        for (auto& u : world.mission.units) {
            if (u.alive && u.side == dps && u.type < gd.units.size() && gd.units[u.type].behavior == 6) {
                world.deselect_all();
                u.selected = true;
                world.deploy_selected_mcv(gd, nullptr);
                flush_orders(world, gd);   // [screenshot tool] run the queued node now
                break;
            }
        }
        auto place_near = [&](int bt) -> int {
            for (int ty = 2; ty < world.mission.height - 4; ++ty) {
                for (int tx = 2; tx < world.mission.width - 4; ++tx) {
                    if (world.can_place_building(dps, bt, tx, ty, gd)) {
                        world.place_building(dps, bt, tx, ty, gd, nullptr);
                        world.mission.buildings.back().hp = world.mission.buildings.back().max_hp;
                        world.mission.buildings.back().build_anim_frame = -1;
                        world.recalc_power(dps, gd);
                        return world.mission.buildings.back().id;
                    }
                }
            }
            return 0;
        };
        place_near(10);  // Wind Trap 1
        place_near(10);  // Wind Trap 2
        place_near(10);  // Wind Trap 3
        place_near(10);  // Wind Trap 4
        place_near(10);  // Wind Trap 5 (keeps base >= 100% power -> Radar ONLINE!)
        const int bar1 = place_near(13);  // Barracks 1
        const int bar2 = place_near(13);  // Barracks 2
        const int ref1 = place_near(20);  // Refinery
        place_near(26);  // Outpost (Radar)
        place_near(41);  // Heavy Factory
        const int htf1 = place_near(32);  // High Tech Factory (Atreides)
        place_near(53);  // IX Research
        place_near(46);  // Starport
        place_near(56);  // Palace
        if (auto* hb = world.find_building(htf1)) hb->upgrade_level = 1;
        world.economy[dps].group_upgrade_level[11] = 1;
        world.economy[dps].spice = 750;
        if (auto* rb = world.find_building(ref1)) rb->selected = true;
        world.refresh_buildable_lists(gd);
        for (int t = 0; t < 40; ++t) world.step(gd, nullptr);
        center_camera_on_base(world, gd, hud, cam_x, cam_y);

        d2k::RenderInput rin;
        rin.cam_x = cam_x;
        rin.cam_y = cam_y;
        rin.mouse_x = hud.view_w / 2;
        rin.mouse_y = hud.view_y0 + hud.view_h / 2;
        rin.mouse_in_window = true;

        if (dump_screen == "hud_main") {
            world.radar_toggled_crest = true;  // Show authentic UI_ENG.R16 House crest in radar
            world.superweapon_charge = d2k::GameWorld::kSuperweaponMax / 2;
            world.airstrike_charge = d2k::GameWorld::kAirstrikeMax;
        } else if (dump_screen == "hud_factory_busy") {
            // first buildable non-special unit queued: the other units of its factory must show grey (0x426e80)
            {
                const uint8_t ps = world.player_side();
                int cx = 0, cy = 0;
                for (const auto& bb : world.mission.buildings) if (bb.alive && bb.side == ps) { cx = bb.tile_x; cy = bb.tile_y; break; }
                for (int bt : {13, 41}) {   // barracks, heavy factory (as the self-tests use them)
                    d2k::BuildingEntity b{};
                    b.id = world.mission.next_entity_id++;
                    b.side = ps;
                    b.type = static_cast<uint8_t>(bt);
                    b.tile_x = cx + (bt == 13 ? 4 : 8);
                    b.tile_y = cy;
                    b.x_fp = (b.tile_x * 32) << 16;
                    b.y_fp = (b.tile_y * 32 + gd.buildings[bt].y_pixel_offset) << 16;
                    b.hp = b.max_hp = gd.buildings[bt].max_hp;
                    b.build_anim_frame = -1;
                    world.mission.buildings.push_back(b);
                }
                world.economy[ps].cash = 5000;
                world.mission.side_tech[ps] = 7;
                world.validate_side_queues_and_prereqs(ps, gd);
                world.refresh_viewer_sidebar_lists(gd);
            }
            for (int t : world.buildable_units) {
                const uint8_t bh = gd.units[static_cast<size_t>(t)].behavior;
                if (bh == 9 || bh == 10 || bh == 4 || bh == 12) continue;
                int same = 0;   // prefer a factory with a second buildable unit, so the grey shows
                for (int o : world.buildable_units) {
                    if (gd.units[static_cast<size_t>(o)].prereq1_bldg_grp == gd.units[static_cast<size_t>(t)].prereq1_bldg_grp) ++same;
                }
                if (same < 2) continue;
                d2k::origorders::orig_455510_unit_pick(world, gd, nullptr, world.player_side(), t);
                world.economy[world.player_side()].unit_queues[0].progress = 0x2000;
                break;
            }
        } else if (dump_screen == "hud_upgrade") {
            world.sidebar_mode = d2k::SidebarMode::Upgrade;
            if (!world.upgradeable_buildings.empty()) {
                world.start_upgrade_building_type(world.upgradeable_buildings[0], gd, nullptr);
                flush_orders(world, gd);   // [screenshot tool] run the queued node now
                for (int t = 0; t < 60; ++t) world.step(gd, nullptr);
            }
        } else if (dump_screen == "hud_starport") {
            world.sidebar_mode = d2k::SidebarMode::Starport;
            world.starport_tab = true;
            if (world.starport_units.size() >= 2) {
                world.starport_add_to_basket(world.starport_units[0], gd, nullptr);
                flush_orders(world, gd);   // [screenshot tool] run the queued node now
                world.starport_add_to_basket(world.starport_units[0], gd, nullptr);
                flush_orders(world, gd);   // [screenshot tool] run the queued node now
                world.starport_add_to_basket(world.starport_units[1], gd, nullptr);
                flush_orders(world, gd);   // [screenshot tool] run the queued node now
            }
        } else if (dump_screen == "hud_primary") {
            if (bar1 != 0 && bar2 != 0) {
                world.set_primary_building(bar1, gd, nullptr);
                flush_orders(world, gd);   // [screenshot tool] run the queued node now
                if (auto* b1 = world.find_building(bar1)) b1->selected = true;
                if (auto* b2 = world.find_building(bar2)) {
                    b2->selected = true;
                    cam_x = std::clamp(b2->tile_x * 32 - hud.view_w / 2, 0, std::max(0, world.mission.width * 32 - hud.view_w));
                    cam_y = std::clamp(b2->tile_y * 32 - hud.view_h / 2, 0, std::max(0, world.mission.height * 32 - hud.view_h));
                    rin.cam_x = cam_x;
                    rin.cam_y = cam_y;
                    rin.mouse_x = b2->tile_x * 32 + 24 - cam_x;
                    rin.mouse_y = hud.view_y0 + b2->tile_y * 32 + 24 - cam_y;
                    world.spawn_move_puff(b2->tile_x * 32 + 96, b2->tile_y * 32 + 32, gd);
                }
            }
        } else if (dump_screen == "hud_victory") {
            world.outcome = d2k::MissionOutcome::Victory;
            world.outcome_ticks = 30;
        } else if (dump_screen == "hud_harv_crush" || dump_screen == "hud_defeat") {
            // Spawn a Harvester right on open sand driving over crushed enemy infantry blood splats
            int sx = 18, sy = 50;
            for (int y = 6; y < world.mission.height - 6; ++y) {
                bool found = false;
                for (int x = 6; x < world.mission.width - 6; ++x) {
                    const auto& c = world.mission.at(x, y);
                    if ((c.flags & 0x10000u) != 0 && (c.flags & 0x2000u) != 0 &&
                        !c.has_concrete && c.occupied_building == 0 && (c.oflags & 0x8u) == 0) {
                        sx = x; sy = y; found = true; break;
                    }
                }
                if (found) break;
            }
            if (auto* hv = world.spawn_unit(dps, 8, sx, sy, gd)) {
                hv->facing = 12;
                hv->turret_facing = 12;
                hv->selected = (dump_screen == "hud_harv_crush");
                // Place crushed infantry blood splat slightly SOUTH (+10px) of Harvester center (previously sorted ON TOP!)
                d2k::InfantryCorpse cp1{};
                cp1.type = 0; cp1.side = 1; cp1.death_anim = 4;
                cp1.x_fp = hv->x_fp - (6 << 16);
                cp1.y_fp = hv->y_fp + (10 << 16);
                cp1.ticks_left = 30; cp1.alive = true;
                world.corpses.push_back(cp1);
                d2k::InfantryCorpse cp2 = cp1;
                cp2.x_fp = hv->x_fp - (22 << 16);
                cp2.y_fp = hv->y_fp - (10 << 16);
                cp2.ticks_left = 20;
                world.corpses.push_back(cp2);
            }
            cam_x = std::clamp(sx * 32 - hud.view_w / 2, 0, std::max(0, world.mission.width * 32 - hud.view_w));
            cam_y = std::clamp(sy * 32 - hud.view_h / 2, 0, std::max(0, world.mission.height * 32 - hud.view_h));
            rin.cam_x = cam_x;
            rin.cam_y = cam_y;
            if (dump_screen == "hud_defeat") {
                world.outcome = d2k::MissionOutcome::Defeat;
                world.outcome_ticks = 30;
            }
        } else if (dump_screen == "hud_playtest_stats1" || dump_screen == "hud_playtest_stats2") {
            rin.player_name = "Commander";
            world.economy[dps].total_harvested = 1400;
            world.side_enemy_units_killed[dps] = 12;
            world.side_enemy_bldgs_killed[dps] = 3;
            world.side_enemy_units_killed[1] = 4;
            world.side_casualties[dps] = 4;
            world.side_casualties[1] = 12;
            world.side_buildings_lost[1] = 3;
            if (!world.upgradeable_buildings.empty()) {
                world.start_upgrade_building_type(world.upgradeable_buildings[0], gd, nullptr);
                flush_orders(world, gd);   // [screenshot tool] run the queued node now
                world.tick = 16;  // Odd phase that previously flashed UPGRADE
            }
            if (auto* rb = world.find_building(ref1)) {
                const int dtx = rb->tile_x + gd.buildings[rb->type].exit_dx;
                const int dty = rb->tile_y + gd.buildings[rb->type].exit_dy;
                // Dock a Harvester inside the Refinery bay tipping spice + rising EX_REF smoke
                for (auto& u : world.mission.units) {
                    if (u.alive && u.side == dps && gd.units[u.type].behavior == 1) {
                        u.airlifted = false;
                        u.x_fp = (dtx * 32 + 16) << 16;
                        u.y_fp = (dty * 32 + 16) << 16;
                        u.facing = 12;
                        u.turret_facing = 12;
                        u.anim_frame = 9;
                        u.spice_carried = 400;
                        u.selected = true;
                        u.order = d2k::UnitOrder::HarvestUnload;
                        break;
                    }
                }
                // Spawn 4 Siege Tanks facing NE (4), SE (12), SW (20), NW (28) right beside Refinery
                const uint8_t dirs[4] = {4, 12, 20, 28};
                for (int k = 0; k < 4; ++k) {
                    if (auto* st = world.spawn_unit(dps, 15, rb->tile_x + k, rb->tile_y + 3, gd)) {
                        st->facing = dirs[k];
                        st->turret_facing = dirs[k];
                        st->selected = (k < 2);
                    }
                }
                // Anchored EX_REF dome glow (z_px == 0)
                d2k::Explosion smk{};
                smk.type = gd.special_indices.exp_ref;
                smk.side = dps;
                smk.x_fp = ((rb->x_fp >> 16) + gd.vars.refinery_explosion_offset_x) << 16;
                smk.y_fp = ((rb->y_fp >> 16) + gd.vars.refinery_explosion_offset_y) << 16;
                smk.z_px = 0;
                smk.frame = 3;
                smk.max_frames = 14;
                smk.alive = true;
                world.explosions.push_back(smk);

                cam_x = std::clamp(rb->tile_x * 32 - hud.view_w / 2 + 48, 0, std::max(0, world.mission.width * 32 - hud.view_w));
                cam_y = std::clamp(rb->tile_y * 32 - hud.view_h / 2 + 48, 0, std::max(0, world.mission.height * 32 - hud.view_h));
                rin.cam_x = cam_x;
                rin.cam_y = cam_y;
            }
            world.radar_view_mode = (dump_screen == "hud_playtest_stats1") ? 1 : 2;
        } else if (dump_screen == "hud_mod9_combat" || dump_screen == "hud_mod9_worm") {
            // Find open sand area for clean visual verification of Infantry stop pose, MUZ_TANK/MUZ_DEVAS & Sandworm wake
            int sx = 24, sy = 24;
            for (int y = 8; y < world.mission.height - 8; ++y) {
                bool found = false;
                for (int x = 8; x < world.mission.width - 12; ++x) {
                    bool ok = true;
                    for (int dy = -2; dy <= 4 && ok; ++dy) {
                        for (int dx = -2; dx <= 8 && ok; ++dx) {
                            const auto& c = world.mission.at(x + dx, y + dy);
                            if ((c.flags & 0x10000u) == 0 || (c.flags & 0x2000u) == 0 || c.has_concrete || c.occupied_building != 0) ok = false;
                        }
                    }
                    if (ok) { sx = x; sy = y; found = true; break; }
                }
                if (found) break;
            }
            world.deselect_all();
            if (dump_screen == "hud_mod9_combat") {
                // Walk 4 Light Infantry & 2 Troopers to destination and let them stop -> verify standing pose (anim_frame == 0)
                for (int k = 0; k < 4; ++k) {
                    if (auto* u = world.spawn_unit(dps, (k < 2) ? 0 : 1, sx + k, sy - 1, gd)) {
                        u->selected = true;
                    }
                }
                world.command_move((sx + 1) * 32 + 16, sy * 32 + 16, gd, nullptr);
                flush_orders(world, gd);   // [screenshot tool] run the queued node now
                for (int t = 0; t < 45; ++t) world.step(gd, nullptr);
                world.deselect_all();

                // Spawn Combat Tanks facing E (8), SE (12), S (16), SW (20) & Devastator facing E (8) firing live shots
                const uint8_t fdirs[4] = {8, 12, 16, 20};
                const int dxs[4] = {3, 2, 0, -2};
                const int dys[4] = {0, 2, 3, 2};
                for (int k = 0; k < 4; ++k) {
                    int tid = 0, eid = 0;
                    if (auto* t = world.spawn_unit(dps, 9, sx + k * 2, sy + 2, gd)) tid = t->id;
                    if (auto* e = world.spawn_unit(1, 9, sx + k * 2 + dxs[k], sy + 2 + dys[k], gd)) eid = e->id;
                    if (auto* t = world.find_unit(tid)) {
                        t->facing = fdirs[k];
                        t->turret_facing = fdirs[k];
                        t->fire_cooldown = 0;
                        t->order = d2k::UnitOrder::AttackUnit;
                        t->target_entity_id = eid;
                    }
                    if (auto* e = world.find_unit(eid)) {
                        e->hp = e->max_hp = 9999;
                        e->fire_cooldown = 9999;
                    }
                }
                world.step(gd, nullptr);  // Tick 1 of firing: MUZ_TANK (E44) visible at exact turret angles
            } else {
                // Spawn awake Sandworm slithering East across sand leaving disturbed-sand wake + devouring a Harvester
                {
                    const int wi = d2k::origair::orig_455870_add_unit(world, gd, 7, 25, sx, sy + 1, sx, sy + 1);
                    if (wi >= 0) {   // awake: state 0x1c, it picks the harvester below
                        world.mission.units[static_cast<size_t>(wi)].st = d2k::OrigState::Worm1C;
                        world.mission.units[static_cast<size_t>(wi)].f25 = 0;
                    }
                }
                if (auto* hv = world.spawn_unit(dps, 8, sx + 3, sy + 1, gd)) {
                    hv->manual_hold = true;  // Stationary Harvester on sand so jaws erupt at t=154
                }
                // Also show a second Sandworm mid-slither 2 tiles south with EX_WORMSN ripple
                int w2_id = 0;
                {
                    const int wi = d2k::origair::orig_455870_add_unit(world, gd, 7, 25, sx, sy + 3, sx, sy + 3);
                    if (wi >= 0) {   // slithering east (state 0x1b towards (sx + 6, sy + 3))
                        auto& w2 = world.mission.units[static_cast<size_t>(wi)];
                        w2.st = d2k::OrigState::Worm1B;
                        w2.dest_x = static_cast<uint8_t>(sx + 6);
                        w2.dest_y = static_cast<uint8_t>(sy + 3);
                        w2_id = w2.id;
                    }
                }

                for (int t = 0; t < 158; ++t) world.step(gd, nullptr);
                // Ensure an EX_WORMSN1 ripple is mid-frame on w2 for clear visual inspection
                for (const auto& u : world.mission.units) {
                    if (u.id == w2_id) {
                        d2k::Explosion ws{};
                        ws.type = 20; ws.side = 7; ws.x_fp = u.x_fp; ws.y_fp = u.y_fp;
                        ws.frame = 2; ws.max_frames = 5; ws.alive = true;
                        world.explosions.push_back(ws);
                    }
                }
            }
            cam_x = std::clamp((sx + 2) * 32 - hud.view_w / 2, 0, std::max(0, world.mission.width * 32 - hud.view_w));
            cam_y = std::clamp((sy + 2) * 32 - hud.view_h / 2, 0, std::max(0, world.mission.height * 32 - hud.view_h));
            rin.cam_x = cam_x;
            rin.cam_y = cam_y;
        } else if (dump_screen == "hud_mod11") {
            // Visual verification of:
            // 1) Clean 20px top bar (zero banner text on top bezel, zero tan mockup rows at y=20..21)
            // 2) Authentic FONTCOL.FNT + FONTCOL.FPL HUD messages below top bar at (8, 24) & (8, 44)
            // 3) Barracks trainees walking out onto south apron (tx+1, ty+2) right beside Barracks
            // 4) Harvester routing around Refinery vats into SE dock bay (tx+2, ty+1) + real Carryall overhead
            if (auto* b1 = world.find_building(bar1)) {
                b1->is_primary = true;
                for (int k = 0; k < 4; ++k) {
                    world.spawn_unit_from_building(dps, (k & 1), *b1, gd);
                    for (int t = 0; t < 18; ++t) world.step(gd, nullptr);
                }
            }
            if (auto* rb = world.find_building(ref1)) {
                cam_x = std::clamp(rb->tile_x * 32 - hud.view_w / 2 + 32, 0, std::max(0, world.mission.width * 32 - hud.view_w));
                cam_y = std::clamp(rb->tile_y * 32 - hud.view_h / 2 + 16, 0, std::max(0, world.mission.height * 32 - hud.view_h));
                rin.cam_x = cam_x;
                rin.cam_y = cam_y;
                rin.mouse_x = 30;
                rin.mouse_y = 8;
                rin.mouse_still_ticks = 30;  // Also verify stepped "Options" tooltip on OPTIONS button
            }
            world.add_hud_message(gd.get_text("AirStrikeReady").empty() ? "Air Strike Ready" : gd.get_text("AirStrikeReady"), 400);
            world.add_hud_message(gd.get_text("FremenReady").empty() ? "Fremen Ready" : gd.get_text("FremenReady"), 400);
        } else if (dump_screen == "hud_mod12") {
            // Visual verification of Module 12:
            // 1) Crisp 16-bit UIBB gold plate + razor-sharp etched "OPTIONS" text at (0,0)
            // 2) Authentic bright Yellow FONTCOL.FNT HUD message ("Unit Ready") below top bar
            // 3) Heavy Factory (beh==8) producing 3 Combat Tanks -> rolling cleanly out onto south apron/parking with ZERO roof stacking
            // 4) Autonomous Carryall circling overhead
            int hfac_id = 0;
            for (const auto& b : world.mission.buildings) {
                if (b.alive && b.side == dps && gd.buildings[b.type].behavior == 8) { hfac_id = b.id; break; }
            }
            if (auto* hf = world.find_building(hfac_id)) {
                hf->selected = true;
                hf->is_primary = true;
                d2k::origair::orig_455870_add_unit(world, gd, dps, 18, hf->tile_x + 2, hf->tile_y + 1, hf->tile_x + 2, hf->tile_y + 1);
                for (int k = 0; k < 3; ++k) {
                    world.spawn_unit_from_building(dps, 9, *hf, gd);
                    for (int t = 0; t < 55; ++t) world.step(gd, nullptr);
                }
                cam_x = std::clamp(hf->tile_x * 32 - hud.view_w / 2 + 48, 0, std::max(0, world.mission.width * 32 - hud.view_w));
                cam_y = std::clamp(hf->tile_y * 32 - hud.view_h / 2 + 48, 0, std::max(0, world.mission.height * 32 - hud.view_h));
                rin.cam_x = cam_x;
                rin.cam_y = cam_y;
            }
            world.add_hud_message(gd.get_text("UnitReady").empty() ? "Unit Ready" : gd.get_text("UnitReady"), 400);
        } else if (dump_screen == "hud_mod13_airlift" || dump_screen == "hud_mod13_fx") {
            int sx = 24, sy = 24;
            for (int y = 8; y < world.mission.height - 8; ++y) {
                bool found = false;
                for (int x = 8; x < world.mission.width - 12; ++x) {
                    bool ok = true;
                    for (int dy = -2; dy <= 4 && ok; ++dy) {
                        for (int dx = -2; dx <= 8 && ok; ++dx) {
                            const auto& c = world.mission.at(x + dx, y + dy);
                            if ((c.flags & 0x10000u) == 0 || (c.flags & 0x2000u) == 0 || c.has_concrete || c.occupied_building != 0) ok = false;
                        }
                    }
                    if (ok) { sx = x; sy = y; found = true; break; }
                }
                if (found) break;
            }
            world.deselect_all();
            if (dump_screen == "hud_mod13_airlift") {
                // 1) Carryall mid-vertical-takeoff (altitude=32, vstate=2) lifting a loaded Harvester at (alt-10)=22px
                int lift_harv_id = 0;
                if (auto* lh = world.spawn_unit(dps, 8, sx, sy + 1, gd)) {
                    lh->facing = 12;
                    lh->turret_facing = 12;
                    lh->spice_carried = 700;
                    lh->airlifted = true;
                    lift_harv_id = lh->id;
                }
                int ca_id = 0;
                {
                    const int ci = d2k::origair::orig_455870_add_unit(world, gd, dps, 18, sx, sy + 1, sx, sy + 1);
                    if (ci >= 0) {   // climbing (state 0x16) at 32 px with the harvester (+0x08 & 0x100)
                        auto& ca = world.mission.units[static_cast<size_t>(ci)];
                        ca.x_fp = (sx * 32 + 16) << 16; ca.y_fp = ((sy + 1) * 32 + 16) << 16;
                        ca.bf_x = ca.bt_x = ca.dest_x = static_cast<uint8_t>(sx);
                        ca.bf_y = ca.bt_y = ca.dest_y = static_cast<uint8_t>(sy + 1);
                        ca.facing = 12;
                        ca.st = d2k::OrigState::Ascend;
                        ca.z_fp = 32 << 16;
                        ca.uflags |= 0x100u;
                        ca.target_entity_id = lift_harv_id;
                        ca_id = ca.id;
                    }
                    if (auto* lh = world.find_unit(lift_harv_id)) {
                        lh->uflags |= 0x100u;
                        lh->st = d2k::OrigState::Carried;
                    }
                }
                // 2) Stationary Harvester at (sx+4, sy+1) with Light Infantry squad routing cleanly around it
                if (auto* gh = world.spawn_unit(dps, 8, sx + 4, sy + 1, gd)) {
                    gh->manual_hold = true;
                    gh->facing = 8;
                    gh->turret_facing = 8;
                }
                for (int k = 0; k < 4; ++k) {
                    if (auto* u = world.spawn_unit(dps, 0, sx + 2, sy + 1, gd)) {
                        u->selected = true;
                    }
                }
                world.command_move((sx + 6) * 32 + 16, (sy + 1) * 32 + 16, gd, nullptr);
                flush_orders(world, gd);   // [screenshot tool] run the queued node now
                for (int t = 0; t < 24; ++t) {
                    // Step infantry around Harvester while keeping lifted showcase Carryall at mid-climb altitude=32
                    if (auto* ca = world.find_unit(ca_id)) ca->z_fp = 31 << 16;
                    world.step(gd, nullptr);
                }
            } else {
                // 1) Enemy Combat Tank crushing two Light Infantry -> flat dir=4 squished blood-splats behind treads
                if (auto* v1 = world.spawn_unit(dps, 0, sx, sy, gd)) v1->fire_cooldown = 99999;
                if (auto* v2 = world.spawn_unit(dps, 0, sx + 1, sy, gd)) v2->fire_cooldown = 99999;
                if (auto* ct = world.spawn_unit(1, 9, sx - 1, sy, gd)) {
                    ct->facing = 8;
                    ct->turret_facing = 8;
                    ct->fire_cooldown = 99999;
                    ct->order = d2k::UnitOrder::Move;
                    ct->path = {{sx, sy}, {sx + 1, sy}, {sx + 2, sy}};
                }
                for (int t = 0; t < 44; ++t) world.step(gd, nullptr);

                // 2) Bare-sand progressive blast craters (crater_sprites[1]) + destroyed Tank mid EX_WHITEN1 + EX_BANG13 + 10t hull
                auto& c_lgt = world.mission.at(sx + 3, sy + 2);
                c_lgt.tile_damage = 36; c_lgt.crater_idx = 2; c_lgt.spice_level = 0;
                auto& c_hvy = world.mission.at(sx + 5, sy + 2);
                c_hvy.tile_damage = 96; c_hvy.crater_idx = 6; c_hvy.spice_level = 0;
                auto& c_mid = world.mission.at(sx + 4, sy + 1);
                c_mid.tile_damage = 64; c_mid.crater_idx = 4; c_mid.spice_level = 0;

                d2k::DyingVehicleVisual dv{};
                dv.entity_id = 99001;
                dv.side = 1;
                dv.type = 9;
                dv.facing = 20;
                dv.turret_facing = 22;
                dv.tile_x = sx + 4;
                dv.tile_y = sy + 1;
                dv.x_fp = ((sx + 4) * 32 + 16) << 16;
                dv.y_fp = ((sy + 1) * 32 + 16) << 16;
                dv.ticks_left = 8;
                world.dying_vehicles.push_back(dv);

                d2k::Explosion wh{};
                wh.type = 12; wh.side = 0; wh.x_fp = dv.x_fp; wh.y_fp = dv.y_fp;
                wh.frame = 1; wh.max_frames = 5; wh.alive = true;
                world.explosions.push_back(wh);

                d2k::Explosion fb_ex{};
                fb_ex.type = 9; fb_ex.side = 0; fb_ex.x_fp = dv.x_fp; fb_ex.y_fp = dv.y_fp;
                fb_ex.frame = 2; fb_ex.max_frames = 14; fb_ex.alive = true;
                world.explosions.push_back(fb_ex);
            }
            cam_x = std::clamp((sx + 2) * 32 - hud.view_w / 2, 0, std::max(0, world.mission.width * 32 - hud.view_w));
            cam_y = std::clamp((sy + 1) * 32 - hud.view_h / 2, 0, std::max(0, world.mission.height * 32 - hud.view_h));
            rin.cam_x = cam_x;
            rin.cam_y = cam_y;
        } else if (dump_screen == "hud_build_menu") {
            rin.hotkey_menu = 'B';   // [modern] B pressed: letters on the building icons
        } else if (dump_screen == "hud_weapons") {
            // One in-flight projectile of every weapon (0x428070), 6 per row 48 px apart, for a visual check.
            const int bx = cam_x + hud.view_w / 2 - 120, by = cam_y + hud.view_h / 2 - 120;
            for (size_t wi = 0; wi < gd.weapons.size(); ++wi) {
                d2k::Projectile pj{};
                pj.id = 90000 + static_cast<int>(wi);
                pj.side = 0;
                pj.weapon_id = static_cast<uint8_t>(wi);
                pj.x_fp = (bx + static_cast<int>(wi % 6) * 48) << 16;
                pj.y_fp = (by + static_cast<int>(wi / 6) * 48) << 16;
                pj.dir = 4;
                pj.flags = gd.weapons[wi].flags;
                pj.sonic_wave = (pj.flags & 0x800u) != 0;
                pj.alive = true;
                world.projectiles.push_back(pj);
            }
            world.deselect_all();
            std::printf("hud_weapons: grid origin on screen (%d,%d), 48 px pitch, 6 per row\n",
                        bx - cam_x, by - cam_y + hud.view_y0);
        } else if (dump_screen == "hud_mp_chat") {
            world.is_multiplayer = true;
            world.side_active[0] = true; world.side_is_human[0] = true; world.side_names[0] = "PaulAtreides";
            world.side_active[1] = true; world.side_is_human[1] = true; world.side_names[1] = "BaronHark";
            world.side_active[2] = true; world.side_is_human[2] = false;
            world.side_enemy_units_killed[0] = 14; world.side_enemy_bldgs_killed[0] = 3;
            world.side_enemy_units_killed[1] = 9;  world.side_enemy_bldgs_killed[1] = 1;
            world.side_enemy_units_killed[2] = 4;
            world.radar_view_mode = 1;
            world.add_hud_message("^3BaronHark: ^2Form alliance against the AI?", 400);
            world.add_hud_message("^0PaulAtreides: ^2Agreed! Pressing [A] on your tank.", 400);
            rin.chat_prompt_open = true;
            rin.chat_recipient = "BaronHark : ";
            rin.chat_buffer = "Deploying Sonic Tanks on east ridge";
            rin.render_ms = 350;  // Caret visible phase
        } else if (dump_screen == "hud_mp_spectator") {
            world.is_multiplayer = true;
            world.side_active[0] = true; world.side_is_human[0] = true; world.side_names[0] = "PaulAtreides";
            world.side_active[1] = true; world.side_is_human[1] = true; world.side_names[1] = "BaronHark";
            world.side_active[2] = true; world.side_is_human[2] = true; world.side_names[2] = "OrdosExec";
            world.side_defeated[dps] = true;
            world.side_is_spectator[dps] = true;
            world.shroud_enabled = false;
            world.add_hud_message("Defeated - Spectating remaining commanders live!", 400);
        }
        d2k::render_world(fb, gd, hd_uibb, hud, font_small, font_large, world, rin);
        if (world.outcome != d2k::MissionOutcome::Playing) {
            ui.render_win_lose_box(fb, gd, font_small, world.outcome == d2k::MissionOutcome::Victory);
        }
    } else if (!dump_screen.empty()) {
        if (dump_screen == "main") ui.screen = d2k::AppScreen::MainMenu;
        else if (dump_screen == "credits") ui.screen = d2k::AppScreen::Credits;
        else if (dump_screen == "mptype") ui.screen = d2k::AppScreen::MultiplayerType;
        else if (dump_screen == "display") {
            ui.screen = d2k::AppScreen::DisplayOptions;
            ui.is_fullscreen = false;
        }
        else if (dump_screen == "difficulty") ui.screen = d2k::AppScreen::DifficultySelect;
        else if (dump_screen == "loadmis") ui.screen = d2k::AppScreen::MissionSelect;
        else if (dump_screen == "difficulty2") { ui.difficulty_from_loadmis = true; ui.screen = d2k::AppScreen::DifficultySelect; }
        else if (dump_screen == "house") ui.screen = d2k::AppScreen::HouseSelect;
        else if (dump_screen == "house_accept") {
            ui.selected_house = 0;
            ui.screen = d2k::AppScreen::HouseAccept;
        }
        else if (dump_screen == "campaign") {
            ui.screen = d2k::AppScreen::CampaignMap;
            ui.selected_house = 0;
            ui.selected_mission_num = 3;
        }
        else if (dump_screen == "confirm_qc") {
            ui.screen = d2k::AppScreen::ConfirmQuitCampaign;
            ui.selected_house = 0;
            ui.selected_mission_num = 3;
        }
        else if (dump_screen == "mentat") {
            ui.load_mentat_briefing_pages(0, 1);
            ui.mentat_page_idx = 0;
            ui.screen = d2k::AppScreen::MentatBriefing;
        }
        else if (dump_screen == "mentat_lore") {
            ui.load_mentat_briefing_pages(0, 1);
            ui.mentat_page_idx = 1;
            ui.screen = d2k::AppScreen::MentatBriefing;
        }
        else if (dump_screen == "skirmish" || dump_screen == "skirmish_crates_off" || dump_screen == "skirmish_modern") {
            for (size_t i = 0; i < ui.skirmish_maps.size(); ++i) {
                if (ui.skirmish_maps[i] == "6PLAY1") { ui.selected_skirmish_idx = static_cast<int>(i); break; }
            }
            ui.skirmish_ai_count = 4;
            ui.skirmish_colour = 3;
            ui.edit_focus = d2k::UiEditFocus::SkirmishName;
            if (dump_screen == "skirmish_crates_off") {
                ui.skirmish_crates = false;
                ui.skirmish_worms = 2;
                ui.selected_house = 1;
            } else if (dump_screen == "skirmish_modern") {
                ui.skirmish_modern_ai = true;
                ui.skirmish_llm_ai_count = 2;
            }
            ui.screen = d2k::AppScreen::SkirmishSetup;
        }
        else if (dump_screen == "load") {
            ui.screen = d2k::AppScreen::LoadSaveMenu;
            ui.load_save_mode = d2k::LoadSaveMode::Load;
        }
        else if (dump_screen == "save") {
            ui.screen = d2k::AppScreen::LoadSaveMenu;
            ui.load_save_mode = d2k::LoadSaveMode::Save;
            ui.save_edit_text = "A1V1 - Arrakis Outpost";
            ui.edit_focus = d2k::UiEditFocus::SaveSlotName;
            ui.in_game_overlay = true;
        }
        else if (dump_screen == "settings" || dump_screen == "settings_95") {
            ui.screen = d2k::AppScreen::GameSettings;
            ui.in_game_overlay = true;
            if (dump_screen == "settings_95") {
                ui.settings.game_speed = 95;
                ui.settings.game_speed_hz = d2k::game_speed_to_hz(95);
            }
        }
        else if (dump_screen == "score") {
            d2k::ScoreSummary ssum{};
            ssum.victory = true;
            ssum.house = 0;
            ssum.enemy_house = 2;  // Ordos in A1V1
            ssum.mission_num = 1;
            ssum.score_mult = 1.0f;
            ssum.mission_title = "A1V1";
            ssum.spice_harvested = 2650;
            ssum.enemy_spice_harvested = 950;
            ssum.units_lost = 3; ssum.total_units_lost = 21; ssum.total_bldgs_lost = 4; ssum.total_spice = 3600;
            ssum.enemy_units_destroyed = 18;
            ssum.bldgs_lost = 0;
            ssum.enemy_bldgs_destroyed = 4;
            ssum.duration_seconds = 245;
            ssum.is_skirmish = false;
            ui.begin_score_screen(ssum);
            ui.screen = d2k::AppScreen::ScoreScreen;
            ui.skip_score_anim();  // finish count-up for full HS_TABLE screenshot
        }
        else if (dump_screen == "score_mid") {
            d2k::ScoreSummary ssum{};
            ssum.victory = true;
            ssum.house = 0;
            ssum.enemy_house = 2;
            ssum.mission_num = 3;
            ssum.score_mult = 1.5f;
            ssum.mission_title = "A3V1";
            ssum.spice_harvested = 2650;
            ssum.enemy_spice_harvested = 950;
            ssum.units_lost = 4; ssum.total_units_lost = 24; ssum.total_bldgs_lost = 6; ssum.total_spice = 3600;
            ssum.enemy_units_destroyed = 20;
            ssum.bldgs_lost = 1;
            ssum.enemy_bldgs_destroyed = 5;
            ssum.duration_seconds = 340;
            ssum.is_skirmish = false;
            ui.begin_score_screen(ssum);
            ui.screen = d2k::AppScreen::ScoreScreen;
            const uint64_t t0 = SDL_GetTicks();
            ui.start_score_screen(t0);
            for (uint64_t dt = 100; dt <= 5200; dt += 100) {
                ui.step_score_anim(t0 + dt, nullptr);  // midway through Buildings row 1 (HS_TABLE still hidden!)
            }
        }
        else if (dump_screen == "score_sk" || dump_screen == "score_sk_lose") {
            d2k::ScoreSummary ssum{};
            ssum.victory = (dump_screen == "score_sk");
            ssum.is_skirmish = true;
            ssum.duration_seconds = 615;
            if (dump_screen == "score_sk_lose") {
                ssum.side_rows[0] = {true, false, 0, 3, "Commander",  9, 28, 7, 1, 3400, 1};
                ssum.side_rows[1] = {true, true,  1, 1, "Computer",  28,  9, 1, 7, 7800, 0};
            } else {
                ssum.side_rows[0] = {true, false, 0, 3, "Commander", 34, 8, 1, 12, 8400, 0};
                ssum.side_rows[1] = {true, true,  1, 1, "Computer",  15, 22, 6, 2, 5100, 1};
                ssum.side_rows[2] = {true, true,  2, 2, "Computer",  11, 18, 5, 1, 4300, 2};
                ssum.side_rows[3] = {true, true,  0, 5, "Computer",   7, 19, 4, 0, 3200, 3};
            }
            ui.begin_score_screen(ssum);
            ui.screen = d2k::AppScreen::ScoreScreen;
        }
        else if (dump_screen == "options") {
            ui.screen = d2k::AppScreen::OptionsOverlay;
            ui.in_game_overlay = true;
            ui.in_game_is_skirmish = false;
        }
        else if (dump_screen == "options_sk") {
            ui.screen = d2k::AppScreen::OptionsOverlay;
            ui.in_game_overlay = true;
            ui.in_game_is_skirmish = true;
        }
        else if (dump_screen == "abort") {
            ui.screen = d2k::AppScreen::AbortChoice;
            ui.in_game_overlay = true;
        }
        else if (dump_screen == "confirm_abort") {
            ui.screen = d2k::AppScreen::ConfirmAbort;
            ui.in_game_overlay = true;
        }
        else if (dump_screen == "briefing") {
            ui.screen = d2k::AppScreen::MissionBriefing;
            ui.in_game_overlay = true;
            ui.active_mission_id = "A1V1";
            ui.active_spice_goal = 2500;
        }
        else if (dump_screen == "sound") {
            ui.screen = d2k::AppScreen::SoundJukebox;
            ui.in_game_overlay = true;
        }
        else if (dump_screen == "mission_select") {
            ui.screen = d2k::AppScreen::MissionSelect;
        }
        else if (dump_screen == "mercs") {
            ui.screen = d2k::AppScreen::MercenaryMenu;
            ui.merc_page = 0;
        }
        else if (dump_screen == "help") {
            ui.screen = d2k::AppScreen::HelpModal;
            ui.in_game_overlay = true;
        }
        else if (dump_screen == "lan_lobby") {
            mp_session.host_room(d2k::MpTransportMode::Lan, "Arrakis LAN", "Paul", 0, 0, "4PLAY1", 4, "", 0);
            ui.player_name = "Commander";
            ui.edit_focus = d2k::UiEditFocus::SkirmishName;
            ui.screen = d2k::AppScreen::LanLobby;
        }
        else if (dump_screen == "direct_ip") {
            ui.edit_focus = d2k::UiEditFocus::DirectIpAddr;
            ui.screen = d2k::AppScreen::DirectIpMenu;
        }
        else if (dump_screen == "inet_login") {
            ui.edit_focus = d2k::UiEditFocus::InetHandle;
            ui.screen = d2k::AppScreen::InetLogin;
        }
        else if (dump_screen == "inet_lobby" || dump_screen == "quitChat") {
            ui.mp_lobby_chat_input = "Anyone up for 2v2 on 4PLAY1?";
            ui.edit_focus = (dump_screen == "quitChat") ? d2k::UiEditFocus::None : d2k::UiEditFocus::LobbyChat;
            ui.screen = (dump_screen == "quitChat") ? d2k::AppScreen::MpQuitChat : d2k::AppScreen::InetLobby;
        }
        else if (dump_screen == "mp_host" || dump_screen == "CGameSes" || dump_screen == "mp_host8") {
            const bool eight = (dump_screen == "mp_host8");   // 2 humans + 6 AI, 8 colour swatches
            const char* env_map = std::getenv("D2K_DUMP_MAP");
            const std::string lmap = (env_map && env_map[0]) ? std::string(env_map) : (eight ? "6PLAY1" : "4PLAY1");
            mp_session.host_room(d2k::MpTransportMode::Lan, "Sietch Tabr", "PaulAtreides", 0, eight ? 6 : 0, lmap,
                                 eight ? 8 : 4, "", 0);
            d2k::LockstepSession cli_tmp;
            cli_tmp.join_direct_ip("127.0.0.1:" + std::to_string(mp_session.bound_port()), "BaronHark", 1, 1);
            for (int k = 0; k < 12; ++k) {
                SDL_Delay(2);
                mp_session.pump_network(100 + k * 25);
                cli_tmp.pump_network(110 + k * 25);
            }
            mp_session.host_set_match_options(lmap, 3, 7, 7000, eight ? 6 : 2, true, 1, eight ? 8 : 0);
            for (int k = 0; k < 8; ++k) {
                SDL_Delay(2);
                cli_tmp.pump_network(450 + k * 25);
                mp_session.pump_network(460 + k * 25);
            }
            cli_tmp.client_toggle_accept();
            for (int k = 0; k < 8; ++k) {
                SDL_Delay(2);
                mp_session.pump_network(700 + k * 25);
                cli_tmp.pump_network(710 + k * 25);
            }
            mp_session.send_lobby_chat("Welcome! Map preview & color lock ready.");
            if (dump_screen == "mp_host") {   // start positions / teams example
                mp_session.host_set_start(0, false, 0);
                mp_session.host_set_team(0, false, 1);
                mp_session.host_set_team(1, false, 1);
                if (env_map && env_map[0]) {
                    mp_session.host_set_start(1, false, 1);  // teammate on Team A
                }
                mp_session.host_set_start(0, true, 3);
                mp_session.host_set_team(0, true, 2);
                mp_session.host_set_team(1, true, 2);
                mp_session.send_lobby_chat("Long lines wrap inside the narrower chat box, so nothing is cut off at the edge.");
                ui.mp_lobby_chat_input = "typing past the end keeps the caret in view";
            }
            ui.edit_focus = d2k::UiEditFocus::LobbyChat;
            ui.screen = d2k::AppScreen::MpHostSetup;
            ui.render(menu_fb, gd, font_small, font_large, 320, 200, false, false);
            if (!menu_fb.save_ppm(dump_ppm)) return 1;
            if (dump_screen == "mp_host") {   // also the 3x HD lobby (map preview redrawn at HD)
                ui.compose_menu_hd(menu_fb, menu_hd_fb, 3, gd, 320, 200);
                menu_hd_fb.save_ppm(dump_ppm + ".hd.ppm");
            }
            return 0;
        }
        else if (dump_screen == "mp_client" || dump_screen == "ClientMP") {
            d2k::LockstepSession host_tmp;
            host_tmp.host_room(d2k::MpTransportMode::Lan, "Sietch Tabr", "BaronHark", 1, 1, "4PLAY1", 4, "", 0);
            host_tmp.host_set_match_options("4PLAY1", 3, 7, 7000, 1, true, 1);
            mp_session.join_direct_ip("127.0.0.1:" + std::to_string(host_tmp.bound_port()), "OrdosExec", 2, 2);
            for (int k = 0; k < 12; ++k) {
                SDL_Delay(2);
                host_tmp.pump_network(100 + k * 25);
                mp_session.pump_network(110 + k * 25);
            }
            mp_session.client_toggle_accept();
            host_tmp.send_lobby_chat("Ready when you are!");
            for (int k = 0; k < 8; ++k) {
                SDL_Delay(2);
                host_tmp.pump_network(450 + k * 25);
                mp_session.pump_network(460 + k * 25);
            }
            ui.selected_house = 2;
            ui.skirmish_colour = 2;
            ui.screen = d2k::AppScreen::MpClientSetup;
            ui.render(menu_fb, gd, font_small, font_large, 320, 200, false, false);
            if (!menu_fb.save_ppm(dump_ppm)) return 1;
            return 0;
        }
        else if (dump_screen == "ingame_mp") {
            ui.screen = d2k::AppScreen::OptionsOverlay;
            ui.in_game_overlay = true;
            ui.in_game_is_multiplayer = true;
        }
        else if (dump_screen == "waiting") {
            ui.screen = d2k::AppScreen::MpWaiting;
            ui.in_game_overlay = true;
            ui.in_game_is_multiplayer = true;
        }
        else if (dump_screen == "netError") {
            ui.mp_net_error_msg = "";
            ui.screen = d2k::AppScreen::MpNetError;
            ui.in_game_overlay = false;
        }
        else if (dump_screen == "mp_score" || dump_screen == "score_1") {
            d2k::ScoreSummary ssum{};
            ssum.victory = true;
            ssum.is_skirmish = true;
            ssum.is_multiplayer = true;
            ssum.duration_seconds = 742;
            ssum.side_rows[0] = {true, false, 0, 0, "PaulAtreides", 42, 9,  1, 14, 11200, 0};
            ssum.side_rows[1] = {true, false, 2, 2, "OrdosExec",    28, 16, 4, 8,  8650,  1};
            ssum.side_rows[2] = {true, false, 1, 1, "BaronHark",    19, 25, 7, 5,  6400,  2};
            ssum.side_rows[3] = {true, true,  1, 5, "Computer",     11, 31, 9, 2,  4100,  3};
            ui.begin_score_screen(ssum);
            ui.screen = d2k::AppScreen::ScoreScreen;
        }
        else if (dump_screen == "options2_mp") {
            ui.screen = d2k::AppScreen::MpGameSettings;
            ui.in_game_overlay = true;
            ui.in_game_is_multiplayer = true;
        }
        else if (dump_screen == "abort_mp") {
            ui.screen = d2k::AppScreen::MpAbortConfirm;
            ui.in_game_overlay = true;
            ui.in_game_is_multiplayer = true;
        }
        else if (dump_screen == "oosync") {
            ui.screen = d2k::AppScreen::MpOutOfSync;
            ui.in_game_overlay = true;
            ui.in_game_is_multiplayer = true;
        }
        else if (dump_screen == "loading") {
            ui.render_loading_screen(menu_fb, gd, font_small);
            if (!menu_fb.save_ppm(dump_ppm)) return 1;
            std::printf("Saved native 640x400 loading frame to %s\n", dump_ppm.c_str());
            return 0;
        }

        if (ui.screen == d2k::AppScreen::OptionsOverlay || ui.in_game_overlay) {
            d2k::RenderInput rin;
            rin.cam_x = cam_x;
            rin.cam_y = cam_y;
            rin.mouse_x = hud.view_w / 2;
            rin.mouse_y = hud.view_y0 + hud.view_h / 2;
            d2k::render_world(fb, gd, hd_uibb, hud, font_small, font_large, world, rin);
        if (world.outcome != d2k::MissionOutcome::Playing) {
            ui.render_win_lose_box(fb, gd, font_small, world.outcome == d2k::MissionOutcome::Victory);
        }
            ui.render(fb, gd, font_small, font_large, hud.screen_w / 2, hud.screen_h / 2, false, false);
        } else {
            if (explicit_res && res_w >= 1280 && res_h >= 800) {
                const int mscale = std::clamp(res_h / 400, 2, 4);
                ui.render(menu_fb, gd, font_small, font_large, 320, 200, false, false, nullptr, false);
                ui.compose_menu_hd(menu_fb, menu_hd_fb, mscale, gd, 320, 200);
                if (!menu_hd_fb.save_ppm(dump_ppm)) {
                    std::fprintf(stderr, "Failed to save %s\n", dump_ppm.c_str());
                    return 1;
                }
                std::printf("Saved %dx%d (%dx integer HiDPI) menu frame (%s) to %s\n",
                            menu_hd_fb.width(), menu_hd_fb.height(), mscale, dump_screen.c_str(), dump_ppm.c_str());
                return 0;
            }
            ui.render(menu_fb, gd, font_small, font_large, 320, 200, false, false);
            if (!menu_fb.save_ppm(dump_ppm)) {
                std::fprintf(stderr, "Failed to save %s\n", dump_ppm.c_str());
                return 1;
            }
            std::printf("Saved native 640x400 menu frame (%s) to %s\n", dump_screen.c_str(), dump_ppm.c_str());
            return 0;
        }
    } else {
        const uint8_t dps = world.player_side();
        if (demo_placement && !world.buildable_buildings.empty()) {
            // Demo concrete slab + active Wind Trap build-up animation right beside ConYard
            for (int ty = 0; ty < world.mission.height; ++ty) {
                bool done_c = false;
                for (int tx = 0; tx < world.mission.width; ++tx) {
                    if (world.can_place_building(dps, 6, tx, ty, gd)) {  // 2x2 concrete
                        world.place_building(dps, 6, tx, ty, gd, nullptr);
                        done_c = true;
                        break;
                    }
                }
                if (done_c) break;
            }
            for (int ty = 0; ty < world.mission.height; ++ty) {
                bool done_b = false;
                for (int tx = 0; tx < world.mission.width; ++tx) {
                    if (world.can_place_building(dps, 10, tx, ty, gd)) {  // Wind Trap
                        world.place_building(dps, 10, tx, ty, gd, nullptr);
                        done_b = true;
                        break;
                    }
                }
                if (done_b) break;
            }
            for (int t = 0; t < 18; ++t) world.step(gd, nullptr);  // mid build-up anim1
        }
        for (int t = 0; t < sim_ticks; ++t) world.step(gd, nullptr);
        int sel_u = 0;
        for (auto& u : world.mission.units) {
            if (u.alive && u.side == dps && sel_u < 2) { u.selected = true; u.control_group = 1; ++sel_u; }
        }
        d2k::RenderInput rin;
        rin.cam_x = cam_x;
        rin.cam_y = cam_y;
        rin.mouse_x = hud.view_w / 2;
        rin.mouse_y = hud.view_y0 + hud.view_h / 2;
        d2k::render_world(fb, gd, hd_uibb, hud, font_small, font_large, world, rin);
        if (world.outcome != d2k::MissionOutcome::Playing) {
            ui.render_win_lose_box(fb, gd, font_small, world.outcome == d2k::MissionOutcome::Victory);
        }
    }
    if (!fb.save_ppm(dump_ppm)) {
        std::fprintf(stderr, "Failed to save %s\n", dump_ppm.c_str());
        return 1;
    }
    std::printf("Saved headless HD frame (%s %dx%d) to %s\n",
                dump_screen.empty() ? mission_code.c_str() : dump_screen.c_str(),
                hud.screen_w, hud.screen_h, dump_ppm.c_str());
    return 0;
}

}  // namespace d2k::app
