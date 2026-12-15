#include "game/renderer.h"

#include "game/orig_building.h"
#include "game/orig_combat.h"
#include "game/orig_render.h"
#include "game/modern_input.h"
#include "game/original_tables.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace d2k {

namespace {

constexpr uint16_t rgb555(int r, int g, int b) {
    return static_cast<uint16_t>(((r & 31) << 10) | ((g & 31) << 5) | (b & 31));
}

constexpr uint16_t kColWhite = rgb555(31, 31, 31);
constexpr float kTwoPi = 6.28318530717958647692f;


// Authentic 360-degree clockwise Dune 2000 sidebar clock-sweep overlay (UpdateIconImage 0x4263b0 + FUN_004326b0 mode 0):
// Unswept sector uses Westwood monochrome grey ((r + g + b) / 6 + 3), swept clockwise with full-color pixels
void darken_clock_sweep(Framebuffer& fb, int x0, int y0, int iw, int ih, float frac_done, const ClipRect& clip) {
    frac_done = std::clamp(frac_done, 0.0f, 1.0f);
    if (frac_done >= 1.0f) return;
    const float sweep_angle = frac_done * kTwoPi;
    const float cx = static_cast<float>(x0) + iw * 0.5f;
    const float cy = static_cast<float>(y0) + ih * 0.5f;
    const int rx0 = std::max(x0, std::max(0, clip.x0));
    const int ry0 = std::max(y0, std::max(0, clip.y0));
    const int rx1 = std::min(x0 + iw, std::min(fb.width(), clip.x1));
    const int ry1 = std::min(y0 + ih, std::min(fb.height(), clip.y1));
    uint16_t* dst = fb.pixels16();
    const int w = fb.width();
    for (int y = ry0; y < ry1; ++y) {
        uint16_t* row = dst + y * w;
        const float dy = static_cast<float>(y) + 0.5f - cy;
        for (int x = rx0; x < rx1; ++x) {
            const float dx = static_cast<float>(x) + 0.5f - cx;
            // Clockwise angle starting from 12 o'clock (0..2pi)
            float ang = std::atan2(dx, -dy);
            if (ang < 0.0f) ang += kTwoPi;
            if (ang >= sweep_angle) {
                const uint16_t px = row[x];
                const int grey = std::min(31, (((px >> 10) & 31) + ((px >> 5) & 31) + (px & 31)) / 6 + 3);
                row[x] = static_cast<uint16_t>((grey << 10) | (grey << 5) | grey);
            }
        }
    }
}

// Gruntmods 0x8d77c0 + 0x8d8320 16-handle FONTCOL inline ^0..^F palette table & renderer
std::array<uint16_t, 16> make_hud_color_palette(uint8_t handle, const DuneFont& font_large, const GameData& gd) {
    switch (handle & 0x0Fu) {
        case 0: return font_large.has_colour_palette() ? font_large.base_palette() : DuneFont::make_solid_palette(kColWhite, 0);
        case 1: return DuneFont::make_solid_palette(rgb555(31, 6, 6), 0);
        case 2: return DuneFont::make_solid_palette(rgb555(31, 31, 0), 0);
        case 3: return DuneFont::make_solid_palette(rgb555(4, 29, 4), 0);
        case 4: return DuneFont::make_solid_palette(rgb555(8, 16, 31), 0);
        case 5: return DuneFont::make_solid_palette(gd.house_colours[3][8], 0);
        case 6: return DuneFont::make_solid_palette(gd.house_colours[4][8], 0);
        case 7: return DuneFont::make_solid_palette(gd.house_colours[5][8], 0);
        case 8: return DuneFont::make_solid_palette(gd.house_colours[6][8], 0);
        case 9: return DuneFont::make_solid_palette(rgb555(22, 22, 22), 0);
        default: {
            const uint16_t hc = gd.house_colours[(handle - 10u) & 7u][8];
            return DuneFont::make_solid_palette(hc, 0);
        }
    }
}

void draw_hud_message_colored(
    Framebuffer& fb,
    const DuneFont& font_large,
    const GameData& gd,
    int x,
    int y,
    const std::string& raw_text,
    int max_right_x,
    const ClipRect& clip
) {
    uint8_t cur_handle = 2;  // Default handle 2 = bright Yellow (0x8d77c0)
    auto cur_pal = make_hud_color_palette(cur_handle, font_large, gd);
    int pen_x = x;
    std::string span;
    auto flush_span = [&]() {
        if (span.empty()) return;
        while (!span.empty() && pen_x + font_large.measure_text(span) >= max_right_x) {
            span.pop_back();
        }
        if (!span.empty()) {
            font_large.draw_text_palette(fb, pen_x, y, span, cur_pal, clip);
            pen_x += font_large.measure_text(span) + font_large.char_spacing();
        }
        span.clear();
    };
    for (size_t i = 0; i < raw_text.size(); ++i) {
        const char ch = raw_text[i];
        if (ch == '^' && i + 1 < raw_text.size()) {
            const char nx = raw_text[i + 1];
            int hex = -1;
            if (nx >= '0' && nx <= '9') hex = nx - '0';
            else if (nx >= 'A' && nx <= 'F') hex = nx - 'A' + 10;
            else if (nx >= 'a' && nx <= 'f') hex = nx - 'a' + 10;
            if (hex >= 0) {
                flush_span();
                cur_handle = static_cast<uint8_t>(hex);
                cur_pal = make_hud_color_palette(cur_handle, font_large, gd);
                ++i;
                continue;
            }
        }
        span.push_back(ch);
    }
    flush_span();
}

}  // namespace

