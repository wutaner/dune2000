// orig_states.cpp — remaining ground-unit states of UpdateUnit 0x497b90 (roadmap 6b).
// "x.c:N" = absolute line number of re/decompiled/functions/x.c; "disasm A" = tools/re_map/disasm.py at A.
// See orig_states.h for the function list and the data-model bridge.
#include "game/orig_states.h"

#include "game/orig_air.h"
#include "game/orig_building.h"

#include "game/orig_combat.h"
#include "game/orig_map.h"
#include "game/orig_move.h"
#include "game/world.h"

#include <algorithm>
#include <cstdlib>
#include <string>

namespace d2k {
namespace origstates {

namespace {

inline int iabs(int v) { return v < 0 ? -v : v; }
// (v + ((v >> 31) & 0xffff)) >> 16: the original's signed 16.16 -> pixel conversion (toward zero).
inline int px(int32_t v) { return (v + ((v >> 31) & 0xffff)) >> 16; }
// pixel -> square with the original's (p + ((p >> 31) & 0x1f)) >> 5.
inline int sq(int p) { return (p + ((p >> 31) & 0x1f)) >> 5; }

inline UnitEntity& U(GameWorld& w, int ui) { return w.mission.units[static_cast<size_t>(ui)]; }

uint32_t tile_word(const MissionState& m, int x, int y) {
    if (x < 0 || y < 0 || x >= m.width || y >= m.height) return 0u;
    return m.at(x, y).oflags;
}

int move_unit(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    return origmove::orig_494260_move_unit(w, gd, audio, ui);
}

bool set_state(GameWorld& w, const GameData& gd, UnitEntity& u, uint8_t ns) { return w.set_unit_state(u, ns, gd); }

// Template +0x5c (0x6dc59c) behaviour of a building; 0xff when out of range.
uint8_t bbeh(const GameData& gd, const BuildingEntity& b) {
    return (b.type < gd.buildings.size()) ? gd.buildings[b.type].behavior : uint8_t(0xff);
}

// Building pixel position +0x00/+0x04: x = square * 32, y = square * 32 + template +0x86 (PlaceBuilding
// 0x4563ef.c:91-96). Derived from the square so that buildings made by our code without x_fp agree.
inline int bpx(const BuildingEntity& b) { return b.tile_x * 32; }
inline int bpy(const GameData& gd, const BuildingEntity& b) { return b.tile_y * 32 + static_cast<int>(gd.buildings[b.type].y_pixel_offset); }

// Dock square of a building: ((x >> 5) + tmpl +0x60, ((y - tmpl +0x86) >> 5) + tmpl +0x61), byte arithmetic
// (0x497b90.c:841-851 and the same lines in states 0xc / 0xd / 0x18).
void dock_square(const GameData& gd, const BuildingEntity& b, uint8_t* ox, uint8_t* oy) {
    const auto& bt = gd.buildings[b.type];
    const int yy = bpy(gd, b) - static_cast<int>(bt.y_pixel_offset);
    *ox = static_cast<uint8_t>(sq(bpx(b)) + bt.raw_60[0]);
    *oy = static_cast<uint8_t>(sq(yy) + bt.raw_60[1]);
}

// Explosion through 0x456df0(side, type, x, y, 0, 0, 0, 0, 0) at pixel (x, y).
void explosion(GameWorld& w, const GameData& gd, AudioEngine* audio, int type, uint8_t side, int x, int y) {
    w.spawn_explosion(type, side, x << 16, y << 16, gd, audio);
}

// Our mirror of +0x58 for the order layer / renderer / AI.
void mirror_refinery(GameWorld& w, UnitEntity& u) {
    const int bi = orig_4a4740_building(w, u.side & 7u, u.ref58);
    u.home_refinery_id = (bi >= 0) ? w.mission.buildings[static_cast<size_t>(bi)].id : 0;
}

// LAB_004999dd / LAB_0049a781 (0x497b90.c:874-901; state 0x18 :1509-1516): a far destination with no
// step in progress asks for a carryall (0x8daa40 + 0x46cd00, orig_air.cpp) and waits in state 0x12.
void carryall_check(GameWorld& w, const GameData& gd, int ui, int32_t limit) {
    UnitEntity& u = U(w, ui);
    if (!u.alive) return;
    const int dx = static_cast<int>(u.bf_x) - static_cast<int>(u.dest_x);
    const int dy = static_cast<int>(u.bf_y) - static_cast<int>(u.dest_y);
    const int d2 = dx * dx + dy * dy;
    if (d2 <= limit) return;                                          // :876 limit < d2 / :1513 d2 <= limit -> break
    if (static_cast<uint8_t>(u.move_steps) != 0 || (u.uflags & 0x10000000u) != 0) return;   // :877-878 / :1509-1511
    const int slot = origair::orig_8daa40_free_slot(w, gd, u);        // :882-884
    if (slot == -1) return;
    // :885-891 0x46cd00(unit, index, slot, 100, state), then SetState(0x12)
    if (origair::orig_46cd00_add_to_queue(w, u, slot, 100, u.st)) set_state(w, gd, U(w, ui), OrigState::WaitCarryall);
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// Buildings by object index
// ---------------------------------------------------------------------------------------------
int orig_4a4740_building(const GameWorld& w, uint8_t side, uint16_t index) {
    if (index == 0xFFFFu) return -1;                                  // 0x4a4740.c:10-12
    if (w.side_present[side & 7u] == 0) return -1;                    // .c:16-17 CSide +0x24250 (0x7bcac0) == 0
    const auto& bs = w.mission.buildings;
    for (size_t i = 0; i < bs.size(); ++i) {
        const auto& b = bs[i];
        // .c:16-21: the object of `side` at `index` exists and is a building (+0x90 == 2)
        if (b.alive && b.obj_index == index && b.obj_pool_side == (side & 7u) && (b.side & 7u) == (side & 7u)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

uint16_t building_object_index(const GameWorld& w, int building_id) {
    if (building_id == 0) return 0xFFFFu;
    const BuildingEntity* b = w.find_building(building_id);
    if (!b || !b->alive) return 0xFFFFu;
    return b->obj_index;
}

int orig_4a5f80_nearest_building(const GameWorld& w, const GameData& gd, uint8_t x, uint8_t y, uint8_t side,
                                 uint8_t behaviour, uint8_t* out_x, uint8_t* out_y) {
    int pick = -1;
    uint16_t best = 0x4000;                                           // 0x4a5f80.c:16
    const auto& bs = w.mission.buildings;
    for (size_t i = 0; i < bs.size(); ++i) {                          // .c:18 side building list in order
        const auto& b = bs[i];
        if (!b.alive || (b.side & 7u) != (side & 7u) || bbeh(gd, b) != behaviour) continue;   // .c:19
        const auto& bt = gd.buildings[b.type];
        // +0x18/+0x19: largest column / row of the occupy mask (template +0x54), 0x4563ef.c:98-118
        int bx = b.tile_x, by = b.tile_y;
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) {
                if ((bt.impassable_mask & (1u << (r * 4 + c))) == 0) continue;
                bx = std::max(bx, b.tile_x + c);
                by = std::max(by, b.tile_y + r);
            }
        }
        const int d = iabs(static_cast<int>(static_cast<uint8_t>(by)) - y) + iabs(static_cast<int>(static_cast<uint8_t>(bx)) - x);
        if (static_cast<uint16_t>(d) < best) {                        // .c:20-23 (ushort compare)
            *out_x = static_cast<uint8_t>(b.tile_x + bt.raw_60[0]);   // .c:24-27 +0x16/+0x17 + template +0x60/+0x61
            *out_y = static_cast<uint8_t>(b.tile_y + bt.raw_60[1]);
            best = static_cast<uint16_t>(d);
            pick = static_cast<int>(i);
        }
    }
    return pick;
}

bool orig_4a47f0_adjacent_square(const GameData& gd, int ux_px, int uy_px, const BuildingEntity& b, int* out_x,
                                 int* out_y) {
    const auto& bt = gd.buildings[b.type];
    const int bx = static_cast<int16_t>(sq(bpx(b)));                                 // 0x4a47f0.c:27-31
    const int by = static_cast<int16_t>(sq(bpy(gd, b) - static_cast<int>(bt.y_pixel_offset)));
    const int ux = static_cast<int16_t>(static_cast<uint32_t>(ux_px) >> 5);
    const int uy = static_cast<int16_t>(static_cast<uint32_t>(uy_px) >> 5);
    uint32_t bit = 1;
    for (int r = 0; r < 4; ++r) {                                     // .c:26-50 rows, then columns
        for (int c = 0; c < 4; ++c) {
            if ((bt.impassable_mask & bit) != 0 && iabs(ux - bx - c) < 2 && iabs(uy - by - r) < 2) {
                *out_x = bx + c;
                *out_y = by + r;
                return true;
            }
            bit <<= 1;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------------------------
// Spice search
// ---------------------------------------------------------------------------------------------
bool orig_44d970_thick_neighbour(const MissionState& m, uint8_t* x, uint8_t* y) {
    const int cx = *x, cy = *y;
    const uint32_t s = tile_word(m, cx, cy) & 0x700000u;
    if (s == 0x300000u || s == 0x400000u) return false;               // 0x44d970.c:19-23
    const int x0 = std::max(0, cx - 1);                               // .c:24-27
    const int x1 = std::min(static_cast<int>(m.width), cx + 2);       // .c:28-31
    const int y0 = std::max(0, cy - 1);                               // .c:32-35
    const int y1 = std::min(static_cast<int>(m.height), cy + 2);      // .c:36-39
    bool found = false;
    for (int yy = y0; yy < y1; ++yy) {                                // .c:41-56 rows, then columns
        for (int xx = x0; xx < x1; ++xx) {
            // > 0x2fffff, and not the square currently held in *x/*y (after a match: the match)
            if ((tile_word(m, xx, yy) & 0x700000u) > 0x2fffffu && (xx != *x || yy != *y)) {
                *x = static_cast<uint8_t>(xx);
                *y = static_cast<uint8_t>(yy);
                found = true;
            }
        }
    }
    return found;
}

bool orig_44d760_find_spice(const GameWorld& w, const GameData& gd, const UnitEntity& u, uint8_t* ox, uint8_t* oy) {
    const MissionState& m = w.mission;
    const int lx = static_cast<uint8_t>(u.saved_goal_tx), ly = static_cast<uint8_t>(u.saved_goal_ty);   // +0x50/+0x51
    if ((tile_word(m, lx, ly) & 0x700000u) != 0) {                    // 0x44d760.c:24-29
        *ox = static_cast<uint8_t>(lx);
        *oy = static_cast<uint8_t>(ly);
        return true;
    }
    // .c:30-40: tie-break origin = the refinery +0x58 (pixel position >> 5, y not corrected), else +0x50
    int rx = lx, ry = ly;
    const int bi = orig_4a4740_building(w, u.side & 7u, u.ref58);
    if (bi >= 0 && bbeh(gd, w.mission.buildings[static_cast<size_t>(bi)]) == 4) {
        const auto& b = w.mission.buildings[static_cast<size_t>(bi)];
        rx = sq(bpx(b));
        ry = sq(bpy(gd, b));
    }
    const int W = m.width, H = m.height;
    int best = W + H;                                                 // .c:23 local_10
    int best2 = W + H;                                                // iVar3
    for (int yy = 0; yy < H; ++yy) {                                  // .c:41-80
        for (int xx = 0; xx < W; ++xx) {
            const uint32_t f = tile_word(m, xx, yy);
            if ((f & 0x700000u) == 0 || (f & 0x3f8u) != 0) continue;  // spice, no unit or building mark
            const int d = iabs(ly - yy) + iabs(lx - xx);              // from the last harvested square
            const int d2 = iabs(rx - xx) + iabs(ry - yy);             // from the refinery
            if (d < best || (d == best && d2 < best2)) {
                best = d;
                best2 = d2;
                *ox = static_cast<uint8_t>(xx);
                *oy = static_cast<uint8_t>(yy);
            }
        }
    }
    if (best < H + W) {                                               // .c:82-85
        orig_44d970_thick_neighbour(m, ox, oy);
        return true;
    }
    return false;
}

bool orig_49e290_free_square_near(const MissionState& m, uint8_t side, uint8_t* x, uint8_t* y) {
    const int y0 = std::max(0, static_cast<int>(*y) - 1);             // 0x49e290.c:15-17
    const int y1 = std::min(static_cast<int>(m.height), static_cast<int>(*y) + 2);
    const int x0 = std::max(0, static_cast<int>(*x) - 1);             // .c:21-23
    const int x1 = std::min(static_cast<int>(m.width), static_cast<int>(*x) + 2);
    bool found = false;
    for (int yy = y0; yy < y1; ++yy) {                                // .c:27-45: free square with 0x2000
        for (int xx = x0; xx < x1; ++xx) {
            const uint32_t f = tile_word(m, xx, yy);
            if ((f & 0x3f8u) == 0 && (f & 0x2000u) != 0) {
                *x = static_cast<uint8_t>(xx);
                *y = static_cast<uint8_t>(yy);
                found = true;
            }
        }
    }
    if (found) return true;
    for (int yy = y0; yy < y1; ++yy) {                                // .c:49-66: own unit square, not a building
        for (int xx = x0; xx < x1; ++xx) {
            const uint32_t f = tile_word(m, xx, yy);
            if ((f & 7u) == (side & 0xffu) && (f & 0x3f8u) != 0x10u && (f & 0x2000u) != 0) {
                *x = static_cast<uint8_t>(xx);
                *y = static_cast<uint8_t>(yy);
            }
        }
    }
    return false;
}

// ---------------------------------------------------------------------------------------------
// Infantry animation 0x494050 / 0x4940d0 (frame table 0x4e9530: {first, last} per action, read from
// the binary: {0,0} {1,6} {7,11} {12,12} {13,13} {14,16} {17,21} {12,12} {7,11} {22,33} {22,29} x6)
// ---------------------------------------------------------------------------------------------
namespace {
constexpr uint8_t kActFirst[16] = {0, 1, 7, 12, 13, 14, 17, 12, 7, 22, 22, 22, 22, 22, 22, 22};
constexpr uint8_t kActLast[16] = {0, 6, 11, 12, 13, 16, 21, 12, 11, 33, 29, 29, 29, 29, 29, 29};
}  // namespace

void orig_494050_set_action(UnitEntity& u, const GameData& gd, int action) {
    if (u.type >= gd.units.size() || gd.units[u.type].is_infantry == 0) return;   // 0x494050.c:6
    const int cur = u.inf_act20;
    if (action != 0 || (cur < 0xe && ((cur != 2 && cur != 6) || u.target_entity_id == 0))) {   // .c:7-9
        u.inf_act20 = static_cast<uint8_t>(action);
        if (u.prone && action < 3) u.inf_act20 = static_cast<uint8_t>(u.inf_act20 + 4);       // .c:11-13
        const int a = u.inf_act20 & 0xf;
        if (u.f1e < kActFirst[a] || kActLast[a] < u.f1e) u.f1e = kActFirst[a];               // .c:14-18
    }
}

void orig_4940d0_infantry_anim(GameWorld& w, UnitEntity& u, const GameData& gd) {
    if (u.type >= gd.units.size() || gd.units[u.type].is_infantry == 0) return;   // 0x4940d0.c:7
    u.f25 = static_cast<uint8_t>(u.f25 + 1);
    if (u.f25 <= 2) return;                                           // .c:8 (2 < ++f25)
    u.f25 = 0;                                                        // .c:11
    const int act = u.inf_act20 & 0xf;
    u.f1e = static_cast<uint8_t>(u.f1e + 1);                          // .c:10-12
    if (u.f1e >= kActFirst[act] && u.f1e <= kActLast[act]) return;    // .c:13-14
    if (act > 8 && act < 0xe) {                                       // .c:15-18 death animation: hold
        u.f1e = kActLast[act];
        return;
    }
    if (u.ticks_since_attacked == 0) {                                // .c:19-24 (+0x2a)
        if (w.sim_rand() % 5u == 0) {                                 // 0x354
            u.prone = true;
            u.inf_act20 = 4;
        }
    } else if (u.prone && u.ticks_since_attacked < 0x28) {            // .c:25-27
        u.inf_act20 = 4;
    } else {                                                          // .c:28-31
        u.prone = false;
        u.inf_act20 = 0;
    }
    if (u.ticks_since_attacked == 0xff) {                             // .c:32-47
        const uint32_t r = w.sim_rand();                              // 0x37b
        if (r % 400u < 2u) {
            if (u.facing < 8) {
                origair::orig_4954b0_turn(u, 8, gd);                  // .c:50 0x4954b0(8, unit)
                u.f1e = kActFirst[u.inf_act20 & 0xf];
                return;
            }
            if (0x18 < u.facing) {
                origair::orig_4954b0_turn(u, 0x18, gd);               // .c:55 0x4954b0(0x18, unit)
                u.f1e = kActFirst[u.inf_act20 & 0xf];
                return;
            }
            u.inf_act20 = static_cast<uint8_t>(r % 400u + 0xe);       // .c:44
        }
    }
    u.f1e = kActFirst[u.inf_act20 & 0xf];                             // .c:48
}

// ---------------------------------------------------------------------------------------------
// MCV construction-yard hp (disasm 0x49b248-0x49b2cb): fild hp; fidiv maxU; fstp float; fild qword maxB;
// fmul float; __ftol. PC53: the quotient is rounded to a double, then to a float (both nearest-even);
// maxB * float fits in 53 bits (exact); __ftol truncates.
// ---------------------------------------------------------------------------------------------
int32_t orig_49b248_conyard_hp(int32_t hp, int32_t unit_max, int32_t bldg_max) {
    if (hp <= 0 || unit_max <= 0 || bldg_max <= 0) return 0;
    using u128 = unsigned __int128;
    const uint32_t a32 = static_cast<uint32_t>(hp), b32 = static_cast<uint32_t>(unit_max);
    const int la = 32 - __builtin_clz(a32), lb = 32 - __builtin_clz(b32);
    // q53 = RNE(hp / maxU * 2^s) with 2^52 <= q53 < 2^53: a/b lies in (2^(la-1-lb), 2^(la-lb+1))
    int s = 52 - (la - lb);                                           // >= 20 for 32-bit operands
    if ((static_cast<u128>(a32) << s) < (static_cast<u128>(b32) << 52)) ++s;
    const u128 num = static_cast<u128>(static_cast<uint32_t>(hp)) << s;
    const u128 den = static_cast<u128>(static_cast<uint32_t>(unit_max));
    u128 q = num / den;
    const u128 r = num % den;
    if (2 * r > den || (2 * r == den && (q & 1) != 0)) ++q;
    if (q >> 53) { q >>= 1; --s; }                                    // 2^53 exactly: renormalise
    // round the 53-bit mantissa to 24 bits (nearest-even)
    uint64_t m = static_cast<uint64_t>(q >> 29);
    const uint64_t rem = static_cast<uint64_t>(q & ((u128(1) << 29) - 1));
    const uint64_t half = uint64_t(1) << 28;
    if (rem > half || (rem == half && (m & 1) != 0)) ++m;
    int e = s - 29;                                                   // float value = m / 2^e
    if (m >> 24) { m >>= 1; --e; }
    const u128 prod = static_cast<u128>(static_cast<uint32_t>(bldg_max)) * m;
    const u128 res = (e >= 0) ? (prod >> e) : (prod << (-e));
    return static_cast<int32_t>(static_cast<uint64_t>(res));
}

// ---------------------------------------------------------------------------------------------
// 0x46d2e0 ChangeUnitOwner
// ---------------------------------------------------------------------------------------------
int orig_46d2e0_change_owner(GameWorld& w, const GameData& gd, int ui, uint8_t new_side, bool keep_state) {
    UnitEntity& old = U(w, ui);
    if (!old.alive || old.type >= gd.units.size()) return -1;
    if ((old.uflags & 0x400000u) != 0) return -1;                     // 0x46d2e0.c:22-24
    const auto& ut = gd.units[old.type];
    if (ut.is_infantry != 0) {                                        // .c:25-36 infantry: removed
        old.uflags |= 0x600000u;
        old.alive = false;
        old.selected = false;
        if (!set_state(w, gd, old, OrigState::Dying)) old.st = OrigState::Dying;
        if (old.corpse2f == 0xff) old.corpse2f = 0x32;                // [bridge] a unit not made by 0x455870
        old.order = UnitOrder::Idle;
        old.bridge_order = UnitOrder::Idle;
        origmap::orig_sync_objects(w, gd);                            // the slot marks go now (.c:26-33)
        return -1;
    }
    // .c:37-74: unmark blockFrom/blockTo; 0x455870 (ModelAddUnit) makes the new object at the tail of the
    // new side's list (0x46bd60) and marks blockFrom; the 0x7c first bytes are copied over it.
    // 0x455870.c:19-42 refusals: another side's building on the square, the side gone, no free index
    if (w.mission.in_bounds(old.bf_x, old.bf_y)) {
        const uint32_t f = w.mission.at(old.bf_x, old.bf_y).oflags;
        if ((f & 0x10u) != 0 && (f & 7u) != (new_side & 7u)) return -1;
    }
    if (w.side_present[new_side & 7u] == 0) return -1;
    UnitEntity nu = old;
    nu.id = w.mission.next_entity_id++;
    nu.side = new_side & 7u;
    nu.obj_index = origmove::orig_46bd40_alloc_index(w, nu.side);   // 0x455870 -> 0x46bd40
    if (nu.obj_index == 0xffffu) { --w.mission.next_entity_id; return -1; }   // "ReachedUnitLimit"
    nu.obj_pool_side = nu.side;
    nu.selected = false;                                              // [presentation]
    nu.control_group = -1;
    nu.group28 = 0xff;                                            // ModelAddUnit 0x45593e disasm 0x4559cd
    nu.f19 = 0;                                                       // .c:84
    nu.last_attacker_side = 0xff;                                     // .c:85 +0x30
    nu.last_attacker_id = 0;                                          // .c:86 +0x32
    nu.ticks_since_attacked = 0xff;                                   // .c:87 +0x2a
    nu.target_entity_id = 0;                                          // .c:88-89 +0x26 / +0x0c
    nu.target_is_air = false;
    nu.prev_st = OrigState::Idle;                                     // .c:91 +0x14 = 2
    nu.dest_x = nu.bt_x;                                              // .c:92-93
    nu.dest_y = nu.bt_y;
    nu.uflags |= 0x2000000u;                                          // .c:152
    // 0x455870 -> 0x45593e.c:38-41: the new object counts as built for the new side
    if (ut.behavior == 2) origair::orig_45593e_carryall_counters(w.economy[nu.side & 7u]);   // .c:130-136
    ++w.side_units_built[nu.side & 7u];
    if (nu.type < 60) ++w.type_stats.units_built[nu.side & 7u][nu.type];
    ++w.side_units_total[nu.side & 7u];
    old.uflags |= 0x600000u;                                          // .c:90
    old.alive = false;
    old.selected = false;
    if (old.corpse2f == 0xff) old.corpse2f = 10;                      // [bridge] a unit not made by 0x455870
    old.order = UnitOrder::Idle;
    old.bridge_order = UnitOrder::Idle;
    if (!set_state(w, gd, old, OrigState::Dying)) old.st = OrigState::Dying;   // .c:153
    w.mission.units.push_back(nu);
    const int ni = static_cast<int>(w.mission.units.size()) - 1;
    UnitEntity& n = U(w, ni);
    if (!keep_state) set_state(w, gd, n, OrigState::Move);            // .c:95-97
    n.bridge_order = n.order = order_for_state(n);
    if (n.st == OrigState::Move) n.order = n.bridge_order = UnitOrder::Move;
    n.path.clear();
    n.path_index = 0;
    n.bridge_goal_x = n.bridge_goal_y = -1;
    if (n.order == UnitOrder::Move) {
        n.path.assign(1, TileCoord{n.dest_x, n.dest_y});
        n.bridge_goal_x = static_cast<int16_t>(n.dest_x);
        n.bridge_goal_y = static_cast<int16_t>(n.dest_y);
    }
    mirror_refinery(w, n);
    origmap::orig_sync_objects(w, gd);                                // old marks off, new marks on (.c:98-151)
    return ni;
}

// ---------------------------------------------------------------------------------------------
// 0x46d6d0 CaptureBuilding
// ---------------------------------------------------------------------------------------------
bool orig_46d6d0_capture(GameWorld& w, const GameData& gd, AudioEngine* audio, int bi, uint8_t new_side) {
    // ported in orig_building.cpp (roadmap 6d): a new object at the tail of the new side's list, the old
    // one in state 0x11 for one more tick (0x46d6d0.c:45-95)
    return origbldg::orig_46d6d0_capture(w, gd, audio, bi, new_side);
}

// ---------------------------------------------------------------------------------------------
// The states
// ---------------------------------------------------------------------------------------------
namespace {

// state 0x0b (.c:657-665)
void state_b(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    if (move_unit(w, gd, audio, ui) == 0) {                           // .c:658-662
        set_state(w, gd, U(w, ui), 0x0c);
        return;
    }
    carryall_check(w, gd, ui, gd.vars.harvester_drive_distance);   // .c:664 -> LAB_004999dd
}

// state 0x0c (.c:666-812)
void state_c(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity& u = U(w, ui);
    MissionState& m = w.mission;
    if (u.f25 != 0) {                                                 // .c:667-670
        --u.f25;
        return;
    }
    if (u.f29 > 6) {                                                  // .c:671-675
        set_state(w, gd, u, 0x0d);
        return;
    }
    uint8_t x = u.bf_x, y = u.bf_y;                                   // .c:676-677
    if (orig_44d970_thick_neighbour(m, &x, &y)) {                     // .c:678
        bool go = origmove::orig_8d9e20_can_use(w, gd, x, y, ui, 0); // .c:681-682
        if (!go) {                                                    // .c:690-691
            uint8_t os = 0;
            const int occ = origmove::orig_4a5270_unit_on_tile(w, gd, static_cast<uint32_t>(x) << 5,
                                                               static_cast<uint32_t>(y) << 5, &os);
            go = occ >= 0 && gd.units[U(w, occ).type].behavior != 1;
        }
        UnitEntity& v = U(w, ui);
        if (go) {                                                     // .c:683-688 / :692-697
            v.dest_x = x; v.dest_y = y;
            v.saved_goal_tx = x; v.saved_goal_ty = y;
        }
        set_state(w, gd, v, 0x0b);                                    // (else LAB_00499dd2: dest unchanged)
        return;
    }
    u.saved_goal_tx = x;                                              // .c:701-702 (+0x50/+0x51 = blockFrom)
    u.saved_goal_ty = y;
    if (!m.in_bounds(u.bf_x, u.bf_y)) return;
    uint32_t& f = m.at(u.bf_x, u.bf_y).oflags;
    const uint32_t s = f & 0x700000u;                                 // .c:703-706
    if (s == 0) {
        uint8_t sx = 0, sy = 0;
        if (orig_44d760_find_spice(w, gd, u, &sx, &sy)) {             // .c:707-715
            u.dest_x = sx; u.dest_y = sy;
            u.saved_goal_tx = sx; u.saved_goal_ty = sy;
            set_state(w, gd, u, 0x0b);
            return;
        }
        if (u.f29 != 0) {                                             // .c:716-721
            set_state(w, gd, u, 0x0d);
            return;
        }
        set_state(w, gd, u, OrigState::Idle);                         // .c:722 LAB_004997bc
        return;
    }
    // .c:724-791 (disasm 0x499467-0x4996c7, 0x300000 -> Gruntmods 0x8d4a60): one harvest step on the word
    origmap::orig_497b90_harvest_spice(f, gd.vars.infinite_spice);
    if (s == 0x100000u) (void)w.sim_rand();                           // .c:742 (0x135b) thin square emptied
    // displayed tile +0 (disasm 0x4994d6 / 0x499575 / 0x4995e8 / 0x4996bd): 1 -> 0 restores +2, 2 / 3 -> 0x319,
    // 4 / 5 / 6 / 7 -> 0x2ed; then 0x44ec50 on (x - 1, y - 1)..(x + 2, y + 2) (0x4996c7-0x4996f2). The radar
    // pixel (0x8e1ad0 / 0x8e1910) is presentation; MapTile::spice_level mirrors the word.
    auto& cell = m.at(u.bf_x, u.bf_y);
    cell.tile_index = (s == 0x100000u) ? cell.orig_tile_index : (s <= 0x300000u) ? uint16_t{0x319} : uint16_t{0x2ed};
    cell.spice_level = static_cast<uint8_t>((f >> 20) & 7u);
    m.smooth_spice(u.bf_x - 1, u.bf_y - 1, u.bf_x + 2, u.bf_y + 2);
    // LAB_004996c7 (.c:792-811) and the same lines in 0x8d4a60
    u.f25 = static_cast<uint8_t>(gd.vars.harvest_load_spice_delay);  // +0x25 = HarvestLoadSpiceDelay
    u.f29 = static_cast<uint8_t>(u.f29 + 1);
    const uint8_t dust = gd.special_indices.exp_harvdust[(u.facing >> 2) & 7u];   // 0x6d6119 + (facing >> 2)
    if (dust < 0x40) explosion(w, gd, nullptr, dust, u.side & 7u, px(u.x_fp), px(u.y_fp));
}

// state 0x0d (.c:813-902)
void state_d(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity* u = &U(w, ui);
    const uint8_t side = u->side & 7u;
    int bi = orig_4a4740_building(w, side, u->ref58);                 // .c:814
    if (bi < 0 || bbeh(gd, w.mission.buildings[static_cast<size_t>(bi)]) != 4) {
        uint8_t x = 0, y = 0;
        bi = orig_4a5f80_nearest_building(w, gd, u->bf_x, u->bf_y, side, 4, &x, &y);   // .c:817-821
        if (bi < 0) {
            if (static_cast<uint8_t>(u->move_steps) == 0) {           // .c:822-825
                set_state(w, gd, *u, OrigState::Idle);
            } else {
                move_unit(w, gd, audio, ui);                          // .c:826
            }
        } else {
            u->dest_x = x; u->dest_y = y;                             // .c:829-831
            u->ref58 = w.mission.buildings[static_cast<size_t>(bi)].obj_index;
            if (move_unit(w, gd, audio, ui) == 0) {                   // .c:832-838
                u = &U(w, ui);
                u->f1e = 0;
                set_state(w, gd, *u, 0x0e);
            }
        }
    } else {
        uint8_t x = 0, y = 0;
        dock_square(gd, w.mission.buildings[static_cast<size_t>(bi)], &x, &y);   // .c:841-851
        u->dest_x = x; u->dest_y = y;
        move_unit(w, gd, audio, ui);                                  // .c:852
        u = &U(w, ui);
        if ((u->bf_x == x && u->bf_y == y) ||                         // .c:853-860
            ((u->uflags & 0x10000000u) != 0 && u->bt_x == x && u->bt_y == y)) {
            u->f1e = 0;
            set_state(w, gd, *u, 0x0e);
        }
        // .c:861-870 [F-HARV-5]: an allied unit standing on the dock that can take orders and is idle (2)
        // or guarding (3) is told to move aside (SetState 9); no push / path search of our own.
        uint8_t os = 0;
        const int occ = origmove::orig_4a5270_unit_on_tile(w, gd, static_cast<uint32_t>(x) << 5,
                                                           static_cast<uint32_t>(y) << 5, &os);
        if (occ >= 0) {
            UnitEntity& o = U(w, occ);
            if (origmove::orig_49f4a0_can_take_order(o, 0) && (o.st == 2 || o.st == 3) &&
                w.mission.diplomacy[side][os & 7u] == 0) {
                set_state(w, gd, o, OrigState::MoveAside);
            }
        }
    }
    carryall_check(w, gd, ui, gd.vars.harvester_drive_distance);   // LAB_004999cf (.c:873-901)
    UnitEntity& v = U(w, ui);
    mirror_refinery(w, v);
}

// state 0x0e (.c:903-948)
void state_e(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity& u = U(w, ui);
    if (static_cast<uint8_t>(u.move_steps) != 0) {                    // .c:904-907
        move_unit(w, gd, audio, ui);
        return;
    }
    if (u.f29 == 0) {                                                 // .c:908-912
        set_state(w, gd, u, 0x10);
        return;
    }
    const int bi = orig_4a4740_building(w, u.side & 7u, u.ref58);     // .c:913-915
    if (bi >= 0 && bbeh(gd, w.mission.buildings[static_cast<size_t>(bi)]) == 4) {
        uint8_t x = 0, y = 0;
        dock_square(gd, w.mission.buildings[static_cast<size_t>(bi)], &x, &y);   // .c:916-926
        if (u.bf_x == x && u.bf_y == y) {                             // .c:927
            if (!origmove::orig_493eb0_turn_body(u, 0x0c, gd)) {      // .c:928-930
                if (u.f25 == 0) {                                     // .c:931-940
                    u.f25 = 5;
                    u.f1e = static_cast<uint8_t>(u.f1e + 1);
                    const uint8_t e = gd.special_indices.exp_harv;    // 0x6d6118 & 0xff
                    const int frames = (e < 64) ? gd.explosion_art_frames[e] : 0;   // 0x6d5fd0[...] (dword)
                    if (frames - 1 <= static_cast<int>(u.f1e)) {
                        set_state(w, gd, u, 0x0f);
                        u.f25 = static_cast<uint8_t>(gd.vars.harvest_unload_delay);   // +0x25 = HarvestUnloadDelay
                    }
                } else {
                    --u.f25;                                          // .c:941-944
                }
            }
            return;
        }
    }
    set_state(w, gd, u, 0x10);                                        // LAB_00499d55 (.c:994-996)
}

// state 0x0f (.c:949-997)
void state_f(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity& u = U(w, ui);
    if (u.f25 != 0) {                                                 // .c:950-953
        --u.f25;
        return;
    }
    const uint8_t side = u.side & 7u;
    const int bi = orig_4a4740_building(w, side, u.ref58);            // .c:954-956
    if (bi >= 0 && bbeh(gd, w.mission.buildings[static_cast<size_t>(bi)]) == 4) {
        const auto& b = w.mission.buildings[static_cast<size_t>(bi)];
        uint8_t x = 0, y = 0;
        dock_square(gd, b, &x, &y);                                   // .c:957-966
        if (u.bf_x == x && u.bf_y == y) {                             // .c:967-969
            u.f25 = static_cast<uint8_t>(gd.vars.harvest_unload_delay);
            if (u.f29 != 0) {
                // .c:970-975: 0x46c790(HarvestBlobValue) on the unit's side and +0x2477c += value
                w.add_spice(side, gd.vars.harvest_blob_value, gd, audio);
                u.f29 = static_cast<uint8_t>(u.f29 - 1);
                const uint8_t er = gd.special_indices.exp_ref;        // 0x6d6128
                if (er != 0xff) {                                     // .c:977-990
                    explosion(w, gd, nullptr, er, side, bpx(b) + gd.vars.refinery_explosion_offset_x,
                              bpy(gd, b) + gd.vars.refinery_explosion_offset_y);
                }
                return;
            }
        }
    }
    set_state(w, gd, U(w, ui), 0x10);                                 // LAB_00499d55
}

// state 0x10 (.c:998-1020)
void state_10(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    (void)audio;
    UnitEntity& u = U(w, ui);
    if (u.f25 != 0) {                                                 // .c:999-1002
        --u.f25;
        return;
    }
    u.f25 = 5;                                                        // .c:1003
    if (u.f1e != 0) {                                                 // .c:1004-1007
        --u.f1e;
        return;
    }
    uint8_t x = 0, y = 0;
    if (orig_44d760_find_spice(w, gd, u, &x, &y)) {                   // .c:1008-1015
        u.dest_x = x; u.dest_y = y;
        set_state(w, gd, u, 0x0b);
        return;
    }
    orig_49e290_free_square_near(w.mission, u.side & 7u, &u.dest_x, &u.dest_y);   // .c:1016
    set_state(w, gd, u, 0x0b);                                        // LAB_00499dd2
}

// state 0x12 (.c:1116-1150), ground side
void state_12(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity& u = U(w, ui);
    // .c:1117-1132: a queue entry of this side with our index, active, picking up at blockFrom.
    if (!origair::orig_unit_has_pickup(w, u)) set_state(w, gd, u, OrigState::Idle);   // .c:1133-1135
    u.stationary_ticks = 0;                                           // .c:1136 +0x2c
    if (origcombat::orig_49f5f0_is_cloaked(u)) origcombat::orig_49f5c0_uncloak(u);   // .c:1137-1140
    if ((u.obj_index & 7u) == (w.tick & 7u) || origcombat::combat_target_id(u) != 0) {   // .c:1141-1143
        if (!origcombat::orig_49f5f0_is_cloaked(u)) origcombat::orig_496480_fire_or_scan_bridged(w, gd, audio, ui);
    }
}

// state 0x17 (.c:1344-1424)
void state_17(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    if (origmove::orig_495560_move_unit_simple(w, gd, ui, false, false) != 0) return;   // .c:1345-1347
    UnitEntity* u = &U(w, ui);
    const uint8_t side = u->side & 7u;
    const uint8_t ps = w.player_side();
    const auto& ut = gd.units[u->type];
    const int uid = u->id;
    // .c:1348-1351: 0x4a4740(+0x26, +0x0c) finds the building (side present, a building at that index: one in state
    // 0x11 too) and it is not being sold ((+0x28 & 0xc) == 0). [bridge] the index is our building id
    int tbi = -1;
    if (u->target_entity_id > 0) {
        for (size_t k = 0; k < w.mission.buildings.size(); ++k) {
            const auto& c = w.mission.buildings[k];
            if (c.alive && c.id == u->target_entity_id && w.side_present[c.side & 7u] != 0) { tbi = static_cast<int>(k); break; }
        }
    }
    if (tbi >= 0 && (origbldg::flags28(w.mission.buildings[static_cast<size_t>(tbi)]) & 0xcu) == 0) {
        BuildingEntity& b = w.mission.buildings[static_cast<size_t>(tbi)];
        const uint8_t bside = b.side & 7u;
        const int btype = static_cast<int>(b.type);
        if (ut.behavior == 3) {                                       // .c:1352-1384 engineer
            if (orig_46d6d0_capture(w, gd, audio, tbi, side)) {
                // 0x497b90.c:1355-1366 (= 0x497e1a.c:1244-1254): victim +0x24a0c, capturer +0x25418[type * 8 +
                // victim], +0x24c94 and +0x24784 (buildings built)
                w.count_building_kill(bside, side, btype, true);
                ++w.side_buildings_built[side];
                // .c:1367-1371: a neutral victim (diplomacy[victim][capturer] == 2) turns hostile, 0x49f870
                w.note_hostile_attack(side, bside, gd);
                if (side == ps) {
                    w.play_eva_voice("CAPT", audio);                  // [presentation] H/O/S_CAPTURE
                } else if (bside == ps) {
                    w.play_eva_voice("BLOST", audio);                 // [presentation] *_BUILDINGLOST
                    std::string msg = gd.get_text("BuildingEngineered");
                    if (msg.empty()) msg = "One of your buildings has been captured!";
                    w.add_hud_message(msg, 400);
                }
            }
        } else {                                                      // .c:1386-1410 saboteur
            w.note_hostile_attack(side, bside, gd);
            w.count_building_kill(bside, side, btype, true);          // .c:1390-1398 +0x24a0c / +0x25418 / +0x24c94
            // 0x49ca10(side, index, 0) (disasm 0x49a3f2 push 0): on a building already in state 0x11 too (its
            // explosions and debris again; SetBuildingState(0x11) then refuses)
            origbldg::orig_49ca10_kill_building(w, gd, audio, tbi, false);
            if (bside == ps) w.play_eva_voice("BLOST", audio);        // [presentation]
        }
    }
    u = w.find_unit(uid);
    if (!u) return;
    u->uflags |= 0x200000u;                                           // .c:1412
    orig_494050_set_action(*u, gd, 0);                                // .c:1413
    // .c:1414-1418 (disasm 0x49a459-0x49a493): the engineer / saboteur counts as lost for its own side
    // (+0x24a08, +0x24a10[type])
    ++w.side_casualties[side];
    if (u->type < 160) ++w.type_stats.units_lost[side][u->type];
    // 0x49cde0 KillUnit (infantry: 1 sim_rand for the death animation, no
    // dying voice in state 0x17; behaviour 4 death weapon at the unit)
    w.kill_unit(*u, 0xff, -1, false, gd, audio);
}

// state 0x18 (.c:1425-1517)
void state_18(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity* u = &U(w, ui);
    const uint8_t side = u->side & 7u;
    int bi = orig_4a4740_building(w, side, static_cast<uint16_t>(u->repair_pad5a));   // .c:1426-1431
    bool arrived = false;
    if (bi < 0 || bbeh(gd, w.mission.buildings[static_cast<size_t>(bi)]) != 6) {
        uint8_t x = 0, y = 0;
        bi = orig_4a5f80_nearest_building(w, gd, u->bf_x, u->bf_y, side, 6, &x, &y);   // .c:1432-1436
        if (bi < 0) {
            if (static_cast<uint8_t>(u->move_steps) == 0) set_state(w, gd, *u, OrigState::Idle);   // .c:1437-1443
            else move_unit(w, gd, audio, ui);
        } else {
            u->dest_x = x; u->dest_y = y;                             // .c:1445-1447
            u->repair_pad5a = static_cast<int16_t>(w.mission.buildings[static_cast<size_t>(bi)].obj_index);
            arrived = (move_unit(w, gd, audio, ui) == 0);             // .c:1448-1449
        }
    } else {
        uint8_t x = 0, y = 0;
        dock_square(gd, w.mission.buildings[static_cast<size_t>(bi)], &x, &y);   // .c:1467-1478
        u->dest_x = x; u->dest_y = y;
        arrived = (move_unit(w, gd, audio, ui) == 0);                 // .c:1479-1480
        u = &U(w, ui);
        if (!arrived) {
            arrived = (u->bf_x == x && u->bf_y == y) ||               // .c:1503-1508
                      ((u->uflags & 0x10000000u) != 0 && u->bt_x == x && u->bt_y == y);
        }
    }
    u = &U(w, ui);
    if (arrived) {
        // LAB_0049a66a (.c:1450-1465 / :1481-1500): [presentation] REPAIRUNIT / LOWMONEY voices
        set_state(w, gd, *u, 0x19);                                   // LAB_0049a703
        return;
    }
    carryall_check(w, gd, ui, gd.vars.repair_drive_distance);   // .c:1509-1516
}

// state 0x19 (.c:1518-1597)
void state_19(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity& u = U(w, ui);
    const uint8_t side = u.side & 7u;
    const uint8_t ps = w.player_side();
    const auto& ut = gd.units[u.type];
    if (static_cast<uint8_t>(u.move_steps) != 0) {                    // .c:1519, :1593-1595
        move_unit(w, gd, audio, ui);
        return;
    }
    const int32_t maxhp = ut.max_hp;                                  // template +0x04 (0x77e254)
    if (maxhp == u.hp) {                                              // .c:1520-1531
        u.prev_st = OrigState::Idle;                                  // +0x14 = 2
        if (side == ps) w.play_eva_voice("GANEW", audio);             // [presentation] *_UNITREPAIRED
        set_state(w, gd, u, 0x1a);
        return;
    }
    // .c:1533-1540: 0x4a5640 the building on blockFrom (tile bit 0x10, owner from the tile side bits)
    const uint32_t f = tile_word(w.mission, u.bf_x, u.bf_y);
    int bi = -1;
    uint8_t bside = 0xff;
    if ((f & 0x10u) != 0) {
        bside = static_cast<uint8_t>(f & 7u);
        for (size_t i = 0; i < w.mission.buildings.size(); ++i) {
            const auto& b = w.mission.buildings[i];
            if (!b.alive || (b.side & 7u) != bside || b.type >= gd.buildings.size()) continue;
            if (gd.buildings[b.type].behavior == 15) continue;        // 0x4a5640.c:14 not concrete
            const int dx = u.bf_x - b.tile_x, dy = u.bf_y - b.tile_y;  // 0x4a5570 occupy mask bit
            if (dx < 0 || dy < 0 || dx > 3 || dy > 3) continue;
            if ((gd.buildings[b.type].impassable_mask & (1u << (dy * 4 + dx))) == 0) continue;
            bi = static_cast<int>(i);
            break;
        }
    }
    if (bi < 0 || bside != side) {                                    // .c:1541-1545 / :1590-1591
        set_state(w, gd, u, 0x1a);
        return;
    }
    // .c:1546-1557: cost = (GetUnitCost * UnitRepairValue) / maxHP (32-bit), (< 2 -> 1, else >> 1); the
    // full value is charged and added even when it overshoots maxHP (F11: the last step costs in full).
    const uint32_t cost = static_cast<uint32_t>(w.sim_unit_cost(u.type, side, gd));   // 0x8dc4b0
    uint32_t c = static_cast<uint32_t>((static_cast<uint64_t>(cost) * static_cast<uint64_t>(static_cast<uint32_t>(gd.vars.unit_repair_value))) &
                                       0xffffffffu) / static_cast<uint32_t>(maxhp);
    c = ((c & 0xfffffffeu) < 2u) ? 1u : (c >> 1);
    if (w.spend_money(side, static_cast<int32_t>(c))) {               // 0x46c720(cost, 0)
        w.mission.buildings[static_cast<size_t>(bi)].bflags |= origbldg::kFAnim2Once;   // .c:1556 pad +0x28 |= 0x20
        u.hp += gd.vars.unit_repair_value;                            // .c:1560-1561
        if (maxhp < u.hp) u.hp = maxhp;                               // .c:1562-1565
        // .c:1567-1585 [presentation] LOWMONEY latch 0x516480
    }
}

// state 0x1a (.c:1598-1636)
void state_1a(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    (void)audio;
    UnitEntity& u = U(w, ui);
    const uint8_t side = u.side & 7u;
    if (u.f25 != 0) --u.f25;                                          // .c:1599-1601 (no break)
    int ox = 0, oy = 0;
    if (origmove::orig_45dee0_free_adjacent(w, gd, u.bf_x, u.bf_y, ui, side, &ox, &oy, 0)) {   // .c:1602-1603
        u.dest_x = static_cast<uint8_t>(ox);                          // .c:1630-1633
        u.dest_y = static_cast<uint8_t>(oy);
        set_state(w, gd, u, OrigState::Nudge);
        return;
    }
    if (u.f25 != 0) return;                                           // .c:1605
    const uint8_t x = static_cast<uint8_t>(w.sim_rand() % 3u + u.bf_x - 1u);   // .c:1606-1608 (0x16cc)
    const uint8_t y = static_cast<uint8_t>(w.sim_rand() % 3u + u.bf_y - 1u);   // (0x16cd)
    uint8_t os = 0;
    const int occ = origmove::orig_4a5270_unit_on_tile(w, gd, static_cast<uint32_t>(x) << 5, static_cast<uint32_t>(y) << 5, &os);
    if (occ >= 0 && occ != ui && w.mission.diplomacy[side][os & 7u] == 0) {   // .c:1612-1617
        UnitEntity& o = U(w, occ);
        if (origmove::orig_49f4a0_can_take_order(o, 0)) {            // .c:1618-1624
            set_state(w, gd, o, OrigState::MoveAside);
            U(w, ui).f25 = 0x32;
        }
    }
}

// state 0x1e (.c:1834-1892, disasm 0x49b156-0x49b306)
void state_1e(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity& u = U(w, ui);
    if (static_cast<uint8_t>(u.move_steps) != 0) {                    // disasm 0x49b156-0x49b175
        u.dest_x = static_cast<uint8_t>(u.saved_goal_tx);             // +0x48 = +0x50, +0x49 = +0x51
        u.dest_y = static_cast<uint8_t>(u.saved_goal_ty);
        move_unit(w, gd, audio, ui);
        return;
    }
    if (origmove::orig_493eb0_turn_body(u, 0x1d, gd)) return;        // disasm 0x49b17a-0x49b187
    // disasm 0x49b18d-0x49b1e5: first building template of behaviour 2 the side's house may own
    // (template +0x04 & 1 << house); our can_deploy_mcv / place code pick the house's construction yard.
    if (!w.can_deploy_mcv(u, gd)) {                                   // disasm 0x49b1f3 -> 0x443250 -> 0x8fcb60
        u.st = OrigState::Idle;                                       // disasm 0x49b1ff: +0x10 = 2 (no SetState)
        return;
    }
    // disasm 0x49b20b-0x49b2e9: blockFrom loses bit 8; 0x4563b0(side, type, bf_x - 1, bf_y - 1, 0, 0, 0);
    // [presentation] S_BUILDUP; building hp = __ftol(maxB * (float)(hp / maxU)).
    // (+0x08 |= 0x600000 at disasm 0x49b2ed-0x49b2f9 is set first here so that the occupancy rebuild inside
    // the placement does not mark the MCV's square again)
    u.uflags |= 0x600000u;
    u.alive = false;
    u.selected = false;
    w.place_mcv_conyard(u, gd, audio);
    UnitEntity& v = U(w, ui);
    set_state(w, gd, v, OrigState::Dying);                            // disasm 0x49b2fc (+0x2f as made: 10)
    v.order = UnitOrder::Idle;
    v.bridge_order = UnitOrder::Idle;
}

// state 0x1f (.c:1893-1919, disasm 0x49b309-0x49b45a)
void state_1f(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity& u = U(w, ui);
    if (static_cast<uint8_t>(u.move_steps) != 0) {                    // disasm 0x49b309-0x49b328
        u.dest_x = static_cast<uint8_t>(u.saved_goal_tx);
        u.dest_y = static_cast<uint8_t>(u.saved_goal_ty);
        move_unit(w, gd, audio, ui);
        return;
    }
    const uint8_t side = u.side & 7u;
    if (w.sim_rand() % 3u == 0) {                                     // disasm 0x49b32d-0x49b34a (0x182a)
        const uint32_t r = w.sim_rand();                              // 0x182b
        explosion(w, gd, nullptr, gd.special_indices.exp_devspark[r % 3u], side, px(u.x_fp), px(u.y_fp));   // 0x6d6129
    }
    if (u.f29 != 0) {                                                 // disasm 0x49b39c-0x49b3a8
        u.f29 = static_cast<uint8_t>(u.f29 - 1);
        return;
    }
    set_state(w, gd, u, OrigState::Dying);                            // disasm 0x49b3ad-0x49b3b0
    const int x = px(u.x_fp), y = px(u.y_fp);
    const int uid = u.id;
    // disasm 0x49b3f1-0x49b428: the Devastator counts as lost for its own side (+0x24a08, +0x24a10[type])
    ++w.side_casualties[side];
    if (u.type < 160) ++w.type_stats.units_lost[side][u.type];
    u.alive = false;
    u.selected = false;
    u.order = UnitOrder::Idle;
    u.bridge_order = UnitOrder::Idle;
    // Gruntmods 0x8fc780: 0x456df0(side, DevDeath 0x6d612c, x, y), [presentation] 0x46f540 sound, then
    // disasm 0x49b3f1-0x49b452: statistics and 0x49d2e0(x, y, 6, Devastator weapon 0x6d610b, side, index, 0)
    explosion(w, gd, audio, gd.special_indices.exp_devdeath, side, x, y);
    w.apply_weapon_impact(side, gd.special_indices.weap_devastator, x << 16, y << 16, 0, false, gd, audio, false, 6,
                          uid, false);
}

// state 0x20 (.c:1920-1978, disasm 0x49b45f)
void state_20(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity& u = U(w, ui);
    if (static_cast<uint8_t>(u.move_steps) != 0) {                    // .c:1974-1977
        u.dest_x = static_cast<uint8_t>(u.saved_goal_tx);
        u.dest_y = static_cast<uint8_t>(u.saved_goal_ty);
        move_unit(w, gd, audio, ui);
        return;
    }
    if (origmove::orig_493eb0_turn_body(u, 8, gd)) return;           // .c:1922-1924
    // .c:1925-1927 log "Invalid type for thumper" for a vehicle
    orig_494050_set_action(u, gd, 8);                                 // .c:1928
    const int act = u.inf_act20 & 0xf;
    if (u.f1e == static_cast<uint8_t>(kActFirst[act] + 1)) {          // .c:1929-1939
        u.f29 = static_cast<uint8_t>(u.f29 + 1);
        if (u.f29 < 0x3c) {
            u.f25 = 0;
        } else {
            u.f29 = 0;
            u.f25 = 3;
        }
    }
    if (u.f1e == kActFirst[act]) {                                    // .c:1940-1970
        explosion(w, gd, nullptr, gd.special_indices.exp_thpuff, u.side & 7u, px(u.x_fp), px(u.y_fp));   // 0x6d6127
        // [presentation] S_THUMPER when on screen, visible and not already playing (0x46f4f0 / 0x46f540)
        if (audio) {
            const int wx = px(u.x_fp), wy = px(u.y_fp);
            const bool in_view = !w.listener_valid || (wx >= w.listener_cam_x && wx <= w.listener_cam_x + w.listener_view_w &&
                                                       wy >= w.listener_cam_y && wy <= w.listener_cam_y + w.listener_view_h);
            if (in_view && !w.is_tile_shrouded(u.bf_x, u.bf_y)) {
                const std::string tw = gd.get_sample_wav(gd.get_sample_id("S_THUMPER"));
                if (!tw.empty() && !audio->is_sfx_playing(tw)) w.play_sfx_at(audio, tw, wx, wy);   // 0x46f4f0 not playing -> 0x46f540
            }
        }
    }
}

// state 0x21 (disasm 0x498e32-0x498e42)
void state_21(GameWorld& w, const GameData& gd, int ui) {
    UnitEntity& u = U(w, ui);
    if (u.f29 != 0) {
        u.f29 = static_cast<uint8_t>(u.f29 - 1);
        return;
    }
    set_state(w, gd, u, OrigState::Idle);                             // LAB_004997bc
}

}  // namespace

namespace {
// [bridge] Harvester fields that code outside the state machine (unit creation, tests, carryall delivery,
// our AI) still writes in our form: +0x58 is set by ModelAddUnit (0x45593e.c:122-124 -> 0x4a5e80), ours carry
// the refinery in home_refinery_id; spice_carried mirrors +0x29 (loads of HarvestBlobValue).
void take_over_inputs(GameWorld& w, const GameData& gd, UnitEntity& u) {
    if (u.type >= gd.units.size() || gd.units[u.type].behavior != 1) return;
    if (u.ref58 == 0xFFFFu && u.home_refinery_id != 0) u.ref58 = building_object_index(w, u.home_refinery_id);
    const int blob = std::max(1, gd.vars.harvest_blob_value);
    if (u.spice_carried != static_cast<int>(u.f29) * gd.vars.harvest_blob_value) {
        u.f29 = static_cast<uint8_t>(std::clamp((u.spice_carried + blob - 1) / blob, 0, 255));
    }
}
}  // namespace

bool is_ported_state(uint8_t st) {
    return (st >= 0x0b && st <= 0x10) || st == 0x12 || (st >= 0x17 && st <= 0x1a) || (st >= 0x1e && st <= 0x21);
}

bool orig_dispatch_state(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity& u = U(w, ui);
    if (!is_ported_state(u.st)) return false;
    if (u.saved_goal_tx < 0 || u.saved_goal_ty < 0) {
        // [bridge] +0x50/+0x51 start as the creation square (0x45593e.c:97-102); ours start at -1
        u.saved_goal_tx = u.bf_x;
        u.saved_goal_ty = u.bf_y;
    }
    take_over_inputs(w, gd, u);
    switch (u.st) {
        case 0x0b: state_b(w, gd, audio, ui); return true;
        case 0x0c: state_c(w, gd, audio, ui); return true;
        case 0x0d: state_d(w, gd, audio, ui); return true;
        case 0x0e: state_e(w, gd, audio, ui); return true;
        case 0x0f: state_f(w, gd, audio, ui); return true;
        case 0x10: state_10(w, gd, audio, ui); return true;
        case 0x12: state_12(w, gd, audio, ui); return true;
        case 0x17: state_17(w, gd, audio, ui); return true;
        case 0x18: state_18(w, gd, audio, ui); return true;
        case 0x19: state_19(w, gd, audio, ui); return true;
        case 0x1a: state_1a(w, gd, audio, ui); return true;
        case 0x1e: state_1e(w, gd, audio, ui); return true;
        case 0x1f: state_1f(w, gd, audio, ui); return true;
        case 0x20: state_20(w, gd, audio, ui); return true;
        case 0x21: state_21(w, gd, ui); return true;
        default: return false;
    }
}

// ---------------------------------------------------------------------------------------------
// Bridge (not original)
// ---------------------------------------------------------------------------------------------
UnitOrder order_for_state(const UnitEntity& u) {
    switch (u.st) {
        case 0x0b: return UnitOrder::HarvestSeekSpice;
        case 0x0c: return UnitOrder::HarvestMine;
        case 0x0d: return UnitOrder::HarvestReturn;
        case 0x0e: return UnitOrder::HarvestDockTip;
        case 0x0f: return UnitOrder::HarvestUnload;
        case 0x10: return UnitOrder::HarvestDockLower;
        case 0x17: return UnitOrder::CaptureBuilding;
        case 0x18: case 0x19: case 0x1a: return UnitOrder::RepairAtPad;
        case 0x1e: return UnitOrder::DeployMCV;
        case 0x1f: case 0x20: case 0x21: return UnitOrder::Deploy;
        default: return u.order;  // 0x12 and the states we do not own
    }
}

bool is_ported_order(UnitOrder o) {
    switch (o) {
        case UnitOrder::HarvestSeekSpice: case UnitOrder::HarvestMine: case UnitOrder::HarvestReturn:
        case UnitOrder::HarvestDockTip: case UnitOrder::HarvestUnload: case UnitOrder::HarvestDockLower:
        case UnitOrder::RepairAtPad: case UnitOrder::DeployMCV: case UnitOrder::Deploy:
            return true;
        default:
            return false;
    }
}

void sync_order(GameWorld& w, const GameData& gd, UnitEntity& u) {
    if (!u.alive) return;
    u.order = order_for_state(u);
    u.bridge_order = u.order;
    u.path.clear();
    u.path_index = 0;
    u.bridge_goal_x = u.bridge_goal_y = -1;
    if (u.type < gd.units.size() && gd.units[u.type].behavior == 1) {
        u.spice_carried = static_cast<int>(u.f29) * gd.vars.harvest_blob_value;   // our pips mirror +0x29
        mirror_refinery(w, u);
    }
    if (u.order == UnitOrder::RepairAtPad) {
        const int pi = orig_4a4740_building(w, u.side & 7u, static_cast<uint16_t>(u.repair_pad5a));
        u.target_entity_id = (pi >= 0) ? w.mission.buildings[static_cast<size_t>(pi)].id : 0;
        u.target_is_air = false;
    }
    u.explode_countdown = (u.st == OrigState::Devastator) ? static_cast<int16_t>(std::max<int>(1, u.f29)) : int16_t(0);
    u.thumping = (u.st == OrigState::Thumper);
    u.deploy_pending = false;
    if (u.thumping) u.thump_ticks = static_cast<uint8_t>(u.thump_ticks + 1);   // [presentation] frame clock
    if (u.st == 0x0e || u.st == 0x0f || u.st == 0x10) {
        u.anim_frame = u.f1e;                                         // [presentation] dock frame
    } else if (gd.units[u.type].behavior == 1) {
        u.anim_frame = 0;
    }
}

void on_order_entered(GameWorld& w, const GameData& gd, UnitEntity& u) {
    // ProcessOrder 0x457810: the order's goal/building go into the original fields.
    take_over_inputs(w, gd, u);
    const bool have_goal = !u.path.empty();
    const int gx = have_goal ? std::clamp(u.path.back().x, 0, std::max(0, static_cast<int>(w.mission.width) - 1)) : 0;
    const int gy = have_goal ? std::clamp(u.path.back().y, 0, std::max(0, static_cast<int>(w.mission.height) - 1)) : 0;
    switch (u.st) {
        case 0x0b:
            // case 0 (.c:66-75): +0x48/+0x49 and +0x50/+0x51 = the spice square
            if (have_goal) {
                u.dest_x = static_cast<uint8_t>(gx); u.dest_y = static_cast<uint8_t>(gy);
                u.saved_goal_tx = static_cast<int16_t>(gx); u.saved_goal_ty = static_cast<int16_t>(gy);
            }
            if (orig_4a4740_building(w, u.side & 7u, u.ref58) < 0) u.ref58 = building_object_index(w, u.home_refinery_id);
            break;
        case 0x0d:
            // case 4 (.c:205-210): +0x58 = the refinery
            if (u.home_refinery_id != 0) u.ref58 = building_object_index(w, u.home_refinery_id);
            break;
        case 0x18:
            // case 0xe (.c:512-517): +0x5a = the pad
            u.repair_pad5a = static_cast<int16_t>(building_object_index(w, u.target_entity_id));
            break;
        default:
            break;
    }
    if (is_ported_state(u.st)) sync_order(w, gd, u);
}

bool orig_457810_deploy(GameWorld& w, const GameData& gd, UnitEntity& u) {
    // 0x457810.c:612-646: unit exists (+0x90 == 1) and 0x49f4a0(unit, 1)
    if (!u.alive || u.type >= gd.units.size() || !origmove::orig_49f4a0_can_take_order(u, 1)) return false;
    const uint8_t beh = gd.units[u.type].behavior;
    bool ok = false;
    if (beh == 6) {                                                   // .c:615-620
        ok = w.set_unit_state(u, OrigState::DeployMCV, gd);
    } else if (beh == 7) {                                            // .c:622-629
        ok = w.set_unit_state(u, OrigState::Devastator, gd);
        if (ok) u.f29 = gd.vars.devastator_explode_delay;             // +0x29 = DevastatorExplodeDelay
    } else if (beh == 0x0e) {                                         // .c:631-636
        ok = w.set_unit_state(u, OrigState::Thumper, gd);
    }
    if (!ok) return false;
    u.prev_st = OrigState::None;                                      // +0x14 = 1
    sync_order(w, gd, u);
    return true;
}

}  // namespace origstates
}  // namespace d2k
