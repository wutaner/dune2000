#pragma once

#include "assets/r16.h"

#include <algorithm>
#include <cstdint>

namespace d2k {

// Gruntmods 1.6.7 HD HUD layout formulas ported 1:1 from 0x8d1830.c & 0x8d1ce0.c
// Largest game resolution accepted from settings.cfg / dune2000.ini / --res (8K); anything above is ignored
// instead of allocating a frame buffer of gigabytes on every launch.
constexpr int kMaxGameResW = 7680;
constexpr int kMaxGameResH = 4320;

struct HudLayout {
    static constexpr int kEdgeScrollMargin = 12;

    int screen_w = 1280;
    int screen_h = 720;

    int view_x0 = 0;
    int view_y0 = 20;       // DAT_004e41dc = 20
    int view_w = 1120;
    int view_h = 700;

    int sidebar_x = 1120;
    int radar_x = 1137;     // DAT_004e41e4 = W - 0x8F = sidebar_x + 17 (497 on 640x400!)
    int radar_y = 8;        // DAT_004e41e8 = 8
    int radar_w = 128;
    int radar_h = 128;

    // Authentic 8-digit Credits LCD box in top bar (DAT_004e4214 = W - 0xFA = 390, DAT_004e4218 = 80)
    int credits_cx = 1070;
    int credits_x0 = 1030;
    int credits_x1 = 1110;

    // Authentic 10px-wide UI_ENG.R16 Power Bar (DAT_004e420c = W - 0x9B = sidebar_x + 5, y=172..screen_h-29)
    int power_x0 = 1125;
    int power_x1 = 1134;
    int power_y0 = 172;
    int power_y1 = 691;

    int bldg_col_x = 1141;  // DAT_004e41fc = W - 0x8B = sidebar_x + 21 (501 on 640x400!)
    int unit_col_x = 1203;  // DAT_004e4204 = W - 0x4D = sidebar_x + 83 (563 on 640x400!)
    int icon_y0 = 184;      // DAT_004e4200 = 184 (4 * 47 = 188 -> ends right at y=372 = 400-28!)
    int icon_w = 60;        // DAT_004e41f0 = 60
    int icon_h = 47;        // DAT_004e41f4 = 47
    int row_step = 47;      // DAT_004e41f8 = 47
    int icon_rows = 11;     // 0x8d1830.c:46: (H - 212) / 47 -> 4 rows at 640x400
    int scroll_y0 = 693;

    // UI_ENG.R16 buttons 4..8 below radar (y = 138..169):
    //   [4] Repair (493,138), [5] Sell (518,138), [6] MapToggle (549,141), [7] Guard (573,138), [8] Retreat (599,138)
    int btn_y0 = 138;
    int btn_y1 = 169;
    int repair_x0 = 1133;      // sidebar_x + 13
    int repair_x1 = 1157;
    int sell_x0 = 1158;        // sidebar_x + 38
    int sell_x1 = 1187;
    int map_toggle_x0 = 1189;  // sidebar_x + 69
    int map_toggle_x1 = 1212;
    int map_toggle_y0 = 141;   // UI_ENG.R16 btn[6] 24x24 (141..164)
    int map_toggle_y1 = 164;
    int guard_x0 = 1213;       // sidebar_x + 93
    int guard_x1 = 1238;
    int retreat_x0 = 1239;     // sidebar_x + 119
    int retreat_x1 = 1270;

    // UI_ENG.R16 buttons 9/12 (UPGRADE/MAIN at 499,167, 62x16) & 10/13 (STARPORT/MAIN at 563,167, 62x16)
    int tab_y0 = 167;
    int tab_y1 = 182;
    int upgrade_x0 = 1139;     // sidebar_x + 19
    int upgrade_x1 = 1200;     // + 62 - 1
    int starport_x0 = 1203;    // sidebar_x + 83
    int starport_x1 = 1264;    // + 62 - 1

    // UI_ENG.R16 button 14 (PURCHASE at 501,374, 122x26)
    int purchase_x0 = 1141;    // sidebar_x + 21
    int purchase_x1 = 1262;
    int purchase_y0 = 694;     // screen_h - 26

