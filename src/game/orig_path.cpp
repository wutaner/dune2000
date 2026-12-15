// orig_path.cpp — see orig_path.h. Line refs "X.c:N" are lines of re/decompiled/functions/X.c;
// "disasm 0x..." are instruction addresses checked with tools/re_map/disasm.py.
#include "game/orig_path.h"
#include "game/orig_events.h"

#include "game/world.h"

namespace d2k {
namespace origpath {

namespace {

inline uint32_t uabs(int32_t v) { return static_cast<uint32_t>(v < 0 ? -v : v); }
inline int32_t iabs(int32_t v) { return v < 0 ? -v : v; }

// 0x42b590 is the game's error logger (message box / log file). The port only counts calls.
inline void orig_42b590_log(OrigPathScratch* s) {
    if (s) ++s->log_count;
}

// Terrain-class test that 0x8d9e20 repeats in every routeMode branch (e.g. .c:91-103).
// cls = template +0xfd (signed char). `bit` is the class-0 bit (0x2000 vehicle / 0x4000 infantry).
// Returns 0/1, or -1 for the "goto LAB_008d9fa0" (class > 15) exit, which is also false.
inline int terrain_ok(uint32_t f, int8_t cls, uint32_t bit) {
    const int32_t c = cls;  // movsx (disasm 0x8d9f0b)
    if (c == 0) return (f & bit) != 0 ? 1 : 0;
    if (c < 8) return static_cast<uint32_t>(c) == (f >> 0x1d) ? 1 : 0;            // cmp eax,7 jle (signed)
    if (c < 0xf) return (((f >> 0x1d) ^ 7u) & static_cast<uint32_t>(c)) == 0 ? 1 : 0;
    if (c != 0xf) return -1;
    return ((f >> 0x10) & 1u) != 0 ? 1 : 0;
}

// Non-original safety cap on the outer do-loop of 0x45eaf0 (.c:75-498). The original loop has no
// bound; it only ends through a return. Each normal iteration consumes one line-exit waypoint or
// walks a wall, so real maps never come near this. If it trips we return like the "give up" exit
// (status 4, length 0, route = start) and set s.guard_tripped.
constexpr uint32_t kOuterGuard = 100000;

}  // namespace

// ---------------------------------------------------------------------------------------------
// 0x44da90: scan infantry sub-slot bits 0x200,0x100,...,0x20 of a tile dword; return the first
// clear bit, or 0 if all five are set (disasm 0x44da90-0x44dab2, return value in eax).
// ---------------------------------------------------------------------------------------------
uint32_t orig_44da90_free_infantry_slot(uint32_t tile_flags) {
    uint32_t bit = 0x200;
    bool done = false;
    do {
        if ((tile_flags & bit) == 0) {
            done = true;
        } else {
            bit >>= 1;
        }
        if (bit < 0x20) {
            done = true;
            bit = 0;
        }
    } while (!done);
    return bit;
}

// ---------------------------------------------------------------------------------------------
// 0x8d9e20 CanUnitUseSquare(x, y, CUnit*, side, routeMode)
// ---------------------------------------------------------------------------------------------
bool orig_8d9e20_can_unit_use_square(const OrigPathMap& map, int x, int y, int unit, uint32_t side,
                                     int8_t route_mode, OrigPathScratch* log) {
    const int16_t obj_index = map.unit_object_index(unit);       // .c:39 +0x8c
    const int8_t cls = map.tmpl_terrain_class(unit);              // .c:43 +0xfd
    const uint8_t crushes = map.tmpl_crushes(unit);               // .c:44 +0x85
    const uint8_t infantry = map.tmpl_is_infantry(unit);          // .c:45 +0x61
    const uint32_t side8 = side & 0xffu;
    uint32_t result = 0;

    // .c:46-47 bounds (signed, disasm 0x8d9e58-0x8d9e97)
    if (x < 0 || y < 0 || map.map_width() <= x || map.map_height() <= y) goto ret_false;
    {
        const uint32_t f = map.tile_flags(x, y);                  // .c:48
        if (map.tmpl_behavior(unit) == 5) {                       // .c:49-51 sandworm
            result = ((f & 0x1010000u) == 0x10000u) ? 1u : 0u;
            goto ret;
        }
        const uint32_t tside = f & 7u;                            // .c:53
        // .c:54-55 own ramp/bay: building bit + ramp bit, no unit, same side (vehicles only)
        if (infantry == 0 && (f & 0x100003f8u) == 0x10000010u && tside == side8) goto ret_true;

        const uint32_t occ = f & 0x3f8u;                          // .c:56
        const int32_t state = map.unit_state(unit);               // .c:57 +0x10
        if (state == 0x18) {                                      // .c:58-69 repair pad (disasm 0x8da0e4)
            if (occ == 0x10 && tside == side8) {
                if (map.building_covers(static_cast<uint8_t>(side8), map.unit_repair_pad_index(unit),
                                        static_cast<uint8_t>(x), static_cast<uint8_t>(y)))
                    goto ret_true;
            }
        } else if (state == 5) {                                  // .c:70-76 attack building (disasm 0x8da160)
            if ((f & 0x10u) != 0) {
                if (map.building_covers(static_cast<uint8_t>(map.unit_target_side(unit)),
                                        map.unit_target_index(unit), static_cast<uint8_t>(x),
                                        static_cast<uint8_t>(y)))
                    goto ret_true;
            }
        } else if (state == 4) {                                  // .c:77-86 attack unit (disasm 0x8da246)
            const uint32_t ddx = static_cast<uint32_t>(map.unit_block_from_x(unit)) - static_cast<uint32_t>(x) + 1u;
            const uint32_t ddy = static_cast<uint32_t>(map.unit_block_from_y(unit)) - static_cast<uint32_t>(y) + 1u;
            if ((ddx > 2u || ddy > 2u) && (f & 0x3e8u) != 0 && map.unit_target_index(unit) != -1) {
                if (map.target_unit_on(static_cast<uint8_t>(map.unit_target_side(unit)),
                                       map.unit_target_index(unit), static_cast<int8_t>(x),
                                       static_cast<int8_t>(y)))
                    goto ret_true;
            }
        }

        if (route_mode == 1) {                                    // .c:89-143 (disasm 0x8da180)
            if (infantry == 0) {
                const int t = terrain_ok(f, cls, 0x2000u);
                if (t < 0) goto ret_false;
                if (t != 0 && (f & 0x10u) == 0) {
                    if (occ != 0) {
                        if (map.side_relation(static_cast<uint8_t>(side8), static_cast<uint8_t>(tside)) == 0)
                            goto moving_check;                    // .c:106 -> LAB_008da200
                        goto crush_check;                         // LAB_008da3b7
                    }
                    goto ret_true;                                // .c:112
                }
            } else {
                const int t = terrain_ok(f, cls, 0x4000u);
                if (t < 0) goto ret_false;
                if (t != 0 && (f & 0x10u) == 0) {
                    if (occ == 0 ||
                        ((f & 0x3e0u) != 0 && tside == side8 && orig_44da90_free_infantry_slot(f) != 0))
                        goto ret_true;                            // .c:130-132
                    if (map.side_relation(static_cast<uint8_t>(side8), static_cast<uint8_t>(tside)) == 0)
                        goto moving_check;                        // .c:133-140
                }
            }
            goto ret_false;
        }
        if (route_mode < 2) {
            if (route_mode != 0) {                                // .c:189-191 invalid (negative) mode
                orig_42b590_log(log);
                goto ret_false;
            }
            if (infantry == 0) {                                  // .c:146-164 (disasm 0x8da2d7)
                const int t = terrain_ok(f, cls, 0x2000u);
                if (t < 0) goto ret_false;
                if (t != 0 && (f & 0x18u) == 0) {
                    if ((f & 0x3e0u) == 0) goto ret_true;
                    if (crushes != 0) goto rel_enemy;             // LAB_008da330
                }
            } else {                                              // .c:165-187 (disasm 0x8da06b)
                const int t = terrain_ok(f, cls, 0x4000u);
                if (t < 0) goto ret_false;
                if (t != 0 && (f & 0x18u) == 0) {
                    if ((f & 0x3e0u) == 0) goto ret_true;
                    if (tside == side8) {
                        result = orig_44da90_free_infantry_slot(f) != 0 ? 1u : 0u;
                        goto ret;
                    }
                }
            }
            goto ret_false;
        }
        if (route_mode == 2) {                                    // .c:194-239 (disasm 0x8d9ff2)
            if (infantry == 0) {
                const int t = terrain_ok(f, cls, 0x2000u);
                if (t < 0) goto ret_false;
                if (t != 0 && (f & 0x10u) == 0) {
                    if (occ != 0 &&
                        map.side_relation(static_cast<uint8_t>(side8), static_cast<uint8_t>(tside)) != 0)
                        goto crush_check;                         // .c:210-211
                    goto ret_true;
                }
            } else {
                const int t = terrain_ok(f, cls, 0x4000u);
                if (t < 0) goto ret_false;
                if (t != 0 && (f & 0x10u) == 0) {
                    if (occ != 0) {                               // .c:230-232
                        result = map.side_relation(static_cast<uint8_t>(side8), static_cast<uint8_t>(tside)) == 0
                                     ? 1u : 0u;
                        goto ret;
                    }
                    goto ret_true;
                }
            }
            goto ret_false;
        }
        if (route_mode != 3) {                                    // .c:241 -> LAB_008d9f80
            orig_42b590_log(log);
            goto ret_false;
        }
        {                                                         // .c:242-263 (disasm 0x8d9f2e)
            // class 0 bit: cmp cl,1 / sbb / and 0xffffe000 / add 0x4000 -> vehicle 0x2000, infantry 0x4000
            const int t = terrain_ok(f, cls, infantry == 0 ? 0x2000u : 0x4000u);
            if (t <= 0) goto ret_false;
            if ((f & 0x400u) == 0) {
                result = (f & 0x10u) == 0 ? 1u : 0u;
                goto ret;
            }
            goto rel_enemy;
        }

    moving_check:                                                 // LAB_008da200 (disasm 0x8da200-0x8da241)
        result = map.tile_unit_is_moving(x, y) ? 1u : 0u;
        goto ret;
    crush_check:                                                  // LAB_008da3b7 (.c:107-111)
        if ((f & 8u) != 0 || (f & 0x3e0u) == 0) goto ret_false;
        if (crushes == 0) goto ret_false;
        goto ret_true;
    rel_enemy:                                                    // LAB_008da330 (disasm 0x8da330-0x8da344)
        result = map.side_relation(static_cast<uint8_t>(side8), static_cast<uint8_t>(tside)) != 0 ? 1u : 0u;
        goto ret;
    }
ret_true:
    result = 1;
    goto ret;
ret_false:
    result = 0;
ret:
    // .c:268 Gruntmods event hook (disasm 0x8d9fa2-0x8d9fd0: setne al)
    return map.hook_can_use_square(result, x, y, side, obj_index) != 0;
}

// ---------------------------------------------------------------------------------------------
// 0x8da5b0: cursor feedback. Walks the player side's unit list (0x4a4660(DAT_00798544)+8, next
// +0x7c), for units with +0x19 != 0 runs an inlined copy of 0x8d9e20 routeMode 0 (.c:38-128, same
// branches as 0x8d9e20.c:46-188 with side = player side) and calls 0x8dc0e0(1) on the first one whose
// hooked result is non-zero, else 0x8dc0e0(3). The cursor tile (from mouse + viewport, .c:20-29) is
// passed in as (x, y); the caller passes the units with +0x19 != 0 in list order.
// The inline copy has no routeMode switch and no error log; it is identical to the routeMode 0 path.
// ---------------------------------------------------------------------------------------------
int orig_8da5b0_cursor_square_usable(const OrigPathMap& map, const std::vector<int>& selected_units,
                                     uint8_t player_side, int x, int y) {
    for (int u : selected_units) {
        if (orig_8d9e20_can_unit_use_square(map, x, y, u, player_side, 0, nullptr)) return 1;  // .c:154-157
    }
    return 3;  // .c:31-33
}

// ---------------------------------------------------------------------------------------------
// 0x45de30 GetNextSquareInDirection (disasm 0x45de30-0x45dea4). Facing 0 = north (y-1), 8 = east.
// Facings that are not multiples of 4 do not move.
// ---------------------------------------------------------------------------------------------
OrigPt orig_45de30_next_square(int x, int y, int facing, OrigPathScratch* log) {
    if (facing < 0 || 0x1f < facing) orig_42b590_log(log);   // .c:16-18
    if (facing == 0 || facing == 4 || facing == 0x1c) y -= 1; // .c:19-21
    if (facing == 4 || facing == 8 || facing == 0xc) x += 1;  // .c:22-24
    if (facing == 0xc || facing == 0x10 || facing == 0x14) y += 1;   // .c:25 (disasm 0x45de84-0x45de93)
    if (facing == 0x14 || facing == 0x18 || facing == 0x1c) x -= 1;  // .c:25-28 (disasm 0x45de94-0x45dea3)
    return OrigPt{x, y};
}

// ---------------------------------------------------------------------------------------------
// 0x45deb0: flag != 0 -> (f + 0x24) % 32 (i.e. +4), flag == 0 -> (f + 0x1c) % 32 (i.e. -4).
// The cdq/xor/sub/and/xor/sub sequence is a C '%' (sign of the dividend kept). Callers pass
// facing & 0xff (disasm 0x45e1e5, 0x45e413), so the dividend is never negative.
// ---------------------------------------------------------------------------------------------
int orig_45deb0_turn(int facing, int flag) {
    if (flag == 0) return (facing + 0x1c) % 32;   // .c:18-21
    return (facing + 0x24) % 32;                  // .c:22-23
}

// ---------------------------------------------------------------------------------------------
// 0x45e0e0 GetBestAngle(x0,y0,x1,y1): 8-way facing from (x0,y0) toward (x1,y1). dx = x1-x0,
// up = y0-y1. Only the low byte of the return is used (stored with mov byte, disasm 0x45ed0d).
// ---------------------------------------------------------------------------------------------
uint8_t orig_45e0e0_best_angle(int x0, int y0, int x1, int y1, OrigPathScratch* log) {
    const int32_t dx = x1 - x0;   // .c:26 uVar7
    const int32_t up = y0 - y1;   // .c:27 uVar8
    if (dx == 0 && up == 0) orig_42b590_log(log);   // .c:28-30
    if (dx >= 0) {
        if (up >= 0) {                                         // .c:34-40
            if (dx < up) return 0;
            return dx != up ? 8 : 4;
        }
        const int32_t aup = iabs(up);                          // .c:41-48 (up < 0 here)
        if (dx < aup) return 0x10;
        return dx != aup ? 8 : 0xc;
    }
    if (up < 1) {                                              // .c:52-60
        const int32_t adx = iabs(dx);
        const int32_t aup = iabs(up);
        if (adx < aup) return 0x10;
        return adx != aup ? 0x18 : 0x14;
    }
    const int32_t adx = iabs(dx);                              // .c:61-66 LAB_0045e17f
    if (adx < up) return 0;
    return adx != up ? 0x18 : 0x1c;
}

// ---------------------------------------------------------------------------------------------
// 0x45fd40 Bresenham setup (.c:22-43)
// ---------------------------------------------------------------------------------------------
void orig_45fd40_line_setup(int x0, int y0, int x1, int y1, OrigLine& o) {
    auto sgn = [](int32_t v) { return v < 0 ? -1 : 1; };   // ((v < 0) - 1 & 2) - 1
    o.diag_x = 0;
    const int32_t dx = x1 - x0;
    o.diag_y = 0;
    o.axis_x = 0;
    const int32_t dy = y1 - y0;
    o.axis_y = 0;
    const int32_t adx = iabs(dx);
    const int32_t ady = iabs(dy);
    if (adx < ady) {                     // y-major (.c:30-36)
        o.inc_axis = adx * 2;
        o.inc_diag = adx * 2 + ady * -2;
        o.err = o.inc_axis - ady;
        o.diag_x = sgn(dx);
        o.axis_y = sgn(dy);
        return;
    }
    o.inc_axis = ady * 2;                // x-major, also |dx| == |dy| (.c:38-43)
    o.inc_diag = ady * 2 + adx * -2;
    o.err = o.inc_axis - adx;
    o.diag_y = sgn(dy);
    o.axis_x = sgn(dx);
}

// ---------------------------------------------------------------------------------------------
// 0x45fe20 Bresenham step (.c:20-26)
// ---------------------------------------------------------------------------------------------
OrigPt orig_45fe20_line_step(int x, int y, OrigLine& l) {
    if (l.err < 0) {
        l.err = l.inc_axis + l.err;
        return OrigPt{x + l.axis_x, y + l.axis_y};
    }
    l.err = l.inc_diag + l.err;
    return OrigPt{x + l.diag_x + l.axis_x, y + l.diag_y + l.axis_y};
}

// ---------------------------------------------------------------------------------------------
// 0x45e960: walk the straight line start->target. Every time the line enters an obstacle the last
// usable cell is appended to hits (0x6d57b8); every time it leaves one the first usable cell after it
// is appended to exits (0x6d5bb8). Target itself counts as an exit only if usable (.c:49-57).
// The original never bounds the two counts; a line of <= 128 cells (max map size) produces at most
// 64 of each, so the 128-entry arrays cannot overflow. We still refuse to write past them.
// ---------------------------------------------------------------------------------------------
void orig_45e960_scan_line(const OrigPathMap& map, OrigPathScratch& s, int x0, int y0, int x1, int y1,
                           int unit, uint32_t side, int8_t route_mode) {
    s.hit_count = 0;    // .c:29
    s.exit_count = 0;   // .c:30
    OrigLine line;
    orig_45fd40_line_setup(x0, y0, x1, y1, line);   // .c:31 (err kept in the param_1 slot)
    OrigPt pos{x0, y0};
    const OrigPt target{x1, y1};
    for (;;) {
        OrigPt prev;
        do {                                                         // .c:34-42
            prev = pos;
            pos = orig_45fe20_line_step(pos.x, pos.y, line);
            if (pos == target) return;
        } while (orig_45d990_can_use(map, pos.x, pos.y, unit, side, route_mode, &s));
        if (s.hit_count < kLineListCap) s.hits[s.hit_count] = prev;  // .c:43-44
        s.hit_count += 1;                                            // .c:45
        bool usable;
        do {                                                         // .c:46-60
            pos = orig_45fe20_line_step(pos.x, pos.y, line);
            if (pos == target) {
                if (!orig_45d990_can_use(map, pos.x, pos.y, unit, side, route_mode, &s)) return;
                if (s.exit_count < kLineListCap) s.exits[s.exit_count] = pos;
                s.exit_count += 1;
                return;
            }
            usable = orig_45d990_can_use(map, pos.x, pos.y, unit, side, route_mode, &s);
        } while (!usable);
        if (s.exit_count < kLineListCap) s.exits[s.exit_count] = pos;  // .c:61-63
        s.exit_count += 1;
    }
}

// ---------------------------------------------------------------------------------------------
// 0x45e890: Chebyshev-closest entry of buf[0..n) to (tx,ty).
//   *best_dist starts at max(|px-tx|,|py-ty|), *best_index at 0. Each entry equal to (px,py) sets
//   "seen" = i+1. A strictly closer entry (unsigned <, .c:48) sets *best_dist, *best_index and copies
//   "seen" into *start_after_p (only then; otherwise *start_after_p is left untouched).
//   Returns *best_dist != initial distance.
// ---------------------------------------------------------------------------------------------
bool orig_45e890_closest(const OrigPt* buf, uint32_t n, int px, int py, int tx, int ty,
                         uint32_t* best_dist, uint32_t* start_after_p, uint32_t* best_index) {
    int32_t d0 = iabs(px - tx);                       // .c:25-31 (signed max)
    const int32_t d0y = iabs(py - ty);
    if (d0 <= d0y) d0 = d0y;
    uint32_t seen = 0;
    *best_index = 0;
    *best_dist = static_cast<uint32_t>(d0);
    for (uint32_t i = 0; i < n; ++i) {                // .c:36-55
        if (buf[i].x == px && buf[i].y == py) seen = i + 1;
        int32_t dx = iabs(buf[i].x - tx);
        int32_t dy = iabs(buf[i].y - ty);
        if (dy < dx) dy = dx;
        if (static_cast<uint32_t>(dy) < *best_dist) {
            *start_after_p = seen;
            *best_dist = static_cast<uint32_t>(dy);
            *best_index = i;
        }
    }
    return *best_dist != static_cast<uint32_t>(d0);   // .c:57
}

// ---------------------------------------------------------------------------------------------
// 0x45e1a0: one wall follower from (cx,cy) toward waypoint (wx,wy), appending to buf at *count.
// right_hand == 0 (buffer A): probe turns +4 (0x45deb0(..,1)), back-turn 3 x -4 after each step.
// right_hand != 0 (buffer B): probe -4, back-turn 3 x +4. (sx,sy) = route start, always enterable.
// Returns 2 = waypoint appended, 3 = boxed in (9th probe), 4 = gave up.
// (Ghidra matches disasm 0x45e1a0-0x45e39c.)
// ---------------------------------------------------------------------------------------------
uint32_t orig_45e1a0_follow_wall(const OrigPathMap& map, int cx, int cy, int wx, int wy, uint8_t dir,
                                 OrigPt* buf, uint32_t* count, uint32_t* start, int sx, int sy,
                                 char right_hand, int unit, uint32_t side, int8_t route_mode) {
    uint32_t idx = *count;            // .c:29 local_10
    uint32_t near_origin = 0;         // .c:30 local_c
    OrigPt* slot = buf + idx;         // .c:31
    OrigPt cur{cx, cy};
    int facing = dir;
    for (;;) {
        uint32_t tries = 0;
        OrigPt np;
        do {                                                                   // .c:35-44
            facing = orig_45deb0_turn(facing & 0xff, right_hand == 0 ? 1 : 0);
            np = orig_45de30_next_square(cur.x, cur.y, facing);
            tries += 1;
            if (8 < tries) return 3;                                           // disasm 0x45e219 ja
        } while (!orig_45d990_can_use(map, np.x, np.y, unit, side, route_mode) &&
                 !(np.x == sx && np.y == sy));
        *slot = np;                                                            // .c:45
        const uint32_t old = *count;
        *count = old + 1;                                                      // .c:46-47
        idx += 1;
        if (999 < idx) return 4;                                               // .c:49 -> :79
        if (np.x == sx && np.y == sy) *start = old + 1;                        // .c:50-52
        if (iabs(np.x - wx) < 2 && iabs(np.y - wy) < 2) {                      // .c:53-65
            if (!orig_45d990_can_use(map, wx, wy, unit, side, route_mode)) return 4;
            slot[1] = OrigPt{wx, wy};
            *count = *count + 1;
            return 2;
        }
        if (iabs(np.x - cx) < 2 && iabs(np.y - cy) < 2) {                      // .c:66-72
            near_origin += 1;
            if (8 < near_origin) return 4;
        }
        facing = orig_45deb0_turn(facing & 0xff, right_hand);                  // .c:73-75
        facing = orig_45deb0_turn(facing & 0xff, right_hand);
        facing = orig_45deb0_turn(facing & 0xff, right_hand);
        slot += 1;                                                             // .c:76
        cur = np;                                                              // .c:77
    }
}

// ---------------------------------------------------------------------------------------------
// 0x45e3b0: both wall followers in lockstep from the obstacle hit (cx,cy), first facing `dir`
// (toward the blocked cell). A = left (+4 probes), B = right (-4 probes). resA/resB:
//   2/4 or 4/2 = that follower got next to the waypoint (waypoint appended), 3/3 boxed in, 4/4 gave up.
// (Variable roles checked against disasm 0x45e3b0-0x45e7df: A pos in [esp+0x34/0x38] & ebx,
//  B pos in [esp+0x24/0x28]; origin counters compare with param_1/param_2 = (cx,cy).)
// ---------------------------------------------------------------------------------------------
void orig_45e3b0_follow_both(const OrigPathMap& map, int cx, int cy, int wx, int wy, uint8_t dir,
                             OrigPt* bufA, uint32_t* countA, uint32_t* startA,
                             OrigPt* bufB, uint32_t* countB, uint32_t* startB,
                             int sx, int sy, int unit, uint32_t side, int8_t route_mode,
                             uint32_t* resA, uint32_t* resB) {
    const OrigPt start{sx, sy};                 // .c:38 lVar1
    uint32_t idxB = *countB;                    // .c:40 local_24
    OrigPt* slotB = bufB + idxB;                // .c:41 local_28
    uint32_t nearA = 0;                         // .c:42 local_20
    uint32_t nearB = 0;                         // .c:43 local_1c
    uint32_t idxA = *countA;                    // .c:45 param_9
    OrigPt* slotA = bufA + idxA;                // .c:46 local_2c
    int facingA = dir;
    int facingB = dir;                          // .c:47 uVar3
    OrigPt posA{cx, cy};
    OrigPt posB{cx, cy};                        // .c:48 lVar2
    for (;;) {
        uint32_t tries = 0;
        OrigPt a;
        do {                                                                   // .c:51-63
            facingA = orig_45deb0_turn(facingA & 0xff, 1);
            a = orig_45de30_next_square(posA.x, posA.y, facingA);
            tries += 1;
            if (8 < tries) { *resA = 3; *resB = 3; return; }
        } while (!orig_45d990_can_use(map, a.x, a.y, unit, side, route_mode) && a != start);
        tries = 0;
        OrigPt b;
        do {                                                                   // .c:65-76
            facingB = orig_45deb0_turn(facingB & 0xff, 0);
            b = orig_45de30_next_square(posB.x, posB.y, facingB);
            tries += 1;
            if (8 < tries) { *resA = 3; *resB = 3; return; }
        } while (!orig_45d990_can_use(map, b.x, b.y, unit, side, route_mode) && b != start);
        *slotA = a;                                                            // .c:77-84
        *countA = *countA + 1;
        idxA += 1;
        if (999 < idxA) { *resA = 4; *resB = 4; return; }
        *slotB = b;                                                            // .c:85-92
        *countB = *countB + 1;
        idxB += 1;
        if (999 < idxB) { *resA = 4; *resB = 4; return; }
        if (a == start) *startA = *countA;                                     // .c:93-95
        if (b == start) *startB = *countB;                                     // .c:96-98
        if (iabs(a.x - wx) < 2 && iabs(a.y - wy) < 2) {                        // .c:99-101 -> :147-158
            if (orig_45d990_can_use(map, wx, wy, unit, side, route_mode)) {
                slotA[1] = OrigPt{wx, wy};
                *countA = *countA + 1;
                *resA = 2;
                *resB = 4;
                return;
            }
            *resB = 4; *resA = 4; return;
        }
        if (iabs(b.x - wx) < 2 && iabs(b.y - wy) < 2) {                        // .c:102-117
            if (orig_45d990_can_use(map, wx, wy, unit, side, route_mode)) {
                slotB[1] = OrigPt{wx, wy};
                *countB = *countB + 1;
                *resB = 2;
                *resA = 4;
                return;
            }
            *resB = 4; *resA = 4; return;
        }
        if (iabs(a.x - cx) < 2 && iabs(a.y - cy) < 2) {                        // .c:118-125
            nearA += 1;
            if (8 < nearA) { *resB = 4; *resA = 4; return; }
        }
        if (iabs(b.x - cx) < 2 && iabs(b.y - cy) < 2) {                        // .c:126-134
            nearB += 1;
            if (8 < nearB) { *resB = 4; *resA = 4; return; }
        }
        facingA = orig_45deb0_turn(facingA & 0xff, 0);                         // .c:135-137
        facingA = orig_45deb0_turn(facingA & 0xff, 0);
        facingA = orig_45deb0_turn(facingA & 0xff, 0);
        facingB = orig_45deb0_turn(facingB & 0xff, 1);                         // .c:138-140
        facingB = orig_45deb0_turn(facingB & 0xff, 1);
        facingB = orig_45deb0_turn(facingB & 0xff, 1);
        posA = a;                                                              // .c:141,144
        slotA += 1;                                                            // .c:142
        slotB += 1;                                                            // .c:143
        posB = b;                                                              // .c:145
    }
}

// ---------------------------------------------------------------------------------------------
// 0x45eaf0 FindPath. Structure (Ghidra .c, every exit path re-checked in disasm 0x45f2cd-0x45f964):
//   1. 0x45e960 collects the exits of the straight line (waypoints).
//   2. Cast a Bresenham ray from the current point to the target, appending every usable cell to
//      BOTH buffers. Blocked -> 0x45e3b0 walks both ways round toward the next waypoint (or target).
//   3. A follower that reached the waypoint wins; the shorter of the two buffers is copied into
//      both and the ray restarts at the waypoint. If neither reached it, look whether either walk
//      crossed a later waypoint (rewalk that side with 0x45e1a0); otherwise fall back to the entry
//      closest to the target.
//   *status: 1 reached / 3 enclosed / 4 partial. *remain: Chebyshev distance left (see the exits).
//   *length: entries from the returned pointer.
// ---------------------------------------------------------------------------------------------
OrigPt* orig_45eaf0_find_route(const OrigPathMap& map, OrigPathScratch& s, int x0, int y0, int x1, int y1,
                               int unit, uint32_t side, uint8_t* status, uint32_t* remain,
                               uint32_t* length, int8_t route_mode) {
    uint32_t wp_index = 0;              // .c:63 local_6c
    s.startA = 0;                       // .c:64-67
    s.countA = 0;
    s.startB = 0;
    s.countB = 0;
    *status = kRoutePartial;            // .c:68
    OrigPt last{x0, y0};                // .c:70-71 local_20
    orig_45e960_scan_line(map, s, x0, y0, x1, y1, unit, side, route_mode);   // .c:72
    const OrigPt target{x1, y1};

    uint32_t dA = 0, dB = 0;            // local_78 / local_74
    uint32_t iA = 0, iB = 0;            // local_80 / local_7c
    bool cA = false, cB = false;

    auto ret_A = [&](uint32_t len) -> OrigPt* { *length = len; return s.bufA + s.startA; };
    auto ret_B = [&](uint32_t len) -> OrigPt* { *length = len; return s.bufB + s.startB; };
    // LAB_0045f889 / LAB_0045f78b: route = {start}, length already set by the caller path
    auto ret_start_A = [&]() -> OrigPt* { s.bufA[0] = OrigPt{x0, y0}; return s.bufA; };
    auto ret_start_B = [&]() -> OrigPt* { s.bufB[0] = OrigPt{x0, y0}; return s.bufB; };

    OrigPt ray{x0, y0};                 // (iVar5, iVar9) at the top of the outer loop
    for (uint32_t guard = 0;; ++guard) {
        if (guard >= kOuterGuard) {     // NOT ORIGINAL (see kOuterGuard)
            s.guard_tripped = true;
            *status = kRoutePartial;
            *length = 0;
            return ret_start_A();
        }
        OrigLine line;
        orig_45fd40_line_setup(ray.x, ray.y, x1, y1, line);    // .c:76
        OrigPt cur = ray;               // (uVar10, local_14): last usable cell of the ray
        OrigPt next;                    // (iVar7, local_4): first blocked cell
        for (;;) {                                              // .c:79-164 (disasm 0x45eba2-0x45ec9b)
            next = orig_45fe20_line_step(cur.x, cur.y, line);
            if (!orig_45d990_can_use(map, next.x, next.y, unit, side, route_mode, &s)) break;   // .c:89-90
            s.bufA[s.countA] = next;                            // .c:91-96 (written before the check)
            s.bufB[s.countB] = next;
            s.countA += 1;
            s.countB += 1;
            last = next;                                        // .c:97
            if (999 < s.countA) {                               // .c:98 (jb 0x45ec75)
                if (s.countB < 1000) {
                    if (s.countA < 1000) goto ray_check_B;      // .c:100 (never true here)
                    // disasm 0x45f44f: A full, B not
                    if (orig_45e890_closest(s.bufB, s.countB, x0, y0, x1, y1, &dB, &s.startB, &iB))
                        *status = kRoutePartial;                // .c:103-105
                    *remain = dB;                               // .c:138 (disasm 0x45f49a)
                    return ret_B(s.countB - s.startB);
                }
                // disasm 0x45f328: both full
                cA = orig_45e890_closest(s.bufA, s.countA, x0, y0, x1, y1, &dA, &s.startA, &iA);
                cB = orig_45e890_closest(s.bufB, s.countB, x0, y0, x1, y1, &dB, &s.startB, &iB);
                if (cA) {                                       // .c:112-130
                    if (!cB) { *remain = dA; return ret_A(s.countA - s.startA); }
                    bool take_B;
                    if (dA == dB) take_B = (iB - s.startB) <= (iA - s.startA);   // disasm 0x45f414 jae
                    else take_B = dB <= dA;                                      // disasm 0x45f41a jae
                    if (take_B) { *remain = dB; return ret_B(s.countB - s.startB); }
                    *remain = dA;
                    return ret_A(s.countA - s.startA);
                }
                if (!cB) {                                      // .c:131-135
                    *status = kRoutePartial;
                    *remain = dB;
                    *length = 0;
                    return ret_start_B();
                }
                *remain = dB;                                   // .c:138-140
                return ret_B(s.countB - s.startB);
            }
        ray_check_B:
            if (999 < s.countB) {                               // .c:143-152 (disasm 0x45f4b7)
                if (!orig_45e890_closest(s.bufA, s.countA, x0, y0, x1, y1, &dA, &s.startA, &iA))
                    *status = kRoutePartial;
                *remain = dA;
                return ret_A(s.countA - s.startA);
            }
            if (next == target) {                               // .c:154-163 (disasm 0x45f51f)
                *status = kRouteReached;
                *remain = 0;
                const uint32_t lenA = s.countA - s.startA;
                const uint32_t lenB = s.countB - s.startB;
                if (lenB < lenA) return ret_B(lenB);
                return ret_A(lenA);
            }
            cur = next;
        }

        if (next == target) {                                   // .c:165-214 target itself unusable
            cA = orig_45e890_closest(s.bufA, s.countA, x0, y0, x1, y1, &dA, &s.startA, &iA);
            cB = orig_45e890_closest(s.bufB, s.countB, x0, y0, x1, y1, &dB, &s.startB, &iB);
            if (!cA) {
                if (cB) { *remain = dB; return ret_B((iB - s.startB) + 1); }
                *status = kRoutePartial;
                *length = 0;
                return ret_start_A();                           // LAB_0045f889
            }
            if (!cB) { *remain = dA; return ret_A((iA - s.startA) + 1); }
            if (dA != dB) {
                if (dB <= dA) { *remain = dB; return ret_B((iB - s.startB) + 1); }
                *remain = dA;
                return ret_A((iA - s.startA) + 1);
            }
            if ((iA - s.startA) < (iB - s.startB)) {            // .c:205 (disasm 0x45f6ad jae)
                *remain = dA;
                return ret_A((iA - s.startA) + 1);
            }
            *remain = dB;                                       // LAB_0045f911
            return ret_B((iB - s.startB) + 1);
        }

        // .c:215-223 waypoint = next line exit, or the target when none is left
        OrigPt wp;
        if (s.exit_count < wp_index + 1) wp = target;           // disasm 0x45ecc7 jae
        else wp = s.exits[wp_index];
        wp_index += 1;
        const uint8_t dir = orig_45e0e0_best_angle(cur.x, cur.y, next.x, next.y, &s);   // .c:224
        const uint32_t saveCountA = s.countA;                   // .c:226 local_58
        const uint32_t saveStartA = s.startA;                   // .c:227 local_4c
        const uint32_t saveCountB = s.countB;                   // .c:228 local_50
        const uint32_t saveStartB = s.startB;                   // .c:229 local_48
        uint32_t resA = 0, resB = 0;                            // local_64 / local_68
        orig_45e3b0_follow_both(map, cur.x, cur.y, wp.x, wp.y, dir, s.bufA, &s.countA, &s.startA,
                                s.bufB, &s.countB, &s.startB, x0, y0, unit, side, route_mode,
                                &resA, &resB);                  // .c:230-232
        if (resA == 2 || resB == 2) last = wp;                  // .c:233-238

        if (resA == 4 && resB == 4) {                           // .c:239-372
            bool found = false;
            uint32_t k_wp = wp_index;                           // local_60
            if (k_wp < s.exit_count) {
                const OrigPt* wpp = &s.exits[k_wp];             // piVar11 / esi
                do {
                    if (found) break;                           // .c:245 (disasm 0x45ede1)
                    // .c:246-267: count re-read every iteration (disasm 0x45eeab), so entries appended
                    // by a rewalk are scanned too.
                    for (uint32_t k = saveCountA; k < s.countA; ++k) {
                        if (s.bufA[k] == *wpp) {
                            s.countA = saveCountA;
                            s.startA = saveStartA;
                            wp = *wpp;
                            resA = orig_45e1a0_follow_wall(map, cur.x, cur.y, wp.x, wp.y, dir, s.bufA,
                                                           &s.countA, &s.startA, x0, y0, 0, unit, side,
                                                           route_mode);
                            found = true;
                            last = wp;
                        }
                    }
                    for (uint32_t k = saveCountB; k < s.countB; ++k) {   // .c:268-289
                        if (s.bufB[k] == *wpp) {
                            s.countB = saveCountB;
                            s.startB = saveStartB;
                            wp = *wpp;
                            resB = orig_45e1a0_follow_wall(map, cur.x, cur.y, wp.x, wp.y, dir, s.bufB,
                                                           &s.countB, &s.startB, x0, y0, 1, unit, side,
                                                           route_mode);
                            found = true;
                            last = wp;
                        }
                    }
                    if (found) {
                        wp_index = k_wp + 1;                    // .c:290-292
                    } else {
                        k_wp += 1;                              // .c:293-296
                        wpp += 1;
                    }
                } while (k_wp < s.exit_count);
            }
            if (!found) {                                       // .c:300-371
                uint32_t scratch28 = 0, scratch24 = 0;
                cA = orig_45e890_closest(s.bufA, s.countA, cur.x, cur.y, x1, y1, &dA, &scratch28, &iA);
                cB = orig_45e890_closest(s.bufB, s.countB, cur.x, cur.y, x1, y1, &dB, &scratch24, &iB);
                s.startA = saveStartA;                          // .c:306-307
                s.startB = saveStartB;
                if (!cA && !cB) {                               // .c:308-337
                    cA = orig_45e890_closest(s.bufA, s.countA, x0, y0, last.x, last.y, &dA, &s.startA, &iA);
                    cB = orig_45e890_closest(s.bufB, s.countB, x0, y0, last.x, last.y, &dB, &s.startB, &iB);
                    if (!cA) {
                        if (!cB) {
                            *status = kRoutePartial;
                            *length = 0;
                            return ret_start_A();               // LAB_0045f889
                        }
                        *remain = dB;
                        return ret_B((iB - s.startB) + 1);      // LAB_0045f6f6
                    }
                    if (!cB) { *remain = dA; return ret_A((iA - s.startA) + 1); }   // LAB_0045f937
                    if (dA != dB) {
                        if (dB <= dA) { *remain = dB; return ret_B((iB - s.startB) + 1); }  // f6ed
                        *remain = dA;
                        return ret_A((iA - s.startA) + 1);      // f92e
                    }
                    if ((iB - s.startB) <= (iA - s.startA)) {   // .c:333 -> f911
                        *remain = dB;
                        return ret_B((iB - s.startB) + 1);
                    }
                    *remain = dA;
                    return ret_A((iA - s.startA) + 1);
                }
                wp_index -= 1;                                  // .c:338
                bool take_B;
                if (!cA) take_B = true;                         // .c:339-344
                else if (!cB) take_B = false;                   // .c:345-350
                else if (dA == dB) take_B = !(iA <= iB);        // .c:351-357 (disasm 0x45f0bf jbe)
                else take_B = dB < dA;                          // .c:358-370 (disasm 0x45f0ed jbe)
                if (take_B) {
                    resB = 2;
                    wp = s.bufB[iB];
                    s.countB = iB + 1;
                } else {
                    resA = 2;
                    wp = s.bufA[iA];
                    s.countA = iA + 1;
                }
            }
        }

        // LAB_0045f145 (.c:374-482)
        if (resA == 2 || resB == 2) {
            uint32_t len;
            bool from_B;
            if (resA == 2) {
                if (resB == 2) {                                 // .c:376-403 (disasm 0x45f20d)
                    const uint32_t lenB = s.countB - s.startB;
                    const uint32_t lenA = s.countA - s.startA;
                    from_B = lenB < lenA;
                    len = from_B ? lenB : lenA;
                } else {
                    from_B = false;
                    len = s.countA - s.startA;
                }
            } else {
                from_B = true;
                len = s.countB - s.startB;
            }
            // rep movsd forward copies between the two distinct buffers (disasm 0x45f1d7.. / 0x45f238..)
            if (from_B) {
                for (uint32_t i = 0; i < len; ++i) s.bufA[i] = s.bufB[s.startB + i];
                s.countA = len;
                s.countB = len;
                s.startA = 0;
                s.startB = 0;
                for (uint32_t i = 0; i < len; ++i) s.bufB[i] = s.bufA[i];
            } else {
                for (uint32_t i = 0; i < len; ++i) s.bufB[i] = s.bufA[s.startA + i];
                s.countA = len;
                s.countB = len;
                s.startA = 0;
                s.startB = 0;
                for (uint32_t i = 0; i < len; ++i) s.bufA[i] = s.bufB[i];
            }
        } else {
            if (resA == 3 && resB == 3) {                       // .c:465-475 (disasm 0x45f724)
                *status = kRouteEnclosed;
                orig_45e890_closest(s.bufA, s.countA, x0, y0, x1, y1, &dA, &s.startA, &iA);
                *remain = dA;
                *length = 0;
                return ret_start_B();                           // LAB_0045f78b
            }
            // .c:476-481 "Error with route - full" (4/4) / "Problem with routefind"; then carries on
            orig_42b590_log(&s);
        }

        if (wp == target) {                                     // .c:483-496 (disasm 0x45f7a7)
            *status = kRouteReached;
            *remain = 0;
            const uint32_t lenB = s.countB - s.startB;
            const uint32_t lenA = s.countA - s.startA;
            if (lenA <= lenB) return ret_A(lenA);
            return ret_B(lenB);
        }
        ray = wp;                                               // .c:497 -> loop to .c:76
    }
}

// ---------------------------------------------------------------------------------------------
// 0x45f970: for i = 0.. (i < n, i < 12): find the first later j with path[j] == path[i]; remove
// path[i..j-1] by moving path[0..i-1] up to just before j; return the new start &path[j-i].
// (disasm 0x45f970-0x45fa07)
// ---------------------------------------------------------------------------------------------
OrigPt* orig_45f970_remove_loops(int cx, int cy, OrigPt* path, uint32_t* n) {
    (void)cx; (void)cy;
    const uint32_t cnt = *n;
    if (cnt < 2) return path;                                   // .c:26
    for (uint32_t i = 0; i < cnt;) {
        for (uint32_t j = i + 1; j < cnt; ++j) {
            if (path[i] == path[j]) {
                *n = (i - j) + cnt;                             // .c:35
                for (uint32_t k = i; k != 0; --k) path[j - (i - k) - 1] = path[k - 1];   // .c:40-46
                return path + (j - i);                          // .c:38/47
            }
        }
        i += 1;
        if (0xb < i) return path;                               // .c:53-55
    }
    return path;
}

// ---------------------------------------------------------------------------------------------
// 0x45fa10 (disasm 0x45fa10-0x45faf5): if path[1] is next to the unit, drop path[0]. Then for up
// to 12 positions i: if path[i] is next to path[i+2], delete path[i+1] by shifting path[start..i] up
// one slot (start moves up). After a delete the scan does NOT re-test the same i (it advances).
// ---------------------------------------------------------------------------------------------
OrigPt* orig_45fa10_drop_corners(int cx, int cy, OrigPt* path, uint32_t* n) {
    if (*n < 3) return path;                                    // disasm 0x45fa1a ja
    uint32_t start = 0;                                         // ecx (index into path)
    if (iabs(cx - path[1].x) < 2 && iabs(cy - path[1].y) < 2) {   // .c:27-37 (param_3[2], param_3[3])
        *n = *n - 1;
        start = 1;
        if (*n < 3) return path + start;
    }
    uint32_t a = start;                                         // esi
    uint32_t b = start + 2;                                     // ebx
    uint32_t iter = 0;
    for (;;) {
        if (iabs(path[a].x - path[b].x) < 2 && iabs(path[a].y - path[b].y) < 2) {   // .c:44-47
            for (uint32_t e = a + 1; e-- > start;) path[e + 1] = path[e];   // disasm 0x45faa1-0x45fab2
            start += 1;
            *n = *n - 1;
            if (*n < 3) return path + start;
        }
        b += 1;
        a += 1;
        if (static_cast<int32_t>(*n) <= static_cast<int32_t>(b - start)) return path + start;   // jge
        iter += 1;
        if (0xc <= iter) return path + start;
    }
}

// ---------------------------------------------------------------------------------------------
// 0x45fb00 (disasm 0x45fb00-0x45fcb1): turn a 2-cell straight-then-diagonal into a diagonal-first
// move when the cut corner is usable (routeMode 0 is pushed, disasm 0x45fb5d push 0).
// First for (unit, path[0], path[1]), then for (path[i], path[i+1], path[i+2]), i < 12.
// ---------------------------------------------------------------------------------------------
OrigPt* orig_45fb00_straighten(const OrigPathMap& map, int cx, int cy, int unit, uint32_t side,
                               OrigPt* p, uint32_t n, bool* changed) {
    *changed = false;
    if (n < 2) return p;                                        // .c:25
    const int32_t dx = cx - p[1].x;
    if (iabs(dx) == 2 && cy == p[1].y && cy != p[0].y) {        // .c:29-40
        const int tx = (cx < p[0].x) ? cx + 1 : cx - 1;
        if (!orig_45d990_can_use(map, tx, cy, unit, side, 0)) goto loop;
        p[0].y = cy;
        *changed = true;
    } else {
        if (dx != 0 || iabs(cy - p[1].y) != 2 || cx == p[0].x) goto loop;   // .c:42-44
        const int ty = (cy < p[0].y) ? cy + 1 : cy - 1;
        if (!orig_45d990_can_use(map, cx, ty, unit, side, 0)) goto loop;
        p[0].x = cx;
        *changed = true;
    }
loop:
    if (2 < n) {                                                // .c:57-95
        for (uint32_t i = 0;;) {
            OrigPt& a = p[i];
            OrigPt& m = p[i + 1];
            const OrigPt& b = p[i + 2];
            const int32_t ddx = a.x - b.x;
            if (iabs(ddx) == 2 && a.y == b.y && a.y != m.y) {   // .c:64-77
                const int tx = (a.x < m.x) ? a.x + 1 : a.x - 1;
                if (orig_45d990_can_use(map, tx, a.y, unit, side, 0)) {
                    m.y = a.y;
                    *changed = true;
                }
            } else if (ddx == 0 && iabs(a.y - b.y) == 2 && a.x != m.x) {   // .c:78-90
                const int ty = (a.y < m.y) ? a.y + 1 : a.y - 1;            // disasm 0x45fc7f jl
                if (orig_45d990_can_use(map, a.x, ty, unit, side, 0)) {
                    m.x = a.x;
                    *changed = true;
                }
            }
            if (static_cast<int32_t>(n) <= static_cast<int32_t>(i + 3)) break;   // disasm 0x45fc3f jge
            i += 1;
            if (0xc <= i) break;
        }
    }
    return p;
}

// ---------------------------------------------------------------------------------------------
// 0x45fcc0 (disasm 0x45fcc0-0x45fd33): repeat 0x45f970 until the count stops changing; then repeat
// {0x45fa10; 0x45fb00} until neither the count changed nor 0x45fb00 changed anything. Returns eax of
// the last 0x45fb00 call.
// ---------------------------------------------------------------------------------------------
OrigPt* orig_45fcc0_smooth_route(const OrigPathMap& map, int cx, int cy, int unit, uint32_t side,
                                 OrigPt* path, uint32_t* n, int8_t route_mode) {
    (void)route_mode;  // pushed to 0x45fb00 as its 8th argument, never read there
    bool changed = false;
    uint32_t before;
    do {
        before = *n;
        path = orig_45f970_remove_loops(cx, cy, path, n);
    } while (before != *n);
    do {
        before = *n;
        OrigPt* q = orig_45fa10_drop_corners(cx, cy, path, n);
        path = orig_45fb00_straighten(map, cx, cy, unit, side, q, *n, &changed);
    } while (before != *n || changed);
    return path;
}

// ---------------------------------------------------------------------------------------------
// 0x4936a0.c:228-296 (+ :316-325) "fresh route" block.
// ---------------------------------------------------------------------------------------------
void orig_4936a0_fresh_route(const OrigPathMap& map, OrigPathScratch& s, OrigUnitRoute& r, int unit,
                             uint32_t side, uint32_t unit_seq) {
    const uint32_t bfx = r.from_x, bfy = r.from_y;             // .c:42-45
    uint8_t status = kRoutePartial;
    uint32_t remain = 0, len = 0;                               // local_c / local_14
    const int8_t mode = static_cast<int8_t>(r.route_mode);      // .c:59 cVar3
    OrigPt* path = orig_45eaf0_find_route(map, s, bfx, bfy, r.dest_x, r.dest_y, unit, side, &status,
                                          &remain, &len, mode);                         // .c:228
    path = orig_45fcc0_smooth_route(map, bfx, bfy, unit, side, path, &len,
                                    static_cast<int8_t>(r.route_mode));                 // .c:230-231
    uint32_t nx = static_cast<uint32_t>(path[0].x);             // .c:232-233
    uint32_t ny = static_cast<uint32_t>(path[0].y);
    const OrigPt* store_from = path + 1;                        // puVar11 + 3 (int*) = path[1]
    bool go_check = false;
    if (status == kRouteReached) {                              // .c:234-235
        if (len != 0) go_check = true;
    } else if (len != 0) {                                      // .c:246
        go_check = true;
    } else {                                                    // .c:247-266
        const uint8_t rm = static_cast<uint8_t>(r.route_mode + 1);
        r.route_mode = rm;
        r.wait78 = static_cast<uint16_t>((unit_seq & 7u) + 8u);
        bool give_up = false;
        if (rm < 4) {
            nx = bfx;
            ny = bfy;
            if (rm == 3 && map.tmpl_primary_weapon(unit) == -1) give_up = true;   // .c:253-254
        } else {
            give_up = true;
        }
        if (give_up) {                                          // LAB_00493c73 (.c:258-266)
            r.step_count = 0;
            r.route_mode = 0;
            r.dest_x = static_cast<uint8_t>(bfx);
            r.dest_y = static_cast<uint8_t>(bfy);
            r.wait78 = static_cast<uint16_t>((unit_seq & 0xfu) + 0x50u);
            nx = bfx;
            ny = bfy;
        }
    }
    if (go_check) {                                             // LAB_00493c99 (.c:237-243)
        if (!orig_45d990_can_use(map, path[0].x, path[0].y, unit, side, 0, &s)) {
            store_from = path;                                  // puVar11 -= 2 ints
            len += 1;
            nx = bfx;
            ny = bfy;
        }
    }
    r.len76 = static_cast<uint16_t>(len);                       // .c:269 (disasm 0x493cd4 mov word)
    if (len != 0) {                                             // .c:270-296; 0x4eb008 == 1 skips :271-278
        uint32_t n = len - 1;
        if (0xb < n) n = 0xc;                                   // unsigned (disasm 0x493d07 jb)
        r.step_count = static_cast<uint8_t>(n);
        const uint32_t cnt = n & 0xffu;
        for (uint32_t i = 0; i < cnt; ++i) {
            // +0x5b + count - i  ->  step_x[count - 1 - i]; first stored = next-after-next
            r.step_x[cnt - 1 - i] = static_cast<uint8_t>(store_from[i].x);
            r.step_y[cnt - 1 - i] = static_cast<uint8_t>(store_from[i].y);
        }
        // .c:297-314 debug validation / 0x493590 route drawing: off (0x4eb008 == 1, 0x7984d0 == 0)
    }
    // .c:316-322 adjacency check only logs. .c:324-325:
    r.to_x = static_cast<uint8_t>(nx);
    r.to_y = static_cast<uint8_t>(ny);
}

// ---------------------------------------------------------------------------------------------
// 0x4936a0.c:96-133 detour block (caller guarantees: stored next blocked in routeMode 0 and in the
// unit's routeMode). Returns true when the original jumps to LAB_00493b5e.
// ---------------------------------------------------------------------------------------------
bool orig_4936a0_detour_route(const OrigPathMap& map, OrigPathScratch& s, OrigUnitRoute& r, int unit,
                              uint32_t side) {
    if (r.route_mode == 0) {                                    // .c:96
        uint8_t status = kRoutePartial;
        uint32_t remain = 0, len = 0;
        OrigPt* path = orig_45eaf0_find_route(map, s, r.from_x, r.from_y, r.dest_x, r.dest_y, unit, side,
                                              &status, &remain, &len, 0);   // .c:97-98
        if (status == kRouteReached) {                          // .c:99
            path = orig_45fcc0_smooth_route(map, r.from_x, r.from_y, unit, side, path, &len, 0);   // .c:100
            if (static_cast<int32_t>(len) < static_cast<int32_t>(r.len76 + 10u)) {   // disasm 0x4938ca jge
                uint32_t n = len - 1;                           // .c:103
                r.route_mode = 0;
                r.len76 = static_cast<uint16_t>(len);
                if (0xb < n) n = 0xc;
                r.step_count = static_cast<uint8_t>(n);
                const uint32_t cnt = n & 0xffu;
                for (uint32_t i = 0; i < cnt; ++i) {            // disasm 0x4938f6: from path[0]
                    r.step_x[cnt - 1 - i] = static_cast<uint8_t>(path[i].x);
                    r.step_y[cnt - 1 - i] = static_cast<uint8_t>(path[i].y);
                }
            } else {
                r.route_mode = 1;                               // .c:128
            }
            return true;                                        // .c:130
        }
    }
    r.step_count = 0;                                           // .c:134
    return false;
}

}  // namespace origpath

// =============================================================================================
// GameWorldPathMap — answers OrigPathMap from our GameWorld. Known mismatches are marked [GAP].
// =============================================================================================
namespace {

// blockFrom; a unit at rest that was placed by code outside the movement core has not been re-seated
// yet (orig_reseat_at_rest), so its square is the one of its position.
int bf_x_of(const UnitEntity& u) {
    if ((u.uflags & 0x10000000u) != 0 || u.move_steps != 0) return u.bf_x;
    return (u.x_fp >> 16) / 32;
}
int bf_y_of(const UnitEntity& u) {
    if ((u.uflags & 0x10000000u) != 0 || u.move_steps != 0) return u.bf_y;
    return (u.y_fp >> 16) / 32;
}

bool unit_on_blocks(const UnitEntity& u, int x, int y, bool* via_block_to) {
    // +0x4a/+0x4b blockFrom, or +0x4c/+0x4d blockTo while +0x08 & 0x10000000 (0x4a5200.c:16-19),
    // kept by the ported MoveUnit (orig_move.cpp).
    if (bf_x_of(u) == x && bf_y_of(u) == y) { *via_block_to = false; return true; }
    if ((u.uflags & 0x10000000u) != 0 && u.bt_x == x && u.bt_y == y) { *via_block_to = true; return true; }
    return false;
}

}  // namespace

GameWorldPathMap::GameWorldPathMap(const GameWorld& world, const GameData& gd) : world_(world), gd_(gd) {}

// 0x8d9e20.c:268 -> 0x8e71a0(0x11, 5, ...) (orig_events.cpp); unchanged result without a hook block 17.
uint32_t GameWorldPathMap::hook_can_use_square(uint32_t result, int x, int y, uint32_t side, int16_t obj_index) const {
    if (!origevents::hook_registered(world_, 0x11)) return result;
    return static_cast<uint32_t>(origevents::orig_8e71a0_hook(const_cast<GameWorld&>(world_), gd_, nullptr, 0x11, 5,
                                                              static_cast<int32_t>(result), x, y,
                                                              static_cast<int32_t>(side), obj_index));
}

int GameWorldPathMap::map_width() const { return world_.mission.width; }
int GameWorldPathMap::map_height() const { return world_.mission.height; }

uint32_t GameWorldPathMap::tile_flags(int x, int y) const {
    // [GAP resolved] MapTile::oflags is the original CTile word, written only by the ported original
    // writers in orig_map.cpp (building occupy 0x44dbd0/0x44df60, unit tile data 0x45593e/0x494260/
    // 0x44e120/0x46d2e0, setup 0x8d5fb0, spice, concrete, crates). No synthesis here any more.
    // [GAP resolved] infantry slot bits: our sub-slot k sits at kInfSubSlotX/Y[k], which equal the
    // original slot tables 0x4c93e8 (ModelAddUnit) and 0x4d7028 (MoveUnit) entry for entry
    // ({16,21},{23,14},{23,26},{7,26},{7,14}), so bit 0x20 << sub_slot is the original bit.
    // [GAP resolved] building tiles carry the side written by 0x44dbd0.c:91 (and keep it after
    // 0x44df60, which never clears bits 0..2); a vehicle on a ramp overwrites it (0x494260.c:242-245).
    // Still open: oflags is updated once per tick (end of GameWorld::step / rebuild_occupancy), not
    // inside each unit's update as the original does; see orig_map.cpp.
    if (x < 0 || y < 0 || x >= world_.mission.width || y >= world_.mission.height) return 0;
    return world_.mission.at(x, y).oflags;
}

uint8_t GameWorldPathMap::side_relation(uint8_t a, uint8_t b) const {
    // mission.diplomacy is loaded as 0 friendly / 1 hostile / 2 neutral, the same byte the original
    // keeps at 0x798830. The closure only tests != 0, so neutral counts like hostile.
    return world_.mission.diplomacy[a & 7u][b & 7u];
}

namespace {
const UnitTemplate* tmpl_of(const GameWorld& w, const GameData& gd, int unit) {
    const auto* u = w.find_unit(unit);
    if (!u || u->type >= gd.units.size()) return nullptr;
    return &gd.units[u->type];
}
}  // namespace

int8_t GameWorldPathMap::tmpl_terrain_class(int unit) const {
    const auto* t = tmpl_of(world_, gd_, unit);
    return t ? static_cast<int8_t>(t->terrain_restriction) : 0;
}
uint8_t GameWorldPathMap::tmpl_crushes(int unit) const {
    const auto* t = tmpl_of(world_, gd_, unit);
    return t ? t->can_crush_infantry : 0;
}
uint8_t GameWorldPathMap::tmpl_is_infantry(int unit) const {
    const auto* t = tmpl_of(world_, gd_, unit);
    return t ? t->is_infantry : 0;
}
uint8_t GameWorldPathMap::tmpl_behavior(int unit) const {
    const auto* t = tmpl_of(world_, gd_, unit);
    return t ? t->behavior : 0;
}
int8_t GameWorldPathMap::tmpl_primary_weapon(int unit) const {
    const auto* t = tmpl_of(world_, gd_, unit);
    return t ? t->primary_weapon : -1;
}

int32_t GameWorldPathMap::unit_state(int unit) const {
    // [GAP] UnitEntity::st is the partly ported +0x10; most of our logic still runs on `order`.
    const auto* u = world_.find_unit(unit);
    return u ? static_cast<int32_t>(u->st) : 0;
}
uint8_t GameWorldPathMap::unit_block_from_x(int unit) const {
    const auto* u = world_.find_unit(unit);
    return u ? static_cast<uint8_t>(bf_x_of(*u)) : 0;
}
uint8_t GameWorldPathMap::unit_block_from_y(int unit) const {
    const auto* u = world_.find_unit(unit);
    return u ? static_cast<uint8_t>(bf_y_of(*u)) : 0;
}
int16_t GameWorldPathMap::unit_target_index(int unit) const {
    // [GAP] original +0x0c is a per-side object index; we hand out our global entity id.
    const auto* u = world_.find_unit(unit);
    return (u && u->target_entity_id != 0) ? static_cast<int16_t>(u->target_entity_id) : int16_t(-1);
}
int8_t GameWorldPathMap::unit_target_side(int unit) const {
    const auto* u = world_.find_unit(unit);
    if (!u || u->target_entity_id == 0) return -1;
    if (const auto* tu = world_.find_unit(u->target_entity_id)) return static_cast<int8_t>(tu->side);
    if (const auto* tb = world_.find_building(u->target_entity_id)) return static_cast<int8_t>(tb->side);
    return -1;
}
int16_t GameWorldPathMap::unit_repair_pad_index(int unit) const {
    // [GAP] original keeps the pad in its own field +0x5a; we only have target_entity_id while the
    // order is RepairAtPad.
    const auto* u = world_.find_unit(unit);
    if (!u || u->order != UnitOrder::RepairAtPad || u->target_entity_id == 0) return -1;
    return static_cast<int16_t>(u->target_entity_id);
}
int16_t GameWorldPathMap::unit_object_index(int unit) const {
    return static_cast<int16_t>(unit);
}

bool GameWorldPathMap::building_covers(uint8_t side, int16_t index, uint8_t x, uint8_t y) const {
    if (index == -1) return false;                              // 0x4a4740: 0xffff -> NULL
    const auto* b = world_.find_building(index);
    if (!b || !b->alive || (b->side & 7u) != (side & 0xffu) || b->type >= gd_.buildings.size()) return false;
    // 0x4a5570: inside the +0x16..+0x19 box and bit (row*4+col) of template +0x54 set.
    // [GAP] we assume the box is tile_x..tile_x+3 / tile_y..tile_y+3 clipped by the mask itself.
    const int dx = static_cast<int>(x) - b->tile_x;
    const int dy = static_cast<int>(y) - b->tile_y;
    if (dx < 0 || dy < 0 || dx > 3 || dy > 3) return false;
    return (gd_.buildings[b->type].impassable_mask & (1u << (dy * 4 + dx))) != 0;
}

bool GameWorldPathMap::target_unit_on(uint8_t side, int16_t index, int8_t x, int8_t y) const {
    if (index == -1) return false;
    const auto* u = world_.find_unit(index);
    if (!u || !u->alive || (u->side & 7u) != (side & 7u) || u->type >= gd_.units.size()) return false;
    bool via_to = false;
    if (!unit_on_blocks(*u, static_cast<uint8_t>(x), static_cast<uint8_t>(y), &via_to)) return false;
    const uint8_t beh = gd_.units[u->type].behavior;
    if (beh == 2 || beh == 8 || beh == 9 || beh == 10 || beh == 5) return false;
    // +0x08 & 0x400140: 0x100 = carried (our airlifted); see mission.h UnitEntity::uflags
    return !u->airlifted && (u->uflags & 0x400040u) == 0;
}

bool GameWorldPathMap::tile_unit_is_moving(int x, int y) const {
    // 0x4a5270 picks: vehicle tile (0x8) -> first non-infantry unit of the tile's side whose
    // blockFrom/blockTo is here; infantry tile (0x3e0) -> the infantry of that side nearest (|dx|+|dy|,
    // strict <, start 0x800) to pixel (x*32, y*32).
    // [GAP] original walks the side's linked list (+0x7c); we walk mission.units in vector order.
    const uint32_t f = tile_flags(x, y);
    if ((f & 0x3f8u) == 0) return false;
    const uint8_t tside = static_cast<uint8_t>(f & 7u);
    const UnitEntity* pick = nullptr;
    if ((f & 8u) != 0) {
        for (const auto& u : world_.mission.units) {
            if (!u.alive || u.airlifted || (u.side & 7u) != tside || u.type >= gd_.units.size()) continue;
            const auto& t = gd_.units[u.type];
            if (t.is_infantry != 0) continue;
            if (t.behavior == 2 || t.behavior == 8 || t.behavior == 9 || t.behavior == 10 || t.behavior == 5)
                continue;
            bool via_to = false;
            if (!unit_on_blocks(u, x, y, &via_to)) continue;
            pick = &u;
            break;
        }
    } else if ((f & 0x3e0u) != 0) {
        uint32_t best = 0x800;
        for (const auto& u : world_.mission.units) {
            if (!u.alive || u.airlifted || (u.side & 7u) != tside || u.type >= gd_.units.size()) continue;
            if (gd_.units[u.type].is_infantry == 0) continue;
            bool via_to = false;
            if (!unit_on_blocks(u, x, y, &via_to)) continue;
            const uint32_t d = origpath::uabs((u.y_fp >> 16) - (y << 5)) + origpath::uabs((u.x_fp >> 16) - (x << 5));
            if (d < best) {
                best = d;
                pick = &u;
            }
        }
    }
    if (!pick) return false;
    // 0x49e140: +0x4f (steps left) || +0x74 (stored route) || state == 7
    return pick->move_steps != 0 || pick->path_len74 != 0 || pick->st == OrigState::Move;
}

}  // namespace d2k
