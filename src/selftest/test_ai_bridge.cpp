#include "app/ai_bridge.h"
#include "game/orig_ai.h"
#include "game/orig_production.h"
#include "selftest/test_common.h"

#include <cstdio>
#include <string>

namespace d2k_selftest {

void run_ai_bridge_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd) {
    namespace ab = d2k::ai_bridge;

    // 1. Side mask parsing & CAI disabling
    {
        const uint8_t m = ab::parse_side_mask("0,2");
        check(m == 0x05u, "ai_bridge: parse_side_mask(\"0,2\") == 0x05");

        d2k::GameWorld w;
        d2k::SkirmishConfig cfg{};
        cfg.map_code = "2PLAY1";
        cfg.random_seed = 12345u;
        cfg.num_ai = 1;
        const bool loaded = w.load_skirmish(data_dir, cfg, gd, nullptr);
        const bool ai1_was_on = w.cai[1].u8(d2k::origai::off::kActive) != 0;
        ab::apply_external_ai_sides(w, static_cast<uint8_t>(1u << 1));
        const bool ai1_now_off = w.cai[1].u8(d2k::origai::off::kActive) == 0;
        check(loaded && ai1_was_on && ai1_now_off,
              "ai_bridge: apply_external_ai_sides disables original CAI on controlled side");
    }

    // 2. Permission check, fog-of-war filtering, and full JSON-RPC build/deploy/step loop
    {
        d2k::GameWorld w;
        d2k::SkirmishConfig cfg{};
        cfg.map_code = "2PLAY1";
        cfg.random_seed = 12345u;
        cfg.num_ai = 1;
        cfg.start_cash = 5000;
        w.load_skirmish(data_dir, cfg, gd, nullptr);
        ab::BridgeConfig bcfg{};
        bcfg.controlled_side_mask = static_cast<uint8_t>(1u << 0);
        bcfg.headless_stepping = true;
        ab::apply_external_ai_sides(w, bcfg.controlled_side_mask);

        // Unauthorized side must be refused
        const std::string bad_obs = ab::handle_request(R"({"cmd":"observe","side":1})", w, gd, nullptr, bcfg);
        const std::string bad_ord = ab::handle_request(
            R"({"cmd":"orders","side":1,"actions":[{"op":"stop","unit_ids":[1]}]})", w, gd, nullptr, bcfg);
        check(bad_obs.find("side_not_controlled") != std::string::npos &&
                  bad_ord.find("side_not_controlled") != std::string::npos,
              "ai_bridge: refuses observe/orders for uncontrolled sides");

        // Initial observation for side 0 must not leak shrouded side 1 enemies
        const std::string obs0 = ab::handle_request(R"({"cmd":"observe","side":0})", w, gd, nullptr, bcfg);
        const bool no_leak = obs0.find(R"("visible_enemy_units":[])") != std::string::npos &&
                             obs0.find(R"("visible_enemy_buildings":[])") != std::string::npos;
        check(no_leak, "ai_bridge: observe strictly respects fog of war (no shrouded enemy leak)");

        // Find side 0 MCV and deploy it via JSON-RPC orders + step
        int mcv_id = 0;
        for (const auto& u : w.mission.units) {
            if (u.alive && u.side == 0 && u.type < gd.units.size() && gd.units[u.type].behavior == 6) {
                mcv_id = u.id;
                break;
            }
        }
        const std::string dep_req =
            R"({"cmd":"orders","side":0,"actions":[{"op":"deploy","unit_id":)" + std::to_string(mcv_id) + R"(}]})";
        const std::string dep_res = ab::handle_request(dep_req, w, gd, nullptr, bcfg);
        (void)ab::handle_request(R"({"cmd":"step","ticks":80})", w, gd, nullptr, bcfg);

        bool has_cy = false;
        for (const auto& b : w.mission.buildings) {
            if (b.alive && b.side == 0 && b.type < gd.buildings.size() && gd.buildings[b.type].behavior == 2) {
                has_cy = true;
                break;
            }
        }
        check(mcv_id > 0 && dep_res.find(R"("accepted":1)") != std::string::npos && has_cy,
              "ai_bridge: JSON-RPC deploy MCV + step produces a Construction Yard");

        // Pick a Wind Trap (power_delta < 0) from side 0's bldg_list, build it, and auto-place it
        int wind_type = -1;
        const auto& ec0 = w.economy[0];
        for (int i = 0; i < ec0.bldg_list_n; ++i) {
            const int bt = ec0.bldg_list[static_cast<size_t>(i)];
            if (bt >= 0 && bt < static_cast<int>(gd.buildings.size()) && gd.buildings[static_cast<size_t>(bt)].power_delta < 0) {
                wind_type = bt;
                break;
            }
        }
        bool placed_wind = false;
        if (wind_type >= 0) {
            const std::string spots_res = ab::handle_request(
                R"({"cmd":"find_build_spots","side":0,"building_type":)" + std::to_string(wind_type) + R"(})",
                w, gd, nullptr, bcfg);
            const std::string start_res = ab::handle_request(
                R"({"cmd":"orders","side":0,"actions":[{"op":"start_building","type":)" + std::to_string(wind_type) + R"(}]})",
                w, gd, nullptr, bcfg);
            for (int i = 0; i < 12 && !w.economy[0].bldg_queue.done(); ++i) {
                (void)ab::handle_request(R"({"cmd":"step","ticks":60})", w, gd, nullptr, bcfg);
            }
            const int pwr_before = w.economy[0].power_generated;
            const std::string place_res = ab::handle_request(
                R"({"cmd":"orders","side":0,"actions":[{"op":"place_building","type":)" + std::to_string(wind_type) + R"(}]})",
                w, gd, nullptr, bcfg);
            (void)ab::handle_request(R"({"cmd":"step","ticks":20})", w, gd, nullptr, bcfg);
            const int pwr_after = w.economy[0].power_generated;
            placed_wind = spots_res.find(R"("spots":[[)") != std::string::npos &&
                          start_res.find(R"("accepted":1)") != std::string::npos &&
                          place_res.find(R"("accepted":1)") != std::string::npos &&
                          pwr_after > pwr_before;
            std::printf("  [Info] ai_bridge: wind_type=%d pwr %d -> %d\n", wind_type, pwr_before, pwr_after);
        }
        check(placed_wind, "ai_bridge: JSON-RPC start_building + auto-spot place_building raises power");
    }
}

}  // namespace d2k_selftest
