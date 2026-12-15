// orig_map.cpp — writers of the original CTile flags word (0x517df4). See orig_map.h.
//
// Complete list of code that stores to +0x4 of the CTile array (linear sweep of every executable
// section for stores with displacement 0x517df4 or through an LEA of 0x517df0/0x517df4, cross-checked
// with re/decompiled/functions/*.c). Ported here unless marked otherwise:
//   0x44c842            map load: flags = special                         -> orig_44c842_load_word
//   0x8d5fb0 (+0x8d5e80) SetupMapStuff pass 1 / pass 2                     -> orig_8d5fb0_pass1/_pass2_special
//   0x469790            vanilla SetupMapStuff: dead code (no reference to 0x469790 in the binary;
//                       0x4488f8 calls 0x8d5fb0 instead)                    -> not ported
//   0x44dbd0            building occupy                                    -> orig_44dbd0_place_building
//   0x44df60/0x44dfde/0x44e084 + 0x8d5cc0/0x8d5d00 building remove         -> orig_44df60_remove_building
//   0x456210            lay concrete (from 0x4563ef, 0x457810, 0x8ea250, 0x8ea8c0) -> orig_456210_concrete_tile
//   0x8d5d80            crack concrete (from 0x49d2e0, 0x49d82b, 0x8d4a80) -> orig_8d5d80_crack_concrete
//   0x45593e            ModelAddUnit tile data                             -> orig_occupy_vehicle/_infantry
//   0x494260, 0x8fca60  MoveUnit blockTo reserve / blockFrom release       -> orig_occupy_*/orig_release_*
//   0x495560            MoveUnitSimple: same bit operations as 0x494260 (0x495560.c:87,136,141)
//   0x44e120            RemoveUnitTileData                                 -> orig_release_*
//   0x497b90.c:1040-1101 / 0x499ef1 / 0x8d5d40 / 0x8d5d60 / 0x499eb1  dying unit release -> orig_release_*
//   0x49f8f0            infantry crushed: clear slot bits                  -> orig_release_infantry
//   0x46d2e0            ChangeUnitOwner                                    -> orig_sync_objects (owner change)
//   0x49886b (via 0x8d7660) carryall drop                                  -> orig_49886b_carryall_drop
//   0x49f330 / 0x49f370 aircraft tile marker 0x800000                      -> orig_49f330/_49f370
//   0x497b90.c:704-783 (disasm 0x499467-0x4996c7) + 0x8d4a60 harvest       -> orig_497b90_harvest_spice
//   0x49be60.c:338-368  spice blob landing                                 -> orig_49be60_spice_blob
//   0x44e8e0, 0x8ea800, 0x8d5e80 timed object add                          -> orig_44e8e0_timed_add
//   0x44f110, 0x44eaf4, 0x8d4ce0, 0x8d5820, 0x8ed9e0, 0x8eda50 timed object remove -> orig_44f110_timed_remove
//   0x8eb700            event CHANGE_TILES, flag part                      -> orig_8eb700_change_tile
//   0x8eaa40, 0x8ebef0, 0x8edbd0, 0x8ed2f0 Gruntmods event actions: ported in orig_events.cpp (roadmap 9c,
//                       tile word bits written in place); 0x8e9fd0, 0x8ee1f0: see orig_events.cpp.
#include "game/orig_map.h"

#include "game/orig_building.h"
#include "game/orig_combat.h"
#include "game/orig_input.h"
#include "game/orig_render.h"

#include "game/world.h"

#include <algorithm>

