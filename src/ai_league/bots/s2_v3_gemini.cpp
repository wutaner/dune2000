#include "ai_league/bot_api.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <string>
#include <unordered_map>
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

// Season 2 Gemini AI 3.0 (s2_v3_gemini):
//   Parameterized 22-gene 48-EPM RTS Commander designed for `--evolve` + multi-map dominance:
//   - Zero-waste EPM priority scheduler with claimed-unit protection & target cooldown dedup
//   - Evolvable opening (concrete policy, Bar2 timing, early zero-EPM Gun Turrets, LF vs HF timing, Ref2/Ref3)
//   - Evolvable army composition (early anti-infantry cap, mid-game Trooper/Tank/Siege mix, Barracks/HF upgrade timing)
//   - Emergency anti-capture sell, dead-economy salvage, furthest-unexplored scouting, and grouped 8x8 zero-draw sweep
class GeminiS2V3Bot final : public LeagueBot {
public:
    std::string name() const override { return "s2_v3_gemini"; }

    std::string default_params() const override {
        std::ostringstream oss;
        oss << "use_conc=" << g_.use_conc
            << ",bar2_stage=" << g_.bar2_stage
            << ",early_tur=" << g_.early_tur
            << ",mid_tur=" << g_.mid_tur
            << ",lf_stage=" << g_.lf_stage
            << ",hf_before_ref2=" << g_.hf_before_ref2
            << ",early_inf=" << g_.early_inf
            << ",mid_inf=" << g_.mid_inf
            << ",bar_upg=" << g_.bar_upg
            << ",hf_upg_arm=" << g_.hf_upg_arm
            << ",siege_mod=" << g_.siege_mod
            << ",pwr_early=" << g_.pwr_early
            << ",pwr_mid=" << g_.pwr_mid
            << ",wave_arm=" << g_.wave_arm
            << ",wave_all=" << g_.wave_all
            << ",safe_tick=" << g_.safe_tick
            << ",focus_r=" << g_.focus_r
            << ",home_pct=" << g_.home_pct
            << ",harv_def_r=" << g_.harv_def_r
            << ",garrison=" << g_.garrison
            << ",use_raiders=" << g_.use_raiders
            << ",ref3_arm=" << g_.ref3_arm
            << ",ref2_hold=" << g_.ref2_hold
            << ",sm_tur=" << g_.sm_tur
            << ",sm_wave=" << g_.sm_wave
            << ",sm_safe_t=" << g_.sm_safe_t
            << ",harv_prio=" << g_.harv_prio
            << ",ref3_first=" << g_.ref3_first
            << ",hf_max=" << g_.hf_max
            << ",dist_w=" << g_.dist_w
            << ",arm_prio=" << g_.arm_prio
            << ",combat_cd=" << g_.combat_cd
            << ",use_eng=" << g_.use_eng;
        return oss.str();
    }

