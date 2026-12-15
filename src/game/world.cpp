#include "game/world.h"
#include "ai_league/builtin_ai.h"
#include "game/orig_ai.h"
#include "game/orig_air.h"
#include "game/orig_building.h"
#include "game/orig_combat.h"
#include "game/orig_events.h"
#include "game/orig_move.h"
#include "game/orig_orders.h"
#include "game/orig_production.h"
#include "game/orig_states.h"
#include "game/original_tables.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <queue>

namespace d2k {

namespace {

// 0x8d5fb0 disasm 0x8d666f-0x8d668c: fild, fsqrt, fistp under a control word with RC = 11 (chop)
uint32_t sqrt_8d5fb0(int dx, int dy) {
    return isqrt64(static_cast<uint64_t>(static_cast<int64_t>(dx) * dx + static_cast<int64_t>(dy) * dy));
}

// 0x8d5fb0.c:203-211: every .MAP square with bit 0x1000 draws its concrete tile (rand % 3) * 0x14 + 0x28b,
// row-major, before the special layer is read (so before the bloom draws below).
void draw_map_concrete(GameWorld& w) {
    for (const uint32_t idx : w.mission.map_concrete_cells) {
        if (idx >= w.mission.tiles.size()) continue;
        const uint32_t r = w.sim_rand();
        w.mission.tiles[idx].tile_index = static_cast<uint16_t>((r % 3u) * 0x14u + 0x28bu);
    }
}

// The timed-object timer of a .MAP bloom (0x8d5fb0.c:287-298 extended, .c:533-562 0x29..0x2d): one draw,
// 2000 + r % 1000; the extended mode 6 draws and then uses 1; a fixed timer draws nothing.
int map_bloom_timer(GameWorld& w, int t) {
    if (t != 0 && t != -1) return t;
    const int r = static_cast<int>(w.sim_rand());
    return t == -1 ? 1 : r % 1000 + 2000;
}

}  // namespace

// 0x456210(side, type, x, y, 0, mask): concrete on the mask squares inside the map; a square that takes it
// (free, buildable, no spice, not concrete yet: orig_456210_concrete_tile) gets +9 = 0, one sim_rand for its
// graphic and the side bits. .c:24-30 reveal (0x44e330) is the local side's in the original; [bridge] ours
// reveals for the side (per-side explored mask).
void GameWorld::lay_concrete_456210(uint8_t side, const BuildingTemplate& bt, int x, int y, uint32_t mask,
                                    const GameData& gd) {
    static constexpr uint16_t kSlab[3] = {0x28Bu, 0x29Fu, 0x2B3u};
    for (int dy = 0; dy < 4; ++dy) {
        for (int dx = 0; dx < 4; ++dx) {
            if ((mask & (1u << (dy * 4 + dx))) == 0) continue;
            const int cx = x + dx, cy = y + dy;
            if (!mission.in_bounds(cx, cy)) continue;                     // .c:31-33
            reveal_44e330(side, bt, cx, cy, gd);                          // .c:36-40
            auto& cell = mission.at(cx, cy);
            if (!origmap::orig_456210_concrete_tile(cell.oflags, side & 7u)) continue;   // .c:43, :60-62
            cell.tile_damage = 0;                                         // .c:44 +9
            cell.tile_index = kSlab[sim_rand() % 3u];                     // .c:45-58
            cell.has_concrete = true;                                     // [bridge] our mirrors
            cell.spice_level = 0;
            cell.crater_idx = -1;
            cell.flags = (cell.flags & ~(7u << 17)) | ((static_cast<uint32_t>(side) & 7u) << 17) | 0x800u;
        }
    }
}

// 0x4563b0(side, type, x, y, p5, p6, p7) -> 0x8d35e0 -> 0x4563ef for a building the map makes: counters (.c:51-52),
// concrete when p5 or a yard with p6 == 0 and the template lacks 0x400000 (.c:66-71, mask +0x50), 0x44dac0
// (+9 = 0 on the +0x50 squares; hp from the +0x54 squares with concrete, 0x8000 when some lack it, .c:83-87),
// the rest of 0x4563ef (orig_4563ef_init: state, flags, index, primary slot, crane, 0x44dbd0), the skirt
// (.c:231-233) and, for a refinery with p6 == 0, the free harvester delivery (.c:195-212).
// 0x44dac0.c:22-24: the damage byte (+9) of every square of the template's +0x50 mask is reset ([guard] the
// binary writes squares off the map unchecked)
void GameWorld::clear_damage_44dac0(const BuildingTemplate& bt, int x, int y) {
    for (int k = 0; k < 16; ++k) {
        if ((bt.foundation_mask & (1u << k)) == 0) continue;
        const int cx = (x & 0xff) + (k & 3), cy = (y & 0xff) + (k >> 2);
        if (mission.in_bounds(cx, cy)) mission.at(cx, cy).tile_damage = 0;
    }
}

int GameWorld::create_building_4563b0(uint8_t side, int type, int x, int y, bool p5, bool p6, bool p7,
                                      const GameData& gd) {
    if (type < 0 || type >= static_cast<int>(gd.buildings.size())) return -1;   // "Invalid building type" (logged)
    const auto& bt = gd.buildings[static_cast<size_t>(type)];
    const uint8_t s = side & 7u;
    if (side_present[s] == 0) return -1;                              // disasm 0x4563c6-0x4563ce +0x24250
    // disasm 0x4563d6-0x4563df: the object index from the side's pool (0x46bd40); a full pool makes nothing
    // (0x4569ae "ReachedUnitLimit" message, not shown, as in orig_455870_add_unit)
    const uint16_t idx = origmove::orig_46bd40_alloc_index(*this, s);
    if (idx == 0xFFFFu) return -1;
    ++side_buildings_built[s];                                        // .c:51 +0x24784
    if (type < 100) ++type_stats.bldgs_built[s][static_cast<size_t>(type)];   // .c:52 +0x24878[type]
    const bool exempt = (bt.default_bldg_flags & 0x400000u) != 0;
    if (!exempt && (p5 || (bt.behavior == 2 && !p6))) lay_concrete_456210(s, bt, x, y, bt.foundation_mask, gd);
    clear_damage_44dac0(bt, x, y);                                    // 0x44dac0
    int total = 0, conc = 0;
    for (int dy = 0; dy < 4; ++dy) {
        for (int dx = 0; dx < 4; ++dx) {
            const uint32_t bit = 1u << (dy * 4 + dx);
            const int cx = (x & 0xff) + dx, cy = (y & 0xff) + dy;
            const bool in = mission.in_bounds(cx, cy);                    // [guard] the original reads unchecked
            if ((bt.impassable_mask & bit) != 0) {
                ++total;
                if (in && (mission.at(cx, cy).oflags & 0x800u) != 0) ++conc;
            }
        }
    }
    BuildingEntity b;
    b.id = mission.next_entity_id++;
    b.side = s;
    b.type = static_cast<uint8_t>(type);
    b.tile_x = x & 0xff;
    b.tile_y = y & 0xff;
    b.max_hp = bt.max_hp;
    b.hp = bt.max_hp;                                                 // .c:44 +0x24 = template hp
    if (!exempt && total > 0) {                                       // [guard] total 0 divides by zero
        b.hp = ((conc * bt.max_hp) >> 1) / total + bt.max_hp / 2;
        if (conc != total) b.degrades_no_concrete = true;             // +0x28 |= 0x8000
    }
    b.upgrade_level = economy[s].group_upgrade_level[bt.building_group % 24u];   // [mirror] of +0x24544
    b.map_no_free_harvester = p6;
    b.obj_index = idx;
    b.obj_pool_side = s;
    mission.buildings.push_back(b);
    const int bi = static_cast<int>(mission.buildings.size()) - 1;
    origbldg::orig_4563ef_init(*this, gd, bi, p5, p7);
    if ((bt.default_bldg_flags & 0x200000u) != 0) mission.add_building_skirt(x & 0xff, y & 0xff, bt);
    if (bt.behavior == 4 && !p6) origair::orig_4563ef_free_harvester(*this, gd, s, x & 0xff, y & 0xff);
    return bi;
}

int GameWorld::add_building_4563b0(uint8_t side, int type, int x, int y, bool p5, bool p6, bool p7,
                                   const GameData& gd) {
    const int bi = create_building_4563b0(side, type, x, y, p5, p6, p7, gd);
    if (bi < 0) return bi;
    const uint8_t s = side & 7u;
    const auto& bt = gd.buildings[static_cast<size_t>(type)];
    // [bridge] our occupancy / power / storage mirrors, and the side's reveal (0x4563ef.c: 0x44e330 for the local
    // side; ours keeps a mask per side)
    rebuild_occupancy(gd);
    recalc_power(s, gd);
    update_spice_storage(s, gd);
    if (bt.sight_range > 0) reveal_44e330(s, bt, x & 0xff, y & 0xff, gd);
    validate_side_queues_and_prereqs(s, gd);                         // 0x4563ef.c:135 0x46be50
    if (s == player_side()) refresh_viewer_sidebar_lists(gd);
    return bi;
}

// The map's objects, as 0x8d5fb0 makes them: the special-layer scan in row-major order (blooms and crates
// with their draws, extended buildings 0x4563b0(side, type, x, y, 1, sp >> 10 & 1, 0) and units 0x455870),
// then, for a campaign mission, the TILEDATA list in order (.c:611-664: units 0x455870(side, MyVersionOfUnit),
// buildings 0x4563b0(side, MyVersionOfBuilding, x, y, 1, 0, 0), groups 200..202 skipped). Skirmish / MP make
// only the TILEDATA worms, per player (orig_8d5fb0_map_worms).
void GameWorld::create_map_objects(const GameData& gd, bool campaign) {
    for (const auto& e : mission.map_scan) {
        switch (e.kind) {
            case MapScanEntry::kBloom: {
                const auto& bs = mission.bloom_seeds[e.index];
                const int btimer = map_bloom_timer(*this, bs.timer);  // .c:287 / .c:533-562
                spice_blooms.push_back({bs.tile_x, bs.tile_y, btimer, bs.respawns, bs.matured, bs.stage, true, bs.ext_data});
                if (mission.in_bounds(bs.tile_x, bs.tile_y)) mission.at(bs.tile_x, bs.tile_y).flags |= 0x1000u;   // [mirror]
                break;
            }
            case MapScanEntry::kCrate: {
                const auto& cs = mission.crate_seeds[e.index];
                crates.push_back({cs.tile_x, cs.tile_y, cs.kind, true, 50, 0x7FFFFFFF, cs.ext_data, cs.image});
                if (mission.in_bounds(cs.tile_x, cs.tile_y)) mission.at(cs.tile_x, cs.tile_y).flags |= 0x1000u;   // [mirror]
                break;
            }
            case MapScanEntry::kExtBuilding: {                         // .c:323-361
                const int type = e.sp & 0x7f;
                const uint8_t side = static_cast<uint8_t>((e.sp >> 7) & 7u);
                const int bi = create_building_4563b0(side, type, e.x, e.y, true, ((e.sp >> 10) & 1u) != 0, false, gd);
                if (bi < 0) break;
                BuildingEntity& b = mission.buildings[static_cast<size_t>(bi)];
                if (gd.buildings[static_cast<size_t>(type)].behavior == 0x10) {
                    b.turret_facing = static_cast<uint8_t>((e.sp >> 7) & 0x18u);   // +0x21
                } else if ((e.sp & 0x800u) != 0) {
                    origbldg::orig_44b1f0_set_primary(*this, gd, side, b.id);
                }
                if ((e.sp & 0x1000u) != 0) mission.buildings[static_cast<size_t>(bi)].tag = 1;   // +0x0e
                if (gd.buildings[static_cast<size_t>(type)].behavior != 14 && mission.ai_init_bldgs[side].size() < 150)
                    mission.ai_init_bldgs[side].push_back({e.x, e.y, static_cast<uint8_t>(type)});   // [bridge] legacy list
                break;
            }
            case MapScanEntry::kExtUnit: {                             // .c:362-399
                const int type = e.sp & 0x3f;
                const uint8_t side = static_cast<uint8_t>((e.sp >> 6) & 7u);
                if (type >= static_cast<int>(gd.units.size())) break;  // "Invalid unit type" (logged)
                const int ui = origair::orig_455870_add_unit(*this, gd, side, static_cast<uint8_t>(type), e.x, e.y, e.x, e.y);
                if (ui < 0) break;
                UnitEntity& u = mission.units[static_cast<size_t>(ui)];
                const uint8_t f = static_cast<uint8_t>((e.sp >> 7) & 0x1cu);
                u.facing = u.turret_facing = u.idle_turret_goal = f;    // +0x54 / +0x55 / +0x56
                if ((e.sp & 0x1000u) != 0) { u.uflags |= 0x10u; u.crate_stealthed = true; }   // +0x08 |= 0x10
                if ((e.sp & 0x2000u) != 0) u.tag = 1;                   // +0x0e
                break;
            }
            case MapScanEntry::kDrawOnly:
                (void)map_bloom_timer(*this, 0);                       // .c:535-564, 0x44e8e0 then finds no slot
                break;
            default:
                break;
        }
    }
    if (!campaign) return;
    for (const auto& d : mission.map_tiledata) {
        const uint8_t side = static_cast<uint8_t>((d.td >> 16) & 0xffu) & 7u;   // [guard] 0x4a4660 logs a side > 7
        const uint8_t house = mission.side_house[side] & 7u;
        if ((d.td & 0x80000000u) == 0) {                               // .c:617-643
            const int type = MissionState::resolve_unit_for_house(static_cast<uint8_t>(d.td & 0xffu), house, gd);
            if (type < 0) continue;
            origair::orig_455870_add_unit(*this, gd, side, static_cast<uint8_t>(type), d.x, d.y, d.x, d.y);
            continue;
        }
        if (static_cast<uint32_t>((d.td & 0xffffu) - 200u) < 3u) continue;   // .c:646
        const int type = MissionState::resolve_building_for_house(static_cast<uint8_t>(d.td & 0xffu), house, gd);
        const int bi = create_building_4563b0(side, type, d.x, d.y, true, false, false, gd);   // .c:647-665
        if (bi >= 0 && gd.buildings[static_cast<size_t>(type)].behavior != 14 && mission.ai_init_bldgs[side].size() < 150)
            mission.ai_init_bldgs[side].push_back({d.x, d.y, static_cast<uint8_t>(type)});   // [bridge] legacy list
    }
}

// Skirmish / MP (0x8d5fb0.c:889-925, after each player's base): every TILEDATA unit whose house version is a
// sandworm (behaviour 5) counts; while the running count (over all players) is <= the worm setting
// DAT_006b9838, the worm is made there with 0x455870.
void GameWorld::orig_8d5fb0_map_worms(const GameData& gd, int* count) {
    for (const auto& d : mission.map_tiledata) {
        if ((d.td & 0x80000000u) != 0) continue;
        const uint8_t side = static_cast<uint8_t>((d.td >> 16) & 0xffu) & 7u;
        const int type = MissionState::resolve_unit_for_house(static_cast<uint8_t>(d.td & 0xffu), mission.side_house[side] & 7u, gd);
        if (type < 0 || gd.units[static_cast<size_t>(type)].behavior != 5) continue;
        ++*count;
        if (*count <= worms_level) {
            origair::orig_455870_add_unit(*this, gd, side, static_cast<uint8_t>(type), d.x, d.y, d.x, d.y);
        }
    }
}

namespace {

// Bridge between our UnitOrder layer and the ported combat states (not original; roadmap 6a).
// Units whose state is one of the ported combat states and whose order is one of ours that maps to
// it are driven by origcombat::orig_dispatch_combat_state.
bool combat_dispatch_eligible(const UnitEntity& u, const GameData& gd) {
    if (!u.alive || u.airlifted || u.type >= gd.units.size()) return false;
    if (u.st < OrigState::Idle || u.st > OrigState::AttackTile) return false;
    switch (u.order) {
        case UnitOrder::Idle:
        case UnitOrder::Guard:
        case UnitOrder::AttackUnit:
        case UnitOrder::AttackBuilding:
        case UnitOrder::AttackGround:
        case UnitOrder::CaptureBuilding:  // engineers / saboteurs: state 5 -> 0x496d10.c:40-69 -> 0x17
            return true;
        default:
            return false;  // harvest, repair, deploy: orig_states.cpp
    }
}

// After the original state code ran: our order follows the state it left.
void sync_order_from_combat_state(UnitEntity& u, const GameData& gd) {
    if (!u.alive) return;
    const uint8_t beh = (u.type < gd.units.size()) ? gd.units[u.type].behavior : 0;
    switch (u.st) {
        case OrigState::Idle: u.order = UnitOrder::Idle; break;
        case OrigState::AttackTarget: u.order = UnitOrder::Guard; break;
        case OrigState::AttackUnit: u.order = UnitOrder::AttackUnit; break;
        case OrigState::AttackBuilding:
            // engineers / saboteurs attacking a building: our CaptureBuilding order (0x496d10.c:40-69)
            u.order = (beh == 3 || beh == 4) ? UnitOrder::CaptureBuilding : UnitOrder::AttackBuilding;
            break;
        case OrigState::AttackTile: u.order = UnitOrder::AttackGround; break;
        case OrigState::Move:
            // 0x497b90.c:465-472 lost target: state 7 toward +0x48/+0x49 (prevState 1)
            u.order = UnitOrder::Move;
            u.path.assign(1, TileCoord{u.dest_x, u.dest_y});
            u.path_index = 0;
            u.bridge_goal_x = static_cast<int16_t>(u.dest_x);
            u.bridge_goal_y = static_cast<int16_t>(u.dest_y);
            break;
        case OrigState::ClearObstacle:
            // GetNextSquare 0x4936a0.c:197-207 entered state 10 inside a combat state's MoveUnit
            if (u.order != UnitOrder::ClearObstacle) {
                u.saved_order = u.order;
                u.order = UnitOrder::ClearObstacle;
                u.target_ground_x_fp = (u.dest_x * 32 + 16) << 16;
                u.target_ground_y_fp = (u.dest_y * 32 + 16) << 16;
            }
            break;
        default:
            return;  // 9 MoveAside etc.: the order waits for SetState(prevState)
    }
    u.bridge_order = u.order;
    if (u.st >= OrigState::AttackTarget && u.st <= OrigState::AttackTile) {
        // states 3..6 drive +0x48/+0x49 themselves: our goal mirrors it
        if (u.dest_x != u.bf_x || u.dest_y != u.bf_y) {
            u.path.assign(1, TileCoord{u.dest_x, u.dest_y});
            u.bridge_goal_x = static_cast<int16_t>(u.dest_x);
            u.bridge_goal_y = static_cast<int16_t>(u.dest_y);
        } else {
            u.path.clear();
            u.bridge_goal_x = u.bridge_goal_y = -1;
        }
        u.path_index = 0;
    }
}

int house_bit_for_side(uint8_t house_id) {
    // 0=Atreides(1), 1=Harkonnen(2), 2=Ordos(4), 3=Emperor(8), 4=Fremen(16), 5=Smuggler(32), 6=Mercenary(64)
    return 1 << (house_id & 7);
}

}  // namespace

GameWorld::GameWorld() = default;
GameWorld::~GameWorld() = default;
GameWorld::GameWorld(GameWorld&&) noexcept = default;
GameWorld& GameWorld::operator=(GameWorld&&) noexcept = default;

bool GameWorld::load_mission(const std::string& data_dir, const std::string& code,
                             const GameData& gd, AudioEngine* audio, uint32_t seed) {
    if (!mission.load_mission(data_dir, code, gd)) return false;

    builtin_ai.reset();  // Campaign missions strictly run original 1998 CAI only.
    projectiles.clear();
    corpses.clear();
    explosions.clear();
    crates.clear();
    spice_blooms.clear();
    orig_unit_regs.clear();
    orig_bldg_regs.clear();
    worm_particles.clear();
    superweapon_charge = 0;
    superweapon_targeting = false;
    superweapon_target_unit = 24;
    airstrike_charge = 0;
    airstrike_targeting = false;
    cam_jump_pending = false;
    scroll_lock_tick = 0;   // 0x8d5fb0.c:93 / 0x8d8930.c:33
    is_skirmish = false;
    is_multiplayer = false;
    side_active.fill(false);
    side_is_human.fill(false);
    side_is_spectator.fill(false);
    side_handicap.fill(1);
    side_defeated.fill(false);
    side_present.fill(1);
    side_finish_rank.fill(0);
    draw_proposed.fill(false);
    for (auto& sn : side_names) sn.clear();
    next_elimination_rank = 0;
    elim_rank.fill(0xff);                                             // 0x4481b0
    elim_counter = 0;                                                 // 0x4470a0.c:87
    match_ended_draw = false;
    ai_takeover_occurred = false;
    pending_orders.clear();
    sp_order_seq = 0;
    crates_enabled = false;
    sidebar_mode = SidebarMode::Main;
    starport_tab = false;
    starport_purchase_queued = false;
    upgrade_paused = false;
    cached_return_to_spice = (gd.vars.return_credits_to_spice_storage != 0);
    cached_player_storage_cap = 0;
    radar_toggled_crest = false;
    radar_view_mode = 0;
    placing_building = false;
    sell_mode = false;
    repair_mode = false;
    last_event_x = -1;
    last_event_y = -1;
    move_puffs = {};
    selling_visuals.clear();
    dying_vehicles.clear();
    attack_flash_ticks = 0;
    primary_flash_ticks = 0;
    screen_shake_ticks = 0;
    screen_shake_y = 0;
    prev_viewer_power_pct = -1;
    viewer_radar_latched = false;
    worm_particles.clear();
    side_casualties.fill(0);
    side_buildings_lost.fill(0);
    side_buildings_built.fill(0);
    side_units_built.fill(0);
    side_units_total.fill(0);
    side_enemy_units_killed.fill(0);
    side_enemy_bldgs_killed.fill(0);
    type_stats = OrigSideTypeStats{};   // roadmap 9b per-type CSide counters (0x46b990 zeroes the CSide)
    bldg_scroll = 0;
    unit_scroll = 0;
    outcome = MissionOutcome::Playing;
    outcome_ticks = 0;
    tick = 0;
    sim_seed = seed;                                                  // DAT_004ed870 (see world.h)

    const uint8_t ps = player_side();
    side_active[ps] = true;
    side_is_human[ps] = true;
    auto init_side_starport_icons = [&](uint8_t s, SideEconomy& ec) {
        ec.starport_icons.fill(-1);
        ec.starport_prices.fill(0);
        ec.starport_stock.fill(0);     // a new side starts empty (0x46b990 zeroes the CSide)
        ec.starport_basket.fill(0);
        ec.starport_price_timer = 0;
        ec.starport_stock_timer = 0;
        const uint8_t hid = mission.side_house[s & 7u] & 7u;
        int n_icons = 0;
        for (int uid = 0; uid < static_cast<int>(gd.units.size()) && n_icons < 8; ++uid) {
            if (gd.units[uid].starport_available == 0) continue;
            const int r_uid = MissionState::resolve_unit_for_house(gd.units[uid].unit_group, hid, gd);
            if (r_uid < 0 || r_uid >= 60) continue;
            bool dup = false;
            for (int k = 0; k < n_icons; ++k) if (ec.starport_icons[k] == r_uid) dup = true;
            if (!dup) ec.starport_icons[n_icons++] = r_uid;
        }
    };

    for (int s = 0; s < 8; ++s) {
        economy[s] = SideEconomy{};
        init_side_starport_icons(static_cast<uint8_t>(s), economy[s]);
        economy[s].cash = std::max(0, mission.side_cash[s]);
        const auto& aic = mission.ai_sides[s];
        economy[s].berserk = aic.berserk;
        (void)aic;   // [8a] ActivateAI 0x41b250 (its 3 draws, timers, build rate) runs at the end of the load
    }

    // Derive spice_goal from actual .MIS HARVESTED condition (type 8) if present
    spice_goal = 0;
    for (const auto& c : mission.conditions) {
        const uint8_t hside = (c.unit_type != 0) ? (c.side & 7u) : ps;
        if (c.type == 8 && hside == ps && c.arg2 > 0) {
            spice_goal = static_cast<int>(c.arg2);
            break;
        }
    }

    // Initialize shroud & preserve pre-placed concrete (0x1000 & AddBuilding foundation slabs!)
    for (int ty = 0; ty < mission.height; ++ty) {
        for (int tx = 0; tx < mission.width; ++tx) {
            auto& tile = mission.at(tx, ty);
            tile.shroud = 1;
            tile.explored_mask = 0;
            tile.crater_idx = -1;
            tile.tile_damage = 0;
            tile.occupied_building = 0;
        }
    }

    // 0x8d5fb0: the .MAP concrete tiles (.c:203-211), then the special-layer scan and the TILEDATA list
    draw_map_concrete(*this);
    create_map_objects(gd, true);
    // [bridge] DAT_006b9838 (worm setting) for a campaign mission: 1 when the map made a sandworm
    worms_level = 0;
    for (const auto& u : mission.units) {
        if (u.alive && u.type < gd.units.size() && gd.units[u.type].behavior == 5) { worms_level = 1; break; }
    }
    rebuild_occupancy(gd);
    reveal_all_sides_initial(gd);

    for (uint8_t s = 0; s < 8; ++s) {
        recalc_power(s, gd);
    }
    refresh_buildable_lists(gd);

    // (states of the map units: ModelAddUnit above; our order layer follows the state)
    for (auto& u : mission.units) if (u.alive) origorders::mirror_order_from_state(*this, gd, u);
    // 0x8d5fb0 event part: run-time copy of the condition / event records, block and hook tables
    origevents::orig_8d5fb0_setup(*this);
    // 0x8d5fb0 LAB_008d7198 (.c:751-761): a campaign map ends with hook 0, no arguments
    origevents::orig_8e71a0_hook(*this, gd, audio, 0, 0, 0, 0, 0, 0, 0);
    origevents::orig_44f770_init_side_checks(*this, gd);   // 0x44f770 at game start (0x448550)
    // [8a] the CAI records (0x44f8e0 / 0x8d5fb0) and ActivateAI 0x41b250 for every AI record, after the
    // map objects exist (0x8d7600.c:827-833 / 0x8d7720.c:665-671 / 0x448550.c:455-461)
    for (uint8_t s = 0; s < 8; ++s) {
        AiSideConfig cfg = mission.ai_sides[s];
        if (side_is_human[s] || (!is_multiplayer && s == player_side())) cfg.ai_active = false;
        origai::init_record(*this, s, cfg);
    }
    origai::activate_all(*this, gd);
    return true;
}

bool GameWorld::load_skirmish(const std::string& data_dir, const SkirmishConfig& cfg,
                              const GameData& gd, AudioEngine* audio) {
    if (!mission.load_mission(data_dir, cfg.map_code, gd)) return false;

    builtin_ai.reset();
    mission.player_side = 0;
    projectiles.clear();
    corpses.clear();
    explosions.clear();
    crates.clear();
    spice_blooms.clear();
    orig_unit_regs.clear();
    orig_bldg_regs.clear();
    worm_particles.clear();
    superweapon_charge = 0;
    superweapon_targeting = false;
    superweapon_target_unit = 24;
    airstrike_charge = 0;
    airstrike_targeting = false;
    cam_jump_pending = false;
    scroll_lock_tick = 0;   // 0x8d5fb0.c:93 / 0x8d8930.c:33
    is_skirmish = true;
    is_multiplayer = false;
    side_active.fill(false);
    side_is_human.fill(false);
    side_is_spectator.fill(false);
    side_handicap.fill(1);
    side_defeated.fill(false);
    side_present.fill(1);
    side_finish_rank.fill(0);
    draw_proposed.fill(false);
    for (auto& sn : side_names) sn.clear();
    next_elimination_rank = 0;
    elim_rank.fill(0xff);                                             // 0x4481b0
    elim_counter = 0;                                                 // 0x4470a0.c:87
    match_ended_draw = false;
    ai_takeover_occurred = false;
    pending_orders.clear();
    sp_order_seq = 0;
    crates_enabled = cfg.crates_enabled;
    crate_spawn_timer = 750;
    sidebar_mode = SidebarMode::Main;
    starport_tab = false;
    starport_purchase_queued = false;
    upgrade_paused = false;
    cached_return_to_spice = (gd.vars.return_credits_to_spice_storage != 0);
    cached_player_storage_cap = 0;
    radar_toggled_crest = false;
    radar_view_mode = 0;
    difficulty = std::clamp(cfg.difficulty, 0, 2);
    worms_level = std::clamp(cfg.worms_level, 0, 3);
    placing_building = false;
    sell_mode = false;
    repair_mode = false;
    last_event_x = -1;
    last_event_y = -1;
    move_puffs = {};
    selling_visuals.clear();
    dying_vehicles.clear();
    attack_flash_ticks = 0;
    primary_flash_ticks = 0;
    screen_shake_ticks = 0;
    screen_shake_y = 0;
    prev_viewer_power_pct = -1;
    viewer_radar_latched = false;
    worm_particles.clear();
    side_casualties.fill(0);
    side_buildings_lost.fill(0);
    side_buildings_built.fill(0);
    side_units_built.fill(0);
    side_units_total.fill(0);
    side_enemy_units_killed.fill(0);
    side_enemy_bldgs_killed.fill(0);
    bldg_scroll = 0;
    unit_scroll = 0;
    outcome = MissionOutcome::Playing;
    outcome_ticks = 0;
    spice_goal = 0;
    mission.mission_timer = -1;
    for (auto& v : mission.ai_init_bldgs) v.clear();
    mission.load_practice_ai(data_dir);
    tick = 0;
    // DAT_004ed870 = the seed as given (GetTickCount / spawn.ini Seed in the original, no mixing, no extra
    // draws); 0 is the self-tests' fixed setup (seed 1, fixed houses and colours below)
    sim_seed = (cfg.random_seed != 0u) ? cfg.random_seed : 1u;

    // up to 7 AI opponents (kMaxMatchSides, world.h; the original's 0x8d5fb0 takes 8 players, every MP map has 8 flags)
    const int num_ai = std::clamp(cfg.num_ai, 1, kMaxMatchSides - 1);
    const int total_players = 1 + num_ai;
    next_elimination_rank = static_cast<uint8_t>(total_players);
    side_is_human[0] = true;
    for (int s = 0; s < 8; ++s) {
        side_active[s] = (s < total_players);
        // 0x8d5fb0.c:684-727: +1 cleared on all 8 records, then 1 for the AI sides; +3 (practice) stays as
        // _PRAC.MIS has it on every record (1), human seats included (they matter on an AI takeover)
        mission.ai_sides[s].ai_active = (s > 0 && s < total_players);
    }
    const uint8_t tech = static_cast<uint8_t>(std::clamp(cfg.tech_level, 1, 7));

    // a new game's CSides start zeroed (0x46b990) before the map makes anything for them
    for (int s = 0; s < 8; ++s) economy[s] = SideEconomy{};
    // 0x8d5fb0.c:531-532 (case 0x17): the player start flags of the special layer; our per-game tile state reset
    std::vector<TileCoord> all_flags;
    for (int y = 0; y < mission.height; ++y) {
        for (int x = 0; x < mission.width; ++x) {
            auto& cell = mission.at(x, y);
            cell.shroud = 1;
            cell.explored_mask = 0;
            cell.crater_idx = -1;
            cell.tile_damage = 0;
            cell.occupied_building = 0;
            if (cell.raw_special == 23) all_flags.push_back({x, y});
        }
    }

    // [modern] Skirmish.uil NetColour0,1,2,3,5,6 -> COLOURS.BIN palette indices {0, 1, 2, 3, 5, 6}
    const uint8_t* const kSkirmishPalettes = kNetSwatchToCol;
    const uint8_t p_col = kSkirmishPalettes[cfg.player_colour % 6u];

    mission.side_house[0] = cfg.player_house % 3;
    mission.side_color[0] = p_col;
    if (cfg.random_seed != 0u) {
        // 0x8d7720.c:438-500 (skirmish, before the map is read): each of the six player slots that is not
        // the human one draws rand & 7 until it is neither 4 nor 7, nor an earlier slot's colour, nor a
        // human slot's colour (all six slots, whatever the number of AI players)
        std::array<uint8_t, 6> slot_col{};
        slot_col[0] = p_col;
        for (int slot = 1; slot < 6; ++slot) {
            bool clash = true;
            while (clash) {
                uint8_t c = 0;
                do { c = static_cast<uint8_t>(sim_rand() & 7u); } while (c == 4u || c == 7u);
                clash = (c == slot_col[0]);
                for (int k = 0; k < slot; ++k) if (slot_col[static_cast<size_t>(k)] == c) clash = true;
                slot_col[static_cast<size_t>(slot)] = c;
            }
        }
        // [modern] the six slots use up all six lobby colours; a 7th / 8th side takes 4 / 7 (kNetSwatchToCol),
        // no extra draws, so games of up to six sides draw exactly as before
        for (int s = 1; s < total_players; ++s)
            mission.side_color[s] = (s < 6) ? slot_col[static_cast<size_t>(s)] : kNetSwatchToCol[s];
    } else {
        // [test] seed 0: fixed houses / colours for the self-tests
        int ai_col_cursor = 0;
        for (int s = 1; s < total_players; ++s) {
            mission.side_house[s] = static_cast<uint8_t>((cfg.player_house + s) % 3);
            while (ai_col_cursor < kNetSwatchCount && kSkirmishPalettes[ai_col_cursor] == p_col) ++ai_col_cursor;
            mission.side_color[s] = (ai_col_cursor < kNetSwatchCount) ? kSkirmishPalettes[ai_col_cursor++]
                                                                      : static_cast<uint8_t>(s & 7);
        }
    }
    // 0x8d5fb0: the map's concrete tiles (.c:203-211), then the special-layer scan (blooms, crates, extended
    // objects); a skirmish makes no TILEDATA objects except the worms below
    draw_map_concrete(*this);
    create_map_objects(gd, false);
    // 0x8d5fb0.c:708-727: then each AI side draws its house, rand % 3
    if (cfg.random_seed != 0u) {
        for (int s = 1; s < total_players; ++s) mission.side_house[s] = static_cast<uint8_t>(sim_rand() % 3u);
    }
    mission.side_tech.fill(tech);
    mission.events.clear();
    mission.conditions.clear();

    // Free-for-all diplomacy (exact DUNE2000.DAT: 0=Friendly, 1=Hostile, 2=Neutral!)
    for (int a = 0; a < 8; ++a) {
        for (int b = 0; b < 8; ++b) {
            if (a == b) mission.diplomacy[a][b] = 0;
            else if (a < total_players && b < total_players) mission.diplomacy[a][b] = 1;
            else mission.diplomacy[a][b] = 2;
        }
    }

    // 0x44f8e0.c:184-192: AI starting cash 7000 / 10500 / 14000 by difficulty
    const int ai_start_cash = (difficulty == 0) ? 7000 : (difficulty == 2) ? 14000 : 10500;
    for (int s = 0; s < 8; ++s) {
        economy[s].starport_icons.fill(-1);
        const uint8_t hid = mission.side_house[s & 7u] & 7u;
        int n_icons = 0;
        for (int uid = 0; uid < static_cast<int>(gd.units.size()) && n_icons < 8; ++uid) {
            if (gd.units[uid].starport_available == 0) continue;
            const int r_uid = MissionState::resolve_unit_for_house(gd.units[uid].unit_group, hid, gd);
            if (r_uid < 0 || r_uid >= 60) continue;
            bool dup = false;
            for (int k = 0; k < n_icons; ++k) if (economy[s].starport_icons[k] == r_uid) dup = true;
            if (!dup) economy[s].starport_icons[n_icons++] = r_uid;
        }
        economy[s].cash = (s == static_cast<int>(mission.player_side))
                              ? std::clamp(cfg.start_cash, 0, 50000)
                              : ai_start_cash;
        const auto& aic = mission.ai_sides[s];
        (void)aic;   // [8a] ActivateAI 0x41b250 (its 3 draws, timers, build rate) runs at the end of the load
    }

    // 0x8d5fb0.c:779-780 divides by the flag count ([guard] a map without flags is refused); with fewer
    // flags than players the farthest search finds nothing and the player takes the last pick (.c:932-967)
    if (all_flags.empty()) return false;

    // Spawn flag selection (exact 0x8d5fb0.c:779-967):
    // - Live gameplay (cfg.random_seed != 0): pick Side 0's flag randomly across all map flags, then pick every subsequent
    //   side via greedy farthest-point maximin so two sides NEVER spawn on the same rock plateau
    // - Self-test (cfg.random_seed == 0): deterministic SW-first farthest-point selection for reproducible tests.
    std::vector<TileCoord> chosen;
    if (cfg.random_seed != 0u && !all_flags.empty()) {
        std::vector<uint8_t> flag_used(all_flags.size(), 0u);
        const int first_idx = static_cast<int>(sim_rand() % static_cast<uint32_t>(all_flags.size()));
        flag_used[first_idx] = 1u;
        chosen.push_back(all_flags[first_idx]);
        int pick = first_idx;   // 0x8d5fb0.c:933-966: local_5e3c keeps the last pick when nothing beats 0
        while (static_cast<int>(chosen.size()) < total_players) {
            uint32_t best_min_d = 0;
            for (int i = 0; i < static_cast<int>(all_flags.size()); ++i) {
                if (flag_used[i]) continue;
                uint32_t min_d = 0xfffffu;
                for (const auto& c : chosen) {
                    const uint32_t d = sqrt_8d5fb0(all_flags[i].x - c.x, all_flags[i].y - c.y);
                    if (d < min_d) min_d = d;
                }
                if (best_min_d < min_d) {  // strict: the lowest flag index wins a tie
                    best_min_d = min_d;
                    pick = i;
                }
            }
            flag_used[pick] = 1u;
            chosen.push_back(all_flags[pick]);
        }
    } else {
        chosen.push_back(all_flags.back());  // e.g. SW rock plateau for deterministic self-tests
        while (static_cast<int>(chosen.size()) < total_players) {
            int best_idx = 0;
            int best_min_d2 = -1;
            for (int i = 0; i < static_cast<int>(all_flags.size()); ++i) {
                int min_d2 = std::numeric_limits<int>::max();
                for (const auto& c : chosen) {
                    const int dx = all_flags[i].x - c.x;
                    const int dy = all_flags[i].y - c.y;
                    const int d2 = dx * dx + dy * dy;
                    if (d2 < min_d2) min_d2 = d2;
                }
                if (min_d2 > best_min_d2) {
                    best_min_d2 = min_d2;
                    best_idx = i;
                }
            }
            chosen.push_back(all_flags[best_idx]);
        }
    }

    // 0x8d5fb0.c:782-889 for every player in order
    const int start_units = std::clamp(cfg.unit_count, 0, 10);
    const int tech_idx = std::clamp(static_cast<int>(tech), 0, 9);
    int worm_count = 0;                                               // .c:774 local_5e40
    for (int s = 0; s < total_players; ++s) {
        orig_8d5fb0_place_player(static_cast<uint8_t>(s), static_cast<uint8_t>(mission.side_house[s] % 3),
                                 chosen[s].x, chosen[s].y, tech_idx, start_units, gd);
        orig_8d5fb0_map_worms(gd, &worm_count);                       // .c:889-925 after each player
    }
    origbldg::orig_init_untracked(*this, gd);   // [bridge] no-op unless a test added raw buildings
    rebuild_occupancy(gd);
    reveal_all_sides_initial(gd);
    for (uint8_t s = 0; s < 8; ++s) recalc_power(s, gd);
    refresh_buildable_lists(gd);
    hud_messages.clear();

    // 0x8d5fb0 event part: run-time copy of the condition / event records, block and hook tables
    origevents::orig_8d5fb0_setup(*this);
    origevents::orig_44f770_init_side_checks(*this, gd);   // 0x44f770 at game start (0x448550)
    // [8a] the CAI records (0x44f8e0 / 0x8d5fb0) and ActivateAI 0x41b250 for every AI record, after the
    // map objects exist (0x8d7600.c:827-833 / 0x8d7720.c:665-671 / 0x448550.c:455-461)
    for (uint8_t s = 0; s < 8; ++s) {
        AiSideConfig cfg = mission.ai_sides[s];
        if (side_is_human[s] || (!is_multiplayer && s == player_side())) cfg.ai_active = false;
        origai::init_record(*this, s, cfg);
    }
    origai::activate_all(*this, gd);
    if (cfg.use_modern_ai) {
        const uint32_t ai_seed = (cfg.random_seed != 0u) ? cfg.random_seed : 1u;
        uint8_t ext_mask = 0;
        const int llm_n = std::clamp(cfg.llm_ai_count, 0, num_ai);
        for (int k = 1; k <= llm_n && k < 8; ++k) ext_mask |= static_cast<uint8_t>(1u << k);
        builtin_ai = std::make_unique<ai_league::BuiltinAiManager>();
        builtin_ai->setup_skirmish(*this, ai_seed, static_cast<uint8_t>(difficulty), ext_mask);
        if (!builtin_ai->any_active()) builtin_ai.reset();
    }
    if (audio) audio->play_sample(gd.sample_wav_by_key("S_MPLAYGAME"), false);           // S_MPLAYGAME via 0x46f820(id, 0, 0, 0)
    return true;
}

bool GameWorld::load_multiplayer(const std::string& data_dir, const MultiplayerMatchConfig& cfg,
                                 const GameData& gd, AudioEngine* audio) {
    if (!mission.load_mission(data_dir, cfg.map_code, gd)) return false;

    builtin_ai.reset();
    mission.player_side = cfg.local_viewer_side & 7u;
    projectiles.clear();
    corpses.clear();
    explosions.clear();
    crates.clear();
    spice_blooms.clear();
    orig_unit_regs.clear();
    orig_bldg_regs.clear();
    worm_particles.clear();
    superweapon_charge = 0;
    superweapon_targeting = false;
    superweapon_target_unit = 24;
    airstrike_charge = 0;
    airstrike_targeting = false;
    cam_jump_pending = false;
    scroll_lock_tick = 0;   // 0x8d5fb0.c:93 / 0x8d8930.c:33
    is_skirmish = true;
    is_multiplayer = true;
    crates_enabled = cfg.crates_enabled;
    crate_spawn_timer = 750;
    sidebar_mode = SidebarMode::Main;
    starport_tab = false;
    starport_purchase_queued = false;
    upgrade_paused = false;
    cached_return_to_spice = (gd.vars.return_credits_to_spice_storage != 0);
    cached_player_storage_cap = 0;
    radar_toggled_crest = false;
    radar_view_mode = 0;
    difficulty = 1;  // [modern] one difficulty for every peer
    difficulty = std::clamp(cfg.ai_difficulty, 0, 2);
    worms_level = std::clamp(cfg.worms_level, 0, 3);
    placing_building = false;
    sell_mode = false;
    repair_mode = false;
    shroud_enabled = true;
    last_event_x = -1;
    last_event_y = -1;
    move_puffs = {};
    selling_visuals.clear();
    dying_vehicles.clear();
    attack_flash_ticks = 0;
    primary_flash_ticks = 0;
    screen_shake_ticks = 0;
    screen_shake_y = 0;
    prev_viewer_power_pct = -1;
    viewer_radar_latched = false;
    worm_particles.clear();
    side_casualties.fill(0);
    side_buildings_lost.fill(0);
    side_buildings_built.fill(0);
    side_units_built.fill(0);
    side_units_total.fill(0);
    side_enemy_units_killed.fill(0);
    side_enemy_bldgs_killed.fill(0);
    bldg_scroll = 0;
    unit_scroll = 0;
    outcome = MissionOutcome::Playing;
    outcome_ticks = 0;
    spice_goal = 0;
    mission.mission_timer = -1;
    for (auto& v : mission.ai_init_bldgs) v.clear();
    mission.load_practice_ai(data_dir);
    tick = 0;
    sim_seed = (cfg.random_seed != 0) ? cfg.random_seed : 1u;

    side_active.fill(false);
    side_is_human.fill(false);
    side_is_spectator.fill(false);
    side_handicap.fill(1);
    side_defeated.fill(false);
    side_present.fill(1);
    side_finish_rank.fill(0);
    draw_proposed.fill(false);
    for (auto& sn : side_names) sn.clear();
    match_ended_draw = false;
    ai_takeover_occurred = false;
    pending_orders.clear();
    sp_order_seq = 0;

    const uint8_t tech = static_cast<uint8_t>(std::clamp(cfg.tech_level, 1, 7));
    mission.side_tech.fill(tech);
    mission.events.clear();
    mission.conditions.clear();

    int active_combatants = 0;
    for (int s = 0; s < 8; ++s) {
        const auto& sl = cfg.slots[s];
        side_active[s] = sl.active;
        side_is_human[s] = sl.active && sl.is_human;
        side_is_spectator[s] = sl.active && sl.is_spectator;
        side_handicap[s] = sl.active ? (sl.handicap % 3u) : 1u;
        side_names[s] = sl.name;
        const bool is_ai = sl.active && !sl.is_human && !sl.is_spectator;
        mission.ai_sides[s].ai_active = is_ai;            // +3 practice stays as _PRAC.MIS has it (0x8d5fb0.c:684-727)
        if (sl.active) {
            // [modern] lobby "random" house (0xff), drawn before the map like the original's lobby choices
            mission.side_house[s] = (sl.house == 0xFFu)
                                        ? static_cast<uint8_t>(sim_rand() % 3u)
                                        : static_cast<uint8_t>(sl.house % 3u);
            mission.side_color[s] = sl.colour & 7u;
            if (!sl.is_spectator) ++active_combatants;
        } else {
            mission.side_house[s] = static_cast<uint8_t>(s % 3);
            mission.side_color[s] = static_cast<uint8_t>(s & 7);
        }
    }
    next_elimination_rank = static_cast<uint8_t>(std::max(0, active_combatants - 1));
    elim_rank.fill(0xff);                                             // 0x4481b0
    elim_counter = 0;                                                 // 0x4470a0.c:87

    for (int a = 0; a < 8; ++a) {
        for (int b = 0; b < 8; ++b) {
            if (a == b) {
                mission.diplomacy[a][b] = 0;
            } else if (side_active[a] && side_active[b] && !side_is_spectator[a] && !side_is_spectator[b]) {
                mission.diplomacy[a][b] = cfg.has_forced_alliances ? cfg.alliances[a][b] : 1u;
            } else {
                mission.diplomacy[a][b] = 2u;
            }
        }
    }

    const int start_cash = std::clamp(cfg.start_cash, 0, 50000);
    for (int s = 0; s < 8; ++s) {
        economy[s] = SideEconomy{};
        economy[s].starport_icons.fill(-1);
        const uint8_t hid = mission.side_house[s & 7u] & 7u;
        int n_icons = 0;
        for (int uid = 0; uid < static_cast<int>(gd.units.size()) && n_icons < 8; ++uid) {
            if (gd.units[uid].starport_available == 0) continue;
            const int r_uid = MissionState::resolve_unit_for_house(gd.units[uid].unit_group, hid, gd);
            if (r_uid < 0 || r_uid >= 60) continue;
            bool dup = false;
            for (int k = 0; k < n_icons; ++k) if (economy[s].starport_icons[k] == r_uid) dup = true;
            if (!dup) economy[s].starport_icons[n_icons++] = r_uid;
        }
        // [modern] our MP: the match's start cash for every player (the original's skirmish path,
        // 0x44f8e0.c:176-195, gives the non-local sides 7000 / 10500 / 14000 instead)
        economy[s].cash = (side_active[s] && !side_is_spectator[s]) ? start_cash : 0;
        const auto& aic = mission.ai_sides[s];
        (void)aic;   // [8a] ActivateAI 0x41b250 (its 3 draws, timers, build rate) runs at the end of the load
    }

    // 0x8d5fb0.c:531-532 (case 0x17): the player start flags; the map's concrete and bloom draws first
    std::vector<TileCoord> all_flags;
    for (int y = 0; y < mission.height; ++y) {
        for (int x = 0; x < mission.width; ++x) {
            auto& cell = mission.at(x, y);
            cell.shroud = 1;
            cell.explored_mask = 0;
            cell.crater_idx = -1;
            cell.tile_damage = 0;
            cell.occupied_building = 0;
            if (cell.raw_special == 23) {
                all_flags.push_back({x, y});
            }
        }
    }
    draw_map_concrete(*this);                                         // 0x8d5fb0.c:203-211
    create_map_objects(gd, false);                                    // the special-layer scan (no TILEDATA)
    // 0x8d5fb0.c:779-780 divides by the flag count ([guard] a map without flags is refused); with fewer
    // flags than players the farthest search finds nothing and the player takes the last pick (.c:932-967)
    if (all_flags.empty()) return false;

    // 0x8d5fb0.c:778-966: the first player draws rand % flags, each next one takes the free flag farthest
    // (fsqrt, chopped) from the nearest taken one; fixed lobby spawns ([modern]) are taken first
    std::vector<bool> flag_used(all_flags.size(), false);
    std::array<bool, 8> side_has_flag{};
    std::array<TileCoord, 8> side_flag{};
    std::vector<TileCoord> chosen;
    for (int s = 0; s < 8; ++s) {
        if (!side_active[s] || side_is_spectator[s]) continue;
        const int fixed_f = cfg.slots[s].fixed_spawn_idx;
        if (fixed_f >= 0 && fixed_f < static_cast<int>(all_flags.size()) && !flag_used[fixed_f]) {
            flag_used[fixed_f] = true;
            side_has_flag[s] = true;
            side_flag[s] = all_flags[fixed_f];
            chosen.push_back(side_flag[s]);
        }
    }
    int pick_idx = 0;
    for (int s = 0; s < 8; ++s) {
        if (!side_active[s] || side_is_spectator[s] || side_has_flag[s]) continue;
        if (chosen.empty()) {
            pick_idx = static_cast<int>(sim_rand() % static_cast<uint16_t>(all_flags.size()));
        } else {
            uint32_t best_min_d = 0;   // 0x8d5fb0.c:932-966 (pick_idx keeps the last pick when nothing beats 0)
            for (int i = 0; i < static_cast<int>(all_flags.size()); ++i) {
                if (flag_used[i]) continue;
                uint32_t min_d = 0xfffffu;
                for (const auto& c : chosen) {
                    const uint32_t d = sqrt_8d5fb0(all_flags[i].x - c.x, all_flags[i].y - c.y);
                    if (d < min_d) min_d = d;
                }
                if (best_min_d < min_d) {
                    best_min_d = min_d;
                    pick_idx = i;
                }
            }
        }
        flag_used[pick_idx] = true;
        side_flag[s] = all_flags[pick_idx];
        chosen.push_back(side_flag[s]);
    }

    // 0x8d5fb0.c:782-889 for every player in order
    const int start_units = std::clamp(cfg.unit_count, 0, 10);
    const int tech_idx = std::clamp(static_cast<int>(tech), 0, 9);
    int worm_count = 0;                                               // .c:774 local_5e40
    for (int s = 0; s < 8; ++s) {
        if (!side_active[s] || side_is_spectator[s]) continue;
        orig_8d5fb0_place_player(static_cast<uint8_t>(s), static_cast<uint8_t>(mission.side_house[s] % 3),
                                 side_flag[s].x, side_flag[s].y, tech_idx, start_units, gd);
        orig_8d5fb0_map_worms(gd, &worm_count);                       // .c:889-925 after each player
    }
    origbldg::orig_init_untracked(*this, gd);   // [bridge] no-op unless a test added raw buildings
    rebuild_occupancy(gd);
    reveal_all_sides_initial(gd);
    for (uint8_t s = 0; s < 8; ++s) {
        recalc_power(s, gd);
        validate_side_queues_and_prereqs(s, gd);
    }
    refresh_viewer_sidebar_lists(gd);
    hud_messages.clear();

    // 0x8d5fb0 event part: run-time copy of the condition / event records, block and hook tables
    origevents::orig_8d5fb0_setup(*this);
    origevents::orig_44f770_init_side_checks(*this, gd);   // 0x44f770 at game start (0x448550)
    // [8a] the CAI records (0x44f8e0 / 0x8d5fb0) and ActivateAI 0x41b250 for every AI record, after the
    // map objects exist (0x8d7600.c:827-833 / 0x8d7720.c:665-671 / 0x448550.c:455-461)
    for (uint8_t s = 0; s < 8; ++s) {
        AiSideConfig cfg = mission.ai_sides[s];
        if (side_is_human[s] || (!is_multiplayer && s == player_side())) cfg.ai_active = false;
        origai::init_record(*this, s, cfg);
    }
    origai::activate_all(*this, gd);
    if (cfg.use_modern_ai) {
        const uint32_t ai_seed = (cfg.random_seed != 0u) ? cfg.random_seed : 1u;
        builtin_ai = std::make_unique<ai_league::BuiltinAiManager>();
        builtin_ai->setup_skirmish(*this, ai_seed, static_cast<uint8_t>(difficulty), 0u);
        if (!builtin_ai->any_active()) builtin_ai.reset();
    }
    if (audio) audio->play_sample(gd.sample_wav_by_key("S_MPLAYGAME"), false);           // S_MPLAYGAME via 0x46f820(id, 0, 0, 0)
    return true;
}

void GameWorld::add_hud_message(const std::string& msg, int duration_ticks) {
    // [presentation] the HUD message list (AddMessage 0x425720 and the Gruntmods chat lines): newest first,
    // 32 kept, each with its expiry tick; not simulation state
    if (msg.empty()) return;
    std::string clean = msg;
    if (clean.size() > 127) clean.resize(127);
    const uint32_t exp = tick + static_cast<uint32_t>(std::max(1, duration_ticks));
    hud_messages.insert(hud_messages.begin(), HudMessage{std::move(clean), exp});
    if (hud_messages.size() > 32) {
        hud_messages.resize(32);
    }
}

void GameWorld::reveal_shroud_circle(int cx, int cy, int radius, const GameData& gd) {
    reveal_shroud_circle_for(player_side(), cx, cy, radius, gd);
}

void GameWorld::reveal_shroud_circle_for(uint8_t owner_side, int cx, int cy, int radius, const GameData& gd, bool with_allies) {
    // 0x44e3b0: radius 0 is CIRCLES.BIN circle 0 (one square, the centre); above 7 the original only logs
    // (.c:20-22) and reads past the table: [guard] clamped to 7
    if (radius < 0) return;
    const int r = std::clamp(radius, 0, 7);
    const auto& circle = gd.shroud_circles[r];
    const int span = 2 * r + 1;
    if (static_cast<int>(circle.size()) < span * span) return;

    uint8_t ally_bits = static_cast<uint8_t>(1u << (owner_side & 7u));
    for (uint8_t v = 0; v < 8 && with_allies; ++v) {
        if (is_allied(v, owner_side)) ally_bits |= static_cast<uint8_t>(1u << v);
    }
    const uint8_t ps_bit = static_cast<uint8_t>(1u << player_side());
    const bool affects_viewer = ((ally_bits & ps_bit) != 0);

    int idx = 0;
    for (int dy = -r; dy <= r; ++dy) {
        const int ty = cy + dy;
        for (int dx = -r; dx <= r; ++dx, ++idx) {
            const int tx = cx + dx;
            if (mission.in_bounds(tx, ty)) {
                auto& cell = mission.at(tx, ty);
                if (circle[idx] == 0) {
                    cell.explored_mask |= ally_bits;
                }
                if (affects_viewer) {
                    cell.shroud &= circle[idx];
                }
            }
        }
    }

    // [bridge] our per-side explored mask (the original keeps one shroud byte, the local player's, tile +8):
    // a square whose 0x44cd10 edge pattern is 0 counts as explored, as the viewer's shroud byte does below
    const int x0 = std::max(0, cx - r - 1);
    const int y0 = std::max(0, cy - r - 1);
    const int x1 = std::min<int>(mission.width, cx + r + 2);
    const int y1 = std::min<int>(mission.height, cy + r + 2);
    for (uint8_t v = 0; v < 8; ++v) {
        const uint8_t vbit = static_cast<uint8_t>(1u << v);
        if ((ally_bits & vbit) == 0) continue;
        auto is_unexp = [&](int x, int y) -> bool {
            if (x < 0 || y < 0 || x >= mission.width || y >= mission.height) return true;
            return (mission.at(x, y).explored_mask & vbit) == 0;
        };
        for (int y = y0; y < y1; ++y) {
            for (int x = x0; x < x1; ++x) {
                auto& cell = mission.at(x, y);
                if ((cell.explored_mask & vbit) != 0) continue;
                uint8_t mask = 0;
                if (is_unexp(x - 1, y - 1)) mask |= 0x01;
                if (is_unexp(x,     y - 1)) mask |= 0x02;
                if (is_unexp(x + 1, y - 1)) mask |= 0x04;
                if (is_unexp(x - 1, y))     mask |= 0x08;
                if (is_unexp(x + 1, y))     mask |= 0x10;
                if (is_unexp(x - 1, y + 1)) mask |= 0x20;
                if (is_unexp(x,     y + 1)) mask |= 0x40;
                if (is_unexp(x + 1, y + 1)) mask |= 0x80;
                if (kShroudAutotileLut[mask] == 0) {
                    cell.explored_mask |= vbit;
                }
            }
        }
    }

    if (affects_viewer) {
        update_shroud_tiles(cx - r - 1, cy - r - 1, cx + r + 2, cy + r + 2);
    }
}

void GameWorld::reveal_44e330(uint8_t side, const BuildingTemplate& bt, int x, int y, const GameData& gd) {
    // 0x44e330(type, x, y): 0x44e3b0 at x + (template +0x87 >> 6), y + (template +0x86 >> 6), radius +0x0e
    // (callers: 0x4563ef.c:190 / 0x456210.c:36 / 0x49f4d0 only for the local side: the side alone, no allies)
    reveal_shroud_circle_for(side, x + (bt.raw[0x87] >> 6), y + (bt.raw[0x86] >> 6), bt.raw[0x0e], gd, false);
}

void GameWorld::orig_44cff0_reveal_units(const GameData& gd) {
    // 0x44cff0: DAT_0054804c + 1; every ground unit (side list +8, not the aircraft list +0x18) of a side
    // that is not the viewer's enemy, whose +0x8c & 7 equals it, with a sight range (template +0x10) and not
    // carried (+0x08 & 0x100), reveals its circle at blockTo (+0x4c / +0x4d) by 0x44e3b0. Our shroud is kept
    // per side, so each unit reveals for its own side and that side's allies (reveal_shroud_circle_for).
    ++shroud_counter;
    const uint32_t k = static_cast<uint32_t>(shroud_counter) & 7u;    // ((c ^ s) - s & 7 ^ s) - s: c >= 0 here
    for (const auto& u : mission.units) {
        if (!u.alive || u.type >= gd.units.size() || (u.uflags & 0x40u) != 0) continue;   // 0x40: aircraft
        if ((static_cast<uint32_t>(u.obj_index) & 7u) != k || (u.uflags & 0x100u) != 0) continue;
        const int sr = gd.units[u.type].sight_range;
        if (sr == 0) continue;
        reveal_shroud_circle_for(u.side, u.bt_x, u.bt_y, sr, gd);
    }
}

void GameWorld::rebuild_viewer_shroud() {
    const uint8_t ps = player_side();
    if (is_multiplayer && side_is_spectator[ps]) {
        for (auto& t : mission.tiles) t.shroud = 0;
        return;
    }
    const uint8_t ps_bit = static_cast<uint8_t>(1u << ps);
    for (auto& t : mission.tiles) {
        t.shroud = ((t.explored_mask & ps_bit) != 0) ? 0u : 1u;
    }
    update_shroud_tiles(0, 0, mission.width, mission.height);
}

void GameWorld::update_shroud_tiles(int x0, int y0, int x1, int y1) {
    // 0x44cd10 UpdateShroudTiles over [x0, x1) x [y0, y1), row-major, in place (.c:27-40 clipping; outside
    // the map counts as shroud, .c:54-98); the radar pixel copy (.c:102-112) is presentation (renderer)
    x0 = std::max(0, x0);
    y0 = std::max(0, y0);
    x1 = std::min<int>(mission.width, x1);
    y1 = std::min<int>(mission.height, y1);

    auto is_shrouded_raw = [&](int x, int y) -> bool {
        if (x < 0 || y < 0 || x >= mission.width || y >= mission.height) return true;
        return (mission.at(x, y).shroud & 0x0F) != 0;
    };

    const uint8_t ps_bit = static_cast<uint8_t>(1u << player_side());
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            auto& cell = mission.at(x, y);
            if ((cell.shroud & 0x0F) == 0) continue;

            uint8_t mask = 0;
            if (is_shrouded_raw(x - 1, y - 1)) mask |= 0x01;
            if (is_shrouded_raw(x,     y - 1)) mask |= 0x02;
            if (is_shrouded_raw(x + 1, y - 1)) mask |= 0x04;
            if (is_shrouded_raw(x - 1, y))     mask |= 0x08;
            if (is_shrouded_raw(x + 1, y))     mask |= 0x10;
            if (is_shrouded_raw(x - 1, y + 1)) mask |= 0x20;
            if (is_shrouded_raw(x,     y + 1)) mask |= 0x40;
            if (is_shrouded_raw(x + 1, y + 1)) mask |= 0x80;

            const uint8_t edge = kShroudAutotileLut[mask];
            if (edge == 0) {
                cell.shroud = 0;   // the original stores the variant with a 0 low nibble; only the nibble is read
                if (!is_multiplayer) cell.explored_mask |= ps_bit;
            } else {
                // .c:99-100: ((y * -2 & 2) + (x & 1)) * 16 + 0x4e0b18[pattern]
                const uint8_t variant = static_cast<uint8_t>((((y & 1) << 1) | (x & 1)) << 4);
                cell.shroud = static_cast<uint8_t>(variant | edge);
            }
        }
    }
}

