// orig_ai.cpp — the original CAI code: economy side (roadmap step 8a) and military side (8b, section
// "Military side"). See orig_ai.h for the list.
//
// Conventions
//  * `A` is the side's CAI record (GameWorld::cai[side], the 0x1db8-byte image of DAT_004f4118 + side *
//    0x1db8); fields are read and written at their original offsets (origai::off).
//  * Side lists: a unit is in its side's list while alive or dying (state 0x11, origcombat::is_dying),
//    a building while alive (state 0x11 included); both in mission.units / mission.buildings order.
//  * CSide counters are recomputed from those lists ([bridge], the original keeps them incrementally):
//    +0x245b8 harvesters (behaviour 1, 0x45593e.c:125 / 0x458e90.c:68), +0x24628[type] units of a type
//    (0x45593e.c:112 / 0x458e90.c:78), +0x245c1[group] buildings of a group (0x4563ef.c:132 / 0x44dee0).
//  * The selection byte +0x19 of a unit is UnitEntity::selected (the packers read it, as 0x459450 does).
//  * Orders go through GameWorld::submit_ai_order (0x45bf00), so they run 2 ticks later in ProcessOrder.
//  * x87: the CRT sets precision control 53 bits, round to nearest (__setdefaultprecision 0x4b5af0);
//    every x87 result is therefore rounded like an IEEE double (with the extended exponent range), float
//    stores round again to 24 bits, __ftol (0x4b1840: fistp qword, chop) truncates. XF below does this in
//    integers.
#include "game/orig_ai.h"

#include "game/orig_air.h"
#include "game/orig_building.h"
#include "game/orig_combat.h"
#include "game/orig_move.h"
#include "game/orig_orders.h"
#include "game/orig_production.h"
#include "game/orig_states.h"
#include "game/original_tables.h"
#include "game/world.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cstring>
#include <vector>

