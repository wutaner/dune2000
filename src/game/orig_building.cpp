// orig_building.cpp — buildings: UpdateBuilding 0x49b7f0 and the code around it (roadmap 6d).
// "x.c:N" = absolute line number of re/decompiled/functions/x.c; "disasm A" = tools/re_map/disasm.py at A.
// See orig_building.h for the function list and the data-model bridge.
#include "game/orig_building.h"

#include "game/orig_air.h"
#include "game/orig_combat.h"
#include "game/orig_move.h"
#include "game/orig_states.h"
#include "game/world.h"

#include <algorithm>
#include <string>

namespace d2k {
namespace origbldg {

namespace {

inline BuildingEntity& B(GameWorld& w, int bi) { return w.mission.buildings[static_cast<size_t>(bi)]; }
// (v + ((v >> 31) & 0xffff)) >> 16: the original's signed 16.16 -> pixel conversion (toward zero).
inline int px(int32_t v) { return (v + ((v >> 31) & 0xffff)) >> 16; }
inline int sq(int p) { return (p + ((p >> 31) & 0x1f)) >> 5; }

// Building pixel origin x = +0x00 >> 16, y = (+0x04 >> 16) - template +0x86 (0x49ca10.c:45-47,
// 0x49b7f0.c:189-193, 0x8d59e0.c:64-67).
inline int x0_px(const BuildingEntity& b) { return px(b.x_fp); }
inline int y0_px(const GameData& gd, const BuildingEntity& b) {
    return px(b.y_fp) - static_cast<int>(gd.buildings[b.type].y_pixel_offset);
}

// DAT_00714a98[i]: anim1 frame count (Templates.bin, gd.building_anim1_frames); DAT_007954b0: anim2.
inline uint32_t anim1_frames(const GameData& gd, uint32_t i) { return i < 100u ? gd.building_anim1_frames[i] : 0u; }
inline uint32_t anim2_frames(const GameData& gd, uint32_t i) { return i < 100u ? gd.building_anim2_frames[i] : 0u; }

// 0x49e120 SetState for buildings: refused (0) while in state 0x11.
bool set_bstate(BuildingEntity& b, uint8_t st) {
    if (b.bst == 0x11) return false;
    b.bst = st;
    return true;
}

void sync_mirror(BuildingEntity& b) {
    b.build_anim_frame = anim1_frame(b);   // presentation (renderer, UI gates of our order layer)
}

int find_index_by_id(const GameWorld& w, int id) {
    if (id == 0) return -1;
    for (size_t i = 0; i < w.mission.buildings.size(); ++i) {
        const auto& b = w.mission.buildings[i];
        if (b.alive && b.id == id) return static_cast<int>(i);
    }
    return -1;
}

// 0x46e740(group, side, index): first building of the side's list with template +0x88 == group that is
// not the given one (state 0x11 included: it is still in the list); 0 = 0xffff.
int orig_46e740_next_of_group(const GameWorld& w, const GameData& gd, uint8_t group, uint8_t side, int not_id) {
    for (const auto& b : w.mission.buildings) {                       // .c:18-28
        if (!b.alive || (b.side & 7u) != side || b.type >= gd.buildings.size()) continue;
        if (gd.buildings[b.type].building_group != group || b.id == not_id) continue;
        return b.id;
    }
    return 0;
}

// Behaviours whose old primary loses 0x90 (0x44b1f0 cases 2, 7, 8, 9, 10, 11) instead of 0x80.
bool clears_0x90(uint8_t beh) { return beh == 2 || (beh >= 7 && beh <= 11); }

}  // namespace

// ---------------------------------------------------------------------------------------------
// +0x28
// ---------------------------------------------------------------------------------------------
uint32_t flags28(const BuildingEntity& b) {
    return (b.bflags & ~kFStoredBits) | (b.repairing ? kFRepair : 0u) | (b.is_primary ? kFPrimary : 0u) |
           (b.degrades_no_concrete ? kFDegrade : 0u) | (b.being_entered ? kFEntered : 0u) |
           (b.was_captured ? kFCaptured : 0u);
}

void set_flags28(BuildingEntity& b, uint32_t f) {
    b.bflags = f & ~kFStoredBits;
    b.repairing = (f & kFRepair) != 0;
    b.is_primary = (f & kFPrimary) != 0;
    b.degrades_no_concrete = (f & kFDegrade) != 0;
    b.being_entered = (f & kFEntered) != 0;
    b.was_captured = (f & kFCaptured) != 0;
}

bool is_dying(const BuildingEntity& b) { return b.alive && b.bst == 0x11; }

bool on_map(const BuildingEntity& b) {
    // the captured-away copy (+0x28 & 0x10000) had its squares cleared by 0x46d6d0.c:39-41
    return b.alive && !(b.bst == 0x11 && (b.bflags & kFNoMapClear) != 0);
}

int anim1_frame(const BuildingEntity& b) {
    const uint32_t f = b.bflags;
    if ((f & (kFBuildAnim | kFSellAnim)) == 0) return -1;
    return b.anim3e / 3;                                              // 0x49b7f0.c:56-57 / :84 (+0x3e / 3)
}

// ---------------------------------------------------------------------------------------------
// Primary buildings
// ---------------------------------------------------------------------------------------------
int primary_slot_for_behaviour(uint8_t beh) {
    // 0x4563ef.c:136-182 / 0x44b1f0 / 0x46d9a0: +0x26098 + 2 * slot
    switch (beh) {
        case 2: return 0;      // +0x26098 construction yard
        case 7: return 1;      // +0x2609a light factory
        case 8: return 2;      // +0x2609c heavy factory
        case 9: return 3;      // +0x2609e high tech
        case 10: return 4;     // +0x260a0
        case 11: return 5;     // +0x260a2 barracks
        case 12: return 6;     // +0x260a4 WOR
        case 13: return 7;     // +0x260a6 starport
        case 0x13: return 8;   // +0x260a8
        case 0x11: return 9;   // +0x260aa palace (Death Hand 0x49e860.c:22)
        case 0x12: return 10;  // +0x260ac
        default: return -1;
    }
}

int primary_building(const GameWorld& w, const GameData& gd, uint8_t side, uint8_t beh) {
    const int k = primary_slot_for_behaviour(beh);
    if (k < 0) return -1;
    const int id = w.economy[side & 7u].primary_bldg_id[static_cast<size_t>(k)];
    const int bi = find_index_by_id(w, id);
    if (bi >= 0) return bi;
    // [bridge] the slot orig_init_untracked will give to buildings not made through 0x4563ef yet (tests,
    // tools calling the ported code between ticks): a preset is_primary first, else the first in the list
    for (int pass = 0; pass < 2; ++pass) {
        for (size_t i = 0; i < w.mission.buildings.size(); ++i) {
            const auto& b = w.mission.buildings[i];
            if (!b.alive || b.orig_init || (b.side & 7u) != (side & 7u) || b.type >= gd.buildings.size()) continue;
            if (primary_slot_for_behaviour(gd.buildings[b.type].behavior) != k) continue;
            if (pass == 0 && !b.is_primary) continue;
            return static_cast<int>(i);
        }
    }
    return -1;
}

void orig_44b1f0_set_primary(GameWorld& w, const GameData& gd, uint8_t side, int building_id) {
    side &= 7u;
    const int bi = find_index_by_id(w, building_id);                  // 0x44b1f0.c:20-23
    if (bi < 0) return;
    BuildingEntity& b = B(w, bi);
    if ((b.side & 7u) != side || b.type >= gd.buildings.size()) return;
    const uint8_t beh = gd.buildings[b.type].behavior;
    const int k = primary_slot_for_behaviour(beh);                    // .c:25 switch (template +0x5c)
    if (k < 0) return;                                                // default: no change
    auto& slot = w.economy[side].primary_bldg_id[static_cast<size_t>(k)];
    // .c:27-30 etc.: "NO PRIMARY ... EXISTS" assertion when the slot is empty; the old holder loses
    // 0x80 (and 0x10 for the yard and the factories: & 0xffffff6f)
    const int oi = find_index_by_id(w, slot);
    if (oi >= 0) {
        BuildingEntity& o = B(w, oi);
        o.is_primary = false;
        if (clears_0x90(beh)) o.bflags &= ~kFAnim2Loop;
    }
    slot = building_id;
    B(w, bi).is_primary = true;                                       // LAB_0044b4f4 / .c:138: | 0x80
}

void orig_46d9a0_remove_primary(GameWorld& w, const GameData& gd, uint8_t side, uint8_t type, int building_id) {
    side &= 7u;
    if (type >= gd.buildings.size()) return;
    const uint8_t group = gd.buildings[type].building_group;          // template +0x88 of the removed type
    auto& slots = w.economy[side].primary_bldg_id;
    // 0x46d9a0.c:20-128: every slot holding the index gets the next building of the group (0x46e740)
    // and | 0x80; the starport slot left empty runs Gruntmods 0x8fc860 (disasm 0x46dc59-0x46dca9).
    static constexpr int kOrder[11] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10};   // +0x26098 .. +0x260ac
    for (int k : kOrder) {
        if (slots[static_cast<size_t>(k)] != building_id) continue;
        const int nid = orig_46e740_next_of_group(w, gd, group, side, building_id);
        slots[static_cast<size_t>(k)] = nid;
        if (nid != 0) {
            const int ni = find_index_by_id(w, nid);
            if (ni >= 0) B(w, ni).is_primary = true;
        } else if (k == 7) {
            // +0x262a5 = 0; 0x443370 / 0x4572f0 basket, 0x46eac0, 0x46dc8e frigate records
            w.starport_cancel_all_orders(side, gd);
        }
    }
}

// ---------------------------------------------------------------------------------------------
// Creation 0x4563ef
// ---------------------------------------------------------------------------------------------
// 0x4563ef.c:97-124: +0x16/+0x17 = the square, +0x18/+0x19 = the last column / row of the +0x54 occupy
// mask, +0x48 = tick. Only the event system reads these bytes (rawx).
static void init_extent_bytes(const GameWorld& w, const BuildingTemplate& bt, BuildingEntity& b) {
    uint8_t mx = static_cast<uint8_t>(b.tile_x), my = static_cast<uint8_t>(b.tile_y);
    uint32_t bit = 1;
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c, bit <<= 1) {
            if ((bt.impassable_mask & bit) == 0) continue;
            if (mx < static_cast<uint8_t>(b.tile_x + c)) mx = static_cast<uint8_t>(b.tile_x + c);
            if (my < static_cast<uint8_t>(b.tile_y + r)) my = static_cast<uint8_t>(b.tile_y + r);
        }
    }
    b.rawx[0x16] = static_cast<uint8_t>(b.tile_x);
    b.rawx[0x17] = static_cast<uint8_t>(b.tile_y);
    b.rawx[0x18] = mx;
    b.rawx[0x19] = my;
    for (int k = 0; k < 4; ++k) b.rawx[0x48 + k] = static_cast<uint8_t>(w.tick >> (8 * k));
}