void GameWorld::reveal_all_sides_initial(const GameData& gd) {
    // 0x49f4d0(side) for every side: 0x44cff0 eight times (all units), then 0x44e330 for the side's buildings
    for (int k = 0; k < 8; ++k) orig_44cff0_reveal_units(gd);
    for (const auto& b : mission.buildings) {
        if (!b.alive || b.type >= gd.buildings.size()) continue;
        reveal_44e330(b.side, gd.buildings[b.type], b.tile_x, b.tile_y, gd);
    }
    rebuild_viewer_shroud();
}

void GameWorld::reveal_all_for_side0(const GameData& gd) {
    // 0x49f4d0(local side): 0x44cff0 eight times, then 0x44e330 for the local side's buildings
    const uint8_t ps = player_side();
    for (int k = 0; k < 8; ++k) orig_44cff0_reveal_units(gd);
    for (const auto& b : mission.buildings) {
        if (!b.alive || b.side != ps || b.type >= gd.buildings.size()) continue;
        reveal_44e330(b.side, gd.buildings[b.type], b.tile_x, b.tile_y, gd);
    }
    update_shroud_tiles(0, 0, mission.width, mission.height);
}

bool GameWorld::is_tile_shrouded(int tx, int ty) const {
    if (!shroud_enabled) return false;
    if (is_multiplayer && side_is_spectator[player_side()]) return false;
    if (!mission.in_bounds(tx, ty)) return true;
    return (mission.at(tx, ty).shroud & 0x0F) == 1;
}

bool GameWorld::is_tile_shrouded_for(uint8_t side, int tx, int ty) const {
    if (!shroud_enabled) return false;
    const uint8_t s = side & 7u;
    if (is_multiplayer && side_is_spectator[s]) return false;
    if (!mission.in_bounds(tx, ty)) return true;
    const uint8_t bit = static_cast<uint8_t>(1u << s);
    if ((mission.at(tx, ty).explored_mask & bit) != 0) return false;

    auto is_unexp = [&](int x, int y) -> bool {
        if (x < 0 || y < 0 || x >= mission.width || y >= mission.height) return true;
        return (mission.at(x, y).explored_mask & bit) == 0;
    };
    uint8_t mask = 0;
    if (is_unexp(tx - 1, ty - 1)) mask |= 0x01;
    if (is_unexp(tx,     ty - 1)) mask |= 0x02;
    if (is_unexp(tx + 1, ty - 1)) mask |= 0x04;
    if (is_unexp(tx - 1, ty))     mask |= 0x08;
    if (is_unexp(tx + 1, ty))     mask |= 0x10;
    if (is_unexp(tx - 1, ty + 1)) mask |= 0x20;
    if (is_unexp(tx,     ty + 1)) mask |= 0x40;
    if (is_unexp(tx + 1, ty + 1)) mask |= 0x80;
    return kShroudAutotileLut[mask] == 1;
}

void GameWorld::rebuild_occupancy(const GameData& gd) {
    for (auto& t : mission.tiles) {
        t.occupied_building = 0;
        // [mirror] keep concrete 0x800, clear ramp 0x10000000, timed object 0x1000, wall 0x400 and building 0x10
        if (t.flags != 0xFFFFFFFFu) {
            t.flags &= ~(0x10001410u);
        }
        t.has_concrete = ((t.flags & 0x800u) != 0);
    }
    for (const auto& b : mission.buildings) {
        // a building in state 0x11 keeps its squares until 0x44dee0 (0x49b7f0.c:188-194)
        if (!origbldg::on_map(b) || b.type >= gd.buildings.size()) continue;
        const auto& bt = gd.buildings[b.type];
        // [mirror] our older tile fields (MapTile::flags, occupied_building, has_concrete) for the renderer, the
        // modern selection and the save; the simulation reads MapTile::oflags, written by orig_sync_objects below
        const uint32_t block_mask = (bt.impassable_mask != 0) ? bt.impassable_mask : bt.placement_mask();
        const uint32_t fmask = bt.placement_mask();
        for (int dy = 0; dy < 4; ++dy) {
            for (int dx = 0; dx < 4; ++dx) {
                const uint32_t bit = (1u << (dy * 4 + dx));
                const int tx = b.tile_x + dx;
                const int ty = b.tile_y + dy;
                if (!mission.in_bounds(tx, ty)) continue;
                if (bt.behavior == 15 && (fmask & bit) != 0) {
                    mission.at(tx, ty).has_concrete = true;
                } else {
                    if ((fmask & bit) != 0) {
                        mission.at(tx, ty).flags |= 0x10u;
                    }
                    if ((block_mask & bit) != 0) {
                        auto& cell = mission.at(tx, ty);
                        cell.occupied_building = b.id;
                        if (bt.behavior == 14 || bt.behavior == 16) {
                            cell.flags |= 0x400u;
                        } else if ((bt.behavior == 6 && (dx != 1 || dy != 1)) ||
                                   (bt.behavior == 7 && dx == 2 && dy == 1) ||
                                   (bt.behavior == 8 && dx == 0 && dy == 2)) {
                            cell.flags |= 0x10002000u;
                        } else if (bt.behavior == 6 && dx == 1 && dy == 1) {
                            cell.flags |= 0x2000u;
                        } else if (bt.behavior == 13) {
                            cell.flags |= 0x6000u;
                        }
                    } else if ((fmask & bit) != 0) {
                        mission.at(tx, ty).flags |= 0x6000u;
                    }
                }
            }
        }
    }
    for (const auto& cr : crates) {
        if (cr.alive && mission.in_bounds(cr.tile_x, cr.tile_y)) {
            mission.at(cr.tile_x, cr.tile_y).flags |= 0x1000u;
        }
    }
    for (const auto& sb : spice_blooms) {
        if (sb.alive && mission.in_bounds(sb.tile_x, sb.tile_y)) {
            mission.at(sb.tile_x, sb.tile_y).flags |= 0x1000u;
        }
    }
    // MapTile::oflags: replay the original tile writers for every building/unit change since last time.
    origmap::orig_sync_objects(*this, gd);
}


void GameWorld::orig_move_to(UnitEntity& u, int goal_x, int goal_y) const {
    // Goal for the original movement core: orig_bridge_prepare (orig_move.cpp) copies it into
    // dest +0x48/+0x49 on the unit's next update; GetNextSquare 0x4936a0 finds the route.
    const int gx = std::clamp(goal_x, 0, std::max(0, static_cast<int>(mission.width) - 1));
    const int gy = std::clamp(goal_y, 0, std::max(0, static_cast<int>(mission.height) - 1));
    u.path.assign(1, TileCoord{gx, gy});
    u.path_index = 0;
    u.bridge_goal_x = -1;  // re-issued goals count as new orders (ProcessOrder SetState again)
    u.bridge_goal_y = -1;
    u.move_goal_tx = static_cast<int16_t>(gx);
    u.move_goal_ty = static_cast<int16_t>(gy);
}

UnitEntity* GameWorld::find_unit(int id) {
    for (auto& u : mission.units) {
        if (u.alive && u.id == id) return &u;
    }
    return nullptr;
}

const UnitEntity* GameWorld::find_unit(int id) const {
    for (const auto& u : mission.units) {
        if (u.alive && u.id == id) return &u;
    }
    return nullptr;
}

BuildingEntity* GameWorld::find_building(int id) {
    for (auto& b : mission.buildings) {
        if (b.alive && b.id == id) return &b;
    }
    return nullptr;
}

const BuildingEntity* GameWorld::find_building(int id) const {
    for (const auto& b : mission.buildings) {
        if (b.alive && b.id == id) return &b;
    }
    return nullptr;
}

BuildingEntity* GameWorld::find_building_on_tile(int tx, int ty, const GameData& gd) {
    if (!mission.in_bounds(tx, ty)) return nullptr;
    const int occ = mission.at(tx, ty).occupied_building;
    if (occ != 0) return find_building(occ);
    for (auto& b : mission.buildings) {
        if (!b.alive || b.type >= gd.buildings.size()) continue;
        const auto& bt = gd.buildings[b.type];
        if (bt.behavior == 15) continue;
        const int dx = tx - b.tile_x;
        const int dy = ty - b.tile_y;
        if (dx >= 0 && dx < 4 && dy >= 0 && dy < 4 &&
            (bt.placement_mask() & (1u << (dy * 4 + dx))) != 0) {
            return &b;
        }
    }
    return nullptr;
}

const BuildingEntity* GameWorld::find_building_on_tile(int tx, int ty, const GameData& gd) const {
    if (!mission.in_bounds(tx, ty)) return nullptr;
    const int occ = mission.at(tx, ty).occupied_building;
    if (occ != 0) return find_building(occ);
    for (const auto& b : mission.buildings) {
        if (!b.alive || b.type >= gd.buildings.size()) continue;
        const auto& bt = gd.buildings[b.type];
        if (bt.behavior == 15) continue;
        const int dx = tx - b.tile_x;
        const int dy = ty - b.tile_y;
        if (dx >= 0 && dx < 4 && dy >= 0 && dy < 4 &&
            (bt.placement_mask() & (1u << (dy * 4 + dx))) != 0) {
            return &b;
        }
    }
    return nullptr;
}

int GameWorld::find_unit_at(int wx, int wy, const GameData* gd) const {
    const uint8_t ps = player_side();
    int best_id = 0;
    int best_d2 = 999999;
    for (const auto& u : mission.units) {
        if (!u.alive || u.airlifted || (u.uflags & 0x40u) != 0) continue;
        if (gd && u.type < gd->units.size() && gd->units[u.type].behavior == 2) continue;
        const int ux = u.x_fp >> 16;
        const int uy = u.y_fp >> 16;
        if (!is_allied(ps, u.side) && is_tile_shrouded(ux / 32, uy / 32)) continue;
        if (gd && !is_allied(ps, u.side) && is_unit_stealthed_from(u, ps, *gd)) continue;

        bool hit = false;
        if (gd && u.type < gd->units.size()) {
            const auto& ut = gd->units[u.type];
            if (ut.behavior == 5) {
                if (std::abs(ux - wx) <= 22 && std::abs(uy - wy) <= 22) hit = true;
            } else {
                const uint8_t dir_idx = ut.angle_lut[u.facing & 31];
                const auto* spr = gd->get_unit_sprite(ut.body_art, 0, dir_idx);
                if (spr) {
                    const int sx0 = ux - spr->offset_x - 4;
                    const int sy0 = uy - spr->offset_y - 4;
                    const int sx1 = sx0 + std::max(24, spr->width + 8);
                    const int sy1 = sy0 + std::max(24, spr->height + 8);
                    if (wx >= sx0 && wx <= sx1 && wy >= sy0 && wy <= sy1) hit = true;
                }
            }
        }
        if (!hit && std::abs(ux - wx) <= 16 && std::abs(uy - wy) <= 16) hit = true;
        if (hit) {
            const int d2 = (ux - wx) * (ux - wx) + (uy - wy) * (uy - wy);
            if (d2 < best_d2) {
                best_d2 = d2;
                best_id = u.id;
            }
        }
    }
    return best_id;
}

int GameWorld::find_building_at(int wx, int wy, const GameData& gd) const {
    // [modern] the building under a click for the "right-click orders" option (select_in_box) and the hover text;
    // the original click goes through orig_input (0x4a5640). Occupy squares, or the roof art above them.
    if (wx < 0 || wy < 0) return 0;
    const uint8_t ps = player_side();
    const int click_tx = wx / 32;
    const int click_ty = wy / 32;
    for (const auto& b : mission.buildings) {
        if (!b.alive || b.type >= gd.buildings.size()) continue;
        const auto& bt = gd.buildings[b.type];
        if (bt.behavior == 15) continue;  // Concrete slab
        if (!is_allied(ps, b.side)) {
            bool any_vis = false;
            for (int dy = 0; dy < bt.tiles_h && !any_vis; ++dy) {
                for (int dx = 0; dx < bt.tiles_w && !any_vis; ++dx) {
                    if (!is_tile_shrouded(b.tile_x + dx, b.tile_y + dy)) any_vis = true;
                }
            }
            if (!any_vis) continue;
        }
        const uint32_t smask = (bt.impassable_mask != 0) ? bt.impassable_mask : bt.placement_mask();
        const int lx = click_tx - b.tile_x;
        const int ly = click_ty - b.tile_y;
        if (lx >= 0 && lx < 4 && ly >= 0 && ly < 4 && (smask & (1u << (ly * 4 + lx))) != 0) {
            return b.id;
        }
        if (bt.art_group >= 0 && bt.art_group < 120) {
            if (const auto* body = gd.building_body[bt.art_group][0]) {
                const int sy = (b.y_fp >> 16) - body->offset_y;
                if (wy >= sy && wy < b.tile_y * 32 && lx >= 0 && lx < 4) {
                    bool col_has_solid = false;
                    for (int dy = 0; dy < 4; ++dy) {
                        if ((smask & (1u << (dy * 4 + lx))) != 0) { col_has_solid = true; break; }
                    }
                    if (col_has_solid) return b.id;
                }
            }
        }
    }
    return 0;
}

std::string GameWorld::resolve_unit_voice_clip(const UnitEntity& u, bool is_confirm, const GameData& gd) const {
    if (u.type >= gd.units.size()) return {};
    const auto& ut = gd.units[u.type];
    const uint8_t h_raw = mission.side_house[u.side & 7u];
    // Templates.bin +0x5c/+0x80 house slots [house*3 + variant]; 0x49f240.c:9-15: houses >= 3 take slot 2
    // (Gruntmods 0x8fc400, disasm: mov ebx, 2), the variant is DAT_005173f4 % 3 (.c:27-31).
    const int h = (h_raw <= 2) ? h_raw : 2;
    const auto& table = is_confirm ? ut.order_voices[h] : ut.select_voices[h];
    const int slot = static_cast<int>(tick % 3u);
    int sample_id = table[slot];
    if (sample_id < 0) sample_id = table[0];
    std::string sname = gd.get_sample_name(sample_id);
    if (sname.empty()) return {};
    for (char& c : sname) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    if (sname.find('.') == std::string::npos) sname += ".AUD";
    return sname;
}

