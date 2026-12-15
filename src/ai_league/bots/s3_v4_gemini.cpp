#include "ai_league/bot_api.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <sstream>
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

bool is_special_beh(uint8_t beh) {
    return beh == 9 || beh == 10 || beh == 12 || beh == 4;
}

bool is_passive_structure(uint8_t beh) {
    return beh == 14 || beh == 15;  // Wall or Concrete slab
}

// True if friendly unit (fx, fy) lies inside the linear shockwave corridor from Sonic Tank (sx, sy) to target (tx, ty)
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

// Season 3 Gemini 4.0 (s3_v4_gemini) — Archetype C: Armored Blitz, CHOAM Starport, Repair Pad & Escorted Engineers
//   1. Fast Zero-Stall Twin-Refinery Heavy Opening:
//      Wind1 -> Ref1 -> Bar1 (hold 10 inf) -> Ref2 -> Wind2 -> HF1 (~t=5,400!) -> Bar L1 (Rocket Troopers) -> Bar2
//      Zero unconditional early turrets (reactive Front Gun/Rocket Turrets only under real base pressure).
//   2. 5-Minute (7,500-tick) Reversible Strategic Split:
//      - If never saw strong single-side army (< 8 combat units): switch to Ref3 + LF1 + 12-unit Combined-Arms Blitz
//        (>= 2 Tanks + Rocket Troopers + continuous 3-unit Quad/Tank platoons) -> crushes 1v1 & 1v3 classic!
//      - If facing strong AI: hold tight on base perimeter rock (zero Sandworm bleed, full concave home defense),
//        build 3 Ref + 2-3 HF Armored Fist (26-30 in 1v1, 46-48 in 1v2/FFA), or launch immediate Post-Wipe Counter-Punch!
//   3. Veteran Trio on Surplus Cash: CHOAM Starport Bargain Frigate Drops + Out-of-Combat Repair Pad Recycling +
//      Escorted Combat Engineers capturing enemy CY/HF/Refinery/Starport behind vanguard!
class GeminiS3V4Bot final : public LeagueBot {
public:
    std::string name() const override { return "s3_v4_gemini"; }

    std::string default_params() const override {
        std::ostringstream oss;
        oss << "bar_before_ref1=" << g_.bar_before_ref1
            << ",bar_cap=" << g_.bar_cap
            << ",sm_tur=" << g_.sm_tur
            << ",tur_multi=" << g_.tur_multi
            << ",early_inf=" << g_.early_inf
            << ",mid_inf=" << g_.mid_inf
            << ",hold_inf=" << g_.hold_inf
            << ",siege_mod=" << g_.siege_mod
            << ",wave_1v1=" << g_.wave_1v1
            << ",arm_1v1=" << g_.arm_1v1
            << ",wave_multi=" << g_.wave_multi
            << ",arm_multi=" << g_.arm_multi
            << ",blitz_units=" << g_.blitz_units
            << ",platoon_sz=" << g_.platoon_sz
            << ",guard_1v1=" << g_.guard_1v1
            << ",guard_multi=" << g_.guard_multi
            << ",ref3_arm=" << g_.ref3_arm
            << ",hf2_arm=" << g_.hf2_arm
            << ",dist_w=" << g_.dist_w
            << ",harv_prio=" << g_.harv_prio
            << ",tech_cash=" << g_.tech_cash
            << ",use_starport=" << g_.use_starport
            << ",use_repair=" << g_.use_repair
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
                if (k == "bar_before_ref1") g_.bar_before_ref1 = std::clamp(v, 0, 1);
                else if (k == "bar_cap") g_.bar_cap = std::clamp(v, 1, 3);
                else if (k == "sm_tur") g_.sm_tur = std::clamp(v, 0, 2);
                else if (k == "tur_multi") g_.tur_multi = std::clamp(v, 0, 3);
                else if (k == "early_inf") g_.early_inf = std::clamp(v, 10, 40);
                else if (k == "mid_inf") g_.mid_inf = std::clamp(v, 10, 34);
                else if (k == "hold_inf") g_.hold_inf = std::clamp(v, 6, 20);
                else if (k == "siege_mod") g_.siege_mod = std::clamp(v, 2, 5);
                else if (k == "wave_1v1") g_.wave_1v1 = std::clamp(v, 14, 42);
                else if (k == "arm_1v1") g_.arm_1v1 = std::clamp(v, 4, 18);
                else if (k == "wave_multi") g_.wave_multi = std::clamp(v, 28, 56);
                else if (k == "arm_multi") g_.arm_multi = std::clamp(v, 10, 24);
                else if (k == "blitz_units") g_.blitz_units = std::clamp(v, 10, 20);
                else if (k == "platoon_sz") g_.platoon_sz = std::clamp(v, 2, 10);
                else if (k == "guard_1v1") g_.guard_1v1 = std::clamp(v, 1, 6);
                else if (k == "guard_multi") g_.guard_multi = std::clamp(v, 3, 10);
                else if (k == "ref3_arm") g_.ref3_arm = std::clamp(v, 2, 8);
                else if (k == "hf2_arm") g_.hf2_arm = std::clamp(v, 3, 10);
                else if (k == "dist_w") g_.dist_w = std::clamp(v, 6, 16);
                else if (k == "harv_prio") g_.harv_prio = std::clamp(v, 45, 95);
                else if (k == "tech_cash") g_.tech_cash = std::clamp(v, 450, 1400);
                else if (k == "use_starport") g_.use_starport = std::clamp(v, 0, 1);
                else if (k == "use_repair") g_.use_repair = std::clamp(v, 0, 1);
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
        enemy_bases_.clear();
        seen_enemy_sides_.clear();
        max_side_combat_seen_.clear();
        early_side_combat_seen_.clear();
        assault_set_.clear();
        unit_stall_.clear();

        // Full 8x8 corner-inclusive boustrophedon (snake) sweep grid ([2 .. map_w-3]) -> zero ping-pong & zero draws!
        sectors_.clear();
        const int grid = 8;
        for (int ry = 0; ry < grid; ++ry) {
            for (int col = 0; col < grid; ++col) {
                const int rx = (ry % 2 == 0) ? col : (grid - 1 - col);
                const int cx = std::clamp(2 + rx * (map_w - 5) / (grid - 1), 2, map_w - 3);
                const int cy = std::clamp(2 + ry * (map_h - 5) / (grid - 1), 2, map_h - 3);
                sectors_.push_back(BotCoord{cx, cy});
            }
        }
        sectors_sorted_ = false;
        sector_cursor_ = 0;
        for (int w = 0; w < 3; ++w) {
            sweep_wing_target_[w] = BotCoord{-1, -1};
            sweep_wing_tick_[w] = 0;
        }

        ready_stuck_turns_ = 0;
        blocked_bldg_type_ = -1;
        blocked_until_tick_ = 0;

        focus_enemy_side_ = -1;
        focus_had_base_ = false;
        focus_last_coord_ = BotCoord{0, 0};
        focus_last_tick_ = 0;
        focus_sweep_idx_ = 0;
        saw_heavy_enemy_ = false;
        fast_exp_latched_ = false;
        ever_saw_enemy_bldg_ = false;
        last_enemy_army_tick_ = 0;
        corner_probe_idx_ = 0;
        peak_recent_invaders_ = 0;
        peak_invader_tick_ = 0;
        under_pressure_until_ = 0;
        last_harv_dispatch_tick_ = 0;
        need_conc_bridge_ = false;

        ally_focus_coord_ = BotCoord{0, 0};
        ally_focus_until_ = 0;

        scouts_sent_ = 0;
        last_scout_tick_ = 0;
        last_eng_id_ = -1;
        last_eng_tick_ = 0;
        last_cap_tick_ = 0;
        last_def_target_id_ = -1;
        last_def_tick_ = 0;
        last_fist_target_id_ = -1;
        last_fist_tick_ = 0;
        last_sonic_target_id_ = -1;
        last_sonic_tick_ = 0;
        last_rally_tick_ = 0;
        last_sweep_tick_ = 0;
        last_unjam_tick_ = 0;
        last_repair_tick_ = 0;
        last_help_sig_tick_ = 0;
        last_atk_sig_tick_ = 0;
    }

