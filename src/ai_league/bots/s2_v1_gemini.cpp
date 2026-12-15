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

// Season 2 Gemini AI 1.0 (s2_v1_gemini):
//   Engineered specifically for strict human hand speed (4 actions / 5s = 48 EPM) across 6 diverse maps:
//   - Iron Law 1 (Macro > Micro): CY Place/Start -> HF Tanks/Harv -> Barracks -> Upgrades ALWAYS execute first
//   - Iron Law 2 (Zero Wasted EPM): Deduplicated Defense/Focus-Fire, max 1 repair, grouped-only movement
//   - Iron Law 3 (Max Power per Click): Wind(conc) -> Bar -> Ref1 -> Ref2 -> Wind2(conc) -> HF1 -> HF2 -> Ref3
//     (early 50cr Light Inf shreds enemy infantry & saves 900cr before HF1; then Heavy Tanks + Siege Tanks + Troopers!)
//   - Iron Law 4 (All-Map Intelligence): Furthest-unexplored scouting for 2P & 4P maps + 6x6 grouped zero-draw sweep
class GeminiS2V1Bot final : public LeagueBot {
public:
    std::string name() const override { return "s2_v1_gemini"; }

    void on_match_start(uint8_t side, uint8_t house, int map_w, int map_h) override {
        side_ = side;
        house_ = house;
        map_w_ = map_w;
        map_h_ = map_h;
        remembered_enemy_bases_.clear();
        sectors_.clear();
        const int cols = 8, rows = 8;
        for (int ry = 0; ry < rows; ++ry) {
            for (int rx = 0; rx < cols; ++rx) {
                const int cx = std::clamp(2 + rx * (map_w - 5) / (cols - 1), 2, map_w - 3);
                const int cy = std::clamp(2 + ry * (map_h - 5) / (rows - 1), 2, map_h - 3);
                sectors_.push_back(BotCoord{cx, cy});
            }
        }
        sector_cursor_ = 0;
        pending_after_concrete_ = -1;
        concrete_laid_for_next_ = false;
        ready_stuck_turns_ = 0;
        last_scout_tick_ = 0;
        last_home_target_id_ = -1;
        last_home_order_tick_ = 0;
        last_eng_target_id_ = -1;
        last_eng_order_tick_ = 0;
        last_focus_target_id_ = -1;
        last_focus_order_tick_ = 0;
        last_sweep_tick_ = 0;
        enemy_inf_seen_ = 0;
        enemy_armour_seen_ = 0;
    }