const UnitEntity* GameWorld::pick_highest_voice_priority_selected(const GameData& gd) const {
    const uint8_t ps = player_side();
    const UnitEntity* best = nullptr;
    int best_prio = -999;
    for (const auto& u : mission.units) {
        if (!u.alive || u.airlifted || (u.uflags & 0x40u) != 0 || !u.selected || u.side != ps) continue;
        const int prio = (u.type < gd.units.size()) ? gd.units[u.type].voice_priority : 0;
        if (!best || prio >= best_prio) {   // 0x49f240.c:19 `<=`: the last of equal priority wins
            best = &u;
            best_prio = prio;
        }
    }
    return best;
}

void GameWorld::play_unit_voice(const UnitEntity& u, bool is_confirm, const GameData& gd, AudioEngine* audio) {
    // 0x49f240.c:40-44: 0x46f820(table[...], 0, 0, 0) - the ch0 request path, non-forced, centred (F8)
    const uint8_t ps = player_side();
    if (!audio || u.side != ps) return;
    const std::string clip = resolve_unit_voice_clip(u, is_confirm, gd);
    if (!clip.empty()) audio->play_sample(clip, false);
}

void GameWorld::select_in_box(int x0, int y0, int x1, int y1, bool is_click,
                              const GameData& gd, AudioEngine* audio,
                              bool additive, bool double_click,
                              int view_x0, int view_y0, int view_x1, int view_y1) {
    const uint8_t ps = player_side();
    const int cx = (x0 + x1) / 2;
    const int cy = (y0 + y1) / 2;

    // [modern] the "right-click orders" option: a left click only selects what is under the cursor (the
    // original left click / bandbox is originput::orig_8dc980_left_release). is_click is always true.
    (void)is_click;
    const UnitEntity* first_selected = nullptr;

    if (!additive) {
        for (auto& u : mission.units) u.selected = false;
        for (auto& b : mission.buildings) b.selected = false;
    } else {
        // Never mix foreign inspection selection with own-side Shift multi-selection
        for (auto& u : mission.units) if (u.side != ps) u.selected = false;
        for (auto& b : mission.buildings) if (b.side != ps) b.selected = false;
    }
    const int ctx = cx / 32;
    const int cty = cy / 32;
    const bool tile_shrouded = is_tile_shrouded(ctx, cty);
    const int hit_uid = tile_shrouded ? 0 : find_unit_at(cx, cy, &gd);
    if (hit_uid != 0) {
        if (auto* u = find_unit(hit_uid); u && u->side == ps &&
            (u->type >= gd.units.size() || (gd.units[u->type].behavior != 2 && gd.units[u->type].behavior != 5))) {
            for (auto& b : mission.buildings) b.selected = false;
            if (double_click && view_x1 > view_x0) {
                const uint8_t target_type = u->type;
                for (auto& other : mission.units) {
                    if (!other.alive || other.airlifted || other.side != ps || other.type != target_type) continue;
                    const int ox = other.x_fp >> 16;
                    const int oy = other.y_fp >> 16;
                    if (ox >= view_x0 && ox <= view_x1 && oy >= view_y0 && oy <= view_y1) {
                        other.selected = true;
                    }
                }
            } else {
                u->selected = additive ? !u->selected : true;
            }
            if (u->selected) {
                first_selected = u;
            }
        } else if (!additive) {
            // a visible unit of another side alone (the original selects it too, 0x8dc980.c:723 BUTTON)
            if (auto* u = find_unit(hit_uid); u && u->side != ps && !is_unit_stealthed_from(*u, ps, gd) &&
                (u->type >= gd.units.size() || (gd.units[u->type].behavior != 2 && gd.units[u->type].behavior != 5))) {
                for (auto& ou : mission.units) ou.selected = false;
                for (auto& ob : mission.buildings) ob.selected = false;
                u->selected = true;
                if (audio) audio->play_sample(gd.sample_wav_by_key("BUTTON"), false);   // 0x8dc980.c:723 BUTTON, 0x46f820(id, 0, 0, 0)
            }
        }
    } else if (!tile_shrouded) {
        const int hit_bid = find_building_at(cx, cy, gd);
        if (hit_bid != 0) {
            if (auto* b = find_building(hit_bid); b && (b->side == ps || !additive)) {
                for (auto& u : mission.units) u.selected = false;
                for (auto& ob : mission.buildings) ob.selected = false;
                b->selected = true;
                if (b->side != ps && audio) audio->play_sample(gd.sample_wav_by_key("BUTTON"), false);
            }
        }
    }

    if (first_selected) {
        play_unit_voice(*first_selected, false, gd, audio);
    }
}

void GameWorld::spawn_move_puff(int world_x, int world_y, const GameData& gd) {
    int max_f = 8;
    if (gd.ex_puff_type >= 0 && gd.ex_puff_type < static_cast<int>(gd.explosions.size())) {
        const uint8_t art = gd.explosions[gd.ex_puff_type].art_group;
        if (art < 64) max_f = std::max(1, gd.explosion_art_frames[art]);
    }
    for (auto& mp : move_puffs) {
        if (mp.frame >= max_f) {
            mp.x_px = world_x;
            mp.y_px = world_y;
            mp.frame = 0;
            mp.sub_tick = 0;
            return;
        }
    }
    size_t oldest = 0;
    for (size_t i = 1; i < move_puffs.size(); ++i) {
        if (move_puffs[i].frame > move_puffs[oldest].frame) oldest = i;
    }
    move_puffs[oldest] = {world_x, world_y, 0, 0};
}

// ---------------------------------------------------------------------------------------------
// Single-player client entry points. Like the original UI (0x8dc980 / sidebar), they only read the
// selection and build an order node with the packers of 0x459450..0x45a440 (origorders::pack_*), then
// queue it (submit_order: 2-tick latency, 0x45b9b0). The order runs in ModelTick through ProcessOrder
// 0x457810, exactly like a multiplayer order. Return value: a node was queued (or a client-side UI
// toggle happened).
// ---------------------------------------------------------------------------------------------
bool GameWorld::submit_if_any(const SimOrder& ord) {
    if (ord.unit_count == 0) return false;
    submit_order(ord);
    return true;
}

void GameWorld::command_move(int world_x, int world_y, const GameData& gd, AudioEngine* audio, bool force_move) {
    (void)gd;
    (void)audio;
    SimOrder o = origorders::pack_459450_move(*this, player_side(), world_x / 32, world_y / 32);
    o.param_u32 = force_move ? 1u : 0u;  // [modern client] Alt move; ProcessOrder case 0x13 has no such flag
    submit_if_any(o);
}

void GameWorld::command_attack_ground(int world_x, int world_y, const GameData& gd, AudioEngine* audio) {
    (void)audio;
    submit_if_any(origorders::pack_4598d0_attack_tile(*this, gd, player_side(), world_x / 32, world_y / 32));
}

void GameWorld::command_attack_unit(int target_id, const GameData& gd, AudioEngine* audio) {
    (void)audio;
    const uint8_t ps = player_side();
    const auto* tu = find_unit(target_id);
    if (!tu) return;
    // 0x8dc980.c:1171-1185 [input layer, step 10]: an enemy infantry target with a crusher in the selection
    // (0x4a5a10) makes the whole selection move onto its square (0x459450) instead of attacking (0x4596f0).
    // [tool / test helper, not an input path] behaves as with Alt (DAT_00797e8a) held and the square's 0x2000
    // set; the real click is origin_input's port of 0x8dc980.c:1169-1187 (Alt off -> attack).
    bool any_crusher = false;
    for (const auto& u : mission.units) {
        if (u.alive && u.selected && (u.side & 7u) == ps && u.type < gd.units.size() && gd.units[u.type].can_crush_infantry != 0)
            any_crusher = true;
    }
    if ((tu->side & 7u) != ps && tu->type < gd.units.size() && gd.units[tu->type].is_infantry != 0 && any_crusher) {
        const int tx = (tu->x_fp >> 16) / 32, ty = (tu->y_fp >> 16) / 32;
        submit_if_any(origorders::pack_459450_move(*this, ps, tx, ty));
        return;
    }
    submit_if_any(origorders::pack_4596f0_attack_unit(*this, gd, ps, target_id));
}

void GameWorld::command_attack_building(int target_id, const GameData& gd, AudioEngine* audio) {
    (void)audio;
    submit_if_any(origorders::pack_459800_attack_building(*this, gd, player_side(), target_id));
}

void GameWorld::command_capture_building(int target_id, const GameData& gd, AudioEngine* audio) {
    // engineers / saboteurs take the same AttackBuilding node (0x459800); state 5 -> 0x496d10 -> 0x17
    command_attack_building(target_id, gd, audio);
}

void GameWorld::command_return_refinery(int ref_id, const GameData& gd, AudioEngine* audio) {
    (void)gd;
    (void)audio;
    submit_if_any(origorders::pack_459540_harvester_return(*this, player_side(), ref_id));
}

void GameWorld::command_repair_at_pad(int pad_id, const GameData& gd, AudioEngine* audio) {
    (void)audio;
    submit_if_any(origorders::pack_4595e0_repair_selected(*this, gd, player_side(), pad_id));
}

void GameWorld::command_stop() {
    SimOrder us{}, bs{};
    origorders::pack_459c40_stop(*this, player_side(), &us, &bs);    // 0x1c, then 0x1d
    submit_if_any(us);
    submit_if_any(bs);
}



bool GameWorld::command_retreat(const GameData& gd, AudioEngine* audio) {
    // 0x8dc980.c:1537-1546: only when the base position 0x46e3f0 exists, then 0x459ab0 (case 0x1a)
    (void)audio;
    int gx = 0, gy = 0;
    if (!compute_retreat_tile(player_side(), gd, gx, gy)) return false;
    return submit_if_any(origorders::pack_459ab0_retreat(*this, player_side(), gx, gy));
}

void GameWorld::command_guard(const GameData& gd) {
    submit_if_any(origorders::pack_459980_guard(*this, gd, player_side()));   // armed units only
}

void GameWorld::command_scatter(const GameData& gd, AudioEngine* audio) {
    (void)gd;
    (void)audio;
    submit_if_any(origorders::pack_459a20_scatter(*this, player_side()));
}

bool GameWorld::client_can_deploy(const UnitEntity& u, const GameData& gd) const {
    // 0x8dc980.c:1126-1155 (click on an own selected unit): MCV -> CanDeployMCV 0x8fcb60 (else CANTDEPLOY),
    // Devastator not already in state 0x1f, Thumper on a sand square (CTile byte +2 bit 0 = flags 0x10000),
    // Saboteur with energy +0x29 >= 0xa0; then 0x45a3f0 (order 0x2f for that unit only).
    if (!u.alive || u.type >= gd.units.size()) return false;
    switch (gd.units[u.type].behavior) {
        case 6: return can_deploy_mcv(u, gd);
        case 7: return u.st != OrigState::Devastator;
        case 0x0e: {   // the clicked square = the unit's square
            const int tx = (u.x_fp >> 16) / 32, ty = (u.y_fp >> 16) / 32;
            return mission.in_bounds(tx, ty) && (mission.at(tx, ty).oflags & 0x10000u) != 0;   // CTile +4
        }
        case 4: return u.cloak_energy >= 0xa0;
        default: return false;
    }
}

bool GameWorld::deploy_selected_mcv(const GameData& gd, AudioEngine* audio) {
    // [modern client] D key / click: one 0x2f node per selected deployable unit (the original click sends
    // it for the clicked unit only: main.cpp passes that unit through deploy_unit_order).
    bool any = false;
    const uint8_t ps = player_side();
    for (const auto& u : mission.units) {
        if (!u.alive || !u.selected || (u.side & 7u) != ps) continue;
        if (!client_can_deploy(u, gd)) {
            if (u.type < gd.units.size() && gd.units[u.type].behavior == 6) play_eva_voice("DPLOY", audio);   // CANTDEPLOY
            continue;
        }
        submit_order(origorders::pack_param(ps, static_cast<uint8_t>(OrderType::UnitDeploy), u.id));
        any = true;
    }
    return any;
}

bool GameWorld::start_building_production(int bldg_type, const GameData& gd, AudioEngine* audio) {
    (void)audio;
    if (bldg_type < 0 || bldg_type >= static_cast<int>(gd.buildings.size())) return false;
    const auto& q = player_eco().bldg_queue;
    if (q.building_type == bldg_type && q.done()) {                   // client: pick up the ready building (+0x2651e == 0x5a00)
        placing_building = !placing_building;
        sell_mode = false;
        repair_mode = false;
        return true;
    }
    submit_order(origorders::pack_param(player_side(), static_cast<uint8_t>(OrderType::BuildBldgPick), bldg_type));   // 0x459f30
    return true;
}

bool GameWorld::cancel_building_production(const GameData& gd, AudioEngine* audio, int expected_type) {
    (void)gd;
    (void)audio;
    const auto& q = player_eco().bldg_queue;
    if (q.building_type == -1) return false;
    const int type = (expected_type >= 0) ? expected_type : q.building_type;
    submit_order(origorders::pack_param(player_side(), static_cast<uint8_t>(OrderType::BuildBldgCancel), type));   // 0x459f80
    return true;
}

bool GameWorld::start_unit_production(int unit_type, const GameData& gd, AudioEngine* audio) {
    if (unit_type < 0 || unit_type >= static_cast<int>(gd.units.size())) return false;
    const uint8_t ps = player_side();
    const uint8_t beh = gd.units[unit_type].behavior;
    // Palace / High Tech specials: a done slot is fired through order 0x30 (0x45a440), targeting first for
    // the Death Hand and the airstrike (client state).
    if (beh == 9 || beh == 10) {
        if (special_unit_charge(ps, unit_type) < kSuperweaponMax) return false;
        if (beh == 9) {
            airstrike_targeting = !airstrike_targeting;
            superweapon_targeting = false;
        } else {
            superweapon_target_unit = static_cast<uint8_t>(unit_type);
            superweapon_targeting = !superweapon_targeting;
            airstrike_targeting = false;
        }
        placing_building = false;
        sell_mode = false;
        repair_mode = false;
        if (audio) audio->play_sample(gd.sample_wav_by_key("BUTTON"), false);
        return true;
    }
    if (beh == 4 || beh == 12) {
        if (special_unit_charge(ps, unit_type) < kSuperweaponMax) return false;
        superweapon_targeting = false;
        airstrike_targeting = false;
        submit_order(origorders::pack_45a440_special(ps, beh, 0, 0));
        return true;
    }
    submit_order(origorders::pack_param(ps, static_cast<uint8_t>(OrderType::BuildUnitPick), unit_type));   // 0x45a0b0
    return true;
}

bool GameWorld::cancel_unit_production(const GameData& gd, AudioEngine* audio, int expected_type) {
    (void)gd;
    (void)audio;
    const auto& ec = player_eco();
    int type = expected_type;
    if (type < 0) {
        for (const auto& q : ec.unit_queues) {                        // first busy slot that is not a special
            if (q.building_type < 0 || static_cast<size_t>(q.building_type) >= gd.units.size()) continue;
            const uint8_t b = gd.units[static_cast<size_t>(q.building_type)].behavior;
            if (b == 9 || b == 10 || b == 4 || b == 12) continue;
            type = q.building_type;
            break;
        }
    }
    if (type < 0) return false;
    submit_order(origorders::pack_param(player_side(), static_cast<uint8_t>(OrderType::BuildUnitCancel), type));   // 0x45a100
    return true;
}

bool GameWorld::sell_building_at(int tx, int ty, const GameData& gd, AudioEngine* audio) {
    (void)audio;
    const auto* b = find_building_on_tile(tx, ty, gd);
    if (!b || !b->alive || (b->side & 7u) != player_side()) return false;
    submit_order(origorders::pack_param(player_side(), static_cast<uint8_t>(OrderType::SellBuilding), b->id));   // 0x45a1a0
    return true;
}

bool GameWorld::toggle_repair_at(int tx, int ty, const GameData& gd, AudioEngine* audio) {
    (void)audio;
    const uint8_t ps = player_side();
    // 0x8dc980.c:1271-1273: own building, template flag 0x200 (DAT_006dc599 & 2), hp < max -> 0x45a150
    if (const auto* b = find_building_on_tile(tx, ty, gd)) {
        if (b->alive && (b->side & 7u) == ps && b->type < gd.buildings.size() &&
            (gd.buildings[b->type].default_bldg_flags & 0x200u) != 0 && b->hp < b->max_hp) {
            submit_order(origorders::pack_param(ps, static_cast<uint8_t>(OrderType::ToggleBldgRepair), b->id));
            return true;
        }
        return false;
    }
    // 0x8dc980.c:1246-1266: own unit, the side has a repair pad, hp < max, not infantry -> 0x459690
    const int uid = find_unit_at(tx * 32 + 16, ty * 32 + 16, &gd);
    const auto* u = find_unit(uid);
    if (!u || (u->side & 7u) != ps || u->type >= gd.units.size() || gd.units[u->type].is_infantry != 0) return false;
    if (!has_repair_pad(ps, gd) || u->hp >= u->max_hp) return false;
    submit_order(origorders::pack_459690_repair_one(ps, u->id));
    return true;
}

bool GameWorld::start_upgrade_building_type(int bldg_type, const GameData& gd, AudioEngine* audio) {
    (void)audio;
    if (bldg_type < 0 || bldg_type >= static_cast<int>(gd.buildings.size())) return false;
    submit_order(origorders::pack_param(player_side(), static_cast<uint8_t>(OrderType::UpgradePick), bldg_type));   // 0x45a350
    return true;
}


bool GameWorld::pause_or_cancel_upgrade(const GameData& gd, AudioEngine* audio) {
    (void)audio;
    const auto& ec = player_eco();
    const auto* cur = (ec.upgrade_bldg_id != 0) ? find_building(ec.upgrade_bldg_id) : nullptr;
    if (!cur || cur->type >= gd.buildings.size()) return false;
    submit_order(origorders::pack_param(player_side(), static_cast<uint8_t>(OrderType::UpgradeCancel), cur->type));   // 0x45a3a0
    return true;
}

void GameWorld::set_primary_building(int bldg_id, const GameData& gd, AudioEngine* audio) {
    (void)gd;
    (void)audio;
    submit_order(origorders::pack_459ea0_set_primary(*this, player_side(), bldg_id));   // 0x459ea0
}

bool GameWorld::starport_add_to_basket(int unit_type, const GameData& gd, AudioEngine* audio) {
    (void)gd;
    (void)audio;
    submit_order(origorders::pack_param(player_side(), static_cast<uint8_t>(OrderType::StarportPick), unit_type));   // 0x45a200
    return true;
}

bool GameWorld::starport_remove_from_basket(int unit_type, const GameData& gd, AudioEngine* audio) {
    (void)gd;
    (void)audio;
    submit_order(origorders::pack_param(player_side(), static_cast<uint8_t>(OrderType::StarportUnpick), unit_type));   // 0x45a260
    return true;
}

bool GameWorld::starport_purchase_basket(const GameData& gd, AudioEngine* audio) {
    (void)gd;
    (void)audio;
    if (starport_purchase_queued) return false;                       // 0x45a2b0: +0x262a4 == 0
    starport_purchase_queued = true;
    submit_order(origorders::pack_none(player_side(), static_cast<uint8_t>(OrderType::StarportPurchase)));
    return true;
}

void GameWorld::starport_refund_basket(const GameData* gd) {
    (void)gd;
    submit_order(origorders::pack_none(player_side(), static_cast<uint8_t>(OrderType::StarportCancel)));   // 0x45a310
}

bool GameWorld::fire_airstrike_at(int tx, int ty, const GameData& gd, AudioEngine* audio) {
    (void)gd;
    (void)audio;
    airstrike_targeting = false;
    submit_order(origorders::pack_45a440_special(player_side(), 9, tx, ty));
    return true;
}

bool GameWorld::fire_superweapon_unit(int unit_type, int tx, int ty, const GameData& gd, AudioEngine* audio) {
    (void)audio;
    if (unit_type < 0 || unit_type >= static_cast<int>(gd.units.size())) return false;
    superweapon_targeting = false;
    submit_order(origorders::pack_45a440_special(player_side(), gd.units[unit_type].behavior, std::max(0, tx), std::max(0, ty)));
    return true;
}

bool GameWorld::fire_superweapon_at(int tx, int ty, const GameData& gd, AudioEngine* audio) {
    const uint8_t ps = player_side();
    if (tx >= 0 && ty >= 0 && special_unit_charge(ps, gd.special_indices.unit_death_hand) >= kSuperweaponMax) {
        return fire_superweapon_unit(gd.special_indices.unit_death_hand, tx, ty, gd, audio);
    }
    for (int uid : {static_cast<int>(gd.special_indices.unit_death_hand), static_cast<int>(gd.special_indices.unit_fremen),
                    static_cast<int>(gd.special_indices.unit_saboteur)}) {
        if (special_unit_charge(ps, uid) >= kSuperweaponMax) return fire_superweapon_unit(uid, tx, ty, gd, audio);
    }
    return false;
}


bool GameWorld::compute_retreat_tile(uint8_t side, const GameData& gd, int& out_tx, int& out_ty) const {
    // the Retreat hotkey (0x8dc980.c:1537-1546) takes the base position of 0x46e3f0 (origai, the AI's own port)
    uint8_t x = 0, y = 0;
    if (!origai::orig_46e3f0_base_position(*this, gd, side & 7u, &x, &y)) return false;
    out_tx = x;
    out_ty = y;
    return true;
}

// SetState 0x49deb0 (line numbers refer to re/decompiled/functions/0x49deb0.c).
bool GameWorld::set_unit_state(UnitEntity& u, uint8_t ns, const GameData& gd) {
    if (u.type >= gd.units.size()) return false;
    const auto& ut = gd.units[u.type];
    const uint8_t beh = ut.behavior;  // template +0x2d (DAT_0077e27d)
    auto in = [ns](std::initializer_list<int> l) {
        for (int v : l) if (v == ns) return true;
        return false;
    };
    // :20-75 behaviour veto
    switch (beh) {
        case 1: case 3: case 4: case 5: case 6: case 7: case 11: case 12: case 13: case 14: case 16:
            break;
        case 2: case 8: case 9: case 10:
            if (in({3, 4, 5, 6, 8, 9, 10, 0xb, 0xc, 0xd, 0xe, 0xf, 0x10, 0x12, 0x13, 0x17, 0x18, 0x19, 0x1a,
                    0x1b, 0x1c, 0x1d, 0x1e, 0x1f, 0x20})) return false;
            break;
        default:
            if (in({0xb, 0xc, 0xd, 0xe, 0xf, 0x10, 0x15, 0x16, 0x17, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f, 0x20})) return false;
            break;
    }
    // :76-93 unarmed units (primary weapon == -1, template +0xc DAT_0077e25c)
    if (ut.primary_weapon < 0) {
        if (ns == 3 || ns == 4 || ns == 6 || ns == 10) return false;
        if (ns == 5 && beh != 4 && beh != 3) return false;
    }
    // :94-102 side effects happen before the current-state vetoes below
    u.path_len74 = 0;
    u.uflags = (u.uflags & 0x3fffffffu) | 0x80000000u;
    u.path_val76 = 0;
    u.flag7a = 0;
    if (ns != 10) u.route_mode = 0;
    u.wait78 = 0;
    const uint8_t cur = u.st;
    // :103-118 current-state vetoes
    if (cur == ns) return true;
    if (cur == OrigState::Dying) return false;
    if ((cur == 0x1f || cur == 0x17 || cur == 0x1e) && ns != OrigState::Dying) return false;
    if (ns == 9 && (cur == 0x19 || cur == 0x1a || cur == 0x0b)) return false;
    // :119-148 harvest-cycle transitions
    bool clear19 = false;
    if (cur == 0x0e) {
        if (ns != OrigState::Dying) {
            if (ns != 0x0f && ns != 0x10) return false;
        } else {
            clear19 = true;
        }
    } else if (cur == 0x0f) {
        if (ns == OrigState::Dying) {
            clear19 = true;
        } else if (ns != 0x10) {
            return false;
        }
    } else if (cur == 0x10) {
        if (ns != OrigState::Dying && ns != 0x0b) return false;
        if (u.f1e != 0 && ns == 0x0b) return false;
        if (ns == OrigState::Dying) clear19 = true;
    } else if (ns == OrigState::Dying) {
        clear19 = true;
    }
    if (clear19) {                                                    // LAB_0049e03a: +0x19 (the selection byte) = 0
        u.f19 = 0;
        u.selected = false;
    }
    // :149-170 prevState bookkeeping
    if (ns == 9) u.prev_st = (cur == 0x12) ? OrigState::Idle : cur;
    if (ns != 2 || u.prev_st == OrigState::None) {
        u.st = ns;
        return true;
    }
    if (u.prev_st == 0x12) {
        u.st = OrigState::Idle;
        u.prev_st = OrigState::None;
        return true;
    }
    u.st = u.prev_st;
    u.prev_st = OrigState::None;
    return true;
}

void GameWorld::deselect_all() {
    for (auto& u : mission.units) u.selected = false;
    for (auto& b : mission.buildings) b.selected = false;
}

bool GameWorld::has_selected_units() const {
    const uint8_t ps = player_side();
    for (const auto& u : mission.units) {
        if (u.alive && u.selected && u.side == ps) return true;
    }
    return false;
}

bool GameWorld::has_outpost(uint8_t side, const GameData& gd) const {
    for (const auto& b : mission.buildings) {
        if (!b.alive || b.side != side || b.type >= gd.buildings.size()) continue;
        if (gd.buildings[b.type].behavior == 1) return true;
    }
    return false;
}

bool GameWorld::has_starport(uint8_t side, const GameData& gd) const {
    for (const auto& b : mission.buildings) {
        if (!b.alive || b.side != side || b.type >= gd.buildings.size()) continue;
        if (gd.buildings[b.type].behavior == 13) return true;
    }
    return false;
}


bool GameWorld::has_radar_online(const GameData& gd) const {
    const uint8_t ps = player_side();
    if (gd.vars.always_show_radar) return true;
    return has_outpost(ps, gd) && economy[ps].power_generated >= economy[ps].power_consumed;
}

int GameWorld::get_storage_capacity(uint8_t side, const GameData& gd) const {
    // +0x24258: the value 0x44abe0 stored on this tick's (or the last) ModelTick
    (void)gd;
    return economy[side & 7].storage;
}

bool GameWorld::spend_money(uint8_t side, int32_t cost) {
    // CSide::SpendMoney 0x46c720.c:9-23 (signed compares, no shortcut for cost <= 0)
    auto& ec = economy[side & 7];
    const int32_t sd = ec.spice_drip, sp = ec.spice;
    if (ec.cash + sd + ec.cash_drip + sp < cost) return false;
    if (cost < sd + sp) {
        ec.spice_drip = sd - cost;
        return true;
    }
    ec.cash_drip -= cost - (sd + sp);
    ec.spice_drip = -sp;
    return true;
}

void GameWorld::refund_money(uint8_t side, int32_t amount, const GameData& gd) {
    // 0x8d5e10.c:8-23: without ReturnCreditsToSpiceStorage the cash drip; else the room left in the storage
    // (+0x24258 - spice - spice drip, may be negative) goes to the spice drip, the rest to the cash drip
    auto& ec = economy[side & 7];
    if (!gd.vars.return_credits_to_spice_storage) {
        ec.cash_drip += amount;
        return;
    }
    const int32_t room = ec.storage - (ec.spice + ec.spice_drip);
    if (room < amount) {
        ec.spice_drip += room;
        ec.cash_drip += amount - room;
        return;
    }
    ec.spice_drip += amount;
}

void GameWorld::add_spice(uint8_t side, int32_t amount, const GameData& gd, AudioEngine* audio) {
    // the harvester unload (0x497b90 state 0xf, disasm 0x499ca0-0x499cbd): 0x46c790 (+0x24264 spice drip += value)
    // and the side's harvested total +0x2477c += value
    if (amount <= 0) return;
    auto& ec = economy[side & 7];
    const int32_t cap = get_storage_capacity(side, gd);
    ec.spice_drip += amount;
    ec.total_harvested += amount;
    // SILOSNEEDED is announced by the 0x446b6c tail (orig_production.cpp), not by 0x46c790
    (void)cap;
    (void)audio;
}

void GameWorld::update_spice_storage(uint8_t side, const GameData& gd) {
    // 0x44abe0.c:26-46 (after 0x46c7d0): +0x24258 = 2000 per refinery (behaviour 4) + 1500 per silo (5) of the
    // side's building list; spice above it is cut, a negative spice drip keeps the cut amount (unsigned compares)
    auto& ec = economy[side & 7];
    uint32_t cap = 0;
    for (const auto& b : mission.buildings) {
        if (!b.alive || (b.side & 7u) != (side & 7u) || b.type >= gd.buildings.size()) continue;
        const uint8_t beh = gd.buildings[b.type].behavior;
        if (beh == 4) cap += 2000;
        if (beh == 5) cap += 0x5dc;
    }
    ec.storage = static_cast<int32_t>(cap);
    if (cap < static_cast<uint32_t>(ec.spice)) {
        if (ec.spice_drip < 0) ec.spice_drip = static_cast<int32_t>((static_cast<uint32_t>(ec.spice_drip) - cap) +
                                                                     static_cast<uint32_t>(ec.spice));
        else ec.spice_drip = 0;
        ec.spice = static_cast<int32_t>(cap);
    }
}

int GameWorld::cost_percent_for_side(uint8_t side, const GameData& gd) const {
    // 0x4429b0: SP -> the difficulty for the local side, 1 for the others; MP (DAT_007984c4) -> the
    // side's handicap byte (DAT_006b922e + side * 0x3c). 0 -> 75 (disasm 0x4429e9 mov eax, 0x4b),
    // 1 -> 100, anything else -> 125 (disasm 0x4429f5-0x4429f8 and eax, 0x19; add eax, 0x64). The
    // percentages are constants, not rules.ini values.
    (void)gd;
    uint8_t c = 1;
    if (is_multiplayer) {
        c = side_handicap[side & 7u];
    } else if ((side & 7u) == player_side()) {
        c = static_cast<uint8_t>(difficulty);
    }
    if (c == 0) return 75;
    return (c == 1) ? 100 : 125;
}

int GameWorld::unit_cost_for_side(int unit_type, uint8_t side, const GameData& gd) const {
    // [presentation] the sidebar price; the simulation uses sim_unit_cost (0x8dc4b0)
    if (unit_type < 0 || unit_type >= static_cast<int>(gd.units.size())) return 0;
    return std::max(0, (gd.units[unit_type].cost * cost_percent_for_side(side, gd)) / 100);
}

int GameWorld::building_cost_for_side(int bldg_type, uint8_t side, const GameData& gd) const {
    // [presentation] the sidebar price; the simulation uses its own cost hook (0x8dc520)
    if (bldg_type < 0 || bldg_type >= static_cast<int>(gd.buildings.size())) return 0;
    return std::max(0, (gd.buildings[bldg_type].costs[0] * cost_percent_for_side(side, gd)) / 100);
}

int32_t GameWorld::sim_bldg_cost(int bldg_type, uint8_t side, const GameData& gd) {
    if (bldg_type < 0 || bldg_type >= static_cast<int>(gd.buildings.size())) return 0;
    return origprod::orig_8dc520_bldg_cost(*this, gd, nullptr, bldg_type, 0, side);
}

int32_t GameWorld::sim_unit_cost(int unit_type, uint8_t side, const GameData& gd) {
    if (unit_type < 0 || unit_type >= static_cast<int>(gd.units.size())) return 0;
    return origprod::orig_8dc4b0_unit_cost(*this, gd, nullptr, unit_type, side);
}

int GameWorld::upgrade_cost_for_side(int bldg_type, uint8_t side, const GameData& gd) const {
    if (bldg_type < 0 || bldg_type >= static_cast<int>(gd.buildings.size())) return 0;
    const auto& bt = gd.buildings[bldg_type];
    const int lvl = std::min<int>(2, economy[side & 7].group_upgrade_level[bt.building_group % 24u]);
    const int raw = bt.costs[1 + lvl];
    if (raw <= 0) return 0;
    return std::max(0, (raw * cost_percent_for_side(side, gd)) / 100);
}

int32_t GameWorld::get_unit_speed_fp(const UnitEntity& u, const GameData& gd) const {
    // GetSpeed 0x49f3b0 (disasm 0x49f3b0-0x49f49d) on the blockFrom square's tile word, then MoveUnit's
    // modifiers (disasm 0x494677-0x494722). x87 PC53 products, __ftol chops; no lower bound.
    if (u.type >= gd.units.size()) return 0;
    const auto& ut = gd.units[u.type];
    const uint32_t base = static_cast<uint32_t>(ut.speed_fp);                         // template +0x08
    const uint32_t f = mission.in_bounds(u.bf_x, u.bf_y) ? mission.at(u.bf_x, u.bf_y).oflags : 0u;
    uint32_t spd = 0;
    if ((f & 0x800u) != 0) {
        spd = static_cast<uint32_t>(origai::x87_ftol_u32_d64(base, 0x3ff199999999999aull));   // * 1.1 (0x4d7060)
    } else {
        const size_t k = ((f >> 29) * 4u + ut.raw_veh_class) * 4u;                    // 0x795128[terrain * 4 + class]
        uint32_t bits = 0x3f800000u;
        if (k + 4 <= gd.speed_raw.size()) std::memcpy(&bits, gd.speed_raw.data() + k, 4);
        spd = static_cast<uint32_t>(origai::x87_ftol_u32_f32(base, bits));
    }
    if (ut.is_infantry) {
        if (u.inf_act20 == 5) spd >>= 1;                                              // disasm 0x494689-0x49469d
    } else {
        const int32_t tmax = static_cast<int32_t>(ut.max_hp);                         // template +0x04
        if (u.hp * 3 < tmax) spd = static_cast<uint32_t>(origai::x87_ftol_u32_f32(spd, 0x3f28f5c3u));        // * 0.66f
        else if (u.hp * 2 < tmax) spd = static_cast<uint32_t>(origai::x87_ftol_u32_f32(spd, 0x3f59999au));   // * 0.85f
    }
    return static_cast<int32_t>(spd);
}

bool GameWorld::is_side_alive(uint8_t side, const GameData& gd) const {
    // DAT_006b87c0[side] (non-wall building) || DAT_006b8268[side] (ground unit): the caches 0x455290 keeps
    // (refreshed in the event step), read by 0x49fb40 and 0x4553e0
    (void)gd;
    const uint8_t s = side & 7u;
    return evs.has_bldg[s] != 0 || evs.has_unit[s] != 0;
}

bool GameWorld::is_unit_actively_cloaked(const UnitEntity& u, const GameData& gd) const {
    // IsCloaked 0x49f5f0: +0x08 & 0x10 and (+0x08 & 4 or the 22-tick flip lock +0x31 > 1). The state is
    // kept by UpdateCloak 0x49f610 in UpdateUnit (origcombat::orig_49f610_update_cloak).
    (void)gd;
    if (!u.alive) return false;
    return origcombat::orig_49f5f0_is_cloaked(u);
}

bool GameWorld::is_unit_stealthed_from(const UnitEntity& u, uint8_t viewer_side, const GameData& gd) const {
    if (!u.alive || is_allied(viewer_side, u.side)) return false;
    return is_unit_actively_cloaked(u, gd);
}

namespace {
// Per-sample 0x46f900 arguments (forced, cooldown, priority), as every original call site passes them
// (FUN_0048dd90(s_H_<x>, forced, cooldown, priority) in the decompilation; disasm for 0x8dc980):
//   non-forced: BUILDING / TRAINING (0x455510, 0x455fc0), ONHOLD (0x457490), CANCELLED (0x455750, 0x4560f0,
//     0x8dc980.c:750), SELL (0x456ee0), BUILDUPGRADE (0x457350), REPAIRUNIT / UNITREPAIRED (0x497b90.c:1455/1523),
//     GUARDING / RETREAT / PORTORDER (0x8dc980.c:697-771, 1531-1545), PRIMARY (0x8dc980, ebx = flags & 0x80 = 0)
//   cooldown 300: UNDERATTACK (0x8d4a80.c:90), HARVATTACK (0x8fc8c0.c:98)
//   cooldown 2000: LOWPOWER / SILOSNEEDED (0x446b6c.c:110/117), WORMSIGN (0x497b90.c:1721)
//   priority 1: REINFORCE (0x46def0.c:122), DEATHLAUNCHED (0x49e860.c:54)
//   everything else: forced, no cooldown, priority 0
struct EvaArgs { bool forced; uint32_t cooldown; int priority; };
EvaArgs eva_args(const std::string& sfx) {
    static const char* const kNonForced[] = {"BUILD", "TRAIN", "HOLD", "CANCL", "SELL", "UPGRD", "MEND",
                                             "GANEW", "GUARD", "RUN",   "ORDER", "PRMRY"};
    for (const char* k : kNonForced) {
        if (sfx == k) return {false, 0, 0};
    }
    if (sfx == "ATACK" || sfx == "HATTK") return {true, 300, 0};
    if (sfx == "POWER" || sfx == "SILOS" || sfx == "WSIGN") return {true, 2000, 0};
    if (sfx == "REINF" || sfx == "LAUNC") return {true, 0, 1};
    return {true, 0, 0};
}
}  // namespace

