#include "ai_league/bot_api.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <climits>
#include <cstdlib>
#include <map>
#include <string_view>
#include <utility>

namespace d2k::ai_league {
namespace {

enum Group { Yard = 0, Wind = 3, Barracks = 4, Refinery = 7, Gun = 8,
             Outpost = 9, RocketGun = 10, Light = 13, Heavy = 15 };
enum Unit { Infantry = 0, Trike = 5, Raider = 6,
            Harvester = 8, Tank = 9, SiegeTank = 15 };

int distance(int x, int y, int tx, int ty) {
    return std::abs(tx - x) + std::abs(ty - y);
}

struct Target {
    BotActionOp op;
    int id;
    bool operator==(const Target&) const = default;
    bool operator<(const Target& other) const {
        return op == other.op ? id < other.id : op < other.op;
    }
};

class SeasonTwoOpenAIV8B final : public LeagueBot {
    // Keep command-line tuning and compiled defaults on the same code path.
    struct Gene {
        const char* name;
        int value, low, high;
    };
    enum Setting { Tower, Wave, Refineries, Factory, Opening, GuardRadius, Reserve, Siege, TargetYard };
    static constexpr std::array<Gene, 9> defaults_{{
        {"tower", 3, 0, 8}, {"wave", 30, 8, 65}, {"refineries", 2, 1, 3},
        {"factory", 0, 0, 2}, {"opening", 1, 0, 3}, {"radius", 12, 4, 25},
        {"reserve", 0, 0, 20}, {"siege", 1, 0, 1}, {"yard", 0, 0, 1}
    }};
    std::array<Gene, defaults_.size()> genes_ = defaults_;

    struct LastOrder {
        Target target;
        uint32_t tick;
    };
    struct Sector {
        int x, y;
        int visited = -1, assigned = -1;
    };
    struct GroupOrder {
        std::vector<int> units;
        int priority = 0;
    };
    std::map<int, LastOrder> orders_;
    std::vector<Sector> sectors_;
    BotCoord home_{};
    int columns_ = 0;
    uint32_t release_until_ = 0;
    struct Progress {
        int type = -1;
        int percent = -1;
        uint32_t changed = 0;
        bool stalled(int next, int pct, uint32_t now) {
            if (next != type || pct != percent) {
                type = next;
                percent = pct;
                changed = now;
            }
            return next >= 0 && now - changed >= 1200;
        }
    };
    Progress construction_;
    std::array<Progress, 3> training_{};
    int deferred_building_ = -1;
    uint32_t defer_until_ = 0;
    int observed_force_ = 0;
    uint32_t last_income_or_sale_ = 0;
    int attackers_peak_ = 0;
    uint32_t last_contact_ = 0;
    std::map<int, uint32_t> crush_until_;
    static constexpr int spacing = 6;

    void observe(const BotObs& o) {
        const int visible = std::count_if(o.enemy_units.begin(), o.enemy_units.end(),
                                          [](const auto& e) { return e.is_combat(); });
        observed_force_ = std::max(observed_force_, visible);
        if (sectors_.empty()) {
            home_ = {o.base_x, o.base_y};
            columns_ = (o.map_w + spacing - 1) / spacing;
            for (int y = 0; y < o.map_h; y += spacing)
                for (int x = 0; x < o.map_w; x += spacing)
                    sectors_.push_back({std::min(x + spacing / 2, o.map_w - 1),
                                        std::min(y + spacing / 2, o.map_h - 1)});
        }
        for (const auto& u : o.own_units)
            if (u.x >= 0 && u.x < o.map_w && u.y >= 0 && u.y < o.map_h)
                sectors_[u.y / spacing * columns_ + u.x / spacing].visited = o.tick;
    }

    int scout_sector(const BotObs& o, const BotUnitInfo& u) const {
        const int far_x = o.map_w - 1 - home_.x, far_y = o.map_h - 1 - home_.y;
        int best = INT_MAX, index = 0;
        for (int i = 0; i < static_cast<int>(sectors_.size()); ++i) {
            const auto& s = sectors_[i];
            int hint = std::min({distance(s.x, s.y, far_x, far_y),
                                 distance(s.x, s.y, far_x, home_.y) + 12,
                                 distance(s.x, s.y, home_.x, far_y) + 12});
            int score = distance(u.x, u.y, s.x, s.y) + 4 * hint;
            // Rotate even an unreachable destination out of the search. A cliff
            // should not draw every fresh squad back to the same unsurveyed cell.
            int last = std::max(s.visited, s.assigned);
            if (last >= 0) score += 1000 + last / 20;
            if (score < best) { best = score; index = i; }
        }
        return index;
    }

