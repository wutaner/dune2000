cmake_minimum_required(VERSION 3.24)
project(mac_dune2000 LANGUAGES C CXX)

option(D2K_ENGINE_ONLY "Enable the first-run data folder picker for standalone engine builds" ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(APPLE)
    list(APPEND CMAKE_PREFIX_PATH "/opt/homebrew" "/opt/homebrew/opt/sdl3")
endif()
find_package(SDL3 REQUIRED CONFIG)

add_executable(mac-dune2000
    src/main.cpp
    src/app/ai_bridge.cpp
    src/ai_league/team_match.cpp
    src/ai_league/team_arena.cpp
    src/ai_league/arena.cpp
    src/ai_league/builtin_ai.cpp
    src/ai_league/bots/v1_gemini.cpp
    src/ai_league/bots/v2_openai.cpp
    src/ai_league/bots/v3_gemini.cpp
    src/ai_league/bots/v4_openai.cpp
    src/ai_league/bots/s2_v1_gemini.cpp
    src/ai_league/bots/s2_v2_openai.cpp
    src/ai_league/bots/s2_v3_gemini.cpp
    src/ai_league/bots/s2_v4_openai.cpp
    src/ai_league/bots/s2_v6_openai_b.cpp
    src/ai_league/bots/s2_v5_openai_a.cpp
    src/ai_league/bots/s2_v7_openai_a.cpp
    src/ai_league/bots/s2_v8_openai_b.cpp
    src/ai_league/bots/s3_v1_openai.cpp
    src/ai_league/bots/s3_v1_solo_openai.cpp
    src/ai_league/bots/s3_v2_openai.cpp
    src/ai_league/bots/s3_v3_openai.cpp
    src/ai_league/bots/s3_v4_gemini.cpp
    src/ai_league/bots/s3_v5_gemini.cpp
    src/ai_league/bots/s3_v6_apex.cpp
    src/app/app_util.cpp
    src/app/screen_dump.cpp
    src/selftest/bench.cpp
    src/selftest/self_test.cpp
    src/selftest/suite_basics.cpp
    src/selftest/suite_late.cpp
    src/selftest/suite_modules_1_6.cpp
    src/selftest/suite_modules_7_13.cpp
    src/selftest/suite_modules_d.cpp
    src/selftest/suite_phase4.cpp
    src/selftest/suite_sound_score.cpp
    src/selftest/test_orig_ai.cpp
    src/selftest/test_orig_ai_military.cpp
    src/selftest/test_orig_air.cpp
    src/selftest/test_orig_building.cpp
    src/selftest/test_orig_combat.cpp
    src/selftest/test_orig_events.cpp
    src/selftest/test_orig_events_9b.cpp
    src/selftest/test_orig_events_9c.cpp
    src/selftest/test_orig_input.cpp
    src/selftest/test_orig_map.cpp
    src/selftest/test_orig_move.cpp
    src/selftest/test_orig_orders.cpp
    src/selftest/test_orig_path.cpp
    src/selftest/test_orig_production.cpp
    src/selftest/test_orig_render.cpp
    src/selftest/test_team_arena.cpp
    src/selftest/test_robustness.cpp
    src/selftest/test_ai_bridge.cpp
    src/selftest/test_builtin_ai.cpp
    src/selftest/test_orig_states.cpp
    src/platform/video_sdl3.cpp
    src/platform/audio_sdl3.cpp
    src/platform/net_multiplayer.cpp
    src/assets/r16.cpp
    src/assets/font.cpp
    src/assets/templates.cpp
    src/assets/mission.cpp
    src/assets/vqa.cpp
    src/game/world.cpp
    src/game/orig_path.cpp
    src/game/orig_map.cpp
    src/game/orig_move.cpp
    src/game/orig_combat.cpp
    src/game/orig_states.cpp
    src/game/orig_building.cpp
    src/game/orig_air.cpp
    src/game/orig_orders.cpp
    src/game/orig_ai.cpp
    src/game/orig_events.cpp
    src/game/orig_production.cpp
    src/game/orig_input.cpp
    src/game/modern_input.cpp
    src/game/orig_render.cpp
    src/game/renderer.cpp
    src/game/save_load.cpp
    src/game/ui_screens.cpp
)

target_include_directories(mac-dune2000 PRIVATE src)
target_link_libraries(mac-dune2000 PRIVATE SDL3::SDL3)
if(D2K_ENGINE_ONLY)
    target_sources(mac-dune2000 PRIVATE src/app/engine_data.cpp)
    target_compile_definitions(mac-dune2000 PRIVATE D2K_ENGINE_ONLY=1)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set_target_properties(mac-dune2000 PROPERTIES OUTPUT_NAME dune2000)
    include(GNUInstallDirs)
    install(TARGETS mac-dune2000 RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(FILES src/platform/io.github.wutaner.dune2000.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES src/platform/dune2000.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/512x512/apps
            RENAME io.github.wutaner.dune2000.png)
    install(FILES LICENSE README.md DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/dune2000)
endif()
if(WIN32)
    enable_language(RC)
    target_sources(mac-dune2000 PRIVATE src/platform/win32_app.rc)
    target_link_libraries(mac-dune2000 PRIVATE ws2_32 iphlpapi)
    set_target_properties(mac-dune2000 PROPERTIES
        OUTPUT_NAME "Dune2000"
        WIN32_EXECUTABLE TRUE
    )
    if(MINGW)
        target_link_options(mac-dune2000 PRIVATE -static -s)
    endif()
endif()

if(MSVC)
    target_compile_options(mac-dune2000 PRIVATE /W4 /wd4100 /fp:precise)
else()
    target_compile_options(mac-dune2000 PRIVATE -Wall -Wextra -Wno-unused-parameter -ffp-contract=off)
endif()

# Single-file zero-dependency Public Room Directory & CnCNet5-compatible UDP NAT Relay Server
add_executable(d2k-relay
    tools/d2k_relay_server.cpp
)
if(WIN32)
    target_link_libraries(d2k-relay PRIVATE ws2_32)
    if(MINGW)
        target_link_options(d2k-relay PRIVATE -static -s)
    endif()
endif()
if(MSVC)
    target_compile_options(d2k-relay PRIVATE /W4 /wd4100)
else()
    target_compile_options(d2k-relay PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
