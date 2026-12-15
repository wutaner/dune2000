#pragma once

#include "assets/mission.h"
#include "assets/templates.h"
#include "game/orig_map.h"
#include "game/original_tables.h"
#include "platform/audio.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace d2k {
namespace ai_league {
class BuiltinAiManager;
}

struct Projectile {
    int id = 0;
    uint8_t side = 0;           // +0x1a (0x456a30)
    uint8_t weapon_id = 0;      // +0x18
    int32_t x_fp = 0;           // +0x24
    int32_t y_fp = 0;           // +0x28
    int32_t target_x_fp = 0;    // +0x1c (word, px)
    int32_t target_y_fp = 0;    // +0x1e (word, px)
    int32_t vx_fp = 0;          // +0x08
    int32_t vy_fp = 0;          // +0x0c
    int target_entity_id = 0;   // +0x16 target index / +0x19 target side
    bool target_is_building = false;
    bool target_is_air = false;
    bool sonic_wave = false;    // flags & 0x800: traveling Sonic Tank shockwave (0x49be60:103-110)
    uint8_t dir = 0;            // +0x45 / +0x46 (direction frame)
    int ticks_left = 60;        // +0x00 steps left
    std::vector<int> hit_ids;   // legacy v3 save field (kept empty for Sonic wave per D2-14)
    bool alive = true;
    // Domain D2 exact 0x456a30 / 0x49be60 3D ballistic & sprite state:
    int32_t z_fp = 0x60000;     // +0x2c: Q16.16 elevation (default 6.0px; >0x60000 = AA impact)
    int32_t vz_fp = 0;          // +0x34: Q16.16 vertical velocity (+0x2000 downward gravity/tick)
    uint32_t flags = 0;         // +0x04: runtime wt.flags | 0x02(shadow) | 0x400(bouncing debris)
    uint16_t delay_ticks = 0;   // +0x20: pre-flight tick countdown (DHBOMB 0..7, DEBRIS 8..23)
    int16_t total_steps = 0;    // initial steps count for Sonic outer-half check (steps*2 < total_steps)
    uint8_t frame = 0;          // +0x44: tumbling frame (0x80) or directional sprite index
    int shooter_entity_id = 0;  // +0x14 firer index (0x456a30.c:31); was noted as +0x0a: firing unit entity ID for exact 0x8fc8c0:114 last_attacker_id
    uint8_t ev_tag = 0;         // roadmap 9b: CBullet +0x60, set by event 25 (0x8ea3d0.c:41)
};

struct InfantryCorpse {
    uint8_t type = 0;
    uint8_t side = 0;
    uint8_t death_anim = 0;     // 0..5 warhead.infdeath -> DATA.R16 frames 22..33 (0x494050)
    int32_t x_fp = 0;
    int32_t y_fp = 0;
    int ticks_left = 36;
    bool grenadier_blast = false;
    bool alive = true;
};

struct Explosion {
    uint8_t type = 0;
    uint8_t side = 0;
    int32_t x_fp = 0;
    int32_t y_fp = 0;
    int16_t z_px = 0;           // 0x49dd80.c:75: rising smoke vertical lift (+2 px / visual tick when flags & 1)
    uint8_t age_ticks = 0;      // 0x49dd80.c:50-59: initial 8-tick flicker_bitmask counter
    int frame = 0;
    int frame_delay = 0;
    int max_frames = 1;
    bool alive = true;
    uint32_t flags = 0;         // 0x456df0:41: per-instance gd.explosion_default_flags[exp_type] | runtime_flags
    uint8_t ev_tag = 0;         // roadmap 9b: CExplosion +0x3a, set by event 26 (0x8ea5f0.c:40)
    int32_t vx_fp = 0;          // +0x30 / +0x34: kept only with flags 0x1000 (0x456df0.c:43-46), added to the
    int32_t vy_fp = 0;          //   position once by the first update and cleared (0x49dd80.c:35-46)
};

struct SellingBuildingVisual {
    uint8_t side = 0;
    uint8_t type = 0;
    int tile_x = 0;
    int tile_y = 0;
    int32_t x_fp = 0;
    int32_t y_fp = 0;
    int frame = 0;
    int frame_delay = 0;
};

struct DyingVehicleVisual {
    int entity_id = 0;
    uint8_t side = 0;
    uint8_t type = 0;
    uint8_t facing = 0;
    uint8_t turret_facing = 0;
    int tile_x = 0;
    int tile_y = 0;
    int32_t x_fp = 0;
    int32_t y_fp = 0;
    int ticks_left = 10;  // 0x45593e:58 + 0x497b90:1028-1105 10-tick dying vehicle hull under EX_WHITEN1 + EX_BANG
};


struct CrateItem {
    int tile_x = 0;
    int tile_y = 0;
    uint8_t kind = 0;  // 0=Cash, 1=FreeUnit/Squad, 2=RevealMap, 3=Stealth/Powerup, 4=ExplosiveTrap, 5=HideMap, 6=TriggerEvent
    bool alive = true;
    int32_t hp = 50;
    int32_t timer = 5000;   // 0x44e7c0: 5000-tick (0x1388) lifetime before despawn & respawn
    uint8_t ext_data = 0;   // Gruntmods crates-func.c (0x8d4ce0) custom mission crate byte
    uint8_t image = 0;      // Crate sprite index (0..3)
    // Roadmap 9b: the two bytes of the 12-byte timed-object slot 0x517b98 with no field above (+5 set by
    // event 27 0x8ea800 from the allegiance byte, +7 never written by the events; read by 0x8f4d70).
    uint8_t b5 = 0;
    uint8_t b7 = 0;
};

struct SpiceBloom {
    int tile_x = 0;
    int tile_y = 0;
    int timer = 2000;
    uint8_t respawns = 255;  // 0=one-shot, 1..254=finite, 255=infinite (0xFF)
    bool matured = false;    // true when stage >= 8 (visible mound)
    uint8_t stage = 7;       // 0x44ea70: 7=dormant seed, 8=small(spr 5), 9=medium(spr 6), 10=mature(spr 7)
    bool alive = true;
    uint8_t ext_data = 0;    // Gruntmods 0x8d4ce0 / 0x8eaa40 custom bloom parameters
};


struct HudMessage {
    std::string text;
    uint32_t expire_tick = 0;   // 0x8d7dc0:65 / 0x8d84b0:38 (tick + 400)
};


// 1-pixel disturbed-sand wake & explosion debris particle (FUN_0045d730 / FUN_0045d440 / FUN_0045d550, Q16.16 deterministic)
struct WormTrailParticle {
    int32_t x_fp = 0;
    int32_t y_fp = 0;
    int32_t vx_fp = 0;
    int32_t vy_fp = 0;
    uint16_t color_555 = 0;
    uint8_t ticks_left = 0;
    int32_t z_fp = 0;
    int32_t vz_fp = 0;
    bool ballistic = false;
};

// One CSide production record, laid out as the original (orig_production.h): the building slot
// +0x2651c..+0x2652c and the 10 unit slots +0x26530 + k * 0x14 (DoIconBuild 0x4467e0).
struct ProductionQueue {
    int building_type = -1;     // +0x00 s16 template index, -1 (0xffff) = empty
    int progress = 0;           // +0x02 u16 0..0x5a00; 0x5a00 = done (building ready / special charged)
    int prev_progress = 0;      // +0x04 u16 progress before the last step (0x4467e0.c:68 / :110)
    uint32_t paid_f32 = 0;      // +0x08 float bits: x87 running cost (0x4467e0.c:67 / :108)
    int cost_paid = 0;          // +0x0c i32 Solaris paid so far (0x4467e0.c:66 / :109)
    bool paused = false;        // +0x10 on hold (building slot +0x2652c)
    bool ai_dispatched = false; // +0x11 (0x422270:142,164); not reset by Pick 0x455510.c:63-69
    bool done() const { return static_cast<uint16_t>(progress) == 0x5a00u; }
};

