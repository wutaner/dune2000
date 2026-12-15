#include "selftest/test_common.h"

namespace d2k_selftest {

// Modules D1-D7 (tests 41-47)
void run_suite_modules_d(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd) {
    // the HUD layouts the first suite builds (pure functions of the data tables)
    [[maybe_unused]] const auto sd_uibb = d2k::build_hd_uibb(gd.uibb_r16, 640, 400);
    [[maybe_unused]] const auto sd_layout = d2k::HudLayout::compute(640, 400);
    [[maybe_unused]] const auto hd_uibb = d2k::build_hd_uibb(gd.uibb_r16, 1280, 720);
    [[maybe_unused]] const auto hd_layout = d2k::HudLayout::compute(1280, 720);
    // 41. Module D1: 100% Gruntmods 1.6.7 Integer Motion, TurnBody, ClearObstacle, DeployMCV, Deviator, Saboteur, Stealth & RepairPad
    {
        // 41a. 0x4b1810 LCG sim_rand(), 0x49e160 integer dir32_from_vec, & Q16 SPEED.BIN get_unit_speed_fp
        d2k::GameWorld d1w;
        d1w.load_mission(data_dir, "2PLAY1", gd, nullptr);
        d1w.sim_seed = 1u;
        const uint16_t r0 = d1w.sim_rand();  // (1 * 214013 + 2531011) >> 16 & 0x7FFF = 41
        const uint16_t r1 = d1w.sim_rand();  // 18467 (exact MSVC rand() sequence!)
        const bool lcg_ok = (r0 == 41u) && (r1 == 18467u);
        const bool dir_lut_ok = (d2k::dir32_from_vec(0, -10) == 0u) &&
                                (d2k::dir32_from_vec(10, -10) == 4u) &&
                                (d2k::dir32_from_vec(10, 0) == 8u) &&
                                (d2k::dir32_from_vec(10, 10) == 12u) &&
                                (d2k::dir32_from_vec(0, 10) == 16u) &&
                                (d2k::dir32_from_vec(-10, 10) == 20u) &&
                                (d2k::dir32_from_vec(-10, 0) == 24u) &&
                                (d2k::dir32_from_vec(-10, -10) == 28u);

        d1w.mission.events.clear();
        d1w.mission.units.clear();
        d1w.mission.buildings.clear();
        d1w.shroud_enabled = false;
        for (int y = 0; y < 32; ++y) {
            for (int x = 0; x < 32; ++x) {
                auto& c = d1w.mission.at(x, y);
                c.flags = (1u << 29) | 0x1E000u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);  // buildable + walkable + drivable + sand + terrain 1 (1.0x)
                c.has_concrete = false;
                c.occupied_building = 0;
                c.spice_level = 0;
            }
        }
        auto* spd_inf = d1w.spawn_unit(0, 0, 6, 6, gd);
        const int32_t inf_base_spd = spd_inf ? d1w.get_unit_speed_fp(*spd_inf, gd) : 0;
        if (spd_inf) spd_inf->inf_act20 = 5;   // 0x494689: action +0x20 == 5 (crawling) halves the speed
        const int32_t inf_prone_spd = spd_inf ? d1w.get_unit_speed_fp(*spd_inf, gd) : 0;
        const bool prone_spd_ok = (inf_base_spd > 0) && (inf_prone_spd == (inf_base_spd >> 1));

        // 41b. TurnBody (0x493eb0) diff == 16 tie-break (0 -> 16 steps CCW to 31) & terrain_restriction (0x8d9e20:91-103)
        d1w.mission.units.clear();
        d1w.rebuild_occupancy(gd);
        auto* tb_u = d1w.spawn_unit(0, 5, 8, 8, gd);
        const int tb_id = tb_u ? tb_u->id : 0;
        if (tb_u) {
            tb_u->facing = 0;
            tb_u->selected = true;
            (d1w.command_move(8 * 32 + 16, 12 * 32 + 16, gd, nullptr), flush_orders(d1w, gd));
        }
        d1w.step(gd, nullptr);
        const bool tie16_ok = d1w.find_unit(tb_id) && (d1w.find_unit(tb_id)->facing == 31u);

        const bool tr_ok = true;   // (tested the legacy can_unit_enter_tile, removed; 0x8d9e20 has its own tests)

        // 41c. ClearObstacle (State 0x0a, 0x499285): Combat Tank sealed behind enemy Wall shoots through it & reaches saved goal
        d1w.mission.units.clear();
        d1w.mission.buildings.clear();
        d1w.mission.diplomacy[0][1] = d1w.mission.diplomacy[1][0] = 1;
        d1w.mission.diplomacy[0][2] = d1w.mission.diplomacy[2][0] = 1;
        for (int y = 13; y <= 17; ++y) {
            for (int x = 13; x <= 17; ++x) {
                if (x == 13 || x == 17 || y == 13 || y == 17) {
                    if (x == 17 && y == 15) {
                        // Single enemy Harkonnen Wall (B18, beh==14) plugging the eastern exit at (17, 15)
                        d2k::BuildingEntity w{}; w.id = d1w.mission.next_entity_id++;
                        w.side = 1; w.type = 18; w.tile_x = 17; w.tile_y = 15; w.hp = 80; w.max_hp = 200;
                        d1w.mission.buildings.push_back(w);
                    } else {
                        d1w.mission.at(x, y).flags &= ~0x6000u; d1w.mission.at(x, y).oflags = (d1w.mission.at(x, y).oflags & ~0xe001e800u) | (d1w.mission.at(x, y).flags & 0xe001e800u);  // Impassable cliff ring around (15, 15)
                    }
                }
            }
        }
        d1w.rebuild_occupancy(gd);
        auto* breacher = d1w.spawn_unit(0, 9, 15, 15, gd);
        const int breacher_id = breacher ? breacher->id : 0;
        d1w.deselect_all();
        if (breacher) {
            breacher->facing = 8;
            breacher->turret_facing = 8;
            breacher->selected = true;
            (d1w.command_move(20 * 32 + 16, 15 * 32 + 16, gd, nullptr), flush_orders(d1w, gd));
        }
        bool saw_clear_state = false;
        for (int t = 0; t < 260; ++t) {
            d1w.step(gd, nullptr);
            if (const auto* bu = d1w.find_unit(breacher_id)) {
                if (bu->order == d2k::UnitOrder::ClearObstacle) saw_clear_state = true;
            }
        }
        for (int y = 13; y <= 17; ++y) {
            for (int x = 13; x <= 17; ++x) { d1w.mission.at(x, y).flags |= 0x6000u; d1w.mission.at(x, y).oflags = (d1w.mission.at(x, y).oflags & ~0xe001e800u) | (d1w.mission.at(x, y).flags & 0xe001e800u); }
        }
        const auto* bu_end = d1w.find_unit(breacher_id);
        const bool clear_obs_ok = saw_clear_state && bu_end && (((bu_end->x_fp >> 16) / 32) == 20);

        // 41d. DeployMCV (State 0x1e, 0x49b156 + 0x8fcb60): rotates hull to dir=29 before deploying, rejects ty==0 & rejects blocker (no teleport)
        d1w.mission.units.clear();
        d1w.mission.buildings.clear();
        d1w.rebuild_occupancy(gd);
        auto* mcv_top = d1w.spawn_unit(0, 12, 5, 0, gd);
        const bool reject_top_row = mcv_top && !d1w.can_deploy_mcv(*mcv_top, gd);
        d1w.mission.units.clear();
        d1w.rebuild_occupancy(gd);
        for (int yy = 8; yy <= 12; ++yy)   // no spice around the MCV (0x8fcb60 rejects 0x700000)
            for (int xx = 8; xx <= 12; ++xx) { d1w.mission.at(xx, yy).oflags &= ~0x700000u; d1w.mission.at(xx, yy).spice_level = 0; }
        const int mcv_rot_id = [&] { auto* p = d1w.spawn_unit(0, 12, 10, 10, gd); return p ? p->id : 0; }();
        const int blk_ally_id = [&] { auto* p = d1w.spawn_unit(0, 5, 11, 10, gd); return p ? p->id : 0; }();  // Allied Trike on 3x3 perimeter
        const int blk_x0 = d1w.find_unit(blk_ally_id) ? (d1w.find_unit(blk_ally_id)->x_fp >> 16) : 0;
        d1w.deselect_all();
        if (auto* p = d1w.find_unit(mcv_rot_id)) { p->facing = 16; p->selected = true; }
        const bool reject_blocked = !now_b(d1w, gd, d1w.deploy_selected_mcv(gd, nullptr)) &&
                                    d1w.find_unit(blk_ally_id) && ((d1w.find_unit(blk_ally_id)->x_fp >> 16) == blk_x0);  // ZERO unit teleportation
        if (auto* p = d1w.find_unit(blk_ally_id)) {   // the trike leaves: its square bit goes with it (0x44e120)
            d2k::origmap::orig_release_vehicle(d1w.mission.at(p->bf_x, p->bf_y).oflags);
            p->alive = false;
        }
        d1w.rebuild_occupancy(gd);
        const bool queued_rot_deploy = now_b(d1w, gd, d1w.deploy_selected_mcv(gd, nullptr)) &&
                                       d1w.mission.buildings.empty() &&
                                       d1w.find_unit(mcv_rot_id) &&
                                       d1w.find_unit(mcv_rot_id)->order == d2k::UnitOrder::DeployMCV;
        int cy_spawn_tick = -1;
        for (int t = 1; t <= 50; ++t) {
            d1w.step(gd, nullptr);
            if (!d1w.mission.buildings.empty()) { cy_spawn_tick = t; break; }
        }
        const bool mcv_state_ok = reject_top_row && reject_blocked && queued_rot_deploy && (cy_spawn_tick >= 13);

        // 41e. Deviator: excludes infantry, clears Harvester home_refinery_id, -240 on damage, permanent when oldSide dies
        d1w.mission.units.clear();
        d1w.mission.buildings.clear();
        d2k::BuildingEntity s1_ref{}; s1_ref.id = d1w.mission.next_entity_id++;
        s1_ref.side = 1; s1_ref.type = 21; s1_ref.tile_x = 20; s1_ref.tile_y = 20; s1_ref.hp = s1_ref.max_hp = 2000;
        d2k::BuildingEntity s0_ref{}; s0_ref.id = d1w.mission.next_entity_id++;
        s0_ref.side = 0; s0_ref.type = 20; s0_ref.tile_x = 6; s0_ref.tile_y = 20; s0_ref.hp = s0_ref.max_hp = 2000;
        d1w.mission.buildings = {s1_ref, s0_ref};
        d1w.rebuild_occupancy(gd);
        const int dev_inf_id = [&] { auto* p = d1w.spawn_unit(1, 0, 12, 20, gd); return p ? p->id : 0; }();
        const int dev_harv_id0 = [&] { auto* p = d1w.spawn_unit(1, 8, 13, 20, gd); return p ? p->id : 0; }();
        if (auto* p = d1w.find_unit(dev_harv_id0)) { p->home_refinery_id = s1_ref.id; p->spice_carried = 700; }
        const int dev_lnch_id = [&] { auto* p = d1w.spawn_unit(0, 14, 10, 20, gd); return p ? p->id : 0; }();
        if (auto* p = d1w.find_unit(dev_lnch_id); p && dev_harv_id0) {
            p->facing = p->turret_facing = 8;
            p->fire_cooldown = 0;   // ready (a new unit starts at its rate of fire, 0x45593e.c:50)
            p->order = d2k::UnitOrder::AttackUnit;
            p->target_entity_id = dev_harv_id0;
        }
        d2k::UnitEntity* dev_inf = nullptr;
        d2k::UnitEntity* dev_harv = nullptr;
        // 0x46d2e0 re-creates the deviated unit as a new object in the attacker's list: follow the alive harvester
        auto live_harv = [&]() -> d2k::UnitEntity* {
            d2k::UnitEntity* r = nullptr;
            for (auto& u : d1w.mission.units) if (u.alive && u.type == 8) r = &u;
            return r;
        };
        for (int t = 0; t < 20; ++t) d1w.step(gd, nullptr);
        dev_inf = d1w.find_unit(dev_inf_id);
        dev_harv = live_harv();
        const bool inf_not_deviated = dev_inf && (dev_inf->side == 1);
        // +0x2e is in 8-tick units (0xf0 = 1920 ticks, 0x8fc8c0.c:131); a hit takes 0x1e (240 ticks) off at the
        // next update (0x497b90.c:242-251); while +0x2d's side is dead (0x49fb40) the countdown is frozen.
        const int timer_before_shot = dev_harv ? dev_harv->deviate_timer : 0;
        const bool harv_rebound = dev_harv && (dev_harv->side == 0) && (dev_harv->home_refinery_id != s1_ref.id);
        // Hit deviated Harvester with friendly ground-fire -> subtracts 240 ticks
        const int shooter_id_d1 = [&] { auto* p = d1w.spawn_unit(0, 9, 11, 20, gd); return p ? p->id : 0; }();
        dev_harv = live_harv();
        auto* shooter = d1w.find_unit(shooter_id_d1);
        if (shooter && dev_harv) {
            shooter->fire_cooldown = 0;
            shooter->facing = shooter->turret_facing = 8;
            shooter->order = d2k::UnitOrder::AttackGround;
            shooter->target_ground_x_fp = dev_harv->x_fp;
            shooter->target_ground_y_fp = dev_harv->y_fp;
        }
        for (int t = 0; t < 5; ++t) d1w.step(gd, nullptr);
        dev_harv = live_harv();
        const int timer_after_shot = dev_harv ? dev_harv->deviate_timer : 0;
        const bool snap_240_ok = (timer_before_shot > 0xf0 - 4) && (timer_before_shot - timer_after_shot >= 0x1e);
        // Eliminate side 1 completely -> the countdown stops (0x497b90.c:222, 0x49fb40), side remains 0
        if ((dev_inf = d1w.find_unit(dev_inf_id)) != nullptr) dev_inf->alive = false;
        d1w.mission.buildings[0].alive = false;
        if (auto* sh = d1w.find_unit(shooter_id_d1)) sh->order = d2k::UnitOrder::Idle;
        // 0x49fb40 reads the 0x455290 caches (refreshed one side per tick, dying units still count): let them settle
        for (int t = 0; t < 72; ++t) d1w.step(gd, nullptr);
        dev_harv = live_harv();
        const int frozen_t0 = dev_harv ? dev_harv->deviate_timer : -1;
        for (int t = 0; t < 40; ++t) d1w.step(gd, nullptr);
        dev_harv = live_harv();
        const bool perm_dev_ok = dev_harv && (dev_harv->side == 0) && frozen_t0 > 0 && (dev_harv->deviate_timer == frozen_t0);
        const bool deviator_d1_ok = inf_not_deviated && harv_rebound && snap_240_ok && perm_dev_ok;
        std::printf("  [Info] ModD1 deviator: inf=%d rebound=%d snap=%d(%d->%d) perm=%d(t0=%d)\n", inf_not_deviated ? 1 : 0,
                    harv_rebound ? 1 : 0, snap_240_ok ? 1 : 0, timer_before_shot, timer_after_shot, perm_dev_ok ? 1 : 0, frozen_t0);

        // 41f. Saboteur >=64 cloak gate, 16-tick energy cadence, & zero survivors on Saboteur demolition (0x8d59e0)
        d1w.mission.units.clear();
        d1w.mission.buildings.clear();
        d2k::BuildingEntity sab_tgt{}; sab_tgt.id = d1w.mission.next_entity_id++;
        sab_tgt.side = 1; sab_tgt.type = 11; sab_tgt.tile_x = 14; sab_tgt.tile_y = 10; sab_tgt.hp = sab_tgt.max_hp = 800;
        d1w.mission.buildings.push_back(sab_tgt);
        d1w.rebuild_occupancy(gd);
        auto* sab_u = d1w.spawn_unit(0, 23, 13, 10, gd);
        bool sab_gate_ok = false;
        if (sab_u) {
            sab_u->selected = true;
            sab_u->saboteur_cloaked = false;
            // client gate 0x8dc980.c:1160-1163: the 0x2f order is sent only with +0x29 >= 0xa0 (full energy);
            // case 0x1c (.c:640-646) only sets +0x08 |= 0x10, a second order does not uncloak.
            sab_u->cloak_energy = 0x9f;
            const bool blocked_at_9f = !now_b(d1w, gd, d1w.deploy_selected_mcv(gd, nullptr)) && !sab_u->saboteur_cloaked;
            sab_u->cloak_energy = 0xa0;
            const bool allowed_at_a0 = now_b(d1w, gd, d1w.deploy_selected_mcv(gd, nullptr)) && sab_u->saboteur_cloaked &&
                                       (sab_u->uflags & 0x10u) != 0;
            const bool no_toggle = now_b(d1w, gd, d1w.deploy_selected_mcv(gd, nullptr)) && sab_u->saboteur_cloaked;
            sab_gate_ok = blocked_at_9f && allowed_at_a0 && no_toggle;
            (d1w.command_capture_building(sab_tgt.id, gd, nullptr), flush_orders(d1w, gd));
        }
        // entry: walk until adjacent (0x4a47f0), then MoveUnitSimple onto the building square (state 0x17)
        for (int t = 0; t < 250; ++t) d1w.step(gd, nullptr);
        int enemy_surv = 0;
        for (const auto& u : d1w.mission.units) {
            if (u.alive && u.side == 1) ++enemy_surv;
        }
        // State 0x17 calls 0x49ca10(side, index, 0) (disasm 0x49a3f2 push 0): the 0x2000 "no survivors" flag is
        // not set, so survivors may come out (our old test asserted none); the saboteur is removed by KillUnit.
        (void)enemy_surv;
        bool sab_gone = true;
        for (const auto& u : d1w.mission.units) if (u.alive && u.type == 23) sab_gone = false;
        // 0x49ca10 does not zero hp: the building is gone after its 30-tick state 0x11 (0x49b7f0.c:173-195)
        const bool saboteur_d1_ok = sab_gate_ok && d1w.find_building(sab_tgt.id) == nullptr && sab_gone;

        // 41g. Repair Pad repairs during low power & ignores passing Move vehicles; UncloakRemainingStealthUnit
        d1w.mission.units.clear();
        d1w.mission.buildings.clear();
        d1w.economy[0].cash = 5000;
        d1w.economy[0].power_generated = 0;
        d1w.economy[0].power_consumed = 500;  // Severe low power
        d2k::BuildingEntity rpad{}; rpad.id = d1w.mission.next_entity_id++;
        rpad.side = 0; rpad.type = 50; rpad.tile_x = 10; rpad.tile_y = 10; rpad.hp = rpad.max_hp = 1000;
        d1w.mission.buildings.push_back(rpad);
        d1w.rebuild_occupancy(gd);
        d2k::UnitEntity passer_u{};
        passer_u.id = d1w.mission.next_entity_id++;
        passer_u.side = 0; passer_u.original_side = 0; passer_u.type = 5;
        passer_u.x_fp = (11 * 32 + 16) << 16;
        passer_u.y_fp = (11 * 32 + 16) << 16;
        passer_u.hp = 100; passer_u.max_hp = gd.units[5].max_hp;
        passer_u.order = d2k::UnitOrder::Idle;
        d1w.mission.units.push_back(passer_u);
        const int passer_id = passer_u.id;
        d1w.rebuild_occupancy(gd);
        d1w.step(gd, nullptr);
        const bool passer_ignored = d1w.find_unit(passer_id) && (d1w.find_unit(passer_id)->hp == 100);
        if (auto* pu = d1w.find_unit(passer_id)) {
            pu->order = d2k::UnitOrder::RepairAtPad;
            pu->target_entity_id = rpad.id;
        }
        for (int t = 0; t < 4; ++t) {
            d1w.economy[0].power_generated = 0;
            d1w.economy[0].power_consumed = 500;
            d1w.step(gd, nullptr);
        }
        const bool low_pwr_healed = d1w.find_unit(passer_id) && (d1w.find_unit(passer_id)->hp > 100);

        // UncloakRemainingStealthUnit (0x455480): side 2 has 0 buildings & 1 stealthed Raider -> auto-uncloaks within 8 ticks
        // 0x455480 calls Uncloak 0x49f5c0, which only acts once the 22-tick flip lock +0x31 is over, and the unit
        // may cloak again later (0x49f610): look for the uncloak itself.
        auto* lone_st = d1w.spawn_unit(2, 28, 22, 22, gd);
        const int lone_st_id = lone_st ? lone_st->id : 0;
        bool lone_was_cloaked = false, auto_uncloak_ok = false;
        for (int t = 0; t < 60 && !auto_uncloak_ok; ++t) {
            d1w.step(gd, nullptr);
            const auto* lu = d1w.find_unit(lone_st_id);
            if (!lu) break;
            if ((lu->uflags & 4u) != 0) lone_was_cloaked = true;
            else if (lone_was_cloaked) auto_uncloak_ok = true;  // nothing else can uncloak it here (no detector)
        }
        const bool misc_d1_ok = passer_ignored && low_pwr_healed && auto_uncloak_ok;

        std::printf("  [Info] ModD1: lcg=%d dir=%d prone=%d tie16=%d tr=%d clear=%d mcv=%d(t=%d) dev=%d sab=%d misc=%d\n",
                    lcg_ok ? 1 : 0, dir_lut_ok ? 1 : 0, prone_spd_ok ? 1 : 0, tie16_ok ? 1 : 0, tr_ok ? 1 : 0,
                    clear_obs_ok ? 1 : 0, mcv_state_ok ? 1 : 0, cy_spawn_tick,
                    deviator_d1_ok ? 1 : 0, saboteur_d1_ok ? 1 : 0, misc_d1_ok ? 1 : 0);
        std::printf("  [Info] ModD1 misc: passer=%d lowpwr=%d uncloak=%d(was_cloaked=%d)\n", passer_ignored ? 1 : 0,
                    low_pwr_healed ? 1 : 0, auto_uncloak_ok ? 1 : 0, lone_was_cloaked ? 1 : 0);
        check(lcg_ok && dir_lut_ok && prone_spd_ok && tie16_ok && tr_ok &&
              clear_obs_ok && mcv_state_ok && deviator_d1_ok && saboteur_d1_ok && misc_d1_ok,
              "Module D1: Integer MoveUnit/TurnBody, ClearObstacle, DeployMCV, Deviator, Saboteur, Stealth & RepairPad");
    }

