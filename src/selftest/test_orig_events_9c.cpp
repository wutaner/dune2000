#include "selftest/test_common.h"

namespace d2k_selftest {

// Roadmap step 9c: the remaining event actions (29, 33, 35, 0x39, 0x47, 0x4a, 0x65, 28 with a mask, the
// float / game-value variables 0x7a..0xc3), the hooks 1 / 2 / 3 / 6 / 9..12 and the simulation details
// of roadmap 12 / 13 (KillUnit +0x20, +0x08 & 0x1000000, 0x44c520 ranks).
void run_orig_events_9c_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd) {
    using namespace d2k;
    namespace oe = d2k::origevents;
    using Raw72 = std::array<uint8_t, 72>;
    auto w32 = [](uint8_t* p, int32_t v) { std::memcpy(p, &v, 4); };
    auto camp = [&](GameWorld& w) {
        if (!w.load_mission(data_dir, "A1V1", gd, nullptr)) return false;
        w.evs.ncond = 0;
        w.evs.nev = 0;
        for (auto& c : w.evs.cond) c.fill(0);
        for (auto& e : w.evs.ev) e.fill(0);
        oe::rebuild_derived(w);
        return true;
    };
    auto event = [&](uint8_t type, uint8_t side, uint8_t side2, uint8_t nu, uint8_t al, uint8_t dep, int32_t val) {
        Raw72 e{};
        e[0x0d] = type; e[0x0f] = side; e[0x10] = side2; e[0x0e] = nu; e[0x11] = al; e[0x12] = dep;
        w32(e.data() + 8, val);
        return e;
    };
    auto set_ev = [&](GameWorld& w, int i, const Raw72& e) {
        w.evs.ev[static_cast<size_t>(i)] = e;
        w.evs.nev = std::max<uint32_t>(w.evs.nev, static_cast<uint32_t>(i + 1));
    };
    auto run1 = [&](GameWorld& w, const Raw72& e) { set_ev(w, 0, e); oe::orig_8e51e0_execute(w, gd, nullptr, 0); };
    auto var = [&](GameWorld& w, int i) { return oe::orig_8e7740_var(w, i); };
    auto f32 = [](uint32_t b) { float f; std::memcpy(&f, &b, 4); return f; };   // test-side check only
    auto bits = [](float f) { uint32_t b; std::memcpy(&b, &f, 4); return static_cast<int32_t>(b); };
    // a 5 x 5 block made plain sand without spice (0x10810 == 0x10000, bits 0x14..0x16 clear) around (10, 10)
    auto sand5 = [&](GameWorld& w, int* cx, int* cy) {
        *cx = 10; *cy = 10;
        for (int dy = -2; dy <= 2; ++dy)
            for (int dx = -2; dx <= 2; ++dx) {
                MapTile& t = w.mission.at(10 + dx, 10 + dy);
                t.oflags = (t.oflags & ~0x710810u) | 0x10000u;
                t.spice_level = 0;
            }
        return w.mission.width > 12 && w.mission.height > 12;
    };
    int tank = -1, rifle = -1;
    for (size_t i = 0; i < gd.units.size(); ++i) {
        const auto& t = gd.units[i];
        if (tank < 0 && t.primary_weapon >= 0 && t.is_infantry == 0 && t.behavior == 0) tank = static_cast<int>(i);
        if (rifle < 0 && t.is_infantry != 0 && t.behavior == 0) rifle = static_cast<int>(i);
    }
    auto add_unit = [&](GameWorld& w, uint8_t side, int type, int x, int y) -> int {
        return origair::orig_455870_add_unit(w, gd, side, static_cast<uint8_t>(type), x, y, x, y);
    };
    int bad = 0;
    auto expect = [&](bool v, const char* what) { if (!v) { ++bad; std::printf("  [Info] 9c FAIL: %s\n", what); } };
    bool loaded = true;

    // ---- 29: 0x8eaa40 shapes 1 / 3 and the 0x44ef10 bloom ----
    {
        GameWorld w; loaded = loaded && camp(w);
        int cx = 0, cy = 0;
        const bool have = sand5(w, &cx, &cy);
        Raw72 e = event(29, 0, 0, 1, 1, 0, 0); e[0] = static_cast<uint8_t>(cx); e[4] = static_cast<uint8_t>(cy);
        run1(w, e);                                                            // square r 1: thin spice
        int thin = 0;
        for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx)
            thin += ((w.mission.at(cx + dx, cy + dy).oflags >> 20) & 7u) == 2u ? 1 : 0;
        expect(have && thin == 9 && w.mission.at(cx, cy).spice_level == 2, "29 shape 1: 3 x 3 thin spice");
        Raw72 e3 = e; e3[0x11] = 3; e3[0x0e] = 2;                               // circle r 2, thick, then smoothing
        w.screen_shake_ticks = 0;
        run1(w, e3);
        const uint32_t cl = (w.mission.at(cx, cy).oflags >> 20) & 7u;
        expect(cl == 4 && w.screen_shake_ticks == 10, "29 shape 3: thick centre, screen shake 10");
        GameWorld b; loaded = loaded && camp(b);
        sand5(b, &cx, &cy);
        Raw72 e0 = event(29, 0, 0, 2, 0, 0, 0); e0[0] = static_cast<uint8_t>(cx); e0[4] = static_cast<uint8_t>(cy);
        const uint32_t s0 = b.sim_seed;
        const size_t n0 = b.projectiles.size();
        run1(b, e0);
        expect(b.projectiles.size() > n0 && b.sim_seed != s0, "29 shape 0: 0x44ef10 spice blob bullets");
        int del_ok = 1;
        for (size_t i = n0; i < b.projectiles.size(); ++i) del_ok &= (b.projectiles[i].delay_ticks < 16) ? 1 : 0;
        expect(del_ok == 1, "29 shape 0: bullet delay rand & 0xf");
    }
    // ---- 33 / 0x4a: transform tiles (graphic only) ----
    {
        GameWorld w; loaded = loaded && camp(w);
        const uint16_t g0 = w.mission.at(3, 3).tile_index;
        Raw72 e = event(33, 0, 0, 1, 1, 0, 0);                                 // one pair, mode 1
        e[0x30] = static_cast<uint8_t>(g0); e[0x31] = static_cast<uint8_t>(g0 >> 8); e[0x32] = 0x34; e[0x33] = 0x12;
        int before = 0;
        for (const auto& t : w.mission.tiles) before += t.tile_index == g0 ? 1 : 0;
        run1(w, e);
        int after = 0;
        for (const auto& t : w.mission.tiles) after += t.tile_index == 0x1234 ? 1 : 0;
        expect(before > 0 && after == before && w.mission.at(3, 3).tile_index == 0x1234, "33 mode 1: every matching square");
        Raw72 r = event(0x4a, 0, 0, 0, 2, 0, 0); r[0] = 3; r[4] = 3;             // mode 2: back to the backup graphic
        run1(w, r);
        expect(w.mission.at(3, 3).tile_index == w.mission.at(3, 3).orig_tile_index, "0x4a mode 2: backup graphic");
        Raw72 r1 = event(0x4a, 0, 0, 0, 1, 0, 0x55); r1[0] = 4; r1[4] = 3;
        run1(w, r1);
        expect(w.mission.at(4, 3).tile_index == 0x55, "0x4a mode 1: one square");
    }
    // ---- 35: bullet at a unit, var + tag ----
    {
        GameWorld w; loaded = loaded && camp(w);
        int ui = -1;
        for (int k = 0; k < 40 && ui < 0 && tank >= 0; ++k) ui = add_unit(w, 5, tank, 6 + k % 10, 6 + k / 10);
        expect(ui >= 0, "35 setup");
        if (ui >= 0) {
            oe::orig_8e7700_var_set(w, 7, static_cast<int16_t>(w.mission.units[static_cast<size_t>(ui)].obj_index));
            const int wpn = gd.units[static_cast<size_t>(tank)].primary_weapon;
            Raw72 e = event(35, 1, 5, static_cast<uint8_t>(wpn), 7, 0, 0x2a); e[0] = 2; e[4] = 2; w32(e.data() + 0x30, 9);
            const size_t n0 = w.projectiles.size();
            run1(w, e);
            const bool made = w.projectiles.size() == n0 + 1;
            expect(made && var(w, 9) == static_cast<int32_t>(n0) && w.projectiles.back().ev_tag == 0x2a &&
                   (w.projectiles.back().target_x_fp >> 16) == (w.mission.units[static_cast<size_t>(ui)].x_fp >> 16),
                   "35: bullet aimed at the unit, result var, tag +0x60");
        }
    }
    // ---- 0x39: carryall request ----
    {
        GameWorld w; loaded = loaded && camp(w);
        const int ui = tank >= 0 ? add_unit(w, 1, tank, 8, 8) : -1;
        if (ui >= 0) {
            auto& ec = w.economy[1];
            ec.carryalls_free = 1; ec.carryall_slots = 1; ec.carryall_queue[0].status = 0;
            const int16_t idx = static_cast<int16_t>(w.mission.units[static_cast<size_t>(ui)].obj_index);
            Raw72 e = event(0x39, 1, 0, 0, 0, 0, 0); e[0] = 20; e[4] = 15;
            set_ev(w, 0, e);
            // object from variable +0x2d (0x8e51e0 flags 0x08)
            oe::orig_8e7700_var_set(w, 3, idx); w.evs.ev[0][0x2e] |= 0x08; w.evs.ev[0][0x2d] = 3;
            oe::orig_8e51e0_execute(w, gd, nullptr, 0);
            const auto& u = w.mission.units[static_cast<size_t>(ui)];
            expect(u.st == OrigState::WaitCarryall && u.dest_x == 20 && u.dest_y == 15 && ec.carryall_queue[0].status == 1,
                   "0x39: destination, queue slot, state 0x12");
        } else expect(false, "0x39 setup");
    }
    // ---- 0x47: pick up a cash crate without a unit ----
    {
        GameWorld w; loaded = loaded && camp(w);
        w.crates.clear();
        Raw72 c = event(27, 0, 0, 0, 0, 0, 0); c[0] = 5; c[4] = 5;               // type 0 cash crate in slot 0
        run1(w, c);
        const int32_t d0 = w.economy[2].cash_drip;
        Raw72 e = event(0x47, 2, 0, 0, 0, 0, 0);
        set_ev(w, 0, e);
        oe::orig_8e7700_var_set(w, 4, 0); w.evs.ev[0][0x2e] |= 0x08; w.evs.ev[0][0x2d] = 4;
        oe::orig_8e51e0_execute(w, gd, nullptr, 0);
        expect(!w.crates.empty() && !w.crates[0].alive && w.economy[2].cash_drip > d0, "0x47: 0x8d4ce0 cash crate for side 2");
    }
    // ---- 0x65: cancel unit slots by type, hold ----
    {
        GameWorld w; loaded = loaded && camp(w);
        auto& ec = w.economy[0];
        ec.unit_queues[1].building_type = tank;
        const size_t o0 = w.pending_orders.size();
        run1(w, event(0x65, 0, static_cast<uint8_t>(tank), 0, 0, 1, 0));
        int nc = 0;
        for (const auto& o : w.pending_orders) nc += o.order_type == OrderType::BuildUnitCancel ? 1 : 0;
        expect(w.pending_orders.size() == o0 + 1 && nc == 1 && ec.unit_queues[1].paused && !ec.unit_queues[0].paused,
               "0x65: BuildUnitCancel of the matching slot, +0x10 hold");
    }
    // ---- 28 with a mask: 0x456210 ----
    {
        GameWorld w; loaded = loaded && camp(w);
        int bx = -1, by = -1;
        for (int y = 1; y + 4 < w.mission.height && bx < 0; ++y)
            for (int x = 1; x + 4 < w.mission.width && bx < 0; ++x) {
                bool ok = true;
                for (int k = 0; k < 16 && ok; ++k) {
                    const uint32_t f = w.mission.at(x + (k & 3), y + (k >> 2)).oflags;
                    ok = (f & 0x7013f8u) == 0 && (f & 0x8000u) != 0 && (f & 0x800u) == 0;
                }
                if (ok) { bx = x; by = y; }
            }
        Raw72 e = event(28, 3, 0, 0, 0, 0, 0x0005); e[0] = static_cast<uint8_t>(bx); e[4] = static_cast<uint8_t>(by);
        run1(w, e);
        expect(bx >= 0 && (w.mission.at(bx, by).oflags & 0x800u) != 0 && (w.mission.at(bx + 2, by).oflags & 0x800u) != 0 &&
               (w.mission.at(bx + 1, by).oflags & 0x800u) == 0 && ((w.mission.at(bx, by).oflags >> 17) & 7u) == 3u,
               "28 value != 0: 0x456210 concrete on the mask bits");
    }
    // ---- float variables ----
    {
        GameWorld w; loaded = loaded && camp(w);
        oe::orig_8e7700_var_set(w, 10, bits(1.5f));
        run1(w, event(0x7a, 0, 0, 10, 0, 1, bits(2.25f)));                    // add
        const bool add_ok = var(w, 10) == bits(3.75f);
        run1(w, event(0x7a, 0, 0, 10, 0, 4, bits(10.0f)));                    // a * b / 100
        const bool pct_ok = var(w, 10) == bits(static_cast<float>(3.75 * 10.0 / 100.0));
        oe::orig_8e7700_var_set(w, 11, bits(7.0f));
        run1(w, event(0x7a, 0, 0, 11, 0, 5, bits(0.0f)));                     // division by zero -> inf
        const bool div0 = var(w, 11) == 0x7f800000;
        run1(w, event(0x7a, 0, 0, 11, 0, 7, bits(-2.0f)));                    // min
        const bool mn = var(w, 11) == bits(-2.0f);
        oe::orig_8e7700_var_set(w, 20, -7); oe::orig_8e7700_var_set(w, 21, 9);
        run1(w, event(0x7b, 0, 20, 0, 2, 0, 0));                              // int -> float
        const bool tofl = var(w, 20) == bits(-7.0f) && var(w, 21) == bits(9.0f);
        oe::orig_8e7700_var_set(w, 20, bits(-7.9f));
        run1(w, event(0x7b, 0, 20, 0, 1, 1, 0));                              // float -> int, truncation
        const bool toint = var(w, 20) == -7;
        std::printf("  [Info] 9c float: %f %d %d %d %d %d\n", static_cast<double>(f32(static_cast<uint32_t>(var(w, 10)))), add_ok, pct_ok, div0, mn, tofl);
        expect(add_ok && pct_ok && div0 && mn && tofl && toint, "0x7a / 0x7b float operators (x87 bit exact)");
    }
    // ---- game values ----
    {
        GameWorld w; loaded = loaded && camp(w);
        w.tick = 1234;
        run1(w, event(0xa0, 0, 0, 0, 0, 30, 0));
        run1(w, event(0xa3, 0, 24, 0, 0, 31, 0));                             // crate cash
        oe::orig_8e7700_var_set(w, 40, 0); oe::orig_8e7700_var_set(w, 41, 0);
        oe::orig_8e7700_var_set(w, 42, 3); oe::orig_8e7700_var_set(w, 43, 4);
        run1(w, event(0xc2, 0, 42, 40, 1, 32, 0));                            // exact distance 5
        run1(w, event(0xc2, 0, 42, 40, 0, 33, 0));                            // squared 25
        Raw72 c3 = event(0xc3, 0, 42, 40, 5, 0, 0); w32(c3.data() + 0x30, 34);
        run1(w, c3);                                                          // 25 <= 25
        Raw72 c0 = event(0xc0, 0, 0, 40, 0, 8, 100); w32(c0.data() + 0x30, 35);
        run1(w, c0);                                                          // dir 8 = east
        run1(w, event(0xa8, 1, 0, 0, 2, 37, 0));                              // cash
        run1(w, event(0x9c, 0, 38, 15, 0, 0, 0));                             // DAT_006d60d8[15]
        const bool ok = var(w, 30) == 1234 && var(w, 31) == gd.vars.crate_cash && var(w, 32) == 5 && var(w, 33) == 25 &&
                        var(w, 34) == 1 && var(w, 35) > 90 && std::abs(var(w, 36)) < 5 && var(w, 37) == w.economy[1].cash &&
                        var(w, 38) == static_cast<int8_t>(gd.special_indices.raw[15]);
        std::printf("  [Info] 9c values: tick=%d cash=%d dist=%d sq=%d in=%d pt=(%d,%d)\n", var(w, 30), var(w, 31), var(w, 32),
                    var(w, 33), var(w, 34), var(w, 35), var(w, 36));
        expect(ok, "0xa0 / 0xa3 / 0xa8 / 0x9c / 0xc0 / 0xc2 / 0xc3 game values");
    }
    // ---- hooks 6 / 10, key hook 1 ----
    {
        GameWorld w; loaded = loaded && camp(w);
        const int ui = tank >= 0 ? add_unit(w, 4, tank, 12, 12) : -1;
        // hook 6 block { var 0 = 0 }: the unit UpdateUnit keeps is removed
        set_ev(w, 0, event(0xea, 0, 0, 6, 0, 0, 0));
        set_ev(w, 1, event(0x78, 0, 0, 0, 0, 0, 0));
        set_ev(w, 2, event(0xff, 0, 0, 0, 0, 0, 0));
        set_ev(w, 3, event(0xff, 0, 0, 0, 0, 0, 0));
        oe::rebuild_derived(w);
        const int id = ui >= 0 ? w.mission.units[static_cast<size_t>(ui)].id : 0;
        w.step_units(gd, nullptr, 4);
        bool gone = true;
        for (const auto& u : w.mission.units) if (u.id == id && (u.alive || origcombat::is_dying(u))) gone = false;
        expect(ui >= 0 && gone, "hook 6: a 0 result removes the unit");
        // key hook 1 { var 0 = 0 } swallows nothing (0), { var 0 = 1 } swallows
        GameWorld k; loaded = loaded && camp(k);
        set_ev(k, 0, event(0xea, 0, 0, 1, 0, 0, 0));
        set_ev(k, 1, event(0x78, 0, 0, 0, 0, 0, 1));
        set_ev(k, 2, event(0xff, 0, 0, 0, 0, 0, 0));
        set_ev(k, 3, event(0xff, 0, 0, 0, 0, 0, 0));
        oe::rebuild_derived(k);
        const bool sw = originput::orig_8fcd20_key_hook(k, gd, nullptr, 0x41, true);
        const bool up = originput::orig_8fcd20_key_hook(k, gd, nullptr, 0x41, false);   // hook 2 not registered
        const bool esc = originput::orig_8fcd20_key_hook(k, gd, nullptr, 0x1b, true);
        expect(sw && !up && !esc && var(k, 1) == 0x41, "hook 1: key down with the raw VK, Esc excluded");
    }
    // ---- KillUnit +0x20, +0x08 & 0x1000000, 0x44c520 ranks ----
    {
        GameWorld w; loaded = loaded && camp(w);
        const int ri = rifle >= 0 ? add_unit(w, 1, rifle, 14, 14) : -1;
        if (ri >= 0) {
            UnitEntity& r = w.mission.units[static_cast<size_t>(ri)];
            w.kill_unit(r, 2, -1, false, gd, nullptr);
            const uint8_t a = w.mission.units[static_cast<size_t>(ri)].inf_act20;
            expect(a >= 9 && a <= 12, "KillUnit 0x49cde0.c:33: death action 9..12 into +0x20");
        } else expect(false, "KillUnit setup");
        GameWorld g; loaded = loaded && camp(g);
        const int gi = rifle >= 0 ? add_unit(g, 1, rifle, 16, 16) : -1;
        if (gi >= 0) {
            UnitEntity& r = g.mission.units[static_cast<size_t>(gi)];
            // a vehicle mark on its square, owned by side 2 (the vehicle's side bits come with the mark); side 2 has
            // nothing on this square, so the 0x49fa50 crush test finds no one
            g.mission.at(r.bf_x, r.bf_y).oflags = (g.mission.at(r.bf_x, r.bf_y).oflags & ~7u) | 8u | 2u;
            g.step_units(gd, nullptr, 1);
            const bool on = (g.mission.units[static_cast<size_t>(gi)].uflags & 0x1000000u) != 0;
            g.mission.at(g.mission.units[static_cast<size_t>(gi)].bf_x, g.mission.units[static_cast<size_t>(gi)].bf_y).oflags &= ~8u;
            g.step_units(gd, nullptr, 1);
            const bool off = (g.mission.units[static_cast<size_t>(gi)].uflags & 0x1000000u) == 0;
            expect(on && off, "UpdateUnit 0x497b90.c:72-79: +0x08 & 0x1000000 follows the vehicle bit of blockFrom");
        } else expect(false, "0x1000000 setup");
        GameWorld e; loaded = loaded && camp(e);
        e.evs.has_bldg.fill(1); e.evs.has_unit.fill(1);
        e.evs.has_bldg[6] = 0; e.evs.has_unit[6] = 0;
        e.evs.has_bldg[3] = 0; e.evs.has_unit[3] = 0;
        for (int t = 0; t < 3; ++t) {
            for (uint8_t s = 0; s < 8; ++s) if (e.evs.has_bldg[s] == 0 && e.evs.has_unit[s] == 0) e.orig_44c4f0_rank(s);
        }
        expect(e.elim_rank[3] == 0 && e.elim_rank[6] == 1 && e.elim_rank[0] == 0xff && e.elim_counter == 2,
               "0x44c520 / 0x44c4f0: ranks in side order, once");
    }

    std::printf("  [Info] 9c: bad=%d\n", bad);
    check(loaded && bad == 0, "Roadmap 9c: events 29 / 33 / 35 / 0x39 / 0x47 / 0x4a / 0x65 / 28, float + value variables, hooks 1 / 6, +0x20, +0x08 & 0x1000000, ranks");

}

}  // namespace d2k_selftest
