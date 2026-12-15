// orig_events.cpp — see orig_events.h for the list of ported functions and the record layouts.
//
// Evidence rule: every statement cites the original .c line or disassembly address it ports.
// Roadmap 9b (filters, raw object layer, remaining actions) follows the same rule; what is still not
// ported is listed at the `default:` of the action dispatcher and marked [TODO] / [n/a] in place.
#include "game/orig_events.h"

#include "game/orig_production.h"

#include "game/orig_air.h"
#include "game/orig_ai.h"
#include "game/orig_building.h"
#include "game/orig_combat.h"
#include "game/orig_input.h"
#include "game/orig_move.h"
#include "game/orig_map.h"
#include "game/orig_orders.h"
#include "game/orig_states.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace d2k {
namespace origevents {

namespace {

// ---------------------------------------------------------------------------------------------
// Record access
// ---------------------------------------------------------------------------------------------
uint8_t* C(GameWorld& w, uint32_t i) { return w.evs.cond[i & 0xffu].data(); }
int32_t rd32(const uint8_t* p) { int32_t v; std::memcpy(&v, p, 4); return v; }
void wr32(uint8_t* p, int32_t v) { std::memcpy(p, &v, 4); }

uint8_t* E(GameWorld& w, int i) {
    static std::array<uint8_t, 72> dummy{};
    if (i < 0 || i >= kMaxEvents || static_cast<size_t>(i) >= w.evs.ev.size()) { dummy.fill(0); return dummy.data(); }
    return w.evs.ev[static_cast<size_t>(i)].data();
}
// Byte `off` bytes after the start of event `i`; the original arrays are contiguous, so a unit list
// longer than the record (0x8e8d70 memcpy of num_units bytes from +0x2f) reads the next record.
uint8_t ev_byte(GameWorld& w, int i, int off) {
    // offsets come from script variables in a custom .MIS: outside the event table they read 0
    const int64_t abs = static_cast<int64_t>(i) * 72 + off;
    if (abs < 0 || abs >= static_cast<int64_t>(kMaxEvents) * 72) return 0;
    return E(w, static_cast<int>(abs / 72))[abs % 72];
}
uint8_t ev_type(GameWorld& w, int i) { return E(w, i)[0x0d]; }

// Variables (DAT_009b9d20, 12 bytes each). Indices come from record bytes or from variable values;
// an index outside 0..255 reads / writes other memory in the original, here it reads 0 / is ignored.
int32_t var(const GameWorld& w, int32_t i) {
    return (i >= 0 && i < kVars) ? w.mission.mission_vars[static_cast<size_t>(i)] : 0;
}
// 0x8e76e0(mask, bit, value)
int32_t ind(const GameWorld& w, uint32_t mask, uint32_t bit, int32_t v) {
    return ((mask >> (bit & 0x1f)) & 1u) ? var(w, v) : v;
}

// ---------------------------------------------------------------------------------------------
// Objects of the original side lists
// ---------------------------------------------------------------------------------------------
bool in_unit_list(const UnitEntity& u) { return u.alive || origcombat::is_dying(u); }

// 0x4a4740(side, index) -> index into mission.buildings (-1 = none)
int bldg_by_index(const GameWorld& w, uint8_t side, uint16_t index) {
    if (index == 0xffffu) return -1;
    const auto& bs = w.mission.buildings;
    for (size_t i = 0; i < bs.size(); ++i) {
        if (bs[i].alive && bs[i].obj_index == index && (bs[i].side & 7u) == (side & 7u)) return static_cast<int>(i);
    }
    return -1;
}

// Entity id of an object index (our order nodes carry entity ids, roadmap 7 bridge).
int unit_id_of(const GameWorld& w, uint8_t side, int16_t index) {
    const int ui = origair::unit_by_index(w, side, static_cast<uint16_t>(index));
    return ui >= 0 ? w.mission.units[static_cast<size_t>(ui)].id : 0;
}
int bldg_id_of(const GameWorld& w, uint8_t side, int16_t index) {
    const int bi = bldg_by_index(w, side, static_cast<uint16_t>(index));
    return bi >= 0 ? w.mission.buildings[static_cast<size_t>(bi)].id : 0;
}

void set_win(GameWorld& w, AudioEngine* audio) {
    if (w.outcome == MissionOutcome::Playing) {
        w.outcome = MissionOutcome::Victory;
        w.outcome_ticks = 0;
        w.play_eva_voice("MWIN", audio);   // [presentation]
    }
}
void set_lose(GameWorld& w, AudioEngine* audio) {
    if (w.outcome == MissionOutcome::Playing) {
        w.outcome = MissionOutcome::Defeat;
        w.outcome_ticks = 0;
        w.play_eva_voice("MFAIL", audio);  // [presentation]
    }
}

// ---------------------------------------------------------------------------------------------
// Raw object layer (roadmap 9b). The Gruntmods filters and the raw field events address CUnit /
// CBuilding / CTile / timed-object / CBullet / CExplosion bytes by their original offsets. Every
// offset that one of our fields mirrors is read from / written to that field (offset table below,
// each line names the original writer or reader that fixed the offset); every other byte of the
// 0x94-byte object lives in UnitEntity::rawx / BuildingEntity::rawx, so a value a mission script
// stores there reads back exactly as in the original (the engine itself never reads those bytes).
// ---------------------------------------------------------------------------------------------
int32_t sx8(uint32_t v) { return static_cast<int8_t>(v & 0xffu); }
int32_t sx16(uint32_t v) { return static_cast<int16_t>(v & 0xffffu); }

// Unit template 0x77e250 + type * 0x100 (= the Templates.bin unit record, UnitTemplate::raw).
uint8_t ut_b(const GameData& gd, uint32_t type, int off) {
    return (type < gd.units.size() && off >= 0 && off < 256) ? gd.units[type].raw[off] : 0;
}
int32_t ut_i(const GameData& gd, uint32_t type, int off) {
    return static_cast<int32_t>(ut_b(gd, type, off) | (ut_b(gd, type, off + 1) << 8) | (ut_b(gd, type, off + 2) << 16) |
                                (static_cast<uint32_t>(ut_b(gd, type, off + 3)) << 24));
}
// Building template 0x6dc540 + type * 0x10c (BuildingTemplate::raw).
uint8_t bt_b(const GameData& gd, uint32_t type, int off) {
    return (type < gd.buildings.size() && off >= 0 && off < 0x10c) ? gd.buildings[type].raw[off] : 0;
}
int32_t bt_i(const GameData& gd, uint32_t type, int off) {
    return static_cast<int32_t>(bt_b(gd, type, off) | (bt_b(gd, type, off + 1) << 8) | (bt_b(gd, type, off + 2) << 16) |
                                (static_cast<uint32_t>(bt_b(gd, type, off + 3)) << 24));
}
// Weapon template 0x782068 + w * 0x1c (fields of WeaponTemplate, offsets as in templates.h).
int32_t wp_f(const GameData& gd, int wpn, int off) {
    if (wpn < 0 || static_cast<size_t>(wpn) >= gd.weapons.size()) return 0;
    const auto& t = gd.weapons[static_cast<size_t>(wpn)];
    switch (off) {
        case 0x00: return t.speed_fp;
        case 0x04: return t.damage;
        case 0x08: return static_cast<int32_t>(t.flags);
        case 0x0c: return t.fire_sound_id;
        case 0x10: return t.art_group;
        case 0x11: return t.explosion_type;
        case 0x12: return t.trail_explosion;
        case 0x13: return t.anim_frame_delay;
        case 0x14: return t.can_target_air;
        case 0x15: return t.warhead_type;
        case 0x18: return t.range_px;
        default: return 0;
    }
}

// 0x4a4660(side) + 0x30 + index * 0x94: the object slot of the side's pool; +0x90 = 1 unit, 2 building.
struct Obj {
    int kind = 0;
    int i = -1;   // into mission.units / mission.buildings
};
Obj obj_at(const GameWorld& w, int side, int index) {
    Obj o;
    if (static_cast<int16_t>(index) < 0) return o;   // 0xffff = none ([bridge] other negatives: no slot)
    const int ui = origair::unit_by_index(w, static_cast<uint8_t>(side & 7), static_cast<uint16_t>(index));
    if (ui >= 0) { o.kind = 1; o.i = ui; return o; }
    const int bi = bldg_by_index(w, static_cast<uint8_t>(side & 7), static_cast<uint16_t>(index));
    if (bi >= 0) { o.kind = 2; o.i = bi; }
    return o;
}
// (side, index) of an entity id of our target / attacker fields; index -1 = none.
void ref_of_id(const GameWorld& w, int id, bool is_bldg, bool air, uint32_t* side, int32_t* idx) {
    *idx = -1;
    if (id == 0) return;
    if (!is_bldg) {
        const origcombat::ObjRef r = origcombat::resolve_target(w, id, air);
        if (r.kind == origcombat::kObjUnit || r.kind == origcombat::kObjAir) {
            const auto& t = w.mission.units[static_cast<size_t>(r.index)];
            *side = t.side & 7u;
            *idx = sx16(t.obj_index);
            return;
        }
        if (r.kind == origcombat::kObjBldg) {
            const auto& t = w.mission.buildings[static_cast<size_t>(r.index)];
            *side = t.side & 7u;
            *idx = sx16(t.obj_index);
        }
        return;
    }
    const BuildingEntity* b = w.find_building(id < 0 ? -id : id);
    if (b) { *side = b->side & 7u; *idx = sx16(b->obj_index); }
}
// Entity id in our convention for the object at (side, index) (0 = none); used by raw writes of
// +0x0c / +0x26 (unit target), +0x2c / +0x3c (building target), +0x30 / +0x32, +0x50 / +0x52.
int id_of_ref(const GameWorld& w, uint32_t side, int32_t idx, bool* is_bldg, bool* air) {
    const Obj o = obj_at(w, static_cast<int>(side), idx);
    *is_bldg = o.kind == 2;
    *air = o.kind == 1 && (w.mission.units[static_cast<size_t>(o.i)].uflags & 0x40u) != 0;
    if (o.kind == 1) return w.mission.units[static_cast<size_t>(o.i)].id;
    if (o.kind == 2) return w.mission.buildings[static_cast<size_t>(o.i)].id;
    return 0;
}

// ---- CUnit (0x94 bytes) ----
struct Field {
    int base = 0, size = 0;
    uint32_t v = 0;
};
// The mirrored CUnit fields (offset: our field; evidence in mission.h next to each field).
bool unit_field(const GameWorld& w, const GameData& gd, const UnitEntity& u, int off, Field* f) {
    auto F = [&](int b, int s, uint32_t v) {
        if (off < b || off >= b + s) return false;
        f->base = b; f->size = s; f->v = v;
        return true;
    };
    uint32_t ts = 0, as = u.last_attacker_side;
    int32_t ti = -1, ai = -1;
    if ((off >= 0x0c && off < 0x0e) || off == 0x26) {
        ref_of_id(w, origcombat::combat_target_id(u), false, u.target_is_air, &ts, &ti);   // +0x0c / +0x26
    }
    if (off >= 0x32 && off < 0x34 && u.last_attacker_id != 0) {
        uint32_t s2 = 0;
        ref_of_id(w, u.last_attacker_id, false, false, &s2, &ai);                          // +0x32 (0x8fc8c0.c:149)
    }
    const uint8_t tb = ut_b(gd, u.type, 0x2d);
    const uint32_t f08 = (u.uflags & ~0x400140u) | origmove::orig_flags_400140(u);
    return F(0x00, 4, static_cast<uint32_t>(u.move_speed_fp)) || F(0x04, 4, static_cast<uint32_t>(u.hp)) ||
           F(0x08, 4, f08) || F(0x0c, 2, static_cast<uint32_t>(ti)) || F(0x0e, 1, u.tag) || F(0x0f, 1, u.sel0f) ||
           F(0x10, 4, u.st) || F(0x14, 4, u.prev_st) || F(0x18, 1, u.type) || F(0x19, 1, u.selected ? 1u : 0u) ||
           F(0x1a, 1, u.move_turn_cd) || F(0x1b, 1, u.turret_turn_cd) || F(0x1c, 1, static_cast<uint32_t>(u.fire_cooldown)) ||
           F(0x1e, 1, u.f1e) || F(0x20, 1, u.inf_act20) || F(0x24, 1, u.prone ? 1u : 0u) || F(0x25, 1, u.f25) ||
           F(0x26, 1, ti == -1 ? 0u : ts) || F(0x27, 1, u.smoke_timer) || F(0x28, 1, u.group28) ||
           F(0x29, 1, tb == 4 ? static_cast<uint32_t>(u.cloak_energy) : u.f29) ||   // saboteur energy = +0x29
           F(0x2a, 1, u.ticks_since_attacked) || F(0x2b, 1, u.fired_ago) || F(0x2c, 1, u.stationary_ticks) ||
           F(0x2d, 1, u.original_side) || F(0x2e, 1, static_cast<uint32_t>(u.deviate_timer)) || F(0x2f, 1, u.corpse2f) ||
           F(0x30, 1, as) || F(0x31, 1, u.stealth_fade_step) || F(0x32, 2, static_cast<uint32_t>(ai)) ||
           F(0x34, 4, static_cast<uint32_t>(u.x_fp)) || F(0x38, 4, static_cast<uint32_t>(u.y_fp)) ||
           F(0x3c, 4, static_cast<uint32_t>(u.z_fp)) || F(0x40, 4, static_cast<uint32_t>(u.dpx_fp)) ||
           F(0x44, 4, static_cast<uint32_t>(u.dpy_fp)) || F(0x48, 1, u.dest_x) || F(0x49, 1, u.dest_y) ||
           F(0x4a, 1, u.bf_x) || F(0x4b, 1, u.bf_y) || F(0x4c, 1, u.bt_x) || F(0x4d, 1, u.bt_y) ||
           F(0x4e, 1, static_cast<uint32_t>(u.move_half_steps)) || F(0x4f, 1, static_cast<uint32_t>(u.move_steps)) ||
           F(0x50, 1, static_cast<uint32_t>(u.saved_goal_tx)) || F(0x51, 1, static_cast<uint32_t>(u.saved_goal_ty)) ||
           F(0x52, 1, u.move_to_slot) || F(0x53, 1, u.sub_slot) || F(0x54, 1, u.facing) || F(0x55, 1, u.turret_facing) ||
           F(0x56, 1, u.idle_turret_goal) || F(0x58, 2, u.ref58) || F(0x5a, 2, static_cast<uint32_t>(u.repair_pad5a)) ||
           (off >= 0x5c && off < 0x68 && F(off, 1, u.route_x[off - 0x5c])) ||
           (off >= 0x68 && off < 0x74 && F(off, 1, u.route_y[off - 0x68])) || F(0x74, 1, u.path_len74) ||
           F(0x75, 1, u.route_mode) || F(0x76, 2, u.path_val76) || F(0x78, 2, u.wait78) || F(0x7a, 1, u.flag7a) ||
           F(0x8c, 2, u.obj_index) || F(0x90, 4, 1u);
}
void unit_field_set(GameWorld& w, const GameData& gd, UnitEntity& u, const Field& f) {
    const uint32_t v = f.v;
    auto set_target = [&](uint32_t side, int32_t idx) {
        bool ib = false, air = false;
        u.target_entity_id = id_of_ref(w, side, idx, &ib, &air);
        if (ib) u.target_entity_id = -u.target_entity_id;          // [bridge] our building-target convention
        u.target_is_air = air;
    };
    switch (f.base) {
        case 0x00: u.move_speed_fp = static_cast<int32_t>(v); break;
        case 0x04: u.hp = static_cast<int32_t>(v); break;
        case 0x08: u.uflags = (v & ~0x100u) | (u.uflags & 0x100u); break;   // [bridge] 0x100 = carried (derived)
        case 0x0c: { uint32_t s = 0; int32_t i = -1; ref_of_id(w, origcombat::combat_target_id(u), false, u.target_is_air, &s, &i);
                     set_target(s, sx16(v)); break; }
        case 0x0e: u.tag = static_cast<uint8_t>(v); break;
        case 0x0f: u.sel0f = static_cast<uint8_t>(v); break;
        case 0x10: u.st = static_cast<uint8_t>(v); break;
        case 0x14: u.prev_st = static_cast<uint8_t>(v); break;
        case 0x18: u.type = static_cast<uint8_t>(v); break;
        case 0x19: u.selected = (v & 0xffu) != 0; break;
        case 0x1a: u.move_turn_cd = static_cast<uint8_t>(v); break;
        case 0x1b: u.turret_turn_cd = static_cast<uint8_t>(v); break;
        case 0x1c: u.fire_cooldown = static_cast<int>(v & 0xffu); break;
        case 0x1e: u.f1e = static_cast<uint8_t>(v); break;
        case 0x20: u.inf_act20 = static_cast<uint8_t>(v); break;
        case 0x24: u.prone = (v & 0xffu) != 0; break;
        case 0x25: u.f25 = static_cast<uint8_t>(v); break;
        case 0x26: { uint32_t s = 0; int32_t i = -1; ref_of_id(w, origcombat::combat_target_id(u), false, u.target_is_air, &s, &i);
                     set_target(v & 0xffu, i); break; }
        case 0x27: u.smoke_timer = static_cast<uint8_t>(v); break;
        case 0x28: u.group28 = static_cast<uint8_t>(v); break;
        case 0x29: if (ut_b(gd, u.type, 0x2d) == 4) u.cloak_energy = static_cast<int16_t>(v & 0xffu); else u.f29 = static_cast<uint8_t>(v); break;
        case 0x2a: u.ticks_since_attacked = static_cast<uint8_t>(v); break;
        case 0x2b: u.fired_ago = static_cast<uint8_t>(v); break;
        case 0x2c: u.stationary_ticks = static_cast<uint8_t>(v); break;
        case 0x2d: u.original_side = static_cast<uint8_t>(v); break;
        case 0x2e: u.deviate_timer = static_cast<int>(v & 0xffu); break;
        case 0x2f: u.corpse2f = static_cast<uint8_t>(v); break;
        case 0x30: u.last_attacker_side = static_cast<uint8_t>(v); break;
        case 0x31: u.stealth_fade_step = static_cast<uint8_t>(v); break;
        case 0x32: { bool ib = false, air = false; u.last_attacker_id = id_of_ref(w, u.last_attacker_side, sx16(v), &ib, &air); break; }
        case 0x34: u.x_fp = static_cast<int32_t>(v); break;
        case 0x38: u.y_fp = static_cast<int32_t>(v); break;
        case 0x3c: u.z_fp = static_cast<int32_t>(v); break;
        case 0x40: u.dpx_fp = static_cast<int32_t>(v); break;
        case 0x44: u.dpy_fp = static_cast<int32_t>(v); break;
        case 0x48: u.dest_x = static_cast<uint8_t>(v); break;
        case 0x49: u.dest_y = static_cast<uint8_t>(v); break;
        case 0x4a: u.bf_x = static_cast<uint8_t>(v); break;
        case 0x4b: u.bf_y = static_cast<uint8_t>(v); break;
        case 0x4c: u.bt_x = static_cast<uint8_t>(v); break;
        case 0x4d: u.bt_y = static_cast<uint8_t>(v); break;
        case 0x4e: u.move_half_steps = static_cast<int16_t>(v & 0xffu); break;
        case 0x4f: u.move_steps = static_cast<int16_t>(v & 0xffu); break;
        case 0x50: u.saved_goal_tx = static_cast<int16_t>(v & 0xffu); break;
        case 0x51: u.saved_goal_ty = static_cast<int16_t>(v & 0xffu); break;
        case 0x52: u.move_to_slot = static_cast<uint8_t>(v); break;
        case 0x53: u.sub_slot = static_cast<uint8_t>(v); break;
        case 0x54: u.facing = static_cast<uint8_t>(v); break;
        case 0x55: u.turret_facing = static_cast<uint8_t>(v); break;
        case 0x56: u.idle_turret_goal = static_cast<uint8_t>(v); break;
        case 0x58: u.ref58 = static_cast<uint16_t>(v); break;
        case 0x5a: u.repair_pad5a = static_cast<int16_t>(v & 0xffffu); break;
        case 0x74: u.path_len74 = static_cast<uint8_t>(v); break;
        case 0x75: u.route_mode = static_cast<uint8_t>(v); break;
        case 0x76: u.path_val76 = static_cast<uint16_t>(v); break;
        case 0x78: u.wait78 = static_cast<uint16_t>(v); break;
        case 0x7a: u.flag7a = static_cast<uint8_t>(v); break;
        case 0x8c: case 0x90: break;   // [bridge] pool index / slot kind: owned by the pool (0x46bd40)
        default:
            if (f.base >= 0x5c && f.base < 0x68) u.route_x[f.base - 0x5c] = static_cast<uint8_t>(v);
            else if (f.base >= 0x68 && f.base < 0x74) u.route_y[f.base - 0x68] = static_cast<uint8_t>(v);
            break;
    }
}
uint8_t unit_byte(const GameWorld& w, const GameData& gd, const UnitEntity& u, int off) {
    Field f;
    if (unit_field(w, gd, u, off, &f)) return static_cast<uint8_t>(f.v >> (8 * (off - f.base)));
    return (off >= 0 && off < 0x94) ? u.rawx[static_cast<size_t>(off)] : 0;   // [bridge] other memory: 0
}
void unit_set_byte(GameWorld& w, const GameData& gd, UnitEntity& u, int off, uint8_t b) {
    Field f;
    if (unit_field(w, gd, u, off, &f)) {
        const int sh = 8 * (off - f.base);
        f.v = (f.v & ~(0xffu << sh)) | (static_cast<uint32_t>(b) << sh);
        unit_field_set(w, gd, u, f);
        return;
    }
    if (off >= 0 && off < 0x94) u.rawx[static_cast<size_t>(off)] = b;
}

// ---- CBuilding (0x94 bytes) ----
bool bldg_field(const GameWorld& w, const BuildingEntity& b, int off, Field* f) {
    auto F = [&](int bs, int s, uint32_t v) {
        if (off < bs || off >= bs + s) return false;
        f->base = bs; f->size = s; f->v = v;
        return true;
    };
    uint32_t ts = 0, s2 = 0;
    int32_t ti = -1, ai = -1;
    if ((off >= 0x2c && off < 0x2e) || off == 0x3c)
        ref_of_id(w, b.manual_target_id, b.manual_target_is_bldg, b.manual_target_is_air, &ts, &ti);   // +0x2c / +0x3c
    if (off >= 0x52 && off < 0x54 && b.atk52_id != 0) ref_of_id(w, b.atk52_id, false, false, &s2, &ai);   // +0x52
    return F(0x00, 4, static_cast<uint32_t>(b.x_fp)) || F(0x04, 4, static_cast<uint32_t>(b.y_fp)) ||
           F(0x0e, 1, b.tag) || F(0x0f, 1, b.sel0f) || F(0x14, 1, b.sq14x) || F(0x15, 1, b.sq14y) ||
           F(0x21, 1, b.turret_facing) ||                                         // 0x496030.c:50, 0x8ea250.c:28
           F(0x24, 4, static_cast<uint32_t>(b.hp)) || F(0x28, 4, origbldg::flags28(b)) ||
           F(0x2c, 2, static_cast<uint32_t>(ti)) || F(0x30, 4, b.bst) || F(0x34, 1, b.type) ||
           F(0x35, 1, b.selected ? 1u : 0u) || F(0x36, 1, b.turret_turn_cd) || F(0x37, 1, static_cast<uint32_t>(b.fire_cooldown)) ||
           F(0x3b, 1, b.death3b) || F(0x3c, 1, ti == -1 ? 0u : ts) || F(0x3d, 1, b.burn_timer) || F(0x3e, 1, b.anim3e) ||
           F(0x3f, 1, b.anim3f) || F(0x40, 1, b.seller40) || F(0x41, 1, b.age41) || F(0x4c, 1, b.emitter_mask) ||
           F(0x50, 1, b.atk50) || F(0x52, 2, static_cast<uint32_t>(ai)) || F(0x8c, 2, b.obj_index) || F(0x90, 4, 2u) ||
           F(0x42, 2, b.obj_index);   // +0x42 = own index: 0x4563ef.c:63, 0x456ee0, 0x46d6d0.c:59 (read 0x497b90.c:831,1448)
}
void bldg_field_set(GameWorld& w, BuildingEntity& b, const Field& f) {
    const uint32_t v = f.v;
    auto set_target = [&](uint32_t side, int32_t idx) {
        bool ib = false, air = false;
        b.manual_target_id = id_of_ref(w, side, idx, &ib, &air);
        b.manual_target_is_bldg = ib;
        b.manual_target_is_air = air;
    };
    switch (f.base) {
        case 0x00: b.x_fp = static_cast<int32_t>(v); break;
        case 0x04: b.y_fp = static_cast<int32_t>(v); break;
        case 0x0e: b.tag = static_cast<uint8_t>(v); break;
        case 0x0f: b.sel0f = static_cast<uint8_t>(v); break;
        case 0x14: b.sq14x = static_cast<uint8_t>(v); break;
        case 0x15: b.sq14y = static_cast<uint8_t>(v); break;
        case 0x21: b.turret_facing = static_cast<uint8_t>(v); break;
        case 0x24: b.hp = static_cast<int32_t>(v); break;
        case 0x28: origbldg::set_flags28(b, v); break;
        case 0x2c: { uint32_t s = 0; int32_t i = -1; ref_of_id(w, b.manual_target_id, b.manual_target_is_bldg, b.manual_target_is_air, &s, &i);
                     set_target(s, sx16(v)); break; }
        case 0x30: b.bst = static_cast<uint8_t>(v); break;
        case 0x34: b.type = static_cast<uint8_t>(v); break;
        case 0x35: b.selected = (v & 0xffu) != 0; break;
        case 0x36: b.turret_turn_cd = static_cast<uint8_t>(v); break;
        case 0x37: b.fire_cooldown = static_cast<int>(v & 0xffu); break;
        case 0x3b: b.death3b = static_cast<uint8_t>(v); break;
        case 0x3c: { uint32_t s = 0; int32_t i = -1; ref_of_id(w, b.manual_target_id, b.manual_target_is_bldg, b.manual_target_is_air, &s, &i);
                     set_target(v & 0xffu, i); break; }
        case 0x3d: b.burn_timer = static_cast<uint8_t>(v); break;
        case 0x3e: b.anim3e = static_cast<uint8_t>(v); break;
        case 0x3f: b.anim3f = static_cast<uint8_t>(v); break;
        case 0x40: b.seller40 = static_cast<uint8_t>(v); break;
        case 0x41: b.age41 = static_cast<uint8_t>(v); break;
        case 0x4c: b.emitter_mask = static_cast<uint8_t>(v); break;
        case 0x50: b.atk50 = static_cast<uint8_t>(v); break;
        case 0x52: { bool ib = false, air = false; b.atk52_id = id_of_ref(w, b.atk50, sx16(v), &ib, &air); break; }
        default: break;   // +0x8c / +0x90 owned by the pool; +0x42 mirrors +0x8c
    }
}
uint8_t bldg_byte(const GameWorld& w, const BuildingEntity& b, int off) {
    Field f;
    if (bldg_field(w, b, off, &f)) return static_cast<uint8_t>(f.v >> (8 * (off - f.base)));
    return (off >= 0 && off < 0x94) ? b.rawx[static_cast<size_t>(off)] : 0;
}
void bldg_set_byte(GameWorld& w, BuildingEntity& b, int off, uint8_t v) {
    Field f;
    if (bldg_field(w, b, off, &f)) {
        const int sh = 8 * (off - f.base);
        f.v = (f.v & ~(0xffu << sh)) | (static_cast<uint32_t>(v) << sh);
        bldg_field_set(w, b, f);
        return;
    }
    if (off >= 0 && off < 0x94) b.rawx[static_cast<size_t>(off)] = v;
}

// Little-endian composition of n bytes from a byte reader.
template <class G>
uint32_t le(G get, int off, int n) {
    uint32_t v = 0;
    for (int k = 0; k < n; ++k) v |= static_cast<uint32_t>(get(off + k)) << (8 * k);
    return v;
}

// ---- CTile (12 bytes at 0x517df0 + idx * 0xc) ----
MapTile* tile_at(GameWorld& w, int x, int y) {
    const int64_t idx = static_cast<int64_t>(y) * w.mission.width + x;
    if (x < 0 || y < 0 || idx >= static_cast<int64_t>(w.mission.tiles.size())) return nullptr;
    return &w.mission.tiles[static_cast<size_t>(idx)];
}
uint8_t tile_byte(const MapTile& t, int off) {
    switch (off) {
        case 0: return static_cast<uint8_t>(t.tile_index);        // +0 graphic (0x8eb700.c:217)
        case 1: return static_cast<uint8_t>(t.tile_index >> 8);
        case 2: return static_cast<uint8_t>(t.orig_tile_index);   // +2 backup graphic (0x8eb700.c:43)
        case 3: return static_cast<uint8_t>(t.orig_tile_index >> 8);
        case 4: case 5: case 6: case 7: return static_cast<uint8_t>(t.oflags >> (8 * (off - 4)));   // +4 CTile flags
        case 8: return t.shroud;                                  // +8 local shroud (0x8e7910)
        case 9: return t.tile_damage;                             // +9 ground damage (orig_map.h)
        case 10: return static_cast<uint8_t>(t.raw_special);      // +0xa (0x44c842)
        case 11: return static_cast<uint8_t>(t.raw_special >> 8);
        default: return 0;
    }
}
void tile_set_byte(MapTile& t, int off, uint8_t v) {
    auto put16 = [&](uint16_t& d, int k) { d = static_cast<uint16_t>((d & ~(0xffu << (8 * k))) | (static_cast<uint32_t>(v) << (8 * k))); };
    switch (off) {
        case 0: case 1: put16(t.tile_index, off); break;
        case 2: case 3: put16(t.orig_tile_index, off - 2); break;
        case 4: case 5: case 6: case 7: {
            const int sh = 8 * (off - 4);
            t.oflags = (t.oflags & ~(0xffu << sh)) | (static_cast<uint32_t>(v) << sh);
            t.has_concrete = (t.oflags & 0x800u) != 0;            // [bridge] our concrete mirror
            break;
        }
        case 8: t.shroud = v; break;
        case 9: t.tile_damage = v; break;
        case 10: case 11: put16(t.raw_special, off - 10); break;
        default: break;
    }
}

// ---------------------------------------------------------------------------------------------
// Filter frame: 0x8f1900 rectangle, 0x8f1ab0 combination, 0x8fc030 distance. Filter record (24 bytes,
// event +0x30 or the condition record itself): +0..+3 rectangle values (variable bits +4 >> 4),
// +4 rectangle flags (bit 0 on, bit 1 outside, bits 2-3 mode), +5 variable mask of the values,
// +6 u16 seven 2-bit precedence levels, +8..+0xf criteria (bits 0-5 criterion, 6 negate, 7 "at least"),
// +0x10..+0x17 values.
// ---------------------------------------------------------------------------------------------
// 0x8f1900(filter, px, py): pixel position inside (or, bit 1, outside) the filter area.
bool orig_8f1900_area(const GameWorld& w, const uint8_t* f, int px, int py) {
    const uint8_t fl = f[4];
    if ((fl & 1u) == 0) return true;                                      // .c:16-18
    const int tx = px >> 5, ty = py >> 5;                                 // .c:19-20
    const int a = ind(w, fl, 4, f[0]), b = ind(w, fl, 5, f[1]);           // .c:21-24
    const int c = ind(w, fl, 6, f[2]), d = ind(w, fl, 7, f[3]);
    const uint8_t mode = (fl >> 2) & 3u;
    bool out;
    if (mode == 2) {                                                      // .c:26-28 tile circle
        out = c * c < (ty - b) * (ty - b) + (tx - a) * (tx - a);
    } else if (mode == 3) {                                               // .c:29-34 pixel circle round a tile centre
        const int dx = px - (a * 0x20 + 0x10), dy = py - (b * 0x20 + 0x10);
        out = c * c < dy * dy + dx * dx;
    } else if (mode == 1) {                                               // .c:35-41 square
        out = true;
        if (std::abs(tx - a) <= c) out = c < std::abs(ty - b);
    } else if (ty < b || tx < a) {                                        // .c:42-47 rectangle
        out = true;
    } else {
        out = !(ty <= d && tx <= c);
    }
    return ((((fl >> 1) ^ 1u) & 1u) ^ (out ? 1u : 0u)) != 0;              // .c:48
}

// 0x8f1ab0(filter, vals[8]): seven operators of precedence 3..0 (odd OR, even AND) over 8 results.
uint8_t orig_8f1ab0_combine(const uint8_t* f, const uint8_t* in) {
    uint8_t vals[16] = {};
    for (int k = 0; k < 8; ++k) vals[k] = in[k];
    const uint32_t con = static_cast<uint32_t>(f[6] | (f[7] << 8));
    uint8_t lv[16] = {};
    for (int k = 0; k < 7; ++k) lv[k] = static_cast<uint8_t>((con >> (2 * k)) & 3u);   // .c:23-33
    lv[7] = static_cast<uint8_t>(con >> 14);
    int level = 3, consumed = 0;
    for (;;) {                                                            // .c:36-92
        const int m = 7 - consumed;
        int removed = 0;
        if (m >= 1) {
            for (int i = 0; i < m; ++i) {
                const int j = i - removed;
                if (static_cast<int>(lv[j]) != level) continue;
                uint8_t r;
                if ((level & 1) == 0) r = (vals[j] != 0 && vals[j + 1] != 0) ? vals[j + 1] : 0;
                else r = vals[j] != 0 ? vals[j] : vals[j + 1];
                vals[j] = r;
                for (int k = j + 1; k < m && k <= j + 8; ++k) vals[k] = vals[k + 1];
                for (int k = j; k < m && k <= j + 7; ++k) lv[k] = lv[k + 1];
                ++removed;
            }
        }
        --level;
        consumed += removed;
        if (level == -1) return vals[0];
    }
}

// 0x8fc030(x1, y1, x2, y2, r, ge): ge ? r * r <= d2 : d2 == r * r
bool orig_8fc030_dist(int x1, int y1, int x2, int y2, int32_t r, bool ge) {
    const int32_t dx = std::abs(x1 - x2), dy = std::abs(y1 - y2);
    const int32_t d2 = static_cast<int32_t>(static_cast<uint32_t>(dx) * static_cast<uint32_t>(dx) +
                                            static_cast<uint32_t>(dy) * static_cast<uint32_t>(dy));
    const int32_t r2 = static_cast<int32_t>(static_cast<uint32_t>(r) * static_cast<uint32_t>(r));
    return ge ? (r2 <= d2) : (d2 == r2);
}
bool cmpv(int32_t a, int32_t v, bool ge) { return orig_8fbf30_cmp(a, v, ge); }

// The "mouse over" criteria read the local cursor (DAT_004eb048 / DAT_004eb04c and the viewport
// DAT_00798538 / DAT_0079853c): input of one machine inside the simulation. [n/a: presentation-
// dependent, would desync lockstep peers] They evaluate as with the cursor outside the map view: 0.
constexpr bool kMouseOverMap = false;

uint32_t ps_of(const GameWorld& w) { return w.player_side(); }   // DAT_00798544
uint8_t dip_raw(const GameWorld& w, uint32_t a, int64_t b) {     // DAT_00798830[a * 8 + b]
    const int64_t k = static_cast<int64_t>(a) * 8 + b;
    if (k < 0 || k >= 64) return 0xff;                            // [bridge] outside the table
    return w.mission.diplomacy[static_cast<size_t>(k / 8)][static_cast<size_t>(k % 8)];
}

// Pixel position of an object slot (unit +0x36 / +0x3a, building centre as 0x8f9580.c case 0x2b).
void obj_centre(const GameWorld& w, const GameData& gd, const Obj& o, int* x, int* y) {
    if (o.kind == 1) {
        const auto& t = w.mission.units[static_cast<size_t>(o.i)];
        *x = static_cast<uint16_t>(static_cast<uint32_t>(t.x_fp) >> 16);
        *y = static_cast<uint16_t>(static_cast<uint32_t>(t.y_fp) >> 16);
    } else {
        const auto& t = w.mission.buildings[static_cast<size_t>(o.i)];
        *x = (t.x_fp >> 16) + 0x10;
        *y = static_cast<int>((static_cast<uint16_t>(static_cast<uint32_t>(t.y_fp) >> 16) + 0x10u) - bt_b(gd, t.type, 0x86));
    }
}

uint8_t unit_crit(GameWorld& w, const GameData& gd, const UnitEntity& u, uint32_t side, uint32_t crit, int32_t v, bool ge,
                  bool* skip);
uint8_t bldg_crit(GameWorld& w, const GameData& gd, const BuildingEntity& b, uint32_t side, uint32_t crit, int32_t v, bool ge,
                  bool* skip);

// 0x8f50a0(side, index, 5, 0, 0, ge, v): a weapon of the object's template (+0x0c / +0x0d) compares.
bool orig_8f50a0_weapon(const GameWorld& w, const GameData& gd, int side, int index, bool ge, int32_t v) {
    const Obj o = obj_at(w, side, index);
    if (o.kind == 0) return false;                                        // disasm 0x8f50e7-0x8f50fa
    int8_t p, s;
    if (o.kind == 1) {
        const uint8_t t = w.mission.units[static_cast<size_t>(o.i)].type;
        p = static_cast<int8_t>(ut_b(gd, t, 0x0c)); s = static_cast<int8_t>(ut_b(gd, t, 0x0d));
    } else {
        const uint8_t t = w.mission.buildings[static_cast<size_t>(o.i)].type;
        p = static_cast<int8_t>(bt_b(gd, t, 0x0c)); s = static_cast<int8_t>(bt_b(gd, t, 0x0d));
    }
    if (p != -1 && cmpv(p, v, ge)) return true;                           // disasm 0x8f5140-0x8f515f
    if (s == -1) return false;                                            // 0x8f5167
    return cmpv(s, v, ge);                                                // 0x8f5185
}

// Criteria on another object (target / attacker) shared by 0x8f9580 and 0x8f8200: kind 0 type,
// 1 group, 2 criterion 4 (0x8f6710 / 0x8f5300 with crit 4, negate 0), 3 tag, 4 armour, 5 distance to (mx, my).
uint8_t other_obj(GameWorld& w, const GameData& gd, uint32_t oside, int32_t oidx, int what, int32_t v, bool ge, int mx, int my) {
    const Obj o = obj_at(w, static_cast<int>(oside), oidx);
    if (o.kind == 0) return 0;
    bool sk = false;
    if (o.kind == 1) {
        const UnitEntity& t = w.mission.units[static_cast<size_t>(o.i)];
        switch (what) {
            case 0: return cmpv(t.type, v, ge);
            case 1: return cmpv(sx8(ut_b(gd, t.type, 0x01)), v, ge);
            case 2: return unit_crit(w, gd, t, oside, 4, v, ge, &sk);
            case 3: return cmpv(unit_byte(w, gd, t, 0x0e), v, ge);
            case 4: return cmpv(sx8(ut_b(gd, t.type, 0x02)), v, ge);
            default: { int x, y; obj_centre(w, gd, o, &x, &y); return orig_8fc030_dist(x, y, mx, my, v, ge); }
        }
    }
    const BuildingEntity& t = w.mission.buildings[static_cast<size_t>(o.i)];
    switch (what) {
        case 0: return cmpv(t.type, v, ge);
        case 1: return cmpv(sx8(bt_b(gd, t.type, 0x88)), v, ge);
        case 2: return bldg_crit(w, gd, t, oside, 4, v, ge, &sk);
        case 3: return cmpv(bldg_byte(w, t, 0x0e), v, ge);
        case 4: return cmpv(sx8(bt_b(gd, t.type, 0x05)), v, ge);
        default: { int x, y; obj_centre(w, gd, o, &x, &y); return orig_8fc030_dist(x, y, mx, my, v, ge); }
    }
}

// 0x44dac0(side, type, x, y, &tiles, &concrete): occupied squares (+0x54 mask) and how many of them have
// concrete (+5 & 8 = flags 0x800); clears the ground damage +9 under the +0x50 mask.
void orig_44dac0_concrete_count(GameWorld& w, const GameData& gd, uint32_t type, uint32_t x, uint32_t y, uint32_t* n,
                                uint32_t* c) {
    const uint32_t m50 = static_cast<uint32_t>(bt_i(gd, type & 0xffu, 0x50)), m54 = static_cast<uint32_t>(bt_i(gd, type & 0xffu, 0x54));
    uint32_t bit = 1, tiles = 0, conc = 0;
    for (uint32_t row = 0; row < 4; ++row) {                              // .c:16-31
        for (uint32_t col = 0; col < 4; ++col) {
            MapTile* t = tile_at(w, static_cast<int>((x & 0xffu) + col), static_cast<int>((y & 0xffu) + row));
            if ((m50 & bit) != 0 && t) t->tile_damage = 0;
            if ((m54 & bit) != 0) {
                ++tiles;
                if (t && (t->oflags & 0x800u) != 0) ++conc;
            }
            bit <<= 1;
        }
    }
    *n = tiles;                                                           // .c:39-40 (0 is only logged)
    *c = conc;
}

// Single criterion of the unit rule interpreter: 0x8f9580 loop body (.c:57-776) = 0x8f6710(unit, side,
// crit, 0, ge, value). *skip = the original stores 0 without the negate bit (LAB_008f970c).
uint8_t unit_crit(GameWorld& w, const GameData& gd, const UnitEntity& u, uint32_t side, uint32_t crit, int32_t v, bool ge,
                  bool* skip) {
    *skip = false;
    const uint32_t t = u.type;
    const int32_t tb = sx8(ut_b(gd, t, 0x2d));                                    // .c:62-70 behaviour
    const bool flyer = (static_cast<uint8_t>(tb - 8) < 3) || tb == 5 || tb == 2;   // local_98
    const uint32_t xf = static_cast<uint32_t>(u.x_fp), yf = static_cast<uint32_t>(u.y_fp);
    const uint32_t tx = xf >> 0x15, ty = yf >> 0x15;                              // .c:71-74
    const uint32_t bx = u.bt_x, by = u.bt_y, dx = u.dest_x, dy = u.dest_y;      // +0x4c/+0x4d, +0x48/+0x49
    const bool in = static_cast<int32_t>(tx) < w.mission.width && static_cast<int32_t>(ty) < w.mission.height;
    const int mx = static_cast<int>(xf >> 16), my = static_cast<int>(yf >> 16);
    const uint32_t ps = ps_of(w);
    auto ub = [&](int off) { return unit_byte(w, gd, u, off); };
    uint32_t tside = 0, aside = u.last_attacker_side;
    int32_t tidx = -1, aidx = -1;
    // the target (+0x26 / +0x0c) and attacker (+0x30 / +0x32) only for the criteria that read them
    const bool need_t = (crit == 4 && v >= 19 && v <= 25) || (crit >= 37 && crit <= 44);
    const bool need_a = (crit == 4 && v >= 26 && v <= 32) || (crit >= 45 && crit <= 52);
    if (need_t) ref_of_id(w, origcombat::combat_target_id(u), false, u.target_is_air, &tside, &tidx);
    if (need_a && u.last_attacker_id != 0) { uint32_t s2 = 0; ref_of_id(w, u.last_attacker_id, false, false, &s2, &aidx); }
    const MapTile* here = in ? tile_at(w, static_cast<int>(tx), static_cast<int>(ty)) : nullptr;
    const uint32_t fhere = here ? here->oflags : 0;
    const uint32_t f08 = (crit == 18 || crit == 4) ? le([&](int o) { return ub(o); }, 0x08, 4) : 0u;
    switch (crit) {
        case 0: return 1;
        case 1: return cmpv(static_cast<int32_t>(t), v, ge);
        case 2: return cmpv(sx8(ut_b(gd, t, 0x01)), v, ge);
        case 3: return cmpv(tb, v, ge);
        case 4:
            switch (v) {                                                          // .c:85-269
                case 0: return ut_b(gd, t, 0x11) != 0;
                case 1: return ut_b(gd, t, 0x11) == 0 ? !flyer : 0;
                case 2: return (ut_b(gd, t, 0x11) == 0 && ut_b(gd, t, 0x35) == 0) ? !flyer : 0;
                case 3: return (ut_b(gd, t, 0x11) == 0 && ut_b(gd, t, 0x35) != 0) ? !flyer : 0;
                case 4: return flyer;
                case 5: return ut_b(gd, t, 0x0c) != 0xff;
                case 6: return ut_b(gd, t, 0x0d) != 0xff;
                case 7: return ut_b(gd, t, 0x26) != 0;
                case 8: return ut_b(gd, t, 0xab) != 0;
                case 9: return side == ps;
                case 10: return dip_raw(w, side, ps) == 0 && side != ps;
                case 11: return dip_raw(w, side, ps) == 1 && side != ps;
                case 12: return dip_raw(w, side, ps) == 2 && side != ps;
                case 13: return u.selected;
                case 14: return kMouseOverMap;
                case 15: return u.move_steps == 0;                                // +0x4f
                case 16: return in && (here->shroud & 0xfu) == 0;                 // tile +8
                case 17: return in && (here->shroud & 0xfu) != 1;
                case 18: return u.prone;                                          // +0x24
                case 19: return tidx != -1;
                case 20: case 21: {
                    if (tidx == -1 || flyer) return 0;
                    return obj_at(w, static_cast<int>(tside), tidx).kind == (v == 20 ? 1 : 2);
                }
                case 22: return tidx != -1 && tside == ps;
                case 23: case 24: case 25:
                    return tidx != -1 && dip_raw(w, side, sx8(tside)) == static_cast<uint8_t>(v - 23) && side != static_cast<uint32_t>(sx8(tside));
                case 26: return aidx != -1;
                case 27: case 28: return aidx != -1 && obj_at(w, sx8(aside), aidx).kind == (v == 27 ? 1 : 2);
                case 29: return aidx != -1 && static_cast<uint32_t>(sx8(aside)) == ps;
                case 30: case 31: case 32:
                    return aidx != -1 && dip_raw(w, side, sx8(aside)) == static_cast<uint8_t>(v - 30) && side != static_cast<uint32_t>(sx8(aside));
                case 33: return (f08 & 0x1000u) != 0 && u.original_side == ps;      // +9 & 0x10, +0x2d
                case 34: case 35: case 36:
                    return (f08 & 0x1000u) != 0 && dip_raw(w, side, u.original_side) == static_cast<uint8_t>(v - 34) && side != u.original_side;
                case 37: case 38: case 39: case 40: return u.route_mode == static_cast<uint8_t>(v - 37);   // +0x75
                default: return 1;
            }
        case 5: return cmpv(ub(0x0e), v, ge);
        case 6: return ((1u << (static_cast<uint32_t>(v) & 0x1f)) & static_cast<uint32_t>(sx8(ut_b(gd, t, 0x00)))) != 0;
        case 7: return cmpv(sx8(ut_b(gd, t, 0x02)), v, ge);
        case 8: return cmpv(sx8(ut_b(gd, t, 0xa9)), v, ge);
        case 9: return cmpv(sx8(ut_b(gd, t, 0x0c)), v, ge);
        case 10: return cmpv(sx8(ut_b(gd, t, 0x0d)), v, ge);
        case 11: return cmpv(sx8(ut_b(gd, t, 0x10)), v, ge);
        case 12: { const int8_t p = static_cast<int8_t>(ut_b(gd, t, 0x0c)); return cmpv(p != -1 ? wp_f(gd, p, 0x18) : 0, v, ge); }
        case 13: return cmpv(ut_i(gd, t, 0x08) >> 0xc, v, ge);
        case 14: return cmpv(sx8(ut_b(gd, t, 0x0e)), v, ge);
        case 15: return cmpv(ut_i(gd, t, 0x04) / 100, v, ge);
        case 16: return cmpv(u.hp / 100, v, ge);
        case 17: { const int32_t m = ut_i(gd, t, 0x04); return cmpv(m != 0 ? (u.hp * 100) / m : 0, v, ge); }   // max 0: fault
        case 18: return (f08 & (1u << (static_cast<uint32_t>(v) & 0x1f))) != 0;
        case 19: return cmpv(u.st, v, ge);
        case 20: return cmpv(sx8(u.group28), v, ge);
        case 21: if (!in) { *skip = true; return 0; } return (fhere & (1u << (static_cast<uint32_t>(v) & 0x1f))) != 0;
        case 22: if (!in) { *skip = true; return 0; } return cmpv(static_cast<int32_t>(fhere >> 0x1d), v, ge);
        case 23: case 24: case 25: case 26: case 27: {
            if (!in) { *skip = true; return 0; }
            if ((fhere & 0x10u) == 0) return 0;
            const int bi = originput::orig_4a5640_building_at(w, gd, static_cast<int>(tx), static_cast<int>(ty));
            if (bi < 0) return 0;
            const BuildingEntity& b = w.mission.buildings[static_cast<size_t>(bi)];
            if (crit == 23) return cmpv(sx8(b.type), v, ge);
            if (crit == 24) return cmpv(sx8(bt_b(gd, b.type, 0x88)), v, ge);
            if (crit == 25) return cmpv(bldg_byte(w, b, 0x0e), v, ge);
            if (crit == 26) return (origbldg::flags28(b) & (1u << (static_cast<uint32_t>(v) & 0x1f))) != 0;
            const uint32_t yb = static_cast<uint16_t>(static_cast<uint32_t>(b.y_fp) >> 16);
            return cmpv(static_cast<int32_t>((tx - static_cast<uint32_t>(b.x_fp >> 0x15)) +
                                             (ty - ((yb - bt_b(gd, b.type, 0x86)) >> 5)) * 4), v, ge);
        }
        case 28: return cmpv(static_cast<int32_t>(bx), v, ge);
        case 29: return cmpv(static_cast<int32_t>(by), v, ge);
        case 30: case 31: {
            if (static_cast<int32_t>(bx) >= w.mission.width || static_cast<int32_t>(by) >= w.mission.height) { *skip = true; return 0; }
            const MapTile* bt = tile_at(w, static_cast<int>(bx), static_cast<int>(by));
            const uint32_t fb = bt ? bt->oflags : 0;
            if (crit == 30) return (fb & (1u << (static_cast<uint32_t>(v) & 0x1f))) != 0;
            return cmpv(static_cast<int32_t>(fb >> 0x1d), v, ge);
        }
        case 32: case 33: case 34: case 35: case 36: {
            if (ty == dy && tx == dx) { *skip = true; return 0; }
            if (crit == 32) return cmpv(static_cast<int32_t>(dx), v, ge);
            if (crit == 33) return cmpv(static_cast<int32_t>(dy), v, ge);
            if (crit == 36) return orig_8fc030_dist(mx, my, static_cast<int>(dx * 0x20 + 0x10), static_cast<int>(dy * 0x20 + 0x10), v, ge);
            if (!(static_cast<int32_t>(dx) < w.mission.width && static_cast<int32_t>(dy) < w.mission.height)) return 0;
            const MapTile* dt = tile_at(w, static_cast<int>(dx), static_cast<int>(dy));
            const uint32_t fd = dt ? dt->oflags : 0;
            if (crit == 34) return (fd & (1u << (static_cast<uint32_t>(v) & 0x1f))) != 0;
            return cmpv(static_cast<int32_t>(fd >> 0x1d), v, ge);
        }
        case 37: case 38: case 39: case 40: case 41: case 42: case 43: {
            if (tidx == -1 || flyer) { *skip = true; return 0; }
            if (crit == 37) return cmpv(sx8(tside), v, ge);
            static const int kWhat[7] = {0, 0, 1, 2, 3, 4, 5};
            return other_obj(w, gd, static_cast<uint32_t>(sx8(tside)), tidx, kWhat[crit - 37], v, ge, mx, my);
        }
        case 44: return v == tidx;
        case 45: case 46: case 47: case 48: case 49: case 50: case 51: {
            if (aidx == -1) { *skip = true; return 0; }
            if (crit == 45) return cmpv(sx8(aside), v, ge);
            if (crit == 50) return orig_8f50a0_weapon(w, gd, sx8(aside), aidx, ge, v);
            static const int kWhat[7] = {0, 0, 1, 2, 3, 0, 5};
            return other_obj(w, gd, static_cast<uint32_t>(sx8(aside)), aidx, kWhat[crit - 45], v, ge, mx, my);
        }
        case 52: return v == aidx;
        case 53: return cmpv(sx8(u.facing), v, ge);
        case 54: return cmpv(sx8(u.turret_facing), v, ge);
        case 55: return cmpv(sx8(u.f1e), v, ge);
        case 56: return cmpv(ub(0x29), v, ge);
        case 57: return cmpv(ub(0x2a), v, ge);
        case 58: return cmpv(ub(0x2b), v, ge);
        case 59: return cmpv(ub(0x2c), v, ge);
        case 60: return cmpv(ub(0x2d), v, ge);
        case 61: return cmpv(ub(0x2e), v, ge);
        case 62: return cmpv(ub(0x2f), v, ge);
        case 63: return cmpv(ub(0x1c), v, ge);
        default: return 1;
    }
}

// Single criterion of the building rule interpreter: 0x8f8200 loop body = 0x8f5300(bldg, side, crit, 0, ge, value).
uint8_t bldg_crit(GameWorld& w, const GameData& gd, const BuildingEntity& b, uint32_t side, uint32_t crit, int32_t v, bool ge,
                  bool* skip) {
    *skip = false;
    const uint32_t t = b.type;
    const int32_t tx = b.x_fp >> 0x15;                                            // .c:33
    const uint32_t yb = static_cast<uint16_t>(static_cast<uint32_t>(b.y_fp) >> 16);
    const uint32_t yy = yb - bt_b(gd, t, 0x86);                                   // .c:34 uVar15
    const uint32_t ty = yy >> 5;
    const int32_t px = b.x_fp >> 0x10;
    const uint32_t ps = ps_of(w);
    uint32_t tside = 0, aside = b.atk50;
    int32_t tidx = -1, aidx = -1;
    const bool need_t = (crit == 4 && v >= 19 && v <= 25) || (crit >= 28 && crit <= 35);
    const bool need_a = (crit == 4 && v >= 26 && v <= 32) || (crit >= 36 && crit <= 43);
    if (need_t) ref_of_id(w, b.manual_target_id, b.manual_target_is_bldg, b.manual_target_is_air, &tside, &tidx);   // +0x3c / +0x2c
    if (need_a && b.atk52_id != 0) { uint32_t s2 = 0; ref_of_id(w, b.atk52_id, false, false, &s2, &aidx); }         // +0x52
    auto bb = [&](int off) { return bldg_byte(w, b, off); };
    const uint32_t f28 = origbldg::flags28(b);
    switch (crit) {
        case 0: return 1;
        case 1: return cmpv(sx8(t), v, ge);
        case 2: return cmpv(sx8(bt_b(gd, t, 0x88)), v, ge);
        case 3: return cmpv(sx8(bt_b(gd, t, 0x5c)), v, ge);
        case 4:
            switch (v) {
                case 0: return 0 < bt_i(gd, t, 0x3c);
                case 1: return bt_i(gd, t, 0x3c) < 0;
                case 2: return bt_b(gd, t, 0x4e) != 0;
                case 3: return 0 < bt_i(gd, t, 0x08);
                case 5: return bt_b(gd, t, 0x0c) != 0xff;
                case 6: return bt_b(gd, t, 0x0d) != 0xff;
                case 7: return bt_i(gd, t, 0x18) != -1;
                case 8: return origprod::orig_4431d0_can_upgrade(w, gd, static_cast<uint8_t>(side), sx8(bt_b(gd, t, 0x88)));
                case 9: return side == ps;
                case 10: return dip_raw(w, side, ps) == 0 && side != ps;
                case 11: return dip_raw(w, side, ps) == 1 && side != ps;
                case 12: return dip_raw(w, side, ps) == 2 && side != ps;
                case 13: return b.selected;                                       // +0x35
                case 14: return kMouseOverMap;
                case 19: return tidx != -1;
                case 20: case 21: return tidx != -1 && obj_at(w, sx8(tside), tidx).kind == (v == 20 ? 1 : 2);
                case 22: return tidx != -1 && tside == ps;
                case 23: case 24: case 25:
                    return tidx != -1 && dip_raw(w, side, tside) == static_cast<uint8_t>(v - 23) && side != tside;
                case 26: return aidx != -1;
                case 27: case 28: return aidx != -1 && obj_at(w, sx8(aside), aidx).kind == (v == 27 ? 1 : 2);
                case 29: return aidx != -1 && aside == ps;
                case 30: case 31: case 32:
                    return aidx != -1 && dip_raw(w, side, aside) == static_cast<uint8_t>(v - 30) && side != aside;
                default: return 1;
            }
        case 5: return cmpv(bb(0x0e), v, ge);
        case 6: return ((1u << (static_cast<uint32_t>(v) & 0x1f)) & static_cast<uint32_t>(sx8(bt_b(gd, t, 0x04)))) != 0;
        case 7: return cmpv(sx8(bt_b(gd, t, 0x05)), v, ge);
        case 8: return cmpv(sx8(bt_b(gd, t, 0x0c)), v, ge);
        case 9: return cmpv(sx8(bt_b(gd, t, 0x0d)), v, ge);
        case 10: return cmpv(sx8(bt_b(gd, t, 0x0e)), v, ge);
        case 11: return cmpv(std::max(0, bt_i(gd, t, 0x3c)), v, ge);
        case 12: { const int32_t p = bt_i(gd, t, 0x3c); return cmpv(p < 0 ? -p : 0, v, ge); }
        case 13: { const int8_t p = static_cast<int8_t>(bt_b(gd, t, 0x0c)); return cmpv(p != -1 ? wp_f(gd, p, 0x18) : 0, v, ge); }
        case 14: return cmpv(sx8(bt_b(gd, t, 0x07)), v, ge);
        case 15: return cmpv(bt_i(gd, t, 0x00) / 100, v, ge);
        case 16: return cmpv(b.hp / 100, v, ge);
        case 17: { const int32_t m = bt_i(gd, t, 0x00); return cmpv(m != 0 ? (b.hp * 100) / m : 0, v, ge); }
        case 18: return (f28 & (1u << (static_cast<uint32_t>(v) & 0x1f))) != 0;
        case 19: return cmpv(b.bst, v, ge);
        case 20: {
            const int g = sx8(bt_b(gd, t, 0x88));                                 // CSide +0x24544[group]
            const int32_t lv = (g >= 0 && g < 24) ? w.economy[side & 7u].group_upgrade_level[static_cast<size_t>(g)] : 0;
            return cmpv(lv, v, ge);
        }
        case 21: case 22: case 23: {
            uint32_t n = 0, c = 0;
            orig_44dac0_concrete_count(w, gd, t, static_cast<uint32_t>(tx) & 0xffu, ty & 0xffu, &n, &c);
            if (crit == 21) return cmpv(static_cast<int32_t>(n), v, ge);
            if (crit == 22) return cmpv(static_cast<int32_t>(c), v, ge);
            return cmpv(n != 0 ? static_cast<int32_t>((c * 100u) / n) : 0, v, ge);   // n 0: fault in the original
        }
        case 28: case 29: case 30: case 31: case 32: case 33: case 34: {
            if (tidx == -1) { *skip = true; return 0; }
            if (crit == 28) return cmpv(sx8(tside), v, ge);
            static const int kWhat[7] = {0, 0, 1, 2, 3, 4, 5};
            return other_obj(w, gd, static_cast<uint32_t>(sx8(tside)), tidx, kWhat[crit - 28], v, ge, px + 0x10,
                             static_cast<int>(yy + 0x10));
        }
        case 35: return v == tidx;
        case 36: case 37: case 38: case 39: case 40: case 41: case 42: {
            if (aidx == -1) { *skip = true; return 0; }
            if (crit == 36) return cmpv(sx8(aside), v, ge);
            if (crit == 41) return orig_8f50a0_weapon(w, gd, sx8(aside), aidx, ge, v);
            static const int kWhat[7] = {0, 0, 2, 1, 3, 0, 5};
            return other_obj(w, gd, static_cast<uint32_t>(sx8(aside)), aidx, kWhat[crit - 36], v, ge, px + 0x10,
                             static_cast<int>(yy + 0x10));
        }
        case 43: return v == aidx;
        case 44: return cmpv(bb(0x21), v, ge);
        case 45: return cmpv(bb(0x39), v, ge);
        case 46: return cmpv(bb(0x3e), v, ge);
        case 47: return cmpv(bb(0x3f), v, ge);
        case 48: return cmpv(bb(0x3a), v, ge);
        case 49: return cmpv(bb(0x41), v, ge);
        case 51: return cmpv(bb(0x3b), v, ge);
        case 52: return cmpv(bb(0x37), v, ge);
        case 53: return cmpv(bb(0x36), v, ge);
        case 54: return cmpv(sx8(bb(0x54)), v, ge);
        case 55: return cmpv(bb(0x55), v, ge);
        case 56: return cmpv(bb(0x56), v, ge);
        case 57: return cmpv(bb(0x57), v, ge);
        case 58: return cmpv(sx16(le(bb, 0x58, 2)), v, ge);
        case 59: return cmpv(static_cast<int32_t>(le(bb, 0x5a, 2)), v, ge);
        case 60: return cmpv(static_cast<int32_t>(le(bb, 0x5c, 4)), v, ge);
        case 61: return cmpv(static_cast<int32_t>(le(bb, 0x60, 4)), v, ge);
        case 62: return cmpv(static_cast<int32_t>(le(bb, 0x64, 4)), v, ge);
        case 63: return cmpv(static_cast<int32_t>(le(bb, 0x68, 4)), v, ge);
        default: *skip = true; return 0;                                          // 0x18..0x1b, 0x32: LAB_008f82f7
    }
}

// The common loop of the object filters: criteria i = 0..7 with value f[0x10 + i] (variable bit i of +5).
template <class Crit>
uint8_t filter_loop(const GameWorld& w, const uint8_t* f, Crit crit) {
    uint8_t r[8];
    for (int i = 0; i < 8; ++i) {
        const int32_t v = ind(w, f[5], static_cast<uint32_t>(i), f[0x10 + i]);
        const uint8_t c = f[8 + i];
        bool skip = false;
        const uint8_t x = crit(c & 0x3fu, v, (c >> 7) != 0, &skip) ? 1 : 0;
        r[i] = skip ? 0 : static_cast<uint8_t>(x ^ ((c >> 6) & 1u));
    }
    return orig_8f1ab0_combine(f, r);
}

// 0x8f9580(filter, unit, side)
bool filter_unit(GameWorld& w, const GameData& gd, const uint8_t* f, const UnitEntity& u, int side) {
    if (!orig_8f1900_area(w, f, static_cast<uint16_t>(static_cast<uint32_t>(u.x_fp) >> 16),
                          static_cast<uint16_t>(static_cast<uint32_t>(u.y_fp) >> 16))) return false;   // .c:52-53
    return filter_loop(w, f, [&](uint32_t c, int32_t v, bool ge, bool* sk) {
               return unit_crit(w, gd, u, static_cast<uint32_t>(side), c, v, ge, sk) != 0; }) != 0;
}
// 0x8f8200(filter, building, side)
bool filter_bldg(GameWorld& w, const GameData& gd, const uint8_t* f, const BuildingEntity& b, int side) {
    const int px = (b.x_fp >> 0x10) + 0x10;                               // .c:26-28
    const int py = static_cast<int>((static_cast<uint16_t>(static_cast<uint32_t>(b.y_fp) >> 16) + 0x10u) - bt_b(gd, b.type, 0x86));
    if (!orig_8f1900_area(w, f, px, py)) return false;
    return filter_loop(w, f, [&](uint32_t c, int32_t v, bool ge, bool* sk) {
               return bldg_crit(w, gd, b, static_cast<uint32_t>(side), c, v, ge, sk) != 0; }) != 0;
}

// CBullet bytes (0x456a30 / 0x49be60 fields kept by Projectile; [bridge] the rest reads 0).
uint32_t bullet_field(const Projectile& p, int off, int n) {
    auto g = [&](int o) -> uint8_t {
        auto b4 = [&](int base, uint32_t v) -> int { return (o >= base && o < base + 4) ? static_cast<int>((v >> (8 * (o - base))) & 0xffu) : -1; };
        int r;
        if ((r = b4(0x04, p.flags)) >= 0) return static_cast<uint8_t>(r);
        if (o == 0x18) return p.weapon_id;
        if ((r = b4(0x20, p.delay_ticks)) >= 0 && o < 0x22) return static_cast<uint8_t>(r);
        if ((r = b4(0x24, static_cast<uint32_t>(p.x_fp))) >= 0) return static_cast<uint8_t>(r);
        if ((r = b4(0x28, static_cast<uint32_t>(p.y_fp))) >= 0) return static_cast<uint8_t>(r);
        if ((r = b4(0x2c, static_cast<uint32_t>(p.z_fp))) >= 0) return static_cast<uint8_t>(r);
        if ((r = b4(0x34, static_cast<uint32_t>(p.vz_fp))) >= 0) return static_cast<uint8_t>(r);
        if (o == 0x44) return p.frame;
        if (o == 0x45 || o == 0x46) return p.dir;                      // 0x456a30.c:108-110, 0x49be60 homing
        if (o == 0x60) return p.ev_tag;
        return 0;
    };
    return le(g, off, n);
}
// 0x8f1d00(filter, bullet)
bool filter_bullet(GameWorld& w, const GameData& gd, const uint8_t* f, const Projectile& p) {
    if (!orig_8f1900_area(w, f, static_cast<uint16_t>(bullet_field(p, 0x26, 2)), static_cast<uint16_t>(bullet_field(p, 0x2a, 2))))
        return false;
    const int wpn = static_cast<int>(bullet_field(p, 0x18, 1));
    return filter_loop(w, f, [&](uint32_t c, int32_t v, bool ge, bool*) -> bool {
               switch (c) {
                   case 1: return cmpv(wpn, v, ge);
                   case 2: return v != 0 ? true : wp_f(gd, wpn, 0x14) != 0;   // .c:30-32
                   case 3: return cmpv(static_cast<int32_t>(bullet_field(p, 0x30, 1)), v, ge);
                   case 4: return cmpv(wp_f(gd, wpn, 0x04), v, ge);
                   case 5: return cmpv(wp_f(gd, wpn, 0x18), v, ge);
                   case 6: return cmpv(wp_f(gd, wpn, 0x00), v, ge);
                   case 7: return cmpv(sx8(static_cast<uint32_t>(wp_f(gd, wpn, 0x15))), v, ge);
                   case 8: return cmpv(sx8(static_cast<uint32_t>(wp_f(gd, wpn, 0x11))), v, ge);
                   case 9: return cmpv(sx8(static_cast<uint32_t>(wp_f(gd, wpn, 0x12))), v, ge);
                   case 10: return (bullet_field(p, 0x04, 4) & (1u << (static_cast<uint32_t>(v) & 0x1f))) != 0;
                   case 11: return cmpv(static_cast<int32_t>(bullet_field(p, 0x00, 4)), v, ge);
                   case 12: return cmpv(static_cast<int32_t>(bullet_field(p, 0x08, 4)), v, ge);
                   case 13: return cmpv(static_cast<int32_t>(bullet_field(p, 0x0c, 4)), v, ge);
                   case 14: return cmpv(sx16(bullet_field(p, 0x14, 2)), v, ge);
                   case 15: return cmpv(sx16(bullet_field(p, 0x16, 2)), v, ge);
                   case 16: return cmpv(static_cast<int32_t>(bullet_field(p, 0x19, 1)), v, ge);
                   case 17: return cmpv(sx16(bullet_field(p, 0x1c, 2)), v, ge);
                   case 18: return cmpv(sx16(bullet_field(p, 0x1e, 2)), v, ge);
                   case 19: return cmpv(static_cast<int32_t>(bullet_field(p, 0x2c, 4)), v, ge);
                   case 20: return cmpv(static_cast<int32_t>(bullet_field(p, 0x44, 1)), v, ge);
                   case 21: return cmpv(static_cast<int32_t>(bullet_field(p, 0x48, 1)), v, ge);
                   case 22: return cmpv(static_cast<int32_t>(bullet_field(p, 0x49, 1)), v, ge);
                   case 23: return cmpv(static_cast<int32_t>(bullet_field(p, 0x4a, 1)), v, ge);
                   case 24: return cmpv(static_cast<int32_t>(bullet_field(p, 0x4b, 1)), v, ge);
                   case 25: return cmpv(static_cast<int32_t>(bullet_field(p, 0x4c, 2)), v, ge);
                   case 26: return cmpv(static_cast<int32_t>(bullet_field(p, 0x4e, 2)), v, ge);
                   case 27: return cmpv(static_cast<int32_t>(bullet_field(p, 0x50, 4)), v, ge);
                   case 28: return cmpv(static_cast<int32_t>(bullet_field(p, 0x54, 4)), v, ge);
                   case 29: return cmpv(static_cast<int32_t>(bullet_field(p, 0x58, 4)), v, ge);
                   case 30: return cmpv(static_cast<int32_t>(bullet_field(p, 0x5c, 4)), v, ge);
                   default: return true;                                  // .c:25-27
               } }) != 0;
}

// CExplosion bytes (0x456df0 fields kept by Explosion; [bridge] the rest reads 0).
uint32_t expl_field(const Explosion& e, int off, int n) {
    auto g = [&](int o) -> uint8_t {
        auto b4 = [&](int base, uint32_t v) -> int { return (o >= base && o < base + 4) ? static_cast<int>((v >> (8 * (o - base))) & 0xffu) : -1; };
        int r;
        if (o == 0x00) return e.type;
        if ((r = b4(0x04, e.flags)) >= 0) return static_cast<uint8_t>(r);
        if ((r = b4(0x0c, static_cast<uint32_t>(e.x_fp))) >= 0) return static_cast<uint8_t>(r);
        if ((r = b4(0x10, static_cast<uint32_t>(e.y_fp))) >= 0) return static_cast<uint8_t>(r);
        if (o == 0x3a) return e.ev_tag;
        return 0;
    };
    return le(g, off, n);
}
// 0x8f21c0(filter, explosion)
bool filter_explosion(GameWorld& w, const GameData&, const uint8_t* f, const Explosion& e) {
    if (!orig_8f1900_area(w, f, static_cast<uint16_t>(expl_field(e, 0x0e, 2)), static_cast<uint16_t>(expl_field(e, 0x12, 2))))
        return false;
    return filter_loop(w, f, [&](uint32_t c, int32_t v, bool ge, bool*) -> bool {
               static const int kOff[17][2] = {{0, 0}, {0x00, 1}, {0x0a, 1}, {0, 0}, {0x01, 1}, {0x02, 1}, {0x14, 4},
                                               {0x18, 1}, {0x19, 1}, {0x1a, 1}, {0x1b, 1}, {0x1c, 2}, {0x1e, 2},
                                               {0x20, 4}, {0x24, 4}, {0x28, 4}, {0x2c, 4}};
               if (c == 0 || c > 16) return true;
               if (c == 3) return (expl_field(e, 0x04, 4) & (1u << (static_cast<uint32_t>(v) & 0x1f))) != 0;
               return cmpv(static_cast<int32_t>(expl_field(e, kOff[c][0], kOff[c][1])), v, ge); }) != 0;
}

// 0x8f4120(x, y, k, ge, v): tile word / units / building on the square.
bool orig_8f4120_square(GameWorld& w, const GameData& gd, int x, int y, uint32_t k, bool ge, int32_t v) {
    const MapTile* t = tile_at(w, x, y);
    const uint32_t f = t ? t->oflags : 0;                                 // .c:5 (no bounds check)
    switch (k) {
        case 0: return cmpv(x, v, ge);
        case 1: return cmpv(y, v, ge);
        case 2: return ((1u << (static_cast<uint32_t>(v) & 0x1f)) & f) != 0;
        case 3: return cmpv(static_cast<int32_t>(f >> 0x1d), v, ge);
        case 4: return cmpv(static_cast<int32_t>((f >> 0x14) & 7u), v, ge);
        case 5: return cmpv(static_cast<int32_t>((f >> 0x11) & 7u), v, ge);
        case 6: return cmpv(static_cast<int32_t>(f & 7u), v, ge);
        case 7: return cmpv(static_cast<int32_t>((f >> 0x19) & 7u), v, ge);
        case 8: case 9: case 10: case 11: case 12: {                      // .c:30-72
            if ((f & 1000u) == 0) return false;
            uint8_t s = 0xff;
            if (origmove::orig_4a5270_unit_on_tile(w, gd, static_cast<uint32_t>(x) << 5, static_cast<uint32_t>(y) << 5, &s) < 0) return false;
            for (int i = origmove::orig_4a54a0_next_unit_on_tile(w, gd, static_cast<uint8_t>(x), static_cast<uint8_t>(y), s, -1); i >= 0;
                 i = origmove::orig_4a54a0_next_unit_on_tile(w, gd, static_cast<uint8_t>(x), static_cast<uint8_t>(y), s, i)) {
                const UnitEntity& u = w.mission.units[static_cast<size_t>(i)];
                bool hit;
                if (k == 10) hit = cmpv(unit_byte(w, gd, u, 0x0e), v, ge);
                else if (k == 9) hit = cmpv(sx8(ut_b(gd, u.type, 0x01)), v, ge);
                else if (k == 11) hit = (le([&](int o) { return unit_byte(w, gd, u, o); }, 0x08, 4) & (1u << (static_cast<uint32_t>(v) & 0x1f))) != 0;
                else if (k == 12) hit = cmpv(u.st, v, ge);
                else hit = cmpv(u.type, v, ge);
                if (hit) return true;
            }
            return false;
        }
        case 13: case 14: case 15: case 16: case 17: case 18: {          // .c:73-110
            if ((f & 0x10u) == 0) return false;
            const int bi = originput::orig_4a5640_building_at(w, gd, x, y);
            if (bi < 0) return false;
            const BuildingEntity& b = w.mission.buildings[static_cast<size_t>(bi)];
            switch (k) {
                case 14: return cmpv(sx8(bt_b(gd, b.type, 0x88)), v, ge);
                case 15: return cmpv(bldg_byte(w, b, 0x0e), v, ge);
                case 16: return (origbldg::flags28(b) & (1u << (static_cast<uint32_t>(v) & 0x1f))) != 0;
                case 17: return cmpv(b.bst, v, ge);
                case 18: {
                    const uint32_t yb = static_cast<uint16_t>(static_cast<uint32_t>(b.y_fp) >> 16);
                    return cmpv(static_cast<int32_t>((static_cast<uint32_t>(x) - static_cast<uint32_t>(b.x_fp >> 0x15)) +
                                                     (static_cast<uint32_t>(y) - ((yb - bt_b(gd, b.type, 0x86)) >> 5)) * 4), v, ge);
                }
                default: return cmpv(sx8(b.type), v, ge);
            }
        }
        default: return false;
    }
}

// 0x8f4a80(filter, tile, x, y)
bool filter_tile(GameWorld& w, const GameData& gd, const uint8_t* f, int x, int y) {
    if (!orig_8f1900_area(w, f, x * 0x20 + 0x10, y * 0x20 + 0x10)) return false;   // .c:6
    const MapTile* t = tile_at(w, x, y);
    static const MapTile kNone{};
    const MapTile& tl = t ? *t : kNone;
    return filter_loop(w, f, [&](uint32_t c, int32_t v, bool ge, bool*) -> bool {
               switch (c) {
                   case 0: return true;
                   case 1: return cmpv(tl.tile_index, v, ge);
                   case 2: return cmpv(tl.tile_index % 0x14, v, ge);
                   case 3: return cmpv(tl.tile_index / 0x14, v, ge);
                   case 4:
                       switch (v) {
                           case 0: return kMouseOverMap;
                           case 1: return (tl.shroud & 0xfu) == 1;
                           case 2: return (tl.shroud & 0xfu) != 0;
                           case 3: return (tl.shroud & 0xfu) != 1;
                           case 4: return (tl.shroud & 0xfu) == 0;
                           case 5: return tl.tile_index != tl.orig_tile_index;
                           case 6: return (tl.oflags & 0x3e0u) != 0;
                           case 7: return (tl.oflags & 1000u) != 0;
                           case 8: return (tl.oflags & 0x3f8u) != 0;
                           default: return false;
                       }
                   case 5: return cmpv(tl.tile_damage, v, ge);
                   case 6: return cmpv(sx8(tl.shroud), v, ge);
                   default: return orig_8f4120_square(w, gd, x, y, c - 7, ge, v);
               } }) != 0;
}

// CrateItem::kind is our internal crate kind (mission.cpp:905-909 and world.cpp check_crate_pickup_for_unit):
// original slot type +2 (0x8d4ce0 switch) 0 cash, 1 explosion, 2 reveal, 3 hide map, 4 unit, 5 stealth, 6 event,
// 7 inert <-> internal 0, 4, 2, 5, 1, 3, 6, 7. Values above 7 are kept as they are.

// Timed-object slot k of 0x517b98 (12 bytes): +0 x, +1 y, +2 type, +3 active, +4 image, +5, +6 data, +7,
// +8 timer. [bridge] our crate list entry k stands for slot k (spice blooms are kept apart).
bool crate_slot(const GameWorld& w, int k, uint8_t b[8], int32_t* timer) {
    if (k < 0 || static_cast<size_t>(k) >= w.crates.size()) { std::memset(b, 0, 8); *timer = 0; return false; }
    const CrateItem& c = w.crates[static_cast<size_t>(k)];
    b[0] = static_cast<uint8_t>(c.tile_x); b[1] = static_cast<uint8_t>(c.tile_y); b[2] = crate_type_of_kind(c.kind);
    b[3] = c.alive ? 1 : 0; b[4] = c.image; b[5] = c.b5; b[6] = c.ext_data; b[7] = c.b7;
    *timer = c.timer;
    return true;
}
// 0x8f4d70(filter, slot)
bool filter_crate(GameWorld& w, const GameData& gd, const uint8_t* f, int k) {
    uint8_t s[8];
    int32_t timer = 0;
    crate_slot(w, k, s, &timer);
    if (s[3] == 0 || !orig_8f1900_area(w, f, s[0] * 0x20 + 0x10, s[1] * 0x20 + 0x10)) return false;   // .c:5-9
    return filter_loop(w, f, [&](uint32_t c, int32_t v, bool ge, bool*) -> bool {
               switch (c) {
                   case 0: return true;
                   case 1: return cmpv(s[2], v, ge);
                   case 2: return cmpv(s[4], v, ge);
                   case 3:
                       if (v == 1) return static_cast<uint8_t>(s[2] - 8) < 3;
                       if (v == 0) return kMouseOverMap;
                       if (v == 2) {
                           if (static_cast<uint8_t>(s[2] - 8) < 3) return (static_cast<uint8_t>(~s[6]) >> 7) != 0;
                           return s[2] == 1 && (s[6] >> 7) != 0;
                       }
                       if (v == 3) {
                           if (s[2] != 1 || s[6] == 0) return s[4] == 4;
                           return true;
                       }
                       return true;
                   case 4: return cmpv(s[6], v, ge);
                   case 5: return ((1u << (static_cast<uint32_t>(v) & 0x1f)) & s[6]) != 0;
                   case 6: return cmpv(s[5], v, ge);
                   case 7: return cmpv(timer, v, ge);
                   case 8: return cmpv(timer / 0x19, v, ge);
                   case 9: return cmpv(s[7], v, ge);
                   default: return orig_8f4120_square(w, gd, s[0], s[1], c - 10, ge, v);
               } }) != 0;
}

// 0x8f2460(filter, side)
bool filter_side(GameWorld& w, const GameData& gd, const uint8_t* f, int side_in) {
    const uint32_t side = static_cast<uint32_t>(side_in);
    const uint32_t s8 = side & 7u;
    const SideEconomy& ec = w.economy[s8];
    const uint32_t ps = ps_of(w);
    return filter_loop(w, f, [&](uint32_t c, int32_t v, bool ge, bool*) -> bool {
               auto upg = [&](int32_t g) -> int32_t { return (g >= 0 && g < 24) ? ec.group_upgrade_level[static_cast<size_t>(g)] : 0; };
               switch (c) {
                   case 0: return true;
                   case 1: return cmpv(static_cast<int32_t>(side), v, ge);
                   case 2: return cmpv(sx8(w.mission.side_house[s8]), v, ge);     // CSide +0x24253 (0x44f8e0.c:206)
                   case 3: return cmpv(sx8(w.mission.side_tech[s8]), v, ge);      // DAT_006b87c8
                   case 4:
                       switch (v) {
                           case 0: return side == ps;
                           case 1: case 2: case 3: return dip_raw(w, side, ps) == static_cast<uint8_t>(v - 1);
                           case 4: return w.cai[s8].u8(origai::off::kActive) != 0;   // DAT_004f4118 + side * 0x1db8 + 1
                           case 5: return w.side_present[s8] != 0;                  // +0x24250
                           case 6: return w.evs.has_unit[s8] != 0;                  // DAT_006b8268
                           case 7: return w.evs.has_bldg[s8] != 0;                  // DAT_006b87c0
                           default: return false;
                       }
                   case 5: case 6: case 7: return dip_raw(w, side, v) == static_cast<uint8_t>(c - 5);
                   case 8: return cmpv(ec.cash + ec.spice, v, ge);                  // +0x2425c + +0x24254
                   case 9: return cmpv(ec.spice, v, ge);
                   case 10: return cmpv(ec.cash, v, ge);
                   case 11: return cmpv(w.get_storage_capacity(static_cast<uint8_t>(s8), gd), v, ge);   // +0x24258
                   case 12: return cmpv(w.power_percent(static_cast<uint8_t>(s8)), v, ge);              // +0x245b0
                   case 13: return cmpv(ec.power_generated, v, ge);
                   case 14: return cmpv(ec.power_consumed, v, ge);
                   case 15: return upg(v) != 0;
                   case 16: return 1 < upg(v);
                   case 17: return 2 < upg(v);
                   case 18: return cmpv(ec.total_harvested, v, ge);
                   case 19: return cmpv(w.side_units_built[s8], v, ge);
                   case 20: return cmpv(w.side_buildings_built[s8], v, ge);
                   case 21: return cmpv(w.side_casualties[s8], v, ge);
                   case 22: return cmpv(w.side_buildings_lost[s8], v, ge);
                   case 23: return cmpv(w.side_enemy_units_killed[s8], v, ge);
                   case 24: return cmpv(w.side_enemy_bldgs_killed[s8], v, ge);
                   default: return false;
               } }) != 0;
}

// 0x8f2870(filter, unit type)
bool filter_unit_type(GameWorld& w, const GameData& gd, const uint8_t* f, int type) {
    const uint32_t t = static_cast<uint32_t>(type);
    const int32_t tb = sx8(ut_b(gd, t, 0x2d));
    const bool flyer = (static_cast<uint8_t>(tb - 8) < 3) || tb == 5 || tb == 2;   // .c:13-24
    return filter_loop(w, f, [&](uint32_t c, int32_t v, bool ge, bool*) -> bool {
               if (c >= 0x13) return false;                                        // .c:18-20 default 0 (negated)
               switch (c) {
                   case 0: return true;
                   case 1: return cmpv(type, v, ge);
                   case 2: return cmpv(sx8(ut_b(gd, t, 0x01)), v, ge);
                   case 3: return cmpv(tb, v, ge);
                   case 4:
                       switch (v) {
                           case 0: return ut_b(gd, t, 0x11) != 0;
                           case 1: return ut_b(gd, t, 0x11) == 0 && !flyer;
                           case 2: return ut_b(gd, t, 0x11) == 0 && ut_b(gd, t, 0x35) == 0 && !flyer;
                           case 3: return ut_b(gd, t, 0x11) == 0 && ut_b(gd, t, 0x35) != 0 && !flyer;
                           case 4: return flyer;
                           case 5: return ut_b(gd, t, 0x0c) != 0xff;
                           case 6: return ut_b(gd, t, 0x0d) != 0xff;
                           case 7: return ut_b(gd, t, 0x26) != 0;
                           case 8: return ut_b(gd, t, 0xab) != 0;
                           default: return false;
                       }
                   case 5: return ((1u << (static_cast<uint32_t>(v) & 0x1f)) & static_cast<uint32_t>(sx8(ut_b(gd, t, 0x00)))) != 0;
                   case 6: return cmpv(sx8(ut_b(gd, t, 0x24)), v, ge);
                   case 7: return cmpv(ut_i(gd, t, 0x28), v, ge);
                   case 8: return cmpv(ut_i(gd, t, 0x30), v, ge);
                   case 9: return cmpv(sx8(ut_b(gd, t, 0x02)), v, ge);
                   case 10: return cmpv(sx8(ut_b(gd, t, 0xa9)), v, ge);
                   case 11: return cmpv(sx8(ut_b(gd, t, 0x0c)), v, ge);
                   case 12: return cmpv(sx8(ut_b(gd, t, 0x0d)), v, ge);
                   case 13: return cmpv(sx8(ut_b(gd, t, 0x10)), v, ge);
                   case 14: { const int8_t p = static_cast<int8_t>(ut_b(gd, t, 0x0c)); return cmpv(p == -1 ? 0 : wp_f(gd, p, 0x18), v, ge); }
                   case 15: return cmpv(ut_i(gd, t, 0x08) >> 0xc, v, ge);
                   case 16: return cmpv(sx8(ut_b(gd, t, 0x0e)), v, ge);
                   case 17: return cmpv(ut_i(gd, t, 0x04) / 100, v, ge);
                   default: return (static_cast<uint32_t>(ut_i(gd, t, 0x38)) & (1u << (static_cast<uint32_t>(v) & 0x1f))) != 0;   // 0x12
               } }) != 0;
}

// 0x8f2c50(filter, building type)
bool filter_bldg_type(GameWorld& w, const GameData& gd, const uint8_t* f, int type) {
    const uint32_t t = static_cast<uint32_t>(type);
    return filter_loop(w, f, [&](uint32_t c, int32_t v, bool ge, bool*) -> bool {
               switch (c) {
                   case 1: return cmpv(type, v, ge);
                   case 2: return cmpv(sx8(bt_b(gd, t, 0x88)), v, ge);
                   case 3: return cmpv(sx8(bt_b(gd, t, 0x5c)), v, ge);
                   case 4:
                       switch (v) {
                           case 0: return 0 < bt_i(gd, t, 0x3c);
                           case 1: return bt_i(gd, t, 0x3c) < 0;
                           case 2: return bt_b(gd, t, 0x4e) != 0;
                           case 3: return 0 < bt_i(gd, t, 0x08);
                           case 4: return bt_b(gd, t, 0x0c) != 0xff;
                           case 5: return bt_b(gd, t, 0x0d) != 0xff;
                           case 6: return bt_i(gd, t, 0x18) != -1;
                           default: return true;
                       }
                   case 5: return ((1u << (static_cast<uint32_t>(v) & 0x1f)) & static_cast<uint32_t>(sx8(bt_b(gd, t, 0x04)))) != 0;
                   case 6: return cmpv(sx8(bt_b(gd, t, 0x10)), v, ge);
                   case 7: return cmpv(bt_i(gd, t, 0x40), v, ge);
                   case 8: return cmpv(bt_i(gd, t, 0x48), v, ge);
                   case 9: return cmpv(sx8(bt_b(gd, t, 0x05)), v, ge);
                   case 10: return cmpv(sx8(bt_b(gd, t, 0x0c)), v, ge);
                   case 11: return cmpv(sx8(bt_b(gd, t, 0x0d)), v, ge);
                   case 12: return cmpv(sx8(bt_b(gd, t, 0x0e)), v, ge);
                   case 13: return cmpv(std::max(0, bt_i(gd, t, 0x3c)), v, ge);
                   case 14: { const int32_t p = bt_i(gd, t, 0x3c); return cmpv(p < 0 ? -p : 0, v, ge); }
                   case 15: { const int8_t p = static_cast<int8_t>(bt_b(gd, t, 0x0c)); return cmpv(p == -1 ? 0 : wp_f(gd, p, 0x18), v, ge); }
                   case 16: return cmpv(sx8(bt_b(gd, t, 0x07)), v, ge);
                   case 17: return cmpv(bt_i(gd, t, 0x00) / 100, v, ge);
                   case 18: return (static_cast<uint32_t>(bt_i(gd, t, 0x58)) & (1u << (static_cast<uint32_t>(v) & 0x1f))) != 0;
                   default: return true;
               } }) != 0;
}

// 0x8fb240(filter, &x0, &y0, &x1, &y1): the filter's rectangle (whole map unless +4 & 3 == 1).
void orig_8fb240_rect(const GameWorld& w, const uint8_t* f, int* x0, int* y0, int* x1, int* y1) {
    *x0 = 0;                                                              // .c:12-15
    *y0 = 0;
    *x1 = w.mission.width - 1;
    *y1 = w.mission.height - 1;
    if ((f[4] & 3u) != 1u) return;                                        // .c:16
    const int a = ind(w, f[4], 4, f[0]);                                  // .c:19-22
    const int b = ind(w, f[4], 5, f[1]);
    const int c = ind(w, f[4], 6, f[2]);
    const int d = ind(w, f[4], 7, f[3]);
    const uint8_t mode = (f[4] >> 2) & 3u;                                // .c:23
    if (mode != 0) {
        if (mode < 3) {                                                   // .c:25-45: centre +- radius
            *x0 = std::max(*x0, a - c);
            *y0 = std::max(*y0, b - c);
            *x1 = (*x1 < a + c) ? *x1 : a + c;
            *y1 = (*y1 < b + c) ? *y1 : b + c;
            return;
        }
        const int r = (c < 0 ? c + 0x1f : c) >> 5;                        // .c:47-52: pixel radius / 32
        *x0 = std::max(*x0, a - r);
        *y0 = std::max(b - r, *y0);
        *x1 = (*x1 < a + r) ? *x1 : a + r;
        *y1 = (*y1 < b + r) ? *y1 : b + r;
        return;
    }
    *x0 = a;                                                              // .c:80-83
    *y0 = b;
    *x1 = c;
    *y1 = d;
}

// 0x8f0ec0(filter): up to 8 comparisons of a variable with a value / variable, joined by
// precedence levels 3..0 (odd = OR, even = AND).
uint8_t orig_8f0ec0_expr(const GameWorld& w, const uint8_t* f) {
    uint8_t vals[28] = {};
    const uint32_t ops = static_cast<uint32_t>(rd32(f));
    const uint32_t n = f[7];
    for (int i = 0; i < 8; ++i) {                                          // .c:21-67
        if (i < static_cast<int>(n)) {
            const int32_t a = var(w, static_cast<int8_t>(f[8 + i]));
            const int32_t b = ind(w, f[6], static_cast<uint32_t>(i), static_cast<int8_t>(f[0x10 + i]));
            switch ((ops >> ((i * 4) & 0x1f)) & 0xfu) {
                case 0: vals[i] = a == b; break;
                case 1: vals[i] = a != b; break;
                case 2: vals[i] = b <= a; break;
                case 3: vals[i] = b < a; break;
                case 4: vals[i] = a <= b; break;
                case 5: vals[i] = a < b; break;
                case 6: vals[i] = static_cast<uint8_t>((a >> (b & 0x1f)) & 1); break;
                case 7: vals[i] = static_cast<uint8_t>(((a >> (b & 0x1f)) & 1) ^ 1); break;
                default: break;   // .c:30: other operators leave the byte as it was (0 here)
            }
        } else {
            vals[i] = 1;                                                   // .c:64-66
        }
    }
    const uint32_t con = static_cast<uint32_t>(rd32(f + 4));
    uint8_t lv[16] = {};   // local_3c[7..15] are not written by the original (stack garbage); 0 here
    for (int k = 0; k < 7; ++k) lv[k] = static_cast<uint8_t>((con >> (2 * k)) & 3u);   // .c:72-79
    int level = 3, consumed = 0;
    for (;;) {                                                             // .c:80-131
        const int m = static_cast<int>(n - 1) - consumed;
        int removed = 0;
        if (m >= 1) {
            int i = 0;
            for (;;) {
                bool done = false;
                for (;;) {
                    const int j = i - removed;
                    if (static_cast<int>(static_cast<int8_t>(lv[j])) != level) break;
                    uint8_t r;
                    if ((level & 1) == 0) r = (vals[j] != 0 && vals[j + 1] != 0) ? vals[j + 1] : 0;
                    else r = vals[j] != 0 ? vals[j] : vals[j + 1];
                    vals[j] = r;
                    for (int k = j + 1; k < m && k <= j + 8; ++k) vals[k] = vals[k + 1];
                    for (int k = j; k < m && k <= j + 6; ++k) lv[k] = lv[k + 1];
                    ++i;
                    ++removed;
                    if (i == m) { done = true; break; }
                }
                if (done) break;
                ++i;
                if (i == m) break;
            }
        }
        --level;
        consumed += removed;
        if (level == -1) return vals[0];
    }
}

// Starport arrays of CSide as int arrays: +0x24268 basket, +0x24358 stock, +0x24448 price; index -1
// (an empty icon slot +0x262a8) reads the last entry of the array before it.
int32_t sp_basket(const SideEconomy& ec, int t) { return (t >= 0 && t < 60) ? ec.starport_basket[static_cast<size_t>(t)] : 0; }
int32_t sp_stock(const SideEconomy& ec, int t) {
    if (t == -1) return sp_basket(ec, 59);
    return (t >= 0 && t < 60) ? ec.starport_stock[static_cast<size_t>(t)] : 0;
}
int32_t sp_price(const SideEconomy& ec, int t) {
    if (t == -1) return sp_stock(ec, 59);
    return (t >= 0 && t < 60) ? ec.starport_prices[static_cast<size_t>(t)] : 0;
}
int32_t sp_icon_sum(const SideEconomy& ec, int32_t (*get)(const SideEconomy&, int)) {
    int32_t s = 0;
    for (int k = 0; k < 8; ++k) s += get(ec, ec.starport_icons[static_cast<size_t>(k)]);   // +0x262a8..+0x262c4
    return s;
}

// float (IEEE binary32 bits) < x exactly, x = num / 2^30 (num >= 0), as the x87 compare of 0x8e78a0.
bool f32_less_than_scaled(uint32_t fbits, __int128 num) {
    const bool neg = (fbits >> 31) != 0;
    const int exp = static_cast<int>((fbits >> 23) & 0xffu);
    const uint32_t frac = fbits & 0x7fffffu;
    if (exp == 255) return frac == 0 && neg;                              // NaN false, -inf true, +inf false
    __int128 mant = (exp == 0) ? frac : (frac | 0x800000u);
    const int sh = (exp == 0 ? -149 : exp - 150) + 30;                    // value * 2^30 = mant * 2^sh
    if (mant == 0) return 0 < num;
    if (neg) return true;                                                 // negative < num (num >= 0)
    if (sh >= 0) {
        if (sh > 70) return false;
        return (mant << sh) < num;
    }
    if (-sh > 120) return 0 < num;
    // mant * 2^sh < num  <=>  mant < num * 2^-sh
    const int s = -sh;
    if (s >= 100) return true;
    return mant < (num << s);
}

}  // namespace

int32_t orig_8e7740_var(const GameWorld& w, int32_t v) { return var(w, v); }
uint8_t ev_type_of(GameWorld& w, int i) { return ev_type(w, i); }

void orig_8e7700_var_set(GameWorld& w, int32_t v, int32_t value) {
    if (v < 0 || v >= kVars) return;
    const size_t i = static_cast<size_t>(v);
    if (w.evs.var_tick[i] != static_cast<int32_t>(w.tick)) {              // 0x8e7700.c:3-6
        w.evs.var_tick[i] = static_cast<int32_t>(w.tick);
        w.evs.var_prev[i] = w.mission.mission_vars[i];
    }
    w.mission.mission_vars[i] = value;                                    // .c:7
}

int32_t orig_8fb3f0_op(GameWorld& w, int32_t cur_s, int32_t val_s, int op) {
    // 0x8fb3f0.c:5-95. Ops 19..24 draw sim_rand once. A zero divisor faults in the original; here
    // the operation returns `cur` (5, 20, 21, 23, 24) or 0 (6, 19, 22) instead.
    const uint32_t cur = static_cast<uint32_t>(cur_s), val = static_cast<uint32_t>(val_s);
    const int32_t sval = val_s;
    auto rnd = [&]() { return static_cast<int32_t>(w.sim_rand()); };
    switch (op) {
        case 0:  return val_s;
        case 1:  return static_cast<int32_t>(cur + val);
        case 2:  return static_cast<int32_t>(cur - val);
        case 3:  return static_cast<int32_t>(cur * val);
        case 4:  return static_cast<int32_t>(cur * val) / 100;
        // INT_MIN / -1 faults on x86-64 (as in the original); -1 is a wrapping negate and leaves remainder 0
        case 5:  return sval == -1 ? static_cast<int32_t>(0u - cur) : (sval != 0 ? cur_s / sval : cur_s);
        case 6:  return (sval != 0 && sval != -1) ? cur_s % sval : 0;
        case 7:  return (sval <= cur_s) ? val_s : cur_s;
        case 8:  return (cur_s <= sval) ? val_s : cur_s;
        case 9:  return std::min<int32_t>(255, static_cast<int32_t>(cur + val));
        case 10: return std::max<int32_t>(0, static_cast<int32_t>(cur - val));
        case 11: return static_cast<int32_t>(cur & val);
        case 12: return static_cast<int32_t>(cur | val);
        case 13: return static_cast<int32_t>(cur ^ val);
        case 14: return static_cast<int32_t>(cur << (val & 31u));
        case 15: return cur_s >> (val & 31u);
        case 16: return static_cast<int32_t>(cur | (1u << (val & 31u)));
        case 17: return static_cast<int32_t>(cur & ~(1u << (val & 31u)));
        case 18: return static_cast<int32_t>(cur ^ (1u << (val & 31u)));
        case 19: return sval != 0 ? rnd() % sval : 0;
        case 20: return sval != 0 ? cur_s + rnd() % sval : cur_s;
        case 21: return sval != 0 ? cur_s - rnd() % sval : cur_s;
        case 22: return sval != 0 ? cur_s * (rnd() % sval) : 0;
        case 23: { const int32_t p = static_cast<int32_t>(cur * val) / 100; return p != 0 ? cur_s + rnd() % p : cur_s; }
        case 24: { const int32_t p = static_cast<int32_t>(cur * val) / 100; return p != 0 ? cur_s - rnd() % p : cur_s; }
        default: return cur_s;
    }
}

bool win_flag(const GameWorld& w) { return w.outcome == MissionOutcome::Victory; }
bool lose_flag(const GameWorld& w) { return w.outcome == MissionOutcome::Defeat; }

// ---------------------------------------------------------------------------------------------
// 0x8e2b50 / 0x8e2b90 / 0x8d5fb0
// ---------------------------------------------------------------------------------------------
namespace {

// 0x8e2b50: block-start event types (0xe9 callable block, 0xea hook, 0xed if, 0xf0..0xfc loops)
bool is_block_start(uint8_t t) { return t == 0xed || static_cast<uint8_t>(t - 0xe9) < 2 || static_cast<uint8_t>(t - 0xf0) < 0xd; }

// 0x8e2b90(i): index of the END (0xff) that closes block event i; records the first ELSE-IF /
// ELSE (0xee / 0xef) of an IF / ELSE-IF (0xed / 0xee) at the same depth in else_link[i]. The
// original is an unrolled recursion (nesting depth limited by the unrolling, "Missing END" past it);
// this is the same walk as a recursion without that limit. Returns -1 for a missing END (the
// original logs "Missing END event for block-start event %d" and returns 0).
int match_end(GameWorld& w, int i) {
    const int n = static_cast<int>(w.evs.nev);
    int j = i + 1;
    while (j < n) {
        const uint8_t b = ev_type(w, j);
        if (w.evs.else_link[static_cast<size_t>(i)] == -1 &&
            static_cast<uint8_t>(ev_type(w, i) + 0x13) < 2 && static_cast<uint8_t>(b + 0x12) < 2) {
            w.evs.else_link[static_cast<size_t>(i)] = j;                  // 0x8e2b90.c:41-45
        } else if (b == 0xff) {
            return j;                                                     // .c:47-49
        }
        if (!is_block_start(b)) { ++j; continue; }                        // .c:50-54
        const int e = match_end(w, j);                                    // nested block
        if (e < 0) return -1;
        j = e + 1;
    }
    return -1;
}

}  // namespace

void rebuild_derived(GameWorld& w) {
    auto& s = w.evs;
    // 0x8d5fb0 (disasm 0x8d6098-0x8d60e0): next[i] = i + 1, else[i] = -1 for all 0x400 slots; a block
    // start or an ELSE-IF / ELSE jumps past its END.
    for (int i = 0; i < kMaxEvents; ++i) {
        s.next[static_cast<size_t>(i)] = i + 1;
        s.else_link[static_cast<size_t>(i)] = -1;
    }
    for (int i = 0; i < kMaxEvents; ++i) {
        const uint8_t t = ev_type(w, i);
        if (is_block_start(t) || static_cast<uint8_t>(t + 0x12) < 2) {
            const int e = match_end(w, i);
            // [deviation] a missing END makes the original jump back to event 1 (returns 0); here the
            // block runs to the end of the list instead of looping forever.
            s.next[static_cast<size_t>(i)] = (e < 0) ? static_cast<int32_t>(std::max<uint32_t>(s.nev, static_cast<uint32_t>(i + 1))) : e + 1;
        }
    }
    // 0x8d5fb0.c:152-180: hook table, event type 0xea, hook id at +0x0e (first one wins).
    s.hooks.fill(-1);
    for (int i = 0; i < kMaxEvents; ++i) {
        const uint8_t* e = E(w, i);
        if (e[0x0d] != 0xea) continue;
        const uint8_t h = e[0x0e];
        if (h >= kHooks) continue;                                         // "Invalid hook type"
        if (s.hooks[h] == -1) s.hooks[h] = i;                              // else "defined more than once"
    }
}

void orig_8d5fb0_setup(GameWorld& w) {
    auto& s = w.evs;
    s = OrigEventState{};
    s.ncond = static_cast<uint32_t>(std::min<size_t>(w.mission.conditions.size(), kMaxConds));
    s.nev = static_cast<uint32_t>(std::min<size_t>(w.mission.events.size(), kMaxEvents));
    s.ev.assign(kMaxEvents, std::array<uint8_t, 72>{});
    for (uint32_t i = 0; i < s.ncond; ++i) s.cond[i] = w.mission.conditions[i].raw;
    for (uint32_t i = 0; i < s.nev; ++i) s.ev[i] = w.mission.events[i].raw;
    // 0x8d5fb0.c:80-100: INTERVAL / TIMER (type 2 / 3) +0x14 = 0; FLAG (type 9) +0x08 = 0
    for (uint32_t i = 0; i < s.ncond; ++i) {
        uint8_t* c = C(w, i);
        if (static_cast<uint8_t>(c[0x19] - 2u) < 2) wr32(c + 0x14, 0);
        if (c[0x19] == 9) wr32(c + 0x08, 0);
    }
    // 0x448550 game start, disasm 0x4485f8 / 0x4485ff (just before this): DAT_006b63c8 = 0, DAT_006b7050 = 1
    s.game_over = 0;
    s.non_ai_alive = 1;
    // .c:103-110: the 256 variables {value, prev, tick} = 0
    w.mission.mission_vars.fill(0);
    s.var_prev.fill(0);
    s.var_tick.fill(0);
    rebuild_derived(w);
}

// ---------------------------------------------------------------------------------------------
// 0x455290 / 0x44f770
// ---------------------------------------------------------------------------------------------
void orig_44f770_init_side_checks(GameWorld& w, const GameData& gd) {
    for (int b = 0; b < 0x10; ++b) orig_455290_side_check(w, gd, b >> 1, b & 1);   // 0x44f770.c:19-23
}

uint8_t orig_455290_side_check(GameWorld& w, const GameData& gd, int side_in, int mode) {
    auto& s = w.evs;
    if ((mode & 1) == 0) {
        // .c:24-36: any building of the side whose template behaviour is not 14 (wall)
        uint8_t none = 1;
        for (const auto& b : w.mission.buildings) {
            if (!b.alive || (b.side & 7u) != static_cast<uint32_t>(side_in & 7)) continue;
            if (b.type < gd.buildings.size() && gd.buildings[b.type].behavior == 14) continue;
            none = 0;
            break;
        }
        s.has_bldg[static_cast<size_t>(side_in & 0xff) & 7u] = (none == 0);
        return none;
    }
    const size_t side = static_cast<size_t>(side_in & 0xff) & 7u;
    uint8_t none = 1;                                                     // .c:38-40
    s.unit_mask[side] = 3;
    const uint8_t mcv = gd.special_indices.unit_mcv;                      // DAT_006d60e4 byte 3
    for (const auto& u : w.mission.units) {
        if (!in_unit_list(u) || (u.side & 7u) != side) continue;
        if ((u.uflags & 0x40u) != 0) continue;                           // .c:45 aircraft
        if (u.type >= gd.units.size()) continue;
        const auto& ut = gd.units[u.type];
        if (ut.behavior == 5) continue;                                   // .c:46 worm
        none = 0;                                                         // .c:47
        if (s.has_bldg[side] == 0) {                                      // .c:48
            const uint8_t m = s.unit_mask[side];
            if (ut.is_infantry == 0) {                                    // .c:49-55 vehicle
                s.unit_mask[side] = m & 0xfdu;
                if (ut.primary_weapon != -1 || u.type == mcv) s.unit_mask[side] = m & 0xfcu;
            } else {                                                      // .c:57-62 infantry
                s.unit_mask[side] = m & 0xfeu;
                if (ut.primary_weapon != -1) s.unit_mask[side] = m & 0xfcu;
            }
        } else {
            s.unit_mask[side] = 0;                                        // .c:65
        }
    }
    s.has_unit[side] = (none == 0);                                       // .c:72
    return none;
}

// ---------------------------------------------------------------------------------------------
// Conditions (0x8e6290.c:81-311)
// ---------------------------------------------------------------------------------------------
namespace {

// 0x8e7af0 / 0x8e7bb0 / 0x8e7c70 / 0x8e7d10 counting frame: N = max(1, +0x1b), +0x1a & 1 = exactly.
struct CountFrame {
    uint8_t exact;
    uint32_t n;
    uint32_t count = 0;
    explicit CountFrame(const uint8_t* c) : exact(c[0x1a] & 1u), n(c[0x1b] > 1 ? c[0x1b] : 1u) {}
    // returns 1 = return true, 2 = return false, 0 = go on
    int add(bool pass) {
        count = count + 1 - (pass ? 0u : 1u);
        if (count == n && !exact) return 1;
        if (static_cast<int32_t>(n) < static_cast<int32_t>(count) && exact) return 2;
        return 0;
    }
    uint8_t end() const { return (count == n) & exact; }
};

uint8_t cond_check_units(GameWorld& w, const GameData& gd, const uint8_t* c) {         // 0x8e7af0
    CountFrame f(c);
    for (uint32_t s = 0; s < 8; ++s) {
        if (c[0x18] != 8 && c[0x18] != s) continue;
        for (const auto& u : w.mission.units) {
            if (!in_unit_list(u) || (u.side & 7u) != s) continue;
            const int r = f.add(filter_unit(w, gd, c, u, static_cast<int>(s)));
            if (r == 1) return 1;
            if (r == 2) return 0;
        }
    }
    return f.end();
}
uint8_t cond_check_bldgs(GameWorld& w, const GameData& gd, const uint8_t* c) {         // 0x8e7bb0 (same frame, list +0x10)
    CountFrame f(c);
    for (uint32_t s = 0; s < 8; ++s) {
        if (c[0x18] != 8 && c[0x18] != s) continue;
        for (const auto& b : w.mission.buildings) {
            if (!b.alive || (b.side & 7u) != s) continue;
            const int r = f.add(filter_bldg(w, gd, c, b, static_cast<int>(s)));
            if (r == 1) return 1;
            if (r == 2) return 0;
        }
    }
    return f.end();
}
uint8_t cond_check_crates(GameWorld& w, const GameData& gd, const uint8_t* c) {        // 0x8e7c70: 30 slots, active +3
    CountFrame f(c);
    // [bridge] our crates are a list, not the 30 slots of 0x517b98; entry k stands for slot k.
    for (int k = 0; k < 30; ++k) {
        if (static_cast<size_t>(k) >= w.crates.size() || !w.crates[static_cast<size_t>(k)].alive) continue;
        const int r = f.add(filter_crate(w, gd, c, k));
        if (r != 0) return r == 1 ? 1 : 0;   // .c:22-24 returns bVar3 (true only for r == 1)
    }
    return f.end();
}
uint8_t cond_check_tiles(GameWorld& w, const GameData& gd, const uint8_t* c) {         // 0x8e7d10
    CountFrame f(c);
    int x0, y0, x1, y1;
    orig_8fb240_rect(w, c, &x0, &y0, &x1, &y1);
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const int r = f.add(filter_tile(w, gd, c, x, y));
            if (r == 1) return 1;
            if (r == 2) return 0;
        }
    }
    return f.end();
}

