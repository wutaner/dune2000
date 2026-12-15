#pragma once

// Shared by the --self-test suites and the --perf-bench / --ai-bench / --mp-solo-pace runs.

#include "assets/font.h"
#include "assets/templates.h"
#include "assets/vqa.h"
#include "game/hud_layout.h"
#include "game/orig_ai.h"
#include "game/orig_air.h"
#include "game/orig_building.h"
#include "game/orig_combat.h"
#include "game/orig_move.h"
#include "game/orig_orders.h"
#include "game/orig_input.h"
#include "game/modern_input.h"
#include "game/orig_render.h"
#include "game/orig_production.h"
#include "game/orig_path.h"
#include "game/orig_states.h"
#include "game/renderer.h"
#include "game/save_load.h"
#include "game/ui_screens.h"
#include "game/world.h"
#include "game/orig_events.h"
#include "platform/audio.h"
#include "platform/net_multiplayer.h"
#include "platform/video.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <functional>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "app/app_util.h"

namespace d2k_selftest {

using d2k::app::center_camera_on_base;

using CheckFn = std::function<void(bool, const char*)>;

// Aircraft are units with +0x08 & 0x40 since roadmap 6c (orig_air.cpp). Counts those still in a side
// list (alive, or flying on in state 0x11); beh < 0 = any behaviour.
inline int air_count(const d2k::GameWorld& w, int beh = -1, const d2k::GameData* gd = nullptr) {
    int n = 0;
    for (const auto& u : w.mission.units) {
        if ((u.uflags & 0x40u) == 0) continue;
        if (!(u.alive || d2k::origcombat::is_dying(u))) continue;
        if (beh >= 0 && gd && (u.type >= gd->units.size() || gd->units[u.type].behavior != beh)) continue;
        ++n;
    }
    return n;
}
inline const d2k::UnitEntity* first_air(const d2k::GameWorld& w, int beh, const d2k::GameData& gd) {
    for (const auto& u : w.mission.units) {
        if ((u.uflags & 0x40u) == 0 || !(u.alive || d2k::origcombat::is_dying(u))) continue;
        if (beh >= 0 && (u.type >= gd.units.size() || gd.units[u.type].behavior != beh)) continue;
        return &u;
    }
    return nullptr;
}

// Original MCV deploy: ProcessOrder only enters state 0x1e (0x457810.c:615-620); UpdateUnit state 0x1e
// finishes the step, turns the hull to 0x1d and only then places the construction yard (disasm
// 0x49b156-0x49b2fc). Tests that need the yard step the world until the selected MCVs have left 0x1e.
// Test helper: run the queued order nodes now (the 2-tick single-player latency of 0x45b9b0 skipped), so the
// tests written against the state an order produces keep their timing. The latency itself is tested apart.
inline void flush_orders(d2k::GameWorld& w, const d2k::GameData& gd, d2k::AudioEngine* audio = nullptr) {
    std::vector<d2k::SimOrder> q;
    q.swap(w.pending_orders);
    for (const auto& o : q) w.apply_order(o, gd, audio);
}
inline bool now_b(d2k::GameWorld& w, const d2k::GameData& gd, bool r) {
    flush_orders(w, gd);
    return r;
}

// Test helper: the general unit slot (CSide +0x26530) holding `type`, else the first free one (the slot
// Pick 0x455510.c:54-62 would take).
inline int test_slot(const d2k::GameWorld& w, uint8_t side, int type) {
    const auto& qs = w.economy[side & 7u].unit_queues;
    for (size_t k = 0; k < qs.size(); ++k) if (qs[k].building_type == type) return static_cast<int>(k);
    for (size_t k = 0; k < qs.size(); ++k) if (qs[k].building_type == -1) return static_cast<int>(k);
    return 0;
}

// Test helper: a done special-weapon slot (what DoIconBuild leaves when it finishes; order 0x30 consumes it).
inline void charge_special(d2k::GameWorld& w, uint8_t side, int unit_type, const d2k::GameData& gd) {
    (void)gd;
    auto& q = w.economy[side & 7u].unit_queues[static_cast<size_t>(test_slot(w, side, unit_type))];
    q = d2k::ProductionQueue{};
    q.building_type = unit_type;
    q.progress = d2k::GameWorld::kBuildMaxProgress;
}

inline bool deploy_mcv_and_wait(d2k::GameWorld& w, const d2k::GameData& gd, int max_ticks = 200) {
    std::vector<int> ids;
    for (const auto& u : w.mission.units) {
        if (u.alive && u.selected && u.type < gd.units.size() && gd.units[u.type].behavior == 6) ids.push_back(u.id);
    }
    if (!now_b(w, gd, w.deploy_selected_mcv(gd, nullptr))) return false;
    for (int t = 0; t < max_ticks; ++t) {
        bool pending = false;
        for (int id : ids) {
            const auto* u = w.find_unit(id);
            if (u && u->alive && u->st == d2k::OrigState::DeployMCV) pending = true;
        }
        if (!pending) break;
        w.step(gd, nullptr);
    }
    return true;
}

// Synthetic OrigPathMap: one unit (handle ignored), flags per tile, 8x8 side relation.

// ---- AI vs AI bench (roadmap 8a): two AI sides on a multiplayer map, economy metrics and the sync CRC ----
struct AiBenchSide {
    int harvested = 0, cash = 0, buildings = 0, units = 0, harvesters = 0, units_built = 0, bldgs_built = 0;
    // roadmap 8b combat metrics: units lost, buildings lost, enemy units / buildings killed, attack waves
    // (DoAttackBuildings 0x41c920 timer +0xf18 restarts), task groups active at the end
    int casualties = 0, bldgs_lost = 0, kills = 0, bldg_kills = 0, waves = 0, groups = 0;
};
struct AiBenchResult {
    bool ok = false;
    uint32_t crc = 0;
    int ai_orders = 0;            // AI nodes executed (side 0/1 orders through the queue)
    int max_idle_stretch = 0;     // longest run of ticks with no AI order
    int ticks_run = 0;
    std::array<AiBenchSide, 2> side{};
};
AiBenchResult run_ai_bench(const std::string& data_dir, const d2k::GameData& gd, int ticks, uint32_t seed,
                           const char* map = "2PLAY1");
void print_ai_bench(const char* tag, const AiBenchResult& r, int ticks);
int run_perf_bench(const std::string& data_dir, const d2k::GameData& gd, int ticks);
int run_mp_solo_pace(const std::string& data_dir, const d2k::GameData& gd, int seconds);

// Per-module tests of the ported original code (src/game/orig_*)
void run_orig_path_self_tests(const CheckFn& check, const d2k::GameData& gd);
void run_orig_map_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd);
void run_orig_combat_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd);
void run_orig_move_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd);
void run_orig_air_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd);
void run_orig_building_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd);
void run_orig_states_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd);
void run_orig_ai_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd);
void run_orig_ai_military_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd);
void run_orig_orders_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd);
void run_orig_render_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd);
void run_orig_input_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd);
void run_orig_production_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd);
void run_orig_events_9b_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd);
void run_orig_events_9c_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd);
void run_orig_events_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd);

// The older end-to-end suites, in the order --self-test runs them
// Data tables, audio decode, HUD layout, A1V1 / skirmish basics, save/load, UI assets (tests 1-11)
void run_suite_basics(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd);
// Modules 1-6 (tests 27-33b)
void run_suite_modules_1_6(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd);
// Modules 7-13 (tests 34-40)
void run_suite_modules_7_13(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd);
// Modules D1-D7 (tests 41-47)
void run_suite_modules_d(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd);
// Phase 4A-4F: occupancy, lockstep relay, HiDPI / co-op, starport, crates, choke points
void run_suite_phase4(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd, bool only_phase4);
// Roadmap 12: sound system, music filter, scoring, statistics, saved options
void run_suite_sound_score(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd);
// Phase 4G and later fixes (guard / idle, LAN, hotkeys, crates, battle chain, Phase E)
void run_suite_late(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd);

// Damaged / hostile input: save files and network orders
void run_team_arena_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd);
void run_robustness_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd);
void run_ai_bridge_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd);
void run_builtin_ai_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd);
void run_relay_core_tests(const CheckFn& check);

int run_self_tests(const std::string& data_dir, const d2k::GameData& gd);

}  // namespace d2k_selftest
