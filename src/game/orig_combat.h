// orig_combat.h — line-by-line port of the original DUNE2000.DAT (Gruntmods 1.6.7) unit combat,
// death, cloak and defensive-turret code (roadmap step 6a). Evidence: re/decompiled/functions/<addr>.c
// absolute line numbers and disassembly addresses, quoted next to each ported line in orig_combat.cpp.
//
//   UpdateUnit 0x497b90 common part (.c:83-267, disasm 0x497d93-0x497e48 + Gruntmods 0x8fc8a0)
//                                              -> orig_497b90_header
//   UpdateUnit state 2 Idle (.c:272-385)       -> orig_497b90_state2
//   UpdateUnit state 3 Guard (.c:386-451, disasm 0x498ad3-0x498da7, Gruntmods 0x8d75e0 -> 0x498ce5)
//                                              -> orig_497b90_state3
//   UpdateUnit state 4 / 5 (.c:452-473)        -> orig_497b90_state4 / orig_497b90_state5
//   UpdateUnit state 6 (.c:474-476, :519-523)  -> orig_497b90_state6
//   UpdateUnit state 0x11 Dying (disasm 0x499de2-0x49a0d8) -> orig_497b90_state11
//   0x496480 FireAtTargetOrScan                -> orig_496480_fire_or_scan
//   0x494210 idle turret glance (1 sim_rand)   -> orig_494210_idle_turret
//   0x495b90 ShootTarget                       -> orig_495b90_shoot_target
//   0x496b00 AttackUnit / 0x496d10 AttackBuilding / 0x496ff0 AttackTile
//   0x4970f0 InRange / 0x497270 CanUnitAttackTile / 0x497140 CanBuildingAttackTile
//   0x497390 ClosestBuildingTile / 0x497550 CanUnitAttackBuilding
//   0x4a4900 EnemyUnitInRange (spiral, first hit) / 0x4a4fd0 EnemyBuildingInRange (spiral, first hit)
//   0x4a5270 UnitOnTile (with the "skip cloaked" argument)
//   0x49cde0 KillUnit (sim_rand order, death weapon independent of the killer)
//   0x49f580 / 0x49f5c0 / 0x49f5f0 / 0x49f610 / 0x49f750 cloak, uncloak, IsCloaked, UpdateCloak, detector
//   0x455480 UncloakRemainingStealthUnit
//   0x49b7f0 reload + target check (.c:62-80) -> orig_49b7f0_reload_and_target (the rest of
//   UpdateBuilding is orig_building.cpp)
//   0x496790 building FireAtTargetOrScan / 0x496030 building ShootTarget
//   0x49d2e0 DamageTiles (disasm 0x49d2e0-0x49dd63, Gruntmods 0x8d4a80 / 0x8fc7e0 / 0x8fc8c0 / 0x49d82b)
//                                              -> orig_49d2e0_damage_tiles (unit/building part)
//   x87 splash formula (disasm 0x49d4eb-0x49d571 / 0x49d897-0x49d90d, precision control from
//   __setdefaultprecision 0x4b5af0 = _controlfp(_PC_53, _MCW_PC)) -> orig_splash_damage (integer, bit-exact)
//
// Data-model bridge (not original, see orig_combat.cpp):
//  * The original target (+0x26 side, +0x0c object index) is our target_entity_id: unit/aircraft id
//    (> 0, aircraft when target_is_air), building id (< 0, or > 0 while order is AttackBuilding /
//    CaptureBuilding). Ids are unique across units and buildings (one counter).
//  * Aircraft are units of mission.units with +0x08 & 0x40 (roadmap 6c, orig_air.h); kObjAir is such a
//    unit (index into mission.units), kObjUnit a ground unit.
//  * A unit killed by KillUnit stays in mission.units with alive == false and st == 0x11 until the
//    state-0x11 countdown (+0x2f, corpse2f) ends; its tile marks and object index are kept until then.
#pragma once

#include <cstdint>

