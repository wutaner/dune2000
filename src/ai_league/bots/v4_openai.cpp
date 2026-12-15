#include "ai_league/bot_api.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cstdlib>
#include <map>

namespace d2k::ai_league {
namespace {

// Building groups and unit types from Templates.bin (groups span all houses).
enum Group { Yard = 0, Slab = 1, LargeSlab = 2, Wind = 3, Barracks = 4,
             Refinery = 7, Gun = 8, Outpost = 9, Rocket = 10, AirAtreides = 11,
             Air = 12, Light = 13, Heavy = 15, Research = 18, Palace = 19 };
enum Unit { Infantry = 0, Trooper = 1, Engineer = 2, Trike = 5, Raider = 6, Harvester = 8,
            Tank = 9, Sonic = 16, Devastator = 17, Carryall = 18,
            AtreidesCarryall = 19, Ornithopter = 20, Fremen = 21, Saboteur = 23, DeathHand = 24 };

int distance(int x, int y, int xx, int yy) {
    return std::abs(x - xx) + std::abs(y - yy);
}

class OpenAIBotV4 final : public LeagueBot {
    struct Order {
        int target = -1;
        bool building = false;
        uint32_t tick = 0;
        uint32_t withdrawing_until = 0;
    };
    static constexpr int rally_order = -2;
    std::map<int, Order> orders_;

    struct Sector {
        BotCoord center;
        int last_visit = -1;
        int assigned = -1;
    };
    std::vector<Sector> search_;
    BotCoord home_{};
    int columns_ = 0;
    static constexpr int spacing = 6;

    void observe_routes(const BotObs& o) {
        if (search_.empty()) {
            home_ = {o.base_x, o.base_y};
            columns_ = (o.map_w + spacing - 1) / spacing;
            for (int y = 0; y < o.map_h; y += spacing)
                for (int x = 0; x < o.map_w; x += spacing)
                    search_.push_back({{std::min(x + spacing / 2, o.map_w - 1),
                                        std::min(y + spacing / 2, o.map_h - 1)}});
        }
        for (const auto& u : o.own_units) {
            if (u.x < 0 || u.x >= o.map_w || u.y < 0 || u.y >= o.map_h) continue;
            search_[u.y / spacing * columns_ + u.x / spacing].last_visit = o.tick;
        }
    }

    BotCoord scout(const BotObs& o, const BotUnitInfo& u) {
        // Probe the other possible corners first, then sweep even after the
        // SDK's sparse list of unexplored sample points has emptied.
        const int far_x = o.map_w - 1 - home_.x;
        const int far_y = o.map_h - 1 - home_.y;
        int best = INT_MAX;
        Sector* next = &search_.front();
        for (auto& s : search_) {
            const auto p = s.center;
            int hint = std::min({distance(p.x, p.y, far_x, far_y),
                                 distance(p.x, p.y, far_x, home_.y) + 12,
                                 distance(p.x, p.y, home_.x, far_y) + 12});
            int score = distance(u.x, u.y, p.x, p.y) + 4 * hint;
            if (s.last_visit >= 0) score += 1000 + s.last_visit / 100;
            if (s.assigned >= 0 && static_cast<int>(o.tick) - s.assigned < 1250) score += 600;
            if (score < best) { best = score; next = &s; }
        }
        next->assigned = o.tick;
        return next->center;
    }

    uint32_t release_until_ = 0;
    int pad_for_ = -1;

