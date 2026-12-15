#include "selftest/test_common.h"

namespace d2k_selftest {

// Roadmap step 9b: the Gruntmods filters 0x8f9580 .. 0x8f2c50, conditions 31..36 by type, the remaining
// event actions, the hook re-entrancy guard and five mod missions (src/game/orig_events.cpp).
void run_orig_events_9b_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd) {
    using namespace d2k;
    namespace oe = d2k::origevents;
    using Raw28 = std::array<uint8_t, 28>;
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
    auto cond = [&](uint8_t type, uint8_t side, uint8_t b1a, uint8_t b1b, int32_t a0, int32_t a1, int32_t a2) {
        Raw28 c{};
        w32(c.data() + 0, a0); w32(c.data() + 4, a1); w32(c.data() + 8, a2);
        c[0x18] = side; c[0x19] = type; c[0x1a] = b1a; c[0x1b] = b1b;
        return c;
    };
    // filter criterion k: crit | negate << 6 | at-least << 7, value
    auto crit = [](uint8_t* f, int k, int c, int v, bool neg = false, bool ge = false) {
        f[8 + k] = static_cast<uint8_t>(c | (neg ? 0x40 : 0) | (ge ? 0x80 : 0));
        f[0x10 + k] = static_cast<uint8_t>(v);
    };
    auto set_ev = [&](GameWorld& w, int i, const Raw72& e) {
        w.evs.ev[static_cast<size_t>(i)] = e;
        w.evs.nev = std::max<uint32_t>(w.evs.nev, static_cast<uint32_t>(i + 1));
    };
    auto exec = [&](GameWorld& w, int i) { oe::orig_8e51e0_execute(w, gd, nullptr, i); };
    auto evalc = [&](GameWorld& w, const Raw28& c) { w.evs.cond[0] = c; return oe::eval_condition(w, gd, 0); };
    auto type_of_beh = [&](int beh, bool bldg) {
        if (bldg) { for (size_t i = 0; i < gd.buildings.size(); ++i) if (gd.buildings[i].behavior == beh) return static_cast<int>(i); }
        else { for (size_t i = 0; i < gd.units.size(); ++i) if (gd.units[i].behavior == beh) return static_cast<int>(i); }
        return -1;
    };
    auto add_unit = [&](GameWorld& w, uint8_t side, int type, int x, int y) -> UnitEntity* {
        const int ui = origair::orig_455870_add_unit(w, gd, side, static_cast<uint8_t>(type), x, y, x, y);
        return ui >= 0 ? &w.mission.units[static_cast<size_t>(ui)] : nullptr;
    };
    auto obj_var = [&](GameWorld& w, Raw72& e, int var, uint16_t idx) {   // object from variable +0x2d
        oe::orig_8e7700_var_set(w, var, static_cast<int16_t>(idx));
        e[0x2e] |= 0x08;
        e[0x2d] = static_cast<uint8_t>(var);
    };
    int tank = -1, tank2 = -1;
    for (size_t i = 0; i < gd.units.size(); ++i) {
        const auto& t = gd.units[i];
        if (t.primary_weapon >= 0 && t.is_infantry == 0 && t.behavior == 0) { if (tank < 0) tank = static_cast<int>(i); else if (tank2 < 0) tank2 = static_cast<int>(i); }
    }
    int rifle = -1;
    for (size_t i = 0; i < gd.units.size(); ++i) if (gd.units[i].is_infantry != 0 && gd.units[i].behavior == 0) { rifle = static_cast<int>(i); break; }
    const int silo = type_of_beh(5, true), harv = type_of_beh(1, false);

    // ---- filters ----
    {
        GameWorld w;
        const bool ok = camp(w) && tank >= 0 && silo >= 0;
        int bad = 0;
        auto expect = [&](bool v, const char* what) { if (!v) { ++bad; std::printf("  [Info] 9b filter FAIL: %s\n", what); } };
        UnitEntity* u1 = add_unit(w, 5, tank, 20, 20);
        UnitEntity* u2 = add_unit(w, 5, tank, 22, 20);
        if (u1) u1->tag = 9;
        (void)u2;
        // 0x8f9580 via condition 14 (record = filter): criterion 1 type, N = +0x1b, exact = +0x1a & 1
        Raw28 c = cond(14, 5, 1, 2, 0, 0, 0); crit(c.data(), 0, 1, tank);
        expect(evalc(w, c) == 1, "F unit type: exactly 2");
        c[0x1b] = 3;
        expect(evalc(w, c) == 0, "F unit type: not exactly 3");
        c = cond(14, 5, 1, 1, 0, 0, 0); crit(c.data(), 0, 1, tank); crit(c.data(), 1, 5, 9);
        expect(evalc(w, c) == 1, "F unit tag 9: exactly 1");
        c = cond(14, 5, 1, 1, 0, 0, 0); crit(c.data(), 0, 1, tank); crit(c.data(), 1, 5, 9, true);
        expect(evalc(w, c) == 1, "F unit negated tag: exactly 1");
        // 0x8f1900 area: rectangle (20, 20)..(21, 21) holds one of them
        c = cond(14, 5, 1, 1, 0, 0, 0); crit(c.data(), 0, 1, tank);
        c[0] = 20; c[1] = 20; c[2] = 21; c[3] = 21; c[4] = 1;
        expect(evalc(w, c) == 1, "F area rectangle");
        c[4] = 1 | 2;   // outside
        expect(evalc(w, c) == 1, "F area outside");
        // 0x8f1ab0: type == tank AND type == 255 -> none; with operator 0 at level 1 (OR) -> both
        c = cond(14, 5, 1, 2, 0, 0, 0); crit(c.data(), 0, 1, tank); crit(c.data(), 1, 1, 255);
        expect(evalc(w, c) == 0, "F combine AND");
        c[6] = 1;
        expect(evalc(w, c) == 1, "F combine OR");
        // criterion 0x3f +0x1c reload and 0x38 +0x29 through the raw layer
        if (u1) { u1->f29 = 6; u1->fire_cooldown = 3; }
        c = cond(14, 5, 1, 1, 0, 0, 0); crit(c.data(), 0, 0x38, 6); crit(c.data(), 1, 0x3f, 3);
        expect(evalc(w, c) == 1, "F unit +0x29 / +0x1c");
        // 0x8f8200 via condition 15: group of two silos
        auto addb = [&](int x, int y) {
            BuildingEntity b{};
            b.id = w.mission.next_entity_id++;
            b.side = 5; b.type = static_cast<uint8_t>(silo); b.tile_x = x; b.tile_y = y;
            b.x_fp = (x * 32) << 16; b.y_fp = (y * 32 + gd.buildings[static_cast<size_t>(silo)].y_pixel_offset) << 16;
            b.hp = b.max_hp = gd.buildings[static_cast<size_t>(silo)].max_hp;
            w.mission.buildings.push_back(b);
            w.rebuild_occupancy(gd);
            origmove::orig_update_object_indices(w, 5);
        };
        addb(20, 2); addb(23, 2);
        c = cond(15, 5, 1, 2, 0, 0, 0); crit(c.data(), 0, 2, gd.buildings[static_cast<size_t>(silo)].building_group);
        expect(evalc(w, c) == 1, "F building group: exactly 2");
        c = cond(15, 5, 1, 2, 0, 0, 0); crit(c.data(), 0, 2, gd.buildings[static_cast<size_t>(silo)].building_group); crit(c.data(), 1, 0x11, 100);
        expect(evalc(w, c) == 1, "F building hp% 100");
        // 0x8f4d70 via condition 16: event 27 crate type 3, timer 100
        {
            Raw72 e = event(27, 3, 2, 1, 4, 0, 100); e[0] = 2; e[4] = 20;
            set_ev(w, 0, e); exec(w, 0);
            c = cond(16, 0, 1, 1, 0, 0, 0); crit(c.data(), 0, 1, 3); crit(c.data(), 1, 7, 100); crit(c.data(), 2, 6, 4);
            expect(evalc(w, c) == 1, "F crate type / timer / +5 (event 27)");
            expect((w.mission.at(2, 20).oflags & 0x1000u) != 0, "E27 tile bit 0x1000");
        }
        // 0x8f4a80 via condition 17: rectangle (5..6, 5..6), criterion 7 = 0x8f4120 k 0 (x == 5) -> 2 squares
        c = cond(17, 0, 1, 2, 0, 0, 0); crit(c.data(), 0, 7, 5);
        c[0] = 5; c[1] = 5; c[2] = 6; c[3] = 6; c[4] = 1;
        expect(evalc(w, c) == 1, "F tile x == 5: exactly 2");
        c = cond(17, 0, 1, 1, 0, 0, 0); crit(c.data(), 0, 1, w.mission.at(6, 6).tile_index & 0xff);
        c[0] = 6; c[1] = 6; c[2] = 6; c[3] = 6; c[4] = 1;
        expect((w.mission.at(6, 6).tile_index > 0xff) || evalc(w, c) == 1, "F tile index");
        // 0x8f2460 via for-each 0x88 (counter variable nu): side == 3 -> 1
        {
            Raw72 e = event(0x88, 0, 0, 40, 0, 0, 0); crit(e.data() + 0x30, 0, 1, 3);
            set_ev(w, 1, e); exec(w, 1);
            expect(oe::orig_8e7740_var(w, 40) == 1, "F side (for-each 0x88 counter)");
            Raw72 e2 = event(0x88, 0, 0, 41, 0, 0, 0); crit(e2.data() + 0x30, 0, 9, 0, false, true);   // spice >= 0
            set_ev(w, 2, e2); exec(w, 2);
            expect(oe::orig_8e7740_var(w, 41) == 8, "F side spice >= 0: all 8 sides");
        }
        // 0x8f1d00 via for-each 0x84: a bullet of the tank weapon
        {
            const int wpn = gd.units[static_cast<size_t>(tank)].primary_weapon;
            const size_t n0 = w.projectiles.size();
            w.fire_weapon(5, wpn, (10 * 32) << 16, (10 * 32) << 16, (15 * 32) << 16, (10 * 32) << 16, 0, false, gd, nullptr);
            Raw72 e = event(0x84, 5, 0, 42, 0, 0, 0); crit(e.data() + 0x30, 0, 1, wpn);
            set_ev(w, 3, e); exec(w, 3);
            expect(w.projectiles.size() == n0 || oe::orig_8e7740_var(w, 42) >= 1, "F bullet weapon (for-each 0x84)");
        }
        // 0x8f21c0 via for-each 0x85: an explosion of type 1
        {
            w.spawn_explosion(1, 5, (12 * 32) << 16, (12 * 32) << 16, gd, nullptr);
            Raw72 e = event(0x85, 5, 0, 43, 0, 0, 0); crit(e.data() + 0x30, 0, 1, 1);
            set_ev(w, 4, e); exec(w, 4);
            expect(oe::orig_8e7740_var(w, 43) >= 1, "F explosion type (for-each 0x85)");
        }
        // 0x8f2870 / 0x8f2c50 via IF 0xed kinds 8 / 9 (a = var side2, b = var allegiance): body sets var 44
        {
            for (int k = 5; k < 12; ++k) set_ev(w, k, Raw72{});
            oe::orig_8e7700_var_set(w, 45, harv);
            Raw72 ifu = event(0xed, 0, 46, 8, 45, 0, 0); crit(ifu.data() + 0x30, 0, 3, 1);   // behaviour == 1
            set_ev(w, 5, ifu);
            set_ev(w, 6, event(0x78, 0, 0, 44, 0, 0, 7));                                      // var 44 = 7
            set_ev(w, 7, event(0xff, 0, 0, 0, 0, 0, 0));
            oe::orig_8e7700_var_set(w, 47, silo);
            Raw72 ifb = event(0xed, 0, 46, 9, 47, 0, 0); crit(ifb.data() + 0x30, 0, 3, 5);   // behaviour == 5
            set_ev(w, 8, ifb);
            set_ev(w, 9, event(0x78, 0, 0, 48, 0, 0, 9));
            set_ev(w, 10, event(0xff, 0, 0, 0, 0, 0, 0));
            oe::rebuild_derived(w);
            exec(w, 5);
            exec(w, 8);
            expect(oe::orig_8e7740_var(w, 44) == 7 && oe::orig_8e7740_var(w, 48) == 9, "F unit type / building type (IF 0xed 8 / 9)");
        }
        std::printf("  [Info] 9b filters: bad=%d\n", bad);
        check(ok && bad == 0, "Roadmap 9b: filters 0x8f9580 / 0x8f8200 / 0x8f1d00 / 0x8f21c0 / 0x8f4d70 / 0x8f4a80 / 0x8f2460 / 0x8f2870 / 0x8f2c50, 0x8f1900 / 0x8f1ab0");
    }

    // ---- conditions 31..36 by type ----
    {
        GameWorld w;
        const bool ok = camp(w) && tank >= 0;
        int bad = 0;
        auto expect = [&](bool v, const char* what) { if (!v) { ++bad; std::printf("  [Info] 9b cond FAIL: %s\n", what); } };
        add_unit(w, 5, tank, 20, 20);
        UnitEntity* v = add_unit(w, 5, tank, 22, 20);
        expect(evalc(w, cond(31, 5, static_cast<uint8_t>(tank), 0, 0, 0, 2)) == 1, "C31 units built of the type >= 2");
        expect(evalc(w, cond(31, 5, static_cast<uint8_t>(tank), 0, 0, 1, 3)) == 0, "C31 == 3 false");
        if (v) {   // a weapon kill by side 6 (0x8fc8c0.c:149-177 counts the loss and the kill)
            const int vid = v->id, vx = v->x_fp >> 16, vy = v->y_fp >> 16;
            for (int k = 0; k < 200; ++k) {
                const UnitEntity* cur = w.find_unit(vid);
                if (!cur || !cur->alive) break;
                d2k::origcombat::orig_49d2e0_damage_tiles(w, gd, nullptr, vx, vy, 0x60000, 8, 6, 0, false);
            }
        }
        expect(evalc(w, cond(33, 5, static_cast<uint8_t>(tank), 0, 0, 1, 1)) == 1, "C33 units lost of the type == 1");
        expect(evalc(w, cond(35, 6, static_cast<uint8_t>(tank), 5, 0, 0, 1)) == 1, "C35 kill table [type * 8 + side]");
        expect(evalc(w, cond(35, 6, static_cast<uint8_t>(tank), 4, 0, 0, 1)) == 0, "C35 other victim side");
        w.type_stats.bldgs_killed[6][7 * 8 + 5] = 2;
        expect(evalc(w, cond(36, 6, 7, 5, 1, 0, 2)) == 1, "C36 building kill table ==");
        expect(evalc(w, cond(32, 0, 0, 1, 0, 0, w.side_buildings_built[0])) == 1, "C32 total (+0x1b != 0)");
        std::printf("  [Info] 9b conditions: bad=%d\n", bad);
        check(ok && bad == 0, "Roadmap 9b: conditions 31..33 / 35 / 36 per-type branches (0x8e8a50 .. 0x8e8c70)");
    }

    // ---- event actions ----
    {
        GameWorld w;
        const bool ok = camp(w) && tank >= 0 && tank2 >= 0 && silo >= 0;
        int bad = 0;
        auto expect = [&](bool v, const char* what) { if (!v) { ++bad; std::printf("  [Info] 9b event FAIL: %s\n", what); } };
        UnitEntity* u = add_unit(w, 5, tank, 20, 20);
        const int uid = u ? u->id : 0;
        auto U = [&]() { return w.find_unit(uid); };
        // 22 damage at a pixel (side 6 weapon)
        {
            const int32_t h0 = U() ? U()->hp : 0;
            Raw72 e = event(22, 6, static_cast<uint8_t>(gd.units[static_cast<size_t>(tank)].primary_weapon), 0, 0, 0, 0);
            e[0] = 20; e[4] = 20; e[2] = 16; e[6] = 16;
            set_ev(w, 0, e); exec(w, 0);
            expect(U() && U()->hp < h0, "E22 damage tiles");
        }
        // 24 place building -> variable, tag; condition 32 by type
        {
            const int32_t b0 = w.type_stats.bldgs_built[5][static_cast<size_t>(silo)];
            Raw72 e = event(24, 5, static_cast<uint8_t>(silo), 0, 0, 0, 33); e[0] = 24; e[4] = 2; w32(e.data() + 0x30, 50);
            set_ev(w, 1, e); exec(w, 1);
            const int32_t idx = oe::orig_8e7740_var(w, 50);
            bool good = idx >= 0;
            for (const auto& b : w.mission.buildings) if (b.alive && b.side == 5 && static_cast<int16_t>(b.obj_index) == idx) good = good && b.tag == 33;
            expect(good && w.type_stats.bldgs_built[5][static_cast<size_t>(silo)] == b0 + 1, "E24 place building + var + tag");
            expect(evalc(w, cond(32, 5, static_cast<uint8_t>(silo), 0, 0, 0, b0 + 1)) == 1, "C32 per type after E24");
        }
        // 25 bullet / 26 explosion -> variable + tag
        {
            Raw72 e = event(25, 5, static_cast<uint8_t>(gd.units[static_cast<size_t>(tank)].primary_weapon), 0, 0, 0, 44);
            e[0] = 10; e[4] = 30; e[1] = 16; e[5] = 30; w32(e.data() + 0x30, 51);
            set_ev(w, 2, e); exec(w, 2);
            const int32_t bi = oe::orig_8e7740_var(w, 51);
            expect(bi == -1 || (bi >= 0 && static_cast<size_t>(bi) < w.projectiles.size() && w.projectiles[static_cast<size_t>(bi)].ev_tag == 44), "E25 bullet tag");
            Raw72 x = event(26, 5, 1, 0, 0, 0, 45); x[0] = 12; x[4] = 30; w32(x.data() + 0x30, 52);
            set_ev(w, 3, x); exec(w, 3);
            const int32_t xi = oe::orig_8e7740_var(w, 52);
            expect(xi >= 0 && w.explosions[static_cast<size_t>(xi)].ev_tag == 45, "E26 explosion + var + tag");
        }
        // 32 change tiles: mode 1 graphic only; full mode swaps TILEATR bits and sets the backup
        {
            Raw72 e = event(32, 0, 0, 0, 1, 0, 0); e[0] = 5; e[4] = 5; e[1] = 1; e[5] = 1; e[0x30] = 0x12; e[0x31] = 0;
            set_ev(w, 4, e); exec(w, 4);
            expect(w.mission.at(5, 5).tile_index == 0x12, "E32 mode 1");
            Raw72 f = event(32, 0, 0, 0, 0, 0, 0); f[0] = 6; f[4] = 6; f[1] = 1; f[5] = 1; f[0x30] = 0x13; f[0x31] = 0;
            set_ev(w, 5, f); exec(w, 5);
            const uint32_t a = w.mission.tile_attrs[0x13];
            expect(w.mission.at(6, 6).orig_tile_index == 0x13 && (w.mission.at(6, 6).oflags & a) == a, "E32 full mode");
        }
        // 34 destroyed building: the built counters are given back
        {
            const int32_t n0 = w.side_buildings_built[5];
            Raw72 e = event(34, 5, static_cast<uint8_t>(silo), 0, 0, 0, 0); e[0] = 24; e[4] = 8;
            set_ev(w, 6, e); exec(w, 6);
            bool dying = false;
            for (const auto& b : w.mission.buildings) if (b.tile_x == 24 && b.tile_y == 8 && b.bst == 0x11) dying = true;
            expect(w.side_buildings_built[5] == n0 && dying, "E34 placed and destroyed");
        }
        // 36 reset condition `value`; 39 falls into 40; 41 upgrade level; 46 CAI raw write
        {
            w.evs.cond[3][0x1a] = 5;
            set_ev(w, 7, event(36, 0, 0, 0, 0, 0, 3)); exec(w, 7);
            std::int32_t t14; std::memcpy(&t14, w.evs.cond[3].data() + 0x14, 4);
            expect(w.evs.cond[3][0x1a] == 0 && t14 == static_cast<int32_t>(w.tick), "E36 condition index = value (0x8ec900(value))");
            auto& ec = w.economy[3];
            ec.spice = 500; ec.spice_drip = 0; ec.cash = 100; ec.cash_drip = 0;
            set_ev(w, 8, event(39, 3, 0, 0, 0, 0, 0)); exec(w, 8);
            expect(ec.spice == 0 && ec.cash == 600, "E39 falls through into 40");
            const int g = gd.buildings[static_cast<size_t>(silo)].building_group;
            set_ev(w, 9, event(41, 5, static_cast<uint8_t>(g), 0, 0, 0, 2)); exec(w, 9);
            expect(w.economy[5].group_upgrade_level[static_cast<size_t>(g)] == 2, "E41 upgrade level");
            Raw72 c = event(46, 4, 0, 0, 0, 0, 0x10); w32(c.data() + 0x30, 77);
            set_ev(w, 10, c); exec(w, 10);
            expect(w.cai[4].m[0x10] == 77, "E46 CAI record write");
        }
        // unit actions through an object variable
        if (U()) {
            const uint16_t oi = U()->obj_index;
            U()->hp = 100;
            Raw72 e = event(0x33, 5, 0, 0, 0, 0, 10); obj_var(w, e, 60, oi);
            set_ev(w, 11, e); exec(w, 11);
            expect(U() && U()->hp == 90, "E0x33 hp - 10 (allegiance 0 subtracts)");
            Raw72 f = event(0x36, 5, 0, 0, 0, 0, 20); obj_var(w, f, 60, oi);
            set_ev(w, 12, f); exec(w, 12);
            expect(U() && (U()->uflags & (1u << 20)) != 0, "E0x36 +0x08 bit set");
            Raw72 r = event(0x37, 5, 0x29, 0, 0, 0, 7); obj_var(w, r, 60, oi);
            set_ev(w, 13, r); exec(w, 13);
            Raw72 r2 = event(0x37, 5, 0x80, 0, 0, 0, 9); obj_var(w, r2, 60, oi);   // 0x80: no mirrored field
            set_ev(w, 14, r2); exec(w, 14);
            Raw72 r3 = event(0x37, 5, 0x80, 0, 1, 0, 4); obj_var(w, r3, 60, oi);   // op 1 add
            set_ev(w, 15, r3); exec(w, 15);
            expect(U() && U()->f29 == 7 && U()->rawx[0x80] == 13, "E0x37 raw +0x29 (f29) and +0x80 (scratch)");
            Raw72 rd = event(0x8c, 5, 0x80, 0, 60, 61, 0);   // size 0, offset 0x80, index var 60, dst 61
            set_ev(w, 16, rd); exec(w, 16);
            expect(oe::orig_8e7740_var(w, 61) == 13, "E0x8c object slot read");
            const int32_t hp1 = U()->hp;
            Raw72 t = event(0x35, 5, static_cast<uint8_t>(tank2), 0, 0, 0, 0); obj_var(w, t, 60, oi);
            set_ev(w, 17, t); exec(w, 17);
            expect(U() && U()->type == tank2 && U()->hp == std::max(1, hp1 + gd.units[static_cast<size_t>(tank2)].max_hp - gd.units[static_cast<size_t>(tank)].max_hp),
                   "E0x35 change type");
            // 0x32 deploy != 0: silent removal (state 0x11, +0x2f = 1, no KillUnit counters)
            const int32_t lost0 = w.side_casualties[5];
            Raw72 k = event(0x32, 5, 0, 0, 0, 1, 0); obj_var(w, k, 60, oi);
            set_ev(w, 18, k); exec(w, 18);
            const UnitEntity* d = nullptr;
            for (const auto& q : w.mission.units) if (q.id == uid) d = &q;
            expect(d && origcombat::is_dying(*d) && d->corpse2f == 1 && w.side_casualties[5] == lost0, "E0x32 silent removal");
        }
        // building actions
        {
            BuildingEntity* b = nullptr;
            for (auto& bb : w.mission.buildings) if (bb.alive && bb.side == 5 && bb.type == silo && bb.bst != 0x11) { b = &bb; break; }
            if (b) {
                const int bid = b->id;
                const uint16_t oi = b->obj_index;
                auto B = [&]() { return w.find_building(bid); };
                Raw72 h = event(0x3d, 5, 0, 0, 1, 0, 0); obj_var(w, h, 62, oi);   // + 0
                set_ev(w, 19, h); exec(w, 19);
                Raw72 r = event(0x41, 5, 0x3a, 0, 0, 0, 21); obj_var(w, r, 62, oi);
                set_ev(w, 20, r); exec(w, 20);
                Raw72 r2 = event(0x41, 5, 0x21, 0, 0, 0, 12); obj_var(w, r2, 62, oi);
                set_ev(w, 21, r2); exec(w, 21);
                Raw72 fb = event(0x40, 5, 0, 0, 0, 0, 30); obj_var(w, fb, 62, oi);
                set_ev(w, 22, fb); exec(w, 22);
                expect(B() && B()->rawx[0x3a] == 21 && B()->turret_facing == 12 && (origbldg::flags28(*B()) & (1u << 30)) != 0,
                       "E0x41 raw +0x3a / +0x21, E0x40 +0x28 bit");
                Raw28 q = cond(15, 5, 1, 1, 0, 0, 0); crit(q.data(), 0, 48, 21);   // building criterion 0x30 = +0x3a
                expect(evalc(w, q) == 1, "F building +0x3a after E0x41");
                // +0x42 holds the building's own pool index (0x4563ef.c:63, 0x46d6d0.c:59); E0x8c reads it
                Raw72 ri = event(0x8c, 5, 0x42, 1, 62, 63, 0);   // size 1 (word), offset 0x42, index var 62, dst 63
                set_ev(w, 24, ri); exec(w, 24);
                expect(oe::orig_8e7740_var(w, 63) == static_cast<int32_t>(oi), "E0x8c building +0x42 = own index");
                Raw72 rx = event(0x8c, 5, 0x16, 0, 62, 63, 0);   // size 0 (byte), offset 0x16: the building's x square
                set_ev(w, 25, rx); exec(w, 25);
                expect(B() && oe::orig_8e7740_var(w, 63) == B()->tile_x, "E0x8c building +0x16 = x square (0x4563ef.c:97)");
                Raw72 k = event(0x3c, 5, 0, 0, 0, 1, 0); obj_var(w, k, 62, oi);
                set_ev(w, 23, k); exec(w, 23);
                expect(B() && B()->bst == 0x11 && B()->death3b == 1, "E0x3c silent removal");
            } else {
                expect(false, "silo for building actions");
            }
        }
        // crates: 0x48 raw move, 0x46 removal, 0x90 slot read
        {
            Raw72 e = event(27, 2, 0, 0, 0, 0, 0); e[0] = 3; e[4] = 21;
            set_ev(w, 24, e); exec(w, 24);
            int k = -1;
            for (size_t i = 0; i < w.crates.size(); ++i) if (w.crates[i].alive && w.crates[i].tile_x == 3 && w.crates[i].tile_y == 21) k = static_cast<int>(i);
            Raw72 m = event(0x48, 0, 0, 0, 1, 0, 1); obj_var(w, m, 63, static_cast<uint16_t>(k));   // +0 += 1
            set_ev(w, 25, m); exec(w, 25);
            const bool moved = k >= 0 && w.crates[static_cast<size_t>(k)].tile_x == 4 && (w.mission.at(4, 21).oflags & 0x1000u) != 0 &&
                               (w.mission.at(3, 21).oflags & 0x1000u) == 0;
            oe::orig_8e7700_var_set(w, 63, k);
            set_ev(w, 26, event(0x90, 0, 2, 0, 63, 64, 0)); exec(w, 26);   // +2 type
            const bool rd = oe::orig_8e7740_var(w, 64) == 2;
            Raw72 x = event(0x46, 0, 0, 0, 0, 0, 0); obj_var(w, x, 63, static_cast<uint16_t>(k));
            set_ev(w, 27, x); exec(w, 27);
            expect(moved && rd && k >= 0 && !w.crates[static_cast<size_t>(k)].alive && (w.mission.at(4, 21).oflags & 0x1000u) == 0,
                   "E0x48 / E0x90 / E0x46 crate slot");
        }
        // tiles: 0x4c raw +9, 0x8a / 0x91 reads, 0x4b bit
        {
            auto one_tile = [](Raw72& r) { r[0x30] = 7; r[0x31] = 7; r[0x32] = 7; r[0x33] = 7; r[0x34] = 1; };   // filter rectangle
            Raw72 e = event(0x4c, 0, 9, 0, 0, 0, 5); one_tile(e);
            set_ev(w, 28, e); exec(w, 28);
            oe::orig_8e7700_var_set(w, 65, 1);
            Raw72 a = event(0x8a, 0, 0, 65, 0, 0, 0); one_tile(a);   // the counter variable starts at 0
            set_ev(w, 29, a); exec(w, 29);
            oe::orig_8e7700_var_set(w, 66, 7); oe::orig_8e7700_var_set(w, 67, 7);
            set_ev(w, 30, event(0x91, 0, 9, 0, 66, 68, 0)); exec(w, 30);
            Raw72 bt = event(0x4b, 0, 0, 0, 0, 0, 26); one_tile(bt);
            set_ev(w, 31, bt); exec(w, 31);
            expect(w.mission.at(7, 7).tile_damage == 5 && oe::orig_8e7740_var(w, 65) == 5 && oe::orig_8e7740_var(w, 68) == 5 && w.mission.at(8, 7).tile_damage != 5 &&
                   (w.mission.at(7, 7).oflags & (1u << 26)) != 0, "E0x4c / E0x8a / E0x91 / E0x4b tile");
        }
        // variables
        {
            oe::orig_8e7700_var_set(w, 60, 3);
            set_ev(w, 32, event(0x78, 0, 1, 57, 60, 1, 10)); exec(w, 32);   // var[57 + var60] += 10 (op = deploy)
            const bool v78 = oe::orig_8e7740_var(w, 60) == 13;
            oe::orig_8e7700_var_set(w, 61, 2); oe::orig_8e7700_var_set(w, 72, 99);
            set_ev(w, 33, event(0x79, 0, 62, 0, 70, 61, 0)); exec(w, 33);
            const bool v79 = oe::orig_8e7740_var(w, 62) == 99;
            Raw72 r = event(0x7d, 0, 69, 0, 0, 0, 8); w32(r.data() + 0x30, 5);
            set_ev(w, 34, r); exec(w, 34);
            const int32_t rv = oe::orig_8e7740_var(w, 69);
            Raw72 l = event(0x80, 0, 73, 2, 0, 75, 0); l[0x30] = 1; l[0x31] = 2; l[0x32] = 3; l[0x33] = 4;
            oe::orig_8e7700_var_set(w, 75, 1);
            set_ev(w, 35, l); exec(w, 35);
            const bool v80 = oe::orig_8e7740_var(w, 73) == 3 && oe::orig_8e7740_var(w, 74) == 4;
            set_ev(w, 36, event(0x93, 4, 0, 0, 0, 76, 0x10)); exec(w, 36);
            set_ev(w, 37, event(0x96, 0, 0x2d, 0, static_cast<uint8_t>(harv), 77, 0)); exec(w, 37);
            expect(v78 && v79 && rv >= 5 && rv <= 8 && v80 && oe::orig_8e7740_var(w, 76) == 77 && oe::orig_8e7740_var(w, 77) == 1,
                   "E0x78 indexed / 0x79 / 0x7d / 0x80 / 0x93 / 0x96");
        }
        // order events: 0x62 / 0x63 / 0x66 / 0x68 / 0x6b / 0x59 go through the order queue
        {
            const size_t q0 = w.pending_orders.size();
            w.economy[0].bldg_queue.building_type = silo;
            set_ev(w, 38, event(0x62, 0, 0, 0, 0, 1, 0)); exec(w, 38);
            set_ev(w, 39, event(0x63, 0, 0, 0, 0, 0, 0)); exec(w, 39);
            w.economy[0].frigate_inbound = 0; w.economy[0].starport_purchase_lock = 0;
            set_ev(w, 40, event(0x66, 0, 4, 0, 0, 0, 0)); exec(w, 40);
            set_ev(w, 41, event(0x68, 0, 0, 0, 0, 0, 0)); exec(w, 41);
            set_ev(w, 42, event(0x6b, 0, 0, 0, 0, 0, 0)); exec(w, 42);
            set_ev(w, 43, event(0x59, 0, 0, 0, 0, 0, 0)); exec(w, 43);
            bool good = w.pending_orders.size() == q0 + 6 && w.economy[0].bldg_queue.paused && w.economy[0].starport_purchase_lock == 1;
            if (good) {   // (the queue keeps its own order, so look the types up)
                const OrderType want[6] = {OrderType::BuildBldgCancel, OrderType::PlaceBuilding, OrderType::StarportPick,
                                           OrderType::StarportPurchase, OrderType::UpgradeCancel, OrderType::UnitRetreat};
                for (OrderType t : want) {
                    bool f = false;
                    for (const auto& o : w.pending_orders) f = f || o.order_type == t;
                    good = good && f;
                }
            }
            expect(good, "E0x62 / 0x63 / 0x66 / 0x68 / 0x6b / 0x59 orders");
        }
        std::printf("  [Info] 9b events: bad=%d\n", bad);
        check(ok && bad == 0, "Roadmap 9b: event actions 22..46, 0x33..0x4c, 0x59..0x6b, 0x78..0x96 and the 0x32 / 0x3c silent removal");
    }

    // ---- hook re-entrancy: a hook block that adds units must not move the caller's objects ----
    {
        GameWorld w;
        bool ok = camp(w) && rifle >= 0;
        Raw72 h = event(0xea, 0, 0, 0x11, 0, 0, 0);                               // hook 0x11 block
        Raw72 lp = event(0xf1, 0, 80, 0, 0, 0, 0); w32(lp.data() + 0x30, 27);   // for var80 = 0..27
        Raw72 add = event(23, 5, static_cast<uint8_t>(rifle), 0, 0, 0, 0); add[0] = 80; add[4] = 12; add[0x1f] = 0x01; w32(add.data() + 0x30, 81);
        set_ev(w, 0, h); set_ev(w, 1, lp); set_ev(w, 2, add);
        set_ev(w, 3, event(0xff, 0, 0, 0, 0, 0, 0)); set_ev(w, 4, event(0xff, 0, 0, 0, 0, 0, 0));
        oe::rebuild_derived(w);
        w.mission.units.shrink_to_fit();
        oe::reserve_for_hooks(w);                                              // as the event step does each tick
        const size_t n0 = w.mission.units.size();
        const UnitEntity* first = w.mission.units.empty() ? nullptr : &w.mission.units[0];
        const int32_t r = oe::orig_8e71a0_hook(w, gd, nullptr, 0x11, 5, 1, 2, 3, 4, 5);
        ok = ok && first && first == &w.mission.units[0] && w.mission.units.size() >= n0 + 20 && r == 1;
        std::printf("  [Info] 9b hook 0x11: added=%zu\n", w.mission.units.size() - n0);
        check(ok, "Roadmap 9b: a hook block adding units keeps the caller's UnitEntity references (no reallocation)");
    }

    // ---- five mod missions with the most extension events: 6000 ticks twice ----
    if (std::getenv("D2K_SKIP_MOD_MAPS") == nullptr) {
        static constexpr const char* kMods[5] = {"FEYS18V1", "FEYS17V2", "FEYS13V1", "FEYS05V1", "FEYS06V2"};
        int loaded = 0, same = 0;
        std::string info;
        for (const char* code : kMods) {
            uint32_t crc[2] = {0, 0};
            uint64_t ran = 0;
            bool ld = true;
            for (int run = 0; run < 2 && ld; ++run) {
                GameWorld w;
                if (!w.load_mission(data_dir, code, gd, nullptr)) { ld = false; break; }
                for (int t = 0; t < 6000; ++t) w.step(gd, nullptr);
                crc[run] = w.compute_sync_crc32();
                if (run == 0) ran = w.evs.stat_executed;
            }
            if (!ld) { info += std::string(code) + ":noload "; continue; }
            ++loaded;
            if (crc[0] == crc[1]) ++same;
            info += std::string(code) + ":" + std::to_string(ran) + (crc[0] == crc[1] ? " " : "(CRC differs) ");
        }
        std::printf("  [Info] 9b mod missions (events run in 6000 ticks): %s\n", info.c_str());
        check(loaded == 5 && same == 5, "Roadmap 9b: 5 mod missions run 6000 ticks, two runs give the same CRC");
    }
}

}  // namespace d2k_selftest