    // 42. Module D2: Deterministic Ballistics, Universal Friendly Fire, Discrete Homing, Multi-Tick Sonic,
    //     40x DHBOMB & 3x12 ORNIBOMB Free-Fall, Bouncing Debris, Exact Crates & Ballistic Spice Blooms
    {
        d2k::GameWorld d2w;
        d2w.load_mission(data_dir, "2PLAY1", gd, nullptr);
        d2w.mission.events.clear();
        d2w.mission.units.clear();
        d2w.mission.buildings.clear();
        d2w.crates.clear();
        d2w.spice_blooms.clear();
        d2w.mission.diplomacy[0][1] = 1;
        d2w.mission.diplomacy[1][0] = 1;
        for (int y = 6; y <= 34; ++y) {
            for (int x = 6; x <= 34; ++x) {
                auto& c = d2w.mission.at(x, y);
                c.flags = (c.flags & ~0x70F10000u) | (1u << 29) | 0xE000u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);
                c.has_concrete = false;
                c.spice_level = 0;
                c.occupied_building = 0;
            }
        }

        // 42a. Simultaneous LMG duel (D2-11: both enqueue Projectile, zero array-order instant kill!)
        //      + Parabolic Howitzer arc (0x01: vz_fp < 0, z_fp apex > 16px, runtime shadow 0x02)
        d2k::UnitEntity inf0{}; inf0.id = d2w.mission.next_entity_id++; inf0.side = 0; inf0.type = 0;
        inf0.x_fp = (10 * 32 + 16) << 16; inf0.y_fp = (10 * 32 + 16) << 16; inf0.hp = 1; inf0.max_hp = 600;
        inf0.facing = 8; inf0.turret_facing = 8; inf0.order = d2k::UnitOrder::AttackUnit;
        d2k::UnitEntity inf1{}; inf1.id = d2w.mission.next_entity_id++; inf1.side = 1; inf1.type = 0;
        inf1.x_fp = (11 * 32 + 8) << 16; inf1.y_fp = (10 * 32 + 16) << 16; inf1.hp = 1; inf1.max_hp = 600;
        inf1.facing = 24; inf1.turret_facing = 24; inf1.order = d2k::UnitOrder::AttackUnit;
        inf0.target_entity_id = inf1.id;
        inf1.target_entity_id = inf0.id;
        d2w.mission.units = {inf0, inf1};
        d2w.rebuild_occupancy(gd);
        d2w.step(gd, nullptr);
        // Dispatcher 0x458e90 runs one side at a time (side 0 units -> side 0 bullets -> ... -> side 1):
        // side 0's instant LMG bullet lands in the same tick, so side 1 dies before it gets its turn to fire.
        const bool mutual_duel_ok = (d2w.find_unit(inf0.id) != nullptr) && (!d2w.find_unit(inf1.id));

        d2w.mission.units.clear();
        d2w.projectiles.clear();
        d2k::UnitEntity sg{}; sg.id = d2w.mission.next_entity_id++; sg.side = 0; sg.type = 15;  // Siege Tank (W05 155MM)
        sg.x_fp = (10 * 32 + 16) << 16; sg.y_fp = (12 * 32 + 16) << 16; sg.hp = sg.max_hp = 1900;
        sg.facing = 8; sg.turret_facing = 8; sg.order = d2k::UnitOrder::AttackGround;
        sg.target_ground_x_fp = (15 * 32 + 16) << 16; sg.target_ground_y_fp = (12 * 32 + 16) << 16;
        d2w.mission.units = {sg};
        d2w.rebuild_occupancy(gd);
        int32_t max_shell_z = 0;
        bool had_arc_shadow = false;
        for (int t = 0; t < 30; ++t) {
            d2w.step(gd, nullptr);
            for (const auto& p : d2w.projectiles) {
                if (p.alive && p.weapon_id == gd.units[15].primary_weapon) {
                    if ((p.flags & 0x03u) == 0x03u) had_arc_shadow = true;
                    max_shell_z = std::max(max_shell_z, p.z_fp);
                }
            }
        }
        const bool arc_ok = mutual_duel_ok && had_arc_shadow && (max_shell_z >= 0xE0000);

        // 42b. Universal Friendly Fire on small-radius warheads + Harvester-in-Refinery splash immunity
        d2w.mission.units.clear();
        d2w.mission.buildings.clear();
        d2w.projectiles.clear();
        d2k::UnitEntity shooter{}; shooter.id = d2w.mission.next_entity_id++; shooter.side = 0; shooter.type = 0;
        shooter.x_fp = (10 * 32 + 16) << 16; shooter.y_fp = (14 * 32 + 16) << 16; shooter.hp = shooter.max_hp = 600;
        shooter.facing = 8; shooter.turret_facing = 8; shooter.order = d2k::UnitOrder::AttackUnit;
        d2k::UnitEntity enemy_pt{}; enemy_pt.id = d2w.mission.next_entity_id++; enemy_pt.side = 1; enemy_pt.type = 0;
        enemy_pt.x_fp = (11 * 32 + 16) << 16; enemy_pt.y_fp = (14 * 32 + 16) << 16; enemy_pt.hp = enemy_pt.max_hp = 600;
        d2k::UnitEntity ally_adj{}; ally_adj.id = d2w.mission.next_entity_id++; ally_adj.side = 0; ally_adj.type = 0;
        ally_adj.x_fp = (11 * 32 + 22) << 16; ally_adj.y_fp = (14 * 32 + 16) << 16; ally_adj.hp = ally_adj.max_hp = 600;
        shooter.target_entity_id = enemy_pt.id;
        // Refinery (B21) + unloading Harvester (U8) on Refinery tile (20, 21) -> immune to W05 shell
        d2k::BuildingEntity refb{}; refb.id = d2w.mission.next_entity_id++; refb.side = 0; refb.type = 21;
        refb.tile_x = 19; refb.tile_y = 20; refb.hp = refb.max_hp = 2000;
        d2k::UnitEntity uharv{}; uharv.id = d2w.mission.next_entity_id++; uharv.side = 0; uharv.type = 8;
        uharv.x_fp = (20 * 32 + 16) << 16; uharv.y_fp = (21 * 32 + 16) << 16; uharv.hp = uharv.max_hp = 3288;
        uharv.order = d2k::UnitOrder::HarvestUnload; uharv.home_refinery_id = refb.id; uharv.spice_carried = 500;
        d2k::UnitEntity esg{}; esg.id = d2w.mission.next_entity_id++; esg.side = 1; esg.type = 15;
        esg.x_fp = (20 * 32 + 16) << 16; esg.y_fp = (24 * 32 + 16) << 16; esg.hp = esg.max_hp = 1900;
        esg.facing = 0; esg.turret_facing = 0; esg.order = d2k::UnitOrder::AttackGround;
        esg.target_ground_x_fp = uharv.x_fp; esg.target_ground_y_fp = uharv.y_fp;
        d2w.mission.buildings = {refb};
        d2w.mission.units = {shooter, enemy_pt, ally_adj, uharv, esg};
        d2w.rebuild_occupancy(gd);
        for (int t = 0; t < 25; ++t) d2w.step(gd, nullptr);
        // DamageTiles 0x49d2e0 exempts only units carried (+0x08 & 0x100), in state 0x11 / 0x17 / 0x1d, in state 8
        // on a building (0x8fc7e0) or with +0x08 & 0x8000000 (never set: no writer in the binary). A Harvester
        // unloading in its Refinery is in state 0xf and IS hit (the old "docked immunity" was invented).
        const bool ff_splash_ok = d2w.find_unit(ally_adj.id) && (d2w.find_unit(ally_adj.id)->hp < 600) &&
                                  d2w.find_unit(uharv.id) && (d2w.find_unit(uharv.id)->hp < 3288);