namespace d2k {
namespace origai {

// =============================================================================================
// Soft x87, precision control 53 bits, round to nearest even (no host floating point).
// =============================================================================================
namespace {

using u128 = unsigned __int128;

struct XF {
    uint8_t k = 0;     // 0 zero, 1 finite non-zero, 2 infinity, 3 NaN
    bool neg = false;
    uint64_t m = 0;    // finite: 2^52 <= m < 2^53
    int e = 0;         // value = m * 2^e
};

int bitlen(u128 v) {
    int n = 0;
    while (v != 0) { v >>= 1; ++n; }
    return n;
}

XF x_zero(bool neg) { XF r; r.k = 0; r.neg = neg; return r; }
XF x_inf(bool neg) { XF r; r.k = 2; r.neg = neg; return r; }
XF x_nan() { XF r; r.k = 3; r.neg = true; return r; }   // the x87 "real indefinite" (negative quiet NaN)

// value v * 2^e rounded to 53 bits. Callers fold lost low bits into bit 0 of v (sticky jam) and keep at
// least two more bits than 53, so the jam never changes the rounding direction wrongly.
XF x_round(bool neg, u128 v, int e) {
    if (v == 0) return x_zero(neg);
    XF r;
    r.k = 1;
    r.neg = neg;
    const int L = bitlen(v);
    if (L <= 53) {
        r.m = static_cast<uint64_t>(v << (53 - L));
        r.e = e - (53 - L);
        return r;
    }
    const int sh = L - 53;
    uint64_t m = static_cast<uint64_t>(v >> sh);
    const u128 rem = v & ((static_cast<u128>(1) << sh) - 1);
    const u128 half = static_cast<u128>(1) << (sh - 1);
    int ee = e + sh;
    if (rem > half || (rem == half && (m & 1u) != 0)) {
        ++m;
        if (m == (1ull << 53)) { m >>= 1; ++ee; }
    }
    r.m = m;
    r.e = ee;
    return r;
}

XF x_u64(uint64_t v) { return x_round(false, v, 0); }
XF x_i64(int64_t v) {
    const bool n = v < 0;
    const uint64_t a = n ? (0ull - static_cast<uint64_t>(v)) : static_cast<uint64_t>(v);
    return x_round(n, a, 0);
}

XF x_f32(uint32_t b) {   // fld dword: exact
    const bool n = (b >> 31) != 0;
    const uint32_t ex = (b >> 23) & 0xffu, fr = b & 0x7fffffu;
    if (ex == 0xffu) return fr != 0 ? x_nan() : x_inf(n);
    if (ex == 0) {
        if (fr == 0) return x_zero(n);
        return x_round(n, fr, -149);
    }
    return x_round(n, fr | 0x800000u, static_cast<int>(ex) - 150);
}

uint32_t x_to_f32(const XF& x) {   // fstp dword: round to nearest even, 24 bits
    const uint32_t sg = x.neg ? 0x80000000u : 0u;
    if (x.k == 0) return sg;
    if (x.k == 3) return 0xffc00000u;
    if (x.k == 2) return sg | 0x7f800000u;
    const int E = x.e + 52;   // exponent of the leading bit
    auto rne = [](uint64_t m, int sh) -> uint64_t {
        if (sh <= 0) return m << (-sh);
        if (sh > 60) return 0;
        uint64_t q = m >> sh;
        const uint64_t rem = m & ((1ull << sh) - 1), half = 1ull << (sh - 1);
        if (rem > half || (rem == half && (q & 1u) != 0)) ++q;
        return q;
    };
    if (E >= -126) {
        uint64_t q = rne(x.m, 29);
        int ee = E;
        if (q == (1ull << 24)) { q >>= 1; ++ee; }
        if (ee > 127) return sg | 0x7f800000u;
        return sg | (static_cast<uint32_t>(ee + 127) << 23) | static_cast<uint32_t>(q & 0x7fffffu);
    }
    const int sh = 29 + (-126 - E);
    const uint64_t q = rne(x.m, sh);
    if (q >= (1ull << 23)) return sg | 0x00800000u;   // rounded up to the smallest normal
    return sg | static_cast<uint32_t>(q);
}

XF x_add(const XF& a, const XF& b) {
    if (a.k == 3 || b.k == 3) return x_nan();
    if (a.k == 2 || b.k == 2) {
        if (a.k == 2 && b.k == 2 && a.neg != b.neg) return x_nan();
        return a.k == 2 ? a : b;
    }
    if (a.k == 0 && b.k == 0) return x_zero(a.neg && b.neg);
    if (a.k == 0) return b;
    if (b.k == 0) return a;
    const bool a_big = (a.e > b.e) || (a.e == b.e && a.m >= b.m);
    const XF& big = a_big ? a : b;
    const XF& sml = a_big ? b : a;
    const int d = big.e - sml.e;
    const u128 bv = static_cast<u128>(big.m) << 64;
    u128 sv = 0;
    const u128 s0 = static_cast<u128>(sml.m) << 64;
    if (d >= 120) {
        sv = 1;   // only the sticky bit is left
    } else {
        sv = s0 >> d;
        if (d > 0 && (s0 & ((static_cast<u128>(1) << d) - 1)) != 0) sv |= 1;
    }
    if (big.neg == sml.neg) return x_round(big.neg, bv + sv, big.e - 64);
    if (bv == sv) return x_zero(false);
    return x_round(big.neg, bv - sv, big.e - 64);
}

XF x_mul(const XF& a, const XF& b) {
    const bool n = a.neg != b.neg;
    if (a.k == 3 || b.k == 3) return x_nan();
    if (a.k == 2 || b.k == 2) {
        if (a.k == 0 || b.k == 0) return x_nan();
        return x_inf(n);
    }
    if (a.k == 0 || b.k == 0) return x_zero(n);
    return x_round(n, static_cast<u128>(a.m) * b.m, a.e + b.e);
}

XF x_div(const XF& a, const XF& b) {
    const bool n = a.neg != b.neg;
    if (a.k == 3 || b.k == 3) return x_nan();
    if (a.k == 2) return b.k == 2 ? x_nan() : x_inf(n);
    if (b.k == 2) return x_zero(n);
    if (b.k == 0) return a.k == 0 ? x_nan() : x_inf(n);   // 0/0 invalid, x/0 divide-by-zero (masked)
    if (a.k == 0) return x_zero(n);
    const u128 num = static_cast<u128>(a.m) << 74;
    u128 q = num / b.m;
    if (num % b.m != 0) q |= 1;
    return x_round(n, q, a.e - b.e - 74);
}

XF x_sqrt(const XF& a) {   // a >= 0
    if (a.k != 1) return a;
    if (a.neg) return x_nan();
    // value = m * 2^e; make the exponent even and scale up for 60+ result bits
    u128 v = a.m;
    int e = a.e;
    if ((e & 1) != 0) { v <<= 1; --e; }
    v <<= 70;
    e -= 70;
    u128 x = 0, bit = static_cast<u128>(1) << 126;
    while (bit > v) bit >>= 2;
    u128 rem = v;
    while (bit != 0) {
        if (rem >= x + bit) { rem -= x + bit; x = (x >> 1) + bit; }
        else x >>= 1;
        bit >>= 2;
    }
    if (rem != 0) x |= 1;
    return x_round(false, x, e / 2);
}

// fcom: 0 less, 1 equal, 2 greater, 3 unordered
int x_cmp(const XF& a, const XF& b) {
    if (a.k == 3 || b.k == 3) return 3;
    auto sgn = [](const XF& x) -> int { return x.k == 0 ? 0 : (x.neg ? -1 : 1); };
    const int sa = sgn(a), sb = sgn(b);
    if (sa != sb) return sa < sb ? 0 : 2;
    if (sa == 0) return 1;
    int mag;   // |a| vs |b|
    if (a.k == 2 || b.k == 2) {
        mag = (a.k == 2 && b.k == 2) ? 0 : (a.k == 2 ? 1 : -1);
    } else if (a.e != b.e) {
        mag = a.e > b.e ? 1 : -1;
    } else {
        mag = a.m == b.m ? 0 : (a.m > b.m ? 1 : -1);
    }
    if (sa < 0) mag = -mag;
    return mag < 0 ? 0 : (mag == 0 ? 1 : 2);
}
bool x_c0(const XF& a, const XF& b) { const int c = x_cmp(a, b); return c == 0 || c == 3; }   // fcom; test ah,1

// __ftol 0x4b1840: fistp qword with chop; out of range / NaN -> 0x8000000000000000
int64_t x_ftol(const XF& a) {
    if (a.k == 0) return 0;
    if (a.k != 1) return INT64_MIN;
    uint64_t mag;
    if (a.e >= 0) {
        if (a.e > 10) return INT64_MIN;   // m < 2^53, value >= 2^63
        mag = a.m << a.e;
        if (mag >= (1ull << 63)) return INT64_MIN;
    } else {
        mag = (a.e <= -64) ? 0 : (a.m >> (-a.e));
    }
    return a.neg ? -static_cast<int64_t>(mag) : static_cast<int64_t>(mag);
}

constexpr uint32_t kF001 = 0x3c23d70au;     // 0x4be3bc 0.01f
constexpr uint32_t kF01 = 0x3dcccccdu;      // 0x4be3b8 0.1f
constexpr uint32_t kF12 = 0x3f99999au;      // 0x4be3ac 1.2f
constexpr uint32_t kF5 = 0x40a00000u;       // 0x4be3e0 5.0f
constexpr uint32_t kF100000 = 0x47c35000u;  // 0x4be3cc 100000.0f
constexpr uint64_t kD075 = 0x3fe8000000000000ull;   // 0x4be3c0 0.75 (double)

XF x_d64(uint64_t b) {   // fmul qword constant (normal finite only)
    const bool n = (b >> 63) != 0;
    const int ex = static_cast<int>((b >> 52) & 0x7ffu);
    return x_round(n, (b & ((1ull << 52) - 1)) | (1ull << 52), ex - 1075);
}

}  // namespace

uint32_t x87_mul_int_f32_to_f32(int32_t v, uint32_t f) { return x_to_f32(x_mul(x_i64(v), x_f32(f))); }
int32_t x87_ftol_i32_f32_i32(int32_t v, uint32_t f, int32_t m) {
    return static_cast<int32_t>(static_cast<uint64_t>(x_ftol(x_mul(x_mul(x_i64(v), x_f32(f)), x_i64(m)))));
}
int32_t x87_ftol_u32_f32(uint32_t v, uint32_t f) {
    return static_cast<int32_t>(static_cast<uint64_t>(x_ftol(x_mul(x_u64(v), x_f32(f)))));
}
int32_t x87_ftol_u32_d64(uint32_t v, uint64_t d) {
    return static_cast<int32_t>(static_cast<uint64_t>(x_ftol(x_mul(x_u64(v), x_d64(d)))));
}
X87CostStep x87_build_cost_step(uint32_t inc, uint32_t k, int32_t cost, uint32_t acc) {
    const XF prod = x_mul(x_mul(x_u64(inc), x_f32(k)), x_i64(cost));   // fild qword; fmul dword; fimul dword
    X87CostStep r;
    r.tmp_f32 = x_to_f32(prod);                                       // fst dword (ST keeps the 53-bit value)
    r.ftol = static_cast<int32_t>(static_cast<uint64_t>(x_ftol(x_add(prod, x_f32(acc)))));   // fadd dword; __ftol
    return r;
}
uint32_t x87_add_f32(uint32_t a, uint32_t b) { return x_to_f32(x_add(x_f32(a), x_f32(b))); }
uint32_t x87_f32_op(uint32_t a_bits, uint32_t b_bits, int32_t op) {
    const XF a = x_f32(a_bits), b = x_f32(b_bits);
    XF nb = b;
    nb.neg = !nb.neg;
    constexpr uint32_t kF100 = 0x42c80000u;                                // .rdata 0x903910 100.0f
    switch (op) {
        case 0: return x_to_f32(b);                                       // 0x8fb6a0 fstp st(1)
        case 1: return x_to_f32(x_add(a, b));                             // 0x8fb6a6 faddp
        case 2: return x_to_f32(x_add(a, nb));                            // 0x8fb6b0 fsubp: st1 - st0
        case 3: return x_to_f32(x_mul(a, b));                             // 0x8fb6b6
        case 4: return x_to_f32(x_div(x_mul(a, b), x_f32(kF100)));        // 0x8fb6c0 fmulp; fdiv dword 100.0
        case 5: return x_to_f32(x_div(a, b));                             // 0x8fb6d0..0x8fb740: a / b (b == 0 logged)
        case 7: return x_cmp(b, a) == 2 ? x_to_f32(a) : x_to_f32(b);      // 0x8fb6e0 fucomi; fcmovnbe
        case 8: {                                                         // 0x8fb690 fxch; fucomi; fcmovbe
            const int c = x_cmp(a, b);
            return (c == 0 || c == 1 || c == 3) ? x_to_f32(b) : x_to_f32(a);
        }
        default: return 0u;                                               // 0x8fb6fa log, fldz
    }
}
uint32_t x87_i32_to_f32(int32_t v) { return x_to_f32(x_i64(v)); }
int32_t x87_isqrt_chop(int32_t v) {
    if (v < 0) return INT32_MIN;
    const int64_t r = x_ftol(x_sqrt(x_i64(v)));                          // chop, as __ftol
    return static_cast<int32_t>(r);
}

// =============================================================================================
// Helpers
// =============================================================================================
namespace {

inline OrigAI& A(GameWorld& w, uint8_t s) { return w.cai[s & 7u]; }
inline const OrigAI& A(const GameWorld& w, uint8_t s) { return w.cai[s & 7u]; }

// pixel fixed point -> square, signed truncation as every (v + (v>>31 & 0xffff)) >> 16, (p + (p>>31 &
// 0x1f)) >> 5 pair in the binary (the two orders give the same result)
inline int sq_of(int32_t fp) { return fp / (1 << 21); }

inline bool unit_in_list(const UnitEntity& u) { return u.alive || origcombat::is_dying(u); }

// building +0x00 / +0x04: x = square * 32, y = square * 32 + template +0x86 (0x4563ef; orig_states.cpp). The
// squares of these pixels, from our tile fields: x -> tile_x, y -> tile_y + (+0x86 >> 5).
inline int bsq_x(const BuildingEntity& b) { return b.tile_x; }
inline int bsq_y_raw(const GameData& gd, const BuildingEntity& b) {
    return b.tile_y + (b.type < gd.buildings.size() ? (gd.buildings[b.type].y_pixel_offset >> 5) : 0);
}

inline uint32_t funds(const SideEconomy& ec) {   // +0x2425c + +0x24254 (unsigned compares)
    return static_cast<uint32_t>(ec.cash) + static_cast<uint32_t>(ec.spice);
}

inline uint8_t special(const GameData& gd, int i) { return gd.special_indices.raw[i]; }   // 0x6d60d8 + i

// +0x245c1 + group: buildings of the group in the side's list
uint8_t group_count(const GameWorld& w, const GameData& gd, uint8_t side, int grp) {
    uint32_t n = 0;
    for (const auto& b : w.mission.buildings) {
        if (b.alive && (b.side & 7u) == side && b.type < gd.buildings.size() &&
            static_cast<int>(gd.buildings[b.type].building_group) == grp) ++n;
    }
    return static_cast<uint8_t>(n);
}
// +0x24628 + type * 4
uint32_t type_count(const GameWorld& w, uint8_t side, int type) {
    uint32_t n = 0;
    for (const auto& u : w.mission.units) {
        if ((u.side & 7u) == side && static_cast<int>(u.type) == type && unit_in_list(u)) ++n;
    }
    return n;
}
// +0x245b8
uint8_t harvester_count(const GameWorld& w, const GameData& gd, uint8_t side) {
    uint32_t n = 0;
    for (const auto& u : w.mission.units) {
        if ((u.side & 7u) == side && u.type < gd.units.size() && gd.units[u.type].behavior == 1 && unit_in_list(u)) ++n;
    }
    return static_cast<uint8_t>(n);
}
// +0x26098 + slot * 2 holds an object ([bridge] building id)
inline bool primary_none(const SideEconomy& ec, int slot) { return ec.primary_bldg_id[static_cast<size_t>(slot)] == 0; }
int primary_index(const GameWorld& w, uint8_t side, int slot) {
    const int id = w.economy[side].primary_bldg_id[static_cast<size_t>(slot)];
    if (id == 0) return -1;
    for (size_t i = 0; i < w.mission.buildings.size(); ++i) {
        const auto& b = w.mission.buildings[i];
        if (b.alive && b.id == id && (b.side & 7u) == side) return static_cast<int>(i);
    }
    return -1;
}

// 0x46c450 MyVersionOfBuilding / 0x46c570 MyVersionOfUnit for the side's house
int my_building(const GameWorld& w, const GameData& gd, uint8_t side, int grp) {
    return MissionState::resolve_building_for_house(static_cast<uint8_t>(grp), w.mission.side_house[side] & 7u, gd);
}
int my_unit(const GameWorld& w, const GameData& gd, uint8_t side, int grp) {
    return MissionState::resolve_unit_for_house(static_cast<uint8_t>(grp), w.mission.side_house[side] & 7u, gd);
}

inline uint32_t oflags_at(const GameWorld& w, int x, int y) { return w.mission.at(x, y).oflags; }

// CTile +0x02 base tile -> 0x786ff8 attributes
inline uint32_t tileatr(const GameWorld& w, int x, int y) {
    const uint16_t t = w.mission.at(x, y).orig_tile_index;
    return t < 800 ? w.mission.tile_attrs[t] : 0u;
}

// 0x41cdb0 ClearUnits: +0x19 = 0 on every unit of the side
void clear_units(GameWorld& w, uint8_t side) {
    for (auto& u : w.mission.units) {
        if ((u.side & 7u) == side && unit_in_list(u)) u.selected = false;
    }
}

void send(GameWorld& w, const SimOrder& o) { w.submit_ai_order(o); }
void send_param(GameWorld& w, uint8_t side, OrderType t, int p) {
    send(w, origorders::pack_param(side, static_cast<uint8_t>(t), p));
}
// 0x459450 move of the selected units (only when the packer found any, as the node count would be 0)
void send_move(GameWorld& w, uint8_t side, int x, int y) {
    const SimOrder o = origorders::pack_459450_move(w, side, x, y);
    if (o.unit_count != 0) send(w, o);
}

// CSide base rectangle +0x262e8 y0, +0x262e9 y1, +0x262ea x0, +0x262eb x1: 0x46be50 computes it from the side's
// buildings (disasm 0x46becd-0x46bfe6), 0x46bff0 falls back to the units and clamps (0x46c001-0x46c0d4) and stores
// it; the AI reads the stored bytes until 0x46be50 runs again (SideEconomy::base_rect_262e8).
struct Rect { uint8_t y0, y1, x0, x1; };
Rect base_rect(const GameWorld& w, const GameData& gd, uint8_t side) {
    (void)gd;
    const auto& r = w.economy[side & 7u].base_rect_262e8;
    return Rect{r[0], r[1], r[2], r[3]};
}

}  // namespace

// 0x46be50 / 0x46bff0: the rectangle as stored into +0x262e8..+0x262eb
void orig_46be50_base_rect(const GameWorld& w, const GameData& gd, uint8_t side, std::array<uint8_t, 4>& out) {
    const int W = w.mission.width, H = w.mission.height;
    int x0 = W, y0 = H, x1 = 0, y1 = 0;   // [esp+0x14] / [esp+0x1c] / [esp+0x20] / [esp+0x24]
    bool any = false;
    for (const auto& b : w.mission.buildings) {
        if (!b.alive || (b.side & 7u) != side || b.type >= gd.buildings.size()) continue;
        any = true;
        const auto& bt = gd.buildings[b.type];
        const int cx = bsq_x(b), cyr = bsq_y_raw(gd, b);
        const int wq = bt.width_px >> 5, hq = bt.height_px >> 5;    // +0x87 / +0x86 >> 5
        const int ax0 = cx - 2, ax1 = wq + cx + 2, ay0 = cyr + (-2 - hq), ay1 = cyr + 2;
        if (ax0 < x0) x0 = ax0;
        if (ax1 > x1) x1 = ax1;
        if (ay0 < y0) y0 = ay0;
        if (ay1 > y1) y1 = ay1;
    }
    if (!any) { x0 = 0; y0 = 0; }   // 0x46befc: esi = 0, [esp+0x14] = 0
    if (x0 == 0 && y0 == 0) {       // 0x46c001-0x46c085: the units instead
        x0 = W;
        y0 = H;
        for (const auto& u : w.mission.units) {
            if ((u.side & 7u) != side || !unit_in_list(u)) continue;
            const int ux = sq_of(u.x_fp), uy = sq_of(u.y_fp);
            if (ux < x0) x0 = ux;
            if (ux + 1 > x1) x1 = ux + 1;
            if (uy < y0) y0 = uy;
            if (uy + 1 > y1) y1 = uy + 1;
        }
    }
    out[0] = static_cast<uint8_t>(y0 <= 0 ? 0 : y0);
    out[1] = static_cast<uint8_t>(y1 < H - 1 ? y1 : H - 1);
    out[2] = static_cast<uint8_t>(x0 <= 0 ? 0 : x0);
    out[3] = static_cast<uint8_t>(x1 < W - 1 ? x1 : W - 1);
}

namespace {

// 0x46e3f0 base position
void base_position(const GameWorld& w, const GameData& gd, uint8_t side, uint8_t* ox, uint8_t* oy) {
    const int W = w.mission.width, H = w.mission.height;
    int first_b = -1;
    for (size_t i = 0; i < w.mission.buildings.size(); ++i) {
        const auto& b = w.mission.buildings[i];
        if (b.alive && (b.side & 7u) == side) { first_b = static_cast<int>(i); break; }
    }
    if (first_b < 0) {                                                // .c:20-49
        for (const auto& u : w.mission.units) {
            if ((u.side & 7u) != side || !unit_in_list(u)) continue;
            if ((u.uflags & 0x40u) != 0) continue;                    // .c:24 aircraft skipped
            uint32_t x = static_cast<uint32_t>(sq_of(u.x_fp)) & 0xffu, y = static_cast<uint32_t>(sq_of(u.y_fp)) & 0xffu;
            *ox = static_cast<uint8_t>(static_cast<int>(x) > W - 1 ? W - 1 : static_cast<int>(x));
            *oy = static_cast<uint8_t>(static_cast<int>(y) > H - 1 ? H - 1 : static_cast<int>(y));
            return;
        }
        const Rect r = base_rect(w, gd, side);
        *ox = static_cast<uint8_t>((static_cast<int>(static_cast<uint32_t>(r.x1) - r.x0)) / 2 + r.x0);   // .c:44-48
        *oy = static_cast<uint8_t>((static_cast<int>(static_cast<uint32_t>(r.y1) - r.y0)) / 2 + r.y0);
        return;
    }
    int ref = primary_index(w, side, 0);                              // .c:51-54 CY primary or the first building
    if (ref < 0) ref = first_b;
    const auto& rb = w.mission.buildings[static_cast<size_t>(ref)];
    const uint32_t cx = static_cast<uint32_t>(bsq_x(rb)) & 0xffu, cy = static_cast<uint32_t>(bsq_y_raw(gd, rb)) & 0xffu;
    uint32_t n = 0, sx = 0, sy = 0;
    for (const auto& b : w.mission.buildings) {                       // .c:66-79
        if (!b.alive || (b.side & 7u) != side) continue;
        const uint32_t bx = static_cast<uint32_t>(bsq_x(b)) & 0xffu, by = static_cast<uint32_t>(bsq_y_raw(gd, b)) & 0xffu;
        const uint32_t dx = cx - bx, dy = cy - by;
        if (static_cast<int32_t>(dx * dx + dy * dy) < 100) { sx += bx; sy += by; ++n; }
    }
    uint32_t rx = cx, ry = cy;
    if (n != 0) { rx = sx / n; ry = sy / n; }                         // .c:81-101
    *ox = static_cast<uint8_t>(static_cast<int>(rx & 0xffu) > W - 1 ? W - 1 : static_cast<int>(rx & 0xffu));
    *oy = static_cast<uint8_t>(static_cast<int>(ry & 0xffu) > H - 1 ? H - 1 : static_cast<int>(ry & 0xffu));
}

// 0x4a6070(behaviour, side): group (+0x88) of the first building template of that behaviour whose side
// mask (+0x04) has bit `side` (the side index, as the binary does), 0xff = none
uint8_t group_of_behaviour(const GameData& gd, uint8_t beh, uint8_t side) {
    for (uint32_t i = 0; i < 100 && i < gd.buildings.size(); ++i) {
        const auto& bt = gd.buildings[i];
        if (bt.behavior == beh && (bt.side_mask & static_cast<uint8_t>(1u << (side & 0x1fu))) != 0) return bt.building_group;
    }
    return 0xff;
}

// 0x41cc20 GetSelected
void get_selected(GameWorld& w, uint8_t side) {
    OrigAI& a = A(w, side);
    a.set_u32(off::kSelected, 0xffffffffu);                           // .c:12
    for (auto& u : w.mission.units) {                                 // .c:13-23
        if ((u.side & 7u) != side || !unit_in_list(u) || !u.selected) continue;
        if (a.u32(off::kSelected) == 0xffffffffu) {
            a.set_u32(off::kSelected, u.obj_index);
            u.selected = false;
        }
        // else: the "More than one enemy unit selected" debug message (0x42b670)
    }
}
// 0x41cc90 ResetSelected
void reset_selected(GameWorld& w, uint8_t side) {
    OrigAI& a = A(w, side);
    if (a.u32(off::kSelected) == 0xffffffffu) return;
    const int ui = origair::unit_by_index(w, side, static_cast<uint16_t>(a.u32(off::kSelected)));
    if (ui >= 0 && w.mission.units[static_cast<size_t>(ui)].st != OrigState::Dying) {
        w.mission.units[static_cast<size_t>(ui)].selected = true;    // .c:17-19 (+0x10 != 0x11)
    }
    a.set_u32(off::kSelected, 0xffffffffu);
}

uint8_t group_byte(const OrigAI& a, uint32_t g, size_t f) { return a.u8(off::kGroups + g * off::kGroupStride + f); }
void set_group_byte(OrigAI& a, uint32_t g, size_t f, uint8_t v) { a.set_u8(off::kGroups + g * off::kGroupStride + f, v); }
void set_group_u32(OrigAI& a, uint32_t g, size_t f, uint32_t v) { a.set_u32(off::kGroups + g * off::kGroupStride + f, v); }
void set_group_u16(OrigAI& a, uint32_t g, size_t f, uint16_t v) { a.set_u16(off::kGroups + g * off::kGroupStride + f, v); }

// 0x41c3a0 FindFirstFreeGroup
uint8_t first_free_group(const OrigAI& a) {
    for (uint32_t g = 1; g < 0x20; ++g) {
        if (group_byte(a, g, off::kGActive) == 0) return static_cast<uint8_t>(g);
    }
    return 0;
}

// 0x420a70 GetAveragePositionOfGroup (unit +0x28 = UnitEntity::group28)
void group_average_position(const GameWorld& w, uint8_t side, uint8_t g, uint8_t* ox, uint8_t* oy) {
    uint32_t n = 0, sx = 0, sy = 0;
    for (const auto& u : w.mission.units) {
        if ((u.side & 7u) != side || !unit_in_list(u) || u.group28 != g) continue;
        sx += static_cast<uint32_t>(sq_of(u.x_fp));
        sy += static_cast<uint32_t>(sq_of(u.y_fp));
        ++n;
    }
    if (n != 0) { sx /= n; sy /= n; }
    *ox = static_cast<uint8_t>(sx);
    *oy = static_cast<uint8_t>(sy);
}

}  // namespace

// =============================================================================================
// Set-up
// =============================================================================================

void init_record(GameWorld& w, uint8_t side, const AiSideConfig& cfg) {
    OrigAI& a = A(w, side);
    if (cfg.cai_raw_loaded) {
        std::memcpy(a.m.data(), cfg.cai_raw.data(), OrigAI::kSize);   // 0x44f8e0.c:134 (0x42bb80 0xedc0 bytes)
    } else {
        orig_41af50_cai_defaults(a.m.data(), static_cast<uint8_t>(side & 7u));   // [guard] no record loaded
    }
    a.set_u8(off::kSide, static_cast<uint8_t>(side & 7u));             // 0x8d5fb0.c:703 (copies) / :723
    a.set_u8(off::kActive, cfg.ai_active ? 1 : 0);                     // .c:684-691 cleared, :722 AI sides
}

// 0x41e920 GetInitialBuildingPositions
static void orig_41e920_initial_buildings(GameWorld& w, const GameData& gd, uint8_t side) {
    OrigAI& a = A(w, side);
    if (a.u8(off::kPractice) != 0) return;                            // .c:13
    for (size_t i = 0; i < 100; ++i) a.set_u32(off::kMaxBldgs + 4 * i, 0);   // .c:16-23
    a.set_u8(off::kInitCount, 0);
    for (const auto& b : w.mission.buildings) {                       // .c:24-45
        if (!b.alive || (b.side & 7u) != side || b.type >= gd.buildings.size()) continue;
        const auto& bt = gd.buildings[b.type];
        if (bt.behavior == 0x0e) continue;
        const uint8_t n = a.u8(off::kInitCount);
        if (n > 0x95) break;   // the "Too many initial buildings" error stops the game; we stop the list
        const size_t r = off::kInitBldgs + static_cast<size_t>(n) * off::kInitStride;
        a.set_u8(r + off::kIBType, b.type);
        a.set_u8(r + off::kIBX, static_cast<uint8_t>(bsq_x(b)));
        a.set_u8(r + off::kIBY, static_cast<uint8_t>(static_cast<int8_t>(bsq_y_raw(gd, b)) - (bt.y_pixel_offset >> 5)));
        a.set_u16(r + off::kIBIndex, b.obj_index);
        a.set_u8(r + off::kIBAlive, 1);
        const size_t g = off::kMaxBldgs + 4u * bt.building_group;
        a.set_u32(g, a.u32(g) + 1);
        a.set_u8(off::kInitCount, static_cast<uint8_t>(n + 1));
    }
}

namespace {
void do_unit_facings(GameWorld& w, const GameData& gd, uint8_t side);   // 0x420c85 (military section)
}  // namespace

void orig_41b250_activate_ai(GameWorld& w, const GameData& gd, uint8_t side) {
    side &= 7u;
    OrigAI& a = A(w, side);
    // .c:22-29 "AI not initialised correctly" check (debug message only)
    const uint32_t r1 = w.sim_rand();                                 // .c:30 (0x41b2c0, line 0xe2)
    a.set_u32(off::kAttackTimer, a.u32(off::kFirstAttack));           // .c:31
    a.set_u32(off::kBuyMult, x87_mul_int_f32_to_f32(static_cast<int32_t>(r1 % 0x1eu + 0x3cu), kF001));   // .c:32 fild; fmul 0.01f; fstp
    a.set_u8(off::kRepairPadGrp, group_of_behaviour(gd, 6, side));   // .c:33-34 0x4a6070(6, side)
    const uint32_t pct = a.u8(off::kTimingPct);
    const uint32_t r2 = w.sim_rand();                                 // .c:35 (line 0xea)
    // disasm 0x41b32a-0x41b35e: edi = pct - r % (2 pct) + 100; fild dword; fmul 0.01f; fimul [+0xf10]; __ftol
    // (2 pct == 0 would divide by zero in the original; the data never has it)
    const uint32_t d2 = (pct * 2u) != 0 ? r2 % (pct * 2u) : 0u;
    const int32_t v2 = static_cast<int32_t>(pct - d2 + 100u);
    a.set_u32(off::kAttackTimer, static_cast<uint32_t>(x87_ftol_i32_f32_i32(v2, kF001, a.i32(off::kFirstAttack))));
    const uint32_t r3 = w.sim_rand();                                 // .c:39 (line 0xee)
    // disasm 0x41b37d-0x41b3b3: fild qword (u32 [+0xf1c], high 0); fild dword v; fmul 0.01f; fmulp; __ftol
    const uint32_t d3 = (pct * 2u) != 0 ? r3 % (pct * 2u) : 0u;
    const int32_t v3 = static_cast<int32_t>(pct - d3 + 100u);
    {
        const XF p = x_mul(x_i64(v3), x_f32(kF001));
        a.set_u32(off::kF24, static_cast<uint32_t>(static_cast<uint64_t>(x_ftol(x_mul(x_u64(a.u32(off::kF1C)), p)))));
    }
    if (w.difficulty == 2) {                                          // .c:44-48 DAT_004e8bf0 == 2: fild qword; fmul 0.75
        a.set_u32(off::kBuildRate, static_cast<uint32_t>(static_cast<uint64_t>(
                                       x_ftol(x_mul(x_u64(a.u32(off::kBuildRate)), x_d64(kD075))))));
    }
    orig_41e920_initial_buildings(w, gd, side);                       // .c:49
    for (uint32_t g = 0; g < 0x20; ++g) {                             // .c:50-74 (disasm 0x41b3fa-0x41b416)
        set_group_byte(a, g, off::kGActive, 0);
        set_group_byte(a, g, off::kGTask, 0);
        set_group_u32(a, g, off::kGStr, 0);
        set_group_u32(a, g, off::kGCount, 0);
        set_group_byte(a, g, off::kGSub, 0);
        set_group_u32(a, g, off::kGFlags, 0);
        set_group_u32(a, g, off::kGAge, 0);
        set_group_u16(a, g, off::kGTarget, 0xffffu);
    }
    set_group_byte(a, 0, off::kGActive, 1);                           // .c:80 +0x52
    const uint8_t dg = first_free_group(a);                           // .c:81-84 +0x1d3d, task 2
    a.set_u8(off::kInitialGroup, dg);
    set_group_byte(a, dg, off::kGTask, 2);
    if (!w.is_skirmish && !w.is_multiplayer) {                        // .c:85-87 DAT_00797e34 != 1 && !DAT_007984c4
        orig_41c3e0_group_new_units(w, gd, side, dg, true);
    }
    do_unit_facings(w, gd, side);                                     // .c:88 0x8d75c0 -> 0x420c85
    const uint32_t strength = static_cast<uint32_t>(orig_41c340_group_strength(w, gd, side, dg, 1));   // .c:89 (task 1)
    set_group_u32(A(w, side), dg, off::kGStr, strength);
    set_group_u32(A(w, side), dg, off::kGStr0, strength);
    set_group_byte(A(w, side), dg, off::kGActive, 1);
    {
        OrigAI& a2 = A(w, side);
        const uint8_t gg = first_free_group(a2);                      // .c:93-106 +0x1d3c, task 1
        set_group_byte(a2, gg, off::kGTask, 1);
        a2.set_u8(off::kReserveGroup, gg);
        set_group_u32(a2, gg, off::kGStr, 0);
        set_group_u32(a2, gg, off::kGStr0, 0);
        set_group_byte(a2, gg, off::kGActive, 1);
    }
    if (a.u8(off::kPractice) != 0) a.set_u8(off::kMcvSeen, 0);        // .c:102-104
    uint8_t bx = 0, by = 0;
    base_position(w, gd, side, &bx, &by);                             // .c:105 0x46e3f0
    a.set_u8(off::kBaseX, bx);
    a.set_u8(off::kBaseY, by);
    a.set_u8(off::kGuardBldgs, 0);                                    // .c:106
    if (a.u32(off::kGuardSize) == 0) a.set_u8(off::kGuardArea, 0);   // .c:107-109
    if (a.u8(off::kGuardArea) == 0) {                                 // .c:110-112
        a.set_u8(off::kDefendLast, 0xff);
    } else {                                                          // .c:113-132 defend area from the base rectangle
        const Rect r = base_rect(w, gd, side);
        const uint8_t n = a.u8(off::kNumDefend);
        const size_t d = off::kDefend + static_cast<size_t>(n) * off::kDefendStride;
        if (d + off::kDefendStride <= OrigAI::kSize) {
            a.set_u8(d + 2, r.y0);
            a.set_u8(d + 3, r.y1);
            a.set_u8(d + 0, r.x0);
            a.set_u8(d + 1, r.x1);
            a.set_u32(d + 8, 1000);
            a.set_u32(d + 0xc, 100);
            a.set_u32(d + 0x10, 0xffffffffu);
        }
        a.set_u8(off::kDefendLast, n);
        a.set_u8(off::kNumDefend, static_cast<uint8_t>(n + 1));
    }
    {
        OrigAI& a3 = A(w, side);                                      // .c:141-144 FreePercentage of the initial group
        const uint8_t ig = a3.u8(off::kInitialGroup);
        const int32_t sp = static_cast<int32_t>(a3.u32(off::kGroups + ig * off::kGroupStride + off::kGStr)) *
                           static_cast<int32_t>(a3.u8(off::kFreePct)) / 100;
        if (sp != 0) orig_41ca60_splinter(w, gd, side, ig, 0xff, sp);   // into "group 0xff" (see rr8)
    }
    clear_units(w, side);                                             // .c:145 0x41cdb0
}

void activate_all(GameWorld& w, const GameData& gd) {
    // buildings made by the map loader get their object index and primary slot first (0x4563ef)
    origbldg::orig_init_untracked(w, gd);
    // 0x4563ef.c:135 ran 0x46be50 for every side that got a building: the icon lists of all sides
    for (uint8_t s = 0; s < 8; ++s) w.validate_side_queues_and_prereqs(s, gd);
    for (uint8_t s = 0; s < 8; ++s) {                                 // 0x8d7600.c:827-833
        if (A(w, s).u8(off::kActive) != 0) orig_41b250_activate_ai(w, gd, s);
    }
}

// =============================================================================================
// DoMCVs 0x422140 and helpers
// =============================================================================================
static const int8_t kSpiralDX[4] = {-1, 0, 1, 0};   // 0x4eb2d8 (file bytes ff 00 01 00)
static const int8_t kSpiralDY[4] = {0, 1, 0, -1};   // 0x4eb2dc (00 01 00 ff)
static const uint8_t kSpiralInc[4] = {0, 1, 0, 1};  // 0x4eb2e0 (00 01 00 01)

bool orig_423020_can_deploy_mcv_here(const GameWorld& w, uint8_t side, int x, int y) {
    const int W = w.mission.width, H = w.mission.height;
    if (x < 2 || y < 2 || W - 2 < x || H - 2 < y) return false;      // .c:14-17
    for (int yy = y - 1; yy < y + 2; ++yy) {                          // .c:18-38
        for (int xx = x - 1; xx < x + 2; ++xx) {
            const uint32_t f = oflags_at(w, xx, yy);
            if ((f & 0x70b000u) != 0xa000u) return false;
            if ((f & 0x3f8u) != 0 && (f & 7u) != side) return false;
        }
    }
    return true;
}

// 0x423220 GetPlaceToMoveTo: spiral from (*x, *y) for a square outside the rectangle
static bool orig_423220_place_to_move(const GameWorld& w, int x0, int y0, int x1, int y1, uint32_t radius, uint8_t* px,
                                      uint8_t* py) {
    uint32_t x = *px, y = *py;
    uint8_t step = 1, left = 1;
    uint32_t dir = 0, cur = 1;
    const uint32_t lim = (radius & 0xffu) * 2 + 2;
    if (lim < 2) return false;
    do {
        x += static_cast<uint32_t>(static_cast<int32_t>(kSpiralDX[dir]));   // .c:27-28
        y += static_cast<uint32_t>(static_cast<int32_t>(kSpiralDY[dir]));
        if (static_cast<int32_t>(x) >= 0 && static_cast<int32_t>(y) >= 0 && static_cast<int32_t>(x) < w.mission.width &&
            static_cast<int32_t>(y) < w.mission.height &&
            (static_cast<int32_t>(x) < (x0 & 0xff) || static_cast<int32_t>(y) < (y0 & 0xff) ||
             (x1 & 0xff) < static_cast<int32_t>(x) || (y1 & 0xff) < static_cast<int32_t>(y)) &&
            (oflags_at(w, static_cast<int>(x), static_cast<int>(y)) & 0x63f8u) == 0x6000u) {   // .c:29-35
            *px = static_cast<uint8_t>(x);
            *py = static_cast<uint8_t>(y);
            return true;
        }
        left = static_cast<uint8_t>(left - 1);                        // .c:40-46
        if (left == 0) {
            step = static_cast<uint8_t>(step + kSpiralInc[dir]);
            cur = step;
            dir = (dir + 1) & 3u;
            left = step;
        }
    } while (cur < lim);
    return false;
}

// 0x423100 KickUnitsOutofArea: the first unit of the side in the rectangle (not `except`) that can take
// an order and is in state 2 or 3 is moved out (one unit per call)
static bool orig_423100_kick(GameWorld& w, const GameData& gd, uint8_t side, uint8_t x0, uint8_t y0, uint8_t x1,
                             uint8_t y1, int except) {
    (void)gd;
    for (size_t i = 0; i < w.mission.units.size(); ++i) {             // .c:16-34
        UnitEntity& u = w.mission.units[i];
        if ((u.side & 7u) != side || !unit_in_list(u)) continue;
        const uint8_t ux = static_cast<uint8_t>(sq_of(u.x_fp)), uy = static_cast<uint8_t>(sq_of(u.y_fp));
        if (x0 <= ux && ux <= x1 && y0 <= uy && uy <= y1 && static_cast<int>(i) != except &&
            origmove::orig_49f4a0_can_take_order(u, 0) && (u.st == 2 || u.st == 3)) {
            clear_units(w, side);                                     // .c:35-36
            u.selected = true;
            uint8_t tx = ux, ty = uy;
            orig_423220_place_to_move(w, x0 - 1, y0 - 1, x1 + 1, y1 + 1, 8, &tx, &ty);   // .c:37
            send_move(w, side, tx, ty);                               // .c:38 0x459450
            return true;
        }
    }
    return false;
}

// 0x422ec0 DealWithMCV
static void orig_422ec0_deal_with_mcv(GameWorld& w, const GameData& gd, uint8_t side, int ui) {
    OrigAI& a = A(w, side);
    UnitEntity& u = w.mission.units[static_cast<size_t>(ui)];
    int x = sq_of(u.x_fp), y = sq_of(u.y_fp);                         // .c:22-25
    uint8_t dir = 0, step = 1, left = 1;
    if (!orig_423020_can_deploy_mcv_here(w, side, x, y)) {            // .c:26-56
        for (;;) {
            x += kSpiralDX[dir];
            y += kSpiralDY[dir];
            if (orig_423020_can_deploy_mcv_here(w, side, x, y)) break;
            left = static_cast<uint8_t>(left - 1);
            if (left == 0) {
                step = static_cast<uint8_t>(step + kSpiralInc[dir]);
                dir = static_cast<uint8_t>((dir + 1) & 3u);
                left = step;
            }
            if (0x0d < step) return;
        }
        clear_units(w, side);                                         // .c:44
        if (u.st == OrigState::Dying) return;
        u.selected = true;
        a.set_u32(off::kKickX0, static_cast<uint32_t>(x - 1));        // .c:49-52
        a.set_u32(off::kKickX1, static_cast<uint32_t>(x + 1));
        a.set_u32(off::kKickY0, static_cast<uint32_t>(y - 1));
        a.set_u32(off::kKickY1, static_cast<uint32_t>(y + 1));
        send_move(w, side, x, y);                                     // .c:53 0x459450
        a.set_u8(off::kBuilding, 1);                                  // .c:54 +0x1d49
    }
    orig_423100_kick(w, gd, side, static_cast<uint8_t>(x - 1), static_cast<uint8_t>(y - 1), static_cast<uint8_t>(x + 1),
                     static_cast<uint8_t>(y + 1), ui);                // .c:56-58
}

static void orig_422140_do_mcvs(GameWorld& w, const GameData& gd, uint8_t side) {
    OrigAI& a = A(w, side);
    const bool no_bldg_icons = w.side_buildable_buildings(side, gd).empty();   // .c:17 +0x260b4 == 0
    if (!no_bldg_icons) a.set_u8(off::kMcvSeen, 1);                   // .c:18-20
    if ((w.tick & 0x3fu) != 0) return;                                // .c:21
    for (size_t i = 0; i < w.mission.units.size(); ++i) {             // .c:22-37
        UnitEntity& u = w.mission.units[i];
        if ((u.side & 7u) != side || !unit_in_list(u) || u.type >= gd.units.size()) continue;
        if (gd.units[u.type].behavior != 6 || u.st != 2 || !origmove::orig_49f4a0_can_take_order(u, 0)) continue;
        if (!w.can_deploy_mcv(u, gd)) {                               // .c:27-29 0x443250 -> 0x8fcb60
            orig_422ec0_deal_with_mcv(w, gd, side, static_cast<int>(i));
        } else if (u.deviate_timer != 0 || no_bldg_icons) {           // .c:31-33 (+0x2e, Deviator countdown)
            send_param(w, side, OrderType::UnitDeploy, u.id);         // 0x45a3f0 (node +0x26 = unit)
        }
    }
}

// =============================================================================================
// DoRepairs 0x41bf00
// =============================================================================================
void orig_41bf00_do_repairs(GameWorld& w, const GameData& gd, uint8_t side) {
    const OrigAI& a = A(w, side);
    const uint32_t mod = a.u32(off::kRepairTicks);
    if (mod == 0) return;   // div by zero in the original (disasm 0x41bf41); the data never has it
    const auto& ec = w.economy[side];
    for (auto& b : w.mission.buildings) {                             // disasm 0x41bf24-0x41bfd1
        if (!b.alive || (b.side & 7u) != side || b.type >= gd.buildings.size()) continue;
        if (static_cast<uint32_t>(b.obj_index) % mod != w.tick % mod) continue;   // 0x41bf38-0x41bf50
        const auto& bt = gd.buildings[b.type];
        if ((bt.default_bldg_flags & 0x200u) == 0) continue;          // 0x41bf66 template +0x58 & 0x200
        // 0x41bf91-0x41bfaf: fild qword (u32 template max hp); fmul float [+0x13ac + type * 4]; __ftol;
        // cmp [+0x24], eax; jge (signed)
        const int32_t thr = x87_ftol_u32_f32(static_cast<uint32_t>(bt.max_hp), a.u32(off::kBldgRepair + 4u * b.type));
        if (b.hp >= thr) continue;
        if (funds(ec) <= 10u) continue;                               // 0x41bfbf cmp 0xa; jbe
        origbldg::set_flags28(b, origbldg::flags28(b) | 1u);          // 0x41bfc4-0x41bfc9 +0x28 |= 1
    }
}

// =============================================================================================
// MonitorHarvesters 0x421fa0
// =============================================================================================
static void orig_421fa0_monitor_harvesters(GameWorld& w, const GameData& gd, uint8_t side) {
    if (((w.tick + side) & 0x1fu) != 0) return;                       // .c:18
    for (size_t i = 0; i < w.mission.units.size(); ++i) {
        UnitEntity& u = w.mission.units[i];
        if ((u.side & 7u) != side || !unit_in_list(u) || u.type >= gd.units.size()) continue;
        const auto& ut = gd.units[u.type];
        // .c:22-49: an unarmed crusher hit by infantry less than 10 checks ago drives to the attacker
        if (ut.primary_weapon == -1 && ut.can_crush_infantry != 0 && u.ticks_since_attacked < 10 &&
            u.last_attacker_id > 0 && u.last_attacker_side != 0xff) {
            int ai = -1;
            for (size_t k = 0; k < w.mission.units.size(); ++k) {     // +0x30 / +0x32 object, +0x90 == 1
                const auto& o = w.mission.units[k];
                if (o.id == u.last_attacker_id && (o.side & 7u) == (u.last_attacker_side & 7u) && unit_in_list(o)) {
                    ai = static_cast<int>(k);
                    break;
                }
            }
            if (ai >= 0) {
                const UnitEntity& att = w.mission.units[static_cast<size_t>(ai)];
                if (att.type < gd.units.size() && gd.units[att.type].is_infantry != 0 &&
                    origmove::orig_49f4a0_can_take_order(u, 0) && u.st != OrigState::Dying) {
                    clear_units(w, side);                             // .c:36
                    u.selected = true;
                    send_move(w, side, sq_of(att.x_fp) & 0xff, sq_of(att.y_fp) & 0xff);   // .c:37-46 0x459450
                }
            }
        }
        // .c:50-60 harvesters not carried: idle -> 0xb; hit while below a quarter of the template hp -> 0xd
        if (ut.behavior == 1 && (origmove::orig_flags_400140(u) & 0x100u) == 0) {
            if (u.st == 2 && w.set_unit_state(u, 0x0b, gd)) origorders::mirror_order_from_state(w, gd, u);
            if (u.ticks_since_attacked < 10 && u.hp < static_cast<int32_t>(static_cast<uint32_t>(ut.max_hp) >> 2) &&
                u.st != 0x0d && w.set_unit_state(u, 0x0d, gd)) {
                origorders::mirror_order_from_state(w, gd, u);
            }
        }
    }
}

// =============================================================================================
// DoBuildUnits 0x41bfe0 and its helpers
// =============================================================================================
bool orig_41bea0_should_build_now(GameWorld& w, uint8_t side) {
    OrigAI& a = A(w, side);
    const uint32_t rate = a.u8(off::kUnderAttack) == 0 ? a.u32(off::kBuildRate) : a.u32(off::kEmergencyRate);   // .c:13-18
    const uint32_t c = a.u32(off::kBuildCount) + 1u;                  // .c:19-20
    a.set_u32(off::kBuildCount, c);
    if (c < rate) return false;                                       // .c:22-24 (unsigned)
    a.set_u32(off::kBuildCount, 0);                                   // .c:25
    return true;
}

bool orig_4430d0_can_unit_be_built(const GameWorld& w, const GameData& gd, uint8_t side, int type, bool p3) {
    if (type < 0 || type >= static_cast<int>(gd.units.size())) return false;
    auto special_beh = [](uint8_t b) { return b == 9 || b == 10 || b == 4 || b == 12; };
    if (p3 && special_beh(gd.units[static_cast<size_t>(type)].behavior)) return true;   // .c:17-21
    const int32_t grp = gd.units[static_cast<size_t>(type)].prereq1_bldg_grp;          // 0x77e278 (+0x28)
    for (const auto& q : w.economy[side].unit_queues) {               // .c:22-37 +0x26530, 10 slots
        const int t = q.building_type;
        if (t < 0 || t >= static_cast<int>(gd.units.size())) continue;
        if (gd.units[static_cast<size_t>(t)].prereq1_bldg_grp == grp && !special_beh(gd.units[static_cast<size_t>(t)].behavior)) {
            return false;
        }
    }
    return true;
}

namespace {
// 0x422e60 InIconList: the type is in the side's unit list (+0x261ac / +0x261b4)
bool in_icon_list(const std::vector<int>& icons, int type) {
    return std::find(icons.begin(), icons.end(), type) != icons.end();
}
}  // namespace

bool orig_41b850_can_build_unit(const GameWorld& w, const GameData& gd, uint8_t side, int type) {
    if (!orig_4430d0_can_unit_be_built(w, gd, side, type, true)) return false;   // .c:20-23
    const uint32_t cost = static_cast<uint32_t>(const_cast<GameWorld&>(w).sim_unit_cost(type, side, gd));   // .c:27 0x8dc4b0
    if (funds(w.economy[side]) < cost) return false;                  // .c:28-30
    return in_icon_list(w.side_buildable_units(side, gd), type);      // .c:31-42 +0x261b4
}

// 0x420350 ShouldIBuildUnit
static bool orig_420350_should_build_unit(const GameWorld& w, const GameData& gd, uint8_t side, int type) {
    const OrigAI& a = A(w, side);
    const uint32_t cost = static_cast<uint32_t>(const_cast<GameWorld&>(w).sim_unit_cost(type, side, gd));
    if (funds(w.economy[side]) <= a.u32(off::kStash + 6 * 4) + cost) {   // .c:21 (unsigned, +0x106c)
        if (a.u8(off::kUnitOverride) == 0 && a.u8(off::kUnderAttack) == 0) return false;
    }
    return true;
}

UnitScore orig_41b910_score(uint32_t ratio_bits, uint32_t sum_ratio_bits, uint32_t cnt, uint32_t sum_cnt,
                            uint32_t rand_value, uint8_t jitter, uint32_t best_bits) {
    UnitScore r;
    const XF q1 = x_div(x_f32(ratio_bits), x_f32(sum_ratio_bits));    // 0x41ba8e fld ratio; fdiv sum
    const uint32_t q1f = x_to_f32(q1);                                // 0x41bab4 fst dword [esp+0x14]
    const XF c = x_div(x_u64(cnt), x_u64(sum_cnt));                   // 0x41baaa-0x41baba fild qword x2; fdivp
    const uint32_t cf = x_to_f32(c);                                  // 0x41bac6 fstp dword [esp+0x10]
    XF score;
    const int z = x_cmp(q1, x_zero(false));                           // 0x41babe fcomp 0.0f; test ah,0x40 (C3)
    if (z == 1 || z == 3) {
        score = x_f32(kF100000);                                      // 0x41bacf
    } else {
        r.rolled = true;                                              // 0x41bae1 sim_rand (line 0x27b)
        const uint32_t rem = jitter != 0 ? (rand_value % jitter) & 0xffu : 0u;   // div ecx (jitter 0 faults)
        score = x_div(x_f32(cf), x_f32(q1f));                         // 0x41baec fld [cf]; fdiv [q1f]
        score = x_mul(score, x_i64(static_cast<int32_t>(rem + 100u)));   // 0x41bb14 fimul
        score = x_mul(score, x_f32(kF001));                           // 0x41bb18 fmul 0.01f
    }
    r.taken = x_c0(score, x_f32(best_bits));                          // 0x41bb1e fcom best; test ah,1
    r.score_f32 = x_to_f32(score);                                    // 0x41bb29 fstp dword best
    return r;
}

int orig_41b910_find_best_unit(GameWorld& w, const GameData& gd, uint8_t side) {
    OrigAI& a = A(w, side);
    const auto& ec = w.economy[side];
    const uint32_t harv = harvester_count(w, gd, side);
    const uint32_t refs = group_count(w, gd, side, special(gd, 7));   // +0x245c1 + DAT_006d60df (refinery group)
    a.set_u8(off::kNeedHarv, harv < refs * a.u8(off::kHarvPerRef) ? 1 : 0);   // .c:40-45
    const int harv_type = special(gd, 16);                            // _DAT_006d60e8
    if (a.u8(off::kNeedHarv) != 0 && /* 0x420300 */ true && orig_41b850_can_build_unit(w, gd, side, harv_type)) {
        return harv_type;                                             // .c:46-51
    }
    const int mcv_type = special(gd, 15);                             // DAT_006d60e7
    if (a.u8(off::kPractice) != 0 && primary_none(ec, 0) && type_count(w, side, mcv_type) == 0 &&
        (w.sim_rand() & 7u) == 1u) {                                  // .c:52-57 (disasm 0x41b9dd line 0x24f)
        return mcv_type;
    }
    const std::vector<int> icons = w.side_buildable_units(side, gd);
    std::array<bool, 60> listed{};
    uint32_t sum_bits = 0;                                            // [esp+0x20] float 0
    uint32_t sum_cnt = 0;                                             // [esp+0x18]
    std::array<uint32_t, 60> cnt{};
    for (int i = 0; i < 60; ++i) {                                    // disasm 0x41ba22-0x41ba62
        cnt[static_cast<size_t>(i)] = type_count(w, side, i);
        if (in_icon_list(icons, i)) {
            sum_bits = x_to_f32(x_add(x_f32(sum_bits), x_f32(a.u32(off::kUnitRatio + 4u * static_cast<size_t>(i)))));
            sum_cnt += cnt[static_cast<size_t>(i)];
            listed[static_cast<size_t>(i)] = true;                    // 0x3f800000 marker
        }
    }
    uint32_t best = kF100000;                                         // [esp+0x28]
    uint8_t best_idx = 0xff;
    for (int i = 0; i < 60; ++i) {                                    // disasm 0x41ba81-0x41bb42
        if (!listed[static_cast<size_t>(i)]) continue;
        const uint32_t rb = a.u32(off::kUnitRatio + 4u * static_cast<size_t>(i));
        // the draw happens only when ratio / sum != 0 (disasm 0x41bacd)
        const XF q1 = x_div(x_f32(rb), x_f32(sum_bits));
        const int z = x_cmp(q1, x_zero(false));
        const uint32_t rv = (z == 1 || z == 3) ? 0u : w.sim_rand();
        const UnitScore s = orig_41b910_score(rb, sum_bits, cnt[static_cast<size_t>(i)], sum_cnt, rv, a.u8(off::kUnitJitter), best);
        if (s.taken) {
            best = s.score_f32;
            best_idx = static_cast<uint8_t>(i);
        }
    }
    if (best_idx != 0xff && orig_420350_should_build_unit(w, gd, side, best_idx)) {   // disasm 0x41bb48-0x41bb61
        if (a.u8(off::kNeedHarv) == 0) return best_idx;
        if (orig_41b850_can_build_unit(w, gd, side, best_idx)) return best_idx;   // 0x41bb7f
    }
    return -1;
}

bool orig_442c20_exit_free(const GameWorld& w, const GameData& gd, uint8_t side, int type) {
    // 0x442c20(type, side, ..., 1) != 0 (ported in orig_production.cpp)
    if (type < 0 || type >= static_cast<int>(gd.units.size())) return false;
    return origprod::orig_442c20_build_pos(w, gd, type, side, true).bldg >= 0;
}

static void orig_41bfe0_do_build_units(GameWorld& w, const GameData& gd, uint8_t side) {
    if (!orig_41bea0_should_build_now(w, side)) return;              // .c:18
    const int t = orig_41b910_find_best_unit(w, gd, side);           // .c:19
    if (t == -1) return;
    if (!orig_41b850_can_build_unit(w, gd, side, t)) return;         // .c:21
    if (!orig_442c20_exit_free(w, gd, side, t)) return;               // .c:23-25 0x442c20(..., 1)
    send_param(w, side, OrderType::BuildUnitPick, t);                 // .c:26 0x45a0b0 (0x27)
}

// =============================================================================================
// DoOverrides 0x422c20
// =============================================================================================
static void orig_422c20_do_overrides(GameWorld& w, const GameData& gd, AudioEngine* audio, uint8_t side) {
    OrigAI& a = A(w, side);
    if (a.u8(off::kDontSell) != 0 || (w.tick & 7u) != side) return;  // .c:29-30
    a.set_u8(off::kUnitOverride, 0);                                  // .c:31-32
    a.set_u8(off::kBldgOverride, 0);
    auto& ec = w.economy[side];
    const uint32_t storage = static_cast<uint32_t>(w.get_storage_capacity(side, gd));   // +0x24258
    if (static_cast<uint32_t>(ec.spice) == storage) {                 // .c:35-38
        a.set_u8(off::kBldgOverride, 1);
        a.set_u8(off::kUnitOverride, 1);
    }
    if (w.side_buildable_buildings(side, gd).empty()) return;         // .c:39 +0x260b4 == 0
    const uint8_t refs = group_count(w, gd, side, special(gd, 7));    // .c:41
    const uint8_t harv = harvester_count(w, gd, side);                // .c:43
    if (funds(ec) == 0) {                                             // .c:46-48
        a.set_u8(off::kNoCash, 1);
        if (refs != 0 || harv == 0) return;
    }
    a.set_u8(off::kNoCash, 0);                                        // .c:49
    if (static_cast<uint32_t>(ec.power_consumed) <= static_cast<uint32_t>(ec.power_generated)) return;   // .c:50-52 +0x245ac <= +0x245a8
    bool damaged = false;
    for (auto& b : w.mission.buildings) {                             // .c:53-60
        if (!b.alive || (b.side & 7u) != side || b.type >= gd.buildings.size()) continue;
        const auto& bt = gd.buildings[b.type];
        if (bt.power_delta < 0 && b.hp < bt.max_hp) {
            damaged = true;
            origbldg::set_flags28(b, origbldg::flags28(b) | 1u);
        }
    }
    a.set_u8(off::kBldgOverride, 1);                                  // .c:61
    if (!damaged && funds(ec) < 400u) {                               // .c:63-66
        int pick = -1;
        for (size_t i = 0; i < w.mission.buildings.size() && pick < 0; ++i) {   // .c:67-78 template +0x4e
            const auto& b = w.mission.buildings[i];
            if (b.alive && (b.side & 7u) == side && b.type < gd.buildings.size() && gd.buildings[b.type].requires_power != 0) {
                pick = static_cast<int>(i);
            }
        }
        if (pick < 0) {
            // disasm 0x422daf-0x422dde: fild hp; fild qword template max hp; fmul 0.1f; fcompp; test ah,0x41
            // -> skip unless 0.1 * max > hp; then +0x41 < 10
            for (size_t i = 0; i < w.mission.buildings.size() && pick < 0; ++i) {
                const auto& b = w.mission.buildings[i];
                if (!b.alive || (b.side & 7u) != side || b.type >= gd.buildings.size()) continue;
                const XF thr = x_mul(x_u64(static_cast<uint32_t>(gd.buildings[b.type].max_hp)), x_f32(kF01));
                const int c = x_cmp(thr, x_i64(b.hp));
                if (c == 2 && b.age41 < 10) pick = static_cast<int>(i);
            }
        }
        if (pick < 0) {
            uint8_t best = 0;                                         // .c:100-107 largest template +0x5d
            for (size_t i = 0; i < w.mission.buildings.size(); ++i) {
                const auto& b = w.mission.buildings[i];
                if (!b.alive || (b.side & 7u) != side || b.type >= gd.buildings.size()) continue;
                if (best < gd.buildings[b.type].build_icon_priority) {
                    pick = static_cast<int>(i);
                    best = gd.buildings[b.type].build_icon_priority;
                }
            }
        }
        if (pick >= 0) {
            BuildingEntity& b = w.mission.buildings[static_cast<size_t>(pick)];
            if ((origbldg::flags28(b) & 0x400000eu) == 0) {           // .c:111-116
                origbldg::orig_456ee0_sell(w, gd, audio, pick);       // 0x456ee0 SellBuilding (direct)
                origbldg::set_flags28(b, origbldg::flags28(b) | 0x4000000u);
            }
        }
    }
    a.set_u8(off::kBldgOverride, 1);                                  // .c:119
}

// =============================================================================================
// MonitorBuildings 0x41eab0
// =============================================================================================
static void orig_41eab0_monitor_buildings(GameWorld& w, const GameData& gd, AudioEngine* audio, uint8_t side) {
    OrigAI& a = A(w, side);
    if ((w.tick & 7u) != side) return;                                // .c:18
    for (size_t i = 0; i < w.mission.buildings.size(); ++i) {         // .c:20-27
        BuildingEntity& b = w.mission.buildings[i];
        if (!b.alive || (b.side & 7u) != side) continue;
        const uint32_t f = origbldg::flags28(b);
        if ((f & 0x2000000u) != 0 && (f & 0x4000000u) == 0) {
            origbldg::set_flags28(b, f & 0xfdffffffu);
            origbldg::orig_456ee0_sell(w, gd, audio, static_cast<int>(i));   // 0x456ee0 (direct)
            origbldg::set_flags28(b, origbldg::flags28(b) | 0x4000000u);
        }
    }
    const uint8_t n = a.u8(off::kInitCount);
    for (uint32_t k = 0; k < n; ++k) {                                // .c:29-43
        const size_t r = off::kInitBldgs + k * off::kInitStride;
        // the object at the record's index in state 0x11. [bridge] a removed building's slot keeps its
        // last state (0x11) in the original until the slot is reused; here "no building of the side at
        // that index" reads as 0x11, a unit holding the index as not 0x11.
        const uint16_t idx = a.u16(r + off::kIBIndex);
        const int bi = origstates::orig_4a4740_building(w, side, idx);
        bool dying;
        if (bi >= 0) dying = w.mission.buildings[static_cast<size_t>(bi)].bst == 0x11;
        else dying = origair::unit_by_index(w, side, idx) < 0;
        if (dying && a.u8(r + off::kIBAlive) != 0) {
            a.set_u8(r + off::kIBAlive, 0);
            a.set_u32(r + off::kIBZero, 0);
            const uint8_t t = a.u8(r + off::kIBType);
            a.set_u32(r + off::kIBTimer, a.u32(off::kRebuildDelay + 4u * (t < 100 ? t : 0)));
        }
    }
}

// =============================================================================================
// DoBuildCarryalls 0x4203d0
// =============================================================================================
static void orig_4203d0_build_carryalls(GameWorld& w, const GameData& gd, uint8_t side) {
    const OrigAI& a = A(w, side);
    const auto& ec = w.economy[side];
    if (a.u32(off::kStash + 4 * 4) > funds(ec)) return;               // .c:18 (+0x1064 <= cash + spice)
    const uint32_t want = static_cast<uint32_t>(group_count(w, gd, side, special(gd, 7))) * a.u8(off::kCarryPerRef);
    if (!(ec.carryalls_free < want)) return;                          // .c:19-20 +0x245c0
    const int t = my_unit(w, gd, side, special(gd, 0));              // .c:21 0x46c570(DAT_006d60d8)
    if (!orig_41b850_can_build_unit(w, gd, side, t)) return;          // .c:22
    if (harvester_count(w, gd, side) == 0) return;                    // .c:24 0x420320
    send_param(w, side, OrderType::BuildUnitPick, t);                 // .c:26 0x45a0b0
}

// =============================================================================================
// RebuildBuildings 0x41ebc0 and the placement helpers
// =============================================================================================
namespace {

// 0x428c30 -> 0x8d8a30: own building on a 0x8000 tile -> 1, own concrete -> 2
void adjacency(const GameWorld& w, int x, int y, uint8_t side, uint8_t* flags) {
    if (x < 0 || x >= w.mission.width || y < 0 || y >= w.mission.height) return;
    const uint32_t f = oflags_at(w, x, y);
    if ((f & 0x10u) != 0 && (tileatr(w, x, y) & 0x8000u) != 0 && (f & 7u) == side) *flags |= 1;
    if ((f & 0x800u) != 0 && ((f >> 17) & 7u) == side) *flags |= 2;
}

// 0x421a90 ConcreteAlready
bool concrete_already(const GameWorld& w, uint32_t x, uint32_t y) {
    x &= 0xffu;
    y &= 0xffu;
    if (!(static_cast<int>(x) < w.mission.width - 2)) return false;
    if (!(static_cast<int>(y) < w.mission.height - 2)) return false;
    bool all = true;
    for (uint32_t yy = y; yy < y + 2; ++yy) {
        for (uint32_t xx = x; xx < x + 2; ++xx) {
            if ((oflags_at(w, static_cast<int>(xx), static_cast<int>(yy)) & 0x800u) == 0) all = false;
        }
    }
    return all;
}

// 0x4212a0 CanAIPlaceConcrete
bool can_place_concrete(const GameWorld& w, const GameData& gd, uint8_t side, int type, uint32_t x, uint32_t y) {
    if (type < 0 || type >= static_cast<int>(gd.buildings.size())) return false;
    const uint32_t mask = gd.buildings[static_cast<size_t>(type)].impassable_mask;   // +0x54
    const int W = w.mission.width, H = w.mission.height;
    x &= 0xffu;
    y &= 0xffu;
    uint8_t fl = 0;
    uint32_t bit = 1;
    for (int ry = 0; ry < 4; ++ry) {                                  // .c:26-52
        for (int rx = 0; rx < 4; ++rx, bit <<= 1) {
            if ((bit & mask) == 0) continue;
            const int tx = static_cast<int>(x) + rx, ty = static_cast<int>(y) + ry;
            if (!(tx < W) || !(ty < H)) continue;
            const int yb = ty - 2 < 1 ? 0 : ty - 2, ye = ty + 3 >= H ? H : ty + 3;
            const int xb = tx - 2 < 1 ? 0 : tx - 2, xe = tx + 3 >= W ? W : tx + 3;
            for (int yy = yb; yy < ye; ++yy)
                for (int xx = xb; xx < xe; ++xx) adjacency(w, xx, yy, side, &fl);
        }
    }
    const bool near = fl != 0;                                        // .c:53-55
    bool any = false;
    bit = 1;
    for (int ry = 0; ry < 4; ++ry) {                                  // .c:56-75
        for (int rx = 0; rx < 4; ++rx, bit <<= 1) {
            if ((mask & bit) == 0) continue;
            const int tx = static_cast<int>(x) + rx, ty = static_cast<int>(y) + ry;
            if (!(tx < W) || !(ty < H)) continue;
            const uint32_t f = oflags_at(w, tx, ty);
            if ((f & 0x800u) == 0 && (f & 0x8000u) != 0 && near && 0 < ty) any = true;
        }
    }
    return any;
}

// 0x423500 NoFriendlyUnits
bool no_friendly_units(const GameWorld& w, const GameData& gd, uint8_t side, int type, uint32_t x, uint32_t y) {
    if (type < 0 || type >= static_cast<int>(gd.buildings.size())) return true;
    const uint32_t mask = gd.buildings[static_cast<size_t>(type)].impassable_mask;
    x &= 0xffu;
    y &= 0xffu;
    bool ok = true;
    uint32_t bit = 1;
    for (int ry = 0; ry < 4; ++ry) {
        for (int rx = 0; rx < 4; ++rx, bit <<= 1) {
            if ((mask & bit) == 0) continue;
            const int tx = static_cast<int>(x) + rx, ty = static_cast<int>(y) + ry;
            if (!(tx < w.mission.width) || !(ty < w.mission.height)) continue;
            const uint32_t f = oflags_at(w, tx, ty);
            if ((f & 0x8000u) != 0 && (f & 0x3f8u) != 0 && (f & 7u) == side) ok = false;
        }
    }
    return ok;
}

}  // namespace

uint32_t orig_421000_can_place_building(const GameWorld& w, const GameData& gd, uint8_t side, int type, int px, int py) {
    if (type < 0 || type >= static_cast<int>(gd.buildings.size())) return 0;
    const uint32_t mask = gd.buildings[static_cast<size_t>(type)].foundation_mask;   // +0x50 (0x6dc590)
    const int W = w.mission.width, H = w.mission.height;
    const int x = px & 0xff, y = py & 0xff;
    uint8_t fl = 0;
    bool out = false;
    uint32_t free_n = 0;
    uint32_t bit = 1;
    for (int ry = 0; ry < 4; ++ry) {                                  // .c:30-74 (disasm 0x421075-0x421168)
        for (int rx = 0; rx < 4; ++rx, bit <<= 1) {
            if ((bit & mask) == 0) continue;
            const int tx = x + rx, ty = y + ry;
            if (tx < W && 0 < tx && ty < H && 0 < ty) {
                const int yb = ty - 2 < 1 ? 0 : ty - 2, ye = ty + 3 >= H ? H : ty + 3;
                const int xb = tx - 2 < 1 ? 0 : tx - 2, xe = tx + 3 < W ? tx + 3 : W;
                for (int yy = yb; yy < ye; ++yy) {
                    for (int xx = xb; xx < xe; ++xx) {
                        adjacency(w, xx, yy, side, &fl);              // 0x42112c 0x428c30(x, y, side, &fl)
                        if ((oflags_at(w, xx, yy) & 0x10u) == 0) ++free_n;
                    }
                }
            } else {
                out = true;                                           // .c:69
            }
        }
    }
    if ((fl & 1u) == 0 || out) return 0;                              // .c:75-77
    bool ok = true;
    bit = 1;
    for (int ry = 0; ry < 4; ++ry) {                                  // .c:78-105
        for (int rx = 0; rx < 4; ++rx, bit <<= 1) {
            if ((mask & bit) == 0) continue;
            const int tx = x + rx, ty = y + ry;
            if (!(tx < W) || !(ty < H)) continue;
            const bool adj = (fl & 1u) != 0 || (fl & 2u) != 0;
            const uint32_t f = oflags_at(w, tx, ty);
            if ((f & 0x7013f8u) != 0 || (f & 0x8000u) == 0 || ty < 1 || !adj) ok = false;
        }
    }
    return ok ? free_n + 1u : 0u;                                     // .c:106
}

namespace {

// 0x420e90 FindRandomBuildingPosition (2 sim_rand draws per try)
bool find_random_position(GameWorld& w, const GameData& gd, uint8_t side, int type, uint32_t tries, uint8_t* ox,
                          uint8_t* oy) {
    bool any_bldg = false;
    for (const auto& b : w.mission.buildings) {
        if (b.alive && (b.side & 7u) == side) { any_bldg = true; break; }
    }
    if (!any_bldg) return false;                                      // .c:23-25 +0x10 == 0
    const Rect r = base_rect(w, gd, side);
    const int W = w.mission.width, H = w.mission.height;
    int t = static_cast<int>(r.x0) - 4;
    const uint8_t xa = static_cast<uint8_t>(t < 1 ? 0 : t);           // .c:27-28
    t = static_cast<int>(r.y0) - 4;
    const uint8_t ya = static_cast<uint8_t>(t < 1 ? 0 : t);           // .c:29-30
    t = static_cast<int>(r.x1) + 2;
    const uint8_t xb = static_cast<uint8_t>(W - 1 <= t ? W - 1 : t);  // .c:31-35
    uint32_t yb = static_cast<uint32_t>(r.y1) + 2;                    // .c:36-40
    if (static_cast<int>(H - 1) <= static_cast<int>(yb)) yb = static_cast<uint32_t>(H - 1);
    yb &= 0xffu;
    uint32_t best = 0;
    if ((tries & 0xffu) != 0) {
        const uint32_t ys = yb - ya;
        uint32_t n = tries & 0xffu;
        do {                                                          // .c:44-57
            const uint32_t r1 = w.sim_rand();                         // line 0x148b
            const uint32_t xs = static_cast<uint32_t>(xb) - xa;
            const uint8_t cx = static_cast<uint8_t>((xs != 0 ? r1 % xs : 0u) + xa);   // (rand % 0 faults in the original)
            const uint32_t r2 = w.sim_rand();                         // line 0x148c
            const uint8_t cy = static_cast<uint8_t>((ys != 0 ? r2 % ys : 0u) + ya);
            const uint32_t s = orig_421000_can_place_building(w, gd, side, type, cx, cy);
            if (best < s) {
                *ox = cx;
                *oy = cy;
                best = s;
            }
        } while (--n != 0);
    }
    return best != 0;
}

// 0x421b60 FindAlternativePlace
bool find_alternative_place(const GameWorld& w, uint8_t* px, uint8_t* py) {
    bool found = false;
    int y0 = static_cast<int>(*py) - 1;
    y0 = y0 < 1 ? 0 : y0;
    int y1 = static_cast<int>(*py) + 2;
    if (w.mission.height - 1 <= y1) y1 = w.mission.height - 1;
    int x0 = static_cast<int>(*px) - 1;
    x0 = x0 < 1 ? 0 : x0;
    int x1 = static_cast<int>(*px) + 2;
    if (w.mission.width - 1 <= x1) x1 = w.mission.width - 1;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            const uint32_t f = oflags_at(w, x, y);
            if ((f & 0x7013f8u) == 0 && (f & 0x2000u) != 0) {
                *px = static_cast<uint8_t>(x);
                *py = static_cast<uint8_t>(y);
                found = true;
            }
        }
    }
    return found;
}

// 0x421950 FindNewPositonForBuilding (campaign: the initial position of a destroyed building of the type)
bool find_new_position(const GameWorld& w, const GameData& gd, uint8_t side, int type, uint8_t* ox, uint8_t* oy) {
    bool any_bldg = false;
    for (const auto& b : w.mission.buildings) {
        if (b.alive && (b.side & 7u) == side) { any_bldg = true; break; }
    }
    if (!any_bldg) return false;
    const OrigAI& a = A(w, side);
    const uint8_t n = a.u8(off::kInitCount);
    bool found = false;
    uint8_t lx = 0, ly = 0;   // local_8 / local_4: kept between the two loops (.c:37-38)
    for (uint32_t k = 0; k < n; ++k) {                                // .c:22-37
        const size_t r = off::kInitBldgs + k * off::kInitStride;
        if (a.u8(r + off::kIBAlive) == 0 && a.u8(r + off::kIBType) == static_cast<uint8_t>(type)) {
            lx = a.u8(r + off::kIBX);
            ly = a.u8(r + off::kIBY);
            if (orig_421000_can_place_building(w, gd, side, type, lx, ly) != 0) {
                found = true;
                *ox = lx;
                *oy = ly;
            }
        }
    }
    if (found) return true;
    bool r2 = false;
    for (uint32_t k = 0; k < n; ++k) {                                // .c:41-56
        const size_t r = off::kInitBldgs + k * off::kInitStride;
        if (a.u8(r + off::kIBAlive) == 0 && a.u8(r + off::kIBType) == static_cast<uint8_t>(type)) {
            find_alternative_place(w, &lx, &ly);
            if (orig_421000_can_place_building(w, gd, side, type, lx, ly) != 0) {
                r2 = true;
                *ox = lx;
                *oy = ly;
            }
        }
    }
    return r2;
}

// 0x4218e0 NeedBuilding
bool need_building(const OrigAI& a, const GameData& gd, int grp) {
    const uint8_t n = a.u8(off::kInitCount);
    for (uint32_t k = 0; k < n; ++k) {
        const size_t r = off::kInitBldgs + k * off::kInitStride;
        const uint8_t t = a.u8(r + off::kIBType);
        if (a.u8(r + off::kIBAlive) == 0 && t < gd.buildings.size() && gd.buildings[t].building_group == static_cast<uint8_t>(grp)) {
            return true;
        }
    }
    return false;
}

// 0x420d50 GetBestBuildingToBuild: a building group, 0xff = none
uint8_t best_building_group(const GameWorld& w, const GameData& gd, uint8_t side, const std::vector<int>& icons) {
    const OrigAI& a = A(w, side);
    uint8_t res = 0xff;
    uint32_t best = kF100000;
    const uint32_t f = funds(w.economy[side]);
    for (size_t i = 0; i < icons.size(); ++i) {                       // disasm 0x420da9-0x420e78
        const int bt_i = icons[i];
        if (bt_i < 0 || bt_i >= static_cast<int>(gd.buildings.size())) continue;
        const uint8_t grp = gd.buildings[static_cast<size_t>(bt_i)].building_group;
        const uint32_t cnt = group_count(w, gd, side, grp);
        // fild dword (cnt + 1); fdiv float [+0x16cc + grp * 4]; fstp float
        const uint32_t sc = x_to_f32(x_div(x_i64(static_cast<int32_t>(cnt + 1)), x_f32(a.u32(off::kBldgRatio + 4u * grp))));
        if (!(a.u32(off::kStash + 5 * 4) < f || a.u8(off::kBldgOverride) != 0)) continue;   // 0x420de9 ja / +9
        if (!x_c0(x_f32(sc), x_f32(best))) continue;                  // 0x420e03 fcomp; test ah,1
        if (!(cnt < a.u32(off::kMaxBldgs + 4u * grp))) continue;      // 0x420e12 jae
        const int mv = my_building(w, gd, side, grp);
        if (mv < 0 || mv >= static_cast<int>(gd.buildings.size()) || gd.buildings[static_cast<size_t>(mv)].behavior == 0x0f) continue;
        if (a.u8(off::kPractice) == 0 && !need_building(a, gd, grp)) continue;   // 0x420e3e-0x420e4f
        res = grp;
        best = sc;
    }
    return res;
}

// 0x41ef30 place the ready building / the concrete squares
void place_ready(GameWorld& w, const GameData& gd, uint8_t side, const std::vector<int>& icons) {
    OrigAI& a = A(w, side);
    auto& ec = w.economy[side];
    const int conc = icons.empty() ? -1 : (icons[0] & 0xff);          // .c:28 +0x260bc
    const int bx = a.u8(off::kBuildX), by = a.u8(off::kBuildY);
    if (a.u8(off::kConcMask) == 0) {                                  // .c:30-62 the building itself
        const int type = a.u8(off::kBuildType);
        if (orig_421000_can_place_building(w, gd, side, type, bx, by) != 0) {
            if (ec.bldg_queue.building_type == type && ec.bldg_place_pending == 0) {   // .c:34-38
                send(w, origorders::pack_459fd0_place(side, type, bx, by));
                ec.bldg_place_pending = 1;
            }
            a.set_u8(off::kBuilding, 0);                              // .c:39-45
            send_param(w, side, OrderType::BuildBldgCancel, ec.bldg_queue.building_type & 0xff);   // 0x459f80 (byte)
            a.set_u8(off::kConcMask, 0);
            a.set_u8(off::kConcDone, 0);
            a.set_u8(off::kPlaceRetry, 0);
            return;
        }
        const uint32_t n = a.u32(off::kPlaceTries) + 1u;              // .c:46-50
        a.set_u32(off::kPlaceTries, n);
        if (n < 0x33u) return;
        uint8_t nx = 0, ny = 0;
        if (find_random_position(w, gd, side, type, 8, &nx, &ny)) {   // .c:51-56
            a.set_u8(off::kBuildX, nx);
            a.set_u8(off::kBuildY, ny);
        }
        return;
    }
    // .c:58-160 the concrete squares TL (1), TR (2), BL (4), BR (8)
    auto try_quad = [&](int qx, int qy) -> bool {
        if (!(can_place_concrete(w, gd, side, conc, qx, qy) || concrete_already(w, qx, qy))) return false;
        if (!no_friendly_units(w, gd, side, conc, qx, qy)) return false;
        if (!concrete_already(w, qx, qy) && ec.bldg_place_pending == 0) {
            send(w, origorders::pack_459fd0_place(side, conc, qx, qy));
            ec.bldg_place_pending = 1;
        }
        return true;
    };
    const uint8_t m = a.u8(off::kConcMask);
    bool set_done = false;
    if ((m & 1u) != 0 && try_quad(bx, by)) {
        a.set_u8(off::kConcMask, static_cast<uint8_t>(m & 0xfeu));
        set_done = true;
    } else if ((m & 2u) != 0 && try_quad(bx + 2, by)) {
        a.set_u8(off::kConcMask, static_cast<uint8_t>(m & 0xfdu));
        set_done = true;
    } else if ((m & 4u) != 0 && try_quad(bx, by + 2)) {
        a.set_u8(off::kConcMask, static_cast<uint8_t>(m & 0xfbu));
        set_done = true;
    } else if ((m & 8u) == 0) {
        set_done = true;                                              // LAB_0041f377 without a mask change
    } else if (try_quad(bx + 2, by + 2)) {
        a.set_u8(off::kConcMask, static_cast<uint8_t>(m & 0xf7u));
        set_done = true;
    }
    if (set_done) a.set_u8(off::kConcDone, 1);                        // .c:121 +0x1f = 1
    if (ec.bldg_place_pending != 0) return;                           // .c:123-125
    const uint8_t m2 = a.u8(off::kConcMask);                          // .c:126-158
    uint8_t nm = m2;
    if ((m2 & 1u) != 0 && !can_place_concrete(w, gd, side, conc, bx, by)) nm = static_cast<uint8_t>(m2 & 0xfeu);
    else if ((m2 & 2u) != 0 && !can_place_concrete(w, gd, side, conc, bx + 2, by)) nm = static_cast<uint8_t>(m2 & 0xfdu);
    else if ((m2 & 4u) != 0 && !can_place_concrete(w, gd, side, conc, bx, by + 2)) nm = static_cast<uint8_t>(m2 & 0xfbu);
    else if ((m2 & 8u) == 0) {
        send_param(w, side, OrderType::BuildBldgCancel, conc);        // LAB_0041f45c 0x459f80(side, conc)
        return;
    } else {
        if (can_place_concrete(w, gd, side, conc, bx + 2, by + 2)) return;
        nm = static_cast<uint8_t>(m2 & 0xf7u);
    }
    a.set_u8(off::kConcMask, nm);
    if (nm != 0) return;
    send_param(w, side, OrderType::BuildBldgCancel, conc);
}

// 0x41f5c0: nothing queued for more than (latency * 10) checks -> give up the plan
bool give_up_if_idle(GameWorld& w, uint8_t side) {
    OrigAI& a = A(w, side);
    const auto& ec = w.economy[side];
    if (ec.bldg_queue.building_type == -1) {
        const uint32_t c = a.u32(off::kBldgIdle) + 1u;
        a.set_u32(off::kBldgIdle, c);
        uint32_t lat = origorders::kSpOrderLatency;                   // DAT_004e3ae8
        if (lat < 2) lat = 1;
        if (lat * 10u < c) {
            a.set_u8(off::kBuilding, 0);
            send_param(w, side, OrderType::BuildBldgCancel, ec.bldg_queue.building_type & 0xff);   // 0x459f80(side, +0x2651c)
            a.set_u8(off::kConcMask, 0);
            a.set_u32(off::kBldgIdle, 0);
            return true;
        }
    } else {
        a.set_u32(off::kBldgIdle, 0);
    }
    return false;
}

}  // namespace