namespace d2k {
namespace origmap {

namespace {

// Linear tile index like the original (rowofs[y] + x, rowofs[y] = y * width): building masks are
// applied without a column check, so col overflow lands on the next row exactly as in 0x44dbd0.
uint32_t* word_at_linear(MissionState& m, int x, int y) {
    if (y < 0 || x < 0 || m.width <= 0) return nullptr;
    const long idx = static_cast<long>(y) * m.width + x;
    if (idx < 0 || idx >= static_cast<long>(m.tiles.size())) return nullptr;
    return &m.tiles[static_cast<size_t>(idx)].oflags;
}

uint32_t* word_at(MissionState& m, int x, int y) {
    if (!m.in_bounds(x, y)) return nullptr;
    return &m.at(x, y).oflags;
}

uint32_t tileatr_of(const MissionState& m, uint16_t base) {
    // 0x786ff8 holds 800 entries (TILEATR*.BIN); our copy is the same table.
    return (base < 800) ? m.tile_attrs[base] : 0u;
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// Map setup
// ---------------------------------------------------------------------------------------------
uint32_t orig_44c842_load_word(uint16_t special) {
    // disasm 0x44c849: edx = dword [esp+0x2c] (the second u16 read by 0x42bb60), 0x44c853 and edx,0xffff,
    // 0x44c861 mov [eax+0x517df4], edx.  (0x44c842.c:33)
    return static_cast<uint32_t>(special) & 0xffffu;
}

uint32_t orig_8d5fb0_pass1(uint32_t load_word, uint16_t raw_tile, const std::array<uint32_t, 800>& tileatr) {
    (void)load_word;  // 0x8d5fb0.c:200 moves it to +0xa (MapTile::raw_special), then overwrites +4
    const uint16_t base = static_cast<uint16_t>(raw_tile & 0xfffu);
    uint32_t f = (base < 800) ? tileatr[base] : 0u;                        // .c:201,203
    if ((raw_tile & 0x1000u) != 0) {
        f = f | 0x800u | (static_cast<uint32_t>(raw_tile >> 13) << 17);     // .c:206
    } else {
        f = (static_cast<uint32_t>(raw_tile >> 13) << 20) | f;              // .c:215
    }
    return f;
}

void orig_8d5fb0_pass2_special(uint32_t& f, uint16_t sp, int& timed_used) {
    auto take_slot = [&]() -> bool {  // 0x44e790: first of 0x1e entries with +3 == 0
        if (timed_used >= 0x1e) return false;
        ++timed_used;
        return true;
    };
    switch (sp) {
    case 0:
        return;
    case 1:  // .c:240-242
        f = (f & 0xff8fffffu) | 0x200000u;
        return;
    case 2:  // .c:244-246
        f = (f & 0xff8fffffu) | 0x400000u;
        return;
    case 3:  // .c:248-258 log "SuperDense spice", no write
        return;
    case 6: case 7: case 9: case 0xa: case 0xc: case 0xd: case 0x10: case 0x2e:
        // .c:371-530 / :568-580: 0x44e790 slot, then LAB_008d6330 |= 0x1000 (.c:388-390, :424, :524)
        if (take_slot()) f |= 0x1000u;
        return;
    case 0x29: case 0x2a: case 0x2b: case 0x2c: case 0x2d:
        // .c:536-566: 0x44e8e0 (slot + |0x1000), then spice 2 unconditionally (.c:565-566)
        if (take_slot()) f |= 0x1000u;
        f = (f & 0xff8fffffu) | 0x200000u;
        return;
    default:
        break;
    }
    if ((sp & 0x8000u) != 0) {
        // .c:266-311 Gruntmods extended crate / bloom
        if (!take_slot()) return;
        const uint32_t type = (static_cast<uint32_t>(sp) >> 11) & 0xfu;
        uint32_t v = f;
        if (type == 7) {
            const uint32_t mode = (static_cast<uint32_t>(sp) >> 8) & 6u;    // .c:291
            if (mode == 2) v = (f & 0xff8fffffu) | 0x200000u;                // .c:294
            else if (mode == 4) v = (f & 0xff8fffffu) | 0x400000u;           // .c:303
        }
        f = v | 0x1000u;                                                     // .c:310
    }
    // 0x4000 units / 0x2000 buildings / TILEDATA entries: their tile bits are written by ModelAddUnit
    // and PlaceBuilding, replayed by orig_sync_objects().
}

// ---------------------------------------------------------------------------------------------
// Buildings
// ---------------------------------------------------------------------------------------------
void orig_44dbd0_place_building(MissionState& m, uint8_t side, const BuildingTemplate& bt, int x, int y) {
    // .c:41-53: every +0x50 (foundation) tile loses TILEATR "buildable" 0x8000.
    uint32_t bit = 1;
    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 4; ++col) {
            if ((bt.foundation_mask & bit) != 0) {
                if (uint32_t* f = word_at_linear(m, x + col, y + row)) *f &= 0xffff7fffu;
            }
            bit <<= 1;
        }
    }
    // .c:55-128: every +0x54 (occupy) tile.
    // .c:60-81 (units of another side on the tile go to `side`, 0x46d2e0): origbldg::orig_44dbd0_take_over_units,
    // run when the building is created (0x4563ef), before this tile pass.
    bit = 1;
    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 4; ++col) {
            if ((bt.impassable_mask & bit) != 0) {
                if (uint32_t* f = word_at_linear(m, x + col, y + row)) {
                    const uint32_t base = (*f & 0xffff7ff8u) | side;           // .c:91-92
                    *f = base | 0x10u;                                         // .c:93-95
                    if (bt.behavior == 6 && (col != 1 || row != 1)) {
                        *f = base | 0x10000010u;                               // .c:96-100 repair pad ramps
                    }
                    if (bt.behavior == 8 && col == 0 && row == 2) {
                        *f |= 0x10000000u;                                     // .c:103-108 heavy factory bay
                    }
                    if (bt.behavior == 7 && col == 2 && row == 1) {
                        *f |= 0x10000000u;                                     // .c:109-113 light factory bay
                    }
                }
            }
            bit <<= 1;
        }
    }
    if (bt.behavior == 0x0e || bt.behavior == 0x10) {                          // .c:130-135 wall / turret
        if (uint32_t* f = word_at_linear(m, x, y)) *f |= 0x400u;
    }
}

