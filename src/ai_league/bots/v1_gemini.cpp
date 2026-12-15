#include "ai_league/bot_api.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

namespace d2k {
namespace ai_league {

namespace {

int manhattan(int ax, int ay, int bx, int by) {
    return std::abs(ax - bx) + std::abs(ay - by);
}

bool name_has(const std::string& s, const char* sub) {
    return s.find(sub) != std::string::npos;
}

// Gemini AI 1.0 (v1_gemini — Carryall Economy + Heavy Armored Fist):
//   - Wind Trap -> Refinery -> Heavy Factory -> Refinery #2 -> Heavy Factory #2 -> Outpost -> High Tech (Carryalls!) -> IX
//   - Always keeps a 3-tank home garrison to crush counter-attacks; launches 8+ tank armored fists to smash enemy CY/Refinery
//   - Zero-waste power management (builds cheap Wind Traps instead of burning cash repairing no-concrete decay)
class GeminiV1Bot final : public LeagueBot {
public:
    std::string name() const override { return "v1_gemini"; }

    void on_match_start(uint8_t side, uint8_t house, int map_w, int map_h) override {
        side_ = side;
        house_ = house;
        map_w_ = map_w;
        map_h_ = map_h;
        remembered_enemy_bases_.clear();
        sweep_idx_ = 0;
        last_scout_tick_ = 0;
        pending_after_concrete_ = -1;
        concrete_laid_for_next_ = false;
    }

