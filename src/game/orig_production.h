// orig_production.h — port of the original DUNE2000.DAT (Gruntmods 1.6.7) production system (roadmap 11):
//
//   0x4467e0  DoIconBuild (main loop 0x449af0, tick step 11): per side the building slot +0x2651c, the 10
//             unit slots +0x26530, the upgrade slot +0x265f8 (Gruntmods tail 0x446b6c via 0x8fc8e0), then
//             the local side's EVA tail (NEWOPTIONS / LOWPOWER / SILOSNEEDED / LOWMONEY, presentation)
//   0x4466e0  tick step 6 (0x449ace): every special type (behaviour 9 / 10 / 4 / 12) in the side's unit
//             list is picked through 0x455510, so the palace / high tech specials enter a slot by themselves
//   0x442c20  GetUnitBuildPos: the producing building of a unit type (primary slot of its producer group,
//             else the first building of the group whose exit square is free) and its exit / rally squares
//   0x442b10 / 0x8dc460 (hook 0xe)  building build speed;  0x442a00 / 0x8dc400 (hook 0xd) unit build speed
//   0x8d76d0  difficulty / handicap speed percentage
//   0x8dc4b0 = 0x442bb0 (hook 0xf) unit cost;  0x8dc520 = 0x442be0 (hook 0x10) building / upgrade cost
//   0x46c720  CSide::SpendCash;  0x4431d0 CanUpgrade;  0x46c450 MyVersionOfBuilding
//   0x8e8200 / 0x8e8280  event conditions 27 (building slot) / 28 (unit slots)
//
// Data (SideEconomy, world.h): bldg_queue = +0x2651c type, +0x2651e progress, +0x26520 previous progress,
// +0x26524 float paid, +0x26528 paid, +0x2652c hold (+0x2652d = bldg_place_pending); unit_queues[k] =
// +0x26530 + k * 0x14 with the same fields at +0x00/+0x02/+0x04/+0x08/+0x0c/+0x10 and +0x11 AI flag;
// the upgrade slot +0x265f8 is kept as the template group (upgrading_group, [bridge] the original stores
// MyVersionOfBuilding of that group, 0x457350.c:30-32) with +0x265fa/+0x265fc/+0x26600/+0x26604/+0x26608
// in upgrade_progress / upgrade_prev_progress / upgrade_paid_f32 / upgrade_cost_paid / upgrade_paused.
//
// x87: the cost step is "fild qword inc; fmul dword 0x4c93b8 (1/23040 as float 0x38360b61); fimul dword
// cost; fst dword tmp; fadd dword paid_f32; __ftol" (PC53, origai::x87_build_cost_step); paid_f32 then
// becomes the float sum of the stored tmp values.
#pragma once

#include <cstdint>

namespace d2k {

struct GameWorld;
struct GameData;
struct SideEconomy;
class AudioEngine;

namespace origprod {

constexpr uint16_t kDone = 0x5a00;
constexpr uint32_t kInvProgressF32 = 0x38360b61u;   // .rdata 0x4c93b8: 4.340278e-05f

// 0x8d76d0(side): 100 for the non-local sides in single player; else difficulty / handicap byte 0 ->
// buildSpeedPercentageEasy (DAT_00986118), 2 -> Hard (DAT_00986114), anything else 100.
uint32_t orig_8d76d0_speed_pct(const GameWorld& w, const GameData& gd, uint8_t side);
// 0x442b10(side): construction yards in the list 0/100/150/200, power shifts, * 0x8d76d0 / 100.
uint32_t orig_442b10_bldg_speed(const GameWorld& w, const GameData& gd, uint8_t side);
// 0x442a00(type, side): factories of the producer group (AT high tech units also count the high tech
// group), power shifts; behaviour 9/4/12 = 100, behaviour 10 = 100 at full power else 0; * 0x8d76d0 / 100.
uint32_t orig_442a00_unit_speed(const GameWorld& w, const GameData& gd, int type, uint8_t side);
// The hooked versions DoIconBuild calls.
int32_t orig_8dc460_bldg_speed(GameWorld& w, const GameData& gd, AudioEngine* audio, uint8_t side);
int32_t orig_8dc400_unit_speed(GameWorld& w, const GameData& gd, AudioEngine* audio, int type, uint8_t side);
int32_t orig_8dc4b0_unit_cost(GameWorld& w, const GameData& gd, AudioEngine* audio, int type, uint8_t side);
int32_t orig_8dc520_bldg_cost(GameWorld& w, const GameData& gd, AudioEngine* audio, int type, int level, uint8_t side);

// 0x46c720 SpendCash(amount): false when cash + spice + both drips < amount.
bool orig_46c720_spend(SideEconomy& ec, int32_t amount);
// 0x46c450(group, 0) for the side's house (template index; 0 for group 0xff).
int orig_46c450_my_building(const GameWorld& w, const GameData& gd, uint8_t side, int group);
// 0x4431d0(side, group): owns the group, its level < 3, upgrade tech <= side tech.
bool orig_4431d0_can_upgrade(const GameWorld& w, const GameData& gd, uint8_t side, int group);

// 0x442c20(type, side, &x, &y, &tx, &ty, check_exit). bldg = index into mission.buildings or -1 (the
// original returns 0). check_exit: the exit square must have none of the tile bits 1000 (0x3e8).
struct BuildPos {
    int bldg = -1;
    uint8_t x = 0, y = 0, tx = 0, ty = 0;
};
BuildPos orig_442c20_build_pos(const GameWorld& w, const GameData& gd, int type, uint8_t side, bool check_exit);
// The exit / rally squares 0x442c20.c:69-79 computes for one given building.
BuildPos exit_of_building(const GameWorld& w, const GameData& gd, int bldg_index);

// 0x4466e0 (tick step 6)
void orig_4466e0_special_picks(GameWorld& w, const GameData& gd, AudioEngine* audio);
// 0x4467e0 (tick step 11)
void orig_4467e0_do_icon_build(GameWorld& w, const GameData& gd, AudioEngine* audio);

// Event conditions (0x8e6290.c:249 / :253; b1a = +0x1a != 0, b1b = +0x1b != 0).
uint8_t orig_8e8200_cond27(const GameWorld& w, const GameData& gd, uint8_t side, bool b1a, bool b1b, int32_t arg0);
uint8_t orig_8e8280_cond28(const GameWorld& w, const GameData& gd, uint8_t side, bool b1a, bool b1b, int32_t arg1,
                           int32_t arg0);

// The slot holding `type` (first one), -1 = none.
int find_unit_slot(const SideEconomy& ec, int type);

}  // namespace origprod
}  // namespace d2k
