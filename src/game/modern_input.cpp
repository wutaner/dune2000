// [modern, user decision 2026-11-30] see modern_input.h
#include "game/modern_input.h"

#include <vector>

#include "assets/templates.h"
#include "game/orig_input.h"
#include "game/world.h"

namespace d2k {
namespace modern {

char bldg_letter(const GameData& gd, int bldg_type) {
    if (bldg_type < 0 || static_cast<size_t>(bldg_type) >= gd.buildings.size()) return 0;
    // building_group (+0x88) of Templates.bin: 0 yard, 1 concrete, 2 large concrete, 3 wind trap, 4 barracks,
    // 5 sietch, 6 wall, 7 refinery, 8 gun turret, 9 outpost, 10 rocket turret, 11/12 high tech, 13 light factory,
    // 14 silo, 15 heavy factory, 16 starport, 17 repair pad, 18 IX research, 19..22 palaces, 23 outpost (SP)
    static constexpr char kByGroup[24] = {'Y', 'C', 'V', 'W', 'A', 'A', 'Z', 'R', 'G', 'O', 'T', 'H',
                                          'H', 'L', 'S', 'F', 'M', 'E', 'I', 'P', 'P', 'P', 'P', 'O'};
    const int g = gd.buildings[static_cast<size_t>(bldg_type)].building_group;
    return (g >= 0 && g < 24) ? kByGroup[g] : 0;
}

int find_buildable(const GameWorld& w, const GameData& gd, char letter) {
    for (size_t i = 0; i < w.buildable_buildings.size(); ++i) {
        if (bldg_letter(gd, w.buildable_buildings[i]) == letter) return static_cast<int>(i);
    }
    return -1;
}

bool build_hotkey(GameWorld& w, const GameData& gd, char letter) {
    const int i = find_buildable(w, gd, letter);
    if (i < 0) return false;
    originput::orig_bldg_icon_click(w, i);
    return true;
}

bool place_ready_building(GameWorld& w) {
    const auto& q = w.economy[w.player_side() & 7u].bldg_queue;
    if (q.building_type < 0 || static_cast<uint16_t>(q.progress) < 0x5a00u) return false;
    for (size_t i = 0; i < w.buildable_buildings.size(); ++i) {
        if (w.buildable_buildings[i] == q.building_type) {
            originput::orig_bldg_icon_click(w, static_cast<int>(i));
            return true;
        }
    }
    originput::orig_bldg_icon_click(w, 0);   // ready -> the icon release enters placement whatever the row
    return true;
}

bool upgrade_hotkey(GameWorld& w, const GameData& gd, char letter) {
    if (w.sidebar_mode != SidebarMode::Upgrade) return false;
    for (size_t i = 0; i < w.upgradeable_buildings.size() && i < 8; ++i) {   // 0x8dc980.c:906-920 (slot <= 7)
        if (bldg_letter(gd, w.upgradeable_buildings[i]) == letter) {
            w.start_upgrade_building_type(w.upgradeable_buildings[i], gd, nullptr);
            return true;
        }
    }
    return false;
}

bool select_same_type(GameWorld& w, const GameData& gd, int px, int py, int view_x0, int view_y0, int view_x1,
                      int view_y1, bool add) {
    if (px < 0 || py < 0) return false;
    uint8_t s = 0;
    const int ui = originput::orig_4a5270_unit_at(w, gd, static_cast<uint32_t>(px), static_cast<uint32_t>(py), &s, true);
    if (ui < 0) return false;
    const auto& cu = w.mission.units[static_cast<size_t>(ui)];
    const uint8_t ps = static_cast<uint8_t>(w.player_side() & 7u);
    if (!cu.alive || (cu.side & 7u) != ps || cu.type >= gd.units.size()) return false;
    const uint8_t beh = gd.units[cu.type].behavior;
    if (beh == 4 || beh == 6 || beh == 7 || beh == 0x0e) return false;   // 0x8dc980.c:1126-1156: click = deploy
    const auto type = cu.type;
    std::vector<char> pu, pb;
    if (add) {
        for (const auto& u : w.mission.units) pu.push_back(u.selected ? 1 : 0);
        for (const auto& b : w.mission.buildings) pb.push_back(b.selected ? 1 : 0);
    }
    if (!originput::orig_4a5ae0_box_select(w, view_x0, view_y0, view_x1, view_y1)) return false;   // as 'E'
    for (auto& u : w.mission.units) {
        if (u.selected && u.type != type) u.selected = false;
    }
    if (add) {
        for (size_t i = 0; i < pu.size() && i < w.mission.units.size(); ++i) if (pu[i]) w.mission.units[i].selected = true;
        for (size_t i = 0; i < pb.size() && i < w.mission.buildings.size(); ++i) if (pb[i]) w.mission.buildings[i].selected = true;
    }
    return true;
}

}  // namespace modern
}  // namespace d2k
