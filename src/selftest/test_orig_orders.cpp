#include "selftest/test_common.h"

namespace d2k_selftest {

void run_orig_orders_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd) {
    using namespace d2k;
    auto bldg_of_beh = [&](int beh) {
        for (size_t i = 0; i < gd.buildings.size(); ++i) if (gd.buildings[i].behavior == beh) return static_cast<int>(i);
        return -1;
    };
    auto turret_type = [&]() {
        for (size_t i = 0; i < gd.buildings.size(); ++i)
            if (gd.buildings[i].behavior == 16 && gd.buildings[i].turret_art_group != -1 && gd.buildings[i].primary_weapon >= 0)
                return static_cast<int>(i);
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
    // a 2PLAY1 world without AI activity: side 0 base + units, one enemy unit and building of side 1
    struct Ids {
        int cy = 0, ref = 0, pad = 0, tur = 0, hf = 0, sp = 0, bar1 = 0, bar2 = 0, ebld = 0;
        int tank = 0, tank2 = 0, harv = 0, mcv = 0, dev1 = 0, dev2 = 0, sab = 0, etank = 0;
    } ids;
    auto make_base = [&](GameWorld& w) -> bool {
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
        for (int y = 2; y < 50; ++y) {
            for (int x = 2; x < 50; ++x) {
                auto& t = w.mission.at(x, y);
                t.flags = (t.flags & ~0xe001e800u) | 0x0001e000u;
                t.has_concrete = false;
                t.spice_level = 0;
                t.oflags = (t.oflags & ~(0xe001e800u | 0x700000u)) | (t.flags & 0xe001e800u);
            }
        }
        for (int x = 30; x < 34; ++x) {   // a spice field
            auto& t = w.mission.at(x, 40);
            t.oflags = (t.oflags & ~0x700000u) | (3u << 20);
            t.spice_level = 3;
        }
        w.mission.update_spice_tiles();
        ids.cy = add_bldg(w, 0, bldg_of_beh(2), 4, 4);
        ids.ref = add_bldg(w, 0, bldg_of_beh(4), 9, 4);
        ids.pad = add_bldg(w, 0, bldg_of_beh(6), 14, 4);
        ids.tur = add_bldg(w, 0, turret_type(), 20, 20);
        ids.hf = add_bldg(w, 0, bldg_of_beh(8), 19, 4);
        ids.sp = add_bldg(w, 0, bldg_of_beh(13), 24, 4);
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
        ids.dev1 = add_u(0, unit_of_beh(7, false), 30, 25);
        ids.dev2 = add_u(0, unit_of_beh(7, false), 32, 25);
        ids.sab = add_u(0, gd.special_indices.unit_saboteur, 34, 25);
        ids.etank = add_u(1, unit_of_beh(0, true), 23, 21);
        w.rebuild_occupancy(gd);
        for (uint8_t s = 0; s < 8; ++s) w.recalc_power(s, gd);
        for (int t = 0; t < 2; ++t) w.step(gd, nullptr);   // object indices, original fields, at rest
        w.tick = 0;
        return true;
    };
    GameWorld base;
    const bool base_ok = make_base(base);
    auto sel = [](GameWorld& w, std::initializer_list<int> u_ids, std::initializer_list<int> b_ids = {}) {
        w.deselect_all();
        for (auto& u : w.mission.units) u.selected = false;
        for (auto& b : w.mission.buildings) b.selected = false;
        for (int id : u_ids) if (auto* u = w.find_unit(id)) u->selected = true;
        for (int id : b_ids) if (auto* b = w.find_building(id)) b->selected = true;
    };
    auto U = [](const GameWorld& w, int id) -> const UnitEntity* { return w.find_unit(id); };
    auto B = [](const GameWorld& w, int id) -> const BuildingEntity* { return w.find_building(id); };

    // 1. Latency: a single-player node runs on the ModelTick of tick + DAT_004e3ae8 (= 2, .data 0x4e3b24),
    //    0x45b9b0: +0x08 = DAT_004e3ae8 + tick; 0x8fcb00 runs it when +0x08 == tick.
    {
        GameWorld w;
        make_base(w);
        sel(w, {ids.tank});
        w.command_move(30 * 32 + 16, 30 * 32 + 16, gd, nullptr);
        const bool queued = w.pending_orders.size() == 1 && w.pending_orders[0].exec_tick == 2u &&
                            U(w, ids.tank)->st == OrigState::Idle;
        w.step(gd, nullptr);
        const bool not_yet = U(w, ids.tank)->st == OrigState::Idle && w.pending_orders.size() == 1;
        w.step(gd, nullptr);
        const bool ran = U(w, ids.tank)->st == OrigState::Move && U(w, ids.tank)->dest_x == 30 && w.pending_orders.empty();
        std::printf("  [Info] orig orders latency: queued=%d not_yet=%d ran=%d\n", queued, not_yet, ran);
        check(base_ok && queued && not_yet && ran, "orig orders: single-player nodes run 2 ticks later (DAT_004e3ae8 = 2, 0x45b9b0 / 0x8fcb00)");
    }

    // 2. Single player and multiplayer: the same client call gives the same node and the same result.
    //    A: GameWorld::submit_order (latency 2) issued on tick 3; B: LockstepSession::submit_local_order
    //    (latency 5) issued on tick 0 -- both run on tick 5. Every field of the sync CRC must agree for 30 ticks.
    struct Case {
        const char* name;
        std::function<void(GameWorld&)> setup;
        std::function<void(GameWorld&)> issue;
        std::function<bool(const GameWorld&)> effect;
    };
    const int tank_type = unit_of_beh(0, true);
    int build_type = -1;   // a vehicle the side can build (0x8fc900 list)
    for (int t : base.side_buildable_units(0, gd)) {
        if (t >= 0 && t < static_cast<int>(gd.units.size()) && gd.units[t].is_infantry == 0) { build_type = t; break; }
    }
    std::vector<Case> cases = {
        {"0x13 Move", [&](GameWorld& w) { sel(w, {ids.tank, ids.tank2}); },
         [&](GameWorld& w) { w.command_move(30 * 32 + 16, 32 * 32 + 16, gd, nullptr); },
         [&](const GameWorld& w) { return U(w, ids.tank)->st == OrigState::Move && U(w, ids.tank)->dest_x == 30 && U(w, ids.tank)->dest_y == 32; }},
        {"0x13 Move harvester to spice -> 0xb", [&](GameWorld& w) { sel(w, {ids.harv}); },
         [&](GameWorld& w) { w.command_move(31 * 32 + 16, 40 * 32 + 16, gd, nullptr); },
         [&](const GameWorld& w) { return U(w, ids.harv)->st == OrigState::HarvestB && U(w, ids.harv)->saved_goal_tx == 31; }},
        {"0x14 AttackUnit", [&](GameWorld& w) { sel(w, {ids.tank, ids.harv}); },
         [&](GameWorld& w) { w.command_attack_unit(ids.etank, gd, nullptr); },
         [&](const GameWorld& w) { return U(w, ids.tank)->st == OrigState::AttackUnit && U(w, ids.tank)->target_entity_id == ids.etank; }},
        {"0x15 AttackBuilding", [&](GameWorld& w) { sel(w, {ids.tank}); },
         [&](GameWorld& w) { w.command_attack_building(ids.ebld, gd, nullptr); },
         [&](const GameWorld& w) { return U(w, ids.tank)->st == OrigState::AttackBuilding && U(w, ids.tank)->target_entity_id == ids.ebld; }},
        {"0x16 AttackTile", [&](GameWorld& w) { sel(w, {ids.tank}); },
         [&](GameWorld& w) { w.command_attack_ground(26 * 32 + 3, 27 * 32 + 30, gd, nullptr); },
         [&](const GameWorld& w) { return U(w, ids.tank)->st == OrigState::AttackTile && U(w, ids.tank)->dest_x == 26 && U(w, ids.tank)->dest_y == 27; }},
        {"0x17 HarvesterReturn", [&](GameWorld& w) { sel(w, {ids.harv}); },
         [&](GameWorld& w) { w.command_return_refinery(ids.ref, gd, nullptr); },
         [&](const GameWorld& w) { return U(w, ids.harv)->st >= OrigState::HarvestD && U(w, ids.harv)->st <= OrigState::Harvest10; }},
        {"0x18 Guard", [&](GameWorld& w) { sel(w, {ids.tank, ids.harv}); },
         [&](GameWorld& w) { w.command_guard(gd); },
         [&](const GameWorld& w) { return U(w, ids.tank)->st == OrigState::AttackTarget && U(w, ids.harv)->st != OrigState::AttackTarget; }},
        {"0x19 Scatter", [&](GameWorld& w) { sel(w, {ids.tank, ids.tank2}); },
         [&](GameWorld& w) { w.command_scatter(gd, nullptr); },
         [&](const GameWorld& w) { return U(w, ids.tank)->st == OrigState::Move || U(w, ids.tank)->st == OrigState::MoveAside ||
                                          U(w, ids.tank)->bf_x != 22 || U(w, ids.tank)->bf_y != 25; }},
        {"0x1a Retreat", [&](GameWorld& w) { sel(w, {ids.tank}); },
         [&](GameWorld& w) { w.command_retreat(gd, nullptr); },
         [&](const GameWorld& w) { return U(w, ids.tank)->st == OrigState::Move; }},
        {"0x1b Ally", [&](GameWorld&) {},
         [&](GameWorld& w) { w.submit_order(origorders::pack_459b50_ally(0, 1)); },
         [&](const GameWorld& w) { return w.mission.diplomacy[0][1] == 0; }},
        {"0x1c/0x1d Stop", [&](GameWorld& w) {
             sel(w, {ids.tank}, {ids.tur});
             if (auto* b = w.find_building(ids.tur)) b->bst = 4;
         },
         [&](GameWorld& w) { w.command_stop(); },
         // 0x4576b0: state 7 to blockTo (the unit at rest arrives at once and is back in state 2), prevState 1
         [&](const GameWorld& w) { const auto* t = U(w, ids.tank);
                                   return t->dest_x == t->bt_x && t->dest_y == t->bt_y && t->prev_st == OrigState::None &&
                                          B(w, ids.tur)->bst == 2; }},
        {"0x1e BuildingAttackUnit", [&](GameWorld& w) { sel(w, {}, {ids.tur}); },
         [&](GameWorld& w) { w.submit_order(origorders::pack_459d20_bldg_attack_unit(w, gd, 0, ids.etank)); },
         [&](const GameWorld& w) { return B(w, ids.tur)->bst == 4 && B(w, ids.tur)->manual_target_id == ids.etank; }},
        {"0x1f BuildingAttackBuilding", [&](GameWorld& w) { sel(w, {}, {ids.tur}); },
         [&](GameWorld& w) { w.submit_order(origorders::pack_459de0_bldg_attack_bldg(w, gd, 0, ids.ebld)); },
         [&](const GameWorld& w) { return B(w, ids.tur)->bst == 5 && B(w, ids.tur)->manual_target_is_bldg; }},
        {"0x20 SetPrimary", [&](GameWorld&) {},
         [&](GameWorld& w) { w.set_primary_building(ids.bar2, gd, nullptr); },
         [&](const GameWorld& w) { return B(w, ids.bar2)->is_primary && !B(w, ids.bar1)->is_primary; }},
        {"0x21 Repair (pad)", [&](GameWorld& w) { sel(w, {ids.tank}); if (auto* u = w.find_unit(ids.tank)) u->hp /= 2; },
         [&](GameWorld& w) { w.command_repair_at_pad(ids.pad, gd, nullptr); },
         [&](const GameWorld& w) { return U(w, ids.tank)->st >= OrigState::RepairPad18 && U(w, ids.tank)->st <= OrigState::RepairPad1A; }},
        {"0x22 ToggleRepair", [&](GameWorld& w) { if (auto* b = w.find_building(ids.bar1)) b->hp /= 2; },
         [&](GameWorld& w) { w.toggle_repair_at(4, 10, gd, nullptr); },
         [&](const GameWorld& w) { return B(w, ids.bar1)->repairing; }},
        {"0x23 Sell", [&](GameWorld&) {},
         [&](GameWorld& w) { w.sell_building_at(8, 10, gd, nullptr); },
         [&](const GameWorld& w) { const auto* b = B(w, ids.bar2); return b == nullptr || (b->bflags & 0xcu) != 0 || b->bst == 0x11; }},
        {"0x24 BuildBldgPick", [&](GameWorld&) {},
         [&](GameWorld& w) { w.start_building_production(bldg_of_beh(11), gd, nullptr); },
         [&](const GameWorld& w) { return w.economy[0].bldg_queue.building_type == bldg_of_beh(11); }},
        {"0x25 BuildBldgCancel (hold)", [&](GameWorld& w) {
             w.economy[0].bldg_queue = ProductionQueue{}; w.economy[0].bldg_queue.building_type = bldg_of_beh(11);
             w.economy[0].bldg_queue.progress = 100;
         },
         [&](GameWorld& w) { w.cancel_building_production(gd, nullptr); },
         [&](const GameWorld& w) { return w.economy[0].bldg_queue.paused; }},
        {"0x26 PlaceBuilding", [&](GameWorld& w) {
             w.economy[0].bldg_queue = ProductionQueue{}; w.economy[0].bldg_queue.building_type = bldg_of_beh(11);
             w.economy[0].bldg_queue.progress = GameWorld::kBuildMaxProgress;
         },
         [&](GameWorld& w) { w.submit_order(origorders::pack_459fd0_place(0, bldg_of_beh(11), 12, 10)); },
         [&](const GameWorld& w) {
             for (const auto& b : w.mission.buildings) if (b.alive && b.tile_x == 12 && b.tile_y == 10) return w.economy[0].bldg_queue.building_type == -1;
             return false;
         }},
        {"0x27 BuildUnitPick", [&](GameWorld&) {},
         [&](GameWorld& w) { w.start_unit_production(build_type, gd, nullptr); },
         [&](const GameWorld& w) { return build_type >= 0 && w.economy[0].unit_queues[test_slot(w, 0, build_type)].building_type == build_type; }},
        {"0x28 BuildUnitCancel (hold)", [&](GameWorld& w) {
             auto& q = w.economy[0].unit_queues[test_slot(w, 0, build_type)];
             q = ProductionQueue{}; q.building_type = build_type; q.progress = 50;
         },
         [&](GameWorld& w) { w.cancel_unit_production(gd, nullptr, build_type); },
         [&](const GameWorld& w) { return build_type >= 0 && w.economy[0].unit_queues[test_slot(w, 0, build_type)].paused; }},
        {"0x29 StarportPick", [&](GameWorld& w) { w.economy[0].starport_stock[tank_type] = 3; w.economy[0].starport_prices[tank_type] = 500; },
         [&](GameWorld& w) { w.starport_add_to_basket(tank_type, gd, nullptr); },
         [&](const GameWorld& w) { return w.economy[0].starport_basket[tank_type] == 1 && w.economy[0].starport_basket_cost == 500; }},
        {"0x2a StarportUnpick", [&](GameWorld& w) {
             w.economy[0].starport_stock[tank_type] = 2; w.economy[0].starport_prices[tank_type] = 500;
             w.economy[0].starport_basket[tank_type] = 1; w.economy[0].starport_basket_cost = 500;
         },
         [&](GameWorld& w) { w.starport_remove_from_basket(tank_type, gd, nullptr); },
         [&](const GameWorld& w) { return w.economy[0].starport_basket[tank_type] == 0 && w.economy[0].starport_stock[tank_type] == 3; }},
        {"0x2b StarportPurchase", [&](GameWorld& w) {
             w.economy[0].starport_prices[tank_type] = 500; w.economy[0].starport_basket[tank_type] = 1; w.economy[0].starport_basket_cost = 500;
         },
         [&](GameWorld& w) { w.starport_purchase_basket(gd, nullptr); },
         [&](const GameWorld& w) { return w.economy[0].deliveries[0].active != 0 || w.economy[0].frigate_inbound != 0; }},
        {"0x2c StarportCancel", [&](GameWorld& w) {
             w.economy[0].starport_prices[tank_type] = 500; w.economy[0].starport_basket[tank_type] = 2; w.economy[0].starport_basket_cost = 1000;
         },
         [&](GameWorld& w) { w.starport_refund_basket(&gd); },
         [&](const GameWorld& w) { return w.economy[0].starport_basket[tank_type] == 0 && w.economy[0].starport_basket_cost == 0; }},
        {"0x2d UpgradePick", [&](GameWorld& w) {
             // the previous upgrade's +0x265fc / +0x26600 must not survive the pick (disasm 0x4573c9 / 0x4573d0)
             w.economy[0].upgrade_prev_progress = 77;
             w.economy[0].upgrade_paid_f32 = 0x42c80000u;
         },
         [&](GameWorld& w) {
             for (const auto& b : w.mission.buildings)
                 if (b.alive && b.side == 0 && d2k::origprod::orig_4431d0_can_upgrade(w, gd, 0, gd.buildings[b.type].building_group)) { w.start_upgrade_building_type(b.type, gd, nullptr); break; }
         },
         [&](const GameWorld& w) { return w.economy[0].upgrading_group >= 0 && w.economy[0].upgrade_bldg_id != 0 &&
                                          w.economy[0].upgrade_prev_progress != 77 &&
                                          w.economy[0].upgrade_paid_f32 != 0x42c80000u; }},
        {"0x2e UpgradeCancel (hold)", [&](GameWorld& w) {
             for (const auto& b : w.mission.buildings) {
                 if (b.alive && b.side == 0 && d2k::origprod::orig_4431d0_can_upgrade(w, gd, 0, gd.buildings[b.type].building_group)) {
                     w.economy[0].upgrade_bldg_id = b.id;
                     w.economy[0].upgrading_group = gd.buildings[b.type].building_group;
                     break;
                 }
             }
         },
         [&](GameWorld& w) { w.pause_or_cancel_upgrade(gd, nullptr); },
         [&](const GameWorld& w) { return w.economy[0].upgrade_bldg_id != 0 && w.economy[0].upgrade_paused; }},
        {"0x2f Deploy (MCV)", [&](GameWorld& w) { sel(w, {ids.mcv}); },
         [&](GameWorld& w) { w.deploy_selected_mcv(gd, nullptr); },
         [&](const GameWorld& w) { const auto* m = U(w, ids.mcv); return m == nullptr || m->st == OrigState::DeployMCV; }},
        {"0x30 SpecialWeapon (Death Hand)", [&](GameWorld& w) {
             add_bldg(w, 0, bldg_of_beh(17), 30, 10);
             charge_special(w, 0, gd.special_indices.unit_death_hand, gd);
         },
         [&](GameWorld& w) { w.submit_order(origorders::pack_45a440_special(0, 10, 40, 40)); },
         [&](const GameWorld& w) {
             for (const auto& u : w.mission.units) if (u.alive && u.type == gd.special_indices.unit_death_hand) return true;
             return false;
         }},
        {"0x31 Surrender", [&](GameWorld&) {},
         [&](GameWorld& w) { w.submit_order(origorders::pack_none(0, static_cast<uint8_t>(OrderType::Surrender))); },
         [&](const GameWorld& w) { return w.side_defeated[0] && w.find_unit(ids.tank) == nullptr; }},
        {"0x32 LetAITakeOver", [&](GameWorld&) {},
         [&](GameWorld& w) { w.submit_order(origorders::pack_none(0, static_cast<uint8_t>(OrderType::LetAITakeOver))); },
         [&](const GameWorld& w) { return w.mission.ai_sides[0].ai_active && !w.side_is_human[0]; }},
        {"0x33 ProposeDraw", [&](GameWorld&) {},
         [&](GameWorld& w) { SimOrder o = origorders::pack_none(0, static_cast<uint8_t>(OrderType::WOLProposeDraw)); o.param_u32 = 1; w.submit_order(o); },
         [&](const GameWorld& w) { return w.draw_proposed[0]; }},
        {"0x34 AcceptDraw", [&](GameWorld&) {},
         [&](GameWorld& w) { w.submit_order(origorders::pack_none(0, static_cast<uint8_t>(OrderType::WOLAcceptDraw))); },
         [&](const GameWorld& w) { return w.match_ended_draw; }},
    };
    {
        int n_ok = 0, n = 0;
        std::string bad;
        for (const auto& cs : cases) {
            ++n;
            GameWorld a, b;
            make_base(a);
            make_base(b);
            cs.setup(a);
            cs.setup(b);
            LockstepSession ms;   // idle session: no peers, latency 5 (its own submit path)
            b.order_sink = [&](const SimOrder& o) { ms.submit_local_order(o, b); };
            cs.issue(b);                                            // tick 0 -> runs on tick 5
            for (int t = 0; t < 3; ++t) { a.step(gd, nullptr); b.step(gd, nullptr); }
            cs.issue(a);                                            // tick 3 -> runs on tick 5
            bool same = a.pending_orders.size() == b.pending_orders.size();
            for (size_t k = 0; same && k < a.pending_orders.size(); ++k) {
                const SimOrder& x = a.pending_orders[k];
                const SimOrder& y = b.pending_orders[k];
                same = x.exec_tick == y.exec_tick && x.param_u32 == y.param_u32 && x.unit_count == y.unit_count &&
                       x.param_u16 == y.param_u16 && x.target_x == y.target_x && x.target_y == y.target_y &&
                       x.target_idx == y.target_idx && x.target_side == y.target_side && x.order_type == y.order_type &&
                       x.side == y.side && x.entity_ids == y.entity_ids;   // the same node, field by field
            }
            for (int t = 0; t < 2; ++t) { a.step(gd, nullptr); b.step(gd, nullptr); }
            const bool eff = cs.effect(a) && cs.effect(b);
            for (int t = 0; t < 30 && same; ++t) {
                same = a.compute_sync_crc32() == b.compute_sync_crc32();
                a.step(gd, nullptr);
                b.step(gd, nullptr);
            }
            if (eff && same) ++n_ok;
            else bad += std::string(" [") + cs.name + (eff ? "" : " no-effect") + (same ? "" : " differ") +
                        " q=" + std::to_string(a.pending_orders.size()) + "/" + std::to_string(b.pending_orders.size()) + "]";
        }
        std::printf("  [Info] orig orders SP==MP: %d/%d%s\n", n_ok, n, bad.c_str());
        check(base_ok && n_ok == n, "orig orders: every order type gives the same node and the same sync state through the SP and MP paths");
    }

    // 3. Guard 0x459980 + case 0x18 (.c:225-239): unarmed units are not packed, and the order skips them too.
    {
        GameWorld w;
        make_base(w);
        SimOrder o{};
        o.side = 0; o.order_type = OrderType::UnitGuard; o.unit_count = 2;
        o.entity_ids[0] = static_cast<uint16_t>(ids.harv); o.entity_ids[1] = static_cast<uint16_t>(ids.tank);
        const uint8_t harv_st = U(w, ids.harv)->st;
        w.apply_order(o, gd, nullptr);
        sel(w, {ids.harv, ids.mcv});
        const SimOrder packed = origorders::pack_459980_guard(w, gd, 0);
        const auto* t = U(w, ids.tank);
        const bool ok = U(w, ids.harv)->st == harv_st && t->st == OrigState::AttackTarget && t->saved_goal_tx == t->bt_x &&
                        t->target_entity_id == 0 && packed.unit_count == 0;
        check(base_ok && ok, "orig orders: Guard skips units without a primary weapon (packer 0x459980 and case 0x18)");
    }

    // 4. Deploy 0x2f (.c:605-648) acts on the unit of the node only: the click sends the clicked one.
    {
        GameWorld w;
        make_base(w);
        sel(w, {ids.dev1, ids.dev2});
        w.apply_order(origorders::pack_param(0, static_cast<uint8_t>(OrderType::UnitDeploy), ids.dev1), gd, nullptr);
        const bool ok = U(w, ids.dev1)->st == OrigState::Devastator && U(w, ids.dev2)->st != OrigState::Devastator &&
                        U(w, ids.dev1)->f29 == gd.vars.devastator_explode_delay;
        check(base_ok && ok, "orig orders: Deploy (0x2f) acts only on the unit in the node");
    }

    // 5. Saboteur: the client sends 0x2f only at +0x29 >= 0xa0 (0x8dc980.c:1160-1163); case 0x1c sets
    //    +0x08 |= 0x10 only when clear -- a second order does not uncloak.
    {
        GameWorld w;
        make_base(w);
        auto* s = w.find_unit(ids.sab);
        s->saboteur_cloaked = false;
        s->uflags &= ~0x10u;
        s->cloak_energy = 0x9f;
        const bool gate_lo = !w.client_can_deploy(*s, gd);
        s->cloak_energy = 0xa0;
        const bool gate_hi = w.client_can_deploy(*s, gd);
        const SimOrder d = origorders::pack_param(0, static_cast<uint8_t>(OrderType::UnitDeploy), ids.sab);
        w.apply_order(d, gd, nullptr);
        const bool cloaked = (U(w, ids.sab)->uflags & 0x10u) != 0 && U(w, ids.sab)->saboteur_cloaked;
        w.apply_order(d, gd, nullptr);
        const bool still = (U(w, ids.sab)->uflags & 0x10u) != 0 && U(w, ids.sab)->saboteur_cloaked;
        check(base_ok && gate_lo && gate_hi && cloaked && still, "orig orders: Saboteur cloak needs full energy (client) and cannot be turned off");
    }

    // 6. Repair mode on a vehicle: 0x459690 sends target 0xffff; case 0xe stores it in +0x5a and state 0x18
    //    picks the nearest repair pad itself (0x497b90.c:1432-1447).
    {
        GameWorld w;
        make_base(w);
        auto* t = w.find_unit(ids.tank);
        t->hp /= 2;
        const bool sent = w.toggle_repair_at(t->bf_x, t->bf_y, gd, nullptr);
        const bool node_ok = sent && w.pending_orders.size() == 1 && w.pending_orders[0].target_idx == 0xffffu &&
                             w.pending_orders[0].order_type == OrderType::UnitRepair;
        flush_orders(w, gd);
        const bool st_ok = U(w, ids.tank)->st == OrigState::RepairPad18 && U(w, ids.tank)->repair_pad5a == -1;
        w.step(gd, nullptr);
        const auto* pad = B(w, ids.pad);
        const bool picked = pad && U(w, ids.tank)->repair_pad5a == static_cast<int16_t>(pad->obj_index);
        check(base_ok && node_ok && st_ok && picked, "orig orders: repair order 0xFFFF leaves the pad choice to state 0x18");
    }

    // 7. Retreat without a base: 0x8dc980.c:1537-1546 sends nothing when 0x46e3f0 finds no base position.
    {
        GameWorld w;
        make_base(w);
        for (auto& b : w.mission.buildings) if (b.side == 0) b.alive = false;
        w.rebuild_occupancy(gd);
        sel(w, {ids.tank, ids.harv});
        const uint8_t st0 = U(w, ids.tank)->st;
        const bool sent = w.command_retreat(gd, nullptr);
        w.step(gd, nullptr);
        w.step(gd, nullptr);
        check(base_ok && !sent && w.pending_orders.empty() && U(w, ids.tank)->st == st0,
              "orig orders: Retreat is not sent without a base");
    }

    // 8. Sell (0x456ee0, roadmap 6d): the building stays in its list while anim1 runs backwards, the half
    //    refund is paid when it is removed.
    {
        GameWorld w;
        make_base(w);
        const int32_t funds0 = w.economy[0].available_funds();
        w.submit_order(origorders::pack_param(0, static_cast<uint8_t>(OrderType::SellBuilding), ids.bar2));
        w.step(gd, nullptr);
        w.step(gd, nullptr);
        const auto* b = B(w, ids.bar2);
        const bool selling = b && (b->bflags & origbldg::kFSellAnim) != 0 && w.economy[0].available_funds() == funds0;
        int gone_tick = -1;
        for (int t = 0; t < 400 && gone_tick < 0; ++t) {
            w.step(gd, nullptr);
            if (!B(w, ids.bar2)) gone_tick = t;
        }
        const bool refunded = w.economy[0].available_funds() > funds0;
        std::printf("  [Info] orig orders sell: selling=%d gone_tick=%d refunded=%d\n", selling, gone_tick, refunded);
        check(base_ok && selling && gone_tick > 0 && refunded, "orig orders: Sell goes through the 6d backward animation, refund on removal");
    }

    // 9. Building attack orders (cases 0xb / 0xc, .c:429-489): no range, power or alliance gates.
    {
        GameWorld w;
        make_base(w);
        auto* e = w.find_unit(ids.etank);
        e->x_fp = (45 * 32 + 16) << 16;   // far out of range
        w.economy[0].power_generated = 0;
        SimOrder o{};
        o.side = 0; o.order_type = OrderType::BuildingAttackUnit; o.unit_count = 1;
        o.entity_ids[0] = static_cast<uint16_t>(ids.tur); o.target_idx = static_cast<uint16_t>(ids.etank); o.target_side = 1;
        w.apply_order(o, gd, nullptr);
        const auto* tb = B(w, ids.tur);
        check(base_ok && tb && tb->bst == 4 && tb->manual_target_id == ids.etank,
              "orig orders: building attack orders set state 4 / target without range or power checks");
    }

    // 10. AttackUnit (case 1): no self target, primary weapon only (.c:110-115).
    {
        GameWorld w;
        make_base(w);
        SimOrder o{};
        o.side = 0; o.order_type = OrderType::UnitAttackUnit; o.unit_count = 2;
        o.entity_ids[0] = static_cast<uint16_t>(ids.tank); o.entity_ids[1] = static_cast<uint16_t>(ids.harv);
        o.target_idx = static_cast<uint16_t>(ids.tank); o.target_side = 0;
        const uint8_t hst = U(w, ids.harv)->st;
        w.apply_order(o, gd, nullptr);
        check(base_ok && U(w, ids.tank)->st != OrigState::AttackUnit && U(w, ids.harv)->st == hst,
              "orig orders: AttackUnit excludes the target itself and unarmed units");
    }

    // 12. Save / load keeps the queued nodes (save tail "ORD7"): a node issued before saving runs after loading.
    {
        GameWorld w;
        make_base(w);
        sel(w, {ids.tank});
        w.command_move(33 * 32 + 16, 33 * 32 + 16, gd, nullptr);
        const std::string path = (std::filesystem::temp_directory_path() / "d2k_orders_selftest.sav").string();
        bool ok = save_game(path, w);
        GameWorld l;
        ok = ok && load_game(path, data_dir, gd, l, nullptr);
        ok = ok && l.pending_orders.size() == 1 && l.pending_orders[0].exec_tick == w.pending_orders[0].exec_tick &&
             l.sp_order_seq == w.sp_order_seq;
        if (ok) {
            l.step(gd, nullptr);
            l.step(gd, nullptr);
            const auto* t = l.find_unit(ids.tank);
            ok = t && t->st == OrigState::Move && t->dest_x == 33 && t->dest_y == 33;
        }
        std::error_code ec;
        std::filesystem::remove(path, ec);
        check(base_ok && ok, "orig orders: save / load keeps the pending order nodes");
    }

    // 11. Lockstep: two peers, each submitting its own side's orders through its session and receiving the
    //     other's node (what pump_network does: enqueue_order), keep the same sync CRC every tick.
    {
        GameWorld a, b;
            make_base(a);
            make_base(b);
        LockstepSession sa, sb;
        auto deliver = [&](GameWorld& self, GameWorld& other, const SimOrder& o, LockstepSession& s) {
            s.submit_local_order(o, self);
            SimOrder r = self.pending_orders.back();
            for (const auto& p : self.pending_orders) if (p.order_seq == r.order_seq && p.exec_tick >= r.exec_tick) r = p;
            other.enqueue_order(r);
        };
        bool same = true;
        for (int t = 0; t < 400 && same; ++t) {
            if (t == 1) { sel(a, {ids.tank, ids.tank2}); deliver(a, b, origorders::pack_459450_move(a, 0, 30, 30), sa); }
            if (t == 20) { sel(a, {ids.tank}); deliver(a, b, origorders::pack_4596f0_attack_unit(a, gd, 0, ids.etank), sa); }
            if (t == 40) { sel(a, {ids.tank2}); deliver(a, b, origorders::pack_459a20_scatter(a, 0), sa); }
            if (t == 60) { sel(a, {ids.harv}); deliver(a, b, origorders::pack_459450_move(a, 0, 31, 40), sa); }
            if (t == 80) deliver(a, b, origorders::pack_param(0, static_cast<uint8_t>(OrderType::UnitDeploy), ids.mcv), sa);
            same = a.compute_sync_crc32() == b.compute_sync_crc32();
            a.step(gd, nullptr);
            b.step(gd, nullptr);
        }
        check(base_ok && same, "orig orders: lockstep peers that exchange the order nodes keep the same sync CRC");
    }
}

}  // namespace d2k_selftest
