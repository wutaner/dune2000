// orig_air.h — line-by-line port of the original DUNE2000.DAT (Gruntmods 1.6.7) aircraft and sandworm
// code (roadmap step 6c). Evidence: re/decompiled/functions/<addr>.c absolute line numbers and
// disassembly addresses, quoted next to each ported line in orig_air.cpp.
//
// Data model (F-D1, 0x458e90.c:46-80): aircraft and sandworms are ordinary CUnit objects in their side's
// unit list and are updated by UpdateUnit 0x497b90 in list order together with the ground units. Ours
// are UnitEntity in GameWorld::mission.units (same vector, same order as the other units of the side),
// updated by GameWorld::step_units(side). The old GameWorld::air_units / step_air_units / step_sandworm
// are gone.
//
//   aircraft = +0x08 & 0x40 (ModelAddUnit 0x45593e.c:115-158: behaviours 2 / 8 / 9 / 15, and 10 with
//   0x20040). CUnit fields used by this port (others as in mission.h):
//     +0x3c altitude          -> UnitEntity::z_fp (0x3c0000 = 60 px cruise, 0xa0000 = 10 px landed)
//     +0x54 body facing       -> facing     (0x494fd0 moves along it, 0x4954b0 turns it)
//     +0x55 wanted heading    -> turret_facing (0x494fd0.c:156-158 sets it, state 2 rotates it)
//     +0x0c target            -> target_entity_id (carryall: the passenger / job unit)
//     +0x26 of a carryall     -> carry_state26 (state the passenger gets back, 0x497b90.c:315)
//     +0x29                   -> f29 (carryall job slot / ornithopter bombs / Death Hand launch delay)
//     +0x2b                   -> fired_ago (also the 0x8dc590 blocked counter: same byte)
//     +0x2c                   -> stationary_ticks (delivery record index of a carrier, 0x46def0.c:173)
//     +0x1e / +0x24 / +0x25   -> f1e / prone / f25 (ornithopter wing frame, 0x494fd0.c:36-56)
//   Carried unit: +0x08 & 0x100 (UnitEntity::airlifted mirrors it), state 0x13; the carryall's tail of
//   UpdateUnit copies its position into it (0x497b90.c:1990-2012).
//   Sandworm (behaviour 5): states 0x1b / 0x1c / 0x1d, +0x25 = f25 sleep counter (101-tick units through
//   +0x1b = turret_turn_cd), +0x29 = f29 eaten count, +0x08 & 4 = submerged, tile bit 0x1000000.
//
// CSide state used here lives in SideEconomy (world.h): carryall queue +0x2660c (32 x 0x14) with
// +0x2688c / +0x2688d, free carryalls +0x245c0, delivery records +0x262ec (10 x 0x38), +0x262a5.
#pragma once

#include <cstdint>
#include <vector>