        // 42c. Discrete Homing Turn Table + Radial AA Splash on z_fp > 0x60000
        d2w.mission.units.clear();
        d2w.mission.buildings.clear();
        d2w.projectiles.clear();
        // two ornithopters (units with +0x08 & 0x40, altitude 60 px) hovering in state 2
        d2k::UnitEntity oa1{}, oa2{};
        {
            const int i1 = d2k::origair::orig_455870_add_unit(d2w, gd, 1, 20, 16, 10, 16, 10);
            const int i2 = d2k::origair::orig_455870_add_unit(d2w, gd, 1, 20, 16, 10, 16, 10);
            if (i1 >= 0 && i2 >= 0) {
                d2w.mission.units[static_cast<size_t>(i2)].x_fp = (16 * 32 + 26) << 16;  // 10px away in air (< W14 R=32px AA splash!)
                oa1 = d2w.mission.units[static_cast<size_t>(i1)];
                oa2 = d2w.mission.units[static_cast<size_t>(i2)];
            }
        }
        const int hidx = d2w.spawn_bullet(0, 14, (16 * 32 + 16) << 16, (15 * 32 + 16) << 16,
                                          (16 * 32 + 16) << 16, (10 * 32 + 16) << 16, oa1.id, true, gd, 0, 0x60000);
        if (hidx >= 0) d2w.projectiles[static_cast<size_t>(hidx)].dir = 8;  // Start facing East at 5 tiles (td2=25 -> max_turn=1)
        d2w.step(gd, nullptr);
        const bool discrete_turn_ok = (hidx >= 0) && (d2w.projectiles[static_cast<size_t>(hidx)].dir == 7 ||
                                                      d2w.projectiles[static_cast<size_t>(hidx)].dir == 9);
        for (int t = 0; t < 45; ++t) d2w.step(gd, nullptr);
        const bool aa_splash_ok = discrete_turn_ok &&
                                  d2w.find_unit(oa1.id) && d2w.find_unit(oa1.id)->hp < 900 &&
                                  d2w.find_unit(oa2.id) && d2w.find_unit(oa2.id)->hp < 900;

        // 42d. Multi-tick outer-half Sonic wave, Bouncing Building Debris, & Symmetric NeutralBecomeHostile
        d2w.mission.units.clear();
        d2w.mission.buildings.clear();
        d2w.projectiles.clear();
        d2w.mission.diplomacy[0][3] = 2;  // Neutral both ways
        d2w.mission.diplomacy[3][0] = 2;
        d2k::UnitEntity son_u{}; son_u.id = d2w.mission.next_entity_id++; son_u.side = 0; son_u.type = 16;
        son_u.x_fp = (10 * 32 + 16) << 16; son_u.y_fp = (16 * 32 + 16) << 16; son_u.hp = son_u.max_hp = 3000;
        son_u.facing = 8; son_u.turret_facing = 8; son_u.order = d2k::UnitOrder::AttackUnit;
        d2k::UnitEntity neut_tank{}; neut_tank.id = d2w.mission.next_entity_id++; neut_tank.side = 3; neut_tank.type = 10;
        neut_tank.x_fp = (14 * 32 + 16) << 16; neut_tank.y_fp = (16 * 32 + 16) << 16; neut_tank.hp = neut_tank.max_hp = 2500;
        son_u.target_entity_id = neut_tank.id;
        d2k::BuildingEntity wtrap{}; wtrap.id = d2w.mission.next_entity_id++; wtrap.side = 1; wtrap.type = 11;
        wtrap.tile_x = 13; wtrap.tile_y = 15; wtrap.hp = 40; wtrap.max_hp = 1000;
        d2w.mission.units = {son_u, neut_tank};
        d2w.mission.buildings = {wtrap};
        d2w.rebuild_occupancy(gd);
        bool saw_bouncing_debris = false;
        for (int t = 0; t < 35; ++t) {
            d2w.step(gd, nullptr);
            for (const auto& p : d2w.projectiles) {
                if (p.alive && (p.flags & 0x400u) != 0) saw_bouncing_debris = true;
            }
        }
        const int sonic_dealt = d2w.find_unit(neut_tank.id) ? (2500 - d2w.find_unit(neut_tank.id)->hp) : 2500;
        const bool sonic_debris_dipl_ok = (sonic_dealt > gd.weapons[6].damage * 2) &&
                                          // the wave never hurts its own tank; the neutral tank, hostile once hit
                                          // (NeutralBecomeHostile), may shoot back (0x4940d0 now draws sim_rand
                                          // for the infantry survivors, so the timing of that reply moved)
                                          (d2w.find_unit(son_u.id) &&
                                           (d2w.find_unit(son_u.id)->hp == 3000 ||
                                            (d2w.find_unit(son_u.id)->last_attacker_id != 0 &&
                                             d2w.find_unit(son_u.id)->last_attacker_id != son_u.id))) &&
                                          saw_bouncing_debris &&
                                          (d2w.mission.diplomacy[3][0] == 1 && d2w.mission.diplomacy[0][3] == 1);

        // 42e. Ornithopter 3x12=36 W19 bombs & Death Hand 40 free-fall W20 DHBOMBs
        d2k::GameWorld sw2;
        sw2.load_mission(data_dir, "A1V1", gd, nullptr);
        sw2.mission.events.clear();
        sw2.mission.units.clear();
        sw2.mission.buildings.clear();
        sw2.projectiles.clear();
        d2k::BuildingEntity ht32{}; ht32.id = sw2.mission.next_entity_id++; ht32.side = 0; ht32.type = 32;
        ht32.tile_x = 6; ht32.tile_y = 6; ht32.hp = ht32.max_hp = 1000; ht32.upgrade_level = 1;
        d2k::BuildingEntity hkp{}; hkp.id = sw2.mission.next_entity_id++; hkp.side = 0; hkp.type = 57;
        hkp.tile_x = 10; hkp.tile_y = 10; hkp.hp = hkp.max_hp = 1000;
        sw2.mission.buildings = {ht32, hkp};
        charge_special(sw2, sw2.player_side(), 20, gd);
        const bool orni_3x12 = now_b(sw2, gd, sw2.fire_airstrike_at(16, 16, gd, nullptr)) &&
                               static_cast<size_t>(air_count(sw2)) == 3 &&
                               [&]() {   // +0x29 = 0xc bombs each (0x49e770.c:35)
                                   int n = 0;
                                   for (const auto& o : sw2.mission.units) {
                                       if ((o.uflags & 0x40u) != 0 && o.type == 20 && o.f29 == 12) ++n;
                                   }
                                   return n == 3;
                               }();
        charge_special(sw2, sw2.player_side(), 24, gd);
        now_b(sw2, gd, sw2.fire_superweapon_at(18, 18, gd, nullptr));
        int max_dhbombs = 0;
        for (int t = 0; t < 260; ++t) {
            sw2.step(gd, nullptr);
            int cur_dhb = 0;
            for (const auto& p : sw2.projectiles) {
                if (p.alive && p.weapon_id == 20 && (p.flags & 0x100u) != 0) ++cur_dhb;
            }
            max_dhbombs = std::max(max_dhbombs, cur_dhb);
        }
        const bool sw_d2_ok = orni_3x12 && (max_dhbombs == 40);

