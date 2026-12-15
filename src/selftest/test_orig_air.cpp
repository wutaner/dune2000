#include "selftest/test_common.h"

namespace d2k_selftest {

// ---- Self-tests for aircraft and sandworms (roadmap 6c, src/game/orig_air.*) ----
void run_orig_air_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd) {
    using namespace d2k;
    auto make_world = [&](GameWorld& w, int worms) {
        SkirmishConfig c{};
        c.map_code = "2PLAY1";
        c.num_ai = 1;
        c.start_cash = 5000;
        c.unit_count = 0;
        c.crates_enabled = false;
        c.worms_level = worms;
        if (!w.load_skirmish(data_dir, c, gd, nullptr)) return false;
        w.mission.units.clear();
        w.mission.buildings.clear();
        w.mission.events.clear();
        w.spice_blooms.clear();
        w.crates.clear();
        w.shroud_enabled = false;
        for (int s = 0; s < 8; ++s) w.side_is_human[s] = true;   // no AI acts on these test objects
        for (int y = 2; y < 44; ++y) {
            for (int x = 2; x < 44; ++x) {
                auto& t = w.mission.at(x, y);
                t.flags = (t.flags & ~0xe001e800u) | 0x0001e000u;
                t.has_concrete = false;
                t.spice_level = 0;
                t.oflags = (t.oflags & ~(0xe001e800u | 0x700000u)) | (t.flags & 0xe001e800u);
            }
        }
        w.mission.update_spice_tiles();
        w.rebuild_occupancy(gd);
        return true;
    };
    auto add_bldg = [&](GameWorld& w, uint8_t side, int type, int x, int y, bool primary = false) -> int {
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
        b.is_primary = primary;
        w.mission.buildings.push_back(b);
        w.rebuild_occupancy(gd);
        origmove::orig_update_object_indices(w, side);
        w.validate_side_queues_and_prereqs(side, gd);   // 0x4563ef.c:135 0x46be50 (the lists follow the new building)
        return b.id;
    };
    auto idle_carryall = [&](GameWorld& w, uint8_t side, int x, int y) -> int {
        const int ci = origair::orig_455870_add_unit(w, gd, side, gd.special_indices.unit_carryall, x, y, x, y);
        if (ci < 0) return 0;
        auto& ca = w.mission.units[static_cast<size_t>(ci)];
        ca.x_fp = (x * 32 + 16) << 16; ca.y_fp = (y * 32 + 16) << 16;
        ca.bf_x = ca.bt_x = ca.dest_x = static_cast<uint8_t>(x);
        ca.bf_y = ca.bt_y = ca.dest_y = static_cast<uint8_t>(y);
        ca.st = OrigState::Idle;
        return ca.id;
    };

    // 1. 0x44b090 tables: ftol(fsin/fcos(fl53(fl53(d * 6.283185308) * 0.03125)) * k * 0x800) under _PC_53; the
    //    checksum and samples come from an independent mpmath model of the same expression.
    {
        int64_t chk = 0;
        for (uint32_t d = 0; d < 32; ++d) {
            int64_t v = 0, c7 = 0;
            for (uint32_t k = 0; k < 512; ++k) {
                v += static_cast<int64_t>(origair::orig_6e9840(d, k)) * static_cast<int64_t>(k + 1);
                c7 += static_cast<int64_t>(origair::orig_704a98(d, k)) * static_cast<int64_t>(k + 3);
            }
            chk += (v + 7 * c7) * static_cast<int64_t>(d + 1);
        }
        const bool samples = origair::orig_6e9840(1, 240) == 95890 && origair::orig_6e9840(5, 108) == 183907 &&
                             origair::orig_6e9840(13, 255) == 290140 && origair::orig_6e9840(30, 511) == -400488 &&
                             origair::orig_704a98(1, 240) == 482075 && origair::orig_704a98(5, 108) == 122883 &&
                             origair::orig_704a98(13, 255) == -434226 && origair::orig_704a98(30, 511) == 966865 &&
                             origair::orig_704a98(0, 100) == 100 * 0x800 && origair::orig_6e9840(16, 200) == 0 &&
                             origair::orig_704a98(8, 511) == 0;
        check(chk == -25206715166402LL && samples, "orig 0x44b090 sin/cos tables bit-exact (x87 PC53 model, 32x512 checksum)");
    }

    // 2. 0x494fd0: +0x55 = Angle4096(x - gx, gy - y) >> 7 (disasm 0x4953a8-0x4953b6, no +64 rounding); the
    //    move uses +0x54 (turned one step by 0x4954b0) and the 0x6e9840 entry of (speed & 0x7ffffff) >> 11.
    {
        GameWorld w;
        bool ok = make_world(w, 0);
        // pick an offset where rounding would differ (angle & 0x7f >= 0x40)
        int ox = 0, oy = 0;
        uint32_t ang = 0;
        for (int dx = 40; dx <= 200 && ox == 0; dx += 7) {
            for (int dy = 10; dy <= 200; dy += 5) {
                const uint32_t a = angle4096_vec(dx, -dy);   // = 0x49e160(-dx, -dy)
                if ((a & 0x7fu) >= 0x40u) { ox = dx; oy = dy; ang = a; break; }
            }
        }
        const int ci = origair::orig_455870_add_unit(w, gd, 0, gd.special_indices.unit_carryall, 20, 20, 20, 20);
        ok = ok && ci >= 0 && ox != 0;
        if (ok) {
            auto& a = w.mission.units[static_cast<size_t>(ci)];
            // the goal square (20, 20) has its centre at 656 px; the aircraft is (-ox, +oy) px away from it
            a.x_fp = (656 - ox) << 16;
            a.y_fp = (656 + oy) << 16;
            a.bf_x = a.bt_x = static_cast<uint8_t>((656 - ox) >> 5);
            a.bf_y = a.bt_y = static_cast<uint8_t>((656 + oy) >> 5);
            a.dest_x = 20; a.dest_y = 20;
            a.facing = static_cast<uint8_t>(ang >> 7);   // already facing it: no turn this call
            a.move_turn_cd = 0;
            a.uflags &= ~0xb00u;                         // no slowdown
            const int32_t x0 = a.x_fp, y0 = a.y_fp;
            origair::orig_494fd0_move_air(w, gd, nullptr, ci, false);
            const auto& b = w.mission.units[static_cast<size_t>(ci)];
            const uint32_t k = (static_cast<uint32_t>(gd.units[b.type].speed_fp) & 0x7ffffffu) >> 11;
            ok = ok && b.turret_facing == static_cast<uint8_t>(ang >> 7) &&
                 b.turret_facing != static_cast<uint8_t>(((ang + 64u) >> 7) & 31u) &&
                 b.x_fp == x0 + origair::orig_6e9840(b.facing, k) && b.y_fp == y0 - origair::orig_704a98(b.facing, k) &&
                 (b.uflags & 0x400u) != 0 && b.bf_x == static_cast<uint8_t>((b.x_fp >> 16) >> 5) &&
                 (w.mission.at(b.bf_x, b.bf_y).oflags & 0x800000u) != 0;
        }
        check(ok, "orig 0x494fd0: heading +0x55 = Angle4096 >> 7 (truncated), table step along +0x54, 0x800000 tile bit");
    }

    // 3. Airstrike origin 0x46cf10 (480x380 view centred on the primary construction yard, clamped, >> 5) and
    //    0x49e770: three ornithopters at the map edge (extra 0 / 3 / 6 squares), +0x29 = 12, 0x10800, state 7.
    {
        GameWorld w;
        bool ok = make_world(w, 0);
        int cy_type = -1;
        for (size_t i = 0; i < gd.buildings.size(); ++i) {
            if (gd.buildings[i].behavior == 2) { cy_type = static_cast<int>(i); break; }
        }
        ok = ok && cy_type >= 0;
        if (ok) {
            add_bldg(w, 0, cy_type, 30, 30, true);
            const auto& bt = gd.buildings[static_cast<size_t>(cy_type)];
            // disasm 0x46cfcb-0x46cff0: image +0x0c (offset y) of body frame 0, else of the foundation image
            const auto* img = gd.building_body[static_cast<size_t>(bt.art_group)][0]
                                  ? gd.building_body[static_cast<size_t>(bt.art_group)][0]
                                  : gd.building_foundation[static_cast<size_t>(bt.art_group)];
            const int h = img ? img->offset_y : 0;
            const int ex = std::min(std::max(30 * 32 - 240, 0), w.mission.width * 32 - 481);
            const int ey = std::min(std::max((30 * 32 + bt.y_pixel_offset - h / 2) - 190, 0), w.mission.height * 32 - 381);
            int gx = 0, gy = 0;
            origair::orig_46cf10_airstrike_origin(w, gd, 0, &gx, &gy);
            ok = ok && gx == ex && gy == ey;
            charge_special(w, 0, gd.special_indices.unit_ornithopter, gd);   // order 0x30 consumes the done slot
            w.apply_order(origorders::pack_45a440_special(0, 9, 12, 14), gd, nullptr);
            ok = ok && w.economy[0].unit_queues[6].building_type == -1 && air_count(w, 9, &gd) == 3;
            int n = 0;
            for (const auto& o : w.mission.units) {
                if ((o.uflags & 0x40u) == 0 || o.type != gd.special_indices.unit_ornithopter) continue;
                int sx = gx >> 5, sy = gy >> 5;
                origair::orig_49e6b0_edge(w, &sx, &sy, n * 3);
                ok = ok && o.x_fp == (static_cast<int16_t>(sx) << 21) && o.y_fp == (static_cast<int16_t>(sy) << 21) &&
                     o.f29 == 12 && (o.uflags & 0x10800u) == 0x10800u && o.z_fp == 0x3c0000 &&
                     o.st == OrigState::Move && o.dest_x == 12 && o.dest_y == 14;
                ++n;
            }
            ok = ok && n == 3;
        }
        check(ok, "orig airstrike: 0x46cf10 origin (primary CY, 480x380 view), 0x49e770 three ornithopters from the edge");
    }

    // 4. Death Hand 0x49e860 / 0x494cd0: made at the palace square + template +0x62/+0x63, 20-tick delay
    //    (0x200000), north to y < -2 squares, then x = goal square * 32 (left edge) and south; it bursts when
    //    y >= goal square * 32 (top edge): 40 bomblets of the template weapon from the missile's own position.
    {
        GameWorld w;
        bool ok = make_world(w, 0);
        add_bldg(w, 1, 57, 10, 30);
        charge_special(w, 1, gd.special_indices.unit_death_hand, gd);
        w.apply_order(origorders::pack_45a440_special(1, 10, 20, 22), gd, nullptr);   // 0x457810.c:670-691
        const bool fired = w.economy[1].unit_queues[9].building_type == -1;
        const auto* dh = first_air(w, 10, gd);
        const int dh_id = dh ? dh->id : 0;
        const auto& pbt = gd.buildings[57];
        ok = ok && fired && dh && (dh->uflags & 0x220040u) == 0x220040u && dh->f29 == 0x14 &&
             (dh->x_fp >> 16) == 10 * 32 + 16 + pbt.raw_60[2] && dh->z_fp == 0x3c0000 && dh->st == OrigState::Move;
        const int gx = dh ? dh->dest_x : 0, gy = dh ? dh->dest_y : 0;
        bool turned_ok = false, burst_ok = false;
        int turned_tick = -1;
        for (int t = 0; t < 400 && !burst_ok; ++t) {
            const auto* pre = w.find_unit(dh_id);
            const int32_t px_before = pre ? pre->x_fp : 0;
            const int32_t py_before = pre ? pre->y_fp : 0;
            const size_t nproj = w.projectiles.size();
            w.step(gd, nullptr);
            const UnitEntity* d = nullptr;
            for (const auto& u : w.mission.units) if (u.id == dh_id) d = &u;
            if (!d) break;
            if (turned_tick < 0 && d->facing == 0x10) {
                turned_tick = t;
                turned_ok = d->x_fp == static_cast<int32_t>(static_cast<uint32_t>(gx) << 21) &&
                            ((py_before + ((py_before >> 31) & 0x1f)) >> 5) / 65536 >= -2;
            }
            if ((d->uflags & 0x8000u) != 0) {
                const uint32_t k = (static_cast<uint32_t>(d->move_speed_fp) & 0x7ffffffu) >> 11;
                const int32_t bx = px_before + origair::orig_6e9840(0x10, k);
                const int32_t by = py_before - origair::orig_704a98(0x10, k);
                int bombs = 0, waiting = 0;
                bool from_missile = true;
                for (size_t i = nproj; i < w.projectiles.size(); ++i) {
                    const auto& p = w.projectiles[i];
                    if (p.weapon_id != static_cast<uint8_t>(gd.units[24].primary_weapon)) continue;
                    ++bombs;
                    // a bomblet still in its 0..7-tick delay has not moved yet (step_projectiles ran after the burst)
                    if (p.delay_ticks > 7) from_missile = false;
                    if (p.delay_ticks > 0) {
                        ++waiting;
                        if ((p.x_fp >> 16) != (bx >> 16) || (p.y_fp >> 16) != (by >> 16)) from_missile = false;
                    }
                }
                std::printf("  [Info] orig DH burst: st=%x bombs=%d from=%d by=%d top=%d pyb=%d\n", d->st, bombs, from_missile ? 1 : 0, by >> 16, gy * 32, py_before >> 16);
                burst_ok = d->st == OrigState::Dying && bombs == 40 && from_missile && waiting > 0 &&
                           by >= static_cast<int32_t>(static_cast<uint32_t>(gy) << 21) &&
                           py_before < static_cast<int32_t>(static_cast<uint32_t>(gy) << 21);
                break;
            }
        }
        std::printf("  [Info] orig DH: fired=%d turned=%d(t=%d) burst=%d goal=(%d,%d)\n", ok ? 1 : 0, turned_ok ? 1 : 0, turned_tick,
                    burst_ok ? 1 : 0, gx, gy);
        check(ok && turned_ok && burst_ok, "orig Death Hand 0x494cd0: launch delay, turn over the goal column (x = sq*32), burst at the top edge, 40 bomblets from the missile");
    }

    // 5. Carryall full trip (0x8daa40 / 0x46cd00 / 0x46ce00 / states 7, 0x15, 0x16, 0x13 / drop 0x49886b): a full
    //    harvester far from its refinery waits in 0x12, the idle carryall picks it up, carries it and drops it on
    //    the queue's drop square, the harvester gets its state back and unloads.
    {
        GameWorld w;
        bool ok = make_world(w, 0);
        const int ref_id = add_bldg(w, 0, 20, 8, 8);
        const int ca_id = idle_carryall(w, 0, 12, 10);
        auto* hv = w.spawn_unit(0, 8, 36, 30, gd);
        const int hv_id = hv ? hv->id : 0;
        if (hv) {
            hv->f29 = 7;
            hv->spice_carried = 700;
            hv->home_refinery_id = ref_id;
            hv->order = UnitOrder::HarvestReturn;
        }
        bool saw_wait = false, saw_assigned = false, saw_carried = false, followed = true, saw_drop = false;
        uint8_t drop_x = 0, drop_y = 0;
        int drop_tick = -1;
        const int32_t harv0 = w.economy[0].total_harvested;
        for (int t = 0; t < 2500 && ok; ++t) {
            w.step(gd, nullptr);
            const auto* h = w.find_unit(hv_id);
            const auto* c = w.find_unit(ca_id);
            if (!h || !c) { ok = false; break; }
            if (h->st == OrigState::WaitCarryall) saw_wait = true;
            if ((c->uflags & 0x200u) != 0 && c->target_entity_id == hv_id && w.economy[0].carryall_queue[c->f29 & 31u].status == 2) {
                saw_assigned = true;
                drop_x = w.economy[0].carryall_queue[c->f29 & 31u].to_x;
                drop_y = w.economy[0].carryall_queue[c->f29 & 31u].to_y;
            }
            if (h->st == OrigState::Carried && (h->uflags & 0x100u) != 0 && h->airlifted) {
                saw_carried = true;
                if (h->x_fp != c->x_fp || h->y_fp != c->y_fp || h->z_fp != c->z_fp - 0xa0000 || h->facing != c->facing) followed = false;
            }
            if (saw_carried && !saw_drop && (h->uflags & 0x100u) == 0) {
                saw_drop = true;
                drop_tick = t;
                // SetState(passenger, +0x26 = 0xd); the harvester may already have docked (0xe) in its own update
                ok = ok && (h->st == OrigState::HarvestD || h->st == OrigState::HarvestE) && h->z_fp == 0 && !h->airlifted &&
                     (c->uflags & 0x100u) == 0 &&
                     c->st == OrigState::Ascend && w.economy[0].carryall_queue[c->f29 & 31u].status == 0 &&
                     h->bf_x == c->bf_x && h->bf_y == c->bf_y;
            }
            if (saw_drop && (t % 100) == 0) std::printf("  [Info] orig carryall post: t=%d st=%x f1e=%d fac=%d f25=%d ref58=%d\n", t, h->st, h->f1e, h->facing, h->f25, h->ref58);
            if (saw_drop && w.economy[0].total_harvested > harv0) break;
        }
        const auto* c = w.find_unit(ca_id);
        if (const auto* h = w.find_unit(hv_id)) std::printf("  [Info] orig carryall harv: st=%x bf=%d,%d dest=%d,%d f29=%d ok=%d inv=%d\n", h->st, h->bf_x, h->bf_y, h->dest_x, h->dest_y, h->f29, ok ? 1 : 0, w.verify_occupancy_invariants(gd) ? 1 : 0);
        std::printf("  [Info] orig carryall trip: wait=%d assigned=%d carried=%d follow=%d drop=%d(t=%d,to=%d,%d) unloaded=%d\n",
                    saw_wait ? 1 : 0, saw_assigned ? 1 : 0, saw_carried ? 1 : 0, followed ? 1 : 0, saw_drop ? 1 : 0, drop_tick,
                    drop_x, drop_y, w.economy[0].total_harvested > harv0 ? 1 : 0);
        check(ok && saw_wait && saw_assigned && saw_carried && followed && saw_drop && w.economy[0].total_harvested > harv0 &&
                  c && (c->uflags & 0x300u) == 0 && w.verify_occupancy_invariants(gd),
              "orig carryall: queue request (0x12), pickup at 10 px, carried unit follows (tail), drop restores 0xd, harvester unloads");
    }

    // 6. Starport: 0x457140 record due after StarportFrigateDelay; 0x46def0 frigate (0x8000b00) to the pad
    //    (x >> 21) + 1, (y >> 21) - 2; 0x8dc590 every 8 ticks: units in state 0x1a with 0x40000 (0xc0000 last)
    //    and +0x2e = record; frigate leaves with 0x4000, +0x262a5 and +0x24540 cleared. No starport: refund.
    {
        GameWorld w;
        bool ok = make_world(w, 0);
        const int sp_id = add_bldg(w, 0, 46, 16, 20, true);
        auto& ec = w.economy[0];
        ec.cash = 10000;
        ec.starport_stock[9] = 3; ec.starport_prices[9] = 700;
        ec.starport_stock[5] = 3; ec.starport_prices[5] = 300;
        ok = ok && w.starport_add_to_basket_for(0, 9, gd, nullptr) && w.starport_add_to_basket_for(0, 5, gd, nullptr);
        const uint32_t t_buy = w.tick;
        ok = ok && w.starport_purchase_basket_for(0, gd, nullptr) && ec.deliveries[0].active == 1 && ec.deliveries[0].mode == 2 &&
             ec.deliveries[0].due == t_buy + static_cast<uint32_t>(gd.vars.starport_frigate_delay) &&
             ec.deliveries[0].units[0] == 5 && ec.deliveries[0].units[1] == 9 && ec.deliveries[0].units[2] == 0xff &&
             ec.frigate_inbound == 1 && ec.starport_basket_cost == 1000 && w.starport_basket_total(0) == 0;
        ec.deliveries[0].due = w.tick + 1;
        int fr_id = 0;
        bool fr_ok = false, units_ok = true, left_ok = false;
        int delivered = 0;
        const auto* spb = w.find_building(sp_id);
        const int pad_x = ((spb->tile_x * 32) >> 5) + 1;
        const int pad_y = ((spb->tile_y * 32 + gd.buildings[46].y_pixel_offset) >> 5) - 2;
        for (int t = 0; t < 1500 && ok; ++t) {
            w.step(gd, nullptr);
            if (fr_id == 0) {
                if (const auto* f = first_air(w, 8, gd)) {
                    fr_id = f->id;
                    fr_ok = (f->uflags & 0x8000b00u) == 0x8000b00u && f->dest_x == pad_x && f->dest_y == pad_y &&
                            f->stationary_ticks == 0 && f->st == OrigState::Move && ec.deliveries[0].launched == 1;
                }
            }
            for (const auto& u : w.mission.units) {
                if (!u.alive || (u.uflags & 0x40u) != 0 || (u.uflags & 0x40000u) == 0 || u.side != 0) continue;
                if (u.fired_ago == 0xee) continue;   // counted (test marker in an otherwise unused moment)
            }
            int now = 0;
            for (const auto& u : w.mission.units) {
                if (u.alive && (u.uflags & 0x40u) == 0 && (u.uflags & 0x40000u) != 0 && u.side == 0) {
                    ++now;
                    if (u.deviate_timer != 0) units_ok = false;
                }
            }
            if (now > delivered) {
                delivered = now;
                const auto& nu = w.mission.units.back();
                if (nu.st != OrigState::RepairPad1A && nu.st != OrigState::Nudge) units_ok = false;
                if (delivered == 2 && (nu.uflags & 0xc0000u) != 0xc0000u) units_ok = false;
            }
            const UnitEntity* f = nullptr;
            for (const auto& u : w.mission.units) if (u.id == fr_id) f = &u;
            if (fr_id != 0 && f && (f->uflags & 0x4000u) != 0 && !left_ok) {
                left_ok = ec.frigate_inbound == 0 && ec.starport_basket_cost == 0 && ec.deliveries[0].active == 0;
            }
            if (fr_id != 0 && !f) break;   // flew off the map, state 0x11 ended
        }
        // no starport at purchase time: 0x457140 -> 0x46eac0 refund
        GameWorld w2;
        bool refund_ok = make_world(w2, 0);
        w2.economy[0].cash = 5000;
        w2.economy[0].starport_stock[9] = 1; w2.economy[0].starport_prices[9] = 700;
        add_bldg(w2, 0, 46, 16, 20, true);
        refund_ok = refund_ok && w2.starport_add_to_basket_for(0, 9, gd, nullptr);
        const int32_t funds_mid = w2.economy[0].available_funds();
        for (auto& b : w2.mission.buildings) b.alive = false;
        w2.starport_purchase_basket_for(0, gd, nullptr);
        refund_ok = refund_ok && w2.economy[0].starport_basket_cost == 0 && w2.economy[0].available_funds() == funds_mid + 700 &&
                    w2.economy[0].deliveries[0].active == 0;
        std::printf("  [Info] orig starport: rec=%d frigate=%d delivered=%d units=%d left=%d refund=%d\n", ok ? 1 : 0, fr_ok ? 1 : 0,
                    delivered, units_ok ? 1 : 0, left_ok ? 1 : 0, refund_ok ? 1 : 0);
        check(ok && fr_ok && delivered == 2 && units_ok && left_ok && refund_ok,
              "orig starport: 0x457140 record + delay, 0x46def0 frigate to (x+1, y-2), 0x8dc590 unload into 0x1a, refund without starport");
    }

    // 7. Lockstep: two peers apply the same orders (starport purchase, airstrike, Death Hand) with worms on; the
    //    sync CRC (aircraft, carryall queue, delivery records included) agrees on every tick.
    {
        auto run = [&](GameWorld& w) {
            if (!make_world(w, 2)) return false;
            add_bldg(w, 0, 46, 16, 20, true);
            add_bldg(w, 0, 20, 8, 8);
            add_bldg(w, 1, 57, 30, 30);
            w.economy[0].starport_stock[9] = 3; w.economy[0].starport_prices[9] = 700;
            w.economy[0].cash = 20000;
            w.economy[0].unit_queues[6].progress = GameWorld::kAirstrikeMax;
            w.economy[1].unit_queues[9].progress = GameWorld::kSuperweaponMax;
            w.is_multiplayer = true;
            auto ord = [&](OrderType ot, uint8_t side, uint16_t e0, uint16_t tx, uint16_t ty, uint32_t at) {
                SimOrder o{};
                o.order_type = ot; o.side = side; o.unit_count = 1; o.entity_ids[0] = e0;
                o.target_x = tx; o.target_y = ty; o.exec_tick = at; o.order_seq = at;
                w.enqueue_order(o);
            };
            ord(OrderType::StarportPick, 0, 9, 0, 0, 3);
            ord(OrderType::StarportPurchase, 0, 0, 0, 0, 4);
            ord(OrderType::SpecialWeapon, 0, 9, 30, 30, 20);
            ord(OrderType::SpecialWeapon, 1, 10, 8, 8, 40);
            return true;
        };
        GameWorld a, b;
        bool ok = run(a) && run(b);
        bool same = true;
        int air_seen = 0;
        for (int t = 0; t < 2500 && ok; ++t) {
            if (t < 45) {   // the special-weapon charges (no High Tech factory: DoIconBuild would clear slot 6)
                for (GameWorld* pw : {&a, &b}) {
                    // done slots of the special types (order 0x30 consumes slots by type behaviour, 0x457810.c:655-668)
                    if (t < 21) charge_special(*pw, 0, gd.special_indices.unit_ornithopter, gd);
                    charge_special(*pw, 1, gd.special_indices.unit_death_hand, gd);
                }
            }
            a.step(gd, nullptr);
            b.step(gd, nullptr);
            if (a.compute_sync_crc32() != b.compute_sync_crc32()) { same = false; break; }
            air_seen = std::max(air_seen, air_count(a));
        }
        std::printf("  [Info] orig lockstep: ok=%d same=%d air=%d\n", ok ? 1 : 0, same ? 1 : 0, air_seen);
        check(ok && same && air_seen >= 4, "orig aircraft lockstep: identical orders on two peers give the same sync CRC every tick");
    }
}

}  // namespace d2k_selftest
