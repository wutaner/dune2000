#include "ai_league/team_match.h"

#include "assets/templates.h"
#include "game/orig_ai.h"
#include "game/world.h"
#include <algorithm>
#include <array>
#include <bit>
#include <deque>
#include <cstdlib>
#include <unordered_map>

namespace d2k::ai_league::team_match {
namespace {

constexpr int decision_ticks = 25;
constexpr int action_window = 125;
constexpr int max_actions = 4;
constexpr int signal_lifetime = 250;

struct Player {
    std::unique_ptr<LeagueBot> bot;
    std::deque<uint32_t> actions;
};

bool known(const GameWorld& w, int side, BotCoord p) {
    return w.mission.in_bounds(p.x, p.y) && (w.mission.at(p.x, p.y).explored_mask & (1u << side));
}

void add_allies(BotObs& obs, const std::vector<BotObs>& views, const Fixture& f, const GameWorld& w,
                const std::deque<TeamSignal>& messages) {
    const auto team = f.seats[obs.side].team;
    for (size_t side = 0; side < f.seats.size(); ++side) {
        const auto& seat = f.seats[side];
        if (side == obs.side || seat.team != team) continue;
        obs.teammates.push_back({static_cast<uint8_t>(side), f.map->flags[seat.flag]});
        for (auto u : views[side].own_units) {
            if (!known(w, obs.side, {u.x, u.y})) continue;
            u.spice_carried = 0;
            obs.allied_units.push_back(std::move(u));
        }
        for (const auto& b : views[side].own_bldgs) {
            if (known(w, obs.side, {b.x, b.y})) obs.allied_bldgs.push_back(b);
        }
    }
    for (const auto& msg : messages) {
        if (msg.sender != obs.side && f.seats[msg.sender].team == team && msg.tick < obs.tick &&
            obs.tick - msg.tick < signal_lifetime)
            obs.team_signals.push_back(msg);
    }
}

template <class Entities> bool contains_id(const Entities& entities, int id) {
    return std::any_of(entities.begin(), entities.end(), [id](const auto& e) { return e.id == id; });
}

int issue(GameWorld& w, const GameData& gd, const BotObs& obs, BotAction action, int left) {
    // Validate explicit targets against the same snapshot on which the bot decided.
    switch (action.op) {
    case BotActionOp::AttackUnit:
        if (!contains_id(obs.enemy_units, action.param)) return 0;
        break;
    case BotActionOp::AttackBuilding:
        if (!contains_id(obs.enemy_bldgs, action.param)) return 0;
        break;
    case BotActionOp::HarvesterReturn:
    case BotActionOp::RepairUnits:
        if (action.param > 0 && !contains_id(obs.own_bldgs, action.param)) return 0;
        break;
    case BotActionOp::SellBuilding:
    case BotActionOp::RepairBuilding:
        if (!contains_id(obs.own_bldgs, action.param)) return 0;
        break;
    case BotActionOp::Deploy:
        std::erase_if(action.unit_ids, [&](int id) { return !contains_id(obs.own_units, id); });
        if (static_cast<int>(action.unit_ids.size()) > left) action.unit_ids.resize(left);
        break;
    case BotActionOp::TrainUnit:
    case BotActionOp::StarportPick:
        action.count = std::clamp(action.count, 1, left);
        break;
    default:
        break;
    }
    BotActionList one;
    one.actions.push_back(std::move(action));
    return apply_actions(w, gd, obs.side, one, left);
}

// Record the first accepted move to a received ping, then check whether a
// member of that particular squad actually reaches the area. Referee data only.
void record_response(const BotAction& action, const BotObs& obs, int team, Result& r) {
    if (action.op != BotActionOp::Move) return;
    for (const auto& msg : obs.team_signals) {
        if (action.x != msg.tile.x || action.y != msg.tile.y) continue;
        auto& response = r.responses[team][static_cast<size_t>(msg.call)];
        if (response.recipient >= 0) continue;
        for (const auto& u : obs.own_units) {
            if (!u.is_combat() || std::abs(u.x - action.x) + std::abs(u.y - action.y) <= 5) continue;
            if (std::find(action.unit_ids.begin(), action.unit_ids.end(), u.id) != action.unit_ids.end())
                response.approaching.push_back(u.id);
        }
        if (response.approaching.empty()) continue;
        response.signal = msg;
        response.recipient = obs.side;
        response.order_tick = obs.tick;
        break;
    }
}

void observe_teamplay(const GameWorld& w, const Fixture& f, Result& r) {
    std::array<std::unordered_map<int, int>, kMaxMatchSides> attackers;
    for (const auto& u : w.mission.units) {
        if (!u.alive || u.side >= f.seats.size() || u.st == OrigState::Dying) continue;
        const int team = f.seats[u.side].team;
        if (r.joint_attack_tick[team] || u.order != UnitOrder::AttackBuilding) continue;
        const auto* target = w.find_building(u.target_entity_id);
        if (!target || !target->alive || !w.mission.is_enemy(u.side, target->side)) continue;
        auto [it, first] = attackers[team].emplace(target->id, u.side);
        if (!first && it->second != u.side) r.joint_attack_tick[team] = w.tick;
    }
    for (auto& team : r.responses) {
        for (auto& response : team) {
            if (response.recipient < 0 || response.arrival_tick) continue;
            for (int id : response.approaching) {
                const auto* u = w.find_unit(id);
                if (!u || !u->alive || u->side != response.recipient || u->st == OrigState::Dying) continue;
                const int dx = (u->x_fp >> 16) / 32 - response.signal.tile.x;
                const int dy = (u->y_fp >> 16) / 32 - response.signal.tile.y;
                if (std::abs(dx) + std::abs(dy) <= 5) {
                    response.arrival_tick = w.tick;
                    break;
                }
            }
        }
    }
}

void run_turn(GameWorld& w, const GameData& gd, const Fixture& fixture, std::vector<Player>& players,
              std::deque<TeamSignal>& messages, Result& result, bool signals, bool trace) {
    const size_t n = players.size();
    std::vector<BotObs> views(n);
    std::vector<BotActionList> orders(n);
    std::array<bool, kMaxMatchSides> needs_view{};
    for (size_t i = 0; i < n; ++i) {
        if (players[i].bot && !result.seats[i].out_tick) needs_view[fixture.seats[i].team] = true;
    }
    for (size_t i = 0; i < n; ++i) {
        if (result.seats[i].out_tick || !needs_view[fixture.seats[i].team]) continue;
        views[i] = build_observation(w, gd, i);
        // The duel SDK treats side 7 as hostile. In a team fixture the lobby
        // diplomacy matrix also governs that side, just as in native combat.
        const auto non_enemy = [&](const auto& e) { return !w.mission.is_enemy(i, e.side); };
        std::erase_if(views[i].enemy_units, non_enemy);
        std::erase_if(views[i].enemy_bldgs, non_enemy);
    }
    while (!messages.empty() && w.tick - messages.front().tick >= signal_lifetime)
        messages.pop_front();
    for (size_t i = 0; i < n; ++i) {
        auto& player = players[i];
        if (!player.bot || result.seats[i].out_tick) continue;
        auto& obs = views[i];
        while (!player.actions.empty() && w.tick - player.actions.front() >= action_window)
            player.actions.pop_front();
        obs.action_budget_remaining = max_actions - static_cast<int>(player.actions.size());
        obs.action_window_ticks = action_window;
        obs.max_actions_per_window = max_actions;
        add_allies(obs, views, fixture, w, messages);
        obs.team_signals_enabled = signals && !obs.teammates.empty();
        player.bot->decide(obs, orders[i]);
    }
    for (size_t i = 0; i < n; ++i) {
        const auto& obs = views[i];
        if (!players[i].bot || result.seats[i].out_tick) continue;
        int left = obs.action_budget_remaining;
        for (auto msg : orders[i].signals) {
            if (!left || !obs.team_signals_enabled) break;
            if (msg.call > TeamCall::Attack || !known(w, i, msg.tile)) continue;
            msg.sender = static_cast<uint8_t>(i);
            msg.tick = w.tick;
            messages.push_back(msg);
            ++result.seats[i].signals;
            --left;
        }
        for (auto& action : orders[i].actions) {
            if (!left) break;
            const int used = issue(w, gd, obs, action, left);
            if (trace && used) record_response(action, obs, fixture.seats[i].team, result);
            result.seats[i].orders += used;
            left -= used;
        }
        players[i].actions.insert(players[i].actions.end(), obs.action_budget_remaining - left, w.tick);
    }
}

} // namespace

Result play(const std::string& data_dir, const GameData& gd, const ArenaOptions& options, const Fixture& f,
            bool signals, const Factory& factory) {
    MultiplayerMatchConfig cfg;
    cfg.map_code = f.map->name;
    cfg.random_seed = f.seed;
    cfg.start_cash = options.start_cash;
    cfg.unit_count = options.unit_count;
    cfg.tech_level = options.tech_level;
    cfg.worms_level = options.worms_level;
    cfg.has_forced_alliances = true;
    const size_t n = f.seats.size();
    for (size_t i = 0; i < n; ++i) {
        const auto& seat = f.seats[i];
        auto& slot = cfg.slots[i];
        slot.active = true;
        slot.is_human = seat.bot != "classic";
        slot.name = seat.bot;
        slot.house = seat.house;
        slot.colour = i;
        slot.fixed_spawn_idx = seat.flag;
        for (size_t j = 0; j < n; ++j)
            cfg.alliances[i][j] = seat.team != f.seats[j].team;
    }
    Result result;
    auto world = std::make_unique<GameWorld>();
    auto& w = *world;
    if (!w.load_multiplayer(data_dir, cfg, gd, nullptr)) return result;
    result.loaded = true;
    result.seats.resize(n);
    // Team IDs are the fixed roster entries, independent of world seat.
    const auto max_team = std::max_element(f.seats.begin(), f.seats.end(), [](const Seat& a, const Seat& b) {
                              return a.team < b.team;
                          })->team;
    result.responses.resize(max_team + 1);
    result.joint_attack_tick.resize(max_team + 1);
    const bool teammates_present = result.responses.size() < n;
    std::vector<Player> players(n);
    for (size_t i = 0; i < n; ++i) {
        if (f.seats[i].bot == "classic") continue;
        auto& bot = players[i].bot;
        bot = factory(f.seats[i].bot);
        w.cai[i].set_u8(origai::off::kActive, 0);
        bot->on_match_start(i, f.seats[i].house, w.mission.width, w.mission.height);
    }
    std::deque<TeamSignal> messages;
    for (int t = 0; t < options.max_ticks; ++t) {
        if (t % decision_ticks == 0) {
            if (options.verbose && teammates_present) observe_teamplay(w, f, result);
            run_turn(w, gd, f, players, messages, result, signals, options.verbose);
        }
        w.step(gd, nullptr);
        unsigned living_teams = 0;
        for (size_t i = 0; i < n; ++i) {
            if (result.seats[i].out_tick) continue;
            if (w.is_side_alive(i, gd))
                living_teams |= 1u << f.seats[i].team;
            else
                result.seats[i].out_tick = w.tick;
        }
        if (std::popcount(living_teams) <= 1) {
            result.winner = living_teams ? std::countr_zero(living_teams) : -1;
            break;
        }
    }
    result.end = w.tick;
    for (size_t i = 0; i < n; ++i) {
        result.seats[i].harvested = w.economy[i].total_harvested;
        result.seats[i].produced = w.side_units_built[i];
    }
    return result;
}

} // namespace d2k::ai_league::team_match