// Tile by the original linear index (x + row offset y): no bounds check in the original.
const MapTile* tile_lin(const GameWorld& w, int x, int y) {
    const int64_t idx = static_cast<int64_t>(y) * w.mission.width + x;
    if (x < 0 || y < 0 || idx >= static_cast<int64_t>(w.mission.tiles.size())) return nullptr;
    return &w.mission.tiles[static_cast<size_t>(idx)];
}

}  // namespace

uint8_t eval_condition(GameWorld& w, const GameData& gd, int ci) {
    uint8_t* c = C(w, static_cast<uint32_t>(ci));
    const uint8_t cm = c[0x0e], fm = c[0x0f];
    // 0x8e6290.c:83-99 coordinates
    const int32_t x = (cm & 1) ? var(w, c[0x0c]) : c[0x0c];
    const int32_t y = (cm & 2) ? var(w, c[0x10]) : c[0x10];
    const int32_t x2 = (cm & 4) ? var(w, c[0x0d]) : c[0x0d];
    const int32_t y2 = (cm & 8) ? var(w, c[0x11]) : c[0x11];
    const uint8_t type = c[0x19];
    int32_t side = 0, b1a = 0, b1b = 0, arg1 = 0, arg0 = 0, arg2 = 0, v14 = 0;
    if (static_cast<uint8_t>(type - 0xe) >= 4) {                          // .c:101-140
        side = (fm & 0x01) ? var(w, c[0x18]) : c[0x18];
        b1a = (fm & 0x02) ? var(w, c[0x1a]) : c[0x1a];
        b1b = (fm & 0x04) ? var(w, c[0x1b]) : c[0x1b];
        arg1 = (fm & 0x08) ? var(w, rd32(c + 4)) : rd32(c + 4);
        arg0 = (fm & 0x10) ? var(w, rd32(c + 0)) : rd32(c + 0);
        arg2 = (fm & 0x20) ? var(w, rd32(c + 8)) : rd32(c + 8);
        v14 = (fm & 0x40) ? var(w, rd32(c + 0x14)) : rd32(c + 0x14);
    }
    const uint8_t s8 = static_cast<uint8_t>(side) & 7u;   // FUN_004a4660(side): CSide array index
    const SideEconomy& ec = w.economy[s8];
    const int32_t tick = static_cast<int32_t>(w.tick);
    switch (type) {
        case 0: {   // 0x8e7750: a building of the side with type == +0x1a
            for (const auto& b : w.mission.buildings)
                if (b.alive && (b.side & 7u) == s8 && b.type == static_cast<uint32_t>(b1a)) return 1;
            return 0;
        }
        case 1: {   // 0x8e7790: a unit of the side with type == +0x1b (the side list holds aircraft too)
            for (const auto& u : w.mission.units)
                if (in_unit_list(u) && (u.side & 7u) == s8 && u.type == static_cast<uint32_t>(b1b)) return 1;
            return 0;
        }
        case 2: {   // 0x8e77d0(+0x1a != 0, arg1, arg0, arg2, cond)
            if (b1a != 0) return 0;
            const int32_t off = gd.vars.intervals_are_off_by_one_tick ? 1 : 0;   // DAT_00986128
            const int32_t e = (tick - rd32(c + 0x14)) - (arg1 + off);
            const int32_t period = off + arg0;
            if (e < 0 || period == 0) return 0;   // period 0: division fault in the original
            if (e % period != 0) return 0;
            if (arg2 != 0) return e / period < arg2;
            return 1;
        }
        case 3: {   // 0x8e7830(+0x1a != 0, +0x1b, arg0, arg2, cond)
            if (b1a != 0) return 0;
            const int32_t e = tick - rd32(c + 0x14);
            if (e < 0) return 0;
            if (b1b == 1) return e < arg0;
            if (b1b == 0) return arg0 < e;
            if (b1b == 2) return e == arg0;
            if (b1b == 3) {   // arg0 0: division fault; the add wraps in 32 bits, x % -1 == 0
                const int32_t sum = static_cast<int32_t>(static_cast<uint32_t>(arg2) + static_cast<uint32_t>(e));
                return arg0 != 0 && (arg0 == -1 || sum % arg0 == 0);
            }
            return 0;
        }
        case 4: {   // 0x8e78a0(side, arg2, float +0x14): units lost > arg2 and threshold < ratio
            const int32_t lost = w.side_casualties[s8];                   // +0x24a08
            if (!(arg2 < lost)) return 0;
            const uint32_t killed = static_cast<uint32_t>(w.side_enemy_units_killed[s8]);   // +0x24c90
            const uint32_t fb = static_cast<uint32_t>(rd32(c + 0x14));
            if (killed == 0) return f32_less_than_scaled(fb, static_cast<__int128>(lost) << 30);   // (double)lost
            // (uint)(lost * 100) / killed * 0.0099999998f, 0.01f = 10737418 * 2^-30 (exact product)
            const uint32_t q = (static_cast<uint32_t>(lost) * 100u) / killed;
            return f32_less_than_scaled(fb, static_cast<__int128>(q) * 10737418);
        }
        case 5: return w.evs.has_bldg[s8] ^ 1;                            // .c:163 DAT_006b87c0[side] ^ 1
        case 6: return w.evs.has_unit[s8] ^ 1;                            // .c:166 DAT_006b8268[side] ^ 1
        case 7: {   // 0x8e7910(x, y, arg2, cond): local shroud byte of the tile == 0 -> arg2 - 1
            if (arg2 == 0) return 0;
            const MapTile* t = tile_lin(w, x, y);
            if (!t || t->shroud != 0) return 0;
            wr32(c + 8, arg2 - 1);
            return 1;
        }
        case 8: {   // 0x8e7950(side, +0x1a, +0x1b != 0, arg2)
            const uint8_t hs = (b1b != 0) ? s8 : w.player_side();
            const SideEconomy& he = w.economy[hs];
            if (b1a == 1) return arg2 <= he.spice;                       // +0x24254
            if (b1a == 0) return arg2 <= he.cash + he.spice;             // +0x2425c + +0x24254
            if (b1a == 2) return arg2 <= he.cash;
            if (b1a == 3) return arg2 <= w.get_storage_capacity(hs, gd);  // +0x24258
            return 0;
        }
        case 9: return arg2 != 0;                                         // .c:177
        case 10: {  // 0x8e79f0(arg1, arg0, arg2, +0x14, cond)
            const uint32_t gate = static_cast<uint32_t>(v14);
            if (gate != 0) {
                if (w.tick < gate) return 0;
                if (gate < w.tick) return c[0x1a] != 0;
            }
            if (arg1 == 0) return 0;   // division fault in the original
            const int32_t r = static_cast<int32_t>(w.event_tick_roll) % arg1 + 1;   // DAT_009a3fa4
            const uint8_t hit = (r <= arg2 && arg0 <= r) ? 1 : 0;
            c[0x1a] = hit;
            return hit;
        }
        case 11: {  // 0x8e7a40(+0x1a, +0x1b, arg1, arg0, arg2, cond)
            if (b1a == 1) return 0;
            int32_t cnt;
            if (b1a == 0) {
                c[0x18] = static_cast<uint8_t>(b1b);
                const int32_t r = static_cast<int32_t>(w.sim_rand());
                c[0x1a] = 2;
                const int32_t span = (arg2 - arg0) + 1;
                cnt = arg0 + (span != 0 ? r % span : 0) + arg1;
                wr32(c + 0x14, cnt);
            } else {
                cnt = rd32(c + 0x14);
            }
            if (cnt != 0) {
                wr32(c + 0x14, cnt - 1);
                return 0;
            }
            c[0x18] = static_cast<uint8_t>(c[0x18] - 1);
            if (c[0x18] == 0 && b1b != 0) {
                c[0x1a] = 1;
                return 1;
            }
            const int32_t r = static_cast<int32_t>(w.sim_rand());
            const int32_t span = (arg2 - arg0) + 1;
            wr32(c + 0x14, (span != 0 ? r % span : 0) + arg0);
            return 1;
        }
        case 12: {  // .c:188: +0x1b == (char)diplomacy[side * 8 + +0x1a]
            const int64_t k = static_cast<int64_t>(side) * 8 + b1a;
            if (k < 0 || k >= 64) return 0;
            return b1b == static_cast<int8_t>(w.mission.diplomacy[static_cast<size_t>(k / 8)][static_cast<size_t>(k % 8)]);
        }
        case 13: return arg2 == w.difficulty;                             // .c:191 DAT_004e8bf0
        case 14: return cond_check_units(w, gd, c);
        case 15: return cond_check_bldgs(w, gd, c);
        case 16: return cond_check_crates(w, gd, c);
        case 17: return cond_check_tiles(w, gd, c);
        case 18: {  // 0x8e7e30(x, y, x2 = width, y2 = height, arg2): spice bits (flags >> 20) & 7
            int32_t sum = 0;
            if (y2 >= 1) {
                for (int yy = y; yy != y + y2; ++yy) {
                    if (yy < w.mission.height && x2 > 0) {
                        for (int xx = x; xx != x2 + x; ++xx) {
                            if (xx < w.mission.width) {
                                const MapTile* t = tile_lin(w, xx, yy);
                                if (t) sum += static_cast<int32_t>((t->oflags >> 0x14) & 7u);
                            }
                        }
                    }
                }
            }
            return arg2 <= sum;
        }
        case 19: {  // 0x8e7ec0(x, y, w, h, +0x1a != 0, +0x1b, arg2): ground damage byte +9
            int32_t sum = 0;
            if (y2 >= 1) {
                for (int yy = y; yy != y + y2; ++yy) {
                    if (yy < w.mission.height && x2 > 0) {
                        for (int xx = x; xx != x2 + x; ++xx) {
                            if (xx >= w.mission.width) continue;
                            const MapTile* t = tile_lin(w, xx, yy);
                            if (!t) continue;
                            if ((t->oflags >> 0x1d) == static_cast<uint32_t>(b1b) || (b1a != 0) != true)
                                sum += t->tile_damage;
                        }
                    }
                }
            }
            return arg2 <= sum;
        }
        case 20: {  // 0x8e7f70(side, +0x1a, arg1 != 0, arg2), jump table 0x902458
            const bool ge = arg1 == 0;
            int32_t v;
            switch (b1a) {
                case 0: v = w.power_percent(s8); break;                   // +0x245b0 (read as % by 0x446b6c.c:109)
                case 1: v = ec.power_generated; break;                    // +0x245a8
                case 2: v = ec.power_consumed; break;                     // +0x245ac
                case 3: v = ec.power_generated - ec.power_consumed; break;
                case 4: v = ec.power_consumed - ec.power_generated; break;
                default: return 0;
            }
            return orig_8fbf30_cmp(v, arg2, ge);
        }
        case 21: {  // .c:222: +0x24544[+0x1a] (upgrade level, byte) vs arg2, >= when arg1 == 0
            const int32_t lv = (b1a >= 0 && b1a < 24) ? ec.group_upgrade_level[static_cast<size_t>(b1a)] : 0;
            return orig_8fbf30_cmp(lv, arg2, arg1 == 0);
        }
        case 22: {  // 0x8e8030(side, +0x1a, +0x1b != 0, arg1 != 0, arg2): starport stock
            const int32_t v = (b1b != 0) ? sp_icon_sum(ec, sp_stock) : sp_stock(ec, b1a);
            return orig_8fbf30_cmp(v, arg2, arg1 == 0);
        }
        case 23: {  // 0x8e80f0(side, +0x1a, arg1 != 0, arg2): starport price
            return orig_8fbf30_cmp(sp_price(ec, b1a), arg2, arg1 == 0);
        }
        case 24: {  // 0x8e8140(side, +0x1a, +0x1b != 0, arg1 != 0, arg2): starport basket
            const int32_t v = (b1b != 0) ? sp_icon_sum(ec, sp_basket) : sp_basket(ec, b1a);
            return orig_8fbf30_cmp(v, arg2, arg1 == 0);
        }
        case 25: return ec.frigate_inbound != 0;                          // .c:241 +0x262a5
        case 27:    // 0x8e6290.c:249 0x8e8200(side, +0x1a != 0, +0x1b != 0, arg0): building slot +0x2651c / +0x2651e
            return origprod::orig_8e8200_cond27(w, gd, s8, b1a != 0, b1b != 0, arg0);
        case 28:    // 0x8e6290.c:253 0x8e8280(side, +0x1a != 0, +0x1b != 0, arg1, arg0): unit slots +0x26530
            return origprod::orig_8e8280_cond28(w, gd, s8, b1a != 0, b1b != 0, arg1, arg0);
        case 29: {  // 0x8e8a00(side, +0x1b != 0, arg0): upgrade in progress +0x265f8
            const int32_t g = (ec.upgrading_group >= 0) ? ec.upgrading_group : -1;   // template group (char)
            if (g == arg0) return 1;
            return (g != -1) && (b1b != 0);
        }
        case 30: return orig_8fbf30_cmp(ec.total_harvested, arg2, arg1 == 0);   // .c:262 +0x2477c
        case 31:    // 0x8e8a50(side, +0x1a, +0x1b != 0, arg1 != 0, arg2): units built +0x24780 / +0x24788[+0x1a]
        case 32:    // 0x8e8ac0: buildings built +0x24784 / +0x24878[+0x1a]
        case 33: {  // 0x8e8b30: units lost +0x24a08 / +0x24a10[+0x1a]
            // disasm 0x8e8a73-0x8e8aa6: +0x1b == 0 -> the per-type entry [+0x1a] (no bounds check), else the total
            const auto& ts = w.type_stats;
            int32_t v;
            if (b1b != 0) {
                v = (type == 31) ? w.side_units_built[s8] : (type == 32) ? w.side_buildings_built[s8] : w.side_casualties[s8];
            } else if (type == 31) {
                v = (b1a >= 0 && b1a < 60) ? ts.units_built[s8][static_cast<size_t>(b1a)] : 0;
            } else if (type == 32) {
                v = (b1a >= 0 && b1a < 100) ? ts.bldgs_built[s8][static_cast<size_t>(b1a)] : 0;
            } else {
                v = (b1a >= 0 && b1a < 160) ? ts.units_lost[s8][static_cast<size_t>(b1a)] : 0;
            }
            return orig_8fbf30_cmp(v, arg2, arg1 == 0);
        }
        case 34: return orig_8fbf30_cmp(w.side_buildings_lost[s8], arg2, arg1 == 0);   // 0x8e8ba0 +0x24a0c
        case 35:    // 0x8e8be0(side, +0x1a, +0x1b, arg1 != 0, arg0 != 0, arg2): units killed +0x24c90 / +0x24c98[+0x1a * 8 + +0x1b]
        case 36: {  // 0x8e8c70: buildings killed +0x24c94 / table +0x25418[+0x1a * 8 + +0x1b]
            // disasm 0x8e8c0f-0x8e8c2a: arg1 == 0 -> [ +0x1a * 8 + +0x1b ] of +0x24c98 / +0x25418, else the total
            int32_t v;
            if (arg1 != 0) {
                v = (type == 35) ? w.side_enemy_units_killed[s8] : w.side_enemy_bldgs_killed[s8];   // +0x24c90 / +0x24c94
            } else {
                const int64_t k = static_cast<int64_t>(b1a) * 8 + b1b;
                if (type == 35) v = (k >= 0 && k < 480) ? w.type_stats.units_killed[s8][static_cast<size_t>(k)] : 0;
                else v = (k >= 0 && k < 800) ? w.type_stats.bldgs_killed[s8][static_cast<size_t>(k)] : 0;
            }
            return orig_8fbf30_cmp(v, arg2, arg0 == 0);   // disasm 0x8e8c40-0x8e8c5f
        }
        case 37:    // 0x8fbf80(CSide, ...): raw CSide memory compare
        case 38:    // 0x8fbf80(CAI record, ...)
        case 39:    // 0x8fbf80(0, ...): raw memory compare
            // [n/a] 0x8fbf80(base, size, offset, value, ge) compares raw CSide (37) / CAI (38) / absolute (39)
            // memory through the x87 (sizes 0..3 loaded as float). 37 / 39 need the original memory image;
            // 38 could read GameWorld::cai but its float compare is not verified; no shipped data uses 37..39.
            return 0;
        case 40: return orig_8fbf30_cmp(var(w, b1a), arg2, arg0 == 0);   // 0x8e8d00(+0x1a, arg0 != 0, arg2)
        case 41: {  // 0x8e8d40(+0x1a): value changed since the last check
            if (b1a < 0 || b1a >= kVars) return 0;
            const size_t i = static_cast<size_t>(b1a);
            const int32_t prev = w.evs.var_prev[i];
            w.evs.var_prev[i] = w.mission.mission_vars[i];
            return prev != w.mission.mission_vars[i];
        }
        default:
            return 0;                                                     // .c:243 "Unknown condition type"
    }
}

