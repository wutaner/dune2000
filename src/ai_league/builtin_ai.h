#pragma once

#include "ai_league/bot_api.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <vector>

namespace d2k {

struct GameData;
struct GameWorld;

namespace ai_league {

// Manages builtin Modern AI seats (5 sealed master personalities + 3-tier outer difficulty controller)
// for skirmish matches. Campaign missions never activate this manager.
class BuiltinAiManager {
public:
    static constexpr uint8_t kPersonalityCount = 5;
    static constexpr uint32_t kActionWindowTicks = 125u;
    static constexpr uint32_t kEasyExpeditionProtectTicks = 9000u;
    static constexpr int kNormalHarvesterGuardRadius = 20;
    static constexpr int kEasyExpeditionRadius = 24;
    static constexpr uint32_t kTeamSignalTtlTicks = 300u;

    struct Seat {
        bool active = false;
        uint8_t bot_id = 0;         // 0..kPersonalityCount-1
        uint8_t difficulty = 1;     // 0=Easy, 1=Normal, 2=Hard
        std::unique_ptr<LeagueBot> bot;
        std::deque<uint32_t> act_hist;
    };

    static const char* personality_id(uint8_t bot_id);
    static int decision_interval_for_difficulty(uint8_t difficulty);
    static int max_actions_for_difficulty(uint8_t difficulty);

    // Deterministic personality assignment purely derived from `seed` (splitmix32, no wall-clock/random_device).
    // 1 AI: 35% s3_v6_apex + 65% uniform among the other 4.
    // >=2 AI: guaranteed 1 s3_v6_apex + without-replacement shuffle of the other 4 (second round if >5),
    //         followed by a full Fisher-Yates shuffle across seats.
    static std::vector<uint8_t> assign_personalities(uint32_t seed, size_t ai_count);

    // Outer difficulty controller: splits and filters raw bot actions into
    // `out_essential` (free anti-stall Deploy / PlaceBuilding* on Easy/Normal) and
    // `out_normal` (budgeted actions after difficulty pruning).
    static void filter_actions_for_difficulty(const BotObs& obs, const GameData& gd, uint8_t difficulty,
                                              const BotActionList& raw, BotActionList& out_essential,
                                              BotActionList& out_normal);

    void clear();
    bool any_active() const;

    // Assign and initialize modern AI seats for all active non-human sides in `world`,
    // skipping any side marked in `external_side_mask`. Disables original CAI on assigned sides.
    void setup_skirmish(GameWorld& world, uint32_t seed, uint8_t difficulty, uint8_t external_side_mask = 0);

    // Disable a single side (e.g. when handed over to external LLM Bridge).
    void disable_side(uint8_t side);

    // Restore a saved seat from `"MBAI"` save tail; recreates LeagueBot and ensures original CAI is inactive.
    bool restore_seat(GameWorld& world, uint8_t side, uint8_t bot_id, uint8_t difficulty,
                      const std::vector<uint32_t>& act_hist);

    // Called at the start of GameWorld::step (before ++tick, matching arena.cpp ordering).
    void step(GameWorld& world, const GameData& gd);

    const Seat& seat(uint8_t side) const { return seats_[side & 7u]; }

private:
    std::array<Seat, 8> seats_{};
    std::vector<TeamSignal> active_signals_;
};

}  // namespace ai_league
}  // namespace d2k