void GameWorld::play_eva_voice(const char* suffix, AudioEngine* audio, int cooldown_override) const {
    if (!audio || !suffix) return;
    // 0x46f900.c: DAT_008cd4f0[DAT_00798544] == 0 -> S_ (A), == 1 -> H_, anything else -> O_ (F21)
    const uint8_t h = mission.side_house[player_side()];
    const char* prefix = (h == 0) ? "AI_" : (h == 1) ? "HI_" : "OI_";
    EvaArgs a = eva_args(suffix);
    if (cooldown_override >= 0) a.cooldown = static_cast<uint32_t>(cooldown_override);
    audio->play_sample(std::string(prefix) + suffix + ".AUD", a.forced, a.cooldown, a.priority);
}

bool GameWorld::can_deploy_mcv(const UnitEntity& u, const GameData& gd) const {
    // 0x443250 -> 0x8fcb60(blockFrom +0x4a, +0x4b) (disasm 0x49b1eb-0x49b1f3): y != 0; the 3x3 squares around
    // it must be on the map and buildable (0x8000); the centre may hold the MCV itself (0x8) but nothing of
    // 0x7013f0, every other square nothing of 0x7013f8
    (void)gd;
    const int x = u.bf_x, y = u.bf_y;
    if (y == 0) return false;
    for (int r = y - 1; r <= y + 1; ++r) {
        for (int c = x - 1; c <= x + 1; ++c) {
            if (c < 0 || c >= mission.width || r >= mission.height) return false;
            const uint32_t f = mission.at(c, r).oflags;
            const bool bad = (f & 0x8000u) == 0 || ((f & 0x7013f8u) != 0 && (c != x || r != y)) || ((f & 0x7013f0u) != 0 && (c == x || r == y));
            if (bad) return false;
        }
    }
    return true;
}

bool GameWorld::has_repair_pad(uint8_t side, const GameData& gd) const {
    for (const auto& b : mission.buildings) {
        if (b.alive && b.side == side && b.type < gd.buildings.size() && gd.buildings[b.type].behavior == 6) {
            return true;
        }
    }
    return false;
}

void GameWorld::place_mcv_conyard(UnitEntity& u, const GameData& gd, AudioEngine* audio) {
    // UpdateUnit state 0x1e (disasm 0x49b20b-0x49b2e9): PlaceBuilding 0x4563b0 at (blockFrom - 1) and the
    // building hp from the x87 ratio (origstates::orig_49b248_conyard_hp); the building itself is made by
    // create_building_4563b0, the port of 0x4563b0.
    const uint8_t s = u.side & 7u;
    const int tx = static_cast<int>(u.bf_x) - 1;                      // disasm 0x49b2c4: blockFrom - 1
    const int ty = static_cast<int>(u.bf_y) - 1;
    // disasm 0x49b18d-0x49b1e5: the first template of behaviour 2 (+0x5c) whose +0x04 has the house's bit
    int cy_type = -1;
    {
        const uint8_t hb = static_cast<uint8_t>(1u << (mission.side_house[s] & 7u));
        for (int i = 0; i < static_cast<int>(gd.buildings.size()); ++i) {
            if ((gd.buildings[i].side_mask & hb) != 0 && gd.buildings[i].behavior == 2) { cy_type = i; break; }
        }
    }
    if (cy_type < 0) return;
    const auto& bt = gd.buildings[cy_type];
    const int32_t cy_hp = origstates::orig_49b248_conyard_hp(u.hp, gd.units[u.type].max_hp, bt.max_hp);
    release_unit_tile_claims(u, gd);
    origmap::orig_497b90_mcv_deploy(*this, u.id);                     // .c:1861 blockFrom loses bit 8
    // disasm 0x49b2c4: 0x4563b0(side, type, bf_x - 1, bf_y - 1, 0, 0, 0): counters, the yard's concrete (unless
    // template +0x58 & 0x400000), 0x44dac0, the concrete count (hp and the 0x8000 flag), 0x4563ef, the skirt
    const int bi = create_building_4563b0(s, cy_type, tx, ty, false, false, false, gd);
    if (bi < 0) return;
    // disasm 0x49b29f-0x49b2e9: index != 0xffff -> +0x24 = __ftol(maxB * (float)(hp / maxU))
    mission.buildings[static_cast<size_t>(bi)].hp = cy_hp;
    rebuild_occupancy(gd);
    recalc_power(s, gd);
    if (bt.sight_range > 0) {
        reveal_44e330(s, bt, tx, ty, gd);
    }
    validate_side_queues_and_prereqs(s, gd);
    if (s == player_side()) {
        refresh_viewer_sidebar_lists(gd);
        if (audio) {
            const std::string bw = gd.get_sample_wav(gd.get_sample_id("S_BUILDUP"));   // 0x497b90.c:1869-1872 via 0x46f540
            if (!bw.empty()) play_sfx_at(audio, bw, tx * 32, ty * 32);
        }
    }
}


void GameWorld::assign_control_group(int group) {
    if (group < 0 || group > 9) return;
    const uint8_t ps = player_side();
    bool any = false;
    for (const auto& u : mission.units) {
        if (u.alive && u.selected && u.side == ps) { any = true; break; }
    }
    if (!any) return;
    for (auto& u : mission.units) {
        if (u.control_group == group) u.control_group = -1;
        if (u.alive && u.selected && u.side == ps) u.control_group = static_cast<int8_t>(group);
    }
}


bool GameWorld::recall_control_group(int group, int& out_cx, int& out_cy, bool additive) {
    if (group < 0 || group > 9) return false;
    const uint8_t ps = player_side();
    int sum_x = 0, sum_y = 0, count = 0;
    for (auto& u : mission.units) {
        if (u.alive && !u.airlifted && (u.uflags & 0x40u) == 0 && u.side == ps && u.control_group == group) {
            u.selected = true;
            sum_x += (u.x_fp >> 16);
            sum_y += (u.y_fp >> 16);
            ++count;
        } else if (!additive) {
            u.selected = false;
        }
    }
    if (!additive || count > 0) {
        for (auto& b : mission.buildings) b.selected = false;
    }
    if (count > 0) {
        out_cx = sum_x / count;
        out_cy = sum_y / count;
        return true;
    }
    return false;
}

bool GameWorld::select_next_unit(int& out_cx, int& out_cy, const GameData& gd, AudioEngine* audio) {
    const uint8_t ps = player_side();
    std::vector<size_t> own_indices;
    int cur_pos = -1;
    for (size_t i = 0; i < mission.units.size(); ++i) {
        const auto& u = mission.units[i];
        if (!u.alive || u.airlifted || (u.uflags & 0x40u) != 0 || u.side != ps) continue;
        if (u.type < gd.units.size() && gd.units[u.type].behavior == 5) continue;
        if (u.selected && cur_pos < 0) cur_pos = static_cast<int>(own_indices.size());
        own_indices.push_back(i);
    }
    if (own_indices.empty()) return false;

    for (auto& b : mission.buildings) b.selected = false;
    for (auto& u : mission.units) u.selected = false;

    const size_t next_idx = own_indices[static_cast<size_t>((cur_pos + 1) % static_cast<int>(own_indices.size()))];
    auto& sel = mission.units[next_idx];
    sel.selected = true;
    out_cx = sel.x_fp >> 16;
    out_cy = sel.y_fp >> 16;
    play_unit_voice(sel, false, gd, audio);
    return true;
}

bool GameWorld::center_on_selected(int& out_cx, int& out_cy) const {
    const uint8_t ps = player_side();
    int sum_x = 0, sum_y = 0, count = 0;
    for (const auto& u : mission.units) {
        if (u.alive && u.selected && u.side == ps) {
            sum_x += (u.x_fp >> 16);
            sum_y += (u.y_fp >> 16);
            ++count;
        }
    }
    if (count > 0) {
        out_cx = sum_x / count;
        out_cy = sum_y / count;
        return true;
    }
    for (const auto& b : mission.buildings) {
        if (b.alive && b.selected && b.side == ps) {
            out_cx = b.tile_x * 32 + 32;
            out_cy = b.tile_y * 32 + 32;
            return true;
        }
    }
    return false;
}


const ProductionQueue& GameWorld::active_unit_queue(int unit_type, const GameData& gd) const {
    (void)gd;
    // the slots CSide +0x26530 are general (0x455510): the first one holding the type
    static const ProductionQueue kEmpty{};
    const int k = origprod::find_unit_slot(economy[player_side()], unit_type);
    return (k >= 0) ? economy[player_side()].unit_queues[static_cast<size_t>(k)] : kEmpty;
}

int GameWorld::special_unit_charge(uint8_t side, int unit_type) const {
    // progress of the slot holding the special type (Pick 0x4466e0 -> 0x455510), the same for every side
    const int k = origprod::find_unit_slot(economy[side & 7u], unit_type);
    return (k >= 0) ? static_cast<uint16_t>(economy[side & 7u].unit_queues[static_cast<size_t>(k)].progress) : 0;
}

void GameWorld::recalc_power(uint8_t side, const GameData& gd) {
    int gen = 0;
    int use = 0;
    for (const auto& b : mission.buildings) {
        if (!b.alive || b.side != side || b.type >= gd.buildings.size()) continue;
        const int pd = gd.buildings[b.type].power_delta;
        if (pd < 0) {
            // 0x46ca00: hp * 100 / template max hp (DAT_006dc540), unsigned
            const int hp_pct = static_cast<int>(static_cast<uint32_t>(std::max(0, b.hp) * 100) /
                                                std::max<uint32_t>(1u, static_cast<uint32_t>(gd.buildings[b.type].max_hp)));
            gen += ((-pd) * hp_pct) / 100;
        } else if (pd > 0) {
            use += pd;
        }
    }
    if (gen > 0) {
        gen += 200;
        use += 200;
    }
    economy[side & 7].power_generated = gen;
    economy[side & 7].power_consumed = use;
}

int GameWorld::power_percent(uint8_t side) const {
    bool any_bldg = false;
    for (const auto& b : mission.buildings) {
        if (b.alive && b.side == side) {
            any_bldg = true;
            break;
        }
    }
    if (!any_bldg) return 0;
    const auto& ec = economy[side & 7];
    if (ec.power_consumed <= 0) return 200;
    return (std::max(0, ec.power_generated) * 100) / ec.power_consumed;
}

std::vector<int> GameWorld::side_buildable_units(uint8_t side, const GameData& gd) const {
    // CSide +0x261ac count / +0x261b4 types as the last 0x46be50 call left them
    (void)gd;
    const auto& ec = economy[side & 7u];
    return std::vector<int>(ec.unit_list.begin(), ec.unit_list.begin() + std::min<int>(ec.unit_list_n, 60));
}

std::vector<int> GameWorld::side_buildable_buildings(uint8_t side, const GameData& gd) const {
    // CSide +0x260b4 count / +0x260bc types as the last 0x46be50 call left them
    (void)gd;
    const auto& ec = economy[side & 7u];
    return std::vector<int>(ec.bldg_list.begin(), ec.bldg_list.begin() + std::min<int>(ec.bldg_list_n, 60));
}

// 0x46be50 -> Gruntmods 0x8d5e00 -> 0x46bff0: the side's building and unit lists rebuilt, queued items that left
// them refunded, DEATHPREPPING for the local side.
void GameWorld::validate_side_queues_and_prereqs(uint8_t side, const GameData& gd) {
    const uint8_t s = side & 7u;
    auto& ec = economy[s];
    const uint8_t house = mission.side_house[s] & 7u;
    const uint32_t tech = mission.side_tech[s];
    auto lvl = [&](int32_t g) -> uint32_t { return (g >= 0 && g < 24) ? ec.group_upgrade_level[static_cast<size_t>(g)] : 0u; };
    // 0x46be50.c:36-58: the old lists kept for the comparison below; 0x46c640 clears both
    const std::vector<int> old_b = side_buildable_buildings(s, gd), old_u = side_buildable_units(s, gd);
    ec.bldg_list.fill(-1);
    ec.unit_list.fill(-1);
    ec.bldg_list_n = 0;
    ec.unit_list_n = 0;
    // 0x46be50.c:59-97 (disasm 0x46bf07-0x46bfe0): per building group the OR of the side masks (template +0x04) of the
    // side's buildings; flag = a building with template +0x10 == 9 (the construction yards)
    std::array<uint8_t, 256> mask{};
    bool yard = false;
    for (auto& b : mission.buildings) {
        if (!b.alive || (b.side & 7u) != s || b.type >= gd.buildings.size()) continue;
        const auto& bt = gd.buildings[b.type];
        mask[bt.building_group] |= bt.side_mask;
        if (bt.tech_levels[0] == 9) yard = true;                      // disasm 0x46bf24-0x46bf2d
        if (bt.building_group < 24) b.upgrade_level = ec.group_upgrade_level[bt.building_group];   // [mirror] renderer star
    }
    // 0x8d5e00 + 0x46bff0.c:48-54: the unlock table +0x24718 is cleared when there is no yard or rules.ini
    // BuildingsAlwaysNeedPrerequisites (DAT_0099c0c2) is set
    if (!(yard && gd.vars.buildings_always_need_prerequisites == 0)) ec.unlocked_buildings.fill(false);
    if (yard) {                                                       // 0x46bff0.c:90-125: templates whose prerequisites hold
        for (size_t i = 0; i < gd.buildings.size() && i < 100; ++i) {
            const auto& bt = gd.buildings[i];
            const int32_t p1 = bt.prereq1;
            bool ok = p1 != -1 && (bt.build_side_mask & mask[static_cast<uint8_t>(p1)]) != 0;
            if (tech < bt.tech_levels[0]) ok = false;
            if (lvl(p1) < bt.prereq1_upgrade_req) ok = false;
            if (bt.prereq2 != -1) {
                if ((bt.prereq2_side_mask & mask[static_cast<uint8_t>(bt.prereq2)]) == 0) ok = false;
                if (lvl(bt.prereq2) < bt.prereq2_upgrade_req) ok = false;
            }
            if (ok) ec.unlocked_buildings[i] = true;
        }
    }
    auto bldg_listed_group = [&](uint8_t g) {
        for (int k = 0; k < ec.bldg_list_n; ++k)
            if (gd.buildings[static_cast<size_t>(ec.bldg_list[static_cast<size_t>(k)])].building_group == g) return true;
        return false;
    };
    for (size_t i = 0; i < gd.buildings.size() && i < 100; ++i) {    // .c:126-138 0x46c450(group, 1) -> 0x46c680
        if (!ec.unlocked_buildings[i]) continue;
        const uint8_t g = gd.buildings[i].building_group;
        if (g == 0xff || bldg_listed_group(g)) continue;              // 0x46c450 returns 0 / 0xff
        const int t = MissionState::resolve_building_for_house(g, house, gd);
        if (t < 0 || ec.bldg_list_n >= 60) continue;                  // "Too many building icons" (logged)
        ec.bldg_list[static_cast<size_t>(ec.bldg_list_n++)] = static_cast<int16_t>(t);
    }
    auto unit_listed_group = [&](uint8_t g) {
        for (int k = 0; k < ec.unit_list_n; ++k)
            if (gd.units[static_cast<size_t>(ec.unit_list[static_cast<size_t>(k)])].unit_group == g) return true;
        return false;
    };
    for (size_t i = 0; i < gd.units.size(); ++i) {                    // .c:139-178 0x46c570(group, 1) -> 0x46c6d0
        const auto& ut = gd.units[i];
        const int32_t p1 = ut.prereq1_bldg_grp;
        bool ok = false;
        if (p1 != -1) {
            if ((ut.build_side_mask & mask[static_cast<uint8_t>(p1)]) != 0) ok = true;
            if (lvl(p1) < ut.upgrade_req) ok = false;
        }
        if (ut.prereq2_bldg_grp != -1 && mask[static_cast<uint8_t>(ut.prereq2_bldg_grp)] == 0) ok = false;
        if (tech < ut.tech_level) ok = false;
        if (ut.is_multiplayer_only != 0) {
            if (!is_skirmish && !is_multiplayer) ok = false;          // DAT_007984c4 == 0 && DAT_00797e34 != 1
            if (ut.behavior == 0x0e && worms_level == 0) ok = false;  // DAT_006b9838
        }
        if (!ok || unit_listed_group(ut.unit_group)) continue;
        const int t = MissionState::resolve_unit_for_house(ut.unit_group, house, gd);
        if (t < 0 || ec.unit_list_n >= 60) continue;                  // "Too many unit icons" (logged)
        ec.unit_list[static_cast<size_t>(ec.unit_list_n++)] = static_cast<int16_t>(t);
    }
    // 0x46be50.c:63-83 + 0x46bff0.c:46-81: the base rectangle +0x262e8..+0x262eb (buildings, else units), stored
    origai::orig_46be50_base_rect(*this, gd, s, ec.base_rect_262e8);
    const std::vector<int> new_b = side_buildable_buildings(s, gd), new_u = side_buildable_units(s, gd);
    // .c:179-205: each building type of the old list not in the new one: the building slot holding it is refunded
    // progress * cost / 0x5a00 (0x8dc520, 0x8d5e10) and +0x2651c = 0xffff
    for (int t : old_b) {
        if (std::find(new_b.begin(), new_b.end(), t) != new_b.end()) continue;
        if (ec.bldg_queue.building_type < 0 || static_cast<uint8_t>(t) != ec.bldg_queue.building_type) continue;
        const uint32_t cost = static_cast<uint32_t>(sim_bldg_cost(ec.bldg_queue.building_type, s, gd));
        refund_money(s, static_cast<int32_t>((static_cast<uint32_t>(static_cast<uint16_t>(ec.bldg_queue.progress)) * cost) / 0x5a00u), gd);
        ec.bldg_queue.building_type = -1;
        if (s == player_side()) placing_building = false;             // [presentation]
    }
    // .c:206-236: each unit type of the old list not in the new one: every slot holding it is refunded and cleared
    for (int t : old_u) {
        if (std::find(new_u.begin(), new_u.end(), t) != new_u.end()) continue;
        for (auto& uq : ec.unit_queues) {
            if (uq.building_type < 0 || static_cast<uint8_t>(t) != uq.building_type) continue;
            const uint32_t cost = static_cast<uint32_t>(sim_unit_cost(uq.building_type, s, gd));
            refund_money(s, static_cast<int32_t>((static_cast<uint32_t>(static_cast<uint16_t>(uq.progress)) * cost) / 0x5a00u), gd);
            uq.building_type = -1;
        }
    }
    // .c:237-263: the local side: DEATHPREPPING when the Death Hand is in the new list and was not in the old one
    if (s == player_side()) {
        const int dh = static_cast<int>(gd.special_indices.unit_death_hand);
        const bool was = std::find(old_u.begin(), old_u.end(), dh) != old_u.end();
        const bool now = std::find(new_u.begin(), new_u.end(), dh) != new_u.end();
        if (!was && now) pending_eva_prep = true;                     // [presentation] played by DoIconBuild
        viewer_death_hand_listed = now;
    }
    // [presentation] the building shown as upgrading (not part of 0x46bff0)
    if (ec.upgrade_bldg_id != 0) {
        const BuildingEntity* ub = find_building(ec.upgrade_bldg_id);
        if (!ub || !ub->alive || ub->side != s) ec.upgrade_bldg_id = 0;
    }
}

void GameWorld::refresh_viewer_sidebar_lists(const GameData& gd) {
    // [presentation] the viewer's sidebar lists, recomputed from the side's buildings; reads only
    buildable_buildings.clear();
    buildable_units.clear();
    starport_units.clear();
    upgradeable_buildings.clear();

    const uint8_t ps = player_side();
    const auto& ec = economy[ps];
    if (is_multiplayer || ec.upgrade_bldg_id != 0 || ec.upgrading_group >= 0) {
        upgrade_paused = ec.upgrade_paused;
    }
    cached_return_to_spice = (gd.vars.return_credits_to_spice_storage != 0);
    cached_player_storage_cap = get_storage_capacity(ps, gd);
    const uint8_t house = mission.side_house[ps] & 7u;
    const int hbit = house_bit_for_side(house);
    const int tech = static_cast<int>(mission.side_tech[ps]);

    std::array<bool, 24> has_grp{};
    std::array<uint8_t, 64> owned_grp_side_mask{};
    bool has_pal_at = false, has_pal_or = false, has_pal_hk = false;
    for (const auto& b : mission.buildings) {
        if (!b.alive || b.side != ps || b.type >= gd.buildings.size()) continue;
        const auto& bt = gd.buildings[b.type];
        const uint8_t grp = bt.building_group;
        if (grp < 64) {
            owned_grp_side_mask[grp] |= bt.side_mask;
        }
        if (bt.behavior == 19) has_pal_at = true;
        else if (bt.behavior == 18) has_pal_or = true;
        else if (bt.behavior == 17) has_pal_hk = true;
        if (grp < 24) has_grp[grp] = true;
    }
    auto owns_grp = [&](int grp) -> bool {
        if (grp < 0 || grp >= 24) return true;
        return has_grp[grp];
    };
    auto upg_of_grp = [&](int grp) -> int {
        if (grp < 0 || grp >= 24) return 0;
        return static_cast<int>(ec.group_upgrade_level[grp]);
    };

    // the side's own icon lists (0x46bff0): one source for the sidebar, the orders and the AI
    (void)has_pal_at; (void)has_pal_or; (void)has_pal_hk; (void)upg_of_grp; (void)owns_grp; (void)hbit; (void)tech;
    buildable_buildings = side_buildable_buildings(ps, gd);           // CSide +0x260b4 (the sidebar 0x427690 reads it)
    buildable_units = side_buildable_units(ps, gd);                   // CSide +0x261ac

    if (has_starport(ps, gd)) {
        if (has_frigate_inbound(ps)) starport_purchase_queued = false;
        for (int k = 0; k < 8; ++k) {
            const int r_uid = ec.starport_icons[k];
            if (r_uid < 0 || r_uid >= static_cast<int>(gd.units.size())) continue;
            if (std::find(starport_units.begin(), starport_units.end(), r_uid) == starport_units.end()) {
                starport_units.push_back(r_uid);
            }
        }
    } else {
        starport_tab = false;
        starport_purchase_queued = false;
        if (sidebar_mode == SidebarMode::Starport) sidebar_mode = SidebarMode::Main;
    }

    const BuildingEntity* active_ub = (ec.upgrade_bldg_id != 0) ? find_building(ec.upgrade_bldg_id) : nullptr;
    {
        std::array<int, 24> upg_type_by_grp{};
        upg_type_by_grp.fill(-1);
        for (const auto& b : mission.buildings) {
            if (!b.alive || b.side != ps || b.type >= gd.buildings.size()) continue;
            const uint8_t grp = gd.buildings[b.type].building_group;
            if (grp >= 24 || upg_type_by_grp[grp] != -1) continue;
            const bool is_upgrading = (ec.upgrading_group == static_cast<int>(grp)) ||
                                      (active_ub && gd.buildings[active_ub->type].building_group == grp);
            if (!origprod::orig_4431d0_can_upgrade(*this, gd, ps, grp) && !is_upgrading) continue;   // 0x4431d0
            upg_type_by_grp[grp] = static_cast<int>(b.type);
        }
        for (int id = 0; id < static_cast<int>(gd.buildings.size()); ++id) {
            const uint8_t grp = gd.buildings[id].building_group;
            if (grp < 24 && upg_type_by_grp[grp] == id) {
                upgradeable_buildings.push_back(id);
            }
        }
    }
    if (upgradeable_buildings.empty() && ec.upgrade_bldg_id == 0 && sidebar_mode == SidebarMode::Upgrade) {
        sidebar_mode = SidebarMode::Main;
    }
    bldg_scroll = std::clamp(bldg_scroll, 0, std::max(0, static_cast<int>(buildable_buildings.size()) - 1));
    unit_scroll = std::clamp(unit_scroll, 0, std::max(0, static_cast<int>(buildable_units.size()) - 1));
}

void GameWorld::refresh_buildable_lists(const GameData& gd) {
    if (is_multiplayer) {
        for (uint8_t s = 0; s < 8; ++s) validate_side_queues_and_prereqs(s, gd);
    } else {
        validate_side_queues_and_prereqs(player_side(), gd);
    }
    refresh_viewer_sidebar_lists(gd);
}

// Player placement as 0x8d8ac0 (buildings, foundation mask +0x50) and 0x8d9190 (concrete, behaviour 15, mask
// +0x54, param_4 = 1), called from the draw tree 0x428ca0.c:22-39 for the side placing. Adjacency: some square
// within build distance (+0x8e, 0 -> 2) of a footprint square carries one of the side's buildings on a square
// whose base tile is buildable (bit 0x10, side bits, TILEATR & 0x8000 of the base tile) or the side's concrete
// (0x800, side bits 17..19); a footprint square off the map spoils it. Each square: & 0x7013f8 == 0 (no spice,
// timed object, building, vehicle, infantry), the terrain test 0x8d9690 (+0x8d), and for concrete no concrete.
bool GameWorld::placement_adjacent(uint8_t side, int bldg_type, int ox, int oy, const GameData& gd) const {
    if (bldg_type < 0 || bldg_type >= static_cast<int>(gd.buildings.size())) return false;
    const auto& bt = gd.buildings[bldg_type];
    const uint32_t mask = bt.placement_mask();
    const int r = (bt.build_distance != 0) ? static_cast<int>(bt.build_distance) : 2;
    const int W = mission.width, H = mission.height;
    bool oob = false;
    uint8_t found = 0;
    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 4; ++col) {
            if ((mask & (1u << (row * 4 + col))) == 0) continue;
            const int tx = ox + col, ty = oy + row;
            if (tx >= W || ty >= H || tx < 0 || ty < 0) { oob = true; continue; }
            for (int y = std::max(0, ty - r); y < std::min(H, ty + r + 1); ++y) {
                for (int x = std::max(0, tx - r); x < std::min(W, tx + r + 1); ++x) {
                    const auto& c = mission.at(x, y);
                    const uint32_t f = c.oflags;
                    if ((f & 0x10u) != 0 && c.orig_tile_index < 800u && (mission.tile_attrs[c.orig_tile_index] & 0x8000u) != 0 &&
                        (f & 7u) == (side & 7u)) found |= 1u;
                    if ((f & 0x800u) != 0 && ((f >> 17) & 7u) == (side & 7u)) found |= 2u;
                }
            }
        }
    }
    return found != 0 && !oob;
}

bool GameWorld::is_placement_tile_valid(uint8_t side, int bldg_type, int origin_tx, int origin_ty,
                                        int tx, int ty, const GameData& gd) const {
    if (bldg_type < 0 || bldg_type >= static_cast<int>(gd.buildings.size())) return false;
    if (!mission.in_bounds(tx, ty)) return false;
    const auto& bt = gd.buildings[bldg_type];
    const uint32_t f = mission.at(tx, ty).oflags;
    if ((f & 0x7013f8u) != 0) return false;
    if (bt.behavior == 15 && (f & 0x800u) != 0) return false;        // 0x8d9190 with param_4 = 1
    const uint32_t tr = static_cast<uint8_t>(bt.terrain_restriction);   // 0x8d9690(f, 0x8000, +0x8d)
    bool terrain_ok = false;
    if (tr == 0) terrain_ok = (f & 0x8000u) != 0;
    else if (tr < 8) terrain_ok = (f >> 29) == tr;
    else if (tr < 15) terrain_ok = (((f >> 29) ^ 7u) & tr) == 0;
    else if (tr == 15) terrain_ok = ((f >> 16) & 1u) != 0;
    if (!terrain_ok) return false;
    return placement_adjacent(side, bldg_type, origin_tx, origin_ty, gd);
}

bool GameWorld::can_place_building(uint8_t side, int bldg_type, int tx, int ty, const GameData& gd) const {
    // 0x8d9190 (concrete): any footprint square valid; 0x8d8ac0 (buildings): every footprint square valid
    if (bldg_type < 0 || bldg_type >= static_cast<int>(gd.buildings.size())) return false;
    const auto& bt = gd.buildings[bldg_type];
    const uint32_t fmask = bt.placement_mask();
    const bool concrete = (bt.behavior == 15);
    bool any = false;
    for (int dy = 0; dy < 4; ++dy) {
        for (int dx = 0; dx < 4; ++dx) {
            if ((fmask & (1u << (dy * 4 + dx))) == 0) continue;
            const bool ok = is_placement_tile_valid(side, bldg_type, tx, ty, tx + dx, ty + dy, gd);
            if (ok) any = true;
            else if (!concrete) return false;
        }
    }
    return any;
}


const BuildingEntity* GameWorld::find_primary_building_of_behavior(uint8_t side, uint8_t beh, const GameData& gd) const {
    // the primary slot of the behaviour (+0x26098 .. +0x260ac, orig_building.cpp); other behaviours: the first
    const int pi = origbldg::primary_building(*this, gd, side & 7u, beh);
    if (pi >= 0) return &mission.buildings[static_cast<size_t>(pi)];
    if (origbldg::primary_slot_for_behaviour(beh) >= 0) return nullptr;
    for (const auto& b : mission.buildings) {
        if (!b.alive || (b.side & 7u) != (side & 7u) || b.type >= gd.buildings.size()) continue;
        if (gd.buildings[b.type].behavior == beh) return &b;
    }
    return nullptr;
}

bool GameWorld::place_building(uint8_t side, int bldg_type, int tx, int ty,
                               const GameData& gd, AudioEngine* audio, bool from_order) {
    // ProcessOrder 0x457810 case 0x13 (order 0x26, .c:537-580) after its own checks: +0x2651c = 0xffff, then
    // concrete (behaviour 0xf) through 0x456210 with the template's +0x54 mask and S_BUILDCONC, or any other
    // building through 0x4563b0(side, type, x, y, 0, 0, 0) and S_BUILDUP (sounds for the local side only).
    if (bldg_type < 0 || bldg_type >= static_cast<int>(gd.buildings.size())) return false;
    if (!from_order && !can_place_building(side, bldg_type, tx, ty, gd)) return false;
    const auto& bt = gd.buildings[static_cast<size_t>(bldg_type)];
    const uint8_t s = side & 7u;
    const bool local = s == player_side();
    economy[s].bldg_queue.building_type = -1;                        // .c:542 / :569 +0x2651c = 0xffff (type only)
    if (bt.behavior == 0x0f) {
        lay_concrete_456210(s, bt, tx, ty, bt.impassable_mask, gd);   // .c:545-550 (mask DAT_006dc594 = +0x54)
        if (local) {
            placing_building = false;
            if (audio) {                                              // .c:551-557 S_BUILDCONC via 0x46f540
                const std::string wav = gd.get_sample_wav(gd.get_sample_id("S_BUILDCONC"));
                if (!wav.empty()) play_sfx_at(audio, wav, tx * 32, ty * 32);
            }
        }
        return true;
    }
    if (add_building_4563b0(s, bldg_type, tx, ty, false, false, false, gd) < 0) return false;   // .c:570-571
    if (local) {
        placing_building = false;
        if (audio) {                                                  // .c:572-576 S_BUILDUP via 0x46f540
            const std::string wav = gd.get_sample_wav(gd.get_sample_id("S_BUILDUP"));
            if (!wav.empty()) play_sfx_at(audio, wav, tx * 32, ty * 32);
        }
    }
    return true;
}

bool GameWorld::sell_building_by_id(int bldg_id, const GameData& gd, AudioEngine* audio) {
    // SellBuilding 0x456ee0 (orig_building.cpp): +0x28 |= 4 and anim1 runs backwards; the building stays
    // in its side's list (power, prerequisites, squares) until the animation ends, its survivors come at
    // the anim1_split frame and the half-cost refund is paid when it is removed (0x458e90.c:97-109).
    auto* b = find_building(bldg_id);
    if (!b || !b->alive || b->type >= gd.buildings.size()) return false;
    const uint8_t bside = b->side & 7u;
    const int bi = static_cast<int>(b - mission.buildings.data());
    if (!origbldg::orig_456ee0_sell(*this, gd, audio, bi)) return false;
    if (bside == player_side()) {
        sell_mode = false;
    }
    return true;
}

bool GameWorld::can_set_primary_building(int bldg_id, const GameData& gd) const {
    // CanSetPrimaryBuilding 0x4432f0(type): the local side's count of the type's group (+0x245c1) > 1 and the
    // behaviour in the jump table 0x44335c / 0x443348 (callers check the side and the primary bit 0x80)
    const uint8_t ps = player_side();
    const auto* tgt = find_building(bldg_id);
    if (!tgt || !tgt->alive || tgt->type >= gd.buildings.size()) return false;
    const auto& tbt = gd.buildings[tgt->type];
    const uint8_t beh = tbt.behavior;
    // jump table 0x44335c / 0x443348 (bytes read from the binary): 2, 7, 8, 9, 11, 12, 13, 17, 18, 19 -- not 10
    if (!(beh == 2 || (beh >= 7 && beh <= 9) || (beh >= 11 && beh <= 13) || (beh >= 17 && beh <= 19))) return false;
    int grp_cnt = 0;
    for (const auto& b : mission.buildings) {
        if (b.alive && b.side == ps && b.type < gd.buildings.size() &&
            gd.buildings[b.type].building_group == tbt.building_group) {
            if (++grp_cnt >= 2) return true;
        }
    }
    return false;
}

void GameWorld::play_sfx_at(AudioEngine* audio, const std::string& wav, int wx_px, int wy_px) const {
    // FUN_0046f540 (0x46f540.c:20-58): tile distance of the sample from the view centre tile
    // (cam >> 5) + ((view / 2) >> 5). Pan 0x40 inside half a view, else max(0x10, 0x40 - 0x40 dx / mapW), mirrored
    // to the right. Volume 50 when dx <= half_w and dy <= half_h (tile test only, F15), else
    // max(5, 35 - 35 max(dx, dy) / mapW) (5 when max(dx, dy) >= mapW); the audio layer scales by SFXVolume / 100.
    if (!audio || wav.empty()) return;
    if (!listener_valid) {
        audio->play_positional(wav, 0x40, 50);
        return;
    }
    const int half_vw = (listener_view_w / 2) >> 5;
    const int half_vh = (listener_view_h / 2) >> 5;
    const int cx_tile = (listener_cam_x >> 5) + half_vw;
    const int cy_tile = (listener_cam_y >> 5) + half_vh;
    const int tx = (wx_px >> 5) & 0xff;                                // param_2 & 0xff
    const int ty = (wy_px >> 5) & 0xff;
    const int dx = std::abs(cx_tile - tx);
    const int dy = std::abs(cy_tile - ty);
    const int map_w = std::max<int>(1, mission.width);                 // DAT_00517de8

    int pan_128 = 0x40;
    if (half_vw < dx) {
        pan_128 = 0x40 - (dx * 0x40) / map_w;
        if (pan_128 < 0x10) pan_128 = 0x10;
        if (cx_tile < tx) pan_128 = 0x80 - pan_128;
    }
    int vol = 0x32;
    const int max_d = std::max(dx, dy);
    if (half_vw < dx || half_vh < dy) {
        vol = (map_w <= max_d) ? 5 : 0x23 - (max_d * 0x23) / map_w;
        if (vol < 5) vol = 5;
    }
    audio->play_positional(wav, pan_128, vol);
}

TileCoord GameWorld::find_free_tile_near(int cx, int cy, bool is_infantry, const GameData& gd, uint8_t side) const {
    // [tool / test helper, not an original entry point] nearest square (rings around cx, cy) a new unit can
    // stand on, by the original tile word: passable for its kind, no building / vehicle, and for
    // infantry a free sub-slot of the same side
    const uint32_t req = is_infantry ? 0x4000u : 0x2000u;
    for (int r = 0; r <= 12; ++r) {
        for (int dy = -r; dy <= r; ++dy) {
            for (int dx = -r; dx <= r; ++dx) {
                if (std::max(std::abs(dx), std::abs(dy)) != r) continue;
                const int tx = cx + dx;
                const int ty = cy + dy;
                if (!mission.in_bounds(tx, ty)) continue;
                const uint32_t f = mission.at(tx, ty).oflags;
                if ((f & req) == 0 || (f & 0x01000018u) != 0) continue;
                if (is_infantry) {
                    if ((f & 0x3e0u) == 0x3e0u) continue;
                    if ((f & 0x3e0u) != 0 && side != 0xFFu && ((f >> 25) & 7u) != (side & 7u)) continue;
                } else if ((f & 0x3e0u) != 0) {
                    continue;
                }
                return {tx, ty};
            }
        }
    }
    (void)gd;
    return {std::clamp(cx, 0, static_cast<int>(mission.width) - 1),
            std::clamp(cy, 0, static_cast<int>(mission.height) - 1)};
}