    void decide(const BotObs& obs, BotActionList& out) override {
        int budget = obs.action_budget_remaining;
        if (budget <= 0) return;

        auto can_act = [&]() -> bool { return budget > 0; };
        auto spend = [&]() { if (budget > 0) --budget; };
        auto spend_n = [&](int n) { budget = std::max(0, budget - n); };

        const int min_dim = std::min(obs.map_w, obs.map_h);
        const bool small_map = (min_dim <= 64);
        const bool ffa_big_map = (min_dim >= 110 && obs.teammates.empty());
        const bool team_game = !obs.teammates.empty();
        const int home_r = std::clamp(min_dim / 4, 15, 25);

        if (!sectors_sorted_ && obs.base_x > 0 && obs.base_y > 0) {
            // Reverse snake order if our base is closer to sectors_.front() than sectors_.back(), so we start at opposite end!
            if (!sectors_.empty() &&
                manhattan(obs.base_x, obs.base_y, sectors_.front().x, sectors_.front().y) <
                manhattan(obs.base_x, obs.base_y, sectors_.back().x, sectors_.back().y)) {
                std::reverse(sectors_.begin(), sectors_.end());
            }
            sectors_sorted_ = true;
        }

        // 0. Enemy Intelligence & 5-Minute Single-Side Heavy-Enemy Detector
        int visible_enemy_inf = 0, visible_enemy_arm = 0;
        std::map<uint8_t, int> cur_side_combat;
        for (const auto& eu : obs.enemy_units) {
            if (eu.side == 7) continue;
            seen_enemy_sides_.insert(eu.side);
            if (eu.behavior == 2 || eu.behavior == 1) continue;
            ++cur_side_combat[eu.side];
            if (eu.is_infantry) ++visible_enemy_inf;
            else ++visible_enemy_arm;
        }
        int total_vis_combat = 0;
        for (const auto& kv : cur_side_combat) {
            total_vis_combat += kv.second;
            max_side_combat_seen_[kv.first] = std::max(max_side_combat_seen_[kv.first], kv.second);
            if (obs.tick <= 7500) {
                early_side_combat_seen_[kv.first] = std::max(early_side_combat_seen_[kv.first], kv.second);
                if (kv.second >= 8) saw_heavy_enemy_ = true;
            }
            // Before 5-min latch, single-side >= 8 flags strong AI; once fast_exp_latched_ at 5 min, NEVER unlatch on classic!
            if (!fast_exp_latched_ && kv.second >= 10) saw_heavy_enemy_ = true;
        }
        if (total_vis_combat >= 3) last_enemy_army_tick_ = obs.tick;
        if (!ffa_big_map && obs.tick >= 7500 && !saw_heavy_enemy_) {
            fast_exp_latched_ = true;
        }

        int real_enemy_bldg_count = 0;
        for (const auto& eb : obs.enemy_bldgs) {
            if (eb.side != 7) seen_enemy_sides_.insert(eb.side);
            if (is_passive_structure(eb.behavior)) continue;
            ++real_enemy_bldg_count;
            ever_saw_enemy_bldg_ = true;
            bool found = false;
            for (auto& pt : enemy_bases_) {
                if (manhattan(pt.coord.x, pt.coord.y, eb.x, eb.y) <= 10) {
                    pt.side = eb.side;
                    pt.last_seen_tick = obs.tick;
                    found = true;
                    break;
                }
            }
            if (!found) enemy_bases_.push_back(EnemyBaseMem{BotCoord{eb.x, eb.y}, eb.side, obs.tick, 0});
        }
        enemy_bases_.erase(
            std::remove_if(enemy_bases_.begin(), enemy_bases_.end(), [&](const EnemyBaseMem& m) {
                bool near_own = false;
                for (const auto& u : obs.own_units) {
                    if (u.is_combat() &&
                        std::max(std::abs(u.x - m.coord.x), std::abs(u.y - m.coord.y)) <= 8) {
                        near_own = true;
                        break;
                    }
                }
                const bool timed_out = (m.probe_since_tick > 0 && obs.tick > m.probe_since_tick + 850);
                if (!near_own && !timed_out) return false;
                for (const auto& eb : obs.enemy_bldgs) {
                    if (is_passive_structure(eb.behavior)) continue;
                    if (manhattan(eb.x, eb.y, m.coord.x, m.coord.y) <= 11) return false;
                }
                return true;
            }),
            enemy_bases_.end());

        if (real_enemy_bldg_count > 0) last_enemy_army_tick_ = obs.tick;

        const bool multi_enemy = (seen_enemy_sides_.size() >= 2) || ffa_big_map;

        // 1. Inventory own buildings
        int cy_count = 0, wind_count = 0, ref_count = 0, bar_count = 0;
        int lf_count = 0, hf_count = 0, out_count = 0, ht_count = 0, sp_count = 0, pad_count = 0;
        int ix_count = 0, pal_count = 0, med_tur_count = 0, lrg_tur_count = 0, silo_count = 0;
        int primary_pad_id = -1;
        for (const auto& b : obs.own_bldgs) {
            if (b.behavior == 2) ++cy_count;
            else if (b.behavior == 4) ++ref_count;
            else if (b.behavior == 11) ++bar_count;
            else if (b.behavior == 7) ++lf_count;
            else if (b.behavior == 8) ++hf_count;
            else if (b.behavior == 1) ++out_count;
            else if (b.behavior == 9 || b.behavior == 10) ++ht_count;
            else if (b.behavior == 13) ++sp_count;
            else if (b.behavior == 6) { ++pad_count; if (primary_pad_id < 0) primary_pad_id = b.id; }
            else if (b.behavior == 16) {
                if (name_has(b.name, "LARGE")) ++lrg_tur_count;
                else ++med_tur_count;
            } else if (b.behavior == 5) ++silo_count;
            else if (b.behavior == 17 || b.behavior == 18 || b.behavior == 19) ++pal_count;
            else if (name_has(b.name, "WIND")) ++wind_count;
            else if (name_has(b.name, "RESEARCH")) ++ix_count;
        }
        const int tur_count = med_tur_count + lrg_tur_count;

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

        // 2. Inventory own units & Out-of-Combat Repair Pad candidates
        int harvesters = 0, carryalls = 0, engineers = 0;
        int inf_count = 0, armour_count = 0, light_veh_count = 0, heavy_tank_count = 0;
        std::vector<const BotUnitInfo*> own_harvesters;
        std::vector<int> idle_harv_ids;
        std::vector<const BotUnitInfo*> all_combat;
        std::vector<const BotUnitInfo*> sab_units;
        std::vector<const BotUnitInfo*> eng_units;
        std::vector<int> wounded_vehicles;
        std::vector<int> scout_cands;

        std::set<int> alive_own_ids;
        for (const auto& u : obs.own_units) alive_own_ids.insert(u.id);
        for (auto it = assault_set_.begin(); it != assault_set_.end(); ) {
            if (alive_own_ids.count(*it) == 0) it = assault_set_.erase(it);
            else ++it;
        }

        for (const auto& u : obs.own_units) {
            if (u.behavior == 1) {
                ++harvesters;
                own_harvesters.push_back(&u);
                if (u.is_idle()) idle_harv_ids.push_back(u.id);
                if (g_.use_repair == 1 && pad_count > 0 && u.state != 0x18 && u.max_hp > 0 && u.hp * 100 < u.max_hp * 36) {
                    bool in_firefight = false;
                    for (const auto& eu : obs.enemy_units) {
                        if (eu.side != 7 && eu.behavior != 1 && eu.behavior != 2 && manhattan(u.x, u.y, eu.x, eu.y) <= 8) {
                            in_firefight = true;
                            break;
                        }
                    }
                    if (!in_firefight) wounded_vehicles.push_back(u.id);
                }
                continue;
            }
            if (u.behavior == 2) { ++carryalls; continue; }
            if (u.behavior == 3) { ++engineers; eng_units.push_back(&u); continue; }
            if (u.behavior == 4) { sab_units.push_back(&u); continue; }
            if (!u.is_combat()) continue;

            if (!u.is_infantry && u.state == 0x18) {
                assault_set_.erase(u.id);
                continue;
            }
            // Out-of-combat-only Repair Pad recycling (< 36% HP, >= 9 tiles clear of armed enemies)
            if (g_.use_repair == 1 && pad_count > 0 && !u.is_infantry && u.cost >= 700 &&
                u.max_hp > 0 && u.hp * 100 < u.max_hp * 36) {
                bool in_firefight = false;
                for (const auto& eu : obs.enemy_units) {
                    if (eu.side != 7 && eu.behavior != 1 && eu.behavior != 2 && eu.behavior != 3 &&
                        manhattan(u.x, u.y, eu.x, eu.y) <= 9) {
                        in_firefight = true;
                        break;
                    }
                }
                if (!in_firefight) {
                    wounded_vehicles.push_back(u.id);
                    assault_set_.erase(u.id);
                    continue;
                }
            }

            all_combat.push_back(&u);
            if (u.is_infantry) {
                ++inf_count;
                if (u.is_idle() && !assault_set_.count(u.id)) scout_cands.push_back(u.id);
            } else {
                ++armour_count;
                const bool is_fast = name_has(u.name, "RAIDER") || name_has(u.name, "TRIKE") || name_has(u.name, "QUAD");
                if (is_fast) {
                    ++light_veh_count;
                    if (u.is_idle() && !assault_set_.count(u.id)) scout_cands.insert(scout_cands.begin(), u.id);
                } else {
                    ++heavy_tank_count;
                }
            }
        }

        // Tight Base-Front Perimeter Staging (5..8 tiles toward map center, >= 4 tiles off CY/Factories):
        //   Protects staging troops from Sandworms on open sand AND ensures 100% of guard + staging troops
        //   fight together as one Lanchester concave when enemy waves attack our base!
        int stage_x = obs.base_x, stage_y = obs.base_y;
        {
            const int dx = obs.map_w / 2 - obs.base_x;
            const int dy = obs.map_h / 2 - obs.base_y;
            const int len = std::max(1, std::abs(dx) + std::abs(dy));
            int best_score = -100000;
            for (int dist : {6, 8, 5, 10}) {
                for (int perp : {0, 3, -3, 5, -5}) {
                    const int cx = std::clamp(obs.base_x + (dx * dist - dy * perp) / len, 4, obs.map_w - 5);
                    const int cy = std::clamp(obs.base_y + (dy * dist + dx * perp) / len, 4, obs.map_h - 5);
                    int min_bd = 999;
                    for (const auto& b : obs.own_bldgs) {
                        min_bd = std::min(min_bd, manhattan(cx, cy, b.x, b.y));
                    }
                    const int sc = std::min(min_bd, 5) * 25 - std::abs(dist - 6) * 5 - std::abs(perp) * 2;
                    if (sc > best_score) { best_score = sc; stage_x = cx; stage_y = cy; }
                }
            }
        }

        // 3. Base Perimeter Defense (Sticky Centroid Target Lock) & Post-Wipe Counter-Punch Assessment
        int def_sum_x = 0, def_sum_y = 0, def_cnt = 0;
        for (const auto* u : all_combat) {
            if (!assault_set_.count(u->id) && manhattan(obs.base_x, obs.base_y, u->x, u->y) <= home_r + 14) {
                def_sum_x += u->x; def_sum_y += u->y; ++def_cnt;
            }
        }
        const int def_cx = (def_cnt > 0) ? (def_sum_x / def_cnt) : stage_x;
        const int def_cy = (def_cnt > 0) ? (def_sum_y / def_cnt) : stage_y;

        int enemies_in_base = 0;
        int enemies_engaged_near_home = 0;
        int enemy_hp_in_base = 0;
        const BotUnitInfo* closest_invader = nullptr;
        int closest_inv_d = 1 << 20;
        for (const auto& eu : obs.enemy_units) {
            if (eu.side == 7 || eu.behavior == 1 || eu.behavior == 2 || eu.behavior == 5) continue;
            int min_bd = manhattan(obs.base_x, obs.base_y, eu.x, eu.y);
            for (const auto& b : obs.own_bldgs) {
                min_bd = std::min(min_bd, manhattan(b.x, b.y, eu.x, eu.y));
            }
            const int d_stage = manhattan(stage_x, stage_y, eu.x, eu.y);
            const int d_def = manhattan(def_cx, def_cy, eu.x, eu.y);
            if (min_bd <= 18 || d_stage <= 15 || manhattan(obs.base_x, obs.base_y, eu.x, eu.y) <= home_r + 10) {
                ++enemies_engaged_near_home;
            }
            const bool near_base = (min_bd <= 17) || (d_stage <= 15) || (manhattan(obs.base_x, obs.base_y, eu.x, eu.y) <= home_r + 4);
            if (near_base) {
                ++enemies_in_base;
                enemy_hp_in_base += eu.hp;
                // Rank by defender centroid + building proximity + sticky lock bonus (-18) so defenders NEVER stop shooting to ping-pong!
                const int sticky_bonus = (eu.id == last_def_target_id_) ? -18 : 0;
                const int score = d_def * 3 + min_bd * 3 + sticky_bonus + (eu.is_infantry ? 2 : 0) +
                                  (eu.behavior == 3 && min_bd > 6 ? 45 : 0);
                if (score < closest_inv_d) { closest_inv_d = score; closest_invader = &eu; }
            }
        }
        if (!fast_exp_latched_ && !multi_enemy && enemies_engaged_near_home >= 8) saw_heavy_enemy_ = true;
        if (!closest_invader) {
            for (const auto* h : own_harvesters) {
                for (const auto& eu : obs.enemy_units) {
                    if (eu.side == 7 || eu.behavior == 1 || eu.behavior == 2) continue;
                    const int dh = manhattan(h->x, h->y, eu.x, eu.y);
                    if (dh <= 16 && dh < closest_inv_d) { closest_inv_d = dh; closest_invader = &eu; }
                }
            }
        }

        int local_def_hp = 0;
        for (const auto* u : all_combat) {
            if (!assault_set_.count(u->id) && manhattan(obs.base_x, obs.base_y, u->x, u->y) <= home_r + 14) {
                local_def_hp += u->hp;
            }
        }
        const int local_def_count = static_cast<int>(all_combat.size() - assault_set_.size());
        if (enemies_in_base >= 3 && enemies_in_base * 2 >= std::max(2, local_def_count)) {
            under_pressure_until_ = obs.tick + 900;
        }
        if (enemies_engaged_near_home > peak_recent_invaders_) {
            peak_recent_invaders_ = enemies_engaged_near_home;
            peak_invader_tick_ = obs.tick;
        } else if (obs.tick > peak_invader_tick_ + 3600) {
            peak_recent_invaders_ = enemies_engaged_near_home;
        }
        const int cp_req_peak = (multi_enemy && !team_game) ? 12 : 8;
        const bool counter_window = (peak_recent_invaders_ >= cp_req_peak && enemies_engaged_near_home <= 2 &&
                                     obs.tick <= peak_invader_tick_ + 3400);

        if (obs.team_signals_enabled && can_act()) {
            if (enemies_in_base >= 4 && enemy_hp_in_base > local_def_hp &&
                (last_help_sig_tick_ == 0 || obs.tick >= last_help_sig_tick_ + 325)) {
                const int sx = closest_invader ? closest_invader->x : obs.base_x;
                const int sy = closest_invader ? closest_invader->y : obs.base_y;
                out.signal(TeamCall::Help, sx, sy);
                spend();
                last_help_sig_tick_ = obs.tick;
            }
        }

        // Helpers
        auto is_unit_queued = [&](int ut) {
            if (ut < 0) return false;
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
        auto find_bldg = [&](auto&& pred) -> int {
            for (const auto& ab : obs.avail_bldgs) {
                if (pred(ab)) return ab.type;
            }
            return -1;
        };

        const int eng_t = find_unit([](const BotAvailUnit& u) { return u.behavior == 3; });
        const int harv_t = find_unit([](const BotAvailUnit& u) { return u.behavior == 1; });
        const int carry_t = find_unit([](const BotAvailUnit& u) { return u.behavior == 2; });
        const int trike_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "TRIKE") && !name_has(u.name, "STEALTH"); });
        const int raider_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "RAIDER") && !name_has(u.name, "STEALTH"); });
        const int stealth_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "STEALTH_RAIDER"); });
        const int quad_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "QUAD"); });
        const int tank_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "COMBAT_TANK"); });
        const int siege_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "SIEGE_TANK"); });
        const int missile_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "MISSILE_TANK"); });
        const int sonic_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "SONIC_TANK"); });
        const int devas_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "DEVASTATOR"); });
        const int devia_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "DEVIATOR"); });
        const int trooper_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "TROOPER"); });
        const int sard_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "SARDAUKAR"); });
        const int gren_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "GRENADIER"); });
        const int inf_t = find_unit([](const BotAvailUnit& u) { return name_has(u.name, "LIGHT_INF"); });
        const int ref_bldg_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 4; });
        const int wind_bldg_t = find_bldg([](const BotAvailBldg& b) { return b.power_delta < 0; });
        const int hf_bldg_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 8; });

        // PRIORITY 0b: Place finished building immediately (clear rock blockers on turn 1; bridge narrow rock on turn 3!)
        if (obs.bldg_queue_type >= 0 && obs.bldg_queue_ready && can_act()) {
            ++ready_stuck_turns_;
            BuildPrefer pref = BuildPrefer::Base;
            for (const auto& ab : obs.avail_bldgs) {
                if (ab.type == obs.bldg_queue_type) {
                    if (ab.behavior == 4) pref = BuildPrefer::Spice;
                    else if (ab.behavior == 16) pref = BuildPrefer::Front;
                    break;
                }
            }
            if (ready_stuck_turns_ >= 2) pref = BuildPrefer::Base;
            int px = -1, py = -1;
            const bool have_spot = obs.find_build_spot && obs.find_build_spot(obs.bldg_queue_type, pref, px, py);
            if (have_spot) {
                out.place_building(obs.bldg_queue_type, px, py);
                spend();
                ready_stuck_turns_ = 0;
            } else if (ready_stuck_turns_ <= 2) {
                std::vector<int> rock_blockers;
                for (const auto* u : all_combat) {
                    if (manhattan(obs.base_x, obs.base_y, u->x, u->y) <= 14) rock_blockers.push_back(u->id);
                }
                if (!rock_blockers.empty() && budget >= 2) {
                    if (ready_stuck_turns_ == 1) out.scatter(rock_blockers);
                    else out.move(rock_blockers, stage_x, stage_y);
                    spend();
                }
                if (can_act()) {
                    out.place_building_auto(obs.bldg_queue_type, BuildPrefer::Base);
                    spend();
                }
            } else {
                blocked_bldg_type_ = obs.bldg_queue_type;
                blocked_until_tick_ = obs.tick + 800;
                need_conc_bridge_ = true;
                out.cancel_building(obs.bldg_queue_type);
                spend();
                ready_stuck_turns_ = 0;
            }
        } else if (!(obs.bldg_queue_type >= 0 && obs.bldg_queue_ready)) {
            ready_stuck_turns_ = 0;
        }

        // PRIORITY 0c: Zero-Deadlock Harvester Emergency Recovery
        if (harvesters == 0 && obs.tick >= 3500 && obs.total_credits < 1100 && can_act()) {
            if (obs.bldg_queue_type >= 0 && obs.bldg_queue_type != ref_bldg_t && obs.bldg_queue_type != wind_bldg_t &&
                !obs.bldg_queue_ready) {
                out.cancel_building(obs.bldg_queue_type);
                spend();
            }
            if (hf_count > 0 && !is_unit_queued(harv_t)) {
                for (const auto& q : obs.unit_queues) {
                    if (!can_act()) break;
                    uint8_t beh = 0;
                    for (const auto& au : obs.avail_units) if (au.type == q.type) { beh = au.behavior; break; }
                    if (q.type != harv_t && !is_special_beh(beh) &&
                        (q.type == tank_t || q.type == siege_t || q.type == missile_t || q.type == sonic_t || q.type == devas_t || q.type == devia_t)) {
                        out.cancel_unit(q.type);
                        spend();
                    }
                }
            }
            if (obs.total_credits < 400 && can_act()) {
                int sell_id = -1;
                for (const auto& b : obs.own_bldgs) {
                    if (b.behavior == 5 || b.behavior == 13 || b.behavior == 6 || b.behavior == 1 ||
                        b.behavior == 9 || b.behavior == 10 || name_has(b.name, "RESEARCH") ||
                        (b.behavior == 11 && bar_count > 1) || (b.behavior == 7 && hf_count > 0) ||
                        (b.behavior == 4 && ref_count > 1)) {
                        sell_id = b.id;
                        break;
                    }
                }
                if (sell_id > 0) { out.sell_building(sell_id); spend(); }
            }
        }

        // Unpause normal queues ONLY when paused / stalled
        if (obs.bldg_queue_type >= 0 && !obs.bldg_queue_ready && obs.bldg_queue_paused &&
            obs.total_credits >= 25 && can_act()) {
            out.start_building(obs.bldg_queue_type);
            spend();
        }
        auto unit_beh_of = [&](int ut) -> uint8_t {
            for (const auto& au : obs.avail_units) if (au.type == ut) return au.behavior;
            return 0;
        };
        bool factory_exit_jammed = false;
        const bool bldg_draining_cash = (obs.bldg_queue_type >= 0 && !obs.bldg_queue_ready && obs.total_credits < 180);
        for (const auto& q : obs.unit_queues) {
            const uint8_t beh = unit_beh_of(q.type);
            if (q.ready) {
                if (!is_special_beh(beh)) factory_exit_jammed = true;
                continue;
            }
            auto& st = unit_stall_[q.type];
            if (st.last_pct != q.progress_pct || bldg_draining_cash) {
                st.last_pct = q.progress_pct;
                st.since_tick = obs.tick;
            } else if (obs.tick >= st.since_tick + 350 && (obs.total_credits >= 150 || is_special_beh(beh)) && can_act()) {
                out.train_unit(q.type, 1);
                spend();
                st.since_tick = obs.tick;
                break;
            }
        }
        if (factory_exit_jammed && obs.tick >= last_unjam_tick_ + 75 && can_act()) {
            std::vector<int> jam_units;
            for (const auto* u : all_combat) {
                for (const auto& b : obs.own_bldgs) {
                    if ((b.behavior == 8 || b.behavior == 11 || b.behavior == 7) &&
                        manhattan(u->x, u->y, b.x, b.y) <= 5) {
                        jam_units.push_back(u->id);
                        break;
                    }
                }
            }
            if (!jam_units.empty()) {
                out.move(jam_units, stage_x, stage_y);
                spend();
                last_unjam_tick_ = obs.tick;
            }
        }

        // Anti-capture emergency sell
        if (can_act()) {
            for (const auto& b : obs.own_bldgs) {
                if (b.behavior != 2 && b.behavior != 4 && b.behavior != 8 && b.behavior != 11 && b.behavior != 7) continue;
                bool sold = false;
                for (const auto& eu : obs.enemy_units) {
                    if (eu.behavior == 3 && manhattan(b.x, b.y, eu.x, eu.y) <= 2) {
                        out.sell_building(b.id);
                        spend();
                        sold = true;
                        break;
                    }
                }
                if (sold) break;
            }
        }

        // 5-Minute Latched Strategic Mode:
        //   Once t=7,500 passes without any single enemy side showing >= 8 combat units, latch Fast Expansion + 12-unit Blitz!
        const bool fast_expansion_mode = (!ffa_big_map && fast_exp_latched_);

        // =========================================================================================
        // PRIORITY 1: KEEP HEAVY FACTORY & ESSENTIAL CY ECONOMY ROLLING (WITHOUT STARVING COMBAT!)
        // =========================================================================================
        bool hf_busy = false;
        for (const auto& q : obs.unit_queues) {
            if (q.type == harv_t || q.type == tank_t || q.type == siege_t ||
                q.type == missile_t || q.type == sonic_t || q.type == devas_t || q.type == devia_t) {
                hf_busy = true;
                break;
            }
        }
        // Keep Heavy Factory 100% busy (only ~0.25 EPM, top production priority!)
        if (hf_count > 0 && !hf_busy && (obs.total_credits >= 25 || harvesters == 0) && can_act()) {
            const int desired_harv = std::min(6, ref_count + ((heavy_tank_count >= 5 && obs.total_credits >= 500) ? 1 : 0));
            if (harv_t >= 0 && harvesters < desired_harv &&
                (harvesters < ref_count || (heavy_tank_count >= 5 && obs.total_credits >= 500))) {
                out.train_unit(harv_t, 1);
                spend();
                hf_busy = true;
            } else {
                int veh = tank_t;
                const bool enemy_inf_heavy = (visible_enemy_inf >= visible_enemy_arm + 6);
                const int smod = enemy_inf_heavy ? 2 : g_.siege_mod;
                if (ix_count > 0 && heavy_tank_count >= 5 && (heavy_tank_count % 5 == 4) && obs.total_credits >= 650) {
                    if (devas_t >= 0) veh = devas_t;
                    else if (sonic_t >= 0) veh = sonic_t;
                    else if (missile_t >= 0) veh = missile_t;
                } else if (ix_count > 0 && missile_t >= 0 && heavy_tank_count >= 5 && (heavy_tank_count % 4 == 2) && obs.total_credits >= 650) {
                    veh = missile_t;
                } else if (siege_t >= 0 && heavy_tank_count >= 1 && (heavy_tank_count % smod == smod - 1)) {
                    veh = siege_t;
                }
                if (veh >= 0) {
                    out.train_unit(veh, 1);
                    spend();
                    hf_busy = true;
                }
            }
        }

        const bool solo_vs_many = (multi_enemy && !team_game && !ffa_big_map);
        const bool under_pressure = (obs.tick < under_pressure_until_) ||
                                    (enemies_in_base >= 3 && enemies_in_base * 2 >= std::max(2, local_def_count));
        const int eff_tur_goal = (under_pressure || solo_vs_many) ? 2
                               : ((small_map && g_.sm_tur > 0) ? g_.sm_tur : 0);
        const bool core_muscle_up = (ref_count >= 3 && hf_count >= 2 && !obs.low_power && obs.power_margin() >= 25);
        // STRICT Lesson #2 Guard: NEVER build Phase-2 tech in mid-game unless cash genuinely overflows 2 HFs (>= tech_cash) or late game!
        const bool phase2_tech_ok = core_muscle_up && enemies_in_base == 0 &&
                                    ((hf_busy && obs.total_credits >= g_.tech_cash) ||
                                     (obs.tick >= 25000 && heavy_tank_count >= 10) ||
                                     (ffa_big_map && obs.tick >= 18000 && heavy_tank_count >= 8));

        // Starport bargain check before CY consumes surplus cash
        bool starport_saving_for_bargain = false;
        const BotStarportOffer* best_sp_offer = nullptr;
        if (g_.use_starport == 1 && sp_count > 0 && !obs.starport_frigate_inbound && (hf_busy || obs.total_credits >= 750)) {
            int best_val = -100000;
            const int max_markup_pct = (obs.total_credits >= 1800) ? 120 : 105;
            for (const auto& o : obs.starport_offers) {
                if (o.stock <= 0 || o.is_infantry || o.price <= 0) continue;
                if (o.base_cost > 0 && o.price > o.base_cost * max_markup_pct / 100) continue;
                int val = 0;
                if (name_has(o.name, "SIEGE_TANK") || name_has(o.name, "COMBAT_TANK")) val = 960;
                else if (name_has(o.name, "MISSILE_TANK") || name_has(o.name, "SONIC") || name_has(o.name, "DEVASTATOR")) val = 1180;
                else if (name_has(o.name, "CARRYALL") && carryalls < 2) val = 1220;
                else if (name_has(o.name, "HARVESTER") && harvesters < ref_count + 1) val = 1300;
                else if (name_has(o.name, "QUAD")) val = 480;
                if (val <= 0) continue;
                const int score = val - o.price;
                if (score > best_val) { best_val = score; best_sp_offer = &o; }
            }
            if (best_sp_offer && best_sp_offer->base_cost > 0 && best_sp_offer->price <= best_sp_offer->base_cost * 90 / 100 &&
                obs.total_credits >= 400 && obs.total_credits < best_sp_offer->price + 60) {
                starport_saving_for_bargain = true;
            }
        }

        // CY Construction — strictly gated after HF1 so DoIconBuild NEVER starves HF1 tank production!
        if (obs.bldg_queue_type < 0 && cy_count > 0 &&
            !(phase2_tech_ok && starport_saving_for_bargain) &&
            (enemies_in_base == 0 || budget >= 2 || hf_count == 0 || obs.low_power) && can_act()) {
            const int conc_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 15 && name_has(b.name, "CONC2"); });
            const int conc1_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 15; });
            const int wind_t = wind_bldg_t;
            const int ref_t = ref_bldg_t;
            const int bar_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 11; });
            const int lf_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 7; });
            const int hf_t = hf_bldg_t;
            const int out_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 1; });
            const int sp_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 13; });
            const int pad_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 6; });
            const int ht_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 9 || b.behavior == 10; });
            const int ix_t = find_bldg([](const BotAvailBldg& b) { return name_has(b.name, "RESEARCH"); });
            const int med_tur_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 16 && !name_has(b.name, "LARGE"); });
            const int lrg_tur_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 16 && name_has(b.name, "LARGE"); });
            const int best_tur_t = (lrg_tur_t >= 0) ? lrg_tur_t : med_tur_t;
            const int pal_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 17 || b.behavior == 18 || b.behavior == 19; });
            const int silo_t = find_bldg([](const BotAvailBldg& b) { return b.behavior == 5; });

            int want = -1;
            if (need_conc_bridge_ && (conc_t >= 0 || conc1_t >= 0)) {
                want = (conc_t >= 0) ? conc_t : conc1_t;
                need_conc_bridge_ = false;
            } else if (wind_t >= 0 && (wind_count == 0 || obs.low_power || obs.power_margin() < 25)) {
                want = wind_t;
            } else if (g_.bar_before_ref1 == 1 && bar_t >= 0 && bar_count == 0) {
                want = bar_t;
            } else if (ref_t >= 0 && ref_count == 0) {
                want = ref_t;
            } else if (bar_t >= 0 && bar_count == 0) {
                want = bar_t;
            } else if (ref_t >= 0 && ref_count < 2) {
                want = ref_t;
            } else if (under_pressure && best_tur_t >= 0 && tur_count < eff_tur_goal) {
                want = best_tur_t;
            } else if (hf_t >= 0 && hf_count == 0) {
                want = hf_t;
            } else if (solo_vs_many && best_tur_t >= 0 &&
                       ((tur_count < 1 && heavy_tank_count >= 1) || (tur_count < 2 && heavy_tank_count >= 3))) {
                want = best_tur_t;
            } else if (eff_tur_goal > 0 && best_tur_t >= 0 && tur_count < eff_tur_goal && heavy_tank_count >= 2) {
                want = best_tur_t;
            } else if (bar_t >= 0 && bar_count < std::min(2, g_.bar_cap) && (heavy_tank_count >= 1 || fast_expansion_mode)) {
                want = bar_t;
            } else if (fast_expansion_mode && ref_t >= 0 && ref_count < 3 && (heavy_tank_count >= 1 || obs.tick >= 7500)) {
                want = ref_t;
            } else if (fast_expansion_mode && lf_t >= 0 && lf_count == 0 && ref_count >= 3) {
                want = lf_t;
            } else if (ref_t >= 0 && ref_count < 3 && enemies_in_base == 0 &&
                       ((heavy_tank_count >= g_.ref3_arm && (obs.total_credits >= 200 || obs.total_harvested >= 4200)) ||
                        obs.tick >= 13500)) {
                want = ref_t;
            } else if (hf_t >= 0 && hf_count < 2 && ref_count >= 3 && enemies_in_base == 0 &&
                       ((heavy_tank_count >= g_.hf2_arm && (obs.total_credits >= 200 || obs.total_harvested >= 6300)) ||
                        fast_expansion_mode || obs.tick >= 16500)) {
                want = hf_t;
            } else if (phase2_tech_ok && out_t >= 0 && out_count == 0) {
                want = out_t;
            } else if (phase2_tech_ok && g_.use_starport == 1 && sp_t >= 0 && sp_count == 0 && out_count > 0) {
                want = sp_t;
            } else if (phase2_tech_ok && g_.use_repair == 1 && pad_t >= 0 && pad_count == 0) {
                want = pad_t;
            } else if (phase2_tech_ok && lrg_tur_t >= 0 &&
                       lrg_tur_count < (multi_enemy ? std::max(2, g_.tur_multi) : 1)) {
                want = lrg_tur_t;
            } else if (phase2_tech_ok && ht_t >= 0 && ht_count == 0 && out_count > 0) {
                want = ht_t;
            } else if (phase2_tech_ok && hf_t >= 0 && hf_count < 3 && obs.total_credits >= 800) {
                want = hf_t;
            } else if (phase2_tech_ok && ix_t >= 0 && ix_count == 0) {
                want = ix_t;
            } else if (phase2_tech_ok && lf_t >= 0 && lf_count == 0) {
                want = lf_t;
            } else if (phase2_tech_ok && ref_t >= 0 && ref_count < 4 && (ffa_big_map || multi_enemy || obs.tick >= 18000)) {
                want = ref_t;
            } else if (phase2_tech_ok && pal_t >= 0 && pal_count == 0 && ix_count > 0) {
                want = pal_t;
            } else if (silo_t >= 0 && obs.storage > 0 && obs.spice * 100 >= obs.storage * 90 && silo_count < 2) {
                want = silo_t;
            }

            if (want >= 0 && want == blocked_bldg_type_ && obs.tick < blocked_until_tick_) {
                want = (wind_t >= 0 && wind_t != blocked_bldg_type_ && obs.power_margin() < 80) ? wind_t : -1;
            }
            // Exact zero-brownout check (no extra +15 padding that wastes Wind3 before HF1!)
            if (want >= 0 && want != wind_t && wind_t >= 0) {
                for (const auto& ab : obs.avail_bldgs) {
                    if (ab.type == want && ab.power_delta > 0 && obs.power_margin() < ab.power_delta) {
                        want = wind_t;
                        break;
                    }
                }
            }
            if (want >= 0) {
                out.start_building(want);
                spend();
            }
        }

        // =========================================================================================
        // PRIORITY 2: 48-EPM UNIFIED / SPLIT-FORMATION COMBAT ENGINE
        // =========================================================================================

        // Lock nearest LIVE enemy side for sequential elimination in 1v2 / 1v3 / FFA
        if (!enemy_bases_.empty() && (focus_enemy_side_ < 0 || assault_set_.empty())) {
            int best_d = 1 << 20;
            int best_side = -1;
            BotCoord best_coord{};
            for (const auto& m : enemy_bases_) {
                const int d = manhattan(obs.base_x, obs.base_y, m.coord.x, m.coord.y);
                if (d < best_d) {
                    best_d = d;
                    best_side = m.side;
                    best_coord = m.coord;
                }
            }
            if (best_side >= 0 && best_side != focus_enemy_side_) {
                focus_enemy_side_ = best_side;
                focus_had_base_ = true;
                focus_last_coord_ = best_coord;
                focus_last_tick_ = obs.tick;
                focus_sweep_idx_ = 0;
            }
        }
        if (focus_enemy_side_ >= 0) {
            bool alive = false;
            bool base_known = false;
            for (const auto& eb : obs.enemy_bldgs) {
                if (!is_passive_structure(eb.behavior) && eb.side == focus_enemy_side_) {
                    alive = true;
                    base_known = true;
                    focus_had_base_ = true;
                    focus_last_coord_ = BotCoord{eb.x, eb.y};
                    focus_last_tick_ = obs.tick;
                }
            }
            for (const auto& m : enemy_bases_) {
                if (m.side == focus_enemy_side_) {
                    alive = true;
                    base_known = true;
                    focus_had_base_ = true;
                    focus_last_coord_ = m.coord;
                    focus_last_tick_ = obs.tick;
                }
            }
            if (!base_known && !enemy_bases_.empty() && (!focus_had_base_ || obs.tick > focus_last_tick_ + 450)) {
                focus_enemy_side_ = -1;
                focus_had_base_ = false;
            } else {
                if (!alive) {
                    for (const auto& eu : obs.enemy_units) {
                        if (eu.side == focus_enemy_side_ && eu.behavior != 2) { alive = true; break; }
                    }
                }
                if (!alive && (focus_last_tick_ == 0 || obs.tick > focus_last_tick_ + 900)) {
                    focus_enemy_side_ = -1;
                    focus_had_base_ = false;
                }
            }
        }
        if (focus_enemy_side_ < 0) {
            int best_d = 1 << 20;
            focus_had_base_ = false;
            for (const auto& eb : obs.enemy_bldgs) {
                if (is_passive_structure(eb.behavior)) continue;
                const int d = manhattan(obs.base_x, obs.base_y, eb.x, eb.y);
                if (d < best_d) { best_d = d; focus_enemy_side_ = eb.side; focus_had_base_ = true; focus_last_coord_ = BotCoord{eb.x, eb.y}; focus_last_tick_ = obs.tick; }
            }
            if (focus_enemy_side_ < 0) {
                for (const auto& m : enemy_bases_) {
                    const int d = manhattan(obs.base_x, obs.base_y, m.coord.x, m.coord.y);
                    if (d < best_d) { best_d = d; focus_enemy_side_ = m.side; focus_had_base_ = true; focus_last_coord_ = m.coord; focus_last_tick_ = obs.tick; }
                }
            }
            if (focus_enemy_side_ < 0) {
                for (const auto& eu : obs.enemy_units) {
                    if (eu.side == 7 || eu.behavior == 2) continue;
                    const int d = manhattan(obs.base_x, obs.base_y, eu.x, eu.y);
                    if (d < best_d) { best_d = d; focus_enemy_side_ = eu.side; focus_had_base_ = false; focus_last_coord_ = BotCoord{eu.x, eu.y}; focus_last_tick_ = obs.tick; }
                }
            }
            focus_sweep_idx_ = 0;
        }

        // Partition Unified Army: Home Guard + Staging + Active Assault (Brawl vs Flank Sonic Wing)
        const int guard_need = (multi_enemy || team_game) ? g_.guard_multi : g_.guard_1v1;
        std::vector<std::pair<int, const BotUnitInfo*>> sorted_combat;
        sorted_combat.reserve(all_combat.size());
        for (const auto* u : all_combat) {
            sorted_combat.push_back({manhattan(obs.base_x, obs.base_y, u->x, u->y), u});
        }
        std::sort(sorted_combat.begin(), sorted_combat.end(),
                  [](const auto& a, const auto& b) {
                      const bool ha = (!a.second->is_infantry && a.second->cost >= 700);
                      const bool hb = (!b.second->is_infantry && b.second->cost >= 700);
                      if (ha != hb) return !ha;
                      return a.first < b.first;
                  });

        std::vector<int> guard_ids;
        std::vector<int> staging_ids;
        std::vector<int> staging_far_idle;
        std::vector<int> assault_ids;
        std::vector<int> brawl_ids;
        std::vector<int> sonic_ids;
        std::vector<int> assault_idle;
        std::vector<const BotUnitInfo*> assault_units;
        std::vector<const BotUnitInfo*> brawl_units;
        std::vector<const BotUnitInfo*> sonic_units;
        int staging_arm = 0;

        auto rebuild_assault_subgroups = [&]() {
            brawl_ids.clear();
            sonic_ids.clear();
            assault_units.clear();
            brawl_units.clear();
            sonic_units.clear();
            for (const auto* u : all_combat) {
                if (!assault_set_.count(u->id)) continue;
                assault_units.push_back(u);
                if (name_has(u->name, "SONIC")) {
                    sonic_ids.push_back(u->id);
                    sonic_units.push_back(u);
                } else {
                    brawl_ids.push_back(u->id);
                    brawl_units.push_back(u);
                }
            }
        };

        for (size_t i = 0; i < sorted_combat.size(); ++i) {
            const BotUnitInfo* u = sorted_combat[i].second;
            if (assault_set_.count(u->id)) {
                assault_ids.push_back(u->id);
                if (u->is_idle()) assault_idle.push_back(u->id);
            } else if (static_cast<int>(guard_ids.size()) < guard_need && sorted_combat[i].first <= home_r + 10) {
                guard_ids.push_back(u->id);
            } else {
                staging_ids.push_back(u->id);
                if (!u->is_infantry) ++staging_arm;
                if (u->is_idle() && manhattan(u->x, u->y, stage_x, stage_y) > 5) {
                    staging_far_idle.push_back(u->id);
                }
            }
        }
        rebuild_assault_subgroups();

        // Persist allied Help / Attack signal coordinates for 1,600 ticks so relief waves don't rubber-band home!
        const TeamSignal* urgent_help_sig = nullptr;
        const TeamSignal* allied_atk_sig = nullptr;
        for (const auto& sig : obs.team_signals) {
            if (sig.call == TeamCall::Help) {
                urgent_help_sig = &sig;
                ally_focus_coord_ = sig.tile;
                ally_focus_until_ = obs.tick + 1600;
            } else if (sig.call == TeamCall::Attack) {
                allied_atk_sig = &sig;
                if (obs.tick >= ally_focus_until_) {
                    ally_focus_coord_ = sig.tile;
                    ally_focus_until_ = obs.tick + 1600;
                }
            }
        }

        // True endgame cleanup ONLY when no enemy buildings remain AND no >=3 enemy combat force has been seen for 1,800 ticks!
        const bool cleanup_phase = (real_enemy_bldg_count == 0 && enemy_bases_.empty() &&
                                    ever_saw_enemy_bldg_ && obs.tick > last_enemy_army_tick_ + 1800 &&
                                    obs.tick >= 10000);

        // Regroup whenever forward wave drops <= 5 and is NOT actively demolishing an enemy building (prevents 3-unit trickle in 1v3!)
        if (!assault_ids.empty() && assault_ids.size() <= 5 && !cleanup_phase) {
            bool assault_on_eb = false;
            for (const auto* u : assault_units) {
                for (const auto& eb : obs.enemy_bldgs) {
                    if (!is_passive_structure(eb.behavior) && manhattan(u->x, u->y, eb.x, eb.y) <= 13) {
                        assault_on_eb = true;
                        break;
                    }
                }
                if (assault_on_eb) break;
            }
            if (!assault_on_eb) {
                assault_set_.clear();
                assault_ids.clear();
                assault_idle.clear();
                rebuild_assault_subgroups();
            }
        }

        const bool serious_raid_at_home = (enemies_in_base >= 4 && enemy_hp_in_base > local_def_hp);
        const int avail_total = static_cast<int>(staging_ids.size() + guard_ids.size());
        const bool outnumbered_war = (multi_enemy && !team_game && !fast_expansion_mode);
        const int fast_wave_req = (multi_enemy && obs.tick >= 16000) ? 22 : g_.blitz_units;
        const int fast_arm_req = (multi_enemy && obs.tick >= 16000) ? 6 : 2;
        const int req_units = outnumbered_war ? g_.wave_multi
                            : (fast_expansion_mode ? fast_wave_req : g_.wave_1v1);
        const int req_arm = outnumbered_war ? g_.arm_multi
                          : (fast_expansion_mode ? fast_arm_req : g_.arm_1v1);

        if (assault_ids.empty()) {
            const bool counter_push = (counter_window &&
                                       avail_total >= (outnumbered_war ? 28 : 16) &&
                                       armour_count >= (outnumbered_war ? 10 : 4));
            const bool ally_sync_push = ((allied_atk_sig != nullptr || urgent_help_sig != nullptr) &&
                                         !serious_raid_at_home && avail_total >= 16 && armour_count >= 4);
            const bool standard_wave = (static_cast<int>(staging_ids.size()) >= req_units &&
                                        (staging_arm >= req_arm || (fast_expansion_mode && hf_count >= 1 && obs.tick >= 9500)));
            const bool heavy_armor_wave = (staging_arm >= req_arm + 4 && static_cast<int>(staging_ids.size()) >= req_arm + 4);
            const bool late_overflow_wave = (obs.tick >= 26000 &&
                                             ((!outnumbered_war && static_cast<int>(staging_ids.size()) >= 14 && staging_arm >= 4) ||
                                              staging_arm >= 16));

            if ((cleanup_phase || counter_push || ally_sync_push ||
                 standard_wave || heavy_armor_wave || late_overflow_wave) &&
                !staging_ids.empty() && !serious_raid_at_home) {
                peak_recent_invaders_ = 0;
                for (int uid : staging_ids) {
                    assault_set_.insert(uid);
                    assault_ids.push_back(uid);
                }
                if (!multi_enemy && enemies_in_base == 0 && guard_ids.size() > 2) {
                    for (size_t gi = 2; gi < guard_ids.size(); ++gi) {
                        assault_set_.insert(guard_ids[gi]);
                        assault_ids.push_back(guard_ids[gi]);
                    }
                    guard_ids.resize(2);
                }
                staging_ids.clear();
                staging_far_idle.clear();
                rebuild_assault_subgroups();
            }
        } else {
            const int eff_platoon = (fast_expansion_mode && (!multi_enemy || obs.tick < 16000)) ? 3 : g_.platoon_sz;
            if ((static_cast<int>(staging_ids.size()) >= eff_platoon && !serious_raid_at_home) ||
                (staging_arm >= (outnumbered_war ? 4 : 2) && !serious_raid_at_home) ||
                (cleanup_phase && !staging_ids.empty())) {
                for (int uid : staging_ids) {
                    assault_set_.insert(uid);
                    assault_ids.push_back(uid);
                    assault_idle.push_back(uid);
                }
                staging_ids.clear();
                staging_far_idle.clear();
                rebuild_assault_subgroups();
            }
        }

        // Dense-Cluster Main-Body Vanguard Anchor
        int lead_x = obs.base_x, lead_y = obs.base_y;
        int best_cluster_sc = -1000000;
        bool any_forward = false;
        for (const auto* u : assault_units) {
            if (manhattan(obs.base_x, obs.base_y, u->x, u->y) > home_r + 4) { any_forward = true; break; }
        }
        for (const auto* u : assault_units) {
            const int dh = manhattan(obs.base_x, obs.base_y, u->x, u->y);
            if (any_forward && dh <= home_r + 4) continue;
            int mates = 0;
            for (const auto* v : assault_units) {
                if (manhattan(u->x, u->y, v->x, v->y) <= 14) ++mates;
            }
            const int sc = mates * 200 + std::min(dh, 110);
            if (sc > best_cluster_sc) { best_cluster_sc = sc; lead_x = u->x; lead_y = u->y; }
        }

        auto order_capped_batches = [&](const std::vector<int>& raw_ids, auto&& issue_fn) {
            if (raw_ids.empty() || !can_act()) return;
            if (raw_ids.size() <= 64) {
                issue_fn(raw_ids);
                spend();
                return;
            }
            std::vector<std::pair<int, int>> ranked;
            ranked.reserve(raw_ids.size());
            for (int uid : raw_ids) {
                int prio = 500;
                for (const auto* u : assault_units) {
                    if (u->id == uid) {
                        prio = (u->is_idle() ? 0 : 200) + manhattan(u->x, u->y, lead_x, lead_y);
                        break;
                    }
                }
                ranked.push_back({prio, uid});
            }
            std::sort(ranked.begin(), ranked.end());
            std::vector<int> b1, b2;
            for (size_t i = 0; i < ranked.size(); ++i) {
                if (i < 64) b1.push_back(ranked[i].second);
                else if (i < 128) b2.push_back(ranked[i].second);
            }
            issue_fn(b1);
            spend();
            if (!b2.empty() && budget >= 2) {
                issue_fn(b2);
                spend();
            }
        };

        auto pick_enemy_bldg = [&](int rx, int ry) -> const BotBldgInfo* {
            const BotBldgInfo* best = nullptr;
            int best_s = 1 << 20;
            for (const auto& eb : obs.enemy_bldgs) {
                if (is_passive_structure(eb.behavior)) continue;
                const int d = manhattan(rx, ry, eb.x, eb.y);
                if (multi_enemy && !cleanup_phase && focus_enemy_side_ >= 0 && eb.side != focus_enemy_side_ && d > 16) continue;
                int p = 22;
                if (eb.behavior == 16 && d <= 15) p = name_has(eb.name, "LARGE") ? -3 : -2;
                else if (eb.behavior == 2) p = 0;
                else if (eb.behavior == 8) p = 1;
                else if (eb.behavior == 16) p = 3;
                else if (eb.behavior == 4) p = 4;
                else if (eb.behavior == 13 || eb.behavior == 17 || eb.behavior == 18 || eb.behavior == 19) p = 5;
                else if (eb.behavior == 11) p = 7;
                else if (eb.behavior == 7) p = 9;
                else if (name_has(eb.name, "WIND")) p = 8;
                const int side_pen = (focus_enemy_side_ >= 0 && eb.side != focus_enemy_side_) ? 95 : 0;
                const int s = p * 5 + d * 2 + side_pen;
                if (s < best_s) { best_s = s; best = &eb; }
            }
            return best;
        };

        auto pick_any_visible_enemy = [&](int rx, int ry, int max_dist) -> const BotUnitInfo* {
            const BotUnitInfo* best = nullptr;
            int best_s = 1 << 20;
            for (const auto& eu : obs.enemy_units) {
                if (eu.side == 7 || eu.behavior == 2 || eu.behavior == 5) continue;
                const int d = manhattan(rx, ry, eu.x, eu.y);
                if (d > max_dist) continue;
                const int side_pen = (focus_enemy_side_ >= 0 && eu.side != focus_enemy_side_) ? 80 : 0;
                const int role_bias = (eu.behavior == 6) ? -30 : ((eu.behavior == 1) ? 8 : 0);
                const int s = d * 2 + side_pen + role_bias;
                if (s < best_s) { best_s = s; best = &eu; }
            }
            return best;
        };

        // Dedicated 3-unit Close-In Engineer Sniper (ONLY when an enemy Engineer is <= 7 tiles from an own building!)
        if (can_act()) {
            const BotUnitInfo* close_eng = nullptr;
            int best_ed = 8;
            for (const auto& eu : obs.enemy_units) {
                if (eu.behavior != 3) continue;
                for (const auto& b : obs.own_bldgs) {
                    const int d = manhattan(b.x, b.y, eu.x, eu.y);
                    if (d < best_ed) { best_ed = d; close_eng = &eu; }
                }
            }
            if (close_eng && (close_eng->id != last_eng_id_ || obs.tick >= last_eng_tick_ + 60)) {
                std::vector<std::pair<int, int>> cands;
                for (const auto* u : all_combat) {
                    if (assault_set_.count(u->id)) continue;
                    const int d = manhattan(u->x, u->y, close_eng->x, close_eng->y);
                    if (d <= 14) cands.push_back({d, u->id});
                }
                std::sort(cands.begin(), cands.end());
                std::vector<int> snipers;
                for (size_t i = 0; i < cands.size() && i < 3; ++i) snipers.push_back(cands[i].second);
                if (!snipers.empty()) {
                    out.attack_unit(snipers, close_eng->id);
                    spend();
                    last_eng_id_ = close_eng->id;
                    last_eng_tick_ = obs.tick;
                }
            }
        }

        // COMBAT 1: Unified Concave Base Defense (guard_ids + staging_ids crush invaders together!)
        bool active_battle = false;
        if (closest_invader && can_act()) {
            active_battle = true;
            std::vector<int> defenders;
            auto add_non_sonic = [&](int uid) {
                for (const auto* u : all_combat) {
                    if (u->id == uid) {
                        if (!name_has(u->name, "SONIC") || enemies_in_base >= 5) defenders.push_back(uid);
                        break;
                    }
                }
            };
            for (int uid : guard_ids) add_non_sonic(uid);
            for (int uid : staging_ids) add_non_sonic(uid);
            if (!defenders.empty() && (closest_invader->id != last_def_target_id_ || obs.tick >= last_def_tick_ + 50)) {
                out.attack_unit(defenders, closest_invader->id);
                spend();
                last_def_target_id_ = closest_invader->id;
                last_def_tick_ = obs.tick;
            }
        }

        // COMBAT 2: Armored Assault + Anti-FF Sonic Wing + Harvester Hunting
        if (!assault_ids.empty() && can_act()) {
            const auto* eb = pick_enemy_bldg(lead_x, lead_y);
            const bool on_top_of_core_bldg = (eb != nullptr && manhattan(lead_x, lead_y, eb->x, eb->y) <= 8);

            int local_enemy_combat_at_tip = 0;
            int local_enemy_arm_at_tip = 0;
            const BotUnitInfo* near_eu = nullptr;
            int best_sc = -100000;
            const bool heading_to_focus_base = (multi_enemy && focus_enemy_side_ >= 0 && !cleanup_phase &&
                                                focus_had_base_ &&
                                                manhattan(lead_x, lead_y, focus_last_coord_.x, focus_last_coord_.y) > 22);
            for (const auto& eu : obs.enemy_units) {
                if (eu.side == 7 || eu.behavior == 2 || eu.behavior == 5) continue;
                const int d_lead = manhattan(lead_x, lead_y, eu.x, eu.y);
                if (d_lead <= 12 && eu.behavior != 1 && eu.behavior != 3) {
                    ++local_enemy_combat_at_tip;
                    if (!eu.is_infantry) ++local_enemy_arm_at_tip;
                }
                if (d_lead > 15) continue;
                if (heading_to_focus_base && eu.side != focus_enemy_side_ && d_lead > 6) continue;
                const int hp_pct = (eu.max_hp > 0) ? (eu.hp * 100 / eu.max_hp) : 100;
                int prio = 42;
                // Heavy distance penalty (-dist_w * d_lead) & low rear-Engineer prio prevents walking into tank lines!
                if (eu.behavior == 3) prio = (d_lead <= 4) ? 55 : 5;
                else if (eu.behavior == 1 && d_lead <= 9 && !on_top_of_core_bldg && local_enemy_arm_at_tip <= 2) prio = g_.harv_prio;
                else if (eu.behavior == 1) continue;
                else if (!eu.is_infantry) prio = 60;
                const int side_bias = (multi_enemy && focus_enemy_side_ >= 0 && eu.side != focus_enemy_side_) ? -30 : 0;
                const int sc = prio + side_bias + (100 - hp_pct) / 3 - d_lead * g_.dist_w;
                if (sc > best_sc) { best_sc = sc; near_eu = &eu; }
            }

            if (on_top_of_core_bldg && assault_ids.size() >= 10 && local_enemy_arm_at_tip == 0 && local_enemy_combat_at_tip <= 2) {
                near_eu = nullptr;
            }

            const std::vector<int>& main_grp = brawl_ids.empty() ? assault_ids : brawl_ids;

            if (near_eu) {
                active_battle = true;
                if (near_eu->id != last_fist_target_id_ || obs.tick >= last_fist_tick_ + 50 || assault_idle.size() >= 3) {
                    order_capped_batches(main_grp, [&](const std::vector<int>& batch) {
                        out.attack_unit(batch, near_eu->id);
                    });
                    last_fist_target_id_ = near_eu->id;
                    last_fist_tick_ = obs.tick;
                }
                // Geometric Zero-Friendly-Fire Sonic Wing (checks ALL friendly units in shockwave corridor!)
                if (!sonic_ids.empty() && can_act() && obs.tick >= last_sonic_tick_ + 50) {
                    const int sx = sonic_units.front()->x, sy = sonic_units.front()->y;
                    const BotUnitInfo* clear_eu = nullptr;
                    int best_clear_sc = -100000;
                    for (const auto& eu : obs.enemy_units) {
                        if (eu.side == 7 || eu.behavior == 2 || eu.behavior == 5) continue;
                        const int d = manhattan(sx, sy, eu.x, eu.y);
                        if (d > 16) continue;
                        bool ff_hit = false;
                        for (const auto* fu : all_combat) {
                            if (name_has(fu->name, "SONIC")) continue;
                            if (friendly_in_sonic_line(sx, sy, eu.x, eu.y, fu->x, fu->y)) { ff_hit = true; break; }
                        }
                        if (!ff_hit) {
                            const int sc = (eu.is_infantry ? 40 : 80) - d * 4;
                            if (sc > best_clear_sc) { best_clear_sc = sc; clear_eu = &eu; }
                        }
                    }
                    if (clear_eu) {
                        if (clear_eu->id != last_sonic_target_id_ || obs.tick >= last_sonic_tick_ + 100) {
                            out.attack_unit(sonic_ids, clear_eu->id);
                            spend();
                            last_sonic_target_id_ = clear_eu->id;
                            last_sonic_tick_ = obs.tick;
                        }
                    } else if (eb && manhattan(sx, sy, eb->x, eb->y) <= 14) {
                        out.attack_building(sonic_ids, eb->id);
                        spend();
                        last_sonic_target_id_ = eb->id;
                        last_sonic_tick_ = obs.tick;
                    } else {
                        const int vx = near_eu->x - lead_x;
                        const int vy = near_eu->y - lead_y;
                        const int vlen = std::max(1, std::abs(vx) + std::abs(vy));
                        int fx = std::clamp(lead_x + (-vy * 7) / vlen, 3, obs.map_w - 4);
                        int fy = std::clamp(lead_y + (vx * 7) / vlen, 3, obs.map_h - 4);
                        const int fx2 = std::clamp(lead_x + (vy * 7) / vlen, 3, obs.map_w - 4);
                        const int fy2 = std::clamp(lead_y + (-vx * 7) / vlen, 3, obs.map_h - 4);
                        int ff1 = 0, ff2 = 0;
                        for (const auto* fu : all_combat) {
                            if (name_has(fu->name, "SONIC")) continue;
                            if (friendly_in_sonic_line(fx, fy, near_eu->x, near_eu->y, fu->x, fu->y)) ++ff1;
                            if (friendly_in_sonic_line(fx2, fy2, near_eu->x, near_eu->y, fu->x, fu->y)) ++ff2;
                        }
                        if (ff2 < ff1) { fx = fx2; fy = fy2; }
                        out.move(sonic_ids, fx, fy);
                        spend();
                        last_sonic_target_id_ = -2;
                        last_sonic_tick_ = obs.tick;
                    }
                }
            } else if (eb) {
                active_battle = true;
                if (obs.team_signals_enabled && assault_ids.size() >= 12 && budget >= 2 &&
                    (last_atk_sig_tick_ == 0 || obs.tick >= last_atk_sig_tick_ + 400)) {
                    out.signal(TeamCall::Attack, eb->x, eb->y);
                    spend();
                    last_atk_sig_tick_ = obs.tick;
                }
                if (can_act() && (eb->id != last_fist_target_id_ || obs.tick >= last_fist_tick_ + 100 || assault_idle.size() >= 3)) {
                    order_capped_batches(assault_ids, [&](const std::vector<int>& batch) {
                        out.attack_building(batch, eb->id);
                    });
                    last_fist_target_id_ = eb->id;
                    last_fist_tick_ = obs.tick;
                }
            } else if (const auto* local_eu = pick_any_visible_enemy(lead_x, lead_y, 16)) {
                active_battle = true;
                if (local_eu->id != last_fist_target_id_ || obs.tick >= last_fist_tick_ + 75 || assault_idle.size() >= 3) {
                    order_capped_batches(assault_ids, [&](const std::vector<int>& batch) {
                        out.attack_unit(batch, local_eu->id);
                    });
                    last_fist_target_id_ = local_eu->id;
                    last_fist_tick_ = obs.tick;
                }
            } else if (team_game && obs.tick < ally_focus_until_ && enemy_bases_.empty() &&
                       (!assault_idle.empty() || obs.tick >= last_fist_tick_ + 175)) {
                order_capped_batches(assault_ids, [&](const std::vector<int>& batch) {
                    out.move(batch, ally_focus_coord_.x, ally_focus_coord_.y);
                });
                last_fist_tick_ = obs.tick;
            } else if (!enemy_bases_.empty() && (!assault_idle.empty() || obs.tick >= last_fist_tick_ + 175)) {
                EnemyBaseMem* target_mem = &enemy_bases_.front();
                for (auto& m : enemy_bases_) {
                    if (m.side == focus_enemy_side_) { target_mem = &m; break; }
                }
                if (target_mem->probe_since_tick == 0) target_mem->probe_since_tick = obs.tick;
                const BotCoord dst = target_mem->coord;
                order_capped_batches(assault_ids, [&](const std::vector<int>& batch) {
                    out.move(batch, dst.x, dst.y);
                });
                last_fist_tick_ = obs.tick;
            } else if (focus_enemy_side_ >= 0 && focus_last_tick_ > 0 && obs.tick <= focus_last_tick_ + 900 &&
                       focus_sweep_idx_ < 4 && (!assault_idle.empty() || obs.tick >= last_fist_tick_ + 150)) {
                static constexpr int kDx[4] = {10, -10, 0, 0};
                static constexpr int kDy[4] = {0, 0, 10, -10};
                const int tx = std::clamp(focus_last_coord_.x + kDx[focus_sweep_idx_], 3, obs.map_w - 4);
                const int ty = std::clamp(focus_last_coord_.y + kDy[focus_sweep_idx_], 3, obs.map_h - 4);
                ++focus_sweep_idx_;
                order_capped_batches(assault_ids, [&](const std::vector<int>& batch) {
                    out.move(batch, tx, ty);
                });
                last_fist_tick_ = obs.tick;
            } else if (const auto* far_eu = pick_any_visible_enemy(lead_x, lead_y, 1000)) {
                active_battle = true;
                if (far_eu->id != last_fist_target_id_ || obs.tick >= last_fist_tick_ + 75 || assault_idle.size() >= 3) {
                    order_capped_batches(assault_ids, [&](const std::vector<int>& batch) {
                        out.attack_unit(batch, far_eu->id);
                    });
                    last_fist_target_id_ = far_eu->id;
                    last_fist_tick_ = obs.tick;
                }
            } else if (!sectors_.empty()) {
                // If enemy army is still alive (not cleanup_phase) and enemy_bases_ is empty, march whole fist to major spawn corners FIRST!
                if (!cleanup_phase && corner_probe_idx_ < 3) {
                    const BotCoord spawns[3] = {
                        BotCoord{std::clamp(obs.map_w - 1 - obs.base_x, 6, obs.map_w - 7), std::clamp(obs.base_y, 6, obs.map_h - 7)},
                        BotCoord{std::clamp(obs.base_x, 6, obs.map_w - 7), std::clamp(obs.map_h - 1 - obs.base_y, 6, obs.map_h - 7)},
                        BotCoord{std::clamp(obs.map_w - 1 - obs.base_x, 6, obs.map_w - 7), std::clamp(obs.map_h - 1 - obs.base_y, 6, obs.map_h - 7)}
                    };
                    const BotCoord cp = spawns[corner_probe_idx_];
                    if (manhattan(lead_x, lead_y, cp.x, cp.y) <= 10) {
                        ++corner_probe_idx_;
                    } else if (!assault_idle.empty() || obs.tick >= last_fist_tick_ + 225) {
                        order_capped_batches(assault_ids, [&](const std::vector<int>& batch) {
                            out.move(batch, cp.x, cp.y);
                        });
                        last_fist_tick_ = obs.tick;
                    }
                } else {
                    auto advance_wing_if_needed = [&](int w, const std::vector<int>& grp) -> bool {
                        const BotCoord cur = sweep_wing_target_[w];
                        bool need_new = (cur.x < 0) || (obs.tick > sweep_wing_tick_[w] + 950);
                        if (!need_new) {
                            int idle_in_grp = 0;
                            bool arrived = false;
                            for (int uid : grp) {
                                for (const auto* u : assault_units) {
                                    if (u->id == uid) {
                                        if (u->is_idle()) ++idle_in_grp;
                                        if (manhattan(u->x, u->y, cur.x, cur.y) <= 7) arrived = true;
                                        break;
                                    }
                                }
                                if (arrived) break;
                            }
                            if (arrived || (idle_in_grp * 2 >= static_cast<int>(grp.size()) && obs.tick >= sweep_wing_tick_[w] + 150)) {
                                need_new = true;
                            }
                        }
                        if (need_new) {
                            sweep_wing_target_[w] = sectors_[sector_cursor_ % sectors_.size()];
                            ++sector_cursor_;
                            sweep_wing_tick_[w] = obs.tick;
                            return true;
                        }
                        return (obs.tick >= sweep_wing_tick_[w] + 450 && !assault_idle.empty());
                    };

                    if (cleanup_phase && assault_ids.size() >= 6) {
                        std::vector<int> wings[3];
                        for (size_t i = 0; i < assault_ids.size(); ++i) {
                            std::vector<int>& dst_w = wings[i % 3];
                            if (dst_w.size() < 64) dst_w.push_back(assault_ids[i]);
                        }
                        for (int w = 0; w < 3 && can_act(); ++w) {
                            if (wings[w].empty()) continue;
                            if (advance_wing_if_needed(w, wings[w])) {
                                out.move(wings[w], sweep_wing_target_[w].x, sweep_wing_target_[w].y);
                                spend();
                            }
                        }
                    } else if (advance_wing_if_needed(0, assault_ids)) {
                        order_capped_batches(assault_ids, [&](const std::vector<int>& batch) {
                            out.move(batch, sweep_wing_target_[0].x, sweep_wing_target_[0].y);
                        });
                    }
                }
            }
        }

        // COMBAT 3: Disciplined Recon (MAX 4 early scouts; NEVER trickle-feed units every 200 ticks!)
        const bool early_recon_due = (scouts_sent_ < 4 && inf_count >= 3 &&
                                      (last_scout_tick_ == 0 || obs.tick >= last_scout_tick_ + 225));
        const bool late_blind_recon_due = (scouts_sent_ >= 4 && enemy_bases_.empty() && real_enemy_bldg_count == 0 &&
                                           assault_ids.empty() && obs.tick >= last_scout_tick_ + 3500);
        if ((early_recon_due || late_blind_recon_due) && !scout_cands.empty() && can_act()) {
            std::vector<BotCoord> recon_pts;
            const BotCoord diag_opp{std::clamp(obs.map_w - 1 - obs.base_x, 4, obs.map_w - 5),
                                    std::clamp(obs.map_h - 1 - obs.base_y, 4, obs.map_h - 5)};
            const BotCoord ortho_x{std::clamp(obs.map_w - 1 - obs.base_x, 5, obs.map_w - 6),
                                   std::clamp(obs.base_y, 5, obs.map_h - 6)};
            const BotCoord ortho_y{std::clamp(obs.base_x, 5, obs.map_w - 6),
                                   std::clamp(obs.map_h - 1 - obs.base_y, 5, obs.map_h - 6)};
            if (small_map && !team_game) {
                // 64x64 2-player maps: check diagonal opposite spawn FIRST, then corners/scout_targets!
                recon_pts.push_back(diag_opp);
                recon_pts.push_back(ortho_x);
                recon_pts.push_back(ortho_y);
                for (const auto& st : obs.scout_targets) {
                    if (manhattan(obs.base_x, obs.base_y, st.x, st.y) >= 22) recon_pts.push_back(st);
                }
            } else {
                // 96x96 / 128x128 multi-spawn maps: strictly sort ASCENDING distance so orthogonal neighbors come FIRST!
                recon_pts.push_back(ortho_x);
                recon_pts.push_back(ortho_y);
                recon_pts.push_back(diag_opp);
                for (const auto& st : obs.scout_targets) {
                    if (manhattan(obs.base_x, obs.base_y, st.x, st.y) >= 24) recon_pts.push_back(st);
                }
                std::sort(recon_pts.begin(), recon_pts.end(), [&](const BotCoord& a, const BotCoord& b) {
                    return manhattan(obs.base_x, obs.base_y, a.x, a.y) < manhattan(obs.base_x, obs.base_y, b.x, b.y);
                });
            }
            std::vector<BotCoord> filtered;
            for (const auto& pt : recon_pts) {
                bool skip = false;
                for (const auto& tm : obs.teammates) {
                    if (manhattan(pt.x, pt.y, tm.spawn.x, tm.spawn.y) <= 18) { skip = true; break; }
                }
                for (const auto& ex : filtered) {
                    if (manhattan(pt.x, pt.y, ex.x, ex.y) <= 14) { skip = true; break; }
                }
                if (!skip) filtered.push_back(pt);
            }
            const BotCoord target = !filtered.empty()
                                  ? filtered[scouts_sent_ % filtered.size()]
                                  : sectors_[sector_cursor_ % sectors_.size()];
            ++scouts_sent_;
            ++sector_cursor_;
            last_scout_tick_ = obs.tick;
            out.move({scout_cands.front()}, target.x, target.y);
            spend();
        }

        // =========================================================================================
        // PRIORITY 3: BARRACKS, LIGHT FACTORY, STARPORT DROPS, REPAIR PAD, UPGRADES & ESCORTED ENGINEERS
        // =========================================================================================

        // CHOAM Starport Parallel Bargain Air-Drops
        if (g_.use_starport == 1 && sp_count > 0 && !obs.starport_frigate_inbound && (hf_busy || obs.total_credits >= 750)) {
            if (best_sp_offer && obs.total_credits >= best_sp_offer->price && obs.starport_basket_total < 6 && budget >= 2) {
                const int room = 6 - obs.starport_basket_total;
                const int afford = std::max(1, obs.total_credits / std::max(1, best_sp_offer->price));
                const int max_b = std::max(1, budget - 1);  // Reserve 1 EPM for starport_purchase()!
                const int want_n = std::clamp(std::min({room, best_sp_offer->stock, afford, max_b}), 1, 3);
                out.starport_pick(best_sp_offer->type, want_n);
                spend_n(want_n);
            }
            if ((obs.starport_basket_total >= 1 ||
                 (best_sp_offer && obs.total_credits >= best_sp_offer->price && budget >= 1)) && can_act()) {
                out.starport_purchase();
                spend();
            }
        }

        // Barracks Rocket Troopers & Escorted Combat Engineers (strictly held at hold_inf before HF1!)
        const bool pre_hf1 = (ref_count < 2 || hf_count == 0);
        const bool hold_inf_for_hf1 = (pre_hf1 && inf_count >= g_.hold_inf && enemies_in_base == 0 && obs.total_credits < 750);
        const bool hold_inf_for_sp = (starport_saving_for_bargain && inf_count >= 14 && enemies_in_base == 0);
        if (bar_count > 0 && obs.total_credits >= 50 && !hold_inf_for_hf1 && !hold_inf_for_sp &&
            (!active_battle || budget >= 2 || hf_count == 0) && can_act()) {
            const bool bar_busy = is_unit_queued(inf_t) || is_unit_queued(trooper_t) ||
                                  is_unit_queued(sard_t) || is_unit_queued(gren_t) || is_unit_queued(eng_t);
            const bool cash_ok = (hf_count == 0) || hf_busy || (obs.total_credits >= 400);
            if (!bar_busy && cash_ok) {
                const int bonus = (obs.total_credits >= 900) ? 18 : (fast_expansion_mode ? 6 : 0);
                const int cap = ((hf_count > 0) ? g_.mid_inf : g_.early_inf) + bonus;
                int u = -1;
                if (g_.use_eng == 1 && eng_t >= 0 && engineers < 2 && heavy_tank_count >= 4 && !assault_ids.empty() &&
                    (!enemy_bases_.empty() || real_enemy_bldg_count > 0) && obs.total_credits >= 450) {
                    u = eng_t;
                } else if (inf_count < cap) {
                    if (sard_t >= 0) u = sard_t;
                    else if (hf_count == 0 && inf_t >= 0) u = inf_t;  // Fast cheap 50-cr anti-infantry screen pre-HF1!
                    else if (trooper_t >= 0 && (heavy_tank_count >= 2 || inf_count % 2 == 1)) u = trooper_t;
                    else if (gren_t >= 0 && (inf_count % 3 == 2)) u = gren_t;
                    else if (inf_t >= 0) u = inf_t;
                    else if (trooper_t >= 0) u = trooper_t;
                }
                if (u >= 0) {
                    out.train_unit(u, 1);
                    spend();
                }
            }
        }

        // Light Factory Fast Flankers / Tempo Quads
        if (lf_count > 0 && (hf_count == 0 || hf_busy) && !starport_saving_for_bargain && obs.total_credits >= 40 && can_act()) {
            const bool lf_busy = is_unit_queued(trike_t) || is_unit_queued(raider_t) ||
                                 is_unit_queued(stealth_t) || is_unit_queued(quad_t);
            const int lf_cap = fast_expansion_mode ? 18 : 6;
            if (!lf_busy && light_veh_count < lf_cap) {
                const int lfu = (stealth_t >= 0) ? stealth_t : ((quad_t >= 0) ? quad_t : ((raider_t >= 0) ? raider_t : trike_t));
                if (lfu >= 0) {
                    out.train_unit(lfu, 1);
                    spend();
                }
            }
        }

        // Upgrades (DoIconBuild runs upgrades AFTER buildings & units -> upgrade Bar L1 once HF1 is up so pre-HF1 pumps fast Light Inf!)
        if (obs.upgrading_group < 0 && cy_count > 0 && obs.total_credits >= 60 && can_act()) {
            const bool allow_bar_upg = (hf_count >= 1 && bar_count >= 1) || (under_pressure && ref_count >= 2);
            for (const auto& ug : obs.upgradeable_bldgs) {
                const bool want_bar_upg = name_has(ug.name, "BARRACKS") && ug.level < 1 && allow_bar_upg;
                const bool want_hf_upg = name_has(ug.name, "HEAVY") && hf_count >= 1 && heavy_tank_count >= 1;
                const bool want_lf_upg = name_has(ug.name, "LIGHT") && lf_count >= 1 && (fast_expansion_mode || phase2_tech_ok);
                const bool want_cy_upg = name_has(ug.name, "CONSTRUCTION") && phase2_tech_ok;
                const bool want_ht_upg = name_has(ug.name, "HIGH_TECH") && ht_count >= 1 && phase2_tech_ok;
                if (want_bar_upg || want_hf_upg || want_lf_upg || want_cy_upg || want_ht_upg) {
                    out.upgrade_building(ug.type);
                    spend();
                    break;
                }
            }
        }

        // Repair Pad Dispatch + Carryalls + Idle Harvester Re-Dispatch
        if (!wounded_vehicles.empty() && pad_count > 0 && obs.tick >= last_repair_tick_ + 100 && can_act()) {
            out.repair_units(wounded_vehicles, primary_pad_id);
            spend();
            last_repair_tick_ = obs.tick;
        }
        const int desired_carry = (ref_count >= 3 && pad_count > 0) ? 2 : 1;
        if (carry_t >= 0 && ht_count > 0 && phase2_tech_ok && carryalls < desired_carry &&
            !is_unit_queued(carry_t) && (hf_busy || obs.total_credits >= 700) && can_act()) {
            out.train_unit(carry_t, 1);
            spend();
        }
        if (!idle_harv_ids.empty() && obs.tick >= last_harv_dispatch_tick_ + 150 && can_act()) {
            if (!obs.known_spice.empty()) {
                const BotSpiceCluster* best_sp = nullptr;
                int best_sp_sc = -1000000;
                for (const auto& sp : obs.known_spice) {
                    bool enemy_camped = false;
                    for (const auto& eu : obs.enemy_units) {
                        if (eu.side != 7 && eu.behavior != 1 && eu.behavior != 2 &&
                            manhattan(sp.x, sp.y, eu.x, eu.y) <= 10) {
                            enemy_camped = true;
                            break;
                        }
                    }
                    if (enemy_camped) continue;
                    const int d = manhattan(obs.base_x, obs.base_y, sp.x, sp.y);
                    const int sc = std::min(sp.richness, 4000) - d * 18;
                    if (sc > best_sp_sc) { best_sp_sc = sc; best_sp = &sp; }
                }
                if (best_sp) {
                    out.move(idle_harv_ids, best_sp->x, best_sp->y);
                    spend();
                    last_harv_dispatch_tick_ = obs.tick;
                }
            }
        }

        // Escorted Combat Engineers: trail 3 tiles behind vanguard ONLY when enemy bases remain, capture CY / HF / Refinery / Starport!
        if (!eng_units.empty() && !assault_ids.empty() && !cleanup_phase &&
            (real_enemy_bldg_count > 0 || !enemy_bases_.empty()) &&
            obs.tick >= last_cap_tick_ + 225 && can_act()) {
            std::vector<int> ready_eng;
            for (const auto* e : eng_units) {
                if (e->is_idle() || manhattan(e->x, e->y, lead_x, lead_y) > 12) ready_eng.push_back(e->id);
            }
            const BotBldgInfo* cap = nullptr;
            int best_cs = 1 << 20;
            for (const auto& eb : obs.enemy_bldgs) {
                if (eb.behavior != 2 && eb.behavior != 8 && eb.behavior != 4 && eb.behavior != 13 &&
                    eb.behavior != 17 && eb.behavior != 18 && eb.behavior != 19) continue;
                const int d = manhattan(lead_x, lead_y, eb.x, eb.y);
                const int sc = d * 3 + (eb.behavior == 2 ? 0 : (eb.behavior == 8 ? 4 : 8));
                if (d <= 12 && sc < best_cs) { best_cs = sc; cap = &eb; }
            }
            if (cap) {
                std::vector<int> all_eng;
                for (const auto* e : eng_units) all_eng.push_back(e->id);
                out.attack_building(all_eng, cap->id);
                spend();
                last_cap_tick_ = obs.tick;
            } else if (!ready_eng.empty()) {
                const int dx = obs.base_x - lead_x;
                const int dy = obs.base_y - lead_y;
                const int dlen = std::max(1, std::abs(dx) + std::abs(dy));
                const int ex = std::clamp(lead_x + (dx * 3) / dlen, 3, obs.map_w - 4);
                const int ey = std::clamp(lead_y + (dy * 3) / dlen, 3, obs.map_h - 4);
                out.move(ready_eng, ex, ey);
                spend();
                last_cap_tick_ = obs.tick;
            }
        }

        // Superweapons & Saboteurs
        if (obs.total_credits >= 10 && can_act()) {
            for (const auto& au : obs.avail_units) {
                if (au.cost == 0 && is_special_beh(au.behavior) && !is_unit_queued(au.type)) {
                    out.train_unit(au.type, 1);
                    spend();
                    break;
                }
            }
        }
        if (can_act()) {
            for (const auto& q : obs.unit_queues) {
                if (!q.ready) continue;
                for (const auto& au : obs.avail_units) {
                    if (au.type != q.type || !is_special_beh(au.behavior)) continue;
                    int sx = obs.base_x, sy = obs.base_y;
                    bool have_tgt = false;
                    if (const auto* eb = pick_enemy_bldg(obs.base_x, obs.base_y)) {
                        sx = eb->x; sy = eb->y; have_tgt = true;
                    } else if (!enemy_bases_.empty()) {
                        sx = enemy_bases_.front().coord.x; sy = enemy_bases_.front().coord.y; have_tgt = true;
                    }
                    if (au.behavior == 4 || have_tgt) {
                        out.special_weapon(au.behavior, sx, sy);
                        spend();
                        break;
                    }
                }
                if (!can_act()) break;
            }
        }
        if (!sab_units.empty() && real_enemy_bldg_count > 0 && can_act()) {
            if (const auto* eb = pick_enemy_bldg(sab_units.front()->x, sab_units.front()->y)) {
                for (const auto* s : sab_units) {
                    if (s->is_idle()) {
                        if (budget >= 2) { out.deploy(s->id); spend(); }
                        if (can_act()) { out.attack_building({s->id}, eb->id); spend(); }
                        break;
                    }
                }
            }
        }

        if (!active_battle && staging_far_idle.size() >= 4 && closest_invader == nullptr &&
            obs.tick >= last_rally_tick_ + 175 && budget >= 2) {
            out.move(staging_far_idle, stage_x, stage_y);
            spend();
            last_rally_tick_ = obs.tick;
        }

        if (obs.total_credits >= 250 && can_act()) {
            for (const auto& b : obs.own_bldgs) {
                if (b.repairing || b.max_hp <= 0) continue;
                const bool is_wind = name_has(b.name, "WIND");
                if ((is_wind && b.hp * 100 < b.max_hp * 85) ||
                    ((b.behavior == 2 || b.behavior == 4 || b.behavior == 8 || b.behavior == 16 || b.behavior == 13) &&
                     b.hp * 100 < b.max_hp * 65)) {
                    out.repair_building(b.id);
                    spend();
                    break;
                }
            }
        }
    }