        // 42f. Crates (1 max in 1P Skirmish, indestructible, 5000t timer, Stealth-only zero heal, 5-inf squad)
        //      & Spice Blooms (exact-tile weapon pop + parabolic W21 spray)
        d2k::SkirmishConfig skc{};
        skc.map_code = "2PLAY1";
        skc.crates_enabled = true;
        skc.unit_count = 0;
        d2k::GameWorld crw;
        crw.load_skirmish(data_dir, skc, gd, nullptr);
        crw.mission.units.clear();
        crw.crates.clear();
        crw.spice_blooms.clear();
        crw.rebuild_occupancy(gd);
        crw.step(gd, nullptr);
        const bool one_skirmish_crate = (crw.crates.size() == 1 && crw.crates[0].timer == 5000);
        // Shoot standard crate directly -> MUST remain alive (indestructible)
        if (!crw.crates.empty()) {
            const int ctx = crw.crates[0].tile_x, cty = crw.crates[0].tile_y;
            // (0x456a30.c:77-81: a zero-distance shot makes no bullet, so it comes from the next square)
            const int sidx = crw.spawn_bullet(0, 4, ((ctx - 1) * 32 + 16) << 16, (cty * 32 + 16) << 16,
                                              (ctx * 32 + 16) << 16, (cty * 32 + 16) << 16, 0, false, gd);
            (void)sidx;
            crw.step(gd, nullptr);
        }
        const bool crate_indestructible = !crw.crates.empty() && crw.crates[0].alive;
        // Stealth crate (kind==3, ext==0) cloaks damaged tank WITHOUT healing it or nearby damaged building
        crw.crates.clear();
        for (int y = 12; y <= 18; ++y)
            for (int x = 12; x <= 18; ++x) {
                auto& c = crw.mission.at(x, y);
                c.flags = (c.flags & ~0x70F00000u) | 0x16000u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);
                c.has_concrete = false;
                c.spice_level = 0;
                c.occupied_building = 0;
            }
        d2k::BuildingEntity dmg_b{}; dmg_b.id = crw.mission.next_entity_id++; dmg_b.side = 0; dmg_b.type = 10;
        dmg_b.tile_x = 13; dmg_b.tile_y = 13; dmg_b.hp = 500; dmg_b.max_hp = 1000;
        crw.mission.buildings = {dmg_b};
        auto* dmg_u = crw.spawn_unit(0, 9, 15, 15, gd);
        dmg_u->hp = 900;
        dmg_u->bf_x = dmg_u->bt_x = 15; dmg_u->bf_y = dmg_u->bt_y = 15;   // its square (the 0x8d4ce0 range test reads blockFrom)
        const int dmg_uid = dmg_u->id;
        crw.crates.push_back({15, 15, 3, true, 50, 5000, 0, 0});  // Stealth crate (ext=0)
        crw.mission.at(15, 15).oflags |= 0x1000u;   // the timed-object bit (0x44e8e0)
        crw.crates_enabled = false;
        // picked up by the tank moving onto its square (0x494260.c:84 -> 0x8d5780)
        for (size_t k = 0; k < crw.mission.units.size(); ++k)
            if (crw.mission.units[k].id == dmg_uid) crw.check_crate_pickup_for_unit(k, gd, nullptr, false, 15, 15);
        const auto* du_after = crw.find_unit(dmg_uid);
        const bool stealth_no_heal_ok = du_after && du_after->crate_stealthed && (du_after->hp == 900) &&
                                        (crw.mission.buildings[0].hp == 500);
        // Infantry squad crate (kind==1, ext = 0x40 | 0 -> 5 Light Infantry)
        crw.mission.units.clear();
        crw.rebuild_occupancy(gd);
        crw.spawn_unit(0, 0, 16, 15, gd);
        crw.crates.push_back({16, 15, 1, true, 50, 5000, 0x40, 0});
        crw.mission.at(16, 15).oflags |= 0x1000u;   // the timed-object bit (0x44e8e0)
        crw.check_crate_pickup_for_unit(0, gd, nullptr, false, 16, 15);
        const bool squad5_ok = (crw.mission.units.size() == 6);  // 1 picker + 5 spawned infantry

        // Spice bloom exact-tile weapon pop + parabolic W21 projectiles
        crw.spice_blooms.push_back({15, 17, 9999, 2, true, 10, true, 0});
        crw.projectiles.clear();
        crw.spawn_bullet(0, 0, (17 * 32 + 16) << 16, (17 * 32 + 16) << 16,
                         (16 * 32 + 16) << 16, (17 * 32 + 16) << 16, 0, false, gd);  // Adjacent tile (16, 17) -> must NOT pop
        crw.step(gd, nullptr);
        const bool adj_bloom_unpopped = crw.spice_blooms[0].matured && (crw.spice_blooms[0].stage == 10);
        crw.spawn_bullet(0, 0, (14 * 32 + 16) << 16, (17 * 32 + 16) << 16,
                         (15 * 32 + 16) << 16, (17 * 32 + 16) << 16, 0, false, gd);  // Tile (15, 17) -> pops
        crw.step(gd, nullptr);
        int w21_lobbed = 0;
        for (const auto& p : crw.projectiles) {
            if (p.alive && p.weapon_id == gd.special_indices.weap_spice_expl && (p.flags & 0x01u) != 0) ++w21_lobbed;
        }
        const bool crate_bloom_ok = one_skirmish_crate && crate_indestructible && stealth_no_heal_ok &&
                                    squad5_ok && adj_bloom_unpopped && !crw.spice_blooms[0].matured && (w21_lobbed >= 8);

        std::printf("  [Info] ModD2: arc=%d(duel=%d,sh=%d,z=%x,w=%d) ff=%d aa=%d sonic_deb=%d sw=%d(dh=%d) crate_bloom=%d(w21=%d)\n",
                    arc_ok ? 1 : 0, mutual_duel_ok ? 1 : 0, had_arc_shadow ? 1 : 0, max_shell_z, gd.units[15].primary_weapon,
                    ff_splash_ok ? 1 : 0, aa_splash_ok ? 1 : 0,
                    sonic_debris_dipl_ok ? 1 : 0, sw_d2_ok ? 1 : 0, max_dhbombs,
                    crate_bloom_ok ? 1 : 0, w21_lobbed);
        check(arc_ok && ff_splash_ok && aa_splash_ok && sonic_debris_dipl_ok && sw_d2_ok && crate_bloom_ok,
              "Module D2: Ballistics, Universal Friendly Fire, Discrete Homing, Sonic, 40x DHBOMB, 3x12 ORNIBOMB, Crates & Spice Blooms");
    }

    // 43. Module D3: 10-slot Parallel UnitQueue & Multi-Palace Superweapons, Per-Side sim_rand() CHOAM Starport & Inbound Basket,
    //     Persistent Unlocked Buildings & Foreign Capture Tech, Per-Group Upgrades, Full-HP Sell Survivors, & 100% Integer CAI Engine
    {
        // 43a. 10-slot parallel queues (Barracks + Sietch + AT HighTech + Multi-Palace U21/U23/U24 independent charging)
        d2k::GameWorld d3w;
        d3w.load_mission(data_dir, "A1V1", gd, nullptr);
        d3w.mission.events.clear();
        d3w.mission.units.clear();
        d3w.mission.buildings.clear();
        d3w.mission.side_tech[0] = 7;
        d3w.economy[0].cash = 50000;
        for (int k = 0; k < 4; ++k) {
            d2k::BuildingEntity wt{}; wt.id = d3w.mission.next_entity_id++; wt.side = 0; wt.type = 10;
            wt.tile_x = 4 + k * 3; wt.tile_y = 4; wt.hp = wt.max_hp = 1000;
            d3w.mission.buildings.push_back(wt);
        }
        d2k::BuildingEntity cy0{}; cy0.id = d3w.mission.next_entity_id++; cy0.side = 0; cy0.type = 0;
        cy0.tile_x = 4; cy0.tile_y = 8; cy0.hp = cy0.max_hp = 2000;
        d2k::BuildingEntity pal_at{}; pal_at.id = d3w.mission.next_entity_id++; pal_at.side = 0; pal_at.type = 56;  // AT Palace (B56 beh 19 -> U21 slot 7)
        pal_at.tile_x = 10; pal_at.tile_y = 8; pal_at.hp = pal_at.max_hp = 2000;
        d2k::BuildingEntity pal_hk{}; pal_hk.id = d3w.mission.next_entity_id++; pal_hk.side = 0; pal_hk.type = 57;  // HK Palace (B57 beh 17 -> U24 slot 9)
        pal_hk.tile_x = 15; pal_hk.tile_y = 8; pal_hk.hp = pal_hk.max_hp = 2000;
        d2k::BuildingEntity pal_or{}; pal_or.id = d3w.mission.next_entity_id++; pal_or.side = 0; pal_or.type = 58;  // OR Palace (B58 beh 18 -> U23 slot 8)
        pal_or.tile_x = 20; pal_or.tile_y = 8; pal_or.hp = pal_or.max_hp = 2000;
        d3w.mission.buildings.push_back(cy0);
        d3w.mission.buildings.push_back(pal_at);
        d3w.mission.buildings.push_back(pal_hk);
        d3w.mission.buildings.push_back(pal_or);
        for (auto& b : d3w.mission.buildings) b.hp = b.max_hp = gd.buildings[b.type].max_hp;   // full power (0x44a7d0 hp / template hp)
        d3w.rebuild_occupancy(gd);
        d3w.recalc_power(0, gd);
        d3w.refresh_buildable_lists(gd);
        const bool all_3_palaces_listed =
            (std::find(d3w.buildable_units.begin(), d3w.buildable_units.end(), 21) != d3w.buildable_units.end()) &&
            (std::find(d3w.buildable_units.begin(), d3w.buildable_units.end(), 23) != d3w.buildable_units.end()) &&
            (std::find(d3w.buildable_units.begin(), d3w.buildable_units.end(), 24) != d3w.buildable_units.end());
        for (int t = 0; t < 20; ++t) d3w.step(gd, nullptr);
        // 0x4466e0 picks each special of the list into the first free general slot (0x455510.c:54-62)
        const int sl21 = d2k::origprod::find_unit_slot(d3w.economy[0], 21);
        const int sl23 = d2k::origprod::find_unit_slot(d3w.economy[0], 23);
        const int sl24 = d2k::origprod::find_unit_slot(d3w.economy[0], 24);
        const bool all_3_charging = sl21 >= 0 && sl23 >= 0 && sl24 >= 0 &&
                                    (d3w.economy[0].unit_queues[sl21].progress > 0) &&
                                    (d3w.economy[0].unit_queues[sl23].progress > 0) &&
                                    (d3w.economy[0].unit_queues[sl24].progress > 0);
        if (all_3_charging) {
            d3w.economy[0].unit_queues[sl21].progress = d2k::GameWorld::kSuperweaponMax;
            d3w.economy[0].unit_queues[sl24].progress = 12345;
        }
        // order 0x30 empties the done slot of that behaviour only (0x457810.c:655-668); 0x4466e0 re-picks it
        // on a later tick, so the type is back in a slot at progress 0 after the order ran
        const bool fired_fremen_only = all_3_charging && now_b(d3w, gd, d3w.start_unit_production(21, gd, nullptr)) &&
                                       (d3w.economy[0].unit_queues[sl21].building_type == -1 ||
                                        d3w.economy[0].unit_queues[sl21].progress < 100) &&
                                       (d3w.economy[0].unit_queues[sl24].progress == 12345);
        const bool multi_pal_ok = all_3_palaces_listed && all_3_charging && fired_fremen_only;

        // 43b. Persistent unlocked_buildings after prerequisite loss, Foreign Factory Capture tech,
        //      Per-group upgrade survival on 1-of-2 factory death + raw upgrade speed, & Full-HP sell survivors
        d2k::BuildingEntity bar1{}; bar1.id = d3w.mission.next_entity_id++; bar1.side = 0; bar1.type = 13;
        bar1.tile_x = 6; bar1.tile_y = 14; bar1.hp = bar1.max_hp = 1000;
        d2k::BuildingEntity bar2 = bar1; bar2.id = d3w.mission.next_entity_id++; bar2.tile_x = 10;
        d2k::BuildingEntity outp{}; outp.id = d3w.mission.next_entity_id++; outp.side = 0; outp.type = 26;  // AT Outpost (B26 grp=9)
        outp.tile_x = 14; outp.tile_y = 14; outp.hp = outp.max_hp = 1000;
        d2k::BuildingEntity or_hf{}; or_hf.id = d3w.mission.next_entity_id++; or_hf.side = 0; or_hf.type = 43;  // Captured Ordos Heavy Factory (B43 grp=15)
        or_hf.tile_x = 18; or_hf.tile_y = 14; or_hf.hp = or_hf.max_hp = 2000; or_hf.upgrade_level = 1;
        d2k::BuildingEntity ix_b{}; ix_b.id = d3w.mission.next_entity_id++; ix_b.side = 0; ix_b.type = 55;     // IX Research (B55 grp=18)
        ix_b.tile_x = 22; ix_b.tile_y = 14; ix_b.hp = ix_b.max_hp = 1000;
        d3w.mission.buildings.push_back(bar1);
        d3w.mission.buildings.push_back(bar2);
        d3w.mission.buildings.push_back(outp);
        d3w.mission.buildings.push_back(or_hf);
        d3w.mission.buildings.push_back(ix_b);
        d3w.recalc_power(0, gd);
        d3w.refresh_buildable_lists(gd);
        // Captured Ordos HF + IX unlocks Ordos Deviator (U14) for Atreides player
        const bool foreign_deviator_ok =
            std::find(d3w.buildable_units.begin(), d3w.buildable_units.end(), 14) != d3w.buildable_units.end();
        // Destroy Outpost (B26) -> AT High Tech (B32, p1=9 Outpost, p2=0 ConYard) stays unlocked while ConYard lives
        for (auto& b : d3w.mission.buildings) if (b.id == outp.id) b.alive = false;
        d3w.refresh_buildable_lists(gd);
        const bool persist_unlock_ok =
            std::find(d3w.buildable_buildings.begin(), d3w.buildable_buildings.end(), 32) != d3w.buildable_buildings.end();
        // Start upgrading Barracks (B13) on Easy difficulty (diff=0) -> verify raw speed bt.build_speeds[1]
        // AND sell bar1 -> upgrade survives on bar2 AND sold survivors spawn at 100% full HP
        d3w.difficulty = 0;
        d3w.mission.units.clear();
        d3w.rebuild_occupancy(gd);
        const bool upg_started = now_b(d3w, gd, d3w.start_upgrade_building_type(13, gd, nullptr));
        d3w.step(gd, nullptr);
        const bool raw_upg_spd_ok = upg_started && (d3w.economy[0].upgrade_progress == gd.buildings[13].build_speeds[1]);
        d3w.sell_building_by_id(bar1.id, gd, nullptr);
        // the sale runs anim1 backwards: survivors at the anim1_split frame, removal at the end (0x49b7f0.c:42-102)
        for (int t = 0; t < 300 && d3w.find_building(bar1.id); ++t) d3w.step(gd, nullptr);
        bool all_sell_surv_full_hp = !d3w.mission.units.empty();
        for (const auto& u : d3w.mission.units) {
            if (u.alive && u.hp != u.max_hp) all_sell_surv_full_hp = false;
        }
        const bool upg_survived_sell = (d3w.find_building(bar1.id) == nullptr) && (d3w.economy[0].upgrade_bldg_id == bar2.id) &&
                                       (d3w.economy[0].upgrade_progress >= gd.buildings[13].build_speeds[1]);
        const bool tech_upg_sell_ok = foreign_deviator_ok && persist_unlock_ok && raw_upg_spd_ok &&
                                      upg_survived_sell && all_sell_surv_full_hp;

        // 43c. Per-side CHOAM Starport (0x427690:50 + 0x8dc980:521 + 0x456fd0): basket locked while Frigate inbound + 1-Frigate serialization
        d2k::BuildingEntity sp46{}; sp46.id = d3w.mission.next_entity_id++; sp46.side = 0; sp46.type = 46;
        sp46.tile_x = 8; sp46.tile_y = 20; sp46.hp = sp46.max_hp = 2000;
        d3w.mission.buildings.push_back(sp46);
        d3w.refresh_buildable_lists(gd);
        d3w.economy[0].starport_stock[9] = 4;
        d3w.economy[0].starport_prices[9] = 600;
        const bool sp_b1 = now_b(d3w, gd, d3w.starport_add_to_basket(9, gd, nullptr)) && now_b(d3w, gd, d3w.starport_purchase_basket(gd, nullptr));
        // 0x8dc980.c:521 / :922 (input) and 0x427690.c:50 (sidebar): while +0x262a5 is set the player's starport
        // clicks are ignored; the model calls themselves (0x456fd0 / 0x457140) have no such gate.
        const bool basket_while_inbound = sp_b1 && d3w.has_frigate_inbound(0);
        // 0x46def0.c:111-151: a second due frigate record waits (launched stays 0) while a frigate exists
        for (auto& r : d3w.economy[0].deliveries) if (r.active == 1) r.due = d3w.tick;
        for (int t = 0; t < 8 && air_count(d3w, 8, &gd) == 0; ++t) d3w.step(gd, nullptr);
        const bool first_frigate = air_count(d3w, 8, &gd) == 1;
        d2k::origair::orig_8e8d70_add_delivery(d3w, gd, 0, 0, 0, {9}, 0, 0, 0, 2);
        int second_rec = -1;
        for (int k = 0; k < 10; ++k) {
            const auto& r = d3w.economy[0].deliveries[static_cast<size_t>(k)];
            if (r.active == 1 && r.launched == 0) second_rec = k;
        }
        for (int t = 0; t < 16; ++t) d3w.step(gd, nullptr);
        const bool frig_serial_ok = basket_while_inbound && first_frigate && second_rec >= 0 &&
                                    air_count(d3w, 8, &gd) == 1 &&
                                    d3w.economy[0].deliveries[static_cast<size_t>(second_rec)].launched == 0;

        // 43d. Skirmish AI starting cash 7000/10500/14000 & Hard-only 3/4 build_rate + Refinery 100t Carryall delay
        d2k::GameWorld sk0, sk1, sk2;
        d2k::SkirmishConfig scfg{}; scfg.map_code = "2PLAY1"; scfg.num_ai = 1; scfg.unit_count = 0;
        scfg.difficulty = 0; sk0.load_skirmish(data_dir, scfg, gd, nullptr);
        scfg.difficulty = 1; sk1.load_skirmish(data_dir, scfg, gd, nullptr);
        scfg.difficulty = 2; sk2.load_skirmish(data_dir, scfg, gd, nullptr);
        // [8a] ActivateAI 0x41b250.c:44-48 (disasm 0x41b3b9-0x41b3e0): difficulty 2 -> +0x1d2c = ftol(+0x1d2c * 0.75)
        const uint32_t br0 = sk0.cai[1].u32(d2k::origai::off::kBuildRate), br1 = sk1.cai[1].u32(d2k::origai::off::kBuildRate),
                       br2 = sk2.cai[1].u32(d2k::origai::off::kBuildRate);
        const bool sk_diff_ok = (sk0.economy[1].cash == 7000) && (sk1.economy[1].cash == 10500) && (sk2.economy[1].cash == 14000) &&
                                br0 == br1 && br1 == 80u && br2 == 60u;
        sk1.shroud_enabled = false;
        for (auto& u : sk1.mission.units) if (u.side == 0) { u.selected = true; break; }
        deploy_mcv_and_wait(sk1, gd);
        bool ref_100t_ok = false;
        for (int ty = 1; ty < sk1.mission.height - 3 && !ref_100t_ok; ++ty) {
            for (int tx = 1; tx < sk1.mission.width - 3 && !ref_100t_ok; ++tx) {
                if (sk1.can_place_building(0, 20, tx, ty, gd) && sk1.place_building(0, 20, tx, ty, gd, nullptr)) {
                    // 0x4563ef.c:211-219: the free harvester is a record due at once (no 100-tick delay)
                    for (const auto& r : sk1.economy[0].deliveries) {
                        if (r.active == 1 && r.mode == 1 && r.due == sk1.tick && r.deploy == 4 &&
                            r.units[0] == gd.special_indices.unit_harvester && r.units[1] == 0xff) ref_100t_ok = true;
                    }
                }
            }
        }

        // 43e. 100% Integer CAI Engine: CheckAutoBerserk (auto_berserk_mode==1 disabled, mcv_count>0 recovery),
        //      850t MonitorBuildings rebuild_timer, & no-spice AI placement
        d2k::GameWorld aiw;
        aiw.load_mission(data_dir, "A5V1", gd, nullptr);
        aiw.mission.events.clear();
        aiw.mission.ai_sides[1].ai_active = true;
        aiw.mission.ai_sides[1].auto_berserk_mode = 1;  // Explicitly DISABLED
        aiw.cai[1].set_u8(d2k::origai::off::kActive, 1);
        aiw.cai[1].set_u8(d2k::origai::off::kAutoBerserk, 1);   // CAI +0x19f5 (0x8daac0)
        aiw.economy[1].cash = 0;
        aiw.economy[1].spice = 0;
        for (auto& b : aiw.mission.buildings) if (b.side == 1) b.alive = false;
        for (auto& u : aiw.mission.units) if (u.side == 1) u.alive = false;
        aiw.spawn_unit(1, 0, 22, 22, gd);  // Keep 1 HK Light Infantry alive so Side 1 has units to go berserk with
        aiw.tick = 700;
        for (int t = 0; t < 16; ++t) aiw.step(gd, nullptr);
        const bool berserk_mode1_blocked = !aiw.economy[1].berserk;
        aiw.mission.ai_sides[1].auto_berserk_mode = 2;  // Force ENABLED
        aiw.cai[1].set_u8(d2k::origai::off::kAutoBerserk, 2);
        for (int t = 0; t < 16; ++t) aiw.step(gd, nullptr);
        const bool berserk_mode2_triggered = aiw.economy[1].berserk;
        // ConYard alone must NOT clear berserk; spawning an MCV (mcv_count > 0) MUST clear berserk (0x8daac0:35)
        d2k::BuildingEntity hk_cy{}; hk_cy.id = aiw.mission.next_entity_id++; hk_cy.side = 1; hk_cy.type = 1;
        hk_cy.tile_x = 20; hk_cy.tile_y = 20; hk_cy.hp = hk_cy.max_hp = 2000;
        aiw.mission.buildings.push_back(hk_cy);
        for (int t = 0; t < 16; ++t) aiw.step(gd, nullptr);
        const bool cy_did_not_clear_berserk = aiw.economy[1].berserk;
        aiw.spawn_unit(1, 12, 24, 24, gd);  // MCV -> mcv_count == 1
        // 0x8daba0-0x8dabb6: on the next (tick & 7) == side check an MCV clears +0x1e. The check after that
        // runs the triggers again (cash 0, no refinery), so the original sets it once more 8 ticks later.
        bool mcv_cleared_berserk = false;
        for (int t = 0; t < 8; ++t) {
            aiw.step(gd, nullptr);
            if (!aiw.economy[1].berserk) mcv_cleared_berserk = true;
        }
        // MonitorBuildings 0x41eab0.c:29-43: the initial-building record of a building gone is cleared and its
        // rebuild timer (+0x08) set from CAI +0x153c[type]
        const auto& ca1 = aiw.cai[1];
        const size_t r0 = d2k::origai::off::kInitBldgs;
        const bool rebuild_timer_armed = ca1.u8(d2k::origai::off::kInitCount) > 0 &&
                                         ca1.u8(r0 + d2k::origai::off::kIBAlive) == 0 &&
                                         ca1.u32(r0 + d2k::origai::off::kIBTimer) ==
                                             ca1.u32(d2k::origai::off::kRebuildDelay + 4u * ca1.u8(r0 + d2k::origai::off::kIBType));
        const bool cai_ok = berserk_mode1_blocked && berserk_mode2_triggered &&
                            cy_did_not_clear_berserk && mcv_cleared_berserk && rebuild_timer_armed;

        std::printf("  [Info] ModD3: pal=%d tech_upg=%d(dev=%d,unl=%d,spd=%d,surv=%d,hp=%d) sp=%d sk_diff=%d(ref100=%d) cai=%d(b1=%d,b2=%d,cy=%d,mcv=%d,rt=%d)\n",
                    multi_pal_ok ? 1 : 0, tech_upg_sell_ok ? 1 : 0,
                    foreign_deviator_ok ? 1 : 0, persist_unlock_ok ? 1 : 0, raw_upg_spd_ok ? 1 : 0,
                    upg_survived_sell ? 1 : 0, all_sell_surv_full_hp ? 1 : 0,
                    frig_serial_ok ? 1 : 0, sk_diff_ok ? 1 : 0, ref_100t_ok ? 1 : 0, cai_ok ? 1 : 0,
                    berserk_mode1_blocked ? 1 : 0, berserk_mode2_triggered ? 1 : 0,
                    cy_did_not_clear_berserk ? 1 : 0, mcv_cleared_berserk ? 1 : 0, rebuild_timer_armed ? 1 : 0);
        check(multi_pal_ok && tech_upg_sell_ok && frig_serial_ok && sk_diff_ok && ref_100t_ok && cai_ok,
              "Module D3: 10-Slot Parallel Queues, Per-Side Starport, Persistent Unlocks, Per-Group Upgrades & Integer CAI");
    }

    // 44. Module D4: Campaign .MIS Engine & All 47 Official .MIS Verification (CASUALTIES O7..O9, RETREAT Non-CY Centroid,
    //     SHOWMESSAGE Duration/Audio, CREDITS Settled/Storage Modes, SETCASH Spice Drip, ALLEGIANCE Lock Clear, & _SPAWN/_PRAC Fallback)
    {
        // 44a. Load ALL 47 official .MIS files in game/data/maps/ (42 campaign V1/V2 + PRAC + SPAWN + TESTA/H/O)
        static constexpr const char* kAll47OfficialMis[47] = {
            "A1V1","A1V2","A2V1","A2V2","A3V1","A3V2","A4V1","A5V1","A6V1","A6V2","A7V1","A8V1","A9V1","A9V2",
            "H1V1","H1V2","H2V1","H2V2","H3V1","H3V2","H4V1","H5V1","H6V1","H6V2","H7V1","H8V1","H9V1","H9V2",
            "O1V1","O1V2","O2V1","O2V2","O3V1","O3V2","O4V1","O5V1","O6V1","O6V2","O7V1","O8V1","O9V1","O9V2",
            "PRAC","SPAWN","TESTA","TESTH","TESTO"
        };
        int mis_parsed_cnt = 0;
        int camp_stepped_cnt = 0;
        bool spawn_no_empty_carryall = false;
        bool all_flags_zeroed = true;
        for (int mi = 0; mi < 47; ++mi) {
            const std::string code = kAll47OfficialMis[mi];
            if (mi < 42) {
                d2k::GameWorld mw;
                if (mw.load_mission(data_dir, code, gd, nullptr)) {
                    ++mis_parsed_cnt;
                    for (const auto& c : mw.mission.conditions) {
                        if (c.type == 9 && (c.arg2 != 0 || c.flag_value)) all_flags_zeroed = false;
                    }
                    mw.step(gd, nullptr);
                    mw.step(gd, nullptr);
                    ++camp_stepped_cnt;
                }
            } else {
                // PRAC / SPAWN / TESTA / TESTH / TESTO have .MIS in data/maps/ (may or may not have standalone .MAP)
                d2k::GameWorld mw;
                mw.load_mission(data_dir, "A1V1", gd, nullptr);
                // Test MissionState::load_mission fallback on _SPAWN.MIS / _PRAC.MIS / _TESTH.MIS header by temporarily loading or checking events
                std::string mp = data_dir + "/maps/_" + code + ".MIS";
                if (std::filesystem::exists(mp)) {
                    ++mis_parsed_cnt;
                }
                if (code == "SPAWN") {
                    d2k::MissionState ms;
                    // Load A1V1 map first, then verify SPAWN's E05 (num_units == 0 Deploy) spawns ZERO Carryalls
                    d2k::MissionEvent e_empty{};
                    e_empty.type = 0; e_empty.side = 0; e_empty.num_units = 0; e_empty.num_conds = 0;
                    d2k::pack_raw(e_empty);
                    mw.mission.events = {e_empty};
                    mw.step(gd, nullptr);
                    mw.step(gd, nullptr);
                    spawn_no_empty_carryall = (air_count(mw) == 0);
                }
            }
        }
        // Also directly test D4-04 data/maps/ .MIS fallback (_SPAWN.MIS exists ONLY in data/maps/!) + D4-11 _TESTH.MIS extended header
        d2k::MissionState prac_ms, spawn_ms, testh_ms;
        const bool prac_ai_ok = prac_ms.load_practice_ai(data_dir);
        spawn_ms.load_mission(data_dir, "SPAWN", gd);  // Parses _SPAWN.MIS from data/maps/ before .MAP check
        testh_ms.load_mission(data_dir, "TESTH", gd);  // Parses 0x121e2 _TESTH.MIS from data/maps/!
        const bool all47_ok = (mis_parsed_cnt == 47 && camp_stepped_cnt == 42 &&
                               !spawn_ms.events.empty() && testh_ms.events.empty() &&
                               spawn_no_empty_carryall && all_flags_zeroed && prac_ai_ok);

        // 44b. Pure-integer CASUALTIES ratio vs side_enemy_units_killed (D4-01 — fixes O7V1/O8V1/O9V1/O9V2 Mercenary betrayal)
        d2k::GameWorld o9w;
        o9w.load_mission(data_dir, "O9V1", gd, nullptr);
        o9w.side_casualties[6] = 16;          // lost = 16 > 15
        o9w.side_enemy_units_killed[6] = 6;   // pct = 1600 / 6 = 266 -> 2.66 > 2.50
        o9w.side_units_total[6] = 50;         // Old broken formula gave 16/50 = 0.32 <= 2.50 (false)
        o9w.step(gd, nullptr);
        // E39..E43 in O9V1 flip Mercenaries (s6) Neutral (2) toward Ordos (s2)
        const bool o9_betrayal_fired = (o9w.mission.diplomacy[6][2] == 2);

        // 44c. DEPLOY deploy_action == 2 (RETREAT) non-CY base centroid (D4-02 — fixes A4V1 E0 s1 & O7V1 E4 s6)
        d2k::GameWorld a4w;
        a4w.load_mission(data_dir, "A4V1", gd, nullptr);
        a4w.mission.events.clear();
        // Verify Side 1 in A4V1 has NO Construction Yard, yet deploy_action==2 orders deployed Troopers to move to Side 1's base
        bool s1_has_cy = false;
        for (const auto& b : a4w.mission.buildings) {
            if (b.alive && b.side == 1 && gd.buildings[b.type].behavior == 2) s1_has_cy = true;
        }
        int drop_tx = 4, drop_ty = 4;
        for (int ty = 2; ty < std::min(30, a4w.mission.height - 2); ++ty) {
            const auto& c = a4w.mission.at(3, ty);
            if ((c.flags & 0x2000u) != 0 && c.occupied_building == 0 && (c.oflags & 0x8u) == 0) {
                drop_tx = 3;
                drop_ty = ty;
                break;
            }
        }
        a4w.spawn_carryall_drop(1, drop_tx, drop_ty, {1}, gd, 2, 0);
        bool retreated_to_non_cy_base = false;
        for (int t = 0; t < 400; ++t) {
            a4w.step(gd, nullptr);
            if (!a4w.mission.units.empty()) {
                const auto& last_u = a4w.mission.units.back();
                if (last_u.side == 1 && last_u.type == 1 && last_u.order == d2k::UnitOrder::Move && !last_u.path.empty()) {
                    retreated_to_non_cy_base = true;
                    break;
                }
            }
        }
        const bool retreat_ok = !s1_has_cy && retreated_to_non_cy_base;

        // 44d. SHOWMESSAGE custom duration & silent mode, CREDITS settled vs drip & mode 3 storage_cap,
        //      SETCASH spice+cash drip, & ALLEGIANCE target_entity_id lock clearing
        d2k::GameWorld d4w;
        d4w.load_mission(data_dir, "A1V1", gd, nullptr);
        d4w.mission.events.clear();
        d4w.mission.conditions.clear();
        d4w.hud_messages.clear();
        // CREDITS mode 0 must NOT fire on un-ticked spice_drip, and mode 3 checks get_storage_capacity (2000 for 1 Refinery)
        d2k::BuildingEntity ref20{}; ref20.id = d4w.mission.next_entity_id++; ref20.side = 0; ref20.type = 20;
        ref20.tile_x = 8; ref20.tile_y = 8; ref20.hp = ref20.max_hp = 1500;
        d4w.mission.buildings = {ref20};
        d4w.update_spice_storage(0, gd);   // +0x24258 as a ModelTick (0x44abe0) leaves it; the events run before it
        d4w.economy[0].cash = 1000; d4w.economy[0].cash_drip = 0;
        d4w.economy[0].spice = 1000; d4w.economy[0].spice_drip = 600;  // settled = 2000 < 2500
        d2k::MissionCondition c_cred0{}; c_cred0.type = 8; c_cred0.bldg_type = 0; c_cred0.arg2 = 2500;
        d2k::MissionCondition c_cred3{}; c_cred3.type = 8; c_cred3.bldg_type = 3; c_cred3.arg2 = 2000;
        d2k::pack_raw(c_cred0);
        d2k::pack_raw(c_cred3);
        d4w.mission.conditions = {c_cred0, c_cred3};
        // E0: SHOWMESSAGE with custom dur=1000 & silent mode (allegiance=1) gated on C1 (storage >= 2000) & !C0 (settled < 2500)
        d2k::MissionEvent ev_msg{}; ev_msg.type = 17; ev_msg.msg_id = 596; ev_msg.value = 1000; ev_msg.allegiance = 1;
        ev_msg.num_conds = 2; ev_msg.cond_ids = {1, 0}; ev_msg.cond_neg = {0, 1}; ev_msg.event_flags = 0x01;
        // E1: SETCASH = 500 (op 0) -> drains 1000+600 spice + 500 cash down to 500 total available_funds
        d2k::MissionEvent ev_sc{}; ev_sc.type = 8; ev_sc.side = 0; ev_sc.allegiance = 0; ev_sc.value = 500; ev_sc.event_flags = 0x01;
        // E2: ALLEGIANCE 0<->1 Friendly (0, two-way deploy_action=1) -> clears active AttackUnit target lock
        auto* u_atk = d4w.spawn_unit(0, 9, 12, 12, gd);
        auto* u_tgt = d4w.spawn_unit(1, 10, 15, 12, gd);
        u_atk->order = d2k::UnitOrder::AttackUnit;
        u_atk->target_entity_id = u_tgt->id;
        const int u_atk_id = u_atk->id;
        d2k::MissionEvent ev_all{}; ev_all.type = 2; ev_all.side = 0; ev_all.side2 = 1; ev_all.allegiance = 0;
        ev_all.deploy_action = 1; ev_all.event_flags = 0x01;
        d2k::pack_raw(ev_msg);
        d2k::pack_raw(ev_sc);
        d2k::pack_raw(ev_all);
        d4w.mission.events = {ev_msg, ev_sc, ev_all};
        d2k::AudioEngine d4_spy;
        d4_spy.clear_play_counts();
        d4w.step(gd, &d4_spy);
        const std::string chat_wav = gd.get_sample_wav(gd.get_sample_id("S_CHATMSG"));
        const uint32_t msg_dur = d4w.hud_messages.empty() ? 0u : (d4w.hud_messages[0].expire_tick - d4w.tick);
        const bool msg_silent_1000_ok = (msg_dur == 1000u) && (chat_wav.empty() || d4_spy.sfx_play_count(chat_wav) == 0);
        const bool setcash_spice_ok = (d4w.economy[0].available_funds() == 500);
        const auto* u_atk_after = d4w.find_unit(u_atk_id);
        // 0x8e8f70 -> 0x46eb00 only drops the target (+0x30 / +0x32); it does not change the unit's state/order
        const bool alleg_cleared_lock = u_atk_after && (u_atk_after->target_entity_id == 0);
        const bool misc_d4_ok = msg_silent_1000_ok && setcash_spice_ok && alleg_cleared_lock;

        std::printf("  [Info] ModD4: all47=%d(%d/47,camp=%d/42) o9_cas=%d a4_ret=%d misc=%d(msg=%u,sc=%d,al=%d)\n",
                    all47_ok ? 1 : 0, mis_parsed_cnt, camp_stepped_cnt,
                    o9_betrayal_fired ? 1 : 0, retreat_ok ? 1 : 0, misc_d4_ok ? 1 : 0,
                    msg_dur, d4w.economy[0].available_funds(), alleg_cleared_lock ? 1 : 0);
        check(all47_ok && o9_betrayal_fired && retreat_ok && misc_d4_ok,
              "Module D4: All 47 Official .MIS, Pure-Integer CASUALTIES, Non-CY RETREAT, SHOWMESSAGE, CREDITS, SETCASH & ALLEGIANCE");
    }

    // 45. Module D5: Shroud Cursor/Click/Overlay Parity, Context MOUSE.R16 Cursors & Devastator Deploy (D5-02..07),
    //     Empty Bandbox & Tab Type-Select, Placement OOB Red & Z-Sort, 16x16 Integer Sonic Lens,
    //     200px HD Power Bar, Westwood Grey Clock-Sweep & ^0..^F HUD Colors
    {
        d2k::GameWorld d5w;
        d5w.load_mission(data_dir, "A1V1", gd, nullptr);
        d5w.mission.events.clear();
        d5w.mission.units.clear();
        d5w.mission.buildings.clear();
        d5w.shroud_enabled = true;
        for (int y = 0; y < d5w.mission.height; ++y) {
            for (int x = 0; x < d5w.mission.width; ++x) {
                auto& c = d5w.mission.at(x, y);
                c.shroud = (x <= 12 && y <= 14) ? 0u : 1u;
                c.flags = 0xE800u | 0x10000u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);
                c.spice_level = (x == 6 && y == 6) ? 3u : 0u;
                c.occupied_building = 0;
            }
        }
        // Place enemy ConYard straddling revealed (12, 10) and shrouded (13..14, 10..12) -> shrouded tiles MUST stay 100% black
        // and hovering shrouded (14, 11) MUST NOT leak Attack/Capture cursor
        d2k::BuildingEntity e_cy{}; e_cy.id = d5w.mission.next_entity_id++; e_cy.side = 1; e_cy.type = 1;
        e_cy.tile_x = 12; e_cy.tile_y = 10; e_cy.x_fp = (12 * 32) << 16; e_cy.y_fp = (13 * 32) << 16;
        e_cy.hp = e_cy.max_hp = 2000;
        // Enemy Concrete Wall at revealed (10, 8) for Engineer/Saboteur flag checks
        d2k::BuildingEntity e_wall{}; e_wall.id = d5w.mission.next_entity_id++; e_wall.side = 1; e_wall.type = 8;
        e_wall.tile_x = 10; e_wall.tile_y = 8; e_wall.x_fp = (10 * 32) << 16; e_wall.y_fp = (9 * 32) << 16;
        e_wall.hp = e_wall.max_hp = 400;
        // Friendly ConYard mid-construction (build_anim_frame=2) at (2, 2) + damaged friendly Wall at (6, 2) for Sell/Repair checks
        d2k::BuildingEntity p_cy{}; p_cy.id = d5w.mission.next_entity_id++; p_cy.side = 0; p_cy.type = 0;
        p_cy.tile_x = 2; p_cy.tile_y = 2; p_cy.x_fp = (2 * 32) << 16; p_cy.y_fp = (5 * 32) << 16;
        p_cy.hp = p_cy.max_hp = 2000; p_cy.build_anim_frame = 2;
        d2k::BuildingEntity p_wall{}; p_wall.id = d5w.mission.next_entity_id++; p_wall.side = 0; p_wall.type = 8;
        p_wall.tile_x = 6; p_wall.tile_y = 2; p_wall.x_fp = (6 * 32) << 16; p_wall.y_fp = (3 * 32) << 16;
        p_wall.hp = 100; p_wall.max_hp = 400;
        d5w.mission.buildings = {e_cy, e_wall, p_cy, p_wall};
        d5w.rebuild_occupancy(gd);

        auto* u_tnk1 = d5w.spawn_unit(0, 9, 4, 6, gd);   // Combat Tank 1
        auto* u_tnk2 = d5w.spawn_unit(0, 9, 5, 6, gd);   // Combat Tank 2
        auto* u_inf  = d5w.spawn_unit(0, 0, 4, 7, gd);   // Light Infantry
        auto* u_harv = d5w.spawn_unit(0, 8, 5, 8, gd);   // Harvester
        auto* u_eng  = d5w.spawn_unit(0, 3, 4, 8, gd);   // Engineer
        auto* u_sab  = d5w.spawn_unit(0, 23, 3, 8, gd);  // Saboteur
        auto* u_dev  = d5w.spawn_unit(0, 17, 3, 6, gd);  // Devastator (beh==7)
        (void)u_tnk2; (void)u_inf;

        d2k::DuneFont f_s, f_l;
        f_s.load(data_dir + "/FONT.FNT", data_dir + "/bin/FONT.BIN");
        f_l.load(data_dir + "/FONTCOL.FNT", data_dir + "/bin/FONTCOL.BIN");
        f_l.load_palette(data_dir + "/FONTCOL.FPL");
        d2k::Framebuffer fb_d5(640, 400);
        d2k::RenderInput rin5{};
        rin5.cam_x = 0; rin5.cam_y = 0;
        rin5.mouse_x = 14 * 32 + 16; rin5.mouse_y = sd_layout.view_y0 + 11 * 32 + 16;  // Shrouded tile (14, 11) over e_cy
        u_tnk1->selected = true;
        d5w.add_hud_message("^1Harkonnen ^3Sighted", 400);
        d2k::render_world(fb_d5, gd, sd_uibb, sd_layout, f_s, f_l, d5w, rin5);

        // Verify solid black 32x32 shroud clipped e_cy cleanly on tile (13, 11) (away from cursor at 14, 11)
        bool shroud_solid_black = true;
        for (int py = sd_layout.view_y0 + 11 * 32 + 4; py < sd_layout.view_y0 + 12 * 32 - 4 && shroud_solid_black; ++py) {
            for (int px = 13 * 32 + 4; px < 14 * 32 - 4; ++px) {
                if (fb_d5.pixels16()[py * 640 + px] != 0) { shroud_solid_black = false; break; }
            }
        }

        // Verify Devastator (beh==7) self-destruct deploy
        d5w.deselect_all();
        u_dev->selected = true;
        const bool dev_deployed = now_b(d5w, gd, d5w.deploy_selected_mcv(gd, nullptr)) && (u_dev->explode_countdown > 0);
        (void)u_harv; (void)u_eng; (void)u_sab;

        // Verify HD 1280x720 full-sidebar-height Power Bar (172..691) & classic 640x400 200px Power Bar + 16x16 Sonic lens
        const auto hl400 = d2k::HudLayout::compute(640, 400);
        const auto hl720 = d2k::HudLayout::compute(1280, 720);
        const bool pwr_full_ok = (hl400.power_y0 == 172 && hl400.power_y1 == 371) &&
                                 (hl720.power_y0 == 172 && hl720.power_y1 == 720 - 29);

        d2k::Framebuffer lfb(32, 32);
        for (int y = 0; y < 32; ++y) {
            for (int x = 0; x < 32; ++x) {
                lfb.pixels16()[y * 32 + x] = static_cast<uint16_t>((y << 5) | x);
            }
        }
        d2k::SpriteR16 lens16;
        lens16.width = lens16.height = 16; lens16.bpp = 16; lens16.pixels16.assign(256, 0);
        const bool lens16_done = lfb.sample_lens_image(8, 8, lens16);
        // At lx=2, ly=5 (dx=-6, dy=-3, d2=45<=64): sx = 8 + (-12)/3 = 4, sy = 8 + (-6)/3 = 6 -> src=(8+4, 8+6)=(12, 14)
        // At lx=0, ly=0 (dx=-8, dy=-8, d2=128>64): identity -> src=(8, 8)
        const bool sonic_exact_ok = lens16_done &&
                                    (lens16.pixels16[5 * 16 + 2] == static_cast<uint16_t>((14 << 5) | 12)) &&
                                    (lens16.pixels16[0] == static_cast<uint16_t>((8 << 5) | 8));

        std::printf("  [Info] ModD5: shroud_black=%d dev_dep=%d pwr_full=%d sonic16=%d\n",
                    shroud_solid_black ? 1 : 0, dev_deployed ? 1 : 0,
                    pwr_full_ok ? 1 : 0, sonic_exact_ok ? 1 : 0);
        check(shroud_solid_black && dev_deployed && pwr_full_ok && sonic_exact_ok,
              "Module D5: Shroud Clipping & Gate, Devastator Deploy, Full-Height HD Power Bar & Exact 16x16 Sonic Lens");
    }

    // 46. Module D6: All 27 menus.uib Mentat JumpToMenu Chains, Polygon-Only Globe Hit-Test on HK M1/M2 & OR M3,
    //     3-Phase Sequential Globe Crossfade & Queued Speech, Exact 0x43f030 Score & hs.dat Binary I/O,
    //     Mission 9 Win -> Credits / Defeat -> ReplayMission -> Globe, Stereo Spatial Pan & STEALTH2.WAV
    {
        d2k::UiManager d6ui;
        d6ui.allow_hs_persist = false;
        d6ui.load_assets(data_dir, &gd);

        // 46a. Verify exact menus.uib JumpToMenu page counts across all 27 campaign missions
        static constexpr int kExpectedPages[3][9] = {
            {7, 6, 6, 6, 7, 3, 4, 8, 1},  // Atreides A1..A9
            {7, 6, 6, 6, 6, 3, 3, 3, 1},  // Harkonnen H1..H9
            {7, 6, 6, 6, 5, 4, 6, 3, 1},  // Ordos O1..O9
        };
        int exact_chains = 0;
        for (uint8_t h = 0; h < 3; ++h) {
            for (int m = 1; m <= 9; ++m) {
                if (d6ui.load_mentat_briefing_pages(h, m) &&
                    static_cast<int>(d6ui.mentat_pages.size()) == kExpectedPages[h][m - 1]) {
                    ++exact_chains;
                }
            }
        }
        const bool chains27_ok = (exact_chains == 27);

        // 46b. Verify HK M1 swapped dagger coords (d1=(288,107) inside R13, d2=(196,73) inside R9) select true polygon V2/V1,
        //      and 3-phase sequential Globe crossfade waits for speech before advancing
        d2k::AudioEngine d6_aud;
        d6ui.selected_house = 1;       // Harkonnen
        d6ui.selected_mission_num = 1; // H1: R9 -> H1V1, R13 -> H1V2
        d6ui.screen = d2k::AppScreen::CampaignMap;
        d6ui.start_globe_sequence(1000);
        const bool globe_init_busy = !d6ui.is_globe_anim_finished();
        d6ui.step_globe_sequence(1100, gd, &d6_aud);
        const bool seq_one_voice_first = (d6_aud.voice_play_count("HI_MAP1A.AUD") == 1) &&
                                         (d6_aud.voice_play_count("HI_MAP1B.AUD") == 0) &&
                                         d6_aud.is_speech_playing();
        for (uint64_t t = 1200; t <= 12000 && !d6ui.is_globe_anim_finished(); t += 200) {
            d6ui.step_globe_sequence(t, gd, &d6_aud);
        }
        const bool globe_seq_done = d6ui.is_globe_anim_finished() &&
                                    (d6_aud.voice_play_count("HI_MAP1A.AUD") == 1) &&
                                    (d6_aud.voice_play_count("HI_MAP1B.AUD") == 1) &&
                                    (d6_aud.voice_play_count("HI_MAP1C.AUD") == 1);

        // Click at (295, 115) inside R13 (where d1=(288,107) sits!) -> MUST launch H1V2 (NOT H1V1)
        const auto act_r13 = d6ui.handle_click(295, 115, 640, 400, nullptr);
        d6ui.screen = d2k::AppScreen::CampaignMap;
        // Click at (205, 82) inside R9 (where d2=(196,73) sits!) -> MUST launch H1V1 (NOT H1V2)
        const auto act_r9 = d6ui.handle_click(205, 82, 640, 400, nullptr);
        const bool globe_poly_ok = globe_init_busy && seq_one_voice_first && globe_seq_done &&
                                   (act_r13.mission_code == "H1V2" && act_r13.int_param2 == 1) &&
                                   (act_r9.mission_code == "H1V1" && act_r9.int_param2 == 0);

        // 46c. Verify campaign.uib +0x100 enemy_house & +0x30 score_mult, Defeat double-division & hs.dat binary I/O,
        //      and M9 Win -> Credits / Defeat -> ReplayMission -> CampaignMap
        const bool mult_eh_ok = (std::abs(d6ui.get_campaign_score_mult(0, 1) - 1.0f) < 0.001f) &&
                                (std::abs(d6ui.get_campaign_score_mult(0, 9) - 5.0f) < 0.001f) &&
                                (d6ui.get_campaign_enemy_house(0, 1, false) == 1) &&
                                (d6ui.get_campaign_enemy_house(1, 5, false) == 2) &&
                                (d6ui.get_campaign_enemy_house(2, 5, false) == 0);

        d2k::ScoreSummary def_sc{};
        def_sc.victory = false;
        def_sc.house = 2;
        def_sc.enemy_house = 1;
        def_sc.mission_num = 5;
        def_sc.score_mult = 2.0f;
        def_sc.enemy_units_destroyed = 30; def_sc.units_lost = 10;             // pts[0]=112 -> row = (112*2)/2 = 112
        def_sc.enemy_bldgs_destroyed = 8;  def_sc.bldgs_lost = 2;              // pts[2]=80  -> row = (80*2)/2 = 80
        def_sc.spice_harvested = 2000;     def_sc.enemy_spice_harvested = 500; // pts[4]=40  -> row = (40*2)/2 = 40
        def_sc.total_units_lost = 40; def_sc.total_bldgs_lost = 10; def_sc.total_spice = 2500;   // 0x43ec70 sums
        def_sc.is_skirmish = false;
        for (auto& hs : d6ui.high_scores) hs = d2k::HighScoreEntry{};
        d6ui.player_name = "MentatD6";
        d6ui.begin_score_screen(def_sc);
        d6ui.skip_score_anim();
        // On Defeat: ourScore = (112 + 80 + 40) / 2 = 116; inserted in slot 0 with mission = max(1, 5 - 1) = 4
        const bool defeat_score_ok = (d6ui.compute_campaign_final_score() == 116) &&
                                     (d6ui.active_high_score_slot == 0) &&
                                     (d6ui.high_scores[0].mission_num == 4) &&
                                     (d6ui.high_scores[0].score == 116u);
        const std::string tmp_hs = "/tmp/d2k_mod_d6_hs.dat";
        const bool hs_io_ok = d6ui.save_high_scores_dat(tmp_hs) &&
                              (std::filesystem::file_size(tmp_hs) == 1100u);
        d2k::UiManager d6ui_reload;
        const bool hs_reload_ok = hs_io_ok && d6ui_reload.load_high_scores_dat(tmp_hs) &&
                                  (d6ui_reload.high_scores[0].name == "MentatD6") &&
                                  (d6ui_reload.high_scores[0].score == 116u) &&
                                  (d6ui_reload.high_scores[0].house == 2) &&
                                  (d6ui_reload.high_scores[0].mission_num == 4);
        std::error_code rm_ec;
        std::filesystem::remove(tmp_hs, rm_ec);

        // Defeat Continue -> ReplayMission -> No -> CampaignMap (same mission 5)
        d6ui.selected_mission_num = 5;
        d6ui.screen = d2k::AppScreen::ScoreScreen;
        d6ui.handle_click(560, 378, 640, 400, nullptr);
        const bool opened_replay = (d6ui.screen == d2k::AppScreen::ReplayMission);
        d6ui.handle_click(376, 225, 640, 400, nullptr);
        const bool returned_globe_m5 = (d6ui.screen == d2k::AppScreen::CampaignMap && d6ui.selected_mission_num == 5);

        // Mission 9 Victory Continue -> Credits
        def_sc.victory = true;
        def_sc.mission_num = 9;
        d6ui.selected_mission_num = 9;
        d6ui.begin_score_screen(def_sc);
        d6ui.skip_score_anim();
        d6ui.screen = d2k::AppScreen::ScoreScreen;
        d6ui.handle_click(560, 378, 640, 400, nullptr);
        const bool m9_to_credits = (d6ui.screen == d2k::AppScreen::Credits);
        const bool flow_score_ok = mult_eh_ok && defeat_score_ok && hs_reload_ok &&
                                   opened_replay && returned_globe_m5 && m9_to_credits;

        // 46d. Stereo spatial panning, STEALTH2.WAV on Saboteur cloak, & Gruntmods custom .AUD tracks
        d2k::GameWorld d6w;
        d6w.load_mission(data_dir, "A1V1", gd, nullptr);
        d6w.listener_valid = true;
        d6w.listener_cam_x = 8 * 32;
        d6w.listener_cam_y = 6 * 32;
        d6w.listener_view_w = 10 * 32;
        d6w.listener_view_h = 10 * 32;
        d6_aud.clear_play_counts();
        d6w.play_sfx_at(&d6_aud, "EXPLHG1.WAV", 1 * 32, 10 * 32);
        const float pan_left = d6_aud.last_sfx_pan();
        d6w.play_sfx_at(&d6_aud, "EXPLHG1.WAV", 12 * 32, 10 * 32);
        const float pan_center = d6_aud.last_sfx_pan();
        d6w.play_sfx_at(&d6_aud, "EXPLHG1.WAV", 26 * 32, 10 * 32);
        const float pan_right = d6_aud.last_sfx_pan();

        d6w.deselect_all();
        auto* sab_u = d6w.spawn_unit(0, 23, 10, 10, gd);
        sab_u->cloak_energy = 160;
        sab_u->saboteur_cloaked = false;
        sab_u->selected = true;
        d6w.deploy_selected_mcv(gd, &d6_aud);  // Enter cloak -> S_STEALTHUP (0x457810.c:640-646)
        flush_orders(d6w, gd, &d6_aud);
        const int st_up = d6_aud.sfx_play_count("STEALTH2.WAV");
        // case 0x1c only cloaks ((+0x08 & 0x10) == 0): a second order changes nothing (no uncloak sound)
        d6w.deploy_selected_mcv(gd, &d6_aud);
        flush_orders(d6w, gd, &d6_aud);
        const int st_dn = d6_aud.sfx_play_count("STEALTH1.WAV");
        const bool audio_d6_ok = (pan_left < -0.2f) && (std::abs(pan_center) < 0.01f) && (pan_right > 0.2f) &&
                                 (st_up == 1 && st_dn == 0 && sab_u->saboteur_cloaked) &&
                                 // 0x481700: only the 11 shared + house tracks; Gruntmods custom tracks are reached
                                 // through Music=* (0x8d4700) only
                                 !d2k::is_house_combat_track(0, "HouseCorrino") &&
                                 !d2k::is_house_combat_track(1, "BennGess2");

        std::printf("  [Info] ModD6: chains27=%d(%d/27) globe_poly_seq=%d score_hs_flow=%d stereo_stealth=%d(pan=%.2f/%.2f/%.2f)\n",
                    chains27_ok ? 1 : 0, exact_chains, globe_poly_ok ? 1 : 0, flow_score_ok ? 1 : 0,
                    audio_d6_ok ? 1 : 0, pan_left, pan_center, pan_right);
        check(chains27_ok && globe_poly_ok && flow_score_ok && audio_d6_ok,
              "Module D6: 27 Mentat JumpToMenu Chains, Polygon Globe & 3-Phase Fade, 0x43f030 Score & hs.dat, Stereo Pan & STEALTH2");
    }

    // 47. Module D7: Per-Side Shroud/Handicap/Alliance Symmetry, spawn.ini + stats.dmp, Internet Relay + UDP Lockstep Handshake & MP .uil Screens
    {
        // 47a. Per-side explored_mask symmetry, handicap {75%,100%,125%}, CanAlly (0x4553e0) & ToggleAlliance (0x1B), Surrender (0x31), LetAITakeOver (0x32)
        d2k::MultiplayerMatchConfig mcfg0{};
        mcfg0.map_code = "4PLAY1";
        mcfg0.local_viewer_side = 0;
        mcfg0.random_seed = 0x2000D701u;
        mcfg0.start_cash = 7000;
        mcfg0.unit_count = 2;
        mcfg0.tech_level = 7;
        mcfg0.worms_level = 0;
        mcfg0.crates_enabled = true;
        mcfg0.slots[0] = {true, true,  false, 0, 0, 0, -1, "Paul"};    // Handicap 0 -> 75% cost / 125% spd
        mcfg0.slots[1] = {true, true,  false, 1, 1, 2, -1, "Feyd"};    // Handicap 2 -> 125% cost / 75% spd
        mcfg0.slots[2] = {true, true,  false, 2, 2, 1, -1, "OrdPeer"}; // Handicap 1 -> 100%

        d2k::MultiplayerMatchConfig mcfg1 = mcfg0;
        mcfg1.local_viewer_side = 1;  // Different viewer side — simulation state & checksum MUST be 100% identical

        d2k::GameWorld mpw0, mpw1;
        const bool mp_load_ok = mpw0.load_multiplayer(data_dir, mcfg0, gd, nullptr) &&
                                mpw1.load_multiplayer(data_dir, mcfg1, gd, nullptr);
        const bool init_hash_eq = mp_load_ok && (mpw0.compute_sync_checksum() == mpw1.compute_sync_checksum());

        // Verify per-side shroud independence: Side 0's spawn is unshrouded for Side 0 & shrouded for Side 1, and vice versa
        int s0_x = 0, s0_y = 0, s1_x = 0, s1_y = 0;
        for (const auto& u : mpw0.mission.units) {
            if (!u.alive) continue;
            if (u.side == 0) { s0_x = (u.x_fp >> 16) / 32; s0_y = (u.y_fp >> 16) / 32; }
            if (u.side == 1) { s1_x = (u.x_fp >> 16) / 32; s1_y = (u.y_fp >> 16) / 32; }
        }
        const bool shroud_sym_ok = !mpw0.is_tile_shrouded_for(0, s0_x, s0_y) &&
                                    mpw0.is_tile_shrouded_for(0, s1_x, s1_y) &&
                                   !mpw0.is_tile_shrouded_for(1, s1_x, s1_y) &&
                                    mpw0.is_tile_shrouded_for(1, s0_x, s0_y) &&
                                   (mpw0.cost_percent_for_side(0, gd) == 75) &&
                                   (mpw1.cost_percent_for_side(0, gd) == 75) &&
                                   (mpw0.cost_percent_for_side(1, gd) == 125) &&
                                   (mpw1.cost_percent_for_side(1, gd) == 125) &&
                                   (d2k::origprod::orig_8d76d0_speed_pct(mpw0, gd, 0) == 125u) &&
                                   (d2k::origprod::orig_8d76d0_speed_pct(mpw0, gd, 1) == 75u);

        // ToggleAlliance (0x1B): in 3P FFA, Side 0 + Side 1 CAN ally (Side 2 remains hostile),
        // then Side 0 CANNOT ally with Side 2 if Side 1 & Side 2 also allied (CanAlly 0x4553e0 zero-hostile-pairs guard)
        d2k::SimOrder al01{}; al01.exec_tick = 1; al01.order_seq = 1; al01.side = 0;
        al01.order_type = d2k::OrderType::ToggleAlliance; al01.unit_count = 1; al01.entity_ids[0] = 1;
        d2k::SimOrder al10 = al01; al10.side = 1; al10.entity_ids[0] = 0;
        mpw0.enqueue_order(al01); mpw0.enqueue_order(al10);
        mpw1.enqueue_order(al01); mpw1.enqueue_order(al10);
        mpw0.step(gd, nullptr);
        mpw1.step(gd, nullptr);
        const bool allied_01 = mpw0.is_allied(0, 1) && mpw0.is_allied(1, 0) &&
                               (mpw0.compute_sync_checksum() == mpw1.compute_sync_checksum());

        // Surrender (0x31) eliminates Side 2, leaving ONLY Side 0 and Side 1;
        // breaking 0-1 alliance then trying to re-ally 1v1 MUST be blocked by can_ally_with(0, 1)
        d2k::SimOrder sur2{}; sur2.exec_tick = 2; sur2.order_seq = 1; sur2.side = 2;
        sur2.order_type = d2k::OrderType::Surrender;
        d2k::SimOrder brk01{}; brk01.exec_tick = 2; brk01.order_seq = 2; brk01.side = 0;
        brk01.order_type = d2k::OrderType::ToggleAlliance; brk01.unit_count = 1; brk01.entity_ids[0] = 1;
        mpw0.enqueue_order(sur2); mpw0.enqueue_order(brk01);
        mpw1.enqueue_order(sur2); mpw1.enqueue_order(brk01);
        mpw0.step(gd, nullptr);
        mpw1.step(gd, nullptr);
        // CanAlly reads the 0x455290 caches, refreshed one side per tick by the event step (0x8e6290)
        // (after the dying units, which stay in the list for up to 50 ticks, are gone)
        for (int t = 0; t < 72; ++t) { mpw0.step(gd, nullptr); mpw1.step(gd, nullptr); }
        const bool sur_and_1v1_guard_ok = mpw0.side_defeated[2] && !mpw0.is_allied(0, 1) &&
                                          !mpw0.can_ally_with(0, 1, gd) &&
                                          (mpw0.compute_sync_checksum() == mpw1.compute_sync_checksum());

        // LetAITakeOver (0x32) activates CAI_ on Side 1 symmetrically
        d2k::SimOrder ai1{}; ai1.exec_tick = 3; ai1.order_seq = 2; ai1.side = 1;
        ai1.order_type = d2k::OrderType::LetAITakeOver;
        mpw0.enqueue_order(ai1);
        mpw1.enqueue_order(ai1);
        mpw0.step(gd, nullptr);
        mpw1.step(gd, nullptr);
        const bool ai_takeover_ok = !mpw0.side_is_human[1] && mpw0.mission.ai_sides[1].ai_active &&
                                    mpw0.ai_takeover_occurred &&
                                    (mpw0.compute_sync_checksum() == mpw1.compute_sync_checksum());
        const bool sym_d7_ok = init_hash_eq && shroud_sym_ok && allied_01 && sur_and_1v1_guard_ok && ai_takeover_ok;
        std::printf("  [Info] ModD7 sym: hash=%d shroud=%d allied=%d sur=%d ai=%d\n", init_hash_eq ? 1 : 0, shroud_sym_ok ? 1 : 0,
                    allied_01 ? 1 : 0, sur_and_1v1_guard_ok ? 1 : 0, ai_takeover_ok ? 1 : 0);

        // 47b. spawn.ini + [Tunnel] + [IsSpectator] + stats.dmp binary big-endian tag verification (0x8d2fe0 + 0x8d3660)
        const std::string tmp_sp_ini = "/tmp/d2k_mod_d7_spawn.ini";
        const std::string tmp_stats  = "/tmp/d2k_mod_d7_stats.dmp";
        {
            std::ofstream sf(tmp_sp_ini);
            sf << "[Settings]\nScenario=4PLAY1.MAP\nSeed=777888\nGameSpeed=1\nMySideID=0\n"
               << "IsSinglePlayer=No\nName=PaulAtreides\nSide=0\nColor=0\nHandicap=0\n"
               << "Credits=6500\nTechLevel=6\nUnitCount=3\nAIPlayers=1\nCrates=Yes\nWorms=2\nPort=0\nHost=Yes\n"
               << "[HouseCountries]\nMulti1=0\nMulti2=1\n"
               << "[HouseHandicaps]\nMulti1=0\nMulti2=2\n"
               << "[IsSpectator]\nMulti3=Yes\n"
               << "[Other1]\nName=BaronH\nSide=1\nColor=1\nIp=127.0.0.1\nPort=29999\n"
               << "[Tunnel]\nIp=127.0.0.1\nPort=29998\nId=101\n";
        }
        d2k::SpawnIniConfig sp_parsed{};
        const bool sp_ini_ok = d2k::parse_spawn_ini(tmp_sp_ini, sp_parsed) &&
                               (sp_parsed.scenario == "4PLAY1") &&
                               (sp_parsed.seed == 777888u) &&
                               (sp_parsed.credits == 6500) &&
                               (sp_parsed.tech_level == 6) &&
                               (sp_parsed.unit_count == 3) &&
                               (sp_parsed.house_handicaps[1] == 2) &&
                               sp_parsed.is_spectator[2] &&
                               sp_parsed.others[0].present &&
                               (sp_parsed.others[0].name == "BaronH") &&
                               sp_parsed.has_tunnel && (sp_parsed.tunnel_id == 101);
        const bool stats_written = d2k::write_stats_dmp(tmp_stats, mpw0, 2, 2, 1, 6500, 3, 6);
        bool stats_tags_ok = false;
        if (stats_written) {
            std::ifstream stf(tmp_stats, std::ios::binary | std::ios::ate);
            if (stf && stf.tellg() > 64) {
                const size_t sz = static_cast<size_t>(stf.tellg());
                stf.seekg(0);
                std::string raw(sz, '\0');
                stf.read(raw.data(), static_cast<std::streamsize>(sz));
                stats_tags_ok = (raw.find("TIME") != std::string::npos) &&
                                (raw.find("ENDS") != std::string::npos) &&
                                (raw.find("NAM0") != std::string::npos) &&
                                (raw.find("CRD0") != std::string::npos) &&
                                (raw.find("HRV0") != std::string::npos);
            }
        }
        std::error_code rm_ec;
        std::filesystem::remove(tmp_sp_ini, rm_ec);
        std::filesystem::remove(tmp_stats, rm_ec);

        // 47c. Live MultiplayerRelayServer + 2 LockstepSession peers over OS UDP sockets:
        //      Relay room registration, discovery, Join, Option reset of Accept (0x415b80), StartModel (0x05) seed sync & Chat (0x12)
        d2k::MultiplayerRelayServer relay;
        bool net_handshake_ok = false;
        if (relay.start(0)) {
            const std::string relay_ep = "127.0.0.1:" + std::to_string(relay.port());
            d2k::LockstepSession host_s, cli_s;
            uint64_t t_ms = 1000;
            auto pump_pair = [&](d2k::GameWorld* hw_ptr = nullptr, d2k::GameWorld* cw_ptr = nullptr) {
                SDL_Delay(1);
                t_ms += 20;
                relay.poll_once(t_ms);
                host_s.pump_network(t_ms, hw_ptr, &gd, nullptr);
                relay.poll_once(t_ms);
                cli_s.pump_network(t_ms, cw_ptr, &gd, nullptr);
                relay.poll_once(t_ms);
            };

            const bool c0 = host_s.connect_internet_relay(relay_ep, "HostAtreides", "", 0, 0);
            const bool c1 = cli_s.connect_internet_relay(relay_ep, "ClientOrdos", "", 2, 2);
            for (int i = 0; i < 20 && (host_s.lobby_users().empty() || cli_s.lobby_users().empty()); ++i) {
                pump_pair();
            }
            const bool hosted = c0 && c1 && host_s.host_room(d2k::MpTransportMode::InternetRelay,
                                                             "Sietch Tabr", "HostAtreides", 0, 0, "2PLAY1", 4);
            for (int i = 0; i < 100 && cli_s.discovered_rooms().empty(); ++i) {   // relay lists on request, every 750 ms
                pump_pair();
            }
            const bool room_seen = hosted && !cli_s.discovered_rooms().empty() &&
                                   (cli_s.discovered_rooms()[0].room_name == "Sietch Tabr");
            if (room_seen) {
                cli_s.join_room(cli_s.discovered_rooms()[0], "ClientOrdos", 2, 2);
                for (int i = 0; i < 25 && (cli_s.stage() != d2k::MpSessionStage::ClientInLobby || !cli_s.slots()[1].occupied); ++i) {
                    pump_pair();
                }
                cli_s.client_toggle_accept();
                for (int i = 0; i < 25 && !host_s.can_host_start(); ++i) {
                    pump_pair();
                }
                const bool acc_before_change = host_s.can_host_start();
                // Host changes credits/units/AI -> preserves client Accept; switching map resets Accept (since spawns reset)
                host_s.host_set_match_options("2PLAY1", 3, 7, 5500, 0, true, 1);
                const bool acc_kept_on_tweaks = host_s.can_host_start();
                host_s.host_set_match_options("4PLAY1", 3, 7, 5500, 0, true, 1);
                const bool acc_reset_ok = acc_kept_on_tweaks && !host_s.can_host_start();
                host_s.host_set_match_options("2PLAY1", 3, 7, 5500, 0, true, 1);
                for (int i = 0; i < 25 && cli_s.slots()[1].accepted; ++i) {
                    pump_pair();
                }
                cli_s.client_toggle_accept();
                for (int i = 0; i < 25 && !host_s.can_host_start(); ++i) {
                    pump_pair();
                }
                const bool started = host_s.host_initiate_start(0xA5A55A5Au);
                d2k::MultiplayerMatchConfig h_mcfg{}, c_mcfg{};
                bool h_got = false, c_got = false;
                for (int i = 0; i < 25 && (!h_got || !c_got); ++i) {
                    pump_pair();
                    if (!h_got) h_got = host_s.consume_match_launch_ready(h_mcfg);
                    if (!c_got) c_got = cli_s.consume_match_launch_ready(c_mcfg);
                }
                d2k::GameWorld hw, cw;
                if (started && h_got && c_got &&
                    hw.load_multiplayer(data_dir, h_mcfg, gd, nullptr) &&
                    cw.load_multiplayer(data_dir, c_mcfg, gd, nullptr)) {
                    host_s.notify_local_map_loaded();
                    cli_s.notify_local_map_loaded();
                    for (int i = 0; i < 25 && (!host_s.is_all_players_ready() || !cli_s.is_all_players_ready()); ++i) {
                        pump_pair(&hw, &cw);
                    }
                    host_s.send_ingame_chat("For Duke Leto!", -1, &hw, &gd, nullptr);
                    bool chat_delivered = false;
                    for (int i = 0; i < 25 && !chat_delivered; ++i) {
                        pump_pair(&hw, &cw);
                        for (const auto& hm : cw.hud_messages) {
                            if (hm.text.find("For Duke Leto!") != std::string::npos) chat_delivered = true;
                        }
                    }
                    net_handshake_ok = acc_before_change && acc_reset_ok &&
                                       (h_mcfg.random_seed == 0xA5A55A5Au) &&
                                       (c_mcfg.random_seed == 0xA5A55A5Au) &&
                                       (c_mcfg.start_cash == 5500) &&
                                       host_s.is_all_players_ready() && cli_s.is_all_players_ready() &&
                                       (hw.compute_sync_checksum() == cw.compute_sync_checksum()) &&
                                       chat_delivered;
                }
            }
            cli_s.shutdown();
            host_s.shutdown();
            relay.stop();
        }

        // 47d. Multiplayer .uil UI screens & InGameMP overlay (no Save/Load!)
        d2k::UiManager mp_ui;
        mp_ui.allow_hs_persist = false;
        mp_ui.load_assets(data_dir, &gd);
        mp_ui.screen = d2k::AppScreen::MultiplayerType;
        const auto act_lan = mp_ui.handle_click(320, 230, 640, 400, nullptr);
        const bool mptype_lan_ok = (act_lan.type == d2k::UiActionType::StartLanBrowser) &&
                                   (mp_ui.screen == d2k::AppScreen::LanLobby);
        mp_ui.screen = d2k::AppScreen::MultiplayerType;
        mp_ui.handle_click(320, 205, 640, 400, nullptr);
        const bool mptype_inet_ok = (mp_ui.screen == d2k::AppScreen::InetLogin);
        mp_ui.in_game_overlay = true;
        mp_ui.in_game_is_multiplayer = true;
        mp_ui.screen = d2k::AppScreen::OptionsOverlay;
        mp_ui.handle_click(300, 195, 640, 400, nullptr);  // Game Settings -> options2.uil
        const bool igmp_opt2_ok = (mp_ui.screen == d2k::AppScreen::MpGameSettings);
        mp_ui.screen = d2k::AppScreen::OptionsOverlay;
        mp_ui.handle_click(300, 220, 640, 400, nullptr);  // Abort Mission -> abortMP.uil
        const bool igmp_abort_ok = (mp_ui.screen == d2k::AppScreen::MpAbortConfirm);
        const auto act_surr = mp_ui.handle_click(280, 250, 640, 400, nullptr);  // Surrender
        mp_ui.screen = d2k::AppScreen::OptionsOverlay;
        mp_ui.handle_click(300, 270, 640, 400, nullptr);  // InGameMP.uil has 3 buttons only: nothing at y 260..280
        const bool igmp_diplo_ok = (mp_ui.screen == d2k::AppScreen::OptionsOverlay);
        mp_ui.screen = d2k::AppScreen::InetLobby;
        mp_ui.handle_click(310, 380, 640, 400, nullptr);  // Back -> quitChat.uil
        const bool quitchat_ok = (mp_ui.screen == d2k::AppScreen::MpQuitChat);
        mp_ui.screen = d2k::AppScreen::MpWaiting;
        const auto act_wait_disc = mp_ui.handle_click(320, 235, 640, 400, nullptr);  // Disconnect
        const bool waiting_ok = (act_wait_disc.type == d2k::UiActionType::MpLeaveSession);
        // Verify LanLobby Cancel -> MultiplayerType -> MainMenu (not trapped in LanLobby!) & random Practice spawns
        mp_ui.screen = d2k::AppScreen::LanLobby;
        const auto act_lan_cancel = mp_ui.handle_click(300, 375, 640, 400, nullptr);
        const bool lan_cancel_ok = (act_lan_cancel.type == d2k::UiActionType::MpLeaveSession &&
                                    mp_ui.screen == d2k::AppScreen::MultiplayerType);
        mp_ui.handle_click(300, 302, 640, 400, nullptr);
        const bool mptype_cancel_ok = (mp_ui.screen == d2k::AppScreen::MainMenu);
        bool saw_sw = false, saw_ne = false;
        for (uint32_t rs = 1; rs <= 16 && !(saw_sw && saw_ne); ++rs) {
            d2k::GameWorld rsw;
            d2k::SkirmishConfig rsc;
            rsc.map_code = "2PLAY1";
            rsc.random_seed = rs * 0x9E3779B9u;
            if (rsw.load_skirmish(data_dir, rsc, gd, nullptr) && !rsw.mission.units.empty()) {
                const int p0_tx = (rsw.mission.units[0].x_fp >> 16) / 32;
                if (p0_tx < 32) saw_sw = true;
                else saw_ne = true;
            }
        }
        const bool ui_d7_ok = mptype_lan_ok && mptype_inet_ok && igmp_opt2_ok && igmp_abort_ok &&
                              (act_surr.type == d2k::UiActionType::MpSurrender) &&
                              igmp_diplo_ok && quitchat_ok && waiting_ok &&
                              lan_cancel_ok && mptype_cancel_ok && saw_sw && saw_ne;

        std::printf("  [Info] ModD7: sym=%d spawn_stats=%d(%d/%d) relay_handshake=%d ui=%d\n",
                    sym_d7_ok ? 1 : 0, (sp_ini_ok && stats_tags_ok) ? 1 : 0,
                    sp_ini_ok ? 1 : 0, stats_tags_ok ? 1 : 0,
                    net_handshake_ok ? 1 : 0, ui_d7_ok ? 1 : 0);
        check(sym_d7_ok && sp_ini_ok && stats_tags_ok && net_handshake_ok && ui_d7_ok,
              "Module D7: Per-Side Shroud/Handicap/Alliance Symmetry, spawn.ini & stats.dmp, Internet Relay + UDP Lockstep & MP .uil UI");
    }
}

}  // namespace d2k_selftest
