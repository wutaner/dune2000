// Roadmap step 13: battlefield and radar drawing, ported function by function from DUNE2000.DAT.
// Presentation only (see orig_render.h). Evidence = re/decompiled/functions/<addr>.c line numbers
// or disassembly addresses; the audit table is re/map_v2/shards/s13_render.tsv.

#include "game/orig_render.h"

#include "game/orig_building.h"
#include "game/orig_combat.h"
#include "game/original_tables.h"

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <utility>
#include <vector>

namespace d2k::origrender {

namespace {

constexpr int kSides = 8;   // DAT_00798628 (the side loops run over all 8 CSide records)

constexpr uint16_t rgb555(int r, int g, int b) {
    return static_cast<uint16_t>(((r & 31) << 10) | ((g & 31) << 5) | (b & 31));
}
// 0x42f3d0 (555 path): r>>3, g>>3, b>>3 of a 0xRRGGBB literal (0x44acc0.c:17-29).
constexpr uint16_t from_rgb24(uint32_t c) {
    return rgb555(static_cast<int>((c >> 19) & 31), static_cast<int>((c >> 11) & 31), static_cast<int>((c >> 3) & 31));
}
constexpr uint16_t kBarGreen = from_rgb24(0x00c800);   // DAT_00516690
constexpr uint16_t kBarYellow = from_rgb24(0xdcdc00);  // DAT_00516538
constexpr uint16_t kBarRed = from_rgb24(0xc80000);     // DAT_0051653c
constexpr uint16_t kWorm = from_rgb24(0xc6b5a5);       // DAT_005162b8 (radar worm, drag box)
constexpr uint16_t kRadarSand = from_rgb24(0x1e1e1e);  // DAT_005173f0
constexpr uint16_t kRadarRock = from_rgb24(0x3c3232);  // DAT_005165c0
constexpr uint16_t kRadarCliff = from_rgb24(0x464646); // DAT_00516530

// The crater jitter tables 0x503f88 (x) / 0x502ed8 (y) are filled at asset init by 0x466140.c:122-129
// with sim_rand() % 12 - 12, i.e. from whatever state the game RNG has at that moment (it differs from
// run to run). The renderer must not touch the simulation RNG, so it keeps one fixed draw of the same
// distribution (-12..-1). [deviate-unavoidable]
constexpr int kCraterOffX[16] = {-6, -11, -3, -9, -2, -12, -7, -4, -10, -1, -8, -5, -11, -3, -7, -2};
constexpr int kCraterOffY[16] = {-8, -3, -11, -5, -9, -2, -12, -6, -4, -10, -1, -7, -3, -9, -5, -11};

// Local viewer shroud byte (tile +8): low nibble 0 clear, 1 black, else edge; high bits = variant.
uint8_t shroud_byte(const GameWorld& w, int tx, int ty) {
    if (!w.shroud_enabled) return 0;
    if (w.is_multiplayer && w.side_is_spectator[w.player_side() & 7]) return 0;
    if (!w.mission.in_bounds(tx, ty)) return 1;
    return w.mission.at(tx, ty).shroud;
}

const std::array<uint16_t, 16>& ramp_of(const View& v, uint8_t side) {
    return v.gd.house_colours[v.w.mission.side_color[side & 7] & 7];
}
uint16_t side_colour(const View& v, uint8_t side) {   // DAT_00795518[side]
    return v.gd.house_colours[v.w.mission.side_color[side & 7] & 7][8];
}

int sx_of(const View& v, int32_t x_fp) { return (x_fp >> 16) - v.cam_x; }
int sy_of(const View& v, int32_t y_fp) { return (y_fp >> 16) + v.hud.view_y0 - v.cam_y; }
// (int)(v + (v >> 31 & 0xffff)) >> 16: Q16 to int truncating toward zero
int q16_trunc(int32_t v) { return static_cast<int>((v + ((v >> 31) & 0xffff)) >> 16); }

bool is_aircraft(const UnitEntity& u) { return (u.uflags & 0x40u) != 0; }
bool is_carried(const UnitEntity& u) { return (u.uflags & 0x100u) != 0 || u.airlifted; }
bool in_list(const UnitEntity& u) { return u.alive || origcombat::is_dying(u); }

// +0x1d & 2 (unit) / +0x38 & 2 (building): the target / primary flash counters. Kept by our input
// layer as attack_flash_* / primary_flash_* (2-tick / 3-tick phase).
bool unit_flash(const GameWorld& w, int id) {
    return w.attack_flash_ticks > 0 && w.attack_flash_id == id && ((w.attack_flash_ticks / 2) & 1) != 0;
}
bool bldg_flash(const GameWorld& w, int id) {
    return (w.attack_flash_ticks > 0 && w.attack_flash_id == id && ((w.attack_flash_ticks / 2) & 1) != 0) ||
           (w.primary_flash_ticks > 0 && w.primary_flash_id == id && ((w.primary_flash_ticks / 3) & 1) != 0);
}

// 0x42af00.c:53 / 0x428e30.c:160: +0x08 & 0x1000000, set by UpdateUnit 0x497b90.c:72-79 for infantry whose
// blockFrom square carries a vehicle (bit 8); such infantry are drawn by 0x42af00 under everything else.
bool ground_pass(const View& v, const UnitEntity& u) {
    (void)v;
    return (u.uflags & 0x1000000u) != 0;
}

// Rotation frame: template +0x3c[facing] (0x77e28c), or +0x20 - 9 for infantry actions > 8
// (0x42af00.c:57-60, 0x428e30.c:177-180).
int rot_frame(const UnitTemplate& ut, const UnitEntity& u) {
    if (ut.is_infantry != 0 && u.inf_act20 > 8) return u.inf_act20 - 9;
    return ut.angle_lut[u.facing & 31];
}

// A dying infantryman (state 0x11) shows the death action frames. Our KillUnit keeps them on the
// presentation corpse (death_anim = action - 9, frame 22 + elapsed / 3, 0x494050 / 0x4940d0).
const SpriteR16* corpse_sprite(const View& v, const UnitEntity& u) {
    const auto& gd = v.gd;
    for (const auto& cp : v.w.corpses) {
        if (!cp.alive || cp.type != u.type || cp.side != u.side || cp.x_fp != u.x_fp || cp.y_fp != u.y_fp) continue;
        const auto& cut = gd.units[cp.type];
        if (cut.body_art < 0 || cut.body_art >= 90) return nullptr;
        const int max_v = gd.unit_art_variants[cut.body_art];
        const int max_d = gd.unit_art_directions[cut.body_art];
        const int dir = (max_d >= 5) ? std::clamp<int>(cp.death_anim, 0, 4) : 0;
        const int last = (dir == 0) ? 33 : 29;   // table 0x4e9530: action 9 {22,33}, 10..13 {22,29}
        const int elapsed = std::max(0, 50 - cp.ticks_left);
        const int f = std::min({max_v - 1, last, 22 + elapsed / 3});
        if (f < 0) return nullptr;
        const SpriteR16* s = gd.get_unit_sprite(cut.body_art, f, dir);
        return s ? s : gd.get_unit_sprite(cut.body_art, f, 0);
    }
    return nullptr;
}

const SpriteR16* unit_body(const View& v, const UnitEntity& u) {
    const auto& gd = v.gd;
    const auto& ut = gd.units[u.type];
    if (!u.alive && ut.is_infantry != 0) return corpse_sprite(v, u);
    // 0x428e30.c:188-198: a harvester with +0x1e != 0 shows EX_HARV frame +0x1e
    if (ut.behavior == 1 && u.f1e != 0 && gd.special_indices.exp_harv < gd.explosions.size()) {
        const uint8_t art = gd.explosions[gd.special_indices.exp_harv].art_group;
        if (art < 64 && u.f1e < 40) return gd.explosion_sprites[art][u.f1e];
        return nullptr;
    }
    // 0x71aca0[(base * 0x23 + +0x1e) * 0x20 + rotation]
    const SpriteR16* s = gd.get_unit_sprite(ut.body_art, u.f1e, rot_frame(ut, u));
    if (!s && u.f1e != 0) s = gd.get_unit_sprite(ut.body_art, 0, rot_frame(ut, u));   // [guard] missing art frame
    return s;
}

// Cloak drawing shared by 0x42af00.c:89-113 and the unit branch of 0x428e30.c:283-330.
// shimmer_enemy: 0x428e30 also runs 0x4353b0 on other sides' fading units, 0x42af00 does not.
void draw_cloaked(const View& v, const UnitEntity& u, int x, int y, const SpriteR16* img, bool shimmer_enemy) {
    const auto& gd = v.gd;
    const bool cloaked = (u.uflags & 4u) != 0;
    const uint8_t f31 = u.stealth_fade_step;
    const auto& ramp = ramp_of(v, u.side);
    const SpriteR16* sh = gd.stealth_shimmer[(static_cast<uint32_t>(u.obj_index) + v.w.tick) & 15u];
    // unstealt mask: uncloaked -> DAT_006dc044 - (f >> 1) * 4 = masks[11 - f/2], cloaked -> masks[f/2]
    const SpriteR16* mask = nullptr;
    if (f31 != 0) {
        const int k = cloaked ? (f31 >> 1) : (11 - (f31 >> 1));
        if (k >= 0 && k < 12) mask = gd.unstealt_masks[k];
    }
    if ((u.side & 7) == v.ps) {
        v.fb.blit_sprite_stealth(x, y, img, sh, mask, v.clip, 0, &ramp);   // 0x432d80 then 0x434ea0
    } else if (f31 != 0) {
        const int sub = cloaked ? (11 - (f31 >> 1)) : (f31 >> 1);           // 0x4353b0 last argument
        v.fb.blit_sprite_stealth(x, y, img, shimmer_enemy ? sh : nullptr, mask, v.clip, sub, &ramp);
    }
}

// ---- the selection box / health bar block (0x428e30.c:520-690, 0x42af00.c:115-190) ----
struct HudObj {
    bool building = false;
    int x = 0, y = 0;            // box top-left
    uint8_t seltype = 0;         // template +0x36 / +0x5f
    int hp = 0, max_hp = 1;
    uint8_t side = 0;
    const BuildingEntity* b = nullptr;
    const UnitEntity* u = nullptr;
};

void draw_hud(const View& v, const HudObj& o) {
    const auto& gd = v.gd;
    if (o.seltype >= 6) return;
    const SpriteR16* box = gd.selection_brackets[o.seltype];
    if (!box) return;
    const int bh = kSelectionBoxHeight[o.seltype];   // DAT_004e3e48
    const int x = o.x, y = o.y;
    auto blit = [&](int bx, int by, const SpriteR16* s) { if (s) v.fb.blit_sprite(bx, by, s, v.clip, true, true, nullptr); };
    blit(x, y, box);
    blit(x, y + 4, gd.sel_corner_tl);                                       // DAT_007951c8
    const int cw = gd.sel_corner_tr ? gd.sel_corner_tr->width : 0;           // DAT_00795338
    const int chh = gd.sel_corner_tr ? gd.sel_corner_tr->height : 0;
    blit(x - cw + box->width, y + 4, gd.sel_corner_tr);
    blit(x, y - chh + 4 + bh, gd.sel_corner_bl);                             // DAT_0078fb28
    blit(x - cw + box->width, y - chh + 4 + bh, gd.sel_corner_br);           // DAT_0078fb2c

    if (o.building && o.b && (o.side & 7) == v.ps) {
        const auto& b = *o.b;
        const auto& bt = gd.buildings[b.type];
        if (b.is_primary) blit(x + 2, y - chh - 4 + bh, gd.group_digits[1]);   // +0x28 & 0x80 -> DAT_006e2df4
        int total = 0, full = 0;
        const int cap = v.w.get_storage_capacity(b.side, gd);                  // +0x24258
        const int spice = v.w.economy[b.side & 7].spice;                       // +0x24254
        if (bt.behavior == 4) {                                                // 0x428e30.c:556-563
            total = 16;
            full = cap > 0 ? static_cast<int>((static_cast<uint32_t>(spice) << 4) / static_cast<uint32_t>(cap)) : 0;
            if (full >= 16) full = 15;
        } else if (bt.behavior == 5) {
            total = 8;
            full = cap > 0 ? static_cast<int>((static_cast<uint32_t>(spice) << 3) / static_cast<uint32_t>(cap)) : 0;
            if (full >= 8) full = 7;
        }
        if (total != 0) {
            int px = x - 1;
            for (int i = 0; i < full; ++i) { px += 3; blit(px, y - 1 + bh, gd.spice_pip_full); }
            for (int i = full; i < total - 1; ++i) { px += 3; blit(px, y - 1 + bh, gd.spice_pip_empty); }
        }
        // +0x24544[template +0x88] != 0 -> DAT_00782058 (the group has an upgrade); ours keeps the
        // upgrade level on the building
        if (b.upgrade_level > 0) blit(x + 2, y + 6, gd.primary_star_green);
    }

    const int len = orig_hp_bar_len(box->width, o.hp, o.max_hp);
    const uint16_t col = orig_hp_bar_colour(o.hp, o.max_hp);
    v.fb.draw_hline(x + 1, x + 1 + len, y + 1, col, v.clip);                   // 0x4308f0 (inclusive)
    v.fb.draw_hline(x + 1, x + 1 + len, y + 2, col, v.clip);

    if (!o.building && o.u && (o.side & 7) == v.ps) {
        const auto& u = *o.u;
        const auto& ut = gd.units[u.type];
        int up = 6;
        if (ut.behavior == 1) {                                                // harvester: +0x29 loads
            int px = x - 1;
            const int loads = std::min<int>(u.f29, 7);
            for (int i = 0; i < loads; ++i) { px += 3; blit(px, y - 1 + bh, gd.spice_pip_full); }
            for (int i = loads; i < 7; ++i) { px += 3; blit(px, y - 1 + bh, gd.spice_pip_empty); }
            up = 10;
        } else if (ut.behavior == 4) {                                         // saboteur: +0x29 >> 5
            int py = y + 1 + bh;
            const int e = std::clamp<int>(u.cloak_energy, 0, 255) >> 5;
            for (int i = 0; i < e; ++i) { py -= 3; blit(x, py, gd.spice_pip_full); }
            for (int i = e; i < 5; ++i) { py -= 3; blit(x, py, gd.spice_pip_empty); }
            up = 10;
        }
        if (u.control_group >= 0 && u.control_group < 10) blit(x + 2, y - up + bh, gd.group_digits[u.control_group]);
        if (u.st == 0x12) blit(x + 2, y + 6, gd.guard_arrow_green);           // DAT_00782060
    }
}

// Box position of a unit (0x42af00.c:117-123, 0x428e30.c:532-537).
HudObj unit_hud(const View& v, const UnitEntity& u, int sx, int sy) {
    const auto& ut = v.gd.units[u.type];
    HudObj o;
    o.u = &u;
    o.side = u.side;
    o.seltype = ut.size_class;
    o.hp = u.hp;
    o.max_hp = std::max(1, ut.max_hp);                                         // template +0x04 (0x77e254)
    const int bw = (o.seltype < 6 && v.gd.selection_brackets[o.seltype]) ? v.gd.selection_brackets[o.seltype]->width : 0;
    const int bh = (o.seltype < 8) ? kSelectionBoxHeight[o.seltype] : 0;
    o.x = sx - bw / 2;
    o.y = sy - ((bh * 5) >> 3);
    if (ut.is_infantry != 0) o.y -= 8;
    return o;
}

// ---- 0x427d50 ----
void orig_427d50_foundations(const View& v) {
    const auto& gd = v.gd;
    for (int s = 0; s < kSides; ++s) {
        for (const auto& b : v.w.mission.buildings) {
            if ((b.side & 7) != s || !origbldg::on_map(b) || b.type >= gd.buildings.size()) continue;
            const uint32_t f = origbldg::flags28(b);
            if ((f & 0x100000u) != 0) continue;
            const auto& bt = gd.buildings[b.type];
            if (bt.art_group < 0 || bt.art_group >= 120) continue;
            const int art = bt.art_group;
            const bool damaged = b.hp < bt.max_hp / 2;                           // signed / 2 (0x427d50.c:39)
            const bool no_body = gd.building_body[art][0] == nullptr;
            const SpriteR16* img = (no_body && damaged && (f & 6u) == 0) ? gd.building_damaged[art][0]
                                                                         : gd.building_foundation[art];
            if (!img) continue;
            if ((f & 6u) != 0 && b.anim3e / 3 < bt.anim1_split) continue;       // .c:53
            const auto& ramp = ramp_of(v, b.side);
            const int x = sx_of(v, b.x_fp) - img->offset_x;
            const int y = sy_of(v, b.y_fp) - img->offset_y;
            if (bldg_flash(v.w, b.id)) v.fb.blit_sprite_grey(x, y, img, v.clip, true, &ramp);
            else v.fb.blit_sprite(x, y, img, v.clip, true, true, &ramp);
            // .c:64-76: a pad-only building shows its anim2 on the foundation (always 0x430770)
            if (no_body && (f & 0x30u) != 0 && (f & 0x40u) != 0 && !damaged && (f & 6u) == 0 && bt.anim2_group < 100) {
                const uint8_t d = (bt.anim2_group < gd.buildings.size()) ? gd.buildings[bt.anim2_group].anim2_frame_delay : 0;
                const int fr = d ? b.anim3f / d : 0;   // the delay of template[anim2 group] (disasm 0x42910b)
                if (fr < 42) {
                    if (const auto* a2 = gd.building_anim2[bt.anim2_group][fr]) {
                        v.fb.blit_sprite(sx_of(v, b.x_fp) - a2->offset_x, sy_of(v, b.y_fp) - a2->offset_y, a2, v.clip,
                                         true, true, &ramp);
                    }
                }
            }
        }
    }
}

// ---- 0x42af00 ----
void orig_42af00_ground_infantry(const View& v) {
    const auto& gd = v.gd;
    for (int s = 0; s < kSides; ++s) {
        for (const auto& u : v.w.mission.units) {
            if ((u.side & 7) != s || !in_list(u) || u.type >= gd.units.size()) continue;
            if (!ground_pass(v, u) || (u.uflags & 0x200000u) != 0) continue;
            const SpriteR16* img = unit_body(v, u);
            const int ux = sx_of(v, u.x_fp);
            const int uy = sy_of(v, u.y_fp) - q16_trunc(u.z_fp);
            if (img) {
                const int x = ux - img->offset_x, y = uy - img->offset_y;
                if (unit_flash(v.w, u.id)) {
                    v.fb.blit_sprite_grey(x, y, img, v.clip, true, &ramp_of(v, u.side));   // +0x1d & 2 -> 0x4326b0
                } else if ((u.uflags & 4u) == 0 && u.stealth_fade_step == 0) {
                    v.fb.blit_sprite(x, y, img, v.clip, true, true, &ramp_of(v, u.side));
                } else {
                    draw_cloaked(v, u, x, y, img, false);
                }
            }
            if (u.selected && u.alive) draw_hud(v, unit_hud(v, u, ux, uy));
        }
    }
}

// ---- 0x45d550 ----
void orig_45d550_particles(const View& v) {
    uint16_t* px = v.fb.pixels16();
    const int fbw = v.fb.width();
    const int vy0 = v.hud.view_y0;
    for (const auto& p : v.w.worm_particles) {
        if (p.ticks_left == 0) continue;
        const int wx = (p.x_fp + 32768) >> 16;   // ROUND(x)
        const int wy = (p.y_fp + 32768) >> 16;
        const int x = wx - v.cam_x;
        const int y = wy - (p.z_fp >> 16) + vy0 - v.cam_y;   // our particle keeps its height apart
        if (!(0 < x && x < v.hud.view_w && vy0 < y && y < vy0 + v.hud.view_h)) continue;   // strict (.c:30-31)
        if ((shroud_byte(v.w, wx >> 5, wy >> 5) & 0xf) == 1) continue;                      // DAT_004dfb04
        if (x >= v.clip.x0 && x < v.clip.x1 && y >= v.clip.y0 && y < v.clip.y1 && y < v.fb.height() && x < fbw) {
            px[static_cast<size_t>(y) * static_cast<size_t>(fbw) + static_cast<size_t>(x)] = p.color_555;
        }
    }
}

// ---- 0x4282f0 ----
void orig_4282f0_explosions(const View& v, bool high) {
    const auto& gd = v.gd;
    for (int s = 0; s < kSides; ++s) {
        for (const auto& e : v.w.explosions) {
            if (!e.alive || (e.side & 7) != s || e.type >= gd.explosions.size()) continue;
            const bool hi = e.z_px >= 20;                                     // +0x14 >= 0x140000
            if (hi != high) continue;
            const uint8_t art = gd.explosions[e.type].art_group;
            if (art >= 64 || e.frame < 0 || e.frame >= 40) continue;
            uint32_t fl = e.flags;
            if (fl == 0u) fl = (e.type < 64u) ? gd.explosion_default_flags[e.type] : 0u;
            // 0x49dd80.c:39-48: a 0x400 explosion is hidden (0x800) while its flicker bit is clear
            if ((fl & 0x400u) != 0) {
                const uint8_t bit = (e.age_ticks > 0u) ? static_cast<uint8_t>(e.age_ticks - 1u) : 0u;
                if (bit < 8u && (gd.explosions[e.type].flicker_bitmask & (1u << bit)) == 0) fl |= 0x800u;
            }
            if ((fl & 0x820u) != 0) continue;
            const SpriteR16* img = gd.explosion_sprites[art][e.frame];
            if (!img) continue;
            const int x = sx_of(v, e.x_fp) - img->offset_x;
            const int y = sy_of(v, e.y_fp) - e.z_px - img->offset_y;
            const auto* ramp = (fl & 8u) != 0 ? &ramp_of(v, e.side) : nullptr;
            if ((fl & 2u) != 0) v.fb.blit_sprite_shade(x, y, img, v.clip);              // 0x4310c0
            else if ((fl & 4u) != 0) v.fb.blit_sprite_white_add(x, y, img, v.clip);     // 0x433340
            else if ((fl & 0x10u) != 0) v.fb.blit_sprite_translucent50(x, y, img, v.clip, ramp);   // 0x4340e0
            else if ((fl & 0x40u) != 0) v.fb.blit_sprite_tint(x, y, img, v.clip, +1, -1, -1);      // 0x4337d0
            else if ((fl & 0x80u) != 0) v.fb.blit_sprite_tint(x, y, img, v.clip, -1, +1, -1);      // 0x433c50
            else if ((fl & 0x200u) != 0) v.fb.blit_sprite_additive(x, y, img, v.clip, ramp);       // 0x4349a0
            else v.fb.blit_sprite(x, y, img, v.clip, true, true, ramp);
        }
    }
}

// ---- 0x42a5d0 ----
const SpriteR16* air_image(const View& v, uint8_t type, const UnitEntity& u) {
    const auto& ut = v.gd.units[type];
    const int rot = ut.angle_lut[u.facing & 31];
    const SpriteR16* s = v.gd.get_unit_sprite(ut.body_art, u.f1e, rot);
    if (!s) s = v.gd.get_unit_sprite(ut.body_art, 0, rot);   // [guard]
    return s;
}

void orig_42a5d0_air(const View& v, bool high) {
    const auto& gd = v.gd;
    const auto& units = v.w.mission.units;
    if (!high) {
        // .c:22-73: carried ground units and aircraft shadows
        for (int s = 0; s < kSides; ++s) {
            for (const auto& u : units) {
                if ((u.side & 7) != s || !in_list(u) || u.type >= gd.units.size()) continue;
                if (!(is_aircraft(u) || is_carried(u)) || (u.uflags & 0x200000u) != 0) continue;
                const SpriteR16* img = air_image(v, u.type, u);
                if (!img) continue;
                const int x = sx_of(v, u.x_fp) - img->offset_x;
                const int y = sy_of(v, u.y_fp) - img->offset_y;
                if (!is_aircraft(u) || (u.uflags & 0x20000u) != 0) {
                    v.fb.blit_sprite(x, y - (q16_trunc(u.z_fp) & 0xff), img, v.clip, true, true, &ramp_of(v, u.side));
                } else {
                    v.fb.blit_sprite_silhouette_shadow(x, y, img, v.clip);       // 0x434620
                }
                if ((u.uflags & 0x20000000u) != 0) {
                    // a delivery carryall with one unit: side +0x262f4 + (+0x2c) * 0x38 = record units[0]
                    const size_t k = u.stationary_ticks;
                    const auto& dl = v.w.economy[u.side & 7].deliveries;
                    if (k < dl.size() && dl[k].units[0] < gd.units.size()) {
                        const uint8_t t = dl[k].units[0];
                        const auto& tt = gd.units[t];
                        const SpriteR16* ci = gd.get_unit_sprite(tt.body_art, u.f1e, tt.angle_lut[u.facing & 31]);
                        if (ci) {
                            const int z = q16_trunc(u.z_fp - 0xa0000) & 0xff;
                            v.fb.blit_sprite(sx_of(v, u.x_fp) - ci->offset_x, sy_of(v, u.y_fp) - z - ci->offset_y, ci,
                                             v.clip, true, true, &ramp_of(v, u.side));
                        }
                    }
                }
            }
        }
    }
    // .c:76-121: aircraft bodies, z < 20 in pass 0, z >= 20 in pass 1
    for (int s = 0; s < kSides; ++s) {
        for (const auto& u : units) {
            if ((u.side & 7) != s || !in_list(u) || u.type >= gd.units.size()) continue;
            if (!is_aircraft(u) || (u.uflags & 0x200000u) != 0) continue;
            if ((u.z_fp >= 0x140000) != high) continue;
            const SpriteR16* img = air_image(v, u.type, u);
            if (!img) continue;
            const int x = sx_of(v, u.x_fp) - img->offset_x;
            const int y = sy_of(v, u.y_fp) - img->offset_y;
            v.fb.blit_sprite(x, y - (q16_trunc(u.z_fp) & 0xff), img, v.clip, true, true, &ramp_of(v, u.side));
            if (u.control_group >= 0 && u.control_group < 10 && gd.group_digits[u.control_group]) {
                v.fb.blit_sprite(x + 2, y, gd.group_digits[u.control_group], v.clip, true, true, nullptr);   // .c:115-118
            }
        }
    }
}

// ---- 0x428e30 ----
struct Item {
    int x = 0, y = 0;          // screen position of the object
    bool building = false;
    const BuildingEntity* b = nullptr;
    const UnitEntity* u = nullptr;
    const SpriteR16* base = nullptr;
    const SpriteR16* turret = nullptr;
    const SpriteR16* overlay = nullptr;
    uint32_t flags = 0;        // 4 = additive overlay (template +0x58 & 0x800000)
};

void orig_428e30_objects(const View& v) {
    const auto& gd = v.gd;
    const auto& w = v.w;
    // .c:62-74: the 30 timed-object slots (crates / spice blooms) with state 1, at the square corner
    for (const auto& cr : w.crates) {
        if (!cr.alive || cr.image == 4) continue;   // image 4 = buried (not state 1)
        const SpriteR16* img = gd.crate_sprites[cr.image & 7u] ? gd.crate_sprites[cr.image & 7u] : gd.crate_sprites[0];
        if (img) v.fb.blit_sprite(cr.tile_x * 32 - v.cam_x, cr.tile_y * 32 + v.hud.view_y0 - v.cam_y, img, v.clip, true, true, nullptr);
    }
    for (const auto& sb : w.spice_blooms) {
        if (!sb.alive) continue;
        const uint8_t st = (sb.matured && sb.stage < 8) ? uint8_t(10) : sb.stage;
        if (st < 8) continue;
        if (const auto* img = gd.crate_sprites[std::clamp<int>(st - 3, 5, 7)]) {
            v.fb.blit_sprite(sb.tile_x * 32 - v.cam_x, sb.tile_y * 32 + v.hud.view_y0 - v.cam_y, img, v.clip, true, true, nullptr);
        }
    }

    std::vector<Item> items;
    DisplayList dl;
    auto add = [&](Item it, int key_y) {
        // 0x42aa90.c:13-17: dropped when 128 px or more outside the window
        if (v.clip.x1 <= it.x - 0x80 || it.x + 0x80 <= v.clip.x0 || v.clip.y1 <= it.y - 0x80 || it.y + 0x80 <= v.clip.y0) return;
        items.push_back(it);
        dl.insert(key_y, static_cast<int>(items.size()) - 1);
    };

    for (int s = 0; s < kSides; ++s) {
        // buildings of side s (.c:80-170)
        for (const auto& b : w.mission.buildings) {
            if ((b.side & 7) != s || !origbldg::on_map(b) || b.type >= gd.buildings.size()) continue;
            const uint32_t f = origbldg::flags28(b);
            if ((f & 0x100000u) != 0) continue;
            const auto& bt = gd.buildings[b.type];
            if (bt.behavior == 15) continue;   // "Building type is concrete" (assert, .c:101-103)
            if (bt.art_group < 0 || bt.art_group >= 120) continue;
            const int art = bt.art_group;
            int frame = 0;                                                        // +0x39 (always 0: 0x4563ef.c:74)
            if (bt.behavior == 14 || bt.behavior == 16) frame = orig_44e580_wall_frame(w.mission, b.tile_x, b.tile_y);   // +0x20
            if (bt.behavior == 5) {                                               // .c:104-116
                const uint32_t cap = static_cast<uint32_t>(std::max(0, w.get_storage_capacity(b.side, gd)));
                if (cap == 0) {
                    frame = 0;
                } else {
                    const uint32_t q = (static_cast<uint32_t>(std::max(0, w.economy[b.side & 7].spice)) * 0x1194u) / cap / 0x5dcu;
                    const int nf = gd.building_art_frames[art];
                    frame = (static_cast<int>(q) < nf - 1) ? static_cast<int>(q & 0xff) : ((nf - 1) & 0xff);
                }
            }
            Item it;
            it.building = true;
            it.b = &b;
            it.x = sx_of(v, b.x_fp);
            it.y = sy_of(v, b.y_fp);
            it.base = (frame >= 0 && frame < 32) ? gd.building_body[art][frame] : nullptr;
            if (bt.turret_art_group >= 0 && bt.turret_art_group < 120) {
                it.turret = gd.building_body[bt.turret_art_group][bt.turret_angle_lut[b.turret_facing & 31] & 31];
            }
            if ((f & 6u) != 0) {                                                  // .c:126-136 anim1
                const int fr = b.anim3e / 3;
                const SpriteR16* a1 = (bt.anim1_group < 100 && fr < 42) ? gd.building_anim1[bt.anim1_group][fr] : nullptr;
                if (it.base != nullptr && fr >= bt.anim1_split) {
                    it.overlay = a1;
                } else {
                    it.overlay = nullptr;
                    it.turret = nullptr;
                    it.base = a1;
                }
            } else if ((f & 0x30u) != 0 && (f & 0x40u) != 0 && b.hp >= static_cast<int>(static_cast<uint32_t>(bt.max_hp) >> 1) &&
                       bt.anim2_group < 100) {                                    // .c:137-146 anim2
                const uint8_t d = (bt.anim2_group < gd.buildings.size()) ? gd.buildings[bt.anim2_group].anim2_frame_delay : 0;
                const int fr = d ? b.anim3f / d : 0;
                it.overlay = (fr < 42) ? gd.building_anim2[bt.anim2_group][fr] : nullptr;
                if ((bt.default_bldg_flags & 0x800000u) != 0) it.flags = 4;
            }
            // 0x42aa90.c:19-23: a building with template +0x58 & 0x200000 sorts 32 px higher
            const int key = it.y - (((bt.default_bldg_flags & 0x200000u) != 0) ? 0x20 : 0);
            add(it, key);
        }
        // ground units of side s (.c:172-243)
        for (const auto& u : w.mission.units) {
            if ((u.side & 7) != s || !in_list(u) || u.type >= gd.units.size()) continue;
            if (ground_pass(v, u)) continue;                                      // +0x08 & 0x1000000
            if ((u.uflags & 0x200040u) != 0 || is_carried(u)) continue;           // +0x08 & 0x200140
            const auto& ut = gd.units[u.type];
            Item it;
            it.u = &u;
            it.x = sx_of(v, u.x_fp);
            it.y = sy_of(v, u.y_fp) - q16_trunc(u.z_fp);
            it.base = unit_body(v, u);
            if (ut.turret_art >= 0) it.turret = gd.get_unit_sprite(ut.turret_art, 0, ut.angle_lut[u.turret_facing & 31]);
            add(it, it.y);
        }
    }

    for (int idx : dl.order()) {
        const Item& it = items[static_cast<size_t>(idx)];
        if (it.building) {
            const auto& b = *it.b;
            const auto& bt = gd.buildings[b.type];
            const uint32_t f = origbldg::flags28(b);
            const auto& ramp = ramp_of(v, b.side);
            const bool flash = bldg_flash(w, b.id);
            const SpriteR16* base = it.base;
            if (base) {
                // .c:258-270: damaged (hp < max / 2) and not animating -> damaged image of frame +0x20
                if (b.hp < static_cast<int>(static_cast<uint32_t>(bt.max_hp) >> 1) && (f & 6u) == 0) {
                    const int wf = (bt.behavior == 14 || bt.behavior == 16) ? orig_44e580_wall_frame(w.mission, b.tile_x, b.tile_y) : 0;
                    if (const auto* dmg = gd.building_damaged[bt.art_group][wf]) base = dmg;
                }
                int x = it.x - base->offset_x, y = it.y - base->offset_y;
                if (it.turret) { x += bt.turret_offset_x; y += bt.turret_offset_y; }   // template +0x60 / +0x61
                if (flash) v.fb.blit_sprite_grey(x, y, base, v.clip, true, &ramp);
                else v.fb.blit_sprite(x, y, base, v.clip, true, true, &ramp);
                if (it.turret) {
                    const int tx = bt.turret_offset_x - it.turret->offset_x + it.x;
                    const int ty = bt.turret_offset_y + it.y - it.turret->offset_y;
                    if (flash) v.fb.blit_sprite_grey(tx, ty, it.turret, v.clip, true, &ramp);
                    else v.fb.blit_sprite(tx, ty, it.turret, v.clip, true, true, &ramp);
                }
                if (it.overlay) {
                    const int ox = it.x - it.overlay->offset_x, oy = it.y - it.overlay->offset_y;
                    if (flash) v.fb.blit_sprite_grey(ox, oy, it.overlay, v.clip, true, &ramp);
                    else if ((it.flags & 4u) != 0) v.fb.blit_sprite_additive(ox, oy, it.overlay, v.clip, &ramp);
                    else v.fb.blit_sprite(ox, oy, it.overlay, v.clip, true, true, &ramp);
                }
            }
            // .c:471-486: repair wrench while (+0x8c + tick) & 0x20
            if (b.repairing && gd.repair_wrench && ((static_cast<uint32_t>(b.obj_index & 0xff) + w.tick) & 0x20u) != 0) {
                const SpriteR16* ref = base ? base : gd.building_foundation[bt.art_group];
                if (ref) {
                    v.fb.blit_sprite(((ref->width / 2 - ref->offset_x) - gd.repair_wrench->width / 2) + it.x,
                                     ((it.y + ref->height / 2) - ref->offset_y) - gd.repair_wrench->height / 2,
                                     gd.repair_wrench, v.clip, true, true, nullptr);
                }
            }
            if (b.selected) {                                                     // .c:487-528
                HudObj o;
                o.building = true;
                o.b = &b;
                o.side = b.side;
                o.seltype = bt.size_class;
                o.hp = b.hp;
                o.max_hp = std::max(1, bt.max_hp);
                const SpriteR16* ref = base ? base : gd.building_foundation[bt.art_group];
                o.x = it.x;
                o.y = it.y - (ref ? ref->offset_y : 0);
                if (bt.behavior == 5) o.y -= 6;
                if (bt.turret_art_group != -1) o.y -= 12;
                draw_hud(v, o);
            }
        } else {
            const auto& u = *it.u;
            const auto& ramp = ramp_of(v, u.side);
            const bool flash = unit_flash(w, u.id);
            const bool cloak_draw = (u.uflags & 4u) != 0 || u.stealth_fade_step != 0;
            if (it.base) {
                const int x = it.x - it.base->offset_x, y = it.y - it.base->offset_y;
                if (flash) v.fb.blit_sprite_grey(x, y, it.base, v.clip, true, &ramp);
                else if (cloak_draw) draw_cloaked(v, u, x, y, it.base, true);
                else v.fb.blit_sprite(x, y, it.base, v.clip, true, true, &ramp);
                if (it.turret) {
                    int tx = it.x - it.turret->offset_x, ty = it.y - it.turret->offset_y;
                    if (u.fired_ago == 0) {                                       // .c:376-385 recoil: 0x6e9940 / 0x704b98
                        tx -= q16_trunc(trig_sin_lut(u.turret_facing, 64));
                        ty += q16_trunc(trig_cos_lut(u.turret_facing, 64));
                    }
                    if (flash) v.fb.blit_sprite_grey(tx, ty, it.turret, v.clip, true, &ramp);
                    else if (cloak_draw) draw_cloaked(v, u, tx, ty, it.turret, true);
                    else v.fb.blit_sprite(tx, ty, it.turret, v.clip, true, true, &ramp);
                }
            }
            if (u.selected && u.alive) draw_hud(v, unit_hud(v, u, it.x, it.y));
            else if (v.show_debug && u.alive) {
                // .c:692-710 (DAT_004eb008 == 0): group digit of any unit, state-3 / +0x08 & 0x100000 markers
                const HudObj o = unit_hud(v, u, it.x, it.y);
                const int bh = (o.seltype < 8) ? kSelectionBoxHeight[o.seltype] : 0;
                if (u.control_group >= 0 && u.control_group < 10 && gd.group_digits[u.control_group]) {
                    v.fb.blit_sprite(o.x + 2, o.y - 6 + bh, gd.group_digits[u.control_group], v.clip, true, true, nullptr);
                }
                const SpriteR16* m = (u.st == 3) ? gd.group_digits[0] : ((u.uflags & 0x100000u) != 0 ? gd.group_digits[1] : nullptr);
                if (m) v.fb.blit_sprite(o.x + 2, o.y + 2, m, v.clip, true, true, nullptr);
            }
        }
    }

    orig_4282f0_explosions(v, false);   // .c:244-247
    orig_42a5d0_air(v, false);
    orig_4282f0_explosions(v, true);
    orig_42a5d0_air(v, true);
}

// ---- 0x428070 ----
void orig_428070_bullets(const View& v) {
    const auto& gd = v.gd;
    for (int s = 0; s < kSides; ++s) {
        for (const auto& p : v.w.projectiles) {
            if (!p.alive || (p.side & 7) != s || p.delay_ticks != 0 || p.weapon_id >= gd.weapons.size()) continue;   // +0x20 == 0
            const auto& wt = gd.weapons[p.weapon_id];
            const uint32_t fl = (p.flags != 0u) ? p.flags : wt.flags;
            const SpriteR16* img = nullptr;
            if (wt.art_group >= 0 && wt.art_group < 64) {
                const int nf = gd.weapon_art_frames[wt.art_group];
                if (nf > 0) {
                    // +0x44 frame (0x456a30 sets it in frame steps, homing and the 0x80 tumble update it)
                    const int idx = static_cast<int>(p.frame) % nf;
                    img = gd.weapon_sprites[wt.art_group][std::clamp(idx, 0, nf - 1)];
                }
            }
            const int gx = sx_of(v, p.x_fp), gy = sy_of(v, p.y_fp);
            const int z = q16_trunc(p.z_fp);
            const int x = gx - (img ? img->offset_x : 8);
            const int y = gy - (img ? img->offset_y : 8);
            if (!img) continue;
            if ((fl & 0x800u) != 0) {
                // 0x42ada0 overwrites the (shared) bullet image with the refracted battlefield under it, then the
                // image is blitted as usual below: the SOUND art itself is only a 16x16 canvas, never shown as is.
                // We keep one mutable copy per source image, so an off-surface call leaves last frame's pixels too.
                static std::vector<std::pair<const SpriteR16*, std::unique_ptr<SpriteR16>>> lens_copies;
                SpriteR16* lens = nullptr;
                for (auto& lc : lens_copies) if (lc.first == img) lens = lc.second.get();
                if (!lens) {
                    lens_copies.emplace_back(img, std::make_unique<SpriteR16>(*img));
                    lens = lens_copies.back().second.get();
                }
                v.fb.sample_lens_image(x, y - z, *lens);
                img = lens;
            }
            if ((fl & 2u) != 0) v.fb.blit_sprite_silhouette_shadow(x, y, img, v.clip);   // 0x434620
            if ((fl & 0x200u) == 0) v.fb.blit_sprite(x, y - z, img, v.clip, true, true, nullptr);
            else v.fb.blit_sprite_additive(x, y - z, img, v.clip, nullptr);       // 0x4349a0
        }
    }
}

// ---- 0x428220 ----
void orig_428220_puffs(const View& v) {
    const auto& gd = v.gd;
    if (v.gd.ex_puff_type < 0 || v.gd.ex_puff_type >= static_cast<int>(gd.explosions.size())) return;
    const uint8_t art = gd.explosions[gd.ex_puff_type].art_group;
    if (art >= 64) return;
    const int nf = gd.explosion_art_frames[art];
    for (const auto& mp : v.w.move_puffs) {
        if (mp.frame < 0 || mp.frame >= nf || mp.frame >= 40) continue;
        if (const auto* img = gd.explosion_sprites[art][mp.frame]) {
            v.fb.blit_sprite_shade(mp.x_px - img->offset_x - v.cam_x, mp.y_px - img->offset_y + v.hud.view_y0 - v.cam_y,
                                   img, v.clip);                                  // 0x4310c0
        }
    }
}

// ---- 0x423fb0 ----
void orig_423fb0_shroud(const View& v) {
    const auto& m = v.w.mission;
    const int tx0 = std::max(0, v.cam_x / 32), ty0 = std::max(0, v.cam_y / 32);
    const int tx1 = std::min<int>(m.width - 1, (v.cam_x + v.hud.view_w) / 32 + 1);
    const int ty1 = std::min<int>(m.height - 1, (v.cam_y + v.hud.view_h) / 32 + 1);
    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            const uint8_t sh = shroud_byte(v.w, tx, ty);
            if ((sh & 0xf) == 0) continue;
            const int x = tx * 32 - v.cam_x, y = ty * 32 - v.cam_y + v.hud.view_y0;
            const SpriteR16* img = (sh < 64) ? v.gd.shroud_sprites[sh] : nullptr;
            if ((sh & 0xf) == 1) {   // 0x431560: 8-bit image onto 16-bit surface = black rectangle
                const int w = img ? img->width : 32, h = img ? img->height : 32;
                v.fb.fill_rect(x, y, x + w, y + h, 0, v.clip);
            } else if (img) {
                v.fb.blit_sprite_shade(x, y, img, v.clip);                        // 0x4310c0
            }
        }
    }
}

}  // namespace

