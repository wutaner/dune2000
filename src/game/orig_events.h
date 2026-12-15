// orig_events.h — port of the original DUNE2000.DAT (Gruntmods 1.6.7) mission event system:
//
//   0x8d5fb0 (event part)  condition reset at mission start, block table DAT_009b7d20 (0x8e2b50 /
//                          0x8e2b90), hook table DAT_009b60c0
//   0x8e6290  per-tick event step: 0x455290 win/lose cache, campaign branch (sim_rand -> DAT_009a3fa4,
//             all conditions -> DAT_009b5fc0, 0x8e5da0) or skirmish / multiplayer win-lose branch
//   0x455290  per-side "has buildings" (mode 0) / "has units" + strength mask (mode 1) caches
//   0x8e7750 .. 0x8e8d40   condition functions
//   0x8e5da0  event loop over [start, end) with Block / Loop control (mode 0 top level, 1 block,
//             2 if-body, 3 loop body)
//   0x8e7170  run the body of a block event
//   0x8e51e0  execute one event: blocked / once flags, variable indirection, object-from-variable,
//             for-each iteration over units / buildings / bullets / explosions / crates / tiles / sides
//   0x8e3420  action dispatcher (jump table on event type)
//   0x8e71a0  engine hook: sets variables 0..4 and runs the hook block, returns variable 0
//   0x8fb3f0  value operator, 0x8fbf30 comparator, 0x8e76e0 / 0x8e7740 / 0x8e7700 variables,
//   0x8fb240  filter rectangle, 0x8f0ec0 variable expression
//
// Data layout. Every record is kept as the original bytes (GameWorld::evs), offsets below are the
// record offsets the original reads.
//   Condition (28 bytes, DAT_009b6120 + i * 0x1c):
//     +0x00 i32 arg0 (field mask 0x10)   +0x04 i32 arg1 (0x08)    +0x08 i32 arg2 (0x20)
//     +0x0c u8  x (coord 0x01)  +0x0d u8 x2 (coord 0x04)  +0x0e coord mask  +0x0f field mask
//     +0x10 u8  y (coord 0x02)  +0x11 u8 y2 (coord 0x08)  +0x12 / +0x13 unused by 0x8e6290
//     +0x14 i32 run-time value (base tick / countdown / gate tick / float threshold; field 0x40)
//     +0x18 u8  side (field 0x01; RANDOMINTERVAL count)  +0x19 type
//     +0x1a u8  (field 0x02; INTERVAL/TIMER inactive, RANDOMCHANCE / RANDOMINTERVAL cache)
//     +0x1b u8  (field 0x04)
//     Types 14..17 pass the record itself to their filter and resolve no field (0x8e6290.c:101-109).
//   Event (72 bytes, DAT_009a3fc0 + i * 0x48):
//     +0x00..+0x03 x, x+1, x+2, x+3 (coord bits 0x01 0x04 0x10 0x40)
//     +0x04..+0x07 y, y+1, y+2, y+3 (coord bits 0x02 0x08 0x20 0x80)
//     +0x08 i32 value (field 0x20)  +0x0c u8 condition count  +0x0d type
//     +0x0e num_units (field 0x02)  +0x0f side (0x01)  +0x10 side2 (0x04)  +0x11 allegiance / op (0x08)
//     +0x12 deploy / flag (0x10)    +0x13..+0x1e condition ids  +0x1f coord mask  +0x20 field mask
//     +0x21..+0x2c "not" bytes      +0x2d skip (flags 0x10: variable)  +0x2e flags
//     +0x2f limit (signed; flags 0x20: variable) / unit list / data   +0x30.. filter
//     flags +0x2e: 0x01 once, 0x02 blocked, 0x04 OR, 0x08 object from variable +0x2d, 0x10 / 0x20 above.
//   Variables: 256 x {value, previous value, tick of the last write} (DAT_009b9d20, stride 12).
//   Parameter block of 0x8e3420 (0x8e51e0 locals local_6c..local_28): [0] type [1] event
//   [2..5] x..x+3 [6..9] y..y+3 [10] num_units [11] side [12] side2 [13] allegiance [14] deploy
//   [15] value [16] event + 0x2f [17] object (CUnit / CBuilding +0x8c, crate slot, side).
#pragma once

#include <cstdint>