// Unused since roadmap 8b (save layout only): the pre-port AI's groups. The original's 32 groups live in the CAI
// record (GameWorld::cai, origai::off::kGroups) and unit +0x28 (UnitEntity::group28).
struct AiGroup {
    uint8_t task = 0;           // 0=Free, 1=Reserve, 2=Defend, 3/5=AttackBldg, 11=ProtectHarv, 14=Berserk, 16=EngCapture, 18=Saboteur
    uint8_t substate = 0;       // 0=ApproachWaypoint, 1=MusterWait, 2=Attacking
    int target_id = 0;
    uint8_t target_side = 0xFF;
    int16_t waypoint_tx = -1;
    int16_t waypoint_ty = -1;
    int32_t init_strength = 0;
    int32_t cur_strength = 0;
    int16_t init_units = 0;
    uint8_t morale_pct = 80;
    int16_t regather_timer = 0;
};

// CSide +0x2660c + k * 0x14: carryall pickup queue entry (0x46cd00, 0x46d180, 0x46ce00).
struct CarryallQueueEntry {
    uint8_t from_x = 0;              // +0x00 pickup square (the unit's blockFrom)
    uint8_t from_y = 0;              // +0x01
    uint8_t to_x = 0;                // +0x02 drop square (the unit's +0x48)
    uint8_t to_y = 0;                // +0x03
    uint8_t prio = 0;                // +0x04 (0x46cd00 param 4, always 100)
    uint8_t status = 0;              // +0x05: 0 free, 1 waiting, 2 carryall assigned, 3 over, 4 picked up
    uint16_t unit_index = 0xFFFFu;   // +0x06 the unit's object index (+0x8c)
    uint16_t carryall_index = 0xFFFFu; // +0x08 the carryall's object index
    uint32_t wait = 0;               // +0x0c counter of 0x46d180 calls (gives up above 0x4f)
    uint32_t state = 0;              // +0x10 the unit's state when it asked (given back afterwards)
};

// CSide +0x262ec + k * 0x38: delivery record (0x8e8d70 / 0x454120 / 0x4563ef / 0x457140, used by 0x46def0
// and 0x8dc590).
struct DeliveryRecord {
    uint8_t x = 0;                   // +0x00 drop square (mode 1)
    uint8_t y = 0;                   // +0x01
    uint8_t launched = 0;            // +0x02 carrier made
    uint8_t active = 0;              // +0x03
    uint32_t due = 0;                // +0x04 tick
    std::array<uint8_t, 40> units{}; // +0x08 unit types, 0xfe delivered, 0xff end
    uint8_t mode = 0;                // +0x35 1 = carryall, 2 = frigate
    uint8_t deploy = 0;              // +0x36 AI deploy byte (4 = no REINFORCE speech)
    uint8_t tag = 0;                 // +0x37 copied to the unit's +0x0e
};

// The original per-side CAI object (DAT_004f4118 + side * 0x1db8, roadmap 8a): the .MIS / _PRAC.MIS CAI_
// block (0x44f8e0 reads all 8 records raw, 0xedc0 bytes) is also the AI's runtime state. It is kept as the
// same byte image, so every field is addressed by its original offset (named in src/game/orig_ai.h,
// namespace origai::off). Floats stay IEEE bit patterns; the AI code does their x87 arithmetic in
// integers (orig_ai.cpp, soft PC53). Saved (v8 tail "CAI8") and hashed by compute_sync_crc32 except the
// selection slot +0x1d40 (0x41cc20 stores the local client's enemy selection there).
struct OrigAI {
    static constexpr size_t kSize = 0x1db8;
    std::array<uint8_t, kSize> m{};
    uint8_t u8(size_t o) const { return m[o]; }
    void set_u8(size_t o, uint8_t v) { m[o] = v; }
    uint16_t u16(size_t o) const { uint16_t v; std::memcpy(&v, &m[o], 2); return v; }
    void set_u16(size_t o, uint16_t v) { std::memcpy(&m[o], &v, 2); }
    uint32_t u32(size_t o) const { uint32_t v; std::memcpy(&v, &m[o], 4); return v; }
    int32_t i32(size_t o) const { return static_cast<int32_t>(u32(o)); }
    void set_u32(size_t o, uint32_t v) { std::memcpy(&m[o], &v, 4); }
};