void GameWorld::orig_8d5fb0_place_player(uint8_t side, uint8_t house, int fx, int fy, int tech, int unit_count,
                                         const GameData& gd) {
    // 0x8d5fb0.c:782-889, one player of a skirmish / multiplayer game. The MCV: the last unit template with
    // behaviour 6 (.c:719-728), by its group for the house (0x46c570), at the flag moved by 0x4a60e0(&x, &y, 6),
    // made by 0x455870 (DAT_00986150, the MCV switch, is 1 in .p_data and never written).
    int mcv = -1;
    for (int i = 0; i < 60 && i < static_cast<int>(gd.units.size()); ++i) {
        if (gd.units[static_cast<size_t>(i)].behavior == 6) mcv = i;
    }
    if (mcv < 0) return;                                              // "There is no MCV!"
    uint8_t x = static_cast<uint8_t>(fx), y = static_cast<uint8_t>(fy);
    origair::orig_4a60e0_square(*this, &x, &y, 6);
    const int mt = MissionState::resolve_unit_for_house(gd.units[static_cast<size_t>(mcv)].unit_group, house, gd);
    if (mt >= 0 && mt < static_cast<int>(gd.units.size())) {
        origair::orig_455870_add_unit(*this, gd, side, static_cast<uint8_t>(mt), x, y, x, y);
    }
    // .c:811-889: TECHPOS row tech * 10 + k; a slot whose first byte is 0xff is skipped; the square is the
    // flag plus the offset, clamped to the map, moved by 0x4a60e0(&x, &y, 6); the type is the house's byte
    // of the slot through 0x46c570
    for (int k = 0; k < unit_count && k < 10; ++k) {
        const auto& tp = gd.techpos[static_cast<size_t>(tech)][static_cast<size_t>(k)];
        if (tp.at_unit_grp == 0xFFu) continue;
        const uint8_t grp = (house == 1) ? tp.hk_unit_grp : (house == 2) ? tp.or_unit_grp : tp.at_unit_grp;
        int ux = fx + static_cast<int8_t>(tp.dx);
        int uy = fy + static_cast<int8_t>(tp.dy);
        if (ux < 0) ux = 0;
        if (uy < 0) uy = 0;
        if (ux >= static_cast<int>(mission.width)) ux = mission.width - 1;
        if (uy >= static_cast<int>(mission.height)) uy = mission.height - 1;
        uint8_t sx = static_cast<uint8_t>(ux), sy = static_cast<uint8_t>(uy);
        origair::orig_4a60e0_square(*this, &sx, &sy, 6);
        const int ut = MissionState::resolve_unit_for_house(grp, house, gd);
        if (ut < 0 || ut >= static_cast<int>(gd.units.size())) continue;
        origair::orig_455870_add_unit(*this, gd, side, static_cast<uint8_t>(ut), sx, sy, sx, sy);
    }
}

UnitEntity* GameWorld::spawn_unit(uint8_t side, int unit_type, int tx, int ty, const GameData& gd) {
    if (unit_type < 0 || unit_type >= static_cast<int>(gd.units.size())) return nullptr;
    const auto& ut = gd.units[unit_type];
    // Aircraft (behaviours 2 / 8 / 9 / 10) are made by the ModelAddUnit port (orig_air.cpp, 0x45593e.c:115-158).
    if (ut.behavior == 2 || ut.behavior == 8 || ut.behavior == 9 || ut.behavior == 10) {
        const int ai = origair::orig_455870_add_unit(*this, gd, side, static_cast<uint8_t>(unit_type), tx, ty, tx, ty);
        return (ai >= 0) ? &mission.units[static_cast<size_t>(ai)] : nullptr;
    }
    const bool is_inf = (ut.is_infantry != 0);

    const TileCoord spot = find_free_tile_near(tx, ty, is_inf, gd, side);

    // the unit itself is made by ModelAddUnit 0x455870 at the square found above (its fields, the tile
    // bits, blockFrom / blockTo, the object index); the shroud is 0x44cff0's
    const int ai = origair::orig_455870_add_unit(*this, gd, side, static_cast<uint8_t>(unit_type), spot.x, spot.y,
                                                 spot.x, spot.y);
    return (ai >= 0) ? &mission.units[static_cast<size_t>(ai)] : nullptr;
}

UnitEntity* GameWorld::spawn_unit_from_building(uint8_t side, int unit_type, const BuildingEntity& bldg, const GameData& gd) {
    // [tool / test helper, not an original entry point] a unit made at this building's exit the way
    // DoIconBuild does it: the exit / rally squares of 0x442c20.c:69-79 and ModelAddUnit 0x455870(side,
    // type, x, y, tx, ty, 0, 0). No free-exit check (callers decide), no search, no pushing.
    if (unit_type < 0 || unit_type >= static_cast<int>(gd.units.size())) return nullptr;
    int bi = -1;
    for (size_t i = 0; i < mission.buildings.size(); ++i) {
        if (&mission.buildings[i] == &bldg || mission.buildings[i].id == bldg.id) { bi = static_cast<int>(i); break; }
    }
    if (bi < 0) return nullptr;
    const origprod::BuildPos p = origprod::exit_of_building(*this, gd, bi);
    if (p.bldg < 0) return nullptr;
    const int ai = origair::orig_455870_add_unit(*this, gd, side, static_cast<uint8_t>(unit_type), p.x, p.y, p.tx, p.ty, 0, 0);
    return (ai >= 0) ? &mission.units[static_cast<size_t>(ai)] : nullptr;
}

void GameWorld::step(const GameData& gd, AudioEngine* audio) {
    // Modern Skirmish AI runs before ++tick (identical ordering to arena.cpp:648-652).
    if (builtin_ai) {
        builtin_ai->step(*this, gd);
    }

    // Per-tick phase order follows the original main loop (disasm 0x449a5e..0x449b28) and
    // ModelTick 0x44aca0; see re/map_v2/PORTING_ROADMAP.md for the table.
    // 1. 0x449a5e: tick++ ; 0x449a66: mission timer DAT_006b8270-- unless -1
    ++tick;
    if (mission.mission_timer != -1) {
        --mission.mission_timer;
    }
    if (attack_flash_ticks > 0) --attack_flash_ticks;
    if (primary_flash_ticks > 0) --primary_flash_ticks;
    // Step EX_PUFF move-click sand puffs on ModelTick (gGameTicks)
    int max_f = 8;
    if (gd.ex_puff_type >= 0 && gd.ex_puff_type < static_cast<int>(gd.explosions.size())) {
        const uint8_t art = gd.explosions[gd.ex_puff_type].art_group;
        if (art < 64) max_f = std::max(1, gd.explosion_art_frames[art]);
    }
    for (auto& mp : move_puffs) {
        if (mp.frame < max_f) {
            ++mp.sub_tick;
            if (mp.sub_tick >= 2) {
                mp.sub_tick = 0;
                ++mp.frame;
            }
        }
    }
    // (a sold building plays anim1 backwards as itself: UpdateBuilding 0x49b7f0.c:42-52, orig_building.cpp)
    // [bridge] buildings made outside PlaceBuilding 0x4563ef (.MAP, tests, tools) get its original fields
    origbldg::orig_init_untracked(*this, gd);

    // 2. 0x449a7a: AI for every side (DoAI 0x41b610)
    step_enemy_ai(gd, audio);
    // 3. 0x449a8d -> 0x8e6290: win/lose caches 0x455290 first (0x8e62ad), then conditions & events
    //    (campaign) or the skirmish / multiplayer win-lose branch (orig_events.cpp)
    if (outcome != MissionOutcome::Playing) ++outcome_ticks;
    step_mission_events(gd, audio);
    // 4. 0x8d7720 -> 0x455480 UncloakRemainingStealthUnit
    step_uncloak_remaining_stealth(gd);
    // 5. 0x449ac9 -> 0x44ea70 timed map objects (crates / spice blooms)
    step_crates_and_blooms(gd, audio);
    // 6. 0x449ace -> 0x4466e0: every special type in a side's unit list is picked (0x455510)
    origprod::orig_4466e0_special_picks(*this, gd, audio);
    // 7. 0x449ad3 -> 0x446690 screen shake: DAT_005178d8-- ; while still > 0, offset = (sim_rand() % 5) - 2.
    //    It draws from the simulation RNG, so it must stay here in the tick order.
    if (screen_shake_ticks > 0) {
        --screen_shake_ticks;
        if (screen_shake_ticks > 0) {
            screen_shake_y = static_cast<int>(sim_rand() % 5u) - 2;
        } else {
            screen_shake_y = 0;
        }
    }

    // 8. 0x449ad8 ModelTick 0x44aca0
    //    8a. 0x45d230: execute due orders (ProcessOrder 0x457810) in deterministic (side, order_seq) order
    while (!pending_orders.empty() && pending_orders.front().exec_tick <= tick) {
        const SimOrder ord = pending_orders.front();
        pending_orders.erase(pending_orders.begin());
        apply_order(ord, gd, audio);
    }
    //    8b. 0x458e90 dispatcher, one side at a time (0x458e90.c:46-140): that side's units (air units
    //        included), then its buildings, then its bullets, then its explosions, before the next side.
    //        Aircraft and sandworms are units of their side's list (F-D1): step_units updates them in list order.
    for (int s = 0; s < 8; ++s) {
        step_units(gd, audio, s);
        step_buildings(gd, audio, s);
        // (repair of units on a pad is UpdateUnit state 0x19, orig_states.cpp; our step_repair_pads is gone)
        step_projectiles(gd, audio, s);
        step_explosions(gd, audio, s);
    }
    //    8c. 0x44a9f0 DoRepairs: the buildings of side (tick & 7) being repaired (0x44aca0: after the
    //        dispatcher, before the power pass 0x44aae0)
    origbldg::orig_44a9f0_do_repairs(*this, gd);

    // Advance & expire disturbed-sand & ground-impact debris particles every tick (FUN_0045d4f0)
    for (auto& wp : worm_particles) {
        if (wp.ticks_left > 0) {
            wp.x_fp += wp.vx_fp;
            wp.y_fp += wp.vy_fp;
            if (wp.ballistic) {
                wp.vz_fp += 0x2000;
                wp.z_fp -= wp.vz_fp;
                if (wp.z_fp <= 0) {
                    wp.z_fp = 0;
                    wp.ticks_left = 0;
                    continue;
                }
            }
            --wp.ticks_left;
        }
    }
    if ((tick & 31u) == 0u && !worm_particles.empty()) {
        worm_particles.erase(
            std::remove_if(worm_particles.begin(), worm_particles.end(),
                           [](const WormTrailParticle& p) { return p.ticks_left == 0; }),
            worm_particles.end());
    }

    // 0x44aae0.c:22-26: power is recalculated for ALL 8 sides every tick (do { 0x46ca00 } while (s < 8)).
    // Only the POWERDOWN/POWERUP/RADAR prompts below are for the local side (DAT_00798544).
    // Recalculating only player_side() desynced MP whenever another side's wind trap took damage.
    for (uint8_t s = 0; s < 8; ++s) recalc_power(s, gd);
    {
        const uint8_t vps = player_side();
        bool viewer_has_bldg = false;
        for (const auto& b : mission.buildings) {
            if (b.alive && b.side == vps) { viewer_has_bldg = true; break; }
        }
        const int cur_pwr = viewer_has_bldg ? power_percent(vps) : 100;
        const bool cur_outpost = has_outpost(vps, gd);
        if (prev_viewer_power_pct < 0) {
            prev_viewer_power_pct = cur_pwr;
            viewer_radar_latched = cur_outpost && (cur_pwr >= 100);
        } else {
            if (prev_viewer_power_pct >= 100 && cur_pwr < 100) {
                viewer_radar_latched = false;
                if (audio) {
                    const std::string wav = gd.get_sample_wav(gd.get_sample_id("S_POWERDOWN"));
                    audio->play_sample(wav, false);   // 0x44aae0.c:30 S_POWERDOWN (0, 0, 0)
                }
            } else if (prev_viewer_power_pct < 100 && cur_pwr >= 100) {
                if (cur_outpost) {
                    viewer_radar_latched = true;
                    if (audio) {
                        const std::string wav = gd.get_sample_wav(gd.get_sample_id("S_RADARONLINE"));
                        audio->play_sample(wav, false);   // 0x44aba0.c:24 S_RADARONLINE
                    }
                } else {
                    viewer_radar_latched = false;
                    if (audio) {
                        const std::string wav = gd.get_sample_wav(gd.get_sample_id("S_POWERUP"));
                        audio->play_sample(wav, false);   // 0x44ab6f.c:20 S_POWERUP
                    }
                }
            } else if (cur_pwr >= 100) {
                if (cur_outpost && !viewer_radar_latched) {
                    viewer_radar_latched = true;
                    if (audio) {
                        const std::string wav = gd.get_sample_wav(gd.get_sample_id("S_RADARONLINE"));
                        audio->play_sample(wav, false);   // 0x44aba0.c:24 S_RADARONLINE
                    }
                } else if (!cur_outpost) {
                    viewer_radar_latched = false;
                }
            }
            prev_viewer_power_pct = cur_pwr;
        }
    }

    //    8e. 0x44abe0 (tail of ModelTick): cash drip 0x46c7d0 + storage cap, all sides
    step_economy_and_production(gd, audio, 1u);
    // 10. 0x8d7720.c:69 0x44cff0: the units' sight, an eighth of them each tick
    orig_44cff0_reveal_units(gd);
    // 11. 0x449af0 DoIconBuild 0x4467e0: production progress, superweapon / airstrike charge
    step_economy_and_production(gd, audio, 2u);
    // 12. 0x449af5-0x449b23: side (tick & 7) carryall queue + starport
    step_economy_and_production(gd, audio, 4u);
    // 13. 0x449b28 -> 0x44c520: every side without buildings and units in the 0x455290 caches (DAT_006b87c0 /
    // DAT_006b8268) gets its elimination rank (0x44c4f0). Roadmap 9c.
    for (uint8_t s = 0; s < 8; ++s) {
        if (evs.has_bldg[s] == 0 && evs.has_unit[s] == 0) orig_44c4f0_rank(s);
    }

    if ((tick & 31) == 0) {
        compact_dead_entities(gd);
    }
    // MapTile::oflags: our occupancy fields are updated incrementally inside the unit/building updates;
    // replay the original tile writers for this tick's changes (rebuild_occupancy() also does this).
    origmap::orig_sync_objects(*this, gd);
}

void GameWorld::compact_dead_entities(const GameData& gd) {
    // units killed by KillUnit stay in their side list during state 0x11 (origcombat::is_dying)
    mission.units.erase(
        std::remove_if(mission.units.begin(), mission.units.end(),
                       [](const UnitEntity& u) { return !u.alive && !origcombat::is_dying(u); }),
        mission.units.end());
    mission.buildings.erase(
        std::remove_if(mission.buildings.begin(), mission.buildings.end(), [](const BuildingEntity& b) { return !b.alive; }),
        mission.buildings.end());
    projectiles.erase(
        std::remove_if(projectiles.begin(), projectiles.end(), [](const Projectile& p) { return !p.alive; }),
        projectiles.end());
    corpses.erase(
        std::remove_if(corpses.begin(), corpses.end(), [](const InfantryCorpse& c) { return !c.alive; }),
        corpses.end());
    explosions.erase(
        std::remove_if(explosions.begin(), explosions.end(), [](const Explosion& e) { return !e.alive; }),
        explosions.end());
    rebuild_occupancy(gd);
}

void GameWorld::step_uncloak_remaining_stealth(const GameData& gd) {
    // 0x8d7720:56 -> UncloakRemainingStealthUnit 0x455480 when the rule 0x986112 is on
    if (gd.vars.uncloak_remaining_stealth_unit) origcombat::orig_455480_uncloak_remaining(*this, gd);
}

void GameWorld::step_starport_for_side(uint8_t side, const GameData& gd) {
    // CSide::UpdateStarport 0x46ddc0 (called for side == tick & 7)
    const uint8_t s = side & 7u;
    auto& ec = economy[s];
    if (ec.starport_price_timer == 0) {                               // .c:12-35
        if (starport_basket_total(s) != 0) return;                    // any basket entry: nothing this time
        for (int k = 0; k < 8; ++k) {                                 // the 8 icon slots +0x262a8
            const int uid = ec.starport_icons[k];
            const bool valid = uid >= 0 && uid < 60 && uid < static_cast<int>(gd.units.size());
            // [GAP] an empty slot (-1) reads the cost of template -1 and writes price[-1] in the binary; here it
            // still draws its sim_rand (0x88a) and writes nothing
            const int32_t base = valid ? sim_unit_cost(uid, s, gd) : 0;   // 0x8dc4b0
            const uint64_t var = (static_cast<uint64_t>(static_cast<int64_t>(base) * gd.vars.starport_cost_variation_pct) &
                                  0xffffffffu) / 100u;
            const uint32_t r = sim_rand();
            if (!valid) continue;
            if (var == 0) { ec.starport_prices[uid] = base; continue; }   // [GAP] the binary divides by zero
            ec.starport_prices[uid] = (static_cast<int32_t>(static_cast<uint64_t>(r) % var) - static_cast<int32_t>(var)) + base;
        }
        ec.starport_price_timer = static_cast<int>(static_cast<uint32_t>(gd.vars.starport_update_delay) >> 3);
    } else {
        --ec.starport_price_timer;
    }
    if (ec.starport_stock_timer != 0) {                               // .c:36-39
        --ec.starport_stock_timer;
        return;
    }
    for (int k = 0; k < 8; ++k) {                                     // .c:40-53
        const int uid = ec.starport_icons[k];
        if (uid < 0 || uid >= 60 || uid >= static_cast<int>(gd.units.size())) continue;   // [GAP] stock[-1] in the binary
        if (static_cast<uint32_t>(ec.starport_stock[uid]) < 5u) {   // unsigned: a negative stock never refills
            const uint32_t r = sim_rand();                            // 0x8a3
            // disasm 0x46deb6-0x46debb: and eax, 0x64; cmp eax, ecx; ja -> unsigned against DAT_006b882c
            if ((r & 100u) <= static_cast<uint32_t>(gd.vars.starport_stock_increase_prob)) ++ec.starport_stock[uid];
        }
    }
    ec.starport_stock_timer = static_cast<int>(static_cast<uint32_t>(gd.vars.starport_stock_increase_delay) >> 3);
}

void GameWorld::step_economy_and_production(const GameData& gd, AudioEngine* audio, unsigned phases) {
    const uint8_t ps = player_side();
    for (int s = 0; s < 8 && (phases & 1u); ++s) {
        auto& ec = economy[s];
        // UpdateCashDrip 0x46c7d0: no clamping anywhere (.c:22-29 only assert that cash + drip and
        // spice + drip are not negative).
        if (ec.cash_drip < 0 && ec.spice_drip > 0) {
            const int32_t m = std::min(-ec.cash_drip, ec.spice_drip);
            ec.cash_drip += m;
            ec.spice_drip -= m;
            ec.cash -= m;
            ec.spice += m;
        } else if (ec.cash_drip > 0 && ec.spice_drip < 0) {
            const int32_t m = std::min(ec.cash_drip, -ec.spice_drip);
            ec.cash_drip -= m;
            ec.spice_drip += m;
            ec.cash += m;
            ec.spice -= m;
        }

        const int32_t step = std::max<int32_t>(10, (std::abs(ec.cash_drip) + std::abs(ec.spice_drip)) >> 4);
        bool ticked = false;
        if (ec.cash_drip != 0) {
            ticked = true;
            if (ec.cash_drip > step) {
                ec.cash += step;
                ec.cash_drip -= step;
            } else if (ec.cash_drip < -step) {
                ec.cash -= step;
                ec.cash_drip += step;
            } else {
                ec.cash += ec.cash_drip;
                ec.cash_drip = 0;
            }
        }
        if (ec.spice_drip != 0) {
            ticked = true;
            if (ec.spice_drip > step) {
                ec.spice += step;
                ec.spice_drip -= step;
            } else if (ec.spice_drip < -step) {
                ec.spice -= step;
                ec.spice_drip += step;
            } else {
                ec.spice += ec.spice_drip;
                ec.spice_drip = 0;
            }
        }
        if (ticked && s == ps && audio) {
            // 0x46c7d0.c:62/81 (disasm 0x46c914 / 0x46c99d: ebx = 0): 0x46f820(S_MONEYTICK, 0, 15, 0) - the
            // 15-tick cooldown and the ch0 / ring checks live in the audio layer
            const std::string mw = gd.get_sample_wav(gd.get_sample_id("S_MONEYTICK"));
            if (!mw.empty()) audio->play_sample(mw, false, 15, 0);
        }
        update_spice_storage(static_cast<uint8_t>(s), gd);
    }

    // Main loop 0x449af5-0x449b23, after DoIconBuild: side = (tick & 7):
    //   0x46d180 carryall queue -> 0x46ddc0 starport market -> 0x46def0 deliveries.
    // 0x8d7720.c:59-64: only while that side's +0x24250 (set by 0x46b990, cleared by 0x46e6b0) is set
    if ((phases & 4u) && side_present[tick & 7u] != 0) {
        step_carryall_queue(static_cast<uint8_t>(tick & 7u), gd);
        step_starport_for_side(static_cast<uint8_t>(tick & 7u), gd);
        origair::orig_46def0_deliveries(*this, gd, audio, static_cast<uint8_t>(tick & 7u));
    }

    // 11. DoIconBuild 0x4467e0 (main loop 0x449af0): orig_production.cpp
    if (phases & 2u) origprod::orig_4467e0_do_icon_build(*this, gd, audio);
}


bool GameWorld::is_unit_waiting_for_carryall(int unit_id) const {
    // [bridge] presentation / AI helper: the unit waits for a carryall (state 0x12) or is carried (0x13)
    const UnitEntity* u = find_unit(unit_id);
    return u && (u->st == OrigState::WaitCarryall || u->st == OrigState::Carried);
}

void GameWorld::step_carryall_queue(uint8_t side, const GameData& gd) {
    // main loop 0x449af5..: side (tick & 7) -> CSide::UpdateCarryallQueue 0x46d180
    origair::orig_46d180_update_queue(*this, gd, side);
}

void GameWorld::note_hostile_attack(uint8_t attacker_side, uint8_t victim_side, const GameData& gd) {
    // 0x49f870(attacker, victim): both diplomacy bytes = 1, then 0x8daaa0 -> 0x49f8a0 the "NeutralBecomeHostile%d"
    // message when the attacker is the local side and rules.ini asks for it (DAT_00986110); the callers test == 2
    const uint8_t a = attacker_side & 7u;
    const uint8_t v = victim_side & 7u;
    if (a == v) return;
    if (mission.diplomacy[v][a] == 2u) {                              // the callers' test (0x8fc8c0.c:160-162, ...)
        mission.diplomacy[v][a] = 1u;
        mission.diplomacy[a][v] = 1u;
        if (gd.vars.show_neutral_become_hostile_msg && a == player_side()) {   // 0x8daaa0: DAT_00986110
            const uint8_t h = mission.side_house[v] & 7u;             // 0x49f8a0: "NeutralBecomeHostile%d"
            const std::string msg = gd.get_text("NeutralBecomeHostile" + std::to_string(h));
            if (!msg.empty()) add_hud_message(msg, 400);
        }
    }
}

int GameWorld::choose_best_weapon_int(const UnitEntity& u, int dist_px, uint8_t target_armour,
                                      bool target_is_air, const GameData& gd) const {
    // NewBestBullet 0x49e9d0: an air target (+0x08 & 0x40) takes the primary unless only the secondary can hit air;
    // otherwise the longer-range weapon past the shorter range, else the higher warhead[armour] * damage (ties: secondary)
    if (u.type >= gd.units.size()) return -1;
    const auto& ut = gd.units[u.type];
    const int w1 = ut.primary_weapon;
    const int w2 = ut.secondary_weapon;
    const bool ok1 = (w1 >= 0 && w1 < static_cast<int>(gd.weapons.size()));
    const bool ok2 = (w2 >= 0 && w2 < static_cast<int>(gd.weapons.size()));
    if (!ok1 && !ok2) return -1;

    if (target_is_air) {
        if (ok1 && gd.weapons[w1].can_target_air != 0) return w1;
        if (ok2 && gd.weapons[w2].can_target_air != 0) return w2;
        return w1;   // 0x49e9d0.c:34-40: "Trying to shoot air unit with no..." is only logged; the primary fires
    }
    if (!ok1) return w2;
    if (!ok2) return w1;

    const auto& wt1 = gd.weapons[w1];
    const auto& wt2 = gd.weapons[w2];
    const int64_t r1 = std::max(0, wt1.range_px);
    const int64_t r2 = std::max(0, wt2.range_px);
    const int64_t d2 = static_cast<int64_t>(dist_px) * static_cast<int64_t>(dist_px);
    const uint8_t arm = std::min<uint8_t>(target_armour, 11u);
    const int64_t m1 = (wt1.warhead_type < gd.num_warheads) ? gd.warheads[wt1.warhead_type].dmg_mult[arm] : 100;
    const int64_t m2 = (wt2.warhead_type < gd.num_warheads) ? gd.warheads[wt2.warhead_type].dmg_mult[arm] : 100;
    const int64_t s1 = m1 * static_cast<int64_t>(wt1.damage);
    const int64_t s2 = m2 * static_cast<int64_t>(wt2.damage);

    if (r1 < r2) {
        if (d2 > r1 * r1) return w2;
        return (s2 < s1) ? w1 : w2;
    }
    if (d2 <= r2 * r2) {
        return (s2 < s1) ? w1 : w2;
    }
    return w1;
}

int GameWorld::choose_best_weapon(const UnitEntity& u, int dist_px, uint8_t target_armour,
                                  bool target_is_air, const GameData& gd) const {
    return choose_best_weapon_int(u, dist_px, target_armour, target_is_air, gd);
}

void GameWorld::release_unit_tile_claims(UnitEntity& u, const GameData& gd) {
    (void)gd;
    u.move_from_tx = -1;
    u.move_from_ty = -1;
    u.move_to_tx = -1;
    u.move_to_ty = -1;
    u.move_from_released = true;
    u.move_steps = 0;
    u.move_half_steps = 0;
    u.move_speed_fp = 0;
    // original movement core: no step in progress, nothing reserved (the next orig_sync_objects releases the
    // marks; orig_bridge_prepare re-seats blockFrom on the unit's square)
    u.uflags &= ~0x10000020u;
    u.bt_x = u.bf_x;
    u.bt_y = u.bf_y;
}


void GameWorld::kill_unit(UnitEntity& u, uint8_t killer_side, int warhead_type, bool crushed,
                          const GameData& gd, AudioEngine* audio) {
    // KillUnit 0x49cde0 (+ crush 0x49f8f0). The unit enters state 0x11 and stays in its side list
    // (alive == false) until the +0x2f countdown of state 0x11 ends (origcombat::orig_497b90_state11):
    // its blockFrom/blockTo marks and its object index are kept until then.
    if (!u.alive || u.type >= gd.units.size()) return;
    {
        // 0x49cde0.c:30-68: carried units get 0x400000; a carrying carryall kills its passenger; the queue
        // entries of a carryall are given back (orig_air.cpp). The passenger's KillUnit may move vectors.
        const int self_id = u.id;
        int ui = -1;
        for (size_t k = 0; k < mission.units.size(); ++k) {
            if (&mission.units[k] == &u) { ui = static_cast<int>(k); break; }
        }
        if (ui >= 0) {
            origair::orig_49cde0_air_part(*this, gd, audio, ui);
            UnitEntity* again = find_unit(self_id);
            if (!again) return;
            if (again != &u) {
                kill_unit(*again, killer_side, warhead_type, crushed, gd, audio);
                return;
            }
        }
    }
    const auto& ut = gd.units[u.type];
    const uint8_t loss_side = ((u.uflags & 0x1000u) != 0) ? (u.original_side & 7u) : (u.side & 7u);
    const bool aircraft = (u.uflags & 0x40u) != 0;

    const int tx = (u.x_fp >> 16) >> 5;
    const int ty = (u.y_fp >> 16) >> 5;
    // our older occupancy fields; the original marks stay (restored below)
    const uint8_t keep_btx = u.bt_x, keep_bty = u.bt_y;
    const uint32_t keep_marked = u.uflags & 0x10000000u;
    release_unit_tile_claims(u, gd);
    u.bt_x = keep_btx;
    u.bt_y = keep_bty;
    u.uflags |= keep_marked;
    if (crushed) u.uflags |= 0x400000u;  // 0x49f8f0.c:31-37: removed flag, infantry slot unmarked at once

    u.alive = false;
    u.selected = false;

    // KillUnit itself keeps no score: the losses / kills are counted by its callers that do so in the original,
    // the weapon kill (0x8fc8c0.c:149-175, orig_49d2e0_damage_tiles) and the crush (0x49f8f0.c:16-25).
    (void)loss_side;

    // 0x49cde0.c:30-33: infantry not already in a death animation (+0x20 in 9..13; the crush path set
    // 0xd before calling, 0x49f8f0.c:30) rolls the death animation: 1 sim_rand
    // 0x494050(u, (rand & 3) + 9): the death action into +0x20 (roadmap 9c; the draw count is unchanged).
    const bool roll_anim = ut.is_infantry && (u.inf_act20 < 9 || u.inf_act20 > 0xd);
    const uint16_t death_roll = roll_anim ? sim_rand() : uint16_t(0);
    if (roll_anim) origstates::orig_494050_set_action(u, gd, static_cast<int>(death_roll & 3u) + 9);   // 0x49cde0.c:30-33
    else if (crushed && ut.is_infantry) origstates::orig_494050_set_action(u, gd, 0xd);   // 0x49f8f0.c:30 (before KillUnit)
    if (ut.is_infantry) {
        InfantryCorpse c;  // presentation: corpse sprite
        c.type = u.type;
        c.side = u.side;
        c.death_anim = crushed ? uint8_t(4) : static_cast<uint8_t>(death_roll & 3u);   // action 0xd / 9..12 - 9
        c.x_fp = u.x_fp;
        c.y_fp = u.y_fp;
        c.ticks_left = 50;
        c.grenadier_blast = false;  // the blast is made by state 0x11 (orig_497b90_state11)
        c.alive = true;
        corpses.push_back(c);
    } else if (!aircraft) {
        DyingVehicleVisual dv;  // presentation: hull under EX_WHITEN1 for the 10 ticks of state 0x11
        dv.entity_id = u.id;
        dv.side = u.side;
        dv.type = u.type;
        dv.facing = u.facing;
        dv.turret_facing = u.turret_facing;
        dv.tile_x = tx;
        dv.tile_y = ty;
        dv.x_fp = u.x_fp;
        dv.y_fp = u.y_fp;
        dv.ticks_left = 10;
        dying_vehicles.push_back(dv);
    }
    // 0x49cde0.c:56-70: template death explosion (+0x2f) unless already in state 0x11: the white flash
    // (0x6d6112) then the death explosion
    if (ut.death_explosion >= 0 && u.st != OrigState::Dying) {
        // .c:69-89: an aircraft's explosions get flags 0x1000 (and its altitude for the second one)
        // .c:58-68: both get the step the unit would make this tick (speed +0x00, facing +0x54), kept only by
        // the aircraft ones (0x1000)
        const uint32_t ef = aircraft ? 0x1000u : 0u;
        const int32_t mag = static_cast<int32_t>((static_cast<uint32_t>(u.move_speed_fp) & 0x7ffffffu) >> 11);
        const int32_t evx = trig_sin_lut(u.facing, mag), evy = -trig_cos_lut(u.facing, mag);
        spawn_explosion(gd.special_indices.exp_whiten1, u.side, u.x_fp, u.y_fp, gd, nullptr, 0, ef, 0, evx, evy);
        spawn_explosion(ut.death_explosion, u.side, u.x_fp, u.y_fp, gd, audio, 0, ef, static_cast<int16_t>(u.z_fp >> 16), evx, evy);
    }
    // 0x49cde0.c:71-78: infantry not entering a building (state 0x17): S_MANDYING%d, 1 sim_rand
    if (ut.is_infantry && u.st != OrigState::EnterBuilding) {
        const uint32_t r = sim_rand();                                // 0x1bfb
        if (audio) {
            const int wx = u.x_fp >> 16;
            const int wy = u.y_fp >> 16;
            const std::string kw = gd.sample_wav_by_key("S_MANDYING" + std::to_string(r % 9u + 1u));
            if (!kw.empty()) play_sfx_at(audio, kw, wx, wy);
        }
    }
    // .c:79-80: hp = 0, SetState(0x11); +0x2f still holds its creation value (0x45593e.c:57-62)
    u.hp = 0;
    if (!set_unit_state(u, OrigState::Dying, gd)) u.st = OrigState::Dying;
    if (u.corpse2f == 0xff) u.corpse2f = ut.is_infantry ? 0x32 : 10;   // [bridge] a unit not made by 0x455870 (tests, tools)
    u.order = UnitOrder::Idle;
    u.bridge_order = UnitOrder::Idle;
    // .c:81-85: behaviour 11 (Sardaukar) or 4 (Saboteur) and a death weapon (0x6d60f0): DamageTiles at
    // the unit (disasm 0x49d12c-0x49d152 -> 0x8fc740 -> 0x49d2e0, no explosion), whoever the killer was
    if ((ut.behavior == 11 || ut.behavior == 4) && gd.special_indices.wart_sarddeath != 0xFFu) {
        apply_weapon_impact(u.side, gd.special_indices.wart_sarddeath, u.x_fp, u.y_fp, 0, false, gd, audio, false, 0, 0,
                            false);
    }
}

void GameWorld::kill_building(BuildingEntity& b, uint8_t killer_side, const GameData& gd, AudioEngine* audio,
                              bool suppress_survivors) {
    // KillBuilding 0x49ca10(side, index, noSurvivors) (orig_building.cpp): explosions and debris now, then
    // 30 ticks in state 0x11; survivors, the barrel blast, the primary reselection, the map clear and the
    // prerequisite pass happen in UpdateBuilding / the dispatcher (0x49b7f0.c:173-195, 0x458e90.c:110-111).
    if (!b.alive || b.type >= gd.buildings.size() || b.bst == 0x11) return;
    const int bi = static_cast<int>(&b - mission.buildings.data());
    if (bi < 0 || bi >= static_cast<int>(mission.buildings.size())) return;
    // 0x49ca10 itself keeps no statistics and says nothing: the callers that do (DamageTiles 0x8d4a80.c:115-140,
    // the saboteur 0x497b90.c:1386-1410) count with count_building_kill() and announce BUILDINGLOST themselves.
    (void)killer_side;
    origbldg::orig_49ca10_kill_building(*this, gd, audio, bi, suppress_survivors);
}

void GameWorld::count_building_kill(uint8_t victim_side, uint8_t killer_side, int bldg_type, bool credit_killer) {
    // +0x24a0c of the victim; +0x25418[type * 8 + victim] and +0x24c94 of the killer
    // (0x8d4a80.c:128-140 only when the weapon is not the spice blast DAT_006d610a; 0x497b90.c:1355-1365 /
    // 1390-1398 always)
    ++side_buildings_lost[victim_side & 7u];
    if (!credit_killer || killer_side > 7u) return;
    if (bldg_type >= 0 && bldg_type < 100) {
        ++type_stats.bldgs_killed[killer_side & 7u][static_cast<size_t>(bldg_type) * 8u + (victim_side & 7u)];
    }
    ++side_enemy_bldgs_killed[killer_side & 7u];
}

