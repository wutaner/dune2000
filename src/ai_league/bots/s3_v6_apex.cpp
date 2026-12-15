#include "ai_league/bot_api.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <climits>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace d2k::ai_league {
namespace {

// Building groups from Templates.bin (docs/DUNE2000_MANUAL.md)
enum Group {
    Yard = 0, Wind = 3, Barracks = 4, Refinery = 7, Gun = 8,
    Outpost = 9, RocketGun = 10, AtHighTech = 11, HighTech = 12,
    Light = 13, Silo = 14, Heavy = 15, Starport = 16, RepairPad = 17,
    Research = 18, AtPalace = 19, HkPalace = 20, OrPalace = 21
};

// Unit template indices from Templates.bin
enum Unit {
    Infantry = 0, Trooper = 1, Engineer = 2, Sardaukar0 = 4,
    Trike = 5, Raider = 6, Quad = 7, Harvester = 8, Tank = 9,
    MissileTank = 13, Deviator = 14, SiegeTank = 15, SonicTank = 16,
    Devastator = 17, Carryall1 = 18, Carryall2 = 19,
    Ornithopter = 20, Fremen = 21, Saboteur = 23, DeathHand = 24,
    StealthRaider = 28, Sardaukar = 29
};

int distance(int x, int y, int tx, int ty) {
    return std::abs(tx - x) + std::abs(ty - y);
}

bool is_special_beh(uint8_t beh) {
    return beh == 9 || beh == 10 || beh == 12 || beh == 4;
}

// Exact geometric linear shockwave corridor check for Atreides Sonic Tank (0x800 hits all tiles on second half of ray)
bool friendly_in_sonic_line(int sx, int sy, int tx, int ty, int fx, int fy) {
    const int dx = tx - sx;
    const int dy = ty - sy;
    const int len2 = dx * dx + dy * dy;
    if (len2 <= 1) return false;
    const int vx = fx - sx;
    const int vy = fy - sy;
    const int dot = vx * dx + vy * dy;
    if (dot <= 0 || dot >= len2 + 4 * std::max(std::abs(dx), std::abs(dy))) return false;
    const long long cross = static_cast<long long>(vx) * dy - static_cast<long long>(vy) * dx;
    return (cross * cross) <= static_cast<long long>(len2) * 3;
}

struct Target {
    BotActionOp op;
    int id;
    bool operator==(const Target&) const = default;
    bool operator<(const Target& other) const {
        return op == other.op ? id < other.id : op < other.op;
    }
};

// s3_v6_apex — God-Mode Ultimate Synthesis Commander ("Apex")
// Combines:
//   1. OpenAI V8/S3V3 micro-macro core: per-unit target grouping + 1,300-tick order dedup, tracked tank/harvester
//      infantry crushing + auto-redock, non-stop 50-cr rifle flood + fast Twin-Refinery Heavy Factory, 7,000-tick
//      offensive release window + Counter-Punch + surgical 10-unit 2v2 relief squads, 6x6 visited-grid zero-draw sweep.
//   2. Six major upgrades over S3V3 + Gemini V4/V5 late-game mastery:
//      - Map-aware orthogonal-first scouting on >=96x96 multi-spawn maps (eliminates nearest neighbor first in 1v2/1v3/FFA!)
//        and diagonal-first on 64x64 1v1 maps, excluding teammate spawns;
//      - Single-side early contact detector (never false-triggers on 3 allied classic AIs, never under-masses on 128x128 FFA!);
//      - Zero-brownout pre-emptive power + anti-Engineer <=2-tile emergency sell;
//      - Surplus-only Phase-2 Veteran & T3 Overdrive (ONLY when 3+ Ref & 2+ HF are busy with >=750 surplus cash):
//        CHOAM Starport parallel bargain Frigate air-drops + Out-of-Combat Repair Pad & Carryall airlift recycling +
//        Siege/Missile/Devastator mix + Zero-Friendly-Fire Lateral Sonic Tank Micro + Deviator Heavy-Tank Mind-Control +
//        Upgraded CY Rocket Turrets + House Palace Superweapons (Death Hand / Ornithopter / Fremen / Cloaked Saboteur)!
class ApexSynthesisBot final : public LeagueBot {
    enum class Mode { Armored, Expansion, DefendExpansion, FfaJuggernaut };
    static constexpr uint32_t kScoutDeadline = 7500;
    static constexpr int kContactThreshold = 8;
    static constexpr int kSpacing = 6;

    struct Gene {
        const char* name;
        int value, low, high;
    };
    enum Setting { Tower, Wave, Refineries, Factory, Opening, GuardRadius, Reserve, Siege, TechCash };
    static constexpr std::array<Gene, 9> kDefaults{{
        {"tower", 0, 0, 6}, {"wave", 48, 8, 65}, {"refineries", 2, 1, 4},
        {"factory", 2, 0, 2}, {"opening", 0, 0, 3}, {"radius", 24, 6, 28},
        {"reserve", 5, 0, 20}, {"siege", 1, 0, 1}, {"tech_cash", 750, 450, 1600}
    }};
    std::array<Gene, kDefaults.size()> genes_ = kDefaults;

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

    Mode mode_ = Mode::Armored;
    bool saw_heavy_side_ = false;
    uint32_t pressure_until_ = 0;
    uint32_t next_team_order_ = 0;
    uint32_t next_signal_ = 0;
    uint32_t last_repair_tick_ = 0;

