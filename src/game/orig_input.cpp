// orig_input.cpp — see orig_input.h. Line references are re/decompiled/functions/0x8dc980.c unless another
// file is named. "[bridge]" marks a place where our data model answers for an original field.
#include "game/orig_input.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string>
#include <vector>

#include "assets/templates.h"
#include "game/hud_layout.h"
#include "game/orig_building.h"
#include "game/orig_combat.h"
#include "game/orig_events.h"
#include "game/orig_move.h"
#include "game/orig_orders.h"
#include "game/orig_path.h"
#include "game/world.h"
#include "platform/audio.h"

namespace d2k {
namespace originput {

namespace {

inline uint8_t ps_of(const GameWorld& w) { return w.player_side(); }

// Unit in the player's list (CSide +8). [bridge] killed units leave our list (alive == false).
inline bool own(const GameWorld& w, const UnitEntity& u) { return u.alive && (u.side & 7u) == ps_of(w); }
inline bool own(const GameWorld& w, const BuildingEntity& b) { return b.alive && (b.side & 7u) == ps_of(w); }
inline const UnitTemplate* ut(const GameData& gd, const UnitEntity& u) {
    return (u.type < gd.units.size()) ? &gd.units[u.type] : nullptr;
}
inline const BuildingTemplate* bt(const GameData& gd, const BuildingEntity& b) {
    return (b.type < gd.buildings.size()) ? &gd.buildings[b.type] : nullptr;
}
// DAT_00798830[a * 8 + b] != 0: hostile or neutral (GameWorldPathMap::side_relation uses the same byte)
inline bool hostile(const GameWorld& w, uint8_t a, uint8_t b) {
    if (b > 7) return false;
    return w.mission.diplomacy[a & 7u][b & 7u] != 0;
}
inline uint32_t tile_flags(const GameWorld& w, int x, int y) {
    return w.mission.in_bounds(x, y) ? w.mission.at(x, y).oflags : 0u;
}
// +0x08 & 0x140 (aircraft / carried)
inline bool flags140(const UnitEntity& u) { return (u.uflags & 0x140u) != 0 || u.airlifted; }
// (+0x10 != 8 || +0x4f != 0) && +0x10 != 0x11
inline bool selectable_state(const UnitEntity& u) {
    return (u.st != 8 || u.move_steps != 0) && u.st != 0x11;
}
inline int px_of(int32_t fp) { return (fp >= 0) ? (fp >> 16) : -((-fp) >> 16); }   // (v + (v>>31 & 0xffff)) >> 16

// 0x48dd90(key) -> 0x46f820: an interface sound. [bridge] played by its wave name (S_ICONSCROLL = SIDEBAR1,
// S_ENDSCROLL = ENDLIST1, BUTTON = BUTTON1, the names the HUD already uses).
void play_key(const GameData& gd, AudioEngine* audio, const char* key, const char* wav) {
    (void)wav;
    if (!audio) return;
    const std::string w = gd.sample_wav_by_key(key);                  // 0x48dd90(key) -> 0x46f820(id, 0, 0, 0)
    if (!w.empty()) audio->play_sample(w, false);
}
// 0x46f900(S_x, O_x, H_x, forced, cooldown, priority): the S_ key names the line (samples.uib S_PRIMARY = ai_prmry);
// play_eva_voice adds the house prefix (0 -> A, 1 -> H, else O) and the original arguments.
void play_eva_key(const GameWorld& w, const GameData& gd, AudioEngine* audio, const char* key, const char* fallback = nullptr) {
    if (!audio) return;
    std::string n = gd.get_sample_name_by_key(std::string("S_") + key);
    const size_t us = n.find('_');
    if (n.empty() || us == std::string::npos) {
        if (fallback) w.play_eva_voice(fallback, audio);
        return;
    }
    std::string suffix = n.substr(us + 1);
    for (char& c : suffix) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    w.play_eva_voice(suffix.c_str(), audio);
}

void submit_sel(GameWorld& w, const SimOrder& o) {
    if (o.unit_count == 0) return;   // 0x459450.. call 0x45bf00 only with a non-empty node
    w.submit_order(o);
}

// 0x8dc980.c:953-963 (icon) / :1305-1466 (map target): the player's unit slots that hold a ready special
// (progress 0x5a00) not sent yet (+0x11 == 0). Icon click: slots of exactly `type` (type >= 0); map target:
// slots of behaviour `beh` (type < 0). `mark` sets +0x11 = 1 on every such slot, as the binary does (the icon
// click only for Saboteur / Fremen; the airstrike / Death Hand slots on the target click). Returns whether any.
// [modern MP] the flag is written on the local machine only in the original; in multiplayer we leave it to
// ProcessOrder (deterministic), the order itself is then refused when the slot is no longer full.
bool ready_special(GameWorld& w, const GameData& gd, int type, uint8_t beh, bool mark) {
    auto& ec = w.economy[ps_of(w)];
    bool any = false;
    for (auto& q : ec.unit_queues) {
        if (q.building_type < 0 || static_cast<size_t>(q.building_type) >= gd.units.size()) continue;
        const bool match = type >= 0 ? q.building_type == type : gd.units[static_cast<size_t>(q.building_type)].behavior == beh;
        if (!match || !q.done() || q.ai_dispatched) continue;
        any = true;
        if (mark && !w.is_multiplayer) q.ai_dispatched = true;
    }
    return any;
}

// map view clamp of the original camera writers: min(v, max) then max(0) (0x8dc980.c:503-510).
// [HiDPI] maps smaller than our viewport have max < 0; the camera stays at 0.
inline int clamp_cam(int v, int max) { return std::max(0, std::min(v, max)); }

int radar_off_x(const GameWorld& w, const HudLayout& hud) { return (hud.radar_w - static_cast<int>(w.mission.width)) / 2; }
int radar_off_y(const GameWorld& w, const HudLayout& hud) { return (hud.radar_h - static_cast<int>(w.mission.height)) / 2; }

bool radar_shown(const GameWorld& w, const GameData& gd) {
    // DAT_0051643c == 0 (radar not switched to the stats page) and (outpost + power > 99, or 0x99c0c0)
    return w.radar_view_mode == 0 && !w.radar_toggled_crest && w.has_radar_online(gd);
}

bool in_view(const HudLayout& hud, int mx, int my) {   // .c:1003-1004 / 1214-1215
    return mx < hud.view_w && hud.view_y0 < my && my < hud.view_h + hud.view_y0;
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------
int mouse_mode(const GameWorld& w) {
    if (w.placing_building) return kModePlace;
    if (w.repair_mode) return kModeRepair;
    if (w.sell_mode) return kModeSell;
    if (w.airstrike_targeting) return kModeAirstrike;
    if (w.superweapon_targeting) return kModeDeathHand;
    return kModeNormal;
}
void set_mouse_mode(GameWorld& w, int mode) {
    w.placing_building = (mode == kModePlace);
    w.repair_mode = (mode == kModeRepair);
    w.sell_mode = (mode == kModeSell);
    w.airstrike_targeting = (mode == kModeAirstrike);
    w.superweapon_targeting = (mode == kModeDeathHand);
}

bool camera_unlocked(const GameWorld& w) { return w.scroll_lock_tick < w.tick; }   // DAT_009a0110 < DAT_005173f4

bool radar_inside(const GameWorld& w, const HudLayout& hud, int mx, int my) {
    const int ox = radar_off_x(w, hud), oy = radar_off_y(w, hud);   // .c:98-99
    return ox + hud.radar_x < mx && mx < (hud.radar_x + hud.radar_w) - ox &&   // .c:347-350
           oy + hud.radar_y < my && my < (hud.radar_y + hud.radar_h) - oy;
}

// ---- selection queries ----------------------------------------------------------------------------------
bool orig_4a57c0_any_selected_unit(const GameWorld& w) {
    for (const auto& u : w.mission.units) if (own(w, u) && u.selected) return true;   // 0x4a57c0.c:10-16
    return false;
}
int orig_4a5860_first_selected_turret(const GameWorld& w, const GameData& gd) {
    const auto& bs = w.mission.buildings;
    for (size_t i = 0; i < bs.size(); ++i) {   // 0x4a5860.c:11-18: +0x35 and template +0x18 != -1
        const auto* t = bt(gd, bs[i]);
        if (own(w, bs[i]) && bs[i].selected && t && t->turret_art_group != -1) return static_cast<int>(i);
    }
    return -1;
}
bool orig_4a5830_any_selected_building(const GameWorld& w) {
    for (const auto& b : w.mission.buildings) if (own(w, b) && b.selected) return true;   // 0x4a5830.c:12-17
    return false;
}
bool orig_4a58b0_any_selected_armed(const GameWorld& w, const GameData& gd) {
    for (const auto& u : w.mission.units) {   // 0x4a58b0.c:13-15: template +0x0c != -1
        const auto* t = ut(gd, u);
        if (own(w, u) && u.selected && t && t->primary_weapon != -1) return true;
    }
    return false;
}
bool orig_4a58f0_any_selected_armed_except(const GameWorld& w, const GameData& gd, int unit_index) {
    const auto& us = w.mission.units;
    for (size_t i = 0; i < us.size(); ++i) {   // 0x4a58f0.c:13-15
        const auto* t = ut(gd, us[i]);
        if (own(w, us[i]) && us[i].selected && static_cast<int>(i) != unit_index && t && t->primary_weapon != -1) return true;
    }
    return false;
}
bool orig_4a5940_any_selected_not_infantry(const GameWorld& w, const GameData& gd) {
    for (const auto& u : w.mission.units) {   // 0x4a5940.c:13-15: template +0x11 == 0
        const auto* t = ut(gd, u);
        if (own(w, u) && u.selected && t && t->is_infantry == 0) return true;
    }
    return false;
}
bool orig_4a5980_any_selected_infantry(const GameWorld& w, const GameData& gd) {
    for (const auto& u : w.mission.units) {   // 0x4a5980.c:13-15: template +0x11 != 0
        const auto* t = ut(gd, u);
        if (own(w, u) && u.selected && t && t->is_infantry != 0) return true;
    }
    return false;
}
bool orig_4a59c0_all_selected_behavior(const GameWorld& w, const GameData& gd, uint8_t beh) {
    bool any = false;   // 0x4a59c0.c:14-24: at least one selected, and every selected one has behaviour `beh`
    for (const auto& u : w.mission.units) {
        if (!own(w, u) || !u.selected) continue;
        const auto* t = ut(gd, u);
        if (!t || t->behavior != beh) return false;
        any = true;
    }
    return any;
}
bool orig_4a5a10_any_selected_crusher(const GameWorld& w, const GameData& gd) {
    for (const auto& u : w.mission.units) {   // 0x4a5a10.c:13-15: template +0x35
        const auto* t = ut(gd, u);
        if (own(w, u) && u.selected && t && t->can_crush_infantry != 0) return true;
    }
    return false;
}
bool orig_4a57f0_any_selected_behavior(const GameWorld& w, const GameData& gd, uint8_t beh) {
    for (const auto& u : w.mission.units) {   // 0x4a57f0.c:13-15
        const auto* t = ut(gd, u);
        if (own(w, u) && u.selected && t && t->behavior == beh) return true;
    }
    return false;
}
bool orig_8dc920_any_selected_armed_not_eng_sab(const GameWorld& w, const GameData& gd) {
    for (const auto& u : w.mission.units) {   // 0x8dc920.c:14-17: weapon != -1 and (beh - 3) > 1
        const auto* t = ut(gd, u);
        if (own(w, u) && u.selected && t && t->primary_weapon != -1 && static_cast<uint8_t>(t->behavior - 3) > 1) return true;
    }
    return false;
}

// ---- square queries -------------------------------------------------------------------------------------
int orig_4a5270_unit_at(const GameWorld& w, const GameData& gd, uint32_t ppx, uint32_t ppy, uint8_t* out_side,
                        bool skip_cloaked) {
    uint32_t tx = (ppx >> 5) & 0xffu;   // 0x4a5270.c:30-37
    if (static_cast<uint8_t>(ppx >> 5) > 0x7e) tx = 0x7f;
    uint32_t ty = (ppy >> 5) & 0xffu;
    if (static_cast<uint8_t>(ppy >> 5) > 0x7e) ty = 0x7f;
    const uint32_t f = tile_flags(w, static_cast<int>(tx), static_cast<int>(ty));
    const uint8_t side = static_cast<uint8_t>(f & 7u);
    if (out_side) *out_side = side;   // .c:45
    const auto& units = w.mission.units;
    auto in_list = [&](const UnitEntity& u) { return (u.alive || origcombat::is_dying(u)) && (u.side & 7u) == side; };
    auto on = [&](const UnitEntity& u) {
        return (tx == u.bf_x && ty == u.bf_y) || ((u.uflags & 0x10000000u) != 0 && tx == u.bt_x && ty == u.bt_y);
    };
    if ((f & 0x3f8u) != 0) {   // .c:47
        if ((f & 8u) == 0) {
            if ((f & 0x3e0u) != 0) {   // .c:49-86 infantry: nearest to the pixel
                uint32_t best = 0x800;
                int pick = -1;
                for (size_t i = 0; i < units.size(); ++i) {
                    const auto& u = units[i];
                    const auto* t = ut(gd, u);
                    if (!in_list(u) || !t || t->is_infantry == 0) continue;
                    if (skip_cloaked && (u.uflags & 4u) != 0) continue;   // .c:56
                    if (!on(u) || origmove::orig_flags_400140(u) != 0) continue;
                    const uint32_t d = static_cast<uint32_t>(std::abs(px_of(u.y_fp) - static_cast<int>(ppy))) +
                                       static_cast<uint32_t>(std::abs(px_of(u.x_fp) - static_cast<int>(ppx)));
                    if (d < best) {
                        best = d;
                        pick = static_cast<int>(i);
                    }
                }
                return pick;   // .c:81-85
            }
        } else {   // .c:88-108 vehicle: the first one on the square
            for (size_t i = 0; i < units.size(); ++i) {
                const auto& u = units[i];
                if (!in_list(u) || !on(u)) continue;
                const auto* t = ut(gd, u);
                if (!t || t->is_infantry != 0) continue;
                const uint8_t b = t->behavior;
                if (b == 2 || b == 8 || b == 9 || b == 10 || b == 5) continue;
                if (origmove::orig_flags_400140(u) != 0) continue;
                if (skip_cloaked && (u.uflags & 4u) != 0) return -1;   // .c:102-106
                return static_cast<int>(i);
            }
            if (out_side) *out_side = 0xff;   // .c:98
            return -1;
        }
    }
    if (out_side) *out_side = 0xff;   // .c:112
    return -1;
}

int orig_4a5640_building_at(const GameWorld& w, const GameData& gd, int x, int y) {
    const uint32_t f = tile_flags(w, x, y);
    if ((f & 0x10u) == 0) return -1;   // 0x4a5640.c:9
    const uint8_t side = static_cast<uint8_t>(f & 7u);
    const auto& bs = w.mission.buildings;
    for (size_t i = 0; i < bs.size(); ++i) {   // .c:14-21: side list, not concrete (beh 0xf), 0x4a5570 mask
        const auto& b = bs[i];
        if ((b.side & 7u) != side || !origbldg::on_map(b)) continue;
        const auto* t = bt(gd, b);
        if (!t || t->behavior == 0x0f) continue;
        const int dx = x - b.tile_x, dy = y - b.tile_y;
        if (dx < 0 || dy < 0 || dx > 3 || dy > 3) continue;
        if ((t->impassable_mask & (1u << (dy * 4 + dx))) != 0) return static_cast<int>(i);
    }
    return -1;
}

// ---- selection writers ----------------------------------------------------------------------------------
void orig_4a5790_deselect_all(GameWorld& w) {   // 0x4a5790 -> 0x4a5750 for every side
    for (auto& u : w.mission.units) u.selected = false;
    for (auto& b : w.mission.buildings) b.selected = false;
}
void orig_4a5a50_select_unit(GameWorld& w, int idx, bool toggle) {
    if (idx < 0 || static_cast<size_t>(idx) >= w.mission.units.size()) return;
    auto& u = w.mission.units[static_cast<size_t>(idx)];
    if (flags140(u) || !selectable_state(u) || !(u.alive || origcombat::is_dying(u))) return;   // 0x4a5a50.c:10-12
    if (!toggle) {   // .c:13-17
        orig_4a5790_deselect_all(w);
        u.selected = true;
        return;
    }
    u.selected = !u.selected;   // .c:18
}
void orig_4a5ab0_select_building(GameWorld& w, int idx) {
    orig_4a5790_deselect_all(w);   // 0x4a5ab0.c:7
    if (idx < 0 || static_cast<size_t>(idx) >= w.mission.buildings.size()) return;
    auto& b = w.mission.buildings[static_cast<size_t>(idx)];
    if (b.bst != 0x11 && b.alive && (origbldg::flags28(b) & 6u) == 0) b.selected = true;   // .c:9-11
}
bool orig_4a5ae0_box_select(GameWorld& w, int x0, int y0, int x1, int y1) {
    if (x1 < x0) std::swap(x0, x1);   // 0x4a5ae0.c:11-18
    if (y1 < y0) std::swap(y0, y1);
    bool any = false;
    for (const auto& u : w.mission.units) {   // .c:20-30: strictly inside
        if (!own(w, u) || !selectable_state(u)) continue;
        const int ux = px_of(u.x_fp), uy = px_of(u.y_fp);
        if (x0 < ux && ux < x1 && y0 < uy && uy < y1) { any = true; break; }
    }
    if (!any) return false;
    orig_4a5790_deselect_all(w);   // .c:33
    for (auto& u : w.mission.units) {   // .c:34-44
        if (!own(w, u) || !selectable_state(u)) continue;
        const int ux = px_of(u.x_fp), uy = px_of(u.y_fp);
        if (x0 < ux && ux < x1 && y0 < uy && uy < y1 && !flags140(u)) u.selected = true;
    }
    return true;
}
bool orig_46cb40_select_team(GameWorld& w, int team, bool exclusive) {
    bool found = false;   // 0x46cb40.c:10-21: a unit with +0x28 == team and state != 8
    for (const auto& u : w.mission.units) {
        if (own(w, u) && u.control_group == team && u.st != 8) { found = true; break; }
    }
    if (!found) return false;
    for (auto& u : w.mission.units) {   // .c:23-32
        if (!own(w, u)) continue;
        if (u.control_group == team && u.st != 8) {
            if (!flags140(u)) u.selected = true;
        } else if (exclusive) {
            u.selected = false;
        }
    }
    for (auto& b : w.mission.buildings) if (own(w, b)) b.selected = false;   // .c:33-35
    return true;
}
void orig_44b170_assign_team(GameWorld& w, int team) {
    bool any = false;   // 0x44b170.c:10-15
    for (const auto& u : w.mission.units) if (own(w, u) && u.selected) { any = true; break; }
    if (!any) return;
    for (auto& u : w.mission.units) {   // .c:16-24
        if (!own(w, u)) continue;
        if (u.control_group == team) u.control_group = -1;
        if (u.selected) u.control_group = static_cast<int8_t>(team);
    }
}
void orig_4a5de0_select_next(GameWorld& w) {
    auto& us = w.mission.units;
    auto ok = [&](const UnitEntity& u) { return own(w, u) && u.st != 8 && u.st != 0x11 && !flags140(u); };
    size_t cur = us.size();
    for (size_t i = 0; i < us.size(); ++i) {   // 0x4a5de0.c:12-18: first selected eligible unit
        if (ok(us[i]) && us[i].selected) { cur = i; break; }
    }
    orig_4a5790_deselect_all(w);   // .c:19
    if (cur < us.size()) {
        for (size_t i = cur + 1; i < us.size(); ++i) {   // .c:20-28: the next eligible one after it
            if (ok(us[i])) { us[i].selected = true; return; }
        }
    }
    for (auto& u : us) {   // .c:30-38: else the first eligible one
        if (ok(u)) { u.selected = true; return; }
    }
}

bool orig_4a5c00_center_units(const GameWorld& w, const HudLayout& hud, int& cam_x, int& cam_y) {
    uint32_t sx = 0, sy = 0, n = 0;   // 0x4a5c00.c:13-23 (unsigned sums)
    for (const auto& u : w.mission.units) {
        if (!own(w, u) || !u.selected) continue;
        sx += static_cast<uint32_t>(px_of(u.x_fp));
        sy += static_cast<uint32_t>(px_of(u.y_fp));
        ++n;
    }
    if (n == 0) return false;
    const int vx = static_cast<int>(sx / n) - hud.view_w / 2;   // .c:27-38
    const int vy = static_cast<int>(sy / n) - hud.view_h / 2;
    cam_x = clamp_cam(vx, static_cast<int>(w.mission.width) * 32 - hud.view_w);
    cam_y = clamp_cam(vy, static_cast<int>(w.mission.height) * 32 - hud.view_h);
    return true;
}
bool orig_4a5cd0_center_buildings(const GameWorld& w, const GameData& gd, const HudLayout& hud, int& cam_x, int& cam_y) {
    uint32_t sx = 0, sy = 0, n = 0;   // 0x4a5cd0.c:13-25: x + (+0x87 >> 1), y - (+0x86 >> 1)
    for (const auto& b : w.mission.buildings) {
        if (!own(w, b) || !b.selected) continue;
        const auto* t = bt(gd, b);
        if (!t) continue;
        const int bx = b.tile_x * 32;   // [bridge] CBuilding +0 / +4 pixel position: tile corner x, foundation bottom y
        const int by = (b.y_fp != 0) ? px_of(b.y_fp) : (b.tile_y + t->tiles_h) * 32;
        sx += static_cast<uint32_t>(bx + (t->width_px >> 1));
        sy += static_cast<uint32_t>(by - (t->height_px >> 1));
        ++n;
    }
    if (n == 0) return false;
    const int vx = static_cast<int>(sx / n) - hud.view_w / 2;
    const int vy = static_cast<int>(sy / n) - hud.view_h / 2;
    cam_x = clamp_cam(vx, static_cast<int>(w.mission.width) * 32 - hud.view_w);
    cam_y = clamp_cam(vy, static_cast<int>(w.mission.height) * 32 - hud.view_h);
    return true;
}
void orig_46cbd0_center_team(const GameWorld& w, const HudLayout& hud, int team, int& cam_x, int& cam_y) {
    for (const auto& u : w.mission.units) {   // 0x46cbd0.c:11-33: the FIRST unit of the team, max - 1
        if (!own(w, u) || u.control_group != team) continue;
        cam_x = clamp_cam(px_of(u.x_fp) - hud.view_w / 2, static_cast<int>(w.mission.width) * 32 - hud.view_w - 1);
        cam_y = clamp_cam(px_of(u.y_fp) - hud.view_h / 2, static_cast<int>(w.mission.height) * 32 - hud.view_h - 1);
        return;
    }
}

void orig_49f240_selection_voice(const GameWorld& w, const GameData& gd, AudioEngine* audio, bool confirm) {
    if (!audio) return;
    uint32_t house = w.mission.side_house[ps_of(w)];   // 0x49f240.c:9 DAT_008cd4f0[side]
    if (house > 2) house = 2;   // .c:12-15 -> Gruntmods 0x8fc400 (disasm: mov ebx, 2; jmp 0x49f26e)
    const UnitEntity* best = nullptr;
    uint32_t best_p = 0;
    for (const auto& u : w.mission.units) {   // .c:17-24: `<=`, the last of equal priority wins
        const auto* t = ut(gd, u);
        if (!own(w, u) || !u.selected || !t) continue;
        const uint32_t p = static_cast<uint32_t>(t->voice_priority);
        if (best_p <= p) { best = &u; best_p = p; }
    }
    if (!best) return;
    const auto& t = gd.units[best->type];
    const auto& table = confirm ? t.order_voices[house] : t.select_voices[house];   // +0x80 / +0x5c
    const int sid = table[w.tick % 3u];   // .c:27-31 DAT_005173f4 % 3
    if (sid < 0) return;
    std::string n = gd.get_sample_name(sid);
    if (n.empty()) return;
    for (char& c : n) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (n.find('.') == std::string::npos) n += ".AUD";
    audio->play_sample(n, false);   // 0x46f820(sample, 0, 0, 0): ch0 request path, centred, SFXVolume (F8)
}

// ---- cursor (.c:91-360) -----------------------------------------------------------------------------------
bool orig_8fcd20_key_hook(GameWorld& w, const GameData& gd, AudioEngine* audio, int vk, bool down) {
    if (w.is_multiplayer || vk == 0 || vk == 0x1b) return false;                  // [modern MP] / DAT_00986320 (Esc)
    const int hook = down ? 1 : 2;                                                // .c:11-16
    if (!origevents::hook_registered(w, hook)) return false;
    return origevents::orig_8e71a0_hook(w, gd, audio, hook, 2, 0, vk, 0, 0, 0) != 0;   // .c:17-19
}

int orig_8dc0e0_cursor_hook(GameWorld& w, const GameData& gd, AudioEngine* audio, int cursor) {
    if (w.is_multiplayer || !origevents::hook_registered(w, 3)) return cursor;   // .c:3-12 (observer: cursor kept)
    return origevents::orig_8e71a0_hook(w, gd, audio, 3, 1, cursor, 0, 0, 0, 0);
}

int orig_8dc980_cursor(const GameWorld& w, const GameData& gd, const HudLayout& hud, const Frame& f, int cam_x,
                       int cam_y, const State& st) {
    if (st.box) return st.cursor;   // .c:100: no cursor change while a box is open
    const uint8_t ps = ps_of(w);
    const int mx = f.mouse_x, my = f.mouse_y;
    auto radar_branch = [&]() -> int {   // LAB_008dca1b .c:346-359
        if (radar_inside(w, hud, mx, my) && radar_shown(w, gd) && orig_4a57c0_any_selected_unit(w)) return kCurRadar;
        return kCurNormal;
    };
    if (!(mx < hud.view_w && hud.view_y0 < my)) return radar_branch();   // .c:101
    const uint32_t pxu = static_cast<uint32_t>(cam_x + mx);   // .c:102
    const int tx = static_cast<int>(pxu >> 5);
    if (static_cast<int>(w.mission.width) <= tx) return radar_branch();   // .c:104
    const uint32_t pyu = static_cast<uint32_t>(my + cam_y - hud.view_y0);   // .c:105
    const int ty = static_cast<int>(pyu >> 5);
    if (static_cast<int>(w.mission.height) <= ty) return radar_branch();   // .c:107
    const uint32_t fl = tile_flags(w, tx, ty);   // .c:108-109
    const int mode = mouse_mode(w);
    const bool shroud_on = w.shroud_enabled;   // DAT_004dfb04

    auto mode_branch = [&]() -> int {   // LAB_008df565 .c:121-161
        if (mode == kModeSell) {
            const int b = orig_4a5640_building_at(w, gd, tx, ty);
            if (b >= 0) {
                const auto& bb = w.mission.buildings[static_cast<size_t>(b)];
                if ((bb.side & 7u) == ps && (origbldg::flags28(bb) & 0x1000000u) == 0) return kCurSell;   // .c:125-127 +0x2b & 1
            }
            return kCurNoSell;
        }
        if (mode == kModeAirstrike) return kCurAirstrike;   // .c:132-133
        if (mode == kModeDeathHand) return kCurDeathHand;   // .c:136-137
        if (mode == kModeRepair) {   // .c:141-159
            const int b = orig_4a5640_building_at(w, gd, tx, ty);
            if (b < 0) {
                uint8_t s = 0xff;
                const int ui = orig_4a5270_unit_at(w, gd, static_cast<uint32_t>(tx) << 5, static_cast<uint32_t>(ty) << 5, &s, false);
                if (ui >= 0 && w.has_repair_pad(ps, gd) && s == ps) {
                    const auto& u = w.mission.units[static_cast<size_t>(ui)];
                    const auto* t = ut(gd, u);
                    if (t && u.hp < t->max_hp && t->is_infantry == 0) return kCurRepair;
                }
            } else {
                const auto& bb = w.mission.buildings[static_cast<size_t>(b)];
                const auto* t = bt(gd, bb);
                if ((bb.side & 7u) == ps && t && bb.hp < t->max_hp && (t->default_bldg_flags & 0x200u) != 0) return kCurRepair;
            }
            return kCurNoRepair;
        }
        return kCurNormal;   // mode 1 (placement): LAB_008dd7a0
    };

    if (shroud_on) {   // .c:110-162
        if (mode != kModeNormal) return mode_branch();
        if (w.is_tile_shrouded(tx, ty)) return orig_4a57c0_any_selected_unit(w) ? kCurMove : kCurNormal;   // .c:112-119
    } else if (mode != kModeNormal) {
        return mode_branch();   // .c:163
    }

    // LAB_008dd4b0 .c:165
    auto bldg_turret_or_select = [&](int b) -> int {   // LAB_008dd785: own wall/turret square -> 5 if a turret
        const auto* t = bt(gd, w.mission.buildings[static_cast<size_t>(b)]);
        return (t && t->behavior == 0x10) ? kCurSelect : kCurNormal;
    };
    auto lab_008dd74b = [&]() -> int {
        const int b = orig_4a5640_building_at(w, gd, tx, ty);
        return (b >= 0) ? bldg_turret_or_select(b) : kCurNormal;
    };

    if (!orig_4a57c0_any_selected_unit(w)) {
        const int turret = orig_4a5860_first_selected_turret(w, gd);   // .c:168
        if (turret < 0) {
            if (!orig_4a5830_any_selected_building(w)) {   // .c:170-179
                if ((fl & 0x3f8u) != 0) {
                    if ((fl & 0x400u) != 0) return lab_008dd74b();
                    uint8_t s = static_cast<uint8_t>(fl & 7u);
                    if ((fl & 7u) == ps || (fl & 0x3e8u) == 0 ||
                        orig_4a5270_unit_at(w, gd, static_cast<uint32_t>(tx) << 5, static_cast<uint32_t>(ty) << 5, &s, true) >= 0)
                        return kCurSelect;
                }
                return kCurNormal;
            }
            if ((fl & 0x3f8u) != 0) {   // .c:180-195
                const int b = orig_4a5640_building_at(w, gd, tx, ty);
                if (b >= 0) {
                    const auto& bb = w.mission.buildings[static_cast<size_t>(b)];
                    if (bb.selected && (fl & 7u) == ps) {
                        if (w.can_set_primary_building(bb.id, gd) && (origbldg::flags28(bb) & 0x80u) == 0) return kCurDeploy;
                        return kCurNormal;
                    }
                    if ((fl & 0x400u) != 0) return bldg_turret_or_select(b);
                }
                return kCurSelect;   // LAB_008e073c
            }
            return kCurNormal;
        }
        if ((fl & 0x3f8u) != 0) {   // .c:197-223 a turret is selected
            const uint8_t s = static_cast<uint8_t>(fl & 7u);
            if (!hostile(w, ps, s) && !f.ctrl) {
                if ((fl & 0x400u) == 0) return kCurSelect;
                return lab_008dd74b();
            }
            const auto& tb = w.mission.buildings[static_cast<size_t>(turret)];
            const int b = orig_4a5640_building_at(w, gd, tx, ty);
            bool can = false;
            if (b < 0) {
                can = origcombat::orig_497140_can_bldg_attack_tile(w, gd, tb, tx, ty, false);   // .c:213-214
            } else {
                const auto& bb = w.mission.buildings[static_cast<size_t>(b)];
                if (bb.selected && s == ps) return kCurNormal;   // .c:217-218
                // 0x497530 -> 0x497490: closest square of the target to the turret's origin square, then 0x497140
                int ox = 0, oy = 0;
                const auto* t = bt(gd, tb);
                const int bot_y = (tb.y_fp != 0) ? px_of(tb.y_fp) : ((tb.tile_y + (t ? t->tiles_h : 1)) * 32);
                const int ox_px = tb.tile_x * 32 + 16, oy_px = bot_y - (t ? static_cast<int>(t->y_pixel_offset) : 0) + 16;
                origcombat::orig_497390_closest_bldg_tile(gd, bb, ox_px >> 5, oy_px >> 5, &ox, &oy);
                can = origcombat::orig_497140_can_bldg_attack_tile(w, gd, tb, ox, oy, false);
            }
            return can ? kCurAttack : kCurNormal;
        }
        return kCurNormal;
    }

    // units are selected (.c:226-343)
    uint8_t s = static_cast<uint8_t>(fl & 7u);
    const bool skip = !((fl & 7u) == ps || (fl & 0x3e8u) == 0);   // .c:227-232
    const int ui = orig_4a5270_unit_at(w, gd, pxu, pyu, &s, skip);
    if (ui >= 0) {
        const auto& u = w.mission.units[static_cast<size_t>(ui)];
        const auto* t = ut(gd, u);
        const bool inf = t && t->is_infantry != 0;
        if ((u.uflags & 4u) == 0 || !hostile(w, ps, s)) {   // .c:234-236
            if (!u.selected || s != ps || f.ctrl) {   // .c:237-238
                if (f.alt && orig_4a5980_any_selected_infantry(w, gd) && inf && s == ps) return kCurMove;   // .c:240-249
                if (hostile(w, ps, s) || f.ctrl) {   // .c:251
                    bool c;
                    if (!f.alt || !inf || s == ps) {
                        c = orig_4a58f0_any_selected_armed_except(w, gd, ui);   // .c:255
                    } else {
                        if (orig_4a5a10_any_selected_crusher(w, gd) && (fl & 0x2000u) != 0) return kCurMove;   // .c:258-259
                        c = orig_4a58b0_any_selected_armed(w, gd);
                    }
                    return c ? kCurAttack : kCurNoMove;   // .c:262-263
                }
                return kCurSelect;   // .c:289
            }
            if (f.shift) return kCurSelect;   // .c:266 (else -> 289)
            const uint8_t beh = t ? t->behavior : 0;   // .c:267-287
            if (beh == 6) return w.can_deploy_mcv(u, gd) ? kCurDeploy : kCurNoDeploy;   // 0x8fcb60
            if (beh == 7) return kCurDeploy;
            if (beh == 0x0e) return ((fl & 0x10000u) == 0) ? kCurNoDeploy : kCurDeploy;
            if (beh == 4) return (u.cloak_energy < 0xa0) ? kCurNoDeploy : kCurDeploy;
            return kCurNormal;
        }
    }
    const int b = orig_4a5640_building_at(w, gd, tx, ty);   // .c:291
    if (b < 0) {
        if (f.ctrl && orig_4a58b0_any_selected_armed(w, gd)) return kCurAttack;   // .c:293, 305-306
        if ((fl & 0x2000u) == 0) {
            if ((fl & 0x4000u) != 0 && orig_4a5980_any_selected_infantry(w, gd)) return kCurInfantryOnly;   // .c:294-297
        } else if ((fl & 0x4000u) != 0 && (fl & 0x700000u) != 0 && orig_4a59c0_all_selected_behavior(w, gd, 1)) {
            return kCurAttack;   // .c:300-301
        }
        // 0x8da5b0 (.c:302): any selected unit may use the square (routeMode 0) -> 1, else 3
        GameWorldPathMap map(w, gd);
        std::vector<int> sel;
        for (const auto& u : w.mission.units) if (own(w, u) && u.selected) sel.push_back(u.id);
        return origpath::orig_8da5b0_cursor_square_usable(map, sel, ps, tx, ty);
    }
    const auto& bb = w.mission.buildings[static_cast<size_t>(b)];
    const auto* bt0 = bt(gd, bb);
    const uint8_t bbeh = bt0 ? bt0->behavior : 0;
    const uint8_t bs = static_cast<uint8_t>(fl & 7u);
    auto lab_008dd5ce = [&]() -> int {   // .c:320-322 then LAB_008dd5f7
        if ((fl & 0x400u) == 0 || bbeh == 0x10) return kCurSelect;
        return kCurNoMove;
    };
    if (bs == ps && !f.ctrl) {   // .c:310-323
        if ((bbeh == 6 && orig_4a5940_any_selected_not_infantry(w, gd)) ||
            (orig_4a59c0_all_selected_behavior(w, gd, 1) && bbeh == 4))
            return kCurEnter;
        return lab_008dd5ce();
    }
    if (!hostile(w, ps, bs) && !f.ctrl) return lab_008dd5ce();   // .c:325-326
    if (orig_8dc920_any_selected_armed_not_eng_sab(w, gd)) return kCurAttack;   // .c:327-328
    const uint32_t f28 = origbldg::flags28(bb);
    if (!orig_4a57f0_any_selected_behavior(w, gd, 4)) {   // .c:329-334
        if (orig_4a57f0_any_selected_behavior(w, gd, 3) && bs != ps && (f28 & 0x1000400u) == 0x400u) return kCurEnter;
    } else if (bs != ps && (f28 & 0x1000200u) == 0x200u) {   // .c:335-338
        return kCurSabotage;
    }
    return kCurNoMove;   // LAB_008dd5f7
}

// ---- scrolling (.c:362-463) -------------------------------------------------------------------------------
void orig_8dc980_scroll_frame(const GameWorld& w, const HudLayout& hud, const Frame& f, bool k_up, bool k_down,
                              bool k_left, bool k_right, int rate, int edge, int& cam_x, int& cam_y, State& st) {
    const bool unlocked = camera_unlocked(w);
    const int mode = mouse_mode(w);
    const bool cv = st.box;   // cVar7 = DAT_00516458 (.c:362; every write below leaves it equal to the box flag)
    const int mx = f.mouse_x, my = f.mouse_y;
    const bool in = f.mouse_in_window;
    const bool e_down = in && my >= hud.screen_h - edge;   // !(my < H - 1)
    const bool e_up = in && my < edge;                     // my < 1
    const bool e_right = in && mx >= hud.screen_w - edge;  // !(mx < W - 1)
    const bool e_left = in && mx < edge;                   // mx < 1
    auto set = [&](int id) { st.cursor = id; };
    const int max_y = std::max(0, static_cast<int>(w.mission.height) * 32 - hud.view_h);
    const int max_x = std::max(0, static_cast<int>(w.mission.width) * 32 - hud.view_w);
    if ((!k_down && !e_down) || !unlocked) {   // .c:363-364
        if ((k_up || e_up) && unlocked) {   // .c:365-385
            cam_y -= rate;
            if (cam_y < 0) {
                cam_y = 0;
                if (mode == kModeNormal && !st.box) set(0x16);
            } else if (mode == kModeNormal && !st.box) {
                set(0x0e);
            }
        }
    } else {   // .c:387-400
        cam_y += rate;
        if (max_y < cam_y) {
            cam_y = max_y;
            if (mode == kModeNormal && !st.box) set(0x1a);
        } else if (mode == kModeNormal && !st.box) {
            set(0x12);
        }
    }
    const int cur = st.cursor;   // DAT_00798540
    if (((!k_right && !e_right) || !unlocked) && (mx <= hud.view_w || !cv)) {   // .c:402-404
        if ((k_left || e_left) && unlocked) {   // .c:405-433
            cam_x -= rate;
            if (cam_x < 0) {
                cam_x = 0;
                if (mode == kModeNormal && !cv) {
                    if (cur == 0x1a) set(0x1b);
                    else if (cur == 0x16) set(0x1d);
                    else if (cur != 0x12 && cur != 0x0e) set(0x1c);
                }
            } else if (mode == kModeNormal && !cv) {
                if (cur == 0x12) set(0x13);
                else if (cur == 0x0e) set(0x15);
                else set(0x14);
            }
        }
    } else {   // .c:435-463
        cam_x += rate;
        if (max_x < cam_x) {
            cam_x = max_x;
            if (mode == kModeNormal && !cv) {
                if (cur == 0x1a) set(0x19);
                else if (cur == 0x16) set(0x17);
                else if (cur != 0x12 && cur != 0x0e) set(0x18);
            }
        } else if (mode == kModeNormal && !cv) {
            if (cur == 0x12) set(0x11);
            else if (cur == 0x0e) set(0x0f);
            else set(0x10);
        }
    }
}

// ---- sidebar keys / wheel (.c:464-491) -------------------------------------------------------------------
void orig_8dc980_sidebar_frame(GameWorld& w, const HudLayout& hud, State& st) {
    if (w.sidebar_mode != SidebarMode::Main) return;   // DAT_00516430 == 1 (&& DAT_004eb008: release build)
    const int rows = hud.icon_rows;   // DAT_004e41ec
    if (!st.key_down_held && !st.wheel_down) {
        if (st.key_up_held || st.wheel_up) {   // .c:466-477
            st.wheel_up = false;
            if (st.slow_sidebar) st.key_up_held = false;
            if (w.bldg_scroll > 0) --w.bldg_scroll;
            if (w.unit_scroll > 0) --w.unit_scroll;
        }
    } else {   // .c:479-490
        st.wheel_down = false;
        if (st.slow_sidebar) st.key_down_held = false;
        if (rows + w.bldg_scroll < static_cast<int>(w.buildable_buildings.size())) ++w.bldg_scroll;   // +0x260b4
        if (rows + w.unit_scroll < static_cast<int>(w.buildable_units.size())) ++w.unit_scroll;       // +0x261ac
    }
}

// ---- radar drag (.c:492-512) ------------------------------------------------------------------------------
void orig_8dc980_radar_drag_frame(const GameWorld& w, const GameData& gd, const HudLayout& hud, const Frame& f,
                                  bool left_held, int& cam_x, int& cam_y, const State& st) {
    if (!left_held || st.box || !radar_inside(w, hud, f.mouse_x, f.mouse_y) || !radar_shown(w, gd)) return;
    if (orig_4a57c0_any_selected_unit(w) || !camera_unlocked(w)) return;   // .c:499-500
    const int vx = ((f.mouse_x - radar_off_x(w, hud)) - hud.radar_x) * 32 - hud.view_w / 2;   // .c:501
    const int vy = ((f.mouse_y - radar_off_y(w, hud)) - hud.radar_y) * 32 - hud.view_h / 2;   // .c:502
    cam_x = clamp_cam(vx, static_cast<int>(w.mission.width) * 32 - hud.view_w);
    cam_y = clamp_cam(vy, static_cast<int>(w.mission.height) * 32 - hud.view_h);
}

// ---- right press (.c:513-651) ----------------------------------------------------------------------------
namespace {
bool in_icon_grid(const HudLayout& hud, int mx, int my) {   // .c:518-520 / 543-545
    return hud.bldg_col_x < mx && mx < hud.unit_col_x + hud.icon_w && hud.icon_y0 < my &&
           my < hud.icon_rows * hud.row_step + hud.icon_y0;
}
int grid_slot(const HudLayout& hud, int mx, int my) {   // .c:522-523: column + row * 2
    return ((hud.bldg_col_x + hud.icon_w < mx) ? 1 : 0) + ((my - hud.icon_y0) / hud.row_step) * 2;
}
// The four scroll buttons 0..3 of 0x443040 (0 = left column up, 1 = left down, 2 = right up, 3 = right down).
int scroll_button_at(const HudLayout& hud, int mx, int my) {
    if (mx < hud.sidebar_x || my < hud.scroll_y0) return -1;
    if (mx >= hud.sidebar_x + 22 && mx < hud.sidebar_x + 50) return 0;
    if (mx >= hud.sidebar_x + 51 && mx < hud.sidebar_x + 79) return 1;
    if (mx >= hud.sidebar_x + 86 && mx < hud.sidebar_x + 114) return 2;
    if (mx >= hud.sidebar_x + 115 && mx < hud.sidebar_x + 143) return 3;
    return -1;
}
}  // namespace

void orig_8dc980_right_press(GameWorld& w, const GameData& gd, const HudLayout& hud, const Frame& f, State& st,
                             AudioEngine* audio) {
    const uint8_t ps = ps_of(w);
    const int mx = f.mouse_x, my = f.mouse_y;
    set_mouse_mode(w, kModeNormal);   // .c:514-516
    st.box = false;
    if (w.sidebar_mode == SidebarMode::Starport) {   // .c:517-541
        if (!in_icon_grid(hud, mx, my)) { orig_4a5790_deselect_all(w); return; }
        if (w.economy[ps].frigate_inbound != 0) return;   // .c:521 +0x262a5
        const int slot = grid_slot(hud, mx, my);
        if (slot > 7) return;   // .c:524-529
        if (slot < static_cast<int>(w.starport_units.size()))
            w.submit_order(origorders::pack_param(ps, static_cast<uint8_t>(OrderType::StarportUnpick), w.starport_units[static_cast<size_t>(slot)]));   // 0x45a260
        return;
    }
    if (w.sidebar_mode == SidebarMode::Upgrade) {   // .c:542-559
        if (!in_icon_grid(hud, mx, my)) { orig_4a5790_deselect_all(w); return; }
        const int slot = grid_slot(hud, mx, my);
        if (slot > 7) return;
        if (slot < static_cast<int>(w.upgradeable_buildings.size()))
            w.submit_order(origorders::pack_param(ps, static_cast<uint8_t>(OrderType::UpgradeCancel), w.upgradeable_buildings[static_cast<size_t>(slot)]));   // 0x45a3a0
        return;
    }
    const int rows = hud.icon_rows;
    const bool in_rows = hud.icon_y0 < my && my < rows * hud.row_step + hud.icon_y0;
    if (hud.bldg_col_x < mx && mx < hud.bldg_col_x + hud.icon_w && in_rows) {   // .c:560-572
        const int i = (my - hud.icon_y0) / hud.row_step + w.bldg_scroll;
        if (i >= 0 && i < static_cast<int>(w.buildable_buildings.size())) {
            const int type = w.buildable_buildings[static_cast<size_t>(i)];
            if (w.economy[ps].bldg_queue.building_type == type) {   // +0x2651c == type -> 0x459f80
                if (!w.is_multiplayer) w.economy[ps].bldg_place_pending = 1;   // .c:569 +0x2652d = 1 ([modern MP]: local only)
                w.submit_order(origorders::pack_param(ps, static_cast<uint8_t>(OrderType::BuildBldgCancel), type));
            }
        }
        return;
    }
    if (hud.unit_col_x < mx && mx < hud.unit_col_x + hud.icon_w && in_rows) {   // .c:573-585
        const int i = (my - hud.icon_y0) / hud.row_step + w.unit_scroll;
        if (i >= 0 && i < static_cast<int>(w.buildable_units.size())) {
            const int type = w.buildable_units[static_cast<size_t>(i)];
            const uint8_t beh = (static_cast<size_t>(type) < gd.units.size()) ? gd.units[static_cast<size_t>(type)].behavior : 0;
            if (static_cast<uint8_t>(beh - 9) > 1 && (beh & 0xf7u) != 4)   // not a special
                w.submit_order(origorders::pack_param(ps, static_cast<uint8_t>(OrderType::BuildUnitCancel), type));   // 0x45a100
        }
        return;
    }
    const int btn = scroll_button_at(hud, mx, my);   // .c:587-650 (page scroll)
    if (btn >= 0) {
        int& scroll = (btn < 2) ? w.bldg_scroll : w.unit_scroll;
        const int count = static_cast<int>((btn < 2) ? w.buildable_buildings.size() : w.buildable_units.size());
        bool moved = false;
        if (btn == 1 || btn == 3) {   // .c:611-620 / 633-643
            if (rows + scroll < count) {
                const int rem = count - scroll;
                const int next = rows + scroll;
                scroll = (rows <= rem - rows) ? next : count - 1;
                moved = true;
            }
        } else if (scroll >= 1) {   // .c:601-609 / 623-630
            scroll = (rows <= scroll) ? scroll - rows : 0;
            moved = true;
        }
        play_key(gd, audio, moved ? "S_ICONSCROLL" : "S_ENDSCROLL", moved ? "SIDEBAR1.WAV" : "ENDLIST1.WAV");
        return;
    }
    // .c:595-598: viewport or radar box -> deselect everything
    if ((mx < hud.view_w && hud.view_y0 < my) ||
        (hud.radar_x < mx && mx < hud.radar_x + hud.radar_w && hud.radar_y < my && my < hud.radar_y + hud.radar_h))
        orig_4a5790_deselect_all(w);
}

// ---- left press (.c:666-674) -----------------------------------------------------------------------------
void orig_8dc980_left_press(const HudLayout& hud, const Frame& f, int cam_x, int cam_y, State& st) {
    st.box = false;
    if (f.mouse_x < hud.view_w && hud.view_y0 < f.mouse_y && f.mouse_y < hud.view_h + hud.view_y0) {
        st.box = true;   // .c:671-673: anchor in world pixels
        st.box_x = f.mouse_x + cam_x;
        st.box_y = (f.mouse_y + cam_y) - hud.view_y0;
    }
}

// ---- left release (.c:860-1479) --------------------------------------------------------------------------
void orig_bldg_icon_click(GameWorld& w, int i) {   // .c:930-944, i = row + scroll
    const uint8_t ps = ps_of(w);
    const auto& q = w.economy[ps].bldg_queue;
    if (q.building_type < 0 || static_cast<uint16_t>(q.progress) < 0x5a00u) {
        if (i >= 0 && i < static_cast<int>(w.buildable_buildings.size()))
            w.submit_order(origorders::pack_param(ps, static_cast<uint8_t>(OrderType::BuildBldgPick), w.buildable_buildings[static_cast<size_t>(i)]));   // 0x459f30
    } else if (w.economy[ps].bldg_place_pending == 0) {
        set_mouse_mode(w, kModePlace);   // .c:941-942
    }
}
namespace {
void release_sidebar(GameWorld& w, const GameData& gd, const HudLayout& hud, int rx, int ry) {
    const uint8_t ps = ps_of(w);
    if (w.sidebar_mode == SidebarMode::Upgrade) {   // .c:906-920
        const int slot = grid_slot(hud, rx, ry);
        if (slot > 7) return;
        if (slot < static_cast<int>(w.upgradeable_buildings.size()))
            w.start_upgrade_building_type(w.upgradeable_buildings[static_cast<size_t>(slot)], gd, nullptr);   // 0x4431d0 / 0x45a350
        return;
    }
    if (w.sidebar_mode == SidebarMode::Starport) {   // .c:921-929
        if (w.economy[ps].frigate_inbound != 0) return;
        const int slot = grid_slot(hud, rx, ry);
        if (slot >= 0 && slot < static_cast<int>(w.starport_units.size()))
            w.starport_add_to_basket(w.starport_units[static_cast<size_t>(slot)], gd, nullptr);   // 0x45a200
        return;
    }
    const int row = (ry - hud.icon_y0) / hud.row_step;
    if (rx < hud.bldg_col_x + hud.icon_w) {   // .c:930-944
        orig_bldg_icon_click(w, row + w.bldg_scroll);
        return;
    }
    const int i = row + w.unit_scroll;   // .c:945-983
    if (i < 0 || i >= static_cast<int>(w.buildable_units.size())) return;
    const int type = w.buildable_units[static_cast<size_t>(i)];
    if (type < 0 || static_cast<size_t>(type) >= gd.units.size()) return;
    const uint8_t beh = gd.units[static_cast<size_t>(type)].behavior;
    if (static_cast<uint8_t>(beh - 9) < 2 || (beh & 0xf7u) == 4) {
        if (!ready_special(w, gd, type, beh, (beh & 0xf7u) == 4)) return;   // .c:953-963 (+0x11 = 1 for 4 / 0xc)
        if (beh == 9) {
            set_mouse_mode(w, kModeAirstrike);   // .c:966-967
        } else if (beh == 10) {
            w.superweapon_target_unit = static_cast<uint8_t>(type);
            set_mouse_mode(w, kModeDeathHand);   // .c:969-970
        } else {
            w.submit_order(origorders::pack_45a440_special(ps, (beh == 4) ? 4 : 0xc, 0, 0));   // .c:972-977
        }
        return;
    }
    w.submit_order(origorders::pack_param(ps, static_cast<uint8_t>(OrderType::BuildUnitPick), type));   // 0x45a0b0
}

void release_default(GameWorld& w, const GameData& gd, const HudLayout& hud, const Frame& f, int cam_x, int cam_y,
                     AudioEngine* audio) {
    const uint8_t ps = ps_of(w);
    const uint32_t pxu = static_cast<uint32_t>(cam_x + f.mouse_x);   // .c:1005-1012
    const uint32_t pyu = static_cast<uint32_t>((f.mouse_y + cam_y) - hud.view_y0);
    const int tx = static_cast<int>(static_cast<uint8_t>(pxu >> 5));
    const int ty = static_cast<int>(static_cast<uint8_t>(pyu >> 5));
    const uint32_t fl = tile_flags(w, tx, ty);
    auto move_here = [&]() { submit_sel(w, origorders::pack_459450_move(w, ps, tx, ty)); };   // 0x459450 (+ 0x456d50 puff, 0x49f240(1))
    if (w.shroud_enabled && w.is_tile_shrouded(tx, ty)) {   // .c:1013 -> LAB_008de93b
        if (orig_4a57c0_any_selected_unit(w)) move_here();
        return;
    }
    uint8_t s = static_cast<uint8_t>(fl & 7u);
    const bool skip = !((fl & 7u) == ps || (fl & 0x3e8u) == 0);   // .c:1014-1020
    const int ui = orig_4a5270_unit_at(w, gd, pxu, pyu, &s, skip);
    const bool cloaked_enemy = ui >= 0 && (w.mission.units[static_cast<size_t>(ui)].uflags & 4u) != 0 && hostile(w, ps, s);
    if (ui < 0 || cloaked_enemy) {   // .c:1022-1114 no (visible) unit
        const int b = orig_4a5640_building_at(w, gd, tx, ty);
        if (b < 0) {
            if (!f.ctrl) {   // LAB_008de93b
                if (orig_4a57c0_any_selected_unit(w)) move_here();
                return;
            }
            if (!orig_4a58b0_any_selected_armed(w, gd)) return;   // .c:1028-1029
            submit_sel(w, origorders::pack_4598d0_attack_tile(w, gd, ps, tx, ty));   // .c:1030
            return;
        }
        auto& bb = w.mission.buildings[static_cast<size_t>(b)];
        const auto* t = bt(gd, bb);
        const uint8_t bs = static_cast<uint8_t>(fl & 7u);
        const uint8_t bbeh = t ? t->behavior : 0;
        const bool f200 = t && (t->default_bldg_flags & 0x200u) != 0;   // DAT_006dc599 & 2
        if (bs == ps && !f.ctrl) {   // .c:1033-1064
            if (orig_4a59c0_all_selected_behavior(w, gd, 1) && bbeh == 4) {
                submit_sel(w, origorders::pack_459540_harvester_return(w, ps, bb.id));   // 0x459540
                return;
            }
            if (orig_4a57c0_any_selected_unit(w) && bbeh == 6 && orig_4a5940_any_selected_not_infantry(w, gd)) {
                submit_sel(w, origorders::pack_4595e0_repair_selected(w, gd, ps, bb.id));   // 0x4595e0
                return;
            }
            if (f200) {   // .c:1041-1054
                if (!bb.selected) { orig_4a5ab0_select_building(w, b); return; }   // LAB_008e09e4
                if (w.can_set_primary_building(bb.id, gd) && (origbldg::flags28(bb) & 0x80u) == 0) {
                    submit_sel(w, origorders::pack_459ea0_set_primary(w, ps, bb.id));   // 0x459ea0
                    play_eva_key(w, gd, audio, "PRIMARY");
                }
            }
            return;
        }
        if (!hostile(w, ps, bs) && !f.ctrl) {   // .c:1065-1070 friendly building: select it
            if (f200) orig_4a5ab0_select_building(w, b);
            return;
        }
        const int turret = orig_4a5860_first_selected_turret(w, gd);   // .c:1072
        if (turret < 0) {
            if (!orig_4a57c0_any_selected_unit(w)) {   // .c:1075-1079
                if (f200) orig_4a5ab0_select_building(w, b);
                return;
            }
            if (bs == ps && !orig_4a58b0_any_selected_armed(w, gd)) return;   // .c:1080-1081
            const uint32_t f28 = origbldg::flags28(bb);
            bool attack = false;
            if (orig_4a59c0_all_selected_behavior(w, gd, 4)) {   // .c:1082-1095
                attack = (f28 & 0x1000200u) == 0x200u;
            } else {
                attack = !orig_4a59c0_all_selected_behavior(w, gd, 3) || (f28 & 0x1000400u) == 0x400u;
            }
            if (attack) submit_sel(w, origorders::pack_459800_attack_building(w, gd, ps, bb.id));   // 0x459800
            return;
        }
        const auto& tb = w.mission.buildings[static_cast<size_t>(turret)];   // .c:1099-1111
        const auto* tt = bt(gd, tb);
        const int bot_y = (tb.y_fp != 0) ? px_of(tb.y_fp) : ((tb.tile_y + (tt ? tt->tiles_h : 1)) * 32);
        int cx = 0, cy = 0;
        origcombat::orig_497390_closest_bldg_tile(gd, bb, (tb.tile_x * 32 + 16) >> 5,
                                                  (bot_y - (tt ? static_cast<int>(tt->y_pixel_offset) : 0) + 16) >> 5, &cx, &cy);
        if (origcombat::orig_497140_can_bldg_attack_tile(w, gd, tb, cx, cy, false)) {
            submit_sel(w, origorders::pack_459de0_bldg_attack_bldg(w, gd, ps, bb.id));   // 0x459de0
        } else if (f200) {
            orig_4a5ab0_select_building(w, b);
        }
        return;
    }
    auto& u = w.mission.units[static_cast<size_t>(ui)];
    const auto* t = ut(gd, u);
    const bool inf = t && t->is_infantry != 0;
    if (s == ps && !f.ctrl) {   // .c:1115-1163 own unit
        if (f.alt && orig_4a5980_any_selected_infantry(w, gd) && inf) {   // .c:1116-1119 -> LAB_008de948
            move_here();
            return;
        }
        if (f.shift) {   // .c:1157-1161
            orig_4a5a50_select_unit(w, ui, true);
            orig_49f240_selection_voice(w, gd, audio, false);
            return;
        }
        if (!u.selected) {   // .c:1121-1125
            orig_4a5a50_select_unit(w, ui, false);
            orig_49f240_selection_voice(w, gd, audio, false);
            return;
        }
        const uint8_t beh = t ? t->behavior : 0;   // .c:1126-1156
        auto deploy = [&]() { w.submit_order(origorders::pack_param(ps, static_cast<uint8_t>(OrderType::UnitDeploy), u.id)); };   // 0x45a3f0
        auto reselect = [&]() { orig_4a5a50_select_unit(w, ui, false); orig_49f240_selection_voice(w, gd, audio, false); };
        if (beh == 6) {
            if (!w.can_deploy_mcv(u, gd)) { play_eva_key(w, gd, audio, "CANTDEPLOY", "DPLOY"); return; }   // 0x8fcb60
            deploy();
            return;   // .c:1136-1137 break (no voice)
        }
        if (beh == 7) {
            if (u.st == 0x1f) return;   // .c:1140
            deploy();
        } else if (beh == 0x0e) {
            if ((fl & 0x10000u) == 0) { reselect(); return; }   // .c:1143-1148 (CTile +6 bit 0 = flags 0x10000)
            deploy();
        } else if (beh == 4) {
            if (u.cloak_energy < 0xa0) { reselect(); return; }   // .c:1153
            deploy();
        } else {
            orig_4a5a50_select_unit(w, ui, false);   // LAB_008e05ab
        }
        orig_49f240_selection_voice(w, gd, audio, false);   // .c:1162
        return;
    }
    if (!hostile(w, ps, s) && !f.ctrl) {   // .c:1164-1166 friendly unit: select it
        orig_4a5a50_select_unit(w, ui, false);
        return;
    }
    if (orig_4a57c0_any_selected_unit(w)) {   // .c:1169-1187
        if (!f.alt || !inf || s == ps) {
            submit_sel(w, origorders::pack_4596f0_attack_unit(w, gd, ps, u.id));
        } else if (orig_4a5a10_any_selected_crusher(w, gd) && (fl & 0x2000u) != 0) {
            submit_sel(w, origorders::pack_459450_move(w, ps, tx, ty));
        } else {
            submit_sel(w, origorders::pack_4596f0_attack_unit(w, gd, ps, u.id));
        }
        return;
    }
    const int turret = orig_4a5860_first_selected_turret(w, gd);   // .c:1188-1197
    if (turret < 0 ||
        !origcombat::orig_497140_can_bldg_attack_tile(w, gd, w.mission.buildings[static_cast<size_t>(turret)], tx, ty, false)) {
        orig_4a5a50_select_unit(w, ui, false);
    } else {
        submit_sel(w, origorders::pack_459d20_bldg_attack_unit(w, gd, ps, u.id));   // 0x459d20
    }
}
}  // namespace

void orig_8dc980_left_release(GameWorld& w, const GameData& gd, const HudLayout& hud, const Frame& f, int rel_x,
                              int rel_y, int cam_x, int cam_y, State& st, AudioEngine* audio) {
    const uint8_t ps = ps_of(w);
    const bool box = st.box &&
                     std::abs((st.box_x - cam_x) - rel_x) >= 4 &&
                     std::abs((hud.view_y0 + st.box_y - cam_y) - rel_y) >= 4;   // .c:898-902
    st.box = false;   // .c:1478
    if (box) {   // .c:1470-1476
        if (orig_4a5ae0_box_select(w, st.box_x, st.box_y, rel_x + cam_x, (cam_y + rel_y) - hud.view_y0))
            orig_49f240_selection_voice(w, gd, audio, false);
        set_mouse_mode(w, kModeNormal);
        return;
    }
    if (hud.bldg_col_x < rel_x && rel_x < hud.unit_col_x + hud.icon_w && hud.icon_y0 < rel_y &&
        rel_y < hud.icon_rows * hud.row_step + hud.icon_y0) {   // .c:903-905
        release_sidebar(w, gd, hud, rel_x, rel_y);
        return;
    }
    if (w.radar_view_mode == 0 && !w.radar_toggled_crest && radar_inside(w, hud, f.mouse_x, f.mouse_y)) {   // .c:986-989
        if (w.has_radar_online(gd)) {   // .c:990-998: 0x459450 to the radar square, then 0x49f240(1)
            const int rx = f.mouse_x - radar_off_x(w, hud) - hud.radar_x;
            const int ry = f.mouse_y - radar_off_y(w, hud) - hud.radar_y;
            submit_sel(w, origorders::pack_459450_move(w, ps, rx, ry));
        }
        return;
    }
    const int mode = mouse_mode(w);   // .c:1001 switch (DAT_00516438)
    const int tx = static_cast<int>(static_cast<uint32_t>(f.mouse_x + cam_x) >> 5);
    const int ty = static_cast<int>(static_cast<uint32_t>((f.mouse_y + cam_y) - hud.view_y0) >> 5);
    switch (mode) {
        case kModePlace: {   // .c:1213-1234
            if (!in_view(hud, f.mouse_x, f.mouse_y)) return;
            const int btype = w.economy[ps].bldg_queue.building_type;
            const int px = rel_x + cam_x;
            const int ptx = ((px < 0) ? px + 0x1f : px) >> 5;
            const int pty = static_cast<int>(static_cast<uint32_t>((cam_y - hud.view_y0) + rel_y) >> 5);
            if (btype >= 0 && w.economy[ps].bldg_queue.done() && w.can_place_building(ps, btype, ptx, pty, gd)) {   // DAT_0051643d
                w.submit_order(origorders::pack_459fd0_place(ps, btype, ptx, pty));   // 0x459fd0
                if (!w.is_multiplayer) w.economy[ps].bldg_place_pending = 1;   // .c:1225 +0x2652d = 1 ([modern MP]: local only)
                set_mouse_mode(w, kModeNormal);   // LAB_008dce72
            } else {
                play_eva_key(w, gd, audio, "CANTBUILD", "PLACE");   // .c:1228-1232, mode stays 1
            }
            return;
        }
        case kModeRepair: {   // .c:1235-1274
            if (!(f.mouse_x < hud.view_w && hud.view_y0 < f.mouse_y)) return;
            const int b = orig_4a5640_building_at(w, gd, tx, ty);
            if (b < 0) {
                uint8_t s = 0xff;
                const int ui = orig_4a5270_unit_at(w, gd, static_cast<uint32_t>(f.mouse_x + cam_x),
                                                   static_cast<uint32_t>((f.mouse_y + cam_y) - hud.view_y0), &s, false);
                if (ui >= 0 && w.has_repair_pad(ps, gd) && s == ps) {
                    const auto& u = w.mission.units[static_cast<size_t>(ui)];
                    const auto* t = ut(gd, u);
                    if (t && u.hp < t->max_hp && t->is_infantry == 0) {
                        if (audio) {   // .c:1254-1261: the unit's order voice, house slot min(house, 2), variant tick % 3
                            const uint32_t h = std::min<uint32_t>(w.mission.side_house[s & 7u], 2u);
                            const int sid = t->order_voices[h][w.tick % 3u];
                            std::string n = (sid >= 0) ? gd.get_sample_name(sid) : std::string();
                            for (char& c : n) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                            if (!n.empty() && n.find('.') == std::string::npos) n += ".AUD";
                            if (!n.empty()) audio->play_sample(n, false);   // 0x8dc980.c:1258 (.., 0, 0, 0)
                        }
                        w.submit_order(origorders::pack_459690_repair_one(ps, u.id));   // 0x459690
                    }
                }
            } else {
                const auto& bb = w.mission.buildings[static_cast<size_t>(b)];
                const auto* t = bt(gd, bb);
                if ((bb.side & 7u) == ps && t && (t->default_bldg_flags & 0x200u) != 0 && bb.hp < t->max_hp)
                    w.submit_order(origorders::pack_param(ps, static_cast<uint8_t>(OrderType::ToggleBldgRepair), bb.id));   // 0x45a150
            }
            return;
        }
        case kModeSell: {   // .c:1275-1304
            if (!(f.mouse_x < hud.view_w && hud.view_y0 < f.mouse_y)) return;
            const int px = rel_x + cam_x;
            const int stx = ((px < 0) ? px + 0x1f : px) >> 5;
            const int sty = static_cast<int>(static_cast<uint32_t>((rel_y + cam_y) - hud.view_y0) >> 5);
            const int b = orig_4a5640_building_at(w, gd, stx, sty);
            if (b >= 0) {
                const auto& bb = w.mission.buildings[static_cast<size_t>(b)];
                if ((bb.side & 7u) == ps && (origbldg::flags28(bb) & 6u) == 0)
                    w.submit_order(origorders::pack_param(ps, static_cast<uint8_t>(OrderType::SellBuilding), bb.id));   // 0x45a1a0
                // .c:1293-1301: the capture cheat needs DAT_004eb008 == 0 (debug build) -- not reachable
            }
            return;
        }
        case kModeAirstrike:
        case kModeDeathHand: {   // .c:1305-1466
            if (!in_view(hud, f.mouse_x, f.mouse_y)) return;
            const uint8_t beh = (mode == kModeAirstrike) ? 9 : 10;
            if (ready_special(w, gd, -1, beh, true))                 // .c:1309-1380: +0x11 = 1 on every ready slot
                w.submit_order(origorders::pack_45a440_special(ps, beh, tx, ty));   // 0x45a440(side, 9 / 10, x, y)
            set_mouse_mode(w, kModeNormal);   // LAB_008dce72
            return;
        }
        default:
            if (in_view(hud, f.mouse_x, f.mouse_y)) release_default(w, gd, hud, f, cam_x, cam_y, audio);
            return;
    }
}

// ---- hotkeys (.c:1509-1578) -------------------------------------------------------------------------------
bool orig_8dc980_hotkey(GameWorld& w, const GameData& gd, const HudLayout& hud, int vk, int& cam_x, int& cam_y,
                        State& st, AudioEngine* audio) {
    (void)st;
    const uint8_t ps = ps_of(w);
    if (w.is_multiplayer && w.side_is_spectator[ps]) return false;   // .c:1480-1482 (+0x110 observer)
    switch (vk) {
        case kVkStop: {   // .c:1509-1512 'S' -> 0x459c40
            SimOrder us{}, bs{};
            origorders::pack_459c40_stop(w, ps, &us, &bs);
            submit_sel(w, us);
            submit_sel(w, bs);
            return true;
        }
        case kVkScatter:   // .c:1519-1522 'X' -> 0x459a20
            submit_sel(w, origorders::pack_459a20_scatter(w, ps));
            return true;
        case kVkPrimary: {   // .c:1523-1526 'P' -> 0x459ea0 (every selected building, state != 0x11)
            for (const auto& b : w.mission.buildings) {
                if (own(w, b) && b.selected && b.bst != 0x11) {
                    submit_sel(w, origorders::pack_459ea0_set_primary(w, ps, b.id));
                    break;
                }
            }
            return true;
        }
        case kVkGuard:   // .c:1527-1537 'G': only with an armed unit selected (0x4a58b0)
            if (orig_4a58b0_any_selected_armed(w, gd)) submit_sel(w, origorders::pack_459980_guard(w, gd, ps));
            return true;
        case kVkRetreat: {   // .c:1538-1548 'R'
            int rx = 0, ry = 0;
            if (orig_4a57c0_any_selected_unit(w) && w.compute_retreat_tile(ps, gd, rx, ry))   // 0x46e3f0
                submit_sel(w, origorders::pack_459ab0_retreat(w, ps, rx, ry));
            return true;
        }
        case kVkSelectAll:   // .c:1554-1557 'E': box over the whole view (no voice)
            orig_4a5ae0_box_select(w, cam_x, cam_y, hud.view_w + cam_x, hud.view_h + cam_y);
            return true;
        case kVkCenterNext:   // .c:1558-1563 'N'
            orig_4a5de0_select_next(w);
            orig_4a5c00_center_units(w, hud, cam_x, cam_y);
            return true;
        case kVkRepair:   // .c:1564-1567 'T': mode 2 (not a toggle)
            set_mouse_mode(w, kModeRepair);
            return true;
        case kVkSell:   // .c:1568-1571 'Y': mode 3
            set_mouse_mode(w, kModeSell);
            return true;
        case kVkHome:   // .c:1572-1578
            if (!orig_4a5c00_center_units(w, hud, cam_x, cam_y)) orig_4a5cd0_center_buildings(w, gd, hud, cam_x, cam_y);
            return true;
        default:
            return false;
    }
}

// ---- bookmarks and teams (.c:1579-1687) -------------------------------------------------------------------
void orig_8dc980_held_keys_frame(GameWorld& w, const GameData& gd, const HudLayout& hud, const Frame& f,
                                 const std::array<bool, 4>& bm_held, const std::array<bool, 10>& team_held,
                                 int& cam_x, int& cam_y, State& st, AudioEngine* audio) {
    const uint8_t ps = ps_of(w);
    if (w.is_multiplayer && w.side_is_spectator[ps]) return;
    const bool unlocked = camera_unlocked(w);
    if (unlocked && !f.ctrl) {   // .c:1579-1597 recall (no clamp in the original)
        for (int i = 0; i < 4; ++i) {
            if (bm_held[static_cast<size_t>(i)]) {
                cam_y = st.bm_y[static_cast<size_t>(i)];
                cam_x = st.bm_x[static_cast<size_t>(i)];
            }
        }
    } else if (f.ctrl) {   // .c:1598-1616 store (also while locked)
        for (int i = 0; i < 4; ++i) {
            if (bm_held[static_cast<size_t>(i)]) {
                st.bm_x[static_cast<size_t>(i)] = cam_x;
                st.bm_y[static_cast<size_t>(i)] = cam_y;
            }
        }
    }
    auto deselect_other_sides = [&]() {   // 0x46cb00 / 0x46cb20 for every side but the player's
        for (auto& u : w.mission.units) if ((u.side & 7u) != ps) u.selected = false;
        for (auto& b : w.mission.buildings) if ((b.side & 7u) != ps) b.selected = false;
    };
    for (int i = 0; i < 10; ++i) {   // .c:1617-1687, team i = canonical key '0' + i
        auto& latch = st.team_latch[static_cast<size_t>(i)];
        if (!team_held[static_cast<size_t>(i)]) { latch = 0; continue; }
        if (f.ctrl) {
            orig_44b170_assign_team(w, i);   // .c:1683
        } else if (f.alt) {   // .c:1669-1680
            if (orig_46cb40_select_team(w, i, true)) {
                if (latch == 0) {
                    orig_49f240_selection_voice(w, gd, audio, false);
                    latch = 1;
                }
                orig_46cbd0_center_team(w, hud, i, cam_x, cam_y);
            }
        } else if (f.shift) {   // .c:1646-1666 (disasm 0x8dd022: the voice only when the latch is already set)
            if (orig_46cb40_select_team(w, i, false) && latch != 0) {
                latch = 1;
                orig_49f240_selection_voice(w, gd, audio, false);
                deselect_other_sides();
            }
        } else if (orig_46cb40_select_team(w, i, true) && latch == 0) {   // .c:1624-1644
            latch = 1;
            orig_49f240_selection_voice(w, gd, audio, false);
            deselect_other_sides();
        }
    }
}

}  // namespace originput
}  // namespace d2k