    // Each macro action costs one slot, including each individual training pick.
    // Queue starts take precedence over orders a squad can keep executing.
    void produce(const BotObs& o, BotActionList& out, int budget) {
        auto room = [&] { return static_cast<int>(out.actions.size()) < budget; };
        std::array<int, 256> buildings{}, units{};
        for (const auto& b : o.own_bldgs) ++buildings[b.group];
        for (const auto& u : o.own_units) ++units[u.type];
        const bool stranded = !units[Harvester] && buildings[Refinery] && o.total_credits < 220;
        if (!stranded) last_income_or_sale_ = o.tick;
        if (stranded && o.tick - last_income_or_sale_ >= 600) {
            // Turn spare infrastructure into cash and a ground garrison when
            // mining stops. Preserve the only refinery and the factory that
            // can replace the harvester.
            const BotBldgInfo* sell = nullptr;
            int best = 0;
            for (const auto& b : o.own_bldgs) {
                int score = 0;
                if (b.group == Light || b.group == Outpost) score = 4;
                if (b.group == Barracks && buildings[Barracks] > 1) score = 3;
                if (b.group == Refinery && buildings[Refinery] > 1) score = 5;
                if (b.group == Gun && buildings[Gun] > 1) score = 2;
                if (score > best) { best = score; sell = &b; }
            }
            if (sell) { out.sell_building(sell->id); last_income_or_sale_ = o.tick; }
        }
        if (room() && o.total_credits >= 100) {
            for (const auto& b : o.own_bldgs) {
                if (b.repairing || b.hp * 100 >= b.max_hp * 82) continue;
                if ((b.group == Wind && o.power_margin() < 80) || (b.under_attack && (b.group == Yard || b.group == Gun))) {
                    out.repair_building(b.id);
                    break;
                }
            }
        }
        if (!buildings[Yard]) {
            for (const auto& u : o.own_units) {
                if (u.behavior == 6 && u.is_idle() && room()) out.deploy(u.id);
            }
        }
        if (!room()) return;
        const bool stuck = construction_.stalled(o.bldg_queue_type, o.bldg_queue_pct, o.tick);
        if (stuck && !o.bldg_queue_ready && o.total_credits >= 350) {
            // Destruction of a prerequisite can leave a paid line immobile.
            deferred_building_ = o.bldg_queue_type;
            defer_until_ = o.tick + 1800;
            out.cancel_building(o.bldg_queue_type);
            construction_ = {};
        } else if (o.bldg_queue_ready) {
            BuildPrefer pref = BuildPrefer::Base;
            for (const auto& b : o.avail_bldgs)
                if (b.type == o.bldg_queue_type) {
                    if (b.group == Refinery) pref = BuildPrefer::Spice;
                    if (b.group == Gun || b.group == RocketGun) pref = BuildPrefer::Front;
                }
            out.place_building_auto(o.bldg_queue_type, pref);
        } else if (o.bldg_queue_type < 0) {
            const std::pair<int, int> plan[] = {
                {Wind, 1}, {Barracks, int(genes_[Opening].value == 0)},
                {Refinery, 1}, {Heavy, int(genes_[Opening].value == 3)},
                {Light, int(genes_[Opening].value == 2)}, {Barracks, 1},
                {Wind, buildings[Wind] + int(o.low_power)}, {Gun, std::min(1, genes_[Tower].value)},
                {Refinery, genes_[Refineries].value}, {Light, int(genes_[Factory].value == 1)},
                {Heavy, int(genes_[Factory].value == 2)}, {Gun, genes_[Tower].value},
                {Barracks, 2}, {Refinery, 3}, {Heavy, 1}, {Gun, genes_[Tower].value + 2},
                {Barracks, 3}, {Heavy, 2}, {Refinery, 4},
                {Light, int(o.total_credits > 900)}, {RocketGun, int(o.total_credits > 1200)}
            };
            for (const auto& [group, count] : plan) {
                if (buildings[group] >= count) continue;
                auto available = std::find_if(o.avail_bldgs.begin(), o.avail_bldgs.end(),
                                              [&](const auto& b) { return b.group == group; });
                if (available == o.avail_bldgs.end()) continue;
                if (available->type == deferred_building_ && o.tick < defer_until_) continue;
                int x = 0, y = 0;
                BuildPrefer prefer = group == Refinery ? BuildPrefer::Spice :
                                     (group == Gun || group == RocketGun) ? BuildPrefer::Front : BuildPrefer::Base;
                if (!o.find_build_spot(available->type, prefer, x, y)) continue;
                out.start_building(available->type);
                break;
            }
        }
        auto train = [&](int type) {
            if (!room()) return false;
            for (const auto& u : o.avail_units)
                if (u.type == type) { out.train_unit(type); return true; }
            return false;
        };
        std::array<int, 3> queued{-1, -1, -1}, percent{};
        for (const auto& q : o.unit_queues) {
            const int line = q.type <= 4 ? 0 : q.type <= 7 ? 1 : 2;
            queued[line] = q.type;
            percent[line] = q.progress_pct;
        }
        for (int line = 0; line < 3; ++line) {
            if (training_[line].stalled(queued[line], percent[line], o.tick) &&
                o.total_credits >= 350 && room()) {
                out.cancel_unit(queued[line]);
                training_[line] = {};
            }
        }
        const bool infantry_busy = queued[0] >= 0, light_busy = queued[1] >= 0, heavy_busy = queued[2] >= 0;
        if (!heavy_busy && buildings[Heavy] && !units[Harvester]) train(Harvester);
        if (!infantry_busy) train(Infantry);
        if (!heavy_busy && buildings[Heavy] && units[Harvester]) {
            if (!(genes_[Siege].value && train(SiegeTank))) train(Tank + o.house);
        }
        if (!light_busy && o.total_credits >= 150) train(o.house == 2 ? Raider : Trike);
        if (room() && genes_[Siege].value && o.upgrading_group < 0 && o.total_credits > 300) {
            for (const auto& upgrade : o.upgradeable_bldgs)
                if (upgrade.group == Heavy && upgrade.level == 0) {
                    out.upgrade_building(upgrade.type);
                    break;
                }
        }
    }