// ---------------------------------------------------------------------------------------------
// 0x8e5da0 / 0x8e7170
// ---------------------------------------------------------------------------------------------
namespace {
// 0x8e5da0 / 0x8e71a0 condition test of event i: AND (all ids true != "not") or OR (+0x2e & 4).
bool event_fires(GameWorld& w, int i) {
    const uint8_t* e = E(w, i);
    const uint8_t n = e[0x0c];
    const bool any = (e[0x2e] & 4u) != 0;
    if (!any) {                                                           // disasm 0x8e5ddd-0x8e5f93
        for (int k = 0; k < 12 && k < n; ++k)
            if (static_cast<int8_t>(w.evs.cond_result[e[0x13 + k]]) == static_cast<int>(e[0x21 + k])) return false;
        return true;
    }
    if (n == 0) return false;                                             // disasm 0x8e6007-0x8e6009
    for (int k = 0; k < 12 && k < n; ++k)                                 // disasm 0x8e600b-0x8e617x
        if (static_cast<int8_t>(w.evs.cond_result[e[0x13 + k]]) != static_cast<int>(e[0x21 + k])) return true;
    return false;
}
}  // namespace

void orig_8e5da0_run(GameWorld& w, const GameData& gd, AudioEngine* audio, int i, int end, int mode) {
    auto& s = w.evs;
    while (i < end) {                                                     // disasm 0x8e5db3 / 0x8e5ff7
        if (event_fires(w, i)) {
            orig_8e51e0_execute(w, gd, audio, i);                         // 0x8e5f9c
            if (s.exit_flag != 0) {                                       // 0x8e5fa1
                if (mode != 0) {                                          // 0x8e626d
                    if (mode == 1) --s.exit_flag;
                    return;
                }
                // "Exit event cannot be used outside of a Block" (the flag stays set)
                if (s.break_flag != 0) { /* "Break ... outside of a Loop" */ }
                if (s.continue_flag != 0) { /* "Continue ... outside of a Loop" */ }
            } else if (s.break_flag != 0) {                               // 0x8e61e0
                if (static_cast<uint32_t>(mode) > 1u) return;
                // "Break event cannot be used outside of a Loop"; then the continue check
                if (s.continue_flag != 0) { /* "Continue ..." */ }
            } else if (s.continue_flag != 0) {                            // 0x8e6245
                if (static_cast<uint32_t>(mode) > 1u) {
                    if (mode == 3) --s.continue_flag;
                    return;
                }
                // "Continue event cannot be used outside of a Loop"
            }
        }
        i = s.next[static_cast<size_t>(i) & 0x3ffu];                     // 0x8e5ff0 DAT_009b7d20[i * 2]
    }
}

