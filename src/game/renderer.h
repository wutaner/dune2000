#pragma once

#include "assets/font.h"
#include "assets/r16.h"
#include "assets/templates.h"
#include "game/hud_layout.h"
#include "game/world.h"
#include "platform/video.h"

namespace d2k {

struct RenderInput {
    int cam_x = 0;
    int cam_y = 0;
    int mouse_x = 320;
    int mouse_y = 200;
    bool dragging = false;
    int drag_x0 = 0;
    int drag_y0 = 0;
    bool ctrl_held = false;
    bool alt_held = false;
    bool mouse_in_window = true;
    bool mouse_left_down = false;
    int mouse_still_ticks = 0;  // >17 stationary frames reveals viewport entity/terrain tooltip (0x8dac70:320)
    const char* player_name = nullptr;  // Player display name for FUN_00425c60 radar score/stats view
    uint64_t render_ms = 0;     // Gruntmods ~60 FPS render clock (0x8fde30) for cursor spin (0x423a20) & Ready pulse (0x426e80)
    bool is_fullscreen = false; // unused by the cursor since step 10 (orig_input.cpp)
    uint8_t key_scroll_mask = 0;// unused since step 10 (scroll cursors come from orig_8dc980_scroll_frame)
    bool show_debug_info = false;// DAT_004eb008 == 0 debug-only unselected group digits & stats page 2
    bool chat_prompt_open = false;       // gamemsg.uil in-game chat overlay at (10,22) + (140,22)
    const char* chat_recipient = nullptr;// "All : " or "<Player> : "
    const char* chat_buffer = nullptr;   // Active chat message input (MaxCharacters 64)
    int cursor_id = 0;                   // DAT_00798540 from originput::orig_8dc980_cursor / scroll (0x8dc0e0 id)
    char hotkey_menu = 0;                // [modern] 'B' / 'U' menu open: each icon shows its letter
    bool draw_cursor = true;             // false: the caller draws overlays (win / lose box) first, then
                                         // draw_world_cursor, so the cursor stays on top
};

void render_world(
    Framebuffer& fb,
    const GameData& gd,
    const RawImage16& hd_uibb,
    const HudLayout& hud,
    const DuneFont& font_small,
    const DuneFont& font_large,
    const GameWorld& world,
    const RenderInput& in
);

// The MOUSE.R16 cursor render_world draws last (step 16); for callers that set in.draw_cursor = false.
void draw_world_cursor(Framebuffer& fb, const GameData& gd, const GameWorld& world, const RenderInput& in);

}  // namespace d2k