// 0x44dbd0.c:55-81 (disasm 0x44dd12-0x44dd47), called by 0x4563ef.c:193: on every occupy (+0x54) square of the
// new building, the units of another side (0x4a5270 / 0x4a54a0) go to the builder's side: the old side counts
// +0x24a08 + 1 and +0x24a10[type] + 1, then 0x46d2e0(old side, new side, index, 0). (The tile bits themselves
// are written by orig_map::orig_44dbd0_place_building at the next registry sync.)
void orig_44dbd0_take_over_units(GameWorld& w, const GameData& gd, int bi) {
    const BuildingEntity& b0 = B(w, bi);
    if (b0.type >= gd.buildings.size()) return;
    const uint32_t mask = gd.buildings[b0.type].impassable_mask;
    const uint8_t side = b0.side & 7u;
    const int tx = b0.tile_x, ty = b0.tile_y;
    uint32_t bit = 1;
    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 4; ++col, bit <<= 1) {
            if ((mask & bit) == 0) continue;
            const int x = tx + col, y = ty + row;
            uint8_t us = 0;
            if (origmove::orig_4a5270_unit_on_tile(w, gd, static_cast<uint32_t>(x) << 5, static_cast<uint32_t>(y) << 5, &us) < 0)
                continue;
            for (int ui = origmove::orig_4a54a0_next_unit_on_tile(w, gd, static_cast<uint8_t>(x), static_cast<uint8_t>(y), us, -1);
                 ui >= 0;
                 ui = origmove::orig_4a54a0_next_unit_on_tile(w, gd, static_cast<uint8_t>(x), static_cast<uint8_t>(y), us, ui)) {
                if ((us & 7u) == side) continue;
                const uint8_t t = w.mission.units[static_cast<size_t>(ui)].type;
                ++w.side_casualties[us & 7u];
                if (t < 160) ++w.type_stats.units_lost[us & 7u][t];
                origstates::orig_46d2e0_change_owner(w, gd, ui, side, false);
            }
        }
    }
}

