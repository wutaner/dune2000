// orig_move.cpp — ground-unit movement core ported from DUNE2000.DAT (Gruntmods 1.6.7).
// Line numbers "x.c:N" are absolute line numbers of re/decompiled/functions/x.c.
// See orig_move.h for the function list and the bridge to our UnitOrder layer.
#include "game/orig_move.h"
#include "game/orig_events.h"

#include "game/orig_combat.h"
#include "game/orig_map.h"
#include "game/orig_states.h"
#include "game/orig_path.h"
#include "game/original_tables.h"
#include "game/world.h"

#include <algorithm>
#include <cstdlib>

namespace d2k {
namespace origmove {

namespace {

using origpath::OrigPathScratch;
using origpath::OrigPt;

inline int iabs(int v) { return v < 0 ? -v : v; }

const UnitTemplate* tmpl(const GameData& gd, const UnitEntity& u) {
    return (u.type < gd.units.size()) ? &gd.units[u.type] : nullptr;
}

// Scratch buffers of the route finder (the original's are static .bss arrays, orig_path.h).
OrigPathScratch& scratch() {
    thread_local OrigPathScratch s;
    return s;
}

// OrigPathMap over GameWorld for the movement core. The `unit` handle is the index into
// mission.units (the original passes CUnit*).
class CoreMap final : public origpath::OrigPathMap {
public:
    CoreMap(const GameWorld& w, const GameData& gd) : w_(w), gd_(gd) {}
    // 0x8d9e20.c:268 -> 0x8e71a0(0x11, 5, result, x, y, side, objIndex): Gruntmods hook 17. Only a mission
    // with a hook block of type 17 runs events here (the original does the same from inside the move code).
    uint32_t hook_can_use_square(uint32_t result, int x, int y, uint32_t side, int16_t obj_index) const override {
        if (!origevents::hook_registered(w_, 0x11)) return result;
        return static_cast<uint32_t>(origevents::orig_8e71a0_hook(const_cast<GameWorld&>(w_), gd_, nullptr, 0x11, 5,
                                                                  static_cast<int32_t>(result), x, y,
                                                                  static_cast<int32_t>(side), obj_index));
    }