void orig_44df60_remove_building(MissionState& m, const BuildingTemplate& bt, int x, int y) {
    // disasm 0x44dfac-0x44e01c: +0x50 tiles. 0x8d5cc0: f |= TILEATR[+2] & 0x8000, back at 0x44dfde
    // store; 0x44dffb-0x44e005: and dh,0xfb (clear 0x400).
    uint32_t bit = 1;
    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 4; ++col) {
            if ((bt.foundation_mask & bit) != 0) {
                const long idx = static_cast<long>(y + row) * m.width + (x + col);
                if (idx >= 0 && idx < static_cast<long>(m.tiles.size())) {
                    auto& t = m.tiles[static_cast<size_t>(idx)];
                    t.oflags = (tileatr_of(m, t.orig_tile_index) & 0x8000u) | t.oflags;
                    t.oflags &= ~0x400u;
                }
            }
            bit <<= 1;
        }
    }
    // disasm 0x44e03a-0x44e0f1: +0x54 tiles, f &= 0xefffffef (0x44e071). Gruntmods 0x8d5d00 computes
    // TILEATR & 0xe000 into edx but then does `or esi,[tile]` (esi already equals the stored word) and
    // never uses edx, so passability bits are left as they are. Side bits are not touched (stale).
    bit = 1;
    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 4; ++col) {
            if ((bt.impassable_mask & bit) != 0) {
                if (uint32_t* f = word_at_linear(m, x + col, y + row)) *f &= 0xefffffefu;
            }
            bit <<= 1;
        }
    }
}

bool orig_456210_concrete_tile(uint32_t& f, uint8_t side) {
    // 0x456210.c:43: no spice, no timed object, no occupant, buildable, not already concrete.
    if ((f & 0x7013f8u) == 0 && (f & 0x8000u) != 0 && (f & 0x800u) == 0) {
        f = (static_cast<uint32_t>(side) << 17) | (f & 0xfff1ffffu) | 0x800u;  // .c:60-62
        return true;
    }
    return false;
}

void orig_8d5d80_crack_concrete(uint32_t& f, uint32_t tileatr_of_base) {
    // disasm 0x8d5d80-0x8d5d9a: ebx = TILEATR[+2] | 0xfffff7ff; f &= ebx.
    f &= (tileatr_of_base | 0xfffff7ffu);
}

// ---------------------------------------------------------------------------------------------
// Units
// ---------------------------------------------------------------------------------------------
void orig_occupy_vehicle(uint32_t& f, uint8_t side) {
    f = (f & 0xfffffff8u) | (side & 0xffu) | 8u;
}
void orig_occupy_infantry(uint32_t& f, uint8_t side, uint8_t slot) {
    f = (f & 0xfffffff8u) | (0x20u << (slot & 0x1fu)) | (side & 0xffu);
    f = (f & 0xf1ffffffu) | (static_cast<uint32_t>(side) << 25);
}
void orig_release_vehicle(uint32_t& f) {
    f &= 0xfffffff7u;
    if ((f & 0x3e0u) != 0) {
        f &= 0xfffffff8u;
        f = ((f >> 25) & 7u) | f;
    }
}
void orig_release_infantry(uint32_t& f, uint8_t slot) {
    f &= ~(0x20u << (slot & 0x1fu));
}
void orig_occupy_worm(uint32_t& f) { f |= 0x1000000u; }
void orig_release_worm(uint32_t& f) { f &= 0xfeffffffu; }
void orig_49886b_carryall_drop(uint32_t& f, uint8_t side) {
    // disasm 0x498877-0x4988af: edx = side | 8; f &= ~7; f |= edx (vehicle and infantry alike).
    f = (f & 0xfffffff8u) | (side & 0xffu) | 8u;
}
void orig_49f370_air_set(uint32_t& f) { f |= 0x800000u; }
void orig_49f330_air_clear(uint32_t& f) { f &= 0xff7fffffu; }

// ---------------------------------------------------------------------------------------------
// Spice / timed objects
// ---------------------------------------------------------------------------------------------
void orig_497b90_harvest_spice(uint32_t& f, bool infinite_spice) {
    // disasm 0x499467-0x4996c7 (edi = 0x200000 at 0x49947c)
    const uint32_t s = f & 0x700000u;
    const uint32_t cleared = f & 0xff8fffffu;
    switch (s) {
    case 0x100000u: f = cleared; break;                                   // 0x49949b-0x4994aa
    case 0x200000u: f = cleared | 0x100000u; break;                       // 0x499529-0x49955a
    case 0x300000u:                                                       // 0x49959e -> 0x8d4a60
        if (!infinite_spice) f = cleared;                                 // 0x8d4a60: byte 0x99c0d0 == 1 skips the store
        f |= 0x200000u;                                                   // 0x4995c2-0x4995cb or ebp,edi
        break;
    case 0x400000u: f = cleared | 0x300000u; break;                       // 0x4995f7-0x499626
    case 0x500000u: f = cleared | 0x400000u; break;                       // 0x49966f-0x49969e
    case 0x600000u: case 0x700000u: f = cleared | 0x200000u; break;       // 0x499644-0x499666
    default: break;                                                       // 0: 0x499476 je 0x499769
    }
}

