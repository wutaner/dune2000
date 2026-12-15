// orig_ai.h — line-by-line port of the original DUNE2000.DAT (Gruntmods 1.6.7) CAI code, economy side
// (roadmap step 8a) and military side (8b). Evidence: re/decompiled/functions/<addr>.c absolute line numbers and disassembly
// addresses, quoted next to each ported line in orig_ai.cpp.
//
//   ActivateAI 0x41b250 (3 sim_rand draws: .c:36/.c:40/.c:43, disasm 0x41b2c0-0x41b3e6)
//   DoAI 0x41b610 (sub-call order .c:31-93), per side, tick step 2 (0x449a7a)
//   0x41cc20 GetSelected / 0x41cc90 ResetSelected / 0x41cdb0 ClearUnits / 0x41cce0 SelectedGroup
//   0x422140 DoMCVs, 0x422ec0 DealWithMCV, 0x423020 CanIDeployMCVHere, 0x423100 KickUnitsOutofArea,
//   0x423220 GetPlaceToMoveTo
//   0x41bf00 DoRepairs, 0x421fa0 MonitorHarvesters
//   0x41bfe0 DoBuildUnits, 0x41bea0 ShouldIBuildNow, 0x41b910 FindBestUnitToBuild (x87, bit-exact),
//   0x41b850 CanBuildUnit, 0x422e60 InIconList, 0x420300 ShouldIBuildHarvester, 0x420350 ShouldIBuildUnit,
//   0x4430d0 CanUnitBeBuilt, 0x442c20 unit exit square
//   0x422c20 DoOverrides, 0x41eab0 MonitorBuildings, 0x41e920 GetInitialBuildingPositions
//   0x4203d0 DoBuildCarryalls, 0x420320 ShouldIBuildCarryall
//   0x41ebc0 RebuildBuildings + 0x420d50 GetBestBuildingToBuild, 0x4218e0 NeedBuilding, 0x420e90
//   FindRandomBuildingPosition, 0x421950 FindNewPositonForBuilding, 0x421b60 FindAlternativePlace,
//   0x421000 CanAIPlaceBuilding, 0x4212a0 CanAIPlaceConcrete, 0x421a90 ConcreteAlready, 0x423500
//   NoFriendlyUnits, 0x428c30/0x8d8a30 adjacency, 0x41f5c0, 0x41f560, 0x8fc9a0, 0x41ef30
//   0x421c40 / 0x8fc800 / 0x421c5f UpgradeBuildings, 0x4431d0 CanUpgrade
//   0x421cf0 BuyUnitsFromStarport, 0x421e50 ShouldIBuyUnit
//   0x8daac0 CheckAutoBerserk, the berserk sale loop 0x41b610.c:62-90
//   0x41bdb0 GetBestUnit (x87, bit-exact; called by MonitorGroups, step 8b)
//   0x46e3f0 base position, 0x46be50 base rectangle (+0x262e8..+0x262eb)
// Every action goes through the order packers (0x45a0b0 / 0x459f30 / 0x459f80 / 0x459fd0 / 0x459450 /
// 0x45a3f0 / 0x45a1a0 / 0x45a350 / 0x45a200 / 0x45a2b0) and GameWorld::submit_ai_order, except where the
// original itself writes the state (DoRepairs +0x28 |= 1, MonitorHarvesters SetState 0xb / 0xd,
// DoOverrides / MonitorBuildings SellBuilding 0x456ee0, BuyUnitsFromStarport +0x262a5 = 1).
//
// Military side (roadmap 8b, orig_ai.cpp section "Military side"):
//   task groups: 0x41c3a0 FindFirstFreeGroup, 0x41c340 GetGroupStrength, 0x41cb70 GetUnitStrength (x87),
//   0x41ca60 CreateSplinterGroup (x87, zero-extended pct - r), 0x41e5d0 GetPercentage, 0x420a70 average
//   position, 0x4237a0 target check, 0x421710 MergeGroups, 0x420480 FindGroupForDelivery, 0x41c3e0
//   GroupNewUnits, 0x8d75c0 / 0x420c85 DoUnitFacings, 0x41fc80 CommenceOperation, 0x41e340 ReturnToBase,
//   0x41e180 GetBestBasePosition, 0x41e3c0 SendGroupToPoint, 0x41e490 / 0x41fea0 guard, 0x420700
//   GetNearestHostileThing, 0x4235e0 TakeOver
//   0x41d070 MonitorGroups (tasks 3/4, 5/0x10/0x12, 6, 7, 10, 0xb, 0xe, 0xf, default) with 0x41e420
//   MoraleCheck, 0x41e220 GroupStable, 0x41e270 / 0x41e2c0 / 0x41e310 recently in action / hit, 0x41fc30,
//   0x41e4e0, 0x41e860, 0x422230, 0x420970 AttackBestUnit, 0x41fee0 AttackBestBuilding, 0x41bbb0
//   GetBestBuilding (x87), 0x420b20 GetEnemyBaseWaypoint, 0x423360 / 0x8fcb40 / 0x4233a8 SendNearestUnit,
//   0x423440, 0x41f670 DoStopStartStuff, 0x420010 AttackObject, 0x420140 FindMostAppropriateTarget,
//   0x421860 / 0x4218a0, 0x8d4ac0 crate type
//   0x41c920 DoAttackBuildings (x87 timer), 0x41cdf0 GetBestSideToAttack, 0x41ce50 RecalculateSideToAttack
//   (x87), 0x420500 DoAttackApproachers, 0x4206c0, 0x4205f0 GetUnitInBase
//   0x41c070 DoProtection, 0x41c270 DoDefence, 0x4214a0 DoDefendChecks
//   0x41e650 / 0x8fcb20 / 0x41e716 DoRepairUnits (x87), 0x41e8c0 CanSpendCash
//   0x422270 DoSpecialWeapons, 0x422730 ItemReady, 0x422bf0, 0x422800 GetBestTarget, 0x422a80 DoFremen,
//   0x422900 DoSaboteur
// Their actions go through the order packers 0x459450 / 0x4596f0 / 0x459800 / 0x459980 / 0x4595e0 /
// 0x45a3f0 / 0x45a440 and GameWorld::submit_ai_order, except where the original writes the state itself
// (unit +0x28 group, +0x19 selection, +0x08 bits 0x8 / 0x10 / 0x100000, +0x0c / +0x26 target, +0x30 /
// +0x32 attacker, +0x48 / +0x49 in DoProtection, +0x54..+0x56 facings, SetState 2 in GroupNewUnits).
#pragma once