void orig_4563ef_init(GameWorld& w, const GameData& gd, int bi, bool no_anim, bool no_crane) {
    BuildingEntity& b = B(w, bi);
    if (b.type >= gd.buildings.size()) return;
    const auto& bt = gd.buildings[b.type];
    const uint8_t side = b.side & 7u;
    b.bst = 2;                                                        // 0x4563ef.c:54
    b.selected = false;                                               // .c:55 +0x35
    b.turret_turn_cd = bt.turret_turn_delay;                          // .c:58 +0x36 = template +0x06
    b.fire_cooldown = bt.rate_of_fire;                                // .c:59 +0x37 = template +0x07
    b.manual_target_id = 0;                                           // .c:60-61 +0x3c side, +0x2c = 0xffff
    b.manual_target_is_bldg = false;
    b.manual_target_is_air = false;
    b.seller40 = side;                                                // .c:62 +0x40
    b.death3b = 0;                                                    // .c:74-81 +0x39..+0x3f
    b.burn_timer = 0;
    b.anim3f = 0;
    b.anim3e = 0;
    b.emitter_mask = 0;                                               // +0x4c: the slot was zeroed by 0x46bdb0
    // .c:80-82: +0x28 = template +0x58 (0x8000 for missing concrete is set by the caller, .c:83-87)
    const bool degrade = b.degrades_no_concrete;
    set_flags28(b, bt.default_bldg_flags);
    b.degrades_no_concrete = degrade;
    b.age41 = 0xffu;                                                  // .c:88
    b.atk50 = 0xff;                                                   // .c:61-64 +0x50 = 0xff, +0x52 = 0xffff
    b.atk52_id = 0;
    b.x_fp = (b.tile_x * 32) << 16;                                   // .c:91 +0x00 = x << 21
    b.y_fp = (b.tile_y * 32 + static_cast<int>(bt.y_pixel_offset)) << 16;   // .c:92-96
    init_extent_bytes(w, bt, b);                                     // .c:97-124
    if (!no_anim && anim1_frames(gd, b.type) != 0) {                  // .c:125-129 (DAT_00714a98[type])
        b.anim3e = 0;
        b.bflags |= kFBuildAnim;
        for (int k = 0; k < 4; ++k) b.rawx[0x44 + k] = static_cast<uint8_t>(w.tick >> (8 * k));   // +0x44 = tick
    }
    // (the object index: 0x4563b0 takes it from the side's pool 0x46bd40 before 0x4563ef, create_building_4563b0)
    // .c:136-183: the first building of a primary behaviour takes the slot and | 0x80
    const int k = primary_slot_for_behaviour(bt.behavior);
    auto& ec = w.economy[side];
    if (k >= 0 && find_index_by_id(w, ec.primary_bldg_id[static_cast<size_t>(k)]) < 0) {
        ec.primary_bldg_id[static_cast<size_t>(k)] = b.id;
        b.is_primary = true;
    }
    // .c:185-189: not a copy, a primary construction yard, param 7 == 0 -> the yard's +0x28 |= 0x20 (crane)
    if (!no_anim && !no_crane) {
        const int cy = find_index_by_id(w, ec.primary_bldg_id[0]);
        if (cy >= 0) B(w, cy).bflags |= kFAnim2Once;
    }
    orig_44dbd0_take_over_units(w, gd, bi);                          // .c:193 0x44dbd0
    BuildingEntity& v = B(w, bi);
    v.orig_init = true;
    sync_mirror(v);
}

void orig_init_untracked(GameWorld& w, const GameData& gd) {
    auto& bs = w.mission.buildings;
    bool any = false;
    for (const auto& b : bs) {
        if (b.alive && !b.orig_init) { any = true; break; }
    }
    if (!any) return;
    // [bridge] buildings made outside orig_4563ef_init (.MAP buildings, tests, tools). A preset is_primary
    // claims its slot first; the others follow 0x4563ef.c:136-183 in list order.
    for (int pass = 0; pass < 2; ++pass) {
        for (auto& b : bs) {
            if (!b.alive || b.orig_init || b.type >= gd.buildings.size()) continue;
            const uint8_t side = b.side & 7u;
            const int k = primary_slot_for_behaviour(gd.buildings[b.type].behavior);
            if (k < 0) continue;
            auto& slot = w.economy[side].primary_bldg_id[static_cast<size_t>(k)];
            if (pass == 0 && !b.is_primary) continue;
            if (find_index_by_id(w, slot) < 0) slot = b.id;
        }
    }
    for (auto& b : bs) {
        if (!b.alive || b.orig_init || b.type >= gd.buildings.size()) continue;
        const auto& bt = gd.buildings[b.type];
        const uint8_t side = b.side & 7u;
        const uint32_t keep = b.bflags;
        const bool rep = b.repairing, degr = b.degrades_no_concrete, ent = b.being_entered, cap = b.was_captured;
        set_flags28(b, bt.default_bldg_flags | keep);                // .c:80-82
        b.repairing = rep;
        b.degrades_no_concrete = degr;
        b.being_entered = ent;
        b.was_captured = cap;
        if (b.x_fp == 0 && b.y_fp == 0) {                             // .c:91-96
            b.x_fp = (b.tile_x * 32) << 16;
            b.y_fp = (b.tile_y * 32 + static_cast<int>(bt.y_pixel_offset)) << 16;
        }
        b.seller40 = side;
        init_extent_bytes(w, bt, b);
        if (b.build_anim_frame >= 0 && (b.bflags & (kFBuildAnim | kFSellAnim)) == 0) {
            b.bflags |= kFBuildAnim;                                  // a building made mid build-up
            b.anim3e = static_cast<uint8_t>(std::min(255, b.build_anim_frame * 3));
        }
        const int k = primary_slot_for_behaviour(bt.behavior);
        b.is_primary = (k >= 0 && w.economy[side].primary_bldg_id[static_cast<size_t>(k)] == b.id);
        b.orig_init = true;
        sync_mirror(b);
    }
}

// ---------------------------------------------------------------------------------------------
// 0x456ee0 SellBuilding
// ---------------------------------------------------------------------------------------------
bool orig_456ee0_sell(GameWorld& w, const GameData& gd, AudioEngine* audio, int bi) {
    BuildingEntity& b = B(w, bi);                                     // 0x456ee0.c:20 0x4a4740(side, index)
    if (!b.alive || b.type >= gd.buildings.size()) return false;
    const uint32_t f = flags28(b);
    if ((f & kFEntered) != 0 || b.bst == 0x11) return false;          // .c:21-22
    const uint8_t side = b.side & 7u;
    const uint8_t c = static_cast<uint8_t>(anim1_frames(gd, b.type) * 3u);   // .c:23 DAT_00714a98[type] * 3
    b.anim3e = c;                                                     // .c:24
    if (c == 0) {
        b.bflags |= kFSold;                                           // .c:25-26
    } else {
        b.bflags |= kFSellAnim;                                       // .c:28-34
        b.anim3e = static_cast<uint8_t>(c - 1);
        b.seller40 = side;                                            // +0x40 = side, +0x44 = tick, +0x42 = index
        const uint32_t t = w.tick;                                    // (+0x42 / +0x44: only events read them: rawx)
        for (int k = 0; k < 4; ++k) b.rawx[0x44 + k] = static_cast<uint8_t>(t >> (8 * k));
        b.rawx[0x42] = static_cast<uint8_t>(b.obj_index);
        b.rawx[0x43] = static_cast<uint8_t>(b.obj_index >> 8);
        b.selected = false;                                           // +0x35 = 0
    }
    sync_mirror(b);
    if (side == w.player_side() && gd.buildings[b.type].behavior != 0x0e) {   // .c:36-42 H/O/S_SELL (presentation)
        w.play_eva_voice("SELL", audio);
    }
    return true;
}