// ---------------------------------------------------------------------------------------------

int orig_44e580_frame_of_mask(int mask) {
    static constexpr int kFrame[16] = {0, 3, 4, 5, 2, 0xc, 0xd, 9, 1, 0xb, 0xf, 8, 6, 7, 10, 0xe};
    return kFrame[mask & 15];
}

int orig_44e580_wall_frame(const MissionState& m, int x, int y) {
    auto wall = [&](int tx, int ty) -> int {   // 0x44e540 / 0x44e510
        if (tx < 0 || ty < 0 || tx >= m.width || ty >= m.height) return 0;
        return (m.at(tx, ty).oflags >> 10) & 1;
    };
    const int mask = wall(x, y - 1) | (wall(x, y + 1) << 1) | (wall(x - 1, y) << 2) | (wall(x + 1, y) << 3);
    return orig_44e580_frame_of_mask(mask);
}

void DisplayList::insert(int key, int payload) {
    int prev = -1;
    int cur = head;
    while (cur != -1 && e[static_cast<size_t>(cur)].key < key) {   // 0x42aa90.c:24-28
        prev = cur;
        cur = e[static_cast<size_t>(cur)].next;
    }
    DisplayEntry n;
    n.key = key;
    n.payload = payload;
    n.next = cur;
    e.push_back(n);
    const int ni = static_cast<int>(e.size()) - 1;
    if (prev == -1) head = ni;
    else e[static_cast<size_t>(prev)].next = ni;
}

