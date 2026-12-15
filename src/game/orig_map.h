// orig_map.h — port of every original DUNE2000.DAT (Gruntmods 1.6.7) function that WRITES the CTile
// flags word, so that MapTile::oflags holds the same bits as the original 0x517df4 array.
//
// The CTile array (0x517df0, stride 0xc, row offsets 0x547df0) as written by the original:
//   +0x0  u16  displayed tile index   (writers 0x8d5c80, 0x8d5fb0.c:216, 0x456210, 0x49be60, ...) = MapTile::tile_index
//   +0x2  u16  base tile index        (0x8d5c80, 0x8d5fb0.c:202 = raw & 0xfff)                   = MapTile::orig_tile_index
//   +0x4  u32  FLAGS                  (this file)                                                 = MapTile::oflags
//   +0x8  u8   local-viewer shroud    (0x44c842 = 0x11, 0x44c480, 0x44cd10, 0x44e3b0, 0x495b90)   = MapTile::shroud (presentation)
//   +0x9  u8   ground damage          (0x44c842 = 0, 0x8d4a80.c:165, 0x44dac0, 0x456210)         = MapTile::tile_damage
//   +0xa  u16  map special value, kept only during 0x8d5fb0 (0x8d5fb0.c:200, read :232)         = MapTile::raw_special
// Only +0x4 needed a new field; the other fields already have counterparts.
//
// Every write to +0x4 found in the binary (linear sweep of all code sections for [reg*4+0x517df4] /
// [reg+0x517df4] stores and LEA 0x517df0/0x517df4 pointers, plus re/decompiled/functions/*.c) is
// listed in orig_map.cpp next to the function that ports it. Unit- and building-layer writes are
// applied by orig_sync_objects() (called at the end of GameWorld::rebuild_occupancy), which replays
// the original per-event bit operations for every change of our occupancy state.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace d2k {

struct GameWorld;
struct GameData;
struct MissionState;
struct UnitEntity;
struct BuildingTemplate;

// What orig_sync_objects() last wrote into oflags for one object (unit, air unit or building).
// Authoritative state: saved in the v7 tail and hashed in compute_sync_crc32().
struct OrigUnitTileReg {
    int32_t id = 0;
    uint8_t mode = 0;        // kRegVehicle / kRegInfantry / kRegWorm / kRegCarried / kRegAir
    uint8_t side = 0;        // side bits written with this registration
    int16_t fx = -1, fy = -1;  // blockFrom (+0x4a/+0x4b); -1 = none
    uint8_t fslot = 0;       // +0x53 infantry slot on blockFrom
    int16_t tx = -1, ty = -1;  // blockTo (+0x4c/+0x4d) while +0x08 & 0x10000000; -1 = none
    uint8_t tslot = 0;       // +0x52 infantry slot on blockTo
};
struct OrigBldgTileReg {
    int32_t id = 0;
    uint8_t type = 0;
    uint8_t side = 0;
    int16_t x = 0, y = 0;
};

