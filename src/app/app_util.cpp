#include "app/app_util.h"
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

#ifdef __APPLE__
#include <mach-o/dyld.h>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace d2k::app {

// Windows virtual-key code of an SDL key: what 0x8fcd20 receives as param_1 (WM_KEYDOWN / WM_KEYUP wParam).
// [platform] only the keys an SDL keycode names unambiguously; anything else gives 0 (no hook call).
int sdl_key_to_vk(SDL_Keycode k) {
    if (k >= SDLK_A && k <= SDLK_Z) return 0x41 + static_cast<int>(k - SDLK_A);
    if (k >= SDLK_0 && k <= SDLK_9) return 0x30 + static_cast<int>(k - SDLK_0);
    if (k >= SDLK_F1 && k <= SDLK_F12) return 0x70 + static_cast<int>(k - SDLK_F1);
    if (k >= SDLK_KP_1 && k <= SDLK_KP_9) return 0x61 + static_cast<int>(k - SDLK_KP_1);
    switch (k) {
        case SDLK_KP_0: return 0x60;
        case SDLK_BACKSPACE: return 0x08; case SDLK_TAB: return 0x09; case SDLK_RETURN: return 0x0d;
        case SDLK_LSHIFT: case SDLK_RSHIFT: return 0x10; case SDLK_LCTRL: case SDLK_RCTRL: return 0x11;
        case SDLK_LALT: case SDLK_RALT: return 0x12; case SDLK_PAUSE: return 0x13; case SDLK_CAPSLOCK: return 0x14;
        case SDLK_ESCAPE: return 0x1b; case SDLK_SPACE: return 0x20; case SDLK_PAGEUP: return 0x21;
        case SDLK_PAGEDOWN: return 0x22; case SDLK_END: return 0x23; case SDLK_HOME: return 0x24;
        case SDLK_LEFT: return 0x25; case SDLK_UP: return 0x26; case SDLK_RIGHT: return 0x27; case SDLK_DOWN: return 0x28;
        case SDLK_INSERT: return 0x2d; case SDLK_DELETE: return 0x2e;
        case SDLK_KP_MULTIPLY: return 0x6a; case SDLK_KP_PLUS: return 0x6b; case SDLK_KP_MINUS: return 0x6d;
        case SDLK_KP_PERIOD: return 0x6e; case SDLK_KP_DIVIDE: return 0x6f;
        case SDLK_SEMICOLON: return 0xba; case SDLK_EQUALS: return 0xbb; case SDLK_COMMA: return 0xbc;
        case SDLK_MINUS: return 0xbd; case SDLK_PERIOD: return 0xbe; case SDLK_SLASH: return 0xbf;
        case SDLK_GRAVE: return 0xc0; case SDLK_LEFTBRACKET: return 0xdb; case SDLK_BACKSLASH: return 0xdc;
        case SDLK_RIGHTBRACKET: return 0xdd; case SDLK_APOSTROPHE: return 0xde;
        default: return 0;
    }
}

std::string get_executable_dir() {
#ifdef __APPLE__
    uint32_t sz = 0;
    _NSGetExecutablePath(nullptr, &sz);
    if (sz > 0) {
        std::string buf(sz, '\0');
        if (_NSGetExecutablePath(buf.data(), &sz) == 0) {
            std::error_code ec;
            auto p = std::filesystem::weakly_canonical(std::filesystem::path(buf.c_str()), ec);
            if (!ec) return p.parent_path().string();
        }
    }
#elif defined(_WIN32)
    char buf[MAX_PATH] = {};
    const DWORD len = ::GetModuleFileNameA(nullptr, buf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        std::error_code ec;
        auto p = std::filesystem::weakly_canonical(std::filesystem::path(buf), ec);
        if (!ec) return p.parent_path().string();
    }
#elif defined(__linux__)
    std::error_code ec;
    auto p = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (!ec) return p.parent_path().string();
#endif
    return ".";
}

