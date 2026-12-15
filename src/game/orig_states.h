// orig_states.h — line-by-line port of the remaining ground-unit states of UpdateUnit 0x497b90
// (DUNE2000.DAT, Gruntmods 1.6.7), roadmap step 6b. Evidence: re/decompiled/functions/<addr>.c absolute
// line numbers and disassembly addresses, quoted next to each ported line in orig_states.cpp.
//
// State numbers are the +0x10 values; UpdateUnit switches on state - 2 through the jump table at
// 0x49b770 (read from the binary: index k -> state k + 2), so Ghidra's "case k" is state k + 2.
//
//   state 0x0b MoveToSpice      (.c:657-665,  disasm 0x4992fd)  -> state_b
//   state 0x0c Harvest          (.c:666-812,  disasm 0x499333, 0x499467-0x4996c7, Gruntmods 0x8d4a60)
//   state 0x0d ReturnToRefinery (.c:813-902,  disasm 0x4997cc)
//   state 0x0e Dock (tip)       (.c:903-948,  disasm 0x499a1f)
//   state 0x0f Unload           (.c:949-997,  disasm 0x499b90)
//   state 0x10 Undock           (.c:998-1020, disasm 0x499d65)
//   state 0x12 WaitForCarryall  (.c:1116-1150, disasm 0x49a0d8) ground side only (the carryall is 6c)
//   state 0x17 EnterBuilding    (.c:1344-1424, disasm 0x49a1a0)
//   state 0x18 GoToRepairPad    (.c:1425-1517, disasm 0x49a4a2)
//   state 0x19 Repairing        (.c:1518-1597, disasm 0x49a7d7)
//   state 0x1a LeaveRepairPad   (.c:1598-1636, disasm 0x49a9b7)
//   state 0x1e DeployMCV        (.c:1834-1892, disasm 0x49b156-0x49b306)
//   state 0x1f Devastator       (.c:1893-1919, disasm 0x49b309-0x49b45a, Gruntmods 0x8fc780)
//   state 0x20 Thumper          (.c:1920-1978, disasm 0x49b45f)
//   state 0x21 Countdown        (disasm 0x498e32-0x498e42; no setter found in the binary)
//   LAB_0049a781 (.c:879-901) carryall request 0x8daa40 + 0x46cd00 -> state 0x12
//
//   0x44d760 FindNearestSpice (origin = last harvested square +0x50/+0x51; refinery only breaks ties)
//   0x44d970 ThickSpiceNeighbour (3x3, last match wins, no occupancy test)
//   0x49e290 FreeSquareNear (3x3 around +0x48/+0x49)
//   0x4a4740 building of a side by object index / 0x4a5f80 nearest building of a behaviour
//   0x4a47f0 building square adjacent to a pixel position (engineer / saboteur entry)
//   0x496d10.c:40-69 engineer / saboteur branch of AttackBuilding (-> state 0x17)
//   0x46d6d0 CaptureBuilding / 0x46d2e0 ChangeUnitOwner (new object at the tail of the new side's list)
//   0x494050 SetInfantryAction / 0x4940d0 UpdateInfantryAnimation (+ 0x4954b0 idle turn)
//   ProcessOrder 0x457810.c:612-646 case 0x1c Deploy
//
// Data-model bridge (not original, see orig_states.cpp): +0x58 / +0x5a hold the per-side object index of
// the building (BuildingEntity::obj_index, same pool as the units); home_refinery_id / target_entity_id
// mirror them for our order layer, renderer and AI. Captured buildings are re-owned in place with a new
// id (the original makes a new object, 0x46d6d0.c:44-58).
#pragma once

#include <cstdint>

namespace d2k {

struct GameWorld;
struct GameData;
struct UnitEntity;
struct BuildingEntity;
struct MissionState;
class AudioEngine;
enum class UnitOrder : uint8_t;

namespace origstates {

// ---- state machine ----
bool is_ported_state(uint8_t st);  // 0x0b..0x10, 0x12, 0x17..0x1a, 0x1e..0x21
// Runs the unit's state when it is one of the ported states; returns false otherwise.
bool orig_dispatch_state(GameWorld& w, const GameData& gd, AudioEngine* audio, int unit);

// ---- bridge with our order layer ----
// The order that mirrors state `st` (UnitOrder::Deploy for 0x1f..0x21; 0x12 keeps the current order).
UnitOrder order_for_state(const UnitEntity& u);
bool is_ported_order(UnitOrder o);
// After the state code ran: `order` follows the state (and our mirrors: home_refinery_id,
// spice_carried, explode_countdown, thumping). Clears u.path (these states own +0x48/+0x49).
void sync_order(GameWorld& w, const GameData& gd, UnitEntity& u);
// Our order layer just put the unit into state `u.st` (orig_bridge_prepare / drive): copy the goal and
// the building of the order into the original fields, as ProcessOrder 0x457810 does for that order.
void on_order_entered(GameWorld& w, const GameData& gd, UnitEntity& u);
// ProcessOrder 0x457810.c:612-646 (case 0x1c Deploy) for one unit; returns true when the unit took it.
bool orig_457810_deploy(GameWorld& w, const GameData& gd, UnitEntity& u);

// ---- buildings by object index ----
int orig_4a4740_building(const GameWorld& w, uint8_t side, uint16_t index);   // index into mission.buildings or -1
uint16_t building_object_index(const GameWorld& w, int building_id);          // 0xffff when not found
int orig_4a5f80_nearest_building(const GameWorld& w, const GameData& gd, uint8_t x, uint8_t y, uint8_t side,
                                 uint8_t behaviour, uint8_t* out_x, uint8_t* out_y);
bool orig_4a47f0_adjacent_square(const GameData& gd, int ux_px, int uy_px, const BuildingEntity& b, int* out_x,
                                 int* out_y);

// ---- spice ----
bool orig_44d970_thick_neighbour(const MissionState& m, uint8_t* x, uint8_t* y);
bool orig_44d760_find_spice(const GameWorld& w, const GameData& gd, const UnitEntity& u, uint8_t* x, uint8_t* y);
bool orig_49e290_free_square_near(const MissionState& m, uint8_t side, uint8_t* x, uint8_t* y);

// ---- owner changes ----
// 0x46d2e0(side, newSide, index, keepState): returns the index of the new unit in mission.units (pushed
// at the end, i.e. the tail of the new side's list) or -1 (removed infantry / 0x400000). The old unit
// enters state 0x11. Invalidates references into mission.units.
int orig_46d2e0_change_owner(GameWorld& w, const GameData& gd, int unit, uint8_t new_side, bool keep_state);
// 0x46d6d0(side, newSide, index): engineer capture of building `bi`.
bool orig_46d6d0_capture(GameWorld& w, const GameData& gd, AudioEngine* audio, int bi, uint8_t new_side);

// ---- infantry animation (sim: it draws sim_rand and sets the prone flag +0x24) ----
void orig_494050_set_action(UnitEntity& u, const GameData& gd, int action);
void orig_4940d0_infantry_anim(GameWorld& w, UnitEntity& u, const GameData& gd);

// ---- MCV ----
// Construction-yard hp of 0x49b248-0x49b2e9: __ftol(double(maxB) * float(double(hp) / double(maxU))) with
// the x87 in 53-bit precision, done in integers (bit-exact; no float in the simulation).
int32_t orig_49b248_conyard_hp(int32_t hp, int32_t unit_max, int32_t bldg_max);

}  // namespace origstates
}  // namespace d2k
