#include "selftest/test_common.h"

namespace d2k_selftest {

int run_self_tests(const std::string& data_dir, const d2k::GameData& gd) {
    int failures = 0;
    auto check = [&](bool cond, const char* name) {
        if (cond) {
            std::printf("[PASS] %s\n", name);
        } else {
            std::fprintf(stderr, "[FAIL] %s\n", name);
            ++failures;
        }
    };

    if (std::getenv("D2K_ONLY_ROBUSTNESS") != nullptr) {
        run_robustness_self_tests(check, data_dir, gd);
        run_ai_bridge_self_tests(check, data_dir, gd);
        run_builtin_ai_self_tests(check, data_dir, gd);
        run_team_arena_self_tests(check, data_dir, gd);
        return failures == 0 ? 0 : 1;
    }
    if (std::getenv("D2K_ONLY_ORIG_9B") != nullptr) {
        run_orig_events_9b_self_tests(check, data_dir, gd);
        return failures == 0 ? 0 : 1;
    }
    if (std::getenv("D2K_ONLY_ORIG_9C") != nullptr) {
        run_orig_events_9c_self_tests(check, data_dir, gd);
        return failures == 0 ? 0 : 1;
    }
    if (std::getenv("D2K_ONLY_ORIG_EVENTS") != nullptr) {
        run_orig_events_self_tests(check, data_dir, gd);
        run_orig_events_9b_self_tests(check, data_dir, gd);
        run_orig_events_9c_self_tests(check, data_dir, gd);
        return failures == 0 ? 0 : 1;
    }
    run_orig_path_self_tests(check, gd);
    if (std::getenv("D2K_ONLY_ORIG_PATH") != nullptr) return failures == 0 ? 0 : 1;
    run_orig_map_self_tests(check, data_dir, gd);
    if (std::getenv("D2K_ONLY_ORIG_MAP") != nullptr) return failures == 0 ? 0 : 1;
    run_orig_move_self_tests(check, data_dir, gd);
    run_orig_combat_self_tests(check, data_dir, gd);
    run_orig_states_self_tests(check, data_dir, gd);
    run_orig_orders_self_tests(check, data_dir, gd);
    run_orig_air_self_tests(check, data_dir, gd);
    run_orig_building_self_tests(check, data_dir, gd);
    run_orig_ai_self_tests(check, data_dir, gd);
    run_orig_ai_military_self_tests(check, data_dir, gd);
    run_orig_events_self_tests(check, data_dir, gd);
    run_orig_events_9b_self_tests(check, data_dir, gd);
    run_orig_events_9c_self_tests(check, data_dir, gd);
    run_orig_production_self_tests(check, data_dir, gd);
    run_orig_input_self_tests(check, data_dir, gd);
    if (std::getenv("D2K_ONLY_ORIG_INPUT") != nullptr) return failures == 0 ? 0 : 1;
    run_orig_render_self_tests(check, data_dir, gd);
    if (std::getenv("D2K_ONLY_ORIG_RENDER") != nullptr) return failures == 0 ? 0 : 1;
    if (std::getenv("D2K_ONLY_ORIG_PROD") != nullptr) return failures == 0 ? 0 : 1;
    if (std::getenv("D2K_ONLY_ORIG_MOVE") != nullptr) return failures == 0 ? 0 : 1;

    const bool only_phase4 = (std::getenv("D2K_ONLY_PHASE4B") != nullptr);
    if (!only_phase4) {
        run_suite_basics(check, data_dir, gd);
        run_suite_modules_1_6(check, data_dir, gd);
        run_suite_modules_7_13(check, data_dir, gd);
        run_suite_modules_d(check, data_dir, gd);
    }
    run_suite_phase4(check, data_dir, gd, only_phase4);
    run_suite_sound_score(check, data_dir, gd);
    run_suite_late(check, data_dir, gd);
    run_robustness_self_tests(check, data_dir, gd);
    run_ai_bridge_self_tests(check, data_dir, gd);
    run_builtin_ai_self_tests(check, data_dir, gd);
    run_team_arena_self_tests(check, data_dir, gd);


    std::printf("Self-tests finished: %d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}

}  // namespace d2k_selftest