// ---------------------------------------------------------------------------------------------
// 0x49ca10 KillBuilding(side, index, noSurvivors)
// ---------------------------------------------------------------------------------------------
void orig_49ca10_kill_building(GameWorld& w, const GameData& gd, AudioEngine* audio, int bi, bool no_survivors) {
    BuildingEntity* b = &B(w, bi);
    if (!b->alive || b->type >= gd.buildings.size()) return;
    const auto& bt = gd.buildings[b->type];
    const uint8_t side = b->side & 7u;
    b->selected = false;                                              // 0x49ca10.c:39 +0x35 = 0
    const int exp = static_cast<int>(bt.death_explosion);             // .c:41 template +0x4f (signed char)
    if (exp >= 0) {
        const uint32_t mask = bt.impassable_mask;                     // .c:44 template +0x54
        const int x0 = x0_px(*b);                                     // .c:45
        const int y0 = y0_px(gd, *b);                                 // .c:46-47
        uint32_t nbits = 0;                                           // .c:48-56
        for (int k = 0; k < 16; ++k) nbits += (mask >> k) & 1u;
        // .c:57 0x46f540 sound at the square (presentation)
        if (audio && exp < static_cast<int>(gd.explosions.size())) {   // the explosion's own sample (+0x781e5c)
            const std::string wav = gd.get_sample_wav(gd.explosions[exp].sound_id);
            if (!wav.empty()) w.play_sfx_at(audio, wav, x0, y0);
        }
        if (bt.screen_shake_on_destroy != 0) w.screen_shake_ticks = 10;   // .c:58-60 DAT_005178d8 = 10
        // .c:76-80: debris origin = (x0, y0) + half the art (image +0x1a width, +0x19 height) of body frame 0
        // of the template's art group (0x6e5c40), else its foundation image (0x6e5880)
        const SpriteR16* dimg = (bt.art_group >= 0 && bt.art_group < 120)
                                    ? (gd.building_body[bt.art_group][0] ? gd.building_body[bt.art_group][0]
                                                                         : gd.building_foundation[bt.art_group])
                                    : nullptr;
        const int cx = (x0 & 0xffff) + (dimg ? (dimg->aligned_w >> 1) : 0);
        const int cy = (y0 & 0xffff) + (dimg ? (dimg->aligned_h >> 1) : 0);
        for (uint32_t n = 0; n < nbits * 2u; ++n) {                   // .c:61-112
            uint32_t r1 = 0, r2 = 0;
            do {                                                      // .c:64-67 rejection sampling of the square
                r1 = w.sim_rand();                                    // 0x1b88
                r2 = w.sim_rand();                                    // 0x1b89
            } while ((mask & (1u << ((r1 & 3u) + (r2 & 3u) * 4u))) == 0u);
            const uint32_t r3 = w.sim_rand();                         // 0x1b8e x offset
            const uint32_t r4 = w.sim_rand();                         // 0x1b8f y offset
            const uint32_t r5 = w.sim_rand();                         // 0x1b90 delay flag
            const int ex = static_cast<int>((r1 & 3u) * 32u) + x0 + static_cast<int>(r3 & 0x1fu);
            const int ey = static_cast<int>((r2 & 3u) * 32u) + y0 + static_cast<int>(r4 & 0x1fu);
            // .c:73-74 0x456df0(side, exp, x, y, 0, 0x20, (r5 & 0x1f) != 0): flag 0x20 with the delay byte
            // [bridge s03] our explosion model: 0x20 + frame_delay -1 = starts one step late
            const uint32_t delayed = ((r5 & 0x1fu) != 0u) ? 0x20u : 0u;
            w.spawn_explosion(exp, side, ex << 16, ey << 16, gd, (n == 0) ? audio : nullptr, 0, delayed);
            if (delayed != 0u && !w.explosions.empty()) w.explosions.back().frame_delay = -1;
            if (gd.special_indices.num_debris != 0) {                 // .c:75 DAT_006d6109
                const uint32_t r6 = w.sim_rand();                     // 0x1b9c debris type
                const uint32_t r7 = w.sim_rand();                     // 0x1b9e delay
                const uint8_t dw = gd.special_indices.wart_debris[r6 % gd.special_indices.num_debris];
                const int bidx = w.spawn_bullet(side, dw, cx << 16, cy << 16, cx << 16, cy << 16, 0, false, gd,
                                                static_cast<uint16_t>((r7 & 0xfu) + 8u), 0);   // .c:88 0x456a30
                if (bidx >= 0 && bidx < static_cast<int>(w.projectiles.size())) {   // .c:89-109
                    auto& dp = w.projectiles[static_cast<size_t>(bidx)];
                    dp.vx_fp = (static_cast<int>(w.sim_rand() & 0x1fu) - 16) * 0x2000;   // 0x1ba5 +0x38
                    dp.vy_fp = (static_cast<int>(w.sim_rand() & 0x1fu) - 16) * 0x2000;   // 0x1ba6 +0x3c
                    dp.z_fp = static_cast<int32_t>(w.sim_rand() & 3u) << 16;             // 0x1ba7 +0x5c
                    dp.vz_fp = (-2 - static_cast<int>(w.sim_rand() & 1u)) * 0x10000;     // 0x1ba8 +0x64
                    dp.flags |= 0x0402u;   // +0x34 |= 0x400 (bounce); 0x02 = our ground-shadow bit (s03)
                }
            }
            b = &B(w, bi);
        }
    }
    b = &B(w, bi);
    b->death3b = 0x1e;                                                // .c:115
    if (no_survivors) b->bflags |= kFNoSurvivors;                     // .c:116-118
    set_bstate(*b, 0x11);                                             // .c:119
    sync_mirror(*b);
}

// ---------------------------------------------------------------------------------------------
// 0x4979a0 / 0x8d59e0 survivors
// ---------------------------------------------------------------------------------------------
bool orig_4979a0_walk_out(GameWorld& w, uint8_t* px_, uint8_t* py_) {
    const auto& m = w.mission;
    const uint8_t by = *py_, bx = *px_;                               // 0x4979a0.c:13-14
    int y = static_cast<int>(by) - 1;                                 // .c:15-17: max(0, y - 1)
    if (y < 1) y = 0;
    int yend = static_cast<int>(by) + 2;                              // .c:18-20: min(y + 2, H - 1), exclusive
    if (m.height - 1 <= yend) yend = m.height - 1;
    int x = static_cast<int>(bx) - 1;                                 // .c:21-22
    if (x < 1) x = 0;
    int xend = static_cast<int>(bx) + 2;                              // .c:23-26
    if (m.width - 1 <= xend) xend = m.width - 1;
    for (int yy = y & 0xff; yy < yend; yy = (yy + 1) & 0xff) {       // .c:29-48
        for (int xx = x & 0xff; xx < xend; xx = (xx + 1) & 0xff) {
            const uint32_t f = m.at(xx, yy).oflags;
            if ((f & 0x3f8u) == 0 && (f & 0x2000u) != 0) {            // .c:33-34
                *px_ = static_cast<uint8_t>(xx);
                *py_ = static_cast<uint8_t>(yy);
                if ((w.sim_rand() & 1u) != 0) return true;            // .c:37-40 (0xdc1)
            }
        }
    }
    return !(*px_ == bx && *py_ == by);                               // .c:49-52
}

