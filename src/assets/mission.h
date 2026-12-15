#pragma once

#include "assets/r16.h"
#include "assets/templates.h"

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace d2k {

// Largest map side: squares are signed bytes in the original (0x45593e.c:80 / :84 cast them to char).
constexpr int kMaxMapSide = 128;

// Infantry sub-square pixel offsets: the dword pairs at 0x4d7028 (read by 0x494260.c:183, 0x495560.c:118)
inline constexpr int kInfSubSlotX[5] = { 16, 23, 23, 7, 7 };
inline constexpr int kInfSubSlotY[5] = { 21, 14, 26, 26, 14 };

struct MapTile {
    uint16_t tile_index = 0;
    uint16_t orig_tile_index = 0;
    uint16_t raw_special = 0;
    uint32_t flags = 0;         // bit 15 buildable, 14 walkable, 13 drivable, 16 sand, 29..31 terrain speed
    uint8_t spice_level = 0;    // 0=none, 1..2=light, 3..4=thick
    uint8_t shroud = 1;         // 0=revealed, low nibble 1..15=shroud edge/full, high nibble=tile variant (local viewer cache)
    uint8_t explored_mask = 0;  // 1 bit per side 0..7 (1=explored/revealed, 0=shrouded)
    int8_t crater_idx = -1;     // -1=none, 0..31 crater sprite
    uint8_t tile_damage = 0;    // cumulative warhead ground damage (>16 cracks concrete/leaves crater, 0x8d4a80:158-173)
    int occupied_building = 0;  // building id occupying this tile (0=none)
    bool has_concrete = false;
    // Original CTile flags word (dword at 0x517df4 + idx*0xc), bit for bit, maintained only by the
    // ported original writers in src/game/orig_map.cpp. Nothing in our simulation reads it yet; the
    // fields above keep their own meaning. Bits (writer that sets them):
    //   0x00000007 occupant side           0x44dbd0.c:91, 0x45593e.c:202/232, 0x494260.c:245/262
    //   0x00000008 vehicle on tile          0x45593e.c:202, 0x494260.c:245, cleared 0x44e120.c:25
    //   0x00000010 building occupy (+0x54)  0x44dbd0.c:93, cleared 0x44df60.c:46
    //   0x000003e0 infantry slot 0..4 = 0x20<<slot  0x45593e.c:232, 0x494260.c:262, cleared 0x44e120.c:56
    //   0x00000400 wall/turret top-left tile 0x44dbd0.c:133, cleared disasm 0x44e002 (and dh,0xfb)
    //   0x00000800 concrete                 0x8d5fb0.c:206, 0x456210.c:62, cleared 0x8d5d80
    //   0x00001000 crate / spice bloom      0x44e8e0.c:33, 0x8d5fb0.c:310, cleared 0x44f110.c:23
    //   0x0000e000 TILEATR passability (0x2000 vehicle, 0x4000 infantry, 0x8000 buildable;
    //              0x8000 cleared under +0x50 by 0x44dbd0.c:50, restored by 0x8d5cc0)
    //   0x00010000 TILEATR sand             0x8d5fb0.c:201-203
    //   0x000e0000 concrete owner side<<17  0x8d5fb0.c:206, 0x456210.c:60
    //   0x00700000 spice amount 0..7 <<20   0x8d5fb0.c:215/242/246, 0x497b90.c:704-783, 0x49be60.c:357/368
    //   0x00800000 aircraft over tile       0x49f370 (set) / 0x49f330 (clear)
    //   0x01000000 sandworm block           0x494260.c:249 (set) / :357 (clear)
    //   0x0e000000 infantry side<<25        0x45593e.c:240, 0x494260.c:264-267
    //   0x10000000 friendly-vehicle bay/ramp 0x44dbd0.c:98/107/112, cleared 0x44df60.c:46
    //   0xe0000000 TILEATR terrain type     0x8d5fb0.c:201-203
    uint32_t oflags = 0;
};

struct TileCoord {
    int x = 0;
    int y = 0;
};

// Original CUnit state (+0x10) values, decoded from UpdateUnit 0x497b90 (jump table 0x49b770, 2..0x21).
namespace OrigState {
enum : uint8_t {
    None = 1,            // +0x14 prevState "nothing saved"
    Idle = 2,
    AttackTarget = 3,
    AttackUnit = 4,
    AttackBuilding = 5,
    AttackTile = 6,
    Move = 7,
    Nudge = 8,           // nudge onto tile
    MoveAside = 9,       // esMoveAside (0x497af0 sets it on blockers)
    ClearObstacle = 0x0a,
    HarvestB = 0x0b,     // 0x0b..0x10 harvest cycle
    HarvestC = 0x0c,
    HarvestD = 0x0d,
    HarvestE = 0x0e,
    HarvestF = 0x0f,
    Harvest10 = 0x10,
    Dying = 0x11,
    WaitCarryall = 0x12,
    Carried = 0x13,
    CarryallOps = 0x15,
    Ascend = 0x16,
    EnterBuilding = 0x17,
    RepairPad18 = 0x18,  // 0x18..0x1a repair pad
    RepairPad19 = 0x19,
    RepairPad1A = 0x1a,
    Worm1B = 0x1b,       // 0x1b..0x1d sandworm
    Worm1C = 0x1c,
    Worm1D = 0x1d,
    DeployMCV = 0x1e,
    Devastator = 0x1f,
    Thumper = 0x20,
    Countdown = 0x21,
};
}

enum class UnitOrder : uint8_t {
    Idle = 0,
    Move,
    ForceMove,
    Guard,
    AttackUnit,
    AttackBuilding,
    AttackGround,
    CaptureBuilding,
    RepairAtPad,
    HarvestSeekSpice,
    HarvestMine,
    HarvestReturn,
    HarvestUnload,
    HarvestDockTip,    // 0x497b90.c:925-945: align SE (dir=12) on dock tile & step anim_frame 0..N-1 (5t/frame)
    HarvestDockLower,  // 0x497b90.c:998-1019: lower bed anim_frame N-1..0 (5t/frame) after spice_carried==0
    DeployMCV,         // 0x49b156 (State 0x1e): finish step, rotate MCV hull to dir=29 (WNW), verify CanDeployMCV & transform
    ClearObstacle,     // 0x499285 (State 0x0a): shoot blocking enemy wall/unit on routeMode>=2 then resume saved move
    Deploy,            // mirror of the deployed states 0x1f Devastator / 0x20 Thumper / 0x21 (orig_states.cpp)
};

struct UnitEntity {
    int id = 0;
    uint8_t side = 0;
    uint8_t type = 0;
    int32_t x_fp = 0;  // 16.16 fixed point pixel coordinates
    int32_t y_fp = 0;
    uint8_t sub_slot = 0;       // +0x53 infantry slot 0..4 on blockFrom
    uint8_t facing = 0;         // 0..31
    uint8_t turret_facing = 0;  // 0..31
    uint8_t idle_turret_goal = 0;    // +0x56 idle turret goal (0x45593e.c:101 starts it with +0x55; 0x494210)
    uint8_t anim_frame = 0;
    uint8_t move_turn_cd = 0;   // turn_rate_delay tick counter (0x493eb0)
    uint8_t turret_turn_cd = 0; // turret_turn_delay tick counter (0x493f40)
    int32_t hp = 0;
    int32_t max_hp = 0;
    bool selected = false;
    int8_t control_group = -1;  // -1=none, 1..9
    bool alive = true;

    // Orders & Pathfinding
    UnitOrder order = UnitOrder::Idle;
    std::vector<TileCoord> path;
    int path_index = 0;
    int target_entity_id = 0;   // +0x0c target index / +0x26 target side (one encoded id; 0x496b00.c:30-33)
    bool target_is_air = false;
    int32_t target_ground_x_fp = 0;
    int32_t target_ground_y_fp = 0;
    int fire_cooldown = 0;
    int retarget_timer = 0;

    // Harvester state
    int spice_carried = 0;      // 0..700 Solarie worth of spice
    int harvest_timer = 0;
    int home_refinery_id = 0;
    int last_spice_x = -1;
    int last_spice_y = -1;

    // Special mechanics (Deviator 1920t gas, Stealth cloak, Devastator 100t meltdown, Thumper, Sandworm U25)
    uint8_t original_side = 0;
    int deviate_timer = 0;
    int stealth_reveal_ticks = 0;
    bool saboteur_cloaked = true;
    bool crate_stealthed = false;    // 0x8d4ce0: permanent 5x5 Stealth Crate cloak (UFLAGS_STEALTH)
    uint8_t map_facing = 0xff;       // load-only (not saved): facing byte of an extended .MAP unit (0x8d5fb0.c:385-399)
    bool turning_in_place = false;   // mirror of uflags & 0x20 (orig_sync_legacy_fields)
    int32_t move_speed_fp = 0;       // +0x00 step speed (MoveUnit 0x494260.c:186-209)
    int16_t move_steps = 0;          // +0x4f steps left in the current square move (byte, 0x494260.c:220)
    int16_t move_half_steps = 0;     // +0x4e halfway threshold (steps >> 1), blockFrom released below it
    uint8_t route_mode = 0;          // +0x75 routeMode 0..3 (GetNextSquare 0x4936a0 escalation)
    UnitOrder saved_order = UnitOrder::Idle; // 0x499285 prevState restored after ClearObstacle
    int16_t saved_goal_tx = -1;      // +0x50 goal saved while shooting an obstacle (0x4936a0.c:197-202)
    int16_t saved_goal_ty = -1;      // +0x51
    int16_t move_goal_tx = -1;       // mirror of dest +0x48 while it differs from blockFrom (-1 = none)
    int16_t move_goal_ty = -1;       // mirror of dest +0x49
    uint8_t repath_wait_ticks = 0;   // save layout / CRC only: our A* (find_path) is deleted (roadmap 11); original: wait78
    uint8_t group28 = 0xFF;      // +0x28 CAI group (0xff none; ModelAddUnit 0x45593e disasm 0x4559cd, orig_ai.cpp)
    uint8_t suppression_ticks = 0;   // 0x497b90 +0x2a: 1..39 suppression / Deviator gas timer
    bool prone = false;              // 0x4940d0 +0x24: infantry prone crawl state (frames 13..21, speed >> 1)
    uint8_t stealth_fade_step = 0;   // 0x49f610 +0x31: 0..22 cloak/uncloak shimmer transition counter
    bool deploy_pending = false;     // Devastator/Thumper finishes current tile step before deploying (0x49b309/0x49b45f)
    int16_t move_from_tx = -1;       // mirror of blockFrom bf_x while a step is in progress (-1 at rest)
    int16_t move_from_ty = -1;
    int16_t move_to_tx = -1;         // mirror of blockTo bt_x while a step is in progress (-1 at rest)
    int16_t move_to_ty = -1;
    uint8_t move_to_slot = 0;        // +0x52 infantry slot on blockTo
    bool move_from_released = true;  // mirror of !(uflags & 0x10000000)
    int16_t cloak_energy = 160;      // Saboteur rechargeable cloak bar (0..160)
    int16_t explode_countdown = 0;   // >0: Devastator 100-tick meltdown (0x497b90:1893-1919)
    bool thumping = false;           // Thumper Infantry deployed on sand (0x497b90:1920-1978)
    uint8_t thump_ticks = 0;
    bool airlifted = false;          // mirror of uflags & 0x100 on a ground unit: carried (state 0x13)
    bool manual_hold = false;    // prevents Harvester from auto-returning to sand after manual Move/Stop
    int32_t guard_x_fp = 0;      // leash anchor for Guard auto-acquire (0x497b90 +0x50/+0x51)
    int32_t guard_y_fp = 0;
    int fire_anim_ticks = 0;     // infantry firing frame timer & vehicle turret recoil timer
    int32_t last_attacker_id = 0;        // 0x8fc8c0 +0x32: hostile unit entity ID that damaged this unit
    uint8_t last_attacker_side = 0xFF;   // 0x8fc8c0 +0x30: side of last_attacker_id (0xFF = none)
    uint8_t ticks_since_attacked = 255;  // 0x497b90 +0x2a: 8-tick counter since last hit (saturates at 255)
    uint8_t stationary_ticks = 0;        // 0x497b90 +0x2c: 8-tick counter while stationary (GroupStable_AI >= 10)
    bool ai_engaged = false;             // unused since roadmap 8b (save layout): +0x08 & 0x100000 is in uflags
    bool ai_protection_active = false;   // unused since roadmap 8b (save layout): +0x08 & 0x8 is in uflags
    uint8_t smoke_timer = 0;             // 0x497b90 +0x27: damaged vehicle smoke burst timer (-1 every 4 ticks)
    bool attacked_in_window = false;     // 0x497b90 +0x08 & 0x01: hit in current 8-tick window (Deviator -240 decay)
    uint8_t inf_anim_sub_timer = 0;      // 0x4940d0 +0x29: 4-tick infantry animation & prone trigger cadence
    uint16_t tag = 0;                    // 0x8d5fb0 / 0x8fc900: extended .MAP / ADDUNITS entity tag
    bool ai_in_guard_group = false;      // unused since roadmap 8b (save layout): the +0x1d3d group is unit +0x28

    // ---- Original CUnit state-machine fields (being ported; see re/map_v2/PORTING_ROADMAP.md step 4) ----
    uint8_t st = OrigState::Idle;        // +0x10 state (2..0x21)
    uint8_t prev_st = OrigState::None;   // +0x14 prevState (saved on entering 9, restored on entering 2)
    uint8_t f19 = 0;                     // +0x19 cleared when entering Dying (0x49deb0)
    uint8_t f1e = 0;                     // +0x1e blocks 0x10 -> 0x0b transition when non-zero (0x49deb0)
    uint8_t path_len74 = 0;              // +0x74 stored route length (cleared by SetState)
    uint16_t path_val76 = 0;             // +0x76 (cleared by SetState; route length used by GetNextSquare)
    uint16_t wait78 = 0;                 // +0x78 blocked-wait countdown (GetNextSquare)
    uint8_t flag7a = 0;                  // +0x7a (cleared by SetState)
    // +0x08 flag word. Bits owned by the ported movement core (src/game/orig_move.cpp):
    //   0x80000000 state just changed (SetState 0x49deb0.c:95)
    //   0x40000000 first sharp turn after a state change: re-check the whole stored route once the
    //              turn is over (set 0x494260.c:290-292, consumed :113-131)
    //   0x10000000 blockTo is reserved on the map (set 0x494260.c:147, cleared :374 / 0x495560.c:215)
    //   0x00000020 turning in place before a step (set 0x494260.c:294, cleared :103 / :282)
    // Bits 0x40 (aircraft), 0x100 (carried by a carryall) and 0x400000 (being removed: entering a
    // building 0x496d10.c:69, crushed 0x49f8f0.c:38, killed while carried 0x49cde0.c:34) are read as
    // "0x400140" by 0x49f4a0 / 0x4a5270 / 0x4a54a0; for our ground units 0x100 is derived from
    // `airlifted` (orig_move.cpp: orig_flags_400140); 0x40 is set on aircraft (orig_air.cpp, roadmap 6c).
    uint32_t uflags = 0;

    // ---- Original CUnit movement fields (roadmap 5c; GetNextSquare 0x4936a0, MoveUnit 0x494260,
    //      MoveUnitSimple 0x495560, MoveAside 0x497af0 / 0x45dee0). Offsets are CUnit offsets.
    // Shared with fields above: +0x00 speed = move_speed_fp, +0x4e half = move_half_steps,
    // +0x4f steps = move_steps (byte range 0..255), +0x50/+0x51 = saved_goal_tx/ty, +0x52 slot on
    // blockTo = move_to_slot, +0x53 slot on blockFrom = sub_slot, +0x54 = facing, +0x55 = turret_facing,
    // +0x1a = move_turn_cd, +0x1b = turret_turn_cd, +0x74 = path_len74, +0x75 = route_mode,
    // +0x76 = path_val76, +0x78 = wait78, +0x7a = flag7a.
    uint8_t dest_x = 0, dest_y = 0;      // +0x48/+0x49 destination square (ModelAddUnit 0x45593e.c:93-104)
    uint8_t bf_x = 0, bf_y = 0;          // +0x4a/+0x4b blockFrom: the square the unit stands on
    uint8_t bt_x = 0, bt_y = 0;          // +0x4c/+0x4d blockTo: next square (marked while uflags & 0x10000000)
    int32_t dpx_fp = 0, dpy_fp = 0;      // +0x40/+0x44 pixel goal of the current step (0x494260.c:150-184)
    uint8_t route_x[12] = {};            // +0x5c..+0x67 stored route x, next step = route_x[path_len74 - 1]
    uint8_t route_y[12] = {};            // +0x68..+0x73 stored route y (0x4936a0.c:71-72)
    int16_t repair_pad5a = -1;           // +0x5a repair pad building index (0x45593e.c:79; read 0x8d9e20.c:58-69)
    uint16_t obj_index = 0xFFFFu;        // +0x8c index in the side's object pool (0x46b990.c:63-73, 0x46bd40)
    uint8_t obj_pool_side = 0xFF;        // not original: the side whose pool obj_index came from
    uint8_t sel0f = 0;                   // +0x0f event-system copy of the selection +0x19 (0x8e51e0 type 0x38, 0x8fc080)
    // Not original: bookkeeping of the bridge between our UnitOrder layer and the ported state
    // machine (orig_move.cpp). bridge_order = the order st was last synced to; bridge_goal = the
    // u.path goal last copied into dest_x/dest_y (-1 = none).
    UnitOrder bridge_order = UnitOrder::Idle;
    int16_t bridge_goal_x = -1;
    int16_t bridge_goal_y = -1;

    // ---- Original CUnit combat fields (roadmap 6a, src/game/orig_combat.cpp) ----
    // +0x08 bits owned by the combat port: 0x1 hit since the last update (0x8fc8c0.c:84, consumed
    // 0x497b90.c:239-252), 0x2 fired (0x495b90.c:124, consumed .c:264-266), 0x4 cloaked and 0x10 can
    // cloak (0x49f580 / 0x49f5c0 / 0x49f610), 0x1000 deviated (0x8fc8c0.c:131-133).
    // Shared with fields above: +0x1c reload = fire_cooldown, +0x27 smoke = smoke_timer, +0x29 saboteur
    // energy = cloak_energy, +0x2a = ticks_since_attacked, +0x2c = stationary_ticks, +0x2d =
    // original_side, +0x2e Deviator countdown (8-tick units) = deviate_timer, +0x30/+0x32 attacker =
    // last_attacker_side/last_attacker_id, +0x31 cloak flip lock = stealth_fade_step, +0x56 turret goal
    // = idle_turret_goal.
    uint8_t fired_ago = 0xff;            // +0x2b 8-tick counter since the last shot (0x45593e.c:69)
    uint8_t corpse2f = 0xff;             // +0x2f state-0x11 countdown, 10 vehicles / 50 infantry from creation
                                         // (0x45593e.c:56-61); 0xff after removal (ours: marks a removed unit)

    // ---- Original CUnit fields of the remaining ground states (roadmap 6b, src/game/orig_states.cpp) ----
    // Shared with fields above: +0x1e = f1e (harvester dock frame / infantry frame), +0x24 = prone,
    // +0x5a = repair_pad5a (now the pad's per-side object index, like +0x58).
    uint8_t f25 = 0;                     // +0x25 delay: harvest / unload / dock beat, repair-pad exit wait,
                                         //       infantry frame sub-counter (0x4940d0) (0x45593e.c:54)
    uint8_t f29 = 0;                     // +0x29 harvester loads (0..7), Devastator / state 0x21 countdown,
                                         //       Thumper beat counter (0x45593e.c:71). Saboteur energy stays
                                         //       in cloak_energy (same byte in the original).
    uint8_t inf_act20 = 0;               // +0x20 infantry animation action (0x494050 / 0x4940d0, table 0x4e9530)
    uint16_t ref58 = 0xFFFFu;            // +0x58 refinery: per-side object index of the building (0x45593e.c:74,
                                         //       ModelAddUnit -> 0x4a5e80; 0x4a4740(side, +0x58))

    // ---- Original CUnit fields of aircraft and sandworms (roadmap 6c, src/game/orig_air.cpp) ----
    // Aircraft are units with uflags & 0x40 (0x45593e.c:115-158); +0x54 = facing, +0x55 = turret_facing
    // (wanted heading), +0x29 = f29, +0x2b = fired_ago, +0x2c = stationary_ticks (see orig_air.h).
    // Sandworm: +0x25 = f25 sleep, +0x1b = turret_turn_cd (101-tick counter), +0x29 = f29 eaten.
    int32_t z_fp = 0;                    // +0x3c altitude (0x3c0000 = 60 px cruise, 0xa0000 = 10 px landed)
    uint8_t carry_state26 = 0;           // +0x26 of a carryall: the state its passenger gets back
                                         //       (queue entry +0x10, 0x497b90.c:315)
    // ---- Roadmap 9b (src/game/orig_events.cpp) ----
    // The bytes of the 0x94-byte CUnit that no other field of this struct mirrors. Only the Gruntmods
    // event system reads / writes them (raw field events 0x37 / 0x8fb7a0, filters 0x8f9580); the slot is
    // zeroed when the object is created (0x46bdb0), so they start at 0. Index = CUnit offset.
    std::array<uint8_t, 0x94> rawx{};
};

struct BuildingEntity {
    int id = 0;
    uint8_t side = 0;
    uint8_t type = 0;
    int tile_x = 0;
    int tile_y = 0;
    int32_t x_fp = 0;
    int32_t y_fp = 0;
    uint8_t turret_facing = 0;
    uint8_t turret_turn_cd = 0; // 0x49bd90: bt.turret_turn_delay tick counter
    int32_t hp = 0;
    int32_t max_hp = 0;
    bool selected = false;
    bool alive = true;
    bool repairing = false;     // +0x28 & 0x1 (flags28)
    bool is_primary = false;    // +0x28 & 0x80 (flags28)
    // load-time only (not saved): parameter 5 of the 0x4563b0 call that made this .MAP building; 0 lets
    // 0x4563ef give a refinery its free harvester (0x4563ef.c:186-210). TILEDATA buildings pass 0
    // (disasm 0x8d715e-0x8d7181), extended ones bit 10 of the tile special (0x8d5fb0.c:337).
    bool map_no_free_harvester = true;
    bool degrades_no_concrete = false;  // +0x28 & 0x8000; 0x4563ef / 0x49b7f0:94: placed without full concrete -> -1 HP / 16 ticks down to 50%
    uint8_t upgrade_level = 0;
    int fire_cooldown = 0;
    int anim_tick = 0;
    int build_anim_frame = -1;  // mirror of +0x3e / 3 while +0x28 & 6 (origbldg::anim1_frame), -1 otherwise
    int build_anim_delay = 0;   // unused since roadmap 6d (save layout)
    int16_t anim2_ticks = 0;    // unused since roadmap 6d (save layout): anim2 is +0x3f anim3f / +0x28 & 0x30
    uint8_t burn_timer = 0;     // 0x49b7f0 +0x3d: BUILEXP burn duration (-1 every 4 ticks)
    uint8_t emitter_mask = 0xFFu; // 0x49b7f0 +0x4c: per-emitter active bitmask
    int32_t prev_hp_seen = -1;  // unused since roadmap 6d (save layout; the fire is lit by 0x8d4a80 only)
    uint16_t tag = 0;           // 0x8d5fb0: extended .MAP building tag
    int manual_target_id = 0;   // +0x2c/+0x3c target (ProcessOrder 0x1D..0x1F, or kept by 0x496790.c:104-106)
    bool manual_target_is_bldg = false;
    bool manual_target_is_air = false;   // the target is an aircraft (air_units)
    uint16_t obj_index = 0xFFFFu;        // +0x8c index in the side's object pool (0x4563b0 -> 0x46bd40); building +0x42 mirrors it
    uint8_t obj_pool_side = 0xFF;        // not original: the side whose pool obj_index came from
    uint8_t sel0f = 0;                   // +0x0f event-system copy of the selection +0x35 (0x8e51e0 type 0x42, 0x8fc0c0)
    bool was_captured = false;  // +0x28 bit (flags28); 0x46d6d0 +0x08 & 0x400: captured building flag for MonitorBuildings_AI
    bool being_entered = false; // +0x28 & 0x1000000: an engineer / saboteur is entering it (0x496d10.c:70,
                                //  cleared on the captured copy 0x46d6d0.c:85); blocks a second entry (.c:52)

    // ---- Original CBuilding fields (roadmap 6d, src/game/orig_building.cpp) ----
    // +0x28 is bflags | repairing (0x1) | is_primary (0x80) | degrades_no_concrete (0x8000) |
    // being_entered (0x1000000) | was_captured (0x2000000) (origbldg::flags28). Shared with fields above:
    // +0x37 = fire_cooldown, +0x3d = burn_timer, +0x4c = emitter_mask, +0x36 = turret_turn_cd.
    uint8_t bst = 2;                 // +0x30 state: 2, 4, 5, 6, 0x11 (0x4563ef.c:54, 0x49e120)
    uint32_t bflags = 0;             // +0x28 (0x4563ef.c:80-82: template +0x58, then the runtime bits)
    uint8_t anim3e = 0;              // +0x3e anim1 counter: build-up 0.., sale frames*3-1 ..1 (3 ticks a frame)
    uint8_t anim3f = 0;              // +0x3f anim2 counter (0x49b7f0.c:30-36)
    uint8_t death3b = 0;             // +0x3b state-0x11 countdown (30 after 0x49ca10, 1 after a capture)
    uint8_t age41 = 0xffu;           // +0x41 8-tick age counter, 0 when hit (0x4563ef.c:88, 0x49b7f0.c:103-114)
    uint8_t seller40 = 0;            // +0x40 owner side / side that sold it (0x4563ef.c:62, 0x456ee0.c:33)
    bool orig_init = false;          // not original: orig_4563ef_init ran for this building
    uint8_t sq14x = 0, sq14y = 0;    // +0x14 / +0x15 square of state 6 (0x497090); no setter in the binary
    // +0x50 / +0x52: the first attacker (side, object), set by the damage pass 0x8d4a80.c:101-104 when +0x52 is
    // still -1, cleared by 0x4563ef.c:61-64 / 0x46d6d0.c:62; read by DoDefence 0x41c270 (roadmap 8b).
    // [bridge] +0x52 holds the shooter's entity id (0 = none) instead of its object index.
    uint8_t atk50 = 0xff;
    int atk52_id = 0;
    // Roadmap 9b: the CBuilding bytes no other field mirrors (+0x20, +0x39, +0x3a, +0x54.., see
    // orig_events.cpp bldg_byte); written by event 0x41 (0x8ed7d0 -> 0x8fb7a0), read by 0x8f8200.
    std::array<uint8_t, 0x94> rawx{};
};

// .MIS condition record (28 bytes at offset 0x10058 in _<CODE>.MIS, from 0x452490 / 0x8e6290)
struct MissionCondition {
    uint8_t type = 0;       // 0=BldgExists, 1=UnitExists, 2=Interval, 3=Timer, 4=Casualties, 5=BaseDestroyed, 6=UnitsDestroyed, 7=Revealed, 8=Harvested, 9=Flag, 12=Allegiance, 13=Difficulty
    uint8_t side = 0;       // +0x18
    uint8_t bldg_type = 0;  // +0x1a: bldg_type OR inactive_flag (Interval/Timer) OR mode (Harvested) OR side2 (Allegiance)
    uint8_t unit_type = 0;  // +0x1b: unit_type OR timer_op (0='>', 1='<', 2='=', 3='%') OR specific_side (Harvested) OR allegiance (Allegiance)
    uint32_t arg0 = 0;      // +0x00: timer ticks / interval period
    uint32_t arg1 = 0;      // +0x04: interval initial delay
    uint32_t arg2 = 0;      // +0x08: interval max runs / casualties min / revealed count / harvested goal / flag value
    uint32_t x = 0;         // +0x0c: revealed tile X (uint8_t in 0x8e6290)
    uint8_t x2 = 0;         // +0x0d: second tile X (0x8e6290:92)
    uint8_t coord_var_mask = 0; // +0x0e: coordinate variable-indirection bitmask
    uint8_t field_var_mask = 0; // +0x0f: field variable-indirection bitmask
    uint32_t y = 0;         // +0x10: revealed tile Y (uint8_t in 0x8e6290)
    uint8_t y2 = 0;         // +0x11: second tile Y / filter op byte 0
    std::array<uint8_t, 3> ext_ops{}; // +0x11..+0x13: extended check/filter operator & mode bytes
    uint32_t base_tick = 0; // +0x14: base_tick for Interval/Timer (reset to 0 at mission start, 0x8d5fb0:109)
    float threshold = 0.0f; // +0x14: casualties ratio threshold
    bool flag_value = false;
    uint32_t run_count = 0; // legacy runtime counter (kept for v2 save compatibility)
    // The 28 file bytes as loaded (DAT_009b6120 + i * 0x1c). The event system (src/game/orig_events.cpp)
    // works on its own copy of these bytes in GameWorld::evs; the fields above are only a parsed view
    // of the file and are not updated at run time.
    std::array<uint8_t, 28> raw{};
};

// .MIS event record (72 bytes at offset 0x0ee58 in _<CODE>.MIS, from 0x453120 / 0x8e5da0 / 0x8e51e0)
struct MissionEvent {
    uint8_t type = 0;          // 0=Deploy, 1=Reinforce, 2=Allegiance, 3=Leave, 4=Beserk, 5=PlaySound, 6=SetBuildRate, 7=SetAttackBuildingRate, 8=SetCash, 9=SetTech, 10=Win, 11=Lose, 12=SwitchMySide, 13=HideMap, 14=Reveal, 15=ShowTimer, 16=HideTimer, 17=ShowMessage, 18=AddUnits, 19=SetFlag
    uint8_t num_conds = 0;     // +0x0c (0..12)
    uint8_t side = 0;          // +0x0f
    uint8_t side2 = 0;         // +0x10: second side for Allegiance / sound mode
    uint8_t allegiance = 0;    // +0x11: 0=Friendly, 1=Hostile, 2=Neutral OR math op (0x8fb3f0)
    uint8_t deploy_action = 0; // +0x12: 0=Guard, 1=Attack, 2=Retreat, 3=Stay OR bool flag
    uint8_t num_units = 0;     // +0x0e: unit count OR Reveal radius (0 = full map!)
    uint8_t event_flags = 0;   // +0x2e: 0x01=auto-block once, 0x02=blocked, 0x04=OR-conditions
    uint32_t x = 0;            // +0x00 (uint8_t tile X)
    uint32_t y = 0;            // +0x04 (uint8_t tile Y)
    std::array<uint8_t, 3> x_ext{}; // +0x01..+0x03 (x2, px_off_x, spread_x)
    std::array<uint8_t, 3> y_ext{}; // +0x05..+0x07 (y2, px_off_y, spread_y)
    uint8_t coord_var_mask = 0;     // +0x1f
    uint8_t field_var_mask = 0;     // +0x20
    uint8_t filter_skip = 0;        // +0x2d
    uint32_t value = 0;        // +0x08 (int32 value / delay / ticks / sound ID)
    uint32_t msg_id = 0;       // +0x44: Text.UIB index for ShowMessage
    std::array<uint8_t, 14> cond_ids{};
    std::array<uint8_t, 14> cond_neg{};
    std::array<uint8_t, 20> unit_types{};
    bool fired = false;        // legacy v2 save flag (synced to event_flags & 0x02)
    // The 72 file bytes as loaded (DAT_009a3fc0 + i * 0x48); see MissionCondition::raw.
    std::array<uint8_t, 72> raw{};
};

// Inverse of the .MIS parser (mission.cpp parse_condition_28 / parse_event_72): writes the parsed fields
// back into `raw`. For records built field by field (tests, tools); the event system reads `raw`.
void pack_raw(MissionCondition& c);
void pack_raw(MissionEvent& e);

struct AiDefendArea {
    uint8_t x0 = 0;
    uint8_t x1 = 0;
    uint8_t y0 = 0;
    uint8_t y1 = 0;
    int32_t strength = 0;
    int32_t interval = 100;
    int32_t timeout = -1;
};

// Our named view of one side's CAI record (.MIS offset 0x58 + side * 0x1db8; defaults 0x41af50, read 0x44f8e0.c:134);
// the simulation uses the record bytes cai_raw (orig_ai.cpp init_record)
struct AiSideConfig {
    uint8_t side_id = 0;                // +0x00
    bool ai_active = false;             // +0x01
    bool enable_practice = false;       // +0x03 (NOT +0x1d90!)
    bool buy_units = true;              // +0x04
    bool upgrade_buildings = true;      // +0x05
    bool dont_sell = false;             // +0x07
    uint8_t unit_ratio_jitter_pct = 20; // +0x0a
    int32_t squish_range_sq = 9;        // +0x14 (3^2 tiles)
    bool squish_infantry = true;        // +0x1c
    bool guard_area_enabled = true;     // +0x1d
    bool berserk = false;               // +0x1e
    uint8_t free_percentage = 0;        // +0x0f0d (campaign guardGroup -> reserveGroup %)
    int32_t first_attack_bldg_delay = 12000; // +0x0f10
    int32_t attack_building_rate = 15000;    // +0x0f14
    int32_t emergency_build_rate = 1;        // +0x0f28
    uint8_t attack_bldg_strength_pct = 40;   // +0x0f3d
    uint8_t protection_strength_pct = 75;    // +0x0f3e (_PRAC.MIS: 75)
    uint8_t approach_strength_pct = 15;      // +0x0f40 (_PRAC.MIS: 15)
    uint8_t max_protection_groups = 2;       // +0x0f43 (_PRAC.MIS: 2)
    uint8_t max_guard_groups = 2;            // +0x0f45 (_PRAC.MIS: 2)
    uint32_t guard_base_radius_sq = 64;      // +0x0f50 (_PRAC.MIS: 64 = 8 tiles)
    bool guard_buildings = true;             // +0x0f56
    int32_t guard_group_size = 300;          // +0x0f5c
    uint8_t timing_random_pct = 25;          // +0x0f6e
    // +0x1054: [0..8] CashStash reserve floors (_PRAC.MIS: [5]=BuildBuildings 2500, [6]=BuildUnits 2575, [8]=BuyUnitsFromStarport 1800)
    std::array<int32_t, 9> cash_stash{1800, 1800, 1800, 1800, 1800, 2500, 2575, 1800, 1800};
    int32_t best_unit_dist_wt_q16 = 65536;          // +0x0f60 (Q16.16)
    int32_t best_bldg_dist_wt_q16 = 65536;          // +0x0f64 (Q16.16)
    uint8_t rand_best_bldg = 50;                    // +0x0f6c
    uint8_t morale_default = 80;                    // +0x1078[5] (_PRAC.MIS AttackBuilding: 80)
    uint8_t splinter_rand = 20;                     // +0x0f6f (GroupSizeRandomPercentage)
    std::array<int32_t, 19> task_spd_wt_q16{};      // +0x0f70 (Q16.16)
    std::array<int32_t, 19> task_hp_wt_q16{};       // +0x0fbc (Q16.16)
    std::array<int32_t, 19> task_dmg_wt_q16{};      // +0x1008 (Q16.16)
    std::array<uint8_t, 19> morale_table{};         // +0x1078..+0x108a per-task morale threshold (0x41af50: 100, [5]=80)
    bool disable_unit_facings = false;              // +0x108b (Gruntmods 0x8d75c0)
    int32_t min_space_between_buildings = 0;        // 0 = honor exact per-template bt.build_spacing (0x420e90)
    std::array<int32_t, 100> bldg_target_prio_q16{};// +0x121c (Q16.16)
    std::array<float, 100> bldg_repair_val{};       // +0x13ac (legacy read)
    std::array<int32_t, 100> bldg_repair_q16{};     // +0x13ac (Q16.16)
    std::array<int32_t, 100> bldg_rebuild_delay{};  // +0x153c (default 850 ticks)
    std::array<float, 100> building_ratios{};       // +0x16cc (legacy read)
    std::array<int32_t, 100> building_ratios_q16{}; // +0x16cc (Q16.16)
    std::array<int32_t, 100> max_buildings{};       // +0x185c (indexed by building_group 0..23)
    uint8_t auto_berserk_mode = 0;                  // +0x19f5 (0=Practice only, 1=DISABLED, 2=Force enabled)
    std::array<float, 60> unit_ratios{};            // +0x19f8 (legacy read)
    std::array<int32_t, 60> unit_ratios_q16{};      // +0x19f8 (Q16.16)
    std::array<int32_t, 60> unit_repair_q16{};      // +0x1ae8 (Q16.16)
    std::array<int32_t, 60> unit_target_prio_q16{}; // +0x1bd8 (Q16.16)
    uint8_t harvesters_per_refinery = 2;            // +0x1d04
    uint8_t carryalls_per_refinery = 1;             // +0x1d05
    uint8_t max_repair_units = 5;                   // +0x1d08
    int32_t building_repair_ticks = 8;              // +0x1d0c
    int32_t unit_repair_ticks = 32;                 // +0x1d10
    bool repair_units = true;                       // +0x1d14
    bool repair_guarding_units = true;              // +0x1d15
    int32_t special_weapon_delay = 0;               // +0x1d18
    int8_t morale_modifier = 0;                     // +0x1d1c
    uint8_t emergency_carryall_chance = 50;         // +0x1d1f (InitAI: 25, _PRAC.MIS: 50)
    int32_t unit_build_rate = 80;                   // +0x1d2c
    uint32_t protection_delay = 4;                  // +0x1d34 (_PRAC.MIS: 4)
    uint32_t defend_ticks = 25;                     // +0x1d38 (_PRAC.MIS: 25)
    bool protect_even_if_airlifted = true;          // +0x1d44 (_PRAC.MIS: 1)
    bool rebuild_buildings = true;                  // +0x1d45
    uint8_t num_defend_areas = 0;                   // +0x1d51
    std::array<AiDefendArea, 5> defend_areas{};     // +0x1d54..+0x1db7
    std::array<uint8_t, 60> protect_unit{};         // +0x1cc8 (_PRAC.MIS: [8]=1 Harvester)
    // The raw 0x1db8-byte CAI_ record as read from the file (0x44f8e0 / 0x8d5fb0 copy it verbatim into
    // DAT_004f4118 + side * 0x1db8). The fields above are our older parse of it (used by the 8b military
    // placeholder); the original AI (src/game/orig_ai.cpp) runs on GameWorld::cai, initialised from this.
    std::array<uint8_t, 0x1db8> cai_raw{};
    bool cai_raw_loaded = false;
};

// Initial pre-placed AI building snapshot for rebuild-in-place (FUN_0041e920 / FUN_0041eab0 AIInitBldg)
struct AiInitBuilding {
    uint8_t tile_x = 0;
    uint8_t tile_y = 0;
    uint8_t bldg_type = 0;
    uint8_t rebuild_count = 1;      // +0x0d (0x41e920:46 sets 1; decremented when destroyed in 0x41eab0:40)
    int32_t rebuild_timer = 0;      // +0x04 (seeded from bldg_rebuild_delay[btype] = 850 ticks on destruction)
    bool was_alive = true;          // tracks live -> destroyed transition for MonitorBuildings_AI
};

struct MapBloomSeed {
    int tile_x = 0;
    int tile_y = 0;
    int timer = 2000;   // 0: draw 2000 + rand % 1000 at load; -1: draw, then 1 (0x8d5fb0.c:287-298)
    uint8_t respawns = 255;
    bool matured = false;
    uint8_t stage = 7;  // 0x8d5fb0.c / 0x44ea70.c: 7=buried seed, 8..10=3 growing mound stages
    uint8_t ext_data = 0;
};

// One special-layer square that makes something, in 0x8d5fb0's row-major scan order: a bloom / crate record
// (index into bloom_seeds / crate_seeds) or an extended building / unit (0x2000 / 0x4000 in sp).
struct MapScanEntry {
    // kDrawOnly: a 0x29..0x2d bloom that found no timed-object slot still draws its timer (0x8d5fb0.c:535-564)
    static constexpr uint8_t kBloom = 0, kCrate = 1, kExtBuilding = 2, kExtUnit = 3, kDrawOnly = 4;
    uint8_t kind = 0;
    uint8_t x = 0, y = 0;
    uint16_t sp = 0;
    uint16_t index = 0;
};
// One TILEDATA object: DAT_006d7de8[sp] (bit 31 building, side in bits 16..23, group in the low byte).
struct MapTileDataEntry {
    uint8_t x = 0, y = 0;
    uint32_t td = 0;
};

struct MapCrateSeed {
    int tile_x = 0;
    int tile_y = 0;
    uint8_t kind = 0;
    uint8_t ext_data = 0;
    uint8_t image = 0;
};

struct RadarColorRule {
    uint32_t req_flags = 0;
    uint32_t req_attr = 0;
    uint32_t excl_flags = 0;
    uint32_t excl_attr = 0;
    uint32_t rgb24 = 0;
    uint16_t rgb555 = 0;
};

// 0x41af50 InitAI: writes the default 0x1db8-byte CAI record of `side` into r.
void orig_41af50_cai_defaults(uint8_t* r, uint8_t side);

struct MissionState {
    std::string mission_id;
    std::string mission_name;
    std::string music_track;
    std::string briefing_key;
    std::string briefing_text;
    std::unordered_map<int, std::string> custom_text;
    std::array<int32_t, 256> mission_vars{};
    int mission_number = 0;
    std::string tileset_name;
    std::string tileatr_name;
    uint8_t player_side = 0;  // 0=Atreides (A*), 1=Harkonnen (H*), 2=Ordos (O*), or SideId= from .ini
    int32_t mission_timer = -1;  // .MIS +0x1072A (-1 = hidden, >=0 = countdown ticks)
    std::array<uint8_t, 8> side_tech{};
    std::array<uint8_t, 8> side_house{};
    std::array<uint8_t, 8> side_color{0, 1, 2, 3, 4, 5, 6, 7};  // COLOURS.BIN palette index per side (0..7)
    std::array<int32_t, 8> side_cash{};
    std::array<int32_t, 8> side_spice{};
    std::array<std::array<uint8_t, 8>, 8> diplomacy{};
    std::array<AiSideConfig, 8> ai_sides{};
    std::array<std::vector<AiInitBuilding>, 8> ai_init_bldgs{};
    std::array<uint32_t, 800> tile_attrs{};
    std::array<int32_t, 800> tile_tooltip_ids{};  // second 3200B of TILEATR*.BIN (0x46b890)
    std::vector<RadarColorRule> rcl_rules;        // optional <TILESET>.rcl rules (0x8e1310 / 0x8e1ad0)
    std::array<uint32_t, 800> rcl_tile_attrs{};
    std::vector<MissionCondition> conditions;
    std::vector<MissionEvent> events;
    std::vector<MapBloomSeed> bloom_seeds;
    std::vector<MapCrateSeed> crate_seeds;
    std::vector<uint32_t> map_concrete_cells;   // .MAP squares with bit 0x1000, row-major (0x8d5fb0.c:203-211)
    std::vector<MapScanEntry> map_scan;          // special-layer objects in 0x8d5fb0's scan order (row-major)
    std::vector<MapTileDataEntry> map_tiledata;  // the TILEDATA list (0x8d5fb0 local_3e9c), made after the scan

    uint16_t width = 0;
    uint16_t height = 0;
    std::vector<MapTile> tiles;
    ArchiveR16 tileset;
    std::vector<UnitEntity> units;
    std::vector<BuildingEntity> buildings;
    int next_entity_id = 1;

    MapTile& at(int x, int y) { return tiles[static_cast<size_t>(y) * width + x]; }
    const MapTile& at(int x, int y) const { return tiles[static_cast<size_t>(y) * width + x]; }
    bool in_bounds(int x, int y) const { return x >= 0 && y >= 0 && x < width && y < height; }
    // .MIS diplomacy bytes (0x44f8e0.c:135, 0x798830): 0 friendly, 1 hostile, 2 neutral
    bool is_enemy(uint8_t s1, uint8_t s2) const { return diplomacy[s1 & 7][s2 & 7] == 1; }

    static int resolve_unit_for_house(uint8_t unit_group, uint8_t house_id, const GameData& gd);
    static int resolve_building_for_house(uint8_t bldg_group, uint8_t house_id, const GameData& gd);

    bool load_mission(const std::string& data_dir, const std::string& mission_code, const GameData& gd);
    bool load_practice_ai(const std::string& data_dir);
    // 0x44ec50 SmoothSpice on the squares x0 <= x < x1, y0 <= y < y1 (clipped to the map): the displayed tile
    // +0 of every spice square from its neighbours (thin) or the 8x8 noise (thick); squares without spice keep it.
    void smooth_spice(int x0, int y0, int x1, int y1);
    void update_spice_tiles();   // the whole map (0x8d5fb0.c:606-612)
    void add_building_skirt(int tx, int ty, const BuildingTemplate& bt);
};

}  // namespace d2k