void GameWorld::step_units(const GameData& gd, AudioEngine* audio, int only_side) {
    // MapTile::oflags must reflect spawns/deaths of earlier passes before this side's units read it
    // (the original writes the tile bits at the moment of the event).
    for (auto& su : mission.units) {
        // (aircraft keep their own blockFrom, which can lie off the map: 0x494fd0.c:166-169)
        if (su.alive && !su.airlifted && !origair::is_air(su)) origmove::orig_reseat_at_rest(*this, su);
    }
    origmap::orig_sync_objects(*this, gd);
    if (only_side >= 0) {
        origmove::orig_update_object_indices(*this, only_side);
    } else {
        for (int s = 0; s < 8; ++s) origmove::orig_update_object_indices(*this, s);
    }
    // After a MoveUnit call: infantry walk frames (presentation).
    auto after_core_move = [&](size_t idx, int32_t ox_fp, int32_t oy_fp) {
        if (idx >= mission.units.size()) return;
        auto& mu = mission.units[idx];
        if (!mu.alive || mu.type >= gd.units.size()) return;
        const auto& mt = gd.units[mu.type];
        const bool moved = (mu.x_fp != ox_fp || mu.y_fp != oy_fp);
        if ((mt.default_unit_flags & 0x8000u) != 0) mu.turret_facing = mu.facing;
        if (mt.is_infantry) {
            mu.anim_frame = moved ? static_cast<uint8_t>(1 + ((tick + static_cast<uint32_t>(mu.id)) / 4) % 6) : uint8_t(0);
        }
    };
    // After original state code ran (orig_states.cpp / the core walk): our order follows the state. A unit that
    // left one of the ported states for 2..7 gets the combat-state order (sync_order_from_combat_state).
    auto after_state_code = [&](size_t idx) {
        if (idx >= mission.units.size()) return;
        auto& v = mission.units[idx];
        if (!v.alive || v.type >= gd.units.size()) return;
        if (origstates::is_ported_state(v.st)) {
            origstates::sync_order(*this, gd, v);
        } else if ((origstates::is_ported_order(v.order) || v.order == UnitOrder::CaptureBuilding) &&
                   v.st >= OrigState::Idle && v.st <= OrigState::Move) {
            sync_order_from_combat_state(v, gd);
        }
    };
    // Original dispatcher 0x458e90 walks the side list through +0x7c: objects appended during the pass
    // (0x46d2e0 owner changes, survivors) are reached in the same pass.
    // UpdateUnit 0x497b90 for one unit as the dispatcher reaches it (the body of the 0x458e90 loop).
    auto update_one = [&](size_t i) {
        if (origcombat::is_dying(mission.units[i])) {
            // KillUnit'ed units stay in their side list in state 0x11 until the +0x2f countdown ends
            if (only_side >= 0 && (mission.units[i].side & 7) != only_side) return;
            origcombat::orig_497b90_state11(*this, gd, audio, static_cast<int>(i));
            return;
        }
        if (!mission.units[i].alive || mission.units[i].type >= gd.units.size()) return;
        if (only_side >= 0 && (mission.units[i].side & 7) != only_side) return;  // dispatcher 0x458e90 runs one side at a time
        {
            // Aircraft (+0x08 & 0x40), sandworms (behaviour 5) and carried units (+0x08 & 0x100, state 0x13) run
            // only the original UpdateUnit code (orig_air.cpp, roadmap 6c): header, state, then the tail.
            auto& au = mission.units[i];
            const auto& aut = gd.units[au.type];
            const bool carried = au.airlifted || ((au.uflags & 0x100u) != 0 && !origair::is_air(au));
            if (origair::is_air(au) || aut.behavior == 5 || carried) {
                // .c:72-79: infantry whose blockFrom square carries a vehicle (bit 8) -> +0x08 |= 0x1000000 and the
                // 0x49fa50 crush test, else the flag is cleared
                if (aut.is_infantry && mission.in_bounds(au.bf_x, au.bf_y) && (mission.at(au.bf_x, au.bf_y).oflags & 8u) != 0) {
                    au.uflags |= 0x1000000u;
                    origcombat::orig_49fa50_crush_test(*this, gd, audio, static_cast<int>(i));
                } else {
                    au.uflags &= 0xfeffffffu;
                }
                if (aut.is_infantry) origstates::orig_4940d0_infantry_anim(*this, au, gd);   // .c:73-82
                if ((au.uflags & 0x800000u) != 0 && (tick & 3u) == 0u && au.hp * 2 < static_cast<int32_t>(aut.max_hp)) {
                    ++au.hp;                                          // .c:83-87 (+0x08 & 0x800000)
                }
                if (au.fire_anim_ticks > 0) --au.fire_anim_ticks;    // presentation
                origcombat::orig_497b90_header(*this, gd, audio, static_cast<int>(i));
                if (!mission.units[i].alive) {
                    if (origcombat::is_dying(mission.units[i])) origcombat::orig_497b90_state11(*this, gd, audio, static_cast<int>(i));
                    return;
                }
                const uint8_t st0 = mission.units[i].st;
                if (st0 >= OrigState::Idle && st0 <= OrigState::AttackTile) {
                    origcombat::orig_dispatch_combat_state(*this, gd, audio, static_cast<int>(i));
                } else if (!origair::orig_dispatch_air_state(*this, gd, audio, static_cast<int>(i))) {
                    if (origstates::is_ported_state(st0)) origstates::orig_dispatch_state(*this, gd, audio, static_cast<int>(i));
                }
                if (i < mission.units.size() && mission.units[i].alive) origair::orig_497b90_tail(*this, gd, static_cast<int>(i));
                return;
            }
        }
        {
            // [bridge] entering Guard: +0x50/+0x51 guard post (ProcessOrder 0x457810.c:231-240); entering
            // AttackGround: +0x48/+0x49 is the attacked square (0x496ff0 reads it).
            auto& pu = mission.units[i];
            if (pu.order != pu.bridge_order) {
                if (pu.order == UnitOrder::Guard) {
                    pu.saved_goal_tx = static_cast<int16_t>(std::clamp((pu.guard_x_fp >> 16) / 32, 0, std::max(0, mission.width - 1)));
                    pu.saved_goal_ty = static_cast<int16_t>(std::clamp((pu.guard_y_fp >> 16) / 32, 0, std::max(0, mission.height - 1)));
                }
            }
        }
        // order layer -> original state / goal (orig_move.cpp bridge)
        const UnitOrder order_before_prepare = mission.units[i].bridge_order;
        origmove::orig_bridge_prepare(*this, gd, static_cast<int>(i));
        if (mission.units[i].order == UnitOrder::AttackGround && order_before_prepare != UnitOrder::AttackGround) {
            auto& gu = mission.units[i];
            gu.dest_x = static_cast<uint8_t>(std::clamp((gu.target_ground_x_fp >> 16) / 32, 0, std::max(0, mission.width - 1)));
            gu.dest_y = static_cast<uint8_t>(std::clamp((gu.target_ground_y_fp >> 16) / 32, 0, std::max(0, mission.height - 1)));
            gu.path.clear();
            gu.path_index = 0;
            gu.bridge_goal_x = gu.bridge_goal_y = -1;
        }
        const auto& ut = gd.units[mission.units[i].type];
        {
            auto& u = mission.units[i];
            // UpdateUnit 0x497b90.c:72-79 (roadmap 9c): infantry whose blockFrom square carries a vehicle (bit 8)
            // -> +0x08 |= 0x1000000 (drawn under the vehicle by 0x42af00) and the 0x49fa50 crush test, else cleared
            if (ut.is_infantry && mission.in_bounds(u.bf_x, u.bf_y) && (mission.at(u.bf_x, u.bf_y).oflags & 8u) != 0) {
                u.uflags |= 0x1000000u;
                origcombat::orig_49fa50_crush_test(*this, gd, audio, static_cast<int>(i));
            } else {
                u.uflags &= 0xfeffffffu;
            }
            // UpdateUnit 0x497b90.c:80-82: 0x4940d0 infantry animation (sim: sim_rand, prone flag +0x24)
            if (ut.is_infantry) origstates::orig_4940d0_infantry_anim(*this, u, gd);
            // .c:83-87: Harvester, MCV, Devastator (template flags & 0x800000) +1 hp every 4 ticks below 50%
            // (+0x08 & 0x800000 of the unit; set from the template at creation, 0x45593e.c:42; template +0x04)
            if ((u.uflags & 0x800000u) != 0 && (tick & 3u) == 0u && u.hp * 2 < static_cast<int32_t>(ut.max_hp)) {
                ++u.hp;
            }
            if (u.fire_anim_ticks > 0) --u.fire_anim_ticks;  // presentation (firing frame / recoil)
        }

        // UpdateUnit 0x497b90 common part (.c:83-267): saboteur energy, reload +0x1c, UpdateCloak
        // 0x49f610, attacker/target validity (Gruntmods 0x8fc8a0), smoke, +0x2c/+0x2a/+0x2b counters
        // on the (index & 7) == (tick & 7) phase, hit flag and Deviator countdown (orig_combat.cpp).
        origcombat::orig_497b90_header(*this, gd, audio, static_cast<int>(i));
        if (!mission.units[i].alive) {
            // .c:222-231: the Deviator countdown gave the unit back (0x46d2e0): this object is in state 0x11
            if (origcombat::is_dying(mission.units[i])) origcombat::orig_497b90_state11(*this, gd, audio, static_cast<int>(i));
            return;
        }
        auto& u = mission.units[i];

        // States 8 / 9, and state 7 entered from MoveAside, run only the original code; our order
        // layer for this unit waits until SetState(prevState) restores its state (0x497b90.c:592-637).
        if (origmove::orig_bridge_is_core_walk(u)) {
            const int32_t ox_fp = u.x_fp, oy_fp = u.y_fp;
            origmove::orig_bridge_run_core_walk(*this, gd, audio, static_cast<int>(i));
            after_state_code(i);
            after_core_move(i, ox_fp, oy_fp);
            return;
        }

        // Harvest 0xb..0x10, carryall wait 0x12, enter building 0x17, repair pad 0x18..0x1a, MCV 0x1e,
        // Devastator 0x1f, Thumper 0x20, 0x21 (orig_states.cpp, roadmap 6b). Our order follows the state.
        if (origstates::is_ported_state(u.st)) {
            const int32_t ox_fp = u.x_fp, oy_fp = u.y_fp;
            origstates::orig_dispatch_state(*this, gd, audio, static_cast<int>(i));
            after_state_code(i);
            after_core_move(i, ox_fp, oy_fp);
            return;
        }

        // Combat states 2 Idle / 3 Guard / 4 AttackUnit / 5 AttackBuilding / 6 AttackTile run the ported
        // UpdateUnit code (orig_combat.cpp), which also makes their MoveUnit calls. Our order is then
        // re-derived from the state the original code left (bridge, see sync_order_from_combat_state).
        if (combat_dispatch_eligible(u, gd)) {
            const uint8_t st_before = u.st;
            const int32_t ox_fp = u.x_fp, oy_fp = u.y_fp;
            origcombat::orig_dispatch_combat_state(*this, gd, audio, static_cast<int>(i));
            sync_order_from_combat_state(mission.units[i], gd);
            if (origstates::is_ported_state(mission.units[i].st)) {
                // state 2 of a harvester on spice -> 0xc (.c:363-370), engineer -> 0x17 (0x496d10.c:63)
                origstates::sync_order(*this, gd, mission.units[i]);
            }
            if (st_before == OrigState::Idle && mission.units[i].st == OrigState::Idle) {
                // state 2 never calls MoveUnit: [bridge] finish a step / goal our order layer left
                origmove::orig_bridge_drive(*this, gd, audio, static_cast<int>(i));
            } else {
                origmove::orig_sync_legacy_fields(mission.units[i]);
            }
            after_core_move(i, ox_fp, oy_fp);
            auto& cu = mission.units[i];
            if (cu.alive && cu.type < gd.units.size() &&
                ((gd.units[cu.type].default_unit_flags & 0x8000u) != 0 || gd.units[cu.type].has_independent_turret == 0)) {
                cu.turret_facing = cu.facing;  // presentation: hull-fixed barrel
            }
            return;
        }
        if ((ut.default_unit_flags & 0x8000u) != 0 || ut.has_independent_turret == 0) {
            u.turret_facing = u.facing;  // presentation: hull-fixed barrel
        }

        // Movement (roadmap 5c): every ground step is made by the ported MoveUnit 0x494260, driven by
        // UpdateUnit state 7 / 0xa or, for our states whose movement is not ported yet, by the bridge
        // in src/game/orig_move.cpp (orig_bridge_drive). The old A* / repath backoff / open_detour /
        // close_group_stop / find_free_tile_near snapping / try_push_friendly_blocker code is gone.
        {
            const int32_t ox_fp = u.x_fp, oy_fp = u.y_fp;
            origmove::orig_bridge_drive(*this, gd, audio, static_cast<int>(i));
            after_core_move(i, ox_fp, oy_fp);
        }
    };
    // 0x458e90 -> 0x8dc160: hook 5 before UpdateUnit (non-zero: no update, the unit stays), hook 6 after it with
    // the result (1 keep, 0 remove at the end of state 0x11); a 0 from hook 6 removes the unit, a non-zero one
    // keeps it. Roadmap 9b (hook 5) / 9c (hook 6).
    const bool h6 = origevents::hook_registered(*this, 6);
    for (size_t i = 0; i < mission.units.size(); ++i) {
        if (origevents::hook_registered(*this, 5) && (only_side < 0 || (mission.units[i].side & 7) == only_side) &&
            origevents::orig_8e71a0_hook(*this, gd, audio, 5, 3, 0, mission.units[i].side & 7,
                                         static_cast<int16_t>(mission.units[i].obj_index), 0, 0) != 0) {
            continue;
        }
        const UnitEntity& u0 = mission.units[i];
        if (!h6 || (only_side >= 0 && (u0.side & 7) != only_side) || !(u0.alive || origcombat::is_dying(u0))) {
            update_one(i);
            continue;
        }
        const uint8_t hs = u0.side & 7u;
        const int16_t hi = static_cast<int16_t>(u0.obj_index);
        if (origcombat::is_dying(u0) && u0.corpse2f == 0) {
            // UpdateUnit returns 0 here (disasm 0x499e31-0x499f01). [bridge] the hook is asked before our state 0x11
            // code removes the unit, so a veto also skips the unmarking and the Grenadier blast of this update.
            if (origevents::orig_8e71a0_hook(*this, gd, audio, 6, 3, 0, hs, hi, 0, 0) != 0) continue;
            update_one(i);
            continue;
        }
        update_one(i);
        if (i >= mission.units.size()) continue;
        UnitEntity& v = mission.units[i];
        if (!(v.alive || origcombat::is_dying(v))) continue;
        if (origevents::orig_8e71a0_hook(*this, gd, audio, 6, 3, 1, hs, hi, 0, 0) != 0) continue;   // 0x8dc160.c:9-10
        // 0x458e90.c:58-79 removal of a unit UpdateUnit kept: counters, +0x10 = 1, 0x46bdb0
        UnitEntity& r = mission.units[i];
        origair::orig_458e90_on_removed(*this, gd, r);
        r.alive = false;
        r.corpse2f = 0xff;                                            // [bridge] compact_dead_entities drops it
        r.uflags &= ~0x10000000u;
        r.bt_x = r.bf_x;
        r.bt_y = r.bf_y;
        if (r.obj_index != 0xFFFFu) {
            origmove::orig_46bdb0_free_index(*this, r.obj_pool_side, r.obj_index);
            r.obj_index = 0xFFFFu;
            r.obj_pool_side = 0xFF;
        }
        origmap::orig_sync_objects(*this, gd);
    }
}

void GameWorld::step_buildings(const GameData& gd, AudioEngine* audio, int only_side) {
    // Dispatcher 0x458e90.c:84-114 for one side: every building of the side's list (objects appended
    // during the pass are reached too) through 0x8dc200 -> UpdateBuilding 0x49b7f0 (orig_building.cpp);
    // a 0 return removes it (refund, 0x46bdb0, 0x46be50). DoRepairs 0x44a9f0 is its own ModelTick phase.
    for (size_t i = 0; i < mission.buildings.size(); ++i) {
        BuildingEntity& b = mission.buildings[i];
        if (!b.alive || b.type >= gd.buildings.size()) continue;
        if (only_side >= 0 && (b.side & 7) != only_side) continue;
        ++b.anim_tick;                                                // presentation (looping anim2 / turret art)
        // 0x8dc200 (roadmap 9b): hook 7 before UpdateBuilding (non-zero: no update, kept), hook 8 after it
        // with the result (its return value decides the removal). Without hook blocks both return their
        // first argument, i.e. plain UpdateBuilding.
        const uint8_t hs = mission.buildings[i].side & 7u;
        const int16_t hi = static_cast<int16_t>(mission.buildings[i].obj_index);
        bool keep = true;
        if (origevents::orig_8e71a0_hook(*this, gd, audio, 7, 3, 0, hs, hi, 0, 0) == 0) {     // 0x8dc200.c:6
            const bool r = origbldg::orig_49b7f0_update_building(*this, gd, audio, static_cast<int>(i));
            keep = origevents::orig_8e71a0_hook(*this, gd, audio, 8, 3, r ? 1 : 0, hs, hi, 0, 0) != 0;   // .c:9-10
        }
        if (!keep) {
            origbldg::orig_458e90_building_removed(*this, gd, audio, static_cast<int>(i));
        }
    }
}

void GameWorld::play_weapon_sfx(int weapon_id, int wx_px, int wy_px, const GameData& gd, AudioEngine* audio) {
    if (!audio || weapon_id < 0 || weapon_id >= static_cast<int>(gd.weapons.size())) return;
    const int sid = gd.weapons[weapon_id].fire_sound_id;
    const std::string wav = gd.get_sample_wav(sid);
    if (!wav.empty()) {
        play_sfx_at(audio, wav, wx_px, wy_px);                         // 0x46f540: one base volume for all
    }
}

int GameWorld::spawn_bullet(uint8_t side, int weapon_id, int32_t sx_fp, int32_t sy_fp,
                            int32_t tx_fp, int32_t ty_fp, int target_id, bool target_is_air,
                            const GameData& gd, uint16_t delay, int32_t init_z_fp, int shooter_id) {
    // ModelAddBullet 0x456a30(side, type, delay, firer, x, y, tx, ty, target index, target side): the four
    // coordinates are 16-bit pixels (a negative scatter wraps to 0xfff_), returns the object index or -1.
    if (weapon_id < 0 || weapon_id >= static_cast<int>(gd.weapons.size())) return -1;
    const auto& wt = gd.weapons[weapon_id];
    auto px16 = [](int32_t v) { return static_cast<uint16_t>((v + ((v >> 31) & 0xffff)) >> 16); };
    const uint16_t sx = px16(sx_fp), sy = px16(sy_fp), tx = px16(tx_fp), ty = px16(ty_fp);
    Projectile p;
    p.x_fp = static_cast<int32_t>(static_cast<uint32_t>(sx) << 16);  // .c:46-48 +0x24 / +0x28 = pixel << 16
    p.y_fp = static_cast<int32_t>(static_cast<uint32_t>(sy) << 16);
    p.target_x_fp = static_cast<int32_t>(static_cast<uint32_t>(tx) << 16);   // +0x1c / +0x1e words
    p.target_y_fp = static_cast<int32_t>(static_cast<uint32_t>(ty) << 16);
    // disasm 0x456b42-0x456b92: d = word - (pos >> 16), distance = __ftol(fsqrt(dx * dx + dy * dy))
    const int32_t dx_px = static_cast<int32_t>(tx) - static_cast<int32_t>(sx);
    const int32_t dy_px = static_cast<int32_t>(ty) - static_cast<int32_t>(sy);
    const int32_t dist_px = static_cast<int32_t>(isqrt64(static_cast<uint64_t>(static_cast<uint32_t>(dx_px * dx_px + dy_px * dy_px))));
    if (wt.speed_fp == 0) return -1;                                  // [GAP] the binary divides by zero
    // disasm 0x456ba5-0x456bb3: shl 16 (32-bit) then idiv. [GAP] a sum of squares past 2^31 (only with a
    // wrapped 16-bit target) is a negative fild in the binary (fsqrt NaN); ours takes it as unsigned
    int32_t steps = static_cast<int32_t>(static_cast<uint32_t>(dist_px) << 16) / wt.speed_fp;
    if ((wt.flags & 0x800u) != 0) {                                   // 0x456bc7-0x456bd8 (div)
        steps = static_cast<int32_t>((static_cast<uint32_t>(wt.range_px) << 16) / static_cast<uint32_t>(wt.speed_fp));
    }
    if (dist_px == 0 && (wt.flags & 0x100u) == 0) return -1;          // .c:77-81: no bullet
    p.id = mission.next_entity_id++;
    p.side = side;
    p.weapon_id = static_cast<uint8_t>(weapon_id);
    if (dist_px > 0) {
        // disasm 0x456c0d-0x456c20: imul speed, d (32-bit, wraps) then idiv distance
        p.vx_fp = static_cast<int32_t>(static_cast<uint32_t>(wt.speed_fp) * static_cast<uint32_t>(dx_px)) / dist_px;
        p.vy_fp = static_cast<int32_t>(static_cast<uint32_t>(wt.speed_fp) * static_cast<uint32_t>(dy_px)) / dist_px;
    }
    // 0x800 (Sonic): the counter covers the whole range; the target words keep the aimed point, where the wave
    // goes off when the counter ends (0x49be60.c:378-393)
    if ((wt.flags & 0x800u) != 0) p.sonic_wave = true;
    p.flags = wt.flags;                                               // .c:57 +0x04 = template +0x08
    p.delay_ticks = delay;                                            // +0x20
    p.total_steps = static_cast<int16_t>(std::clamp<int32_t>(steps, 0, 32767));   // [presentation] Sonic lens
    p.z_fp = init_z_fp;                                               // +0x2c = 0x60000 (.c:56)
    p.vz_fp = 0;
    if ((p.flags & 0x01u) != 0) {                                     // .c:84-87
        p.vz_fp = (steps * -0x2000) / 2;
        p.flags |= 0x02u;
    }
    if ((p.flags & 0x100u) != 0) {                                    // .c:88-97: z = the firer's +0x3c (caller)
        p.flags |= 0x02u;
        p.vz_fp = 0;
        p.z_fp = init_z_fp;
    }
    if ((p.flags & 0x20u) != 0) steps *= 2;                           // .c:98-100
    p.ticks_left = steps;                                             // +0x00
    p.target_entity_id = ((p.flags & 0x20u) != 0) ? target_id : 0;    // [bridge] +0x16 / +0x19 (homing reads only)
    p.target_is_building = false;
    p.target_is_air = target_is_air;
    // .c:101-110 (disasm 0x456cae-0x456d04): frames = 0x795340[type] (signed); frames < 2 or flag 0x80 -> +0x44 =
    // +0x45 = 0, else the 0x45dfe0 direction (0..31) / (32 / frames); +0x46 = +0x45 (our dir keeps +0x45 / +0x46)
    {
        const int32_t fr = (weapon_id < 64) ? gd.weapon_art_frames[static_cast<size_t>(weapon_id)] : 0;
        uint8_t d = 0;
        if (fr >= 2 && (p.flags & 0x80u) == 0u && 32 / fr != 0) d = static_cast<uint8_t>(dir32_from_vec(dx_px, dy_px) / (32 / fr));
        // [GAP] frames > 32 divides by zero in the binary; ours leaves 0
        p.dir = d;
        p.frame = d;
    }
    p.shooter_entity_id = shooter_id;
    projectiles.push_back(std::move(p));
    return static_cast<int>(projectiles.size()) - 1;
}

void GameWorld::shot_scatter(int mx, int my, uint32_t* tx, uint32_t* ty) {
    // 0x495b90.c:76-96 / 0x496030.c:47-64: distance = (u16) __ftol(fsqrt(d^2)) from the muzzle to the target,
    // tiles = distance >> 5; tiles != 0 -> tx += r % (tiles * 8) - tiles * 4, then ty (two sim_rand, unsigned)
    const int32_t ddx = (mx & 0xffff) - static_cast<int32_t>(*tx), ddy = (my & 0xffff) - static_cast<int32_t>(*ty);
    const uint16_t dist = static_cast<uint16_t>(isqrt64(static_cast<uint64_t>(static_cast<uint32_t>(ddx * ddx + ddy * ddy))));
    const uint32_t tiles = static_cast<uint32_t>(dist >> 5);
    if (tiles == 0) return;
    *tx = *tx + sim_rand() % (tiles * 8u) - tiles * 4u;
    *ty = *ty + sim_rand() % (tiles * 8u) - tiles * 4u;
}

void GameWorld::fire_weapon(uint8_t side, int weapon_id, int32_t sx_fp, int32_t sy_fp,
                            int32_t tx_fp, int32_t ty_fp, int target_id, bool target_is_bldg,
                            const GameData& gd, AudioEngine* audio,
                            bool target_is_air, int muzzle_exp, uint8_t barrel_dir, int barrel_len_px,
                            int shooter_id) {
    // ShootTarget 0x495b90.c:53-126 after the facing and cloak tests (orig_combat.cpp orig_495b90_shoot_target).
    // weapon_id < 0 (no weapon found, .c:84-86 only logs): muzzle explosion and scatter as usual, then
    // ModelAddBullet refuses the type (0x456a30.c:41) and the sound reads outside the table (skipped)
    const bool have_weapon = weapon_id >= 0 && weapon_id < static_cast<int>(gd.weapons.size());
    auto tz = [](int32_t v) { return (v + ((v >> 31) & 0xffff)) >> 16; };
    const int ux = tz(sx_fp), uy = tz(sy_fp);                         // .c:30-31 the unit's pixel
    if (muzzle_exp >= 0 && muzzle_exp < static_cast<int>(gd.explosions.size())) {
        // .c:53-69: the muzzle explosion (template +0xa8) at the unit's pixel, its +0x01 = the shooting facing
        // (our directional frame, used by the 0x400 kind only)
        const uint8_t art = gd.explosions[muzzle_exp].art_group;
        const int nf = (art < 64) ? gd.explosion_art_frames[art] : 0;
        const uint32_t eflags = (muzzle_exp < 64) ? gd.explosion_default_flags[muzzle_exp]
                                                  : ((art < 64) ? gd.explosion_default_flags[art] : 0u);
        const int dir_frm = ((eflags & 0x400u) != 0 && nf > 0)
                                ? ((nf == 32) ? static_cast<int>(barrel_dir & 31u) : static_cast<int>(((barrel_dir & 31u) * nf) / 32))
                                : 0;
        spawn_explosion(muzzle_exp, side, ux << 16, uy << 16, gd, nullptr, dir_frm);
    }
    // .c:70-75: barrel offset, table 0x6e9840 / 0x704a98 [dir * 512 + barrel * 32] rounded toward zero
    const int mx = ux + tz(origair::orig_6e9840(barrel_dir, static_cast<uint32_t>(barrel_len_px) * 32u));
    const int my = uy - tz(origair::orig_704a98(barrel_dir, static_cast<uint32_t>(barrel_len_px) * 32u));
    uint32_t tx = static_cast<uint32_t>(tz(tx_fp)), ty = static_cast<uint32_t>(tz(ty_fp));
    shot_scatter(mx, my, &tx, &ty);                                   // .c:87-96
    if (!have_weapon) return;
    play_weapon_sfx(weapon_id, mx, my, gd, audio);                    // .c:97 0x46f540 [presentation]
    // .c:118-122: only a unit target is handed to the bullet (homing reads it)
    const int homing_tid = (!target_is_bldg || target_is_air) ? target_id : 0;
    spawn_bullet(side, weapon_id, mx << 16, my << 16, static_cast<int32_t>(tx << 16), static_cast<int32_t>(ty << 16),
                 homing_tid, target_is_air, gd, 0, 0x60000, shooter_id);
}

void GameWorld::step_projectiles(const GameData& gd, AudioEngine* audio, int only_side) {
    // Dispatcher 0x458e90.c:115-124 for the bullets of one side: 0x8dc2a0 = hook 9 before UpdateBullet 0x49be60
    // (non-zero: no update, kept), hook 10 after it with the result (0 removes the bullet). Roadmap 9c; without
    // hook blocks both return their first argument. [bridge] the bullet index +0x8c is the list position.
    const size_t np = projectiles.size();
    const bool hooked = origevents::hook_registered(*this, 9) || origevents::hook_registered(*this, 10);
    for (size_t pi = 0; pi < np; ++pi) {
        if (!hooked) { step_projectile_one(pi, gd, audio, only_side); continue; }
        if (!projectiles[pi].alive || (only_side >= 0 && (projectiles[pi].side & 7) != only_side)) continue;
        const uint8_t hs = projectiles[pi].side & 7u;
        if (origevents::orig_8e71a0_hook(*this, gd, audio, 9, 3, 0, hs, static_cast<int32_t>(pi), 0, 0) != 0) continue;   // 0x8dc2a0.c:8-9
        step_projectile_one(pi, gd, audio, only_side);
        if (pi >= projectiles.size()) continue;
        const bool r = projectiles[pi].alive;
        const bool keep = origevents::orig_8e71a0_hook(*this, gd, audio, 10, 3, r ? 1 : 0, hs, static_cast<int32_t>(pi), 0, 0) != 0;   // .c:10-12
        projectiles[pi].alive = keep;   // 0 -> 0x46bdb0 removal; non-zero keeps the object in the list
    }
}

void GameWorld::step_projectile_one(size_t pi, const GameData& gd, AudioEngine* audio, int only_side) {
    // UpdateBullet 0x49be60 (0x49be60.c:31-399)
    auto& p = projectiles[pi];
    if (!p.alive || p.weapon_id >= gd.weapons.size()) return;
    if (only_side >= 0 && (p.side & 7) != only_side) return;  // dispatcher 0x458e90 runs one side at a time
    const auto& wt = gd.weapons[p.weapon_id];
    const uint32_t pflags = p.flags;                                   // +0x04 (set from the template by 0x456a30)

    // 0x49be60.c:32-46: a firer that is dying (state 0x11) or gone is forgotten (no kill credit)
    if (p.shooter_entity_id != 0) {
        if (const UnitEntity* su = find_unit(p.shooter_entity_id)) {
            if (su->st == OrigState::Dying) p.shooter_entity_id = 0;
        } else if (const BuildingEntity* sb = find_building(p.shooter_entity_id)) {
            if (sb->bst == 0x11) p.shooter_entity_id = 0;
        } else {
            p.shooter_entity_id = 0;
        }
    }
    if (p.delay_ticks > 0) {
        --p.delay_ticks;
        return;
    }

    const int cur_x_px = p.x_fp >> 16;
    const int cur_y_px = p.y_fp >> 16;
    const int cur_tx = cur_x_px >> 5;
    const int cur_ty = cur_y_px >> 5;
    if (cur_x_px < 0 || cur_y_px < 0 || cur_tx >= mission.width || cur_ty >= mission.height) {
        p.alive = false;
        return;
    }

    // .c:62-102: 0x1000 (80MM, Devastator) on a wall square (CTile +4 & 0x400): DamageTiles + explosion, removed
    if ((pflags & 0x1000u) != 0 && (mission.at(cur_tx, cur_ty).oflags & 0x400u) != 0) {   // CTile +4 (0x49be60.c:79-80)
        p.alive = false;
        apply_weapon_impact(p.side, p.weapon_id, p.x_fp, p.y_fp, 0, false, gd, audio, false, p.z_fp, p.shooter_entity_id,
                            true, (pflags & 0x40u) != 0);                // .c:64-69 parameter 7 = flags & 0x40
        return;
    }

    // .c:103-110: 0x800 (Sonic): DamageTiles at the bullet while counter * 2 < (range << 16) / speed (unsigned)
    if ((pflags & 0x800u) != 0 && wt.speed_fp != 0) {
        const uint32_t tot = (static_cast<uint32_t>(wt.range_px) << 16) / static_cast<uint32_t>(wt.speed_fp);
        if ((static_cast<uint32_t>(p.ticks_left) << 1) < tot) {
            apply_weapon_impact(p.side, p.weapon_id, p.x_fp, p.y_fp, 0, false, gd, audio, false, p.z_fp, p.shooter_entity_id, false);
        }
    }

    // .c:111-117: 0x10: the trail explosion (+0x12) at the bullet before it moves
    if ((pflags & 0x10u) != 0 && wt.trail_explosion >= 0) {
        spawn_explosion(wt.trail_explosion, p.side, p.x_fp, p.y_fp, gd, nullptr, 0, 0,
                        static_cast<int16_t>(p.z_fp >> 16));
    }

    // 0x20 homing (0x49be60.c:119-284, disasm 0x49c09d-0x49c6d5)
    if ((pflags & 0x20u) != 0) {
        auto tz16 = [](int32_t v) { return (v + ((v >> 31) & 0xffff)) >> 16; };   // toward zero, as the binary
        auto tz5 = [](int32_t v) { return (v + ((v >> 31) & 0x1f)) >> 5; };
        auto cell8 = [&](int32_t v) { const int32_t a = v + 4; return tz16((a + ((a >> 31) & 7)) >> 3); };
        int32_t target_z_fp = 0;                                       // local_24
        // .c:121-140: a target unit still in its side list (dying ones too): the target words +0x1c /
        // +0x1e = its pixel (short), local_24 = its altitude +0x3c; in state 0x11 the target is dropped after the read
        if (p.target_entity_id != 0) {
            const UnitEntity* tu = nullptr;
            for (const auto& u : mission.units)
                if (u.id == p.target_entity_id && (u.alive || origcombat::is_dying(u))) { tu = &u; break; }
            if (tu) {
                p.target_x_fp = static_cast<int32_t>(static_cast<uint32_t>(static_cast<uint16_t>(tz16(tu->x_fp))) << 16);
                p.target_y_fp = static_cast<int32_t>(static_cast<uint32_t>(static_cast<uint16_t>(tz16(tu->y_fp))) << 16);
                target_z_fp = tu->z_fp;
                if (tu->st == OrigState::Dying) p.target_entity_id = 0;
            } else {
                p.target_entity_id = 0;                                // [bridge] the slot is gone: no target
            }
        }
        const int32_t tx_fp = p.target_x_fp, ty_fp = p.target_y_fp;   // iVar16 / iVar14 (word * 0x10000)
        const int dty = tz5(tz16(ty_fp)) - tz5(tz16(p.y_fp));
        const int dtx = tz5(tz16(tx_fp)) - tz5(tz16(p.x_fp));
        const int td2 = dtx * dtx + dty * dty;                         // .c:150-175 turn steps per tick
        const int max_turn = (td2 >= 0x11) ? 1 : (td2 >= 0xf) ? 2 : (td2 >= 0xd) ? 3
                           : (td2 >= 0xb) ? 4 : (td2 >= 9) ? 6 : (td2 >= 7) ? 8 : 32;
        // .c:176-185: frames = 0x795340[type] (Templates: 32 for every homing weapon); direction =
        // 0x49e160(x - tx, ty - y) / (0x1000 / frames)
        const int frames = (wt.art_group >= 0 && wt.art_group < 64) ? gd.weapon_art_frames[wt.art_group] : 0;
        if (frames <= 0) { p.alive = false; return; }                  // [GAP] the binary divides by zero
        const int want = static_cast<int>(angle4096_vec(-tz16(p.x_fp - tx_fp), tz16(ty_fp - p.y_fp)))   // 0x49e160(a, b) = angle(-a, b)
                         /
                         (0x1000 / frames);
        int cur = p.dir;                                               // +0x45
        for (int s = 0; s < max_turn; ++s) {                           // .c:186-198
            if (cur == want) continue;
            int nd = cur + 1;
            if (static_cast<uint8_t>(((cur - want) + frames) % frames) <= static_cast<uint8_t>(((want + frames) - cur) % frames))
                nd = cur - 1;
            cur = ((nd + frames) % frames) & 0xff;
        }
        const int prev_dir = p.dir;                                    // +0x46
        if (std::abs(prev_dir - cur) == 0x10 && p.ticks_left != 0) p.ticks_left = 1;   // .c:199-203
        p.dir = static_cast<uint8_t>(cur);                             // +0x45 / +0x46
        p.frame = ((pflags & 0x80u) != 0) ? static_cast<uint8_t>((p.frame + 1u) % static_cast<unsigned>(frames))
                                          : static_cast<uint8_t>(cur);  // +0x44
        // .c:212-218: step = 0x6e9840 / 0x704a98[(32 / frames) * dir * 0x200 + (speed * 32 >> 16)]; the velocity
        // words +0x08 / +0x0c are not used by a homing bullet
        const int k = tz16(wt.speed_fp * 0x20);
        const uint32_t d32 = static_cast<uint32_t>((32 / frames) * cur);
        p.x_fp += origair::orig_6e9840(d32, static_cast<uint32_t>(k));
        p.y_fp -= origair::orig_704a98(d32, static_cast<uint32_t>(k));
        if (p.x_fp < 0 || tz5(tz16(p.x_fp)) >= mission.width || p.y_fp < 0 || tz5(tz16(p.y_fp)) >= mission.height) {
            p.alive = false;                                           // .c:219-226 off the map: removed silently
            return;
        }
        if (target_z_fp != 0) {                                        // .c:227-240
            int32_t dz = (target_z_fp - p.z_fp) / 2;
            if (dz < 1) {
                if (dz != 0 && dz < -0x20000) dz = -0x20000;
            } else if (0x20000 < dz) {
                dz = 0x20000;
            }
            p.z_fp += dz;
        }
        const int was = p.ticks_left;                                  // .c:241-256
        --p.ticks_left;
        if (was != 0 && (cell8(tx_fp) != cell8(p.x_fp) || cell8(ty_fp) != cell8(p.y_fp))) return;
        // .c:257-271: DamageTiles at the bullet's own pixel, then the weapon explosion there
        p.alive = false;
        apply_weapon_impact(p.side, p.weapon_id, tz16(p.x_fp) << 16, tz16(p.y_fp) << 16,
                            p.target_entity_id, false, gd, audio, false, p.z_fp, p.shooter_entity_id, true,
                            (pflags & 0x40u) != 0);                      // .c:257-259 parameter 7 = flags & 0x40
        return;
    }

    // .c:285-325: other bullets: frame (0x80), counter or free fall (0x100, bounce 0x400: sim_rand 0x1ad6), arc (1)
    if ((pflags & 0x80u) != 0 && wt.art_group >= 0 && wt.art_group < 64 && gd.weapon_art_frames[wt.art_group] > 0) {
        p.frame = static_cast<uint8_t>((p.frame + 1u) % gd.weapon_art_frames[wt.art_group]);
    }

    bool detonate = false;
    if ((pflags & 0x100u) == 0) {
        if (p.ticks_left == 0) {                                       // .c:291 counter == 0 (disasm 0x49c9f9)
            detonate = true;
        } else {
            --p.ticks_left;
        }
    } else {
        p.vz_fp += 0x2000;
        p.target_x_fp = (p.x_fp >> 16) << 16;
        p.target_y_fp = (p.y_fp >> 16) << 16;
        p.z_fp -= p.vz_fp;
        if (p.z_fp <= 0) {
            if ((pflags & 0x400u) != 0 && (sim_rand() & 3u) != 1u && p.vz_fp > 6553) {
                p.vz_fp = -(p.vz_fp / 2);
            } else {
                p.z_fp = 0;
                detonate = true;
            }
        }
    }

    if (!detonate) {
        if ((pflags & 0x01u) != 0) {
            p.vz_fp += 0x2000;
            p.z_fp -= p.vz_fp;
        }
        p.x_fp += p.vx_fp;
        p.y_fp += p.vy_fp;
        return;
    }

    p.alive = false;
    // 0x49be60.c:334-399: only a bullet whose own position is on the map goes off; it damages the target
    // square when that is on the map, and makes its explosion there in any case
    if (cur_x_px < 0 || cur_y_px < 0 || cur_tx >= mission.width || cur_ty >= mission.height) return;
    // .c:338-374 (only here, disasm 0x49c759): the spice bomb (type == DAT_006d610a) lays thin or thick spice on
    // the target square (+0x1c / +0x1e >> 5, no altitude test), resets the square's +0 / +9 and redraws the
    // spice; our MapTile::spice_level follows the word. [guard] the binary writes a square off the map unchecked
    if (p.weapon_id == gd.special_indices.weap_spice_expl) {
        const int stx = static_cast<uint16_t>(static_cast<uint32_t>(p.target_x_fp) >> 16) >> 5;
        const int sty = static_cast<uint16_t>(static_cast<uint32_t>(p.target_y_fp) >> 16) >> 5;
        if (mission.in_bounds(stx, sty)) {
            origmap::orig_49be60_spice_blob(mission, stx, sty);
            auto& cell = mission.at(stx, sty);
            cell.spice_level = static_cast<uint8_t>((cell.oflags >> 20) & 7u);
            cell.tile_index = 0x31a;                                  // .c:357 / :366 +0 = 0x31a, +9 = 0
            cell.tile_damage = 0;
            cell.crater_idx = -1;
            mission.smooth_spice(stx - 1, sty - 1, stx + 2, sty + 2);   // .c:370-374
        }
    }
    const int hit_tx = (p.target_x_fp >> 16) >> 5;
    const int hit_ty = (p.target_y_fp >> 16) >> 5;
    if ((p.target_x_fp >> 16) >= 0 && (p.target_y_fp >> 16) >= 0 &&
        hit_tx < mission.width && hit_ty < mission.height) {
        apply_weapon_impact(p.side, p.weapon_id, p.target_x_fp, p.target_y_fp,
                            p.target_entity_id, p.target_is_building, gd, audio, p.z_fp > 0x60000, p.z_fp,
                            p.shooter_entity_id, true, (p.flags & 0x40u) != 0);   // .c:376-379 parameter 7 = flags & 0x40
    } else if (wt.explosion_type >= 0) {
        spawn_explosion(wt.explosion_type, p.side, p.target_x_fp, p.target_y_fp, gd, audio, 0, 0,
                        static_cast<int16_t>(p.z_fp >> 16));
    }
}

