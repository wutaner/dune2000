#pragma once

#include "platform/video.h"

#include "game/hud_layout.h"
#include "game/world.h"
#include "platform/audio.h"

#include <SDL3/SDL.h>
#include <string>
#include <vector>

namespace d2k {
class VideoSDL3;
}

namespace d2k::app {

int sdl_key_to_vk(SDL_Keycode k);
std::string get_executable_dir();
std::string resolve_data_dir(const std::string& explicit_dir);
#ifdef D2K_ENGINE_ONLY
struct EngineDataSelection {
    std::string path;
    bool picked = false;
    bool cancelled = false;
    bool from_cache = false;
};
EngineDataSelection locate_engine_data(const std::string& requested, bool interactive);
void remember_engine_data(const std::string& path);
void report_invalid_engine_data(const EngineDataSelection& selection);
#endif
void read_ini_resolution(const std::string& ini_path, int& w, int& h);
// CSide::CenterBase 0x46cf10: centre the camera on the local side's base (or its units)
void center_camera_on_base(d2k::GameWorld& world, const d2k::GameData& gd, const d2k::HudLayout& hud, int& cx, int& cy,
                           bool select_mcv = false);
std::string resolve_movies_dir(const std::string& data_dir);
void blit_vqa_aspect_preserved(d2k::Framebuffer& fb, const std::vector<uint16_t>& vqa_px, int vw, int vh);
void play_vqa_sequence(const std::string& movies_dir, const std::vector<std::string>& stems, d2k::VideoSDL3& video,
                       d2k::Framebuffer& fb, d2k::AudioEngine& audio, bool& io_running);

}  // namespace d2k::app