static void orig_41ebc0_rebuild(GameWorld& w, const GameData& gd, uint8_t side) {
    OrigAI& a = A(w, side);
    if (((w.tick + side) & 0x0fu) != 0) return;                       // .c:20
    const std::vector<int> icons = w.side_buildable_buildings(side, gd);
    if (icons.empty()) return;                                        // .c:24 +0x260b4
    auto& ec = w.economy[side];
    const int conc = icons[0] & 0xff;                                 // .c:25 +0x260bc
    const uint32_t f = funds(ec);
    if (a.u32(off::kStash + 5 * 4) < f) a.set_u8(off::kBldgOverride, 0);   // .c:27-29
    if (a.u8(off::kBuilding) == 0) {                                  // .c:30-82
        a.set_u8(off::kConcDone, 0);
        const uint8_t grp = best_building_group(w, gd, side, icons);
        if (grp == 0xff) return;
        const int type = my_building(w, gd, side, grp);
        if (type < 0 || type >= static_cast<int>(gd.buildings.size())) return;
        uint8_t x = 0, y = 0;
        const bool ok = (a.u8(off::kPractice) == 0) ? find_new_position(w, gd, side, type, &x, &y)
                                                    : find_random_position(w, gd, side, type, 8, &x, &y);
        if (!ok || ec.bldg_queue.building_type != -1) return;         // .c:41 +0x2651c == -1
        a.set_u8(off::kBuildX, x);
        a.set_u8(off::kBuildY, y);
        a.set_u8(off::kBuildType, static_cast<uint8_t>(type));
        a.set_u8(off::kBuilding, 1);
        a.set_u32(off::kPlaceTries, 0);
        send_param(w, side, OrderType::BuildBldgPick, conc);          // .c:50 0x459f30(side, concrete)
        a.set_u8(off::kConcMask, 1);
        a.set_u32(off::kKickX0, x);
        a.set_u32(off::kKickX1, static_cast<uint32_t>(x) + 2u);
        a.set_u32(off::kKickY0, y);
        a.set_u32(off::kKickY1, static_cast<uint32_t>(y) + 2u);
        const auto& bt = gd.buildings[static_cast<size_t>(type)];
        if (0x40 < bt.width_px) {                                     // .c:59-64 +0x87
            a.set_u8(off::kConcMask, static_cast<uint8_t>(a.u8(off::kConcMask) | 2u));
            a.set_u32(off::kKickX1, a.u32(off::kKickX1) + 2u);
        }
        if (0x40 < bt.height_px) {                                    // .c:65-80 +0x86
            a.set_u8(off::kConcMask, static_cast<uint8_t>(a.u8(off::kConcMask) | 4u));
            a.set_u32(off::kKickY1, a.u32(off::kKickY1) + 2u);
            if (0x40 < bt.width_px) a.set_u8(off::kConcMask, static_cast<uint8_t>(a.u8(off::kConcMask) | 8u));
        }
        return;
    }
    orig_423100_kick(w, gd, side, static_cast<uint8_t>(a.u32(off::kKickX0)), static_cast<uint8_t>(a.u32(off::kKickY0)),
                     static_cast<uint8_t>(a.u32(off::kKickX1)), static_cast<uint8_t>(a.u32(off::kKickY1)), -1);   // .c:85-86
    if (give_up_if_idle(w, side)) return;                             // .c:90 0x41f5c0
    if (ec.bldg_queue.building_type != -1 && static_cast<uint16_t>(ec.bldg_queue.progress) == 0x5a00 &&
        ec.bldg_place_pending == 0) {                                 // .c:91-94 0x8fc9a0
        const uint8_t m = a.u8(off::kConcMask);
        const int want = (m == 0) ? a.u8(off::kBuildType) : conc;
        if (ec.bldg_queue.building_type != want) {
            send_param(w, side, OrderType::BuildBldgCancel, ec.bldg_queue.building_type & 0xff);   // 0x459f80 (byte)
            send_param(w, side, OrderType::BuildBldgPick, want);
        } else {
            place_ready(w, gd, side, icons);                          // 0x41ef30
        }
    }
    if (a.u8(off::kConcDone) != 0 && ec.bldg_queue.building_type == -1) {   // .c:95-98 0x41f560
        send_param(w, side, OrderType::BuildBldgPick, a.u8(off::kConcMask) == 0 ? a.u8(off::kBuildType) : conc);
        a.set_u8(off::kConcDone, 0);
    }
}

