// orig_building.h — line-by-line port of the original DUNE2000.DAT (Gruntmods 1.6.7) building code
// (roadmap step 6d). Evidence: re/decompiled/functions/<addr>.c absolute line numbers and disassembly
// addresses, quoted next to each ported line in orig_building.cpp.
//
//   UpdateBuilding 0x49b7f0 (.c:28-201, disasm 0x49bd06-0x49be13 + Gruntmods 0x8fc840 / 0x8fc6e0)
//                                              -> orig_49b7f0_update_building
//   dispatcher building tail 0x458e90.c:94-112 (refund +0x20000, 0x46bdb0, 0x46be50)
//                                              -> orig_458e90_building_removed
//   0x4975d0 / 0x4976b0 / 0x497090 building states 4 / 5 / 6
//   0x49ca10 KillBuilding (explosions, rejection-sampled squares, debris, +0x3b = 30, state 0x11)
//   0x456ee0 SellBuilding (flags | 4, +0x3e = frames * 3 - 1)
//   0x44b1d0 (state 0x11 + flags | 0x20000)
//   0x8d59e0 building survivors + 0x4979a0 walk-out square
//   0x4563ef (the original fields of a new building: state, +0x28, counters, primary slot, crane flag)
//   0x44b1f0 SetPrimary, 0x46d9a0 RemovePrimary, 0x46e740 next building of the group
//   0x46d6d0 CaptureBuilding (new object at the tail of the new side's list)
//   0x44a9f0 DoRepairs (own ModelTick phase, 0x44aca0: after the dispatcher, before the power pass)
//
// Data-model bridge (not original):
//  * Building +0x28 is BuildingEntity::bflags, except bits 0x1 (repair), 0x80 (primary) and 0x8000
//    (no full concrete) which stay in `repairing`, `is_primary` and `degrades_no_concrete`, and
//    0x1000000 / 0x2000000 which stay in `being_entered` / `was_captured`; flags28() composes them.
//  * The primary slots CSide +0x26098..+0x260ac hold an object index in the original; here they hold
//    the building id (SideEconomy::primary_bldg_id, 0 = 0xffff). Ids are unique, so the comparisons
//    of 0x46d9a0 / 0x46e740 are the same.
//  * A building that is in its side's list is `alive`. A destroyed / sold / captured-away building stays
//    `alive` in state 0x11 (+0x30) until UpdateBuilding returns 0 (0x49b7f0.c:173-195); then it is
//    removed (alive = false). While in state 0x11 it still counts for power, prerequisites and storage,
//    as in the original list walks (0x46ca00, 0x46be50, ...).
#pragma once

#include <cstdint>