void render_world(
    Framebuffer& fb,
    const GameData& gd,
    const RawImage16& hd_uibb,
    const HudLayout& hud,
    const DuneFont& font_small,
    const DuneFont& font_large,
    const GameWorld& world,
    const RenderInput& in
) {
    const auto& mission = world.mission;
    const uint8_t ps = world.player_side();

    // 1. Background HD HUD frame procedurally built from original UIBB.R16 (Port of 0x8d1ce0)
    fb.blit_raw16(0, 0, hd_uibb.width, hd_uibb.height, hd_uibb.pixels.data());

    const ClipRect view_clip{hud.view_x0, hud.view_y0, hud.view_x0 + hud.view_w, hud.view_y0 + hud.view_h};
    const ClipRect full_clip{0, 0, hud.screen_w, hud.screen_h};

    fb.fill_rect(view_clip.x0, view_clip.y0, view_clip.x1, view_clip.y1, 0, view_clip);

    // 0x448490 + 0x42f813: viewport camera uses unperturbed in.cam_y; screen_shake_y shifts full backbuffer
    const int vcam_y = in.cam_y;

    // 2. Terrain + craters: 0x423d20 (main loop 0x448fde, before 0x428ca0)
    origrender::View ov{fb, gd, world, hud, in.cam_x, vcam_y, view_clip, ps, in.show_debug_info};
    origrender::orig_423d20_terrain(ov);

    // 2.2 Building & Concrete Placement Footprint Grid (exact 0x428ca0:23-41 -> 0x8d8ac0 / 0x8d9190):
    //     Drawn IMMEDIATELY on top of terrain/craters, underneath foundations, units, buildings, aircraft, explosions, & shroud
    //     If ANY cell of the footprint falls outside map bounds, ALL cells of the footprint render RED (place_red)
    if (world.placing_building && world.player_eco().bldg_queue.done() &&
        in.mouse_x < hud.view_w && in.mouse_y >= hud.view_y0) {
        const int btype = world.player_eco().bldg_queue.building_type;
        if (btype >= 0 && btype < static_cast<int>(gd.buildings.size())) {
            const auto& bt = gd.buildings[btype];
            const uint32_t pmask = bt.placement_mask();
            const int tx = (in.mouse_x + in.cam_x) / 32;
            const int ty = (in.mouse_y - hud.view_y0 + vcam_y) / 32;
            const bool no_conc_needed = ((bt.default_bldg_flags & 0x400000u) != 0);
            bool any_oob = false;
            for (int dy = 0; dy < 4 && !any_oob; ++dy) {
                for (int dx = 0; dx < 4; ++dx) {
                    if ((pmask & (1u << (dy * 4 + dx))) != 0 && !mission.in_bounds(tx + dx, ty + dy)) {
                        any_oob = true;
                        break;
                    }
                }
            }
            for (int dy = 0; dy < 4; ++dy) {
                for (int dx = 0; dx < 4; ++dx) {
                    const uint32_t bit = 1u << (dy * 4 + dx);
                    if ((pmask & bit) == 0) continue;
                    const int cx = tx + dx;
                    const int cy = ty + dy;
                    const bool tile_ok = !any_oob && world.is_placement_tile_valid(ps, btype, tx, ty, cx, cy, gd);
                    // 0x8d8ac0 + 0x8d9190: Concrete Slabs (beh==15, impassable_mask != 0) draw place_yellow on bare rock
                    const bool cell_needs_conc = !no_conc_needed && ((bt.impassable_mask & bit) != 0u);
                    const bool is_green = !cell_needs_conc || (mission.in_bounds(cx, cy) && mission.at(cx, cy).has_concrete);
                    const SpriteR16* tile_spr = !tile_ok ? gd.place_red
                                              : is_green ? gd.place_green
                                                         : gd.place_yellow;
                    if (tile_spr) {
                        fb.blit_sprite(cx * 32 - in.cam_x, cy * 32 - vcam_y + hud.view_y0, tile_spr, view_clip, true, true, nullptr);
                    }
                }
            }
        }
    }

    // 3..8. 0x428ca0 battlefield (0x42af00, 0x427d50, 0x45d550, 0x428e30 + 0x4282f0 / 0x42a5d0,
    //       0x428070, 0x428220, 0x423fb0): src/game/orig_render.cpp
    origrender::orig_428ca0_battlefield(ov);

    // 9. Drag selection box 0x423c50 (main loop 0x449031, after 0x428ca0)
    if (in.dragging && (std::abs(in.mouse_x - in.drag_x0) > 4 || std::abs(in.mouse_y - in.drag_y0) > 4)) {
        origrender::orig_423c50_drag_box(ov, in.drag_x0, in.drag_y0, std::min(in.mouse_x, hud.view_w - 1),
                                         std::max(in.mouse_y, hud.view_y0));
    }


    // 9.5 Authentic Mission Countdown Timer in top-right of viewport (Port of FUN_008d84b0:26-33)
    if (mission.mission_timer >= 0) {
        const int mins = mission.mission_timer / 1500;
        const int secs = (mission.mission_timer / 25) % 60;
        char tbuf[16];
        std::snprintf(tbuf, sizeof(tbuf), "%02d:%02d", mins, secs);
        const int timer_x = hud.sidebar_x - 60;  // 0x1A4 (420) on 640x400 + (W - 640)
        const int timer_y = hud.view_y0 + 4;     // DAT_004e41dc + 4 = 24
        const auto timer_pal = font_large.has_colour_palette()
                                   ? font_large.base_palette()
                                   : DuneFont::make_gradient_palette(0xFF4030u, 0xA01010u, 0);
        font_large.draw_text_palette(fb, timer_x, timer_y, tbuf, timer_pal, view_clip);
    }

    // 10. OPTIONS button [11] pressed state + HUD messages (Gruntmods 0x8d77c0 / 0x8d84b0: handle 2 yellow with
    //     a black outline below the top bar at x=8, y=view_y0+4+row*20)
    {
        const auto& opt_btn = gd.ui_r16.buttons[11];
        const bool opt_down = in.mouse_left_down && in.mouse_x < 62 && in.mouse_y < 20;
        if (opt_down && opt_btn.down) {
            fb.blit_sprite(0, 0, opt_btn.down.get(), full_clip, true, false, nullptr);
        }
        // (the label "OPTIONS" is part of the UIBB.R16 art drawn with the frame above; the pressed state is
        // button [11]'s down sprite)

        const int max_vis = std::clamp<int>(gd.vars.max_chat_messages, 1, 8);
        int drawn_rows = 0;
        // Gamemsg.uil: playerName (10, 22, 120, 20) + msgEdit (140, 22, 280, 20) in Green
        if (in.chat_prompt_open) {
            const uint16_t kChatGreen = rgb555(4, 30, 4);
            const std::string recip = (in.chat_recipient && in.chat_recipient[0] != '\0')
                                          ? std::string(in.chat_recipient)
                                          : std::string("All : ");
            const std::string msg_txt = in.chat_buffer ? std::string(in.chat_buffer) : std::string();
            const int py = hud.view_y0 + 2;  // Y = 22 when view_y0 == 20
            font_large.draw_text(fb, 11, py + 1, recip, 0, view_clip, false);
            font_large.draw_text(fb, 10, py, recip, kChatGreen, view_clip, false);
            const int edit_x = std::max(140, 14 + font_large.measure_text(recip));
            font_large.draw_text(fb, edit_x + 1, py + 1, msg_txt, 0, view_clip, false);
            font_large.draw_text(fb, edit_x, py, msg_txt, kChatGreen, view_clip, false);
            const uint64_t blink = (in.render_ms > 0) ? (in.render_ms / 600ULL) : (world.tick / 10u);
            if ((blink & 1ULL) == 0ULL) {
                const int cx = edit_x + (msg_txt.empty() ? 0 : font_large.measure_text(msg_txt) + 1);
                fb.fill_rect(cx, py + 12, cx + 6, py + 14, kChatGreen, view_clip);
            }
            drawn_rows = 1;
        }
        // 0x8d84b0:58-81 + 0x8d8320: newest messages + inline ^0..^F FONTCOL color codes
        for (const auto& hm : world.hud_messages) {
            if (hm.expire_tick <= world.tick || hm.text.empty()) continue;
            const int my = hud.view_y0 + 4 + drawn_rows * 20;  // Y = 24, 44, 64, 84, 104
            draw_hud_message_colored(fb, font_large, gd, 8, my, hm.text, hud.view_w - 4, view_clip);
            if (++drawn_rows >= max_vis + (in.chat_prompt_open ? 1 : 0)) break;
        }
        if (world.is_multiplayer && world.side_defeated[world.player_side()] &&
            world.outcome == MissionOutcome::Playing) {
            const std::string spec_msg = "SPECTATOR MODE - DEFEATED (ESC TO LEAVE)";
            const int tw = font_small.measure_text(spec_msg);
            const int sx = hud.view_w / 2;
            const int sy = hud.screen_h - 22;
            const int bx0 = std::max(4, sx - tw / 2 - 10);
            const int bx1 = std::min(hud.view_w - 4, sx + tw / 2 + 10);
            fb.fill_rect(bx0, sy - 3, bx1, sy + 15, rgb555(4, 3, 2), view_clip);
            fb.draw_rect_outline(bx0, sy - 3, bx1 - 1, sy + 14, rgb555(18, 13, 6), view_clip);
            font_small.draw_text_centered(fb, sx + 1, sy + 1, spec_msg, 0, view_clip, false);
            font_small.draw_text_centered(fb, sx, sy, spec_msg, rgb555(31, 26, 10), view_clip, false);
        }
    }

    // 11. Authentic 8-Digit Credits LCD Counter (Port of FUN_00425560 + FUN_004254a0: x=hud.credits_x0, y=3, step=10px!)
    {
        const ClipRect cred_clip{hud.credits_x0, 2, hud.credits_x1, 18};
        if (gd.credit_digits[0] && gd.credit_digits[10]) {
            // 0x4254a0.c:8-10: +0x24254 + +0x2425c, capped at 9999999 (0x98967f), 8 digits from 10^7
            const int cash = std::clamp(world.player_eco().total_credits(), 0, 9999999);
            int div = 10000000;
            bool started = false;
            for (int d = 0; d < 8; ++d) {
                const int v = (cash / div) % 10;
                const SpriteR16* sp = (v != 0 || started || div == 1)
                                          ? (started = true, gd.credit_digits[v])
                                          : gd.credit_digits[10];
                if (sp) fb.blit_sprite(hud.credits_x0 + d * 10, 3, sp, cred_clip, false, false, nullptr);
                div /= 10;
            }
        }
    }

    // 12. Authentic 1x1 Tactical Minimap Radar, Scanline House Crests & FUN_00425c60 Score/Stats Panel (0x426000 + 0x425c60)
    const bool radar_online = world.has_radar_online(gd);
    const bool show_minimap = radar_online && !world.radar_toggled_crest && (world.radar_view_mode == 0);
    {
        const ClipRect radar_clip{hud.radar_x, hud.radar_y, hud.radar_x + hud.radar_w, hud.radar_y + hud.radar_h};
        if (world.radar_view_mode != 0) {
            if (const auto* rbg = gd.ui_r16.radar_blank_bg.get()) {
                fb.blit_sprite(hud.radar_x, hud.radar_y, rbg, radar_clip, false, false, nullptr);
            } else {
                fb.fill_rect(radar_clip.x0, radar_clip.y0, radar_clip.x1, radar_clip.y1, 0, radar_clip);
            }

            std::array<int, 8> live_u{};
            std::array<int, 8> live_b{};
            const uint8_t side_cap = world.is_multiplayer ? 8u : 7u;
            for (const auto& u : mission.units) {
                if (!u.alive || u.side >= side_cap) continue;
                if (u.type < gd.units.size() && gd.units[u.type].behavior == 5) continue;
                ++live_u[u.side & 7u];
            }
            for (const auto& b : mission.buildings) {
                if (!b.alive || b.side >= side_cap || b.type >= gd.buildings.size()) continue;
                const uint8_t beh = gd.buildings[b.type].behavior;
                if (beh == 14 || beh == 15) continue;
                ++live_b[b.side & 7u];
            }

            auto side_text_col = [&](uint8_t s) -> uint16_t {
                // 0x425c60.c:52: saturated house signature color (house_colours[h][8]: Blue/Red/Green/Gold/Purple/Teal)
                const uint16_t c = gd.house_colours[mission.side_color[s & 7u] & 7u][8];
                int r = (c >> 10) & 31;
                int g = (c >> 5) & 31;
                int b = c & 31;
                if (r + g + b < 20) {
                    r = std::min(31, r + 8);
                    g = std::min(31, g + 8);
                    b = std::min(31, b + 8);
                }
                return rgb555(static_cast<uint8_t>(r), static_cast<uint8_t>(g), static_cast<uint8_t>(b));
            };

            const int lx = hud.radar_x + 3;
            const int rx = hud.radar_x + hud.radar_w - 3;
            auto draw_r = [&](int y, const std::string& s, uint16_t col) {
                font_small.draw_text(fb, rx - font_small.measure_text(s), y, s, col, radar_clip, false);
            };

            std::vector<uint8_t> active_sides;
            if (!world.side_is_spectator[ps]) active_sides.push_back(ps);
            for (uint8_t s = 0; s < side_cap; ++s) {
                if (s == ps || world.side_is_spectator[s]) continue;
                if (world.side_active[s] || live_u[s] > 0 || live_b[s] > 0 ||
                    world.side_units_built[s] > 0 || world.side_buildings_built[s] > 0 ||
                    world.side_casualties[s] > 0 || world.side_buildings_lost[s] > 0) {
                    if (!world.is_skirmish && world.is_allied(ps, s) && live_b[s] == 0) continue;
                    active_sides.push_back(s);
                }
            }

            if (world.radar_view_mode == 1) {
                world.radar_crest_fade = 0;
                // FUN_00425c60 Page 1 (0x425c60:40-80): ONLY Name / Score rows (no non-vanilla footer!)
                const std::string hdr_name = gd.get_text("UI_Name").empty() ? "Name" : gd.get_text("UI_Name");
                const std::string hdr_score = gd.get_text("UI_Score").empty() ? "Score" : gd.get_text("UI_Score");
                const std::string ai_lbl = gd.get_text("UI_Computer").empty() ? "Computer" : gd.get_text("UI_Computer");
                font_small.draw_text(fb, lx, hud.radar_y + 8, hdr_name, kColWhite, radar_clip, false);
                draw_r(hud.radar_y + 8, hdr_score, kColWhite);
                fb.draw_hline(lx, rx, hud.radar_y + 22, rgb555(0, 11, 0), radar_clip);

                int ry = hud.radar_y + 28;
                int ai_ord = 0;
                int total_ai = 0;
                for (uint8_t s : active_sides) {
                    if (s != ps && world.side_names[s].empty()) ++total_ai;
                }
                static constexpr const char* kHouseNames[3] = {"Atreides", "Harkonnen", "Ordos"};
                for (size_t i = 0; i < active_sides.size() && ry <= hud.radar_y + 112; ++i) {
                    const uint8_t s = active_sides[i];
                    const uint16_t scol = side_text_col(s);
                    std::string sname;
                    if (!world.side_names[s].empty() && (world.side_is_human[s] || s == ps)) {
                        sname = world.side_names[s];
                    } else if (s == ps) {
                        if (world.is_skirmish && in.player_name && in.player_name[0] != '\0') {
                            sname = in.player_name;
                        } else {
                            sname = kHouseNames[mission.side_house[ps] % 3u];
                        }
                    } else {
                        ++ai_ord;
                        sname = (total_ai > 1) ? (ai_lbl + " " + std::to_string(ai_ord)) : ai_lbl;
                    }
                    while (sname.size() > 3 && font_small.measure_text(sname) > 84) sname.pop_back();
                    const int score = world.side_enemy_units_killed[s] + world.side_enemy_bldgs_killed[s];
                    font_small.draw_text(fb, lx, ry, sname, scol, radar_clip, false);
                    draw_r(ry, std::to_string(score), scol);
                    ry += 12;
                }
            } else {
                world.radar_crest_fade = 0;
                // FUN_00425c60 Mode B (0x425c60.c:39 & 90-95): s  ub/bb  ul/bl  uk/bk
                font_small.draw_text(fb, lx, hud.radar_y + 2, "s ub/bb ul/bl uk/bk", kColWhite, radar_clip, false);
                fb.draw_hline(lx, rx, hud.radar_y + 15, rgb555(0, 11, 0), radar_clip);
                int ry = hud.radar_y + 18;
                for (size_t i = 0; i < active_sides.size() && ry <= hud.radar_y + 96; ++i) {
                    const uint8_t s = active_sides[i];
                    char rbuf[64];
                    std::snprintf(rbuf, sizeof(rbuf), "%u %2d/%-2d %2d/%-2d %2d/%-2d",
                                  static_cast<unsigned>(s),
                                  std::min(99, world.side_units_built[s]),
                                  std::min(99, world.side_buildings_built[s]),
                                  std::min(99, world.side_casualties[s]),
                                  std::min(99, world.side_buildings_lost[s]),
                                  std::min(99, world.side_enemy_units_killed[s]),
                                  std::min(99, world.side_enemy_bldgs_killed[s]));
                    font_small.draw_text(fb, lx, ry, rbuf, side_text_col(s), radar_clip, false);
                    ry += 12;
                }
                char abuf[48];
                std::snprintf(abuf, sizeof(abuf), "Active U:%d B:%d", live_u[ps], live_b[ps]);
                fb.draw_hline(lx, rx, hud.radar_y + 109, rgb555(0, 11, 0), radar_clip);
                font_small.draw_text(fb, lx, hud.radar_y + 112, abuf, side_text_col(ps), radar_clip, false);
            }
        } else if (!show_minimap) {
            // 0x425fa0 + 0x4259f0: 64-step cross-fade into offline House crest
            if (world.radar_crest_fade < 64u) ++world.radar_crest_fade;
            const int step = std::clamp<int>(world.radar_crest_fade, 1, 64);
            const uint8_t h = mission.side_house[ps] % 3;
            const auto* crest = gd.ui_r16.radar_crests[h].get();
            if (step >= 64) {
                if (crest) fb.blit_sprite(hud.radar_x, hud.radar_y, crest, radar_clip, false, false, nullptr);
            } else {
                if (const auto* rbg = gd.ui_r16.radar_blank_bg.get()) {
                    fb.blit_sprite(hud.radar_x, hud.radar_y, rbg, radar_clip, false, false, nullptr);
                } else {
                    fb.fill_rect(radar_clip.x0, radar_clip.y0, radar_clip.x1, radar_clip.y1, 0, radar_clip);
                }
                if (crest && crest->bpp == 16 && !crest->pixels16.empty()) {
                    const int cw = std::min(hud.radar_w, crest->width);
                    const int ch = std::min(hud.radar_h, crest->height);
                    for (int y = 0; y < ch; ++y) {
                        uint16_t* drow = fb.pixels16() + (hud.radar_y + y) * hud.screen_w + hud.radar_x;
                        const uint16_t* srow = crest->pixels16.data() + y * crest->width;
                        for (int x = 0; x < cw; ++x) {
                            const uint16_t sp = srow[x];
                            const uint16_t dp = drow[x];
                            const int r = (((sp >> 10) & 31) * step + ((dp >> 10) & 31) * (64 - step)) >> 6;
                            const int g = (((sp >> 5) & 31) * step + ((dp >> 5) & 31) * (64 - step)) >> 6;
                            const int b = ((sp & 31) * step + (dp & 31) * (64 - step)) >> 6;
                            drow[x] = rgb555(r, g, b);
                        }
                    }
                } else if (crest) {
                    fb.blit_sprite(hud.radar_x, hud.radar_y, crest, radar_clip, false, false, nullptr);
                }
            }
        } else {
            world.radar_crest_fade = 0;
            if (const auto* rbg = gd.ui_r16.radar_blank_bg.get()) {
                fb.blit_sprite(hud.radar_x, hud.radar_y, rbg, radar_clip, false, false, nullptr);
            } else {
                fb.fill_rect(radar_clip.x0, radar_clip.y0, radar_clip.x1, radar_clip.y1, 0, radar_clip);
            }
            // 0x426000 + 0x8e1ad0 + 0x44cd10: src/game/orig_render.cpp
            const int rw = std::min(hud.radar_w, static_cast<int>(mission.width));
            const int rh = std::min(hud.radar_h, static_cast<int>(mission.height));
            const int ox = hud.radar_x + (hud.radar_w - rw) / 2;
            const int oy = hud.radar_y + (hud.radar_h - rh) / 2;
            origrender::orig_426000_radar(ov, radar_clip, ox, oy, rw, rh);
        }
    }

    // 13. Authentic UI_ENG.R16 Power Bar (POWERR / POWERY / POWERG + power_bg, 1:1 FUN_00425860 + FUN_0046ca00!)
    std::string hover_line1;
    std::string hover_line2;
    {
        const int pwr_pct = world.power_percent(ps);
        const int capped_pct = std::clamp(pwr_pct, 0, 200);
        const SpriteR16* unlit = gd.ui_r16.power_bg.get();
        const SpriteR16* lit = (capped_pct < 51)  ? gd.ui_r16.power_red.get()
                             : (capped_pct < 100) ? gd.ui_r16.power_yellow.get()
                                                  : gd.ui_r16.power_green.get();
        const int bar_h = hud.power_y1 - hud.power_y0 + 1;
        const int target_lit_h = (capped_pct * bar_h) / 200;
        // 0x425860.c:9-60: the lit part is power% pixels of the 200-px image (min(pct, h)), redrawn
        // from the last drawn value +0x245b4 in one frame; there is no slew. (Our bar is stretched
        // to the HUD height when that is not 200: hud_layout.h.)
        world.power_bar_lit_px = target_lit_h;
        const int lit_h = std::clamp(target_lit_h, 0, bar_h);
        const int lit_start_dy = bar_h - lit_h;

        if (unlit && lit && unlit->width == 10 && unlit->height == 200 &&
            !unlit->pixels16.empty() && !lit->pixels16.empty()) {
            uint16_t* dst = fb.pixels16();
            const int mid = bar_h / 2;
            for (int dy = 0; dy < bar_h; ++dy) {
                const int y = hud.power_y0 + dy;
                if (y < 0 || y >= hud.screen_h) continue;
                int sy = dy;
                if (bar_h != 200) {
                    if (dy == mid - 1) sy = 99;       // exact built-in brass 100% power tick top
                    else if (dy == mid) sy = 100;     // exact built-in brass 100% power tick bottom
                    else sy = (dy & 3);               // exact 4px Westwood LED segment
                }
                const uint16_t* srow = ((dy >= lit_start_dy) ? lit->pixels16.data() : unlit->pixels16.data()) + sy * 10;
                uint16_t* drow = dst + y * hud.screen_w + hud.power_x0;
                for (int dx = 0; dx < 10; ++dx) {
                    if (hud.power_x0 + dx >= 0 && hud.power_x0 + dx < hud.screen_w) {
                        drow[dx] = srow[dx];
                    }
                }
            }
        }
        if (in.mouse_still_ticks > 17 &&
            in.mouse_x >= hud.power_x0 && in.mouse_x <= hud.power_x1 &&
            in.mouse_y >= hud.power_y0 && in.mouse_y <= hud.power_y1) {
            std::string plbl = gd.get_text("POWER");
            if (plbl.empty()) plbl = "Power";
            hover_line1 = plbl + " " + std::to_string(pwr_pct) + "%";
        }
    }

    // 14. Authentic UI_ENG.R16 Sidebar Buttons & 3 Modes (Main=0 [0x426e80], Starport=2 [0x427690], Upgrade=3 [0x4278a0])
    {
        const auto& ec = world.player_eco();
        const auto& bq = ec.bldg_queue;
        const std::string txt_ready = gd.get_text("Ready").empty() ? "Ready" : gd.get_text("Ready");
        const std::string txt_hold = gd.get_text("ONHOLD").empty() ? "On Hold" : gd.get_text("ONHOLD");
        std::string cost_fmt = gd.get_text("Cost");
        auto format_cost_line = [&](int price) -> std::string {
            if (!cost_fmt.empty() && cost_fmt.find("%d") != std::string::npos) {
                char cbuf[64];
                std::snprintf(cbuf, sizeof(cbuf), cost_fmt.c_str(), price);
                return cbuf;
            }
            return "Cost: " + std::to_string(price);
        };

        // Pulsing "Ready" / "On Hold" palette & border color (0x426e80:85-109 + FUN_008d77c0 handle 2 Yellow + Gruntmods ~60 FPS render blit)
        uint16_t ready_border_col = kColWhite;
        const uint64_t ready_step = (in.render_ms > 0) ? (in.render_ms / 17ULL) : (static_cast<uint64_t>(world.tick) * 3ULL);
        const auto ready_pal = DuneFont::make_pulsing_ready_palette(static_cast<int>(ready_step % 41ULL), &ready_border_col);
        const auto hold_pal = DuneFont::make_solid_palette(rgb555(31, 31, 0), 0x0000);

        auto blit_sb_btn = [&](size_t idx, int bx, int by, int mode) {
            // mode: 0 = bg (disabled/hidden wood cover), 1 = up, 2 = down
            if (idx >= gd.ui_r16.buttons.size()) return;
            const auto& b = gd.ui_r16.buttons[idx];
            if (mode == 0) {
                if (b.bg) fb.blit_sprite(bx, by, b.bg.get(), full_clip, false, false, nullptr);
            } else {
                if (b.bg) fb.blit_sprite(bx, by, b.bg.get(), full_clip, false, false, nullptr);
                const SpriteR16* fg = (mode == 2) ? b.down.get() : b.up.get();
                if (fg) fb.blit_sprite(bx, by, fg, full_clip, true, false, nullptr);
            }
        };

        // 14a. 5 Action Buttons below radar (UI_ENG.R16 [4..8])
        // 0x448550.c:398-402 & 0x8dc980.c:717: button [6] is ALWAYS visible (never wood-covered 0) and toggles Score/Stats
        const bool in_btn_row = (in.mouse_y >= hud.btn_y0 && in.mouse_y <= hud.btn_y1);
        const bool over_rep = in_btn_row && in.mouse_x >= hud.repair_x0 && in.mouse_x <= hud.repair_x1;
        const bool over_sel = in_btn_row && in.mouse_x >= hud.sell_x0 && in.mouse_x <= hud.sell_x1;
        const bool over_map = (in.mouse_y >= hud.map_toggle_y0 && in.mouse_y <= hud.map_toggle_y1 &&
                               in.mouse_x >= hud.map_toggle_x0 && in.mouse_x <= hud.map_toggle_x1);
        const bool over_grd = in_btn_row && in.mouse_x >= hud.guard_x0 && in.mouse_x <= hud.guard_x1;
        const bool over_ret = in_btn_row && in.mouse_x >= hud.retreat_x0 && in.mouse_x <= hud.retreat_x1;

        blit_sb_btn(4, hud.sidebar_x + 13, 138, (world.repair_mode || (in.mouse_left_down && over_rep)) ? 2 : 1);
        blit_sb_btn(5, hud.sidebar_x + 38, 138, (world.sell_mode || (in.mouse_left_down && over_sel)) ? 2 : 1);
        blit_sb_btn(6, hud.sidebar_x + 69, 141, (world.radar_view_mode != 0 || (in.mouse_left_down && over_map)) ? 2 : 1);
        blit_sb_btn(7, hud.sidebar_x + 93, 138, (in.mouse_left_down && over_grd) ? 2 : 1);
        blit_sb_btn(8, hud.sidebar_x + 119, 138, (in.mouse_left_down && over_ret) ? 2 : 1);

        if (in.mouse_still_ticks > 17) {
            if (over_rep) hover_line1 = gd.get_text("REPAIR").empty() ? "Repair" : gd.get_text("REPAIR");
            else if (over_sel) hover_line1 = gd.get_text("SELLBUILDING").empty() ? "Sell Building" : gd.get_text("SELLBUILDING");
            else if (over_map && (world.is_skirmish || in.show_debug_info)) {
                // 0x8dac70:212: Stats toggle tooltip suppressed in SP Campaign
                hover_line1 = gd.get_text("MapToggle").empty() ? "Toggle Map / Stats" : gd.get_text("MapToggle");
            }
            else if (over_grd) hover_line1 = gd.get_text("GUARD").empty() ? "Guard" : gd.get_text("GUARD");
            else if (over_ret) hover_line1 = gd.get_text("RETREAT").empty() ? "Retreat" : gd.get_text("RETREAT");
        }

        // 14b. UPGRADE/MAIN [9 / 12] & STARPORT/MAIN [10 / 13] silver buttons (y = 167, exact 0x8d7720:1072-1078 — NO flashing!)
        const bool has_any_upg = !world.upgradeable_buildings.empty() || (ec.upgrading_group >= 0) || (ec.upgrade_bldg_id != 0);
        const bool has_sp = world.has_starport(ps, gd);
        const bool over_upg = (in.mouse_y >= hud.tab_y0 && in.mouse_y <= hud.tab_y1 &&
                               in.mouse_x >= hud.upgrade_x0 && in.mouse_x <= hud.upgrade_x1);
        const bool over_sp = (in.mouse_y >= hud.tab_y0 && in.mouse_y <= hud.tab_y1 &&
                              in.mouse_x >= hud.starport_x0 && in.mouse_x <= hud.starport_x1);

        if (world.sidebar_mode == SidebarMode::Upgrade) {
            blit_sb_btn(12, hud.sidebar_x + 19, 167, (in.mouse_left_down && over_upg) ? 2 : 1);
        } else if (has_any_upg) {
            blit_sb_btn(9, hud.sidebar_x + 19, 167, (in.mouse_left_down && over_upg) ? 2 : 1);
        } else {
            blit_sb_btn(9, hud.sidebar_x + 19, 167, 0);
        }

        if (world.sidebar_mode == SidebarMode::Starport) {
            blit_sb_btn(13, hud.sidebar_x + 83, 167, (in.mouse_left_down && over_sp) ? 2 : 1);
        } else if (has_sp) {
            blit_sb_btn(10, hud.sidebar_x + 83, 167, (in.mouse_left_down && over_sp) ? 2 : 1);
        } else {
            blit_sb_btn(10, hud.sidebar_x + 83, 167, 0);
        }

        // [modern] B / U menu open: the icon's letter in its top-right corner, as a 5x7 pixel letter in a 9x11 box that
        // mirrors the cost-pip box the icon art has top-left (black fill, #525252 inner edge, #313131 bottom edge,
        // pip colour #d69c73). Every letter uses the same box.
        auto draw_hotkey_letter = [&](int ix, int iy, int btype) {
            static constexpr struct { char c; uint8_t rows[7]; } kGlyphs[] = {
                {'A', {0x0e, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x11}}, {'C', {0x0e, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0e}},
                {'E', {0x1f, 0x10, 0x10, 0x1e, 0x10, 0x10, 0x1f}}, {'F', {0x1f, 0x10, 0x10, 0x1e, 0x10, 0x10, 0x10}},
                {'G', {0x0e, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0f}}, {'H', {0x11, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x11}},
                {'I', {0x0e, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0e}}, {'L', {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1f}},
                {'M', {0x11, 0x1b, 0x15, 0x15, 0x11, 0x11, 0x11}}, {'O', {0x0e, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e}},
                {'P', {0x1e, 0x11, 0x11, 0x1e, 0x10, 0x10, 0x10}}, {'R', {0x1e, 0x11, 0x11, 0x1e, 0x14, 0x12, 0x11}},
                {'S', {0x0f, 0x10, 0x10, 0x0e, 0x01, 0x01, 0x1e}}, {'T', {0x1f, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}},
                {'V', {0x11, 0x11, 0x11, 0x11, 0x11, 0x0a, 0x04}}, {'W', {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0a}},
                {'Y', {0x11, 0x11, 0x0a, 0x04, 0x04, 0x04, 0x04}}, {'Z', {0x1f, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1f}},
            };
            const char c = modern::bldg_letter(gd, btype);
            const uint8_t* rows = nullptr;
            for (const auto& g : kGlyphs) if (g.c == c) rows = g.rows;
            if (!rows) return;
            constexpr int kBoxW = 9, kBoxH = 11;
            const int bx1 = ix + hud.icon_w, bx0 = bx1 - kBoxW;   // inner box [bx0, bx1) x [iy, iy + kBoxH)
            fb.fill_rect(bx0, iy, bx1, iy + kBoxH, rgb555(0, 0, 0), full_clip);
            fb.fill_rect(bx0 - 1, iy, bx0, iy + kBoxH + 1, rgb555(10, 10, 10), full_clip);   // #525252
            fb.fill_rect(bx0, iy + kBoxH, bx1, iy + kBoxH + 1, rgb555(6, 6, 6), full_clip);    // #313131
            for (int r = 0; r < 7; ++r)
                for (int col = 0; col < 5; ++col)
                    if ((rows[r] >> (4 - col)) & 1u)
                        fb.fill_rect(bx0 + 2 + col, iy + 2 + r, bx0 + 3 + col, iy + 3 + r, rgb555(26, 19, 14), full_clip);
        };
        // 14c. Icon Grid & Bottom Buttons by SidebarMode
        if (world.sidebar_mode == SidebarMode::Upgrade) {
            // 2-column Upgrade Sub-Panel (0x4278a0.c: per-building_group active upgrade!)
            const BuildingEntity* active_ub = (ec.upgrade_bldg_id != 0) ? world.find_building(ec.upgrade_bldg_id) : nullptr;
            const int active_grp = (ec.upgrading_group >= 0)
                                       ? ec.upgrading_group
                                       : ((active_ub && active_ub->type < gd.buildings.size())
                                              ? static_cast<int>(gd.buildings[active_ub->type].building_group)
                                              : -1);

            for (int row = 0; row < hud.icon_rows; ++row) {
                const int iy = hud.icon_y0 + row * hud.row_step;
                for (int col_i = 0; col_i < 2; ++col_i) {
                    const int ix = (col_i == 0) ? hud.bldg_col_x : hud.unit_col_x;
                    const int slot = row * 2 + col_i;
                    if (slot < static_cast<int>(world.upgradeable_buildings.size())) {
                        const int btype = world.upgradeable_buildings[slot];
                        const int bgrp = (btype >= 0 && btype < static_cast<int>(gd.buildings.size()))
                                             ? static_cast<int>(gd.buildings[btype].building_group)
                                             : -2;
                        const bool is_cur_upg = (active_grp >= 0 && bgrp == active_grp);
                        const SpriteR16* icon = (btype >= 0 && btype < static_cast<int>(gd.building_icons.size()))
                                                    ? gd.building_icons[btype]
                                                    : nullptr;
                        if (icon) {
                            if (active_grp >= 0 && !is_cur_upg) {
                                fb.blit_sprite_grey(ix, iy, icon, full_clip, false, nullptr);
                            } else {
                                fb.blit_sprite(ix, iy, icon, full_clip, false, false, nullptr);
                            }
                        }
                        if (is_cur_upg) {
                            const float frac = static_cast<float>(ec.upgrade_progress) / static_cast<float>(GameWorld::kBuildMaxProgress);
                            darken_clock_sweep(fb, ix, iy, hud.icon_w, hud.icon_h, frac, full_clip);
                            if (ec.upgrade_paused || (!world.is_multiplayer && world.upgrade_paused)) {
                                font_large.draw_text_centered_palette(fb, ix + hud.icon_w / 2, iy + 16, txt_hold, hold_pal, full_clip);
                            }
                        }
                        if (in.hotkey_menu == 'U' && slot < 8) draw_hotkey_letter(ix, iy, btype);
                        if (in.mouse_x >= ix && in.mouse_x < ix + hud.icon_w &&
                            in.mouse_y >= iy && in.mouse_y < iy + hud.icon_h) {
                            hover_line1 = gd.building_display_name(btype);
                            hover_line2 = format_cost_line(world.upgrade_cost_for_side(btype, ps, gd));
                        }
                    } else if (gd.empty_icon_sprite) {
                        fb.blit_sprite(ix, iy, gd.empty_icon_sprite, full_clip, false, false, nullptr);
                    }
                }
            }
            blit_sb_btn(0, hud.sidebar_x + 22, hud.screen_h - 26, 0);
            blit_sb_btn(1, hud.sidebar_x + 51, hud.screen_h - 27, 0);
            blit_sb_btn(2, hud.sidebar_x + 86, hud.screen_h - 26, 0);
            blit_sb_btn(3, hud.sidebar_x + 115, hud.screen_h - 27, 0);
        } else if (world.sidebar_mode == SidebarMode::Starport) {
            // 2-column Starport CHOAM Basket Sub-Panel + PURCHASE Button (Port of 0x427690.c & 0x8dc980.c!)
            const int basket_tot = world.starport_basket_total(ps);
            const bool frig_busy = world.has_frigate_inbound(ps) || world.starport_purchase_queued;

            for (int row = 0; row < hud.icon_rows; ++row) {
                const int iy = hud.icon_y0 + row * hud.row_step;
                for (int col_i = 0; col_i < 2; ++col_i) {
                    const int ix = (col_i == 0) ? hud.bldg_col_x : hud.unit_col_x;
                    const int slot = row * 2 + col_i;
                    if (slot < static_cast<int>(world.starport_units.size())) {
                        const int utype = world.starport_units[slot];
                        const int32_t stock = (utype >= 0 && utype < static_cast<int>(ec.starport_stock.size()))
                                                  ? ec.starport_stock[utype]
                                                  : 0;
                        const SpriteR16* icon = (utype >= 0 && utype < static_cast<int>(gd.unit_icons.size()))
                                                    ? gd.unit_icons[utype]
                                                    : nullptr;
                        if (icon) {
                            // 0x427690.c:50, 63: grey out ALL Starport unit icons while Frigate is inbound (+0x262a5 != 0)
                            if (basket_tot > 5 || stock == 0 || frig_busy) {
                                fb.blit_sprite_grey(ix, iy, icon, full_clip, false, nullptr);
                            } else {
                                fb.blit_sprite(ix, iy, icon, full_clip, false, false, nullptr);
                            }
                        }
                        // 0x427690.c:58,75: ordered count badge from group_digits[0..6] at (ix + 4, iy + 4)
                        const uint8_t cnt = (utype >= 0 && utype < static_cast<int>(ec.starport_basket.size()))
                                                ? ec.starport_basket[utype]
                                                : 0;
                        if (cnt < 10 && gd.group_digits[cnt]) {
                            fb.blit_sprite(ix + 4, iy + 4, gd.group_digits[cnt], full_clip, true, true, nullptr);
                        }
                        const int price = (utype >= 0 && utype < static_cast<int>(ec.starport_prices.size()) && ec.starport_prices[utype] > 0)
                                              ? ec.starport_prices[utype]
                                              : world.unit_cost_for_side(utype, ps, gd);
                        if (in.mouse_x >= ix && in.mouse_x < ix + hud.icon_w &&
                            in.mouse_y >= iy && in.mouse_y < iy + hud.icon_h) {
                            hover_line1 = gd.unit_display_name(utype);
                            hover_line2 = format_cost_line(price);
                        }
                    } else if (gd.empty_icon_sprite) {
                        fb.blit_sprite(ix, iy, gd.empty_icon_sprite, full_clip, false, false, nullptr);
                    }
                }
            }
            blit_sb_btn(0, hud.sidebar_x + 22, hud.screen_h - 26, 0);
            blit_sb_btn(1, hud.sidebar_x + 51, hud.screen_h - 27, 0);
            blit_sb_btn(2, hud.sidebar_x + 86, hud.screen_h - 26, 0);
            blit_sb_btn(3, hud.sidebar_x + 115, hud.screen_h - 27, 0);
            const bool over_pur = (in.mouse_x >= hud.purchase_x0 && in.mouse_x <= hud.purchase_x1 &&
                                   in.mouse_y >= hud.purchase_y0);
            // 0x8dc980.c:818 (DAT_0051642c = 1): PURCHASE button [14] is visible whenever in Starport mode
            blit_sb_btn(14, hud.purchase_x0, hud.purchase_y0, (in.mouse_left_down && over_pur) ? 2 : 1);
        } else {
            // Main Mode (0): Left col = Buildings, Right col = Units + Special Weapons (Port of 0x426e80.c!)
            for (int row = 0; row < hud.icon_rows; ++row) {
                const int iy = hud.icon_y0 + row * hud.row_step;

                // Left column: Buildings
                const int bi = world.bldg_scroll + row;
                if (bi >= 0 && bi < static_cast<int>(world.buildable_buildings.size())) {
                    const int btype = world.buildable_buildings[bi];
                    const SpriteR16* bicon = (btype >= 0 && btype < static_cast<int>(gd.building_icons.size()))
                                                 ? gd.building_icons[btype]
                                                 : nullptr;
                    if (bicon) {
                        if (bq.building_type != -1 && bq.building_type != btype) {
                            fb.blit_sprite_grey(hud.bldg_col_x, iy, bicon, full_clip, false, nullptr);
                        } else {
                            fb.blit_sprite(hud.bldg_col_x, iy, bicon, full_clip, false, false, nullptr);
                        }
                    }
                    if (bq.building_type == btype) {
                        if (bq.done()) {
                            font_large.draw_text_centered_palette(fb, hud.bldg_col_x + hud.icon_w / 2, iy + 16,
                                                                  txt_ready, ready_pal, full_clip);
                            fb.draw_rect_outline(hud.bldg_col_x, iy, hud.bldg_col_x + hud.icon_w - 1,
                                                 iy + hud.icon_h - 1, ready_border_col, full_clip);
                        } else {
                            const float frac = static_cast<float>(bq.progress) / static_cast<float>(GameWorld::kBuildMaxProgress);
                            darken_clock_sweep(fb, hud.bldg_col_x, iy, hud.icon_w, hud.icon_h, frac, full_clip);
                            if (bq.paused) {
                                font_large.draw_text_centered_palette(fb, hud.bldg_col_x + hud.icon_w / 2, iy + 16,
                                                                      txt_hold, hold_pal, full_clip);
                            }
                        }
                    }
                    if (in.hotkey_menu == 'B') draw_hotkey_letter(hud.bldg_col_x, iy, btype);
                    const int cost = world.building_cost_for_side(btype, ps, gd);
                    if (in.mouse_x >= hud.bldg_col_x && in.mouse_x < hud.bldg_col_x + hud.icon_w &&
                        in.mouse_y >= iy && in.mouse_y < iy + hud.icon_h) {
                        hover_line1 = gd.building_display_name(btype);
                        hover_line2 = format_cost_line(cost);
                    }
                } else if (gd.empty_icon_sprite) {
                    fb.blit_sprite(hud.bldg_col_x, iy, gd.empty_icon_sprite, full_clip, false, false, nullptr);
                }

                // Right column: Units & Special Weapons (U20 Ornithopter, U21 Fremen, U23 Saboteur, U24 Death Hand)
                const int ui = world.unit_scroll + row;
                if (ui >= 0 && ui < static_cast<int>(world.buildable_units.size())) {
                    const int utype = world.buildable_units[ui];
                    const SpriteR16* uicon = (utype >= 0 && utype < static_cast<int>(gd.unit_icons.size()))
                                                 ? gd.unit_icons[utype]
                                                 : nullptr;
                    if (utype == 20 || utype == 21 || utype == 23 || utype == 24) {
                        if (uicon) fb.blit_sprite(hud.unit_col_x, iy, uicon, full_clip, false, false, nullptr);
                        const float frac = static_cast<float>(world.special_unit_charge(ps, utype)) /
                                           static_cast<float>(GameWorld::kSuperweaponMax);
                        if (frac >= 1.0f) {
                            font_large.draw_text_centered_palette(fb, hud.unit_col_x + hud.icon_w / 2, iy + 16,
                                                                  txt_ready, ready_pal, full_clip);
                            fb.draw_rect_outline(hud.unit_col_x, iy, hud.unit_col_x + hud.icon_w - 1,
                                                 iy + hud.icon_h - 1, ready_border_col, full_clip);
                        } else {
                            darken_clock_sweep(fb, hud.unit_col_x, iy, hud.icon_w, hud.icon_h, frac, full_clip);
                        }
                        if (in.mouse_x >= hud.unit_col_x && in.mouse_x < hud.unit_col_x + hud.icon_w &&
                            in.mouse_y >= iy && in.mouse_y < iy + hud.icon_h) {
                            hover_line1 = gd.unit_display_name(utype);
                            hover_line2.clear();
                        }
                    } else {
                        const auto& uq = world.active_unit_queue(utype, gd);
                        // 0x426e80.c:235-259: the factory is busy when any slot holds a non-special unit of the same
                        // producer group (template +0x28); an icon of that factory that is not itself queued is drawn
                        // with 0x4326b0 (grey), like the pick refusal in 0x4430d0
                        bool factory_busy = false;
                        if (utype >= 0 && static_cast<size_t>(utype) < gd.units.size()) {
                            const int32_t grp = gd.units[static_cast<size_t>(utype)].prereq1_bldg_grp;
                            for (const auto& q : world.economy[ps].unit_queues) {
                                const int t = q.building_type;
                                if (t < 0 || static_cast<size_t>(t) >= gd.units.size()) continue;
                                const uint8_t b = gd.units[static_cast<size_t>(t)].behavior;
                                if (gd.units[static_cast<size_t>(t)].prereq1_bldg_grp == grp && b != 9 && b != 10 && b != 4 && b != 12) {
                                    factory_busy = true;
                                }
                            }
                        }
                        if (uicon) {
                            if (factory_busy && uq.building_type != utype) {
                                fb.blit_sprite_grey(hud.unit_col_x, iy, uicon, full_clip, false, nullptr);
                            } else {
                                fb.blit_sprite(hud.unit_col_x, iy, uicon, full_clip, false, false, nullptr);
                            }
                        }
                        if (uq.building_type == utype) {
                            const float frac = static_cast<float>(uq.progress) / static_cast<float>(GameWorld::kBuildMaxProgress);
                            darken_clock_sweep(fb, hud.unit_col_x, iy, hud.icon_w, hud.icon_h, frac, full_clip);
                            if (uq.paused) {
                                font_large.draw_text_centered_palette(fb, hud.unit_col_x + hud.icon_w / 2, iy + 16,
                                                                      txt_hold, hold_pal, full_clip);
                            }
                        }
                        const int cost = world.unit_cost_for_side(utype, ps, gd);
                        if (in.mouse_x >= hud.unit_col_x && in.mouse_x < hud.unit_col_x + hud.icon_w &&
                            in.mouse_y >= iy && in.mouse_y < iy + hud.icon_h) {
                            hover_line1 = gd.unit_display_name(utype);
                            hover_line2 = format_cost_line(cost);
                        }
                    }
                } else if (gd.empty_icon_sprite) {
                    fb.blit_sprite(hud.unit_col_x, iy, gd.empty_icon_sprite, full_clip, false, false, nullptr);
                }
            }

            // Bottom 4 UI_ENG.R16 Scroll Arrows [0..3]
            const bool in_scr = (in.mouse_y >= hud.scroll_y0);
            blit_sb_btn(0, hud.sidebar_x + 22, hud.screen_h - 26,
                        (in.mouse_left_down && in_scr && in.mouse_x >= hud.sidebar_x + 22 && in.mouse_x < hud.sidebar_x + 50) ? 2 : 1);
            blit_sb_btn(1, hud.sidebar_x + 51, hud.screen_h - 27,
                        (in.mouse_left_down && in_scr && in.mouse_x >= hud.sidebar_x + 51 && in.mouse_x < hud.sidebar_x + 79) ? 2 : 1);
            blit_sb_btn(2, hud.sidebar_x + 86, hud.screen_h - 26,
                        (in.mouse_left_down && in_scr && in.mouse_x >= hud.sidebar_x + 86 && in.mouse_x < hud.sidebar_x + 114) ? 2 : 1);
            blit_sb_btn(3, hud.sidebar_x + 115, hud.screen_h - 27,
                        (in.mouse_left_down && in_scr && in.mouse_x >= hud.sidebar_x + 115 && in.mouse_x < hud.sidebar_x + 143) ? 2 : 1);
        }
    }

    // 14.4 Top-Left OPTIONS Tooltip & Viewport Entity / Terrain / Shroud Tooltip (>17 stationary frames, 0x8dac70:302-478)
    if (hover_line1.empty() && in.mouse_in_window && in.mouse_still_ticks > 17 &&
        in.mouse_x >= 0 && in.mouse_x < 62 && in.mouse_y >= 0 && in.mouse_y < 20) {
        hover_line1 = gd.get_text("Options").empty() ? "Options" : gd.get_text("Options");
    } else if (hover_line1.empty() && in.mouse_in_window && in.mouse_still_ticks > 17 &&
               in.mouse_x >= 1 && in.mouse_x < hud.view_w && in.mouse_y > hud.view_y0 && in.mouse_y < hud.screen_h) {
        const int wx = in.mouse_x + in.cam_x;
        const int wy = (in.mouse_y - hud.view_y0) + in.cam_y;
        const int tx = wx / 32;
        const int ty = wy / 32;
        if (mission.in_bounds(tx, ty)) {
            if (world.is_tile_shrouded(tx, ty)) {
                hover_line1 = gd.get_text("SHROUD").empty() ? "Shroud" : gd.get_text("SHROUD");
            } else {
                const int uid = world.find_unit_at(wx, wy, &gd);
                const int bid = (uid == 0) ? world.find_building_at(wx, wy, gd) : 0;
                if (const auto* u = (uid != 0) ? world.find_unit(uid) : nullptr) {
                    if (world.is_allied(ps, u->side)) {
                        hover_line1 = gd.unit_display_name(u->type);
                    } else if (!world.is_unit_stealthed_from(*u, ps, gd)) {
                        if (u->type < gd.units.size() && gd.units[u->type].behavior == 5) {
                            hover_line1 = gd.unit_display_name(u->type);
                        } else if (mission.diplomacy[ps][u->side & 7u] == 2) {
                            hover_line1 = gd.get_text("NEUTRALUNIT").empty() ? "Neutral Unit" : gd.get_text("NEUTRALUNIT");
                        } else {
                            hover_line1 = gd.get_text("ENEMYUNIT").empty() ? "Enemy Unit" : gd.get_text("ENEMYUNIT");
                        }
                    }
                } else if (const auto* b = (bid != 0) ? world.find_building(bid) : nullptr) {
                    if (world.is_allied(ps, b->side)) {
                        hover_line1 = gd.building_display_name(b->type);
                    } else if (mission.diplomacy[ps][b->side & 7u] == 2) {
                        hover_line1 = gd.get_text("NEUTRALSTRUCTURE").empty() ? "Neutral Structure" : gd.get_text("NEUTRALSTRUCTURE");
                    } else {
                        hover_line1 = gd.get_text("ENEMYSTRUCTURE").empty() ? "Enemy Structure" : gd.get_text("ENEMYSTRUCTURE");
                    }
                } else {
                    const auto& cell = mission.at(tx, ty);
                    if (cell.spice_level > 0) {
                        hover_line1 = gd.get_text("SPICE").empty() ? "Spice" : gd.get_text("SPICE");
                    } else if (cell.tile_index < mission.tile_tooltip_ids.size() &&
                               mission.tile_tooltip_ids[cell.tile_index] > 0) {
                        hover_line1 = gd.get_text_by_id(mission.tile_tooltip_ids[cell.tile_index]);
                    }
                }
            }
        }
    }

    // 14.5 Authentic Westwood Stepped 1- or 2-line Hover Tooltip Box (0x8dac70 + 0x8dbf60:35-56)
    if (!hover_line1.empty()) {
        const int w1 = font_small.measure_text(hover_line1) + 6;
        const int w2 = hover_line2.empty() ? 0 : (font_small.measure_text(hover_line2) + 6);
        const int max_w = std::max(w1, w2);
        const int th = hover_line2.empty() ? 15 : 28;
        int tx = 0;
        int ty = 0;
        if (in.mouse_x < 62 && in.mouse_y < 20) {
            tx = std::clamp(in.mouse_x, 2, hud.screen_w - max_w - 2);
            ty = 16;
        } else if (in.mouse_x >= hud.sidebar_x) {
            const int rclamp = (in.mouse_x >= hud.unit_col_x && in.mouse_y >= hud.icon_y0) ? hud.unit_col_x
                             : (in.mouse_x >= hud.bldg_col_x && in.mouse_y >= hud.icon_y0) ? hud.bldg_col_x
                                                                                           : hud.power_x0;
            tx = std::max(4, std::min(in.mouse_x, rclamp) - max_w);
            ty = (in.mouse_y >= hud.btn_y0 && in.mouse_y <= hud.btn_y1)
                     ? 160
                     : std::clamp(in.mouse_y + 12, hud.view_y0 + 2, hud.screen_h - th - 2);
        } else {
            tx = std::clamp(in.mouse_x, 4, std::max(4, hud.sidebar_x - max_w - 4));
            ty = std::clamp(in.mouse_y + 14, hud.view_y0 + 4, hud.screen_h - th - 4);
        }
        constexpr uint16_t kTipBorder = rgb555(15, 9, 5);
        constexpr uint16_t kTipText   = rgb555(26, 21, 14);
        if (hover_line2.empty()) {
            fb.fill_rect(tx, ty, tx + w1, ty + 15, 0, full_clip);
            fb.draw_rect_outline(tx, ty, tx + w1, ty + 15, kTipBorder, full_clip);
            font_small.draw_text(fb, tx + 3, ty + 2, hover_line1, kTipText, full_clip, false);
        } else {
            fb.fill_rect(tx, ty, tx + w1, ty + 14, 0, full_clip);
            fb.fill_rect(tx, ty + 14, tx + w2, ty + 28, 0, full_clip);
            fb.draw_rect_outline(tx, ty, tx + w1, ty + 14, kTipBorder, full_clip);
            fb.draw_rect_outline(tx, ty + 14, tx + w2, ty + 28, kTipBorder, full_clip);
            const int shared_r = tx + std::min(w1, w2) - 1;
            if (shared_r > tx + 1) {
                fb.draw_hline(tx + 1, shared_r, ty + 14, 0, full_clip);  // 0x8dbf60:52: erase shared inner seam
            }
            font_small.draw_text(fb, tx + 3, ty + 2,  hover_line1, kTipText, full_clip, false);
            font_small.draw_text(fb, tx + 3, ty + 15, hover_line2, kTipText, full_clip, false);
        }
    }

    // 15. Authentic UI_ENG.R16 MISSION ACCOMPLISHED / MISSION FAILED Banner (Port of 0x428ca0.c:55-61!)
    if (world.outcome != MissionOutcome::Playing) {
        const SpriteR16* banner = (world.outcome == MissionOutcome::Victory)
                                      ? gd.ui_r16.mission_accomplished.get()
                                      : gd.ui_r16.mission_failed.get();
        if (banner) {
            const int bx = (hud.view_w - banner->width) / 2;
            const int by = hud.view_y0 + (hud.view_h - banner->height) / 2;
            fb.blit_sprite(bx, by, banner, view_clip, true, false, nullptr);
        }
    }

    // 0x448490 + 0x42f813: full-backbuffer vertical scanline shift during screen shake
    if (world.screen_shake_y != 0) {
        const int dy = std::clamp(world.screen_shake_y, -8, 8);
        const int w = fb.width();
        const int h = fb.height();
        uint16_t* px = fb.pixels16();
        if (dy > 0 && dy < h) {
            std::memmove(px + static_cast<size_t>(dy) * w, px, static_cast<size_t>(h - dy) * w * sizeof(uint16_t));
            std::memset(px, 0, static_cast<size_t>(dy) * w * sizeof(uint16_t));
        } else if (dy < 0 && -dy < h) {
            const int ady = -dy;
            std::memmove(px, px + static_cast<size_t>(ady) * w, static_cast<size_t>(h - ady) * w * sizeof(uint16_t));
            std::memset(px + static_cast<size_t>(h - ady) * w, 0, static_cast<size_t>(ady) * w * sizeof(uint16_t));
        }
    }

    if (in.draw_cursor) draw_world_cursor(fb, gd, world, in);
}

