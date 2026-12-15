#include "selftest/test_common.h"

namespace d2k_selftest {

// ---- Self-tests for the ported movement core (src/game/orig_move.*, roadmap 5c) ----
void run_orig_move_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd) {
    using namespace d2k::origmove;
    // Flat passable world on 2PLAY1 (terrain written into both our flags and the original CTile word).
    auto flat_world = [&](d2k::GameWorld& w) {
        d2k::SkirmishConfig c{};
        c.map_code = "2PLAY1";
        c.crates_enabled = false;
        c.worms_level = 0;
        c.unit_count = 0;
        w.load_skirmish(data_dir, c, gd, nullptr);
        w.mission.units.clear();
        w.mission.buildings.clear();
        w.spice_blooms.clear();
        w.shroud_enabled = false;
        for (int y = 0; y < w.mission.height; ++y) {
            for (int x = 0; x < w.mission.width; ++x) {
                auto& t = w.mission.at(x, y);
                t.flags = 0x1E000u;
                t.oflags = (t.oflags & ~0xe071e800u) | 0x1E000u;
                t.spice_level = 0;
                t.has_concrete = false;
            }
        }
    };
    auto wall = [](d2k::GameWorld& w, int x, int y) {
        auto& t = w.mission.at(x, y);
        t.flags = 0u;
        t.oflags &= ~0xe001e800u;
    };
    auto add_b = [&](d2k::GameWorld& w, uint8_t side, int type, int bx, int by) -> int {
        d2k::BuildingEntity b{};
        b.id = w.mission.next_entity_id++;
        b.side = side;
        b.type = static_cast<uint8_t>(type);
        b.tile_x = bx;
        b.tile_y = by;
        b.x_fp = (bx * 32) << 16;
        b.y_fp = (by * 32 + gd.buildings[type].y_pixel_offset) << 16;
        b.hp = b.max_hp = gd.buildings[type].max_hp;
        w.mission.buildings.push_back(b);
        return b.id;
    };

    // 0. TurnTurret 0x493f40 stores the wanted direction in +0x56 on every call (disasm 0x493f60), also
    //    when the turret already points there and while the turn delay counts down; only +0x08 & 0x8000
    //    units (turret follows the body) skip it. 0x494210 compares +0x55 with +0x56.
    {
        int turret_type = -1;
        for (size_t t = 0; t < gd.units.size(); ++t) {
            if (gd.units[t].has_independent_turret != 0 && (gd.units[t].default_unit_flags & 0x8000u) == 0) {
                turret_type = static_cast<int>(t);
                break;
            }
        }
        bool ok = turret_type >= 0;
        if (ok) {
            d2k::UnitEntity u{};
            u.type = static_cast<uint8_t>(turret_type);
            u.turret_facing = 3;
            u.idle_turret_goal = 3;
            u.turret_turn_cd = 2;
            orig_493f40_turn_turret(u, 9, gd);                        // delay running: no turn, +0x56 = 9
            ok = u.idle_turret_goal == 9 && u.turret_facing == 3 && u.turret_turn_cd == 1;
            orig_493f40_turn_turret(u, 3, gd);                        // already facing: +0x56 = 3
            ok = ok && u.idle_turret_goal == 3;
        }
        check(ok, "orig 0x493f40 TurnTurret: +0x56 = wanted direction on every call (disasm 0x493f60)");
    }
    // 0b. UpdateBullet 0x49be60 homing (+0x04 & 0x20): the wanted direction is 0x49e160(x - tx, ty - y) / 128,
    //     angle 0 when the bullet sits on the target pixel; with the target square within sqrt(7) it turns at
    //     once (bVar4 = 0x20), so a missile on its target pixel faces direction 0 before it goes off.
    {
        d2k::GameWorld w;
        flat_world(w);
        int hw = -1;
        for (size_t k = 0; k < gd.weapons.size(); ++k) {
            if ((gd.weapons[k].flags & 0x20u) != 0) { hw = static_cast<int>(k); break; }
        }
        bool ok = hw >= 0;
        if (ok) {
            d2k::Projectile p;
            p.side = 0;
            p.weapon_id = static_cast<uint8_t>(hw);
            p.flags = gd.weapons[static_cast<size_t>(hw)].flags;
            p.x_fp = p.target_x_fp = (20 * 32 + 16) << 16;
            p.y_fp = p.target_y_fp = (20 * 32 + 16) << 16;
            p.dir = 10;
            p.frame = 10;
            p.ticks_left = 5;
            w.projectiles.push_back(p);
            w.step_projectile_one(0, gd, nullptr, -1);
            ok = !w.projectiles.empty() && w.projectiles[0].dir == 0;
        }
        check(ok, "orig 0x49be60 homing: zero vector to the target -> direction 0 (0x49e160 returns 0)");
    }
    // 1. Small originals: 0x45e020 tile direction (multiple of 4) and the 0x46bd40/0x46bdb0 index pool.
    {
        bool ok = orig_45e020_dir(5, 5, 6, 5) == 8 && orig_45e020_dir(5, 5, 6, 6) == 12 && orig_45e020_dir(5, 5, 5, 4) == 0 &&
                  orig_45e020_dir(5, 5, 4, 4) == 28 && orig_45e020_dir(5, 5, 4, 6) == 20;
        for (int dy = -3; dy <= 3; ++dy)
            for (int dx = -3; dx <= 3; ++dx)
                if ((dx || dy) && (orig_45e020_dir(10, 10, 10 + dx, 10 + dy) & 3u) != 0) ok = false;
        d2k::GameWorld pw;
        const uint16_t a = orig_46bd40_alloc_index(pw, 2), b = orig_46bd40_alloc_index(pw, 2);
        orig_46bdb0_free_index(pw, 2, a);
        const uint16_t c = orig_46bd40_alloc_index(pw, 2), d = orig_46bd40_alloc_index(pw, 2);
        // 0x46b990.c:63-73 chains slots 0..999 with the tail at 999; 0x46bd40 pops the tail, 0x46bdb0 pushes it.
        ok = ok && a == 999 && b == 998 && c == 999 && d == 997 && orig_46bd40_alloc_index(pw, 3) == 999;
        check(ok, "orig 0x45e020 tile direction (& 0xfc) and 0x46bd40/0x46bdb0 LIFO object index pool (999, 998, reuse)");
    }

    // 2. MoveUnit 0x494260: blockTo marked before the first pixel (0x494260.c:147, :222-245), blockFrom released
    //    once steps < half (:324-375), no snap to the square centre at the end (:306-321), state 7 -> 2 (.c:491-497).
    {
        d2k::GameWorld w;
        flat_world(w);
        add_b(w, 0, 0, 2, 2);
        add_b(w, 1, 1, 54, 54);
        w.rebuild_occupancy(gd);
        auto* tk = w.spawn_unit(0, 9, 10, 30, gd);
        const int id = tk ? tk->id : 0;
        bool ok = tk != nullptr;
        if (tk) {
            tk->facing = 8;
            w.deselect_all();
            tk->selected = true;
            (w.command_move(12 * 32 + 16, 30 * 32 + 16, gd, nullptr), flush_orders(w, gd));
        }
        bool saw_mark = false, saw_release = false, bad = false;
        int arrive = -1;
        for (int t = 0; t < 200 && ok; ++t) {
            w.step(gd, nullptr);
            const auto* u = w.find_unit(id);
            if (!u) { ok = false; break; }
            if ((u->uflags & 0x10000000u) != 0) {
                const uint32_t f = w.mission.at(u->bt_x, u->bt_y).oflags;
                if ((f & 8u) != 0 && (f & 7u) == 0) saw_mark = true; else bad = true;
                if ((w.mission.at(u->bf_x, u->bf_y).oflags & 8u) == 0) bad = true;  // blockFrom still marked
            } else if (u->move_steps != 0) {
                saw_release = true;  // after the halfway point: only the new square is held
            }
            if (arrive < 0 && u->st == 2 && u->bf_x == 12) arrive = t;
        }
        const auto* u = w.find_unit(id);
        const int32_t cx = (12 * 32 + 16) << 16;
        ok = ok && u && saw_mark && saw_release && !bad && arrive > 0 && u->order == d2k::UnitOrder::Idle &&
             // the compare is in whole pixels ((x+..)>>16 vs (dest -/+ speed/2)>>16), so the unit rests up to
             // speed/2 + 1 px off the centre and is never snapped onto it
             std::abs(u->x_fp - cx) <= (u->move_speed_fp >> 1) + 0x10000 && (w.mission.at(11, 30).oflags & 8u) == 0 &&
             (w.mission.at(12, 30).oflags & 8u) != 0 && w.verify_occupancy_invariants(gd);
        std::printf("  [Info] orig MoveUnit: arrive=%d x_off=%d speed=%d\n", arrive, u ? (u->x_fp - cx) : 0, u ? u->move_speed_fp : 0);
        check(ok, "orig MoveUnit 0x494260: blockTo marked first, blockFrom freed past halfway, no centre snap, state 7 -> 2");
    }

    // 3. Palace door (historical bug: two-shoulder blocking welded Fremen inside). Palace (type 58, beh 18) occupies
    //    0x0673: the door (1,1) is a solid square whose only free neighbour inside the 3x3 is (0,2) -- diagonal past
    //    the solid shoulders (0,1) and (1,2). 0x8d9e20 checks only the target square, so the unit steps out.
    {
        d2k::GameWorld w;
        flat_world(w);
        add_b(w, 1, 1, 54, 54);
        const int pal_id = add_b(w, 0, 58, 20, 20);
        w.rebuild_occupancy(gd);
        const auto* pal = w.find_building(pal_id);
        int fid = 0;
        if (pal) {
            if (auto* f = w.spawn_unit_from_building(0, 21, *pal, gd)) fid = f->id;
        }
        bool left_door = false, ok = (fid != 0);
        for (int t = 0; t < 300 && ok; ++t) {
            w.step(gd, nullptr);
            const auto* f = w.find_unit(fid);
            if (!f) { ok = false; break; }
            if (f->bf_x == 20 && f->bf_y == 22) left_door = true;   // the diagonal square (0,2)
        }
        const auto* f = w.find_unit(fid);
        const uint32_t imask = gd.buildings[58].impassable_mask;
        const int fx = f ? (f->x_fp >> 16) / 32 - 20 : 0, fy = f ? (f->y_fp >> 16) / 32 - 20 : 0;
        const bool on_solid = f && fx >= 0 && fx < 4 && fy >= 0 && fy < 4 && (imask & (1u << (fy * 4 + fx))) != 0;
        std::printf("  [Info] orig palace exit: fremen at (%d,%d) left_door=%d\n", f ? (f->x_fp >> 16) / 32 : -1,
                    f ? (f->y_fp >> 16) / 32 : -1, left_door ? 1 : 0);
        check(ok && left_door && !on_solid && w.verify_occupancy_invariants(gd),
              "orig movement: Fremen leaves the Palace door (1,1) diagonally via (0,2) (no two-shoulder block)");
    }

    // 4. Narrow pass, two friendly tanks head-on in a 1-square corridor. Original: the blocked unit waits
    //    wait78 = (index & 0x3f) + 800 (0x4936a0.c:174-175), routeMode 0 -> 1 -> 2 (:177-178), at 2 MoveAside
    //    cannot move a unit in state 7 (0x497af0.c:28-31) and the move is given up (:183-187, dest = blockFrom).
    //    No overlap, no permanent wait with a goal.
    {
        d2k::GameWorld w;
        flat_world(w);
        add_b(w, 0, 0, 2, 2);
        add_b(w, 1, 1, 54, 54);
        for (int y = 0; y < w.mission.height; ++y)
            for (int x = 20; x <= 30; ++x)
                if (y != 20) wall(w, x, y);
        w.rebuild_occupancy(gd);
        auto* a = w.spawn_unit(0, 9, 17, 20, gd);
        auto* b = w.spawn_unit(0, 9, 34, 20, gd);
        const int ida = a ? a->id : 0, idb = b ? b->id : 0;
        bool ok = a && b;
        if (ok) {
            w.deselect_all(); w.find_unit(ida)->selected = true; (w.command_move(34 * 32 + 16, 20 * 32 + 16, gd, nullptr), flush_orders(w, gd));
            w.deselect_all(); w.find_unit(idb)->selected = true; (w.command_move(17 * 32 + 16, 20 * 32 + 16, gd, nullptr), flush_orders(w, gd));
        }
        bool saw_800_wait = false, inv_ok = true;
        int still_with_goal = 0, max_still = 0, gave_up_t = -1;
        int32_t lx = 0, ly = 0;
        for (int t = 0; t < 1600 && ok; ++t) {
            w.step(gd, nullptr);
            const auto* ua = w.find_unit(ida);
            const auto* ub = w.find_unit(idb);
            if (!ua || !ub) { ok = false; break; }
            for (const auto* u : {ua, ub}) {
                if (u->wait78 == static_cast<uint16_t>((u->obj_index & 0x3fu) + 800u)) saw_800_wait = true;
            }
            const bool goal = ua->dest_x != ua->bf_x || ua->dest_y != ua->bf_y;
            if (goal && ua->x_fp == lx && ua->y_fp == ly) max_still = std::max(max_still, ++still_with_goal);
            else still_with_goal = 0;
            lx = ua->x_fp; ly = ua->y_fp;
            if (gave_up_t < 0 && ua->st == 2 && ub->st == 2) gave_up_t = t;
            if ((t & 31) == 0 && !w.verify_occupancy_invariants(gd)) inv_ok = false;
            if (ua->bf_x == ub->bf_x && ua->bf_y == ub->bf_y) inv_ok = false;
        }
        std::printf("  [Info] orig narrow pass: wait800=%d gave_up_t=%d max_still_with_goal=%d\n", saw_800_wait ? 1 : 0,
                    gave_up_t, max_still);
        check(ok && saw_800_wait && gave_up_t > 0 && max_still < 1000 && inv_ok,
              "orig narrow pass: head-on tanks wait (index&0x3f)+800, escalate routeMode and give up -- no deadlock, no overlap");
    }

    // 5. MoveAside: an idle friendly tank on the corridor is told to move aside (state 9, prevState 2 saved,
    //    0x497b90.c:592-636 / 0x45dee0) and the mover passes.
    {
        d2k::GameWorld w;
        flat_world(w);
        add_b(w, 0, 0, 2, 2);
        add_b(w, 1, 1, 54, 54);
        for (int y = 0; y < w.mission.height; ++y)
            for (int x = 14; x <= 26; ++x)
                if (y != 20) wall(w, x, y);
        w.rebuild_occupancy(gd);
        auto* idle = w.spawn_unit(0, 9, 20, 20, gd);
        auto* mv = w.spawn_unit(0, 9, 12, 20, gd);
        const int idi = idle ? idle->id : 0, idm = mv ? mv->id : 0;
        bool ok = idle && mv, saw9 = false, back_to_2 = false;
        if (ok) {
            w.deselect_all(); w.find_unit(idm)->selected = true; (w.command_move(28 * 32 + 16, 20 * 32 + 16, gd, nullptr), flush_orders(w, gd));
        }
        int arrive = -1;
        for (int t = 0; t < 1500 && ok; ++t) {
            w.step(gd, nullptr);
            const auto* ui = w.find_unit(idi);
            const auto* um = w.find_unit(idm);
            if (!ui || !um) { ok = false; break; }
            if (ui->st == 9) saw9 = true;
            if (saw9 && ui->st == 2) back_to_2 = true;
            if (arrive < 0 && um->bf_x == 28 && um->bf_y == 20) arrive = t;
        }
        std::printf("  [Info] orig move aside: saw9=%d back=%d arrive=%d\n", saw9, back_to_2, arrive);
        check(ok && saw9 && back_to_2 && arrive > 0 && w.verify_occupancy_invariants(gd),
              "orig MoveAside 0x497af0 + state 9: idle tank in a corridor yields and returns to its state, mover arrives");
    }

    int last_casualties = 0;
    int last_harvested = 0;
    // 6. AI-vs-AI skirmish (4PLAY1, 3 CAI sides), 6000 ticks: no ground unit stands still for 1000 consecutive
    //    ticks while it has a movement goal (u.path goal or dest != blockFrom). Two identical runs give the same
    //    sync CRC (pure-integer determinism).
    {
        auto run = [&](int ticks, int* stuck, uint32_t* crc) {
            d2k::GameWorld w;
            d2k::SkirmishConfig c{};
            c.map_code = "4PLAY1";
            c.num_ai = 3;
            c.start_cash = 10000;
            c.unit_count = 6;
            c.tech_level = 7;
            c.crates_enabled = false;
            c.worms_level = 0;
            if (!w.load_skirmish(data_dir, c, gd, nullptr)) return false;
            struct Track { int32_t x = 0, y = 0; int still = 0; bool counted = false; };
            std::vector<std::pair<int, Track>> tr;
            *stuck = 0;
            for (int t = 0; t < ticks; ++t) {
                w.step(gd, nullptr);
                for (const auto& u : w.mission.units) {
                    if (!u.alive || u.airlifted || u.type >= gd.units.size() || gd.units[u.type].behavior == 5) continue;
                    auto it = std::find_if(tr.begin(), tr.end(), [&](const auto& e) { return e.first == u.id; });
                    if (it == tr.end()) { tr.push_back({u.id, Track{}}); it = tr.end() - 1; }
                    auto& k = it->second;
                    const bool goal = !u.path.empty() || u.dest_x != u.bf_x || u.dest_y != u.bf_y;
                    if (goal && u.x_fp == k.x && u.y_fp == k.y) {
                        if (++k.still >= 1000 && !k.counted) {
                            k.counted = true;
                            ++*stuck;
                            std::printf("  [Diag] stuck unit id=%d side=%d type=%d order=%d st=%d bf=(%d,%d) dest=(%d,%d)\n",
                                        u.id, u.side, u.type, static_cast<int>(u.order), u.st, u.bf_x, u.bf_y, u.dest_x, u.dest_y);
                        }
                    } else {
                        k.still = 0;
                        k.counted = false;
                    }
                    k.x = u.x_fp;
                    k.y = u.y_fp;
                }
            }
            *crc = w.compute_sync_crc32();
            last_harvested = 0;
            for (int s = 0; s < 8; ++s) last_harvested += w.economy[s].total_harvested;
            int cas = 0;
            for (int s = 0; s < 8; ++s) cas += w.side_casualties[s];
            last_casualties = cas;
            return true;
        };
        int stuck1 = -1, stuck2 = -1;
        uint32_t crc1 = 0, crc2 = 1;
        const bool r1 = run(6000, &stuck1, &crc1);
        const int cas1 = last_casualties;
        const bool r2 = run(6000, &stuck2, &crc2);
        std::printf("  [Info] orig AI battle 6000t: stuck=%d/%d casualties=%d/%d crc=%08x/%08x harvested=%d\n", stuck1, stuck2, cas1,
                    last_casualties, crc1, crc2, last_harvested);
        check(r1 && r2 && stuck1 == 0 && stuck2 == 0 && crc1 == crc2 && cas1 == last_casualties,
              "orig movement: 4PLAY1 3-AI battle 6000 ticks, 0 units still for 1000 ticks with a goal, deterministic CRC");
    }
}

}  // namespace d2k_selftest
