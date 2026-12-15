#pragma once

#include "ai_league/arena.h"
#include <array>

namespace d2k::ai_league::team_match {

struct Seat {
    std::string bot;
    int team;
    int flag;
    uint8_t house;
};

struct Map {
    std::string name;
    std::vector<BotCoord> flags;
    std::vector<int> pool;
};

struct Fixture {
    const Map* map;
    uint32_t seed;
    bool mirrored;
    std::vector<Seat> seats; // Indexed by world side, even when teams swap.
};

struct SeatStats {
    uint32_t out_tick = 0;
    int orders = 0;
    int signals = 0;
    int harvested = 0;
    int produced = 0;
};

struct Response {
    TeamSignal signal{};
    int recipient = -1;
    uint32_t order_tick = 0;
    uint32_t arrival_tick = 0;
    std::vector<int> approaching;
};

struct Result {
    bool loaded = false;
    int winner = -1;
    uint32_t end = 0;
    std::vector<SeatStats> seats;
    std::vector<std::array<Response, 3>> responses;
    std::vector<uint32_t> joint_attack_tick;
};

using Factory = std::function<std::unique_ptr<LeagueBot>(const std::string&)>;

Result play(const std::string& data_dir, const GameData& gd, const ArenaOptions& options, const Fixture& fixture,
            bool signals, const Factory& factory = create_bot);

} // namespace d2k::ai_league::team_match
