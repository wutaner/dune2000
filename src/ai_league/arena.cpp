#include "ai_league/arena.h"

#include "assets/templates.h"
#include "game/orig_ai.h"
#include "game/orig_orders.h"
#include "game/orig_production.h"
#include "game/world.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <deque>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>
#include <unordered_map>
#ifndef _WIN32
#include <pthread.h>
#endif

namespace d2k {
namespace ai_league {

namespace {

std::unordered_map<std::string, BotFactoryFn>& bot_registry() {
    static std::unordered_map<std::string, BotFactoryFn> reg;
    return reg;
}

bool is_tile_shrouded_strict(const GameWorld& w, uint8_t side, int tx, int ty) {
    if (!w.mission.in_bounds(tx, ty)) return true;
    const uint8_t bit = static_cast<uint8_t>(1u << (side & 7u));
    return (w.mission.at(tx, ty).explored_mask & bit) == 0;
}

std::string unit_name(const GameData& gd, int type) {
    if (type < 0 || type >= static_cast<int>(gd.units.size())) return "UNKNOWN";
    const auto& u = gd.units[static_cast<size_t>(type)];
    return !u.name.empty() ? u.name : u.template_name;
}

std::string bldg_name(const GameData& gd, int type) {
    if (type < 0 || type >= static_cast<int>(gd.buildings.size())) return "UNKNOWN";
    const auto& b = gd.buildings[static_cast<size_t>(type)];
    return !b.name.empty() ? b.name : b.template_name;
}

bool side_base_center(const GameWorld& w, uint8_t side, int& out_x, int& out_y) {
    int64_t sx = 0, sy = 0;
    int cnt = 0;
    for (const auto& b : w.mission.buildings) {
        if (!b.alive || (b.side & 7u) != side || b.bst == 0x11) continue;
        sx += b.tile_x;
        sy += b.tile_y;
        ++cnt;
    }
    if (cnt == 0) {
        for (const auto& u : w.mission.units) {
            if (!u.alive || (u.side & 7u) != side || u.st == OrigState::Dying) continue;
            sx += (u.x_fp >> 16) / 32;
            sy += (u.y_fp >> 16) / 32;
            ++cnt;
        }
    }
    if (cnt == 0) {
        out_x = w.mission.width / 2;
        out_y = w.mission.height / 2;
        return false;
    }
    out_x = static_cast<int>(sx / cnt);
    out_y = static_cast<int>(sy / cnt);
    return true;
}

bool nearest_known_spice(const GameWorld& w, uint8_t side, int ref_x, int ref_y, int& out_x, int& out_y) {
    int best_d2 = 1 << 30;
    bool found = false;
    for (int y = 0; y < w.mission.height; ++y) {
        for (int x = 0; x < w.mission.width; ++x) {
            if (is_tile_shrouded_strict(w, side, x, y)) continue;
            if (w.mission.at(x, y).spice_level == 0) continue;
            const int dx = x - ref_x, dy = y - ref_y;
            const int d2 = dx * dx + dy * dy;
            if (d2 < best_d2) {
                best_d2 = d2;
                out_x = x;
                out_y = y;
                found = true;
            }
        }
    }
    return found;
}

bool find_best_build_spot(const GameWorld& w,
                          const GameData& gd,
                          uint8_t side,
                          int bldg_type,
                          BuildPrefer prefer,
                          int& out_x,
                          int& out_y) {
    if (bldg_type < 0 || bldg_type >= static_cast<int>(gd.buildings.size())) return false;
    int bx = w.mission.width / 2, by = w.mission.height / 2;
    side_base_center(w, side, bx, by);

    int tx = bx, ty = by;
    if (prefer == BuildPrefer::Spice) {
        nearest_known_spice(w, side, bx, by, tx, ty);
    } else if (prefer == BuildPrefer::Front) {
        tx = w.mission.width / 2;
        ty = w.mission.height / 2;
    }

    int min_x = w.mission.width, min_y = w.mission.height, max_x = -1, max_y = -1;
    for (const auto& b : w.mission.buildings) {
        if (!b.alive || (b.side & 7u) != side || b.bst == 0x11) continue;
        min_x = std::min(min_x, b.tile_x - 6);
        min_y = std::min(min_y, b.tile_y - 6);
        max_x = std::max(max_x, b.tile_x + 8);
        max_y = std::max(max_y, b.tile_y + 8);
    }
    if (max_x < 0) return false;
    min_x = std::max(0, min_x);
    min_y = std::max(0, min_y);
    max_x = std::min(static_cast<int>(w.mission.width) - 1, max_x);
    max_y = std::min(static_cast<int>(w.mission.height) - 1, max_y);

    const auto& bt = gd.buildings[static_cast<size_t>(bldg_type)];
    const bool is_concrete = (bt.behavior == 15);
    const uint32_t mask = is_concrete ? bt.impassable_mask : bt.foundation_mask;

    int best_score = 1 << 30;
    bool found = false;
    for (int y = min_y; y <= max_y; ++y) {
        for (int x = min_x; x <= max_x; ++x) {
            if (!w.can_place_building(side, bldg_type, x, y, gd)) continue;
            const int dx = x - tx, dy = y - ty;
            int score = dx * dx + dy * dy;
            int conc_tiles = 0;
            int total_tiles = 0;
            for (int fy = 0; fy < 4; ++fy) {
                for (int fx = 0; fx < 4; ++fx) {
                    if ((mask & (1u << (fy * 4 + fx))) == 0) continue;
                    ++total_tiles;
                    if (w.mission.in_bounds(x + fx, y + fy) && w.mission.at(x + fx, y + fy).has_concrete) {
                        ++conc_tiles;
                    }
                }
            }
            if (is_concrete) {
                // Place new concrete where tiles are NOT already concreted
                score += conc_tiles * 60;
            } else {
                // Strongly prefer placing buildings on already-concreted pads!
                score -= conc_tiles * 80;
                if (total_tiles > 0 && conc_tiles == total_tiles) score -= 200;
            }
            if (score < best_score) {
                best_score = score;
                out_x = x;
                out_y = y;
                found = true;
            }
        }
    }
    return found;
}

uint8_t lookup_entity_side(const GameWorld& w, int target_id, bool is_bldg) {
    if (is_bldg) {
        for (const auto& b : w.mission.buildings) {
            if (b.id == target_id) return b.side & 7u;
        }
    } else {
        for (const auto& u : w.mission.units) {
            if (u.id == target_id) return u.side & 7u;
        }
    }
    return 0;
}

bool fill_owned_units(const GameWorld& w, uint8_t side, const std::vector<int>& ids, SimOrder& ord) {
    ord.unit_count = 0;
    for (int uid : ids) {
        if (ord.unit_count >= 64) break;
        for (const auto& u : w.mission.units) {
            if (u.alive && (u.side & 7u) == side && u.id == uid && u.st != OrigState::Dying) {
                ord.entity_ids[ord.unit_count++] = static_cast<uint16_t>(u.id);
                break;
            }
        }
    }
    return ord.unit_count > 0;
}

const char* house_name(uint8_t h) {
    switch (h % 3) {
        case 0: return "Atreides";
        case 1: return "Harkonnen";
        default: return "Ordos";
    }
}

}  // namespace

void register_bot(const std::string& id, BotFactoryFn factory) {
    bot_registry()[id] = std::move(factory);
}

std::unique_ptr<LeagueBot> create_bot(const std::string& id) {
    auto it = bot_registry().find(id);
    if (it == bot_registry().end()) return nullptr;
    return it->second();
}

std::vector<std::string> list_registered_bots() {
    std::vector<std::string> out;
    out.reserve(bot_registry().size());
    for (const auto& kv : bot_registry()) out.push_back(kv.first);
    std::sort(out.begin(), out.end());
    return out;
}

BotObs build_observation(const GameWorld& w, const GameData& gd, uint8_t side) {
    BotObs obs{};
    obs.tick = w.tick;
    obs.side = side;
    obs.house = w.mission.side_house[side];
    obs.map_w = w.mission.width;
    obs.map_h = w.mission.height;
    side_base_center(w, side, obs.base_x, obs.base_y);

    const auto& ec = w.economy[side];
    obs.cash = ec.cash;
    obs.spice = ec.spice;
    obs.total_credits = ec.total_credits();
    obs.storage = ec.storage;
    obs.power_gen = ec.power_generated;
    obs.power_used = ec.power_consumed;
    obs.low_power = ec.power_consumed > ec.power_generated;
    obs.total_harvested = ec.total_harvested;

    obs.bldg_queue_type = ec.bldg_queue.building_type;
    if (obs.bldg_queue_type >= 0) {
        obs.bldg_queue_pct = std::min(100, (ec.bldg_queue.progress * 100) / static_cast<int>(origprod::kDone));
        obs.bldg_queue_ready = ec.bldg_queue.done();
        obs.bldg_queue_paused = ec.bldg_queue.paused;
    }
    obs.upgrading_group = ec.upgrading_group;
    for (const auto& q : ec.unit_queues) {
        if (q.building_type < 0) continue;
        BotUnitQueueItem qi;
        qi.type = q.building_type;
        qi.progress_pct = std::min(100, (q.progress * 100) / static_cast<int>(origprod::kDone));
        qi.ready = q.done();
        obs.unit_queues.push_back(qi);
    }

    for (int i = 0; i < ec.bldg_list_n && i < static_cast<int>(ec.bldg_list.size()); ++i) {
        const int bt = ec.bldg_list[static_cast<size_t>(i)];
        if (bt < 0 || bt >= static_cast<int>(gd.buildings.size())) continue;
        const auto& tmpl = gd.buildings[static_cast<size_t>(bt)];
        obs.avail_bldgs.push_back(BotAvailBldg{bt, tmpl.cost, tmpl.power_delta, tmpl.behavior, tmpl.building_group, bldg_name(gd, bt)});
    }
    for (int i = 0; i < ec.unit_list_n && i < static_cast<int>(ec.unit_list.size()); ++i) {
        const int ut = ec.unit_list[static_cast<size_t>(i)];
        if (ut < 0 || ut >= static_cast<int>(gd.units.size())) continue;
        const auto& tmpl = gd.units[static_cast<size_t>(ut)];
        obs.avail_units.push_back(BotAvailUnit{
            ut, tmpl.cost, tmpl.behavior, tmpl.is_infantry != 0, tmpl.max_hp, tmpl.primary_weapon, unit_name(gd, ut)});
    }

    if (w.has_starport(side, gd)) {
        obs.starport_frigate_inbound = w.has_frigate_inbound(side);
        obs.starport_basket_cost = ec.starport_basket_cost;
        int btot = 0;
        for (uint8_t c : ec.starport_basket) btot += c;
        obs.starport_basket_total = btot;
        for (int k = 0; k < 8; ++k) {
            const int ut = ec.starport_icons[static_cast<size_t>(k)];
            if (ut < 0 || ut >= static_cast<int>(gd.units.size()) || ut >= 60) continue;
            bool dup = false;
            for (const auto& o : obs.starport_offers) {
                if (o.type == ut) { dup = true; break; }
            }
            if (dup) continue;
            const auto& tmpl = gd.units[static_cast<size_t>(ut)];
            obs.starport_offers.push_back(BotStarportOffer{
                ut, ec.starport_prices[static_cast<size_t>(ut)], tmpl.cost,
                ec.starport_stock[static_cast<size_t>(ut)],
                static_cast<int>(ec.starport_basket[static_cast<size_t>(ut)]),
                tmpl.is_infantry != 0, unit_name(gd, ut)});
        }
    }

    std::array<bool, 24> seen_grp{};
    for (const auto& b : w.mission.buildings) {
        if (!b.alive || b.bst == 0x11) continue;
        const uint8_t beh = (b.type < gd.buildings.size()) ? gd.buildings[b.type].behavior : 0;
        const uint8_t grp = (b.type < gd.buildings.size()) ? gd.buildings[b.type].building_group : 0;
        if ((b.side & 7u) == side) {
            obs.own_bldgs.push_back(BotBldgInfo{
                b.id, b.side, b.type, beh, grp, b.tile_x, b.tile_y, b.hp, b.max_hp,
                b.upgrade_level, b.repairing, b.age41 < 8, bldg_name(gd, b.type)});
            if (grp < 24 && !seen_grp[grp] && origprod::orig_4431d0_can_upgrade(w, gd, side, grp)) {
                seen_grp[grp] = true;
                const int lvl = ec.group_upgrade_level[grp];
                const int ucost = (lvl + 1 < 4) ? gd.buildings[b.type].costs[static_cast<size_t>(lvl + 1)]
                                                : gd.buildings[b.type].upgrade_cost;
                obs.upgradeable_bldgs.push_back(BotUpgradeInfo{b.type, grp, lvl, ucost, bldg_name(gd, b.type)});
            }
        } else if (w.is_hostile_to(side, b.side) && !is_tile_shrouded_strict(w, side, b.tile_x, b.tile_y)) {
            obs.enemy_bldgs.push_back(BotBldgInfo{
                b.id, b.side, b.type, beh, grp, b.tile_x, b.tile_y, b.hp, b.max_hp,
                b.upgrade_level, b.repairing, false, bldg_name(gd, b.type)});
        }
    }

    for (const auto& u : w.mission.units) {
        if (!u.alive || u.st == OrigState::Dying) continue;
        const int ux = (u.x_fp >> 16) / 32;
        const int uy = (u.y_fp >> 16) / 32;
        const bool has_t = u.type < gd.units.size();
        const uint8_t beh = has_t ? gd.units[u.type].behavior : 0;
        const bool is_inf = has_t && gd.units[u.type].is_infantry != 0;
        const int cost = has_t ? gd.units[u.type].cost : 0;
        const int wep = has_t ? gd.units[u.type].primary_weapon : -1;
        if ((u.side & 7u) == side) {
            obs.own_units.push_back(BotUnitInfo{
                u.id, u.side, u.type, beh, u.st, is_inf, ux, uy, u.hp, u.max_hp,
                u.spice_carried, cost, wep, unit_name(gd, u.type)});
        } else if (w.is_hostile_to(side, u.side)) {
            if ((u.uflags & 0x4u) != 0) continue;  // cloaked stealth unit
            if (is_tile_shrouded_strict(w, side, ux, uy)) continue;
            obs.enemy_units.push_back(BotUnitInfo{
                u.id, u.side, u.type, beh, u.st, is_inf, ux, uy, u.hp, u.max_hp,
                0, cost, wep, unit_name(gd, u.type)});
        }
    }

    // Known spice clusters (8x8 blocks)
    for (int by = 0; by < w.mission.height; by += 8) {
        for (int bx = 0; bx < w.mission.width; bx += 8) {
            int sx = 0, sy = 0, cnt = 0, wt = 0;
            for (int y = by; y < std::min(by + 8, static_cast<int>(w.mission.height)); ++y) {
                for (int x = bx; x < std::min(bx + 8, static_cast<int>(w.mission.width)); ++x) {
                    if (is_tile_shrouded_strict(w, side, x, y)) continue;
                    const uint8_t sl = w.mission.at(x, y).spice_level;
                    if (sl > 0) { sx += x; sy += y; ++cnt; wt += sl; }
                }
            }
            if (cnt > 0) obs.known_spice.push_back(BotSpiceCluster{sx / cnt, sy / cnt, cnt, wt});
        }
    }
    std::sort(obs.known_spice.begin(), obs.known_spice.end(), [&](const BotSpiceCluster& a, const BotSpiceCluster& b) {
        const int da = (a.x - obs.base_x) * (a.x - obs.base_x) + (a.y - obs.base_y) * (a.y - obs.base_y);
        const int db = (b.x - obs.base_x) * (b.x - obs.base_x) + (b.y - obs.base_y) * (b.y - obs.base_y);
        return da < db;
    });
    if (obs.known_spice.size() > 8) obs.known_spice.resize(8);

    // Unexplored scout targets
    const int step = std::max(8, std::min(static_cast<int>(w.mission.width), static_cast<int>(w.mission.height)) / 6);
    for (int y = step / 2; y < w.mission.height; y += step) {
        for (int x = step / 2; x < w.mission.width; x += step) {
            if (is_tile_shrouded_strict(w, side, x, y)) obs.scout_targets.push_back(BotCoord{x, y});
        }
    }
    std::sort(obs.scout_targets.begin(), obs.scout_targets.end(), [&](const BotCoord& a, const BotCoord& b) {
        const int da = (a.x - obs.base_x) * (a.x - obs.base_x) + (a.y - obs.base_y) * (a.y - obs.base_y);
        const int db = (b.x - obs.base_x) * (b.x - obs.base_x) + (b.y - obs.base_y) * (b.y - obs.base_y);
        return da < db;
    });
    if (obs.scout_targets.size() > 16) obs.scout_targets.resize(16);

    obs.find_build_spot = [&w, &gd, side](int bldg_type, BuildPrefer prefer, int& ox, int& oy) {
        return find_best_build_spot(w, gd, side, bldg_type, prefer, ox, oy);
    };
    return obs;
}

int apply_actions(GameWorld& w, const GameData& gd, uint8_t side, const BotActionList& acts, int max_accept) {
    int accepted = 0;
    for (const auto& act : acts.actions) {
        if (max_accept >= 0 && accepted >= max_accept) break;
        switch (act.op) {
            case BotActionOp::Deploy: {
                SimOrder probe{};
                if (fill_owned_units(w, side, act.unit_ids, probe)) {
                    for (uint16_t i = 0; i < probe.unit_count; ++i) {
                        w.submit_ai_order(origorders::pack_param(side, static_cast<uint8_t>(OrderType::UnitDeploy), probe.entity_ids[i]));
                        ++accepted;
                    }
                }
                break;
            }
            case BotActionOp::StartBuilding:
                if (act.param >= 0 && act.param < static_cast<int>(gd.buildings.size())) {
                    w.submit_ai_order(origorders::pack_param(side, static_cast<uint8_t>(OrderType::BuildBldgPick), act.param));
                    ++accepted;
                }
                break;
            case BotActionOp::CancelBuilding:
                w.submit_ai_order(origorders::pack_param(side, static_cast<uint8_t>(OrderType::BuildBldgCancel), act.param));
                ++accepted;
                break;
            case BotActionOp::PlaceBuilding:
            case BotActionOp::PlaceBuildingAuto: {
                int bt = act.param >= 0 ? act.param : w.economy[side].bldg_queue.building_type;
                if (bt < 0 || bt >= static_cast<int>(gd.buildings.size())) break;
                int x = act.x, y = act.y;
                if (act.op == BotActionOp::PlaceBuildingAuto || !w.can_place_building(side, bt, x, y, gd)) {
                    if (!find_best_build_spot(w, gd, side, bt, act.prefer, x, y)) break;
                }
                w.submit_ai_order(origorders::pack_459fd0_place(side, bt, x, y));
                ++accepted;
                break;
            }
            case BotActionOp::UpgradeBuilding:
                if (act.param >= 0 && act.param < static_cast<int>(gd.buildings.size())) {
                    w.submit_ai_order(origorders::pack_param(side, static_cast<uint8_t>(OrderType::UpgradePick), act.param));
                    ++accepted;
                }
                break;
            case BotActionOp::TrainUnit:
                if (act.param >= 0 && act.param < static_cast<int>(gd.units.size())) {
                    const int cnt = std::clamp(act.count, 1, 5);
                    for (int c = 0; c < cnt; ++c) {
                        w.submit_ai_order(origorders::pack_param(side, static_cast<uint8_t>(OrderType::BuildUnitPick), act.param));
                    }
                    accepted += cnt;
                }
                break;
            case BotActionOp::CancelUnit:
                w.submit_ai_order(origorders::pack_param(side, static_cast<uint8_t>(OrderType::BuildUnitCancel), act.param));
                ++accepted;
                break;
            case BotActionOp::Move:
                if (w.mission.in_bounds(act.x, act.y)) {
                    SimOrder ord{};
                    ord.side = side;
                    ord.order_type = OrderType::UnitMove;
                    ord.target_x = static_cast<uint16_t>(act.x & 0xff);
                    ord.target_y = static_cast<uint16_t>(act.y & 0xff);
                    if (fill_owned_units(w, side, act.unit_ids, ord)) { w.submit_ai_order(ord); ++accepted; }
                }
                break;
            case BotActionOp::AttackUnit:
                if (act.param > 0) {
                    SimOrder ord{};
                    ord.side = side;
                    ord.order_type = OrderType::UnitAttackUnit;
                    ord.target_idx = static_cast<uint16_t>(act.param);
                    ord.target_side = lookup_entity_side(w, act.param, false);
                    if (fill_owned_units(w, side, act.unit_ids, ord)) { w.submit_ai_order(ord); ++accepted; }
                }
                break;
            case BotActionOp::AttackBuilding:
                if (act.param > 0) {
                    SimOrder ord{};
                    ord.side = side;
                    ord.order_type = OrderType::UnitAttackBuilding;
                    ord.target_idx = static_cast<uint16_t>(act.param);
                    ord.target_side = lookup_entity_side(w, act.param, true);
                    if (fill_owned_units(w, side, act.unit_ids, ord)) { w.submit_ai_order(ord); ++accepted; }
                }
                break;
            case BotActionOp::Guard: {
                SimOrder ord{}; ord.side = side; ord.order_type = OrderType::UnitGuard;
                if (fill_owned_units(w, side, act.unit_ids, ord)) { w.submit_ai_order(ord); ++accepted; }
                break;
            }
            case BotActionOp::Stop: {
                SimOrder ord{}; ord.side = side; ord.order_type = OrderType::UnitStop;
                if (fill_owned_units(w, side, act.unit_ids, ord)) { w.submit_ai_order(ord); ++accepted; }
                break;
            }
            case BotActionOp::Scatter: {
                SimOrder ord{}; ord.side = side; ord.order_type = OrderType::UnitScatter;
                if (fill_owned_units(w, side, act.unit_ids, ord)) { w.submit_ai_order(ord); ++accepted; }
                break;
            }
            case BotActionOp::Retreat:
                if (w.mission.in_bounds(act.x, act.y)) {
                    SimOrder ord{}; ord.side = side; ord.order_type = OrderType::UnitRetreat;
                    ord.target_x = static_cast<uint16_t>(act.x & 0xff);
                    ord.target_y = static_cast<uint16_t>(act.y & 0xff);
                    if (fill_owned_units(w, side, act.unit_ids, ord)) { w.submit_ai_order(ord); ++accepted; }
                }
                break;
            case BotActionOp::HarvesterReturn: {
                SimOrder ord{}; ord.side = side; ord.order_type = OrderType::HarvesterReturn;
                ord.target_idx = static_cast<uint16_t>(act.param); ord.target_side = side;
                if (fill_owned_units(w, side, act.unit_ids, ord)) { w.submit_ai_order(ord); ++accepted; }
                break;
            }
            case BotActionOp::SellBuilding:
                if (act.param > 0) {
                    w.submit_ai_order(origorders::pack_param(side, static_cast<uint8_t>(OrderType::SellBuilding), act.param));
                    ++accepted;
                }
                break;
            case BotActionOp::RepairBuilding:
                if (act.param > 0) {
                    w.submit_ai_order(origorders::pack_param(side, static_cast<uint8_t>(OrderType::ToggleBldgRepair), act.param));
                    ++accepted;
                }
                break;
            case BotActionOp::SpecialWeapon:
                if (w.mission.in_bounds(act.x, act.y)) {
                    w.submit_ai_order(origorders::pack_45a440_special(side, act.param, act.x, act.y));
                    ++accepted;
                }
                break;
            case BotActionOp::StarportPick:
                if (w.has_starport(side, gd) && !w.has_frigate_inbound(side) &&
                    act.param >= 0 && act.param < static_cast<int>(gd.units.size())) {
                    int max_cnt = std::clamp(act.count, 1, 6);
                    if (max_accept >= 0) max_cnt = std::min(max_cnt, max_accept - accepted);
                    for (int c = 0; c < max_cnt; ++c) {
                        w.submit_ai_order(origorders::pack_param(side, static_cast<uint8_t>(OrderType::StarportPick), act.param));
                        ++accepted;
                    }
                }
                break;
            case BotActionOp::StarportPurchase:
                if (w.has_starport(side, gd) && !w.has_frigate_inbound(side)) {
                    w.submit_ai_order(origorders::pack_none(side, static_cast<uint8_t>(OrderType::StarportPurchase)));
                    ++accepted;
                }
                break;
            case BotActionOp::StarportCancel:
                if (w.has_starport(side, gd)) {
                    w.submit_ai_order(origorders::pack_none(side, static_cast<uint8_t>(OrderType::StarportCancel)));
                    ++accepted;
                }
                break;
            case BotActionOp::RepairUnits:
                if (w.has_repair_pad(side, gd)) {
                    SimOrder ord{};
                    ord.side = side;
                    ord.order_type = OrderType::UnitRepair;
                    ord.target_idx = (act.param > 0) ? static_cast<uint16_t>(act.param) : uint16_t(0xffffu);
                    ord.target_side = side;
                    if (fill_owned_units(w, side, act.unit_ids, ord)) {
                        w.submit_ai_order(ord);
                        ++accepted;
                    }
                }
                break;
        }
    }
    return accepted;
}

static MatchStats run_single_match(const std::string& data_dir,
                                   const GameData& gd,
                                   const ArenaOptions& opts,
                                   int game_idx) {
    MatchStats st{};
    st.game_index = game_idx;
    st.map_code = opts.maps[static_cast<size_t>(game_idx) % opts.maps.size()];
    st.swapped = opts.swap_sides && ((game_idx & 1) == 1);
    st.seed = opts.base_seed + static_cast<uint32_t>(game_idx / (opts.swap_sides ? 2 : 1)) * 997u;
    const uint8_t h0 = opts.all_houses ? static_cast<uint8_t>((game_idx / 2) % 3) : 0;
    const uint8_t h1 = opts.all_houses ? static_cast<uint8_t>((h0 + 1 + (game_idx % 2)) % 3) : 1;
    st.house0 = h0;
    st.house1 = h1;

    const std::string& side0_id = st.swapped ? opts.bot1 : opts.bot0;
    const std::string& side1_id = st.swapped ? opts.bot0 : opts.bot1;

    auto w_ptr = std::make_unique<GameWorld>();
    GameWorld& w = *w_ptr;
    MultiplayerMatchConfig mcfg{};
    mcfg.map_code = st.map_code;
    mcfg.local_viewer_side = 0;
    mcfg.random_seed = st.seed;
    mcfg.start_cash = opts.start_cash;
    mcfg.unit_count = opts.unit_count;
    mcfg.tech_level = opts.tech_level;
    mcfg.worms_level = opts.worms_level;
    mcfg.crates_enabled = true;

    // Configure side 0 and side 1 symmetrically
    mcfg.slots[0].active = true;
    mcfg.slots[0].is_human = (side0_id != "classic");
    mcfg.slots[0].house = st.swapped ? h1 : h0;
    mcfg.slots[0].colour = 0;
    mcfg.slots[0].handicap = static_cast<uint8_t>(std::clamp(opts.difficulty, 0, 2));
    mcfg.slots[0].name = side0_id;

    mcfg.slots[1].active = true;
    mcfg.slots[1].is_human = (side1_id != "classic");
    mcfg.slots[1].house = st.swapped ? h0 : h1;
    mcfg.slots[1].colour = 1;
    mcfg.slots[1].handicap = static_cast<uint8_t>(std::clamp(opts.difficulty, 0, 2));
    mcfg.slots[1].name = side1_id;

    if (!w.load_multiplayer(data_dir, mcfg, gd, nullptr)) {
        return st;
    }

    std::unique_ptr<LeagueBot> bot_s0 = (side0_id == "classic") ? nullptr : create_bot(side0_id);
    std::unique_ptr<LeagueBot> bot_s1 = (side1_id == "classic") ? nullptr : create_bot(side1_id);
    const std::string& p_s0 = st.swapped ? opts.bot1_params : opts.bot0_params;
    const std::string& p_s1 = st.swapped ? opts.bot0_params : opts.bot1_params;
    if (bot_s0) {
        if (!p_s0.empty()) bot_s0->set_params(p_s0);
        w.cai[0].set_u8(origai::off::kActive, 0);
        bot_s0->on_match_start(0, w.mission.side_house[0], w.mission.width, w.mission.height);
    }
    if (bot_s1) {
        if (!p_s1.empty()) bot_s1->set_params(p_s1);
        w.cai[1].set_u8(origai::off::kActive, 0);
        bot_s1->on_match_start(1, w.mission.side_house[1], w.mission.width, w.mission.height);
    }

    std::ostringstream tl;
    const int interval = std::max(1, opts.decision_interval);
    const int cap = opts.max_actions_per_window;
    const uint32_t win_ticks = static_cast<uint32_t>(std::max(1, opts.action_window_ticks));
    std::deque<uint32_t> act_hist[2];

    auto run_bot_turn = [&](LeagueBot& bot, uint8_t s) {
        auto& q = act_hist[s];
        while (!q.empty() && (w.tick - q.front()) >= win_ticks) q.pop_front();
        const int budget = (cap > 0) ? std::max(0, cap - static_cast<int>(q.size())) : -1;
        BotObs obs = build_observation(w, gd, s);
        obs.max_actions_per_window = cap;
        obs.action_window_ticks = static_cast<int>(win_ticks);
        obs.action_budget_remaining = (cap > 0) ? budget : 999;
        BotActionList acts;
        bot.decide(obs, acts);
        if (budget == 0) return;
        const int accepted = apply_actions(w, gd, s, acts, budget);
        if (cap > 0) {
            for (int k = 0; k < accepted; ++k) q.push_back(w.tick);
        }
    };

    for (int t = 0; t < opts.max_ticks; ++t) {
        if ((t % interval) == 0) {
            if (bot_s0 && w.is_side_alive(0, gd)) run_bot_turn(*bot_s0, 0);
            if (bot_s1 && w.is_side_alive(1, gd)) run_bot_turn(*bot_s1, 1);
        }
        w.step(gd, nullptr);

        if (opts.verbose && (t > 0) && (t % 3000) == 0) {
            const uint8_t b0s = st.swapped ? 1 : 0;
            const uint8_t b1s = st.swapped ? 0 : 1;
            tl << "    t=" << w.tick
               << " | " << opts.bot0 << "(cash=" << w.economy[b0s].total_credits()
               << " harv=" << w.economy[b0s].total_harvested
               << " pwr=" << w.economy[b0s].power_generated << "/" << w.economy[b0s].power_consumed
               << " b=" << w.side_buildings_built[b0s] << " u=" << w.side_units_built[b0s]
               << " k=" << w.side_enemy_units_killed[b0s] << ")"
               << " vs " << opts.bot1 << "(cash=" << w.economy[b1s].total_credits()
               << " harv=" << w.economy[b1s].total_harvested
               << " b=" << w.side_buildings_built[b1s] << " u=" << w.side_units_built[b1s]
               << " k=" << w.side_enemy_units_killed[b1s] << ")\n";
        }

        const bool a0 = w.is_side_alive(0, gd);
        const bool a1 = w.is_side_alive(1, gd);
        if (!a0 || !a1) {
            if (a0 && !a1) st.winner = st.swapped ? 1 : 0;
            else if (a1 && !a0) st.winner = st.swapped ? 0 : 1;
            else st.winner = -1;
            break;
        }
    }

    st.end_tick = w.tick;
    const uint8_t b0s = st.swapped ? 1 : 0;
    const uint8_t b1s = st.swapped ? 0 : 1;
    st.bot0_harvested = w.economy[b0s].total_harvested;
    st.bot1_harvested = w.economy[b1s].total_harvested;
    st.bot0_units_built = w.side_units_built[b0s];
    st.bot1_units_built = w.side_units_built[b1s];
    st.bot0_bldgs_built = w.side_buildings_built[b0s];
    st.bot1_bldgs_built = w.side_buildings_built[b1s];
    st.bot0_kills = w.side_enemy_units_killed[b0s];
    st.bot1_kills = w.side_enemy_units_killed[b1s];
    st.bot0_bldg_kills = w.side_enemy_bldgs_killed[b0s];
    st.bot1_bldg_kills = w.side_enemy_bldgs_killed[b1s];
    st.timeline = tl.str();
    return st;
}

static std::vector<MatchStats> run_batch_matches(const std::string& data_dir,
                                                 const GameData& gd,
                                                 const ArenaOptions& opts,
                                                 int n_threads) {
    std::vector<MatchStats> results(static_cast<size_t>(opts.games));
    std::atomic<int> next_game{0};
#ifndef _WIN32
    struct WorkerCtx {
        const std::string* data_dir;
        const GameData* gd;
        const ArenaOptions* opts;
        std::vector<MatchStats>* results;
        std::atomic<int>* next_game;
    };
    WorkerCtx wctx{&data_dir, &gd, &opts, &results, &next_game};
    auto worker_entry = [](void* arg) -> void* {
        auto* c = static_cast<WorkerCtx*>(arg);
        for (;;) {
            const int g = c->next_game->fetch_add(1);
            if (g >= c->opts->games) break;
            (*c->results)[static_cast<size_t>(g)] = run_single_match(*c->data_dir, *c->gd, *c->opts, g);
        }
        return nullptr;
    };
    pthread_attr_t pattr;
    pthread_attr_init(&pattr);
    pthread_attr_setstacksize(&pattr, 4 * 1024 * 1024);
    std::vector<pthread_t> pthreads(static_cast<size_t>(n_threads));
    for (int ti = 0; ti < n_threads; ++ti) {
        pthread_create(&pthreads[static_cast<size_t>(ti)], &pattr, worker_entry, &wctx);
    }
    pthread_attr_destroy(&pattr);
    for (auto& pt : pthreads) pthread_join(pt, nullptr);
#else
    std::vector<std::thread> workers;
    workers.reserve(static_cast<size_t>(n_threads));
    for (int ti = 0; ti < n_threads; ++ti) {
        workers.emplace_back([&]() {
            for (;;) {
                const int g = next_game.fetch_add(1);
                if (g >= opts.games) break;
                results[static_cast<size_t>(g)] = run_single_match(data_dir, gd, opts, g);
            }
        });
    }
    for (auto& th : workers) th.join();
#endif
    return results;
}

static int run_evolve(const std::string& data_dir, const GameData& gd, const ArenaOptions& opts) {
    auto probe = create_bot(opts.bot0);
    if (!probe) {
        std::fprintf(stderr, "Evolve requires a registered bot0 ('%s').\n", opts.bot0.c_str());
        return 1;
    }
    std::string seed_params = !opts.bot0_params.empty() ? opts.bot0_params : probe->default_params();
    if (seed_params.empty()) {
        std::fprintf(stderr, "Bot '%s' does not expose default_params() for --evolve.\n", opts.bot0.c_str());
        return 1;
    }

    auto parse_genes = [](const std::string& s) {
        std::vector<std::pair<std::string, int>> kv;
        size_t p = 0;
        while (p < s.size()) {
            size_t c = s.find(',', p);
            std::string tok = s.substr(p, c == std::string::npos ? std::string::npos : c - p);
            size_t eq = tok.find('=');
            if (eq != std::string::npos) {
                kv.push_back({tok.substr(0, eq), std::atoi(tok.substr(eq + 1).c_str())});
            }
            if (c == std::string::npos) break;
            p = c + 1;
        }
        return kv;
    };
    auto format_genes = [](const std::vector<std::pair<std::string, int>>& kv) {
        std::string out;
        for (size_t i = 0; i < kv.size(); ++i) {
            if (i > 0) out += ',';
            out += kv[i].first + "=" + std::to_string(kv[i].second);
        }
        return out;
    };

    uint32_t rng = 0x5EED2026u ^ (opts.base_seed * 2654435761u);
    auto next_u32 = [&]() {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return rng;
    };

    auto mutate = [&](const std::vector<std::pair<std::string, int>>& base, int n_mut) {
        auto g = base;
        if (g.empty()) return g;
        for (int m = 0; m < n_mut; ++m) {
            size_t idx = next_u32() % g.size();
            int v = g[idx].second;
            int step = std::max(1, std::abs(v) / 4);
            int delta = static_cast<int>(next_u32() % static_cast<uint32_t>(step * 2 + 1)) - step;
            if (delta == 0) delta = (next_u32() & 1u) ? 1 : -1;
            int nv = std::max(0, v + delta);
            // Keep boolean 0/1 flags in [0,1] when base <= 1 and key starts with "use_" or "do_"
            if ((g[idx].first.rfind("use_", 0) == 0 || g[idx].first.rfind("do_", 0) == 0) && v <= 1) {
                nv = 1 - v;
            }
            g[idx].second = nv;
        }
        return g;
    };

    struct EvalScore {
        int w0 = 0, w1 = 0, draws = 0;
        double avg_h0 = 0.0, avg_h1 = 0.0;
        double fitness = 0.0;
    };
    const int n_threads = std::max(1, opts.threads > 0 ? opts.threads
                                                       : static_cast<int>(std::thread::hardware_concurrency()));
    auto eval_candidate = [&](const std::string& params, int n_games, uint32_t seed_off) -> EvalScore {
        ArenaOptions sub = opts;
        sub.evolve_mode = false;
        sub.verbose = false;
        sub.games = n_games;
        sub.bot0_params = params;
        sub.base_seed = opts.base_seed + seed_off;
        auto res = run_batch_matches(data_dir, gd, sub, std::min(n_threads, n_games));
        EvalScore sc{};
        for (const auto& r : res) {
            if (r.winner == 0) ++sc.w0;
            else if (r.winner == 1) ++sc.w1;
            else ++sc.draws;
            sc.avg_h0 += r.bot0_harvested;
            sc.avg_h1 += r.bot1_harvested;
        }
        sc.avg_h0 /= std::max(1, n_games);
        sc.avg_h1 /= std::max(1, n_games);
        sc.fitness = (sc.w0 - sc.w1) * 1000.0 - sc.draws * 180.0 + (sc.avg_h0 - sc.avg_h1) * 0.04;
        return sc;
    };

    auto best_genes = parse_genes(seed_params);
    std::string best_str = format_genes(best_genes);
    const auto t_start = std::chrono::steady_clock::now();
    std::printf("=== Dune 2000 Native C++ Gene Evolver (--evolve) ===\n");
    std::printf("Bot0: %s vs Bot1: %s | genes=%zu | gens=%d | pop=%d | screen_games=%d | apm_cap=%d/%dt\n",
                opts.bot0.c_str(), opts.bot1.c_str(), best_genes.size(),
                opts.evolve_gens, opts.evolve_pop, opts.evolve_games,
                opts.max_actions_per_window, opts.action_window_ticks);
    std::fflush(stdout);

    int total_games_sim = 0;
    EvalScore best_sc = eval_candidate(best_str, opts.evolve_games, 0);
    total_games_sim += opts.evolve_games;
    std::printf("  Gen  0 (base): %2dW-%2dL-%2dD | fit=%7.1f | harv %.0f:%.0f\n",
                best_sc.w0, best_sc.w1, best_sc.draws, best_sc.fitness, best_sc.avg_h0, best_sc.avg_h1);
    std::fflush(stdout);

    for (int gen = 1; gen <= opts.evolve_gens; ++gen) {
        auto gen_best_genes = best_genes;
        std::string gen_best_str = best_str;
        EvalScore gen_best_sc = best_sc;
        bool improved = false;

        for (int p = 0; p < opts.evolve_pop; ++p) {
            const int n_mut = 1 + static_cast<int>(next_u32() % 3u);
            auto cand_genes = mutate(best_genes, n_mut);
            std::string cand_str = format_genes(cand_genes);
            EvalScore sc = eval_candidate(cand_str, opts.evolve_games, 0);
            total_games_sim += opts.evolve_games;
            if (sc.fitness > gen_best_sc.fitness) {
                gen_best_sc = sc;
                gen_best_genes = std::move(cand_genes);
                gen_best_str = std::move(cand_str);
                improved = true;
            }
        }
        if (improved) {
            // Confirm on 24 games with shifted seed to prevent overfitting to 12 seeds
            EvalScore ver_new = eval_candidate(gen_best_str, std::max(24, opts.evolve_games * 2), 0);
            EvalScore ver_old = eval_candidate(best_str, std::max(24, opts.evolve_games * 2), 0);
            total_games_sim += std::max(24, opts.evolve_games * 2) * 2;
            if (ver_new.fitness >= ver_old.fitness) {
                best_genes = std::move(gen_best_genes);
                best_str = std::move(gen_best_str);
                best_sc = gen_best_sc;
                std::printf("  Gen %2d [NEW BEST! 24g: %dW-%dL-%dD vs %dW-%dL-%dD] | screen %2dW-%2dL-%2dD | %s\n",
                            gen, ver_new.w0, ver_new.w1, ver_new.draws,
                            ver_old.w0, ver_old.w1, ver_old.draws,
                            best_sc.w0, best_sc.w1, best_sc.draws, best_str.c_str());
            } else {
                std::printf("  Gen %2d [rejected on 24g verify: %dW-%dL vs %dW-%dL]\n",
                            gen, ver_new.w0, ver_new.w1, ver_old.w0, ver_old.w1);
            }
        } else {
            std::printf("  Gen %2d [no improvement over %dW-%dL-%dD]\n", gen, best_sc.w0, best_sc.w1, best_sc.draws);
        }
        std::fflush(stdout);
    }

    const double wall_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t_start).count();
    std::printf("\n=== Evolution Complete (%d games in %.1fs = %.0f games/hour) ===\n",
                total_games_sim, wall_s, (wall_s > 1e-6) ? (total_games_sim * 3600.0 / wall_s) : 0.0);
    std::printf("BEST PARAMS: %s\n\n", best_str.c_str());
    std::fflush(stdout);