namespace d2k {

struct GameWorld;
struct GameData;
struct UnitEntity;
struct SideEconomy;
class AudioEngine;

namespace origair {

// ---- exact 0x6e9840 / 0x704a98 tables (0x44b090: ftol(sin/cos(d * 6.283185308 * 0.03125) * (k * 0x800))) ----
int32_t orig_6e9840(uint32_t dir, uint32_t k);   // entry [dir * 512 + k], dir 0..31, k 0..511
int32_t orig_704a98(uint32_t dir, uint32_t k);

bool is_air(const UnitEntity& u);                 // +0x08 & 0x40
bool is_worm(const GameData& gd, const UnitEntity& u);
// The unit of `side` whose object index (+0x8c) is `index`, still in the side list (alive or in state
// 0x11); -1 when the slot is free.
int unit_by_index(const GameWorld& w, uint8_t side, uint16_t index);
// 0x4a5e80: the refinery of `side` with the fewest harvesters (counted in each refinery's +0x37), object index
// or 0xffff.
uint16_t orig_4a5e80_refinery(GameWorld& w, const GameData& gd, uint8_t side);
// 0x4a60e0(&x, &y, radius): spiral search for a free square (also used by the event system).
bool orig_4a60e0_square(const GameWorld& w, uint8_t* x, uint8_t* y, uint8_t radius);

// ---- creation ----
// 0x455870 -> 0x45593e ModelAddUnit(side, type, x, y, tx, ty, ofsx, ofsy). Returns the index of the new
// unit in mission.units (pushed at the end = tail of the side list) or -1 (0x455870.c:22-31 tile of
// another side's building, pool exhausted).
int orig_455870_add_unit(GameWorld& w, const GameData& gd, uint8_t side, uint8_t type, int x, int y, int tx, int ty,
                         int ofsx = 0, int ofsy = 0);
// 0x49e6b0(&x, &y, extra): the nearest map edge, `extra + 4` squares outside; returns the facing.
uint8_t orig_49e6b0_edge(const GameWorld& w, int* x, int* y, int extra);

// ---- UpdateUnit parts (unit = index into mission.units) ----
// state 2, .c:297-362 (carryall / frigate). Called by origcombat's state 2 at that point; true when the
// original `break`s out of state 2 there (delivery carrier, .c:340-347).
bool orig_497b90_state2_carrier(GameWorld& w, const GameData& gd, int unit);
// Aircraft / worm states: 7 (aircraft branches .c:477-525), 0x13 (.c:1151), 0x15, 0x16, 0x1b, 0x1c, 0x1d.
// Returns false when the state is not one of them.
bool orig_dispatch_air_state(GameWorld& w, const GameData& gd, AudioEngine* audio, int unit);
// state 0x11 of an aircraft (disasm 0x49a09a-0x49a0d8): keeps flying while +0x2f counts down.
void orig_497b90_state11_air(GameWorld& w, const GameData& gd, AudioEngine* audio, int unit);
// After the switch (.c:1987-2012): a carryall copies its position into the unit it carries.
void orig_497b90_tail(GameWorld& w, const GameData& gd, int unit);

// 0x494fd0 MoveAirUnit(unit, side, index, cruise) / 0x494cd0 Death Hand missile / 0x4954b0 TurnAircraft.
bool orig_494fd0_move_air(GameWorld& w, const GameData& gd, AudioEngine* audio, int unit, bool cruise);
bool orig_494cd0_death_hand(GameWorld& w, const GameData& gd, AudioEngine* audio, int unit);
bool orig_4954b0_turn(UnitEntity& u, uint8_t dir, const GameData& gd);
// 0x45593e.c:130-136: a new carryall raises its side's carryall counters.
void orig_45593e_carryall_counters(SideEconomy& ec);

// 0x8dc590 unload of a delivery carrier (carryall / frigate); false when the record is finished.
bool orig_8dc590_unload(GameWorld& w, const GameData& gd, AudioEngine* audio, int unit);

// ---- carryall queue (CSide +0x2660c) ----
int orig_8daa40_free_slot(const GameWorld& w, const GameData& gd, const UnitEntity& u);   // -1 = none
bool orig_46cd00_add_to_queue(GameWorld& w, const UnitEntity& u, int slot, uint8_t prio, uint8_t state);
void orig_46d180_update_queue(GameWorld& w, const GameData& gd, uint8_t side);
// A queue entry of `side` with the unit's index that is not free and picks up at its blockFrom
// (state 0x12 check, 0x497b90.c:1117-1132).
bool orig_unit_has_pickup(const GameWorld& w, const UnitEntity& u);
// KillUnit 0x49cde0.c:30-68 parts for aircraft / carried units (called by GameWorld::kill_unit first).
void orig_49cde0_air_part(GameWorld& w, const GameData& gd, AudioEngine* audio, int unit);
// Removal of a unit from its side list (0x458e90.c:58-79): carryall / harvester counters.
void orig_458e90_on_removed(GameWorld& w, const GameData& gd, const UnitEntity& u);

// ---- deliveries (CSide +0x262ec) ----
// 0x8e8d70 (Gruntmods event REINFORCE / DEPLOY): mode 1 = carryall, 2 = frigate (needs a starport).
bool orig_8e8d70_add_delivery(GameWorld& w, const GameData& gd, uint8_t side, uint8_t x, uint8_t y,
                              const std::vector<uint8_t>& units, uint8_t tag, uint8_t deploy, int32_t delay, uint8_t mode);
// 0x4563ef.c:196-220: a new refinery orders a free harvester (mode 1 record at (x + 2, y + 1), deploy 4).
void orig_4563ef_free_harvester(GameWorld& w, const GameData& gd, uint8_t side, int x, int y);
// 0x457140 ModelStarportPurchase.
void orig_457140_starport_purchase(GameWorld& w, const GameData& gd, uint8_t side);
// 0x46eac0: refund the starport basket cost (+0x24540) and clear it.
bool orig_46eac0_refund(GameWorld& w, const GameData& gd, uint8_t side);
// 0x46def0 per-side delivery update (main loop, side = tick & 7).
void orig_46def0_deliveries(GameWorld& w, const GameData& gd, AudioEngine* audio, uint8_t side);
// 0x46dc8e.c:24-32: the starport is gone: pending frigate deliveries are dropped.
void orig_46dc8e_cancel_frigate_deliveries(GameWorld& w, uint8_t side);
// +0x262a8 starport icons total of the basket (0x456fd0.c:25-33).
int starport_icons_basket_total(const GameWorld& w, uint8_t side);

// ---- special weapons ----
// 0x46cf10(&x, &y, 0) airstrike origin in pixels (480x380 view centred on the reference object).
void orig_46cf10_airstrike_origin(const GameWorld& w, const GameData& gd, uint8_t side, int* x_px, int* y_px);
// 0x49e770(side, x, y, tx, ty): three ornithopters from the map edge near square (x, y) to (tx, ty).
void orig_49e770_airstrike(GameWorld& w, const GameData& gd, uint8_t side, int x, int y, int tx, int ty);
// 0x49e860(side, tx, ty): Death Hand missile from the palace (+0x260aa) towards square (tx, ty).
bool orig_49e860_death_hand(GameWorld& w, const GameData& gd, AudioEngine* audio, uint8_t side, int tx, int ty);

// ---- sandworm ----
bool orig_44d500_thumper(const GameWorld& w, const GameData& gd, uint8_t x, uint8_t y, uint8_t* ox, uint8_t* oy);
bool orig_44d630_unit(const GameWorld& w, uint8_t x, uint8_t y, uint8_t* ox, uint8_t* oy);
// 0x45d730 worm trail: 4 particles, sim_rand order as the original (the particles are presentation).
void orig_45d730_worm_trail(GameWorld& w, int x_px, int y_px);

}  // namespace origair
}  // namespace d2k
