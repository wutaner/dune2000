// orig_orders.cpp — ProcessOrder 0x457810 and its helpers, line by line (roadmap step 7).
// Line numbers "<addr>.c:N" are file line numbers in re/decompiled/functions/<addr>.c.
#include "game/orig_orders.h"

#include "game/orig_production.h"

#include "game/orig_ai.h"

#include <algorithm>
#include <array>
#include <string>

#include "game/orig_air.h"
#include "game/orig_building.h"
#include "game/orig_combat.h"
#include "game/orig_map.h"
#include "game/orig_move.h"
#include "game/orig_path.h"
#include "game/orig_states.h"
#include "game/world.h"

namespace d2k {
namespace origorders {

namespace {

constexpr uint16_t kProgressDone = 0x5a00;

inline UnitEntity& U(GameWorld& w, int i) { return w.mission.units[static_cast<size_t>(i)]; }
inline BuildingEntity& B(GameWorld& w, int i) { return w.mission.buildings[static_cast<size_t>(i)]; }

// [bridge] "object index `id` of side `side` holds a unit" (0x4a4660(side) + id * 0x94, +0x90 == 1).
// A unit killed by KillUnit stays an object of its side in state 0x11 (alive == false, is_dying).
int unit_of_side(const GameWorld& w, uint8_t side, int id) {
    if (id <= 0) return -1;
    for (size_t i = 0; i < w.mission.units.size(); ++i) {
        const auto& u = w.mission.units[i];
        if (u.id != id || (u.side & 7u) != (side & 7u)) continue;
        if (u.alive || origcombat::is_dying(u)) return static_cast<int>(i);
    }
    return -1;
}
// [bridge] the unit with that id, whatever its side (order target +0x20; +0x22 is the side at click time).
int unit_any_side(const GameWorld& w, int id) {
    if (id <= 0) return -1;
    for (size_t i = 0; i < w.mission.units.size(); ++i) {
        const auto& u = w.mission.units[i];
        if (u.id == id && (u.alive || origcombat::is_dying(u))) return static_cast<int>(i);
    }
    return -1;
}
// [bridge] "object index `id` of side `side` holds a building" (+0x90 == 2; state 0x11 included).
int bldg_of_side(const GameWorld& w, uint8_t side, int id) {
    if (id <= 0) return -1;
    for (size_t i = 0; i < w.mission.buildings.size(); ++i) {
        const auto& b = w.mission.buildings[i];
        if (b.alive && b.id == id && (b.side & 7u) == (side & 7u)) return static_cast<int>(i);
    }
    return -1;
}
int bldg_any_side(const GameWorld& w, int id) {
    if (id <= 0) return -1;
    for (size_t i = 0; i < w.mission.buildings.size(); ++i) {
        const auto& b = w.mission.buildings[i];
        if (b.alive && b.id == id) return static_cast<int>(i);
    }
    return -1;
}

inline const UnitTemplate& ut_of(const GameData& gd, const UnitEntity& u) { return gd.units[u.type]; }
inline int32_t funds_cash_spice(const SideEconomy& ec) { return ec.spice + ec.cash; }   // +0x24254 + +0x2425c

// presentation: acknowledgement voice of the highest-priority unit that took the order (local side only)
struct Speaker {
    int index = -1;
    int prio = -999;
    void note(const GameWorld& w, const GameData& gd, int ui) {
        const auto& u = w.mission.units[static_cast<size_t>(ui)];
        const int p = (u.type < gd.units.size()) ? gd.units[u.type].voice_priority : 0;
        if (index < 0 || p >= prio) { index = ui; prio = p; }   // 0x49f240.c:19 `<=`: the last of equal priority
    }
    void say(GameWorld& w, const GameData& gd, AudioEngine* audio, uint8_t side) const {
        if (index < 0 || !audio || side != w.player_side()) return;
        w.play_unit_voice(w.mission.units[static_cast<size_t>(index)], true, gd, audio);
    }
};

// side owns a building of group `grp` (CSide +0x245c1 + grp)
bool side_owns_group(const GameWorld& w, const GameData& gd, uint8_t side, int grp) {
    if (grp < 0) return false;
    for (const auto& b : w.mission.buildings) {
        if (b.alive && (b.side & 7u) == side && b.type < gd.buildings.size() &&
            gd.buildings[b.type].building_group == static_cast<uint8_t>(grp))
            return true;
    }
    return false;
}

void reset_viewer_special_mirrors(GameWorld& w, const GameData& gd, uint8_t side) {
    // [presentation] the viewer mirrors of the special slots (behaviour 9 airstrike, 10/4/12 palace)
    auto& ec = w.economy[side & 7u];
    int air = 0, sup = 0;
    for (const auto& q : ec.unit_queues) {
        if (q.building_type < 0 || static_cast<size_t>(q.building_type) >= gd.units.size()) continue;
        const uint8_t b = gd.units[static_cast<size_t>(q.building_type)].behavior;
        const int p = static_cast<uint16_t>(q.progress);
        if (b == 9) air = std::max(air, p);
        else if (b == 10 || b == 4 || b == 12) sup = std::max(sup, p);
    }
    ec.ai_airstrike_charge = air;
    ec.ai_superweapon_charge = sup;
    if ((side & 7u) == w.player_side()) {
        w.airstrike_charge = air;
        w.superweapon_charge = sup;
        w.airstrike_targeting = false;
        w.superweapon_targeting = false;
    }
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// Bridge: our UnitOrder layer follows the state the original code entered.
// ---------------------------------------------------------------------------------------------
void mirror_order_from_state(GameWorld& w, const GameData& gd, UnitEntity& u) {
    if (!u.alive || u.type >= gd.units.size()) return;
    if (origstates::is_ported_state(u.st)) {
        origstates::sync_order(w, gd, u);
        return;
    }
    const uint8_t beh = gd.units[u.type].behavior;
    switch (u.st) {
        case OrigState::Idle: u.order = UnitOrder::Idle; break;
        case OrigState::AttackTarget: u.order = UnitOrder::Guard; break;
        case OrigState::AttackUnit: u.order = UnitOrder::AttackUnit; break;
        case OrigState::AttackBuilding:
            u.order = (beh == 3 || beh == 4) ? UnitOrder::CaptureBuilding : UnitOrder::AttackBuilding;
            break;
        case OrigState::AttackTile:
            u.order = UnitOrder::AttackGround;
            u.target_ground_x_fp = (u.dest_x * 32 + 16) << 16;
            u.target_ground_y_fp = (u.dest_y * 32 + 16) << 16;
            break;
        case OrigState::Move: u.order = UnitOrder::Move; break;
        default:
            return;  // 8 / 9 / 0xa / air states: the original code drives the unit, our order waits
    }
    u.bridge_order = u.order;
    u.thumping = false;
    u.deploy_pending = false;
    u.explode_countdown = 0;
    u.path.clear();
    u.path_index = 0;
    u.bridge_goal_x = u.bridge_goal_y = -1;
    if (u.st >= OrigState::AttackTarget && u.st <= OrigState::Move && (u.dest_x != u.bf_x || u.dest_y != u.bf_y)) {
        u.path.assign(1, TileCoord{u.dest_x, u.dest_y});
        u.bridge_goal_x = static_cast<int16_t>(u.dest_x);
        u.bridge_goal_y = static_cast<int16_t>(u.dest_y);
    }
    u.move_goal_tx = u.path.empty() ? int16_t(-1) : static_cast<int16_t>(u.dest_x);
    u.move_goal_ty = u.path.empty() ? int16_t(-1) : static_cast<int16_t>(u.dest_y);
}

// ---------------------------------------------------------------------------------------------
// 0x457580 Scatter one unit
// ---------------------------------------------------------------------------------------------
void orig_457580_scatter(GameWorld& w, const GameData& gd, uint8_t side, int ui) {
    if (ui < 0) return;                                               // 0x457580.c:26-29 0x4a46b0
    UnitEntity* u = &U(w, ui);
    const uint8_t st = u->st;                                         // .c:30-51
    if (st == 0x19 || st == 0x1a || st == 8 || st == 9 || st == 0x14 || st == 0x13 || st == 0x17) return;
    const uint8_t x0 = u->bf_x, y0 = u->bf_y;                         // .c:52-53 +0x4a / +0x4b
    int tx = 0, ty = 0;
    bool found = false;
    for (int k = 0; k < 8; ++k) {                                     // .c:54-61
        const uint32_t r = w.sim_rand();                              // .c:56 (line 0x6e6)
        const origpath::OrigPt p = origpath::orig_45de30_next_square(x0, y0, static_cast<int>((r & 7u) << 2));
        tx = p.x;
        ty = p.y;
        if (origmove::orig_8d9e20_can_use(w, gd, tx, ty, ui, 0)) { found = true; break; }   // .c:59-60
    }
    u = &U(w, ui);
    if (!found) {
        if (origmove::orig_45dee0_free_adjacent(w, gd, x0, y0, ui, side, &tx, &ty, 0)) {   // .c:62
            found = true;
        } else {
            if (!origmove::orig_45dee0_free_adjacent(w, gd, x0, y0, ui, side, &tx, &ty, 2)) return;   // .c:64-67
            u = &U(w, ui);
            if (!w.set_unit_state(*u, OrigState::MoveAside, gd)) return;   // .c:68-71
            u->prev_st = OrigState::Move;                             // .c:72 +0x14 = 7
            u->dest_x = static_cast<uint8_t>(tx);                     // .c:80-83
            u->dest_y = static_cast<uint8_t>(ty);
            return;   // state 9 is driven by the original code (core walk); our order waits for it
        }
    }
    u = &U(w, ui);
    if (!w.set_unit_state(*u, OrigState::Move, gd)) return;           // .c:74-78 LAB_0045765b
    u->dest_x = static_cast<uint8_t>(tx);                             // .c:80-83
    u->dest_y = static_cast<uint8_t>(ty);
    mirror_order_from_state(w, gd, *u);
}

// ---------------------------------------------------------------------------------------------
// 0x4576b0 Stop one unit
// ---------------------------------------------------------------------------------------------
void orig_4576b0_stop(GameWorld& w, const GameData& gd, int ui) {
    if (ui < 0) return;                                               // 0x4576b0.c:21
    UnitEntity& u = U(w, ui);
    const uint8_t st = u.st;                                          // .c:22-23
    if (st == 0x19 || st == 0x1a || st == 8 || st == 9 || st == 0x14 || st == 0x13 || st == 0x17) return;
    w.set_unit_state(u, OrigState::Move, gd);                         // .c:25 (result not tested)
    u.prev_st = OrigState::None;                                      // .c:26 +0x14 = 1
    u.dest_x = u.bt_x;                                                // .c:27-28 +0x48/+0x49 = +0x4c/+0x4d
    u.dest_y = u.bt_y;
    mirror_order_from_state(w, gd, u);
}

// ---------------------------------------------------------------------------------------------
// 0x457710 building Stop / 0x49e120 building SetState
// ---------------------------------------------------------------------------------------------
bool orig_49e120_bldg_set_state(GameWorld& w, int bi, uint8_t st) {
    BuildingEntity& b = B(w, bi);
    if (b.bst == 0x11) return false;                                  // 0x49e120.c:16-18
    b.bst = st;                                                       // .c:19
    return true;
}

void orig_457710_building_stop(GameWorld& w, int bi) {
    if (bi < 0) return;                                               // 0x457710.c:18-19 0x4a4740
    orig_49e120_bldg_set_state(w, bi, 2);                             // .c:20 (the target +0x2c stays)
}

// ---------------------------------------------------------------------------------------------
// 0x4553e0 CanAlly(a, b) / 0x46eb00
// ---------------------------------------------------------------------------------------------
bool orig_4553e0_can_ally(const GameWorld& w, const GameData& gd, uint8_t a, uint8_t b) {
    // 0x4553e0.c:26-49: with a -> b counted as allied, some pair of present sides must still be hostile.
    // "present" = DAT_006b8268 (ground unit) || DAT_006b87c0 (non-wall building), set by 0x455290;
    // (GameWorld::is_side_alive reads those caches)
    std::array<bool, 8> present{};
    for (uint8_t i = 0; i < 8; ++i) present[i] = w.is_side_alive(i, gd);
    for (int i = 0; i < 8; ++i) {
        if (!present[static_cast<size_t>(i)]) continue;
        for (int j = 0; j < 8; ++j) {
            if (!present[static_cast<size_t>(j)]) continue;
            uint8_t ij = w.mission.diplomacy[static_cast<size_t>(i)][static_cast<size_t>(j)];
            uint8_t ji = w.mission.diplomacy[static_cast<size_t>(j)][static_cast<size_t>(i)];
            if (i == (a & 7) && j == (b & 7)) ij = 0;                  // .c:24-25 the asked pair is cleared
            if (j == (a & 7) && i == (b & 7)) ji = 0;
            if (ij != 0 || ji != 0) return true;                       // .c:39-41
        }
    }
    return false;
}

void orig_46eb00_drop_targets(GameWorld& w, uint8_t side, uint8_t on_side) {
    // 0x46eb00.c:18-29: units of `side` targeting `on_side` drop +0x26 / +0x0c; buildings +0x3c / +0x2c.
    for (auto& u : w.mission.units) {
        if (!u.alive || (u.side & 7u) != side || u.target_entity_id == 0) continue;
        const origcombat::ObjRef t = origcombat::resolve_target(w, u.target_entity_id, u.target_is_air);
        uint8_t ts = 0xff;
        if (t.kind == origcombat::kObjUnit || t.kind == origcombat::kObjAir) ts = w.mission.units[static_cast<size_t>(t.index)].side & 7u;
        else if (t.kind == origcombat::kObjBldg) ts = w.mission.buildings[static_cast<size_t>(t.index)].side & 7u;
        if (ts != on_side) continue;
        if (u.order == UnitOrder::RepairAtPad) continue;  // [bridge] target_entity_id mirrors +0x5a there
        u.target_entity_id = 0;
        u.target_is_air = false;
    }
    for (auto& b : w.mission.buildings) {
        if (!b.alive || (b.side & 7u) != side || b.manual_target_id == 0) continue;
        const origcombat::ObjRef t = origcombat::resolve_target(
            w, b.manual_target_is_bldg ? -b.manual_target_id : b.manual_target_id, b.manual_target_is_air);
        uint8_t ts = 0xff;
        if (t.kind == origcombat::kObjUnit || t.kind == origcombat::kObjAir) ts = w.mission.units[static_cast<size_t>(t.index)].side & 7u;
        else if (t.kind == origcombat::kObjBldg) ts = w.mission.buildings[static_cast<size_t>(t.index)].side & 7u;
        if (ts != on_side) continue;
        b.manual_target_id = 0;
        b.manual_target_is_bldg = false;
        b.manual_target_is_air = false;
    }
}

// ---------------------------------------------------------------------------------------------
// Production: 0x455fc0 / 0x4560f0 building, 0x455510 / 0x455750 unit
// ---------------------------------------------------------------------------------------------
void orig_455fc0_bldg_pick(GameWorld& w, const GameData& gd, AudioEngine* audio, uint8_t side, int type) {
    auto& ec = w.economy[side & 7u];
    auto& q = ec.bldg_queue;
    if (type < 0 || type > 99) return;                                // 0x455fc0.c:20-23 (assertion)
    // the original's template table has 100 rows; ours has only the loaded ones, and a network order may
    // name any type: one without a template would be read out of range by the production tick
    if (type >= static_cast<int>(gd.buildings.size())) return;
    const bool local = (side == w.player_side());
    if (q.building_type < 0) {                                        // .c:24-33
        const bool ai = q.ai_dispatched;
        q = ProductionQueue{};                                        // .c:26-31 +0x2651e/+0x20/+0x24/+0x28/+0x2c = 0
        q.ai_dispatched = ai;
        q.building_type = type;
        ec.bldg_place_pending = 0;                                    // .c:32 +0x2652d = 0
        if (funds_cash_spice(ec) == 0) {                              // .c:34-43 starts on hold (LOWMONEY)
            q.paused = true;
            if (local) w.play_eva_voice("MONEY", audio);
            return;
        }
    } else {                                                          // .c:45-52
        if (!q.paused) return;
        if (funds_cash_spice(ec) == 0) return;
        q.paused = false;
    }
    if (local) {                                                      // .c:53-61 BUILDING (presentation)
        w.play_eva_voice("BUILD", audio);                            // 0x455fc0: no button sound (Q2)
    }
}

void orig_4560f0_bldg_cancel(GameWorld& w, const GameData& gd, AudioEngine* audio, uint8_t side, int type) {
    auto& ec = w.economy[side & 7u];
    auto& q = ec.bldg_queue;
    if (type != q.building_type) return;                              // 0x4560f0.c:22-23
    const bool local = (side == w.player_side());
    if (!q.paused && static_cast<uint16_t>(q.progress) < kProgressDone) {   // .c:24-33 hold
        q.paused = true;                                              // .c:26 +0x2652c = 1
        ec.bldg_place_pending = 0;                                    // .c:27 +0x2652d = 0
        if (local) w.play_eva_voice("HOLD", audio);
        return;
    }
    if (q.building_type < 0) return;                                  // .c:35-37 "Invalid index" assertion
    const uint32_t cost = static_cast<uint32_t>(origprod::orig_8dc520_bldg_cost(w, gd, audio, q.building_type, 0, side));   // 0x8dc520(type, 0, side)
    w.refund_money(side, static_cast<int32_t>((static_cast<uint32_t>(static_cast<uint16_t>(q.progress)) * cost) / 0x5a00u), gd);   // .c:38-39
    q.building_type = -1;                                             // .c:40 +0x2651c = 0xffff (type only)
    if (local) {
        w.placing_building = false;                                   // client state
        w.play_eva_voice("CANCL", audio);
    }
}

bool orig_457740_squares_free(const GameWorld& w, const GameData& gd, int type, int x, int y) {
    // 0x457740.c:22-46: every foundation square (+0x50) inside the map and free of 0x3f8 (occupants).
    if (type < 0 || type >= static_cast<int>(gd.buildings.size())) return false;
    const uint32_t mask = gd.buildings[static_cast<size_t>(type)].foundation_mask;
    uint32_t bit = 1;
    for (int dy = 0; dy < 4; ++dy) {
        for (int dx = 0; dx < 4; ++dx, bit <<= 1) {
            if ((mask & bit) == 0) continue;
            const int sx = (x & 0xff) + dx, sy = (y & 0xff) + dy;
            if (sx >= w.mission.width || sy >= w.mission.height) return false;
            if ((w.mission.at(sx, sy).oflags & 0x3f8u) != 0) return false;
        }
    }
    return true;
}

void orig_455510_unit_pick(GameWorld& w, const GameData& gd, AudioEngine* audio, uint8_t side, int type) {
    if (type < 0 || type >= static_cast<int>(gd.units.size())) return;
    auto& ec = w.economy[side & 7u];
    const bool local = (side == w.player_side());
    const auto& ut = gd.units[static_cast<size_t>(type)];
    for (size_t k = 0; k < ec.unit_queues.size(); ++k) {              // 0x455510.c:27-49
        auto& q = ec.unit_queues[k];
        if (q.building_type != type) continue;
        if (!q.paused) return;                                        // .c:29-31
        if (funds_cash_spice(ec) == 0 && ut.cost != 0) return;        // .c:32-35 (template +0x1c)
        q.paused = false;                                             // .c:36
        if (local) w.play_eva_voice(ut.is_infantry ? "TRAIN" : "BUILD", audio);   // .c:37-43
        return;
    }
    // .c:50-53 0x8fc900(side, type, 1): the type must be in the side's buildable list (+0x261ac / +0x261b4),
    // then tail-jumps (disasm 0x8fc950-0x8fc965) to 0x4430d0 CanUnitBeBuilt(side, type, 1): no other
    // non-special slot may hold a unit of the same producer group (template +0x28), i.e. one unit per factory
    const std::vector<int> list = w.side_buildable_units(side, gd);
    if (std::find(list.begin(), list.end(), type) == list.end()) return;
    if (!origai::orig_4430d0_can_unit_be_built(w, gd, side & 7u, type, true)) return;
    // .c:54-62: the first free slot of the 10 (general slots, any factory)
    size_t k = 0;
    while (ec.unit_queues[k].building_type != -1) {
        ++k;
        // .c:58-60 "MAX_BUILDABLE_UNITS exceeded" assertion; the original then writes slot 10 (+0x265f8,
        // the upgrade slot). [GAP] here the pick is dropped.
        if (9 < k) return;
    }
    auto& q = ec.unit_queues[k];
    const bool ai = q.ai_dispatched;                                  // +0x11 is not written by .c:63-69
    q = ProductionQueue{};                                            // .c:63-69 +0x00 type, +0x02/+0x04/+0x08/+0x0c/+0x10 = 0
    q.ai_dispatched = ai;
    q.building_type = type & 0xff;                                    // (ushort)(byte)param_2
    const uint8_t beh = ut.behavior;
    const bool special = (beh == 9 || beh == 10 || beh == 4 || beh == 12);
    if (funds_cash_spice(ec) == 0) {                                  // .c:70-85 on hold, LOWMONEY
        q.paused = true;
        if (local && !special) w.play_eva_voice("MONEY", audio);
        return;
    }
    if (local && !special) {                                          // .c:87-110
        w.play_eva_voice(ut.is_infantry ? "TRAIN" : "BUILD", audio);  // 0x455510.c:128: no button sound (Q2)
    }
}

void orig_455750_unit_cancel(GameWorld& w, const GameData& gd, AudioEngine* audio, uint8_t side, int type) {
    auto& ec = w.economy[side & 7u];
    size_t k = 0;                                                     // 0x455750.c:19-29: slots 0..7 only
    while (ec.unit_queues[k].building_type != type) {
        ++k;
        if (7 < k) return;
    }
    auto& q = ec.unit_queues[k];
    const bool local = (side == w.player_side());
    if (!q.paused && static_cast<uint16_t>(q.progress) != kProgressDone) {   // .c:31-39 hold
        q.paused = true;
        if (local) w.play_eva_voice("HOLD", audio);
        return;
    }
    const uint32_t cost = static_cast<uint32_t>(origprod::orig_8dc4b0_unit_cost(w, gd, audio, type, side));   // .c:42 0x8dc4b0(type, side)
    w.refund_money(side, static_cast<int32_t>((static_cast<uint32_t>(static_cast<uint16_t>(q.progress)) * cost) / 0x5a00u), gd);   // .c:43
    q.building_type = -1;                                             // .c:44 +0x26530 = 0xffff (type only)
    if (local) w.play_eva_voice("CANCL", audio);
}

// ---------------------------------------------------------------------------------------------
// 0x4572f0 starport cancel / 0x457350 / 0x457490 upgrade
// ---------------------------------------------------------------------------------------------
void orig_4572f0_starport_cancel(GameWorld& w, const GameData& gd, uint8_t side) {
    auto& ec = w.economy[side & 7u];
    for (size_t i = 0; i < 60; ++i) {                                 // 0x4572f0.c:21-29 (0x3c entries)
        ec.starport_stock[i] += ec.starport_basket[i];   // +0x24358 += +0x24268
        w.refund_money(side, ec.starport_prices[i] * static_cast<int32_t>(ec.starport_basket[i]), gd);   // 0x8d5e10(+0x24448 * n)
        ec.starport_basket[i] = 0;
    }
    ec.starport_basket_cost = 0;                                      // .c:30 +0x24540 = 0
}

void orig_457350_upgrade_pick(GameWorld& w, const GameData& gd, AudioEngine* audio, uint8_t side, int type) {
    // [bridge] our node carries the building type; the original carries its group (+0x88) and
    // 0x4431d0(side, group) checks "owns the group, level < 3, tech". Our upgrade record holds the
    // building (upgrade_bldg_id) besides the group (+0x265f8).
    if (type < 0 || type >= static_cast<int>(gd.buildings.size())) return;
    auto& ec = w.economy[side & 7u];
    const bool local = (side == w.player_side());
    const uint8_t grp = gd.buildings[static_cast<size_t>(type)].building_group;
    if (!origprod::orig_4431d0_can_upgrade(w, gd, side, grp)) return;   // .c:24-27 0x4431d0(side, group)
    const BuildingEntity* target = nullptr;                           // [bridge] a building of the group for our record
    for (const auto& b : w.mission.buildings) {
        if (b.alive && (b.side & 7u) == side && b.type < gd.buildings.size() && gd.buildings[b.type].building_group == grp) {
            target = &b;
            break;
        }
    }
    if (!target) return;
    if (ec.upgrading_group < 0 && ec.upgrade_bldg_id == 0) {          // .c:28-46
        ec.upgrade_bldg_id = target->id;
        ec.upgrading_group = grp;
        ec.upgrade_progress = 0;
        ec.upgrade_prev_progress = 0;                                 // disasm 0x4573c9 +0x265fc = 0
        ec.upgrade_paid_f32 = 0;                                      // disasm 0x4573d0 +0x26600 = 0
        ec.upgrade_cost_paid = 0;
        ec.upgrade_paused = false;
        if (funds_cash_spice(ec) == 0) {
            ec.upgrade_paused = true;
            if (local) {
                w.upgrade_paused = true;
                w.play_eva_voice("MONEY", audio);
            }
            return;
        }
    } else {                                                          // .c:48-53
        if (!ec.upgrade_paused) return;
        if (funds_cash_spice(ec) == 0) return;
        ec.upgrade_paused = false;
    }
    if (local) {                                                      // .c:54-62 BUILDUPGRADE
        w.upgrade_paused = ec.upgrade_paused;
        w.play_eva_voice("UPGRD", audio);                            // 0x457350.c:61-66: no button sound
    }
}

void orig_457490_upgrade_cancel(GameWorld& w, const GameData& gd, AudioEngine* audio, uint8_t side, int type) {
    auto& ec = w.economy[side & 7u];
    const bool local = (side == w.player_side());
    // 0x457490.c:20: the node parameter must match +0x265f8 ([bridge] type -> its group)
    if (type < 0 || type >= static_cast<int>(gd.buildings.size()) || ec.upgrading_group < 0) return;
    if (static_cast<int>(gd.buildings[static_cast<size_t>(type)].building_group) != ec.upgrading_group) return;
    if (!ec.upgrade_paused) {                                         // .c:21-28 hold
        ec.upgrade_paused = true;
        if (local) {
            w.upgrade_paused = true;
            w.play_eva_voice("HOLD", audio);
        }
        return;
    }
    w.refund_money(side, ec.upgrade_cost_paid, gd);                   // .c:33 0x8d5e10(+0x26604)
    ec.upgrade_bldg_id = 0;                                           // .c:34 +0x265f8 = 0xffff
    ec.upgrading_group = -1;
    // progress / paid / +0x26608 keep their values (only the next pick, 0x457350.c:32-37, clears them)
    if (local) {
        w.upgrade_paused = false;
        w.play_eva_voice("CANCL", audio);
    }
}

// ---------------------------------------------------------------------------------------------
// 0x46e6b0 DestroySide / 0x46e9c0 LetAITakeOver
// ---------------------------------------------------------------------------------------------
void orig_46e6b0_destroy_side(GameWorld& w, const GameData& gd, AudioEngine* audio, uint8_t side) {
    // 0x46e6b0.c:18-28: KillBuilding(side, index, 1) for every building not in state 0x11, in list order
    std::vector<int> ids;
    for (const auto& b : w.mission.buildings) {
        if (b.alive && (b.side & 7u) == side && b.bst != 0x11) ids.push_back(b.id);
    }
    for (int id : ids) {
        if (BuildingEntity* b = w.find_building(id)) {
            if (b->bst != 0x11) w.kill_building(*b, side, gd, audio, true);
        }
    }
    // .c:29-38: KillUnit for every unit not in state 0x11 and not a sandworm (behaviour 5)
    ids.clear();
    for (const auto& u : w.mission.units) {
        if (u.alive && (u.side & 7u) == side && u.st != 0x11 && u.type < gd.units.size() && gd.units[u.type].behavior != 5)
            ids.push_back(u.id);
    }
    for (int id : ids) {
        if (UnitEntity* u = w.find_unit(id)) {
            if (u->st != 0x11) w.kill_unit(*u, side, -1, false, gd, audio);
        }
    }
    w.side_present[side & 7u] = 0;                                    // .c:39 +0x24250 = 0
}

void orig_46e9c0_ai_takeover(GameWorld& w, const GameData& gd, uint8_t side) {
    side &= 7u;
    // 0x46e9c0.c:18-22: the side's AI flag (DAT_004f4118 + side * 0x1db8 + 1) = 1, then 0x4235e0
    w.mission.ai_sides[side].ai_active = true;
    w.side_is_human[side] = false;
    w.ai_takeover_occurred = true;
    w.cai[side].set_u8(origai::off::kActive, 1);
    // 0x4235e0 TakeOver: ActivateAI 0x41b250 (its 3 draws, timers, groups), then the armed units outside the
    // base rectangle in task 0xe groups of 20 (orig_ai.cpp)
    origai::orig_4235e0_take_over(w, gd, side);
}

// ---------------------------------------------------------------------------------------------
// ProcessOrder 0x457810
// ---------------------------------------------------------------------------------------------
void orig_457810_process_order(GameWorld& w, const GameData& gd, AudioEngine* audio, const SimOrder& ord) {
    const uint8_t s = ord.side & 7u;
    const uint16_t cnt = std::min<uint16_t>(ord.unit_count, 64);
    const bool local = (s == w.player_side());
    auto id_at = [&](uint16_t k) -> int { return static_cast<int>(ord.entity_ids[k]); };
    // the common unit gate of the unit cases: +0x90 == 1 and 0x49f4a0(unit, 1)
    auto unit_gate = [&](uint16_t k, int p2) -> int {
        const int ui = unit_of_side(w, s, id_at(k));
        if (ui < 0) return -1;
        if (!origmove::orig_49f4a0_can_take_order(U(w, ui), p2)) return -1;
        return ui;
    };
    Speaker spk;
    switch (static_cast<uint8_t>(ord.order_type) - 0x13) {
        case 0x00: {                                                  // 0x13 Move (0x457810.c:50-93)
            const int tx = ord.target_x & 0xff, ty = ord.target_y & 0xff;
            const bool spice = w.mission.in_bounds(tx, ty) && (w.mission.at(tx, ty).oflags & origmap::kSpice) != 0;   // .c:67-69
            for (uint16_t k = 0; k < cnt; ++k) {
                const int ui = unit_gate(k, 1);                       // .c:64-65
                if (ui < 0) continue;
                UnitEntity& u = U(w, ui);
                if (ut_of(gd, u).behavior == 1 && spice) {            // .c:66-78 harvester on spice: state 0xb
                    if (!w.set_unit_state(u, OrigState::HarvestB, gd)) continue;
                    u.prev_st = OrigState::None;                      // +0x14 = 1
                    u.dest_x = static_cast<uint8_t>(tx);              // +0x48 / +0x49
                    u.dest_y = static_cast<uint8_t>(ty);
                    u.saved_goal_tx = static_cast<int16_t>(tx);       // +0x50 / +0x51
                    u.saved_goal_ty = static_cast<int16_t>(ty);
                } else {                                              // .c:79-86 state 7
                    if (!w.set_unit_state(u, OrigState::Move, gd)) continue;
                    u.prev_st = OrigState::None;
                    u.dest_x = static_cast<uint8_t>(tx);
                    u.dest_y = static_cast<uint8_t>(ty);
                }
                mirror_order_from_state(w, gd, u);
                spk.note(w, gd, ui);
            }
            if (local && spk.index >= 0) w.spawn_move_puff(tx * 32 + 16, ty * 32 + 16, gd);   // presentation
            spk.say(w, gd, audio, s);
            return;
        }
        case 0x01: {                                                  // 0x14 AttackUnit (.c:94-128)
            const int ti = unit_any_side(w, ord.target_idx);          // .c:100-101 target side's object +0x20
            if (ti < 0) return;
            {
                const UnitEntity& t = U(w, ti);                       // .c:102 kind 1, (flags & 0x400140) == 0
                if (origmove::orig_flags_400140(t) != 0) return;
            }
            const int tid = U(w, ti).id;
            const bool tair = origair::is_air(U(w, ti));
            for (uint16_t k = 0; k < cnt; ++k) {
                const int ui = unit_gate(k, 1);                       // .c:110-111
                if (ui < 0) continue;
                UnitEntity& u = U(w, ui);
                if (ut_of(gd, u).primary_weapon < 0) continue;        // .c:112 template +0xc != -1
                if (s == (ord.target_side & 7u) && u.id == static_cast<int>(ord.target_idx)) continue;   // .c:113-114
                if (!w.set_unit_state(u, OrigState::AttackUnit, gd)) continue;   // .c:115
                u.prev_st = OrigState::None;                          // .c:116
                u.target_entity_id = tid;                             // .c:117-121 +0x26 side / +0x0c index
                u.target_is_air = tair;
                mirror_order_from_state(w, gd, u);
                spk.note(w, gd, ui);
            }
            if (local && spk.index >= 0) {                            // presentation
                w.attack_flash_id = static_cast<int>(ord.target_idx);
                w.attack_flash_ticks = 14;
            }
            spk.say(w, gd, audio, s);
            return;
        }
        case 0x02: {                                                  // 0x15 AttackBuilding (.c:129-162)
            const int tbi = bldg_any_side(w, ord.target_idx);         // .c:135-136 kind 2
            if (tbi < 0) return;
            const int tid = B(w, tbi).id;
            for (uint16_t k = 0; k < cnt; ++k) {
                const int ui = unit_gate(k, 1);                       // .c:144-145
                if (ui < 0) continue;
                UnitEntity& u = U(w, ui);
                if (!w.set_unit_state(u, OrigState::AttackBuilding, gd)) continue;   // .c:147
                u.prev_st = OrigState::None;                          // .c:149
                u.target_entity_id = tid;                             // .c:150-154
                u.target_is_air = false;
                mirror_order_from_state(w, gd, u);
                spk.note(w, gd, ui);
            }
            if (local && spk.index >= 0) {
                w.attack_flash_id = tid;
                w.attack_flash_ticks = 14;
            }
            spk.say(w, gd, audio, s);
            return;
        }
        case 0x03: {                                                  // 0x16 AttackTile (.c:163-190)
            for (uint16_t k = 0; k < cnt; ++k) {
                const int ui = unit_gate(k, 1);                       // .c:177-178
                if (ui < 0) continue;
                UnitEntity& u = U(w, ui);
                if (ut_of(gd, u).primary_weapon < 0) continue;        // .c:179
                if (!w.set_unit_state(u, OrigState::AttackTile, gd)) continue;   // .c:180
                u.prev_st = OrigState::None;                          // .c:181
                u.dest_x = static_cast<uint8_t>(ord.target_x);        // .c:182-183
                u.dest_y = static_cast<uint8_t>(ord.target_y);
                u.target_entity_id = 0;                               // [bridge] state 6 aims at +0x48 / +0x49
                u.target_is_air = false;
                mirror_order_from_state(w, gd, u);
                spk.note(w, gd, ui);
            }
            spk.say(w, gd, audio, s);
            return;
        }
        case 0x04: {                                                  // 0x17 HarvesterReturn (.c:191-217)
            const uint16_t ref_index = origstates::building_object_index(w, static_cast<int>(ord.target_idx));
            for (uint16_t k = 0; k < cnt; ++k) {
                const int ui = unit_gate(k, 1);                       // .c:205-206
                if (ui < 0) continue;
                UnitEntity& u = U(w, ui);
                if (ut_of(gd, u).behavior != 1) continue;             // .c:207
                if (!w.set_unit_state(u, OrigState::HarvestD, gd)) continue;   // .c:208
                u.prev_st = OrigState::None;                          // .c:209
                u.ref58 = ref_index;                                  // .c:210 +0x58 = node +0x20
                mirror_order_from_state(w, gd, u);
                spk.note(w, gd, ui);
            }
            spk.say(w, gd, audio, s);
            return;
        }
        case 0x05: {                                                  // 0x18 Guard (.c:218-246)
            for (uint16_t k = 0; k < cnt; ++k) {
                const int ui = unit_gate(k, 1);                       // .c:232-233
                if (ui < 0) continue;
                UnitEntity& u = U(w, ui);
                if (ut_of(gd, u).primary_weapon < 0) continue;        // .c:234
                if (!w.set_unit_state(u, OrigState::AttackTarget, gd)) continue;   // .c:235
                u.prev_st = OrigState::None;                          // .c:236
                u.saved_goal_tx = u.bt_x;                             // .c:237-238 +0x50/+0x51 = +0x4c/+0x4d
                u.saved_goal_ty = u.bt_y;
                u.target_entity_id = 0;                               // .c:239 +0x0c = 0xffff
                u.target_is_air = false;
                u.guard_x_fp = (u.bt_x * 32 + 16) << 16;              // [bridge] mirrors of the post
                u.guard_y_fp = (u.bt_y * 32 + 16) << 16;
                mirror_order_from_state(w, gd, u);
                spk.note(w, gd, ui);
            }
            if (local && spk.index >= 0) w.play_eva_voice("GUARD", audio);   // presentation
            return;
        }
        case 0x06: {                                                  // 0x19 Scatter (.c:247-269)
            for (uint16_t k = 0; k < cnt; ++k) {
                const int ui = unit_gate(k, 1);                       // .c:260-261
                if (ui < 0) continue;
                orig_457580_scatter(w, gd, s, ui);                    // .c:262
            }
            return;
        }
        case 0x07: {                                                  // 0x1a Retreat (.c:270-304)
            const bool has_ref = side_owns_group(w, gd, s, gd.special_indices.bgrp_refinery);   // .c:287 +0x245c1 + DAT_006d60df
            for (uint16_t k = 0; k < cnt; ++k) {
                const int ui = unit_gate(k, 1);                       // .c:284-285
                if (ui < 0) continue;
                UnitEntity& u = U(w, ui);
                if (ut_of(gd, u).behavior == 1 && has_ref) {          // .c:286-290 state 0xd, nothing else
                    w.set_unit_state(u, OrigState::HarvestD, gd);
                    mirror_order_from_state(w, gd, u);
                    continue;
                }
                if (!w.set_unit_state(u, OrigState::Move, gd)) continue;   // .c:294 (no +0x14 = 1)
                u.dest_x = static_cast<uint8_t>(ord.target_x);        // .c:295-296
                u.dest_y = static_cast<uint8_t>(ord.target_y);
                mirror_order_from_state(w, gd, u);
            }
            if (local && cnt > 0) w.play_eva_voice("RUN", audio);     // presentation
            return;
        }
        case 0x08: {                                                  // 0x1b Ally (.c:305-377)
            const uint8_t t = static_cast<uint8_t>(ord.entity_ids[0] & 7u);
            if (t == s) return;
            auto name_of = [&](uint8_t x) {
                return !w.side_names[x].empty() ? w.side_names[x] : ("Player " + std::to_string(x + 1));
            };
            auto chat_sfx = [&]() {
                if (!audio) return;
                const std::string wav = gd.get_sample_wav(gd.get_sample_id("S_CHATMSG"));
                if (!wav.empty()) audio->play_sample(wav, false);   // 0x457810.c:322/374 S_CHATMSG (0, 0, 0)
            };
            if (w.mission.diplomacy[s][t] == 1) {                     // .c:310 hostile -> ally
                if (!orig_4553e0_can_ally(w, gd, s, t) || w.mission.ai_sides[t].ai_active) {   // .c:311-320
                    if (local) {
                        const std::string msg = gd.get_text("UnableToAlly");
                        w.add_hud_message(msg.empty() ? "Unable to ally" : msg, 400);
                    }
                    return;
                }
                chat_sfx();                                           // .c:321-322
                w.add_hud_message(name_of(s) + " allied with " + name_of(t), 400);   // .c:323-336 (presentation)
                w.mission.diplomacy[s][t] = 0;                        // .c:337
                orig_46eb00_drop_targets(w, s, t);                    // .c:338-340 0x4a4660(side) -> 0x46eb00(t)
                if ((local || t == w.player_side()) && w.mission.diplomacy[t][s] == 0) w.play_eva_voice("ALLY", audio);
                return;
            }
            w.add_hud_message(name_of(s) + " broke alliance with " + name_of(t), 400);   // .c:343-372 (presentation)
            chat_sfx();                                               // .c:373-374
            w.mission.diplomacy[s][t] = 1;                            // .c:375-376
            w.mission.diplomacy[t][s] = 1;
            if (local || t == w.player_side()) w.play_eva_voice("EALLY", audio);
            return;
        }
        case 0x09: {                                                  // 0x1c Stop (.c:378-400)
            for (uint16_t k = 0; k < cnt; ++k) {
                const int ui = unit_gate(k, 1);                       // .c:391-392
                if (ui < 0) continue;
                orig_4576b0_stop(w, gd, ui);                          // .c:393
            }
            return;
        }
        case 0x0a: {                                                  // 0x1d BuildingStop (.c:401-428)
            for (uint16_t k = 0; k < cnt; ++k) {
                const int bi = bldg_of_side(w, s, id_at(k));          // .c:419 kind 2
                if (bi >= 0) orig_457710_building_stop(w, bi);        // .c:420
            }
            return;
        }
        case 0x0b:                                                    // 0x1e BuildingAttackUnit (.c:429-459)
        case 0x0c: {                                                  // 0x1f BuildingAttackBuilding (.c:460-489)
            const bool on_bldg = (ord.order_type == OrderType::BuildingAttackBldg);
            int tid = 0;
            bool tair = false;
            if (!on_bldg) {
                const int ti = unit_any_side(w, ord.target_idx);      // .c:435-437 kind 1, flags & 0x400140 == 0
                if (ti < 0 || origmove::orig_flags_400140(U(w, ti)) != 0) return;
                tid = U(w, ti).id;
                tair = origair::is_air(U(w, ti));
            } else {
                const int tbi = bldg_any_side(w, ord.target_idx);     // .c:466-467 kind 2
                if (tbi < 0) return;
                tid = B(w, tbi).id;
            }
            bool any = false;
            for (uint16_t k = 0; k < cnt; ++k) {
                const int bi = bldg_of_side(w, s, id_at(k));          // .c:446 / :476 kind 2
                if (bi < 0) continue;
                BuildingEntity& b = B(w, bi);
                if (b.type >= gd.buildings.size() || gd.buildings[b.type].turret_art_group == -1) continue;   // .c:447 template +0x18
                if (s == (ord.target_side & 7u) && b.id == static_cast<int>(ord.target_idx)) continue;   // .c:448-449
                if (!orig_49e120_bldg_set_state(w, bi, on_bldg ? 5 : 4)) continue;   // .c:450 / :480
                b.manual_target_id = tid;                             // .c:451-452 +0x3c side / +0x2c index
                b.manual_target_is_bldg = on_bldg;
                b.manual_target_is_air = tair;
                any = true;
            }
            if (local && any) {                                       // presentation
                w.attack_flash_id = tid;
                w.attack_flash_ticks = 14;
            }
            return;
        }
        case 0x0d: {                                                  // 0x20 SetPrimary (.c:490-497)
            const int bi = bldg_of_side(w, s, id_at(0));              // .c:493 kind 2
            if (bi < 0) return;
            const int bid = B(w, bi).id;
            origbldg::orig_44b1f0_set_primary(w, gd, s, bid);         // .c:494
            if (local) {                                              // presentation
                w.primary_flash_id = bid;
                w.primary_flash_ticks = 45;
                w.play_eva_voice("PRMRY", audio);                    // 0x8dc980.c:1048: PRIMARY alone (non-forced)
            }
            return;
        }
        case 0x0e: {                                                  // 0x21 Repair (.c:498-524)
            const uint16_t pad = (ord.target_idx == 0xffffu) ? uint16_t(0xffffu)
                                                             : origstates::building_object_index(w, static_cast<int>(ord.target_idx));
            for (uint16_t k = 0; k < cnt; ++k) {
                const int ui = unit_gate(k, 0);                       // .c:512-513 0x49f4a0(unit, 0)
                if (ui < 0) continue;
                UnitEntity& u = U(w, ui);
                if (ut_of(gd, u).is_infantry != 0) continue;          // .c:514 template +0x11
                if (!w.set_unit_state(u, OrigState::RepairPad18, gd)) continue;   // .c:515
                u.prev_st = OrigState::None;                          // .c:516
                u.repair_pad5a = static_cast<int16_t>(pad);           // .c:517 +0x5a = node +0x20
                mirror_order_from_state(w, gd, u);
                spk.note(w, gd, ui);
            }
            if (local && spk.index >= 0) w.play_eva_voice("MEND", audio);
            spk.say(w, gd, audio, s);
            return;
        }
        case 0x0f: {                                                  // 0x22 ToggleRepair -> 0x456fb0 (.c:525-527)
            const int bi = bldg_of_side(w, s, id_at(0));              // 0x456fb0.c:18-19 0x4a4740
            if (bi < 0) return;
            BuildingEntity& b = B(w, bi);
            b.repairing = !b.repairing;                               // 0x456fb0.c:20 +0x28 ^= 1
            return;                                                   // 0x456fb0 / 0x457810: no sound here
        }
        case 0x10: {                                                  // 0x23 Sell -> 0x456ee0 (.c:528-530)
            const int bi = bldg_of_side(w, s, id_at(0));
            if (bi < 0) return;
            if (origbldg::orig_456ee0_sell(w, gd, audio, bi) && local) {
                w.sell_mode = false;                                  // client state
            }
            return;
        }
        case 0x11: orig_455fc0_bldg_pick(w, gd, audio, s, id_at(0)); return;      // 0x24 (.c:531-533)
        case 0x12: orig_4560f0_bldg_cancel(w, gd, audio, s, static_cast<int16_t>(ord.entity_ids[0])); return;   // 0x25 (.c:534-536)
        case 0x13: {                                                  // 0x26 PlaceBuilding (.c:537-580)
            const int type = static_cast<int16_t>(ord.entity_ids[0]);
            if (type < 0 || type >= static_cast<int>(gd.buildings.size())) return;
            auto& ec = w.economy[s];
            ec.bldg_place_pending = 0;                                // .c:539 +0x2652d = 0
            const int x = static_cast<int>(ord.param_u32 & 0xffu), y = static_cast<int>(ord.param_u16 & 0xffu);
            if (gd.buildings[static_cast<size_t>(type)].behavior != 0x0f &&          // .c:541 concrete: no check
                !orig_457740_squares_free(w, gd, type, x, y)) return;   // .c:562-568 0x457740
            w.place_building(s, type, x, y, gd, audio, true);         // .c:542-559 0x456210 / .c:569-576 0x4563b0
            return;
        }
        case 0x14: orig_455510_unit_pick(w, gd, audio, s, id_at(0)); return;      // 0x27 (.c:581-583)
        case 0x15: orig_455750_unit_cancel(w, gd, audio, s, static_cast<int16_t>(ord.entity_ids[0])); return;   // 0x28
        case 0x16: w.starport_add_to_basket_for(s, id_at(0), gd, audio); return;  // 0x29 -> 0x456fd0
        case 0x17: w.starport_remove_from_basket_for(s, id_at(0), gd, audio); return;   // 0x2a -> 0x4570d0
        case 0x18: w.starport_purchase_basket_for(s, gd, audio); return;          // 0x2b -> 0x457140
        case 0x19: orig_4572f0_starport_cancel(w, gd, s); return;                 // 0x2c -> 0x4572f0
        case 0x1a: orig_457350_upgrade_pick(w, gd, audio, s, id_at(0)); return;   // 0x2d -> 0x457350
        case 0x1b: orig_457490_upgrade_cancel(w, gd, audio, s, id_at(0)); return; // 0x2e -> 0x457490
        case 0x1c: {                                                  // 0x2f Deploy (.c:605-648)
            const int ui = unit_of_side(w, s, id_at(0));              // .c:614
            if (ui < 0) return;
            UnitEntity& u = U(w, ui);
            if (!origmove::orig_49f4a0_can_take_order(u, 1)) return;  // .c:615
            const uint8_t beh = ut_of(gd, u).behavior;                // .c:616
            if (beh == 6 || beh == 7 || beh == 0x0e) {                // .c:617-639 states 0x1e / 0x1f / 0x20
                (void)origstates::orig_457810_deploy(w, gd, u);       // 0x457810.c:615-639: no sound
            } else if (beh == 4 && (u.uflags & 0x10u) == 0) {         // .c:640-646 Saboteur: +0x08 |= 0x10 only
                u.uflags |= 0x10u;
                u.saboteur_cloaked = true;                            // [bridge] our mirror of +0x08 & 0x10
                // 0x457810.c:641-645 -> LAB_00458a61: S_STEALTHUP at the unit's square, every side (0x46f540)
                if (audio) {
                    const std::string sw = gd.sample_wav_by_key("S_STEALTHUP");
                    if (!sw.empty()) w.play_sfx_at(audio, sw, u.bt_x * 32 + 16, u.bt_y * 32 + 16);
                }
            }
            return;
        }
        case 0x1d: {                                                  // 0x30 SpecialWeapon (.c:649-725)
            const int beh = static_cast<int16_t>(ord.entity_ids[0]);
            auto& ec = w.economy[s];
            bool any = false;
            for (auto& q : ec.unit_queues) {                          // .c:655-668 every slot of that behaviour, done
                if (q.building_type < 0 || q.building_type >= static_cast<int>(gd.units.size())) continue;
                if (gd.units[static_cast<size_t>(q.building_type)].behavior != static_cast<uint8_t>(beh)) continue;
                if (static_cast<uint16_t>(q.progress) != kProgressDone) continue;
                q.building_type = -1;                                 // .c:661-662 +0x26530 = -1, +0x11 = 0
                q.ai_dispatched = false;
                any = true;
            }
            if (!any) return;
            reset_viewer_special_mirrors(w, gd, s);
            if (beh == 10) {                                          // .c:670-691 Death Hand
                const uint32_t acc = static_cast<uint32_t>(std::max<int>(0, gd.vars.death_hand_accuracy));   // DAT_006b8865
                int x = static_cast<int>(ord.target_x), y = static_cast<int>(ord.target_y);
                const uint32_t r1 = w.sim_rand();                     // .c:673 (line 0xa7d)
                if (acc != 0) x = static_cast<int>((static_cast<uint32_t>(ord.target_x) - r1 % (acc * 2u)) + acc);
                const uint32_t r2 = w.sim_rand();                     // .c:676 (line 0xa7e)
                if (acc != 0) y = static_cast<int>((static_cast<uint32_t>(ord.target_y) - r2 % (acc * 2u)) + acc);
                // [needs check] accuracy 0 divides by zero in the original (F-O20): the target is kept
                x = std::clamp(x, 0, std::max(0, static_cast<int>(w.mission.width) - 1));    // .c:678-689
                y = std::clamp(y, 0, std::max(0, static_cast<int>(w.mission.height) - 1));
                origair::orig_49e860_death_hand(w, gd, audio, s, x, y);   // .c:690
                return;
            }
            if (beh == 9) {                                           // .c:693-699 airstrike
                int ox = 0, oy = 0;
                origair::orig_46cf10_airstrike_origin(w, gd, s, &ox, &oy);
                auto tdiv32 = [](int v) { return ((v + ((v >> 31) & 0x1f)) >> 5) & 0xffff; };
                origair::orig_49e770_airstrike(w, gd, s, tdiv32(ox), tdiv32(oy), ord.target_x & 0xff, ord.target_y & 0xff);
                return;
            }
            if (beh == 4 || beh == 0x0c) {                            // .c:701-723 Saboteur / Fremen
                // .c:702-722: 0x442c20(type, side, ..., 1) -> the producing palace and a free exit, then
                // 0x455870(side, type, x, y, tx, ty, 0, 0) once (saboteur) or DAT_006b8854 times (Fremen)
                const uint8_t type = (beh == 4) ? gd.special_indices.unit_saboteur : gd.special_indices.unit_fremen;   // DAT_006d60ec / ed
                const origprod::BuildPos p = origprod::orig_442c20_build_pos(w, gd, type, s, true);
                if (p.bldg < 0) return;
                const int count = (beh == 4) ? 1 : static_cast<int>(gd.vars.number_of_fremen);   // DAT_006b8854 (byte)
                for (int k = 0; k < count; ++k) {
                    origair::orig_455870_add_unit(w, gd, s, type, p.x, p.y, p.tx, p.ty, 0, 0);
                }
                return;                                               // (no sound, .c:701-722)
            }
            return;
        }
        case 0x1e: {                                                  // 0x31 Surrender (.c:726-736)
            orig_46e6b0_destroy_side(w, gd, audio, s);                // .c:727-730
            w.orig_44c4f0_rank(s);                                    // .c:731 0x44c4f0
            if (!w.side_defeated[s]) {                                // [bridge] our modern MP defeat bookkeeping
                w.side_defeated[s] = true;
                w.side_finish_rank[s] = (w.next_elimination_rank > 0) ? w.next_elimination_rank-- : 1u;
                const std::string sname = !w.side_names[s].empty() ? w.side_names[s] : ("Player " + std::to_string(s + 1));
                w.add_hud_message(sname + " has surrendered.", 400);
            }
            return;                                                   // .c:732-735 WOL only (net-replaced)
        }
        case 0x1f: {                                                  // 0x32 LetAITakeOver (.c:737-743)
            orig_46e9c0_ai_takeover(w, gd, s);
            const std::string sname = !w.side_names[s].empty() ? w.side_names[s] : ("Player " + std::to_string(s + 1));
            w.add_hud_message(sname + " disconnected (AI assumed command).", 400);
            return;                                                   // 0x8d3560: WOL flags (net-replaced)
        }
        case 0x20: {                                                  // 0x33 WOL propose draw (.c:744-757)
            // [modern MP layer] the original only sets the WOL draw flags DAT_004f3d24 / 28; our lobby-less
            // draw vote is kept (net-replaced feature).
            w.draw_proposed[s] = (ord.param_u32 != 0);
            const std::string sname = !w.side_names[s].empty() ? w.side_names[s] : ("Player " + std::to_string(s + 1));
            w.add_hud_message(w.draw_proposed[s] ? (sname + " proposed a draw (Ctrl+D to accept).")
                                                 : (sname + " retracted draw proposal."), 400);
            return;
        }
        case 0x21: {                                                  // 0x34 WOL accept draw (.c:758-767)
            w.match_ended_draw = true;
            w.outcome = MissionOutcome::Victory;
            w.outcome_ticks = 0;
            w.add_hud_message("Match ended in a mutual draw.", 400);
            return;
        }
        default:
            return;                                                   // .c:768-769 "Invalid Order Type"
    }
}

// ---------------------------------------------------------------------------------------------
// Packers (client side)
// ---------------------------------------------------------------------------------------------
namespace {

template <typename F>
SimOrder pack_selected(const GameWorld& w, uint8_t side, OrderType type, F&& take) {
    SimOrder o{};
    o.side = side & 7u;
    o.order_type = type;
    o.unit_count = 0;
    for (const auto& u : w.mission.units) {                           // side list (+0x08 / +0x7c), < 0x40
        if (o.unit_count >= 64) break;
        if ((u.side & 7u) != (side & 7u) || !u.alive || !u.selected) continue;   // +0x19, state != 0x11
        if (!take(u)) continue;
        o.entity_ids[o.unit_count++] = static_cast<uint16_t>(u.id);
    }
    return o;
}

template <typename F>
void append_selected_bldgs(const GameWorld& w, uint8_t side, SimOrder& o, F&& take) {
    for (const auto& b : w.mission.buildings) {                       // side list (+0x10 / +0x7c)
        if (o.unit_count >= 64) break;
        if ((b.side & 7u) != (side & 7u) || !b.alive || !b.selected || b.bst == 0x11) continue;   // +0x35, +0x30 != 0x11
        if (!take(b)) continue;
        o.entity_ids[o.unit_count++] = static_cast<uint16_t>(b.id);
    }
}

uint8_t target_side_of(const GameWorld& w, int id) {
    if (const auto* u = w.find_unit(id)) return u->side & 7u;
    if (const auto* b = w.find_building(id)) return b->side & 7u;
    return 0;
}

}  // namespace

SimOrder pack_459450_move(const GameWorld& w, uint8_t side, int x, int y) {
    if (x < 0 || y < 0 || x >= w.mission.width || y >= w.mission.height) return SimOrder{};   // 0x459450.c:27
    SimOrder o = pack_selected(w, side, OrderType::UnitMove, [](const UnitEntity&) { return true; });
    o.target_x = static_cast<uint16_t>(x & 0xff);
    o.target_y = static_cast<uint16_t>(y & 0xff);
    return o;
}

SimOrder pack_459540_harvester_return(const GameWorld& w, uint8_t side, int refinery_id) {
    SimOrder o = pack_selected(w, side, OrderType::HarvesterReturn, [](const UnitEntity&) { return true; });
    o.target_idx = static_cast<uint16_t>(refinery_id);
    o.target_side = side & 7u;
    return o;
}

SimOrder pack_4595e0_repair_selected(const GameWorld& w, const GameData& gd, uint8_t side, int pad_id) {
    SimOrder o = pack_selected(w, side, OrderType::UnitRepair, [&](const UnitEntity& u) {
        return u.type < gd.units.size() && gd.units[u.type].is_infantry == 0;   // 0x4595e0.c: template +0x11 == 0
    });
    o.target_idx = static_cast<uint16_t>(pad_id);
    o.target_side = side & 7u;
    return o;
}

SimOrder pack_459690_repair_one(uint8_t side, int unit_id) {
    SimOrder o{};
    o.side = side & 7u;
    o.order_type = OrderType::UnitRepair;
    o.target_idx = 0xffffu;                                           // 0x459690: the pad is chosen by state 0x18
    o.unit_count = 1;
    o.entity_ids[0] = static_cast<uint16_t>(unit_id);
    return o;
}

SimOrder pack_4596f0_attack_unit(const GameWorld& w, const GameData& gd, uint8_t side, int target_id) {
    SimOrder o = pack_selected(w, side, OrderType::UnitAttackUnit, [&](const UnitEntity& u) {
        return u.type < gd.units.size() && gd.units[u.type].primary_weapon >= 0;   // template +0xc != -1
    });
    o.target_idx = static_cast<uint16_t>(target_id);
    o.target_side = target_side_of(w, target_id);
    return o;
}

SimOrder pack_459800_attack_building(const GameWorld& w, const GameData& gd, uint8_t side, int target_id) {
    const uint8_t ts = target_side_of(w, target_id);
    SimOrder o = pack_selected(w, side, OrderType::UnitAttackBuilding, [&](const UnitEntity& u) {
        if (u.type >= gd.units.size()) return false;
        const uint8_t beh = gd.units[u.type].behavior;               // 0x459800.c: not 1 / 6 / 0xe
        if (beh == 1 || beh == 6 || beh == 0x0e) return false;
        if ((side & 7u) == ts && (beh == 3 || beh == 4)) return false;   // own building: no engineers / saboteurs
        return true;
    });
    o.target_idx = static_cast<uint16_t>(target_id);
    o.target_side = ts;
    return o;
}

SimOrder pack_4598d0_attack_tile(const GameWorld& w, const GameData& gd, uint8_t side, int x, int y) {
    SimOrder o = pack_selected(w, side, OrderType::UnitAttackTile, [&](const UnitEntity& u) {
        return u.type < gd.units.size() && gd.units[u.type].primary_weapon >= 0;
    });
    o.target_x = static_cast<uint16_t>(x & 0xff);
    o.target_y = static_cast<uint16_t>(y & 0xff);
    return o;
}

SimOrder pack_459980_guard(const GameWorld& w, const GameData& gd, uint8_t side) {
    return pack_selected(w, side, OrderType::UnitGuard, [&](const UnitEntity& u) {
        return u.type < gd.units.size() && gd.units[u.type].primary_weapon >= 0;   // 0x459980.c:27-31
    });
}

SimOrder pack_459a20_scatter(const GameWorld& w, uint8_t side) {
    return pack_selected(w, side, OrderType::UnitScatter, [](const UnitEntity&) { return true; });
}

SimOrder pack_459ab0_retreat(const GameWorld& w, uint8_t side, int x, int y) {
    SimOrder o = pack_selected(w, side, OrderType::UnitRetreat, [](const UnitEntity&) { return true; });
    o.target_x = static_cast<uint16_t>(x & 0xff);
    o.target_y = static_cast<uint16_t>(y & 0xff);
    return o;
}

SimOrder pack_459b50_ally(uint8_t side, uint8_t other_side) {
    SimOrder o{};
    o.side = side & 7u;
    o.order_type = OrderType::ToggleAlliance;
    o.target_side = other_side & 7u;
    o.unit_count = 1;
    o.entity_ids[0] = other_side & 7u;
    return o;
}

// 0x459b50(side): nothing after a defeat (DAT_006b8278, disasm 0x459b50-0x459b60); otherwise the first other
// side 0 .. DAT_00798628 (0x459b9c) with a selected unit (+0x19, state != 0x11, 0x459bb0-0x459bba) or, failing
// that, a selected building (+0x35, +0x30 != 0x11, 0x459bca-0x459bd4) gets one Ally packet (0x1b, word +0x32 =
// that side) through 0x45bf00 (0x459c05 / 0x459c28).
bool orig_459b50_ally_selected(const GameWorld& w, uint8_t side, SimOrder* out) {
    if (w.outcome == MissionOutcome::Defeat) return false;
    for (uint8_t s = 0; s < 8; ++s) {
        if (s == (side & 7u)) continue;
        bool hit = false;
        for (const auto& u : w.mission.units)
            if ((u.side & 7u) == s && u.alive && u.selected) { hit = true; break; }
        if (!hit)
            for (const auto& b : w.mission.buildings)
                if ((b.side & 7u) == s && b.alive && b.selected && b.bst != 0x11) { hit = true; break; }
        if (hit) {
            if (out) *out = pack_459b50_ally(side, s);
            return true;
        }
    }
    return false;
}

void pack_459c40_stop(const GameWorld& w, uint8_t side, SimOrder* unit_stop, SimOrder* bldg_stop) {
    SimOrder o = pack_selected(w, side, OrderType::UnitStop, [](const UnitEntity&) { return true; });
    if (unit_stop) *unit_stop = o;                                    // 0x459c40.c: 0x1c with the units
    o.order_type = OrderType::BuildingStop;                           // then 0x1d: unit ids followed by buildings
    append_selected_bldgs(w, side, o, [](const BuildingEntity&) { return true; });
    if (bldg_stop) *bldg_stop = o;
}

SimOrder pack_459d20_bldg_attack_unit(const GameWorld& w, const GameData& gd, uint8_t side, int target_id) {
    SimOrder o{};
    o.side = side & 7u;
    o.order_type = OrderType::BuildingAttackUnit;
    append_selected_bldgs(w, side, o, [&](const BuildingEntity& b) {
        return b.type < gd.buildings.size() && gd.buildings[b.type].turret_art_group != -1;   // template +0x18
    });
    o.target_idx = static_cast<uint16_t>(target_id);
    o.target_side = target_side_of(w, target_id);
    return o;
}

SimOrder pack_459de0_bldg_attack_bldg(const GameWorld& w, const GameData& gd, uint8_t side, int target_id) {
    SimOrder o = pack_459d20_bldg_attack_unit(w, gd, side, target_id);
    o.order_type = OrderType::BuildingAttackBldg;
    return o;
}

SimOrder pack_459ea0_set_primary(const GameWorld& w, uint8_t side, int building_id) {
    // 0x459ea0 packs every selected building; ProcessOrder only reads the first one. [bridge] our client
    // names the building it wants first.
    SimOrder o{};
    o.side = side & 7u;
    o.order_type = OrderType::SetPrimaryBuilding;
    o.entity_ids[o.unit_count++] = static_cast<uint16_t>(building_id);
    append_selected_bldgs(w, side, o, [&](const BuildingEntity& b) { return b.id != building_id; });
    return o;
}

SimOrder pack_param(uint8_t side, uint8_t order_type, int param) {
    SimOrder o{};
    o.side = side & 7u;
    o.order_type = static_cast<OrderType>(order_type);
    o.unit_count = 1;                                                 // local_90 = 1, +0x26 = param
    o.entity_ids[0] = static_cast<uint16_t>(param);
    return o;
}

SimOrder pack_459fd0_place(uint8_t side, int type, int x, int y) {
    SimOrder o = pack_param(side, static_cast<uint8_t>(OrderType::PlaceBuilding), type & 0xff);   // 0x459fd0: +0x26 type
    o.param_u32 = static_cast<uint32_t>(x & 0xff);                    // +0x14 x
    o.param_u16 = static_cast<uint16_t>(y & 0xff);                    // +0x1a y
    return o;
}

SimOrder pack_45a440_special(uint8_t side, int behaviour, int x, int y) {
    SimOrder o = pack_param(side, static_cast<uint8_t>(OrderType::SpecialWeapon), behaviour);   // +0x26 behaviour
    o.target_x = static_cast<uint16_t>(x);                            // +0x1c / +0x1e
    o.target_y = static_cast<uint16_t>(y);
    return o;
}

SimOrder pack_none(uint8_t side, uint8_t order_type) {
    SimOrder o{};
    o.side = side & 7u;
    o.order_type = static_cast<OrderType>(order_type);
    o.unit_count = 0;
    return o;
}

}  // namespace origorders
}  // namespace d2k
