#include "ai_league/builtin_ai.h"

#include "ai_league/arena.h"
#include "assets/templates.h"
#include "game/orig_ai.h"
#include "game/world.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace d2k {
namespace ai_league {

namespace {

constexpr const char* kSealedPersonalityIds[BuiltinAiManager::kPersonalityCount] = {
    "s3_v6_apex",      // 0: Hex all-rounder boss
    "s2_v8_openai_b",  // 1: High-tempo rush
    "s3_v3_openai",    // 2: Iron defense & coalition push
    "s3_v5_gemini",    // 3: House high-tech & superweapons
    "s3_v4_gemini",    // 4: Starport & escorted engineer raid
};

uint32_t splitmix32_next(uint32_t& state) {
    state += 0x9E3779B9u;
    uint32_t z = state;
    z = (z ^ (z >> 16)) * 0x85EBCA6Bu;
    z = (z ^ (z >> 13)) * 0xC2B2AE35u;
    return z ^ (z >> 16);
}

template <typename Vec>
void deterministic_shuffle(Vec& v, uint32_t& rng) {
    for (size_t i = v.size(); i > 1; --i) {
        const size_t j = static_cast<size_t>(splitmix32_next(rng) % static_cast<uint32_t>(i));
        std::swap(v[i - 1], v[j]);
    }
}

int dist_sq(int x0, int y0, int x1, int y1) {
    const int dx = x0 - x1;
    const int dy = y0 - y1;
    return dx * dx + dy * dy;
}

const BotUnitInfo* find_unit_by_id(const std::vector<BotUnitInfo>& list, int id) {
    for (const auto& u : list) {
        if (u.id == id) return &u;
    }
    return nullptr;
}

const BotBldgInfo* find_bldg_by_id(const std::vector<BotBldgInfo>& list, int id) {
    for (const auto& b : list) {
        if (b.id == id) return &b;
    }
    return nullptr;
}

bool needs_mcv_deploy(const BotObs& obs) {
    if (!obs.own_bldgs.empty()) return false;
    for (const auto& u : obs.own_units) {
        if (u.behavior == 6) return true;  // MCV
    }
    return false;
}

// Mirror of original 1998 CAI 0x423020 / 0x423220 / 0x423100 / 0x422ec0 (DealWithMCV):
// deterministic spiral search + kick own blocking units out of the 3x3 ConYard footprint,
// or relocate the MCV if terrain or another side's unit (e.g. an ally) occupies the footprint.
constexpr int8_t kMcvSpiralDX[4] = {-1, 0, 1, 0};
constexpr int8_t kMcvSpiralDY[4] = {0, 1, 0, -1};
constexpr uint8_t kMcvSpiralInc[4] = {0, 1, 0, 1};

bool mcv_terrain_or_own_only(const GameWorld& w, uint8_t side, int x, int y) {
    const int W = w.mission.width, H = w.mission.height;
    if (x < 2 || y < 2 || x > W - 2 || y > H - 2) return false;
    for (int yy = y - 1; yy <= y + 1; ++yy) {
        for (int xx = x - 1; xx <= x + 1; ++xx) {
            const uint32_t f = w.mission.at(xx, yy).oflags;
            if ((f & 0x70b000u) != 0xa000u) return false;
            if ((f & 0x3f8u) != 0 && (f & 7u) != side) return false;
        }
    }
    return true;
}

bool find_clear_tile_outside_rect(const GameWorld& w, int x0, int y0, int x1, int y1,
                                  int start_x, int start_y,
                                  const std::vector<std::pair<int, int>>& claimed,
                                  int& out_x, int& out_y) {
    int x = start_x, y = start_y;
    uint8_t step = 1, left = 1;
    uint32_t dir = 0, cur = 1;
    const uint32_t lim = 22u;
    do {
        x += kMcvSpiralDX[dir];
        y += kMcvSpiralDY[dir];
        if (x >= 0 && y >= 0 && x < w.mission.width && y < w.mission.height &&
            (x < x0 || y < y0 || x > x1 || y > y1)) {
            const uint32_t f = w.mission.at(x, y).oflags;
            if ((f & 0x63f8u) == 0x6000u) {
                bool taken = false;
                for (const auto& c : claimed) {
                    if (c.first == x && c.second == y) { taken = true; break; }
                }
                if (!taken) {
                    out_x = x;
                    out_y = y;
                    return true;
                }
            }
        }
        --left;
        if (left == 0) {
            step = static_cast<uint8_t>(step + kMcvSpiralInc[dir]);
            cur = step;
            dir = (dir + 1u) & 3u;
            left = step;
        }
    } while (cur < lim);
    return false;
}

void assist_blocked_mcv_deploy(GameWorld& w, uint8_t side, const UnitEntity& mcv) {
    int tx = static_cast<int>(mcv.bf_x);
    int ty = static_cast<int>(mcv.bf_y);

    // 1. If terrain, building, or another side's unit (including an ally) blocks the 3x3 here,
    //    spiral out for the nearest valid 3x3 spot and move the MCV there.
    if (!mcv_terrain_or_own_only(w, side, tx, ty)) {
        uint8_t dir = 0, step = 1, left = 1;
        bool found = false;
        for (;;) {
            tx += kMcvSpiralDX[dir];
            ty += kMcvSpiralDY[dir];
            if (mcv_terrain_or_own_only(w, side, tx, ty)) {
                found = true;
                break;
            }
            --left;
            if (left == 0) {
                step = static_cast<uint8_t>(step + kMcvSpiralInc[dir]);
                dir = static_cast<uint8_t>((dir + 1u) & 3u);
                left = step;
            }
            if (step > 13u) break;
        }
        if (!found) return;
        if (mcv.st == OrigState::Idle) {
            SimOrder ord{};
            ord.side = side;
            ord.order_type = OrderType::UnitMove;
            ord.target_x = static_cast<uint16_t>(tx & 0xff);
            ord.target_y = static_cast<uint16_t>(ty & 0xff);
            ord.unit_count = 1;
            ord.entity_ids[0] = mcv.id;
            w.submit_ai_order(ord);
        }
    }

    // 2. Kick all own blocking units inside the 5x5 around (tx, ty) to distinct tiles outside [tx-3..tx+3, ty-3..ty+3]
    //    so packed 10-unit spawns clear cleanly without colliding or bouncing back into the 3x3 ConYard pad.
    std::vector<std::pair<int, int>> claimed;
    int kicked = 0;
    for (const auto& u : w.mission.units) {
        if (!u.alive || u.st == OrigState::Dying || (u.side & 7u) != side || u.id == mcv.id) continue;
        if (u.st != OrigState::Idle && u.st != 3) continue;
        const int ux = (u.x_fp >> 16) / 32;
        const int uy = (u.y_fp >> 16) / 32;
        if (ux < tx - 2 || ux > tx + 2 || uy < ty - 2 || uy > ty + 2) continue;
        int dx = ux, dy = uy;
        if (!find_clear_tile_outside_rect(w, tx - 3, ty - 3, tx + 3, ty + 3, ux, uy, claimed, dx, dy)) continue;
        claimed.push_back({dx, dy});
        SimOrder ord{};
        ord.side = side;
        ord.order_type = OrderType::UnitMove;
        ord.target_x = static_cast<uint16_t>(dx & 0xff);
        ord.target_y = static_cast<uint16_t>(dy & 0xff);
        ord.unit_count = 1;
        ord.entity_ids[0] = u.id;
        w.submit_ai_order(ord);
        if (++kicked >= 14) break;
    }
}

void handle_blocked_mcv_deploys(GameWorld& w, const GameData& gd, uint8_t side, BotActionList& acts) {
    bool has_ready_mcv_deploy = false;
    bool handled_blocked_mcv = false;
    std::vector<BotAction> kept;
    kept.reserve(acts.actions.size());
    for (auto& a : acts.actions) {
        if (a.op == BotActionOp::Deploy && a.unit_ids.size() == 1) {
            const UnitEntity* u = w.find_unit(a.unit_ids[0]);
            if (u && u->alive && (u->side & 7u) == side && u->type < gd.units.size() &&
                gd.units[u->type].behavior == 6) {
                if (!w.can_deploy_mcv(*u, gd)) {
                    assist_blocked_mcv_deploy(w, side, *u);
                    handled_blocked_mcv = true;
                    continue;
                }
                has_ready_mcv_deploy = true;
            }
        }
        kept.push_back(std::move(a));
    }
    // If an MCV is deploying right now (or we just issued targeted clear moves), suppress companion Scatter
    // commands in the same decision so random scatter steps cannot bounce a unit back into the 3x3 pad.
    if (has_ready_mcv_deploy || handled_blocked_mcv) {
        kept.erase(std::remove_if(kept.begin(), kept.end(),
                                  [](const BotAction& a) { return a.op == BotActionOp::Scatter; }),
                   kept.end());
    }
    acts.actions = std::move(kept);
}

}  // namespace

const char* BuiltinAiManager::personality_id(uint8_t bot_id) {
    if (bot_id >= kPersonalityCount) return kSealedPersonalityIds[0];
    return kSealedPersonalityIds[bot_id];
}

int BuiltinAiManager::decision_interval_for_difficulty(uint8_t difficulty) {
    switch (difficulty) {
        case 0: return 75;  // Easy: 3.0s
        case 1: return 50;  // Normal: 2.0s
        default: return 25; // Hard: 1.0s
    }
}

int BuiltinAiManager::max_actions_for_difficulty(uint8_t difficulty) {
    switch (difficulty) {
        case 0: return 1;   // Easy: 12 EPM (1 / 125 ticks)
        case 1: return 2;   // Normal: 24 EPM (2 / 125 ticks)
        default: return 4;  // Hard: 48 EPM (4 / 125 ticks)
    }
}

std::vector<uint8_t> BuiltinAiManager::assign_personalities(uint32_t seed, size_t ai_count) {
    std::vector<uint8_t> picks;
    if (ai_count == 0) return picks;
    picks.reserve(ai_count);

    // Derive an independent PRNG stream from the match seed (mix constant avoids 0-state degeneracy).
    uint32_t rng = seed ^ 0xA5A55A5Au;
    (void)splitmix32_next(rng);

    if (ai_count == 1) {
        const uint32_t roll = splitmix32_next(rng) % 100u;
        if (roll < 35u) {
            picks.push_back(0u);  // 35% s3_v6_apex
        } else {
            picks.push_back(static_cast<uint8_t>(1u + (splitmix32_next(rng) % 4u)));
        }
        return picks;
    }

    // >= 2 AI: guaranteed s3_v6_apex + without-replacement shuffle of remaining 4 personalities.
    picks.push_back(0u);
    std::array<uint8_t, 4> others = {1u, 2u, 3u, 4u};
    deterministic_shuffle(others, rng);
    for (uint8_t id : others) {
        if (picks.size() >= ai_count) break;
        picks.push_back(id);
    }

    // 6..7 AI: second without-replacement round across all 5 personalities.
    while (picks.size() < ai_count) {
        std::array<uint8_t, kPersonalityCount> round2 = {0u, 1u, 2u, 3u, 4u};
        deterministic_shuffle(round2, rng);
        for (uint8_t id : round2) {
            if (picks.size() >= ai_count) break;
            picks.push_back(id);
        }
    }

    // Shuffle across physical AI slots so s3_v6_apex does not sit in a fixed slot.
    deterministic_shuffle(picks, rng);
    return picks;
}

void BuiltinAiManager::filter_actions_for_difficulty(const BotObs& obs, const GameData& gd, uint8_t difficulty,
                                                     const BotActionList& raw, BotActionList& out_essential,
                                                     BotActionList& out_normal) {
    out_essential.actions.clear();
    out_essential.signals.clear();
    out_normal.actions.clear();
    out_normal.signals = raw.signals;

    // Hard (2): 100% unfiltered tournament-grade AI.
    if (difficulty >= 2) {
        out_normal.actions = raw.actions;
        return;
    }

    const bool is_easy = (difficulty == 0);
    const bool mcv_unpacked_needed = needs_mcv_deploy(obs);

    // Precompute refinery & heavy factory counts for Easy economy cap.
    int ref_count = 0;
    int hf_count = 0;
    if (is_easy) {
        for (const auto& b : obs.own_bldgs) {
            if (b.behavior == 4) ++ref_count;
            else if (b.behavior == 8) ++hf_count;
        }
        if (obs.bldg_queue_type >= 0 && obs.bldg_queue_type < static_cast<int>(gd.buildings.size())) {
            const uint8_t qb = gd.buildings[static_cast<size_t>(obs.bldg_queue_type)].behavior;
            if (qb == 4) ++ref_count;
            else if (qb == 8) ++hf_count;
        }
    }

    const int harv_guard_r2 = kNormalHarvesterGuardRadius * kNormalHarvesterGuardRadius;
    const int easy_exp_r2 = kEasyExpeditionRadius * kEasyExpeditionRadius;
    const bool easy_no_expedition = is_easy && (obs.tick < kEasyExpeditionProtectTicks);

    for (const auto& a : raw.actions) {
        // Anti-stall essential pass-through on Easy/Normal: Deploy MCV or Place ready building never stalls.
        if (a.op == BotActionOp::Deploy) {
            if (mcv_unpacked_needed) {
                out_essential.actions.push_back(a);
            } else {
                out_normal.actions.push_back(a);
            }
            continue;
        }
        if (obs.bldg_queue_ready &&
            (a.op == BotActionOp::PlaceBuilding || a.op == BotActionOp::PlaceBuildingAuto)) {
            out_essential.actions.push_back(a);
            continue;
        }

        // Normal & Easy rule 1: suppress anti-engineer instant SellBuilding reflexes.
        if (a.op == BotActionOp::SellBuilding) {
            continue;
        }

        // Normal & Easy rule 2: suppress long-range harvester sniping (>20 tiles from own base).
        if (a.op == BotActionOp::AttackUnit) {
            const BotUnitInfo* target = find_unit_by_id(obs.enemy_units, a.param);
            if (target) {
                const int d2 = dist_sq(target->x, target->y, obs.base_x, obs.base_y);
                if (target->behavior == 1 && d2 > harv_guard_r2) {
                    continue;
                }
                // Easy rule 3: suppress distant expedition attacks during first 9,000 ticks (>24 tiles).
                if (easy_no_expedition && d2 > easy_exp_r2) {
                    continue;
                }
            }
        }

        // Easy rule 2: economy caps (max 2 Refineries, max 1 Heavy Factory).
        if (is_easy && a.op == BotActionOp::StartBuilding) {
            if (a.param >= 0 && a.param < static_cast<int>(gd.buildings.size())) {
                const uint8_t bbeh = gd.buildings[static_cast<size_t>(a.param)].behavior;
                if (bbeh == 4 && ref_count >= 2) continue;
                if (bbeh == 8 && hf_count >= 1) continue;
            }
        }

        // Easy rule 3: suppress distant expedition attacks/moves during first 9,000 ticks (>24 tiles from base).
        if (easy_no_expedition) {
            if (a.op == BotActionOp::AttackBuilding) {
                const BotBldgInfo* target = find_bldg_by_id(obs.enemy_bldgs, a.param);
                if (target && dist_sq(target->x, target->y, obs.base_x, obs.base_y) > easy_exp_r2) {
                    continue;
                }
            } else if (a.op == BotActionOp::SpecialWeapon) {
                if (dist_sq(a.x, a.y, obs.base_x, obs.base_y) > easy_exp_r2) {
                    continue;
                }
            } else if (a.op == BotActionOp::Move) {
                if (dist_sq(a.x, a.y, obs.base_x, obs.base_y) > easy_exp_r2) {
                    // Allow a single scout unit to explore, but block combat squad expeditions.
                    int combat_units = 0;
                    for (int uid : a.unit_ids) {
                        const BotUnitInfo* u = find_unit_by_id(obs.own_units, uid);
                        if (u && u->is_combat()) ++combat_units;
                    }
                    if (combat_units >= 2) {
                        continue;
                    }
                }
            }
        }

        out_normal.actions.push_back(a);
    }
}

void BuiltinAiManager::clear() {
    for (auto& s : seats_) {
        s.active = false;
        s.bot_id = 0;
        s.difficulty = 1;
        s.bot.reset();
        s.act_hist.clear();
    }
    active_signals_.clear();
}

bool BuiltinAiManager::any_active() const {
    for (const auto& s : seats_) {
        if (s.active && s.bot) return true;
    }
    return false;
}

void BuiltinAiManager::setup_skirmish(GameWorld& world, uint32_t seed, uint8_t difficulty,
                                      uint8_t external_side_mask) {
    clear();
    const uint8_t diff = static_cast<uint8_t>(std::min<int>(difficulty, 2));

    std::vector<uint8_t> ai_sides;
    for (uint8_t s = 0; s < 8; ++s) {
        if (!world.side_active[s]) continue;
        if (world.side_is_human[s] || (!world.is_multiplayer && s == world.player_side())) continue;
        if ((external_side_mask & static_cast<uint8_t>(1u << s)) != 0) continue;
        ai_sides.push_back(s);
    }
    if (ai_sides.empty()) return;

    const std::vector<uint8_t> assigned = assign_personalities(seed, ai_sides.size());
    for (size_t i = 0; i < ai_sides.size(); ++i) {
        const uint8_t s = ai_sides[i];
        const uint8_t bid = (i < assigned.size()) ? assigned[i] : 0u;
        auto bot = create_bot(personality_id(bid));
        if (!bot) continue;

        world.cai[s].set_u8(origai::off::kActive, 0);
        bot->on_match_start(s, world.mission.side_house[s], world.mission.width, world.mission.height);

        Seat& seat = seats_[s];
        seat.active = true;
        seat.bot_id = bid;
        seat.difficulty = diff;
        seat.bot = std::move(bot);
        seat.act_hist.clear();
    }
}

void BuiltinAiManager::disable_side(uint8_t side) {
    if (side >= 8) return;
    Seat& s = seats_[side];
    s.active = false;
    s.bot.reset();
    s.act_hist.clear();
}

bool BuiltinAiManager::restore_seat(GameWorld& world, uint8_t side, uint8_t bot_id, uint8_t difficulty,
                                    const std::vector<uint32_t>& act_hist) {
    if (side >= 8 || bot_id >= kPersonalityCount || difficulty > 2) return false;
    auto bot = create_bot(personality_id(bot_id));
    if (!bot) return false;

    world.cai[side].set_u8(origai::off::kActive, 0);
    bot->on_match_start(side, world.mission.side_house[side], world.mission.width, world.mission.height);

    Seat& seat = seats_[side];
    seat.active = true;
    seat.bot_id = bot_id;
    seat.difficulty = difficulty;
    seat.bot = std::move(bot);
    seat.act_hist.assign(act_hist.begin(), act_hist.end());
    return true;
}

void BuiltinAiManager::step(GameWorld& world, const GameData& gd) {
    if (world.outcome != MissionOutcome::Playing) return;

    // Expire old team signals if any allied skirmish used them.
    if (!active_signals_.empty()) {
        active_signals_.erase(
            std::remove_if(active_signals_.begin(), active_signals_.end(),
                           [&](const TeamSignal& sig) {
                               return world.tick >= sig.tick && (world.tick - sig.tick) >= kTeamSignalTtlTicks;
                           }),
            active_signals_.end());
    }

    for (uint8_t s = 0; s < 8; ++s) {
        Seat& seat = seats_[s];
        if (!seat.active || !seat.bot) continue;
        if (!world.is_side_alive(s, gd)) continue;

        const int interval = decision_interval_for_difficulty(seat.difficulty);
        if ((world.tick % static_cast<uint32_t>(interval)) != 0u) continue;

        auto& q = seat.act_hist;
        while (!q.empty() && world.tick >= q.front() && (world.tick - q.front()) >= kActionWindowTicks) {
            q.pop_front();
        }

        const int cap = max_actions_for_difficulty(seat.difficulty);
        const int budget = std::max(0, cap - static_cast<int>(q.size()));

        BotObs obs = build_observation(world, gd, s);
        obs.max_actions_per_window = cap;
        obs.action_window_ticks = static_cast<int>(kActionWindowTicks);

        // Ensure Easy/Normal bots still emit essential Deploy / PlaceBuilding actions even at 0 rolling budget.
        const bool essential_needed = (seat.difficulty < 2) && (obs.bldg_queue_ready || needs_mcv_deploy(obs));
        obs.action_budget_remaining = essential_needed ? std::max(1, budget) : budget;

        // Populate allied awareness (strictly filtered by this side's explored_mask, matching team_match.cpp)
        // when this skirmish or multiplayer match has active teammates.
        uint8_t ally_mask = 0;
        for (uint8_t o = 0; o < 8; ++o) {
            if (o == s || !world.side_active[o] || !world.is_allied(s, o)) continue;
            ally_mask |= static_cast<uint8_t>(1u << o);
            BotCoord sp{obs.base_x, obs.base_y};
            bool found_sp = false;
            for (const auto& b : world.mission.buildings) {
                if (b.alive && b.side == o) {
                    sp = {b.tile_x, b.tile_y};
                    found_sp = true;
                    break;
                }
            }
            if (!found_sp) {
                for (const auto& u : world.mission.units) {
                    if (u.alive && u.side == o) {
                        sp = {(u.x_fp >> 16) / 32, (u.y_fp >> 16) / 32};
                        break;
                    }
                }
            }
            obs.teammates.push_back({o, sp});
        }
        if (ally_mask != 0) {
            obs.team_signals_enabled = true;
            const uint8_t side_bit = static_cast<uint8_t>(1u << s);
            auto tile_known = [&](int tx, int ty) -> bool {
                return world.mission.in_bounds(tx, ty) &&
                       (world.mission.at(tx, ty).explored_mask & side_bit) != 0;
            };
            for (const auto& u : world.mission.units) {
                if (!u.alive || u.st == OrigState::Dying ||
                    (ally_mask & static_cast<uint8_t>(1u << (u.side & 7u))) == 0) {
                    continue;
                }
                const int tx = (u.x_fp >> 16) / 32;
                const int ty = (u.y_fp >> 16) / 32;
                if (!tile_known(tx, ty)) continue;
                BotUnitInfo ui{};
                ui.id = u.id;
                ui.side = u.side;
                ui.type = u.type;
                ui.state = u.st;
                ui.x = tx;
                ui.y = ty;
                ui.hp = u.hp;
                ui.max_hp = u.max_hp;
                ui.spice_carried = 0;
                if (u.type < gd.units.size()) {
                    const auto& ut = gd.units[u.type];
                    ui.behavior = ut.behavior;
                    ui.is_infantry = (ut.is_infantry != 0);
                    ui.cost = ut.cost;
                    ui.weapon_id = ut.primary_weapon;
                    ui.name = ut.name;
                }
                obs.allied_units.push_back(std::move(ui));
            }
            for (const auto& b : world.mission.buildings) {
                if (!b.alive || b.bst == 0x11 ||
                    (ally_mask & static_cast<uint8_t>(1u << (b.side & 7u))) == 0) {
                    continue;
                }
                if (!tile_known(b.tile_x, b.tile_y)) continue;
                BotBldgInfo bi{};
                bi.id = b.id;
                bi.side = b.side;
                bi.type = b.type;
                bi.x = b.tile_x;
                bi.y = b.tile_y;
                bi.hp = b.hp;
                bi.max_hp = b.max_hp;
                bi.upgrade_level = b.upgrade_level;
                bi.repairing = b.repairing;
                bi.under_attack = (b.age41 < 8);
                if (b.type < gd.buildings.size()) {
                    const auto& bt = gd.buildings[b.type];
                    bi.behavior = bt.behavior;
                    bi.group = bt.building_group;
                    bi.name = bt.name;
                }
                obs.allied_bldgs.push_back(std::move(bi));
            }
            for (const auto& sig : active_signals_) {
                if (sig.sender != s && world.is_allied(s, sig.sender)) {
                    obs.team_signals.push_back(sig);
                }
            }
        }

        BotActionList raw_acts;
        seat.bot->decide(obs, raw_acts);

        BotActionList essential_acts;
        BotActionList normal_acts;
        filter_actions_for_difficulty(obs, gd, seat.difficulty, raw_acts, essential_acts, normal_acts);

        // 0. Classic-style MCV deploy unblocking (mirrors orig_422ec0_deal_with_mcv):
        //    if a bot tries to Deploy an MCV whose 3x3 footprint is blocked (e.g. 10 starting units or ally),
        //    kick own units clear or relocate the MCV to the nearest spiral spot.
        handle_blocked_mcv_deploys(world, gd, s, essential_acts);
        handle_blocked_mcv_deploys(world, gd, s, normal_acts);

        // 1. Free anti-stall pass-through (Deploy MCV / Place ready building on Easy & Normal).
        if (!essential_acts.actions.empty()) {
            (void)apply_actions(world, gd, s, essential_acts, -1);
        }

        // 2. Budgeted normal actions + team signals.
        int remaining = budget;
        if (remaining > 0 && !normal_acts.signals.empty() && obs.team_signals_enabled) {
            for (const auto& sig : normal_acts.signals) {
                if (remaining <= 0) break;
                TeamSignal posted = sig;
                posted.sender = s;
                posted.tick = world.tick;
                active_signals_.push_back(posted);
                q.push_back(world.tick);
                --remaining;
            }
        }
        if (remaining > 0 && !normal_acts.actions.empty()) {
            const int accepted = apply_actions(world, gd, s, normal_acts, remaining);
            for (int k = 0; k < accepted; ++k) {
                q.push_back(world.tick);
            }
        }
    }
}

}  // namespace ai_league
}  // namespace d2k
