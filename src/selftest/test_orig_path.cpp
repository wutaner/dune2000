#include "selftest/test_common.h"

namespace d2k_selftest {

struct OrigTestMap final : d2k::origpath::OrigPathMap {
    int w = 0, h = 0;
    std::vector<uint32_t> f;
    uint8_t rel[8][8] = {};
    int8_t cls = 0;
    uint8_t crush = 0, inf = 0, beh = 0;
    int8_t weapon = 0;
    int32_t state = 2;
    bool moving = false;
    OrigTestMap(int W, int H, uint32_t fill) : w(W), h(H), f(static_cast<size_t>(W) * H, fill) {}
    void set(int x, int y, uint32_t v) { f[static_cast<size_t>(y) * w + x] = v; }
    int map_width() const override { return w; }
    int map_height() const override { return h; }
    uint32_t tile_flags(int x, int y) const override { return f[static_cast<size_t>(y) * w + x]; }
    uint8_t side_relation(uint8_t a, uint8_t b) const override { return rel[a & 7][b & 7]; }
    int8_t tmpl_terrain_class(int) const override { return cls; }
    uint8_t tmpl_crushes(int) const override { return crush; }
    uint8_t tmpl_is_infantry(int) const override { return inf; }
    uint8_t tmpl_behavior(int) const override { return beh; }
    int8_t tmpl_primary_weapon(int) const override { return weapon; }
    int32_t unit_state(int) const override { return state; }
    uint8_t unit_block_from_x(int) const override { return 0; }
    uint8_t unit_block_from_y(int) const override { return 0; }
    int16_t unit_target_index(int) const override { return -1; }
    int8_t unit_target_side(int) const override { return -1; }
    int16_t unit_repair_pad_index(int) const override { return -1; }
    int16_t unit_object_index(int) const override { return 0; }
    bool building_covers(uint8_t, int16_t, uint8_t, uint8_t) const override { return false; }
    bool target_unit_on(uint8_t, int16_t, int8_t, int8_t) const override { return false; }
    bool tile_unit_is_moving(int, int) const override { return moving; }
};

bool orig_path_eq(const d2k::origpath::OrigPt* p, uint32_t n, std::initializer_list<std::pair<int, int>> want) {
    if (n != want.size()) return false;
    uint32_t i = 0;
    for (const auto& w : want) {
        if (p[i].x != w.first || p[i].y != w.second) return false;
        ++i;
    }
    return true;
}

bool orig_route_steps_eq(const d2k::origpath::OrigUnitRoute& r, std::initializer_list<std::pair<int, int>> want) {
    // want = steps in walking order (slot count-1 first: 0x4936a0.c:71 reads +0x5b + count)
    if (r.step_count != want.size()) return false;
    int i = r.step_count - 1;
    for (const auto& w : want) {
        if (r.step_x[i] != w.first || r.step_y[i] != w.second) return false;
        --i;
    }
    return true;
}

// ---- AI vs AI bench (roadmap 8a): two AI sides on a multiplayer map, economy metrics and the sync CRC ----

void run_orig_path_self_tests(const CheckFn& check, const d2k::GameData& gd) {
    using namespace d2k::origpath;
    static OrigPathScratch s;  // ~16 KB, like the original .bss buffers
    constexpr uint32_t P = 0x2000u;  // vehicle-passable terrain bit (class 0)

    // ---- 0x8d9e20 single-square rules (each expectation is one branch of 0x8d9e20.c) ----
    {
        OrigTestMap m(4, 1, P);
        m.rel[0][1] = 1;
        m.rel[1][0] = 1;
        bool ok = orig_8d9e20_can_unit_use_square(m, 0, 0, 0, 0, 0)        // :146-161 empty -> 1
                  && !orig_8d9e20_can_unit_use_square(m, -1, 0, 0, 0, 0)   // :46-47 bounds
                  && !orig_8d9e20_can_unit_use_square(m, 4, 0, 0, 0, 0);
        m.set(1, 0, P | 0x8u);  // own vehicle on tile, side 0
        ok = ok && !orig_8d9e20_can_unit_use_square(m, 1, 0, 0, 0, 0);    // mode 0: f&0x18 -> 0
        m.moving = false;
        ok = ok && !orig_8d9e20_can_unit_use_square(m, 1, 0, 0, 0, 1);    // mode 1: rel 0 -> 0x49e140 false
        m.moving = true;
        ok = ok && orig_8d9e20_can_unit_use_square(m, 1, 0, 0, 0, 1);     // mode 1: blocker moving -> 1
        ok = ok && orig_8d9e20_can_unit_use_square(m, 1, 0, 0, 0, 2);     // mode 2: allied -> 1 (:210-212)
        m.set(2, 0, P | 0x8u | 1u);  // enemy vehicle
        ok = ok && !orig_8d9e20_can_unit_use_square(m, 2, 0, 0, 0, 2);    // mode 2 enemy -> :107-109 f&8 -> 0
        m.set(3, 0, P | 0x20u | 1u);  // one enemy infantry
        ok = ok && !orig_8d9e20_can_unit_use_square(m, 3, 0, 0, 0, 0);    // non-crusher mode 0 -> 0
        m.crush = 1;
        ok = ok && orig_8d9e20_can_unit_use_square(m, 3, 0, 0, 0, 0);     // crusher: rel != 0 (LAB_008da330)
        ok = ok && orig_8d9e20_can_unit_use_square(m, 3, 0, 0, 0, 2);     // mode 2 crush_check -> 1
        check(ok, "orig 0x8d9e20 vehicle: bounds / own+moving blocker by routeMode / crush enemy infantry");
    }
    {
        OrigTestMap m(3, 1, 0x4000u);
        m.inf = 1;
        m.set(1, 0, 0x4000u | 0x3e0u);  // own infantry, all five sub-slots taken
        m.set(2, 0, 0x4000u | 0x020u);  // own infantry, one slot taken
        bool ok = orig_8d9e20_can_unit_use_square(m, 0, 0, 0, 0, 0)
                  && !orig_8d9e20_can_unit_use_square(m, 1, 0, 0, 0, 0)     // :181-184 0x44da90 == 0
                  && orig_8d9e20_can_unit_use_square(m, 2, 0, 0, 0, 0)      // free slot 0x200
                  && orig_44da90_free_infantry_slot(0x020u) == 0x200u
                  && orig_44da90_free_infantry_slot(0x3e0u) == 0u
                  && orig_44da90_free_infantry_slot(0x3c0u) == 0x020u;
        m.inf = 0;
        ok = ok && !orig_8d9e20_can_unit_use_square(m, 0, 0, 0, 0, 0);     // vehicle needs 0x2000
        check(ok, "orig 0x8d9e20 infantry: 5-slot share (0x44da90) / class-0 bit 0x4000 vs 0x2000");
    }
    {
        OrigTestMap m(4, 1, P);
        m.rel[0][1] = 1;
        m.set(0, 0, 0x10000000u | 0x10u | P);       // own ramp (side 0)
        m.set(1, 0, 0x10000000u | 0x10u | P | 1u);  // enemy ramp
        m.set(2, 0, P | 0x400u | 0x10u | 1u);       // enemy wall
        m.set(3, 0, P | 0x400u | 0x10u);            // own wall
        bool ok = orig_8d9e20_can_unit_use_square(m, 0, 0, 0, 0, 0)        // :54-55
                  && !orig_8d9e20_can_unit_use_square(m, 1, 0, 0, 0, 0)    // falls to mode 0: f&0x10 -> 0
                  && orig_8d9e20_can_unit_use_square(m, 2, 0, 0, 0, 3)     // :256 0x400 + rel != 0
                  && !orig_8d9e20_can_unit_use_square(m, 3, 0, 0, 0, 3)
                  && !orig_8d9e20_can_unit_use_square(m, 2, 0, 0, 0, 2);   // mode 2: building -> 0
        m.beh = 5;  // sandworm (:49-51)
        m.set(0, 0, 0x10000u);
        m.set(1, 0, 0x1010000u);
        ok = ok && orig_8d9e20_can_unit_use_square(m, 0, 0, 0, 0, 0) && !orig_8d9e20_can_unit_use_square(m, 1, 0, 0, 0, 0);
        m.beh = 0;
        m.cls = 3;  // terrain class 1..7 compares f >> 29 (:95)
        m.set(0, 0, 3u << 29);
        m.set(1, 0, 2u << 29);
        ok = ok && orig_8d9e20_can_unit_use_square(m, 0, 0, 0, 0, 0) && !orig_8d9e20_can_unit_use_square(m, 1, 0, 0, 0, 0);
        check(ok, "orig 0x8d9e20 ramp 0x10000010 / routeMode 3 wall 0x400 / sandworm / terrain class");
    }

    // ---- FindPath 0x45eaf0 + smoothing 0x45fcc0 + GetNextSquare store (0x4936a0.c:228-296) ----
    // T1 open ground (1,1)->(6,1), 10x10. 0x45fd40: x-major, inc_axis 0, err -4 -> every 0x45fe20
    // step is (x+1,y). 0x45e960 finds no obstacle; the ray appends (2,1)..(6,1) to both buffers and
    // returns at (6,1) with status 1, remain 0; lenB == lenA so buffer A (:158). Smoothing: path[1]
    // (3,1) is 2 away from (1,1) (0x45fa10 keeps path[0]); no entry is adjacent to the one two ahead;
    // 0x45fb00 needs cy != path[0].y -> nothing. Store: next = path[0] = (2,1); +0x76 = 5;
    // count = min(5-1,12) = 4 steps = path[1..4] = (3,1),(4,1),(5,1),(6,1).
    {
        OrigTestMap m(10, 10, P);
        uint8_t st = 0; uint32_t rem = 99, len = 0;
        OrigPt* p = orig_45eaf0_find_route(m, s, 1, 1, 6, 1, 0, 0, &st, &rem, &len, 0);
        bool ok = st == kRouteReached && rem == 0 && p == s.bufA &&
                  orig_path_eq(p, len, {{2, 1}, {3, 1}, {4, 1}, {5, 1}, {6, 1}});
        OrigUnitRoute r;
        r.from_x = 1; r.from_y = 1; r.dest_x = 6; r.dest_y = 1;
        orig_4936a0_fresh_route(m, s, r, 0, 0, 5);
        ok = ok && r.to_x == 2 && r.to_y == 1 && r.len76 == 5 && r.route_mode == 0 &&
             orig_route_steps_eq(r, {{3, 1}, {4, 1}, {5, 1}, {6, 1}});
        check(ok && s.log_count == 0, "orig FindPath T1 open straight line: 5 cells, store 4 steps + next, +0x76=5");
    }
    // T2 wall: 8x4, blocked (4,0),(4,1),(4,2); (2,1)->(6,1).
    //   0x45e960: hits[0]=(3,1), exits[0]=(5,1). Ray appends (3,1), blocked at (4,1).
    //   waypoint = exits[0] (5,1); 0x45e0e0((3,1)->(4,1)) = 8 (east).
    //   0x45e3b0 step 1: A probes 0xc (4,2)x, 0x10 (3,2) ok; B probes 4 (4,0)x, 0 (3,0) ok.
    //            step 2: A from (3,2) facing 4: 8 (4,2)x, 0xc (4,3) ok; B from (3,0) facing 0xc:
    //                    8 (4,0)x, 4 (4,-1)x, 0 x, 0x1c x, 0x18 (2,0) ok.
    //            step 3: A from (4,3) facing 0: 4 (5,2) ok -> next to waypoint, (5,1) usable ->
    //                    A += (5,1); result 2/4.
    //   A = (3,1),(3,2),(4,3),(5,2),(5,1) copied to both; ray from (5,1) appends (6,1) -> status 1,
    //   len 6, buffer A.
    //   Smoothing from (2,1): 0x45fa10 drops (3,1) ((3,2) is adjacent to the unit), then (5,2) is
    //   adjacent to (6,1) two ahead -> drop (5,1). 0x45fb00: (3,2)->(5,2) bend needs (4,2) = wall -> no.
    //   -> (3,2),(4,3),(5,2),(6,1). Store: next (3,2), +0x76 = 4, steps (4,3),(5,2),(6,1).
    {
        OrigTestMap m(8, 4, P);
        m.set(4, 0, 0); m.set(4, 1, 0); m.set(4, 2, 0);
        uint8_t st = 0; uint32_t rem = 99, len = 0;
        OrigPt* p = orig_45eaf0_find_route(m, s, 2, 1, 6, 1, 0, 0, &st, &rem, &len, 0);
        bool ok = st == kRouteReached && rem == 0 && p == s.bufA && s.hit_count == 1 && s.exit_count == 1 &&
                  orig_path_eq(p, len, {{3, 1}, {3, 2}, {4, 3}, {5, 2}, {5, 1}, {6, 1}});
        OrigPt* q = orig_45fcc0_smooth_route(m, 2, 1, 0, 0, p, &len, 0);
        ok = ok && orig_path_eq(q, len, {{3, 2}, {4, 3}, {5, 2}, {6, 1}});
        OrigUnitRoute r;
        r.from_x = 2; r.from_y = 1; r.dest_x = 6; r.dest_y = 1;
        orig_4936a0_fresh_route(m, s, r, 0, 0, 5);
        ok = ok && r.to_x == 3 && r.to_y == 2 && r.len76 == 4 &&
             orig_route_steps_eq(r, {{4, 3}, {5, 2}, {6, 1}});
        check(ok, "orig FindPath T2 wall: left follower wins, 0x45fa10 corner drops, 3 steps + next");
    }
    // T3 dead-end corridor: 6x3, only (0,1),(1,1),(2,1),(3,1) open; (1,1)->(5,1) (target blocked).
    //   0x45e960: hits[0]=(3,1), no exit (target unusable). Ray appends (2,1),(3,1); waypoint = target.
    //   Both followers bounce inside the corridor with period 6: (2,1),(1,1),(0,1),(1,1),(2,1),(3,1).
    //   The counter "next to the hit cell (3,1)" passes 8 on step 18 -> 4/4. No later waypoint.
    //   0x45e890 vs target from (3,1): nothing closer than 2 -> both false. Second 0x45e890 vs the
    //   last ray cell (3,1) from the start: entry 1 (3,1) distance 0 in both buffers, start index 0.
    //   Tie, (iB - sB) <= (iA - sA) -> buffer B (LAB_0045f911): status stays 4, remain = 0 (distance to
    //   the hit cell, not to the target), length = 1 + 1 = 2: (2,1),(3,1).
    //   Store: status 4 but length != 0 -> :246 check; (2,1) usable -> next (2,1), +0x76 = 2, step (3,1).
    {
        OrigTestMap m(6, 3, 0);
        for (int x = 0; x < 4; ++x) m.set(x, 1, P);
        uint8_t st = 0; uint32_t rem = 99, len = 0;
        OrigPt* p = orig_45eaf0_find_route(m, s, 1, 1, 5, 1, 0, 0, &st, &rem, &len, 0);
        bool ok = st == kRoutePartial && rem == 0 && p == s.bufB && s.countB == 20 &&
                  orig_path_eq(p, len, {{2, 1}, {3, 1}});
        OrigUnitRoute r;
        r.from_x = 1; r.from_y = 1; r.dest_x = 5; r.dest_y = 1;
        orig_4936a0_fresh_route(m, s, r, 0, 0, 5);
        ok = ok && r.to_x == 2 && r.to_y == 1 && r.len76 == 2 && r.route_mode == 0 &&
             orig_route_steps_eq(r, {{3, 1}});
        check(ok, "orig FindPath T3 dead-end corridor: status 4, buffer B, 2 cells, remain 0");
    }
    // T4 narrow diagonal gap: 5x5 open, blocked (2,1),(1,2),(3,2),(2,3); (1,1)->(3,3).
    //   0x45fd40 |dx| == |dy| -> x-major with inc_diag 0, err 2 >= 0 -> both steps diagonal:
    //   (2,2),(3,3). No corner rule exists in 0x8d9e20, so the shoulders do not matter.
    //   Store: next (2,2), +0x76 = 2, step (3,3).
    {
        OrigTestMap m(5, 5, P);
        m.set(2, 1, 0); m.set(1, 2, 0); m.set(3, 2, 0); m.set(2, 3, 0);
        uint8_t st = 0; uint32_t rem = 99, len = 0;
        OrigPt* p = orig_45eaf0_find_route(m, s, 1, 1, 3, 3, 0, 0, &st, &rem, &len, 0);
        bool ok = st == kRouteReached && rem == 0 && orig_path_eq(p, len, {{2, 2}, {3, 3}});
        OrigUnitRoute r;
        r.from_x = 1; r.from_y = 1; r.dest_x = 3; r.dest_y = 3;
        orig_4936a0_fresh_route(m, s, r, 0, 0, 5);
        ok = ok && r.to_x == 2 && r.to_y == 2 && r.len76 == 2 && orig_route_steps_eq(r, {{3, 3}});
        check(ok, "orig FindPath T4 narrow diagonal gap: straight diagonal through two blocked shoulders");
    }
    // T5 boxed-in start: 5x5, only (2,2) open; (2,2)->(4,2).
    //   0x45e3b0: A probes 0xc,0x10,...,8 around (2,2), all 8 unusable, 9th probe -> 3/3 -> status 3,
    //   remain = 0x45e890 distance (2,2)-(4,2) = 2, length 0, route = {start} in buffer B (:472-474).
    //   Store (:247-252): routeMode 0 -> 1, +0x78 = (13 & 7) + 8 = 13, next = blockFrom, +0x76 = 0.
    //   With routeMode 2 and no weapon: 2 -> 3, :253-254 -> LAB_00493c73 give up: routeMode 0,
    //   dest = blockFrom, +0x78 = (13 & 0xf) + 0x50 = 93.
    {
        OrigTestMap m(5, 5, 0);
        m.set(2, 2, P);
        uint8_t st = 0; uint32_t rem = 99, len = 7;
        OrigPt* p = orig_45eaf0_find_route(m, s, 2, 2, 4, 2, 0, 0, &st, &rem, &len, 0);
        bool ok = st == kRouteEnclosed && rem == 2 && len == 0 && p == s.bufB && p[0].x == 2 && p[0].y == 2;
        OrigUnitRoute r;
        r.from_x = 2; r.from_y = 2; r.dest_x = 4; r.dest_y = 2;
        orig_4936a0_fresh_route(m, s, r, 0, 0, 13);
        ok = ok && r.route_mode == 1 && r.wait78 == 13 && r.len76 == 0 && r.step_count == 0 &&
             r.to_x == 2 && r.to_y == 2 && r.dest_x == 4;
        m.weapon = -1;
        OrigUnitRoute r2;
        r2.from_x = 2; r2.from_y = 2; r2.dest_x = 4; r2.dest_y = 2; r2.route_mode = 2;
        orig_4936a0_fresh_route(m, s, r2, 0, 0, 13);
        ok = ok && r2.route_mode == 0 && r2.wait78 == 93 && r2.dest_x == 2 && r2.dest_y == 2 && r2.step_count == 0;
        check(ok, "orig FindPath T5 boxed-in start: status 3; routeMode escalation / unarmed give-up timers");
    }

    // ---- GameWorldPathMap reads MapTile::oflags, written by the ported original writers ----
    {
        int veh_type = -1, inf_type = -1;
        for (size_t i = 0; i < gd.units.size(); ++i) {
            if (veh_type < 0 && gd.units[i].is_infantry == 0 && gd.units[i].behavior == 0) veh_type = static_cast<int>(i);
            if (inf_type < 0 && gd.units[i].is_infantry != 0 && gd.units[i].behavior == 0) inf_type = static_cast<int>(i);
        }
        d2k::GameWorld w;
        w.mission.width = 3;
        w.mission.height = 1;
        w.mission.tiles.assign(3, d2k::MapTile{});
        for (auto& t : w.mission.tiles) { t.flags = P; t.oflags = P; }
        d2k::UnitEntity u;
        u.id = 7;
        u.side = 2;
        u.type = static_cast<uint8_t>(veh_type < 0 ? 0 : veh_type);
        u.x_fp = (1 * 32 + 16) << 16;
        u.y_fp = 16 << 16;
        w.mission.units.push_back(u);
        for (uint8_t sl = 0; sl < 5; ++sl) {
            d2k::UnitEntity inf;
            inf.id = 20 + sl;
            inf.side = 3;
            inf.type = static_cast<uint8_t>(inf_type < 0 ? 0 : inf_type);
            inf.sub_slot = sl;
            inf.x_fp = (2 * 32 + d2k::kInfSubSlotX[sl]) << 16;
            inf.y_fp = d2k::kInfSubSlotY[sl] << 16;
            w.mission.units.push_back(inf);
        }
        w.rebuild_occupancy(gd);  // -> origmap::orig_sync_objects -> ModelAddUnit 0x45593e bit writes
        d2k::GameWorldPathMap pm(w, gd);
        check(veh_type >= 0 && inf_type >= 0 && pm.tile_flags(0, 0) == P && pm.tile_flags(1, 0) == (P | 0x8u | 2u) &&
                  pm.tile_flags(2, 0) == (P | 0x3e0u | 3u | (3u << 25)) && pm.unit_block_from_x(7) == 1,
              "GameWorldPathMap returns MapTile::oflags written by ModelAddUnit 0x45593e (vehicle side|8, infantry slots + side<<25)");
    }
}

}  // namespace d2k_selftest