struct SideEconomy {
    int32_t cash = 2500;            // +0x2425c real_cash (uncapped starting/crate/sell Solaris)
    int32_t cash_drip = 0;          // +0x24260 pending cash delta
    int32_t spice = 0;              // +0x24254 real_spice (Silo/Refinery capped harvested spice)
    int32_t spice_drip = 0;         // +0x24264 pending spice delta
    int32_t storage = 0;            // +0x24258 storage cap, recomputed only by 0x44abe0 (0 until the first ModelTick)
    int32_t total_harvested = 0;    // +0x2477c cumulative spice harvested
    int32_t power_generated = 0;
    int32_t power_consumed = 0;
    ProductionQueue bldg_queue;                     // +0x2651c .. +0x2652c (+0x2652c paused, +0x2652d below)
    // The 10 general unit slots CSide +0x26530 + k * 0x14: Pick 0x455510 puts a type into the first free
    // one (whatever the factory), DoIconBuild 0x4467e0 steps all of them; specials (behaviour 9/4/12/10)
    // enter through 0x4466e0 and are spent by order 0x30.
    std::array<ProductionQueue, 10> unit_queues{};   // +0x26530 .. +0x265f4 (10 x 0x14 bytes)
    std::array<uint8_t, 24> group_upgrade_level{};  // +0x25ff0 per-building_group upgrade tier (0..3)
    std::array<bool, 100> unlocked_buildings{};     // +0x24718 persistent building unlock table
    std::array<uint8_t, 4> base_rect_262e8{};   // +0x262e8 y0, +0x262e9 y1, +0x262ea x0, +0x262eb x1 (0x46be50 / 0x46bff0)
    std::array<int16_t, 60> bldg_list{};            // +0x260bc building icon list (0x46c680), -1 free
    int32_t bldg_list_n = 0;                         // +0x260b4
    std::array<int16_t, 60> unit_list{};            // +0x261b4 unit icon list (0x46c6d0), -1 free
    int32_t unit_list_n = 0;                         // +0x261ac
    int upgrading_group = -1;                       // +0x265f8 per-building_group active upgrade
    int32_t starport_basket_cost = 0;               // +0x24540 pending/inbound Starport order value
    // Per-side CHOAM Starport state (+0x24268..+0x262a8)
    std::array<int, 8> starport_icons{-1, -1, -1, -1, -1, -1, -1, -1};
    std::array<int32_t, 60> starport_prices{};
    std::array<int32_t, 60> starport_stock{};      // +0x24358 + t * 4: a dword per type (0x456fd0, 0x8e3420.c:177-179)
    std::array<uint8_t, 60> starport_basket{};
    int starport_price_timer = 0;                   // +0x24538 (0 at match start -> rolls on first (tick&7)==side!)
    int starport_stock_timer = 0;                   // +0x2453c
    int upgrade_bldg_id = 0;                        // [bridge, presentation] building shown as upgrading
    int upgrade_progress = 0;                       // +0x265fa u16
    int upgrade_cost_paid = 0;                      // +0x26604
    bool upgrade_paused = false;                    // +0x26608 hold flag
    int upgrade_prev_progress = 0;                  // +0x265fc (0x446b6c disasm 0x446caf)
    uint32_t upgrade_paid_f32 = 0;                  // +0x26600 float bits (disasm 0x446cbe)
    int ai_attack_timer = 900;                      // unused since roadmap 8b (the original timer is CAI +0xf18)
    int ai_build_timer = 180;
    int ai_build_rate = 180;
    int ai_starport_buy_pct = 75;                   // +0x0f68 (60..89%, 0x41b250:36)
    int ai_target_side = -1;                        // +0x0014 cached RecalculateSideToAttack target
    int ai_recalc_side_cd = 0;                      // +0x0018 (25 checks)
    int ai_target_bldg_x = -1;
    int ai_target_bldg_y = -1;
    int ai_pending_bldg_type = -1;
    int ai_ready_blocked_checks = 0; // 0x41ebc0: wait up to 50 checks for friendly units to clear Ready site
    uint8_t ai_concrete_mask = 0;   // 0x41ebc0:62-86 4-quadrant 2x2 concrete mask (0x01 TL, 0x02 TR, 0x04 BL, 0x08 BR)
    int ai_superweapon_charge = 0;
    int ai_airstrike_charge = 0;
    bool berserk = false;
    bool low_money_latched = false; // 0x4467e0:224-237 one-shot LOWMONEY latch (unlatches at >= 100)
    std::array<AiGroup, 32> ai_groups{};           // unused since roadmap 8b (save layout)
    std::array<CarryallQueueEntry, 32> carryall_queue{};  // +0x2660c .. +0x26888 (32 x 20 bytes)
    uint8_t carryall_slots = 0;                     // +0x2688c queue length (one slot per carryall made, <= 32)
    uint8_t carryall_live = 0;                      // +0x2688d carryalls in the list
    uint8_t carryalls_free = 0;                     // +0x245c0 carryalls that take jobs (not delivery carriers)
    std::array<DeliveryRecord, 10> deliveries{};    // +0x262ec .. +0x2649c (10 x 0x38 bytes)
    uint8_t frigate_inbound = 0;                    // +0x262a5 starport delivery under way
    uint8_t starport_purchase_lock = 0;             // +0x262a4 set by the purchase packer 0x45a2b0, cleared by
                                                    //          ProcessOrder 0x2b (0x457140.c:24); saved (CAI8)
    uint8_t bldg_place_pending = 0;                 // +0x2652d a PlaceBuilding node is on its way (set by the AI
                                                    //          0x41ef30, cleared 0x455fc0/0x4560f0/0x457810.c:539)
    // +0x26098..+0x260ac primary building of behaviour 2, 7, 8, 9, 10, 11, 12, 13, 0x13, 0x11, 0x12
    // (origbldg::primary_slot_for_behaviour). [bridge] building id instead of the object index; 0 = 0xffff.
    std::array<int32_t, 11> primary_bldg_id{};   // +0x26098 .. +0x260ac primary building per slot (0x44b1f0, 0x46d9a0)

    int32_t total_credits() const { return cash + spice; }
    int32_t available_funds() const { return cash + cash_drip + spice + spice_drip; }
};

enum class MissionOutcome : uint8_t {
    Playing = 0,
    Victory,
    Defeat,
};

enum class SidebarMode : uint8_t {
    Main = 0,
    Starport = 2,
    Upgrade = 3,
};

struct MoveClickPuff {
    int x_px = 0;
    int y_px = 0;
    int frame = 999;
    int sub_tick = 0;
};

// [modern, user decision 2026-12-03] up to 8 sides in skirmish / MP. The original's map set-up takes 8
// (0x469e9e / 0x8d5fb0 "totalPlayers" <= 8, every MP map has 8 start flags); the 6 came only from the
// replaced network host code 0x48e820 ("Human+AIplayers greater than 6"). Lobby colour swatches: the six
// of Skirmish.uil (NetColour0,1,2,3,5,6), then NetColour4 / NetColour7 (colours.uib) for seats 7 and 8.
inline constexpr int kMaxMatchSides = 8;
inline constexpr int kNetSwatchCount = 8;
inline constexpr uint8_t kNetSwatchToCol[kNetSwatchCount] = {0, 1, 2, 3, 5, 6, 4, 7};

struct SkirmishConfig {
    std::string map_code = "2PLAY1";
    uint8_t player_house = 0;   // 0=Atreides, 1=Harkonnen, 2=Ordos
    uint8_t player_colour = 0;  // 0..5 Skirmish.uil NetColour swatch index -> kNetSwatchToCol
    int start_cash = 5000;
    int unit_count = 2;         // 0..10 starting units alongside MCV (exact 0x8d5fb0 Setup.cpp)
    int tech_level = 7;         // 1..7
    int num_ai = 1;             // 1..7 AI opponents
    int llm_ai_count = 0;       // [modern] 0..num_ai: sides 1..llm_ai_count handed to local AI bridge
    int worms_level = 1;        // 0=Off, 1=Normal, 2=High
    int difficulty = 1;         // 0=Easy, 1=Normal, 2=Hard
    bool crates_enabled = true;
    bool use_modern_ai = false; // [modern AI] false = Classic 1998 cai (default), true = Builtin 5-personality Master AI
    uint32_t random_seed = 0;   // 0 = deterministic test seed; non-zero = live randomized spawns (0x8d5fb0:779)
};

struct SideSlotConfig {
    bool active = false;
    bool is_human = false;
    bool is_spectator = false;
    uint8_t house = 0;            // 0=Atreides, 1=Harkonnen, 2=Ordos, 0xFF=Random
    uint8_t colour = 0;           // 0..7 COLOURS.BIN index
    uint8_t handicap = 1;         // 0=75% cost/125% spd, 1=100%, 2=125% cost/75% spd (0x4429b0 / 0x8d76d0)
    int8_t fixed_spawn_idx = -1;  // -1=random/farthest-point, 0..7=explicit [SpawnLocations]
    std::string name;
};

struct MultiplayerMatchConfig {
    std::string map_code = "2PLAY1";
    uint8_t local_viewer_side = 0;
    uint32_t random_seed = 12345u;
    int start_cash = 7000;
    int unit_count = 2;
    int tech_level = 7;
    int worms_level = 1;
    bool crates_enabled = true;
    bool use_modern_ai = false;   // [modern MP] false = Classic 1998 CAI (default), true = Builtin Master AI
    int ai_difficulty = 1;        // [modern MP] 0=Easy, 1=Normal, 2=Hard
    bool has_forced_alliances = false;
    std::array<std::array<uint8_t, 8>, 8> alliances{};
    std::array<SideSlotConfig, 8> slots{};
};

