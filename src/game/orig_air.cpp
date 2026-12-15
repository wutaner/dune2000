// orig_air.cpp — aircraft (carryall, frigate, ornithopter, Death Hand) and sandworm states of UpdateUnit
// 0x497b90, the carryall queue, deliveries and special weapons (roadmap step 6c). See orig_air.h for the
// data model. Every line cites re/decompiled/functions/<addr>.c (absolute line numbers) or a disassembly
// address of game/DUNE2000.DAT (Gruntmods 1.6.7). Integer-only.
#include "game/orig_air.h"

#include "game/orig_ai.h"

#include "game/orig_building.h"

#include "game/orig_combat.h"
#include "game/orig_map.h"
#include "game/orig_move.h"
#include "game/orig_states.h"
#include "game/original_tables.h"
#include "game/world.h"

#include <algorithm>
#include <array>

namespace d2k {
namespace origair {

namespace {

inline int px(int32_t v) { return (v + ((v >> 31) & 0xffff)) >> 16; }   // signed 16.16 -> pixel (toward zero)
inline int sq(int p) { return (p + ((p >> 31) & 0x1f)) >> 5; }           // pixel -> square (toward zero)
inline int iabs(int v) { return v < 0 ? -v : v; }
inline UnitEntity& U(GameWorld& w, int ui) { return w.mission.units[static_cast<size_t>(ui)]; }
inline uint8_t beh_of(const GameData& gd, const UnitEntity& u) {
    return u.type < gd.units.size() ? gd.units[u.type].behavior : uint8_t(0);
}
inline bool phase(const GameWorld& w, const UnitEntity& u) { return (u.obj_index & 7u) == (w.tick & 7u); }

uint32_t tile_word(const MissionState& m, int x, int y) {
    if (x < 0 || y < 0 || x >= m.width || y >= m.height) return 0u;
    return m.at(x, y).oflags;
}

bool set_state(GameWorld& w, const GameData& gd, UnitEntity& u, uint8_t ns) { return w.set_unit_state(u, ns, gd); }

// SetState(unit, 0x11) without KillUnit (0x494fd0.c:69, 0x497b90.c:480-483, worm 0x497b90.c:1653): the
// object stays in its side list for the +0x2f countdown (creation value: 10 vehicles / 0x32 infantry,
// 0x45593e.c:57-62). [bridge] ours marks it alive == false, as KillUnit's does (origcombat::is_dying).
void enter_dying(GameWorld& w, const GameData& gd, UnitEntity& u) {
    if (!u.alive) return;
    if ((u.uflags & 0x40u) == 0 && u.type < gd.units.size()) {
        // [bridge] our older step fields, as kill_unit does; the original tile marks stay until the
        // state 0x11 countdown ends (orig_map registry keeps them for dying units)
        const uint8_t keep_btx = u.bt_x, keep_bty = u.bt_y;
        const uint32_t keep_marked = u.uflags & 0x10000000u;
        w.release_unit_tile_claims(u, gd);
        u.bt_x = keep_btx;
        u.bt_y = keep_bty;
        u.uflags |= keep_marked;
    }
    if (!set_state(w, gd, u, OrigState::Dying)) u.st = OrigState::Dying;
    u.alive = false;
    u.selected = false;
    if (u.corpse2f == 0xff && u.type < gd.units.size())               // [bridge] a unit not made by 0x455870
        u.corpse2f = gd.units[u.type].is_infantry != 0 ? 0x32 : 10;
    u.order = UnitOrder::Idle;
    u.bridge_order = UnitOrder::Idle;
}

// 0x456df0(side, type, x, y, z, flags, ...) at pixel (x, y); 0xff = none.
void explosion(GameWorld& w, const GameData& gd, AudioEngine* audio, int type, uint8_t side, int x, int y, int32_t z_fp,
               uint32_t flags) {
    if (type < 0 || type == 0xff) return;
    w.spawn_explosion(type, side, x << 16, y << 16, gd, audio, 0, flags, static_cast<int16_t>(z_fp >> 16));
}

// ---- exact 0x6e9840 / 0x704a98 (0x44b090, disasm 0x44b0ad-0x44b0e3) ----
// table[dir * 512 + k] = __ftol(fsin/fcos(fl53(fl53(dir * 6.283185308) * 0.03125)) * (k * 0x800)), the product
// rounded to 53 bits (precision control _PC_53, __setdefaultprecision 0x4b5af0). fsin/fcos give the 64-bit
// extended result; the 32 values below are those results (correctly rounded, computed with mpmath at 200
// bits): sign, 64-bit significand, binary exponent (value = m * 2^(e - 64)). Verified: the table built here
// equals the model for all 32 x 512 entries (checksum in the self-test).
struct Ext {
    uint8_t neg;
    uint64_t m;
    int e;
};
constexpr Ext kSinExt[32] = {
    {0, 0x0000000000000000ull, 0},   {0, 0xc7c5c1e3bbc76dd3ull, -2},  {0, 0xc3ef1535dd778e45ull, -1},
    {0, 0x8e39d9cdb99700dcull, 0},   {0, 0xb504f33449998ddbull, 0},   {0, 0xd4db3148c35b4709ull, 0},
    {0, 0xec835e79d523da9cull, 0},   {0, 0xfb14be7fe1648089ull, 0},   {0, 0x8000000000000000ull, 1},
    {0, 0xfb14be7f8966cb82ull, 0},   {0, 0xec835e79288a1709ull, 0},   {0, 0xd4db3147c8c77da5ull, 0},
    {0, 0xb504f3330aace880ull, 0},   {0, 0x8e39d9cc42930e61ull, 0},   {0, 0xc3ef15329c13d083ull, -1},
    {0, 0xc7c5c1dcd255ebc0ull, -2},  {1, 0xe1837b9676733ae9ull, -31}, {1, 0xc7c5c1eaa538efe4ull, -2},
    {1, 0xc3ef15391edb4c05ull, -1},  {1, 0x8e39d9cf309af355ull, 0},   {1, 0xb504f33588863333ull, 0},
    {1, 0xd4db3149bdeefea2ull, 0},   {1, 0xec835e7a81bd9e2dull, 0},   {1, 0xfb14be8039623bcaull, 0},
    {1, 0xfffffffffffffffdull, 0},   {1, 0xfb14be7f31691cb7ull, 0},   {1, 0xec835e787bf05373ull, 0},
    {1, 0xd4db3146ce33a278ull, 0},   {1, 0xb504f331cbc04324ull, 0},   {1, 0x8e39d9cacb8f367full, 0},
    {1, 0xc3ef152f5ab012bfull, -1},  {1, 0xc7c5c1d5e8e3ec20ull, -2},
};
constexpr Ext kCosExt[32] = {
    {0, 0x8000000000000000ull, 1},   {0, 0xfb14be7fb565a606ull, 0},   {0, 0xec835e797ed6f8d3ull, 0},
    {0, 0xd4db314846116257ull, 0},   {0, 0xb504f333aa233b2eull, 0},   {0, 0x8e39d9ccfe15079eull, 0},
    {0, 0xc3ef15343cc5af65ull, -1},  {0, 0xc7c5c1e0470eaccaull, -2},  {1, 0xe1837b9676733ae9ull, -32},
    {1, 0xc7c5c1e730802edcull, -2},  {1, 0xc3ef15377e296d26ull, -1},  {1, 0x8e39d9ce7518fa19ull, 0},
    {1, 0xb504f334e90fe087ull, 0},   {1, 0xd4db314940a52bb9ull, 0},   {1, 0xec835e7a2b70bc65ull, 0},
    {1, 0xfb14be800d635b0bull, 0},   {1, 0xfffffffffffffffeull, 0},   {1, 0xfb14be7f5d67f0feull, 0},
    {1, 0xec835e78d23d353eull, 0},   {1, 0xd4db31474b7d98f3ull, 0},   {1, 0xb504f3326b3695d2ull, 0},
    {1, 0x8e39d9cb87112fbeull, 0},   {1, 0xc3ef1530fb61f1a1ull, -1},  {1, 0xc7c5c1d95d9cad2bull, -2},
    {0, 0xa9229cb0d8d66c2eull, -30}, {0, 0xc7c5c1ee19f13362ull, -2},  {0, 0xc3ef153abf8d2ae4ull, -1},
    {0, 0x8e39d9cfec1d072dull, 0},   {0, 0xb504f33627fc85deull, 0},   {0, 0xd4db314a3b38e352ull, 0},
    {0, 0xec835e7ad80a7ff4ull, 0},   {0, 0xfb14be806561164bull, 0},
};

int32_t ext_times_speed(const Ext& s, uint32_t k) {
    if (s.m == 0 || k == 0) return 0;
    using u128 = unsigned __int128;
    u128 n = static_cast<u128>(s.m) * static_cast<u128>(k * 0x800u);   // exact product, value = n * 2^(e-64)
    int bits = 0;
    for (u128 t = n; t != 0; t >>= 1) ++bits;
    if (bits > 53) {                                                  // fmul under _PC_53: round to nearest even
        const int drop = bits - 53;
        const u128 one = 1;
        u128 q = n >> drop;
        const u128 rem = n & ((one << drop) - 1);
        const u128 half = one << (drop - 1);
        if (rem > half || (rem == half && (q & 1) != 0)) ++q;
        n = q << drop;
    }
    const int sh = 64 - s.e;                                          // >= 63
    const u128 v = (sh >= 128) ? u128(0) : (n >> sh);                 // __ftol: toward zero
    const int32_t r = static_cast<int32_t>(static_cast<uint64_t>(v));
    return s.neg ? -r : r;
}

struct TrigTables {
    std::array<int32_t, 32 * 512> sin_t{};
    std::array<int32_t, 32 * 512> cos_t{};
    TrigTables() {
        for (uint32_t d = 0; d < 32; ++d) {
            for (uint32_t k = 0; k < 512; ++k) {
                sin_t[d * 512 + k] = ext_times_speed(kSinExt[d], k);
                cos_t[d * 512 + k] = ext_times_speed(kCosExt[d], k);
            }
        }
    }
};
const TrigTables& trig() {
    static const TrigTables t;
    return t;
}

// 0x49e160 Angle4096(p1, p2) with the original's argument order (angle4096_vec negates its first argument).
uint32_t orig_49e160(int32_t p1, int32_t p2) { return angle4096_vec(-p1, p2); }

// (v + ((v >> 31) & 0xffff)) >> 16 of a 16.16 difference (0x494fd0.c:156-158)
inline int32_t tdiv16(int32_t v) { return (v + ((v >> 31) & 0xffff)) >> 16; }

// Template +0x2f death explosion (0x77e27f)
inline int death_exp(const GameData& gd, const UnitEntity& u) {
    return (u.type < gd.units.size()) ? gd.units[u.type].death_explosion : -1;
}

// 0x4a5e80: the refinery (behaviour 4) of `side` with the fewest harvesters whose +0x58 points at it;
// first such building in list order on ties. Returns its object index or 0xffff. The counter is each
// refinery's own byte +0x37 (BuildingEntity::fire_cooldown), zeroed, counted and left there as in the binary.
}  // namespace

uint16_t orig_4a5e80_refinery(GameWorld& w, const GameData& gd, uint8_t side) {
    auto& bs = w.mission.buildings;
    auto is_ref = [&](const BuildingEntity& b) {
        return b.alive && (b.side & 7u) == side && b.type < gd.buildings.size() && gd.buildings[b.type].behavior == 4;
    };
    bool any = false;
    for (auto& b : bs) {                                              // .c:19-24 +0x37 = 0
        if (!is_ref(b)) continue;
        b.fire_cooldown = 0;
        any = true;
    }
    if (!any) return 0xffffu;
    for (const auto& u : w.mission.units) {                           // .c:26-31 +0x37 + 1 (byte)
        // the side's unit list: units in state 0x11 count too
        if ((!u.alive && !origcombat::is_dying(u)) || (u.side & 7u) != side || u.type >= gd.units.size() ||
            gd.units[u.type].behavior != 1) continue;
        const int bi = origstates::orig_4a4740_building(w, side, u.ref58);
        if (bi < 0 || gd.buildings[bs[static_cast<size_t>(bi)].type].behavior != 4) continue;
        auto& rb = bs[static_cast<size_t>(bi)];
        rb.fire_cooldown = static_cast<uint8_t>(rb.fire_cooldown + 1);
    }
    uint16_t best = 0xffffu;
    int lo = 0xff;
    for (const auto& b : bs) {                                        // .c:32-37 byte < local_5
        if (!is_ref(b)) continue;
        const int c = static_cast<uint8_t>(b.fire_cooldown);
        if (c < lo) {
            lo = c;
            best = b.obj_index;
        }
    }
    return best;
}

namespace {

// 0x421800: squared square distance of a unit (pixel / 32 / 65536 toward zero, disasm 0x421800) to (x, y).
int orig_421800_dist2(const UnitEntity& u, int x, int y) {
    auto tsq = [](int32_t v) {
        const int32_t a = (v + ((v >> 31) & 0x1f)) >> 5;
        return (a + ((a >> 31) & 0xffff)) >> 16;
    };
    const int dx = tsq(u.x_fp) - (x & 0xff), dy = tsq(u.y_fp) - (y & 0xff);
    return dx * dx + dy * dy;
}

// 0x4a60e0(&x, &y, radius): spiral search for a square with (f & 0x63f8) == 0x6000 inside [0, W-1) x [0, H-1).
bool orig_4a60e0_free_square(const GameWorld& w, uint8_t* x, uint8_t* y, uint8_t radius) {
    static constexpr int8_t kDx[4] = {-1, 0, 1, 0};                  // 0x4eb2d8 (file bytes ff 00 01 00)
    static constexpr int8_t kDy[4] = {0, 1, 0, -1};                  // 0x4eb2dc
    static constexpr uint8_t kInc[4] = {0, 1, 0, 1};                 // 0x4eb2e0
    const uint32_t lim = static_cast<uint32_t>(radius) * 2u + 2u;     // .c:23
    int ux = *x, uy = *y;
    int dir = 0;
    uint8_t len = 1, cnt = 1;
    if (lim < 2) return false;
    do {
        ux += kDx[dir];
        uy += kDy[dir];
        if (ux >= 0 && uy >= 0 && ux < w.mission.width - 1 && uy < w.mission.height - 1 &&
            (tile_word(w.mission, ux, uy) & 0x63f8u) == 0x6000u) {   // .c:31-34
            *x = static_cast<uint8_t>(ux);
            *y = static_cast<uint8_t>(uy);
            return true;
        }
        if (--cnt == 0) {                                             // .c:39-44
            cnt = static_cast<uint8_t>(len + kInc[dir]);
            dir = (dir + 1) & 3;
            len = cnt;
        }
    } while (len < lim);
    return false;
}

}  // namespace

int32_t orig_6e9840(uint32_t dir, uint32_t k) { return trig().sin_t[(dir & 31u) * 512u + (k & 511u)]; }
int32_t orig_704a98(uint32_t dir, uint32_t k) { return trig().cos_t[(dir & 31u) * 512u + (k & 511u)]; }

bool is_air(const UnitEntity& u) { return (u.uflags & 0x40u) != 0; }
bool is_worm(const GameData& gd, const UnitEntity& u) { return beh_of(gd, u) == 5; }

bool orig_4a60e0_square(const GameWorld& w, uint8_t* x, uint8_t* y, uint8_t radius) {
    return orig_4a60e0_free_square(w, x, y, radius);
}

int unit_by_index(const GameWorld& w, uint8_t side, uint16_t index) {
    if (index == 0xffffu) return -1;
    const auto& us = w.mission.units;
    for (size_t i = 0; i < us.size(); ++i) {
        const auto& u = us[i];
        if (u.obj_index == index && u.obj_pool_side == (side & 7u) && (u.alive || origcombat::is_dying(u))) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

// ---------------------------------------------------------------------------------------------
// 0x49e6b0 nearest map edge
// ---------------------------------------------------------------------------------------------
uint8_t orig_49e6b0_edge(const GameWorld& w, int* x, int* y, int extra) {
    const int W = w.mission.width, H = w.mission.height;
    const int b = static_cast<uint8_t>(extra + 4);                    // .c:17 bVar1 = param_3 + 4
    const int ux = static_cast<int16_t>(*x), uy = static_cast<int16_t>(*y);
    const uint32_t dx = static_cast<uint32_t>((W / 2 < ux) ? W - ux : ux);   // .c:18-23
    const uint32_t dy = static_cast<uint32_t>((H / 2 < uy) ? H - uy : uy);   // .c:24-30
    if (dx < dy) {                                                    // .c:31 (unsigned)
        if (W / 2 < ux) {
            *x = static_cast<int16_t>(b + W);
            return 0x18;
        }
        *x = static_cast<int16_t>(-b);
        return 8;
    }
    if (H / 2 < uy) {
        *y = static_cast<int16_t>(b + H);
        return 0;
    }
    *y = static_cast<int16_t>(-b);
    return 0x10;
}

// 0x45593e.c:130-136 (behaviour 2): the side's carryall counters +0x245c0, +0x2688c (capped at 0x20), +0x2688d.
void orig_45593e_carryall_counters(SideEconomy& ec) {
    ++ec.carryalls_free;                                              // +0x245c0
    const uint8_t n = static_cast<uint8_t>(ec.carryall_slots + 1);    // +0x2688c
    ec.carryall_slots = n;
    ++ec.carryall_live;                                               // +0x2688d
    if (n > 0x1f) ec.carryall_slots = 0x20;
}

// ---------------------------------------------------------------------------------------------
// ModelAddUnit 0x455870 -> 0x45593e
// ---------------------------------------------------------------------------------------------
int orig_455870_add_unit(GameWorld& w, const GameData& gd, uint8_t side, uint8_t type, int x, int y, int tx, int ty,
                         int ofsx, int ofsy) {
    if (type >= gd.units.size()) return -1;
    side &= 7u;
    const auto& ut = gd.units[type];
    const uint8_t beh = ut.behavior;
    auto& m = w.mission;
    const bool flyer_or_worm = (beh == 2 || beh == 8 || beh == 9 || beh == 10 || beh == 5);
    if (!flyer_or_worm) {                                             // 0x455870.c:19-31
        const int ux = x & 0xff, uy = y & 0xff;
        if (ux >= m.width || uy >= m.height) return -1;               // .c:23-26 ("outside map" error)
        const uint32_t f = m.at(ux, uy).oflags;
        if ((f & 0x10u) != 0 && (f & 7u) != side) return -1;          // .c:27-30 another side's building
    }
    if (w.side_present[side] == 0) return -1;                         // .c:32-34 +0x24250 == 0
    const uint16_t idx = origmove::orig_46bd40_alloc_index(w, side);  // .c:35 0x46bd40
    if (idx == 0xffffu) return -1;                                    // .c:39-42 "ReachedUnitLimit"

    UnitEntity u;
    u.id = m.next_entity_id++;
    u.side = side;
    u.original_side = 0;   // +0x2d: 0x45593e does not write it (0 from the zeroed slot, 0x46bdb0); only a
                           // Deviator hit sets it (0x8fc8c0.c:128)
    u.type = type;
    u.obj_index = idx;
    u.obj_pool_side = side;
    u.hp = ut.max_hp;                                                 // 0x45593e.c:41
    u.max_hp = ut.max_hp;
    u.uflags = ut.default_unit_flags;                                 // .c:42 +0x08 = template +0x38
    u.st = OrigState::Idle;                                           // .c:44-45
    u.prev_st = OrigState::None;
    u.f19 = 0;
    u.move_turn_cd = ut.turn_rate_delay;                              // .c:48 +0x1a = template +0x03
    u.turret_turn_cd = ut.turret_turn_delay;                          // .c:49 +0x1b = template +0x0f
    u.fire_cooldown = ut.rate_of_fire;                                // .c:50 +0x1c = template +0x0e
    u.stealth_fade_step = 0;                                          // .c:51-53 +0x31, +0x1e, +0x25
    u.f1e = 0;
    u.f25 = 0;
    u.inf_act20 = 0;                                                  // .c:54-55 +0x20, +0x24
    u.prone = false;
    u.corpse2f = (ut.is_infantry != 0) ? 0x32 : 10;                   // .c:56-61 +0x2f creation value
    u.smoke_timer = 0;                                                // .c:62 +0x27
    u.target_entity_id = 0;                                           // .c:65 +0x0c
    u.target_is_air = false;
    u.ticks_since_attacked = 0xff;                                    // .c:67-69 +0x2a / +0x2b / +0x2c
    u.fired_ago = 0xff;
    u.stationary_ticks = 0xff;
    u.f29 = 0;                                                        // .c:70
    u.move_speed_fp = ut.speed_fp;                                    // .c:71 +0x00 = template +0x08
    u.last_attacker_id = 0;                                           // .c:72-76 +0x32, +0x58, +0x5a, +0x30
    u.ref58 = 0xffffu;
    u.repair_pad5a = -1;
    u.last_attacker_side = 0xff;
    u.path_len74 = 0;                                                 // .c:77-79
    u.path_val76 = 0;
    u.route_mode = 0;
    u.x_fp = (static_cast<int8_t>(x) * 0x20 + 0x10 + static_cast<int8_t>(ofsx)) * 0x10000;   // .c:80
    u.flag7a = 0;
    u.wait78 = 0;
    u.z_fp = 0;                                                       // .c:83
    u.y_fp = (static_cast<int8_t>(y) * 0x20 + 0x10 + static_cast<int8_t>(ofsy)) * 0x10000;   // .c:84
    if ((x & 0xff) == (tx & 0xff) && (y & 0xff) == (ty & 0xff)) {     // .c:85-91 +0x54
        u.facing = 0;
    } else {
        u.facing = origmove::orig_45e020_dir(x & 0xff, y & 0xff, tx & 0xff, ty & 0xff);
    }
    u.bf_x = u.bt_x = static_cast<uint8_t>(x);                        // .c:92-98
    u.bf_y = u.bt_y = static_cast<uint8_t>(y);
    u.saved_goal_tx = static_cast<int16_t>(x & 0xff);
    u.saved_goal_ty = static_cast<int16_t>(y & 0xff);
    u.dest_x = static_cast<uint8_t>(tx);
    u.dest_y = static_cast<uint8_t>(ty);
    u.turret_facing = 0;                                              // .c:100-101 +0x55 / +0x56
    u.idle_turret_goal = 0;
    u.dpx_fp = u.dpy_fp = 0;                                          // .c:103-104
    u.move_steps = 0;                                                 // .c:105-107
    u.move_to_slot = 0;
    u.sub_slot = 0;
    // [bridge] our order layer / legacy fields
    u.order = UnitOrder::Idle;
    u.bridge_order = UnitOrder::Idle;
    u.guard_x_fp = u.x_fp;
    u.guard_y_fp = u.y_fp;
    auto& ec = w.economy[side];
    if (beh == 10) {                                                  // .c:115-123 (disasm 0x455b07-0x455b4d)
        u.uflags |= 0x20040u;
        u.z_fp = 0x3c0000;
        u.facing = 0;
        u.f29 = 8;
        set_state(w, gd, u, OrigState::Move);
        u.dest_x = static_cast<uint8_t>(m.width / 2);
        u.dest_y = static_cast<uint8_t>(m.height / 2);
    } else if (beh == 1) {                                            // .c:124-128 +0x245b8 harvesters, +0x58
        u.ref58 = orig_4a5e80_refinery(w, gd, side);
    } else if (beh == 2) {                                            // .c:129-152
        orig_45593e_carryall_counters(ec);
        u.z_fp = 0x3c0000;
        u.uflags |= 0x40u;
        int ex = tx & 0xff, ey = ty & 0xff;
        const uint8_t dir = orig_49e6b0_edge(w, &ex, &ey, 0);         // disasm 0x455bde-0x455be9 (param 3 = 0)
        u.turret_facing = dir;
        u.facing = dir;
        u.x_fp = static_cast<int16_t>(ex) << 21;
        u.bf_x = u.bt_x = static_cast<uint8_t>(ex);
        u.bf_y = u.bt_y = static_cast<uint8_t>(ey);
        u.saved_goal_tx = static_cast<int16_t>(ex & 0xff);
        u.saved_goal_ty = static_cast<int16_t>(ey & 0xff);
        u.y_fp = static_cast<int16_t>(ey) << 21;
        u.dest_x = static_cast<uint8_t>(x);
        u.dest_y = static_cast<uint8_t>(y);
        set_state(w, gd, u, OrigState::Move);                         // disasm 0x455c28-0x455c34
    } else if (beh == 8 || beh == 9 || beh == 15) {                   // disasm 0x455c3e-0x455c56
        u.z_fp = 0x3c0000;
        u.uflags |= 0x40u;
    }
    // disasm 0x455c59-0x455cca
    if ((x & 0xff) != (tx & 0xff) || (y & 0xff) != (ty & 0xff)) {
        if (beh != 10 && beh != 2) {
            set_state(w, gd, u, OrigState::Nudge);
            goto after_state;
        }
    }
    if (beh == 1) {
        set_state(w, gd, u, OrigState::HarvestC);
    } else if (side != w.player_side() && !w.is_multiplayer && beh != 2 && beh != 8 && beh != 10) {
        // disasm 0x455c98-0x455cc7: not the local side (DAT_00798544) and DAT_007984c4 == 0 (not a multiplayer
        // game: campaign and skirmish alike; DAT_00797e34 == 1 marks skirmish) -> SetState(3)
        set_state(w, gd, u, OrigState::AttackTarget);
    }
after_state:
    if (beh == 5) {                                                   // disasm 0x455cd2-0x455ced
        u.f25 = gd.vars.sandworm_initial_sleep;
        set_state(w, gd, u, OrigState::Worm1D);
        u.uflags |= 0x200000u;
    }
    if (beh == 12 || origcombat::template_can_cloak(gd, type)) u.uflags |= 0x10u;   // .c:247-256
    // .c:186-246 tile data of ground units: written by the orig_map registry on the next sync (done
    // below); infantry take the highest free sub-slot 4..0 of the square (bits 0x200..0x20).
    const bool ground = !(beh == 2 || beh == 8 || beh == 9 || beh == 10 || beh == 5);
    if (ground && ut.is_infantry != 0) {
        const uint32_t f = tile_word(m, u.bf_x, u.bf_y);
        uint32_t bit = 0x200;
        uint8_t slot = 4;
        bool found = false;
        while (bit >= 0x20) {
            if ((f & bit) == 0) { found = true; break; }
            bit >>= 1;
            --slot;
        }
        if (found) {                                                  // .c:228-245
            u.move_to_slot = slot;
            u.sub_slot = slot;
            u.x_fp += (kInfSubSlotX[slot] - 0x10) * 0x10000;
            u.y_fp += (kInfSubSlotY[slot] - 0x10) * 0x10000;
            u.guard_x_fp = u.x_fp;
            u.guard_y_fp = u.y_fp;
        }
    }
    ++w.side_units_built[side];                                       // .c:38-40 +0x24780 / +0x24788 (our stats)
    if (type < 60) ++w.type_stats.units_built[side][type];            // .c:40-41 +0x24788[type] (roadmap 9b)
    ++w.side_units_total[side];
    m.units.push_back(u);
    const int ni = static_cast<int>(m.units.size()) - 1;
    if (ground) {
        // the original tile bits (registry)
        origmap::orig_sync_objects(w, gd);                            // (0x455870 reveals nothing: 0x44cff0 does)
    }
    return ni;
}

// ---------------------------------------------------------------------------------------------
// 0x4954b0 TurnAircraft (+0x54 towards dir, delay +0x1a = template +0x03)
// ---------------------------------------------------------------------------------------------
bool orig_4954b0_turn(UnitEntity& u, uint8_t dir, const GameData& gd) {
    const uint8_t b1 = u.facing;
    if (dir == b1) return true;                                       // .c:21-23
    if (u.move_turn_cd != 0) {                                        // .c:24-28
        --u.move_turn_cd;
        return false;
    }
    u.move_turn_cd = (u.type < gd.units.size()) ? gd.units[u.type].turn_rate_delay : 0;   // .c:29
    const int i4 = (static_cast<int>(dir) - static_cast<int>(b1)) + 0x20;   // .c:30-33
    const int i5 = (static_cast<int>(b1) - static_cast<int>(dir)) + 0x20;
    auto mag = [](int v) {
        const uint8_t s = static_cast<uint8_t>(v >> 31);
        return static_cast<uint8_t>(((((static_cast<uint8_t>(v) ^ s) - s) & 0x1f) ^ s) - s);
    };
    if (mag(i4) < mag(i5)) {
        u.facing = static_cast<uint8_t>((b1 + 1) & 0x1f);             // .c:34-36
        return false;
    }
    u.facing = static_cast<uint8_t>((b1 - 1) & 0x1f);                 // .c:38-39
    return false;
}

// ---------------------------------------------------------------------------------------------
// 0x494fd0 MoveAirUnit
// ---------------------------------------------------------------------------------------------
bool orig_494fd0_move_air(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui, bool cruise) {
    (void)audio;
    UnitEntity& u = U(w, ui);
    const auto& ut = gd.units[u.type];
    const int W = w.mission.width, H = w.mission.height;
    uint32_t speed = static_cast<uint32_t>(u.move_speed_fp);          // .c:32 local_20 = +0x00
    bool no_turn = false;                                             // bVar3
    if (u.st == OrigState::Dying) {                                   // .c:33-35
        no_turn = true;
    } else if (cruise) {                                              // .c:37-41
        speed = static_cast<uint32_t>(ut.speed_fp);
    } else {
        const uint8_t beh = ut.behavior;
        if (beh == 9 || beh == 15) {                                  // .c:43-63 wing beat (+0x25 / +0x1e / +0x24)
            if (u.f25 == 0) {
                u.f25 = 4;
                const uint8_t b = u.f1e;
                if (!u.prone) {
                    if (b < 2) {
                        u.f1e = static_cast<uint8_t>(b + 1);
                    } else {
                        u.prone = true;
                        u.f25 = 0x14;
                    }
                } else if (b == 0) {
                    u.prone = false;
                } else {
                    u.f1e = static_cast<uint8_t>(b - 1);
                }
            } else {
                --u.f25;
            }
        }
        // .c:64-71: off the map. blockTo bytes are unsigned, so "< -4" never holds and a square left of /
        // above the map (byte 0xff) counts as >= W + 4 at once; needs +0x08 & 0x800 and 0x4000.
        if ((W + 4 <= static_cast<int>(u.bt_x) || H + 4 <= static_cast<int>(u.bt_y)) &&
            (u.uflags & 0x800u) != 0 && (u.uflags & 0x4000u) != 0) {
            enter_dying(w, gd, u);
            return true;
        }
        const int32_t tcx = static_cast<int32_t>(u.dest_x) * 0x200000 + 0x100000;   // .c:73-74
        const int32_t tcy = static_cast<int32_t>(u.dest_y) * 0x200000 + 0x100000;
        const int tsx = tcx >> 21, tsy = tcy >> 21;                   // .c:75-76
        if (beh != 9) {                                               // .c:77-110 alignment inside the square
            const int pxx = px(u.x_fp);
            const int sgx = (u.x_fp + ((u.x_fp >> 31) & 0xffff)) >> 31;   // uVar10 (0 / -1)
            if (tsx == sq(pxx)) {
                const int pyy = px(u.y_fp);
                if (tsy == sq(pyy)) {
                    bool r = false;
                    const int hx = (pxx - sgx) >> 1;                  // .c:86 toward zero
                    const int gx = static_cast<int>(static_cast<uint32_t>(tcx >> 16) / 2u);
                    if (hx < gx) {
                        u.x_fp += 0x10000;
                        r = true;
                    } else if (hx > gx) {
                        u.x_fp -= 0x10000;
                        r = true;
                    }
                    const int hy = pyy / 2;                           // .c:99
                    const int gy = static_cast<int>(static_cast<uint32_t>(tcy >> 16) / 2u);
                    if (hy < gy) {
                        u.y_fp += 0x10000;
                        return true;
                    }
                    if (gy < hy) {
                        r = true;
                        u.y_fp -= 0x10000;
                    }
                    return r;
                }
            }
        }
        // .c:111-118 squared distance in squares
        const int pyy = px(u.y_fp), pxx = px(u.x_fp);
        const int ddy = tsy - sq(pyy), ddx = tsx - sq(pxx);
        const int d2 = ddy * ddy + ddx * ddx;
        // .c:119-129 + disasm 0x495266-0x4952a7: slow down near the goal; __ftol(speed * 0.95) under _PC_53
        // equals speed * 19 / 20 exactly for every speed up to 0x800000 (checked exhaustively).
        if ((u.uflags & 0x10000u) == 0 && (u.uflags & 0xb00u) != 0 && d2 < 0x11) {
            speed = (speed < 0x10001u) ? 0x10000u
                                       : static_cast<uint32_t>((static_cast<uint64_t>(speed) * 19u) / 20u);
        } else {
            speed = static_cast<uint32_t>(ut.speed_fp);
        }
        no_turn = false;
        if (beh == 9) {                                               // .c:130-142 ornithopter bombs
            if (d2 < 0x20) {
                if (d2 < 0x10 && (w.tick & 7u) == 0 && u.f29 != 0) {
                    // 0x456a30(side, template +0x0c, 0, index, x, y, x, y, 0xffff, -1)
                    if (ut.primary_weapon >= 0) {
                        w.spawn_bullet(u.side & 7u, ut.primary_weapon, pxx << 16, pyy << 16, pxx << 16, pyy << 16, 0, false,
                                       gd, 0, u.z_fp, u.id);
                    }
                    --U(w, ui).f29;
                }
                no_turn = true;
            }
            UnitEntity& v = U(w, ui);
            if (v.f29 == 0) {                                         // .c:139-142
                no_turn = true;
                v.uflags |= 0x4000u;
            }
        }
        UnitEntity& v = U(w, ui);
        // .c:143-148: 0x400 cleared while the pixel square shares a column or row with the goal
        if (tsx == sq(px(v.x_fp)) || tsy == sq(px(v.y_fp))) v.uflags &= ~0x400u;
        // .c:149-153 + disasm 0x4953a8-0x4953b6: +0x55 = Angle4096(x - gx, gy - y) >> 7 (no rounding)
        const uint32_t a = orig_49e160(tdiv16(v.x_fp - tcx), tdiv16(tcy - v.y_fp));
        v.turret_facing = static_cast<uint8_t>((static_cast<int32_t>(a) + ((static_cast<int32_t>(a) >> 31) & 0x7f)) >> 7);
        v.uflags |= 0x400u;
    }
    UnitEntity& v = U(w, ui);
    v.move_speed_fp = static_cast<int32_t>(speed);                    // .c:156 0x4954a0
    if (!no_turn) orig_4954b0_turn(v, v.turret_facing, gd);           // .c:157-159
    const uint32_t k = (static_cast<uint32_t>(v.move_speed_fp) & 0x7ffffffu) >> 11;   // .c:160
    v.x_fp += orig_6e9840(v.facing, k);                               // .c:161-163
    v.y_fp -= orig_704a98(v.facing, k);
    const int ox = v.bt_x, oy = v.bt_y;
    const int nx = sq(px(v.x_fp)), ny = sq(px(v.y_fp));               // .c:166-169
    v.bt_x = v.bf_x = static_cast<uint8_t>(nx);
    v.bt_y = v.bf_y = static_cast<uint8_t>(ny);
    origmap::orig_air_moved(w, v, ox, oy);                            // .c:164-165 0x49f330(old) / .c:174 0x49f370(new)
    v.move_steps = 0;                                                 // .c:175 +0x4f
    // (aircraft reveal nothing: 0x44cff0 walks the ground list +8 only)
    return true;
}

// ---------------------------------------------------------------------------------------------
// 0x494cd0 Death Hand missile
// ---------------------------------------------------------------------------------------------
bool orig_494cd0_death_hand(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity& u = U(w, ui);
    const uint8_t side = u.side & 7u;
    if ((u.uflags & 0x200000u) != 0) {                                // disasm 0x494cde-0x494d0e launch delay
        if (u.f29 == 0) {
            u.uflags &= 0xffdfffffu;
            return true;
        }
        --u.f29;
        return true;
    }
    // disasm 0x494d0f-0x494d4c: trail explosion 0x6d6115 at the missile (with its altitude)
    explosion(w, gd, nullptr, gd.special_indices.exp_dhm, side, px(u.x_fp), px(u.y_fp), u.z_fp, 0);
    UnitEntity& v = U(w, ui);
    // disasm 0x494d54-0x494d89: move along +0x54 with the unit's own speed (+0x00)
    const uint32_t k = (static_cast<uint32_t>(v.move_speed_fp) & 0x7ffffffu) >> 11;
    v.x_fp += orig_6e9840(v.facing, k);
    v.y_fp -= orig_704a98(v.facing, k);
    if (v.facing == 0) {
        // disasm 0x494d90-0x494dc6: (y / 32) / 65536 toward zero < -2 -> turn south over the goal column
        const int32_t a32 = (v.y_fp + ((v.y_fp >> 31) & 0x1f)) >> 5;
        const int32_t ty = (a32 + ((a32 >> 31) & 0xffff)) >> 16;
        if (ty < -2) {
            v.facing = 0x10;
            v.x_fp = static_cast<int32_t>(static_cast<uint32_t>(v.dest_x) << 21);   // square's left edge
            return true;
        }
        return true;
    }
    // disasm 0x494dc7-0x494ddd: y >= goal square top edge and not yet exploded (+0x08 & 0x8000)
    if (v.y_fp < static_cast<int32_t>(static_cast<uint32_t>(v.dest_y) * 0x200000u) || (v.uflags & 0x8000u) != 0) return true;
    v.uflags |= 0x8000u;
    const int x = px(v.x_fp), y = px(v.y_fp);
    const int32_t z = v.z_fp;
    // .c:56-68: template death explosion and 0x6d6116, flags 0x1000 (velocity of the missile: presentation)
    explosion(w, gd, audio, death_exp(gd, v), side, x, y, z, 0x1000u);
    explosion(w, gd, audio, gd.special_indices.exp_deathhand, side, x, y, z, 0x1000u);
    const int weapon = (U(w, ui).type < gd.units.size()) ? gd.units[U(w, ui).type].primary_weapon : -1;
    const int shooter = U(w, ui).id;
    // .c:69-87: 40 bomblets from the missile's own position; 3 sim_rand each, one more when created
    for (int n = 0; n < 0x28; ++n) {
        const uint8_t r1 = static_cast<uint8_t>(w.sim_rand());        // 0x5b0
        const uint8_t r2 = static_cast<uint8_t>(w.sim_rand());        // 0x5b1
        const uint8_t r3 = static_cast<uint8_t>(w.sim_rand());        // 0x5b2
        const uint32_t dir = r1 & 0x1fu;
        const int tx = orig_6e9840(dir, r3) + x;                      // table value added to pixels (.c:77-79)
        const int ty = orig_704a98(dir, r3) + y;
        const uint16_t tx16 = static_cast<uint16_t>(tx);              // 0x456a30 takes 16-bit squares/pixels
        const uint16_t ty16 = static_cast<uint16_t>(ty);
        int bidx = -1;
        if (weapon >= 0) {
            bidx = w.spawn_bullet(side, weapon, x << 16, y << 16, static_cast<int32_t>(tx16) << 16,
                                  static_cast<int32_t>(ty16) << 16, 0, false, gd, static_cast<uint16_t>(r2 & 7u), 0x3C0000,
                                  shooter);
        }
        if (bidx >= 0 && bidx < static_cast<int>(w.projectiles.size())) {
            auto& bp = w.projectiles[static_cast<size_t>(bidx)];
            // [kept from the 0x456a30 port] 32-bit wrapped velocity towards the 16-bit target
            const int32_t dx = static_cast<int32_t>(tx16) - x;
            const int32_t dy = static_cast<int32_t>(ty16) - y;
            const int32_t dist = static_cast<int32_t>(
                isqrt64(static_cast<uint64_t>(static_cast<int64_t>(dx) * dx + static_cast<int64_t>(dy) * dy)));
            bp.vx_fp = (dist > 0) ? (static_cast<int32_t>(static_cast<uint32_t>(0x60000) * static_cast<uint32_t>(dx)) / dist) : 0;
            bp.vy_fp = (dist > 0) ? (static_cast<int32_t>(static_cast<uint32_t>(0x60000) * static_cast<uint32_t>(dy)) / dist) : 0;
            bp.vz_fp = static_cast<int32_t>(w.sim_rand() & 0xffffu);  // .c:82-85 0x5be -> bullet +0x34
        }
    }
    return false;
}

// ---------------------------------------------------------------------------------------------
// Carryall queue (CSide +0x2660c)
// ---------------------------------------------------------------------------------------------
namespace {

// 0x46ce70(carryall, k): is this carryall the nearest idle free carryall to the entry's pickup?
bool orig_46ce70_nearest(const GameWorld& w, const GameData& gd, const UnitEntity& c, int k) {
    const auto& e = w.economy[c.side & 7u].carryall_queue[static_cast<size_t>(k)];
    const int d = orig_421800_dist2(c, e.from_x, e.from_y);           // .c:19-21
    for (const auto& o : w.mission.units) {                           // .c:23-29 the side list
        if ((o.side & 7u) != (c.side & 7u) || !(o.alive || origcombat::is_dying(o))) continue;
        if (beh_of(gd, o) == 2 && o.st == OrigState::Idle && (o.uflags & 0x800u) == 0 &&
            orig_421800_dist2(o, e.from_x, e.from_y) < d) {
            return false;
        }
    }
    return true;
}

// 0x46ce00 GetCarryallJob
int orig_46ce00_job(const GameWorld& w, const GameData& gd, const UnitEntity& c) {
    const auto& ec = w.economy[c.side & 7u];
    if (ec.carryall_slots == 0) return -1;                            // .c:21-23
    for (int k = 0; k < ec.carryall_slots; ++k) {                     // .c:24-31
        if (ec.carryall_queue[static_cast<size_t>(k)].status == 1 && orig_46ce70_nearest(w, gd, c, k)) return k;
    }
    return -1;
}

int unit_id_by_index(const GameWorld& w, uint8_t side, uint16_t index) {
    const int i = unit_by_index(w, side, index);
    return i >= 0 ? w.mission.units[static_cast<size_t>(i)].id : 0;
}

}  // namespace

int orig_8daa40_free_slot(const GameWorld& w, const GameData& gd, const UnitEntity& u) {
    if (u.type >= gd.units.size() || gd.units[u.type].raw[0xad] != 0) return -1;   // .c:9 template +0xad
    if (u.st == OrigState::WaitCarryall) return 0;                    // .c:10-12
    const auto& ec = w.economy[u.side & 7u];
    if (ec.carryalls_free != 0 && ec.carryall_slots != 0) {           // .c:13-21
        for (int k = 0; k != ec.carryall_slots; ++k) {
            if (ec.carryall_queue[static_cast<size_t>(k)].status == 0) return k;
        }
    }
    return -1;
}

bool orig_46cd00_add_to_queue(GameWorld& w, const UnitEntity& u, int slot, uint8_t prio, uint8_t state) {
    auto& ec = w.economy[u.side & 7u];
    if (slot < 0 || slot > 0x1f) return false;                        // .c:20-22 (log)
    for (int k = 0; k < ec.carryall_slots; ++k) {                     // .c:23-34
        auto& e = ec.carryall_queue[static_cast<size_t>(k)];
        if (e.unit_index == u.obj_index && e.status != 0) {
            if (e.status != 1) return false;
            e.status = 0;
        }
    }
    auto& e = ec.carryall_queue[static_cast<size_t>(slot)];           // .c:35-46
    e.status = 1;
    e.state = state;
    e.wait = 0;
    e.from_x = u.bf_x;
    e.from_y = u.bf_y;
    e.to_x = u.dest_x;
    e.to_y = u.dest_y;
    e.unit_index = u.obj_index;
    e.prio = prio;
    return true;
}

void orig_46d180_update_queue(GameWorld& w, const GameData& gd, uint8_t side) {
    auto& ec = w.economy[side & 7u];
    const uint8_t len = ec.carryall_slots;
    if (ec.carryall_live < len && len > 0 && ec.carryall_queue[static_cast<size_t>(len - 1)].status == 0) {   // .c:21-25
        ec.carryall_slots = static_cast<uint8_t>(len - 1);
    }
    for (int k = 0; k < ec.carryall_slots; ++k) {                     // .c:26-56
        auto& e = ec.carryall_queue[static_cast<size_t>(k)];
        if (e.status == 3) e.status = 0;
        if (e.status == 0) continue;
        const int ui = unit_by_index(w, side & 7u, e.unit_index);
        // a freed slot holds state 1 (0x458e90.c:79 writes +0x10 = 1 on removal)
        const uint32_t st = (ui >= 0) ? w.mission.units[static_cast<size_t>(ui)].st : 1u;
        if (st == OrigState::Dying) {                                 // .c:38-42
            e.status = 3;
            set_state(w, gd, w.mission.units[static_cast<size_t>(ui)], static_cast<uint8_t>(e.state));
        } else if (st != OrigState::WaitCarryall && st != OrigState::Carried) {
            e.status = 3;                                             // .c:43-45
        }
        if (e.status == 1 || e.status == 2) {                         // .c:46-53
            ++e.wait;
            if (e.wait > 0x4f) {
                if (ui >= 0) set_state(w, gd, w.mission.units[static_cast<size_t>(ui)], static_cast<uint8_t>(e.state));
                e.status = 3;
            }
        }
    }
}

bool orig_unit_has_pickup(const GameWorld& w, const UnitEntity& u) {
    const auto& ec = w.economy[u.side & 7u];
    for (int k = 0; k < ec.carryall_slots; ++k) {                     // 0x497b90.c:1117-1132
        const auto& e = ec.carryall_queue[static_cast<size_t>(k)];
        if (e.unit_index == u.obj_index && e.status != 0 && e.from_x == u.bf_x && e.from_y == u.bf_y) return true;
    }
    return false;
}

void orig_49cde0_air_part(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity& u = U(w, ui);
    if (!u.alive) return;
    const uint8_t side = u.side & 7u;
    if ((u.uflags & 0x40u) == 0) {                                    // 0x49cde0.c:30-35
        if ((u.uflags & 0x100u) != 0) u.uflags |= 0x400000u;          // killed while carried
    }
    // .c:36-39: a carryall carrying a unit kills its passenger too
    if ((u.uflags & 0x140u) == 0x140u && beh_of(gd, u) == 2 && u.target_entity_id != 0) {
        for (size_t i = 0; i < w.mission.units.size(); ++i) {
            if (w.mission.units[i].alive && w.mission.units[i].id == u.target_entity_id) {
                w.kill_unit(w.mission.units[i], 0xff, -1, false, gd, audio);
                break;
            }
        }
    }
    UnitEntity& v = U(w, ui);
    if (beh_of(gd, v) == 2) {                                         // .c:46-68 the carryall's job is given back
        auto& ec = w.economy[side];
        for (int k = 0; k < ec.carryall_slots; ++k) {
            auto& e = ec.carryall_queue[static_cast<size_t>(k)];
            if (e.status == 2 && e.carryall_index == v.obj_index) {
                const int pi = unit_by_index(w, side, e.unit_index);
                if (pi >= 0) set_state(w, gd, w.mission.units[static_cast<size_t>(pi)], static_cast<uint8_t>(e.state));
                e.status = 3;
            }
        }
    }
}

void orig_458e90_on_removed(GameWorld& w, const GameData& gd, const UnitEntity& u) {
    auto& ec = w.economy[u.side & 7u];
    const uint8_t beh = beh_of(gd, u);
    if (beh == 2) {                                                   // 0x458e90.c:66-75
        if ((u.uflags & 0x800u) == 0 && ec.carryalls_free > 0) --ec.carryalls_free;
        if (ec.carryall_live > 0) --ec.carryall_live;
    }
}

// ---------------------------------------------------------------------------------------------
// UpdateUnit 0x497b90 aircraft parts
// ---------------------------------------------------------------------------------------------
bool orig_497b90_state2_carrier(GameWorld& w, const GameData& gd, int ui) {
    UnitEntity& u = U(w, ui);
    const uint8_t beh = beh_of(gd, u);
    if (beh != 2 && beh != 8) return false;
    auto& ec = w.economy[u.side & 7u];
    const uint32_t f = u.uflags;
    if ((f & 0x800u) == 0) {
        if ((f & 0x100u) == 0) {
            if ((f & 0x200u) == 0) {
                const int job = orig_46ce00_job(w, gd, u);            // .c:302
                if (job == -1) {
                    if (phase(w, u)) u.turret_facing = static_cast<uint8_t>((u.turret_facing + 1u) & 0x1fu);   // .c:304-306
                    orig_494fd0_move_air(w, gd, nullptr, ui, true);   // .c:307
                } else {
                    auto& e = ec.carryall_queue[static_cast<size_t>(job)];   // .c:309-319
                    u.dest_x = e.from_x;
                    u.dest_y = e.from_y;
                    u.target_entity_id = unit_id_by_index(w, u.side & 7u, e.unit_index);
                    u.target_is_air = false;
                    u.carry_state26 = static_cast<uint8_t>(e.state);
                    u.f29 = static_cast<uint8_t>(job);
                    e.status = 2;
                    e.carryall_index = u.obj_index;
                    set_state(w, gd, u, OrigState::Move);
                    u.uflags |= 0x200u;
                }
            } else {
                set_state(w, gd, u, OrigState::CarryallOps);           // .c:321-323
            }
        } else {
            const auto& e = ec.carryall_queue[static_cast<size_t>(static_cast<int8_t>(u.f29)) & 31u];   // .c:326-337
            if (u.bt_x == e.to_x && u.bt_y == e.to_y) {
                set_state(w, gd, u, OrigState::CarryallOps);
            } else {
                u.uflags &= ~0x200u;
                u.dest_x = e.to_x;
                u.dest_y = e.to_y;
                set_state(w, gd, u, OrigState::Move);
            }
        }
    } else {
        if ((f & 0x100u) != 0 && (f & 0x4000u) == 0) {                // .c:340-347
            if (u.bt_x == u.dest_x && u.bt_y == u.dest_y) set_state(w, gd, u, OrigState::CarryallOps);
            else set_state(w, gd, u, OrigState::Move);                // LAB_004991a3
            return true;                                              // both paths `break` out of state 2
        }
        if ((f & 0x200u) == 0) {                                      // .c:348-358 leave the map
            int ex = u.bt_x, ey = u.bt_y;
            orig_49e6b0_edge(w, &ex, &ey, 0);
            u.dest_x = static_cast<uint8_t>(ex);
            u.dest_y = static_cast<uint8_t>(ey);
            set_state(w, gd, u, OrigState::Move);
        }
    }
    return false;
}

namespace {

// state 7 of an aircraft (.c:477-525)
void state7_air(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity& u = U(w, ui);
    const uint32_t f = u.uflags;
    if ((f & 0x20000u) != 0) {                                        // .c:479-486
        if (!orig_494cd0_death_hand(w, gd, audio, ui)) enter_dying(w, gd, U(w, ui));
        return;
    }
    // .c:502-506: a frigate (behaviour 8) carrying (+0x08 & 0x100) sets the primary starport's +0x28 |= 0x20
    if (u.type < gd.units.size() && gd.units[u.type].behavior == 8 && (f & 0x100u) != 0) {
        const int sp = origbldg::primary_building(w, gd, u.side & 7u, 13);   // +0x260a6
        if (sp >= 0) w.mission.buildings[static_cast<size_t>(sp)].bflags |= origbldg::kFAnim2Once;
    }
    if ((f & 0x200u) != 0) {                                          // .c:507-517
        const auto& e = w.economy[u.side & 7u].carryall_queue[static_cast<size_t>(static_cast<int8_t>(u.f29)) & 31u];
        if (e.status == 3 && (f & 0x100u) == 0) {
            u.uflags &= ~0x200u;
            set_state(w, gd, u, OrigState::Idle);
            return;
        }
    }
    if (!orig_494fd0_move_air(w, gd, audio, ui, false)) set_state(w, gd, U(w, ui), OrigState::Idle);   // .c:518-524
}

// The primary starport of the side (+0x260a6), -1 = 0xffff.
int starport_of(const GameWorld& w, const GameData& gd, uint8_t side) {
    return origbldg::primary_building(w, gd, side, 13);
}

// (x_fp >> 21) + 1, (y_fp >> 21) - 2 of the starport (0x497b90.c:1270-1281, 0x46def0.c:135-143)
void starport_pad(const GameData& gd, const BuildingEntity& b, int* x, int* y) {
    const int bx = b.tile_x * 32;
    const int by = b.tile_y * 32 + static_cast<int>(gd.buildings[b.type].y_pixel_offset);
    *x = sq(bx) + 1;
    *y = sq(by) - 2;
}

// state 0x15 (.c:1156-1337)
void state15(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity* u = &U(w, ui);
    const uint8_t side = u->side & 7u;
    auto& ec = w.economy[side];
    const uint8_t beh = beh_of(gd, *u);
    if ((u->uflags & 0x800u) == 0) {
        auto& e = ec.carryall_queue[static_cast<size_t>(static_cast<int8_t>(u->f29)) & 31u];
        if (e.status == 3 && (u->uflags & 0x100u) == 0) {             // .c:1159-1163
            u->uflags &= ~0x200u;
            set_state(w, gd, *u, OrigState::Ascend);
            return;
        }
        if ((u->uflags & 0x100u) != 0) {                              // .c:1168-1179 drop square still usable?
            if (!origmove::orig_8d9e20_can_use(w, gd, u->dest_x, u->dest_y, ui, 0) && (u->uflags & 0x800u) == 0) {
                orig_4a60e0_free_square(w, &u->dest_x, &u->dest_y, 8);
                e.to_x = u->dest_x;
                e.to_y = u->dest_y;
                set_state(w, gd, *u, OrigState::Ascend);
                return;
            }
        }
        if (u->z_fp == 0x3c0000 && (u->uflags & 0x100u) == 0) {       // .c:1180-1186 face the passenger
            const int ti = [&]() {
                for (size_t i = 0; i < w.mission.units.size(); ++i)
                    if (w.mission.units[i].alive && w.mission.units[i].id == u->target_entity_id) return static_cast<int>(i);
                return -1;
            }();
            const uint8_t tf = (ti >= 0) ? w.mission.units[static_cast<size_t>(ti)].facing : uint8_t(0);
            if (!orig_4954b0_turn(*u, tf, gd)) return;
        }
        if (u->z_fp >= 0xa0001) {                                     // .c:1332-1335 descend
            u->z_fp -= 0x10000;
            return;
        }
        if ((u->uflags & 0x800u) != 0) return;
        int ti = -1;
        for (size_t i = 0; i < w.mission.units.size(); ++i) {
            if (w.mission.units[i].alive && w.mission.units[i].id == u->target_entity_id) { ti = static_cast<int>(i); break; }
        }
        if ((u->uflags & 0x100u) != 0) {
            // drop (.c:1188-1199, disasm 0x498800-0x498939)
            if (ti >= 0) {
                UnitEntity& t = U(w, ti);
                t.uflags &= ~0x100u;
                t.airlifted = false;
                t.z_fp = 0;
                set_state(w, gd, t, u->carry_state26);
                // 0x8d7660 -> 0x8d5780(unit, side): crate under the dropped unit
                w.check_crate_pickup_for_unit(static_cast<size_t>(ti), gd, audio, true, t.bf_x, t.bf_y);
                // disasm 0x49886b-0x49890b: the dropped unit's tile bits (orig_map registry: carried -> ground)
                origmap::orig_sync_objects(w, gd);
                UnitEntity& t2 = U(w, ti);
                if (t2.alive) origstates::sync_order(w, gd, t2);
            }
            u = &U(w, ui);
            ec.carryall_queue[static_cast<size_t>(u->f29) & 31u].status = 0;   // disasm 0x498912-0x49891d
            u->uflags &= ~0x100u;
            set_state(w, gd, *u, OrigState::Ascend);
            return;
        }
        // pickup (.c:1200-1248, disasm 0x49893e-0x498ab7)
        if (ti >= 0 && (U(w, ti).uflags & 0x100u) == 0 && U(w, ti).st == OrigState::WaitCarryall) {
            UnitEntity& t = U(w, ti);
            u->uflags = (u->uflags & 0xfbffffffu) | 0x100u;
            t.f19 = 0;
            t.uflags |= 0x100u;
            t.airlifted = true;
            t.selected = false;
            set_state(w, gd, t, OrigState::Carried);
            w.release_unit_tile_claims(t, gd);                        // [bridge] our older step fields
            origmap::orig_sync_objects(w, gd);                        // .c:1219-1231 blockFrom unmarked
            u = &U(w, ui);
            ec.carryall_queue[static_cast<size_t>(u->f29) & 31u].status = 4;
            set_state(w, gd, *u, OrigState::Ascend);
        } else {
            u->uflags = (u->uflags & ~0x200u) | 0x4000u;              // .c:1249-1253
            set_state(w, gd, *u, OrigState::Ascend);
        }
        return;
    }
    // ---- delivery carriers (+0x08 & 0x800) ----
    if (beh == 8) {                                                   // .c:1258-1290 frigate
        const int spi = starport_of(w, gd, side);
        if (spi < 0 && (u->uflags & 0x4000u) == 0) {
            u->uflags = (u->uflags & ~0x200u) | 0x4000u;
            u->move_speed_fp = gd.units[u->type].speed_fp;
            set_state(w, gd, *u, OrigState::Ascend);
            return;
        }
        if (spi >= 0 && (u->uflags & 0x4000u) == 0) {
            int sx = 0, sy = 0;
            starport_pad(gd, w.mission.buildings[static_cast<size_t>(spi)], &sx, &sy);
            if (static_cast<uint8_t>(sx) != u->bt_x || static_cast<uint8_t>(sy) != u->bt_y) {
                set_state(w, gd, *u, OrigState::Ascend);
                u->move_speed_fp = gd.units[u->type].speed_fp;
                u->dest_x = static_cast<uint8_t>(sx);
                u->dest_y = static_cast<uint8_t>(sy);
                return;
            }
        }
    }
    if (u->z_fp == 0xa0000 || beh != 2 || origmove::orig_8d9e20_can_use(w, gd, u->dest_x, u->dest_y, ui, 0)) {   // .c:1291-1294
        if (u->z_fp >= 0xa0001) {                                     // .c:1325-1328
            u->z_fp -= 0x10000;
            return;
        }
        if (!orig_8dc590_unload(w, gd, audio, ui)) {                  // .c:1295-1324
            u = &U(w, ui);
            if (beh_of(gd, *u) == 8) {
                ec.frigate_inbound = 0;                               // +0x262a5
                ec.starport_basket_cost = 0;                          // 0x46eaf0
            }
            set_state(w, gd, *u, OrigState::Ascend);
            u->uflags = (u->uflags & 0xfffffcffu) | 0x4000u;
            // .c:1307-1322: an AI side marks the AI group of the delivery (+0x4c |= 1, +0x53 = record +0x36)
            origai::orig_497b90_delivery_done(w, side, u->stationary_ticks);   // carrier +0x2c = record index
        }
        return;
    }
    orig_4a60e0_free_square(w, &u->dest_x, &u->dest_y, 8);           // .c:1329-1331
    set_state(w, gd, *u, OrigState::Ascend);
}

}  // namespace

bool orig_dispatch_air_state(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity& u = U(w, ui);
    switch (u.st) {
        case OrigState::Move:
            if (!is_air(u)) return false;
            state7_air(w, gd, audio, ui);
            return true;
        case OrigState::Carried:                                      // .c:1151-1152
            return true;
        case OrigState::CarryallOps:
            state15(w, gd, audio, ui);
            return true;
        case OrigState::Ascend:                                       // .c:1338-1343
            if (u.z_fp < 0x3c0000) {
                u.z_fp += 0x10000;
            } else {
                set_state(w, gd, u, OrigState::Idle);                 // LAB_004997bc
            }
            return true;
        case OrigState::Worm1B: {                                     // .c:1637-1756
            const auto& ut = gd.units[u.type];
            if (u.hp < static_cast<int32_t>(static_cast<uint32_t>(ut.max_hp) >> 1)) {   // .c:1638-1643
                set_state(w, gd, u, OrigState::Worm1D);
                u.f25 = gd.vars.sandworm_shot_sleep;
                return true;
            }
            const int r = origmove::orig_494260_move_unit(w, gd, audio, ui);
            UnitEntity& v = U(w, ui);
            if (r == 0) {
                uint8_t vs = 0;
                const int vi = origmove::orig_4a5270_unit_on_tile(w, gd, static_cast<uint32_t>(v.bf_x) << 5,
                                                                  static_cast<uint32_t>(v.bf_y) << 5, &vs);
                if (vi < 0 || gd.units[U(w, vi).type].is_infantry != 0) {   // .c:1647-1652
                    v.uflags &= ~4u;
                    v.f25 = 0;
                    set_state(w, gd, v, OrigState::Worm1C);
                    return true;
                }
                // .c:1653-1688: the victim enters state 0x11 directly (no KillUnit: no death weapon / rand)
                UnitEntity& victim = U(w, vi);
                const uint8_t vside = victim.side & 7u;
                const bool local = (vside == w.player_side());
                enter_dying(w, gd, victim);
                ++w.side_casualties[vside];                           // .c:1657-1661 +0x24a08 / +0x24a10[type]
                if (victim.type < 160) ++w.type_stats.units_lost[vside][victim.type];
                UnitEntity& wm = U(w, ui);
                wm.f25 = 0x32;
                wm.uflags &= ~4u;
                set_state(w, gd, wm, OrigState::Worm1C);
                if (local) w.play_eva_voice("WATTK", audio);          // .c:1670-1676 H/O/S_WORMATTACK (ai_wattk, forced)
                const int x = px(wm.x_fp), y = px(wm.y_fp);
                const int de = death_exp(gd, wm);
                explosion(w, gd, audio, de, wm.side & 7u, x, y, 0, 0);   // .c:1680-1682
                if (de >= 0) explosion(w, gd, audio, de + 1, U(w, ui).side & 7u, x, y, 0, 0);   // .c:1683-1687
                UnitEntity& wm2 = U(w, ui);
                wm2.f29 = static_cast<uint8_t>(wm2.f29 + 1);          // .c:1688
                return true;
            }
            if (v.route_mode == 0) {                                  // .c:1691-1730
                if ((v.uflags & 4u) == 0 &&
                    (v.move_half_steps == 0 ||
                     static_cast<uint32_t>(static_cast<uint8_t>(v.move_steps)) < static_cast<uint32_t>(v.move_half_steps) * 2u)) {
                    orig_45d730_worm_trail(w, px(v.x_fp), px(v.y_fp));
                    const uint32_t r1 = w.sim_rand();                 // 0x1747
                    if (r1 % 0x50u == 0) {
                        const uint32_t r2 = w.sim_rand();             // 0x1749
                        UnitEntity& v2 = U(w, ui);
                        const int e = gd.special_indices.exp_wormsn[r2 % 6u];
                        explosion(w, gd, audio, e, v2.side & 7u, px(v2.x_fp), px(v2.y_fp), 0, 0);
                        // .c:1708-1724: worm pixel inside the view (cam <= p <= cam + view) -> H/O/S_WORMSIGN
                        // (ai_wsign, forced, cooldown 2000), only when the shroud is off (DAT_004dfb04 == 0) or the
                        // worm's blockFrom square byte +8 is 0 (revealed, .c:1716-1720; roadmap 9c).
                        const int wx = px(v2.x_fp), wy = px(v2.y_fp);
                        const bool seen = !w.shroud_enabled ||
                                          (w.mission.in_bounds(v2.bf_x, v2.bf_y) && w.mission.at(v2.bf_x, v2.bf_y).shroud == 0);
                        if (audio && w.listener_valid && w.listener_cam_x <= wx && wx <= w.listener_cam_x + w.listener_view_w &&
                            w.listener_cam_y <= wy && wy <= w.listener_cam_y + w.listener_view_h && seen) {
                            w.play_eva_voice("WSIGN", audio);
                        }
                    }
                }
                return true;
            }
            v.uflags &= ~4u;                                          // .c:1731-1749
            v.route_mode = 0;
            v.f25 = 0;
            int ox = 0, oy = 0;
            if (!origmove::orig_45dee0_free_adjacent(w, gd, v.bf_x, v.bf_y, ui, v.side & 7u, &ox, &oy, 0)) {
                set_state(w, gd, v, OrigState::Worm1D);
                v.f25 = gd.vars.sandworm_shot_sleep;
            } else {
                v.dest_x = static_cast<uint8_t>(ox);
                v.dest_y = static_cast<uint8_t>(oy);
            }
            return true;
        }
        case OrigState::Worm1C: {                                     // .c:1757-1812
            if (u.f25 != 0) {
                --u.f25;
                return true;
            }
            uint8_t tx = 0, ty = 0;
            if (orig_44d500_thumper(w, gd, u.bf_x, u.bf_y, &tx, &ty)) {   // .c:1762-1786
                uint8_t ux = 0, uy = 0;
                if (!orig_44d630_unit(w, tx, ty, &ux, &uy)) {
                    u.dest_x = tx;
                    u.dest_y = ty;
                } else if (iabs(static_cast<int>(tx) - static_cast<int>(ux)) < 5 && iabs(static_cast<int>(ty) - static_cast<int>(uy)) < 5) {
                    u.dest_x = ux;
                    u.dest_y = uy;
                } else {
                    u.dest_x = tx;
                    u.dest_y = ty;
                }
                set_state(w, gd, u, OrigState::Worm1B);
                return true;
            }
            if (orig_44d630_unit(w, u.bf_x, u.bf_y, &tx, &ty)) {      // .c:1788-1803
                if (u.f29 < gd.vars.sandworm_appetite) {
                    u.dest_x = tx;
                    u.dest_y = ty;
                    set_state(w, gd, u, OrigState::Worm1B);
                } else {
                    set_state(w, gd, u, OrigState::Worm1D);
                    u.f25 = gd.vars.sandworm_fed_sleep;
                }
                return true;
            }
            const uint32_t r1 = w.sim_rand();                         // .c:1804-1806 (0x17a3)
            u.dest_x = static_cast<uint8_t>(r1 % static_cast<uint32_t>(w.mission.width));
            const uint32_t r2 = w.sim_rand();                         // LAB_0049b12e (0x17a4)
            u.dest_y = static_cast<uint8_t>(r2 % static_cast<uint32_t>(w.mission.height));
            set_state(w, gd, u, OrigState::Worm1B);
            return true;
        }
        case OrigState::Worm1D: {                                     // .c:1813-1833
            u.uflags |= 4u;
            if (u.f25 != 0) {
                const uint8_t b = static_cast<uint8_t>(u.turret_turn_cd + 1u);   // +0x1b
                u.turret_turn_cd = b;
                if (b > 100) {
                    u.turret_turn_cd = 0;
                    --u.f25;
                }
                return true;
            }
            u.hp = gd.units[u.type].max_hp;                           // .c:1823
            const uint32_t r1 = w.sim_rand();                         // 0x17c0
            u.dest_x = static_cast<uint8_t>(r1 % static_cast<uint32_t>(w.mission.width));
            const uint32_t r2 = w.sim_rand();                         // 0x17c1
            u.dest_y = static_cast<uint8_t>(r2 % static_cast<uint32_t>(w.mission.height));
            set_state(w, gd, u, OrigState::Worm1B);
            return true;
        }
        default:
            return false;
    }
}

void orig_497b90_state11_air(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity& u = U(w, ui);
    if ((u.uflags & 0x40u) == 0) return;                              // disasm 0x49a0a6
    if ((u.uflags & 0x20000u) == 0) {
        orig_494fd0_move_air(w, gd, audio, ui, false);
    } else {
        orig_494cd0_death_hand(w, gd, audio, ui);
    }
}

void orig_497b90_tail(GameWorld& w, const GameData& gd, int ui) {
    const UnitEntity& c = U(w, ui);
    // .c:1987-2012: a carryall (not a delivery carrier) carrying: the passenger follows
    if (beh_of(gd, c) != 2 || (c.uflags & 0x800u) != 0 || (c.uflags & 0x100u) == 0) return;
    for (auto& t : w.mission.units) {
        if (t.id != c.target_entity_id || !(t.alive || origcombat::is_dying(t))) continue;
        if ((t.uflags & 0x100u) == 0) return;
        t.bt_x = c.bt_x;
        t.bt_y = c.bt_y;
        t.bf_x = c.bf_x;
        t.bf_y = c.bf_y;
        t.x_fp = c.x_fp;
        t.move_steps = 0;
        t.y_fp = c.y_fp;
        t.z_fp = c.z_fp - 0xa0000;
        t.facing = c.facing;
        t.turret_facing = c.turret_facing;
        return;
    }
}

// ---------------------------------------------------------------------------------------------
// 0x8dc590 unload
// ---------------------------------------------------------------------------------------------
bool orig_8dc590_unload(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity* c = &U(w, ui);
    const uint8_t side = c->side & 7u;
    auto& ec = w.economy[side];
    const uint8_t rec = c->stationary_ticks;                          // +0x2c
    if (rec >= ec.deliveries.size()) return false;
    auto& r = ec.deliveries[rec];
    const uint8_t mode = r.mode;                                      // +0x26321
    if (w.tick % ((mode == 2 ? 1u : 0u) * 4u + 4u) != 0) return true; // disasm 0x8dc5c9-0x8dc5ed
    const uint8_t bx = c->bt_x, by = c->bt_y;
    const uint32_t f = tile_word(w.mission, bx, by);
    // disasm 0x8dc620-0x8dc637: occupied (0x3f8) for a carryall, any infantry or vehicle (0x3e8) for a frigate
    if (((f & 0x3f8u) != 0 && mode == 1) || ((f & 0x3e8u) != 0 && mode == 2)) {
        c->fired_ago = static_cast<uint8_t>(c->fired_ago + 1u);       // +0x2b, disasm 0x8dc7c9-0x8dc7d5
        if (c->fired_ago <= 0x28) return true;
        if (r.mode == 1) {                                            // disasm 0x8dc7d7-0x8dc7de -> 0x8dc8fd
            set_state(w, gd, *c, OrigState::Ascend);
            return true;
        }
        if (c->fired_ago <= 0x50) return true;
        r.active = 0;                                                 // disasm 0x8dc7e8
        return false;
    }
    c->fired_ago = 0;                                                 // disasm 0x8dc63d
    size_t i = 0;
    while (i < r.units.size() && r.units[i] == 0xfe) ++i;             // disasm 0x8dc645-0x8dc7b6
    if (i >= r.units.size() || r.units[i] == 0xff) {                  // disasm 0x8dc655-0x8dc65c -> 0x8dc7e8
        r.active = 0;
        return false;
    }
    const uint8_t type = r.units[i];
    // disasm 0x8dc662-0x8dc818: on Easy (DifficultyLevel 0, word 0x4e8bf0) every odd entry is delivered only
    // to sides allied with the local side (0x798830[side * 8 + DAT_00798544] == 0).
    bool make = true;
    if (w.difficulty == 0 && (i & 1u) != 0) make = (w.mission.diplomacy[side][w.player_side()] == 0);
    if (make) {
        const int ni = orig_455870_add_unit(w, gd, side, type, bx, by, bx, by, 0, 0);
        c = &U(w, ui);
        if (ni >= 0) {
            UnitEntity* n = &U(w, ni);
            n->facing = c->facing;                                    // disasm 0x8dc6f2-0x8dc6fa: +0x54 only;
                                                                      // +0x55 stays 0 (0x45593e.c:100)
            n->tag = r.tag;                                           // +0x0e = record +0x37
            w.check_crate_pickup_for_unit(static_cast<size_t>(ni), gd, audio, true, bx, by);   // 0x8d5780
            n = &U(w, ni);
            c = &U(w, ui);
            uint8_t lx = bx, ly = by;
            if (n->alive) {
                if (gd.units[type].behavior == 1) {                   // disasm 0x8dc870-0x8dc8f8
                    n->st = OrigState::HarvestB;
                    n->prev_st = OrigState::HarvestB;
                    if (r.mode == 2) {
                        n->ref58 = orig_4a5e80_refinery(w, gd, side);
                    } else {
                        uint8_t ox = lx, oy = ly;
                        const int bi = origstates::orig_4a5f80_nearest_building(w, gd, lx, ly, side, 4, &ox, &oy);
                        lx = ox;
                        ly = oy;
                        if (bi >= 0) n->ref58 = w.mission.buildings[static_cast<size_t>(bi)].obj_index;
                    }
                } else {
                    n->prev_st = OrigState::Idle;                     // disasm 0x8dc72c
                }
                if (r.mode == 2) {                                    // disasm 0x8dc733-0x8dc75c
                    if (gd.units[n->type].behavior != 2) set_state(w, gd, *n, OrigState::RepairPad1A);
                } else {
                    origstates::orig_49e290_free_square_near(w.mission, side, &lx, &ly);   // disasm 0x8dc820-0x8dc85f
                    n->dest_x = lx;
                    n->dest_y = ly;
                    set_state(w, gd, *n, OrigState::Move);
                }
                const uint32_t of = n->uflags;                        // disasm 0x8dc765-0x8dc8dc
                n->uflags = of | 0x40000u;
                if (i + 1 >= r.units.size() || r.units[i + 1] == 0xff) n->uflags = of | 0xc0000u;
                n->deviate_timer = rec;                               // +0x2e = record index (0x8dc77d-0x8dc782)
                if (origstates::is_ported_state(n->st)) origstates::sync_order(w, gd, *n);
                // the deploy byte (+0x36) only feeds the AI group of the delivery (0x497b90.c:1307-1322,
                // origai::orig_497b90_delivery_done) and GroupNewUnits 0x41c3e0 (the unit's +0x40000 / +0x2e)
            }
        }
    }
    r.units[i] = 0xfe;                                                // disasm 0x8dc785
    return true;
}

// ---------------------------------------------------------------------------------------------
// Deliveries
// ---------------------------------------------------------------------------------------------
namespace {

int free_record(const SideEconomy& ec) {
    for (size_t k = 0; k < ec.deliveries.size(); ++k) {
        if (ec.deliveries[k].active == 0) return static_cast<int>(k);
    }
    return -1;  // "Too many deliveries" (error log in the original)
}

}  // namespace

bool orig_8e8d70_add_delivery(GameWorld& w, const GameData& gd, uint8_t side, uint8_t x, uint8_t y,
                              const std::vector<uint8_t>& units, uint8_t tag, uint8_t deploy, int32_t delay, uint8_t mode) {
    auto& ec = w.economy[side & 7u];
    if (mode == 2 && starport_of(w, gd, side & 7u) < 0) return false;  // .c:23 -> LAB_008e8e30 (+0x260a6 == -1)
    const int k = free_record(ec);                                    // .c:24-88
    if (k < 0) return false;
    auto& r = ec.deliveries[static_cast<size_t>(k)];                  // .c:28-47
    r.x = x;
    r.active = 1;
    r.launched = 0;
    r.y = y;
    r.due = static_cast<uint32_t>(delay) + w.tick;
    r.deploy = deploy;
    r.mode = mode;
    r.tag = tag;
    r.units.fill(0xff);
    const size_t n = std::min<size_t>(units.size(), r.units.size() - 1);
    for (size_t i = 0; i < n; ++i) r.units[i] = units[i];
    r.units[n] = 0xff;
    if (mode == 2) ec.frigate_inbound = 1;                            // .c:48-50
    return true;
}

void orig_4563ef_free_harvester(GameWorld& w, const GameData& gd, uint8_t side, int x, int y) {
    (void)gd;
    auto& ec = w.economy[side & 7u];
    const int k = free_record(ec);                                    // 0x4563ef.c:199-210
    if (k < 0) return;
    auto& r = ec.deliveries[static_cast<size_t>(k)];
    r.active = 1;                                                     // .c:211-219
    r.launched = 0;
    r.x = static_cast<uint8_t>(x + 2);
    r.y = static_cast<uint8_t>(y + 1);
    r.due = w.tick;
    r.deploy = 4;
    r.mode = 1;
    r.units.fill(0xff);
    r.units[0] = gd.special_indices.unit_harvester;                   // DAT_006d60e8
    r.units[1] = 0xff;
}

bool orig_46eac0_refund(GameWorld& w, const GameData& gd, uint8_t side) {
    auto& ec = w.economy[side & 7u];
    if (ec.starport_basket_cost == 0) return false;                   // 0x46eac0.c:9-11
    w.refund_money(side & 7u, ec.starport_basket_cost, gd);           // 0x8d5e10
    ec.starport_basket_cost = 0;                                      // 0x46eaf0
    return true;
}

int starport_icons_basket_total(const GameWorld& w, uint8_t side) {
    const auto& ec = w.economy[side & 7u];
    int total = 0;
    for (int k = 0; k < 8; ++k) {                                     // 0x456fd0.c:25-33 (+0x262a8 icons)
        const int t = ec.starport_icons[static_cast<size_t>(k)];
        if (t >= 0 && t < static_cast<int>(ec.starport_basket.size())) total += ec.starport_basket[static_cast<size_t>(t)];
    }
    return total;
}

void orig_457140_starport_purchase(GameWorld& w, const GameData& gd, uint8_t side) {
    auto& ec = w.economy[side & 7u];
    ec.starport_purchase_lock = 0;                                    // .c:24 +0x262a4 = 0
    if ((side & 7u) == w.player_side()) w.starport_purchase_queued = false;   // (our client mirror)
    if (starport_of(w, gd, side & 7u) < 0) {                          // .c:25-28
        orig_46eac0_refund(w, gd, side);
        return;
    }
    int k = 0;                                                        // .c:29-37 (no "too many" guard)
    while (k < static_cast<int>(ec.deliveries.size()) && ec.deliveries[static_cast<size_t>(k)].active == 1) ++k;
    if (k >= static_cast<int>(ec.deliveries.size())) return;
    auto& r = ec.deliveries[static_cast<size_t>(k)];
    r.active = 1;                                                     // .c:41-48
    r.launched = 0;
    r.x = 0;
    r.y = 0;
    r.due = static_cast<uint32_t>(gd.vars.starport_frigate_delay) + w.tick;   // DAT_006b8834
    r.mode = 2;
    r.units.fill(0xff);
    size_t n = 0;
    int count = 0;
    for (size_t t = 0; t < 0x3c; ++t) {                               // .c:49-64 types in index order
        for (uint8_t c = 0; c < ec.starport_basket[t]; ++c) {
            ++count;
            if (n < r.units.size() - 1) r.units[n++] = static_cast<uint8_t>(t);
        }
    }
    r.units[n] = 0xff;                                                // .c:65
    ec.starport_basket.fill(0);                                       // .c:66-70
    if (count == 0) {                                                 // .c:71-74
        r.active = 0;
        return;
    }
    ec.frigate_inbound = 1;                                           // .c:75
}

void orig_46dc8e_cancel_frigate_deliveries(GameWorld& w, uint8_t side) {
    for (auto& r : w.economy[side & 7u].deliveries) {
        if (r.mode == 2) r.active = 0;                                // 0x46dc8e.c:23-30
    }
}

void orig_46def0_deliveries(GameWorld& w, const GameData& gd, AudioEngine* audio, uint8_t side) {
    side &= 7u;
    auto& ec = w.economy[side];
    const bool local = (side == w.player_side());
    for (uint32_t k = 0; k < 10; ++k) {                               // .c:30-201
        auto& r = ec.deliveries[k];
        if (local && r.mode == 2 && r.active == 1 && r.launched == 0) {
            // .c:41-82: every tick, H/O/S_FRIGATEIN1..5 (forced, cooldown DAT_006b8834 >> 1) for the local side;
            // the per-sample cooldown of 0x46f820 keeps each line from repeating
            const uint32_t dly = static_cast<uint32_t>(std::max(0, gd.vars.starport_frigate_delay));
            int band = 1;
            if (w.tick < r.due) {
                const uint32_t rem = r.due - w.tick;
                band = (rem < (dly >> 2)) ? 2 : (rem < (dly >> 1)) ? 3 : (rem < ((dly * 3u) >> 2)) ? 4 : 5;
            }
            static const char* kSay[6] = {"", "1MIN", "2MIN", "3MIN", "4MIN", "5MIN"};
            w.play_eva_voice(kSay[band], audio, static_cast<int>(dly >> 1));
        }
        if (r.active != 1 || r.launched != 0 || w.tick < r.due) continue;   // .c:72-73
        r.launched = 1;                                               // .c:74
        int ex = r.x, ey = r.y;
        int ui = -1;
        if (r.mode == 1) {                                            // .c:84-106 carryall
            const uint8_t dir = orig_49e6b0_edge(w, &ex, &ey, 0);
            ui = orig_455870_add_unit(w, gd, side, gd.special_indices.unit_carryall, ex, ey, ex, ey, 0, 0);
            if (ui < 0) return;                                       // .c:87-89 (returns from the whole update)
            if (ec.carryalls_free > 0) --ec.carryalls_free;           // .c:90 +0x245c0
            UnitEntity& c = U(w, ui);
            if (w.side_units_built[side] > 0) --w.side_units_built[side];   // .c:92-94 +0x24780 / +0x24788
            if (c.type < 60) --w.type_stats.units_built[side][c.type];      // 0x46def0.c:111-112 (roadmap 9b)
            if (w.side_units_total[side] > 0) --w.side_units_total[side];
            c.dest_x = r.x;                                           // .c:95-96
            c.dest_y = r.y;
            c.x_fp = static_cast<int16_t>(ex) << 21;                  // .c:97-99
            c.y_fp = static_cast<int16_t>(ey) << 21;
            c.facing = dir;
            c.turret_facing = dir;
            if (local && r.deploy != 4) {                             // .c:100-106 REINFORCE speech
                w.last_event_x = r.x * 32;
                w.last_event_y = r.y * 32;
                w.play_eva_voice("REINF", audio);
            }
        } else {
            if (r.mode != 2) return;                                  // .c:108-110
            int frigates = 0;                                         // .c:111 +0x24628[frigate type]
            for (const auto& o : w.mission.units) {
                if ((o.side & 7u) == side && o.type == gd.special_indices.unit_frigate && (o.alive || origcombat::is_dying(o))) ++frigates;
            }
            if (frigates == 0) {
                const int spi = starport_of(w, gd, side);             // .c:113-117 +0x260a6
                if (spi < 0) {
                    orig_46eac0_refund(w, gd, side);
                    return;
                }
                int sx = 0, sy = 0;
                starport_pad(gd, w.mission.buildings[static_cast<size_t>(spi)], &sx, &sy);   // .c:118-124
                ex = sx;
                ey = sy;
                const uint8_t dir = orig_49e6b0_edge(w, &ex, &ey, 0);
                ui = orig_455870_add_unit(w, gd, side, gd.special_indices.unit_frigate, ex, ey, ex, ey, 0, 0);
                if (ui >= 0) {
                    UnitEntity& c = U(w, ui);
                    if (w.side_units_built[side] > 0) --w.side_units_built[side];   // .c:129-132
                    if (c.type < 60) --w.type_stats.units_built[side][c.type];      // 0x46def0.c:153-154 (9b)
                    if (w.side_units_total[side] > 0) --w.side_units_total[side];
                    c.x_fp = static_cast<int16_t>(ex) << 21;
                    c.y_fp = static_cast<int16_t>(ey) << 21;
                    c.dest_x = static_cast<uint8_t>(sx);              // .c:135-142
                    c.dest_y = static_cast<uint8_t>(sy);
                    c.facing = dir;
                    c.turret_facing = dir;
                    ec.frigate_inbound = 1;                           // .c:145
                }
            } else {
                r.launched = 0;                                       // .c:149-151 one frigate at a time
            }
        }
        if (ui >= 0) {                                                // .c:153-170
            UnitEntity& c = U(w, ui);
            c.stationary_ticks = static_cast<uint8_t>(k);             // +0x2c = record index
            c.uflags |= 0x8000b00u;
            int cnt = 0;
            bool end = false;
            for (size_t i = 0; i < 0x28; ++i) {
                if (r.units[i] == 0xff || end) end = true;
                else ++cnt;
            }
            if (cnt == 1 && r.mode == 1) c.uflags |= 0x20000000u;
            set_state(w, gd, c, OrigState::Move);
        }
    }
}

// ---------------------------------------------------------------------------------------------
// Special weapons
// ---------------------------------------------------------------------------------------------
void orig_46cf10_airstrike_origin(const GameWorld& w, const GameData& gd, uint8_t side, int* x_px, int* y_px) {
    side &= 7u;
    const int W32 = w.mission.width * 32, H32 = w.mission.height * 32;
    const BuildingEntity* ref = nullptr;
    // disasm 0x46cf10-0x46cf35: +0x26098 (primary construction yard)
    {
        const int cy = origbldg::primary_building(w, gd, side, 2);
        if (cy >= 0) ref = &w.mission.buildings[static_cast<size_t>(cy)];
    }
    if (!ref) {                                                       // disasm 0x46cf37-0x46cf76: lowest template +0x88
        for (const auto& b : w.mission.buildings) {
            if (!b.alive || (b.side & 7u) != side || b.type >= gd.buildings.size()) continue;
            if (!ref || gd.buildings[b.type].building_group < gd.buildings[ref->type].building_group) ref = &b;
        }
    }
    auto clampx = [&](int v) {                                        // disasm 0x46d010-0x46d058
        v = (v > 0) ? v : 0;
        const int lim = W32 - 0x1e0 - 1;
        return (v < lim) ? v : lim;
    };
    auto clampy = [&](int v) {
        v = (v > 0) ? v : 0;
        const int lim = H32 - 0x17c - 1;
        return (v < lim) ? v : lim;
    };
    if (ref) {
        const auto& bt = gd.buildings[ref->type];
        const int bx = px(ref->x_fp);                                 // disasm 0x46cf9b-0x46cfc8: +0x00 / +0x04
        const int by = px(ref->y_fp);
        // disasm 0x46cfcb-0x46cff0: image +0x0c (offset y) of body frame 0 of the art group (0x6e5c40), else
        // of its foundation image (0x6e5880)
        int h = 0;
        if (bt.art_group >= 0 && bt.art_group < 120) {
            const SpriteR16* img = gd.building_body[bt.art_group][0] ? gd.building_body[bt.art_group][0]
                                                                     : gd.building_foundation[bt.art_group];
            if (img) h = img->offset_y;
        }
        *x_px = clampx(bx - 0x1e0 / 2);                               // 0x8d11c0: ebp = 0x1e0 (480)
        *y_px = clampy((by - h / 2) - 0x17c / 2);                     // 0x8d11e0: edi = 0x17c (380)
        return;
    }
    const UnitEntity* uref = nullptr;                                 // disasm 0x46d06d-0x46d094: last MCV, else first unit
    for (const auto& u : w.mission.units) {
        if (!u.alive || (u.side & 7u) != side) continue;
        if (!uref || beh_of(gd, u) == 6) uref = &u;
    }
    if (uref) {                                                       // disasm 0x46d09a-0x46d113 (0x8d1200 / 0x8d1220)
        *x_px = clampx(px(uref->x_fp) - 0x1e0 / 2);
        *y_px = clampy(px(uref->y_fp) - 0x17c / 2);
        return;
    }
    // disasm 0x46d152: the local viewport (DAT_00798538 / 0x79853c). [bridge] 0 (no local camera in the simulation)
    *x_px = 0;
    *y_px = 0;
}

void orig_49e770_airstrike(GameWorld& w, const GameData& gd, uint8_t side, int x, int y, int tx, int ty) {
    const uint8_t type = gd.special_indices.unit_ornithopter;         // DAT_006d60ea
    for (uint32_t n = 0; n < 3; ++n) {                                // 0x49e770.c:21-41
        const int ui = orig_455870_add_unit(w, gd, side, type, 5, 5, 5, 5, 0, 0);
        if (ui < 0) continue;
        int ex = x, ey = y;
        const uint8_t dir = orig_49e6b0_edge(w, &ex, &ey, static_cast<int>(n) * 3);
        UnitEntity& o = U(w, ui);
        o.x_fp = static_cast<int16_t>(ex) << 21;                      // .c:30-36
        o.dest_x = static_cast<uint8_t>(tx);
        o.z_fp = 0x3c0000;
        o.y_fp = static_cast<int16_t>(ey) << 21;
        o.dest_y = static_cast<uint8_t>(ty);
        o.f29 = 0xc;
        o.uflags |= 0x10800u;
        set_state(w, gd, o, OrigState::Move);
        o.facing = dir;                                               // .c:38-39
        o.turret_facing = dir;
    }
}

bool orig_49e860_death_hand(GameWorld& w, const GameData& gd, AudioEngine* audio, uint8_t side, int tx, int ty) {
    side &= 7u;
    // 0x49e860.c:22: the palace +0x260aa
    const int pbi = origbldg::primary_building(w, gd, side, 0x11);
    const BuildingEntity* pb = (pbi >= 0) ? &w.mission.buildings[static_cast<size_t>(pbi)] : nullptr;
    if (!pb) return false;
    const auto& bt = gd.buildings[pb->type];
    const int bx = sq(pb->tile_x * 32);                               // .c:23-27 (x_fp >> 21, y_fp >> 21)
    const int by = sq(pb->tile_y * 32 + static_cast<int>(bt.y_pixel_offset));
    const int pbid = pb->id;
    // .c:28-30: offsets template +0x62 / +0x63 (0x6dc5a2 / 0x6dc5a3)
    const int ui = orig_455870_add_unit(w, gd, side, gd.special_indices.unit_death_hand, bx, by, bx, by, bt.raw_60[2], bt.raw_60[3]);
    if (ui < 0) return false;
    UnitEntity& d = U(w, ui);
    d.dest_x = static_cast<uint8_t>(tx);                              // .c:33-38
    d.dest_y = static_cast<uint8_t>(ty);
    d.f29 = 0x14;
    d.uflags |= 0x200000u;
    set_state(w, gd, d, OrigState::Move);
    // .c:39-42: palace +0x28 |= 0x20 (launch animation)
    if (BuildingEntity* pbm = w.find_building(pbid)) pbm->bflags |= origbldg::kFAnim2Once;
    w.play_eva_voice("LAUNC", audio);                                 // .c:43-46 DEATHLAUNCHED (all sides)
    return true;
}

// ---------------------------------------------------------------------------------------------
// Sandworm helpers
// ---------------------------------------------------------------------------------------------
bool orig_44d500_thumper(const GameWorld& w, const GameData& gd, uint8_t x, uint8_t y, uint8_t* ox, uint8_t* oy) {
    const int W = w.mission.width, H = w.mission.height;
    uint32_t best = static_cast<uint32_t>(W + H);                     // .c:29
    for (int row = 0; row < H; ++row) {                               // .c:33-64
        for (int col = 0; col < W; ++col) {
            const uint32_t f = w.mission.at(col, row).oflags;
            if ((f & 0x10000u) == 0 || (f & 0x3e0u) == 0) continue;
            uint8_t s = 0;
            const int ti = origmove::orig_4a5270_unit_on_tile(w, gd, static_cast<uint32_t>(col * 0x20), static_cast<uint32_t>(row * 0x20), &s);
            if (ti < 0) continue;
            const auto& t = w.mission.units[static_cast<size_t>(ti)];
            if (beh_of(gd, t) != 0x0e || t.st != OrigState::Thumper) continue;
            const uint32_t d = static_cast<uint32_t>(iabs(static_cast<int>(x) - col) + iabs(static_cast<int>(y) - row));
            if (static_cast<uint16_t>(d) < static_cast<uint16_t>(best)) {
                *ox = static_cast<uint8_t>(col);
                *oy = static_cast<uint8_t>(row);
                best = d;
            }
        }
    }
    return static_cast<int>(best & 0xffffu) < W + H;                  // .c:66
}

bool orig_44d630_unit(const GameWorld& w, uint8_t x, uint8_t y, uint8_t* ox, uint8_t* oy) {
    const int W = w.mission.width, H = w.mission.height;
    if ((tile_word(w.mission, x, y) & 8u) != 0) {                     // .c:21-25 a vehicle on the worm's square
        *ox = x;
        *oy = y;
        return true;
    }
    uint32_t best = static_cast<uint32_t>(W + H);
    for (int row = 0; row < H; ++row) {                               // .c:27-56
        for (int col = 0; col < W; ++col) {
            const uint32_t f = w.mission.at(col, row).oflags;
            if ((f & 0x10000u) == 0 || (f & 8u) == 0) continue;
            const uint32_t d = static_cast<uint32_t>(iabs(static_cast<int>(x) - col) + iabs(static_cast<int>(y) - row));
            if (static_cast<uint16_t>(d) < static_cast<uint16_t>(best)) {
                *ox = static_cast<uint8_t>(col);
                *oy = static_cast<uint8_t>(row);
                best = d;
            }
        }
    }
    return static_cast<int>(best & 0xffffu) < H + W;                  // .c:57
}

void orig_45d730_worm_trail(GameWorld& w, int x_px, int y_px) {
    // 0x45d730: 4 tries; 2 sim_rand for the offset, 4 more when inside the 12 px circle. The particle
    // itself (0x45d460, colour from the tile pixel) is presentation: GameWorld::worm_particles.
    for (int n = 0; n < 4; ++n) {
        const int dx = 0xc - static_cast<int>(w.sim_rand() % 0x19u); // 0x114
        const int dy = 0xc - static_cast<int>(w.sim_rand() % 0x19u); // 0x115
        if (dx * dx + dy * dy >= 0x90) continue;
        int32_t vx = static_cast<int32_t>((static_cast<int64_t>(w.sim_rand() % 200u) * 65536) / 1000);   // 0x11d
        int32_t vy = static_cast<int32_t>((static_cast<int64_t>(w.sim_rand() % 200u) * 65536) / 1000);   // 0x11e
        if (dx < 0) vx = -vx;
        if (dy < 0) vy = -vy;
        const uint8_t life1 = static_cast<uint8_t>(w.sim_rand() % 0x1eu + 10u);   // 0x144
        const uint8_t life2 = static_cast<uint8_t>(w.sim_rand() % 0x1eu + 0x32u); // 0x145
        w.push_worm_particle((x_px + dx) << 16, (y_px + dy) << 16, vx, vy, life1);
        w.push_worm_particle((x_px + dx) << 16, (y_px + dy) << 16, 0, 0, life2);
    }
}

}  // namespace origair
}  // namespace d2k