std::vector<int> DisplayList::order() const {
    std::vector<int> out;
    for (int i = head; i != -1; i = e[static_cast<size_t>(i)].next) out.push_back(e[static_cast<size_t>(i)].payload);
    return out;
}

uint16_t orig_hp_bar_colour(int hp, int max_hp) {
    if (hp < max_hp / 3) return kBarRed;
    if (hp < max_hp / 2) return kBarYellow;
    return kBarGreen;
}

int orig_hp_bar_len(int box_w, int hp, int max_hp) {
    if (max_hp <= 0) return 0;
    return static_cast<uint8_t>(((box_w - 3) * hp) / max_hp);   // (char)(...) & 0xff (0x428e30.c:533)
}

uint16_t orig_8e1ad0_radar_terrain(const GameWorld& w, const GameData& gd, int tx, int ty) {
    const auto& m = w.mission;
    if (!m.in_bounds(tx, ty)) return 0;
    if ((shroud_byte(w, tx, ty) & 0xf) == 1) return 0;   // 0x44cd10: copied to the shown radar once revealed
    const auto& cell = m.at(tx, ty);
    const uint32_t f = cell.oflags;
    if ((f & 0x10u) != 0) return gd.house_colours[m.side_color[f & 7] & 7][8];   // building: side colour
    const uint32_t spice = (f >> 20) & 7u;
    if (!m.rcl_rules.empty()) {
        uint32_t a = (cell.tile_index < m.rcl_tile_attrs.size()) ? m.rcl_tile_attrs[cell.tile_index] : 0u;
        if (spice >= 3) a |= 0x20000u;
        else if (spice != 0) a |= 0x10000u;
        size_t hit = m.rcl_rules.size() - 1;
        for (size_t i = 0; i < m.rcl_rules.size(); ++i) {   // 0x8e1ad0.c:23-44
            const auto& r = m.rcl_rules[i];
            if ((r.excl_attr & a) != 0u || (r.excl_flags & f) != 0u) continue;
            if (static_cast<int32_t>(r.req_attr) < 0) {
                const uint32_t ma = static_cast<uint32_t>(-static_cast<int32_t>(r.req_attr + (r.req_flags != 0u ? 1u : 0u)));
                const uint32_t mf = static_cast<uint32_t>(-static_cast<int32_t>(r.req_flags));
                if ((ma & a) != 0u || (mf & f) != 0u) { hit = i; break; }
            } else if ((r.req_attr & a) == r.req_attr && (r.req_flags & f) == r.req_flags) {
                hit = i;
                break;
            }
        }
        return m.rcl_rules[hit].rgb555;
    }
    // no .rcl: the 8-bit 0x8e1910 classes (sand / rock / cliff) with the 0x44acc0 colours
    if (spice >= 3) return rgb555(15, 13, 10);
    if (spice != 0) return rgb555(11, 10, 9);
    if ((f & 0x10000u) != 0) return kRadarSand;
    if ((f & 0x2000u) != 0 || (f & 0x800u) != 0) return kRadarRock;
    return kRadarCliff;
}

