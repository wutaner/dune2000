// orig_orders.h — line-by-line port of the original DUNE2000.DAT (Gruntmods 1.6.7) order layer,
// roadmap step 7. Evidence: re/decompiled/functions/<addr>.c absolute line numbers and disassembly
// addresses, quoted next to each ported line in orig_orders.cpp.
//
//   ProcessOrder 0x457810 (jump table 0x458dfc, 34 entries: opcode 0x13 + case)
//                                         -> orig_457810_process_order
//   order queue: packers 0x459450..0x45a440 / 0x46ea50 -> 0x45bf00 -> 0x45b9b0 (exec tick =
//   DAT_004e3ae8 + tick), executed by ModelTick 0x44aca0 -> 0x45d230 -> 0x45d120 -> 0x8fcb00 when
//   node +0x08 == tick. Single player and multiplayer use the same queue and the same ProcessOrder.
//
//   0x457580 Scatter one unit, 0x4576b0 Stop one unit, 0x457710 building Stop, 0x49e120 building
//   SetState, 0x4553e0 CanAlly, 0x46eb00 drop targets on a side, 0x456fb0 toggle repair, 0x455fc0 /
//   0x4560f0 building pick / cancel, 0x457740 placement squares free, 0x456210 lay concrete,
//   0x455510 / 0x455750 unit pick / cancel, 0x4572f0 starport cancel, 0x457350 / 0x457490 upgrade
//   pick / cancel, 0x46e6b0 DestroySide, 0x44c4f0 AnnounceDefeat rank, 0x46e9c0 LetAITakeOver.
//
// Data-model bridge (not original, see orig_orders.cpp):
//  * Order node +0x26.. / +0x20 hold our entity ids (UnitEntity::id / BuildingEntity::id) instead of
//    the per-side object index +0x8c. Ids are unique and stable, so "object index i of side s" is
//    "the unit / building with that id whose side is s". The unit ids are walked in node order.
//  * After ProcessOrder set the original state and fields, our UnitOrder layer is set to the order
//    that mirrors the state (mirror_order_from_state), so the bridge in step_units does not enter it
//    a second time.
#pragma once

#include <cstdint>
#include <vector>