bool orig_44e4d0_has_spice(const MissionState& m, int x, int y) {
    if (x < 0 || y < 0 || x >= m.width || y >= m.height) return false;  // 0x44e510
    return (m.at(x, y).oflags & 0x700000u) != 0;
}

void orig_49be60_spice_blob(MissionState& m, int x, int y) {
    // 0x49be60.c:330-336 bounds; :338 x = +0x1c >> 5, y = +0x1e >> 5.
    if (!m.in_bounds(x, y)) return;
    uint32_t& f = m.at(x, y).oflags;
    bool thin = (f & 0x700000u) == 0;                                     // .c:345
    for (int dy = -1; dy <= 1 && !thin; ++dy) {
        for (int dx = -1; dx <= 1 && !thin; ++dx) {
            if (!orig_44e4d0_has_spice(m, x + dx, y + dy)) thin = true;   // .c:346-353 (row-major order)
        }
    }
    if (thin) f = (f & 0xffafffffu) | 0x200000u;                          // .c:357
    else f = (f & 0xffcfffffu) | 0x400000u;                               // .c:368
}

void orig_44e8e0_timed_add(uint32_t& f) { f |= 0x1000u; }
void orig_44f110_timed_remove(uint32_t& f) { f &= 0xffffefffu; }

void orig_8eb700_change_tile(uint32_t& f, uint32_t atr_old, uint32_t atr_new, bool bldg_kept, uint8_t bldg_side) {
    // 0x8eb700.c:91 bVar6 = new tile not buildable; :239-243 drop concrete
    if (((atr_new >> 15) & 1u) == 0 && (f & 0x800u) != 0) f &= 0xfffff7ffu;
    // :246-249 new tile without sand loses spice
    if ((atr_new & 0x10000u) == 0 && (f & 0x700000u) != 0) f &= 0xff8fffffu;
    // :255 swap TILEATR bits
    f = (~atr_old & f) | atr_new;
    // :256-258 a surviving building keeps its side bits
    if (bldg_kept) f = (f & 0xfffffff8u) | bldg_side;
}

