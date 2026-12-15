#pragma once

// [modern, user decision 2026-11-30] Input conveniences the original lacks. Each one only replaces clicks:
// it ends in the original code path (sidebar icon release 0x8dc980.c:906-944, box select 0x4a5ae0, team centring
// 0x46cbd0) and issues only orders the original issues for the same clicks. No new orders, no simulation state.
//   B + letter   build (= click that left-column icon); U + letter upgrade (= click it in the upgrade panel)
//   O            starport panel (= its tab button)        Q   place the ready building (= click its icon)
//   double click own unit: all own units of that type on screen (Shift: add to the selection)
//   team digit twice: centre on the team (as Alt + digit)  Space: last own-base alert / reinforcement position
//   middle drag: pan
// Keys were chosen against the original binding table 0x986170..0x986430 (none of B C I J K L M O Q U V W Z,
// Space, middle button is bound there).

#include <cstdint>

namespace d2k {

struct GameWorld;
struct GameData;

namespace modern {

// Letter of a building type for the B / U menus (by building_group, same letter for every house), 0 if none.
char bldg_letter(const GameData& gd, int bldg_type);

// B + letter: index in buildable_buildings of the first building with that letter, or -1.
int find_buildable(const GameWorld& w, const GameData& gd, char letter);
bool build_hotkey(GameWorld& w, const GameData& gd, char letter);

// Q: the building in the queue is ready -> the original icon click of that building (placement mode).
bool place_ready_building(GameWorld& w);

// U + letter (sidebar already in the upgrade panel): the original upgrade-panel icon click.
bool upgrade_hotkey(GameWorld& w, const GameData& gd, char letter);

// Double click on an own unit at world pixel (px, py): every own unit of its type inside the view (the original
// select-all box 0x4a5ae0 filtered by type). add = keep the previous selection. Units whose click on a selected
// unit means "deploy" in the original (behaviours 4, 6, 7, 0x0e) are left to the original click.
bool select_same_type(GameWorld& w, const GameData& gd, int px, int py, int view_x0, int view_y0, int view_x1,
                      int view_y1, bool add);

}  // namespace modern
}  // namespace d2k