    void produce(const BotObs& o, BotActionList& out) {
        std::array<int, 256> buildings{}, units{};
        for (const auto& b : o.own_bldgs) ++buildings[b.group];
        for (const auto& u : o.own_units) ++units[u.type];
        auto build = [&](int group, int count) {
            if (buildings[group] >= count) return false;
            for (const auto& b : o.avail_bldgs) {
                if (b.group != group) continue;
                // Foundation for a long-lived power plant or a second refinery.
                // Remember its group because concrete becomes terrain on placement.
                if (buildings[Refinery] && (group == Wind || group == Refinery) &&
                    pad_for_ != group && !o.low_power) {
                    const BotAvailBldg* pad = nullptr;
                    for (const auto& p : o.avail_bldgs)
                        if (p.group == LargeSlab || (!pad && p.group == Slab)) pad = &p;
                    if (pad) {
                        pad_for_ = group;
                        out.start_building(pad->type);
                        return true;
                    }
                }
                pad_for_ = -1;
                out.start_building(b.type);
                return true;
            }
            return false;
        };
        if (o.bldg_queue_ready) {
            auto pref = BuildPrefer::Base;
            for (const auto& b : o.avail_bldgs) {
                if (b.type != o.bldg_queue_type) continue;
                if (b.group == Refinery || ((b.group == Slab || b.group == LargeSlab) && pad_for_ == Refinery))
                    pref = BuildPrefer::Spice;
                if (b.group == Gun || b.group == Rocket) pref = BuildPrefer::Front;
            }
            out.place_building_auto(o.bldg_queue_type, pref);
        } else if (o.bldg_queue_type < 0) {
            bool threatened = std::any_of(o.enemy_units.begin(), o.enemy_units.end(), [&](const auto& e) {
                return e.is_combat() && distance(e.x, e.y, o.base_x, o.base_y) < 12;
            });
            const bool exposed = threatened && units[Infantry] + units[Trooper] < 3;
            const std::pair<int, int> plan[] = {
                {Wind, buildings[Wind] + int(o.low_power)}, {Wind, 1}, {Barracks, 3}, {Refinery, 1},
                {Gun, int(exposed)}, {Refinery, 2}, {Wind, 2},
                {Light, 1}, {Refinery, 3}, {Heavy, 1}, {Outpost, 1},
                {Wind, 3}, {o.house == 0 ? AirAtreides : Air, 1}, {Heavy, 2}, {Gun, 1},
                {Wind, 4}, {Research, 1}, {Palace + o.house, 1}
            };
            for (const auto& [group, count] : plan)
                if (build(group, count)) break;
        }
        if (o.upgrading_group < 0 && buildings[Barracks]) {
            for (const auto& up : o.upgradeable_bldgs) {
                if (up.level != 0) continue;
                const bool infantry_upgrade = up.group == Barracks && buildings[Refinery] >= 2 && o.total_credits > 600;
                if (infantry_upgrade || (up.group == AirAtreides && o.total_credits > 1200)) {
                    out.upgrade_building(up.type);
                    break;
                }
            }
        }
        auto train = [&](int type) {
            for (const auto& u : o.avail_units) {
                if (u.type != type) continue;
                out.train_unit(type);
                return true;
            }
            return false;
        };
        bool foot = false, light = false, heavy = false, air = false;
        for (const auto& q : o.unit_queues) {
            if (q.type <= 4) foot = true;
            else if (q.type <= 7) light = true;
            else if (q.type <= 17) heavy = true;
            else if (q.type == Carryall || q.type == AtreidesCarryall) air = true;
        }
        if (!heavy && buildings[Heavy]) {
            const int tank = Tank + o.house;
            const int specialist = o.house == 0 ? Sonic : Devastator;
            if (!units[Harvester]) train(Harvester);
            else if (o.house == 2 || units[specialist] >= units[tank] / 3 || !train(specialist))
                train(tank);
        }
        if (!foot && (o.total_credits > 150 || units[Infantry] < 3)) {
            const bool capture = !o.enemy_bldgs.empty() && !units[Engineer] &&
                                 units[Infantry] >= 10 && o.total_credits >= 1000;
            if (!(capture && train(Engineer)) &&
                (units[Trooper] * 3 >= units[Infantry] || !train(Trooper))) train(Infantry);
        }
        if (!light && o.total_credits > 350) train(o.house == 2 ? Raider : Trike);
        if (!air && units[Carryall] + units[AtreidesCarryall] < 2)
            train(o.house == 0 ? AtreidesCarryall : Carryall);
        for (const auto& h : o.own_units) {
            if (h.type != Harvester || !h.spice_carried || h.hp * 2 >= h.max_hp ||
                !h.is_harvesting() || o.tick % 100 != 0) continue;
            const bool danger = std::any_of(o.enemy_units.begin(), o.enemy_units.end(), [&](const auto& e) {
                return e.is_combat() && distance(h.x, h.y, e.x, e.y) < 8;
            });
            if (!danger) continue;
            const BotBldgInfo* nearest = nullptr;
            for (const auto& b : o.own_bldgs) {
                if (b.group != Refinery) continue;
                if (!nearest || distance(h.x, h.y, b.x, b.y) < distance(h.x, h.y, nearest->x, nearest->y))
                    nearest = &b;
            }
            if (nearest) out.harvester_return({h.id}, nearest->id);
        }
        for (const auto& b : o.own_bldgs)
            if (!b.repairing && b.hp < b.max_hp / 2 && o.total_credits > 200)
                out.repair_building(b.id);
    }