    void decide(const BotObs& obs, BotActionList& out) override {
        int budget = obs.action_budget_remaining;
        if (budget <= 0) return;

        auto can_act = [&]() -> bool { return budget > 0; };
        auto spend = [&]() { if (budget > 0) --budget; };

        const int min_dim = std::min(obs.map_w, obs.map_h);
        const bool small_map = (min_dim <= 64);
        const int home_r = std::clamp(min_dim / 4, 16, 24);

        // 0. Track discovered enemy building coordinates & enemy army composition
        for (const auto& eu : obs.enemy_units) {
            if (eu.side == 7 || eu.behavior == 1 || eu.behavior == 2) continue;
            if (eu.is_infantry) ++enemy_inf_seen_;
            else ++enemy_armour_seen_;
        }
        for (const auto& eb : obs.enemy_bldgs) {
            bool found = false;
            for (const auto& pt : remembered_enemy_bases_) {
                if (manhattan(pt.x, pt.y, eb.x, eb.y) <= 7) { found = true; break; }
            }
            if (!found) remembered_enemy_bases_.push_back(BotCoord{eb.x, eb.y});
        }
        remembered_enemy_bases_.erase(
            std::remove_if(remembered_enemy_bases_.begin(), remembered_enemy_bases_.end(), [&](const BotCoord& pt) {
                bool near_own = false;
                for (const auto& u : obs.own_units) {
                    if (u.is_combat() && manhattan(u.x, u.y, pt.x, pt.y) <= 6) { near_own = true; break; }
                }
                if (!near_own) return false;
                for (const auto& eb : obs.enemy_bldgs) {
                    if (manhattan(eb.x, eb.y, pt.x, pt.y) <= 8) return false;
                }
                return true;
            }),
            remembered_enemy_bases_.end());

        // 1. Inventory buildings & units
        int cy_count = 0, wind_count = 0, ref_count = 0, bar_count = 0;
        int lf_count = 0, hf_count = 0, out_count = 0, ht_count = 0;
        int ix_count = 0, pal_count = 0, tur_count = 0, silo_count = 0;
        for (const auto& b : obs.own_bldgs) {
            if (b.behavior == 2) ++cy_count;
            else if (b.behavior == 4) ++ref_count;
            else if (b.behavior == 11) ++bar_count;
            else if (b.behavior == 7) ++lf_count;
            else if (b.behavior == 8) ++hf_count;
            else if (b.behavior == 1) ++out_count;
            else if (b.behavior == 9 || b.behavior == 10) ++ht_count;
            else if (b.behavior == 16) ++tur_count;
            else if (b.behavior == 5) ++silo_count;
            else if (b.behavior == 17 || b.behavior == 18 || b.behavior == 19) ++pal_count;
            else if (name_has(b.name, "WIND")) ++wind_count;
            else if (name_has(b.name, "RESEARCH")) ++ix_count;
        }

        // PRIORITY 0a: Deploy MCV immediately
        if (cy_count == 0) {
            for (const auto& u : obs.own_units) {
                if (u.behavior == 6) {
                    std::vector<int> blockers;
                    for (const auto& o : obs.own_units) {
                        if (o.id != u.id && std::abs(o.x - u.x) <= 2 && std::abs(o.y - u.y) <= 2) {
                            blockers.push_back(o.id);
                        }
                    }
                    if (!blockers.empty() && budget >= 2) { out.scatter(blockers); spend(); }
                    if (can_act()) { out.deploy(u.id); spend(); }
                    return;
                }
            }
        }

        int harvesters = 0, carryalls = 0, engineers = 0;
        int inf_count = 0, armour_count = 0;
        std::vector<const BotUnitInfo*> own_harvesters;
        std::vector<const BotUnitInfo*> all_combat;
        std::vector<int> idle_home_armour;
        std::vector<int> idle_home_inf;
        std::vector<int> idle_home_all;
        std::vector<int> idle_front;
        std::vector<int> idle_engineers;
        std::vector<int> scout_candidates;

        for (const auto& u : obs.own_units) {
            if (u.behavior == 1) { ++harvesters; own_harvesters.push_back(&u); continue; }
            if (u.behavior == 2) { ++carryalls; continue; }
            if (u.behavior == 3) {
                ++engineers;
                if (u.is_idle()) idle_engineers.push_back(u.id);
                continue;
            }
            if (!u.is_combat()) continue;
            all_combat.push_back(&u);
            if (u.is_infantry) ++inf_count;
            else ++armour_count;

            const int d_base = manhattan(obs.base_x, obs.base_y, u.x, u.y);
            if (u.is_idle()) {
                if (d_base <= home_r) {
                    idle_home_all.push_back(u.id);
                    if (u.is_infantry) idle_home_inf.push_back(u.id);
                    else idle_home_armour.push_back(u.id);
                } else {
                    idle_front.push_back(u.id);
                }
                if (u.is_infantry || name_has(u.name, "TRIKE") || name_has(u.name, "QUAD") || name_has(u.name, "RAIDER")) {
                    scout_candidates.push_back(u.id);
                }
            }
        }

        auto remove_from_vec = [](std::vector<int>& v, int id) {
            v.erase(std::remove(v.begin(), v.end(), id), v.end());
        };

        // PRIORITY 0b: Place finished building immediately (never stall CY!)
        if (obs.bldg_queue_type >= 0 && obs.bldg_queue_ready && can_act()) {
            ++ready_stuck_turns_;
            if (ready_stuck_turns_ >= 4) {
                out.cancel_building(obs.bldg_queue_type);
                spend();
                ready_stuck_turns_ = 0;
                concrete_laid_for_next_ = false;
                pending_after_concrete_ = -1;
            } else {
                BuildPrefer pref = BuildPrefer::Base;
                bool is_conc = false;
                for (const auto& ab : obs.avail_bldgs) {
                    if (ab.type == obs.bldg_queue_type) {
                        if (ab.behavior == 15) is_conc = true;
                        else if (ab.behavior == 4) pref = BuildPrefer::Spice;
                        else if (ab.behavior == 8 || ab.behavior == 11 || ab.behavior == 16) pref = BuildPrefer::Front;
                        break;
                    }
                }
                if (is_conc) {
                    if (pending_after_concrete_ >= 0) {
                        for (const auto& ab : obs.avail_bldgs) {
                            if (ab.type == pending_after_concrete_) {
                                if (ab.behavior == 4) pref = BuildPrefer::Spice;
                                else if (ab.behavior == 8 || ab.behavior == 11 || ab.behavior == 16) pref = BuildPrefer::Front;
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
                spend();
            }
        } else if (!(obs.bldg_queue_type >= 0 && obs.bldg_queue_ready)) {
            ready_stuck_turns_ = 0;
        }

        std::vector<int> claimed;
        auto is_claimed = [&](int id) {
            return std::find(claimed.begin(), claimed.end(), id) != claimed.end();
        };

        // PRIORITY 0c: Anti-capture emergency sell & Red-Alert Anti-Engineer Sniper
        if (can_act()) {
            for (const auto& b : obs.own_bldgs) {
                if (b.behavior != 4 && b.behavior != 8 && b.behavior != 11 && b.behavior != 7) continue;
                bool eng_imminent = false;
                for (const auto& eu : obs.enemy_units) {
                    if (eu.behavior == 3 && manhattan(b.x, b.y, eu.x, eu.y) <= 2) { eng_imminent = true; break; }
                }
                if (eng_imminent) {
                    out.sell_building(b.id);
                    spend();
                    break;
                }
            }
        }
        if (can_act()) {
            for (const auto& eu : obs.enemy_units) {
                if (eu.behavior != 3) continue;
                if (manhattan(obs.base_x, obs.base_y, eu.x, eu.y) > home_r + 10) continue;
                if (eu.id == last_eng_target_id_ && obs.tick < last_eng_order_tick_ + 75) break;
                std::vector<std::pair<int, int>> cands;
                for (const auto* u : all_combat) {
                    const int d = manhattan(u->x, u->y, eu.x, eu.y);
                    if (d <= 20) cands.push_back({d, u->id});
                }
                std::sort(cands.begin(), cands.end());
                std::vector<int> snipers;
                for (size_t i = 0; i < cands.size() && i < 6; ++i) {
                    snipers.push_back(cands[i].second);
                    claimed.push_back(cands[i].second);
                    remove_from_vec(idle_home_all, cands[i].second);
                    remove_from_vec(idle_home_armour, cands[i].second);
                    remove_from_vec(idle_home_inf, cands[i].second);
                    remove_from_vec(idle_front, cands[i].second);
                }
                if (!snipers.empty()) {
                    out.attack_unit(snipers, eu.id);
                    spend();
                    last_eng_target_id_ = eu.id;
                    last_eng_order_tick_ = obs.tick;
                }
                break;
            }
        }

        // PRIORITY 1: MACRO ALWAYS FIRST (CY -> HF -> Barracks -> Upgrades!)
        auto find_bldg = [&](auto&& pred) -> int {
            for (const auto& ab : obs.avail_bldgs) {
                if (pred(ab)) return ab.type;
            }
            return -1;
        };

        if (obs.bldg_queue_type < 0 && cy_count > 0 && can_act()) {
            const int conc1_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 15 && !name_has(b.name, "CONC2"); });
            const int wind_t = find_bldg([](const BotAvailBldg& b) { return b.power_delta < 0; });
            const int ref_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 4; });
            const int bar_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 11; });
            const int lf_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 7; });
            const int hf_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 8; });
            const int out_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 1; });
            const int ht_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 9 || b.behavior == 10; });
            const int ix_t = find_bldg([](const BotAvailBldg& b) { return name_has(b.name, "RESEARCH"); });
            const int tur_m = find_bldg([](const BotAvailBldg& b) { return b.behavior == 16; });
            const int pal_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 17 || b.behavior == 18 || b.behavior == 19; });
            const int silo_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 5; });

            const int pwr_needed = (ref_count < 2) ? 45 : ((hf_count == 0) ? 160 : 115);
            int want = -1;
            if (wind_t >= 0 && (wind_count == 0 || obs.low_power || obs.power_margin() < pwr_needed)) {
                want = wind_t;
            } else if (bar_t >= 0 && bar_count == 0) {
                want = bar_t;
            } else if (ref_t >= 0 && ref_count == 0) {
                want = ref_t;
            } else if (bar_t >= 0 && bar_count < 2) {
                want = bar_t;  // 2nd Barracks spends 5000 start cash -> 2x early anti-infantry dominance!
            } else if (ref_t >= 0 && ref_count < 2) {
                want = ref_t;
            } else if (hf_t >= 0 && hf_count == 0) {
                want = hf_t;
            } else if (small_map && tur_m >= 0 && tur_count < 1 && armour_count >= 1) {
                want = tur_m;  // 1 Zero-EPM Gun Turret on small maps!
            } else if (hf_t >= 0 && hf_count < 2 && armour_count >= 1) {
                want = hf_t;   // Double Heavy Factory!
            } else if (ref_t >= 0 && ref_count < 3 && armour_count >= 2) {
                want = ref_t;  // 3rd Refinery + free 3rd Harvester!
            } else if (lf_t >= 0 && lf_count == 0 && armour_count >= 2) {
                want = lf_t;   // Fast Trikes/Raiders for Harvester Raiding!
            } else if (silo_t >= 0 && obs.storage > 0 && obs.spice * 100 >= obs.storage * 85 && silo_count < 3) {
                want = silo_t;
            } else if (obs.tick >= 20000 && armour_count >= 6 && obs.total_credits >= 800) {
                if (out_t >= 0 && out_count == 0) want = out_t;
                else if (ht_t >= 0 && ht_count == 0) want = ht_t;
                else if (ix_t >= 0 && ix_count == 0) want = ix_t;
                else if (pal_t >= 0 && pal_count == 0) want = pal_t;
            }
            if (want >= 0) {
                // Lay concrete before Wind Traps ONLY when NOT in low power (never stall during a brownout!)
                if (want == wind_t && !obs.low_power && !concrete_laid_for_next_ && conc1_t >= 0) {
                    pending_after_concrete_ = want;
                    out.start_building(conc1_t);
                } else {
                    out.start_building(want);
                }
                spend();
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
        const int eng_t = find_unit([](const BotAvailUnit& u) { return u.behavior == 3; });
        const int trike_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "TRIKE"); });
        const int raider_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "RAIDER"); });
        const int quad_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "QUAD"); });
        const int tank_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "COMBAT_TANK"); });
        const int siege_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "SIEGE_TANK"); });
        const int missile_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "MISSILE_TANK"); });
        const int sonic_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "SONIC_TANK"); });
        const int devas_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "DEVASTATOR"); });
        const int trooper_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "TROOPER"); });
        const int sard_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "SARDAUKAR"); });
        const int inf_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "LIGHT_INF"); });

        bool hf_busy = false;
        for (const auto& q : obs.unit_queues) {
            if (q.type == harv_t || q.type == tank_t || q.type == siege_t ||
                q.type == missile_t || q.type == sonic_t || q.type == devas_t) {
                hf_busy = true;
                break;
            }
        }

        // PRIORITY 1b: Heavy Factory (700-1050cr per click = ultimate 48-EPM efficiency!)
        if (hf_count > 0 && !hf_busy && can_act()) {
            const int desired_harv = std::max(2, ref_count + 1);
            if (harv_t >= 0 && harvesters < desired_harv &&
                (harvesters < ref_count || (armour_count >= 3 && obs.total_credits >= 300))) {
                out.train_unit(harv_t, 1);
                spend();
                hf_busy = true;
            } else if (obs.total_credits >= 80) {
                int veh = tank_t;
                // Adaptive Siege Tank ratio: 1:2 vs infantry swarms, 1:5 vs tank-heavy opponents!
                const bool vs_inf_swarm = (enemy_inf_seen_ > enemy_armour_seen_ * 2 + 12);
                const int siege_mod = vs_inf_swarm ? 3 : 5;
                if (armour_count >= (siege_mod - 1) && (armour_count % siege_mod == siege_mod - 1) && siege_t >= 0) {
                    veh = siege_t;
                } else if (armour_count >= 5 && armour_count % 6 == 5 && obs.total_credits >= 600) {
                    if (sonic_t >= 0) veh = sonic_t;
                    else if (devas_t >= 0) veh = devas_t;
                    else if (missile_t >= 0) veh = missile_t;
                }
                if (veh >= 0) {
                    out.train_unit(veh, 1);
                    spend();
                    hf_busy = true;
                }
            }
        }

        // PRIORITY 1b2: Light Factory (only on surplus so it NEVER starves 48-EPM combat micro!)
        if (lf_count > 0 && hf_busy && obs.total_credits >= 550 && can_act()) {
            const bool lf_busy = is_unit_queued(trike_t) || is_unit_queued(raider_t) || is_unit_queued(quad_t);
            if (!lf_busy) {
                const int fast_t = (raider_t >= 0) ? raider_t : trike_t;
                const int lf_unit = (quad_t >= 0 && armour_count % 2 == 1) ? quad_t : fast_t;
                if (lf_unit >= 0) {
                    out.train_unit(lf_unit, 1);
                    spend();
                }
            }
        }

        // PRIORITY 1c: Barracks Production (strong 22 Light Inf anti-infantry early, then Troopers + Engineers)
        if (bar_count > 0 && obs.total_credits >= 80 && can_act()) {
            const bool bar_busy = is_unit_queued(inf_t) || is_unit_queued(trooper_t) ||
                                  is_unit_queued(sard_t) || is_unit_queued(eng_t);
            if (!bar_busy) {
                const int inf_cap = (hf_count > 0) ? 15 : 22;
                const int total_combat = inf_count + armour_count;
                int want_u = -1;
                if (eng_t >= 0 && engineers < 2 && total_combat >= 8 && !obs.enemy_bldgs.empty() &&
                    obs.total_credits >= 250) {
                    want_u = eng_t;
                } else if (sard_t >= 0 && inf_count < inf_cap && obs.total_credits >= 200) {
                    want_u = sard_t;
                } else if (trooper_t >= 0 && inf_count < inf_cap) {
                    want_u = trooper_t;
                } else if (inf_t >= 0 && (trooper_t < 0 ? inf_count < 22 : inf_count < 6)) {
                    want_u = inf_t;
                }
                if (want_u >= 0) {
                    out.train_unit(want_u, 1);
                    spend();
                }
            }
        }

        // PRIORITY 1d: Upgrades (after HF1 lands)
        if (obs.upgrading_group < 0 && cy_count > 0 && hf_count >= 1 && can_act()) {
            bool started_upg = false;
            if (bar_count >= 1 && obs.total_credits >= 200) {
                for (const auto& ug : obs.upgradeable_bldgs) {
                    if (name_has(ug.name, "BARRACKS") && ug.level < 1) {
                        out.upgrade_building(ug.type);
                        spend();
                        started_upg = true;
                        break;
                    }
                }
            }
            if (!started_upg && armour_count >= 3 && obs.total_credits >= 350 && can_act()) {
                for (const auto& ug : obs.upgradeable_bldgs) {
                    if (name_has(ug.name, "HEAVY") && ug.level < 1) {
                        out.upgrade_building(ug.type);
                        spend();
                        started_upg = true;
                        break;
                    }
                }
            }
            if (!started_upg && lf_count >= 1 && obs.total_credits >= 300 && can_act()) {
                for (const auto& ug : obs.upgradeable_bldgs) {
                    if (name_has(ug.name, "LIGHT") && ug.level < 1) {
                        out.upgrade_building(ug.type);
                        spend();
                        break;
                    }
                }
            }
        }

        // Target selection helpers (skip worms & flying Carryalls!)
        auto pick_best_enemy_bldg = [&](int rx, int ry) -> const BotBldgInfo* {
            const BotBldgInfo* best = nullptr;
            int best_s = 1 << 20;
            for (const auto& eb : obs.enemy_bldgs) {
                int p = 30;
                if (eb.behavior == 2) p = 0;        // CY
                else if (eb.behavior == 8) p = 3;   // Heavy Factory
                else if (eb.behavior == 4) p = 5;   // Refinery
                else if (eb.behavior == 16) p = 6;  // Turret
                else if (eb.behavior == 11) p = 9;  // Barracks
                else if (eb.behavior == 7) p = 11;  // Light Factory
                const int s = p * 5 + manhattan(rx, ry, eb.x, eb.y) * 2;
                if (s < best_s) { best_s = s; best = &eb; }
            }
            return best;
        };
        auto pick_combat_target = [&](int rx, int ry, int max_dist, bool allow_harvester) -> const BotUnitInfo* {
            const BotUnitInfo* best = nullptr;
            int best_s = 1 << 20;
            for (const auto& eu : obs.enemy_units) {
                if (eu.side == 7 || eu.behavior == 2) continue;
                if (!allow_harvester && eu.behavior == 1) continue;
                const int d = manhattan(rx, ry, eu.x, eu.y);
                if (d > max_dist) continue;
                int bias = 0;
                if (eu.behavior == 3) bias = -40;
                else if (eu.behavior == 1) bias = 18;
                else if (!eu.is_infantry) bias = -4;
                const int hp_pct = (eu.max_hp > 0) ? (eu.hp * 100 / eu.max_hp) : 100;
                const int s = d * 4 + bias + hp_pct / 12;
                if (s < best_s) { best_s = s; best = &eu; }
            }
            return best;
        };

        // PRIORITY 2a: Furthest-Unexplored Early Scout (works on ALL 2P & 4P maps!)
        if (remembered_enemy_bases_.empty() && obs.enemy_bldgs.empty() &&
            !scout_candidates.empty() && (last_scout_tick_ == 0 || obs.tick >= last_scout_tick_ + 225) && can_act()) {
            BotCoord pt{std::clamp(obs.map_w - 1 - obs.base_x, 5, obs.map_w - 6),
                        std::clamp(obs.map_h - 1 - obs.base_y, 5, obs.map_h - 6)};
            if (sector_cursor_ > 0 && !obs.scout_targets.empty()) {
                const size_t n = obs.scout_targets.size();
                pt = obs.scout_targets[(n - 1) - (sector_cursor_ % n)];
            }
            ++sector_cursor_;
            last_scout_tick_ = obs.tick;
            const int sid = scout_candidates[0];
            out.move({sid}, pt.x, pt.y);
            spend();
            remove_from_vec(idle_home_all, sid);
            remove_from_vec(idle_home_armour, sid);
            remove_from_vec(idle_home_inf, sid);
        }

        // PRIORITY 2b: Active Base, Building & Harvester Defense (1 grouped order, 50-tick dedup)
        const BotUnitInfo* home_threat = pick_combat_target(obs.base_x, obs.base_y, home_r + 3, false);
        if (!home_threat) {
            for (const auto& b : obs.own_bldgs) {
                if (b.under_attack) {
                    if (const auto* atk = pick_combat_target(b.x, b.y, 16, false)) { home_threat = atk; break; }
                }
            }
        }
        if (!home_threat) {
            for (const auto* h : own_harvesters) {
                if (const auto* raider = pick_combat_target(h->x, h->y, 16, false)) { home_threat = raider; break; }
            }
        }
        if (home_threat && can_act()) {
            const bool need_order = (home_threat->id != last_home_target_id_) ||
                                    (obs.tick >= last_home_order_tick_ + 50) ||
                                    !idle_home_all.empty();
            if (need_order) {
                std::vector<int> defenders;
                for (const auto* u : all_combat) {
                    if (is_claimed(u->id)) continue;
                    if (manhattan(u->x, u->y, home_threat->x, home_threat->y) <= 18 &&
                        (u->is_idle() || manhattan(u->x, u->y, obs.base_x, obs.base_y) <= home_r)) {
                        defenders.push_back(u->id);
                        claimed.push_back(u->id);
                        remove_from_vec(idle_home_all, u->id);
                        remove_from_vec(idle_home_armour, u->id);
                        remove_from_vec(idle_home_inf, u->id);
                        remove_from_vec(idle_front, u->id);
                    }
                }
                if (!defenders.empty()) {
                    out.attack_unit(defenders, home_threat->id);
                    spend();
                    last_home_target_id_ = home_threat->id;
                    last_home_order_tick_ = obs.tick;
                }
            }
        }

        // PRIORITY 2c: Surgical Single-Cluster Focus-Fire (1 high-impact action per battle, never burns 2 EPM!)
        if (can_act()) {
            const BotUnitInfo* best_tgt = nullptr;
            int best_score = -100000;
            for (const auto& eu : obs.enemy_units) {
                if (eu.side == 7 || eu.behavior == 2) continue;
                int nearby = 0;
                int min_d = 999;
                for (const auto* u : all_combat) {
                    if (is_claimed(u->id)) continue;
                    const int d = manhattan(u->x, u->y, eu.x, eu.y);
                    if (d <= 13) { ++nearby; if (d < min_d) min_d = d; }
                }
                if (nearby < 2) continue;
                const int hp_pct = (eu.max_hp > 0) ? (eu.hp * 100 / eu.max_hp) : 100;
                int prio = 30;
                if (eu.behavior == 3) prio = 150;
                else if (eu.behavior == 1 && min_d <= 8) prio = 95;
                else if (eu.behavior == 1) prio = 10;
                else if (!eu.is_infantry) prio = 50;
                const int sc = prio + nearby * 10 + (100 - hp_pct) - min_d * 3;
                if (sc > best_score) { best_score = sc; best_tgt = &eu; }
            }
            if (best_tgt &&
                (best_tgt->id != last_focus_target_id_ || obs.tick >= last_focus_order_tick_ + 25)) {
                std::vector<int> squad;
                for (const auto* u : all_combat) {
                    if (!is_claimed(u->id) && manhattan(u->x, u->y, best_tgt->x, best_tgt->y) <= 13) {
                        squad.push_back(u->id);
                        claimed.push_back(u->id);
                        remove_from_vec(idle_home_all, u->id);
                        remove_from_vec(idle_home_armour, u->id);
                        remove_from_vec(idle_home_inf, u->id);
                        remove_from_vec(idle_front, u->id);
                    }
                }
                if (squad.size() >= 2) {
                    out.attack_unit(squad, best_tgt->id);
                    spend();
                    last_focus_target_id_ = best_tgt->id;
                    last_focus_order_tick_ = obs.tick;
                }
            }
        }

        // PRIORITY 3a: Frontline idle group (1 grouped order!)
        if (!idle_front.empty() && can_act()) {
            int fx = obs.base_x, fy = obs.base_y;
            for (const auto& u : obs.own_units) {
                if (u.id == idle_front[0]) { fx = u.x; fy = u.y; break; }
            }
            if (const auto* near_eu = pick_combat_target(fx, fy, 14, false)) {
                out.attack_unit(idle_front, near_eu->id);
                spend();
            } else if (const auto* eb = pick_best_enemy_bldg(fx, fy)) {
                out.attack_building(idle_front, eb->id);
                spend();
            } else if (const auto* eu = pick_combat_target(fx, fy, 1000, true)) {
                out.attack_unit(idle_front, eu->id);
                spend();
            } else if (!remembered_enemy_bases_.empty()) {
                out.move(idle_front, remembered_enemy_bases_.front().x, remembered_enemy_bases_.front().y);
                spend();
            } else if (!sectors_.empty()) {
                const BotCoord& pt = sectors_[sector_cursor_ % sectors_.size()];
                ++sector_cursor_;
                out.move(idle_front, pt.x, pt.y);
                spend();
            }
        }

        // PRIORITY 3a2: Fast Harvester Raider Squad (2-3 Trikes/Raiders snipe visible enemy Harvesters!)
        if (!home_threat && !idle_home_armour.empty() && can_act()) {
            const BotUnitInfo* enemy_harv = nullptr;
            int best_hd = 1 << 20;
            for (const auto& eu : obs.enemy_units) {
                if (eu.behavior == 1 && eu.side != 7) {
                    const int d = manhattan(obs.base_x, obs.base_y, eu.x, eu.y);
                    if (d < best_hd) { best_hd = d; enemy_harv = &eu; }
                }
            }
            if (enemy_harv) {
                std::vector<int> raiders;
                for (const auto* u : all_combat) {
                    if (!u->is_idle()) continue;
                    if (name_has(u->name, "TRIKE") || name_has(u->name, "RAIDER")) {
                        raiders.push_back(u->id);
                        if (raiders.size() >= 3) break;
                    }
                }
                if (raiders.size() >= 2) {
                    out.attack_unit(raiders, enemy_harv->id);
                    spend();
                    for (int id : raiders) {
                        remove_from_vec(idle_home_all, id);
                        remove_from_vec(idle_home_armour, id);
                        remove_from_vec(idle_front, id);
                    }
                }
            }
        }

        // PRIORITY 3b: Sledgehammer Wave Push + High-Priority Zero-Draw Cleanup Sweep!
        bool any_ground_enemy = false;
        for (const auto& eu : obs.enemy_units) {
            if (eu.side != 7 && eu.behavior != 2) { any_ground_enemy = true; break; }
        }
        if (obs.tick >= 18000 && obs.tick >= last_sweep_tick_ + 750 &&
            obs.enemy_bldgs.empty() && !any_ground_enemy && !sectors_.empty() &&
            !all_combat.empty() && can_act()) {
            remembered_enemy_bases_.clear();
            last_sweep_tick_ = obs.tick;
            std::vector<int> g1, g2;
            for (size_t i = 0; i < all_combat.size(); ++i) {
                if (i % 2 == 0) g1.push_back(all_combat[i]->id);
                else g2.push_back(all_combat[i]->id);
            }
            if (!g1.empty() && can_act()) {
                const BotCoord& pt = sectors_[sector_cursor_ % sectors_.size()];
                ++sector_cursor_;
                out.move(g1, pt.x, pt.y);
                spend();
            }
            if (!g2.empty() && can_act()) {
                const BotCoord& pt = sectors_[sector_cursor_ % sectors_.size()];
                ++sector_cursor_;
                out.move(g2, pt.x, pt.y);
                spend();
            }
        }

        const int h_all = static_cast<int>(idle_home_all.size());
        const int h_arm = static_cast<int>(idle_home_armour.size());
        const bool safe_econ = (ref_count >= 2 || obs.tick >= 6500);
        const bool cleanup_phase = (obs.tick >= 18000 && obs.enemy_bldgs.empty());
        const bool launch =
            (h_arm >= 5) ||
            (h_arm >= 3 && h_all >= 8 && safe_econ) ||
            (safe_econ && h_all >= 11) ||
            (h_all >= 15) ||
            (obs.total_credits >= 2000 && h_all >= 4) ||
            (cleanup_phase && h_all >= 1);
        if (launch && can_act()) {
            std::vector<int> strike;
            int kept_inf = 0;
            for (int uid : idle_home_armour) strike.push_back(uid);
            for (int uid : idle_home_inf) {
                if (kept_inf < 2 && h_all >= 8 && obs.tick < 20000) { ++kept_inf; continue; }
                strike.push_back(uid);
            }
            if (!strike.empty()) {
                if (const auto* eb = pick_best_enemy_bldg(obs.base_x, obs.base_y)) {
                    out.attack_building(strike, eb->id);
                    spend();
                } else if (const auto* eu = pick_combat_target(obs.base_x, obs.base_y, 1000, true)) {
                    out.attack_unit(strike, eu->id);
                    spend();
                } else if (!remembered_enemy_bases_.empty()) {
                    out.move(strike, remembered_enemy_bases_.front().x, remembered_enemy_bases_.front().y);
                    spend();
                } else if (!sectors_.empty()) {
                    const BotCoord& pt = sectors_[sector_cursor_ % sectors_.size()];
                    ++sector_cursor_;
                    out.move(strike, pt.x, pt.y);
                    spend();
                }
            }
        }

        // PRIORITY 4: Superweapons, Engineer Capture, Carryalls, 1 Core Repair, Late-Game Sweep
        if (can_act()) {
            for (const auto& q : obs.unit_queues) {
                if (!q.ready) continue;
                for (const auto& au : obs.avail_units) {
                    if (au.type != q.type) continue;
                    if (au.behavior == 9 || au.behavior == 10 || au.behavior == 12 || au.behavior == 4) {
                        int sx = -1, sy = -1;
                        if (const auto* eb = pick_best_enemy_bldg(obs.base_x, obs.base_y)) {
                            sx = eb->x; sy = eb->y;
                        } else if (!remembered_enemy_bases_.empty()) {
                            sx = remembered_enemy_bases_.front().x;
                            sy = remembered_enemy_bases_.front().y;
                        }
                        if (sx >= 0 && sy >= 0 && can_act()) {
                            out.special_weapon(au.behavior, sx, sy);
                            spend();
                            break;
                        }
                    }
                }
            }
        }
        if (!idle_engineers.empty() && !obs.enemy_bldgs.empty() && can_act()) {
            if (const auto* cap = pick_best_enemy_bldg(obs.base_x, obs.base_y)) {
                out.attack_building(idle_engineers, cap->id);
                spend();
            }
        }
        if (carry_t >= 0 && ht_count > 0 && carryalls < 2 && obs.total_credits >= 1000 &&
            !is_unit_queued(carry_t) && can_act()) {
            out.train_unit(carry_t, 1);
            spend();
        }
        if (obs.total_credits >= 250 && can_act()) {
            for (const auto& b : obs.own_bldgs) {
                if (b.repairing || b.max_hp <= 0) continue;
                if ((b.behavior == 2 || b.behavior == 4 || b.behavior == 8 || b.behavior == 16) &&
                    (b.under_attack || b.hp * 100 < b.max_hp * 55)) {
                    out.repair_building(b.id);
                    spend();
                    break;
                }
            }
        }
    }

private:
    uint8_t side_ = 0;
    uint8_t house_ = 0;
    int map_w_ = 64;
    int map_h_ = 64;
    std::vector<BotCoord> remembered_enemy_bases_;
    std::vector<BotCoord> sectors_;
    size_t sector_cursor_ = 0;
    int pending_after_concrete_ = -1;
    bool concrete_laid_for_next_ = false;
    int ready_stuck_turns_ = 0;
    uint32_t last_scout_tick_ = 0;
    int last_home_target_id_ = -1;
    uint32_t last_home_order_tick_ = 0;
    int last_eng_target_id_ = -1;
    uint32_t last_eng_order_tick_ = 0;
    int last_focus_target_id_ = -1;
    uint32_t last_focus_order_tick_ = 0;
    uint32_t last_sweep_tick_ = 0;
    int enemy_inf_seen_ = 0;
    int enemy_armour_seen_ = 0;
};

D2K_REGISTER_LEAGUE_BOT("s2_v1_gemini", GeminiS2V1Bot);

}  // namespace
}  // namespace ai_league
}  // namespace d2k
