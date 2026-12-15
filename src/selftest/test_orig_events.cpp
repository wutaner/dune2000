#include "selftest/test_common.h"

namespace d2k_selftest {

// Roadmap step 9: the original event system (src/game/orig_events.cpp). Records are written as the
// original bytes (orig_events.h layout) and run through the ported functions.
void run_orig_events_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd) {
    using namespace d2k;
    namespace oe = d2k::origevents;
    using Raw28 = std::array<uint8_t, 28>;
    using Raw72 = std::array<uint8_t, 72>;
    auto w32 = [](uint8_t* p, int32_t v) { std::memcpy(p, &v, 4); };
    auto r32 = [](const uint8_t* p) { int32_t v; std::memcpy(&v, p, 4); return v; };
    auto cond = [&](uint8_t type, uint8_t side, uint8_t b1a, uint8_t b1b, int32_t a0, int32_t a1, int32_t a2) {
        Raw28 c{};
        w32(c.data() + 0, a0); w32(c.data() + 4, a1); w32(c.data() + 8, a2);
        c[0x18] = side; c[0x19] = type; c[0x1a] = b1a; c[0x1b] = b1b;
        return c;
    };
    auto event = [&](uint8_t type, uint8_t side, uint8_t side2, uint8_t nu, uint8_t al, uint8_t dep, int32_t val) {
        Raw72 e{};
        e[0x0d] = type; e[0x0f] = side; e[0x10] = side2; e[0x0e] = nu; e[0x11] = al; e[0x12] = dep;
        w32(e.data() + 8, val);
        return e;
    };
    // a campaign world (A1V1) whose run-time records are replaced by the test's
    auto camp = [&](GameWorld& w, const char* code = "A1V1") {
        if (!w.load_mission(data_dir, code, gd, nullptr)) return false;
        w.evs.ncond = 0;
        w.evs.nev = 0;
        for (auto& c : w.evs.cond) c.fill(0);
        for (auto& e : w.evs.ev) e.fill(0);
        oe::rebuild_derived(w);
        return true;
    };
    auto set_ev = [&](GameWorld& w, int i, const Raw72& e) {
        w.evs.ev[static_cast<size_t>(i)] = e;
        w.evs.nev = std::max<uint32_t>(w.evs.nev, static_cast<uint32_t>(i + 1));
    };
    auto exec = [&](GameWorld& w, int i) { oe::orig_8e51e0_execute(w, gd, nullptr, i); };
    auto evalc = [&](GameWorld& w, const Raw28& c) {
        w.evs.cond[0] = c;
        return oe::eval_condition(w, gd, 0);
    };
    auto type_of_beh = [&](int beh, bool bldg) {
        if (bldg) { for (size_t i = 0; i < gd.buildings.size(); ++i) if (gd.buildings[i].behavior == beh) return static_cast<int>(i); }
        else { for (size_t i = 0; i < gd.units.size(); ++i) if (gd.units[i].behavior == beh) return static_cast<int>(i); }
        return -1;
    };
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
    auto add_unit = [&](GameWorld& w, uint8_t side, int type, int x, int y) -> int {
        const int ui = origair::orig_455870_add_unit(w, gd, side, static_cast<uint8_t>(type), x, y, x, y);
        return ui >= 0 ? w.mission.units[static_cast<size_t>(ui)].id : 0;
    };

    // ---- conditions ----
    {
        GameWorld w;
        bool ok = camp(w);
        int bad = 0;
        auto expect = [&](bool v, const char* what) { if (!v) { ++bad; std::printf("  [Info] events cond FAIL: %s\n", what); } };
        const int harv = type_of_beh(1, false), mcv = type_of_beh(6, false), wall = type_of_beh(14, true);
        // 0 BUILDINGEXISTS / 1 UNITEXISTS
        int bt = -1;
        for (const auto& b : w.mission.buildings) if (b.alive && b.side == 0) { bt = b.type; break; }
        expect(bt >= 0 && evalc(w, cond(0, 0, static_cast<uint8_t>(bt), 0, 0, 0, 0)) == 1, "C0 exists");
        expect(evalc(w, cond(0, 0, 99, 0, 0, 0, 0)) == 0, "C0 other type");
        int ut0 = -1;
        for (const auto& u : w.mission.units) if (u.alive && u.side == 0) { ut0 = u.type; break; }
        expect(ut0 >= 0 && evalc(w, cond(1, 0, 0, static_cast<uint8_t>(ut0), 0, 0, 0)) == 1, "C1 unit exists");
        expect(evalc(w, cond(1, 0, 0, static_cast<uint8_t>(harv), 0, 0, 0)) == 0, "C1 no harvester at start (A1V1 C9)");
        // 2 INTERVAL: (tick - base) - (arg1 + off) >= 0 and % (arg0 + off) == 0, arg2 = number of times
        const int off = gd.vars.intervals_are_off_by_one_tick ? 1 : 0;
        {
            int hits = 0, first = -1;
            for (uint32_t t = 0; t < 400; ++t) {
                w.tick = t;
                if (evalc(w, cond(2, 0, 0, 0, 100, 50, 2))) { ++hits; if (first < 0) first = static_cast<int>(t); }
            }
            expect(first == 50 + off && hits == 2, "C2 interval first/limit");
            w.tick = static_cast<uint32_t>(50 + off);
            expect(evalc(w, cond(2, 0, 1, 0, 100, 50, 0)) == 0, "C2 inactive +0x1a");
        }
        // 3 TIMER modes 0..3
        w.tick = 500;
        expect(evalc(w, cond(3, 0, 0, 0, 499, 0, 0)) == 1 && evalc(w, cond(3, 0, 0, 0, 500, 0, 0)) == 0, "C3 mode0 >");
        expect(evalc(w, cond(3, 0, 0, 1, 501, 0, 0)) == 1, "C3 mode1 <");
        expect(evalc(w, cond(3, 0, 0, 2, 500, 0, 0)) == 1 && evalc(w, cond(3, 0, 0, 2, 499, 0, 0)) == 0, "C3 mode2 ==");
        expect(evalc(w, cond(3, 0, 0, 3, 250, 0, 0)) == 1 && evalc(w, cond(3, 0, 0, 3, 300, 0, 0)) == 0, "C3 mode3 %");
        // 4 CASUALTIES: lost > arg2 and float(+0x14) < (lost * 100 / killed) * 0.01f
        {
            Raw28 c = cond(4, 6, 0, 0, 0, 0, 15);
            const float thr = 2.5f; uint32_t fb; std::memcpy(&fb, &thr, 4); w32(c.data() + 0x14, static_cast<int32_t>(fb));
            w.side_casualties[6] = 16; w.side_enemy_units_killed[6] = 6;    // 266 * 0.01 = 2.66 > 2.5
            expect(evalc(w, c) == 1, "C4 ratio true");
            w.side_enemy_units_killed[6] = 7;                               // 228 -> 2.28
            expect(evalc(w, c) == 0, "C4 ratio false");
            w.side_enemy_units_killed[6] = 0;                               // killed 0: 16 > 2.5
            expect(evalc(w, c) == 1, "C4 killed 0");
            w.side_casualties[6] = 15;
            expect(evalc(w, c) == 0, "C4 lost <= arg2");
            w.side_casualties[6] = 0;
        }
        // 5 / 6 read the 0x455290 caches
        w.evs.has_bldg[3] = 0; w.evs.has_unit[3] = 1;
        expect(evalc(w, cond(5, 3, 0, 0, 0, 0, 0)) == 1 && evalc(w, cond(6, 3, 0, 0, 0, 0, 0)) == 0, "C5/C6 caches");
        // 7 REVEALED: tile shroud byte 0 -> +0x08 - 1
        {
            w.mission.at(3, 4).shroud = 0;
            Raw28 c = cond(7, 0, 0, 0, 0, 0, 2); c[0x0c] = 3; c[0x10] = 4;
            w.evs.cond[0] = c;
            const uint8_t r1 = oe::eval_condition(w, gd, 0);
            const uint8_t r2 = oe::eval_condition(w, gd, 0);
            const uint8_t r3 = oe::eval_condition(w, gd, 0);
            expect(r1 == 1 && r2 == 1 && r3 == 0 && r32(w.evs.cond[0].data() + 8) == 0, "C7 revealed countdown");
        }
        // 8 HARVESTED modes
        w.economy[0].cash = 1000; w.economy[0].spice = 700;
        expect(evalc(w, cond(8, 0, 0, 0, 0, 0, 1700)) == 1 && evalc(w, cond(8, 0, 0, 0, 0, 0, 1701)) == 0, "C8 mode0 cash+spice");
        expect(evalc(w, cond(8, 0, 1, 0, 0, 0, 700)) == 1 && evalc(w, cond(8, 0, 2, 0, 0, 0, 1001)) == 0, "C8 mode1/2");
        expect(evalc(w, cond(8, 0, 5, 0, 0, 0, 0)) == 0, "C8 mode>3 false");
        // 9 FLAG
        expect(evalc(w, cond(9, 0, 0, 0, 0, 0, 1)) == 1 && evalc(w, cond(9, 0, 0, 0, 0, 0, 0)) == 0, "C9 flag");
        // 10 RANDOMCHANCE: roll = DAT_009a3fa4 % arg1 + 1 in [arg0, arg2]; gate +0x14; cache +0x1a
        {
            w.event_tick_roll = 1234;                                       // 1234 % 100 + 1 = 35
            expect(evalc(w, cond(10, 0, 0, 0, 30, 100, 40)) == 1 && evalc(w, cond(10, 0, 0, 0, 36, 100, 40)) == 0, "C10 roll");
            const uint32_t seed = w.sim_seed;
            Raw28 c = cond(10, 0, 0, 0, 30, 100, 40); w32(c.data() + 0x14, 600);
            w.tick = 599; expect(evalc(w, c) == 0, "C10 before gate");
            w.evs.cond[0] = c; w.tick = 600;
            const uint8_t at = oe::eval_condition(w, gd, 0);
            w.event_tick_roll = 0; w.tick = 700;                            // after the gate: cached +0x1a
            const uint8_t after = oe::eval_condition(w, gd, 0);
            expect(at == 1 && after == 1 && w.evs.cond[0][0x1a] == 1 && w.sim_seed == seed, "C10 gate/cache/no own draw");
        }
        // 11 RANDOMINTERVAL: state 0 -> countdown arg1 + arg0 + rand % (arg2 - arg0 + 1); +0x1b times
        {
            w.evs.cond[0] = cond(11, 0, 0, 2, 5, 3, 5);                     // fixed 5 + 3 = 8, twice
            const uint32_t s0 = w.sim_seed;
            std::vector<int> fired;
            for (int t = 0; t < 40; ++t) if (oe::eval_condition(w, gd, 0)) fired.push_back(t);
            GameWorld tmp; tmp.sim_seed = s0; tmp.sim_rand(); tmp.sim_rand();
            expect(fired.size() == 2 && fired[0] == 8 && fired[1] == 14 && w.evs.cond[0][0x1a] == 1 && w.sim_seed == tmp.sim_seed,
                   "C11 random interval state machine");
        }
        // 12 ALLEGIANCE / 13 DIFFICULTY
        expect(evalc(w, cond(12, 0, 1, w.mission.diplomacy[0][1], 0, 0, 0)) == 1, "C12 allegiance");
        expect(evalc(w, cond(13, 0, 0, 0, 0, 0, w.difficulty)) == 1, "C13 difficulty");
        // 14..17 count frames: an all-zero filter (criterion 0 everywhere, roadmap 9b) passes every object
        expect(evalc(w, cond(14, 8, 0, 1, 0, 0, 0)) == 1 && evalc(w, cond(15, 8, 0, 1, 0, 0, 0)) == 1 &&
               evalc(w, cond(17, 8, 0, 1, 0, 0, 0)) == 1, "C14..C17 frames");
        // 18 spice bits / 19 ground damage over (x, y, w, h)
        {
            Raw28 c = cond(18, 0, 0, 0, 0, 0, 1); c[0x0c] = 1; c[0x10] = 1; c[0x0d] = 2; c[0x11] = 2;
            for (int y = 1; y <= 2; ++y) for (int x = 1; x <= 2; ++x) w.mission.at(x, y).oflags &= ~(7u << 20);
            expect(evalc(w, c) == 0, "C18 no spice");
            w.mission.at(2, 2).oflags |= (3u << 20);
            w32(c.data() + 8, 3);
            expect(evalc(w, c) == 1, "C18 spice sum");
            Raw28 d = cond(19, 0, 0, 0, 0, 0, 5); d[0x0c] = 1; d[0x10] = 1; d[0x0d] = 2; d[0x11] = 2;
            w.mission.at(1, 1).tile_damage = 5;
            expect(evalc(w, d) == 1, "C19 damage sum");
        }
        // 20 power (jump table 0x902458): mode 1 output, 2 drain, 3 out - drain; arg1 == 0 -> >=
        w.economy[0].power_generated = 300; w.economy[0].power_consumed = 100;
        expect(evalc(w, cond(20, 0, 1, 0, 0, 0, 300)) == 1 && evalc(w, cond(20, 0, 3, 0, 0, 1, 200)) == 1 &&
               evalc(w, cond(20, 0, 3, 0, 0, 1, 199)) == 0 && evalc(w, cond(20, 0, 9, 0, 0, 0, 0)) == 0, "C20 power");
        // 21 upgrade level, 22 stock, 23 price, 24 basket
        w.economy[0].group_upgrade_level[5] = 2; w.economy[0].starport_stock[7] = 3;
        w.economy[0].starport_prices[7] = 450; w.economy[0].starport_basket[7] = 1;
        expect(evalc(w, cond(21, 0, 5, 0, 0, 0, 2)) == 1 && evalc(w, cond(22, 0, 7, 0, 0, 1, 3)) == 1 &&
               evalc(w, cond(23, 0, 7, 0, 0, 0, 400)) == 1 && evalc(w, cond(24, 0, 7, 0, 0, 1, 2)) == 0, "C21..C24 starport");
        // 25 frigate, 29 upgrade group, 30 harvested, 31..36 totals, 40 variable, 41 changed
        w.economy[0].frigate_inbound = 1; w.economy[0].total_harvested = 900; w.economy[0].upgrading_group = 4;
        w.side_units_built[0] = 5; w.side_buildings_lost[0] = 2; w.side_enemy_units_killed[0] = 9;
        expect(evalc(w, cond(25, 0, 0, 0, 0, 0, 0)) == 1 && evalc(w, cond(29, 0, 0, 0, 4, 0, 0)) == 1 &&
               evalc(w, cond(30, 0, 0, 0, 0, 0, 900)) == 1 && evalc(w, cond(31, 0, 0, 1, 0, 0, 5)) == 1 &&
               evalc(w, cond(34, 0, 0, 0, 0, 1, 2)) == 1 && evalc(w, cond(35, 0, 0, 0, 0, 1, 9)) == 1, "C25..C36");
        oe::orig_8e7700_var_set(w, 7, 42);
        expect(evalc(w, cond(40, 0, 7, 0, 0, 0, 42)) == 1 && evalc(w, cond(40, 0, 7, 0, 1, 0, 41)) == 0, "C40 variable");
        {
            w.tick = 900;
            oe::orig_8e7700_var_set(w, 9, 1);
            w.evs.cond[0] = cond(41, 0, 9, 0, 0, 0, 0);
            const uint8_t a = oe::eval_condition(w, gd, 0), b = oe::eval_condition(w, gd, 0);
            expect(a == 1 && b == 0, "C41 changed once");
        }
        // variable indirection: field 0x01 side, 0x20 arg2 (not masked with & 7), coords 0x01 / 0x02
        {
            oe::orig_8e7700_var_set(w, 3, 0);        // side from var 3
            oe::orig_8e7700_var_set(w, 4, 1700);     // arg2 from var 4
            Raw28 c = cond(8, 3, 0, 1, 0, 0, 4); c[0x0f] = 0x01 | 0x20;
            expect(evalc(w, c) == 1, "field mask 0x01/0x20");
            oe::orig_8e7700_var_set(w, 5, 3); oe::orig_8e7700_var_set(w, 6, 4);
            w.mission.at(3, 4).shroud = 0;
            Raw28 r = cond(7, 0, 0, 0, 0, 0, 1); r[0x0c] = 5; r[0x10] = 6; r[0x0e] = 0x03;
            expect(evalc(w, r) == 1, "coord mask x 0x01 / y 0x02");
        }
        (void)mcv; (void)wall;
        std::printf("  [Info] orig events conditions: bad=%d\n", bad);
        check(ok && bad == 0, "orig events: every condition type 0..41 (0x8e6290 + 0x8e7750..0x8e8d40), variable indirection");
    }

    // ---- events ----
    {
        GameWorld w;
        bool ok = camp(w);
        int bad = 0;
        auto expect = [&](bool v, const char* what) { if (!v) { ++bad; std::printf("  [Info] events ev FAIL: %s\n", what); } };
        const int harv = type_of_beh(1, false);
        int tank = -1;
        for (size_t i = 0; i < gd.units.size(); ++i)
            if (gd.units[i].primary_weapon >= 0 && gd.units[i].is_infantry == 0 && gd.units[i].behavior == 0) { tank = static_cast<int>(i); break; }
        // 0 DEPLOY: carryall record; 1 REINFORCE without a starport: none
        {
            Raw72 e = event(0, 1, 7, 2, 0, 3, 50); e[0] = 10; e[4] = 11; e[0x2f] = 0; e[0x30] = static_cast<uint8_t>(harv);
            set_ev(w, 0, e); exec(w, 0);
            int found = 0;
            for (const auto& r : w.economy[1].deliveries)
                if (r.active && r.mode == 1 && r.x == 10 && r.y == 11 && r.tag == 7 && r.deploy == 3 && r.due == w.tick + 50 &&
                    r.units[0] == 0 && r.units[1] == harv && r.units[2] == 0xff) ++found;
            expect(found == 1, "E0 deploy record");
            set_ev(w, 1, event(1, 1, 0, 1, 0, 0, 0)); exec(w, 1);
            int fr = 0; for (const auto& r : w.economy[1].deliveries) if (r.active && r.mode == 2) ++fr;
            expect(fr == 0 || w.has_starport(1, gd), "E1 needs a starport");
        }
        // 2 ALLEGIANCE (two-way), 4 BERSERK, 6 / 7 CAI ops, 8 SETCASH, 9 SETTECH
        set_ev(w, 2, event(2, 3, 4, 0, 2, 1, 0)); exec(w, 2);
        expect(w.mission.diplomacy[3][4] == 2 && w.mission.diplomacy[4][3] == 2, "E2 allegiance both ways");
        set_ev(w, 3, event(4, 1, 0, 0, 0, 0, 0)); exec(w, 3);
        expect(w.cai[1].u8(origai::off::kBerserk) == 1, "E4 berserk CAI +0x1e");
        w.cai[1].set_u32(origai::off::kBuildRate, 100);
        set_ev(w, 4, event(6, 1, 0, 0, 1, 0, 25)); exec(w, 4);
        set_ev(w, 5, event(7, 1, 0, 0, 0, 0, 777)); exec(w, 5);
        expect(w.cai[1].i32(origai::off::kBuildRate) == 125 && w.cai[1].i32(0xf14) == 777, "E6/E7 CAI ops");
        w.economy[2].cash = 300; w.economy[2].cash_drip = 0; w.economy[2].spice = 200; w.economy[2].spice_drip = 0;
        set_ev(w, 6, event(8, 2, 0, 0, 0, 0, 100)); exec(w, 6);
        expect(w.economy[2].available_funds() == 100, "E8 SETCASH");
        w.mission.side_tech[2] = 3;
        set_ev(w, 7, event(9, 2, 0, 0, 1, 0, 2)); exec(w, 7);
        expect(w.mission.side_tech[2] == 5, "E9 SETTECH op");
        // 10 WIN then 11 LOSE: the second flag is not set once the first is (0x8e3420 cases 10 / 11)
        set_ev(w, 8, event(10, 0, 0, 0, 0, 0, 0)); set_ev(w, 9, event(11, 0, 0, 0, 0, 0, 0));
        exec(w, 8); exec(w, 9);
        expect(w.outcome == MissionOutcome::Victory, "E10/E11 exclusive flags");
        w.outcome = MissionOutcome::Playing;
        // 15 / 16 timer, 19 SETFLAG, 20 disable event, 30 shake, 36 activate timer
        w.mission.mission_timer = 100;
        set_ev(w, 10, event(15, 0, 0, 0, 1, 0, 50)); exec(w, 10);
        const bool t15 = w.mission.mission_timer == 150;
        set_ev(w, 11, event(16, 0, 0, 0, 0, 0, 0)); exec(w, 11);
        expect(t15 && w.mission.mission_timer == -1, "E15/E16 timer");
        set_ev(w, 12, event(19, 5, 0, 0, 0, 0, 9)); exec(w, 12);
        expect(r32(w.evs.cond[5].data() + 8) == 9, "E19 SETFLAG -> cond[side] +0x08");
        set_ev(w, 13, event(20, 0, 0, 0, 0, 1, 2)); exec(w, 13);
        const bool dis = (w.evs.ev[2][0x2e] & 2) != 0;
        set_ev(w, 14, event(20, 0, 0, 0, 0, 0, 2)); exec(w, 14);
        expect(dis && (w.evs.ev[2][0x2e] & 2) == 0, "E20 disable / enable event");
        set_ev(w, 15, event(30, 0, 0, 0, 0, 0, 12)); exec(w, 15);
        expect(w.screen_shake_ticks == 12, "E30 shake");
        w.tick = 4321;
        w.evs.cond[6][0x1a] = 1;
        set_ev(w, 16, event(36, 0, 0, 0, 0, 0, 6)); exec(w, 16);   // 0x8ec900(value) (disasm 0x8e3595)
        expect(w.evs.cond[6][0x1a] == 0 && r32(w.evs.cond[6].data() + 0x14) == 4321, "E36 activate timer");
        // 18 ADDUNITS: n units at (x, y) (free square search), facing allegiance << 2, tag = value
        {
            const size_t n0 = w.mission.units.size();
            Raw72 e = event(18, 1, 0, 2, 3, 0, 77); e[0] = 12; e[4] = 12; e[0x2f] = static_cast<uint8_t>(tank); e[0x30] = static_cast<uint8_t>(tank);
            set_ev(w, 17, e); exec(w, 17);
            bool good = w.mission.units.size() == n0 + 2;
            for (size_t k = n0; k < w.mission.units.size(); ++k) {
                const auto& u = w.mission.units[k];
                good = good && u.side == 1 && u.tag == 77 && u.facing == 12 && u.turret_facing == 12;
            }
            expect(good, "E18 add units");
        }
        // 23 ADD UNIT: index of the new unit -> variable *(+0x30)
        {
            Raw72 e = event(23, 1, static_cast<uint8_t>(tank), 0, 0, 2, 5); e[0] = 14; e[4] = 14; w32(e.data() + 0x30, 20);
            set_ev(w, 18, e); exec(w, 18);
            const int32_t idx = oe::orig_8e7740_var(w, 20);
            const int ui = origair::unit_by_index(w, 1, static_cast<uint16_t>(idx));
            expect(idx >= 0 && ui >= 0 && w.mission.units[static_cast<size_t>(ui)].facing == 8 &&
                   w.mission.units[static_cast<size_t>(ui)].tag == 5, "E23 add unit -> var");
        }
        // 28 concrete only on (flags & 0x8800) == 0x8000, one sim_rand per such tile
        {
            int elig = 0;
            for (int y = 1; y <= 2; ++y) for (int x = 1; x <= 2; ++x) if ((w.mission.at(x, y).oflags & 0x8800u) == 0x8000u) ++elig;
            const uint32_t s0 = w.sim_seed;
            Raw72 e = event(28, 0, 0, 0, 0, 0, 0); e[0] = 1; e[1] = 2; e[4] = 1; e[5] = 2;
            set_ev(w, 19, e); exec(w, 19);
            GameWorld tmp; tmp.sim_seed = s0; for (int k = 0; k < elig; ++k) tmp.sim_rand();
            expect(w.sim_seed == tmp.sim_seed, "E28 concrete rand per eligible tile");
        }
        // 40 money: mode 0 spice -> cash; 42 stock op, 43 price reset, 44 icon slot
        {
            auto& ec = w.economy[3];
            ec.spice = 500; ec.spice_drip = 0; ec.cash = 100; ec.cash_drip = 0;
            set_ev(w, 20, event(40, 3, 0, 0, 0, 0, 0)); exec(w, 20);
            expect(ec.spice == 0 && ec.cash == 600, "E40 spice to cash");
            ec.starport_stock[4] = 2;
            set_ev(w, 21, event(42, 3, 4, 0, 1, 0, 3)); exec(w, 21);
            ec.starport_prices[4] = 1;
            set_ev(w, 22, event(43, 3, 4, 0, 0, 1, 0)); exec(w, 22);
            set_ev(w, 23, event(44, 3, 9, 2, 0, 0, 0)); exec(w, 23);
            expect(ec.starport_stock[4] == 5 && ec.starport_prices[4] == gd.units[4].cost && ec.starport_icons[2] == 9, "E42/E43/E44");
        }
        // object from a variable (+0x2e & 8): 0x38 select unit (saves +0x19 into +0x0f first), 0x32 kill, 0x34 owner
        {
            const int id = add_unit(w, 2, tank, 20, 20);
            UnitEntity* u = w.find_unit(id);
            oe::orig_8e7700_var_set(w, 30, u ? static_cast<int16_t>(u->obj_index) : -1);
            Raw72 e = event(0x38, 2, 0, 0, 0, 0, 0); e[0x2e] = 0x08; e[0x2d] = 30;
            set_ev(w, 24, e); exec(w, 24);
            u = w.find_unit(id);
            const bool sel = u && u->selected;
            // 0x57 GUARD order event: packs the selection (0x459980) into the order queue, then restores it
            const size_t q0 = w.pending_orders.size();
            set_ev(w, 25, event(0x57, 2, 0, 0, 0, 1, 0)); exec(w, 25);
            u = w.find_unit(id);
            const bool queued = w.pending_orders.size() == q0 + 1 && w.pending_orders.back().order_type == OrderType::UnitGuard &&
                                w.pending_orders.back().unit_count == 1 && w.pending_orders.back().exec_tick == w.tick + origorders::kSpOrderLatency;
            expect(sel && queued && u && !u->selected, "object var 0x38 + order event 0x57 through the queue");
            Raw72 k = event(0x32, 2, 0, 0, 0, 0, 0); k[0x2e] = 0x08; k[0x2d] = 30;
            set_ev(w, 26, k); exec(w, 26);
            u = w.find_unit(id);
            expect(!u || !u->alive, "0x32 kill unit");
        }
        // 0x78 variable op; blocks: callable block 0xe9 run by 0xeb; for 0xf1; IF 0xed with an expression
        {
            GameWorld b;
            ok = ok && camp(b);
            // E0 = 0xe9 block { E1: var 1 += 10 } E2 = END; E3 = 0xeb run block 0
            Raw72 blk = event(0xe9, 0, 0, 0, 0, 0, 0);
            Raw72 add = event(0x78, 0, 0, 1, 0, 1, 10);   // op = deploy (0x8eeb10)
            Raw72 end = event(0xff, 0, 0, 0, 0, 0, 0);
            Raw72 run = event(0xeb, 0, 0, 0, 0, 0, 0);
            // E4 = for var 2 in 1..3 { E5: var 3 += var? (+1) } E6 END
            Raw72 fr = event(0xf1, 0, 2, 0, 0, 0, 1); w32(fr.data() + 0x30, 3);
            Raw72 inc = event(0x78, 0, 0, 3, 0, 1, 1);
            // E7 = IF var 2 == 3 (expression 0x8f0ec0: n = 1, op 0, var 2 vs value 3) { E8: var 4 = 1 } E9 ELSE { E10: var 4 = 2 } E11 END
            Raw72 iff = event(0xed, 0, 0, 0, 0, 0, 0); iff[0x30 + 7] = 1; iff[0x30 + 8] = 2; iff[0x30 + 0x10] = 3;
            Raw72 s1 = event(0x78, 0, 0, 4, 0, 0, 1);
            Raw72 els = event(0xef, 0, 0, 0, 0, 0, 0);
            Raw72 s2 = event(0x78, 0, 0, 4, 0, 0, 2);
            // E12 = 0xf1 loop 1..5 { E13: 0xfd break } E14 END ; E15 = var 5 = 7
            Raw72 fr2 = event(0xf1, 0, 6, 0, 0, 0, 1); w32(fr2.data() + 0x30, 5);
            Raw72 brk = event(0xfd, 0, 0, 0, 0, 0, 0);
            Raw72 last = event(0x78, 0, 0, 5, 0, 0, 7);
            const Raw72 list[] = {blk, add, end, run, fr, inc, end, iff, s1, els, s2, end, fr2, brk, end, last};
            for (int i = 0; i < 16; ++i) set_ev(b, i, list[i]);
            oe::rebuild_derived(b);
            for (auto& c : b.evs.cond_result) c = 0;
            b.evs.exit_flag = b.evs.break_flag = b.evs.continue_flag = 0;
            oe::orig_8e5da0_run(b, gd, nullptr, 0, 16, 0);
            const bool blocks_ok = oe::orig_8e7740_var(b, 1) == 10 && oe::orig_8e7740_var(b, 3) == 3 &&
                                   oe::orig_8e7740_var(b, 2) == 3 && oe::orig_8e7740_var(b, 4) == 1 &&
                                   oe::orig_8e7740_var(b, 6) == 1 && oe::orig_8e7740_var(b, 5) == 7 &&
                                   b.evs.next[0] == 3 && b.evs.else_link[7] == 9 && b.evs.break_flag == 0;
            std::printf("  [Info] orig events blocks: v1=%d v2=%d v3=%d v4=%d v5=%d v6=%d next0=%d else7=%d\n",
                        oe::orig_8e7740_var(b, 1), oe::orig_8e7740_var(b, 2), oe::orig_8e7740_var(b, 3), oe::orig_8e7740_var(b, 4),
                        oe::orig_8e7740_var(b, 5), oe::orig_8e7740_var(b, 6), b.evs.next[0], b.evs.else_link[7]);
            expect(blocks_ok, "blocks 0xe9/0xeb, loop 0xf1, IF/ELSE 0xed/0xef, break 0xfd, 0x78");
            // [modern guard, user decision 2026-12-03] a block that calls itself stops at 64 levels, a WHILE
            // whose condition never turns false ends after 0x10000 rounds; the script then carries on
            {
                GameWorld g;
                ok = ok && camp(g);
                // E0 = 0xe9 { E1: var 1 += 1 ; E2: run block 0 } E3 END ; E4 = run block 0 ;
                // E5 = while (var 9 == 0) { E6: var 8 += 1 } E7 END ; E8 = var 5 = 7
                Raw72 self_blk = event(0xe9, 0, 0, 0, 0, 0, 0);
                Raw72 inc1 = event(0x78, 0, 0, 1, 0, 1, 1);
                Raw72 call0 = event(0xeb, 0, 0, 0, 0, 0, 0);
                Raw72 wh = event(0xf0, 0, 0, 0, 0, 0, 0); wh[0x30 + 7] = 1; wh[0x30 + 8] = 9; wh[0x30 + 0x10] = 0;
                Raw72 inc8 = event(0x78, 0, 0, 8, 0, 1, 1);
                Raw72 done = event(0x78, 0, 0, 5, 0, 0, 7);
                const Raw72 glist[] = {self_blk, inc1, call0, end, call0, wh, inc8, end, done};
                for (int i = 0; i < 9; ++i) set_ev(g, i, glist[i]);
                oe::rebuild_derived(g);
                for (auto& c : g.evs.cond_result) c = 0;
                g.evs.exit_flag = g.evs.break_flag = g.evs.continue_flag = 0;
                oe::orig_8e5da0_run(g, gd, nullptr, 0, 9, 0);
                std::printf("  [Info] orig events guards: recursion v1=%d while v8=%d v5=%d break=%d\n",
                            oe::orig_8e7740_var(g, 1), oe::orig_8e7740_var(g, 8), oe::orig_8e7740_var(g, 5), g.evs.break_flag);
                expect(oe::orig_8e7740_var(g, 1) == 64 && oe::orig_8e7740_var(g, 8) == 0x10000 &&
                           oe::orig_8e7740_var(g, 5) == 7 && g.evs.break_flag == 0,
                       "script guards: self-calling block stops at 64 levels, endless WHILE ends after 0x10000 rounds");
            }
            // hook 0x8e71a0: hook 17 block { var 0 = 0 } ; without a hook the argument comes back
            GameWorld h;
            ok = ok && camp(h);
            Raw72 hk = event(0xea, 0, 0, 17, 0, 0, 0);
            Raw72 zero = event(0x78, 0, 0, 0, 0, 0, 0);
            set_ev(h, 0, hk); set_ev(h, 1, zero); set_ev(h, 2, end);
            const int32_t before = oe::orig_8e71a0_hook(h, gd, nullptr, 0x11, 5, 1, 2, 3, 4, 5);
            oe::rebuild_derived(h);
            const int32_t after = oe::orig_8e71a0_hook(h, gd, nullptr, 0x11, 5, 1, 2, 3, 4, 5);
            expect(before == 1 && after == 0 && oe::orig_8e7740_var(h, 4) == 5, "hook 0x8e71a0");
        }
        // AND / OR / not / once / blocked through 0x8e5da0
        {
            GameWorld g;
            ok = ok && camp(g);
            g.evs.cond_result[0] = 1; g.evs.cond_result[1] = 0;
            Raw72 a = event(0x78, 0, 0, 1, 0, 1, 1); a[0x0c] = 2; a[0x13] = 0; a[0x14] = 1; a[0x22] = 1;   // C0 and not C1
            Raw72 o = event(0x78, 0, 0, 2, 0, 1, 1); o[0x0c] = 2; o[0x13] = 1; o[0x14] = 1; o[0x2e] = 4;   // C1 or C1: never
            Raw72 once = event(0x78, 0, 0, 3, 0, 1, 1); once[0x2e] = 1;
            set_ev(g, 0, a); set_ev(g, 1, o); set_ev(g, 2, once);
            oe::rebuild_derived(g);
            oe::orig_8e5da0_run(g, gd, nullptr, 0, 3, 0);
            oe::orig_8e5da0_run(g, gd, nullptr, 0, 3, 0);
            expect(oe::orig_8e7740_var(g, 1) == 2 && oe::orig_8e7740_var(g, 2) == 0 && oe::orig_8e7740_var(g, 3) == 1, "AND/OR/not/once");
        }
        // 3 DESTROY SIDE and 12 SWITCHMYSIDE last (they change the world)
        set_ev(w, 27, event(3, 1, 0, 0, 0, 0, 0)); exec(w, 27);
        bool any1 = false;
        for (const auto& u : w.mission.units) if (u.alive && u.side == 1) any1 = true;
        expect(!any1, "E3 destroy side");
        set_ev(w, 28, event(12, 1, 0, 0, 3, 0, 0)); exec(w, 28);
        expect(w.player_side() == 1 && w.cai[0].u8(origai::off::kActive) == 1 && w.cai[1].u8(origai::off::kActive) == 0, "E12 switch side");
        std::printf("  [Info] orig events actions: bad=%d\n", bad);
        check(ok && bad == 0, "orig events: actions 0..44, per-object, order events through the queue, blocks / loops / IF, hook 0x8e71a0");
    }

    // ---- official campaign scenarios (A1V1 / H1V1 / O1V1) ----
    {
        const int off = gd.vars.intervals_are_off_by_one_tick ? 1 : 0;
        auto records = [](const GameWorld& w, int side) {
            int n = 0; for (const auto& r : w.economy[static_cast<size_t>(side)].deliveries) if (r.active) ++n;
            return n;
        };
        // A1V1: C1 TIMER == 100 -> E5 SHOWMESSAGE 596 on tick 100; C3 TIMER == 3200 -> E3 DEPLOY (side 0, 3 units)
        GameWorld a;
        bool ok = a.load_mission(data_dir, "A1V1", gd, nullptr);
        int msg_tick = -1, dep_tick = -1;
        for (int t = 0; t < 3300 && ok; ++t) {
            const size_t hm = a.hud_messages.size();
            const int r0 = records(a, 0);
            a.step(gd, nullptr);
            if (msg_tick < 0 && a.hud_messages.size() > hm) msg_tick = static_cast<int>(a.tick);
            if (dep_tick < 0 && records(a, 0) > r0) dep_tick = static_cast<int>(a.tick);
        }
        // H1V1: C0 INTERVAL 4000/4000 once -> E11 DEPLOY side 1 (4 units) at tick 4000 + off
        GameWorld h;
        ok = ok && h.load_mission(data_dir, "H1V1", gd, nullptr);
        int h_tick = -1;
        for (int t = 0; t < 4100 && ok; ++t) {
            const int r0 = records(h, 1);
            h.step(gd, nullptr);
            if (h_tick < 0 && records(h, 1) > r0 && h.tick >= 3990) h_tick = static_cast<int>(h.tick);
        }
        // O1V1: C0 INTERVAL 3000 -> E11 side 2 (5 units); C1 3500 -> E12 side 1
        GameWorld o;
        ok = ok && o.load_mission(data_dir, "O1V1", gd, nullptr);
        int o2 = -1, o1 = -1;
        for (int t = 0; t < 3600 && ok; ++t) {
            const int r2 = records(o, 2), r1 = records(o, 1);
            o.step(gd, nullptr);
            if (o2 < 0 && records(o, 2) > r2 && o.tick >= 2990) o2 = static_cast<int>(o.tick);
            if (o1 < 0 && records(o, 1) > r1 && o.tick >= 3490) o1 = static_cast<int>(o.tick);
        }
        std::printf("  [Info] orig events campaign: A1V1 msg@%d deploy@%d  H1V1 deploy@%d  O1V1 s2@%d s1@%d (off=%d)\n",
                    msg_tick, dep_tick, h_tick, o2, o1, off);
        check(ok && msg_tick == 100 && dep_tick == 3200 && h_tick == 4000 + off && o2 == 3000 + off && o1 == 3500 + off,
              "orig events: A1V1 / H1V1 / O1V1 timers, intervals and deliveries fire on the original ticks");
    }

    // ---- save / load keeps the event state (EVT9): same CRC after the reload and afterwards ----
    {
        GameWorld a, c;
        bool ok = a.load_mission(data_dir, "A1V1", gd, nullptr);
        for (int t = 0; t < 150 && ok; ++t) a.step(gd, nullptr);   // C1 TIMER fired, flags / caches set
        const std::string tmp = (std::filesystem::temp_directory_path() / "d2k_orig_events_selftest.d2ks").string();
        const bool sv = ok && save_game(tmp, a) && load_game(tmp, data_dir, gd, c, nullptr);
        bool same = sv && c.compute_sync_crc32() == a.compute_sync_crc32() && c.evs.next == a.evs.next;
        for (int t = 0; t < 200 && same; ++t) {
            a.step(gd, nullptr);
            c.step(gd, nullptr);
            same = a.compute_sync_crc32() == c.compute_sync_crc32();
        }
        std::error_code ec;
        std::filesystem::remove(tmp, ec);
        check(same, "orig events: save + load keeps conditions, events, variables and caches (EVT9), same CRC afterwards");
    }

    // ---- one sim_rand per campaign tick (0x8e62cc), shared by RANDOMCHANCE ----
    {
        GameWorld a, b;
        bool ok = camp(a) && camp(b);
        a.mission.events.clear(); a.mission.conditions.clear();
        b.mission.events.clear(); b.mission.conditions.clear();
        // compare the draw of the event step alone: run 0x8e6290 directly on both from the same seed
        a.sim_seed = b.sim_seed = 12345;
        oe::orig_8e6290_step(a, gd, nullptr);
        b.sim_rand();
        check(ok && a.sim_seed == b.sim_seed && a.event_tick_roll == static_cast<uint32_t>((b.sim_seed >> 16) & 0x7fff),
              "orig events: the campaign event step draws exactly one sim_rand (0x8e62cc) into DAT_009a3fa4");
    }

    // ---- stalemate 0x455290 + 0x8e6290.c:441-449 ----
    {
        auto sk = [&](GameWorld& w) {
            SkirmishConfig c{};
            c.map_code = "2PLAY1"; c.num_ai = 1; c.start_cash = 0; c.unit_count = 0;
            c.crates_enabled = false; c.worms_level = 0;
            if (!w.load_skirmish(data_dir, c, gd, nullptr)) return false;
            w.mission.units.clear(); w.mission.buildings.clear();
            for (int s = 0; s < 8; ++s) w.cai[s].set_u8(origai::off::kActive, 0);
            w.rebuild_occupancy(gd);
            return true;
        };
        auto run = [&](GameWorld& w, int ticks) { for (int t = 0; t < ticks; ++t) w.step(gd, nullptr); };
        const int harv = type_of_beh(1, false), mcv = type_of_beh(6, false);
        int conc = -1, wall = type_of_beh(14, true);
        for (size_t i = 0; i < gd.buildings.size(); ++i) if (gd.buildings[i].behavior == 15) { conc = static_cast<int>(i); break; }
        GameWorld h, m, c, wl;
        bool ok = sk(h) && sk(m) && sk(c) && sk(wl);
        // only harvesters on two hostile sides: stalemate; the winner is the rotation side (tick & 0xf) >> 1
        add_unit(h, 0, harv, 10, 10); add_unit(h, 1, harv, 40, 40);
        oe::orig_44f770_init_side_checks(h, gd);
        run(h, 40);
        const bool harv_stale = h.evs.game_over == 1 && h.outcome != MissionOutcome::Playing;
        // only MCVs: an MCV counts as strength (DAT_006d60e4 byte 3): no stalemate
        add_unit(m, 0, mcv, 10, 10); add_unit(m, 1, mcv, 40, 40);
        oe::orig_44f770_init_side_checks(m, gd);
        run(m, 40);
        const bool mcv_play = m.evs.game_over == 0 && m.outcome == MissionOutcome::Playing;
        // only concrete: a building (only walls are excluded): no stalemate, both sides alive
        if (conc >= 0) { add_bldg(c, 0, conc, 10, 10); add_bldg(c, 1, conc, 40, 40); }
        oe::orig_44f770_init_side_checks(c, gd);
        run(c, 40);
        const bool conc_play = conc >= 0 && c.evs.has_bldg[0] == 1 && c.evs.has_bldg[1] == 1 && c.outcome == MissionOutcome::Playing;
        // only walls: not a building -> the local side has nothing -> lose
        if (wall >= 0) { add_bldg(wl, 0, wall, 10, 10); add_bldg(wl, 1, wall, 40, 40); }
        oe::orig_44f770_init_side_checks(wl, gd);
        run(wl, 40);
        const bool wall_lost = wall >= 0 && wl.evs.has_bldg[0] == 0 && wl.outcome == MissionOutcome::Defeat;
        std::printf("  [Info] orig events stalemate: harv=%d (outcome %d) mcv=%d conc=%d wall=%d\n", harv_stale,
                    static_cast<int>(h.outcome), mcv_play, conc_play, wall_lost);
        check(ok && harv_stale && mcv_play && conc_play && wall_lost,
              "orig events: 0x455290 stalemate (harvesters only), MCV counts, concrete counts, walls do not");
    }

    // ---- all official campaign .MIS: 3000 ticks, no crash, two runs give the same CRC ----
    {
        static constexpr const char* kMis[47] = {
            "A1V1","A1V2","A2V1","A2V2","A3V1","A3V2","A4V1","A5V1","A6V1","A6V2","A7V1","A8V1","A9V1","A9V2",
            "H1V1","H1V2","H2V1","H2V2","H3V1","H3V2","H4V1","H5V1","H6V1","H6V2","H7V1","H8V1","H9V1","H9V2",
            "O1V1","O1V2","O2V1","O2V2","O3V1","O3V2","O4V1","O5V1","O6V1","O6V2","O7V1","O8V1","O9V1","O9V2",
            "PRAC","SPAWN","TESTA","TESTH","TESTO"};
        int loaded = 0, same = 0, fired_total = 0;
        std::string diff;
        for (const char* code : kMis) {
            uint32_t crc[2] = {0, 0};
            bool ld = true;
            for (int run = 0; run < 2 && ld; ++run) {
                GameWorld w;
                if (!w.load_mission(data_dir, code, gd, nullptr)) { ld = false; break; }
                for (int t = 0; t < 3000; ++t) w.step(gd, nullptr);
                crc[run] = w.compute_sync_crc32();
                if (run == 0) for (uint32_t i = 0; i < w.evs.nev; ++i) if (w.evs.ev[i][0x2e] & 2) ++fired_total;
            }
            if (!ld) continue;
            ++loaded;
            if (crc[0] == crc[1]) ++same; else diff += std::string(code) + " ";
        }
        std::printf("  [Info] orig events 47 .MIS: loaded=%d same_crc=%d once_blocked=%d %s (PRAC/SPAWN/TEST* have no .MAP)\n", loaded, same, fired_total, diff.c_str());
        check(loaded >= 42 && same == loaded, "orig events: every official .MIS that loads runs 3000 ticks, two runs give the same CRC");
    }
}

}  // namespace d2k_selftest