    void use_specials(const BotObs& o, BotActionList& out) {
        for (const auto& q : o.unit_queues) {
            if (!q.ready) continue;
            if (q.type == Fremen || q.type == Saboteur) {
                out.special_weapon(q.type == Fremen ? 12 : 4, o.base_x, o.base_y);
                continue;
            }
            if (q.type != Ornithopter && q.type != DeathHand) continue;
            const BotBldgInfo* target = nullptr;
            int best = INT_MIN;
            for (const auto& b : o.enemy_bldgs) {
                if (b.behavior == 14 || b.behavior == 15) continue;
                int score = b.group == Yard ? 4 : 0;
                for (const auto& other : o.enemy_bldgs)
                    if (distance(b.x, b.y, other.x, other.y) < 7) ++score;
                for (const auto& ally : o.own_units)
                    if (distance(b.x, b.y, ally.x, ally.y) < 5) --score;
                if (score > best) { best = score; target = &b; }
            }
            if (target && best > 0)
                out.special_weapon(q.type == DeathHand ? 10 : 9, target->x, target->y);
        }
    }

    void fight(const BotObs& o, BotActionList& out) {
        // New infantry assembles at the front of the base until a squad is ready.
        BotCoord front{(3 * home_.x + o.map_w / 2) / 4, (3 * home_.y + o.map_h / 2) / 4};
        int assembling = 0;
        for (const auto& u : o.own_units)
            if (u.is_combat() && distance(u.x, u.y, front.x, front.y) <= 11) ++assembling;
        // A depleted squad must eventually leave even if reinforcements have stopped.
        if (assembling >= 10 || o.tick > release_until_ + 1100) release_until_ = o.tick + 550;
        for (const auto& u : o.own_units) {
            if (u.behavior == 6) out.deploy(u.id);
            const bool infiltrator = u.type == Engineer || u.type == Saboteur;
            if (!u.is_combat() && !infiltrator) continue;
            const bool rally = u.is_infantry && !infiltrator && o.own_units.size() > 4 &&
                               distance(u.x, u.y, front.x, front.y) < 15 && o.tick > release_until_;
            int best = INT_MIN, target = -1;
            bool building = false;
            for (const auto& b : o.enemy_bldgs) {
                if (b.group == Slab || b.group == LargeSlab || b.behavior == 14) continue;
                int score = 95 - 2 * distance(u.x, u.y, b.x, b.y)
                            + (b.group == Yard ? 30 : 0) + (b.group == Barracks ? 40 : 0)
                            + (b.group == Heavy ? 20 : 0)
                            + 32 * (b.max_hp - b.hp) / std::max(1, b.max_hp);
                if (score > best) { best = score; target = b.id; building = true; }
            }
            const BotUnitInfo* close_threat = nullptr;
            int closest = 4;
            int hostile_strength = 0;
            for (const auto& e : o.enemy_units) {
                if (e.behavior == 2 || e.behavior == 5 || infiltrator) continue;
                int d = distance(u.x, u.y, e.x, e.y);
                int score = 60 - 3 * d + (e.behavior == 6 ? 140 : 0);
                if (e.type == Engineer || e.type == Saboteur) score += 80;
                if (e.behavior == 1) score += d <= 12 ? 66 : 25;
                if (e.is_combat() && d < closest) { closest = d; close_threat = &e; }
                if (e.is_combat() && d <= 11) {
                    if (d <= 8) hostile_strength += e.is_infantry ? 1 : 3;
                    score += 130 + 38 * (e.max_hp - e.hp) / std::max(1, e.max_hp);
                    if (distance(e.x, e.y, o.base_x, o.base_y) < 10) score += 35;
                    if (u.type == Trooper && !e.is_infantry) score += 15;
                    if (u.type == Infantry && e.is_infantry) score += 15;
                }
                if (e.behavior == 1 && (u.type == Trike || u.type == Raider)) score += 95;
                if (score > best) { best = score; target = e.id; building = false; }
            }
            auto& last = orders_[u.id];
            if (o.tick < last.withdrawing_until) continue;
            // Fall back to supporting troops when the point unit meets a superior force.
            if (u.is_infantry && hostile_strength >= 4 && distance(u.x, u.y, front.x, front.y) > 12) {
                int friendly_strength = 0;
                const BotUnitInfo* support = nullptr;
                int nearest = INT_MAX;
                for (const auto& ally : o.own_units) {
                    if (!ally.is_combat()) continue;
                    const int d = distance(u.x, u.y, ally.x, ally.y);
                    if (d <= 6) friendly_strength += ally.is_infantry ? 1 : 3;
                    if (d > 4 && d < nearest &&
                        distance(ally.x, ally.y, front.x, front.y) < distance(u.x, u.y, front.x, front.y)) {
                        support = &ally;
                        nearest = d;
                    }
                }
                if (support && hostile_strength > friendly_strength * 2) {
                    out.move({u.id}, support->x, support->y);
                    last = {-1, false, o.tick, o.tick + 100};
                    continue;
                }
            }
            if (rally && best < 90) {
                if (distance(u.x, u.y, front.x, front.y) > 3) {
                    if (u.is_idle() || last.target != rally_order || o.tick - last.tick > 300) {
                        out.move({u.id}, front.x, front.y);
                        last = {rally_order, false, o.tick};
                    }
                } else if (last.target != rally_order || !u.is_idle()) {
                    out.guard({u.id});
                    last = {rally_order, false, o.tick};
                }
                continue;
            }
            if (close_threat && !u.is_infantry && u.hp * 4 < u.max_hp &&
                std::any_of(o.own_units.begin(), o.own_units.end(), [&](const auto& ally) {
                    return ally.id != u.id && ally.is_combat() && ally.hp * 2 >= ally.max_hp &&
                           distance(u.x, u.y, ally.x, ally.y) <= 6;
                })) {
                // Buy a wounded vehicle a few tiles of space before reacquiring.
                int dx = u.x - close_threat->x, dy = u.y - close_threat->y;
                if (dx == 0 && dy == 0) { dx = home_.x - u.x; dy = home_.y - u.y; }
                int x = std::clamp(u.x + 5 * ((dx > 0) - (dx < 0)), 0, o.map_w - 1);
                int y = std::clamp(u.y + 5 * ((dy > 0) - (dy < 0)), 0, o.map_h - 1);
                if (x != u.x || y != u.y) {
                    out.move({u.id}, x, y);
                    last = {-1, false, o.tick, o.tick + 100};
                    continue;
                }
            }
            if (target >= 0) {
                if (target != last.target || building != last.building || u.is_idle()
                    || o.tick - last.tick >= 350) {
                    if (building) out.attack_building({u.id}, target);
                    else out.attack_unit({u.id}, target);
                    last = {target, building, o.tick};
                }
            } else if (u.is_idle() || o.tick - last.tick >= 1250) {
                const auto p = scout(o, u);
                out.move({u.id}, p.x, p.y);
                last = {-1, false, o.tick};
            }
        }
    }

public:
    std::string name() const override { return "v4_openai"; }
    void on_match_start(uint8_t, uint8_t, int, int) override {
        orders_.clear();
        search_.clear();
        release_until_ = 0;
        pad_for_ = -1;
    }
    void decide(const BotObs& o, BotActionList& out) override {
        produce(o, out);
        observe_routes(o);
        fight(o, out);
        use_specials(o, out);
    }
};

D2K_REGISTER_LEAGUE_BOT("v4_openai", OpenAIBotV4);
}  // namespace
}  // namespace d2k::ai_league