// [modern guard, user decision 2026-12-03: original bugs are not carried over] A custom .MIS whose block calls
// itself without end overflows the stack of the original, and a WHILE / FOR whose condition never turns false
// hangs it (0x8f1510 only logs "Infinite loop detected" after 0x10000 rounds and goes on). Here blocks and hooks
// nest at most kMaxScriptDepth deep (a deeper call is skipped) and a loop ends after kMaxScriptLoop rounds, as
// if it had hit BREAK. Real scripts never come near either limit, so they run exactly as in the original.
// The depth counter is always 0 between ticks: transient, not saved or hashed.
namespace {
constexpr int kMaxScriptDepth = 64;
constexpr int kMaxScriptLoop = 0x10000;
int g_script_depth = 0;
struct ScriptDepthGuard {
    bool ok;
    ScriptDepthGuard() : ok(g_script_depth < kMaxScriptDepth) { if (ok) ++g_script_depth; }
    ~ScriptDepthGuard() { if (ok) --g_script_depth; }
};
}  // namespace

void orig_8e7170_run_block(GameWorld& w, const GameData& gd, AudioEngine* audio, int ev, int mode) {
    const ScriptDepthGuard depth;
    if (!depth.ok) return;
    orig_8e5da0_run(w, gd, audio, ev + 1, w.evs.next[static_cast<size_t>(ev) & 0x3ffu] - 1, mode);   // 0x8e7170.c:16
}

// ---------------------------------------------------------------------------------------------
// 0x8e71a0 hook
// ---------------------------------------------------------------------------------------------
// [safety, not original] Hooks run inside engine loops that hold UnitEntity / BuildingEntity references
// (hook 0x11 in CanUnitUseSquare during movement, 5 / 7 / 8 around the object updates, 0xd..0x10 in
// production). Every unit or building an event can add takes an index from the per-side pools
// (0x46bd40, 1000 per side), so when a hook block exists the vectors get room for all free indices (plus
// a margin for indices freed and reused inside one tick) at the start of the tick's event step, before
// any engine loop holds a reference: an add inside a hook then never reallocates. Reserving is not
// observable by the simulation.
void reserve_for_hooks(GameWorld& w) {
    bool any = false;
    for (int h = 0; h < kHooks; ++h) any = any || hook_registered(w, h);
    if (!any) return;
    size_t free_idx = 64;
    for (int sd = 0; sd < 8; ++sd)
        free_idx += w.obj_freed[static_cast<size_t>(sd)].size() + static_cast<size_t>(std::max<int>(0, w.obj_fresh_top[static_cast<size_t>(sd)] + 1));
    if (w.mission.units.capacity() < w.mission.units.size() + free_idx) w.mission.units.reserve(w.mission.units.size() + free_idx);
    if (w.mission.buildings.capacity() < w.mission.buildings.size() + free_idx) w.mission.buildings.reserve(w.mission.buildings.size() + free_idx);
    if (w.projectiles.capacity() < w.projectiles.size() + 1024) w.projectiles.reserve(w.projectiles.size() + 1024);
    if (w.explosions.capacity() < w.explosions.size() + 1024) w.explosions.reserve(w.explosions.size() + 1024);
}

int32_t orig_8e71a0_hook(GameWorld& w, const GameData& gd, AudioEngine* audio, int hook, int nargs,
                         int32_t a0, int32_t a1, int32_t a2, int32_t a3, int32_t a4) {
    if (hook < 0 || hook >= kHooks) return a0;
    int i = w.evs.hooks[static_cast<size_t>(hook)];
    if (i == -1) return a0;                                               // .c:13-16
    const ScriptDepthGuard depth;                                         // [modern guard] see orig_8e7170_run_block
    if (!depth.ok) return a0;
    const int32_t args[5] = {a0, a1, a2, a3, a4};
    for (int k = 0; k < 5 && k < nargs; ++k) orig_8e7700_var_set(w, k, args[k]);   // .c:17-53
    const int end = w.evs.next[static_cast<size_t>(i)];                   // .c:55-56
    ++i;
    auto& s = w.evs;
    while (i < end - 1) {                                                 // .c:58-61
        if (event_fires(w, i)) {
            orig_8e51e0_execute(w, gd, audio, i);                         // LAB_008e7483
            if (s.exit_flag != 0) {
                --s.exit_flag;
                return w.mission.mission_vars[0];
            }
            // break / continue outside a loop: logged only
        }
        i = s.next[static_cast<size_t>(i) & 0x3ffu];                     // LAB_008e74f0
    }
    return w.mission.mission_vars[0];
}