void orig_8d59e0_survivors(GameWorld& w, const GameData& gd, int bi) {
    BuildingEntity* b = &B(w, bi);
    if (b->type >= gd.buildings.size()) return;
    const auto& bt = gd.buildings[b->type];
    const uint8_t side = b->side & 7u;
    // 0x8d59e0.c:38: template +0x59 & 2 (flags 0x200) and not +0x28 & 0x2000
    if ((bt.default_bldg_flags & 0x200u) == 0 || (flags28(*b) & kFNoSurvivors) != 0) return;
    b->bflags |= kFSurvivorsDone;                                     // .c:40
    const size_t nunits = gd.units.size();
    if (nunits == 0) return;
    // .c:42-51: the first infantry template (+0x11) is the fallback; .c:52-60: the first one the side's
    // house may own (template +0x00 >> house bit, table 0x8cd4f0[side] = the side's house)
    int fallback = -1;
    for (size_t t = 0; t < nunits; ++t) {
        if (gd.units[t].is_infantry != 0) { fallback = static_cast<int>(t); break; }
    }
    const uint8_t house = w.mission.side_house[side] & 7u;
    int type = -1;
    for (size_t t = 0; t < nunits; ++t) {
        if (gd.units[t].is_infantry != 0 && ((static_cast<uint32_t>(static_cast<int8_t>(gd.units[t].side_mask)) >> house) & 1u) != 0) {
            type = static_cast<int>(t);
            break;
        }
    }
    if (type < 0) type = fallback;                                    // .c:61-62
    if (type < 0) return;
    const int x_fp = b->x_fp;                                         // .c:64-67
    const uint32_t y_px = static_cast<uint32_t>(px(b->y_fp));
    const uint32_t mask = bt.impassable_mask;                         // template +0x54
    const uint32_t yoff = bt.y_pixel_offset;
    const int bcost = w.sim_bldg_cost(b->type, side, gd);    // .c:68 0x8dc520(type, 0, side)
    int icost = w.sim_unit_cost(type, side, gd);                 // .c:69 0x8dc4b0
    const uint32_t limit = static_cast<uint32_t>(gd.vars.infantry_release_limit);   // .c:70 DAT_0098612a
    if (icost == 0) icost = 1;                                        // .c:71-74
    uint32_t count = static_cast<uint32_t>((bcost / 3) / icost);      // .c:75
    if (static_cast<int>(limit) < static_cast<int>(count)) count = limit;   // .c:76-78
    if (count == 0) return;
    const uint32_t chance = static_cast<uint32_t>(gd.vars.infantry_release_chance);   // .c:80 DAT_00986129
    int32_t xs = x_fp;
    if (xs < 0) xs += 0x1fffff;                                       // .c:81-83
    const int bxt = static_cast<int8_t>(static_cast<uint8_t>(static_cast<uint32_t>(xs) >> 0x15));   // local_5c
    const int tries_max = static_cast<int>(limit * chance);
    int tries = 0;
    uint32_t placed = 0;
    do {                                                              // .c:86-110
        for (;;) {
            ++tries;                                                  // .c:88
            const uint32_t r = w.sim_rand();                          // .c:89 (0xd85)
            const uint8_t sx = static_cast<uint8_t>((r & 3u) + static_cast<uint32_t>(bxt));   // .c:90-92 bVar3
            const uint32_t sy = ((r & 0xfu) >> 2) + ((y_px - yoff) >> 5);                    // .c:93 uVar15
            uint8_t wx = sx;
            uint8_t wy = static_cast<uint8_t>(sy);
            const bool walk = orig_4979a0_walk_out(w, &wx, &wy);       // .c:95
            bool ok = ((mask >> (r & 0xfu)) & 1u) != 0 && walk;       // .c:96
            const uint8_t sy8 = static_cast<uint8_t>(sy);
            if (ok) {
                // .c:101-103: the building square itself must not carry 0x3e8 (units / infantry / 0x8)
                const uint32_t f = w.mission.in_bounds(sx, sy8) ? w.mission.at(sx, sy8).oflags : 0x3e8u;
                if ((f & 1000u) != 0) ok = false;
            }
            if (!ok) {
                if (tries < tries_max) continue;                      // LAB_008d5c66 -> retry
                break;                                                // tries used up: next survivor
            }
            if (tries < tries_max) {                                  // .c:104-107 0x455870(side, type, sq, walked sq)
                origair::orig_455870_add_unit(w, gd, side, static_cast<uint8_t>(type), sx, sy8, wx, wy, 0, 0);
            }
            break;
        }
        ++placed;                                                     // .c:109
    } while (placed < count);                                         // .c:110
}

