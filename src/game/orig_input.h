// orig_input.h — port of the original DUNE2000.DAT (Gruntmods 1.6.7) per-frame input handler
// HandleGameLoopEvents 0x8dc980 (roadmap step 10): cursor choice, map scrolling, mouse and hotkey orders.
// Evidence: re/decompiled/functions/0x8dc980.c line numbers and the small helpers it calls, quoted next to
// each ported line in orig_input.cpp. Default hotkeys: binary dwords 0x986170..0x986430 (read in 0x8feb70,
// mapped to canonical VKs by 0x8fcd20); every key is listed in kHotkeys below.
//
// Layer: `orders` (it only decides which order node to build and when; the nodes are packed by
// origorders::pack_* and run by ProcessOrder 0x457810) plus `presentation` (cursor, camera, voices).
// None of this is authoritative simulation state: the selection bits, cursor, camera, mouse mode and the
// bookmarks are client-side, as in the original.
//
// Ported functions:
//   0x8dc980 cursor tree (.c:91-360)           -> orig_8dc980_cursor
//   0x8dc980 map scroll (.c:362-463)           -> orig_8dc980_scroll_frame
//   0x8dc980 sidebar keys / wheel (.c:464-491) -> orig_8dc980_sidebar_frame
//   0x8dc980 radar drag (.c:492-512)           -> orig_8dc980_radar_drag_frame
//   0x8dc980 right press (.c:513-651)          -> orig_8dc980_right_press
//   0x8dc980 left press (.c:666-674)           -> orig_8dc980_left_press (box start; sidebar buttons stay in main.cpp)
//   0x8dc980 left release (.c:860-1479)        -> orig_8dc980_left_release
//   0x8dc980 hotkeys (.c:1509-1578)            -> orig_8dc980_hotkey
//   0x8dc980 bookmarks + teams (.c:1579-1687)  -> orig_8dc980_held_keys_frame
//   0x4a57c0 / 0x4a5830 / 0x4a5860 / 0x4a58b0 / 0x4a58f0 / 0x4a5940 / 0x4a5980 / 0x4a59c0 / 0x4a5a10 /
//   0x4a57f0 / 0x8dc920 selection queries; 0x4a5270 / 0x4a5640 square queries; 0x4a5790 / 0x4a5a50 /
//   0x4a5ab0 / 0x4a5ae0 / 0x46cb40 / 0x44b170 / 0x4a5de0 selection writers; 0x4a5c00 / 0x4a5cd0 /
//   0x46cbd0 camera; 0x49f240 selection voice.
#pragma once

#include <array>
#include <cstdint>