// ---------------------------------------------------------------------------------------------
// 0x8e3420 action dispatcher
// ---------------------------------------------------------------------------------------------
namespace {

struct P {
    int32_t v[18] = {};
    int32_t& operator[](int k) { return v[k]; }
    int32_t operator[](int k) const { return v[k]; }
};

uint8_t sb(int32_t side) { return static_cast<uint8_t>(side) & 7u; }   // CSide index of 0x4a4660

// 0x8fc080(side, flag) / 0x8fc0c0: restore the selection saved in +0x0f
void restore_unit_sel(GameWorld& w, int32_t side, bool flag) {
    if (!flag) return;
    for (auto& u : w.mission.units) {
        if (!in_unit_list(u) || (u.side & 7u) != sb(side)) continue;
        const uint8_t v = u.sel0f;
        u.sel0f = 0;
        u.selected = v != 0;
    }
}
void restore_bldg_sel(GameWorld& w, int32_t side, bool flag) {
    if (!flag) return;
    for (auto& b : w.mission.buildings) {
        if (!b.alive || (b.side & 7u) != sb(side)) continue;
        const uint8_t v = b.sel0f;
        b.sel0f = 0;
        b.selected = v != 0;
    }
}
void save_unit_sel(GameWorld& w, int32_t side) {                 // 0x8e51e0 type 0x38
    for (auto& u : w.mission.units) {
        if (!in_unit_list(u) || (u.side & 7u) != sb(side)) continue;
        u.sel0f = u.selected ? 1 : 0;
        u.selected = false;
    }
}
void save_bldg_sel(GameWorld& w, int32_t side) {                 // 0x8e51e0 type 0x42
    for (auto& b : w.mission.buildings) {
        if (!b.alive || (b.side & 7u) != sb(side)) continue;
        b.sel0f = b.selected ? 1 : 0;
        b.selected = false;
    }
}

void order(GameWorld& w, const SimOrder& o) { w.submit_ai_order(o); }   // 0x4598d0 packet -> 0x45bf00 (queue, latency 2)

// 0x8e9b30(x, y, side, n, allegiance, value, units)
void ev18_add_units(GameWorld& w, const GameData& gd, int ev, const P& p) {
    const int n = p[10];
    const char facing = static_cast<char>(static_cast<char>(p[13]) << 2);  // param_5 << 2
    for (int k = 0; k < n; ++k) {
        const int8_t t = static_cast<int8_t>(ev_byte(w, ev, 0x2f + k));
        uint8_t x = static_cast<uint8_t>(p[2]), y = static_cast<uint8_t>(p[6]);
        if (t < 0 || static_cast<size_t>(t) >= gd.units.size()) continue;
        if (gd.units[static_cast<size_t>(t)].behavior != 5) origair::orig_4a60e0_square(w, &x, &y, 0xc);
        const int ui = origair::orig_455870_add_unit(w, gd, static_cast<uint8_t>(p[11]), static_cast<uint8_t>(t), x, y, x, y, 0, 0);
        if (ui < 0) continue;
        UnitEntity& u = w.mission.units[static_cast<size_t>(ui)];
        u.facing = static_cast<uint8_t>(facing);                          // +0x54
        u.turret_facing = static_cast<uint8_t>(facing);                   // +0x55
        u.idle_turret_goal = static_cast<uint8_t>(facing);                // +0x56
        u.tag = static_cast<uint8_t>(p[15]);                              // +0x0e
    }
}

// 0x8e9fd0(x, y, side, flags = num_units, type = side2, placement = allegiance, facing = deploy,
//          tag = value, result variable = *(int *)(event + 0x30))
void ev23_add_unit(GameWorld& w, const GameData& gd, int ev, const P& p) {
    const int32_t xx = p[2], yy = p[6];
    const uint32_t side = static_cast<uint32_t>(p[11]);
    const uint32_t type = static_cast<uint32_t>(p[12]);
    const int32_t rvar = rd32(E(w, ev) + 0x30);
    MapTile* t = const_cast<MapTile*>(tile_lin(w, xx, yy));
    if (!t || type >= gd.units.size()) { orig_8e7700_var_set(w, rvar, -1); return; }
    const uint32_t f = t->oflags;
    const auto& ut = gd.units[type];
    if ((ut.behavior != 5 && (f & 8u) != 0) || (ut.is_infantry != 0 && (f & 0x3e0u) == 0x3e0u)) {   // .c:21-25
        orig_8e7700_var_set(w, rvar, -1);
        return;
    }
    const bool swap = (((f & 7u) != side) ? 1u : 0u) & ((f >> 4) & 1u);   // .c:26
    if (swap) t->oflags = (f & 0xfffffff8u) | side;                       // .c:27-29
    uint8_t lx = static_cast<uint8_t>(xx), ly = static_cast<uint8_t>(yy);
    switch (p[13]) {                                                      // .c:33-71 placement
        case 1: origbldg::orig_4979a0_walk_out(w, &lx, &ly); break;
        case 2: lx = static_cast<uint8_t>(xx - 1); ly = static_cast<uint8_t>(yy - 1); break;
        case 3: ly = static_cast<uint8_t>(yy - 1); break;
        case 4: lx = static_cast<uint8_t>(xx + 1); ly = static_cast<uint8_t>(yy - 1); break;
        case 5: lx = static_cast<uint8_t>(xx + 1); break;
        case 6: lx = static_cast<uint8_t>(xx + 1); ly = static_cast<uint8_t>(yy + 1); break;
        case 7: ly = static_cast<uint8_t>(yy + 1); break;
        case 8: lx = static_cast<uint8_t>(xx - 1); ly = static_cast<uint8_t>(yy + 1); break;
        case 9: lx = static_cast<uint8_t>(xx - 1); break;
        default: break;
    }
    // .c:72-73: ModelAddUnit(side, type, x, y, (char)tx, ty, 0, 0)
    const int ui = origair::orig_455870_add_unit(w, gd, static_cast<uint8_t>(side), static_cast<uint8_t>(type),
                                                 xx & 0xff, yy & 0xff, static_cast<int8_t>(lx), ly, 0, 0);
    int32_t idx = -1;
    if (ui >= 0) {
        UnitEntity& u = w.mission.units[static_cast<size_t>(ui)];
        idx = static_cast<int16_t>(u.obj_index);
        if (p[13] == 0) {                                                 // .c:76-81
            const uint8_t fc = static_cast<uint8_t>(static_cast<char>(p[14]) << 2);
            u.facing = fc;
            u.turret_facing = fc;
            u.idle_turret_goal = fc;
        }
        if (p[10] & 1) u.uflags |= 0x10u;                                 // .c:82-84 can cloak
        u.tag = static_cast<uint8_t>(p[15]);                              // .c:85 +0x0e
    }
    if (swap) t->oflags = (t->oflags & 0xfffffff8u) | (f & 7u);          // .c:87-89
    orig_8e7700_var_set(w, rvar, idx);                                    // .c:90
}

// ---------------------------------------------------------------------------------------------
// Roadmap 9b actions of 0x8e3420 (jump table 0x901f04). p = the 0x8e51e0 parameter block.
// ---------------------------------------------------------------------------------------------
UnitEntity* unit_of(GameWorld& w, int32_t side, int32_t idx) {     // 0x4a46b0(side, idx)
    const int ui = origair::unit_by_index(w, sb(side), static_cast<uint16_t>(idx));
    return ui >= 0 ? &w.mission.units[static_cast<size_t>(ui)] : nullptr;
}
BuildingEntity* bldg_of(GameWorld& w, int32_t side, int32_t idx) {  // 0x4a4740(side, idx)
    const int bi = bldg_by_index(w, sb(side), static_cast<uint16_t>(idx));
    return bi >= 0 ? &w.mission.buildings[static_cast<size_t>(bi)] : nullptr;
}

// 0x8fb7a0(object, size, offset, op, value): size 0 signed byte (disasm 0x8fb830-0x8fb83b), 1 short,
// 2 int (0x8fb7e2-0x8fb7ed) through the 0x8fb3f0 operators (jump tables 0x903840 / 0x9037dc, same
// cases: 0x8fbd73 = op 0x17, 0x8fbb99 = op 0x18), 3 float (x87, jump table 0x9037b8: fld dword value;
// fld dword field; op; fstp dword field, roadmap 9c: origai::x87_f32_op, the value is read as float bits);
// other sizes write nothing (0x8fb7c2 jne 0x8fb822).
template <class Get, class Set>
void orig_8fb7a0_raw_op(GameWorld& w, Get get, Set set, int32_t size, int32_t off, int32_t op, int32_t value) {
    if (size == 3) {                                                  // disasm 0x8fb7c4-0x8fb7db, 0x8fb8c0-0x8fb950
        const uint32_t r = origai::x87_f32_op(le(get, off, 4), static_cast<uint32_t>(value), op);
        for (int k = 0; k < 4; ++k) set(off + k, static_cast<uint8_t>(r >> (8 * k)));
        return;
    }
    if (size < 0 || size > 2) return;
    const int n = size == 0 ? 1 : size == 1 ? 2 : 4;
    const uint32_t raw = le(get, off, n);
    const int32_t cur = n == 1 ? sx8(raw) : n == 2 ? sx16(raw) : static_cast<int32_t>(raw);
    const uint32_t r = static_cast<uint32_t>(orig_8fb3f0_op(w, cur, value, op));
    for (int k = 0; k < n; ++k) set(off + k, static_cast<uint8_t>(r >> (8 * k)));
}
// 0x8fbef0(object, size, offset): 0 signed byte, 1 short, 2..3 int, else 0.
template <class Get>
int32_t orig_8fbef0_raw_read(Get get, uint32_t size, int32_t off) {
    if (size == 1) return sx16(le(get, off, 2));
    if (size == 0) return sx8(le(get, off, 1));
    if (size < 4) return static_cast<int32_t>(le(get, off, 4));
    return 0;
}
// 0x8fb750(value, bit, op): 1 clear, 0 set, 2 toggle, else unchanged.
uint32_t orig_8fb750_bit(uint32_t v, uint32_t bit, int32_t op) {
    const uint32_t m = 1u << (bit & 0x1f);
    if (op == 1) return ~m & v;
    if (op == 0) return m | v;
    if (op == 2) return m ^ v;
    return v;
}

// Random spread of 0x8e9dc0 / 0x8ea3d0 / 0x8ea5f0: square (2r+1) or, `circle`, the 0x6e9840 / 0x704a98
// tables of one random direction (the direction roll is drawn first, 0x8e9dc0.c:22).
void spread(GameWorld& w, bool circle, int32_t rx, int32_t ry, uint32_t* x, uint32_t* y) {
    if (!circle) {
        if (rx != 0) { const int32_t r = static_cast<int32_t>(w.sim_rand()); *x += static_cast<uint32_t>(r % (rx * 2 + 1) - rx); }
        if (ry != 0) { const int32_t r = static_cast<int32_t>(w.sim_rand()); *y += static_cast<uint32_t>(r % (ry * 2 + 1) - ry); }
        return;
    }
    const int32_t d = static_cast<int32_t>(w.sim_rand()) % 0x20;
    if (rx != 0) {
        const int32_t r = static_cast<int32_t>(w.sim_rand());
        *x += static_cast<uint32_t>(origair::orig_6e9840(static_cast<uint32_t>(d), static_cast<uint32_t>(r % rx)) / 0x800);   // (v + 0x7ff) >> 11
    }
    if (ry != 0) {
        const int32_t r = static_cast<int32_t>(w.sim_rand());
        *y += static_cast<uint32_t>(origair::orig_704a98(static_cast<uint32_t>(d), static_cast<uint32_t>(r % ry)) / 0x800);
    }
}

// 0x8e9dc0(x, y, x3, y3, sx, sy, side, weapon, circle, explosion): DamageTiles at a pixel.
void ev22_damage(GameWorld& w, const GameData& gd, AudioEngine* audio, const P& p) {
    uint32_t x = static_cast<uint32_t>(p[2] * 0x20 + p[4]), y = static_cast<uint32_t>(p[6] * 0x20 + p[8]);   // .c:6-7
    spread(w, p[13] != 0, p[5], p[9], &x, &y);                                                             // .c:8-44
    if (!(static_cast<int32_t>(x) >= 0 && static_cast<int32_t>(x) < w.mission.width * 0x20 && static_cast<int32_t>(y) >= 0 &&
          static_cast<int32_t>(y) < w.mission.height * 0x20)) return;                                     // .c:45-46
    const int weapon = p[12] & 0xff;
    w.damage_tiles_49d2e0(static_cast<int>(x), static_cast<int>(y), 0, weapon, sb(p[11]), 0, gd, audio);   // .c:47
    if (p[14] != 0) {                                                                                      // .c:48-55
        const int ex = static_cast<int>(static_cast<uint8_t>(wp_f(gd, weapon, 0x11)));
        if (ex != 0xff) w.spawn_explosion(ex, sb(p[11]), static_cast<int32_t>(x & 0xffffu) << 16, static_cast<int32_t>(y & 0xffffu) << 16, gd, audio);
    }
}

int bullet_456a30(GameWorld& w, const GameData& gd, uint8_t side, int weapon, uint16_t delay, uint16_t sx, uint16_t sy,
                  uint16_t tx, uint16_t ty, int target_id, bool target_air);   // roadmap 9c, below
void concrete_456210(GameWorld& w, uint8_t side, int x, int y, uint32_t mask);

// 0x8ea250(x, y, side, flags = num_units, type = side2, mode = allegiance, facing = deploy, tag = value,
// result variable *(+0x30)): place a building (0x4563b0 params 5..7 and concrete from the mode tables).
void ev24_place_building(GameWorld& w, const GameData& gd, AudioEngine* audio, int ev, const P& p) {
    // mode 1..5 tables (binary 0x902add + m concrete, 0x902ae7 + m param 5, 0x902ae2 + m params 6 / 7)
    static const uint8_t kConc[6] = {0, 1, 0, 0, 1, 0}, kP5[6] = {0, 0, 1, 0, 0, 1}, kP67[6] = {0, 0, 0, 1, 1, 1};
    const int m = (static_cast<uint32_t>(p[13] - 1) < 5u) ? p[13] : 0;
    const uint8_t side = sb(p[11]);
    const int type = static_cast<int8_t>(p[12]);
    const int32_t rvar = rd32(E(w, ev) + 0x30);
    if (kConc[m] != 0 && type >= 0 && static_cast<size_t>(type) < gd.buildings.size()) {
        // 0x456210(side, MyVersionOfBuilding(concrete group DAT_006d60e5, 0), x, y, 0, template +0x50)
        concrete_456210(w, side, p[2] & 0xff, p[6] & 0xff, static_cast<uint32_t>(bt_i(gd, static_cast<uint32_t>(type), 0x50)));
    }
    int32_t idx = -1;
    // 0x8ea2b6: 0x4563b0(side, type, x, y, p5, p6, p7) - the building alone (no 0x457810 order-handler work)
    const int bi = type >= 0 ? w.add_building_4563b0(side, type, p[2] & 0xff, p[6] & 0xff, kP5[m] != 0, kP67[m] != 0,
                                                     kP67[m] != 0, gd) : -1;
    if (bi >= 0) {
        BuildingEntity& b = w.mission.buildings[static_cast<size_t>(bi)];
        idx = sx16(b.obj_index);
        if (bt_b(gd, b.type, 0x5c) == 0x10) b.turret_facing = static_cast<uint8_t>(p[14] << 2);   // disasm 0x8ea3c0-0x8ea3c7
        if ((p[10] & 1) != 0) origbldg::orig_44b1f0_set_primary(w, gd, side, b.id);                // 0x8ea3af
        b.tag = static_cast<uint8_t>(p[15]);                                                        // 0x8ea2ef +0x0e
    }
    orig_8e7700_var_set(w, rvar, idx);                                                              // 0x8ea302
}

// 0x8ea3d0(x, y, x2, y2, x3, y3, sx, sy, side, weapon, circle, sound, tag, var): ModelAddBullet.
void ev25_bullet(GameWorld& w, const GameData& gd, AudioEngine* audio, int ev, const P& p) {
    uint32_t tx = static_cast<uint32_t>(p[3] * 0x20 + p[4]), ty = static_cast<uint32_t>(p[7] * 0x20 + p[8]);
    spread(w, p[13] != 0, p[5], p[9], &tx, &ty);
    const int32_t sx = p[2] * 0x20 + 0x10, sy = p[6] * 0x20 + 0x10;
    // .c:55-56 0x456a30(side, weapon, 0, -1, sx, sy, tx & 0xffff, ty & 0xffff, -1, -1): the bullet only (roadmap 9c:
    // no shot scatter / muzzle of fire_weapon); its object index is its position in GameWorld::projectiles.
    const int32_t idx = bullet_456a30(w, gd, sb(p[11]), p[12] & 0xff, 0, static_cast<uint16_t>(sx), static_cast<uint16_t>(sy),
                                      static_cast<uint16_t>(tx), static_cast<uint16_t>(ty), 0, false);
    if (p[14] != 0) w.play_weapon_sfx(p[12] & 0xff, sx, sy, gd, audio);                            // .c:63-66 0x46f540 [presentation]
    orig_8e7700_var_set(w, rd32(E(w, ev) + 0x30), idx);                                             // .c:39
    if (idx != -1) w.projectiles[static_cast<size_t>(idx)].ev_tag = static_cast<uint8_t>(p[15]);  // .c:40-42 +0x60
}

// 0x8ea5f0(x, y, x3, y3, sx, sy, side, type, circle, sound, tag, var): ModelAddExplosion.
void ev26_explosion(GameWorld& w, const GameData& gd, AudioEngine* audio, int ev, const P& p) {
    uint32_t x = static_cast<uint32_t>(p[2] * 0x20 + p[4]), y = static_cast<uint32_t>(p[6] * 0x20 + p[8]);
    spread(w, p[13] != 0, p[5], p[9], &x, &y);
    const size_t n0 = w.explosions.size();
    w.spawn_explosion(p[12] & 0xff, sb(p[11]), static_cast<int32_t>(x & 0xffffu) << 16, static_cast<int32_t>(y & 0xffffu) << 16, gd, audio);   // .c:37
    const int32_t idx = w.explosions.size() > n0 ? static_cast<int32_t>(w.explosions.size() - 1) : -1;   // [bridge] list position
    orig_8e7700_var_set(w, rd32(E(w, ev) + 0x30), idx);
    if (idx != -1) w.explosions[static_cast<size_t>(idx)].ev_tag = static_cast<uint8_t>(p[15]);     // .c:39-41 +0x3a
}

// 0x8ea800(x, y, type = side, image = num_units, data = side2, respawns = allegiance, timer = value): a crate.
void ev27_crate(GameWorld& w, const P& p) {
    MapTile* t = tile_at(w, p[2], p[6]);
    if (!t || (t->oflags & 0x1000u) != 0) return;                                                    // .c:4
    // 0x44e790: the first free one of the 0x1e slots. [bridge] slot k = crate list entry k.
    int k = -1;
    for (size_t i = 0; i < w.crates.size() && i < 0x1e; ++i) if (!w.crates[i].alive) { k = static_cast<int>(i); break; }
    if (k < 0) {
        if (w.crates.size() >= 0x1e) return;                                                         // -1: all slots active
        w.crates.push_back(CrateItem{});
        k = static_cast<int>(w.crates.size() - 1);
    }
    CrateItem& c = w.crates[static_cast<size_t>(k)];
    c.tile_x = p[2] & 0xff;                                                                          // .c:9-10
    c.tile_y = p[6] & 0xff;
    c.alive = true;                                                                                  // +3 = 1
    c.kind = crate_kind_of_type(static_cast<uint8_t>(p[11]));                                        // +2 (type -> our kind)
    c.image = static_cast<uint8_t>(p[10]);                                                           // +4
    c.timer = p[15] != 0 ? p[15] : 0x7fffffff;                                                       // .c:15-19 +8
    c.b5 = static_cast<uint8_t>(p[13]);                                                              // +5
    c.ext_data = static_cast<uint8_t>(p[12]);                                                        // +6
    origmap::orig_44e8e0_timed_add(t->oflags);                                                       // .c:20-21
}

// The tile change of 0x8eb700.c:34-260 (mode other than 1 / 2) for one square, shared by 0x8ebef0.c:44-256
// (event 33) and 0x8edbd0.c:35-195 (event 0x4a): new TILEATR, occupants that the new tile does not allow are
// killed, concrete / spice dropped, backup graphic = nt, ground damage +9 = 0.
void change_tile_full(GameWorld& w, const GameData& gd, AudioEngine* audio, MapTile* t, int x, int y, uint16_t nt) {
    const auto& atr = w.mission.tile_attrs;
    auto atr_of = [&](uint32_t ti) -> uint32_t { return ti < atr.size() ? atr[ti] : 0u; };   // DAT_00786ff8
    const uint32_t a = atr_of(nt);                                                           // .c:34-56
    const uint16_t old_backup = t->orig_tile_index;
    uint8_t keep_all = 1;                                                                    // local_63
    const uint8_t no_veh = ((a >> 13) & 1u) ^ 1u, no_bld = ((a >> 15) & 1u) ^ 1u;
    const uint8_t b3 = (a >> 3) & 1u, b4 = (a >> 4) & 1u;
    const uint8_t occ = ((a & 0x3e0u) != 0 ? 1 : 0) | b3;
    uint8_t kill_b = no_bld | b4; if (kill_b == 0) kill_b = occ;                             // bVar11
    uint8_t inf_rule = (((a >> 14) & 1u) ^ 1u) | b4; if (inf_rule == 0) inf_rule = occ;      // bVar12
    uint8_t veh_rule = b4 | no_veh;                                                          // bVar7
    if (veh_rule == 0) { veh_rule = b3; keep_all = occ; }
    bool kept = false;
    uint32_t kept_side = 0;
    if ((t->oflags & 0x10u) != 0) {                                                          // .c:60-74
        const int bi = originput::orig_4a5640_building_at(w, gd, x, y);
        if (bi >= 0) {
            BuildingEntity& b = w.mission.buildings[static_cast<size_t>(bi)];
            kept_side = b.side & 7u;
            if (kill_b == 0 || b.bst == 0x11 || (bt_b(gd, b.type, 0x5a) & 0x40u) != 0) kept = true;
            else origbldg::orig_49ca10_kill_building(w, gd, audio, bi, false);
        }
    }
    if ((t->oflags & 1000u) != 0) {                                                          // .c:75-191
        uint8_t s = 0xff;
        if (origmove::orig_4a5270_unit_on_tile(w, gd, static_cast<uint32_t>(x) << 5, static_cast<uint32_t>(y) << 5, &s) >= 0) {
            kept_side = s;
            uint8_t any = 0;
            for (int i = origmove::orig_4a54a0_next_unit_on_tile(w, gd, static_cast<uint8_t>(x), static_cast<uint8_t>(y), s, -1); i >= 0;
                 i = origmove::orig_4a54a0_next_unit_on_tile(w, gd, static_cast<uint8_t>(x), static_cast<uint8_t>(y), s, i)) {
                UnitEntity& u = w.mission.units[static_cast<size_t>(i)];
                const bool inf = ut_b(gd, u.type, 0x11) != 0, crush = ut_b(gd, u.type, 0x35) != 0;
                bool keep;
                if (veh_rule == 0) {
                    if (keep_all == 0) keep = (inf_rule == 0) ? true : !inf;
                    else keep = (inf_rule == 0) ? !(!crush && !inf) : (!inf && crush);
                } else if (keep_all == 0) {
                    keep = (inf_rule == 0) ? !(!inf && crush) : (!inf && !crush);
                } else {
                    keep = (inf_rule == 0) ? inf : false;
                }
                if (keep) any = 1;
                else w.kill_unit(u, u.side, -1, false, gd, audio);                           // 0x49cde0(side, idx)
            }
            kept = kept || any != 0;
        }
    }
    uint32_t f = t->oflags;
    if (no_bld != 0 && (f & 0x800u) != 0) {                                                  // .c:239-243 concrete goes
        f &= 0xfffff7ffu;
        t->tile_index = t->orig_tile_index;
        t->oflags = f;
        t->has_concrete = false;
    }
    if ((a & 0x10000u) == 0 && (f & 0x700000u) != 0) {                                       // .c:245-252
        f &= 0xff8fffffu;
        t->tile_index = nt;
        t->spice_level = 0;
    } else if (t->orig_tile_index == t->tile_index) {
        t->tile_index = nt;
    }
    t->orig_tile_index = nt;                                                                 // .c:253
    f = (~atr_of(old_backup) & f) | a;                                                       // .c:254-255
    t->flags = (~atr_of(old_backup) & t->flags) | a;                                         // [bridge] our mirror
    if (kept) f = (f & 0xfffffff8u) | kept_side;                                             // .c:256-258
    t->oflags = f;
    t->tile_damage = 0;                                                                      // .c:259 +9
    // .c:260 0x8e1c70 radar pixel [presentation]
}

// 0x8eb700(x, y, w, h, mode = allegiance, tiles +0x30): CHANGE TILES (<= 12 u16 tile indices, 0xffff = skip).
void ev32_change_tiles(GameWorld& w, const GameData& gd, AudioEngine* audio, int ev, const P& p) {
    const int x0 = p[2], y0 = p[6], ww = p[3], hh = p[7], mode = p[13];
    // .c:10-13 more than 12 tiles: logged; the list then reads the next event record (contiguous array)
    for (int r = 0; r < hh; ++r) {
        for (int c = 0; c < ww; ++c) {
            const int k = r * ww + c;
            const uint16_t nt = static_cast<uint16_t>(ev_byte(w, ev, 0x30 + 2 * k) | (ev_byte(w, ev, 0x31 + 2 * k) << 8));
            if (nt == 0xffffu) continue;                                                             // .c:24-26
            const int x = x0 + c, y = y0 + r;
            MapTile* t = tile_at(w, x, y);
            if (!t) continue;
            if (mode == 1) { t->tile_index = nt; continue; }                                         // .c:217 graphic only
            if (mode == 2) { t->tile_index = t->orig_tile_index; continue; }                         // .c:30-33 backup graphic
            change_tile_full(w, gd, audio, t, x, y, nt);
        }
    }
    // .c:277-294: 0x44ec50 on (x - 1, y - 1)..(x + w + 1, y + h + 1), 0 below 2, clipped (radar redraw: presentation)
    w.mission.smooth_spice(x0 < 2 ? 0 : x0 - 1, y0 < 2 ? 0 : y0 - 1, std::min<int>(x0 + ww + 1, w.mission.width),
                           std::min<int>(y0 + hh + 1, w.mission.height));
}

// 0x8ec670(x, y, side, type = side2): a destroyed building (placed and killed at once).
void ev34_dead_building(GameWorld& w, const GameData& gd, AudioEngine* audio, const P& p) {
    const int16_t shake = w.screen_shake_ticks;                                                       // .c:3 DAT_005178d8
    const uint8_t side = sb(p[11]);
    const int type = static_cast<int8_t>(p[12]);
    const int bi = type < 0 ? -1 : w.add_building_4563b0(side, type, p[2] & 0xff, p[6] & 0xff, false, true, true, gd);
    if (bi < 0) return;                                                                             // .c:4-6 (0, 1, 1)
    const int id = w.mission.buildings[static_cast<size_t>(bi)].id;
    origbldg::orig_49ca10_kill_building(w, gd, audio, bi, false);                                    // .c:7
    if (w.side_buildings_built[side] > 0) --w.side_buildings_built[side];                           // .c:8-11 +0x24784 / +0x24878
    if (type < 100) --w.type_stats.bldgs_built[side][static_cast<size_t>(type)];
    w.screen_shake_ticks = shake;                                                                    // .c:12
    if (BuildingEntity* b = w.find_building(id)) b->death3b = 1;                                    // .c:13 +0x3b
}

// 0x8ecd00(side, group = side2, op = allegiance, value): upgrade level CSide +0x24544[group].
void ev41_upgrade_level(GameWorld& w, const GameData& gd, const P& p) {
    const uint8_t s = sb(p[11]);
    const int g = p[12];
    if (g < 0 || g >= 24) return;                                                                   // [bridge] outside our 24 groups
    auto& ec = w.economy[s];
    const int32_t old = ec.group_upgrade_level[static_cast<size_t>(g)];
    const int32_t r = orig_8fb3f0_op(w, old, p[15], p[13]);                                         // .c:5
    if (r < 1) {
        ec.group_upgrade_level[static_cast<size_t>(g)] = 0;                                         // .c:6-9
    } else {
        const int32_t r2 = orig_8fb3f0_op(w, old, p[15], p[13]);                                    // .c:11 (ops 19..24 draw twice)
        ec.group_upgrade_level[static_cast<size_t>(g)] = static_cast<uint8_t>(r2);
        if (old < r2 && ec.upgrading_group == g) {                                                  // .c:14-20 +0x265f8 == 0x46c450(group)
            ec.upgrade_paused = true;                                                               // +0x26608 = 1
            order(w, origorders::pack_param(s, static_cast<uint8_t>(OrderType::UpgradeCancel),
                                            origprod::orig_46c450_my_building(w, gd, s, g)));      // 0x45a3a0
        }
    }
    for (auto& b : w.mission.buildings)                                                             // [bridge] our per-building mirror
        if (b.alive && (b.side & 7u) == s && b.type < gd.buildings.size() && gd.buildings[b.type].building_group == g)
            b.upgrade_level = ec.group_upgrade_level[static_cast<size_t>(g)];
    w.validate_side_queues_and_prereqs(s, gd);                                                      // 0x46be50 [bridge]
    if (s == w.player_side()) w.refresh_viewer_sidebar_lists(gd);
}

// =============================================================================================
// Roadmap 9c: remaining event actions (29, 33, 35, 0x39, 0x47, 0x4a, 0x65, 28 with a mask, the float /
// game-value variable reads 0x7a..0xc3). Evidence is cited per line as in the rest of the file.
// =============================================================================================

// 0x456a30(side, weapon, delay, 0xffff, sx, sy, tx, ty, target index, target side) for the event paths:
// GameWorld::spawn_bullet plus the early returns of 0x456a30.c:23-26 (type > 0x3f) and .c:64-66 (zero
// distance without +0x08 & 0x100). No scatter and no sound (those belong to the callers' own code).
// Returns the bullet's list position ([bridge] stands for the +0x8c object index), -1 = none.
int bullet_456a30(GameWorld& w, const GameData& gd, uint8_t side, int weapon, uint16_t delay, uint16_t sx, uint16_t sy,
                  uint16_t tx, uint16_t ty, int target_id, bool target_air) {
    if (weapon < 0 || weapon > 0x3f || static_cast<size_t>(weapon) >= gd.weapons.size()) return -1;
    if (sx == tx && sy == ty && (gd.weapons[static_cast<size_t>(weapon)].flags & 0x100u) == 0) return -1;
    const size_t n0 = w.projectiles.size();
    w.spawn_bullet(side, weapon, static_cast<int32_t>(static_cast<uint32_t>(sx) << 16), static_cast<int32_t>(static_cast<uint32_t>(sy) << 16),
                   static_cast<int32_t>(static_cast<uint32_t>(tx) << 16), static_cast<int32_t>(static_cast<uint32_t>(ty) << 16),
                   target_id, target_air, gd, delay, 0x60000, 0);
    return w.projectiles.size() > n0 ? static_cast<int>(w.projectiles.size() - 1) : -1;
}

// 0x49d170(building, x, y, &bx, &by): the square of the building's mask (template +0x54, 4 x 4 from the
// origin +0 >> 21, (+4 >> 16) - template +0x86 >> 5) closest to (x, y) in Manhattan distance (strict <).
bool orig_49d170_closest(const GameData& gd, const BuildingEntity& b, int x, int y, int* bx, int* by) {
    const uint32_t mask = static_cast<uint32_t>(bt_i(gd, b.type, 0x54));
    const int ox = (b.x_fp >> 16) / 32;
    const int oy = ((b.y_fp >> 16) - static_cast<int>(bt_b(gd, b.type, 0x86))) / 32;
    int best = 0x800;
    bool found = false;
    uint32_t bit = 1;
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c, bit <<= 1) {
            if ((mask & bit) == 0) continue;
            const int d = std::abs(oy + r - y) + std::abs(ox + c - x);
            if (d < best) { best = d; *bx = ox + c; *by = oy + r; found = true; }
        }
    }
    return found;   // not found: logged "ClosestBuildingTile didn't find a tile" (.c:47-49)
}

// 0x456210(side, type, x, y, 0, mask): concrete on the bits of the 4 x 4 mask (bit r * 4 + c) inside the map;
// a square that takes it gets +9 = 0, a sim_rand() % 3 graphic (0x28b / 0x29f / 0x2b3) and the side bits.
// (.c:24-30 0x44e330 for the local side is presentation.)
void concrete_456210(GameWorld& w, uint8_t side, int x, int y, uint32_t mask) {
    uint32_t bit = 1;
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c, bit <<= 1) {
            if (c + x >= w.mission.width || r + y >= w.mission.height || (mask & bit) == 0) continue;   // .c:21-23
            MapTile* t = tile_at(w, x + c, y + r);
            if (!t || !origmap::orig_456210_concrete_tile(t->oflags, side)) continue;               // .c:43, :60-62
            t->tile_damage = 0;                                                                      // .c:44 +9
            t->tile_index = static_cast<uint16_t>(0x28b + (w.sim_rand() % 3u) * 0x14);              // .c:45-58
            t->has_concrete = true;                                                                  // [bridge] mirrors
            t->flags = (t->flags & 0xfff1ffffu) | 0x800u | (static_cast<uint32_t>(side) << 17);
        }
    }
}

// The spice level bits 0x14..0x16 of the tile word and our mirror.
void set_spice(MapTile* t, uint32_t lvl) {
    t->oflags = (lvl << 0x14) | (t->oflags & 0xff8fffffu);
    t->spice_level = static_cast<uint8_t>(lvl);
}

// 0x44ef10(x, y, r): r * r * 2 tries of a random square (direction rand & 0x1f, distance rand % r through the
// 0x6e9840 / 0x704a98 tables); a sand square without concrete / building (0x8d5ca0: & 0x10810 == 0x10000)
// gets a spice blob bullet (weapon DAT_006d610a) of the next side with +0x24250 set (round robin starting
// after side 0, disasm 0x44f033-0x44f060), lobbed from the centre with delay rand & 0xf (disasm
// 0x44ef61-0x44f0c7). The S_SPICEMOUND sound (0x44f0e1) is presentation.
void orig_44ef10_bloom(GameWorld& w, const GameData& gd, uint32_t x, uint32_t y, uint32_t r) {
    x &= 0xffu; y &= 0xffu; r &= 0xffu;
    uint32_t n = r * r * 2;                                                       // disasm 0x44ef23-0x44ef2e
    if (n == 0) return;
    uint32_t side = 0;                                                            // 0x44ef1e: low byte of the r slot = 0
    const int wpn = static_cast<int8_t>(gd.special_indices.raw[0x32]);            // DAT_006d610a
    do {
        const uint32_t a = w.sim_rand() & 0x1fu;                                  // 0x8bb
        const uint32_t dly = w.sim_rand() & 0xfu;                                 // 0x8bc
        const uint32_t c = static_cast<uint8_t>(w.sim_rand() % r);               // 0x8bd: div edi, dl
        const int tx = origair::orig_6e9840(a, c) / 0x800 + static_cast<int>(x);   // (v + (v >> 31 & 0x7ff)) >> 11
        const int ty = origair::orig_704a98(a, c) / 0x800 + static_cast<int>(y);
        if (tx > 0 && tx < w.mission.width && ty > 0 && ty < w.mission.height) {   // disasm 0x44efee-0x44f010
            const MapTile* t = tile_at(w, tx, ty);
            if (t && (t->oflags & 0x10810u) == 0x10000u) {                        // 0x8d5ca0
                int k = 0;                                                        // [bridge] the original loops forever
                do { side = (side + 1u) & 7u; ++k; } while (w.side_present[side] == 0 && k < 8);   // +0x24250 [bridge]
                if (k <= 8 && w.side_present[side] != 0) {
                    const uint32_t ry = w.sim_rand();                             // 0x8d5: target y
                    const uint32_t rx = w.sim_rand();                             // 0x8d4: target x
                    bullet_456a30(w, gd, static_cast<uint8_t>(side), wpn, static_cast<uint16_t>(dly),
                                  static_cast<uint16_t>(x * 32 + 16), static_cast<uint16_t>(y * 32 + 16),
                                  static_cast<uint16_t>((rx & 0x1fu) + static_cast<uint32_t>(tx) * 32),
                                  static_cast<uint16_t>((ry & 0x1fu) + static_cast<uint32_t>(ty) * 32), 0, false);
                }
            }
        }
    } while (--n != 0);
}

// 0x8eaa40(x, y, r, shape, random): shape 0 -> 0x44ef10; 1 square, 2 / 3 circle (CIRCLES.BIN DAT_00547ff0[r],
// r <= 7) of thin spice (+2 up to 2; shape 3 up to 4, then squares without 8 spice neighbours go back to 2);
// `random` skips 40 % of the squares other than the centre (sim_rand % 100 < 40, .c:63-67). Shape 3 sets
// the screen shake DAT_005178d8 = 10 (.c:186). The sound, radar pixels and the 0x44ec50 graphics are
// presentation; the displayed tiles +0 come from 0x44ec50 (MissionState::smooth_spice).
void orig_8eaa40_spice(GameWorld& w, const GameData& gd, int32_t x, int32_t y, int32_t r, int32_t shape, bool rnd) {
    if (shape == 0) { orig_44ef10_bloom(w, gd, static_cast<uint32_t>(x), static_cast<uint32_t>(y), static_cast<uint32_t>(r)); return; }
    const std::vector<uint8_t>* mask = nullptr;
    if (static_cast<uint32_t>(shape - 2) < 2u) {                                  // .c:45-52
        if (r >= 8) r = 7;
        if (r >= 0) mask = &gd.shroud_circles[static_cast<size_t>(r)];
    }
    const int W = w.mission.width, H = w.mission.height;
    const int n = r * 2, span = n + 1;
    // .c:201-219 (LAB_008eab64): 0x44ec50 on (x - r - 1, y - r - 1)..(x + r + 2, y + r + 2), 0 below 2, clipped
    auto smooth = [&]() {
        const int sx0 = (x - r < 2) ? 0 : x - r - 1, sy0 = (y - r < 2) ? 0 : y - r - 1;
        w.mission.smooth_spice(sx0, sy0, std::min(x + 2 + r, W), std::min(y + 2 + r, H));
    };
    auto masked = [&](int dy, int dx) {
        if (!mask) return false;
        const size_t i = static_cast<size_t>(dy * span + dx);
        return i < mask->size() && (*mask)[i] != 0;
    };
    if (n < 0) {
        if (shape != 3) { smooth(); return; }                                    // .c:53-55
    } else {
        for (int dy = 0; dy <= n; ++dy) {                                         // .c:56-91
            const int ty = y - r + dy;
            if (ty < 0 || ty >= H) continue;
            for (int dx = 0; dx <= n; ++dx) {
                const int tx = x - r + dx;
                if (tx < 0 || tx >= W || masked(dy, dx)) continue;
                MapTile* t = tile_at(w, tx, ty);
                if (!t || (t->oflags & 0x10810u) != 0x10000u) continue;
                if (rnd && (x != tx || y != ty)) {
                    const int32_t rr = static_cast<int32_t>(w.sim_rand());
                    if (rr % 100 < 0x28) continue;
                }
                const uint32_t lvl = (t->oflags >> 0x14) & 7u, cap = shape == 3 ? 4u : 2u;   // .c:69-75
                uint32_t nl = lvl;
                if (lvl < cap) { nl = lvl + 2; if (cap <= nl) nl = cap; }
                set_spice(t, nl);
            }
        }
        if (shape != 3) { smooth(); return; }                                    // .c:92
        auto has = [&](int xx, int yy) {                                          // clamped neighbour (.c:110-180)
            xx = std::clamp(xx, 0, W - 1); yy = std::clamp(yy, 0, H - 1);
            const MapTile* q = tile_at(w, xx, yy);
            return q && (q->oflags & 0x700000u) != 0;
        };
        for (int dy = 0; dy <= n; ++dy) {                                         // .c:93-185
            const int ty = y - r + dy;
            if (ty < 0 || ty >= H) continue;
            for (int dx = 0; dx <= n; ++dx) {
                const int tx = x - r + dx;
                if (tx < 0 || tx >= W || masked(dy, dx)) continue;
                MapTile* t = tile_at(w, tx, ty);
                if (!t || (t->oflags & 0x10810u) != 0x10000u || ((t->oflags >> 0x14) & 7u) <= 2u) continue;
                const bool all = has(tx - 1, ty - 1) && has(tx, ty - 1) && has(tx + 1, ty - 1) && has(tx - 1, ty) &&
                                 has(tx + 1, ty) && has(tx - 1, ty + 1) && has(tx, ty + 1) && has(tx + 1, ty + 1);
                if (!all) set_spice(t, 2);                                        // .c:183 | 0x200000
            }
        }
    }
    w.screen_shake_ticks = 10;                                                    // .c:186 DAT_005178d8
    smooth();                                                                     // .c:189-219 0x44ec50
}

// 0x8ebef0(n = num_units, mode = allegiance, pairs +0x30): TRANSFORM TILES over the whole map: a square whose
// graphic +0 equals pair[k].old (u16 pairs, at most 6, more is logged) takes pair[k].new (0xffff = skip):
// mode 1 graphic only, mode 2 backup graphic, else the full 0x8eb700 change (.c:44-256).
void ev33_transform_tiles(GameWorld& w, const GameData& gd, AudioEngine* audio, int ev, const P& p) {
    const int n = p[10], mode = p[13];
    auto half = [&](int k, int h) -> uint16_t {
        const int o = 0x30 + k * 4 + h * 2;
        return static_cast<uint16_t>(ev_byte(w, ev, o) | (ev_byte(w, ev, o + 1) << 8));
    };
    if (n <= 0) return;
    for (int y = 0; y < w.mission.height; ++y) {
        for (int x = 0; x < w.mission.width; ++x) {
            MapTile* t = tile_at(w, x, y);
            if (!t) continue;
            int k = 0;
            while (k < n && half(k, 0) != t->tile_index) ++k;                     // .c:47-58
            if (k == n) continue;
            const uint16_t nt = half(k, 1);
            if (nt == 0xffffu) continue;                                          // .c:60
            if (mode == 1) t->tile_index = nt;                                    // .c:62-64
            else if (mode == 2) t->tile_index = t->orig_tile_index;               // .c:264
            else change_tile_full(w, gd, audio, t, x, y, nt);
        }
    }
}

// 0x8ec720(x, y, x3, y3, side, weapon, target side = side2, index var = allegiance, sound = deploy, tag =
// value, result var *(+0x30)): a bullet from (x * 32 + x3, y * 32 + y3) at the object (side2, var): a unit
// (+0x90 == 1) at its pixel and as the homing target, a building (2) at the square 0x49d170 picks, else (0, 0).
void ev35_bullet_at(GameWorld& w, const GameData& gd, AudioEngine* audio, int ev, const P& p) {
    const uint32_t sx = static_cast<uint32_t>(p[2] * 0x20 + p[3]), sy = static_cast<uint32_t>(p[6] * 0x20 + p[7]);
    const int32_t idx = var(w, p[13]);                                            // .c:18
    const Obj o = obj_at(w, sx8(static_cast<uint32_t>(p[12])), idx);
    uint32_t tx = 0, ty = 0;
    int tid = 0;
    bool air = false;
    if (o.kind == 1) {                                                            // .c:22-29 +0x36 / +0x3a
        const UnitEntity& u = w.mission.units[static_cast<size_t>(o.i)];
        tx = static_cast<uint16_t>(u.x_fp >> 16); ty = static_cast<uint16_t>(u.y_fp >> 16);
        tid = u.id; air = (u.uflags & 0x40u) != 0;
    } else if (o.kind == 2) {                                                     // .c:30-44
        int bx = 0, by = 0;
        orig_49d170_closest(gd, w.mission.buildings[static_cast<size_t>(o.i)], static_cast<int32_t>(sx) / 32,
                            static_cast<int32_t>(sy) / 32, &bx, &by);
        tx = static_cast<uint32_t>(bx * 0x20 + 0x10) & 0xffffu; ty = static_cast<uint32_t>(by * 0x20 + 0x10) & 0xffffu;
    }
    const int bi = bullet_456a30(w, gd, sb(p[11]), p[10] & 0xff, 0, static_cast<uint16_t>(sx), static_cast<uint16_t>(sy),
                                 static_cast<uint16_t>(tx), static_cast<uint16_t>(ty), tid, air);   // .c:52-53
    orig_8e7700_var_set(w, rd32(E(w, ev) + 0x30), bi);                                               // .c:55
    if (bi != -1) w.projectiles[static_cast<size_t>(bi)].ev_tag = static_cast<uint8_t>(p[15]);       // .c:56-59 +0x60
    if (p[14] != 0) w.play_weapon_sfx(p[10] & 0xff, static_cast<int32_t>(sx), static_cast<int32_t>(sy), gd, audio);   // .c:60-70 [presentation]
}