// ---------------------------------------------------------------------------------------------
// Sync driver
// ---------------------------------------------------------------------------------------------
namespace {

struct Want {
    bool present = false;
    uint8_t mode = kRegNone;
    uint8_t side = 0;
    int16_t fx = -1, fy = -1;
    uint8_t fslot = 0;
    int16_t tx = -1, ty = -1;
    uint8_t tslot = 0;
};

OrigUnitTileReg* find_reg(std::vector<OrigUnitTileReg>& v, int32_t id) {
    auto it = std::lower_bound(v.begin(), v.end(), id,
                               [](const OrigUnitTileReg& r, int32_t k) { return r.id < k; });
    return (it != v.end() && it->id == id) ? &*it : nullptr;
}
OrigUnitTileReg& insert_reg(std::vector<OrigUnitTileReg>& v, int32_t id) {
    auto it = std::lower_bound(v.begin(), v.end(), id,
                               [](const OrigUnitTileReg& r, int32_t k) { return r.id < k; });
    OrigUnitTileReg r;
    r.id = id;
    return *v.insert(it, r);
}

void occupy(MissionState& m, uint8_t mode, int x, int y, uint8_t side, uint8_t slot) {
    uint32_t* f = word_at(m, x, y);
    if (!f) return;
    if (mode == kRegVehicle) orig_occupy_vehicle(*f, side);
    else if (mode == kRegInfantry) orig_occupy_infantry(*f, side, slot);
    else if (mode == kRegWorm) orig_occupy_worm(*f);
}
void release(MissionState& m, uint8_t mode, int x, int y, uint8_t slot) {
    uint32_t* f = word_at(m, x, y);
    if (!f) return;
    if (mode == kRegVehicle) orig_release_vehicle(*f);
    else if (mode == kRegInfantry) orig_release_infantry(*f, slot);
    else if (mode == kRegWorm) orig_release_worm(*f);
}
void release_all(MissionState& m, OrigUnitTileReg& r) {
    // RemoveUnitTileData 0x44e120 order: blockFrom, then blockTo.
    if (r.fx >= 0) release(m, r.mode, r.fx, r.fy, r.fslot);
    if (r.tx >= 0) release(m, r.mode, r.tx, r.ty, r.tslot);
}

Want want_for(const GameWorld& w, const GameData& gd, const UnitEntity& u) {
    Want d;
    // KillUnit'ed units keep their marks through state 0x11 (UpdateUnit unmarks them when it ends,
    // disasm 0x499e31-0x499ef1), except crushed infantry (0x400000, unmarked by 0x49f8f0.c:33-37)
    const bool dying = origcombat::is_dying(u) && (u.uflags & 0x400000u) == 0;
    if ((!u.alive && !dying) || u.type >= gd.units.size()) return d;
    // +0x08 & 0x400000: an engineer / saboteur entering a building has been unmarked (0x496d10.c:57 ->
    // 0x44e120) and moves with MoveUnitSimple without marks (0x497b90.c:1345)
    if (u.alive && (u.uflags & 0x400000u) != 0) return d;
    const auto& ut = gd.units[u.type];
    // 0x45593e.c:186-188: behaviours 2/8/9/10 (aircraft) have no ground tile data; their 0x800000 bit is
    // written by 0x494fd0 itself (orig_air_moved below).
    if (ut.behavior == 2 || ut.behavior == 8 || ut.behavior == 9 || ut.behavior == 10 || (u.uflags & 0x40u) != 0) return d;
    d.present = true;
    d.side = u.side & 7u;
    if (u.airlifted) {
        d.mode = kRegCarried;
        return d;
    }
    d.mode = (ut.behavior == 5) ? kRegWorm : (ut.is_infantry ? kRegInfantry : kRegVehicle);
    const auto& m = w.mission;
    {
        // Ground units and sandworms are moved by the ported MoveUnit 0x494260 (orig_move.cpp), which keeps the
        // original blockFrom/blockTo and writes the tile bits itself (orig_494260_reserve_block_to /
        // orig_494260_release_block_from below). While +0x08 & 0x10000000 both squares are marked;
        // mid-step after the halfway release only blockFrom (== blockTo); a unit at rest stands on
        // the square of its pixel position (equal to blockFrom except right after a teleport by
        // code outside the movement core, which orig_bridge_prepare then re-seats).
        if ((u.uflags & 0x10000000u) != 0 && m.in_bounds(u.bf_x, u.bf_y) && m.in_bounds(u.bt_x, u.bt_y)) {
            d.fx = u.bf_x; d.fy = u.bf_y; d.fslot = u.sub_slot % 5u;
            d.tx = u.bt_x; d.ty = u.bt_y; d.tslot = u.move_to_slot % 5u;
        } else if ((u.move_steps != 0 || dying) && m.in_bounds(u.bf_x, u.bf_y)) {
            // (a unit killed mid-step keeps its blockFrom marks: KillUnit zeroes +0x4f but the state-0x11 end
            // unmarks blockFrom, disasm 0x499e31-0x499ef1, not the square of its pixel position)
            d.fx = u.bf_x; d.fy = u.bf_y; d.fslot = u.sub_slot % 5u;
        } else {
            const int tx = (u.x_fp >> 16) / 32;
            const int ty = (u.y_fp >> 16) / 32;
            if (!m.in_bounds(tx, ty)) { d.present = false; return d; }
            d.fx = static_cast<int16_t>(tx); d.fy = static_cast<int16_t>(ty); d.fslot = u.sub_slot % 5u;
        }
        if (d.mode != kRegInfantry) { d.fslot = 0; d.tslot = 0; }
        return d;
    }
}

bool same_pos(int16_t ax, int16_t ay, uint8_t as, int16_t bx, int16_t by, uint8_t bs) {
    return ax == bx && ay == by && as == bs;
}

void apply_unit(MissionState& m, OrigUnitTileReg* r, const Want& d, std::vector<OrigUnitTileReg>& regs, int32_t id) {
    if (!r) {
        OrigUnitTileReg& n = insert_reg(regs, id);
        n.mode = d.mode;
        n.side = d.side;
        if (d.mode == kRegVehicle || d.mode == kRegInfantry) {
            occupy(m, d.mode, d.fx, d.fy, d.side, d.fslot);        // ModelAddUnit 0x45593e.c:192-245
        }
        // worms: 0x45593e.c:191 skips behaviour 5, so no tile data until the first MoveUnit.
        n.fx = d.fx; n.fy = d.fy; n.fslot = d.fslot;
        if (d.tx >= 0 && (d.mode == kRegVehicle || d.mode == kRegInfantry || d.mode == kRegWorm)) {
            occupy(m, d.mode, d.tx, d.ty, d.side, d.tslot);        // MoveUnit blockTo reserve
            n.tx = d.tx; n.ty = d.ty; n.tslot = d.tslot;
        }
        return;
    }
    if (d.mode == kRegCarried) {
        if (r->mode != kRegCarried) {
            // [unverified] carryall pickup: the store site was not located; RemoveUnitTileData ops assumed.
            release_all(m, *r);
            r->mode = kRegCarried;
            r->fx = r->fy = r->tx = r->ty = -1;
        }
        r->side = d.side;
        return;
    }
    if (r->mode == kRegCarried) {
        // carryall drop 0x49886b: the dropped unit's blockFrom gets side|8; infantry also writes side<<25
        // on the carrier's tile (disasm 0x4988c8-0x49890b), which is the same square.
        if (uint32_t* f = word_at(m, d.fx, d.fy)) {
            orig_49886b_carryall_drop(*f, d.side);
            if (d.mode == kRegInfantry) *f = (*f & 0xf1ffffffu) | (static_cast<uint32_t>(d.side) << 25);
        }
        r->mode = d.mode;
        r->side = d.side;
        r->fx = d.fx; r->fy = d.fy; r->fslot = d.fslot;
        r->tx = r->ty = -1;
        if (d.tx >= 0) {
            occupy(m, d.mode, d.tx, d.ty, d.side, d.tslot);
            r->tx = d.tx; r->ty = d.ty; r->tslot = d.tslot;
        }
        return;
    }
    if (r->mode != d.mode) {  // type change (should not happen): drop and re-add
        release_all(m, *r);
        r->mode = d.mode;
        r->fx = r->fy = r->tx = r->ty = -1;
    }
    if (r->side != d.side) {
        // ChangeUnitOwner 0x46d2e0.c:43-62: release blockFrom (+blockTo when moving) with the old data;
        // .c:85-125: the new copy only re-occupies blockTo, and only when +0x08 & 0x10000000.
        release_all(m, *r);
        if (r->tx >= 0) occupy(m, r->mode, r->tx, r->ty, d.side, r->tslot);
        r->side = d.side;
    }
    if (d.tx >= 0) {
        if (!same_pos(r->tx, r->ty, r->tslot, d.tx, d.ty, d.tslot)) {
            if (r->tx >= 0) release(m, r->mode, r->tx, r->ty, r->tslot);
            occupy(m, d.mode, d.tx, d.ty, d.side, d.tslot);        // 0x494260.c:226-268
            r->tx = d.tx; r->ty = d.ty; r->tslot = d.tslot;
        }
        if (!same_pos(r->fx, r->fy, r->fslot, d.fx, d.fy, d.fslot)) {
            if (r->fx >= 0) release(m, r->mode, r->fx, r->fy, r->fslot);
            r->fx = d.fx; r->fy = d.fy; r->fslot = d.fslot;
        }
        return;
    }
    if (!same_pos(r->fx, r->fy, r->fslot, d.fx, d.fy, d.fslot)) {
        if (r->tx >= 0 && same_pos(r->tx, r->ty, r->tslot, d.fx, d.fy, d.fslot)) {
            // halfway across the step: 0x494260.c:336-376 release blockFrom, blockFrom = blockTo
            if (r->fx >= 0) release(m, r->mode, r->fx, r->fy, r->fslot);
        } else {
            // several steps between two syncs (or a teleport): reserve the new square, release the old ones
            occupy(m, d.mode, d.fx, d.fy, d.side, d.fslot);
            if (r->fx >= 0) release(m, r->mode, r->fx, r->fy, r->fslot);
            if (r->tx >= 0) release(m, r->mode, r->tx, r->ty, r->tslot);
        }
        r->fx = d.fx; r->fy = d.fy; r->fslot = d.fslot;
        r->tx = r->ty = -1;
    } else if (r->tx >= 0) {
        // step abandoned before halfway: blockTo given back
        release(m, r->mode, r->tx, r->ty, r->tslot);
        r->tx = r->ty = -1;
    }
}


// 0x44e6d0(x, y): every wall / turret (template behaviour 0xe / 0x10) on the 8 squares around (x, y) - found
// through 0x44e540 (in bounds, square bit 0x400) and 0x4a5720 - gets its connection frame 0x44e580 stored in
// building +0x20. The stored byte is what event condition 0x8f8200 reads (bldg_byte -> rawx[0x20]).
void update_wall_frames_44e6d0(GameWorld& w, const GameData& gd, int x, int y) {
    MissionState& m = w.mission;
    for (int yy = y - 1; yy < y + 2; ++yy) {
        for (int xx = x - 1; xx < x + 2; ++xx) {
            if (xx == x && yy == y) continue;
            if (!m.in_bounds(xx, yy) || (m.at(xx, yy).oflags & 0x400u) == 0) continue;   // 0x44e540
            const int bi = originput::orig_4a5640_building_at(w, gd, xx, yy);                      // 0x4a5720
            if (bi < 0) continue;
            BuildingEntity& b = m.buildings[static_cast<size_t>(bi)];
            if (b.type >= gd.buildings.size()) continue;
            const uint8_t beh = gd.buildings[b.type].behavior;
            if (beh != 0x0e && beh != 0x10) continue;
            b.rawx[0x20] = static_cast<uint8_t>(origrender::orig_44e580_wall_frame(m, xx, yy));
        }
    }
}

}  // namespace

