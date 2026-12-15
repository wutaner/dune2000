#include "ai_league/team_arena.h"

#include "ai_league/team_match.h"
#include "game/world.h"
#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <climits>
#include <cstdio>
#include <numeric>
#include <random>
#include <sstream>
#include <thread>

namespace d2k::ai_league {
namespace {

using namespace team_match;

using Rosters = std::array<std::vector<std::string>, 2>;

// Select well-separated real flag indices. Four-seat maps in the original data
// often contain eight flags. The 1v2 opening uses four and rotates one empty.
std::vector<int> select_flags(const std::vector<BotCoord>& flags, size_t count) {
    std::vector<int> best;
    std::pair<int, int> best_score{-1, -1};
    for (unsigned mask = 1; mask < (1u << flags.size()); ++mask) {
        if (static_cast<size_t>(std::popcount(mask)) != count) continue;
        std::vector<int> chosen;
        int closest = INT_MAX, total = 0;
        for (size_t i = 0; i < flags.size(); ++i) {
            if (!(mask & (1u << i))) continue;
            for (int j : chosen) {
                const int dx = flags[i].x - flags[j].x, dy = flags[i].y - flags[j].y;
                const int distance = dx * dx + dy * dy;
                closest = std::min(closest, distance);
                total += distance;
            }
            chosen.push_back(static_cast<int>(i));
        }
        const std::pair score{closest, total};
        if (score > best_score) {
            best = std::move(chosen);
            best_score = score;
        }
    }
    return best;
}

Fixture make_fixture(const Map& map, const Rosters& rosters, int index, uint32_t base_seed) {
    const bool equal = rosters[0].size() == rosters[1].size();
    const bool mirrored = equal && index % 2 == 1;
    const int trial = equal ? index / 2 : index;
    const int flags = static_cast<int>(map.pool.size());
    const int rotation = trial % flags;
    const int house = trial / flags % 3;
    const int block = trial / (3 * flags);
    Fixture fixture{&map, base_seed + 997u * block, mirrored, {}};
    // Rotate the unoccupied flag(s) among the non-solo positions as houses and seeds change.
    std::vector<int> order(flags);
    for (int i = 0; i < flags; ++i)
        order[i] = map.pool[(rotation + i) % flags];
    if (!equal) {
        std::rotate(order.begin() + 1, order.begin() + 1 + (house + block) % (flags - 1), order.end());
    }
    for (int group = 0; group < 2; ++group) {
        const int team = mirrored ? 1 - group : group;
        for (const auto& id : rosters[team]) {
            const int side = static_cast<int>(fixture.seats.size());
            fixture.seats.push_back({id, team, order[side], static_cast<uint8_t>((house + side) % 3)});
        }
    }
    return fixture;
}

Fixture make_ffa_fixture(const Map& map, const std::vector<std::string>& roster, int index, uint32_t base_seed) {
    const int n = static_cast<int>(roster.size());
    const int rotation = index % n;
    const int house = index / n % 3;
    const uint32_t seed = base_seed + 997u * (index / (3 * n));
    Fixture fixture{&map, seed, false, {}};
    std::vector<int> entrants(n);
    std::iota(entrants.begin(), entrants.end(), 0);
    // Reshuffle neighbours between rotation blocks, keeping the same world for
    // all n rotations. Every entrant plays every world seat and start flag.
    std::mt19937 rng(seed ^ (0x9e3779b9u * (house + 1)));
    for (int j = n - 1; j > 0; --j)
        std::swap(entrants[j], entrants[rng() % (j + 1)]);
    for (int side = 0; side < n; ++side) {
        int entrant = entrants[(side + rotation) % n];
        fixture.seats.push_back(
            {roster[entrant], entrant, map.pool[side], static_cast<uint8_t>((house + side) % 3)});
    }
    return fixture;
}

bool parse_roster(const std::string& csv, std::vector<std::string>& roster) {
    std::istringstream input(csv);
    std::string id;
    while (std::getline(input, id, ',')) {
        if (id != "classic" && !create_bot(id)) {
            std::fprintf(stderr, "Unknown bot '%s'\n", id.c_str());
            return false;
        }
        roster.push_back(id);
    }
    if (roster.empty() || csv.back() == ',') {
        std::fprintf(stderr, "Empty roster or seat\n");
        return false;
    }
    return true;
}

} // namespace

int run_team_arena(const std::string& data_dir, const GameData& gd, const ArenaOptions& options,
                   const TeamOptions& teams) {
    Rosters rosters;
    std::vector<std::string> soloists;
    const bool ffa = teams.ffa_roster.has_value();
    if (ffa) {
        if (!parse_roster(*teams.ffa_roster, soloists)) return 2;
    } else {
        for (int t = 0; t < 2; ++t)
            if (!parse_roster(teams.rosters[t], rosters[t])) return 2;
    }
    const size_t n = ffa ? soloists.size() : rosters[0].size() + rosters[1].size();
    if (n < 2 || n > kMaxMatchSides || options.maps.empty()) {
        std::fprintf(stderr, "Season 3 requires a map and two to eight active seats\n");
        return 2;
    }
    std::vector<Map> maps;
    for (const auto& name : options.maps) {
        auto mission = std::make_unique<MissionState>();
        if (!mission->load_mission(data_dir, name, gd)) return 1;
        Map map{name, {}, {}};
        for (int y = 0; y < mission->height; ++y)
            for (int x = 0; x < mission->width; ++x)
                if (mission->at(x, y).raw_special == 23) map.flags.push_back({x, y});
        if (map.flags.size() < n || map.flags.size() > kMaxMatchSides) {
            std::fprintf(stderr, "%s has %zu start flags for %zu seats\n", name.c_str(), map.flags.size(), n);
            return 2;
        }
        const size_t pool = std::min(map.flags.size(), !ffa && n == 3 ? size_t{4} : n);
        map.pool = select_flags(map.flags, pool);
        maps.push_back(std::move(map));
    }
    const bool equal = !ffa && rosters[0].size() == rosters[1].size();
    std::vector<Fixture> fixtures;
    for (int i = 0; i < options.games; ++i) {
        const size_t trial = equal ? i / 2 : i;
        const int local = static_cast<int>(trial / maps.size());
        const auto& map = maps[trial % maps.size()];
        if (ffa)
            fixtures.push_back(make_ffa_fixture(map, soloists, local, options.base_seed));
        else
            fixtures.push_back(make_fixture(map, rosters, equal ? 2 * local + i % 2 : local, options.base_seed));
        if (!fixtures.back().seed) {
            std::fprintf(stderr, "Schedule contains reserved seed zero\n");
            return 2;
        }
    }

    std::vector<Result> results(fixtures.size());
    std::atomic<size_t> next{0};
    auto worker = [&] {
        for (;;) {
            size_t i = next.fetch_add(1);
            if (i >= fixtures.size()) break;
            results[i] = play(data_dir, gd, options, fixtures[i], teams.signals);
        }
    };
    const int wanted = options.threads ? options.threads : static_cast<int>(std::thread::hardware_concurrency());
    const int threads = std::clamp(wanted, 1, options.games);
    // The simulation's mission loader needs more than Darwin's default worker stack.
    const auto entry = +[](void* fn) -> int {
        (*static_cast<decltype(worker)*>(fn))();
        return 0;
    };
    const auto props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_THREAD_CREATE_ENTRY_FUNCTION_POINTER, reinterpret_cast<void*>(entry));
    SDL_SetPointerProperty(props, SDL_PROP_THREAD_CREATE_USERDATA_POINTER, &worker);
    SDL_SetNumberProperty(props, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, 4 * 1024 * 1024);
    std::vector<SDL_Thread*> children;
    for (int i = 1; i < threads; ++i) {
        if (auto* thread = SDL_CreateThreadWithProperties(props))
            children.push_back(thread);
        else
            break; // The remaining workers still drain the queue.
    }
    worker();
    for (auto* th : children)
        SDL_WaitThread(th, nullptr);
    SDL_DestroyProperties(props);