namespace d2k {

struct GameWorld;
struct GameData;
struct UnitEntity;
struct BuildingEntity;
class AudioEngine;

namespace origcombat {

// ---- object reference (bridge) ----
enum : uint8_t { kObjNone = 0, kObjUnit = 1, kObjAir = 2, kObjBldg = 3 };
struct ObjRef {
    uint8_t kind = kObjNone;
    int index = -1;  // into mission.units (kObjUnit / kObjAir) / mission.buildings
};
ObjRef resolve_target(const GameWorld& w, int target_id, bool target_is_air);
int encode_target(const GameWorld& w, ObjRef r);  // entity id in our target_entity_id convention

// ---- small original helpers ----
bool orig_4970f0_in_range(int x1, int y1, int x2, int y2, uint32_t range);
bool orig_497270_can_unit_attack_tile(const GameData& gd, const UnitEntity& u, int tx, int ty, bool air);
bool orig_497140_can_bldg_attack_tile(const GameWorld& w, const GameData& gd, const BuildingEntity& b, int tx, int ty,
                                      bool air);
void orig_497390_closest_bldg_tile(const GameData& gd, const BuildingEntity& b, int x, int y, int* ox, int* oy);
uint8_t orig_45dfe0_dir(int x0, int y0, int x1, int y1);

// ---- cloak (+0x08 bit 0x10 = can cloak, bit 4 = cloaked, +0x31 = 22-tick flip lock) ----
bool orig_49f5f0_is_cloaked(const UnitEntity& u);
bool orig_49f580_cloak(UnitEntity& u);
bool orig_49f5c0_uncloak(UnitEntity& u);
bool orig_49f750_detect(const GameWorld& w, const GameData& gd, int x, int y, uint8_t side, int r);
void orig_49f610_update_cloak(GameWorld& w, const GameData& gd, UnitEntity& u);
void orig_455480_uncloak_remaining(GameWorld& w, const GameData& gd);
// 0..22 shimmer level for the renderer (22 = fully cloaked); derived from +0x08 & 4 and +0x31.
int cloak_display_level(const UnitEntity& u);
// Template part of +0x08 & 0x10: flags 0x10 (0x45593e.c:42), behaviour 12 (:249-251), "Stealth Raider" (:252-256).
bool template_can_cloak(const GameData& gd, uint8_t unit_type);

// ---- splash damage (x87 PC53 formula, exact integer emulation) ----
// trunc(fl(fl(fl(R - fl(sqrt(d2))) / R) * base)), IEEE double round-to-nearest-even at every step.
int32_t orig_splash_damage(uint32_t base, uint32_t radius, uint32_t d2);

// ---- unit update ----
void orig_497b90_header(GameWorld& w, const GameData& gd, AudioEngine* audio, int unit);
bool orig_496480_fire_or_scan(GameWorld& w, const GameData& gd, AudioEngine* audio, int unit);
void orig_494210_idle_turret(GameWorld& w, UnitEntity& u, const GameData& gd);
// [bridge] RepairAtPad / CaptureBuilding keep a non-combat entity in target_entity_id: for them the
// original +0x0c target is "none" (combat_target_id == 0) and 0x496480 runs without it.
bool order_target_is_not_combat(const UnitEntity& u);
int combat_target_id(const UnitEntity& u);
// 0x4a4900 EnemyUnitInRange(cx, cy, side, radius, .., w1, w2, 0, air, worm): whether a hit exists (AI, 8b)
bool orig_4a4900_scan(const GameWorld& w, const GameData& gd, int cx, int cy, uint8_t side, uint32_t radius, int w1,
                      int w2, bool air, bool worm);
bool orig_496480_fire_or_scan_bridged(GameWorld& w, const GameData& gd, AudioEngine* audio, int unit);
// Handles the unit when it is in one of the ported combat states (2/3/4/5/6); returns false otherwise.
bool orig_dispatch_combat_state(GameWorld& w, const GameData& gd, AudioEngine* audio, int unit);
// 0x496ff0 for state 0xa ClearObstacle (0x497b90.c:649-650).
bool orig_496ff0_attack_tile(GameWorld& w, const GameData& gd, AudioEngine* audio, int unit);
// State 0x11 of a unit killed by KillUnit (alive == false); returns true when the unit is removed.
bool orig_497b90_state11(GameWorld& w, const GameData& gd, AudioEngine* audio, int unit);
bool is_dying(const UnitEntity& u);  // KillUnit'ed, still in state 0x11

// ---- buildings ----
void orig_49b7f0_reload_and_target(GameWorld& w, const GameData& gd, int building);
// 0x496790 building FireAtTargetOrScan (state 2) / 0x496030 building ShootTarget (states 4 / 5 / 6)
bool orig_496790_bldg(GameWorld& w, const GameData& gd, AudioEngine* audio, int building);
void orig_496030_bldg(GameWorld& w, const GameData& gd, AudioEngine* audio, int building, int tx, int ty, uint8_t tside,
                      const ObjRef& tobj, int kind);

// ---- damage ----
// 0x49d2e0 per-side "buildings then units" damage pass at pixel (x, y). `z_fp` > 0x60000 = air burst.
// shooter_id: unit id of the shooter (+0x32 attacker), 0 = none.
// 0x49f8f0 crush and the 0x49fa50 test of an infantry unit standing on a vehicle square (0x497b90.c:72-79)
void orig_49f8f0_crush(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui, uint8_t killer_side, int killer_id);
bool orig_49fa50_crush_test(GameWorld& w, const GameData& gd, AudioEngine* audio, int ui);
void orig_49d2e0_damage_tiles(GameWorld& w, const GameData& gd, AudioEngine* audio, int x, int y, int32_t z_fp,
                              int weapon, uint8_t side, int shooter_id, bool deviate);

}  // namespace origcombat
}  // namespace d2k
