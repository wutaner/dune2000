#include "selftest/test_common.h"

namespace d2k_selftest {

// ---- Self-tests for the remaining ground states (roadmap 6b, src/game/orig_states.*) ----
void run_orig_states_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd) {
    using namespace d2k;
    // A 2PLAY1 world with no objects and a flat drivable sand area (TILEATR bits 0x1e000, no spice).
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
        for (int s = 0; s < 8; ++s) w.side_is_human[s] = true;   // no AI acts on these test objects
        for (int y = 2; y < 40; ++y) {
            for (int x = 2; x < 40; ++x) {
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
    auto set_spice = [](GameWorld& w, int x, int y, uint32_t v) {
        auto& t = w.mission.at(x, y);
        t.oflags = (t.oflags & ~0x700000u) | (v << 20);
        t.spice_level = static_cast<uint8_t>(v);
    };
    auto add_bldg = [&](GameWorld& w, uint8_t side, int type, int x, int y) -> int {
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
    auto unit_of_type = [&](int beh) {
        for (size_t i = 0; i < gd.units.size(); ++i) if (gd.units[i].behavior == beh) return static_cast<int>(i);
        return -1;
    };

    // 1. FindNearestSpice 0x44d760: the origin is the last harvested square +0x50/+0x51; the refinery only
    //    breaks ties (0x44d760.c:41-80); occupied squares (0x3f8) are skipped.
    {
        GameWorld w;
        bool ok = make_world(w);
        if (ok) {
            const int ref = add_bldg(w, 0, 20, 20, 20);
            UnitEntity* h = w.spawn_unit(0, 8, 10, 10, gd);
            ok = h != nullptr;
            if (ok) {
                h->home_refinery_id = ref;
                h->ref58 = origstates::building_object_index(w, ref);
                h->saved_goal_tx = 10; h->saved_goal_ty = 10;
                set_spice(w, 13, 10, 2);   // 3 from the last square, far from the refinery
                set_spice(w, 21, 24, 2);   // next to the refinery
                uint8_t x = 0, y = 0;
                ok = origstates::orig_44d760_find_spice(w, gd, *h, &x, &y) && x == 13 && y == 10;
                // tie at distance 3 from the last square: (10, 13) is nearer to the refinery than (7, 10)
                set_spice(w, 13, 10, 0);
                set_spice(w, 7, 10, 2);
                set_spice(w, 10, 13, 2);
                ok = ok && origstates::orig_44d760_find_spice(w, gd, *h, &x, &y) && x == 10 && y == 13;
                // a unit mark on the square excludes it
                w.mission.at(10, 13).oflags |= 0x8u;
                ok = ok && origstates::orig_44d760_find_spice(w, gd, *h, &x, &y) && x == 7 && y == 10;
                w.mission.at(10, 13).oflags &= ~0x8u;
                // spice still on the last square: returned as is (.c:24-29)
                set_spice(w, 10, 10, 1);
                ok = ok && origstates::orig_44d760_find_spice(w, gd, *h, &x, &y) && x == 10 && y == 10;
            }
        }
        check(ok, "orig 0x44d760 FindNearestSpice: from the last harvested square, refinery breaks ties, marked squares skipped");
    }
    // 2. 0x44d970: thick neighbours (>= 0x300000) of a thin square, last match in row order wins, marks ignored;
    //    a thick centre (3 or 4) keeps the square.
    {
        GameWorld w;
        bool ok = make_world(w);
        if (ok) {
            set_spice(w, 10, 10, 1);
            set_spice(w, 9, 9, 4);
            set_spice(w, 11, 11, 3);
            w.mission.at(11, 11).oflags |= 0x8u;   // a vehicle on it: still chosen
            uint8_t x = 10, y = 10;
            ok = origstates::orig_44d970_thick_neighbour(w.mission, &x, &y) && x == 11 && y == 11;
            set_spice(w, 10, 10, 3);
            x = 10; y = 10;
            ok = ok && !origstates::orig_44d970_thick_neighbour(w.mission, &x, &y) && x == 10 && y == 10;
        }
        check(ok, "orig 0x44d970 thick spice neighbour: last match wins, occupancy not tested, thick centre stays");
    }
    // 3. Harvest and unload beats: +0x25 = delay then counted down to 0 -> one step every delay + 1 ticks.
    {
        GameWorld w;
        bool ok = make_world(w);
        int harvest_period = -1, unload_period = -1, loads = -1;
        if (ok) {
            const int ref = add_bldg(w, 0, 20, 20, 20);
            set_spice(w, 10, 10, 4);   // alone: 4 -> 3 -> 2 -> 1 harvested in place (no thick neighbour)
            UnitEntity* h = w.spawn_unit(0, 8, 10, 10, gd);
            ok = h != nullptr;
            if (ok) {
                const int hid = h->id;
                h->home_refinery_id = ref;
                h->order = UnitOrder::HarvestMine;
                std::vector<int> at;
                int last = 0;
                for (int t = 1; t <= 200; ++t) {
                    w.step(gd, nullptr);
                    const auto* u = w.find_unit(hid);
                    if (u && u->f29 != last) { at.push_back(t); last = u->f29; }
                }
                if (at.size() >= 3) harvest_period = at[2] - at[1];
                // unload: on the dock with 3 loads
                if (auto* u = w.find_unit(hid)) {
                    u->x_fp = (22 * 32 + 16) << 16;   // dock = (20 + 2, 20 + 1)
                    u->y_fp = (21 * 32 + 16) << 16;
                    u->spice_carried = 300;
                    u->f25 = 0;
                    u->order = UnitOrder::HarvestUnload;
                }
                std::vector<int> un;
                int32_t tot = w.economy[0].total_harvested;
                for (int t = 1; t <= 200; ++t) {
                    w.step(gd, nullptr);
                    if (w.economy[0].total_harvested != tot) { un.push_back(t); tot = w.economy[0].total_harvested; }
                }
                if (un.size() >= 2) unload_period = un[1] - un[0];
                loads = static_cast<int>(un.size());
            }
        }
        std::printf("  [Info] orig harvest beats: harvest=%d unload=%d (delays %d/%d) unloads=%d\n", harvest_period, unload_period,
                    gd.vars.harvest_load_spice_delay, gd.vars.harvest_unload_delay, loads);
        check(ok && harvest_period == gd.vars.harvest_load_spice_delay + 1 && unload_period == gd.vars.harvest_unload_delay + 1 &&
                  loads == 3,
              "orig harvest 0x497b90.c:666-812 / unload .c:949-997: one load every delay + 1 ticks, 3 loads unloaded");
    }
    // 4. F-HARV-5: an allied idle unit on the dock is put into state 9 by the returning harvester (.c:861-870).
    {
        GameWorld w;
        bool ok = make_world(w);
        bool saw9 = false;
        if (ok) {
            const int ref = add_bldg(w, 0, 20, 20, 20);
            UnitEntity* blk = w.spawn_unit(0, 9, 22, 21, gd);
            if (blk) {   // on the dock (22, 21); blockFrom is re-seated at the next update
                blk->x_fp = (22 * 32 + 16) << 16;
                blk->y_fp = (21 * 32 + 16) << 16;
            }
            UnitEntity* h = w.spawn_unit(0, 8, 22, 26, gd);
            ok = blk && h;
            if (ok) {
                const int bid = blk->id, hid = h->id;
                h->home_refinery_id = ref;
                h->spice_carried = 700;
                h->order = UnitOrder::HarvestReturn;
                bool docked = false;
                for (int t = 0; t < 400 && !docked; ++t) {
                    w.step(gd, nullptr);
                    const auto* b = w.find_unit(bid);
                    // state 9 can turn into state 7 (0x497af0 found a square) within the same pass
                    if (b && (b->st == OrigState::MoveAside || (b->st == OrigState::Move && b->prev_st == OrigState::Idle))) saw9 = true;
                    const auto* hu = w.find_unit(hid);
                    if (hu && hu->st == 0x0e) docked = true;
                }
                saw9 = saw9 && docked;
            }
        }
        check(ok && saw9, "orig 0x497b90.c:861-870: harvester returning to a blocked dock sets the allied idle unit to state 9");
    }
    // 5. Engineer: adjacent (0x4a47f0) -> state 0x17 with +0x08 |= 0x400000, MoveUnitSimple in, 0x46d6d0 capture.
    //    Saboteur: 0x49ca10 kills the building. Both are removed by KillUnit.
    {
        GameWorld w;
        bool ok = make_world(w);
        bool saw17 = false, captured = false, sab_ok = false, lost_ok = false;
        if (ok) {
            w.mission.diplomacy[0][1] = w.mission.diplomacy[1][0] = 1;
            const int lost0 = w.side_casualties[0];
            const int lost_eng0 = w.type_stats.units_lost[0][2];
            const int lost_sab0 = w.type_stats.units_lost[0][static_cast<size_t>(gd.special_indices.unit_saboteur)];
            const int tgt = add_bldg(w, 1, 21, 20, 20);
            UnitEntity* e = w.spawn_unit(0, 2, 20, 25, gd);
            ok = e != nullptr;
            if (ok) {
                const int eid = e->id;
                w.deselect_all();
                e->selected = true;
                (w.command_capture_building(tgt, gd, nullptr), flush_orders(w, gd));
                for (int t = 0; t < 400; ++t) {
                    w.step(gd, nullptr);
                    const auto* eu = w.find_unit(eid);
                    if (eu && eu->st == OrigState::EnterBuilding && (eu->uflags & 0x400000u) != 0) saw17 = true;
                    if (!eu) break;
                }
                for (const auto& b : w.mission.buildings) {
                    if (b.alive && b.tile_x == 20 && b.tile_y == 20 && b.side == 0 && b.was_captured) captured = true;
                }
                captured = captured && w.find_unit(eid) == nullptr;
                // saboteur on the captured refinery's neighbour building of side 1
                const int tgt2 = add_bldg(w, 1, 11, 28, 20);
                UnitEntity* sb = w.spawn_unit(0, gd.special_indices.unit_saboteur, 28, 25, gd);
                if (sb) {
                    const int sid = sb->id;
                    w.deselect_all();
                    sb->selected = true;
                    (w.command_capture_building(tgt2, gd, nullptr), flush_orders(w, gd));
                    for (int t = 0; t < 400 && w.find_building(tgt2); ++t) w.step(gd, nullptr);
                    sab_ok = w.find_building(tgt2) == nullptr && w.find_unit(sid) == nullptr;
                }
                // disasm 0x49a459-0x49a493 (.c:1414-1418): each counts as lost for its own side before KillUnit
                lost_ok = w.side_casualties[0] == lost0 + 2 && w.type_stats.units_lost[0][2] == lost_eng0 + 1 &&
                          w.type_stats.units_lost[0][static_cast<size_t>(gd.special_indices.unit_saboteur)] == lost_sab0 + 1;
            }
        }
        std::printf("  [Info] orig enter building: saw17=%d captured=%d saboteur=%d lost=%d\n", saw17, captured, sab_ok, lost_ok);
        check(ok && saw17 && captured && sab_ok && lost_ok,
              "orig 0x496d10.c:40-69 + state 0x17: engineer enters with MoveUnitSimple and captures, saboteur destroys");
    }
    // 6. Repair pad: state 0x18 -> 0x19 (cost per step (cost * UnitRepairValue / maxHP) >> 1, hp += value, the
    //    last step charged in full, .c:1546-1565) -> 0x1a leaves through state 8.
    {
        GameWorld w;
        bool ok = make_world(w);
        bool cost_ok = true, saw19 = false, saw1a = false, left = false;
        int steps = 0;
        if (ok) {
            const int pad = add_bldg(w, 0, 50, 20, 20);
            UnitEntity* v = w.spawn_unit(0, 9, 21, 25, gd);
            ok = v != nullptr;
            if (ok) {
                const int vid = v->id;
                const int32_t maxhp = gd.units[9].max_hp;
                v->hp = maxhp - 3 * gd.vars.unit_repair_value - 2;   // 4 steps, the last one overshoots
                w.deselect_all();
                v->selected = true;
                (w.command_repair_at_pad(pad, gd, nullptr), flush_orders(w, gd));
                const uint32_t ucost = static_cast<uint32_t>(w.unit_cost_for_side(9, 0, gd));
                uint32_t c = static_cast<uint32_t>(static_cast<uint64_t>(ucost) * static_cast<uint32_t>(gd.vars.unit_repair_value)) /
                             static_cast<uint32_t>(maxhp);
                c = ((c & 0xfffffffeu) < 2u) ? 1u : (c >> 1);
                for (int t = 0; t < 400; ++t) {
                    const int32_t funds0 = w.economy[0].available_funds();
                    const auto* u0 = w.find_unit(vid);
                    const int32_t hp0 = u0 ? u0->hp : 0;
                    w.step(gd, nullptr);
                    const auto* u = w.find_unit(vid);
                    if (!u) break;
                    if (u->st == 0x19) saw19 = true;
                    if (u->st == 0x1a || u->st == OrigState::Nudge) saw1a = true;
                    if (u->hp > hp0) {
                        ++steps;
                        cost_ok = cost_ok && (funds0 - w.economy[0].available_funds() == static_cast<int32_t>(c));
                    }
                    if (saw1a && u->st == OrigState::Idle && !(u->bf_x == 21 && u->bf_y == 21)) { left = true; break; }
                }
                ok = ok && w.find_unit(vid) && w.find_unit(vid)->hp == maxhp;
            }
        }
        std::printf("  [Info] orig repair pad: steps=%d cost_ok=%d saw19=%d saw1a=%d left=%d\n", steps, cost_ok, saw19, saw1a, left);
        check(ok && steps == 4 && cost_ok && saw19 && saw1a && left,
              "orig repair pad states 0x18/0x19/0x1a: per-step cost, full charge on the last step, leaves via state 8");
    }
    // 7. MCV: ProcessOrder 0x1c -> state 0x1e; turns to 0x1d, PlaceBuilding at blockFrom - 1, yard hp from the
    //    x87 ratio (bit-exact integer emulation checked against IEEE double/float here), MCV in state 0x11.
    {
        bool hp_ok = true;
        const int32_t cases[][3] = {{1500, 3000, 3000}, {1, 3000, 3000}, {2999, 3000, 3000}, {1234, 2500, 3000},
                                    {7, 9, 4000}, {1001, 3000, 2900}, {2048, 3001, 3333}};
        for (const auto& cs : cases) {
            const float f = static_cast<float>(static_cast<double>(cs[0]) / static_cast<double>(cs[1]));
            const int32_t ref = static_cast<int32_t>(static_cast<double>(cs[2]) * static_cast<double>(f));
            hp_ok = hp_ok && origstates::orig_49b248_conyard_hp(cs[0], cs[1], cs[2]) == ref;
        }
        for (int32_t hp = 1; hp <= 3000 && hp_ok; hp += 7) {
            const float f = static_cast<float>(static_cast<double>(hp) / 3000.0);
            hp_ok = origstates::orig_49b248_conyard_hp(hp, 3000, 3000) == static_cast<int32_t>(3000.0 * static_cast<double>(f));
        }
        GameWorld w;
        bool ok = make_world(w);
        int place_tick = -1;
        bool dying_then_gone = false;
        if (ok) {
            UnitEntity* m = w.spawn_unit(0, gd.special_indices.unit_mcv, 15, 15, gd);
            ok = m != nullptr;
            if (ok) {
                const int mid = m->id;
                m->facing = 0x10;
                m->hp = m->max_hp - 1000;
                w.deselect_all();
                m->selected = true;
                ok = now_b(w, gd, w.deploy_selected_mcv(gd, nullptr)) && w.find_unit(mid)->st == OrigState::DeployMCV;
                for (int t = 1; t <= 120 && place_tick < 0; ++t) {
                    w.step(gd, nullptr);
                    for (const auto& b : w.mission.buildings) if (b.alive && gd.buildings[b.type].behavior == 2) place_tick = t;
                }
                bool dying = false;
                for (const auto& u : w.mission.units) if (u.id == mid && origcombat::is_dying(u)) dying = true;
                for (int t = 0; t < 12; ++t) w.step(gd, nullptr);
                bool still = false;
                for (const auto& u : w.mission.units) if (u.id == mid && (u.alive || origcombat::is_dying(u))) still = true;
                dying_then_gone = dying && !still;
            }
        }
        std::printf("  [Info] orig MCV: hp_exact=%d place_tick=%d dying_then_gone=%d\n", hp_ok, place_tick, dying_then_gone);
        check(hp_ok && ok && place_tick > 1 && dying_then_gone,
              "orig MCV state 0x1e: turn to 0x1d then PlaceBuilding, exact x87 hp ratio, MCV in state 0x11 for 10 ticks");
    }
    // 8. Devastator: ProcessOrder 0x1c sets +0x29 = DevastatorExplodeDelay; state 0x1f counts it to 0 and the
    //    next update SetState(0x11) + DamageTiles (disasm 0x49b39c-0x49b452).
    {
        GameWorld w;
        bool ok = make_world(w);
        int boom_tick = -1;
        if (ok) {
            w.mission.diplomacy[0][1] = w.mission.diplomacy[1][0] = 1;
            UnitEntity* d = w.spawn_unit(0, unit_of_type(7), 15, 15, gd);
            UnitEntity* v = w.spawn_unit(1, 9, 16, 15, gd);
            ok = d && v;
            if (ok) {
                const int did = d->id, vid = v->id;
                const int dev_type = d->type;
                const int lost0 = w.side_casualties[0], lost_t0 = w.type_stats.units_lost[0][static_cast<size_t>(dev_type)];
                d->selected = true;
                ok = now_b(w, gd, w.deploy_selected_mcv(gd, nullptr)) && w.find_unit(did)->f29 == gd.vars.devastator_explode_delay;
                for (int t = 1; t <= 200 && boom_tick < 0; ++t) {
                    w.step(gd, nullptr);
                    const auto* du = w.find_unit(did);
                    if (!du) boom_tick = t;
                }
                ok = ok && w.find_unit(vid) == nullptr;
                // disasm 0x49b3f1-0x49b428: the self-destruct counts the Devastator as lost for side 0
                check(w.side_casualties[0] == lost0 + 1 &&
                          w.type_stats.units_lost[0][static_cast<size_t>(dev_type)] == lost_t0 + 1,
                      "orig Devastator self-destruct: own +0x24a08 / +0x24a10[type] + 1 (0x49b3f1)");
            }
        }
        std::printf("  [Info] orig Devastator: boom_tick=%d (delay %d)\n", boom_tick, gd.vars.devastator_explode_delay);
        check(ok && boom_tick == gd.vars.devastator_explode_delay + 1,
              "orig Devastator state 0x1f: explodes on the update after +0x29 reaches 0 and kills the adjacent enemy");
    }
    // 9. Thumper: state 0x20 on any terrain; the puff comes on the ticks the infantry frame is the first one of
    //    action 8 (3 consecutive ticks), the frame then waits 60 beats on +0x29 (.c:1928-1970 + 0x4940d0).
    {
        GameWorld w;
        bool ok = make_world(w);
        std::vector<int> puffs;
        if (ok) {
            const int tt = unit_of_type(14);
            UnitEntity* th = (tt >= 0) ? w.spawn_unit(0, tt, 15, 15, gd) : nullptr;
            ok = th != nullptr;
            if (ok) {
                th->facing = 8;
                th->selected = true;
                ok = now_b(w, gd, w.deploy_selected_mcv(gd, nullptr)) && w.find_unit(th->id)->st == OrigState::Thumper;
                for (int t = 1; t <= 260; ++t) {
                    const size_t ne = w.explosions.size();
                    w.step(gd, nullptr);
                    for (size_t k = ne; k < w.explosions.size(); ++k) {
                        if (w.explosions[k].type == gd.special_indices.exp_thpuff) puffs.push_back(t);
                    }
                }
            }
        }
        // the first burst can be cut short (the frame was part-way through when the state began)
        size_t k0 = 0;
        while (k0 + 1 < puffs.size() && puffs[k0 + 1] == puffs[k0] + 1) ++k0;
        ++k0;
        bool bursts = puffs.size() >= k0 + 6;
        for (size_t k = k0; bursts && k + 2 < puffs.size(); k += 3) {
            bursts = puffs[k + 1] == puffs[k] + 1 && puffs[k + 2] == puffs[k] + 2;
            if (k + 3 < puffs.size()) bursts = bursts && (puffs[k + 3] - puffs[k] == puffs[k0 + 3] - puffs[k0]);
        }
        const int period = (puffs.size() >= k0 + 6) ? puffs[k0 + 3] - puffs[k0] : -1;
        std::printf("  [Info] orig Thumper: puffs=%zu period=%d at", puffs.size(), period);
        for (int p : puffs) std::printf(" %d", p);
        std::printf("\n");
        check(ok && bursts && period > 60, "orig Thumper state 0x20: puff bursts of 3 ticks, one cycle per 60 +0x29 beats");
    }
    // 10. Lockstep determinism: two worlds with the same orders give the same CRC every 100 ticks (2PLAY1, 1 AI,
    //     player harvester / repair / deploy orders issued through apply_order).
    {
        auto run = [&](std::vector<uint32_t>& crcs) {
            GameWorld w;
            SkirmishConfig c{};
            c.map_code = "2PLAY1"; c.num_ai = 1; c.start_cash = 10000; c.unit_count = 6; c.tech_level = 7;
            if (!w.load_skirmish(data_dir, c, gd, nullptr)) return false;
            for (const auto& u : w.mission.units) {
                if (u.alive && u.side == 0 && gd.units[u.type].behavior == 6) {
                    SimOrder dep{};
                    dep.order_type = OrderType::UnitDeploy;
                    dep.side = 0;
                    dep.unit_count = 1;
                    dep.entity_ids[0] = static_cast<uint16_t>(u.id);
                    w.apply_order(dep, gd, nullptr);
                }
            }
            for (int t = 1; t <= 3000; ++t) {
                w.step(gd, nullptr);
                if (t % 100 == 0) crcs.push_back(w.compute_sync_crc32());
            }
            return true;
        };
        std::vector<uint32_t> a, b;
        const bool ok = run(a) && run(b) && a == b && !a.empty();
        check(ok, "orig states: two 2PLAY1 runs with the same orders give the same sync CRC every 100 ticks");
    }
}

}  // namespace d2k_selftest
