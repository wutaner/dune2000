#include "selftest/test_common.h"

namespace d2k_selftest {

void run_orig_production_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd) {
    using namespace d2k;
    namespace op = d2k::origprod;
    namespace oo = d2k::origorders;
    auto add_bldg = [&](GameWorld& w, uint8_t side, int type, int x, int y) -> int {
        BuildingEntity b{};
        b.id = w.mission.next_entity_id++;
        b.side = side; b.type = static_cast<uint8_t>(type); b.tile_x = x; b.tile_y = y;
        b.x_fp = (x * 32) << 16; b.y_fp = (y * 32 + gd.buildings[static_cast<size_t>(type)].y_pixel_offset) << 16;
        b.hp = b.max_hp = gd.buildings[static_cast<size_t>(type)].max_hp;
        b.build_anim_frame = -1;
        w.mission.buildings.push_back(b);
        w.rebuild_occupancy(gd);
        origmove::orig_update_object_indices(w, side);
        w.validate_side_queues_and_prereqs(side, gd);   // 0x4563ef.c:135 0x46be50 (the lists follow the new building)
        return b.id;
    };
    auto fresh = [&](GameWorld& w) {
        w.load_mission(data_dir, "A1V1", gd, nullptr);
        w.mission.events.clear();
        w.mission.units.clear();
        w.mission.buildings.clear();
        w.mission.side_tech[0] = 7;
        for (int y = 0; y < w.mission.height; ++y)
            for (int x = 0; x < w.mission.width; ++x) {
                auto& c = w.mission.at(x, y);
                c.flags = 0x2000E000u; c.spice_level = 0;
            }
        origmap::orig_rebuild_from_state(w);
        w.rebuild_occupancy(gd);
        w.economy[0] = SideEconomy{};
        w.economy[0].cash = 50000;
    };
    auto set_power = [&](GameWorld& w, int gen, int use) { w.economy[0].power_generated = gen; w.economy[0].power_consumed = use; };
    // x87 cost step (0x4467e0 disasm 0x44687c-0x4468a3) with host doubles
    struct Ref { uint32_t tmp; int32_t ftol; };
    auto ref_step = [](uint32_t inc, int32_t cost, uint32_t acc_bits) {
        float kf, acc;
        const uint32_t kb = 0x38360b61u;
        std::memcpy(&kf, &kb, 4);
        std::memcpy(&acc, &acc_bits, 4);
        const double prod = (static_cast<double>(inc) * static_cast<double>(kf)) * static_cast<double>(cost);
        const float tmp = static_cast<float>(prod);
        Ref r;
        std::memcpy(&r.tmp, &tmp, 4);
        r.ftol = static_cast<int32_t>(static_cast<int64_t>(prod + static_cast<double>(acc)));
        return r;
    };
    auto add_f = [](uint32_t a, uint32_t b) {
        float fa, fb;
        std::memcpy(&fa, &a, 4); std::memcpy(&fb, &b, 4);
        const float r = static_cast<float>(static_cast<double>(fa) + static_cast<double>(fb));
        uint32_t o; std::memcpy(&o, &r, 4);
        return o;
    };
    const int kCY = 0, kBar = 13, kHF = 41, kWT = 10, kPalAT = 56;
    const int kInf = 0, kTank = 9;

    // 1. 10 general slots: Pick 0x455510.c:54-62 takes the first free one, whatever the factory
    {
        GameWorld w;
        fresh(w);
        add_bldg(w, 0, kCY, 2, 2); add_bldg(w, 0, kBar, 8, 2); add_bldg(w, 0, kHF, 12, 2); add_bldg(w, 0, kWT, 2, 8);
        auto& qs = w.economy[0].unit_queues;
        oo::orig_455510_unit_pick(w, gd, nullptr, 0, kTank);
        oo::orig_455510_unit_pick(w, gd, nullptr, 0, kInf);
        oo::orig_455510_unit_pick(w, gd, nullptr, 0, kInf);         // already queued, running: no new slot
        const bool first = qs[0].building_type == kTank && qs[1].building_type == kInf && qs[2].building_type == -1;
        qs[0].progress = 0x100;
        oo::orig_455750_unit_cancel(w, gd, nullptr, 0, kTank);      // hold
        const bool held = qs[0].paused && qs[0].building_type == kTank;
        const int32_t drip0 = w.economy[0].cash_drip + w.economy[0].spice_drip;
        oo::orig_455750_unit_cancel(w, gd, nullptr, 0, kTank);      // refund progress * cost / 0x5a00, type only
        const int32_t refund = (w.economy[0].cash_drip + w.economy[0].spice_drip) - drip0;
        const int32_t want_ref = static_cast<int32_t>((0x100u * static_cast<uint32_t>(w.unit_cost_for_side(kTank, 0, gd))) / 0x5a00u);
        const bool cancelled = qs[0].building_type == -1 && qs[0].progress == 0x100 && refund == want_ref;
        oo::orig_455510_unit_pick(w, gd, nullptr, 0, kTank);        // back into slot 0
        const bool reused = qs[0].building_type == kTank && qs[0].progress == 0 && qs[1].building_type == kInf;
        std::printf("  [Info] prod slots: first=%d held=%d cancel=%d(ref %d/%d) reuse=%d\n", first, held, cancelled, refund, want_ref, reused);
        check(first && held && cancelled && reused, "Roadmap 11: 10 general unit slots, first free slot (0x455510), hold / cancel refund (0x455750)");

        // 0x8fc900 -> 0x4430d0 CanUnitBeBuilt(side, type, 1): one non-special unit per producer group (+0x28)
        int other = -1;
        for (size_t t = 0; t < gd.units.size(); ++t) {
            const auto& u = gd.units[t];
            const bool sp = u.behavior == 9 || u.behavior == 10 || u.behavior == 4 || u.behavior == 12;
            if (static_cast<int>(t) != kTank && !sp && u.prereq1_bldg_grp == gd.units[kTank].prereq1_bldg_grp) {
                const auto list = w.side_buildable_units(0, gd);
                if (std::find(list.begin(), list.end(), static_cast<int>(t)) != list.end()) { other = static_cast<int>(t); break; }
            }
        }
        oo::orig_455510_unit_pick(w, gd, nullptr, 0, other);        // heavy factory busy with kTank: refused
        int same_grp = 0;
        for (const auto& q : qs) {
            if (q.building_type >= 0 && gd.units[static_cast<size_t>(q.building_type)].prereq1_bldg_grp == gd.units[kTank].prereq1_bldg_grp) ++same_grp;
        }
        std::printf("  [Info] one per factory: other=%d same_grp=%d\n", other, same_grp);
        check(other >= 0 && same_grp == 1, "0x4430d0 CanUnitBeBuilt: a factory builds one unit at a time (second type refused)");
    }

    // 2. DoIconBuild progress / cost per tick (x87) and the low-power factor of 0x442a00
    {
        GameWorld w;
        fresh(w);
        add_bldg(w, 0, kCY, 2, 2); add_bldg(w, 0, kBar, 8, 2); add_bldg(w, 0, kWT, 2, 8);
        set_power(w, 200, 100);
        oo::orig_455510_unit_pick(w, gd, nullptr, 0, kInf);
        auto& q = w.economy[0].unit_queues[0];
        const int32_t cost = static_cast<int32_t>((static_cast<uint32_t>(gd.units[kInf].cost) * 100u) / 100u);
        const uint32_t bs = static_cast<uint32_t>(gd.units[kInf].build_speed);
        bool exact = true;
        int ticks = 0;
        auto one = [&](uint32_t spd) {
            const uint32_t inc = (bs * spd) / 100u;
            const Ref r = ref_step(inc, cost, q.paid_f32);
            int32_t d = r.ftol - q.cost_paid;
            if (inc + static_cast<uint16_t>(q.progress) >= 0x5a00u) d = cost - q.cost_paid;
            const int32_t paid = q.cost_paid + d;
            const uint32_t accb = add_f(r.tmp, q.paid_f32);
            uint16_t np = static_cast<uint16_t>(static_cast<uint16_t>(q.progress) + inc);
            const int prev = q.progress;
            if (np >= 0x5a00u) np = 0x5a00;
            op::orig_4467e0_do_icon_build(w, gd, nullptr);
            ++ticks;
            if (q.building_type != kInf) return;                      // spawned
            if (q.cost_paid != paid || q.paid_f32 != accb || q.progress != np || q.prev_progress != prev) exact = false;
        };
        for (int t = 0; t < 40; ++t) one(100);                        // one barracks, full power: 100
        set_power(w, 40, 100);                                        // 40% -> >> 2
        const uint32_t spd40 = op::orig_442a00_unit_speed(w, gd, kInf, 0);
        for (int t = 0; t < 5; ++t) one(25);
        set_power(w, 5, 100);                                         // < 10% -> >> 3
        const uint32_t spd5 = op::orig_442a00_unit_speed(w, gd, kInf, 0);
        set_power(w, 90, 100);                                        // < 100% -> >> 1
        const uint32_t spd90 = op::orig_442a00_unit_speed(w, gd, kInf, 0);
        add_bldg(w, 0, kBar, 8, 8);
        set_power(w, 200, 100);
        const uint32_t spd2 = op::orig_442a00_unit_speed(w, gd, kInf, 0);   // two barracks: 150
        add_bldg(w, 0, kBar, 12, 8); add_bldg(w, 0, kBar, 16, 8);
        const uint32_t spd4 = op::orig_442a00_unit_speed(w, gd, kInf, 0);   // stays 200
        const uint32_t bspd = op::orig_442b10_bldg_speed(w, gd, 0);        // one yard: 100
        std::printf("  [Info] prod step: exact=%d ticks=%d spd40=%u spd5=%u spd90=%u spd2=%u spd4=%u bspd=%u paid=%d prog=%d\n", exact, ticks,
                    spd40, spd5, spd90, spd2, spd4, bspd, q.cost_paid, q.progress);
        check(exact && spd40 == 25 && spd5 == 12 && spd90 == 50 && spd2 == 150 && spd4 == 200 && bspd == 100,
              "Roadmap 11: DoIconBuild per-tick progress / x87 cost (PC53) and 0x442a00 / 0x442b10 speed (low power >> 1/2/3)");
    }

    // 2b. the soft x87 cost step (origai::x87_build_cost_step) against host doubles over many operands
    {
        uint32_t seed = 0x1234567u;
        auto rnd = [&]() { seed = seed * 1103515245u + 12345u; return seed >> 8; };
        int diff = 0;
        for (int i = 0; i < 50000; ++i) {
            const uint32_t inc = rnd() % 0x6000u;
            const int32_t cost = static_cast<int32_t>(rnd() % 4000u);
            float accf = static_cast<float>(rnd() % 4000u) + static_cast<float>(rnd() % 1000u) / 997.0f;
            uint32_t acc; std::memcpy(&acc, &accf, 4);
            const Ref r = ref_step(inc, cost, acc);
            const origai::X87CostStep x = origai::x87_build_cost_step(inc, op::kInvProgressF32, cost, acc);
            if (r.tmp != x.tmp_f32 || r.ftol != x.ftol || add_f(r.tmp, acc) != origai::x87_add_f32(x.tmp_f32, acc)) ++diff;
        }
        check(diff == 0, "Roadmap 11: soft x87 DoIconBuild cost step == PC53 doubles (50000 operand sets)");
    }

    // 3. building slot: ready at 0x5a00 with the full cost paid, PlaceBuilding clears the type
    {
        GameWorld w;
        fresh(w);
        add_bldg(w, 0, kCY, 2, 2); add_bldg(w, 0, kWT, 2, 8);
        set_power(w, 200, 100);
        oo::orig_455fc0_bldg_pick(w, gd, nullptr, 0, kWT);
        auto& q = w.economy[0].bldg_queue;
        const int32_t cost = w.building_cost_for_side(kWT, 0, gd);
        int t = 0;
        for (; t < 5000 && !q.done(); ++t) op::orig_4467e0_do_icon_build(w, gd, nullptr);
        const uint32_t inc = (static_cast<uint32_t>(gd.buildings[kWT].build_speeds[0]) * 100u) / 100u;
        const int want_t = static_cast<int>((0x5a00u + inc - 1u) / inc);
        const bool ready = q.done() && q.cost_paid == cost && t == want_t && q.building_type == kWT;
        op::orig_4467e0_do_icon_build(w, gd, nullptr);                // stays done, nothing more paid
        const bool stays = q.done() && q.cost_paid == cost;
        w.submit_order(oo::pack_459fd0_place(0, kWT, 8, 8));
        flush_orders(w, gd);
        bool placed = false;
        for (const auto& b : w.mission.buildings) if (b.alive && b.type == kWT && b.tile_x == 8 && b.tile_y == 8) placed = true;
        std::printf("  [Info] prod bldg: ready=%d (t=%d want %d paid=%d/%d) stays=%d placed=%d type=%d\n", ready, t, want_t, q.cost_paid, cost,
                    stays, placed, q.building_type);
        check(ready && stays && placed && q.building_type == -1, "Roadmap 11: building slot ready at 0x5a00 (full cost) and PlaceBuilding (0x457810 case 0x13)");
    }

    // 4. unit exit 0x442c20: made on the exit square heading for the rally square; a taken exit holds the
    //    finished unit at 0x5a00 until the square is free (no search, no push)
    {
        GameWorld w;
        fresh(w);
        add_bldg(w, 0, kCY, 2, 2); add_bldg(w, 0, kWT, 2, 8);
        const int hf_id = add_bldg(w, 0, kHF, 12, 2);
        set_power(w, 200, 100);
        int hfi = -1;
        for (size_t i = 0; i < w.mission.buildings.size(); ++i) if (w.mission.buildings[i].id == hf_id) hfi = static_cast<int>(i);
        const op::BuildPos e = op::exit_of_building(w, gd, hfi);
        const auto& hbt = gd.buildings[kHF];
        const bool exit_formula = e.x == 12 + hbt.raw_60[0] && e.y == 2 + hbt.raw_60[1] && e.tx == 12 + hbt.raw_60[2] && e.ty == 2 + hbt.raw_60[3];
        oo::orig_455510_unit_pick(w, gd, nullptr, 0, kTank);
        auto& q = w.economy[0].unit_queues[0];
        q.progress = 0x59ff;
        op::orig_4467e0_do_icon_build(w, gd, nullptr);
        int made = 0;
        int first_id = 0;
        for (const auto& u : w.mission.units) {
            if (u.alive && u.type == kTank && (u.x_fp >> 16) / 32 == e.x && (u.y_fp >> 16) / 32 == e.y && u.dest_x == e.tx && u.dest_y == e.ty) { ++made; first_id = u.id; }
        }
        const bool out1 = made == 1 && q.building_type == -1;
        // second tank finished while the first still stands on the exit square
        oo::orig_455510_unit_pick(w, gd, nullptr, 0, kTank);
        q.progress = 0x5a00;
        op::orig_4467e0_do_icon_build(w, gd, nullptr);
        const bool held = q.building_type == kTank && q.done() && w.mission.units.size() == 1;
        // the first one leaves: next tick the second appears
        if (auto* u1 = w.find_unit(first_id)) { u1->x_fp = (20 * 32 + 16) << 16; u1->y_fp = (20 * 32 + 16) << 16; u1->bf_x = u1->bt_x = 20; u1->bf_y = u1->bt_y = 20; }
        w.rebuild_occupancy(gd);
        op::orig_4467e0_do_icon_build(w, gd, nullptr);
        const bool out2 = q.building_type == -1 && w.mission.units.size() == 2;
        std::printf("  [Info] prod exit: formula=%d (%d,%d)->(%d,%d) out1=%d held=%d out2=%d\n", exit_formula, e.x, e.y, e.tx, e.ty, out1, held, out2);
        check(exit_formula && out1 && held && out2, "Roadmap 11: GetUnitBuildPos 0x442c20 exit / rally, a taken exit holds the unit at 0x5a00");
    }

    // 5. palace special: 0x4466e0 picks it into a slot, DoIconBuild charges it (speed 100 * difficulty,
    //    no max(1), no fallback 2), order 0x30 spends the done slot, 0x4466e0 picks it again
    {
        GameWorld w;
        fresh(w);
        add_bldg(w, 0, kCY, 2, 2); add_bldg(w, 0, kWT, 2, 8); add_bldg(w, 0, kPalAT, 12, 12);
        set_power(w, 200, 100);
        const int fremen = gd.special_indices.unit_fremen;
        op::orig_4466e0_special_picks(w, gd, nullptr);
        const int k = op::find_unit_slot(w.economy[0], fremen);
        const bool entered = k >= 0 && w.economy[0].unit_queues[static_cast<size_t>(k)].progress == 0;
        const uint32_t inc = (static_cast<uint32_t>(gd.units[static_cast<size_t>(fremen)].build_speed) * op::orig_442a00_unit_speed(w, gd, fremen, 0)) / 100u;
        const int want_t = inc ? static_cast<int>((0x5a00u + inc - 1u) / inc) : -1;
        int t = 0;
        for (; k >= 0 && t < 30000 && !w.economy[0].unit_queues[static_cast<size_t>(k)].done(); ++t) {
            op::orig_4466e0_special_picks(w, gd, nullptr);
            op::orig_4467e0_do_icon_build(w, gd, nullptr);
        }
        const bool charged = k >= 0 && t == want_t && w.economy[0].unit_queues[static_cast<size_t>(k)].done();
        op::orig_4467e0_do_icon_build(w, gd, nullptr);                // a done special waits (no exit, no spawn)
        const bool waits = w.mission.units.empty();
        w.submit_order(oo::pack_45a440_special(0, 12, 0, 0));
        flush_orders(w, gd);
        int fr = 0;
        for (const auto& u : w.mission.units) if (u.alive && u.type == fremen) ++fr;
        const bool spent = k >= 0 && w.economy[0].unit_queues[static_cast<size_t>(k)].building_type == -1 && fr == static_cast<int>(gd.vars.number_of_fremen);
        op::orig_4466e0_special_picks(w, gd, nullptr);
        const int k2 = op::find_unit_slot(w.economy[0], fremen);
        const bool repicked = k2 >= 0 && w.economy[0].unit_queues[static_cast<size_t>(k2)].progress == 0;
        // Death Hand (behaviour 10): 0x442a00 gives 0 below full power, 100 at full power
        const int dh = gd.special_indices.unit_death_hand;
        set_power(w, 90, 100);
        const uint32_t dh_low = op::orig_442a00_unit_speed(w, gd, dh, 0);
        set_power(w, 100, 100);
        const uint32_t dh_full = op::orig_442a00_unit_speed(w, gd, dh, 0);
        // airstrike (behaviour 9): AT high tech at upgrade 1 lists the ornithopter strike; same charge rule
        GameWorld wa;
        fresh(wa);
        add_bldg(wa, 0, kCY, 2, 2); add_bldg(wa, 0, kWT, 2, 8); add_bldg(wa, 0, 32, 12, 12);
        wa.economy[0].group_upgrade_level[gd.buildings[32].building_group] = 1;
        for (auto& b : wa.mission.buildings) if (b.type == 32) b.upgrade_level = 1;
        wa.validate_side_queues_and_prereqs(0, gd);                   // 0x446b6c: an upgrade rebuilds the lists
        set_power(wa, 200, 100);
        const int orni = gd.special_indices.unit_ornithopter;
        op::orig_4466e0_special_picks(wa, gd, nullptr);
        const int ka = op::find_unit_slot(wa.economy[0], orni);
        const uint32_t inc_a = (static_cast<uint32_t>(gd.units[static_cast<size_t>(orni)].build_speed) * op::orig_442a00_unit_speed(wa, gd, orni, 0)) / 100u;
        const int want_a = inc_a ? static_cast<int>((0x5a00u + inc_a - 1u) / inc_a) : -1;
        int ta = 0;
        for (; ka >= 0 && ta < 30000 && !wa.economy[0].unit_queues[static_cast<size_t>(ka)].done(); ++ta) op::orig_4467e0_do_icon_build(wa, gd, nullptr);
        const bool air_ok = ka >= 0 && ta == want_a && wa.airstrike_charge == 0x5a00;
        std::printf("  [Info] prod airstrike: slot=%d t=%d want=%d charge=%d\n", ka, ta, want_a, wa.airstrike_charge);
        std::printf("  [Info] prod special: entered=%d charged=%d (t=%d want %d inc=%u) waits=%d spent=%d(fr=%d) repick=%d dh=%u/%u\n",
                    entered, charged, t, want_t, inc, waits, spent, fr, repicked, dh_low, dh_full);
        check(entered && charged && waits && spent && repicked && dh_low == 0 && dh_full == 100 && air_ok,
              "Roadmap 11: palace special auto-pick (0x4466e0), charge time, order 0x30 spend & re-pick, Death Hand power gate");
    }

    // 6. no money: Pick starts on hold (0x455510.c:70-85); a running slot without funds does not move
    {
        GameWorld w;
        fresh(w);
        add_bldg(w, 0, kCY, 2, 2); add_bldg(w, 0, kBar, 8, 2); add_bldg(w, 0, kWT, 2, 8);
        set_power(w, 200, 100);
        w.economy[0].cash = 0;
        oo::orig_455510_unit_pick(w, gd, nullptr, 0, kInf);
        auto& q = w.economy[0].unit_queues[0];
        const bool on_hold = q.building_type == kInf && q.paused;
        q.paused = false;
        // 0x46c720(0) succeeds even with no money, so progress moves while the x87 cost step still owes 0;
        // it stops at the first tick that owes a Solaris
        int last = -1, same_for = 0;
        for (int t = 0; t < 400; ++t) {
            op::orig_4467e0_do_icon_build(w, gd, nullptr);
            same_for = (q.progress == last) ? same_for + 1 : 0;
            last = q.progress;
        }
        const bool stalled = q.cost_paid == 0 && same_for > 100 && !q.done();
        w.economy[0].cash = 1000;
        op::orig_4467e0_do_icon_build(w, gd, nullptr);
        const bool resumed = q.progress > 0;
        check(on_hold && stalled && resumed, "Roadmap 11: no money -> Pick on hold, DoIconBuild stalls (0x46c720 fails), resumes with cash");
    }

    // 7. conditions 27 / 28 (0x8e8200 / 0x8e8280)
    {
        GameWorld w;
        fresh(w);
        add_bldg(w, 0, kCY, 2, 2); add_bldg(w, 0, kBar, 8, 2); add_bldg(w, 0, kHF, 12, 2); add_bldg(w, 0, kWT, 2, 8);
        auto& ec = w.economy[0];
        const int wt_grp = static_cast<int8_t>(gd.buildings[kWT].building_group);
        ec.bldg_queue.building_type = kWT; ec.bldg_queue.progress = 100;
        const bool c27a = op::orig_8e8200_cond27(w, gd, 0, false, false, wt_grp) == 1;   // queued group, any progress
        const bool c27b = op::orig_8e8200_cond27(w, gd, 0, true, false, wt_grp) == 0;    // must be done: not yet
        const bool c27c = op::orig_8e8200_cond27(w, gd, 0, false, false, wt_grp + 1) == 0;
        const bool c27d = op::orig_8e8200_cond27(w, gd, 0, false, true, wt_grp + 1) == 1; // any building queued
        ec.bldg_queue.progress = 0x5a00;
        const bool c27e = op::orig_8e8200_cond27(w, gd, 0, true, false, wt_grp) == 1;
        ec.unit_queues[0].building_type = kInf; ec.unit_queues[0].progress = 10;
        ec.unit_queues[1].building_type = kTank; ec.unit_queues[1].progress = 0x5a00;
        const int ug_tank = static_cast<int8_t>(gd.units[kTank].unit_group);
        const int ug_inf = static_cast<int8_t>(gd.units[kInf].unit_group);
        const bool c28a = op::orig_8e8280_cond28(w, gd, 0, true, false, 0, ug_tank) == 1;    // tank group, done
        const bool c28b = op::orig_8e8280_cond28(w, gd, 0, true, false, 0, ug_inf) == 0;     // inf group, not done
        const bool c28c = op::orig_8e8280_cond28(w, gd, 0, false, false, 0, ug_inf) == 1;
        const bool c28d = op::orig_8e8280_cond28(w, gd, 0, true, true, 0, 0) == 0;          // first busy slot (inf) not done
        const bool c28e = op::orig_8e8280_cond28(w, gd, 0, true, true, 4, 0) == 1;          // DAT_006d60dc heavy factory group
        // through the event engine: condition record type 28, +0x1a = 1, +0x1b = 0, arg0 = tank group
        std::array<uint8_t, 28> c{};
        const int32_t a0 = ug_tank;
        std::memcpy(c.data(), &a0, 4);
        c[0x18] = 0; c[0x19] = 28; c[0x1a] = 1; c[0x1b] = 0;
        w.evs.cond[0] = c;
        const bool via_engine = origevents::eval_condition(w, gd, 0) == 1;
        std::printf("  [Info] prod cond: 27=%d%d%d%d%d 28=%d%d%d%d%d engine=%d\n", c27a, c27b, c27c, c27d, c27e, c28a, c28b, c28c, c28d, c28e, via_engine);
        check(c27a && c27b && c27c && c27d && c27e && c28a && c28b && c28c && c28d && c28e && via_engine,
              "Roadmap 11: event conditions 27 (0x8e8200 building slot) / 28 (0x8e8280 unit slots)");
    }

    // 8. saved games keep every production field ("PD11" tail)
    {
        GameWorld w;
        fresh(w);
        add_bldg(w, 0, kCY, 2, 2); add_bldg(w, 0, kBar, 8, 2); add_bldg(w, 0, kWT, 2, 8);
        set_power(w, 200, 100);
        oo::orig_455510_unit_pick(w, gd, nullptr, 0, kInf);
        for (int t = 0; t < 7; ++t) op::orig_4467e0_do_icon_build(w, gd, nullptr);
        const char* tmpd = std::getenv("TMPDIR");
        const std::string path = std::string(tmpd ? tmpd : "/tmp") + "/d2k_prod11_selftest.sav";
        GameWorld l;
        const bool saved = save_game(path, w, "prod11");
        const bool loaded = saved && load_game(path, data_dir, gd, l, nullptr);
        std::remove(path.c_str());
        const auto& a = w.economy[0].unit_queues[0];
        const auto& b = l.economy[0].unit_queues[0];
        const bool same = loaded && a.building_type == b.building_type && a.progress == b.progress && a.prev_progress == b.prev_progress &&
                          a.paid_f32 == b.paid_f32 && a.cost_paid == b.cost_paid && l.compute_sync_crc32() == w.compute_sync_crc32();
        check(same, "Roadmap 11: production records survive save / load (PD11) with the same sync CRC");
    }

    // 9. AI vs AI: no stall, two runs give the same CRC; two peers (viewer side 0 / 1) stay in lockstep
    {
        const AiBenchResult r1 = run_ai_bench(data_dir, gd, 6000, 12345u);
        const AiBenchResult r2 = run_ai_bench(data_dir, gd, 6000, 12345u);
        const bool bench_ok = r1.ok && r2.ok && r1.ticks_run == 6000 && r1.crc == r2.crc &&
                              r1.side[0].units_built > 3 && r1.side[1].units_built > 3 && r1.max_idle_stretch < 2000;
        print_ai_bench("prod11", r1, 6000);
        MultiplayerMatchConfig mc{};
        mc.map_code = "2PLAY1"; mc.random_seed = 777u; mc.start_cash = 7000; mc.unit_count = 2; mc.tech_level = 7;
        mc.worms_level = 0; mc.crates_enabled = false;
        mc.slots[0] = {true, false, false, 0, 0, 1, -1, "AI0"};
        mc.slots[1] = {true, false, false, 1, 1, 1, -1, "AI1"};
        MultiplayerMatchConfig mc1 = mc;
        mc.local_viewer_side = 0;
        mc1.local_viewer_side = 1;
        GameWorld p0, p1;
        bool lock = p0.load_multiplayer(data_dir, mc, gd, nullptr) && p1.load_multiplayer(data_dir, mc1, gd, nullptr);
        for (int t = 0; t < 3000 && lock; ++t) {
            p0.step(gd, nullptr);
            p1.step(gd, nullptr);
            if ((t % 250) == 0 && p0.compute_sync_crc32() != p1.compute_sync_crc32()) lock = false;
        }
        lock = lock && p0.compute_sync_crc32() == p1.compute_sync_crc32();
        std::printf("  [Info] prod bench: deterministic=%d lockstep=%d\n", bench_ok, lock);
        check(bench_ok && lock, "Roadmap 11: AI vs AI 6000 ticks without stall, same CRC twice, two-peer lockstep CRC");
    }
}

}  // namespace d2k_selftest