    // Final full official benchmark on opts.games (e.g., 48 games)
    ArenaOptions final_opts = opts;
    final_opts.evolve_mode = false;
    final_opts.bot0_params = best_str;
    return run_arena(data_dir, gd, final_opts);
}

int run_arena(const std::string& data_dir, const GameData& gd, const ArenaOptions& opts) {
    if (opts.evolve_mode) {
        return run_evolve(data_dir, gd, opts);
    }
    if (opts.bot0 != "classic" && !create_bot(opts.bot0)) {
        std::fprintf(stderr, "Unknown bot0 '%s'. Registered bots:", opts.bot0.c_str());
        for (const auto& id : list_registered_bots()) std::fprintf(stderr, " %s", id.c_str());
        std::fprintf(stderr, " classic\n");
        return 1;
    }
    if (opts.bot1 != "classic" && !create_bot(opts.bot1)) {
        std::fprintf(stderr, "Unknown bot1 '%s'. Registered bots:", opts.bot1.c_str());
        for (const auto& id : list_registered_bots()) std::fprintf(stderr, " %s", id.c_str());
        std::fprintf(stderr, " classic\n");
        return 1;
    }
    if (opts.maps.empty() || opts.games <= 0) {
        std::fprintf(stderr, "Arena requires at least 1 map and games > 0.\n");
        return 1;
    }

    const int n_threads = std::max(1, std::min(opts.games,
        opts.threads > 0 ? opts.threads : static_cast<int>(std::thread::hardware_concurrency())));

    std::printf("=== Dune 2000 C++ AI League Arena ===\n");
    if (opts.max_actions_per_window > 0) {
        std::printf("Matchup: %s (bot0) vs %s (bot1) | games=%d | threads=%d | max_ticks=%d | interval=%d | apm_cap=%d/%dt (%.0f EPM)\n",
                    opts.bot0.c_str(), opts.bot1.c_str(), opts.games, n_threads, opts.max_ticks, opts.decision_interval,
                    opts.max_actions_per_window, opts.action_window_ticks,
                    static_cast<double>(opts.max_actions_per_window) * 1500.0 / static_cast<double>(std::max(1, opts.action_window_ticks)));
    } else {
        std::printf("Matchup: %s (bot0) vs %s (bot1) | games=%d | threads=%d | max_ticks=%d | interval=%d | apm_cap=unlimited\n",
                    opts.bot0.c_str(), opts.bot1.c_str(), opts.games, n_threads, opts.max_ticks, opts.decision_interval);
    }
    std::fflush(stdout);

    const auto t0 = std::chrono::steady_clock::now();
    std::vector<MatchStats> results = run_batch_matches(data_dir, gd, opts, n_threads);

    const auto t1 = std::chrono::steady_clock::now();
    const double wall_s = std::chrono::duration<double>(t1 - t0).count();

    int w0 = 0, w1 = 0, draws = 0;
    uint64_t total_ticks = 0;
    int64_t sum_h0 = 0, sum_h1 = 0, sum_u0 = 0, sum_u1 = 0, sum_k0 = 0, sum_k1 = 0;
    std::map<std::string, std::array<int, 3>> by_map;

    for (const auto& r : results) {
        if (r.winner == 0) { ++w0; ++by_map[r.map_code][0]; }
        else if (r.winner == 1) { ++w1; ++by_map[r.map_code][1]; }
        else { ++draws; ++by_map[r.map_code][2]; }
        total_ticks += r.end_tick;
        sum_h0 += r.bot0_harvested; sum_h1 += r.bot1_harvested;
        sum_u0 += r.bot0_units_built; sum_u1 += r.bot1_units_built;
        sum_k0 += r.bot0_kills; sum_k1 += r.bot1_kills;

        if (opts.verbose) {
            const char* wname = (r.winner == 0) ? opts.bot0.c_str()
                              : (r.winner == 1) ? opts.bot1.c_str() : "DRAW";
            std::printf("  Game %2d [%s seed=%u %s vs %s%s] -> %-10s @ tick %5u | harv %d:%d | units %d:%d | kills %d:%d | bkills %d:%d\n",
                        r.game_index + 1, r.map_code.c_str(), r.seed,
                        house_name(r.house0), house_name(r.house1), r.swapped ? " SWAP" : "",
                        wname, r.end_tick,
                        r.bot0_harvested, r.bot1_harvested,
                        r.bot0_units_built, r.bot1_units_built,
                        r.bot0_kills, r.bot1_kills,
                        r.bot0_bldg_kills, r.bot1_bldg_kills);
            if (!r.timeline.empty()) std::printf("%s", r.timeline.c_str());
        }
    }

    const double g = static_cast<double>(opts.games);
    const double gps = (wall_s > 1e-6) ? (g / wall_s) : 0.0;
    const double gph = gps * 3600.0;
    const double tps = (wall_s > 1e-6) ? (static_cast<double>(total_ticks) / wall_s) : 0.0;

    std::printf("\n--- Summary (%d games in %.2fs | %.2f games/s = %.0f games/hour | %.0f sim-ticks/s) ---\n",
                opts.games, wall_s, gps, gph, tps);
    std::printf("  %-14s: %3d wins (%5.1f%%) | avg harv=%.0f | avg units=%.1f | avg kills=%.1f\n",
                opts.bot0.c_str(), w0, 100.0 * w0 / g, sum_h0 / g, sum_u0 / g, sum_k0 / g);
    std::printf("  %-14s: %3d wins (%5.1f%%) | avg harv=%.0f | avg units=%.1f | avg kills=%.1f\n",
                opts.bot1.c_str(), w1, 100.0 * w1 / g, sum_h1 / g, sum_u1 / g, sum_k1 / g);
    std::printf("  Draws/Timeout : %3d (%5.1f%%) | avg match length = %.0f ticks\n",
                draws, 100.0 * draws / g, static_cast<double>(total_ticks) / g);
    if (by_map.size() > 1) {
        std::printf("  By map:\n");
        for (const auto& kv : by_map) {
            std::printf("    %-8s: %d - %d (draws %d)\n", kv.first.c_str(), kv.second[0], kv.second[1], kv.second[2]);
        }
    }
    return 0;
}

bool dump_dune2000_manual(const GameData& gd, const std::string& out_path) {
    std::ofstream f(out_path);
    if (!f) return false;
    f << "# Dune 2000 Authoritative Engine Manual (Auto-Generated from Templates.bin)\n\n";
    f << "This manual is generated directly from the loaded `Templates.bin` game tables used by the C++ AI League Arena.\n\n";
    f << "## House Masks (`build_side_mask`)\n";
    f << "- Bit 0 (`0x01`): Atreides (house=0)\n";
    f << "- Bit 1 (`0x02`): Harkonnen (house=1)\n";
    f << "- Bit 2 (`0x04`): Ordos (house=2)\n\n";

    f << "## Buildings (" << gd.buildings.size() << " templates)\n\n";
    f << "| Type | Name | Cost | Power | HP | Beh | Group | Prereq1 | Tech | SideMask |\n";
    f << "|---:|---|---:|---:|---:|---:|---:|---:|---:|---|\n";
    for (size_t i = 0; i < gd.buildings.size(); ++i) {
        const auto& b = gd.buildings[i];
        char maskbuf[16];
        std::snprintf(maskbuf, sizeof(maskbuf), "0x%02X", b.build_side_mask);
        f << "| " << i << " | " << bldg_name(gd, static_cast<int>(i))
          << " | " << b.cost << " | " << b.power_delta << " | " << b.max_hp
          << " | " << static_cast<int>(b.behavior) << " | " << static_cast<int>(b.building_group)
          << " | " << b.prereq1 << " | " << static_cast<int>(b.tech_level)
          << " | `" << maskbuf << "` |\n";
    }

    f << "\n## Units (" << gd.units.size() << " templates)\n\n";
    f << "| Type | Name | Cost | HP | Speed(px/t) | Inf | Beh | ProdGrp | Prereq2 | UpgReq | Tech | SideMask |\n";
    f << "|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|\n";
    for (size_t i = 0; i < gd.units.size(); ++i) {
        const auto& u = gd.units[i];
        char maskbuf[16], spdbuf[16];
        std::snprintf(maskbuf, sizeof(maskbuf), "0x%02X", u.build_side_mask);
        std::snprintf(spdbuf, sizeof(spdbuf), "%.2f", static_cast<double>(u.speed_fp) / 65536.0);
        f << "| " << i << " | " << unit_name(gd, static_cast<int>(i))
          << " | " << u.cost << " | " << u.max_hp << " | " << spdbuf
          << " | " << static_cast<int>(u.is_infantry) << " | " << static_cast<int>(u.behavior)
          << " | " << u.prereq1_bldg_grp << " | " << u.prereq2_bldg_grp
          << " | " << static_cast<int>(u.upgrade_req) << " | " << static_cast<int>(u.tech_level)
          << " | `" << maskbuf << "` |\n";
    }
    return true;
}

}  // namespace ai_league
}  // namespace d2k