void orig_423d20_terrain(const View& v) {
    const auto& m = v.w.mission;
    const auto& gd = v.gd;
    const int tx0 = std::max(0, v.cam_x / 32), ty0 = std::max(0, v.cam_y / 32);
    const int tx1 = std::min<int>(m.width - 1, (v.cam_x + v.hud.view_w) / 32 + 1);
    const int ty1 = std::min<int>(m.height - 1, (v.cam_y + v.hud.view_h) / 32 + 1);
    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            const auto& cell = m.at(tx, ty);
            if ((shroud_byte(v.w, tx, ty) & 0xf) == 1) continue;                  // .c:49
            const int x = tx * 32 - v.cam_x, y = ty * 32 - v.cam_y + v.hud.view_y0;
            if (const auto* t = m.tileset.get(cell.tile_index)) v.fb.blit_sprite(x, y, t, v.clip, false, false, nullptr);
            if (cell.tile_damage > 0x10) {                                        // .c:51-73 (+9 > 0x10)
                int set = -1;
                if ((cell.oflags & 0x8000u) != 0) set = 0;                        // 0x6d7be8
                else if ((cell.oflags & 0x10000u) != 0) set = 1;                  // 0x6d7bec
                if (set < 0) continue;
                const int idx = (cell.tile_damage >> 4) + ((tx + ty) & 1) * 16;
                if (const auto* cr = gd.crater_sprites[set][idx & 31]) {
                    const int k = (tx + ty) & 15;
                    v.fb.blit_sprite(x + kCraterOffX[k], y + kCraterOffY[k], cr, v.clip, true, true, nullptr);
                }
            }
        }
    }
}