namespace d2k {

struct GameWorld;
struct GameData;
class AudioEngine;

namespace origevents {

// 0x8eaa40(x, y, r, shape, random): spice burst (shape 0 -> 0x44ef10 spice blob bullets); used by the blooms
void spice_burst_8eaa40(GameWorld& w, const GameData& gd, int32_t x, int32_t y, int32_t r, int32_t shape, bool rnd);

constexpr int kMaxEvents = 0x400;
constexpr int kMaxConds = 0x100;
constexpr int kVars = 0x100;
constexpr int kHooks = 0x12;

// 0x8d5fb0 (event part): copies the loaded records into w.evs, resets the run-time words of
// INTERVAL / TIMER and FLAG conditions, clears the variables and builds the block / hook tables.
void orig_8d5fb0_setup(GameWorld& w);
// The tables 0x8d5fb0 derives from the event records (after a saved game is loaded).
void rebuild_derived(GameWorld& w);

// 0x8e6290: the event step of the tick (main loop 0x449a8d).
void orig_8e6290_step(GameWorld& w, const GameData& gd, AudioEngine* audio);
// 0x44f770: 0x455290 for every side and both modes (called when a game starts, e.g. 0x448550).
void orig_44f770_init_side_checks(GameWorld& w, const GameData& gd);
// 0x455290(side, mode): mode 0 = buildings, 1 = units.
uint8_t orig_455290_side_check(GameWorld& w, const GameData& gd, int side, int mode);
// 0x8e5da0(start, end, mode)
void orig_8e5da0_run(GameWorld& w, const GameData& gd, AudioEngine* audio, int start, int end, int mode);
// 0x8e7170(event, mode)
void orig_8e7170_run_block(GameWorld& w, const GameData& gd, AudioEngine* audio, int ev, int mode);
// 0x8e51e0(event)
void orig_8e51e0_execute(GameWorld& w, const GameData& gd, AudioEngine* audio, int ev);
// 0x8e71a0(hook, nargs, a0..a4): returns variable 0 after the hook block ran (a0 when no hook).
int32_t orig_8e71a0_hook(GameWorld& w, const GameData& gd, AudioEngine* audio, int hook, int nargs,
                         int32_t a0, int32_t a1, int32_t a2, int32_t a3, int32_t a4);
inline bool hook_registered(const GameWorld& w, int hook);
// [safety] room in the object vectors so that no hook block can reallocate them (called by the event step).
void reserve_for_hooks(GameWorld& w);

// 0x8fb3f0(cur, value, op) (ops 19..24 draw sim_rand once).
int32_t orig_8fb3f0_op(GameWorld& w, int32_t cur, int32_t value, int op);
// 0x8fbf30(a, b, ge): ge ? b <= a : a == b
inline bool orig_8fbf30_cmp(int32_t a, int32_t b, bool ge) { return ge ? (b <= a) : (a == b); }
// 0x8e7700(var, value): write a variable, remembering the previous value once per tick.
void orig_8e7700_var_set(GameWorld& w, int32_t var, int32_t value);
int32_t orig_8e7740_var(const GameWorld& w, int32_t var);

// Type byte (+0x0d) of event i (0 outside the table).
// CrateItem::kind (internal) <-> the slot type +2 of the 0x517b98 table (0x8d4ce0 switch): types 0 cash,
// 1 explosion, 2 reveal, 3 hide map, 4 unit, 5 stealth, 6 event, 7 inert = kinds 0, 4, 2, 5, 1, 3, 6, 7
inline uint8_t crate_kind_of_type(uint8_t t) {
    static const uint8_t k[8] = {0, 4, 2, 5, 1, 3, 6, 7};
    return t < 8 ? k[t] : t;
}
inline uint8_t crate_type_of_kind(uint8_t kd) { return crate_kind_of_type(kd); }   // the permutation is its own inverse
uint8_t ev_type_of(GameWorld& w, int i);

// Condition evaluation of 0x8e6290.c:81-311 for one record (also used by tests).
uint8_t eval_condition(GameWorld& w, const GameData& gd, int ci);

// Win / lose flags DAT_006b8274 / DAT_006b8278 (GameWorld::outcome).
bool win_flag(const GameWorld& w);
bool lose_flag(const GameWorld& w);

// CRC of the authoritative event state (mixed into GameWorld::compute_sync_crc32).
uint32_t sync_crc(const GameWorld& w);

}  // namespace origevents
}  // namespace d2k

#include "game/world.h"

namespace d2k {
namespace origevents {
inline bool hook_registered(const GameWorld& w, int hook) {
    return hook >= 0 && hook < kHooks && w.evs.hooks[static_cast<size_t>(hook)] != -1;
}
}  // namespace origevents
}  // namespace d2k