// 0x8ed2f0(side, x, y, keep destination = deploy, object): send the unit by carryall: no slot (0x46cca0) or
// already waiting (state 0x12) -> nothing; else the destination (x, y) (unless `keep`), a step in progress is
// cut back to blockFrom (.c:41-53), then 0x46cd00(unit, index, slot, 100, state) and SetState(0x12).
void ev39_carryall_to(GameWorld& w, const GameData& gd, const P& p) {
    const int ui = origair::unit_by_index(w, sb(p[11]), static_cast<uint16_t>(p[17]));   // 0x4a46b0
    if (ui < 0) return;                                                           // [bridge] no unit at the index
    UnitEntity& u = w.mission.units[static_cast<size_t>(ui)];
    if (u.st == OrigState::WaitCarryall) return;                                  // .c:15-17
    // 0x46cca0: the first free queue slot when the side has a free carryall (+0x245c0), else 0xff
    auto free_slot = [&]() -> int {
        const auto& ec = w.economy[u.side & 7u];
        if (ec.carryalls_free == 0) return -1;
        for (int k = 0; k < ec.carryall_slots; ++k)
            if (ec.carryall_queue[static_cast<size_t>(k)].status == 0) return k;
        return -1;
    };
    int slot;
    if (p[14] == 0) {
        if (u.bf_x == static_cast<uint8_t>(p[2]) && u.bf_y == static_cast<uint8_t>(p[6])) return;   // .c:19-21
        slot = free_slot();
        if (slot == -1) return;
        u.dest_x = static_cast<uint8_t>(p[2]);                                    // .c:26-29 +0x48 / +0x49
        u.dest_y = static_cast<uint8_t>(p[6]);
    } else {
        if (u.dest_x == u.bf_x && u.dest_y == u.bf_y) return;                     // .c:32-34 (short compare)
        slot = free_slot();
        if (slot == -1) return;
    }
    if ((u.uflags & 0x10000000u) != 0) {                                          // .c:41-53
        // the blockTo square loses the unit's mark ([bridge] orig_sync_objects derives the marks)
        u.uflags &= 0xefffffffu;
        u.move_half_steps = 0;                                                    // +0x4e
        u.move_steps = 0;                                                         // +0x4f
        u.bt_x = u.bf_x;
        u.bt_y = u.bf_y;
        u.x_fp = static_cast<int32_t>(static_cast<uint32_t>(u.bf_x) * 0x200000u + 0x100000u);   // +0x34
        u.y_fp = static_cast<int32_t>(static_cast<uint32_t>(u.bf_y) * 0x200000u + 0x100000u);   // +0x38
        origmove::orig_sync_legacy_fields(u);
        origmap::orig_sync_objects(w, gd);
    }
    UnitEntity& v = w.mission.units[static_cast<size_t>(ui)];
    if (origair::orig_46cd00_add_to_queue(w, v, slot, 100, v.st)) w.set_unit_state(v, OrigState::WaitCarryall, gd);   // .c:55-59
}

// Raw bytes of the template tables read by events 0x98 / 0x99 (contiguous arrays: an offset past the record
// reads the next one). Fields come from our templates (rules.ini may have changed them), the rest from the file.
uint8_t weapon_byte(const GameData& gd, int64_t abs) {
    if (abs < 0) return 0;
    const size_t t = static_cast<size_t>(abs / 0x1c);
    const int off = static_cast<int>(abs % 0x1c);
    if (t >= gd.weapons.size()) return 0;
    const auto& wt = gd.weapons[t];
    auto b4 = [&](uint32_t v) { return static_cast<uint8_t>(v >> (8 * (off & 3))); };
    switch (off & ~3) {
        case 0x00: return b4(static_cast<uint32_t>(wt.speed_fp));
        case 0x04: return b4(static_cast<uint32_t>(wt.damage));
        case 0x08: return b4(wt.flags);
        case 0x0c: return b4(static_cast<uint32_t>(wt.fire_sound_id));
        case 0x18: return b4(static_cast<uint32_t>(wt.range_px));
        default: break;
    }
    switch (off) {
        case 0x10: return static_cast<uint8_t>(wt.art_group);
        case 0x11: return static_cast<uint8_t>(wt.explosion_type);
        case 0x12: return static_cast<uint8_t>(wt.trail_explosion);
        case 0x13: return wt.anim_frame_delay;
        case 0x14: return wt.can_target_air;
        case 0x15: return wt.warhead_type;
        default: return wt.raw[off];
    }
}
uint8_t explosion_byte(const GameData& gd, int64_t abs) {
    if (abs < 0) return 0;
    const size_t t = static_cast<size_t>(abs / 8);
    const int off = static_cast<int>(abs % 8);
    if (t >= gd.explosions.size()) return 0;
    const auto& et = gd.explosions[t];
    if (off == 0) return et.art_group;
    if (off == 1) return et.flicker_bitmask;
    if (off >= 4) return static_cast<uint8_t>(static_cast<uint32_t>(et.sound_id) >> (8 * (off - 4)));
    return et.raw[off];
}
// ProductionQueue as its 0x14 CSide bytes (+0 s16 type, +2 progress, +4 previous, +8 float paid, +0xc paid,
// +0x10 hold, +0x11 AI flag; +6 / +7 / +0x12 / +0x13 are padding and read 0). `type0` replaces +0.
uint8_t prod_byte(const ProductionQueue& q, int off, int32_t type0) {
    auto b = [&](uint32_t v, int base) { return static_cast<uint8_t>(v >> (8 * (off - base))); };
    if (off >= 0 && off < 2) return b(static_cast<uint32_t>(type0), 0);
    if (off >= 2 && off < 4) return b(static_cast<uint32_t>(q.progress), 2);
    if (off >= 4 && off < 6) return b(static_cast<uint32_t>(q.prev_progress), 4);
    if (off >= 8 && off < 12) return b(q.paid_f32, 8);
    if (off >= 12 && off < 16) return b(static_cast<uint32_t>(q.cost_paid), 12);
    if (off == 0x10) return q.paused ? 1 : 0;
    if (off == 0x11) return q.ai_dispatched ? 1 : 0;
    return 0;
}
// cvttss2si (0x8eec42): truncation of a float, NaN / out of range -> 0x80000000.
int32_t sse_cvttss2si(uint32_t f) {
    const uint32_t ex = (f >> 23) & 0xffu, fr = (f & 0x7fffffu) | 0x800000u;
    const bool neg = (f >> 31) != 0;
    if (ex < 127) return 0;                                                       // |v| < 1 (and zero / denormals)
    if (ex >= 127 + 31) return INT32_MIN;                                         // |v| >= 2^31, inf, NaN
    const int sh = static_cast<int>(ex) - 150;
    const uint32_t mag = sh >= 0 ? (fr << sh) : (fr >> (-sh));
    return neg ? -static_cast<int32_t>(mag) : static_cast<int32_t>(mag);
}

// 0x8ef580 (unit types, filter 0x8f2870) / 0x8ef730 (building types, filter 0x8f2c50)(side, dst, by group,
// random, filter +0x30): the first matching template (or, `random`, one of all matches through one
// sim_rand() % count); `by group` walks the groups 0 .. DAT_006d9b50 / DAT_006e5850 through the side's
// MyVersionOf (0x46c570 movzx al / 0x46c450 movsx al). None -> -1.
int32_t pick_type(GameWorld& w, const GameData& gd, bool bldg, uint8_t side, bool by_group, bool rnd, const uint8_t* f) {
    std::vector<int32_t> hits;
    const int n = by_group ? static_cast<int8_t>(bldg ? gd.num_building_groups : gd.num_unit_groups)
                           : static_cast<int>(bldg ? gd.num_buildings : gd.num_units);
    for (int i = 0; i < n; ++i) {
        int32_t t = i;
        if (by_group) {
            const int v = bldg ? origprod::orig_46c450_my_building(w, gd, side, i)
                               : MissionState::resolve_unit_for_house(static_cast<uint8_t>(i), w.mission.side_house[side] & 7u, gd);
            t = bldg ? static_cast<int8_t>(v) : static_cast<int32_t>(static_cast<uint8_t>(v));
        }
        const bool ok = bldg ? filter_bldg_type(w, gd, f, t) : filter_unit_type(w, gd, f, t);
        if (!ok) continue;
        if (!rnd) return t;
        hits.push_back(t);
    }
    if (!rnd || hits.empty()) return -1;
    const int32_t r = static_cast<int32_t>(w.sim_rand());                          // disasm 0x8ef718
    return hits[static_cast<size_t>(r % static_cast<int32_t>(hits.size()))];
}

// 0x8ef940(index, dst): the [Vars] values (VARS.BIN 0x6b8818.. and rules.ini 0x986110.., 0x99c0c0..), jump
// table 0x90294c; index > 0x29 reads 0.
int32_t game_var(const GameData& gd, int32_t i) {
    const GameVars& v = gd.vars;
    switch (i) {
        case 0: return v.harvest_unload_delay;             case 1: return v.harvest_blob_value;
        case 2: return v.harvest_load_spice_delay;         case 3: return v.starport_update_delay;
        case 4: return v.starport_stock_increase_delay;    case 5: return v.starport_stock_increase_prob;
        case 6: return v.starport_cost_variation_pct;      case 7: return v.starport_frigate_delay;
        case 8: return v.refinery_explosion_offset_x;      case 9: return v.refinery_explosion_offset_y;
        case 10: return v.harvester_drive_distance;        case 11: return v.repair_drive_distance;
        case 12: return v.building_repair_value;           case 13: return v.unit_repair_value;
        case 14: return v.single_player_delay;             case 15: return static_cast<int8_t>(v.number_of_fremen);
        case 16: return static_cast<int8_t>(v.sandworm_appetite);       case 17: return static_cast<int8_t>(v.sandworm_initial_sleep);
        case 18: return static_cast<int8_t>(v.sandworm_fed_sleep);      case 19: return static_cast<int8_t>(v.sandworm_shot_sleep);
        case 20: return static_cast<int8_t>(v.number_of_crates);        case 21: return static_cast<int8_t>(v.crates_per_player);
        case 22: return static_cast<int8_t>(v.devastator_explode_delay); case 23: return v.ignore_distance;
        case 24: return v.crate_cash;                      case 25: return static_cast<int8_t>(v.show_warnings);
        case 26: return static_cast<int8_t>(v.death_hand_accuracy);
        case 27: return v.infinite_spice ? 1 : 0;                         // 0x99c0d0
        case 28: return v.infantry_release_limit;                         // 0x98612a
        case 29: return v.infantry_release_chance;                        // 0x986129
        case 30: return v.buildings_always_need_prerequisites ? 1 : 0;    // 0x99c0c2
        case 31: return v.return_credits_to_spice_storage ? 1 : 0;        // 0x99c0c1
        case 32: return v.intervals_are_off_by_one_tick ? 1 : 0;          // 0x986128
        case 33: return v.guard_mode_radius;                              // 0x986124
        case 34: return v.always_show_radar ? 1 : 0;                      // 0x99c0c0
        case 35: return v.cost_percentage_easy;                           // 0x986120
        case 36: return v.cost_percentage_hard;                           // 0x98611c
        case 37: return v.build_speed_percentage_easy;                    // 0x986118
        case 38: return v.build_speed_percentage_hard;                    // 0x986114
        case 39: return v.uncloak_remaining_stealth_unit ? 1 : 0;         // 0x986112
        case 40: return v.max_chat_messages;                              // 0x986111
        case 41: return v.show_neutral_become_hostile_msg ? 1 : 0;        // 0x986110
        default: return 0;                                                // 0x8efbcc
    }
}

// Pixel position of the object (side, var(idx)) of 0x8f0a80 (disasm 0x8f0a9e-0x8f0b5a): unit +0x36 / +0x3a,
// building (int16) +0x02 + 0x10 / +0x06 + 0x10 - template +0x86, else 0 ([bridge] bullet / explosion objects
// are not in our index space, they read 0 as in the 9b raw reads).
void obj_pixel(const GameWorld& w, const GameData& gd, int side, int32_t idx, int32_t* x, int32_t* y) {
    *x = 0; *y = 0;
    const Obj o = obj_at(w, side, idx);
    if (o.kind == 1) {
        const UnitEntity& u = w.mission.units[static_cast<size_t>(o.i)];
        *x = static_cast<uint16_t>(u.x_fp >> 16); *y = static_cast<uint16_t>(u.y_fp >> 16);
    } else if (o.kind == 2) {
        const BuildingEntity& b = w.mission.buildings[static_cast<size_t>(o.i)];
        *x = static_cast<int16_t>(b.x_fp >> 16) + 0x10;
        *y = static_cast<int32_t>(static_cast<uint16_t>(b.y_fp >> 16)) + 0x10 - static_cast<int32_t>(bt_b(gd, b.type, 0x86));
    }
}

bool dispatch_9c(GameWorld& w, const GameData& gd, AudioEngine* audio, P& p) {
    const int ev = p[1];
    switch (p[0]) {
        case 29: orig_8eaa40_spice(w, gd, p[2], p[6], p[10], p[13], p[14] != 0); return true;   // disasm 0x8e36b7-0x8e36e0
        case 33: ev33_transform_tiles(w, gd, audio, ev, p); return true;                         // disasm 0x8e362d-0x8e3644
        case 35: ev35_bullet_at(w, gd, audio, ev, p); return true;                               // disasm 0x8e35a8-0x8e35fe
        case 0x39: ev39_carryall_to(w, gd, p); return true;                                      // disasm 0x8e34e2-0x8e350b
        case 0x47: {  // 0x8eda20(side, object) -> 0x8d4ce0(slot, no unit, side): the side picks up crate slot `object`
            if (p[17] >= 0 && static_cast<size_t>(p[17]) < w.crates.size())
                w.pickup_crate(static_cast<size_t>(p[17]), sb(p[11]), -1, gd, audio);
            return true;
        }
        case 0x4a: {  // 0x8edbd0(mode = allegiance, tile = value, x, y): one square of 0x8eb700
            if (p[15] == 0xffff) return true;                                                     // .c:24-26
            MapTile* t = tile_at(w, p[2], p[6]);
            if (!t) return true;                                                                   // [bridge] outside the map
            if (p[13] == 1) t->tile_index = static_cast<uint16_t>(p[15]);                         // .c:28-31
            else if (p[13] == 2) t->tile_index = t->orig_tile_index;                              // .c:32-35
            else change_tile_full(w, gd, audio, t, p[2], p[6], static_cast<uint16_t>(p[15]));
            return true;
        }
        case 0x4f: return true;   // 0x8ee4a0(x, y): sprintf of the tile fields to the debug log [n/a]
        case 0x65: {  // 0x8ee700(side, by group = num_units != 0, type = side2, group = allegiance, hold = deploy != 0)
            // disasm 0x8ee700-0x8eea87: unit slots +0x26530 that match get +0x10 = 1 (hold) and 0x45a100 (0x28);
            // group > 0 with `by group`: the slot type's template +0x28 equals (char) DAT_006d60d8[g <= 6 ? g : g + 3];
            // otherwise the slot type equals side2; group == 0 with `by group`: all ten slots; group < 0 with `by group`: none.
            const uint8_t s = sb(p[11]);
            auto& ec = w.economy[s];
            const bool by_grp = p[10] != 0, hold = p[14] != 0;
            const int32_t g = p[13];
            const int gi = g <= 6 ? g : g + 3;
            const int32_t want = (gi >= 0 && gi < 86) ? static_cast<int8_t>(gd.special_indices.raw[gi]) : 0;   // [bridge] outside: 0
            for (int k = 0; k < 10; ++k) {
                auto& q = ec.unit_queues[static_cast<size_t>(k)];
                const int32_t t = static_cast<int16_t>(q.building_type);
                bool m;
                if (!by_grp) m = t == p[12];
                else if (g > 0) m = t >= 0 && static_cast<size_t>(t) < gd.units.size() && gd.units[static_cast<size_t>(t)].prereq1_bldg_grp == want;   // [bridge] t = -1 reads the record before
                else m = g == 0;
                if (!m) continue;
                if (hold) q.paused = true;
                order(w, origorders::pack_param(s, static_cast<uint8_t>(OrderType::BuildUnitCancel), static_cast<int8_t>(t)));
            }
            return true;
        }
        // ---- float variables ----
        case 0x7a: {  // 0x8eebb0(var = num_units, indexed = side2 != 0, index var = allegiance, op = deploy, value)
            int32_t i = p[10];
            if (p[12] != 0) i += var(w, p[13]);                                                   // disasm 0x8eebcb-0x8eebd5
            orig_8e7700_var_set(w, i, static_cast<int32_t>(origai::x87_f32_op(static_cast<uint32_t>(var(w, i)),
                                                                              static_cast<uint32_t>(p[15]), p[14])));
            return true;
        }
        case 0x7b: {  // 0x8eec10(first = side2, count = allegiance, to int = deploy): fild / fstp, or cvttss2si
            const int32_t a = p[12], n = p[13];
            for (int32_t i = a; n > 0 && i != a + n; ++i) {
                const int32_t v = var(w, i);
                orig_8e7700_var_set(w, i, p[14] == 0 ? static_cast<int32_t>(origai::x87_i32_to_f32(v)) : sse_cvttss2si(static_cast<uint32_t>(v)));
            }
            return true;
        }
        case 0x92: case 0x94:   // 0x8ef2e0 raw CSide read / 0x8ef370 read at an absolute address [n/a: original memory image]
            return true;
        case 0x98: case 0x99: {  // 0x8ef450 / 0x8ef490(size = num_units, offset = side2, template = allegiance, dst = deploy)
            const int64_t base = static_cast<int64_t>(p[13]) * (p[0] == 0x98 ? 0x1c : 8);
            auto get = [&](int o) -> uint8_t { return p[0] == 0x98 ? weapon_byte(gd, base + o) : explosion_byte(gd, base + o); };
            orig_8e7700_var_set(w, p[14], orig_8fbef0_raw_read(get, static_cast<uint32_t>(p[10]), p[12]));
            return true;
        }
        case 0x9a: {  // 0x8ef4d0(armour = num_units, by warhead = side2, weapon = allegiance, warhead = deploy, dst = value)
            const int32_t wh = p[12] == 0 ? static_cast<int8_t>(weapon_byte(gd, static_cast<int64_t>(p[13]) * 0x1c + 0x15)) : p[14];
            const int64_t o = static_cast<int64_t>(wh) * 20 + p[10];                               // 0x790550 + wh * 20 + armour
            uint8_t b = 0;
            if (o >= 0 && o < 600) {
                b = gd.armour_raw[static_cast<size_t>(o)];
                if (o % 20 < 12) b = gd.warheads[static_cast<size_t>(o / 20)].dmg_mult[static_cast<size_t>(o % 20)];
            }
            orig_8e7700_var_set(w, p[15], static_cast<int8_t>(b));
            return true;
        }
        case 0x9b: {  // 0x8ef510(class = num_units, terrain = side2, dst = allegiance): float bits of 0x795128[terrain * 4 + class]
            const int64_t o = (static_cast<int64_t>(p[12]) * 4 + p[10]) * 4;
            int32_t v = 0;
            if (o >= 0 && o + 4 <= static_cast<int64_t>(gd.speed_raw.size())) std::memcpy(&v, gd.speed_raw.data() + o, 4);
            orig_8e7700_var_set(w, p[13], v);
            return true;
        }
        case 0x9c: {  // 0x8ef540(offset = num_units, dst = side2): (char) DAT_006d60d8[offset]
            const int32_t o = p[10];
            orig_8e7700_var_set(w, p[12], (o >= 0 && o < 86) ? static_cast<int8_t>(gd.special_indices.raw[o]) : 0);
            return true;
        }
        case 0x9e: case 0x9f: {  // 0x8ef580 / 0x8ef730(side, dst = num_units, by group = allegiance != 0, random = deploy != 0, filter +0x30)
            const int32_t t = pick_type(w, gd, p[0] == 0x9f, sb(p[11]), p[13] != 0, p[14] != 0, E(w, ev) + 0x30);
            orig_8e7700_var_set(w, p[10], t);
            return true;
        }
        case 0xa0: orig_8e7700_var_set(w, p[14], static_cast<int32_t>(w.tick)); return true;      // 0x8ef8e0 DAT_005173f4
        case 0xa1:   // 0x8ef900: the local side DAT_00798544 (as in the original, per machine)
            orig_8e7700_var_set(w, p[14], w.player_side());
            return true;
        case 0xa2: orig_8e7700_var_set(w, p[14], static_cast<int16_t>(w.difficulty)); return true;   // 0x8ef920 word 0x4e8bf0
        case 0xa3: orig_8e7700_var_set(w, p[14], game_var(gd, p[12])); return true;               // 0x8ef940(index = side2, dst = deploy)
        case 0xa4: orig_8e7700_var_set(w, p[14], static_cast<int8_t>(dip_raw(w, static_cast<uint32_t>(p[11]), p[12]))); return true;   // 0x8efbe0
        case 0xa5: orig_8e7700_var_set(w, p[14], (p[11] >= 0 && p[11] < 8) ? static_cast<int8_t>(w.mission.side_tech[static_cast<size_t>(p[11])]) : 0); return true;   // 0x8efc10 DAT_006b87c8
        case 0xa6: orig_8e7700_var_set(w, p[14], (p[11] >= 0 && p[11] < 8) ? w.mission.side_house[static_cast<size_t>(p[11])] : 0); return true;   // 0x8efc30 DAT_008cd4f0
        case 0xa8: {  // 0x8efc50(side, mode = allegiance, dst = deploy): 0 cash + spice, 1 spice, 2 cash, 3 storage
            const uint8_t s = sb(p[11]);
            const auto& ec = w.economy[s];
            switch (p[13]) {
                case 0: orig_8e7700_var_set(w, p[14], ec.cash + ec.spice); break;                 // +0x2425c + +0x24254
                case 1: orig_8e7700_var_set(w, p[14], ec.spice); break;                           // +0x24254
                case 2: orig_8e7700_var_set(w, p[14], ec.cash); break;                            // +0x2425c
                case 3: orig_8e7700_var_set(w, p[14], w.get_storage_capacity(s, gd)); break;     // +0x24258
                default: break;
            }
            return true;
        }
        case 0xa9: {  // 0x8efcd0(side, mode = allegiance, dst = deploy), jump table 0x9029f4
            const uint8_t s = sb(p[11]);
            const auto& ec = w.economy[s];
            switch (p[13]) {
                case 0: orig_8e7700_var_set(w, p[14], w.power_percent(s)); break;                 // +0x245b0
                case 1: orig_8e7700_var_set(w, p[14], ec.power_generated); break;                 // +0x245a8
                case 2: orig_8e7700_var_set(w, p[14], ec.power_consumed); break;                  // +0x245ac
                case 3: orig_8e7700_var_set(w, p[14], ec.power_generated - ec.power_consumed); break;
                case 4: orig_8e7700_var_set(w, p[14], ec.power_consumed - ec.power_generated); break;
                default: break;
            }
            return true;
        }
        case 0xaa: {  // 0x8efd80(side, group = side2, dst = deploy): upgrade level +0x24544[group] (byte)
            const auto& ec = w.economy[sb(p[11])];
            orig_8e7700_var_set(w, p[14], (p[12] >= 0 && p[12] < 24) ? ec.group_upgrade_level[static_cast<size_t>(p[12])] : 0);
            return true;
        }
        case 0xab: orig_8e7700_var_set(w, p[14], sp_stock(w.economy[sb(p[11])], p[12])); return true;    // 0x8efdc0 +0x24358
        case 0xac: orig_8e7700_var_set(w, p[14], sp_price(w.economy[sb(p[11])], p[12])); return true;    // 0x8efe00 +0x24448
        case 0xad: orig_8e7700_var_set(w, p[14], sp_basket(w.economy[sb(p[11])], p[12])); return true;   // 0x8efe40 +0x24268
        case 0xae: {  // 0x8efe80(side, size = num_units, offset = side2, dst = deploy): building slot +0x2651c
            const auto& q = w.economy[sb(p[11])].bldg_queue;
            auto get = [&](int o) { return prod_byte(q, o, static_cast<int16_t>(q.building_type)); };
            orig_8e7700_var_set(w, p[14], orig_8fbef0_raw_read(get, static_cast<uint32_t>(p[10]), p[12]));
            return true;
        }
        case 0xaf: {  // 0x8efed0(side, size, offset = side2, group = allegiance, slot = deploy, dst = value)
            const uint8_t s = sb(p[11]);
            const auto& ec = w.economy[s];
            int32_t k = p[14];
            if (p[13] != 0) {                                                                      // disasm 0x8eff03-0x8f005f
                const int gi = p[13] <= 6 ? p[13] : p[13] + 3;
                const int32_t want = (gi >= 0 && gi < 86) ? static_cast<int8_t>(gd.special_indices.raw[gi]) : 0;
                k = -1;
                for (int j = 0; j < 10 && k < 0; ++j) {
                    const int32_t t = static_cast<int16_t>(ec.unit_queues[static_cast<size_t>(j)].building_type);
                    if (t != -1 && t >= 0 && static_cast<size_t>(t) < gd.units.size() && gd.units[static_cast<size_t>(t)].prereq1_bldg_grp == want) k = j;
                }
            }
            if (k < 0 || k >= 10) { orig_8e7700_var_set(w, p[15], -1); return true; }             // 0x8f0061 ([bridge] k >= 10 reads past the slots)
            const auto& q = ec.unit_queues[static_cast<size_t>(k)];
            auto get = [&](int o) { return prod_byte(q, o, static_cast<int16_t>(q.building_type)); };
            orig_8e7700_var_set(w, p[15], orig_8fbef0_raw_read(get, static_cast<uint32_t>(p[10]), p[12]));
            return true;
        }
        case 0xb0: {  // 0x8f0100(side, size, offset = side2, dst = deploy): upgrade slot +0x265f8 (+0 = MyVersionOfBuilding)
            const uint8_t s = sb(p[11]);
            const auto& ec = w.economy[s];
            ProductionQueue q;
            q.progress = ec.upgrade_progress; q.prev_progress = ec.upgrade_prev_progress;
            q.paid_f32 = ec.upgrade_paid_f32; q.cost_paid = ec.upgrade_cost_paid; q.paused = ec.upgrade_paused;
            const int32_t t0 = ec.upgrading_group >= 0 ? origprod::orig_46c450_my_building(w, gd, s, ec.upgrading_group) : -1;
            auto get = [&](int o) { return prod_byte(q, o, t0); };
            orig_8e7700_var_set(w, p[14], orig_8fbef0_raw_read(get, static_cast<uint32_t>(p[10]), p[12]));
            return true;
        }
        case 0xb1: orig_8e7700_var_set(w, p[14], w.economy[sb(p[11])].total_harvested); return true;   // 0x8f0150 +0x2477c
        case 0xb2: case 0xb3: case 0xb4: {  // 0x8f0180 / 0x8f01d0 / 0x8f0220(side, type = side2, total = allegiance != 0, dst = deploy)
            const uint8_t s = sb(p[11]);
            const int32_t t = p[12];
            const auto& ts = w.type_stats;
            int32_t v;
            if (p[13] != 0) v = p[0] == 0xb2 ? w.side_units_built[s] : p[0] == 0xb3 ? w.side_buildings_built[s] : w.side_casualties[s];
            else if (p[0] == 0xb2) v = (t >= 0 && t < 60) ? ts.units_built[s][static_cast<size_t>(t)] : 0;      // +0x24788
            else if (p[0] == 0xb3) v = (t >= 0 && t < 100) ? ts.bldgs_built[s][static_cast<size_t>(t)] : 0;     // +0x24878
            else v = (t >= 0 && t < 160) ? ts.units_lost[s][static_cast<size_t>(t)] : 0;                        // +0x24a10
            orig_8e7700_var_set(w, p[14], v);
            return true;
        }
        case 0xb5: orig_8e7700_var_set(w, p[14], w.side_buildings_lost[sb(p[11])]); return true;   // 0x8f0270 +0x24a0c
        case 0xb6: case 0xb7: {  // 0x8f02a0 / 0x8f02f0(side, column = num_units, row = side2, total = allegiance != 0, dst = deploy)
            const uint8_t s = sb(p[11]);
            int32_t v;
            if (p[13] != 0) v = p[0] == 0xb6 ? w.side_enemy_units_killed[s] : w.side_enemy_bldgs_killed[s];   // +0x24c90 / +0x24c94
            else {
                const int64_t k = static_cast<int64_t>(p[12]) * 8 + p[10];                                    // lea [edi + ebp * 8]
                if (p[0] == 0xb6) v = (k >= 0 && k < 480) ? w.type_stats.units_killed[s][static_cast<size_t>(k)] : 0;
                else v = (k >= 0 && k < 800) ? w.type_stats.bldgs_killed[s][static_cast<size_t>(k)] : 0;
            }
            orig_8e7700_var_set(w, p[14], v);
            return true;
        }
        case 0xb8: case 0xb9: case 0xba: case 0xbb: case 0xbc: case 0xbd:
            // 0x8f0340 mouse position / sidebar hit, 0x8f07b0 key held 0x797e78, 0x8f07d0 / 0x8f0900 object under the
            // cursor, 0x8f0a00 sidebar scroll 0x443040, 0x8f0a40 raw read of the UI globals 0x516430
            // [n/a: input / interface state of one machine]
            return true;
        case 0xbe: {  // 0x8f0a80(side, index var = side2, squares = allegiance, dst = deploy): (dst, dst + 1) = position
            int32_t x, y;
            obj_pixel(w, gd, sx8(static_cast<uint32_t>(p[11])), var(w, p[12]), &x, &y);
            if (p[13] != 0) { x /= 32; y /= 32; }                                                  // cmovs + 0x1f; sar 5
            orig_8e7700_var_set(w, p[14], x);
            orig_8e7700_var_set(w, p[14] + 1, y);
            return true;
        }
        case 0xbf:   // 0x8f0b60(a = side2, b = allegiance, dst = deploy): 0x45dfe0(a, a + 1, b, b + 1) direction
            orig_8e7700_var_set(w, p[14], origcombat::orig_45dfe0_dir(var(w, p[12]), var(w, p[12] + 1), var(w, p[13]), var(w, p[13] + 1)));
            return true;
        case 0xc0: {  // 0x8f0bd0(xy var = num_units, dir = deploy, distance = value, dst *(+0x30)): point at distance
            const uint32_t d = (0x10u - static_cast<uint32_t>(p[14])) & 0x1fu;                     // disasm 0x8f0bfe-0x8f0c0c
            const uint32_t k = static_cast<uint32_t>(p[15]);
            const int32_t dst = rd32(E(w, ev) + 0x30);
            const int32_t x = var(w, p[10]), y = var(w, p[10] + 1);
            orig_8e7700_var_set(w, dst, x + origair::orig_6e9840(d, k) / 0x800);
            orig_8e7700_var_set(w, dst + 1, y + origair::orig_704a98(d, k) / 0x800);
            return true;
        }
        case 0xc1: {  // 0x8f0c70(side, index var = num_units, xy var = side2, pixels = !allegiance, dst = deploy)
            const int32_t px = var(w, p[12]), py = var(w, p[12] + 1);
            int bx = 0, by = 0;
            const int bi = origstates::orig_4a4740_building(w, sb(p[11]), static_cast<uint16_t>(var(w, p[10])));
            if (bi >= 0) orig_49d170_closest(gd, w.mission.buildings[static_cast<size_t>(bi)], px / 32, py / 32, &bx, &by);
            if (p[13] == 0) { bx = bx * 0x20 + 0x10; by = by * 0x20 + 0x10; }
            orig_8e7700_var_set(w, p[14], bx);
            orig_8e7700_var_set(w, p[14] + 1, by);
            return true;
        }
        case 0xc2: {  // 0x8f0d50(a = num_units, b = side2, exact = allegiance, dst = deploy): distance
            const int32_t dx = var(w, p[10]) - var(w, p[12]), dy = var(w, p[10] + 1) - var(w, p[12] + 1);
            const int32_t sq = static_cast<int32_t>(static_cast<uint32_t>(dx) * static_cast<uint32_t>(dx) + static_cast<uint32_t>(dy) * static_cast<uint32_t>(dy));
            int32_t v;
            if (p[13] == 0) v = sq;                                                                // disasm 0x8f0de0
            else if (dx == 0) v = dy < 0 ? -dy : dy;                                               // 0x8f0dd0
            else if (dy == 0) v = dx < 0 ? -dx : dx;                                               // 0x8f0db3
            else v = origai::x87_isqrt_chop(sq);                                                   // 0x8f0df0-0x8f0e26 (0x8d5e70 only on NaN)
            orig_8e7700_var_set(w, p[14], v);
            return true;
        }
        case 0xc3: {  // 0x8f0e40(a = num_units, b = side2, r = allegiance, dst *(+0x30)): in range
            const uint32_t dx = static_cast<uint32_t>(var(w, p[10]) - var(w, p[12])), dy = static_cast<uint32_t>(var(w, p[10] + 1) - var(w, p[12] + 1));
            const int32_t sq = static_cast<int32_t>(dx * dx + dy * dy);
            const int32_t rr = static_cast<int32_t>(static_cast<uint32_t>(p[13]) * static_cast<uint32_t>(p[13]));
            orig_8e7700_var_set(w, rd32(E(w, ev) + 0x30), sq <= rr ? 1 : 0);                       // setle
            return true;
        }
        default:
            return false;
    }
}