// 34 ProcessOrder (0x457810 + 0x8d3560) gameplay opcodes 0x13..0x34
enum class OrderType : uint8_t {
    None               = 0x00,
    UnitMove           = 0x13,
    UnitAttackUnit     = 0x14,
    UnitAttackBuilding = 0x15,
    UnitAttackTile     = 0x16,
    HarvesterReturn    = 0x17,
    UnitGuard          = 0x18,
    UnitScatter        = 0x19,
    UnitRetreat        = 0x1A,
    ToggleAlliance     = 0x1B,
    UnitStop           = 0x1C,
    BuildingStop       = 0x1D,
    BuildingAttackUnit = 0x1E,
    BuildingAttackBldg = 0x1F,
    SetPrimaryBuilding = 0x20,
    UnitRepair         = 0x21,
    ToggleBldgRepair   = 0x22,
    SellBuilding       = 0x23,
    BuildBldgPick      = 0x24,
    BuildBldgCancel    = 0x25,
    PlaceBuilding      = 0x26,
    BuildUnitPick      = 0x27,
    BuildUnitCancel    = 0x28,
    StarportPick       = 0x29,
    StarportUnpick     = 0x2A,
    StarportPurchase   = 0x2B,
    StarportCancel     = 0x2C,
    UpgradePick        = 0x2D,
    UpgradeCancel      = 0x2E,
    UnitDeploy         = 0x2F,
    SpecialWeapon      = 0x30,
    Surrender          = 0x31,
    LetAITakeOver      = 0x32,
    WOLProposeDraw     = 0x33,
    WOLAcceptDraw      = 0x34,
};

struct SimOrder {
    uint32_t exec_tick = 0;
    uint32_t order_seq = 0;
    uint32_t param_u32 = 0;   // tile_x in PlaceBuilding (0x26), propose_flag in WOLProposeDraw (0x33), force_move in UnitMove (0x13)
    uint16_t unit_count = 0;  // 0..64
    uint16_t param_u16 = 0;   // tile_y in PlaceBuilding (0x26)
    uint16_t target_x = 0;
    uint16_t target_y = 0;
    uint16_t target_idx = 0xFFFF;
    uint8_t target_side = 0;
    OrderType order_type = OrderType::None;
    uint8_t side = 0;
    std::array<uint16_t, 64> entity_ids{};
};

using NetOrder = SimOrder;

// State of the original event system (src/game/orig_events.cpp). Saved (EVT9 segment) and hashed in
// compute_sync_crc32(), except the tables that 0x8d5fb0 derives from the event records at load.
struct OrigEventState {
    std::array<std::array<uint8_t, 28>, 256> cond{};       // DAT_009b6120 condition records (run-time copy)
    std::vector<std::array<uint8_t, 72>> ev;               // DAT_009a3fc0 event records (0x400 slots)
    uint32_t ncond = 0;                                    // _DAT_006b8260
    uint32_t nev = 0;                                      // _DAT_006b63cc
    std::array<uint8_t, 256> cond_result{};                // DAT_009b5fc0
    std::array<int32_t, 256> var_prev{};                   // DAT_009b9d24 (+4 of the 12-byte variable)
    std::array<int32_t, 256> var_tick{};                   // DAT_009b9d28 (+8); the value (+0) is mission.mission_vars
    int32_t exit_flag = 0;                                 // DAT_009a3fa8
    int32_t break_flag = 0;                                // DAT_009a3fac
    int32_t continue_flag = 0;                             // DAT_009a3fa0
    std::array<uint8_t, 8> has_bldg{};                     // DAT_006b87c0 (0x455290 mode 0)
    std::array<uint8_t, 8> has_unit{};                     // DAT_006b8268 (0x455290 mode 1)
    std::array<uint8_t, 8> unit_mask{};                    // DAT_006b8258 (0x455290 mode 1)
    uint8_t game_over = 0;                                 // DAT_006b63c8
    uint8_t non_ai_alive = 0;                              // DAT_006b7050
    uint64_t stat_executed = 0;                            // diagnostics only (self-tests): actions run; not saved / hashed
    // Derived by 0x8d5fb0 from the event records (rebuilt after a load, not saved):
    std::array<int32_t, 1024> next{};                      // DAT_009b7d20 [i * 2]
    std::array<int32_t, 1024> else_link{};                 // DAT_009b7d24 [i * 2]
    std::array<int32_t, 18> hooks{};                       // DAT_009b60c0
};

// Roadmap 9b: per-type CSide counters read by the conditions 31..33 / 35 / 36 (0x8e8a50 .. 0x8e8c70).
// Written next to the totals they belong to (side_units_built, ...). Saved ("EV9B") and hashed.
struct OrigSideTypeStats {
    std::array<std::array<int32_t, 60>, 8> units_built{};    // +0x24788[type]  (0x45593e.c:40-41)
    std::array<std::array<int32_t, 100>, 8> bldgs_built{};   // +0x24878[type]  (0x4563ef.c:52)
    std::array<std::array<int32_t, 160>, 8> units_lost{};    // +0x24a10[type]  (0x49f8f0.c:26-27)
    std::array<std::array<int32_t, 480>, 8> units_killed{};  // +0x24c98[type * 8 + victim side] (0x8fc8c0.c:152)
    std::array<std::array<int32_t, 800>, 8> bldgs_killed{};  // +0x25418[type * 8 + victim side] (0x497e1a.c:1250)
};

struct GameWorld {
    static constexpr int kBuildMaxProgress = 23040;  // 0x5A00 exact original Dune 2000 value
    static constexpr int kHarvesterCapacity = 700;

    MissionState mission;
    std::array<SideEconomy, 8> economy{};
    std::vector<Projectile> projectiles;
    std::vector<InfantryCorpse> corpses;
    std::vector<Explosion> explosions;
    std::vector<CrateItem> crates;
    std::vector<SpiceBloom> spice_blooms;
    // MapTile::oflags maintenance (src/game/orig_map.cpp): what the ported original writers last put
    // into oflags for each object, sorted by id. Saved (v7 tail) and hashed with oflags.
    std::vector<OrigUnitTileReg> orig_unit_regs;
    std::vector<OrigBldgTileReg> orig_bldg_regs;
    // Per-side object pool index allocator (CUnit +0x8c), see orig_move.cpp orig_46bd40_alloc_index.
    // The original pool (0x46b990.c:63-73) chains slots 0..999 and pops from the tail (0x46bd40), so
    // fresh indices come out 999, 998, ...; freed slots are pushed back on the tail (0x46bdb0.c:36-55)
    // and are the next ones handed out. obj_fresh_top = next never-used index (-1 = exhausted),
    // obj_freed = freed indices, back() = tail. Saved (v7 tail part 3) and hashed.
    std::array<int16_t, 8> obj_fresh_top{{999, 999, 999, 999, 999, 999, 999, 999}};
    std::array<std::vector<uint16_t>, 8> obj_freed{};
    std::vector<WormTrailParticle> worm_particles;