    int map_width() const override { return w_.mission.width; }
    int map_height() const override { return w_.mission.height; }
    uint32_t tile_flags(int x, int y) const override {
        if (x < 0 || y < 0 || x >= w_.mission.width || y >= w_.mission.height) return 0;
        return w_.mission.at(x, y).oflags;
    }
    uint8_t side_relation(uint8_t a, uint8_t b) const override {
        // 0x798830: 0 friendly, 1 hostile, 2 neutral (mission.diplomacy holds the same bytes)
        return w_.mission.diplomacy[a & 7u][b & 7u];
    }
    const UnitEntity& U(int h) const { return w_.mission.units[static_cast<size_t>(h)]; }
    const UnitTemplate* T(int h) const { return tmpl(gd_, U(h)); }
    int8_t tmpl_terrain_class(int h) const override { const auto* t = T(h); return t ? static_cast<int8_t>(t->terrain_restriction) : 0; }
    uint8_t tmpl_crushes(int h) const override { const auto* t = T(h); return t ? t->can_crush_infantry : 0; }
    uint8_t tmpl_is_infantry(int h) const override { const auto* t = T(h); return t ? t->is_infantry : 0; }
    uint8_t tmpl_behavior(int h) const override { const auto* t = T(h); return t ? t->behavior : 0; }
    int8_t tmpl_primary_weapon(int h) const override { const auto* t = T(h); return t ? t->primary_weapon : -1; }
    int32_t unit_state(int h) const override { return U(h).st; }
    uint8_t unit_block_from_x(int h) const override { return U(h).bf_x; }
    uint8_t unit_block_from_y(int h) const override { return U(h).bf_y; }
    int16_t unit_target_index(int h) const override {
        // [GAP] +0x0c is a per-side object index; ours is the entity id (negative = building).
        const int t = U(h).target_entity_id;
        return t == 0 ? int16_t(-1) : static_cast<int16_t>(t < 0 ? -t : t);
    }
    int8_t unit_target_side(int h) const override {
        const int t = U(h).target_entity_id;
        if (t == 0) return -1;
        if (t > 0) {
            if (const auto* tu = w_.find_unit(t)) return static_cast<int8_t>(tu->side);
        }
        if (const auto* tb = w_.find_building(t < 0 ? -t : t)) return static_cast<int8_t>(tb->side);
        return -1;
    }
    int16_t unit_repair_pad_index(int h) const override { return U(h).repair_pad5a; }
    int16_t unit_object_index(int h) const override { return static_cast<int16_t>(U(h).obj_index); }
    bool building_covers(uint8_t side, int16_t index, uint8_t x, uint8_t y) const override {
        if (index == -1) return false;                              // 0x4a4740: 0xffff -> NULL
        // +0x5a is the pad's per-side object index (orig_states.cpp)
        const int bi = origstates::orig_4a4740_building(w_, side, static_cast<uint16_t>(index));
        if (bi < 0) return false;
        const auto* b = &w_.mission.buildings[static_cast<size_t>(bi)];
        if (b->type >= gd_.buildings.size()) return false;
        // 0x4a5570: bit (row*4+col) of the occupy mask +0x54. [GAP] box assumed tile_x..+3 / tile_y..+3.
        const int dx = static_cast<int>(x) - b->tile_x;
        const int dy = static_cast<int>(y) - b->tile_y;
        if (dx < 0 || dy < 0 || dx > 3 || dy > 3) return false;
        return (gd_.buildings[b->type].impassable_mask & (1u << (dy * 4 + dx))) != 0;
    }
    bool target_unit_on(uint8_t side, int16_t index, int8_t x, int8_t y) const override {
        // 0x4a46b0 + 0x4a5200 (0x4a5200.c:16-25)
        if (index == -1) return false;
        const auto* u = w_.find_unit(index);
        if (!u || (u->side & 7u) != (side & 7u) || u->type >= gd_.units.size()) return false;
        const uint8_t ux = static_cast<uint8_t>(x), uy = static_cast<uint8_t>(y);
        const bool on = (u->bf_x == ux && u->bf_y == uy) ||
                        ((u->uflags & 0x10000000u) != 0 && u->bt_x == ux && u->bt_y == uy);
        if (!on) return false;
        const uint8_t beh = gd_.units[u->type].behavior;
        if (beh == 2 || beh == 8 || beh == 9 || beh == 10 || beh == 5) return false;
        return orig_flags_400140(*u) == 0;
    }
    bool tile_unit_is_moving(int x, int y) const override {
        // 0x8d9e20 moving_check: 0x4a5270(x<<5, y<<5) then 0x49e140
        uint8_t s = 0;
        const int k = orig_4a5270_unit_on_tile(w_, gd_, static_cast<uint32_t>(x) << 5, static_cast<uint32_t>(y) << 5, &s);
        return k >= 0 && orig_49e140_is_moving(U(k));
    }

private:
    const GameWorld& w_;
    const GameData& gd_;
};

bool can_use(const GameWorld& w, const GameData& gd, int x, int y, int unit, int8_t mode) {
    CoreMap map(w, gd);
    const auto& u = w.mission.units[static_cast<size_t>(unit)];
    return origpath::orig_8d9e20_can_unit_use_square(map, x, y, unit, u.side & 7u, mode, &scratch());
}

}  // namespace

bool orig_8d9e20_can_use(const GameWorld& w, const GameData& gd, int x, int y, int unit, int8_t mode) {
    return can_use(w, gd, x, y, unit, mode);
}

namespace {
// 0x494050 SetInfantryAction (orig_states.cpp): +0x20 / +0x1e drive 0x4940d0 and the Thumper.
inline void inf_anim(UnitEntity& u, const GameData& gd, int action) { origstates::orig_494050_set_action(u, gd, action); }
}  // namespace

// ---------------------------------------------------------------------------------------------
// Small predicates
// ---------------------------------------------------------------------------------------------
uint32_t orig_flags_400140(const UnitEntity& u) {
    // 0x100 = carried by a carryall (set 0x497b90.c:1235-1237 on pickup); ours: airlifted.
    return (u.uflags & 0x400040u) | (u.airlifted ? 0x100u : 0u);
}

bool orig_49f4a0_can_take_order(const UnitEntity& u, int p2) {
    // 0x49f4a0.c:16-21: only a null object fails before the state tests; a unit in state 0x11 (still in its side
    // list) passes them ([bridge] our removed units are the null object)
    if (!u.alive && !origcombat::is_dying(u)) return false;
    const uint32_t s = u.st;
    if (s == 0x12 && p2 != 1) return false;
    if (s == 8 || s == 0x14) return false;
    return orig_flags_400140(u) == 0;
}

bool orig_49e140_is_moving(const UnitEntity& u) {
    // 0x49e140.c:16-21
    if (static_cast<uint8_t>(u.move_steps) != 0) return true;
    if (u.path_len74 == 0) return u.st == 7;
    return true;
}

bool orig_49d280_on_building(const GameWorld& w, const UnitEntity& u) {
    // 0x49d280.c:18-29: blockFrom has 0x10, or blockTo (while marked) has 0x10
    if (w.mission.in_bounds(u.bf_x, u.bf_y) && (w.mission.at(u.bf_x, u.bf_y).oflags & 0x10u) != 0) return true;
    if ((u.uflags & 0x10000000u) != 0 && w.mission.in_bounds(u.bt_x, u.bt_y) &&
        (w.mission.at(u.bt_x, u.bt_y).oflags & 0x10u) != 0)
        return true;
    return false;
}

uint8_t orig_45e020_dir(int x0, int y0, int x1, int y1) {
    // 0x45e020.c:18-22: a = Angle4096(x0 - x1, y1 - y0) (0x49e160 takes (-dx, dy));
    // ((a + 0x40) & 0xfff) >> 7, low byte & 0xfc.
    const uint32_t a = angle4096_vec(x1 - x0, y1 - y0);
    return static_cast<uint8_t>((((a + 0x40u) & 0xfffu) >> 7) & 0xfcu);
}

int orig_4a5270_unit_on_tile(const GameWorld& w, const GameData& gd, uint32_t px, uint32_t py, uint8_t* out_side) {
    // 0x4a5270.c:30-37: tile = (p >> 5) as byte, clamped to 0x7f
    uint32_t tx = (px >> 5) & 0xffu;
    if (static_cast<uint8_t>(px >> 5) > 0x7e) tx = 0x7f;
    uint32_t ty = (py >> 5) & 0xffu;
    if (static_cast<uint8_t>(py >> 5) > 0x7e) ty = 0x7f;
    uint32_t f = 0;
    if (w.mission.in_bounds(static_cast<int>(tx), static_cast<int>(ty))) f = w.mission.at(static_cast<int>(tx), static_cast<int>(ty)).oflags;
    const uint8_t side = static_cast<uint8_t>(f & 7u);
    if (out_side) *out_side = side;                                   // .c:45
    const auto& units = w.mission.units;
    if ((f & 0x3f8u) != 0) {
        if ((f & 8u) == 0) {
            if ((f & 0x3e0u) != 0) {                                  // .c:49-80 infantry: nearest
                uint32_t best = 0x800;
                int pick = -1;
                for (size_t i = 0; i < units.size(); ++i) {
                    const auto& u = units[i];
                    if ((!u.alive && !origcombat::is_dying(u)) || (u.side & 7u) != side) continue;   // the side list: state 0x11 too
                    const auto* t = tmpl(gd, u);
                    if (!t || t->is_infantry == 0) continue;
                    const bool on = (tx == u.bf_x && ty == u.bf_y) ||
                                    ((u.uflags & 0x10000000u) != 0 && tx == u.bt_x && ty == u.bt_y);
                    if (!on || orig_flags_400140(u) != 0) continue;
                    const int ypx = (u.y_fp >= 0) ? (u.y_fp >> 16) : -((-u.y_fp) >> 16);
                    const int xpx = (u.x_fp >= 0) ? (u.x_fp >> 16) : -((-u.x_fp) >> 16);
                    const uint32_t d = static_cast<uint32_t>(iabs(ypx - static_cast<int>(py))) +
                                       static_cast<uint32_t>(iabs(xpx - static_cast<int>(px)));
                    if (d < best) {
                        best = d;
                        pick = static_cast<int>(i);
                    }
                }
                return pick;                                          // .c:81-85 (side stays set)
            }
        } else {                                                      // .c:87-108 vehicle: first
            for (size_t i = 0; i < units.size(); ++i) {
                const auto& u = units[i];
                if ((!u.alive && !origcombat::is_dying(u)) || (u.side & 7u) != side) continue;   // the side list: state 0x11 too
                const bool on = (tx == u.bf_x && ty == u.bf_y) ||
                                ((u.uflags & 0x10000000u) != 0 && tx == u.bt_x && ty == u.bt_y);
                if (!on) continue;
                const auto* t = tmpl(gd, u);
                if (!t || t->is_infantry != 0) continue;
                const uint8_t b = t->behavior;
                if (b == 2 || b == 8 || b == 9 || b == 10 || b == 5) continue;
                if (orig_flags_400140(u) != 0) continue;
                return static_cast<int>(i);
            }
        }
    }
    if (out_side) *out_side = 0xff;                                   // .c:97, :112
    return -1;
}

int orig_4a54a0_next_unit_on_tile(const GameWorld& w, const GameData& gd, uint8_t x, uint8_t y, uint8_t side, int after) {
    // 0x4a54a0.c:18-38: walk the side list from the head (idx 0xffff) or after `after`;
    // match blockTo (no flag test) or blockFrom; skip worms and +0x08 & 0x400140.
    const auto& units = w.mission.units;
    for (size_t i = (after < 0) ? 0 : static_cast<size_t>(after) + 1; i < units.size(); ++i) {
        const auto& u = units[i];
        if (!u.alive || (u.side & 7u) != (side & 7u)) continue;
        const bool on = (x == u.bt_x && y == u.bt_y) || (x == u.bf_x && y == u.bf_y);
        if (!on) continue;
        const auto* t = tmpl(gd, u);
        if (!t || t->behavior == 5 || orig_flags_400140(u) != 0) continue;
        return static_cast<int>(i);
    }
    return -1;
}

// ---------------------------------------------------------------------------------------------
// 0x493eb0 TurnBody / 0x493f40 TurnTurret
// ---------------------------------------------------------------------------------------------
bool orig_493eb0_turn_body(UnitEntity& u, uint8_t dir, const GameData& gd) {
    if (u.facing == dir) return false;                                // 0x493eb0.c:18-20
    inf_anim(u, gd, 0);                                                   // :21
    if (u.move_turn_cd != 0) {                                        // :22-25 (+0x1a)
        --u.move_turn_cd;
        return true;
    }
    const uint8_t b1 = u.facing;
    const int diff = iabs(static_cast<int>(b1) - static_cast<int>(dir));
    uint8_t b2;
    if (diff < 0x10) {                                                // :27-31
        b2 = (b1 <= dir) ? static_cast<uint8_t>(b1 + 1) : static_cast<uint8_t>(b1 + 0x1f);
    } else {                                                          // :33-35
        b2 = (dir < b1) ? static_cast<uint8_t>(b1 + 1) : static_cast<uint8_t>(b1 + 0x1f);
    }
    u.facing = b2 & 0x1fu;                                            // :39
    const auto* t = tmpl(gd, u);
    u.move_turn_cd = t ? t->turn_rate_delay : 0;                      // :40 template +0x03 (0x77e253)
    return true;
}

void orig_493f40_turn_turret(UnitEntity& u, uint8_t dir, const GameData& gd) {
    const auto* t = tmpl(gd, u);
    // 0x493f40.c:18-21: +0x08 & 0x8000 (template default flags 0x77e288, copied by 0x45593e.c:42)
    if (t && (t->default_unit_flags & 0x8000u) != 0) {
        u.turret_facing = u.facing;
        return;
    }
    const uint8_t b1 = u.turret_facing;                               // +0x55
    u.idle_turret_goal = dir;                                         // disasm 0x493f60: +0x56 = dir on every call
    if (b1 == dir) return;
    if (u.turret_turn_cd != 0) {                                      // +0x1b
        --u.turret_turn_cd;
        return;
    }
    const int diff = iabs(static_cast<int>(b1) - static_cast<int>(dir));
    uint8_t b2;
    if (diff < 0x10) {
        b2 = (b1 <= dir) ? static_cast<uint8_t>(b1 + 0x21) : static_cast<uint8_t>(b1 + 0x1f);
    } else {
        b2 = (dir < b1) ? static_cast<uint8_t>(b1 + 0x21) : static_cast<uint8_t>(b1 + 0x1f);
    }
    u.turret_facing = b2 & 0x1fu;
    u.turret_turn_cd = t ? t->turret_turn_delay : 0;                  // template +0x0f (0x77e25f)
}

// ---------------------------------------------------------------------------------------------
// 0x45dee0: first usable square around (x, y), starting at facing & ~3, then +4/-4 alternately.
// ---------------------------------------------------------------------------------------------
bool orig_45dee0_free_adjacent(const GameWorld& w, const GameData& gd, int x, int y, int unit, uint8_t side,
                               int* out_x, int* out_y, int8_t route_mode) {
    (void)side;  // 0x8d9e20 gets param_4 = the side of the caller; can_use() reads it from the unit
    const auto& u = w.mission.units[static_cast<size_t>(unit)];
    int a = u.facing & 0xfc;                                          // 0x45dee0.c:22
    OrigPt p = origpath::orig_45de30_next_square(x, y, a);
    *out_x = p.x; *out_y = p.y;
    if (can_use(w, gd, p.x, p.y, unit, route_mode)) return true;      // :24-27
    int b = u.facing & 0xfc;                                          // :29
    int count = 0;
    for (;;) {
        a += 4;                                                       // :31-34
        if (0x1f < a) a = 0;
        p = origpath::orig_45de30_next_square(x, y, a);
        *out_x = p.x; *out_y = p.y;
        if (can_use(w, gd, p.x, p.y, unit, route_mode)) return true;  // :35-39
        b -= 4;                                                       // :40-43
        if (b < 0) b = 0x1c;
        p = origpath::orig_45de30_next_square(x, y, b);
        *out_x = p.x; *out_y = p.y;
        if (can_use(w, gd, p.x, p.y, unit, route_mode)) return true;  // :44-46
        ++count;                                                      // :47-50
        if (3 < count) return false;
    }
}

// ---------------------------------------------------------------------------------------------
// 0x497af0: every unit of the tile's side standing on (x, y) that can take an order and is not
// in state 7 is told to move aside (SetState 9).
// ---------------------------------------------------------------------------------------------
bool orig_497af0_move_aside(GameWorld& w, const GameData& gd, int mover, uint8_t side, uint8_t x, uint8_t y) {
    (void)side;
    uint8_t tside = 0xff;
    const int first = orig_4a5270_unit_on_tile(w, gd, static_cast<uint32_t>(x) << 5, static_cast<uint32_t>(y) << 5, &tside);
    if (first < 0) return false;                                      // 0x497af0.c:21-24
    int k = -1;                                                       // :25 idx = 0xffff
    do {
        k = orig_4a54a0_next_unit_on_tile(w, gd, x, y, tside, k);    // :27
        if (k < 0) break;                                             // 0x49f4a0(NULL) -> 0, loop ends
        auto& o = w.mission.units[static_cast<size_t>(k)];
        if (orig_49f4a0_can_take_order(o, 0) && o.st != 7 && k != mover) {   // :28-30
            w.set_unit_state(o, 9, gd);                               // :31
        }
    } while (k >= 0);
    return true;
}

// ---------------------------------------------------------------------------------------------
// 0x4936a0 GetNextSquare(unit, side, index). Writes blockTo (+0x4c/+0x4d) = next square, or
// blockFrom when the unit has to wait this tick.
// ---------------------------------------------------------------------------------------------
void orig_4936a0_get_next_square(GameWorld& w, const GameData& gd, int ui) {
    UnitEntity& u = w.mission.units[static_cast<size_t>(ui)];
    CoreMap map(w, gd);
    OrigPathScratch& s = scratch();
    const uint32_t side = u.side & 7u;
    const uint32_t seq = u.obj_index;                                 // param_3 = +0x8c
    const uint32_t dx = u.dest_x, dy = u.dest_y;                      // .c:41,46
    const uint8_t bf1 = u.bf_x, bf2 = u.bf_y;                         // .c:42-45
    const uint32_t bfx = bf1, bfy = bf2;
    uint32_t nx = bfx, ny = bfy;                                      // local_8 / local_4
    if (u.wait78 != 0) --u.wait78;                                    // .c:51-53
    if (bfx == dx && bfy == dy) {                                     // .c:54-58
        u.path_len74 = 0;
        u.route_mode = 0;
        return;
    }
    const uint8_t rm0 = u.route_mode;                                 // .c:59 cVar3
    if (rm0 != 0 && rm0 != 1 && u.st == 7 &&                          // .c:60-68
        iabs(static_cast<int>(dx) - static_cast<int>(bfx)) < 3 &&
        iabs(static_cast<int>(dy) - static_cast<int>(bfy)) < 3) {
        u.path_len74 = 0;
        u.route_mode = 0;
        u.dest_x = bf1;
        u.dest_y = bf2;
        return;
    }
    auto store = [&](const OrigPt* from, uint32_t len) {
        // .c:103-122 / :145-162 / :279-296: count = min(len - 1, 12) (unsigned), slot +0x5b+count-i
        uint32_t n = len - 1u;
        if (0xb < n) n = 0xc;
        u.path_len74 = static_cast<uint8_t>(n);
        const uint32_t cnt = n & 0xffu;
        for (uint32_t i = 0; i < cnt; ++i) {
            u.route_x[cnt - 1 - i] = static_cast<uint8_t>(from[i].x);
            u.route_y[cnt - 1 - i] = static_cast<uint8_t>(from[i].y);
        }
    };
    if (u.path_len74 != 0) {                                          // .c:69
        const uint32_t sx = u.route_x[u.path_len74 - 1];              // .c:70-72 (+0x5b + count)
        const uint32_t sy = u.route_y[u.path_len74 - 1];
        // .c:73-78 adjacency check: log only
        if (can_use(w, gd, static_cast<int>(sx), static_cast<int>(sy), ui, 0)) {   // .c:79
            u.wait78 = 0;                                             // .c:81
            --u.path_len74;                                           // .c:82
            if (u.path_val76 != 0) --u.path_val76;                    // .c:83-85
            if (u.flag7a != 0) {                                      // .c:86-91
                u.flag7a = 0;
                if (u.route_mode != 1) u.route_mode = 0;
            }
            nx = sx;
            ny = sy;
            u.bt_x = static_cast<uint8_t>(nx);                        // LAB_00493e49 (.c:324-325)
            u.bt_y = static_cast<uint8_t>(ny);
            return;
        }
        if (!can_use(w, gd, static_cast<int>(sx), static_cast<int>(sy), ui, static_cast<int8_t>(u.route_mode))) {   // .c:94-95
            bool to_3b5e = false;
            if (u.route_mode == 0) {                                  // .c:96-133
                uint8_t status = origpath::kRoutePartial;
                uint32_t remain = 0, len = 0;
                OrigPt* p = origpath::orig_45eaf0_find_route(map, s, static_cast<int>(bfx), static_cast<int>(bfy),
                                                             static_cast<int>(dx), static_cast<int>(dy), ui, side,
                                                             &status, &remain, &len, 0);
                if (status == origpath::kRouteReached) {              // .c:99
                    p = origpath::orig_45fcc0_smooth_route(map, static_cast<int>(bfx), static_cast<int>(bfy), ui, side,
                                                           p, &len, 0);   // .c:100
                    if (static_cast<int32_t>(len) < static_cast<int32_t>(u.path_val76 + 10u)) {   // .c:102
                        u.route_mode = 0;                             // .c:104
                        u.path_val76 = static_cast<uint16_t>(len);    // .c:105
                        store(p, len);                                // .c:103-122 from path[0] (disasm 0x4938f6)
                    } else {
                        u.route_mode = 1;                             // .c:128
                    }
                    to_3b5e = true;                                   // .c:130
                }
            }
            if (!to_3b5e) u.path_len74 = 0;                           // .c:134
        } else {
            if (u.wait78 == 0 && u.st != 10) {                        // .c:137
                uint8_t status = origpath::kRoutePartial;
                uint32_t remain = 0, len = 0;
                OrigPt* p = origpath::orig_45eaf0_find_route(map, s, static_cast<int>(bfx), static_cast<int>(bfy),
                                                             static_cast<int>(dx), static_cast<int>(dy), ui, side,
                                                             &status, &remain, &len, 0);   // .c:138-139
                bool ok = false;
                if (status == origpath::kRouteReached) {
                    p = origpath::orig_45fcc0_smooth_route(map, static_cast<int>(bfx), static_cast<int>(bfy), ui, side,
                                                           p, &len, 0);   // .c:141
                    ok = (status == origpath::kRouteReached);
                }
                if (ok) {
                    const uint16_t l76 = u.path_val76;                // .c:143
                    if (static_cast<int32_t>(len) < static_cast<int32_t>(l76 + 10u)) {   // .c:144
                        u.route_mode = 0;                             // .c:146
                        u.path_val76 = static_cast<uint16_t>(len);    // .c:147
                        store(p, len);                                // .c:145-162
                    } else if (u.flag7a != 0) {                       // .c:165-172
                        if (l76 < 10) u.path_len74 = 0;
                        else u.path_val76 = static_cast<uint16_t>(l76 - 10u);
                    }
                } else if (u.flag7a == 0) {                           // .c:174-175
                    u.wait78 = static_cast<uint16_t>((seq & 0x3fu) + 800u);
                } else if (u.route_mode < 2) {                        // .c:177-178
                    ++u.route_mode;
                } else if (u.st == 0xd) {                             // .c:180-181
                    u.route_mode = 0;
                } else {                                              // .c:183-187
                    u.path_len74 = 0;
                    u.route_mode = 0;
                    u.dest_x = bf1;
                    u.dest_y = bf2;
                }
            }
            const uint8_t rm = u.route_mode;                          // .c:190
            const uint32_t nf = map.tile_flags(static_cast<int>(sx), static_cast<int>(sy));
            if (rm != 0 && rm != 1 && (nf & 0x3f8u) != 0) {           // .c:191-192
                if (map.side_relation(static_cast<uint8_t>(side), static_cast<uint8_t>(nf & 7u)) == 1) {   // .c:193-196
                    const uint8_t old48 = u.dest_x;                   // .c:197-202
                    u.dest_x = static_cast<uint8_t>(sx);
                    u.saved_goal_tx = old48;
                    u.prev_st = u.st;
                    u.saved_goal_ty = u.dest_y;
                    u.dest_y = static_cast<uint8_t>(sy);
                    // .c:203-206 log when unarmed; .c:207 SetState 10 (refused for unarmed units)
                    w.set_unit_state(u, 10, gd);
                } else {
                    orig_497af0_move_aside(w, gd, ui, static_cast<uint8_t>(side), static_cast<uint8_t>(sx),
                                           static_cast<uint8_t>(sy));   // .c:210
                }
            }
            UnitEntity& uu = w.mission.units[static_cast<size_t>(ui)];
            if (uu.wait78 == 0) uu.wait78 = static_cast<uint16_t>((seq & 0xfu) + 0x50u);   // .c:213-215
            uu.flag7a = 1;                                            // .c:216
        }
        UnitEntity& uu = w.mission.units[static_cast<size_t>(ui)];
        uu.bt_x = bf1;                                                // LAB_00493b5e (.c:218-221)
        uu.bt_y = bf2;
        return;
    }
    if (u.wait78 != 0) {                                              // .c:223-227
        u.bt_x = bf1;
        u.bt_y = bf2;
        return;
    }
    // .c:228-325 fresh route
    uint8_t status = origpath::kRoutePartial;
    uint32_t remain = 0, len = 0;
    OrigPt* p = origpath::orig_45eaf0_find_route(map, s, static_cast<int>(bfx), static_cast<int>(bfy),
                                                 static_cast<int>(dx), static_cast<int>(dy), ui, side, &status,
                                                 &remain, &len, static_cast<int8_t>(rm0));   // .c:228
    p = origpath::orig_45fcc0_smooth_route(map, static_cast<int>(bfx), static_cast<int>(bfy), ui, side, p, &len,
                                           static_cast<int8_t>(u.route_mode));              // .c:230-231
    nx = static_cast<uint32_t>(p[0].x);                               // .c:232-233
    ny = static_cast<uint32_t>(p[0].y);
    const OrigPt* store_from = p + 1;                                 // puVar11 + 3 (ints) = path[1]
    bool check_first = false;
    if (status == origpath::kRouteReached) {                          // .c:234-235
        if (len != 0) check_first = true;
    } else if (len != 0) {                                            // .c:246
        check_first = true;
    } else {                                                          // .c:247-266
        const uint8_t rmn = static_cast<uint8_t>(u.route_mode + 1);
        u.route_mode = rmn;
        u.wait78 = static_cast<uint16_t>((seq & 7u) + 8u);            // .c:249
        bool give_up = false;
        if (rmn < 4) {
            nx = bfx;
            ny = bfy;
            if (rmn == 3 && map.tmpl_primary_weapon(ui) == -1) give_up = true;   // .c:253-254
        } else {
            give_up = true;
        }
        if (give_up) {                                                // LAB_00493c73 (.c:258-265)
            u.path_len74 = 0;
            u.route_mode = 0;
            u.dest_x = bf1;
            u.dest_y = bf2;
            u.wait78 = static_cast<uint16_t>((seq & 0xfu) + 0x50u);
            nx = bfx;
            ny = bfy;
        }
    }
    if (check_first) {                                                // LAB_00493c99 (.c:237-243)
        if (!can_use(w, gd, p[0].x, p[0].y, ui, 0)) {
            store_from = p;                                           // puVar11 -= 2 ints
            len += 1;
            nx = bfx;
            ny = bfy;
        }
    }
    u.path_val76 = static_cast<uint16_t>(len);                        // .c:269 (disasm 0x493cd4 word store)
    if (len != 0) store(store_from, len);                             // .c:270-296 (0x4eb008 == 1: no clear, no debug)
    // .c:316-322 adjacency check: log only
    u.bt_x = static_cast<uint8_t>(nx);                                // .c:324-325
    u.bt_y = static_cast<uint8_t>(ny);
}

// ---------------------------------------------------------------------------------------------
// 0x494260 MoveUnit(unit, side, index)
// ---------------------------------------------------------------------------------------------
namespace {

// 0x494260.c:150-185 / 0x495560.c:94-121: infantry slot on blockTo: keep +0x53 if its bit is free,
// else the highest free slot 4..0 (mask 0x200 >> k).
uint8_t pick_infantry_slot(uint32_t f, uint8_t cur) {
    if ((f & 0x3f8u & (0x20u << (cur & 0x1fu))) == 0) return cur;
    uint32_t mask = 0x200;
    for (int s = 4; s >= 0; --s, mask >>= 1) {
        if ((mask & f & 0x3f8u) == 0) return static_cast<uint8_t>(s);
    }
    return cur;  // .c:176-178 "Can't find a free slot" (never reached after 0x8d9e20 said yes)
}

// Pixel of a fixed-point coordinate, truncated toward zero: (v + ((v >> 31) & 0xffff)) >> 16.
inline int px_trunc(int32_t v) {
    return static_cast<int>((static_cast<int64_t>(v) + ((v >> 31) & 0xffff)) >> 16);
}

void release_from_and_advance(GameWorld& w, const GameData& gd, int ui) {
    UnitEntity& u = w.mission.units[static_cast<size_t>(ui)];
    const auto* t = tmpl(gd, u);
    origmap::orig_494260_release_block_from(w, gd, u);                // .c:336-371 tile bits
    if (t && t->is_infantry) u.sub_slot = u.move_to_slot;             // .c:370 +0x53 = +0x52
    u.bf_x = u.bt_x;                                                  // .c:373-374
    u.bf_y = u.bt_y;
    u.uflags &= 0xefffffffu;                                          // .c:375
    orig_sync_legacy_fields(u);
    // (no reveal here: the original reveals in 0x44cff0, once per tick, GameWorld::orig_44cff0_reveal_units)
}

}  // namespace

int orig_494260_move_unit(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity* u = &w.mission.units[static_cast<size_t>(ui)];
    if (u->type >= gd.units.size()) return 0;
    if (static_cast<uint8_t>(u->move_steps) == 0 && u->bf_x == u->dest_x && u->bf_y == u->dest_y) return 0;   // .c:32-36
    // .c:37-70: debug checks (log only)
    const bool inf = gd.units[u->type].is_infantry != 0;              // .c:71-72 0x77e261
    if (static_cast<uint8_t>(u->move_steps) == 0) {                   // .c:74
        // .c:75-80: a waiting unit (+0x78 != 0) on its phase or with a target, not cloaked, not in
        // state 10 and not a worm fires at its target or scans (0x496480)
        if (u->wait78 != 0 && (((u->obj_index & 7u) == (w.tick & 7u)) || origcombat::combat_target_id(*u) != 0) &&
            !origcombat::orig_49f5f0_is_cloaked(*u) && u->st != 10 && gd.units[u->type].behavior != 5) {
            origcombat::orig_496480_fire_or_scan_bridged(w, gd, audio, ui);
            u = &w.mission.units[static_cast<size_t>(ui)];
        }
        if (u->bf_x == u->bt_x && u->bf_y == u->bt_y) {               // .c:81-82
            orig_4936a0_get_next_square(w, gd, ui);                   // .c:83
            u = &w.mission.units[static_cast<size_t>(ui)];
            // .c:84 0x8d5780: crate on blockTo (worms excluded inside)
            const bool crate = w.check_crate_pickup_for_unit(static_cast<size_t>(ui), gd, audio, false, u->bt_x, u->bt_y);
            u = &w.mission.units[static_cast<size_t>(ui)];
            if (!crate) {
                if (!u->alive) return 1;                              // .c:85-88 state 0x11
            } else {
                u->path_len74 = 0;                                    // .c:91
                if (!u->alive) return 1;
                orig_4936a0_get_next_square(w, gd, ui);               // .c:92
                u = &w.mission.units[static_cast<size_t>(ui)];
            }
            if (u->bf_x == u->bt_x && u->bf_y == u->bt_y) return 1;   // .c:94-98
            u->uflags &= 0xefffffffu;                                 // .c:99
        }
        const uint8_t dir = orig_45e020_dir(u->bf_x, u->bf_y, u->bt_x, u->bt_y);   // .c:101-102
        const uint8_t d = static_cast<uint8_t>((static_cast<int>(u->facing) - dir + 0x20) & 0x1f);   // .c:103-106
        if (d == 0) u->uflags &= 0xffffffdfu;                         // .c:107-109
        if ((u->uflags & 0x20u) == 0 && !(6 < d && d < 0x19)) {       // .c:110
            const bool ok = can_use(w, gd, u->bt_x, u->bt_y, ui, 0);  // .c:111-112
            if (!ok || (u->uflags & 0x40000000u) != 0) {              // .c:113
                if ((u->uflags & 0x40000000u) == 0) {                 // .c:114-117
                    u->move_steps = 0;
                    u->route_mode = 1;
                } else {                                              // .c:118-139
                    u->uflags &= 0xbfffffffu;
                    bool bad = false;
                    for (uint32_t k = 0; k < u->path_len74 && !bad; ++k) {
                        if (!can_use(w, gd, u->route_x[k], u->route_y[k], ui, 0)) bad = true;
                    }
                    u->route_mode = bad ? 1 : 0;
                    u->move_steps = 0;
                }
                u->path_len74 = 0;                                    // .c:141
                // .c:142-144 log "Error with routefind logic" when +0x08 & 0x10000000
                u->bt_x = u->bf_x;                                    // .c:145-146
                u->bt_y = u->bf_y;
                orig_sync_legacy_fields(*u);
                return 1;
            }
            u->uflags |= 0x10000000u;                                 // .c:147
            if (!inf) {                                               // .c:148-153
                u->dpx_fp = static_cast<int32_t>(static_cast<uint32_t>(u->bt_x) * 0x200000u + 0x100000u);
                u->dpy_fp = static_cast<int32_t>(static_cast<uint32_t>(u->bt_y) * 0x200000u + 0x100000u);
            } else {                                                  // .c:154-185
                const uint32_t f = w.mission.at(u->bt_x, u->bt_y).oflags;
                const uint8_t slot = pick_infantry_slot(f, u->sub_slot);
                u->dpx_fp = (kInfSubSlotX[slot] + static_cast<int>(u->bt_x) * 0x20) * 0x10000;   // 0x4d7028
                u->dpy_fp = (kInfSubSlotY[slot] + static_cast<int>(u->bt_y) * 0x20) * 0x10000;   // 0x4d702c
                u->move_to_slot = slot;                               // +0x52
            }
            // .c:186-209 speed: GetSpeed 0x49f3b0, damaged vehicles slower, crawling infantry >> 1.
            u->move_speed_fp = w.get_unit_speed_fp(*u, gd);
            const uint32_t spd = static_cast<uint32_t>(std::max<int32_t>(1, u->move_speed_fp));
            const uint32_t ax = static_cast<uint32_t>(iabs(u->x_fp - u->dpx_fp));   // .c:210-215
            const uint32_t ay = static_cast<uint32_t>(iabs(u->y_fp - u->dpy_fp));
            const uint32_t cheb = std::max(ax, ay);
            // .c:216-219: quotient > 0xff goes through Gruntmods 0x8fca60, which only logs and jumps
            // back to 0x494769 (disasm 0x8fca69), where the low byte is stored.
            const uint8_t steps = static_cast<uint8_t>(cheb / spd);
            u->move_steps = steps;                                    // .c:220-221
            u->move_half_steps = static_cast<int16_t>(steps >> 1);
            origmap::orig_494260_reserve_block_to(w, gd, *u);        // .c:222-262 tile bits
        }
    }
    // LAB_0049482e (.c:263)
    uint8_t dir;
    if (u->bf_x == u->bt_x && u->bf_y == u->bt_y) dir = u->facing;   // .c:264-266
    else dir = orig_45e020_dir(u->bf_x, u->bf_y, u->bt_x, u->bt_y);   // .c:268-269
    const uint8_t d = static_cast<uint8_t>((static_cast<int>(u->facing) - dir + 0x20) & 0x1f);   // .c:271-275
    if (d == 0) u->uflags &= 0xffffffdfu;                             // .c:276-278
    bool straight = false;
    if ((u->uflags & 0x20u) == 0 && (d < 7 || 0x18 < d)) {            // .c:279-281
        straight = true;
    } else {
        if ((u->uflags & 0x80000000u) != 0) u->uflags = (u->uflags & 0x3fffffffu) | 0x40000000u;   // .c:284-286
        u->uflags |= 0x20u;                                           // .c:287
    }
    orig_493eb0_turn_body(*u, dir, gd);                               // .c:289
    if (gd.units[u->type].has_independent_turret != 0) {              // .c:290-296 0x77e276
        if (u->bf_x != u->dest_x || u->bf_y != u->dest_y) {
            orig_493f40_turn_turret(*u, orig_45e020_dir(u->bf_x, u->bf_y, u->dest_x, u->dest_y), gd);
        }
    }
    if (straight) {                                                   // .c:297
        u->uflags &= 0x3fffffffu;                                     // .c:298-299
        // .c:300-302 log "Move unit but UFLAGS_BLOCKTOMARK..." only
        if (inf) inf_anim(*u, gd, 1);                                     // .c:303-305
        const int32_t sp = u->move_speed_fp;                          // .c:306-308
        const uint32_t half = static_cast<uint32_t>(sp) >> 1;
        int hx = px_trunc(u->x_fp);
        if (hx < static_cast<int>((static_cast<uint32_t>(u->dpx_fp) - half) >> 16)) u->x_fp += sp;   // .c:309-314
        else if (static_cast<int>((half + static_cast<uint32_t>(u->dpx_fp)) >> 16) < hx) u->x_fp -= sp;
        int hy = px_trunc(u->y_fp);
        if (hy < static_cast<int>((static_cast<uint32_t>(u->dpy_fp) - half) >> 16)) u->y_fp += sp;   // .c:315-321
        else if (static_cast<int>((half + static_cast<uint32_t>(u->dpy_fp)) >> 16) < hy) u->y_fp -= sp;
        const uint8_t st = static_cast<uint8_t>(static_cast<uint8_t>(u->move_steps) - 1u);   // .c:322-323
        u->move_steps = st;
        if (st < static_cast<uint8_t>(u->move_half_steps)) {          // .c:324
            u->move_half_steps = 0;                                   // .c:325
            release_from_and_advance(w, gd, ui);                      // .c:326-375
            u = &w.mission.units[static_cast<size_t>(ui)];
        }
    }
    orig_sync_legacy_fields(*u);
    return 1;
}

// ---------------------------------------------------------------------------------------------
// 0x495560 MoveUnitSimple(unit, side, releaseFrom, markTo): straight one-square moves without route
// finding (used by state 6/8 and, in the original, entering buildings 0x17 and carryall states).
// ---------------------------------------------------------------------------------------------
int orig_495560_move_unit_simple(GameWorld& w, const GameData& gd, int ui, bool release_from, bool mark_to) {
    UnitEntity* u = &w.mission.units[static_cast<size_t>(ui)];
    if (u->type >= gd.units.size()) return 0;
    const auto& ut = gd.units[u->type];
    const bool inf = ut.is_infantry != 0;                             // 0x495560.c:34
    // .c:35-39 log when the target is outside the map
    if (static_cast<uint8_t>(u->move_steps) == 0) {                   // .c:40
        if (u->bf_x == u->dest_x && u->bf_y == u->dest_y) return 0;   // .c:41-44
        const uint8_t ox = u->bf_x, oy = u->bf_y, tx = u->dest_x, ty = u->dest_y;   // .c:45-48
        if (u->st != 0x17 && !can_use(w, gd, tx, ty, ui, 0)) return 1;   // .c:49-52
        // .c:53-56 0x45e060 (0x45e060.c:19-21): the neighbour of blockFrom in direction 0x45e020(from, target)
        const OrigPt nx = origpath::orig_45de30_next_square(ox, oy, orig_45e020_dir(ox, oy, tx, ty));
        u->bt_x = static_cast<uint8_t>(nx.x);
        u->bt_y = static_cast<uint8_t>(nx.y);
        uint32_t spd;
        if (!inf) {                                                   // .c:57-71
            u->dpx_fp = static_cast<int32_t>(static_cast<uint32_t>(u->bt_x) * 0x200000u + 0x100000u);
            u->dpy_fp = static_cast<int32_t>(static_cast<uint32_t>(u->bt_y) * 0x200000u + 0x100000u);
            spd = static_cast<uint32_t>(std::max<int32_t>(1, ut.speed_fp));   // template +0x08 (0x77e258)
        } else {                                                      // .c:89-121
            const uint32_t f = w.mission.at(u->bt_x, u->bt_y).oflags;
            const uint8_t slot = pick_infantry_slot(f, u->sub_slot);
            u->dpx_fp = (kInfSubSlotX[slot] + static_cast<int>(u->bt_x) * 0x20) * 0x10000;
            u->dpy_fp = (kInfSubSlotY[slot] + static_cast<int>(u->bt_y) * 0x20) * 0x10000;
            u->move_to_slot = slot;
            // .c:125 *param_1 (+0x00). [bridge] +0x00 starts as the template speed (ModelAddUnit
            // 0x45593e.c:72); our units made outside the movement core start with 0 until MoveUnit sets it.
            spd = static_cast<uint32_t>(std::max<int32_t>(1, u->move_speed_fp != 0 ? u->move_speed_fp : ut.speed_fp));
        }
        const uint32_t cheb = std::max(static_cast<uint32_t>(iabs(u->x_fp - u->dpx_fp)),
                                       static_cast<uint32_t>(iabs(u->y_fp - u->dpy_fp)));
        const uint8_t steps = static_cast<uint8_t>(cheb / spd);       // .c:72-74 / :126-128
        u->move_steps = steps;
        u->move_half_steps = static_cast<int16_t>(steps >> 1);
        if (mark_to) {                                                // .c:78-87 / :129-151 (param_4 == 0 jumps
            origmap::orig_494260_reserve_block_to(w, gd, *u);         // to LAB_0049590b before both the tile
                                                                      // writes and the flag)
            u->uflags |= 0x10000000u;                                 // .c:153
        }
    }
    // LAB_0049590b (.c:155)
    uint8_t dir;
    if (u->bf_x == u->bt_x && u->bf_y == u->bt_y) dir = u->facing;
    else dir = orig_45e020_dir(u->bf_x, u->bf_y, u->bt_x, u->bt_y);
    if (u->facing == dir) {                                           // .c:163
        if (inf) inf_anim(*u, gd, 1);
        const int32_t sp = ut.speed_fp;                               // .c:168-170 template speed
        const int32_t half = sp / 2;
        auto trunc_px = [](int32_t v) { return static_cast<int>((static_cast<int64_t>(v) + ((v >> 31) & 0xffff)) >> 16); };
        const int hx = trunc_px(u->x_fp);                             // .c:171-178
        if (hx < trunc_px(u->dpx_fp - half)) u->x_fp += sp;
        else if (trunc_px(u->dpx_fp + half) < hx) u->x_fp -= sp;
        const int hy = trunc_px(u->y_fp);                             // .c:179-187
        if (hy < trunc_px(u->dpy_fp - half)) u->y_fp += sp;
        else if (trunc_px(u->dpy_fp + half) < hy) u->y_fp -= sp;
        if (ut.has_independent_turret != 0) orig_493f40_turn_turret(*u, dir, gd);   // .c:188-190
        const uint8_t st = static_cast<uint8_t>(static_cast<uint8_t>(u->move_steps) - 1u);   // .c:191-192
        u->move_steps = st;
        if (st < static_cast<uint8_t>(u->move_half_steps)) {          // .c:193
            u->move_half_steps = 0;
            if (release_from) {                                       // .c:195-216
                release_from_and_advance(w, gd, ui);
                u = &w.mission.units[static_cast<size_t>(ui)];
            } else {
                u->bf_x = u->bt_x;                                    // .c:217-219
                u->bf_y = u->bt_y;
                u->uflags &= 0xefffffffu;
            }
            orig_sync_legacy_fields(*u);
            return 1;
        }
    } else {
        orig_493eb0_turn_body(*u, dir, gd);                           // .c:225
        if (ut.has_independent_turret != 0) orig_493f40_turn_turret(*u, dir, gd);   // .c:226-228
    }
    orig_sync_legacy_fields(*u);
    return 1;
}

// ---------------------------------------------------------------------------------------------
// UpdateUnit 0x497b90 movement states
// ---------------------------------------------------------------------------------------------
void orig_497b90_state7_move(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    // .c:477-500 (case 5 = state 7), ground branch. 0x20000 (Death Hand missile) and 0x40 (aircraft) are
    // handled by origair::orig_dispatch_air_state (orig_air.cpp) before the bridge.
    if (orig_494260_move_unit(w, gd, audio, ui) != 0) return;         // .c:488-490
    UnitEntity& u = w.mission.units[static_cast<size_t>(ui)];
    if (!u.alive) return;
    const uint8_t prev = u.prev_st;                                   // .c:491
    if (prev != 1 && prev != 7 && prev != 0x12) {                     // .c:493-497
        w.set_unit_state(u, prev, gd);
        return;
    }
    w.set_unit_state(u, 2, gd);                                       // LAB_004997bc (.c:1986-1987)
}

void orig_497b90_state8_nudge(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    (void)audio;
    UnitEntity* u = &w.mission.units[static_cast<size_t>(ui)];
    const auto& ut = gd.units[u->type];
    const uint8_t side = u->side & 7u;
    if (ut.behavior == 2) {                                           // .c:531-535
        w.set_unit_state(*u, 2, gd);
        return;
    }
    uint8_t oside = 0xff;
    int occ = orig_4a5270_unit_on_tile(w, gd, static_cast<uint32_t>(u->dest_x) << 5,
                                       static_cast<uint32_t>(u->dest_y) << 5, &oside);   // .c:538-540
    bool simple = (occ < 0);
    if (!simple) {
        if (side == oside) {                                          // .c:556
            const auto& o = w.mission.units[static_cast<size_t>(occ)];
            const bool o_inf = (o.type < gd.units.size()) && gd.units[o.type].is_infantry != 0;
            if (o_inf && ut.is_infantry != 0 &&
                (origpath::orig_44da90_free_infantry_slot(w.mission.at(u->dest_x, u->dest_y).oflags) != 0 ||
                 (u->bt_x == u->dest_x && u->bt_y == u->dest_y))) {
                occ = -1;                                             // LAB_00499075
            }
        } else if (w.mission.diplomacy[side][oside & 7u] != 0 &&
                   can_use(w, gd, u->dest_x, u->dest_y, ui, 0)) {     // .c:569-572
            occ = -1;
        }
        simple = (occ < 0 || occ == ui);                              // .c:573
        if (!simple && w.mission.diplomacy[side][oside & 7u] == 0) {  // .c:574-577
            orig_497af0_move_aside(w, gd, ui, side, u->dest_x, u->dest_y);
        }
    }
    if (simple) {                                                     // LAB_004990af (.c:541-549)
        if (orig_495560_move_unit_simple(w, gd, ui, true, true) == 0) {
            u = &w.mission.units[static_cast<size_t>(ui)];
            w.set_unit_state(*u, ut.behavior == 1 ? 0xc : 2, gd);
        }
    }
    u = &w.mission.units[static_cast<size_t>(ui)];
    if (static_cast<uint8_t>(u->move_steps) != 0) return;            // .c:580
    if (orig_49d280_on_building(w, *u)) return;                       // .c:581-583
    if (ut.behavior == 1) {                                           // .c:584-588
        w.set_unit_state(*u, 0xc, gd);
        return;
    }
    w.set_unit_state(*u, 2, gd);                                      // .c:589 -> LAB_004997bc
}

void orig_497b90_state9_move_aside(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity* u = &w.mission.units[static_cast<size_t>(ui)];
    const uint8_t side = u->side & 7u;
    if (static_cast<uint8_t>(u->move_steps) != 0) {                   // .c:593-596
        orig_494260_move_unit(w, gd, audio, ui);
        return;
    }
    const uint8_t bx = u->bf_x, by = u->bf_y;                         // .c:597-598
    int ox = 0, oy = 0;
    if (!orig_45dee0_free_adjacent(w, gd, bx, by, ui, side, &ox, &oy, 0)) {   // .c:599-600
        bool any = false;
        for (int dir = 0; dir < 0x20; dir += 4) {                     // .c:603-617
            const OrigPt t = origpath::orig_45de30_next_square(bx, by, dir);
            uint8_t oside = 0xff;
            const int k = orig_4a5270_unit_on_tile(w, gd, static_cast<uint32_t>(t.x) << 5,
                                                   static_cast<uint32_t>(t.y) << 5, &oside);
            if (k >= 0 && w.mission.diplomacy[side][oside & 7u] == 0) {
                auto& o = w.mission.units[static_cast<size_t>(k)];
                if (orig_49f4a0_can_take_order(o, 0) && o.st != 7 && o.st != 0x1a && o.st != 0xb && o.st != 9) {
                    w.set_unit_state(o, 9, gd);
                    any = true;
                }
            }
        }
        if (any) return;                                              // .c:618
    } else {
        u->dest_x = static_cast<uint8_t>(ox);                         // .c:621-622
        u->dest_y = static_cast<uint8_t>(oy);
        if (u->prev_st == 3) {                                        // .c:623-626 guard post follows
            u->saved_goal_tx = static_cast<int16_t>(static_cast<uint8_t>(ox));
            u->saved_goal_ty = static_cast<int16_t>(static_cast<uint8_t>(oy));
            // [bridge] our Guard order keeps its post in guard_x_fp/guard_y_fp
            u->guard_x_fp = (ox * 32 + 16) << 16;
            u->guard_y_fp = (oy * 32 + 16) << 16;
        }
        if (orig_494260_move_unit(w, gd, audio, ui) != 0) {           // .c:627
            u = &w.mission.units[static_cast<size_t>(ui)];
            if ((u->uflags & 0x10000000u) == 0) return;               // .c:628
            w.set_unit_state(*u, 7, gd);                              // LAB_004991a3 (.c:629)
            return;
        }
    }
    u = &w.mission.units[static_cast<size_t>(ui)];
    if (!u->alive) return;
    const uint8_t prev = u->prev_st;                                  // .c:632-636
    if (prev != 1 && prev != 0x12) {
        w.set_unit_state(*u, prev, gd);
        return;
    }
    w.set_unit_state(*u, 2, gd);                                      // LAB_004997bc
}

void orig_497b90_stateA_clear_obstacle(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity& u = w.mission.units[static_cast<size_t>(ui)];
    if (static_cast<uint8_t>(u.move_steps) != 0) {                    // .c:636, :652-654
        orig_494260_move_unit(w, gd, audio, ui);
        return;
    }
    const uint32_t f = w.mission.in_bounds(u.dest_x, u.dest_y) ? w.mission.at(u.dest_x, u.dest_y).oflags : 0u;
    if ((f & 0x3f8u) == 0 || (f & 7u) == (u.side & 7u)) {            // .c:637-642
        u.dest_x = static_cast<uint8_t>(u.saved_goal_tx);             // .c:643-644
        u.dest_y = static_cast<uint8_t>(u.saved_goal_ty);
        u.route_mode = 0;                                             // .c:645
        w.set_unit_state(u, u.prev_st, gd);                           // .c:646
    }
    else {
        origcombat::orig_496ff0_attack_tile(w, gd, audio, ui);      // .c:649-650
    }
}

// ---------------------------------------------------------------------------------------------
// Object index pool
// ---------------------------------------------------------------------------------------------
uint16_t orig_46bd40_alloc_index(GameWorld& w, uint8_t side) {
    side &= 7u;
    auto& fr = w.obj_freed[side];
    if (!fr.empty()) {                                                // tail = most recently freed
        const uint16_t v = fr.back();
        fr.pop_back();
        return v;
    }
    if (w.obj_fresh_top[side] >= 0) return static_cast<uint16_t>(w.obj_fresh_top[side]--);
    return 0xFFFFu;  // pool exhausted (0x455870.c:43-48 "ReachedUnitLimit")
}

void orig_46bdb0_free_index(GameWorld& w, uint8_t side, uint16_t index) {
    if (index == 0xFFFFu) return;
    w.obj_freed[side & 7u].push_back(index);
}

void orig_update_object_indices(GameWorld& w, int side) {
    // [GAP, kept by user decision 2026-12-03, ask_user.md #2] In the original the pool of 1000 objects per side is shared by units, buildings,
    // bullets and explosions (0x455870 / 0x4563b0 / 0x456a30 / 0x456df0 all pop 0x46bd40), and a
    // unit's slot is freed only when its death state 0x11 ends. Here only units take indices, freed
    // when they are found dead at the start of their side's pass. Deterministic on every peer.
    // A unit that changed side (ChangeUnitOwner 0x46d2e0 moves the object into the new side's pool) gives
    // its index back to the old pool here and gets a new one in its new side's pass.
    // Units killed by KillUnit keep their index through state 0x11 (UpdateUnit returns 0 and the object
    // is deleted only when the +0x2f countdown ends: origcombat::orig_497b90_state11 frees it then).
    // Buildings take indices from the same pool (0x4563b0 -> 0x46bd40), after this side's units.
    auto& units = w.mission.units;
    for (auto& u : units) {
        if (u.obj_index == 0xFFFFu || u.obj_pool_side != side) continue;
        if (u.alive && (u.side & 7) == side) continue;
        if (origcombat::is_dying(u)) continue;
        orig_46bdb0_free_index(w, static_cast<uint8_t>(side), u.obj_index);
        u.obj_index = 0xFFFFu;
        u.obj_pool_side = 0xFF;
    }
    auto& bldgs = w.mission.buildings;
    for (auto& b : bldgs) {
        if (b.obj_index == 0xFFFFu || b.obj_pool_side != side) continue;
        if (b.alive && (b.side & 7) == side) continue;
        orig_46bdb0_free_index(w, static_cast<uint8_t>(side), b.obj_index);
        b.obj_index = 0xFFFFu;
        b.obj_pool_side = 0xFF;
    }
    for (auto& u : units) {
        if ((u.side & 7) != side || !u.alive || u.obj_index != 0xFFFFu) continue;
        u.obj_index = orig_46bd40_alloc_index(w, static_cast<uint8_t>(side));
        u.obj_pool_side = static_cast<uint8_t>(side);
    }
    for (auto& b : bldgs) {
        if ((b.side & 7) != side || !b.alive || b.obj_index != 0xFFFFu) continue;
        b.obj_index = orig_46bd40_alloc_index(w, static_cast<uint8_t>(side));
        b.obj_pool_side = static_cast<uint8_t>(side);
    }
}

// ---------------------------------------------------------------------------------------------
// Bridge (not original). Rules:
//  * order -> st: whenever our order layer changes u.order, the original state it stands for is
//    entered with SetState 0x49deb0 (prevState cleared first, as ProcessOrder does for moves,
//    0x457810.c:80-86). A transition SetState refuses is forced, so `st` never disagrees with
//    `order` (it is only read by the movement core).
//  * goal -> dest: our states express "go there" as u.path = {goal}. A new goal is copied into
//    dest +0x48/+0x49 (Move orders re-enter state 7 like a new ProcessOrder move; other states drop
//    the stored route when the goal square changes). An emptied u.path means "stop after the
//    current step".
//  * states 8 / 9 and state 7 entered by MoveAside run only the original code ("core walk"); the
//    order layer of that unit is suspended until SetState(prevState) brings the old state back.
//  * every ground step goes through MoveUnit 0x494260.
// ---------------------------------------------------------------------------------------------
uint8_t orig_state_for_order(UnitOrder o) {
    switch (o) {
        case UnitOrder::Idle: return 2;
        case UnitOrder::Move:
        case UnitOrder::ForceMove: return 7;
        case UnitOrder::Guard: return 3;              // ProcessOrder 0x457810.c:231-240 guard -> SetState 3
        case UnitOrder::AttackUnit: return 4;
        case UnitOrder::AttackBuilding: return 5;
        case UnitOrder::AttackGround: return 6;
        case UnitOrder::CaptureBuilding: return 5;    // engineers/saboteurs attack the building (0x496d10)
        case UnitOrder::RepairAtPad: return 0x18;
        case UnitOrder::HarvestSeekSpice: return 0xb;
        case UnitOrder::HarvestMine: return 0xc;
        case UnitOrder::HarvestReturn: return 0xd;
        case UnitOrder::HarvestDockTip: return 0xe;
        case UnitOrder::HarvestUnload: return 0xf;
        case UnitOrder::HarvestDockLower: return 0x10;
        case UnitOrder::DeployMCV: return 0x1e;
        case UnitOrder::ClearObstacle: return 0xa;
    }
    return 2;
}

void orig_sync_legacy_fields(UnitEntity& u) {
    const bool marked = (u.uflags & 0x10000000u) != 0;
    const bool stepping = marked || static_cast<uint8_t>(u.move_steps) != 0;
    u.move_from_tx = stepping ? static_cast<int16_t>(u.bf_x) : int16_t(-1);
    u.move_from_ty = stepping ? static_cast<int16_t>(u.bf_y) : int16_t(-1);
    u.move_to_tx = stepping ? static_cast<int16_t>(u.bt_x) : int16_t(-1);
    u.move_to_ty = stepping ? static_cast<int16_t>(u.bt_y) : int16_t(-1);
    u.move_from_released = !marked;
    u.turning_in_place = (u.uflags & 0x20u) != 0;
    const bool has_goal = (u.dest_x != u.bf_x || u.dest_y != u.bf_y);
    u.move_goal_tx = has_goal ? static_cast<int16_t>(u.dest_x) : int16_t(-1);
    u.move_goal_ty = has_goal ? static_cast<int16_t>(u.dest_y) : int16_t(-1);
}

namespace {

UnitOrder legacy_arrival_order(const GameWorld& w, const GameData& gd, const UnitEntity& u) {
    // Our order layer's choice after a Move ends (unchanged from the pre-5c movement code).
    const auto& ut = gd.units[u.type];
    const bool has_w = ut.primary_weapon >= 0 || ut.secondary_weapon >= 0;
    // (the pre-8b AI's "flank waypoint" group exception is gone with its groups)
    const bool human = w.side_is_human[u.side & 7u] || (!w.is_multiplayer && u.side == w.player_side());
    const bool ai_combat_u = !human && has_w && ut.behavior != 1 && ut.behavior != 6;
    return ai_combat_u ? UnitOrder::Guard : UnitOrder::Idle;
}

void bridge_after(GameWorld& w, const GameData& gd, int ui) {
    UnitEntity& u = w.mission.units[static_cast<size_t>(ui)];
    if (!u.alive) return;
    if (u.st == 0xa && u.order != UnitOrder::ClearObstacle) {
        // GetNextSquare 0x4936a0.c:197-207 entered state 10 (shoot the enemy on the next square)
        u.saved_order = u.order;
        u.order = UnitOrder::ClearObstacle;
        u.bridge_order = u.order;
        u.target_ground_x_fp = (u.dest_x * 32 + 16) << 16;
        u.target_ground_y_fp = (u.dest_y * 32 + 16) << 16;
    } else if (u.st != 0xa && u.order == UnitOrder::ClearObstacle) {
        // state 10 ended (0x497b90.c:646 SetState(prevState))
        u.order = (u.saved_order == UnitOrder::ClearObstacle) ? UnitOrder::Move : u.saved_order;
        u.bridge_order = u.order;
        // the interrupted goal (+0x50/+0x51 -> +0x48/+0x49) is the goal of our order again
        u.bridge_goal_x = static_cast<int16_t>(u.dest_x);
        u.bridge_goal_y = static_cast<int16_t>(u.dest_y);
        u.path.assign(1, TileCoord{u.dest_x, u.dest_y});  // our order code may have dropped it while firing
        u.path_index = 0;
    }
    if ((u.order == UnitOrder::Move || u.order == UnitOrder::ForceMove) && u.st != 7 && u.st != 0xa &&
        u.st != 9 && u.st != 8) {
        // state 7 ended (0x497b90.c:491-497): the move order is over
        const auto& ut = gd.units[u.type];
        u.path.clear();
        u.path_index = 0;
        u.bridge_goal_x = u.bridge_goal_y = -1;
        u.guard_x_fp = u.x_fp;
        u.guard_y_fp = u.y_fp;
        if (ut.is_infantry) u.anim_frame = 0;
        u.order = legacy_arrival_order(w, gd, u);
        // bridge_order stays Move: orig_bridge_prepare enters the new order's state next tick
    }
    orig_sync_legacy_fields(u);
}

}  // namespace

bool orig_bridge_is_core_walk(const UnitEntity& u) {
    if (u.st == 8 || u.st == 9) return true;
    if (u.st == 7 && u.order != UnitOrder::Move && u.order != UnitOrder::ForceMove &&
        u.order != UnitOrder::ClearObstacle)
        return true;  // state 7 entered from MoveAside (0x497b90.c:629)
    return false;
}

namespace {
void bridge_goal(GameWorld& w, const GameData& gd, UnitEntity& u);
}  // namespace

void orig_reseat_at_rest(GameWorld& w, UnitEntity& u) {
    // Code outside the movement core placed the unit (spawn, carryall drop, MCV, crate, load, tests):
    // re-seat blockFrom/blockTo on the square of its position, as ModelAddUnit 0x45593e.c:93-104 does at
    // creation. At rest the original always has the pixel position inside blockFrom (MoveUnit stops
    // within speed/2 + 1 px of the square centre), so this is a no-op for units the core moved.
    if ((u.uflags & 0x10000000u) != 0 || static_cast<uint8_t>(u.move_steps) != 0) return;
    const int tx = std::clamp((u.x_fp >> 16) / 32, 0, std::max(0, static_cast<int>(w.mission.width) - 1));
    const int ty = std::clamp((u.y_fp >> 16) / 32, 0, std::max(0, static_cast<int>(w.mission.height) - 1));
    if (tx == u.bf_x && ty == u.bf_y) return;
    const bool dest_here = (u.dest_x == u.bf_x && u.dest_y == u.bf_y);
    u.bf_x = u.bt_x = static_cast<uint8_t>(tx);
    u.bf_y = u.bt_y = static_cast<uint8_t>(ty);
    if (dest_here) {
        u.dest_x = u.bf_x;
        u.dest_y = u.bf_y;
    }
}

void bridge_enter_order(GameWorld& w, const GameData& gd, UnitEntity& u) {
    const uint8_t cur = u.st;
    const uint8_t ns = orig_state_for_order(u.order);
    const uint8_t keep_prev = u.prev_st;
    u.prev_st = OrigState::None;
    if (w.set_unit_state(u, ns, gd)) {
        u.bridge_order = u.order;
        // ProcessOrder 0x457810: the order's goal / building go into +0x48/+0x50/+0x58/+0x5a
        if (origstates::is_ported_state(u.st)) origstates::on_order_entered(w, gd, u);
        return;
    }
    if (origstates::is_ported_state(cur) || origstates::is_ported_state(ns)) {
        // SetState 0x49deb0 refused (e.g. Devastator 0x1f, MCV 0x1e, docking 0xe..0x10): the original
        // keeps its state, so our order goes back to the one that mirrors it.
        u.prev_st = keep_prev;
        u.order = origstates::is_ported_state(cur) ? origstates::order_for_state(u) : u.bridge_order;
        u.bridge_order = u.order;
        if (origstates::is_ported_state(cur)) origstates::sync_order(w, gd, u);
        return;
    }
    u.st = ns;  // forced: see the rules above (states not ported yet)
    u.bridge_order = u.order;
}

void orig_bridge_prepare(GameWorld& w, const GameData& gd, int ui) {
    UnitEntity& u = w.mission.units[static_cast<size_t>(ui)];
    // 1. placed from outside the movement core
    orig_reseat_at_rest(w, u);
    // 2. order -> state
    if (u.order != u.bridge_order) bridge_enter_order(w, gd, u);
    // 3. goal -> dest
    bridge_goal(w, gd, u);
}

namespace {

void bridge_goal(GameWorld& w, const GameData& gd, UnitEntity& u) {
    if (orig_bridge_is_core_walk(u) || u.st == 0xa) return;
    if (origstates::is_ported_state(u.st)) return;  // orig_states.cpp owns +0x48/+0x49
    if (!u.path.empty()) {
        const auto& g = u.path.back();
        const int gx = std::clamp(g.x, 0, std::max(0, static_cast<int>(w.mission.width) - 1));
        const int gy = std::clamp(g.y, 0, std::max(0, static_cast<int>(w.mission.height) - 1));
        if (gx != u.bridge_goal_x || gy != u.bridge_goal_y) {
            u.bridge_goal_x = static_cast<int16_t>(gx);
            u.bridge_goal_y = static_cast<int16_t>(gy);
            if (u.order == UnitOrder::Move || u.order == UnitOrder::ForceMove) {
                // a new move order: ProcessOrder 0x457810.c:80-86 SetState(7), +0x14 = 1, +0x48/+0x49
                w.set_unit_state(u, 7, gd);
                u.prev_st = OrigState::None;
            } else if (u.dest_x != gx || u.dest_y != gy) {
                u.path_len74 = 0;  // [bridge] the state chasing this goal moved it: drop the old route
            }
            u.dest_x = static_cast<uint8_t>(gx);
            u.dest_y = static_cast<uint8_t>(gy);
        }
    } else if (u.bridge_goal_x >= 0) {
        // our state dropped its goal: finish the step in progress only
        u.bridge_goal_x = u.bridge_goal_y = -1;
        if ((u.uflags & 0x10000000u) != 0) {
            u.dest_x = u.bt_x;
            u.dest_y = u.bt_y;
        } else {
            u.dest_x = u.bf_x;
            u.dest_y = u.bf_y;
            if (static_cast<uint8_t>(u.move_steps) == 0) {
                u.bt_x = u.bf_x;
                u.bt_y = u.bf_y;
            }
        }
    }
}

}  // namespace

void orig_bridge_run_core_walk(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    const uint8_t st = w.mission.units[static_cast<size_t>(ui)].st;
    if (st == 8) orig_497b90_state8_nudge(w, gd, audio, ui);
    else if (st == 9) orig_497b90_state9_move_aside(w, gd, audio, ui);
    else orig_497b90_state7_move(w, gd, audio, ui);
    bridge_after(w, gd, ui);
}

void orig_bridge_drive(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui) {
    UnitEntity& u = w.mission.units[static_cast<size_t>(ui)];
    // an order changed during this update (our state code): enter its state now
    if (u.order != u.bridge_order) bridge_enter_order(w, gd, u);
    if (u.st == 7 && (u.order == UnitOrder::Move || u.order == UnitOrder::ForceMove)) {
        bridge_goal(w, gd, u);
    }
    if (u.st == 7 && (u.order == UnitOrder::Move || u.order == UnitOrder::ForceMove)) {
        orig_497b90_state7_move(w, gd, audio, ui);
    } else if (u.st == 0xa) {
        orig_497b90_stateA_clear_obstacle(w, gd, audio, ui);
    } else {
        // the goal our state code set during this update (u.path = {goal})
        bridge_goal(w, gd, u);
        // [bridge] states whose movement is not ported yet (attack 3/4/5/6, harvest 0xb..0x10,
        // repair 0x18, MCV 0x1e, idle finishing a step): they call MoveUnit like the original
        // state code does once it has set the destination.
        const bool pending = !u.path.empty() || static_cast<uint8_t>(u.move_steps) != 0 ||
                             (u.uflags & 0x10000000u) != 0 || u.bt_x != u.bf_x || u.bt_y != u.bf_y ||
                             u.dest_x != u.bf_x || u.dest_y != u.bf_y;
        if (pending) {
            if (orig_494260_move_unit(w, gd, audio, ui) == 0) {
                UnitEntity& v = w.mission.units[static_cast<size_t>(ui)];
                v.path.clear();
                v.path_index = 0;
                v.bridge_goal_x = v.bridge_goal_y = -1;
            }
        }
    }
    bridge_after(w, gd, ui);
}

}  // namespace origmove
}  // namespace d2k
