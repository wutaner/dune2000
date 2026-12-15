#pragma once

#include "ai_league/bot_api.h"

#include <cstdint>
#include <string>
#include <vector>

namespace d2k {

struct GameData;
struct GameWorld;

namespace ai_league {

struct ArenaOptions {
    std::string bot0 = "v1_gemini";     // "classic" = original 1998 CAI, else registered LeagueBot id
    std::string bot1 = "classic";
    std::vector<std::string> maps{"2PLAY1"};
    int games = 12;                     // total games to run across maps/seeds/swapped spawns
    int threads = 0;                    // 0 = hardware_concurrency
    int max_ticks = 30000;              // ~13-18 minutes of game time cap
    int decision_interval = 25;         // ticks between bot->decide() calls (1s at 25 ticks/s)
    int max_actions_per_window = 0;     // 0 = unlimited (Season 1); 4 = Season 2 strict human EPM (4 actions / 5s)
    int action_window_ticks = 125;      // rolling window in ticks (125 ticks = 5 seconds)
    int start_cash = 5000;
    int unit_count = 2;
    int tech_level = 7;
    int worms_level = 1;
    int difficulty = 1;                 // for classic 1998 AI (0=Easy, 1=Normal, 2=Hard)
    uint32_t base_seed = 10001u;
    bool swap_sides = true;             // alternate who gets side 0 vs side 1 for fairness
    bool all_houses = true;             // cycle Atreides(0), Harkonnen(1), Ordos(2)
    bool verbose = false;               // print per-game summary + periodic telemetry
    std::string bot0_params;            // optional runtime "k=v,..." genes for bot0
    std::string bot1_params;            // optional runtime "k=v,..." genes for bot1
    bool evolve_mode = false;           // in-memory evolutionary parameter optimizer
    int evolve_gens = 8;                // number of evolution generations
    int evolve_pop = 8;                 // mutants evaluated per generation
    int evolve_games = 12;              // screening games per mutant (across all maps)
};

struct MatchStats {
    int game_index = 0;
    std::string map_code;
    uint32_t seed = 0;
    bool swapped = false;               // false: bot0=side0, bot1=side1; true: bot0=side1, bot1=side0
    uint8_t house0 = 0;
    uint8_t house1 = 1;
    int winner = -1;                    // 0 = bot0 won, 1 = bot1 won, -1 = draw/timeout
    uint32_t end_tick = 0;
    int bot0_harvested = 0, bot1_harvested = 0;
    int bot0_units_built = 0, bot1_units_built = 0;
    int bot0_bldgs_built = 0, bot1_bldgs_built = 0;
    int bot0_kills = 0, bot1_kills = 0;
    int bot0_bldg_kills = 0, bot1_bldg_kills = 0;
    std::string timeline;               // filled when verbose == true
};

// Build a strictly fog-of-war-filtered BotObs for `side`.
BotObs build_observation(const GameWorld& world, const GameData& gd, uint8_t side);

// Translate BotActionList into standard orig_orders and submit them to `world`.
// If `max_accept >= 0`, stops after accepting at most `max_accept` valid actions.
int apply_actions(GameWorld& world, const GameData& gd, uint8_t side, const BotActionList& acts, int max_accept = -1);

// Run the multi-threaded headless arena and print a full summary. Returns 0 on success.
int run_arena(const std::string& data_dir, const GameData& gd, const ArenaOptions& opts);

// Dump an authoritative Dune 2000 unit/building/tech manual directly from loaded Templates.bin.
bool dump_dune2000_manual(const GameData& gd, const std::string& out_path);

}  // namespace ai_league
}  // namespace d2k
