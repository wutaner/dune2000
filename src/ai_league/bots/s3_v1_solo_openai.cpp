#include "ai_league/bot_api.h"

#include <algorithm>

namespace d2k::ai_league {
namespace {

class Expedition final : public LeagueBot {
    std::unique_ptr<LeagueBot> base_ = create_bot("s2_v5_openai_a");
    bool found_base_ = false;
    uint32_t next_upgrade_ = 0;

public:
    std::string name() const override { return "s3_v1_solo_openai"; }

    void on_match_start(uint8_t side, uint8_t house, int width, int height) override {
        base_->on_match_start(side, house, width, height);
        found_base_ = false;
        next_upgrade_ = 0;
    }

    void decide(const BotObs& obs, BotActionList& out) override {
        base_->decide(obs, out);
        found_base_ |= !obs.enemy_bldgs.empty();
        if (!obs.teammates.empty() || !found_base_) return;

        const BotAvailUnit* combat_tank = nullptr;
        const BotAvailUnit* trooper = nullptr;
        for (const auto& unit : obs.avail_units) {
            if (unit.name == "COMBAT_TANK") combat_tank = &unit;
            if (unit.name == "TROOPER") trooper = &unit;
        }
        int siege = 0, armor = 0, rifles = 0, rockets = 0;
        for (const auto& unit : obs.own_units) {
            siege += unit.name == "SIEGE_TANK";
            armor += unit.name == "COMBAT_TANK";
            rifles += unit.name == "LIGHT_INF";
            rockets += unit.name == "TROOPER";
        }
        // Preserve the existing production cadence; change the composition of
        // the next order according to the units still on the field.
        for (auto& action : out.actions) {
            if (action.op != BotActionOp::TrainUnit) continue;
            const auto planned = std::find_if(obs.avail_units.begin(), obs.avail_units.end(),
                                              [&](const auto& u) { return u.type == action.param; });
            if (planned == obs.avail_units.end()) continue;
            if (combat_tank && planned->name == "SIEGE_TANK" && armor < 4 * siege + 1)
                action.param = combat_tank->type;
            if (trooper && planned->name == "LIGHT_INF" && rockets <= 2 * rifles)
                action.param = trooper->type;
        }
        if (trooper || obs.tick < next_upgrade_ || !obs.action_budget_remaining || obs.upgrading_group >= 0 ||
            rifles < 5) return;
        for (const auto& upgrade : obs.upgradeable_bldgs) {
            if (upgrade.group != 4 || upgrade.level != 0) continue;
            BotActionList tech;
            tech.upgrade_building(upgrade.type);
            out.actions.insert(out.actions.begin(), std::move(tech.actions.front()));
            next_upgrade_ = obs.tick + 500;
            break;
        }
    }
};
D2K_REGISTER_LEAGUE_BOT("s3_v1_solo_openai", Expedition);
} // namespace
} // namespace d2k::ai_league