    void set_params(const std::string& params) override {
        size_t p = 0;
        while (p < params.size()) {
            size_t c = params.find(',', p);
            std::string tok = params.substr(p, c == std::string::npos ? std::string::npos : c - p);
            size_t eq = tok.find('=');
            if (eq != std::string::npos) {
                std::string k = tok.substr(0, eq);
                int v = std::atoi(tok.substr(eq + 1).c_str());
                if (k == "use_conc") g_.use_conc = std::clamp(v, 0, 2);
                else if (k == "bar2_stage") g_.bar2_stage = std::clamp(v, 0, 4);
                else if (k == "early_tur") g_.early_tur = std::clamp(v, 0, 3);
                else if (k == "mid_tur") g_.mid_tur = std::clamp(v, 0, 3);
                else if (k == "lf_stage") g_.lf_stage = std::clamp(v, 0, 3);
                else if (k == "hf_before_ref2") g_.hf_before_ref2 = std::clamp(v, 0, 1);
                else if (k == "early_inf") g_.early_inf = std::clamp(v, 8, 60);
                else if (k == "mid_inf") g_.mid_inf = std::clamp(v, 4, 38);
                else if (k == "bar_upg") g_.bar_upg = std::clamp(v, 0, 5);
                else if (k == "hf_upg_arm") g_.hf_upg_arm = std::clamp(v, 0, 8);
                else if (k == "siege_mod") g_.siege_mod = std::clamp(v, 2, 7);
                else if (k == "pwr_early") g_.pwr_early = std::clamp(v, 15, 110);
                else if (k == "pwr_mid") g_.pwr_mid = std::clamp(v, 50, 170);
                else if (k == "wave_arm") g_.wave_arm = std::clamp(v, 2, 12);
                else if (k == "wave_all") g_.wave_all = std::clamp(v, 5, 45);
                else if (k == "safe_tick") g_.safe_tick = std::clamp(v, 2000, 14000);
                else if (k == "focus_r") g_.focus_r = std::clamp(v, 8, 18);
                else if (k == "home_pct") g_.home_pct = std::clamp(v, 18, 36);
                else if (k == "harv_def_r") g_.harv_def_r = std::clamp(v, 10, 22);
                else if (k == "garrison") g_.garrison = std::clamp(v, 0, 4);
                else if (k == "use_raiders") g_.use_raiders = std::clamp(v, 0, 1);
                else if (k == "ref3_arm") g_.ref3_arm = std::clamp(v, 0, 6);
                else if (k == "ref2_hold") g_.ref2_hold = std::clamp(v, 8, 50);
                else if (k == "sm_tur") g_.sm_tur = std::clamp(v, 0, 3);
                else if (k == "sm_wave") g_.sm_wave = std::clamp(v, 6, 45);
                else if (k == "sm_safe_t") g_.sm_safe_t = std::clamp(v, 1500, 14000);
                else if (k == "harv_prio") g_.harv_prio = std::clamp(v, 40, 140);
                else if (k == "ref3_first") g_.ref3_first = std::clamp(v, 0, 1);
                else if (k == "hf_max") g_.hf_max = std::clamp(v, 1, 3);
                else if (k == "dist_w") g_.dist_w = std::clamp(v, 2, 8);
                else if (k == "arm_prio") g_.arm_prio = std::clamp(v, 30, 95);
                else if (k == "combat_cd") g_.combat_cd = std::clamp(v, 0, 125);
                else if (k == "use_eng") g_.use_eng = std::clamp(v, 0, 1);
            }
            if (c == std::string::npos) break;
            p = c + 1;
        }
    }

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
        cleanup_pts_.clear();
        const int cgrid = (std::min(map_w, map_h) <= 64) ? 4 : 5;
        for (int ry = 0; ry < cgrid; ++ry) {
            for (int rx = 0; rx < cgrid; ++rx) {
                const int cx = std::clamp(5 + rx * (map_w - 11) / (cgrid - 1), 4, map_w - 5);
                const int cy = std::clamp(5 + ry * (map_h - 11) / (cgrid - 1), 4, map_h - 5);
                cleanup_pts_.push_back(BotCoord{cx, cy});
            }
        }
        sectors_sorted_ = false;
        sector_cursor_ = 0;
        pending_after_concrete_ = -1;
        concrete_laid_for_next_ = false;
        ready_stuck_turns_ = 0;
        blocked_bldg_type_ = -1;
        blocked_until_tick_ = 0;
        last_scout_tick_ = 0;
        last_home_target_id_ = -1;
        last_home_order_tick_ = 0;
        last_eng_target_id_ = -1;
        last_eng_order_tick_ = 0;
        last_focus_target_id_ = -1;
        last_focus_order_tick_ = 0;
        last_sweep_tick_ = 0;
        last_bar_preq_tick_ = 0;
        last_hf_preq_tick_ = 0;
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
        const int home_r = std::clamp(min_dim * g_.home_pct / 100, 14, 28);

        if (!sectors_sorted_ && obs.base_x > 0 && obs.base_y > 0) {
            std::sort(cleanup_pts_.begin(), cleanup_pts_.end(), [&](const BotCoord& a, const BotCoord& b) {
                return manhattan(obs.base_x, obs.base_y, a.x, a.y) > manhattan(obs.base_x, obs.base_y, b.x, b.y);
            });
            sectors_sorted_ = true;
        }