std::string resolve_data_dir(const std::string& explicit_dir) {
    namespace fs = std::filesystem;
    std::error_code ec;
    auto is_valid_data = [&](const fs::path& p) {
        return fs::exists(p / "R16" / "DATA.R16", ec) || fs::exists(p / "bin" / "Templates.bin", ec);
    };

    if (!explicit_dir.empty() && is_valid_data(explicit_dir)) {
        return explicit_dir;
    }

    const fs::path exe_dir = get_executable_dir();
    const std::vector<fs::path> candidates = {
        exe_dir / "../Resources/data",
        exe_dir / "data",
#if defined(__APPLE__) && defined(D2K_ENGINE_ONLY)
        exe_dir / "../../../data",  // beside the .app, outside its signed bundle
#endif
#ifdef __linux__
        exe_dir / "../share/dune2000/data",
#endif
        fs::path("data"),
        fs::path("game/data"),
        exe_dir / "../game/data",
        exe_dir / "game/data",
    };
    for (const auto& c : candidates) {
        if (is_valid_data(c)) {
            return fs::weakly_canonical(c, ec).string();
        }
    }
    return explicit_dir.empty() ? "game/data" : explicit_dir;
}

void center_camera_on_base(d2k::GameWorld& world, const d2k::GameData& gd,
                           const d2k::HudLayout& hud, int& cx, int& cy, bool select_mcv) {
    // Port of CSide::CenterBase (FUN_0046cf10):
    // 1. Inspects ONLY player_side() buildings (primary ConYard first, else lowest building_group) — NEVER enemy buildings
    // 2. If player owns 0 buildings, inspects ONLY player_side() non-airlifted units, preferring MCV (behavior == 6),
    //    and if select_mcv == true ([H] hotkey at 0x8dc980:1551), deselects all and selects that fallback unit
    auto& mission = world.mission;
    const uint8_t ps = world.player_side();
    const int max_cx = std::max(0, static_cast<int>(mission.width) * 32 - hud.view_w);
    const int max_cy = std::max(0, static_cast<int>(mission.height) * 32 - hud.view_h);

    const d2k::BuildingEntity* target_b = world.find_primary_building_of_behavior(ps, 2, gd);
    int best_grp = 9999;
    if (!target_b) {
        for (const auto& b : mission.buildings) {
            if (!b.alive || b.side != ps || b.type >= gd.buildings.size()) continue;
            const auto& bt = gd.buildings[b.type];
            if (bt.behavior == 15) continue;
            if (!target_b || static_cast<int>(bt.building_group) < best_grp) {
                target_b = &b;
                best_grp = static_cast<int>(bt.building_group);
            }
        }
    }
    if (target_b) {
        const auto& bt = gd.buildings[target_b->type];
        const int px = target_b->tile_x * 32 + bt.tiles_w * 16;
        const int py = target_b->tile_y * 32 + bt.tiles_h * 16;
        cx = std::clamp(px - hud.view_w / 2, 0, max_cx);
        cy = std::clamp(py - hud.view_h / 2, 0, max_cy);
    } else {
        d2k::UnitEntity* target_u = nullptr;
        for (auto& u : mission.units) {
            if (!u.alive || u.airlifted || u.side != ps || u.type >= gd.units.size()) continue;
            const uint8_t beh = gd.units[u.type].behavior;
            if (beh == 5 || beh == 2) continue;
            if (beh == 6) { target_u = &u; break; }
            if (!target_u) target_u = &u;
        }
        if (target_u) {
            cx = std::clamp((target_u->x_fp >> 16) - hud.view_w / 2, 0, max_cx);
            cy = std::clamp((target_u->y_fp >> 16) - hud.view_h / 2, 0, max_cy);
            if (select_mcv) {
                world.deselect_all();
                target_u->selected = true;
            }
        }
    }
}

void read_ini_resolution(const std::string& ini_path, int& w, int& h) {
    std::ifstream f(ini_path);
    if (!f) return;
    std::string line;
    int iw = 0, ih = 0;
    while (std::getline(f, line)) {
        if (line.rfind("GameWidth=", 0) == 0) iw = std::atoi(line.c_str() + 10);
        else if (line.rfind("GameHeight=", 0) == 0) ih = std::atoi(line.c_str() + 11);
    }
    // Only override HD default if user explicitly configured a higher resolution in dune2000.ini
    if (iw > 640 && ih > 400 && iw <= d2k::kMaxGameResW && ih <= d2k::kMaxGameResH) {
        w = iw;
        h = ih;
    }
}

std::string resolve_movies_dir(const std::string& data_dir) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dp(data_dir);
    const fs::path exe_dir = get_executable_dir();
    const std::vector<fs::path> cands = {
        dp.parent_path() / "movies",
        dp / "movies",
        exe_dir / "../Resources/movies",
        fs::path("game/movies"),
    };
    for (const auto& c : cands) {
        if (fs::is_directory(c, ec)) return c.string();
    }
    return (dp.parent_path() / "movies").string();
}

