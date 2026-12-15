// orig_combat.cpp — unit combat, death, cloak and turret code ported from DUNE2000.DAT (Gruntmods 1.6.7).
// "x.c:N" = absolute line number of re/decompiled/functions/x.c; "disasm A" = tools/re_map/disasm.py at A.
// See orig_combat.h for the function list and the data-model bridge.
#include "game/orig_combat.h"

#include "game/orig_building.h"

#include "game/orig_air.h"

#include "game/orig_map.h"
#include "game/orig_move.h"
#include "game/orig_states.h"
#include "game/original_tables.h"
#include "game/world.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string>

namespace d2k {
namespace origcombat {

namespace {

inline int iabs(int v) { return v < 0 ? -v : v; }

// (v + ((v >> 31) & 0xffff)) >> 16: the original's signed 16.16 -> pixel conversion (toward zero).
inline int px(int32_t v) { return (v + ((v >> 31) & 0xffff)) >> 16; }
// pixel -> square with the original's (p + ((p >> 31) & 0x1f)) >> 5.
inline int sq(int p) { return (p + ((p >> 31) & 0x1f)) >> 5; }

const UnitTemplate* utmpl(const GameData& gd, const UnitEntity& u) {
    return (u.type < gd.units.size()) ? &gd.units[u.type] : nullptr;
}

bool weapon_ok(const GameData& gd, int w) { return w >= 0 && w < static_cast<int>(gd.weapons.size()); }
uint32_t wrange(const GameData& gd, int w) { return weapon_ok(gd, w) ? static_cast<uint32_t>(gd.weapons[w].range_px) : 0u; }
bool waa(const GameData& gd, int w) { return weapon_ok(gd, w) && gd.weapons[w].can_target_air != 0; }

bool name_is(const std::string& n, const char* want) {
    // __strcmpi (0x4bcb20)
    size_t i = 0;
    for (; want[i] != 0; ++i) {
        if (i >= n.size()) return false;
        if (std::tolower(static_cast<unsigned char>(n[i])) != std::tolower(static_cast<unsigned char>(want[i]))) return false;
    }
    return i == n.size();
}

// Unit present in its side's object list for the original: alive, or killed and still in state 0x11.
inline bool in_list(const UnitEntity& u) { return u.alive || is_dying(u); }

// 0x4a5270(px, py, &side, &idx, skip_cloaked) over our lists (orig_move.cpp has the variant
// without the 5th argument). Dying units (state 0x11) are still in the side lists and are found.
int unit_on_tile(const GameWorld& w, const GameData& gd, uint32_t ppx, uint32_t ppy, uint8_t* out_side,
                 bool skip_cloaked) {
    uint32_t tx = (ppx >> 5) & 0xffu;                                 // 0x4a5270.c:31-38
    if (static_cast<uint8_t>(ppx >> 5) > 0x7e) tx = 0x7f;
    uint32_t ty = (ppy >> 5) & 0xffu;
    if (static_cast<uint8_t>(ppy >> 5) > 0x7e) ty = 0x7f;
    uint32_t f = 0;
    if (w.mission.in_bounds(static_cast<int>(tx), static_cast<int>(ty))) f = w.mission.at(static_cast<int>(tx), static_cast<int>(ty)).oflags;
    const uint8_t side = static_cast<uint8_t>(f & 7u);
    if (out_side) *out_side = side;                                   // .c:45
    const auto& units = w.mission.units;
    if ((f & 0x3f8u) != 0) {                                          // .c:47
        if ((f & 8u) == 0) {
            if ((f & 0x3e0u) != 0) {                                  // .c:49-86 infantry: nearest
                uint32_t best = 0x800;
                int pick = -1;
                for (size_t i = 0; i < units.size(); ++i) {
                    const auto& u = units[i];
                    if (!in_list(u) || (u.side & 7u) != side) continue;
                    const auto* t = utmpl(gd, u);
                    if (!t || t->is_infantry == 0) continue;
                    if (skip_cloaked && (u.uflags & 4u) != 0) continue;   // .c:56
                    const bool on = (tx == u.bf_x && ty == u.bf_y) ||
                                    ((u.uflags & 0x10000000u) != 0 && tx == u.bt_x && ty == u.bt_y);
                    if (!on || origmove::orig_flags_400140(u) != 0) continue;
                    const uint32_t d = static_cast<uint32_t>(iabs(px(u.y_fp) - static_cast<int>(ppy))) +
                                       static_cast<uint32_t>(iabs(px(u.x_fp) - static_cast<int>(ppx)));
                    if (d < best) {
                        best = d;
                        pick = static_cast<int>(i);
                    }
                }
                return pick;
            }
        } else {                                                      // .c:88-108 vehicle: first
            for (size_t i = 0; i < units.size(); ++i) {
                const auto& u = units[i];
                if (!in_list(u) || (u.side & 7u) != side) continue;
                const bool on = (tx == u.bf_x && ty == u.bf_y) ||
                                ((u.uflags & 0x10000000u) != 0 && tx == u.bt_x && ty == u.bt_y);
                if (!on) continue;
                const auto* t = utmpl(gd, u);
                if (!t || t->is_infantry != 0) continue;
                const uint8_t b = t->behavior;
                if (b == 2 || b == 8 || b == 9 || b == 10 || b == 5) continue;
                if (origmove::orig_flags_400140(u) != 0) continue;
                if (skip_cloaked && (u.uflags & 4u) != 0) return -1;     // .c:102-106
                return static_cast<int>(i);
            }
            if (out_side) *out_side = 0xff;                           // .c:98
            return -1;
        }
    }
    if (out_side) *out_side = 0xff;                                   // .c:112
    return -1;
}

// 0x4a5640 / 0x4a5720: the building whose occupy mask (+0x54) covers square (x, y).
int building_on_tile(const GameWorld& w, const GameData& gd, int x, int y) {
    const auto& bs = w.mission.buildings;
    for (size_t i = 0; i < bs.size(); ++i) {
        const auto& b = bs[i];
        // 0x4a5640 walks the side list of the square's owner: any building whose squares are marked
        // (state 0x11 included, until 0x44dee0 clears them)
        if (!origbldg::on_map(b) || b.type >= gd.buildings.size()) continue;
        const int dx = x - b.tile_x, dy = y - b.tile_y;
        if (dx < 0 || dy < 0 || dx > 3 || dy > 3) continue;
        if ((gd.buildings[b.type].impassable_mask & (1u << (dy * 4 + dx))) != 0) return static_cast<int>(i);
    }
    return -1;
}

// Building pixel origin used by 0x496790 / 0x496030 / 0x497140: x + 16, y - template +0x86 + 16.
void bldg_origin(const GameData& gd, const BuildingEntity& b, int* ox, int* oy) {
    const auto& bt = gd.buildings[b.type];
    const int bot_y = (b.y_fp != 0) ? (b.y_fp >> 16) : ((b.tile_y + bt.tiles_h) * 32);
    *ox = b.tile_x * 32 + 16;
    *oy = bot_y - static_cast<int>(bt.y_pixel_offset) + 16;
}

// Spiral tables 0x4eb2d8 / 0x4eb2dc / 0x4eb2e0 (bytes: ff 00 01 00 | 00 01 00 ff | 00 01 00 01).
constexpr int8_t kSpiralDx[4] = {-1, 0, 1, 0};
constexpr int8_t kSpiralDy[4] = {0, 1, 0, -1};
constexpr uint8_t kSpiralInc[4] = {0, 1, 0, 1};

struct ScanHit {
    int x = 0, y = 0;     // target pixel
    uint8_t side = 0xff;
    ObjRef obj;
};

// ---------------------------------------------------------------------------------------------
// soft IEEE double (53-bit significand, round to nearest even), positive finite values only.
// ---------------------------------------------------------------------------------------------
using u128 = unsigned __int128;
struct SD {
    uint64_t m = 0;  // 0, or in [2^52, 2^53)
    int e = 0;       // value = m * 2^e
};
int bitlen128(u128 x) {
    int n = 0;
    while (x != 0) { x >>= 1; ++n; }
    return n;
}
// Rounds x * 2^e (+ something in (0, 2^e) when sticky) to 53 bits.
SD sd_round(u128 x, int e, bool sticky) {
    SD r;
    if (x == 0) return r;  // callers never pass a zero with sticky
    const int L = bitlen128(x);
    if (L <= 53) {
        // sticky inputs always carry > 55 bits (see callers)
        r.m = static_cast<uint64_t>(x << (53 - L));
        r.e = e - (53 - L);
        return r;
    }
    const int sh = L - 53;
    uint64_t m = static_cast<uint64_t>(x >> sh);
    const u128 rem = x & ((static_cast<u128>(1) << sh) - 1);
    const u128 half = static_cast<u128>(1) << (sh - 1);
    const bool up = rem > half || (rem == half && (sticky || (m & 1u) != 0));
    if (up) {
        ++m;
        if (m == (1ull << 53)) { m >>= 1; ++r.e; }
    }
    r.m = m;
    r.e += e + sh;
    return r;
}
SD sd_from_u64(uint64_t v) { return sd_round(v, 0, false); }
u128 isqrt128(u128 n, bool* inexact) {
    u128 x = 0, bit = static_cast<u128>(1) << 126;
    while (bit > n) bit >>= 2;
    u128 v = n;
    while (bit != 0) {
        if (v >= x + bit) { v -= x + bit; x = (x >> 1) + bit; }
        else x >>= 1;
        bit >>= 2;
    }
    *inexact = (v != 0);
    return x;
}
SD sd_sqrt_u64(uint64_t d2) {
    if (d2 == 0) return SD{};
    const int L = bitlen128(d2);
    int k = (126 - L) / 2;                                // N = d2 * 4^k keeps < 2^127
    bool inexact = false;
    const u128 s = isqrt128(static_cast<u128>(d2) << (2 * k), &inexact);   // >= 62 bits
    return sd_round(s, -k, inexact);
}
SD sd_sub(SD a, SD b) {  // a > b >= 0
    if (b.m == 0) return a;
    const int e = std::min(a.e, b.e);
    const u128 A = static_cast<u128>(a.m) << (a.e - e);
    const u128 B = static_cast<u128>(b.m) << (b.e - e);
    return sd_round(A - B, e, false);
}
SD sd_div(SD a, SD b) {  // b != 0
    if (a.m == 0) return SD{};
    const u128 n = static_cast<u128>(a.m) << 64;
    const u128 q = n / b.m;                               // >= 64 bits
    const bool sticky = (n % b.m) != 0;
    return sd_round(q, a.e - b.e - 64, sticky);
}
SD sd_mul(SD a, SD b) {
    if (a.m == 0 || b.m == 0) return SD{};
    return sd_round(static_cast<u128>(a.m) * b.m, a.e + b.e, false);
}
int64_t sd_trunc(SD a) {
    if (a.m == 0) return 0;
    if (a.e >= 0) return static_cast<int64_t>(a.m << a.e);
    if (a.e <= -64) return 0;
    return static_cast<int64_t>(a.m >> (-a.e));
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// Splash damage. disasm 0x49d4eb-0x49d571 (buildings; units 0x49d897-0x49d90d identical):
//   fild [dx*dx]; fiadd [dy*dy]; fsqrt            s = sqrt(d2)
//   fild qword [R]; fld st1; fcomp st1; C0        s < R
//   fild qword [base]; fld st1; fsub st3          R - s
//   fdiv st2; fmulp st1; call 0x4b1840 (__ftol)   trunc(base * ((R - s) / R))
// base = mul 0x51eb851f / shr 5 = (mult * damage) / 100 (unsigned). Precision control: the CRT's
// __setdefaultprecision (disasm 0x4b5af0: push 0x30000; push 0x10000; call _controlfp) = _PC_53,
// round to nearest; nothing else in the game reloads the control word except __ftol (rounding
// only). So every x87 step rounds like an IEEE double.
// ---------------------------------------------------------------------------------------------
int32_t orig_splash_damage(uint32_t base, uint32_t radius, uint32_t d2) {
    const SD s = sd_sqrt_u64(d2);
    const SD R = sd_from_u64(radius);
    const SD diff = sd_sub(R, s);
    const SD q = sd_div(diff, R);
    const SD v = sd_mul(q, sd_from_u64(base));
    return static_cast<int32_t>(sd_trunc(v));
}

// ---------------------------------------------------------------------------------------------
// Object references (bridge)
// ---------------------------------------------------------------------------------------------
ObjRef resolve_target(const GameWorld& w, int id, bool air) {
    ObjRef r;
    if (id == 0) return r;
    // aircraft are units of mission.units with +0x08 & 0x40 (roadmap 6c): kObjAir indexes mission.units
    if (id > 0) {
        for (size_t i = 0; i < w.mission.units.size(); ++i) {
            const auto& t = w.mission.units[i];
            if (t.alive && t.id == id) {
                r.kind = ((t.uflags & 0x40u) != 0) ? kObjAir : kObjUnit;
                r.index = static_cast<int>(i);
                return r;
            }
        }
    }
    if (air) return r;
    const int bid = id < 0 ? -id : id;
    for (size_t i = 0; i < w.mission.buildings.size(); ++i) {
        // a building in state 0x11 is no target any more (0x49b7f0.c:76-78, 0x496d10.c:37, 0x4976b0.c:38-40)
        const auto& bb = w.mission.buildings[i];
        if (bb.alive && bb.id == bid && bb.bst != 0x11) { r.kind = kObjBldg; r.index = static_cast<int>(i); return r; }
    }
    return r;
}

int encode_target(const GameWorld& w, ObjRef r) {
    switch (r.kind) {
        case kObjUnit: return w.mission.units[static_cast<size_t>(r.index)].id;
        case kObjAir: return w.mission.units[static_cast<size_t>(r.index)].id;
        case kObjBldg: return -w.mission.buildings[static_cast<size_t>(r.index)].id;
        default: return 0;
    }
}

namespace {

void set_target(GameWorld& w, UnitEntity& u, const ObjRef& r) {
    u.target_entity_id = encode_target(w, r);
    u.target_is_air = (r.kind == kObjAir);
}
void clear_target(UnitEntity& u) {
    u.target_entity_id = 0;
    u.target_is_air = false;
}
uint8_t obj_side(const GameWorld& w, const ObjRef& r) {
    switch (r.kind) {
        case kObjUnit: return w.mission.units[static_cast<size_t>(r.index)].side & 7u;
        case kObjAir: return w.mission.units[static_cast<size_t>(r.index)].side & 7u;
        case kObjBldg: return w.mission.buildings[static_cast<size_t>(r.index)].side & 7u;
        default: return 0xff;
    }
}
// Target unit/aircraft pixel position (+0x34/+0x38 >> 16) and squares (+0x4a/+0x4b, +0x4c/+0x4d).
void obj_unit_pos(const GameWorld& w, const ObjRef& r, int* x, int* y, int* bfx, int* bfy, int* btx, int* bty) {
    const auto& t = w.mission.units[static_cast<size_t>(r.index)];   // units and aircraft alike
    *x = px(t.x_fp); *y = px(t.y_fp);
    *bfx = t.bf_x; *bfy = t.bf_y; *btx = t.bt_x; *bty = t.bt_y;
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// Range checks
// ---------------------------------------------------------------------------------------------
bool orig_4970f0_in_range(int x1, int y1, int x2, int y2, uint32_t range) {
    // 0x4970f0.c:17-22 (all operands masked to 16 bits)
    const int dx = static_cast<int>(static_cast<uint32_t>(x1) & 0xffffu) - static_cast<int>(static_cast<uint32_t>(x2) & 0xffffu);
    const int dy = static_cast<int>(static_cast<uint32_t>(y1) & 0xffffu) - static_cast<int>(static_cast<uint32_t>(y2) & 0xffffu);
    const int r = static_cast<int>(range & 0xffffu);
    return dx * dx + dy * dy <= r * r;
}

namespace {
// 0x497270.c:39-66 / 0x497140.c:38-62: the range used against a target, -1 when it cannot be hit.
int64_t pick_range(const GameData& gd, int w1, int w2, bool air) {
    if (!weapon_ok(gd, w1)) return -1;
    const uint32_t r1 = wrange(gd, w1);
    const bool has2 = weapon_ok(gd, w2);
    const bool aa2 = has2 && waa(gd, w2);
    const uint32_t r2 = has2 ? wrange(gd, w2) : 0u;
    if (!air) return (r2 < r1) ? r1 : r2;                             // .c:50-51 / LAB_00497374
    if (!waa(gd, w1)) {
        if (!aa2) return -1;                                          // .c:54-56
        return r2;
    }
    if (!aa2) return r1;                                              // .c:59
    if (r2 <= r1) return r1;                                          // .c:60-63
    return r2;
}
}  // namespace

bool orig_497270_can_unit_attack_tile(const GameData& gd, const UnitEntity& u, int tx, int ty, bool air) {
    const auto* t = utmpl(gd, u);
    if (!t) return false;
    const int64_t r = pick_range(gd, t->primary_weapon, t->secondary_weapon, air);
    if (r < 0) return false;
    // .c:36-39: from the blockFrom square centre to the target square centre
    return orig_4970f0_in_range(u.bf_x * 32 + 16, u.bf_y * 32 + 16, (tx & 0xffff) * 32 + 16, (ty & 0xffff) * 32 + 16,
                                static_cast<uint32_t>(r));
}

bool orig_497140_can_bldg_attack_tile(const GameWorld& w, const GameData& gd, const BuildingEntity& b, int tx, int ty,
                                      bool air) {
    (void)w;
    const auto& bt = gd.buildings[b.type];
    const int64_t r = pick_range(gd, bt.primary_weapon, bt.secondary_weapon, air);
    if (r < 0) return false;
    int ox = 0, oy = 0;
    bldg_origin(gd, b, &ox, &oy);                                     // 0x497140.c:31-33
    return orig_4970f0_in_range(ox, oy, (tx & 0xffff) * 32 + 16, (ty & 0xffff) * 32 + 16, static_cast<uint32_t>(r));
}

void orig_497390_closest_bldg_tile(const GameData& gd, const BuildingEntity& b, int x, int y, int* ox, int* oy) {
    // 0x497390.c:27-54: rows y outer, columns x inner over the +0x54 mask; strict "<" except that a
    // best of 0 is replaced by every later square ("uVar7 < uVar9 || uVar9 == 0").
    const uint32_t mask = gd.buildings[b.type].impassable_mask;
    uint32_t best = 0;
    uint32_t bit = 1;
    *ox = b.tile_x;
    *oy = b.tile_y;
    for (int row = 0; row < 4; ++row) {
        const int cy = b.tile_y + row;
        for (int col = 0; col < 4; ++col) {
            const int cx = b.tile_x + col;
            if ((mask & bit) != 0) {
                const uint32_t d = static_cast<uint32_t>((cx - x) * (cx - x) + (cy - y) * (cy - y));
                if (d < best || best == 0) {
                    *ox = cx;
                    *oy = cy;
                    best = d;
                }
            }
            bit <<= 1;
        }
    }
}

uint8_t orig_45dfe0_dir(int x0, int y0, int x1, int y1) {
    // 0x45dfe0.c:18-22: a = Angle4096(x0 - x1, y1 - y0) (0x49e160 takes (-dx, dy)); ((a + 0x40) & 0xfff) >> 7
    const uint32_t a = angle4096_vec(x1 - x0, y1 - y0);
    return static_cast<uint8_t>(((a + 0x40u) & 0xfffu) >> 7);
}

// ---------------------------------------------------------------------------------------------
// Cloak
// ---------------------------------------------------------------------------------------------
bool template_can_cloak(const GameData& gd, uint8_t type) {
    if (type >= gd.units.size()) return false;
    const auto& t = gd.units[type];
    return (t.default_unit_flags & 0x10u) != 0 || t.behavior == 12 || name_is(t.template_name, "Stealth Raider");
}

bool orig_49f5f0_is_cloaked(const UnitEntity& u) {
    // 0x49f5f0.c:18-25
    if ((u.uflags & 0x10u) == 0) return false;
    if ((u.uflags & 4u) != 0) return true;
    return u.stealth_fade_step > 1;
}

bool orig_49f580_cloak(UnitEntity& u) {
    // 0x49f580.c:17-29
    if ((u.uflags & 0x10u) == 0) return false;
    if (u.stealth_fade_step == 0) u.stealth_fade_step = 0x16;
    else u.stealth_fade_step = static_cast<uint8_t>(0x16 - u.stealth_fade_step);
    u.uflags |= 4u;
    return true;
}

bool orig_49f5c0_uncloak(UnitEntity& u) {
    // 0x49f5c0.c:15-21
    if ((u.uflags & 4u) == 0 || u.stealth_fade_step != 0) return false;
    u.stealth_fade_step = 0x16;
    u.uflags &= ~4u;
    return true;
}

int cloak_display_level(const UnitEntity& u) {
    const int f = std::min<int>(u.stealth_fade_step, 22);
    return (u.uflags & 4u) != 0 ? 22 - f : f;
}

bool orig_49f750_detect(const GameWorld& w, const GameData& gd, int x, int y, uint8_t side, int r) {
    // 0x49f750.c:21-67: squares [x-r .. min(x+1+r, W-1)) x [y-r .. min(y+1+r, H-1)), lower bounds
    // clamped to 0; a square whose side bits differ from `side` holding infantry, or a wall/turret
    // corner (0x400) of a building with a primary weapon, detects.
    const int W = w.mission.width, H = w.mission.height;
    int x0 = (x & 0xff) - r; if (x0 < 0) x0 = 0;
    int y0 = (y & 0xff) - r; if (y0 < 0) y0 = 0;
    int x1 = (x & 0xff) + 1 + r; if (x1 > W - 1) x1 = W - 1;
    int y1 = (y & 0xff) + 1 + r; if (y1 > H - 1) y1 = H - 1;
    bool hit = false;
    for (int cy = y0; cy < y1; ++cy) {
        for (int cx = x0; cx < x1; ++cx) {
            const uint32_t f = w.mission.at(cx, cy).oflags;
            if ((f & 7u) == (side & 0xffu)) continue;
            if ((f & 0x3e0u) != 0) {
                hit = true;
            } else if ((f & 0x400u) != 0) {
                const int bi = building_on_tile(w, gd, cx, cy);
                if (bi >= 0 && gd.buildings[w.mission.buildings[static_cast<size_t>(bi)].type].primary_weapon != -1) hit = true;
            }
        }
    }
    return hit;
}

void orig_49f610_update_cloak(GameWorld& w, const GameData& gd, UnitEntity& u) {
    const uint32_t f0 = u.uflags;
    bool done = false;
    if ((f0 & 0x10u) == 0 && u.stealth_fade_step == 0) {             // 0x49f610.c:20-23
        u.uflags &= ~4u;
        return;
    }
    // .c:24-26 deselects a cloaked unit of another side for the local player (+0x19): presentation,
    // depends on the local side, not ported.
    if (u.stealth_fade_step != 0) --u.stealth_fade_step;              // .c:27-29
    if (u.stealth_fade_step != 0) return;                             // .c:30-32
    if ((f0 & 4u) == 0) {                                             // .c:33-36
        if (orig_49f750_detect(w, gd, u.bf_x, u.bf_y, u.side & 7u, 1)) done = true;
    } else if (u.ticks_since_attacked < 5 || u.st == 0x20 || u.st == 0x1f) {   // .c:37-39
        orig_49f5c0_uncloak(u);
        done = true;
    } else if (orig_49f750_detect(w, gd, u.bf_x, u.bf_y, u.side & 7u, 1)) {    // .c:41-46
        orig_49f5c0_uncloak(u);
        done = true;
    }
    const auto* t = utmpl(gd, u);
    const int tmpl_hp = t ? t->max_hp : u.max_hp;
    if (u.hp < static_cast<int>(static_cast<uint32_t>(tmpl_hp) / 3u) && orig_49f5f0_is_cloaked(u)) {   // .c:49-54
        orig_49f5c0_uncloak(u);
        return;
    }
    if (!done && (u.uflags & 4u) == 0) {                              // .c:55-68
        const bool hold = (u.ticks_since_attacked < 5 || u.st == 0x20 || u.st == 0x1f);
        const uint8_t rof3 = static_cast<uint8_t>(((t ? t->rate_of_fire : 0) >> 3) + 1);
        if (!hold && rof3 < u.fired_ago && u.st != 0x12 && u.st != 0x13) orig_49f580_cloak(u);
    }
}

void orig_455480_uncloak_remaining(GameWorld& w, const GameData& gd) {
    // 0x455480.c:21-41 for side (tick & 7) while 0x6b87c0[side] == 0: when every ground unit of the side
    // is cloaked (+0x08 & 4), uncloak the first one. [GAP] 0x6b87c0 is read as "no buildings left",
    // the condition our previous step_uncloak_remaining_stealth used.
    const uint8_t s = static_cast<uint8_t>(w.tick & 7u);
    for (const auto& b : w.mission.buildings) {
        if (b.alive && (b.side & 7u) == s && b.type < gd.buildings.size() && gd.buildings[b.type].behavior != 14 &&
            gd.buildings[b.type].behavior != 15)
            return;
    }
    bool any_cloaked = false, any_visible = false;
    int first = -1;
    for (size_t i = 0; i < w.mission.units.size(); ++i) {
        const auto& u = w.mission.units[i];
        if (!in_list(u) || (u.side & 7u) != s || u.type >= gd.units.size()) continue;
        if (gd.units[u.type].behavior == 5) continue;                 // .c:27 (aircraft are not in our list)
        if ((u.uflags & 4u) == 0) {
            any_visible = true;
        } else {
            any_cloaked = true;
            if (first < 0) first = static_cast<int>(i);
        }
    }
    if (any_cloaked && !any_visible) orig_49f5c0_uncloak(w.mission.units[static_cast<size_t>(first)]);
}

// ---------------------------------------------------------------------------------------------
// Target scans
// ---------------------------------------------------------------------------------------------
namespace {

// 0x4a4900 EnemyUnitInRange(cx, cy, side, radius, &x, &y, &side, &idx, w1, w2, p11, air, worm).
// p11 == 0 -> 0x4a5270 skips cloaked units. Every caller in the binary passes p11 = 0.
bool orig_4a4900_enemy_unit_in_range(const GameWorld& w, const GameData& gd, int cx, int cy, uint8_t side,
                                     uint32_t radius, int w1, int w2, bool air, bool worm, ScanHit* hit) {
    const auto& m = w.mission;
    uint32_t r;                                                       // 0x4a4900.c:48-60
    if (radius == 0) {
        r = wrange(gd, w1);
        if (weapon_ok(gd, w2)) {
            r = wrange(gd, w2);
            if (r < wrange(gd, w1)) r = wrange(gd, w1);
        }
    } else {
        r = radius;
    }
    // ground units (.c:61-108): the start square itself is never tested (the spiral steps first)
    {
        uint8_t len = 1, cnt = 1, dir = 0;
        uint8_t x = static_cast<uint8_t>(sq(cx)), y = static_cast<uint8_t>(sq(cy));
        const int steps = static_cast<int>((r * 2) >> 5) + 2;
        if (steps > 1) {
            do {
                x = static_cast<uint8_t>(x + kSpiralDx[dir]);
                y = static_cast<uint8_t>(y + kSpiralDy[dir]);
                if (--cnt == 0) {
                    cnt = static_cast<uint8_t>(len + kSpiralInc[dir]);
                    len = cnt;
                    dir = static_cast<uint8_t>((dir + 1) & 3);
                }
                if (x < m.width && y < m.height) {
                    const uint32_t f = m.at(x, y).oflags;
                    if ((f & 0x3e8u) != 0 && m.diplomacy[side & 7u][f & 7u] == 1) {     // .c:82-86 (& 1000)
                        const int tcx = x * 32 + 16, tcy = y * 32 + 16;
                        uint8_t os = 0xff;
                        const int k = unit_on_tile(w, gd, static_cast<uint32_t>(tcx), static_cast<uint32_t>(tcy), &os, true);
                        if (k >= 0) {
                            const auto& t = m.units[static_cast<size_t>(k)];
                            if (t.alive && t.st != 0x11 && orig_4970f0_in_range(cx, cy, tcx, tcy, r)) {   // .c:90-92
                                hit->x = px(t.x_fp);
                                hit->y = px(t.y_fp);
                                hit->side = os;
                                hit->obj.kind = kObjUnit;
                                hit->obj.index = k;
                                return true;
                            }
                        }
                    }
                }
            } while (static_cast<int>(len) < steps);
        }
    }
    if (radius != 0) return false;                                    // .c:110-112
    if (air && (waa(gd, w1) || waa(gd, w2))) {                        // .c:113-117, disasm 0x4a4c40-0x4a4d7e
        if (!weapon_ok(gd, w2) || !waa(gd, w1) || !waa(gd, w2)) {
            if (waa(gd, w1)) r = wrange(gd, w1);                      // only-secondary-AA keeps r (.c:118-122)
        } else {
            r = wrange(gd, w1);
            if (r <= wrange(gd, w2)) r = wrange(gd, w2);
        }
        uint8_t len = 1, cnt = 1, dir = 0;
        uint8_t x = static_cast<uint8_t>(sq(cx)), y = static_cast<uint8_t>(sq(cy));
        const int steps = static_cast<int>((r * 2) >> 5) + 2;
        if (steps > 1) {
            while (true) {
                y = static_cast<uint8_t>(y + kSpiralDy[dir]);
                x = static_cast<uint8_t>(x + kSpiralDx[dir]);
                if (--cnt == 0) {
                    cnt = static_cast<uint8_t>(len + kSpiralInc[dir]);
                    len = cnt;
                    dir = static_cast<uint8_t>((dir + 1) & 3);
                }
                if (x < m.width && y < m.height && (m.at(x, y).oflags & 0x800000u) != 0) {
                    for (int s = 0; s < 8; ++s) {                     // disasm 0x4a4c85-0x4a4d15
                        if (m.diplomacy[side & 7u][s] != 1) continue;
                        for (size_t i = 0; i < m.units.size(); ++i) {
                            const auto& a = m.units[i];
                            // the side list +0x08: a unit in state 0x11 is still in it (disasm 0x8fc980 tests
                            // no state)
                            if (!in_list(a) || (a.side & 7u) != static_cast<uint8_t>(s)) continue;
                            // 0x8fc980: +0x08 & 0x40 and not 0x8000000 (delivery carriers)
                            if ((a.uflags & 0x40u) == 0 || (a.uflags & 0x8000000u) != 0) continue;
                            if (a.type == gd.special_indices.unit_frigate) continue;   // 0x4a4cb1 [0x6d60e6]
                            // disasm 0x4a4cba-0x4a4cd2: (blockTo x or blockFrom x) and (blockFrom y or blockTo y)
                            if (a.bt_x != x && a.bf_x != x) continue;
                            if (a.bf_y != y && a.bt_y != y) continue;
                            if (!orig_4970f0_in_range(cx, cy, x * 32 + 16, y * 32 + 16, r)) continue;
                            hit->x = px(a.x_fp);
                            hit->y = px(a.y_fp);
                            hit->side = static_cast<uint8_t>(s);
                            hit->obj.kind = kObjAir;
                            hit->obj.index = static_cast<int>(i);
                            return true;
                        }
                    }
                }
                if (steps <= static_cast<int>(len)) break;
            }
        }
    }
    if (worm) {                                                       // .c:173-219
        uint32_t rw = wrange(gd, w1);
        if (weapon_ok(gd, w2) && wrange(gd, w1) <= wrange(gd, w2)) rw = wrange(gd, w2);
        uint8_t len = 1, cnt = 1, dir = 0;
        uint8_t x = static_cast<uint8_t>(sq(cx)), y = static_cast<uint8_t>(sq(cy));
        const int steps = static_cast<int>((rw * 2) >> 5) + 2;
        if (steps > 1) {
            do {
                x = static_cast<uint8_t>(x + kSpiralDx[dir]);
                y = static_cast<uint8_t>(y + kSpiralDy[dir]);
                if (--cnt == 0) {
                    cnt = static_cast<uint8_t>(len + kSpiralInc[dir]);
                    len = cnt;
                    dir = static_cast<uint8_t>((dir + 1) & 3);
                }
                if (x < m.width && y < m.height && (m.at(x, y).oflags & 0x1000000u) != 0) {
                    for (int s = 0; s < 8; ++s) {                     // every side, no relation test
                        for (size_t i = 0; i < m.units.size(); ++i) {
                            const auto& t = m.units[i];
                            if (!t.alive || (t.side & 7u) != static_cast<uint8_t>(s) || t.type >= gd.units.size()) continue;
                            // 0x4a4900.c:220-222: state 0x1b, not submerged (+0x08 & 4), blockFrom == square
                            if (t.st != OrigState::Worm1B || (t.uflags & 4u) != 0) continue;
                            if (t.bf_x != x || t.bf_y != y) continue;
                            if (!orig_4970f0_in_range(cx, cy, x * 32 + 16, y * 32 + 16, rw)) continue;
                            hit->x = px(t.x_fp);
                            hit->y = px(t.y_fp);
                            hit->side = static_cast<uint8_t>(s);
                            hit->obj.kind = kObjUnit;
                            hit->obj.index = static_cast<int>(i);
                            return true;
                        }
                    }
                }
            } while (static_cast<int>(len) < steps);
        }
    }
    return false;
}

// 0x4a4fd0 EnemyBuildingInRange(cx, cy, side, &x, &y, &side, &idx, w1, w2, turrets_only).
bool orig_4a4fd0_enemy_bldg_in_range(const GameWorld& w, const GameData& gd, int cx, int cy, uint8_t side, int w1,
                                     int w2, bool turrets_only, ScanHit* hit) {
    const auto& m = w.mission;
    uint32_t r = weapon_ok(gd, w2) ? wrange(gd, w2) : 0u;             // 0x4a4fd0.c:31-39
    if (r <= wrange(gd, w1)) r = wrange(gd, w1);
    uint8_t len = 1, cnt = 1, dir = 0;
    uint8_t y = static_cast<uint8_t>(sq(cy));
    uint8_t x = static_cast<uint8_t>(sq(cx));
    const int steps = static_cast<int>((r * 2) >> 5) + 2;
    if (steps < 2) return false;
    do {                                                              // .c:49-90: test, then step
        if (x < m.width && y < m.height) {
            const uint32_t f = m.at(x, y).oflags;
            if ((f & 0x10u) != 0 && m.diplomacy[side & 7u][f & 7u] == 1) {
                const int bi = building_on_tile(w, gd, x, y);        // 0x4a5640
                if (bi >= 0) {
                    const auto& b = m.buildings[static_cast<size_t>(bi)];
                    const uint8_t beh = gd.buildings[b.type].behavior;
                    if (beh != 0x0e && (!turrets_only || beh == 0x10) &&
                        orig_4970f0_in_range(cx, cy, x * 32 + 16, y * 32 + 16, r)) {
                        hit->x = x * 32 + 16;
                        hit->y = y * 32 + 16;
                        hit->side = b.side & 7u;
                        hit->obj.kind = kObjBldg;
                        hit->obj.index = bi;
                        return true;
                    }
                }
            }
        }
        x = static_cast<uint8_t>(x + kSpiralDx[dir]);
        y = static_cast<uint8_t>(y + kSpiralDy[dir]);
        if (--cnt == 0) {
            cnt = static_cast<uint8_t>(len + kSpiralInc[dir]);
            len = cnt;
            dir = static_cast<uint8_t>((dir + 1) & 3);
        }
    } while (static_cast<int>(len) < steps);
    return false;
}

uint8_t target_armour(const GameWorld& w, const GameData& gd, const ObjRef& r) {
    // 0x49e9d0.c:28-37: unit -> template +0x02, building -> template +0x05, none -> 0
    if (r.kind == kObjUnit) {
        const auto& t = w.mission.units[static_cast<size_t>(r.index)];
        return t.type < gd.units.size() ? gd.units[t.type].armour_type : 0;
    }
    if (r.kind == kObjAir) {
        const auto& a = w.mission.units[static_cast<size_t>(r.index)];
        return a.type < gd.units.size() ? gd.units[a.type].armour_type : 0;
    }
    if (r.kind == kObjBldg) {
        const auto& b = w.mission.buildings[static_cast<size_t>(r.index)];
        return b.type < gd.buildings.size() ? gd.buildings[b.type].armour_type : 0;
    }
    return 0;
}

// Modern per-side shroud reveal of the shooter's square for the target's allies (replaces the
// original's local-player 5x5 reveal 0x495b90.c:106-121; kept from our previous firing code).
void reveal_shooter(GameWorld& w, uint8_t shooter_side, uint8_t target_side, int sx, int sy) {
    // 0x495b90.c:98-110: only the side that was shot at (DAT_00798544 == tside in the original, which keeps
    // one shroud per machine; ours keeps one per side) sees the shooter's square; no alliance test
    (void)shooter_side;
    if (target_side >= 8u || !w.mission.in_bounds(sx, sy)) return;
    w.mission.at(sx, sy).explored_mask |= static_cast<uint8_t>(1u << target_side);
    const uint8_t ps = w.player_side();
    if (target_side == ps && w.mission.at(sx, sy).shroud != 0) {
        w.mission.at(sx, sy).shroud = 0;
        w.update_shroud_tiles(sx - 2, sy - 2, sx + 2, sy + 2);
    }
}

// TurnTurret 0x493f40 (it stores the wanted direction in +0x56 itself, disasm 0x493f60).
void turn_turret(UnitEntity& u, uint8_t dir, const GameData& gd) {
    origmove::orig_493f40_turn_turret(u, dir, gd);
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// 0x495b90 ShootTarget(unit, side, idx, tx, ty, tside, tidx, kind)
// ---------------------------------------------------------------------------------------------
namespace {
void orig_495b90_shoot_target(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui, int tx, int ty,
                              uint8_t tside, const ObjRef& tobj, int kind) {
    UnitEntity& u = w.mission.units[static_cast<size_t>(ui)];
    const auto& ut = gd.units[u.type];
    int ux = px(u.x_fp), uy = px(u.y_fp);                             // 0x495b90.c:30-31
    // .c:32-35 primary weapon -1: "told to shoot" is only logged, the shot goes on
    if ((ux & 0xffff) == tx && (uy & 0xffff) == ty) return;          // .c:40
    const uint8_t dir = orig_45dfe0_dir(ux & 0xffff, uy & 0xffff, tx, ty);   // .c:41
    const bool turret = ut.has_independent_turret != 0;               // 0x77e276
    const uint8_t cur = turret ? u.turret_facing : u.facing;          // .c:42-47
    if (cur != dir) {                                                 // .c:131-141
        if (!turret) {
            origmove::orig_493eb0_turn_body(u, dir, gd);
        } else {
            turn_turret(u, dir, gd);
            if ((u.uflags & 0x8000u) != 0) {                          // .c:136 unit +0x08 & 0x8000
                u.move_turn_cd = 0;
                origmove::orig_493eb0_turn_body(u, dir, gd);
            }
        }
        return;
    }
    if (orig_49f5f0_is_cloaked(u)) {                                  // .c:48-52: this tick only uncloaks
        orig_49f5c0_uncloak(u);
        return;
    }
    // .c:53-75 muzzle explosion + barrel offset; .c:76-96 weapon choice and scatter; .c:122-126
    // ModelAddBullet. fire_weapon (world.cpp) does the muzzle explosion, the scatter sim_rand pair
    // (0x495b90.c:89-96, "already checked equal" in re/claude_audit/02) and ModelAddBullet in this order.
    // .c:57-68: the barrel / muzzle-explosion facing is +0x55 when template +0x18 (turret art) != -1, else +0x54
    const uint8_t bdir = (ut.turret_art != -1) ? u.turret_facing : u.facing;
    const int blen = ut.barrel_length_idx;
    int mx = ux, my = uy;
    // .c:70-75: table 0x6e9840 / 0x704a98 entry [dir * 512 + barrel * 32], (v + (v >> 31 & 0xffff)) >> 16
    mx += px(origair::orig_6e9840(bdir, static_cast<uint32_t>(blen) * 32u));
    my -= px(origair::orig_704a98(bdir, static_cast<uint32_t>(blen) * 32u));
    const int ddx = (mx & 0xffff) - tx, ddy = (my & 0xffff) - ty;
    const uint32_t d2 = static_cast<uint32_t>(ddx * ddx + ddy * ddy);
    const int dist = static_cast<int>(static_cast<uint16_t>(isqrt64(d2)));   // fild qword; fsqrt; __ftol (exact)
    const bool air = (tobj.kind == kObjAir);
    const int wpn = w.choose_best_weapon_int(u, dist, target_armour(w, gd, tobj), air, gd);   // 0x49e9d0
    // .c:84-86 no weapon (< 0) is only logged: the muzzle explosion, the scatter draws and the flags below still
    // happen, ModelAddBullet refuses the type (fire_weapon)
    u.fired_ago = 0;                                                  // .c:87 +0x2b = 0
    reveal_shooter(w, u.side & 7u, tside, u.bt_x, u.bt_y);
    const int bullet_tid = (kind == 1) ? encode_target(w, tobj) : 0;  // .c:118-121
    w.fire_weapon(u.side, wpn, u.x_fp, u.y_fp, tx << 16, ty << 16, bullet_tid < 0 ? -bullet_tid : bullet_tid,
                  kind != 1, gd, audio, air, ut.muzzle_flash_explosion, bdir, blen, u.id);
    UnitEntity& v = w.mission.units[static_cast<size_t>(ui)];
    v.uflags |= 2u;                                                   // .c:124 +0x08 |= 2
    v.fire_cooldown = ut.rate_of_fire;                                // .c:125 +0x1c = template +0x0e
    v.fire_anim_ticks = 10;                                           // presentation
    origstates::orig_494050_set_action(v, gd, 2);                     // .c:125 0x494050(u, 2)
}
}  // namespace

// ---------------------------------------------------------------------------------------------
// 0x496480(unit, side, idx, &tside, &tidx): fire at the current target or scan for one.
// ---------------------------------------------------------------------------------------------
bool orig_496480_fire_or_scan(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity& u = w.mission.units[static_cast<size_t>(ui)];
    const auto& ut = gd.units[u.type];
    const uint8_t side = u.side & 7u;
    if (u.fire_cooldown != 0) return true;                            // 0x496480.c:30-32
    const int w1 = ut.primary_weapon, w2 = ut.secondary_weapon;
    if (w1 == -1 && w2 == -1) return false;                           // .c:36-38
    const ObjRef cur = resolve_target(w, u.target_entity_id, u.target_is_air);
    if (cur.kind != kObjNone && obj_side(w, cur) != side) {           // .c:39
        if (cur.kind == kObjUnit || cur.kind == kObjAir) {            // .c:47-60
            int x = 0, y = 0, a = 0, b = 0, c = 0, d = 0;
            obj_unit_pos(w, cur, &x, &y, &a, &b, &c, &d);
            if (orig_497270_can_unit_attack_tile(gd, u, sq(x), sq(y), false)) {
                orig_495b90_shoot_target(w, gd, audio, ui, x, y, obj_side(w, cur), cur, 1);
                return true;
            }
        } else if (gd.buildings[w.mission.buildings[static_cast<size_t>(cur.index)].type].behavior == 0x10) {   // .c:62-74
            int bx = 0, by = 0;
            orig_497390_closest_bldg_tile(gd, w.mission.buildings[static_cast<size_t>(cur.index)], u.bf_x, u.bf_y, &bx, &by);
            if (orig_497270_can_unit_attack_tile(gd, u, bx, by, false)) {
                orig_495b90_shoot_target(w, gd, audio, ui, bx * 32 + 16, by * 32 + 16, obj_side(w, cur), cur, 2);
                return true;
            }
        }
    }
    const int cx = u.bf_x * 32 + 16, cy = u.bf_y * 32 + 16;          // .c:77-79
    ScanHit h;
    if (!orig_4a4900_enemy_unit_in_range(w, gd, cx, cy, side, 0, w1, w2, true, true, &h)) {
        if (!orig_4a4fd0_enemy_bldg_in_range(w, gd, cx, cy, side, w1, w2, true, &h)) return false;   // .c:82-86
        set_target(w, w.mission.units[static_cast<size_t>(ui)], h.obj);   // .c:87-88
        orig_495b90_shoot_target(w, gd, audio, ui, h.x, h.y, h.side, h.obj, 2);
        return true;
    }
    set_target(w, w.mission.units[static_cast<size_t>(ui)], h.obj);   // .c:91-92
    if (h.obj.kind == kObjUnit) {                                     // .c:93-99
        const auto& t = w.mission.units[static_cast<size_t>(h.obj.index)];
        if (t.type < gd.units.size() && gd.units[t.type].behavior == 5) {
            uint8_t s2 = 0;
            if (unit_on_tile(w, gd, static_cast<uint32_t>(h.x), static_cast<uint32_t>(h.y), &s2, false) >= 0) return true;
        }
    }
    orig_495b90_shoot_target(w, gd, audio, ui, h.x, h.y, h.side, h.obj, 1);
    return true;
}

bool order_target_is_not_combat(const UnitEntity& u) {
    // [bridge] RepairAtPad mirrors the pad +0x5a in target_entity_id (orig_states.cpp sync_order).
    // CaptureBuilding: the building is the original +0x0c target (ProcessOrder attack-building case).
    return u.order == UnitOrder::RepairAtPad;
}

int combat_target_id(const UnitEntity& u) { return order_target_is_not_combat(u) ? 0 : u.target_entity_id; }

bool orig_496480_fire_or_scan_bridged(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity& u = w.mission.units[static_cast<size_t>(ui)];
    if (!order_target_is_not_combat(u)) return orig_496480_fire_or_scan(w, gd, audio, ui);
    const int keep = u.target_entity_id;
    const bool keep_air = u.target_is_air;
    u.target_entity_id = 0;
    u.target_is_air = false;
    const bool r = orig_496480_fire_or_scan(w, gd, audio, ui);
    UnitEntity& v = w.mission.units[static_cast<size_t>(ui)];
    v.target_entity_id = keep;
    v.target_is_air = keep_air;
    return r;
}

void orig_494210_idle_turret(GameWorld& w, UnitEntity& u, const GameData& gd) {
    // 0x494210.c:17-27: one sim_rand when the turret has reached +0x56 (+0x56 starts at 0, 0x45593e.c:101)
    const auto* t = utmpl(gd, u);
    if (!t || t->has_independent_turret == 0) return;
    if (u.turret_facing == u.idle_turret_goal) {
        const uint32_t r = w.sim_rand();
        if (r < 0x1f) u.idle_turret_goal = static_cast<uint8_t>(r & 0x1f);
    }
    turn_turret(u, u.idle_turret_goal, gd);
}

// ---------------------------------------------------------------------------------------------
// 0x496b00 AttackUnit / 0x496d10 AttackBuilding / 0x496ff0 AttackTile
// ---------------------------------------------------------------------------------------------
namespace {

int move_unit(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    return origmove::orig_494260_move_unit(w, gd, audio, ui);
}

bool orig_496b00_attack_unit(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity* u = &w.mission.units[static_cast<size_t>(ui)];
    const ObjRef t = resolve_target(w, u->target_entity_id, u->target_is_air);
    if (u->target_entity_id == 0) {                                   // 0x496b00.c:18-29
        if (static_cast<uint8_t>(u->move_steps) != 0) {
            move_unit(w, gd, audio, ui);
            return true;
        }
        return false;                                                 // (+ debug log when blockTo is marked)
    }
    // .c:37-39: a unit (kind 1) not in state 0x11 whose blockTo is on the map. Dead targets are not
    // found by resolve_target (our dead units are not "alive"; dying ones are state 0x11).
    if (t.kind == kObjUnit || t.kind == kObjAir) {
        int x = 0, y = 0, bfx = 0, bfy = 0, btx = 0, bty = 0;
        obj_unit_pos(w, t, &x, &y, &bfx, &bfy, &btx, &bty);
        if (btx < w.mission.width && bty < w.mission.height) {
            const bool in_range = orig_497270_can_unit_attack_tile(gd, *u, bfx, bfy, false);   // .c:40
            if (in_range && static_cast<uint8_t>(u->move_steps) == 0) {
                if (u->fire_cooldown == 0) {                          // .c:42-51
                    u->dest_x = u->bf_x;
                    u->dest_y = u->bf_y;
                    orig_495b90_shoot_target(w, gd, audio, ui, x, y, obj_side(w, t), t, 1);
                }
                return true;
            }
            u->dest_x = static_cast<uint8_t>(btx);                    // .c:55-57: chase the target's blockTo
            u->dest_y = static_cast<uint8_t>(bty);
            move_unit(w, gd, audio, ui);
            return true;
        }
    }
    if (static_cast<uint8_t>(u->move_steps) != 0) {                   // .c:59-62
        move_unit(w, gd, audio, ui);
        return true;
    }
    return false;
}

bool orig_496d10_attack_building(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity* u = &w.mission.units[static_cast<size_t>(ui)];
    const ObjRef t = resolve_target(w, u->target_entity_id, false);
    if (u->target_entity_id == 0) {                                   // 0x496d10.c:22-27
        if (static_cast<uint8_t>(u->move_steps) != 0) {
            move_unit(w, gd, audio, ui);
            return true;
        }
        return false;
    }
    if (t.kind == kObjBldg) {                                         // .c:37 (+0x30 != 0x11: alive)
        const auto& b = w.mission.buildings[static_cast<size_t>(t.index)];
        const int ux = px(u->x_fp), uy = px(u->y_fp);
        const uint8_t beh = gd.units[u->type].behavior;
        if (beh == 3 || beh == 4) {                                   // .c:40-69 engineer / saboteur
            int ex = 0, ey = 0;
            if (origstates::orig_4a47f0_adjacent_square(gd, ux, uy, b, &ex, &ey) &&   // .c:41
                static_cast<uint8_t>(u->move_steps) == 0) {
                const uint32_t bflags = origbldg::flags28(b);                 // +0x28
                const uint32_t tflags = gd.buildings[b.type].default_bldg_flags;
                if ((bflags & 0x100000cu) != 0 ||                     // .c:43-46
                    (beh == 3 && (tflags & 0x400u) == 0) ||           // .c:47-51
                    (beh == 4 && (tflags & 0x200u) == 0)) {           // .c:52-56
                    w.set_unit_state(*u, 2, gd);
                    return true;
                }
                // .c:57-65: 0x44e120 unmark the unit, +0x48/+0x49 = the building square, SetState(0x17),
                // +0x08 |= 0x400000, building +0x28 |= 0x1000000, uncloak 0x49f5c0
                const int32_t keep_speed = u->move_speed_fp;          // +0x00 stays (MoveUnitSimple reads it)
                w.release_unit_tile_claims(*u, gd);                   // our older step fields
                u->move_speed_fp = keep_speed;
                u->dest_x = static_cast<uint8_t>(ex);
                u->dest_y = static_cast<uint8_t>(ey);
                w.set_unit_state(*u, 0x17, gd);
                u->uflags |= 0x400000u;
                w.mission.buildings[static_cast<size_t>(t.index)].being_entered = true;
                orig_49f5c0_uncloak(*u);
                origmap::orig_sync_objects(w, gd);                    // the unit's marks go now (0x44e120)
                return true;
            }
            int gx = 0, gy = 0;                                       // .c:87-91
            orig_497390_closest_bldg_tile(gd, b, static_cast<uint32_t>(ux) >> 5, static_cast<uint32_t>(uy) >> 5, &gx, &gy);
            u->dest_x = static_cast<uint8_t>(gx);
            u->dest_y = static_cast<uint8_t>(gy);
            move_unit(w, gd, audio, ui);
            return true;
        }
        int bx = 0, by = 0;
        orig_497390_closest_bldg_tile(gd, b, sq(ux), sq(uy), &bx, &by);   // 0x497550 -> 0x497390 + 0x497270
        const bool in_range = orig_497270_can_unit_attack_tile(gd, *u, bx, by, false);
        if (in_range && static_cast<uint8_t>(u->move_steps) == 0) {   // .c:72-84
            if (u->fire_cooldown == 0) {
                u->dest_y = u->bt_y;
                u->dest_x = u->bt_x;
                orig_495b90_shoot_target(w, gd, audio, ui, bx * 32 + 16, by * 32 + 16, b.side & 7u, t, 2);
            }
            return true;
        }
        int gx = 0, gy = 0;                                           // .c:87-91
        orig_497390_closest_bldg_tile(gd, b, static_cast<uint32_t>(ux) >> 5, static_cast<uint32_t>(uy) >> 5, &gx, &gy);
        u->dest_x = static_cast<uint8_t>(gx);
        u->dest_y = static_cast<uint8_t>(gy);
        move_unit(w, gd, audio, ui);
        return true;
    }
    if (static_cast<uint8_t>(u->move_steps) != 0) {                   // .c:93-96
        move_unit(w, gd, audio, ui);
        return true;
    }
    return false;
}

}  // namespace

bool orig_496ff0_attack_tile(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity& u = w.mission.units[static_cast<size_t>(ui)];
    // 0x496ff0.c:18-23: walk toward +0x48/+0x49 until it is in range
    if (static_cast<uint8_t>(u.move_steps) != 0 || !orig_497270_can_unit_attack_tile(gd, u, u.dest_x, u.dest_y, false)) {
        move_unit(w, gd, audio, ui);
        return true;
    }
    if (u.fire_cooldown != 0) return true;                            // .c:24-26
    if (u.bf_x == u.dest_x && u.bf_y == u.dest_y) return false;       // .c:27-30
    orig_495b90_shoot_target(w, gd, audio, ui, u.dest_x * 32 + 16, u.dest_y * 32 + 16, 0xff, ObjRef{}, 0);   // .c:31-32
    return true;
}

// ---------------------------------------------------------------------------------------------
// UpdateUnit 0x497b90 common part (before the state switch)
// ---------------------------------------------------------------------------------------------
void orig_497b90_header(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity& u = w.mission.units[static_cast<size_t>(ui)];
    const auto& ut = gd.units[u.type];
    const uint32_t tick = w.tick;
    const uint32_t idx = u.obj_index & 0xffffu;
    const uint8_t side = u.side & 7u;
    // [bridge] +0x08 & 0x10 = can cloak: template (0x45593e.c:42, :249-256), stealth crate
    // (0x8d4ce0.c:226) and the Saboteur's cloak order (ProcessOrder; drained below).
    const bool can_cloak = template_can_cloak(gd, u.type) || u.crate_stealthed || (ut.behavior == 4 && u.saboteur_cloaked);
    if (can_cloak) u.uflags |= 0x10u; else u.uflags &= ~0x10u;

    // .c:92-116: Saboteur cloak energy (+0x29) every 16 ticks
    if (ut.behavior == 4 && (tick & 0xfu) == 0) {
        const uint32_t f = u.uflags;
        if ((f & 0x10u) == 0) {
            if (u.cloak_energy < 0xa0) ++u.cloak_energy;
        } else if (u.cloak_energy == 0) {
            if ((f & 4u) != 0) {
                u.uflags = f & ~0x10u;
                u.saboteur_cloaked = false;
                orig_49f5c0_uncloak(u);                                // 0x497b90.c:103-106 (no sound)
            }
        } else if (u.cloak_energy > 4) {
            u.cloak_energy = static_cast<int16_t>(u.cloak_energy - 4);
        } else {
            u.cloak_energy = 0;
        }
    }
    if (u.fire_cooldown > 0) --u.fire_cooldown;                       // .c:117-119 +0x1c
    orig_49f610_update_cloak(w, gd, u);                               // .c:120

    // .c:121-143: attacker (+0x30/+0x32) dropped when it died (state 0x11)
    // (the attacker is a unit or a building: either is dropped once it is in state 0x11 or gone)
    if (u.last_attacker_id > 0 && w.find_unit(u.last_attacker_id) == nullptr) {
        const BuildingEntity* ab = w.find_building(u.last_attacker_id);
        if (!ab || !ab->alive || ab->bst == 0x11) {
            u.last_attacker_id = 0;                                   // .c:139-142 +0x32 = 0xffff (+0x30 kept)
        }
    }
    // .c:144-159 + disasm 0x497d93-0x497e48 + Gruntmods 0x8fc8a0: target validity (not for carryalls)
    if (ut.behavior != 2 && combat_target_id(u) != 0) {
        const ObjRef t = resolve_target(w, u.target_entity_id, u.target_is_air);
        bool drop = false;
        if (t.kind == kObjUnit || t.kind == kObjAir) {
            const auto& tu = w.mission.units[static_cast<size_t>(t.index)];
            if (tu.st == 0x11 || tu.st == 0x1d) {                     // 0x8fc8a0 (0x1d = sleeping worm)
                drop = true;
            } else {
                const uint32_t tf = tu.uflags | (tu.airlifted ? 0x100u : 0u);   // 0x497e1a-0x497e44
                if ((tf & 0x400104u) != 0 && w.mission.diplomacy[side][tu.side & 7u] != 0) drop = true;
                else if ((tf & 0x100u) != 0 && (tf & 0x40u) == 0) drop = true;
            }
        } else if (t.kind == kObjNone) {
            drop = true;                                              // dead (0x11) or freed slot
        }
        if (drop) clear_target(u);
    }
    // .c:166-189: smoke of a damaged vehicle (+0x27), sim_rand order verified at disasm 0x497eba-0x497f4d
    if (u.smoke_timer != 0 && ut.is_infantry == 0) {
        if (static_cast<int>(static_cast<uint32_t>(ut.max_hp) >> 1) < u.hp) {
            u.smoke_timer = 0;
        } else {
            const uint32_t r1 = w.sim_rand();
            if ((((r1 & 1u) + tick) & 3u) == 0) {
                const uint32_t r2 = w.sim_rand();
                const int oy = static_cast<int>(r2 & 3u) - 2;
                const uint32_t r3 = w.sim_rand();
                const int ox = static_cast<int>(r3 & 7u) - 4;
                w.spawn_explosion(gd.special_indices.exp_smoke3, side, (px(u.x_fp) + ox) << 16, (px(u.y_fp) + oy) << 16, gd,
                                  nullptr);
            }
            if ((tick & 3u) == 0) --u.smoke_timer;
        }
    }
    // .c:190-208: +0x2c stationary counter on the unit's phase (pixel square == blockFrom)
    if ((tick & 7u) == (idx & 7u) && (u.uflags & 0x40u) == 0) {
        if (u.bf_x == sq(px(u.x_fp)) && u.bf_y == sq(px(u.y_fp))) {
            if (u.stationary_ticks < 0xff) ++u.stationary_ticks;
        } else {
            u.stationary_ticks = 0;
        }
    }
    // .c:209-253: hit flag 1, +0x2a counter, Deviator countdown +0x2e (8-tick units)
    const bool carried = (u.uflags & 0x100u) != 0 || u.airlifted;
    if ((u.uflags & 1u) == 0) {
        if ((tick & 7u) == (idx & 7u) && !carried) {
            if (u.ticks_since_attacked < 0xff) ++u.ticks_since_attacked;
            if (u.ticks_since_attacked > 100) u.uflags &= 0xfffffff7u;        // .c:219-221 flag 8 (DoProtection 0x41c070)
            if ((u.uflags & 0x1000u) != 0 && w.is_side_alive(u.original_side, gd)) {   // .c:222 0x49fb40
                if (u.deviate_timer != 0) {
                    --u.deviate_timer;
                } else if (!origmove::orig_49d280_on_building(w, u) && (u.uflags & 0x400000u) == 0) {   // .c:227-228
                    u.uflags = (u.uflags & ~0x1000u) | 0x80u;
                    if (side != (u.original_side & 7u)) {
                        // .c:229-231: 0x46d2e0(side, +0x2d, index, 0): a new object in the old owner's list,
                        // this one enters state 0x11 (the caller runs it). Invalidates `u`.
                        origstates::orig_46d2e0_change_owner(w, gd, ui, u.original_side & 7u, false);
                        return;
                    }
                }
            }
        }
    } else {
        u.ticks_since_attacked = 0;                                   // .c:240-241
        u.uflags &= ~1u;
        if (w.is_side_alive(u.original_side, gd) && (u.uflags & 0x1000u) != 0) {   // .c:242-251
            u.deviate_timer = (u.deviate_timer < 0x1e) ? 0 : u.deviate_timer - 0x1e;
        }
    }
    // .c:255-267: fired flag 2, +0x2b counter
    if ((u.uflags & 2u) == 0) {
        if ((tick & 7u) == (idx & 7u) && u.fired_ago < 0xff) ++u.fired_ago;
    } else {
        u.fired_ago = 0;
        u.uflags &= ~2u;
    }
}

// ---------------------------------------------------------------------------------------------
// UpdateUnit 0x497b90 states 2..6
// ---------------------------------------------------------------------------------------------
namespace {

bool phase(const GameWorld& w, const UnitEntity& u) { return (u.obj_index & 7u) == (w.tick & 7u); }

void state2(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity& u = w.mission.units[static_cast<size_t>(ui)];
    const auto& ut = gd.units[u.type];
    // 0x497b90.c:272-284: debug check; infantry 0x494050(u, 0); beh 10 -> state 7
    if (ut.is_infantry != 0) origstates::orig_494050_set_action(u, gd, 0);
    if (ut.behavior == 10) w.set_unit_state(u, 7, gd);               // .c:285-288 (no break)
    if (ut.behavior == 0x0f) {                                        // .c:290-296: random destination
        const uint32_t r1 = w.sim_rand();
        u.dest_x = static_cast<uint8_t>(r1 % static_cast<uint32_t>(w.mission.width));
        const uint32_t r2 = w.sim_rand();
        u.dest_y = static_cast<uint8_t>(r2 % static_cast<uint32_t>(w.mission.height));
        w.set_unit_state(u, 7, gd);                                   // then the combat part below (no break)
    }
    // .c:297-362 carryall / frigate (beh 2 / 8), orig_air.cpp; two paths `break` out of the state
    if (ut.behavior == 2 || ut.behavior == 8) {
        if (origair::orig_497b90_state2_carrier(w, gd, ui)) return;
    }
    UnitEntity& u2 = w.mission.units[static_cast<size_t>(ui)];
    if (ut.behavior == 1) {                                           // .c:363-370 harvester on spice -> 0xc
        if (w.mission.in_bounds(u2.bf_x, u2.bf_y) && (w.mission.at(u2.bf_x, u2.bf_y).oflags & 0x700000u) != 0) {
            w.set_unit_state(u2, 0x0c, gd);
        }
        return;
    }
    if (phase(w, u2) || u2.target_entity_id != 0) {                   // .c:372-384
        if (!orig_49f5f0_is_cloaked(u2)) {
            if (!orig_496480_fire_or_scan(w, gd, audio, ui)) {
                orig_494210_idle_turret(w, w.mission.units[static_cast<size_t>(ui)], gd);
            }
        }
    }
}

void state3(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity* u = &w.mission.units[static_cast<size_t>(ui)];
    const uint8_t side = u->side & 7u;
    // guard post +0x50/+0x51 (disasm 0x498c14-0x498c2e: edi/ebp = post * 32 + 16)
    const int post_x = static_cast<uint8_t>(u->saved_goal_tx), post_y = static_cast<uint8_t>(u->saved_goal_ty);
    if (u->target_entity_id != 0 && static_cast<uint8_t>(u->move_steps) == 0) {   // .c:389 / disasm 0x498ad3-0x498aea
        const ObjRef t = resolve_target(w, u->target_entity_id, u->target_is_air);
        if (t.kind == kObjUnit || t.kind == kObjAir) {                // disasm 0x498b1c
            int x = 0, y = 0, a = 0, b = 0, c = 0, d = 0;
            obj_unit_pos(w, t, &x, &y, &a, &b, &c, &d);
            int32_t tx_fp = 0, ty_fp = 0;
            uint32_t tflags = 0;
            uint8_t tbeh = 0;
            {
                const auto& tu = w.mission.units[static_cast<size_t>(t.index)];   // units and aircraft alike
                tx_fp = tu.x_fp; ty_fp = tu.y_fp;
                tflags = tu.uflags | (tu.airlifted ? 0x100u : 0u);
                tbeh = tu.type < gd.units.size() ? gd.units[tu.type].behavior : 0;
            }
            // disasm 0x498b25-0x498b74: (dfp / 32) then / 65536, both toward zero; squared sum < 0x24
            auto tdiv = [](int32_t v) {
                int32_t a32 = (v + ((v >> 31) & 0x1f)) >> 5;
                return (a32 + ((a32 >> 31) & 0xffff)) >> 16;
            };
            const int ddx = tdiv(u->x_fp - tx_fp), ddy = tdiv(u->y_fp - ty_fp);
            if (static_cast<uint32_t>(ddx * ddx + ddy * ddy) < 0x24u && tbeh != 5) {
                if ((tflags & 0x140u) == 0) {
                    orig_496b00_attack_unit(w, gd, audio, ui);         // disasm 0x498b97
                } else if (u->fire_cooldown == 0) {                   // .c:409-415
                    orig_495b90_shoot_target(w, gd, audio, ui, x, y, obj_side(w, t), t, 1);
                }
            } else {
                clear_target(*u);                                     // .c:418-421 (+0x26 = 0xff)
            }
        } else if (t.kind == kObjBldg) {
            orig_496d10_attack_building(w, gd, audio, ui);            // .c:426-428
        }
        return;
    }
    if (static_cast<uint8_t>(u->move_steps) != 0) {                   // .c:432-436
        u->dest_x = static_cast<uint8_t>(post_x);
        u->dest_y = static_cast<uint8_t>(post_y);
        move_unit(w, gd, audio, ui);
        return;
    }
    if (!phase(w, *u) && u->target_entity_id == 0) {                  // .c:438-443
        move_unit(w, gd, audio, ui);
        return;
    }
    if (orig_496480_fire_or_scan(w, gd, audio, ui)) {                 // .c:444, disasm 0x498c9c -> LAB_0049b472
        move_unit(w, gd, audio, ui);
        return;
    }
    // Gruntmods 0x8d75e0 -> 0x498ce5: 0x4a4900 around the guard post with radius [0x986124]
    // (rules.txt guardModeRadius, 0x8d3ff0.c:63), no aircraft (p12 = 0), worms (p13 = 1, unused when
    // the radius is given).
    u = &w.mission.units[static_cast<size_t>(ui)];
    const auto& ut = gd.units[u->type];
    ScanHit h;
    if (orig_4a4900_enemy_unit_in_range(w, gd, post_x * 32 + 16, post_y * 32 + 16, side,
                                        static_cast<uint32_t>(gd.vars.guard_mode_radius), ut.primary_weapon,
                                        ut.secondary_weapon, false, true, &h)) {
        set_target(w, *u, h.obj);                                     // disasm 0x498cfa-0x498d23
        orig_496b00_attack_unit(w, gd, audio, ui);
        return;
    }
    u->dest_x = static_cast<uint8_t>(post_x);                         // disasm 0x498d31-0x498d48
    u->dest_y = static_cast<uint8_t>(post_y);
    u->path_len74 = 0;
    if (move_unit(w, gd, audio, ui) != 0) return;
    u = &w.mission.units[static_cast<size_t>(ui)];
    if (gd.units[u->type].is_infantry != 0) origstates::orig_494050_set_action(*u, gd, 0);   // disasm 0x498d58-0x498d72
    if ((u->uflags & 0x10u) != 0) return;                             // disasm 0x498d75: can cloak -> stop
    if (!orig_496480_fire_or_scan(w, gd, audio, ui)) orig_494210_idle_turret(w, w.mission.units[static_cast<size_t>(ui)], gd);
}

void state45_result(GameWorld& w, const GameData& gd, int ui, bool ok) {
    // 0x497b90.c:465-472 (LAB_00498df6): lost target -> state 7, +0x14 = 1, +0x0c = -1
    if (ok) return;
    UnitEntity& u = w.mission.units[static_cast<size_t>(ui)];
    w.set_unit_state(u, 7, gd);
    u.prev_st = OrigState::None;
    clear_target(u);
}

}  // namespace

bool orig_dispatch_combat_state(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity& u = w.mission.units[static_cast<size_t>(ui)];
    switch (u.st) {
        case 2:
            state2(w, gd, audio, ui);
            return true;
        case 3:
            state3(w, gd, audio, ui);
            return true;
        case 4:                                                       // .c:452-458
            if (static_cast<uint8_t>(u.move_steps) != 0) {
                move_unit(w, gd, audio, ui);
                return true;
            }
            state45_result(w, gd, ui, orig_496b00_attack_unit(w, gd, audio, ui));
            return true;
        case 5:                                                       // .c:459-464
            if (static_cast<uint8_t>(u.move_steps) != 0) {
                move_unit(w, gd, audio, ui);
                return true;
            }
            state45_result(w, gd, ui, orig_496d10_attack_building(w, gd, audio, ui));
            return true;
        case 6:                                                       // .c:474-476, LAB_00498f14 (:519-523)
            if (!orig_496ff0_attack_tile(w, gd, audio, ui)) w.set_unit_state(w.mission.units[static_cast<size_t>(ui)], 2, gd);
            return true;
        default:
            return false;
    }
}

// ---------------------------------------------------------------------------------------------
// State 0x11 (disasm 0x499de2-0x49a0d8)
// ---------------------------------------------------------------------------------------------
bool is_dying(const UnitEntity& u) { return !u.alive && u.st == OrigState::Dying && u.corpse2f != 0xff; }

bool orig_497b90_state11(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity& u = w.mission.units[static_cast<size_t>(ui)];
    if (!is_dying(u) || u.type >= gd.units.size()) return false;
    if (u.corpse2f == 0x2e && name_is(gd.units[u.type].template_name, "Grenadier")) {   // disasm 0x499de2-0x499e2e
        // 0x49d2e0(x, y, 0, 0x21, side, 0xffff, 0): weapon 33 at the corpse
        const int x = px(u.x_fp), y = px(u.y_fp);
        const uint8_t s = u.side & 7u;
        // (DamageTiles only: no weapon explosion is created here)
        w.apply_weapon_impact(s, 0x21, x << 16, y << 16, 0, false, gd, audio, false, 0, 0, false);
    }
    UnitEntity& v = w.mission.units[static_cast<size_t>(ui)];
    if (v.corpse2f == 0) {                                            // disasm 0x499e31-0x499f01: unmark, delete
        origair::orig_458e90_on_removed(w, gd, v);                    // 0x458e90.c:58-79 counters
        v.corpse2f = 0xff;                                            // [bridge] removed: compact_dead_entities drops it
        v.uflags &= ~0x10000000u;
        v.bt_x = v.bf_x;
        v.bt_y = v.bf_y;
        if (v.obj_index != 0xFFFFu) {
            origmove::orig_46bdb0_free_index(w, v.obj_pool_side, v.obj_index);   // the slot is freed now
            v.obj_index = 0xFFFFu;
            v.obj_pool_side = 0xFF;
        }
        origmap::orig_sync_objects(w, gd);                            // the marks go now (0x499e71-0x499ef1)
        return true;
    }
    --v.corpse2f;                                                     // disasm 0x49a09a
    origair::orig_497b90_state11_air(w, gd, audio, ui);               // disasm 0x49a0a6-0x49a0d8 (+0x08 & 0x40)
    return false;
}

// ---------------------------------------------------------------------------------------------
// Buildings: 0x49b7f0 (reload, target check, state 2) -> 0x496790 -> 0x496030
// ---------------------------------------------------------------------------------------------
namespace {

// 0x493fd0 TurnBuildingTurret (+0x21 facing, +0x36 delay, template +0x06)
void orig_493fd0_turn_bldg_turret(BuildingEntity& b, uint8_t dir, const GameData& gd) {
    const uint8_t b1 = b.turret_facing;
    if (b1 == dir) return;
    if (b.turret_turn_cd != 0) {
        --b.turret_turn_cd;
        return;
    }
    uint8_t b2;
    if (iabs(static_cast<int>(b1) - static_cast<int>(dir)) < 0x10) b2 = (b1 <= dir) ? static_cast<uint8_t>(b1 + 0x21) : static_cast<uint8_t>(b1 + 0x1f);
    else b2 = (dir < b1) ? static_cast<uint8_t>(b1 + 0x21) : static_cast<uint8_t>(b1 + 0x1f);
    b.turret_facing = b2 & 0x1fu;
    b.turret_turn_cd = gd.buildings[b.type].turret_turn_delay;
}

void orig_496030_bldg_shoot(GameWorld& w, const GameData& gd, AudioEngine* audio, int bi, int tx, int ty,
                            uint8_t tside, const ObjRef& tobj, int kind) {
    BuildingEntity& b = w.mission.buildings[static_cast<size_t>(bi)];
    const auto& bt = gd.buildings[b.type];
    if (!weapon_ok(gd, bt.primary_weapon)) return;                    // 0x496030.c:31-36 (error)
    int ox = 0, oy = 0;
    bldg_origin(gd, b, &ox, &oy);                                     // .c:37-40
    const uint8_t dir = orig_45dfe0_dir(ox & 0xffff, oy & 0xffff, tx, ty);   // .c:41
    // .c:42-44: has a turret (+0x0f) and (power > 99% or no power needed (+0x4e))
    if (bt.has_turret_weapon == 0) return;
    if (!(w.power_percent(b.side) > 99 || bt.requires_power == 0)) return;
    if (b.turret_facing != dir) {                                     // .c:120
        orig_493fd0_turn_bldg_turret(b, dir, gd);
        return;
    }
    // .c:46-55: weapon = 0x49e9d0(w1, w2, dist^2, stored target as a building). No building of the
    // game data has a secondary weapon (Templates.bin: turrets 23-25 W8, 29-31 W12), so it is w1.
    int wpn = bt.primary_weapon;
    if (weapon_ok(gd, bt.secondary_weapon)) {
        const int ddx = (ox & 0xffff) - tx, ddy = (oy & 0xffff) - ty;
        const int dist = static_cast<int>(isqrt64(static_cast<uint64_t>(ddx * ddx + ddy * ddy)));
        const auto& w1 = gd.weapons[bt.primary_weapon];
        const auto& w2 = gd.weapons[bt.secondary_weapon];
        const uint32_t r1 = static_cast<uint32_t>(w1.range_px), r2 = static_cast<uint32_t>(w2.range_px);
        const uint32_t d2 = static_cast<uint32_t>(dist * dist);
        const uint8_t arm = target_armour(w, gd, tobj);  // [GAP] the original reads the stored target as a building
        const uint32_t s1 = (w1.warhead_type < gd.num_warheads ? gd.warheads[w1.warhead_type].dmg_mult[std::min<uint8_t>(arm, 11)] : 100u) * static_cast<uint32_t>(w1.damage);
        const uint32_t s2 = (w2.warhead_type < gd.num_warheads ? gd.warheads[w2.warhead_type].dmg_mult[std::min<uint8_t>(arm, 11)] : 100u) * static_cast<uint32_t>(w2.damage);
        if (r1 < r2) wpn = (r1 * r1 < d2) ? bt.secondary_weapon : ((s2 < s1) ? bt.primary_weapon : bt.secondary_weapon);
        else if (d2 <= r2 * r2) wpn = (s2 < s1) ? bt.primary_weapon : bt.secondary_weapon;
    }
    // .c:58-64: the scatter sim_rand pair (0x921 / 0x922) from the building origin
    uint32_t stx = static_cast<uint32_t>(tx), sty = static_cast<uint32_t>(ty);
    w.shot_scatter(ox, oy, &stx, &sty);
    // .c:65-84: the muzzle explosion (template +0x8c) at the turret offset, its +0x01 = the turret facing
    if (bt.muzzle_flash_explosion >= 0 && bt.muzzle_flash_explosion < static_cast<int>(gd.explosions.size())) {
        const uint8_t art = gd.explosions[bt.muzzle_flash_explosion].art_group;
        const int nf = (art < 64) ? gd.explosion_art_frames[art] : 0;
        const uint32_t eflags = (bt.muzzle_flash_explosion < 64) ? gd.explosion_default_flags[bt.muzzle_flash_explosion]
                                                                 : ((art < 64) ? gd.explosion_default_flags[art] : 0u);
        int half_h = 16;
        if (bt.turret_art_group >= 0 && bt.turret_art_group < 120) {
            const uint8_t tidx = bt.turret_angle_lut[b.turret_facing & 31u];
            // .c:66-70: image +0x1a (the art width) / 2 of the turret frame
            if (tidx < 32 && gd.building_body[bt.turret_art_group][tidx]) half_h = gd.building_body[bt.turret_art_group][tidx]->aligned_w >> 1;
        }
        const int bot_y = (b.y_fp != 0) ? (b.y_fp >> 16) : ((b.tile_y + bt.tiles_h) * 32);
        const int32_t mx_fp = (b.tile_x * 32 + bt.turret_offset_x + half_h) << 16;
        const int32_t my_fp = (bot_y + bt.turret_offset_y - half_h) << 16;
        const int dir_frm = ((eflags & 0x400u) != 0 && nf > 0)
                                ? ((nf == 32) ? static_cast<int>(b.turret_facing & 31u) : static_cast<int>(((b.turret_facing & 31u) * nf) / 32))
                                : 0;
        w.spawn_explosion(bt.muzzle_flash_explosion, b.side, mx_fp, my_fp, gd, nullptr, dir_frm);
    }
    BuildingEntity& v = w.mission.buildings[static_cast<size_t>(bi)];
    w.play_weapon_sfx(wpn, ox, oy, gd, audio);                       // .c:85-89 0x46f540 [presentation]
    reveal_shooter(w, v.side & 7u, tside, (ox & 0xffff) >> 5, (oy & 0xffff) >> 5);   // .c:90-104 (modern per-side form)
    // .c:105-109: only a unit target is handed to the bullet; ModelAddBullet from the building origin
    const int bullet_tid = (kind == 1) ? encode_target(w, tobj) : 0;
    const int tid = bullet_tid < 0 ? -bullet_tid : bullet_tid;
    w.spawn_bullet(v.side, wpn, ox << 16, oy << 16, static_cast<int32_t>(stx << 16), static_cast<int32_t>(sty << 16),
                   (kind != 1 && tobj.kind != kObjAir) ? 0 : tid, tobj.kind == kObjAir, gd, 0, 0x60000, v.id);
    BuildingEntity& v2 = w.mission.buildings[static_cast<size_t>(bi)];
    v2.fire_cooldown = bt.rate_of_fire;                               // .c:110 +0x37 = template +0x07
}

bool orig_496790_bldg_fire_or_scan(GameWorld& w, const GameData& gd, AudioEngine* audio, int bi) {
    BuildingEntity& b = w.mission.buildings[static_cast<size_t>(bi)];
    const auto& bt = gd.buildings[b.type];
    const uint8_t side = b.side & 7u;
    const bool turrets_only = !w.mission.ai_sides[side].ai_active;   // 0x496790.c:33 CAI(side)+1 == 0
    if (b.fire_cooldown != 0) return false;                           // .c:34-36: reloading, no turning
    const int w1 = bt.primary_weapon, w2 = bt.secondary_weapon;
    if (w1 == -1 && w2 == -1) return false;
    int ox = 0, oy = 0;
    bldg_origin(gd, b, &ox, &oy);                                     // .c:43-45
    const ObjRef cur = resolve_target(w, b.manual_target_id == 0 ? 0 : (b.manual_target_is_bldg ? -b.manual_target_id : b.manual_target_id),
                                      b.manual_target_is_air);
    if (cur.kind != kObjNone && obj_side(w, cur) != side) {          // .c:47-49
        if (cur.kind == kObjUnit || cur.kind == kObjAir) {            // .c:57-68
            int x = 0, y = 0, a = 0, c = 0, d = 0, e = 0;
            obj_unit_pos(w, cur, &x, &y, &a, &c, &d, &e);
            if (orig_497140_can_bldg_attack_tile(w, gd, b, sq(x), sq(y), false)) {
                orig_496030_bldg_shoot(w, gd, audio, bi, x, y, obj_side(w, cur), cur, 1);
                return true;
            }
        } else if (gd.buildings[w.mission.buildings[static_cast<size_t>(cur.index)].type].behavior == 0x10) {   // .c:70-80
            int bx = 0, by = 0;
            orig_497390_closest_bldg_tile(gd, w.mission.buildings[static_cast<size_t>(cur.index)], sq(ox), sq(oy), &bx, &by);
            if (orig_497140_can_bldg_attack_tile(w, gd, b, bx, by, false)) {
                orig_496030_bldg_shoot(w, gd, audio, bi, bx * 32 + 16, by * 32 + 16, obj_side(w, cur), cur, 2);
                return true;
            }
        }
    }
    ScanHit h;                                                        // .c:83-104
    int kind = 1;
    if (!orig_4a4900_enemy_unit_in_range(w, gd, ox, oy, side, 0, w1, w2, true, true, &h)) {
        if (!orig_4a4fd0_enemy_bldg_in_range(w, gd, ox, oy, side, w1, w2, turrets_only, &h)) return false;
        kind = 2;
    } else if (h.obj.kind == kObjUnit) {
        const auto& t = w.mission.units[static_cast<size_t>(h.obj.index)];
        if (t.type < gd.units.size() && gd.units[t.type].behavior == 5) {
            uint8_t s2 = 0;
            if (unit_on_tile(w, gd, static_cast<uint32_t>(h.x), static_cast<uint32_t>(h.y), &s2, false) >= 0) return true;   // .c:95-97
        }
    }
    orig_496030_bldg_shoot(w, gd, audio, bi, h.x, h.y, h.side, h.obj, kind);
    BuildingEntity& v = w.mission.buildings[static_cast<size_t>(bi)];
    const int id = encode_target(w, h.obj);                           // .c:104-106 store the target
    v.manual_target_id = id < 0 ? -id : id;
    v.manual_target_is_bldg = (h.obj.kind == kObjBldg);
    v.manual_target_is_air = (h.obj.kind == kObjAir);
    return true;
}

}  // namespace

// UpdateBuilding 0x49b7f0.c:62-80: reload +0x37, then drop a dead / cloaked / carried target.
void orig_49b7f0_reload_and_target(GameWorld& w, const GameData& gd, int bi) {
    (void)gd;
    BuildingEntity& b = w.mission.buildings[static_cast<size_t>(bi)];
    if (b.fire_cooldown > 0) --b.fire_cooldown;                       // 0x49b7f0.c:62-64 (+0x37)
    if (b.manual_target_id != 0) {                                    // .c:65-80: drop a dead/cloaked/carried target
        // (a building in state 0x11 does not resolve: .c:76-78 "+0x30 != 0x11")
        const ObjRef t = resolve_target(w, b.manual_target_is_bldg ? -b.manual_target_id : b.manual_target_id,
                                        b.manual_target_is_air);
        bool drop = (t.kind == kObjNone);
        if (t.kind == kObjUnit) {
            const auto& tu = w.mission.units[static_cast<size_t>(t.index)];
            const uint32_t tf = tu.uflags | (tu.airlifted ? 0x100u : 0u);
            if (tu.st == 0x11 || (tf & 0x200004u) != 0 || ((tf & 0x100u) != 0 && (tf & 0x40u) == 0)) drop = true;
        }
        if (drop) {
            b.manual_target_id = 0;
            b.manual_target_is_bldg = false;
            b.manual_target_is_air = false;
        }
    }
}

bool orig_4a4900_scan(const GameWorld& w, const GameData& gd, int cx, int cy, uint8_t side, uint32_t radius, int w1,
                      int w2, bool air, bool worm) {
    ScanHit h;
    return orig_4a4900_enemy_unit_in_range(w, gd, cx, cy, side, radius, w1, w2, air, worm, &h);
}

bool orig_496790_bldg(GameWorld& w, const GameData& gd, AudioEngine* audio, int bi) {
    return orig_496790_bldg_fire_or_scan(w, gd, audio, bi);
}

void orig_496030_bldg(GameWorld& w, const GameData& gd, AudioEngine* audio, int bi, int tx, int ty, uint8_t tside,
                      const ObjRef& tobj, int kind) {
    orig_496030_bldg_shoot(w, gd, audio, bi, tx, ty, tside, tobj, kind);
}

// ---------------------------------------------------------------------------------------------
// DamageTiles 0x49d2e0: per side, the side's buildings then its units
// ---------------------------------------------------------------------------------------------
void orig_49d2e0_damage_tiles(GameWorld& w, const GameData& gd, AudioEngine* audio, int x, int y, int32_t z_fp,
                              int weapon, uint8_t side, int shooter_id, bool deviate) {
    if (!weapon_ok(gd, weapon)) return;
    const auto& wt = gd.weapons[weapon];
    if (wt.warhead_type >= gd.num_warheads) return;
    const auto& wh = gd.warheads[wt.warhead_type];
    const int R = static_cast<int>(wh.radius);                        // disasm 0x49d3dc: warhead +0xc
    const bool air = (z_fp > 0x60000);                                // disasm 0x49d2ea-0x49d2fc
    const bool spice = (weapon == gd.special_indices.weap_spice_expl);   // 0x6d610a
    const uint8_t aside = side;                                       // attacker side (0xff = none)
    const int tx = static_cast<int>(static_cast<uint32_t>(x) >> 5), ty = static_cast<int>(static_cast<uint32_t>(y) >> 5);
    auto base_for = [&](uint8_t armour) -> uint32_t {                 // (mult * damage) / 100, unsigned
        return (static_cast<uint32_t>(wh.dmg_mult[std::min<uint8_t>(armour, 11)]) * static_cast<uint32_t>(wt.damage)) / 100u;
    };
    const uint8_t ps = w.player_side();
    for (int s = 0; s < 8; ++s) {
        // ---- buildings (disasm 0x49d43e-0x49d7be; skipped for an air burst) ----
        if (!air) {
            for (size_t bi = 0; bi < w.mission.buildings.size(); ++bi) {
                BuildingEntity& b = w.mission.buildings[bi];
                if (!b.alive || (b.side & 7) != s || b.type >= gd.buildings.size()) continue;
                // 0x8d4a80.c:67: not in state 0x11 and not in its build-up / sale animation (+0x28 & 6)
                if (b.bst == 0x11 || (origbldg::flags28(b) & 6u) != 0) continue;
                const auto& bt = gd.buildings[b.type];
                if (bt.behavior == 15 || bt.impassable_mask == 0) continue;   // concrete is not a building object
                int best = 0x800, bx = -1, by = -1;                   // 0x49d170: Manhattan, strict <
                for (int r = 0; r < 4; ++r) {
                    for (int c = 0; c < 4; ++c) {
                        if ((bt.impassable_mask & (1u << (r * 4 + c))) == 0) continue;
                        const int d = iabs(b.tile_y + r - ty) + iabs(b.tile_x + c - tx);
                        if (d < best) { best = d; bx = b.tile_x + c; by = b.tile_y + r; }
                    }
                }
                if (bx < 0) continue;
                const int dx = x - bx * 32 - 16, dy = y - by * 32 - 16;
                if (iabs(dx) >= R || iabs(dy) >= R) continue;
                const uint32_t d2 = static_cast<uint32_t>(dx * dx + dy * dy);
                if (d2 >= static_cast<uint32_t>(R * R)) continue;     // fsqrt(d2) < R (exact, see header)
                const int32_t dmg = orig_splash_damage(base_for(bt.armour_type), static_cast<uint32_t>(R), d2);
                // 0x8d4a80.c:85-87: hit by a side other than +0x40 -> +0x28 |= 0x1000 (clears +0x41)
                if (b.seller40 != aside) b.bflags |= origbldg::kFHit;
                // 0x8d4a80.c:85-93: +0x40 != attacker && (+0x28 & 6) == 0 && victim is the local side ->
                // H/O/S_UNDERATTACK (forced, cooldown 300); no alliance test
                if (b.side == ps && b.seller40 != aside && (b.bflags & 6u) == 0) {
                    w.last_event_x = b.tile_x * 32 + bt.tiles_w * 16;
                    w.last_event_y = b.tile_y * 32 + bt.tiles_h * 16;
                    w.play_eva_voice("ATACK", audio);
                }
                if (dmg < b.hp || b.death3b != 0) {                   // 0x8d4a80.c:94 dmg < hp || +0x3b != 0
                    if (aside != 0xff && !spice) w.note_hostile_attack(aside, static_cast<uint8_t>(s), gd);
                    if (b.atk52_id == 0 && !spice && aside != static_cast<uint8_t>(s)) {   // .c:101-104 first attacker
                        b.atk50 = aside;                              // +0x50 side, +0x52 shooter
                        b.atk52_id = shooter_id;
                    }
                    b.hp -= dmg;
                    if (b.hp < 0) b.hp = 0;
                    if (b.hp < static_cast<int32_t>(static_cast<uint32_t>(bt.max_hp) >> 1) && (bt.default_bldg_flags & 0x200u) != 0) {
                        b.burn_timer = static_cast<uint8_t>((w.sim_rand() & 0x7fu) + 0x40u);   // 0x1d1a
                        b.emitter_mask |= static_cast<uint8_t>(w.sim_rand());                  // 0x1d1b
                    }
                } else {
                    if (!spice) {                                     // .c:122-127
                        if (aside != 0xff) w.note_hostile_attack(aside, static_cast<uint8_t>(s), gd);
                        b.atk52_id = shooter_id;                      // +0x52 / +0x50 = the killer
                        b.atk50 = aside;
                    }
                    // .c:115-121: H/O/S_BUILDINGLOST (forced) for the local victim unless behaviour 0x0e
                    if (b.side == ps && bt.behavior != 0x0e) w.play_eva_voice("BLOST", audio);
                    w.count_building_kill(b.side, aside, b.type, !spice);   // .c:122-140
                    w.kill_building(b, aside, gd, audio);             // 0x49ca10(side, idx, 0)
                }
            }
        }
        // ---- units of the side, aircraft included (disasm 0x49d7c2-0x49d826 gating, 0x8fc8c0 body) ----
        {
            for (size_t ui = 0; ui < w.mission.units.size(); ++ui) {
                UnitEntity& u = w.mission.units[ui];
                if (!u.alive || (u.side & 7) != s || u.type >= gd.units.size()) continue;
                const auto& ut = gd.units[u.type];
                const bool worm = (ut.behavior == 5);
                // disasm 0x49d7e8-0x49d804: aircraft (+0x08 & 0x40) only by air bursts, the others only by ground hits
                bool hit = ((u.uflags & 0x40u) != 0) ? air : !air;
                // disasm 0x49d806-0x49d813: delivery carriers (0x8000000) and carried / carrying units (0x100)
                if ((u.uflags & 0x8000000u) != 0 || u.airlifted || (u.uflags & 0x100u) != 0) hit = false;
                if (u.st == 8) hit = !origmove::orig_49d280_on_building(w, u);   // 0x8fc7e0: replaces the gate above
                if (u.st == 0x11 || u.st == 0x17 || u.st == 0x1d) hit = false;   // 0x49d81f, 0x8fc8c0
                if (!hit) continue;
                const int dx = x - px(u.x_fp), dy = y - px(u.y_fp);
                if (iabs(dx) >= R || iabs(dy) >= R) continue;
                const uint32_t d2 = static_cast<uint32_t>(dx * dx + dy * dy);
                if (d2 >= static_cast<uint32_t>(R * R)) continue;
                const int32_t dmg = orig_splash_damage(base_for(ut.armour_type), static_cast<uint32_t>(R), d2);
                u.uflags |= 1u;                                       // 0x8fc8c0.c:84
                if (dmg < u.hp) {
                    u.hp -= dmg;                                      // .c:87
                    if (aside != 0xff && !spice) w.note_hostile_attack(aside, static_cast<uint8_t>(s), gd);
                    // 0x8fc8c0.c:93-101: harvester (behaviour 1), victim is the local side, a shooter (+0x74 != -1)
                    // -> H/O/S_HARVATTACK (forced, cooldown 300); no alliance test
                    if ((u.uflags & 0x2000000u) != 0) {
                        u.uflags &= ~0x2000000u;                      // .c:92-102 else branch (disasm 0x49d8d0..)
                    } else if (ut.behavior == 1 && u.side == ps && shooter_id != 0) {   // shooter -1 = our 0
                        w.last_event_x = u.x_fp >> 16;
                        w.last_event_y = u.y_fp >> 16;
                        w.play_eva_voice("HATTK", audio);
                    }
                    if (!worm && u.hp < static_cast<int32_t>(static_cast<uint32_t>(ut.max_hp) >> 1)) {   // .c:105-109
                        u.smoke_timer = static_cast<uint8_t>((w.sim_rand() & 0x7fu) + 0x40u);
                    }
                    if (u.last_attacker_id == 0 && !spice && aside != static_cast<uint8_t>(s)) {   // .c:111-115
                        u.last_attacker_side = aside;
                        u.last_attacker_id = shooter_id;
                    }
                    if (deviate && !worm) {                           // .c:116-139 Deviator: parameter 7 (bullet & 0x40)
                        u.uflags &= ~1u;
                        if (aside == static_cast<uint8_t>(s) || ut.is_infantry != 0 || origmove::orig_49d280_on_building(w, u)) {
                            u.ticks_since_attacked = 1;
                        } else {
                            if ((u.uflags & 0x1000u) == 0) u.original_side = u.side;   // .c:126-128 +0x2d
                            // .c:129-134: 0x46d2e0(side, attacker side, index, 0) makes a new object at the
                            // tail of the attacker's list (state 7 toward blockTo); it gets +0x2e = 0xf0 and
                            // +0x08 |= 0x1000. This one enters state 0x11. `u` is invalid after the call.
                            const int ni = origstates::orig_46d2e0_change_owner(w, gd, static_cast<int>(ui), aside, false);
                            if (ni >= 0) {
                                UnitEntity& nu = w.mission.units[static_cast<size_t>(ni)];
                                nu.deviate_timer = 0xf0;
                                nu.uflags |= 0x1000u;
                            }
                            continue;                                 // .c:129-134: no sound
                        }
                    }
                } else {
                    if (!spice) {                                     // .c:142-154
                        if (aside != 0xff) w.note_hostile_attack(aside, static_cast<uint8_t>(s), gd);
                        u.last_attacker_id = shooter_id;
                        u.last_attacker_side = aside;
                        // .c:149-156 the killer's +0x24c98[victim + type * 8], +0x24c90 (side 7 included). With no
                        // attacker (0xff) the original indexes a CSide past the 8 (0x4a4660 logs, then writes
                        // out of range): that bug is not copied (user decision 2026-12-02).
                        if (aside < 8u) {
                            if (u.type < 60) ++w.type_stats.units_killed[aside][u.type * 8u + static_cast<uint32_t>(s)];
                            ++w.side_enemy_units_killed[aside];
                        }
                    }
                    // disasm 0x49d9a6-0x49d9da: infantry get the warhead's death action, 0x494050(u, +0x10 + 9),
                    // before KillUnit (which then draws no death-animation number)
                    if (ut.is_infantry != 0) origstates::orig_494050_set_action(u, gd, static_cast<int>((wh.infdeath + 9u) & 0xffu));
                    if (!worm) {
                        if (static_cast<uint8_t>(s) == ps) w.play_eva_voice("ULOST", audio);   // .c:161-166 H/O/S_UNITLOST
                        // .c:167-176: +0x24a08 / +0x24a10[type] of the victim's side, or of its original side
                        // (+0x2d) when it was taken over by a Deviator (+0x08 & 0x1000)
                        const uint8_t ls = ((u.uflags & 0x1000u) != 0) ? static_cast<uint8_t>(u.original_side & 7u)
                                                                        : static_cast<uint8_t>(s);
                        ++w.side_casualties[ls];
                        if (u.type < 160) ++w.type_stats.units_lost[ls][u.type];
                        w.kill_unit(u, spice ? 0xFFu : aside, wt.warhead_type, false, gd, audio);   // .c:177 0x49cde0
                    } else {
                        u.hp = 1;                                     // .c:179-181
                    }
                }
            }
        }
    }
}

// ---------------------------------------------------------------------------------------------
// 0x49f8f0 crush (infantry ui, killed by side killer_side's object killer_id) and 0x49fa50 crush test,
// called at the start of every infantry UpdateUnit whose blockFrom square carries a vehicle (0x497b90.c:72-79)
// ---------------------------------------------------------------------------------------------
void orig_49f8f0_crush(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui, uint8_t killer_side, int killer_id) {
    UnitEntity& u = w.mission.units[static_cast<size_t>(ui)];
    if (u.st == 0x11 || (u.uflags & 0x400140u) != 0) return;         // 0x49f8f0.c:13
    u.last_attacker_side = killer_side;                               // .c:14-15 +0x30 / +0x32
    u.last_attacker_id = killer_id;
    const uint8_t vs = u.side & 7u, ks = killer_side & 7u;
    ++w.side_casualties[vs];                                          // .c:24 +0x24a08 of the victim's side
    if (u.type < 160) ++w.type_stats.units_lost[vs][u.type];           // .c:25-27 +0x24a10[type]
    // .c:28-30: +0x24c98[(killer side + type * 8)] of the killer's side (the killer's own index, as written)
    if (u.type < 60) ++w.type_stats.units_killed[ks][u.type * 8u + ks];
    ++w.side_enemy_units_killed[ks];                                  // .c:32 +0x24c90
    origstates::orig_494050_set_action(u, gd, 0xd);                   // .c:26
    const int self_id = u.id;
    w.kill_unit(u, killer_side, -1, true, gd, audio);                 // .c:27 0x49cde0
    // find_unit skips units in state 0x11: take the same slot back (KillUnit of an infantry moves nothing)
    UnitEntity* v = nullptr;
    if (static_cast<size_t>(ui) < w.mission.units.size() && w.mission.units[static_cast<size_t>(ui)].id == self_id) {
        v = &w.mission.units[static_cast<size_t>(ui)];
    } else {
        for (auto& c : w.mission.units) if (c.id == self_id) v = &c;
    }
    if (!v) return;
    if (audio) {                                                      // .c:28-30 S_CRUSHMAN at blockFrom
        const std::string wav = gd.get_sample_wav(gd.get_sample_id("S_CRUSHMAN"));
        if (!wav.empty()) w.play_sfx_at(audio, wav, v->bf_x * 32 + 16, v->bf_y * 32 + 16);
    }
    v->uflags |= 0x400000u;                                           // .c:31
    if (w.mission.in_bounds(v->bf_x, v->bf_y)) origmap::orig_release_infantry(w.mission.at(v->bf_x, v->bf_y).oflags, v->sub_slot);   // .c:32-34
    if ((v->uflags & 0x10000000u) != 0 && w.mission.in_bounds(v->bt_x, v->bt_y))   // .c:35-38
        origmap::orig_release_infantry(w.mission.at(v->bt_x, v->bt_y).oflags, v->move_to_slot);
}

bool orig_49fa50_crush_test(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity& inf = w.mission.units[static_cast<size_t>(ui)];
    if (!w.mission.in_bounds(inf.bf_x, inf.bf_y)) return false;
    const uint8_t tside = static_cast<uint8_t>(w.mission.at(inf.bf_x, inf.bf_y).oflags & 7u);   // 0x49fa50.c:13-17
    const int bfx = inf.bf_x, bfy = inf.bf_y;
    const int ix = px(inf.x_fp), iy = px(inf.y_fp);
    bool any = false;
    for (size_t k = 0; k < w.mission.units.size(); ++k) {            // .c:19: the side list of that side
        const UnitEntity& c = w.mission.units[k];
        if ((c.side & 7u) != tside || !(c.alive || is_dying(c))) continue;
        if (c.bf_x != bfx || c.bf_y != bfy) continue;                 // .c:20-21 same blockFrom square
        const int d = std::max(iabs(ix - px(c.x_fp)), iabs(iy - px(c.y_fp)));   // .c:22-30
        if (d < 0x10) {
            orig_49f8f0_crush(w, gd, audio, ui, tside, c.id);         // .c:31-33
            any = true;
        }
    }
    return any;
}

}  // namespace origcombat
}  // namespace d2k