    void decide(const BotObs& obs, BotActionList& out) override {
        // 0. Track discovered enemy building coordinates
        for (const auto& eb : obs.enemy_bldgs) {
            bool found = false;
            for (const auto& pt : remembered_enemy_bases_) {
                if (manhattan(pt.x, pt.y, eb.x, eb.y) <= 8) { found = true; break; }
            }
            if (!found) remembered_enemy_bases_.push_back(BotCoord{eb.x, eb.y});
        }
        remembered_enemy_bases_.erase(
            std::remove_if(remembered_enemy_bases_.begin(), remembered_enemy_bases_.end(), [&](const BotCoord& pt) {
                bool near_own = false;
                for (const auto& u : obs.own_units) {
                    if (u.is_combat() && manhattan(u.x, u.y, pt.x, pt.y) <= 5) { near_own = true; break; }
                }
                if (!near_own) return false;
                for (const auto& eb : obs.enemy_bldgs) {
                    if (manhattan(eb.x, eb.y, pt.x, pt.y) <= 8) return false;
                }
                return true;
            }),
            remembered_enemy_bases_.end());

        // 1. Inventory own buildings
        int cy_count = 0, wind_count = 0, ref_count = 0, bar_count = 0;
        int hf_count = 0, out_count = 0, ht_count = 0, ix_count = 0, silo_count = 0;
        for (const auto& b : obs.own_bldgs) {
            if (b.behavior == 2) ++cy_count;
            else if (b.behavior == 4) ++ref_count;
            else if (b.behavior == 11) ++bar_count;
            else if (b.behavior == 8) ++hf_count;
            else if (b.behavior == 1) ++out_count;
            else if (b.behavior == 9 || b.behavior == 10) ++ht_count;
            else if (b.behavior == 5) ++silo_count;
            else if (name_has(b.name, "WIND")) ++wind_count;
            else if (name_has(b.name, "RESEARCH")) ++ix_count;
        }

        // Deploy MCV immediately
        if (cy_count == 0) {
            for (const auto& u : obs.own_units) {
                if (u.behavior == 6) {
                    std::vector<int> blockers;
                    for (const auto& o : obs.own_units) {
                        if (o.id != u.id && std::abs(o.x - u.x) <= 2 && std::abs(o.y - u.y) <= 2) {
                            blockers.push_back(o.id);
                        }
                    }
                    if (!blockers.empty()) out.scatter(blockers);
                    out.deploy(u.id);
                    return;
                }
            }
        }

        // 2. Place any finished building immediately
        if (obs.bldg_queue_type >= 0 && obs.bldg_queue_ready) {
            BuildPrefer pref = BuildPrefer::Base;
            bool is_conc = false;
            for (const auto& ab : obs.avail_bldgs) {
                if (ab.type == obs.bldg_queue_type) {
                    if (ab.behavior == 15) is_conc = true;
                    else if (ab.behavior == 4) pref = BuildPrefer::Spice;
                    else if (ab.behavior == 8 || ab.behavior == 16) pref = BuildPrefer::Front;
                    break;
                }
            }
            if (is_conc) {
                // Lay concrete toward spice if next building is Refinery, else near base/front
                if (pending_after_concrete_ >= 0) {
                    for (const auto& ab : obs.avail_bldgs) {
                        if (ab.type == pending_after_concrete_) {
                            if (ab.behavior == 4) pref = BuildPrefer::Spice;
                            else if (ab.behavior == 8) pref = BuildPrefer::Front;
                            break;
                        }
                    }
                }
                concrete_laid_for_next_ = true;
            } else {
                concrete_laid_for_next_ = false;
                pending_after_concrete_ = -1;
            }
            out.place_building_auto(obs.bldg_queue_type, pref);
        }

        // 3. Only repair critically endangered CY/Refinery/Heavy Factory (<45% HP)
        if (obs.total_credits >= 400) {
            for (const auto& b : obs.own_bldgs) {
                if (b.repairing || b.max_hp <= 0) continue;
                if ((b.behavior == 2 || b.behavior == 4 || b.behavior == 8) && b.hp * 100 < b.max_hp * 45) {
                    out.repair_building(b.id);
                }
            }
        }

        auto find_bldg = [&](auto&& pred) -> int {
            for (const auto& ab : obs.avail_bldgs) {
                if (pred(ab)) return ab.type;
            }
            return -1;
        };

        // 4. Macro Tech & Economy Build Order (WITH Concrete foundation -> upgrade CY to CONC2 once eco is booming!):
        //    Wind Trap is 2x2 so cheap 20-credit CONCRETE gives 100% full 200 power immediately!
        if (obs.upgrading_group < 0 && cy_count > 0 && ref_count >= 2 && hf_count >= 1 && obs.total_credits >= 1800) {
            for (const auto& ug : obs.upgradeable_bldgs) {
                if (name_has(ug.name, "CONSTRUCTION_YARD") && ug.level < 1) {
                    out.upgrade_building(ug.type);
                    break;
                }
            }
        }
        if (obs.bldg_queue_type < 0 && cy_count > 0) {
            const int conc2_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 15 && name_has(b.name, "CONC2"); });
            const int conc1_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 15 && !name_has(b.name, "CONC2"); });
            const int conc_t = (conc2_t >= 0) ? conc2_t : conc1_t;
            const int wind_t = find_bldg([](const BotAvailBldg& b) { return b.power_delta < 0; });
            const int ref_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 4; });
            const int hf_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 8; });
            const int bar_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 11; });
            const int out_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 1; });
            const int ht_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 9 || b.behavior == 10; });
            const int ix_t = find_bldg([](const BotAvailBldg& b) { return name_has(b.name, "RESEARCH"); });
            const int silo_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 5; });

            int want = -1;
            if (wind_t >= 0 && (wind_count == 0 || obs.low_power || obs.power_margin() < 100)) {
                want = wind_t;
            } else if (ref_t >= 0 && ref_count == 0) {
                want = ref_t;
            } else if (hf_t >= 0 && hf_count == 0) {
                want = hf_t;
            } else if (ref_t >= 0 && ref_count < 2 && obs.total_credits >= 800) {
                want = ref_t;
            } else if (hf_t >= 0 && hf_count < 2 && obs.total_credits >= 900) {
                want = hf_t;
            } else if (bar_t >= 0 && bar_count == 0 && obs.tick > 7000 && obs.total_credits >= 1200) {
                want = bar_t;  // unlocks Outpost -> High Tech (Carryalls!)
            } else if (out_t >= 0 && out_count == 0 && obs.total_credits >= 1200) {
                want = out_t;
            } else if (ht_t >= 0 && ht_count == 0 && obs.total_credits >= 1400) {
                want = ht_t;   // unlocks Carryalls -> 2x harvesting throughput on far spice!
            } else if (ref_t >= 0 && ref_count < 3 && obs.total_credits >= 2000) {
                want = ref_t;
            } else if (ix_t >= 0 && ix_count == 0 && obs.total_credits >= 2200) {
                want = ix_t;   // unlocks Sonic Tank / Devastator / Missile Tank
            } else if (silo_t >= 0 && obs.storage > 0 && obs.spice * 100 >= obs.storage * 85 && silo_count < 3) {
                want = silo_t;
            }
            if (want >= 0) {
                // Lay concrete slab BEFORE placing real buildings so Wind Traps give full 200 power & buildings spawn at 100% HP!
                if (!concrete_laid_for_next_ && conc_t >= 0 && want != silo_t) {
                    pending_after_concrete_ = want;
                    out.start_building(conc_t);
                } else {
                    out.start_building(want);
                }
            }
        }

        // Upgrade Heavy Factory once IX is up (unlocks Missile Tank / Siege Tank)
        if (obs.upgrading_group < 0 && ix_count > 0 && obs.total_credits >= 1800) {
            for (const auto& ug : obs.upgradeable_bldgs) {
                if (name_has(ug.name, "HEAVY") && ug.level < 1) {
                    out.upgrade_building(ug.type);
                    break;
                }
            }
        }

        // 5. Classify own units
        int harvesters = 0;
        int carryalls = 0;
        int armour_total = 0;
        std::vector<int> idle_home_armour;
        std::vector<int> idle_home_all;
        std::vector<int> idle_front;
        std::vector<int> scout_candidates;
        for (const auto& u : obs.own_units) {
            if (u.behavior == 1) { ++harvesters; continue; }
            if (u.behavior == 2) { ++carryalls; continue; }
            if (!u.is_combat()) continue;
            if (!u.is_infantry) ++armour_total;
            const int d_base = manhattan(obs.base_x, obs.base_y, u.x, u.y);
            if (u.is_idle()) {
                if (d_base <= 22) {
                    idle_home_all.push_back(u.id);
                    if (!u.is_infantry) idle_home_armour.push_back(u.id);
                } else {
                    idle_front.push_back(u.id);
                }
                if (u.is_infantry || name_has(u.name, "TRIKE") || name_has(u.name, "QUAD") || name_has(u.name, "RAIDER")) {
                    scout_candidates.push_back(u.id);
                }
            }
        }

        auto is_unit_queued = [&](int ut) {
            for (const auto& q : obs.unit_queues) {
                if (q.type == ut) return true;
            }
            return false;
        };
        auto find_unit = [&](auto&& pred) -> int {
            for (const auto& au : obs.avail_units) {
                if (pred(au)) return au.type;
            }
            return -1;
        };

        const int harv_t = find_unit([](const BotAvailUnit& u) { return u.behavior == 1; });
        const int carry_t = find_unit([](const BotAvailUnit& u) { return u.behavior == 2; });
        const int tank_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "COMBAT_TANK"); });
        const int sonic_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "SONIC_TANK"); });
        const int devas_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "DEVASTATOR"); });
        const int missile_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "MISSILE_TANK"); });

        // 6. Unit Production: Harvesters + 2 Carryalls (massive eco boost!) + heavy armour stream
        const int desired_harv = std::max(2, ref_count + 1);
        if (carry_t >= 0 && ht_count > 0 && carryalls < 2 && obs.total_credits >= 1100 && !is_unit_queued(carry_t)) {
            out.train_unit(carry_t, 1);
        }
        if (harv_t >= 0 && harvesters < desired_harv && obs.total_credits >= 1200 && !is_unit_queued(harv_t)) {
            out.train_unit(harv_t, 1);
        } else if (hf_count > 0 && obs.total_credits >= 250) {
            int veh = tank_t;
            if (obs.total_credits >= 1200 && (armour_total % 3 == 2)) {
                if (sonic_t >= 0) veh = sonic_t;
                else if (devas_t >= 0) veh = devas_t;
                else if (missile_t >= 0) veh = missile_t;
            }
            if (veh >= 0 && !is_unit_queued(veh)) {
                out.train_unit(veh, 1);
            }
        }

        // Priority target selection: crush enemy production & economy buildings first
        auto pick_best_enemy_bldg = [&](int rx, int ry) -> const BotBldgInfo* {
            const BotBldgInfo* best = nullptr;
            int best_s = 1 << 20;
            for (const auto& eb : obs.enemy_bldgs) {
                int p = 30;
                if (eb.behavior == 2) p = 0;        // Construction Yard
                else if (eb.behavior == 4) p = 4;   // Refinery
                else if (eb.behavior == 8) p = 7;   // Heavy Factory
                else if (eb.behavior == 16) p = 10; // Turret
                else if (eb.behavior == 11) p = 14; // Barracks
                const int s = p * 8 + manhattan(rx, ry, eb.x, eb.y);
                if (s < best_s) { best_s = s; best = &eb; }
            }
            return best;
        };
        auto pick_best_enemy_unit = [&](int rx, int ry) -> const BotUnitInfo* {
            const BotUnitInfo* best = nullptr;
            int best_s = 1 << 20;
            for (const auto& eu : obs.enemy_units) {
                if (eu.side == 7) continue;
                int p = (eu.behavior == 1) ? 0 : (eu.is_infantry ? 14 : 6);
                const int s = p * 5 + manhattan(rx, ry, eu.x, eu.y);
                if (s < best_s) { best_s = s; best = &eu; }
            }
            return best;
        };

        // 7. Local base defense (all home idle units respond immediately to threats within 22 tiles)
        const BotUnitInfo* intruder = nullptr;
        int best_id = 23;
        for (const auto& eu : obs.enemy_units) {
            if (eu.side == 7) continue;
            const int d = manhattan(obs.base_x, obs.base_y, eu.x, eu.y);
            if (d < best_id) { best_id = d; intruder = &eu; }
        }
        if (intruder && !idle_home_all.empty()) {
            out.attack_unit(idle_home_all, intruder->id);
            idle_home_all.clear();
            idle_home_armour.clear();
        }

        // 8. Frontline idle units: relentlessly finish enemy base, or fan out to hunt stragglers
        if (!idle_front.empty()) {
            int fx = obs.base_x, fy = obs.base_y;
            for (const auto& u : obs.own_units) {
                if (u.id == idle_front[0]) { fx = u.x; fy = u.y; break; }
            }
            if (const auto* eb = pick_best_enemy_bldg(fx, fy)) {
                out.attack_building(idle_front, eb->id);
            } else if (const auto* eu = pick_best_enemy_unit(fx, fy)) {
                out.attack_unit(idle_front, eu->id);
            } else if (!remembered_enemy_bases_.empty()) {
                out.move(idle_front, remembered_enemy_bases_.front().x, remembered_enemy_bases_.front().y);
            } else if (!obs.scout_targets.empty()) {
                const size_t n = obs.scout_targets.size();
                for (size_t i = 0; i < idle_front.size(); ++i) {
                    const BotCoord& pt = obs.scout_targets[(n - 1) - ((sweep_idx_ + i) % n)];
                    out.move({idle_front[i]}, pt.x, pt.y);
                }
                sweep_idx_ += idle_front.size();
            } else {
                const BotCoord corners[5] = {
                    {6, 6}, {obs.map_w - 7, 6}, {6, obs.map_h - 7},
                    {obs.map_w - 7, obs.map_h - 7}, {obs.map_w / 2, obs.map_h / 2}
                };
                for (size_t i = 0; i < idle_front.size(); ++i) {
                    const BotCoord& pt = corners[(sweep_idx_ + i) % 5];
                    out.move({idle_front[i]}, pt.x, pt.y);
                }
                sweep_idx_ += idle_front.size();
            }
        }

        // 9. Early scouting with starting unit
        if (remembered_enemy_bases_.empty() && obs.enemy_bldgs.empty() &&
            !obs.scout_targets.empty() && !scout_candidates.empty() && obs.tick >= last_scout_tick_ + 300) {
            const size_t n = obs.scout_targets.size();
            const size_t idx = (n - 1) - (sweep_idx_ % n);
            ++sweep_idx_;
            last_scout_tick_ = obs.tick;
            const int sid = scout_candidates[0];
            out.move({sid}, obs.scout_targets[idx].x, obs.scout_targets[idx].y);
            idle_home_all.erase(std::remove(idle_home_all.begin(), idle_home_all.end(), sid), idle_home_all.end());
            idle_home_armour.erase(std::remove(idle_home_armour.begin(), idle_home_armour.end(), sid), idle_home_armour.end());
        }

        // 10. Heavy Armored Fist: ALWAYS keep 2 tanks as home garrison; launch 8+ tank waves together!
        const int garrison = 2;
        if (static_cast<int>(idle_home_armour.size()) >= 8 + garrison) {
            std::vector<int> strike;
            for (size_t i = static_cast<size_t>(garrison); i < idle_home_armour.size(); ++i) {
                strike.push_back(idle_home_armour[i]);
            }
            strike.insert(strike.end(), idle_front.begin(), idle_front.end());
            if (const auto* eb = pick_best_enemy_bldg(obs.base_x, obs.base_y)) {
                out.attack_building(strike, eb->id);
            } else if (const auto* eu = pick_best_enemy_unit(obs.base_x, obs.base_y)) {
                out.attack_unit(strike, eu->id);
            } else if (!remembered_enemy_bases_.empty()) {
                out.move(strike, remembered_enemy_bases_.front().x, remembered_enemy_bases_.front().y);
            } else {
                const int opp_x = std::clamp(obs.map_w - 1 - obs.base_x, 5, obs.map_w - 6);
                const int opp_y = std::clamp(obs.map_h - 1 - obs.base_y, 5, obs.map_h - 6);
                out.move(strike, opp_x, opp_y);
            }
        }
    }

private:
    uint8_t side_ = 0;
    uint8_t house_ = 0;
    int map_w_ = 64;
    int map_h_ = 64;
    std::vector<BotCoord> remembered_enemy_bases_;
    size_t sweep_idx_ = 0;
    uint32_t last_scout_tick_ = 0;
    int pending_after_concrete_ = -1;
    bool concrete_laid_for_next_ = false;
};

D2K_REGISTER_LEAGUE_BOT("v1_gemini", GeminiV1Bot);

}  // namespace
}  // namespace ai_league
}  // namespace d2k
