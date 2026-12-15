// orig_production.cpp — DoIconBuild 0x4467e0, 0x4466e0, GetUnitBuildPos 0x442c20 and the build speed /
// cost helpers (see orig_production.h). Evidence: the .c line numbers of re/decompiled/functions and the
// disassembly addresses written next to each line.
#include "game/orig_production.h"

#include "game/orig_ai.h"
#include "game/orig_air.h"
#include "game/orig_building.h"
#include "game/orig_events.h"
#include "game/orig_orders.h"
#include "game/world.h"

#include <algorithm>
#include <vector>

namespace d2k {
namespace origprod {

namespace {

inline bool special_beh(uint8_t b) { return b == 9 || b == 4 || b == 12 || b == 10; }   // DAT_0077e27d (+0x2d)

inline uint8_t unit_beh(const GameData& gd, int type) {
    return (type >= 0 && static_cast<size_t>(type) < gd.units.size()) ? gd.units[static_cast<size_t>(type)].behavior : 0;
}

inline uint8_t special(const GameData& gd, int i) { return gd.special_indices.raw[i]; }   // DAT_006d60d8 + i

// the power percentage CSide +0x245b0 (0x44aae0)
inline uint32_t power_pct(const GameWorld& w, uint8_t side) { return static_cast<uint32_t>(w.power_percent(side)); }

// 0x442a00.c:44-63 / 0x442b10.c:22-33: 0 -> 100 -> 150 -> 200 per matching building, then stays
inline uint32_t step_count(uint32_t v) {
    if (v == 0) return 100;
    if (v == 100) return 0x96;
    if (v == 0x96) return 200;
    return v;
}
// 0x442a00.c:46-55 / 0x442b10.c:34-43
inline uint32_t power_shift(uint32_t v, uint32_t pwr) {
    if (pwr < 10) return v >> 3;
    if (pwr < 0x32) return v >> 2;
    if (pwr < 100) return v >> 1;
    return v;
}

// CSide +0x26098 + 2 * slot -> index into mission.buildings ([bridge] the slot holds the building id;
// origbldg::primary_building also covers buildings not yet given their 0x4563ef fields)
int primary_index(const GameWorld& w, const GameData& gd, uint8_t side, int slot) {
    static constexpr uint8_t kBeh[11] = {2, 7, 8, 9, 10, 11, 12, 13, 0x13, 0x11, 0x12};   // origbldg::primary_slot_for_behaviour
    if (slot < 0 || slot > 10) return -1;
    return origbldg::primary_building(w, gd, side, kBeh[slot]);
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// Speeds and costs
// ---------------------------------------------------------------------------------------------
uint32_t orig_8d76d0_speed_pct(const GameWorld& w, const GameData& gd, uint8_t side) {
    side &= 7u;
    uint8_t c;
    if (!w.is_multiplayer) {                                          // 0x8d76d0.c:19 DAT_007984c4 == 0
        if (side != w.player_side()) return 100;                      // .c:20-22
        c = static_cast<uint8_t>(w.difficulty);                       // .c:23 DAT_004e8bf0
    } else {
        c = w.side_handicap[side];                                    // .c:26 DAT_006b922e + side * 0x3c
    }
    if (c == 0) return static_cast<uint32_t>(gd.vars.build_speed_percentage_easy);   // .c:28 DAT_00986118
    if (c == 2) return static_cast<uint32_t>(gd.vars.build_speed_percentage_hard);   // .c:30-32 DAT_00986114
    return 100;                                                       // .c:33
}

uint32_t orig_442b10_bldg_speed(const GameWorld& w, const GameData& gd, uint8_t side) {
    side &= 7u;
    uint32_t v = 0;
    for (const auto& b : w.mission.buildings) {                       // 0x442b10.c:21 side list +0x10
        if (!b.alive || (b.side & 7u) != side || b.type >= gd.buildings.size()) continue;
        if (gd.buildings[b.type].behavior == 2) v = step_count(v);    // .c:22 template +0x5c == 2
    }
    v = power_shift(v, power_pct(w, side));                           // .c:34-43
    return (orig_8d76d0_speed_pct(w, gd, side) * v) / 100u;          // .c:44-45 (unsigned)
}

uint32_t orig_442a00_unit_speed(const GameWorld& w, const GameData& gd, int type, uint8_t side) {
    side &= 7u;
    type &= 0xff;                                                     // 0x442a00.c:25 param_1 & 0xff
    if (static_cast<size_t>(type) >= gd.units.size()) return 0;
    const auto& ut = gd.units[static_cast<size_t>(type)];
    const uint8_t beh = ut.behavior;
    uint32_t v = 0;
    if (beh == 9 || beh == 4 || beh == 12) {                          // .c:26
        v = 100;                                                      // LAB: uVar6 = 100
    } else if (beh == 10) {                                           // .c:63
        v = (power_pct(w, side) < 100) ? 0u : 100u;
    } else {
        const int8_t g = static_cast<int8_t>(ut.prereq1_bldg_grp & 0xff);   // .c:28 (char) template +0x28
        int8_t g2 = g;
        if (static_cast<uint8_t>(g) == special(gd, 6)) g2 = static_cast<int8_t>(special(gd, 5));   // .c:30-32 DAT_006d60de -> DAT_006d60dd
        for (const auto& b : w.mission.buildings) {                   // .c:33 side list
            if (!b.alive || (b.side & 7u) != side || b.type >= gd.buildings.size()) continue;
            const int8_t bg = static_cast<int8_t>(gd.buildings[b.type].building_group);   // template +0x88
            if (bg == g || bg == g2) v = step_count(v);               // .c:34-45
        }
        v = power_shift(v, power_pct(w, side));                       // .c:46-55
    }
    return (orig_8d76d0_speed_pct(w, gd, side) * v) / 100u;          // .c:68-69 LAB_00442a4d
}

int32_t orig_8dc460_bldg_speed(GameWorld& w, const GameData& gd, AudioEngine* audio, uint8_t side) {
    const int32_t v = static_cast<int32_t>(orig_442b10_bldg_speed(w, gd, side));   // 0x8dc460.c:17
    return origevents::orig_8e71a0_hook(w, gd, audio, 0xe, 2, v, side, 0, 0, 0);    // .c:18
}

int32_t orig_8dc400_unit_speed(GameWorld& w, const GameData& gd, AudioEngine* audio, int type, uint8_t side) {
    const int32_t v = static_cast<int32_t>(orig_442a00_unit_speed(w, gd, type, side));   // 0x8dc400.c:17
    return origevents::orig_8e71a0_hook(w, gd, audio, 0xd, 3, v, side, type & 0xff, 0, 0);   // .c:18
}

int32_t orig_8dc4b0_unit_cost(GameWorld& w, const GameData& gd, AudioEngine* audio, int type, uint8_t side) {
    if (type < 0 || static_cast<size_t>(type) >= gd.units.size()) return 0;
    const uint32_t c = static_cast<uint32_t>(gd.units[static_cast<size_t>(type)].cost);   // 0x8dc4b0.c:19 +0x1c
    const uint32_t pct = static_cast<uint32_t>(w.cost_percent_for_side(side, gd));        // .c:20 0x4429b0
    return origevents::orig_8e71a0_hook(w, gd, audio, 0xf, 3, static_cast<int32_t>((c * pct) / 100u), type, side, 0, 0);
}

int32_t orig_8dc520_bldg_cost(GameWorld& w, const GameData& gd, AudioEngine* audio, int type, int level, uint8_t side) {
    if (type < 0 || static_cast<size_t>(type) >= gd.buildings.size() || level < 0 || level > 3) return 0;
    const uint32_t c = static_cast<uint32_t>(gd.buildings[static_cast<size_t>(type)].costs[static_cast<size_t>(level)]);   // .c:19 +0x1c + level * 4
    const uint32_t pct = static_cast<uint32_t>(w.cost_percent_for_side(side, gd));
    return origevents::orig_8e71a0_hook(w, gd, audio, 0x10, 4, static_cast<int32_t>((c * pct) / 100u), type, level, side, 0);
}

bool orig_46c720_spend(SideEconomy& ec, int32_t amount) {
    const int32_t sd = ec.spice_drip, sp = ec.spice;                  // 0x46c720.c:19-20
    if (ec.cash + sd + ec.cash_drip + sp < amount) return false;      // .c:22-24
    if (amount < sd + sp) {                                           // .c:25-28
        ec.spice_drip = sd - amount;
        return true;
    }
    ec.cash_drip -= amount - (sd + sp);                               // .c:29-31
    ec.spice_drip = -sp;
    return true;
}

int orig_46c450_my_building(const GameWorld& w, const GameData& gd, uint8_t side, int group) {
    if ((group & 0xff) == 0xff) return 0;                             // 0x46c450.c:20-22
    // .c:39-51: the last template of the group with the house bit, else the first of the group
    const uint8_t house = w.mission.side_house[side & 7u] & 7u;
    const uint8_t hbit = static_cast<uint8_t>(1u << (house & 0x1fu));
    int r = -1;
    for (size_t i = 0; i < gd.buildings.size(); ++i) {
        const auto& bt = gd.buildings[i];
        if (bt.building_group != static_cast<uint8_t>(group)) continue;
        if ((bt.side_mask & hbit) != 0 || r == -1) r = static_cast<int>(i);
    }
    return r < 0 ? 0xff : (r & 0xff);                                 // .c:52-56 (logged when none)
}

bool orig_4431d0_can_upgrade(const GameWorld& w, const GameData& gd, uint8_t side, int group) {
    side &= 7u;
    if (group < 0) return false;                                      // 0x4431d0.c:22-24
    bool owns = false;                                                // .c:26 +0x245c1 + group
    for (const auto& b : w.mission.buildings) {
        if (b.alive && (b.side & 7u) == side && b.type < gd.buildings.size() &&
            gd.buildings[b.type].building_group == static_cast<uint8_t>(group)) { owns = true; break; }
    }
    if (!owns) return false;
    const uint32_t lvl = w.economy[side].group_upgrade_level[static_cast<size_t>(group) % 24u];   // .c:29 +0x24544
    if (lvl >= 3) return false;                                       // .c:30 / .c:36
    const int t = orig_46c450_my_building(w, gd, side, group);        // .c:31
    if (t < 0 || static_cast<size_t>(t) >= gd.buildings.size()) return false;
    return gd.buildings[static_cast<size_t>(t)].tech_levels[1 + lvl] <= w.mission.side_tech[side];   // .c:33-34 +0x11 + lvl vs DAT_006b87c8
}

// ---------------------------------------------------------------------------------------------
// 0x442c20 GetUnitBuildPos
// ---------------------------------------------------------------------------------------------
BuildPos exit_of_building(const GameWorld& w, const GameData& gd, int bi) {
    BuildPos r;
    if (bi < 0 || static_cast<size_t>(bi) >= w.mission.buildings.size()) return r;
    const auto& b = w.mission.buildings[static_cast<size_t>(bi)];
    if (b.type >= gd.buildings.size()) return r;
    const auto& bt = gd.buildings[b.type];
    // 0x442c20.c:72-79: cx = x / 32, cy = (y - template +0x86) / 32 (= the building's square), then
    // byte sums with the template bytes +0x60..+0x63
    const uint8_t cx = static_cast<uint8_t>(b.tile_x), cy = static_cast<uint8_t>(b.tile_y);
    r.bldg = bi;
    r.x = static_cast<uint8_t>(static_cast<uint8_t>(bt.raw_60[0]) + cx);
    r.y = static_cast<uint8_t>(static_cast<uint8_t>(bt.raw_60[1]) + cy);
    r.tx = static_cast<uint8_t>(static_cast<uint8_t>(bt.raw_60[2]) + cx);
    r.ty = static_cast<uint8_t>(static_cast<uint8_t>(bt.raw_60[3]) + cy);
    return r;
}

BuildPos orig_442c20_build_pos(const GameWorld& w, const GameData& gd, int type, uint8_t side, bool check_exit) {
    side &= 7u;
    type &= 0xff;                                                     // 0x442c20.c:26
    BuildPos none;
    if (static_cast<size_t>(type) >= gd.units.size()) return none;
    const auto& ut = gd.units[static_cast<size_t>(type)];
    const uint32_t grp = static_cast<uint32_t>(ut.prereq1_bldg_grp);  // .c:27 (uint) template +0x28
    auto sp = [&](int i) { return static_cast<uint32_t>(special(gd, i)); };
    // .c:29-63: the primary slot(s) of the producer group, in the original's fall-back order
    int slots[3] = {-1, -1, -1};
    if (grp == sp(3)) slots[0] = 1;                                   // DAT_006d60db  +0x2609a
    else if (grp == sp(4)) slots[0] = 2;                              // DAT_006d60dc  +0x2609c
    else if (grp == sp(5) || grp == sp(6)) { slots[0] = 3; slots[1] = 4; }   // +0x2609e, +0x260a0
    else if (grp == sp(2)) slots[0] = 6;                              // DAT_006d60da  +0x260a4
    else if (grp == sp(1)) slots[0] = 5;                              // DAT_006d60d9  +0x260a2
    else if (grp == sp(10)) { slots[0] = 8; slots[1] = 9; slots[2] = 10; }   // DAT_006d60e2 +0x260a8, a, c
    else if (grp == sp(11)) { slots[0] = 9; slots[1] = 8; slots[2] = 10; }   // DAT_006d60e3 +0x260aa, 8, c
    else if (grp == sp(12)) { slots[0] = 10; slots[1] = 9; slots[2] = 8; }   // DAT_006d60e4 +0x260ac, a, 8
    else return none;                                                 // .c:58-61 "Unit expects to arrive from unknown"
    int bi = -1;
    for (int k : slots) {
        if (k < 0) break;
        bi = primary_index(w, gd, side, k);                           // slot != 0xffff
        if (bi >= 0) break;
    }
    if (bi < 0) return none;                                          // .c:64-66 LAB_00442d8d (no list scan)
    auto exit_ok = [&](const BuildPos& p) -> bool {                   // .c:80 / .c:110 tile bits & 1000
        if (!check_exit) return true;
        // [GAP] an exit outside the map reads past the tile array in the original; here it counts as taken
        if (!w.mission.in_bounds(p.x, p.y)) return false;
        return (w.mission.at(p.x, p.y).oflags & 1000u) == 0;
    };
    auto mask_ok = [&](const BuildingEntity& b) -> bool {             // .c:69 / .c:93 +0x2c & template +0x04
        return b.type < gd.buildings.size() && (ut.build_side_mask & gd.buildings[b.type].side_mask) != 0;
    };
    {
        const auto& b = w.mission.buildings[static_cast<size_t>(bi)];
        if (mask_ok(b)) {
            const BuildPos p = exit_of_building(w, gd, bi);
            if (exit_ok(p)) return p;                                 // .c:77-85
        }
    }
    for (size_t i = 0; i < w.mission.buildings.size(); ++i) {         // .c:87-115 side list +0x10, in order
        const auto& b = w.mission.buildings[i];
        if (!b.alive || (b.side & 7u) != side || b.type >= gd.buildings.size()) continue;
        if (static_cast<uint32_t>(gd.buildings[b.type].building_group) != grp || !mask_ok(b)) continue;   // .c:92-93
        const BuildPos p = exit_of_building(w, gd, static_cast<int>(i));
        if (exit_ok(p)) return p;
    }
    return none;
}

// ---------------------------------------------------------------------------------------------
// 0x4466e0
// ---------------------------------------------------------------------------------------------
void orig_4466e0_special_picks(GameWorld& w, const GameData& gd, AudioEngine* audio) {
    for (uint8_t s = 0; s < 8; ++s) {                                 // 0x4466e0.c:20-43 DAT_00798628 sides
        const std::vector<int> icons = w.side_buildable_units(s, gd); // .c:24-27 +0x261ac / +0x261b4
        for (int t : icons) {
            if (t == -1) continue;
            if (special_beh(unit_beh(gd, t))) origorders::orig_455510_unit_pick(w, gd, audio, s, t);   // .c:28-33
        }
    }
}

// ---------------------------------------------------------------------------------------------
// 0x4467e0 DoIconBuild
// ---------------------------------------------------------------------------------------------
namespace {

void local_voice(GameWorld& w, uint8_t side, const char* v, AudioEngine* audio) {
    if (side == w.player_side()) w.play_eva_voice(v, audio);          // FUN_0048dd90 x3 + 0x46f900 (presentation)
}

// [presentation] the viewer mirrors of the special slots and the targeting modes they gate
void refresh_special_mirrors(GameWorld& w, const GameData& gd) {
    const uint8_t ps = w.player_side();
    for (uint8_t s = 0; s < 8; ++s) {
        auto& ec = w.economy[s];
        int air = 0, sup = 0;
        bool has_air = false, has_sup = false;
        for (const auto& q : ec.unit_queues) {
            if (q.building_type < 0) continue;
            const uint8_t b = unit_beh(gd, q.building_type);
            if (b == 9) { has_air = true; air = std::max(air, static_cast<int>(static_cast<uint16_t>(q.progress))); }
            else if (b == 10 || b == 4 || b == 12) { has_sup = true; sup = std::max(sup, static_cast<int>(static_cast<uint16_t>(q.progress))); }
        }
        ec.ai_airstrike_charge = air;
        ec.ai_superweapon_charge = sup;
        if (s == ps) {
            w.airstrike_charge = air;
            w.superweapon_charge = sup;
            if (!has_air) w.airstrike_targeting = false;
            if (!has_sup) w.superweapon_targeting = false;
        }
    }
}

}  // namespace

void orig_4467e0_do_icon_build(GameWorld& w, const GameData& gd, AudioEngine* audio) {
    const uint8_t ps = w.player_side();
    for (uint8_t s = 0; s < 8; ++s) {                                 // disasm 0x4467e3-0x4467fc / 0x446cf3-0x446d02
        SideEconomy& ec = w.economy[s];

        // ---- building slot, 0x4467e0.c:48-78 (disasm 0x44680b-0x446967) ----
        {
            ProductionQueue& q = ec.bldg_queue;
            if (static_cast<int16_t>(q.building_type) >= 0 && static_cast<uint16_t>(q.progress) < kDone && !q.paused) {
                const uint32_t spd = static_cast<uint32_t>(orig_8dc460_bldg_speed(w, gd, audio, s));   // disasm 0x44683d
                const uint32_t tspd = static_cast<uint32_t>(
                    gd.buildings[static_cast<size_t>(q.building_type)].build_speeds[0]);   // +0x6dc56c = template +0x2c
                const uint32_t inc = (tspd * spd) / 100u;             // disasm 0x446860-0x44686c imul; mul 0x51eb851f; shr 5
                const int32_t cost = orig_8dc520_bldg_cost(w, gd, audio, q.building_type, 0, s);   // 0x44686f 0x442be0(type, 0, side)
                const origai::X87CostStep st = origai::x87_build_cost_step(inc, kInvProgressF32, cost, q.paid_f32);   // 0x44687c-0x4468a3
                int32_t delta = st.ftol - q.cost_paid;                // 0x4468b3-0x4468bb
                if (inc + static_cast<uint16_t>(q.progress) >= 0x5a00u) delta = cost - q.cost_paid;   // 0x4468bd-0x4468cb
                if (orig_46c720_spend(ec, delta)) {                   // 0x4468d5 "DoIconBuild_BuildingBuilt"
                    const uint16_t np = static_cast<uint16_t>(static_cast<uint16_t>(q.progress) + inc);   // 0x4468f9 (16-bit)
                    q.cost_paid += delta;                             // 0x4468fb-0x446902
                    q.paid_f32 = origai::x87_add_f32(st.tmp_f32, q.paid_f32);   // 0x4468e2-0x446908
                    q.prev_progress = static_cast<uint16_t>(q.progress);   // 0x44690e
                    q.progress = np;                                  // 0x446915
                    if (np >= 0x5a00u) {                              // 0x44691c
                        q.progress = kDone;                           // 0x446920
                        if (s == ps) {                                // 0x446929-0x446962 BUILDREADY (presentation)
                            w.play_eva_voice("BDRDY", audio);
                        }
                    }
                }
            }
        }

        // ---- 10 unit slots, 0x4467e0.c:79-189 (disasm 0x44696a-0x446b35, 0x446ead.., 0x446fa6.., 0x447086..) ----
        for (int k = 0; k < 10; ++k) {
            ProductionQueue& q = ec.unit_queues[static_cast<size_t>(k)];
            if (static_cast<int16_t>(q.building_type) < 0) continue; // 0x446978
            const int type = q.building_type & 0xff;                  // (char)*psVar7
            const BuildPos fac = orig_442c20_build_pos(w, gd, type, s, false);   // .c:83-84 (..., 0)
            if (fac.bldg < 0) {                                       // .c:85-87 no producer: slot dropped (no refund)
                q.building_type = -1;
                continue;
            }
            BuildingEntity& fb = w.mission.buildings[static_cast<size_t>(fac.bldg)];
            const uint8_t beh = unit_beh(gd, type);
            if (q.paused) {                                           // .c:88 / .c:182-185 LAB_00447086
                fb.bflags &= ~origbldg::kFAnim2Loop;
                continue;
            }
            if (static_cast<uint16_t>(q.progress) < kDone) {         // .c:89
                if (beh != 10) fb.bflags |= origbldg::kFAnim2Loop;    // .c:90-92 +0x28 |= 0x10
                const uint32_t spd = static_cast<uint32_t>(orig_8dc400_unit_speed(w, gd, audio, type, s));   // .c:93
                const uint32_t inc = (static_cast<uint32_t>(gd.units[static_cast<size_t>(type)].build_speed) * spd) / 100u;   // .c:94 +0x20
                const int32_t cost = orig_8dc4b0_unit_cost(w, gd, audio, type, s);   // .c:95 0x442bb0
                const origai::X87CostStep st = origai::x87_build_cost_step(inc, kInvProgressF32, cost, q.paid_f32);   // disasm 0x446a18-0x446a38
                int32_t delta = st.ftol - q.cost_paid;                // .c:102
                if (inc + static_cast<uint16_t>(q.progress) >= 0x5a00u) delta = cost - q.cost_paid;   // .c:103-105
                if (!orig_46c720_spend(ec, delta)) continue;          // .c:106 "DoIconBuild_UnitBuilt"
                q.paid_f32 = origai::x87_add_f32(st.tmp_f32, q.paid_f32);   // .c:108 disasm 0x446a71-0x446a78
                q.cost_paid += delta;                                 // .c:109
                q.prev_progress = static_cast<uint16_t>(q.progress);  // .c:110
                q.progress = static_cast<uint16_t>(static_cast<uint16_t>(q.progress) + inc);   // .c:111 (16-bit add)
                if (static_cast<uint16_t>(q.progress) < 0x5a00u) continue;   // .c:112
                q.progress = kDone;                                   // .c:113
                if (beh == 9) {                                       // .c:115-123 AirStrikeReady (presentation)
                    if (s == ps) {
                        const std::string msg = gd.get_text("AirStrikeReady");
                        w.add_hud_message(msg.empty() ? "Air Strike Ready" : msg, 400);   // .c:116-121: text only
                    }
                    continue;
                }
                if (beh == 4 || beh == 12) {                          // .c:124-135 SaboteurReady / FremenReady
                    if (s == ps) {
                        const char* key = (beh == 4) ? "SaboteurReady" : "FremenReady";
                        const std::string msg = gd.get_text(key);
                        w.add_hud_message(msg.empty() ? (beh == 4 ? "Saboteur Ready" : "Fremen Ready") : msg, 400);
                    }
                    continue;
                }
                if (beh == 10) {                                      // .c:136-143 DEATHREADY
                    local_voice(w, s, "DHRDY", audio);
                    continue;
                }
                // .c:144-158: the unit leaves at once when an exit is free
                const BuildPos p = orig_442c20_build_pos(w, gd, type, s, true);
                if (p.bldg >= 0) {
                    origair::orig_455870_add_unit(w, gd, s, static_cast<uint8_t>(type), p.x, p.y, p.tx, p.ty, 0, 0);   // .c:148
                    q.building_type = -1;                             // .c:149
                    local_voice(w, s, "UNRDY", audio);                // .c:150-155 UNITREADY
                }
                w.mission.buildings[static_cast<size_t>(fac.bldg)].bflags &= ~origbldg::kFAnim2Loop;   // .c:157
                continue;
            }
            if (static_cast<uint16_t>(q.progress) != kDone) {         // .c:163 (> 0x5a00 cannot happen) -> LAB_00447086
                fb.bflags &= ~origbldg::kFAnim2Loop;
                continue;
            }
            // .c:164-179: done earlier (exit was taken); specials wait for order 0x30
            if (special_beh(beh)) continue;
            const BuildPos p = orig_442c20_build_pos(w, gd, type, s, true);
            if (p.bldg >= 0) {
                origair::orig_455870_add_unit(w, gd, s, static_cast<uint8_t>(type), p.x, p.y, p.tx, p.ty, 0, 0);   // .c:171
                q.building_type = -1;                                 // .c:172
                local_voice(w, s, "UNRDY", audio);                    // .c:173-178
            }
        }

        // ---- upgrade slot +0x265f8, Gruntmods 0x8fc8e0 -> 0x446b6c (disasm 0x446b3b-0x446cee) ----
        if (ec.upgrading_group >= 0) {                                // 0x446b45 jl
            const int g = ec.upgrading_group;                         // [bridge] group kept instead of the type
            const uint8_t lvl = ec.group_upgrade_level[static_cast<size_t>(g) % 24u];   // +0x24544 + group
            const int t = orig_46c450_my_building(w, gd, s, g);       // the type 0x457350.c:30-32 stored
            if (!orig_4431d0_can_upgrade(w, gd, s, g)) {              // 0x8fc8e5 0x4431d0(side, group); 0x446b6c jne
                const uint32_t c = static_cast<uint32_t>(orig_8dc520_bldg_cost(w, gd, audio, t, lvl + 1, s));   // 0x446b7b
                w.refund_money(s, static_cast<int32_t>((static_cast<uint32_t>(static_cast<uint16_t>(ec.upgrade_progress)) * c) / 0x5a00u), gd);   // 0x446b85-0x446ba2 0x8d5e10
                ec.upgrading_group = -1;                              // 0x446ba7 +0x265f8 = 0xffff
                ec.upgrade_bldg_id = 0;
                if (s == ps) w.upgrade_paused = false;
            } else if (static_cast<uint16_t>(ec.upgrade_progress) < kDone && !ec.upgrade_paused) {   // 0x446bb5-0x446bcc
                const int t2 = orig_46c450_my_building(w, gd, s, g);  // 0x446be2
                const uint32_t inc = (t2 >= 0 && static_cast<size_t>(t2) < gd.buildings.size() && lvl < 3)
                                         ? static_cast<uint32_t>(gd.buildings[static_cast<size_t>(t2)].build_speeds[1 + lvl])
                                         : 0u;                        // 0x446c01 +0x6dc570 + lvl * 4 (raw, no speed factor)
                const int32_t cost = orig_8dc520_bldg_cost(w, gd, audio, t2, lvl + 1, s);   // 0x446c19 0x442be0(type, lvl + 1, side)
                const origai::X87CostStep st = origai::x87_build_cost_step(inc, kInvProgressF32, cost, ec.upgrade_paid_f32);   // 0x446c2e-0x446c51
                int32_t delta = st.ftol - ec.upgrade_cost_paid;       // 0x446c63-0x446c6d
                if (inc + static_cast<uint16_t>(ec.upgrade_progress) >= 0x5a00u) delta = cost - ec.upgrade_cost_paid;   // 0x446c6b-0x446c7b
                if (orig_46c720_spend(ec, delta)) {                   // 0x446c85 "DoIconBuild_BuildingUpgraded"
                    ec.upgrade_prev_progress = static_cast<uint16_t>(ec.upgrade_progress);   // 0x446caf
                    const uint16_t np = static_cast<uint16_t>(static_cast<uint16_t>(ec.upgrade_progress) + inc);   // 0x446cb6 (16-bit)
                    ec.upgrade_paid_f32 = origai::x87_add_f32(st.tmp_f32, ec.upgrade_paid_f32);   // 0x446c8e-0x446cbe
                    ec.upgrade_cost_paid += static_cast<int32_t>(static_cast<uint32_t>(delta) & 0xffffu);   // 0x446ca9 and esi, 0xffff
                    ec.upgrade_progress = np;                         // 0x446cca
                    if (np >= 0x5a00u) {                              // 0x446cd1
                        const size_t gi = static_cast<size_t>(g) % 24u;
                        ec.group_upgrade_level[gi] = static_cast<uint8_t>(ec.group_upgrade_level[gi] + 1);   // 0x446cd3-0x446cde
                        ec.upgrading_group = -1;                      // 0x446ce5
                        ec.upgrade_bldg_id = 0;
                        if (s == ps) w.upgrade_paused = false;
                        const size_t pu = (s == ps) ? w.buildable_units.size() : 0;
                        const size_t pb = (s == ps) ? w.buildable_buildings.size() : 0;
                        w.validate_side_queues_and_prereqs(s, gd);    // 0x446cee 0x46be50
                        if (s == ps) {                                // [presentation]
                            w.refresh_viewer_sidebar_lists(gd);
                            (void)pu; (void)pb;   // NEWOPTIONS comes from the tail below (0x446b6c.c:98-108)
                        }
                    }
                }
            }
        }
    }

    // ---- local side tail, 0x4467e0.c:200-238 = 0x446b6c.c:98-135 (presentation)
    {
        // .c:98-108: a longer building or unit icon list than last time (+0x261b0 / +0x260b8) -> H/O/S_NEWOPTIONS
        // (forced); then the counts are kept. Mission start and load set them to the current counts.
        const size_t nb = w.buildable_buildings.size(), nu = w.buildable_units.size();
        if (audio && w.icon_prev_bldgs != SIZE_MAX && (nb > w.icon_prev_bldgs || nu > w.icon_prev_units)) w.play_eva_voice("NEWOP", audio);
        w.icon_prev_bldgs = nb;
        w.icon_prev_units = nu;
        SideEconomy& ec = w.economy[ps];
        // .c:107-113: power percent +0x245b0 < 100 and generated power +0x245a8 != 0 -> H/O/S_LOWPOWER, every
        // tick, forced, cooldown 2000
        if (audio && w.power_percent(ps) < 100 && ec.power_generated != 0) w.play_eva_voice("POWER", audio);
        // .c:114-120: storage +0x24258 < spice +0x24254 + 100 (unsigned) and a refinery-group building
        // (+0x245c1 + DAT_006d60df) -> H/O/S_SILOSNEEDED, forced, cooldown 2000
        if (audio) {
            const uint8_t ref_grp = special(gd, 7);
            bool has_ref = false;
            for (const auto& b : w.mission.buildings) {
                if (b.alive && (b.side & 7u) == ps && b.type < gd.buildings.size() &&
                    gd.buildings[b.type].building_group == ref_grp) { has_ref = true; break; }
            }
            const uint32_t cap = static_cast<uint32_t>(w.get_storage_capacity(ps, gd));
            if (has_ref && cap < static_cast<uint32_t>(ec.spice) + 100u) w.play_eva_voice("SILOS", audio);
        }
        const uint32_t m = static_cast<uint32_t>(ec.cash) + static_cast<uint32_t>(ec.spice);   // .c:224 +0x2425c + +0x24254
        if (m == 0) {
            if (!ec.low_money_latched) {                              // .c:226-232 DAT_00516480
                ec.low_money_latched = true;
                w.play_eva_voice("MONEY", audio, 2000);               // 0x446b6c.c:126 (forced, cooldown 2000)
            }
        } else if (99 < m) {
            ec.low_money_latched = false;                             // .c:235-236
        }
    }
    if (w.pending_eva_prep) {                                         // [presentation] 0x46bff0 DEATHPREPPING
        w.pending_eva_prep = false;
        w.play_eva_voice("PREP", audio);
    }
    refresh_special_mirrors(w, gd);
}

// ---------------------------------------------------------------------------------------------
// Conditions 27 / 28
// ---------------------------------------------------------------------------------------------
uint8_t orig_8e8200_cond27(const GameWorld& w, const GameData& gd, uint8_t side, bool b1a, bool b1b, int32_t arg0) {
    const auto& q = w.economy[side & 7u].bldg_queue;
    int32_t g = -1;                                                   // 0x8e8200.c:20-23
    if (static_cast<int16_t>(q.building_type) != -1 && q.building_type >= 0 &&
        static_cast<size_t>(q.building_type) < gd.buildings.size()) {
        g = static_cast<int8_t>(gd.buildings[static_cast<size_t>(q.building_type)].building_group);   // (char) +0x88
    }
    uint8_t r = 1;                                                    // .c:24-27
    if (g != arg0) r = static_cast<uint8_t>((g != -1) && b1b);
    if (static_cast<uint16_t>(q.progress) == kDone) return r;         // .c:28-30
    return static_cast<uint8_t>((b1a ? 0 : 1) & r);                   // .c:31
}

uint8_t orig_8e8280_cond28(const GameWorld& w, const GameData& gd, uint8_t side, bool b1a, bool b1b, int32_t arg1,
                           int32_t arg0) {
    const auto& qs = w.economy[side & 7u].unit_queues;
    auto res = [&](const ProductionQueue& q) -> uint8_t {             // uVar3 = progress == 0x5a00 ? 1 : param_2 ^ 1
        return static_cast<uint8_t>(static_cast<uint16_t>(q.progress) == kDone ? 1 : (b1a ? 0 : 1));
    };
    auto empty = [](const ProductionQueue& q) { return static_cast<int16_t>(q.building_type) == -1; };
    auto ugrp = [&](const ProductionQueue& q) -> int32_t {            // (char) template +0x01
        const int t = q.building_type & 0xff;
        return static_cast<size_t>(t) < gd.units.size() ? static_cast<int8_t>(gd.units[static_cast<size_t>(t)].unit_group) : -1;
    };
    auto pgrp = [&](const ProductionQueue& q) -> int32_t {            // template +0x28 (int)
        const int t = q.building_type & 0xff;
        return static_cast<size_t>(t) < gd.units.size() ? gd.units[static_cast<size_t>(t)].prereq1_bldg_grp : -1;
    };
    if (arg1 != 0 && b1b) {                                           // 0x8e8280.c (param_4 != 0, param_3 != 0)
        const int idx = (arg1 < 7) ? arg1 : arg1 + 3;                 // .c:22-26
        const int32_t want = (idx >= 0 && idx < 86) ? static_cast<int8_t>(special(gd, idx)) : -1;   // (char) DAT_006d60d8[idx]
        for (const auto& q : qs) {
            if (empty(q)) continue;
            if (want == pgrp(q)) return res(q);
        }
        return 0;
    }
    if (arg1 == 0 && b1b) {                                           // .c (param_4 == 0, param_3 != 0): first busy slot
        for (const auto& q : qs) {
            if (!empty(q)) return res(q);
        }
        return 0;
    }
    for (const auto& q : qs) {                                        // param_3 == 0: unit group == arg0
        if (empty(q)) continue;
        if (ugrp(q) == arg0) return res(q);
    }
    return 0;
}

int find_unit_slot(const SideEconomy& ec, int type) {
    for (size_t k = 0; k < ec.unit_queues.size(); ++k)
        if (ec.unit_queues[k].building_type == type) return static_cast<int>(k);
    return -1;
}

}  // namespace origprod
}  // namespace d2k
