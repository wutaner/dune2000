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

enum Group { Yard = 0, Slab = 1, Wind = 3, Barracks = 4, Refinery = 7, Gun = 8,
             Outpost = 9, Light = 13, Heavy = 15 };
enum Unit { Infantry = 0, Trooper = 1, Trike = 5, Raider = 6,
            Harvester = 8, Tank = 9 };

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

class SeasonTwoOpenAIV7A final : public LeagueBot {
    // Keep command-line tuning and compiled defaults on the same code path.
    struct Gene {
        const char* name;
        int value, low, high;
    };
    enum Setting { OpeningBarracks, Wave, Contact, TrooperMix, Tower, RetreatRatio, Muster, MusterTime };
    static constexpr std::array<Gene, 8> defaults_{{
        {"barracks", 1, 1, 3}, {"wave", 14, 3, 25}, {"contact", 13, 4, 18},
        {"rifles_per_trooper", 4, 1, 12}, {"early_tower", 0, 0, 2}, {"retreat_ratio", 2, 1, 5},
        {"muster", 67, 12, 100}, {"muster_time", 18500, 3000, 40000}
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
    uint32_t last_income_or_sale_ = 0;
    std::map<int, uint32_t> crush_until_;
    bool opened_with_slab_ = false;
    bool launched_ = false;
    int peak_raid_ = 0;
    int scout_id_ = -1;
    static constexpr int spacing = 6;

    void observe(const BotObs& o) {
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
                if (score > best) { best = score; sell = &b; }
            }
            if (sell) { out.sell_building(sell->id); last_income_or_sale_ = o.tick; }
        }
        if (!buildings[Yard]) {
            for (const auto& u : o.own_units) {
                if (u.behavior == 6 && u.is_idle() && room()) out.deploy(u.id);
            }
        }
        if (!room()) return;
        if (o.bldg_queue_ready) {
            BuildPrefer pref = BuildPrefer::Base;
            for (const auto& b : o.avail_bldgs)
                if (b.type == o.bldg_queue_type) {
                    if (b.group == Refinery) pref = BuildPrefer::Spice;
                    if (b.group == Gun) pref = BuildPrefer::Front;
                }
            out.place_building_auto(o.bldg_queue_type, pref);
        } else if (o.bldg_queue_type < 0) {
            const bool expand = units[Infantry] + units[Trooper] >= 18 || o.total_harvested >= 700 ||
                                (o.tick > 8000 && o.total_credits > 1800);
            const std::pair<int, int> plan[] = {
                {Slab, int(!opened_with_slab_ && !buildings[Wind])},
                {Wind, buildings[Wind] + int(o.low_power)}, {Wind, 1},
                {Barracks, genes_[OpeningBarracks].value}, {Refinery, 1}, {Barracks, 3},
                {Gun, genes_[Tower].value}, {Refinery, 2}, {Wind, 2}, {Refinery, 3},
                {Wind, 3}, {Heavy, 1}, {Gun, 1}, {Light, 1}, {Heavy, 2}
            };
            for (const auto& [group, count] : plan) {
                if (!expand && group == Refinery && count > 2) break;
                if (buildings[group] >= count) continue;
                auto available = std::find_if(o.avail_bldgs.begin(), o.avail_bldgs.end(),
                                              [&](const auto& b) { return b.group == group; });
                if (available == o.avail_bldgs.end()) continue;
                int x = 0, y = 0;
                BuildPrefer prefer = group == Refinery ? BuildPrefer::Spice :
                                     group == Gun ? BuildPrefer::Front : BuildPrefer::Base;
                if (!o.find_build_spot(available->type, prefer, x, y)) continue;
                out.start_building(available->type);
                if (group == Slab) opened_with_slab_ = true;
                break;
            }
        }
        auto train = [&](int type) {
            if (!room()) return false;
            for (const auto& u : o.avail_units)
                if (u.type == type) { out.train_unit(type); return true; }
            return false;
        };
        bool infantry_busy = false, heavy_busy = false, light_busy = false;
        for (const auto& q : o.unit_queues) {
            if (q.type <= 4) infantry_busy = true;
            else if (q.type <= 7) light_busy = true;
            else if (q.type <= 17) heavy_busy = true;
        }
        if (!heavy_busy && buildings[Heavy] && !units[Harvester]) train(Harvester);
        if (!infantry_busy && (units[Trooper] * genes_[TrooperMix].value >= units[Infantry] || !train(Trooper)))
            train(Infantry);
        if (!heavy_busy && buildings[Heavy] && units[Harvester]) train(Tank + o.house);
        if (!light_busy && o.total_credits >= 1200) train(o.house == 2 ? Raider : Trike);
        if (room() && o.upgrading_group < 0 && buildings[Refinery] >= 2 && o.total_credits > 650) {
            for (const auto& upgrade : o.upgradeable_bldgs)
                if (upgrade.group == Barracks && upgrade.level == 0) {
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
        const BotCoord rally{(3 * home_.x + o.map_w / 2) / 4, (3 * home_.y + o.map_h / 2) / 4};
        int assembling = 0;
        for (const auto& u : o.own_units)
            if (u.is_combat() && distance(u.x, u.y, rally.x, rally.y) <= 12) ++assembling;
        // Send one member ahead to reveal the defenders while the main force assembles.
        if (!launched_ && assembling >= 5 && o.enemy_bldgs.empty()) {
            const BotUnitInfo* scout = nullptr;
            for (const auto& unit : o.own_units) {
                if (!unit.is_combat()) continue;
                if (unit.id == scout_id_) {
                    scout = &unit;
                    break;
                }
                if (!scout || (!unit.is_infantry && scout->is_infantry)) scout = &unit;
            }
            if (scout) scout_id_ = scout->id;
        }
        int garrison = 0;
        for (const auto& enemy : o.enemy_units)
            if (enemy.is_combat()) garrison += enemy.is_infantry ? 1 : 3;
        const bool open_base = !o.enemy_bldgs.empty() && assembling >= 23 + 2 * garrison;
        int raiders = 0;
        for (const auto& enemy : o.enemy_units)
            if (enemy.is_combat() && distance(enemy.x, enemy.y, rally.x, rally.y) <= 20)
                raiders += enemy.is_infantry ? 1 : 3;
        peak_raid_ = std::max(peak_raid_, raiders);
        const bool counterattack = peak_raid_ >= 5 && 3 * raiders <= peak_raid_ && assembling >= 20;
        if (open_base || counterattack || o.own_units.size() >= static_cast<size_t>(genes_[Muster].value) ||
            o.tick > static_cast<uint32_t>(genes_[MusterTime].value)) launched_ = true;
        const auto* focus = shared_target(o);
        direct_vehicles(o, out, budget);
        if (assembling >= genes_[Wave].value || o.tick > release_until_ + 1050) release_until_ = o.tick + 500;
        for (const auto& u : o.own_units) {
            if (!u.is_combat()) continue;
            if (auto it = crush_until_.find(u.id); it != crush_until_.end() && o.tick < it->second) continue;
            Target chosen{BotActionOp::Guard, -1};
            int best = INT_MIN;
            for (const auto& b : o.enemy_bldgs) {
                if (b.behavior == 14 || b.behavior == 15) continue;
                int score = 95 - 2 * distance(u.x, u.y, b.x, b.y)
                            + (b.group == Yard ? 30 : 0) + (b.group == Barracks ? 40 : 0)
                            + 32 * (b.max_hp - b.hp) / std::max(1, b.max_hp);
                if (launched_ && score > best) { best = score; chosen = {BotActionOp::AttackBuilding, b.id}; }
            }
            int attackers = 0;
            for (const auto& e : o.enemy_units) {
                if (e.behavior == 2 || e.behavior == 5) continue;
                int d = distance(u.x, u.y, e.x, e.y);
                if (!launched_ && distance(e.x, e.y, rally.x, rally.y) > 12) continue;
                int score = 60 - 3 * d;
                if (e.behavior == 6) score += 140;
                if (e.behavior == 3 || e.behavior == 4) score += 85;
                if (e.behavior == 1) score += d <= 12 ? 66 : 25;
                if (e.is_combat() && d <= 8) attackers += e.is_infantry ? 1 : 3;
                if (e.is_combat() && d <= genes_[Contact].value) {
                    if (&e == focus) score += 70;
                    score += 130 + 38 * (e.max_hp - e.hp) / std::max(1, e.max_hp);
                    if (u.type == Trooper && !e.is_infantry) score += 15;
                    if (u.type == Infantry && e.is_infantry) score += 15;
                }
                if (score > best) { best = score; chosen = {BotActionOp::AttackUnit, e.id}; }
            }
            auto previous = orders_.find(u.id);
            constexpr int regroup = -2;
            // A small vanguard can pull back to its nearest supporting group.
            if (u.is_infantry && attackers >= 4 && distance(u.x, u.y, rally.x, rally.y) > 12) {
                int allies = 0, nearest = INT_MAX;
                const BotUnitInfo* support = nullptr;
                for (const auto& a : o.own_units) {
                    if (!a.is_combat()) continue;
                    int d = distance(u.x, u.y, a.x, a.y);
                    if (d <= 6) allies += a.is_infantry ? 1 : 3;
                    if (d > 4 && d < nearest &&
                        distance(a.x, a.y, rally.x, rally.y) < distance(u.x, u.y, rally.x, rally.y)) {
                        nearest = d;
                        support = &a;
                    }
                }
                if (support && attackers > allies * genes_[RetreatRatio].value)
                    chosen = {BotActionOp::Retreat, support->y * o.map_w + support->x};
            }
            if (!launched_ && u.id != scout_id_ && chosen.id < 0) {
                if (distance(u.x, u.y, rally.x, rally.y) <= 4) continue;
                chosen = {BotActionOp::Move, regroup};
            } else if (u.id != scout_id_ && u.is_infantry && best < 90 && o.tick > release_until_ && o.own_units.size() > 4 &&
                distance(u.x, u.y, rally.x, rally.y) <= 15) {
                if (distance(u.x, u.y, rally.x, rally.y) <= 3 && u.is_idle()) continue;
                chosen = {BotActionOp::Move, regroup};
            } else if (chosen.id < 0) {
                if (previous == orders_.end() || previous->second.target.id == regroup || o.tick - previous->second.tick >= 1500 ||
                    (u.is_idle() && o.tick - previous->second.tick >= 100)) scouts.push_back(&u);
                continue;
            }
            if (previous != orders_.end()) {
                uint32_t age = o.tick - previous->second.tick;
                if (previous->second.target == chosen && (!u.is_idle() || age < 150) && age < 750) continue;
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
            else if (target.op == BotActionOp::Retreat)
                out.move(std::move(ids), target.id % o.map_w, target.id / o.map_w);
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
    std::string name() const override { return "s2_v7_openai_a"; }
    void on_match_start(uint8_t, uint8_t, int, int) override {
        release_until_ = 0;
        last_income_or_sale_ = 0;
        orders_.clear();
        crush_until_.clear();
        opened_with_slab_ = false;
        launched_ = false;
        peak_raid_ = 0;
        scout_id_ = -1;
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

D2K_REGISTER_LEAGUE_BOT("s2_v7_openai_a", SeasonTwoOpenAIV7A);
}  // namespace
}  // namespace d2k::ai_league