bool dispatch_9b(GameWorld& w, const GameData& gd, AudioEngine* audio, P& p) {
    const int ev = p[1];
    auto ubyte = [&](UnitEntity& u) { return [&w, &gd, &u](int o) { return unit_byte(w, gd, u, o); }; };
    switch (p[0]) {
        case 22: ev22_damage(w, gd, audio, p); return true;
        case 24: ev24_place_building(w, gd, audio, ev, p); return true;
        case 25: ev25_bullet(w, gd, audio, ev, p); return true;
        case 26: ev26_explosion(w, gd, audio, ev, p); return true;
        case 27: ev27_crate(w, p); return true;
        case 32: ev32_change_tiles(w, gd, audio, ev, p); return true;
        case 34: ev34_dead_building(w, gd, audio, p); return true;
        case 37: {  // 0x8ec950(mode = side, index = num_units, count = side2): HUD message list [presentation]
            // mode 1 / 2 remove the oldest / newest `count` messages; mode 0 (by message id +0x10) needs the
            // id our HudMessage does not keep [n/a].
            auto& hm = w.hud_messages;
            for (int k = 0; k < p[12] && !hm.empty(); ++k) {
                if (p[11] == 1) hm.erase(hm.begin());
                else if (p[11] == 2) hm.pop_back();
                else break;
            }
            return true;
        }
        case 38: return true;   // 0x8eca60 -> 0x8d7b80 / 0x8d7c10 message window [presentation]
        case 41: ev41_upgrade_level(w, gd, p); return true;
        case 46: {  // 0x8ecf30: 0x8fb7a0(CAI record of side, size = num_units, offset = value, op = allegiance, *(+0x30))
            auto& ca = w.cai[sb(p[11])];
            const int32_t data = rd32(E(w, ev) + 0x30);
            orig_8fb7a0_raw_op(w, [&](int o) -> uint8_t { return (o >= 0 && o < static_cast<int>(OrigAI::kSize)) ? ca.m[static_cast<size_t>(o)] : 0; },
                               [&](int o, uint8_t v) { if (o >= 0 && o < static_cast<int>(OrigAI::kSize)) ca.m[static_cast<size_t>(o)] = v; },
                               p[10], p[15], p[13], data);
            return true;
        }
        case 0x33: {  // 0x8ed0f0(side, sign = allegiance, percent = deploy, value, idx): unit hit points
            UnitEntity* u = unit_of(w, p[11], p[17]);
            if (!u || u->st == 0x11) return true;
            const int32_t mx = ut_i(gd, u->type, 0x04);
            int32_t v = p[15];
            if (p[14] != 0) v = (v * mx) / 100;
            int32_t h = (p[13] == 0 ? -1 : 1) * v + u->hp;                                        // .c:9 (-(p == 0) | 1)
            if (mx < h) h = mx;
            if (h < 0) h = 0;
            u->hp = h;
            if (h == 0) w.kill_unit(*u, u->side, -1, false, gd, audio);                              // .c:16-18 0x49cde0
            return true;
        }
        case 0x35: {  // 0x8ed1a0(side, type = side2, upgrade = deploy, idx): change the unit type
            UnitEntity* u = unit_of(w, p[11], p[17]);
            if (!u) return true;
            uint32_t nt = static_cast<uint32_t>(p[12]);
            if (p[14] != 0) {
                if (ut_b(gd, u->type, 0xab) == 0) return true;                                      // .c:5-9 template +0xab / +0xac
                nt = ut_b(gd, u->type, 0xac);
            }
            const uint32_t ot = u->type;
            const int32_t h = (u->hp + ut_i(gd, nt, 0x04)) - ut_i(gd, ot, 0x04);                   // .c:12
            u->hp = 0 < h ? h : 1;
            u->uflags = (~static_cast<uint32_t>(ut_i(gd, ot, 0x38)) & u->uflags) | static_cast<uint32_t>(ut_i(gd, nt, 0x38));   // .c:18
            u->type = static_cast<uint8_t>(nt);
            u->move_speed_fp = ut_i(gd, nt, 0x08);                                                  // .c:20-21 +0x00 = template +0x08
            if (nt < gd.units.size()) u->max_hp = gd.units[nt].max_hp;                              // [bridge] our max_hp mirror
            return true;
        }
        case 0x36: {  // 0x8ed230(side, op = allegiance, bit = value, idx): unit +0x08 = 0x8fb750(+0x08, bit, op)
            UnitEntity* u = unit_of(w, p[11], p[17]);
            if (!u) return true;
            const uint32_t f = orig_8fb750_bit(le(ubyte(*u), 0x08, 4), static_cast<uint32_t>(p[15]), p[13]);
            for (int k = 0; k < 4; ++k) unit_set_byte(w, gd, *u, 0x08 + k, static_cast<uint8_t>(f >> (8 * k)));
            return true;
        }
        case 0x37: {  // 0x8ed270(side, size, offset, op, value, idx) -> 0x8fb7a0(unit, size, offset, op, value)
            UnitEntity* u = unit_of(w, p[11], p[17]);
            if (!u) return true;
            orig_8fb7a0_raw_op(w, ubyte(*u), [&](int o, uint8_t v) { unit_set_byte(w, gd, *u, o, v); }, p[10], p[12], p[13], p[15]);
            return true;
        }
        case 0x3b: case 0x43: case 0x49: return true;   // 0x8ed470 / 0x8ed850 / 0x8edaf0 debug dumps [n/a]
        case 0x3d: {  // 0x8ed630: building hit points (as 0x33)
            BuildingEntity* b = bldg_of(w, p[11], p[17]);
            if (!b || b->bst == 0x11) return true;
            const int32_t mx = bt_i(gd, b->type, 0x00);
            int32_t v = p[15];
            if (p[14] != 0) v = (v * mx) / 100;
            int32_t h = (p[13] == 0 ? -1 : 1) * v + b->hp;
            if (mx < h) h = mx;
            if (h < 0) h = 0;
            b->hp = h;
            if (h == 0) w.kill_building(*b, b->side, gd, audio);                                    // 0x49ca10
            return true;
        }
        case 0x3e: {  // 0x8ed6e0(side, new side = side2, idx): +0x28 |= 0x1000000 then 0x46d6d0 capture
            const int bi = bldg_by_index(w, sb(p[11]), static_cast<uint16_t>(p[17]));
            if (bi < 0) return true;
            w.mission.buildings[static_cast<size_t>(bi)].being_entered = true;
            origbldg::orig_46d6d0_capture(w, gd, audio, bi, sb(p[12]));
            return true;
        }
        case 0x3f: {  // 0x8ed720(side, type = side2, idx): change the building type
            BuildingEntity* b = bldg_of(w, p[11], p[17]);
            if (!b) return true;
            const uint32_t nt = static_cast<uint32_t>(p[12]), ot = b->type;
            const int32_t h = (b->hp + bt_i(gd, nt, 0x00)) - bt_i(gd, ot, 0x00);
            b->hp = 0 < h ? h : 1;
            const uint32_t f = (~static_cast<uint32_t>(bt_i(gd, ot, 0x58)) & origbldg::flags28(*b)) | static_cast<uint32_t>(bt_i(gd, nt, 0x58));
            b->type = static_cast<uint8_t>(nt);
            origbldg::set_flags28(*b, f);
            if (nt < gd.buildings.size()) b->max_hp = gd.buildings[nt].max_hp;                      // [bridge] mirror
            return true;
        }
        case 0x40: {  // 0x8ed790: building +0x28 = 0x8fb750(+0x28, bit = value, op = allegiance)
            BuildingEntity* b = bldg_of(w, p[11], p[17]);
            if (b) origbldg::set_flags28(*b, orig_8fb750_bit(origbldg::flags28(*b), static_cast<uint32_t>(p[15]), p[13]));
            return true;
        }
        case 0x41: {  // 0x8ed7d0 -> 0x8fb7a0(building, size, offset, op, value)
            BuildingEntity* b = bldg_of(w, p[11], p[17]);
            if (!b) return true;
            orig_8fb7a0_raw_op(w, [&](int o) { return bldg_byte(w, *b, o); }, [&](int o, uint8_t v) { bldg_set_byte(w, *b, o, v); },
                               p[10], p[12], p[13], p[15]);
            return true;
        }
        case 0x44: case 0x45: {  // 0x8ed9a0 / 0x8ed9c0 -> 0x8fb7a0(bullet / explosion, ...)
            // [bridge] only the +0x60 / +0x3a tag bytes of our bullets / explosions are writable here
            const int32_t k = p[17];
            if (p[0] == 0x44 && k >= 0 && static_cast<size_t>(k) < w.projectiles.size()) {
                auto& pj = w.projectiles[static_cast<size_t>(k)];
                orig_8fb7a0_raw_op(w, [&](int o) { return static_cast<uint8_t>(bullet_field(pj, o, 1)); },
                                   [&](int o, uint8_t v) { if (o == 0x60) pj.ev_tag = v; }, p[10], p[12], p[13], p[15]);
            } else if (p[0] == 0x45 && k >= 0 && static_cast<size_t>(k) < w.explosions.size()) {
                auto& ex = w.explosions[static_cast<size_t>(k)];
                orig_8fb7a0_raw_op(w, [&](int o) { return static_cast<uint8_t>(expl_field(ex, o, 1)); },
                                   [&](int o, uint8_t v) { if (o == 0x3a) ex.ev_tag = v; }, p[10], p[12], p[13], p[15]);
            }
            return true;
        }
        case 0x46: {  // 0x8ed9e0(slot): the crate slot goes (+3 = 0, tile 0x1000 cleared)
            const int k = p[17];
            if (k < 0 || static_cast<size_t>(k) >= w.crates.size()) return true;
            CrateItem& c = w.crates[static_cast<size_t>(k)];
            c.alive = false;
            if (MapTile* t = tile_at(w, c.tile_x, c.tile_y)) origmap::orig_44f110_timed_remove(t->oflags);
            return true;
        }
        case 0x48: {  // 0x8eda50(size, offset, op, value, slot): raw slot write; a moved crate moves its tile bit
            const int k = p[17];
            if (k < 0 || static_cast<size_t>(k) >= w.crates.size()) return true;
            CrateItem& c = w.crates[static_cast<size_t>(k)];
            const int ox = c.tile_x, oy = c.tile_y;
            auto get = [&](int o) -> uint8_t {
                uint8_t s[8]; int32_t tm = 0; crate_slot(w, k, s, &tm);
                if (o >= 0 && o < 8) return s[o];
                if (o >= 8 && o < 12) return static_cast<uint8_t>(static_cast<uint32_t>(tm) >> (8 * (o - 8)));
                return 0;
            };
            auto set = [&](int o, uint8_t v) {
                switch (o) {
                    case 0: c.tile_x = v; break;
                    case 1: c.tile_y = v; break;
                    case 2: c.kind = crate_kind_of_type(v); break;
                    case 3: c.alive = v != 0; break;
                    case 4: c.image = v; break;
                    case 5: c.b5 = v; break;
                    case 6: c.ext_data = v; break;
                    case 7: c.b7 = v; break;
                    case 8: case 9: case 10: case 11: {
                        const int sh = 8 * (o - 8);
                        c.timer = static_cast<int32_t>((static_cast<uint32_t>(c.timer) & ~(0xffu << sh)) | (static_cast<uint32_t>(v) << sh));
                        break;
                    }
                    default: break;
                }
            };
            orig_8fb7a0_raw_op(w, get, set, p[10], p[12], p[13], p[15]);
            if (c.tile_x != ox || c.tile_y != oy) {                                                  // .c:9-15
                if (MapTile* t = tile_at(w, ox, oy)) t->oflags &= 0xffffefffu;
                if (MapTile* t = tile_at(w, c.tile_x, c.tile_y)) t->oflags |= 0x1000u;
            }
            return true;
        }
        case 0x4b: {  // 0x8ee1f0(op = allegiance, bit = value, x, y): CTile flags bit
            MapTile* t = tile_at(w, p[2], p[6]);
            if (!t) return true;
            const uint32_t o = t->oflags, n = orig_8fb750_bit(o, static_cast<uint32_t>(p[15]), p[13]);
            t->oflags = n;
            t->has_concrete = (n & 0x800u) != 0;
            if ((o & 0x700000u) != 0 && (n & 0x700000u) == 0) t->tile_index = t->orig_tile_index;   // .c:7-9 spice gone
            if ((o & 0x800u) != 0 && (n & 0x800u) == 0) t->tile_index = t->orig_tile_index;         // .c:10-12 concrete gone
            if (static_cast<uint32_t>(p[15] - 0x14) < 3u) {                    // .c:13-31 bits 0x14..0x16: 0x44ec50
                t->spice_level = static_cast<uint8_t>((n >> 0x14) & 7u);
                w.mission.smooth_spice(p[2] < 2 ? 0 : p[2] - 1, p[6] < 2 ? 0 : p[6] - 1, std::min<int>(p[2] + 2, w.mission.width),
                                       std::min<int>(p[6] + 2, w.mission.height));
            }
            return true;
        }
        case 0x4c: {  // 0x8ee2d0 -> 0x8fb7a0(tile (x, y), size, offset = side2, op, value)
            MapTile* t = tile_at(w, p[2], p[6]);
            if (!t) return true;
            orig_8fb7a0_raw_op(w, [&](int o) { return tile_byte(*t, o); }, [&](int o, uint8_t v) { tile_set_byte(*t, o, v); },
                               p[10], p[12], p[13], p[15]);
            return true;
        }
        case 0x4d:  // 0x8ee320 -> 0x44e3b0(radius = num_units, x, y): reveal [presentation]
            w.reveal_shroud_circle(p[2], p[6], p[10], gd);   // disasm 0x8ee320-0x8ee338: no radius test
            return true;
        case 0x4e: {  // 0x8ee340(x, y): shroud the 3x3 square round (x, y) again [presentation]
            for (int yy = std::max(0, p[6] - 1); yy <= std::min(w.mission.height - 1, p[6] + 1); ++yy)
                for (int xx = std::max(0, p[2] - 1); xx <= std::min(w.mission.width - 1, p[2] + 1); ++xx)
                    if (MapTile* t = tile_at(w, xx, yy)) t->shroud = 1;
            return true;
        }
        case 0x59: {  // 0x8ee630(side): retreat the selection to the base (0x46e3f0, 0x459ab0)
            uint8_t x = 0, y = 0;
            if (origai::orig_46e3f0_base_position(w, gd, sb(p[11]), &x, &y)) order(w, origorders::pack_459ab0_retreat(w, sb(p[11]), x, y));
            restore_unit_sel(w, p[11], p[14] != 0);
            return true;
        }
        case 0x5d: {  // 0x459ea0(side): SetPrimary of the selected buildings, then 0x8fc0c0
            int first = 0;
            for (const auto& b : w.mission.buildings)
                if (b.alive && (b.side & 7u) == sb(p[11]) && b.selected && b.bst != 0x11) { first = b.id; break; }
            if (first != 0) order(w, origorders::pack_459ea0_set_primary(w, sb(p[11]), first));
            restore_bldg_sel(w, p[11], p[14] != 0);
            return true;
        }
        case 0x62: {  // 0x8ee680(side, deploy): +0x2652c = 1 (hold), BuildBldgCancel (0x25) of the slot type
            auto& ec = w.economy[sb(p[11])];
            if (p[14] != 0) ec.bldg_queue.paused = true;
            order(w, origorders::pack_param(sb(p[11]), static_cast<uint8_t>(OrderType::BuildBldgCancel), static_cast<int8_t>(ec.bldg_queue.building_type)));
            return true;
        }
        case 0x63: {  // 0x8ee6c0(side, x, y): PlaceBuilding (0x26) of the slot type +0x2651c
            const auto& ec = w.economy[sb(p[11])];
            order(w, origorders::pack_459fd0_place(sb(p[11]), static_cast<int8_t>(ec.bldg_queue.building_type), static_cast<int8_t>(p[2]), static_cast<int8_t>(p[6])));
            return true;
        }
        case 0x66: {  // 0x8eea90(side, type = side2): no frigate under way -> 0x45a200 StarportPick (0x29)
            const auto& ec = w.economy[sb(p[11])];
            if (ec.frigate_inbound == 0 && ec.starport_purchase_lock == 0)                           // 0x45a200.c:4 +0x262a4
                order(w, origorders::pack_param(sb(p[11]), static_cast<uint8_t>(OrderType::StarportPick), static_cast<int8_t>(p[12])));
            return true;
        }
        case 0x68: {  // 0x45a2b0(side): +0x262a4 lock, StarportPurchase (0x2b)
            auto& ec = w.economy[sb(p[11])];
            if (ec.starport_purchase_lock == 0) {
                ec.starport_purchase_lock = 1;
                order(w, origorders::pack_none(sb(p[11]), static_cast<uint8_t>(OrderType::StarportPurchase)));
            }
            return true;
        }
        case 0x6b: {  // 0x8eead0(side, deploy): +0x26608 = 1, UpgradeCancel (0x2e) of the slot type +0x265f8
            auto& ec = w.economy[sb(p[11])];
            if (p[14] != 0) ec.upgrade_paused = true;
            const int t = ec.upgrading_group >= 0 ? origprod::orig_46c450_my_building(w, gd, sb(p[11]), ec.upgrading_group) : -1;
            order(w, origorders::pack_param(sb(p[11]), static_cast<uint8_t>(OrderType::UpgradeCancel), static_cast<int8_t>(t)));
            return true;
        }
        // ---- variables 0x79..0x9c ----
        case 0x79:  // 0x8eeb70(dst = side2, base = allegiance, index var = deploy): dst = var[base + var[index]]
            orig_8e7700_var_set(w, p[12], var(w, p[13] + var(w, p[14])));
            return true;
        case 0x7c: return true;   // 0x8eec90 variable dump to the HUD (debug) [n/a]
        case 0x7d: {  // 0x8eed80(var = side2, a = value, b = *(+0x30)): var = a + rand % (b - a + 1), a <= b
            int32_t a = p[15], b = rd32(E(w, ev) + 0x30);
            if (b < a) std::swap(a, b);                                                              // disasm 0x8eed8f-0x8eed97
            const int32_t r = static_cast<int32_t>(w.sim_rand());
            const int32_t m = (b - a) + 1;
            orig_8e7700_var_set(w, p[12], (m != 0 ? r % m : 0) + a);
            return true;
        }
        case 0x7e: {  // 0x8eedc0(x, y, x2, y2, var = side2): (var, var + 1) = random square of the rectangle
            const int32_t r1 = static_cast<int32_t>(w.sim_rand());
            const int32_t m1 = (p[3] - p[2]) + 1;
            orig_8e7700_var_set(w, p[12], (m1 != 0 ? r1 % m1 : 0) + p[2]);
            const int32_t r2 = static_cast<int32_t>(w.sim_rand());
            const int32_t m2 = (p[7] - p[6]) + 1;
            orig_8e7700_var_set(w, p[12] + 1, (m2 != 0 ? r2 % m2 : 0) + p[6]);
            return true;
        }
        case 0x7f: case 0x80: case 0x81: {  // 0x8eee30 / 0x8eeef0 / 0x8eefd0(ev, n, var, random, index var, list +0x2f)
            const int n = p[10];
            int32_t i;
            if (p[13] == 0) i = var(w, p[14]);                                                      // logged when out of range
            else i = n != 0 ? static_cast<int32_t>(w.sim_rand()) % n : 0;
            const int w8 = p[0] == 0x7f ? 1 : p[0] == 0x80 ? 2 : 4;
            for (int k = 0; k < w8; ++k) orig_8e7700_var_set(w, p[12] + k, ev_byte(w, ev, 0x2f + 1 + i * w8 + k));
            return true;
        }
        case 0x82: case 0x83: case 0x84: case 0x85: case 0x86: case 0x87: case 0x88:   // 0x8ef0e0(var): var += 1
            orig_8e7700_var_set(w, p[10], var(w, p[10]) + 1);
            return true;
        case 0x89: case 0x8a: {  // 0x8ef110 / 0x8ef160(var, x, y): var += spice amount / ground damage of the tile
            const MapTile* t = tile_at(w, p[2], p[6]);
            const int32_t add = !t ? 0 : p[0] == 0x89 ? static_cast<int32_t>((t->oflags >> 0x14) & 7u) : t->tile_damage;
            orig_8e7700_var_set(w, p[10], var(w, p[10]) + add);
            return true;
        }
        case 0x8c: case 0x8d: case 0x8e: case 0x8f: {  // 0x8ef1b0(side, size, offset, index var, dst): object slot read
            const int32_t idx = var(w, p[13]);
            const Obj o = obj_at(w, sb(p[11]), idx);
            int32_t v = 0;
            if (o.kind == 1) { UnitEntity& u = w.mission.units[static_cast<size_t>(o.i)]; v = orig_8fbef0_raw_read(ubyte(u), static_cast<uint32_t>(p[10]), p[12]); }
            else if (o.kind == 2) { const BuildingEntity& b = w.mission.buildings[static_cast<size_t>(o.i)];
                                    v = orig_8fbef0_raw_read([&](int q) { return bldg_byte(w, b, q); }, static_cast<uint32_t>(p[10]), p[12]); }
            orig_8e7700_var_set(w, p[14], v);                                                       // [bridge] bullet / explosion slots read 0
            return true;
        }
        case 0x90: {  // 0x8ef220(size, offset, slot var, dst): crate slot read
            const int k = var(w, p[13]);
            uint8_t s[8]; int32_t tm = 0; crate_slot(w, k, s, &tm);
            auto get = [&](int o) -> uint8_t {
                if (o >= 0 && o < 8) return s[o];
                if (o >= 8 && o < 12) return static_cast<uint8_t>(static_cast<uint32_t>(tm) >> (8 * (o - 8)));
                return 0;
            };
            orig_8e7700_var_set(w, p[14], orig_8fbef0_raw_read(get, static_cast<uint32_t>(p[10]), p[12]));
            return true;
        }
        case 0x91: {  // 0x8ef270(size, offset, xy var, dst): tile read at (var, var + 1)
            const MapTile* t = tile_at(w, var(w, p[13]), var(w, p[13] + 1));
            static const MapTile kNone{};
            const MapTile& tl = t ? *t : kNone;
            orig_8e7700_var_set(w, p[14], orig_8fbef0_raw_read([&](int o) { return tile_byte(tl, o); }, static_cast<uint32_t>(p[10]), p[12]));
            return true;
        }
        case 0x93: {  // 0x8ef330(side, size, dst, offset = value): CAI record read
            const auto& ca = w.cai[sb(p[11])];
            orig_8e7700_var_set(w, p[14], orig_8fbef0_raw_read([&](int o) -> uint8_t {
                return (o >= 0 && o < static_cast<int>(OrigAI::kSize)) ? ca.m[static_cast<size_t>(o)] : 0; }, static_cast<uint32_t>(p[10]), p[15]));
            return true;
        }
        case 0x96: case 0x97: {  // 0x8ef3d0 / 0x8ef410(size, offset, template = allegiance, dst): template read
            const uint32_t t = static_cast<uint32_t>(p[13]);
            auto get = [&](int o) -> uint8_t { return p[0] == 0x96 ? ut_b(gd, t, o) : bt_b(gd, t, o); };
            orig_8e7700_var_set(w, p[14], orig_8fbef0_raw_read(get, static_cast<uint32_t>(p[10]), p[12]));
            return true;
        }
        default:
            return false;
    }
}

}  // namespace

void spice_burst_8eaa40(GameWorld& w, const GameData& gd, int32_t x, int32_t y, int32_t r, int32_t shape, bool rnd) {
    orig_8eaa40_spice(w, gd, x, y, r, shape, rnd);
}

