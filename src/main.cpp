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

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include "ai_league/arena.h"
#include "ai_league/team_arena.h"
#include <charconv>
#include <string_view>
#include "app/ai_bridge.h"
#include "app/app_util.h"
#include "app/screen_dump.h"
#include "selftest/test_common.h"

using namespace d2k::app;
using d2k_selftest::run_self_tests;
using d2k_selftest::run_perf_bench;
using d2k_selftest::run_mp_solo_pace;
using d2k_selftest::run_ai_bench;
using d2k_selftest::print_ai_bench;
using d2k_selftest::AiBenchResult;
using d2k_selftest::flush_orders;


int main(int argc, char** argv) {





#ifdef _WIN32
    // Enable Windows 10/11 Per-Monitor V2 High-DPI awareness dynamically (clean of -Wcast-function-type)
    if (HMODULE user32 = ::GetModuleHandleA("user32.dll")) {
        using SetDpiCtxFn = BOOL(WINAPI*)(HANDLE);
        const void* raw_ctx = reinterpret_cast<const void*>(::GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
        SetDpiCtxFn fn = nullptr;
        std::memcpy(&fn, &raw_ctx, sizeof(fn));
        if (fn) {
            fn(reinterpret_cast<HANDLE>(static_cast<intptr_t>(-4)));  // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
        } else {
            using SetDpiAwareFn = BOOL(WINAPI*)(void);
            const void* raw_aw = reinterpret_cast<const void*>(::GetProcAddress(user32, "SetProcessDPIAware"));
            SetDpiAwareFn fn2 = nullptr;
            std::memcpy(&fn2, &raw_aw, sizeof(fn2));
            if (fn2) fn2();
        }
    }
#endif
    std::string explicit_data_dir;
    std::string mission_code = "A1V1";
    bool explicit_mission = false;
    bool explicit_skirmish = false;
    bool explicit_res = false;
    bool explicit_windowed = false;
    std::string dump_ppm;
    std::string dump_screen;
    int sim_ticks = 0;
    int perf_bench_ticks = 0;
    int mp_solo_pace_secs = 0;
    int ai_bench_ticks = 0;   // --ai-bench N: AI vs AI economy metrics (roadmap 8a)
    bool self_test = false;
    bool demo_placement = false;
    bool start_fullscreen = true;  // Classic Dune 2000 default: launch directly in Fullscreen
    bool cli_lan = false;          // -LAN (0x8ffa60 -> IPXLobby.uil)
    bool cli_wol = false;          // -WOL (0x5178a4 -> INetLog.uil)
    bool cli_skirmish_menu = false;// -Skirmish (0x9a0294 -> Skirmish.uil)
    bool spawn_mode = false;       // -Spawn / -SPAWN (0x8d2fe0 -> spawn.ini + stats.dmp)
    std::string spawn_ini_path = "spawn.ini";
    bool run_relay_daemon = false;
    uint16_t relay_daemon_port = d2k::kDefaultMpRelayPort;
    bool ai_listen_enabled = false;
    uint16_t ai_listen_port = 27910;
    std::string ai_sides_csv;
    bool ai_headless = false;
    bool cli_no_shroud = false;
    bool run_arena_mode = false;
    bool list_bots_mode = false;
    std::string dump_manual_path;
    d2k::ai_league::ArenaOptions arena_opts{};

    d2k::ai_league::TeamOptions teams;
    const auto has_flag = [&](std::string_view flag) {
        return std::find(argv + 1, argv + argc, flag) != argv + argc;
    };
    const bool season3 = has_flag("--season3");
    if (season3) {
        for (auto incompatible : {"--season2", "--bot0", "--bot1", "--evolve",
                                  "--bot0-params", "--bot1-params", "--interval",
                                  "--max-actions", "--action-window"}) {
            if (has_flag(incompatible)) {
                std::fprintf(stderr, "--season3 does not accept %s\n", incompatible);
                return 2;
            }
        }
        run_arena_mode = true;
        arena_opts.maps = {has_flag("--ffa") ? "8PLAY1" : "4PLAY1"};
        arena_opts.games = 48;
        arena_opts.max_ticks = 180000;
    }

    int res_w = 1280;
    int res_h = 720;

    auto iequals = [](const char* a, const char* b) {
        if (!a || !b) return false;
        while (*a && *b) {
            if (std::tolower(static_cast<unsigned char>(*a)) != std::tolower(static_cast<unsigned char>(*b))) return false;
            ++a; ++b;
        }
        return *a == '\0' && *b == '\0';
    };

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--data") == 0 && i + 1 < argc) {
            explicit_data_dir = argv[++i];
        } else if (std::strcmp(argv[i], "--mission") == 0 && i + 1 < argc) {
            mission_code = argv[++i];
            explicit_mission = true;
        } else if (std::strcmp(argv[i], "--skirmish") == 0 && i + 1 < argc) {
            mission_code = argv[++i];
            explicit_skirmish = true;
        } else if (iequals(argv[i], "-LAN") || iequals(argv[i], "--lan")) {
            cli_lan = true;
        } else if (iequals(argv[i], "-WOL") || iequals(argv[i], "--wol")) {
            cli_wol = true;
        } else if (iequals(argv[i], "-Skirmish")) {
            cli_skirmish_menu = true;
        } else if (iequals(argv[i], "-Spawn") || iequals(argv[i], "--spawn")) {
            spawn_mode = true;
            if (i + 1 < argc && argv[i + 1][0] != '-') {
                spawn_ini_path = argv[++i];
            }
        } else if (iequals(argv[i], "--relay-server")) {
            run_relay_daemon = true;
            if (i + 1 < argc && argv[i + 1][0] != '-') {
                const int p = std::atoi(argv[++i]);
                if (p > 0 && p <= 65535) relay_daemon_port = static_cast<uint16_t>(p);
            }
        } else if (iequals(argv[i], "-g")) {
            // 0x5178a8 compatibility no-op
        } else if (std::strcmp(argv[i], "--windowed") == 0) {
            start_fullscreen = false;
            explicit_windowed = true;
        } else if (std::strcmp(argv[i], "--dump-ppm") == 0 && i + 1 < argc) {
            dump_ppm = argv[++i];
        } else if (std::strcmp(argv[i], "--dump-screen") == 0 && i + 1 < argc) {
            dump_screen = argv[++i];
        } else if (std::strcmp(argv[i], "--perf-bench") == 0 && i + 1 < argc) {
            perf_bench_ticks = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--mp-solo-pace") == 0 && i + 1 < argc) {
            mp_solo_pace_secs = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--ai-bench") == 0 && i + 1 < argc) {
            ai_bench_ticks = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--sim-ticks") == 0 && i + 1 < argc) {
            sim_ticks = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--res") == 0 && i + 1 < argc) {
            int w = 0, h = 0;
            if (std::sscanf(argv[++i], "%dx%d", &w, &h) == 2 && w >= 640 && h >= 400 &&
                w <= d2k::kMaxGameResW && h <= d2k::kMaxGameResH) {
                res_w = w;
                res_h = h;
                explicit_res = true;
            }
        } else if (std::strcmp(argv[i], "--self-test") == 0) {
            self_test = true;
        } else if (std::strcmp(argv[i], "--demo-placement") == 0) {
            demo_placement = true;
        } else if (std::strcmp(argv[i], "--ai-listen") == 0) {
            ai_listen_enabled = true;
            if (i + 1 < argc && argv[i + 1][0] != '-') {
                const int p = std::atoi(argv[++i]);
                if (p >= 0 && p <= 65535) ai_listen_port = static_cast<uint16_t>(p);
            }
        } else if (std::strcmp(argv[i], "--ai-sides") == 0 && i + 1 < argc) {
            ai_sides_csv = argv[++i];
        } else if (std::strcmp(argv[i], "--ai-headless") == 0) {
            ai_headless = true;
            ai_listen_enabled = true;
        } else if (std::strcmp(argv[i], "--no-shroud") == 0) {
            cli_no_shroud = true;
        } else if (std::strcmp(argv[i], "--arena") == 0) {
            run_arena_mode = true;
        } else if (std::strcmp(argv[i], "--list-bots") == 0) {
            list_bots_mode = true;
        } else if (std::strcmp(argv[i], "--dump-manual") == 0 && i + 1 < argc) {
            dump_manual_path = argv[++i];
        } else if (std::strcmp(argv[i], "--ffa") == 0) {
            if (!season3 || ++i >= argc || has_flag("--team0") || has_flag("--team1")) {
                std::fprintf(stderr, "--ffa requires --season3 and a standalone comma-separated roster\n");
                return 2;
            }
            teams.ffa_roster = argv[i];
        } else if (std::strcmp(argv[i], "--team0") == 0 || std::strcmp(argv[i], "--team1") == 0) {
            const int team = argv[i][6] - '0';
            if (!season3 || i + 1 >= argc) return 2;
            teams.rosters[team] = argv[++i];
        } else if (std::strcmp(argv[i], "--signals-off") == 0) {
            if (!season3) return 2;
            teams.signals = false;
        } else if (std::strcmp(argv[i], "--seed") == 0) {
            if (++i >= argc) return 2;
            const std::string_view arg(argv[i]);
            const auto [end, ec] = std::from_chars(arg.data(), arg.data() + arg.size(), arena_opts.base_seed);
            if (ec != std::errc{} || end != arg.data() + arg.size() || !arena_opts.base_seed) {
                std::fprintf(stderr, "--seed requires a positive 32-bit integer\n");
                return 2;
            }
        } else if (std::strcmp(argv[i], "--bot0") == 0 && i + 1 < argc) {
            arena_opts.bot0 = argv[++i];
        } else if (std::strcmp(argv[i], "--bot1") == 0 && i + 1 < argc) {
            arena_opts.bot1 = argv[++i];
        } else if (std::strcmp(argv[i], "--maps") == 0 && i + 1 < argc) {
            arena_opts.maps.clear();
            std::string csv = argv[++i];
            size_t p = 0;
            while (p < csv.size()) {
                size_t c = csv.find(',', p);
                std::string tok = csv.substr(p, c == std::string::npos ? std::string::npos : c - p);
                if (!tok.empty()) arena_opts.maps.push_back(tok);
                if (c == std::string::npos) break;
                p = c + 1;
            }
        } else if (std::strcmp(argv[i], "--games") == 0 && i + 1 < argc) {
            arena_opts.games = std::max(1, std::atoi(argv[++i]));
        } else if (std::strcmp(argv[i], "--threads") == 0 && i + 1 < argc) {
            arena_opts.threads = std::max(0, std::atoi(argv[++i]));
        } else if (std::strcmp(argv[i], "--max-ticks") == 0 && i + 1 < argc) {
            arena_opts.max_ticks = std::max(1000, std::atoi(argv[++i]));
        } else if (std::strcmp(argv[i], "--interval") == 0 && i + 1 < argc) {
            arena_opts.decision_interval = std::max(1, std::atoi(argv[++i]));
        } else if (std::strcmp(argv[i], "--max-actions") == 0 && i + 1 < argc) {
            arena_opts.max_actions_per_window = std::max(0, std::atoi(argv[++i]));
        } else if (std::strcmp(argv[i], "--action-window") == 0 && i + 1 < argc) {
            arena_opts.action_window_ticks = std::max(1, std::atoi(argv[++i]));
        } else if (std::strcmp(argv[i], "--season2") == 0) {
            arena_opts.maps = {"2PLAY1", "2PLAY2", "2PLAY4", "4PLAY1", "4PLAY2", "4PLAY5"};
            arena_opts.games = 48;
            arena_opts.max_ticks = 60000;
            arena_opts.decision_interval = 25;
            arena_opts.max_actions_per_window = 4;
            arena_opts.action_window_ticks = 125;
        } else if (std::strcmp(argv[i], "--bot0-params") == 0 && i + 1 < argc) {
            arena_opts.bot0_params = argv[++i];
        } else if (std::strcmp(argv[i], "--bot1-params") == 0 && i + 1 < argc) {
            arena_opts.bot1_params = argv[++i];
        } else if (std::strcmp(argv[i], "--evolve") == 0) {
            run_arena_mode = true;
            arena_opts.evolve_mode = true;
        } else if (std::strcmp(argv[i], "--evolve-gens") == 0 && i + 1 < argc) {
            arena_opts.evolve_gens = std::max(1, std::atoi(argv[++i]));
        } else if (std::strcmp(argv[i], "--evolve-pop") == 0 && i + 1 < argc) {
            arena_opts.evolve_pop = std::max(2, std::atoi(argv[++i]));
        } else if (std::strcmp(argv[i], "--evolve-games") == 0 && i + 1 < argc) {
            arena_opts.evolve_games = std::max(2, std::atoi(argv[++i]));
        } else if (std::strcmp(argv[i], "--verbose") == 0) {
            arena_opts.verbose = true;
        }
    }

    if (run_relay_daemon) {
        d2k::MultiplayerRelayServer srv;
        return srv.run_blocking_daemon(relay_daemon_port);
    }

#ifdef D2K_ENGINE_ONLY
    // Never interrupt recording, self-tests, servers or other command-line jobs with a dialog.
    auto selection = locate_engine_data(explicit_data_dir, argc == 1);
    if (selection.path.empty()) return selection.cancelled ? 0 : 1;
    const std::string& data_dir = selection.path;
#else
    const std::string data_dir = resolve_data_dir(explicit_data_dir);
#endif
    const std::string movies_dir = resolve_movies_dir(data_dir);
    if (!explicit_res) {
        read_ini_resolution((std::filesystem::path(data_dir).parent_path() / "dune2000.ini").string(), res_w, res_h);
    }

    d2k::GameData gd;
    if (!gd.load_all(data_dir)) {
        std::fprintf(stderr, "Failed to load Dune 2000 GameData from %s\n", data_dir.c_str());
#ifdef D2K_ENGINE_ONLY
        if (argc == 1) report_invalid_engine_data(selection);
#endif
        return 1;
    }
#ifdef D2K_ENGINE_ONLY
    if (selection.picked) remember_engine_data(selection.path);