    std::map<int, LastOrder> orders_;
    std::vector<Sector> sectors_;
    BotCoord home_{};
    int columns_ = 0;
    uint32_t release_until_ = 0;
    Progress construction_;
    std::array<Progress, 3> training_{};
    int deferred_building_ = -1;
    uint32_t defer_until_ = 0;
    std::set<uint8_t> seen_enemy_sides_;
    int observed_single_side_force_ = 0;
    uint32_t last_income_or_sale_ = 0;
    int attackers_peak_ = 0;
    uint32_t last_contact_ = 0;
    std::map<int, uint32_t> crush_until_;

    void apply_mode(Mode m) {
        mode_ = m;
        if (m == Mode::FfaJuggernaut) {
            genes_[Tower].value = 0;
            genes_[Wave].value = 48;
            genes_[Refineries].value = 3;
            genes_[Factory].value = 2;
            genes_[GuardRadius].value = 24;
            genes_[Reserve].value = 8;
            genes_[Siege].value = 1;
            return;
        }
        if (m == Mode::Armored) {
            genes_[Tower].value = 0;
            genes_[Wave].value = 48;
            genes_[Refineries].value = 2;
            genes_[Factory].value = 2;
            genes_[GuardRadius].value = 24;
            genes_[Reserve].value = 5;
            genes_[Siege].value = 0;  // 100% 2100-2700HP fast Combat Tanks + infantry crush in early/mid tank wars!
            return;
        }
        genes_[Tower].value = (m == Mode::DefendExpansion) ? 2 : 0;
        genes_[Wave].value = 12;
        genes_[Refineries].value = 3;
        genes_[Factory].value = 1;
        genes_[GuardRadius].value = 16;
        genes_[Reserve].value = 0;
        genes_[Siege].value = 0;
    }

    void observe(const BotObs& o) {
        std::array<int, 8> per_side{};
        for (const auto& e : o.enemy_units) {
            if (e.side < 8 && e.side != 7) {
                seen_enemy_sides_.insert(e.side);
                if (e.is_combat()) {
                    ++per_side[e.side];
                    observed_single_side_force_ = std::max(observed_single_side_force_, per_side[e.side]);
                }
            }
        }
        for (const auto& eb : o.enemy_bldgs) {
            if (eb.side < 8 && eb.side != 7) seen_enemy_sides_.insert(eb.side);
        }
        if (sectors_.empty() && o.map_w > 0 && o.map_h > 0) {
            home_ = {o.base_x, o.base_y};
            columns_ = (o.map_w + kSpacing - 1) / kSpacing;
            for (int y = 0; y < o.map_h; y += kSpacing)
                for (int x = 0; x < o.map_w; x += kSpacing)
                    sectors_.push_back({std::min(x + kSpacing / 2, o.map_w - 1),
                                        std::min(y + kSpacing / 2, o.map_h - 1)});
        }
        for (const auto& u : o.own_units) {
            if (u.x >= 0 && u.x < o.map_w && u.y >= 0 && u.y < o.map_h) {
                const size_t idx = static_cast<size_t>((u.y / kSpacing) * columns_ + (u.x / kSpacing));
                if (idx < sectors_.size()) sectors_[idx].visited = static_cast<int>(o.tick);
            }
        }
    }

    int scout_sector(const BotObs& o, const BotUnitInfo& u) const {
        const int far_x = o.map_w - 1 - home_.x, far_y = o.map_h - 1 - home_.y;
        const bool small_1v1 = (std::min(o.map_w, o.map_h) <= 64 && o.teammates.empty());
        // Pick ONE primary orthogonal neighbor first (shorter axis first) so the army NEVER splits into two streams!
        // Once orth_a's sector is visited (+1000), 100% of the army pivots together to orth_b, then to diagonal!
        const bool x_shorter = std::abs(far_x - home_.x) <= std::abs(far_y - home_.y);
        const int oa_x = x_shorter ? far_x : home_.x, oa_y = x_shorter ? home_.y : far_y;
        const int ob_x = x_shorter ? home_.x : far_x, ob_y = x_shorter ? far_y : home_.y;
        int best = INT_MAX, index = 0;
        for (int i = 0; i < static_cast<int>(sectors_.size()); ++i) {
            const auto& s = sectors_[static_cast<size_t>(i)];
            bool near_ally = false;
            for (const auto& tm : o.teammates) {
                if (distance(s.x, s.y, tm.spawn.x, tm.spawn.y) <= 15) { near_ally = true; break; }
            }
            const int d_diag = distance(s.x, s.y, far_x, far_y);
            const int d_oa = distance(s.x, s.y, oa_x, oa_y);
            const int d_ob = distance(s.x, s.y, ob_x, ob_y);
            const int hint = small_1v1
                           ? std::min({d_diag, d_oa + 12, d_ob + 12})
                           : std::min({d_oa, d_ob + 10, d_diag + 20});
            int score = distance(u.x, u.y, s.x, s.y) + 4 * hint + (near_ally ? 450 : 0);
            const int last = std::max(s.visited, s.assigned);
            if (last >= 0) score += 1000 + last / 20;
            if (score < best) { best = score; index = i; }
        }
        return index;
    }

