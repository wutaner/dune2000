#include "selftest/test_common.h"

namespace d2k_selftest {

// Roadmap step 7: ProcessOrder 0x457810 (orig_orders.cpp), the order queue latency and the single-player /
// multiplayer paths. Evidence lines quoted in the checks refer to re/decompiled/functions/<addr>.c.
// ---- Roadmap 8a: the original CAI economy code (src/game/orig_ai.*) ----
void run_orig_ai_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd) {
    using namespace d2k;
    namespace off = origai::off;
    auto lcg = [](uint32_t& seed) -> uint32_t {   // 0x4b1810
        seed = seed * 0x343fdu + 0x269ec3u;
        return (seed >> 16) & 0x7fffu;
    };
    auto f32b = [](float f) { uint32_t b; std::memcpy(&b, &f, 4); return b; };
    auto b2f = [](uint32_t b) { float f; std::memcpy(&f, &b, 4); return f; };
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
        origbldg::orig_init_untracked(w, gd);
        w.validate_side_queues_and_prereqs(side, gd);
        return b.id;
    };
    // 2PLAY1 skirmish: side 0 human, side 1 the _PRAC.MIS AI; the map objects are removed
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
        w.rebuild_occupancy(gd);
        w.pending_orders.clear();
        return true;
    };
    const uint8_t house1 = 1;
    auto my_b = [&](GameWorld& w, int grp) { return MissionState::resolve_building_for_house(static_cast<uint8_t>(grp), w.mission.side_house[1] & 7u, gd); };

    // 1. ActivateAI 0x41b250: exactly 3 sim_rand draws (.c:30/35/39), +0xf68 / +0xf18 / +0xf24 as the x87
    //    computes them (PC53: double rounding of each product), difficulty 2 -> +0x1d2c * 0.75.
    {
        GameWorld w;
        bool ok = make_world(w);
        bool draws3 = false, vals = false, hard = false;
        if (ok) {
            const OrigAI before = w.cai[1];
            for (uint32_t seed : {1u, 0x12345678u, 0xdeadbeefu, 777u}) {
                w.cai[1] = before;
                w.sim_seed = seed;
                uint32_t sd = seed;
                const uint32_t r1 = lcg(sd), r2 = lcg(sd), r3 = lcg(sd);
                origai::orig_41b250_activate_ai(w, gd, 1);
                draws3 = (w.sim_seed == sd);
                if (!draws3) break;
                const uint32_t pct = before.u8(off::kTimingPct);
                const double c001 = static_cast<double>(b2f(0x3c23d70au));
                const float f68 = static_cast<float>(static_cast<double>(static_cast<int32_t>(r1 % 30u + 60u)) * c001);
                const int32_t v2 = static_cast<int32_t>(pct - r2 % (2u * pct) + 100u);
                const int32_t v3 = static_cast<int32_t>(pct - r3 % (2u * pct) + 100u);
                const int32_t f18 = static_cast<int32_t>(static_cast<int64_t>(
                    (static_cast<double>(v2) * c001) * static_cast<double>(before.i32(off::kFirstAttack))));
                const int32_t f24 = static_cast<int32_t>(static_cast<int64_t>(
                    static_cast<double>(before.u32(off::kF1C)) * (static_cast<double>(v3) * c001)));
                vals = w.cai[1].u32(off::kBuyMult) == f32b(f68) && w.cai[1].i32(off::kAttackTimer) == f18 &&
                       w.cai[1].i32(off::kF24) == f24 && w.cai[1].u8(off::kInitialGroup) == 1 &&
                       w.cai[1].u8(off::kReserveGroup) == 2 && w.cai[1].u8(off::kGroups + 1 * off::kGroupStride + off::kGTask) == 2;
                if (!vals) {
                    std::printf("  [Info] ActivateAI seed %08x: f68 %08x/%08x f18 %d/%d f24 %d/%d\n", seed, w.cai[1].u32(off::kBuyMult),
                                f32b(f68), w.cai[1].i32(off::kAttackTimer), f18, w.cai[1].i32(off::kF24), f24);
                    break;
                }
            }
            w.cai[1] = before;
            w.difficulty = 2;
            const uint32_t br = before.u32(off::kBuildRate);
            origai::orig_41b250_activate_ai(w, gd, 1);
            hard = w.cai[1].u32(off::kBuildRate) == static_cast<uint32_t>(static_cast<int64_t>(static_cast<double>(br) * 0.75));
        }
        check(ok && draws3 && vals && hard,
              "orig ActivateAI 0x41b250: 3 sim_rand draws, +0xf68 / +0xf18 / +0xf24 bit-exact (x87 PC53), Hard +0x1d2c * 0.75");
    }

    // 2. FindBestUnitToBuild 0x41b910 scoring (disasm 0x41ba8e-0x41bb2d) against the host double / float
    //    arithmetic (IEEE double = x87 with precision control 53 bits for these ranges).
    {
        uint32_t sd = 0x8a8a8a8au;
        const float ratios[] = {0.0f, 0.01f, 1.0f, 3.0f, 0.5f, 2.6f, 9.2f, 0.33f, 100.0f, 1e-3f};
        int n = 0, bad = 0, nan_cases = 0;
        for (int k = 0; k < 40000; ++k) {
            const float r = ratios[lcg(sd) % 10u];
            float sum = ratios[lcg(sd) % 10u] + r + ratios[lcg(sd) % 10u];
            if ((lcg(sd) & 15u) == 0) sum = 0.0f;
            uint32_t cnt = lcg(sd) % 9u, sum_cnt = cnt + lcg(sd) % 20u;
            if ((lcg(sd) & 7u) == 0) { cnt = 0; sum_cnt = 0; }
            const uint32_t rv = lcg(sd);
            const uint8_t jit = static_cast<uint8_t>(1u + lcg(sd) % 60u);
            float best = (lcg(sd) & 3u) == 0 ? 100000.0f : static_cast<float>(lcg(sd) % 500u) * 0.37f;
            if ((lcg(sd) & 31u) == 0) best = std::numeric_limits<float>::quiet_NaN();
            const origai::UnitScore got = origai::orig_41b910_score(f32b(r), f32b(sum), cnt, sum_cnt, rv, jit, f32b(best));
            const double q1 = static_cast<double>(r) / static_cast<double>(sum);
            const float q1f = static_cast<float>(q1);
            const double c = static_cast<double>(cnt) / static_cast<double>(sum_cnt);
            const float cf = static_cast<float>(c);
            double score;
            bool rolled = false;
            if (q1 == 0.0 || std::isnan(q1)) {
                score = 100000.0;
            } else {
                rolled = true;
                score = static_cast<double>(cf) / static_cast<double>(q1f);
                score = score * static_cast<double>(static_cast<int32_t>(rv % jit + 100u));
                score = score * static_cast<double>(b2f(0x3c23d70au));
            }
            const bool taken = std::isnan(score) || std::isnan(best) || score < static_cast<double>(best);
            const float sf = static_cast<float>(score);
            const bool same_val = std::isnan(sf) ? std::isnan(b2f(got.score_f32)) : (f32b(sf) == got.score_f32);
            if (std::isnan(score)) ++nan_cases;
            ++n;
            if (!same_val || taken != got.taken || rolled != got.rolled) ++bad;
        }
        std::printf("  [Info] orig 0x41b910 score: %d cases (%d NaN), %d differ\n", n, nan_cases, bad);
        check(bad == 0 && nan_cases > 0, "orig FindBestUnitToBuild 0x41b910: x87 score bit-identical to the host double/float model");
    }

    // 3. FindBestUnitToBuild with no unit of any listed type (sum of counts 0): 0/0 is NaN for every
    //    candidate, fcom is unordered, so the LAST listed type wins; one draw per listed type with ratio != 0.
    {
        GameWorld w;
        bool ok = make_world(w);
        int got = -2, want = -1;
        bool draws = false;
        if (ok) {
            add_bldg(w, 1, my_b(w, 0), 40, 40);                        // construction yard
            add_bldg(w, 1, my_b(w, gd.special_indices.bgrp_barracks), 46, 40);
            add_bldg(w, 1, my_b(w, gd.special_indices.bgrp_light_factory), 40, 46);
            w.economy[1].cash = 50000;
            const auto icons = w.side_buildable_units(1, gd);
            int listed_nonzero = 0;
            for (int t = 0; t < 60; ++t) {
                if (std::find(icons.begin(), icons.end(), t) == icons.end()) continue;
                want = t;
                if (w.cai[1].u32(off::kUnitRatio + 4u * static_cast<size_t>(t)) != 0) ++listed_nonzero;
            }
            uint32_t sd = w.sim_seed;
            for (int i = 0; i < listed_nonzero; ++i) lcg(sd);
            got = origai::orig_41b910_find_best_unit(w, gd, 1);
            draws = (w.sim_seed == sd) && listed_nonzero > 1;
        }
        std::printf("  [Info] orig 0x41b910 no units: got %d want %d draws=%d\n", got, want, draws ? 1 : 0);
        check(ok && got == want && draws, "orig FindBestUnitToBuild 0x41b910: with no units the last listed type wins (NaN compare), one draw per ratio != 0");
    }

    // 4. Harvester refill (0x41b910.c:40-51): harvesters < refineries * +0x1d04 -> the harvester as soon as
    //    cash + spice >= its cost (CanBuildUnit 0x41b850), whatever the cash stash (+0x106c = 2575).
    {
        GameWorld w;
        bool ok = make_world(w);
        int at_cost = -2, below = -2;
        if (ok) {
            add_bldg(w, 1, my_b(w, 0), 40, 40);
            add_bldg(w, 1, my_b(w, gd.special_indices.bgrp_refinery), 46, 40);
            add_bldg(w, 1, my_b(w, gd.special_indices.bgrp_heavy_factory), 40, 46);
            const int ht = gd.special_indices.unit_harvester;
            const int cost = w.unit_cost_for_side(ht, 1, gd);
            ok = cost > 0 && cost < static_cast<int>(w.cai[1].u32(off::kStash + 24));
            w.economy[1].cash = cost;
            w.economy[1].spice = 0;
            at_cost = origai::orig_41b910_find_best_unit(w, gd, 1);
            ok = ok && w.cai[1].u8(off::kNeedHarv) == 1;
            w.economy[1].cash = cost - 1;
            below = origai::orig_41b910_find_best_unit(w, gd, 1);
            ok = ok && at_cost == ht && below != ht;
        }
        std::printf("  [Info] orig harvester refill: at_cost=%d below=%d\n", at_cost, below);
        check(ok, "orig 0x41b910: a missing harvester is built when cash + spice >= its cost, without the cash stash");
    }

    // 5. DoRepairs 0x41bf00: (index % +0x1d0c == tick % +0x1d0c), template +0x58 & 0x200,
    //    hp < ftol(template max hp * float +0x13ac[type]), cash + spice > 10 -> +0x28 |= 1.
    {
        GameWorld w;
        bool ok = make_world(w);
        bool below = false, at_thr = false, poor = false, other_tick = false;
        if (ok) {
            int type = -1;
            for (size_t i = 0; i < gd.buildings.size(); ++i) {
                if ((gd.buildings[i].default_bldg_flags & 0x200u) != 0 && gd.buildings[i].behavior != 2) { type = static_cast<int>(i); break; }
            }
            const int id = add_bldg(w, 1, type, 40, 40);
            BuildingEntity* b = w.find_building(id);
            ok = type >= 0 && b != nullptr;
            if (ok) {
                const uint32_t mod = w.cai[1].u32(off::kRepairTicks);
                const float rv = b2f(w.cai[1].u32(off::kBldgRepair + 4u * static_cast<size_t>(type)));
                const int32_t thr = static_cast<int32_t>(static_cast<int64_t>(static_cast<double>(static_cast<uint32_t>(gd.buildings[type].max_hp)) * static_cast<double>(rv)));
                auto run = [&](int32_t hp, int32_t funds, uint32_t tick) {
                    b = w.find_building(id);
                    b->repairing = false;
                    b->hp = hp;
                    w.economy[1].cash = funds;
                    w.economy[1].spice = 0;
                    w.tick = tick;
                    origai::orig_41bf00_do_repairs(w, gd, 1);
                    return w.find_building(id)->repairing;
                };
                const uint32_t t0 = (b->obj_index % mod) + mod * 5u;
                below = run(thr - 1, 11, t0);
                at_thr = !run(thr, 11, t0);
                poor = !run(thr - 1, 10, t0);
                other_tick = !run(thr - 1, 11, t0 + 1);
            }
        }
        check(ok && below && at_thr && poor && other_tick,
              "orig DoRepairs 0x41bf00: per-building index cadence, hp < ftol(max * +0x13ac), cash + spice > 10");
    }

    // 6. Berserk sale (0x41b610.c:65-75): with +0x1e set, every building with (+0x28 & 0x4000006) == 0 draws
    //    one sim_rand; (r & 0x1f) == 0 and not a wall -> sale node 0x23 through the queue and +0x28 |= 0x4000000.
    {
        auto setup = [&](GameWorld& x) -> bool {
            if (!make_world(x)) return false;
            add_bldg(x, 1, my_b(x, 0), 30, 30);
            for (int k = 0; k < 6; ++k) add_bldg(x, 1, my_b(x, 3), 34 + 3 * (k % 3), 30 + 3 * (k / 3));   // wind traps
            x.economy[1].cash = 50000;
            x.tick = 3;   // no other cadence of DoAI or the military placeholder fires on (tick, side) = (3, 1)
            return true;
        };
        bool ok = true;
        int extra_draws = -1, eligible = 0, sales = 0, want_sales = 0;
        bool nodes_ok = true;
        // seeds until the replay predicts at least one sale (each building sells with probability 1/32)
        for (uint32_t seed = 1; ok && seed < 200 && want_sales == 0; ++seed) {
        GameWorld w, w0;
        ok = setup(w) && setup(w0);
        w.sim_seed = w0.sim_seed = seed * 0x9e3779b9u;
        eligible = 0;
        sales = 0;
        if (ok) {
            origai::orig_41b610_do_ai(w0, gd, nullptr, 1);
            const uint32_t seed0 = w.sim_seed;
            uint32_t sd = seed0;
            auto count_draws = [&](uint32_t from, uint32_t to) {
                int n = 0;
                uint32_t x = from;
                while (x != to && n < 10000) { lcg(x); ++n; }
                return n;
            };
            const int base_draws = count_draws(seed0, w0.sim_seed);
            w.cai[1].set_u8(off::kBerserk, 1);
            for (const auto& b : w.mission.buildings) {
                if (b.alive && b.side == 1 && (origbldg::flags28(b) & 0x4000006u) == 0) ++eligible;
            }
            // replay: the berserk loop comes after the base draws
            for (int i = 0; i < base_draws; ++i) lcg(sd);
            for (const auto& b : w.mission.buildings) {
                if (!b.alive || b.side != 1 || (origbldg::flags28(b) & 0x4000006u) != 0) continue;
                if ((lcg(sd) & 0x1fu) == 0 && gd.buildings[b.type].behavior != 0x0e) ++want_sales;
            }
            const size_t q0 = w.pending_orders.size();
            origai::orig_41b610_do_ai(w, gd, nullptr, 1);
            extra_draws = count_draws(seed0, w.sim_seed) - base_draws;
            for (size_t k = q0; k < w.pending_orders.size(); ++k) {
                const auto& o = w.pending_orders[k];
                if (o.side == 1 && o.order_type == OrderType::SellBuilding) {
                    ++sales;
                    const BuildingEntity* sb = w.find_building(o.entity_ids[0]);
                    nodes_ok = nodes_ok && sb && (sb->bflags & 0x4000000u) != 0 && o.exec_tick == w.tick + 2u;
                }
            }
        }
        }
        std::printf("  [Info] orig berserk sale: eligible=%d draws=%d sales=%d/%d\n", eligible, extra_draws, sales, want_sales);
        check(ok && eligible == 7 && extra_draws == eligible && sales == want_sales && sales > 0 && nodes_ok,
              "orig DoAI berserk loop: one (sim_rand & 0x1f) per building and tick, sales through order 0x23 (2-tick latency)");
    }

    // 7. AI vs AI: the production of both AIs comes only from order nodes (every queue start and every new
    //    building has its node executed on that tick), at most one DoBuildUnits node per ShouldIBuildNow period,
    //    no stall, and two runs give the same sync CRC. Economy metrics are reported.
    {
        MultiplayerMatchConfig mc{};
        mc.map_code = "2PLAY1";
        mc.random_seed = 4242u;
        mc.start_cash = 7000;
        mc.unit_count = 2;
        mc.worms_level = 0;
        mc.crates_enabled = false;
        mc.slots[0] = {true, false, false, 0, 0, 1, -1, "AI0"};
        mc.slots[1] = {true, false, false, 1, 1, 1, -1, "AI1"};
        GameWorld w;
        bool ok = w.load_multiplayer(data_dir, mc, gd, nullptr);
        bool via_orders = true;
        int unit_nodes = 0, min_gap = 1 << 30;
        std::array<int, 2> last_unit_node{-100000, -100000};
        std::array<bool, 2> deploy_seen{false, false};
        for (int t = 0; ok && t < 6000; ++t) {
            std::array<std::array<int, 10>, 2> uq0{};
            std::array<int, 2> bq0{};
            std::array<int, 2> nb0{};
            for (int s2 = 0; s2 < 2; ++s2) {
                for (int k = 0; k < 10; ++k) uq0[s2][k] = w.economy[s2].unit_queues[k].building_type;
                bq0[s2] = w.economy[s2].bldg_queue.building_type;
                for (const auto& b : w.mission.buildings) if (b.alive && b.side == s2) ++nb0[s2];
            }
            std::vector<SimOrder> due;
            for (const auto& o : w.pending_orders) if (o.exec_tick == w.tick + 1u) due.push_back(o);
            const size_t q0 = w.pending_orders.size();
            w.step(gd, nullptr);
            auto had = [&](int s2, OrderType ty, int param) {
                for (const auto& o : due) if (o.side == s2 && o.order_type == ty && (param < 0 || o.entity_ids[0] == param)) return true;
                return false;
            };
            for (int s2 = 0; s2 < 2; ++s2) {
                for (int k = 0; k < 6; ++k) {
                    const int nt = w.economy[s2].unit_queues[k].building_type;
                    if (uq0[s2][k] == -1 && nt != -1 && !had(s2, OrderType::BuildUnitPick, nt)) via_orders = false;
                }
                const int nb = w.economy[s2].bldg_queue.building_type;
                if (bq0[s2] == -1 && nb != -1 && !had(s2, OrderType::BuildBldgPick, nb)) via_orders = false;
                int nbn = 0;
                for (const auto& b : w.mission.buildings) if (b.alive && b.side == s2) ++nbn;
                if (had(s2, OrderType::UnitDeploy, -1)) deploy_seen[s2] = true;
                if (nbn > nb0[s2] && !had(s2, OrderType::PlaceBuilding, -1)) {
                    // a yard comes from the MCV's deploy state (0x1e) some ticks after its UnitDeploy order
                    if (deploy_seen[s2]) deploy_seen[s2] = false;
                    else via_orders = false;
                }
            }
            // DoBuildUnits nodes issued this tick (the carryall node of 0x4203d0 excluded)
            for (size_t k = 0; k < w.pending_orders.size(); ++k) {
                const auto& o = w.pending_orders[k];
                if (o.exec_tick != w.tick + 2u || o.order_type != OrderType::BuildUnitPick || o.side > 1) continue;
                if (o.entity_ids[0] < gd.units.size() && gd.units[o.entity_ids[0]].behavior == 2) continue;
                ++unit_nodes;
                const int gap = static_cast<int>(w.tick) - last_unit_node[o.side];
                if (gap < min_gap) min_gap = gap;
                last_unit_node[o.side] = static_cast<int>(w.tick);
            }
            (void)q0;
        }
        const uint32_t rate = w.cai[0].u32(off::kBuildRate);
        std::printf("  [Info] orig AI orders: via_orders=%d unit_nodes=%d min_gap=%d (rate %u)\n", via_orders ? 1 : 0, unit_nodes,
                    min_gap, rate);
        check(ok && via_orders && unit_nodes > 0 && min_gap >= static_cast<int>(rate),
              "orig AI: production only through order nodes, one DoBuildUnits node per +0x1d2c period");

        const AiBenchResult a6 = run_ai_bench(data_dir, gd, 6000, 12345u);
        const AiBenchResult b6 = run_ai_bench(data_dir, gd, 6000, 12345u);
        const AiBenchResult a20 = run_ai_bench(data_dir, gd, 20000, 12345u);
        const AiBenchResult b20 = run_ai_bench(data_dir, gd, 20000, 12345u);
        print_ai_bench("6000", a6, 6000);
        print_ai_bench("20000", a20, 20000);
        bool econ = true;
        for (int s2 = 0; s2 < 2; ++s2) {
            econ = econ && a20.side[static_cast<size_t>(s2)].harvested > 0 && a20.side[static_cast<size_t>(s2)].bldgs_built >= 5 &&
                   a20.side[static_cast<size_t>(s2)].units_built >= 5;
        }
        check(a6.ok && a20.ok && a6.crc == b6.crc && a20.crc == b20.crc && a20.ticks_run == 20000 &&
                  a20.max_idle_stretch < 4000 && econ,
              "orig AI vs AI: 6000 / 20000 ticks without a stall, both AIs harvest and build, two runs give the same CRC");
    }

    // 8. Lockstep: the same match seen from two viewer sides (human side 0 idle, AI side 1) keeps the same sync
    //    CRC every 100 ticks for 4000 ticks (the AI's nodes are queued locally on each peer).
    {
        MultiplayerMatchConfig m0{};
        m0.map_code = "2PLAY1";
        m0.random_seed = 99u;
        m0.unit_count = 2;
        m0.worms_level = 0;
        m0.crates_enabled = false;
        m0.slots[0] = {true, true, false, 0, 0, 1, -1, "P"};
        m0.slots[1] = {true, false, false, 1, 1, 1, -1, "AI"};
        MultiplayerMatchConfig m1 = m0;
        m1.local_viewer_side = 1;
        GameWorld a, b;
        bool ok = a.load_multiplayer(data_dir, m0, gd, nullptr) && b.load_multiplayer(data_dir, m1, gd, nullptr);
        bool same = ok;
        int ai_nodes = 0;
        for (int t = 0; same && t < 4000; ++t) {
            a.step(gd, nullptr);
            b.step(gd, nullptr);
            if ((t % 100) == 99) same = a.compute_sync_crc32() == b.compute_sync_crc32();
            ai_nodes = static_cast<int>(a.sp_order_seq);
        }
        std::printf("  [Info] orig AI lockstep: same=%d ai_nodes=%d\n", same ? 1 : 0, ai_nodes);
        check(same && ai_nodes > 0, "orig AI multiplayer: two viewer sides keep the same sync CRC with the AI issuing nodes");
    }
    (void)house1;
}

}  // namespace d2k_selftest
