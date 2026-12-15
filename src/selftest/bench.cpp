#include "selftest/test_common.h"

namespace d2k_selftest {

AiBenchResult run_ai_bench(const std::string& data_dir, const d2k::GameData& gd, int ticks, uint32_t seed,
                           const char* map) {
    AiBenchResult r;
    d2k::MultiplayerMatchConfig mc{};
    mc.map_code = map;
    mc.local_viewer_side = 0;
    mc.random_seed = seed;
    mc.start_cash = 7000;
    mc.unit_count = 2;
    mc.tech_level = 7;
    mc.worms_level = 0;
    mc.crates_enabled = false;
    mc.slots[0] = {true, false, false, 0, 0, 1, -1, "AI0"};
    mc.slots[1] = {true, false, false, 1, 1, 1, -1, "AI1"};
    d2k::GameWorld w;
    if (!w.load_multiplayer(data_dir, mc, gd, nullptr)) return r;
    uint32_t last_seq = w.sp_order_seq;
    int idle = 0;
    std::array<int32_t, 2> prev_timer{w.cai[0].i32(d2k::origai::off::kAttackTimer), w.cai[1].i32(d2k::origai::off::kAttackTimer)};
    for (int t = 0; t < ticks && w.outcome == d2k::MissionOutcome::Playing; ++t) {
        w.step(gd, nullptr);
        ++r.ticks_run;
        for (int s = 0; s < 2; ++s) {
            const int32_t cur = w.cai[s].i32(d2k::origai::off::kAttackTimer);
            if (cur > prev_timer[static_cast<size_t>(s)] + 8) ++r.side[static_cast<size_t>(s)].waves;
            prev_timer[static_cast<size_t>(s)] = cur;
        }
        if (w.sp_order_seq != last_seq) {
            r.ai_orders += static_cast<int>(w.sp_order_seq - last_seq);
            last_seq = w.sp_order_seq;
            idle = 0;
        } else if (++idle > r.max_idle_stretch) {
            r.max_idle_stretch = idle;
        }
    }
    for (int s = 0; s < 2; ++s) {
        auto& o = r.side[static_cast<size_t>(s)];
        o.harvested = w.economy[s].total_harvested;
        o.cash = w.economy[s].cash + w.economy[s].spice;
        o.units_built = w.side_units_built[s];
        o.bldgs_built = w.side_buildings_built[s];
        o.casualties = w.side_casualties[s];
        o.bldgs_lost = w.side_buildings_lost[s];
        o.kills = w.side_enemy_units_killed[s];
        o.bldg_kills = w.side_enemy_bldgs_killed[s];
        for (uint32_t g = 0; g < 32; ++g) {
            if (w.cai[s].u8(d2k::origai::off::kGroups + g * d2k::origai::off::kGroupStride + d2k::origai::off::kGActive) != 0) ++o.groups;
        }
        for (const auto& b : w.mission.buildings) if (b.alive && b.side == s) ++o.buildings;
        for (const auto& u : w.mission.units) {
            if (!u.alive || u.side != s) continue;
            ++o.units;
            if (u.type < gd.units.size() && gd.units[u.type].behavior == 1) ++o.harvesters;
        }
    }
    r.crc = w.compute_sync_crc32();
    r.ok = true;
    return r;
}
// --perf-bench N: 6 AIs in 3v3 on 6PLAY1, wall time of world.step + compute_sync_crc32 per tick
// (the per-tick cost a lockstep MP peer pays). Diagnostic only.
int run_perf_bench(const std::string& data_dir, const d2k::GameData& gd, int ticks) {
    d2k::MultiplayerMatchConfig mc{};
    mc.map_code = "6PLAY1";
    mc.local_viewer_side = 0;
    mc.random_seed = 4242u;
    mc.start_cash = 10000;
    mc.unit_count = 2;
    mc.tech_level = 7;
    mc.worms_level = 1;
    mc.crates_enabled = true;
    mc.has_forced_alliances = true;
    for (int s = 0; s < 6; ++s) {
        mc.slots[static_cast<size_t>(s)] = {true, false, false, static_cast<uint8_t>(s % 3), static_cast<uint8_t>(s), 1, -1,
                                            "AI" + std::to_string(s)};
        for (int o = 0; o < 6; ++o) mc.alliances[static_cast<size_t>(s)][static_cast<size_t>(o)] = ((s & 1) == (o & 1)) ? 1 : 0;
    }
    d2k::GameWorld w;
    if (!w.load_multiplayer(data_dir, mc, gd, nullptr)) { std::printf("load failed\n"); return 1; }
    using clk = std::chrono::steady_clock;
    double win_sum = 0, win_max = 0, step_max = 0, crc_max = 0;
    int over = 0;
    for (int t = 1; t <= ticks && w.outcome == d2k::MissionOutcome::Playing; ++t) {
        const auto a = clk::now();
        w.step(gd, nullptr);
        const auto b = clk::now();
        (void)w.compute_sync_crc32();
        const auto c = clk::now();
        const double st = std::chrono::duration<double, std::milli>(b - a).count();
        const double cr = std::chrono::duration<double, std::milli>(c - b).count();
        win_sum += st + cr;
        win_max = std::max(win_max, st + cr);
        step_max = std::max(step_max, st);
        crc_max = std::max(crc_max, cr);
        if (st + cr > 1600.0 / 60.0) ++over;
        if (t % 2000 == 0) {
            int units = 0, bldgs = 0, bullets = 0;
            for (const auto& u : w.mission.units) units += u.alive ? 1 : 0;
            for (const auto& bl : w.mission.buildings) bldgs += bl.alive ? 1 : 0;
            bullets = static_cast<int>(w.projectiles.size());
            std::printf("tick %6d units %4d bldgs %3d bullets %4d | avg %.3f ms max %.3f ms (step %.3f crc %.3f) over26.7ms=%d\n", t,
                        units, bldgs, bullets, win_sum / 2000.0, win_max, step_max, crc_max, over);
            std::fflush(stdout);
            win_sum = win_max = step_max = crc_max = 0;
            over = 0;
        }
    }
    return 0;
}
// --mp-solo-pace SECONDS: a real LAN host session (1 human + 1 AI, no other peer) run at the real tick pace the
// game loop uses, timing pump_network / can_advance_tick / step + CRC. Diagnostic only.
int run_mp_solo_pace(const std::string& data_dir, const d2k::GameData& gd, int seconds) {
    d2k::LockstepSession hs;
    if (!hs.host_room(d2k::MpTransportMode::Lan, "Pace", "Solo", 0, 0, "2PLAY1", 2, "", d2k::kDefaultMpGamePort)) {
        std::printf("host_room failed\n");
        return 1;
    }
    hs.host_set_match_options("2PLAY1", 4, 7, 7000, 1, true, 1);
    uint64_t t0 = SDL_GetTicks();
    for (int i = 0; i < 50; ++i) { SDL_Delay(2); hs.pump_network(SDL_GetTicks(), nullptr, &gd, nullptr); }
    d2k::GameWorld w;
    d2k::MultiplayerMatchConfig cfg{};
    if (!hs.host_initiate_start(0, data_dir) || !hs.consume_match_launch_ready(cfg) || !w.load_multiplayer(data_dir, cfg, gd, nullptr)) {
        std::printf("start failed\n");
        return 1;
    }
    hs.notify_local_map_loaded();
    for (int i = 0; i < 200 && !hs.is_all_players_ready(); ++i) { SDL_Delay(2); hs.pump_network(SDL_GetTicks(), &w, &gd, nullptr); }
    std::printf("ready=%d stage=%d\n", hs.is_all_players_ready() ? 1 : 0, static_cast<int>(hs.stage()));
    using clk = std::chrono::steady_clock;
    const double tick_ms = d2k::game_speed_tick_ms(d2k::game_speed_to_hz(hs.synced_game_speed()));
    hs.set_tick_interval_ms(tick_ms);
    std::printf("synced_game_speed=%d tick_ms=%.2f\n", hs.synced_game_speed(), tick_ms);
    double acc = 0, pump_max = 0, frame_pump_max = 0, step_max = 0;
    int ticks = 0, blocked = 0, sec_ticks = 0, sec = 0;
    auto last = clk::now();
    const auto start = last;
    t0 = SDL_GetTicks();
    while (std::chrono::duration<double>(clk::now() - start).count() < seconds) {
        SDL_Delay(16);   // ~ one rendered frame
        const auto now = clk::now();
        acc += std::chrono::duration<double, std::milli>(now - last).count();
        last = now;
        auto a = clk::now();
        hs.pump_network(SDL_GetTicks(), &w, &gd, nullptr);   // per-frame pump
        frame_pump_max = std::max(frame_pump_max, std::chrono::duration<double, std::milli>(clk::now() - a).count());
        while (acc >= tick_ms) {
            a = clk::now();
            hs.pump_network(SDL_GetTicks(), &w, &gd, nullptr);
            pump_max = std::max(pump_max, std::chrono::duration<double, std::milli>(clk::now() - a).count());
            if (!hs.can_advance_tick(w.tick + 1, SDL_GetTicks())) { ++blocked; acc = tick_ms; break; }
            a = clk::now();
            w.step(gd, nullptr);
            hs.on_tick_advanced(w.tick, w.compute_sync_crc32(), SDL_GetTicks());
            step_max = std::max(step_max, std::chrono::duration<double, std::milli>(clk::now() - a).count());
            ++ticks;
            ++sec_ticks;
            acc -= tick_ms;
        }
        if ((SDL_GetTicks() - t0) >= static_cast<uint64_t>(sec + 1) * 1000u) {
            ++sec;
            std::printf("s%02d ticks %d | pump max %.2f ms frame-pump max %.2f ms step+crc max %.2f ms blocked %d\n", sec,
                        sec_ticks, pump_max, frame_pump_max, step_max, blocked);
            std::fflush(stdout);
            sec_ticks = 0;
            pump_max = frame_pump_max = step_max = 0;
            blocked = 0;
        }
    }
    std::printf("total ticks %d in %d s\n", ticks, seconds);
    return 0;
}
void print_ai_bench(const char* tag, const AiBenchResult& r, int ticks) {
    std::printf("  [Info] AI bench %s %dt (ran %d): ok=%d crc=%08x orders=%d max_idle=%d", tag, ticks, r.ticks_run, r.ok ? 1 : 0, r.crc,
                r.ai_orders, r.max_idle_stretch);
    for (int s = 0; s < 2; ++s) {
        const auto& o = r.side[static_cast<size_t>(s)];
        std::printf(" | s%d harv=%d cash=%d bldg=%d(built %d) units=%d(built %d, harvesters %d) lost=%d bldg_lost=%d kills=%d "
                    "bldg_kills=%d waves=%d groups=%d",
                    s, o.harvested, o.cash, o.buildings, o.bldgs_built, o.units, o.units_built, o.harvesters, o.casualties,
                    o.bldgs_lost, o.kills, o.bldg_kills, o.waves, o.groups);
    }
    std::printf("\n");
}

}  // namespace d2k_selftest
