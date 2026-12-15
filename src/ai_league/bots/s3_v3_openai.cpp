#include "ai_league/bot_api.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace d2k::ai_league {
namespace {

int distance_to(int x, int y, BotCoord tile) {
    return std::abs(x - tile.x) + std::abs(y - tile.y);
}

class Counterattack final : public LeagueBot {
    std::unique_ptr<LeagueBot> base_ = create_bot("s2_v8_openai_b");
    enum class Opening { Armored, Expansion, DefendExpansion };
    static constexpr uint32_t scouting_deadline = 7500;
    static constexpr int contact_threshold = 8;

    Opening opening_ = Opening::Armored;
    bool saw_force_ = false;
    uint32_t pressure_until_ = 0;
    uint32_t next_order_ = 0;
    uint32_t next_signal_ = 0;

    void apply_opening(Opening opening) {
        opening_ = opening;
        if (opening == Opening::Armored) {
            base_->set_params(
                "wave=48,refineries=2,opening=0,radius=24,factory=2,siege=0,tower=0,reserve=5,yard=0");
            return;
        }
        const char* towers = opening == Opening::DefendExpansion ? "tower=2" : "tower=0";
        base_->set_params(std::string(towers) +
                          ",wave=12,refineries=3,opening=0,radius=16,factory=1,siege=0,reserve=0,yard=0");
    }

    void signal_contact(const BotObs& obs, BotActionList& out, int incoming, int defenders) {
        if (!obs.team_signals_enabled || obs.tick < next_signal_ || obs.action_budget_remaining < 2) return;
        if (incoming >= 4 && incoming * 2 >= defenders && !obs.own_bldgs.empty()) {
            const auto& base = obs.own_bldgs.front();
            out.signal(TeamCall::Help, base.x, base.y);
            next_signal_ = obs.tick + 450;
            return;
        }
        for (const auto& target : obs.enemy_bldgs) {
            if (target.behavior != 2 && target.behavior != 4) continue;
            const auto in_contact =
                std::count_if(obs.own_units.begin(), obs.own_units.end(), [&](const auto& unit) {
                    return unit.is_combat() && distance_to(unit.x, unit.y, {target.x, target.y}) <= 10;
                });
            if (in_contact < 4) continue;
            out.signal(TeamCall::Attack, target.x, target.y);
            next_signal_ = obs.tick + 750;
            return;
        }
    }

    void respond(const BotObs& obs, BotActionList& out) {
        const TeamSignal* target = nullptr;
        for (auto it = obs.team_signals.rbegin(); it != obs.team_signals.rend(); ++it) {
            if (it->call == TeamCall::Help) {
                target = &*it;
                break;
            }
            if (!target && it->call == TeamCall::Attack) target = &*it;
        }
        if (!target) return;
        std::vector<std::pair<int, int>> available;
        for (const auto& unit : obs.own_units) {
            const int distance = distance_to(unit.x, unit.y, target->tile);
            if (unit.is_combat() && !unit.is_attacking() && distance > 4 && distance <= 24)
                available.emplace_back(distance, unit.id);
        }
        if (available.size() < 4) return;
        std::sort(available.begin(), available.end());
        std::vector<int> squad;
        for (size_t i = 0; i < std::min<size_t>(10, available.size()); ++i)
            squad.push_back(available[i].second);
        // Retain the rest of the army's orders when assigning the relief squad.
        for (auto& order : out.actions) {
            std::erase_if(order.unit_ids,
                          [&](int id) { return std::find(squad.begin(), squad.end(), id) != squad.end(); });
        }
        BotActionList relief;
        relief.move(std::move(squad), target->tile.x, target->tile.y);
        out.actions.insert(out.actions.begin(), std::move(relief.actions.front()));
        next_order_ = obs.tick + 250;
    }

  public:
    std::string name() const override { return "s3_v3_openai"; }

    void on_match_start(uint8_t side, uint8_t house, int width, int height) override {
        pressure_until_ = next_order_ = next_signal_ = 0;
        saw_force_ = false;
        apply_opening(Opening::Armored);
        base_->on_match_start(side, house, width, height);
    }

    void decide(const BotObs& obs, BotActionList& out) override {
        const BotCoord home{obs.base_x, obs.base_y};
        const auto near_base = [&](const auto& unit) {
            return unit.is_combat() && distance_to(unit.x, unit.y, home) <= 15;
        };
        const int incoming =
            static_cast<int>(std::count_if(obs.enemy_units.begin(), obs.enemy_units.end(), near_base));
        const int defenders =
            static_cast<int>(std::count_if(obs.own_units.begin(), obs.own_units.end(), near_base));
        if (incoming >= 3 && 2 * incoming >= defenders) pressure_until_ = obs.tick + 750;
        // A quiet first five minutes lets the third refinery take priority.
        if (!saw_force_ && obs.tick <= scouting_deadline) {
            const auto visible = std::count_if(obs.enemy_units.begin(), obs.enemy_units.end(),
                                               [](const auto& unit) { return unit.is_combat(); });
            saw_force_ = visible >= contact_threshold;
        }
        const auto expansion = obs.tick < pressure_until_ ? Opening::DefendExpansion : Opening::Expansion;
        const auto opening = (obs.tick < scouting_deadline || saw_force_) ? Opening::Armored : expansion;
        if (opening != opening_) apply_opening(opening);
        base_->decide(obs, out);
        if (obs.teammates.empty() || !obs.action_budget_remaining) return;
        signal_contact(obs, out, incoming, defenders);
        if (incoming < 4 && obs.tick >= next_order_) respond(obs, out);
    }
};

D2K_REGISTER_LEAGUE_BOT("s3_v3_openai", Counterattack);
} // namespace
} // namespace d2k::ai_league