    if (ffa)
        std::printf("Season3 ffa=%s base=%u signals=off actions=4/125 interval=25 cap=%d\n",
                    teams.ffa_roster->c_str(), options.base_seed, options.max_ticks);
    else
        std::printf("Season3 team0=%s team1=%s base=%u signals=%s actions=4/125 interval=25 cap=%d\n",
                    teams.rosters[0].c_str(), teams.rosters[1].c_str(), options.base_seed,
                    teams.signals ? "on" : "off", options.max_ticks);
    const size_t team_count = ffa ? n : 2;
    std::vector<int> wins(team_count, 0);
    int draws = 0;
    for (size_t i = 0; i < results.size(); ++i) {
        const auto& f = fixtures[i];
        const auto& r = results[i];
        if (!r.loaded) {
            std::fprintf(stderr, "Game %zu failed to load\n", i + 1);
            return 1;
        }
        if (r.winner < 0)
            ++draws;
        else
            ++wins[r.winner];
        if (!options.verbose) continue;
        // seat fields: team, house, flag, x, y, elimination tick, orders, signals, spice, units.
        std::printf("S3GAME\t%zu\t%s\t%u\t%d\t%d\t%u", i + 1, f.map->name.c_str(), f.seed, f.mirrored, r.winner,
                    r.end);
        for (size_t j = 0; j < n; ++j) {
            const auto& s = f.seats[j];
            const auto& p = f.map->flags[s.flag];
            const auto& a = r.seats[j];
            std::printf("\t%d:%d:%d:%d:%d:%u:%d:%d:%d:%d", s.team, s.house, s.flag, p.x, p.y, a.out_tick, a.orders,
                        a.signals, a.harvested, a.produced);
        }
        std::putchar('\n');
        for (size_t team = 0; team < team_count; ++team) {
            for (const auto& response : r.responses[team]) {
                if (response.recipient < 0) continue;
                const auto& m = response.signal;
                std::printf("S3CALL\t%zu\t%zu\t%d\t%u\t%d\t%d\t%d\t%u\t%u\t%u\n", i + 1, team,
                            static_cast<int>(m.call), static_cast<unsigned>(m.sender), response.recipient,
                            m.tile.x, m.tile.y, m.tick, response.order_tick, response.arrival_tick);
            }
            if (r.joint_attack_tick[team])
                std::printf("S3JOINT\t%zu\t%zu\t%u\n", i + 1, team, r.joint_attack_tick[team]);
        }
    }
    if (ffa) {
        for (size_t i = 0; i < n; ++i)
            std::printf("FFA entrant=%zu bot=%s wins=%d\n", i, soloists[i].c_str(), wins[i]);
        std::printf("FFA draws=%d\n", draws);
    } else
        std::printf("Team0 wins=%d losses=%d draws=%d\n", wins[0], wins[1], draws);
    return 0;
}

} // namespace d2k::ai_league