    // Palace Superweapon, Ornithopter Airstrike & match config state (exact 0x5A00 = 23040 max progress, 0x446b6c:205)
    int superweapon_charge = 0;
    static constexpr int kSuperweaponMax = 23040;
    bool superweapon_targeting = false;
    uint8_t superweapon_target_unit = 24;
    int airstrike_charge = 0;
    static constexpr int kAirstrikeMax = 23040;
    bool airstrike_targeting = false;
    // [presentation, not saved] 0x46bff0.c:238-262 DEATHPREPPING: the Death Hand was in the local list
    bool viewer_death_hand_listed = false;
    bool pending_eva_prep = false;
    bool is_skirmish = false;
    bool is_multiplayer = false;
    std::array<bool, 8> side_active{};
    std::array<bool, 8> side_is_human{};
    std::array<bool, 8> side_is_spectator{};
    std::array<uint8_t, 8> side_handicap{1, 1, 1, 1, 1, 1, 1, 1};
    std::array<bool, 8> side_defeated{};
    // CSide +0x24250 "side present": 1 for every side from 0x46b990, cleared only by 0x46e6b0 (surrender, a
    // dropped player, event 0x8e3420 case 3). Not the same as side_defeated (our multiplayer elimination).
    std::array<uint8_t, 8> side_present{1, 1, 1, 1, 1, 1, 1, 1};
    std::array<uint8_t, 8> side_finish_rank{};
    std::array<bool, 8> draw_proposed{};
    std::array<std::string, 8> side_names{};
    uint8_t next_elimination_rank = 0;
    // DAT_00797b70[side] (0xff until 0x44c4f0 gives the side the next DAT_00797e38 value) and DAT_00797e38;
    // both reset at the game start (0x4470a0 -> 0x4481b0). Roadmap 9c.
    std::array<uint8_t, 8> elim_rank{0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
    uint8_t elim_counter = 0;
    void orig_44c4f0_rank(uint8_t side) {
        if (elim_rank[side & 7u] == 0xff) elim_rank[side & 7u] = elim_counter++;
    }
    bool match_ended_draw = false;
    bool ai_takeover_occurred = false;
    std::vector<SimOrder> pending_orders;   // order queue (0x6b9204 lists), saved (v7 tail part 5)
    uint32_t sp_order_seq = 0;              // single-player node +0x0c counter (0x45bf00 DAT_006b9210)
    // The 8 CAI records (0x4f4118 + side * 0x1db8), see OrigAI. Saved (CAI8) and hashed.
    std::array<OrigAI, 8> cai{};
    // Optional Modern Skirmish AI manager (5 sealed master personalities + outer difficulty controller).
    // Strictly null in campaign missions and Classic skirmish mode. Saved in optional "MBAI" tail.
    std::unique_ptr<ai_league::BuiltinAiManager> builtin_ai;
    // The original event system's records and run-time state (orig_events.cpp).
    OrigEventState evs;
    OrigSideTypeStats type_stats;
    // Client hook (not simulation state): when set (multiplayer), submit_order hands the node to the
    // lockstep session instead of the local single-player queue.
    std::function<void(const SimOrder&)> order_sink;
    bool crates_enabled = true;
    int crate_spawn_timer = 900;
    int difficulty = 1;    // 0=Easy, 1=Normal, 2=Hard
    int worms_level = 1;   // 0=Off, 1=Normal, 2=High
    bool cached_return_to_spice = false;
    int32_t cached_player_storage_cap = 0;

    // Active viewport listener state for FUN_0046f540 spatial off-screen SFX attenuation
    int listener_cam_x = 0;
    int listener_cam_y = 0;
    int listener_view_w = 640;
    int listener_view_h = 380;
    bool listener_valid = false;
    // 0x46f540: positional effect at a world pixel (base 50 on screen, max(5, 35 - 35 d / mapW) off screen)
    void play_sfx_at(AudioEngine* audio, const std::string& wav, int world_x_px, int world_y_px) const;

    // Player UI/interaction state (dynamic player_side: 0=A, 1=H, 2=O, 0=Skirmish)
    uint8_t player_side() const { return mission.player_side & 7u; }
    bool is_allied(uint8_t s1, uint8_t s2) const {
        return (s1 & 7u) == (s2 & 7u) || mission.diplomacy[s1 & 7u][s2 & 7u] == 0;
    }
    bool is_hostile_to(uint8_t s1, uint8_t s2) const {
        if ((s1 & 7u) == 7u || (s2 & 7u) == 7u) return (s1 & 7u) != (s2 & 7u);
        return mission.is_enemy(s1, s2);
    }
    SideEconomy& player_eco() { return economy[player_side()]; }
    const SideEconomy& player_eco() const { return economy[player_side()]; }
    // The player's unit slot holding `unit_type` (CSide +0x26530 slots are general), else an empty record.
    const ProductionQueue& active_unit_queue(int unit_type, const GameData& gd) const;
    int special_unit_charge(uint8_t side, int unit_type) const;

    std::vector<int> buildable_buildings;
    std::vector<int> buildable_units;
    std::vector<int> starport_units;
    std::vector<int> upgradeable_buildings;
    SidebarMode sidebar_mode = SidebarMode::Main;
    bool starport_tab = false;
    bool starport_purchase_queued = false;  // +0x262a4 local MP anti-duplicate lock until StarportPurchase executes (0x45a2b0:25)
    bool upgrade_paused = false;
    bool radar_toggled_crest = false;
    uint8_t radar_view_mode = 0;  // 0=Radar/Crest, 1=FUN_00425c60 Score & Force Summary, 2=FUN_00425c60 Detailed Stats
    mutable uint8_t radar_crest_fade = 64; // 0x425fa0 + 0x4259f0: 1..64 offline House crest cross-fade
    mutable int power_bar_lit_px = -1;     // 0x425860:36-45: ±2px/frame smooth power bar height slew
    int bldg_scroll = 0;
    int unit_scroll = 0;
    bool placing_building = false;
    bool sell_mode = false;
    bool repair_mode = false;
    bool shroud_enabled = true;
    int last_event_x = -1;
    int last_event_y = -1;
    // [presentation, not saved, not hashed] 0x8eb030 script camera move (event action 31, 0x8e3420.c:139):
    // the raw parameters, applied by the client (it knows the viewport size), and DAT_009a0110 = the tick of
    // that move; while scroll_lock_tick >= tick the client does not scroll (0x8dc980.c:363-406, 500, 1549, 1579).
    bool cam_jump_pending = false;
    int cam_jump_p[4] = {0, 0, 0, 0};
    uint32_t scroll_lock_tick = 0;
    std::array<MoveClickPuff, 10> move_puffs{};  // DAT_00516490[10] EX_PUFF move-click sand puffs
    std::vector<SellingBuildingVisual> selling_visuals; // unused since roadmap 6d (kept for the save layout): a sold building animates itself
    std::vector<DyingVehicleVisual> dying_vehicles;     // 0x497b90.c:1028-1105 10-tick dying vehicle hulls under EX_WHITEN1+EX_BANG
    int attack_flash_id = 0;
    int attack_flash_ticks = 0;
    int primary_flash_id = 0;
    int primary_flash_ticks = 0;
    int32_t shroud_counter = 0;   // DAT_0054804c: 0x44cff0 reveals the units whose +0x8c & 7 equals it
    int screen_shake_ticks = 0;   // DAT_005178d8 (0x446690.c / 0x49ca10.c:58-60)
    int screen_shake_y = 0;       // DAT_005178d4 (-2..+2 px vertical viewport shake)
    uint32_t event_tick_roll = 0; // DAT_009a3fa4: campaign per-tick sim_rand() drawn by 0x8e6290 (recomputed each tick)
    int prev_viewer_power_pct = -1;
    bool viewer_radar_latched = false;
    std::array<int, 8> side_casualties{};
    std::array<int, 8> side_buildings_lost{};
    std::array<int, 8> side_buildings_built{};
    std::array<int, 8> side_units_built{};
    std::array<int, 8> side_units_total{};
    std::array<int, 8> side_enemy_units_killed{};
    std::array<int, 8> side_enemy_bldgs_killed{};

    // Mission status & HUD message queue (0x4255e0 + Gruntmods 0x8d7dc0 / 0x8d84b0: below top bar at (8, view_y0+4+i*20))
    MissionOutcome outcome = MissionOutcome::Playing;
    int outcome_ticks = 0;
    int spice_goal = 0;  // e.g. 2500 for Mission 1
    std::vector<HudMessage> hud_messages;
    // [presentation] 0x446b6c.c:98-108 NEWOPTIONS: the local side's icon list counts seen last (SIZE_MAX = take
    // the current ones without a voice, as mission start / load do)
    size_t icon_prev_bldgs = SIZE_MAX;
    size_t icon_prev_units = SIZE_MAX;
    uint32_t tick = 0;
    uint32_t sim_seed = 1;  // Authoritative 0x4b1810 LCG seed (serialized & lockstep-synced)

    // Port of Westwood Random() (0x4b1810 / 0x448460): 15-bit MSVC LCG
    uint16_t sim_rand() {
        sim_seed = sim_seed * 0x343FDu + 0x269EC3u;
        return static_cast<uint16_t>((sim_seed >> 16) & 0x7FFFu);
    }
    uint16_t sim_rng() { return sim_rand(); }

    int32_t get_unit_speed_fp(const UnitEntity& u, const GameData& gd) const;
    bool is_side_alive(uint8_t side, const GameData& gd) const;
    // Returns true when a crate on the checked square was consumed. at_tx/at_ty override the square
    // (MoveUnit 0x494260.c:82 -> 0x8d5780 checks blockTo before stepping onto it).
    // 0x8d4ce0 for one crate slot: `side` picks it up; unit_idx -1 = no unit (event 0x47).
    bool pickup_crate(size_t crate_idx, uint8_t side, int unit_idx, const GameData& gd, AudioEngine* audio,
                      bool from_air_drop = false, int prev_tx = -1, int prev_ty = -1);
    bool check_crate_pickup_for_unit(size_t unit_idx, const GameData& gd, AudioEngine* audio, bool from_air_drop = false,
                                     int at_tx = -1, int at_ty = -1);
    const BuildingEntity* find_primary_building_of_behavior(uint8_t side, uint8_t beh, const GameData& gd) const;
    void execute_mission_event(size_t ev_idx, const GameData& gd, AudioEngine* audio);

    // Lifecycle
    // seed: the RNG state DAT_004ed870 for this game. The original seeds it once at start-up from GetTickCount
    // (0x8fc360) or spawn.ini's Seed (0x8d2fe0); the app passes such a value, the self-tests keep 1.
    bool load_mission(const std::string& data_dir, const std::string& code, const GameData& gd, AudioEngine* audio = nullptr,
                      uint32_t seed = 1u);
    // 0x456210 concrete on a mask; 0x4563b0 -> 0x4563ef for a building the map makes; the map's objects in
    // 0x8d5fb0's order; the skirmish / MP TILEDATA worms (world.cpp)
    void lay_concrete_456210(uint8_t side, const BuildingTemplate& bt, int x, int y, uint32_t mask, const GameData& gd);
    void clear_damage_44dac0(const BuildingTemplate& bt, int x, int y);
    int create_building_4563b0(uint8_t side, int type, int x, int y, bool p5, bool p6, bool p7, const GameData& gd);
    // 0x4563b0 for a building made during play (events): create_building_4563b0, then our derived state brought up
    // to date (occupancy, power, storage, sight; 0x46be50 = validate_side_queues_and_prereqs, which 0x4563ef calls)
    int add_building_4563b0(uint8_t side, int type, int x, int y, bool p5, bool p6, bool p7, const GameData& gd);
    void create_map_objects(const GameData& gd, bool campaign);
    void orig_8d5fb0_map_worms(const GameData& gd, int* count);
    bool load_skirmish(const std::string& data_dir, const SkirmishConfig& cfg, const GameData& gd, AudioEngine* audio = nullptr);
    bool load_skirmish(const std::string& data_dir, const std::string& map_code, uint8_t player_house,
                       int start_cash, const GameData& gd, AudioEngine* audio = nullptr) {
        SkirmishConfig cfg;
        cfg.map_code = map_code;
        cfg.player_house = player_house;
        cfg.start_cash = start_cash;
        return load_skirmish(data_dir, cfg, gd, audio);
    }
    bool load_multiplayer(const std::string& data_dir, const MultiplayerMatchConfig& cfg,
                          const GameData& gd, AudioEngine* audio = nullptr);
    void enqueue_order(const SimOrder& ord);
    // Single player: queue `ord` the way 0x45bf00 -> 0x45b9b0 does (exec tick = tick + DAT_004e3ae8, which is
    // 2 in single player: origorders::kSpOrderLatency). Multiplayer uses LockstepSession::submit_local_order.
    // Both end in ModelTick -> apply_order. Ignored when ord.unit_count == 0 for a unit/building order.
    void submit_order(SimOrder ord);
    // ProcessOrder 0x457810 (src/game/orig_orders.cpp).
    void apply_order(const SimOrder& ord, const GameData& gd, AudioEngine* audio = nullptr);
    bool can_ally_with(uint8_t side_a, uint8_t side_b, const GameData& gd) const;
    uint32_t compute_sync_crc32() const;
    uint16_t compute_sync_checksum() const;
    bool verify_occupancy_invariants(const GameData& gd, std::string* err_out = nullptr) const;
    void step(const GameData& gd, AudioEngine* audio = nullptr);
    bool has_palace(uint8_t side, const GameData& gd, uint8_t* out_beh = nullptr) const;
    bool has_outpost(uint8_t side, const GameData& gd) const;
    bool has_radar_online(const GameData& gd) const;
    int get_storage_capacity(uint8_t side, const GameData& gd) const;
    bool spend_money(uint8_t side, int32_t cost);
    void refund_money(uint8_t side, int32_t amount, const GameData& gd);
    void add_spice(uint8_t side, int32_t amount, const GameData& gd, AudioEngine* audio = nullptr);
    void update_spice_storage(uint8_t side, const GameData& gd);
    int cost_percent_for_side(uint8_t side, const GameData& gd) const;
    int unit_cost_for_side(int unit_type, uint8_t side, const GameData& gd) const;
    int building_cost_for_side(int bldg_type, uint8_t side, const GameData& gd) const;   // no hook: UI only
    // simulation price queries: 0x8dc520 / 0x8dc4b0 with the event hooks 0x10 / 0xf (orig_production.cpp)
    int32_t sim_bldg_cost(int bldg_type, uint8_t side, const GameData& gd);
    int32_t sim_unit_cost(int unit_type, uint8_t side, const GameData& gd);
    int upgrade_cost_for_side(int bldg_type, uint8_t side, const GameData& gd) const;
    bool is_unit_stealthed_from(const UnitEntity& u, uint8_t viewer_side, const GameData& gd) const;
    bool fire_superweapon_at(int tx, int ty, const GameData& gd, AudioEngine* audio = nullptr);
    bool fire_superweapon_unit(int unit_type, int tx, int ty, const GameData& gd, AudioEngine* audio = nullptr);
    bool fire_airstrike_at(int tx, int ty, const GameData& gd, AudioEngine* audio = nullptr);
    bool starport_add_to_basket(int unit_type, const GameData& gd, AudioEngine* audio = nullptr);
    bool starport_add_to_basket_for(uint8_t side, int unit_type, const GameData& gd, AudioEngine* audio = nullptr);
    bool starport_remove_from_basket(int unit_type, const GameData& gd, AudioEngine* audio = nullptr);
    bool starport_remove_from_basket_for(uint8_t side, int unit_type, const GameData& gd, AudioEngine* audio = nullptr);
    bool starport_purchase_basket(const GameData& gd, AudioEngine* audio = nullptr);
    bool starport_purchase_basket_for(uint8_t side, const GameData& gd, AudioEngine* audio = nullptr);
    void starport_refund_basket(const GameData* gd = nullptr);
    void starport_cancel_all_orders(uint8_t side, const GameData& gd);
    int starport_basket_total(uint8_t side) const;
    int starport_basket_total() const { return starport_basket_total(player_side()); }
    void step_starport_for_side(uint8_t side, const GameData& gd);
    void step_carryall_queue(uint8_t side, const GameData& gd);   // 0x46d180 (origair)
    bool has_frigate_inbound(uint8_t side) const;
    int power_percent(uint8_t side) const;
    void spawn_move_puff(int world_x, int world_y, const GameData& gd);
    void spawn_carryall_drop(uint8_t side, int tx, int ty, const std::vector<uint8_t>& unit_types,
                             const GameData& gd, uint8_t deploy_action = 0, int wait_ticks = 0);

    // Shroud (Port of 0x44e3b0 + 0x44cd10, per-side explored_mask D7-01)
    void reveal_shroud_circle(int cx, int cy, int radius, const GameData& gd);
    void reveal_shroud_circle_for(uint8_t owner_side, int cx, int cy, int radius, const GameData& gd, bool with_allies = true);
    void update_shroud_tiles(int x0, int y0, int x1, int y1);
    void rebuild_viewer_shroud();
    void orig_44cff0_reveal_units(const GameData& gd);
    void reveal_44e330(uint8_t side, const BuildingTemplate& bt, int x, int y, const GameData& gd);
    void reveal_all_for_side0(const GameData& gd);
    void reveal_all_sides_initial(const GameData& gd);
    bool is_tile_shrouded(int tx, int ty) const;
    bool is_tile_shrouded_for(uint8_t side, int tx, int ty) const;
    bool is_unit_actively_cloaked(const UnitEntity& u, const GameData& gd) const;

    // Occupancy & Pathfinding
    void rebuild_occupancy(const GameData& gd);
    // Movement goal for the ported movement core (src/game/orig_move.cpp): u.path becomes a one-entry
    // goal holder {goal}; orig_bridge_prepare() copies it into the original dest +0x48/+0x49.
    void orig_move_to(UnitEntity& u, int goal_x, int goal_y) const;

    // Single-player client entry points: pack the selection into an order node (origorders::pack_*) and
    // queue it with submit_order; the order itself runs in ModelTick through ProcessOrder 0x457810.
    bool submit_if_any(const SimOrder& ord);
    bool client_can_deploy(const UnitEntity& u, const GameData& gd) const;   // 0x8dc980.c:1126-1155
    void command_move(int world_x, int world_y, const GameData& gd, AudioEngine* audio = nullptr, bool force_move = false);
    void command_attack_unit(int target_id, const GameData& gd, AudioEngine* audio = nullptr);
    void command_attack_building(int target_id, const GameData& gd, AudioEngine* audio = nullptr);
    void command_attack_ground(int world_x, int world_y, const GameData& gd, AudioEngine* audio = nullptr);
    void command_capture_building(int target_id, const GameData& gd, AudioEngine* audio = nullptr);
    void command_return_refinery(int ref_id, const GameData& gd, AudioEngine* audio = nullptr);
    void command_repair_at_pad(int pad_id, const GameData& gd, AudioEngine* audio = nullptr);
    void command_stop();
    bool compute_retreat_tile(uint8_t side, const GameData& gd, int& out_tx, int& out_ty) const;
    bool command_retreat(const GameData& gd, AudioEngine* audio = nullptr);
    // SetState 0x49deb0: veto tables + side effects. Returns false when the transition is refused.
    bool set_unit_state(UnitEntity& u, uint8_t new_state, const GameData& gd);
    void command_guard(const GameData& gd);
    void command_scatter(const GameData& gd, AudioEngine* audio = nullptr);
    void deselect_all();
    bool has_selected_units() const;
    bool can_deploy_mcv(const UnitEntity& u, const GameData& gd) const;
    bool deploy_selected_mcv(const GameData& gd, AudioEngine* audio = nullptr);
    void assign_control_group(int group);
    bool recall_control_group(int group, int& out_cx, int& out_cy, bool additive = false);
    bool select_next_unit(int& out_cx, int& out_cy, const GameData& gd, AudioEngine* audio = nullptr);
    bool center_on_selected(int& out_cx, int& out_cy) const;
    bool has_repair_pad(uint8_t side, const GameData& gd) const;
    void select_in_box(int x0, int y0, int x1, int y1, bool is_click, const GameData& gd,
                       AudioEngine* audio = nullptr, bool additive = false, bool double_click = false,
                       int view_x0 = 0, int view_y0 = 0, int view_x1 = 0, int view_y1 = 0);

    // Production, Placement, Repair, Upgrade & Sell
    void validate_side_queues_and_prereqs(uint8_t side, const GameData& gd);
    std::vector<int> side_buildable_units(uint8_t side, const GameData& gd) const;
    void refresh_viewer_sidebar_lists(const GameData& gd);
    void refresh_buildable_lists(const GameData& gd);
    void recalc_power(uint8_t side, const GameData& gd);
    bool start_building_production(int bldg_type, const GameData& gd, AudioEngine* audio = nullptr);
    bool cancel_building_production(const GameData& gd, AudioEngine* audio = nullptr, int expected_type = -1);
    bool start_unit_production(int unit_type, const GameData& gd, AudioEngine* audio = nullptr);
    bool cancel_unit_production(const GameData& gd, AudioEngine* audio = nullptr, int expected_type = -1);
    bool can_place_building(uint8_t side, int bldg_type, int tx, int ty, const GameData& gd) const;
    // from_order: called by ProcessOrder 0x457810 case 0x26, which has already made its own checks
    // (0x457740 / 0x456210); the client checks the placement rules (0x8d8ac0) before sending the order.
    // The building itself: 0x456210 (concrete) or 0x4563b0(side, type, x, y, 0, 0, 0) via add_building_4563b0.
    bool place_building(uint8_t side, int bldg_type, int tx, int ty, const GameData& gd, AudioEngine* audio = nullptr,
                        bool from_order = false);
    bool sell_building_by_id(int bldg_type_or_id, const GameData& gd, AudioEngine* audio = nullptr);
    bool sell_building_at(int tx, int ty, const GameData& gd, AudioEngine* audio = nullptr);
    bool toggle_repair_at(int tx, int ty, const GameData& gd, AudioEngine* audio = nullptr);
    bool start_upgrade_building_type(int bldg_type, const GameData& gd, AudioEngine* audio = nullptr);
    bool pause_or_cancel_upgrade(const GameData& gd, AudioEngine* audio = nullptr);
    bool can_set_primary_building(int bldg_id, const GameData& gd) const;
    void set_primary_building(int bldg_id, const GameData& gd, AudioEngine* audio = nullptr);
    bool has_starport(uint8_t side, const GameData& gd) const;
    bool is_unit_waiting_for_carryall(int unit_id) const;
    int choose_best_weapon_int(const UnitEntity& u, int dist_px, uint8_t target_armour,
                               bool target_is_air, const GameData& gd) const;
    int choose_best_weapon(const UnitEntity& u, int dist_px, uint8_t target_armour,
                           bool target_is_air, const GameData& gd) const;
    // 0x45d460 particle (presentation; colour from the tile pixel under it)
    void push_worm_particle(int32_t x_fp, int32_t y_fp, int32_t vx_fp, int32_t vy_fp, uint8_t life);

    GameWorld();
    ~GameWorld();
    GameWorld(GameWorld&&) noexcept;
    GameWorld& operator=(GameWorld&&) noexcept;
    GameWorld(const GameWorld&) = delete;
    GameWorld& operator=(const GameWorld&) = delete;

    // Helpers
    UnitEntity* find_unit(int id);
    const UnitEntity* find_unit(int id) const;
    BuildingEntity* find_building(int id);
    const BuildingEntity* find_building(int id) const;
    BuildingEntity* find_building_on_tile(int tx, int ty, const GameData& gd);
    const BuildingEntity* find_building_on_tile(int tx, int ty, const GameData& gd) const;
    int find_unit_at(int wx, int wy, const GameData* gd = nullptr) const;
    int find_building_at(int wx, int wy, const GameData& gd) const;
    bool placement_adjacent(uint8_t side, int bldg_type, int ox, int oy, const GameData& gd) const;
    bool is_placement_tile_valid(uint8_t side, int bldg_type, int origin_tx, int origin_ty,
                                 int tx, int ty, const GameData& gd) const;
    void add_hud_message(const std::string& msg, int duration_ticks = 400);
    // 0x46f900: the local house's EVA line (A / H / O, 0x46f900.c) with the per-sample (forced, cooldown,
    // priority) the original call sites pass; cooldown_override >= 0 replaces the table cooldown.
    void play_eva_voice(const char* suffix, AudioEngine* audio, int cooldown_override = -1) const;
    std::string resolve_unit_voice_clip(const UnitEntity& u, bool is_confirm, const GameData& gd) const;
    const UnitEntity* pick_highest_voice_priority_selected(const GameData& gd) const;
    UnitEntity* spawn_unit(uint8_t side, int unit_type, int tx, int ty, const GameData& gd);
    // 0x8d5fb0.c:782-889: one skirmish / multiplayer player's MCV and TECHPOS start units at its flag.
    void orig_8d5fb0_place_player(uint8_t side, uint8_t house, int fx, int fy, int tech, int unit_count,
                                  const GameData& gd);
    UnitEntity* spawn_unit_from_building(uint8_t side, int unit_type, const BuildingEntity& bldg, const GameData& gd);

    int spawn_bullet(uint8_t side, int weapon_id, int32_t sx_fp, int32_t sy_fp,
                     int32_t tx_fp, int32_t ty_fp, int target_id, bool target_is_air,
                     const GameData& gd, uint16_t delay = 0, int32_t init_z_fp = 0x60000,
                     int shooter_id = 0);

    // [bridge] resets our older step fields (move_from / move_to / speed) and blockTo = blockFrom; the tile
    // bits are the orig_map registry's (next orig_sync_objects).
    void release_unit_tile_claims(UnitEntity& u, const GameData& gd);

    // Internal steps (public: the ported orig_* modules call kill_unit, fire_weapon, ... directly).
public:
    // phases: 1 = cash drip + storage (0x44abe0, end of ModelTick), 2 = production (DoIconBuild 0x4467e0),
    //         4 = per-tick side logistics for side (tick&7): carryall queue 0x46d180 -> starport 0x46ddc0
    void step_economy_and_production(const GameData& gd, AudioEngine* audio, unsigned phases = 7u);
    void step_units(const GameData& gd, AudioEngine* audio, int only_side = -1);
    void step_buildings(const GameData& gd, AudioEngine* audio, int only_side = -1);
    void step_projectiles(const GameData& gd, AudioEngine* audio, int only_side = -1);
    void step_explosions(const GameData& gd, AudioEngine* audio, int only_side = -1);
    void step_projectile_one(size_t pi, const GameData& gd, AudioEngine* audio, int only_side);   // UpdateBullet 0x49be60
    void step_explosion_one(size_t xi, const GameData& gd, AudioEngine* audio, int only_side);    // UpdateExplosion 0x49dd80
    void step_crates_and_blooms(const GameData& gd, AudioEngine* audio);
    void step_mission_events(const GameData& gd, AudioEngine* audio);
    void step_uncloak_remaining_stealth(const GameData& gd);
    void compact_dead_entities(const GameData& gd);
    void step_enemy_ai(const GameData& gd, AudioEngine* audio);
    // AI orders (0x45bf00 from the CAI code): every peer runs the AI, so the node goes straight into the
    // local queue (latency kSpOrderLatency) and never through order_sink.
    void submit_ai_order(SimOrder ord);
    // The side's buildable building list (CSide +0x260b4 count / +0x260bc types) as last validated.
    std::vector<int> side_buildable_buildings(uint8_t side, const GameData& gd) const;
    void bloom_burst(size_t bi, int type, const GameData& gd, AudioEngine* audio);   // 0x8d5920 / 0x8eaa40
    void bloom_respawn(size_t bi);                                                   // 0x44f110
    void kill_unit(UnitEntity& u, uint8_t killer_side, int warhead_type, bool crushed,
                   const GameData& gd, AudioEngine* audio);
    void kill_building(BuildingEntity& b, uint8_t killer_side, const GameData& gd, AudioEngine* audio,
                       bool suppress_survivors = false);
    void count_building_kill(uint8_t victim_side, uint8_t killer_side, int bldg_type, bool credit_killer);
    void place_mcv_conyard(UnitEntity& u, const GameData& gd, AudioEngine* audio);
    void note_hostile_attack(uint8_t attacker_side, uint8_t victim_side, const GameData& gd);

    // 0x495b90.c:76-96 / 0x496030.c:47-64: the shot scatter of a muzzle at pixel (mx, my) on a target pixel
    void shot_scatter(int mx, int my, uint32_t* tx, uint32_t* ty);
    void fire_weapon(uint8_t side, int weapon_id, int32_t sx_fp, int32_t sy_fp,
                     int32_t tx_fp, int32_t ty_fp, int target_id, bool target_is_bldg,
                     const GameData& gd, AudioEngine* audio,
                     bool target_is_air = false, int muzzle_exp = -1, uint8_t barrel_dir = 0, int barrel_len_px = 0,
                     int shooter_id = 0);
    void apply_weapon_impact(uint8_t side, int weapon_id, int32_t ix_fp, int32_t iy_fp,
                             int direct_target_id, bool direct_is_bldg,
                             const GameData& gd, AudioEngine* audio, bool direct_is_air = false,
                             int32_t iz_fp = 0, int shooter_id = 0, bool spawn_weap_exp = true, bool deviate = false);
    // deviate: DamageTiles parameter 7, (bullet +0x04 & 0x40) != 0 from UpdateBullet, 0 from every other caller
    void damage_tiles_49d2e0(int ix, int iy, int32_t iz_fp, int weapon_id, uint8_t side, int shooter_id,
                             const GameData& gd, AudioEngine* audio, bool deviate = false);
    void spawn_explosion(int exp_type, uint8_t side, int32_t x_fp, int32_t y_fp,
                         const GameData& gd, AudioEngine* audio, int initial_frame = 0,
                         uint32_t extra_flags = 0, int16_t init_z_px = 0, int32_t vx_fp = 0, int32_t vy_fp = 0);
    TileCoord find_free_tile_near(int cx, int cy, bool is_infantry, const GameData& gd, uint8_t side = 0xFF) const;
    void play_weapon_sfx(int weapon_id, int wx_px, int wy_px, const GameData& gd, AudioEngine* audio);
    void play_unit_voice(const UnitEntity& u, bool is_confirm, const GameData& gd, AudioEngine* audio);
};

}  // namespace d2k