#endif

    d2k::DuneFont font_small;
    d2k::DuneFont font_large;
    font_small.load(data_dir + "/FONT.FNT", data_dir + "/bin/FONT.BIN");
    font_large.load(data_dir + "/FONTCOL.FNT", data_dir + "/bin/FONT.BIN");
    font_large.load_palette(data_dir + "/FONTCOL.FPL");

    if (perf_bench_ticks > 0) return run_perf_bench(data_dir, gd, perf_bench_ticks);
    if (mp_solo_pace_secs > 0) return run_mp_solo_pace(data_dir, gd, mp_solo_pace_secs);
    if (ai_bench_ticks > 0) {
        for (uint32_t seed : {12345u, 777u}) {
            const AiBenchResult r = run_ai_bench(data_dir, gd, ai_bench_ticks, seed);
            print_ai_bench(seed == 12345u ? "seed12345" : "seed777", r, ai_bench_ticks);
        }
        return 0;
    }
    if (list_bots_mode) {
        std::printf("Registered C++ League Bots:\n  classic (original 1998 CAI)\n");
        for (const auto& id : d2k::ai_league::list_registered_bots()) {
            std::printf("  %s\n", id.c_str());
        }
        return 0;
    }
    if (!dump_manual_path.empty()) {
        if (!d2k::ai_league::dump_dune2000_manual(gd, dump_manual_path)) {
            std::fprintf(stderr, "Failed to write manual to %s\n", dump_manual_path.c_str());
            return 1;
        }
        std::printf("Wrote authoritative Dune 2000 manual to %s\n", dump_manual_path.c_str());
        return 0;
    }
    if (run_arena_mode) {
        if (season3) return d2k::ai_league::run_team_arena(data_dir, gd, arena_opts, teams);
        return d2k::ai_league::run_arena(data_dir, gd, arena_opts);
    }
    if (self_test) {
        return run_self_tests(data_dir, gd);
    }

    d2k::UiManager ui;
    ui.load_assets(data_dir, &gd);
    const std::string user_cfg_path = d2k::get_save_dir() + "/settings.cfg";
    if (dump_ppm.empty()) {
        int saved_w = res_w, saved_h = res_h;
        bool saved_fs = start_fullscreen;
        if (ui.load_user_config(user_cfg_path, saved_w, saved_h, saved_fs)) {
            if (!explicit_res) { res_w = saved_w; res_h = saved_h; }
            if (!explicit_windowed) start_fullscreen = saved_fs;
        }
    }
    ui.configured_res_w = res_w;
    ui.configured_res_h = res_h;

    d2k::LockstepSession mp_session;
    ui.mp_session = &mp_session;

    d2k::GameWorld world;
    ui.active_world = &world;
    ui.active_gd = &gd;
    bool world_loaded = false;
    bool last_was_skirmish = false;
    std::string last_code = mission_code;
    d2k::SkirmishConfig last_skirmish_cfg;
    d2k::SpawnIniConfig active_spawn_cfg{};
    std::string stats_dmp_out_path = "stats.dmp";

    if (spawn_mode) {
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path sp_path(spawn_ini_path);
        if (!fs::exists(sp_path, ec)) {
            const fs::path alt = fs::path(data_dir).parent_path() / "spawn.ini";
            if (fs::exists(alt, ec)) sp_path = alt;
        }
        stats_dmp_out_path = (sp_path.parent_path().empty() ? fs::path(".") : sp_path.parent_path() / "stats.dmp").string();
        const fs::path rules_sp = (sp_path.parent_path().empty() ? fs::path(".") : sp_path.parent_path()) / "rules-spawn.ini";
        if (fs::exists(rules_sp, ec)) {
            gd.load_rules_ini(rules_sp.string());  // 0x901592 rules-spawn.ini override
        } else if (fs::exists(fs::path(data_dir) / "bin" / "rules-spawn.ini", ec)) {
            gd.load_rules_ini((fs::path(data_dir) / "bin" / "rules-spawn.ini").string());
        }
        if (!d2k::parse_spawn_ini(sp_path.string(), active_spawn_cfg)) {
            std::fprintf(stderr, "Failed to parse spawn.ini from %s\n", sp_path.string().c_str());
            return 1;
        }
        ui.player_name = active_spawn_cfg.player_name;
        ui.settings.game_speed = active_spawn_cfg.game_speed;
        ui.settings.game_speed_hz = d2k::game_speed_to_hz(active_spawn_cfg.game_speed);

        if (active_spawn_cfg.is_single_player) {
            if (active_spawn_cfg.mission_number > 0) {
                // 0x8d2fe0: DAT_004ed870 = spawn.ini [Settings] Seed
                if (!world.load_mission(data_dir, active_spawn_cfg.scenario, gd, nullptr, active_spawn_cfg.seed)) return 1;
                world.difficulty = std::clamp(active_spawn_cfg.difficulty, 0, 2);
                world_loaded = true;
                explicit_mission = true;
            } else {
                d2k::SkirmishConfig scfg{};
                scfg.map_code = active_spawn_cfg.scenario;
                scfg.player_house = static_cast<uint8_t>(active_spawn_cfg.player_house % 3);
                scfg.player_colour = static_cast<uint8_t>(std::clamp(active_spawn_cfg.player_color, 0, 5));
                scfg.start_cash = active_spawn_cfg.credits;
                scfg.unit_count = active_spawn_cfg.unit_count;
                scfg.tech_level = active_spawn_cfg.tech_level;
                scfg.num_ai = std::clamp(active_spawn_cfg.ai_players, 1, d2k::kMaxMatchSides - 1);
                scfg.worms_level = active_spawn_cfg.worms;
                scfg.difficulty = active_spawn_cfg.difficulty;
                scfg.crates_enabled = active_spawn_cfg.crates;
                scfg.random_seed = active_spawn_cfg.seed != 0u ? active_spawn_cfg.seed : 1u;   // 0x8d2fe0 Seed
                if (!world.load_skirmish(data_dir, scfg, gd, nullptr)) return 1;
                world_loaded = true;
                last_was_skirmish = true;
                last_skirmish_cfg = scfg;
                explicit_skirmish = true;
            }
        } else {
            d2k::MultiplayerMatchConfig mcfg{};
            if (!mp_session.start_from_spawn_ini(active_spawn_cfg, mcfg) ||
                !world.load_multiplayer(data_dir, mcfg, gd, nullptr)) {
                return 1;
            }
            mp_session.notify_local_map_loaded();
            world_loaded = true;
            last_was_skirmish = true;
        }
    } else if (explicit_skirmish) {
        d2k::SkirmishConfig cfg = ui.get_skirmish_config();
        cfg.map_code = mission_code;
        if (!world.load_skirmish(data_dir, cfg, gd, nullptr)) {
            return 1;
        }
        world_loaded = true;
        last_was_skirmish = true;
        last_skirmish_cfg = cfg;
    } else if (explicit_mission || !dump_ppm.empty()) {
        if (!world.load_mission(data_dir, mission_code, gd, nullptr)) {
            return 1;
        }
        world_loaded = true;
    }

    d2k::HudLayout hud = d2k::HudLayout::compute(res_w, res_h);
    d2k::RawImage16 hd_uibb = d2k::build_hd_uibb(gd.uibb_r16, hud.screen_w, hud.screen_h);
    d2k::Framebuffer fb(hud.screen_w, hud.screen_h);
    d2k::Framebuffer menu_fb(640, 400);
    d2k::Framebuffer menu_hd_fb(1920, 1200);

    int cam_x = 0, cam_y = 0;
    if (world_loaded) {
        center_camera_on_base(world, gd, hud, cam_x, cam_y);
    }

    d2k::ai_bridge::BridgeConfig ai_cfg{};
    ai_cfg.port = ai_listen_port;
    ai_cfg.headless_stepping = ai_headless;
    if (ai_listen_enabled) {
        ai_cfg.controlled_side_mask = ai_sides_csv.empty() ? static_cast<uint8_t>(1u << 1)
                                                           : d2k::ai_bridge::parse_side_mask(ai_sides_csv);
    }
    d2k::ai_bridge::BridgeServer ai_server;
    if (world_loaded && ai_cfg.controlled_side_mask != 0) {
        d2k::ai_bridge::apply_external_ai_sides(world, ai_cfg.controlled_side_mask);
    }
    if (world_loaded && cli_no_shroud) {
        world.shroud_enabled = false;
    }

    // Headless AI bridge mode (--ai-headless): no SDL window, external AI drives stepping & orders
    if (ai_headless) {
        if (!world_loaded) {
            d2k::SkirmishConfig cfg = ui.get_skirmish_config();
            cfg.map_code = explicit_skirmish ? mission_code : "2PLAY1";
            cfg.random_seed = 12345u;
            if (!world.load_skirmish(data_dir, cfg, gd, nullptr)) {
                std::fprintf(stderr, "Failed to load skirmish %s for --ai-headless\n", cfg.map_code.c_str());
                return 1;
            }
            world_loaded = true;
            center_camera_on_base(world, gd, hud, cam_x, cam_y);
            d2k::ai_bridge::apply_external_ai_sides(world, ai_cfg.controlled_side_mask);
        }
        ai_cfg.dump_screen_fn = [&](const std::string& out_path) -> bool {
            center_camera_on_base(world, gd, hud, cam_x, cam_y);
            const bool saved_shroud = world.shroud_enabled;
            if (cli_no_shroud) world.shroud_enabled = false;
            d2k::RenderInput rin{};
            rin.cam_x = cam_x;
            rin.cam_y = cam_y;
            rin.draw_cursor = false;
            d2k::render_world(fb, gd, hd_uibb, hud, font_small, font_large, world, rin);
            world.shroud_enabled = saved_shroud;
            return fb.save_ppm(out_path);
        };
        if (!ai_server.start(ai_cfg.port)) {
            std::fprintf(stderr, "Failed to bind AI bridge on 127.0.0.1:%u\n", ai_cfg.port);
            return 1;
        }
        std::printf("[AI] Headless bridge listening on 127.0.0.1:%u (sides mask=0x%02x, map=%s)\n",
                    ai_server.port(), ai_cfg.controlled_side_mask, last_code.c_str());
        std::fflush(stdout);
        for (;;) {
            ai_server.poll(world, gd, nullptr, ai_cfg, 20);
        }
        return 0;
    }

    if (ai_listen_enabled) {
        if (ai_server.start(ai_cfg.port)) {
            std::printf("[AI] Live bridge listening on 127.0.0.1:%u (sides mask=0x%02x)\n",
                        ai_server.port(), ai_cfg.controlled_side_mask);
            std::fflush(stdout);
        } else {
            std::fprintf(stderr, "[AI] Warning: failed to bind bridge on 127.0.0.1:%u\n", ai_cfg.port);
        }
    }

    // Headless verification mode (supports gameplay OR UI screen dumps!)
    if (!dump_ppm.empty()) {
        d2k::app::ScreenDumpContext dump{data_dir, mission_code, dump_ppm, dump_screen, explicit_res, demo_placement,
                                         res_w, res_h, sim_ticks, gd, font_small, font_large, ui, mp_session, world,
                                         hud, hd_uibb, fb, menu_fb, menu_hd_fb, cam_x, cam_y};
        return d2k::app::run_screen_dump(dump);
    }

    d2k::VideoSDL3 video;
    const int init_scale = (hud.screen_w <= 800) ? 2 : 1;
#ifdef _WIN32
    constexpr const char* kAppWindowTitle = "Dune 2000 - Gruntmods 1.6.7 HD (Windows x64)";
#elif defined(__linux__)
    constexpr const char* kAppWindowTitle = "Dune 2000 — Linux";
#else
    constexpr const char* kAppWindowTitle = "Dune 2000 — Native macOS HD Port";
