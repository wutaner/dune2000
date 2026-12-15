#include "selftest/test_common.h"
#include "ai_league/team_match.h"

namespace d2k_selftest {
namespace {
using namespace d2k::ai_league;

struct ProbeData {
    std::array<int, 8> ids{};
    BotCoord sent_tile{-1, -1};
    bool isolated = true;
    bool delivered = false;
    bool expired = false;
    bool budget_exhausted = true;
    bool budget_reset = true;
};

class Probe final : public LeagueBot {
public:
    explicit Probe(ProbeData& data) : data_(data) {}
    std::string name() const override { return "probe"; }
    void decide(const BotObs& obs, BotActionList& out) override {
        const auto side = obs.side;
        if (obs.tick == 0 && !obs.own_units.empty()) data_.ids[side] = obs.own_units.front().id;
        const auto foreign = [&](const auto& ent) { return (ent.side / 4) != (side / 4); };
        for (const auto& ally : obs.allied_units)
            data_.isolated &= !foreign(ally);
        for (const auto& enemy : obs.enemy_units)
            data_.isolated &= foreign(enemy);
        if (obs.tick == 25) {
            data_.isolated &= obs.team_signals.empty() && obs.teammates.size() == 3;
            if (side == 0 && !obs.own_units.empty()) {
                const auto& unit = obs.own_units.front();
                if (!obs.scout_targets.empty())
                    out.signal(TeamCall::Help, obs.scout_targets.front().x, obs.scout_targets.front().y);
                data_.sent_tile = {unit.x, unit.y};
                out.signal(TeamCall::Help, unit.x, unit.y);
            }
            out.move({data_.ids[(side + 1) % 8]}, 10, 10);
            out.attack_unit({data_.ids[side]}, data_.ids[side ^ 1]);
            out.train_unit(0, 5);
        }
        if (obs.tick == 50) {
            data_.budget_exhausted &= obs.action_budget_remaining == 0;
            if (side == 1)
                data_.delivered = obs.team_signals.size() == 1 && obs.team_signals.front().sender == 0 &&
                                  obs.team_signals.front().tick == 25 &&
                                  obs.team_signals.front().tile.x == data_.sent_tile.x &&
                                  obs.team_signals.front().tile.y == data_.sent_tile.y;
            if (side >= 4) data_.isolated &= obs.team_signals.empty();
        }
        if (obs.tick == 150) {
            data_.budget_reset &= obs.action_budget_remaining == 4;
            out.move({data_.ids[side ^ 1]}, 10, 10);
            out.attack_unit({data_.ids[side]}, data_.ids[side ^ 1]);
        }
        if (obs.tick == 275 && side == 1) data_.expired = obs.team_signals.empty();
    }

private:
    ProbeData& data_;
};
class SoloProbe final : public LeagueBot {
public:
    explicit SoloProbe(bool& isolated) : isolated_(isolated) {}
    std::string name() const override { return "ffa_probe"; }
    void decide(const BotObs& obs, BotActionList& out) override {
        isolated_ &= obs.teammates.empty() && obs.allied_units.empty() && obs.allied_bldgs.empty() &&
                     obs.team_signals.empty() && !obs.team_signals_enabled;
        if (!obs.own_units.empty()) {
            const auto& unit = obs.own_units.front();
            out.signal(TeamCall::Help, unit.x, unit.y);
        }
    }

private:
    bool& isolated_;
};
} // namespace

void run_team_arena_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd) {
    using namespace d2k::ai_league::team_match;
    Map map{"4PLAY1", {}, {}};
    auto mission = std::make_unique<d2k::MissionState>();
    if (!mission->load_mission(data_dir, map.name, gd)) {
        check(false, "team arena test map loads");
        return;
    }
    for (int y = 0; y < mission->height; ++y)
        for (int x = 0; x < mission->width; ++x)
            if (mission->at(x, y).raw_special == 23) map.flags.push_back({x, y});
    if (map.flags.size() != 8) {
        check(false, "team arena eight distinct spawn flags");
        return;
    }
    Fixture f{&map, 9081, false, {}};
    for (int i = 0; i < 8; ++i)
        f.seats.push_back({"probe", i / 4, i, static_cast<uint8_t>(i % 3)});
    d2k::ai_league::ArenaOptions opts;
    opts.max_ticks = 276;
    for (bool signals : {false, true}) {
        ProbeData data;
        const auto r = play(data_dir, gd, opts, f, signals,
                            [&](const std::string&) { return std::make_unique<Probe>(data); });
        check(r.loaded && r.end == 276 && r.winner == -1, "team arena eight active seats reach timeout");
        if (!r.loaded) return;
        check(data.delivered == signals && data.expired, "team signal is gated, delivered next turn and expires");
        check(data.isolated, "team observations respect alliances including seat seven and team-only messages");
        check(data.budget_exhausted && data.budget_reset, "eight independent 4/125 rolling budgets");
        bool counts = true;
        for (size_t i = 0; i < 8; ++i) {
            const int sent = signals && i == 0 ? 1 : 0;
            counts &= data.ids[i] > 0 && r.seats[i].signals == sent && r.seats[i].orders == 4 - sent;
        }
        check(counts, "one valid signal and clipped multi-train share the budget");
    }
    f.seats.resize(6);
    for (int i = 0; i < 6; ++i)
        f.seats[i].team = (i + 2) % 6;
    bool isolated = true;
    const auto free_for_all = play(data_dir, gd, opts, f, true,
                                   [&](const std::string&) { return std::make_unique<SoloProbe>(isolated); });
    check(free_for_all.loaded && free_for_all.winner == -1 && free_for_all.end == 276 &&
              free_for_all.responses.size() == 6,
          "six separate FFA entrants survive to the short time limit");
    check(isolated && std::all_of(free_for_all.seats.begin(), free_for_all.seats.end(),
                                  [](const auto& seat) { return seat.signals == 0; }),
          "FFA seats have no allies or signal channel");
}
} // namespace d2k_selftest