void blit_vqa_aspect_preserved(d2k::Framebuffer& fb, const std::vector<uint16_t>& vqa_px, int vw, int vh) {
    fb.clear(0);
    if (vw <= 0 || vh <= 0 || vqa_px.size() < static_cast<size_t>(vw) * vh) return;
    const int sw = fb.width();
    const int sh = fb.height();
    // Classic Dune 2000 VQAs (640x400 or 320x200) display at 16:10 (640x400 logical aspect); preserve exact aspect
    const float scale = std::min(static_cast<float>(sw) / static_cast<float>(vw),
                                 static_cast<float>(sh) / static_cast<float>(vh));
    const int dw = std::max(1, static_cast<int>(std::lround(vw * scale)));
    const int dh = std::max(1, static_cast<int>(std::lround(vh * scale)));
    const int ox = (sw - dw) / 2;
    const int oy = (sh - dh) / 2;
    uint16_t* dst = fb.pixels16();
    for (int dy = 0; dy < dh; ++dy) {
        const int py = oy + dy;
        if (py < 0 || py >= sh) continue;
        const int sy = std::min(vh - 1, (dy * vh) / dh);
        const uint16_t* srow = vqa_px.data() + sy * vw;
        uint16_t* drow = dst + py * sw;
        for (int dx = 0; dx < dw; ++dx) {
            const int px = ox + dx;
            if (px < 0 || px >= sw) continue;
            drow[px] = srow[std::min(vw - 1, (dx * vw) / dw)];
        }
    }
}

void play_vqa_sequence(const std::string& movies_dir,
                       const std::vector<std::string>& stems,
                       d2k::VideoSDL3& video,
                       d2k::Framebuffer& fb,
                       d2k::AudioEngine& audio,
                       bool& io_running) {
    namespace fs = std::filesystem;
    std::error_code ec;
    for (const auto& stem : stems) {
        if (!io_running || stem.empty()) break;
        std::string found_path;
        std::string target = stem;
        for (char& c : target) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (target.find(".VQA") == std::string::npos) target += ".VQA";
        for (const auto& entry : fs::directory_iterator(movies_dir, ec)) {
            std::string fn = entry.path().filename().string();
            for (char& c : fn) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            if (fn == target) {
                found_path = entry.path().string();
                break;
            }
        }
        if (found_path.empty()) continue;

        d2k::VqaPlayer vqa;
        if (!vqa.open(found_path)) continue;  // 0-byte placeholder -> instant 0 ms no-op

        audio.stop_music();
        audio.clear_vqa_audio();

        std::vector<uint16_t> frame_px;
        std::vector<int16_t> audio_pcm;
        int vw = 0, vh = 0;
        const double frame_ms = 1000.0 / static_cast<double>(std::max(1, vqa.fps()));
        const uint64_t start_ms = SDL_GetTicks();
        int frame_idx = 0;
        bool skipped = false;

        while (io_running && !skipped && vqa.next_frame(frame_px, vw, vh, &audio_pcm)) {
            if (!audio_pcm.empty() && vqa.has_audio()) {
                audio.queue_vqa_audio(audio_pcm.data(), audio_pcm.size(), vqa.audio_rate(), vqa.audio_channels());
            }
            blit_vqa_aspect_preserved(fb, frame_px, vw, vh);
            video.present(fb);
            ++frame_idx;

            const uint64_t target_ms = start_ms + static_cast<uint64_t>(frame_idx * frame_ms);
            while (io_running && !skipped) {
                SDL_Event ev;
                while (SDL_PollEvent(&ev)) {
                    if (ev.type == SDL_EVENT_QUIT) {
                        io_running = false;
                        break;
                    }
                    if ((ev.type == SDL_EVENT_KEY_DOWN &&
                         (ev.key.key == SDLK_ESCAPE || ev.key.key == SDLK_SPACE || ev.key.key == SDLK_RETURN)) ||
                        (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button == SDL_BUTTON_LEFT)) {
                        skipped = true;
                        break;
                    }
                }
                const uint64_t now = SDL_GetTicks();
                if (now >= target_ms) break;
                SDL_Delay(1);
            }
        }
        audio.clear_vqa_audio();
    }
}

}  // namespace d2k::app
