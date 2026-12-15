#include "ai_league/bot_api.h"

#include <algorithm>
#include <cstdlib>

namespace d2k::ai_league {
namespace {

int distance(int x, int y, BotCoord p) { return std::abs(x - p.x) + std::abs(y - p.y); }

class TeamResponder final : public LeagueBot {
    std::unique_ptr<LeagueBot> base_ = create_bot("s2_v8_openai_b");
    uint32_t next_call_ = 0;
    uint32_t next_move_ = 0;

public:
    std::string name() const override { return "s3_v1_openai"; }
    void on_match_start(uint8_t side, uint8_t house, int width, int height) override {
        base_->on_match_start(side, house, width, height);
        next_call_ = next_move_ = 0;
    }

    void decide(const BotObs& obs, BotActionList& out) override {
        base_->decide(obs, out);
        if (obs.teammates.empty() || !obs.action_budget_remaining) return;

        const BotCoord home{obs.base_x, obs.base_y};
        int threats = 0;
        for (const auto& enemy : obs.enemy_units) {
            if (enemy.is_combat() && distance(enemy.x, enemy.y, home) <= 16) ++threats;
        }
        const auto infantry =
            std::count_if(obs.own_units.begin(), obs.own_units.end(), [](const auto& u) { return u.is_combat(); });
        // Request backup only for a credible attack. The rally point is a known own tile.
        if (obs.team_signals_enabled && obs.tick >= next_call_ && obs.action_budget_remaining >= 2) {
            if (threats >= 3 && threats * 3 >= infantry && !obs.own_bldgs.empty()) {
                const auto& b = obs.own_bldgs.front();
                out.signal(TeamCall::Help, b.x, b.y);
                next_call_ = obs.tick + 250;
            } else if (infantry >= 22 && threats < 3) {
                const BotBldgInfo* target = nullptr;
                for (const auto& enemy : obs.enemy_bldgs) {
                    if (enemy.behavior != 2 && enemy.behavior != 4 && enemy.behavior != 11) continue;
                    if (!target || distance(enemy.x, enemy.y, home) < distance(target->x, target->y, home))
                        target = &enemy;
                }
                if (target) {
                    out.signal(TeamCall::Attack, target->x, target->y);
                    next_call_ = obs.tick + 900;
                }
            }
        }
        if (obs.tick < next_move_ || threats >= 5 || infantry < 10) return;
        BotCoord destination{};
        bool help = false;
        bool requested = false;
        for (auto it = obs.team_signals.rbegin(); it != obs.team_signals.rend(); ++it) {
            if (it->call == TeamCall::Help || (!requested && it->call == TeamCall::Attack)) {
                destination = it->tile;
                requested = true;
                help = it->call == TeamCall::Help;
                if (help) break;
            }
        }
        if (!requested) {
            for (const auto& b : obs.allied_bldgs) {
                if (b.under_attack && (b.behavior == 2 || b.behavior == 4)) {
                    destination = {b.x, b.y};
                    requested = help = true;
                    break;
                }
            }
        }
        if (!requested || (!help && infantry < 20)) return;
        std::vector<const BotUnitInfo*> candidates;
        for (const auto& unit : obs.own_units) {
            if (unit.is_combat() && unit.is_idle() && distance(unit.x, unit.y, destination) > 5)
                candidates.push_back(&unit);
        }
        std::sort(candidates.begin(), candidates.end(), [&](const auto* a, const auto* b) {
            return std::pair{distance(a->x, a->y, destination), a->id} <
                   std::pair{distance(b->x, b->y, destination), b->id};
        });
        const size_t count = std::min<size_t>({candidates.size(), static_cast<size_t>(infantry / 2), 12});
        if (count < 4) return;
        std::vector<int> squad;
        for (size_t i = 0; i < count; ++i)
            squad.push_back(candidates[i]->id);
        BotActionList assist;
        assist.move(squad, destination.x, destination.y);
        // Keep economy orders in place; the relief squad gets the first military order.
        for (auto& act : out.actions) {
            if (act.unit_ids.empty()) continue;
            std::erase_if(act.unit_ids,
                          [&](int id) { return std::find(squad.begin(), squad.end(), id) != squad.end(); });
        }
        auto first_military = std::find_if(out.actions.begin(), out.actions.end(), [](const auto& a) {
            return a.op == BotActionOp::Move || a.op == BotActionOp::AttackUnit ||
                   a.op == BotActionOp::AttackBuilding;
        });
        out.actions.insert(first_military, std::move(assist.actions.front()));
        next_move_ = obs.tick + 225;
    }
};
D2K_REGISTER_LEAGUE_BOT("s3_v1_openai", TeamResponder);
} // namespace
} // namespace d2k::ai_league