        // 0. Track discovered enemy buildings & unit composition
        bool any_real_enemy_unit = false;
        for (const auto& eu : obs.enemy_units) {
            if (eu.side == 7 || eu.behavior == 2) continue;
            any_real_enemy_unit = true;
            if (eu.behavior == 1) continue;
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

        // 1. Inventory buildings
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

        // Inventory units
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
        std::vector<int> claimed;
        auto is_claimed = [&](int id) {
            return std::find(claimed.begin(), claimed.end(), id) != claimed.end();
        };

        // PRIORITY 0b: Place finished building immediately (scatter blocking units if stuck, never infinite-loop!)
        if (obs.bldg_queue_type >= 0 && obs.bldg_queue_ready && can_act()) {
            ++ready_stuck_turns_;
            if (ready_stuck_turns_ == 2) {
                // Scatter any own units standing on base rock that might block placement!
                std::vector<int> blockers;
                for (const auto* u : all_combat) {
                    if (manhattan(obs.base_x, obs.base_y, u->x, u->y) <= 12) blockers.push_back(u->id);
                }
                if (!blockers.empty() && budget >= 2) {
                    out.scatter(blockers);
                    spend();
                }
            }
            if (ready_stuck_turns_ >= 5) {
                blocked_bldg_type_ = obs.bldg_queue_type;
                blocked_until_tick_ = obs.tick + 1500;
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
                if (ready_stuck_turns_ >= 2 && !is_conc) pref = BuildPrefer::Base;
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

        // PRIORITY 0c: Anti-capture emergency sell + Dead-economy salvage sell!
        if (can_act()) {
            bool sold = false;
            for (const auto& b : obs.own_bldgs) {
                if (b.behavior != 4 && b.behavior != 8 && b.behavior != 11 && b.behavior != 7) continue;
                bool eng_imminent = false;
                for (const auto& eu : obs.enemy_units) {
                    if (eu.behavior == 3 && manhattan(b.x, b.y, eu.x, eu.y) <= 2) { eng_imminent = true; break; }
                }
                if (eng_imminent) {
                    out.sell_building(b.id);
                    spend();
                    sold = true;
                    break;
                }
            }
            // If all harvesters are dead in late game, sell only truly redundant buildings (NEVER sell Ref2/HF2/Turret early!)
            if (!sold && obs.tick >= 12000 && harvesters == 0 && obs.total_credits < 800 && can_act()) {
                for (const auto& b : obs.own_bldgs) {
                    if (b.behavior == 5 || (b.behavior == 11 && bar_count > 1) ||
                        (b.behavior == 7 && hf_count > 0) || b.behavior == 1) {
                        out.sell_building(b.id);
                        spend();
                        break;
                    }
                }
            }
        }

        // PRIORITY 0d: Red-Alert Anti-Engineer Sniper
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

        // PRIORITY 1a: Evolvable Build Order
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

            const int pwr_needed = (ref_count < 2 && hf_count == 0) ? g_.pwr_early
                                 : ((hf_count == 0) ? 155 : g_.pwr_mid);
            int want = -1;
            if (wind_t >= 0 && (wind_count == 0 || obs.low_power || obs.power_margin() < pwr_needed)) {
                want = wind_t;
            } else if (bar_t >= 0 && bar_count == 0) {
                want = bar_t;
            } else if (g_.bar2_stage == 1 && bar_t >= 0 && bar_count < 2) {
                want = bar_t;
            } else if (ref_t >= 0 && ref_count == 0) {
                want = ref_t;
            } else if (g_.bar2_stage == 2 && bar_t >= 0 && bar_count < 2) {
                want = bar_t;
            } else if (g_.bar2_stage == 4 && bar_t >= 0 && bar_count < 3) {
                want = bar_t;
            } else if (((small_map && g_.sm_tur >= 1 && g_.sm_tur <= 2) || (!small_map && g_.early_tur > 0)) &&
                       tur_m >= 0 && tur_count < (small_map ? g_.sm_tur : g_.early_tur)) {
                want = tur_m;
            } else if (g_.lf_stage == 1 && lf_t >= 0 && lf_count == 0) {
                want = lf_t;
            } else if (g_.hf_before_ref2 == 1 && hf_t >= 0 && hf_count == 0) {
                want = hf_t;
            } else if (ref_t >= 0 && ref_count < 2) {
                want = ref_t;
            } else if (small_map && g_.sm_tur == 3 && tur_m >= 0 && tur_count < 1) {
                want = tur_m;
            } else if (g_.bar2_stage == 3 && bar_t >= 0 && bar_count < 2) {
                want = bar_t;
            } else if (g_.lf_stage == 2 && lf_t >= 0 && lf_count == 0) {
                want = lf_t;
            } else if (hf_t >= 0 && hf_count == 0) {
                want = hf_t;
            } else if (g_.mid_tur > 0 && tur_m >= 0 && tur_count < (g_.early_tur + g_.mid_tur) &&
                       (small_map || tur_count < 1) && armour_count >= 1) {
                want = tur_m;
            } else if (g_.ref3_first == 1 && ref_t >= 0 && ref_count < 3 && armour_count >= g_.ref3_arm) {
                want = ref_t;
            } else if (hf_t >= 0 && hf_count < std::min(2, g_.hf_max) && armour_count >= 1) {
                want = hf_t;
            } else if (g_.ref3_first == 0 && ref_t >= 0 && ref_count < 3 && armour_count >= g_.ref3_arm) {
                want = ref_t;
            } else if (hf_t >= 0 && hf_count < g_.hf_max && ref_count >= 3 && obs.total_credits >= 900) {
                want = hf_t;
            } else if (g_.lf_stage == 3 && lf_t >= 0 && lf_count == 0 && armour_count >= 2) {
                want = lf_t;
            } else if (g_.bar2_stage == 4 && bar_t >= 0 && bar_count < 2 && armour_count >= 2) {
                want = bar_t;
            } else if (silo_t >= 0 && obs.storage > 0 && obs.spice * 100 >= obs.storage * 85 && silo_count < 3) {
                want = silo_t;
            } else if (obs.tick >= 20000 && armour_count >= 6 && obs.total_credits >= 800) {
                if (out_t >= 0 && out_count == 0) want = out_t;
                else if (ht_t >= 0 && ht_count == 0) want = ht_t;
                else if (ix_t >= 0 && ix_count == 0) want = ix_t;
                else if (pal_t >= 0 && pal_count == 0) want = pal_t;
            }
            // Verify `want` has a legal build spot BEFORE starting it (prevents narrow-rock deadlocks on 2PLAY1!)
            if (want >= 0 && obs.find_build_spot) {
                int tx = -1, ty = -1;
                if (!obs.find_build_spot(want, BuildPrefer::Base, tx, ty)) {
                    if (lf_t >= 0 && lf_count == 0 && want != lf_t && obs.find_build_spot(lf_t, BuildPrefer::Base, tx, ty)) want = lf_t;
                    else if (wind_t >= 0 && want != wind_t && obs.find_build_spot(wind_t, BuildPrefer::Base, tx, ty)) want = wind_t;
                    else want = -1;
                }
            }
            // ZERO-BROWNOUT GUARD: if `want` would drop us into Low Power, build Wind Trap FIRST!
            if (want >= 0 && want != wind_t && wind_t >= 0) {
                for (const auto& ab : obs.avail_bldgs) {
                    if (ab.type == want && ab.power_delta > 0 && obs.power_margin() < ab.power_delta + 15) {
                        want = wind_t;
                        break;
                    }
                }
            }
            if (want >= 0) {
                const bool lay_conc = (want == wind_t && !obs.low_power && !concrete_laid_for_next_ && conc1_t >= 0) &&
                                      ((g_.use_conc == 2) || (g_.use_conc == 1 && wind_count == 0));
                if (lay_conc) {
                    pending_after_concrete_ = want;
                    out.start_building(conc1_t);
                } else {
                    out.start_building(want);
                }
                spend();
            }
        }

        // Unit helpers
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

        // PRIORITY 1b: Heavy Factory Production
        if (hf_count > 0 && !hf_busy && can_act()) {
            const int desired_harv = std::max(2, ref_count + 1);
            if (harv_t >= 0 && harvesters < desired_harv && !is_unit_queued(harv_t) &&
                (harvesters < ref_count || (armour_count >= 3 && obs.total_credits >= 300))) {
                out.train_unit(harv_t, 1);
                spend();
                hf_busy = true;
            } else if (obs.total_credits >= 80) {
                int veh = tank_t;
                const bool vs_inf = (enemy_inf_seen_ > enemy_armour_seen_ * 2 + 12);
                const int smod = vs_inf ? std::max(2, g_.siege_mod - 1) : g_.siege_mod;
                if (armour_count >= (smod - 1) && (armour_count % smod == smod - 1) && siege_t >= 0) {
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

        const int ref_t_id = find_bldg([](const BotAvailBldg& b) { return b.behavior == 4; });
        const bool building_ref2 = (ref_count < 2 && ref_t_id >= 0 && obs.bldg_queue_type == ref_t_id && !obs.bldg_queue_ready);
        const bool hold_for_ref2 = building_ref2 && (inf_count + armour_count * 2 >= g_.ref2_hold) && obs.total_credits < 450;

        // PRIORITY 1c: Clean Barracks Production
        const bool bar_busy = is_unit_queued(inf_t) || is_unit_queued(trooper_t) ||
                              is_unit_queued(sard_t) || is_unit_queued(eng_t);
        if (bar_count > 0 && !bar_busy && obs.total_credits >= 60 && !hold_for_ref2 && can_act()) {
            const int bonus_inf = (obs.total_credits >= 800) ? 16 : 0;
            const int inf_cap = ((hf_count > 0) ? g_.mid_inf : g_.early_inf) + bonus_inf;
            const int total_combat = inf_count + armour_count;
            int want_u = -1;
            if (g_.use_eng == 1 && eng_t >= 0 && engineers < 2 && total_combat >= 8 && !obs.enemy_bldgs.empty() &&
                obs.total_credits >= 250) {
                want_u = eng_t;
            } else if (sard_t >= 0 && inf_count < inf_cap && obs.total_credits >= 200) {
                want_u = sard_t;
            } else if (trooper_t >= 0 && inf_count < inf_cap) {
                want_u = trooper_t;
            } else if (inf_t >= 0 && (trooper_t < 0 ? inf_count < inf_cap : inf_count < 6)) {
                want_u = inf_t;
            }
            if (want_u >= 0) {
                out.train_unit(want_u, 1);
                spend();
            }
        }

        // Target selection helpers
        auto pick_best_enemy_bldg = [&](int rx, int ry) -> const BotBldgInfo* {
            const BotBldgInfo* best = nullptr;
            int best_s = 1 << 20;
            for (const auto& eb : obs.enemy_bldgs) {
                int p = 30;
                if (eb.behavior == 2) p = 0;
                else if (eb.behavior == 8) p = 3;
                else if (eb.behavior == 4) p = 5;
                else if (eb.behavior == 16) p = 6;
                else if (eb.behavior == 11) p = 9;
                else if (eb.behavior == 7) p = 11;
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

        // PRIORITY 2a: Furthest-Unexplored Early Scout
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

        // PRIORITY 2b: LANCHESTER UNIFIED WHOLE-ARMY FIST (1 single action commands the ENTIRE army!)
        //   Never split into 4 weak squads! One cohesive 30+ unit fist wins fights 2:1 for 1 EPM action!
        int enemies_in_base = 0;
        for (const auto& eu : obs.enemy_units) {
            if (eu.side != 7 && eu.behavior != 1 && eu.behavior != 2 &&
                manhattan(obs.base_x, obs.base_y, eu.x, eu.y) <= home_r) {
                ++enemies_in_base;
            }
        }
        const BotUnitInfo* home_threat = pick_combat_target(obs.base_x, obs.base_y, home_r + 2, false);
        if (!home_threat) {
            for (const auto& b : obs.own_bldgs) {
                if (b.under_attack) {
                    if (const auto* atk = pick_combat_target(b.x, b.y, 16, false)) { home_threat = atk; break; }
                }
            }
        }
        if (!home_threat) {
            for (const auto* h : own_harvesters) {
                if (const auto* raider = pick_combat_target(h->x, h->y, g_.harv_def_r, false)) {
                    home_threat = raider;
                    break;
                }
            }
        }
        // Also detect if an enemy is engaging our rallying army just outside home_r!
        if (!home_threat && !all_combat.empty()) {
            for (const auto& eu : obs.enemy_units) {
                if (eu.side == 7 || eu.behavior == 1 || eu.behavior == 2) continue;
                if (manhattan(obs.base_x, obs.base_y, eu.x, eu.y) <= home_r + 12) {
                    for (const auto* u : all_combat) {
                        if (manhattan(u->x, u->y, eu.x, eu.y) <= 10) {
                            home_threat = &eu;
                            break;
                        }
                    }
                    if (home_threat) break;
                }
            }
        }

        // Collect all unclaimed combat units into the Lanchester Unified Fist
        std::vector<int> fist_all;
        std::vector<int> fist_idle;
        int sum_x = 0, sum_y = 0, front_cnt = 0;
        for (const auto* u : all_combat) {
            if (is_claimed(u->id)) continue;
            fist_all.push_back(u->id);
            if (u->is_idle()) fist_idle.push_back(u->id);
            if (manhattan(obs.base_x, obs.base_y, u->x, u->y) > home_r) {
                sum_x += u->x; sum_y += u->y; ++front_cnt;
            }
        }
        const int army_cx = (front_cnt >= 3) ? (sum_x / front_cnt) : obs.base_x;
        const int army_cy = (front_cnt >= 3) ? (sum_y / front_cnt) : obs.base_y;

        const bool cleanup_phase = (obs.tick >= 16000 && obs.enemy_bldgs.empty());
        const bool late_push = (obs.tick >= 36000 && !home_threat && !fist_all.empty());
        const int eff_safe_tick = small_map ? g_.sm_safe_t : g_.safe_tick;
        const int eff_wave_all = small_map ? g_.sm_wave : g_.wave_all;
        const bool safe_econ = (ref_count >= 2 || static_cast<int>(obs.tick) >= eff_safe_tick);
        const int total_fist = static_cast<int>(fist_all.size());
        const bool attack_ready =
            cleanup_phase ||
            late_push ||
            (front_cnt >= 5) ||
            (armour_count >= g_.wave_arm && total_fist >= g_.wave_arm + 4) ||
            (safe_econ && total_fist >= eff_wave_all);

        // Single Unified Army Decision (max 1 action for the ENTIRE army!)
        if (!fist_all.empty() && can_act()) {
            // Case 1: Base / Harvester under attack -> ALL home/nearby units crush invader in 1 action!
            if (home_threat && (enemies_in_base >= 2 || front_cnt < 5)) {
                const bool need_def = (home_threat->id != last_home_target_id_) ||
                                      (obs.tick >= last_home_order_tick_ + 50) ||
                                      !idle_home_all.empty();
                if (need_def) {
                    std::vector<int> def_squad;
                    for (const auto* u : all_combat) {
                        if (is_claimed(u->id)) continue;
                        if (manhattan(u->x, u->y, obs.base_x, obs.base_y) <= home_r + 12 ||
                            manhattan(u->x, u->y, home_threat->x, home_threat->y) <= 22) {
                            def_squad.push_back(u->id);
                        }
                    }
                    if (!def_squad.empty()) {
                        out.attack_unit(def_squad, home_threat->id);
                        spend();
                        last_home_target_id_ = home_threat->id;
                        last_home_order_tick_ = obs.tick;
                    }
                }
            }
            // Case 2: Unified Deathball Assault -> kill enemy units near our fist FIRST, then demolish buildings!
            else if (attack_ready) {
                const BotUnitInfo* near_eu = nullptr;
                int best_sc = -100000;
                for (const auto& eu : obs.enemy_units) {
                    if (eu.side == 7 || eu.behavior == 2) continue;
                    const int d = manhattan(army_cx, army_cy, eu.x, eu.y);
                    if (d > g_.focus_r + 5) continue;
                    const int hp_pct = (eu.max_hp > 0) ? (eu.hp * 100 / eu.max_hp) : 100;
                    int prio = 35;
                    if (eu.behavior == 3) prio = 140;
                    else if (eu.behavior == 1 && d <= 10) prio = g_.harv_prio;
                    else if (eu.behavior == 1) prio = 5;
                    else if (!eu.is_infantry) prio = g_.arm_prio;
                    const int sc = prio + (100 - hp_pct) - d * g_.dist_w;
                    if (sc > best_sc) { best_sc = sc; near_eu = &eu; }
                }

                if (near_eu) {
                    const bool cd_ok = (g_.combat_cd == 0 || obs.tick >= last_focus_order_tick_ + static_cast<uint32_t>(g_.combat_cd));
                    const bool need_atk = cd_ok && ((near_eu->id != last_focus_target_id_) ||
                                                    (obs.tick >= last_focus_order_tick_ + 50) ||
                                                    (fist_idle.size() >= 3));
                    if (need_atk) {
                        out.attack_unit(fist_all, near_eu->id);
                        spend();
                        last_focus_target_id_ = near_eu->id;
                        last_focus_order_tick_ = obs.tick;
                    }
                } else if (const auto* eb = pick_best_enemy_bldg(army_cx, army_cy)) {
                    const bool need_bldg = (eb->id != last_focus_target_id_) ||
                                           (obs.tick >= last_focus_order_tick_ + 100) ||
                                           (fist_idle.size() >= 3);
                    if (need_bldg) {
                        out.attack_building(fist_all, eb->id);
                        spend();
                        last_focus_target_id_ = eb->id;
                        last_focus_order_tick_ = obs.tick;
                    }
                } else if (const auto* eu = pick_combat_target(army_cx, army_cy, 1000, true)) {
                    if (eu->id != last_focus_target_id_ || obs.tick >= last_focus_order_tick_ + 75 || fist_idle.size() >= 3) {
                        out.attack_unit(fist_all, eu->id);
                        spend();
                        last_focus_target_id_ = eu->id;
                        last_focus_order_tick_ = obs.tick;
                    }
                } else if (!remembered_enemy_bases_.empty() && (fist_idle.size() >= 3 || obs.tick >= last_focus_order_tick_ + 200)) {
                    const auto& grp = (obs.tick >= last_focus_order_tick_ + 200) ? fist_all : fist_idle;
                    out.move(grp, remembered_enemy_bases_.front().x, remembered_enemy_bases_.front().y);
                    spend();
                    if (obs.tick >= last_focus_order_tick_ + 200) last_focus_order_tick_ = obs.tick;
                } else if (!sectors_.empty()) {
                    const bool deep_cleanup = (obs.tick >= 24000 && obs.enemy_bldgs.empty() && !any_real_enemy_unit);
                    const bool all_idle = (!fist_idle.empty() && fist_idle.size() == fist_all.size());
                    const bool do_sweep = deep_cleanup
                        ? (last_sweep_tick_ == 0 || all_idle || obs.tick >= last_sweep_tick_ + 1100)
                        : (!fist_idle.empty() || obs.tick >= last_sweep_tick_ + 450);
                    if (do_sweep) {
                        remembered_enemy_bases_.clear();
                        last_sweep_tick_ = obs.tick;
                        if (deep_cleanup && fist_all.size() >= 3 && budget >= 3) {
                            const size_t t1 = fist_all.size() / 3;
                            const size_t t2 = (fist_all.size() * 2) / 3;
                            std::vector<int> g1(fist_all.begin(), fist_all.begin() + t1);
                            std::vector<int> g2(fist_all.begin() + t1, fist_all.begin() + t2);
                            std::vector<int> g3(fist_all.begin() + t2, fist_all.end());
                            const BotCoord& p1 = sectors_[sector_cursor_ % sectors_.size()];
                            const BotCoord& p2 = sectors_[(sector_cursor_ + 1) % sectors_.size()];
                            const BotCoord& p3 = sectors_[(sector_cursor_ + 2) % sectors_.size()];
                            sector_cursor_ += 3;
                            out.move(g1, p1.x, p1.y); spend();
                            out.move(g2, p2.x, p2.y); spend();
                            out.move(g3, p3.x, p3.y); spend();
                        } else if (obs.tick >= 20000 && fist_all.size() >= 6 && budget >= 2) {
                            const size_t half = fist_all.size() / 2;
                            std::vector<int> g1(fist_all.begin(), fist_all.begin() + half);
                            std::vector<int> g2(fist_all.begin() + half, fist_all.end());
                            const BotCoord& p1 = sectors_[sector_cursor_ % sectors_.size()];
                            const BotCoord& p2 = sectors_[(sector_cursor_ + 1) % sectors_.size()];
                            sector_cursor_ += 2;
                            out.move(g1, p1.x, p1.y); spend();
                            out.move(g2, p2.x, p2.y); spend();
                        } else {
                            const BotCoord& pt = sectors_[sector_cursor_ % sectors_.size()];
                            ++sector_cursor_;
                            out.move(fist_all, pt.x, pt.y);
                            spend();
                        }
                    }
                }
            }
            // Case 3: Staging / Rallying before critical mass -> group idle units safely INSIDE home_r!
            else if (idle_home_all.size() >= 5 && obs.tick >= last_focus_order_tick_ + 100) {
                const int rx = std::clamp(obs.base_x + (obs.map_w / 2 - obs.base_x) / 5, 4, obs.map_w - 5);
                const int ry = std::clamp(obs.base_y + (obs.map_h / 2 - obs.base_y) / 5, 4, obs.map_h - 5);
                out.move(idle_home_all, rx, ry);
                spend();
                last_focus_order_tick_ = obs.tick;
            }
        }

        // PRIORITY 3: Secondary Production (LF) & Upgrades (run AFTER Unified Fist so battles NEVER starve EPM!)
        if (lf_count > 0 && !hold_for_ref2 && (hf_count == 0 || (hf_busy && obs.total_credits >= 500)) &&
            obs.total_credits >= 150 && can_act()) {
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
        if (obs.upgrading_group < 0 && cy_count > 0 && can_act()) {
            bool started_upg = false;
            const bool allow_bar_upg =
                (g_.bar_upg == 0 && bar_count >= 1) ||
                (g_.bar_upg == 1 && ref_count >= 1) ||
                (g_.bar_upg == 2 && ref_count >= 2) ||
                (g_.bar_upg == 3 && hf_count >= 1) ||
                (g_.bar_upg == 4 && armour_count >= 3);
            if (allow_bar_upg && bar_count >= 1 && obs.total_credits >= 200) {
                for (const auto& ug : obs.upgradeable_bldgs) {
                    if (name_has(ug.name, "BARRACKS") && ug.level < 1) {
                        out.upgrade_building(ug.type);
                        spend();
                        started_upg = true;
                        break;
                    }
                }
            }
            if (!started_upg && hf_count >= 1 && armour_count >= g_.hf_upg_arm && obs.total_credits >= 350 && can_act()) {
                for (const auto& ug : obs.upgradeable_bldgs) {
                    if (name_has(ug.name, "HEAVY") && ug.level < 1) {
                        out.upgrade_building(ug.type);
                        spend();
                        started_upg = true;
                        break;
                    }
                }
            }
            if (!started_upg && lf_count >= 1 && hf_count >= 1 && obs.total_credits >= 300 && can_act()) {
                for (const auto& ug : obs.upgradeable_bldgs) {
                    if (name_has(ug.name, "LIGHT") && ug.level < 1) {
                        out.upgrade_building(ug.type);
                        spend();
                        break;
                    }
                }
            }
        }

        // PRIORITY 4: Superweapons, Engineer Capture, Carryalls, 1 Core Repair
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
                const bool is_wind = name_has(b.name, "WIND");
                if (((b.behavior == 2 || b.behavior == 4 || b.behavior == 8 || b.behavior == 16) &&
                     (b.under_attack || b.hp * 100 < b.max_hp * 55)) ||
                    (is_wind && b.hp * 100 < b.max_hp * 85)) {
                    out.repair_building(b.id);
                    spend();
                    break;
                }
            }
        }
    }

private:
    struct Genome {
        int use_conc = 0;        // 0=fast no-conc, 1=concrete on Wind1
        int bar2_stage = 1;      // 1=right after Bar1
        int early_tur = 0;
        int mid_tur = 0;
        int lf_stage = 3;        // 3=late LF (straight to Ref2 + HF1 + Siege Tanks!)
        int hf_before_ref2 = 0;
        int early_inf = 37;
        int mid_inf = 15;
        int bar_upg = 3;         // 3=after HF1
        int hf_upg_arm = 4;
        int siege_mod = 2;       // 1:1 Siege Tank splash ratio!
        int pwr_early = 40;
        int pwr_mid = 133;
        int wave_arm = 6;
        int wave_all = 14;
        int safe_tick = 5000;
        int focus_r = 15;
        int home_pct = 25;
        int harv_def_r = 20;
        int garrison = 3;
        int use_raiders = 1;
        int ref3_arm = 1;
        int ref2_hold = 40;
        int sm_tur = 1;          // 0=off, 1=1 tur before Ref2, 2=1 tur after Ref2, 3=2 tur after Ref2
        int sm_wave = 14;        // Small-map wave threshold
        int sm_safe_t = 5617;    // Small-map safe launch tick
        int harv_prio = 85;      // Enemy harvester snipe priority inside Unified Fist
        int ref3_first = 0;      // 1=build Ref3 before HF2
        int hf_max = 3;          // Max Heavy Factories (1..3)
        int dist_w = 4;          // Target distance penalty weight
        int arm_prio = 43;       // Enemy vehicle target priority
        int combat_cd = 0;       // Minimum ticks between focus-fire orders (EPM conservation!)
        int use_eng = 1;         // 0=skip Engineers (save 500cr + EPM), 1=train Engineers
    } g_;

    uint8_t side_ = 0;
    uint8_t house_ = 0;
    int map_w_ = 64;
    int map_h_ = 64;
    std::vector<BotCoord> remembered_enemy_bases_;
    std::vector<BotCoord> sectors_;
    std::vector<BotCoord> cleanup_pts_;
    bool sectors_sorted_ = false;
    size_t sector_cursor_ = 0;
    int pending_after_concrete_ = -1;
    bool concrete_laid_for_next_ = false;
    int ready_stuck_turns_ = 0;
    int blocked_bldg_type_ = -1;
    uint32_t blocked_until_tick_ = 0;
    uint32_t last_scout_tick_ = 0;
    int last_home_target_id_ = -1;
    uint32_t last_home_order_tick_ = 0;
    int last_eng_target_id_ = -1;
    uint32_t last_eng_order_tick_ = 0;
    int last_focus_target_id_ = -1;
    uint32_t last_focus_order_tick_ = 0;
    uint32_t last_sweep_tick_ = 0;
    uint32_t last_bar_preq_tick_ = 0;
    uint32_t last_hf_preq_tick_ = 0;
    int enemy_inf_seen_ = 0;
    int enemy_armour_seen_ = 0;
};

D2K_REGISTER_LEAGUE_BOT("s2_v3_gemini", GeminiS2V3Bot);

}  // namespace
}  // namespace ai_league
}  // namespace d2k