void orig_428ca0_battlefield(const View& v) {
    orig_42af00_ground_infantry(v);
    orig_427d50_foundations(v);
    orig_45d550_particles(v);
    orig_428e30_objects(v);
    orig_428070_bullets(v);
    orig_428220_puffs(v);
    orig_423fb0_shroud(v);
}

void orig_423c50_drag_box(const View& v, int ax, int ay, int mx, int my) {
    // clip 0, view_y0 + 1, view_w - 1, view_y0 + view_h (0x423c50.c:17-20); colour DAT_005162b8
    const ClipRect c{0, v.hud.view_y0 + 1, v.hud.view_w - 1, v.hud.view_y0 + v.hud.view_h};
    v.fb.draw_rect_outline(std::min(ax, mx), std::min(ay, my), std::max(ax, mx), std::max(ay, my), kWorm, c);
}

void orig_426000_radar(const View& v, const ClipRect& rc, int rx, int ry, int rw, int rh) {
    const auto& m = v.w.mission;
    const auto& gd = v.gd;
    uint16_t* px = v.fb.pixels16();
    const int fbw = v.fb.width();
    auto put = [&](int x, int y, uint16_t c) {
        if (x >= rc.x0 && x < rc.x1 && y >= rc.y0 && y < rc.y1 && x >= 0 && y >= 0 && x < fbw && y < v.fb.height()) {
            px[static_cast<size_t>(y) * static_cast<size_t>(fbw) + static_cast<size_t>(x)] = c;
        }
    };
    const int W = std::max<int>(1, m.width), H = std::max<int>(1, m.height);
    // the radar image DAT_006d7ba0 (one pixel per square, kept by 0x8e1ad0 / 0x44cd10)
    for (int py = 0; py < rh; ++py) {
        const int ty = (py * H) / std::max(1, rh);
        for (int pxl = 0; pxl < rw; ++pxl) put(rx + pxl, ry + py, orig_8e1ad0_radar_terrain(v.w, gd, (pxl * W) / std::max(1, rw), ty));
    }
    // .c:34-56: units at blockTo, square byte 0, own side or not cloaked; worms in DAT_005162b8;
    // aircraft only when behaviour 9
    for (int s = 0; s < kSides; ++s) {
        for (const auto& u : m.units) {
            if ((u.side & 7) != s || !in_list(u) || u.type >= gd.units.size()) continue;
            const int x = u.bt_x, y = u.bt_y;
            if (x >= m.width || y >= m.height) continue;
            if (shroud_byte(v.w, x, y) != 0) continue;
            if (s != v.ps && (u.uflags & 4u) != 0) continue;
            const uint8_t beh = gd.units[u.type].behavior;
            uint16_t c;
            if (beh == 5) c = kWorm;
            else if (!is_aircraft(u) || beh == 9) c = side_colour(v, static_cast<uint8_t>(s));
            else continue;
            put(rx + (x * rw) / W, ry + (y * rh) / H, c);
        }
    }
    // .c:57-61: view rectangle in DAT_00516690
    const int x0 = rx + ((v.cam_x / 32) * rw) / W;
    const int y0 = ry + ((v.cam_y / 32) * rh) / H;
    const int x1 = x0 + ((v.hud.view_w / 32) * rw) / W - 1;
    const int y1 = y0 + ((v.hud.view_h / 32) * rh) / H;
    v.fb.draw_rect_outline(x0, y0, x1, y1, kBarGreen, rc);
}

}  // namespace d2k::origrender