// =============================================================================================
// UpgradeBuildings 0x421c40 -> 0x8fc800 -> 0x421c5f
// =============================================================================================
namespace {
// 0x4431d0 CanUpgrade(side, group)
bool can_upgrade(const GameWorld& w, const GameData& gd, uint8_t side, int grp) {
    if (grp < 0) return false;
    if (group_count(w, gd, side, grp) == 0) return false;
    const uint32_t lvl = (grp < 24) ? w.economy[side].group_upgrade_level[static_cast<size_t>(grp)] : 0u;   // +0x24544
    if (lvl >= 3) return false;
    const int t = my_building(w, gd, side, grp);
    if (t < 0 || t >= static_cast<int>(gd.buildings.size())) return false;
    return gd.buildings[static_cast<size_t>(t)].tech_levels[1 + lvl] <= w.mission.side_tech[side];   // 0x6dc551 + lvl
}
// CSide +0x262c8: the upgrade list built by 0x46e7a0.c:97-123 (templates with +0x11 != 0xff, one per group)
std::vector<int> upgrade_list(const GameWorld& w, const GameData& gd, uint8_t side) {
    std::vector<int> l;
    std::array<bool, 256> seen{};
    for (size_t i = 0; i < gd.buildings.size() && i < 100; ++i) {
        const auto& bt = gd.buildings[i];
        if (bt.tech_levels[1] == 0xff || seen[bt.building_group]) continue;
        if (l.size() >= 8) break;   // "Invalid data for upgrade"
        l.push_back(my_building(w, gd, side, bt.building_group));
        seen[bt.building_group] = true;
    }
    return l;
}
}  // namespace

static void orig_421c40_upgrade(GameWorld& w, const GameData& gd, uint8_t side) {
    const auto& ec = w.economy[side];
    if (funds(ec) < 100u) return;                                     // 0x8fc800
    if ((w.tick & 0x3fu) != 0 || ec.upgrading_group != -1) return;    // 0x421c5f.c:11-13 +0x265f8 == -1
    for (int t : upgrade_list(w, gd, side)) {                         // .c:16-27
        if (t < 0 || t >= static_cast<int>(gd.buildings.size())) continue;
        const uint8_t grp = gd.buildings[static_cast<size_t>(t)].building_group;
        if (can_upgrade(w, gd, side, grp)) {
            // 0x45a350(side, group). [bridge] our UpgradePick node carries a type of the group (orig_457350)
            send_param(w, side, OrderType::UpgradePick, t);
            return;
        }
    }
}

// =============================================================================================
// BuyUnitsFromStarport 0x421cf0 / ShouldIBuyUnit 0x421e50
// =============================================================================================
static bool orig_421e50_should_buy(GameWorld& w, const GameData& gd, uint8_t side, uint8_t t) {
    const OrigAI& a = A(w, side);
    const auto& ec = w.economy[side];
    const uint32_t cost = static_cast<uint32_t>(w.sim_unit_cost(t, side, gd));   // 0x442bb0
    uint32_t mult = a.u32(off::kBuyMult);                             // disasm 0x421e95
    if (w.side_buildable_units(side, gd).size() < 4) mult = kF12;     // 0x421e9b +0x261ac < 4
    const uint32_t storage = static_cast<uint32_t>(w.get_storage_capacity(side, gd));
    if (!(static_cast<uint32_t>(ec.spice) < storage - 200u)) mult = kF5;   // 0x421eba jb
    const XF lhs = x_mul(x_u64(cost), x_f32(mult));                   // 0x421ee3 fild qword cost; fmul st2
    if (x_c0(lhs, x_u64(static_cast<uint32_t>(ec.starport_prices[t])))) return false;   // fcompp; test ah,1
    const auto& ut = gd.units[t];
    if (ut.primary_weapon != -1) return true;                         // 0x421efb
    if (ut.behavior == 1 && a.u8(off::kNeedHarv) != 0) return true;   // 0x421f10
    const uint8_t mcv = special(gd, 15);
    if (t == mcv && primary_none(ec, 0) && type_count(w, side, mcv) == 0 && ec.starport_basket[mcv] == 0 &&
        a.u8(off::kPractice) != 0) {                                  // 0x421f2f-0x421f60
        return (w.sim_rand() & 7u) == 5u;                             // 0x421f6c (line 0x1775)
    }
    return false;
}

static void orig_421cf0_starport(GameWorld& w, const GameData& gd, uint8_t side) {
    const OrigAI& a = A(w, side);
    auto& ec = w.economy[side];
    if ((w.tick & 0x7fu) != 0 || primary_none(ec, 7) || ec.frigate_inbound != 0) return;   // .c:19-21 +0x260a6, +0x262a5
    bool bought = false;
    uint8_t n_types = 0;
    for (int k = 0; k < 8; ++k) {                                     // .c:22-49 +0x262a8
        const uint8_t t = static_cast<uint8_t>(ec.starport_icons[static_cast<size_t>(k)]);
        // [GAP] an empty slot (-1) reads unit template 0xff past the 60 templates in the original
        if (t >= gd.units.size() || t >= 60) continue;
        if (!orig_421e50_should_buy(w, gd, side, t) || !(n_types < 6)) continue;
        ++n_types;
        uint8_t n = static_cast<uint8_t>(ec.starport_stock[t]);       // disasm 0x421d96: the low byte of the dword +0x24358
        if (gd.units[t].behavior == special(gd, 15) && n >= 1) n = 1; // 0x421d9d-0x421dac (behaviour vs MCV type)
        const int32_t stash = a.i32(off::kStash + 8 * 4);             // +0x1074
        int32_t price = ec.starport_prices[t];
        if (static_cast<int32_t>(funds(ec) - static_cast<uint32_t>(price)) <= stash) continue;   // 0x421dcb jle (signed)
        do {
            if (n == 0) break;
            if (ec.starport_purchase_lock == 0) send_param(w, side, OrderType::StarportPick, t);   // 0x45a200 (+0x262a4 == 0)
            price = ec.starport_prices[t];
            n = static_cast<uint8_t>(n - 1);
            bought = true;
        } while (static_cast<uint32_t>(stash) < funds(ec) - static_cast<uint32_t>(price));
    }
    if (bought) {                                                     // .c:50-53
        ec.frigate_inbound = 1;                                       // +0x262a5 = 1
        if (ec.starport_purchase_lock == 0) {                         // 0x45a2b0
            ec.starport_purchase_lock = 1;
            send(w, origorders::pack_none(side, static_cast<uint8_t>(OrderType::StarportPurchase)));
        }
    }
}

// =============================================================================================
// CheckAutoBerserk 0x8daac0 (disasm 0x8daac0-0x8dac63)
// =============================================================================================
void orig_8daac0_check_auto_berserk(GameWorld& w, const GameData& gd, uint8_t side) {
    OrigAI& a = A(w, side);
    if ((w.tick & 7u) != side) return;                                // 0x8daacd
    const uint8_t mode = a.u8(off::kAutoBerserk);
    if (!((a.u8(off::kPractice) != 0 && mode == 0) || mode == 2)) return;   // 0x8daae6-0x8daaf9, 0x8dab90
    const uint8_t mcv = special(gd, 15);                              // DAT_006d60e7
    if (a.u8(off::kBerserk) != 0) {                                   // 0x8daba0-0x8dabb6
        if (type_count(w, side, mcv) == 0) return;
        a.set_u8(off::kBerserk, 0);
        return;
    }
    if (w.side_units_built[side] == 0 && w.side_buildings_built[side] == 0) return;   // +0x24780 / +0x24784
    const auto& ec = w.economy[side];
    const bool no_ref = group_count(w, gd, side, special(gd, 7)) == 0;   // bl
    const uint8_t harv = harvester_count(w, gd, side);                // esi
    bool dl = false;
    if (primary_none(ec, 0)) dl = type_count(w, side, mcv) == 0;      // 0x8dac50
    const bool all_none = primary_none(ec, 7) && primary_none(ec, 1) && primary_none(ec, 2) && primary_none(ec, 5) &&
                          primary_none(ec, 9) && primary_none(ec, 10) && primary_none(ec, 8);   // 0x8dab40, 0x8dabc8-0x8dac16
    const bool low = funds(ec) <= 0x18fu;                             // setbe al
    if (all_none) {
        if (no_ref) {                                                 // 0x8dac35: edi = 1 -> 0x8dab65
            if (dl) {
                if (low) a.set_u8(off::kBerserk, 1);
                a.set_u8(off::kBerserk, 1);
            }
        } else if (dl) {
            a.set_u8(off::kBerserk, 1);                               // 0x8dac48 -> 0x8dab77
        }
    } else if (no_ref && dl && low) {
        a.set_u8(off::kBerserk, 1);                                   // 0x8dab63-0x8dab6d (edi = 0)
    }
    if (low && (no_ref || harv == 0)) a.set_u8(off::kBerserk, 1);     // 0x8dab7b-0x8dab89
}

// =============================================================================================
// GetBestUnit 0x41bdb0 (disasm 0x41bdb0-0x41be9c)
// =============================================================================================
int orig_41bdb0_get_best_unit(const GameWorld& w, const GameData& gd, uint8_t ai_side, uint8_t target_side, uint8_t x,
                              uint8_t y) {
    (void)gd;
    const OrigAI& a = A(w, ai_side);
    XF best = x_zero(false);                                          // 0x41bdcb [esp+0xc] = 0.0f, kept in st0
    int res = -1;
    for (size_t i = 0; i < w.mission.units.size(); ++i) {
        const auto& u = w.mission.units[i];
        if ((u.side & 7u) != (target_side & 7u) || !unit_in_list(u)) continue;
        const uint32_t prio = a.u32(off::kUnitPrio + 4u * (u.type < 60 ? u.type : 0));
        if (!x_c0(best, x_f32(prio))) continue;                       // 0x41bdf3 fcom [prio]; test ah,1
        const int32_t dx = static_cast<int32_t>(x) - sq_of(u.x_fp);
        const int32_t dy = static_cast<int32_t>(y) - sq_of(u.y_fp);
        const int32_t d2 = dx * dx + dy * dy;                         // 0x41be51-0x41be5b imul
        const int64_t d = x_ftol(x_sqrt(x_i64(d2)));                  // fild dword; fsqrt; __ftol
        best = x_add(x_mul(x_u64(static_cast<uint32_t>(d)), x_f32(a.u32(off::kUnitDistWt))), x_f32(prio));   // 0x41be78-0x41be84
        res = static_cast<int>(i);
    }
    return res;
}

// =============================================================================================
// Military side (roadmap 8b)
//
// Data model (bridge notes, not original):
//  * unit +0x28 group byte = UnitEntity::group28 (0xff none; ModelAddUnit 0x45593e disasm 0x4559cd).
//  * unit +0x08 bits 0x8 (protection asked, 0x41c070.c:33), 0x10 (saboteur cloak), 0x100000 (engaged,
//    0x41f670) are bits of UnitEntity::uflags; 0x840 / 0x400140 / 0x400144 as in orig_move.
//  * unit +0x26 / +0x0c (target side / object index) are read from and written to target_entity_id; +0x30 /
//    +0x32 (attacker) are last_attacker_side / last_attacker_id. Object indices (+0x8c) are looked up in the
//    side's units and buildings (one pool per side, orig_move 0x46bd40).
//  * building +0x50 / +0x52 (first attacker, 0x8d4a80.c:101-104) = BuildingEntity::atk50 / atk52_id.
//  * order packers take our entity ids: an object index that names no object packs id 0 (ProcessOrder then
//    finds no target, as the original's lookup of a free slot fails its kind check).
// =============================================================================================
namespace {

constexpr uint32_t kF10 = 0x3f800000u;     // 1.0f (0x41fee0 push 0x3f800000)
constexpr uint32_t kFm10 = 0xbf800000u;    // 0x4be3d0 -1.0f (fsub)
constexpr uint32_t kF20 = 0x40000000u;     // 2.0f (0x422270 engineer)
constexpr uint32_t kF025 = 0x3e800000u;    // 0.25f (0x422a80 / 0x422900)
constexpr uint32_t kF1_128 = 0x3c000000u;  // 0x4be3d4 0.0078125f (0x41ce50 disasm 0x41cfc5)

// ---- the CAI array as one flat block --------------------------------------------------------
// The binary addresses group g as in_ECX + g * 0x2c with g a byte. g = 0xff (ActivateAI's splinter into
// "no group", 0x41b250.c:82-84; FindGroupForDelivery with no free group) lands past the 0x1db8-byte
// record in the next side's record (DAT_004f4118 is one array). Past side 7 the binary writes an
// unknown global: reads give 0 and writes are dropped there [GAP].
uint8_t rr8(const GameWorld& w, uint8_t side, size_t o) {
    const size_t s = static_cast<size_t>(side & 7u) + o / OrigAI::kSize;
    return s < 8 ? w.cai[s].m[o % OrigAI::kSize] : uint8_t{0};
}
void rw8(GameWorld& w, uint8_t side, size_t o, uint8_t v) {
    const size_t s = static_cast<size_t>(side & 7u) + o / OrigAI::kSize;
    if (s < 8) w.cai[s].m[o % OrigAI::kSize] = v;
}
uint32_t rr32(const GameWorld& w, uint8_t side, size_t o) {
    return static_cast<uint32_t>(rr8(w, side, o)) | (static_cast<uint32_t>(rr8(w, side, o + 1)) << 8) |
           (static_cast<uint32_t>(rr8(w, side, o + 2)) << 16) | (static_cast<uint32_t>(rr8(w, side, o + 3)) << 24);
}
void rw32(GameWorld& w, uint8_t side, size_t o, uint32_t v) {
    for (size_t k = 0; k < 4; ++k) rw8(w, side, o + k, static_cast<uint8_t>(v >> (8 * k)));
}
uint16_t rr16(const GameWorld& w, uint8_t side, size_t o) {
    return static_cast<uint16_t>(rr8(w, side, o) | (rr8(w, side, o + 1) << 8));
}
void rw16(GameWorld& w, uint8_t side, size_t o, uint16_t v) {
    rw8(w, side, o, static_cast<uint8_t>(v));
    rw8(w, side, o + 1, static_cast<uint8_t>(v >> 8));
}
inline size_t gofs(uint32_t g, size_t f) { return off::kGroups + static_cast<size_t>(g & 0xffu) * off::kGroupStride + f; }
inline uint8_t G8(const GameWorld& w, uint8_t s, uint32_t g, size_t f) { return rr8(w, s, gofs(g, f)); }
inline void SG8(GameWorld& w, uint8_t s, uint32_t g, size_t f, uint8_t v) { rw8(w, s, gofs(g, f), v); }
inline uint16_t G16(const GameWorld& w, uint8_t s, uint32_t g, size_t f) { return rr16(w, s, gofs(g, f)); }
inline void SG16(GameWorld& w, uint8_t s, uint32_t g, size_t f, uint16_t v) { rw16(w, s, gofs(g, f), v); }
inline uint32_t G32(const GameWorld& w, uint8_t s, uint32_t g, size_t f) { return rr32(w, s, gofs(g, f)); }
inline void SG32(GameWorld& w, uint8_t s, uint32_t g, size_t f, uint32_t v) { rw32(w, s, gofs(g, f), v); }
inline uint8_t R8(const GameWorld& w, uint8_t s, size_t o) { return rr8(w, s, o); }
inline uint32_t R32(const GameWorld& w, uint8_t s, size_t o) { return rr32(w, s, o); }

// ---- side lists, templates ------------------------------------------------------------------
inline bool in_list(const UnitEntity& u, uint8_t side) { return (u.side & 7u) == (side & 7u) && unit_in_list(u); }
inline const UnitTemplate* utpl(const GameData& gd, const UnitEntity& u) {
    return u.type < gd.units.size() ? &gd.units[u.type] : nullptr;
}
inline uint8_t ubeh(const GameData& gd, const UnitEntity& u) { const auto* t = utpl(gd, u); return t ? t->behavior : 0; }
inline int usx(const UnitEntity& u) { return sq_of(u.x_fp); }
inline int usy(const UnitEntity& u) { return sq_of(u.y_fp); }
inline uint8_t bbeh(const GameData& gd, const BuildingEntity& b) {
    return b.type < gd.buildings.size() ? gd.buildings[b.type].behavior : 0;
}
inline bool bldg_in_list(const BuildingEntity& b, uint8_t side) { return b.alive && (b.side & 7u) == (side & 7u); }
// +0x08 & 0x400144 (0x4237a0.c:16, 0x420700.c:57)
inline uint32_t flags400144(const UnitEntity& u) { return origmove::orig_flags_400140(u) | (u.uflags & 4u); }
inline uint8_t diplo(const GameWorld& w, uint8_t a, uint8_t b) {
    // DAT_00798830[a * 8 + b]; a side byte of 0xff reads outside the table in the binary (only reached
    // where the result does not matter, see the callers) [GAP: 0 here]
    return (a < 8 && b < 8) ? w.mission.diplomacy[a][b] : uint8_t{0};
}

// ---- objects by (side, +0x8c index) ----------------------------------------------------------
struct OObj {
    int kind = 0;   // +0x90 of the pool slot: 1 unit, 2 building, 0 free
    int i = -1;     // into mission.units / mission.buildings
};
OObj obj_at(const GameWorld& w, uint8_t side, uint32_t idx) {
    OObj r;
    if (side >= 8 || idx >= 1000) return r;   // [GAP] the binary reads past CSide / the 1000-slot pool
    const int ui = origair::unit_by_index(w, side, static_cast<uint16_t>(idx));
    if (ui >= 0) { r.kind = 1; r.i = ui; return r; }
    for (size_t i = 0; i < w.mission.buildings.size(); ++i) {
        const auto& b = w.mission.buildings[i];
        if (b.alive && b.obj_index == idx && b.obj_pool_side == side) { r.kind = 2; r.i = static_cast<int>(i); return r; }
    }
    return r;
}
int obj_entity_id(const GameWorld& w, const OObj& o) {
    if (o.kind == 1) return w.mission.units[static_cast<size_t>(o.i)].id;
    if (o.kind == 2) return w.mission.buildings[static_cast<size_t>(o.i)].id;
    return 0;
}
// unit +0x26 / +0x0c
void unit_target(const GameWorld& w, const UnitEntity& u, uint8_t* ts, uint16_t* ti) {
    *ts = 0xff;
    *ti = 0xffffu;
    const int id = origcombat::combat_target_id(u);
    if (id == 0) return;
    const origcombat::ObjRef r = origcombat::resolve_target(w, id, u.target_is_air);
    if (r.kind == origcombat::kObjUnit || r.kind == origcombat::kObjAir) {
        const auto& t = w.mission.units[static_cast<size_t>(r.index)];
        *ts = t.side & 7u;
        *ti = t.obj_index;
    } else if (r.kind == origcombat::kObjBldg) {
        const auto& t = w.mission.buildings[static_cast<size_t>(r.index)];
        *ts = t.side & 7u;
        *ti = t.obj_index;
    }
}
void set_unit_target(GameWorld& w, UnitEntity& u, uint8_t ts, uint16_t ti) {
    const OObj o = obj_at(w, ts, ti);
    u.target_entity_id = obj_entity_id(w, o);
    u.target_is_air = (o.kind == 1) && origair::is_air(w.mission.units[static_cast<size_t>(o.i)]);
}
// unit +0x30 / +0x32
void unit_attacker(const GameWorld& w, const UnitEntity& u, uint8_t* as, uint16_t* ai) {
    *as = u.last_attacker_side;
    *ai = 0xffffu;
    if (u.last_attacker_id <= 0) return;
    if (const UnitEntity* t = w.find_unit(u.last_attacker_id)) { *ai = t->obj_index; return; }
    if (const BuildingEntity* b = w.find_building(u.last_attacker_id)) *ai = b->obj_index;
}
inline uint32_t d2_unit_xy(const UnitEntity& u, uint32_t x, uint32_t y) {   // 0x421800
    const int32_t dx = usx(u) - static_cast<int32_t>(x & 0xffu), dy = usy(u) - static_cast<int32_t>(y & 0xffu);
    return static_cast<uint32_t>(dx * dx + dy * dy);
}
inline uint32_t d2_units(const UnitEntity& a, const UnitEntity& b) {   // 0x421770
    const int32_t dx = usx(a) - usx(b), dy = usy(a) - usy(b);
    return static_cast<uint32_t>(dx * dx + dy * dy);
}
// 0x49e160(p1, p2) = angle4096_vec(-p1, p2) (original_tables.h)
inline int32_t orig_49e160(int32_t p1, int32_t p2) { return static_cast<int32_t>(angle4096_vec(-p1, p2)); }
inline int32_t trunc16(int32_t v) { return (v + ((v >> 31) & 0xffff)) >> 16; }

// ---- packers --------------------------------------------------------------------------------
void send_attack_unit(GameWorld& w, const GameData& gd, uint8_t side, uint8_t ts, uint32_t ti) {   // 0x4596f0
    const SimOrder o = origorders::pack_4596f0_attack_unit(w, gd, side, obj_entity_id(w, obj_at(w, ts, ti)));
    if (o.unit_count != 0) send(w, o);
}
void send_attack_bldg(GameWorld& w, const GameData& gd, uint8_t side, uint8_t ts, uint32_t ti) {   // 0x459800
    const SimOrder o = origorders::pack_459800_attack_building(w, gd, side, obj_entity_id(w, obj_at(w, ts, ti)));
    if (o.unit_count != 0) send(w, o);
}
void send_guard(GameWorld& w, const GameData& gd, uint8_t side) {   // 0x459980
    const SimOrder o = origorders::pack_459980_guard(w, gd, side);
    if (o.unit_count != 0) send(w, o);
}

// ---- selection ------------------------------------------------------------------------------
// 0x41cd50 SelectUnit(index): +0x19 = 1 unless state 0x11
void select_unit(GameWorld& w, uint8_t side, uint32_t idx) {
    if ((idx & 0xffffu) == 0xffffu) return;
    const OObj o = obj_at(w, side, idx & 0xffffu);
    if (o.kind != 1) return;   // [bridge] the slot's +0x49 of a building is not our selection
    UnitEntity& u = w.mission.units[static_cast<size_t>(o.i)];
    if (u.st != OrigState::Dying) u.selected = true;
}
// 0x41cce0 SelectedGroup(g, with_deviated)
bool selected_group(GameWorld& w, uint8_t side, uint8_t g, bool p2) {
    bool any = false;
    for (auto& u : w.mission.units) {
        if (!in_list(u, side) || u.group28 != g || u.st == OrigState::Nudge) continue;
        if (!p2 && (u.uflags & 0x100000u) != 0) continue;
        if (u.st == OrigState::Dying) continue;
        any = true;
        u.selected = true;
    }
    return any;
}

}  // namespace

