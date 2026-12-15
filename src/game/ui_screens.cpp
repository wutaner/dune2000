#include "game/ui_screens.h"
#include "game/hud_layout.h"
#include "game/version.h"
#include "game/save_load.h"
#include "platform/modern_eye.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_set>

namespace d2k {

namespace {

constexpr uint16_t rgb555(int r, int g, int b) {
    return static_cast<uint16_t>(((r & 31) << 10) | ((g & 31) << 5) | (b & 31));
}

constexpr uint16_t rgb888_to_555(uint32_t argb) {
    const int r = ((argb >> 16) & 0xFF) >> 3;
    const int g = ((argb >> 8) & 0xFF) >> 3;
    const int b = (argb & 0xFF) >> 3;
    return rgb555(r, g, b);
}

// [modern MP lobby, 8 sides] roster rows (humans, then AI players) inside the box (28, 58)-(326, 170), and
// the 8 NetColour swatches aligned to the left column right edge (x = 206..323)
constexpr float kLobbyRowTop = 72.0f;
constexpr float kLobbyRowH = 12.0f;
constexpr int kLobbyRowLast = 72 + 7 * 12;
// FONT.FNT glyphs carry 2 blank rows on top (ink rows 2..10 of 14), so a row's text is drawn at row_y - 1
// to sit inside its 12 px highlight bar
constexpr float kLobbySwatchX = 206.0f;
constexpr float kLobbySwatchStep = 15.0f;
constexpr float kLobbySwatchW = 12.0f;

// Fallback UI_DATA/colours.uib RGB555 values (overridden live by gd.get_ui_colour when loaded)
constexpr uint16_t kUiWhite          = rgb555(31, 31, 31);
constexpr uint16_t kUiLGrey          = rgb555(25, 25, 25);   // RGB(200,200,200)
constexpr uint16_t kUiGrey           = rgb555(18, 18, 18);   // RGB(150,150,150)
constexpr uint16_t kUiRed            = rgb555(11, 0, 2);     // RGB(90,0,16)
constexpr uint16_t kUiDarkRed        = rgb555(7, 0, 1);      // RGB(58,0,12)
constexpr uint16_t kUiLightRed       = rgb555(17, 5, 1);     // RGB(141,41,8)
constexpr uint16_t kUiBtnUp          = rgb555(22, 16, 13);   // ButtonUpColour RGB(181,132,107)
constexpr uint16_t kUiBtnDn          = rgb555(19, 13, 10);   // ButtonDownColour RGB(155,106,86)
constexpr uint16_t kUiBoxOutline     = rgb555(15, 9, 5);     // JBoxOutLine RGB(122,77,46)
constexpr uint16_t kUiHighLightText  = rgb555(25, 20, 13);   // JHighLightText RGB(207,167,111)
constexpr uint16_t kUiNormalText     = rgb555(18, 15, 8);    // JNormalText RGB(150,127,66)
constexpr uint16_t kUiRubberDn       = rgb555(7, 7, 7);      // JRubberTextDn RGB(57,57,57)
constexpr uint16_t kColMagenta       = rgb555(31, 0, 31);

uint16_t ui_col(const GameData& gd, const char* name, uint16_t fallback) {
    const uint32_t v = gd.get_ui_colour(name, 0x12345678u);
    return (v == 0x12345678u) ? fallback : rgb888_to_555(v);
}

// [modern MP lobby] Plan 1: crisp retro pixel-art square badge with centered cream digit:
//   state 0 (free)  : semi-transparent dark charcoal fill + muted grey border + soft cream digit (lower visual weight)
//   state 1 (ally)  : deep pine green fill + soft green border + cream digit
//   state 2 (enemy) : dark brick red fill + soft rose-red border + cream digit
//   state 3 (self)  : deep pine green fill + light gold border + cream digit
//   hover           : bright gold border (+ bright cream digit)
//   focused (non-self host selection): crisp 1px outer highlight border
void draw_tiny_number_solid(Framebuffer& fb, int x, int y, int n, int k, uint16_t col,
                            int bx0, int by0, int bx1, int by1) {
    static constexpr uint16_t kDig[10] = {0x7B6F, 0x2C97, 0x73E7, 0x73CF, 0x5BC9, 0x79CF, 0x79EF, 0x7249, 0x7BEF, 0x7BCF};
    const std::string t = std::to_string(n);
    uint16_t* px = fb.pixels16();
    for (size_t i = 0; i < t.size(); ++i) {
        const uint16_t g = kDig[(t[i] - '0') % 10];
        for (int r = 0; r < 5; ++r) {
            for (int c = 0; c < 3; ++c) {
                if (((g >> (14 - (r * 3 + c))) & 1) == 0) continue;
                for (int sy = 0; sy < k; ++sy) {
                    for (int sx = 0; sx < k; ++sx) {
                        const int xx = x + static_cast<int>(i) * 4 * k + c * k + sx;
                        const int yy = y + r * k + sy;
                        if (xx < bx0 || yy < by0 || xx >= bx1 || yy >= by1 ||
                            xx < 0 || yy < 0 || xx >= fb.width() || yy >= fb.height()) continue;
                        px[static_cast<size_t>(yy) * fb.width() + xx] = col;
                    }
                }
            }
        }
    }
}

void draw_spawn_mark(Framebuffer& fb, int cx, int cy, int s, int state, bool focused, bool hover, int n,
                     int bx0, int by0, int bx1, int by1) {
    uint16_t* px = fb.pixels16();
    // Plan 2 diamond badge with embedded pixel digit (rad=6 at 1x, rad=11 at 3x HD):
    //   state 3 (self)  : deep green diamond + cream-white border + crisp white digit
    //   state 1 (ally)  : deep green diamond, borderless + crisp white digit
    //   state 2 (enemy) : slightly brighter crimson-brick diamond, borderless + crisp white digit
    //   state 0 (free)  : dark warm grey-brown diamond, borderless + slightly dimmed digit
    //   hover           : bright gold border + crisp white digit
    const int rad = 5 * s + 1;
    const bool has_border = (state == 3 || hover);
    const int bw = has_border ? std::max(1, s) : 0;
    if (bx1 - bx0 > 2 * rad + 2) cx = std::clamp(cx, bx0 + rad, bx1 - 1 - rad);
    if (by1 - by0 > 2 * rad + 2) cy = std::clamp(cy, by0 + rad, by1 - 1 - rad);

    const uint16_t fill_col = (state == 3 || state == 1) ? rgb555(4, 13, 8)    // deep tactical green
                            : (state == 2)               ? rgb555(18, 5, 6)    // slightly brighter tactical red
                                                         : rgb555(9, 8, 6);    // dark warm grey-brown (free)
    const uint16_t border_col = hover ? rgb555(31, 29, 10)                     // hover: bright gold
                                      : rgb555(30, 29, 22);                    // self: warm cream-white
    const uint16_t text_col = (state == 0 && !hover) ? rgb555(23, 22, 19)      // free: slightly dimmed cream
                                                     : rgb555(31, 30, 28);     // occupied/hover: crisp cream-white

    const int span = (focused && state != 3 && !hover) ? (rad + 1) : rad;
    for (int oy = -span; oy <= span; ++oy) {
        const int py = cy + oy;
        if (py < by0 || py >= by1 || py < 0 || py >= fb.height()) continue;
        uint16_t* row = px + static_cast<size_t>(py) * fb.width();
        for (int ox = -span; ox <= span; ++ox) {
            const int md = std::abs(ox) + std::abs(oy);
            if (md > span) continue;
            const int x = cx + ox;
            if (x < bx0 || x >= bx1 || x < 0 || x >= fb.width()) continue;
            if (md > rad) {
                row[x] = rgb555(31, 31, 31);  // crisp 1px outer ring when host selects a non-self row
            } else if (has_border && md > rad - bw) {
                row[x] = border_col;
            } else {
                row[x] = fill_col;
            }
        }
    }

    const int digits = static_cast<int>(std::to_string(n).size());
    const int tw = digits * 4 * s - s;
    const int th = 5 * s;
    const int nx = cx - tw / 2;
    const int ny = cy - th / 2;
    draw_tiny_number_solid(fb, nx, ny, n, s, text_col, bx0, by0, bx1, by1);
}

// 27 Arrakis territory coordinates & dagger centroids extracted from DUNE2000.DAT (0x4be3f4)
struct GlobeRegionCoord {
    int rx, ry;
    int dx, dy;
};
constexpr GlobeRegionCoord kGlobeRegions[27] = {
    {   1,  72,  24,  89 }, // R1
    {   1, 166,  15, 191 }, // R2
    {   1, 245,  41, 255 }, // R3
    {  34, 136,  58, 163 }, // R4
    {  63,  71, 103,  82 }, // R5
    { 112, 130, 157, 135 }, // R6
    { 101, 198, 136, 212 }, // R7
    { 107, 256, 149, 267 }, // R8
    { 178,  72, 211,  74 }, // R9
    { 206, 111, 233, 150 }, // R10
    { 203, 210, 230, 240 }, // R11
    { 276,  71, 335,  63 }, // R12
    { 264, 101, 303, 110 }, // R13
    { 263, 171, 299, 198 }, // R14
    { 275, 267, 339, 268 }, // R15
    { 313, 109, 361, 131 }, // R16
    { 347, 188, 384, 217 }, // R17
    { 391,  73, 415,  74 }, // R18
    { 402, 115, 450, 136 }, // R19
    { 435, 178, 493, 183 }, // R20
    { 406, 234, 452, 254 }, // R21
    { 470,  73, 504,  69 }, // R22
    { 517, 126, 557, 125 }, // R23
    { 563, 168, 589, 199 }, // R24
    { 501, 227, 540, 247 }, // R25
    { 547,  73, 585,  71 }, // R26
    { 563, 242, 590, 257 }, // R27
};

bool in_ui_rect(float ux, float uy, float x0, float y0, float w, float h) {
    return ux >= x0 && ux <= x0 + w && uy >= y0 && uy <= y0 + h;
}

bool g_skip_overlay_darken = false;

void darken_all(Framebuffer& fb) {
    if (g_skip_overlay_darken) return;
    uint16_t* p = fb.pixels16();
    const size_t n = static_cast<size_t>(fb.width()) * static_cast<size_t>(fb.height());
    for (size_t i = 0; i < n; ++i) {
        p[i] = static_cast<uint16_t>((p[i] & 0x7BDEu) >> 1);
    }
}

// Blit sub-rectangle [src_x0..src_x0+src_w, src_y0..src_y0+src_h] of UiImage mapped to UI rect (ux, uy, uw, uh).
// Preserves exact 8-bit BMP index 0 transparency + index 1 50% shadow + opaque black on TGA/BMP
void blit_ui_subimg(Framebuffer& fb, const UiTransform& tf, const UiImage& img,
                    int src_x0, int src_y0, int src_w, int src_h,
                    float ux, float uy, float uw, float uh,
                    bool skip_magenta = true) {
    if (img.empty() || src_w <= 0 || src_h <= 0) return;
    const int dx0 = tf.sx(ux);
    const int dy0 = tf.sy(uy);
    const int dw = tf.sw(uw);
    const int dh = tf.sh(uh);
    const int fb_w = fb.width();
    const int fb_h = fb.height();
    uint16_t* dst = fb.pixels16();

    const int x0 = std::max(0, dx0);
    const int y0 = std::max(0, dy0);
    const int x1 = std::min(fb_w, dx0 + dw);
    const int y1 = std::min(fb_h, dy0 + dh);
    if (x0 >= x1 || y0 >= y1) return;

    if (img.is_indexed8) {
        for (int y = y0; y < y1; ++y) {
            const int sy = std::clamp(src_y0 + ((y - dy0) * src_h) / dh, 0, img.height - 1);
            const uint8_t* srow = img.indices.data() + static_cast<size_t>(sy) * img.width;
            uint16_t* drow = dst + static_cast<size_t>(y) * fb_w;
            for (int x = x0; x < x1; ++x) {
                const int sx = std::clamp(src_x0 + ((x - dx0) * src_w) / dw, 0, img.width - 1);
                const uint8_t idx = srow[sx];
                if (idx == 0) continue;
                if (idx == 1 && img.has_shadow_idx1) {
                    drow[x] = static_cast<uint16_t>((drow[x] & 0x7BDEu) >> 1);
                } else {
                    drow[x] = img.pal[idx];
                }
            }
        }
    } else {
        for (int y = y0; y < y1; ++y) {
            const int sy = std::clamp(src_y0 + ((y - dy0) * src_h) / dh, 0, img.height - 1);
            const uint16_t* srow = img.pixels.data() + static_cast<size_t>(sy) * img.width;
            uint16_t* drow = dst + static_cast<size_t>(y) * fb_w;
            for (int x = x0; x < x1; ++x) {
                const int sx = std::clamp(src_x0 + ((x - dx0) * src_w) / dw, 0, img.width - 1);
                const uint16_t px = srow[sx];
                if (skip_magenta && px == kColMagenta) continue;
                drow[x] = px;
            }
        }
    }
}

void blit_ui_img(Framebuffer& fb, const UiTransform& tf, const UiImage& img,
                 float ux, float uy, float uw, float uh, bool skip_magenta = false) {
    blit_ui_subimg(fb, tf, img, 0, 0, img.width, img.height, ux, uy, uw, uh, skip_magenta);
}

// Westwood native-size blit: blits img at (ux, uy) using its EXACT native pixel dimensions
void blit_ui_native(Framebuffer& fb, const UiTransform& tf, const UiImage& img,
                    float ux, float uy, bool skip_magenta = true) {
    if (img.empty()) return;
    blit_ui_subimg(fb, tf, img, 0, 0, img.width, img.height,
                   ux, uy, static_cast<float>(img.width), static_cast<float>(img.height), skip_magenta);
}

// CCheckBox::Draw (0x48adc0:40) & CMultiStateBox::Draw (0x48b0e0:38) opaque native blit:
// Blits every pixel 100% opaque (index 0 & index 1 draw their true palette colors — fixes BICONDN, crests & worm icons!).
void blit_ui_opaque(Framebuffer& fb, const UiTransform& tf, const UiImage& img, float ux, float uy) {
    if (img.empty()) return;
    const int dx0 = tf.sx(ux);
    const int dy0 = tf.sy(uy);
    const int dw = tf.sw(static_cast<float>(img.width));
    const int dh = tf.sh(static_cast<float>(img.height));
    const int fb_w = fb.width();
    const int fb_h = fb.height();
    uint16_t* dst = fb.pixels16();
    const int x0 = std::max(0, dx0);
    const int y0 = std::max(0, dy0);
    const int x1 = std::min(fb_w, dx0 + dw);
    const int y1 = std::min(fb_h, dy0 + dh);
    if (x0 >= x1 || y0 >= y1) return;

    if (img.is_indexed8) {
        for (int y = y0; y < y1; ++y) {
            const int sy = std::clamp(((y - dy0) * img.height) / dh, 0, img.height - 1);
            const uint8_t* srow = img.indices.data() + static_cast<size_t>(sy) * img.width;
            uint16_t* drow = dst + static_cast<size_t>(y) * fb_w;
            for (int x = x0; x < x1; ++x) {
                const int sx = std::clamp(((x - dx0) * img.width) / dw, 0, img.width - 1);
                drow[x] = img.pal[srow[sx]];
            }
        }
    } else {
        for (int y = y0; y < y1; ++y) {
            const int sy = std::clamp(((y - dy0) * img.height) / dh, 0, img.height - 1);
            const uint16_t* srow = img.pixels.data() + static_cast<size_t>(sy) * img.width;
            uint16_t* drow = dst + static_cast<size_t>(y) * fb_w;
            for (int x = x0; x < x1; ++x) {
                const int sx = std::clamp(((x - dx0) * img.width) / dw, 0, img.width - 1);
                drow[x] = srow[sx];
            }
        }
    }
}

// CEditBox::Draw (0x48b560.c): permanent 1px JBoxOutLine border + (x+5, centered y) text + 2px block underline caret
// Word-wrap chat lines to max_w framebuffer pixels (a word longer than a line is cut by characters).
std::vector<std::string> wrap_chat_lines(const DuneFont& font, const std::deque<std::string>& log, int max_w) {
    std::vector<std::string> out;
    for (const auto& line : log) {
        std::string cur;
        size_t i = 0;
        while (i < line.size()) {
            size_t j = line.find(' ', i);
            if (j == std::string::npos) j = line.size();
            std::string word = line.substr(i, j - i);
            std::string cand = cur.empty() ? word : cur + " " + word;
            if (font.measure_text(cand) <= max_w) {
                cur = std::move(cand);
            } else {
                if (!cur.empty()) out.push_back(std::move(cur));
                cur.clear();
                while (!word.empty() && font.measure_text(word) > max_w) {
                    size_t k = word.size();
                    while (k > 1 && font.measure_text(word.substr(0, k)) > max_w) --k;
                    out.push_back(word.substr(0, k));
                    word.erase(0, k);
                }
                cur = std::move(word);
            }
            i = j + 1;
        }
        out.push_back(std::move(cur));
    }
    return out;
}

void draw_uil_editbox(Framebuffer& fb, const UiTransform& tf, const DuneFont& font,
                      const GameData& gd, float ux, float uy, float uw, float uh,
                      const std::string& text, bool focused, uint64_t now_ms,
                      bool fill_dark = false) {
    const ClipRect full{0, 0, fb.width(), fb.height()};
    const int x0 = tf.sx(ux);
    const int y0 = tf.sy(uy);
    const int x1 = tf.sx(ux + uw) - 1;
    const int y1 = tf.sy(uy + uh) - 1;
    if (fill_dark) {
        const uint16_t bg = ui_col(gd, "VDarkGrey", rgb555(4, 4, 4));
        fb.fill_rect(x0, y0, x1 + 1, y1 + 1, bg, full);
    }
    const uint16_t border_col = ui_col(gd, "JBoxOutLine", kUiBoxOutline);
    const uint16_t text_col = ui_col(gd, "JHighLightText", kUiHighLightText);
    fb.draw_rect_outline(x0, y0, x1, y1, border_col, full);

    int tx = tf.sx(ux + 5.0f);
    const int ty = tf.sy(uy + std::floor((uh - static_cast<float>(font.height())) * 0.5f));
    const ClipRect tclip{x0 + 2, y0 + 1, x1 - 1, y1};
    // text longer than the box: scroll left so the end and the caret stay visible
    const int overflow = (text.empty() ? 0 : font.measure_text(text)) + 6 - (x1 - 1 - tx);
    if (overflow > 0) tx -= overflow;
    font.draw_text(fb, tx, ty, text, text_col, tclip, false);

    if (focused && ((now_ms / 400u) & 1u) == 0) {
        const int tw = text.empty() ? 0 : (font.measure_text(text) + 1);
        const int cx0 = tx + tw;
        const int cy = ty + font.height() - 3;
        fb.draw_hline(cx0, cx0 + 4, cy - 1, text_col, tclip);
        fb.draw_hline(cx0, cx0 + 4, cy, text_col, tclip);
    }
}

// Scale MOUSE.R16 cursor sprite proportionally onto HD menu framebuffers
void blit_scaled_cursor(Framebuffer& fb, const UiTransform& tf, const SpriteR16* cur, int mx, int my) {
    if (!cur || cur->width <= 0 || cur->height <= 0) return;
    if (cur->bpp == 8 && (cur->pixels8.empty() || !cur->palette)) return;
    if (cur->bpp == 16 && cur->pixels16.empty()) return;
    const ClipRect full{0, 0, fb.width(), fb.height()};
    if (std::abs(tf.scale - 1.0f) < 0.05f) {
        fb.blit_sprite(mx - (cur->offset_x + 24), my - (cur->offset_y + 24), cur, full, true, true, nullptr);
        return;
    }
    const int dw = std::max(1, static_cast<int>(std::lround(cur->width * tf.scale)));
    const int dh = std::max(1, static_cast<int>(std::lround(cur->height * tf.scale)));
    const int dx0 = mx - static_cast<int>(std::lround((cur->offset_x + 24) * tf.scale));
    const int dy0 = my - static_cast<int>(std::lround((cur->offset_y + 24) * tf.scale));
    const int x0 = std::max(0, dx0);
    const int y0 = std::max(0, dy0);
    const int x1 = std::min(fb.width(), dx0 + dw);
    const int y1 = std::min(fb.height(), dy0 + dh);
    uint16_t* dst = fb.pixels16();
    for (int y = y0; y < y1; ++y) {
        const int sy = std::clamp(((y - dy0) * cur->height) / dh, 0, cur->height - 1);
        uint16_t* drow = dst + static_cast<size_t>(y) * fb.width();
        if (cur->bpp == 8) {
            const uint8_t* srow = cur->pixels8.data() + static_cast<size_t>(sy) * cur->width;
            for (int x = x0; x < x1; ++x) {
                const int sx = std::clamp(((x - dx0) * cur->width) / dw, 0, cur->width - 1);
                const uint8_t idx = srow[sx];
                if (idx == 0) continue;
                if (idx == 1) drow[x] = static_cast<uint16_t>((drow[x] & 0x7BDEu) >> 1);
                else drow[x] = (*cur->palette)[idx];
            }
        } else {
            const uint16_t* srow = cur->pixels16.data() + static_cast<size_t>(sy) * cur->width;
            for (int x = x0; x < x1; ++x) {
                const int sx = std::clamp(((x - dx0) * cur->width) / dw, 0, cur->width - 1);
                const uint16_t px = srow[sx];
                if (px == 0) continue;
                drow[x] = px;
            }
        }
    }
}

// Westwood TEXTBOX_UL (centered + underlined title in JHighLightText)
void draw_uil_title_ul(Framebuffer& fb, const UiTransform& tf, const DuneFont& font,
                       float ux, float uy, float uw, const std::string& text,
                       uint16_t col = kUiHighLightText) {
    const ClipRect clip{0, 0, fb.width(), fb.height()};
    const int cx = tf.sx(ux + uw * 0.5f);
    const int ty = tf.sy(uy);
    font.draw_text_centered(fb, cx, ty, text, col, clip, false);
    const int tw = font.measure_text(text);
    if (tw > 0) {
        fb.draw_hline(cx - tw / 2, cx + tw / 2, ty + font.height() + 1, col, clip);
    }
}

// Westwood TEXTBOX_L_UL (left-aligned + underlined title, score_1.uil)
void draw_uil_left_ul(Framebuffer& fb, const UiTransform& tf, const DuneFont& font,
                      float ux, float uy, const std::string& text, uint16_t col) {
    const ClipRect clip{0, 0, fb.width(), fb.height()};
    const int tx = tf.sx(ux);
    const int ty = tf.sy(uy);
    font.draw_text(fb, tx, ty, text, col, clip, false);
    const int tw = font.measure_text(text);
    if (tw > 0) {
        fb.draw_hline(tx, tx + tw, ty + font.height() + 1, col, clip);
    }
}

// Authentic Westwood UIL BUTTON: blits upGfx/downGfx at native sprite size + exact colours.uib font colors
void draw_uil_button(Framebuffer& fb, const UiTransform& tf, const DuneFont& font,
                     const GameData& gd, const UiImage& img_up, const UiImage& img_dn,
                     float ux, float uy, float fallback_w, float fallback_h,
                     const std::string& label, float umx, float umy,
                     bool mouse_down, bool rubber_style = false,
                     bool active = false, bool disabled = false,
                     const UiImage* img_disabled = nullptr) {
    const float bw = (!img_up.empty()) ? static_cast<float>(img_up.width) : fallback_w;
    const float bh = (!img_up.empty()) ? static_cast<float>(img_up.height) : fallback_h;
    const bool hover = !disabled && in_ui_rect(umx, umy, ux, uy, bw, bh);
    const bool pressed = !disabled && (active || (hover && mouse_down));
    const UiImage& img = (pressed && !img_dn.empty()) ? img_dn : img_up;
    const ClipRect clip{0, 0, fb.width(), fb.height()};

    // Original lobbies swap a dedicated disabled sprite in (rb4_dis, 0x412ff0/0x413220/0x492110) and back to
    // rbut4_up/dn once the button becomes usable (0x412c50/0x492400).
    const bool use_dis_sprite = disabled && img_disabled && !img_disabled->empty();
    if (use_dis_sprite) {
        blit_ui_native(fb, tf, *img_disabled, ux, uy, true);
    } else if (!img.empty()) {
        blit_ui_native(fb, tf, img, ux, uy, true);
        if (disabled) {
            const int x0 = tf.sx(ux), y0 = tf.sy(uy), x1 = tf.sx(ux + bw), y1 = tf.sy(uy + bh);
            uint16_t* dst = fb.pixels16();
            for (int y = std::max(0, y0); y < std::min(fb.height(), y1); ++y) {
                for (int x = std::max(0, x0); x < std::min(fb.width(), x1); ++x) {
                    dst[y * fb.width() + x] = static_cast<uint16_t>((dst[y * fb.width() + x] & 0x7BDEu) >> 1);
                }
            }
        }
    } else {
        const int x0 = tf.sx(ux), y0 = tf.sy(uy);
        const int x1 = tf.sx(ux + bw) - 1, y1 = tf.sy(uy + bh) - 1;
        fb.fill_rect(x0, y0, x1, y1, pressed ? kUiDarkRed : kUiRed, clip);
        fb.draw_rect_outline(x0, y0, x1, y1, kUiLightRed, clip);
    }

    if (!label.empty()) {
        const int cx = tf.sx(ux + bw * 0.5f);
        const int cy = tf.sy(uy + bh * 0.5f) - font.height() / 2 + (pressed ? 1 : 0);
        const uint16_t c_up = ui_col(gd, "ButtonUpColour", kUiBtnUp);
        const uint16_t c_dn = ui_col(gd, "ButtonDownColour", kUiBtnDn);
        const uint16_t c_hi = ui_col(gd, "JHighLightText", kUiHighLightText);
        const uint16_t c_ru = ui_col(gd, "JRubberText", kUiGrey);
        const uint16_t c_rd = ui_col(gd, "JRubberTextDn", kUiRubberDn);
        uint16_t col = rubber_style ? (pressed ? c_rd : (hover ? kUiWhite : c_ru))
                                    : (pressed ? c_dn : (hover ? c_hi : c_up));
        if (disabled) col = use_dis_sprite ? c_rd : rgb555(10, 8, 7);   // disabled rubber text = JRubberTextDn
        font.draw_text_centered(fb, cx, cy, label, col, clip, false);
    }
}

// Authentic Westwood VALUEBAR (0x48cbf0.c): draws track + 18px (width/5) sliding thumb knob
bool sample_ui_img_px(const UiImage& img, int sx, int sy, uint16_t& out) {
    if (img.empty() || sx < 0 || sy < 0 || sx >= img.width || sy >= img.height) return false;
    const size_t off = static_cast<size_t>(sy) * static_cast<size_t>(img.width) + static_cast<size_t>(sx);
    if (img.is_indexed8) {
        const uint8_t idx = img.indices[off];
        if (idx == 0) return false;
        out = img.pal[idx];
        return true;
    }
    const uint16_t p = img.pixels[off];
    if (p == 0x7C1Fu) return false;
    out = p;
    return true;
}

// Crisp 1:1 native blit of 23x23 MP house emblem (trimming 1px magenta edge); unselected renders as embossed greyscale
void blit_mp_house_1to1(Framebuffer& fb, const UiTransform& tf, const UiImage& img,
                        float ux, float uy, bool selected, bool readonly) {
    if (img.empty()) return;
    const int sw = std::min(23, img.width);
    const int sh = std::min(23, img.height);
    const int dx0 = tf.sx(ux);
    const int dy0 = tf.sy(uy);
    const int dw = std::max(1, tf.sw(static_cast<float>(sw)));
    const int dh = std::max(1, tf.sh(static_cast<float>(sh)));
    uint16_t* dst = fb.pixels16();
    for (int y = 0; y < dh; ++y) {
        const int py = dy0 + y;
        if (py < 0 || py >= fb.height()) continue;
        const int sy = (y * sh) / dh;
        uint16_t* drow = dst + static_cast<size_t>(py) * fb.width();
        for (int x = 0; x < dw; ++x) {
            const int px = dx0 + x;
            if (px < 0 || px >= fb.width()) continue;
            const int sx = (x * sw) / dw;
            uint16_t p = 0;
            if (!sample_ui_img_px(img, sx, sy, p)) continue;
            int r = (p >> 10) & 31;
            int g = (p >> 5) & 31;
            int b = p & 31;
            if (!selected) {
                const int lum = (r * 3 + g * 5 + b * 2) / 10;
                const int gr = (lum * 5) / 9;
                r = (r + gr * 3) / 4;
                g = (g + gr * 3) / 4;
                b = (b + gr * 3) / 4;
            }
            if (readonly) {
                r = (r * 2) / 3;
                g = (g * 2) / 3;
                b = (b * 2) / 3;
            }
            drow[px] = rgb555(r, g, b);
        }
    }
}

// Area box-filtered blit for crisp small/HD house emblems (trims 1px magenta edge of 24x24 MP_* icons)
void blit_ui_emblem_smooth(Framebuffer& fb, const UiImage& img, int dx0, int dy0, int dw, int dh) {
    if (img.empty() || dw <= 0 || dh <= 0) return;
    const int sw = std::min(23, img.width);
    const int sh = std::min(23, img.height);
    uint16_t* dst = fb.pixels16();
    for (int y = 0; y < dh; ++y) {
        const int py = dy0 + y;
        if (py < 0 || py >= fb.height()) continue;
        const int sy0 = (y * sh) / dh;
        const int sy1 = std::max(sy0 + 1, std::min(sh, ((y + 1) * sh + dh - 1) / dh));
        uint16_t* drow = dst + static_cast<size_t>(py) * fb.width();
        for (int x = 0; x < dw; ++x) {
            const int px = dx0 + x;
            if (px < 0 || px >= fb.width()) continue;
            const int sx0 = (x * sw) / dw;
            const int sx1 = std::max(sx0 + 1, std::min(sw, ((x + 1) * sw + dw - 1) / dw));
            int sr = 0, sg = 0, sb = 0, cnt = 0;
            for (int sy = sy0; sy < sy1; ++sy) {
                for (int sx = sx0; sx < sx1; ++sx) {
                    uint16_t p = 0;
                    if (!sample_ui_img_px(img, sx, sy, p)) continue;
                    sr += (p >> 10) & 31;
                    sg += (p >> 5) & 31;
                    sb += p & 31;
                    ++cnt;
                }
            }
            if (cnt > 0) {
                drow[px] = rgb555((sr + cnt / 2) / cnt, (sg + cnt / 2) / cnt, (sb + cnt / 2) / cnt);
            }
        }
    }
}

void dim_ui_rect(Framebuffer& fb, const UiTransform& tf, float ux, float uy, float uw, float uh) {
    const int x0 = std::clamp(tf.sx(ux), 0, fb.width());
    const int y0 = std::clamp(tf.sy(uy), 0, fb.height());
    const int x1 = std::clamp(tf.sx(ux + uw), 0, fb.width());
    const int y1 = std::clamp(tf.sy(uy + uh), 0, fb.height());
    uint16_t* px = fb.pixels16();
    for (int y = y0; y < y1; ++y) {
        uint16_t* row = px + static_cast<size_t>(y) * fb.width();
        for (int x = x0; x < x1; ++x) {
            const uint16_t p = row[x];
            row[x] = static_cast<uint16_t>((p & 0x7BDEu) >> 1);
        }
    }
}

void draw_uil_valuebar(Framebuffer& fb, const UiTransform& tf, const DuneFont* val_font,
                       const UiImage& track, const UiImage& bar,
                       float ux, float uy, float uw, float uh,
                       float frac, const std::string& val_str = {}, bool readonly = false) {
    frac = std::clamp(frac, 0.0f, 1.0f);
    const ClipRect clip{0, 0, fb.width(), fb.height()};
    const float tw = (!track.empty()) ? static_cast<float>(track.width) : uw;
    const float th = (!track.empty()) ? static_cast<float>(track.height) : uh;

    if (!track.empty()) {
        blit_ui_native(fb, tf, track, ux, uy, true);
    } else {
        fb.fill_rect(tf.sx(ux), tf.sy(uy), tf.sx(ux + tw), tf.sy(uy + th), kUiDarkRed, clip);
    }

    const int knob_w = std::max(16, static_cast<int>(tw) / 5);  // 0x48c030:153 (18px on 92px, 32px on 160px)
    const float knob_x = ux + (tw - static_cast<float>(knob_w)) * frac;
    if (!bar.empty() && bar.width >= knob_w) {
        // Blit left+body [0..knob_w-3] + right bevel [bar.width-3..bar.width] so the 18px knob keeps full 3D bevels
        const int left_w = knob_w - 3;
        blit_ui_subimg(fb, tf, bar, 0, 0, left_w, bar.height,
                       knob_x, uy, static_cast<float>(left_w), th, true);
        blit_ui_subimg(fb, tf, bar, bar.width - 3, 0, 3, bar.height,
                       knob_x + static_cast<float>(left_w), uy, 3.0f, th, true);
    } else {
        fb.fill_rect(tf.sx(knob_x), tf.sy(uy + 1), tf.sx(knob_x + knob_w), tf.sy(uy + th - 1), kUiRed, clip);
        fb.draw_rect_outline(tf.sx(knob_x), tf.sy(uy + 1), tf.sx(knob_x + knob_w) - 1, tf.sy(uy + th - 1) - 1, kUiLightRed, clip);
    }
    if (readonly) {
        dim_ui_rect(fb, tf, ux, uy, tw, th);
    }

    if (val_font && !val_str.empty()) {
        val_font->draw_text(fb, tf.sx(ux + tw + 6.0f), tf.sy(uy + th * 0.5f) - val_font->height() / 2,
                            val_str, readonly ? kUiGrey : kUiHighLightText, clip, false);
    }
}

// Authentic Westwood LISTBOX scrollbar (UPARROW + proportional WSLIDER thumb 0x4880f0:111-117 + DNARROW)
void draw_uil_scrollbar(Framebuffer& fb, const UiTransform& tf,
                        const UiImage& up_img, const UiImage& dn_img, const UiImage& slider_img,
                        float sb_x, float sb_y, float sb_h, int scroll_pos, int max_scroll,
                        int vis_rows = 8) {
    const ClipRect clip{0, 0, fb.width(), fb.height()};
    if (!up_img.empty()) blit_ui_native(fb, tf, up_img, sb_x, sb_y, true);
    if (!dn_img.empty()) blit_ui_native(fb, tf, dn_img, sb_x, sb_y + sb_h - 16.0f, true);

    const float track_y0 = sb_y + 16.0f;
    const float track_h = std::max(16.0f, sb_h - 32.0f);
    fb.draw_rect_outline(tf.sx(sb_x), tf.sy(track_y0), tf.sx(sb_x + 16.0f) - 1, tf.sy(track_y0 + track_h) - 1,
                         kUiBoxOutline, clip);
    const int total_rows = std::max(1, vis_rows + std::max(0, max_scroll));
    const float thumb_h = (max_scroll <= 0)
                              ? track_h
                              : std::clamp((track_h * static_cast<float>(vis_rows)) / static_cast<float>(total_rows), 8.0f, track_h);
    const float tfrac = (max_scroll > 0) ? std::clamp(static_cast<float>(scroll_pos) / max_scroll, 0.0f, 1.0f) : 0.0f;
    const float ty = track_y0 + (track_h - thumb_h) * tfrac;
    if (!slider_img.empty()) {
        const int src_h = std::clamp(static_cast<int>(std::lround(thumb_h)), 5, slider_img.height);
        blit_ui_subimg(fb, tf, slider_img, 0, 0, slider_img.width, src_h,
                       sb_x, ty, 16.0f, thumb_h, true);
    } else {
        fb.fill_rect(tf.sx(sb_x + 1), tf.sy(ty), tf.sx(sb_x + 15), tf.sy(ty + thumb_h), kUiBtnUp, clip);
    }
}

bool natural_less(const std::string& a, const std::string& b) {
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (std::isdigit(static_cast<unsigned char>(a[i])) && std::isdigit(static_cast<unsigned char>(b[j]))) {
            unsigned long na = 0, nb = 0;
            while (i < a.size() && std::isdigit(static_cast<unsigned char>(a[i]))) na = na * 10 + (a[i++] - '0');
            while (j < b.size() && std::isdigit(static_cast<unsigned char>(b[j]))) nb = nb * 10 + (b[j++] - '0');
            if (na != nb) return na < nb;
        } else {
            const char ca = static_cast<char>(std::toupper(static_cast<unsigned char>(a[i++])));
            const char cb = static_cast<char>(std::toupper(static_cast<unsigned char>(b[j++])));
            if (ca != cb) return ca < cb;
        }
    }
    return a.size() < b.size();
}

std::vector<std::string> wrap_text_lines(const DuneFont& font, const std::string& raw, int max_px, int max_lines) {
    std::string cleaned;
    cleaned.reserve(raw.size());
    for (unsigned char c : raw) {
        if (c == '\r') continue;
        if (c == '\n' || c == 0xAC) { cleaned.push_back(' '); continue; }
        if (c >= 32 && c < 127) cleaned.push_back(static_cast<char>(c));
    }
    std::vector<std::string> lines;
    std::string cur;
    size_t pos = 0;
    while (pos < cleaned.size() && static_cast<int>(lines.size()) < max_lines) {
        while (pos < cleaned.size() && cleaned[pos] == ' ') ++pos;
        if (pos >= cleaned.size()) break;
        size_t end = pos;
        while (end < cleaned.size() && cleaned[end] != ' ') ++end;
        std::string word = cleaned.substr(pos, end - pos);
        pos = end;
        std::string cand = cur.empty() ? word : (cur + " " + word);
        if (!cur.empty() && font.measure_text(cand) > max_px) {
            lines.push_back(cur);
            cur = word;
        } else {
            cur = std::move(cand);
        }
    }
    if (!cur.empty() && static_cast<int>(lines.size()) < max_lines) {
        lines.push_back(cur);
    }
    return lines;
}

std::string find_ui_file(const std::string& dir, const std::string& want_lower) {
    std::string wl = want_lower;
    std::transform(wl.begin(), wl.end(), wl.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
        if (!e.is_regular_file()) continue;
        std::string name = e.path().filename().string();
        std::string lower = name;
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (lower == wl) return e.path().string();
    }
    return {};
}

std::string tr_or(const GameData& gd, const char* key, const char* fallback) {
    std::string s = gd.get_text(key);
    return s.empty() ? std::string(fallback) : s;
}

std::string trim_uil_line(std::string s) {
    const auto cpos = s.find("//");
    if (cpos != std::string::npos) s.erase(cpos);
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

bool parse_two_ints(const std::string& s, int& out_a, int& out_b) {
    std::string clean = s;
    for (char& c : clean) if (c == ',') c = ' ';
    std::istringstream iss(clean);
    return static_cast<bool>(iss >> out_a >> out_b);
}

bool read_uil_lines(const std::string& path, std::vector<std::string>& out_lines) {
    out_lines.clear();
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return false;
    const size_t sz = static_cast<size_t>(f.tellg());
    if (sz < 4) return false;
    f.seekg(0);
    std::vector<uint8_t> buf(sz);
    if (!f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(sz))) return false;

    uint32_t n = 0;
    std::memcpy(&n, buf.data(), 4);
    size_t off = 4;
    out_lines.reserve(std::min<size_t>(n, 1024));
    for (uint32_t i = 0; i < n && off + 2 <= sz; ++i) {
        uint16_t len = 0;
        std::memcpy(&len, buf.data() + off, 2);
        off += 2;
        if (off + len > sz) break;
        size_t slen = len;
        while (slen > 0 && buf[off + slen - 1] == 0) --slen;
        std::string raw(reinterpret_cast<const char*>(buf.data() + off), slen);
        off += len;
        out_lines.push_back(trim_uil_line(std::move(raw)));
    }
    return !out_lines.empty();
}

bool parse_mentat_uil_file(const std::string& path, MentatPage& out) {
    std::vector<std::string> lines;
    if (!read_uil_lines(path, lines)) return false;
    out = MentatPage{};
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string& l = lines[i];
        if (l.rfind("BACKGROUND ", 0) == 0) {
            std::string bg = trim_uil_line(l.substr(11));
            if (!bg.empty() && bg != "NONE") out.bg_name = std::move(bg);
        } else if (l.rfind("TEXTBOX_C", 0) == 0 && i + 7 < lines.size()) {
            int x = 269, y = 38, w = 130, h = 18;
            parse_two_ints(lines[i + 1], x, y);
            parse_two_ints(lines[i + 2], w, h);
            out.title_x = x;
            out.title_y = y;
            out.title_w = w;
            out.title_key = lines[i + 7];
        } else if (l.rfind("TEXTBOX_L", 0) == 0 && i + 7 < lines.size()) {
            int x = 88, y = 65, w = 465, h = 16;
            parse_two_ints(lines[i + 1], x, y);
            parse_two_ints(lines[i + 2], w, h);
            out.body_x = x;
            out.body_y = y;
            out.body_w = w;
            out.body_key = lines[i + 7];
        } else if (l.rfind("GROUPBOX", 0) == 0 && i + 5 < lines.size()) {
            int x = 101, y = 106;
            parse_two_ints(lines[i + 1], x, y);
            if (!lines[i + 5].empty() && lines[i + 5] != "NONE") {
                out.gfx_x = x;
                out.gfx_y = y;
                out.gfx_name = lines[i + 5];
            }
        } else if (l.rfind("JumpToMenu ", 0) == 0) {
            std::string tgt = trim_uil_line(l.substr(11));
            std::string up = tgt;
            std::transform(up.begin(), up.end(), up.begin(),
                           [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
            if (!up.empty() && up.find("CONFIRM") == std::string::npos) {
                out.next_menu_id = std::move(up);
            }
        }
    }
    return !out.title_key.empty() || !out.body_key.empty();
}

void load_menus_uib(const std::string& path, std::unordered_map<std::string, MenuUibEntry>& out) {
    out.clear();
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return;
    const size_t sz = static_cast<size_t>(f.tellg());
    if (sz < 4) return;
    f.seekg(0);
    std::vector<uint8_t> b(sz);
    if (!f.read(reinterpret_cast<char*>(b.data()), static_cast<std::streamsize>(sz))) return;
    uint32_t cnt = 0;
    std::memcpy(&cnt, b.data(), 4);
    size_t off = 4;
    for (uint32_t i = 0; i < cnt && off + 2 <= sz; ++i) {
        uint16_t l1 = 0;
        std::memcpy(&l1, b.data() + off, 2);
        off += 2;
        if (off + l1 > sz) break;
        size_t s1_len = l1;
        while (s1_len > 0 && b[off + s1_len - 1] == 0) --s1_len;
        std::string menu_id(reinterpret_cast<const char*>(b.data() + off), s1_len);
        off += l1;

        if (off + 2 > sz) break;
        uint16_t l2 = 0;
        std::memcpy(&l2, b.data() + off, 2);
        off += 2;
        if (off + l2 > sz) break;
        size_t s2_len = l2;
        while (s2_len > 0 && b[off + s2_len - 1] == 0) --s2_len;
        std::string uid_fn(reinterpret_cast<const char*>(b.data() + off), s2_len);
        off += l2;

        if (off + 8 > sz) break;
        int32_t f_in = 0, f_out = 0;
        std::memcpy(&f_in, b.data() + off, 4);
        std::memcpy(&f_out, b.data() + off + 4, 4);
        off += 8;

        std::transform(menu_id.begin(), menu_id.end(), menu_id.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        if (uid_fn.size() >= 4) {
            std::string ext = uid_fn.substr(uid_fn.size() - 4);
            std::transform(ext.begin(), ext.end(), ext.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (ext == ".uid") uid_fn.replace(uid_fn.size() - 4, 4, ".uil");
        } else if (!uid_fn.empty()) {
            uid_fn += ".uil";
        }
        out[menu_id] = MenuUibEntry{std::move(uid_fn), f_in, f_out};
    }
}

uint16_t blend_rgb555_32(uint16_t c0, uint16_t c1, int alpha_32) {
    if (alpha_32 <= 0) return c0;
    if (alpha_32 >= 32) return c1;
    const int inv = 32 - alpha_32;
    const int r = (((c0 >> 10) & 31) * inv + ((c1 >> 10) & 31) * alpha_32 + 16) >> 5;
    const int g = (((c0 >> 5)  & 31) * inv + ((c1 >> 5)  & 31) * alpha_32 + 16) >> 5;
    const int b = (( c0        & 31) * inv + ( c1        & 31) * alpha_32 + 16) >> 5;
    return rgb555(r, g, b);
}

void blit_ui_region_alpha(Framebuffer& fb, const UiTransform& tf,
                          const UiImage* base_img, const UiImage& new_img,
                          float ux, float uy, int alpha_32) {
    if (new_img.empty() || alpha_32 <= 0) {
        if (base_img && !base_img->empty()) blit_ui_native(fb, tf, *base_img, ux, uy, true);
        return;
    }
    if (alpha_32 >= 32) {
        blit_ui_native(fb, tf, new_img, ux, uy, true);
        return;
    }
    const int dx0 = tf.sx(ux);
    const int dy0 = tf.sy(uy);
    const int dw = tf.sw(static_cast<float>(new_img.width));
    const int dh = tf.sh(static_cast<float>(new_img.height));
    const int fb_w = fb.width();
    const int fb_h = fb.height();
    uint16_t* dst = fb.pixels16();
    const int x0 = std::max(0, dx0);
    const int y0 = std::max(0, dy0);
    const int x1 = std::min(fb_w, dx0 + dw);
    const int y1 = std::min(fb_h, dy0 + dh);
    if (x0 >= x1 || y0 >= y1 || !new_img.is_indexed8) return;

    const bool has_base = base_img && !base_img->empty() && base_img->is_indexed8 &&
                          base_img->width == new_img.width && base_img->height == new_img.height;
    for (int y = y0; y < y1; ++y) {
        const int sy = std::clamp(((y - dy0) * new_img.height) / dh, 0, new_img.height - 1);
        const uint8_t* nrow = new_img.indices.data() + static_cast<size_t>(sy) * new_img.width;
        const uint8_t* brow = has_base ? (base_img->indices.data() + static_cast<size_t>(sy) * base_img->width) : nullptr;
        uint16_t* drow = dst + static_cast<size_t>(y) * fb_w;
        for (int x = x0; x < x1; ++x) {
            const int sx = std::clamp(((x - dx0) * new_img.width) / dw, 0, new_img.width - 1);
            const uint8_t nidx = nrow[sx];
            if (nidx == 0) continue;
            uint16_t src_c = drow[x];
            if (brow && brow[sx] != 0) {
                src_c = (brow[sx] == 1 && base_img->has_shadow_idx1)
                            ? static_cast<uint16_t>((drow[x] & 0x7BDEu) >> 1)
                            : base_img->pal[brow[sx]];
            }
            const uint16_t dst_c = (nidx == 1 && new_img.has_shadow_idx1)
                                       ? static_cast<uint16_t>((drow[x] & 0x7BDEu) >> 1)
                                       : new_img.pal[nidx];
            drow[x] = blend_rgb555_32(src_c, dst_c, alpha_32);
        }
    }
}

void apply_fade_brightness(Framebuffer& fb, int alpha_32) {
    if (alpha_32 >= 32) return;
    uint16_t* p = fb.pixels16();
    const size_t n = static_cast<size_t>(fb.width()) * static_cast<size_t>(fb.height());
    if (alpha_32 <= 0) {
        std::memset(p, 0, n * sizeof(uint16_t));
        return;
    }
    for (size_t i = 0; i < n; ++i) {
        const uint16_t c = p[i];
        const int r = (((c >> 10) & 31) * alpha_32) >> 5;
        const int g = (((c >> 5)  & 31) * alpha_32) >> 5;
        const int b = (( c        & 31) * alpha_32) >> 5;
        p[i] = rgb555(r, g, b);
    }
}

void load_credits_from_text_uib(const std::string& path, std::vector<std::string>& out) {
    out.clear();
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return;
    const size_t sz = static_cast<size_t>(f.tellg());
    if (sz < 4) return;
    f.seekg(0);
    std::vector<uint8_t> b(sz);
    if (!f.read(reinterpret_cast<char*>(b.data()), static_cast<std::streamsize>(sz))) return;
    uint32_t n = 0;
    std::memcpy(&n, b.data(), 4);
    size_t off = 4;
    bool in_cred = false;
    for (uint32_t i = 0; i < n && off + 2 <= sz; ++i) {
        uint16_t kl = 0;
        std::memcpy(&kl, b.data() + off, 2);
        off += 2;
        if (off + kl > sz) break;
        std::string key(reinterpret_cast<const char*>(b.data() + off), kl ? kl - 1 : 0);
        off += kl;
        if (off + 2 > sz) break;
        uint16_t vl = 0;
        std::memcpy(&vl, b.data() + off, 2);
        off += 2;
        if (off + vl > sz) break;
        std::string val(reinterpret_cast<const char*>(b.data() + off), vl ? vl - 1 : 0);
        off += vl;

        if (key == "CreditsStart") { in_cred = true; continue; }
        if (key == "CreditsEnd") break;
        if (in_cred) out.push_back(std::move(val));
    }
}

}  // namespace

// Port of FUN_0043fc00 (0x43fc00.c:13-47): maps campaign score -> Rank1..Rank12 (0..11)
uint8_t UiManager::compute_rank_index(uint32_t score) {
    if (score > 0x545u) return 11;  // > 1349: Emperor
    if (score > 0x513u) return 10;  // > 1299: Ruler of Arrakis
    if (score > 0x4AFu) return 9;   // > 1199: Chief Warlord
    if (score > 1099u)  return 8;   // >= 1100: Warlord
    if (score > 0x3B5u) return 7;   // > 949: Base Commander
    if (score > 799u)   return 6;   // >= 800: Outpost Commander
    if (score > 0x289u) return 5;   // > 649: Squad Leader
    if (score > 499u)   return 4;   // >= 500: Dune Trooper
    if (score > 0x15Du) return 3;   // > 349: Sand Warrior
    if (score >= 300u)  return 2;   // >= 300: Desert Mongoose
    return (score > 0xF9u) ? 1 : 0; // > 249: Sand Snake, else Sand Flea
}

bool UiManager::load_tga16(const std::string& path, UiImage& out) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return false;
    const size_t sz = static_cast<size_t>(f.tellg());
    if (sz < 18) return false;
    f.seekg(0);
    std::vector<uint8_t> buf(sz);
    if (!f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(sz))) return false;

    const uint8_t idlen = buf[0];
    const uint8_t itype = buf[2];
    uint16_t w = 0, h = 0;
    std::memcpy(&w, buf.data() + 12, 2);
    std::memcpy(&h, buf.data() + 14, 2);
    const uint8_t bpp = buf[16];
    const uint8_t desc = buf[17];
    if (itype != 2 || bpp != 16 || w == 0 || h == 0) return false;

    const size_t data_off = 18 + idlen;
    if (data_off + static_cast<size_t>(w) * h * 2 > sz) return false;

    out = UiImage{};
    out.width = w;
    out.height = h;
    out.is_indexed8 = false;
    out.pixels.resize(static_cast<size_t>(w) * h);
    const bool top_down = (desc & 0x20) != 0;
    for (int y = 0; y < h; ++y) {
        const int src_y = top_down ? y : (h - 1 - y);
        std::memcpy(out.pixels.data() + static_cast<size_t>(y) * w,
                    buf.data() + data_off + static_cast<size_t>(src_y) * w * 2,
                    static_cast<size_t>(w) * 2);
    }
    return true;
}

bool UiManager::load_bmp8(const std::string& path, UiImage& out) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return false;
    const size_t sz = static_cast<size_t>(f.tellg());
    if (sz < 54) return false;
    f.seekg(0);
    std::vector<uint8_t> buf(sz);
    if (!f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(sz))) return false;
    if (buf[0] != 'B' || buf[1] != 'M') return false;

    uint32_t pix_off = 0, bi_size = 0;
    int32_t w = 0, h = 0;
    uint16_t bpp = 0;
    std::memcpy(&pix_off, buf.data() + 10, 4);
    std::memcpy(&bi_size, buf.data() + 14, 4);
    std::memcpy(&w, buf.data() + 18, 4);
    std::memcpy(&h, buf.data() + 22, 4);
    std::memcpy(&bpp, buf.data() + 28, 2);
    if (bpp != 8 || w <= 0 || h == 0 || bi_size < 40) return false;

    const bool top_down = (h < 0);
    if (h < 0) h = -h;
    const size_t pal_off = 14 + static_cast<size_t>(bi_size);
    if (pix_off < pal_off || pix_off > sz) return false;
    const int n_cols = std::min<int>(256, static_cast<int>((pix_off - pal_off) / 4));

    out = UiImage{};
    out.width = w;
    out.height = h;
    out.is_indexed8 = true;
    uint8_t p1_b = 255, p1_g = 255, p1_r = 255;
    for (int i = 0; i < n_cols; ++i) {
        const uint8_t b0 = buf[pal_off + i * 4 + 0];
        const uint8_t g0 = buf[pal_off + i * 4 + 1];
        const uint8_t r0 = buf[pal_off + i * 4 + 2];
        if (i == 1) { p1_b = b0; p1_g = g0; p1_r = r0; }
        out.pal[i] = static_cast<uint16_t>(((r0 >> 3) << 10) | ((g0 >> 3) << 5) | (b0 >> 3));
    }

    const size_t stride = (static_cast<size_t>(w) + 3) & ~size_t(3);
    if (pix_off + stride * static_cast<size_t>(h) > sz) return false;
    out.indices.resize(static_cast<size_t>(w) * h);
    size_t count0 = 0, count1 = 0;
    for (int y = 0; y < h; ++y) {
        const int src_y = top_down ? y : (h - 1 - y);
        const uint8_t* row = buf.data() + pix_off + static_cast<size_t>(src_y) * stride;
        uint8_t* drow = out.indices.data() + static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x) {
            const uint8_t idx = row[x];
            drow[x] = idx;
            if (idx == 0) ++count0;
            else if (idx == 1) ++count1;
        }
    }
    out.has_shadow_idx1 = (count0 > 0 && count1 > 0 && p1_b <= 8 && p1_g <= 8 && p1_r <= 8);
    return true;
}

bool UiManager::load_image_any(const std::string& data_dir, const std::string& base_name,
                               UiImage& out, bool prefer_bmp) {
    const std::string gfx_dir = data_dir + "/UI_GFX";
    std::string lower = base_name;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (prefer_bmp) {
        if (std::string p = find_ui_file(gfx_dir, lower + ".bmp"); !p.empty() && load_bmp8(p, out)) return true;
        if (std::string p = find_ui_file(gfx_dir, lower + ".tga"); !p.empty() && load_tga16(p, out)) return true;
        return false;
    }
    if (std::string p = find_ui_file(gfx_dir, lower + ".tga"); !p.empty() && load_tga16(p, out)) return true;
    if (std::string p = find_ui_file(gfx_dir, lower + ".bmp"); !p.empty() && load_bmp8(p, out)) return true;
    return false;
}

bool UiManager::load_region_bmp(const std::string& data_dir, char house_char, int reg_id, UiImage& out) {
    const std::string reg_dir = data_dir + "/UI_GFX/Regions";
    std::string lower;
    lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(house_char))));
    lower += std::to_string(reg_id);
    if (std::string p = find_ui_file(reg_dir, lower + ".bmp"); !p.empty() && load_bmp8(p, out)) {
        return true;
    }
    return false;
}

const UiImage& UiManager::get_mentat_gfx(const std::string& base_name) const {
    static const UiImage kEmpty{};
    if (base_name.empty()) return kEmpty;
    std::string lower = base_name;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    auto it = mentat_gfx_cache_.find(lower);
    if (it != mentat_gfx_cache_.end()) return it->second;
    UiImage img;
    load_image_any(data_dir_, lower, img, true);
    auto [ins, _] = mentat_gfx_cache_.emplace(std::move(lower), std::move(img));
    return ins->second;
}

bool UiManager::load_mentat_briefing_pages(uint8_t house, int mission_num) {
    mentat_pages.clear();
    mentat_page_idx = 0;
    const char h_up = (house == 1) ? 'H' : (house == 2) ? 'O' : 'A';
    const char h_lo = static_cast<char>(std::tolower(static_cast<unsigned char>(h_up)));
    const int m = std::clamp(mission_num, 1, 9);
    const std::string ui_dir = data_dir_ + "/UI_DATA";

    if (menus_uib_.empty()) {
        if (std::string mp = find_ui_file(ui_dir, "menus.uib"); !mp.empty()) {
            load_menus_uib(mp, menus_uib_);
        }
    }

    // Menus.uib JumpToMenu graph traversal starting at L{A,H,O}{1..9}MIS.uil:
    // Fixes all 19/27 campaign missions with cross-mission lore pages (e.g. A2->la1mis2, A5/A8->la6mis*, O6->lh6mis6)
    char main_name[32];
    std::snprintf(main_name, sizeof(main_name), "l%c%dmis.uil", h_lo, m);
    std::string cur_uil = main_name;
    std::unordered_set<std::string> visited;
    while (!cur_uil.empty()) {
        std::string low = cur_uil;
        std::transform(low.begin(), low.end(), low.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (!visited.insert(low).second) break;
        const std::string p = find_ui_file(ui_dir, low);
        if (p.empty()) break;
        MentatPage pg;
        if (!parse_mentat_uil_file(p, pg)) break;
        std::string nxt_id = pg.next_menu_id;
        mentat_pages.push_back(std::move(pg));
        cur_uil.clear();
        if (!nxt_id.empty()) {
            auto mit = menus_uib_.find(nxt_id);
            if (mit != menus_uib_.end()) {
                cur_uil = mit->second.uil_file;
            }
        }
    }

    for (size_t i = 0; i < mentat_pages.size(); ++i) {
        mentat_pages[i].has_back = (i > 0);
        mentat_pages[i].has_more = (i + 1 < mentat_pages.size());
    }
    return !mentat_pages.empty();
}

bool UiManager::load_assets(const std::string& data_dir, const GameData* gd) {
    data_dir_ = data_dir;
    if (std::string mp = find_ui_file(data_dir + "/UI_DATA", "menus.uib"); !mp.empty()) {
        load_menus_uib(mp, menus_uib_);
    }
    if (!load_image_any(data_dir, "title", bg_title_)) {
        load_image_any(data_dir, "title-8", bg_title_);
    } else if (!bg_title_.is_indexed8 && bg_title_.width == 640 && bg_title_.height == 400 &&
               bg_title_.pixels.size() == 640u * 400u) {
        // The Gruntmods Title.tga carries "Provided by www.gruntmods.com" at x 14..156, y 353..363, which the
        // 1998 title does not have (user decision: back to the original look). The smoke behind it is a smooth
        // gradient, so fill those rows by blending rows 352 and 364 vertically (RGB555). Display only.
        auto& px = bg_title_.pixels;
        constexpr int x0 = 12, x1 = 160, ya = 352, yb = 364;
        // reference rows smoothed horizontally (9-px box) so single bright / dark pixels do not become streaks
        auto smooth_row = [&](int y, int x, int sh) {
            int sum = 0, cnt = 0;
            for (int k = -4; k <= 4; ++k) {
                const int xx = std::clamp(x + k, 0, 639);
                sum += (px[static_cast<size_t>(y) * 640u + static_cast<size_t>(xx)] >> sh) & 31;
                ++cnt;
            }
            return (sum + cnt / 2) / cnt;
        };
        std::vector<uint16_t> patch(static_cast<size_t>((x1 - x0 + 1) * (yb - ya - 1)));
        for (int x = x0; x <= x1; ++x) {
            const int ra = smooth_row(ya, x, 10), ga = smooth_row(ya, x, 5), ba = smooth_row(ya, x, 0);
            const int rb = smooth_row(yb, x, 10), gb = smooth_row(yb, x, 5), bb = smooth_row(yb, x, 0);
            for (int y = ya + 1; y < yb; ++y) {
                const int t = y - ya, n = yb - ya;
                auto mix = [&](int ca, int cb) { return static_cast<uint16_t>(((ca * (n - t) + cb * t + n / 2) / n) & 31); };
                patch[static_cast<size_t>((y - ya - 1) * (x1 - x0 + 1) + (x - x0))] =
                    static_cast<uint16_t>((px[static_cast<size_t>(ya) * 640u + static_cast<size_t>(x)] & 0x8000u) |
                                          (mix(ra, rb) << 10) | (mix(ga, gb) << 5) | mix(ba, bb));
            }
        }
        for (int y = ya + 1; y < yb; ++y) {
            for (int x = x0; x <= x1; ++x) {
                px[static_cast<size_t>(y) * 640u + static_cast<size_t>(x)] = patch[static_cast<size_t>((y - ya - 1) * (x1 - x0 + 1) + (x - x0))];
            }
        }
    }
    load_image_any(data_dir, "credits", bg_credits_);
    for (int i = 0; i < 4; ++i) {
        load_image_any(data_dir, "inf" + std::to_string(i + 1), credits_inf_[i], true);
    }
    load_image_any(data_dir, "logoanim", logo_anim_);
    load_image_any(data_dir, "l_eye", l_eye_anim_);
    load_image_any(data_dir, "r_eye", r_eye_anim_);

    load_image_any(data_dir, "house_se", bg_house_);
    load_image_any(data_dir, "aacct", bg_house_accept_[0]);
    load_image_any(data_dir, "hacct", bg_house_accept_[1]);
    load_image_any(data_dir, "oacct", bg_house_accept_[2]);
    load_image_any(data_dir, "pictbook", bg_pictbook_);
    load_image_any(data_dir, "pictbook2", bg_pictbook2_);
    load_image_any(data_dir, "back", bg_back_, false);
    load_image_any(data_dir, "youwin", youwin_box_, true);
    load_image_any(data_dir, "rback_up", rback_up_);
    load_image_any(data_dir, "rback_dn", rback_dn_);
    load_image_any(data_dir, "rmore_up", rmore_up_);
    load_image_any(data_dir, "rmore_dn", rmore_dn_);
    load_image_any(data_dir, "rbut3_up", rbut3_up_, true);
    load_image_any(data_dir, "rbut3_dn", rbut3_dn_, true);

    if (!load_image_any(data_dir, "dunemap", bg_map_)) {
        load_image_any(data_dir, "dunemap2", bg_map_);
    }
    load_image_any(data_dir, "multiui", bg_skirmish_);
    load_image_any(data_dir, "scoreui", bg_score_);
    load_image_any(data_dir, "scoremp", bg_score_mp_);
    load_image_any(data_dir, "hs_table", hs_table_, true);
    load_image_any(data_dir, "moonspin", moon_spin_, true);
    load_image_any(data_dir, "scbox", scbox_, true);

    // All 18 authentic Score Screen bars (0x43d876.c): U1/B1/S1 (player) & U2/B2/S2 (enemy) for B/R/G
    const char* hc_suf[3] = {"b", "r", "g"};
    for (int i = 0; i < 3; ++i) {
        load_image_any(data_dir, std::string("u1_") + hc_suf[i], score_u1_[i]);
        load_image_any(data_dir, std::string("b1_") + hc_suf[i], score_b1_[i]);
        load_image_any(data_dir, std::string("s1_") + hc_suf[i], score_s1_[i]);
        load_image_any(data_dir, std::string("u2_") + hc_suf[i], score_u2_[i]);
        load_image_any(data_dir, std::string("b2_") + hc_suf[i], score_b2_[i]);
        load_image_any(data_dir, std::string("s2_") + hc_suf[i], score_s2_[i]);
    }
    load_image_any(data_dir, "at_score", score_crest_[0]);
    load_image_any(data_dir, "hk_score", score_crest_[1]);
    load_image_any(data_dir, "od_score", score_crest_[2]);
    load_image_any(data_dir, "mp_at", mp_icon_[0], true);
    load_image_any(data_dir, "mp_hk", mp_icon_[1], true);
    load_image_any(data_dir, "mp_or", mp_icon_[2], true);
    load_image_any(data_dir, "atpoint", globe_point_[0], true);
    load_image_any(data_dir, "hkpoint", globe_point_[1], true);
    load_image_any(data_dir, "orpoint", globe_point_[2], true);

    for (int r = 1; r <= 27; ++r) {
        load_region_bmp(data_dir, 'A', r, globe_regions_[0][r - 1]);
        load_region_bmp(data_dir, 'H', r, globe_regions_[1][r - 1]);
        load_region_bmp(data_dir, 'O', r, globe_regions_[2][r - 1]);
    }

    // Load UI_DATA/campaign.uib (7,800 bytes = 3 houses x 10 records x 260 bytes)
    {
        std::string cp = find_ui_file(data_dir + "/UI_DATA", "campaign.uib");
        std::ifstream cf(cp, std::ios::binary | std::ios::ate);
        if (cf) {
            const size_t sz = static_cast<size_t>(cf.tellg());
            cf.seekg(0);
            campaign_uib.resize(sz);
            cf.read(reinterpret_cast<char*>(campaign_uib.data()), static_cast<std::streamsize>(sz));
        }
    }
    if (std::string tp = find_ui_file(data_dir + "/UI_DATA", "text.uib"); !tp.empty()) {
        load_credits_from_text_uib(tp, credit_lines);
    }

    // FUN_0043eee0 (0x43eee0.c:27-72): when hs.dat is absent, all 6 slots initialize empty
    for (int i = 0; i < 6; ++i) {
        high_scores[i] = {false, "", 0, 3, 0, 0};
    }

    load_image_any(data_dir, "box1", box1_);
    load_image_any(data_dir, "box2", box2_);
    load_image_any(data_dir, "box2a", box2a_);
    load_image_any(data_dir, "box3", box3_, true);
    load_image_any(data_dir, "box4", box4_);
    load_image_any(data_dir, "box11", box11_, true);
    load_image_any(data_dir, "barbtton", bar_btton_, true);
    load_image_any(data_dir, "delbox", del_box_, true);
    load_image_any(data_dir, "ingbrief", ing_brief_);
    load_image_any(data_dir, "sound", box_sound_, true);
    load_image_any(data_dir, "settings", box_set_, true);
    load_image_any(data_dir, "setting2", box_set2_, true);
    load_image_any(data_dir, "loadgame", box_load_);
    load_image_any(data_dir, "mapbtton", map_bar_, true);
    load_image_any(data_dir, "load", map_load_, true);
    load_image_any(data_dir, "save", map_save_, true);
    load_image_any(data_dir, "cancel", map_cancel_, true);
    load_image_any(data_dir, "woodcov", woodcov_, true);
    load_image_any(data_dir, "woodcovl", woodcovl_, true);
    load_image_any(data_dir, "woodcovr", woodcovr_, true);
    load_image_any(data_dir, "wollob", bg_wollob_);
    load_image_any(data_dir, "wolloby", bg_wolloby_);
    load_image_any(data_dir, "wollogo", wol_logo_, true);
    load_image_any(data_dir, "rb4_dis", rb4_dis_, true);
    load_image_any(data_dir, "cup_up", cup_up_, true);
    load_image_any(data_dir, "cup_dis", cup_dn_, true);
    load_image_any(data_dir, "atlogo", house_logo_[0], true);
    load_image_any(data_dir, "hklogo", house_logo_[1], true);
    load_image_any(data_dir, "orlogo", house_logo_[2], true);
    load_image_any(data_dir, "wwlogo", wwlogo_);

    load_image_any(data_dir, "atbutt", at_butt_);
    load_image_any(data_dir, "orbutt", or_butt_);
    load_image_any(data_dir, "hkbutt", hk_butt_);
    load_image_any(data_dir, "cabutt", ca_butt_);

    load_image_any(data_dir, "a_small", small_up_[0], true);
    load_image_any(data_dir, "a_smalld", small_dn_[0], true);
    load_image_any(data_dir, "h_small", small_up_[1], true);
    load_image_any(data_dir, "h_smalld", small_dn_[1], true);
    load_image_any(data_dir, "o_small", small_up_[2], true);
    load_image_any(data_dir, "o_smalld", small_dn_[2], true);

    load_image_any(data_dir, "bicon", bicon_up_, true);
    load_image_any(data_dir, "bicondn", bicon_dn_, true);
    for (int i = 0; i < 4; ++i) {
        load_image_any(data_dir, "wicon_" + std::to_string(i), wicon_[i], true);
    }
    // Synthesize matching 20x18 retro Dune-style bronze/IX-core chip icons for Skirmish LLM AI toggle
    {
        auto rgb555 = [](int r, int g, int b) -> uint16_t {
            return static_cast<uint16_t>((((r >> 3) & 0x1F) << 10) | (((g >> 3) & 0x1F) << 5) | ((b >> 3) & 0x1F));
        };
        auto build_ai_icon = [&](bool on) -> UiImage {
            constexpr int W = 20, H = 18;
            UiImage im;
            im.width = W;
            im.height = H;
            im.is_indexed8 = false;
            im.pixels.assign(W * H, 0);
            auto put = [&](int x, int y, int r, int g, int b) {
                if (x >= 0 && x < W && y >= 0 && y < H) im.pixels[static_cast<size_t>(y * W + x)] = rgb555(r, g, b);
            };
            const float dim = on ? 1.0f : 0.72f;
            for (int y = 0; y < H; ++y) {
                for (int x = 0; x < W; ++x) {
                    if (x == 0 || y == 0 || x == W - 1 || y == H - 1) {
                        put(x, y, 127, 79, 47);  // Authentic BICON/WICON fixed outer border (both on & off)
                    } else if (x == 1 || y == 1) {
                        put(x, y, static_cast<int>(214 * dim), static_cast<int>(184 * dim), static_cast<int>(128 * dim));
                    } else if (x == W - 2 || y == H - 2) {
                        put(x, y, static_cast<int>(148 * dim), static_cast<int>(112 * dim), static_cast<int>(68 * dim));
                    } else {
                        const float t = static_cast<float>(y - 2) / static_cast<float>(H - 5);
                        const int r = on ? static_cast<int>(244 - 28 * t) : static_cast<int>(172 - 22 * t);
                        const int g = on ? static_cast<int>(226 - 38 * t) : static_cast<int>(156 - 26 * t);
                        const int b = on ? static_cast<int>(184 - 44 * t) : static_cast<int>(124 - 28 * t);
                        put(x, y, r, g, b);
                    }
                }
            }
            const int dk[3]  = {on ? 46 : 36,  on ? 34 : 28,  on ? 24 : 22};
            const int sh[3]  = {on ? 128 : 96, on ? 96 : 76,  on ? 62 : 54};
            const int m1[3]  = {on ? 112 : 78, on ? 92 : 66,  on ? 68 : 52};
            const int m2[3]  = {on ? 168 : 112,on ? 138 : 96, on ? 96 : 74};
            const int m3[3]  = {on ? 214 : 138,on ? 186 : 120,on ? 132 : 92};
            const int pn[3]  = {on ? 146 : 98, on ? 114 : 82, on ? 70 : 58};
            const int c1[3]  = {on ? 32 : 54,  on ? 132 : 62, on ? 148 : 66};
            const int c2[3]  = {on ? 88 : 76,  on ? 208 : 86, on ? 224 : 90};
            const int c3[3]  = {on ? 185 : 102,on ? 248 : 112,on ? 255 : 116};
            for (int y = 5; y < 14; ++y) put(15, y, sh[0], sh[1], sh[2]);
            for (int x = 6; x < 16; ++x) put(x, 14, sh[0], sh[1], sh[2]);
            for (int py : {5, 8, 11}) {
                put(3, py, dk[0], dk[1], dk[2]);  put(4, py, pn[0], pn[1], pn[2]);
                put(15, py, pn[0], pn[1], pn[2]); put(16, py, dk[0], dk[1], dk[2]);
            }
            for (int px : {6, 9, 12}) {
                put(px, 2, dk[0], dk[1], dk[2]);  put(px, 3, pn[0], pn[1], pn[2]);
                put(px, 14, pn[0], pn[1], pn[2]); put(px, 15, dk[0], dk[1], dk[2]);
            }
            for (int y = 4; y < 14; ++y) {
                for (int x = 5; x < 15; ++x) {
                    if (y == 4 || x == 5) put(x, y, m3[0], m3[1], m3[2]);
                    else if (y == 13 || x == 14) put(x, y, dk[0], dk[1], dk[2]);
                    else if (y == 5 || x == 6) put(x, y, m2[0], m2[1], m2[2]);
                    else if (y == 12 || x == 13) put(x, y, m1[0], m1[1], m1[2]);
                    else put(x, y, 52, 44, 36);
                }
            }
            for (int y = 6; y < 12; ++y)
                for (int x = 7; x < 13; ++x) put(x, y, c1[0], c1[1], c1[2]);
            for (int y = 7; y < 11; ++y)
                for (int x = 8; x < 12; ++x) put(x, y, c2[0], c2[1], c2[2]);
            put(8, 7, c3[0], c3[1], c3[2]);
            put(9, 7, c3[0], c3[1], c3[2]);
            put(8, 8, c3[0], c3[1], c3[2]);
            return im;
        };
        ai_icon_on_ = build_ai_icon(true);
        ai_icon_off_ = build_ai_icon(false);

        // Original 20x18 toggle artwork. Classic stays blue, Modern uses the shared red eye.
        static constexpr uint16_t kClassicEye[20 * 18] = {
            0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u,
            0x3D25u, 0x0000u, 0x0400u, 0x0000u, 0x0000u, 0x0000u, 0x0400u, 0x1C61u, 0x34C2u, 0x34C2u, 0x30A2u, 0x2061u, 0x0C00u, 0x0800u, 0x0400u, 0x0000u, 0x0000u, 0x0000u, 0x0000u, 0x3D25u,
            0x3D25u, 0x1C61u, 0x0800u, 0x0400u, 0x0400u, 0x0000u, 0x0000u, 0x0400u, 0x2482u, 0x4504u, 0x40E3u, 0x34C2u, 0x2881u, 0x1840u, 0x0C00u, 0x0400u, 0x0000u, 0x0000u, 0x0000u, 0x3D25u,
            0x3D25u, 0x5DA7u, 0x4125u, 0x1041u, 0x0400u, 0x0000u, 0x0000u, 0x0000u, 0x0800u, 0x2CA2u, 0x4504u, 0x40E3u, 0x38E3u, 0x38E3u, 0x2CA2u, 0x1440u, 0x0800u, 0x0000u, 0x0000u, 0x3D25u,
            0x3D25u, 0x768Du, 0x768Du, 0x5587u, 0x28A2u, 0x0C20u, 0x0000u, 0x0000u, 0x0000u, 0x0800u, 0x28A2u, 0x4503u, 0x4925u, 0x4924u, 0x4504u, 0x3CE3u, 0x2061u, 0x0400u, 0x0000u, 0x3D25u,
            0x3D25u, 0x7AAEu, 0x7F32u, 0x7F32u, 0x7AAEu, 0x55A9u, 0x24A3u, 0x1041u, 0x0000u, 0x0000u, 0x0400u, 0x1C61u, 0x4504u, 0x5545u, 0x5966u, 0x5566u, 0x4104u, 0x1841u, 0x0000u, 0x3D25u,
            0x3D25u, 0x722Bu, 0x59E9u, 0x5188u, 0x69C8u, 0x7209u, 0x6587u, 0x4D46u, 0x2CC4u, 0x0000u, 0x0400u, 0x0000u, 0x1C61u, 0x4924u, 0x5966u, 0x61A8u, 0x5566u, 0x3D04u, 0x1841u, 0x3D25u,
            0x3D25u, 0x5144u, 0x38A1u, 0x40A1u, 0x5904u, 0x5D44u, 0x6165u, 0x6586u, 0x4D46u, 0x1461u, 0x0820u, 0x0400u, 0x0400u, 0x28A2u, 0x4924u, 0x5545u, 0x61A7u, 0x5566u, 0x4104u, 0x3D25u,
            0x3D25u, 0x4903u, 0x2CA2u, 0x2482u, 0x2CA1u, 0x34A1u, 0x2CC6u, 0x24C8u, 0x0CAFu, 0x1067u, 0x0821u, 0x0C20u, 0x0C20u, 0x1840u, 0x34C3u, 0x34C3u, 0x5546u, 0x61A7u, 0x5988u, 0x3D25u,
            0x3D25u, 0x2CA3u, 0x0C21u, 0x0000u, 0x004Bu, 0x1910u, 0x3E37u, 0x361Cu, 0x00DFu, 0x00FDu, 0x002Au, 0x004Au, 0x0CD2u, 0x0C67u, 0x2483u, 0x1C60u, 0x2CA2u, 0x5566u, 0x5DA8u, 0x3D25u,
            0x3D25u, 0x38C3u, 0x1861u, 0x0000u, 0x0070u, 0x365Fu, 0x675Du, 0x677Fu, 0x39D7u, 0x3D92u, 0x2979u, 0x3DF9u, 0x00FFu, 0x1D9Fu, 0x56D9u, 0x358Fu, 0x1C83u, 0x38E4u, 0x4525u, 0x3D25u,
            0x3D25u, 0x40C2u, 0x30A2u, 0x0820u, 0x0001u, 0x1D7Au, 0x633Eu, 0x777Au, 0x779Au, 0x5675u, 0x392Cu, 0x3532u, 0x25BCu, 0x739Du, 0x7FFCu, 0x77BEu, 0x66D6u, 0x4D47u, 0x38C2u, 0x3D25u,
            0x3D25u, 0x38A2u, 0x3CE3u, 0x2482u, 0x0000u, 0x0C65u, 0x52BBu, 0x7FBBu, 0x7FBAu, 0x7BBCu, 0x673Au, 0x635Cu, 0x7FFCu, 0x7FFCu, 0x7FFDu, 0x7FFEu, 0x7F57u, 0x6DCAu, 0x5D44u, 0x3D25u,
            0x3D25u, 0x30A1u, 0x40E2u, 0x34C2u, 0x1041u, 0x0400u, 0x0C45u, 0x5275u, 0x7B9Au, 0x7FFCu, 0x7FFDu, 0x7FFEu, 0x7FFEu, 0x7FFEu, 0x6F38u, 0x59EDu, 0x40C2u, 0x3CA1u, 0x3CC2u, 0x3D25u,
            0x3D25u, 0x1420u, 0x3081u, 0x3CC2u, 0x30A2u, 0x1862u, 0x1040u, 0x0800u, 0x18A5u, 0x398Bu, 0x4E0Fu, 0x4DEFu, 0x5A0Du, 0x4548u, 0x40A1u, 0x3880u, 0x2CA2u, 0x3CC3u, 0x3CC2u, 0x3D25u,
            0x3D25u, 0x0400u, 0x1420u, 0x2461u, 0x2881u, 0x2CA2u, 0x34C3u, 0x2CA2u, 0x1440u, 0x1420u, 0x2460u, 0x2C81u, 0x30A1u, 0x30C3u, 0x4D67u, 0x5588u, 0x4D46u, 0x3D05u, 0x2083u, 0x3D25u,
            0x3D25u, 0x0000u, 0x0400u, 0x0400u, 0x0800u, 0x1420u, 0x3081u, 0x38C2u, 0x28A3u, 0x28A3u, 0x34C4u, 0x3906u, 0x4D89u, 0x51CBu, 0x59EBu, 0x55AAu, 0x34E5u, 0x1041u, 0x0000u, 0x3D25u,
            0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u, 0x3D25u,
        };
        auto load_rgb555_20x18 = [](const uint16_t (&src)[20 * 18]) -> UiImage {
            UiImage im;
            im.width = 20;
            im.height = 18;
            im.is_indexed8 = false;
            im.pixels.assign(src, src + 20 * 18);
            return im;
        };
        modern_ai_icon_on_ = load_rgb555_20x18(kModernEyeOn);
        modern_ai_icon_off_ = load_rgb555_20x18(kClassicEye);

        // Synthesize 20x18 progressive 1/2/3 military chevron rank icons (Easy/Normal/Hard) matching WICON_1..3 sand plate
        auto build_ai_diff_icon = [&](int tier) -> UiImage {
            constexpr int W = 20, H = 18;
            UiImage im;
            im.width = W;
            im.height = H;
            im.is_indexed8 = false;
            im.pixels.assign(W * H, 0);
            auto put = [&](int x, int y, int r, int g, int b) {
                if (x >= 0 && x < W && y >= 0 && y < H) {
                    im.pixels[static_cast<size_t>(y * W + x)] =
                        rgb555(std::clamp(r, 0, 255), std::clamp(g, 0, 255), std::clamp(b, 0, 255));
                }
            };
            // Authentic WICON/BICON 1px outer border + warm speckled desert sand plate
            for (int y = 0; y < H; ++y) {
                for (int x = 0; x < W; ++x) {
                    if (x == 0 || y == 0 || x == W - 1 || y == H - 1) {
                        put(x, y, 127, 79, 47);
                    } else {
                        const int n = ((x * 53 + y * 29 + (x ^ y) * 11) % 21) - 10;
                        const int grad = (y - 1) * 2;
                        put(x, y, 234 - grad + n, 206 - grad + n, 152 - grad + (n / 2));
                    }
                }
            }
            // Tier palettes: 0=Easy (bronze-green), 1=Normal (bright gold), 2=Hard (fierce crimson-gold)
            const int dk[3] = {42, 26, 18};
            const int sh[3] = {152, 118, 74};
            const int c_lo[3][3] = {
                {58, 124, 68},   // Easy
                {186, 126, 32},  // Normal
                {194, 34, 22},   // Hard
            };
            const int c_hi[3][3] = {
                {116, 196, 118}, // Easy
                {252, 212, 86},  // Normal
                {255, 116, 48},  // Hard
            };
            const int t = std::clamp(tier, 0, 2);
            auto draw_chevron = [&](int apex_y) {
                // Thick crisp upward V chevron spanning x=4..15 (symmetrical around 9|10), 2px stroke + 1px dark outline
                static constexpr int kStroke[][2] = {
                    {9, 0}, {10, 0},
                    {8, 1}, {9, 1}, {10, 1}, {11, 1},
                    {7, 2}, {8, 2}, {11, 2}, {12, 2},
                    {6, 3}, {7, 3}, {12, 3}, {13, 3},
                    {5, 4}, {6, 4}, {13, 4}, {14, 4},
                };
                // Drop shadow (+1, +2)
                for (const auto& p : kStroke) put(p[0] + 1, apex_y + p[1] + 2, sh[0], sh[1], sh[2]);
                // Dark outline (under + sides)
                for (const auto& p : kStroke) {
                    put(p[0], apex_y + p[1] - 1, dk[0], dk[1], dk[2]);
                    put(p[0], apex_y + p[1] + 1, dk[0], dk[1], dk[2]);
                    put(p[0] - 1, apex_y + p[1], dk[0], dk[1], dk[2]);
                    put(p[0] + 1, apex_y + p[1], dk[0], dk[1], dk[2]);
                }
                // Lit bevel body
                for (const auto& p : kStroke) {
                    const bool top_edge = (p[1] <= 1) || (p[0] == 7 && p[1] == 2) || (p[0] == 6 && p[1] == 3) || (p[0] == 5 && p[1] == 4);
                    const int* col = top_edge ? c_hi[t] : c_lo[t];
                    put(p[0], apex_y + p[1], col[0], col[1], col[2]);
                }
            };
            if (t == 0) {
                draw_chevron(7);
            } else if (t == 1) {
                draw_chevron(5);
                draw_chevron(9);
            } else {
                draw_chevron(3);
                draw_chevron(7);
                draw_chevron(11);
            }
            return im;
        };
        for (int i = 0; i < 3; ++i) ai_diff_icon_[i] = build_ai_diff_icon(i);
    }
    load_image_any(data_dir, "diff2_up", diff2_up_, false);
    load_image_any(data_dir, "diff2_dn", diff2_dn_, false);
    load_image_any(data_dir, "up", sk_diff_up_);
    load_image_any(data_dir, "dn", sk_diff_dn_);
    load_image_any(data_dir, "tick", tick_img_, true);
    load_image_any(data_dir, "cross", cross_img_, true);

    load_image_any(data_dir, "hzhole", hzhole_, true);
    load_image_any(data_dir, "hzbttn", hzbttn_, true);
    load_image_any(data_dir, "scrbar", scrbar_, true);
    load_image_any(data_dir, "scrbar1", scrbar1_, true);
    load_image_any(data_dir, "scrsli", scrsli_, true);
    load_image_any(data_dir, "wslider", wslider_, true);
    load_image_any(data_dir, "uparrow", uparrow_, false);
    load_image_any(data_dir, "uparrowp", uparrowp_, false);
    load_image_any(data_dir, "dnarrow", dnarrow_, false);
    load_image_any(data_dir, "dnarrowp", dnarrowp_, false);

    for (int i = 0; i < 7; ++i) {
        load_image_any(data_dir, "but" + std::to_string(i + 1) + "_up", but_up_[i], false);
        load_image_any(data_dir, "but" + std::to_string(i + 1) + "_dn", but_dn_[i], false);
    }
    load_image_any(data_dir, "wbut4_up", wbut4_up_, false);
    load_image_any(data_dir, "wbut4_dn", wbut4_dn_, false);
    load_image_any(data_dir, "but6_up", but6_up_, false);
    load_image_any(data_dir, "but6_dn", but6_dn_, false);
    load_image_any(data_dir, "but8_up", but8_up_, false);
    load_image_any(data_dir, "but8_dn", but8_dn_, false);
    load_image_any(data_dir, "butn8_up", butn8_up_, false);
    load_image_any(data_dir, "butn8_dn", butn8_dn_, false);
    load_image_any(data_dir, "butn1_up", butn1_up_, false);
    load_image_any(data_dir, "butn1_dn", butn1_dn_, false);
    // Explicitly prefer RBUT4_UP.BMP / RBUT4_DN.BMP (72x22 rounded transparent corners) over .TGA
    load_image_any(data_dir, "rbut4_up", rbut4_up_, true);
    load_image_any(data_dir, "rbut4_dn", rbut4_dn_, true);

    if (!load_high_scores_dat(default_hs_dat_path())) {
        load_high_scores_dat(data_dir + "/../GameSave/hs.dat");
    }
    refresh_save_entries(gd);
    refresh_skirmish_maps();
    for (size_t i = 0; i < skirmish_maps.size(); ++i) {
        if (skirmish_maps[i] == "2PLAY1") { selected_skirmish_idx = static_cast<int>(i); break; }
    }

    // Enumerate all Music/*.AUD tracks for sound.uil Music Jukebox
    music_tracks.clear();
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(data_dir + "/Music", ec)) {
        if (!entry.is_regular_file()) continue;
        std::string ext = entry.path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        if (ext == ".AUD") {
            music_tracks.push_back(entry.path().stem().string());
        }
    }
    std::sort(music_tracks.begin(), music_tracks.end());
    for (size_t i = 0; i < music_tracks.size(); ++i) {
        if (music_tracks[i] == "ARAKATAK") { selected_track_idx = static_cast<int>(i); break; }
    }

    load_mentat_briefing_pages(0, 1);
    return true;
}

SkirmishConfig UiManager::get_skirmish_config() const {
    SkirmishConfig cfg;
    cfg.map_code = skirmish_maps.empty() ? "2PLAY1" : skirmish_maps[selected_skirmish_idx % skirmish_maps.size()];
    cfg.player_house = selected_house % 3;
    cfg.player_colour = static_cast<uint8_t>(std::clamp(skirmish_colour, 0, 5));
    cfg.start_cash = std::clamp(skirmish_credits, 2500, 10000);
    cfg.unit_count = std::clamp(skirmish_unit_count, 0, 10);
    cfg.tech_level = std::clamp(skirmish_tech_level, 1, 7);
    const int map_max_ai = max_ai_for_map_code(cfg.map_code);
    cfg.num_ai = std::clamp(skirmish_ai_count, 1, std::min(kMaxMatchSides - 1, map_max_ai));
    cfg.llm_ai_count = std::clamp(skirmish_llm_ai_count, 0, cfg.num_ai);
    cfg.worms_level = (skirmish_worms == 0) ? 0 : (skirmish_worms >= 3 ? 2 : 1);
    cfg.difficulty = std::clamp(selected_difficulty, 0, 2);
    cfg.crates_enabled = skirmish_crates;
    cfg.use_modern_ai = skirmish_modern_ai;
    return cfg;
}

bool UiManager::has_v2_variant(uint8_t house, int mission_num) const {
    const int h_id = std::clamp<int>(house, 0, 2);
    const int m_num = std::clamp(mission_num, 1, 9);
    if (campaign_uib.size() >= 30 * 0x104) {
        const size_t off = static_cast<size_t>(m_num + h_id * 10) * 0x104;
        if (campaign_uib[off + 1] == 0) return false;
    }
    const char hch = (h_id == 1) ? 'H' : (h_id == 2) ? 'O' : 'A';
    char name[32];
    std::snprintf(name, sizeof(name), "%c%dV2.MAP", hch, m_num);
    return !find_ui_file(data_dir_ + "/Missions",
                         std::string{static_cast<char>(std::tolower(hch))} + std::to_string(m_num) + "v2.map").empty() ||
           std::filesystem::exists(data_dir_ + "/missions/" + name);
}

std::vector<std::string> UiManager::get_globe_voice_keys(uint8_t house, int mission_num) const {
    std::vector<std::string> keys;
    const int h_id = std::clamp<int>(house, 0, 2);
    const int m_num = std::clamp(mission_num, 1, 9);
    if (campaign_uib.size() >= 30 * 0x104) {
        const size_t off = static_cast<size_t>(m_num + h_id * 10) * 0x104;
        // Campaign.uib layout: 3 x char[60] Mentat audio keys at +0x40, +0x7C, +0xB8 (e.g. C_A1a/b/c; Ordos M8 at +0x7C)
        for (size_t slot_off : {size_t(0x40), size_t(0x7C), size_t(0xB8)}) {
            const char* p = reinterpret_cast<const char*>(campaign_uib.data() + off + slot_off);
            size_t len = 0;
            while (len < 60 && p[len] != '\0') ++len;
            if (len == 0) continue;
            std::string s(p, len);
            std::string up = s;
            std::transform(up.begin(), up.end(), up.begin(),
                           [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
            if (up != "NONE" && (keys.empty() || keys.back() != s)) {
                keys.push_back(std::move(s));
            }
        }
    }
    return keys;
}

std::string UiManager::get_globe_voice_key(uint8_t house, int mission_num) const {
    const auto keys = get_globe_voice_keys(house, mission_num);
    return keys.empty() ? std::string{} : keys.front();
}

std::string UiManager::get_campaign_music_track(uint8_t house, int mission_num) const {
    const int h_id = std::clamp<int>(house, 0, 2);
    const int m_num = std::clamp(mission_num, 1, 9);
    if (campaign_uib.size() >= 30 * 0x104) {
        const size_t off = static_cast<size_t>(m_num + h_id * 10) * 0x104 + 0xF4;
        const char* p = reinterpret_cast<const char*>(campaign_uib.data() + off);
        size_t len = 0;
        while (len < 12 && p[len] != '\0') ++len;
        std::string s(p, len);
        std::string up = s;
        std::transform(up.begin(), up.end(), up.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        if (!s.empty() && up != "NONE") return s;
    }
    return {};
}

bool UiManager::load_user_config(const std::string& path, int& io_res_w, int& io_res_h, bool& io_fullscreen) {
    std::ifstream f(path);
    if (!f) return false;
    std::string line;
    int rw = 0, rh = 0;
    int cfg_ver = 0;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = line.substr(0, eq);
        const std::string v = line.substr(eq + 1);
        if (k == "DefaultsVersion") cfg_ver = std::atoi(v.c_str());
        else if (k == "GameWidth") rw = std::atoi(v.c_str());
        else if (k == "GameHeight") rh = std::atoi(v.c_str());
        else if (k == "Fullscreen") io_fullscreen = (std::atoi(v.c_str()) != 0);
        else if (k == "GameSpeed") settings.game_speed = std::clamp(std::atoi(v.c_str()), 15, 100);
        else if (k == "ScrollSpeed") settings.scroll_speed = std::clamp(std::atoi(v.c_str()), 4, 40);
        else if (k == "MusicVolume") settings.music_vol = std::clamp(std::atoi(v.c_str()), 0, 100);
        else if (k == "SFXVolume") settings.sfx_vol = std::clamp(std::atoi(v.c_str()), 0, 100);
        else if (k == "ClassicLeftClick") settings.classic_left_click = (std::atoi(v.c_str()) != 0);
        else if (k == "PlayerName" && !v.empty()) player_name = v.substr(0, 14);
        else if (k == "AllowDirectConnect") settings.allow_direct = (std::atoi(v.c_str()) != 0);
        else if (k == "RelayServer" && !v.empty()) mp_relay_addr = v.substr(0, 63);
        else if (k == "AiBridgePort") settings.ai_bridge_port = std::clamp(std::atoi(v.c_str()), 1024, 65535);
        else if (k == "SkirmishModernAI") skirmish_modern_ai = (std::atoi(v.c_str()) != 0);
        else if (k.rfind("HighScore", 0) == 0 && k.size() == 10 && k[9] >= '0' && k[9] <= '5') {
            const int idx = k[9] - '0';
            unsigned rank_u = 0, house_u = 0, m_u = 1, sc_u = 0;
            char nbuf[64] = {};
            if (std::sscanf(v.c_str(), "%u,%u,%u,%u,%63[^\n]", &rank_u, &house_u, &m_u, &sc_u, nbuf) >= 4) {
                high_scores[idx].valid = true;
                high_scores[idx].rank_idx = static_cast<uint8_t>(std::min(rank_u, 11u));
                high_scores[idx].house = static_cast<uint8_t>(house_u % 3u);
                high_scores[idx].mission_num = static_cast<uint8_t>(std::clamp(m_u, 1u, 9u));
                high_scores[idx].score = sc_u;
                high_scores[idx].name = std::string(nbuf);
            }
        }
    }
    if (cfg_ver < 2) {
        settings.game_speed = 100;
        settings.scroll_speed = 40;
    }
    settings.game_speed_hz = game_speed_to_hz(settings.game_speed);
    if (rw >= 640 && rh >= 400 && rw <= kMaxGameResW && rh <= kMaxGameResH) {
        io_res_w = rw;
        io_res_h = rh;
    }
    load_high_scores_dat(default_hs_dat_path());
    return true;
}

bool UiManager::save_user_config(const std::string& path, int res_w, int res_h, bool fullscreen) const {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    std::ofstream f(path, std::ios::trunc);
    if (!f) return false;
    f << "DefaultsVersion=2\n";
    f << "GameWidth=" << std::max(640, res_w) << "\n";
    f << "GameHeight=" << std::max(400, res_h) << "\n";
    f << "Fullscreen=" << (fullscreen ? 1 : 0) << "\n";
    f << "GameSpeed=" << settings.game_speed << "\n";
    f << "ScrollSpeed=" << settings.scroll_speed << "\n";
    f << "MusicVolume=" << settings.music_vol << "\n";
    f << "SFXVolume=" << settings.sfx_vol << "\n";
    f << "ClassicLeftClick=" << (settings.classic_left_click ? 1 : 0) << "\n";
    f << "PlayerName=" << player_name << "\n";
    f << "AllowDirectConnect=" << (settings.allow_direct ? 1 : 0) << "\n";
    f << "RelayServer=" << mp_relay_addr << "\n";
    f << "AiBridgePort=" << settings.ai_bridge_port << "\n";
    f << "SkirmishModernAI=" << (skirmish_modern_ai ? 1 : 0) << "\n";
    for (int i = 0; i < 6; ++i) {
        if (!high_scores[i].valid) continue;
        f << "HighScore" << i << "="
          << static_cast<unsigned>(high_scores[i].rank_idx) << ","
          << static_cast<unsigned>(high_scores[i].house) << ","
          << static_cast<unsigned>(high_scores[i].mission_num) << ","
          << high_scores[i].score << ","
          << high_scores[i].name << "\n";
    }
    save_high_scores_dat(default_hs_dat_path());
    return static_cast<bool>(f);
}

std::string UiManager::default_hs_dat_path() {
    return get_save_dir() + "/hs.dat";
}

bool UiManager::load_high_scores_dat(const std::string& path) {
    // 0x43eee0.c binary GameSave/hs.dat: 5 * 0xDC = 1100 (0x44C) bytes
    // +0x00: uint8_t valid | +0x04: int32_t rank | +0x08: char name[200] | +0xD0: int32_t house | +0xD4: uint8_t mis | +0xD8: uint32_t score
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return false;
    const size_t sz = static_cast<size_t>(f.tellg());
    if (sz < 5 * 0xDCu) return false;
    f.seekg(0);
    std::array<uint8_t, 5 * 0xDCu> raw{};
    if (!f.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(raw.size()))) return false;
    for (int i = 0; i < 5; ++i) {
        const uint8_t* rec = raw.data() + static_cast<size_t>(i) * 0xDCu;
        HighScoreEntry e{};
        e.valid = (rec[0] != 0);
        int32_t rk = 0, hs = 3;
        uint32_t sc = 0;
        std::memcpy(&rk, rec + 0x04, 4);
        std::memcpy(&hs, rec + 0xD0, 4);
        std::memcpy(&sc, rec + 0xD8, 4);
        size_t nlen = 0;
        while (nlen < 199 && rec[0x08 + nlen] != 0) ++nlen;
        e.name.assign(reinterpret_cast<const char*>(rec + 0x08), nlen);
        if (e.valid) {
            e.rank_idx = static_cast<uint8_t>(std::clamp(rk, 0, 11));
            e.house = static_cast<uint8_t>((hs >= 0 && hs < 3) ? hs : 0);
            e.mission_num = static_cast<uint8_t>(std::clamp<int>(rec[0xD4], 1, 9));
            e.score = sc;
        } else {
            e.rank_idx = 0;
            e.house = 3;
            e.mission_num = 0;
            e.score = 0;
        }
        high_scores[i] = std::move(e);
    }
    high_scores[5] = {false, "", 0, 3, 0, 0};
    return true;
}

bool UiManager::save_high_scores_dat(const std::string& path) const {
    if (!allow_hs_persist && path == default_hs_dat_path()) return true;
    // 0x43efd0.c binary GameSave/hs.dat: 5 * 0xDC = 1100 (0x44C) bytes
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    std::array<uint8_t, 5 * 0xDCu> raw{};
    for (int i = 0; i < 5; ++i) {
        uint8_t* rec = raw.data() + static_cast<size_t>(i) * 0xDCu;
        const auto& e = high_scores[i];
        rec[0] = e.valid ? 1u : 0u;
        const int32_t rk = e.valid ? std::clamp<int>(e.rank_idx, 0, 11) : 0;
        const int32_t hs = e.valid ? (e.house % 3) : 3;
        const uint32_t sc = e.valid ? e.score : 0u;
        std::memcpy(rec + 0x04, &rk, 4);
        const size_t nlen = std::min<size_t>(e.name.size(), 199);
        if (nlen > 0) std::memcpy(rec + 0x08, e.name.data(), nlen);
        std::memcpy(rec + 0xD0, &hs, 4);
        rec[0xD4] = e.valid ? std::clamp<uint8_t>(e.mission_num, 1u, 9u) : 0u;
        std::memcpy(rec + 0xD8, &sc, 4);
    }
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(reinterpret_cast<const char*>(raw.data()), static_cast<std::streamsize>(raw.size()));
    return static_cast<bool>(f);
}

void UiManager::refresh_save_entries(const GameData* gd) {
    const std::string empty_lbl = gd ? tr_or(*gd, "EmptySlot", "Empty Slot") : "Empty Slot";
    save_entries = list_saved_games(load_save_mode == LoadSaveMode::Save, empty_lbl);
    if (save_entries.empty()) {
        selected_save_row = 0;
        selected_slot = 1;
        save_list_scroll = 0;
        return;
    }
    selected_save_row = std::clamp(selected_save_row, 0, static_cast<int>(save_entries.size()) - 1);
    selected_slot = save_entries[selected_save_row].slot;
    const int max_s = std::max(0, static_cast<int>(save_entries.size()) - 8);
    save_list_scroll = std::clamp(save_list_scroll, 0, max_s);
}

bool UiManager::open_load_save_menu(LoadSaveMode mode, AppScreen ret_scr, bool overlay, const GameData* gd) {
    load_save_mode = mode;
    in_game_overlay = overlay;
    return_screen = ret_scr;
    selected_save_row = 0;
    save_list_scroll = 0;
    refresh_save_entries(gd);
    if (mode != LoadSaveMode::Save && save_entries.empty()) {
        // NoSaved.uil: show NoSavedGames modal when 0 saved games exist
        transition_to(AppScreen::NoSavedModal);
        return false;
    }
    if (mode == LoadSaveMode::Save) {
        save_edit_text.clear();
        if (!save_entries.empty() && save_entries[0].exists) {
            save_edit_text = save_entries[0].title;
        }
        edit_focus = UiEditFocus::SaveSlotName;
    } else {
        edit_focus = UiEditFocus::None;
    }
    transition_to(AppScreen::LoadSaveMenu);
    return true;
}

void UiManager::refresh_skirmish_maps() {
    if (data_dir_.empty()) return;
    const std::string prev_sel = (!skirmish_maps.empty() && selected_skirmish_idx >= 0 &&
                                  selected_skirmish_idx < static_cast<int>(skirmish_maps.size()))
                                     ? skirmish_maps[selected_skirmish_idx]
                                     : std::string{};
    skirmish_maps.clear();
    map_custom_names_.clear();
    map_spawn_counts_.clear();
    map_recommended_players_.clear();

    auto to_upper = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        return s;
    };
    auto trim_s = [](std::string s) {
        size_t a = 0;
        while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
        size_t b = s.size();
        while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
        return s.substr(a, b - a);
    };

    std::vector<std::string> scan_dirs = get_extra_map_search_dirs(data_dir_);
    scan_dirs.push_back(data_dir_ + "/maps");

    // 1. Parse MultiplayerMaps.ini [Maps] entries across built-in & custom map folders
    for (auto it = scan_dirs.rbegin(); it != scan_dirs.rend(); ++it) {
        const std::string mp_ini = find_ui_file(*it, "MultiplayerMaps.ini");
        if (mp_ini.empty()) continue;
        std::ifstream f(mp_ini);
        if (!f) continue;
        bool in_maps = false;
        std::string line;
        while (std::getline(f, line)) {
            const auto semi = line.find(';');
            if (semi != std::string::npos) line.erase(semi);
            line = trim_s(line);
            if (line.empty()) continue;
            if (line.front() == '[' && line.back() == ']') {
                in_maps = (to_upper(line.substr(1, line.size() - 2)) == "MAPS");
                continue;
            }
            if (!in_maps) continue;
            const auto eq = line.find('=');
            if (eq == std::string::npos) continue;
            const std::string k = to_upper(trim_s(line.substr(0, eq)));
            const std::string v = trim_s(line.substr(eq + 1));
            if (!k.empty() && !v.empty()) {
                map_custom_names_[k] = v;
            }
        }
    }

    // 2. Scan all .MAP files, count true raw_special == 23 multiplayer spawn flags, and parse optional <STEM>.ini [Basic] Name=
    std::unordered_map<std::string, bool> seen_up;
    const std::string builtin_maps_dir = data_dir_ + "/maps";
    for (const auto& dir : scan_dirs) {
        const bool is_builtin_dir = (dir == builtin_maps_dir);
        std::error_code ec;
        if (!std::filesystem::exists(dir, ec)) continue;
        for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
            if (!entry.is_regular_file()) continue;
            if (to_upper(entry.path().extension().string()) != ".MAP") continue;
            const std::string stem = entry.path().stem().string();
            const std::string up = to_upper(stem);
            if (up.empty() || seen_up.count(up)) continue;
            // 0x448d60: exclude built-in 0PLAY* templates in data/maps/, while allowing any user custom map
            if (is_builtin_dir && up.rfind("0PLAY", 0) == 0) continue;

            // Inspect .MAP header + cells to count real multiplayer spawn flags (raw_special == 23, 0x8d5fb0:942)
            std::ifstream mf(entry.path(), std::ios::binary | std::ios::ate);
            if (!mf) continue;
            const size_t fsz = static_cast<size_t>(mf.tellg());
            if (fsz < 8u) continue;
            mf.seekg(0);
            uint16_t hdr[2] = {};
            if (!mf.read(reinterpret_cast<char*>(hdr), 4)) continue;
            const size_t ncells = static_cast<size_t>(hdr[0]) * static_cast<size_t>(hdr[1]);
            if (hdr[0] < 16 || hdr[0] > kMaxMapSide || hdr[1] < 16 || hdr[1] > kMaxMapSide || 4u + ncells * 4u > fsz) continue;
            std::vector<uint16_t> cells(ncells * 2u);
            if (!mf.read(reinterpret_cast<char*>(cells.data()), static_cast<std::streamsize>(ncells * 4u))) continue;
            int spawn_flags = 0;
            for (size_t ci = 0; ci < ncells; ++ci) {
                if (cells[ci * 2u + 1u] == 23u) ++spawn_flags;
            }
            // Require >= 2 spawn flags for Skirmish / Multiplayer maps (excludes campaign-only or empty templates,
            // while automatically including 0PLAY0/0PLAY2/0PLAY3 and all community 2..8 player custom maps!)
            if (spawn_flags < 2) continue;

            seen_up[up] = true;
            int ini_max_players = 0;
            const std::string ini_p = find_ui_file(dir, stem + ".ini");
            if (!ini_p.empty()) {
                std::ifstream inf(ini_p);
                std::string cur_sec;
                std::string line;
                while (std::getline(inf, line)) {
                    const auto semi = line.find(';');
                    if (semi != std::string::npos) line.erase(semi);
                    line = trim_s(line);
                    if (line.empty()) continue;
                    if (line.front() == '[' && line.back() == ']') {
                        cur_sec = to_upper(line.substr(1, line.size() - 2));
                        continue;
                    }
                    if (cur_sec != "BASIC" && cur_sec != "MAP") continue;
                    const auto eq = line.find('=');
                    if (eq == std::string::npos) continue;
                    const std::string ikey = to_upper(trim_s(line.substr(0, eq)));
                    const std::string ival = trim_s(line.substr(eq + 1));
                    if (cur_sec == "BASIC" && ikey == "NAME" && !ival.empty()) {
                        map_custom_names_[up] = ival;
                    } else if ((ikey == "MAXPLAYERS" || ikey == "PLAYERS") && !ival.empty()) {
                        ini_max_players = std::clamp(std::atoi(ival.c_str()), 2, kMaxMatchSides);
                    }
                }
            }

            // Westwood .MAP files place 8 spawn flags even on 2-player maps (0x8d5fb0 "Map needs 8 flags"):
            // the recommended player count (2..8, shown in the map name) comes from INI MaxPlayers -> "(..N player)"
            // title -> filename digit -> spawn_flags; the most sides a map takes is its flag count (user decision
            // 2026-12-03: every map up to 8 sides)
            auto parse_players_from_title = [&](const std::string& title) -> int {
                const auto lp = title.rfind('(');
                const auto rp = title.rfind(')');
                if (lp == std::string::npos || rp == std::string::npos || rp <= lp) return 0;
                const std::string inside = to_upper(title.substr(lp + 1, rp - lp - 1));
                if (inside.find("PLAYER") == std::string::npos && inside.find("XL ") == std::string::npos &&
                    inside.find("LRG ") == std::string::npos && inside.find("MED ") == std::string::npos &&
                    inside.find("SM ") == std::string::npos) {
                    return 0;
                }
                int last_num = 0;
                for (size_t i = 0; i < inside.size();) {
                    if (std::isdigit(static_cast<unsigned char>(inside[i]))) {
                        int v = 0;
                        while (i < inside.size() && std::isdigit(static_cast<unsigned char>(inside[i]))) {
                            v = v * 10 + (inside[i++] - '0');
                        }
                        if (v >= 2 && v <= 8) last_num = v;
                    } else {
                        ++i;
                    }
                }
                return (last_num >= 2) ? std::clamp(last_num, 2, kMaxMatchSides) : 0;
            };

            int resolved_max = ini_max_players;
            if (resolved_max == 0) {
                if (auto it = map_custom_names_.find(up); it != map_custom_names_.end()) {
                    resolved_max = parse_players_from_title(it->second);
                }
            }
            if (resolved_max == 0 && up.size() >= 5 && up[0] >= '2' && up[0] <= '8' && up.substr(1, 4) == "PLAY") {
                resolved_max = std::clamp(static_cast<int>(up[0] - '0'), 2, kMaxMatchSides);
            }
            if (resolved_max == 0) {
                resolved_max = std::clamp(spawn_flags, 2, kMaxMatchSides);
            }
            map_recommended_players_[up] = std::clamp(std::min(resolved_max, spawn_flags), 2, kMaxMatchSides);
            map_spawn_counts_[up] = std::clamp(spawn_flags, 2, kMaxMatchSides);
            skirmish_maps.push_back(stem);
        }
    }

    std::sort(skirmish_maps.begin(), skirmish_maps.end(), natural_less);
    if (skirmish_maps.empty()) skirmish_maps.push_back("2PLAY1");
    if (!prev_sel.empty()) {
        const std::string pup = to_upper(prev_sel);
        for (size_t i = 0; i < skirmish_maps.size(); ++i) {
            if (to_upper(skirmish_maps[i]) == pup) {
                selected_skirmish_idx = static_cast<int>(i);
                return;
            }
        }
    }
    selected_skirmish_idx = std::clamp(selected_skirmish_idx, 0, static_cast<int>(skirmish_maps.size()) - 1);
}

std::string UiManager::get_map_display_name(const std::string& stem, const GameData& gd) const {
    if (stem.empty()) return {};
    std::string desc = gd.get_text("map_" + stem);
    if (!desc.empty()) return desc;
    std::string up = stem;
    std::transform(up.begin(), up.end(), up.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    if (auto it = map_custom_names_.find(up); it != map_custom_names_.end() && !it->second.empty()) {
        if (it->second.find('(') == std::string::npos) {
            return it->second + " (" + std::to_string(recommended_players_for_map(stem)) + " player)";
        }
        return it->second;
    }
    return stem + " (" + std::to_string(recommended_players_for_map(stem)) + " player)";
}

int UiManager::max_players_for_map(const std::string& stem) const {
    std::string up = stem;
    std::transform(up.begin(), up.end(), up.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    if (auto it = map_spawn_counts_.find(up); it != map_spawn_counts_.end()) {
        return std::clamp(it->second, 2, kMaxMatchSides);
    }
    return kMaxMatchSides;   // an MP map has 8 flags (0x8d5fb0)
}

int UiManager::recommended_players_for_map(const std::string& stem) const {
    std::string up = stem;
    std::transform(up.begin(), up.end(), up.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    if (auto it = map_recommended_players_.find(up); it != map_recommended_players_.end()) {
        return std::clamp(it->second, 2, kMaxMatchSides);
    }
    if (!stem.empty() && stem[0] >= '2' && stem[0] <= '8') {
        return std::clamp(static_cast<int>(stem[0] - '0'), 2, kMaxMatchSides);
    }
    return 4;
}

int UiManager::max_ai_for_map_code(const std::string& stem) const {
    return std::clamp(max_players_for_map(stem) - 1, 1, kMaxMatchSides - 1);
}

void UiManager::open_replay_skirmish_modal(bool overlay) {
    replay_is_skirmish = true;
    replay_skirmish_declined = false;
    in_game_overlay = overlay;
    edit_focus = UiEditFocus::None;
    screen = AppScreen::ReplayMission;
}

void UiManager::transition_to(AppScreen next) {
    if (next == AppScreen::SkirmishSetup || next == AppScreen::MpHostSetup) {
        refresh_skirmish_maps();
    }
    tooltip_key_.clear();
    tooltip_text_.clear();
    tooltip_visible_ = false;
    globe_hover_attack_ = false;
    screen = next;
    fade_start_ms_ = SDL_GetTicks();
    fade_mode_ = (in_game_overlay || next == AppScreen::Playing) ? 0 : 1;
}

// [modern MP lobby] start positions on the map preview
bool UiManager::lobby_preview_rect(float& x0, float& y0, float& w, float& h) const {
    // inner image area of draw_map_preview_box (box + 2 px): box (340,176,144,144) under the map list, both screens
    if (screen == AppScreen::MpHostSetup || screen == AppScreen::MpClientSetup) { x0 = 342; y0 = 178; w = 140; h = 140; return true; }
    return false;
}

bool UiManager::preview_spawn_ui(size_t i, float& x, float& y) const {
    float x0, y0, w, h;
    if (!lobby_preview_rect(x0, y0, w, h) || i >= cached_preview_spawns_.size() || cached_preview_w_ <= 0 || cached_preview_h_ <= 0) {
        return false;
    }
    float dw = w, dh = w * static_cast<float>(cached_preview_h_) / static_cast<float>(cached_preview_w_);
    if (dh > h) { dh = h; dw = h * static_cast<float>(cached_preview_w_) / static_cast<float>(cached_preview_h_); }
    const float ox = x0 + (w - dw) * 0.5f, oy = y0 + (h - dh) * 0.5f;
    x = ox + static_cast<float>(cached_preview_spawns_[i].first) * dw / static_cast<float>(cached_preview_w_);
    y = oy + static_cast<float>(cached_preview_spawns_[i].second) * dh / static_cast<float>(cached_preview_h_);
    return true;
}

int UiManager::nearest_preview_spawn(float umx, float umy) const {
    float x0, y0, w, h;
    if (!lobby_preview_rect(x0, y0, w, h) || !mp_session || cached_preview_map_ != mp_session->map_code()) return -1;
    if (umx < x0 - 2 || umy < y0 - 2 || umx > x0 + w + 2 || umy > y0 + h + 2) return -1;
    int best = -1;
    float bd = 1e9f;
    for (size_t i = 0; i < cached_preview_spawns_.size(); ++i) {
        float sx, sy;
        if (!preview_spawn_ui(i, sx, sy)) continue;
        const float d = (sx - umx) * (sx - umx) + (sy - umy) * (sy - umy);
        if (d < bd) { bd = d; best = static_cast<int>(i); }
    }
    return best;
}

int UiManager::lobby_spawn_display_num(int raw_idx) const {
    if (raw_idx < 0) return 0;
    if (static_cast<size_t>(raw_idx) < cached_spawn_to_cw_.size()) {
        return cached_spawn_to_cw_[static_cast<size_t>(raw_idx)] + 1;
    }
    return raw_idx + 1;
}

std::vector<UiManager::SpawnMark> UiManager::lobby_spawn_marks(const GameData& gd) const {
    (void)gd;
    std::vector<SpawnMark> m(cached_preview_spawns_.size());
    if (!mp_session) return m;
    const auto& sl = mp_session->slots();
    const bool is_host_scr = (screen == AppScreen::MpHostSetup);
    const int me = static_cast<int>(mp_session->local_side() & 7u);
    const uint8_t my_team = (me < 8 && sl[me].occupied) ? sl[me].team : 0u;

    // Determine which row is currently focused so its assigned spawn gets the crisp white outer ring
    bool sel_is_ai = false;
    int sel_idx = me;
    if (is_host_scr) {
        if (mp_selected_ai_row >= 0 && mp_selected_ai_row < mp_session->ai_players()) {
            sel_is_ai = true;
            sel_idx = mp_selected_ai_row;
        } else if (mp_selected_player_slot >= 0 && mp_selected_player_slot < 8 &&
                   sl[mp_selected_player_slot].occupied && !sl[mp_selected_player_slot].is_ai) {
            sel_idx = mp_selected_player_slot;
        } else {
            sel_idx = 0;
        }
    }

    for (int i = 0; i < 8; ++i) {
        if (!sl[i].occupied || sl[i].is_ai || sl[i].spawn < 0 || static_cast<size_t>(sl[i].spawn) >= m.size()) continue;
        const int st = (i == me) ? 3 : ((my_team != 0u && sl[i].team == my_team) ? 1 : 2);
        const bool is_sel = (!sel_is_ai && i == sel_idx);
        m[static_cast<size_t>(sl[i].spawn)] = {st, is_sel};
    }
    for (int k = 0; k < mp_session->ai_players(); ++k) {
        const int8_t sp = mp_session->ai_spawn(k);
        if (sp >= 0 && static_cast<size_t>(sp) < m.size()) {
            const bool is_ally = (my_team != 0u && mp_session->ai_team(k) == my_team);
            const bool is_sel = (sel_is_ai && k == sel_idx);
            m[static_cast<size_t>(sp)] = {is_ally ? 1 : 2, is_sel};
        }
    }
    return m;
}

void UiManager::ensure_map_preview(const std::string& map_code, const GameData& gd) const {
    if (map_code.empty() || data_dir_.empty()) return;
    if (cached_preview_map_ == map_code && cached_preview_w_ > 0 && cached_preview_h_ > 0) return;

    cached_preview_map_ = map_code;
    cached_preview_w_ = 0;
    cached_preview_h_ = 0;
    cached_preview_px_.clear();
    cached_preview_spawns_.clear();
    cached_spawn_cw_order_.clear();
    cached_spawn_to_cw_.clear();

    MissionState ms;
    if (!ms.load_mission(data_dir_, map_code, gd) || ms.width == 0 || ms.height == 0) {
        return;
    }
    const int mw = ms.width;
    const int mh = ms.height;
    // Full-map miniature at 8x8 samples per tile (4x4 source pixels each), so the lobby's 143 px preview stays
    // sharp at 3x / 4x HD (a 64-tile map is 512 px, never upscaled)
    constexpr int kSub = 8;
    constexpr int kSrc = 32 / kSub;
    const int pw = mw * kSub;
    const int ph = mh * kSub;
    cached_preview_w_ = pw;
    cached_preview_h_ = ph;
    cached_preview_px_.assign(static_cast<size_t>(pw) * static_cast<size_t>(ph), rgb555(22, 18, 10));

    for (int y = 0; y < mh; ++y) {
        for (int x = 0; x < mw; ++x) {
            const auto& tl = ms.at(x, y);
            const SpriteR16* tspr = ms.tileset.get(tl.tile_index);
            const bool is_impassable = ((tl.flags & 0x6000u) == 0u);
            const bool is_rock = ((tl.flags & 0x8000u) != 0u);
            for (int qy = 0; qy < kSub; ++qy) {
                for (int qx = 0; qx < kSub; ++qx) {
                    int r5 = 22, g5 = 18, b5 = 11;
                    if (tspr && tspr->width >= 32 && tspr->height >= 32 && tspr->pixels16.size() >= 1024u) {
                        int sr = 0, sg = 0, sb = 0;
                        for (int py = qy * kSrc; py < (qy + 1) * kSrc; ++py) {
                            const uint16_t* row = tspr->pixels16.data() + py * tspr->width + qx * kSrc;
                            for (int px = 0; px < kSrc; ++px) {
                                const uint16_t p = row[px];
                                sr += (p >> 10) & 31;
                                sg += (p >> 5) & 31;
                                sb += p & 31;
                            }
                        }
                        constexpr int kN = kSrc * kSrc;
                        r5 = (sr + kN / 2) / kN;
                        g5 = (sg + kN / 2) / kN;
                        b5 = (sb + kN / 2) / kN;
                        // Subtle contrast boost around Arrakis midtone so cliff ridges & dune ripples stay crisp
                        r5 = 16 + ((r5 - 16) * 5) / 4;
                        g5 = 13 + ((g5 - 13) * 5) / 4;
                        b5 =  8 + ((b5 -  8) * 5) / 4;
                        if (is_impassable) {
                            // Darken cliff walls slightly so passable chokes & mesas read immediately at miniature scale
                            r5 = (r5 * 3) >> 2;
                            g5 = (g5 * 3) >> 2;
                            b5 = (b5 * 3) >> 2;
                        }
                    } else if (is_rock) {
                        r5 = 15; g5 = 12; b5 = 8;
                    } else if (is_impassable) {
                        r5 = 6; g5 = 4; b5 = 3;
                    } else if ((tl.flags & 0x10000u) == 0u) {
                        r5 = 18; g5 = 15; b5 = 9;
                    }
                    // Blend authentic Arrakis spice fields (spice sprites overlay terrain in gameplay!)
                    if (tl.spice_level >= 3) {
                        r5 = (r5 + 30 * 3 + 2) >> 2;
                        g5 = (g5 +  9 * 3 + 2) >> 2;
                        b5 = (b5 +  2 * 3 + 2) >> 2;
                    } else if (tl.spice_level > 0) {
                        r5 = (r5 * 3 + 29 * 5 + 4) >> 3;
                        g5 = (g5 * 3 + 15 * 5 + 4) >> 3;
                        b5 = (b5 * 3 +  3 * 5 + 4) >> 3;
                    }
                    cached_preview_px_[static_cast<size_t>(y * kSub + qy) * pw + (x * kSub + qx)] =
                        rgb555(std::clamp(r5, 0, 31), std::clamp(g5, 0, 31), std::clamp(b5, 0, 31));
                }
            }
            // 0x8d5fb0.c:942: ONLY raw_special == 23 (0x17) is a multiplayer player spawn flag
            if (tl.raw_special == 23) {
                cached_preview_spawns_.emplace_back(x * kSub + kSub / 2, y * kSub + kSub / 2);
            }
        }
    }
    if (cached_preview_spawns_.empty()) {
        for (const auto& b : ms.buildings) {
            if (b.type < gd.buildings.size() && gd.buildings[b.type].behavior == 2) {
                cached_preview_spawns_.emplace_back(b.tile_x * kSub + kSub, b.tile_y * kSub + kSub);
            }
        }
    }
    // Build deterministic clockwise display order starting from top-left (~10:30 o'clock, -3*pi/4)
    const size_t nsp = cached_preview_spawns_.size();
    cached_spawn_cw_order_.resize(nsp);
    cached_spawn_to_cw_.assign(nsp, 0);
    if (nsp > 0) {
        double cx = 0.0, cy = 0.0;
        for (const auto& sp : cached_preview_spawns_) {
            cx += static_cast<double>(sp.first);
            cy += static_cast<double>(sp.second);
        }
        cx /= static_cast<double>(nsp);
        cy /= static_cast<double>(nsp);
        constexpr double kPi = 3.14159265358979323846;
        constexpr double kTwoPi = 2.0 * kPi;
        constexpr double kStartAngle = -0.80 * kPi;  // top-left quadrant first, then clockwise
        auto cw_key = [&](int idx) {
            const double dx = static_cast<double>(cached_preview_spawns_[static_cast<size_t>(idx)].first) - cx;
            const double dy = static_cast<double>(cached_preview_spawns_[static_cast<size_t>(idx)].second) - cy;
            double a = std::atan2(dy, dx) - kStartAngle;
            while (a < 0.0) a += kTwoPi;
            while (a >= kTwoPi) a -= kTwoPi;
            return a;
        };
        for (size_t i = 0; i < nsp; ++i) cached_spawn_cw_order_[i] = static_cast<int>(i);
        std::sort(cached_spawn_cw_order_.begin(), cached_spawn_cw_order_.end(), [&](int a, int b) {
            const double ka = cw_key(a), kb = cw_key(b);
            if (std::abs(ka - kb) > 1e-4) return ka < kb;
            return a < b;
        });
        for (size_t rank = 0; rank < nsp; ++rank) {
            cached_spawn_to_cw_[static_cast<size_t>(cached_spawn_cw_order_[rank])] = static_cast<int>(rank);
        }
    }
}

uint8_t UiManager::get_campaign_enemy_house(uint8_t house, int mission_num, bool v2) const {
    (void)v2;
    const int h_id = std::clamp<int>(house, 0, 2);
    const int m_num = std::clamp(mission_num, 1, 9);
    if (campaign_uib.size() >= 30 * 0x104) {
        // CreateScore__ (0x43d876:24): enemy_house is stored at +0x100 of each 260-byte record
        const size_t off = static_cast<size_t>(m_num + h_id * 10) * 0x104;
        uint32_t eh = 0;
        std::memcpy(&eh, campaign_uib.data() + off + 0x100u, 4);
        if (eh < 3) return static_cast<uint8_t>(eh);
    }
    return static_cast<uint8_t>((h_id == 0) ? 1 : 0);
}

float UiManager::get_campaign_score_mult(uint8_t house, int mission_num) const {
    const int h_id = std::clamp<int>(house, 0, 2);
    const int m_num = std::clamp(mission_num, 1, 9);
    if (campaign_uib.size() >= 30 * 0x104) {
        const size_t off = static_cast<size_t>(m_num + h_id * 10) * 0x104;
        float mult = 1.0f;
        std::memcpy(&mult, campaign_uib.data() + off + 0x30u, 4);
        if (mult >= 0.1f && mult <= 10.0f) return mult;  // M1=0.2f, M2=0.4f .. M9=1.8f
    }
    return 0.2f * static_cast<float>(m_num);
}

namespace {

void compute_campaign_pool_pts(const ScoreSummary& sc, std::array<int, 6>& pts) {
    // 0x43ec70.c:47-95 (DAT_004dedc4/c8/cc = 150 / 100 / 50), unsigned 32-bit:
    //   ourU = (sumUL - ul) * 150 / sumUL, theirU = 150 - ourU (both 0 when sumUL == 0); buildings alike with 100;
    //   ourS = 50 * sp / sumSP, theirS = 50 - ourS. The sums run over all live sides (F16), not kills + losses.
    const uint32_t tu = static_cast<uint32_t>(sc.total_units_lost);
    const uint32_t tb = static_cast<uint32_t>(sc.total_bldgs_lost);
    const uint32_t ts = static_cast<uint32_t>(sc.total_spice);
    pts[0] = tu ? static_cast<int>(((tu - static_cast<uint32_t>(sc.units_lost)) * 150u) / tu) : 0;
    pts[1] = tu ? 150 - pts[0] : 0;
    pts[2] = tb ? static_cast<int>(((tb - static_cast<uint32_t>(sc.bldgs_lost)) * 100u) / tb) : 0;
    pts[3] = tb ? 100 - pts[2] : 0;
    pts[4] = ts ? static_cast<int>((50u * static_cast<uint32_t>(sc.spice_harvested)) / ts) : 0;
    pts[5] = ts ? 50 - pts[4] : 0;
}

int scaled_campaign_pts(int raw_pts, float mult, bool is_player_row, bool victory) {
    // 0x43f030.c:50-53 & 0x43f98f..0x43fa29:
    // Enemy rows & theirScore are NEVER divided by local_34 (2 on Defeat); ONLY player rows divide by local_34
    const int lose_div = (is_player_row && !victory) ? 2 : 1;
    return static_cast<int>(static_cast<float>(raw_pts) * mult) / lose_div;
}

}  // namespace

void orig_43dcb0_mp_scores(const std::array<MpScoreSide, 8>& in, std::array<int32_t, 8>& score,
                           std::vector<int>& order) {
    score.fill(0);
    order.clear();
    uint32_t su = 0, sb = 0, ss = 0;
    uint32_t n = 0;
    for (const auto& e : in) {
        if (!e.included) continue;
        su += e.units_lost;
        sb += e.bldgs_lost;
        ss += e.spice;
        ++n;
    }
    for (size_t k = 0; k < 8; ++k) {
        const auto& e = in[k];
        if (!e.included) continue;
        uint32_t u = su ? static_cast<uint32_t>((static_cast<uint64_t>((su - e.units_lost) * n) * 150u) & 0xffffffffu) / su
                        : (n ? 0u : 150u);
        u -= e.units_killed;                                          // .c:83 c20 - c10
        uint32_t b = sb ? static_cast<uint32_t>((static_cast<uint64_t>((sb - e.bldgs_lost) * n) * 100u) & 0xffffffffu) / sb
                        : (n ? 0u : 100u);
        b -= e.bldgs_killed;                                          // .c:97 c24 - c14
        const uint32_t s = ss ? static_cast<uint32_t>((static_cast<uint64_t>(e.spice * n) * 50u) & 0xffffffffu) / ss
                              : (n ? 0u : 50u);
        const int32_t t = static_cast<int32_t>(s + b + u);
        int32_t bonus;
        if (e.rank == 0xff) {
            bonus = t * 20;                                           // .c:113-114
        } else {
            const int32_t step = (n > 1) ? 20 / static_cast<int32_t>(n - 1) : 0;   // [bridge] n == 1 would divide by 0
            bonus = (static_cast<int32_t>(e.rank) - 1) * step * t;    // .c:116
        }
        score[k] = bonus / 100 + t;                                   // .c:118
    }
    // .c:128-176: idx[i] = i for i < n; for each i, for j = i..n-1: rank[idx[i]] < rank[idx[j]] -> swap.
    // [bridge] the original indexes the side table with 0..n-1 directly; here the included sides in side order.
    std::vector<int> idx;
    for (int k = 0; k < 8; ++k) {
        if (in[static_cast<size_t>(k)].included) idx.push_back(k);
    }
    for (size_t i = 0; i < idx.size(); ++i) {
        for (size_t j = i; j < idx.size(); ++j) {
            if (in[static_cast<size_t>(idx[i])].rank < in[static_cast<size_t>(idx[j])].rank) std::swap(idx[i], idx[j]);
        }
    }
    order = idx;
}

namespace {

void compute_globe_records(const std::vector<uint8_t>& campaign_uib, int h_id, int m_num,
                           std::array<int, 27>& base_owner, std::array<int, 27>& delta_owner,
                           std::array<int, 3>& fade_order, std::array<std::string, 3>& phase_voices,
                           std::array<std::vector<int>, 3>& phase_regs) {
    base_owner.fill(-1);
    delta_owner.fill(-1);
    fade_order = {0, 1, 2};
    phase_voices = {};
    for (auto& pr : phase_regs) pr.clear();
    if (campaign_uib.size() < 30 * 0x104) return;

    auto apply_record = [&](int m, std::array<int, 27>& dst) {
        const size_t off = static_cast<size_t>(m + h_id * 10) * 0x104;
        for (int k = 0; k < 3; ++k) {
            const uint8_t ra = campaign_uib[off + 0x24 + k];
            const uint8_t rh = campaign_uib[off + 0x27 + k];
            const uint8_t ro = campaign_uib[off + 0x2a + k];
            if (ra >= 1 && ra <= 27) dst[ra - 1] = 0;
            if (rh >= 1 && rh <= 27) dst[rh - 1] = 1;
            if (ro >= 1 && ro <= 27) dst[ro - 1] = 2;
        }
        if (m > 0) {
            const uint8_t c1 = campaign_uib[off + 0];
            const uint8_t c2 = campaign_uib[off + 1];
            if (c1 >= 1 && c1 <= 27) dst[c1 - 1] = h_id;
            if (c2 >= 1 && c2 <= 27) dst[c2 - 1] = h_id;
        }
    };

    // CreateGlobe__ (0x42bc60:60-252): records[0..M-2] static, record[M-1] faded sequentially per region
    for (int m = 0; m <= m_num - 2; ++m) {
        apply_record(m, base_owner);
    }
    if (m_num >= 1) {
        apply_record(m_num - 1, delta_owner);
    }

    const size_t cur_off = static_cast<size_t>(m_num + h_id * 10) * 0x104;
    for (int k = 0; k < 3; ++k) {
        int32_t fh = k;
        std::memcpy(&fh, campaign_uib.data() + cur_off + 0x34 + k * 4, 4);
        fade_order[k] = (fh >= 0 && fh <= 2) ? fh : k;

        const char* p = reinterpret_cast<const char*>(campaign_uib.data() + cur_off + 0x40 + k * 60);
        size_t len = 0;
        while (len < 60 && p[len] != '\0') ++len;
        std::string s(p, len);
        std::string up = s;
        std::transform(up.begin(), up.end(), up.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        if (!s.empty() && up != "NONE") {
            phase_voices[k] = std::move(s);
        }

        // 0x42c6b0: scan regions 0..26 in ascending order for delta regions belonging to fade_order[k]
        for (int r = 0; r < 27; ++r) {
            if (delta_owner[r] == fade_order[k]) {
                phase_regs[k].push_back(r);
            }
        }
    }
}

}  // namespace

void UiManager::start_globe_sequence(uint64_t now_ms) const {
    globe_last_ms_ = (now_ms != 0) ? now_ms : SDL_GetTicks();
    globe_accum_ms_ = 0.0;
    globe_phase_ = 0;
    globe_reg_subidx_ = 0;
    globe_fade_step_ = 0;
    globe_phase_voice_fired_ = false;
    globe_hover_attack_ = false;
}

bool UiManager::skip_globe_sequence(AudioEngine* audio) const {
    if (globe_phase_ >= 3) return false;
    globe_phase_ = 3;
    globe_reg_subidx_ = 0;
    globe_fade_step_ = 32;
    globe_phase_voice_fired_ = true;
    globe_accum_ms_ = 0.0;
    if (audio) audio->clear_eva_queue();
    return true;
}

void UiManager::step_globe_sequence(uint64_t now_ms, const GameData& gd, AudioEngine* audio) const {
    if (globe_phase_ >= 3) return;
    if (globe_last_ms_ == 0 || now_ms < globe_last_ms_) {
        globe_last_ms_ = now_ms;
    }
    const double dt_ms = std::min<double>(250.0, static_cast<double>(now_ms - globe_last_ms_));
    globe_last_ms_ = now_ms;
    if (audio) audio->step_headless_speech(dt_ms);

    const int h_id = std::clamp<int>(selected_house, 0, 2);
    const int m_num = std::clamp(selected_mission_num, 1, 9);
    std::array<int, 27> base_owner{}, delta_owner{};
    std::array<int, 3> fade_order{};
    std::array<std::string, 3> phase_voices{};
    std::array<std::vector<int>, 3> phase_regs{};
    compute_globe_records(campaign_uib, h_id, m_num, base_owner, delta_owner, fade_order, phase_voices, phase_regs);

    while (globe_phase_ < 3) {
        const auto& regs = phase_regs[globe_phase_];
        if (regs.empty()) {
            // 0x42c6b0: skip phases with 0 delta regions without queueing phase_voices[globe_phase_]
            ++globe_phase_;
            globe_reg_subidx_ = 0;
            globe_fade_step_ = 0;
            globe_phase_voice_fired_ = false;
            globe_accum_ms_ = 0.0;
            continue;
        }
        if (!globe_phase_voice_fired_) {
            globe_phase_voice_fired_ = true;
            const std::string& vk = phase_voices[globe_phase_];
            if (!vk.empty() && audio) {
                const std::string vname = gd.get_sample_name_by_key(vk);
                if (!vname.empty()) {
                    // 0x42c6b0.c:154-161: DAT_0079562c = 0, 0x46f820(id, 0, 0, 0) (disasm 0x42c8cc), 0x46faa0
                    audio->reset_speech_busy();
                    audio->play_sample(vname + ".AUD", false);
                    audio->pump();
                }
            }
        }
        const int n_regs = static_cast<int>(regs.size());
        if (globe_reg_subidx_ < n_regs) {
            globe_accum_ms_ += dt_ms;
            // 0x42c9b0:114: DAT_005139f8 += (DAT_004de60c >> 1) = +2 per frame -> 32 steps sequentially per region
            static constexpr double kGlobeStepMs = 16.0;
            while (globe_accum_ms_ >= kGlobeStepMs && globe_reg_subidx_ < n_regs) {
                globe_accum_ms_ -= kGlobeStepMs;
                ++globe_fade_step_;
                if (globe_fade_step_ >= 32) {
                    ++globe_reg_subidx_;
                    globe_fade_step_ = (globe_reg_subidx_ < n_regs) ? 0 : 32;
                }
            }
            if (globe_reg_subidx_ < n_regs) break;
        }
        if (audio && audio->is_speech_playing()) {
            break;
        }
        ++globe_phase_;
        globe_reg_subidx_ = 0;
        globe_fade_step_ = 0;
        globe_phase_voice_fired_ = false;
        globe_accum_ms_ = 0.0;
    }
}

int UiManager::compute_campaign_final_score() const {
    std::array<int, 6> pts{};
    compute_campaign_pool_pts(score_summary, pts);
    // 0x43f98f..0x43fa29: ZERO kBonusTable; ourScore = (r_u + r_b + r_s) / local_34
    const int lose_div = score_summary.victory ? 1 : 2;
    const int our_sum = scaled_campaign_pts(pts[0], score_summary.score_mult, true, score_summary.victory) +
                        scaled_campaign_pts(pts[2], score_summary.score_mult, true, score_summary.victory) +
                        scaled_campaign_pts(pts[4], score_summary.score_mult, true, score_summary.victory);
    return std::max(0, our_sum / lose_div);
}

void UiManager::start_score_screen(uint64_t now_ms) const {
    const uint64_t t = (now_ms != 0) ? now_ms : SDL_GetTicks();
    score_start_ms_ = t;
    score_last_ms_ = t;
    score_accum_ms_ = 0.0;
    last_score_tick_step_ = 0;
    score_cur_pts_.fill(0);
    if (score_summary.is_skirmish) {
        score_stage_ = 8;
        score_hs_revealed_ = true;
    } else {
        score_stage_ = 0;
        score_hs_revealed_ = false;
    }
}

bool UiManager::is_score_anim_finished() const {
    return score_summary.is_skirmish || score_stage_ >= 8;
}

bool UiManager::skip_score_anim() const {
    if (score_summary.is_skirmish || score_stage_ >= 8) return false;
    compute_campaign_pool_pts(score_summary, score_cur_pts_);
    score_stage_ = 8;
    score_hs_revealed_ = true;
    score_accum_ms_ = 0.0;
    return true;
}

void UiManager::step_score_anim(uint64_t now_ms, AudioEngine* audio) const {
    if (score_summary.is_skirmish || score_stage_ >= 8) {
        score_hs_revealed_ = true;
        return;
    }
    if (score_last_ms_ == 0 || now_ms < score_last_ms_) {
        score_last_ms_ = now_ms;
        return;
    }
    const double dt_ms = std::min<double>(250.0, static_cast<double>(now_ms - score_last_ms_));
    score_last_ms_ = now_ms;
    score_accum_ms_ += dt_ms;

    std::array<int, 6> tgt{};
    compute_campaign_pool_pts(score_summary, tgt);

    static constexpr double kStepMs = 1000.0 / 60.0;  // 60 Hz (+1 pt / 16.67ms, 0x43f030)
    static constexpr double kPauseMs = 2000.0;        // 2000ms silent pause between sections (0x43f030:58)

    bool played_tick_this_frame = false;
    while (score_stage_ < 8) {
        if (score_stage_ == 2 || score_stage_ == 5) {
            // 0x43f030: execute 2000ms inter-section pause unconditionally (even on 0-point categories)
            if (score_accum_ms_ < kPauseMs) break;
            score_accum_ms_ -= kPauseMs;
            ++score_stage_;
            continue;
        }
        const int row = (score_stage_ < 2) ? score_stage_
                      : (score_stage_ < 5) ? (score_stage_ - 1)
                                           : (score_stage_ - 2);
        if (score_cur_pts_[row] >= tgt[row]) {
            ++score_stage_;
            if (score_stage_ >= 8) {
                score_hs_revealed_ = true;
            }
            continue;
        }
        if (score_accum_ms_ < kStepMs) break;
        score_accum_ms_ -= kStepMs;
        ++score_cur_pts_[row];
        if (!played_tick_this_frame && audio) {
            audio->play_sample("SCORTIK1.WAV", false);   // S_SCORETICK 0x43f030:75 -> 0x46f820(id, 0, 0, 0)
            played_tick_this_frame = true;
        }
    }
    if (score_stage_ >= 8) {
        score_hs_revealed_ = true;
    }
}

void UiManager::begin_score_screen(const ScoreSummary& summary) {
    score_summary = summary;
    replay_is_skirmish = false;
    replay_skirmish_declined = false;
    active_high_score_slot = -1;
    edit_focus = UiEditFocus::None;
    start_score_screen(SDL_GetTicks());

    // 0x43fc90:736-799: inserts on BOTH Victory AND Defeat, with mission = max(1, m_after - 1)
    if (!summary.is_skirmish) {
        const uint32_t final_pts = static_cast<uint32_t>(compute_campaign_final_score());
        const uint8_t r_idx = compute_rank_index(final_pts);
        const uint8_t rec_mis = static_cast<uint8_t>(std::clamp(
            summary.victory ? summary.mission_num : std::max(1, summary.mission_num - 1), 1, 9));

        for (int i = 0; i < 6; ++i) {
            if (!high_scores[i].valid || final_pts > high_scores[i].score) {
                for (int j = 5; j > i; --j) high_scores[j] = high_scores[j - 1];
                high_scores[i] = {true, player_name,
                                  r_idx, static_cast<uint8_t>(std::clamp<int>(summary.house, 0, 2)),
                                  rec_mis, final_pts};
                active_high_score_slot = i;
                edit_focus = UiEditFocus::HighScoreName;
                break;
            }
        }
    }
}

void UiManager::handle_text_input(const char* utf8) {
    if (!utf8 || edit_focus == UiEditFocus::None) return;
    std::string* target = nullptr;
    size_t max_len = 16;
    if (edit_focus == UiEditFocus::SkirmishName || edit_focus == UiEditFocus::InetHandle) {
        target = &player_name;
        max_len = 14;
    } else if (edit_focus == UiEditFocus::SaveSlotName) {
        target = &save_edit_text;
        max_len = 24;
    } else if (edit_focus == UiEditFocus::HighScoreName && active_high_score_slot >= 0 && active_high_score_slot < 6) {
        target = &high_scores[active_high_score_slot].name;
        max_len = 14;
    } else if (edit_focus == UiEditFocus::LobbyChat) {
        target = &mp_lobby_chat_input;
        max_len = 64;
    } else if (edit_focus == UiEditFocus::InetPassword) {
        target = &mp_inet_password;
        max_len = 16;
    } else if (edit_focus == UiEditFocus::InetRelayAddr) {
        target = &mp_relay_addr;
        max_len = 48;
    } else if (edit_focus == UiEditFocus::DirectIpAddr) {
        target = &mp_direct_addr;
        max_len = 48;
    } else if (edit_focus == UiEditFocus::RoomPassword) {
        target = &mp_room_password;
        max_len = 16;
    }
    if (!target) return;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(utf8); *p != 0; ++p) {
        if (*p >= 32 && *p < 127 && target->size() < max_len) {
            target->push_back(static_cast<char>(*p));
        }
    }
    if (edit_focus == UiEditFocus::SkirmishName && mp_session && mp_session->is_active()) {
        mp_session->set_local_identity(player_name.empty() ? "Commander" : player_name,
                                       selected_house % 3,
                                       static_cast<uint8_t>(std::clamp(skirmish_colour, 0, kNetSwatchCount - 1)));
    }
}

UiAction UiManager::handle_key_down(int keycode, AudioEngine* audio) {
    if ((screen == AppScreen::SkirmishSetup || screen == AppScreen::MpHostSetup) &&
        (keycode == SDLK_UP || keycode == SDLK_DOWN || keycode == SDLK_PAGEUP || keycode == SDLK_PAGEDOWN)) {
        if (edit_focus == UiEditFocus::SkirmishName) {
            edit_focus = UiEditFocus::None;
        }
        const int total_maps = static_cast<int>(skirmish_maps.size());
        if (total_maps > 0) {
            const int vis_rows = 7;
            const int max_mscroll = std::max(0, total_maps - vis_rows);
            int delta = 0;
            if (keycode == SDLK_UP) delta = -1;
            else if (keycode == SDLK_DOWN) delta = 1;
            else if (keycode == SDLK_PAGEUP) delta = -vis_rows;
            else if (keycode == SDLK_PAGEDOWN) delta = vis_rows;

            const int prev_idx = std::clamp(selected_skirmish_idx, 0, total_maps - 1);
            const int next_idx = std::clamp(prev_idx + delta, 0, total_maps - 1);
            selected_skirmish_idx = next_idx;
            if (next_idx < skirmish_map_scroll) {
                skirmish_map_scroll = next_idx;
            } else if (next_idx >= skirmish_map_scroll + vis_rows) {
                skirmish_map_scroll = next_idx - vis_rows + 1;
            }
            skirmish_map_scroll = std::clamp(skirmish_map_scroll, 0, max_mscroll);

            if (next_idx != prev_idx) {
                const std::string& mcode = skirmish_maps[next_idx];
                if (screen == AppScreen::SkirmishSetup) {
                    skirmish_ai_count = std::min(skirmish_ai_count, std::min(kMaxMatchSides - 1, max_ai_for_map_code(mcode)));
                } else if (screen == AppScreen::MpHostSetup && mp_session) {
                    const int map_max_p = (mp_session->mode() == MpTransportMode::InternetRelay)
                                              ? std::min(mp_max_players, max_players_for_map(mcode))
                                              : max_players_for_map(mcode);
                    mp_session->host_set_match_options(mcode, skirmish_unit_count, skirmish_tech_level,
                                                       skirmish_credits, skirmish_ai_count, skirmish_crates,
                                                       skirmish_worms, map_max_p);
                    skirmish_ai_count = mp_session->ai_players();
                }
                if (audio) audio->play_ui_click_sfx("BUTTON1.WAV", false);
            } else {
                if (audio) audio->play_ui_click_sfx("ENDLIST1.WAV", false);   // menu sample, 0x4762f0 (vol 100)
            }
        }
        return {};
    }
    if (edit_focus == UiEditFocus::None) return {};
    std::string* target = nullptr;
    if (edit_focus == UiEditFocus::SkirmishName || edit_focus == UiEditFocus::InetHandle) target = &player_name;
    else if (edit_focus == UiEditFocus::SaveSlotName) target = &save_edit_text;
    else if (edit_focus == UiEditFocus::HighScoreName && active_high_score_slot >= 0 && active_high_score_slot < 6) {
        target = &high_scores[active_high_score_slot].name;
    } else if (edit_focus == UiEditFocus::LobbyChat) target = &mp_lobby_chat_input;
    else if (edit_focus == UiEditFocus::InetPassword) target = &mp_inet_password;
    else if (edit_focus == UiEditFocus::InetRelayAddr) target = &mp_relay_addr;
    else if (edit_focus == UiEditFocus::DirectIpAddr) target = &mp_direct_addr;
    else if (edit_focus == UiEditFocus::RoomPassword) target = &mp_room_password;

    if (keycode == SDLK_BACKSPACE) {
        if (target && !target->empty()) {
            target->pop_back();
            if (edit_focus == UiEditFocus::SkirmishName && mp_session && mp_session->is_active()) {
                mp_session->set_local_identity(player_name.empty() ? "Commander" : player_name,
                                               selected_house % 3,
                                               static_cast<uint8_t>(std::clamp(skirmish_colour, 0, kNetSwatchCount - 1)));
            }
        }
    } else if (keycode == SDLK_RETURN || keycode == SDLK_KP_ENTER) {
        const UiEditFocus prev = edit_focus;
        if (prev == UiEditFocus::LobbyChat) {
            if (!mp_lobby_chat_input.empty()) {
                std::string msg = std::move(mp_lobby_chat_input);
                mp_lobby_chat_input.clear();
                if (audio) audio->play_ui_click_sfx("BUTTON1.WAV", in_game_overlay || screen == AppScreen::Playing);
                return {UiActionType::SendLobbyChat, {}, std::move(msg), 0, 0, 0};
            }
            return {};
        }
        if (prev == UiEditFocus::InetHandle || prev == UiEditFocus::InetPassword || prev == UiEditFocus::InetRelayAddr) {
            if (screen == AppScreen::InetLogin) {
                if (audio) audio->play_ui_click_sfx("BUTTON1.WAV", false);
                edit_focus = UiEditFocus::LobbyChat;
                return {UiActionType::ConnectInternetRelay, mp_relay_addr, mp_inet_password, selected_house, skirmish_colour, 0};
            }
        }
        if (prev == UiEditFocus::HighScoreName) {
            edit_focus = UiEditFocus::None;
            save_high_scores_dat(default_hs_dat_path());
            return {};
        }
        if (prev == UiEditFocus::SaveSlotName && screen == AppScreen::LoadSaveMenu && load_save_mode == LoadSaveMode::Save) {
            if (audio) audio->play_ui_click_sfx("BUTTON1.WAV", in_game_overlay);
            bool has_non_space = false;
            for (unsigned char c : save_edit_text) {
                if (!std::isspace(c)) { has_non_space = true; break; }
            }
            if (!has_non_space) {
                edit_focus = UiEditFocus::None;
                transition_to(AppScreen::SaveDescModal);
                return {};
            }
            edit_focus = UiEditFocus::None;
            if (save_slot_exists(selected_slot)) {
                transition_to(AppScreen::ConfirmOverwrite);
                return {};
            }
            transition_to(return_screen);
            return {UiActionType::SaveSlot, {}, save_edit_text, 0, selected_slot, 0};
        }
        edit_focus = UiEditFocus::None;
    }
    return {};
}

void UiManager::update_tooltip_hover(float umx, float umy, uint64_t now_ms,
                                     bool mouse_down, const GameData& gd) const {
    // 0x43c556 + 0x4712c0 + 0x484000: resolve hovered widget -> Text.UIB tooltip_* after ~400ms stationary dwell
    if (in_game_overlay ||
        (screen != AppScreen::SkirmishSetup && screen != AppScreen::MpHostSetup &&
         screen != AppScreen::MpClientSetup && screen != AppScreen::LanLobby)) {
        tooltip_key_.clear();
        tooltip_text_.clear();
        tooltip_visible_ = false;
        return;
    }

    std::string found_key;
    std::string found_txt;
    float wx0 = 0.0f, wy0 = 0.0f, wx1 = 0.0f, wy1 = 0.0f;

    auto test_tip = [&](float x, float y, float w, float h, const char* k1, const char* k2 = nullptr) -> bool {
        if (!in_ui_rect(umx, umy, x, y, w, h)) return false;
        std::string t = gd.get_text(k1);
        if (t.empty() && k2) t = gd.get_text(k2);
        if (t.empty()) return false;
        found_key = k1;
        found_txt = std::move(t);
        wx0 = x;
        wy0 = y;
        wx1 = x + w;
        wy1 = y + h;
        return true;
    };

    auto test_tip_literal = [&](float x, float y, float w, float h, const char* key, const std::string& txt) -> bool {
        if (!in_ui_rect(umx, umy, x, y, w, h) || txt.empty()) return false;
        found_key = key;
        found_txt = txt;
        wx0 = x;
        wy0 = y;
        wx1 = x + w;
        wy1 = y + h;
        return true;
    };

    if (screen == AppScreen::SkirmishSetup) {
        static const char* kColKeys[6] = {
            "tooltip_colourRedCheck",  "tooltip_colourGreenCheck",  "tooltip_colourBlueCheck",
            "tooltip_colourGreyCheck", "tooltip_colourPurpleCheck", "tooltip_colourBlackCheck"
        };
        bool matched =
            test_tip(60,  53, 120, 25, "tooltip_nameEdit") ||
            test_tip(270, 50,  32, 32, "tooltip_atreidesCheck",  "tooltip_SelectYourSide") ||
            test_tip(305, 50,  32, 32, "tooltip_ordosCheck",     "tooltip_SelectYourSide") ||
            test_tip(340, 50,  32, 32, "tooltip_harkonnenCheck", "tooltip_SelectYourSide");
        for (int i = 0; !matched && i < 6; ++i) {
            matched = test_tip(445.0f + i * 20.0f, 53, 15, 25, kColKeys[i], "tooltip_SelectYourColour");
        }
        if (!matched) {
            matched =
                test_tip(130, 115, 385, 105, "tooltip_mapList",      "tooltip_ChooseMap") ||
                test_tip(207, 245,  72,  15, "tooltip_easyCheck") ||
                test_tip(283, 245,  72,  15, "tooltip_normalCheck") ||
                test_tip(357, 245,  72,  15, "tooltip_hardCheck") ||
                test_tip(135, 272, 185,  14, "tooltip_unitCountBar", "tooltip_UnitCount") ||
                test_tip(135, 290, 185,  14, "tooltip_techLevelBar", "tooltip_TechLevel") ||
                test_tip(135, 309, 185,  14, "tooltip_creditBar",    "tooltip_Credits") ||
                test_tip(135, 326, 185,  14, "tooltip_aiBar",        "tooltip_AIPlayers") ||
                test_tip(442, 268, 128,  18, "tooltip_crateCheck",   "tooltip_Crates") ||
                test_tip(442, 289, 134,  18, "tooltip_wormsCheck",   "tooltip_Worms") ||
                test_tip_literal(442, 310, 156, 18, "tooltip_modernAi",
                                 "Switch Classic / Modern AI") ||
                test_tip_literal(442, 331, 156, 18, "tooltip_llmBridge",
                                 "Set external LLM AI count") ||
                test_tip(93,  371,  72,  22, "tooltip_loadMission") ||
                test_tip(286, 371,  72,  22, "tooltip_cancel") ||
                test_tip(477, 371,  72,  22, "tooltip_start");
        }
    } else if (screen == AppScreen::MpHostSetup || screen == AppScreen::MpClientSetup) {
        const bool is_host_scr = (screen == AppScreen::MpHostSetup);
        static const char* kSwatchNames[kNetSwatchCount] = {
            "Blue", "Red", "Teal", "Purple", "Brown", "Yellow", "Grey", "Tan"
        };
        const bool host_on_ai = is_host_scr && mp_session && mp_selected_ai_row >= 0 &&
                                mp_selected_ai_row < mp_session->ai_players();
        const bool host_on_other_human = is_host_scr && !host_on_ai && mp_session &&
                                         mp_selected_player_slot > 0 && mp_selected_player_slot < 8 &&
                                         mp_session->slots()[mp_selected_player_slot].occupied &&
                                         !mp_session->slots()[mp_selected_player_slot].is_ai;
        static const char* kHouseNames[3] = {"Atreides", "Ordos", "Harkonnen"};
        bool matched = false;
        for (int i = 0; !matched && i < 3; ++i) {
            std::string htip;
            if (host_on_ai) {
                htip = std::string("AI house: ") + kHouseNames[i] + " (click again: Rnd)";
            } else if (host_on_other_human) {
                htip = "Only own / AI house editable";
            } else {
                htip = std::string("House: ") + kHouseNames[i];
            }
            matched = test_tip_literal(118.0f + i * 27.0f, 32, 23, 23, "tooltip_mpHouse", htip);
        }
        for (int i = 0; !matched && i < kNetSwatchCount; ++i) {
            matched = test_tip_literal(kLobbySwatchX + i * kLobbySwatchStep, 36, kLobbySwatchW, 16,
                                       "tooltip_mpColor", std::string("Color: ") + kSwatchNames[i]);
        }
        if (!matched && is_host_scr) {
            matched = test_tip(340, 58, 272, 112, "tooltip_mapList") ||
                      test_tip(93, 371, 72, 22, "tooltip_reject");
        }
        if (!matched) {
            matched =
                test_tip_literal(208, 58, 38, 112, "tooltip_mpHnd",
                                 is_host_scr ? "Handicap (click to cycle)" : "Handicap (host)") ||
                test_tip_literal(247, 58, 38, 112, "tooltip_mpStart",
                                 is_host_scr ? "Start pos (or click map)" : "Your start pos") ||
                test_tip_literal(286, 58, 38, 112, "tooltip_mpTeam",
                                 is_host_scr ? "Team (click to cycle)" : "Your team") ||
                test_tip(30,  178, 232, 14, "tooltip_unitCountBar") ||
                test_tip(30,  194, 232, 14, "tooltip_techLevelBar") ||
                test_tip(30,  210, 232, 14, "tooltip_creditBar") ||
                test_tip(30,  226, 232, 14, "tooltip_aiBar") ||
                test_tip_literal(492, 179, 118, 20, "tooltip_mpCrates",
                                 is_host_scr ? "Toggle bonus crates" : "Crates (host)") ||
                test_tip_literal(492, 208, 118, 20, "tooltip_mpWorms",
                                 is_host_scr ? "Set sandworm level" : "Worms (host)") ||
                test_tip_literal(492, 237, 118, 20, "tooltip_mpModernAi",
                                 is_host_scr ? "Classic / Modern AI" : "AI engine (host)") ||
                test_tip_literal(492, 266, 118, 20, "tooltip_mpAiDiff",
                                 is_host_scr ? "AI difficulty" : "AI difficulty (host)") ||
                test_tip_literal(492, 295, 118, 20, "tooltip_mpLlmBridge",
                                 "Local LLM control") ||
                test_tip(286, 371,  72, 22, "tooltip_cancel") ||
                test_tip(477, 371,  72, 22, is_host_scr ? "tooltip_start" : "tooltip_accept");
        }
    } else if (screen == AppScreen::LanLobby) {
        static const char* kSwatchNames[kNetSwatchCount] = {
            "Blue", "Red", "Teal", "Purple", "Brown", "Yellow", "Grey", "Tan"
        };
        bool matched =
            test_tip(60,  50, 120, 25, "tooltip_nameEdit") ||
            test_tip(270, 50,  32, 32, "tooltip_atreidesCheck") ||
            test_tip(305, 50,  32, 32, "tooltip_ordosCheck") ||
            test_tip(340, 50,  32, 32, "tooltip_harkonnenCheck");
        for (int i = 0; !matched && i < kNetSwatchCount; ++i) {
            matched = test_tip_literal(440.0f + i * 20.0f, 50, 15, 25, "tooltip_lanColor",
                                       std::string("Color: ") + kSwatchNames[i]);
        }
        if (!matched) {
            matched =
                test_tip(93,  371, 72, 22, "tooltip_join_game") ||
                test_tip(286, 371, 72, 22, "tooltip_cancel") ||
                test_tip(477, 371, 72, 22, "tooltip_new_game");
        }
    }

    if (mouse_down || found_key.empty()) {
        tooltip_key_.clear();
        tooltip_text_.clear();
        tooltip_visible_ = false;
        tooltip_last_umx_ = umx;
        tooltip_last_umy_ = umy;
        tooltip_hover_start_ms_ = now_ms;
        return;
    }

    const bool moved = (std::abs(umx - tooltip_last_umx_) > 1.5f || std::abs(umy - tooltip_last_umy_) > 1.5f);
    if (found_key != tooltip_key_ || moved) {
        tooltip_key_ = found_key;
        tooltip_text_ = found_txt;
        tooltip_wx0_ = wx0;
        tooltip_wy0_ = wy0;
        tooltip_wx1_ = wx1;
        tooltip_wy1_ = wy1;
        tooltip_last_umx_ = umx;
        tooltip_last_umy_ = umy;
        tooltip_hover_start_ms_ = now_ms;
        tooltip_visible_ = false;
        return;
    }

    tooltip_text_ = found_txt;
    tooltip_wx0_ = wx0;
    tooltip_wy0_ = wy0;
    tooltip_wx1_ = wx1;
    tooltip_wy1_ = wy1;
    if (now_ms >= tooltip_hover_start_ms_ && (now_ms - tooltip_hover_start_ms_) >= 400u) {
        tooltip_visible_ = true;
    }
}

void UiManager::render(Framebuffer& fb, const GameData& gd,
                       const DuneFont& font_small, const DuneFont& font_large,
                       int mouse_x, int mouse_y, bool mouse_down, bool muted,
                       AudioEngine* audio, bool draw_cursor) const {
    const int w = fb.width();
    const int h = fb.height();
    // On HD battlefields (> 640x400), render the 640x400 in-game overlay dialog with bit-15 transparency
    // masking and composite it aspect-scaled over the full-resolution darkened battlefield
    if (in_game_overlay && !g_skip_overlay_darken && (w > 640 || h > 400)) {
        darken_all(fb);
        const UiTransform tf_hd = UiTransform::compute(w, h, false);
        Framebuffer ov_fb(640, 400);
        uint16_t* ov_px = ov_fb.pixels16();
        const uint16_t* fb_px = fb.pixels16();
        for (int sy = 0; sy < 400; ++sy) {
            const int py = std::clamp(tf_hd.sy(static_cast<float>(sy) + 0.5f), 0, h - 1);
            const uint16_t* srow = fb_px + static_cast<size_t>(py) * w;
            uint16_t* drow = ov_px + static_cast<size_t>(sy) * 640;
            for (int sx = 0; sx < 640; ++sx) {
                const int px = std::clamp(tf_hd.sx(static_cast<float>(sx) + 0.5f), 0, w - 1);
                drow[sx] = static_cast<uint16_t>(srow[px] | 0x8000u);
            }
        }
        float umx_f = 0.0f, umy_f = 0.0f;
        tf_hd.to_ui(mouse_x, mouse_y, umx_f, umy_f);
        g_skip_overlay_darken = true;
        render(ov_fb, gd, font_small, font_large,
               static_cast<int>(std::lround(umx_f)),
               static_cast<int>(std::lround(umy_f)),
               mouse_down, muted, audio, false);
        g_skip_overlay_darken = false;

        uint16_t* dst_px = fb.pixels16();
        const int x0 = std::max(0, tf_hd.ox);
        const int y0 = std::max(0, tf_hd.oy);
        const int x1 = std::min(w, tf_hd.ox + tf_hd.view_w);
        const int y1 = std::min(h, tf_hd.oy + tf_hd.view_h);
        for (int dy = y0; dy < y1; ++dy) {
            const int sy = std::clamp(((dy - tf_hd.oy) * 400) / std::max(1, tf_hd.view_h), 0, 399);
            const uint16_t* srow = ov_px + static_cast<size_t>(sy) * 640;
            uint16_t* drow = dst_px + static_cast<size_t>(dy) * w;
            for (int dx = x0; dx < x1; ++dx) {
                const int sx = std::clamp(((dx - tf_hd.ox) * 640) / std::max(1, tf_hd.view_w), 0, 639);
                const uint16_t p = srow[sx];
                if ((p & 0x8000u) == 0u) {
                    drow[dx] = p;
                }
            }
        }
        if (draw_cursor) {
            const SpriteR16* cur_spr = gd.mouse_r16.get(0);
            blit_scaled_cursor(fb, tf_hd, cur_spr, mouse_x, mouse_y);
        }
        return;
    }

    (void)font_large;
    const uint64_t now_ms = SDL_GetTicks();
    const ClipRect full{0, 0, w, h};
    const UiTransform tf = UiTransform::compute(w, h, false);
    float umx = 0.0f, umy = 0.0f;
    tf.to_ui(mouse_x, mouse_y, umx, umy);
    globe_hover_attack_ = false;

    const uint16_t col_hi = ui_col(gd, "JHighLightText", kUiHighLightText);
    const uint16_t col_norm = ui_col(gd, "JNormalText", kUiNormalText);
    const uint16_t col_grey = ui_col(gd, "Grey", kUiGrey);
    const uint16_t col_lgrey = ui_col(gd, "LGrey", kUiLGrey);

    auto draw_title_backdrop = [&](bool show_wwlogo) {
        fb.clear(0);
        blit_ui_img(fb, tf, bg_title_, 0, 0, 640, 400);
        // MainMenu.uil animations: LOGOANIM 20fps (211,0,220,100), L_EYE 10fps (437,43,160,70), R_EYE 10fps (38,40,160,70)
        if (!logo_anim_.empty() && logo_anim_.width >= 220) {
            const int nf = std::max(1, logo_anim_.width / 220);
            const int f = static_cast<int>((now_ms / 50u) % static_cast<uint64_t>(nf));
            blit_ui_subimg(fb, tf, logo_anim_, f * 220, 0, 220, 100, 211, 0, 220, 100, true);
        }
        if (!l_eye_anim_.empty() && l_eye_anim_.width >= 160) {
            const int nf = std::max(1, l_eye_anim_.width / 160);
            const int cyc = static_cast<int>((now_ms / 100u) % static_cast<uint64_t>(nf * 4));
            const int f = (cyc < nf) ? cyc : 0;
            blit_ui_subimg(fb, tf, l_eye_anim_, f * 160, 0, 160, 70, 437, 43, 160, 70, true);
        }
        if (!r_eye_anim_.empty() && r_eye_anim_.width >= 160) {
            const int nf = std::max(1, r_eye_anim_.width / 160);
            const int cyc = static_cast<int>(((now_ms + 700u) / 100u) % static_cast<uint64_t>(nf * 4));
            const int f = (cyc < nf) ? cyc : 0;
            blit_ui_subimg(fb, tf, r_eye_anim_, f * 160, 0, 160, 70, 38, 40, 160, 70, true);
        }
        if (show_wwlogo) {
            blit_ui_native(fb, tf, wwlogo_, 12, 364, true);
        }
    };

    auto draw_main_menu_buttons = [&](float mx_ui, float my_ui, bool mdown) {
        blit_ui_native(fb, tf, box1_, 220, 150, true);
        // Gruntmods MainMenu.uil 7-button stack inside BOX1(220,150,200,210): y = 170, 195, 220, 245, 270, 295, 320
        draw_uil_button(fb, tf, font_small, gd, but_up_[0], but_dn_[0], 250, 170, 140, 20,
                        tr_or(gd, "StartCampaignGame", "Start New Game"), mx_ui, my_ui, mdown);
        draw_uil_button(fb, tf, font_small, gd, but_up_[1], but_dn_[1], 250, 195, 140, 20,
                        tr_or(gd, "LoadGameFile", "Load Game"), mx_ui, my_ui, mdown);
        draw_uil_button(fb, tf, font_small, gd, but_up_[0], but_dn_[0], 250, 220, 140, 20,
                        tr_or(gd, "StartSelectedGame", "Select Mission"), mx_ui, my_ui, mdown);
        draw_uil_button(fb, tf, font_small, gd, but_up_[2], but_dn_[2], 250, 245, 140, 20,
                        tr_or(gd, "MultiplayerGame", "Multiplayer Game"), mx_ui, my_ui, mdown);
        draw_uil_button(fb, tf, font_small, gd, but_up_[3], but_dn_[3], 250, 270, 140, 20,
                        tr_or(gd, "ReplayIntro", "Intro and Sneak Peek"), mx_ui, my_ui, mdown);
        draw_uil_button(fb, tf, font_small, gd, but_up_[1], but_dn_[1], 250, 295, 140, 20,
                        tr_or(gd, "GameOptions", "Game Options"), mx_ui, my_ui, mdown);
        draw_uil_button(fb, tf, font_small, gd, but_up_[2], but_dn_[2], 250, 320, 140, 20,
                        tr_or(gd, "Exit", "Exit"), mx_ui, my_ui, mdown);
    };

    if (screen == AppScreen::MainMenu) {
        draw_title_backdrop(true);
        draw_main_menu_buttons(umx, umy, mouse_down);
        // Original MainMenu.uil "TEXTBOX_R versionnumber 535,385 100x15 grey grey grey Black VersionNumber"
        // (the Gruntmods patch 0x48bddd -> 0x900040..0x900080 swaps in its own string and colour 0xF918; that
        // is undone here by user decision). CTextBox draw: 0x42d660 fills the box with the background colour and
        // draws the hi / lo edges (all grey), then the text right-aligned (0x42dfb0 width, ecx = right - width)
        // in the font colour, vertically centred (0x48bdc8-0x48bddb: (h - font height) / 2).
        const uint16_t vgrey = ui_col(gd, "grey", ui_col(gd, "Grey", kUiGrey));
        const uint16_t vblack = ui_col(gd, "Black", 0);
        fb.fill_rect(tf.sx(535), tf.sy(385), tf.sx(635), tf.sy(400), vgrey, full);
        std::string ver = gd.get_text("VersionNumber");
        if (ver.empty()) ver = "V 1.06";
        ver += std::string(" ") + kReleaseTag;   // our release number (game/version.h)
        const int fh = font_small.height();
        // the centring of 0x48bdc8-0x48bddb uses the whole font cell (descender space included), which leaves the
        // capitals 2 px from the top and 4 px from the bottom; +1 centres the glyphs (user request, presentation)
        const int vy = tf.sy(385) + (tf.sy(400) - tf.sy(385) - fh) / 2 + 1;
        // right edge - width - 5: the patched-over 0x48be05 held "sub ecx, imm8; push ecx; push ebx" (Gruntmods
        // keeps the shape with 0x78); 5 mirrors the +5 left inset of TEXTBOX_L in 0x48bb10.c:64
        font_small.draw_text(fb, tf.sx(635) - 5 - font_small.measure_text(ver), vy, ver, vblack, full, false);
    } else if (screen == AppScreen::Credits) {
        // Credits.uil + 0x43d520.c: CREDITS.TGA + INF1..4.BMP (48x35) + scrolling Text.UIB CreditEntry lines
        fb.clear(0);
        blit_ui_img(fb, tf, bg_credits_.empty() ? bg_title_ : bg_credits_, 0, 0, 640, 400);
        const float inf_pos[4][2] = {{492, 100}, {492, 200}, {100, 100}, {100, 200}};
        const int inf_ms[4] = {111, 111, 125, 125};
        for (int i = 0; i < 4; ++i) {
            const auto& im = credits_inf_[i];
            if (!im.empty() && im.width >= 48) {
                const int nf = std::max(1, im.width / 48);
                int f = static_cast<int>((now_ms / static_cast<uint64_t>(inf_ms[i])) % static_cast<uint64_t>(nf));
                if (i == 3) f = nf - 1 - f;  // AnimLoopBackwardCycle on inf4
                blit_ui_subimg(fb, tf, im, f * 48, 0, 48, 35, inf_pos[i][0], inf_pos[i][1], 48, 35, true);
            }
        }
        if (credits_start_ms_ == 0) credits_start_ms_ = now_ms;
        const int total_h = static_cast<int>(credit_lines.size()) * 15 + 320;
        const int scroll_px = (total_h > 0) ? static_cast<int>((160u + (now_ms - credits_start_ms_) / 35u) % static_cast<uint64_t>(total_h)) : 0;
        const ClipRect cr_clip{tf.sx(150), tf.sy(50), tf.sx(490), tf.sy(350)};
        for (size_t i = 0; i < credit_lines.size(); ++i) {
            if (credit_lines[i].empty()) continue;
            const float ly = 350.0f - static_cast<float>(scroll_px) + static_cast<float>(i) * 15.0f;
            if (ly <= 50.0f || ly >= 350.0f) continue;
            int shade = 31;
            if (ly < 80.0f) shade = std::clamp(static_cast<int>((ly - 50.0f) * 31.0f / 30.0f), 2, 31);
            else if (ly > 320.0f) shade = std::clamp(static_cast<int>((350.0f - ly) * 31.0f / 30.0f), 2, 31);
            font_small.draw_text_centered(fb, tf.sx(320), tf.sy(ly), credit_lines[i],
                                          rgb555(shade, shade, shade), cr_clip, false);
        }
    } else if (screen == AppScreen::MultiplayerType) {
        draw_title_backdrop(false);
        blit_ui_native(fb, tf, box1_, 220, 150, true);
        draw_uil_title_ul(fb, tf, font_small, 250, 165, 140, tr_or(gd, "TitleGameType", "SELECT GAME TYPE"), col_hi);

        draw_uil_button(fb, tf, font_small, gd, wbut4_up_.empty() ? but_up_[3] : wbut4_up_,
                        wbut4_dn_.empty() ? but_dn_[3] : wbut4_dn_,
                        250, 195, 140, 20, tr_or(gd, "Internet", "Internet"), umx, umy, mouse_down, false, false, false);
        draw_uil_button(fb, tf, font_small, gd, but_up_[2], but_dn_[2],
                        250, 220, 140, 20, tr_or(gd, "Network", "LAN"), umx, umy, mouse_down, false, false, false);
        draw_uil_button(fb, tf, font_small, gd, but_up_[0], but_dn_[0],
                        250, 245, 140, 20, "Direct IP", umx, umy, mouse_down, false, false, false);
        draw_uil_button(fb, tf, font_small, gd, but_up_[1], but_dn_[1],
                        250, 270, 140, 20, tr_or(gd, "Practice", "Practice"), umx, umy, mouse_down);
        draw_uil_button(fb, tf, font_small, gd, but_up_[0], but_dn_[0],
                        250, 295, 140, 20, tr_or(gd, "Cancel", "Cancel"), umx, umy, mouse_down);
    } else if (screen == AppScreen::LanLobby) {
        // IPXLobby.uil on MULTIUI.TGA: Name(60,50), Side(270..340,50), Colour(445..545,50),
        // gameList(32,114,285,95), playerList(322,114,285,95), responseList(32,215,575,95), chat(32,315,575,35), Join/Cancel/New
        fb.clear(0);
        blit_ui_img(fb, tf, bg_skirmish_, 0, 0, 640, 400);

        font_small.draw_text(fb, tf.sx(65),  tf.sy(35), tr_or(gd, "YourName", "YOUR NAME"),    col_hi, full, false);
        font_small.draw_text(fb, tf.sx(288), tf.sy(35), tr_or(gd, "YourSide", "YOUR SIDE"),    col_hi, full, false);
        font_small.draw_text(fb, tf.sx(485), tf.sy(35), tr_or(gd, "YourColour", "YOUR COLOR"), col_hi, full, false);

        draw_uil_editbox(fb, tf, font_small, gd, 60, 50, 120, 25,
                         player_name, edit_focus == UiEditFocus::SkirmishName, now_ms, false);

        const int side_order[3] = {0, 2, 1};
        const float side_xs[3] = {270.0f, 305.0f, 340.0f};
        for (int i = 0; i < 3; ++i) {
            const int h_id = side_order[i];
            const UiImage& simg = (selected_house == h_id) ? small_up_[h_id] : small_dn_[h_id];
            if (!simg.empty()) blit_ui_opaque(fb, tf, simg, side_xs[i], 50);
        }
        const char* sname_key = (selected_house == 1) ? "Harkonnen" : (selected_house == 2) ? "Ordos" : "Atreides";
        font_small.draw_text_centered(fb, tf.sx(322), tf.sy(85), tr_or(gd, sname_key, sname_key), col_hi, full, false);

        const uint16_t chk_border = ui_col(gd, "CheckBorder", kUiWhite);
        for (int i = 0; i < kNetSwatchCount; ++i) {
            const float cx = 440.0f + i * 20.0f;
            const bool sel_c = (skirmish_colour == i);
            char nck[24], fck[24];
            std::snprintf(nck, sizeof(nck), "NetColour%d", kNetSwatchToCol[i]);
            std::snprintf(fck, sizeof(fck), "NetFadedColour%d", kNetSwatchToCol[i]);
            uint16_t sc = rgb888_to_555(gd.get_ui_colour(nck, 0xFF6880A0u));
            if (!sel_c) {
                const uint32_t faded_raw = gd.get_ui_colour(fck, 0u);
                sc = (faded_raw != 0u) ? rgb888_to_555(faded_raw) : static_cast<uint16_t>((sc & 0x7BDEu) >> 1);
            }
            fb.fill_rect(tf.sx(cx), tf.sy(50), tf.sx(cx + 15), tf.sy(75), sc, full);
            if (sel_c) fb.draw_rect_outline(tf.sx(cx), tf.sy(50), tf.sx(cx + 15) - 1, tf.sy(75) - 1, chk_border, full);
        }

        const uint16_t box_col = ui_col(gd, "JBoxOutLine", kUiBoxOutline);
        font_small.draw_text(fb, tf.sx(32),  tf.sy(100), tr_or(gd, "Games", "Games"), col_hi, full, false);
        font_small.draw_text(fb, tf.sx(322), tf.sy(100), tr_or(gd, "PlayerNames", "Players"), col_hi, full, false);

        fb.draw_rect_outline(tf.sx(32),  tf.sy(114), tf.sx(317) - 1, tf.sy(209) - 1, box_col, full);
        fb.draw_rect_outline(tf.sx(322), tf.sy(114), tf.sx(607) - 1, tf.sy(209) - 1, box_col, full);

        static const std::vector<DiscoveredRoom> kEmptyRooms{};
        const auto& rooms = mp_session ? mp_session->discovered_rooms() : kEmptyRooms;
        const int n_rooms = static_cast<int>(rooms.size());
        const int max_rscr = std::max(0, n_rooms - 6);
        const int rscr = std::clamp(mp_room_scroll, 0, max_rscr);
        const ClipRect gclip{tf.sx(33), tf.sy(115), tf.sx(300), tf.sy(208)};
        if (n_rooms == 0) {
            font_small.draw_text(fb, tf.sx(40), tf.sy(122), "Scanning LAN (UDP 27900)...", col_grey, gclip, false);
        }
        for (int r = 0; r < 6 && rscr + r < n_rooms; ++r) {
            const int idx = rscr + r;
            const auto& rm = rooms[idx];
            const float ry = 116.0f + r * 15.0f;
            if (idx == mp_selected_room_idx) {
                fb.fill_rect(tf.sx(34), tf.sy(ry), tf.sx(299), tf.sy(ry + 14.0f), kUiDarkRed, gclip);
            }
            char rbuf[128];
            std::snprintf(rbuf, sizeof(rbuf), "%s [%s] (%u/%u)%s",
                          rm.room_name.c_str(), rm.map_code.c_str(),
                          static_cast<unsigned>(rm.human_count), static_cast<unsigned>(rm.max_players),
                          rm.has_password ? " *" : "");
            font_small.draw_text(fb, tf.sx(38), tf.sy(ry + 1.0f), rbuf, kUiWhite, gclip, false);
        }
        draw_uil_scrollbar(fb, tf, uparrow_, dnarrow_, wslider_, 301, 114, 95, rscr, max_rscr, 6);

        const ClipRect pclip{tf.sx(323), tf.sy(115), tf.sx(605), tf.sy(208)};
        if (mp_selected_room_idx >= 0 && mp_selected_room_idx < n_rooms) {
            const auto& pnames = rooms[mp_selected_room_idx].player_names;
            for (size_t i = 0; i < pnames.size() && i < 6; ++i) {
                font_small.draw_text(fb, tf.sx(328), tf.sy(117.0f + static_cast<float>(i) * 15.0f),
                                     pnames[i], col_hi, pclip, false);
            }
        }

        fb.draw_rect_outline(tf.sx(32), tf.sy(215), tf.sx(607) - 1, tf.sy(316) - 1, box_col, full);
        if (mp_session) {
            const auto& clog = mp_session->lobby_chat_log();
            const ClipRect cclip{tf.sx(34), tf.sy(216), tf.sx(605), tf.sy(315)};
            const size_t start_i = (clog.size() > 6) ? (clog.size() - 6) : 0;
            for (size_t i = start_i; i < clog.size(); ++i) {
                font_small.draw_text(fb, tf.sx(38), tf.sy(218.0f + static_cast<float>(i - start_i) * 15.0f),
                                     clog[i], col_hi, cclip, false);
            }
        }
        draw_uil_editbox(fb, tf, font_small, gd, 32, 322, 497, 22,
                         mp_lobby_chat_input, edit_focus == UiEditFocus::LobbyChat, now_ms, true);
        draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 535, 322, 72, 22,
                        "Send", umx, umy, mouse_down, true);

        draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 93,  371, 72, 22,
                        tr_or(gd, "Join", "Join"), umx, umy, mouse_down, true, false, n_rooms == 0, &rb4_dis_);
        draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 286, 371, 72, 22,
                        tr_or(gd, "Cancel", "Cancel"), umx, umy, mouse_down, true);
        draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 477, 371, 72, 22,
                        tr_or(gd, "New", "New"), umx, umy, mouse_down, true);
    } else if (screen == AppScreen::DirectIpMenu) {
        draw_title_backdrop(false);
        blit_ui_native(fb, tf, box2_, 216, 95, true);
        draw_uil_title_ul(fb, tf, font_small, 228, 112, 184, "DIRECT IP (UDP)", col_hi);

        font_small.draw_text(fb, tf.sx(236), tf.sy(130), "Player Name:", col_norm, full, false);
        draw_uil_editbox(fb, tf, font_small, gd, 236, 143, 168, 18,
                         player_name, edit_focus == UiEditFocus::SkirmishName, now_ms, true);

        font_small.draw_text(fb, tf.sx(236), tf.sy(165), "Address (IPv4/IPv6:Port):", col_norm, full, false);
        draw_uil_editbox(fb, tf, font_small, gd, 236, 178, 168, 18,
                         mp_direct_addr, edit_focus == UiEditFocus::DirectIpAddr, now_ms, true);

        font_small.draw_text(fb, tf.sx(236), tf.sy(200), "Password (optional):", col_norm, full, false);
        draw_uil_editbox(fb, tf, font_small, gd, 236, 213, 168, 18,
                         std::string(mp_room_password.size(), '*'),
                         edit_focus == UiEditFocus::RoomPassword, now_ms, true);

        draw_uil_button(fb, tf, font_small, gd, but_up_[2], but_dn_[2],
                        250, 242, 140, 20, "Host UDP Room", umx, umy, mouse_down);
        draw_uil_button(fb, tf, font_small, gd, but_up_[1], but_dn_[1],
                        250, 267, 140, 20, "Join Host IP", umx, umy, mouse_down);
        draw_uil_button(fb, tf, font_small, gd, but_up_[0], but_dn_[0],
                        250, 292, 140, 20, tr_or(gd, "Cancel", "Cancel"), umx, umy, mouse_down);
    } else if (screen == AppScreen::InetLogin) {
        // INetLog.uil on Box11.bmp (162, 167, 316, 170) + Relay Server host:port
        draw_title_backdrop(false);
        blit_ui_native(fb, tf, box11_.empty() ? box4_ : box11_, 162, 167, true);
        draw_uil_title_ul(fb, tf, font_small, 200, 185, 240,
                          tr_or(gd, "EnterUserAndPassword", "Enter User Name and Password"), col_hi);

        font_small.draw_text(fb, tf.sx(197), tf.sy(215), "Handle:", col_norm, full, false);
        draw_uil_editbox(fb, tf, font_small, gd, 197, 229, 115, 17,
                         player_name, edit_focus == UiEditFocus::InetHandle, now_ms, true);

        font_small.draw_text(fb, tf.sx(197), tf.sy(253), "Password:", col_norm, full, false);
        draw_uil_editbox(fb, tf, font_small, gd, 197, 267, 115, 17,
                         std::string(mp_inet_password.size(), '*'),
                         edit_focus == UiEditFocus::InetPassword, now_ms, true);

        font_small.draw_text(fb, tf.sx(324), tf.sy(229), "Relay Server:", col_norm, full, false);
        draw_uil_editbox(fb, tf, font_small, gd, 324, 245, 134, 18,
                         mp_relay_addr, edit_focus == UiEditFocus::InetRelayAddr, now_ms, true);

        draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 186, 296, 80, 20,
                        tr_or(gd, "Connect", "Connect"), umx, umy, mouse_down);
        draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 279, 296, 80, 20,
                        tr_or(gd, "Cancel", "Cancel"), umx, umy, mouse_down);
        draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 373, 296, 80, 20,
                        tr_or(gd, "Delete", "Clear"), umx, umy, mouse_down);
    } else if (screen == AppScreen::InetLobby || screen == AppScreen::InetHostModal ||
               screen == AppScreen::MpPasswordModal || screen == AppScreen::MpQuitChat) {
        // IntLobby.uil on WOLLOB.TGA + HostGame.uil / Private.uil / JoinGame.uil / quitChat.uil modals
        fb.clear(0);
        blit_ui_img(fb, tf, bg_wollob_.empty() ? bg_skirmish_ : bg_wollob_, 0, 0, 640, 400);
        if (!wol_logo_.empty()) blit_ui_native(fb, tf, wol_logo_, 606, 39, true);

        const float eff_mx = (screen == AppScreen::InetLobby) ? umx : -999.0f;
        const float eff_my = (screen == AppScreen::InetLobby) ? umy : -999.0f;
        const uint16_t box_col = ui_col(gd, "JBoxOutLine", kUiBoxOutline);

        font_small.draw_text(fb, tf.sx(18),  tf.sy(36), "LOBBY CHAT - " + mp_relay_addr, col_hi, full, false);
        font_small.draw_text(fb, tf.sx(388), tf.sy(56), tr_or(gd, "Games", "Games"), col_hi, full, false);

        fb.draw_rect_outline(tf.sx(15),  tf.sy(51),  tf.sx(380) - 1, tf.sy(325) - 1, box_col, full);
        fb.draw_rect_outline(tf.sx(385), tf.sy(71),  tf.sx(625) - 1, tf.sy(171) - 1, box_col, full);
        fb.draw_rect_outline(tf.sx(385), tf.sy(176), tf.sx(625) - 1, tf.sy(325) - 1, box_col, full);

        if (mp_session) {
            const auto& clog = mp_session->lobby_chat_log();
            const ClipRect cclip{tf.sx(17), tf.sy(53), tf.sx(378), tf.sy(323)};
            const size_t start_i = (clog.size() > 17) ? (clog.size() - 17) : 0;
            for (size_t i = start_i; i < clog.size(); ++i) {
                font_small.draw_text(fb, tf.sx(21), tf.sy(55.0f + static_cast<float>(i - start_i) * 15.0f),
                                     clog[i], col_hi, cclip, false);
            }

            const auto& rooms = mp_session->discovered_rooms();
            const int n_rooms = static_cast<int>(rooms.size());
            const ClipRect rclip{tf.sx(387), tf.sy(73), tf.sx(623), tf.sy(169)};
            for (int r = 0; r < 6 && r < n_rooms; ++r) {
                const auto& rm = rooms[r];
                const float ry = 74.0f + r * 15.0f;
                if (r == mp_selected_room_idx) {
                    fb.fill_rect(tf.sx(388), tf.sy(ry), tf.sx(622), tf.sy(ry + 14.0f), kUiDarkRed, rclip);
                }
                char rbuf[96];
                std::snprintf(rbuf, sizeof(rbuf), "%s (%u/%u)%s%s",
                              rm.room_name.c_str(), static_cast<unsigned>(rm.human_count),
                              static_cast<unsigned>(rm.max_players), rm.has_password ? " *" : "",
                              rm.in_progress ? " - in game" : "");
                font_small.draw_text(fb, tf.sx(391), tf.sy(ry + 1.0f), rbuf, rm.in_progress ? col_grey : kUiWhite, rclip, false);
            }

            const auto& users = mp_session->lobby_users();
            const ClipRect uclip{tf.sx(387), tf.sy(178), tf.sx(623), tf.sy(323)};
            for (size_t u = 0; u < users.size() && u < 9; ++u) {
                font_small.draw_text(fb, tf.sx(391), tf.sy(180.0f + static_cast<float>(u) * 15.0f),
                                     users[u], col_norm, uclip, false);
            }
        }

        draw_uil_editbox(fb, tf, font_small, gd, 23, 334, 519, 20,
                         mp_lobby_chat_input,
                         screen == AppScreen::InetLobby && edit_focus == UiEditFocus::LobbyChat, now_ms, true);
        draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 546, 332, 72, 22,
                        "Send", eff_mx, eff_my, mouse_down, true);

        const bool has_rooms = mp_session && !mp_session->discovered_rooms().empty();
        draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 94,  371, 72, 22,
                        tr_or(gd, "Join", "Join"), eff_mx, eff_my, mouse_down, true, false, !has_rooms, &rb4_dis_);
        draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 287, 371, 72, 22,
                        tr_or(gd, "Cancel", "Back"), eff_mx, eff_my, mouse_down, true);
        draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 478, 371, 72, 22,
                        tr_or(gd, "New", "New"), eff_mx, eff_my, mouse_down, true);

        if (screen == AppScreen::InetHostModal) {
            // HostGame.uil: BOX2(217,98) + Cup_up/Cup_dis(247,161) + MaxPlayers(251,193) + Private/Public/Cancel
            darken_all(fb);
            blit_ui_native(fb, tf, box2_, 217, 98, true);
            draw_uil_title_ul(fb, tf, font_small, 240, 120, 160, tr_or(gd, "HostingGame", "Hosting Game"), col_hi);

            const UiImage& cup = mp_tournament ? cup_up_ : cup_dn_;
            if (!cup.empty()) blit_ui_opaque(fb, tf, cup, 247, 154);
            font_small.draw_text(fb, tf.sx(278), tf.sy(160), tr_or(gd, "Tournament", "Tournament"), col_norm, full, false);

            font_small.draw_text(fb, tf.sx(240), tf.sy(182), "Max Players: " + std::to_string(mp_max_players), col_hi, full, false);
            draw_uil_valuebar(fb, tf, nullptr, scrbar_, scrsli_, 250, 198, 92, 12,
                              (std::clamp(mp_max_players, 2, kMaxMatchSides) - 2) / static_cast<float>(kMaxMatchSides - 2));

            draw_uil_button(fb, tf, font_small, gd, but_up_[0], but_dn_[0], 250, 223, 140, 20,
                            tr_or(gd, "Private", "Private"), umx, umy, mouse_down);
            draw_uil_button(fb, tf, font_small, gd, but_up_[1], but_dn_[1], 250, 248, 140, 20,
                            tr_or(gd, "Public", "Public"), umx, umy, mouse_down);
            draw_uil_button(fb, tf, font_small, gd, but_up_[2], but_dn_[2], 250, 298, 140, 20,
                            tr_or(gd, "Cancel", "Cancel"), umx, umy, mouse_down);
        } else if (screen == AppScreen::MpPasswordModal) {
            // Private.uil / JoinGame.uil: BOX4(199,148) + Enter Game Password + password(249,210,140,15) + Create/Join + Cancel
            darken_all(fb);
            blit_ui_native(fb, tf, box4_.empty() ? box1_ : box4_, 199, 148, true);
            draw_uil_title_ul(fb, tf, font_small, 210, 168, 220,
                              mp_password_for_host ? tr_or(gd, "Private", "Private Game") : "Enter Game Password", col_hi);
            draw_uil_editbox(fb, tf, font_small, gd, 249, 206, 140, 18,
                             std::string(mp_room_password.size(), '*'),
                             edit_focus == UiEditFocus::RoomPassword, now_ms, true);
            draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 234, 234, 80, 20,
                            mp_password_for_host ? "Create" : tr_or(gd, "Join", "Join"), umx, umy, mouse_down);
            draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 324, 234, 80, 20,
                            tr_or(gd, "Cancel", "Cancel"), umx, umy, mouse_down);
        } else if (screen == AppScreen::MpQuitChat) {
            // QuitChat.uil: BOX4(199,148) + LeaveWOL(220,172,200,20) + Yes(230,233,80,20) + Cancel(328,233,80,20)
            darken_all(fb);
            blit_ui_native(fb, tf, box4_.empty() ? box1_ : box4_, 199, 148, true);
            const auto lines = wrap_text_lines(
                font_small,
                tr_or(gd, "LeaveWOL", "Are you sure you want to leave the Online Server?"),
                200, 3);
            for (size_t i = 0; i < lines.size(); ++i) {
                font_small.draw_text_centered(fb, tf.sx(319), tf.sy(172.0f + static_cast<float>(i) * 15.0f),
                                              lines[i], col_hi, full, false);
            }
            draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 230, 233, 80, 20,
                            tr_or(gd, "ConfirmYes", "Yes"), umx, umy, mouse_down);
            draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 328, 233, 80, 20,
                            tr_or(gd, "Cancel", "Cancel"), umx, umy, mouse_down);
        }
    } else if (screen == AppScreen::MpHostSetup || screen == AppScreen::MpClientSetup) {
        // HostHTH.uil / HGameSes.uil & ClientMP.uil / CGameSes.uil — modern 2-column aligned grid:
        //   Left col  x=28..326 (w=298): Player Names + House(3) + Color(8) / Roster / 4 Sliders / Chat Log
        //   Right col x=340..612 (w=272): Map Title / Map List (or Client Summary) / 144x144 Map Preview + 5 Toggles
        const bool is_host_scr = (screen == AppScreen::MpHostSetup);
        const bool is_inet = mp_session && (mp_session->mode() == MpTransportMode::InternetRelay);
        fb.clear(0);
        if (is_inet && !bg_wolloby_.empty()) {
            blit_ui_img(fb, tf, bg_wolloby_, 0, 0, 640, 400);
        } else {
            blit_ui_img(fb, tf, bg_skirmish_, 0, 0, 640, 400);
            if (!is_host_scr && !woodcovl_.empty()) blit_ui_native(fb, tf, woodcovl_, 83, 362, true);
        }

        const uint16_t box_col = ui_col(gd, "JBoxOutLine", kUiBoxOutline);
        const std::string cur_map = mp_session ? mp_session->map_code()
                                               : (skirmish_maps.empty() ? "2PLAY1" : skirmish_maps[selected_skirmish_idx % skirmish_maps.size()]);
        const std::string map_desc = get_map_display_name(cur_map, gd);
        ensure_map_preview(cur_map, gd);

        // Player Roster ListBox: (28, 58, 298, 112) — House + Name + Status | Hnd | Start | Team
        font_small.draw_text(fb, tf.sx(30), tf.sy(41), tr_or(gd, "PlayerNames", "Player Names"), col_hi, full, false);
        fb.draw_rect_outline(tf.sx(28), tf.sy(58), tf.sx(326) - 1, tf.sy(170) - 1, box_col, full);
        preview_hover_spawn_ = nearest_preview_spawn(umx, umy);
        font_small.draw_text(fb, tf.sx(212), tf.sy(60), "Hnd", col_grey, full, false);
        font_small.draw_text(fb, tf.sx(249), tf.sy(60), "Start", col_grey, full, false);
        font_small.draw_text(fb, tf.sx(290), tf.sy(60), "Team", col_grey, full, false);
        auto start_txt = [&](int8_t sp) {
            return sp < 0 ? std::string("Rnd") : std::to_string(lobby_spawn_display_num(sp));
        };
        auto team_txt = [](uint8_t tm) { return tm == 0 ? std::string("-") : std::string(1, static_cast<char>('A' + tm - 1)); };

        const int loc_slot = mp_session ? static_cast<int>(mp_session->local_side() & 7u) : 0;
        if (mp_session) {
            const auto& sls = mp_session->slots();
            const ClipRect pclip{tf.sx(29), tf.sy(59), tf.sx(325), tf.sy(169)};
            const ClipRect nclip{tf.sx(29), tf.sy(59), tf.sx(207), tf.sy(169)};
            int row_y = static_cast<int>(kLobbyRowTop);
            for (int s = 0; s < 8 && row_y <= kLobbyRowLast; ++s) {
                if (!sls[s].occupied || sls[s].is_ai) continue;
                const bool row_sel = is_host_scr ? (s == mp_selected_player_slot && mp_selected_ai_row < 0) : (s == loc_slot);
                if (row_sel) {
                    fb.fill_rect(tf.sx(30), tf.sy(static_cast<float>(row_y)), tf.sx(324),
                                 tf.sy(static_cast<float>(row_y + kLobbyRowH - 1)), kUiDarkRed, pclip);
                }
                const int hid = sls[s].house % 3;
                if (!mp_icon_[hid].empty()) {
                    blit_ui_emblem_smooth(fb, mp_icon_[hid], tf.sx(32.0f), tf.sy(static_cast<float>(row_y)),
                                          tf.sw(11.0f), tf.sh(11.0f));
                }
                char nck[24];
                std::snprintf(nck, sizeof(nck), "NetColour%d", kNetSwatchToCol[sls[s].colour % kNetSwatchCount]);
                const uint16_t ncol = ui_col(gd, nck, col_hi);
                static constexpr const char* kHndPct[3] = {"75%", "100%", "125%"};
                const char* rdy = sls[s].is_host ? "[HOST]" : (sls[s].accepted ? "[OK]" : "[..]");
                char lbuf[96];
                std::snprintf(lbuf, sizeof(lbuf), "%s %s", sls[s].name.c_str(), rdy);
                font_small.draw_text(fb, tf.sx(47), tf.sy(static_cast<float>(row_y - 1)), lbuf, ncol, nclip, false);
                font_small.draw_text(fb, tf.sx(210), tf.sy(static_cast<float>(row_y - 1)),
                                     kHndPct[sls[s].handicap % 3], col_norm, pclip, false);
                font_small.draw_text(fb, tf.sx(256), tf.sy(static_cast<float>(row_y - 1)),
                                     start_txt(sls[s].spawn), col_hi, pclip, false);
                font_small.draw_text(fb, tf.sx(299), tf.sy(static_cast<float>(row_y - 1)),
                                     team_txt(sls[s].team), col_hi, pclip, false);
                row_y += static_cast<int>(kLobbyRowH);
            }
            for (int k = 0; k < mp_session->ai_players() && row_y <= kLobbyRowLast; ++k) {
                if (is_host_scr && k == mp_selected_ai_row) {
                    fb.fill_rect(tf.sx(30), tf.sy(static_cast<float>(row_y)), tf.sx(324),
                                 tf.sy(static_cast<float>(row_y + kLobbyRowH - 1)), kUiDarkRed, pclip);
                }
                const uint8_t ah = mp_session->ai_house(k);
                if (ah < 3u && !mp_icon_[ah].empty()) {
                    blit_ui_emblem_smooth(fb, mp_icon_[ah], tf.sx(32.0f), tf.sy(static_cast<float>(row_y)),
                                          tf.sw(11.0f), tf.sh(11.0f));
                } else {
                    font_small.draw_text(fb, tf.sx(35), tf.sy(static_cast<float>(row_y - 1)), "-", col_grey, pclip, false);
                }
                font_small.draw_text(fb, tf.sx(47), tf.sy(static_cast<float>(row_y - 1)),
                                     "Computer " + std::to_string(k + 1), kUiLGrey, nclip, false);
                font_small.draw_text(fb, tf.sx(219), tf.sy(static_cast<float>(row_y - 1)), "-", col_grey, pclip, false);
                font_small.draw_text(fb, tf.sx(256), tf.sy(static_cast<float>(row_y - 1)),
                                     start_txt(mp_session->ai_spawn(k)), col_hi, pclip, false);
                font_small.draw_text(fb, tf.sx(299), tf.sy(static_cast<float>(row_y - 1)),
                                     team_txt(mp_session->ai_team(k)), col_hi, pclip, false);
                row_y += static_cast<int>(kLobbyRowH);
            }
        }

        // Top House selector (Plan B: linked to selected row; crisp 1:1 23x23 MP_* crests, zero downscaling blur)
        const uint8_t loc_house = (mp_session && mp_session->slots()[loc_slot].occupied)
                                      ? (mp_session->slots()[loc_slot].house % 3u)
                                      : (selected_house % 3u);
        const uint8_t loc_col_sw = mp_session ? (mp_session->local_colour() % 8u)
                                              : static_cast<uint8_t>(std::clamp(skirmish_colour, 0, kNetSwatchCount - 1));
        bool house_editable = true;
        uint8_t active_house = loc_house;  // 0..2 or 0xFF (random AI)
        if (is_host_scr && mp_session) {
            if (mp_selected_ai_row >= 0 && mp_selected_ai_row < mp_session->ai_players()) {
                active_house = mp_session->ai_house(mp_selected_ai_row);
            } else if (mp_selected_player_slot > 0 && mp_selected_player_slot < 8 &&
                       mp_session->slots()[mp_selected_player_slot].occupied &&
                       !mp_session->slots()[mp_selected_player_slot].is_ai) {
                house_editable = false;
                active_house = mp_session->slots()[mp_selected_player_slot].house % 3u;
            } else {
                active_house = loc_house;
            }
        }
        const int side_order[3] = {0, 2, 1};
        for (int i = 0; i < 3; ++i) {
            const int h_id = side_order[i];
            const bool is_sel = (active_house == static_cast<uint8_t>(h_id));
            const float hx = 118.0f + i * 27.0f;
            if (!mp_icon_[h_id].empty()) {
                blit_mp_house_1to1(fb, tf, mp_icon_[h_id], hx, 32.0f, is_sel, !house_editable);
            }
            if (house_editable && is_sel) {
                fb.draw_rect_outline(tf.sx(hx - 1.0f), tf.sy(31.0f),
                                     tf.sx(hx + 24.0f) - 1, tf.sy(56.0f) - 1, col_hi, full);
            } else {
                fb.draw_rect_outline(tf.sx(hx - 1.0f), tf.sy(31.0f),
                                     tf.sx(hx + 24.0f) - 1, tf.sy(56.0f) - 1, box_col, full);
            }
        }

        // Local NetColour 8 swatches aligned to left column right edge (206..323)
        for (int i = 0; i < kNetSwatchCount; ++i) {
            const float cx = kLobbySwatchX + i * kLobbySwatchStep;
            const bool taken = mp_session && mp_session->is_colour_taken(static_cast<uint8_t>(i), loc_slot);
            char nck[24];
            std::snprintf(nck, sizeof(nck), "NetColour%d", kNetSwatchToCol[i]);
            uint16_t sc = rgb888_to_555(gd.get_ui_colour(nck, 0xFF6880A0u));
            if (taken) sc = static_cast<uint16_t>((sc & 0x7BDEu) >> 1);
            fb.fill_rect(tf.sx(cx), tf.sy(36), tf.sx(cx + kLobbySwatchW), tf.sy(52), sc, full);
            if (taken) {
                if (!cross_img_.empty()) {
                    blit_ui_subimg(fb, tf, cross_img_, 0, 0, cross_img_.width, cross_img_.height,
                                   cx + 1.0f, 38.0f, kLobbySwatchW - 2.0f, 12.0f, true);
                } else {
                    fb.draw_rect_outline(tf.sx(cx + 1), tf.sy(38), tf.sx(cx + kLobbySwatchW - 1) - 1, tf.sy(50) - 1, kUiLightRed, full);
                }
            } else if (loc_col_sw == static_cast<uint8_t>(i)) {
                fb.draw_rect_outline(tf.sx(cx), tf.sy(36), tf.sx(cx + kLobbySwatchW) - 1, tf.sy(52) - 1, kUiWhite, full);
            }
        }

        auto draw_map_preview_box = [&](float px0, float py0, float pw, float ph) {
            fb.fill_rect(tf.sx(px0), tf.sy(py0), tf.sx(px0 + pw), tf.sy(py0 + ph), rgb555(2, 2, 2), full);
            if (cached_preview_w_ > 0 && cached_preview_h_ > 0 && !cached_preview_px_.empty()) {
                const int max_dw = std::max(1, tf.sw(pw - 4.0f));
                const int max_dh = std::max(1, tf.sh(ph - 4.0f));
                int dw = max_dw;
                int dh = std::max(1, (max_dw * cached_preview_h_ + cached_preview_w_ / 2) / cached_preview_w_);
                if (dh > max_dh) {
                    dh = max_dh;
                    dw = std::max(1, (max_dh * cached_preview_w_ + cached_preview_h_ / 2) / cached_preview_h_);
                }
                const int dx0 = tf.sx(px0 + 2.0f) + (max_dw - dw) / 2;
                const int dy0 = tf.sy(py0 + 2.0f) + (max_dh - dh) / 2;
                uint16_t* dst = fb.pixels16();
                for (int y = 0; y < dh; ++y) {
                    const int py = dy0 + y;
                    if (py < 0 || py >= fb.height()) continue;
                    const int sy0 = (y * cached_preview_h_) / dh;
                    const int sy1 = std::max(sy0 + 1, std::min(cached_preview_h_, ((y + 1) * cached_preview_h_ + dh - 1) / dh));
                    uint16_t* drow = dst + static_cast<size_t>(py) * fb.width();
                    for (int x = 0; x < dw; ++x) {
                        const int px = dx0 + x;
                        if (px < 0 || px >= fb.width()) continue;
                        const int sx0 = (x * cached_preview_w_) / dw;
                        const int sx1 = std::max(sx0 + 1, std::min(cached_preview_w_, ((x + 1) * cached_preview_w_ + dw - 1) / dw));
                        int sr = 0, sg = 0, sb = 0, cnt = 0;
                        for (int sy = sy0; sy < sy1; ++sy) {
                            const uint16_t* srow = cached_preview_px_.data() + static_cast<size_t>(sy) * cached_preview_w_;
                            for (int sx = sx0; sx < sx1; ++sx) {
                                const uint16_t p = srow[sx];
                                sr += (p >> 10) & 31;
                                sg += (p >> 5) & 31;
                                sb += p & 31;
                                ++cnt;
                            }
                        }
                        if (cnt > 0) {
                            drow[px] = rgb555((sr + cnt / 2) / cnt, (sg + cnt / 2) / cnt, (sb + cnt / 2) / cnt);
                        }
                    }
                }
                // [modern MP lobby] Plan 1 square embedded-digit start markers (draw free first, occupied/hover on top)
                const auto marks = lobby_spawn_marks(gd);
                for (int pass = 0; pass < 2; ++pass) {
                    for (size_t i = 0; i < cached_preview_spawns_.size(); ++i) {
                        const bool occ_or_hov = (marks[i].state != 0 || static_cast<int>(i) == preview_hover_spawn_);
                        if ((pass == 0) == occ_or_hov) continue;
                        const auto& sp = cached_preview_spawns_[i];
                        draw_spawn_mark(fb, dx0 + (sp.first * dw) / cached_preview_w_, dy0 + (sp.second * dh) / cached_preview_h_, 1,
                                        marks[i].state, marks[i].focused, static_cast<int>(i) == preview_hover_spawn_,
                                        lobby_spawn_display_num(static_cast<int>(i)),
                                        dx0, dy0, dx0 + dw, dy0 + dh);
                    }
                }
            }
            fb.draw_rect_outline(tf.sx(px0), tf.sy(py0), tf.sx(px0 + pw) - 1, tf.sy(py0 + ph) - 1, box_col, full);
        };

        // Unified Map List Box for both Host and Client (Client sees the exact same list, read-only & auto-scrolled to cur_map)
        const ClipRect title_clip{tf.sx(340), tf.sy(32), tf.sx(614), tf.sy(56)};
        font_small.draw_text(fb, tf.sx(342), tf.sy(41), map_desc, col_hi, title_clip, false);
        fb.draw_rect_outline(tf.sx(340), tf.sy(58), tf.sx(612) - 1, tf.sy(170) - 1, box_col, full);
        {
            const int total_maps = static_cast<int>(skirmish_maps.size());
            const int vis_rows = 7;
            const int max_mscroll = std::max(0, total_maps - vis_rows);
            int mscroll = std::clamp(skirmish_map_scroll, 0, max_mscroll);
            if (!is_host_scr) {
                for (int idx = 0; idx < total_maps; ++idx) {
                    if (skirmish_maps[idx] == cur_map) {
                        mscroll = std::clamp(idx - vis_rows / 2, 0, max_mscroll);
                        break;
                    }
                }
            }
            const ClipRect mclip{tf.sx(341), tf.sy(59), tf.sx(594), tf.sy(169)};
            for (int r = 0; r < vis_rows && mscroll + r < total_maps; ++r) {
                const int idx = mscroll + r;
                const float ry = 60.0f + r * 15.0f;
                if (skirmish_maps[idx] == cur_map) {
                    fb.fill_rect(tf.sx(342), tf.sy(ry), tf.sx(593), tf.sy(ry + 14.0f), kUiDarkRed, mclip);
                }
                const std::string mlabel = get_map_display_name(skirmish_maps[idx], gd);
                font_small.draw_text(fb, tf.sx(346), tf.sy(ry + 1.0f), mlabel, kUiWhite, mclip, false);
            }
            draw_uil_scrollbar(fb, tf, uparrow_, dnarrow_, wslider_, 595, 58, 112, mscroll, max_mscroll, vis_rows);
        }

        // [modern MP lobby] 144x144 map preview aligned to right column left edge & chat box bottom
        draw_map_preview_box(340.0f, 176.0f, 144.0f, 144.0f);

        const int u_cnt  = mp_session ? mp_session->unit_count()    : skirmish_unit_count;
        const int t_lvl  = mp_session ? mp_session->tech_level()    : skirmish_tech_level;
        const int s_cred = mp_session ? mp_session->start_credits() : skirmish_credits;
        const int ai_cnt = mp_session ? mp_session->ai_players()    : skirmish_ai_count;
        const bool cr_on = mp_session ? mp_session->crates_enabled(): skirmish_crates;
        const int wm_lvl = mp_session ? mp_session->worms_level()   : skirmish_worms;
        const bool mp_mod_ai = mp_session ? mp_session->use_modern_ai() : skirmish_modern_ai;
        const int mp_ai_diff = std::clamp(mp_session ? mp_session->ai_difficulty() : selected_difficulty, 0, 2);
        const int humans = mp_session ? std::max(1, mp_session->connected_human_count()) : 1;
        const int max_mp_ai = std::clamp(max_players_for_map(cur_map) - humans, 0, kMaxMatchSides - 1);

        font_small.draw_text(fb, tf.sx(30), tf.sy(178), tr_or(gd, "UnitCount", "Unit Count"), col_hi, full, false);
        draw_uil_valuebar(fb, tf, &font_small, scrbar_, scrsli_, 152, 178, 92, 12, u_cnt / 10.0f, std::to_string(u_cnt));

        font_small.draw_text(fb, tf.sx(30), tf.sy(194), tr_or(gd, "TechLevel", "Tech Level"), col_hi, full, false);
        draw_uil_valuebar(fb, tf, &font_small, scrbar_, scrsli_, 152, 194, 92, 12, (t_lvl - 1) / 6.0f, std::to_string(t_lvl));

        font_small.draw_text(fb, tf.sx(30), tf.sy(210), tr_or(gd, "Credits", "Credits"), col_hi, full, false);
        draw_uil_valuebar(fb, tf, &font_small, scrbar_, scrsli_, 152, 210, 92, 12,
                          (std::clamp(s_cred, 2500, 7000) - 2500) / 4500.0f, std::to_string(s_cred));

        font_small.draw_text(fb, tf.sx(30), tf.sy(226), tr_or(gd, "AIPlayers", "AI Players"), col_hi, full, false);
        draw_uil_valuebar(fb, tf, &font_small, scrbar_, scrsli_, 152, 226, 92, 12,
                          (max_mp_ai <= 0) ? 0.0f : std::clamp(static_cast<float>(ai_cnt) / max_mp_ai, 0.0f, 1.0f),
                          std::to_string(ai_cnt));

        // 5 right-side toggles evenly distributed across map preview height (y=176..320); identical appearance on Host & Client
        const ClipRect tog_clip{tf.sx(490), tf.sy(174), tf.sx(616), tf.sy(322)};

        blit_ui_opaque(fb, tf, cr_on ? bicon_up_ : bicon_dn_, 492, 179);
        font_small.draw_text(fb, tf.sx(518), tf.sy(182),
                             cr_on ? tr_or(gd, "CratesOn", "Crates on") : tr_or(gd, "CratesOff", "Crates off"),
                             col_norm, tog_clip, false);

        const int wi = std::clamp(wm_lvl, 0, 3);
        blit_ui_opaque(fb, tf, wicon_[wi], 492, 208);
        const char* wkeys[4] = {"WormsOff", "WormsLow", "WormsMedium", "WormsHigh"};
        font_small.draw_text(fb, tf.sx(518), tf.sy(211), tr_or(gd, wkeys[wi], wkeys[wi]), col_norm, tog_clip, false);

        // [modern MP] Builtin AI engine toggle (Classic AI blue eye <-> Modern AI crimson eye)
        blit_ui_opaque(fb, tf, mp_mod_ai ? modern_ai_icon_on_ : modern_ai_icon_off_, 492, 237);
        font_small.draw_text(fb, tf.sx(518), tf.sy(240), mp_mod_ai ? "Modern AI" : "Classic AI", col_norm, tog_clip, false);

        // [modern MP] AI difficulty progressive 3-state icon toggle
        blit_ui_opaque(fb, tf, ai_diff_icon_[mp_ai_diff], 492, 266);
        const char* dlbls[3] = {"AI Easy", "AI Normal", "AI Hard"};
        font_small.draw_text(fb, tf.sx(518), tf.sy(269), dlbls[mp_ai_diff], col_norm, tog_clip, false);

        // [modern MP] Route-A local LLM Bridge toggle (always editable by local player for own side)
        blit_ui_opaque(fb, tf, mp_local_llm_bridge ? ai_icon_on_ : ai_icon_off_, 492, 295);
        font_small.draw_text(fb, tf.sx(518), tf.sy(298),
                             mp_local_llm_bridge ? "LLM on" : "LLM off", col_norm, tog_clip, false);

        // [modern MP lobby] chat log aligned with player list (28..326, 246..320)
        fb.draw_rect_outline(tf.sx(28), tf.sy(246), tf.sx(326) - 1, tf.sy(320) - 1, box_col, full);
        if (mp_session) {
            const ClipRect cclip{tf.sx(30), tf.sy(247), tf.sx(324), tf.sy(319)};
            const auto vis = wrap_chat_lines(font_small, mp_session->lobby_chat_log(), tf.sx(322) - tf.sx(34));
            const size_t start_i = (vis.size() > 4) ? (vis.size() - 4) : 0;
            for (size_t i = start_i; i < vis.size(); ++i) {
                font_small.draw_text(fb, tf.sx(34), tf.sy(250.0f + static_cast<float>(i - start_i) * 16.0f),
                                     vis[i], col_hi, cclip, false);
            }
        }
        // input + Send: one full-width row aligned with left/right columns (28..612)
        draw_uil_editbox(fb, tf, font_small, gd, 28, 326, 506, 22,
                         mp_lobby_chat_input, edit_focus == UiEditFocus::LobbyChat, now_ms, true);
        draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 540, 326, 72, 22,
                        "Send", umx, umy, mouse_down, true);

        if (is_host_scr) {
            const bool can_kick = mp_selected_player_slot > 0 && mp_selected_ai_row < 0 && mp_session &&
                                  mp_session->slots()[mp_selected_player_slot % 8].occupied;
            const bool can_start = mp_session ? mp_session->can_host_start() : true;
            draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 93,  371, 72, 22,
                            tr_or(gd, "Reject", "Reject"), umx, umy, mouse_down, true, false, !can_kick, &rb4_dis_);
            draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 286, 371, 72, 22,
                            tr_or(gd, "Cancel", "Cancel"), umx, umy, mouse_down, true);
            draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 477, 371, 72, 22,
                            tr_or(gd, "Continue", "Start"), umx, umy, mouse_down, true, false, !can_start, &rb4_dis_);
        } else {
            const bool is_acc = mp_session && mp_session->slots()[mp_session->local_side() & 7].accepted;
            draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 286, 371, 72, 22,
                            tr_or(gd, "Cancel", "Cancel"), umx, umy, mouse_down, true);
            draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 477, 371, 72, 22,
                            is_acc ? "Accepted" : tr_or(gd, "Accept", "Accept"),
                            umx, umy, mouse_down, true, is_acc);
        }
    } else if (screen == AppScreen::MpConnecting) {
        // WaitHost.uil / foundMP.uil on BOX4(200,140)
        fb.clear(0);
        blit_ui_native(fb, tf, box4_.empty() ? box1_ : box4_, 200, 140, true);
        const int tot_h = mp_session ? std::max(1, mp_session->connected_human_count()) : 1;
        const int rdy_h = mp_session ? mp_session->ready_human_count() : 0;
        if (mp_session && mp_session->stage() == MpSessionStage::JoiningLobby) {
            font_small.draw_text_centered(fb, tf.sx(320), tf.sy(175),
                                          tr_or(gd, "WaitingForHost", "Waiting for response from host..."), col_hi, full, false);
        } else {
            char c1[64], c2[64];
            std::snprintf(c1, sizeof(c1), "Connecting %d players", tot_h);
            std::snprintf(c2, sizeof(c2), "Ready: %d / %d peers synced", rdy_h, tot_h);
            font_small.draw_text_centered(fb, tf.sx(320), tf.sy(168), c1, col_hi, full, false);
            font_small.draw_text_centered(fb, tf.sx(320), tf.sy(190), c2, col_norm, full, false);
        }
        draw_uil_button(fb, tf, font_small, gd,
                        but6_up_.empty() ? but_up_[0] : but6_up_,
                        but6_dn_.empty() ? but_dn_[0] : but6_dn_,
                        250, 225, 140, 20, tr_or(gd, "Cancel", "Cancel"), umx, umy, mouse_down);
    } else if (screen == AppScreen::DisplayOptions) {
        // Setting.uil: BOX1(220,150) + GAME OPTIONS + crisp opaque TICK.BMP / CROSS.BMP checkboxes + Done
        if (in_game_overlay) {
            darken_all(fb);
        } else {
            draw_title_backdrop(false);
        }
        blit_ui_native(fb, tf, box1_, 220, 150, true);
        draw_uil_title_ul(fb, tf, font_small, 250, 159, 140, tr_or(gd, "TitleGameOptions", "GAME OPTIONS"), col_hi);

        const int cfg_w = (configured_res_w >= 640) ? configured_res_w : w;
        const int cfg_h = (configured_res_h >= 400) ? configured_res_h : h;
        struct ResItem { const char* label; bool checked; };
        const ResItem items[8] = {
            {"640 x 400",          cfg_w == 640 && cfg_h == 400},
            {"1024 x 640",         cfg_w == 1024 && cfg_h == 640},
            {"1280 x 720",         cfg_w == 1280 && cfg_h == 720},
            {"1280 x 800",         cfg_w == 1280 && cfg_h == 800},
            {"1440 x 900",         cfg_w == 1440 && cfg_h == 900},
            {"1600 x 900",         cfg_w == 1600 && cfg_h == 900},
            {"Fullscreen",         is_fullscreen},
            {"Left-Click Orders",  settings.classic_left_click},
        };
        for (int i = 0; i < 8; ++i) {
            const float cy = 176.0f + i * 17.0f;
            const UiImage& chk = items[i].checked ? tick_img_ : cross_img_;
            if (!chk.empty()) {
                blit_ui_opaque(fb, tf, chk, 248, cy);
            } else {
                fb.draw_rect_outline(tf.sx(248), tf.sy(cy), tf.sx(264) - 1, tf.sy(cy + 16) - 1, kUiBoxOutline, full);
            }
            font_small.draw_text(fb, tf.sx(269), tf.sy(cy + 2), items[i].label,
                                 items[i].checked ? col_hi : col_norm, full, false);
        }

        draw_uil_button(fb, tf, font_small, gd, but_up_[0], but_dn_[0], 250, 319, 140, 20,
                        tr_or(gd, "Done", "Done"), umx, umy, mouse_down);
    } else if (screen == AppScreen::DifficultySelect) {
        // Skill.uil + 0x48adc0.c:35 (checked -> DIFF2_UP.TGA, unchecked -> DIFF2_DN.TGA)
        // skill2.uil (DIFFICULTY2, from loadmis.uil) is the same dialog over the mission page.
        if (difficulty_from_loadmis && !bg_back_.empty()) {
            fb.clear(0);
            blit_ui_img(fb, tf, bg_back_, 0, 0, 640, 400);
        } else {
            draw_title_backdrop(true);
            draw_main_menu_buttons(-999, -999, false);
        }
        darken_all(fb);
        blit_ui_native(fb, tf, box4_.empty() ? box1_ : box4_, 199, 148, true);
        draw_uil_title_ul(fb, tf, font_small, 216, 173, 206, tr_or(gd, "EnterDifficulty", "Enter Difficulty Level"), col_hi);

        const char* keys[3] = {"Easy", "Normal", "Hard"};
        const float xs[3] = {241.0f, 298.0f, 355.0f};
        for (int i = 0; i < 3; ++i) {
            const bool sel = (selected_difficulty == i);
            const UiImage& dimg = sel ? diff2_up_ : diff2_dn_;
            if (!dimg.empty()) blit_ui_opaque(fb, tf, dimg, xs[i], 198);
            font_small.draw_text_centered(fb, tf.sx(xs[i] + 20.0f), tf.sy(199),
                                          tr_or(gd, keys[i], keys[i]),
                                          sel ? col_hi : col_norm, full, false);
        }

        draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 234, 233, 80, 20,
                        tr_or(gd, "OK", "OK"), umx, umy, mouse_down);
        draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 324, 233, 80, 20,
                        tr_or(gd, "Cancel", "Cancel"), umx, umy, mouse_down);
    } else if (screen == AppScreen::HouseSelect) {
        // HouseSel.uil: HOUSE_SE.TGA + ATBUTT(61,287), ORBUTT(278,287), HKBUTT(490,287), CABUTT(296,347)
        fb.clear(0);
        blit_ui_img(fb, tf, bg_house_, 0, 0, 640, 400);
        font_small.draw_text_centered(fb, tf.sx(320), tf.sy(55),
                                      tr_or(gd, "TitleSelectHouse", "SELECT YOUR HOUSE"), col_grey, full, false);

        const bool hov_at = in_ui_rect(umx, umy, 61, 287, 84, 60);
        const bool hov_or = in_ui_rect(umx, umy, 278, 287, 84, 60);
        const bool hov_hk = in_ui_rect(umx, umy, 490, 287, 84, 60);
        const bool hov_ca = in_ui_rect(umx, umy, 296, 347, 48, 39);

        blit_ui_native(fb, tf, at_butt_, 61, 287, true);
        blit_ui_native(fb, tf, or_butt_, 278, 287, true);
        blit_ui_native(fb, tf, hk_butt_, 490, 287, true);
        blit_ui_native(fb, tf, ca_butt_, 296, 347, true);

        font_small.draw_text_centered(fb, tf.sx(103), tf.sy(312), tr_or(gd, "Atreides", "Atreides"),   hov_at ? kUiWhite : col_grey, full, false);
        font_small.draw_text_centered(fb, tf.sx(320), tf.sy(312), tr_or(gd, "Ordos", "Ordos"),         hov_or ? kUiWhite : col_grey, full, false);
        font_small.draw_text_centered(fb, tf.sx(532), tf.sy(312), tr_or(gd, "Harkonnen", "Harkonnen"), hov_hk ? kUiWhite : col_grey, full, false);
        font_small.draw_text_centered(fb, tf.sx(320), tf.sy(362), tr_or(gd, "Cancel", "Cancel"),       hov_ca ? kUiWhite : col_grey, full, false);

        // Gruntmods HouseSel.uil BUTTON RiseOfMercenaries at (440, 37, 200, 25) -> RiseOfMercs.uil
        const bool hov_merc = in_ui_rect(umx, umy, 440, 37, 190, 24);
        const bool dn_merc = hov_merc && mouse_down;
        const UiImage& m_btn = (dn_merc && !but_dn_[0].empty()) ? but_dn_[0] : but_up_[0];
        if (!m_btn.empty()) {
            blit_ui_img(fb, tf, m_btn, 440, 37, 190, 22, true);
        } else {
            fb.fill_rect(tf.sx(440), tf.sy(37), tf.sx(630), tf.sy(59), dn_merc ? kUiDarkRed : kUiRed, full);
        }
        font_small.draw_text_centered(fb, tf.sx(535), tf.sy(42 + (dn_merc ? 1 : 0)),
                                      tr_or(gd, "TitleMerc", "Rise of the Mercenaries"),
                                      hov_merc ? col_hi : ui_col(gd, "ButtonUpColour", kUiBtnUp), full, false);
    } else if (screen == AppScreen::MercenaryMenu) {
        // Gruntmods RiseOfMercs.uil + MMis1.uil + MMis2.uil
        fb.clear(0);
        const UiImage& mbg = (merc_page == 0 && !bg_pictbook2_.empty()) ? bg_pictbook2_
                           : (!bg_pictbook_.empty() ? bg_pictbook_ : bg_title_);
        blit_ui_img(fb, tf, mbg, 0, 0, 640, 400);
        if (merc_page == 0) {
            const std::string body = tr_or(gd, "RiseOfMercBrief",
                "Play as the Mercenaries across three custom Arrakis tactical operations.");
            const auto lines = wrap_text_lines(font_small, body, 465, 10);
            for (size_t i = 0; i < lines.size(); ++i) {
                font_small.draw_text(fb, tf.sx(88), tf.sy(160.0f + static_cast<float>(i) * 15.0f),
                                     lines[i], col_norm, full, false);
            }
            draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 84, 348, 72, 22,
                            tr_or(gd, "m1v1menub", "Mission 1"), umx, umy, mouse_down, true);
            draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 288, 348, 72, 22,
                            tr_or(gd, "m2v1menub", "Mission 2"), umx, umy, mouse_down, true);
            draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 488, 348, 72, 22,
                            tr_or(gd, "m3v1menub", "Mission 3"), umx, umy, mouse_down, true);
            draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 40, 15, 72, 22,
                            tr_or(gd, "Cancel", "Cancel"), umx, umy, mouse_down, true);
        } else {
            const char* bkey = (merc_page == 1) ? "m1v1brief" : "m2v1brief";
            const std::string body = tr_or(gd, bkey, "Mercenary Tactical Briefing");
            const auto lines = wrap_text_lines(font_small, body, 465, 16);
            for (size_t i = 0; i < lines.size(); ++i) {
                font_small.draw_text(fb, tf.sx(88), tf.sy(50.0f + static_cast<float>(i) * 15.0f),
                                     lines[i], col_norm, full, false);
            }
            draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 488, 348, 72, 22,
                            tr_or(gd, "Continue", "Continue"), umx, umy, mouse_down, true);
            draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 40, 15, 72, 22,
                            tr_or(gd, "Cancel", "Cancel"), umx, umy, mouse_down, true);
        }
    } else if (screen == AppScreen::MissionSelect || screen == AppScreen::SurvivalSelect) {
        // Gruntmods loadmis.uil + survival.uil
        fb.clear(0);
        if (screen == AppScreen::MissionSelect) {
            if (!bg_back_.empty() && bg_back_.width >= 320) {
                blit_ui_img(fb, tf, bg_back_, 0, 0, 640, 400);
            } else {
                blit_ui_img(fb, tf, bg_title_, 0, 0, 640, 400);
                darken_all(fb);
            }
            // loadmis.uil: BUTTON Survival 25,13 and BUTTON Difficulty 516,13, RBut3 (100x20), Yellow text;
            // Difficulty -> JumpToMenu DIFFICULTY2 (skill2.uil)
            draw_uil_button(fb, tf, font_small, gd, rbut3_up_.empty() ? rbut4_up_ : rbut3_up_,
                            rbut3_dn_.empty() ? rbut4_dn_ : rbut3_dn_, 25, 13, 100, 20,
                            tr_or(gd, "Survival", "Survival"), umx, umy, mouse_down, true);
            draw_uil_button(fb, tf, font_small, gd, rbut3_up_.empty() ? rbut4_up_ : rbut3_up_,
                            rbut3_dn_.empty() ? rbut4_dn_ : rbut3_dn_, 516, 13, 100, 20,
                            tr_or(gd, "Difficulty", "Difficulty"), umx, umy, mouse_down, true);
            font_small.draw_text_centered(fb, tf.sx(320), tf.sy(30),
                                          tr_or(gd, "SelectGameToPlay", "Select Mission to Play"), col_hi, full, false);

            // 3 columns: Atreides (20, 120), Ordos (230, 330), Harkonnen (440, 540), rows y = 50 + (m-1)*30
            const uint8_t col_houses[3] = {0, 2, 1};
            const char col_chars[3] = {'A', 'O', 'H'};
            const float col_x0[3] = {20.0f, 230.0f, 440.0f};
            for (int c = 0; c < 3; ++c) {
                const uint8_t hid = col_houses[c];
                for (int m = 1; m <= 9; ++m) {
                    const float ry = 50.0f + (m - 1) * 30.0f;
                    char k1[24], fb1[16];
                    std::snprintf(k1, sizeof(k1), "%cMission%dV1", col_chars[c], m);
                    std::snprintf(fb1, sizeof(fb1), "%c%dV1", col_chars[c], m);
                    draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, col_x0[c], ry, 80, 20,
                                    tr_or(gd, k1, fb1), umx, umy, mouse_down);

                    char k2[24], fb2[16];
                    std::snprintf(k2, sizeof(k2), "%cMission%dV2", col_chars[c], m);
                    std::snprintf(fb2, sizeof(fb2), "%c%dV2", col_chars[c], m);
                    const bool v2_ok = has_v2_variant(hid, m);
                    // loadmis.uil gives the slots without a v2 mission (missions 4, 5, 7, 8; Ordos 4 excepted)
                    // their own Butn8 graphic; they stay unclickable here (user decision)
                    const bool n8 = (m == 4 || m == 5 || m == 7 || m == 8) && !(c == 1 && m == 4) && !butn8_up_.empty();
                    if (n8) {
                        draw_uil_button(fb, tf, font_small, gd, butn8_up_, butn8_up_, col_x0[c] + 100.0f, ry, 80, 20,
                                        tr_or(gd, k2, fb2), -999.0f, -999.0f, false);
                    } else {
                        draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, col_x0[c] + 100.0f, ry, 80, 20,
                                        tr_or(gd, k2, fb2), umx, umy, mouse_down, false, false, !v2_ok);
                    }
                }
            }
            // loadmis.uil BUTTON atmis 40,320 (but1), odmis 250,320 / hkmis 460,320 (butn1): LoadMission test
            draw_uil_button(fb, tf, font_small, gd, but_up_[0], but_dn_[0], 40, 320, 140, 20,
                            tr_or(gd, "AtreidesTestMission", "Atreides Test Mission"), umx, umy, mouse_down);
            draw_uil_button(fb, tf, font_small, gd, butn1_up_.empty() ? but_up_[0] : butn1_up_,
                            butn1_dn_.empty() ? but_dn_[0] : butn1_dn_, 250, 320, 140, 20,
                            tr_or(gd, "OrdosTestMission", "Ordos Test Mission"), umx, umy, mouse_down);
            draw_uil_button(fb, tf, font_small, gd, butn1_up_.empty() ? but_up_[0] : butn1_up_,
                            butn1_dn_.empty() ? but_dn_[0] : butn1_dn_, 460, 320, 140, 20,
                            tr_or(gd, "HarkonnenTestMission", "Harkonnen Test Mission"), umx, umy, mouse_down);
            draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 37, 366, 72, 22,
                            tr_or(gd, "Cancel", "Cancel"), umx, umy, mouse_down, true);
        } else {
            font_small.draw_text(fb, tf.sx(20), tf.sy(30),
                                 tr_or(gd, "TitleMercenary", "Mercenary Survival"), col_hi, full, false);
            draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 20, 60, 80, 20,
                            tr_or(gd, "SurvivalMap1", "Survival 1"), umx, umy, mouse_down);
            const char* diff_lbls[3] = {"Easy", "Normal", "Hard"};
            draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 530, 15, 80, 20,
                            tr_or(gd, diff_lbls[selected_difficulty % 3], diff_lbls[selected_difficulty % 3]),
                            umx, umy, mouse_down);
            const std::string sbrief = tr_or(gd, "SurvivalBrief", "Hold out against waves of attackers on Arrakis.");
            const auto lines = wrap_text_lines(font_small, sbrief, 465, 4);
            for (size_t i = 0; i < lines.size(); ++i) {
                font_small.draw_text(fb, tf.sx(88), tf.sy(306.0f + static_cast<float>(i) * 15.0f),
                                     lines[i], col_norm, full, false);
            }
            draw_uil_button(fb, tf, font_small, gd, but_up_[0], but_dn_[0], 250, 365, 140, 20,
                            tr_or(gd, "Cancel", "Cancel"), umx, umy, mouse_down);
        }
    } else if (screen == AppScreen::HouseAccept) {
        // PlayAT.uil / playHK.uil / playOD.uil: AACCT/HACCT/OACCT.TGA + WantToBe* + ConfirmYes / ConfirmNo
        fb.clear(0);
        const int h_id = std::clamp<int>(selected_house, 0, 2);
        blit_ui_img(fb, tf, bg_house_accept_[h_id].empty() ? bg_house_ : bg_house_accept_[h_id], 0, 0, 640, 400);
        const char* want_key = (h_id == 1) ? "WantToBeHarkonnen" : (h_id == 2) ? "WantToBeOrdos" : "WantToBeAtreides";
        font_small.draw_text_centered(fb, tf.sx(320), tf.sy(27), tr_or(gd, want_key, "Do you want to play this House?"),
                                      col_grey, full, false);

        const float yes_x = (h_id == 1) ? 231.0f : (h_id == 2) ? 232.0f : 239.0f;
        const float no_x  = (h_id == 1) ? 350.0f : (h_id == 2) ? 351.0f : 359.0f;
        const float btn_y = (h_id == 2) ? 343.0f : 340.0f;
        const bool hov_y = in_ui_rect(umx, umy, yes_x, btn_y, 45, 20);
        const bool hov_n = in_ui_rect(umx, umy, no_x,  btn_y, 45, 20);
        font_small.draw_text_centered(fb, tf.sx(yes_x + 22.5f), tf.sy(btn_y + 4.0f),
                                      tr_or(gd, "ConfirmYes", "Yes"), hov_y ? kUiWhite : col_grey, full, false);
        font_small.draw_text_centered(fb, tf.sx(no_x + 22.5f),  tf.sy(btn_y + 4.0f),
                                      tr_or(gd, "ConfirmNo", "No"),   hov_n ? kUiWhite : col_grey, full, false);
    } else if (screen == AppScreen::CampaignMap || screen == AppScreen::ConfirmQuitCampaign) {
        // Globe.uil + 0x42bc60 + 0x42c6b0 + 0x42c40b + 0x42cd37:
        // Records[0..M-2] static, Record[M-1] sequential per-region 32-step alpha crossfade synced with Mentat speech,
        // underlying territory preserved under attack daggers, and MOUSE.R16[2] cursor on attack region hover
        if (screen == AppScreen::CampaignMap) {
            step_globe_sequence(now_ms, gd, audio);
        }
        fb.clear(0);
        blit_ui_img(fb, tf, bg_map_, 0, 0, 640, 400);

        const int h_id = std::clamp<int>(selected_house, 0, 2);
        const int m_num = std::clamp(selected_mission_num, 1, 9);

        std::array<int, 27> base_owner{}, delta_owner{};
        std::array<int, 3> fade_order{};
        std::array<std::string, 3> phase_voices{};
        std::array<std::vector<int>, 3> phase_regs{};
        compute_globe_records(campaign_uib, h_id, m_num, base_owner, delta_owner, fade_order, phase_voices, phase_regs);

        int atk_r1 = 0, atk_r2 = 0;
        int d1_x = 0, d1_y = 0, d2_x = 0, d2_y = 0;
        if (campaign_uib.size() >= 30 * 0x104) {
            const size_t cur_off = static_cast<size_t>(m_num + h_id * 10) * 0x104;
            atk_r1 = campaign_uib[cur_off + 0];
            atk_r2 = campaign_uib[cur_off + 1];
            std::memcpy(&d1_x, campaign_uib.data() + cur_off + 0x14, 4);
            std::memcpy(&d1_y, campaign_uib.data() + cur_off + 0x18, 4);
            std::memcpy(&d2_x, campaign_uib.data() + cur_off + 0x1c, 4);
            std::memcpy(&d2_y, campaign_uib.data() + cur_off + 0x20, 4);
        }

        const bool anim_done = (globe_phase_ >= 3);
        for (int r = 0; r < 27; ++r) {
            const int bow = base_owner[r];
            const int dow = delta_owner[r];
            int phase_of_dow = 3;
            int sub_idx = 0;
            if (dow >= 0 && dow < 3) {
                for (int p = 0; p < 3; ++p) {
                    if (fade_order[p] == dow) {
                        phase_of_dow = p;
                        for (size_t si = 0; si < phase_regs[p].size(); ++si) {
                            if (phase_regs[p][si] == r) { sub_idx = static_cast<int>(si); break; }
                        }
                        break;
                    }
                }
            }
            const float rx = static_cast<float>(kGlobeRegions[r].rx);
            const float ry = static_cast<float>(kGlobeRegions[r].ry);
            if (dow >= 0 && dow < 3 &&
                (anim_done || phase_of_dow < globe_phase_ ||
                 (phase_of_dow == globe_phase_ && sub_idx < globe_reg_subidx_))) {
                if (!globe_regions_[dow][r].empty()) blit_ui_native(fb, tf, globe_regions_[dow][r], rx, ry, true);
            } else if (dow >= 0 && dow < 3 && phase_of_dow == globe_phase_ && sub_idx == globe_reg_subidx_) {
                const UiImage* bimg = (bow >= 0 && bow < 3) ? &globe_regions_[bow][r] : nullptr;
                blit_ui_region_alpha(fb, tf, bimg, globe_regions_[dow][r], rx, ry, globe_fade_step_);
            } else if (bow >= 0 && bow < 3) {
                if (!globe_regions_[bow][r].empty()) blit_ui_native(fb, tf, globe_regions_[bow][r], rx, ry, true);
            }
        }

        if (anim_done) {
            const auto& pt_strip = globe_point_[h_id];
            const int nf_pt = (!pt_strip.empty() && pt_strip.width >= 72) ? (pt_strip.width / 72) : 1;
            const int pt_frame = static_cast<int>((now_ms / 70u) % static_cast<uint64_t>(std::max(1, nf_pt)));

            // 0x42cf10 & 0x42d020: polygon-only hit-test (NEVER dagger bbox when polygon exists)
            auto is_region_hovered = [&](int reg_id) -> bool {
                if (screen != AppScreen::CampaignMap || reg_id < 1 || reg_id > 27) return false;
                const auto& rc = kGlobeRegions[reg_id - 1];
                const auto& rimg = globe_regions_[h_id][reg_id - 1];
                if (rimg.empty()) {
                    return in_ui_rect(umx, umy, static_cast<float>(rc.dx), static_cast<float>(rc.dy), 72, 70);
                }
                const int lx = static_cast<int>(umx) - rc.rx;
                const int ly = static_cast<int>(umy) - rc.ry;
                return !rimg.is_transparent_at(lx, ly, true);
            };

            const bool has_v2 = (atk_r2 >= 1 && atk_r2 <= 27 && has_v2_variant(selected_house, m_num));
            // 0x42c40b:29-30: hovering a valid attack region selects MOUSE.R16 cursor frame 2 (no polygon recolor)
            globe_hover_attack_ = is_region_hovered(atk_r1) || (has_v2 && is_region_hovered(atk_r2));

            auto draw_attack_dagger = [&](int reg_id, int ov_x, int ov_y) {
                if (reg_id < 1 || reg_id > 27 || pt_strip.empty()) return;
                const auto& rc = kGlobeRegions[reg_id - 1];
                const float px = static_cast<float>((ov_x == 0 && ov_y == 0) ? rc.dx : ov_x);
                const float py = static_cast<float>((ov_x == 0 && ov_y == 0) ? rc.dy : ov_y);
                blit_ui_subimg(fb, tf, pt_strip, pt_frame * 72, 0, 72, 70, px, py, 72, 70, true);
            };
            draw_attack_dagger(atk_r1, d1_x, d1_y);
            if (has_v2) {
                draw_attack_dagger(atk_r2, d2_x, d2_y);
            }
        }

        // Globe.uil title at (20, 20, 600, 20)
        font_small.draw_text_centered(fb, tf.sx(320), tf.sy(20),
                                      tr_or(gd, "SelectNextTerritory", "Choose a territory to attack.."),
                                      col_hi, full, false);

        // Globe.uil bottom LOAD(182,331), SAVE(277,331), CANCEL(372,331) over starry space (mapbtton commented out in Globe.uil)
        blit_ui_native(fb, tf, map_load_, 182, 331, true);
        blit_ui_native(fb, tf, map_save_, 277, 331, true);
        blit_ui_native(fb, tf, map_cancel_, 372, 331, true);

        const bool hov_ld = (screen == AppScreen::CampaignMap) && in_ui_rect(umx, umy, 182, 331, 84, 60);
        const bool hov_sv = (screen == AppScreen::CampaignMap) && in_ui_rect(umx, umy, 277, 331, 84, 60);
        const bool hov_cn = (screen == AppScreen::CampaignMap) && in_ui_rect(umx, umy, 372, 331, 84, 60);
        font_small.draw_text_centered(fb, tf.sx(224), tf.sy(356), tr_or(gd, "Load", "Load"),     hov_ld ? kUiWhite : col_grey, full, false);
        font_small.draw_text_centered(fb, tf.sx(319), tf.sy(356), tr_or(gd, "Save", "Save"),     hov_sv ? kUiWhite : col_grey, full, false);
        font_small.draw_text_centered(fb, tf.sx(414), tf.sy(356), tr_or(gd, "Cancel", "Cancel"), hov_cn ? kUiWhite : col_grey, full, false);
        // Globe.uil BUTTON prev 80,340 / next 540,340 (50x20, no graphics, Yellow text, White pressed):
        // PreviousMission 0x42d0e0 / NextMission 0x42d110
        if (screen == AppScreen::CampaignMap) {
            const uint16_t col_yel = ui_col(gd, "Yellow", rgb555(31, 31, 0));
            const bool pr_p = mouse_down && in_ui_rect(umx, umy, 80, 340, 50, 20);
            const bool pr_n = mouse_down && in_ui_rect(umx, umy, 540, 340, 50, 20);
            const int fh2 = font_small.height();
            font_small.draw_text_centered(fb, tf.sx(105), tf.sy(350) - fh2 / 2, tr_or(gd, "Previous", "Previous"),
                                          pr_p ? kUiWhite : col_yel, full, false);
            font_small.draw_text_centered(fb, tf.sx(565), tf.sy(350) - fh2 / 2, tr_or(gd, "Next", "Next"),
                                          pr_n ? kUiWhite : col_yel, full, false);
        }

        if (screen == AppScreen::ConfirmQuitCampaign) {
            // ConQC.uil: BOX4(199,148) + ConfirmQuitCampaign(220,172,200,20) + Yes(239,233) & No(329,233)
            darken_all(fb);
            blit_ui_native(fb, tf, box4_.empty() ? box1_ : box4_, 199, 148, true);
            const auto lines = wrap_text_lines(font_small,
                                               tr_or(gd, "ConfirmQuitCampaign", "Quit Campaign?"),
                                               200, 3);
            for (size_t i = 0; i < lines.size(); ++i) {
                font_small.draw_text_centered(fb, tf.sx(319), tf.sy(175.0f + static_cast<float>(i) * 15.0f),
                                              lines[i], col_hi, full, false);
            }
            draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 239, 233, 80, 20,
                            tr_or(gd, "ConfirmYes", "Yes"), umx, umy, mouse_down);
            draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 329, 233, 80, 20,
                            tr_or(gd, "ConfirmNo", "No"), umx, umy, mouse_down);
        }
    } else if (screen == AppScreen::MentatBriefing || screen == AppScreen::ConfirmQuitBriefing) {
        // LA1..9MIS.uil + menus.uib JumpToMenu chain + CONFIRMQUITBRIEFING modal
        fb.clear(0);
        const int pidx = mentat_pages.empty() ? 0 : std::clamp(mentat_page_idx, 0, static_cast<int>(mentat_pages.size()) - 1);
        const UiImage* page_bg = &bg_pictbook_;
        if (!mentat_pages.empty() && !mentat_pages[pidx].bg_name.empty()) {
            const UiImage& custom_bg = get_mentat_gfx(mentat_pages[pidx].bg_name);
            if (!custom_bg.empty()) page_bg = &custom_bg;
        }
        blit_ui_img(fb, tf, page_bg->empty() ? bg_title_ : *page_bg, 0, 0, 640, 400);

        const float eff_mx = (screen == AppScreen::MentatBriefing) ? umx : -999.0f;
        const float eff_my = (screen == AppScreen::MentatBriefing) ? umy : -999.0f;
        if (!mentat_pages.empty()) {
            const auto& pg = mentat_pages[pidx];

            const std::string title = gd.get_text(pg.title_key);
            if (!title.empty()) {
                font_small.draw_text_centered(fb, tf.sx(pg.title_x + pg.title_w * 0.5f), tf.sy(pg.title_y),
                                              title, col_hi, full, false);
            }
            if (!pg.gfx_name.empty()) {
                const UiImage& pic = get_mentat_gfx(pg.gfx_name);
                if (!pic.empty()) {
                    blit_ui_native(fb, tf, pic, static_cast<float>(pg.gfx_x), static_cast<float>(pg.gfx_y), true);
                }
            }
            const std::string body = gd.get_text(pg.body_key);
            if (!body.empty()) {
                const auto lines = wrap_text_lines(font_small, body, pg.body_w, 17);
                for (size_t i = 0; i < lines.size(); ++i) {
                    font_small.draw_text(fb, tf.sx(static_cast<float>(pg.body_x)),
                                         tf.sy(static_cast<float>(pg.body_y) + static_cast<float>(i) * 15.0f),
                                         lines[i], col_norm, full, false);
                }
            }
            if (pg.has_back) {
                draw_uil_button(fb, tf, font_small, gd, rback_up_, rback_dn_, 94, 351, 16, 16,
                                "", eff_mx, eff_my, mouse_down, true);
            }
            if (pg.has_more) {
                draw_uil_button(fb, tf, font_small, gd, rmore_up_, rmore_dn_, 121, 351, 16, 16,
                                "", eff_mx, eff_my, mouse_down, true);
            }
        }
        draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 168, 348, 72, 22,
                        tr_or(gd, "Cancel", "Cancel"), eff_mx, eff_my, mouse_down, true);
        draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 488, 348, 72, 22,
                        tr_or(gd, "Continue", "Continue"), eff_mx, eff_my, mouse_down, true);

        if (screen == AppScreen::ConfirmQuitBriefing) {
            darken_all(fb);
            blit_ui_native(fb, tf, box4_.empty() ? box1_ : box4_, 199, 148, true);
            const auto lines = wrap_text_lines(font_small,
                                               tr_or(gd, "ConfirmQuitBriefing", "Leave Briefing and return to Map?"),
                                               200, 3);
            for (size_t i = 0; i < lines.size(); ++i) {
                font_small.draw_text_centered(fb, tf.sx(319), tf.sy(175.0f + static_cast<float>(i) * 15.0f),
                                              lines[i], col_hi, full, false);
            }
            draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 239, 233, 80, 20,
                            tr_or(gd, "ConfirmYes", "Yes"), umx, umy, mouse_down);
            draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 329, 233, 80, 20,
                            tr_or(gd, "ConfirmNo", "No"), umx, umy, mouse_down);
        }
    } else if (screen == AppScreen::SkirmishSetup) {
        // Skirmish.uil layout on native 640x400 MULTIUI.TGA
        fb.clear(0);
        blit_ui_img(fb, tf, bg_skirmish_, 0, 0, 640, 400);
        blit_ui_native(fb, tf, woodcov_, 276, 362, true);

        // CTextBox::Draw (0x48bb10:64): TEXTBOX_L (60/285/460, 30, w, 20) -> (+5, +3) = (65/290/465, 33)
        font_small.draw_text(fb, tf.sx(65),  tf.sy(33), tr_or(gd, "YourName", "YOUR NAME"),     col_hi, full, false);
        font_small.draw_text(fb, tf.sx(290), tf.sy(33), tr_or(gd, "YourSide", "YOUR SIDE"),     col_hi, full, false);
        font_small.draw_text(fb, tf.sx(465), tf.sy(33), tr_or(gd, "YourColour", "YOUR COLOR"),  col_hi, full, false);

        // EDITBOXFOCUS nameEdit (60, 53, 120, 25): permanent JBoxOutLine frame + centered text + 2px block caret
        draw_uil_editbox(fb, tf, font_small, gd, 60, 53, 120, 25,
                         player_name, edit_focus == UiEditFocus::SkirmishName, now_ms, false);

        // 3 House Shield Checkboxes (0x48adc0:40 opaque blit — preserves baked white selection border!)
        const int side_order[3] = {0, 2, 1};
        const float side_xs[3] = {270.0f, 305.0f, 340.0f};
        for (int i = 0; i < 3; ++i) {
            const int h_id = side_order[i];
            const bool sel = (selected_house == h_id);
            const UiImage& simg = sel ? small_up_[h_id] : small_dn_[h_id];
            if (!simg.empty()) blit_ui_opaque(fb, tf, simg, side_xs[i], 50);
        }
        const char* sname_key = (selected_house == 1) ? "Harkonnen" : (selected_house == 2) ? "Ordos" : "Atreides";
        font_small.draw_text_centered(fb, tf.sx(322), tf.sy(82), tr_or(gd, sname_key, sname_key), col_hi, full, false);

        // 6 NetColour / NetFadedColour swatches: (445 + i*20, 53, 15, 25) + CheckBorder on selected
        const char* net_cols[6] = {"NetColour0", "NetColour1", "NetColour2", "NetColour3", "NetColour5", "NetColour6"};
        const char* net_faded[6] = {"NetFadedColour0", "NetFadedColour1", "NetFadedColour2", "NetFadedColour3", "NetFadedColour5", "NetFadedColour6"};
        const uint16_t chk_border = ui_col(gd, "CheckBorder", kUiWhite);
        for (int i = 0; i < 6; ++i) {
            const float cx = 445.0f + i * 20.0f;
            const bool sel_c = (skirmish_colour == i);
            uint16_t sc = rgb888_to_555(gd.get_ui_colour(net_cols[i], 0xFF6880A0u));
            if (!sel_c) {
                const uint32_t faded_raw = gd.get_ui_colour(net_faded[i], 0u);
                sc = (faded_raw != 0u) ? rgb888_to_555(faded_raw) : static_cast<uint16_t>((sc & 0x7BDEu) >> 1);
            }
            fb.fill_rect(tf.sx(cx), tf.sy(53), tf.sx(cx + 15), tf.sy(78), sc, full);
            if (sel_c) {
                fb.draw_rect_outline(tf.sx(cx), tf.sy(53), tf.sx(cx + 15) - 1, tf.sy(78) - 1, chk_border, full);
            }
        }

        // Map Header (130, 97, 65, 20 -> 135, 100) + Chosen Map (170, 97, 400, 20 -> 175, 100) + ListBox (130, 115, 385, 105)
        font_small.draw_text(fb, tf.sx(135), tf.sy(100), tr_or(gd, "Map", "MAP"), col_norm, full, false);
        const int total_maps = static_cast<int>(skirmish_maps.size());
        auto map_display_label = [&](int idx) -> std::string {
            if (idx < 0 || idx >= total_maps) return {};
            return get_map_display_name(skirmish_maps[idx], gd);
        };
        if (selected_skirmish_idx >= 0 && selected_skirmish_idx < total_maps) {
            font_small.draw_text(fb, tf.sx(175), tf.sy(100), map_display_label(selected_skirmish_idx), col_hi, full, false);
        }

        fb.draw_rect_outline(tf.sx(130), tf.sy(115), tf.sx(515) - 1, tf.sy(220) - 1, ui_col(gd, "JBoxOutLine", kUiBoxOutline), full);
        const int vis_rows = 7;
        const int max_mscroll = std::max(0, total_maps - vis_rows);
        const int mscroll = std::clamp(skirmish_map_scroll, 0, max_mscroll);
        const ClipRect list_clip{tf.sx(131), tf.sy(116), tf.sx(498), tf.sy(219)};
        for (int r = 0; r < vis_rows && mscroll + r < total_maps; ++r) {
            const int idx = mscroll + r;
            const float ry = 117.0f + r * 14.0f;
            if (idx == selected_skirmish_idx) {
                fb.fill_rect(tf.sx(132), tf.sy(ry), tf.sx(497), tf.sy(ry + 14.0f), kUiDarkRed, list_clip);
            }
            font_small.draw_text(fb, tf.sx(136), tf.sy(ry + 1.0f), map_display_label(idx), kUiWhite, list_clip, false);
        }
        const UiImage& up_a = (mouse_down && in_ui_rect(umx, umy, 499, 115, 16, 16) && !uparrowp_.empty()) ? uparrowp_ : uparrow_;
        const UiImage& dn_a = (mouse_down && in_ui_rect(umx, umy, 499, 204, 16, 16) && !dnarrowp_.empty()) ? dnarrowp_ : dnarrow_;
        draw_uil_scrollbar(fb, tf, up_a, dn_a, wslider_, 499, 115, 105, mscroll, max_mscroll, vis_rows);

        // Full-map miniature thumbnail beside mapList on SkirmishSetup (26, 120, 92x92)
        if (selected_skirmish_idx >= 0 && selected_skirmish_idx < total_maps) {
            ensure_map_preview(skirmish_maps[selected_skirmish_idx], gd);
            const uint16_t pbox_col = ui_col(gd, "JBoxOutLine", kUiBoxOutline);
            fb.fill_rect(tf.sx(26), tf.sy(120), tf.sx(118), tf.sy(212), rgb555(2, 2, 2), full);
            if (cached_preview_w_ > 0 && cached_preview_h_ > 0 && !cached_preview_px_.empty()) {
                const int max_dw = std::max(1, tf.sw(88.0f));
                const int max_dh = std::max(1, tf.sh(88.0f));
                int dw = max_dw;
                int dh = std::max(1, (max_dw * cached_preview_h_ + cached_preview_w_ / 2) / cached_preview_w_);
                if (dh > max_dh) {
                    dh = max_dh;
                    dw = std::max(1, (max_dh * cached_preview_w_ + cached_preview_h_ / 2) / cached_preview_h_);
                }
                const int dx0 = tf.sx(28.0f) + (max_dw - dw) / 2;
                const int dy0 = tf.sy(122.0f) + (max_dh - dh) / 2;
                uint16_t* dst = fb.pixels16();
                for (int y = 0; y < dh; ++y) {
                    const int py = dy0 + y;
                    if (py < 0 || py >= fb.height()) continue;
                    const int sy0 = (y * cached_preview_h_) / dh;
                    const int sy1 = std::max(sy0 + 1, std::min(cached_preview_h_, ((y + 1) * cached_preview_h_ + dh - 1) / dh));
                    uint16_t* drow = dst + static_cast<size_t>(py) * fb.width();
                    for (int x = 0; x < dw; ++x) {
                        const int px = dx0 + x;
                        if (px < 0 || px >= fb.width()) continue;
                        const int sx0 = (x * cached_preview_w_) / dw;
                        const int sx1 = std::max(sx0 + 1, std::min(cached_preview_w_, ((x + 1) * cached_preview_w_ + dw - 1) / dw));
                        int sr = 0, sg = 0, sb = 0, cnt = 0;
                        for (int sy = sy0; sy < sy1; ++sy) {
                            const uint16_t* srow = cached_preview_px_.data() + static_cast<size_t>(sy) * cached_preview_w_;
                            for (int sx = sx0; sx < sx1; ++sx) {
                                const uint16_t p = srow[sx];
                                sr += (p >> 10) & 31;
                                sg += (p >> 5) & 31;
                                sb += p & 31;
                                ++cnt;
                            }
                        }
                        if (cnt > 0) {
                            drow[px] = rgb555((sr + cnt / 2) / cnt, (sg + cnt / 2) / cnt, (sb + cnt / 2) / cnt);
                        }
                    }
                }
                for (const auto& sp : cached_preview_spawns_) {
                    const int cx = dx0 + (sp.first * dw) / cached_preview_w_;
                    const int cy = dy0 + (sp.second * dh) / cached_preview_h_;
                    for (int oy = -2; oy <= 2; ++oy) {
                        for (int ox = -2; ox <= 2; ++ox) {
                            const int md = std::abs(ox) + std::abs(oy);
                            if (md > 2) continue;
                            const int px = cx + ox, py = cy + oy;
                            if (px < dx0 || px >= dx0 + dw || py < dy0 || py >= dy0 + dh) continue;
                            if (px < 0 || px >= fb.width() || py < 0 || py >= fb.height()) continue;
                            dst[static_cast<size_t>(py) * fb.width() + px] =
                                (md == 0) ? rgb555(31, 31, 31) : (md == 1 ? rgb555(6, 30, 10) : rgb555(2, 2, 2));
                        }
                    }
                }
            }
            fb.draw_rect_outline(tf.sx(26), tf.sy(120), tf.sx(118) - 1, tf.sy(212) - 1, pbox_col, full);
        }

        // Difficulty Selector (20,229 title; 207/283/357,245 UP.TGA when selected, DN.TGA when unselected, centered y=246!)
        font_small.draw_text_centered(fb, tf.sx(320), tf.sy(229),
                                      tr_or(gd, "EnterDifficulty", "Enter Difficulty Level"), col_hi, full, false);
        const char* dkeys[3] = {"Easy", "Normal", "Hard"};
        const float dxs[3] = {207.0f, 283.0f, 357.0f};
        for (int i = 0; i < 3; ++i) {
            const bool sel = (selected_difficulty == i);
            const UiImage& dimg = sel ? sk_diff_up_ : sk_diff_dn_;
            if (!dimg.empty()) blit_ui_opaque(fb, tf, dimg, dxs[i], 245);
            font_small.draw_text_centered(fb, tf.sx(dxs[i] + 36.0f), tf.sy(246),
                                          tr_or(gd, dkeys[i], dkeys[i]),
                                          sel ? col_hi : col_norm, full, false);
        }

        // 4 ValueBars (Skirmish.uil: 131, 272/290/309/326 -> +5,+1 = 136, 273/291/310/327; bars at 226, 272/290/309/326)
        const std::string cur_stem = (selected_skirmish_idx >= 0 && selected_skirmish_idx < total_maps)
                                         ? skirmish_maps[selected_skirmish_idx] : "2PLAY1";
        const int max_ai = std::min(kMaxMatchSides - 1, max_ai_for_map_code(cur_stem));
        const int shown_ai = std::clamp(skirmish_ai_count, 1, max_ai);

        font_small.draw_text(fb, tf.sx(136), tf.sy(273), tr_or(gd, "UnitCount", "Unit Count"), col_hi, full, false);
        draw_uil_valuebar(fb, tf, &font_small, scrbar_, scrsli_, 226, 272, 92, 12,
                          skirmish_unit_count / 10.0f, std::to_string(skirmish_unit_count));

        font_small.draw_text(fb, tf.sx(136), tf.sy(291), tr_or(gd, "TechLevel", "Tech Level"), col_hi, full, false);
        draw_uil_valuebar(fb, tf, &font_small, scrbar_, scrsli_, 226, 290, 92, 12,
                          (skirmish_tech_level - 1) / 6.0f, std::to_string(skirmish_tech_level));

        const int shown_cred = std::clamp(skirmish_credits, 2500, 7000);
        font_small.draw_text(fb, tf.sx(136), tf.sy(310), tr_or(gd, "Credits", "Credits"), col_hi, full, false);
        draw_uil_valuebar(fb, tf, &font_small, scrbar_, scrsli_, 226, 309, 92, 12,
                          (shown_cred - 2500) / 4500.0f, std::to_string(shown_cred));

        font_small.draw_text(fb, tf.sx(136), tf.sy(327), tr_or(gd, "AIPlayers", "AI Players"), col_hi, full, false);
        draw_uil_valuebar(fb, tf, &font_small, scrbar_, scrsli_, 226, 326, 92, 12,
                          (max_ai <= 1) ? 1.0f : static_cast<float>(shown_ai - 1) / (max_ai - 1),
                          std::to_string(shown_ai));

        // Right column 4-row toggles (x=442, 21px pitch: 268/289/310/331) aligned with 4 left sliders (272..338)
        blit_ui_opaque(fb, tf, skirmish_crates ? bicon_up_ : bicon_dn_, 442, 268);
        font_small.draw_text(fb, tf.sx(470), tf.sy(271),
                             skirmish_crates ? tr_or(gd, "CratesOn", "Crates on") : tr_or(gd, "CratesOff", "Crates off"),
                             col_norm, full, false);

        const int wi = std::clamp(skirmish_worms, 0, 3);
        blit_ui_opaque(fb, tf, wicon_[wi], 442, 289);
        const char* wkeys[4] = {"WormsOff", "WormsLow", "WormsMedium", "WormsHigh"};
        font_small.draw_text(fb, tf.sx(470), tf.sy(292), tr_or(gd, wkeys[wi], wkeys[wi]), col_norm, full, false);

        // [modern AI] Builtin AI engine toggle (442, 310): Classic AI (blue eye, default) <-> Modern AI (red eye)
        blit_ui_opaque(fb, tf, skirmish_modern_ai ? modern_ai_icon_on_ : modern_ai_icon_off_, 442, 310);
        font_small.draw_text(fb, tf.sx(470), tf.sy(313),
                             skirmish_modern_ai ? "Modern AI" : "Classic AI",
                             col_norm, full, false);

        // [modern AI] External LLM Bridge opponent count toggle (442, 331): off .. shown_ai
        const int shown_llm = std::clamp(skirmish_llm_ai_count, 0, shown_ai);
        blit_ui_opaque(fb, tf, shown_llm > 0 ? ai_icon_on_ : ai_icon_off_, 442, 331);
        const std::string llm_lbl = (shown_llm == 0) ? "LLM Bridge off" : ("LLM Bridge: " + std::to_string(shown_llm));
        font_small.draw_text(fb, tf.sx(470), tf.sy(334), llm_lbl, col_norm, full, false);

        // Bottom 3 Skirmish.uil rubber buttons: Load(93,371), Cancel(286,371), Start(477,371)
        draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 93,  371, 72, 22,
                        tr_or(gd, "PracticeLoad", "Load"), umx, umy, mouse_down, true);
        draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 286, 371, 72, 22,
                        tr_or(gd, "Cancel", "Cancel"), umx, umy, mouse_down, true);
        draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 477, 371, 72, 22,
                        tr_or(gd, "Continue", "Start"), umx, umy, mouse_down, true);
    } else if (screen == AppScreen::LoadSaveMenu) {
        // Load.uil / Save.uil (LISTBOXEMPTYSLOT) / delete.uil
        if (in_game_overlay) {
            darken_all(fb);
        } else {
            draw_title_backdrop(true);
            draw_main_menu_buttons(-999, -999, false);
            darken_all(fb);
        }
        blit_ui_native(fb, tf, box_load_, 170, 25, true);

        const char* tkey = (load_save_mode == LoadSaveMode::Save)   ? "TitleSave"
                         : (load_save_mode == LoadSaveMode::Delete) ? "TitleDelete"
                                                                    : "TitleLoad";
        const char* akey = (load_save_mode == LoadSaveMode::Save)   ? "Save"
                         : (load_save_mode == LoadSaveMode::Delete) ? "Delete"
                                                                    : "Load";
        draw_uil_title_ul(fb, tf, font_small, 180, 38, 280, tr_or(gd, tkey, akey), col_hi);

        const ClipRect lclip{tf.sx(192), tf.sy(75), tf.sx(430), tf.sy(300)};
        const int total_s = static_cast<int>(save_entries.size());
        const int vis_rows = 8;
        const int max_sscroll = std::max(0, total_s - vis_rows);
        const int sscroll = std::clamp(save_list_scroll, 0, max_sscroll);
        for (int r = 0; r < vis_rows && sscroll + r < total_s; ++r) {
            const int idx = sscroll + r;
            const float ry = 78.0f + r * 26.0f;
            if (selected_save_row == idx) {
                fb.fill_rect(tf.sx(194), tf.sy(ry), tf.sx(428), tf.sy(ry + 22.0f), kUiLightRed, lclip);
            }
            font_small.draw_text(fb, tf.sx(200), tf.sy(ry + 4.0f), save_entries[idx].label, col_hi, lclip, false);
        }
        const UiImage& s_up = (mouse_down && in_ui_rect(umx, umy, 432, 75, 16, 16) && !uparrowp_.empty()) ? uparrowp_ : uparrow_;
        const UiImage& s_dn = (mouse_down && in_ui_rect(umx, umy, 432, 284, 16, 16) && !dnarrowp_.empty()) ? dnarrowp_ : dnarrow_;
        draw_uil_scrollbar(fb, tf, s_up, s_dn, wslider_, 432, 75, 225, sscroll, max_sscroll, vis_rows);

        if (load_save_mode == LoadSaveMode::Save) {
            draw_uil_editbox(fb, tf, font_small, gd, 202, 307, 240, 20,
                             save_edit_text, edit_focus == UiEditFocus::SaveSlotName, now_ms, true);
        }

        draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 217, 339, 72, 22,
                        tr_or(gd, akey, akey), umx, umy, mouse_down, true);
        draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 352, 339, 72, 22,
                        tr_or(gd, "Cancel", "Cancel"), umx, umy, mouse_down, true);
    } else if (screen == AppScreen::NoSavedModal || screen == AppScreen::SaveDescModal) {
        // NoSaved.uil & savedesc.uil: BOX4(200,140) + message(220,170,200,20) + OK(250,225,140,20)
        if (!in_game_overlay) {
            draw_title_backdrop(true);
            draw_main_menu_buttons(-999, -999, false);
        }
        darken_all(fb);
        blit_ui_native(fb, tf, box4_.empty() ? box1_ : box4_, 200, 140, true);
        const std::string msg = (screen == AppScreen::NoSavedModal)
                                    ? tr_or(gd, "NoSavedGames", "No Saved Games")
                                    : tr_or(gd, "HaveToEnterSaveDesc", "Please enter a save description");
        const auto lines = wrap_text_lines(font_small, msg, 200, 3);
        for (size_t i = 0; i < lines.size(); ++i) {
            font_small.draw_text_centered(fb, tf.sx(320), tf.sy(170.0f + static_cast<float>(i) * 15.0f),
                                          lines[i], col_hi, full, false);
        }
        draw_uil_button(fb, tf, font_small, gd,
                        but6_up_.empty() ? but_up_[0] : but6_up_,
                        but6_dn_.empty() ? but_dn_[0] : but6_dn_,
                        250, 225, 140, 20, tr_or(gd, "OK", "OK"), umx, umy, mouse_down);
    } else if (screen == AppScreen::ConfirmDelete) {
        darken_all(fb);
        blit_ui_native(fb, tf, del_box_.empty() ? box4_ : del_box_, 215, 200, true);
        draw_uil_title_ul(fb, tf, font_small, 230, 214, 180, tr_or(gd, "AreYouSure", "Are You Sure?"), col_hi);
        draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 239, 240, 80, 20,
                        tr_or(gd, "ConfirmYes", "Yes"), umx, umy, mouse_down);
        draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 321, 240, 80, 20,
                        tr_or(gd, "ConfirmNo", "No"), umx, umy, mouse_down);
    } else if (screen == AppScreen::ConfirmOverwrite) {
        darken_all(fb);
        blit_ui_native(fb, tf, box4_.empty() ? box1_ : box4_, 199, 148, true);
        font_small.draw_text_centered(fb, tf.sx(319), tf.sy(178),
                                      tr_or(gd, "OverwriteGame", "Overwrite saved game?"), col_hi, full, false);
        draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 234, 233, 80, 20,
                        tr_or(gd, "ConfirmYes", "Yes"), umx, umy, mouse_down);
        draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 329, 233, 80, 20,
                        tr_or(gd, "ConfirmNo", "No"), umx, umy, mouse_down);
    } else if (screen == AppScreen::GameSettings) {
        // Options.uil: SETTINGS.BMP at (186,86) + 18px HZBTTN knobs (GameSpeed 15..100, ScrollSpeed 4..40)
        if (in_game_overlay) {
            darken_all(fb);
        } else {
            draw_title_backdrop(true);
            draw_main_menu_buttons(-999, -999, false);
            darken_all(fb);
        }
        blit_ui_native(fb, tf, box_set_, 186, 86, true);
        draw_uil_title_ul(fb, tf, font_small, 202, 100, 195, tr_or(gd, "TitleGameSettings", "GAME SETTINGS"), col_hi);

        // CTextBox::Draw (0x48bb10:64): TEXTBOX_L at x=200 adds +5px -> x=205
        font_small.draw_text(fb, tf.sx(205), tf.sy(125), tr_or(gd, "GameSpeed", "Game Speed"),     col_norm, full, false);
        draw_uil_valuebar(fb, tf, nullptr, hzhole_, hzbttn_, 290, 121, 92, 20,
                          (std::clamp(settings.game_speed, 15, 100) - 15.0f) / 85.0f);

        font_small.draw_text(fb, tf.sx(205), tf.sy(155), tr_or(gd, "ScrollSpeed", "Scroll Rate"),  col_norm, full, false);
        draw_uil_valuebar(fb, tf, nullptr, hzhole_, hzbttn_, 290, 151, 92, 20,
                          (std::clamp(settings.scroll_speed, 4, 40) - 4.0f) / 36.0f);

        font_small.draw_text(fb, tf.sx(205), tf.sy(185), tr_or(gd, "MusicVolume", "Music Volume"), col_norm, full, false);
        draw_uil_valuebar(fb, tf, nullptr, hzhole_, hzbttn_, 290, 181, 92, 20, muted ? 0.0f : settings.music_vol / 100.0f);

        font_small.draw_text(fb, tf.sx(205), tf.sy(215), tr_or(gd, "SFXVolume", "SFX Volume"),     col_norm, full, false);
        draw_uil_valuebar(fb, tf, nullptr, hzhole_, hzbttn_, 290, 211, 92, 20, muted ? 0.0f : settings.sfx_vol / 100.0f);

        draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 216, 243, 72, 22,
                        tr_or(gd, "Music", "Music"), umx, umy, mouse_down, true);
        draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 313, 243, 72, 22,
                        tr_or(gd, "Done", "Done"), umx, umy, mouse_down, true);
    } else if (screen == AppScreen::SoundJukebox) {
        // Sound.uil (0x4391de): SOUND.BMP(150,50,276,278) + musicList(172,101,229,127) + 3 active buttons (Play / Stop / Done)
        if (in_game_overlay) {
            darken_all(fb);
        } else {
            draw_title_backdrop(true);
            draw_main_menu_buttons(-999, -999, false);
            darken_all(fb);
        }
        blit_ui_native(fb, tf, box_sound_.empty() ? box_set_ : box_sound_, 150, 50, true);
        draw_uil_title_ul(fb, tf, font_small, 167, 62, 240, tr_or(gd, "TitleSoundSettings", "MUSIC SELECTION"), col_hi);

        const int total = static_cast<int>(music_tracks.size());
        const int vis_rows = 8;
        const int max_tscroll = std::max(0, total - vis_rows);
        const int tscroll = std::clamp(track_list_scroll, 0, max_tscroll);
        const ClipRect tclip{tf.sx(172), tf.sy(101), tf.sx(384), tf.sy(228)};
        for (int r = 0; r < vis_rows && tscroll + r < total; ++r) {
            const int idx = tscroll + r;
            const float ry = 103.0f + r * 15.0f;
            if (idx == selected_track_idx) {
                fb.fill_rect(tf.sx(173), tf.sy(ry), tf.sx(383), tf.sy(ry + 14.0f), kUiDarkRed, tclip);
            }
            const std::string& stem = music_tracks[idx];
            std::string disp = gd.get_text("music_" + stem);
            if (disp.empty()) disp = stem;
            font_small.draw_text(fb, tf.sx(176), tf.sy(ry + 1.0f), disp, col_hi, tclip, false);
        }
        const UiImage& t_up = (mouse_down && in_ui_rect(umx, umy, 385, 101, 16, 16) && !uparrowp_.empty()) ? uparrowp_ : uparrow_;
        const UiImage& t_dn = (mouse_down && in_ui_rect(umx, umy, 385, 212, 16, 16) && !dnarrowp_.empty()) ? dnarrowp_ : dnarrow_;
        draw_uil_scrollbar(fb, tf, t_up, t_dn, wslider_, 385, 101, 127, tscroll, max_tscroll, vis_rows);

        draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 202, 247, 72, 22,
                        tr_or(gd, "PlayTrack", "Play"), umx, umy, mouse_down, true);
        draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 299, 247, 72, 22,
                        tr_or(gd, "StopTrack", "Stop"), umx, umy, mouse_down, true);
        draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 252, 291, 72, 22,
                        tr_or(gd, "Done", "Done"), umx, umy, mouse_down, true);
    } else if (screen == AppScreen::OptionsOverlay) {
        darken_all(fb);
        if (in_game_is_multiplayer) {
            // InGameMP.uil: BOX3(200,140) + GameSettings(233,185), AbortMission(233,210), ResumeMission(233,235)
            blit_ui_native(fb, tf, box3_.empty() ? box4_ : box3_, 200, 140, true);
            draw_uil_title_ul(fb, tf, font_small, 220, 158, 162, tr_or(gd, "TitleOptions", "OPTIONS"), col_hi);

            draw_uil_button(fb, tf, font_small, gd, but_up_[0], but_dn_[0], 233, 185, 140, 20,
                            tr_or(gd, "GameSettings", "Game Settings"), umx, umy, mouse_down);
            draw_uil_button(fb, tf, font_small, gd, but_up_[1], but_dn_[1], 233, 210, 140, 20,
                            tr_or(gd, "AbortMission", "Abort Mission"), umx, umy, mouse_down);
            draw_uil_button(fb, tf, font_small, gd, but_up_[2], but_dn_[2], 233, 235, 140, 20,
                            tr_or(gd, "ResumeMission", "Resume Mission"), umx, umy, mouse_down);
        } else if (in_game_is_skirmish) {
            blit_ui_native(fb, tf, box2a_.empty() ? box2_ : box2a_, 200, 65, true);
            draw_uil_title_ul(fb, tf, font_small, 220, 84, 164, tr_or(gd, "TitleOptions", "OPTIONS"), col_hi);

            draw_uil_button(fb, tf, font_small, gd, but_up_[0], but_dn_[0], 233, 110, 140, 20,
                            tr_or(gd, "LoadGameFile", "Load Mission"), umx, umy, mouse_down);
            draw_uil_button(fb, tf, font_small, gd, but_up_[1], but_dn_[1], 233, 135, 140, 20,
                            tr_or(gd, "SaveGameFile", "Save Mission"), umx, umy, mouse_down);
            draw_uil_button(fb, tf, font_small, gd, but_up_[2], but_dn_[2], 233, 160, 140, 20,
                            tr_or(gd, "DeleteGameFile", "Delete Mission"), umx, umy, mouse_down);
            draw_uil_button(fb, tf, font_small, gd, but_up_[3], but_dn_[3], 233, 185, 140, 20,
                            tr_or(gd, "GameSettings", "Game Settings"), umx, umy, mouse_down);
            draw_uil_button(fb, tf, font_small, gd, but_up_[0], but_dn_[0], 233, 210, 140, 20,
                            tr_or(gd, "AbortMission", "Abort Mission"), umx, umy, mouse_down);
            draw_uil_button(fb, tf, font_small, gd, but_up_[2], but_dn_[2], 233, 235, 140, 20,
                            tr_or(gd, "ResumeMission", "Resume Mission"), umx, umy, mouse_down);
        } else {
            blit_ui_native(fb, tf, box2_, 200, 65, true);
            draw_uil_title_ul(fb, tf, font_small, 220, 84, 164, tr_or(gd, "TitleOptions", "OPTIONS"), col_hi);

            draw_uil_button(fb, tf, font_small, gd, but_up_[0], but_dn_[0], 233, 110, 140, 20,
                            tr_or(gd, "LoadGameFile", "Load Mission"), umx, umy, mouse_down);
            draw_uil_button(fb, tf, font_small, gd, but_up_[1], but_dn_[1], 233, 135, 140, 20,
                            tr_or(gd, "SaveGameFile", "Save Mission"), umx, umy, mouse_down);
            draw_uil_button(fb, tf, font_small, gd, but_up_[2], but_dn_[2], 233, 160, 140, 20,
                            tr_or(gd, "DeleteGameFile", "Delete Mission"), umx, umy, mouse_down);
            draw_uil_button(fb, tf, font_small, gd, but_up_[3], but_dn_[3], 233, 185, 140, 20,
                            tr_or(gd, "GameSettings", "Game Settings"), umx, umy, mouse_down);
            draw_uil_button(fb, tf, font_small, gd, but_up_[0], but_dn_[0], 233, 210, 140, 20,
                            tr_or(gd, "AbortMission", "Abort Mission"), umx, umy, mouse_down);
            draw_uil_button(fb, tf, font_small, gd, but_up_[1], but_dn_[1], 233, 235, 140, 20,
                            tr_or(gd, "Briefing", "Briefing"), umx, umy, mouse_down);
            draw_uil_button(fb, tf, font_small, gd, but_up_[2], but_dn_[2], 233, 260, 140, 20,
                            tr_or(gd, "ResumeMission", "Resume Mission"), umx, umy, mouse_down);
        }
    } else if (screen == AppScreen::MpGameSettings) {
        // Options2.uil: SETTING2.BMP(186,86) + GameSpeed(290,126), ScrollSpeed(290,158), FXVol(290,186), Done(264,223)
        darken_all(fb);
        blit_ui_native(fb, tf, box_set2_.empty() ? box_set_ : box_set2_, 186, 86, true);
        draw_uil_title_ul(fb, tf, font_small, 200, 101, 195, tr_or(gd, "TitleGameSettings", "GAME SETTINGS"), col_hi);

        const int mp_gs = mp_session ? mp_session->synced_game_speed() : settings.game_speed;
        font_small.draw_text(fb, tf.sx(205), tf.sy(130), tr_or(gd, "GameSpeed", "Game Speed"), col_norm, full, false);
        draw_uil_valuebar(fb, tf, nullptr, hzhole_, hzbttn_, 290, 126, 92, 20,
                          (std::clamp(mp_gs, 15, 100) - 15.0f) / 85.0f);

        font_small.draw_text(fb, tf.sx(205), tf.sy(162), tr_or(gd, "ScrollSpeed", "Scroll Rate"), col_norm, full, false);
        draw_uil_valuebar(fb, tf, nullptr, hzhole_, hzbttn_, 290, 158, 92, 20,
                          (std::clamp(settings.scroll_speed, 4, 40) - 4.0f) / 36.0f);

        font_small.draw_text(fb, tf.sx(205), tf.sy(190), tr_or(gd, "SFXVolume", "SFX Volume"), col_norm, full, false);
        draw_uil_valuebar(fb, tf, nullptr, hzhole_, hzbttn_, 290, 186, 92, 20,
                          muted ? 0.0f : settings.sfx_vol / 100.0f);

        draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 264, 223, 72, 22,
                        tr_or(gd, "Done", "Done"), umx, umy, mouse_down, true);
    } else if (screen == AppScreen::MpAbortConfirm) {
        // AbortMP.uil: BARBTTON.BMP(115,200) + Abort(158,240) / Surrender(240,240) / Cancel(322,240)
        darken_all(fb);
        blit_ui_native(fb, tf, bar_btton_.empty() ? box4_ : bar_btton_, 115, 200, true);
        draw_uil_title_ul(fb, tf, font_small, 190, 214, 170, tr_or(gd, "AreYouSure", "Are You Sure?"), col_hi);
        draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 158, 240, 80, 20,
                        tr_or(gd, "Abort", "Abort"), umx, umy, mouse_down);
        draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 240, 240, 80, 20,
                        tr_or(gd, "Surrender", "Surrender"), umx, umy, mouse_down);
        draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 322, 240, 80, 20,
                        tr_or(gd, "Cancel", "Cancel"), umx, umy, mouse_down);
    } else if (screen == AppScreen::MpWaiting) {
        // Waiting.uil on BOX4(200,140) + lagging peer status & Disconnect button BUT6(250,225,140,20)
        if (in_game_overlay) darken_all(fb);
        else draw_title_backdrop(false);
        blit_ui_native(fb, tf, box4_.empty() ? box1_ : box4_, 200, 140, true);
        draw_uil_title_ul(fb, tf, font_small, 220, 158, 200,
                          tr_or(gd, "WaitingForPlayers", "Waiting for response..."), col_hi);

        std::string lag_names;
        if (mp_session) {
            const uint32_t want_t = active_world ? (active_world->tick + 1u) : 1u;
            for (int s = 0; s < 8; ++s) {
                if (s == mp_session->local_side()) continue;
                const auto& sl = mp_session->slots()[s];
                if (!sl.occupied || sl.is_ai || sl.disconnected) continue;
                if (mp_session->debug_cleared_until(s) < want_t) {
                    if (!lag_names.empty()) lag_names += ", ";
                    lag_names += sl.name.empty() ? ("Player " + std::to_string(s + 1)) : sl.name;
                }
            }
        }
        if (lag_names.empty()) lag_names = "Remote Commander";
        font_small.draw_text_centered(fb, tf.sx(320), tf.sy(182), "Peer: " + lag_names, kUiWhite, full, false);

        const uint64_t el_ms = mp_session ? mp_session->stall_elapsed_ms() : 3200ULL;
        const int rem_s = std::max(0, 15 - static_cast<int>(el_ms / 1000ULL));
        char tbuf[64];
        std::snprintf(tbuf, sizeof(tbuf), "Timeout in %ds", rem_s);
        font_small.draw_text_centered(fb, tf.sx(320), tf.sy(198), tbuf, col_norm, full, false);

        const float frac = std::clamp(1.0f - static_cast<float>(el_ms) / 15000.0f, 0.0f, 1.0f);
        fb.fill_rect(tf.sx(235), tf.sy(212), tf.sx(405), tf.sy(219), rgb555(4, 3, 2), full);
        fb.fill_rect(tf.sx(236), tf.sy(213), tf.sx(236.0f + 168.0f * frac), tf.sy(218), rgb555(26, 18, 4), full);
        fb.draw_rect_outline(tf.sx(235), tf.sy(212), tf.sx(405) - 1, tf.sy(219) - 1, kUiBoxOutline, full);

        draw_uil_button(fb, tf, font_small, gd,
                        but6_up_.empty() ? but_up_[0] : but6_up_,
                        but6_dn_.empty() ? but_dn_[0] : but6_dn_,
                        250, 225, 140, 20, tr_or(gd, "Disconnect", "Disconnect"), umx, umy, mouse_down);
    } else if (screen == AppScreen::MpOutOfSync || screen == AppScreen::MpTimeout || screen == AppScreen::MpNetError) {
        // Oosync.uil / mTimeout.uil / netError.uil on BOX4(200,140) + BUT6(250,225,140,20)
        if (in_game_overlay) {
            darken_all(fb);
        } else {
            fb.clear(0);
            blit_ui_img(fb, tf, bg_skirmish_.empty() ? bg_title_ : bg_skirmish_, 0, 0, 640, 400);
            darken_all(fb);
        }
        blit_ui_native(fb, tf, box4_.empty() ? box1_ : box4_, 200, 140, true);
        std::string msg;
        const char* bkey = "OK";
        if (screen == AppScreen::MpOutOfSync) {
            msg = tr_or(gd, "ModelOutOfSync", "Connection failure : Game is out of sync");
            const uint32_t ot = mp_session ? mp_session->out_of_sync_tick() : (active_world ? active_world->tick : 0u);
            char obuf[96];
            if (mp_session && mp_session->out_of_sync_reason() == 1u) {
                std::snprintf(obuf, sizeof(obuf), " [CRC T=%u L=%08X R=%08X]", ot,
                              mp_session->out_of_sync_local_crc32(), mp_session->out_of_sync_remote_crc32());
            } else if (mp_session && mp_session->out_of_sync_reason() == 2u) {
                std::snprintf(obuf, sizeof(obuf), " [LATE T=%u W=%u S=%u]", ot,
                              mp_session->out_of_sync_local_crc32(),
                              static_cast<unsigned>(mp_session->out_of_sync_peer()));
            } else if (active_world) {
                std::snprintf(obuf, sizeof(obuf), " [Tick %u | CRC %08X]", ot, active_world->compute_sync_crc32());
            } else {
                std::snprintf(obuf, sizeof(obuf), " [Tick %u]", ot);
            }
            msg += obuf;
        } else if (screen == AppScreen::MpTimeout) {
            const int wait_s = mp_session ? static_cast<int>(mp_session->stall_elapsed_ms() / 1000ULL) : 0;
            msg = tr_or(gd, "ConnectionLost", "Connection lost..") + " (" + std::to_string(wait_s) + "s)";
            bkey = "Cancel";
        } else {
            msg = mp_net_error_msg.empty()
                      ? tr_or(gd, "NetProblem", "There has been a problem with the network. You may try again")
                      : mp_net_error_msg;
        }
        const auto lines = wrap_text_lines(font_small, msg, 200, 3);
        for (size_t i = 0; i < lines.size(); ++i) {
            font_small.draw_text_centered(fb, tf.sx(320), tf.sy(168.0f + static_cast<float>(i) * 16.0f),
                                          lines[i], col_hi, full, false);
        }
        draw_uil_button(fb, tf, font_small, gd,
                        but6_up_.empty() ? but_up_[0] : but6_up_,
                        but6_dn_.empty() ? but_dn_[0] : but6_dn_,
                        250, 225, 140, 20, tr_or(gd, bkey, bkey), umx, umy, mouse_down);
    } else if (screen == AppScreen::AbortChoice) {
        darken_all(fb);
        blit_ui_native(fb, tf, bar_btton_.empty() ? box4_ : bar_btton_, 139, 200, true);
        draw_uil_title_ul(fb, tf, font_small, 159, 214, 290, tr_or(gd, "AreYouSure", "Are You Sure?"), col_hi);
        draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 177, 240, 80, 20,
                        tr_or(gd, "Abort", "Abort"), umx, umy, mouse_down);
        draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 264, 240, 80, 20,
                        tr_or(gd, "Restart", "Restart"), umx, umy, mouse_down);
        draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 351, 240, 80, 20,
                        tr_or(gd, "Cancel", "Cancel"), umx, umy, mouse_down);
    } else if (screen == AppScreen::ConfirmAbort) {
        darken_all(fb);
        blit_ui_native(fb, tf, box4_.empty() ? box1_ : box4_, 183, 174, true);
        font_small.draw_text_centered(fb, tf.sx(303), tf.sy(205),
                                      tr_or(gd, "AbortMission", "Abort Mission?"), col_hi, full, false);
        draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 218, 259, 80, 20,
                        tr_or(gd, "Abort", "Abort"), umx, umy, mouse_down);
        draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 310, 259, 80, 20,
                        tr_or(gd, "Cancel", "Cancel"), umx, umy, mouse_down);
    } else if (screen == AppScreen::ConfirmRestart) {
        darken_all(fb);
        blit_ui_native(fb, tf, box4_.empty() ? box1_ : box4_, 183, 174, true);
        const auto lines = wrap_text_lines(font_small,
                                           tr_or(gd, "ConfirmRestart", "Are you sure you want to restart the mission?"),
                                           200, 3);
        for (size_t i = 0; i < lines.size(); ++i) {
            font_small.draw_text_centered(fb, tf.sx(303), tf.sy(198.0f + static_cast<float>(i) * 15.0f),
                                          lines[i], col_hi, full, false);
        }
        draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 218, 259, 80, 20,
                        tr_or(gd, "Restart", "Restart"), umx, umy, mouse_down);
        draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 310, 259, 80, 20,
                        tr_or(gd, "Cancel", "Cancel"), umx, umy, mouse_down);
    } else if (screen == AppScreen::MissionBriefing) {
        // IG{A,H,O}{1..9}MIS.uil: INGBRIEF(160,40,300,330) + scrollable Listbox(182,90,256,225) + Done(274,342)
        darken_all(fb);
        blit_ui_native(fb, tf, ing_brief_.empty() ? box_load_ : ing_brief_, 160, 40, true);
        font_small.draw_text_centered(fb, tf.sx(310), tf.sy(54), tr_or(gd, "Briefing", "Briefing"), col_hi, full, false);

        std::string brief_text;
        auto append_uil_enter_text = [&](const std::string& uil_path) {
            std::vector<std::string> ig_lines;
            if (!uil_path.empty() && read_uil_lines(uil_path, ig_lines)) {
                for (const auto& l : ig_lines) {
                    if (l.rfind("EnterText ", 0) == 0) {
                        const std::string tk = trim_uil_line(l.substr(10));
                        const std::string tv = gd.get_text(tk);
                        if (!tv.empty()) {
                            if (!brief_text.empty()) brief_text += "  ";
                            brief_text += tv;
                        }
                    }
                }
            }
        };

        if (active_mission_id.size() >= 2) {
            const char hc = static_cast<char>(std::toupper(static_cast<unsigned char>(active_mission_id[0])));
            std::string m_digits;
            for (size_t i = 1; i < active_mission_id.size() &&
                               std::isdigit(static_cast<unsigned char>(active_mission_id[i])); ++i) {
                m_digits.push_back(active_mission_id[i]);
            }
            if ((hc == 'A' || hc == 'H' || hc == 'O') && !m_digits.empty()) {
                const std::string ig_fn = std::string("ig") +
                                          static_cast<char>(std::tolower(static_cast<unsigned char>(hc))) +
                                          m_digits + "mis.uil";
                append_uil_enter_text(find_ui_file(data_dir_ + "/UI_DATA", ig_fn));
                if (brief_text.empty() && m_digits.size() == 1 && m_digits[0] >= '1' && m_digits[0] <= '9') {
                    std::string k1;
                    k1.push_back(hc);
                    k1 += "M";
                    k1.push_back(m_digits[0]);
                    const std::string t1 = gd.get_text(k1 + "Text1");
                    const std::string t2 = gd.get_text("IG_" + k1 + "Text2").empty()
                                               ? gd.get_text(k1 + "Text2")
                                               : gd.get_text("IG_" + k1 + "Text2");
                    brief_text = t1.empty() ? t2 : (t2.empty() ? t1 : (t1 + "  " + t2));
                }
            }
        }
        // 0x435f20 -> 0x8fc4a0 fallback: when brief_text is empty (Mercenary M1V1..M3V1, Survival S1V1,
        // side > 2, or missing ig<h><m>mis.uil), fall back to UI_DATA/iga0mis.uil / FakeText106p so it never renders blank
        if (brief_text.empty()) {
            append_uil_enter_text(find_ui_file(data_dir_ + "/UI_DATA", "iga0mis.uil"));
        }
        if (brief_text.empty()) {
            brief_text = gd.get_text("FakeText106p");
        }
        if (brief_text.empty() && !active_mission_id.empty()) {
            std::string low_id = active_mission_id;
            std::transform(low_id.begin(), low_id.end(), low_id.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            const std::string mb = gd.get_text(low_id + "brief");
            if (!mb.empty() && mb != "placeholder") {
                brief_text = mb;
            } else if (std::toupper(static_cast<unsigned char>(active_mission_id[0])) == 'S') {
                brief_text = gd.get_text("SurvivalBrief");
            }
        }
        if (brief_text.empty()) {
            brief_text = "No briefing available for this mission.";
        }
        int max_bscroll = 0;
        if (!brief_text.empty()) {
            const auto lines = wrap_text_lines(font_small, brief_text, 232, 64);
            const int vis_rows = 14;
            max_bscroll = std::max(0, static_cast<int>(lines.size()) - vis_rows);
            const int bscr = std::clamp(briefing_scroll, 0, max_bscroll);
            const ClipRect bclip{tf.sx(182), tf.sy(90), tf.sx(420), tf.sy(315)};
            for (int r = 0; r < vis_rows && bscr + r < static_cast<int>(lines.size()); ++r) {
                font_small.draw_text(fb, tf.sx(186), tf.sy(96.0f + static_cast<float>(r) * 15.0f),
                                     lines[bscr + r], col_hi, bclip, false);
            }
        }
        max_briefing_scroll = max_bscroll;
        const UiImage& b_up = (mouse_down && in_ui_rect(umx, umy, 422, 90, 16, 16) && !uparrowp_.empty()) ? uparrowp_ : uparrow_;
        const UiImage& b_dn = (mouse_down && in_ui_rect(umx, umy, 422, 299, 16, 16) && !dnarrowp_.empty()) ? dnarrowp_ : dnarrow_;
        draw_uil_scrollbar(fb, tf, b_up, b_dn, wslider_, 422, 90, 225,
                           std::clamp(briefing_scroll, 0, max_bscroll), max_bscroll, 14);
        draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 274, 342, 72, 22,
                        tr_or(gd, "Done", "Done"), umx, umy, mouse_down, true);
    } else if (screen == AppScreen::HelpModal) {
        // Help.uil: GROUPBOX(50,50,450,300) Black/Red + TitleHelp + Key1..Key7 + ResumeMission(425,320,60,20)
        darken_all(fb);
        fb.fill_rect(tf.sx(50), tf.sy(50), tf.sx(500), tf.sy(350), 0, full);
        fb.draw_rect_outline(tf.sx(50), tf.sy(50), tf.sx(500) - 1, tf.sy(350) - 1, kUiLightRed, full);
        const uint16_t col_yel = ui_col(gd, "Yellow", col_hi);
        font_small.draw_text_centered(fb, tf.sx(275), tf.sy(90), tr_or(gd, "TitleHelp", "KEYBOARD COMMANDS"), col_yel, full, false);
        const char* k_fallbacks[7] = {
            "G - Guard Mode    S - Stop    X - Scatter",
            "H - View Home Base    E - Select Screen Units",
            "T - Repair Mode    Y - Sell Mode    U - Upgrade",
            "Ctrl+0..9 - Assign Group    0..9 - Select Group",
            "Tab - Select Same Type    N - Next Unit",
            "P - Primary Building    B - Starport Menu",
            "F9..F12 - Bookmarks    Esc - Options Menu",
        };
        for (int i = 0; i < 7; ++i) {
            const std::string kk = "Key" + std::to_string(i + 1);
            font_small.draw_text(fb, tf.sx(85), tf.sy(130.0f + i * 20.0f),
                                 tr_or(gd, kk.c_str(), k_fallbacks[i]), col_yel, full, false);
        }
        draw_uil_button(fb, tf, font_small, gd, UiImage{}, UiImage{}, 405, 318, 80, 20,
                        tr_or(gd, "ResumeMission", "Resume"), umx, umy, mouse_down);
    } else if (screen == AppScreen::ReplayMission && in_game_overlay) {
        // REPLAYM.uil (0x8d7720:250 Skirmish defeat overlay):
        // BARBTTON.BMP(115,200) + ReplayMission(190,214,170) + Yes(158,240,80,20) / No(322,240,80,20)
        darken_all(fb);
        blit_ui_native(fb, tf, bar_btton_.empty() ? box4_ : bar_btton_, 115, 200, true);
        draw_uil_title_ul(fb, tf, font_small, 190, 214, 170,
                          tr_or(gd, "ReplayMission", "Replay mission?"), col_hi);
        draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 158, 240, 80, 20,
                        tr_or(gd, "ConfirmYes", "Yes"), umx, umy, mouse_down);
        draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 322, 240, 80, 20,
                        tr_or(gd, "ConfirmNo", "No"), umx, umy, mouse_down);
    } else if (screen == AppScreen::ScoreScreen || screen == AppScreen::ReplayMission) {
        fb.clear(0);
        const auto& sc = score_summary;
        const uint16_t col_red = ui_col(gd, "Red", ((90 >> 3) << 10) | ((0 >> 3) << 5) | (16 >> 3));

        if (sc.is_skirmish || sc.is_multiplayer || replay_is_skirmish) {
            // Score.uil + 0x43d7e0 + 0x43dcb0:
            // SCOREMP.TGA (0x43d7e0:19-23 replaces scoreui and deletes MoonSpin!) + up to 8 rows at 24px stride sorted by finish_order
            blit_ui_img(fb, tf, bg_score_mp_.empty() ? bg_score_ : bg_score_mp_, 0, 0, 640, 400);
            draw_uil_title_ul(fb, tf, font_small, 20, 20, 600,
                              sc.is_multiplayer
                                  ? tr_or(gd, "TitleMultiScore", "MULTIPLAYER GAME RESULTS")
                                  : tr_or(gd, "TitlePracticeScore", "PRACTICE GAME RESULTS"),
                              kUiWhite);

            font_small.draw_text_centered(fb, tf.sx(87 + 75),  tf.sy(53), tr_or(gd, "PlayerNames", "Player"),     kUiWhite, full, false);
            font_small.draw_text_centered(fb, tf.sx(235 + 66), tf.sy(53), tr_or(gd, "Casualties", "Casualties"),  kUiWhite, full, false);
            font_small.draw_text_centered(fb, tf.sx(368 + 62), tf.sy(53), tr_or(gd, "Buildings", "Buildings"),    kUiWhite, full, false);
            font_small.draw_text_centered(fb, tf.sx(492 + 30), tf.sy(53), tr_or(gd, "Spice", "Spice"),            kUiWhite, full, false);

            font_small.draw_text_centered(fb, tf.sx(235 + 34), tf.sy(77), tr_or(gd, "Inflicted", "Inflicted"),    kUiWhite, full, false);
            font_small.draw_text_centered(fb, tf.sx(304 + 32), tf.sy(77), tr_or(gd, "Received", "Received"),      kUiWhite, full, false);
            font_small.draw_text_centered(fb, tf.sx(368 + 30), tf.sy(77), tr_or(gd, "Lost", "Lost"),              kUiWhite, full, false);
            font_small.draw_text_centered(fb, tf.sx(428 + 32), tf.sy(77), tr_or(gd, "Destroyed", "Destroyed"),    kUiWhite, full, false);
            font_small.draw_text_centered(fb, tf.sx(492 + 29), tf.sy(77), tr_or(gd, "Harvested", "Harvested"),    kUiWhite, full, false);

            std::vector<const SideScoreRow*> sorted_rows;
            for (const auto& sr : sc.side_rows) {
                if (sr.active) sorted_rows.push_back(&sr);
            }
            std::stable_sort(sorted_rows.begin(), sorted_rows.end(),
                             [](const SideScoreRow* a, const SideScoreRow* b) {
                                 return a->finish_order < b->finish_order;
                             });

            int row_idx = 0;
            for (const SideScoreRow* srp : sorted_rows) {
                const auto& sr = *srp;
                const float ry = 101.0f + row_idx * 24.0f;
                const int hid = sr.house % 3;
                if (!mp_icon_[hid].empty()) {
                    blit_ui_native(fb, tf, mp_icon_[hid], 87, ry + 1.0f, true);
                }
                char ncol_key[24];
                std::snprintf(ncol_key, sizeof(ncol_key), "NetColour%d", sr.colour_idx & 7);
                const uint16_t name_col = ui_col(gd, ncol_key, col_hi);
                const std::string disp_name = sr.is_ai ? tr_or(gd, "UI_Computer", "Computer") : sr.name;
                // 0x43dcb0:360,410: name_%d is centered in (113, ry, 124, 24) -> center x = 175
                font_small.draw_text_centered(fb, tf.sx(113 + 62), tf.sy(ry + 5.0f), disp_name, name_col, full, false);
                font_small.draw_text_centered(fb, tf.sx(235 + 34), tf.sy(ry + 5.0f), std::to_string(sr.units_killed),    col_lgrey, full, false);
                font_small.draw_text_centered(fb, tf.sx(304 + 32), tf.sy(ry + 5.0f), std::to_string(sr.units_lost),      col_lgrey, full, false);
                font_small.draw_text_centered(fb, tf.sx(368 + 30), tf.sy(ry + 5.0f), std::to_string(sr.bldgs_lost),      col_lgrey, full, false);
                font_small.draw_text_centered(fb, tf.sx(428 + 32), tf.sy(ry + 5.0f), std::to_string(sr.bldgs_killed),    col_lgrey, full, false);
                font_small.draw_text_centered(fb, tf.sx(492 + 29), tf.sy(ry + 5.0f), std::to_string(sr.spice_harvested), col_lgrey, full, false);
                if (++row_idx >= 8) break;
            }

            const float sk_mx = (screen == AppScreen::ScoreScreen) ? umx : -999.0f;
            const float sk_my = (screen == AppScreen::ScoreScreen) ? umy : -999.0f;
            draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 533, 367, 72, 22,
                            tr_or(gd, "Continue2", "Continue.."), sk_mx, sk_my, mouse_down, true);

            if (screen == AppScreen::ReplayMission) {
                darken_all(fb);
                blit_ui_native(fb, tf, bar_btton_.empty() ? box4_ : bar_btton_, 115, 200, true);
                draw_uil_title_ul(fb, tf, font_small, 190, 214, 170,
                                  tr_or(gd, "ReplayMission", "Replay mission?"), col_hi);
                draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 158, 240, 80, 20,
                                tr_or(gd, "ConfirmYes", "Yes"), umx, umy, mouse_down);
                draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 322, 240, 80, 20,
                                tr_or(gd, "ConfirmNo", "No"), umx, umy, mouse_down);
            }
        } else {
            // Score_1.uil + 0x43d876 + 0x43ec70 + 0x43f030 + 0x43fc00 + 0x43fc90:
            // Sequential 6-row count-up (+1 pt / 16.67ms + SCORTIK1.WAV, 2000ms pauses, Red crimson points,
            // pool-share bar widths at (265, by+2), and HS_TABLE revealed upon completion!)
            step_score_anim(now_ms, audio);

            blit_ui_img(fb, tf, bg_score_.empty() ? bg_title_ : bg_score_, 0, 0, 640, 400);
            const int our_h = std::clamp<int>(sc.house, 0, 2);
            const int enm_h = std::clamp<int>(sc.enemy_house, 0, 2);

            if (!score_crest_[our_h].empty()) {
                blit_ui_opaque(fb, tf, score_crest_[our_h], 16, 12);
            }
            if (!moon_spin_.empty() && moon_spin_.width >= 75) {
                const int nf = std::max(1, moon_spin_.width / 75);
                const int f = static_cast<int>((now_ms / 100u) % static_cast<uint64_t>(nf));
                blit_ui_subimg(fb, tf, moon_spin_, f * 75, 0, 75, 75, 499, 16, 75, 75, true);
            }

            // CTextBox::Draw (0x48bb10:64): left-aligned TEXTBOX_L / TEXTBOX_L_UL add +5px x-pad and +2px y-pad
            draw_uil_left_ul(fb, tf, font_small, 185, 22,  tr_or(gd, "UnitScore", "Units Destroyed"), col_hi);
            draw_uil_left_ul(fb, tf, font_small, 185, 82,  tr_or(gd, "BuildingScore", "Buildings Destroyed"), col_hi);
            draw_uil_left_ul(fb, tf, font_small, 185, 142, tr_or(gd, "SpiceScore", "Spice Harvested"), col_hi);

            const std::string lbl_you = tr_or(gd, "YourScore", "You");
            const std::string lbl_enm = tr_or(gd, "EnemyScore", "Enemy");
            font_small.draw_text(fb, tf.sx(185), tf.sy(42),  lbl_you, col_norm, full, false);
            font_small.draw_text(fb, tf.sx(185), tf.sy(62),  lbl_enm, col_norm, full, false);
            font_small.draw_text(fb, tf.sx(185), tf.sy(102), lbl_you, col_norm, full, false);
            font_small.draw_text(fb, tf.sx(185), tf.sy(122), lbl_enm, col_norm, full, false);
            font_small.draw_text(fb, tf.sx(185), tf.sy(162), lbl_you, col_norm, full, false);
            font_small.draw_text(fb, tf.sx(185), tf.sy(182), lbl_enm, col_norm, full, false);

            auto draw_scbox_row = [&](float by, int cur_step, int pool_max, const UiImage& bar_img, bool is_player_row) {
                blit_ui_native(fb, tf, scbox_, 263, by, true);
                if (cur_step > 0 && pool_max > 0 && !bar_img.empty()) {
                    const int bw = std::clamp((cur_step * 100) / pool_max, 1, 100);
                    blit_ui_subimg(fb, tf, bar_img, 0, 0, std::min(bar_img.width, bw), bar_img.height,
                                   265, by + 2.0f, static_cast<float>(bw), 16.0f, true);
                }
                // score_1.uil: TEXTBOX_L at (375, by+2, 50, 16) with "EnterText ZERO" in Red (x = 375+5 = 380, y = by+4)
                const int disp_pts = scaled_campaign_pts(cur_step, sc.score_mult, is_player_row, sc.victory);
                font_small.draw_text(fb, tf.sx(380), tf.sy(by + 4.0f), std::to_string(disp_pts), col_red, full, false);
            };

            draw_scbox_row(38,  score_cur_pts_[0], 150, score_u1_[our_h], true);
            draw_scbox_row(58,  score_cur_pts_[1], 150, score_u2_[enm_h], false);
            draw_scbox_row(98,  score_cur_pts_[2], 100, score_b1_[our_h], true);
            draw_scbox_row(118, score_cur_pts_[3], 100, score_b2_[enm_h], false);
            draw_scbox_row(158, score_cur_pts_[4],  50, score_s1_[our_h], true);
            draw_scbox_row(178, score_cur_pts_[5],  50, score_s2_[enm_h], false);

            // 0x43f98f..0x43fa29: ZERO kBonusTable; enemy rows & theirScore undivided;
            // player ourScore = (our_u_disp + our_b_disp + our_s_disp) / (victory ? 1 : 2)
            const int lose_div = sc.victory ? 1 : 2;
            const int our_u_disp = scaled_campaign_pts(score_cur_pts_[0], sc.score_mult, true, sc.victory);
            const int enm_u_disp = scaled_campaign_pts(score_cur_pts_[1], sc.score_mult, false, sc.victory);
            const int our_b_disp = scaled_campaign_pts(score_cur_pts_[2], sc.score_mult, true, sc.victory);
            const int enm_b_disp = scaled_campaign_pts(score_cur_pts_[3], sc.score_mult, false, sc.victory);
            const int our_s_disp = scaled_campaign_pts(score_cur_pts_[4], sc.score_mult, true, sc.victory);
            const int enm_s_disp = scaled_campaign_pts(score_cur_pts_[5], sc.score_mult, false, sc.victory);
            const int our_tot = (our_u_disp + our_b_disp + our_s_disp) / lose_div;
            const int enm_tot = enm_u_disp + enm_b_disp + enm_s_disp;

            // Score_1.uil: labels Total/Yours/Enemies in Red; ourScore/theirScore at (525,160/180) in JHighLightText
            draw_uil_left_ul(fb, tf, font_small, 440, 142, tr_or(gd, "Total", "Score"), col_red);
            font_small.draw_text(fb, tf.sx(440), tf.sy(162), tr_or(gd, "Yours", "Yours"),     col_red, full, false);
            font_small.draw_text(fb, tf.sx(440), tf.sy(182), tr_or(gd, "Enemies", "Enemy's"), col_red, full, false);
            font_small.draw_text(fb, tf.sx(530), tf.sy(162), std::to_string(our_tot), col_hi, full, false);
            font_small.draw_text(fb, tf.sx(530), tf.sy(182), std::to_string(enm_tot), col_hi, full, false);

            // 0x43fc90.c + 0x48bb10:64 (+5px left pad, +2px top pad inside HS_TABLE.BMP grid [90,209,358,447,499,577])
            if (score_hs_revealed_) {
                if (!hs_table_.empty()) {
                    blit_ui_native(fb, tf, hs_table_, 90, 233, true);
                }
                font_small.draw_text_centered(fb, tf.sx(90 + 205), tf.sy(222),
                                              tr_or(gd, "SS_HighScore", "EMPEROR'S HIGH SCORES"), kUiWhite, full, false);
                font_small.draw_text(fb, tf.sx(115), tf.sy(237), tr_or(gd, "SS_Name", "Name"),       kUiWhite, full, false);
                font_small.draw_text(fb, tf.sx(215), tf.sy(237), tr_or(gd, "SS_Rating", "Rank"),     kUiWhite, full, false);
                font_small.draw_text(fb, tf.sx(375), tf.sy(237), tr_or(gd, "SS_House", "House"),     kUiWhite, full, false);
                font_small.draw_text(fb, tf.sx(455), tf.sy(237), tr_or(gd, "SS_Mission", "Mis"),     kUiWhite, full, false);
                font_small.draw_text(fb, tf.sx(505), tf.sy(237), tr_or(gd, "SS_Score", "Score"),     kUiWhite, full, false);

                for (int i = 0; i < 6; ++i) {
                    const auto& hs = high_scores[i];
                    if (!hs.valid) continue;
                    const float ry = 252.0f + i * 15.0f;
                    const bool is_cur = (active_high_score_slot == i);
                    const uint16_t rcol = kUiWhite;  // 0x43fc90: all 6 rows render in uniform White
                    font_small.draw_text(fb, tf.sx(95),  tf.sy(ry), std::to_string(i + 1), rcol, full, false);
                    font_small.draw_text(fb, tf.sx(115), tf.sy(ry), hs.name, rcol, full, false);
                    if (is_cur && edit_focus == UiEditFocus::HighScoreName && ((now_ms / 400u) & 1u) == 0) {
                        const int cx0 = tf.sx(115) + (hs.name.empty() ? 0 : (font_small.measure_text(hs.name) + 1));
                        const int cy = tf.sy(ry) + font_small.height() - 3;
                        fb.draw_hline(cx0, cx0 + 4, cy - 1, rcol, full);
                        fb.draw_hline(cx0, cx0 + 4, cy, rcol, full);
                    }
                    const std::string rk = "Rank" + std::to_string(std::min<int>(11, hs.rank_idx) + 1);
                    font_small.draw_text(fb, tf.sx(215), tf.sy(ry), tr_or(gd, rk.c_str(), "Sand Flea"), rcol, full, false);
                    const char* hk = (hs.house == 1) ? "Harkonnen" : (hs.house == 2) ? "Ordos" : "Atreides";
                    font_small.draw_text(fb, tf.sx(375), tf.sy(ry), tr_or(gd, hk, hk), rcol, full, false);
                    font_small.draw_text(fb, tf.sx(455), tf.sy(ry), std::to_string(hs.mission_num), rcol, full, false);
                    font_small.draw_text(fb, tf.sx(505), tf.sy(ry), std::to_string(hs.score), rcol, full, false);
                }
            }

            const float sc_mx = (screen == AppScreen::ScoreScreen) ? umx : -999.0f;
            const float sc_my = (screen == AppScreen::ScoreScreen) ? umy : -999.0f;
            draw_uil_button(fb, tf, font_small, gd, rbut4_up_, rbut4_dn_, 533, 367, 72, 22,
                            tr_or(gd, "Continue2", "Continue.."), sc_mx, sc_my, mouse_down, true);

            if (screen == AppScreen::ReplayMission) {
                // Replay.uil: Barbtton modal -> ConfirmYes (RestartGame) / ConfirmNo (Globe same mission)
                darken_all(fb);
                blit_ui_native(fb, tf, bar_btton_.empty() ? box4_ : bar_btton_, 156, 175, true);
                draw_uil_title_ul(fb, tf, font_small, 176, 189, 288,
                                  tr_or(gd, "ReplayMission", "Replay Mission?"), col_hi);
                draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 224, 215, 80, 20,
                                tr_or(gd, "ConfirmYes", "Yes"), umx, umy, mouse_down);
                draw_uil_button(fb, tf, font_small, gd, but8_up_, but8_dn_, 336, 215, 80, 20,
                                tr_or(gd, "ConfirmNo", "No"), umx, umy, mouse_down);
            }
        }
    }

    // 0x4712c0 + 0x472159 + 0x48cbf0 / 0x48bb10 CToolTip hover overlay (Black fill, Yellow 1px border & text)
    if (now_ms >= tooltip_hover_start_ms_ ||
        std::abs(umx - tooltip_last_umx_) > 1.5f || std::abs(umy - tooltip_last_umy_) > 1.5f) {
        update_tooltip_hover(umx, umy, now_ms, mouse_down, gd);
    }
    tooltip_bx0_ = tooltip_by0_ = tooltip_bx1_ = tooltip_by1_ = 0;
    if (tooltip_visible_ && !tooltip_text_.empty()) {
        const uint16_t col_tip_yel = ui_col(gd, "Yellow", rgb555(31, 31, 0));
        const int tw_px = font_small.measure_text(tooltip_text_);
        const float box_uw = static_cast<float>(std::max(16, static_cast<int>(std::ceil(tw_px / std::max(0.01f, tf.scale))) + 10));
        const float box_uh = 20.0f;
        const float wcy = 0.5f * (tooltip_wy0_ + tooltip_wy1_);
        float tip_ux = umx;
        float tip_uy = (wcy < 200.0f) ? (umy + 20.0f) : (umy - 25.0f);
        if (tip_ux < 0.0f) tip_ux = 0.0f;
        if (tip_uy < 0.0f) tip_uy = 0.0f;
        if (tip_ux + box_uw > 640.0f) tip_ux = std::max(0.0f, 639.0f - box_uw);
        if (tip_uy + box_uh > 400.0f) tip_uy = 379.0f;

        const int bx0 = tf.sx(tip_ux);
        const int by0 = tf.sy(tip_uy);
        const int bx1 = tf.sx(tip_ux + box_uw) - 1;
        const int by1 = tf.sy(tip_uy + box_uh) - 1;
        tooltip_bx0_ = bx0;
        tooltip_by0_ = by0;
        tooltip_bx1_ = bx1;
        tooltip_by1_ = by1;
        fb.fill_rect(bx0, by0, bx1 + 1, by1 + 1, 0, full);
        fb.draw_rect_outline(bx0, by0, bx1, by1, col_tip_yel, full);
        const int tx = tf.sx(tip_ux + 5.0f);
        const int ty = tf.sy(tip_uy + std::floor((box_uh - static_cast<float>(font_small.height())) * 0.5f));
        const ClipRect tclip{bx0 + 1, by0 + 1, bx1, by1};
        font_small.draw_text(fb, tx, ty, tooltip_text_, col_tip_yel, tclip, false);
    }

    // Non-blocking screen fade-in transition (menus.uib fade codes)
    if (fade_mode_ != 0 && fade_start_ms_ != 0 && now_ms >= fade_start_ms_) {
        const uint64_t elapsed = now_ms - fade_start_ms_;
        if (elapsed < 160u) {
            const int a32 = std::clamp(static_cast<int>((elapsed * 32u) / 160u), 4, 32);
            apply_fade_brightness(fb, a32);
        } else {
            fade_mode_ = 0;
        }
    }

    // Authentic MOUSE.R16 cursor ([2] on CampaignMap attack region hover per 0x42c40b, [0] otherwise)
    if (draw_cursor) {
        const int cur_idx = (screen == AppScreen::CampaignMap && globe_hover_attack_) ? 2 : 0;
        const SpriteR16* cur_spr = gd.mouse_r16.get(cur_idx);
        if (!cur_spr) cur_spr = gd.mouse_r16.get(0);
        blit_scaled_cursor(fb, tf, cur_spr, mouse_x, mouse_y);
    }
}

void UiManager::compose_menu_hd(const Framebuffer& src_640, Framebuffer& dst_hd, int scale,
                                const GameData& gd, int mouse_x_640, int mouse_y_640) const {
    const int k = std::clamp(scale, 1, 4);
    const int sw = src_640.width();
    const int sh = src_640.height();
    const int dw = sw * k;
    const int dh = sh * k;
    if (dst_hd.width() != dw || dst_hd.height() != dh) {
        dst_hd.resize(dw, dh);
    }

    // 1. k x k integer nearest-neighbor upscale of the 640x400 pixel-art menu canvas:
    //    keeps 32x32 House crests (A_SMALL), 20x18 Worm/Crate icons (WICON/BICON), & FONT.FNT 100% razor-sharp
    const uint16_t* sbase = src_640.pixels16();
    uint16_t* dbase = dst_hd.pixels16();
    for (int y = 0; y < sh; ++y) {
        const uint16_t* srow = sbase + static_cast<size_t>(y) * sw;
        uint16_t* drow0 = dbase + static_cast<size_t>(y * k) * dw;
        for (int x = 0; x < sw; ++x) {
            const uint16_t px = srow[x];
            uint16_t* p = drow0 + x * k;
            for (int dx = 0; dx < k; ++dx) p[dx] = px;
        }
        for (int dy = 1; dy < k; ++dy) {
            std::memcpy(drow0 + static_cast<size_t>(dy) * dw, drow0, static_cast<size_t>(dw) * sizeof(uint16_t));
        }
    }

    // 2. Super-sample full-map miniature preview directly at true HD resolution (e.g. 264x264 @ 3x, 352x352 @ 4x)
    if (k > 1 && (screen == AppScreen::SkirmishSetup || screen == AppScreen::MpHostSetup || screen == AppScreen::MpClientSetup)) {
        int ux0 = 0, uy0 = 0, uw = 0, uh = 0;
        std::string mcode;
        if (screen == AppScreen::SkirmishSetup && !skirmish_maps.empty() &&
            selected_skirmish_idx >= 0 && selected_skirmish_idx < static_cast<int>(skirmish_maps.size())) {
            mcode = skirmish_maps[selected_skirmish_idx];
            ux0 = 28; uy0 = 122; uw = 88; uh = 88;
        } else if (screen == AppScreen::MpHostSetup) {
            mcode = mp_session ? mp_session->map_code()
                               : (skirmish_maps.empty() ? "2PLAY1" : skirmish_maps[selected_skirmish_idx % skirmish_maps.size()]);
            ux0 = 342; uy0 = 178; uw = 140; uh = 140;   // lobby_preview_rect
        } else if (screen == AppScreen::MpClientSetup) {
            mcode = mp_session ? mp_session->map_code()
                               : (skirmish_maps.empty() ? "2PLAY1" : skirmish_maps[selected_skirmish_idx % skirmish_maps.size()]);
            ux0 = 342; uy0 = 178; uw = 140; uh = 140;   // lobby_preview_rect
        }

        if (!mcode.empty()) {
            ensure_map_preview(mcode, gd);
            if (cached_preview_w_ > 0 && cached_preview_h_ > 0 && !cached_preview_px_.empty()) {
                int fade_a32 = 32;
                const uint64_t now_ms = SDL_GetTicks();
                if (fade_mode_ != 0 && fade_start_ms_ != 0 && now_ms >= fade_start_ms_ && (now_ms - fade_start_ms_) < 160u) {
                    fade_a32 = std::clamp(static_cast<int>(((now_ms - fade_start_ms_) * 32u) / 160u), 4, 32);
                }
                const ClipRect full_hd{0, 0, dw, dh};
                dst_hd.fill_rect(ux0 * k, uy0 * k, (ux0 + uw) * k, (uy0 + uh) * k, rgb555(2, 2, 2), full_hd);

                const int max_pw = uw * k;
                const int max_ph = uh * k;
                int rw = max_pw;
                int rh = std::max(1, (max_pw * cached_preview_h_ + cached_preview_w_ / 2) / cached_preview_w_);
                if (rh > max_ph) {
                    rh = max_ph;
                    rw = std::max(1, (max_ph * cached_preview_w_ + cached_preview_h_ / 2) / cached_preview_h_);
                }
                const int rx0 = ux0 * k + (max_pw - rw) / 2;
                const int ry0 = uy0 * k + (max_ph - rh) / 2;

                for (int y = 0; y < rh; ++y) {
                    const int py = ry0 + y;
                    if (py < 0 || py >= dh) continue;
                    const int sy0 = (y * cached_preview_h_) / rh;
                    const int sy1 = std::max(sy0 + 1, std::min(cached_preview_h_, ((y + 1) * cached_preview_h_ + rh - 1) / rh));
                    uint16_t* drow = dbase + static_cast<size_t>(py) * dw;
                    for (int x = 0; x < rw; ++x) {
                        const int px = rx0 + x;
                        if (px < 0 || px >= dw) continue;
                        const int sx0 = (x * cached_preview_w_) / rw;
                        const int sx1 = std::max(sx0 + 1, std::min(cached_preview_w_, ((x + 1) * cached_preview_w_ + rw - 1) / rw));
                        int sr = 0, sg = 0, sb = 0, cnt = 0;
                        for (int sy = sy0; sy < sy1; ++sy) {
                            const uint16_t* psrow = cached_preview_px_.data() + static_cast<size_t>(sy) * cached_preview_w_;
                            for (int sx = sx0; sx < sx1; ++sx) {
                                const uint16_t p = psrow[sx];
                                sr += (p >> 10) & 31;
                                sg += (p >> 5) & 31;
                                sb += p & 31;
                                ++cnt;
                            }
                        }
                        if (cnt > 0) {
                            int r5 = (sr + cnt / 2) / cnt;
                            int g5 = (sg + cnt / 2) / cnt;
                            int b5 = (sb + cnt / 2) / cnt;
                            if (fade_a32 < 32) {
                                r5 = (r5 * fade_a32) >> 5;
                                g5 = (g5 * fade_a32) >> 5;
                                b5 = (b5 * fade_a32) >> 5;
                            }
                            drow[px] = rgb555(r5, g5, b5);
                        }
                    }
                }
                // Crisp HD tactical diamond markers for true starting spawn flags
                const int mrad = std::max(3, k + 1);
                if (screen == AppScreen::SkirmishSetup)   // the MP lobby draws its start-position marks below
                for (const auto& sp : cached_preview_spawns_) {
                    const int cx = rx0 + (sp.first * rw) / cached_preview_w_;
                    const int cy = ry0 + (sp.second * rh) / cached_preview_h_;
                    for (int oy = -mrad; oy <= mrad; ++oy) {
                        for (int ox = -mrad; ox <= mrad; ++ox) {
                            const int md = std::abs(ox) + std::abs(oy);
                            if (md > mrad) continue;
                            const int px = cx + ox, py = cy + oy;
                            if (px < rx0 || px >= rx0 + rw || py < ry0 || py >= ry0 + rh) continue;
                            if (px < 0 || px >= dw || py < 0 || py >= dh) continue;
                            int r5 = 2, g5 = 2, b5 = 2;
                            if (md <= 1) { r5 = 31; g5 = 31; b5 = 31; }
                            else if (md < mrad) { r5 = 6; g5 = 30; b5 = 10; }
                            if (fade_a32 < 32) {
                                r5 = (r5 * fade_a32) >> 5;
                                g5 = (g5 * fade_a32) >> 5;
                                b5 = (b5 * fade_a32) >> 5;
                            }
                            dbase[static_cast<size_t>(py) * dw + px] = rgb555(r5, g5, b5);
                        }
                    }
                }
                if (screen != AppScreen::SkirmishSetup) {
                    const auto marks = lobby_spawn_marks(gd);
                    const int s_hd = std::max(1, k - 1);
                    for (int pass = 0; pass < 2; ++pass) {
                        for (size_t i = 0; i < cached_preview_spawns_.size(); ++i) {
                            const bool occ_or_hov = (marks[i].state != 0 || static_cast<int>(i) == preview_hover_spawn_);
                            if ((pass == 0) == occ_or_hov) continue;
                            const auto& sp = cached_preview_spawns_[i];
                            draw_spawn_mark(dst_hd, rx0 + (sp.first * rw) / cached_preview_w_, ry0 + (sp.second * rh) / cached_preview_h_,
                                            s_hd, marks[i].state, marks[i].focused, static_cast<int>(i) == preview_hover_spawn_,
                                            lobby_spawn_display_num(static_cast<int>(i)),
                                            rx0, ry0, rx0 + rw, ry0 + rh);
                        }
                    }
                }
            }
        }
    }

    // 2.2 Crisp native-res HD roster house emblems (23x23 MP_* drawn directly at 11*k px instead of 3x upscaled 11px)
    if (k > 1 && mp_session && (screen == AppScreen::MpHostSetup || screen == AppScreen::MpClientSetup)) {
        const auto& sls = mp_session->slots();
        int row_y = static_cast<int>(kLobbyRowTop);
        const int esz = 11 * k;
        for (int s = 0; s < 8 && row_y <= kLobbyRowLast; ++s) {
            if (!sls[s].occupied || sls[s].is_ai) continue;
            const int hid = sls[s].house % 3;
            if (!mp_icon_[hid].empty()) {
                blit_ui_emblem_smooth(dst_hd, mp_icon_[hid], 32 * k, row_y * k, esz, esz);
            }
            row_y += static_cast<int>(kLobbyRowH);
        }
        for (int a = 0; a < mp_session->ai_players() && row_y <= kLobbyRowLast; ++a) {
            const uint8_t ah = mp_session->ai_house(a);
            if (ah < 3u && !mp_icon_[ah].empty()) {
                blit_ui_emblem_smooth(dst_hd, mp_icon_[ah], 32 * k, row_y * k, esz, esz);
            }
            row_y += static_cast<int>(kLobbyRowH);
        }
    }

    // 2.5 Re-blit active Tooltip from src_640 above the HD map preview so tooltips are never clipped/covered on the left
    if (tooltip_visible_ && !tooltip_text_.empty() && tooltip_bx1_ >= tooltip_bx0_ && tooltip_by1_ >= tooltip_by0_) {
        const int tx0 = std::clamp(tooltip_bx0_, 0, sw - 1);
        const int ty0 = std::clamp(tooltip_by0_, 0, sh - 1);
        const int tx1 = std::clamp(tooltip_bx1_, tx0, sw - 1);
        const int ty1 = std::clamp(tooltip_by1_, ty0, sh - 1);
        for (int y = ty0; y <= ty1; ++y) {
            const uint16_t* srow = sbase + static_cast<size_t>(y) * sw;
            for (int dy = 0; dy < k; ++dy) {
                uint16_t* drow = dbase + static_cast<size_t>(y * k + dy) * dw;
                for (int x = tx0; x <= tx1; ++x) {
                    const uint16_t px = srow[x];
                    uint16_t* p = drow + x * k;
                    for (int dx = 0; dx < k; ++dx) p[dx] = px;
                }
            }
        }
    }

    // 3. Crisp k x k integer-scaled MOUSE.R16 cursor ([2] on CampaignMap attack region hover per 0x42c40b, [0] otherwise)
    UiTransform hd_tf{};
    hd_tf.ox = 0;
    hd_tf.oy = 0;
    hd_tf.scale = static_cast<float>(k);
    const int cur_idx = (screen == AppScreen::CampaignMap && globe_hover_attack_) ? 2 : 0;
    const SpriteR16* cur_spr = gd.mouse_r16.get(cur_idx);
    if (!cur_spr) cur_spr = gd.mouse_r16.get(0);
    blit_scaled_cursor(dst_hd, hd_tf, cur_spr, mouse_x_640 * k, mouse_y_640 * k);
}

void UiManager::render_loading_screen(Framebuffer& fb, const GameData& gd, const DuneFont& font_small) const {
    // Loading.uil: 640x400 Black + DarkRed Loading(220,175,200,25) + KeylistTitle + Key1..Key7 + Copyright
    fb.clear(0);
    const ClipRect full{0, 0, fb.width(), fb.height()};
    const UiTransform tf = UiTransform::compute(fb.width(), fb.height(), false);
    const uint16_t col_yel = ui_col(gd, "Yellow", kUiHighLightText);
    fb.fill_rect(tf.sx(220), tf.sy(175), tf.sx(420), tf.sy(200), kUiDarkRed, full);
    fb.draw_rect_outline(tf.sx(220), tf.sy(175), tf.sx(420) - 1, tf.sy(200) - 1, kUiLightRed, full);
    font_small.draw_text_centered(fb, tf.sx(320), tf.sy(182), tr_or(gd, "Loading", "Loading..."), col_yel, full, false);
    font_small.draw_text_centered(fb, tf.sx(320), tf.sy(70), tr_or(gd, "KeylistTitle", "KEYBOARD SHORTCUTS"), col_yel, full, false);
    for (int i = 0; i < 7; ++i) {
        const float ky = (i < 3) ? (100.0f + i * 20.0f) : (215.0f + (i - 3) * 20.0f);
        const std::string kk = "Key" + std::to_string(i + 1);
        const std::string kv = gd.get_text(kk);
        if (!kv.empty()) {
            font_small.draw_text_centered(fb, tf.sx(320), tf.sy(ky), kv, col_yel, full, false);
        }
    }
    const std::string linfo = gd.get_text("LoadingInfo");
    if (!linfo.empty()) font_small.draw_text_centered(fb, tf.sx(320), tf.sy(350), linfo, col_yel, full, false);
    const std::string copy = gd.get_text("Copyright");
    if (!copy.empty()) font_small.draw_text_centered(fb, tf.sx(320), tf.sy(370), copy, col_yel, full, false);
}

void UiManager::render_win_lose_box(Framebuffer& fb, const GameData& gd, const DuneFont& font_small, bool victory) const {
    // Win.uil / lose.uil (0x8d7720:93,247): YOUWIN.BMP at (192,139) + WinMessage/LoseMessage at (235,185),
    // scaled proportionally on HD viewports while keeping surrounding battlefield crisp
    const int w = fb.width();
    const int h = fb.height();
    if (w > 640 || h > 400) {
        const UiTransform tf_hd = UiTransform::compute(w, h, false);
        Framebuffer ov_fb(640, 400);
        uint16_t* ov_px = ov_fb.pixels16();
        const uint16_t* fb_px = fb.pixels16();
        for (int sy = 0; sy < 400; ++sy) {
            const int py = std::clamp(tf_hd.sy(static_cast<float>(sy) + 0.5f), 0, h - 1);
            const uint16_t* srow = fb_px + static_cast<size_t>(py) * w;
            uint16_t* drow = ov_px + static_cast<size_t>(sy) * 640;
            for (int sx = 0; sx < 640; ++sx) {
                const int px = std::clamp(tf_hd.sx(static_cast<float>(sx) + 0.5f), 0, w - 1);
                drow[sx] = static_cast<uint16_t>(srow[px] | 0x8000u);
            }
        }
        render_win_lose_box(ov_fb, gd, font_small, victory);
        uint16_t* dst_px = fb.pixels16();
        const int x0 = std::max(0, tf_hd.ox);
        const int y0 = std::max(0, tf_hd.oy);
        const int x1 = std::min(w, tf_hd.ox + tf_hd.view_w);
        const int y1 = std::min(h, tf_hd.oy + tf_hd.view_h);
        for (int dy = y0; dy < y1; ++dy) {
            const int sy = std::clamp(((dy - tf_hd.oy) * 400) / std::max(1, tf_hd.view_h), 0, 399);
            const uint16_t* srow = ov_px + static_cast<size_t>(sy) * 640;
            uint16_t* drow = dst_px + static_cast<size_t>(dy) * w;
            for (int dx = x0; dx < x1; ++dx) {
                const int sx = std::clamp(((dx - tf_hd.ox) * 640) / std::max(1, tf_hd.view_w), 0, 639);
                const uint16_t p = srow[sx];
                if ((p & 0x8000u) == 0u) {
                    drow[dx] = p;
                }
            }
        }
        return;
    }
    const UiTransform tf = UiTransform::compute(w, h, true);
    const uint16_t col_hi = ui_col(gd, "JHighLightText", kUiHighLightText);
    if (!youwin_box_.empty()) {
        blit_ui_native(fb, tf, youwin_box_, 192, 139, true);
    } else if (!box4_.empty()) {
        blit_ui_native(fb, tf, box4_, 200, 140, true);
    }
    const std::string msg = victory
                                ? tr_or(gd, "WinMessage", "Mission Accomplished")
                                : tr_or(gd, "LoseMessage", "Mission Failed");
    draw_uil_title_ul(fb, tf, font_small, 235, 185, 164, msg, col_hi);
}

void UiManager::handle_wheel(int wheel_y) {
    if (screen == AppScreen::SkirmishSetup || screen == AppScreen::MpHostSetup) {
        const int max_s = std::max(0, static_cast<int>(skirmish_maps.size()) - 7);
        skirmish_map_scroll = std::clamp(skirmish_map_scroll - wheel_y, 0, max_s);
    } else if (screen == AppScreen::LanLobby && mp_session) {
        const int max_s = std::max(0, static_cast<int>(mp_session->discovered_rooms().size()) - 6);
        mp_room_scroll = std::clamp(mp_room_scroll - wheel_y, 0, max_s);
    } else if (screen == AppScreen::SoundJukebox) {
        const int max_s = std::max(0, static_cast<int>(music_tracks.size()) - 8);
        track_list_scroll = std::clamp(track_list_scroll - wheel_y, 0, max_s);
    } else if (screen == AppScreen::LoadSaveMenu) {
        const int max_s = std::max(0, static_cast<int>(save_entries.size()) - 8);
        save_list_scroll = std::clamp(save_list_scroll - wheel_y, 0, max_s);
    } else if (screen == AppScreen::MissionBriefing) {
        briefing_scroll = std::clamp(briefing_scroll - wheel_y, 0, std::max(0, max_briefing_scroll));
    }
}

UiAction UiManager::handle_click(int mx, int my, int w, int h, AudioEngine* audio) {
    const UiTransform tf = UiTransform::compute(w, h, false);
    float umx = 0.0f, umy = 0.0f;
    tf.to_ui(mx, my, umx, umy);

    const bool click_in_game = in_game_overlay || (screen == AppScreen::Playing);
    auto click_sfx = [&]() {
        if (audio) audio->play_ui_click_sfx("BUTTON1.WAV", click_in_game);
    };

    if (screen != AppScreen::SkirmishSetup && screen != AppScreen::LoadSaveMenu &&
        screen != AppScreen::ScoreScreen && screen != AppScreen::LanLobby &&
        screen != AppScreen::DirectIpMenu && screen != AppScreen::InetLogin &&
        screen != AppScreen::InetLobby && screen != AppScreen::MpPasswordModal &&
        screen != AppScreen::MpHostSetup && screen != AppScreen::MpClientSetup) {
        edit_focus = UiEditFocus::None;
    }

    if (screen == AppScreen::MainMenu) {
        if (in_ui_rect(umx, umy, 12, 364, 148, 31)) {
            click_sfx();
            credits_start_ms_ = SDL_GetTicks();
            transition_to(AppScreen::Credits);
        } else if (in_ui_rect(umx, umy, 250, 170, 140, 20)) {
            click_sfx();
            difficulty_from_loadmis = false;
            transition_to(AppScreen::DifficultySelect);
        } else if (in_ui_rect(umx, umy, 250, 195, 140, 20)) {
            click_sfx();
            open_load_save_menu(LoadSaveMode::Load, AppScreen::MainMenu, false);
        } else if (in_ui_rect(umx, umy, 250, 220, 140, 20)) {
            click_sfx();
            transition_to(AppScreen::MissionSelect);
        } else if (in_ui_rect(umx, umy, 250, 245, 140, 20)) {
            click_sfx();
            transition_to(AppScreen::MultiplayerType);
        } else if (in_ui_rect(umx, umy, 250, 270, 140, 20)) {
            click_sfx();
            return {UiActionType::ReplayIntro, {}, {}, 0, 0, 0};
        } else if (in_ui_rect(umx, umy, 250, 295, 140, 20)) {
            click_sfx();
            in_game_overlay = false;
            return_screen = AppScreen::MainMenu;
            transition_to(AppScreen::DisplayOptions);
        } else if (in_ui_rect(umx, umy, 250, 320, 140, 20)) {
            click_sfx();
            return {UiActionType::QuitGame, {}, {}, 0, 0, 0};
        }
    } else if (screen == AppScreen::Credits) {
        click_sfx();
        transition_to(AppScreen::MainMenu);
    } else if (screen == AppScreen::MultiplayerType) {
        if (in_ui_rect(umx, umy, 250, 195, 140, 20)) {
            click_sfx();
            edit_focus = UiEditFocus::InetHandle;
            transition_to(AppScreen::InetLogin);
        } else if (in_ui_rect(umx, umy, 250, 220, 140, 20)) {
            click_sfx();
            edit_focus = UiEditFocus::SkirmishName;
            transition_to(AppScreen::LanLobby);
            return {UiActionType::StartLanBrowser, {}, {}, selected_house, skirmish_colour, 0};
        } else if (in_ui_rect(umx, umy, 250, 245, 140, 20)) {
            click_sfx();
            edit_focus = UiEditFocus::DirectIpAddr;
            transition_to(AppScreen::DirectIpMenu);
        } else if (in_ui_rect(umx, umy, 250, 270, 140, 20)) {
            click_sfx();
            edit_focus = UiEditFocus::SkirmishName;  // Skirmish.uil EDITBOXFOCUS nameEdit
            transition_to(AppScreen::SkirmishSetup);
        } else if (in_ui_rect(umx, umy, 250, 295, 140, 20)) {
            click_sfx();
            transition_to(AppScreen::MainMenu);
        }
    } else if (screen == AppScreen::LanLobby) {
        if (in_ui_rect(umx, umy, 60, 50, 120, 25)) {
            click_sfx();
            edit_focus = UiEditFocus::SkirmishName;
            return {};
        }
        if (in_ui_rect(umx, umy, 32, 322, 497, 22)) {
            click_sfx();
            edit_focus = UiEditFocus::LobbyChat;
            return {};
        }
        if (in_ui_rect(umx, umy, 535, 322, 72, 22) && !mp_lobby_chat_input.empty()) {
            click_sfx();
            std::string msg = std::move(mp_lobby_chat_input);
            mp_lobby_chat_input.clear();
            return {UiActionType::SendLobbyChat, {}, std::move(msg), 0, 0, 0};
        }
        bool ident_changed = false;
        if (in_ui_rect(umx, umy, 270, 50, 32, 32))      { click_sfx(); selected_house = 0; ident_changed = true; }
        else if (in_ui_rect(umx, umy, 305, 50, 32, 32)) { click_sfx(); selected_house = 2; ident_changed = true; }
        else if (in_ui_rect(umx, umy, 340, 50, 32, 32)) { click_sfx(); selected_house = 1; ident_changed = true; }
        for (int i = 0; i < kNetSwatchCount; ++i) {
            if (in_ui_rect(umx, umy, 440.0f + i * 20.0f, 50, 15, 25)) {
                click_sfx();
                skirmish_colour = i;
                ident_changed = true;
            }
        }
        if (ident_changed && mp_session) {
            mp_session->set_local_identity(player_name.empty() ? "Commander" : player_name,
                                           selected_house % 3,
                                           static_cast<uint8_t>(std::clamp(skirmish_colour, 0, kNetSwatchCount - 1)));
            return {};
        }
        const int n_rooms = mp_session ? static_cast<int>(mp_session->discovered_rooms().size()) : 0;
        const int max_rscr = std::max(0, n_rooms - 6);
        if (in_ui_rect(umx, umy, 34, 116, 265, 90) && n_rooms > 0) {
            const int r = std::clamp(static_cast<int>((umy - 116.0f) / 15.0f), 0, 5);
            const int idx = std::clamp(mp_room_scroll, 0, max_rscr) + r;
            if (idx < n_rooms) { click_sfx(); mp_selected_room_idx = idx; }
        } else if (in_ui_rect(umx, umy, 301, 114, 16, 16)) {
            click_sfx();
            mp_room_scroll = std::max(0, mp_room_scroll - 1);
        } else if (in_ui_rect(umx, umy, 301, 193, 16, 16)) {
            click_sfx();
            mp_room_scroll = std::min(max_rscr, mp_room_scroll + 1);
        } else if (n_rooms > 0 && in_ui_rect(umx, umy, 93, 368, 72, 25)) {
            click_sfx();
            const int ridx = std::clamp(mp_selected_room_idx, 0, n_rooms - 1);
            if (mp_session->discovered_rooms()[ridx].has_password) {
                mp_password_for_host = false;
                mp_room_password.clear();
                edit_focus = UiEditFocus::RoomPassword;
                return_screen = AppScreen::LanLobby;
                screen = AppScreen::MpPasswordModal;
                return {};
            }
            edit_focus = UiEditFocus::None;
            transition_to(AppScreen::MpConnecting);
            return {UiActionType::JoinMpRoom, {}, {}, selected_house, ridx, skirmish_colour};
        } else if (in_ui_rect(umx, umy, 286, 368, 72, 25)) {
            click_sfx();
            edit_focus = UiEditFocus::None;
            transition_to(AppScreen::MultiplayerType);
            return {UiActionType::MpLeaveSession, {}, {}, 0, 0, 0};
        } else if (in_ui_rect(umx, umy, 477, 368, 72, 25)) {
            click_sfx();
            edit_focus = UiEditFocus::LobbyChat;
            transition_to(AppScreen::MpHostSetup);
            return {UiActionType::HostMpRoom, {}, {}, selected_house, 0, skirmish_colour};
        }
    } else if (screen == AppScreen::DirectIpMenu) {
        if (in_ui_rect(umx, umy, 236, 143, 168, 18)) { click_sfx(); edit_focus = UiEditFocus::SkirmishName; }
        else if (in_ui_rect(umx, umy, 236, 178, 168, 18)) { click_sfx(); edit_focus = UiEditFocus::DirectIpAddr; }
        else if (in_ui_rect(umx, umy, 236, 213, 168, 18)) { click_sfx(); edit_focus = UiEditFocus::RoomPassword; }
        else if (in_ui_rect(umx, umy, 250, 242, 140, 20)) {
            click_sfx();
            edit_focus = UiEditFocus::LobbyChat;
            transition_to(AppScreen::MpHostSetup);
            return {UiActionType::HostMpRoom, mp_direct_addr, mp_room_password, selected_house, 1, skirmish_colour};
        } else if (in_ui_rect(umx, umy, 250, 267, 140, 20)) {
            click_sfx();
            edit_focus = UiEditFocus::None;
            transition_to(AppScreen::MpConnecting);
            return {UiActionType::JoinDirectIp, mp_direct_addr, mp_room_password, selected_house, skirmish_colour, 0};
        } else if (in_ui_rect(umx, umy, 250, 292, 140, 20)) {
            click_sfx();
            edit_focus = UiEditFocus::None;
            transition_to(AppScreen::MultiplayerType);
        }
    } else if (screen == AppScreen::InetLogin) {
        if (in_ui_rect(umx, umy, 197, 229, 115, 17)) { click_sfx(); edit_focus = UiEditFocus::InetHandle; }
        else if (in_ui_rect(umx, umy, 197, 267, 115, 17)) { click_sfx(); edit_focus = UiEditFocus::InetPassword; }
        else if (in_ui_rect(umx, umy, 324, 245, 134, 18)) { click_sfx(); edit_focus = UiEditFocus::InetRelayAddr; }
        else if (in_ui_rect(umx, umy, 186, 296, 80, 20)) {
            click_sfx();
            edit_focus = UiEditFocus::LobbyChat;
            return {UiActionType::ConnectInternetRelay, mp_relay_addr, mp_inet_password, selected_house, skirmish_colour, 0};
        } else if (in_ui_rect(umx, umy, 279, 296, 80, 20)) {
            click_sfx();
            edit_focus = UiEditFocus::None;
            transition_to(AppScreen::MultiplayerType);
        } else if (in_ui_rect(umx, umy, 373, 296, 80, 20)) {
            click_sfx();
            mp_inet_password.clear();
        }
    } else if (screen == AppScreen::InetLobby) {
        if (in_ui_rect(umx, umy, 23, 334, 519, 20)) { click_sfx(); edit_focus = UiEditFocus::LobbyChat; return {}; }
        if (in_ui_rect(umx, umy, 546, 332, 72, 22) && !mp_lobby_chat_input.empty()) {
            click_sfx();
            std::string msg = std::move(mp_lobby_chat_input);
            mp_lobby_chat_input.clear();
            return {UiActionType::SendLobbyChat, {}, std::move(msg), 0, 0, 0};
        }
        const int n_rooms = mp_session ? static_cast<int>(mp_session->discovered_rooms().size()) : 0;
        if (in_ui_rect(umx, umy, 387, 74, 235, 92) && n_rooms > 0) {
            const int r = std::clamp(static_cast<int>((umy - 74.0f) / 15.0f), 0, 5);
            if (r < n_rooms) { click_sfx(); mp_selected_room_idx = r; }
        } else if (n_rooms > 0 && in_ui_rect(umx, umy, 94, 368, 72, 25) &&
                   !mp_session->discovered_rooms()[std::clamp(mp_selected_room_idx, 0, n_rooms - 1)].in_progress) {
            click_sfx();
            const int ridx = std::clamp(mp_selected_room_idx, 0, n_rooms - 1);
            if (mp_session->discovered_rooms()[ridx].has_password) {
                mp_password_for_host = false;
                mp_room_password.clear();
                edit_focus = UiEditFocus::RoomPassword;
                return_screen = AppScreen::InetLobby;
                screen = AppScreen::MpPasswordModal;
                return {};
            }
            edit_focus = UiEditFocus::None;
            transition_to(AppScreen::MpConnecting);
            return {UiActionType::JoinMpRoom, {}, {}, selected_house, ridx, skirmish_colour};
        } else if (in_ui_rect(umx, umy, 287, 368, 72, 25)) {
            click_sfx();
            edit_focus = UiEditFocus::None;
            screen = AppScreen::MpQuitChat;
            return {};
        } else if (in_ui_rect(umx, umy, 478, 368, 72, 25)) {
            click_sfx();
            screen = AppScreen::InetHostModal;
        }
    } else if (screen == AppScreen::MpQuitChat) {
        if (in_ui_rect(umx, umy, 230, 233, 80, 20)) {
            click_sfx();
            edit_focus = UiEditFocus::None;
            transition_to(AppScreen::MultiplayerType);
            return {UiActionType::MpLeaveSession, {}, {}, 0, 0, 0};
        } else if (in_ui_rect(umx, umy, 328, 233, 80, 20)) {
            click_sfx();
            edit_focus = UiEditFocus::LobbyChat;
            screen = AppScreen::InetLobby;
        }
    } else if (screen == AppScreen::InetHostModal) {
        if (in_ui_rect(umx, umy, 245, 152, 130, 26)) {
            click_sfx();
            mp_tournament = !mp_tournament;
        } else if (in_ui_rect(umx, umy, 248, 195, 96, 18)) {
            click_sfx();
            const float f = std::clamp((umx - 250.0f) / 92.0f, 0.0f, 1.0f);
            mp_max_players = std::clamp(2 + static_cast<int>(std::lround(f * static_cast<float>(kMaxMatchSides - 2))), 2, kMaxMatchSides);
        } else if (in_ui_rect(umx, umy, 250, 223, 140, 20)) {
            click_sfx();
            mp_password_for_host = true;
            mp_room_password.clear();
            return_screen = AppScreen::InetLobby;
            edit_focus = UiEditFocus::RoomPassword;
            screen = AppScreen::MpPasswordModal;
        } else if (in_ui_rect(umx, umy, 250, 248, 140, 20)) {
            click_sfx();
            mp_room_password.clear();
            edit_focus = UiEditFocus::LobbyChat;
            transition_to(AppScreen::MpHostSetup);
            return {UiActionType::HostMpRoom, {}, {}, selected_house, 2, skirmish_colour};
        } else if (in_ui_rect(umx, umy, 250, 298, 140, 20)) {
            click_sfx();
            edit_focus = UiEditFocus::LobbyChat;
            screen = AppScreen::InetLobby;
        }
    } else if (screen == AppScreen::MpPasswordModal) {
        if (in_ui_rect(umx, umy, 249, 206, 140, 18)) {
            click_sfx();
            edit_focus = UiEditFocus::RoomPassword;
        } else if (in_ui_rect(umx, umy, 234, 234, 80, 20)) {
            click_sfx();
            if (mp_password_for_host) {
                edit_focus = UiEditFocus::LobbyChat;
                transition_to(AppScreen::MpHostSetup);
                return {UiActionType::HostMpRoom, {}, mp_room_password, selected_house, 2, skirmish_colour};
            }
            edit_focus = UiEditFocus::None;
            const int ridx = mp_selected_room_idx;
            transition_to(AppScreen::MpConnecting);
            return {UiActionType::JoinMpRoom, {}, mp_room_password, selected_house, ridx, skirmish_colour};
        } else if (in_ui_rect(umx, umy, 324, 234, 80, 20)) {
            click_sfx();
            edit_focus = (return_screen == AppScreen::InetLobby) ? UiEditFocus::LobbyChat : UiEditFocus::SkirmishName;
            screen = return_screen;
        }
    } else if (screen == AppScreen::MpHostSetup || screen == AppScreen::MpClientSetup) {
        active_slider_id = -1;
        active_scrollbar_id = -1;
        const bool is_host_scr = (screen == AppScreen::MpHostSetup);
        if (in_ui_rect(umx, umy, 28, 326, 506, 22)) {
            click_sfx();
            edit_focus = UiEditFocus::LobbyChat;
            return {};
        }
        if (in_ui_rect(umx, umy, 540, 326, 72, 22) && !mp_lobby_chat_input.empty()) {
            click_sfx();
            std::string msg = std::move(mp_lobby_chat_input);
            mp_lobby_chat_input.clear();
            return {UiActionType::SendLobbyChat, {}, std::move(msg), 0, 0, 0};
        }
        // Top House selector (Plan B: linked to selected row; host edits own or AI row, never other humans)
        const int side_order[3] = {0, 2, 1};
        const int loc_slot = mp_session ? static_cast<int>(mp_session->local_side() & 7u) : 0;
        bool ident_ch = false;
        for (int i = 0; i < 3; ++i) {
            if (in_ui_rect(umx, umy, 118.0f + i * 27.0f, 32.0f, 23.0f, 23.0f)) {
                const uint8_t picked_h = static_cast<uint8_t>(side_order[i]);
                if (is_host_scr && mp_session) {
                    if (mp_selected_ai_row >= 0 && mp_selected_ai_row < mp_session->ai_players()) {
                        click_sfx();
                        const uint8_t cur_ah = mp_session->ai_house(mp_selected_ai_row);
                        mp_session->host_set_ai_house(mp_selected_ai_row, (cur_ah == picked_h) ? 0xFFu : picked_h);
                        return {};
                    }
                    if (mp_selected_player_slot > 0 && mp_selected_player_slot < 8 &&
                        mp_session->slots()[mp_selected_player_slot].occupied &&
                        !mp_session->slots()[mp_selected_player_slot].is_ai) {
                        // Host cannot change another human player's house
                        if (audio) audio->play_ui_click_sfx("ENDLIST1.WAV", false);
                        return {};
                    }
                }
                click_sfx();
                selected_house = picked_h;
                ident_ch = true;
            }
        }
        // Top 8 NetColour swatches (always local player's color; strictly blocks already-taken colors)
        for (int i = 0; i < kNetSwatchCount; ++i) {
            if (in_ui_rect(umx, umy, kLobbySwatchX + i * kLobbySwatchStep, 36.0f, kLobbySwatchStep, 16.0f)) {
                if (mp_session && mp_session->is_colour_taken(static_cast<uint8_t>(i), loc_slot)) {
                    if (audio) audio->play_ui_click_sfx("ENDLIST1.WAV", false);
                    return {};
                }
                click_sfx();
                skirmish_colour = i;
                ident_ch = true;
            }
        }
        if (ident_ch && mp_session) {
            mp_session->set_local_identity(player_name.empty() ? "Commander" : player_name,
                                           selected_house % 3,
                                           static_cast<uint8_t>(std::clamp(skirmish_colour, 0, kNetSwatchCount - 1)));
            return {};
        }

        // [modern MP lobby] start positions / teams. Rows = humans in slot order, then AI players.
        // Host: any row; client: ONLY its own row. Map preview: nearest start position to the click.
        if (mp_session) {
            struct RowRef { bool ai; int idx; };
            std::vector<RowRef> rows;
            for (int s = 0; s < 8; ++s) {
                if (mp_session->slots()[s].occupied && !mp_session->slots()[s].is_ai) rows.push_back({false, s});
            }
            for (int k = 0; k < mp_session->ai_players(); ++k) rows.push_back({true, k});
            auto cur_spawn = [&](const RowRef& r) { return r.ai ? mp_session->ai_spawn(r.idx) : mp_session->slots()[r.idx].spawn; };
            auto cur_team = [&](const RowRef& r) { return r.ai ? mp_session->ai_team(r.idx) : mp_session->slots()[r.idx].team; };
            const int me = static_cast<int>(mp_session->local_side() & 7u);
            auto set_spawn = [&](const RowRef& r, int8_t v) {
                if (is_host_scr) mp_session->host_set_start(r.idx, r.ai, v);
                else if (!r.ai && r.idx == me) mp_session->client_set_start(v);
            };
            auto set_team = [&](const RowRef& r, uint8_t v) {
                if (is_host_scr) mp_session->host_set_team(r.idx, r.ai, v);
                else if (!r.ai && r.idx == me) mp_session->client_set_team(v);
            };
            auto may_edit = [&](const RowRef& r) { return is_host_scr || (!r.ai && r.idx == me); };

            if (in_ui_rect(umx, umy, 247, kLobbyRowTop, 78, kLobbyRowH * kMaxMatchSides)) {
                const int clicked_row = static_cast<int>((umy - kLobbyRowTop) / kLobbyRowH);
                if (clicked_row >= 0 && clicked_row < static_cast<int>(rows.size()) && may_edit(rows[static_cast<size_t>(clicked_row)])) {
                    const RowRef r = rows[static_cast<size_t>(clicked_row)];
                    if (is_host_scr) {
                        if (r.ai) { mp_selected_ai_row = r.idx; }
                        else { mp_selected_ai_row = -1; mp_selected_player_slot = r.idx; }
                    }
                    click_sfx();
                    if (umx >= 286.0f) {
                        set_team(r, static_cast<uint8_t>((cur_team(r) + 1) % 5));
                    } else {
                        const int n_sp = (cached_preview_map_ == mp_session->map_code()) ? static_cast<int>(cached_preview_spawns_.size()) : 0;
                        const int cur_raw = cur_spawn(r);
                        int cur_rank = -1;
                        if (cur_raw >= 0 && static_cast<size_t>(cur_raw) < cached_spawn_to_cw_.size()) {
                            cur_rank = cached_spawn_to_cw_[static_cast<size_t>(cur_raw)];
                        }
                        int8_t nxt = -1;
                        for (int rk = cur_rank + 1; rk < n_sp; ++rk) {
                            const int raw = (static_cast<size_t>(rk) < cached_spawn_cw_order_.size())
                                                ? cached_spawn_cw_order_[static_cast<size_t>(rk)] : rk;
                            if (!mp_session->spawn_taken(static_cast<int8_t>(raw), r.ai ? -1 : r.idx, r.ai ? r.idx : -1)) {
                                nxt = static_cast<int8_t>(raw);
                                break;
                            }
                        }
                        set_spawn(r, nxt);
                    }
                }
                return {};
            }
            const int picked = nearest_preview_spawn(umx, umy);
            if (picked >= 0) {
                // host: the selected AI row, else the selected player, else itself; client: itself only
                RowRef r{false, me};
                if (is_host_scr) {
                    if (mp_selected_ai_row >= 0 && mp_selected_ai_row < mp_session->ai_players()) r = {true, mp_selected_ai_row};
                    else if (mp_selected_player_slot >= 0 && mp_selected_player_slot < 8 &&
                             mp_session->slots()[mp_selected_player_slot].occupied) r = {false, mp_selected_player_slot};
                    else r = {false, 0};
                }
                const int8_t v = static_cast<int8_t>(picked);
                if (cur_spawn(r) == v) {
                    click_sfx();
                    set_spawn(r, -1);   // clicking your own position again: back to random
                } else if (!mp_session->spawn_taken(v, r.ai ? -1 : r.idx, r.ai ? r.idx : -1)) {
                    click_sfx();
                    set_spawn(r, v);
                } else if (audio) {
                    audio->play_ui_click_sfx("ENDLIST1.WAV", false);   // taken by someone else
                }
                return {};
            }
        }

        // Route-A local LLM toggle: editable by both Host and Client (controls own side only)
        if (in_ui_rect(umx, umy, 490, 293, 122, 22)) {
            click_sfx();
            mp_local_llm_bridge = !mp_local_llm_bridge;
            return {};
        }

        if (is_host_scr) {
            auto sync_host_opts = [&]() {
                if (!mp_session) return;
                const std::string mcode = skirmish_maps.empty() ? "2PLAY1" : skirmish_maps[selected_skirmish_idx % skirmish_maps.size()];
                const int map_max_p = (mp_session->mode() == MpTransportMode::InternetRelay)
                                          ? std::min(mp_max_players, max_players_for_map(mcode))
                                          : max_players_for_map(mcode);
                mp_session->host_set_match_options(mcode, skirmish_unit_count, skirmish_tech_level,
                                                   skirmish_credits, skirmish_ai_count, skirmish_crates, skirmish_worms,
                                                   map_max_p);
                skirmish_ai_count = mp_session->ai_players();
            };
            // Clicking name column selects row without mutating handicap; clicking Hnd column (208..246) cycles handicap
            if (mp_session && in_ui_rect(umx, umy, 30, kLobbyRowTop, 217, kLobbyRowH * kMaxMatchSides)) {
                const int clicked_row = static_cast<int>((umy - kLobbyRowTop) / kLobbyRowH);
                const bool clicked_hnd = (umx >= 208.0f);
                int cur_r = 0;
                int n_hum = 0;
                for (int s = 0; s < 8; ++s) n_hum += (mp_session->slots()[s].occupied && !mp_session->slots()[s].is_ai) ? 1 : 0;
                if (clicked_row >= n_hum && clicked_row < n_hum + mp_session->ai_players()) {
                    click_sfx();   // select AI row (for top House picker & map start position)
                    mp_selected_ai_row = clicked_row - n_hum;
                    return {};
                }
                for (int s = 0; s < 8; ++s) {
                    if (!mp_session->slots()[s].occupied || mp_session->slots()[s].is_ai) continue;
                    if (cur_r == clicked_row) {
                        click_sfx();
                        mp_selected_ai_row = -1;
                        mp_selected_player_slot = s;
                        if (clicked_hnd) {
                            mp_session->host_cycle_handicap(s);  // AlterHandicap (0x491c60)
                        }
                        break;
                    }
                    ++cur_r;
                }
                return {};
            }
            const int total_maps = static_cast<int>(skirmish_maps.size());
            const int vis_rows = 7;
            const int max_mscroll = std::max(0, total_maps - vis_rows);
            if (in_ui_rect(umx, umy, 342, 60, 252, 105) && total_maps > 0) {
                const int r = std::clamp(static_cast<int>((umy - 60.0f) / 15.0f), 0, vis_rows - 1);
                const int idx = std::clamp(skirmish_map_scroll, 0, max_mscroll) + r;
                if (idx < total_maps) {
                    click_sfx();
                    selected_skirmish_idx = idx;
                    sync_host_opts();
                }
                return {};
            } else if (in_ui_rect(umx, umy, 595, 58, 16, 16)) {
                click_sfx();
                skirmish_map_scroll = std::max(0, skirmish_map_scroll - 1);
                return {};
            } else if (in_ui_rect(umx, umy, 595, 154, 16, 16)) {
                click_sfx();
                skirmish_map_scroll = std::min(max_mscroll, skirmish_map_scroll + 1);
                return {};
            } else if (max_mscroll > 0 && in_ui_rect(umx, umy, 595, 74, 16, 80)) {
                click_sfx();
                const float track_h = 80.0f;
                const float thumb_h = std::clamp((static_cast<float>(vis_rows) / static_cast<float>(vis_rows + max_mscroll)) * track_h, 12.0f, track_h);
                const float travel = std::max(1.0f, track_h - thumb_h);
                const float thumb_y = 74.0f + (static_cast<float>(skirmish_map_scroll) / static_cast<float>(max_mscroll)) * travel;
                active_scrollbar_id = 5;
                scrollbar_grab_dy = (umy >= thumb_y && umy <= thumb_y + thumb_h) ? (umy - thumb_y) : (thumb_h * 0.5f);
                const float f = std::clamp((umy - scrollbar_grab_dy - 74.0f) / travel, 0.0f, 1.0f);
                skirmish_map_scroll = std::clamp(static_cast<int>(std::lround(f * max_mscroll)), 0, max_mscroll);
                return {};
            }

            auto click_mp_bar = [&](float sy0, int& val, int min_v, int max_v, int step_v) -> bool {
                if (!in_ui_rect(umx, umy, 150, sy0 - 2.0f, 96, 15)) return false;
                click_sfx();
                const float frac = std::clamp((umx - 152.0f) / 92.0f, 0.0f, 1.0f);
                const int steps = std::max(1, (max_v - min_v) / step_v);
                val = std::clamp(min_v + static_cast<int>(std::lround(frac * steps)) * step_v, min_v, max_v);
                sync_host_opts();
                return true;
            };
            const std::string cur_mcode = skirmish_maps.empty() ? "2PLAY1" : skirmish_maps[selected_skirmish_idx % skirmish_maps.size()];
            const int cur_humans = mp_session ? std::max(1, mp_session->connected_human_count()) : 1;
            const int max_mp_ai = std::clamp(max_players_for_map(cur_mcode) - cur_humans, 0, kMaxMatchSides - 1);
            if (click_mp_bar(178, skirmish_unit_count, 0, 10, 1) ||
                click_mp_bar(194, skirmish_tech_level, 1, 7, 1) ||
                click_mp_bar(210, skirmish_credits, 2500, 7000, 500) ||
                (max_mp_ai > 0 && click_mp_bar(226, skirmish_ai_count, 0, max_mp_ai, 1))) {
                return {};
            }
            if (in_ui_rect(umx, umy, 490, 177, 122, 22)) {
                click_sfx();
                skirmish_crates = !skirmish_crates;
                sync_host_opts();
                return {};
            } else if (in_ui_rect(umx, umy, 490, 206, 122, 22)) {
                click_sfx();
                skirmish_worms = (skirmish_worms + 1) & 3;
                sync_host_opts();
                return {};
            } else if (in_ui_rect(umx, umy, 490, 235, 122, 22)) {
                click_sfx();
                skirmish_modern_ai = !skirmish_modern_ai;
                if (mp_session) mp_session->host_set_ai_mode(skirmish_modern_ai, selected_difficulty);
                return {};
            } else if (in_ui_rect(umx, umy, 490, 264, 122, 22)) {
                click_sfx();
                selected_difficulty = (selected_difficulty + 1) % 3;
                if (mp_session) mp_session->host_set_ai_mode(skirmish_modern_ai, selected_difficulty);
                return {};
            }

            if (in_ui_rect(umx, umy, 93, 368, 72, 25) && mp_session && mp_selected_player_slot > 0 && mp_selected_ai_row < 0) {
                click_sfx();
                mp_session->host_kick_slot(mp_selected_player_slot);
            } else if (in_ui_rect(umx, umy, 286, 368, 72, 25)) {
                click_sfx();
                edit_focus = UiEditFocus::None;
                return {UiActionType::MpLeaveSession, {}, {}, 0, 0, 0};
            } else if (in_ui_rect(umx, umy, 477, 368, 72, 25) && (!mp_session || mp_session->can_host_start())) {
                click_sfx();
                edit_focus = UiEditFocus::None;
                return {UiActionType::HostInitiateStart, {}, {}, 0, 0, 0};
            }
        } else {
            if (in_ui_rect(umx, umy, 286, 368, 72, 25)) {
                click_sfx();
                edit_focus = UiEditFocus::None;
                return {UiActionType::MpLeaveSession, {}, {}, 0, 0, 0};
            } else if (in_ui_rect(umx, umy, 477, 368, 72, 25) && mp_session) {
                click_sfx();
                mp_session->client_toggle_accept();
            }
        }
    } else if (screen == AppScreen::MpConnecting) {
        if (in_ui_rect(umx, umy, 250, 225, 140, 20)) {
            click_sfx();
            return {UiActionType::MpLeaveSession, {}, {}, 0, 0, 0};
        }
    } else if (screen == AppScreen::DisplayOptions) {
        static constexpr int kRes[6][2] = {
            {640, 400}, {1024, 640}, {1280, 720}, {1280, 800}, {1440, 900}, {1600, 900}
        };
        for (int i = 0; i < 6; ++i) {
            if (in_ui_rect(umx, umy, 246, 175.0f + i * 17.0f, 144, 16)) {
                click_sfx();
                return {UiActionType::SetResolution, {}, {}, 0, kRes[i][0], kRes[i][1]};
            }
        }
        if (in_ui_rect(umx, umy, 246, 175.0f + 6 * 17.0f, 144, 16)) {
            click_sfx();
            return {UiActionType::ToggleFullscreen, {}, {}, 0, 0, 0};
        } else if (in_ui_rect(umx, umy, 246, 175.0f + 7 * 17.0f, 148, 16)) {
            click_sfx();
            settings.classic_left_click = !settings.classic_left_click;
            return {UiActionType::ApplySettings, {}, {}, 0, 0, 0};
        } else if (in_ui_rect(umx, umy, 250, 319, 140, 20)) {
            click_sfx();
            screen = return_screen;
        }
    } else if (screen == AppScreen::DifficultySelect) {
        if (in_ui_rect(umx, umy, 241, 198, 40, 16))      { click_sfx(); selected_difficulty = 0; }
        else if (in_ui_rect(umx, umy, 298, 198, 40, 16)) { click_sfx(); selected_difficulty = 1; }
        else if (in_ui_rect(umx, umy, 355, 198, 40, 16)) { click_sfx(); selected_difficulty = 2; }
        else if (difficulty_from_loadmis && (in_ui_rect(umx, umy, 234, 233, 80, 20) || in_ui_rect(umx, umy, 324, 233, 80, 20))) {
            click_sfx();   // skill2.uil OK / Cancel: BackMenu (the checkboxes already set gDifficultyLevel)
            difficulty_from_loadmis = false;
            transition_to(AppScreen::MissionSelect);
        } else if (in_ui_rect(umx, umy, 234, 233, 80, 20)) {
            click_sfx();
            transition_to(AppScreen::HouseSelect);
            // Skill.uil -> BackMenuAndJumpTo MVE_INTRO2 (G_INT2_E.VQA)
            return {UiActionType::PlayIntro2, {}, {}, 0, 0, 0};
        } else if (in_ui_rect(umx, umy, 324, 233, 80, 20)) {
            click_sfx();
            transition_to(AppScreen::MainMenu);
        }
    } else if (screen == AppScreen::HouseSelect) {
        if (in_ui_rect(umx, umy, 440, 37, 190, 24)) {
            click_sfx();
            merc_page = 0;
            transition_to(AppScreen::MercenaryMenu);
        } else if (in_ui_rect(umx, umy, 61, 287, 84, 60)) {
            click_sfx();
            selected_house = 0;
            selected_mission_num = 1;
            transition_to(AppScreen::HouseAccept);
            return {UiActionType::PlayHouseClip, {}, {}, 0, 0, 0};
        } else if (in_ui_rect(umx, umy, 278, 287, 84, 60)) {
            click_sfx();
            selected_house = 2;
            selected_mission_num = 1;
            transition_to(AppScreen::HouseAccept);
            return {UiActionType::PlayHouseClip, {}, {}, 2, 0, 0};
        } else if (in_ui_rect(umx, umy, 490, 287, 84, 60)) {
            click_sfx();
            selected_house = 1;
            selected_mission_num = 1;
            transition_to(AppScreen::HouseAccept);
            return {UiActionType::PlayHouseClip, {}, {}, 1, 0, 0};
        } else if (in_ui_rect(umx, umy, 296, 347, 48, 39)) {
            click_sfx();
            transition_to(AppScreen::MainMenu);
        }
    } else if (screen == AppScreen::MercenaryMenu) {
        if (merc_page == 0) {
            if (in_ui_rect(umx, umy, 84, 348, 72, 22)) {
                click_sfx();
                merc_page = 1;
            } else if (in_ui_rect(umx, umy, 288, 348, 72, 22)) {
                click_sfx();
                merc_page = 2;
            } else if (in_ui_rect(umx, umy, 488, 348, 72, 22)) {
                click_sfx();
                selected_house = 0;
                selected_mission_num = 8;
                pending_mission_code = "M3V1";
                screen = AppScreen::Playing;
                return {UiActionType::StartCampaignMission, "M3V1", {}, 0, 8, 0};
            } else if (in_ui_rect(umx, umy, 40, 15, 72, 22)) {
                click_sfx();
                transition_to(AppScreen::HouseSelect);
            }
        } else {
            if (in_ui_rect(umx, umy, 488, 348, 72, 22)) {
                click_sfx();
                selected_house = 0;
                selected_mission_num = 1;
                pending_mission_code = (merc_page == 1) ? "M1V1" : "M2V1";
                screen = AppScreen::Playing;
                return {UiActionType::StartCampaignMission, pending_mission_code, {}, 0, 1, 0};
            } else if (in_ui_rect(umx, umy, 40, 15, 72, 22)) {
                click_sfx();
                merc_page = 0;
            }
        }
    } else if (screen == AppScreen::MissionSelect) {
        if (in_ui_rect(umx, umy, 25, 13, 100, 20)) {
            click_sfx();
            transition_to(AppScreen::SurvivalSelect);
        } else if (in_ui_rect(umx, umy, 516, 13, 100, 20)) {
            click_sfx();
            difficulty_from_loadmis = true;   // loadmis.uil Difficulty -> JumpToMenu DIFFICULTY2
            transition_to(AppScreen::DifficultySelect);
        } else if (in_ui_rect(umx, umy, 37, 366, 72, 22)) {
            click_sfx();
            transition_to(AppScreen::MainMenu);
        } else if (in_ui_rect(umx, umy, 40, 320, 140, 20) || in_ui_rect(umx, umy, 250, 320, 140, 20) ||
                   in_ui_rect(umx, umy, 460, 320, 140, 20)) {
            // loadmis.uil atmis / odmis / hkmis: SetValueS4To gSideId 0 / 2 / 1, gMissionNumber 1, LoadMission test
            click_sfx();
            selected_house = in_ui_rect(umx, umy, 40, 320, 140, 20) ? 0 : in_ui_rect(umx, umy, 250, 320, 140, 20) ? 2 : 1;
            selected_mission_num = 1;
            campaign_v2 = false;
            pending_mission_code = "TEST";
            screen = AppScreen::Playing;
            return {UiActionType::StartCampaignMission, pending_mission_code, {}, selected_house, 1, 0};
        } else {
            const uint8_t col_houses[3] = {0, 2, 1};
            const char col_chars[3] = {'A', 'O', 'H'};
            const float col_x0[3] = {20.0f, 230.0f, 440.0f};
            for (int c = 0; c < 3; ++c) {
                for (int m = 1; m <= 9; ++m) {
                    const float ry = 50.0f + (m - 1) * 30.0f;
                    if (in_ui_rect(umx, umy, col_x0[c], ry, 80, 20)) {
                        click_sfx();
                        selected_house = col_houses[c];
                        selected_mission_num = m;
                        campaign_v2 = false;
                        char code[16];
                        std::snprintf(code, sizeof(code), "%c%dV1", col_chars[c], m);
                        pending_mission_code = code;
                        screen = AppScreen::Playing;
                        return {UiActionType::StartCampaignMission, pending_mission_code, {}, selected_house, m, 0};
                    }
                    if (has_v2_variant(col_houses[c], m) && in_ui_rect(umx, umy, col_x0[c] + 100.0f, ry, 80, 20)) {
                        click_sfx();
                        selected_house = col_houses[c];
                        selected_mission_num = m;
                        campaign_v2 = true;
                        char code[16];
                        std::snprintf(code, sizeof(code), "%c%dV2", col_chars[c], m);
                        pending_mission_code = code;
                        screen = AppScreen::Playing;
                        return {UiActionType::StartCampaignMission, pending_mission_code, {}, selected_house, m, 1};
                    }
                }
            }
        }
    } else if (screen == AppScreen::SurvivalSelect) {
        if (in_ui_rect(umx, umy, 20, 60, 80, 20)) {
            click_sfx();
            selected_house = 2;
            selected_mission_num = 1;
            pending_mission_code = "S1V1";
            screen = AppScreen::Playing;
            return {UiActionType::StartCampaignMission, "S1V1", {}, 2, 1, 0};
        } else if (in_ui_rect(umx, umy, 530, 15, 80, 20)) {
            click_sfx();
            selected_difficulty = (selected_difficulty + 1) % 3;
        } else if (in_ui_rect(umx, umy, 250, 365, 140, 20)) {
            click_sfx();
            transition_to(AppScreen::MissionSelect);
        }
    } else if (screen == AppScreen::HouseAccept) {
        const int h_id = std::clamp<int>(selected_house, 0, 2);
        const float yes_x = (h_id == 1) ? 231.0f : (h_id == 2) ? 232.0f : 239.0f;
        const float no_x  = (h_id == 1) ? 350.0f : (h_id == 2) ? 351.0f : 359.0f;
        const float btn_y = (h_id == 2) ? 343.0f : 340.0f;
        if (in_ui_rect(umx, umy, yes_x, btn_y, 45, 20)) {
            click_sfx();
            selected_mission_num = 1;
            transition_to(AppScreen::CampaignMap);
            return {UiActionType::OpenCampaignMap, {}, get_globe_voice_key(selected_house, 1), selected_house, 1, 0};
        } else if (in_ui_rect(umx, umy, no_x, btn_y, 45, 20)) {
            click_sfx();
            transition_to(AppScreen::HouseSelect);
        }
    } else if (screen == AppScreen::CampaignMap) {
        // Globe.uil prev / next: PreviousMission 0x42d0e0 (mission > 1: -1) / NextMission 0x42d110 (< 9: +1),
        // then 0x473840(0xdc, "GLOBE") re-enters the globe, so the territory sequence starts again
        if (in_ui_rect(umx, umy, 80, 340, 50, 20) || in_ui_rect(umx, umy, 540, 340, 50, 20)) {
            const bool prev = in_ui_rect(umx, umy, 80, 340, 50, 20);
            click_sfx();
            if (prev && selected_mission_num > 1) {
                --selected_mission_num;
                start_globe_sequence(SDL_GetTicks());
            } else if (!prev && selected_mission_num < 9) {
                ++selected_mission_num;
                start_globe_sequence(SDL_GetTicks());
            }
            return {};
        }
        // Clicking during the 3-phase Globe crossfade skips straight to completion (0x42c6b0)
        if (skip_globe_sequence(audio)) {
            return {};
        }
        const int h_id = std::clamp<int>(selected_house, 0, 2);
        const int m_num = std::clamp(selected_mission_num, 1, 9);
        const char hch = (h_id == 1) ? 'H' : (h_id == 2) ? 'O' : 'A';

        // 0x42cf10 & 0x42d020: polygon-only hit-test (NEVER dagger bbox when polygon exists)
        auto hit_region_polygon = [&](int reg_id) -> bool {
            if (reg_id < 1 || reg_id > 27) return false;
            const auto& rc = kGlobeRegions[reg_id - 1];
            const auto& rimg = globe_regions_[h_id][reg_id - 1];
            if (rimg.empty()) {
                return in_ui_rect(umx, umy, static_cast<float>(rc.dx), static_cast<float>(rc.dy), 72, 70);
            }
            const int lx = static_cast<int>(umx) - rc.rx;
            const int ly = static_cast<int>(umy) - rc.ry;
            return !rimg.is_transparent_at(lx, ly, true);
        };

        auto read_mcode = [&](size_t pos, bool v2_default) -> std::string {
            std::string mc;
            for (size_t k = 0; k < 5 && pos + k < campaign_uib.size(); ++k) {
                const char c = static_cast<char>(campaign_uib[pos + k]);
                if (c == '\0') break;
                mc.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
            }
            if (mc.empty()) {
                char buf[16];
                std::snprintf(buf, sizeof(buf), "%c%dV%d", hch, m_num, v2_default ? 2 : 1);
                mc = buf;
            }
            return mc;
        };

        if (campaign_uib.size() >= 30 * 0x104) {
            const size_t off = static_cast<size_t>(m_num + h_id * 10) * 0x104;
            const int r1 = campaign_uib[off + 0];
            const int r2 = campaign_uib[off + 1];

            if (hit_region_polygon(r1)) {
                click_sfx();
                campaign_v2 = false;
                pending_mission_code = read_mcode(off + 2, false);
                if (load_mentat_briefing_pages(selected_house, m_num)) {
                    transition_to(AppScreen::MentatBriefing);
                    return {UiActionType::OpenMentatBriefing, pending_mission_code, {}, selected_house, m_num, 0};
                }
                screen = AppScreen::Playing;
                return {UiActionType::StartCampaignMission, pending_mission_code, {}, selected_house, m_num, 0};
            }
            if (r2 >= 1 && r2 <= 27 && has_v2_variant(selected_house, m_num) &&
                hit_region_polygon(r2)) {
                click_sfx();
                campaign_v2 = true;
                pending_mission_code = read_mcode(off + 7, true);
                if (load_mentat_briefing_pages(selected_house, m_num)) {
                    transition_to(AppScreen::MentatBriefing);
                    return {UiActionType::OpenMentatBriefing, pending_mission_code, {}, selected_house, m_num, 1};
                }
                screen = AppScreen::Playing;
                return {UiActionType::StartCampaignMission, pending_mission_code, {}, selected_house, m_num, 1};
            }
        }

        if (in_ui_rect(umx, umy, 182, 331, 84, 60)) {
            click_sfx();
            open_load_save_menu(LoadSaveMode::Load, AppScreen::CampaignMap, false);
        } else if (in_ui_rect(umx, umy, 277, 331, 84, 60)) {
            click_sfx();
            open_load_save_menu(LoadSaveMode::Save, AppScreen::CampaignMap, false);
        } else if (in_ui_rect(umx, umy, 372, 331, 84, 60)) {
            click_sfx();
            screen = AppScreen::ConfirmQuitCampaign;
        }
    } else if (screen == AppScreen::ConfirmQuitCampaign) {
        if (in_ui_rect(umx, umy, 239, 233, 80, 20)) {
            click_sfx();
            transition_to(AppScreen::MainMenu);
            return {UiActionType::ReturnMainMenu, {}, {}, 0, 0, 0};
        } else if (in_ui_rect(umx, umy, 329, 233, 80, 20)) {
            click_sfx();
            screen = AppScreen::CampaignMap;
        }
    } else if (screen == AppScreen::MentatBriefing) {
        const int n_pg = static_cast<int>(mentat_pages.size());
        if (mentat_page_idx > 0 && in_ui_rect(umx, umy, 92, 349, 20, 20)) {
            click_sfx();
            --mentat_page_idx;
        } else if (mentat_page_idx + 1 < n_pg && in_ui_rect(umx, umy, 119, 349, 20, 20)) {
            click_sfx();
            ++mentat_page_idx;
        } else if (in_ui_rect(umx, umy, 168, 348, 72, 22)) {
            click_sfx();
            screen = AppScreen::ConfirmQuitBriefing;
        } else if (in_ui_rect(umx, umy, 488, 348, 72, 22)) {
            click_sfx();
            screen = AppScreen::Playing;
            return {UiActionType::StartCampaignMission, pending_mission_code, {}, selected_house, selected_mission_num, campaign_v2 ? 1 : 0};
        }
    } else if (screen == AppScreen::ConfirmQuitBriefing) {
        if (in_ui_rect(umx, umy, 239, 233, 80, 20)) {
            click_sfx();
            screen = AppScreen::CampaignMap;
        } else if (in_ui_rect(umx, umy, 329, 233, 80, 20)) {
            click_sfx();
            screen = AppScreen::MentatBriefing;
        }
    } else if (screen == AppScreen::SkirmishSetup) {
        active_slider_id = -1;
        active_scrollbar_id = -1;
        if (in_ui_rect(umx, umy, 60, 53, 120, 25)) {
            edit_focus = UiEditFocus::SkirmishName;
            click_sfx();
            return {};
        }
        edit_focus = UiEditFocus::None;

        if (in_ui_rect(umx, umy, 270, 50, 32, 32))      { click_sfx(); selected_house = 0; }
        else if (in_ui_rect(umx, umy, 305, 50, 32, 32)) { click_sfx(); selected_house = 2; }
        else if (in_ui_rect(umx, umy, 340, 50, 32, 32)) { click_sfx(); selected_house = 1; }

        for (int i = 0; i < 6; ++i) {
            if (in_ui_rect(umx, umy, 445.0f + i * 20.0f, 53, 15, 25)) {
                click_sfx();
                skirmish_colour = i;
            }
        }

        const int total_maps = static_cast<int>(skirmish_maps.size());
        const int vis_rows = 7;
        const int max_mscroll = std::max(0, total_maps - vis_rows);
        if (in_ui_rect(umx, umy, 132, 117, 365, 98) && total_maps > 0) {
            const int row = std::clamp(static_cast<int>((umy - 117.0f) / 14.0f), 0, vis_rows - 1);
            const int idx = std::clamp(skirmish_map_scroll, 0, max_mscroll) + row;
            if (idx < total_maps) {
                click_sfx();
                selected_skirmish_idx = idx;
                skirmish_ai_count = std::min(skirmish_ai_count, std::min(kMaxMatchSides - 1, max_ai_for_map_code(skirmish_maps[idx])));
            }
        } else if (in_ui_rect(umx, umy, 499, 115, 16, 16)) {
            click_sfx();
            skirmish_map_scroll = std::max(0, skirmish_map_scroll - 1);
        } else if (in_ui_rect(umx, umy, 499, 204, 16, 16)) {
            click_sfx();
            skirmish_map_scroll = std::min(max_mscroll, skirmish_map_scroll + 1);
        } else if (max_mscroll > 0 && in_ui_rect(umx, umy, 499, 131, 16, 73)) {
            click_sfx();
            const float track_h = 73.0f;
            const float thumb_h = std::clamp((static_cast<float>(vis_rows) / static_cast<float>(vis_rows + max_mscroll)) * track_h, 12.0f, track_h);
            const float travel = std::max(1.0f, track_h - thumb_h);
            const float thumb_y = 131.0f + (static_cast<float>(std::clamp(skirmish_map_scroll, 0, max_mscroll)) / max_mscroll) * travel;
            if (umy >= thumb_y && umy <= thumb_y + thumb_h) {
                active_scrollbar_id = 1;
                scrollbar_grab_dy = umy - thumb_y;
            } else if (umy < thumb_y) {
                skirmish_map_scroll = std::max(0, skirmish_map_scroll - vis_rows);
                active_scrollbar_id = -2;
            } else {
                skirmish_map_scroll = std::min(max_mscroll, skirmish_map_scroll + vis_rows);
                active_scrollbar_id = -2;
            }
        }

        if (in_ui_rect(umx, umy, 207, 245, 72, 15))      { click_sfx(); selected_difficulty = 0; }
        else if (in_ui_rect(umx, umy, 283, 245, 72, 15)) { click_sfx(); selected_difficulty = 1; }
        else if (in_ui_rect(umx, umy, 357, 245, 72, 15)) { click_sfx(); selected_difficulty = 2; }

        // CValueBar::HandleMouseDown (0x48c640): grab inside 18px knob or step ±1 notch on track click
        auto click_sk_bar = [&](int sid, float sy0, int& val, int min_v, int max_v, int step_v) -> bool {
            if (!in_ui_rect(umx, umy, 224, sy0 - 2.0f, 96, 16)) return false;
            click_sfx();
            if (max_v <= min_v) return true;
            val = std::clamp(val, min_v, max_v);
            const float knob_w = 18.0f;
            const float travel = 92.0f - knob_w;  // 74.0f
            const float knob_x = 226.0f + (static_cast<float>(val - min_v) / static_cast<float>(max_v - min_v)) * travel;
            if (umx >= knob_x - 1.0f && umx <= knob_x + knob_w + 1.0f) {
                active_slider_id = sid;
                slider_grab_dx = umx - knob_x;
            } else if (umx < knob_x) {
                val = std::max(min_v, val - step_v);
                active_slider_id = -2;
            } else {
                val = std::min(max_v, val + step_v);
                active_slider_id = -2;
            }
            return true;
        };
        const std::string cur_stem = (!skirmish_maps.empty() && selected_skirmish_idx < total_maps)
                                         ? skirmish_maps[selected_skirmish_idx] : "2PLAY1";
        const int max_ai = std::min(kMaxMatchSides - 1, max_ai_for_map_code(cur_stem));
        skirmish_credits = std::clamp(skirmish_credits, 2500, 7000);
        skirmish_ai_count = std::clamp(skirmish_ai_count, 1, max_ai);
        if (click_sk_bar(10, 272, skirmish_unit_count, 0, 10, 1) ||
            click_sk_bar(11, 290, skirmish_tech_level, 1, 7, 1) ||
            click_sk_bar(12, 309, skirmish_credits, 2500, 7000, 500) ||
            click_sk_bar(13, 326, skirmish_ai_count, 1, max_ai, 1)) {
            skirmish_llm_ai_count = std::clamp(skirmish_llm_ai_count, 0, skirmish_ai_count);
            return {};
        }

        if (in_ui_rect(umx, umy, 440, 267, 130, 20)) {
            click_sfx();
            skirmish_crates = !skirmish_crates;
        } else if (in_ui_rect(umx, umy, 440, 288, 135, 20)) {
            click_sfx();
            skirmish_worms = (skirmish_worms + 1) & 3;
        } else if (in_ui_rect(umx, umy, 440, 309, 158, 20)) {
            click_sfx();
            skirmish_modern_ai = !skirmish_modern_ai;
        } else if (in_ui_rect(umx, umy, 440, 330, 158, 20)) {
            click_sfx();
            const int cur_ai = std::clamp(skirmish_ai_count, 1, max_ai);
            skirmish_llm_ai_count = (skirmish_llm_ai_count + 1) % (cur_ai + 1);
        }

        // Bottom 3 Skirmish.uil buttons: Load(93,371), Cancel(286,371) -> MultiplayerType, Start(477,371)
        if (in_ui_rect(umx, umy, 93, 368, 72, 25)) {
            click_sfx();
            open_load_save_menu(LoadSaveMode::Load, AppScreen::SkirmishSetup, false);
        } else if (in_ui_rect(umx, umy, 286, 368, 72, 25)) {
            click_sfx();
            edit_focus = UiEditFocus::None;
            transition_to(AppScreen::MultiplayerType);
        } else if (in_ui_rect(umx, umy, 477, 368, 72, 25)) {
            click_sfx();
            edit_focus = UiEditFocus::None;
            const auto cfg = get_skirmish_config();
            screen = AppScreen::Playing;
            return {UiActionType::StartSkirmish, cfg.map_code, {}, cfg.player_house, cfg.start_cash, 0};
        }
    } else if (screen == AppScreen::LoadSaveMenu) {
        active_scrollbar_id = -1;
        if (load_save_mode == LoadSaveMode::Save && in_ui_rect(umx, umy, 202, 307, 240, 20)) {
            click_sfx();
            edit_focus = UiEditFocus::SaveSlotName;
            return {};
        }
        const int total_s = static_cast<int>(save_entries.size());
        const int vis_rows = 8;
        const int max_sscroll = std::max(0, total_s - vis_rows);
        if (in_ui_rect(umx, umy, 432, 75, 16, 16)) {
            click_sfx();
            save_list_scroll = std::max(0, save_list_scroll - 1);
            return {};
        } else if (in_ui_rect(umx, umy, 432, 284, 16, 16)) {
            click_sfx();
            save_list_scroll = std::min(max_sscroll, save_list_scroll + 1);
            return {};
        } else if (max_sscroll > 0 && in_ui_rect(umx, umy, 432, 91, 16, 193)) {
            click_sfx();
            const float track_h = 193.0f;
            const float thumb_h = std::clamp((static_cast<float>(vis_rows) / static_cast<float>(vis_rows + max_sscroll)) * track_h, 12.0f, track_h);
            const float travel = std::max(1.0f, track_h - thumb_h);
            const float thumb_y = 91.0f + (static_cast<float>(std::clamp(save_list_scroll, 0, max_sscroll)) / max_sscroll) * travel;
            if (umy >= thumb_y && umy <= thumb_y + thumb_h) {
                active_scrollbar_id = 4;
                scrollbar_grab_dy = umy - thumb_y;
            } else if (umy < thumb_y) {
                save_list_scroll = std::max(0, save_list_scroll - vis_rows);
                active_scrollbar_id = -2;
            } else {
                save_list_scroll = std::min(max_sscroll, save_list_scroll + vis_rows);
                active_scrollbar_id = -2;
            }
            return {};
        }
        for (int r = 0; r < vis_rows; ++r) {
            const float ry = 78.0f + r * 26.0f;
            const int idx = std::clamp(save_list_scroll, 0, max_sscroll) + r;
            if (idx < total_s && in_ui_rect(umx, umy, 194, ry, 234, 22)) {
                click_sfx();
                selected_save_row = idx;
                selected_slot = save_entries[idx].slot;
                if (load_save_mode == LoadSaveMode::Save) {
                    save_edit_text = save_entries[idx].exists ? save_entries[idx].title : active_mission_id;
                    edit_focus = UiEditFocus::SaveSlotName;
                }
                return {};
            }
        }
        if (in_ui_rect(umx, umy, 217, 336, 72, 24)) {
            click_sfx();
            edit_focus = UiEditFocus::None;
            if (load_save_mode == LoadSaveMode::Save) {
                bool has_non_space = false;
                for (unsigned char c : save_edit_text) {
                    if (!std::isspace(c)) { has_non_space = true; break; }
                }
                if (!has_non_space) {
                    screen = AppScreen::SaveDescModal;
                    return {};
                }
                if (save_slot_exists(selected_slot)) {
                    screen = AppScreen::ConfirmOverwrite;
                    return {};
                }
                screen = return_screen;
                return {UiActionType::SaveSlot, {}, save_edit_text, 0, selected_slot, 0};
            } else if (load_save_mode == LoadSaveMode::Delete) {
                if (save_slot_exists(selected_slot)) {
                    screen = AppScreen::ConfirmDelete;
                }
            } else if (save_slot_exists(selected_slot)) {
                screen = AppScreen::Playing;
                return {UiActionType::LoadSlot, {}, {}, 0, selected_slot, 0};
            }
        } else if (in_ui_rect(umx, umy, 352, 336, 72, 24)) {
            click_sfx();
            edit_focus = UiEditFocus::None;
            if (return_screen == AppScreen::SkirmishSetup) edit_focus = UiEditFocus::SkirmishName;
            screen = return_screen;
        }
    } else if (screen == AppScreen::NoSavedModal) {
        if (in_ui_rect(umx, umy, 250, 225, 140, 20)) {
            click_sfx();
            if (return_screen == AppScreen::SkirmishSetup) edit_focus = UiEditFocus::SkirmishName;
            screen = return_screen;
        }
    } else if (screen == AppScreen::SaveDescModal) {
        if (in_ui_rect(umx, umy, 250, 225, 140, 20)) {
            click_sfx();
            edit_focus = UiEditFocus::SaveSlotName;
            screen = AppScreen::LoadSaveMenu;
        }
    } else if (screen == AppScreen::ConfirmDelete) {
        if (in_ui_rect(umx, umy, 239, 240, 80, 20)) {
            click_sfx();
            screen = AppScreen::LoadSaveMenu;
            return {UiActionType::DeleteSlot, {}, {}, 0, selected_slot, 0};
        } else if (in_ui_rect(umx, umy, 321, 240, 80, 20)) {
            click_sfx();
            screen = AppScreen::LoadSaveMenu;
        }
    } else if (screen == AppScreen::ConfirmOverwrite) {
        if (in_ui_rect(umx, umy, 234, 233, 80, 20)) {
            click_sfx();
            screen = return_screen;
            return {UiActionType::SaveSlot, {}, save_edit_text, 0, selected_slot, 0};
        } else if (in_ui_rect(umx, umy, 329, 233, 80, 20)) {
            click_sfx();
            screen = AppScreen::LoadSaveMenu;
        }
    } else if (screen == AppScreen::GameSettings) {
        active_slider_id = -1;
        // CValueBar::HandleMouseDown (0x48c640):
        // - Clicking ON the 18px HZBTTN knob grabs it (slider_grab_dx = umx - knob_x) without jumping
        // - Clicking LEFT or RIGHT of the knob on the 92px track steps cleanly by ±1 notch (e.g. 100 -> 95)
        auto click_opt_bar = [&](int sid, float sy0, int& val, int min_v, int max_v, int step_v, bool is_sfx) -> bool {
            if (!in_ui_rect(umx, umy, 286, sy0, 100, 20)) return false;
            val = std::clamp(val, min_v, max_v);
            const float knob_w = 18.0f;
            const float travel = 92.0f - knob_w;  // 74.0f
            const float knob_x = 290.0f + (static_cast<float>(val - min_v) / static_cast<float>(max_v - min_v)) * travel;
            if (umx >= knob_x - 1.0f && umx <= knob_x + knob_w + 1.0f) {
                active_slider_id = sid;
                slider_grab_dx = umx - knob_x;
                click_sfx();
            } else {
                const int prev = val;
                if (umx < knob_x) val = std::max(min_v, val - step_v);
                else              val = std::min(max_v, val + step_v);
                active_slider_id = -2;  // Stepped 1 notch; ignore motion jitter until mouse-up
                if (is_sfx && val != prev && audio) {
                    audio->set_sfx_volume(val / 100.0f);
                    audio->play_ui_click_sfx("BUTTON1.WAV", click_in_game);   // options.uil fxVol PlaySample BUTTON (F12)
                } else {
                    click_sfx();
                }
            }
            return true;
        };
        if (click_opt_bar(0, 121, settings.game_speed, 15, 100, 5, false)) {
            settings.game_speed_hz = game_speed_to_hz(settings.game_speed);
            return {UiActionType::ApplySettings, {}, {}, 0, 0, 0};
        }
        if (click_opt_bar(1, 151, settings.scroll_speed, 4, 40, 2, false) ||
            click_opt_bar(2, 181, settings.music_vol, 0, 100, 5, false) ||
            click_opt_bar(3, 211, settings.sfx_vol, 0, 100, 5, true)) {
            return {UiActionType::ApplySettings, {}, {}, 0, 0, 0};
        }
        if (in_ui_rect(umx, umy, 216, 243, 72, 22)) {
            click_sfx();
            screen = AppScreen::SoundJukebox;
        } else if (in_ui_rect(umx, umy, 313, 243, 72, 22)) {
            click_sfx();
            screen = return_screen;
        }
    } else if (screen == AppScreen::SoundJukebox) {
        active_scrollbar_id = -1;
        const int total = static_cast<int>(music_tracks.size());
        const int vis_rows = 8;
        const int max_tscroll = std::max(0, total - vis_rows);
        if (total > 0) {
            if (in_ui_rect(umx, umy, 173, 103, 210, 120)) {
                const int r = std::clamp(static_cast<int>((umy - 103.0f) / 15.0f), 0, vis_rows - 1);
                const int idx = std::clamp(track_list_scroll, 0, max_tscroll) + r;
                if (idx < total) {
                    click_sfx();
                    selected_track_idx = idx;
                    return {};
                }
            } else if (in_ui_rect(umx, umy, 385, 101, 16, 16)) {
                click_sfx();
                track_list_scroll = std::max(0, track_list_scroll - 1);
                return {};
            } else if (in_ui_rect(umx, umy, 385, 212, 16, 16)) {
                click_sfx();
                track_list_scroll = std::min(max_tscroll, track_list_scroll + 1);
                return {};
            } else if (max_tscroll > 0 && in_ui_rect(umx, umy, 385, 117, 16, 95)) {
                click_sfx();
                const float track_h = 95.0f;
                const float thumb_h = std::clamp((static_cast<float>(vis_rows) / static_cast<float>(vis_rows + max_tscroll)) * track_h, 12.0f, track_h);
                const float travel = std::max(1.0f, track_h - thumb_h);
                const float thumb_y = 117.0f + (static_cast<float>(std::clamp(track_list_scroll, 0, max_tscroll)) / max_tscroll) * travel;
                if (umy >= thumb_y && umy <= thumb_y + thumb_h) {
                    active_scrollbar_id = 2;
                    scrollbar_grab_dy = umy - thumb_y;
                } else if (umy < thumb_y) {
                    track_list_scroll = std::max(0, track_list_scroll - vis_rows);
                    active_scrollbar_id = -2;
                } else {
                    track_list_scroll = std::min(max_tscroll, track_list_scroll + vis_rows);
                    active_scrollbar_id = -2;
                }
                return {};
            }
        }
        if (in_ui_rect(umx, umy, 202, 247, 72, 22)) {
            click_sfx();
            const std::string tname = (selected_track_idx >= 0 && selected_track_idx < total)
                                          ? music_tracks[selected_track_idx]
                                          : std::string();
            return {UiActionType::PlayMusicTrack, tname, {}, 0, selected_track_idx, 0};
        } else if (in_ui_rect(umx, umy, 299, 247, 72, 22)) {
            click_sfx();
            repeat_track = false;
            return {UiActionType::StopMusic, {}, {}, 0, 0, 0};
        } else if (in_ui_rect(umx, umy, 252, 291, 72, 22)) {
            click_sfx();
            screen = AppScreen::GameSettings;
        }
    } else if (screen == AppScreen::OptionsOverlay) {
        if (in_game_is_multiplayer) {
            if (in_ui_rect(umx, umy, 233, 185, 140, 20)) {
                click_sfx();
                in_game_overlay = true;
                return_screen = AppScreen::OptionsOverlay;
                screen = AppScreen::MpGameSettings;
            } else if (in_ui_rect(umx, umy, 233, 210, 140, 20)) {
                click_sfx();
                screen = AppScreen::MpAbortConfirm;
            } else if (in_ui_rect(umx, umy, 233, 235, 140, 20)) {
                click_sfx();
                screen = AppScreen::Playing;
                return {UiActionType::ResumeGame, {}, {}, 0, 0, 0};
            }
        } else if (in_game_is_skirmish) {
            if (in_ui_rect(umx, umy, 233, 110, 140, 20)) {
                click_sfx();
                open_load_save_menu(LoadSaveMode::Load, AppScreen::OptionsOverlay, true);
            } else if (in_ui_rect(umx, umy, 233, 135, 140, 20)) {
                click_sfx();
                open_load_save_menu(LoadSaveMode::Save, AppScreen::OptionsOverlay, true);
                save_edit_text = active_mission_id;
            } else if (in_ui_rect(umx, umy, 233, 160, 140, 20)) {
                click_sfx();
                open_load_save_menu(LoadSaveMode::Delete, AppScreen::OptionsOverlay, true);
            } else if (in_ui_rect(umx, umy, 233, 185, 140, 20)) {
                click_sfx();
                in_game_overlay = true;
                return_screen = AppScreen::OptionsOverlay;
                screen = AppScreen::GameSettings;
            } else if (in_ui_rect(umx, umy, 233, 210, 140, 20)) {
                click_sfx();
                screen = AppScreen::AbortChoice;
            } else if (in_ui_rect(umx, umy, 233, 235, 140, 20)) {
                click_sfx();
                screen = AppScreen::Playing;
                return {UiActionType::ResumeGame, {}, {}, 0, 0, 0};
            }
        } else {
            if (in_ui_rect(umx, umy, 233, 110, 140, 20)) {
                click_sfx();
                open_load_save_menu(LoadSaveMode::Load, AppScreen::OptionsOverlay, true);
            } else if (in_ui_rect(umx, umy, 233, 135, 140, 20)) {
                click_sfx();
                open_load_save_menu(LoadSaveMode::Save, AppScreen::OptionsOverlay, true);
                save_edit_text = active_mission_id;
            } else if (in_ui_rect(umx, umy, 233, 160, 140, 20)) {
                click_sfx();
                open_load_save_menu(LoadSaveMode::Delete, AppScreen::OptionsOverlay, true);
            } else if (in_ui_rect(umx, umy, 233, 185, 140, 20)) {
                click_sfx();
                in_game_overlay = true;
                return_screen = AppScreen::OptionsOverlay;
                screen = AppScreen::GameSettings;
            } else if (in_ui_rect(umx, umy, 233, 210, 140, 20)) {
                click_sfx();
                screen = AppScreen::AbortChoice;
            } else if (in_ui_rect(umx, umy, 233, 235, 140, 20)) {
                click_sfx();
                briefing_scroll = 0;
                screen = AppScreen::MissionBriefing;
            } else if (in_ui_rect(umx, umy, 233, 260, 140, 20)) {
                click_sfx();
                screen = AppScreen::Playing;
                return {UiActionType::ResumeGame, {}, {}, 0, 0, 0};
            }
        }
    } else if (screen == AppScreen::MpGameSettings) {
        active_slider_id = -1;
        if (in_ui_rect(umx, umy, 286, 126, 100, 20)) {
            click_sfx();
            active_slider_id = 20;
            const int prev_gs = mp_session ? mp_session->synced_game_speed() : settings.game_speed;
            const float f = std::clamp((umx - 290.0f) / 92.0f, 0.0f, 1.0f);
            const int gs = std::clamp(15 + static_cast<int>(std::lround(f * 17.0f)) * 5, 15, 100);
            settings.game_speed = gs;
            settings.game_speed_hz = game_speed_to_hz(gs);
            if (gs != prev_gs) {
                return {UiActionType::SetMpGameSpeed, {}, {}, 0, gs, 0};
            }
            return {};
        } else if (in_ui_rect(umx, umy, 286, 158, 100, 20)) {
            click_sfx();
            active_slider_id = 21;
            const float f = std::clamp((umx - 290.0f) / 92.0f, 0.0f, 1.0f);
            settings.scroll_speed = std::clamp(4 + static_cast<int>(std::lround(f * 18.0f)) * 2, 4, 40);
            return {UiActionType::ApplySettings, {}, {}, 0, 0, 0};
        } else if (in_ui_rect(umx, umy, 286, 186, 100, 20)) {
            active_slider_id = 22;
            const float f = std::clamp((umx - 290.0f) / 92.0f, 0.0f, 1.0f);
            settings.sfx_vol = std::clamp(static_cast<int>(std::lround(f * 20.0f)) * 5, 0, 100);
            if (audio) {
                audio->set_sfx_volume(settings.sfx_vol / 100.0f);
                audio->play_ui_click_sfx("BUTTON1.WAV", click_in_game);   // options.uil fxVol PlaySample BUTTON (F12)
            }
            return {UiActionType::ApplySettings, {}, {}, 0, 0, 0};
        } else if (in_ui_rect(umx, umy, 264, 223, 72, 22)) {
            click_sfx();
            screen = AppScreen::OptionsOverlay;
        }
    } else if (screen == AppScreen::MpAbortConfirm) {
        if (in_ui_rect(umx, umy, 158, 240, 80, 20)) {
            click_sfx();
            in_game_overlay = false;
            return {UiActionType::MpAbortToAi, {}, {}, 0, 0, 0};
        } else if (in_ui_rect(umx, umy, 240, 240, 80, 20)) {
            click_sfx();
            in_game_overlay = false;
            return {UiActionType::MpSurrender, {}, {}, 0, 0, 0};
        } else if (in_ui_rect(umx, umy, 322, 240, 80, 20)) {
            click_sfx();
            screen = AppScreen::OptionsOverlay;
        }
    } else if (screen == AppScreen::MpWaiting) {
        if (in_ui_rect(umx, umy, 250, 225, 140, 20)) {
            click_sfx();
            in_game_overlay = false;
            return {UiActionType::MpLeaveSession, {}, {}, 0, 0, 0};
        }
    } else if (screen == AppScreen::MpOutOfSync) {
        if (in_ui_rect(umx, umy, 250, 225, 140, 20)) {
            click_sfx();
            in_game_overlay = false;
            return {UiActionType::MpAckOutOfSync, {}, {}, 0, 0, 0};
        }
    } else if (screen == AppScreen::MpTimeout) {
        if (in_ui_rect(umx, umy, 250, 225, 140, 20)) {
            click_sfx();
            in_game_overlay = false;
            return {UiActionType::MpLeaveSession, {}, {}, 0, 0, 0};
        }
    } else if (screen == AppScreen::MpNetError) {
        if (in_ui_rect(umx, umy, 250, 225, 140, 20)) {
            click_sfx();
            in_game_overlay = false;
            transition_to(AppScreen::MultiplayerType);
        }
    } else if (screen == AppScreen::AbortChoice) {
        if (in_ui_rect(umx, umy, 177, 240, 80, 20)) {
            click_sfx();
            screen = AppScreen::ConfirmAbort;
        } else if (in_ui_rect(umx, umy, 264, 240, 80, 20)) {
            click_sfx();
            screen = AppScreen::ConfirmRestart;
        } else if (in_ui_rect(umx, umy, 351, 240, 80, 20)) {
            click_sfx();
            screen = AppScreen::OptionsOverlay;
        }
    } else if (screen == AppScreen::ConfirmAbort) {
        if (in_ui_rect(umx, umy, 218, 259, 80, 20)) {
            click_sfx();
            if (audio) {
                // 0x4762f0 S_MISSIONABORT -> 0x46f900(.., 1, 0, 0); house 0 -> A, 1 -> H, else O (0x46f900.c)
                const char* abort_aud = (selected_house == 0) ? "AI_ABORT.AUD"
                                      : (selected_house == 1) ? "HI_ABORT.AUD"
                                                              : "OI_ABORT.AUD";
                audio->play_sample(abort_aud, true);
            }
            in_game_overlay = false;
            screen = AppScreen::MainMenu;
            return {UiActionType::ReturnMainMenu, {}, {}, 0, 0, 0};
        } else if (in_ui_rect(umx, umy, 310, 259, 80, 20)) {
            click_sfx();
            screen = AppScreen::AbortChoice;
        }
    } else if (screen == AppScreen::ConfirmRestart) {
        if (in_ui_rect(umx, umy, 218, 259, 80, 20)) {
            click_sfx();
            in_game_overlay = false;
            screen = AppScreen::Playing;
            return {UiActionType::RestartMission, {}, {}, 0, 0, 0};
        } else if (in_ui_rect(umx, umy, 310, 259, 80, 20)) {
            click_sfx();
            screen = AppScreen::AbortChoice;
        }
    } else if (screen == AppScreen::MissionBriefing) {
        active_scrollbar_id = -1;
        const int max_bscroll = std::max(0, max_briefing_scroll);
        if (in_ui_rect(umx, umy, 422, 90, 16, 16)) {
            click_sfx();
            briefing_scroll = std::max(0, briefing_scroll - 1);
        } else if (in_ui_rect(umx, umy, 422, 299, 16, 16)) {
            click_sfx();
            briefing_scroll = std::min(max_bscroll, briefing_scroll + 1);
        } else if (max_bscroll > 0 && in_ui_rect(umx, umy, 422, 106, 16, 193)) {
            click_sfx();
            const float track_h = 193.0f;
            const float thumb_h = std::clamp((14.0f / static_cast<float>(14 + max_bscroll)) * track_h, 12.0f, track_h);
            const float travel = std::max(1.0f, track_h - thumb_h);
            const float thumb_y = 106.0f + (static_cast<float>(std::clamp(briefing_scroll, 0, max_bscroll)) / max_bscroll) * travel;
            if (umy >= thumb_y && umy <= thumb_y + thumb_h) {
                active_scrollbar_id = 3;
                scrollbar_grab_dy = umy - thumb_y;
            } else if (umy < thumb_y) {
                briefing_scroll = std::max(0, briefing_scroll - 14);
                active_scrollbar_id = -2;
            } else {
                briefing_scroll = std::min(max_bscroll, briefing_scroll + 14);
                active_scrollbar_id = -2;
            }
        } else if (in_ui_rect(umx, umy, 274, 342, 72, 22)) {
            click_sfx();
            screen = AppScreen::OptionsOverlay;
        }
    } else if (screen == AppScreen::HelpModal) {
        if (in_ui_rect(umx, umy, 405, 318, 80, 20)) {
            click_sfx();
            in_game_overlay = false;
            screen = AppScreen::Playing;
            return {UiActionType::ResumeGame, {}, {}, 0, 0, 0};
        }
    } else if (screen == AppScreen::ScoreScreen) {
        // Clicking anywhere while the sequential Campaign bar count-up is running skips straight to completion (0x43d820)
        if (!score_summary.is_skirmish && !score_summary.is_multiplayer && skip_score_anim()) {
            return {};
        }
        if (in_ui_rect(umx, umy, 533, 367, 72, 22)) {
            click_sfx();
            edit_focus = UiEditFocus::None;
            if (!score_summary.is_skirmish && !score_summary.is_multiplayer &&
                active_high_score_slot >= 0 && active_high_score_slot < 6) {
                if (!high_scores[active_high_score_slot].name.empty()) {
                    player_name = high_scores[active_high_score_slot].name;
                }
                save_high_scores_dat(default_hs_dat_path());
            }
            if (score_summary.is_multiplayer) {
                in_game_overlay = false;
                return {UiActionType::MpFinishScore, {}, {}, 0, 0, 0};
            }
            if (!score_summary.is_skirmish) {
                if (score_summary.victory) {
                    if (selected_mission_num < 9) {
                        ++selected_mission_num;
                        in_game_overlay = false;
                        transition_to(AppScreen::CampaignMap);
                        return {UiActionType::OpenCampaignMap, {},
                                get_globe_voice_key(selected_house, selected_mission_num),
                                selected_house, selected_mission_num, 0};
                    }
                    // 0x4738b0:396: Campaign Mission 9 Victory transitions to Credits
                    in_game_overlay = false;
                    credits_start_ms_ = SDL_GetTicks();
                    transition_to(AppScreen::Credits);
                    if (audio) {
                        audio->set_repeat_track(false);
                        audio->stop_music();
                    }
                    return {UiActionType::StopMusic, {}, {}, 0, 0, 0};
                }
                // 0x4738b0:484 + Replay.uil: Campaign Defeat offers Replay.uil (Yes=Restart / No=Globe)
                replay_is_skirmish = false;
                screen = AppScreen::ReplayMission;
                return {};
            }
            // 0x4738b0: Skirmish ScoreScreen Continue returns to SkirmishSetup and stops SCORE.AUD
            in_game_overlay = false;
            edit_focus = UiEditFocus::SkirmishName;
            transition_to(AppScreen::SkirmishSetup);
            if (audio) {
                audio->set_repeat_track(false);
                audio->stop_music();
            }
            return {UiActionType::StopMusic, {}, {}, 0, 0, 0};
        }
    } else if (screen == AppScreen::ReplayMission) {
        if (replay_is_skirmish || score_summary.is_skirmish) {
            // REPLAYM.uil (0x8d7720:250): Yes(158,240,80,20) = RestartMission, No(322,240,80,20) = ScoreScreen
            if (in_ui_rect(umx, umy, 158, 240, 80, 20)) {
                click_sfx();
                replay_is_skirmish = false;
                replay_skirmish_declined = false;
                in_game_overlay = false;
                screen = AppScreen::Playing;
                return {UiActionType::RestartMission, {}, {}, 0, 0, 0};
            } else if (in_ui_rect(umx, umy, 322, 240, 80, 20)) {
                click_sfx();
                replay_is_skirmish = false;
                replay_skirmish_declined = true;
                in_game_overlay = false;
                transition_to(AppScreen::ScoreScreen);
                if (audio) audio->play_music_by_name("SCORE");
                return {};
            }
        } else {
            if (in_ui_rect(umx, umy, 224, 215, 80, 20)) {
                click_sfx();
                in_game_overlay = false;
                screen = AppScreen::Playing;
                return {UiActionType::RestartMission, {}, {}, 0, 0, 0};
            } else if (in_ui_rect(umx, umy, 336, 215, 80, 20)) {
                click_sfx();
                in_game_overlay = false;
                transition_to(AppScreen::CampaignMap);
                return {UiActionType::OpenCampaignMap, {},
                        get_globe_voice_key(selected_house, selected_mission_num),
                        selected_house, selected_mission_num, 0};
            }
        }
    }
    return {};
}

UiAction UiManager::handle_drag(int mx, int my, int w, int h, AudioEngine* audio) {
    if (active_slider_id == -2 || active_scrollbar_id == -2) {
        // Track click already stepped by ±1 notch/page; ignore mouse jitter until button-up
        return {};
    }
    const UiTransform tf = UiTransform::compute(w, h, false);
    float umx = 0.0f, umy = 0.0f;
    tf.to_ui(mx, my, umx, umy);

    // CValueBar::HandleMouseMove (0x48c9c0):
    // Maps knob left edge across travel = (sw0 - knob_w) = 74px and rounds to nearest discrete step
    auto drag_bar = [&](int sid, float sx0, float sy0, float sw0, float sh0,
                        int& val, int min_v, int max_v, int step_v) -> bool {
        const bool grabbed = (active_slider_id == sid);
        if (!grabbed && (active_slider_id >= 0 || !in_ui_rect(umx, umy, sx0 - 4.0f, sy0, sw0 + 8.0f, sh0))) {
            return false;
        }
        if (max_v <= min_v || step_v <= 0) return true;
        const float knob_w = std::max(8.0f, std::floor(sw0 / 5.0f));
        const float travel = std::max(1.0f, sw0 - knob_w);
        const float gdx = grabbed ? slider_grab_dx : (knob_w * 0.5f);
        const float frac = std::clamp((umx - gdx - sx0) / travel, 0.0f, 1.0f);
        const int num_steps = std::max(1, (max_v - min_v) / step_v);
        val = std::clamp(min_v + static_cast<int>(std::lround(frac * num_steps)) * step_v, min_v, max_v);
        return true;
    };

    if (screen == AppScreen::GameSettings) {
        if (drag_bar(0, 290, 121, 92, 20, settings.game_speed, 15, 100, 5)) {
            settings.game_speed_hz = game_speed_to_hz(settings.game_speed);
            return {UiActionType::ApplySettings, {}, {}, 0, 0, 0};
        }
        if (drag_bar(1, 290, 151, 92, 20, settings.scroll_speed, 4, 40, 2) ||
            drag_bar(2, 290, 181, 92, 20, settings.music_vol, 0, 100, 5)) {
            return {UiActionType::ApplySettings, {}, {}, 0, 0, 0};
        }
        int new_sfx = settings.sfx_vol;
        if (drag_bar(3, 290, 211, 92, 20, new_sfx, 0, 100, 5)) {
            if (new_sfx != settings.sfx_vol) {
                settings.sfx_vol = new_sfx;
                if (audio) {
                    audio->set_sfx_volume(settings.sfx_vol / 100.0f);
                    audio->play_ui_click_sfx("BUTTON1.WAV", in_game_overlay);   // options.uil fxVol PlaySample BUTTON (F12)
                }
            }
            return {UiActionType::ApplySettings, {}, {}, 0, 0, 0};
        }
    } else if (screen == AppScreen::MpGameSettings) {
        const int prev_mp_gs = mp_session ? mp_session->synced_game_speed() : settings.game_speed;
        int mp_gs = prev_mp_gs;
        if (drag_bar(20, 290, 126, 92, 20, mp_gs, 15, 100, 5)) {
            settings.game_speed = mp_gs;
            settings.game_speed_hz = game_speed_to_hz(mp_gs);
            if (mp_gs != prev_mp_gs) {
                return {UiActionType::SetMpGameSpeed, {}, {}, 0, mp_gs, 0};
            }
            return {};
        }
        if (drag_bar(21, 290, 158, 92, 20, settings.scroll_speed, 4, 40, 2)) {
            return {UiActionType::ApplySettings, {}, {}, 0, 0, 0};
        }
        int new_sfx = settings.sfx_vol;
        if (drag_bar(22, 290, 186, 92, 20, new_sfx, 0, 100, 5)) {
            if (new_sfx != settings.sfx_vol) {
                settings.sfx_vol = new_sfx;
                if (audio) {
                    audio->set_sfx_volume(settings.sfx_vol / 100.0f);
                    audio->play_ui_click_sfx("BUTTON1.WAV", false);   // lobby: menu volume 100 (0x4762f0)
                }
            }
            return {UiActionType::ApplySettings, {}, {}, 0, 0, 0};
        }
    } else if (screen == AppScreen::MpHostSetup) {
        const int vis_rows = 7;
        const int max_mscroll = std::max(0, static_cast<int>(skirmish_maps.size()) - vis_rows);
        if (max_mscroll > 0 && (active_scrollbar_id == 5 || (active_scrollbar_id == -1 && in_ui_rect(umx, umy, 595, 74, 16, 80)))) {
            const float track_h = 80.0f;
            const float thumb_h = std::clamp((static_cast<float>(vis_rows) / static_cast<float>(vis_rows + max_mscroll)) * track_h, 12.0f, track_h);
            const float travel = std::max(1.0f, track_h - thumb_h);
            const float gdy = (active_scrollbar_id == 5) ? scrollbar_grab_dy : (thumb_h * 0.5f);
            const float f = std::clamp((umy - gdy - 74.0f) / travel, 0.0f, 1.0f);
            skirmish_map_scroll = std::clamp(static_cast<int>(std::lround(f * max_mscroll)), 0, max_mscroll);
            return {UiActionType::ApplySettings, {}, {}, 0, 0, 0};
        }
        const std::string cur_mcode = skirmish_maps.empty() ? "2PLAY1" : skirmish_maps[selected_skirmish_idx % skirmish_maps.size()];
        const int cur_humans = mp_session ? std::max(1, mp_session->connected_human_count()) : 1;
        const int max_mp_ai = std::clamp(max_players_for_map(cur_mcode) - cur_humans, 0, kMaxMatchSides - 1);
        if (drag_bar(30, 152, 178, 92, 16, skirmish_unit_count, 0, 10, 1) ||
            drag_bar(31, 152, 194, 92, 16, skirmish_tech_level, 1, 7, 1) ||
            drag_bar(32, 152, 210, 92, 16, skirmish_credits, 2500, 7000, 500) ||
            (max_mp_ai > 0 && drag_bar(33, 152, 226, 92, 16, skirmish_ai_count, 0, max_mp_ai, 1))) {
            if (mp_session) {
                const int map_max_p = (mp_session->mode() == MpTransportMode::InternetRelay)
                                          ? std::min(mp_max_players, max_players_for_map(cur_mcode))
                                          : max_players_for_map(cur_mcode);
                mp_session->host_set_match_options(cur_mcode, skirmish_unit_count, skirmish_tech_level,
                                                   skirmish_credits, skirmish_ai_count, skirmish_crates, skirmish_worms,
                                                   map_max_p);
                skirmish_ai_count = mp_session->ai_players();
            }
            return {UiActionType::ApplySettings, {}, {}, 0, 0, 0};
        }
    } else if (screen == AppScreen::SoundJukebox) {
        const int vis_rows = 8;
        const int max_tscroll = std::max(0, static_cast<int>(music_tracks.size()) - vis_rows);
        if (max_tscroll > 0 && (active_scrollbar_id == 2 || (active_scrollbar_id == -1 && in_ui_rect(umx, umy, 383, 117, 20, 95)))) {
            const float track_h = 95.0f;
            const float thumb_h = std::clamp((static_cast<float>(vis_rows) / static_cast<float>(vis_rows + max_tscroll)) * track_h, 12.0f, track_h);
            const float travel = std::max(1.0f, track_h - thumb_h);
            const float gdy = (active_scrollbar_id == 2) ? scrollbar_grab_dy : (thumb_h * 0.5f);
            const float f = std::clamp((umy - gdy - 117.0f) / travel, 0.0f, 1.0f);
            track_list_scroll = static_cast<int>(std::lround(f * max_tscroll));
            return {UiActionType::ApplySettings, {}, {}, 0, 0, 0};
        }
    } else if (screen == AppScreen::SkirmishSetup) {
        const int vis_rows = 7;
        const int max_mscroll = std::max(0, static_cast<int>(skirmish_maps.size()) - vis_rows);
        if (max_mscroll > 0 && (active_scrollbar_id == 1 || (active_scrollbar_id == -1 && in_ui_rect(umx, umy, 497, 131, 20, 73)))) {
            const float track_h = 73.0f;
            const float thumb_h = std::clamp((static_cast<float>(vis_rows) / static_cast<float>(vis_rows + max_mscroll)) * track_h, 12.0f, track_h);
            const float travel = std::max(1.0f, track_h - thumb_h);
            const float gdy = (active_scrollbar_id == 1) ? scrollbar_grab_dy : (thumb_h * 0.5f);
            const float f = std::clamp((umy - gdy - 131.0f) / travel, 0.0f, 1.0f);
            skirmish_map_scroll = static_cast<int>(std::lround(f * max_mscroll));
            return {UiActionType::ApplySettings, {}, {}, 0, 0, 0};
        }
        const std::string cur_stem = (!skirmish_maps.empty() && selected_skirmish_idx < static_cast<int>(skirmish_maps.size()))
                                         ? skirmish_maps[selected_skirmish_idx] : "2PLAY1";
        const int max_ai = std::min(kMaxMatchSides - 1, max_ai_for_map_code(cur_stem));
        if (drag_bar(10, 226, 272, 92, 16, skirmish_unit_count, 0, 10, 1) ||
            drag_bar(11, 226, 290, 92, 16, skirmish_tech_level, 1, 7, 1) ||
            drag_bar(12, 226, 308, 92, 16, skirmish_credits, 2500, 7000, 500) ||
            drag_bar(13, 226, 326, 92, 16, skirmish_ai_count, 1, max_ai, 1)) {
            return {UiActionType::ApplySettings, {}, {}, 0, 0, 0};
        }
    } else if (screen == AppScreen::LoadSaveMenu) {
        const int max_sscroll = std::max(0, static_cast<int>(save_entries.size()) - 8);
        if (max_sscroll > 0 && active_scrollbar_id == 4) {
            const float track_h = 193.0f;
            const float thumb_h = std::clamp((8.0f / static_cast<float>(8 + max_sscroll)) * track_h, 12.0f, track_h);
            const float travel = std::max(1.0f, track_h - thumb_h);
            const float f = std::clamp((umy - scrollbar_grab_dy - 91.0f) / travel, 0.0f, 1.0f);
            save_list_scroll = std::clamp(static_cast<int>(std::lround(f * max_sscroll)), 0, max_sscroll);
            return {UiActionType::ApplySettings, {}, {}, 0, 0, 0};
        }
    } else if (screen == AppScreen::MissionBriefing) {
        const int max_bscroll = std::max(0, max_briefing_scroll);
        if (max_bscroll > 0 && active_scrollbar_id == 3) {
            const float track_h = 193.0f;
            const float thumb_h = std::clamp((14.0f / static_cast<float>(14 + max_bscroll)) * track_h, 12.0f, track_h);
            const float travel = std::max(1.0f, track_h - thumb_h);
            const float f = std::clamp((umy - scrollbar_grab_dy - 106.0f) / travel, 0.0f, 1.0f);
            briefing_scroll = std::clamp(static_cast<int>(std::lround(f * max_bscroll)), 0, max_bscroll);
            return {UiActionType::ApplySettings, {}, {}, 0, 0, 0};
        }
    }
    return {};
}

}  // namespace d2k
