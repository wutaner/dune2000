#pragma once

#include "assets/font.h"
#include "game/hud_layout.h"
#include "game/ui_screens.h"
#include "game/world.h"
#include "platform/net_multiplayer.h"
#include "platform/video.h"

#include <string>

namespace d2k::app {

// What the headless dump (--dump-ppm / --dump-screen) needs from main(): its options and the objects main set up.
struct ScreenDumpContext {
    const std::string& data_dir;
    const std::string& mission_code;
    const std::string& dump_ppm;
    const std::string& dump_screen;
    bool explicit_res;
    bool demo_placement;
    int res_w;
    int res_h;
    int sim_ticks;
    d2k::GameData& gd;
    d2k::DuneFont& font_small;
    d2k::DuneFont& font_large;
    d2k::UiManager& ui;
    d2k::LockstepSession& mp_session;
    d2k::GameWorld& world;
    d2k::HudLayout& hud;
    d2k::RawImage16& hd_uibb;
    d2k::Framebuffer& fb;
    d2k::Framebuffer& menu_fb;
    d2k::Framebuffer& menu_hd_fb;
    int& cam_x;
    int& cam_y;
};

// Renders the requested screen, saves it and returns the process exit code.
int run_screen_dump(ScreenDumpContext& c);

}  // namespace d2k::app