// =============================================================================================
// Group strength 0x41cb70 / 0x41c340 and the splinter 0x41ca60
// =============================================================================================
int32_t orig_41cb70_unit_strength(const GameWorld& w, const GameData& gd, uint8_t side, const UnitEntity& u, uint8_t task) {
    if (u.st == OrigState::Dying) return 0;                           // disasm 0x41cb89
    const auto* t = utpl(gd, u);
    if (!t) return 0;
    // disasm 0x41cbc0-0x41cbd5: fild qword (u32 template +0x04); fmul [+0xfbc + task * 4]; __ftol
    const int64_t a = x_ftol(x_mul(x_u64(static_cast<uint32_t>(t->max_hp)), x_f32(R32(w, side, off::kTaskHpWt + 4u * task))));
    // disasm 0x41cbdc-0x41cc00: fild qword (u32 template +0x08 >> 16); fmul [+0xf70 + task * 4]; __ftol
    const int64_t b = x_ftol(x_mul(x_u64(static_cast<uint32_t>(t->speed_fp) >> 16), x_f32(R32(w, side, off::kTaskSpdWt + 4u * task))));
    return static_cast<int32_t>(static_cast<uint32_t>(static_cast<uint64_t>(a)) + static_cast<uint32_t>(static_cast<uint64_t>(b)));
}

int32_t orig_41c340_group_strength(const GameWorld& w, const GameData& gd, uint8_t side, uint8_t grp, uint8_t task) {
    int32_t sum = 0;
    for (const auto& u : w.mission.units) {                           // .c:21-26
        if (in_list(u, side) && u.group28 == grp) sum += orig_41cb70_unit_strength(w, gd, side, u, task);
    }
    return sum;
}

bool orig_41ca60_splinter(GameWorld& w, const GameData& gd, uint8_t side, uint8_t from, uint8_t to, int32_t target) {
    side &= 7u;
    const uint32_t pct = R8(w, side, off::kSplinterPct);              // disasm 0x41ca7b byte [+0xf6f]
    const uint32_t r = w.sim_rand();                                  // 0x41ca8d (line 0x645)
    const uint32_t d = (pct * 2u) != 0 ? r % (pct * 2u) : 0u;         // div ecx (2 pct == 0 would trap)
    // disasm 0x41caa0-0x41cac6: esi = pct - d; fild qword {esi, 0} (zero-extended); fmul 0.01f; fsub -1.0f;
    // fimul dword target; __ftol (low 32 bits compared unsigned, jae 0x41cb38)
    const XF k = x_add(x_mul(x_u64(pct - d), x_f32(kF001)), x_f32(kFm10 ^ 0x80000000u));
    const uint32_t limit = static_cast<uint32_t>(static_cast<uint64_t>(x_ftol(x_mul(k, x_i64(target)))));
    uint32_t sum = 0;
    const uint8_t task = G8(w, side, to, off::kGTask);                // 0x41cb24 [edi + to * 0x2c + 0x48]
    for (auto& u : w.mission.units) {                                 // disasm 0x41cae1-0x41cb36
        if (!(sum < limit)) break;
        if (!in_list(u, side) || u.group28 != from || u.st == OrigState::Nudge) continue;
        const uint8_t beh = ubeh(gd, u);
        if (beh == 2 || beh == 1) continue;
        u.group28 = to;
        sum += static_cast<uint32_t>(orig_41cb70_unit_strength(w, gd, side, u, task));
    }
    SG32(w, side, to, off::kGStr, sum);                               // .c:41-45
    SG32(w, side, to, off::kGStr0, sum);
    SG32(w, side, to, off::kGAge, 0);
    SG8(w, side, to, off::kGActive, 1);
    SG8(w, side, to, off::kGSub, 0);
    return G32(w, side, to, off::kGStr) != 0;
}

namespace {

// 0x41e5d0 GetPercentage(g, pct)
int32_t get_percentage(const GameWorld& w, uint8_t side, uint8_t g, uint8_t pct) {
    if (R8(w, side, off::kUseFixedStr) == 0) return static_cast<int32_t>(G32(w, side, g, off::kGStr)) * pct / 100;   // imul; signed /100
    return static_cast<int32_t>(R32(w, side, off::kFixedStr) * pct / 100u);   // disasm 0x41e5fb-0x41e607 unsigned /100
}

// 0x420a70 GetAveragePositionOfGroup
void avg_pos(const GameWorld& w, uint8_t side, uint8_t g, uint8_t* ox, uint8_t* oy) {
    uint32_t n = 0, sx = 0, sy = 0;
    for (const auto& u : w.mission.units) {
        if (!in_list(u, side) || u.group28 != g) continue;
        sx += static_cast<uint32_t>(usx(u));
        sy += static_cast<uint32_t>(usy(u));
        ++n;
    }
    if (n != 0) { sx /= n; sy /= n; }
    *ox = static_cast<uint8_t>(sx);
    *oy = static_cast<uint8_t>(sy);
}

// 0x4237a0: drop a group target that is a unit going away (0x400144), a worm or dying
void check_target(GameWorld& w, const GameData& gd, uint8_t side, uint8_t g) {
    const uint16_t t = G16(w, side, g, off::kGTarget);
    if (t == 0xffffu) return;
    const OObj o = obj_at(w, G8(w, side, g, off::kGTSide), t);
    if (o.kind != 1) return;
    const UnitEntity& u = w.mission.units[static_cast<size_t>(o.i)];
    if (flags400144(u) != 0 || ubeh(gd, u) == 5 || u.st == OrigState::Dying) SG16(w, side, g, off::kGTarget, 0xffffu);
}

uint8_t ffg(const GameWorld& w, uint8_t side) { return first_free_group(w.cai[side & 7u]); }   // 0x41c3a0

// 0x4206c0 NumberOfGroupsDoingTask
uint8_t groups_doing(const GameWorld& w, uint8_t side, uint8_t task) {
    uint8_t n = 0;
    for (uint32_t g = 0; g < 0x20; ++g) {
        if (G8(w, side, g, off::kGActive) != 0 && G8(w, side, g, off::kGTask) == task) ++n;
    }
    return n;
}

// 0x422230 GetDefendGroupId(area): the last active task 0xf group of the area
uint8_t defend_group_of(const GameWorld& w, uint8_t side, uint8_t area) {
    uint8_t r = 0xff;
    for (uint32_t g = 0; g < 0x20; ++g) {
        if (G8(w, side, g, off::kGActive) != 0 && G8(w, side, g, off::kGTask) == 0x0f && G8(w, side, g, off::kGArea) == area)
            r = static_cast<uint8_t>(g);
    }
    return r;
}

// 0x421710 MergeGroups(from, to)
void merge_groups(GameWorld& w, uint8_t side, uint8_t from, uint8_t to) {
    for (auto& u : w.mission.units) {
        if (in_list(u, side) && u.group28 == from) u.group28 = to;
    }
    SG8(w, side, from, off::kGActive, 0);
}

// 0x41e220 GroupStable: every member has +0x2c >= 10
bool group_stable(const GameWorld& w, uint8_t side, uint8_t g) {
    bool r = true;
    for (const auto& u : w.mission.units) {
        if (in_list(u, side) && u.group28 == g && u.stationary_ticks < 10) r = false;
    }
    return r;
}
// 0x41e2c0 UnitRecentlyInAction
bool unit_recent_action(const GameData& gd, const UnitEntity& u) {
    if (u.st == OrigState::Dying) return false;
    const auto* t = utpl(gd, u);
    const uint8_t rof = t ? t->rate_of_fire : 0;                      // template +0x0e
    return u.ticks_since_attacked < 0xc || u.fired_ago < static_cast<uint8_t>((rof >> 4) * 3u);
}
// 0x41e310 UnitRecentlyHit
bool unit_recent_hit(const UnitEntity& u) { return u.st != OrigState::Dying && u.ticks_since_attacked < 0xc; }
// 0x41e270 RecentlyInAction(g)
bool group_recent_action(const GameWorld& w, const GameData& gd, uint8_t side, uint8_t g) {
    bool r = false;
    for (const auto& u : w.mission.units) {
        if (in_list(u, side) && u.group28 == g && unit_recent_action(gd, u)) r = true;
    }
    return r;
}
// 0x41fc30 GroupExists
bool group_exists(const GameWorld& w, uint8_t side, uint8_t g) {
    for (const auto& u : w.mission.units) {
        if (in_list(u, side) && u.group28 == g) return true;
    }
    return false;
}
// 0x41e4e0 GroupNearTarget(g, r)
bool group_near_target(const GameWorld& w, uint8_t side, uint8_t g, uint32_t r) {
    if (group_stable(w, side, g)) return true;
    const uint8_t wx = G8(w, side, g, off::kGWpX), wy = G8(w, side, g, off::kGWpY);
    for (const auto& u : w.mission.units) {
        if (in_list(u, side) && u.group28 == g && r * r < d2_unit_xy(u, wx, wy)) return false;
    }
    return true;
}
// 0x41e860 GroupAtFullHealth
bool group_full_health(const GameWorld& w, const GameData& gd, uint8_t side, uint8_t g) {
    bool r = true;
    for (const auto& u : w.mission.units) {
        if (!in_list(u, side) || u.group28 != g) continue;
        const auto* t = utpl(gd, u);
        if (!t || u.hp != t->max_hp) r = false;
    }
    return r;
}

// 0x4205f0 GetUnitInBase(probe side): first unit of that side closer than +0xf50 to the base
int unit_in_base(const GameWorld& w, uint8_t side, uint8_t probe) {
    if (diplo(w, side, probe) != 1) return -1;
    const uint32_t bx = R8(w, side, off::kBaseX), by = R8(w, side, off::kBaseY), r2 = R32(w, side, off::kGuardR2);
    for (size_t i = 0; i < w.mission.units.size(); ++i) {
        const auto& u = w.mission.units[i];
        if (in_list(u, probe) && d2_unit_xy(u, bx, by) < r2) return static_cast<int>(i);
    }
    return -1;
}

// 0x41e180 GetBestBasePosition (+0x24 / +0x28 cache)
void best_base_position(GameWorld& w, const GameData& gd, uint8_t side, uint8_t* x, uint8_t* y) {
    base_position(w, gd, side, x, y);                                 // .c:13 0x46e3f0
    bool store = true;
    if (*x == 0 && *y == 0) {
        if (R32(w, side, off::kBaseCacheX) != 0xffffffffu) {          // .c:15-19
            *x = R8(w, side, off::kBaseCacheX);
            *y = R8(w, side, off::kBaseCacheY);
            store = false;
        }
    } else if (R32(w, side, off::kBaseCacheX) != 0xffffffffu) {
        store = false;                                                // .c:21
    }
    if (store) {                                                      // .c:22-23
        rw32(w, side, off::kBaseCacheX, *x);
        rw32(w, side, off::kBaseCacheY, *y);
    }
    if (w.mission.width - 1 <= static_cast<int>(*x)) *x = static_cast<uint8_t>(w.mission.width - 1);   // .c:25-30
    if (w.mission.height - 1 <= static_cast<int>(*y)) *y = static_cast<uint8_t>(w.mission.height - 1);
}

// 0x41e3c0 SendGroupToPoint(x, y, g)
void send_group_to_point(GameWorld& w, uint8_t side, uint8_t x, uint8_t y, uint8_t g) {
    clear_units(w, side);
    selected_group(w, side, g, true);
    SG8(w, side, g, off::kGWpX, x);
    SG8(w, side, g, off::kGWpY, y);
    send_move(w, side, x, y);
}

// 0x41fea0 SetUnitToGuard / 0x41e490 SetGroupToGuard
void set_group_to_guard(GameWorld& w, const GameData& gd, uint8_t side, uint8_t g) {
    for (size_t i = 0; i < w.mission.units.size(); ++i) {
        if (!in_list(w.mission.units[i], side) || w.mission.units[i].group28 != g) continue;
        clear_units(w, side);
        UnitEntity& u = w.mission.units[i];
        if (u.st != OrigState::Dying) {
            u.selected = true;
            send_guard(w, gd, side);
        }
    }
}

// 0x420700 GetNearestHostileThing(g, &x, &y, &target, &side)
bool nearest_hostile(const GameWorld& w, const GameData& gd, uint8_t side, uint8_t* x, uint8_t* y, uint16_t* tidx,
                     uint8_t* tside) {
    uint32_t best = 0xffffffu;
    bool found = false;
    uint8_t lx = 0, ly = 0;
    for (uint8_t s = 0; s < 8; ++s) {
        if (diplo(w, side, s) != 1) continue;
        for (const auto& b : w.mission.buildings) {                   // .c:31-48 buildings first
            if (!bldg_in_list(b, s) || b.type >= gd.buildings.size() || b.bst == 0x11) continue;
            const auto& bt = gd.buildings[b.type];
            if (bt.behavior == 0x0e || bt.building_group == special(gd, 9)) continue;   // DAT_006d60e1
            const int32_t dx = static_cast<int32_t>(*x) - bsq_x(b), dy = static_cast<int32_t>(*y) - bsq_y_raw(gd, b);
            const uint32_t d = static_cast<uint32_t>(dx * dx + dy * dy);
            if (!(d < best)) continue;
            *tidx = b.obj_index;                                      // .c:41-46 (not "found": only units are)
            *tside = s;
            lx = static_cast<uint8_t>(bsq_x(b));
            ly = static_cast<uint8_t>(bsq_y_raw(gd, b));
            best = d;
        }
        for (const auto& u : w.mission.units) {                       // .c:50-72
            if (!in_list(u, s) || u.st == OrigState::Dying || ubeh(gd, u) == 5 || flags400144(u) != 0) continue;
            const uint32_t d = d2_unit_xy(u, *x, *y);
            if (!(d < best)) continue;
            found = true;
            *tidx = u.obj_index;
            lx = static_cast<uint8_t>(usx(u));
            *tside = s;
            ly = static_cast<uint8_t>(usy(u));
            best = d;
        }
    }
    if (!found) return false;
    *x = lx;
    *y = ly;
    return true;
}

void commence(GameWorld& w, const GameData& gd, uint8_t side, uint8_t g);
// 0x41bbb0 GetBestBuilding (defined below): index into mission.buildings, -1 none
int get_best_building(GameWorld& w, const GameData& gd, uint8_t side, uint8_t tside, uint8_t x, uint8_t y, uint32_t scale);

// 0x41e340 ReturnToBase
void return_to_base(GameWorld& w, const GameData& gd, uint8_t side, uint8_t g) {
    uint8_t x = 0, y = 0;
    best_base_position(w, gd, side, &x, &y);
    SG8(w, side, g, off::kGWpX, x);
    SG8(w, side, g, off::kGWpY, y);
    SG8(w, side, g, off::kGTask, 10);
    SG8(w, side, g, off::kGSub, 1);
    SG16(w, side, g, off::kGTarget, 0xffffu);
    clear_units(w, side);
    selected_group(w, side, g, false);
    commence(w, gd, side, g);
}

// 0x41fc80 CommenceOperation
void commence(GameWorld& w, const GameData& gd, uint8_t side, uint8_t g) {
    switch (G8(w, side, g, off::kGTask)) {
        case 5:
        case 0x10:
        case 0x12: {                                                  // .c:20-35
            const uint8_t sub = G8(w, side, g, off::kGSub);
            if (6 < sub && sub < 9) {
                send_move(w, side, G8(w, side, g, off::kGWpX), G8(w, side, g, off::kGWpY));
                return;
            }
            if (G16(w, side, g, off::kGTarget) != 0xffffu) {
                send_attack_bldg(w, gd, side, G8(w, side, g, off::kGTSide), G16(w, side, g, off::kGTarget));
            }
            return;
        }
        case 6:                                                       // .c:37-43
            check_target(w, gd, side, g);
            if (G16(w, side, g, off::kGTarget) != 0xffffu) {
                send_attack_unit(w, gd, side, G8(w, side, g, off::kGTSide), G16(w, side, g, off::kGTarget));
            }
            return;
        case 10: {                                                    // .c:44-48
            uint8_t x = 0, y = 0;
            best_base_position(w, gd, side, &x, &y);
            SG8(w, side, g, off::kGWpX, x);
            SG8(w, side, g, off::kGWpY, y);
            send_group_to_point(w, side, x, y, g);
            return;
        }
        case 0xe: {                                                   // .c:49-73
            check_target(w, gd, side, g);
            if (G16(w, side, g, off::kGTarget) == 0xffffu) {
                uint8_t x = 0, y = 0;
                avg_pos(w, side, g, &x, &y);
                SG8(w, side, g, off::kGWpX, x);
                SG8(w, side, g, off::kGWpY, y);
                uint16_t ti = G16(w, side, g, off::kGTarget);
                uint8_t ts = G8(w, side, g, off::kGTSide);
                nearest_hostile(w, gd, side, &x, &y, &ti, &ts);       // writes +0x50/+0x51/+0x2e/+0x2c
                SG8(w, side, g, off::kGWpX, x);
                SG8(w, side, g, off::kGWpY, y);
                SG16(w, side, g, off::kGTarget, ti);
                SG8(w, side, g, off::kGTSide, ts);
                if (ti == 0xffffu) return;
            }
            const uint8_t ts = G8(w, side, g, off::kGTSide);
            const uint16_t ti = G16(w, side, g, off::kGTarget);
            const OObj o = obj_at(w, ts, ti);
            if (o.kind == 1) { send_attack_unit(w, gd, side, ts, ti); return; }
            if (o.kind == 2) { send_attack_bldg(w, gd, side, ts, ti); return; }
            SG16(w, side, g, off::kGTarget, 0xffffu);
            return;
        }
        default:
            return;
    }
}

// 0x420480 FindGroupForDelivery(record)
uint8_t find_group_for_delivery(GameWorld& w, uint8_t side, uint8_t rec) {
    uint8_t b = 0xff;
    for (uint32_t g = 1; g < 0x20; ++g) {                             // .c:18-27
        const uint8_t act = G8(w, side, g, off::kGActive);
        if (act == 0 && b == 0xff) b = static_cast<uint8_t>(g);
        if (act == 1 && G8(w, side, g, off::kGTask) == 0x0d && G8(w, side, g, off::kGSub) == rec) b = static_cast<uint8_t>(g);
    }
    // .c:28-35 in_ECX + (char)b * 0x2c: b = 0xff addresses "group -1" = record bytes +0x00..+0x2b
    const size_t base = (b == 0xff) ? 0u : gofs(b, 0);
    if (rr8(w, side, base + off::kGActive) == 0) {
        rw8(w, side, base + off::kGActive, 1);
        rw8(w, side, base + off::kGSub, rec);
        rw8(w, side, base + off::kGTask, 0x0d);
        rw32(w, side, base + off::kGStr, 100);
        rw16(w, side, base + off::kGTarget, 0xffffu);
    }
    return b;
}

}  // namespace

uint8_t orig_420480_find_group_for_delivery(GameWorld& w, uint8_t side, uint8_t rec) {
    return find_group_for_delivery(w, side & 7u, rec);
}

void orig_497b90_delivery_done(GameWorld& w, uint8_t side, uint8_t rec) {
    side &= 7u;
    if (A(w, side).u8(off::kActive) != 1) return;                     // .c:1309 record +0x01 == 1
    const uint8_t g = find_group_for_delivery(w, side, rec);          // .c:1310-1312 +0x4c |= 1
    SG32(w, side, g, off::kGFlags, G32(w, side, g, off::kGFlags) | 1u);
    const uint8_t g2 = find_group_for_delivery(w, side, rec);         // .c:1318-1320 +0x53 = record +0x36
    const uint8_t dep = rec < w.economy[side].deliveries.size() ? w.economy[side].deliveries[rec].deploy : uint8_t{0};
    SG8(w, side, g2, off::kGDeploy, dep);
}

namespace {

// 0x420c85 DoUnitFacings (through 0x8d75c0: only when +0x108b == 0)
void do_unit_facings(GameWorld& w, const GameData& gd, uint8_t side) {
    if (R8(w, side, off::kNoFacings) != 0) return;                    // 0x8d75c0
    uint8_t bx = 0, by = 0;
    base_position(w, gd, side, &bx, &by);                             // .c:16 0x46e3f0
    if (primary_none(w.economy[side], 0)) return;                     // .c:20 +0x26098 != -1
    for (auto& u : w.mission.units) {                                 // .c:22-31
        if (!in_list(u, side)) continue;
        const int32_t dy = static_cast<int32_t>(static_cast<uint32_t>(u.y_fp) - static_cast<uint32_t>(by) * 0x200000u);
        const int32_t dx = static_cast<int32_t>(static_cast<uint32_t>(bx) * 0x200000u - static_cast<uint32_t>(u.x_fp));
        const int32_t a = orig_49e160(trunc16(dx), trunc16(dy));
        const uint8_t d = static_cast<uint8_t>((a + ((a >> 31) & 0x7f)) >> 7);
        u.facing = d;                                                 // +0x54 / +0x55 / +0x56
        u.turret_facing = d;
        u.idle_turret_goal = d;
    }
}

}  // namespace

// =============================================================================================
// GroupNewUnits 0x41c3e0 (disasm 0x41c3e0-0x41c910)
// =============================================================================================
void orig_41c3e0_group_new_units(GameWorld& w, const GameData& gd, uint8_t side, uint8_t grp, bool force) {
    side &= 7u;
    uint8_t n_inf = 0;      // [esp+0x13] local_11
    uint8_t n_fremen = 0;   // [esp+0x14]
    uint8_t n_sab = 0;      // [esp+0x15]
    uint8_t n_guard = 0;    // [esp+0x16]
    bool delivered = false; // [esp+0x17]
    clear_units(w, side);                                             // 0x41c40b
    const auto berserk = [&]() { return R8(w, side, off::kBerserk); };
    if ((w.tick & 0x1fu) != side && !force) goto tail;                // 0x41c410-0x41c430
    {
        uint8_t cur = ffg(w, side);                                   // 0x41c457 [esp+0x28]
        if (cur == 0) return;                                         // 0x41c464 -> 0x41c909
        uint8_t ebx = cur;                                            // the group used after the loop
        int last = -1;                                                // [esp+0x20] the last unit visited
        for (size_t i = 0; i < w.mission.units.size(); ++i) {
            if (!in_list(w.mission.units[i], side)) continue;
            last = static_cast<int>(i);
            UnitEntity& u = w.mission.units[i];
            const uint8_t bz = berserk();
            if (bz == 0) {                                            // 0x41c50b
                if (u.group28 != 0xff && G8(w, side, u.group28, off::kGActive) == 0) u.group28 = 0xff;
                if (u.group28 != 0xff || (u.uflags & 0x840u) != 0) continue;
                const uint8_t beh = ubeh(gd, u);
                if (beh == 1 || beh == 2 || beh == 6) continue;       // 0x41c555-0x41c56a
                if (beh == 4) { ++n_sab; continue; }                  // 0x41c570
                if (beh == 0x0c) { ++n_fremen; continue; }            // 0x41c57e
                if (u.st == OrigState::Nudge || u.st == 0x14 || u.st == OrigState::MoveAside || u.move_steps != 0) {
                    ++n_inf;                                          // 0x41c58c-0x41c5ae -> 0x41c732
                    continue;
                }
                const uint32_t f = u.uflags;
                if ((f & 0x80u) != 0 || (f & 0x1000u) != 0) {         // 0x41c5b4-0x41c5bf -> 0x41c687
                    cur = ffg(w, side);
                    if (cur == 0) { ebx = cur; continue; }            // 0x41c738
                    ebx = cur;
                    u.group28 = cur;
                    SG8(w, side, cur, off::kGTask, 0x0e);             // 0x41c6b4-0x41c6dd
                    SG32(w, side, cur, off::kGTime, 2);
                    SG32(w, side, cur, off::kGStr, static_cast<uint32_t>(orig_41c340_group_strength(w, gd, side, cur, 0x0e)));
                    SG8(w, side, cur, off::kGActive, 1);
                    SG8(w, side, cur, off::kGSub, 4);
                    SG32(w, side, cur, off::kGAge, 0);
                    SG16(w, side, cur, off::kGTarget, 0xffffu);
                    UnitEntity& v = w.mission.units[i];
                    v.uflags &= 0xffffff7fu;
                    if (ubeh(gd, v) == 7 && (w.sim_rand() & 1u) != 0) {   // 0x41c6f5-0x41c712 (line 0x53c)
                        v.selected = true;                            // +0x19 = 1; 0x45a3f0; +0x19 = 0
                        send_param(w, side, OrderType::UnitDeploy, v.id);
                        w.mission.units[i].selected = false;
                    }
                    continue;
                }
                if ((f & 0x40000u) != 0) {                            // 0x41c5c5-0x41c64d delivered unit
                    u.uflags = f & 0xfffbffffu;
                    const uint8_t rec = static_cast<uint8_t>(u.deviate_timer);   // +0x2e = delivery record
                    const auto& dl = w.economy[side].deliveries;
                    const uint8_t mode = rec < dl.size() ? dl[rec].mode : uint8_t{0};   // CSide +0x26321 + rec * 0x38
                    if (mode == 2) {
                        u.group28 = R8(w, side, off::kReserveGroup);
                    } else {
                        const uint8_t g = find_group_for_delivery(w, side, rec);
                        w.mission.units[i].group28 = g;
                        SG32(w, side, g, off::kGFlags, G32(w, side, g, off::kGFlags) | 4u);
                    }
                    UnitEntity& v = w.mission.units[i];
                    if (ubeh(gd, v) == 1) SG32(w, side, v.group28, off::kGFlags, 0);
                    continue;
                }
                u.group28 = grp;                                      // 0x41c652 [esp+0x18] = the parameter
                if (beh == 2 || beh == 1 || u.st == OrigState::Dying) continue;
                u.selected = true;                                    // 0x41c678
                ++n_guard;
            } else if (bz <= 2) {                                     // 0x41c48b-0x41c493 berserk 1 / 2
                if (u.group28 != 0xff && G8(w, side, u.group28, off::kGActive) == 0) u.group28 = 0xff;
                if ((u.uflags & 0x840u) != 0 || u.group28 != 0xff || u.move_steps != 0) continue;
                u.group28 = cur;                                      // 0x41c4dc cl = [esp+0x28]
                if (u.st == OrigState::AttackTarget) {
                    w.set_unit_state(u, OrigState::Idle, gd);         // 0x41c4eb 0x49deb0(unit, 2)
                    origorders::mirror_order_from_state(w, gd, w.mission.units[i]);
                    select_unit(w, side, w.mission.units[i].obj_index);
                }
                ++n_inf;
            }
        }
        const uint8_t pg = grp;                                       // 0x41c74b [esp+0x18]
        SG32(w, side, pg, off::kGStr, static_cast<uint32_t>(orig_41c340_group_strength(w, gd, side, pg, G8(w, side, pg, off::kGTask))));
        if (n_inf == 0) {                                             // 0x41c771-0x41c7ae
            for (uint32_t g = 1; g < 0x20; ++g) {
                const uint32_t fl = G32(w, side, g, off::kGFlags);
                if ((fl & 1u) != 0) {
                    SG32(w, side, g, off::kGFlags, fl & 0xfffffffeu);
                    ebx = static_cast<uint8_t>(g);
                    delivered = true;
                    break;                                            // dl = 0x20
                }
            }
        }
        if (delivered) {                                              // 0x41c7b0-0x41c864
            switch (G8(w, side, ebx, off::kGDeploy)) {
                case 0: set_group_to_guard(w, gd, side, ebx); break;
                case 1:
                    if (last >= 0) {
                        const UnitEntity& lu = w.mission.units[static_cast<size_t>(last)];
                        SG8(w, side, ebx, off::kGWpX, static_cast<uint8_t>(usx(lu)));
                        SG8(w, side, ebx, off::kGWpY, static_cast<uint8_t>(usy(lu)));
                        SG16(w, side, ebx, off::kGTarget, 0xffffu);
                        SG8(w, side, ebx, off::kGTSide, 0);
                        SG32(w, side, ebx, off::kGTime, 10000);
                        SG8(w, side, ebx, off::kGTask, 0x0e);
                        SG8(w, side, ebx, off::kGSub, 4);
                        SG32(w, side, ebx, off::kGAge, 0);
                    }
                    break;
                case 2: return_to_base(w, gd, side, ebx); break;
                default: break;
            }
            selected_group(w, side, ebx, false);                      // 0x41c85c
            commence(w, gd, side, ebx);
        }
        if (berserk() == 1 && n_inf != 0) {                           // 0x41c869-0x41c8bb
            SG8(w, side, ebx, off::kGTask, 0x0e);
            SG32(w, side, ebx, off::kGTime, 10000);
            SG8(w, side, ebx, off::kGSub, 4);
            SG8(w, side, ebx, off::kGActive, 1);
            SG32(w, side, ebx, off::kGAge, 0);
            SG16(w, side, ebx, off::kGTarget, 0xffffu);
            SG32(w, side, ebx, off::kGStr, static_cast<uint32_t>(orig_41c340_group_strength(w, gd, side, ebx, 0x0e)));
            commence(w, gd, side, ebx);
        }
    }
tail:
    if (n_fremen >= 5 && berserk() == 0 && !force) {                  // 0x41c8c0-0x41c8d5 DoFremen(param_2)
        // 0x422a80(force): returns at once for force == 1
        const uint8_t g = ffg(w, side);
        if (g != 0) {
            for (auto& u : w.mission.units) {
                if (in_list(u, side) && u.group28 == 0xff && ubeh(gd, u) == 0x0c) u.group28 = g;
            }
            const uint8_t ts = orig_41cdf0_best_side_to_attack(w, gd, side);
            uint8_t x = 0, y = 0;
            avg_pos(w, side, g, &x, &y);
            const int bi = get_best_building(w, gd, side, ts, x, y, kF025);
            if (bi < 0) {
                merge_groups(w, side, g, R8(w, side, off::kReserveGroup));
            } else {
                const auto& b = w.mission.buildings[static_cast<size_t>(bi)];
                SG8(w, side, g, off::kGTask, 5);
                SG16(w, side, g, off::kGTarget, b.obj_index);
                SG8(w, side, g, off::kGTSide, ts);
                SG8(w, side, g, off::kGWpX, static_cast<uint8_t>(bsq_x(b)));
                SG8(w, side, g, off::kGWpY, static_cast<uint8_t>(bsq_y_raw(gd, b)));
                SG8(w, side, g, off::kGSub, 2);
                SG32(w, side, g, off::kGCount, 0);
                SG32(w, side, g, off::kGStr, static_cast<uint32_t>(orig_41c340_group_strength(w, gd, side, g, 5)));
                SG8(w, side, g, off::kGActive, 1);
                clear_units(w, side);
                selected_group(w, side, g, true);
                commence(w, gd, side, g);
            }
        }
    }
    if (n_sab != 0 && berserk() == 0 && !force) {                     // 0x41c8da-0x41c8f0 DoSaboteur(param_2)
        const uint8_t g = ffg(w, side);
        if (g != 0) {
            bool found = false;
            for (auto& u : w.mission.units) {                         // 0x422900.c:23-34 the first ready saboteur
                if (in_list(u, side) && u.group28 == 0xff && ubeh(gd, u) == 4 && 0x9f < static_cast<uint8_t>(u.cloak_energy)) {
                    u.group28 = g;
                    found = true;
                    break;
                }
            }
            if (found) {
                const uint8_t ts = orig_41cdf0_best_side_to_attack(w, gd, side);
                uint8_t x = 0, y = 0;
                avg_pos(w, side, g, &x, &y);
                    const int bi = get_best_building(w, gd, side, ts, x, y, kF025);
                if (bi < 0) {
                    merge_groups(w, side, g, R8(w, side, off::kReserveGroup));
                } else {
                    const auto& b = w.mission.buildings[static_cast<size_t>(bi)];
                    SG8(w, side, g, off::kGTask, 0x12);
                    SG16(w, side, g, off::kGTarget, b.obj_index);
                    SG8(w, side, g, off::kGTSide, ts);
                    SG8(w, side, g, off::kGWpX, static_cast<uint8_t>(bsq_x(b)));
                    SG8(w, side, g, off::kGWpY, static_cast<uint8_t>(bsq_y_raw(gd, b)));
                    SG8(w, side, g, off::kGSub, 2);
                    SG32(w, side, g, off::kGCount, 0);
                    SG32(w, side, g, off::kGStr, 100);
                    SG8(w, side, g, off::kGActive, 1);
                    clear_units(w, side);
                    selected_group(w, side, g, true);
                    commence(w, gd, side, g);
                    clear_units(w, side);
                }
            }
        }
    }
    if (n_guard != 0) send_guard(w, gd, side);                        // 0x41c8f5-0x41c901 0x459980(side)
}