namespace {


}  // namespace

void GameWorld::apply_weapon_impact(uint8_t side, int weapon_id, int32_t ix_fp, int32_t iy_fp,
                                    int direct_target_id, bool direct_is_bldg,
                                    const GameData& gd, AudioEngine* audio, bool direct_is_air,
                                    int32_t iz_fp, int shooter_id, bool spawn_weap_exp, bool deviate) {
    (void)direct_target_id;
    (void)direct_is_bldg;
    if (weapon_id < 0 || weapon_id >= static_cast<int>(gd.weapons.size())) return;
    const auto& wt = gd.weapons[weapon_id];

    const int ix = ix_fp >> 16;
    const int iy = iy_fp >> 16;
    damage_tiles_49d2e0(ix, iy, iz_fp, weapon_id, side, shooter_id, gd, audio, deviate);
    // 0x49be60.c:79-101 / :257-271 / :378-398: the weapon explosion (+0x11) after DamageTiles
    if (spawn_weap_exp && wt.explosion_type >= 0) {
        spawn_explosion(wt.explosion_type, side, ix_fp, iy_fp, gd, audio, 0, 0, static_cast<int16_t>(iz_fp >> 16));
    }
}

void GameWorld::damage_tiles_49d2e0(int ix, int iy, int32_t iz_fp, int weapon_id, uint8_t side, int shooter_id,
                                    const GameData& gd, AudioEngine* audio, bool deviate) {
    // DamageTiles 0x49d2e0(x, y, z, weapon, side, shooter, 0): the whole function - the crate / bloom check
    // 0x8d5820, the side loops (orig_49d2e0_damage_tiles) and the ground damage tail - for every caller
    // (bullets, the barrel 0x8fc840, the event explosion 0x8e9dc0, death weapons, crates)
    if (weapon_id < 0 || weapon_id >= static_cast<int>(gd.weapons.size())) return;
    const auto& wt = gd.weapons[weapon_id];
    const int32_t R = (wt.warhead_type < gd.num_warheads) ? gd.warheads[wt.warhead_type].radius : 15;
    const uint8_t ps = player_side();

    // DamageTiles 0x49d2e0: an air burst (z > 0x60000, disasm 0x49d2ea-0x49d300) damages aircraft only and
    // skips the crate check and the ground damage.
    if (iz_fp > 0x60000) {
        origcombat::orig_49d2e0_damage_tiles(*this, gd, audio, ix, iy, iz_fp, weapon_id, side, shooter_id, deviate);
        return;
    }

    // 0x49d2e0.c:68 -> 0x44e970 (the timed object on the square) -> 0x8d4a80 -> 0x8d5820: crate / bloom first
    const int itx = ix >> 5;
    const int ity = iy >> 5;
    {
        for (size_t ci = 0; ci < crates.size(); ++ci) {
            auto& cr = crates[ci];
            if (!cr.alive || cr.tile_x != itx || cr.tile_y != ity) continue;
            if (cr.kind == 4 && (cr.ext_data & 0x80u) != 0u) {
                cr.alive = false;
                if (mission.in_bounds(itx, ity)) { mission.at(itx, ity).flags &= ~0x1000u; origmap::orig_44f110_timed_remove(mission.at(itx, ity).oflags); }
                const int crx = itx * 32 + 16;
                const int cry = ity * 32 + 16;
                // 0x8d4b40 with ext != 0 (bit 7 is set here): weapon = ext & 0x3f, the explosion that weapon's
                // (+0x11) unless -1, else the default 0x6d6112
                const int cweap = static_cast<int>(cr.ext_data & 0x3Fu);
                const int cexp = (cweap < static_cast<int>(gd.weapons.size()) && gd.weapons[cweap].explosion_type >= 0)
                                     ? static_cast<int>(gd.weapons[cweap].explosion_type)
                                     : static_cast<int>(gd.special_indices.exp_whiten1);
                // 0x8d5820.c:33 credits the explosion to the LOCAL player (DAT_00798544). Kept in single player;
                // in multiplayer that differs per machine, so the shooter's side is used instead (see CLAUDE.md).
                const uint8_t crate_side = is_multiplayer ? side : ps;
                spawn_explosion(cexp, crate_side, crx << 16, cry << 16, gd, audio);
                apply_weapon_impact(crate_side, cweap, crx << 16, cry << 16, 0, false, gd, audio, false, 0, 0, false);
            }
        }
    }
    for (size_t bi = 0; bi < spice_blooms.size(); ++bi) {   // 0x8d5820.c:20-36: types 8..10, ext bit 7 clear
        const auto& sb = spice_blooms[bi];
        if (!sb.alive || sb.stage < 8u || sb.stage > 10u || (sb.ext_data & 0x80u) != 0u) continue;
        if (sb.tile_x == itx && sb.tile_y == ity) {
            const int type = sb.stage;
            bloom_respawn(bi);
            bloom_burst(bi, type, gd, audio);
        }
    }

    // 2./3. DamageTiles 0x49d2e0 side loop: for each side its buildings, then its units (F-DMG-1), with
    // the bit-exact x87 splash formula (origcombat::orig_splash_damage, F-DMG-2).
    if (R > 0) origcombat::orig_49d2e0_damage_tiles(*this, gd, audio, ix, iy, iz_fp, weapon_id, side, shooter_id, deviate);

    // 4. DamageTiles 0x49d2e0 tail (disasm 0x49dcf0-0x49dd6b; the Gruntmods copy 0x8d4a80.c:147-162): ground
    // damage +0x09 of a square without spice or building. inc = (warhead mult[0] * damage / 100) / 40; below 0xff
    // it adds, and past 0x10 on buildable concrete the slab cracks: 0x8d5d80 (f &= TILEATR | ~0x800), 1 sim_rand
    // (disasm 0x49dd42, result & 7 unused) and the map tile back (+0x02 -> +0x00); otherwise +0x09 = 0xff.
    if (mission.in_bounds(itx, ity)) {
        auto& cell = mission.at(itx, ity);
        const uint32_t f = cell.oflags;
        if ((f & 0x700000u) == 0 && (f & 0x10u) == 0) {
            const int mult0 = (wt.warhead_type < gd.num_warheads) ? gd.warheads[wt.warhead_type].dmg_mult[0] : 100;
            const uint32_t inc = static_cast<uint32_t>((mult0 * wt.damage) / 100) / 40u;
            if (inc + cell.tile_damage < 0xffu) {
                cell.tile_damage = static_cast<uint8_t>(cell.tile_damage + inc);
                if (cell.tile_damage > 0x10u && (f & 0x800u) != 0 && (f & 0x8000u) != 0) {
                    origmap::orig_8d5d80_crack_concrete(
                        cell.oflags, (cell.orig_tile_index < 800u) ? mission.tile_attrs[cell.orig_tile_index] : 0u);
                    (void)sim_rand();
                    cell.tile_index = cell.orig_tile_index;
                    cell.has_concrete = (cell.oflags & 0x800u) != 0;   // our mirrors of the tile word
                    cell.flags = (cell.flags & ~0x800u) | (cell.oflags & 0x800u);
                }
            } else {
                cell.tile_damage = 0xff;
            }
            // [presentation] our crater index (orig_render draws from +0x09 itself)
            if (cell.tile_damage > 16u && (cell.flags & 0x18000u) != 0 && cell.spice_level == 0) {
                cell.crater_idx = static_cast<int8_t>(
                    std::clamp<int>(cell.tile_damage >> 4, 1, 15) + (((itx + ity) & 1) * 16));
            }
        }
    }
}

void GameWorld::spawn_explosion(int exp_type, uint8_t side, int32_t x_fp, int32_t y_fp,
                                const GameData& gd, AudioEngine* audio, int initial_frame,
                                uint32_t extra_flags, int16_t init_z_px, int32_t vx_fp, int32_t vy_fp) {
    if (exp_type < 0 || exp_type >= static_cast<int>(gd.explosions.size())) return;
    const uint8_t art = gd.explosions[exp_type].art_group;
    if (art >= 64) return;
    const int nframes = gd.explosion_art_frames[art];
    if (nframes <= 0) return;

    Explosion e;
    e.type = static_cast<uint8_t>(exp_type);
    e.side = side;
    e.x_fp = x_fp;
    e.y_fp = y_fp;
    e.z_px = init_z_px;
    e.max_frames = std::min(nframes, 40);
    e.frame = std::clamp(initial_frame, 0, std::max(0, e.max_frames - 1));
    e.frame_delay = 0;
    e.flags = ((exp_type < 64) ? gd.explosion_default_flags[exp_type] : gd.explosion_default_flags[art]) | extra_flags;
    if ((e.flags & 0x1000u) != 0) {   // 0x456df0.c:43-46
        e.vx_fp = vx_fp;
        e.vy_fp = vy_fp;
    }
    explosions.push_back(e);
    if (audio) {
        const std::string wav = gd.get_sample_wav(gd.explosions[exp_type].sound_id);
        if (!wav.empty()) {
            play_sfx_at(audio, wav, x_fp >> 16, y_fp >> 16);
        }
    }
}

void GameWorld::step_explosion_one(size_t xi, const GameData& gd, AudioEngine* audio, int only_side) {
    (void)audio;
    auto& e = explosions[xi];
    if (!e.alive) return;
    if (only_side >= 0 && (e.side & 7) != only_side) return;  // dispatcher 0x458e90 runs one side at a time
    uint32_t eflags = e.flags;
    if (eflags == 0u && e.type < gd.explosions.size()) {
        const uint8_t art = gd.explosions[e.type].art_group;
        eflags = (e.type < 64u) ? gd.explosion_default_flags[e.type] : ((art < 64u) ? gd.explosion_default_flags[art] : 0u);
        e.flags = eflags;
    }
    if ((eflags & 0x1000u) != 0) {   // 0x49dd80.c:35-46: one step by the stored velocity, then it is cleared
        e.x_fp += e.vx_fp;
        e.y_fp += e.vy_fp;
        e.vx_fp = 0;
        e.vy_fp = 0;
    }
    if ((eflags & 0x400u) != 0) {
        ++e.age_ticks;
        if (e.age_ticks >= 8u) {
            e.alive = false;
        }
        return;
    }
    if ((eflags & 0x20u) == 0 && (eflags & 0x01u) != 0) {
        e.z_px = static_cast<int16_t>(e.z_px + 2);
    }
    if (e.age_ticks < 255u) ++e.age_ticks;
    ++e.frame_delay;
    if (e.frame_delay >= 0 && (eflags & 0x20u) != 0) {
        e.flags &= ~0x20u;
    }
    if (e.frame_delay >= 3) {
        e.frame_delay = 0;
        ++e.frame;
        if (e.frame >= e.max_frames) e.alive = false;
    }
}

void GameWorld::step_explosions(const GameData& gd, AudioEngine* audio, int only_side) {
    // 0x458e90.c:125-134: 0x8dc350 = hook 11 before UpdateExplosion 0x49dd80 (non-zero: no update, kept), hook 12
    // after it with the result (0 removes it). Roadmap 9c; [bridge] the index +0x8c is the list position.
    const bool hooked = origevents::hook_registered(*this, 11) || origevents::hook_registered(*this, 12);
    for (size_t xi = 0; xi < explosions.size(); ++xi) {
        if (!hooked) { step_explosion_one(xi, gd, audio, only_side); continue; }
        if (!explosions[xi].alive || (only_side >= 0 && (explosions[xi].side & 7) != only_side)) continue;
        const uint8_t hs = explosions[xi].side & 7u;
        if (origevents::orig_8e71a0_hook(*this, gd, audio, 11, 3, 0, hs, static_cast<int32_t>(xi), 0, 0) != 0) continue;   // 0x8dc350.c:8-9
        step_explosion_one(xi, gd, audio, only_side);
        if (xi >= explosions.size()) continue;
        const bool r = explosions[xi].alive;
        explosions[xi].alive = origevents::orig_8e71a0_hook(*this, gd, audio, 12, 3, r ? 1 : 0, hs, static_cast<int32_t>(xi), 0, 0) != 0;   // .c:10-13
    }
    // Advance dying infantry corpses (50 ticks total) & trigger Grenadier delayed W33 blast at 4 ticks after death (ticks_left == 46, 0x497b90.c:1022-1027)
    for (size_t ci = 0; ci < corpses.size(); ++ci) {
        if (!corpses[ci].alive) continue;
        if (only_side >= 0 && (corpses[ci].side & 7) != only_side) continue;
        --corpses[ci].ticks_left;  // presentation only: the Grenadier blast is made by state 0x11 (orig_combat.cpp)
        if (ci < corpses.size() && corpses[ci].ticks_left <= 0) {
            corpses[ci].alive = false;
        }
    }
    // Advance 10-tick dying vehicle hulls & release tile occupancy upon expiry (0x497b90.c:1028-1105)
    // (hulls carry no side yet: advanced once per tick, in the side-0 pass)
    if (only_side > 0) return;
    bool freed_dying = false;
    for (auto& dv : dying_vehicles) {
        if (dv.ticks_left > 0) {
            --dv.ticks_left;
            if (dv.ticks_left <= 0) {
                freed_dying = true;
            }
        }
    }
    if (freed_dying) {
        dying_vehicles.erase(
            std::remove_if(dying_vehicles.begin(), dying_vehicles.end(),
                           [](const DyingVehicleVisual& dv) { return dv.ticks_left <= 0; }),
            dying_vehicles.end());
    }
}



void GameWorld::spawn_carryall_drop(uint8_t side, int tx, int ty,
                                    const std::vector<uint8_t>& unit_types, const GameData& gd,
                                    uint8_t deploy_action, int wait_ticks) {
    // 0x8e8d70 (mode 1): a delivery record; 0x46def0 makes the carryall when it is due.
    if (unit_types.empty()) return;  // 0x8e8d70 callers ignore num_units == 0 (_SPAWN.MIS E05)
    origair::orig_8e8d70_add_delivery(*this, gd, side & 7u, static_cast<uint8_t>(tx), static_cast<uint8_t>(ty), unit_types,
                                      0, deploy_action, wait_ticks, 1);
}


int GameWorld::starport_basket_total(uint8_t side) const {
    const auto& ec = economy[side & 7u];
    int total = 0;
    for (uint8_t c : ec.starport_basket) total += c;
    return total;
}

bool GameWorld::has_frigate_inbound(uint8_t side) const {
    return economy[side & 7u].frigate_inbound != 0;  // +0x262a5 (read by the sidebar 0x427690 and the AI 0x421cf0)
}

void GameWorld::starport_cancel_all_orders(uint8_t side, const GameData& gd) {
    // The side's last starport is gone (+0x260a6 = 0xffff, disasm 0x46dc59-0x46dc89 -> Gruntmods 0x8fc860):
    // +0x262a5 = 0; a non-empty basket (0x443370) is given back (0x4572f0: stock += n, refund n * price,
    // +0x24540 = 0); 0x46eac0 refunds the rest of +0x24540; 0x46dc8e drops the pending frigate records.
    const uint8_t s = side & 7u;
    if (s == player_side()) starport_purchase_queued = false;
    auto& ec = economy[s];
    ec.frigate_inbound = 0;
    bool any = false;
    for (uint8_t c : ec.starport_basket) any = any || (c != 0);
    if (any) origorders::orig_4572f0_starport_cancel(*this, gd, s);   // 0x443370 any of the 60 baskets -> 0x4572f0
    origair::orig_46eac0_refund(*this, gd, s);
    origair::orig_46dc8e_cancel_frigate_deliveries(*this, s);
}

bool GameWorld::starport_add_to_basket_for(uint8_t side, int unit_type, const GameData& gd, AudioEngine* audio) {
    // ModelStarportPick 0x456fd0: icons basket < 6, stock != 0, basket < 5, then pay the price (0x46c720).
    const uint8_t s = side & 7u;
    const bool is_viewer = (s == player_side());
    auto& ec = economy[s];
    if (unit_type < 0 || unit_type >= static_cast<int>(ec.starport_basket.size()) ||
        unit_type >= static_cast<int>(gd.units.size())) {
        return false;
    }
    if (origair::starport_icons_basket_total(*this, s) >= 6 || ec.starport_stock[unit_type] == 0 ||
        ec.starport_basket[unit_type] >= 5) {                         // 0x456fd0.c:34-35
        return false;                                                 // .c:34-35: silent
    }
    const int price = ec.starport_prices[unit_type];                  // +0x24448
    if (!spend_money(s, price)) {
        if (is_viewer) play_eva_voice("MONEY", audio);                // .c:44-50 LOWMONEY (local side)
        return false;
    }
    ec.starport_basket_cost += price;                                 // .c:38-42
    ++ec.starport_basket[unit_type];
    --ec.starport_stock[unit_type];
    return true;
}

bool GameWorld::starport_remove_from_basket_for(uint8_t side, int unit_type, const GameData& gd, AudioEngine* audio) {
    // ModelStarportUnpick 0x4570d0: basket - 1, stock + 1, refund the price (0x8d5e10), cost - price.
    const uint8_t s = side & 7u;
    const bool is_viewer = (s == player_side());
    auto& ec = economy[s];
    if (unit_type < 0 || unit_type >= static_cast<int>(ec.starport_basket.size())) return false;
    if (ec.starport_basket[unit_type] == 0) return false;
    const int price = ec.starport_prices[unit_type];
    --ec.starport_basket[unit_type];
    ++ec.starport_stock[unit_type];
    refund_money(s, price, gd);
    ec.starport_basket_cost -= price;                                 // 0x4570d0: silent
    (void)is_viewer; (void)audio;
    return true;
}

bool GameWorld::starport_purchase_basket_for(uint8_t side, const GameData& gd, AudioEngine* audio) {
    // ModelStarportPurchase 0x457140: a mode-2 delivery record due in StarportFrigateDelay ticks.
    const uint8_t s = side & 7u;
    const bool is_viewer = (s == player_side());
    const bool had_basket = starport_basket_total(s) > 0;
    origair::orig_457140_starport_purchase(*this, gd, s);
    (void)is_viewer; (void)audio;   // 0x457140 makes no sound; PORTORDER is the click's (0x8dc980.c:764-771)
    return had_basket;
}

void GameWorld::push_worm_particle(int32_t x_fp, int32_t y_fp, int32_t vx_fp, int32_t vy_fp, uint8_t life) {
    // 0x45d460 (presentation): a 1-pixel particle, colour = the sand pixel under it * 0.85 (0x45d650)
    const int wx_px = x_fp >> 16, wy_px = y_fp >> 16;
    const int tx = wx_px >> 5;
    const int ty = wy_px >> 5;
    uint16_t base_555 = 0x5A0Au;
    if (mission.in_bounds(tx, ty)) {
        if (const auto* tile_spr = mission.tileset.get(mission.at(tx, ty).tile_index)) {
            const size_t pidx = static_cast<size_t>(wy_px & 31) * static_cast<size_t>(std::max(1, tile_spr->width)) +
                                static_cast<size_t>(wx_px & 31);
            if (tile_spr->bpp == 16 && pidx < tile_spr->pixels16.size() && tile_spr->pixels16[pidx] != 0) {
                base_555 = tile_spr->pixels16[pidx];
            } else if (tile_spr->bpp == 8 && pidx < tile_spr->pixels8.size() && tile_spr->palette) {
                const uint8_t idx = tile_spr->pixels8[pidx];
                if (idx != 0) base_555 = (*tile_spr->palette)[idx];
            }
        }
    }
    const uint16_t r5 = static_cast<uint16_t>((((base_555 >> 10) & 31u) * 85u) / 100u);
    const uint16_t g5 = static_cast<uint16_t>((((base_555 >> 5) & 31u) * 85u) / 100u);
    const uint16_t b5 = static_cast<uint16_t>(((base_555 & 31u) * 85u) / 100u);
    const uint16_t shaded_555 = static_cast<uint16_t>((r5 << 10) | (g5 << 5) | b5);
    if (worm_particles.size() < 4096u) {  // 0x45d460.c:21 (DAT_006d1920 < 0x1000)
        worm_particles.push_back({x_fp, y_fp, vx_fp, vy_fp, shaded_555, life});
    }
}

// 0x8d5920 / 0x8d4ce0.c:313-333 / 0x8d5820.c:20-36: the burst of bloom `bi` taken as type `type` (8..10):
// radius 4 or the ext byte (& 0xf, or & 7 with a shape), +1 for type 9, +2 for type 10, then 0x8eaa40
void GameWorld::bloom_burst(size_t bi, int type, const GameData& gd, AudioEngine* audio) {
    if (bi >= spice_blooms.size()) return;
    const SpiceBloom sb = spice_blooms[bi];
    const uint8_t ext = sb.ext_data;
    const uint8_t shape = static_cast<uint8_t>((ext >> 4) & 3u);
    int r = 4;
    if (ext != 0) r = (shape != 0) ? (ext & 7) : (ext & 0xf);
    if (type == 9) r += 1;
    else if (type == 10) r += 2;
    origevents::spice_burst_8eaa40(*this, gd, sb.tile_x, sb.tile_y, static_cast<uint8_t>(r), shape, ((ext >> 3) & 1u) != 0);
    if (audio && (shape == 0 || shape == 3)) {   // S_SPICEMOUND: 0x44ef10.c:43 (shape 0), 0x8eaa40.c:186-188 (shape 3 only)
        const std::string wav = gd.get_sample_wav(gd.get_sample_id("S_SPICEMOUND"));
        if (!wav.empty()) play_sfx_at(audio, wav, sb.tile_x * 32 + 16, sb.tile_y * 32 + 16);
    }
}

// 0x44f110: a bloom with no respawns left goes (crate bit cleared), else respawns - 1, image 4, timer
// rand % 1000 + 2000, back to type 7 (no "infinite" value: 255 counts down too)
void GameWorld::bloom_respawn(size_t bi) {
    if (bi >= spice_blooms.size()) return;
    auto& sb = spice_blooms[bi];
    if (sb.respawns == 0) {
        sb.alive = false;
        if (mission.in_bounds(sb.tile_x, sb.tile_y)) {
            mission.at(sb.tile_x, sb.tile_y).flags &= ~0x1000u;
            origmap::orig_44f110_timed_remove(mission.at(sb.tile_x, sb.tile_y).oflags);
        }
        return;
    }
    --sb.respawns;
    sb.matured = false;
    sb.timer = 2000 + static_cast<int>(sim_rand() % 1000u);   // 0x8ed
    sb.stage = 7;
}

void GameWorld::step_crates_and_blooms(const GameData& gd, AudioEngine* audio) {
    // 0x44ea70 (timed objects, the bloom types 7..10): a bloom is picked up only by a unit moving onto it
    // (0x494260.c:84 -> 0x8d5780). When its timer reaches 0: types 7..9 grow one step on a square without
    // spice, building, vehicle or infantry (& 0x7003f8), with the grow explosion (DAT_006d6117) owned by
    // side tick & 7; type 10 bursts there (0x8d4aa0 -> 0x8d5920(slot, 10) then 0x44f110); a
    // covered square only re-rolls the timer.
    for (size_t bi = 0; bi < spice_blooms.size(); ++bi) {
        auto& sb = spice_blooms[bi];
        if (!sb.alive) continue;
        if (--sb.timer != 0) continue;
        const uint32_t f = mission.in_bounds(sb.tile_x, sb.tile_y) ? mission.at(sb.tile_x, sb.tile_y).oflags : 0x3f8u;
        const bool clear = (f & 0x7003f8u) == 0;
        if (sb.stage < 7u || sb.stage > 10u) {                        // 0x44ea70.c:27-31, 64-65
            sb.alive = false;
            if (mission.in_bounds(sb.tile_x, sb.tile_y)) origmap::orig_44f110_timed_remove(mission.at(sb.tile_x, sb.tile_y).oflags);
        } else if (sb.stage < 10u) {                                  // .c:33-52
            if (clear) {
                ++sb.stage;
                sb.matured = (sb.stage >= 8u);
                // disasm 0x44eb5e-0x44eb98: a loop steps from DAT_005173f4 (the tick) to the next side with +0x24250 set
                // and drops the result; the explosion (DAT_006d6117 != -1, 0x44eba1) belongs to tick & 7 (0x44ebbe-0x44ebc5)
                spawn_explosion(gd.special_indices.exp_spicebloom, static_cast<uint8_t>(tick & 7u),
                                (sb.tile_x * 32 + 16) << 16, (sb.tile_y * 32) << 16, gd, nullptr);
            }
            sb.timer = 2000 + static_cast<int>(sim_rand() % 1000u);   // 0x7ea
        } else if (clear) {                                           // .c:55-58
            bloom_burst(bi, 10, gd, audio);
            bloom_respawn(bi);
        } else {
            sb.timer = 2000 + static_cast<int>(sim_rand() % 1000u);   // 0x7f9
        }
    }

    // 0x44ea70.c:17-30, 63-65: the crate slots (types 0..6) of the shared 30-slot table: types 0..5 are counted
    // (before the timer), every timer counts down and a crate whose timer reaches 0 goes. [bridge] our crates
    // and blooms are two lists; only the blooms draw sim_rand in this loop, so their relative order is kept.
    int alive_crates = 0;
    int total_active_slots = 0;
    for (const auto& sb : spice_blooms) {
        if (sb.alive) ++total_active_slots;
    }
    for (auto& cr : crates) {
        if (!cr.alive) continue;
        ++total_active_slots;
        if (origevents::crate_type_of_kind(cr.kind) < 6) ++alive_crates;
        if (--cr.timer == 0) {                                        // .c:21-30 (0x7fffffff counts down too)
            cr.alive = false;
            --total_active_slots;
            if (mission.in_bounds(cr.tile_x, cr.tile_y)) {
                mission.at(cr.tile_x, cr.tile_y).flags &= ~0x1000u;
                origmap::orig_44f110_timed_remove(mission.at(cr.tile_x, cr.tile_y).oflags);
            }
        }
    }

    // .c:66-69: fewer crates than DAT_00548048 -> 0x44e7c0. DAT_00548048 = 0 in a mission; with crates on it is
    // NumberOfCrates, times the human players at the start (DAT_007984c0) when CratesPerPlayer and >= 2
    // (0x8d7600.c:669-677).
    if ((is_skirmish || is_multiplayer) && crates_enabled && mission.width > 2 && mission.height > 2) {
        int num_humans = 1;
        if (is_multiplayer) {
            num_humans = 0;
            for (uint8_t s = 0; s < 8; ++s) {
                if (side_is_human[s]) ++num_humans;
            }
            if (num_humans < 1) num_humans = 1;
        }
        const int max_crates = static_cast<int>(gd.vars.number_of_crates) *
                               ((gd.vars.crates_per_player != 0 && num_humans >= 2) ? num_humans : 1);
        if (alive_crates < max_crates) {
            // 0x44e800: squares (sim_rand 0x751 % width, 0x752 % height) until (+4 & 0x73f8) == 0x6000, then the
            // type from sim_rand 0x755 % 100 against "2AFK_d" (50 / 65 / 70 / 75 / 95 / 100)
            const uint32_t mw = static_cast<uint32_t>(mission.width);
            const uint32_t mh = static_cast<uint32_t>(mission.height);
            int cx = -1, cy = -1;
            for (int tries = 0; tries < 1 << 20 && cx < 0; ++tries) {  // [guard] the binary loops until it finds one
                const int x = static_cast<int>(static_cast<uint8_t>(static_cast<uint32_t>(sim_rand()) % mw));
                const int y = static_cast<int>(static_cast<uint8_t>(static_cast<uint32_t>(sim_rand()) % mh));
                if ((mission.at(x, y).oflags & 0x73f8u) == 0x6000u) { cx = x; cy = y; }
            }
            if (cx >= 0) {
                const uint8_t roll = static_cast<uint8_t>(static_cast<uint32_t>(sim_rand()) % 100u);
                const uint8_t type = (roll < 50u) ? 0u : (roll < 65u) ? 1u : (roll < 70u) ? 2u
                                   : (roll < 75u) ? 3u : (roll < 95u) ? 4u : 5u;
                // 0x44e8e0(x, y, 5000, type, 0, 0): the first free slot (0x44e790); none -> no crate
                if (total_active_slots < 30) {
                    auto& cell = mission.at(cx, cy);
                    cell.flags |= 0x1000u;
                    origmap::orig_44e8e0_timed_add(cell.oflags);
                    CrateItem cr{};
                    cr.tile_x = cx;
                    cr.tile_y = cy;
                    cr.kind = origevents::crate_kind_of_type(type);
                    cr.alive = true;
                    cr.hp = 50;
                    cr.timer = 5000;
                    bool reused_slot = false;
                    for (auto& slot : crates) {
                        if (!slot.alive) { slot = cr; reused_slot = true; break; }
                    }
                    if (!reused_slot) crates.push_back(cr);
                }
            }
        }
    }
}

bool GameWorld::check_crate_pickup_for_unit(size_t unit_idx, const GameData& gd, AudioEngine* audio, bool from_air_drop,
                                           int at_tx, int at_ty) {
    // 0x8d5780(unit, side): not a worm; the square (every caller passes the unit's blockTo +0x4c / +0x4d) must
    // carry the timed-object bit 0x1000; the first active slot there goes to 0x8d4ce0(slot, unit, side), which
    // places an explosive crate's blast by the unit's blockFrom (+0x4a / +0x4b, 0x8d4b40.c:24-38)
    if (unit_idx >= mission.units.size()) return false;
    const auto& u = mission.units[unit_idx];
    if (!u.alive || u.airlifted) return false;                       // [bridge] callers never pass these
    if (u.type < gd.units.size() && gd.units[u.type].behavior == 5) return false;
    const int utx = (at_tx >= 0) ? at_tx : u.bt_x;
    const int uty = (at_ty >= 0) ? at_ty : u.bt_y;
    if (!mission.in_bounds(utx, uty) || (mission.at(utx, uty).oflags & 0x1000u) == 0) return false;
    const int prev_tx = u.bf_x;
    const int prev_ty = u.bf_y;

    for (size_t ci = 0; ci < crates.size(); ++ci) {
        const auto& cr = crates[ci];
        if (!cr.alive) continue;
        if (utx != cr.tile_x || uty != cr.tile_y) continue;
        return pickup_crate(ci, u.side & 7u, static_cast<int>(unit_idx), gd, audio, from_air_drop, prev_tx, prev_ty);
    }
    // 0x8d4ce0 types 7..10 (the blooms): 7 does nothing; 8..10 first 0x44f110, then KillUnit of the unit when
    // ext & 0x40, then the burst with the type it had (.c:55-58, 313-333); the result is 0
    for (size_t bi = 0; bi < spice_blooms.size(); ++bi) {
        const auto& sb = spice_blooms[bi];
        if (!sb.alive || sb.tile_x != utx || sb.tile_y != uty) continue;
        const int type = sb.stage;
        if (type < 8 || type > 10) return false;
        const uint8_t side = u.side & 7u;
        const int uid = u.id;
        bloom_respawn(bi);
        if ((spice_blooms[bi].ext_data & 0x40u) != 0) {
            if (UnitEntity* ku = find_unit(uid)) kill_unit(*ku, side, -1, false, gd, audio);
        }
        bloom_burst(bi, type, gd, audio);
        return false;
    }
    return false;
}