// ---------------------------------------------------------------------------------------------
// Building states 4 / 5 / 6
// ---------------------------------------------------------------------------------------------
namespace {

// 0x4975d0 AttackUnit (state 4): 1 while the unit target is valid and attackable
bool orig_4975d0(GameWorld& w, const GameData& gd, AudioEngine* audio, int bi) {
    BuildingEntity& b = B(w, bi);
    if (b.manual_target_id == 0 || b.manual_target_is_bldg) return false;   // .c:19 +0x2c == 0xffff
    const origcombat::ObjRef t = origcombat::resolve_target(w, b.manual_target_id, b.manual_target_is_air);
    if (t.kind != origcombat::kObjUnit && t.kind != origcombat::kObjAir) return false;   // .c:24 kind 1
    const auto& u = w.mission.units[static_cast<size_t>(t.index)];
    if (u.st == 0x11) return false;                                   // .c:24
    const bool air = (u.uflags & 0x40u) != 0;                         // .c:25 +0x08 & 0x40
    if (!origcombat::orig_497140_can_bldg_attack_tile(w, gd, b, u.bf_x, u.bf_y, air)) return false;   // .c:26-29
    if (b.fire_cooldown == 0) {                                       // .c:31-39
        origcombat::orig_496030_bldg(w, gd, audio, bi, px(u.x_fp), px(u.y_fp), u.side & 7u, t, 1);
    }
    return true;
}

// 0x4976b0 AttackBuilding (state 5)
bool orig_4976b0(GameWorld& w, const GameData& gd, AudioEngine* audio, int bi) {
    BuildingEntity& b = B(w, bi);
    if (b.manual_target_id == 0 || !b.manual_target_is_bldg) return false;   // .c:20-22
    const origcombat::ObjRef t = origcombat::resolve_target(w, -b.manual_target_id, false);
    if (t.kind != origcombat::kObjBldg) return false;                 // .c:30-38 (kind 2, not state 0x11)
    const BuildingEntity& tb = w.mission.buildings[static_cast<size_t>(t.index)];
    // 0x497490: closest square of the target to this building's origin square, then 0x497140
    const int ox = x0_px(b) + 0x10, oy = y0_px(gd, b) + 0x10;
    int cx = 0, cy = 0;
    origcombat::orig_497390_closest_bldg_tile(gd, tb, sq(ox), sq(oy), &cx, &cy);
    if (!origcombat::orig_497140_can_bldg_attack_tile(w, gd, b, cx, cy, false)) {
        return true;                                                  // .c:39-41 "Building out of range" assertion
    }
    if (b.fire_cooldown == 0) {                                       // .c:42-48
        origcombat::orig_496030_bldg(w, gd, audio, bi, cx * 32 + 16, cy * 32 + 16, tb.side & 7u, t, 2);
    }
    return true;
}

// 0x497090 AttackTile (state 6): fire at the square +0x14 / +0x15 when 0x497140 reaches it and the reload
// +0x37 is 0; the state stays 6 (returns 1). No code of the binary enters building state 6: 0x49e120 is
// only called with 2 / 4 / 5 / 0x11 (call sites 0x44b1d8, 0x457729, 0x4585cd, 0x4586c8, 0x46d8b7, 0x46d989,
// 0x49b888, 0x49bce1, 0x49cdc7) and no "mov [reg+0x30], 6" exists in .text / .p_text; ProcessOrder has no
// building attack-square case. Kept for completeness.
void orig_497090(GameWorld& w, const GameData& gd, AudioEngine* audio, int bi) {
    BuildingEntity& b = B(w, bi);
    const uint8_t x = b.sq14x, y = b.sq14y;                          // 0x497090.c:20
    if (!origcombat::orig_497140_can_bldg_attack_tile(w, gd, b, x, y, false)) return;
    if (b.fire_cooldown != 0) return;                                 // .c:22 +0x37
    origcombat::orig_496030_bldg(w, gd, audio, bi, x * 0x20 + 0x10, y * 0x20 + 0x10, 0xff, origcombat::ObjRef{}, 0);   // .c:23-24
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// UpdateBuilding 0x49b7f0
// ---------------------------------------------------------------------------------------------
bool orig_49b7f0_update_building(GameWorld& w, const GameData& gd, AudioEngine* audio, int bi) {
    BuildingEntity* b = &B(w, bi);
    if (b->type >= gd.buildings.size()) return true;
    const auto& bt = gd.buildings[b->type];
    const uint32_t thp = static_cast<uint32_t>(bt.max_hp);            // template +0x00 (0x6dc540)
    uint32_t f = flags28(*b);
    if ((f & 6u) == 0) {                                              // 0x49b7f0.c:29-41 anim2
        if ((f & 0x30u) != 0 && (f & 0x40u) != 0 && static_cast<int32_t>(thp >> 1) <= b->hp) {
            b->anim3f = static_cast<uint8_t>(b->anim3f + 1);          // .c:33
            const uint32_t delay = bt.anim2_frame_delay;              // template +0x85
            if (delay != 0u && anim2_frames(gd, bt.anim2_group) <= static_cast<uint32_t>(b->anim3f) / delay) {
                b->anim3f = 0;                                        // .c:36
                if ((f & kFAnim2Once) != 0) b->bflags &= ~kFAnim2Once;   // .c:36-39
            }
        }
    } else if ((f & kFBuildAnim) == 0) {                              // .c:42-52 sale (anim1 backwards)
        const uint8_t c = b->anim3e;
        if (c == 1 || (bt.behavior == 2 && c == 0x3c)) {              // .c:44-45 (yard: stop at frame 20)
            set_bstate(*b, 0x11);                                     // .c:46
            b->bflags |= kFSold;                                      // .c:47
        } else {
            b->anim3e = static_cast<uint8_t>(c - 1);                  // .c:50
        }
    } else {                                                          // .c:53-61 build-up
        b->anim3e = static_cast<uint8_t>(b->anim3e + 1);
        if (anim1_frames(gd, bt.anim1_group) <= static_cast<uint32_t>(b->anim3e / 3)) {   // DAT_00714a98[+0x8a]
            b->bflags &= ~(kFBuildAnim | kFSellAnim);                 // .c:58 & 0xfffffff9
        }
    }
    origcombat::orig_49b7f0_reload_and_target(w, gd, bi);            // .c:62-80
    b = &B(w, bi);
    f = flags28(*b);
    if ((f & kFSurvivorsDone) == 0 && (f & kFSellAnim) != 0 &&      // .c:82-87
        static_cast<uint32_t>(b->anim3e / 3) == bt.anim1_split) {     // template +0x89
        b->bflags |= kFSurvivorsNow;
    }
    if ((b->bflags & kFSurvivorsNow) != 0 && (b->bflags & kFSurvivorsDone) == 0) {   // .c:88-91
        orig_8d59e0_survivors(w, gd, bi);
        b = &B(w, bi);
        b->bflags &= ~kFSurvivorsNow;
    }
    if (static_cast<int32_t>(thp >> 1) < b->hp && b->degrades_no_concrete && (w.tick & 0xfu) == 0) {   // .c:92-96
        --b->hp;
    }
    const uint32_t f9 = flags28(*b);                                  // .c:97
    if ((f9 & kFSold) != 0 && (f9 & kFSoldRefund) == 0) {             // .c:98-102 -> 0x44b1d0
        set_bstate(*b, 0x11);
        b->bflags |= kFSoldRefund;
        sync_mirror(*b);
        return true;
    }
    if (((w.tick ^ (static_cast<uint32_t>(b->obj_index) & 0xffffu)) & 7u) == 0) {   // .c:103-110
        const uint32_t a = static_cast<uint32_t>(b->age41) + 1u;
        b->age41 = static_cast<uint8_t>(a < 0x100u ? a : 0xffu);
    }
    if ((f9 & kFHit) != 0) {                                          // .c:111-114
        b->age41 = 0;
        b->bflags &= ~kFHit;
    }
    // .c:115-150 BUILEXP fire / smoke points while +0x3d burns
    if (b->burn_timer != 0 && (bt.default_bldg_flags & 0x200u) != 0 && b->bst != 0x11 &&
        (flags28(*b) & 6u) == 0) {
        const BuilExpRecord* rec = (b->type < gd.builexp.size()) ? &gd.builexp[b->type] : nullptr;
        const uint32_t cnt = rec ? rec->count : 0u;                   // DAT_0077d3a0[type * 0x21]
        // .c:121-124: image = body frame 0 of the art group (0x6e5c40), else its foundation (0x6e5880);
        // its +0x19 byte (the art height, our aligned_h) is subtracted from y
        const SpriteR16* ref_spr = (bt.art_group >= 0 && bt.art_group < 120)
                                       ? (gd.building_body[bt.art_group][0] ? gd.building_body[bt.art_group][0]
                                                                            : gd.building_foundation[bt.art_group])
                                       : nullptr;
        const int spr_h = (ref_spr && ref_spr->aligned_h > 0) ? static_cast<int>(ref_spr->aligned_h)
                                                              : static_cast<int>(bt.y_pixel_offset);
        for (uint32_t k = 0; k < cnt && k < 8u; ++k) {                // .c:119-145
            const uint32_t r = w.sim_rand();                          // .c:126 (0x1953)
            const uint32_t period = rec->period[k] != 0 ? rec->period[k] : 1u;   // DAT_0077d3b9 (0 would trap)
            if ((((r & 1u) + w.tick) % period) == 0u && ((b->emitter_mask >> k) & 1u) != 0u) {   // .c:127-128
                const int ex = static_cast<int>(rec->offset_x[k]) + px(b->x_fp);                  // .c:129-135
                const int ey = static_cast<int>(rec->offset_y[k]) + px(b->y_fp) - spr_h;
                w.spawn_explosion(rec->explosion_type[k], b->side, ex << 16, ey << 16, gd, nullptr);
                b = &B(w, bi);
            }
            const uint32_t r2 = w.sim_rand();                         // .c:137 (0x1957)
            if (((r2 & 0x7fu) == 0u && b->burn_timer < 0x32u) || static_cast<int32_t>(thp >> 1) < b->hp) {
                b->emitter_mask = static_cast<uint8_t>(b->emitter_mask & ~(1u << k));   // .c:138-142
            }
        }
        if ((w.tick & 3u) == 0u) b->burn_timer = static_cast<uint8_t>(b->burn_timer - 1);   // .c:147-149
    }
    sync_mirror(*b);
    switch (b->bst) {                                                 // .c:151
        case 2:                                                       // .c:152-160
            if (bt.primary_weapon == -1) return true;
            if ((static_cast<uint32_t>(b->obj_index) & 7u) == (w.tick & 7u) || b->manual_target_id != 0) {
                origcombat::orig_496790_bldg(w, gd, audio, bi);
            }
            return true;
        case 4:                                                       // .c:164-166, :197-200
            if (!orig_4975d0(w, gd, audio, bi)) set_bstate(B(w, bi), 2);
            return true;
        case 5:                                                       // .c:167-169, :197-200
            if (!orig_4976b0(w, gd, audio, bi)) set_bstate(B(w, bi), 2);
            return true;
        case 6:                                                       // .c:170-172
            orig_497090(w, gd, audio, bi);
            return true;
        case 0x11: {                                                  // .c:173-195, disasm 0x49bd06-0x49be13
            if ((b->bflags & kFNoMapClear) == 0 && b->death3b == 0x19) {   // .c:174-176: 5th tick of the countdown
                orig_8d59e0_survivors(w, gd, bi);
                b = &B(w, bi);
            }
            if (b->death3b != 0) {                                    // .c:177-180
                b->death3b = static_cast<uint8_t>(b->death3b - 1);
                return true;
            }
            if (gd.special_indices.bgrp_barrel >= 0 &&
                bt.building_group == static_cast<uint8_t>(gd.special_indices.bgrp_barrel)) {   // .c:181 DAT_006d60e0
                // Gruntmods 0x8fc840: not being sold / entered (+0x28 & 0x1000004) and weapon DAT_006d60ee != 0xff:
                // 0x49d2e0(x + 16, y - 16, 0, weapon, side, 0xffff, 0) (disasm 0x49bd51-0x49bd7f, 0x8fc6e0)
                if ((flags28(*b) & 0x1000004u) == 0 && gd.special_indices.wart_barrel != 0xffu) {
                    const int dx = px(b->x_fp) + 0x10, dy = px(b->y_fp) - 0x10;
                    const uint8_t bside = b->side & 7u;
                    w.damage_tiles_49d2e0(dx, dy, 0, gd.special_indices.wart_barrel, bside, 0, gd, audio);
                    b = &B(w, bi);
                }
            }
            // .c:185-187 / disasm 0x49bd87-0x49bd9b: 0x46d9a0(type, index) on the side
            orig_46d9a0_remove_primary(w, gd, b->side & 7u, b->type, b->id);
            // .c:188-194 0x44dee0 (unless +0x28 & 0x10000): done by orig_458e90_building_removed
            return false;                                             // disasm 0x49be01 xor al, al
        }
        default:
            return true;                                              // .c:161-163 "Invalid building state"
    }
}

// ---------------------------------------------------------------------------------------------
// 0x458e90.c:96-112: the dispatcher after UpdateBuilding returned 0
// ---------------------------------------------------------------------------------------------
// 0x44f2f0 RemoveBuildingSkirt(x, y, type), called by 0x44dee0 for a template with flag 0x200000: the two
// bottom rows of the building (row y + (+0x86 >> 5) - 2), +0x87 >> 5 (2 or 3) squares wide. A square without
// concrete draws 1 sim_rand (unused, line 0x971) and gets its map tile back (+0x02 -> +0x00); one with
// concrete gets tile 0x28b.
void orig_44f2f0_remove_skirt(GameWorld& w, const BuildingTemplate& bt, int x, int y) {
    const int wt = bt.width_px >> 5;
    if (wt != 2 && wt != 3) return;                                   // "Building %s can't have a skirt"
    const int y0 = static_cast<uint8_t>(y + (bt.height_px >> 5) - 2);
    for (int r = 0; r < 2; ++r) {
        for (int c = 0; c < wt; ++c) {
            if (!w.mission.in_bounds(x + c, y0 + r)) continue;
            auto& t = w.mission.at(x + c, y0 + r);
            if ((t.oflags & 0x800u) == 0) {
                (void)w.sim_rand();
                t.tile_index = t.orig_tile_index;
            } else {
                t.tile_index = 0x28b;
            }
        }
    }
}

void orig_458e90_building_removed(GameWorld& w, const GameData& gd, AudioEngine* audio, int bi) {
    (void)audio;
    BuildingEntity& b = B(w, bi);
    const uint8_t side = b.side & 7u;
    const uint32_t f = flags28(b);
    if ((f & kFSoldRefund) != 0 && b.type < gd.buildings.size()) {   // .c:97-109
        uint32_t v = static_cast<uint32_t>(w.sim_bldg_cost(b.type, side, gd));   // 0x8dc520(type, 0, side)
        if (gd.buildings[b.type].behavior == 4) {                     // refinery: minus the free harvester
            v -= static_cast<uint32_t>(w.sim_unit_cost(gd.special_indices.unit_harvester, side, gd));   // 0x8dc4b0
        }
        w.economy[side].cash_drip += static_cast<int32_t>(v >> 1);   // 0x46c7b0(v >> 1): +0x24260 += v
    }
    const int bid = b.id;
    const uint8_t btype = b.type;
    // 0x44dee0 (map; 0x49b7f0.c:188-194 unless +0x28 & 0x10000) and 0x46bdb0 (out of the list, slot to the
    // free list). 0x44dee0.c:9-11: the skirt goes with the squares.
    if ((b.bflags & kFNoMapClear) == 0 && btype < gd.buildings.size() &&
        (gd.buildings[btype].default_bldg_flags & 0x200000u) != 0) {
        orig_44f2f0_remove_skirt(w, gd.buildings[btype], b.tile_x, b.tile_y);
    }
    b.alive = false;
    b.selected = false;
    if (b.obj_index != 0xFFFFu) origmove::orig_46bdb0_free_index(w, b.obj_pool_side, b.obj_index);
    b.obj_index = 0xFFFFu;
    b.obj_pool_side = 0xFF;
    // [bridge, presentation] the building shown as upgrading moves to another building of the group
    auto& ec = w.economy[side];
    if (ec.upgrade_bldg_id == bid && btype < gd.buildings.size()) {
        const uint8_t grp = gd.buildings[btype].building_group;
        int next_ub = 0;
        for (const auto& ob : w.mission.buildings) {
            if (ob.alive && (ob.side & 7u) == side && ob.type < gd.buildings.size() &&
                gd.buildings[ob.type].building_group == grp) {
                next_ub = ob.id;
                break;
            }
        }
        if (next_ub != 0) {
            ec.upgrade_bldg_id = next_ub;
            ec.upgrading_group = grp;
        } else {
            // the upgrade slot +0x265f8 itself is refunded and cleared by DoIconBuild's 0x4431d0 check
            // (0x446b6c, orig_production.cpp) on the next tick
            ec.upgrade_bldg_id = 0;
        }
    }
    w.rebuild_occupancy(gd);
    w.validate_side_queues_and_prereqs(side, gd);                    // .c:111 0x46be50
    if (side == w.player_side()) w.refresh_viewer_sidebar_lists(gd);
}

// ---------------------------------------------------------------------------------------------
// 0x46d6d0 CaptureBuilding(side, newSide, index)
// ---------------------------------------------------------------------------------------------
bool orig_46d6d0_capture(GameWorld& w, const GameData& gd, AudioEngine* audio, int bi, uint8_t new_side) {
    (void)audio;
    new_side &= 7u;
    BuildingEntity* b = &B(w, bi);
    if (!b->alive || b->type >= gd.buildings.size()) return false;
    if ((flags28(*b) & 0xcu) != 0) return false;                      // 0x46d6d0.c:33-35 being sold
    const uint8_t old_side = b->side & 7u;
    const auto& bt = gd.buildings[b->type];
    const uint16_t old_index = b->obj_index;
    // .c:39-41 0x44dee0: the old object's squares are cleared (it gets +0x28 & 0x10000 below, so
    // on_map() is false for it and rebuild_occupancy drops its marks) and its skirt removed (0x44f2f0)
    if ((bt.default_bldg_flags & 0x200000u) != 0) orig_44f2f0_remove_skirt(w, bt, b->tile_x, b->tile_y);
    // .c:45-50 0x4563b0(newSide, type, x, y, 0, 1, 1): a new object at the tail of the new side's list (no
    // concrete, no free harvester, no crane; counters, 0x44dac0, 0x4563ef, the skirt); nothing when the new
    // side is gone or its pool is full (.c:46-48)
    const int ni = w.create_building_4563b0(new_side, b->type, b->tile_x, b->tile_y, false, true, true, gd);
    if (ni < 0) return false;
    b = &B(w, bi);
    const BuildingEntity old_copy = *b;
    {
        // .c:51-58: the first 0x7c bytes of the old object are copied over the new one
        BuildingEntity& n = B(w, ni);
        const uint16_t keep_index = n.obj_index;
        const uint8_t keep_pool = n.obj_pool_side;
        const int keep_id = n.id;
        const bool slot_primary = n.is_primary;                       // set by 0x4563ef, overwritten by the copy
        (void)slot_primary;
        n = old_copy;
        n.id = keep_id;
        n.side = new_side;
        n.obj_index = keep_index;                                     // .c:59 +0x42 = new index
        n.obj_pool_side = keep_pool;
        n.seller40 = new_side;                                        // .c:60 +0x40
        n.orig_init = true;
        n.atk50 = 0xff;                                               // .c:61-62 +0x50 = 0xff, +0x52 = 0xffff
        n.atk52_id = 0;
        // .c:63-66 +0x35 selection is kept
        if (n.is_primary) {                                           // .c:77-79: copied 0x80 -> & 0xffffff6f
            n.is_primary = false;
            n.bflags &= ~kFAnim2Loop;
        }
        n.repairing = false;                                          // .c:80 & 0xfefffffe | 0x2000000
        n.being_entered = false;
        n.was_captured = true;
    }
    w.step_economy_and_production(gd, audio, 1u);                     // .c:67 0x44abe0: money tick + storage, every side
    if (bt.behavior == 4 || bt.behavior == 5) {                       // .c:68-73 refinery / silo (disasm 0x46d876-0x46d8a5)
        const uint32_t cap = static_cast<uint32_t>(w.get_storage_capacity(old_side, gd));   // +0x24258 just recomputed
        const uint32_t stolen = (cap != 0) ? (static_cast<uint32_t>(w.economy[old_side].spice) * 2000u) / cap : 0u;
        w.economy[new_side].spice_drip += static_cast<int32_t>(stolen);   // 0x46c790 on the new side
        w.spend_money(old_side, static_cast<int32_t>(stolen));             // 0x46c720 on the old side
    }
    b = &B(w, bi);
    b->death3b = 1;                                                   // .c:74
    set_bstate(*b, 0x11);                                             // .c:75
    b->bflags |= 0x110000u;                                           // .c:76 (0x10000: squares already cleared)
    b->selected = false;
    sync_mirror(*b);
    const uint16_t new_index = B(w, ni).obj_index;
    // the statistics (+0x24a0c / +0x25418 / +0x24c94 / +0x24784) belong to the engineer state (0x497b90.c:1355-1366),
    // not to 0x46d6d0: an event-driven capture counts nothing
    // .c:81-94: harvesters of the old side unloading (state 0xf) into this refinery change owner and keep
    // their state (0x46d2e0 keepState = 1); their +0x58 becomes the new building's index.
    const size_t n = w.mission.units.size();
    for (size_t k = 0; k < n; ++k) {
        UnitEntity& hu = w.mission.units[k];
        if (!hu.alive || (hu.side & 7u) != old_side || hu.type >= gd.units.size()) continue;
        if (gd.units[hu.type].behavior != 1 || hu.st != 0x0f || hu.ref58 != old_index) continue;
        ++w.side_casualties[old_side];                                // .c:84-87 +0x24a08 / +0x24a10[type] of the old side
        if (hu.type < 160) ++w.type_stats.units_lost[old_side][hu.type];
        const int nh = origstates::orig_46d2e0_change_owner(w, gd, static_cast<int>(k), new_side, true);
        if (nh >= 0) {
            UnitEntity& h = w.mission.units[static_cast<size_t>(nh)];
            h.ref58 = new_index;
            h.home_refinery_id = B(w, ni).id;                         // [bridge] mirror of +0x58
        }
    }
    set_bstate(B(w, ni), 2);                                          // .c:95
    sync_mirror(B(w, ni));
    // 0x4563ef.c:135 0x46be50 for the new side (the old side's runs when the old object is removed)
    w.validate_side_queues_and_prereqs(new_side, gd);
    const uint8_t ps = w.player_side();
    if (old_side == ps || new_side == ps) w.refresh_viewer_sidebar_lists(gd);
    const BuildingEntity& nv = B(w, ni);
    // 0x4563ef.c:190-192 0x44e330 for the local player [modern: the new side]
    w.reveal_44e330(new_side, bt, nv.tile_x, nv.tile_y, gd);
    // 0x44dee0 (old squares) + 0x44dbd0 (new squares)
    w.rebuild_occupancy(gd);
    return true;
}

// ---------------------------------------------------------------------------------------------
// 0x44a9f0 DoRepairs (ModelTick 0x44aca0, between the dispatcher and the power pass)
// ---------------------------------------------------------------------------------------------
void orig_44a9f0_do_repairs(GameWorld& w, const GameData& gd) {
    const int32_t step = gd.vars.building_repair_value;               // DAT_006b8848
    const uint8_t side = static_cast<uint8_t>(w.tick & 7u);           // 0x44a9f0.c:24 (tick & 7) <= sides
    auto& ec = w.economy[side];
    for (auto& b : w.mission.buildings) {                             // .c:26 the side's list
        if (!b.alive || (b.side & 7u) != side || b.type >= gd.buildings.size()) continue;
        if (!b.repairing) continue;                                   // .c:27 +0x28 & 1
        const int32_t tmax = gd.buildings[b.type].max_hp;             // template +0x00
        if (b.hp < tmax) {                                            // .c:29
            const uint32_t cost0 = static_cast<uint32_t>(w.sim_bldg_cost(b.type, side, gd));   // 0x8dc520
            uint32_t c = ((cost0 * static_cast<uint32_t>(step)) >> 1) / static_cast<uint32_t>(tmax);    // .c:31
            if (c == 0) c = 1;                                        // .c:32-34
            if (static_cast<uint32_t>(ec.cash + ec.spice) < c) {      // .c:35 +0x2425c + +0x24254
                b.repairing = false;                                  // .c:36
            } else {
                w.spend_money(side, static_cast<int32_t>(c));         // .c:39 0x46c720 (result not used)
                b.hp += step;                                         // .c:40-41
                if (tmax <= b.hp) {                                   // .c:42-45
                    b.hp = tmax;
                    b.repairing = false;
                }
            }
        } else {
            b.repairing = false;                                      // .c:48-50
        }
    }
}

}  // namespace origbldg
}  // namespace d2k
