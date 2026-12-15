// orig_move.h — line-by-line port of the original DUNE2000.DAT (Gruntmods 1.6.7) ground-unit
// movement core, wired into GameWorld::step_units (roadmap step 5c).
//
//   0x4936a0 GetNextSquare       -> orig_4936a0_get_next_square
//   0x494260 MoveUnit            -> orig_494260_move_unit
//   0x495560 MoveUnitSimple      -> orig_495560_move_unit_simple
//   0x497af0 MoveAside on tile   -> orig_497af0_move_aside
//   0x45dee0 free adjacent square-> orig_45dee0_free_adjacent
//   0x45e020 tile direction      -> orig_45e020_dir
//   0x493eb0 / 0x493f40 turning  -> orig_493eb0_turn_body / orig_493f40_turn_turret
//   0x4a5270 unit on tile        -> orig_4a5270_unit_on_tile
//   0x4a54a0 next unit on tile   -> orig_4a54a0_next_unit_on_tile
//   0x49f4a0 / 0x49e140 / 0x49d280 small predicates
//   0x46bd40 / 0x46bdb0 per-side object index pool (CUnit +0x8c)
//   UpdateUnit 0x497b90 state 7 Move (.c:477-529, ground branch :488-500), state 8 (.c:530-591),
//   state 9 MoveAside (.c:592-636), state 0xa ClearObstacle (.c:636-656).
//
// Everything is integer-only. The FindPath family (0x45eaf0 ...) and CanUnitUseSquare 0x8d9e20 come
// from orig_path.*; CTile writes of the blockTo/blockFrom marks go through orig_map.*.
//
// Bridge (not original): our older states (attack, harvest, repair, capture, ...) still run on
// UnitEntity::order. orig_bridge_* keep `order` and the original state `st` consistent and feed
// the goals those states set (u.path = {goal}) into the original destination +0x48/+0x49, so that
// every ground-unit step is made by MoveUnit 0x494260. See orig_move.cpp for the exact rules.
#pragma once

#include <cstdint>

namespace d2k {

struct GameWorld;
struct GameData;
struct UnitEntity;
class AudioEngine;
enum class UnitOrder : uint8_t;

namespace origmove {

// ---- small original predicates ----
uint32_t orig_flags_400140(const UnitEntity& u);                 // +0x08 & 0x400140 (see mission.h)
bool orig_49f4a0_can_take_order(const UnitEntity& u, int p2);    // 0x49f4a0
bool orig_49e140_is_moving(const UnitEntity& u);                 // 0x49e140
bool orig_49d280_on_building(const GameWorld& w, const UnitEntity& u);  // 0x49d280
// 0x8d9e20 CanUnitUseSquare(x, y, unit, side, routeMode) through the orig_path adapter.
bool orig_8d9e20_can_use(const GameWorld& w, const GameData& gd, int x, int y, int unit, int8_t mode);
uint8_t orig_45e020_dir(int x0, int y0, int x1, int y1);         // 0x45e020 (multiple of 4)

// 0x4a5270(px, py, &side, &idx, 0): the unit standing on tile (px >> 5, py >> 5), as an index into
// GameWorld::mission.units, or -1. *out_side = tile side, 0xff when the tile has no unit marks.
int orig_4a5270_unit_on_tile(const GameWorld& w, const GameData& gd, uint32_t px, uint32_t py, uint8_t* out_side);
// 0x4a54a0(x, y, side, &idx): next unit of `side` after vector index `after` (-1 = list head) whose
// blockFrom or blockTo is (x, y); -1 at the end of the list.
int orig_4a54a0_next_unit_on_tile(const GameWorld& w, const GameData& gd, uint8_t x, uint8_t y, uint8_t side, int after);

// ---- turning ----
bool orig_493eb0_turn_body(UnitEntity& u, uint8_t dir, const GameData& gd);
void orig_493f40_turn_turret(UnitEntity& u, uint8_t dir, const GameData& gd);

// ---- movement core (unit = index into GameWorld::mission.units) ----
bool orig_45dee0_free_adjacent(const GameWorld& w, const GameData& gd, int x, int y, int unit, uint8_t side,
                               int* out_x, int* out_y, int8_t route_mode);
bool orig_497af0_move_aside(GameWorld& w, const GameData& gd, int mover, uint8_t side, uint8_t x, uint8_t y);
void orig_4936a0_get_next_square(GameWorld& w, const GameData& gd, int unit);
// Returns the original return value (0 = arrived: no step left and blockFrom == dest).
int orig_494260_move_unit(GameWorld& w, const GameData& gd, AudioEngine* audio, int unit);
int orig_495560_move_unit_simple(GameWorld& w, const GameData& gd, int unit, bool release_from, bool mark_to);

// UpdateUnit 0x497b90 movement states.
void orig_497b90_state7_move(GameWorld& w, const GameData& gd, AudioEngine* audio, int unit);
void orig_497b90_state8_nudge(GameWorld& w, const GameData& gd, AudioEngine* audio, int unit);
void orig_497b90_state9_move_aside(GameWorld& w, const GameData& gd, AudioEngine* audio, int unit);
void orig_497b90_stateA_clear_obstacle(GameWorld& w, const GameData& gd, AudioEngine* audio, int unit);

// ---- object index pool (CUnit +0x8c) ----
uint16_t orig_46bd40_alloc_index(GameWorld& w, uint8_t side);
void orig_46bdb0_free_index(GameWorld& w, uint8_t side, uint16_t index);
// Frees the indices of dead units of `side` and hands out indices to its new units, in list order.
void orig_update_object_indices(GameWorld& w, int side);

// ---- bridge between UnitOrder and the original state (not original; see orig_move.cpp) ----
uint8_t orig_state_for_order(UnitOrder o);
// Seat blockFrom/blockTo on the unit's square when it is at rest and code outside the core moved it.
void orig_reseat_at_rest(GameWorld& w, UnitEntity& u);
void orig_bridge_prepare(GameWorld& w, const GameData& gd, int unit);
// Our order changed: SetState to its state (refused for a ported state: the order follows the state).
void bridge_enter_order(GameWorld& w, const GameData& gd, UnitEntity& u);
bool orig_bridge_is_core_walk(const UnitEntity& u);
void orig_bridge_run_core_walk(GameWorld& w, const GameData& gd, AudioEngine* audio, int unit);
void orig_bridge_drive(GameWorld& w, const GameData& gd, AudioEngine* audio, int unit);
// Copies the original movement fields into our older fields (move_from/move_to/...) that the rest of
// world.cpp and the renderer still read.
void orig_sync_legacy_fields(UnitEntity& u);

}  // namespace origmove
}  // namespace d2k