namespace {

// =============================================================================================
// GetBestBuilding 0x41bbb0 (disasm 0x41bbb0-0x41bda6)
// =============================================================================================
int get_best_building(GameWorld& w, const GameData& gd, uint8_t side, uint8_t tside, uint8_t x, uint8_t y, uint32_t scale) {
    if (tside >= 8) return -1;   // [GAP] DoFremen / DoSaboteur pass 0xff unchecked: CSide(0xff) in the binary
    struct Cand { uint32_t score_f32; uint32_t dist; uint16_t idx; int bi; };
    std::vector<Cand> c;
    uint32_t mind = 0xffffffffu, maxd = 0;                            // [esp+0x28] / [esp+0x10]
    const uint32_t pct = R8(w, side, off::kBldgJitter);
    for (size_t i = 0; i < w.mission.buildings.size(); ++i) {
        const auto& b = w.mission.buildings[i];
        if (!bldg_in_list(b, tside)) continue;
        const uint32_t r = w.sim_rand();                              // 0x41bc1d (line 0x2d7)
        const uint32_t d = (pct * 2u) != 0 ? r % (pct * 2u) : 0u;
        // 0x41bc34-0x41bc56: fild qword {pct - d, 0}; fmul 0.01f; fsub -1.0f; fmul [+0x121c + type * 4]; fst
        XF s = x_add(x_mul(x_u64(pct - d), x_f32(kF001)), x_f32(kF10));
        s = x_mul(s, x_f32(R32(w, side, off::kBldgPrio + 4u * b.type)));
        const uint32_t sf = x_to_f32(s);
        const int cz = x_cmp(s, x_zero(false));                       // fcomp 0.0f; test ah, 0x40 (C3)
        if (cz == 1 || cz == 3) continue;
        if (!(c.size() < 0xc7)) continue;                             // cmp ebp, 0xc7; jae
        const int32_t dx = static_cast<int32_t>(x) - bsq_x(b), dy = static_cast<int32_t>(y) - bsq_y_raw(gd, b);
        const uint32_t dist = static_cast<uint32_t>(static_cast<uint64_t>(x_ftol(x_sqrt(x_i64(dx * dx + dy * dy)))));
        if (dist < mind) mind = dist;
        if (maxd < dist) maxd = dist;
        c.push_back(Cand{sf, dist, b.obj_index, static_cast<int>(i)});
    }
    uint32_t best = 0;                                                // [esp+0x18] 0.0f
    int res = -1;
    for (const auto& k : c) {                                         // 0x41bd2e-0x41bd96
        // fild qword {maxd - dist, 0}; fmul scale; fmul [+0xf64]; fadd score
        XF s = x_mul(x_u64(maxd - k.dist), x_f32(scale));
        s = x_mul(s, x_f32(R32(w, side, off::kBldgDistWt)));
        s = x_add(s, x_f32(k.score_f32));
        const int cc = x_cmp(s, x_f32(best));                         // fcom; test ah, 0x41 -> skip less / equal / NaN
        if (cc == 0 || cc == 1 || cc == 3) continue;
        best = x_to_f32(s);                                           // fstp dword
        if (k.idx != 0xffffu && k.idx <= 0x3e8u) res = k.bi;
    }
    (void)mind;
    return res;
}

// 0x41fee0 AttackBestBuilding(g, side, x, y)
bool attack_best_building(GameWorld& w, const GameData& gd, uint8_t side, uint8_t g, uint8_t ts, uint8_t x, uint8_t y) {
    if (ts == 0xff) {                                                 // .c:18-21
        return_to_base(w, gd, side, g);
        return false;
    }
    const int bi = get_best_building(w, gd, side, ts, x, y, kF10);   // .c:22
    SG8(w, side, g, off::kGTSide, ts);
    if (bi < 0) {                                                     // .c:26-40
        SG8(w, side, g, off::kGTask, 0x0e);
        SG32(w, side, g, off::kGTime, 10000);
        SG8(w, side, g, off::kGSub, 4);
        SG8(w, side, g, off::kGActive, 1);
        SG32(w, side, g, off::kGAge, 0);
        SG16(w, side, g, off::kGTarget, 0xffffu);
        SG32(w, side, g, off::kGStr, static_cast<uint32_t>(orig_41c340_group_strength(w, gd, side, g, 0x0e)));
        commence(w, gd, side, g);
        return true;
    }
    const auto& b = w.mission.buildings[static_cast<size_t>(bi)];
    SG16(w, side, g, off::kGTarget, b.obj_index);                     // .c:41-56
    SG8(w, side, g, off::kGTSide, ts);
    SG8(w, side, g, off::kGWpX, static_cast<uint8_t>(bsq_x(b)));
    SG8(w, side, g, off::kGWpY, static_cast<uint8_t>(bsq_y_raw(gd, b)));
    SG8(w, side, g, off::kGSub, 2);
    SG32(w, side, g, off::kGCount, 0);
    SG8(w, side, g, off::kGTask, 5);
    clear_units(w, side);
    selected_group(w, side, g, true);
    commence(w, gd, side, g);
    return true;
}

// 0x420970 AttackBestUnit(g, side, x, y)
bool attack_best_unit(GameWorld& w, const GameData& gd, uint8_t side, uint8_t g, uint8_t ts, uint8_t x, uint8_t y) {
    if (ts == 0xff) { return_to_base(w, gd, side, g); return false; }   // .c:14-17
    const int ui = ts < 8 ? orig_41bdb0_get_best_unit(w, gd, side, ts, x, y) : -1;   // .c:18
    if (ui < 0) { return_to_base(w, gd, side, g); return false; }
    const auto& u = w.mission.units[static_cast<size_t>(ui)];
    SG16(w, side, g, off::kGTarget, u.obj_index);                     // .c:23-33
    SG8(w, side, g, off::kGTSide, ts);
    SG8(w, side, g, off::kGWpX, static_cast<uint8_t>(usx(u)));
    SG8(w, side, g, off::kGWpY, static_cast<uint8_t>(usy(u)));
    SG8(w, side, g, off::kGSub, 2);
    SG32(w, side, g, off::kGCount, 0);
    SG8(w, side, g, off::kGTask, 6);
    clear_units(w, side);
    selected_group(w, side, g, true);
    commence(w, gd, side, g);
    return true;
}

// 0x420b20 GetEnemyBaseWaypoint(g, &x, &y, tx, ty) (disasm 0x420b20-0x420c51)
void enemy_base_waypoint(GameWorld& w, uint8_t* x, uint8_t* y, uint8_t tx, uint8_t ty) {
    const int32_t a = orig_49e160(static_cast<int32_t>(*x) - static_cast<int32_t>(tx), static_cast<int32_t>(ty) - static_cast<int32_t>(*y));
    int32_t v = a + 0x40;                                             // 0x420b63-0x420b89: (|a + 0x40| & 0xfff) * sign / 128
    const int32_t sg = v >> 31;
    v = (((v ^ sg) - sg) & 0xfff);
    v = (v ^ sg) - sg;
    const int32_t q = (v + ((v >> 31) & 0x7f)) >> 7;
    (void)w.sim_rand();                                               // 0x420b8c (line 0x1394), result unused
    const uint32_t dir = static_cast<uint32_t>(static_cast<uint8_t>(static_cast<uint8_t>(q) - 2u) & 0x1fu);
    *x = tx;
    *y = ty;
    const int32_t sx = trunc16(origair::orig_6e9840(dir, 0x160));   // [0x6e9840 + dir * 0x800 + 0x580]
    const int32_t sy = trunc16(origair::orig_704a98(dir, 0x160));
    *x = static_cast<uint8_t>(*x - static_cast<uint8_t>(sx));         // 0x420bec-0x420bf6 byte arithmetic
    *y = static_cast<uint8_t>(*y - static_cast<uint8_t>(sy));
    if (*x > 0xc0) *x = 0;
    else if (static_cast<int>(*x) > w.mission.width - 1) *x = static_cast<uint8_t>(w.mission.width - 1);
    if (*y > 0xc0) *y = 0;
    else if (static_cast<int>(*y) > w.mission.height - 1) *y = static_cast<uint8_t>(w.mission.height - 1);
    // 0x420c44 0x420c60 NoHostileUnitsWithinRange always returns 1: the loop runs once
}

// 0x423360 / 0x8fcb40 / 0x4233a8 SendNearestUnit(g, x, y): infantry first, then the nearest idle one
bool send_nearest_unit(GameWorld& w, const GameData& gd, uint8_t side, uint8_t g, uint8_t x, uint8_t y) {
    int best = -1;                                                    // ebp
    uint32_t bd = 0xfffffu;                                           // edi
    uint8_t binf = 0;                                                 // [esp+0x12]
    for (size_t i = 0; i < w.mission.units.size(); ++i) {
        const auto& u = w.mission.units[i];
        if (!in_list(u, side) || u.group28 != g || (u.uflags & 0x840u) != 0) continue;   // 0x8fcb40-0x8fcb52
        const auto* t = utpl(gd, u);
        const uint8_t inf = t ? t->is_infantry : 0;                   // template +0x11
        const uint32_t d = d2_unit_xy(u, x, y);
        if ((d < bd && u.st == OrigState::Idle && inf == binf) || (inf != 0 && binf == 0)) {   // 0x4233cb-0x4233e5
            best = static_cast<int>(i);
            binf = inf;
            bd = d;
        }
    }
    if (best < 0) return false;
    clear_units(w, side);                                             // 0x423400
    select_unit(w, side, w.mission.units[static_cast<size_t>(best)].obj_index);
    send_move(w, side, x, y);                                         // 0x423421 0x459450
    return true;
}

// 0x423440 SendSomeUnitsToAttackBuilding(g, x, y, idx, side, pct)
bool send_some_to_attack_bldg(GameWorld& w, const GameData& gd, uint8_t side, uint8_t g, uint16_t idx, uint8_t ts, uint32_t pct) {
    int n = 0;
    clear_units(w, side);
    for (auto& u : w.mission.units) {
        if (!in_list(u, side) || u.group28 != g) continue;
        if (w.sim_rand() % 100u <= pct) {                             // .c:22-23 (line 0x1c0e)
            ++n;
            select_unit(w, side, u.obj_index);
        }
    }
    if (n == 0) return false;
    send_attack_bldg(w, gd, side, ts, idx);
    return true;
}

// 0x421860 / 0x4218a0
bool obj_is_worm(const GameWorld& w, const GameData& gd, uint8_t s, uint16_t i) {
    const OObj o = obj_at(w, s, i);
    return o.kind == 1 && ubeh(gd, w.mission.units[static_cast<size_t>(o.i)]) == 5;
}
bool obj_is_gone(const GameWorld& w, uint8_t s, uint16_t i) {
    const OObj o = obj_at(w, s, i);
    return o.kind == 1 && origmove::orig_flags_400140(w.mission.units[static_cast<size_t>(o.i)]) != 0;
}

// 0x420140 FindMostAppropriateTarget(unit, &idx, &side)
void most_appropriate_target(const GameWorld& w, const GameData& gd, uint8_t side, size_t ui, uint16_t* idx, uint8_t* ts) {
    const UnitEntity& me = w.mission.units[ui];
    const uint8_t grp = me.group28;
    *idx = 0xffffu;
    *ts = 0xff;
    for (size_t k = 0; k < w.mission.units.size(); ++k) {
        const auto& v = w.mission.units[k];
        if (k == ui || !in_list(v, side) || v.group28 != grp || !unit_recent_action(gd, v)) continue;
        const uint32_t d = d2_units(me, v);
        bool ok = true;
        uint8_t vts = 0;
        uint16_t vti = 0;
        unit_target(w, v, &vts, &vti);
        if (vti != 0xffffu) {
            const OObj o = obj_at(w, vts, vti);
            if (o.kind == 1 && (w.mission.units[static_cast<size_t>(o.i)].uflags & 4u) != 0) ok = false;   // cloaked
        }
        if (!ok || !(d < 0xfffu)) continue;
        uint8_t vas = 0;
        uint16_t vai = 0;
        unit_attacker(w, v, &vas, &vai);
        if (vai == 0xffffu || diplo(w, side, vas) == 0 || obj_is_worm(w, gd, vas, vai) || obj_is_gone(w, vas, vai)) {
            // .c:44-55: the member's own target (the hostility test reads +0x30, as the binary does)
            if (vti != 0xffffu && diplo(w, side, vas) != 0 && !obj_is_worm(w, gd, vts, vti) && !obj_is_gone(w, vts, vti)) {
                *idx = vti;
                *ts = vts;
            }
        } else {
            *idx = vai;                                               // .c:57-58 its attacker
            *ts = vas;
        }
    }
}

// 0x420010 AttackObject(unit, side, idx)
void attack_object(GameWorld& w, const GameData& gd, uint8_t side, size_t ui, uint8_t ts, uint16_t ti) {
    set_unit_target(w, w.mission.units[ui], ts, ti);                  // .c:16-17 +0x26 / +0x0c
    if (!(ts < 8 && ti < 1000)) return;
    const OObj o = obj_at(w, ts, ti);
    if (o.kind == 1) {
        const UnitEntity& t = w.mission.units[static_cast<size_t>(o.i)];
        UnitEntity& u = w.mission.units[ui];
        if ((t.uflags & 0x40u) != 0) {                                // .c:25-28 aircraft: forget the attacker
            u.last_attacker_id = 0;
            return;
        }
        if (R8(w, side, off::kSquish) != 0) {                         // .c:29-38 run it over
            const auto* ut = utpl(gd, u);
            if (d2_units(u, t) < R32(w, side, off::kSquishRange) && ut && ut->can_crush_infantry != 0) {
                send_move(w, side, usx(t), usy(t));
                return;
            }
        }
        send_attack_unit(w, gd, side, ts, ti);
    } else if (o.kind == 2) {
        send_attack_bldg(w, gd, side, ts, ti);                        // .c:42-45
        w.mission.units[ui].uflags |= 0x100000u;
    }
}

// 0x8d4ac0: the crate type on (x, y); 11 = none. [bridge] the timed-object table 0x517b98 (+0 x, +1 y, +2 type,
// +3 active, +4 image, +6 extra) is our crate list (kind, image, ext_data).
uint8_t crate_type_at(const GameWorld& w, int x, int y) {
    for (const auto& c : w.crates) {
        if (!c.alive || c.tile_x != x || c.tile_y != y) continue;     // .c:8-15 the first active slot on (x, y)
        if (c.kind == 1 && c.ext_data != 0) return 11;                // .c:16-18
        if (c.image == 4) return 11;                                  // .c:19-21 buried mine image
        return c.kind;
    }
    return 11;
}

}  // namespace

// =============================================================================================
// DoStopStartStuff 0x41f670 (disasm 0x41f670-0x41fc0f)
// =============================================================================================
bool orig_41f670_stop_start(GameWorld& w, const GameData& gd, uint8_t side, uint8_t g, uint8_t mod, bool p3) {
    side &= 7u;
    bool ret = false;
    int cnt = 0;
    clear_units(w, side);                                             // .c:30
    for (size_t i = 0; i < w.mission.units.size(); ++i) {
        if (!in_list(w.mission.units[i], side) || w.mission.units[i].group28 != g) continue;
        bool go_b = false;
        if ((w.mission.units[i].uflags & 0x100000u) != 0) {           // .c:84-114 engaged: still in reach?
            UnitEntity& u = w.mission.units[i];
            uint8_t ts = 0;
            uint16_t ti = 0;
            unit_target(w, u, &ts, &ti);
            if (ti == 0xffffu) {
                u.uflags &= 0xffefffffu;
            } else {
                const OObj o = obj_at(w, ts, ti);
                if (o.kind == 1) {
                    const uint32_t d = d2_units(u, w.mission.units[static_cast<size_t>(o.i)]);
                    const auto* ut = utpl(gd, u);
                    auto wr = [&](int wp) -> uint32_t {               // weapon +0x18 range >> 5 (0x782080)
                        return (wp >= 0 && static_cast<size_t>(wp) < gd.weapons.size())
                                   ? static_cast<uint32_t>(gd.weapons[static_cast<size_t>(wp)].range_px) >> 5 : 0u;
                    };
                    uint32_t rng = ut ? wr(ut->primary_weapon) : 0u;  // [GAP] primary -1 reads weapon[-1]
                    if (ut && ut->secondary_weapon != -1 && rng < wr(ut->secondary_weapon)) rng = wr(ut->secondary_weapon);
                    if (rng * rng < d && static_cast<uint32_t>(gd.vars.ignore_distance) < d - rng) {   // .c:102 linear range
                        u.last_attacker_id = 0;                       // +0x32 = 0xffff, +0x30 = 0xff
                        u.last_attacker_side = 0xff;
                        u.uflags &= 0xffefffffu;
                        if (u.st != OrigState::Dying) {
                            u.selected = true;
                            commence(w, gd, side, g);
                            w.mission.units[i].selected = false;
                        }
                    }
                }
            }
            go_b = (w.mission.units[i].uflags & 0x100000u) != 0;
        }
        if (!go_b) {                                                  // LAB_0041f7c0
            UnitEntity& u = w.mission.units[i];
            if (unit_recent_hit(u)) {
                uint8_t as = 0;
                uint16_t ai = 0;
                unit_attacker(w, u, &as, &ai);
                if (diplo(w, side, as) != 0 && u.st != OrigState::AttackTarget && ai != 0xffffu &&
                    (u.uflags & 0x100000u) == 0) {                    // .c:44-46
                    const auto* ut = utpl(gd, u);
                    if (ut && ut->primary_weapon == -1) {             // .c:47-61 unarmed: step aside
                        clear_units(w, side);
                        select_unit(w, side, u.obj_index);
                        UnitEntity& v = w.mission.units[i];
                        if (v.st == OrigState::Idle) {
                            uint8_t x = static_cast<uint8_t>(usx(v)), y = static_cast<uint8_t>(usy(v));
                            origstates::orig_49e290_free_square_near(w.mission, side, &x, &y);
                            send_move(w, side, x, y);
                            ret = true;
                            continue;
                        }
                    } else {                                          // .c:63-79 hit back
                        const OObj ao = obj_at(w, as, ai);
                        const bool gone = ao.kind == 1 && origmove::orig_flags_400140(w.mission.units[static_cast<size_t>(ao.i)]) != 0;
                        if (!gone) {
                            clear_units(w, side);
                            select_unit(w, side, u.obj_index);
                            attack_object(w, gd, side, i, as, ai);
                            w.mission.units[i].uflags |= 0x100000u;
                        }
                    }
                    ret = true;
                }
                continue;
            }
        }
        // LAB_0041f933
        UnitEntity& u = w.mission.units[i];
        if (!(10 < u.stationary_ticks && 10 < u.fired_ago)) continue;
        bool done = false;
        uint8_t lts = 0;
        uint16_t lti = 0;
        unit_target(w, u, &lts, &lti);                                // local_1c = +0x0c
        if ((u.uflags & 0x100000u) == 0 || unit_recent_action(gd, u) || u.stationary_ticks < 0xb) {
            if (p3) {
                const uint32_t r = w.sim_rand();                      // .c:122 (line 0x103d)
                const uint32_t m = mod != 0 ? mod : 1u;               // [GAP] mod 0 divides by zero (callers pass 8)
                if (r % m != static_cast<uint32_t>(u.obj_index) % m) {
                    lti = 0xffffu;
                    lts = 0xff;
                    most_appropriate_target(w, gd, side, i, &lti, &lts);
                    if (lti != 0xffffu) {
                        const OObj o = obj_at(w, lts, lti);
                        const bool bad = o.kind == 1 && origmove::orig_flags_400140(w.mission.units[static_cast<size_t>(o.i)]) != 0;
                        if (!bad) {
                            clear_units(w, side);
                            select_unit(w, side, u.obj_index);
                            attack_object(w, gd, side, i, lts, lti);
                            w.mission.units[i].uflags |= 0x100000u;
                            done = true;
                        }
                    }
                }
            }
        } else {
            ++cnt;                                                    // .c:146-152 disengage
            u.uflags &= 0xffefffffu;
            clear_units(w, side);
            select_unit(w, side, w.mission.units[i].obj_index);
            done = true;
        }
        UnitEntity& v = w.mission.units[i];
        if (lti == 0xffffu && ((w.tick >> 5) & 7u) == (static_cast<uint32_t>(v.obj_index) & 7u)) {   // .c:154-192 crates
            int x0 = static_cast<int>(v.bf_x) - 5, x1 = static_cast<int>(v.bf_x) + 6;
            if (x0 < 0) x0 = 0;
            if (w.mission.width - 1 <= x1) x1 = w.mission.width - 1;
            int y0 = static_cast<int>(v.bf_y) - 5, y1 = static_cast<int>(v.bf_y) + 6;
            if (y0 < 0) y0 = 0;
            if (w.mission.height - 1 <= y1) y1 = w.mission.height - 1;
            for (int yy = y0 & 0xff; yy < y1; ++yy) {
                for (int xx = x0 & 0xff; xx < x1; ++xx) {
                    if ((oflags_at(w, xx, yy) & 0x1000u) == 0) continue;   // byte +1 & 0x10
                    const uint8_t ct = crate_type_at(w, xx, yy);
                    if (ct < 7 || 0xb < ct) {                         // every hit is a move order: the last one wins
                        clear_units(w, side);
                        select_unit(w, side, w.mission.units[i].obj_index);
                        send_move(w, side, xx, yy);
                    }
                }
            }
        }
        if (!done) {                                                  // .c:193-196
            select_unit(w, side, w.mission.units[i].obj_index);
            ++cnt;
        }
    }
    if (cnt != 0) commence(w, gd, side, g);                           // .c:34-36
    return ret;
}

// =============================================================================================
// GetBestSideToAttack 0x41cdf0 / RecalculateSideToAttack 0x41ce50 (disasm 0x41ce50-0x41d06c)
// =============================================================================================
uint8_t orig_41ce50_recalc_side_to_attack(GameWorld& w, const GameData& gd, uint8_t side) {
    side &= 7u;
    uint8_t best_side = 0xff;
    int32_t best = 0;
    const Rect me = base_rect(w, gd, side);
    for (uint8_t s = 0; s < 8; ++s) {
        int32_t threat = 0;
        if (s != side && w.side_present[s] != 0 && diplo(w, side, s) == 1) {   // 0x41ceb5-0x41ced8 (+0x24250])
            for (const auto& b : w.mission.buildings) {               // 0x41ceda-0x41ceed: buildings, +0x08 & 0x44
                if (bldg_in_list(b, s) && (b.rawx[8] & 0x44u) == 0) ++threat;   // byte +0x08 (only events write it: rawx)
            }
            for (const auto& u : w.mission.units) {                   // 0x41cef3-0x41cf0a: units, dword +0x28 & 0x4000
                if (!in_list(u, s)) continue;
                const uint8_t b29 = (ubeh(gd, u) == 4) ? static_cast<uint8_t>(u.cloak_energy) : u.f29;   // byte +0x29
                if ((b29 & 0x40u) == 0) threat += 3;
            }
        }
        if (threat != 0) {                                            // 0x41cf18-0x41cfd2
            const Rect t = base_rect(w, gd, s);
            const int32_t mcx = (static_cast<int32_t>(me.x1) - me.x0) / 2 + me.x0;
            const int32_t mcy = (static_cast<int32_t>(me.y1) - me.y0) / 2 + me.y0;
            const int32_t tcx = (static_cast<int32_t>(t.x1) - t.x0) / 2 + t.x0;
            const int32_t tcy = (static_cast<int32_t>(t.y1) - t.y0) / 2 + t.y0;
            const int32_t dx = mcx - tcx, dy = mcy - tcy;
            const uint32_t d2 = static_cast<uint32_t>(dx * dx + dy * dy);
            const uint32_t dist = static_cast<uint32_t>(static_cast<uint64_t>(x_ftol(x_sqrt(x_u64(d2)))));   // fild qword {d2, 0}
            if (dist != 0) {                                          // jbe 0x41cfd6
                // fild dword threat; fild qword {dist, 0}; fmul 1/128; fdivp; __ftol
                threat = static_cast<int32_t>(static_cast<uint64_t>(
                    x_ftol(x_div(x_i64(threat), x_mul(x_u64(dist), x_f32(kF1_128))))));
            }
        }
        if (threat <= 1) threat = 1;                                  // 0x41cfde
        const uint32_t r = w.sim_rand();                              // 0x41cff9 (line 0x75c), every side
        uint32_t v = static_cast<uint32_t>((r % 0x28u + 0x50u) * static_cast<uint32_t>(threat)) / 100u;
        if (A(w, s).u8(off::kActive) == 0) v <<= 2;                   // 0x41d01e record s +0x01 == 0
        if (best < static_cast<int32_t>(v)) {                         // jle (signed)
            best = static_cast<int32_t>(v);
            best_side = s;
        }
    }
    return best_side;
}