namespace d2k {

struct GameWorld;
struct GameData;
struct HudLayout;
struct UnitEntity;
struct BuildingEntity;
class AudioEngine;

namespace originput {

// DAT_00516438 mouse mode (0x8dc980.c:966-971, 1213-1466). Kept in GameWorld's client flags.
enum : int { kModeNormal = 0, kModePlace = 1, kModeRepair = 2, kModeSell = 3, kModeAirstrike = 4, kModeDeathHand = 5 };
int mouse_mode(const GameWorld& w);
void set_mouse_mode(GameWorld& w, int mode);

// Cursor ids passed to 0x8dc0e0 (MOUSE.R16 group = id).
enum : int {
    kCurNormal = 0, kCurMove = 1, kCurAttack = 2, kCurNoMove = 3, kCurEnter = 4, kCurSelect = 5, kCurRadar = 6,
    kCurNoSell = 7, kCurNoRepair = 8, kCurAirstrike = 9, kCurSell = 10, kCurRepair = 11, kCurDeploy = 12,
    kCurNoDeploy = 13, kCurDeathHand = 0x1e, kCurSabotage = 0x1f, kCurInfantryOnly = 0x20
};

// Canonical virtual keys of 0x8fcd20 and the default binding of each (binary 0x986170..0x986430).
enum : int {
    kVkSelectAll = 0x45, kVkScatter = 0x58, kVkCenterNext = 0x4e, kVkRepair = 0x54, kVkSell = 0x59, kVkGuard = 0x47,
    kVkCenterBase = 0x48, kVkStop = 0x53, kVkAlliance = 0x41, kVkRetreat = 0x52, kVkPrimary = 0x50, kVkHome = 0x24,
    kVkDraw = 0x44
};

// Screen state the original reads from globals.
struct Frame {
    int mouse_x = 0, mouse_y = 0;   // DAT_004eb048 / DAT_004eb04c
    bool ctrl = false;              // DAT_00797e89
    bool alt = false;               // DAT_00797e8a
    bool shift = false;             // DAT_00797e88
    bool mouse_in_window = true;    // [platform] no edge scroll while the pointer is outside the window
};

// Client-side state of 0x8dc980 that persists between frames.
struct State {
    int cursor = 0;                          // DAT_00798540
    bool box = false;                        // DAT_00516458
    int box_x = 0, box_y = 0;                // DAT_00516450 / DAT_00516454 (world pixels)
    std::array<uint8_t, 10> team_latch{};    // DAT_005165b0[10]
    std::array<int, 4> bm_x{}, bm_y{};       // DAT_0051645c.. (bss, never cleared: unsaved bookmarks are 0,0)
    bool wheel_down = false;                 // DAT_009a02a0
    bool wheel_up = false;                   // DAT_009a02b0
    bool key_down_held = false;              // DAT_00797ea0 (VK_DOWN, SidebarDown)
    bool key_up_held = false;                // DAT_00797e9e (VK_UP, SidebarUp)
    bool slow_sidebar = false;               // DAT_009a0250 SlowSideBarScrolling (binary default 0)
    int frame_ms_accum = 0;                  // [platform] 16 ms frame clock of 0x8fde30 (disasm 0x8fde3f add eax,0x10)
};

// ---- selection queries (player side DAT_00798544) ----
bool orig_4a57c0_any_selected_unit(const GameWorld& w);
int orig_4a5860_first_selected_turret(const GameWorld& w, const GameData& gd);    // building index or -1
bool orig_4a5830_any_selected_building(const GameWorld& w);
bool orig_4a58b0_any_selected_armed(const GameWorld& w, const GameData& gd);
bool orig_4a58f0_any_selected_armed_except(const GameWorld& w, const GameData& gd, int unit_index);
bool orig_4a5940_any_selected_not_infantry(const GameWorld& w, const GameData& gd);
bool orig_4a5980_any_selected_infantry(const GameWorld& w, const GameData& gd);
bool orig_4a59c0_all_selected_behavior(const GameWorld& w, const GameData& gd, uint8_t beh);
bool orig_4a5a10_any_selected_crusher(const GameWorld& w, const GameData& gd);
bool orig_4a57f0_any_selected_behavior(const GameWorld& w, const GameData& gd, uint8_t beh);
bool orig_8dc920_any_selected_armed_not_eng_sab(const GameWorld& w, const GameData& gd);

// 0x4a5270(px, py, &side, &idx, skip_cloaked): unit index or -1; *side = tile side or 0xff.
int orig_4a5270_unit_at(const GameWorld& w, const GameData& gd, uint32_t px, uint32_t py, uint8_t* side, bool skip_cloaked);
// 0x4a5640(x, y, ..): building index covering the square (tile bit 0x10, owner from the tile side bits) or -1.
int orig_4a5640_building_at(const GameWorld& w, const GameData& gd, int x, int y);

// ---- selection writers ----
void orig_4a5790_deselect_all(GameWorld& w);
void orig_4a5a50_select_unit(GameWorld& w, int unit_index, bool toggle);
void orig_4a5ab0_select_building(GameWorld& w, int bldg_index);
bool orig_4a5ae0_box_select(GameWorld& w, int x0, int y0, int x1, int y1);
bool orig_46cb40_select_team(GameWorld& w, int team, bool exclusive);
void orig_44b170_assign_team(GameWorld& w, int team);
void orig_4a5de0_select_next(GameWorld& w);
// camera (in/out: camera pixels); view size from the HUD
bool orig_4a5c00_center_units(const GameWorld& w, const HudLayout& hud, int& cam_x, int& cam_y);
bool orig_4a5cd0_center_buildings(const GameWorld& w, const GameData& gd, const HudLayout& hud, int& cam_x, int& cam_y);
void orig_46cbd0_center_team(const GameWorld& w, const HudLayout& hud, int team, int& cam_x, int& cam_y);
// 0x49f240(confirm): voice of the selected unit with the highest +0xa4 (last tie wins), variant tick % 3,
// house slot of the player (houses >= 3 use slot 2, Gruntmods 0x8fc400).
void orig_49f240_selection_voice(const GameWorld& w, const GameData& gd, AudioEngine* audio, bool confirm);

// ---- frame handler parts ----
// Roadmap 9c: the engine hooks of the input layer (0x8e71a0, orig_events.cpp). Both run the hook block on the
// local machine as in the original; in multiplayer they are not run (a block would change the simulation
// outside the lockstep).
// 0x8fcd20.c:9-19: in a game, the local side no observer (+0x110 == 0) and the key not the Esc binding
// (DAT_00986320): hook 1 (down) / 2 (up) with a1 = raw virtual key (VK_LBUTTON 1 / VK_RBUTTON 2 for the mouse
// buttons); a non-zero result swallows the key. Returns true when swallowed.
bool orig_8fcd20_key_hook(GameWorld& w, const GameData& gd, AudioEngine* audio, int vk, bool down);
// 0x8dc0e0(cursor): the local side no observer -> the cursor is hook 3's result (a0 = cursor).
int orig_8dc0e0_cursor_hook(GameWorld& w, const GameData& gd, AudioEngine* audio, int cursor);
// .c:91-360. Returns the id passed to 0x8dc0e0; keeps `st.cursor` while a box is open (.c:100).
int orig_8dc980_cursor(const GameWorld& w, const GameData& gd, const HudLayout& hud, const Frame& f, int cam_x, int cam_y,
                       const State& st);
// .c:362-463: one original frame of scrolling. keys: numpad 5/2/1/3 held (ScrollUp/Down/Left/Right).
// `rate` = ScrollRate (DAT_004eb030); `edge` = edge band in pixels (1 = original).
void orig_8dc980_scroll_frame(const GameWorld& w, const HudLayout& hud, const Frame& f, bool k_up, bool k_down,
                              bool k_left, bool k_right, int rate, int edge, int& cam_x, int& cam_y, State& st);
// .c:464-491: one original frame of sidebar key / wheel scrolling (both columns at once, no sound).
void orig_8dc980_sidebar_frame(GameWorld& w, const HudLayout& hud, State& st);
// .c:492-512: left button held over the radar with nothing selected -> camera follows.
void orig_8dc980_radar_drag_frame(const GameWorld& w, const GameData& gd, const HudLayout& hud, const Frame& f,
                                  bool left_held, int& cam_x, int& cam_y, const State& st);
// .c:513-651: right button pressed (`radar_hit` from the caller's sidebar check order).
void orig_8dc980_right_press(GameWorld& w, const GameData& gd, const HudLayout& hud, const Frame& f, State& st,
                             AudioEngine* audio);
// .c:666-674: left button pressed: opens the selection box when inside the viewport.
void orig_8dc980_left_press(const HudLayout& hud, const Frame& f, int cam_x, int cam_y, State& st);
// .c:860-1479: left button released at (rel_x, rel_y) (DAT_00798388/0079838c).
void orig_8dc980_left_release(GameWorld& w, const GameData& gd, const HudLayout& hud, const Frame& f, int rel_x,
                              int rel_y, int cam_x, int cam_y, State& st, AudioEngine* audio);
// .c:1509-1578: one single-press hotkey (canonical VK). Returns true if the key is an original hotkey.
// Left-column building icon release (.c:930-944) for list index i (= row + bldg_scroll): pick the building, or
// enter placement when the one being built is ready. Also used by the [modern] B / Q hotkeys.
void orig_bldg_icon_click(GameWorld& w, int i);

bool orig_8dc980_hotkey(GameWorld& w, const GameData& gd, const HudLayout& hud, int vk, int& cam_x, int& cam_y,
                        State& st, AudioEngine* audio);
// .c:1579-1687: bookmarks F9..F12 and teams '0'..'9' while held (every frame).
void orig_8dc980_held_keys_frame(GameWorld& w, const GameData& gd, const HudLayout& hud, const Frame& f,
                                 const std::array<bool, 4>& bookmark_held, const std::array<bool, 10>& team_held,
                                 int& cam_x, int& cam_y, State& st, AudioEngine* audio);

// DAT_009a0110 < DAT_005173f4: the map camera is free (0x8eb030.c:44 locks it for the tick of a script move).
bool camera_unlocked(const GameWorld& w);

// Radar map rectangle of 0x8dc980.c:347-350 (strict bounds, map centred in the radar box, 1 px per square).
bool radar_inside(const GameWorld& w, const HudLayout& hud, int mx, int my);

}  // namespace originput
}  // namespace d2k