void draw_world_cursor(Framebuffer& fb, const GameData& gd, const GameWorld& world, const RenderInput& in) {
    // 16. Complete Context-Sensitive Animated Mouse Cursor from MOUSE.R16 (0x423a20:47-53 -> 3 render blits @ ~60 FPS = 50ms/frame!)
    const uint64_t cur_step = (in.render_ms > 0) ? (in.render_ms / 50ULL) : static_cast<uint64_t>(world.tick / 3u);
    const int cur_anim = static_cast<int>(cur_step & 7ULL);
    // The cursor id is chosen by the input layer (HandleGameLoopEvents 0x8dc980.c:91-463 -> 0x8dc0e0,
    // src/game/orig_input.cpp, roadmap step 10); the renderer only draws MOUSE.R16 group `cursor_id`.
    const int cursor_idx = std::max(0, in.cursor_id) * 8 + cur_anim;
    const ClipRect full_clip{0, 0, fb.width(), fb.height()};
    const auto* cursor = gd.mouse_r16.get(cursor_idx);
    if (!cursor) cursor = gd.mouse_r16.get(0);
    if (cursor) {
        fb.blit_sprite(in.mouse_x - (cursor->offset_x + 24), in.mouse_y - (cursor->offset_y + 24),
                       cursor, full_clip, true, false, nullptr);
    }
}

}  // namespace d2k