uint8_t orig_41cdf0_best_side_to_attack(GameWorld& w, const GameData& gd, uint8_t side) {
    side &= 7u;
    OrigAI& a = A(w, side);
    const uint8_t b = a.u8(off::kAtkSide);
    const bool not_enemy = b != 0xff && w.mission.diplomacy[side][static_cast<int8_t>(b) & 7] != 1;   // .c:13-16
    if (a.u32(off::kAtkRecalc) != 0) a.set_u32(off::kAtkRecalc, a.u32(off::kAtkRecalc) - 1u);
    if (a.u32(off::kAtkRecalc) == 0 || b == 0xff || not_enemy) {
        const uint8_t ns = orig_41ce50_recalc_side_to_attack(w, gd, side);
        A(w, side).set_u8(off::kAtkSide, ns);
        A(w, side).set_u32(off::kAtkRecalc, 0x19);
    }
    return A(w, side).u8(off::kAtkSide);
}

// =============================================================================================
// MonitorGroups 0x41d070 (disasm 0x41d070-0x41e13a, jump table 0x41e140: 3/4 0x41d906, 5/0x10 0x41d41f,
// 6 0x41d6b9, 7 0x41d9b6, 10 0x41d88e, 0xb 0x41de4b, 0xe 0x41d794, 0xf 0x41dad4, 0x12 0x41d35f (falls into
// 5), others 0x41de6c)
// =============================================================================================
namespace {
constexpr int32_t kMaxSize[20] = {200, 400, 60, 30, 30, 20, 30, 30, 60, 60, 40, 20, 60, 60, 20, 500, 20, 10, 10,
                                  0x3f800000};   // 0x4be350 (task 0x13 reads the next .rdata dword, 1.0f)

void to_task_e(GameWorld& w, uint8_t side, uint8_t g) {   // the "give up and fight what is near" block
    SG8(w, side, g, off::kGSub, 4);
    SG32(w, side, g, off::kGAge, 0);
    SG8(w, side, g, off::kGTask, 0x0e);
    SG32(w, side, g, off::kGTime, 10000);
    SG16(w, side, g, off::kGTarget, 0xffffu);
    uint8_t x = 0, y = 0;
    avg_pos(w, side, g, &x, &y);
    SG8(w, side, g, off::kGWpX, x);
    SG8(w, side, g, off::kGWpY, y);
}

void task_0f(GameWorld& w, const GameData& gd, uint8_t side, uint8_t g) {   // disasm 0x41dad4-0x41de48
    OrigAI& a = A(w, side);
    if (a.u8(off::kMcvSeen) == 0) return;                             // 0x41dad4 +0x19ec
    orig_41f670_stop_start(w, gd, side, g, 8, true);
    const uint8_t area = G8(w, side, g, off::kGArea);
    const size_t d = off::kDefend + static_cast<size_t>(area) * off::kDefendStride;
    bool seen = false;                                                // [esp+0x27] local_c9
    bool wander = false;
    if (!group_recent_action(w, gd, side, g)) {
        if ((w.sim_rand() & 1u) == 0) {                               // 0x41db08 (line 0xa4b)
            wander = rr8(w, side, d + 3) != rr8(w, side, d + 2);      // y1 != y0
        }
    }
    const Rect br = base_rect(w, gd, side);
    if (wander) {                                                     // 0x41db3d-0x41dcf1 members wander in the area
        for (size_t i = 0; i < w.mission.units.size(); ++i) {
            if (!in_list(w.mission.units[i], side)) continue;
            const UnitEntity& u = w.mission.units[i];
            const bool outside = u.bf_x > br.x1 || u.bf_x < br.x0 || u.bf_y > br.y1 || u.bf_y < br.y0 ||
                                 (oflags_at(w, u.bf_x, u.bf_y) & 0x10000u) != 0;
            if (u.group28 != g || !(u.st == OrigState::Idle || u.st == OrigState::AttackTarget)) continue;
            const bool roll = (w.sim_rand() & 0x7fu) == 0;            // 0x41dbe0 (line 0xa57)
            if (!(roll || 200 < w.mission.units[i].stationary_ticks || outside)) continue;
            const uint32_t ax0 = rr8(w, side, d + 0), ax1 = rr8(w, side, d + 1);
            const uint32_t r1 = w.sim_rand();                         // 0x41dc1f (line 0xa60)
            if (ax1 == ax0) continue;                                 // [GAP] x1 == x0 divides by zero in the binary
            const int32_t nx = static_cast<int32_t>(r1 % (ax1 - ax0) + ax0);
            const uint32_t ay0 = rr8(w, side, d + 2), ay1 = rr8(w, side, d + 3);
            const uint32_t r2 = w.sim_rand();                         // 0x41dc58 (line 0xa61)
            const int32_t ny = static_cast<int32_t>(r2 % (ay1 - ay0) + ay0);   // y1 != y0 (checked above)
            if (nx < 0 || ny < 0 || nx >= w.mission.width || ny >= w.mission.height) continue;   // [GAP] off-map read
            const uint32_t f = oflags_at(w, nx, ny);
            if ((f & 0x103f8u) != 0 || (f & 0x2000u) == 0) continue;
            if (a.u8(off::kPlaceRetry) != 0) {                        // 0x41dc91-0x41dcb6 (the binary's && / || mix)
                const int32_t kx0 = a.i32(off::kKickX0), kx1 = a.i32(off::kKickX1);
                const int32_t ky0 = a.i32(off::kKickY0), ky1 = a.i32(off::kKickY1);
                if (!(nx < kx0 || kx1 < nx)) {
                    if (ny >= ky0) continue;
                }
                if (ny <= ky1) continue;
            }
            clear_units(w, side);
            if (w.mission.units[i].st != OrigState::Dying) w.mission.units[i].selected = true;
            send_move(w, side, nx, ny);
        }
    } else {                                                          // 0x41de85-0x41e115 hostiles in the area + 4
        int32_t x0 = static_cast<int32_t>(rr8(w, side, d + 0)) - 4;
        if (x0 < 0) x0 = 0;
        int32_t x1 = w.mission.width - 1;
        if (static_cast<int32_t>(rr8(w, side, d + 1)) + 4 <= x1) x1 = rr8(w, side, d + 1) + 4;
        int32_t y0 = static_cast<int32_t>(rr8(w, side, d + 2)) - 4;
        if (y0 < 0) y0 = 0;
        int32_t y1 = static_cast<int32_t>(rr8(w, side, d + 3)) + 4;
        if (w.mission.height - 1 < y1) y1 = w.mission.height - 1;
        for (int pass = 0; pass < 4; ++pass) {                        // 0x41df0e-0x41e107 (the start row it computes
            for (int32_t yy = y0; yy < y1; ++yy) {                    //  at 0x41df17 is overwritten: 4 equal scans)
                for (int32_t xx = x0; xx < x1; ++xx) {
                    const uint32_t f = oflags_at(w, xx, yy);
                    if (diplo(w, side, static_cast<uint8_t>(f & 7u)) != 1) continue;
                    if ((f & 0x3e8u) != 0) {                          // 0x41df8f a unit
                        uint8_t us = 0;
                        const int ti = origmove::orig_4a5270_unit_on_tile(w, gd, static_cast<uint32_t>(xx) << 5,
                                                                          static_cast<uint32_t>(yy) << 5, &us);
                        if (ti < 0 || (w.mission.units[static_cast<size_t>(ti)].uflags & 4u) != 0) continue;
                        seen = true;
                        const uint8_t beh = ubeh(gd, w.mission.units[static_cast<size_t>(ti)]);
                        const uint32_t k = beh == 4 ? 6u : beh == 3 ? 4u : (beh == 0x10 ? 6u : 2u);
                        for (uint32_t n = k; n != 0; --n) {
                            if (send_nearest_unit(w, gd, side, g, static_cast<uint8_t>(xx), static_cast<uint8_t>(yy)) &&
                                a.u8(off::kGuardArea) != 0 &&
                                static_cast<int32_t>(area) == static_cast<int32_t>(static_cast<int8_t>(a.u8(off::kDefendLast))) &&
                                (w.tick & 0xfu) == 0) {
                                a.set_u32(off::kAttackTimer, a.u32(off::kAttackTimer) + 1u);   // 0x41e048 +0xf18++
                            }
                        }
                    } else if ((f & 0x10u) != 0) {                    // 0x41e053 a building (0x4a5640)
                        const uint8_t bs = static_cast<uint8_t>(f & 7u);
                        int bi = -1;
                        for (size_t i = 0; i < w.mission.buildings.size(); ++i) {
                            const auto& b = w.mission.buildings[i];
                            if (!bldg_in_list(b, bs) || b.type >= gd.buildings.size()) continue;
                            if (gd.buildings[b.type].behavior == 0x0f) continue;
                            const int dx = xx - b.tile_x, dy = yy - b.tile_y;   // 0x4a5570 [bridge] occupy mask
                            if (dx < 0 || dy < 0 || dx > 3 || dy > 3) continue;
                            if ((gd.buildings[b.type].impassable_mask & (1u << (dy * 4 + dx))) == 0) continue;
                            bi = static_cast<int>(i);
                            break;
                        }
                        if (bi < 0) continue;
                        const auto& b = w.mission.buildings[static_cast<size_t>(bi)];
                        if ((origbldg::flags28(b) & 0x4000u) != 0 || bbeh(gd, b) == 0x0e) continue;
                        send_some_to_attack_bldg(w, gd, side, g, b.obj_index, bs, 0x28);   // 0x41e12b, then return
                        return;
                    }
                }
            }
        }
    }
    if (a.u8(off::kGuardArea) == 0) return;                           // 0x41dcf9
    const bool last = static_cast<int32_t>(area) == static_cast<int32_t>(static_cast<int8_t>(a.u8(off::kDefendLast)));
    if (last) a.set_u8(off::kUnderAttack, seen ? 1 : 0);              // 0x41dd14-0x41dd25 +0x1d1d
    if (!last || (w.tick & 0xe0u) != 0) return;                       // 0x41dd34-0x41dd4f
    if (a.u8(off::kDefendGroup) == 0xff) a.set_u8(off::kDefendGroup, g);   // 0x41dd55
    rw8(w, side, d + 2, br.y0);                                       // 0x41dd68-0x41ddb5 area = base rectangle
    rw8(w, side, d + 3, br.y1);
    rw8(w, side, d + 0, br.x0);
    rw8(w, side, d + 1, br.x1);
    bool any_b = false;
    for (const auto& b : w.mission.buildings) {
        if (bldg_in_list(b, side)) { any_b = true; break; }
    }
    if (!any_b) {                                                     // 0x41ddbc CSide +0x10 == 0
        rw32(w, side, d + 8, 0);
        return;
    }
    // 0x41dde1-0x41de38: +0x1d5c = ftol(fsqrt((y1 - y0) * (x1 - x0)) * (u64)+0xf5c)
    const int32_t ar = (static_cast<int32_t>(rr8(w, side, d + 3)) - rr8(w, side, d + 2)) *
                       (static_cast<int32_t>(rr8(w, side, d + 1)) - rr8(w, side, d + 0));
    rw32(w, side, d + 8, static_cast<uint32_t>(static_cast<uint64_t>(
                              x_ftol(x_mul(x_sqrt(x_i64(ar)), x_u64(a.u32(off::kGuardSize)))))));
}
}  // namespace

void orig_41d070_monitor_groups(GameWorld& w, const GameData& gd, uint8_t side, uint8_t param) {
    side &= 7u;
    const uint8_t gcur = static_cast<uint8_t>((param + static_cast<uint8_t>(w.tick)) & 0x1fu);   // .c:66-67
    if (gcur == 0) {                                                  // .c:68-119 every 32nd call: counts and splits
        std::array<int32_t, 32> cnt{};
        for (const auto& u : w.mission.units) {
            if (in_list(u, side) && u.group28 != 0xff) {
                if (u.group28 < 32) ++cnt[u.group28];                 // [GAP] a byte >= 32 indexes past local_80
            }
        }
        for (uint32_t g = 0; g < 0x20; ++g) {                         // .c:80-91
            if (cnt[g] == 0 && G8(w, side, g, off::kGActive) != 0 && g != R8(w, side, off::kReserveGroup) &&
                g != R8(w, side, off::kDefendGroup)) {
                SG8(w, side, g, off::kGActive, 0);
            }
        }
        for (uint32_t g = 0; g < 0x20; ++g) {                         // .c:92-118 MaxSize split
            const uint8_t task = G8(w, side, g, off::kGTask);
            const int32_t mx = task < 20 ? kMaxSize[task] : INT32_MAX;   // [GAP] tasks > 0x13 read further .rdata
            if (!(mx < cnt[g])) continue;
            const uint8_t ng = ffg(w, side);
            if (ng == 0) continue;
            const int32_t pc = get_percentage(w, side, static_cast<uint8_t>(g), 0x32);
            orig_41ca60_splinter(w, gd, side, static_cast<uint8_t>(g), ng, pc);
            for (size_t k = 0; k < off::kGroupStride; ++k) {          // .c:107-111 rep movsd: the whole record
                rw8(w, side, gofs(ng, k), rr8(w, side, gofs(g, k)));
            }
            commence(w, gd, side, ng);
        }
    }
    for (uint32_t g = 0; g < 0x20; ++g) {                             // .c:120-148 (disasm 0x41d1ca-0x41d25c)
        if (G8(w, side, g, off::kGActive) == 0) continue;
        check_target(w, gd, side, gcur);                              // 0x41d1e3: the argument is the processed group
        const uint16_t t = G16(w, side, g, off::kGTarget);
        if (t == 0xffffu) continue;
        const uint8_t ts = G8(w, side, g, off::kGTSide);
        bool drop = false, regroup = false;
        if (diplo(w, side, ts) != 1) {
            regroup = true;                                           // 0x41d219 -> 0x41d247
        } else if (ts != side) {
            const OObj o = obj_at(w, ts, t);
            if (o.kind == 1) {
                if (w.mission.units[static_cast<size_t>(o.i)].st == OrigState::Dying) regroup = true;
            } else if (o.kind == 2) {
                if (w.mission.buildings[static_cast<size_t>(o.i)].bst == 0x11) regroup = true;
            } else {
                drop = true;                                          // 0x41d237 jne 0x41d24b
            }
        }
        if (regroup) { SG8(w, side, g, off::kGSub, 4); drop = true; }
        if (drop) SG16(w, side, g, off::kGTarget, 0xffffu);
    }
    if (gcur == 0) return;                                            // .c:149-151
    OrigAI& a = A(w, side);
    if (a.u8(off::kBerserk) == 1 && gcur == a.u8(off::kReserveGroup)) {   // .c:152-168
        SG8(w, side, gcur, off::kGTask, 0x0e);
        SG32(w, side, gcur, off::kGTime, 10000);
        SG8(w, side, gcur, off::kGSub, 4);
        SG16(w, side, gcur, off::kGTarget, 0xffffu);
        SG32(w, side, gcur, off::kGAge, 0);
        uint8_t x = 0, y = 0;
        avg_pos(w, side, gcur, &x, &y);
        SG8(w, side, gcur, off::kGWpX, x);
        SG8(w, side, gcur, off::kGWpY, y);
        SG8(w, side, gcur, off::kGActive, 1);
    }
    const uint8_t g = gcur;
    if (G32(w, side, g, off::kGStr) == 0 && g != a.u8(off::kReserveGroup) && G8(w, side, g, off::kGActive) != 0 &&
        g != a.u8(off::kDefendGroup)) {                               // .c:169-176
        SG8(w, side, g, off::kGActive, 0);
        return;
    }
    SG32(w, side, g, off::kGAge, G32(w, side, g, off::kGAge) + 1u);   // .c:177
    SG32(w, side, g, off::kGStr, static_cast<uint32_t>(orig_41c340_group_strength(w, gd, side, g, G8(w, side, g, off::kGTask))));
    const uint8_t task0 = G8(w, side, g, off::kGTask);                // [esp+0x37] local_b9
    auto age = [&]() { return G32(w, side, g, off::kGAge); };
    auto sub = [&]() { return G8(w, side, g, off::kGSub); };
    auto morale = [&]() {
        if (!orig_41e420_morale_check(w, side, g)) return_to_base(w, gd, side, g);
    };
    // the shared "in position, nobody fighting, the group still exists" test of tasks 5 / 6 / 7
    auto quiet = [&]() -> bool {
        bool q = true;
        if (group_recent_action(w, gd, side, g)) {
            q = false;
            if (sub() == 2) SG8(w, side, g, off::kGSub, 3);
        }
        return q && group_exists(w, side, g);
    };
    switch (task0) {
        case 3:
        case 4:                                                       // .c:183-218 (0x41d906)
            morale();
            orig_41f670_stop_start(w, gd, side, g, 8, true);
            if (sub() == 5) return;
            if (sub() == 0) {
                if (!group_stable(w, side, g)) { SG8(w, side, g, off::kGSub, 1); return; }
            } else if (group_near_target(w, side, g, 0x10)) {
                to_task_e(w, side, g);
                return;
            }
            return;
        case 0x12: {                                                  // .c:541-564 (0x41d35f) saboteur cloak
            int si = -1;
            for (size_t i = 0; i < w.mission.units.size(); ++i) {
                if (in_list(w.mission.units[i], side) && w.mission.units[i].group28 == g) { si = static_cast<int>(i); break; }
            }
            if (si >= 0) {
                UnitEntity& u = w.mission.units[static_cast<size_t>(si)];
                const bool near_enemy = origcombat::orig_4a4900_scan(w, gd, trunc16(u.x_fp), trunc16(u.y_fp), side, 0xc0, 9, -1,
                                                                     false, true);
                if ((u.ticks_since_attacked < 10 || d2_unit_xy(u, G8(w, side, g, off::kGWpX), G8(w, side, g, off::kGWpY)) < 0x40u ||
                     near_enemy) &&
                    static_cast<uint8_t>(u.cloak_energy) == 0xa0 && (u.uflags & 0x10u) == 0) {
                    u.uflags |= 0x10u;                                // .c:563
                    u.saboteur_cloaked = true;                        // [bridge] mirror of +0x08 & 0x10
                }
            }
        }
            [[fallthrough]];
        case 5:
        case 0x10: {                                                  // .c:565-650 (0x41d41f)
            if (10 < age() && orig_41f670_stop_start(w, gd, side, g, 8, true) && (w.sim_rand() & 0x3fu) != 0 &&   // line 0x8a3
                task0 == 5) {
                to_task_e(w, side, g);
            }
            morale();
            const uint8_t sb = sub();
            if (sb == 7) {
                if (group_stable(w, side, g) && 10 < age()) {
                    const uint32_t r = w.sim_rand();                  // 0x41d4fc (line 0x8c6)
                    uint8_t x = 0, y = 0;
                    if (static_cast<uint32_t>(a.u8(off::kUnitChance)) < r % 100u) {
                        avg_pos(w, side, g, &x, &y);
                        const uint8_t ts = orig_41cdf0_best_side_to_attack(w, gd, side);
                        attack_best_building(w, gd, side, g, ts, x, y);
                        SG32(w, side, g, off::kGAge, 0);
                        SG8(w, side, g, off::kGSub, 8);
                        enemy_base_waypoint(w, &x, &y, G8(w, side, g, off::kGWpX), G8(w, side, g, off::kGWpY));
                        send_group_to_point(w, side, x, y, g);
                        return;
                    }
                    avg_pos(w, side, g, &x, &y);                      // LAB_0041d5b6
                    attack_best_building(w, gd, side, g, G8(w, side, g, off::kGTSide), x, y);
                }
                return;
            }
            if (sb == 8) {
                if (group_stable(w, side, g) && 10 < age()) {
                    uint8_t x = 0, y = 0;
                    avg_pos(w, side, g, &x, &y);
                    attack_best_building(w, gd, side, g, G8(w, side, g, off::kGTSide), x, y);
                }
                return;
            }
            if (sb != 4) return;
            if (!quiet()) { SG32(w, side, g, off::kGCount, 0); return; }
            const uint32_t fl = G32(w, side, g, off::kGFlags);
            if ((fl & 8u) != 0) {                                     // 0x41d645-0x41d664
                SG32(w, side, g, off::kGFlags, fl & 0xfffffff7u);
                if (defend_group_of(w, side, G8(w, side, g, off::kGArea)) != 0xff) {
                    return_to_base(w, gd, side, g);
                    return;
                }
                SG8(w, side, g, off::kGTask, 0x0f);
            }
            const uint32_t c = G32(w, side, g, off::kGCount) + 1u;
            SG32(w, side, g, off::kGCount, c);
            if (2 < c) {
                uint8_t x = 0, y = 0;
                avg_pos(w, side, g, &x, &y);
                attack_best_building(w, gd, side, g, G8(w, side, g, off::kGTSide), x, y);
            }
            return;
        }
        case 6: {                                                     // .c:222-252 (0x41d6b9)
            if (10 < age()) orig_41f670_stop_start(w, gd, side, g, 8, true);
            morale();
            if (sub() != 4) return;
            if (!quiet()) { SG32(w, side, g, off::kGCount, 0); return; }
            const uint32_t c = G32(w, side, g, off::kGCount) + 1u;
            SG32(w, side, g, off::kGCount, c);
            if (2 < c) {
                uint8_t x = 0, y = 0;
                avg_pos(w, side, g, &x, &y);
                attack_best_unit(w, gd, side, g, G8(w, side, g, off::kGTSide), x, y);
            }
            return;
        }
        case 7: {                                                     // .c:253-288 (0x41d9b6)
            clear_units(w, side);
            if (10 < age()) orig_41f670_stop_start(w, gd, side, g, 8, true);
            morale();
            if (sub() != 4) return;
            if (!quiet()) { SG32(w, side, g, off::kGCount, 0); return; }
            const uint32_t c = G32(w, side, g, off::kGCount) + 1u;
            SG32(w, side, g, off::kGCount, c);
            if (c < 3) return;
            const int ui = unit_in_base(w, side, G8(w, side, g, off::kGTSide));
            if (ui < 0) { return_to_base(w, gd, side, g); return; }
            const uint16_t idx = w.mission.units[static_cast<size_t>(ui)].obj_index;
            SG16(w, side, g, off::kGTarget, idx);
            selected_group(w, side, g, true);
            // 0x41da86: the side argument is the low byte of +0x2e (the index just stored), as in the binary
            send_attack_unit(w, gd, side, static_cast<uint8_t>(idx & 0xffu), idx);
            return;
        }
        case 10: {                                                    // .c:292-310 (0x41d88e) home: release
            if (10 < age()) orig_41f670_stop_start(w, gd, side, g, 8, true);
            const Rect br = base_rect(w, gd, side);
            for (auto& u : w.mission.units) {
                if (in_list(u, side) && u.group28 == g && br.x0 <= u.bf_x && u.bf_x <= br.x1 && br.y0 <= u.bf_y &&
                    u.bf_y <= br.y1) {
                    u.group28 = 0xff;
                }
            }
            return;
        }
        case 0xb:                                                     // .c:311-316 (0x41de4b) repaired
            if (group_full_health(w, gd, side, g)) return_to_base(w, gd, side, g);
            return;
        case 0xe: {                                                   // .c:317-353 (0x41d794)
            if (G32(w, side, g, off::kGTime) == 0) return_to_base(w, gd, side, g);
            if (10 < age()) orig_41f670_stop_start(w, gd, side, g, 8, true);
            if (sub() != 4) return;
            uint8_t x = G8(w, side, g, off::kGWpX), y = G8(w, side, g, off::kGWpY);
            uint16_t ti = G16(w, side, g, off::kGTarget);
            uint8_t ts = G8(w, side, g, off::kGTSide);
            const bool f = nearest_hostile(w, gd, side, &x, &y, &ti, &ts);
            SG8(w, side, g, off::kGWpX, x);
            SG8(w, side, g, off::kGWpY, y);
            SG16(w, side, g, off::kGTarget, ti);
            SG8(w, side, g, off::kGTSide, ts);
            if (!f) return;
            clear_units(w, side);
            selected_group(w, side, g, false);
            if (0 < static_cast<int32_t>(G32(w, side, g, off::kGTime))) SG32(w, side, g, off::kGTime, G32(w, side, g, off::kGTime) - 1u);
            const OObj o = obj_at(w, ts, ti);
            if (o.kind == 1) {
                SG8(w, side, g, off::kGSub, 2);
                send_attack_unit(w, gd, side, ts, ti);
                return;
            }
            if (o.kind == 2) {
                SG8(w, side, g, off::kGSub, 2);
                send_attack_bldg(w, gd, side, ts, ti);
                return;
            }
            SG16(w, side, g, off::kGTarget, 0xffffu);
            return;
        }
        case 0xf:
            task_0f(w, gd, side, g);
            return;
        default:                                                      // 0x41de6c
            orig_41f670_stop_start(w, gd, side, g, 8, false);
            return;
    }
}

bool orig_41e420_morale_check(const GameWorld& w, uint8_t side, uint8_t g) {
    const int32_t init = static_cast<int32_t>(G32(w, side, g, off::kGStr0));   // +0x3c
    const uint32_t m = static_cast<uint32_t>(R8(w, side, off::kMorale + G8(w, side, g, off::kGTask))) +
                       static_cast<uint32_t>(R8(w, side, off::kMoraleMod));   // unsigned bytes added
    const int32_t v = static_cast<int32_t>(m) * init;
    return init - static_cast<int32_t>(G32(w, side, g, off::kGStr)) <= v / 100;
}

// =============================================================================================
// DoAttackBuildings 0x41c920 (disasm 0x41c920-0x41ca57)
// =============================================================================================
uint32_t orig_41c920_timer(uint32_t pct, uint32_t r, int32_t rate) {
    const uint32_t d = (pct * 2u) != 0 ? r % (pct * 2u) : 0u;        // 0x41c96d div ecx
    const uint32_t v = pct - d;                                       // 0x41c976 sub edi, edx (ebx = 0 above it)
    // fild qword {v, 0}; fmul 0.01f; fsub -1.0f; fimul dword +0xf14; __ftol -> eax
    const XF k = x_add(x_mul(x_u64(v), x_f32(kF001)), x_f32(kF10));
    return static_cast<uint32_t>(static_cast<uint64_t>(x_ftol(x_mul(k, x_i64(rate)))));
}

void orig_41c920_do_attack_buildings(GameWorld& w, const GameData& gd, uint8_t side) {
    side &= 7u;
    OrigAI& a = A(w, side);
    const int32_t old = a.i32(off::kAttackTimer);
    a.set_u32(off::kAttackTimer, static_cast<uint32_t>(old) - 1u);     // .c:17-18
    if (0 < old) return;                                              // 0x41c949 jg
    const uint32_t r = w.sim_rand();                                  // 0x41c963 (line 0x5fc)
    A(w, side).set_u32(off::kAttackTimer, orig_41c920_timer(A(w, side).u8(off::kTimingPct), r, A(w, side).i32(off::kAtkRate)));
    const uint8_t from = A(w, side).u8(off::kReserveGroup);
    const uint8_t g = ffg(w, side);
    if (g == 0) return;
    const int32_t pc = get_percentage(w, side, from, A(w, side).u8(off::kAtkPct));
    orig_41ca60_splinter(w, gd, side, from, g, pc);                   // .c:31
    uint8_t x = 0, y = 0;
    avg_pos(w, side, g, &x, &y);
    SG8(w, side, g, off::kGTask, 5);                                  // .c:33
    const uint8_t ts = orig_41cdf0_best_side_to_attack(w, gd, side);
    attack_best_building(w, gd, side, g, ts, x, y);                   // .c:37
    avg_pos(w, side, g, &x, &y);
    attack_best_building(w, gd, side, g, G8(w, side, g, off::kGTSide), x, y);   // .c:38-41 (second call)
}