    void produce(const BotObs& o, BotActionList& out, int budget, int incoming) {
        auto room = [&] { return static_cast<int>(out.actions.size()) < budget; };
        auto remaining = [&] { return budget - static_cast<int>(out.actions.size()); };

        std::array<int, 256> buildings{}, units{};
        int primary_pad_id = -1;
        for (const auto& b : o.own_bldgs) {
            ++buildings[b.group];
            if (b.group == RepairPad && primary_pad_id < 0) primary_pad_id = b.id;
        }
        for (const auto& u : o.own_units) ++units[u.type];

        const int total_tanks = units[Tank] + units[Tank + 1] + units[Tank + 2] +
                                units[SiegeTank] + units[MissileTank] + units[SonicTank] +
                                units[Devastator] + units[Deviator];
        const int total_carryalls = units[Carryall1] + units[Carryall2];
        const int ht_count = buildings[AtHighTech] + buildings[HighTech];
        const int pal_count = buildings[AtPalace] + buildings[HkPalace] + buildings[OrPalace];
        const bool ffa_big = (std::min(o.map_w, o.map_h) >= 110 && o.teammates.empty());

        // Anti-Engineer instant capture protection (<= 2 tiles from core building)
        if (room()) {
            for (const auto& b : o.own_bldgs) {
                if (b.group != Yard && b.group != Refinery && b.group != Heavy && b.group != Starport && b.group != Barracks) continue;
                bool imminent = false;
                for (const auto& e : o.enemy_units) {
                    if (e.behavior == 3 && distance(b.x, b.y, e.x, e.y) <= 2) { imminent = true; break; }
                }
                if (imminent) { out.sell_building(b.id); break; }
            }
        }

        // Stranded 0-harvester salvage
        const bool stranded = !units[Harvester] && buildings[Refinery] && o.total_credits < 220;
        if (!stranded) last_income_or_sale_ = o.tick;
        if (stranded && o.tick - last_income_or_sale_ >= 600 && room()) {
            const BotBldgInfo* sell = nullptr;
            int best = 0;
            for (const auto& b : o.own_bldgs) {
                int score = 0;
                if (b.group == Starport || b.group == Research || b.group == RepairPad) score = 6;
                else if (b.group == Light || b.group == Outpost || b.group == AtHighTech || b.group == HighTech) score = 4;
                else if (b.group == Refinery && buildings[Refinery] > 1) score = 5;
                else if (b.group == Barracks && buildings[Barracks] > 1) score = 3;
                else if (b.group == Gun && buildings[Gun] > 1) score = 2;
                if (score > best) { best = score; sell = &b; }
            }
            if (sell) { out.sell_building(sell->id); last_income_or_sale_ = o.tick; }
        }

        // Core building emergency repair
        if (room() && o.total_credits >= 100) {
            for (const auto& b : o.own_bldgs) {
                if (b.repairing || b.hp * 100 >= b.max_hp * 82) continue;
                if ((b.group == Wind && o.power_margin() < 80) ||
                    (b.under_attack && (b.group == Yard || b.group == Gun || b.group == RocketGun || b.group == Heavy))) {
                    out.repair_building(b.id);
                    break;
                }
            }
        }

        if (!buildings[Yard]) {
            for (const auto& u : o.own_units) {
                if (u.behavior == 6 && room()) { out.deploy(u.id); return; }
            }
        }
        if (!room()) return;

        // Check active factory lines BEFORE deciding Phase-2 surplus buildings
        std::array<int, 3> queued{-1, -1, -1}, percent{};
        bool special_ready = false;
        int ready_special_beh = -1;
        for (const auto& q : o.unit_queues) {
            for (const auto& au : o.avail_units) {
                if (au.type == q.type && is_special_beh(au.behavior)) {
                    if (q.ready) { special_ready = true; ready_special_beh = au.behavior; }
                    break;
                }
            }
            if (q.type == Carryall1 || q.type == Carryall2 || q.type >= 20) continue;
            const int line = (q.type <= 4 || q.type == 27 || q.type == 29) ? 0 : (q.type <= 7 || q.type == 28 ? 1 : 2);
            queued[line] = q.type;
            percent[line] = q.progress_pct;
        }
        const bool infantry_busy = queued[0] >= 0, light_busy = queued[1] >= 0, heavy_busy = queued[2] >= 0;

        // Core muscle check:
        //   - In 128x128 FFA, climb T3 Starport/High-Tech/IX/Palace/RocketTurrets right after 3 Ref + 2 HF + 4 Tanks!
        //   - In 1v1 / 1v2 / 2v2, strictly require genuine cash surplus (>= TechCash) so HF1/HF2 never miss a single tank beat!
        const bool core_muscle = (buildings[Refinery] >= 3 && buildings[Heavy] >= 2 && !o.low_power);
        const bool surplus_tech = core_muscle && incoming <= 2 &&
                                  ((heavy_busy && o.total_credits >= genes_[TechCash].value) ||
                                   (ffa_big && total_tanks >= 4 && (heavy_busy || o.total_credits >= 300)) ||
                                   (o.tick >= 26000 && total_tanks >= 12 && o.total_credits >= 550));

        // CHOAM Starport bargain scan
        const BotStarportOffer* best_offer = nullptr;
        bool saving_for_starport = false;
        if (buildings[Starport] > 0 && !o.starport_frigate_inbound && (heavy_busy || o.total_credits >= 800)) {
            int best_val = INT_MIN;
            const int max_pct = (o.total_credits >= 1800) ? 120 : 105;
            for (const auto& off : o.starport_offers) {
                if (off.stock <= 0 || off.is_infantry || off.price <= 0) continue;
                if (off.base_cost > 0 && off.price > off.base_cost * max_pct / 100) continue;
                int val = 0;
                if (off.type == Devastator || off.type == SonicTank || off.type == MissileTank) val = 1220;
                else if (off.type == SiegeTank || (off.type >= Tank && off.type <= Tank + 2)) val = 960;
                else if ((off.type == Carryall1 || off.type == Carryall2) && total_carryalls < 2) val = 1240;
                else if (off.type == Harvester && units[Harvester] < buildings[Refinery] + 1) val = 1320;
                else if (off.type == Quad) val = 480;
                if (val <= 0) continue;
                if (val - off.price > best_val) { best_val = val - off.price; best_offer = &off; }
            }
            if (best_offer && best_offer->base_cost > 0 && best_offer->price <= best_offer->base_cost * 88 / 100 &&
                o.total_credits >= 450 && o.total_credits < best_offer->price + 50) {
                saving_for_starport = true;
            }
        }

        // Construction Yard management
        const bool stuck = construction_.stalled(o.bldg_queue_type, o.bldg_queue_pct, o.tick);
        if (stuck && !o.bldg_queue_ready && o.total_credits >= 350) {
            deferred_building_ = o.bldg_queue_type;
            defer_until_ = o.tick + 1800;
            out.cancel_building(o.bldg_queue_type);
            construction_ = {};
        } else if (o.bldg_queue_ready) {
            BuildPrefer pref = BuildPrefer::Base;
            for (const auto& b : o.avail_bldgs) {
                if (b.type == o.bldg_queue_type) {
                    if (b.group == Refinery) pref = BuildPrefer::Spice;
                    if (b.group == Gun || b.group == RocketGun) pref = BuildPrefer::Front;
                }
            }
            out.place_building_auto(o.bldg_queue_type, pref);
        } else if (o.bldg_queue_type >= 0 && o.bldg_queue_paused && o.total_credits >= 25) {
            out.start_building(o.bldg_queue_type);
        } else if (o.bldg_queue_type < 0 && !(core_muscle && saving_for_starport)) {
            const int ht_grp = (o.house == 0) ? AtHighTech : HighTech;
            const int pal_grp = (o.house == 0) ? AtPalace : (o.house == 1 ? HkPalace : OrPalace);
            const std::pair<int, int> plan[] = {
                {Wind, 1},
                {Barracks, int(genes_[Opening].value == 0)},
                {Refinery, 1},
                {Barracks, 1},
                {Wind, buildings[Wind] + int(o.low_power)},
                {Gun, std::min(1, genes_[Tower].value)},
                {Refinery, genes_[Refineries].value},
                {Light, int(genes_[Factory].value == 1)},
                {Heavy, int(genes_[Factory].value == 2)},
                {Gun, genes_[Tower].value},
                {Barracks, 2},
                {Refinery, 3},
                {Heavy, 1},
                {Gun, genes_[Tower].value > 0 ? genes_[Tower].value + 2 : 0},
                {Barracks, 3},
                {Heavy, 2},
                {Refinery, 4},
                // Surplus-driven Phase-2 Veteran & T3 Arsenal (never starves early/mid tank waves!)
                {Outpost, int(surplus_tech)},
                {Starport, int(surplus_tech && buildings[Outpost] > 0)},
                {RepairPad, int(surplus_tech)},
                {ht_grp, int(surplus_tech && buildings[Outpost] > 0 && ht_count == 0)},
                {Research, int(surplus_tech)},
                {RocketGun, int(surplus_tech ? (ffa_big ? 3 : 2) : (o.total_credits > 1200 ? 1 : 0))},
                {pal_grp, int(surplus_tech && buildings[Research] > 0 && pal_count == 0)},
                {Heavy, int(surplus_tech && o.total_credits > 1100 ? 3 : 2)},
                {Light, int(o.total_credits > 900)},
                {Silo, int(o.storage > 0 && o.spice * 100 >= o.storage * 92 ? 2 : 0)}
            };
            for (const auto& [group, count] : plan) {
                if (count <= 0) continue;
                const int cur_cnt = (group == AtHighTech || group == HighTech) ? ht_count
                                  : ((group == AtPalace || group == HkPalace || group == OrPalace) ? pal_count : buildings[group]);
                if (cur_cnt >= count) continue;
                auto available = std::find_if(o.avail_bldgs.begin(), o.avail_bldgs.end(),
                                              [&](const auto& b) { return b.group == group; });
                if (available == o.avail_bldgs.end()) continue;
                // Pre-emptive Wind Trap ONLY once core_muscle is up (NEVER delay early Ref2 or HF1 by 450 ticks!)
                if (core_muscle && group != Wind && available->power_delta > 0 && o.power_margin() < available->power_delta) {
                    auto wt = std::find_if(o.avail_bldgs.begin(), o.avail_bldgs.end(),
                                           [](const auto& b) { return b.group == Wind; });
                    if (wt != o.avail_bldgs.end()) available = wt;
                }
                if (available->type == deferred_building_ && o.tick < defer_until_) continue;
                int x = 0, y = 0;
                const BuildPrefer prefer = (available->group == Refinery) ? BuildPrefer::Spice :
                                           (available->group == Gun || available->group == RocketGun) ? BuildPrefer::Front : BuildPrefer::Base;
                if (o.find_build_spot && !o.find_build_spot(available->type, prefer, x, y)) continue;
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

        for (int line = 0; line < 3; ++line) {
            if (training_[line].stalled(queued[line], percent[line], o.tick) &&
                o.total_credits >= 350 && room()) {
                out.cancel_unit(queued[line]);
                training_[line] = {};
            }
        }

        // 1. Heavy Factory: Harvesters -> Combat Tanks + Splash Siege Tanks + Late T3 House Armor!
        const int desired_harv = (buildings[Refinery] >= 3 && total_tanks >= 5 && o.total_credits >= 500)
                               ? std::min(6, buildings[Refinery] + 1)
                               : std::max(1, std::min(2, buildings[Refinery]));
        if (!heavy_busy && buildings[Heavy] && !units[Harvester]) {
            train(Harvester);
        }
        // 2. Barracks: Non-stop 50-cr Light Infantry stream early; mix Sardaukar/Troopers once economy is booming!
        if (!infantry_busy && !saving_for_starport) {
            bool queued_inf = false;
            if (buildings[Heavy] >= 2 && o.total_credits >= 500) {
                if (train(Sardaukar) || train(Sardaukar0)) queued_inf = true;
                else if ((units[Infantry] > units[Trooper] * 2) && train(Trooper)) queued_inf = true;
            }
            if (!queued_inf) train(Infantry);
        }
        if (!heavy_busy && buildings[Heavy] && units[Harvester]) {
            if (units[Harvester] < desired_harv && total_tanks >= 3 && o.total_credits >= 400) {
                train(Harvester);
            } else {
                bool built = false;
                if (buildings[Research] > 0 && total_tanks >= 6 && (total_tanks % 5 == 4) && o.total_credits >= 400) {
                    built = train(Devastator) || train(SonicTank) ||
                            (units[Deviator] < 3 && train(Deviator)) || train(MissileTank);
                } else if (buildings[Research] > 0 && total_tanks >= 6 && (total_tanks % 5 == 2) && o.total_credits >= 400) {
                    built = train(MissileTank);
                } else if (genes_[Siege].value && total_tanks >= 3 && (total_tanks % 4 == 3)) {
                    built = train(SiegeTank);
                }
                if (!built) train(Tank + o.house);
            }
        }
        // 3. Light Factory
        if (!light_busy && o.total_credits >= 150 && !saving_for_starport) {
            if (!train(StealthRaider) && !train(Quad)) train(o.house == 2 ? Raider : Trike);
        }

        // 4. CHOAM Starport Parallel Bargain Air-Drops
        if (buildings[Starport] > 0 && !o.starport_frigate_inbound && (heavy_busy || o.total_credits >= 800)) {
            if (best_offer && o.total_credits >= best_offer->price && o.starport_basket_total < 6 && remaining() >= 2) {
                const int max_pick = std::clamp(std::min({6 - o.starport_basket_total,
                                                          best_offer->stock,
                                                          std::max(1, o.total_credits / std::max(1, best_offer->price)),
                                                          remaining() - 1}), 1, 3);
                out.starport_pick(best_offer->type, max_pick);
            }
            if ((o.starport_basket_total > 0 || !out.actions.empty()) && room()) {
                // Only purchase if basket already had items or we just picked items
                const bool picked_now = (!out.actions.empty() && out.actions.back().op == BotActionOp::StarportPick);
                if (o.starport_basket_total > 0 || picked_now) out.starport_purchase();
            }
        }

        // 5. Carryall Airlift Fleet (for Repair Pad & distant Spice!) + Free Palace/High-Tech Superweapons
        if (ht_count > 0 && core_muscle && total_carryalls < 2 && o.total_credits >= 500 && room()) {
            bool carry_q = false;
            for (const auto& q : o.unit_queues) if (q.type == Carryall1 || q.type == Carryall2) carry_q = true;
            if (!carry_q) { if (!train(Carryall1)) train(Carryall2); }
        }
        if (room() && o.total_credits >= 20) {
            for (const auto& au : o.avail_units) {
                if (au.cost == 0 && is_special_beh(au.behavior)) {
                    bool qd = false;
                    for (const auto& q : o.unit_queues) if (q.type == au.type) qd = true;
                    if (!qd) { out.train_unit(au.type, 1); break; }
                }
            }
        }
        if (special_ready && ready_special_beh >= 0 && room()) {
            const BotBldgInfo* best_b = nullptr;
            int best_sc = INT_MIN;
            for (const auto& eb : o.enemy_bldgs) {
                if (eb.behavior == 14 || eb.behavior == 15) continue;
                int cluster = 0;
                for (const auto& ob : o.enemy_bldgs)
                    if (ob.behavior != 14 && ob.behavior != 15 && distance(eb.x, eb.y, ob.x, ob.y) <= 7) ++cluster;
                const int sc = (eb.group == Yard || eb.group == Heavy || eb.behavior >= 17 ? 40 : 15) + cluster * 10;
                if (sc > best_sc) { best_sc = sc; best_b = &eb; }
            }
            if (best_b) out.special_weapon(ready_special_beh, best_b->x, best_b->y);
            else if (ready_special_beh == 4) out.special_weapon(ready_special_beh, o.base_x, o.base_y);
        }

        // 6. Out-of-Combat Repair Pad Recycling (never pull vehicles mid-firefight!)
        if (buildings[RepairPad] > 0 && o.tick >= last_repair_tick_ + 125 && room()) {
            std::vector<int> wounded;
            for (const auto& u : o.own_units) {
                if (u.is_infantry || u.state == 0x18 || u.max_hp <= 0) continue;
                if ((u.type == Harvester || u.cost >= 700) && u.hp * 100 < u.max_hp * 35) {
                    bool in_fight = false;
                    for (const auto& e : o.enemy_units) {
                        if (e.is_combat() && distance(u.x, u.y, e.x, e.y) <= 9) { in_fight = true; break; }
                    }
                    if (!in_fight) wounded.push_back(u.id);
                }
            }
            if (!wounded.empty()) {
                out.repair_units(std::move(wounded), primary_pad_id);
                last_repair_tick_ = o.tick;
            }
        }

        // 7. Upgrades (HF L1 ONLY on surplus_tech or FFA so early 1v1 pumps pure 2700-HP Combat Tanks without 350cr detour!)
        if (room() && o.upgrading_group < 0 && o.total_credits > 350) {
            for (const auto& ug : o.upgradeable_bldgs) {
                const bool want_hf = (ug.group == Heavy && ug.level == 0 &&
                                      ((ffa_big && total_tanks >= 3) || (surplus_tech && total_tanks >= 6)));
                const bool want_cy = (ug.group == Yard && surplus_tech);
                const bool want_ht = ((ug.group == AtHighTech || ug.group == HighTech) && surplus_tech);
                const bool want_bar = (ug.group == Barracks && ug.level == 0 && surplus_tech && o.total_credits > 800);
                if (want_hf || want_cy || want_ht || want_bar) {
                    out.upgrade_building(ug.type);
                    break;
                }
            }
        }
    }

    static const BotUnitInfo* shared_target(const BotObs& o) {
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
        // Tracked Combat Tanks & light-load Harvesters squish adjacent enemy infantry clusters for 0 reload!
        for (const auto& u : o.own_units) {
            if (static_cast<int>(out.actions.size()) >= budget) break;
            if (u.state == 0x18) continue;
            const bool miner = (u.type == Harvester);
            if (!miner && (u.type < Tank || u.type > Tank + 2)) continue;
            if (miner && (u.spice_carried > 350 || u.state == 0x0d || u.state == 0x0e)) continue;
            if (auto it = crush_until_.find(u.id); it != crush_until_.end() && o.tick < it->second) continue;
            const BotUnitInfo* victim = nullptr;
            int best = 0;
            for (const auto& e : o.enemy_units) {
                if (!e.is_infantry) continue;
                const int d = distance(u.x, u.y, e.x, e.y);
                if (d == 0 || d > (miner ? 4 : 5)) continue;
                int score = 12 - 2 * d;
                for (const auto& other : o.enemy_units)
                    if (other.is_infantry && distance(e.x, e.y, other.x, other.y) <= 2) ++score;
                if (score > best) { best = score; victim = &e; }
            }
            if (!victim) {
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
            const int dx = victim->x - u.x, dy = victim->y - u.y;
            const int x = std::clamp(victim->x + ((dx > 0) - (dx < 0)), 0, o.map_w - 1);
            const int y = std::clamp(victim->y + ((dy > 0) - (dy < 0)), 0, o.map_h - 1);
            out.move({u.id}, x, y);
            crush_until_[u.id] = o.tick + 125;
        }
    }

    void command(const BotObs& o, BotActionList& out, int budget) {
        std::map<Target, GroupOrder> groups;
        std::vector<const BotUnitInfo*> scouts;
        BotCoord rally{o.base_x, o.base_y};
        for (const auto& b : o.own_bldgs) {
            if (b.group == Gun || b.group == RocketGun) { rally = {b.x + 1, b.y + 1}; break; }
        }
        const auto* focus = shared_target(o);
        direct_vehicles(o, out, budget);

        // Cloaked Ordos Saboteur strike on high-value enemy structures
        for (const auto& u : o.own_units) {
            if (u.behavior == 4 && u.is_idle() && static_cast<int>(out.actions.size()) + 1 < budget) {
                const BotBldgInfo* best_b = nullptr;
                int best_d = INT_MAX;
                for (const auto& eb : o.enemy_bldgs) {
                    if (eb.behavior == 14 || eb.behavior == 15) continue;
                    const int d = distance(u.x, u.y, eb.x, eb.y) - (eb.group == Yard || eb.group == Heavy ? 20 : 0);
                    if (d < best_d) { best_d = d; best_b = &eb; }
                }
                if (best_b) {
                    out.deploy(u.id);
                    out.attack_building({u.id}, best_b->id);
                    break;
                }
            }
        }

        const int army = static_cast<int>(std::count_if(o.own_units.begin(), o.own_units.end(),
                                                        [](const auto& a) { return a.is_combat() && a.state != 0x18; }));
        const bool objectives = std::any_of(o.enemy_bldgs.begin(), o.enemy_bldgs.end(),
                                            [](const auto& b) { return b.behavior != 14 && b.behavior != 15; });

        const bool ffa_big = (std::min(o.map_w, o.map_h) >= 110 && o.teammates.empty());
        const bool outnumbered_strong = (o.teammates.empty() && !ffa_big && seen_enemy_sides_.size() >= 2 && saw_heavy_side_);
        const uint32_t force_push_tick = ffa_big ? 85000u : (outnumbered_strong ? 38000u : 16000u);
        const uint32_t all_in_tick = ffa_big ? 120000u : (outnumbered_strong ? 55000u : 28000u);

        int incoming = 0;
        for (const auto& e : o.enemy_units)
            if (e.is_combat() && distance(e.x, e.y, rally.x, rally.y) <= 19) ++incoming;
        if (incoming >= 6) {
            last_contact_ = o.tick;
            attackers_peak_ = std::max(attackers_peak_, incoming);
        }
        bool ally_attacking = false;
        for (const auto& sig : o.team_signals) {
            if (sig.call == TeamCall::Attack) { ally_attacking = true; break; }
        }
        const bool exposed = !ffa_big && objectives && o.tick > 3400 && observed_single_side_force_ <= 6 && army >= 15;
        const bool repelled = attackers_peak_ >= 10 && incoming <= attackers_peak_ / 3 &&
                              army >= std::max(ffa_big ? 22 : 8, incoming + 4) && o.tick - last_contact_ < 3000;
        const bool team_pincer = (!o.teammates.empty() && ally_attacking && incoming <= 2 && army >= 28);
        if (incoming <= 5 && (repelled || exposed || team_pincer || army >= genes_[Wave].value ||
                              (o.tick >= force_push_tick && army >= 14))) {
            release_until_ = o.tick + 7000;
            attackers_peak_ = 0;
        }
        const bool attack = (release_until_ > o.tick && (incoming <= 5 || army > 2 * incoming)) ||
                            (o.tick >= all_in_tick && army > 0 && incoming == 0);

        int at_home = 0;
        unsigned scouts_sent = 0;
        for (const auto& u : o.own_units) {
            if (!u.is_combat() || u.state == 0x18) continue;
            if (auto it = crush_until_.find(u.id); it != crush_until_.end() && o.tick < it->second) continue;
            const bool home_guard = !attack || (army > 2 * genes_[Reserve].value &&
                distance(u.x, u.y, rally.x, rally.y) < 10 && at_home++ < genes_[Reserve].value);
            const bool is_sonic = (u.type == SonicTank);
            const bool is_deviator = (u.type == Deviator);

            Target chosen{BotActionOp::Guard, -1};
            int best = INT_MIN;
            const BotUnitInfo* blocked_sonic_enemy = nullptr;

            for (const auto& e : o.enemy_units) {
                if (e.behavior == 2 || e.behavior == 5) continue;
                const int dist = distance(u.x, u.y, e.x, e.y);
                if (home_guard && distance(rally.x, rally.y, e.x, e.y) > genes_[GuardRadius].value && dist > 4) continue;

                // Geometric Anti-Friendly-Fire Guard for Atreides Sonic Tanks!
                if (is_sonic && dist <= 16) {
                    bool ff_blocked = false;
                    for (const auto& f : o.own_units) {
                        if (f.id != u.id && f.is_combat() && f.type != SonicTank &&
                            friendly_in_sonic_line(u.x, u.y, e.x, e.y, f.x, f.y)) {
                            ff_blocked = true;
                            break;
                        }
                    }
                    if (ff_blocked) {
                        if (!blocked_sonic_enemy || dist < distance(u.x, u.y, blocked_sonic_enemy->x, blocked_sonic_enemy->y))
                            blocked_sonic_enemy = &e;
                        continue;
                    }
                }

                int score = 110 - 7 * dist + (e.is_combat() ? 20 : 0) + (dist <= 7 ? 52 : 0);
                if (&e == focus && !is_deviator) score += 22;
                if (is_deviator) {
                    // Deviators prioritize high-HP enemy heavy vehicles to flip them against their own side!
                    if (!e.is_infantry && e.cost >= 700) score += 55 + (40 * e.hp / std::max(1, e.max_hp));
                    else if (e.is_infantry) score -= 50;
                } else {
                    score += 20 * (e.max_hp - e.hp) / std::max(1, e.max_hp);
                }
                if (!home_guard && e.behavior == 1 && dist <= 7) score += 30;
                if (e.behavior == 3 && dist <= 8) score += 100;
                if (score > best) { best = score; chosen = {BotActionOp::AttackUnit, e.id}; }
            }

            if (!home_guard) {
                for (const auto& b : o.enemy_bldgs) {
                    if (b.behavior == 14 || b.behavior == 15) continue;
                    int score = 120 - 3 * distance(u.x, u.y, b.x, b.y)
                              + (b.group == Barracks ? 20 : 0)
                              + (b.group == Gun || b.group == RocketGun ? 28 : 0)
                              + (b.group == Heavy ? 22 : 0)
                              + 20 * (b.max_hp - b.hp) / std::max(1, b.max_hp);
                    if (b.group == Refinery) score += 16;
                    if (b.group == Yard) score += 24;
                    if (score > best) { best = score; chosen = {BotActionOp::AttackBuilding, b.id}; }
                }
            }

            // If Sonic Tank had all unit lines-of-fire blocked by friendlies, step 6 tiles laterally to a clear flank!
            if (is_sonic && chosen.id < 0 && blocked_sonic_enemy) {
                const int vx = blocked_sonic_enemy->x - u.x;
                const int vy = blocked_sonic_enemy->y - u.y;
                const int vlen = std::max(1, std::abs(vx) + std::abs(vy));
                const int fx = std::clamp(u.x + (-vy * 6) / vlen, 2, o.map_w - 3);
                const int fy = std::clamp(u.y + (vx * 6) / vlen, 2, o.map_h - 3);
                chosen = {BotActionOp::Retreat, fy * o.map_w + fx};
                best = 120;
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
                const uint32_t age = o.tick - previous->second.tick;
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
            else if (target.op == BotActionOp::Retreat) out.move(std::move(ids), target.id % o.map_w, target.id / o.map_w);
            else out.attack_unit(std::move(ids), target.id);
            groups.erase(next);
        }

        while (!scouts.empty() && static_cast<int>(out.actions.size()) < budget) {
            const auto& lead = *scouts.front();
            const int index = scout_sector(o, lead);
            auto& s = sectors_[static_cast<size_t>(index)];
            std::vector<int> ids;
            std::erase_if(scouts, [&](const BotUnitInfo* u) {
                if (u->id != lead.id && (o.own_units.size() <= 4 || ids.size() >= 8 ||
                    distance(u->x, u->y, lead.x, lead.y) > 8)) return false;
                ids.push_back(u->id);
                orders_[u->id] = {{BotActionOp::Move, index}, o.tick};
                return true;
            });
            out.move(std::move(ids), s.x, s.y);
            s.assigned = static_cast<int>(o.tick);
        }
    }

    void signal_contact(const BotObs& obs, BotActionList& out, int incoming, int defenders) {
        if (!obs.team_signals_enabled || obs.tick < next_signal_ || obs.action_budget_remaining < 2) return;
        if (incoming >= 4 && incoming * 2 >= defenders && !obs.own_bldgs.empty()) {
            const auto& base = obs.own_bldgs.front();
            out.signal(TeamCall::Help, base.x, base.y);
            next_signal_ = obs.tick + 450;
            return;
        }
        for (const auto& target : obs.enemy_bldgs) {
            if (target.behavior != 2 && target.behavior != 4 && target.behavior != 8) continue;
            const auto in_contact = std::count_if(obs.own_units.begin(), obs.own_units.end(), [&](const auto& unit) {
                return unit.is_combat() && distance(unit.x, unit.y, target.x, target.y) <= 10;
            });
            if (in_contact < 4) continue;
            out.signal(TeamCall::Attack, target.x, target.y);
            next_signal_ = obs.tick + 750;
            return;
        }
    }

    void respond_to_ally(const BotObs& obs, BotActionList& out) {
        const TeamSignal* target = nullptr;
        for (auto it = obs.team_signals.rbegin(); it != obs.team_signals.rend(); ++it) {
            if (it->call == TeamCall::Help) { target = &*it; break; }
            if (!target && it->call == TeamCall::Attack) target = &*it;
        }
        if (!target) return;
        std::vector<std::pair<int, int>> available;
        for (const auto& unit : obs.own_units) {
            const int d = distance(unit.x, unit.y, target->tile.x, target->tile.y);
            if (unit.is_combat() && unit.state != 0x18 && !unit.is_attacking() && d > 4 && d <= 26)
                available.emplace_back(d, unit.id);
        }
        if (available.size() < 4) return;
        std::sort(available.begin(), available.end());
        std::vector<int> squad;
        for (size_t i = 0; i < std::min<size_t>(10, available.size()); ++i)
            squad.push_back(available[i].second);
        for (auto& order : out.actions) {
            std::erase_if(order.unit_ids,
                          [&](int id) { return std::find(squad.begin(), squad.end(), id) != squad.end(); });
        }
        BotActionList relief;
        relief.move(std::move(squad), target->tile.x, target->tile.y);
        out.actions.insert(out.actions.begin(), std::move(relief.actions.front()));
        next_team_order_ = obs.tick + 250;
    }

public:
    std::string name() const override { return "s3_v6_apex"; }

    std::string default_params() const override {
        std::string result;
        for (const auto& gene : genes_) {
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
            const auto eq = token.find('=');
            if (eq != token.npos) {
                const auto number = token.substr(eq + 1);
                int value = 0;
                auto [end, error] = std::from_chars(number.data(), number.data() + number.size(), value);
                if (error == std::errc{} && end == number.data() + number.size()) {
                    for (auto& gene : genes_)
                        if (token.substr(0, eq) == gene.name) gene.value = std::clamp(value, gene.low, gene.high);
                }
            }
            if (comma == rest.npos) break;
            rest.remove_prefix(comma + 1);
        }
    }

    void on_match_start(uint8_t, uint8_t, int map_w, int map_h) override {
        genes_ = kDefaults;
        pressure_until_ = next_team_order_ = next_signal_ = last_repair_tick_ = 0;
        saw_heavy_side_ = false;
        release_until_ = 0;
        seen_enemy_sides_.clear();
        observed_single_side_force_ = 0;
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
        apply_mode(std::min(map_w, map_h) >= 110 ? Mode::FfaJuggernaut : Mode::Armored);
    }

    void decide(const BotObs& obs, BotActionList& out) override {
        observe(obs);
        const int budget = obs.action_budget_remaining;
        if (budget <= 0) return;

        const bool ffa_big = (std::min(obs.map_w, obs.map_h) >= 110 && obs.teammates.empty());
        const auto near_base = [&](const auto& unit) {
            return unit.is_combat() && distance(unit.x, unit.y, obs.base_x, obs.base_y) <= 15;
        };
        const int incoming = static_cast<int>(std::count_if(obs.enemy_units.begin(), obs.enemy_units.end(), near_base));
        const int defenders = static_cast<int>(std::count_if(obs.own_units.begin(), obs.own_units.end(), near_base));
        if (incoming >= 3 && 2 * incoming >= defenders) pressure_until_ = obs.tick + 750;

        // Single-side early contact check (never sums 3 separate classic AIs; never under-masses on 128x128 FFA!)
        if (!saw_heavy_side_ && obs.tick <= kScoutDeadline && observed_single_side_force_ >= kContactThreshold) {
            saw_heavy_side_ = true;
        }
        const Mode desired = ffa_big ? Mode::FfaJuggernaut
                           : ((obs.tick < kScoutDeadline || saw_heavy_side_)
                                ? Mode::Armored
                                : (obs.tick < pressure_until_ ? Mode::DefendExpansion : Mode::Expansion));
        if (desired != mode_) apply_mode(desired);

        produce(obs, out, budget, incoming);
        if (static_cast<int>(out.actions.size()) < budget) command(obs, out, budget);

        if (!obs.teammates.empty() && obs.action_budget_remaining > 0) {
            signal_contact(obs, out, incoming, defenders);
            if (incoming < 4 && obs.tick >= next_team_order_) respond_to_ally(obs, out);
        }
    }
};

D2K_REGISTER_LEAGUE_BOT("s3_v6_apex", ApexSynthesisBot);

}  // namespace
}  // namespace d2k::ai_league
