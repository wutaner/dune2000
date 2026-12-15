#include "selftest/test_common.h"

namespace d2k_selftest {

// ---- MapTile::oflags (src/game/orig_map.*) self-tests ----
struct OflagsDiff {
    int bldg = 0, veh = 0, inf = 0, side = 0, wall = 0, ramp = 0, terrain = 0;
    int veh_overlap = 0, dying_two_tiles = 0, our_extra_pass = 0, conc = 0, spice = 0;
};

OflagsDiff compare_oflags(const d2k::GameWorld& w, const d2k::GameData& gd) {
    OflagsDiff d;
    const auto& m = w.mission;
    // what the units' own fields say about the tile bits: blockFrom (+0x4a) and, while marked (0x10000000),
    // blockTo (+0x4c); infantry on sub-slot +0x53 / +0x52; live and dying (state 0x11) ground units
    std::vector<int> veh_claims(m.tiles.size(), 0);
    std::vector<uint8_t> our_inf(m.tiles.size(), 0);
    std::vector<int> our_side(m.tiles.size(), -1);
    for (const auto& u : m.units) {
        if ((!u.alive && !d2k::origcombat::is_dying(u)) || u.airlifted || (u.uflags & 0x400140u) != 0 ||
            u.type >= gd.units.size()) continue;
        const auto& ut = gd.units[u.type];
        if (ut.behavior == 5 || ut.behavior == 2 || ut.behavior == 8 || ut.behavior == 9 || ut.behavior == 10) continue;
        auto add = [&](int x, int y, uint8_t slot) {
            if (!m.in_bounds(x, y)) return;
            const size_t ti = static_cast<size_t>(y) * m.width + x;
            if (ut.is_infantry) our_inf[ti] |= static_cast<uint8_t>(1u << (slot % 5u));
            else ++veh_claims[ti];
            our_side[ti] = u.side & 7;
        };
        add(u.bf_x, u.bf_y, u.sub_slot);
        if ((u.uflags & 0x10000000u) != 0 && (u.bt_x != u.bf_x || u.bt_y != u.bf_y || ut.is_infantry))
            add(u.bt_x, u.bt_y, u.move_to_slot);
    }
    for (int y = 0; y < m.height; ++y) {
        for (int x = 0; x < m.width; ++x) {
            const auto& t = m.at(x, y);
            const uint32_t of = t.oflags;
            const size_t ti = static_cast<size_t>(y) * m.width + x;
            // buildings: 0x10 = occupy mask +0x54 (0x44dbd0); ours = impassable_mask
            const bool our_b = t.occupied_building > 0;
            if (((of & 0x10u) != 0) != our_b) ++d.bldg;
            // vehicles: 0x8 (0x45593e / 0x494260)
            if (((of & 0x8u) != 0) != (veh_claims[ti] > 0)) ++d.veh;
            else if (veh_claims[ti] > 1) ++d.veh_overlap;
            // infantry slots: 0x20 << slot
            if (((of >> 5) & 0x1fu) != our_inf[ti]) ++d.inf;
            // side bits, only meaningful while a unit marks the tile
            if ((of & 0x3e8u) != 0 && our_side[ti] >= 0 && static_cast<int>(of & 7u) != our_side[ti]) ++d.side;
            if (((of & 0x400u) != 0) != ((t.flags & 0x400u) != 0)) ++d.wall;
            if (((of & 0x10000000u) != 0) != ((t.flags & 0x10000000u) != 0)) ++d.ramp;
            // TILEATR passability/sand/terrain: ours adds 0x2000/0x6000 on some building tiles
            if ((of & 0xe0016000u) != (t.flags & 0xe0016000u)) {
                if ((t.flags & 0x10u) != 0 || our_b) ++d.our_extra_pass;
                else ++d.terrain;
            }
            if (((of & 0x800u) != 0) != t.has_concrete) ++d.conc;
            if (((of >> 20) & 7u) != (t.spice_level & 7u)) ++d.spice;
        }
    }
    return d;
}

void print_oflags_diff(const char* tag, const OflagsDiff& d) {
    std::printf("  [Info] oflags %s: bldg=%d veh=%d inf=%d side=%d wall=%d ramp=%d terrain=%d | "
                "veh_overlap=%d dying_two_tiles=%d our_extra_pass=%d concrete=%d spice=%d\n",
                tag, d.bldg, d.veh, d.inf, d.side, d.wall, d.ramp, d.terrain, d.veh_overlap, d.dying_two_tiles,
                d.our_extra_pass, d.conc, d.spice);
}

void run_orig_map_self_tests(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd) {
    using namespace d2k::origmap;
    // ---- pure bit operations against the decompiled constants ----
    {
        uint32_t f = 0x2000u | 0x4000u | 0x8000u;
        orig_occupy_vehicle(f, 3);
        bool ok = f == (0xe000u | 8u | 3u);
        orig_release_vehicle(f);
        ok = ok && f == (0xe000u | 3u);  // side bits stay (0x44e120.c:25-31 only restores when infantry remain)
        f = 0xe000u;
        orig_occupy_infantry(f, 5, 4);
        ok = ok && f == (0xe000u | 0x200u | 5u | (5u << 25));
        orig_occupy_vehicle(f, 1);      // crushing vehicle arriving on infantry
        orig_release_vehicle(f);        // leaves: side restored from bits 25..27
        ok = ok && (f & 7u) == 5u && (f & 8u) == 0;
        orig_release_infantry(f, 4);
        ok = ok && (f & 0x3e0u) == 0;
        uint32_t s = 0x700000u;
        orig_497b90_harvest_spice(s, false);
        ok = ok && s == 0x200000u;      // 7 -> 2 (disasm 0x499644)
        s = 0x300000u;
        orig_497b90_harvest_spice(s, true);
        ok = ok && s == 0x300000u;      // InfiniteSpice keeps 3 (0x8d4a60)
        orig_497b90_harvest_spice(s, false);
        ok = ok && s == 0x200000u;
        uint32_t c = 0x8000u | 0x10000u;
        ok = ok && orig_456210_concrete_tile(c, 2) && c == (0x18000u | 0x800u | (2u << 17));
        uint32_t c2 = 0x8000u | 0x100000u;  // spice blocks concrete (0x456210.c:43 & 0x7013f8)
        ok = ok && !orig_456210_concrete_tile(c2, 2);
        check(ok, "oflags: unit/spice/concrete bit operations match 0x45593e/0x44e120/0x494260/0x497b90/0x456210");
    }
    // ---- building place/remove on a synthetic map ----
    {
        d2k::MissionState m;
        m.width = 8;
        m.height = 8;
        m.tiles.assign(64, d2k::MapTile{});
        m.tile_attrs.fill(0);
        m.tile_attrs[1] = 0xe000u;
        for (auto& t : m.tiles) { t.orig_tile_index = 1; t.oflags = 0xe000u; }
        int pad = -1;
        for (size_t i = 0; i < gd.buildings.size(); ++i) if (gd.buildings[i].behavior == 6) { pad = static_cast<int>(i); break; }
        bool ok = pad >= 0;
        if (ok) {
            const auto& bt = gd.buildings[pad];
            orig_44dbd0_place_building(m, 4, bt, 2, 2);
            int ramps = 0, center = 0, solid = 0;
            for (int dy = 0; dy < 4; ++dy) for (int dx = 0; dx < 4; ++dx) {
                if ((bt.impassable_mask & (1u << (dy * 4 + dx))) == 0) continue;
                const uint32_t f = m.at(2 + dx, 2 + dy).oflags;
                ok = ok && (f & 0x10u) && (f & 7u) == 4u && (f & 0x8000u) == 0;
                if (dx == 1 && dy == 1) { ++center; ok = ok && (f & 0x10000000u) == 0; }
                else if (f & 0x10000000u) ++ramps;
                ++solid;
            }
            ok = ok && center == 1 && ramps == solid - 1;
            orig_44df60_remove_building(m, bt, 2, 2);
            for (int dy = 0; dy < 4; ++dy) for (int dx = 0; dx < 4; ++dx) {
                const uint32_t f = m.at(2 + dx, 2 + dy).oflags;
                const uint32_t bit = 1u << (dy * 4 + dx);
                if (bt.impassable_mask & bit) ok = ok && (f & 0x10000010u) == 0 && (f & 7u) == 4u;  // side bits stale
                if (bt.foundation_mask & bit) ok = ok && (f & 0x8000u) != 0;                       // 0x8d5cc0 restores
            }
        }
        check(ok, "oflags: 0x44dbd0 repair pad (0x10|side, ramps 0x10000000 except centre, -0x8000) and 0x44df60 removal");
    }
    // ---- real maps: campaign + skirmish ----
    auto run_world = [&](d2k::GameWorld& w, const char* tag, bool& ok_out, std::string& msg) {
        OflagsDiff d0 = compare_oflags(w, gd);
        print_oflags_diff((std::string(tag) + " after load").c_str(), d0);
        bool ok = d0.bldg == 0 && d0.veh == 0 && d0.inf == 0 && d0.side == 0 && d0.wall == 0 && d0.ramp == 0 && d0.terrain == 0;
        // skirmish: deploy the player's MCV first (MCV deploy -> 0x4563ef -> 0x456210 + 0x44dbd0)
        for (auto& u : w.mission.units) {
            u.selected = u.alive && u.side == w.mission.player_side && u.type < gd.units.size() &&
                         gd.units[u.type].behavior == 6;
        }
        const bool deployed = deploy_mcv_and_wait(w, gd);
        for (auto& u : w.mission.units) u.selected = false;
        {
            const OflagsDiff dd = compare_oflags(w, gd);
            if (deployed) print_oflags_diff((std::string(tag) + " after MCV deploy").c_str(), dd);
            ok = ok && dd.bldg == 0 && dd.veh == 0 && dd.inf == 0 && dd.side == 0 && dd.wall == 0 && dd.ramp == 0;
        }
        // place a building of the first side that owns a construction yard, then sell one
        uint8_t ps = 0;
        int cy_id = 0;
        for (const auto& b : w.mission.buildings) {
            if (b.alive && b.type < gd.buildings.size() && gd.buildings[b.type].behavior == 2) { ps = b.side; cy_id = b.id; break; }
        }
        int placed_type = -1;
        if (cy_id != 0) {
            for (size_t bt = 0; bt < gd.buildings.size() && placed_type < 0; ++bt) {
                const uint8_t beh = gd.buildings[bt].behavior;
                if (beh != 7 && beh != 8 && beh != 6) continue;  // factories / pad: exercise the ramp bits
                for (int y = 1; y < w.mission.height - 4 && placed_type < 0; ++y)
                    for (int x = 1; x < w.mission.width - 4 && placed_type < 0; ++x)
                        if (w.can_place_building(ps, static_cast<int>(bt), x, y, gd) &&
                            w.place_building(ps, static_cast<int>(bt), x, y, gd, nullptr)) placed_type = static_cast<int>(bt);
            }
        }
        // order every unit of every side to the map centre
        for (auto& u : w.mission.units) u.selected = false;
        for (auto& u : w.mission.units) if (u.alive) u.selected = true;
        const uint8_t saved_ps = w.mission.player_side;
        for (uint8_t s = 0; s < 8; ++s) {
            w.mission.player_side = s;
            for (auto& u : w.mission.units) u.selected = u.alive && u.side == s;
            (w.command_move(w.mission.width * 16, w.mission.height * 16, gd, nullptr, true), flush_orders(w, gd));
        }
        w.mission.player_side = saved_ps;
        for (auto& u : w.mission.units) u.selected = false;
        OflagsDiff worst;
        int worst_tick = -1;
        bool killed = false;
        for (int t = 0; t < 400; ++t) {
            if (t == 150 && !killed) {
                for (auto& b : w.mission.buildings) {
                    if (b.alive && b.id != cy_id && b.type < gd.buildings.size() && gd.buildings[b.type].behavior != 15) {
                        killed = now_b(w, gd, w.sell_building_at(b.tile_x, b.tile_y, gd, nullptr)) || w.sell_building_by_id(b.id, gd, nullptr);
                        if (killed) break;
                    }
                }
            }
            w.step(gd, nullptr);
            const OflagsDiff d = compare_oflags(w, gd);
            const int bad = d.bldg + d.veh + d.inf + d.side + d.wall + d.ramp + d.terrain;
            const int wbad = worst.bldg + worst.veh + worst.inf + worst.side + worst.wall + worst.ramp + worst.terrain;
            if (bad > wbad || (worst_tick < 0)) { worst = d; worst_tick = t; }
            ok = ok && bad == 0;
            if (t == 399) print_oflags_diff((std::string(tag) + " tick 400").c_str(), d);
        }
        print_oflags_diff((std::string(tag) + " worst tick " + std::to_string(worst_tick)).c_str(), worst);
        std::printf("  [Info] oflags %s: deployed=%d placed_type=%d sold=%d units=%zu regs=%zu bregs=%zu\n", tag,
                    deployed ? 1 : 0, placed_type, killed ? 1 : 0, w.mission.units.size(), w.orig_unit_regs.size(), w.orig_bldg_regs.size());
        ok_out = ok && placed_type >= 0 && killed;
        msg = tag;
    };
    {
        d2k::GameWorld w;
        bool ok = w.load_mission(data_dir, "A1V1", gd, nullptr);
        std::string tag;
        bool ok2 = false;
        if (ok) run_world(w, "A1V1", ok2, tag);
        check(ok && ok2, "oflags vs occupied_building/unit blockFrom+blockTo/side/wall/ramp/TILEATR: campaign A1V1, place+kill+400 ticks");
    }
    {
        // 0x8d5fb0 -> 0x4563b0 -> 0x8d35e0 -> 0x4563ef: every .MAP building (walls included) counts as built
        // (+0x24784 / +0x24878[type]); a wall placed later counts too
        bool ok = false;
        for (const char* code : {"A1V1", "H6V2", "O8V1"}) {
            d2k::GameWorld w;
            if (!w.load_mission(data_dir, code, gd, nullptr)) continue;
            ok = true;
            std::array<int, 8> n{};
            std::array<int, 8> walls{};
            for (const auto& b : w.mission.buildings) {
                if (!b.alive || b.type >= gd.buildings.size() || gd.buildings[b.type].behavior == 15) continue;
                ++n[b.side & 7u];
                if (gd.buildings[b.type].behavior == 14) ++walls[b.side & 7u];
            }
            int any_walls = 0;
            for (int s = 0; s < 8; ++s) {
                ok = ok && w.side_buildings_built[static_cast<size_t>(s)] == n[static_cast<size_t>(s)];
                any_walls += walls[static_cast<size_t>(s)];
            }
            std::printf("  [Info] %s .MAP buildings counted as built: %s (walls %d)\n", code, ok ? "yes" : "no", any_walls);
            if (!ok) break;
        }
        check(ok, "0x4563ef: .MAP buildings (walls included) count as built (+0x24784) at mission start");
    }
    {
        // CSide +0x24358: the starport stock is a dword per type (0x8e3420.c:177-179); 0x46ddc0 refills only
        // below 5 as unsigned, so a negative stock stays; the SPK1 save tail keeps the full values
        d2k::GameWorld w;
        bool ok = w.load_mission(data_dir, "A1V1", gd, nullptr);
        bool rt = false, neg_kept = false;
        if (ok) {
            w.economy[0].starport_stock[9] = 300;
            w.economy[0].starport_stock[5] = -2;
            const char* td = std::getenv("TMPDIR");
            const std::string path = std::string(td ? td : ".") + "/d2k_stock32_selftest.sav";
            if (d2k::save_game(path, w)) {
                d2k::GameWorld w2;
                if (d2k::load_game(path, data_dir, gd, w2, nullptr))
                    rt = w2.economy[0].starport_stock[9] == 300 && w2.economy[0].starport_stock[5] == -2 &&
                         w2.compute_sync_crc32() == w.compute_sync_crc32();
            }
            std::remove(path.c_str());
            for (int t = 0; t < 4000; ++t) w.step(gd, nullptr);
            neg_kept = w.economy[0].starport_stock[5] == -2;
        }
        std::printf("  [Info] starport stock dword: save round trip=%d negative kept=%d\n", rt, neg_kept);
        check(ok && rt && neg_kept, "CSide +0x24358 starport stock: dword values survive save / load, 0x46ddc0 unsigned < 5");
    }
    {
        // 0x44dbd0.c:60-81: a unit of another side on the new footprint goes to the builder (0x46d2e0), its old
        // side counts it as lost; 0x4a5e80 counts harvesters in each refinery's +0x37 and leaves the count there
        d2k::GameWorld w;
        bool ok = w.load_mission(data_dir, "A1V1", gd, nullptr);
        bool taken = false, counted = false;
        if (ok) {
            w.mission.diplomacy[0][1] = w.mission.diplomacy[1][0] = 1;
            int ref = -1;
            for (size_t t = 0; t < gd.buildings.size(); ++t) if (gd.buildings[t].behavior == 4) { ref = static_cast<int>(t); break; }
            int tx = -1, ty = -1;
            for (int y = 2; y < w.mission.height - 6 && tx < 0; ++y)
                for (int x = 2; x < w.mission.width - 6 && tx < 0; ++x)
                    if (ref >= 0) {
                        bool free = true;
                        for (int k = 0; k < 16 && free; ++k) {
                            const uint32_t f = w.mission.at(x + (k & 3), y + (k >> 2)).oflags;
                            free = (f & 0x8000u) != 0 && (f & 0x7013f8u) == 0 && (f & 0x10u) == 0;
                        }
                        if (free) { tx = x; ty = y; }
                    }
            if (ref >= 0 && tx >= 0) {
                int ox = -1, oy = -1;   // an occupy square of the refinery
                for (int k = 0; k < 16 && ox < 0; ++k)
                    if ((gd.buildings[static_cast<size_t>(ref)].impassable_mask >> k) & 1u) { ox = tx + (k & 3); oy = ty + (k >> 2); }
                d2k::UnitEntity* v = w.spawn_unit(0, 9, ox, oy, gd);
                const int lost0 = w.side_casualties[0];
                const size_t nb = w.mission.buildings.size();
                if (v && w.place_building(1, ref, tx, ty, gd, nullptr, true) && w.mission.buildings.size() > nb) {
                    int ours = 0;
                    for (const auto& u : w.mission.units)
                        if (u.alive && u.type == 9 && u.bf_x == ox && u.bf_y == oy) ours += (u.side & 7u) == 1 ? 1 : -100;
                    taken = ours == 1 && w.side_casualties[0] == lost0 + 1;
                    // two harvesters of side 1 point at the new refinery: its +0x37 holds 2 after 0x4a5e80
                    const auto& rb = w.mission.buildings.back();
                    for (int k = 0; k < 2; ++k) {
                        d2k::UnitEntity* h = w.spawn_unit(1, gd.special_indices.unit_harvester, 3 + k, 3, gd);
                        if (h) h->ref58 = rb.obj_index;
                    }
                    const uint16_t pick = d2k::origair::orig_4a5e80_refinery(w, gd, 1);
                    int16_t c = -1;
                    for (const auto& b : w.mission.buildings) if (b.alive && b.obj_index == pick && (b.side & 7u) == 1) c = static_cast<int16_t>(b.fire_cooldown);
                    counted = pick != 0xffffu && c >= 0 && c <= 2;
                    const auto& rb2 = w.mission.buildings[nb];
                    counted = counted && rb2.fire_cooldown == 2;
                }
            }
        }
        std::printf("  [Info] footprint takeover=%d refinery +0x37 count=%d\n", taken, counted);
        check(ok && taken && counted, "0x44dbd0 footprint units change owner (old side +0x24a08), 0x4a5e80 counts in refinery +0x37");
    }
    {
        // 0x44ec50 SmoothSpice on a rectangle: thin squares get 0x4e0c18[neighbour mask], thick ones the noise
        // tiles, squares without spice and squares outside the rectangle keep their +0
        d2k::GameWorld w;
        bool ok = w.load_mission(data_dir, "A1V1", gd, nullptr);
        bool sm = false;
        if (ok) {
            auto& m = w.mission;
            const int cx = 20, cy = 20;
            for (int y = cy - 3; y <= cy + 3; ++y)
                for (int x = cx - 3; x <= cx + 3; ++x) { m.at(x, y).oflags &= 0xff8fffffu; m.at(x, y).tile_index = 7; }
            m.at(cx, cy).oflags |= 0x200000u;        // thin, left neighbour thin
            m.at(cx - 1, cy).oflags |= 0x100000u;
            m.at(cx + 1, cy).oflags |= 0x400000u;    // thick
            m.at(cx + 3, cy).oflags |= 0x200000u;    // outside the rectangle below
            m.smooth_spice(cx - 1, cy - 1, cx + 2, cy + 2);
            const uint16_t thick0 = m.at(cx + 1, cy).tile_index;
            sm = m.at(cx, cy).tile_index == d2k::kSpiceAutotileLut[0x08 | 0x10] &&
                 m.at(cx - 1, cy).tile_index == d2k::kSpiceAutotileLut[0x10] &&
                 (thick0 == 300 || thick0 == 301 || thick0 == 320 || thick0 == 321) &&
                 m.at(cx, cy - 1).tile_index == 7 && m.at(cx + 3, cy).tile_index == 7;
        }
        std::printf("  [Info] SmoothSpice rectangle: %d\n", sm);
        check(ok && sm, "0x44ec50 SmoothSpice: thin mask / thick noise on the rectangle, other squares keep +0");
    }
    {
        d2k::GameWorld w;
        d2k::SkirmishConfig cfg;
        cfg.map_code = "2PLAY1";
        cfg.player_house = 0;
        cfg.start_cash = 5000;
        cfg.unit_count = 0;   // 2PLAY1 flag near the bottom edge: 5+ TECHPOS units end next to the MCV
        cfg.num_ai = 1;
        bool ok = w.load_skirmish(data_dir, cfg, gd, nullptr);
        std::string tag;
        bool ok2 = false;
        if (ok) run_world(w, "2PLAY1", ok2, tag);
        // save -> load round trip keeps oflags and registries (v7 tail)
        bool rt = false;
        if (ok) {
            const char* td = std::getenv("TMPDIR");
            const std::string path = std::string(td ? td : ".") + "/d2k_oflags_selftest.sav";
            if (d2k::save_game(path, w)) {
                d2k::GameWorld w2;
                if (d2k::load_game(path, data_dir, gd, w2, nullptr)) {
                    rt = w2.mission.tiles.size() == w.mission.tiles.size() &&
                         w2.orig_unit_regs.size() == w.orig_unit_regs.size() &&
                         w2.orig_bldg_regs.size() == w.orig_bldg_regs.size();
                    for (size_t i = 0; rt && i < w.mission.tiles.size(); ++i) rt = w2.mission.tiles[i].oflags == w.mission.tiles[i].oflags;
                    if (!rt) std::printf("  [Info] oflags save/load: mismatch after load\n");
                } else {
                    std::printf("  [Info] oflags save/load: load_game failed\n");
                }
                std::remove(path.c_str());
            } else {
                std::printf("  [Info] oflags save/load: save_game failed (sandbox?)\n");
            }
        }
        check(ok && ok2, "oflags vs occupied_building/unit blockFrom+blockTo/side/wall/ramp/TILEATR: skirmish 2PLAY1, place+kill+400 ticks");
        check(rt, "oflags + orig_map registries survive save/load (v7 tail) unchanged");
    }
}

}  // namespace d2k_selftest
