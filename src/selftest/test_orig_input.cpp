#include "selftest/test_common.h"

namespace d2k_selftest {

// ---- Roadmap step 10: HandleGameLoopEvents 0x8dc980 input port (src/game/orig_input.*) ----
void run_orig_input_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd) {
    using namespace d2k;
    namespace oi = d2k::originput;
    auto bldg_of_beh = [&](int beh) {
        for (size_t i = 0; i < gd.buildings.size(); ++i) if (gd.buildings[i].behavior == beh) return static_cast<int>(i);
        return -1;
    };
    auto unit_of_beh = [&](int beh, bool armed) {
        for (size_t i = 0; i < gd.units.size(); ++i) {
            const auto& t = gd.units[i];
            if (t.behavior != beh) continue;
            if (armed && (t.primary_weapon < 0 || t.is_infantry != 0)) continue;
            return static_cast<int>(i);
        }
        return -1;
    };
    auto add_bldg = [&](GameWorld& w, uint8_t side, int type, int x, int y) -> int {
        if (type < 0) return 0;
        BuildingEntity b{};
        b.id = w.mission.next_entity_id++;
        b.side = side;
        b.type = static_cast<uint8_t>(type);
        b.tile_x = x;
        b.tile_y = y;
        b.x_fp = (x * 32) << 16;
        b.y_fp = (y * 32 + gd.buildings[type].y_pixel_offset) << 16;
        b.hp = b.max_hp = gd.buildings[type].max_hp;
        b.build_anim_frame = -1;
        w.mission.buildings.push_back(b);
        w.rebuild_occupancy(gd);
        origmove::orig_update_object_indices(w, side);
        w.validate_side_queues_and_prereqs(side, gd);   // 0x4563ef.c:135 0x46be50 (the lists follow the new building)
        return b.id;
    };
    struct Ids { int cy = 0, ref = 0, bar1 = 0, bar2 = 0, ebld = 0, tank = 0, tank2 = 0, harv = 0, mcv = 0, sab = 0, etank = 0, finf = 0; } ids;
    auto make = [&](GameWorld& w) -> bool {
        SkirmishConfig c{};
        c.map_code = "2PLAY1"; c.num_ai = 1; c.start_cash = 20000; c.unit_count = 0;
        c.crates_enabled = false; c.worms_level = 0;
        if (!w.load_skirmish(data_dir, c, gd, nullptr)) return false;
        w.mission.units.clear();
        w.mission.buildings.clear();
        w.mission.events.clear();
        w.spice_blooms.clear();
        w.crates.clear();
        w.shroud_enabled = false;
        for (int s = 0; s < 8; ++s) { w.side_is_human[s] = true; w.mission.ai_sides[s].ai_active = false; }
        w.mission.diplomacy[0][1] = w.mission.diplomacy[1][0] = 1;
        w.mission.diplomacy[0][2] = w.mission.diplomacy[2][0] = 0;   // side 2 allied
        for (int y = 2; y < 50; ++y) {
            for (int x = 2; x < 50; ++x) {
                auto& t = w.mission.at(x, y);
                t.flags = (t.flags & ~0xe001e800u) | 0x0001e000u;
                t.has_concrete = false;
                t.spice_level = 0;
                t.oflags = (t.oflags & ~(0xe001e800u | 0x700000u)) | (t.flags & 0xe001e800u);
            }
        }
        ids.cy = add_bldg(w, 0, bldg_of_beh(2), 4, 4);
        ids.ref = add_bldg(w, 0, bldg_of_beh(4), 9, 4);
        ids.bar1 = add_bldg(w, 0, bldg_of_beh(11), 4, 10);
        ids.bar2 = add_bldg(w, 0, bldg_of_beh(11), 8, 10);
        ids.ebld = add_bldg(w, 1, bldg_of_beh(11), 40, 40);
        auto add_u = [&](uint8_t side, int type, int x, int y) -> int {
            UnitEntity* u = (type >= 0) ? w.spawn_unit(side, type, x, y, gd) : nullptr;
            return u ? u->id : 0;
        };
        ids.tank = add_u(0, unit_of_beh(0, true), 22, 25);
        ids.tank2 = add_u(0, unit_of_beh(0, true), 24, 25);
        ids.harv = add_u(0, gd.special_indices.unit_harvester, 26, 25);
        ids.mcv = add_u(0, gd.special_indices.unit_mcv, 28, 25);
        ids.sab = add_u(0, gd.special_indices.unit_saboteur, 34, 25);
        ids.etank = add_u(1, unit_of_beh(0, true), 23, 21);
        ids.finf = add_u(2, unit_of_beh(0, true), 32, 27);
        w.rebuild_occupancy(gd);
        for (uint8_t s = 0; s < 8; ++s) w.recalc_power(s, gd);
        for (int t = 0; t < 2; ++t) w.step(gd, nullptr);
        w.tick = 5;
        w.pending_orders.clear();
        return true;
    };
    auto sel = [](GameWorld& w, std::initializer_list<int> u_ids, std::initializer_list<int> b_ids = {}) {
        for (auto& u : w.mission.units) u.selected = false;
        for (auto& b : w.mission.buildings) b.selected = false;
        for (int id : u_ids) if (auto* u = w.find_unit(id)) u->selected = true;
        for (int id : b_ids) if (auto* b = w.find_building(id)) b->selected = true;
    };
    auto count_orders = [](const GameWorld& w, OrderType t) {
        int n = 0;
        for (const auto& o : w.pending_orders) if (o.order_type == t) ++n;
        return n;
    };
    const auto hud = HudLayout::compute(1280, 720);
    // screen position of the centre of square (x, y) for camera (cx, cy)
    auto at = [&](int x, int y, int cx, int cy) {
        oi::Frame f{};
        f.mouse_x = x * 32 + 16 - cx;
        f.mouse_y = y * 32 + 16 + hud.view_y0 - cy;
        return f;
    };
    auto bldg_square = [&](const GameWorld& w, int id, int* ox, int* oy) {
        const auto* b = w.find_building(id);
        const uint32_t m = gd.buildings[b->type].impassable_mask;
        for (int i = 0; i < 16; ++i) if ((m >> i) & 1u) { *ox = b->tile_x + (i & 3); *oy = b->tile_y + (i >> 2); return; }
        *ox = b->tile_x; *oy = b->tile_y;
    };

    GameWorld w;
    const bool made = make(w);
    oi::State st{};
    const int cx = 0, cy = 400;   // squares y 13..34 are on screen

    // 1. Cursor tree 0x8dc980.c:91-360
    {
        auto cur = [&](oi::Frame f) { return oi::orig_8dc980_cursor(w, gd, hud, f, cx, cy, st); };
        sel(w, {ids.tank});
        const int c_enemy = cur(at(23, 21, cx, cy));     // .c:251-263: hostile unit, an armed one selected -> 2
        const int c_own = cur(at(24, 25, cx, cy));       // .c:289: own unselected unit -> 5
        const int c_ground = cur(at(30, 30, cx, cy));    // 0x8da5b0 -> 1
        int ex = 0, ey = 0;
        bldg_square(w, ids.ebld, &ex, &ey);
        const int ecx = std::max(0, ex * 32 - 500), ecy = std::max(0, ey * 32 - 300);
        const int c_ebld = oi::orig_8dc980_cursor(w, gd, hud, at(ex, ey, ecx, ecy), ecx, ecy, st);   // .c:327-328 -> 2
        oi::Frame fc = at(30, 30, cx, cy);
        fc.ctrl = true;
        const int c_ctrl_ground = cur(fc);               // .c:293 / 305-306 -> 2
        sel(w, {ids.harv});
        const int c_ctrl_unarmed = cur(fc);              // no armed unit -> 0x8da5b0 -> 1
        int rx = 0, ry = 0;
        bldg_square(w, ids.ref, &rx, &ry);
        int rcy = std::max(0, ry * 32 - 200);
        const int c_ref = oi::orig_8dc980_cursor(w, gd, hud, at(rx, ry, cx, rcy), cx, rcy, st);   // .c:313-316 -> 4
        sel(w, {});
        const int c_none_enemy = cur(at(23, 21, cx, cy));   // .c:172-177: nothing selected, unit square -> 5
        const int c_none_ground = cur(at(30, 30, cx, cy));  // -> 0
        sel(w, {ids.tank});
        oi::set_mouse_mode(w, oi::kModeAirstrike);
        const int c_air = cur(at(30, 30, cx, cy));           // .c:132-133 -> 9
        oi::set_mouse_mode(w, oi::kModeDeathHand);
        const int c_dh = cur(at(30, 30, cx, cy));            // .c:136-137 -> 0x1e
        oi::set_mouse_mode(w, oi::kModeSell);
        int bx = 0, by = 0;
        bldg_square(w, ids.bar1, &bx, &by);
        const int c_sell = oi::orig_8dc980_cursor(w, gd, hud, at(bx, by, cx, 0), cx, 0, st);   // .c:122-128 -> 10
        const int c_nosell = cur(at(30, 30, cx, cy));        // -> 7
        oi::set_mouse_mode(w, oi::kModeRepair);
        w.find_building(ids.bar1)->hp = w.find_building(ids.bar1)->max_hp / 2;
        const int c_rep = oi::orig_8dc980_cursor(w, gd, hud, at(bx, by, cx, 0), cx, 0, st);    // .c:152-157 -> 11
        const int c_norep = cur(at(30, 30, cx, cy));         // -> 8
        oi::set_mouse_mode(w, oi::kModeNormal);
        // only buildings selected (0x4a5830 branch .c:180-195): the selected non-primary barracks -> 0xc
        const auto* b1 = w.find_building(ids.bar1);
        const int np = b1->is_primary ? ids.bar2 : ids.bar1;
        sel(w, {}, {np});
        int px = 0, py = 0;
        bldg_square(w, np, &px, &py);
        const int c_prim = oi::orig_8dc980_cursor(w, gd, hud, at(px, py, cx, 0), cx, 0, st);
        // shroud: units selected -> 1, nothing -> 0 (.c:110-119)
        w.shroud_enabled = true;
        w.mission.at(31, 31).shroud = static_cast<uint8_t>((w.mission.at(31, 31).shroud & 0xf0u) | 1u);
        sel(w, {ids.tank});
        const int c_shr_sel = cur(at(31, 31, cx, cy));
        sel(w, {});
        const int c_shr_none = cur(at(31, 31, cx, cy));
        w.shroud_enabled = false;
        // a box being dragged keeps the cursor (.c:100)
        st.box = true;
        st.cursor = 0x12;
        const int c_box = cur(at(30, 30, cx, cy));
        st.box = false;
        std::printf("  [Info] orig input cursor: enemy=%d own=%d ground=%d ebld=%d ctrl=%d ctrl_unarmed=%d ref=%d none_enemy=%d "
                    "none_ground=%d air=%d dh=%d sell=%d nosell=%d rep=%d norep=%d prim=%d shr=%d/%d box=%d\n",
                    c_enemy, c_own, c_ground, c_ebld, c_ctrl_ground, c_ctrl_unarmed, c_ref, c_none_enemy, c_none_ground,
                    c_air, c_dh, c_sell, c_nosell, c_rep, c_norep, c_prim, c_shr_sel, c_shr_none, c_box);
        check(made && c_enemy == 2 && c_own == 5 && c_ground == 1 && c_ebld == 2 && c_ctrl_ground == 2 &&
                  c_ctrl_unarmed == 1 && c_ref == 4 && c_none_enemy == 5 && c_none_ground == 0 && c_air == 9 &&
                  c_dh == 0x1e && c_sell == 10 && c_nosell == 7 && c_rep == 11 && c_norep == 8 && c_prim == 0xc &&
                  c_shr_sel == 1 && c_shr_none == 0 && c_box == 0x12,
              "Roadmap 10: 0x8dc980 cursor tree (airstrike 9 / Death Hand 0x1e, no range cursor, sell/repair, buildings-only 0xc, shroud, box)");
    }

    // 2. Scrolling 0x8dc980.c:362-463: ScrollRate pixels per 16 ms frame, 1 px edge, cursor combination, lock
    {
        oi::Frame f{};
        f.mouse_in_window = true;
        int sx = 500, sy = 500;
        f.mouse_x = hud.screen_w - 1; f.mouse_y = 300;
        st.cursor = 0;
        oi::orig_8dc980_scroll_frame(w, hud, f, false, false, false, false, 40, 1, sx, sy, st);
        const bool right_ok = sx == 540 && sy == 500 && st.cursor == 0x10;
        f.mouse_x = hud.screen_w - 2;   // the band is 1 px (x >= W - 1)
        oi::orig_8dc980_scroll_frame(w, hud, f, false, false, false, false, 40, 1, sx, sy, st);
        const bool band_ok = sx == 540;
        sx = 0;
        f.mouse_x = 0; st.cursor = 0;
        oi::orig_8dc980_scroll_frame(w, hud, f, false, false, false, false, 40, 1, sx, sy, st);
        const bool left_blocked = sx == 0 && st.cursor == 0x1c;
        sx = 500; sy = 500; f.mouse_x = hud.screen_w - 1; f.mouse_y = 0; st.cursor = 0;
        oi::orig_8dc980_scroll_frame(w, hud, f, false, false, false, false, 40, 1, sx, sy, st);
        const bool diag_ok = sx == 540 && sy == 460 && st.cursor == 0x0f;
        sx = 0; sy = 500; f.mouse_x = 0; f.mouse_y = hud.screen_h - 1; st.cursor = 0;
        oi::orig_8dc980_scroll_frame(w, hud, f, false, false, false, false, 40, 1, sx, sy, st);
        const bool one_axis = sx == 0 && sy == 540 && st.cursor == 0x12;   // .c:417/447: only the vertical arrow
        sx = 500; sy = 500; f.mouse_x = 600; f.mouse_y = 300;
        oi::orig_8dc980_scroll_frame(w, hud, f, false, true, false, false, 20, 1, sx, sy, st);   // NUMPAD2
        const bool key_ok = sy == 520;
        w.scroll_lock_tick = w.tick;   // 0x8eb030.c:44
        oi::orig_8dc980_scroll_frame(w, hud, f, false, true, false, false, 20, 1, sx, sy, st);
        const bool locked = sy == 520 && !oi::camera_unlocked(w);
        w.scroll_lock_tick = 0;
        std::printf("  [Info] orig input scroll: right=%d band=%d left_blocked=%d diag=%d one_axis=%d key=%d lock=%d\n",
                    right_ok, band_ok, left_blocked, diag_ok, one_axis, key_ok, locked);
        check(right_ok && band_ok && left_blocked && diag_ok && one_axis && key_ok && locked,
              "Roadmap 10: 0x8dc980 scroll: ScrollRate px per frame, 1 px edge, diagonal cursors 0xf/0x1c/0x12, NUMPAD keys, DAT_009a0110 lock");
    }

    // 3. Hotkeys 0x8dc980.c:1509-1578 (defaults 0x986170..0x986430)
    {
        int hx = cx, hy = cy;
        auto key = [&](int vk) { return oi::orig_8dc980_hotkey(w, gd, hud, vk, hx, hy, st, nullptr); };
        w.pending_orders.clear();
        sel(w, {ids.harv});
        key(oi::kVkGuard);
        const bool g_unarmed = count_orders(w, OrderType::UnitGuard) == 0;   // 0x4a58b0 gate
        sel(w, {ids.tank, ids.harv});
        key(oi::kVkGuard);
        const bool g_armed = count_orders(w, OrderType::UnitGuard) == 1;
        w.pending_orders.clear();
        key(oi::kVkStop);
        const bool s_ok = count_orders(w, OrderType::UnitStop) == 1 && count_orders(w, OrderType::BuildingStop) == 1;   // 0x459c40: 0x1c then 0x1d
        key(oi::kVkScatter);
        const bool x_ok = count_orders(w, OrderType::UnitScatter) == 1;
        sel(w, {});
        key(oi::kVkSelectAll);   // the whole view, harvesters and MCVs included
        const bool e_ok = w.find_unit(ids.harv)->selected && w.find_unit(ids.mcv)->selected && w.find_unit(ids.tank)->selected &&
                          !w.find_unit(ids.etank)->selected;
        key(oi::kVkRepair);
        key(oi::kVkRepair);
        const bool t_ok = oi::mouse_mode(w) == oi::kModeRepair;   // mode 2, not a toggle
        key(oi::kVkSell);
        const bool y_ok = oi::mouse_mode(w) == oi::kModeSell;
        oi::set_mouse_mode(w, oi::kModeNormal);
        sel(w, {ids.tank});
        key(oi::kVkCenterNext);
        const bool n_ok = !w.find_unit(ids.tank)->selected && w.find_unit(ids.tank2)->selected;
        w.pending_orders.clear();
        sel(w, {}, {ids.bar2});
        key(oi::kVkPrimary);
        const bool p_ok = count_orders(w, OrderType::SetPrimaryBuilding) == 1;
        w.pending_orders.clear();
        std::printf("  [Info] orig input hotkeys: G=%d/%d S=%d X=%d E=%d T=%d Y=%d N=%d P=%d\n",
                    g_unarmed, g_armed, s_ok, x_ok, e_ok, t_ok, y_ok, n_ok, p_ok);
        check(g_unarmed && g_armed && s_ok && x_ok && e_ok && t_ok && y_ok && n_ok && p_ok,
              "Roadmap 10: hotkeys G (armed only) / S / X / E (whole view, all units) / T,Y set mode / N / P");
    }

    // 4. Mouse orders and selection (left release .c:860-1211, right press .c:513-651)
    {
        auto click = [&](oi::Frame f, int ccx, int ccy) {
            oi::orig_8dc980_left_press(hud, f, ccx, ccy, st);
            oi::orig_8dc980_left_release(w, gd, hud, f, f.mouse_x, f.mouse_y, ccx, ccy, st, nullptr);
        };
        w.pending_orders.clear();
        sel(w, {ids.tank});
        click(at(30, 30, cx, cy), cx, cy);
        const bool move_ok = count_orders(w, OrderType::UnitMove) == 1;
        click(at(23, 21, cx, cy), cx, cy);
        const bool atk_ok = count_orders(w, OrderType::UnitAttackUnit) == 1;
        oi::Frame fc = at(30, 30, cx, cy);
        fc.ctrl = true;
        click(fc, cx, cy);
        const bool atg_ok = count_orders(w, OrderType::UnitAttackTile) == 1;
        sel(w, {ids.harv});
        w.pending_orders.clear();
        click(fc, cx, cy);
        const bool atg_unarmed = w.pending_orders.empty();   // .c:1028-1029
        // own unselected unit: select it, no order
        sel(w, {ids.tank});
        click(at(24, 25, cx, cy), cx, cy);
        const bool sel_ok = w.pending_orders.empty() && w.find_unit(ids.tank2)->selected && !w.find_unit(ids.tank)->selected;
        // allied unit: selected (0x4a5a50), no order (.c:1164-1166)
        sel(w, {ids.tank});
        click(at(32, 27, cx, cy), cx, cy);
        const bool ally_ok = w.pending_orders.empty() && w.find_unit(ids.finf)->selected && !w.find_unit(ids.tank)->selected;
        // a selected MCV clicked: deploy that MCV only (.c:1126-1137)
        sel(w, {ids.mcv, ids.tank});
        w.find_unit(ids.mcv)->selected = true;
        click(at(28, 25, cx, cy), cx, cy);
        const bool can_dep = w.can_deploy_mcv(*w.find_unit(ids.mcv), gd);
        const bool dep_ok = can_dep ? (count_orders(w, OrderType::UnitDeploy) == 1 &&
                                       w.pending_orders.back().entity_ids[0] == static_cast<uint16_t>(ids.mcv))
                                    : w.pending_orders.empty();
        w.pending_orders.clear();
        // a selected saboteur below 0xa0 energy: reselected, no order (.c:1152-1153)
        w.find_unit(ids.sab)->cloak_energy = 0x9f;
        sel(w, {ids.sab, ids.tank});
        click(at(34, 25, cx, cy), cx, cy);
        const bool sab_ok = w.pending_orders.empty() && w.find_unit(ids.sab)->selected && !w.find_unit(ids.tank)->selected;
        // box: both sides >= 4 px, world anchor (.c:898-902, 0x4a5ae0 strictly inside)
        sel(w, {ids.harv});
        oi::Frame bp = at(22, 25, cx, cy);
        bp.mouse_x -= 20; bp.mouse_y -= 20;
        oi::orig_8dc980_left_press(hud, bp, cx, cy, st);
        oi::orig_8dc980_left_release(w, gd, hud, bp, bp.mouse_x + 3, bp.mouse_y + 60, cx, cy, st, nullptr);
        const bool thin_is_click = w.find_unit(ids.harv)->selected && !w.find_unit(ids.tank)->selected;
        oi::orig_8dc980_left_press(hud, bp, cx, cy, st);
        oi::orig_8dc980_left_release(w, gd, hud, bp, bp.mouse_x + 40, bp.mouse_y + 40, cx, cy, st, nullptr);
        const bool box_ok = w.find_unit(ids.tank)->selected && !w.find_unit(ids.harv)->selected && !w.find_unit(ids.tank2)->selected;
        // the box anchor is in world pixels: the camera moves between press and release
        sel(w, {});
        oi::orig_8dc980_left_press(hud, bp, cx, cy, st);
        oi::orig_8dc980_left_release(w, gd, hud, bp, bp.mouse_x + 40 - 64, bp.mouse_y + 40, cx + 64, cy, st, nullptr);
        const bool anchor_ok = w.find_unit(ids.tank)->selected && !w.find_unit(ids.tank2)->selected;   // a screen anchor would miss it
        // right press: mode back to 0 and the selection is dropped in the viewport (.c:513-516, 595-598)
        oi::set_mouse_mode(w, oi::kModeSell);
        oi::orig_8dc980_right_press(w, gd, hud, at(30, 30, cx, cy), st, nullptr);
        const bool rp_ok = oi::mouse_mode(w) == oi::kModeNormal && !oi::orig_4a57c0_any_selected_unit(w);
        sel(w, {ids.tank});
        oi::Frame fr{};
        fr.mouse_x = hud.radar_x + hud.radar_w / 2;
        fr.mouse_y = hud.radar_y + hud.radar_h / 2;
        w.pending_orders.clear();
        oi::orig_8dc980_right_press(w, gd, hud, fr, st, nullptr);
        const bool rp_radar = w.pending_orders.empty() && !oi::orig_4a57c0_any_selected_unit(w);   // F6: deselect, no move
        std::printf("  [Info] orig input mouse: move=%d atk=%d atg=%d/%d sel=%d ally=%d dep=%d(%d) sab=%d thin=%d box=%d anchor=%d rp=%d/%d\n",
                    move_ok, atk_ok, atg_ok, atg_unarmed, sel_ok, ally_ok, dep_ok, can_dep, sab_ok, thin_is_click, box_ok,
                    anchor_ok, rp_ok, rp_radar);
        check(move_ok && atk_ok && atg_ok && atg_unarmed && sel_ok && ally_ok && dep_ok && sab_ok && thin_is_click && box_ok &&
                  anchor_ok && rp_ok && rp_radar,
              "Roadmap 10: left release orders / selection, deploy only the clicked unit, box >= 4 px both ways + world anchor, right press deselects (radar too)");
    }

    // 5. Teams and bookmarks while held (.c:1579-1687), sidebar keys (.c:464-491), CanSetPrimary jump table
    {
        oi::Frame f{};
        std::array<bool, 4> bm{};
        std::array<bool, 10> tm{};
        int hx = 0, hy = 0;
        sel(w, {ids.tank, ids.tank2});
        f.ctrl = true;
        tm[1] = true;
        oi::orig_8dc980_held_keys_frame(w, gd, hud, f, bm, tm, hx, hy, st, nullptr);
        f.ctrl = false;
        tm[1] = false;
        oi::orig_8dc980_held_keys_frame(w, gd, hud, f, bm, tm, hx, hy, st, nullptr);
        sel(w, {ids.harv});
        tm[1] = true;
        oi::orig_8dc980_held_keys_frame(w, gd, hud, f, bm, tm, hx, hy, st, nullptr);
        const bool recall_ok = w.find_unit(ids.tank)->selected && w.find_unit(ids.tank2)->selected && !w.find_unit(ids.harv)->selected &&
                               st.team_latch[1] == 1;
        tm[1] = false;
        sel(w, {ids.harv});
        tm[5] = true;
        oi::orig_8dc980_held_keys_frame(w, gd, hud, f, bm, tm, hx, hy, st, nullptr);
        const bool empty_keeps = w.find_unit(ids.harv)->selected;   // 0x46cb40 returns 0, no change
        tm[5] = false;
        hx = 100; hy = 200;
        f.ctrl = true;
        bm[0] = true;
        oi::orig_8dc980_held_keys_frame(w, gd, hud, f, bm, tm, hx, hy, st, nullptr);
        f.ctrl = false;
        hx = 0; hy = 0;
        oi::orig_8dc980_held_keys_frame(w, gd, hud, f, bm, tm, hx, hy, st, nullptr);
        const bool bm_ok = hx == 100 && hy == 200;
        bm[0] = false;
        bm[1] = true;
        hx = 300; hy = 300;
        oi::orig_8dc980_held_keys_frame(w, gd, hud, f, bm, tm, hx, hy, st, nullptr);
        const bool bm_unsaved = hx == 0 && hy == 0;   // bss 0x51645c..: never-saved bookmarks are (0, 0)
        // sidebar: VK_DOWN held moves both columns one row per frame while they can move
        w.sidebar_mode = SidebarMode::Main;
        w.buildable_buildings.assign(static_cast<size_t>(hud.icon_rows + 3), 0);
        w.buildable_units.assign(static_cast<size_t>(hud.icon_rows - 1), 0);
        w.bldg_scroll = 0;
        w.unit_scroll = 0;
        st.key_down_held = true;
        for (int i = 0; i < 5; ++i) oi::orig_8dc980_sidebar_frame(w, hud, st);
        st.key_down_held = false;
        const bool sb_ok = w.bldg_scroll == 3 && w.unit_scroll == 0;
        st.wheel_up = true;
        oi::orig_8dc980_sidebar_frame(w, hud, st);
        const bool wheel_ok = w.bldg_scroll == 2 && !st.wheel_up;
        // 0x4432f0 jump table 0x44335c: behaviour 10 (Atreides High Tech Factory) cannot be primary
        GameWorld pw;
        make(pw);
        const int htf = bldg_of_beh(10);
        const int h1 = add_bldg(pw, 0, htf, 30, 10);
        add_bldg(pw, 0, htf, 34, 10);
        const bool beh10_ok = (htf < 0) || !pw.can_set_primary_building(h1, gd);
        std::printf("  [Info] orig input held: recall=%d empty=%d bm=%d unsaved=%d sidebar=%d wheel=%d beh10=%d\n",
                    recall_ok, empty_keeps, bm_ok, bm_unsaved, sb_ok, wheel_ok, beh10_ok);
        check(recall_ok && empty_keeps && bm_ok && bm_unsaved && sb_ok && wheel_ok && beh10_ok,
              "Roadmap 10: teams / bookmarks per frame, sidebar VK_DOWN + wheel (both columns), CanSetPrimary without behaviour 10");
    }
}

}  // namespace d2k_selftest