private:
    struct EnemyBaseMem {
        BotCoord coord{};
        uint8_t side = 0;
        uint32_t last_seen_tick = 0;
        uint32_t probe_since_tick = 0;
    };
    struct StallEntry {
        int last_pct = -1;
        uint32_t since_tick = 0;
    };

    struct Genome {
        int bar_before_ref1 = 0; // 0=Fast Ref1 -> Bar1 -> Ref2 -> HF1 (~t=5,300 HF1!)
        int bar_cap = 2;
        int sm_tur = 0;
        int tur_multi = 2;
        int early_inf = 26;
        int mid_inf = 26;
        int hold_inf = 12;       // 12 * 50cr = 600cr Light Inf screen + fast Ref1/Ref2 -> instant HF1!
        int siege_mod = 2;       // 1:1 Combat Tank + Siege Tank splash fist!
        int wave_1v1 = 40;       // Match/exceed enemy 45-unit staging ball with superior Armor + Siege ratio!
        int arm_1v1 = 12;        // >= 12 Heavy Tanks in 1v1 main wave (or Counter-Punch at 16u/4arm!)
        int wave_multi = 46;     // 46-unit Juggernaut Fist in 1v2 / FFA vs Strong AI
        int arm_multi = 15;      // >= 15 Heavy Tanks in 1v2 / FFA
        int blitz_units = 12;    // 12-unit continuous blitz when fast_exp_latched_ at t=7,500 (vs 1v1 & 1v3 classic!)
        int platoon_sz = 5;
        int guard_1v1 = 2;
        int guard_multi = 6;
        int ref3_arm = 4;        // Pump 4 Tanks first before Ref3 in Heavy War Mode!
        int hf2_arm = 6;         // Pump 6 Tanks before HF2 in Heavy War Mode!
        int dist_w = 12;
        int harv_prio = 74;
        int tech_cash = 650;     // Surplus-only Phase-2 Starport/Repair Pad tech!
        int use_starport = 1;
        int use_repair = 1;
        int use_eng = 1;
    } g_;

    uint8_t side_ = 0;
    uint8_t house_ = 0;
    int map_w_ = 64;
    int map_h_ = 64;
    std::vector<EnemyBaseMem> enemy_bases_;
    std::set<uint8_t> seen_enemy_sides_;
    std::map<uint8_t, int> max_side_combat_seen_;
    std::map<uint8_t, int> early_side_combat_seen_;
    std::set<int> assault_set_;
    std::map<int, StallEntry> unit_stall_;
    std::vector<BotCoord> sectors_;
    bool sectors_sorted_ = false;
    size_t sector_cursor_ = 0;
    BotCoord sweep_wing_target_[3];
    uint32_t sweep_wing_tick_[3]{};

    int ready_stuck_turns_ = 0;
    int blocked_bldg_type_ = -1;
    uint32_t blocked_until_tick_ = 0;

    int focus_enemy_side_ = -1;
    bool focus_had_base_ = false;
    BotCoord focus_last_coord_{};
    uint32_t focus_last_tick_ = 0;
    int focus_sweep_idx_ = 0;
    bool saw_heavy_enemy_ = false;
    bool fast_exp_latched_ = false;
    bool ever_saw_enemy_bldg_ = false;
    uint32_t last_enemy_army_tick_ = 0;
    int corner_probe_idx_ = 0;
    int peak_recent_invaders_ = 0;
    uint32_t peak_invader_tick_ = 0;
    uint32_t under_pressure_until_ = 0;
    uint32_t last_harv_dispatch_tick_ = 0;
    bool need_conc_bridge_ = false;

    BotCoord ally_focus_coord_{};
    uint32_t ally_focus_until_ = 0;

    size_t scouts_sent_ = 0;
    uint32_t last_scout_tick_ = 0;
    int last_eng_id_ = -1;
    uint32_t last_eng_tick_ = 0;
    uint32_t last_cap_tick_ = 0;
    int last_def_target_id_ = -1;
    uint32_t last_def_tick_ = 0;
    int last_fist_target_id_ = -1;
    uint32_t last_fist_tick_ = 0;
    int last_sonic_target_id_ = -1;
    uint32_t last_sonic_tick_ = 0;
    uint32_t last_rally_tick_ = 0;
    uint32_t last_sweep_tick_ = 0;
    uint32_t last_unjam_tick_ = 0;
    uint32_t last_repair_tick_ = 0;
    uint32_t last_help_sig_tick_ = 0;
    uint32_t last_atk_sig_tick_ = 0;
};

D2K_REGISTER_LEAGUE_BOT("s3_v4_gemini", GeminiS3V4Bot);

}  // namespace
}  // namespace ai_league
}  // namespace d2k
