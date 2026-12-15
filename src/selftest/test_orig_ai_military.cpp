#include "selftest/test_common.h"

namespace d2k_selftest {

// ---- Roadmap 8b: the original CAI military code (task groups, MonitorGroups, attack, defence) ----
void run_orig_ai_military_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd) {
    using namespace d2k;
    namespace off = origai::off;
    auto lcg = [](uint32_t& seed) -> uint32_t {   // 0x4b1810
        seed = seed * 0x343fdu + 0x269ec3u;
        return (seed >> 16) & 0x7fffu;
    };
    auto b2f = [](uint32_t b) { float f; std::memcpy(&f, &b, 4); return f; };
    auto gofs = [](uint32_t g, size_t f) { return off::kGroups + g * off::kGroupStride + f; };
    auto type_of = [&](int beh, bool armed, int inf) {   // inf: -1 any, 0 vehicle, 1 infantry
        for (size_t i = 0; i < gd.units.size() && i < 60; ++i) {
            const auto& t = gd.units[i];
            if (t.behavior != beh) continue;
            if (armed && t.primary_weapon < 0) continue;
            if (inf == 0 && t.is_infantry != 0) continue;
            if (inf == 1 && t.is_infantry == 0) continue;
            return static_cast<int>(i);
        }
        return -1;
    };
    auto bldg_of_beh = [&](int beh) {
        for (size_t i = 0; i < gd.buildings.size(); ++i) if (gd.buildings[i].behavior == beh) return static_cast<int>(i);
        return -1;
    };
    auto add_bldg = [&](GameWorld& w, uint8_t side, int type, int x, int y) -> BuildingEntity* {
        if (type < 0) return nullptr;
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
        origbldg::orig_init_untracked(w, gd);
        return &w.mission.buildings.back();
    };
    // 2PLAY1 skirmish: side 0 human, side 1 the _PRAC.MIS AI; map objects removed
    auto make_world = [&](GameWorld& w) -> bool {
        SkirmishConfig c{};
        c.map_code = "2PLAY1";
        c.num_ai = 1;
        c.unit_count = 0;
        c.crates_enabled = false;
        c.worms_level = 0;
        if (!w.load_skirmish(data_dir, c, gd, nullptr)) return false;
        w.mission.units.clear();
        w.mission.buildings.clear();
        w.mission.events.clear();
        w.rebuild_occupancy(gd);
        w.pending_orders.clear();
        return true;
    };
    const int tank = type_of(0, true, 0), rifle = type_of(0, true, 1), eng = type_of(3, false, -1);

    // 1. MonitorGroups 0x41d070: one group per call, g = (tick + param) & 0x1f (.c:66-67); its +0x44 age counts
    {
        GameWorld w;
        bool ok = make_world(w) && tank >= 0;
        bool one = ok;
        if (ok) {
            for (uint32_t g = 1; g < 32; ++g) {                       // 31 active task 1 groups, one tank each
                w.cai[1].set_u8(gofs(g, off::kGActive), 1);
                w.cai[1].set_u8(gofs(g, off::kGTask), 1);
                w.cai[1].set_u32(gofs(g, off::kGAge), 0);
                w.cai[1].set_u32(gofs(g, off::kGStr), 1);             // a zero strength deactivates (.c:169-176)
                if (auto* u = w.spawn_unit(1, tank, 4 + static_cast<int>(g % 8) * 2, 4 + static_cast<int>(g / 8) * 2, gd)) {
                    u->group28 = static_cast<uint8_t>(g);
                }
            }
            for (uint32_t t = 1; t <= 64 && one; ++t) {
                w.tick = 1000u + t;
                std::array<uint32_t, 32> before{};
                for (uint32_t g = 0; g < 32; ++g) before[g] = w.cai[1].u32(gofs(g, off::kGAge));
                origai::orig_41d070_monitor_groups(w, gd, 1, (t & 1u) ? 0 : 0x10);
                const uint32_t want = (((t & 1u) ? 0u : 0x10u) + w.tick) & 0x1fu;
                for (uint32_t g = 0; g < 32; ++g) {
                    const uint32_t d = w.cai[1].u32(gofs(g, off::kGAge)) - before[g];
                    if (d != ((g == want && want != 0) ? 1u : 0u)) one = false;
                }
            }
        }
        check(one, "orig AI MonitorGroups 0x41d070: each call visits exactly the group (tick + param) & 0x1f (age +0x44 + 1), none for g = 0");
    }

    // 2. RecalculateSideToAttack 0x41ce50: one sim_rand per side, all 8 sides, enemies or not (disasm 0x41cff9)
    {
        GameWorld w;
        bool ok = make_world(w);
        bool eight = false;
        if (ok) {
            w.sim_seed = 0x2468aceu;
            uint32_t sd = w.sim_seed;
            for (int k = 0; k < 8; ++k) lcg(sd);
            const uint8_t s0 = origai::orig_41ce50_recalc_side_to_attack(w, gd, 1);
            eight = (w.sim_seed == sd) && (s0 < 8);
            // GetBestSideToAttack 0x41cdf0: +0x18 counts down, recalculates at 0 / when the side is 0xff
            w.cai[1].set_u8(off::kAtkSide, 0);
            w.cai[1].set_u32(off::kAtkRecalc, 3);
            const uint32_t s1 = w.sim_seed;
            origai::orig_41cdf0_best_side_to_attack(w, gd, 1);        // 3 -> 2: no recalculation
            eight = eight && w.sim_seed == s1 && w.cai[1].u32(off::kAtkRecalc) == 2;
            w.cai[1].set_u32(off::kAtkRecalc, 1);
            origai::orig_41cdf0_best_side_to_attack(w, gd, 1);        // 1 -> 0: recalculation, +0x18 = 0x19
            eight = eight && w.sim_seed != s1 && w.cai[1].u32(off::kAtkRecalc) == 0x19;
        }
        check(ok && eight, "orig AI RecalculateSideToAttack 0x41ce50: 8 sim_rand draws per call; GetBestSideToAttack 0x41cdf0 recalculates every 25 calls");
    }

    // 3. DoAttackBuildings 0x41c920 timer (disasm 0x41c94f-0x41c99e): (u64)(u32)(pct - r % 2pct) zero-extended,
    //    so r % 2pct > pct gives a huge product whose low 32 bits become +0xf18
    {
        const float c001 = b2f(0x3c23d70au);
        auto host = [&](uint32_t pct, uint32_t r, int32_t rate) {
            const uint32_t v = pct - r % (2u * pct);
            const double x = (static_cast<double>(v) * static_cast<double>(c001) + 1.0) * static_cast<double>(rate);
            return static_cast<uint32_t>(static_cast<uint64_t>(static_cast<int64_t>(x)));
        };
        bool ok = true;
        for (uint32_t r : {0u, 10u, 24u, 25u, 26u, 30u, 49u, 1234u, 32767u}) {
            for (int32_t rate : {15000, 1800, 1}) {
                if (origai::orig_41c920_timer(25, r, rate) != host(25, r, rate)) ok = false;
            }
        }
        const uint32_t normal = origai::orig_41c920_timer(25, 10, 15000);   // r % 50 = 10 -> 115%
        const uint32_t quirk = origai::orig_41c920_timer(25, 30, 15000);    // r % 50 = 30 -> pct - 30 wraps
        std::printf("  [Info] orig AI attack timer: normal=%u quirk=%u (%d)\n", normal, quirk, static_cast<int32_t>(quirk));
        check(ok && normal > 17000u && normal < 17300u && (quirk < 1000u || quirk > 100000u),
              "orig AI DoAttackBuildings 0x41c920: timer = ftol(((u64)(u32)(pct - r % 2pct)) * 0.01f + 1.0) * rate), zero-extension quirk");
    }

    // 4. DoDefence 0x41c270: a building hit within +0x1d38 ticks sends the nearest unit of group +0x1d07 to its
    //    attacker's square (0x423360: infantry first, then the nearest idle one) and sets +0x08 = 1
    {
        GameWorld w;
        bool ok = make_world(w) && tank >= 0;
        bool sent = false, gate = false;
        if (ok) {
            BuildingEntity* b = add_bldg(w, 1, bldg_of_beh(0), 20, 20);
            const int bid = b ? b->id : 0;
            auto spawn_id = [&](uint8_t sd, int ty, int x, int y) { UnitEntity* p = w.spawn_unit(sd, ty, x, y, gd); return p ? p->id : 0; };
            const int atk_id = spawn_id(0, tank, 30, 20);
            const int d1id = spawn_id(1, tank, 22, 24);
            const int d2id = spawn_id(1, tank, 10, 10);
            ok = bid && atk_id && d1id && d2id;
            origmove::orig_update_object_indices(w, 0);              // the per-side +0x8c indices
            origmove::orig_update_object_indices(w, 1);
            if (ok) {
                w.find_unit(d1id)->group28 = 5;
                w.find_unit(d2id)->group28 = 5;
                // ModelAddUnit gives non-local units state 3 outside multiplayer; this case wants idle defenders
                w.set_unit_state(*w.find_unit(d1id), OrigState::Idle, gd);
                w.set_unit_state(*w.find_unit(d2id), OrigState::Idle, gd);
                w.find_unit(atk_id)->bf_x = 30;                       // blockFrom +0x4a / +0x4b (spawn_unit leaves 0)
                w.find_unit(atk_id)->bf_y = 20;
                w.cai[1].set_u8(off::kDefendGroup, 5);
                w.cai[1].set_u8(off::kGuardArea, 1);
                w.cai[1].set_u32(off::kDefendTicks, 25);
                w.cai[1].set_u8(off::kUnitOverride, 0);
                BuildingEntity* bb = w.find_building(bid);
                bb->age41 = 3;
                bb->atk50 = 0;
                bb->atk52_id = atk_id;
                w.tick = 25u * 100u + (bb->obj_index % 25u);
                w.pending_orders.clear();
                origai::orig_41c270_do_defence(w, gd, 1);
                const UnitEntity* a2 = w.find_unit(atk_id);
                for (const auto& o : w.pending_orders) {
                    if (o.side == 1 && o.order_type == OrderType::UnitMove && o.unit_count == 1 && o.entity_ids[0] == d1id &&
                        o.target_x == a2->bf_x && o.target_y == a2->bf_y) sent = true;
                }
                gate = w.cai[1].u8(off::kUnitOverride) == 1;
                // another tick (index % 25 differs): nothing
                w.pending_orders.clear();
                w.tick += 1;
                origai::orig_41c270_do_defence(w, gd, 1);
                gate = gate && w.pending_orders.empty();
            }
        }
        check(ok && sent && gate, "orig AI DoDefence 0x41c270: hit building -> nearest group +0x1d07 unit moves to the attacker (0x423360), +0x08 = 1");
    }

    // 5. DoRepairUnits 0x41e650 / 0x8fcb20 / 0x41e716: only units with +0x2a > 12 and +0x2b > 12, not 0x840,
    //    below the repair threshold, in state 2; one task 0xb group and a 0x21 order (pad 0xffff)
    {
        GameWorld w;
        bool ok = make_world(w) && tank >= 0;
        bool not12 = false, ok13 = false;
        if (ok) {
            w.economy[1].cash = 20000;
            UnitEntity* u = w.spawn_unit(1, tank, 20, 20, gd);
            ok = u != nullptr;
            if (ok) {
                const int uid = u->id;
                const uint8_t rg = w.cai[1].u8(off::kReserveGroup);
                u->group28 = rg;
                u->hp = gd.units[static_cast<size_t>(tank)].max_hp / 10;
                u->st = OrigState::Idle;
                u->ticks_since_attacked = 12;
                u->fired_ago = 200;
                w.cai[1].set_u32(off::kRepairTicksU, 1);
                w.pending_orders.clear();
                origai::orig_41e650_do_repair_units(w, gd, 1, rg, w.cai[1].u8(off::kInitialGroup));
                not12 = w.find_unit(uid)->group28 == rg && w.pending_orders.empty();
                w.find_unit(uid)->ticks_since_attacked = 13;
                w.find_unit(uid)->fired_ago = 13;
                origai::orig_41e650_do_repair_units(w, gd, 1, rg, w.cai[1].u8(off::kInitialGroup));
                const uint8_t ng = w.find_unit(uid)->group28;
                ok13 = ng != rg && ng < 32 && w.cai[1].u8(gofs(ng, off::kGTask)) == 0x0b &&
                       w.cai[1].u8(gofs(ng, off::kGActive)) == 1;
                bool rep = false;
                for (const auto& o : w.pending_orders) {
                    if (o.side == 1 && o.order_type == OrderType::UnitRepair && o.target_idx == 0xffffu) rep = true;
                }
                ok13 = ok13 && rep;
            }
        }
        check(ok && not12 && ok13, "orig AI DoRepairUnits 0x41e650: +0x2a == 12 is not enough, +0x2a/+0x2b > 12 -> task 0xb group + 0x21 order");
    }

    // 6. DoSpecialWeapons 0x422270: only when (tick + side) & 0x1f == 0, and one case ((side + tick) >> 5) & 7 per
    //    call: case 0 (engineers) makes a task 0x10 group (1 escort draw + one GetBestBuilding draw per target
    //    building); case 5..7 does nothing and draws nothing
    {
        GameWorld w;
        bool ok = make_world(w) && eng >= 0 && rifle >= 0;
        bool gate = false, empty = false, c0 = false;
        if (ok) {
            add_bldg(w, 0, bldg_of_beh(0), 40, 40);
            add_bldg(w, 0, bldg_of_beh(0), 44, 40);
            const uint8_t rg = w.cai[1].u8(off::kReserveGroup);
            for (int k = 0; k < 4; ++k) {
                if (auto* u = w.spawn_unit(1, k == 0 ? eng : rifle, 10 + k, 10, gd)) u->group28 = rg;
            }
            origmove::orig_update_object_indices(w, 0);
            origmove::orig_update_object_indices(w, 1);
            {
                const float one = 1.0f;                               // a target priority (+0x121c) for the type
                uint32_t ob;
                std::memcpy(&ob, &one, 4);
                w.cai[1].set_u32(off::kBldgPrio + 4u * static_cast<size_t>(bldg_of_beh(0)), ob);
            }
            w.cai[1].set_u8(off::kAtkSide, 0);                       // GetBestSideToAttack: no recalculation
            w.cai[1].set_u32(off::kAtkRecalc, 1000);
            w.cai[1].set_u32(off::kSpecialDelay, 0);
            auto groups = [&]() { int n = 0; for (uint32_t g = 0; g < 32; ++g) n += w.cai[1].u8(gofs(g, off::kGActive)); return n; };
            const int g0 = groups();
            w.tick = 32u * 8u * 4u + 1u;                              // (tick + 1) & 0x1f != 0
            uint32_t sd = w.sim_seed;
            origai::orig_422270_do_special_weapons(w, gd, 1);
            gate = w.sim_seed == sd && groups() == g0;
            w.tick = 32u * 8u * 4u + 32u * 5u - 1u;                   // case ((1 + tick) >> 5) & 7 = 5
            origai::orig_422270_do_special_weapons(w, gd, 1);
            empty = w.sim_seed == sd && groups() == g0 && w.pending_orders.empty();
            w.tick = 32u * 8u * 5u - 1u;                              // case 0
            sd = w.sim_seed;
            uint32_t want = sd;
            lcg(want);                                                // escorts (line 0x185d)
            lcg(want);                                                // GetBestBuilding: 2 buildings of side 0
            lcg(want);
            origai::orig_422270_do_special_weapons(w, gd, 1);
            bool task10 = false;
            for (uint32_t g = 1; g < 32; ++g) {
                if (w.cai[1].u8(gofs(g, off::kGActive)) && w.cai[1].u8(gofs(g, off::kGTask)) == 0x10) task10 = true;
            }
            c0 = task10 && w.sim_seed == want;
        }
        check(ok && gate && empty && c0, "orig AI DoSpecialWeapons 0x422270: (tick + side) & 0x1f gate, one case per call (case 0 engineers -> task 0x10)");
    }

    // 7. ActivateAI 0x41b250 in a campaign: GroupNewUnits(+0x1d3d, 1) takes the pre-placed units into the task 2
    //    group, and with FreePercentage the splinter 0x41ca60 into "group 0xff" adds a 4th sim_rand draw
    {
        GameWorld w;
        bool ok = make_world(w) && tank >= 0;
        bool d3 = false, d4 = false, grouped = false, freed = false;
        if (ok) {
            w.is_skirmish = false;                                    // DAT_00797e34 != 1, not multiplayer
            w.is_multiplayer = false;
            for (int k = 0; k < 10; ++k) w.spawn_unit(1, tank, 10 + k, 12, gd);
            const OrigAI before = w.cai[1];
            for (int pass = 0; pass < 2; ++pass) {
                w.cai[1] = before;
                w.cai[1].set_u8(off::kFreePct, pass == 0 ? 0 : 50);
                for (auto& u : w.mission.units) u.group28 = 0xff;
                uint32_t sd = 0x1234u;
                w.sim_seed = sd;
                for (int k = 0; k < (pass == 0 ? 3 : 4); ++k) lcg(sd);
                origai::orig_41b250_activate_ai(w, gd, 1);
                const uint8_t ig = w.cai[1].u8(off::kInitialGroup);
                int in_g = 0, none = 0;
                for (const auto& u : w.mission.units) {
                    if (u.side != 1) continue;
                    if (u.group28 == ig) ++in_g;
                    if (u.group28 == 0xff) ++none;
                }
                if (pass == 0) {
                    d3 = w.sim_seed == sd;
                    grouped = in_g == 10 && none == 0 && w.cai[1].u8(gofs(ig, off::kGTask)) == 2 &&
                              w.cai[1].u32(gofs(ig, off::kGStr)) != 0;
                } else {
                    d4 = w.sim_seed == sd;
                    freed = none > 0 && in_g + none == 10;           // (a wrapped pct - r takes them all)
                }
            }
        }
        check(ok && d3 && d4 && grouped && freed,
              "orig AI ActivateAI (campaign): pre-placed units join the +0x1d3d task 2 group; FreePercentage adds the splinter's sim_rand (3 -> 4 draws)");
    }

    // 8. AI vs AI 6000 / 20000 ticks: no stall, the same CRC twice, attack waves happen and both sides fight
    {
        const AiBenchResult a6 = run_ai_bench(data_dir, gd, 6000, 4242u);
        const AiBenchResult b6 = run_ai_bench(data_dir, gd, 6000, 4242u);
        const AiBenchResult a20 = run_ai_bench(data_dir, gd, 20000, 4242u);
        const AiBenchResult b20 = run_ai_bench(data_dir, gd, 20000, 4242u);
        print_ai_bench("8b-6000", a6, 6000);
        print_ai_bench("8b-20000", a20, 20000);
        const int waves = a20.side[0].waves + a20.side[1].waves;
        check(a6.ok && a20.ok && a6.crc == b6.crc && a20.crc == b20.crc && a20.ticks_run == 20000 && a20.max_idle_stretch < 4000 &&
                  waves > 0,
              "orig AI military vs AI: 20000 ticks without a stall, attack waves (0x41c920), two runs give the same CRC");
    }
}

}  // namespace d2k_selftest