    static const BotUnitInfo* shared_target(const BotObs& o) {
        // Choose a shared fire mission according to how many weapons are already
        // close to each visible unit. It costs one order to concentrate a squad.
        const BotUnitInfo* focus = nullptr;
        int focus_score = INT_MIN;
        for (const auto& e : o.enemy_units) {
            if (!e.is_combat() && e.behavior != 3 && e.behavior != 6) continue;
            if (e.behavior == 5 || e.behavior == 2) continue;
            int cover = 0;
            for (const auto& a : o.own_units) {
                if (!a.is_combat()) continue;
                const int d = distance(a.x, a.y, e.x, e.y);
                cover += std::max(0, 11 - d);
            }
            if (!cover) continue;
            int score = std::min(90, cover) + 30 * (e.max_hp - e.hp) / std::max(1, e.max_hp);
            if (e.behavior == 3 || e.behavior == 6) score += 35;
            if (score > focus_score) { focus_score = score; focus = &e; }
        }
        return focus;
    }

    void direct_vehicles(const BotObs& o, BotActionList& out, int budget) {
        // Give tracked vehicles a short move through an adjacent infantry
        // cluster. Miners normally keep their automatic harvest orders.
        for (const auto& u : o.own_units) {
            if (int(out.actions.size()) >= budget) break;
            bool miner = u.type == Harvester;
            if (!miner && (u.type < Tank || u.type > Tank + 2)) continue;
            if (miner && (u.spice_carried > 350 || u.state == 0x0d || u.state == 0x0e)) continue;
            if (auto it = crush_until_.find(u.id); it != crush_until_.end() && o.tick < it->second) continue;
            const BotUnitInfo* victim = nullptr;
            int best = 0;
            for (const auto& e : o.enemy_units) {
                if (!e.is_infantry) continue;
                int d = distance(u.x, u.y, e.x, e.y);
                if (d == 0 || d > (miner ? 4 : 5)) continue;
                int score = 12 - 2 * d;
                for (const auto& other : o.enemy_units)
                    if (other.is_infantry && distance(e.x, e.y, other.x, other.y) <= 2) ++score;
                if (score > best) { best = score; victim = &e; }
            }
            if (!victim) {
                // A manual move interrupts harvesting. Docking restarts the
                // automatic cycle once a miner finishes its detour.
                if (miner && u.is_idle() && crush_until_.contains(u.id)) {
                    const BotBldgInfo* dock = nullptr;
                    int nearest = INT_MAX;
                    for (const auto& b : o.own_bldgs) {
                        const int d = distance(u.x, u.y, b.x, b.y);
                        if (b.group == Refinery && d < nearest) { nearest = d; dock = &b; }
                    }
                    if (dock) {
                        out.harvester_return({u.id}, dock->id);
                        crush_until_[u.id] = o.tick + 150;
                    }
                }
                continue;
            }
            int dx = victim->x - u.x, dy = victim->y - u.y;
            int x = std::clamp(victim->x + ((dx > 0) - (dx < 0)), 0, o.map_w - 1);
            int y = std::clamp(victim->y + ((dy > 0) - (dy < 0)), 0, o.map_h - 1);
            out.move({u.id}, x, y);
            crush_until_[u.id] = o.tick + 125;
        }
    }

