#pragma once

// Roadmap step 13: the battlefield and radar drawing of DUNE2000.DAT, function by function.
//
// Presentation only. Everything here reads the simulation (GameWorld / MissionState / the ported
// original fields of units and buildings) and writes pixels; nothing writes simulation state and
// nothing calls sim_rand(). The audit of the original draw tree is re/map_v2/shards/s13_render.tsv
// and s13_render_findings.md.
//
// Per-frame order of the original (main loop disasm 0x448f83..0x4491e0):
//   0x4239f0 / 0x4239b0 backdrop -> 0x423d20 terrain + craters -> 0x428ca0 battlefield
//   [-> 0x4241e0 / 0x4245e0 / 0x4243e0 debug overlays when DAT_005178c8] -> 0x423c50 drag box
//   -> radar (0x425c60 stats, or 0x442910(side, 1) && power >= 100 ? 0x426000 : 0x425fa0)
//   -> 0x425860 power bar -> 0x425560 credits -> 0x8d84b0 timer + messages -> sidebar tab
//   (0x426e80 / 0x427690 / 0x4278a0) -> 0x427cc0 buttons.
// 0x428ca0: placement grid (0x8d8ac0 / 0x8d9190) -> 0x42af00 infantry standing on a vehicle square
//   -> 0x427d50 foundations -> 0x45d550 particles -> 0x428e30 crates + sorted buildings / ground
//   units (0x42aa90) + explosions / aircraft (0x4282f0, 0x42a5d0 twice) -> 0x428070 bullets
//   -> 0x428220 move puffs -> 0x423fb0 shroud.

#include "assets/templates.h"
#include "game/hud_layout.h"
#include "game/world.h"
#include "platform/video.h"

#include <cstdint>
#include <vector>

namespace d2k::origrender {

// ---- pure helpers (self-tested) ----

// 0x44e580: wall / turret-base connection frame (+0x20) from the 0x400 bit of the four neighbours
// (0x44e540 = in bounds && CTile flags & 0x400). Bits N=1, S=2, W=4, E=8 (0x44e580.c:19-23).
int orig_44e580_wall_frame(const MissionState& m, int x, int y);
int orig_44e580_frame_of_mask(int mask);   // the switch of 0x44e580.c:25-58

// 0x42aa90 AddToDisplayList: the sort list is a singly linked list in insertion order of the
// passes (side 0..n: its buildings, then its ground units). A new entry goes in front of the first
// entry whose key is >= its own key, i.e. among equal keys the later object is drawn first.
struct DisplayEntry {
    int key = 0;
    int next = -1;
    int payload = 0;
};
struct DisplayList {
    std::vector<DisplayEntry> e;
    int head = -1;
    void insert(int key, int payload);
    std::vector<int> order() const;   // payloads in draw order
};

// 0x428e30 / 0x42af00 health bar: colour (0x44acc0 init: 0xc80000 / 0xdcdc00 / 0x00c800 through
// 0x42f3d0 as RGB555 = r>>3, g>>3, b>>3) and the last x of the line (x + 1 .. x + 1 + len inclusive).
uint16_t orig_hp_bar_colour(int hp, int max_hp);
int orig_hp_bar_len(int box_w, int hp, int max_hp);

// 0x426000 + 0x8e1ad0: radar pixel of one square (terrain / building / shroud), 0 = black.
uint16_t orig_8e1ad0_radar_terrain(const GameWorld& w, const GameData& gd, int tx, int ty);

// ---- drawing ----
struct View {
    Framebuffer& fb;
    const GameData& gd;
    const GameWorld& w;
    const HudLayout& hud;
    int cam_x = 0;
    int cam_y = 0;
    ClipRect clip{};   // battlefield window (DAT_004e41dc .. + DAT_006dc538, 0 .. DAT_00786d48)
    uint8_t ps = 0;    // DAT_00798544
    bool show_debug = false;   // DAT_004eb008 == 0
};

void orig_423d20_terrain(const View& v);
// 0x428ca0 minus the placement grid (drawn by the caller between terrain and this call).
void orig_428ca0_battlefield(const View& v);
// 0x423c50 drag box (anchor and mouse in screen coordinates).
void orig_423c50_drag_box(const View& v, int ax, int ay, int mx, int my);
// 0x426000 radar (power and outpost already checked by the caller).
void orig_426000_radar(const View& v, const ClipRect& radar_clip, int rx, int ry, int rw, int rh);

}  // namespace d2k::origrender