#include <array>

#include <cstddef>
#include <cstdint>

namespace d2k {

struct GameWorld;
struct GameData;
struct UnitEntity;
struct OrigAI;
struct AiSideConfig;
class AudioEngine;

namespace origai {

// ---- CAI field offsets (by their uses in the functions listed above) ----
namespace off {
constexpr size_t kSide = 0x000;            // side index (0x8d5fb0: record i gets i)
constexpr size_t kActive = 0x001;          // DoAI runs only when != 0 (0x41b610.c:31)
constexpr size_t kPractice = 0x003;        // practice / skirmish AI
constexpr size_t kBuyUnits = 0x004;        // BuyUnitsFromStarport gate (0x41b610.c:58)
constexpr size_t kUpgrade = 0x005;         // UpgradeBuildings gate (0x41b610.c:55)
constexpr size_t kNoCash = 0x006;          // DoOverrides: cash + spice == 0 (0x422c20.c:52)
constexpr size_t kDontSell = 0x007;        // DoOverrides gate (0x422c20.c:29)
constexpr size_t kUnitOverride = 0x008;    // build units regardless of the cash stash (0x420350.c:22)
constexpr size_t kBldgOverride = 0x009;    // build buildings regardless of the stash (0x420d50.c:29)
constexpr size_t kUnitJitter = 0x00a;      // FindBestUnitToBuild random percentage (0x41b910 disasm 0x41baf0)
constexpr size_t kPlaceRetry = 0x00b;      // cleared after a placement (0x41ef30.c:52)
constexpr size_t kBldgIdle = 0x00c;        // dword: checks without a queued building (0x41f5c0.c:12-15)
constexpr size_t kGuardArea = 0x01d;       // ActivateAI defend-area 0 (0x41b250.c:103-106)
constexpr size_t kBerserk = 0x01e;         // 1 / 2 = berserk (0x41b610.c:62, 0x8daac0)
constexpr size_t kConcDone = 0x01f;        // a concrete square was placed (0x41ef30.c:121, 0x41ebc0.c:31)
constexpr size_t kGroups = 0x02c;          // 32 groups of 0x2c bytes (0x41b250.c:56-82); group g at +0x2c + g * 0x2c
constexpr size_t kGroupStride = 0x2c;
// group-relative fields (absolute offset = 0x2c + g * 0x2c + field; the .c files show +0x2c..+0x58)
constexpr size_t kGTSide = 0x00;           //   byte target side (0x41fc80.c:17 in_ECX[(g + 1) * 0x2c])
constexpr size_t kGTarget = 0x02;          //   word target object index, 0xffff none (+0x2e)
constexpr size_t kGTime = 0x08;            //   dword (+0x34: 0x423820() = 10000, 2 for a deviated unit's group)
constexpr size_t kGStr = 0x0c;             //   dword strength, recomputed by MonitorGroups (+0x38, 0x41d070.c:179)
constexpr size_t kGStr0 = 0x10;            //   dword strength at creation (+0x3c, MoraleCheck 0x41e420 reference)
constexpr size_t kGCount = 0x14;           //   dword checks counter (+0x40, 0x41d070.c:244-246)
constexpr size_t kGAge = 0x18;             //   dword MonitorGroups visits (+0x44, 0x41d070.c:177)
constexpr size_t kGTask = 0x1c;            //   byte task (+0x48)
constexpr size_t kGSub = 0x1d;             //   byte substate (+0x49)
constexpr size_t kGFlags = 0x20;           //   dword: 1 delivery arrived, 4 delivery group, 8 (+0x4c)
constexpr size_t kGWpX = 0x24, kGWpY = 0x25;   // waypoint (+0x50 / +0x51)
constexpr size_t kGActive = 0x26;          //   byte (+0x52)
constexpr size_t kGDeploy = 0x27;          //   byte delivery action 0 guard / 1 attack / 2 return (+0x53)
constexpr size_t kGArea = 0x28;            //   byte defend area of a task 0xf group (+0x54)
constexpr size_t kInitBldgs = 0x5ac;       // initial buildings: 0x10 bytes each (0x41e920.c:28-38)
constexpr size_t kInitStride = 0x10;       //   +0 x, +1 y, +2 word object index, +4 dword, +8 dword
constexpr size_t kIBX = 0x0, kIBY = 0x1, kIBIndex = 0x2, kIBZero = 0x4, kIBTimer = 0x8, kIBType = 0xc, kIBAlive = 0xd;
constexpr size_t kInitCount = 0xf0c;       // byte
constexpr size_t kFreePct = 0xf0d;         // guard group free percentage (0x41b250.c:126)
constexpr size_t kFirstAttack = 0xf10;     // dword
constexpr size_t kAttackTimer = 0xf18;     // dword (0x41b250.c:37-41)
constexpr size_t kF1C = 0xf1c;             // dword base of +0xf24
constexpr size_t kF24 = 0xf24;             // dword (0x41b250.c:42-44)
constexpr size_t kEmergencyRate = 0xf28;   // dword unit build rate while +0x1d1d (0x41bea0.c:13-18)
constexpr size_t kKickX0 = 0xf2c, kKickY0 = 0xf30, kKickX1 = 0xf34, kKickY1 = 0xf38;   // dwords
constexpr size_t kNeedHarv = 0xf54;        // byte (0x41b910.c:41-45)
constexpr size_t kGuardBldgs = 0xf56;      // DoAttackApproachers gate
constexpr size_t kBaseX = 0xf57, kBaseY = 0xf58;
constexpr size_t kGuardSize = 0xf5c;       // dword
constexpr size_t kUnitDistWt = 0xf60;      // float (0x41bdb0 disasm 0x41be7e)
constexpr size_t kBuyMult = 0xf68;         // float (0x41b250.c:36, 0x421e50 disasm 0x421e95)
constexpr size_t kTimingPct = 0xf6e;       // byte (0x41b250.c:40)
constexpr size_t kStash = 0x1054;          // dword[9]: [4] carryalls 0x1064, [5] buildings 0x1068,
                                           //           [6] units 0x106c, [8] starport 0x1074
constexpr size_t kBldgRepair = 0x13ac;     // float[100] per building type (0x41bf00 disasm 0x41bfa0)
constexpr size_t kRebuildDelay = 0x153c;   // dword[100] per building type (0x41eab0.c:41)
constexpr size_t kBldgRatio = 0x16cc;      // float[100] per building group (0x420d50 disasm 0x420def)
constexpr size_t kMaxBldgs = 0x185c;       // dword[100] per building group (0x420d50 disasm 0x420e12)
constexpr size_t kMcvSeen = 0x19ec;        // byte (0x422140.c:19-21)
constexpr size_t kAutoBerserk = 0x19f5;    // byte: 0 practice only, 1 off, 2 always (0x8daac0)
constexpr size_t kUnitRatio = 0x19f8;      // float[60] (0x41b910 disasm 0x41ba34)
constexpr size_t kUnitPrio = 0x1bd8;       // float[60] (0x41bdb0 disasm 0x41bdf3)
constexpr size_t kHarvPerRef = 0x1d04, kCarryPerRef = 0x1d05;
constexpr size_t kRepairTicks = 0x1d0c;    // dword building repair modulus (0x41bf00 disasm 0x41bf30)
constexpr size_t kRepairUnits = 0x1d14;
constexpr size_t kUnderAttack = 0x1d1d;    // byte (0x41bea0.c:13, 0x420350.c:22)
constexpr size_t kBuildCount = 0x1d28;     // dword (0x41bea0.c:19-25)
constexpr size_t kBuildRate = 0x1d2c;      // dword (0x41bea0.c:16, 0x41b250.c:46-50)
// +0x1d3c: task 1 group that GroupNewUnits fills every 32 ticks (DoAI .c:35) and that every splinter is
// taken from; +0x1d3d: task 2 group of the units present at ActivateAI (campaign only, 0x41b250.c:84-87)
constexpr size_t kReserveGroup = 0x1d3c, kInitialGroup = 0x1d3d;
constexpr size_t kSelected = 0x1d40;       // dword object index (0x41cc20), not hashed
constexpr size_t kRebuild = 0x1d45;        // RebuildBuildings gate (0x41b610.c:52)
constexpr size_t kRepairPadGrp = 0x1d46;   // byte (0x41b250.c:38-39)
constexpr size_t kBuildX = 0x1d47, kBuildY = 0x1d48, kBuilding = 0x1d49, kBuildType = 0x1d4a;
constexpr size_t kPlaceTries = 0x1d4c;     // dword (0x41ef30.c:57-58)
constexpr size_t kConcMask = 0x1d50;       // byte: 1 TL, 2 TR, 4 BL, 8 BR concrete still to lay
constexpr size_t kNumDefend = 0x1d51, kDefendLast = 0x1d52;
constexpr size_t kDefend = 0x1d54;         // 0x14 bytes each: +0 x0, +1 x1, +2 y0, +3 y1, +8 strength,
constexpr size_t kDefendStride = 0x14;     // +0xc period, +0x10 dword (0x41b250.c:107-121)
// ---- military side (roadmap 8b) ----
constexpr size_t kAtkSide = 0x002;         // byte side to attack, 0xff none (0x41cdf0)
constexpr size_t kRepairCount = 0x010;     // dword DoRepairUnits counter (0x41e650 disasm 0x41e665)
constexpr size_t kSquishRange = 0x014;     // dword (0x420010.c:31)
constexpr size_t kAtkRecalc = 0x018;       // dword checks left before RecalculateSideToAttack (0x41cdf0.c:15-24)
constexpr size_t kSquish = 0x01c;          // byte (0x420010.c:29)
constexpr size_t kBaseCacheX = 0x024, kBaseCacheY = 0x028;   // dwords, -1 none (0x41e180)
constexpr size_t kDefendGroup = 0x1d07;    // byte group of defend area 0, 0xff none (0x41d070.c:514-516)
constexpr size_t kAtkRate = 0xf14;         // dword (0x41c920 disasm 0x41c978)
constexpr size_t kAtkPct = 0xf3d, kProtPct = 0xf3e, kApprPct = 0xf40;   // bytes (GetPercentage)
constexpr size_t kMaxProt = 0xf43, kMaxAppr = 0xf45;                     // bytes
constexpr size_t kUnitChance = 0xf47;      // byte (0x41d070.c:593)
constexpr size_t kFixedStr = 0xf4c;        // dword (0x41e5d0.c:13)
constexpr size_t kGuardR2 = 0xf50;         // dword (0x4205f0.c:23)
constexpr size_t kBldgDistWt = 0xf64;      // float (0x41bbb0 disasm 0x41bd52)
constexpr size_t kBldgJitter = 0xf6c;      // byte (0x41bbb0 disasm 0x41bc10)
constexpr size_t kSplinterPct = 0xf6f;     // byte (0x41ca60 disasm 0x41ca7b)
constexpr size_t kTaskSpdWt = 0xf70, kTaskHpWt = 0xfbc;   // float[task] (0x41cb70 disasm 0x41cbce / 0x41cbf9)
constexpr size_t kMorale = 0x1078;         // byte[task] (0x41e420.c:16)
constexpr size_t kNoFacings = 0x108b;      // byte (0x8d75c0)
constexpr size_t kBldgPrio = 0x121c;       // float[building type] (0x41bbb0 disasm 0x41bc4f)
constexpr size_t kUnitRepair = 0x1ae8;     // float[unit type] (0x41e716 disasm 0x41e738)
constexpr size_t kProtect = 0x1cc8;        // byte[unit type] (0x41c070.c:26)
constexpr size_t kMaxRepair = 0x1d08;      // byte (0x41e716 disasm 0x41e76e)
constexpr size_t kRepairTicksU = 0x1d10;   // dword (0x41e650 disasm 0x41e668)
constexpr size_t kRepairGuard = 0x1d15;    // byte (0x41e716 disasm 0x41e75b)
constexpr size_t kSpecialDelay = 0x1d18;   // dword (0x422270.c:33)
constexpr size_t kMoraleMod = 0x1d1c;      // byte (0x41e420.c:16)
constexpr size_t kCarryChance = 0x1d1f;    // byte (0x41c070.c:35)
constexpr size_t kUseFixedStr = 0x1d20;    // byte (0x41e5d0.c:12)
constexpr size_t kProtDelay = 0x1d34;      // dword (0x41c070.c:23)
constexpr size_t kDefendTicks = 0x1d38;    // dword (0x41c270.c:16)
constexpr size_t kProtAirlift = 0x1d44;    // byte (0x41c070.c:44)
}  // namespace off

// ---- set-up ----
// The record of `side` from the mission's CAI_ block (0x44f8e0 / 0x8d5fb0): raw bytes, then +0x00 = side,
// +0x01 = ai_active, +0x03 = practice (our loaders decide who is an AI).
void init_record(GameWorld& w, uint8_t side, const AiSideConfig& cfg);
// ActivateAI 0x41b250 for every side whose +0x01 is set, in record order (0x8d7600.c:827-833).
void activate_all(GameWorld& w, const GameData& gd);
void orig_41b250_activate_ai(GameWorld& w, const GameData& gd, uint8_t side);

// ---- per tick ----
void orig_41b610_do_ai(GameWorld& w, const GameData& gd, AudioEngine* audio, uint8_t side);

// ---- exposed for the self-tests and step 8b ----
bool orig_41bea0_should_build_now(GameWorld& w, uint8_t side);
int orig_41b910_find_best_unit(GameWorld& w, const GameData& gd, uint8_t side);   // -1 = none
bool orig_41b850_can_build_unit(const GameWorld& w, const GameData& gd, uint8_t side, int type);
bool orig_4430d0_can_unit_be_built(const GameWorld& w, const GameData& gd, uint8_t side, int type, bool p3);
bool orig_442c20_exit_free(const GameWorld& w, const GameData& gd, uint8_t side, int type);
void orig_41bf00_do_repairs(GameWorld& w, const GameData& gd, uint8_t side);
void orig_8daac0_check_auto_berserk(GameWorld& w, const GameData& gd, uint8_t side);
int orig_41bdb0_get_best_unit(const GameWorld& w, const GameData& gd, uint8_t ai_side, uint8_t target_side,
                              uint8_t x, uint8_t y);   // index into mission.units, -1 = none
bool orig_423020_can_deploy_mcv_here(const GameWorld& w, uint8_t side, int x, int y);
uint32_t orig_421000_can_place_building(const GameWorld& w, const GameData& gd, uint8_t side, int type, int x, int y);

// The scoring of 0x41b910 for one candidate (disasm 0x41ba8e-0x41bb2d), exposed so that the self-test
// can compare it with a host double computation: returns the float bits of the score that is compared
// (not stored) and whether it would replace `best_bits`.
struct UnitScore {
    uint32_t score_f32 = 0;   // float(score) as stored into the best slot
    bool taken = false;       // fcom best; C0 (less or unordered)
    bool rolled = false;      // the sim_rand at disasm 0x41bae1 was drawn
};
UnitScore orig_41b910_score(uint32_t ratio_bits, uint32_t sum_ratio_bits, uint32_t cnt, uint32_t sum_cnt,
                            uint32_t rand_value, uint8_t jitter, uint32_t best_bits);

// x87 (precision control 53 bits, round to nearest) products used by ActivateAI, exposed for tests.
uint32_t x87_mul_int_f32_to_f32(int32_t v, uint32_t f32_bits);                       // fild; fmul float; fstp float
int32_t x87_ftol_i32_f32_i32(int32_t v, uint32_t f32_bits, int32_t m);              // ftol(v * f * m)
int32_t x87_ftol_u32_f32(uint32_t v, uint32_t f32_bits);                            // ftol((u64)v * f)
int32_t x87_ftol_u32_d64(uint32_t v, uint64_t d64_bits);                            // ftol((u64)v * d)
// DoIconBuild cost step (0x4467e0 disasm 0x44687c-0x4468a3, 0x446a18-0x446a38, 0x446c2e-0x446c51):
//   fild qword (u64)inc; fmul dword k; fimul dword cost; fst dword tmp; fadd dword acc; call __ftol
// tmp_f32 = the float stored by fst, ftol = low 32 bits of the chopped result.
struct X87CostStep { uint32_t tmp_f32; int32_t ftol; };
X87CostStep x87_build_cost_step(uint32_t inc, uint32_t k_f32, int32_t cost, uint32_t acc_f32);
uint32_t x87_add_f32(uint32_t a_f32, uint32_t b_f32);                               // fld a; fadd b; fstp
// Gruntmods float operators of the event system (roadmap 9c): 0x8fb670(a, b, op) and the size-3 branch of
// 0x8fb7a0 (jump tables 0x903794 / 0x9037b8, same operators): fld a; fld b; op; fstp dword. op 0 b, 1 a + b,
// 2 a - b, 3 a * b, 4 a * b / 100.0f, 5 a / b, 7 min (b > a ? a : b), 8 max (a <= b ? b : a), else +0.
uint32_t x87_f32_op(uint32_t a_f32, uint32_t b_f32, int32_t op);
uint32_t x87_i32_to_f32(int32_t v);                                                 // fild dword; fstp dword
// fild dword v; fsqrt; fistp dword with the rounding control set to chop (0x8f0e02-0x8f0e1e). A negative v
// gives the integer indefinite 0x80000000 (fsqrt of a negative is the invalid NaN).
int32_t x87_isqrt_chop(int32_t v);

// ---- military side (roadmap 8b), exposed for the self-tests and the other ports ----
// 0x41c920 disasm 0x41c94f-0x41c99e: the next +0xf18 from the jitter byte `pct`, the sim_rand value `r` and
// +0xf14: ftol(((u64)(u32)(pct - r % (2 pct))) * 0.01f + 1.0) * rate), low 32 bits.
uint32_t orig_41c920_timer(uint32_t pct, uint32_t r, int32_t rate);
void orig_41c920_do_attack_buildings(GameWorld& w, const GameData& gd, uint8_t side);
uint8_t orig_41cdf0_best_side_to_attack(GameWorld& w, const GameData& gd, uint8_t side);
uint8_t orig_41ce50_recalc_side_to_attack(GameWorld& w, const GameData& gd, uint8_t side);
void orig_41d070_monitor_groups(GameWorld& w, const GameData& gd, uint8_t side, uint8_t param);
void orig_41c3e0_group_new_units(GameWorld& w, const GameData& gd, uint8_t side, uint8_t grp, bool force);
bool orig_41ca60_splinter(GameWorld& w, const GameData& gd, uint8_t side, uint8_t from, uint8_t to, int32_t target);
int32_t orig_41c340_group_strength(const GameWorld& w, const GameData& gd, uint8_t side, uint8_t grp, uint8_t task);
int32_t orig_41cb70_unit_strength(const GameWorld& w, const GameData& gd, uint8_t side, const UnitEntity& u, uint8_t task);
bool orig_41e420_morale_check(const GameWorld& w, uint8_t side, uint8_t grp);
void orig_41c270_do_defence(GameWorld& w, const GameData& gd, uint8_t side);
void orig_41c070_do_protection(GameWorld& w, const GameData& gd, uint8_t side);
void orig_4214a0_do_defend_checks(GameWorld& w, const GameData& gd, uint8_t side);
void orig_41e650_do_repair_units(GameWorld& w, const GameData& gd, uint8_t side, uint8_t ga, uint8_t gb);
void orig_420500_do_attack_approachers(GameWorld& w, const GameData& gd, uint8_t side);
void orig_422270_do_special_weapons(GameWorld& w, const GameData& gd, uint8_t side);
bool orig_41f670_stop_start(GameWorld& w, const GameData& gd, uint8_t side, uint8_t grp, uint8_t mod, bool p3);
// 0x420480 FindGroupForDelivery(record), called by the carrier's unload end (0x497b90.c:1307-1322).
uint8_t orig_420480_find_group_for_delivery(GameWorld& w, uint8_t side, uint8_t rec);
// 0x497b90.c:1307-1322: an AI side marks the group of a finished delivery (+0x4c |= 1, +0x53 = deploy byte).
void orig_497b90_delivery_done(GameWorld& w, uint8_t side, uint8_t rec);
// 0x4235e0 TakeOver (LetAITakeOver, after ActivateAI): armed units outside the base rectangle go in
// task 0xe groups of 20.
void orig_4235e0_take_over(GameWorld& w, const GameData& gd, uint8_t side);

bool orig_46e3f0_base_position(const GameWorld& w, const GameData& gd, uint8_t side, uint8_t* x, uint8_t* y);
// 0x46be50 / 0x46bff0 base rectangle as stored into CSide +0x262e8 y0, +0x262e9 y1, +0x262ea x0, +0x262eb x1
void orig_46be50_base_rect(const GameWorld& w, const GameData& gd, uint8_t side, std::array<uint8_t, 4>& out);

}  // namespace origai
}  // namespace d2k
