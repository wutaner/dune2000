#include "selftest/test_common.h"

namespace d2k_selftest {

// ---- Self-tests for the ported combat / death / cloak / turret code (src/game/orig_combat.*, roadmap 6a) ----
void run_orig_combat_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd) {
    using namespace d2k::origcombat;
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
        for (auto& ai : w.mission.ai_sides) ai.ai_active = false;  // no AI orders in these tests
        w.side_is_human.fill(true);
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
    auto rand_calls = [](uint32_t from, uint32_t to) {
        int n = 0;
        while (from != to && n < 100000) { from = from * 0x343FDu + 0x269EC3u; ++n; }
        return n;
    };

    // 1. Splash damage: integer emulation == x87 formula (PC53, round to nearest: __setdefaultprecision
    //    0x4b5af0), exhaustively over every weapon x armour of the game data and a generic sweep.
    {
        auto ref = [](uint32_t base, uint32_t R, uint32_t d2) {
            volatile double s = std::sqrt(static_cast<double>(d2));   // fild; fiadd; fsqrt
            volatile double t = static_cast<double>(R) - s;          // fsub
            volatile double q = t / static_cast<double>(R);           // fdiv
            volatile double v = q * static_cast<double>(base);        // fmulp
            return static_cast<int32_t>(v);                           // __ftol (truncate)
        };
        auto old_q12 = [](uint32_t base, uint32_t R, uint32_t d2) {
            const int64_t Rq = static_cast<int64_t>(R) << 12;
            const int64_t dq = static_cast<int64_t>(d2k::isqrt64(static_cast<uint64_t>(d2) << 24));
            return static_cast<int32_t>((static_cast<int64_t>(base) * (Rq - dq)) / Rq);
        };
        long data_cases = 0, data_bad = 0, sweep_cases = 0, sweep_bad = 0, old_diff = 0;
        for (size_t wi = 0; wi < gd.weapons.size(); ++wi) {
            const auto& wt = gd.weapons[wi];
            if (wt.warhead_type >= gd.num_warheads) continue;
            const uint32_t R = gd.warheads[wt.warhead_type].radius;
            for (int arm = 0; arm < 12; ++arm) {
                const uint32_t base = (static_cast<uint32_t>(gd.warheads[wt.warhead_type].dmg_mult[arm]) *
                                       static_cast<uint32_t>(wt.damage)) / 100u;
                for (uint32_t dx = 0; dx < R; ++dx) {
                    for (uint32_t dy = 0; dy < R; ++dy) {
                        const uint32_t d2 = dx * dx + dy * dy;
                        if (d2 >= R * R) continue;
                        ++data_cases;
                        const int32_t a = orig_splash_damage(base, R, d2);
                        if (a != ref(base, R, d2)) ++data_bad;
                        if (a != old_q12(base, R, d2)) ++old_diff;
                    }
                }
            }
        }
        for (uint32_t R = 1; R <= 96; ++R) {
            for (uint32_t base = 0; base <= 6000; base += (base < 300 ? 1 : 37)) {
                for (uint32_t dx = 0; dx < R; dx += 1 + R / 24) {
                    for (uint32_t dy = dx; dy < R; ++dy) {
                        const uint32_t d2 = dx * dx + dy * dy;
                        if (d2 >= R * R) continue;
                        ++sweep_cases;
                        if (orig_splash_damage(base, R, d2) != ref(base, R, d2)) ++sweep_bad;
                    }
                }
            }
        }
        std::printf("  [Info] orig splash: data %ld cases %ld bad (old Q12 differed in %ld), sweep %ld cases %ld bad\n",
                    data_cases, data_bad, old_diff, sweep_cases, sweep_bad);
        check(data_cases > 0 && data_bad == 0 && sweep_bad == 0,
              "orig splash 0x49d2e0: integer trunc(base*((R-sqrt(d2))/R)) bit-identical to the x87 PC53 formula (exhaustive)");
    }

    // 2. Range: from the blockFrom square centre to the target square centre, d^2 <= range^2, no margin
    //    (0x497270 / 0x4970f0). Combat Tank W4 range 128: 4 squares away hits, (4,1) does not.
    {
        d2k::GameWorld w;
        flat_world(w);
        auto* t = w.spawn_unit(0, 9, 20, 20, gd);
        if (t) { t->bf_x = t->bt_x = 20; t->bf_y = t->bt_y = 20; }
        const bool r_eq = t && orig_497270_can_unit_attack_tile(gd, *t, 24, 20, false);
        const bool r_out = t && !orig_497270_can_unit_attack_tile(gd, *t, 24, 21, false);
        const bool px_eq = orig_4970f0_in_range(16, 16, 16 + 128, 16, 128) && !orig_4970f0_in_range(16, 16, 16 + 129, 16, 128);
        // in the world: an enemy (unarmed MCV) exactly 128 px away is shot by the idle tank, one 1 square further is not
        d2k::GameWorld w2;
        flat_world(w2);
        add_b(w2, 0, 0, 2, 2);
        add_b(w2, 1, 1, 54, 54);
        const int sid = [&] { auto* p = w2.spawn_unit(0, 9, 20, 20, gd); return p ? p->id : 0; }();
        const int fid = [&] { auto* p = w2.spawn_unit(1, 12, 24, 21, gd); return p ? p->id : 0; }();
        bool fired_out = false;
        for (int k = 0; k < 40; ++k) {
            w2.step(gd, nullptr);
            if (const auto* s2 = w2.find_unit(sid); s2 && (s2->uflags & 2u) != 0) fired_out = true;
        }
        const int nid = [&] { auto* p = w2.spawn_unit(1, 12, 24, 20, gd); return p ? p->id : 0; }();
        bool fired_eq = false;
        for (int k = 0; k < 40; ++k) {
            w2.step(gd, nullptr);
            if (const auto* s2 = w2.find_unit(sid); s2 && (s2->uflags & 2u) != 0) fired_eq = true;
        }
        const auto* s2 = w2.find_unit(sid);
        std::printf("  [Info] orig range: eq=%d out=%d px=%d world_out=%d world_eq=%d tgt=%d (near=%d far=%d)\n", r_eq, r_out, px_eq,
                    fired_out, fired_eq, s2 ? s2->target_entity_id : -1, nid, fid);
        check(r_eq && r_out && px_eq && !fired_out && fired_eq && s2 && s2->target_entity_id == nid,
              "orig range 0x497270: square-centre distance == range fires, one square further does not (no +2/+4/+8, no 64px floor)");
    }

    // 3. Target lock: an idle tank keeps its target while it stays valid and in range (0x496480.c:39-60); a
    //    closer enemy arriving later is ignored. Idle scans happen only on (index & 7) == (tick & 7).
    {
        d2k::GameWorld w;
        flat_world(w);
        add_b(w, 0, 0, 2, 2);
        add_b(w, 1, 1, 54, 54);
        const int sid = [&] { auto* p = w.spawn_unit(0, 9, 20, 20, gd); return p ? p->id : 0; }();
        const int aid = [&] { auto* p = w.spawn_unit(1, 12, 23, 20, gd); return p ? p->id : 0; }();   // unarmed MCVs: no return fire
        bool first_shot_on_phase = false, saw_first = false;
        for (int k = 0; k < 70; ++k) {   // a new unit's +0x1c starts at the rate of fire (0x45593e.c:50)
            w.step(gd, nullptr);
            const auto* su = w.find_unit(sid);
            if (su && !saw_first && (su->uflags & 2u) != 0) {
                saw_first = true;
                first_shot_on_phase = ((su->obj_index & 7u) == (w.tick & 7u));
            }
        }
        const int bid = [&] { auto* p = w.spawn_unit(1, 12, 21, 20, gd); return p ? p->id : 0; }();
        bool kept = true;
        int ticks_a_alive = 0;
        for (int k = 0; k < 150; ++k) {
            w.step(gd, nullptr);
            const auto* su = w.find_unit(sid);
            const auto* au = w.find_unit(aid);
            if (!su) { kept = false; break; }
            if (au) {
                ++ticks_a_alive;
                if (su->target_entity_id != aid) kept = false;
            }
        }
        std::printf("  [Info] orig target lock: first_on_phase=%d kept=%d a_alive_ticks=%d closer=%d\n", first_shot_on_phase, kept,
                    ticks_a_alive, bid);
        check(saw_first && first_shot_on_phase && kept && ticks_a_alive > 20,
              "orig target lock 0x496480: idle tank keeps its target when a closer enemy appears; first scan on (index&7)==(tick&7)");
    }

    // 4. Cloak: +0x08 & 4 is persistent, every flip locks +0x31 for 22 ticks (0x49f580 / 0x49f5c0), an enemy
    //    infantry next to it uncloaks it only when the lock ends (0x49f610.c:27-46); hp < template_hp / 3
    //    (integer) uncloaks (.c:49-54).
    {
        d2k::GameWorld w;
        flat_world(w);
        add_b(w, 0, 0, 2, 2);
        add_b(w, 1, 1, 54, 54);
        const int fid = [&] { auto* p = w.spawn_unit(0, 21, 30, 30, gd); return p ? p->id : 0; }();
        int t_cloak = -1;
        for (int k = 0; k < 5 && t_cloak < 0; ++k) {
            w.step(gd, nullptr);
            if (const auto* f = w.find_unit(fid); f && (f->uflags & 4u) != 0) t_cloak = static_cast<int>(w.tick);
        }
        auto* inf = w.spawn_unit(1, 2, 31, 30, gd);  // enemy Engineer (unarmed) on the next square
        (void)inf;
        int t_uncloak = -1;
        bool lock_ok = true;
        for (int k = 0; k < 40 && t_uncloak < 0; ++k) {
            w.step(gd, nullptr);
            const auto* f = w.find_unit(fid);
            if (!f) break;
            if ((f->uflags & 4u) == 0) t_uncloak = static_cast<int>(w.tick);
            else if (f->stealth_fade_step == 0) lock_ok = false;
        }
        const int lock = (t_cloak >= 0 && t_uncloak >= 0) ? t_uncloak - t_cloak : -1;
        // hp threshold: template hp / 3 (unsigned division) keeps the cloak, one less uncloaks
        d2k::GameWorld w2;
        flat_world(w2);
        const int f2id = [&] { auto* p = w2.spawn_unit(0, 21, 30, 30, gd); return p ? p->id : 0; }();
        const int f3id = [&] { auto* p = w2.spawn_unit(0, 21, 40, 40, gd); return p ? p->id : 0; }();
        const int third = static_cast<int>(static_cast<uint32_t>(gd.units[21].max_hp) / 3u);
        for (int k = 0; k < 3; ++k) w2.step(gd, nullptr);
        if (auto* p = w2.find_unit(f2id)) p->hp = third;
        if (auto* p = w2.find_unit(f3id)) p->hp = third - 1;
        for (int k = 0; k < 30; ++k) w2.step(gd, nullptr);
        const auto* g2 = w2.find_unit(f2id);
        const auto* g3 = w2.find_unit(f3id);
        const bool hp_ok = g2 && g3 && (g2->uflags & 4u) != 0 && (g3->uflags & 4u) == 0;
        std::printf("  [Info] orig cloak: cloak_t=%d uncloak_t=%d lock=%d lock_ok=%d hp_third=%d ok=%d\n", t_cloak, t_uncloak, lock,
                    lock_ok ? 1 : 0, third, hp_ok ? 1 : 0);
        check(t_cloak > 0 && lock == 22 && lock_ok && hp_ok,
              "orig cloak 0x49f610: persistent flag, 22-tick flip lock, allied-or-not infantry detector, hp < tmpl/3 uncloak");
    }

    // 5. KillUnit 0x49cde0: infantry 2 sim_rand (death animation + S_MANDYING), crushed infantry 1, vehicle 0;
    //    state 0x11 keeps the object index and the tile marks for 10 (vehicle) updates, then frees them; a
    //    Saboteur's death weapon (0x6d60f0) goes off whoever killed it.
    {
        d2k::GameWorld w;
        flat_world(w);
        add_b(w, 0, 0, 2, 2);
        add_b(w, 1, 1, 54, 54);
        const int i1id = [&] { auto* p = w.spawn_unit(1, 0, 20, 20, gd); return p ? p->id : 0; }();
        const int i2id = [&] { auto* p = w.spawn_unit(1, 0, 22, 20, gd); return p ? p->id : 0; }();
        const int v1id = [&] { auto* p = w.spawn_unit(1, 12, 24, 20, gd); return p ? p->id : 0; }();
        w.step(gd, nullptr);
        int r_inf = -1, r_crush = -1, r_veh = -1;
        if (auto* u = w.find_unit(i1id)) { const uint32_t s0 = w.sim_seed; w.kill_unit(*u, 0, 0, false, gd, nullptr); r_inf = rand_calls(s0, w.sim_seed); }
        if (auto* u = w.find_unit(i2id)) {   // 0x49f8f0.c:26-27: action 0xd, then KillUnit
            const uint32_t s0 = w.sim_seed;
            d2k::origstates::orig_494050_set_action(*u, gd, 0xd);
            w.kill_unit(*u, 0, 0, true, gd, nullptr);
            r_crush = rand_calls(s0, w.sim_seed);
        }
        uint16_t vidx = 0xFFFF;
        uint8_t vx = 0, vy = 0;
        if (auto* u = w.find_unit(v1id)) {
            vidx = u->obj_index; vx = u->bf_x; vy = u->bf_y;
            const uint32_t s0 = w.sim_seed; w.kill_unit(*u, 0, 0, false, gd, nullptr); r_veh = rand_calls(s0, w.sim_seed);
        }
        auto find_any = [&](int id) -> const d2k::UnitEntity* {
            for (const auto& u : w.mission.units) if (u.id == id) return &u;
            return nullptr;
        };
        bool kept_10 = true;
        for (int k = 0; k < 10; ++k) {
            w.step(gd, nullptr);
            const auto* d = find_any(v1id);
            if (!d || d->obj_index != vidx || (w.mission.at(vx, vy).oflags & 8u) == 0) kept_10 = false;
        }
        w.step(gd, nullptr);
        const auto* gone = find_any(v1id);
        const bool freed_11 = (gone == nullptr || (!is_dying(*gone) && gone->obj_index == 0xFFFFu)) &&
                              (w.mission.at(vx, vy).oflags & 8u) == 0;
        // Saboteur death weapon without a killer side
        d2k::GameWorld w3;
        flat_world(w3);
        add_b(w3, 0, 0, 2, 2);
        add_b(w3, 1, 1, 54, 54);
        const int sabid = [&] { auto* p = w3.spawn_unit(1, 23, 20, 20, gd); return p ? p->id : 0; }();
        const int vicid = [&] { auto* p = w3.spawn_unit(0, 9, 21, 20, gd); return p ? p->id : 0; }();
        w3.step(gd, nullptr);
        const int vic_hp0 = w3.find_unit(vicid) ? w3.find_unit(vicid)->hp : 0;
        if (auto* u = w3.find_unit(sabid)) {
            u->x_fp = (21 * 32 + 2) << 16;  // 14 px from the tank: inside W28's 32 px warhead radius
            w3.kill_unit(*u, 0xFF, -1, false, gd, nullptr);
        }
        const bool sab_blast = w3.find_unit(vicid) && w3.find_unit(vicid)->hp < vic_hp0;
        std::printf("  [Info] orig KillUnit: rand inf=%d crush=%d veh=%d kept10=%d freed11=%d sab_blast=%d\n", r_inf, r_crush, r_veh,
                    kept_10, freed_11, sab_blast);
        check(r_inf == 2 && r_crush == 1 && r_veh == 0 && kept_10 && freed_11 && sab_blast,
              "orig KillUnit 0x49cde0 + state 0x11: sim_rand 2/1/0, index and tile kept for the countdown, killer-independent death weapon");
    }

    // 6. Defensive turret 0x496790: keeps its target, scans only on its phase, does not turn while reloading.
    {
        d2k::GameWorld w;
        flat_world(w);
        add_b(w, 0, 0, 2, 2);
        add_b(w, 1, 1, 54, 54);
        const int tur = add_b(w, 0, 23, 20, 20);   // Medium gun turret (W8, range 160, no power needed)
        const int aid = [&] { auto* p = w.spawn_unit(1, 12, 24, 20, gd); return p ? p->id : 0; }();
        bool shot = false;
        for (int k = 0; k < 40; ++k) {
            w.step(gd, nullptr);
            if (const auto* b = w.find_building(tur); b && b->manual_target_id == aid) shot = true;
        }
        auto* c = w.spawn_unit(1, 12, 21, 21, gd);
        (void)c;
        bool kept = true, no_turn_reload = true;
        uint8_t last_face = 0;
        for (int k = 0; k < 120; ++k) {
            const auto* b0 = w.find_building(tur);
            const int cd0 = b0 ? b0->fire_cooldown : 0;
            last_face = b0 ? b0->turret_facing : 0;
            w.step(gd, nullptr);
            const auto* b = w.find_building(tur);
            if (!b) { kept = false; break; }
            if (w.find_unit(aid) && b->manual_target_id != aid) kept = false;
            if (cd0 > 1 && b->turret_facing != last_face) no_turn_reload = false;
        }
        std::printf("  [Info] orig turret: shot=%d kept=%d no_turn_reload=%d\n", shot, kept, no_turn_reload);
        check(shot && kept && no_turn_reload, "orig turret 0x496790: target kept while valid, no turning while reloading (+0x37)");
    }
}

}  // namespace d2k_selftest