namespace origmap {

// ---- CTile flag bits (meaning, first writer) ----
constexpr uint32_t kSideMask = 0x00000007u;    // owner side of the occupant (0x44dbd0.c:83, 0x45593e.c:206)
constexpr uint32_t kVehicle = 0x00000008u;     // vehicle on blockFrom/blockTo (0x45593e.c:206, 0x494260.c:245)
constexpr uint32_t kBuilding = 0x00000010u;    // building occupy mask +0x54 (0x44dbd0.c:85)
constexpr uint32_t kInfSlots = 0x000003e0u;    // infantry sub-slot 0..4 = 0x20<<slot (0x45593e.c:226, 0x494260.c:262)
constexpr uint32_t kWallTurret = 0x00000400u;  // top-left tile of a wall/turret (0x44dbd0.c:132-135)
constexpr uint32_t kConcrete = 0x00000800u;    // concrete slab (0x8d5fb0.c:206, 0x456210.c:52)
constexpr uint32_t kTimedObj = 0x00001000u;    // crate / spice bloom present (0x44e8e0.c:26, 0x8d5fb0.c:310)
constexpr uint32_t kTerrainAtr = 0xe001e000u;  // bits that come from TILEATR (0x8d5fb0.c:203)
constexpr uint32_t kBuildable = 0x00008000u;   // TILEATR "buildable", cleared by 0x44dbd0.c:39, restored by 0x8d5cc0
constexpr uint32_t kConcOwner = 0x000e0000u;   // concrete owner side <<17 (0x8d5fb0.c:206, 0x456210.c:51)
constexpr uint32_t kSpice = 0x00700000u;       // spice amount 0..7 <<20 (0x8d5fb0.c:215, 0x497b90.c:704-783)
constexpr uint32_t kAirOver = 0x00800000u;     // aircraft over tile (0x49f370 set / 0x49f330 clear)
constexpr uint32_t kWormBlock = 0x01000000u;   // sandworm blockFrom/blockTo (0x494260.c:249, :357)
constexpr uint32_t kInfSide = 0x0e000000u;     // infantry side <<25 (0x45593e.c:232, 0x494260.c:264-267)
constexpr uint32_t kRamp = 0x10000000u;        // friendly-vehicle bay/ramp (0x44dbd0.c:91,95,101)

enum : uint8_t { kRegNone = 0, kRegVehicle = 1, kRegInfantry = 2, kRegWorm = 3, kRegCarried = 4, kRegAir = 5 };

// ---------------------------------------------------------------------------------------------
// Map setup (LoadMapData 0x44c6d0 -> 0x44c842 loop, then SetupMapStuff 0x8d5fb0).
// ---------------------------------------------------------------------------------------------
// 0x44c842 (disasm 0x44c842-0x44c86d): per tile, flags = special & 0xffff, +8 = 0x11, +9 = 0.
uint32_t orig_44c842_load_word(uint16_t special);
// 0x8d5fb0.c:195-216 pass 1: flags = TILEATR[raw & 0xfff]; raw & 0x1000 -> |0x800 | (raw>>13)<<17,
// else |(raw>>13)<<20. `load_word` is the 0x44c842 value (only its low 16 bits go to +0xa).
uint32_t orig_8d5fb0_pass1(uint32_t load_word, uint16_t raw_tile, const std::array<uint32_t, 800>& tileatr);
// 0x8d5fb0.c:232-590 pass 2, the flag writes of one special value. `timed_used` counts the 30
// timed-object slots of 0x517b98 (0x44e790 returns -1 when all 0x1e are active).
void orig_8d5fb0_pass2_special(uint32_t& f, uint16_t special, int& timed_used);

// ---------------------------------------------------------------------------------------------
// Buildings.
// ---------------------------------------------------------------------------------------------
// 0x44dbd0 (called by PlaceBuilding 0x4563ef.c:181): building occupancy.
void orig_44dbd0_place_building(MissionState& m, uint8_t side, const BuildingTemplate& bt, int x, int y);
// 0x44df60 (+ Gruntmods 0x8d5cc0 / 0x8d5d00), called by 0x44dee0 when a building is removed.
void orig_44df60_remove_building(MissionState& m, const BuildingTemplate& bt, int x, int y);
// 0x456210 per-tile body (lay concrete). Returns true when the original condition let it write.
bool orig_456210_concrete_tile(uint32_t& f, uint8_t side);
// Gruntmods 0x8d5d80 (from 0x49d2e0 / 0x49d82b / 0x8d4a80 ground damage): clears 0x800 unless
// TILEATR of the base tile has it.
void orig_8d5d80_crack_concrete(uint32_t& f, uint32_t tileatr_of_base);

// ---------------------------------------------------------------------------------------------
// Units (bit operations on one tile word; the slot is the CUnit +0x52/+0x53 byte).
// ---------------------------------------------------------------------------------------------
void orig_occupy_vehicle(uint32_t& f, uint8_t side);           // 0x45593e.c:204-208, 0x494260.c:242-245
void orig_occupy_infantry(uint32_t& f, uint8_t side, uint8_t slot);  // 0x45593e.c:225-232, 0x494260.c:259-267
void orig_release_vehicle(uint32_t& f);                        // 0x44e120.c:22-31, 0x494260.c:342-353
void orig_release_infantry(uint32_t& f, uint8_t slot);         // 0x44e120.c:50-52, 0x494260.c:366-370, 0x49f8f0
void orig_occupy_worm(uint32_t& f);                            // 0x494260.c:249-252
void orig_release_worm(uint32_t& f);                           // 0x494260.c:356-362
void orig_49886b_carryall_drop(uint32_t& f, uint8_t side);     // disasm 0x49886b-0x4988af
void orig_49f370_air_set(uint32_t& f);
void orig_49f330_air_clear(uint32_t& f);

// ---------------------------------------------------------------------------------------------
// Spice and timed objects.
// ---------------------------------------------------------------------------------------------
// UpdateUnit harvest step (disasm 0x499467-0x4996c7, Gruntmods 0x8d4a60 = InfiniteSpice rule).
void orig_497b90_harvest_spice(uint32_t& f, bool infinite_spice);
// 0x49be60.c:330-367: spice blob bullet landing at (x, y).
void orig_49be60_spice_blob(MissionState& m, int x, int y);
// 0x44e4d0: tile in map (0x44e510) and has spice.
bool orig_44e4d0_has_spice(const MissionState& m, int x, int y);
void orig_44e8e0_timed_add(uint32_t& f);     // 0x44e8e0.c:26 / 0x8ea800 (disasm 0x8ea88d) / 0x8d5e80
void orig_44f110_timed_remove(uint32_t& f);  // 0x44f110.c:23 / 0x44eaf4 / 0x8d4ce0.c:65 / 0x8d5820.c:30

// Gruntmods CHANGE_TILES 0x8eb700.c:239-258 (param_5 == 0 path), flag part only.
void orig_8eb700_change_tile(uint32_t& f, uint32_t atr_old, uint32_t atr_new, bool bldg_kept, uint8_t bldg_side);

// ---------------------------------------------------------------------------------------------
// World drivers.
// ---------------------------------------------------------------------------------------------
// Replays building placement/removal and unit enter/leave/owner-change for every difference between
// the registries and our current state. Called at the end of GameWorld::rebuild_occupancy.
void orig_sync_objects(GameWorld& w, const GameData& gd);
// MoveUnit 0x494260.c:214-268 (and MoveUnitSimple 0x495560.c:84-151 when param_4 != 0): mark the
// blockTo square (u.bt_x/bt_y, infantry slot u.move_to_slot) and record it in the registry.
void orig_494260_reserve_block_to(GameWorld& w, const GameData& gd, const UnitEntity& u);
// MoveUnit 0x494260.c:336-376 (MoveUnitSimple 0x495560.c:190-215 when param_3 != 0): unmark the
// blockFrom square (slot u.sub_slot) at the halfway point; the registry's blockFrom becomes blockTo.
// Call BEFORE the caller copies blockTo into blockFrom.
void orig_494260_release_block_from(GameWorld& w, const GameData& gd, const UnitEntity& u);
// UpdateUnit state 0x1e DeployMCV (0x497b90.c:1859-1861): before PlaceBuilding the MCV's blockFrom
// only loses bit 0x8 (uVar24 & 0xfffffff7); its registration is dropped.
void orig_497b90_mcv_deploy(GameWorld& w, int32_t unit_id);
// 0x494fd0.c:164-174: an aircraft moved from square (old_x, old_y) (bytes) to its new blockFrom:
// 0x49f330 clears 0x800000 on the old one, 0x49f370 sets it on the new one.
void orig_air_moved(GameWorld& w, const UnitEntity& u, int old_x, int old_y);
// Rebuilds oflags from saved MapTile state when no saved copy exists (pre-oflags save files): terrain,
// concrete, spice and timed objects; then clears the registries so the next orig_sync_objects() adds
// every building and unit again.
void orig_rebuild_from_state(GameWorld& w);

}  // namespace origmap
}  // namespace d2k