// 0x8d4ce0(slot, unit, side): the crate of slot `crate_idx` is picked up by `side`; unit_idx -1 = no unit
// (event 0x47 through 0x8eda20: param_2 = 0).
bool GameWorld::pickup_crate(size_t crate_idx, uint8_t side, int unit_idx, const GameData& gd, AudioEngine* audio,
                             bool from_air_drop, int prev_tx, int prev_ty) {
    if (crate_idx >= crates.size()) return false;
    const uint8_t ps = player_side();
    bool consumed_any = false;
    bool unit_crate_taken = false;
    {
        auto& cr = crates[crate_idx];
        const int crx = cr.tile_x * 32 + 16;
        const int cry = cr.tile_y * 32 + 16;
        if (prev_tx < 0) prev_tx = cr.tile_x;                       // no unit: the centre (0x8d4b40.c:27-30)
        if (prev_ty < 0) prev_ty = cr.tile_y;
        if (cr.kind == 7) return false;  // 0x8d4ce0.c:34 / default case: type 7 is never taken
        // 0x8d4ce0.c:54-58: a unit crate on a square that carries a vehicle (bit 8) stays (a moving vehicle
        // reserves its blockTo only after this check, 0x494260.c:236-245)
        if (cr.kind == 1 && mission.in_bounds(cr.tile_x, cr.tile_y) && (mission.at(cr.tile_x, cr.tile_y).oflags & 8u) != 0) {
            return false;
        }
        (void)from_air_drop;

        const uint8_t uside = side & 7u;
        const int uid = (unit_idx >= 0 && static_cast<size_t>(unit_idx) < mission.units.size()) ? mission.units[static_cast<size_t>(unit_idx)].id : 0;
        const uint8_t ext = cr.ext_data;

        auto consume_crate = [&]() {
            consumed_any = true;
            cr.alive = false;
            if (mission.in_bounds(cr.tile_x, cr.tile_y)) {
                mission.at(cr.tile_x, cr.tile_y).flags &= ~0x1000u;
                origmap::orig_44f110_timed_remove(mission.at(cr.tile_x, cr.tile_y).oflags);  // 0x8d4ce0.c:65-66
            }
        };

        if (cr.kind == 0) {  // type 0 cash (0x8d4ce0.c:46-57: 0x46c7b0(ext ? ext * 100 : CrateCash))
            consume_crate();
            const int amt = (ext == 0) ? std::max(0, gd.vars.crate_cash) : (static_cast<int>(ext) * 100);
            economy[uside].cash_drip += amt;
            spawn_explosion(gd.special_indices.exp_cash, uside, crx << 16, cry << 16, gd,
                            (uside == ps) ? audio : nullptr);
        } else if (cr.kind == 4) {  // type 1 explosive (0x8d4ce0.c:58-60 -> 0x8d4b40)
            consume_crate();
            int det_x = crx, det_y = cry;
            if (ext != 0 && (ext & 0x40u) != 0u) {
                det_x = cr.tile_x * 32 + ((prev_tx < cr.tile_x) ? 0 : (prev_tx > cr.tile_x ? 31 : 16));
                det_y = cr.tile_y * 32 + ((prev_ty < cr.tile_y) ? 0 : (prev_ty > cr.tile_y ? 31 : 16));
            }
            const int cweap = (ext == 0)
                                  ? static_cast<int>(gd.special_indices.wart_crate)
                                  : (((ext & 0x3Fu) < gd.weapons.size()) ? static_cast<int>(ext & 0x3Fu)
                                                                         : static_cast<int>(gd.special_indices.wart_crate));
            const int cexp = (ext != 0 && cweap >= 0 && gd.weapons[cweap].explosion_type >= 0)
                                 ? static_cast<int>(gd.weapons[cweap].explosion_type)
                                 : static_cast<int>(gd.special_indices.exp_whiten1);
            spawn_explosion(cexp, uside, det_x << 16, det_y << 16, gd, (uside == ps) ? audio : nullptr);
            // 0x8d4b40.c:44-50: explosion first, then DamageTiles(x, y, 0, weapon, side, -1, 0)
            apply_weapon_impact(uside, cweap, det_x << 16, det_y << 16, uid, false, gd, audio, false, 0, 0, false);
        } else if (cr.kind == 2) {  // type 2 reveal (0x8d4ce0.c:61-104; [bridge] per-side masks instead of the local shroud)
            consume_crate();
            // only the side that picked it up (DAT_00798544 == side in the original); no sound of its own
            // (0x4305f0 only redraws the radar picture)
            const uint8_t own_bit = static_cast<uint8_t>(1u << uside);
            if (ext == 0) {
                spawn_explosion(gd.special_indices.exp_crate_reveal, uside, crx << 16, cry << 16, gd,
                                (uside == ps) ? audio : nullptr);
                for (auto& tile : mission.tiles) {
                    tile.explored_mask |= own_bit;
                }
                if (uside == ps) {
                    for (auto& tile : mission.tiles) tile.shroud = 0;
                }
            } else {
                const int ox3 = (ext >> 5) & 7;
                const int oy3 = (ext >> 2) & 7;
                const int dx = ((ox3 & 4) ? (ox3 - 8) : ox3) * 4;
                const int dy = ((oy3 & 4) ? (oy3 - 8) : oy3) * 4;
                const int rtx = std::clamp(cr.tile_x + dx, 0, std::max(0, mission.width - 1));
                const int rty = std::clamp(cr.tile_y + dy, 0, std::max(0, mission.height - 1));
                reveal_shroud_circle_for(uside, rtx, rty, (ext & 3) + 4, gd);
            }
        } else if (cr.kind == 5) {  // type 3 reshroud (0x8d4ce0.c:105-117; [bridge] per-side masks instead of the local shroud)
            consume_crate();
            spawn_explosion(gd.special_indices.exp_crate_nomap, uside, crx << 16, cry << 16, gd,
                            (uside == ps) ? audio : nullptr);
            const uint8_t ubit = static_cast<uint8_t>(1u << uside);
            for (auto& tile : mission.tiles) {
                tile.explored_mask &= static_cast<uint8_t>(~ubit);
            }
            // 0x8e9200 -> 0x49f4d0(side): only the side's own buildings see again (0x44e330), not its units
            for (const auto& b : mission.buildings) {
                if (b.alive && (b.side & 7u) == uside && b.type < gd.buildings.size()) {
                    const auto& bt = gd.buildings[b.type];
                    reveal_44e330(uside, bt, b.tile_x, b.tile_y, gd);
                }
            }
            if (uside == ps) {
                rebuild_viewer_shroud();
            }
        } else if (cr.kind == 1) {  // type 4 unit / five infantry (0x8d4ce0.c:118-160, sim_rand 0x22e0 / 0x22eb)
            consume_crate();
            unit_crate_taken = true;                                  // .c:187 the only case that returns 1
            const uint8_t hid = mission.side_house[uside] & 7u;
            const int groups = std::max(1, static_cast<int>(gd.num_unit_groups));   // DAT_006d9b50
            // 0x46c570(group, 0): the side's version of a unit group
            auto roll = [&]() { return MissionState::resolve_unit_for_house(static_cast<uint8_t>(sim_rand() % static_cast<uint32_t>(groups)), hid, gd); };
            // 0x455870(side, type, x, y, x, y, 0, 0): exactly on the crate square, whatever stands there
            auto add = [&](int type) {
                if (type >= 0 && type < static_cast<int>(gd.units.size()))
                    origair::orig_455870_add_unit(*this, gd, uside, static_cast<uint8_t>(type), cr.tile_x, cr.tile_y, cr.tile_x, cr.tile_y, 0, 0);
            };
            auto is_inf = [&](int t) { return t >= 0 && t < static_cast<int>(gd.units.size()) && gd.units[t].is_infantry != 0; };
            if (ext == 0) {
                // .c:151-158: re-roll until the behaviour is none of 8..10 (frigate, ornithopter, Death Hand), 5, 2
                int picked = -1;
                for (int guard = 0; guard < 100000 && picked < 0; ++guard) {   // [guard] the original loops unbounded
                    const int cand = roll();
                    if (cand < 0 || cand >= static_cast<int>(gd.units.size())) continue;
                    const uint8_t beh = gd.units[cand].behavior;
                    if (static_cast<uint8_t>(beh - 8u) < 3u || beh == 5 || beh == 2) continue;
                    picked = cand;
                }
                add(picked);
                if (is_inf(picked)) {   // .c:160-170: four more, each re-rolled until it is infantry
                    for (int k = 0; k < 4; ++k) {
                        int inf_pick = -1;
                        for (int guard = 0; guard < 100000 && inf_pick < 0; ++guard) {
                            const int cand = roll();
                            if (is_inf(cand)) inf_pick = cand;
                        }
                        add(inf_pick);
                    }
                }
            } else {   // .c:172-185: a mission-set unit (bit 7: group of the side's house, bit 6: five infantry)
                int picked = static_cast<int>(ext & 0x3Fu);
                if ((ext & 0x80u) != 0) picked = MissionState::resolve_unit_for_house(static_cast<uint8_t>(picked), hid, gd);
                add(picked);
                if (is_inf(picked) && (ext & 0x40u) != 0) {
                    for (int k = 0; k < 4; ++k) add(picked);
                }
            }
            // .c:148-188: no sound and no message for a unit crate
        } else if (cr.kind == 3) {  // type 5 stealth / repair / upgrade (0x8d4ce0.c:161-282)
            // ext 0: mode 0 (stealth), range 2, effect DAT_006d6110, taken in any case; else bit 7 = effect,
            // bits 2-4 = mode (effect DAT_006d60f9[mode]), bits 0-1 = range (0: only the picking unit), bit 6 =
            // taken in any case. Every unit of the side's list in range (blockFrom within range) is affected.
            const uint8_t mode = (ext == 0) ? 0u : static_cast<uint8_t>((ext >> 2) & 7u);
            const int range = (ext == 0) ? 2 : static_cast<int>(ext & 3u);
            const bool show_fx = (ext == 0) || ((ext & 0x80u) != 0);
            const int fx = (ext == 0) ? static_cast<int>(static_cast<int8_t>(gd.special_indices.exp_crate_stealth))
                                      : static_cast<int>(static_cast<int8_t>(gd.special_indices.raw[0x21 + mode]));
            bool taken = (ext == 0) || ((ext & 0x40u) != 0);
            for (auto& f : mission.units) {
                if ((f.side & 7u) != uside || !(f.alive || origcombat::is_dying(f)) || f.type >= gd.units.size()) continue;
                const bool in_rng = (range == 0) ? (f.id == uid)
                                                 : (std::abs(static_cast<int>(f.bf_x) - cr.tile_x) <= range &&
                                                    std::abs(static_cast<int>(f.bf_y) - cr.tile_y) <= range);
                if (!in_rng) continue;
                const auto& fut = gd.units[f.type];
                const int32_t tmax = static_cast<int32_t>(fut.max_hp);
                if (mode == 0) {
                    if (fut.behavior == 4) {                          // .c:209-212 +0x29 = 0xa0
                        f.cloak_energy = 0xa0;
                        taken = true;
                    } else if (!origcombat::orig_49f5f0_is_cloaked(f)) {   // .c:213-220 +0x08 |= 0x10, +0x31 = 0
                        f.crate_stealthed = true;
                        f.uflags |= 0x10u;
                        f.stealth_fade_step = 0;
                        taken = true;
                    }
                } else if (mode == 1) {                               // .c:222-227
                    if (f.hp != tmax) { f.hp = tmax; taken = true; }
                } else if (mode == 2 || mode == 3) {                  // .c:228-249
                    if (f.hp != tmax) { f.hp = std::min(tmax, f.hp + ((mode == 2) ? tmax / 2 : tmax / 4)); taken = true; }
                } else if (mode == 4 && fut.raw[0xab] != 0) {         // .c:250-267
                    const uint8_t upg_t = fut.raw[0xac];
                    if (upg_t < gd.units.size()) {
                        const auto& nut = gd.units[upg_t];
                        f.hp = std::max<int32_t>(1, f.hp + static_cast<int32_t>(nut.max_hp) - tmax);
                        f.max_hp = nut.max_hp;
                        f.uflags = (f.uflags & ~fut.default_unit_flags) | nut.default_unit_flags;
                        f.type = upg_t;
                        f.move_speed_fp = nut.speed_fp;
                        taken = true;
                    }
                }
            }
            if (taken) {                                              // .c:273-282
                consume_crate();
                if (show_fx && fx >= 0) {
                    spawn_explosion(fx, uside, crx << 16, cry << 16, gd, (uside == ps) ? audio : nullptr);
                }
            }
        } else if (cr.kind == 6) {  // type 6 event (0x8d4ce0.c:283-292)
            consume_crate();
            // 0x8d4ce0.c:302-311: a Callable Block (0xe9) gets var0 = crate slot, var1 = side, var2 = the
            // unit's +0x8c and runs as a block (mode 1); any other event runs through 0x8e51e0.
            if (origevents::ev_type_of(*this, ext) == 0xe9) {
                origevents::orig_8e7700_var_set(*this, 0, static_cast<int32_t>(&cr - crates.data()));   // [bridge] list position = slot
                origevents::orig_8e7700_var_set(*this, 1, static_cast<int32_t>(uside));
                // [bridge] no unit (event 0x47): the original reads +0x8c of a null pointer; -1 here
                origevents::orig_8e7700_var_set(*this, 2, unit_idx >= 0 ? static_cast<int16_t>(mission.units[static_cast<size_t>(unit_idx)].obj_index) : -1);
                origevents::orig_8e7170_run_block(*this, gd, audio, ext, 1);
            } else {
                execute_mission_event(ext, gd, audio);
            }
        }
        (void)consumed_any;
        return unit_crate_taken;   // 0x8d4ce0 returns 1 only for a unit crate (MoveUnit then re-plans, .c:89-92)
    }
}


void GameWorld::step_enemy_ai(const GameData& gd, AudioEngine* audio) {
    // tick step 2 (0x449a7a -> 0x8d7600.c:418-430): DoAI 0x41b610 for the 8 CAI records in order
    // (orig_ai.cpp; it returns at once for a record whose +0x01 is clear).
    for (uint8_t s = 0; s < 8; ++s) origai::orig_41b610_do_ai(*this, gd, audio, s);
}


// Mission events and conditions: the original event system (src/game/orig_events.cpp).
// tick step 3 (0x449a8d -> 0x8e6290): win / lose caches 0x455290, then campaign conditions + events
// or the skirmish / multiplayer win-lose branch.
void GameWorld::step_mission_events(const GameData& gd, AudioEngine* audio) {
    origevents::orig_8e6290_step(*this, gd, audio);
}

// 0x8e51e0 for one event (crate type 6, 0x8d4ce0.c:310).
void GameWorld::execute_mission_event(size_t ev_idx, const GameData& gd, AudioEngine* audio) {
    origevents::orig_8e51e0_execute(*this, gd, audio, static_cast<int>(ev_idx));
}


void GameWorld::enqueue_order(const SimOrder& ord) {
    // 0x45b9b0: single player has one queue (index 0) sorted by +0x08 frame then +0x0c sequence (one counter
    // DAT_006b9210 for every side); the modern multiplayer layer keeps a per-side order within a frame
    const bool mp = is_multiplayer;
    auto it = std::upper_bound(pending_orders.begin(), pending_orders.end(), ord,
                               [mp](const SimOrder& a, const SimOrder& b) {
                                   if (a.exec_tick != b.exec_tick) return a.exec_tick < b.exec_tick;
                                   if (mp && a.side != b.side) return a.side < b.side;
                                   return a.order_seq < b.order_seq;
                               });
    pending_orders.insert(it, ord);
}

bool GameWorld::can_ally_with(uint8_t side_a, uint8_t side_b, const GameData& gd) const {
    // [test] only the self-tests call this; ProcessOrder's alliance case uses its own port (orig_orders.cpp 0x4553e0)
    const uint8_t sa = side_a & 7u;
    const uint8_t sb = side_b & 7u;
    if (sa == sb || sa >= 8u || sb >= 8u) return false;
    if (!side_is_human[sb] || side_is_spectator[sa] || side_is_spectator[sb]) return false;

    for (uint8_t x = 0; x < 8; ++x) {
        if (side_is_spectator[x] || !is_side_alive(x, gd)) continue;
        for (uint8_t y = x + 1; y < 8; ++y) {
            if (side_is_spectator[y] || !is_side_alive(y, gd)) continue;
            uint8_t d_xy = mission.diplomacy[x][y];
            uint8_t d_yx = mission.diplomacy[y][x];
            if ((x == sa && y == sb) || (x == sb && y == sa)) {
                d_xy = 0;
                d_yx = 0;
            }
            if (d_xy == 1 || d_yx == 1) return true;
        }
    }
    return false;
}

void GameWorld::apply_order(const SimOrder& ord, const GameData& gd, AudioEngine* audio) {
    // ProcessOrder 0x457810 (src/game/orig_orders.cpp): the same code for single player, multiplayer and
    // every side. It reads only the node (side, ids, targets), never the selection or player_side() (the
    // latter only for local voices / HUD text).
    origorders::orig_457810_process_order(*this, gd, audio, ord);
}

void GameWorld::submit_order(SimOrder ord) {
    if (order_sink) {          // multiplayer: LockstepSession::submit_local_order (same node, network latency)
        order_sink(ord);
        return;
    }
    // 0x45bf00 (single player: +0x0c = ++DAT_006b9210) -> 0x45b9b0 (+0x08 = DAT_004e3ae8 + tick, sorted by
    // +0x08 then +0x0c). Executed by ModelTick 0x44aca0 -> 0x45d230 -> 0x8fcb00 when +0x08 == tick.
    ord.side &= 7u;
    ord.exec_tick = tick + origorders::kSpOrderLatency;
    ord.order_seq = ++sp_order_seq;
    enqueue_order(ord);
}

void GameWorld::submit_ai_order(SimOrder ord) {
    // 0x45bf00 called by the CAI code. The AI runs on every peer, so in multiplayer its nodes are not sent
    // to the lockstep session: each peer queues the same node itself (same tick, same counter), with the
    // single-player latency (our multiplayer latency is the modern session's, not DAT_004e3ae8's).
    ord.side &= 7u;
    ord.exec_tick = tick + origorders::kSpOrderLatency;
    ord.order_seq = ++sp_order_seq;
    enqueue_order(ord);
}

bool GameWorld::verify_occupancy_invariants(const GameData& gd, std::string* err_out) const {
    auto fail = [&](const std::string& msg) -> bool {
        if (err_out) *err_out = msg;
        return false;
    };

    // 1. Westwood 0x44d1d0 (CheckAllMarkedTilesHaveBuildingOnThem) & 0x44d0e0 (CheckAllMarkedTilesHaveUnitOnThem)
    for (int ty = 0; ty < mission.height; ++ty) {
        for (int tx = 0; tx < mission.width; ++tx) {
            const auto& cell = mission.at(tx, ty);
            if (cell.occupied_building != 0) {
                const auto* b = find_building(cell.occupied_building);
                if (!b || !b->alive || b->type >= gd.buildings.size()) {
                    return fail("0x44d1d0: tile (" + std::to_string(tx) + "," + std::to_string(ty) +
                                ") marks dead/missing building id=" + std::to_string(cell.occupied_building));
                }
                const auto& bt = gd.buildings[b->type];
                const uint32_t block_mask = (bt.impassable_mask != 0) ? bt.impassable_mask : bt.placement_mask();
                const int dx = tx - b->tile_x;
                const int dy = ty - b->tile_y;
                if (bt.behavior == 15 || dx < 0 || dx >= 4 || dy < 0 || dy >= 4 ||
                    (block_mask & (1u << (dy * 4 + dx))) == 0u) {
                    return fail("0x44d1d0: tile (" + std::to_string(tx) + "," + std::to_string(ty) +
                                ") outside solid footprint of building id=" + std::to_string(b->id));
                }
            }
        }
    }

    // Verify all alive solid buildings mark their footprint tiles
    for (const auto& b : mission.buildings) {
        if (!b.alive || b.type >= gd.buildings.size()) continue;
        const auto& bt = gd.buildings[b.type];
        if (bt.behavior == 15) continue;
        const uint32_t block_mask = (bt.impassable_mask != 0) ? bt.impassable_mask : bt.placement_mask();
        for (int dy = 0; dy < 4; ++dy) {
            for (int dx = 0; dx < 4; ++dx) {
                if ((block_mask & (1u << (dy * 4 + dx))) == 0u) continue;
                const int tx = b.tile_x + dx;
                const int ty = b.tile_y + dy;
                if (mission.in_bounds(tx, ty) && mission.at(tx, ty).occupied_building == 0) {
                    return fail("0x44d1d0: alive building id=" + std::to_string(b.id) +
                                " not marking tile (" + std::to_string(tx) + "," + std::to_string(ty) + ")");
                }
            }
        }
    }

    // 2. 0x44d250 (CheckAllUnitsAreMarkingTiles) on the original tile word: every ground unit on the map
    // marks its blockFrom or blockTo square (0x8 vehicle, 0x20 << slot infantry)
    for (const auto& u : mission.units) {
        // air (0x40), carried (0x100), entering a building (0x400000, unmarked by 0x44e120) mark nothing
        if (!u.alive || u.airlifted || (u.uflags & 0x400140u) != 0 || u.type >= gd.units.size()) continue;
        const auto& ut = gd.units[u.type];
        if (ut.behavior == 5 || ut.behavior == 2 || ut.behavior == 8 || ut.behavior == 9 || ut.behavior == 10) continue;
        const uint32_t need = ut.is_infantry ? 0x3e0u : 0x8u;
        const bool from_ok = mission.in_bounds(u.bf_x, u.bf_y) && (mission.at(u.bf_x, u.bf_y).oflags & need) != 0;
        const bool to_ok = mission.in_bounds(u.bt_x, u.bt_y) && (mission.at(u.bt_x, u.bt_y).oflags & need) != 0;
        if (!from_ok && !to_ok) {
            return fail("0x44d250: unit id=" + std::to_string(u.id) + " not marking (" + std::to_string(u.bf_x) + "," +
                        std::to_string(u.bf_y) + ")");
        }
    }
    return true;
}

namespace {

constexpr std::array<uint32_t, 256> make_ieee_crc32_table() {
    std::array<uint32_t, 256> t{};
    for (uint32_t i = 0; i < 256u; ++i) {
        uint32_t c = i;
        for (int k = 0; k < 8; ++k) {
            c = (c >> 1) ^ ((c & 1u) ? 0xEDB88320u : 0u);
        }
        t[i] = c;
    }
    return t;
}

constexpr std::array<uint32_t, 256> kSyncCrc32Lut = make_ieee_crc32_table();

inline uint32_t crc32_mix_u32(uint32_t crc, uint32_t v) {
    crc = (crc >> 8) ^ kSyncCrc32Lut[(crc ^ (v & 0xFFu)) & 0xFFu];
    crc = (crc >> 8) ^ kSyncCrc32Lut[(crc ^ ((v >> 8) & 0xFFu)) & 0xFFu];
    crc = (crc >> 8) ^ kSyncCrc32Lut[(crc ^ ((v >> 16) & 0xFFu)) & 0xFFu];
    crc = (crc >> 8) ^ kSyncCrc32Lut[(crc ^ ((v >> 24) & 0xFFu)) & 0xFFu];
    return crc;
}

}  // namespace

uint32_t GameWorld::compute_sync_crc32() const {
    // [modern] MP desync check: IEEE CRC-32 (0xEDB88320) over the authoritative simulation state
    // (units incl. aircraft, buildings, projectiles, crates, spice_blooms, economy/queues, diplomacy,
    // terrain spice/damage/craters/concrete/explored_mask, and sim_seed), strictly excluding
    // local-viewer UI state (.selected, .control_group, mission.player_side, tile.shroud)
    uint32_t crc = 0xFFFFFFFFu;

    crc = crc32_mix_u32(crc, tick);
    crc = crc32_mix_u32(crc, sim_seed);
    crc = crc32_mix_u32(crc, static_cast<uint32_t>(crate_spawn_timer));
    // In multiplayer, outcome is viewer-relative (Victory vs Defeat on match end), so hash only the symmetric match-ended bit
    const uint32_t outcome_bits = is_multiplayer
                                      ? ((outcome != MissionOutcome::Playing) ? 1u : 0u)
                                      : static_cast<uint32_t>(outcome);
    crc = crc32_mix_u32(crc, static_cast<uint32_t>(next_elimination_rank) |
                             (static_cast<uint32_t>(match_ended_draw ? 1u : 0u) << 8) |
                             (outcome_bits << 16));
    crc = crc32_mix_u32(crc, static_cast<uint32_t>(mission.mission_timer));
    crc = crc32_mix_u32(crc, static_cast<uint32_t>(screen_shake_ticks));
    crc = crc32_mix_u32(crc, static_cast<uint32_t>(shroud_counter));
    for (uint8_t sp : side_present) crc = crc32_mix_u32(crc, sp);   // CSide +0x24250
    for (const auto& ec : economy) crc = crc32_mix_u32(crc, static_cast<uint32_t>(ec.storage));   // +0x24258  // drives sim_rand draws (0x446690)
    for (int s = 0; s < 8; ++s) crc = crc32_mix_u32(crc, elim_rank[static_cast<size_t>(s)]);   // DAT_00797b70 (9c)
    crc = crc32_mix_u32(crc, elim_counter);
    for (int s = 0; s < 8; ++s) {  // object index pool (CUnit +0x8c), orig_move.cpp
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(static_cast<uint16_t>(obj_fresh_top[s])) |
                                 (static_cast<uint32_t>(obj_freed[s].size()) << 16));
        for (uint16_t v : obj_freed[s]) crc = crc32_mix_u32(crc, v);
    }

    for (const auto& u : mission.units) {
        if (!u.alive) continue;
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.id));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.st) | (static_cast<uint32_t>(u.prev_st) << 8) |
                                 (static_cast<uint32_t>(u.wait78) << 16));
        crc = crc32_mix_u32(crc, u.uflags ^ (static_cast<uint32_t>(u.path_val76) << 8) ^ u.f1e ^ (u.f19 << 1));
        // original movement core (orig_move.cpp)
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.dest_x) | (static_cast<uint32_t>(u.dest_y) << 8) |
                                 (static_cast<uint32_t>(u.bf_x) << 16) | (static_cast<uint32_t>(u.bf_y) << 24));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.bt_x) | (static_cast<uint32_t>(u.bt_y) << 8) |
                                 (static_cast<uint32_t>(u.path_len74) << 16) | (static_cast<uint32_t>(u.flag7a) << 24));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.dpx_fp));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.dpy_fp));
        for (int k = 0; k < 12; ++k) {
            crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.route_x[k]) | (static_cast<uint32_t>(u.route_y[k]) << 8));
        }
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(static_cast<uint16_t>(u.repair_pad5a)) |
                                 (static_cast<uint32_t>(u.obj_index) << 16));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.obj_pool_side));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.bridge_order) |
                                 (static_cast<uint32_t>(static_cast<uint8_t>(u.bridge_goal_x)) << 8) |
                                 (static_cast<uint32_t>(static_cast<uint8_t>(u.bridge_goal_y)) << 16) |
                                 (static_cast<uint32_t>(u.move_to_slot) << 24));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.move_speed_fp) ^
                                 (static_cast<uint32_t>(static_cast<uint16_t>(u.move_half_steps)) << 16));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.side) |
                                 (static_cast<uint32_t>(u.type) << 8) |
                                 (static_cast<uint32_t>(u.facing) << 16) |
                                 (static_cast<uint32_t>(u.order) << 24));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.turret_facing) |
                                 (static_cast<uint32_t>(u.sub_slot) << 8) |
                                 (static_cast<uint32_t>(u.route_mode) << 16) |
                                 (static_cast<uint32_t>(u.airlifted ? 1u : 0u) << 24));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.x_fp));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.y_fp));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.hp));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.spice_carried) |
                                 (static_cast<uint32_t>(static_cast<uint16_t>(u.move_steps)) << 16));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(static_cast<uint16_t>(u.move_goal_tx)) |
                                 (static_cast<uint32_t>(static_cast<uint16_t>(u.move_goal_ty)) << 16));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.repath_wait_ticks) |
                                 (static_cast<uint32_t>(u.group28) << 8) |
                                 (static_cast<uint32_t>(u.ticks_since_attacked) << 16) |
                                 (static_cast<uint32_t>(u.stationary_ticks) << 24));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.last_attacker_id));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.last_attacker_side) |
                                 (static_cast<uint32_t>(u.ai_engaged ? 1u : 0u) << 8) |
                                 (static_cast<uint32_t>(u.ai_protection_active ? 1u : 0u) << 9) |
                                 (static_cast<uint32_t>(u.saboteur_cloaked ? 1u : 0u) << 10) |
                                 (static_cast<uint32_t>(u.crate_stealthed ? 1u : 0u) << 11) |
                                 (static_cast<uint32_t>(u.prone ? 1u : 0u) << 12) |
                                 (static_cast<uint32_t>(u.manual_hold ? 1u : 0u) << 13) |
                                 (static_cast<uint32_t>(u.turning_in_place ? 1u : 0u) << 14) |
                                 (static_cast<uint32_t>(u.deploy_pending ? 1u : 0u) << 15) |
                                 (static_cast<uint32_t>(u.tag) << 16));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.target_entity_id));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.fire_cooldown) |
                                 (static_cast<uint32_t>(u.cloak_energy & 0xFFFF) << 16));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(static_cast<uint16_t>(u.move_from_tx)) |
                                 (static_cast<uint32_t>(static_cast<uint16_t>(u.move_from_ty)) << 16));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(static_cast<uint16_t>(u.move_to_tx)) |
                                 (static_cast<uint32_t>(static_cast<uint16_t>(u.move_to_ty)) << 16));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.guard_x_fp));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.guard_y_fp));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.deviate_timer));
        // aircraft / worm fields (orig_air.cpp, roadmap 6c)
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.z_fp));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.carry_state26) | (static_cast<uint32_t>(u.move_speed_fp) << 8));
        // original combat fields (orig_combat.cpp)
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.fired_ago) | (static_cast<uint32_t>(u.stealth_fade_step) << 8) |
                                 (static_cast<uint32_t>(u.idle_turret_goal) << 16) |
                                 (static_cast<uint32_t>(u.smoke_timer) << 24));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.original_side) | (static_cast<uint32_t>(u.target_is_air ? 1u : 0u) << 8));
        // remaining ground states (orig_states.cpp)
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.f25) | (static_cast<uint32_t>(u.f29) << 8) |
                                 (static_cast<uint32_t>(u.inf_act20) << 16) | (static_cast<uint32_t>(u.f1e) << 24));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.ref58) | (static_cast<uint32_t>(u.st) << 16) |
                                 (static_cast<uint32_t>(u.prev_st) << 24));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.uflags));
    }
    for (const auto& u : mission.units) {
        // KillUnit'ed units in state 0x11 (they keep tile marks and their object index)
        if (!origcombat::is_dying(u)) continue;
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.id) ^ (static_cast<uint32_t>(u.corpse2f) << 24));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(u.obj_index) | (static_cast<uint32_t>(u.obj_pool_side) << 16));
    }

    for (const auto& b : mission.buildings) {
        if (!b.alive) continue;
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(b.id));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(b.side) |
                                 (static_cast<uint32_t>(b.type) << 8) |
                                 (static_cast<uint32_t>(b.upgrade_level) << 16) |
                                 (static_cast<uint32_t>((b.repairing ? 1u : 0u) | (b.is_primary ? 2u : 0u) |
                                                        (b.degrades_no_concrete ? 4u : 0u) |
                                                        (b.was_captured ? 8u : 0u) |
                                                        (b.manual_target_is_bldg ? 16u : 0u) |
                                                        (b.being_entered ? 32u : 0u)) << 24));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(b.tile_x & 0xFFFF) |
                                 (static_cast<uint32_t>(b.tile_y & 0xFFFF) << 16));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(b.hp));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(b.fire_cooldown));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(b.manual_target_id));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(b.obj_index) | (static_cast<uint32_t>(b.obj_pool_side) << 16) |
                                 (static_cast<uint32_t>(b.manual_target_is_air ? 1u : 0u) << 24) |
                                 (static_cast<uint32_t>(b.turret_turn_cd) << 25));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(b.turret_facing) |
                                 (static_cast<uint32_t>(b.burn_timer) << 8) |
                                 (static_cast<uint32_t>(static_cast<uint16_t>(b.build_anim_frame)) << 16));
        // roadmap 6d: CBuilding +0x30 / +0x28 / +0x3e / +0x3f / +0x3b / +0x41 / +0x40 / +0x4c
        crc = crc32_mix_u32(crc, b.bflags);
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(b.bst) | (static_cast<uint32_t>(b.anim3e) << 8) |
                                 (static_cast<uint32_t>(b.anim3f) << 16) | (static_cast<uint32_t>(b.death3b) << 24));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(b.age41) | (static_cast<uint32_t>(b.seller40) << 8) |
                                 (static_cast<uint32_t>(b.emitter_mask) << 16) | (b.orig_init ? 0x1000000u : 0u));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(b.sq14x) | (static_cast<uint32_t>(b.sq14y) << 8));   // +0x14 / +0x15
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(b.atk50));                    // +0x50 / +0x52 (roadmap 8b)
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(b.atk52_id));
    }
    for (int s = 0; s < 8; ++s) {
        for (int32_t id : economy[s].primary_bldg_id) crc = crc32_mix_u32(crc, static_cast<uint32_t>(id));   // +0x26098..
    }

    for (const auto& p : projectiles) {
        if (!p.alive) continue;
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(p.x_fp));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(p.y_fp));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(p.z_fp));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(p.vx_fp));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(p.vy_fp));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(p.vz_fp));
        crc = crc32_mix_u32(crc, p.flags);
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(p.shooter_entity_id));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(p.weapon_id) |
                                 (static_cast<uint32_t>(p.side) << 8) |
                                 (static_cast<uint32_t>(p.ticks_left & 0xFFFF) << 16));
    }

    for (const auto& c : crates) {
        if (!c.alive) continue;
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(c.tile_x & 0xFFFF) |
                                 (static_cast<uint32_t>(c.tile_y & 0xFFFF) << 16));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(c.kind) |
                                 (static_cast<uint32_t>(c.ext_data) << 8) |
                                 (static_cast<uint32_t>(c.image) << 13) |
                                 (static_cast<uint32_t>(c.timer & 0xFFFF) << 16));
    }

    for (const auto& bl : spice_blooms) {
        if (!bl.alive) continue;
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(bl.tile_x & 0xFFFF) |
                                 (static_cast<uint32_t>(bl.tile_y & 0xFFFF) << 16));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(bl.stage) |
                                 (static_cast<uint32_t>(bl.respawns) << 8) |
                                 (static_cast<uint32_t>(bl.timer & 0xFFFF) << 16));
    }

    for (int s = 0; s < 8; ++s) {
        const auto& ec = economy[s];
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(ec.cash));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(ec.cash_drip));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(ec.spice));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(ec.spice_drip));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(ec.total_harvested));
        // production records (orig_production.cpp): building slot +0x2651c and the 10 unit slots +0x26530
        auto mix_q = [&](const ProductionQueue& pq) {
            crc = crc32_mix_u32(crc, static_cast<uint32_t>(pq.building_type));
            crc = crc32_mix_u32(crc, (static_cast<uint32_t>(pq.progress) & 0xffffu) |
                                     ((static_cast<uint32_t>(pq.prev_progress) & 0xffffu) << 16));
            crc = crc32_mix_u32(crc, pq.paid_f32);
            crc = crc32_mix_u32(crc, static_cast<uint32_t>(pq.cost_paid));
            crc = crc32_mix_u32(crc, (pq.paused ? 1u : 0u) | (pq.ai_dispatched ? 2u : 0u));
        };
        mix_q(ec.bldg_queue);
        for (const auto& uq : ec.unit_queues) mix_q(uq);
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(ec.upgrade_cost_paid));
        crc = crc32_mix_u32(crc, ec.upgrade_paid_f32);
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(ec.upgrade_prev_progress));
        for (int g = 0; g < 24; g += 4) {
            crc = crc32_mix_u32(crc, static_cast<uint32_t>(ec.group_upgrade_level[g]) |
                                     (static_cast<uint32_t>(ec.group_upgrade_level[g + 1]) << 8) |
                                     (static_cast<uint32_t>(ec.group_upgrade_level[g + 2]) << 16) |
                                     (static_cast<uint32_t>(ec.group_upgrade_level[g + 3]) << 24));
        }
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(ec.upgrade_bldg_id));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(ec.upgrading_group));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(ec.base_rect_262e8[0]) | (static_cast<uint32_t>(ec.base_rect_262e8[1]) << 8) |
                                 (static_cast<uint32_t>(ec.base_rect_262e8[2]) << 16) | (static_cast<uint32_t>(ec.base_rect_262e8[3]) << 24));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(ec.bldg_list_n));
        for (int i = 0; i < ec.bldg_list_n && i < 60; ++i) crc = crc32_mix_u32(crc, static_cast<uint32_t>(ec.bldg_list[i]));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(ec.unit_list_n));
        for (int i = 0; i < ec.unit_list_n && i < 60; ++i) crc = crc32_mix_u32(crc, static_cast<uint32_t>(ec.unit_list[i]));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(ec.upgrade_progress) |
                                 (static_cast<uint32_t>(ec.upgrade_paused ? 1u : 0u) << 24) |
                                 (static_cast<uint32_t>(ec.berserk ? 1u : 0u) << 25));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(ec.starport_basket_cost));
        for (const int32_t v : ec.starport_stock) crc = crc32_mix_u32(crc, static_cast<uint32_t>(v));   // +0x24358
        // carryall queue +0x2660c and delivery records +0x262ec (orig_air.cpp, roadmap 6c)
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(ec.carryall_slots) | (static_cast<uint32_t>(ec.carryall_live) << 8) |
                                 (static_cast<uint32_t>(ec.carryalls_free) << 16) |
                                 (static_cast<uint32_t>(ec.frigate_inbound) << 24));
        for (const auto& q : ec.carryall_queue) {
            crc = crc32_mix_u32(crc, static_cast<uint32_t>(q.from_x) | (static_cast<uint32_t>(q.from_y) << 8) |
                                     (static_cast<uint32_t>(q.to_x) << 16) | (static_cast<uint32_t>(q.to_y) << 24));
            crc = crc32_mix_u32(crc, static_cast<uint32_t>(q.status) | (static_cast<uint32_t>(q.prio) << 8) |
                                     (static_cast<uint32_t>(q.unit_index) << 16));
            crc = crc32_mix_u32(crc, static_cast<uint32_t>(q.carryall_index) | (q.state << 16));
            crc = crc32_mix_u32(crc, q.wait);
        }
        for (const auto& r : ec.deliveries) {
            crc = crc32_mix_u32(crc, static_cast<uint32_t>(r.x) | (static_cast<uint32_t>(r.y) << 8) |
                                     (static_cast<uint32_t>(r.launched) << 16) | (static_cast<uint32_t>(r.active) << 24));
            crc = crc32_mix_u32(crc, r.due);
            crc = crc32_mix_u32(crc, static_cast<uint32_t>(r.mode) | (static_cast<uint32_t>(r.deploy) << 8) |
                                     (static_cast<uint32_t>(r.tag) << 16));
            for (size_t i = 0; i < r.units.size(); i += 4) {
                crc = crc32_mix_u32(crc, static_cast<uint32_t>(r.units[i]) | (static_cast<uint32_t>(r.units[i + 1]) << 8) |
                                         (static_cast<uint32_t>(r.units[i + 2]) << 16) |
                                         (static_cast<uint32_t>(r.units[i + 3]) << 24));
            }
        }
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(ec.ai_attack_timer));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(ec.ai_build_timer));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(ec.ai_ready_blocked_checks));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(ec.starport_purchase_lock) |
                                 (static_cast<uint32_t>(ec.bldg_place_pending) << 8));
    }
    // CAI records (orig_ai.cpp), except +0x1d40 (0x41cc20 keeps the local client's enemy selection there)
    for (const auto& a : cai) {
        for (size_t o = 0; o + 4 <= OrigAI::kSize; o += 4) {
            if (o == origai::off::kSelected) continue;
            crc = crc32_mix_u32(crc, a.u32(o));
        }
    }

    uint32_t side_flags = 0;
    for (int a = 0; a < 8; ++a) {
        if (side_defeated[a]) side_flags |= (1u << a);
        if (draw_proposed[a]) side_flags |= (1u << (a + 8));
        uint32_t row = 0;
        for (int b = 0; b < 8; ++b) row |= (static_cast<uint32_t>(mission.diplomacy[a][b] & 3u) << (b * 2));
        crc = crc32_mix_u32(crc, row);
    }
    crc = crc32_mix_u32(crc, side_flags);

    // Authoritative terrain state: spice_level, has_concrete, concrete_owner (bits 17..19), crater_idx, tile_damage, and per-side explored_mask
    const MapTile* tp = mission.tiles.data();
    const size_t n_tiles = mission.tiles.size();
    for (size_t i = 0; i < n_tiles; ++i) {
        const MapTile& tl = tp[i];
        const uint32_t packed = static_cast<uint32_t>(tl.spice_level & 0x0Fu) |
                                (tl.has_concrete ? 0x10u : 0u) |
                                (((tl.flags >> 17) & 0x7u) << 5) |
                                (static_cast<uint32_t>(static_cast<uint8_t>(tl.crater_idx)) << 8) |
                                (static_cast<uint32_t>(tl.tile_damage) << 16) |
                                (static_cast<uint32_t>(tl.explored_mask) << 24);
        crc = crc32_mix_u32(crc, packed);
        crc = crc32_mix_u32(crc, tl.oflags);  // original CTile flags (orig_map.cpp)
    }
    for (const auto& r : orig_unit_regs) {
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(r.id));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(r.mode) | (static_cast<uint32_t>(r.side) << 8) |
                                 (static_cast<uint32_t>(r.fslot) << 16) | (static_cast<uint32_t>(r.tslot) << 24));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(static_cast<uint16_t>(r.fx)) |
                                 (static_cast<uint32_t>(static_cast<uint16_t>(r.fy)) << 16));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(static_cast<uint16_t>(r.tx)) |
                                 (static_cast<uint32_t>(static_cast<uint16_t>(r.ty)) << 16));
    }
    for (const auto& r : orig_bldg_regs) {
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(r.id));
        crc = crc32_mix_u32(crc, static_cast<uint32_t>(r.type) | (static_cast<uint32_t>(r.side) << 8) |
                                 (static_cast<uint32_t>(static_cast<uint8_t>(r.x)) << 16) |
                                 (static_cast<uint32_t>(static_cast<uint8_t>(r.y)) << 24));
    }

    crc = crc32_mix_u32(crc, origevents::sync_crc(*this));   // event system state (orig_events.cpp)

    return crc ^ 0xFFFFFFFFu;
}

uint16_t GameWorld::compute_sync_checksum() const {
    const uint32_t crc = compute_sync_crc32();
    return static_cast<uint16_t>((crc >> 16) ^ (crc & 0xFFFFu));
}

}  // namespace d2k