namespace {

void dispatch(GameWorld& w, const GameData& gd, AudioEngine* audio, P& p) {
    const int ev = p[1];
    const uint8_t ps = w.player_side();
    switch (p[0]) {
        case 0: case 1: {   // 0x8e8d70(x, y, side, n, side2 = tag, deploy, delay = value, mode 1 / 2, units)
            std::vector<uint8_t> units;
            const int n = std::clamp(p[10], 0, 44);   // record unit list +0x262f4 (45 bytes incl. 0xff)
            for (int k = 0; k < n; ++k) units.push_back(ev_byte(w, ev, 0x2f + k));
            origair::orig_8e8d70_add_delivery(w, gd, sb(p[11]), static_cast<uint8_t>(p[2]), static_cast<uint8_t>(p[6]),
                                              units, static_cast<uint8_t>(p[12]), static_cast<uint8_t>(p[14]), p[15],
                                              p[0] == 0 ? 1 : 2);
            break;
        }
        case 2: {   // 0x8e8f70(side, side2, allegiance, deploy != 0)
            const uint8_t a = sb(p[11]), b = sb(p[12]);
            const uint32_t al = static_cast<uint32_t>(p[13]);
            const bool drop = (al & 0xfffffffdu) == 0;                    // .c:7 friendly (0) or neutral (2)
            w.mission.diplomacy[a][b] = static_cast<uint8_t>(al);
            if (drop) origorders::orig_46eb00_drop_targets(w, a, b);
            if (p[14] != 0) {
                w.mission.diplomacy[b][a] = static_cast<uint8_t>(al);
                if (drop) origorders::orig_46eb00_drop_targets(w, b, a);
            }
            break;
        }
        case 3: origorders::orig_46e6b0_destroy_side(w, gd, audio, sb(p[11])); break;   // 0x46e6b0
        case 4: w.cai[sb(p[11])].set_u8(origai::off::kBerserk, 1); break;               // DAT_004f4136 + side * 0x1db8
        case 5: {   // 0x8e9000(value, allegiance != 0, deploy != 0, x, y) [presentation]
            if (!audio) break;
            // disasm 0x8e9000-0x8e9071: deploy -> 0x46f540(value, x, y); else allegiance -> 0x46f420(0) (end the
            // ch0 sample), then 0x46f820(value, 1, 0, allegiance != 0)
            const std::string sname = gd.get_sample_name(p[15]);
            if (sname.empty()) break;
            if (p[14] != 0) {
                w.play_sfx_at(audio, sname, p[2] * 32 + 16, p[6] * 32 + 16);
                break;
            }
            if (p[13] != 0) audio->stop_channel(0);
            audio->play_sample(sname, true, 0, p[13] != 0 ? 1 : 0);
            break;
        }
        case 6: {   // CAI +0x1d2c = 0x8fb3f0(+0x1d2c, value, allegiance)
            auto& ca = w.cai[sb(p[11])];
            ca.set_u32(origai::off::kBuildRate, static_cast<uint32_t>(orig_8fb3f0_op(w, ca.i32(origai::off::kBuildRate), p[15], p[13])));
            break;
        }
        case 7: {   // CAI +0xf14 (attack building rate)
            auto& ca = w.cai[sb(p[11])];
            ca.set_u32(0xf14, static_cast<uint32_t>(orig_8fb3f0_op(w, ca.i32(0xf14), p[15], p[13])));
            break;
        }
        case 8: {   // 0x8e9070(side, op, value)
            auto& ec = w.economy[sb(p[11])];
            int32_t tot = ec.spice + ec.spice_drip + ec.cash + ec.cash_drip;
            const int32_t nv = orig_8fb3f0_op(w, tot, p[15], p[13]);
            if (tot - nv <= tot) tot = tot - nv;                          // .c:10-12
            if (tot < 1) { ec.cash_drip -= tot; break; }
            const int32_t sp = ec.spice_drip + ec.spice;
            if (tot < sp) { ec.spice_drip -= tot; break; }
            ec.spice_drip = -ec.spice;
            ec.cash_drip += sp - tot;
            break;
        }
        case 9: {   // 0x8e9110(side, op, deploy != 0, value)
            const uint8_t s = sb(p[11]);
            w.mission.side_tech[s] = static_cast<uint8_t>(orig_8fb3f0_op(w, static_cast<int8_t>(w.mission.side_tech[s]), p[15], p[13]));
            if (p[14] != 0) {   // 0x46be50 [bridge] our prerequisite / list refresh
                w.validate_side_queues_and_prereqs(s, gd);
                if (s == ps) w.refresh_viewer_sidebar_lists(gd);
            }
            break;
        }
        case 10: if (!lose_flag(w)) set_win(w, audio); break;            // DAT_006b8278 == 0 -> 6b8274 = 1
        case 11: if (!win_flag(w)) set_lose(w, audio); break;
        case 12: {  // 0x8e9170(side, allegiance, deploy != 0)
            const uint32_t a = static_cast<uint32_t>(p[13]);
            if (a & 2u) w.cai[w.player_side()].set_u8(origai::off::kActive, 1);
            w.mission.player_side = static_cast<uint8_t>(p[11]);
            if (p[14] != 0) {   // 0x49f4d0(side) [bridge] our viewer shroud rebuild
                w.reveal_all_for_side0(gd);
            }
            if (a & 1u) w.cai[w.player_side()].set_u8(origai::off::kActive, 0);
            // DAT_005178ac / DAT_0051647c = 1, CSide +0x245b4 = 0xffff: UI refresh flags [presentation]
            w.deselect_all();
            w.rebuild_viewer_shroud();
            w.refresh_buildable_lists(gd);
            break;
        }
        case 13: {  // 0x8e9200: all tiles local shroud = 1, then 0x49f4d0(local side) [presentation]
            for (auto& t : w.mission.tiles) t.shroud = 1;
            w.reveal_all_for_side0(gd);
            break;
        }
        case 14: {  // 0x8e92b0(x, y, radius): 0 -> 0x44c480 whole map, else 0x44e3b0 [presentation]
            if (p[10] == 0) {
                for (auto& t : w.mission.tiles) t.shroud = 0;
            } else {
                w.reveal_shroud_circle(p[2], p[6], p[10], gd);
            }
            break;
        }
        case 15: w.mission.mission_timer = orig_8fb3f0_op(w, w.mission.mission_timer, p[15], p[13]); break;   // DAT_006b8270
        case 16: w.mission.mission_timer = -1; break;
        case 17: {  // 0x8e9a30 -> 0x8e9400 text + 0x8d7f60 HUD line [presentation]
            const int32_t mid = rd32(E(w, ev) + 0x44);
            std::string txt;
            auto it = w.mission.custom_text.find(mid);
            if (it != w.mission.custom_text.end()) txt = it->second;
            else if (mid >= 0) txt = gd.get_text_by_id(static_cast<uint32_t>(mid));
            if (txt.empty()) break;
            w.add_hud_message(txt, p[15] > 0 ? p[15] : 400);
            if (audio) {
                // 0x8e9a30.c:14-30: 0 -> 0x46f820(S_CHATMSG, 1, 0, 0); 2 -> 0x46f820(sample, 1, 0, 0);
                // 3 -> 0x46f420(0) then 0x46f820(sample, 1, 0, 1)
                if (p[13] == 0) {
                    const std::string wav = gd.get_sample_wav(gd.get_sample_id("S_CHATMSG"));
                    if (!wav.empty()) audio->play_sample(wav, true);
                } else if (p[13] == 2 || p[13] == 3) {
                    const int32_t sid = rd32(E(w, ev) + 0x30);
                    const std::string sname = gd.get_sample_name(sid);
                    if (p[13] == 3) audio->stop_channel(0);
                    if (!sname.empty()) audio->play_sample(sname, true, 0, p[13] == 3 ? 1 : 0);
                }
            }
            break;
        }
        case 18: ev18_add_units(w, gd, ev, p); break;
        case 19: {  // DAT_009b6128[side * 7] = value: condition[side] +0x08
            if (p[11] >= 0 && p[11] < kMaxConds) wr32(C(w, static_cast<uint32_t>(p[11])) + 8, p[15]);
            break;
        }
        case 20: {  // 0x8e9c40(deploy, value): enable (0) / disable event `value`
            uint8_t* e = E(w, p[15]);
            if (p[14] == 0) e[0x2e] &= 0xfdu; else e[0x2e] |= 2u;
            break;
        }
        case 21: if (audio) audio->play_combat_music({}); break;          // 0x8e9c80 [presentation]
        case 23: ev23_add_unit(w, gd, ev, p); break;
        case 28: {  // 0x8ea8c0(x, y, x2, y2, side, value)
            if (p[15] != 0) {   // disasm 0x8ea994-0x8ea9e2: 0x456210(side, MyVersionOfBuilding(DAT_006d60e5, 0), x, y, 0, value)
                concrete_456210(w, static_cast<uint8_t>(p[11]), p[2] & 0xff, p[6] & 0xff, static_cast<uint32_t>(p[15]));
                break;
            }
            for (int y = p[6]; y <= p[7]; ++y) {
                for (int x = p[2]; x <= p[3]; ++x) {
                    MapTile* t = const_cast<MapTile*>(tile_lin(w, x, y));
                    if (!t || (t->oflags & 0x8800u) != 0x8000u) continue;
                    t->oflags = (t->oflags & 0xfff1ffffu) | 0x800u | (static_cast<uint32_t>(p[11]) << 0x11);
                    const int32_t r = static_cast<int32_t>(w.sim_rand());
                    t->tile_index = static_cast<uint16_t>((r - (r / 3) * 3) * 0x14 + 0x28b);
                    t->has_concrete = true;                               // [bridge] our mirrors
                    t->flags = (t->flags & 0xfff1ffffu) | 0x800u | (static_cast<uint32_t>(p[11]) << 17);
                }
            }
            break;
        }
        case 30: w.screen_shake_ticks = static_cast<int16_t>(p[15]); break;   // DAT_005178d8 (u16)
        case 31:   // 0x8e3420.c:139 -> 0x8eb030(p[2], p[6], p[0xd], p[0xe]) [presentation: camera move + scroll lock]
            w.last_event_x = p[2] * 32 + 16;
            w.last_event_y = p[6] * 32 + 16;
            w.cam_jump_pending = true;
            w.cam_jump_p[0] = p[2]; w.cam_jump_p[1] = p[6]; w.cam_jump_p[2] = p[0xd]; w.cam_jump_p[3] = p[0xe];
            w.scroll_lock_tick = w.tick;   // 0x8eb030.c:44 DAT_009a0110 = DAT_005173f4
            break;
        case 36: {  // disasm 0x8e3595: tail jump 0x8ec900(value): condition[value] +0x1a = 0, +0x14 = tick
            // (0x8ec900 logs a type other than 2 / 3 / 11 and resets anyway, disasm 0x8ec930-0x8ec94d)
            if (p[15] >= 0 && p[15] < kMaxConds) {
                uint8_t* c = C(w, static_cast<uint32_t>(p[15]));
                c[0x1a] = 0;
                wr32(c + 0x14, static_cast<int32_t>(w.tick));
            }
            break;
        }
        case 39:    // 0x8ecb20(side2, allegiance, value, +0x30): message timer DAT_009a2c28[side2 * 0x1b] and
                    // 0x8e9400 [presentation]; no break after the call (disasm 0x8e3489 -> 0x8e348e): falls into 40
        case 40: {  // 0x8ecba0(side, mode = allegiance, value): move money between spice and cash
            auto& ec = w.economy[sb(p[11])];
            const int mode = p[13];
            int32_t v = p[15];
            const int32_t cap = w.get_storage_capacity(sb(p[11]), gd);    // +0x24258
            switch (mode) {
                case 0: v = ec.spice_drip + ec.spice; break;
                case 1: v = cap - (ec.spice_drip + ec.spice); break;
                case 3: case 5: break;
                case 2: v = ec.cash_drip + ec.cash; break;
                case 4: { const int32_t room = cap - (ec.spice_drip + ec.spice); if (room < v) v = room; break; }
                default: return;
            }
            const uint32_t bit = 1u << (static_cast<uint32_t>(mode) & 0x1f);
            if (bit & 0x36u) {   // modes 1, 2, 4, 5: cash -> spice
                const int32_t cd = ec.cash_drip;
                int32_t a = (v <= cd) ? v : cd;
                if (a < 0) a = 0;
                ec.cash_drip = cd - a;
                const int32_t c0 = ec.cash;
                ec.spice_drip += a;
                int32_t b = v - a;
                if (c0 < v - a) b = c0;
                const int32_t ns = ec.spice + b;
                ec.spice = (ns <= cap) ? ns : cap;
                ec.cash = c0 - b;
            } else if (bit & 9u) {   // modes 0, 3: spice -> cash
                const int32_t sd = ec.spice_drip;
                const int32_t a = (v <= sd) ? v : sd;
                ec.spice_drip = sd - a;
                const int32_t s0 = ec.spice;
                ec.cash_drip += a;
                int32_t b = v - a;
                if (s0 < v - a) b = s0;
                ec.cash += b;
                ec.spice = s0 - b;
            }
            break;
        }
        case 42: {  // 0x8e3420.c:183-191: stock +0x24358[side2] = 0x8fb3f0(stock, value, op) (raw store)
            const int t = p[12];
            auto& ec = w.economy[sb(p[11])];
            if (t >= 0 && t < 60)
                ec.starport_stock[static_cast<size_t>(t)] = orig_8fb3f0_op(w, ec.starport_stock[static_cast<size_t>(t)], p[15], p[13]);   // dword
            break;
        }
        case 43: {  // 0x8ecdf0(side, side2, op, deploy != 0, value): price
            const int t = p[12];
            auto& ec = w.economy[sb(p[11])];
            if (t < 0 || t >= 60) break;
            int32_t& pr = ec.starport_prices[static_cast<size_t>(t)];
            if (p[14] != 0) {                                             // reset to UnitTemplate +0x1c
                pr = (static_cast<size_t>(t) < gd.units.size()) ? gd.units[static_cast<size_t>(t)].cost : 0;
                break;
            }
            const int32_t r = orig_8fb3f0_op(w, pr, p[15], p[13]);
            pr = (0 < r) ? orig_8fb3f0_op(w, pr, p[15], p[13]) : 0;      // .c:12-15 (ops 19..24 draw twice)
            break;
        }
        case 44: {  // CSide +0x262a8[num_units] = side2 (starport icon slot)
            if (p[10] >= 0 && p[10] < 8) w.economy[sb(p[11])].starport_icons[static_cast<size_t>(p[10])] = p[12];
            break;
        }
        case 45: case 47: case 48: case 49:
            // 0x8ece80 / 0x8ecf60 / 0x8ed020 debug dumps; 0x8ecfd0 raw write at an absolute address [n/a: no
            // memory image]. 46 (0x8ecf30, CAI record write) is in dispatch_9b.
            break;
        // ---- per-object actions (object = p[17], side = p[11]) ----
        case 0x32: {  // 0x8ed090(side, deploy != 0, idx): kill unit
            const int ui = origair::unit_by_index(w, sb(p[11]), static_cast<uint16_t>(p[17]));
            if (ui < 0) break;
            UnitEntity& u = w.mission.units[static_cast<size_t>(ui)];
            if (u.st == 0x11) break;
            if (p[14] == 0) { w.kill_unit(u, u.side, -1, false, gd, audio); break; }   // 0x49cde0(side, idx)
            // 0x8ed090.c:9-11 silent removal: state 0x11, +0x2f = 1, +0x32 = -1 (no KillUnit). [bridge] alive =
            // false is our "in state 0x11" (origcombat::is_dying); the countdown deletes it next update.
            u.alive = false;
            u.st = 0x11;
            u.corpse2f = 1;
            u.last_attacker_id = 0;
            break;
        }
        case 0x34: {  // 0x46d2e0(side, side2, idx, 0)
            const int ui = origair::unit_by_index(w, sb(p[11]), static_cast<uint16_t>(p[17]));
            if (ui >= 0) origstates::orig_46d2e0_change_owner(w, gd, ui, sb(p[12]), false);
            break;
        }
        case 0x38: {  // 0x8ed2c0(side, deploy != 0, idx): select unit (+0x19 = 1; deploy: +0x0f = 0)
            const int ui = origair::unit_by_index(w, sb(p[11]), static_cast<uint16_t>(p[17]));
            if (ui < 0) break;
            UnitEntity& u = w.mission.units[static_cast<size_t>(ui)];
            u.selected = true;
            if (p[14] != 0) u.sel0f = 0;
            break;
        }
        case 0x3c: {  // 0x8ed5c0(side, deploy != 0, idx): kill building
            const int bi = bldg_by_index(w, sb(p[11]), static_cast<uint16_t>(p[17]));
            if (bi < 0) break;
            BuildingEntity& b = w.mission.buildings[static_cast<size_t>(bi)];
            if (b.bst == 0x11) break;
            if (p[14] == 0) { w.kill_building(b, b.side, gd, audio); break; }   // 0x49ca10
            b.bst = 0x11;                                                 // 0x8ed5c0.c:9-11 silent removal
            b.death3b = 1;
            b.atk52_id = 0;
            break;
        }
        case 0x42: {  // 0x8ed820(side, deploy != 0, idx): select building
            const int bi = bldg_by_index(w, sb(p[11]), static_cast<uint16_t>(p[17]));
            if (bi < 0) break;
            BuildingEntity& b = w.mission.buildings[static_cast<size_t>(bi)];
            b.selected = true;
            if (p[14] != 0) b.sel0f = 0;
            break;
        }
        // ---- order events 0x50..0x6c: the client packers, then the selection restore ----
        case 0x50: order(w, origorders::pack_459450_move(w, sb(p[11]), static_cast<uint8_t>(p[2]), static_cast<uint8_t>(p[6])));
                   restore_unit_sel(w, p[11], p[14] != 0); break;
        case 0x51: order(w, origorders::pack_459540_harvester_return(w, sb(p[11]), bldg_id_of(w, sb(p[11]), static_cast<int16_t>(p[17]))));
                   restore_unit_sel(w, p[11], p[14] != 0); break;
        case 0x52: order(w, origorders::pack_4595e0_repair_selected(w, gd, sb(p[11]), bldg_id_of(w, sb(p[11]), static_cast<int16_t>(p[17]))));
                   restore_unit_sel(w, p[11], p[14] != 0); break;
        case 0x53: order(w, origorders::pack_459690_repair_one(sb(p[11]), unit_id_of(w, sb(p[11]), static_cast<int16_t>(p[17])))); break;
        case 0x54: order(w, origorders::pack_4596f0_attack_unit(w, gd, sb(p[12]), unit_id_of(w, sb(p[11]), static_cast<int16_t>(p[17]))));
                   restore_unit_sel(w, p[12], p[14] != 0); break;
        case 0x55: order(w, origorders::pack_459800_attack_building(w, gd, sb(p[12]), bldg_id_of(w, sb(p[11]), static_cast<int16_t>(p[17]))));
                   restore_unit_sel(w, p[12], p[14] != 0); break;
        case 0x56: order(w, origorders::pack_4598d0_attack_tile(w, gd, sb(p[11]), static_cast<int16_t>(p[2]), static_cast<int16_t>(p[6])));
                   restore_unit_sel(w, p[11], p[14] != 0); break;
        case 0x57: order(w, origorders::pack_459980_guard(w, gd, sb(p[11]))); restore_unit_sel(w, p[11], p[14] != 0); break;
        case 0x58: order(w, origorders::pack_459a20_scatter(w, sb(p[11]))); restore_unit_sel(w, p[11], p[14] != 0); break;
        case 0x5a: order(w, origorders::pack_param(sb(p[11]), static_cast<uint8_t>(OrderType::UnitDeploy),
                                                   unit_id_of(w, sb(p[11]), static_cast<int16_t>(p[17])))); break;   // 0x45a3f0
        case 0x5b: order(w, origorders::pack_459d20_bldg_attack_unit(w, gd, sb(p[12]), unit_id_of(w, sb(p[11]), static_cast<int16_t>(p[17]))));
                   restore_bldg_sel(w, p[11], p[14] != 0); break;
        case 0x5c: order(w, origorders::pack_459de0_bldg_attack_bldg(w, gd, sb(p[12]), bldg_id_of(w, sb(p[11]), static_cast<int16_t>(p[17]))));
                   restore_bldg_sel(w, p[11], p[14] != 0); break;
        case 0x5e: order(w, origorders::pack_param(sb(p[11]), static_cast<uint8_t>(OrderType::ToggleBldgRepair),
                                                   bldg_id_of(w, sb(p[11]), static_cast<int16_t>(p[17])))); break;   // 0x45a150
        case 0x5f: order(w, origorders::pack_param(sb(p[11]), static_cast<uint8_t>(OrderType::SellBuilding),
                                                   bldg_id_of(w, sb(p[11]), static_cast<int16_t>(p[17])))); break;   // 0x45a1a0
        case 0x60: {  // 0x459c40(side): unit Stop + building Stop
            SimOrder us{}, bs{};
            origorders::pack_459c40_stop(w, sb(p[11]), &us, &bs);
            order(w, us);
            order(w, bs);
            restore_unit_sel(w, p[11], p[14] != 0);
            restore_bldg_sel(w, p[11], p[14] != 0);
            break;
        }
        case 0x61: order(w, origorders::pack_param(sb(p[11]), static_cast<uint8_t>(OrderType::BuildBldgPick), static_cast<int8_t>(p[12]))); break;   // 0x459f30
        case 100:  order(w, origorders::pack_param(sb(p[11]), static_cast<uint8_t>(OrderType::BuildUnitPick), static_cast<int8_t>(p[12]))); break;   // 0x45a0b0
        case 0x67: order(w, origorders::pack_param(sb(p[11]), static_cast<uint8_t>(OrderType::StarportUnpick), static_cast<int8_t>(p[12]))); break;  // 0x45a260
        case 0x69: order(w, origorders::pack_none(sb(p[11]), static_cast<uint8_t>(OrderType::StarportCancel))); break;   // 0x45a310 (0x2c)
        case 0x6a: order(w, origorders::pack_param(sb(p[11]), static_cast<uint8_t>(OrderType::UpgradePick), static_cast<int8_t>(p[12]))); break;    // 0x45a350
        case 0x6c: order(w, origorders::pack_45a440_special(sb(p[11]), static_cast<int8_t>(p[12]), static_cast<int8_t>(p[2]), static_cast<int8_t>(p[6]))); break;
        // ---- variables ----
        case 0x78: {  // 0x8eeb10(var = num_units, indexed = side2 != 0, index var = allegiance, op = deploy, value)
            int32_t v = p[10];
            if (p[12] != 0) v += var(w, p[13]);                           // disasm 0x8eeb16-0x8eeb35
            orig_8e7700_var_set(w, v, orig_8fb3f0_op(w, var(w, v), p[15], p[14]));   // 0x8eeb3a-0x8eeb5d (op edi = deploy)
            break;
        }
        // ---- blocks ----
        case 0xe9: case 0xea: break;
        case 0xeb: {  // 0x8f11e0(ev, value): run callable block `value` (type 0xe9), mode 1
            if (ev_type(w, p[15]) == 0xe9) orig_8e7170_run_block(w, gd, audio, p[15], 1);
            break;
        }
        case 0xec: w.evs.exit_flag = 1; break;
        case 0xed: {  // 0x8f1230(ev, kind = num_units, a = side2 var, b = allegiance var, filter +0x30)
            int cur = ev, kind = p[10];
            int32_t va = p[12], vb = p[13];
            for (;;) {
                const int el = w.evs.else_link[static_cast<size_t>(cur) & 0x3ffu];
                const int32_t a = var(w, va), b = var(w, vb);
                const uint8_t* f = E(w, cur) + 0x30;
                bool c = false;
                switch (kind) {   // jump table 0x902a94
                    case 0: c = orig_8f0ec0_expr(w, f) != 0; break;
                    case 1: { const int ui = origair::unit_by_index(w, sb(a), static_cast<uint16_t>(b));
                              c = ui >= 0 && filter_unit(w, gd, f, w.mission.units[static_cast<size_t>(ui)], a); break; }
                    case 2: { const int bi = bldg_by_index(w, sb(a), static_cast<uint16_t>(b));
                              c = bi >= 0 && filter_bldg(w, gd, f, w.mission.buildings[static_cast<size_t>(bi)], a); break; }
                    case 3: c = b >= 0 && static_cast<size_t>(b) < w.projectiles.size() && filter_bullet(w, gd, f, w.projectiles[static_cast<size_t>(b)]); break;   // [bridge] list index
                    case 4: c = b >= 0 && static_cast<size_t>(b) < w.explosions.size() && filter_explosion(w, gd, f, w.explosions[static_cast<size_t>(b)]); break;
                    case 5: c = filter_crate(w, gd, f, b); break;
                    case 6: c = filter_tile(w, gd, f, a, b); break;
                    case 7: c = filter_side(w, gd, f, b); break;
                    case 8: c = filter_unit_type(w, gd, f, b); break;   // 0x8f2870
                    case 9: c = filter_bldg_type(w, gd, f, b); break;   // 0x8f2c50
                    default: c = false; break;
                }
                if (c) {   // disasm 0x8f1350-0x8f1385
                    const int end = (el == -1) ? w.evs.next[static_cast<size_t>(cur) & 0x3ffu] - 1 : el;
                    orig_8e5da0_run(w, gd, audio, cur + 1, end, 2);
                    return;
                }
                if (el == -1) return;                                     // 0x8f12a8
                const uint8_t* e = E(w, el);
                if (e[0x0d] != 0xee) {                                    // 0x8f12c1
                    if (e[0x0d] != 0xef) return;
                    orig_8e5da0_run(w, gd, audio, el + 1, w.evs.next[static_cast<size_t>(el) & 0x3ffu] - 1, 2);   // 0x8f14e2
                    return;
                }
                kind = ind(w, e[0x20], 1, e[0x0e]);                        // 0x8f12c7-0x8f1323
                va = ind(w, e[0x20], 2, e[0x10]);
                vb = ind(w, e[0x20], 3, e[0x11]);
                cur = el;
            }
        }
        case 0xee: case 0xef: break;   // "Invalid ELSE IF / ELSE event"
        case 0xf0: {  // 0x8f1510(ev, filter): while
            int guard = 0;
            for (;;) {
                if (orig_8f0ec0_expr(w, E(w, ev) + 0x30) == 0) return;
                if (0xffff < guard) return;   // original: logs "Infinite loop detected" and loops on [modern guard]
                ++guard;
                orig_8e7170_run_block(w, gd, audio, ev, 3);
                if (w.evs.break_flag != 0) break;
            }
            --w.evs.break_flag;
            break;
        }
        case 0xf1: {  // 0x8f1580(ev, var = side2, from = value, to = *(+0x30))
            int32_t v = p[15];
            const int32_t to = rd32(E(w, ev) + 0x30);
            for (int round = 0;; ++round) {
                if (to < v) return;
                if (round >= kMaxScriptLoop) return;   // [modern guard] see orig_8e7170_run_block
                orig_8e7700_var_set(w, p[12], v);
                orig_8e7170_run_block(w, gd, audio, ev, 3);
                if (w.evs.break_flag != 0) break;
                v = static_cast<int32_t>(static_cast<uint32_t>(v) + 1u);   // wraps like the original's inc
                w.evs.break_flag = 0;
            }
            --w.evs.break_flag;
            break;
        }
        case 0xf2: {  // 0x8f15e0(ev, x, y, x2, y2, var = side2): (var, var + 1) over a rectangle
            int rounds = 0;   // [modern guard] see orig_8e7170_run_block
            for (int64_t y = p[6]; y <= p[7]; ++y) {
                for (int64_t x = p[2]; x <= p[3]; ++x) {
                    if (++rounds > kMaxScriptLoop) return;
                    orig_8e7700_var_set(w, p[12], static_cast<int32_t>(x));
                    orig_8e7700_var_set(w, p[12] + 1, static_cast<int32_t>(y));
                    orig_8e7170_run_block(w, gd, audio, ev, 3);
                    if (w.evs.break_flag != 0) { --w.evs.break_flag; break; }
                }
            }
            break;
        }
        case 0xf3: {  // 0x8f1670(ev, n, var, list +0x2f): bytes
            for (int k = 0; k < std::min(p[10], kMaxScriptLoop); ++k) {   // [modern guard]
                orig_8e7700_var_set(w, p[12], ev_byte(w, ev, 0x2f + k));
                orig_8e7170_run_block(w, gd, audio, ev, 3);
                if (w.evs.break_flag != 0) { --w.evs.break_flag; return; }
            }
            break;
        }
        case 0xf4: {  // 0x8f16d0: byte pairs from +0x30
            for (int k = 0; k < std::min(p[10], kMaxScriptLoop); ++k) {   // [modern guard]
                orig_8e7700_var_set(w, p[12], ev_byte(w, ev, 0x30 + 2 * k));
                orig_8e7700_var_set(w, p[12] + 1, ev_byte(w, ev, 0x31 + 2 * k));
                orig_8e7170_run_block(w, gd, audio, ev, 3);
                if (w.evs.break_flag != 0) { --w.evs.break_flag; return; }
            }
            break;
        }
        case 0xf5: {  // 0x8f1760: byte quads from +0x30
            for (int k = 0; k < std::min(p[10], kMaxScriptLoop); ++k) {   // [modern guard]
                for (int j = 0; j < 4; ++j) orig_8e7700_var_set(w, p[12] + j, ev_byte(w, ev, 0x30 + 4 * k + j));
                orig_8e7170_run_block(w, gd, audio, ev, 3);
                if (w.evs.break_flag != 0) { --w.evs.break_flag; return; }
            }
            break;
        }
        case 0xf6: case 0xf7: case 0xf8: case 0xf9:   // 0x8f1820(ev, var nu = side, var side2 = object)
            orig_8e7700_var_set(w, p[10], p[11]);
            orig_8e7700_var_set(w, p[12], p[17]);
            orig_8e7170_run_block(w, gd, audio, ev, 3);
            break;
        case 0xfa: case 0xfc:                         // 0x8f1870(ev, var nu = object)
            orig_8e7700_var_set(w, p[10], p[17]);
            orig_8e7170_run_block(w, gd, audio, ev, 3);
            break;
        case 0xfb:                                    // 0x8f18b0(ev, var nu, x, y)
            orig_8e7700_var_set(w, p[10], p[2]);
            orig_8e7700_var_set(w, p[10] + 1, p[6]);
            orig_8e7170_run_block(w, gd, audio, ev, 3);
            break;
        case 0xfd: w.evs.break_flag = 1; break;
        case 0xfe: w.evs.continue_flag = 1; break;
        case 0xff: break;   // "Invalid END event"
        default:
            if (dispatch_9b(w, gd, audio, p)) break;
            if (dispatch_9c(w, gd, audio, p)) break;
            // Every jump-table entry of 0x901f04 is ported (roadmap 9c: dispatch_9c); n/a there: 0x4f (debug dump),
            // 0x92 / 0x94 (raw CSide / absolute memory), 0xb8..0xbd (mouse / keys / sidebar of one machine).
            // The default entry 0x8e51b7 logs "Unknown event type".
            break;
    }
}

}  // namespace


// ---------------------------------------------------------------------------------------------
// 0x8e51e0
// ---------------------------------------------------------------------------------------------
void orig_8e51e0_execute(GameWorld& w, const GameData& gd, AudioEngine* audio, int ev) {
    uint8_t* e = E(w, ev);
    uint8_t flags = e[0x2e];
    const uint8_t t = e[0x0d];
    if (flags & 2u) return;                                               // .c:49-51 blocked
    if (flags & 1u) { flags |= 2u; e[0x2e] = flags; }                     // .c:52-55 once
    ++w.evs.stat_executed;                                                // [diagnostics] not simulation state
    P p;
    const uint8_t cm = e[0x1f], fm = e[0x20];
    p[0] = t;
    p[1] = ev;
    p[2] = (cm & 0x01) ? var(w, e[0]) : e[0];                             // .c:58-89
    p[6] = (cm & 0x02) ? var(w, e[4]) : e[4];
    p[3] = (cm & 0x04) ? var(w, e[1]) : e[1];
    p[7] = (cm & 0x08) ? var(w, e[5]) : e[5];
    p[4] = (cm & 0x10) ? var(w, e[2]) : e[2];
    p[8] = (cm & 0x20) ? var(w, e[6]) : e[6];
    p[5] = (cm & 0x40) ? var(w, e[3]) : e[3];
    p[9] = (cm & 0x80) ? var(w, e[7]) : e[7];
    p[10] = (fm & 0x02) ? var(w, e[0x0e]) : e[0x0e];                      // .c:90-113
    p[11] = (fm & 0x01) ? var(w, e[0x0f]) : e[0x0f];
    p[12] = (fm & 0x04) ? var(w, e[0x10]) : e[0x10];
    p[13] = (fm & 0x08) ? var(w, e[0x11]) : e[0x11];
    p[14] = (fm & 0x10) ? var(w, e[0x12]) : e[0x12];
    p[15] = (fm & 0x20) ? var(w, rd32(e + 8)) : rd32(e + 8);
    p[16] = 0x2f;                                                         // .c:114 pointer to +0x2f
    const uint32_t skip_raw = e[0x2d];
    uint32_t skip = (flags & 0x10u) ? static_cast<uint32_t>(var(w, static_cast<int32_t>(skip_raw))) : skip_raw;   // .c:115-119
    int32_t limit = static_cast<int8_t>(e[0x2f]);
    if (flags & 0x20u) limit = var(w, limit);                             // .c:120-123
    const int32_t side0 = p[11];

    auto zero_count_var = [&]() { orig_8e7700_var_set(w, p[10], 0); };   // the 0x82..0x88 counters

    if (flags & 0x08u) {                                                  // .c:126-153 object from a variable
        const int32_t ov = var(w, static_cast<int32_t>(skip_raw));
        if (static_cast<uint32_t>(t - 0x4a) < 6) {
            p[2] = ov;
            p[6] = var(w, static_cast<int32_t>(skip_raw) + 1);
        } else {
            p[17] = ov;
            if (t == 0x38) save_unit_sel(w, side0);
            else if (t == 0x42) save_bldg_sel(w, side0);
        }
        dispatch(w, gd, audio, p);
        return;
    }
    auto& s = w.evs;
    int32_t count = 0;
    auto limit_hit = [&]() { return count == limit && limit != 0; };

    enum Group { kDirect, kUnits, kBldgs, kBullets, kExpl, kCrates, kTiles, kSides } g = kDirect;
    if (static_cast<uint32_t>(t - 0x32) < 10 || static_cast<uint8_t>(t + 0xad) < 2 || static_cast<uint8_t>(t + 0xa6) < 2 ||
        t == 0x82 || t == 0xf6) {                                         // .c:156-161
        if (t == 0x5b || t == 0x54) limit = 1;
        if (t == 0x82) zero_count_var();
        g = kUnits;
    } else if (static_cast<uint32_t>(t - 0x3c) < 8 || static_cast<uint8_t>(t + 0xaf) < 2 || t == 0x55 || t == 0x5c ||
               static_cast<uint8_t>(t + 0xa2) < 2 || t == 0x83 || t == 0xf7) {   // .c:165-180 / :327-339
        if (static_cast<uint32_t>(t - 0x51) < 2 || t == 0x55 || t == 0x5c) limit = 1;
        if (t == 0x83) zero_count_var();
        g = kBldgs;
    } else if (t == 0x44 || t == 0xf8 || t == 0x84) {
        if (t == 0x84) zero_count_var();
        g = kBullets;
    } else if (t == 0x45 || t == 0xf9 || t == 0x85) {
        if (t == 0x85) zero_count_var();
        g = kExpl;
    } else if (static_cast<uint32_t>(t - 0x46) < 4 || t == 0x86 || t == 0xfa) {
        if (t == 0x86) zero_count_var();
        g = kCrates;
    } else if (static_cast<uint32_t>(t - 0x4a) < 6 || t == 0x87 || static_cast<uint32_t>(t - 0x89) < 2 || t == 0xfb) {
        if (static_cast<uint8_t>(t + 0x77) < 2 || t == 0x87) zero_count_var();
        g = kTiles;
    } else if (t == 0xfc || t == 0x88) {
        if (t == 0x88) zero_count_var();
        g = kSides;
    }
    const uint8_t* f = e + 0x30;   // filter (local_2c + 1)
    switch (g) {
        case kDirect:
            dispatch(w, gd, audio, p);                                    // LAB_008e541c
            return;
        case kUnits: {                                                    // LAB_008e5461
            int32_t want = side0;
            for (int32_t sd = 0; sd < 8; ++sd) {
                if (!(want == sd || want == 8)) continue;
                p[11] = sd;
                if (t == 0x38) save_unit_sel(w, sd);
                // [bridge] the side list = our units of the side in vector order (tail = newest)
                std::vector<int> ids;
                for (const auto& u : w.mission.units) if (in_unit_list(u) && (u.side & 7u) == static_cast<uint32_t>(sd)) ids.push_back(u.id);
                for (int id : ids) {
                    const UnitEntity* u = w.find_unit(id);
                    if (!u) continue;
                    if (filter_unit(w, gd, f, *u, sd)) {
                        if (skip == 0) {
                            p[17] = static_cast<int16_t>(u->obj_index);
                            dispatch(w, gd, audio, p);
                            if (s.break_flag != 0) { --s.break_flag; want = -1; break; }
                            ++count;
                            s.break_flag = 0;
                        } else {
                            --skip;
                        }
                    }
                    if (limit_hit()) return;
                }
            }
            return;
        }
        case kBldgs: {                                                    // LAB_008e571c
            int32_t want = side0;
            for (int32_t sd = 0; sd < 8; ++sd) {
                if (!(want == sd || want == 8)) continue;
                p[11] = sd;
                if (t == 0x42) save_bldg_sel(w, sd);
                std::vector<int> ids;
                for (const auto& b : w.mission.buildings) if (b.alive && (b.side & 7u) == static_cast<uint32_t>(sd)) ids.push_back(b.id);
                for (int id : ids) {
                    const BuildingEntity* b = w.find_building(id);
                    if (!b) continue;
                    if (filter_bldg(w, gd, f, *b, sd)) {
                        if (skip == 0) {
                            p[17] = static_cast<int16_t>(b->obj_index);
                            dispatch(w, gd, audio, p);
                            if (s.break_flag != 0) { --s.break_flag; want = -1; break; }
                            ++count;
                        } else {
                            --skip;
                        }
                    }
                    if (limit_hit()) return;
                }
            }
            return;
        }
        case kBullets: case kExpl: {                                      // LAB_008e560e / LAB_008e5904
            // [bridge] side lists +0x18 / +0x20 = our projectiles / explosions of the side; p[17] = list
            // position (our bullets carry no +0x8c index).
            int32_t want = side0;
            for (int32_t sd = 0; sd < 8; ++sd) {
                if (!(want == sd || want == 8)) continue;
                p[11] = sd;
                const size_t n = (g == kBullets) ? w.projectiles.size() : w.explosions.size();
                for (size_t k = 0; k < n; ++k) {
                    bool pass;
                    if (g == kBullets) pass = (w.projectiles[k].side & 7u) == static_cast<uint32_t>(sd) && filter_bullet(w, gd, f, w.projectiles[k]);
                    else pass = (w.explosions[k].side & 7u) == static_cast<uint32_t>(sd) && filter_explosion(w, gd, f, w.explosions[k]);
                    if (pass) {
                        if (skip == 0) {
                            p[17] = static_cast<int32_t>(k);
                            dispatch(w, gd, audio, p);
                            if (s.break_flag != 0) { --s.break_flag; want = -1; break; }
                            ++count;
                        } else {
                            --skip;
                        }
                    }
                    if (limit_hit()) return;
                }
            }
            return;
        }
        case kCrates: {                                                   // LAB_008e5cb6: 30 slots
            for (int k = 0; k < 0x1e; ++k) {
                if (filter_crate(w, gd, f, k)) {
                    if (skip == 0) {
                        p[17] = k;
                        dispatch(w, gd, audio, p);
                        if (s.break_flag != 0) { --s.break_flag; return; }
                        ++count;
                    } else {
                        --skip;
                    }
                }
                if (limit_hit()) return;
            }
            return;
        }
        case kTiles: {                                                    // 0x8fb240 rectangle
            int x0, y0, x1, y1;
            orig_8fb240_rect(w, f, &x0, &y0, &x1, &y1);
            for (int y = y0; y <= y1; ++y) {
                for (int x = x0; x <= x1; ++x) {
                    if (filter_tile(w, gd, f, x, y)) {
                        if (skip == 0) {
                            p[2] = x;
                            p[6] = y;
                            dispatch(w, gd, audio, p);
                            if (s.break_flag != 0) { --s.break_flag; break; }
                            ++count;
                        } else {
                            --skip;
                        }
                    }
                    if (limit_hit()) return;
                }
            }
            return;
        }
        case kSides: {
            for (int sd = 0; sd < 8; ++sd) {
                if (filter_side(w, gd, f, sd)) {
                    if (skip == 0) {
                        p[17] = sd;
                        dispatch(w, gd, audio, p);
                        if (s.break_flag != 0) { --s.break_flag; return; }
                        ++count;
                    } else {
                        --skip;
                    }
                }
                if (limit_hit()) return;
            }
            return;
        }
    }
}

// ---------------------------------------------------------------------------------------------
// 0x8e6290
// ---------------------------------------------------------------------------------------------
void orig_8e6290_step(GameWorld& w, const GameData& gd, AudioEngine* audio) {
    auto& s = w.evs;
    // [test support] the record lists are fixed after a load; only tests replace mission.conditions /
    // mission.events afterwards, and then the run-time copy is made again as at mission start.
    if (s.ev.empty() || s.nev != std::min<size_t>(w.mission.events.size(), kMaxEvents) ||
        s.ncond != std::min<size_t>(w.mission.conditions.size(), kMaxConds)) {
        orig_8d5fb0_setup(w);
    }
    reserve_for_hooks(w);                                                 // [safety] see reserve_for_hooks
    const int rot = static_cast<int>(w.tick & 0xfu) >> 1;                 // .c:73
    orig_455290_side_check(w, gd, rot, static_cast<int>(w.tick & 1u));    // .c:74
    if (!w.is_multiplayer && !w.is_skirmish) {                            // .c:75 DAT_007984c4 / DAT_00797e34 != 1
        w.event_tick_roll = w.sim_rand();                                 // .c:76 DAT_009a3fa4
        for (uint32_t i = 0; i < s.ncond; ++i) s.cond_result[i] = eval_condition(w, gd, static_cast<int>(i));   // .c:77-314
        s.exit_flag = 0;                                                  // .c:316-318
        s.break_flag = 0;
        s.continue_flag = 0;
        orig_8e5da0_run(w, gd, audio, 0, static_cast<int>(s.nev), 0);     // .c:319
        return;
    }
    // .c:321-449 skirmish / multiplayer win-lose
    bool strong = false, hostile = false;
    uint8_t mask_and = 0xff;
    s.non_ai_alive = 0;
    for (int i = 0; i < 8; ++i) {
        const bool has_u = s.has_unit[i] != 0, has_b = s.has_bldg[i] != 0;
        bool check = false;
        if (s.unit_mask[i] == 0 || has_b) {
            strong = true;
            check = has_u || has_b;
        } else if (has_u) {
            mask_and &= static_cast<uint8_t>(~s.unit_mask[i]);
            check = true;
        }
        if (!check) continue;
        for (int j = 0; j < 8; ++j) {                                     // LAB_008e6518
            if (!(s.has_unit[j] || s.has_bldg[j])) continue;
            if (w.mission.diplomacy[i][j] != 0 || w.mission.diplomacy[j][i] != 0) hostile = true;
        }
        if (w.cai[i].u8(origai::off::kActive) == 0) s.non_ai_alive = 1;   // .c:419-421
    }
    if (!hostile) s.game_over = 1;                                        // .c:430-432
    const uint8_t ps = w.player_side();
    bool win = win_flag(w), lose = lose_flag(w);
    // modern multiplayer layer (kept): a spectator never loses on its own empty side
    const bool spectator = w.is_multiplayer && w.side_is_spectator[ps];
    if (s.has_unit[ps] == 0 && s.has_bldg[ps] == 0 && !spectator) {      // .c:433-437
        if (!win) lose = true;
    } else if (s.game_over && !lose) {                                    // .c:438-440
        win = true;
    }
    const bool crates_548048 = w.crates_enabled && gd.vars.number_of_crates != 0;   // [bridge] DAT_00548048
    if (!strong && s.game_over == 0 && !crates_548048 && (mask_and == 0xfd || mask_and == 0xfe)) {   // .c:441-449
        s.game_over = 1;
        if (static_cast<uint8_t>(rot) != ps) lose = true;
        else win = true;
    }
    if (w.is_multiplayer) {
        // Modern multiplayer layer (kept, CLAUDE.md rule 2): the match result is shown when the match ends
        // (no hostile pair left, the stalemate rule above, or an agreed draw); a side that is gone before
        // that is announced and ranked, as the old modern layer did.
        if (w.match_ended_draw) { set_win(w, audio); return; }
        for (uint8_t sd = 0; sd < 8; ++sd) {
            if (!w.side_active[sd] || w.side_is_spectator[sd] || w.side_defeated[sd]) continue;
            if (s.has_unit[sd] == 0 && s.has_bldg[sd] == 0) {
                w.side_defeated[sd] = true;
                w.side_finish_rank[sd] = (w.next_elimination_rank > 0) ? w.next_elimination_rank-- : 1u;
                const std::string nm = !w.side_names[sd].empty() ? w.side_names[sd]
                                       : (w.side_is_human[sd] ? ("Player " + std::to_string(sd + 1)) : "Computer");
                w.add_hud_message(nm + " has been defeated.", 400);
                if (sd == ps) w.play_eva_voice("MFAIL", audio);   // [presentation]
            }
        }
        if (s.game_over && w.outcome == MissionOutcome::Playing) {
            for (uint8_t sd = 0; sd < 8; ++sd)
                if (w.side_active[sd] && !w.side_is_spectator[sd] && !w.side_defeated[sd]) w.side_finish_rank[sd] = 0;
            const bool local_won = win && !lose && !spectator && !w.side_defeated[ps];
            if (local_won) set_win(w, audio); else set_lose(w, audio);
        }
        return;
    }
    if (win && !win_flag(w) && !lose_flag(w)) set_win(w, audio);
    else if (lose && !win_flag(w) && !lose_flag(w)) set_lose(w, audio);
}

// ---------------------------------------------------------------------------------------------
// CRC
// ---------------------------------------------------------------------------------------------
uint32_t sync_crc(const GameWorld& w) {
    uint32_t crc = 0xffffffffu;
    auto mix = [&](const void* d, size_t n) {
        const auto* b = static_cast<const uint8_t*>(d);
        for (size_t i = 0; i < n; ++i) {
            crc ^= b[i];
            for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
        }
    };
    const auto& s = w.evs;
    mix(s.cond.data(), sizeof(s.cond));
    for (uint32_t i = 0; i < s.nev && i < s.ev.size(); ++i) mix(s.ev[i].data(), 72);
    mix(&s.ncond, 4);
    mix(&s.nev, 4);
    mix(s.cond_result.data(), s.cond_result.size());
    mix(w.mission.mission_vars.data(), sizeof(w.mission.mission_vars));
    mix(s.var_prev.data(), sizeof(s.var_prev));
    mix(s.var_tick.data(), sizeof(s.var_tick));
    mix(&s.exit_flag, 4);
    mix(&s.break_flag, 4);
    mix(&s.continue_flag, 4);
    mix(s.has_bldg.data(), 8);
    mix(s.has_unit.data(), 8);
    mix(s.unit_mask.data(), 8);
    mix(&s.game_over, 1);
    mix(&s.non_ai_alive, 1);
    mix(&w.event_tick_roll, 4);
    for (const auto& u : w.mission.units) mix(&u.sel0f, 1);
    for (const auto& b : w.mission.buildings) mix(&b.sel0f, 1);
    // roadmap 9b fields
    for (const auto& u : w.mission.units) mix(u.rawx.data(), u.rawx.size());
    for (const auto& b : w.mission.buildings) mix(b.rawx.data(), b.rawx.size());
    for (const auto& c : w.crates) { mix(&c.b5, 1); mix(&c.b7, 1); }
    for (const auto& pj : w.projectiles) mix(&pj.ev_tag, 1);
    for (const auto& ex : w.explosions) mix(&ex.ev_tag, 1);
    mix(&w.type_stats, sizeof(w.type_stats));
    // CSide +0x24a08 / +0x24a0c / +0x24784 / +0x24780 / +0x24c90 / +0x24c94 counters (event conditions, 0x41ce50)
    mix(w.side_casualties.data(), sizeof(w.side_casualties));
    mix(w.side_buildings_lost.data(), sizeof(w.side_buildings_lost));
    mix(w.side_buildings_built.data(), sizeof(w.side_buildings_built));
    mix(w.side_units_built.data(), sizeof(w.side_units_built));
    mix(w.side_enemy_units_killed.data(), sizeof(w.side_enemy_units_killed));
    mix(w.side_enemy_bldgs_killed.data(), sizeof(w.side_enemy_bldgs_killed));
    return crc ^ 0xffffffffu;
}

}  // namespace origevents
}  // namespace d2k