// =============================================================================================
// DoAttackApproachers 0x420500
// =============================================================================================
void orig_420500_do_attack_approachers(GameWorld& w, const GameData& gd, uint8_t side) {
    side &= 7u;
    if (!(groups_doing(w, side, 7) < R8(w, side, off::kMaxAppr))) return;   // .c:19-20
    const uint8_t probe = static_cast<uint8_t>(w.tick & 7u);
    const int ui = unit_in_base(w, side, probe);                      // .c:23
    if (ui < 0) return;
    const uint8_t from = R8(w, side, off::kReserveGroup);
    const int32_t pc = get_percentage(w, side, from, R8(w, side, off::kApprPct));
    const uint8_t g = ffg(w, side);
    if (g == 0) return;
    const uint16_t idx = w.mission.units[static_cast<size_t>(ui)].obj_index;
    orig_41ca60_splinter(w, gd, side, from, g, pc);
    SG8(w, side, g, off::kGTask, 7);
    SG8(w, side, g, off::kGSub, 0);
    SG16(w, side, g, off::kGTarget, idx);
    SG8(w, side, g, off::kGTSide, probe);
    selected_group(w, side, g, true);
    send_attack_unit(w, gd, side, probe, idx);                        // .c:40
}

// =============================================================================================
// DoProtection 0x41c070
// =============================================================================================
void orig_41c070_do_protection(GameWorld& w, const GameData& gd, uint8_t side) {
    side &= 7u;
    for (size_t i = 0; i < w.mission.units.size(); ++i) {
        if (!in_list(w.mission.units[i], side)) continue;
        const uint32_t m = R32(w, side, off::kProtDelay);
        if (m == 0) return;                                           // [GAP] +0x1d34 == 0 divides by zero
        UnitEntity& u = w.mission.units[i];
        if (static_cast<uint32_t>(u.obj_index) % m != w.tick % m) continue;   // .c:24
        if (R8(w, side, off::kProtect + u.type) == 0) continue;   // byte [+0x1cc8 + type]
        if (R8(w, side, off::kMaxProt) <= groups_doing(w, side, 3)) return;   // .c:27-30 (task 3 groups)
        if (!(u.ticks_since_attacked < R32(w, side, off::kProtDelay) && (u.uflags & 8u) == 0 && u.st != OrigState::WaitCarryall))
            continue;
        u.uflags |= 8u;                                               // .c:33
        bool lifted = false;
        const uint32_t r = w.sim_rand();                              // .c:34 (line 0x40b)
        if (r % 100u <= R8(w, side, off::kCarryChance)) {
            const int slot = origair::orig_8daa40_free_slot(w, gd, w.mission.units[i]);
            if (slot != -1) {
                UnitEntity& v = w.mission.units[i];
                v.dest_x = static_cast<uint8_t>(w.mission.width / 2);   // .c:37-39 then 0x41e180 overwrites them
                v.dest_y = static_cast<uint8_t>(w.mission.height / 2);
                uint8_t bx = v.dest_x, by = v.dest_y;
                best_base_position(w, gd, side, &bx, &by);
                w.mission.units[i].dest_x = bx;
                w.mission.units[i].dest_y = by;
                if (origair::orig_46cd00_add_to_queue(w, w.mission.units[i], slot, 1, w.mission.units[i].st)) lifted = true;
            }
        }
        if (!lifted || R8(w, side, off::kProtAirlift) != 0) {         // .c:44-63
            const uint8_t from = R8(w, side, off::kReserveGroup);
            const int32_t pc = get_percentage(w, side, from, R8(w, side, off::kProtPct));
            const uint8_t g = ffg(w, side);
            if (g != 0) {
                orig_41ca60_splinter(w, gd, side, from, g, pc);
                SG8(w, side, g, off::kGTask, 0x0e);
                SG32(w, side, g, off::kGTime, 10000);
                SG8(w, side, g, off::kGSub, 4);
                SG16(w, side, g, off::kGTarget, 0xffffu);
                SG8(w, side, g, off::kGWpX, static_cast<uint8_t>(usx(w.mission.units[i])));
                SG8(w, side, g, off::kGWpY, static_cast<uint8_t>(usy(w.mission.units[i])));
            }
        }
    }
}

// =============================================================================================
// DoDefence 0x41c270 / DoDefendChecks 0x4214a0
// =============================================================================================
void orig_41c270_do_defence(GameWorld& w, const GameData& gd, uint8_t side) {
    side &= 7u;
    for (size_t i = 0; i < w.mission.buildings.size(); ++i) {
        const auto& b = w.mission.buildings[i];
        if (!bldg_in_list(b, side)) continue;
        const uint32_t m = R32(w, side, off::kDefendTicks);
        if (m == 0) return;                                           // [GAP] +0x1d38 == 0 divides by zero
        if (static_cast<uint32_t>(b.obj_index) % m != w.tick % m || !(b.age41 < m)) continue;   // .c:17-18
        A(w, side).set_u8(off::kUnitOverride, 1);                     // .c:21 +0x08 = 1
        if (R8(w, side, off::kGuardArea) == 0) continue;
        const uint8_t g = R8(w, side, off::kDefendGroup);
        if (b.atk52_id == 0) continue;                                // +0x52 == -1
        // .c:26-29: the record at side +0x50, index +0x52 is read as it is: a unit still in its list (a dying one in
        // state 0x11 too) that is not an aircraft ([bridge] by id; a freed slot is no unit)
        const UnitEntity* at = nullptr;
        for (const auto& u : w.mission.units)
            if (u.id == b.atk52_id && unit_in_list(u)) { at = &u; break; }
        if (at == nullptr || (b.atk50 & 7u) != (at->side & 7u) || (at->uflags & 0x40u) != 0) continue;
        send_nearest_unit(w, gd, side, g, at->bf_x, at->bf_y);
    }
}

void orig_4214a0_do_defend_checks(GameWorld& w, const GameData& gd, uint8_t side) {
    side &= 7u;
    if (R8(w, side, off::kBerserk) != 0 || R8(w, side, off::kNumDefend) == 0) return;   // .c:16-17
    for (uint8_t i = 0; i < R8(w, side, off::kNumDefend); ++i) {
        const size_t d = off::kDefend + static_cast<size_t>(i) * off::kDefendStride;
        const uint32_t per = rr32(w, side, d + 0xc);                  // +0x1d60
        if (per == 0) continue;                                       // [GAP] a zero period divides by zero
        if (w.tick % per != 0) continue;
        const uint8_t cx = static_cast<uint8_t>((static_cast<int32_t>(rr8(w, side, d + 1)) - rr8(w, side, d + 0)) / 2 + rr8(w, side, d + 0));
        const uint8_t cy = static_cast<uint8_t>((static_cast<int32_t>(rr8(w, side, d + 3)) - rr8(w, side, d + 2)) / 2 + rr8(w, side, d + 2));
        const uint8_t dg = defend_group_of(w, side, i);
        const int32_t need = static_cast<int32_t>(rr32(w, side, d + 8));   // +0x1d5c
        if (dg == 0xff) {                                             // .c:22-46 a new defend group
            const uint8_t from = R8(w, side, off::kReserveGroup);
            const uint8_t g = ffg(w, side);
            if (g == 0) continue;
            orig_41ca60_splinter(w, gd, side, from, g, need * 0x14 / 100);
            if (G32(w, side, g, off::kGStr) == 0) {
                SG8(w, side, g, off::kGActive, 0);
                continue;
            }
            clear_units(w, side);
            selected_group(w, side, g, false);
            send_group_to_point(w, side, cx, cy, g);
            SG8(w, side, g, off::kGTask, 0x0f);
            SG8(w, side, g, off::kGArea, i);
            SG16(w, side, g, off::kGTarget, 0xffffu);
            continue;
        }
        const int32_t have = static_cast<int32_t>(G32(w, side, dg, off::kGStr));   // .c:48-76 top it up
        if (!(have < need)) continue;
        int32_t k = need - have;
        const int32_t cap = need * 0x14 / 100;
        if (cap <= k) k = cap;
        const uint8_t from = R8(w, side, off::kReserveGroup);
        const uint8_t g = ffg(w, side);
        if (g == 0) continue;
        orig_41ca60_splinter(w, gd, side, from, g, k);
        if (G32(w, side, g, off::kGStr) != 0) {
            selected_group(w, side, g, false);
            send_group_to_point(w, side, cx, cy, g);
            merge_groups(w, side, g, dg);
        }
        SG8(w, side, g, off::kGActive, 0);                            // LAB_004216e9
    }
}

// =============================================================================================
// DoRepairUnits 0x41e650 / 0x8fcb20 / 0x41e716, CanSpendCash 0x41e8c0
// =============================================================================================
void orig_41e650_do_repair_units(GameWorld& w, const GameData& gd, uint8_t side, uint8_t ga, uint8_t gb) {
    side &= 7u;
    OrigAI& a = A(w, side);
    const uint32_t c = a.u32(off::kRepairCount) + 1u;                 // 0x41e665-0x41e67e
    a.set_u32(off::kRepairCount, c);
    if (c < a.u32(off::kRepairTicksU)) return;
    a.set_u32(off::kRepairCount, 0);
    for (uint32_t g = 0; g < 0x20; ++g) {                             // 0x41e691-0x41e6be one task 0xb group at a time
        if (G8(w, side, g, off::kGActive) != 0 && G8(w, side, g, off::kGTask) == 0x0b) return;
    }
    uint8_t n = 0;                                                    // [esp+0x13]
    uint8_t ng = 0;                                                   // [esp+0x14]
    const auto& ec = w.economy[side];
    for (auto& u : w.mission.units) {
        if (!in_list(u, side) || !(u.group28 == ga || u.group28 == gb)) continue;   // 0x41e6ed-0x41e6fc
        if (!(0xc < u.ticks_since_attacked) || !(0xc < u.fired_ago) || (u.uflags & 0x840u) != 0) continue;   // 0x41e702, 0x8fcb20
        const auto* t = utpl(gd, u);
        if (!t) continue;
        // 0x41e718-0x41e73f: fild qword (u32 template +0x04); fmul [+0x1ae8 + type * 4]; __ftol
        const int32_t thr = static_cast<int32_t>(static_cast<uint64_t>(
            x_ftol(x_mul(x_u64(static_cast<uint32_t>(t->max_hp)), x_f32(R32(w, side, off::kUnitRepair + 4u * u.type))))));
        if (!(u.hp < thr)) continue;
        if (!(u.st == OrigState::Idle || (a.u8(off::kRepairGuard) != 0 && u.st == OrigState::AttackTarget))) continue;
        if (!(n < a.u8(off::kMaxRepair)) || t->is_infantry != 0) continue;
        ng = ffg(w, side);                                            // 0x41e784
        if (ng == 0) continue;
        const uint32_t cost = static_cast<uint32_t>(w.sim_unit_cost(u.type, side, gd));   // 0x442bb0
        const uint32_t amt = (t->max_hp != 0 ? cost / static_cast<uint32_t>(t->max_hp) : 0u) >> 1;   // div; shr 1
        // 0x41e8c0 CanSpendCash(2, amt): v = cash + (spice - stash[2]), negative -> 0, amt < v
        uint32_t v = static_cast<uint32_t>(ec.cash) + (static_cast<uint32_t>(ec.spice) - a.u32(off::kStash + 2u * 4u));
        if (static_cast<int32_t>(v) < 1) v = 0;
        if (!(amt < v)) continue;
        ++n;
        u.group28 = ng;
    }
    if (n == 0 || ng == 0) return;                                    // 0x41e7ea-0x41e7f8
    SG8(w, side, ng, off::kGActive, 1);
    SG8(w, side, ng, off::kGTask, 0x0b);
    SG32(w, side, ng, off::kGStr, static_cast<uint32_t>(orig_41c340_group_strength(w, gd, side, ng, 0x0b)));
    SG16(w, side, ng, off::kGTarget, 0xffffu);
    clear_units(w, side);
    selected_group(w, side, ng, true);
    const SimOrder o = origorders::pack_4595e0_repair_selected(w, gd, side, 0xffff);   // 0x4595e0(side, 0xffff)
    if (o.unit_count != 0) send(w, o);
}

// =============================================================================================
// DoSpecialWeapons 0x422270, ItemReady 0x422730, GetBestTarget 0x422800
// =============================================================================================
namespace {
// 0x422730 ItemReady(behaviour, &slot): a unit icon of that behaviour, the last queue slot of it, done
bool item_ready(const GameWorld& w, const GameData& gd, uint8_t side, uint8_t beh, int* slot) {
    bool icon = false;
    for (int t : w.side_buildable_units(side, gd)) {                  // +0x261b4 / +0x261ac
        if (t >= 0 && static_cast<size_t>(t) < gd.units.size() && gd.units[static_cast<size_t>(t)].behavior == beh) { icon = true; break; }
    }
    if (!icon) return false;
    int s = -1;
    const auto& q = w.economy[side].unit_queues;
    for (int k = 0; k < 10; ++k) {                                    // +0x26530 + k * 0x14
        const int t = q[static_cast<size_t>(k)].building_type;
        if (t >= 0 && static_cast<size_t>(t) < gd.units.size() && gd.units[static_cast<size_t>(t)].behavior == beh) s = k;
    }
    if (s < 0) return false;
    *slot = s;
    return 0x59ff < static_cast<uint16_t>(q[static_cast<size_t>(s)].progress);
}

// 0x422800 GetBestTarget(side, behaviour): kind 1 unit / 2 building and its index
OObj get_best_target(GameWorld& w, const GameData& gd, uint8_t ts, uint8_t beh) {
    OObj r;
    if (ts == 0xff || ts >= 8) return r;                              // .c:17
    uint8_t tb = 5, tu = 5;
    if (beh == 9) { tb = 10; tu = 5; }
    else if (beh == 10) { tb = 0xf; tu = 1; }
    for (size_t i = 0; i < w.mission.buildings.size(); ++i) {         // .c:28-34
        const auto& b = w.mission.buildings[i];
        if (!bldg_in_list(b, ts) || bbeh(gd, b) == 0x0e) continue;
        if ((w.sim_rand() & 0x7fu) < tb) { r.kind = 2; r.i = static_cast<int>(i); return r; }   // line 0x19b1
    }
    for (size_t i = 0; i < w.mission.units.size(); ++i) {             // .c:35-50
        const auto& u = w.mission.units[i];
        if (!in_list(u, ts)) continue;
        const uint32_t rv = w.sim_rand();                             // line 0x19bf, for every unit visited
        if (tu <= (rv & 0x7fu) || origmove::orig_flags_400140(w.mission.units[i]) != 0 || ubeh(gd, w.mission.units[i]) == 5) continue;
        r.kind = 1;
        r.i = static_cast<int>(i);
        return r;
    }
    return r;
}
}  // namespace

void orig_422270_do_special_weapons(GameWorld& w, const GameData& gd, uint8_t side) {
    side &= 7u;
    if (R8(w, side, off::kBerserk) != 0) return;                      // .c:27-29
    if (((w.tick + side) & 0x1fu) != 0) return;                       // .c:30-32
    if (w.tick < R32(w, side, off::kSpecialDelay)) return;            // .c:33-35
    const uint8_t ts = orig_41cdf0_best_side_to_attack(w, gd, side);  // .c:37
    auto& ec = w.economy[side];
    int slot = 0;
    switch (((side + w.tick) >> 5) & 7u) {
        case 0: {                                                     // .c:39-121 engineers
            int eng = -1;
            for (size_t i = 0; i < w.mission.units.size(); ++i) {
                const auto& u = w.mission.units[i];
                if (in_list(u, side) && ubeh(gd, u) == 3 && u.group28 == R8(w, side, off::kReserveGroup)) { eng = static_cast<int>(i); break; }
            }
            if (eng < 0) return;
            const uint8_t g = ffg(w, side);
            if (g == 0) return;
            w.mission.units[static_cast<size_t>(eng)].group28 = g;
            uint8_t k = static_cast<uint8_t>(w.sim_rand() & 7u);      // .c:64 (line 0x185d) escorts
            for (size_t i = 0; i < w.mission.units.size() && k != 0; ++i) {
                auto& u = w.mission.units[i];
                if (!in_list(u, side)) continue;
                const auto* t = utpl(gd, u);
                if (!t || t->is_infantry == 0 || u.group28 != R8(w, side, off::kReserveGroup) || t->primary_weapon == -1) continue;
                --k;
                u.group28 = g;
            }
            const uint32_t st = static_cast<uint32_t>(orig_41c340_group_strength(w, gd, side, g, 0x10));
            SG32(w, side, g, off::kGStr, st);
            SG32(w, side, g, off::kGStr0, st);
            SG8(w, side, g, off::kGActive, 1);
            uint8_t x = 0, y = 0;
            avg_pos(w, side, g, &x, &y);
            if (ts == 0xff) return;
            const int bi = get_best_building(w, gd, side, ts, x, y, kF20);
            if (bi < 0) {
                merge_groups(w, side, g, R8(w, side, off::kReserveGroup));
                return;
            }
            const auto& b = w.mission.buildings[static_cast<size_t>(bi)];
            SG16(w, side, g, off::kGTarget, b.obj_index);
            SG8(w, side, g, off::kGTSide, ts);
            SG8(w, side, g, off::kGWpX, static_cast<uint8_t>(bsq_x(b)));
            SG8(w, side, g, off::kGWpY, static_cast<uint8_t>(bsq_y_raw(gd, b)));
            SG8(w, side, g, off::kGSub, 2);
            SG32(w, side, g, off::kGCount, 0);
            SG8(w, side, g, off::kGTask, 0x10);
            SG32(w, side, g, off::kGStr, static_cast<uint32_t>(orig_41c340_group_strength(w, gd, side, g, 0x10)));
            clear_units(w, side);
            selected_group(w, side, g, true);
            commence(w, gd, side, g);
            return;
        }
        case 1:                                                       // .c:122-134 saboteur
        case 2: {                                                     // .c:135-142 Fremen
            const uint8_t beh = (((side + w.tick) >> 5) & 7u) == 1 ? 4 : 0x0c;
            const int ut = special(gd, beh == 4 ? 0x14 : 0x15);       // DAT_006d60ec / DAT_006d60ed
            if (!item_ready(w, gd, side, beh, &slot)) return;
            if (!orig_442c20_exit_free(w, gd, side, ut)) return;      // 0x422bf0
            if (ec.unit_queues[static_cast<size_t>(slot)].ai_dispatched) return;   // +0x26541
            send(w, origorders::pack_45a440_special(side, beh, 0, 0));
            ec.unit_queues[static_cast<size_t>(slot)].ai_dispatched = true;
            return;
        }
        case 3:                                                       // .c:143-170 airstrike
        case 4: {                                                     // .c:171-200 Death Hand
            const uint8_t beh = (((side + w.tick) >> 5) & 7u) == 3 ? 9 : 10;
            if (!item_ready(w, gd, side, beh, &slot)) return;
            if (ec.unit_queues[static_cast<size_t>(slot)].ai_dispatched) return;
            const uint8_t t2 = orig_41cdf0_best_side_to_attack(w, gd, side);
            const OObj o = get_best_target(w, gd, t2, beh);
            if (o.kind == 0) return;
            int px = 0, py = 0;
            if (o.kind == 1) {
                const auto& u = w.mission.units[static_cast<size_t>(o.i)];
                px = trunc16(u.x_fp);
                py = trunc16(u.y_fp);
            } else {
                const auto& b = w.mission.buildings[static_cast<size_t>(o.i)];
                px = bsq_x(b) * 32;                                   // +0x00 / +0x04 >> 16
                py = bsq_y_raw(gd, b) * 32;
            }
            const int sx = (px + ((px >> 31) & 0x1f)) >> 5, sy = (py + ((py >> 31) & 0x1f)) >> 5;
            send(w, origorders::pack_45a440_special(side, beh, sx, sy));
            ec.unit_queues[static_cast<size_t>(slot)].ai_dispatched = true;
            return;
        }
        default:
            return;
    }
}

// =============================================================================================
// TakeOver 0x4235e0 (after ActivateAI, from LetAITakeOver 0x46e9c0)
// =============================================================================================
void orig_4235e0_take_over(GameWorld& w, const GameData& gd, uint8_t side) {
    side &= 7u;
    orig_41b250_activate_ai(w, gd, side);                             // .c:22
    uint8_t n = 0;
    uint8_t g = ffg(w, side);
    const Rect br = base_rect(w, gd, side);
    auto close_group = [&](uint8_t gg, uint32_t line) {
        SG8(w, side, gg, off::kGTask, 0x0e);
        SG32(w, side, gg, off::kGStr, static_cast<uint32_t>(orig_41c340_group_strength(w, gd, side, gg, 0x0e)));
        SG8(w, side, gg, off::kGSub, 4);
        SG32(w, side, gg, off::kGAge, 0);
        (void)line;
        SG32(w, side, gg, off::kGTime, (w.sim_rand() & 0x3fu) + 1u);   // lines 0x1c84 / 0x1c99
        SG16(w, side, gg, off::kGTarget, 0xffffu);
        uint8_t x = 0, y = 0;
        avg_pos(w, side, gg, &x, &y);
        SG8(w, side, gg, off::kGWpX, x);
        SG8(w, side, gg, off::kGWpY, y);
    };
    for (auto& u : w.mission.units) {
        if (!in_list(u, side)) continue;
        const auto* t = utpl(gd, u);
        const bool in_base = br.x0 <= u.bf_x && u.bf_x <= br.x1 && br.y0 <= u.bf_y && u.bf_y <= br.y1;
        if (!t || t->primary_weapon == -1 || origmove::orig_flags_400140(u) != 0 || in_base) {
            u.group28 = 0xff;                                         // .c:31-37
            continue;
        }
        u.group28 = g;                                                // .c:39-41
        if (0x13 < ++n) {
            close_group(g, 0x1c84);
            n = 0;
            SG8(w, side, g, off::kGActive, 1);
            g = ffg(w, side);
        }
    }
    close_group(g, 0x1c99);                                           // .c:67-77 (active not set here)
}

// =============================================================================================
// DoAI 0x41b610
// =============================================================================================
void orig_41b610_do_ai(GameWorld& w, const GameData& gd, AudioEngine* audio, uint8_t side) {
    side &= 7u;
    OrigAI& a = A(w, side);
    if (a.u8(off::kActive) == 0) return;                              // .c:31
    // [bridge] a side our session gives to a human (side_is_human, or the single-player local side) is
    // the original's +0x01 == 0; tests and events change side_is_human directly.
    if (w.side_is_human[side] || (!w.is_multiplayer && side == w.player_side())) return;
    get_selected(w, side);                                            // .c:33 0x41cc20
    orig_422140_do_mcvs(w, gd, side);                                 // .c:34 0x422140
    orig_41c3e0_group_new_units(w, gd, side, a.u8(off::kReserveGroup), false);   // .c:35 0x41c3e0(+0x1d3c, 0)
    orig_41bf00_do_repairs(w, gd, side);                              // .c:36 0x41bf00
    orig_421fa0_monitor_harvesters(w, gd, side);                      // .c:37 0x421fa0
    orig_41bfe0_do_build_units(w, gd, side);                          // .c:38 0x41bfe0
    // .c:39 0x41c060 DoBuildBuildings: empty in the binary
    orig_422c20_do_overrides(w, gd, audio, side);                     // .c:40 0x422c20
    if (A(w, side).u8(off::kGuardBldgs) != 0) orig_420500_do_attack_approachers(w, gd, side);   // .c:41-43
    {
        const uint8_t pad = A(w, side).u8(off::kRepairPadGrp);       // .c:44-47 +0x1d14, +0x1d46, CSide +0x245c1[+0x1d46]
        if (A(w, side).u8(off::kRepairUnits) != 0 && pad != 0xff && group_count(w, gd, side, pad) != 0) {
            orig_41e650_do_repair_units(w, gd, side, A(w, side).u8(off::kReserveGroup), A(w, side).u8(off::kInitialGroup));
        }
    }
    orig_41c920_do_attack_buildings(w, gd, side);                     // .c:48 0x41c920
    orig_41c070_do_protection(w, gd, side);                           // .c:49 0x41c070
    orig_422270_do_special_weapons(w, gd, side);                      // .c:50 0x422270
    orig_41c270_do_defence(w, gd, side);                              // .c:51 0x41c270
    orig_41d070_monitor_groups(w, gd, side, 0);                       // .c:52 0x41d070(0)
    orig_41d070_monitor_groups(w, gd, side, 0x10);                    // .c:53 0x41d070(0x10)
    orig_41eab0_monitor_buildings(w, gd, audio, side);                // .c:54 0x41eab0
    orig_4214a0_do_defend_checks(w, gd, side);                        // .c:55 0x4214a0
    orig_4203d0_build_carryalls(w, gd, side);                         // .c:54 0x4203d0
    if (a.u8(off::kRebuild) != 0) orig_41ebc0_rebuild(w, gd, side);  // .c:55-57
    if (a.u8(off::kUpgrade) != 0) orig_421c40_upgrade(w, gd, side);  // .c:58-60
    if (a.u8(off::kBuyUnits) != 0) orig_421cf0_starport(w, gd, side);   // .c:61-63
    orig_8daac0_check_auto_berserk(w, gd, side);                      // .c:64
    if (a.u8(off::kBerserk) == 2 || a.u8(off::kBerserk) == 1) {       // .c:65-90
        for (size_t i = 0; i < w.mission.buildings.size(); ++i) {     // .c:66-75
            BuildingEntity& b = w.mission.buildings[i];
            if (!b.alive || (b.side & 7u) != side || b.type >= gd.buildings.size()) continue;
            if ((origbldg::flags28(b) & 0x4000006u) != 0) continue;
            if ((w.sim_rand() & 0x1fu) != 0) continue;                // line 0x1c0
            if (gd.buildings[b.type].behavior == 0x0e) continue;
            // 0x45a1a0 (skipped by the packer only for the local side during DAT_006b8278)
            send_param(w, side, OrderType::SellBuilding, b.id);
            origbldg::set_flags28(b, origbldg::flags28(b) | 0x4000000u);
        }
        const uint32_t g = w.tick & 0x1fu;                            // .c:76-89
        if (group_byte(a, g, off::kGTask) != 0x0e && group_byte(a, g, off::kGActive) == 1) {
            set_group_byte(a, g, off::kGTask, 0x0e);
            set_group_u32(a, g, off::kGTime, 10000);                  // 0x423820
            set_group_byte(a, g, off::kGSub, 4);
            set_group_u16(a, g, off::kGTarget, 0xffffu);
            set_group_byte(a, g, 0x00, 0);
            uint8_t gx = 0, gy = 0;
            group_average_position(w, side, static_cast<uint8_t>(g), &gx, &gy);   // 0x420a70
            set_group_byte(a, g, off::kGWpX, gx);
            set_group_byte(a, g, off::kGWpY, gy);
        }
    }
    w.economy[side].berserk = a.u8(off::kBerserk) != 0;              // [bridge] mirror (saved, hashed)
    clear_units(w, side);                                             // .c:91 0x41cdb0
    reset_selected(w, side);                                          // .c:92 0x41cc90
}

// 0x46e3f0 (public for the Gruntmods event 0x59, orig_events.cpp): returns 1 when the side has a
// building (the unit / base-rectangle paths return 0 in al, 0x46e3f0.c:42-61).
bool orig_46e3f0_base_position(const GameWorld& w, const GameData& gd, uint8_t side, uint8_t* x, uint8_t* y) {
    base_position(w, gd, side & 7u, x, y);
    for (const auto& b : w.mission.buildings)
        if (b.alive && (b.side & 7u) == (side & 7u)) return true;
    return false;
}

}  // namespace origai
}  // namespace d2k