    void command(const BotObs& o, BotActionList& out, int budget) {
        std::map<Target, GroupOrder> groups;
        std::vector<const BotUnitInfo*> scouts;
        BotCoord rally{o.base_x, o.base_y};
        for (const auto& b : o.own_bldgs) {
            if (b.group == Gun) { rally = {b.x + 1, b.y + 1}; break; }
        }
        const auto* focus = shared_target(o);
        direct_vehicles(o, out, budget);
        const int army = std::count_if(o.own_units.begin(), o.own_units.end(), [](const auto& a) { return a.is_combat(); });
        const bool objectives = std::any_of(o.enemy_bldgs.begin(), o.enemy_bldgs.end(),
                                            [](const auto& b) { return b.behavior != 14 && b.behavior != 15; });
        // Let the tower cover the infantry while the first attack is still
        // concentrated. Send the survivors forward as that force breaks up.
        int incoming = 0;
        for (const auto& e : o.enemy_units)
            if (e.is_combat() && distance(e.x, e.y, rally.x, rally.y) <= 19) ++incoming;
        if (incoming >= 6) {
            last_contact_ = o.tick;
            attackers_peak_ = std::max(attackers_peak_, incoming);
        }
        const bool exposed = objectives && o.tick > 3400 && observed_force_ <= 6 && army >= 15;
        const bool repelled = attackers_peak_ >= 10 && incoming <= attackers_peak_ / 3 &&
                              army >= std::max(8, incoming + 4) && o.tick - last_contact_ < 3000;
        if (incoming <= 5 && (repelled || exposed || army >= genes_[Wave].value || (o.tick >= 16000 && army >= 14))) {
            release_until_ = o.tick + 7000;
            attackers_peak_ = 0;
        }
        const bool attack = (release_until_ > o.tick && (incoming <= 5 || army > 2 * incoming)) ||
                            (o.tick >= 28000 && army > 0 && incoming == 0);
        int at_home = 0;
        unsigned scouts_sent = 0;
        for (const auto& u : o.own_units) {
            if (!u.is_combat()) continue;
            if (auto it = crush_until_.find(u.id); it != crush_until_.end() && o.tick < it->second) continue;
            const bool home_guard = !attack || (army > 2 * genes_[Reserve].value &&
                distance(u.x, u.y, rally.x, rally.y) < 10 && at_home++ < genes_[Reserve].value);
            Target chosen{BotActionOp::Guard, -1};
            int best = INT_MIN;
            for (const auto& e : o.enemy_units) {
                if (e.behavior == 2 || e.behavior == 5) continue;
                int dist = distance(u.x, u.y, e.x, e.y);
                if (home_guard && distance(rally.x, rally.y, e.x, e.y) > genes_[GuardRadius].value && dist > 4) continue;
                int score = 110 - 7 * dist + (e.is_combat() ? 20 : 0) + (dist <= 7 ? 45 : 0);
                if (&e == focus) score += 18;
                if (!home_guard && e.behavior == 1 && dist <= 7) score += 30;
                if (e.behavior == 3 && dist <= 8) score += 100;
                score += 20 * (e.max_hp - e.hp) / std::max(1, e.max_hp);
                if (score > best) { best = score; chosen = {BotActionOp::AttackUnit, e.id}; }
            }
            if (!home_guard) for (const auto& b : o.enemy_bldgs) {
                if (b.behavior == 14 || b.behavior == 15) continue;
                int score = 120 - 3 * distance(u.x, u.y, b.x, b.y)
                          + (b.group == Barracks ? 20 : 0) + (b.group == Gun ? 25 : 0)
                          + 20 * (b.max_hp - b.hp) / std::max(1, b.max_hp);
                if (b.group == Refinery) score += 16;
                if (b.group == Yard && genes_[TargetYard].value) score += 30;
                if (score > best) { best = score; chosen = {BotActionOp::AttackBuilding, b.id}; }
            }
            auto previous = orders_.find(u.id);
            if (chosen.id < 0) {
                if (home_guard && (objectives || scouts_sent++ >= 1)) {
                    if (distance(u.x, u.y, rally.x, rally.y) <= 3) continue;
                    chosen = {BotActionOp::Move, -2};
                } else {
                    if (previous == orders_.end() || previous->second.target.id == -2 || o.tick - previous->second.tick >= 1100 ||
                        (u.is_idle() && o.tick - previous->second.tick >= 150)) scouts.push_back(&u);
                    continue;
                }
            }
            if (previous != orders_.end()) {
                uint32_t age = o.tick - previous->second.tick;
                if (previous->second.target == chosen && (!u.is_idle() || age < 125) && age < 1300) continue;
                if (age < 100 && !u.is_idle()) continue;
            }
            auto& group = groups[chosen];
            if (group.units.size() >= 64) continue;
            group.units.push_back(u.id);
            group.priority = std::max(group.priority, std::clamp(best, 0, 220) / 10);
        }
        while (!groups.empty() && static_cast<int>(out.actions.size()) < budget) {
            auto weight = [](const auto& kv) {
                return kv.second.priority + 9 * std::min(12, static_cast<int>(kv.second.units.size()));
            };
            auto next = std::max_element(groups.begin(), groups.end(),
                                         [&](const auto& a, const auto& b) { return weight(a) < weight(b); });
            const Target target = next->first;
            auto& ids = next->second.units;
            for (int id : ids) orders_[id] = {target, o.tick};
            if (target.op == BotActionOp::AttackBuilding) out.attack_building(std::move(ids), target.id);
            else if (target.op == BotActionOp::Move) out.move(std::move(ids), rally.x, rally.y);
            else out.attack_unit(std::move(ids), target.id);
            groups.erase(next);
        }
        // Nearby reinforcements can share a search order. Keep the first two
        // scouts independent so the opening explores more than one route.
        while (!scouts.empty() && static_cast<int>(out.actions.size()) < budget) {
            const auto& lead = *scouts.front();
            int index = scout_sector(o, lead);
            auto& s = sectors_[index];
            std::vector<int> ids;
            std::erase_if(scouts, [&](const BotUnitInfo* u) {
                if (u->id != lead.id && (o.own_units.size() <= 4 || ids.size() >= 8 ||
                    distance(u->x, u->y, lead.x, lead.y) > 8)) return false;
                ids.push_back(u->id);
                orders_[u->id] = {{BotActionOp::Move, index}, o.tick};
                return true;
            });
            out.move(std::move(ids), s.x, s.y);
            s.assigned = o.tick;
        }
    }

public:
    std::string default_params() const override {
        std::string result;
        for (const auto& gene : defaults_) {
            if (!result.empty()) result += ',';
            result += gene.name;
            result += '=';
            result += std::to_string(gene.value);
        }
        return result;
    }
    void set_params(const std::string& params) override {
        std::string_view rest(params);
        while (!rest.empty()) {
            const auto comma = rest.find(',');
            const auto token = rest.substr(0, comma);
            auto eq = token.find('=');
            if (eq != token.npos) {
                const auto number = token.substr(eq + 1);
                int value = 0;
                auto [end, error] = std::from_chars(number.data(), number.data() + number.size(), value);
                if (error == std::errc{} && end == number.data() + number.size())
                    for (auto& gene : genes_)
                        if (token.substr(0, eq) == gene.name) gene.value = std::clamp(value, gene.low, gene.high);
            }
            if (comma == rest.npos) break;
            rest.remove_prefix(comma + 1);
        }
    }
    std::string name() const override { return "s2_v8_openai_b"; }
    void on_match_start(uint8_t, uint8_t, int, int) override {
        release_until_ = 0;
        observed_force_ = 0;
        construction_ = {};
        training_ = {};
        deferred_building_ = -1;
        defer_until_ = 0;
        last_income_or_sale_ = 0;
        attackers_peak_ = 0;
        last_contact_ = 0;
        orders_.clear();
        crush_until_.clear();
        sectors_.clear();
    }
    void decide(const BotObs& o, BotActionList& out) override {
        observe(o);
        const int budget = o.action_budget_remaining;
        if (budget <= 0) return;
        produce(o, out, budget);
        if (static_cast<int>(out.actions.size()) < budget) command(o, out, budget);
    }
};

D2K_REGISTER_LEAGUE_BOT("s2_v8_openai_b", SeasonTwoOpenAIV8B);
}  // namespace
}  // namespace d2k::ai_league