namespace d2k {

struct GameWorld;
struct GameData;
struct UnitEntity;
struct SimOrder;
class AudioEngine;

namespace origorders {

// DAT_004e3ae8 order latency. 0x45a7a0 (from 0x45b7e0 <- 0x8fddc0, game start) sets it by game type
// DAT_00797e34: 2/3 -> 0x28, 4/5 -> 0x4b, otherwise (0 campaign, 1 skirmish) DAT_004e3b24, whose
// .data value is 2 (file bytes at VA 0x4e3b24: 02 00 00 00; only a debug "frig.txt" overrides it).
// So single-player orders run 2 ticks after they were issued (0x45b9b0: +0x08 = DAT_004e3ae8 + tick).
constexpr uint32_t kSpOrderLatency = 2;

// ProcessOrder 0x457810.
void orig_457810_process_order(GameWorld& w, const GameData& gd, AudioEngine* audio, const SimOrder& ord);

// ---- sub-functions (side = order side; unit / building = index into mission.units / .buildings) ----
void orig_457580_scatter(GameWorld& w, const GameData& gd, uint8_t side, int unit);
void orig_4576b0_stop(GameWorld& w, const GameData& gd, int unit);
void orig_457710_building_stop(GameWorld& w, int building);
bool orig_49e120_bldg_set_state(GameWorld& w, int building, uint8_t st);
bool orig_4553e0_can_ally(const GameWorld& w, const GameData& gd, uint8_t a, uint8_t b);
void orig_46eb00_drop_targets(GameWorld& w, uint8_t side, uint8_t on_side);
void orig_455fc0_bldg_pick(GameWorld& w, const GameData& gd, AudioEngine* audio, uint8_t side, int type);
void orig_4560f0_bldg_cancel(GameWorld& w, const GameData& gd, AudioEngine* audio, uint8_t side, int type);
bool orig_457740_squares_free(const GameWorld& w, const GameData& gd, int type, int x, int y);
void orig_455510_unit_pick(GameWorld& w, const GameData& gd, AudioEngine* audio, uint8_t side, int type);
void orig_455750_unit_cancel(GameWorld& w, const GameData& gd, AudioEngine* audio, uint8_t side, int type);
void orig_4572f0_starport_cancel(GameWorld& w, const GameData& gd, uint8_t side);
void orig_457350_upgrade_pick(GameWorld& w, const GameData& gd, AudioEngine* audio, uint8_t side, int type);
void orig_457490_upgrade_cancel(GameWorld& w, const GameData& gd, AudioEngine* audio, uint8_t side, int type);
void orig_46e6b0_destroy_side(GameWorld& w, const GameData& gd, AudioEngine* audio, uint8_t side);
void orig_46e9c0_ai_takeover(GameWorld& w, const GameData& gd, uint8_t side);

// [bridge] our UnitOrder layer follows the original state the order put the unit in.
void mirror_order_from_state(GameWorld& w, const GameData& gd, UnitEntity& u);

// ---- client-side packers (read the selection +0x19, side list order, state != 0x11) ----
// They only build the node; the caller queues it (GameWorld::submit_order in single player,
// LockstepSession::submit_local_order in multiplayer). unit_count == 0 means "nothing to send".
SimOrder pack_459450_move(const GameWorld& w, uint8_t side, int x, int y);
SimOrder pack_459540_harvester_return(const GameWorld& w, uint8_t side, int refinery_id);
SimOrder pack_4595e0_repair_selected(const GameWorld& w, const GameData& gd, uint8_t side, int pad_id);
SimOrder pack_459690_repair_one(uint8_t side, int unit_id);
SimOrder pack_4596f0_attack_unit(const GameWorld& w, const GameData& gd, uint8_t side, int target_id);
SimOrder pack_459800_attack_building(const GameWorld& w, const GameData& gd, uint8_t side, int target_id);
SimOrder pack_4598d0_attack_tile(const GameWorld& w, const GameData& gd, uint8_t side, int x, int y);
SimOrder pack_459980_guard(const GameWorld& w, const GameData& gd, uint8_t side);
SimOrder pack_459a20_scatter(const GameWorld& w, uint8_t side);
SimOrder pack_459ab0_retreat(const GameWorld& w, uint8_t side, int x, int y);
SimOrder pack_459b50_ally(uint8_t side, uint8_t other_side);
// 0x459b50(side) as a whole: the side to ally from the selection; false = no packet.
bool orig_459b50_ally_selected(const GameWorld& w, uint8_t side, SimOrder* out);
// 0x459c40: the unit Stop node (0x1c) and the building Stop node (0x1d, unit ids then building ids).
void pack_459c40_stop(const GameWorld& w, uint8_t side, SimOrder* unit_stop, SimOrder* bldg_stop);
SimOrder pack_459d20_bldg_attack_unit(const GameWorld& w, const GameData& gd, uint8_t side, int target_id);
SimOrder pack_459de0_bldg_attack_bldg(const GameWorld& w, const GameData& gd, uint8_t side, int target_id);
SimOrder pack_459ea0_set_primary(const GameWorld& w, uint8_t side, int building_id);
SimOrder pack_param(uint8_t side, uint8_t order_type, int param);           // 0x459f30 .. 0x45a3f0 (+0x26)
SimOrder pack_459fd0_place(uint8_t side, int type, int x, int y);
SimOrder pack_45a440_special(uint8_t side, int behaviour, int x, int y);
SimOrder pack_none(uint8_t side, uint8_t order_type);                       // 0x45a2b0 / 0x45a310 / 0x46ea50

}  // namespace origorders
}  // namespace d2k
