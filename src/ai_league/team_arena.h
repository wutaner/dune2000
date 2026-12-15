#pragma once

#include "ai_league/arena.h"

#include <array>
#include <optional>

namespace d2k::ai_league {

struct TeamOptions {
    std::array<std::string, 2> rosters{"s2_v8_openai_b", "classic,classic"};
    bool signals = true;
    std::optional<std::string> ffa_roster;
};

int run_team_arena(const std::string& data_dir, const GameData& gd, const ArenaOptions& options,
                   const TeamOptions& teams);

} // namespace d2k::ai_league