    static HudLayout compute(int w, int h) {
        HudLayout L;
        L.screen_w = std::max(640, w);
        L.screen_h = std::max(400, h);

        L.view_x0 = 0;
        L.view_y0 = 20;
        L.sidebar_x = L.screen_w - 160;
        L.view_w = L.sidebar_x;
        L.view_h = L.screen_h - L.view_y0;

        L.radar_x = L.screen_w - 0x8F;     // sidebar_x + 17 (497 on 640x400!)
        L.radar_y = 8;
        L.radar_w = 128;
        L.radar_h = 128;

        L.credits_x0 = L.screen_w - 0xFA;  // sidebar_x - 90 (390 on 640x400!)
        L.credits_x1 = L.credits_x0 + 80;  // 470 on 640x400
        L.credits_cx = (L.credits_x0 + L.credits_x1) / 2;

        L.power_x0 = L.screen_w - 0x9B;    // sidebar_x + 5 (485 on 640x400)
        L.power_x1 = L.power_x0 + 9;
        L.power_y0 = 172;                  // Full sidebar height: 172..371 (200px) at 640x400, 172..(H-29) on HD
        L.power_y1 = L.screen_h - 29;

        L.bldg_col_x = L.screen_w - 0x8B;  // sidebar_x + 21 (501 on 640x400!)
        L.unit_col_x = L.screen_w - 0x4D;  // sidebar_x + 83 (563 on 640x400!)
        L.icon_y0 = 184;                   // DAT_004e4200 = 184
        L.icon_w = 60;                     // DAT_004e41f0 = 60
        L.icon_h = 47;                     // DAT_004e41f4 = 47
        L.row_step = 47;                   // DAT_004e41f8 = 47
        L.icon_rows = std::max(4, (L.screen_h - 212) / L.row_step);  // 0x8d1830.c:46 -> 4 rows at 640x400
        L.scroll_y0 = L.screen_h - 27;

        L.btn_y0 = 138;
        L.btn_y1 = 169;
        L.repair_x0 = L.sidebar_x + 13;
        L.repair_x1 = L.sidebar_x + 37;
        L.sell_x0 = L.sidebar_x + 38;
        L.sell_x1 = L.sidebar_x + 68;
        L.map_toggle_x0 = L.sidebar_x + 69;
        L.map_toggle_x1 = L.sidebar_x + 92;
        L.map_toggle_y0 = 141;
        L.map_toggle_y1 = 164;
        L.guard_x0 = L.sidebar_x + 93;
        L.guard_x1 = L.sidebar_x + 118;
        L.retreat_x0 = L.sidebar_x + 119;
        L.retreat_x1 = L.sidebar_x + 150;

        L.tab_y0 = 167;
        L.tab_y1 = 182;
        L.upgrade_x0 = L.sidebar_x + 19;
        L.upgrade_x1 = L.sidebar_x + 80;
        L.starport_x0 = L.sidebar_x + 83;
        L.starport_x1 = L.sidebar_x + 144;

        L.purchase_x0 = L.sidebar_x + 21;
        L.purchase_x1 = L.sidebar_x + 142;
        L.purchase_y0 = L.screen_h - 26;
        return L;
    }
};

// Procedural Port of FUN_008d1830 + FUN_008d1ce0:
// - At classic 640x400, preserves original UIBB.R16 untouched (with 0x8d1ce0:183-218 power-pip cleanup).
// - At HD resolutions, generates crisp W x H UIBB RGB555 frame with exact x=21..80 & x=83..142 icon slots
inline RawImage16 build_hd_uibb(const RawImage16& base_uibb, int w, int h) {
    RawImage16 out;
    out.width = std::max(640, w);
    out.height = std::max(400, h);
    out.pixels.assign(static_cast<size_t>(out.width) * static_cast<size_t>(out.height), 0);

    if (base_uibb.width < 640 || base_uibb.height < 400) return out;
    const uint16_t* src = base_uibb.pixels.data();
    uint16_t* dst = out.pixels.data();

    if (out.width == 640 && out.height == 400) {
        std::copy(src, src + 640 * 400, dst);
        // Clean baked-in power demand pip at y=268..273, x=485..490 (0x8d1ce0.c:183-218)
        for (int dy = 0; dy < 6; ++dy) {
            for (int dx = 0; dx < 6; ++dx) {
                dst[(268 + dy) * 640 + (485 + dx)] = src[(260 + dy) * 640 + (485 + dx)];
            }
        }
        return out;
    }

    const int sb_x = out.width - 160;

    // 1. Copy top-left OPTIONS button (x=0..70, y=0..19 — exact DAT_004e41dc = 20px top bar, 0x8d1ce0:90,124-181)
    for (int y = 0; y < 20; ++y) {
        for (int x = 0; x < 71; ++x) {
            dst[y * out.width + x] = src[y * 640 + x];
        }
    }

    // 2. Tile top bar middle bezel strip (src x=71..375, width=305, y=0..19) across x=71 .. out.width-264
    const int top_right_start = std::max(71, out.width - 264);
    for (int y = 0; y < 20; ++y) {
        for (int x = 71; x < top_right_start; ++x) {
            const int sx = 71 + ((x - 71) % 305);
            dst[y * out.width + x] = src[y * 640 + sx];
        }
        // Copy top-right bezel + credits box (src x=376..639) pinned to right edge
        for (int i = 0; i < 264; ++i) {
            const int dx = out.width - 264 + i;
            if (dx >= 71) {
                dst[y * out.width + dx] = src[y * 640 + (376 + i)];
            }
        }
    }

    // 3. Copy upper sidebar (radar + action buttons, src x=480..639, y=0..183) to right edge
    for (int y = 0; y < 184; ++y) {
        for (int x = 0; x < 160; ++x) {
            dst[y * out.width + sb_x + x] = src[y * 640 + 480 + x];
        }
    }

    // 4. Tile sidebar middle section (src x=480..639, y=184..342, height=159) down to out.height - 28
    //    Clearing exact icon slot interiors x=21..80 & x=83..142 to dark RGB555 0x0C02 (0x8d1ce0:257-335),
    //    preserving the 2px bronze vertical divider at x=81..82 and right bezel at x=143..159
    const int bottom_y = out.height - 28;
    for (int y = 184; y < bottom_y; ++y) {
        const int sy = 184 + ((y - 184) % 159);
        for (int x = 0; x < 160; ++x) {
            uint16_t px = src[sy * 640 + 480 + x];
            if ((x >= 21 && x < 81) || (x >= 83 && x < 143)) {
                px = 0x0C02;
            }
            dst[y * out.width + sb_x + x] = px;
        }
    }

    // 4.5 Full-Height HD Power Bar housing (y = 172 .. bottom_y - 1):
    //     Preserves top bezel cap at y = 171 (from 0..183 copy), tiles clean left/right bevel rails across
    //     the entire sidebar height (removing the baked-in y=268..273 pip), and caps y = bottom_y - 1 with src y = 371
    for (int y = 172; y < bottom_y; ++y) {
        int sy = (y == bottom_y - 1) ? 371 : ((y < 184) ? y : (184 + ((y - 184) % 159)));
        if (sy >= 268 && sy < 274) sy -= 8;  // Clean baked-in power demand pip (0x8d1ce0:183-218)
        for (int x = 3; x <= 15; ++x) {
            dst[y * out.width + sb_x + x] = src[sy * 640 + 480 + x];
        }
    }

    // 5. Copy sidebar bottom cap (scroll arrows & bottom bezel, src x=480..639, y=372..399, h=28)
    for (int i = 0; i < 28; ++i) {
        const int dy = bottom_y + i;
        if (dy < 0 || dy >= out.height) continue;
        for (int x = 0; x < 160; ++x) {
            dst[dy * out.width + sb_x + x] = src[(372 + i) * 640 + 480 + x];
        }
    }

    return out;
}

}  // namespace d2k