void orig_sync_objects(GameWorld& w, const GameData& gd) {
    MissionState& m = w.mission;
    if (m.tiles.empty()) return;

    // id -> object lookups (find_unit / find_building are linear scans)
    std::vector<std::pair<int32_t, const UnitEntity*>> uidx;
    uidx.reserve(m.units.size());
    for (const auto& u : m.units) if (u.alive || origcombat::is_dying(u)) uidx.emplace_back(u.id, &u);
    std::sort(uidx.begin(), uidx.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    auto unit_by_id = [&](int32_t id) -> const UnitEntity* {
        auto it = std::lower_bound(uidx.begin(), uidx.end(), id, [](const auto& e, int32_t k) { return e.first < k; });
        return (it != uidx.end() && it->first == id) ? it->second : nullptr;
    };
    std::vector<std::pair<int32_t, const BuildingEntity*>> bidx;
    bidx.reserve(m.buildings.size());
    for (const auto& b : m.buildings) if (origbldg::on_map(b)) bidx.emplace_back(b.id, &b);
    std::sort(bidx.begin(), bidx.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    auto bldg_by_id = [&](int32_t id) -> const BuildingEntity* {
        auto it = std::lower_bound(bidx.begin(), bidx.end(), id, [](const auto& e, int32_t k) { return e.first < k; });
        return (it != bidx.end() && it->first == id) ? it->second : nullptr;
    };

    // ---- buildings (0x44df60 for removed/moved, then 0x44dbd0 for new) ----
    auto& bregs = w.orig_bldg_regs;
    auto bldg_wanted = [&](const BuildingEntity& b) {
        return origbldg::on_map(b) && b.type < gd.buildings.size() && gd.buildings[b.type].behavior != 15;
    };
    for (size_t i = 0; i < bregs.size();) {
        const auto& r = bregs[i];
        const BuildingEntity* b = bldg_by_id(r.id);
        const bool keep = b && bldg_wanted(*b) && b->type == r.type && b->side == r.side &&
                          b->tile_x == r.x && b->tile_y == r.y;
        if (!keep) {
            if (r.type < gd.buildings.size()) {
                orig_44df60_remove_building(m, gd.buildings[r.type], r.x, r.y);
                update_wall_frames_44e6d0(w, gd, r.x, r.y);                  // 0x44df60.c:56 (every building)
            }
            bregs.erase(bregs.begin() + static_cast<long>(i));
        } else {
            ++i;
        }
    }
    for (size_t bi = 0; bi < m.buildings.size(); ++bi) {
        const BuildingEntity& b = m.buildings[bi];
        if (!bldg_wanted(b)) continue;
        auto it = std::lower_bound(bregs.begin(), bregs.end(), b.id,
                                   [](const OrigBldgTileReg& r, int32_t k) { return r.id < k; });
        if (it != bregs.end() && it->id == b.id) continue;
        orig_44dbd0_place_building(m, b.side & 7u, gd.buildings[b.type], b.tile_x, b.tile_y);
        const uint8_t beh = gd.buildings[b.type].behavior;
        if (beh == 0x0e || beh == 0x10) {                                     // 0x4563ef.c:224-228
            m.buildings[bi].rawx[0x20] = static_cast<uint8_t>(origrender::orig_44e580_wall_frame(m, b.tile_x, b.tile_y));
            update_wall_frames_44e6d0(w, gd, b.tile_x, b.tile_y);
        }
        OrigBldgTileReg r;
        r.id = b.id;
        r.type = b.type;
        r.side = b.side;
        r.x = static_cast<int16_t>(b.tile_x);
        r.y = static_cast<int16_t>(b.tile_y);
        bregs.insert(it, r);
    }

    // ---- ground units ----
    auto& regs = w.orig_unit_regs;
    // removed units first (registry order = id order)
    for (size_t i = 0; i < regs.size();) {
        auto& r = regs[i];
        if (r.mode == kRegAir) { ++i; continue; }
        const UnitEntity* u = unit_by_id(r.id);
        const Want d = u ? want_for(w, gd, *u) : Want{};
        if (d.present) { ++i; continue; }
        bool dying = false;
        for (const auto& dv : w.dying_vehicles) {
            if (dv.entity_id == r.id && dv.ticks_left > 0) { dying = true; break; }
        }
        if (dying) { ++i; continue; }  // 0x497b90.c:1028-1105: tile data kept until the countdown ends
        release_all(m, r);
        regs.erase(regs.begin() + static_cast<long>(i));
    }
    for (const auto& u : m.units) {
        const Want d = want_for(w, gd, u);
        if (!d.present) continue;
        apply_unit(m, find_reg(regs, u.id), d, regs, u.id);
    }

    // ---- aircraft: 0x494fd0 writes the bit itself (orig_air_moved); a removed aircraft's square is cleared
    //      when its state 0x11 ends (disasm 0x499e45-0x499e50 0x49f330(blockFrom)) ----
    for (size_t i = 0; i < regs.size();) {
        auto& r = regs[i];
        if (r.mode != kRegAir) { ++i; continue; }
        const UnitEntity* u = unit_by_id(r.id);
        if (u && (u->uflags & 0x40u) != 0) { ++i; continue; }
        if (uint32_t* f = word_at(m, r.fx, r.fy)) orig_49f330_air_clear(*f);
        regs.erase(regs.begin() + static_cast<long>(i));
    }
}

void orig_air_moved(GameWorld& w, const UnitEntity& u, int old_x, int old_y) {
    MissionState& m = w.mission;
    // 0x494fd0.c:164-165 0x49f330(blockTo before the move): bounds as 0x49f330.c:17-18 ((x & 0xff) < W)
    if ((old_x & 0xff) < m.width && (old_y & 0xff) < m.height) orig_49f330_air_clear(m.at(old_x & 0xff, old_y & 0xff).oflags);
    // .c:174 0x49f370(new square)
    const int nx = u.bf_x, ny = u.bf_y;
    auto& regs = w.orig_unit_regs;
    OrigUnitTileReg* r = find_reg(regs, u.id);
    if (!r) {
        r = &insert_reg(regs, u.id);
        r->mode = kRegAir;
    }
    r->side = u.side & 7u;
    if (nx < m.width && ny < m.height) {
        orig_49f370_air_set(m.at(nx, ny).oflags);
        r->fx = static_cast<int16_t>(nx);
        r->fy = static_cast<int16_t>(ny);
    } else {
        r->fx = r->fy = -1;
    }
}

void orig_494260_reserve_block_to(GameWorld& w, const GameData& gd, const UnitEntity& u) {
    if (u.type >= gd.units.size()) return;
    const auto& ut = gd.units[u.type];
    uint32_t* f = word_at(w.mission, u.bt_x, u.bt_y);
    if (!f) return;
    const uint8_t side = u.side & 7u;
    uint8_t mode = kRegVehicle;
    if (ut.is_infantry == 0) {
        if (ut.behavior != 5) {
            orig_occupy_vehicle(*f, side);                 // 0x494260.c:242-245 (f & ~7) | side | 8
        } else {
            orig_occupy_worm(*f);                          // 0x494260.c:249-252 |= 0x1000000
            mode = kRegWorm;
        }
    } else {
        orig_occupy_infantry(*f, side, u.move_to_slot);    // 0x494260.c:255-268 slot bit, side, side<<25
        mode = kRegInfantry;
    }
    auto& regs = w.orig_unit_regs;
    OrigUnitTileReg* r = find_reg(regs, u.id);
    if (!r) {
        // Not registered yet (created after the last orig_sync_objects): register blockFrom as
        // ModelAddUnit would have, so the next sync sees no difference.
        r = &insert_reg(regs, u.id);
        r->mode = mode;
        r->side = side;
        r->fx = u.bf_x; r->fy = u.bf_y; r->fslot = (mode == kRegInfantry) ? (u.sub_slot % 5u) : 0;
        if (uint32_t* ff = word_at(w.mission, u.bf_x, u.bf_y)) {
            if (mode == kRegVehicle) orig_occupy_vehicle(*ff, side);
            else if (mode == kRegInfantry) orig_occupy_infantry(*ff, side, r->fslot);
        }
    }
    r->tx = u.bt_x; r->ty = u.bt_y; r->tslot = (mode == kRegInfantry) ? (u.move_to_slot % 5u) : 0;
}

void orig_494260_release_block_from(GameWorld& w, const GameData& gd, const UnitEntity& u) {
    if (u.type >= gd.units.size()) return;
    const auto& ut = gd.units[u.type];
    if (uint32_t* f = word_at(w.mission, u.bf_x, u.bf_y)) {
        if (ut.is_infantry == 0) {
            if (ut.behavior != 5) orig_release_vehicle(*f);   // 0x494260.c:342-353
            else orig_release_worm(*f);                       // 0x494260.c:356-362
        } else {
            orig_release_infantry(*f, u.sub_slot);            // 0x494260.c:366-370 (slot +0x53)
        }
    }
    if (OrigUnitTileReg* r = find_reg(w.orig_unit_regs, u.id)) {
        r->fx = u.bt_x; r->fy = u.bt_y;
        r->fslot = (ut.is_infantry != 0) ? (u.move_to_slot % 5u) : 0;
        r->tx = r->ty = -1;
    }
}

void orig_497b90_mcv_deploy(GameWorld& w, int32_t unit_id) {
    auto& regs = w.orig_unit_regs;
    OrigUnitTileReg* r = find_reg(regs, unit_id);
    if (!r) return;
    if (r->mode == kRegVehicle && r->fx >= 0) {
        if (uint32_t* f = word_at(w.mission, r->fx, r->fy)) *f &= 0xfffffff7u;  // .c:1861
    }
    regs.erase(regs.begin() + (r - regs.data()));
}

void orig_rebuild_from_state(GameWorld& w) {
    MissionState& m = w.mission;
    for (auto& t : m.tiles) {
        uint32_t f = tileatr_of(m, t.orig_tile_index);
        if (t.has_concrete || (t.flags & 0x800u) != 0) {
            f |= 0x800u | (t.flags & 0x000e0000u);
        } else {
            f |= static_cast<uint32_t>(t.spice_level & 7u) << 20;
        }
        t.oflags = f;
    }
    for (const auto& cr : w.crates) {
        if (cr.alive && m.in_bounds(cr.tile_x, cr.tile_y)) orig_44e8e0_timed_add(m.at(cr.tile_x, cr.tile_y).oflags);
    }
    for (const auto& sb : w.spice_blooms) {
        if (sb.alive && m.in_bounds(sb.tile_x, sb.tile_y)) orig_44e8e0_timed_add(m.at(sb.tile_x, sb.tile_y).oflags);
    }
    w.orig_unit_regs.clear();
    w.orig_bldg_regs.clear();
}

}  // namespace origmap
}  // namespace d2k
