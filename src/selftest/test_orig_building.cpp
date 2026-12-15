#include "selftest/test_common.h"

namespace d2k_selftest {

// ---- Self-tests for buildings (roadmap 6d, src/game/orig_building.*) ----
void run_orig_building_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd) {
    using namespace d2k;
    auto make_world = [&](GameWorld& w) {
        SkirmishConfig c{};
        c.map_code = "2PLAY1";
        c.num_ai = 1;
        c.start_cash = 5000;
        c.unit_count = 0;
        c.crates_enabled = false;
        c.worms_level = 0;
        if (!w.load_skirmish(data_dir, c, gd, nullptr)) return false;
        w.mission.units.clear();
        w.mission.buildings.clear();
        w.mission.events.clear();
        w.spice_blooms.clear();
        w.crates.clear();
        w.shroud_enabled = false;
        for (int s = 0; s < 8; ++s) {
            w.side_is_human[s] = true;   // no AI acts on these test objects
            w.economy[s].primary_bldg_id.fill(0);
        }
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
    auto add_bldg = [&](GameWorld& w, uint8_t side, int type, int x, int y) -> int {
        BuildingEntity b{};
        b.id = w.mission.next_entity_id++;
        b.side = side;
        b.type = static_cast<uint8_t>(type);
        b.tile_x = x;
        b.tile_y = y;
        b.hp = b.max_hp = gd.buildings[type].max_hp;
        w.mission.buildings.push_back(b);
        origbldg::orig_init_untracked(w, gd);
        w.rebuild_occupancy(gd);
        origmove::orig_update_object_indices(w, side);
        w.validate_side_queues_and_prereqs(side, gd);   // 0x4563ef.c:135 0x46be50 (the lists follow the new building)
        return b.id;
    };
    auto index_of = [&](const GameWorld& w, int id) -> int {
        for (size_t i = 0; i < w.mission.buildings.size(); ++i)
            if (w.mission.buildings[i].alive && w.mission.buildings[i].id == id) return static_cast<int>(i);
        return -1;
    };
    auto infantry_of = [&](const GameWorld& w, uint8_t side) {
        int n = 0;
        for (const auto& u : w.mission.units)
            if (u.alive && (u.side & 7u) == side && u.type < gd.units.size() && gd.units[u.type].is_infantry) ++n;
        return n;
    };
    // the first occupied square of a building
    auto marked = [&](const GameWorld& w, const BuildingEntity& b) {
        const uint32_t m = gd.buildings[b.type].impassable_mask;
        for (int k = 0; k < 16; ++k)
            if ((m >> k) & 1u) return (w.mission.at(b.tile_x + (k & 3), b.tile_y + (k >> 2)).oflags & 0x10u) != 0;
        return false;
    };
    // a barracks-like template: survivors (flags 0x200), an anim1 with a split frame, not a yard
    int btype = -1;
    for (size_t t = 0; t < gd.buildings.size() && t < 100; ++t) {
        const auto& bt = gd.buildings[t];
        if (bt.behavior == 11 && (bt.default_bldg_flags & 0x200u) != 0 && gd.building_anim1_frames[t] > 2 &&
            bt.anim1_group == t && bt.anim1_split > 0 && bt.anim1_split + 1 < gd.building_anim1_frames[t]) {
            btype = static_cast<int>(t);
            break;
        }
    }

    // 1. Sale 0x456ee0 -> UpdateBuilding 0x49b7f0.c:42-102 -> 0x458e90.c:97-109: +0x3e = 3F - 1 counts down; the
    //    building keeps its squares; survivors at the update where +0x3e / 3 == anim1_split (update 3F - 3 - 3*split);
    //    state 0x11 at +0x3e == 1 (update 3F - 2), +0x20000 one update later, removal and the cost / 2 refund at update 3F.
    {
        GameWorld w;
        bool ok = btype >= 0 && make_world(w);
        int surv_at = -1, gone_at = -1, refund = 0, marked_all = 1;
        int F = 0, split = 0;
        if (ok) {
            F = gd.building_anim1_frames[static_cast<size_t>(btype)];
            split = gd.buildings[static_cast<size_t>(btype)].anim1_split;
            const int id = add_bldg(w, 0, btype, 10, 10);
            w.step(gd, nullptr);
            ok = w.sell_building_by_id(id, gd, nullptr);
            const int inf0 = infantry_of(w, 0);
            for (int k = 1; k <= 3 * F + 2 && ok; ++k) {
                const int32_t f0 = w.economy[0].available_funds();
                w.step(gd, nullptr);
                const int bi = index_of(w, id);
                if (bi < 0) {
                    if (gone_at < 0) { gone_at = k; refund = w.economy[0].available_funds() - f0; }
                } else if (!marked(w, w.mission.buildings[static_cast<size_t>(bi)])) {
                    marked_all = 0;
                }
                if (surv_at < 0 && infantry_of(w, 0) > inf0) surv_at = k;
            }
            ok = ok && refund == w.building_cost_for_side(btype, 0, gd) / 2;
        }
        std::printf("  [Info] orig sell: F=%d split=%d survivors@%d (want %d) removed@%d (want %d) refund=%d marked=%d\n", F, split,
                    surv_at, 3 * F - 3 - 3 * split, gone_at, 3 * F, refund, marked_all);
        check(ok && surv_at == 3 * F - 3 - 3 * split && gone_at == 3 * F && marked_all == 1,
              "orig sale 0x456ee0/0x49b7f0: backwards anim1 keeps the squares, survivors at the anim1_split frame, cost/2 refund at removal");
    }

    // 2. KillBuilding 0x49ca10 -> state 0x11 with +0x3b = 30: squares, power and the primary slot stay; survivors at
    //    the 6th update (+0x3b == 25 before the decrement, 0x49b7f0.c:174); removal at the 31st update, where
    //    0x46d9a0 hands the primary slot to the other building of the group.
    {
        GameWorld w;
        bool ok = btype >= 0 && make_world(w);
        int surv_at = -1, gone_at = -1, slot_moved_at = -1, still_marked = 1, rand_draws = -1;
        if (ok) {
            const int a = add_bldg(w, 1, btype, 10, 10);
            const int b = add_bldg(w, 1, btype, 20, 10);
            w.step(gd, nullptr);
            ok = w.economy[1].primary_bldg_id[5] == a;
            const int inf0 = infantry_of(w, 1);
            const uint32_t seed0 = w.sim_seed;
            const int ai = index_of(w, a);
            w.kill_building(w.mission.buildings[static_cast<size_t>(ai)], 0, gd, nullptr);
            // rand: per blast 2+ (rejection sampling) + 3, plus 2 + 4 per debris bullet; at least 5 per blast
            {
                uint32_t r = seed0;
                int n = 0;
                while (r != w.sim_seed && n < 100000) { r = r * 0x343fdu + 0x269ec3u; ++n; }
                rand_draws = n;
            }
            const auto& kb = w.mission.buildings[static_cast<size_t>(ai)];
            ok = ok && kb.bst == 0x11 && kb.death3b == 30 && kb.alive;
            for (int k = 1; k <= 33 && ok; ++k) {
                w.step(gd, nullptr);
                const int bi = index_of(w, a);
                if (bi < 0) { if (gone_at < 0) gone_at = k; }
                else if (!marked(w, w.mission.buildings[static_cast<size_t>(bi)])) still_marked = 0;
                if (surv_at < 0 && infantry_of(w, 1) > inf0) surv_at = k;
                if (slot_moved_at < 0 && w.economy[1].primary_bldg_id[5] == b) slot_moved_at = k;
            }
        }
        std::printf("  [Info] orig kill: survivors@%d removed@%d slot@%d marked=%d rand=%d\n", surv_at, gone_at, slot_moved_at,
                    still_marked, rand_draws);
        check(ok && surv_at == 6 && gone_at == 31 && slot_moved_at == 31 && still_marked == 1 && rand_draws >= 5,
              "orig KillBuilding 0x49ca10 + state 0x11: 30-tick countdown, survivors at +0x3b == 25, primary slot and squares until removal");
    }

    // 3. Capture 0x46d6d0: a new object (new id, new side's object index) at the tail of the new side's list, a copy of
    //    the old one; the old one is in state 0x11 with +0x28 & 0x110000 for one more update, then removed.
    {
        GameWorld w;
        bool ok = btype >= 0 && make_world(w);
        bool tail = false, copy = false, old_dying = false, old_gone = false, idx_ok = false, map_ok = false;
        if (ok) {
            add_bldg(w, 0, btype, 30, 30);
            const int v = add_bldg(w, 1, btype, 10, 10);
            w.step(gd, nullptr);
            const int vi = index_of(w, v);
            w.mission.buildings[static_cast<size_t>(vi)].hp = w.mission.buildings[static_cast<size_t>(vi)].max_hp / 3;
            const int32_t want_hp = w.mission.buildings[static_cast<size_t>(vi)].hp;
            ok = origbldg::orig_46d6d0_capture(w, gd, nullptr, vi, 0);
            const auto& nb = w.mission.buildings.back();
            const auto& ob = w.mission.buildings[static_cast<size_t>(vi)];
            int last0 = -1;
            for (size_t i = 0; i < w.mission.buildings.size(); ++i)
                if (w.mission.buildings[i].alive && w.mission.buildings[i].side == 0) last0 = static_cast<int>(i);
            tail = ok && last0 == static_cast<int>(w.mission.buildings.size()) - 1 && nb.id != v;
            copy = nb.type == btype && nb.tile_x == 10 && nb.tile_y == 10 && nb.hp == want_hp && nb.was_captured &&
                   !nb.is_primary && nb.bst == 2;
            old_dying = ob.alive && ob.bst == 0x11 && ob.death3b == 1 && (ob.bflags & 0x110000u) == 0x110000u && ob.side == 1;
            idx_ok = nb.obj_index != 0xFFFFu && nb.obj_pool_side == 0;
            map_ok = (w.mission.at(10, 10).oflags & 0x10u) == 0 || (w.mission.at(10, 10).oflags & 7u) == 0;
            for (int k = 0; k < 3; ++k) w.step(gd, nullptr);
            old_gone = index_of(w, v) < 0 && index_of(w, nb.id) >= 0;
        }
        std::printf("  [Info] orig capture: tail=%d copy=%d old_dying=%d old_gone=%d idx=%d map=%d\n", tail, copy, old_dying,
                    old_gone, idx_ok, map_ok);
        check(ok && tail && copy && old_dying && old_gone && idx_ok && map_ok,
              "orig capture 0x46d6d0: new object at the tail of the new side's list, old one in state 0x11 one more update");
    }

    // 4. 0x46bff0 (via 0x46be50 at removal): an AI side loses the prerequisite of a queued unit -> cancelled and
    //    refunded progress * cost / 0x5a00 (our old code only did this for human sides, and refunded cost_paid).
    {
        GameWorld w;
        bool ok = btype >= 0 && make_world(w);
        int got = -1, want = -2;
        bool cancelled = false;
        if (ok) {
            add_bldg(w, 1, 0, 30, 30);   // a construction yard keeps the side "alive"
            const int b = add_bldg(w, 1, btype, 10, 10);
            int inf_type = -1;
            for (size_t t = 0; t < gd.units.size(); ++t)
                if (gd.units[t].is_infantry && gd.units[t].prereq1_bldg_grp == gd.buildings[static_cast<size_t>(btype)].building_group) {
                    inf_type = static_cast<int>(t);
                    break;
                }
            w.validate_side_queues_and_prereqs(1, gd);
            auto& q = w.economy[1].unit_queues[0];
            q.building_type = inf_type;
            q.progress = 0x2d00;
            q.cost_paid = 1;
            q.paused = true;
            w.validate_side_queues_and_prereqs(1, gd);
            ok = inf_type >= 0 && q.building_type == inf_type;
            w.kill_building(w.mission.buildings[static_cast<size_t>(index_of(w, b))], 0, gd, nullptr);
            for (int k = 0; k < 30 && ok; ++k) w.step(gd, nullptr);
            w.side_is_human[1] = false;   // the removal's 0x46be50 now runs for an AI side
            const int32_t f0 = w.economy[1].available_funds();
            const int prog = q.progress;
            if (ok) w.step(gd, nullptr);
            got = w.economy[1].available_funds() - f0;
            want = static_cast<int>((static_cast<uint32_t>(prog) * static_cast<uint32_t>(w.unit_cost_for_side(inf_type, 1, gd))) / 0x5a00u);
            cancelled = index_of(w, b) < 0 && w.economy[1].unit_queues[0].building_type == -1;
        }
        std::printf("  [Info] orig prereq loss (AI side): cancelled=%d refund=%d want=%d\n", cancelled, got, want);
        check(ok && cancelled && got == want, "orig 0x46be50/0x46bff0: lost prerequisite cancels an AI side's queue, refund progress*cost/0x5a00");
    }

    // 5. DoRepairs 0x44a9f0 is its own ModelTick phase after the dispatcher: side (tick & 7) only, cost
    //    max(1, ((cost * value) >> 1) / maxHP), hp += value, the flag cleared at max hp.
    {
        GameWorld w;
        bool ok = btype >= 0 && make_world(w);
        bool only_own_tick = true, cost_ok = false, done = false;
        if (ok) {
            const int b = add_bldg(w, 2, btype, 10, 10);
            w.step(gd, nullptr);
            auto* pb = w.find_building(b);
            pb->hp = pb->max_hp - 3 * gd.vars.building_repair_value;
            pb->repairing = true;
            for (int k = 0; k < 40 && ok; ++k) {
                pb = w.find_building(b);
                const int hp0 = pb->hp;
                const int32_t f0 = w.economy[2].cash + w.economy[2].cash_drip + w.economy[2].spice + w.economy[2].spice_drip;
                w.step(gd, nullptr);
                pb = w.find_building(b);
                const bool rep_tick = ((w.tick & 7u) == 2u);
                if (pb->hp != hp0 && !rep_tick) only_own_tick = false;
                if (pb->hp != hp0 && rep_tick && !cost_ok) {
                    uint32_t c = ((static_cast<uint32_t>(w.building_cost_for_side(btype, 2, gd)) *
                                   static_cast<uint32_t>(gd.vars.building_repair_value)) >> 1) /
                                 static_cast<uint32_t>(gd.buildings[static_cast<size_t>(btype)].max_hp);
                    if (c == 0) c = 1;
                    const int32_t f1 = w.economy[2].cash + w.economy[2].cash_drip + w.economy[2].spice + w.economy[2].spice_drip;
                    cost_ok = (f0 - f1) == static_cast<int32_t>(c) && pb->hp == hp0 + gd.vars.building_repair_value;
                }
                if (!pb->repairing && pb->hp == pb->max_hp) done = true;
            }
        }
        std::printf("  [Info] orig DoRepairs: own_tick=%d cost=%d done=%d\n", only_own_tick, cost_ok, done);
        check(ok && only_own_tick && cost_ok && done, "orig DoRepairs 0x44a9f0: ModelTick phase, side (tick & 7), cost and hp steps, stops at max");
    }

    // 6. Lockstep + save/load: two peers apply the same orders (sell, primary, repair, kill, capture); the sync CRC
    //    agrees every tick; a save taken mid-sale reloads to the same CRC and continues identically.
    {
        auto setup = [&](GameWorld& w, std::vector<int>& ids) {
            if (btype < 0 || !make_world(w)) return false;
            ids.push_back(add_bldg(w, 0, btype, 8, 8));
            ids.push_back(add_bldg(w, 0, btype, 16, 8));
            ids.push_back(add_bldg(w, 1, btype, 8, 20));
            ids.push_back(add_bldg(w, 1, btype, 16, 20));
            // the buildings are added after the load: refresh the 0x455290 caches as 0x44f770 does once the
            // map objects exist (otherwise side 0 counts as gone until its first rotation, tick 16)
            d2k::origevents::orig_44f770_init_side_checks(w, gd);
            w.is_multiplayer = true;
            auto ord = [&](OrderType ot, uint8_t side, uint16_t e0, uint32_t at) {
                SimOrder o{};
                o.order_type = ot; o.side = side; o.unit_count = 1; o.entity_ids[0] = e0;
                o.exec_tick = at; o.order_seq = at;
                w.enqueue_order(o);
            };
            ord(OrderType::SetPrimaryBuilding, 0, static_cast<uint16_t>(ids[1]), 3);
            ord(OrderType::SellBuilding, 0, static_cast<uint16_t>(ids[0]), 5);
            ord(OrderType::ToggleBldgRepair, 1, static_cast<uint16_t>(ids[3]), 6);
            return true;
        };
        GameWorld a, b;
        std::vector<int> ia, ib;
        bool ok = setup(a, ia) && setup(b, ib);
        bool same = true, save_ok = false, reload_same = false;
        GameWorld c;
        const std::string tmp = (std::filesystem::temp_directory_path() / "d2k_orig_building_selftest.d2ks").string();
        for (int t = 0; t < 400 && ok; ++t) {
            for (GameWorld* pw : {&a, &b, &c}) {
                if (pw == &c && !(t > 8 && save_ok)) continue;   // the reloaded copy (same ids as a)
                if (t == 4) {
                    auto& v = pw->mission.buildings[static_cast<size_t>(index_of(*pw, (pw == &b ? ib : ia)[3]))];
                    v.hp = v.max_hp / 2;
                }
                if (t == 12) pw->kill_building(pw->mission.buildings[static_cast<size_t>(index_of(*pw, (pw == &b ? ib : ia)[1]))], 1, gd, nullptr);
                if (t == 20) origbldg::orig_46d6d0_capture(*pw, gd, nullptr, index_of(*pw, (pw == &b ? ib : ia)[2]), 0);
            }
            a.step(gd, nullptr);
            b.step(gd, nullptr);
            if (a.compute_sync_crc32() != b.compute_sync_crc32()) { same = false; break; }
            if (t == 8) {
                save_ok = save_game(tmp, a) && load_game(tmp, data_dir, gd, c, nullptr);
                reload_same = save_ok && c.compute_sync_crc32() == a.compute_sync_crc32();
            }
            if (t > 8 && save_ok && reload_same) {
                c.step(gd, nullptr);
                if (c.compute_sync_crc32() != a.compute_sync_crc32()) reload_same = false;
            }
        }
        std::error_code ec;
        std::filesystem::remove(tmp, ec);
        std::printf("  [Info] orig building lockstep: ok=%d same=%d save=%d reload_same=%d\n", ok, same, save_ok, reload_same);
        check(ok && same && save_ok && reload_same,
              "orig building lockstep: sale / primary / repair / kill / capture give the same CRC on two peers and after save+load");
    }
}

}  // namespace d2k_selftest