#endif
    if (!video.init(kAppWindowTitle, hud.screen_w, hud.screen_h, init_scale, start_fullscreen)) {
        return 1;
    }
    // Sync HUD & framebuffer to aspect-matched fullscreen resolution (zero black bars!)
    {
        int actual_w = hud.screen_w, actual_h = hud.screen_h;
        video.get_fb_size(actual_w, actual_h);
        if (actual_w != hud.screen_w || actual_h != hud.screen_h) {
            hud = d2k::HudLayout::compute(actual_w, actual_h);
            hd_uibb = d2k::build_hd_uibb(gd.uibb_r16, hud.screen_w, hud.screen_h);
            fb.resize(hud.screen_w, hud.screen_h);
            if (world_loaded) center_camera_on_base(world, gd, hud, cam_x, cam_y);
        }
    }

    d2k::AudioEngine audio;
    audio.init(data_dir);
    audio.set_music_volume(ui.settings.music_vol / 100.0f);
    audio.set_sfx_volume(ui.settings.sfx_vol / 100.0f);
    audio.set_repeat_track(ui.repeat_track);

    int windowed_w = res_w;
    int windowed_h = res_h;
    bool running = true;

    ui.is_fullscreen = video.is_fullscreen();
    if (spawn_mode) {
        ui.screen = world.is_multiplayer
                        ? (mp_session.is_all_players_ready() ? d2k::AppScreen::Playing : d2k::AppScreen::MpConnecting)
                        : d2k::AppScreen::Playing;
    } else if (explicit_mission || explicit_skirmish) {
        ui.screen = d2k::AppScreen::Playing;
    } else if (cli_lan) {
        mp_session.start_lan_browser(ui.player_name.empty() ? "Commander" : ui.player_name,
                                     ui.selected_house % 3,
                                     static_cast<uint8_t>(std::clamp(ui.skirmish_colour, 0, 5)));
        ui.edit_focus = d2k::UiEditFocus::SkirmishName;
        ui.screen = d2k::AppScreen::LanLobby;
        audio.play_music_by_name("OPTIONS");
    } else if (cli_wol) {
        ui.edit_focus = d2k::UiEditFocus::InetHandle;
        ui.screen = d2k::AppScreen::InetLogin;
        audio.play_music_by_name("OPTIONS");
    } else if (cli_skirmish_menu) {
        ui.edit_focus = d2k::UiEditFocus::SkirmishName;
        ui.screen = d2k::AppScreen::SkirmishSetup;
        audio.play_music_by_name("OPTIONS");
    } else {
        ui.screen = d2k::AppScreen::MainMenu;
        // 0x442703: first boot plays G_INT1_E, subsequent boots play Intro3.uil T_TITL_E
        const bool first_boot = !std::filesystem::exists(user_cfg_path);
        play_vqa_sequence(movies_dir, {first_boot ? "G_INT1_E" : "T_TITL_E"}, video, fb, audio, running);
        audio.play_music_by_name("OPTIONS");
    }

    auto sync_hud_to_video = [&](bool show_banner) {
        int actual_w = hud.screen_w, actual_h = hud.screen_h;
        video.get_fb_size(actual_w, actual_h);
        hud = d2k::HudLayout::compute(actual_w, actual_h);
        hd_uibb = d2k::build_hd_uibb(gd.uibb_r16, hud.screen_w, hud.screen_h);
        fb.resize(hud.screen_w, hud.screen_h);
        ui.is_fullscreen = video.is_fullscreen();
        // In fullscreen the width is fitted to the screen aspect; keep the user's chosen preset as the saved setting.
        ui.configured_res_w = ui.is_fullscreen ? windowed_w : hud.screen_w;
        ui.configured_res_h = ui.is_fullscreen ? windowed_h : hud.screen_h;
        ui.save_user_config(user_cfg_path, ui.configured_res_w, ui.configured_res_h, ui.is_fullscreen);
    };

    auto apply_windowed_preset = [&](int nw, int nh) {
        windowed_w = std::max(640, nw);
        windowed_h = std::max(400, nh);
        ui.configured_res_w = windowed_w;
        ui.configured_res_h = windowed_h;
        video.set_windowed_resolution(windowed_w, windowed_h);
        sync_hud_to_video(true);
    };

    // F20: the options a saved game carries (0x441550.c:27-31) and their restore on load (0x4418b0.c:81-84,
    // clamped by 0x478c20 to the options.uil ranges). The defaults stay the user-chosen ones (CLAUDE.md rule 2).
    auto current_save_options = [&]() {
        d2k::SaveOptions o;
        o.game_speed = ui.settings.game_speed;
        o.scroll_rate = ui.settings.scroll_speed;
        o.sfx_volume = ui.settings.sfx_vol;
        o.music_volume = ui.settings.music_vol;
        return o;
    };
    auto restore_save_options = [&](const d2k::SaveOptions& o) {
        if (!o.present) return;
        if (!world.is_multiplayer) {
            ui.settings.game_speed = std::clamp(o.game_speed, 15, 100);
            ui.settings.game_speed_hz = d2k::game_speed_to_hz(ui.settings.game_speed);
        }
        ui.settings.scroll_speed = std::clamp(o.scroll_rate, 4, 40);
        ui.settings.sfx_vol = std::clamp(o.sfx_volume, 0, 100);
        ui.settings.music_vol = std::clamp(o.music_volume, 0, 100);
        audio.set_sfx_volume(ui.settings.sfx_vol / 100.0f);
        audio.set_music_volume(ui.settings.music_vol / 100.0f);
    };

    auto play_house_save_voice = [&]() {
        world.play_eva_voice("GSAVE", &audio);   // 0x474e20 H/O/S_GAMESAVED (forced), house 0 -> A, 1 -> H, else O
    };

    auto open_score_screen = [&]() {
        const uint8_t ps = world.player_side();
        int enemy_harvested = 0;
        for (int s = 0; s < 8; ++s) {
            if (s != static_cast<int>(ps)) enemy_harvested += world.economy[s].total_harvested;
        }
        int m_num = world.mission.mission_number;
        if (m_num <= 0 && world.mission.mission_id.size() >= 2 &&
            world.mission.mission_id[1] >= '1' && world.mission.mission_id[1] <= '9') {
            m_num = world.mission.mission_id[1] - '0';
        }
        m_num = std::clamp(m_num <= 0 ? ui.selected_mission_num : m_num, 1, 9);
        const bool is_v2 = (world.mission.mission_id.size() >= 4 &&
                            (world.mission.mission_id[3] == '2'));
        const uint8_t our_h = static_cast<uint8_t>(world.mission.side_house[ps] % 3);

        // AMisEnd/HMisEnd/OMisEnd.uil (Mission 9 Win) or lost.uil ({A,H,O}_LOSE_E.VQA on Defeat)
        if (!world.is_skirmish) {
            const char hch = (our_h == 1) ? 'H' : (our_h == 2) ? 'O' : 'A';
            if (world.outcome == d2k::MissionOutcome::Defeat) {
                play_vqa_sequence(movies_dir, {std::string(1, hch) + "_LOSE_E"}, video, fb, audio, running);
            } else if (world.outcome == d2k::MissionOutcome::Victory && m_num == 9) {
                play_vqa_sequence(movies_dir, {std::string(1, hch) + "_FINL_E"}, video, fb, audio, running);
            }
        }

        d2k::ScoreSummary ssum{};
        ssum.victory = (world.outcome == d2k::MissionOutcome::Victory);
        ssum.house = our_h;
        ssum.enemy_house = ui.get_campaign_enemy_house(our_h, m_num, is_v2);
        ssum.mission_num = m_num;
        ssum.score_mult = ui.get_campaign_score_mult(our_h, m_num);
        ssum.mission_title = world.mission.mission_id;
        ssum.spice_harvested = world.economy[ps].total_harvested;
        ssum.enemy_spice_harvested = enemy_harvested;
        ssum.units_lost = world.side_casualties[ps];
        ssum.enemy_units_destroyed = world.side_enemy_units_killed[ps];
        ssum.bldgs_lost = world.side_buildings_lost[ps];
        ssum.enemy_bldgs_destroyed = world.side_enemy_bldgs_killed[ps];
        // 0x43ec70.c:24-46: +0x24a08 / +0x24a0c / +0x2477c summed over the sides whose +0x24250 is set
        // ([bridge] +0x24250 = not side_defeated)
        for (int s = 0; s < 8; ++s) {
            if (world.side_defeated[s]) continue;
            ssum.total_units_lost += world.side_casualties[s];
            ssum.total_bldgs_lost += world.side_buildings_lost[s];
            ssum.total_spice += world.economy[s].total_harvested;
        }
        ssum.duration_seconds = static_cast<int>(static_cast<double>(world.tick) * d2k::game_speed_tick_ms(d2k::game_speed_to_hz(
            world.is_multiplayer ? mp_session.synced_game_speed() : ui.settings.game_speed)) / 1000.0);
        ssum.is_skirmish = world.is_skirmish;
        ssum.is_multiplayer = world.is_multiplayer;
        if (world.is_skirmish) {
            // 0x43dcb0 / 0x4412ec (F17): side score and the row order by elimination rank only
            std::array<d2k::MpScoreSide, 8> msides{};
            for (int s = 0; s < 8; ++s) {
                if (world.side_is_spectator[s]) continue;
                // [bridge] inclusion of 0x43dcb0.c:52-54 (player slot DAT_006b9230 / CAI +0x1db8 flag / practice local side)
                const bool active_side = world.side_active[s] ||
                                         (!world.is_multiplayer && s < 7 &&
                                          ((s == static_cast<int>(ps)) ||
                                           world.side_units_total[s] > 0 ||
                                           world.side_casualties[s] > 0 ||
                                           world.side_buildings_lost[s] > 0 ||
                                           world.economy[s].total_harvested > 0));
                if (!active_side || (!world.is_multiplayer && s == 7)) continue;
                auto& m = msides[static_cast<size_t>(s)];
                m.included = true;
                m.units_lost = static_cast<uint32_t>(world.side_casualties[s]);
                m.bldgs_lost = static_cast<uint32_t>(world.side_buildings_lost[s]);
                m.spice = static_cast<uint32_t>(world.economy[s].total_harvested);
                m.units_killed = static_cast<uint32_t>(world.side_enemy_units_killed[s]);
                m.bldgs_killed = static_cast<uint32_t>(world.side_enemy_bldgs_killed[s]);
            }
            // DAT_00797b70: 0xff until 0x44c4f0 stores DAT_00797e38 (0 for the first side out, then 1, 2, ...).
            // [bridge] our side_finish_rank counts down from the player count (first out = N), so rank = N - it.
            int n_incl = 0;
            for (const auto& m : msides) n_incl += m.included ? 1 : 0;
            for (int s = 0; s < 8; ++s) {
                auto& m = msides[static_cast<size_t>(s)];
                if (!world.is_multiplayer) {
                    // single-player skirmish: the original ranks of 0x44c520 / 0x44c4f0 (roadmap 9c)
                    if (m.included) m.rank = world.elim_rank[static_cast<size_t>(s)];
                } else if (m.included && world.side_defeated[s] && world.side_finish_rank[s] > 0) {
                    m.rank = static_cast<uint8_t>(std::max(0, n_incl - static_cast<int>(world.side_finish_rank[s])));
                }
            }
            std::array<int32_t, 8> mscore{};
            std::vector<int> morder;
            d2k::orig_43dcb0_mp_scores(msides, mscore, morder);
            for (size_t pos = 0; pos < morder.size(); ++pos) {
                const int s = morder[pos];
                const bool row_is_ai = world.is_multiplayer ? (!world.side_is_human[s] && world.side_names[s].empty())
                                                            : (s != static_cast<int>(ps));
                std::string row_name = !world.side_names[s].empty()
                                           ? world.side_names[s]
                                           : ((s == static_cast<int>(ps))
                                                  ? (ui.player_name.empty() ? "Commander" : ui.player_name)
                                                  : "Computer");
                ssum.side_rows[s] = {
                    true,
                    row_is_ai,
                    static_cast<uint8_t>(world.mission.side_house[s] % 3),
                    static_cast<uint8_t>(world.mission.side_color[s] & 7u),
                    row_name,
                    world.side_enemy_units_killed[s],
                    world.side_casualties[s],
                    world.side_buildings_lost[s],
                    world.side_enemy_bldgs_killed[s],
                    world.economy[s].total_harvested,
                    static_cast<int>(pos),
                    mscore[static_cast<size_t>(s)],
                };
            }
        }
        if (spawn_mode) {
            int hum_cnt = 0, ai_cnt = 0;
            for (int s = 0; s < 8; ++s) {
                if (!world.side_active[s] || world.side_is_spectator[s]) continue;
                if (world.side_is_human[s] || !world.side_names[s].empty()) ++hum_cnt;
                else ++ai_cnt;
            }
            const int end_reason = mp_session.is_out_of_sync() ? 3 : (world.ai_takeover_occurred ? 2 : 1);
            d2k::write_stats_dmp(stats_dmp_out_path, world, end_reason,
                                 std::max(1, hum_cnt), ai_cnt,
                                 active_spawn_cfg.credits, active_spawn_cfg.unit_count, active_spawn_cfg.tech_level);
        }
        ui.begin_score_screen(ssum);
        ui.save_user_config(user_cfg_path, windowed_w, windowed_h, ui.is_fullscreen);
        ui.in_game_overlay = false;
        ui.in_game_is_multiplayer = false;
        ui.screen = d2k::AppScreen::ScoreScreen;
        audio.play_music_by_name("SCORE");
    };

    auto trigger_post_match_end = [&]() {
        // 0x8d7720:250 (REPLAYM.uil): Skirmish Defeat prompts Replay Mission? before ScoreScreen
        if (world.is_skirmish && !world.is_multiplayer && !spawn_mode &&
            world.outcome == d2k::MissionOutcome::Defeat &&
            !ui.consume_replay_skirmish_declined()) {
            open_score_screen();
            audio.stop_music();
            ui.open_replay_skirmish_modal(true);
            return;
        }
        open_score_screen();
    };

    int edge_scroll_grace = 0;

    auto resolve_mission_music = [&]() -> std::string {
        if (!world.mission.music_track.empty()) return world.mission.music_track;
        if (!world.is_skirmish && world.mission.mission_id.size() >= 2) {
            const char hc = static_cast<char>(std::toupper(static_cast<unsigned char>(world.mission.mission_id[0])));
            const char mc = world.mission.mission_id[1];
            if ((hc == 'A' || hc == 'H' || hc == 'O') && mc >= '1' && mc <= '9') {
                const uint8_t h_idx = (hc == 'H') ? 1 : (hc == 'O') ? 2 : 0;
                return ui.get_campaign_music_track(h_idx, mc - '0');
            }
        }
        return {};
    };

    auto start_campaign = [&](const std::string& code) {
        // Loading.uil splash before mission load & set difficulty BEFORE load_mission (DISC-M01)
        ui.render_loading_screen(menu_fb, gd, font_small);
        video.present(menu_fb);
        world.difficulty = ui.selected_difficulty;
        // 0x8fc360: the original's RNG runs from a GetTickCount seed, so every play of a mission differs
        const uint64_t ent = SDL_GetPerformanceCounter() ^ (static_cast<uint64_t>(SDL_GetTicks()) * 2654435761ULL);
        const uint32_t campaign_seed = static_cast<uint32_t>(ent ^ (ent >> 32));
        if (world.load_mission(data_dir, code, gd, &audio, campaign_seed)) {
            world_loaded = true;
            last_was_skirmish = false;
            last_code = code;
            ui.active_mission_id = code;
            center_camera_on_base(world, gd, hud, cam_x, cam_y);
            edge_scroll_grace = 15;
            ui.screen = d2k::AppScreen::Playing;
            audio.set_player_house(world.player_side());   // 0x481490.c:23-31 filters by DAT_00798544 (local side id)
            audio.play_combat_music(resolve_mission_music());
        }
    };

    std::string prev_skirmish_map;
    int prev_skirmish_p0_tx = -1;
    int prev_skirmish_p0_ty = -1;
    uint32_t skirmish_launch_seq = 0;

    auto start_skirmish = [&](const d2k::SkirmishConfig& cfg) {
        ui.render_loading_screen(menu_fb, gd, font_small);
        video.present(menu_fb);
        d2k::SkirmishConfig live_cfg = cfg;
        bool loaded_ok = false;
        for (int attempt = 0; attempt < 8; ++attempt) {
            if (cfg.random_seed == 0u) {
                ++skirmish_launch_seq;
                const uint64_t ent = SDL_GetPerformanceCounter() ^
                                     (SDL_GetTicks() * 2654435761ULL) ^
                                     (static_cast<uint64_t>(skirmish_launch_seq) * 0x9E3779B97F4A7C15ULL);
                live_cfg.random_seed = static_cast<uint32_t>((ent ^ (ent >> 32)) | 1ULL);
            }
            if (!world.load_skirmish(data_dir, live_cfg, gd, &audio)) break;
            loaded_ok = true;
            if (cfg.random_seed != 0u || prev_skirmish_map != live_cfg.map_code || prev_skirmish_p0_tx < 0) {
                break;
            }
            // Avoid landing on the exact same spawn plateau twice in a row when re-entering the same Practice map
            int p0_tx = -1, p0_ty = -1;
            for (const auto& u : world.mission.units) {
                if (u.alive && u.side == 0) {
                    p0_tx = (u.x_fp >> 16) / 32;
                    p0_ty = (u.y_fp >> 16) / 32;
                    break;
                }
            }
            if (std::abs(p0_tx - prev_skirmish_p0_tx) > 6 || std::abs(p0_ty - prev_skirmish_p0_ty) > 6) {
                break;
            }
        }
        if (loaded_ok) {
            prev_skirmish_map = live_cfg.map_code;
            prev_skirmish_p0_tx = -1;
            prev_skirmish_p0_ty = -1;
            for (const auto& u : world.mission.units) {
                if (u.alive && u.side == 0) {
                    prev_skirmish_p0_tx = (u.x_fp >> 16) / 32;
                    prev_skirmish_p0_ty = (u.y_fp >> 16) / 32;
                    break;
                }
            }
            world_loaded = true;
            last_was_skirmish = true;
            if (!ai_listen_enabled) {
                uint8_t ui_mask = 0;
                const int llm_n = std::clamp(live_cfg.llm_ai_count, 0, live_cfg.num_ai);
                for (int k = 1; k <= llm_n && k < 8; ++k) ui_mask |= static_cast<uint8_t>(1u << k);
                ai_cfg.controlled_side_mask = ui_mask;
                if (ui_mask != 0) {
                    const uint16_t port = static_cast<uint16_t>(std::clamp(ui.settings.ai_bridge_port, 1024, 65535));
                    if (!ai_server.is_running() || ai_server.port() != port) {
                        ai_server.start(port);
                    }
                    if (ai_server.is_running()) {
                        const std::string sides_desc = (llm_n == 1) ? "Side 1" : ("Sides 1-" + std::to_string(llm_n));
                        world.add_hud_message("LLM AI bridge ready on 127.0.0.1:" + std::to_string(ai_server.port()) +
                                              " (" + sides_desc + ")", 500);
                    }
                } else if (ai_server.is_running()) {
                    ai_server.stop();
                }
            }
            if (ai_cfg.controlled_side_mask != 0) {
                d2k::ai_bridge::apply_external_ai_sides(world, ai_cfg.controlled_side_mask);
            }
            if (cli_no_shroud) {
                world.shroud_enabled = false;
            }
            last_code = live_cfg.map_code;
            last_skirmish_cfg = cfg;  // Keep random_seed == 0 so Restart also picks a fresh spawn
            ui.active_mission_id = live_cfg.map_code;
            center_camera_on_base(world, gd, hud, cam_x, cam_y);
            edge_scroll_grace = 15;
            ui.screen = d2k::AppScreen::Playing;
            audio.set_player_house(world.player_side());   // 0x481490.c:23-31 DAT_00798544
            audio.play_combat_music(resolve_mission_music());
        }
    };

    // UI_ENG.R16 UPGRADE/MAIN [9/12] and STARPORT/MAIN [10/13] tab buttons (mouse, and the [modern] U / O / B keys)
    auto click_upgrade_tab = [&]() {
        const uint8_t tps = world.player_side();
        if (world.sidebar_mode == d2k::SidebarMode::Upgrade) {
            world.sidebar_mode = d2k::SidebarMode::Main;
            audio.play_sample("BUTTON1.WAV", false);
        } else if (!world.upgradeable_buildings.empty() || world.player_eco().upgrade_bldg_id != 0) {
            if (world.sidebar_mode == d2k::SidebarMode::Starport) {
                if (world.starport_basket_total(tps) > 0) {
                    world.play_eva_voice("CANCL", &audio);
                    world.starport_refund_basket(&gd);
                }
            }
            world.sidebar_mode = d2k::SidebarMode::Upgrade;
            world.starport_tab = false;
            audio.play_sample("BUTTON1.WAV", false);
        }
    };
    auto click_starport_tab = [&]() {
        const uint8_t tps = world.player_side();
        if (world.sidebar_mode == d2k::SidebarMode::Starport) {
            if (world.starport_basket_total(tps) > 0) {
                world.play_eva_voice("CANCL", &audio);
                world.starport_refund_basket(&gd);
            }
            world.sidebar_mode = d2k::SidebarMode::Main;
            world.starport_tab = false;
            audio.play_sample("BUTTON1.WAV", false);
        } else if (world.has_starport(tps, gd)) {
            world.sidebar_mode = d2k::SidebarMode::Starport;
            world.starport_tab = true;
            audio.play_sample("BUTTON1.WAV", false);
        }
    };
    // [modern, user decision 2026-11-30] conveniences of modern_input.h
    char hk_menu = 0;                        // 'B' / 'U' while waiting for the letter (letters shown on the icons)
    int team_tap_key = -1;                   // last team digit and when it went down (double tap = centre)
    uint64_t team_tap_ms = 0;
    uint64_t last_click_ms = 0;              // last plain left click in the view (double click)
    int last_click_x = -9999, last_click_y = -9999;
    bool mid_panning = false;                // middle-button drag
    int mid_last_x = 0, mid_last_y = 0;

    if (explicit_mission || explicit_skirmish) {
        audio.set_player_house(world.player_side());   // 0x481490.c:23-31 filters by DAT_00798544 (local side id)
        audio.play_combat_music(resolve_mission_music());
    }

    int mouse_x = hud.screen_w / 2;
    int mouse_y = hud.screen_h / 2;
    int prev_hover_wx = -999999;
    int prev_hover_wy = -999999;
    int mouse_still_ticks = 0;
    bool mouse_in_window = true;
    bool mouse_left_down = false;
    bool dragging = false;
    bool minimap_panning = false;
    int drag_x0 = 0, drag_y0 = 0;
    bool text_input_active = false;
    bool chat_prompt_open = false;
    int chat_target_side = -1;
    std::string chat_recipient_label = "All : ";
    std::string chat_input_buf;


    uint64_t last_ms = SDL_GetTicks();
    double sim_accum_ms = 0.0;
    double sidebar_hold_ms = 0.0;
    // Client state of HandleGameLoopEvents 0x8dc980 (cursor, selection box, teams, bookmarks; orig_input.h)
    d2k::originput::State oin{};
    bool oin_center_base_pending = false;   // DAT_007983d8 'H' until the camera lock DAT_009a0110 is released

    auto dispatch_ui_action = [&](const d2k::UiAction& act) {
        switch (act.type) {
            case d2k::UiActionType::StartCampaignMission:
                dragging = false;
                minimap_panning = false;
                ui.in_game_overlay = false;
                start_campaign(act.mission_code);
                break;
            case d2k::UiActionType::StartSkirmish:
                dragging = false;
                minimap_panning = false;
                ui.in_game_overlay = false;
                ui.save_user_config(user_cfg_path, windowed_w, windowed_h, ui.is_fullscreen);
                start_skirmish(ui.get_skirmish_config());
                break;
            case d2k::UiActionType::ReplayIntro:
                // RIntro1.uil -> RIntro2.uil: G_INT1_E -> TS_SIZZL (NO G_PLNT_E)
                play_vqa_sequence(movies_dir, {"G_INT1_E", "TS_SIZZL"}, video, fb, audio, running);
                audio.play_music_by_name("OPTIONS");
                break;
            case d2k::UiActionType::PlayIntro2:
                // Skill.uil -> Intro2.uil -> HouseSel.uil (D6-05 & S6-D07): silent HouseSelect
                play_vqa_sequence(movies_dir, {"G_INT2_E"}, video, fb, audio, running);
                audio.stop_music();
                break;
            case d2k::UiActionType::PlayHouseClip: {
                const char hch = (act.house == 1) ? 'H' : (act.house == 2) ? 'O' : 'A';
                play_vqa_sequence(movies_dir, {std::string(1, hch) + "_MNTG_E"}, video, fb, audio, running);
                audio.stop_music();
                break;
            }
            case d2k::UiActionType::OpenCampaignMap: {
                if (ui.selected_mission_num <= 1) {
                    play_vqa_sequence(movies_dir, {"G_MAPS_E"}, video, fb, audio, running);
                }
                audio.stop_music();
                audio.clear_eva_queue();
                // 0x42bc60 / 0x42c6b0: start sequential 3-phase Globe crossfade + Mentat voice sequence
                ui.start_globe_sequence(SDL_GetTicks());
                break;
            }
            case d2k::UiActionType::OpenMentatBriefing: {
                const char hch = (act.house == 1) ? 'H' : (act.house == 2) ? 'O' : 'A';
                const int mn = std::clamp(act.int_param > 0 ? act.int_param : ui.selected_mission_num, 1, 9);
                char mve[32];
                std::snprintf(mve, sizeof(mve), "%c_BR0%d_E", hch, mn);
                play_vqa_sequence(movies_dir, {mve}, video, fb, audio, running);
                audio.play_music_by_name("PLOTTING");
                break;
            }
            case d2k::UiActionType::SaveSlot:
                if (ui.return_screen == d2k::AppScreen::CampaignMap) {
                    if (d2k::save_globe_game(d2k::get_save_slot_path(act.int_param),
                                             ui.selected_house, ui.selected_mission_num,
                                             ui.selected_difficulty, act.text_param)) {
                        audio.play_sample("BUTTON1.WAV", false);
                        play_house_save_voice();
                    }
                } else if (const d2k::SaveOptions opts_now = current_save_options(); world_loaded && d2k::save_game(d2k::get_save_slot_path(act.int_param), world, act.text_param, &opts_now)) {
                    audio.play_sample("BUTTON1.WAV", false);
                    play_house_save_voice();
                }
                break;
            case d2k::UiActionType::LoadSlot:
                if (d2k::is_globe_save(act.int_param)) {
                    uint8_t gh = 0; int gm = 1, gdf = 1;
                    if (d2k::load_globe_save_info(d2k::get_save_slot_path(act.int_param), gh, gm, gdf)) {
                        ui.selected_house = gh;
                        ui.selected_mission_num = gm;
                        ui.selected_difficulty = gdf;
                        dragging = false;
                        minimap_panning = false;
                        ui.in_game_overlay = false;
                        ui.transition_to(d2k::AppScreen::CampaignMap);
                        audio.stop_music();
                        audio.clear_eva_queue();
                        ui.start_globe_sequence(SDL_GetTicks());
                    }
                } else if (d2k::SaveOptions lopts; d2k::load_game(d2k::get_save_slot_path(act.int_param), data_dir, gd, world, &audio, &lopts)) {
                    restore_save_options(lopts);
                    world_loaded = true;
                    dragging = false;
                    minimap_panning = false;
                    ui.in_game_overlay = false;
                    last_was_skirmish = world.is_skirmish;
                    last_code = world.mission.mission_id;
                    ui.active_mission_id = last_code;
                    center_camera_on_base(world, gd, hud, cam_x, cam_y);
                    ui.screen = d2k::AppScreen::Playing;
                    audio.set_player_house(world.player_side());   // 0x481490.c:23-31 filters by DAT_00798544 (local side id)
                    world.play_eva_voice("GLOAD", &audio);
                    audio.play_combat_music(resolve_mission_music());
                }
                break;
            case d2k::UiActionType::DeleteSlot:
                if (d2k::delete_save_slot(act.int_param)) {
                    audio.play_sample("BUTTON1.WAV", false);
                }
                break;
            case d2k::UiActionType::SetResolution:
                apply_windowed_preset(act.int_param, act.int_param2);
                break;
            case d2k::UiActionType::ToggleFullscreen:
                video.toggle_fullscreen();
                sync_hud_to_video(true);
                break;
            case d2k::UiActionType::ApplySettings:
                audio.set_music_volume(ui.settings.music_vol / 100.0f);
                audio.set_sfx_volume(ui.settings.sfx_vol / 100.0f);
                audio.set_repeat_track(ui.repeat_track);
                ui.save_user_config(user_cfg_path, windowed_w, windowed_h, ui.is_fullscreen);
                break;
            case d2k::UiActionType::PlayMusicTrack:
                if (!act.mission_code.empty()) audio.play_music_by_name(act.mission_code);
                else audio.play_music_track(act.int_param);
                break;
            case d2k::UiActionType::StopMusic:
                audio.set_repeat_track(false);
                audio.stop_music();
                break;
            case d2k::UiActionType::RestartMission:
                dragging = false;
                minimap_panning = false;
                ui.in_game_overlay = false;
                if (last_was_skirmish) start_skirmish(last_skirmish_cfg);
                else start_campaign(last_code);
                break;
            case d2k::UiActionType::NextMission:
                dragging = false;
                minimap_panning = false;
                ui.in_game_overlay = false;
                if (!last_was_skirmish && last_code.size() >= 2 && last_code[1] >= '1' && last_code[1] < '9') {
                    std::string next_code = last_code;
                    next_code[1] = static_cast<char>(next_code[1] + 1);
                    if (next_code.size() >= 4 && next_code[3] == '2' &&
                        !ui.has_v2_variant(world.mission.side_house[world.player_side()] % 3, next_code[1] - '0')) {
                        next_code[3] = '1';
                    }
                    start_campaign(next_code);
                } else {
                    ui.screen = d2k::AppScreen::MainMenu;
                    audio.play_music_by_name("OPTIONS");
                }
                break;
            case d2k::UiActionType::ResumeGame:
                ui.in_game_overlay = false;
                ui.screen = d2k::AppScreen::Playing;
                break;
            case d2k::UiActionType::ReturnMainMenu:
                if (ui.in_game_overlay && world_loaded && world.outcome == d2k::MissionOutcome::Playing) {
                    world.play_eva_voice("ABORT", &audio);
                }
                dragging = false;
                minimap_panning = false;
                ui.in_game_overlay = false;
                audio.play_music_by_name("OPTIONS");
                break;
            case d2k::UiActionType::QuitGame:
                running = false;
                break;
            case d2k::UiActionType::StartLanBrowser: {
                const std::string nm = ui.player_name.empty() ? "Commander" : ui.player_name;
                mp_session.start_lan_browser(nm, act.house % 3, static_cast<uint8_t>(std::clamp(act.int_param, 0, d2k::kNetSwatchCount - 1)));
                break;
            }
            case d2k::UiActionType::ConnectInternetRelay: {
                const std::string nm = ui.player_name.empty() ? "Commander" : ui.player_name;
                mp_session.set_allow_direct(ui.settings.allow_direct);
                if (mp_session.connect_internet_relay(act.mission_code, nm, act.text_param,
                                                      act.house % 3, static_cast<uint8_t>(std::clamp(act.int_param, 0, d2k::kNetSwatchCount - 1)))) {
                    ui.transition_to(d2k::AppScreen::InetLobby);
                } else {
                    ui.mp_net_error_msg = "Failed to connect to Internet Relay " + act.mission_code;
                    ui.transition_to(d2k::AppScreen::MpNetError);
                }
                break;
            }
            case d2k::UiActionType::HostMpRoom: {
                const std::string nm = ui.player_name.empty() ? "Commander" : ui.player_name;
                const std::string mcode = ui.skirmish_maps.empty()
                                              ? "2PLAY1"
                                              : ui.skirmish_maps[ui.selected_skirmish_idx % ui.skirmish_maps.size()];
                const auto mode = (act.int_param == 2) ? d2k::MpTransportMode::InternetRelay
                                : (act.int_param == 1) ? d2k::MpTransportMode::DirectIp
                                                       : d2k::MpTransportMode::Lan;
                uint16_t port = d2k::kDefaultMpGamePort;
                if (mode == d2k::MpTransportMode::DirectIp && !act.mission_code.empty()) {
                    d2k::NetEndpoint ep{};
                    if (d2k::NetEndpoint::parse(act.mission_code, d2k::kDefaultMpGamePort, ep) && ep.port != 0) {
                        port = ep.port;
                    }
                }
                const int map_max_p = ui.max_players_for_map(mcode);
                const int init_max_p = (mode == d2k::MpTransportMode::InternetRelay)
                                           ? std::clamp(ui.mp_max_players, 2, d2k::kMaxMatchSides)
                                           : std::clamp(map_max_p, 2, d2k::kMaxMatchSides);
                if (mp_session.host_room(mode, nm + "'s Game", nm, act.house % 3,
                                         static_cast<uint8_t>(std::clamp(act.int_param2, 0, d2k::kNetSwatchCount - 1)),
                                         mcode, static_cast<uint8_t>(init_max_p),
                                         act.text_param, port)) {
                    mp_session.host_set_match_options(mcode, ui.skirmish_unit_count, ui.skirmish_tech_level,
                                                      ui.skirmish_credits, 0, ui.skirmish_crates, ui.skirmish_worms,
                                                      init_max_p);
                    mp_session.host_set_ai_mode(ui.skirmish_modern_ai, ui.selected_difficulty);
                    ui.skirmish_ai_count = 0;
                } else {
                    ui.mp_net_error_msg = "Failed to bind UDP port " + std::to_string(port) + " for hosting.";
                    ui.transition_to(d2k::AppScreen::MpNetError);
                }
                break;
            }
            case d2k::UiActionType::JoinMpRoom: {
                const auto& rooms = mp_session.discovered_rooms();
                if (act.int_param >= 0 && act.int_param < static_cast<int>(rooms.size())) {
                    const std::string nm = ui.player_name.empty() ? "Commander" : ui.player_name;
                    mp_session.join_room(rooms[act.int_param], nm, act.house % 3,
                                         static_cast<uint8_t>(std::clamp(act.int_param2, 0, 5)), act.text_param);
                }
                break;
            }
            case d2k::UiActionType::JoinDirectIp: {
                const std::string nm = ui.player_name.empty() ? "Commander" : ui.player_name;
                if (!mp_session.join_direct_ip(act.mission_code, nm, act.house % 3,
                                               static_cast<uint8_t>(std::clamp(act.int_param, 0, 5)), act.text_param)) {
                    ui.mp_net_error_msg = "Invalid host address: " + act.mission_code;
                    ui.transition_to(d2k::AppScreen::MpNetError);
                }
                break;
            }
            case d2k::UiActionType::SendLobbyChat:
                mp_session.send_lobby_chat(act.text_param);
                break;
            case d2k::UiActionType::HostInitiateStart:
                if (mp_session.host_initiate_start(0, data_dir)) {
                    ui.transition_to(d2k::AppScreen::MpConnecting);
                }
                break;
            case d2k::UiActionType::MpLeaveSession: {
                const auto prev_mode = mp_session.mode();
                // Note: LanLobby Cancel & MpQuitChat Yes already transitioned ui.screen to MultiplayerType,
                // whereas Cancel inside MpHostSetup / MpClientSetup / MpConnecting / in-game returns to LanLobby
                const bool return_to_lan_lobby = (prev_mode == d2k::MpTransportMode::Lan &&
                                                  ui.screen != d2k::AppScreen::MultiplayerType &&
                                                  ui.screen != d2k::AppScreen::LanLobby);
                if (world_loaded && world.is_multiplayer && ui.in_game_overlay) {
                    mp_session.leave_match(false, &world, &gd, &audio);
                } else {
                    mp_session.announce_lobby_leave();   // frees our slot at once (no ghost player on rejoin)
                    mp_session.shutdown();
                }
                ui.in_game_overlay = false;
                ui.in_game_is_multiplayer = false;
                chat_prompt_open = false;
                if (return_to_lan_lobby) {
                    mp_session.start_lan_browser(ui.player_name.empty() ? "Commander" : ui.player_name,
                                                 ui.selected_house % 3,
                                                 static_cast<uint8_t>(std::clamp(ui.skirmish_colour, 0, 5)));
                    ui.edit_focus = d2k::UiEditFocus::SkirmishName;
                    ui.transition_to(d2k::AppScreen::LanLobby);
                } else {
                    ui.edit_focus = d2k::UiEditFocus::None;
                    ui.transition_to(d2k::AppScreen::MultiplayerType);
                }
                audio.play_music_by_name("OPTIONS");
                break;
            }
            case d2k::UiActionType::SetMpGameSpeed:
                mp_session.broadcast_game_speed(act.int_param);
                break;
            case d2k::UiActionType::MpAbortToAi:
                world.play_eva_voice("ABORT", &audio);
                mp_session.leave_match(false, &world, &gd, &audio);
                open_score_screen();
                if (spawn_mode) running = false;
                break;
            case d2k::UiActionType::MpSurrender: {
                // 0x46ea50 + abortMP.uil: queues OrderType::Surrender (0x31), plays S_MISSIONFAILED, stays in match or goes to score
                d2k::SimOrder sord{};
                sord.side = world.player_side();
                sord.order_type = d2k::OrderType::Surrender;
                mp_session.submit_local_order(sord, world);
                ui.in_game_overlay = false;
                ui.screen = d2k::AppScreen::Playing;
                break;
            }
            case d2k::UiActionType::MpAckOutOfSync:
                open_score_screen();
                mp_session.shutdown();
                if (spawn_mode) running = false;
                break;
            case d2k::UiActionType::MpFinishScore: {
                const auto prev_mode = mp_session.mode();
                mp_session.shutdown();
                if (spawn_mode) {
                    running = false;
                } else if (prev_mode == d2k::MpTransportMode::Lan) {
                    mp_session.start_lan_browser(ui.player_name.empty() ? "Commander" : ui.player_name,
                                                 ui.selected_house % 3,
                                                 static_cast<uint8_t>(std::clamp(ui.skirmish_colour, 0, 5)));
                    ui.edit_focus = d2k::UiEditFocus::SkirmishName;
                    ui.transition_to(d2k::AppScreen::LanLobby);
                } else {
                    ui.transition_to(d2k::AppScreen::MultiplayerType);
                }
                audio.play_music_by_name("OPTIONS");
                break;
            }
            case d2k::UiActionType::None:
                break;
        }
    };
    while (running) {
        // multiplayer: the client entry points of GameWorld hand their order nodes to the lockstep session
        if (world.is_multiplayer && mp_session.is_active()) {
            if (!world.order_sink) {
                world.order_sink = [&](const d2k::SimOrder& o) { mp_session.submit_local_order(o, world); };
            }
        } else {
            world.order_sink = nullptr;
        }
        if (ai_server.is_running() && world_loaded &&
            (!world.is_multiplayer || mp_session.stage() == d2k::MpSessionStage::InGameLockstep)) {
            ai_server.poll(world, gd, &audio, ai_cfg, 0);
        }
        const uint8_t ps = world.player_side();

        // Sync SDL3 IME/text-input state with active UI edit boxes or in-game gamemsg.uil chat prompt
        const bool want_text = ((ui.screen != d2k::AppScreen::Playing) && ui.is_editing_text()) ||
                               ((ui.screen == d2k::AppScreen::Playing) && chat_prompt_open);
        if (want_text != text_input_active) {
            if (SDL_Window* kwin = SDL_GetKeyboardFocus()) {
                if (want_text) SDL_StartTextInput(kwin);
                else SDL_StopTextInput(kwin);
                text_input_active = want_text;
            }
        }

        // Pump active Multiplayer / Lockstep session across both Lobby and In-Game states
        if (mp_session.is_active()) {
            const uint64_t pump_ms = SDL_GetTicks();
            mp_session.pump_network(pump_ms, (world_loaded && world.is_multiplayer) ? &world : nullptr, &gd, &audio);

            if (ui.screen == d2k::AppScreen::MpConnecting &&
                mp_session.stage() == d2k::MpSessionStage::ClientInLobby) {
                ui.edit_focus = d2k::UiEditFocus::LobbyChat;
                ui.transition_to(d2k::AppScreen::MpClientSetup);
            }
            d2k::MultiplayerMatchConfig mp_launch_cfg{};
            if (mp_session.consume_match_launch_ready(mp_launch_cfg)) {
                ui.render_loading_screen(menu_fb, gd, font_small);
                video.present(menu_fb);
                if (world.load_multiplayer(data_dir, mp_launch_cfg, gd, &audio)) {
                    world_loaded = true;
                    last_was_skirmish = true;
                    last_code = mp_launch_cfg.map_code;
                    ui.active_mission_id = mp_launch_cfg.map_code;
                    if (!ai_listen_enabled) {
                        if (ui.mp_local_llm_bridge) {
                            const uint8_t my_side = world.player_side() & 7u;
                            ai_cfg.controlled_side_mask = static_cast<uint8_t>(1u << my_side);
                            const uint16_t port = static_cast<uint16_t>(std::clamp(ui.settings.ai_bridge_port, 1024, 65535));
                            if (!ai_server.is_running() || ai_server.port() != port) {
                                ai_server.start(port);
                            }
                            if (ai_server.is_running()) {
                                world.add_hud_message("LLM Bridge ready on 127.0.0.1:" + std::to_string(ai_server.port()) +
                                                      " (your side " + std::to_string(my_side) + ")", 500);
                            }
                        } else {
                            ai_cfg.controlled_side_mask = 0;
                            if (ai_server.is_running()) ai_server.stop();
                        }
                    }
                    center_camera_on_base(world, gd, hud, cam_x, cam_y);
                    edge_scroll_grace = 15;
                    mp_session.notify_local_map_loaded();
                    ui.screen = d2k::AppScreen::MpConnecting;
                }
            }
            if (ui.screen == d2k::AppScreen::MpConnecting &&
                mp_session.stage() == d2k::MpSessionStage::InGameLockstep &&
                mp_session.is_all_players_ready()) {
                ui.in_game_overlay = false;
                ui.screen = d2k::AppScreen::Playing;
                audio.set_player_house(world.player_side());   // 0x481490.c:23-31 filters by DAT_00798544 (local side id)
                audio.play_combat_music(resolve_mission_music());
                last_ms = SDL_GetTicks();
                sim_accum_ms = 0.0;
            }
            if (ui.screen == d2k::AppScreen::MpWaiting && world_loaded &&
                mp_session.stage() == d2k::MpSessionStage::InGameLockstep &&
                mp_session.can_advance_tick(world.tick + 1u, pump_ms)) {
                ui.in_game_overlay = false;
                ui.screen = d2k::AppScreen::Playing;
            }
            if (!ui.in_game_overlay && ui.screen != d2k::AppScreen::Playing &&
                mp_session.stage() == d2k::MpSessionStage::NetError) {
                ui.mp_net_error_msg = "Disconnected or rejected by host.";
                mp_session.shutdown();
                ui.transition_to(d2k::AppScreen::MpNetError);
            }
        }

        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT) {
                // Closing the window mid-session: tell the others first so they neither keep a ghost lobby
                // slot nor stall 30 s waiting for our ticks.
                if (mp_session.is_active()) {
                    mp_session.leave_and_flush(world_loaded && world.is_multiplayer ? &world : nullptr, &gd, &audio,
                                               []() -> uint64_t { return SDL_GetTicks(); });
                }
                running = false;
            } else if (ev.type == SDL_EVENT_WINDOW_MOUSE_ENTER) {
                mouse_in_window = true;
            } else if (ev.type == SDL_EVENT_WINDOW_MOUSE_LEAVE) {
                mouse_in_window = false;
            } else if (ev.type == SDL_EVENT_WINDOW_RESIZED) {
                int new_fb_w = hud.screen_w, new_fb_h = hud.screen_h;
                if (video.handle_window_resized(ev.window.data1, ev.window.data2, new_fb_w, new_fb_h)) {
                    if (!video.is_fullscreen()) {
                        windowed_w = new_fb_w;
                        windowed_h = new_fb_h;
                    }
                    sync_hud_to_video(false);
                }
            } else if (ev.type == SDL_EVENT_TEXT_INPUT) {
                if (ui.screen != d2k::AppScreen::Playing && ui.is_editing_text()) {
                    ui.handle_text_input(ev.text.text);
                } else if (ui.screen == d2k::AppScreen::Playing && chat_prompt_open && ev.text.text) {
                    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(ev.text.text); *p != 0; ++p) {
                        if (*p >= 32 && *p < 127 && chat_input_buf.size() < 64) {
                            chat_input_buf.push_back(static_cast<char>(*p));
                        }
                    }
                }
            } else if (ev.type == SDL_EVENT_MOUSE_MOTION) {
                mouse_in_window = true;
                video.map_window_to_logical(ev.motion.x, ev.motion.y, mouse_x, mouse_y);
                if (mid_panning && ui.screen == d2k::AppScreen::Playing && world_loaded &&
                    d2k::originput::camera_unlocked(world)) {   // [modern] middle-drag pan (2 px per mouse px)
                    const int mcx = std::max(0, static_cast<int>(world.mission.width) * 32 - hud.view_w);
                    const int mcy = std::max(0, static_cast<int>(world.mission.height) * 32 - hud.view_h);
                    cam_x = std::clamp(cam_x - (mouse_x - mid_last_x) * 2, 0, mcx);
                    cam_y = std::clamp(cam_y - (mouse_y - mid_last_y) * 2, 0, mcy);
                }
                mid_last_x = mouse_x;
                mid_last_y = mouse_y;
                if (ui.screen != d2k::AppScreen::Playing && mouse_left_down) {
                    const int ui_w = ui.in_game_overlay ? hud.screen_w : 640;
                    const int ui_h = ui.in_game_overlay ? hud.screen_h : 400;
                    const auto act = ui.handle_drag(mouse_x, mouse_y, ui_w, ui_h, &audio);
                    if (act.type == d2k::UiActionType::ApplySettings) {
                        audio.set_music_volume(ui.settings.music_vol / 100.0f);
                        audio.set_sfx_volume(ui.settings.sfx_vol / 100.0f);
                    } else if (act.type == d2k::UiActionType::SetMpGameSpeed) {
                        mp_session.broadcast_game_speed(act.int_param);
                    }
                }
            } else if (ui.screen != d2k::AppScreen::Playing) {
                // Menu / Options overlay input handling
                if (ev.type == SDL_EVENT_KEY_DOWN) {
                    const SDL_Keycode k = ev.key.key;
                    if (ui.screen == d2k::AppScreen::ScoreScreen && (k == SDLK_ESCAPE || k == SDLK_TAB)) {
                        if (!ev.key.repeat && ui.skip_score_anim()) {
                            continue;
                        }
                    }
                    if (k == SDLK_UP || k == SDLK_DOWN || k == SDLK_PAGEUP || k == SDLK_PAGEDOWN) {
                        const auto kact = ui.handle_key_down(static_cast<int>(k), &audio);
                        dispatch_ui_action(kact);
                        continue;
                    }
                    if (ui.is_editing_text() && (k == SDLK_BACKSPACE || k == SDLK_RETURN || k == SDLK_KP_ENTER)) {
                        const auto kact = ui.handle_key_down(static_cast<int>(k), &audio);
                        dispatch_ui_action(kact);
                        continue;
                    }
                    if (ev.key.repeat) continue;
                    if (k == SDLK_ESCAPE || (k == SDLK_F1 && ui.screen == d2k::AppScreen::HelpModal)) {
                        ui.edit_focus = d2k::UiEditFocus::None;
                        if (ui.screen == d2k::AppScreen::OptionsOverlay || ui.screen == d2k::AppScreen::HelpModal) {
                            ui.screen = d2k::AppScreen::Playing;
                            ui.in_game_overlay = false;
                        } else if (ui.screen == d2k::AppScreen::MpGameSettings ||
                                   ui.screen == d2k::AppScreen::MpAbortConfirm) {
                            ui.screen = d2k::AppScreen::OptionsOverlay;
                        } else if (ui.screen == d2k::AppScreen::MpQuitChat) {
                            ui.edit_focus = d2k::UiEditFocus::LobbyChat;
                            ui.screen = d2k::AppScreen::InetLobby;
                        } else if (ui.screen == d2k::AppScreen::InetLobby) {
                            ui.screen = d2k::AppScreen::MpQuitChat;
                        } else if (ui.screen == d2k::AppScreen::InetHostModal) {
                            ui.edit_focus = d2k::UiEditFocus::LobbyChat;
                            ui.screen = d2k::AppScreen::InetLobby;
                        } else if (ui.screen == d2k::AppScreen::MpPasswordModal) {
                            ui.screen = ui.return_screen;
                        } else if (ui.screen == d2k::AppScreen::LanLobby ||
                                   ui.screen == d2k::AppScreen::DirectIpMenu ||
                                   ui.screen == d2k::AppScreen::InetLogin) {
                            mp_session.shutdown();
                            ui.edit_focus = d2k::UiEditFocus::None;
                            ui.transition_to(d2k::AppScreen::MultiplayerType);
                        } else if (ui.screen == d2k::AppScreen::MpHostSetup || ui.screen == d2k::AppScreen::MpClientSetup ||
                                   ui.screen == d2k::AppScreen::MpConnecting || ui.screen == d2k::AppScreen::MpWaiting) {
                            dispatch_ui_action({d2k::UiActionType::MpLeaveSession, {}, {}, 0, 0, 0});
                        } else if (ui.screen == d2k::AppScreen::ConfirmAbort || ui.screen == d2k::AppScreen::ConfirmRestart) {
                            ui.screen = d2k::AppScreen::AbortChoice;
                        } else if (ui.screen == d2k::AppScreen::AbortChoice || ui.screen == d2k::AppScreen::MissionBriefing) {
                            ui.screen = d2k::AppScreen::OptionsOverlay;
                        } else if (ui.screen == d2k::AppScreen::ConfirmDelete || ui.screen == d2k::AppScreen::ConfirmOverwrite ||
                                   ui.screen == d2k::AppScreen::SaveDescModal) {
                            ui.screen = d2k::AppScreen::LoadSaveMenu;
                        } else if (ui.screen == d2k::AppScreen::SoundJukebox) {
                            ui.screen = d2k::AppScreen::GameSettings;
                        } else if (ui.screen == d2k::AppScreen::LoadSaveMenu ||
                                   ui.screen == d2k::AppScreen::NoSavedModal ||
                                   ui.screen == d2k::AppScreen::GameSettings ||
                                   ui.screen == d2k::AppScreen::DisplayOptions) {
                            if (ui.return_screen == d2k::AppScreen::SkirmishSetup) {
                                ui.edit_focus = d2k::UiEditFocus::SkirmishName;
                            }
                            ui.screen = ui.return_screen;
                        } else if (ui.screen == d2k::AppScreen::MentatBriefing) {
                            ui.screen = d2k::AppScreen::ConfirmQuitBriefing;
                        } else if (ui.screen == d2k::AppScreen::ConfirmQuitBriefing) {
                            ui.screen = d2k::AppScreen::MentatBriefing;
                        } else if (ui.screen == d2k::AppScreen::ConfirmQuitCampaign) {
                            ui.screen = d2k::AppScreen::CampaignMap;
                        } else if (ui.screen == d2k::AppScreen::CampaignMap) {
                            if (!ui.skip_globe_sequence(&audio)) {
                                ui.screen = d2k::AppScreen::ConfirmQuitCampaign;
                            }
                        } else if (ui.screen == d2k::AppScreen::ReplayMission) {
                            ui.screen = d2k::AppScreen::CampaignMap;
                            ui.start_globe_sequence(SDL_GetTicks());
                        } else if (ui.screen == d2k::AppScreen::SurvivalSelect) {
                            ui.screen = d2k::AppScreen::MissionSelect;
                        } else if (ui.screen == d2k::AppScreen::MercenaryMenu) {
                            if (ui.merc_page != 0) ui.merc_page = 0;
                            else ui.screen = d2k::AppScreen::HouseSelect;
                        } else if (ui.screen == d2k::AppScreen::HouseAccept) {
                            ui.screen = d2k::AppScreen::HouseSelect;
                        } else if (ui.screen == d2k::AppScreen::SkirmishSetup) {
                            ui.screen = d2k::AppScreen::MultiplayerType;
                        } else if (ui.screen != d2k::AppScreen::MainMenu) {
                            ui.screen = d2k::AppScreen::MainMenu;
                        }
                    } else if (k == SDLK_F11 || (k == SDLK_F && (SDL_GetModState() & SDL_KMOD_GUI) != 0)) {
                        video.toggle_fullscreen();
                        sync_hud_to_video(false);
                    }
                } else if (ev.type == SDL_EVENT_MOUSE_WHEEL) {
                    ui.handle_wheel(static_cast<int>(ev.wheel.y));
                } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_UP && ev.button.button == SDL_BUTTON_LEFT) {
                    mouse_left_down = false;
                } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button == SDL_BUTTON_LEFT) {
                    mouse_left_down = true;
                    video.map_window_to_logical(ev.button.x, ev.button.y, mouse_x, mouse_y);
                    const int ui_w = ui.in_game_overlay ? hud.screen_w : 640;
                    const int ui_h = ui.in_game_overlay ? hud.screen_h : 400;
                    const auto act = ui.handle_click(mouse_x, mouse_y, ui_w, ui_h, &audio);
                    dispatch_ui_action(act);
                }
            } else if (!chat_prompt_open &&
                       (((ev.type == SDL_EVENT_KEY_DOWN || ev.type == SDL_EVENT_KEY_UP) &&
                         d2k::originput::orig_8fcd20_key_hook(world, gd, &audio, sdl_key_to_vk(ev.key.key), ev.type == SDL_EVENT_KEY_DOWN)) ||
                        ((ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev.type == SDL_EVENT_MOUSE_BUTTON_UP) &&
                         (ev.button.button == SDL_BUTTON_LEFT || ev.button.button == SDL_BUTTON_RIGHT) &&
                         d2k::originput::orig_8fcd20_key_hook(world, gd, &audio, ev.button.button == SDL_BUTTON_LEFT ? 1 : 2,
                                                              ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN)))) {
                // 0x8fcd20.c:9-19 (roadmap 9c): hook 1 / 2 swallowed the key or mouse button
            } else if (ev.type == SDL_EVENT_KEY_DOWN) {
                const SDL_Keycode k = ev.key.key;
                // Handle active gamemsg.uil in-game chat input bar FIRST
                if (chat_prompt_open) {
                    if (k == SDLK_BACKSPACE) {
                        if (!chat_input_buf.empty()) chat_input_buf.pop_back();
                    } else if (k == SDLK_ESCAPE && !ev.key.repeat) {
                        chat_prompt_open = false;
                        chat_input_buf.clear();
                    } else if ((k == SDLK_RETURN || k == SDLK_KP_ENTER) && !ev.key.repeat) {
                        if (!chat_input_buf.empty()) {
                            if (world.is_multiplayer) {
                                mp_session.send_ingame_chat(chat_input_buf, chat_target_side, &world, &gd, &audio);
                            } else {
                                const std::string nm = ui.player_name.empty() ? "Commander" : ui.player_name;
                                world.add_hud_message("^0" + nm + ": ^2" + chat_input_buf, 400);
                                {   // S_CHATMSG (samples.uib chat1): 0x454120.c:121 0x46f820(id, 0, 0, 0)
                                    const std::string cw = gd.get_sample_wav(gd.get_sample_id("S_CHATMSG"));
                                    if (!cw.empty()) audio.play_sample(cw, false);
                                }
                            }
                        }
                        chat_prompt_open = false;
                        chat_input_buf.clear();
                    }
                    continue;
                }
                // 0x4a31d0.c:89-93: a key fires only when it was not held; VK_UP / VK_DOWN repeat, but the sidebar
                // reads their held state every frame (orig_8dc980_sidebar_frame), so every repeat is ignored here.
                if (ev.key.repeat) continue;
                const SDL_Keymod mods = SDL_GetModState();
                const bool ctrl_held = (mods & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0;
                const bool shift_held = (mods & SDL_KMOD_SHIFT) != 0;
                const bool alt_held = (mods & SDL_KMOD_ALT) != 0;

                // [modern] B / U menus: the key after B or U picks a building (an unknown key only closes the menu);
                // Esc still opens the in-game menu as in the original.
                if (hk_menu != 0 && k != SDLK_ESCAPE) {
                    const char menu = hk_menu;
                    hk_menu = 0;   // B again after B (U after U) only closes the menu
                    if (k >= SDLK_A && k <= SDLK_Z && !ctrl_held && !alt_held &&
                        static_cast<char>('A' + static_cast<int>(k - SDLK_A)) != menu) {
                        const char letter = static_cast<char>('A' + static_cast<int>(k - SDLK_A));
                        if (menu == 'B') d2k::modern::build_hotkey(world, gd, letter);
                        else d2k::modern::upgrade_hotkey(world, gd, letter);
                    }
                    continue;
                }
                hk_menu = 0;
                // [modern] the same team digit twice within 400 ms centres on the team (the original: Alt + digit).
                // The digit itself still selects the team every frame (orig_8dc980_held_keys_frame).
                if (!ctrl_held && !alt_held && !shift_held && k >= SDLK_0 && k <= SDLK_9) {
                    const int team = static_cast<int>(k - SDLK_0);
                    const uint64_t tnow = SDL_GetTicks();
                    if (team == team_tap_key && tnow - team_tap_ms <= 400u) {
                        if (d2k::originput::camera_unlocked(world)) d2k::originput::orig_46cbd0_center_team(world, hud, team, cam_x, cam_y);
                        team_tap_key = -1;
                    } else {
                        team_tap_key = team;
                        team_tap_ms = tnow;
                    }
                }
                // [modern] B build menu, U upgrade menu, O starport panel, Q place the ready building, Space last alert
                if (!ctrl_held && !alt_held && !shift_held && world.outcome == d2k::MissionOutcome::Playing &&
                    !(world.is_multiplayer && world.side_is_spectator[ps]) &&
                    (k == SDLK_B || k == SDLK_U || k == SDLK_O || k == SDLK_Q || k == SDLK_SPACE)) {
                    if (k == SDLK_B) {
                        if (world.sidebar_mode == d2k::SidebarMode::Upgrade) click_upgrade_tab();
                        else if (world.sidebar_mode == d2k::SidebarMode::Starport) click_starport_tab();
                        if (world.sidebar_mode == d2k::SidebarMode::Main) hk_menu = 'B';
                    } else if (k == SDLK_U) {
                        if (world.sidebar_mode != d2k::SidebarMode::Upgrade) click_upgrade_tab();
                        if (world.sidebar_mode == d2k::SidebarMode::Upgrade) hk_menu = 'U';
                    } else if (k == SDLK_O) {
                        click_starport_tab();
                    } else if (k == SDLK_Q) {
                        d2k::modern::place_ready_building(world);
                    } else if (world.last_event_x >= 0 && d2k::originput::camera_unlocked(world)) {
                        const int mcx = std::max(0, static_cast<int>(world.mission.width) * 32 - hud.view_w);
                        const int mcy = std::max(0, static_cast<int>(world.mission.height) * 32 - hud.view_h);
                        cam_x = std::clamp(world.last_event_x - hud.view_w / 2, 0, mcx);
                        cam_y = std::clamp(world.last_event_y - hud.view_h / 2, 0, mcy);
                    }
                    continue;
                }

                if (k == SDLK_ESCAPE) {
                    // OptionsMenu = VK_ESCAPE (0x986320): opens the in-game menu at once (modes are left with a right click).
                    {
                        oin.box = false;
                        minimap_panning = false;
                        ui.in_game_overlay = true;
                        ui.in_game_is_skirmish = world.is_skirmish;
                        ui.in_game_is_multiplayer = world.is_multiplayer;
                        ui.active_mission_id = world.mission.mission_id;
                        ui.active_spice_goal = world.spice_goal;
                        ui.selected_house = world.mission.side_house[ps] % 3;
                        ui.screen = d2k::AppScreen::OptionsOverlay;
                    }
                }
                // F1..F5 in Multiplayer (up to F7 if >6 humans): private chat (0x8dc980:1703, 0x9861f0 F6=PublicChat);
                // Bare F1 in SP (or Ctrl+F1 in MP) opens authentic help.uil keybinding reference modal
                else if (k >= SDLK_F1 && k <= SDLK_F5 && world.is_multiplayer && !ctrl_held && !shift_held && !alt_held) {
                    const int target_ord = static_cast<int>(k - SDLK_F1);
                    int cur_ord = 0;
                    for (int s = 0; s < 8; ++s) {
                        if (s == static_cast<int>(ps) || !world.side_active[s] || !world.side_is_human[s]) continue;
                        if (cur_ord == target_ord) {
                            chat_target_side = s;
                            const std::string rname = world.side_names[s].empty()
                                                          ? ("Player " + std::to_string(s + 1))
                                                          : world.side_names[s];
                            chat_recipient_label = rname + " : ";
                            chat_input_buf.clear();
                            chat_prompt_open = true;
                            break;
                        }
                        ++cur_ord;
                    }
                }
                else if (k == SDLK_F1 && ((!world.is_multiplayer && !ctrl_held) || (world.is_multiplayer && ctrl_held)) &&
                         !shift_held && !alt_held) {
                    oin.box = false;
                    minimap_panning = false;
                    ui.in_game_overlay = true;
                    ui.screen = d2k::AppScreen::HelpModal;
                }
                // Enter / F6 / F8 in Multiplayer (0x9861f0 F6=PublicChat): open broadcast "All : " gamemsg.uil chat bar
                else if ((k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_F6 || k == SDLK_F8) &&
                         world.is_multiplayer && !ctrl_held && world.outcome == d2k::MissionOutcome::Playing) {
                    chat_target_side = -1;
                    chat_recipient_label = "All : ";
                    chat_input_buf.clear();
                    chat_prompt_open = true;
                }
                // [A] in multiplayer (0x8dc980.c:1513-1518, Hotkeys Alliance=65 at 0x986350): 0x459b50 picks the
                // side of a selected unit / building of another side and sends Ally (0x1B)
                else if (k == SDLK_A && world.is_multiplayer && !ctrl_held && !alt_held && !shift_held) {
                    d2k::SimOrder aord{};
                    if (d2k::origorders::orig_459b50_ally_selected(world, ps, &aord))
                        mp_session.submit_local_order(aord, world);
                }
                // Ctrl+D in Multiplayer (0x8dc980:1490-1502): Propose or Accept Tournament Draw (0x33 / 0x34)
                else if (k == SDLK_D && ctrl_held && world.is_multiplayer) {
                    bool remote_proposed = false;
                    for (int s = 0; s < 8; ++s) {
                        if (s != static_cast<int>(ps) && world.side_active[s] && world.draw_proposed[s]) {
                            remote_proposed = true;
                            break;
                        }
                    }
                    d2k::SimOrder dord{};
                    dord.side = ps;
                    if (remote_proposed) {
                        dord.order_type = d2k::OrderType::WOLAcceptDraw;
                    } else {
                        dord.order_type = d2k::OrderType::WOLProposeDraw;
                        dord.param_u32 = world.draw_proposed[ps] ? 0u : 1u;
                    }
                    mp_session.submit_local_order(dord, world);
                }
                // [platform] Ctrl+F5..F8 resolution presets, Cmd/Ctrl+F fullscreen (F11 stays Bookmark3 as in the original)
                else if (k == SDLK_F5 && ctrl_held) { apply_windowed_preset(640, 400); }
                else if (k == SDLK_F6 && ctrl_held) { apply_windowed_preset(1024, 640); }
                else if (k == SDLK_F7 && ctrl_held) { apply_windowed_preset(1280, 720); }
                else if (k == SDLK_F8 && ctrl_held) { apply_windowed_preset(1600, 900); }
                else if (k == SDLK_F && ctrl_held && !shift_held) {
                    video.toggle_fullscreen();
                    sync_hud_to_video(true);
                }
                // [platform] Ctrl+S / Ctrl+L: Quick Save / Quick Load (Slot 1, single player only)
                else if (k == SDLK_S && ctrl_held && !world.is_multiplayer) {
                    const d2k::SaveOptions qsave = current_save_options();
                    if (d2k::save_game(d2k::get_save_slot_path(1), world, world.mission.mission_id + " (Quick)", &qsave)) {
                        audio.play_sample("BUTTON1.WAV", false);
                        play_house_save_voice();
                    }
                } else if (k == SDLK_L && ctrl_held && !world.is_multiplayer) {
                    d2k::SaveOptions qopts;
                    if (d2k::save_slot_exists(1) &&
                        d2k::load_game(d2k::get_save_slot_path(1), data_dir, gd, world, &audio, &qopts)) {
                        restore_save_options(qopts);
                        center_camera_on_base(world, gd, hud, cam_x, cam_y);
                        audio.set_player_house(world.player_side());   // 0x481490.c:23-31 filters by DAT_00798544 (local side id)
                        audio.play_combat_music(resolve_mission_music());
                    }
                }
                // [P] SelectPrimaryBuilding 0x986330 -> 0x459ea0 (0x8dc980.c:1523-1526).
                else if (k == SDLK_P) {
                    d2k::originput::orig_8dc980_hotkey(world, gd, hud, d2k::originput::kVkPrimary, cam_x, cam_y, oin, &audio);
                } else if (k == SDLK_H) {
                    // CenterBase 0x9863d0 -> 0x46cf10(&cam, 1) (0x8dc980.c:1549-1553): waits while the camera is locked
                    oin_center_base_pending = true;
                } else if (k == SDLK_F && ctrl_held && shift_held && !world.is_multiplayer) {
                    world.shroud_enabled = !world.shroud_enabled;   // [debug]
                } else if (k == SDLK_M) {
                    audio.toggle_mute();   // [platform]
                } else if ((k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_SPACE) &&
                           world.outcome != d2k::MissionOutcome::Playing) {
                    trigger_post_match_end();
                } else {
                    // The original single-press hotkeys (0x8fcd20 canonical VKs, defaults at 0x986170..0x986430):
                    // E SelectAll, X Scatter, N CenterNext, T Repair, Y Sell, G Guard, S Stop, R Retreat, Home.
                    int vk = 0;
                    switch (k) {
                        case SDLK_E: vk = d2k::originput::kVkSelectAll; break;
                        case SDLK_X: vk = d2k::originput::kVkScatter; break;
                        case SDLK_N: vk = d2k::originput::kVkCenterNext; break;
                        case SDLK_T: vk = d2k::originput::kVkRepair; break;
                        case SDLK_Y: vk = d2k::originput::kVkSell; break;
                        case SDLK_G: vk = d2k::originput::kVkGuard; break;
                        case SDLK_S: vk = d2k::originput::kVkStop; break;
                        case SDLK_R: vk = d2k::originput::kVkRetreat; break;
                        case SDLK_HOME: vk = d2k::originput::kVkHome; break;
                        default: break;
                    }
                    if (vk != 0) d2k::originput::orig_8dc980_hotkey(world, gd, hud, vk, cam_x, cam_y, oin, &audio);
                }
            } else if (ev.type == SDL_EVENT_KEY_UP) {
                // PlayRandomSong 0x986170 = VK_OEM_PLUS: 0x8fcd20 calls 0x8d4810 on the key release
                if (ev.key.key == SDLK_EQUALS && !chat_prompt_open) audio.next_music_track();
            } else if (ev.type == SDL_EVENT_MOUSE_WHEEL) {
                // 0x8dc980.c:464-491: a wheel notch sets DAT_009a02a0 / DAT_009a02b0 for one frame; both columns move
                if (world.sidebar_mode == d2k::SidebarMode::Main) {
                    if (ev.wheel.y < 0) oin.wheel_down = true;
                    else if (ev.wheel.y > 0) oin.wheel_up = true;
                }
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                video.map_window_to_logical(ev.button.x, ev.button.y, mouse_x, mouse_y);
                // 0x8d7720:146,271: clicking during the post-mission win.uil / lose.uil box skips delay to Score
                if (world.outcome != d2k::MissionOutcome::Playing && world.outcome_ticks >= 10) {
                    trigger_post_match_end();
                    continue;
                }
                const SDL_Keymod mods = SDL_GetModState();
                d2k::originput::Frame fr{};
                fr.mouse_x = mouse_x;
                fr.mouse_y = mouse_y;
                fr.ctrl = (mods & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0;
                fr.alt = (mods & SDL_KMOD_ALT) != 0;
                fr.shift = (mods & SDL_KMOD_SHIFT) != 0;
                fr.mouse_in_window = mouse_in_window;

                if (ev.button.button == SDL_BUTTON_MIDDLE) {
                    mid_panning = true;   // [modern] middle-drag pan
                    mid_last_x = mouse_x;
                    mid_last_y = mouse_y;
                    continue;
                }
                if (hk_menu != 0 && ev.button.button == SDL_BUTTON_RIGHT) {
                    hk_menu = 0;          // [modern] a right click closes the B / U menu (and does nothing else)
                    continue;
                }
                hk_menu = 0;
                if (ev.button.button == SDL_BUTTON_LEFT) {
                    mouse_left_down = true;
                    // .c:666-674: the selection box opens on a press inside the viewport (any mouse mode)
                    d2k::originput::orig_8dc980_left_press(hud, fr, cam_x, cam_y, oin);
                    // 0. Top-left UI_ENG.R16 OPTIONS button [11] (62x20 at 0,0)
                    if (mouse_x < 62 && mouse_y < 20) {
                        audio.play_sample("BUTTON1.WAV", false);
                        mouse_left_down = false;
                        oin.box = false;
                        minimap_panning = false;
                        ui.in_game_overlay = true;
                        ui.in_game_is_skirmish = world.is_skirmish;
                        ui.in_game_is_multiplayer = world.is_multiplayer;
                        ui.active_mission_id = world.mission.mission_id;
                        ui.active_spice_goal = world.spice_goal;
                        ui.selected_house = world.mission.side_house[ps] % 3;
                        ui.screen = d2k::AppScreen::OptionsOverlay;
                    }
                    // 1.5 UI_ENG.R16 5-button action bar below radar (0x8dc980.c:675-725 buttons 4..8)
                    else if (mouse_y >= hud.btn_y0 && mouse_y <= hud.btn_y1 && mouse_x >= hud.sidebar_x) {
                        const int mm = d2k::originput::mouse_mode(world);
                        if (mouse_x >= hud.repair_x0 && mouse_x <= hud.repair_x1) {
                            // button 4: DAT_00516438 = (mode != 2) * 2, BUTTON sound (.c:720-724)
                            d2k::originput::set_mouse_mode(world, (mm != d2k::originput::kModeRepair) ? d2k::originput::kModeRepair
                                                                                                     : d2k::originput::kModeNormal);
                            audio.play_sample("BUTTON1.WAV", false);
                        } else if (mouse_x >= hud.sell_x0 && mouse_x <= hud.sell_x1) {
                            // button 5: DAT_00516438 = (mode != 3) * 3 (.c:677-680)
                            d2k::originput::set_mouse_mode(world, (mm != d2k::originput::kModeSell) ? d2k::originput::kModeSell
                                                                                                   : d2k::originput::kModeNormal);
                            audio.play_sample("BUTTON1.WAV", false);
                        } else if (mouse_x >= hud.map_toggle_x0 && mouse_x <= hud.map_toggle_x1 &&
                                   mouse_y >= hud.map_toggle_y0 && mouse_y <= hud.map_toggle_y1) {
                            // 0x8dc980.c:682, 717 + 0x425c60.c: enabled ONLY in Skirmish/MP, 2-state boolean toggle (0 <-> 1)
                            if (world.is_skirmish) {
                                world.radar_view_mode = (world.radar_view_mode == 0) ? 1u : 0u;
                                minimap_panning = false;
                                audio.play_sample("BUTTON1.WAV", false);
                            }
                        } else if (mouse_x >= hud.guard_x0 && mouse_x <= hud.guard_x1) {
                            // button 7 (.c:704-713): only with an armed unit selected (0x4a58b0)
                            if (d2k::originput::orig_4a58b0_any_selected_armed(world, gd)) world.command_guard(gd);
                        } else if (mouse_x >= hud.retreat_x0 && mouse_x <= hud.retreat_x1) {
                            // button 8 (.c:694-701): a selected unit and the base position 0x46e3f0
                            if (world.has_selected_units()) world.command_retreat(gd, &audio);
                        }
                    }
                    // 1.6 Authentic UI_ENG.R16 UPGRADE/MAIN [9/12] & STARPORT/MAIN [10/13] buttons (y=167..182)
                    else if (mouse_y >= hud.tab_y0 && mouse_y <= hud.tab_y1 && mouse_x >= hud.sidebar_x) {
                        if (mouse_x >= hud.upgrade_x0 && mouse_x <= hud.upgrade_x1) {
                            click_upgrade_tab();
                        } else if (mouse_x >= hud.starport_x0 && mouse_x <= hud.starport_x1) {
                            click_starport_tab();
                        }
                    }
                    // 3. Sidebar bottom PURCHASE button (Starport mode) OR 4 Scroll Arrows (Main mode, .c:798-857: one row)
                    else if (mouse_x >= hud.sidebar_x && mouse_y >= hud.scroll_y0) {
                        if (world.sidebar_mode == d2k::SidebarMode::Starport) {
                            if (mouse_x >= hud.purchase_x0 && mouse_x <= hud.purchase_x1 && mouse_y >= hud.purchase_y0) {
                                // 0x8dc980.c:756-773: PURCHASE [14] always returns sidebar to Main, and dispatches
                                // StarportPurchase + PORTORDER EVA iff basket is non-empty and no Frigate is inbound
                                const bool can_pur = (world.starport_basket_total(ps) > 0 &&
                                                      !world.has_frigate_inbound(ps) &&
                                                      !world.starport_purchase_queued);
                                world.sidebar_mode = d2k::SidebarMode::Main;
                                world.starport_tab = false;
                                if (can_pur) {
                                    world.starport_purchase_basket(gd, &audio);
                                    world.play_eva_voice("ORDER", &audio);   // .c:767-771 H/O/S_PORTORDER
                                } else {
                                    audio.play_sample("BUTTON1.WAV", false);
                                }
                            }
                        } else if (world.sidebar_mode == d2k::SidebarMode::Main) {
                            // buttons 0..3: left column up/down, right column up/down; S_ICONSCROLL / S_ENDSCROLL
                            int* sc = nullptr;
                            int dir = 0;
                            int cnt = 0;
                            if (mouse_x >= hud.sidebar_x + 22 && mouse_x < hud.sidebar_x + 50) { sc = &world.bldg_scroll; dir = -1; }
                            else if (mouse_x >= hud.sidebar_x + 51 && mouse_x < hud.sidebar_x + 79) { sc = &world.bldg_scroll; dir = 1; cnt = static_cast<int>(world.buildable_buildings.size()); }
                            else if (mouse_x >= hud.sidebar_x + 86 && mouse_x < hud.sidebar_x + 114) { sc = &world.unit_scroll; dir = -1; }
                            else if (mouse_x >= hud.sidebar_x + 115 && mouse_x < hud.sidebar_x + 143) { sc = &world.unit_scroll; dir = 1; cnt = static_cast<int>(world.buildable_units.size()); }
                            if (sc) {
                                bool moved = false;
                                if (dir > 0 && hud.icon_rows + *sc < cnt) { ++*sc; moved = true; }    // .c:837-839 / 848-850
                                else if (dir < 0 && *sc >= 1) { --*sc; moved = true; }               // .c:832-834 / 843-845
                                audio.play_sample(moved ? "SIDEBAR1.WAV" : "ENDLIST1.WAV", false);   // S_ICONSCROLL / S_ENDSCROLL
                            }
                        }
                    }
                    // Sidebar icons (.c:903-985) and viewport clicks (.c:1001-1466) act on the button release.
                } else if (ev.button.button == SDL_BUTTON_RIGHT) {
                    if (!ui.settings.classic_left_click && mouse_x < hud.view_w && mouse_y >= hud.view_y0 &&
                        d2k::originput::mouse_mode(world) == d2k::originput::kModeNormal) {
                        // [option] "Right-click orders": the original left-release order logic on the right button
                        d2k::originput::State tmp = oin;
                        tmp.box = false;
                        d2k::originput::orig_8dc980_left_release(world, gd, hud, fr, mouse_x, mouse_y, cam_x, cam_y, tmp, &audio);
                    } else {
                        d2k::originput::orig_8dc980_right_press(world, gd, hud, fr, oin, &audio);   // .c:513-651
                    }
                }
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_UP) {
                if (ev.button.button == SDL_BUTTON_MIDDLE) mid_panning = false;
                if (ev.button.button == SDL_BUTTON_LEFT) {
                    mouse_left_down = false;
                    minimap_panning = false;
                    sidebar_hold_ms = 0.0;
                    ui.active_slider_id = -1;
                    ui.active_scrollbar_id = -1;
                    int rel_x = mouse_x, rel_y = mouse_y;   // DAT_00798388 / DAT_0079838c
                    video.map_window_to_logical(ev.button.x, ev.button.y, rel_x, rel_y);
                    mouse_x = rel_x;
                    mouse_y = rel_y;
                    const SDL_Keymod mods = SDL_GetModState();
                    d2k::originput::Frame fr{};
                    fr.mouse_x = mouse_x;
                    fr.mouse_y = mouse_y;
                    fr.ctrl = (mods & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0;
                    fr.alt = (mods & SDL_KMOD_ALT) != 0;
                    fr.shift = (mods & SDL_KMOD_SHIFT) != 0;
                    fr.mouse_in_window = mouse_in_window;
                    const bool was_box = oin.box;
                    const int box_dx = std::abs((oin.box_x - cam_x) - rel_x);
                    const int box_dy = std::abs((hud.view_y0 + oin.box_y - cam_y) - rel_y);
                    const bool in_vp = mouse_x < hud.view_w && mouse_y > hud.view_y0;
                    if (ui.settings.classic_left_click || (was_box && box_dx >= 4 && box_dy >= 4) || !in_vp) {
                        d2k::originput::orig_8dc980_left_release(world, gd, hud, fr, rel_x, rel_y, cam_x, cam_y, oin, &audio);
                    } else {
                        // [option] right-click orders: a left click only selects what is under the cursor
                        oin.box = false;
                        const int wx = mouse_x + cam_x, wy = (mouse_y - hud.view_y0) + cam_y;
                        world.select_in_box(wx, wy, wx, wy, true, gd, &audio, fr.shift, false,
                                            cam_x, cam_y, cam_x + hud.view_w, cam_y + hud.view_h);
                    }
                    // [modern] double click on an own unit: every own unit of that type in the view (Shift: add)
                    if (in_vp && !(was_box && box_dx >= 4 && box_dy >= 4) &&
                        d2k::originput::mouse_mode(world) == d2k::originput::kModeNormal) {
                        const uint64_t cnow = SDL_GetTicks();
                        if (cnow - last_click_ms <= 350u && std::abs(mouse_x - last_click_x) <= 4 &&
                            std::abs(mouse_y - last_click_y) <= 4) {
                            d2k::modern::select_same_type(world, gd, mouse_x + cam_x, (mouse_y - hud.view_y0) + cam_y,
                                                          cam_x, cam_y, cam_x + hud.view_w, cam_y + hud.view_h, fr.shift);
                            last_click_ms = 0;
                        } else {
                            last_click_ms = cnow;
                            last_click_x = mouse_x;
                            last_click_y = mouse_y;
                        }
                    }
                }
            }
        }

        const uint64_t now_ms = SDL_GetTicks();
        const double dt_ms = std::min<double>(100.0, static_cast<double>(now_ms - last_ms));
        last_ms = now_ms;

        video.get_mouse_logical(mouse_x, mouse_y, mouse_in_window);

        // 0x8d7720.c:156: Single-Player ESC overlays pause ModelTick, whereas Multiplayer ESC overlays
        // (InGameMP / MpGameSettings / MpAbortConfirm / SoundJukebox / MpWaiting) keep lockstep ticking live
        const bool mp_overlay_sim_active =
            world_loaded && world.is_multiplayer && ui.in_game_overlay &&
            ui.screen != d2k::AppScreen::MpOutOfSync &&
            ui.screen != d2k::AppScreen::MpTimeout;
        const bool sim_active = world_loaded && (ui.screen == d2k::AppScreen::Playing || mp_overlay_sim_active);

        if (ui.screen == d2k::AppScreen::Playing && world_loaded) {
            video.set_mouse_grab(video.is_fullscreen() && video.has_focus());

            const int live_max_cx = std::max(0, static_cast<int>(world.mission.width) * 32 - hud.view_w);
            const int live_max_cy = std::max(0, static_cast<int>(world.mission.height) * 32 - hud.view_h);
            if (edge_scroll_grace > 0) --edge_scroll_grace;

            // 0x8eb030 (event action 31): script camera move, applied with our viewport size
            if (world.cam_jump_pending) {
                world.cam_jump_pending = false;
                int jx = world.cam_jump_p[0], jy = world.cam_jump_p[1];
                const int p3 = world.cam_jump_p[2], p4 = world.cam_jump_p[3];
                if (p4 == 0) {   // 0x8eb030.c:16-24
                    jx *= 0x20;
                    if (p3 == 0) { jx += 0x10; jy = jy * 0x20 + 0x10; }
                    else jy *= 0x20;
                }
                if (p3 == 0) { jx -= hud.view_w / 2; jy -= hud.view_h / 2; }   // .c:25-28
                cam_x = std::max(0, std::min(jx, static_cast<int>(world.mission.width) * 32 - hud.view_w));   // .c:30-43
                cam_y = std::max(0, std::min(jy, static_cast<int>(world.mission.height) * 32 - hud.view_h));
            }
            // [H] CenterBase (0x8dc980.c:1549-1553): the key flag stays set until the camera is free
            if (oin_center_base_pending && d2k::originput::camera_unlocked(world)) {
                oin_center_base_pending = false;
                center_camera_on_base(world, gd, hud, cam_x, cam_y, true);
            }

            // One original frame every 16 ms (frame clock 0x8fde30, disasm 0x8fde3f add eax,0x10); 0x8dc980 runs once
            // per frame: cursor, scrolling by ScrollRate pixels, sidebar keys/wheel, radar drag, bookmarks and teams.
            const bool* keys = SDL_GetKeyboardState(nullptr);
            const SDL_Keymod fmods = SDL_GetModState();
            d2k::originput::Frame fr{};
            fr.mouse_x = mouse_x;
            fr.mouse_y = mouse_y;
            fr.ctrl = (fmods & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0;
            fr.alt = (fmods & SDL_KMOD_ALT) != 0;
            fr.shift = (fmods & SDL_KMOD_SHIFT) != 0;
            fr.mouse_in_window = mouse_in_window;
            const bool kb = !chat_prompt_open;
            // ScrollUp/Down/Left/Right = NUMPAD5/2/1/3 (0x986180/0x9861a0/0x9861b0/0x986190)
            const bool k_up = kb && keys[SDL_SCANCODE_KP_5];
            const bool k_down = kb && keys[SDL_SCANCODE_KP_2];
            const bool k_left = kb && keys[SDL_SCANCODE_KP_1];
            const bool k_right = kb && keys[SDL_SCANCODE_KP_3];
            // SidebarUp/Down = VK_UP/VK_DOWN held (0x986370/0x986360)
            oin.key_up_held = kb && keys[SDL_SCANCODE_UP];
            oin.key_down_held = kb && keys[SDL_SCANCODE_DOWN];
            // Bookmark1-4 = F9..F12 (0x9863b0..0x986380), Team1..9 = '1'..'9', Team10 = '0' (0x986310..0x986280)
            std::array<bool, 4> bm_held{};
            std::array<bool, 10> team_held{};
            if (kb) {
                // Bookmarks 1-4 = F9..F12 (F11 is Bookmark3 as in the original)
                bm_held = {keys[SDL_SCANCODE_F9], keys[SDL_SCANCODE_F10], keys[SDL_SCANCODE_F11], keys[SDL_SCANCODE_F12]};
                team_held[0] = keys[SDL_SCANCODE_0];
                for (int i = 1; i <= 9; ++i) team_held[static_cast<size_t>(i)] = keys[SDL_SCANCODE_1 + (i - 1)];
            }
            // Edge band: 1 px in fullscreen as in the original; [kept] 12 px in a window, where a 1 px edge is hard to hit.
            const int edge = video.is_fullscreen() ? 1 : d2k::HudLayout::kEdgeScrollMargin;
            d2k::originput::Frame sfr = fr;
            // [kept, user decision] no edge scrolling for the first frames after a load, so the camera does not drift
            // off the base before the player touches the mouse; in a window the OPTIONS button corner never scrolls.
            if (edge_scroll_grace > 0 || (!video.is_fullscreen() && mouse_x < 62 && mouse_y < hud.view_y0)) sfr.mouse_in_window = false;

            oin.frame_ms_accum += static_cast<int>(dt_ms);
            int nframes = oin.frame_ms_accum / 16;
            oin.frame_ms_accum %= 16;
            nframes = std::min(nframes, 6);
            for (int fi = 0; fi < nframes; ++fi) {
                fr.mouse_x = mouse_x;
                fr.mouse_y = mouse_y;
                sfr.mouse_x = mouse_x;
                sfr.mouse_y = mouse_y;
                oin.cursor = d2k::originput::orig_8dc980_cursor(world, gd, hud, fr, cam_x, cam_y, oin);
                oin.cursor = d2k::originput::orig_8dc0e0_cursor_hook(world, gd, &audio, oin.cursor);   // 0x8dc0e0 hook 3
                d2k::originput::orig_8dc980_scroll_frame(world, hud, sfr, k_up, k_down, k_left, k_right,
                                                         std::clamp(ui.settings.scroll_speed, 4, 40), edge, cam_x, cam_y, oin);
                d2k::originput::orig_8dc980_sidebar_frame(world, hud, oin);
                d2k::originput::orig_8dc980_radar_drag_frame(world, gd, hud, fr, mouse_left_down, cam_x, cam_y, oin);
                d2k::originput::orig_8dc980_held_keys_frame(world, gd, hud, fr, bm_held, team_held, cam_x, cam_y, oin, &audio);
            }
            cam_x = std::clamp(cam_x, 0, live_max_cx);   // [HiDPI] keep the camera inside maps smaller than the view
            cam_y = std::clamp(cam_y, 0, live_max_cy);

            // [kept, user decision] hold-to-repeat on the 4 Main sidebar scroll arrows (280 ms, then every 140 ms)
            if (mouse_left_down && world.sidebar_mode == d2k::SidebarMode::Main &&
                mouse_x >= hud.sidebar_x && mouse_y >= hud.scroll_y0) {
                sidebar_hold_ms += dt_ms;
                if (sidebar_hold_ms >= 280.0) {
                    sidebar_hold_ms -= 140.0;
                    if (mouse_x >= hud.sidebar_x + 22 && mouse_x < hud.sidebar_x + 50 && world.bldg_scroll > 0) {
                        --world.bldg_scroll;
                    } else if (mouse_x >= hud.sidebar_x + 51 && mouse_x < hud.sidebar_x + 79) {
                        if (hud.icon_rows + world.bldg_scroll < static_cast<int>(world.buildable_buildings.size())) ++world.bldg_scroll;
                    } else if (mouse_x >= hud.sidebar_x + 86 && mouse_x < hud.sidebar_x + 114 && world.unit_scroll > 0) {
                        --world.unit_scroll;
                    } else if (mouse_x >= hud.sidebar_x + 115 && mouse_x < hud.sidebar_x + 143) {
                        if (hud.icon_rows + world.unit_scroll < static_cast<int>(world.buildable_units.size())) ++world.unit_scroll;
                    }
                }
            } else {
                sidebar_hold_ms = 0.0;
            }
            dragging = oin.box;
            drag_x0 = oin.box_x - cam_x;
            drag_y0 = oin.box_y - cam_y + hud.view_y0;
        } else {
            video.set_mouse_grab(false);
            sidebar_hold_ms = 0.0;
            oin.box = false;
            mouse_still_ticks = 0;
            if (!sim_active) {
                sim_accum_ms = 0.0;
            }
        }

        if (sim_active) {
            const int eff_gs = world.is_multiplayer ? mp_session.synced_game_speed() : ui.settings.game_speed;
            const int cur_hz = d2k::game_speed_to_hz(eff_gs);
            ui.settings.game_speed_hz = cur_hz;
            const double tick_ms = d2k::game_speed_tick_ms(cur_hz);   // hz ticks per 100 frames of 16 ms
            if (world.is_multiplayer) mp_session.set_tick_interval_ms(tick_ms);   // adaptive order latency
            world.listener_cam_x = cam_x;
            world.listener_cam_y = cam_y;
            world.listener_view_w = hud.view_w;
            world.listener_view_h = hud.view_h;
            world.listener_valid = true;
            sim_accum_ms += dt_ms;
            while (sim_accum_ms >= tick_ms) {
                if (world.is_multiplayer && mp_session.is_active()) {
                    mp_session.pump_network(SDL_GetTicks(), &world, &gd, &audio);
                    if (mp_session.is_out_of_sync()) {
                        ui.in_game_overlay = true;
                        ui.in_game_is_multiplayer = true;
                        ui.screen = d2k::AppScreen::MpOutOfSync;
                        sim_accum_ms = 0.0;
                        break;
                    }
                    if (!mp_session.can_advance_tick(world.tick + 1, SDL_GetTicks())) {
                        sim_accum_ms = tick_ms;  // Wait at turn barrier without freezing render/network
                        if (mp_session.stage() == d2k::MpSessionStage::PeerTimeout ||
                            mp_session.stage() == d2k::MpSessionStage::NetError ||   // dropped / kicked by the host
                            mp_session.stall_elapsed_ms() >= 30000ULL) {
                            ui.in_game_overlay = true;
                            ui.in_game_is_multiplayer = true;
                            ui.screen = d2k::AppScreen::MpTimeout;
                        } else if (ui.screen == d2k::AppScreen::Playing &&
                                   mp_session.stall_elapsed_ms() >= 2500ULL) {
                            ui.in_game_overlay = true;
                            ui.in_game_is_multiplayer = true;
                            ui.screen = d2k::AppScreen::MpWaiting;
                        }
                        break;
                    }
                    if (ui.screen == d2k::AppScreen::MpWaiting) {
                        ui.in_game_overlay = false;
                        ui.screen = d2k::AppScreen::Playing;
                    }
                }
                world.step(gd, &audio);
                if (world.is_multiplayer && world.side_defeated[world.player_side()] &&
                    world.outcome == d2k::MissionOutcome::Playing &&
                    !world.side_is_spectator[world.player_side()]) {
                    world.side_is_spectator[world.player_side()] = true;
                    world.shroud_enabled = false;
                    world.deselect_all();
                    world.add_hud_message("Defeated - Spectating remaining commanders live!", 600);
                }
                if (world.is_multiplayer && mp_session.is_active()) {
                    mp_session.on_tick_advanced(world.tick, world.compute_sync_crc32(), SDL_GetTicks());
                }
                if (ui.screen == d2k::AppScreen::Playing) {
                    const int hwx = mouse_x + ((mouse_x < hud.view_w) ? cam_x : 0);
                    const int hwy = mouse_y + ((mouse_x < hud.view_w) ? cam_y : 0);
                    if (mouse_in_window && hwx == prev_hover_wx && hwy == prev_hover_wy) {
                        if (mouse_still_ticks < 1000) ++mouse_still_ticks;
                    } else {
                        prev_hover_wx = hwx;
                        prev_hover_wy = hwy;
                        mouse_still_ticks = 0;
                    }
                }
                sim_accum_ms -= tick_ms;
            }
            // 0x449ab2: while nobody has won or lost, DAT_00516540 = DAT_006b8850 (seconds) * DAT_006b9858 (the
            // ticks run in the last second, 0x4a31d0); after the outcome it counts down once per tick
            // (0x449ca1 / 0x449f36) and the end screen comes at 0. Ticks per second = hz * 62.5 / 100.
            // A lost skirmish ends one tick later when the 0x8e6290 caches say game over or no non-AI side is
            // left (0x449f48 / 0x449f51). [modern] multiplayer keeps 4 * hz.
            int post_delay_ticks = world.is_multiplayer ? 4 * cur_hz
                                                        : (std::max(0, gd.vars.single_player_delay) * cur_hz * 5) / 8;
            if (!world.is_multiplayer && world.outcome == d2k::MissionOutcome::Defeat &&
                (world.evs.game_over != 0 || world.evs.non_ai_alive == 0))
                post_delay_ticks = 1;
            if (world.outcome != d2k::MissionOutcome::Playing && world.outcome_ticks >= post_delay_ticks) {
                trigger_post_match_end();
                if (spawn_mode && !running) break;
            }
        }

        audio.set_sample_clock(world_loaded ? world.tick : 0u);   // DAT_005173f4 for the 0x46f820 cooldowns
        audio.update();

        const SDL_Keymod cur_mods = SDL_GetModState();
        const bool cur_ctrl = (cur_mods & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0;
        const bool cur_alt = (cur_mods & SDL_KMOD_ALT) != 0;

        if (ui.screen == d2k::AppScreen::Playing && world_loaded) {
            const bool* rkeys = SDL_GetKeyboardState(nullptr);
            uint8_t kscroll = 0;
            // ScrollUp/Right/Down/Left = NUMPAD 5/3/2/1 only (0x986180..0x9861b0)
            if (rkeys[SDL_SCANCODE_KP_5]) kscroll |= 1u;
            if (rkeys[SDL_SCANCODE_KP_3]) kscroll |= 2u;
            if (rkeys[SDL_SCANCODE_KP_2]) kscroll |= 4u;
            if (rkeys[SDL_SCANCODE_KP_1]) kscroll |= 8u;
            d2k::RenderInput rin{cam_x, cam_y, mouse_x, mouse_y, dragging, drag_x0, drag_y0,
                                 cur_ctrl, cur_alt, mouse_in_window, mouse_left_down, mouse_still_ticks,
                                 ui.player_name.c_str(), now_ms, video.is_fullscreen(), kscroll, false,
                                 chat_prompt_open, chat_recipient_label.c_str(), chat_input_buf.c_str(), oin.cursor};
            rin.hotkey_menu = hk_menu;
            rin.draw_cursor = false;   // the win / lose box goes over the battlefield, the cursor over both
            d2k::render_world(fb, gd, hd_uibb, hud, font_small, font_large, world, rin);
            if (world.outcome != d2k::MissionOutcome::Playing) {
                ui.render_win_lose_box(fb, gd, font_small, world.outcome == d2k::MissionOutcome::Victory);
            }
            d2k::draw_world_cursor(fb, gd, world, rin);
        } else if (ui.in_game_overlay && world_loaded) {
            d2k::RenderInput rin{cam_x, cam_y, -100, -100, false, 0, 0, false, false, false, false, 0,
                                 ui.player_name.c_str(), now_ms, video.is_fullscreen(), 0, false};
            d2k::render_world(fb, gd, hd_uibb, hud, font_small, font_large, world, rin);
            ui.render(fb, gd, font_small, font_large, mouse_x, mouse_y, mouse_left_down, audio.is_muted(), &audio);
        } else {
            int out_w = 0, out_h = 0;
            video.get_output_size(out_w, out_h);
            const int vp_h = std::min(out_h, (out_w * 400) / 640);
            const int menu_scale = std::clamp((vp_h >= 800) ? (vp_h / 400) : 2, 2, 4);
            ui.render(menu_fb, gd, font_small, font_large, mouse_x, mouse_y, mouse_left_down,
                      audio.is_muted(), &audio, false);
            ui.compose_menu_hd(menu_fb, menu_hd_fb, menu_scale, gd, mouse_x, mouse_y);
            video.present_logical(menu_hd_fb, 640, 400);
            continue;
        }

        video.present(fb);
    }

    ui.save_user_config(user_cfg_path, ui.configured_res_w, ui.configured_res_h, video.is_fullscreen());
    return 0;
}