namespace d2k {

struct GameWorld;
struct GameData;
struct BuildingEntity;
struct BuildingTemplate;
class AudioEngine;

namespace origbldg {

// ---- +0x28 bits ----
enum : uint32_t {
    kFRepair = 0x1u,           // being repaired (0x44a9f0) [stored in `repairing`]
    kFBuildAnim = 0x2u,        // anim1 build-up (0x4563ef.c:125-129)
    kFSellAnim = 0x4u,         // anim1 played backwards (0x456ee0.c:28-31)
    kFSold = 0x8u,             // sale done, enter state 0x11 (0x49b7f0.c:47, 0x456ee0.c:25)
    kFAnim2Loop = 0x10u,       // template flag, also set on a producing factory (0x4467e0.c:88-90)
    kFAnim2Once = 0x20u,       // one anim2 cycle (0x4563ef.c:187, 0x497b90.c:505 / :1556, 0x49e860.c:39-42)
    kFHasAnim2 = 0x40u,        // template flag
    kFPrimary = 0x80u,         // [stored in `is_primary`]
    kFHit = 0x1000u,           // hit by another side (0x8d4a80.c:85-87), clears +0x41
    kFNoSurvivors = 0x2000u,   // 0x49ca10.c:116-118 (param_3)
    kFDegrade = 0x8000u,       // placed without full concrete (0x4563ef.c:83-87) [stored in `degrades_no_concrete`]
    kFNoMapClear = 0x10000u,   // tiles already cleared (captured-away copy, 0x46d6d0.c:76)
    kFSoldRefund = 0x20000u,   // removal refunds half the cost (0x44b1d0, 0x458e90.c:97-109)
    kFSurvivorsNow = 0x40000u, // 0x49b7f0.c:83-87
    kFSurvivorsDone = 0x80000u,// 0x8d59e0.c:40
    kFEntered = 0x1000000u,    // engineer / saboteur entering [stored in `being_entered`]
    kFCaptured = 0x2000000u,   // [stored in `was_captured`]
    kFStoredBits = kFRepair | kFPrimary | kFDegrade | kFEntered | kFCaptured,
};
uint32_t flags28(const BuildingEntity& b);
void set_flags28(BuildingEntity& b, uint32_t f);

bool is_dying(const BuildingEntity& b);   // in its side's list, state 0x11
bool on_map(const BuildingEntity& b);     // its squares carry the building marks (0x44dbd0 .. 0x44dee0)

// ---- creation (0x4563ef) ----
// The original fields of a building just pushed to mission.buildings (index bi): state 2, +0x28 from the
// template, counters, its object index, the primary slot of its behaviour, the crane flag on the primary
// construction yard. `copy` (0x4563b0 param 5) = no build-up animation and no crane flag;
// `no_crane` = param 7.
void orig_4563ef_init(GameWorld& w, const GameData& gd, int bi, bool no_anim, bool no_crane);
// Buildings made by code that does not go through orig_4563ef_init (mission .MAP, tests, tools):
// initialise them in list order, honouring a preset is_primary for the slot. Idempotent.
void orig_init_untracked(GameWorld& w, const GameData& gd);
// 0x4979a0(&x, &y): the square a survivor walks out to (also event ADD_UNIT placement 1).
bool orig_4979a0_walk_out(GameWorld& w, uint8_t* x, uint8_t* y);

// ---- primary buildings ----
int primary_slot_for_behaviour(uint8_t beh);   // 0..10, -1 = none (0x4563ef.c:136-182)
// Index into mission.buildings of the side's primary building of `beh`, -1 = none (slot 0xffff).
int primary_building(const GameWorld& w, const GameData& gd, uint8_t side, uint8_t beh);
void orig_44b1f0_set_primary(GameWorld& w, const GameData& gd, uint8_t side, int building_id);
void orig_46d9a0_remove_primary(GameWorld& w, const GameData& gd, uint8_t side, uint8_t type, int building_id);

// ---- sale / destruction / capture ----
bool orig_456ee0_sell(GameWorld& w, const GameData& gd, AudioEngine* audio, int bi);
void orig_49ca10_kill_building(GameWorld& w, const GameData& gd, AudioEngine* audio, int bi, bool no_survivors);
bool orig_46d6d0_capture(GameWorld& w, const GameData& gd, AudioEngine* audio, int bi, uint8_t new_side);

// ---- update ----
// UpdateBuilding 0x49b7f0 via 0x8dc200; returns false when the building is to be removed.
bool orig_49b7f0_update_building(GameWorld& w, const GameData& gd, AudioEngine* audio, int bi);
// 0x458e90.c:96-112 after UpdateBuilding returned 0.
// 0x44f2f0 RemoveBuildingSkirt (from 0x44dee0): 1 sim_rand per skirt square without concrete.
void orig_44f2f0_remove_skirt(GameWorld& w, const BuildingTemplate& bt, int x, int y);
void orig_458e90_building_removed(GameWorld& w, const GameData& gd, AudioEngine* audio, int bi);
// 0x8d59e0 survivors of building bi.
void orig_8d59e0_survivors(GameWorld& w, const GameData& gd, int bi);
// 0x4979a0: a free square around (*x, *y) (in/out); false = none different from the input.
bool orig_4979a0_walk_out(GameWorld& w, uint8_t* x, uint8_t* y);

// ---- repairs (ModelTick phase 0x44a9f0) ----
void orig_44a9f0_do_repairs(GameWorld& w, const GameData& gd);

// ---- presentation helpers ----
int anim1_frame(const BuildingEntity& b);   // -1 when no anim1 is playing (from +0x3e / +0x28 & 6)

}  // namespace origbldg
}  // namespace d2k
