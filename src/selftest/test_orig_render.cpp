#include "selftest/test_common.h"

namespace d2k_selftest {

// Roadmap step 11: production (src/game/orig_production.cpp): DoIconBuild 0x4467e0, 0x4466e0, 0x442c20.
// Reference values are computed here independently: the x87 cost step with host doubles (an IEEE double
// multiply / add rounds like x87 at precision control 53), the speeds from 0x442a00 / 0x442b10 by hand.
// ---- Roadmap step 13: battlefield / radar drawing (src/game/orig_render.*) ----
void run_orig_render_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd) {
    using namespace d2k;
    namespace orr = d2k::origrender;
    // 0x44e580: N=1, S=2, W=4, E=8 -> {0,3,4,5,2,12,13,9,1,11,15,8,6,7,10,14}; off-map squares do not connect
    {
        MissionState m;
        m.width = 8;
        m.height = 8;
        m.tiles.assign(64, MapTile{});
        auto wall = [&](int x, int y) { m.at(x, y).oflags |= 0x400u; };
        wall(3, 3);
        bool ok = orr::orig_44e580_wall_frame(m, 3, 3) == 0;
        wall(4, 3); ok = ok && orr::orig_44e580_wall_frame(m, 3, 3) == 1;     // east only (0x44e580.c case 8)
        m.at(4, 3).oflags = 0; wall(3, 4); ok = ok && orr::orig_44e580_wall_frame(m, 3, 3) == 4;   // south only (case 2)
        m.at(3, 4).oflags = 0; wall(2, 3); ok = ok && orr::orig_44e580_wall_frame(m, 3, 3) == 2;   // west only (case 4)
        m.at(2, 3).oflags = 0; wall(3, 2); ok = ok && orr::orig_44e580_wall_frame(m, 3, 3) == 3;   // north only (case 1)
        wall(0, 0); ok = ok && orr::orig_44e580_wall_frame(m, 0, 0) == 0;    // map edge = not a wall (0x44e510)
        int table_ok = 1;
        static constexpr int kExp[16] = {0, 3, 4, 5, 2, 12, 13, 9, 1, 11, 15, 8, 6, 7, 10, 14};
        for (int k = 0; k < 16; ++k) if (orr::orig_44e580_frame_of_mask(k) != kExp[k]) table_ok = 0;
        check(ok && table_ok, "orig render: 0x44e580 wall frame bits N=1 S=2 W=4 E=8, map edge does not connect");
    }
    // 0x42aa90: inserted in front of the first key >= own key (later object first among equal keys)
    {
        orr::DisplayList dl;
        dl.insert(10, 0);
        dl.insert(5, 1);
        dl.insert(10, 2);
        dl.insert(11, 3);
        dl.insert(10, 4);
        const std::vector<int> o = dl.order();
        check(o == std::vector<int>({1, 4, 2, 0, 3}), "orig render: 0x42aa90 sort list, equal keys drawn newest first");
    }
    // 0x428e30 health bar colours (0x44acc0: 0xc80000 / 0xdcdc00 / 0x00c800) and length byte
    {
        const bool ok = orr::orig_hp_bar_colour(10, 40) == static_cast<uint16_t>(25 << 10) &&
                        orr::orig_hp_bar_colour(15, 40) == static_cast<uint16_t>((27 << 10) | (27 << 5)) &&
                        orr::orig_hp_bar_colour(20, 40) == static_cast<uint16_t>(25 << 5) &&
                        orr::orig_hp_bar_len(30, 50, 100) == 13 && orr::orig_hp_bar_len(30, 0, 100) == 0;
        check(ok, "orig render: 0x428e30 health bar colours 0x44acc0 and length ((w-3)*hp/max)&0xff");
    }
    // 0x4337d0 / 0x433c50 tint blits (explosion flags 0x40 / 0x80)
    {
        Framebuffer tf(4, 4);
        tf.clear(static_cast<uint16_t>((10 << 10) | (10 << 5) | 10));
        SpriteR16 s;
        s.width = 1; s.height = 1; s.bpp = 8; s.pixels8 = {5};
        const ClipRect c{0, 0, 4, 4};
        tf.blit_sprite_tint(0, 0, &s, c, +1, -1, -1);
        tf.blit_sprite_tint(1, 0, &s, c, -1, +1, -1);
        const bool ok = tf.pixels16()[0] == static_cast<uint16_t>((15 << 10) | (5 << 5) | 5) &&
                        tf.pixels16()[1] == static_cast<uint16_t>((5 << 10) | (15 << 5) | 5);
        check(ok, "orig render: 0x4337d0 red / 0x433c50 green tint blits");
    }

    // A real map: layering of infantry vs. vehicles, shroud, radar.
    GameWorld w;
    SkirmishConfig c{};
    c.map_code = "2PLAY1"; c.num_ai = 1; c.start_cash = 20000; c.unit_count = 0;
    c.crates_enabled = false; c.worms_level = 0;
    if (!w.load_skirmish(data_dir, c, gd, nullptr)) {
        check(false, "orig render: load 2PLAY1");
        return;
    }
    w.mission.units.clear();
    w.mission.buildings.clear();
    w.spice_blooms.clear();
    w.crates.clear();
    w.shroud_enabled = false;
    int tank = -1, rifle = -1, carry = -1;
    for (size_t i = 0; i < gd.units.size(); ++i) {
        const auto& t = gd.units[i];
        if (tank < 0 && t.primary_weapon >= 0 && t.is_infantry == 0 && t.behavior == 0 && t.turret_art >= 0) tank = static_cast<int>(i);
        if (rifle < 0 && t.is_infantry != 0 && t.behavior == 0) rifle = static_cast<int>(i);
        if (carry < 0 && t.behavior == 2) carry = static_cast<int>(i);
    }
    const int ti = origair::orig_455870_add_unit(w, gd, 0, static_cast<uint8_t>(tank), 10, 10, 10, 10);
    const int ii = origair::orig_455870_add_unit(w, gd, 0, static_cast<uint8_t>(rifle), 12, 12, 12, 12);
    if (tank < 0 || rifle < 0 || ti < 0 || ii < 0) {
        check(false, "orig render: test units");
        return;
    }
    const HudLayout hud = HudLayout::compute(640, 400);
    const ClipRect vc{hud.view_x0, hud.view_y0, hud.view_x0 + hud.view_w, hud.view_y0 + hud.view_h};
    auto render = [&](Framebuffer& f) {
        f.clear(0);
        orr::View v{f, gd, w, hud, 5 * 32, 5 * 32, vc, 0, false};
        orr::orig_428ca0_battlefield(v);
    };
    auto& T = w.mission.units[static_cast<size_t>(ti)];
    auto& I = w.mission.units[static_cast<size_t>(ii)];
    // the infantryman stands 1 px below the tank (its sort key is larger)
    I.x_fp = T.x_fp;
    I.y_fp = T.y_fp + 0x10000;
    I.facing = T.facing = 8;
    auto layering = [&](bool on_vehicle_square, int& overlap) -> bool {
        I.bf_x = on_vehicle_square ? T.bf_x : 12;
        I.bf_y = on_vehicle_square ? T.bf_y : 12;
        w.mission.at(T.bf_x, T.bf_y).oflags |= 8u;
        w.mission.at(12, 12).oflags &= ~8u;
        // UpdateUnit 0x497b90.c:72-79 writes +0x08 & 0x1000000 from that bit (roadmap 9c); the renderer reads the flag
        if (on_vehicle_square) I.uflags |= 0x1000000u; else I.uflags &= 0xfeffffffu;
        Framebuffer ft(640, 400), fi(640, 400), fb(640, 400);
        I.alive = false; render(ft); I.alive = true;
        T.alive = false; render(fi); T.alive = true;
        render(fb);
        overlap = 0;
        bool same = true;
        for (int p = 0; p < 640 * 400; ++p) {
            if (ft.pixels16()[p] == 0 || fi.pixels16()[p] == 0) continue;
            ++overlap;
            const uint16_t want = on_vehicle_square ? ft.pixels16()[p] : fi.pixels16()[p];
            if (fb.pixels16()[p] != want) same = false;
        }
        return same && overlap > 0;
    };
    int ov1 = 0, ov2 = 0;
    const bool under = layering(true, ov1);    // 0x497b90.c:72-79 + 0x42af00: drawn before every sorted object
    const bool over = layering(false, ov2);    // 0x428e30 + 0x42aa90: sorted by screen y
    std::printf("  [Info] orig render layering overlap px: on-vehicle-square %d, elsewhere %d\n", ov1, ov2);
    check(under, "orig render: infantry on a vehicle square (+0x08 & 0x1000000) is drawn under the vehicle (0x42af00)");
    check(over, "orig render: other infantry sort by screen y against vehicles (0x428e30 / 0x42aa90)");

    // 0x423fb0: a fully shrouded square is a black rectangle over everything
    {
        w.shroud_enabled = true;
        for (auto& t : w.mission.tiles) t.shroud = 0;
        w.mission.at(T.bf_x, T.bf_y).shroud = 1;
        Framebuffer f(640, 400);
        render(f);
        const int x0 = T.bf_x * 32 - 5 * 32, y0 = T.bf_y * 32 - 5 * 32 + hud.view_y0;
        bool black = true;
        for (int y = y0; y < y0 + 32; ++y) for (int x = x0; x < x0 + 32; ++x) if (f.pixels16()[y * 640 + x] != 0) black = false;
        check(black, "orig render: 0x423fb0 shroud byte 1 = black square over the unit drawn under it");
        w.mission.at(T.bf_x, T.bf_y).shroud = 0;
    }

    // 0x426000 + 0x8e1ad0: building square = side colour, black under shroud, units at blockTo, carryalls hidden
    {
        auto& b = w.mission.at(20, 20);
        b.oflags = (b.oflags & ~7u) | 0x10u | 1u;
        const uint16_t side1 = gd.house_colours[w.mission.side_color[1] & 7][8];
        bool ok = orr::orig_8e1ad0_radar_terrain(w, gd, 20, 20) == side1;
        w.mission.at(21, 20).shroud = 1;
        ok = ok && orr::orig_8e1ad0_radar_terrain(w, gd, 21, 20) == 0;
        w.mission.at(21, 20).shroud = 0;
        T.bt_x = 22; T.bt_y = 22;
        int ci = (carry >= 0) ? origair::orig_455870_add_unit(w, gd, 0, static_cast<uint8_t>(carry), 24, 24, 24, 24) : -1;
        if (ci >= 0) {
            auto& C = w.mission.units[static_cast<size_t>(ci)];
            C.bt_x = 23; C.bt_y = 23;
        }
        Framebuffer f(640, 400);
        f.clear(0);
        orr::View v{f, gd, w, hud, 0, 0, vc, 0, false};
        const ClipRect rc{hud.radar_x, hud.radar_y, hud.radar_x + hud.radar_w, hud.radar_y + hud.radar_h};
        const int rw = std::min<int>(hud.radar_w, w.mission.width), rh = std::min<int>(hud.radar_h, w.mission.height);
        const int ox = hud.radar_x + (hud.radar_w - rw) / 2, oy = hud.radar_y + (hud.radar_h - rh) / 2;
        orr::orig_426000_radar(v, rc, ox, oy, rw, rh);
        auto at = [&](int tx, int ty) { return f.pixels16()[(oy + ty) * 640 + ox + tx]; };
        const uint16_t side0 = gd.house_colours[w.mission.side_color[0] & 7][8];
        ok = ok && at(20, 20) == side1 && at(22, 22) == side0 &&
             (ci < 0 || at(23, 23) == orr::orig_8e1ad0_radar_terrain(w, gd, 23, 23));
        check(ok, "orig render: 0x426000 radar (building side colour, shroud black, unit at blockTo, carryall not shown)");
    }
}

}  // namespace d2k_selftest
