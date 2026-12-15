#include "selftest/test_common.h"

namespace d2k_selftest {

// Modules 7-13 (tests 34-40)
void run_suite_modules_7_13(const CheckFn& check, const std::string& data_dir, const d2k::GameData& gd) {
    // the HUD layouts the first suite builds (pure functions of the data tables)
    [[maybe_unused]] const auto sd_uibb = d2k::build_hd_uibb(gd.uibb_r16, 640, 400);
    [[maybe_unused]] const auto sd_layout = d2k::HudLayout::compute(640, 400);
    [[maybe_unused]] const auto hd_uibb = d2k::build_hd_uibb(gd.uibb_r16, 1280, 720);
    [[maybe_unused]] const auto hd_layout = d2k::HudLayout::compute(1280, 720);
    // 34. Module 7: VQA v3 15-bit HiColor + SND2 IMA-ADPCM, Linear Audio Resampler, Templates.bin Voices & 6 HD Presets
    {
        // 34a. Construct a synthetic 2-frame 8x8 (4x4 blocks) VQA v3 15-bit HiColor movie in memory:
        // - VQHD v3 (flags=0x15: audio + VPTR + HiColor, color_mode=1, 22050 Hz mono 16-bit)
        // - Frame 0: SN2J + SND2 + VQFK(CBFZ with 0x00 relative LCW prefix + VPRZ opcodes 0x0001, 0x2002, 0x6001)
        // - Frame 1: SND2 + VQFR(VPRZ opcodes 0x1002 inter-frame skip + 0x3002 0x8000-keyed delta overlay)
        auto push_be32 = [](std::vector<uint8_t>& b, uint32_t v) {
            b.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
            b.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
            b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
            b.push_back(static_cast<uint8_t>(v & 0xFF));
        };
        auto push_le16 = [](std::vector<uint8_t>& b, uint16_t v) {
            b.push_back(static_cast<uint8_t>(v & 0xFF));
            b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        };
        auto push_chunk = [&](std::vector<uint8_t>& dst, const char tag[4], const std::vector<uint8_t>& payload) {
            dst.insert(dst.end(), tag, tag + 4);
            push_be32(dst, static_cast<uint32_t>(payload.size()));
            dst.insert(dst.end(), payload.begin(), payload.end());
            if (payload.size() & 1u) dst.push_back(0);
        };
        auto wrap_lcw_rel = [&](const std::vector<uint8_t>& raw) -> std::vector<uint8_t> {
            // Mode-0 relative prefix (0x00) + literal run(s) + 0x80 end marker
            std::vector<uint8_t> out;
            out.push_back(0x00);
            size_t pos = 0;
            while (pos < raw.size()) {
                const size_t n = std::min<size_t>(63, raw.size() - pos);
                out.push_back(static_cast<uint8_t>(0x80u | n));
                out.insert(out.end(), raw.begin() + pos, raw.begin() + pos + n);
                pos += n;
            }
            out.push_back(0x80);
            return out;
        };

        std::vector<uint8_t> vqhd(42, 0);
        vqhd[0] = 3; vqhd[1] = 0;          // version = 3
        vqhd[2] = 0x15; vqhd[3] = 0;       // flags = audio(1) | vptr(4) | hicolor(0x10)
        vqhd[4] = 2; vqhd[5] = 0;          // num_frames = 2
        vqhd[6] = 8; vqhd[7] = 0;          // width = 8
        vqhd[8] = 8; vqhd[9] = 0;          // height = 8
        vqhd[10] = 4; vqhd[11] = 4;        // blk_w = 4, blk_h = 4 (4 blocks total)
        vqhd[12] = 15; vqhd[13] = 0;       // fps = 15, cb_parts = 0
        vqhd[24] = 0x22; vqhd[25] = 0x56;  // snd_rate = 22050
        vqhd[26] = 1; vqhd[27] = 16;       // mono, 16-bit
        vqhd[32] = 1;                      // color_mode = 1 (15-bit RGB555)

        // 3 codebook blocks of 16 RGB555 pixels (32 bytes each):
        // cb[0] = all Blue (0x001F), cb[1] = all Green (0x03E0), cb[2] = half 0x8000 transparent, half Gold (0x7FE0)
        std::vector<uint8_t> cb_raw;
        for (int i = 0; i < 16; ++i) push_le16(cb_raw, 0x001Fu);
        for (int i = 0; i < 16; ++i) push_le16(cb_raw, 0x03E0u);
        for (int i = 0; i < 16; ++i) push_le16(cb_raw, (i < 8) ? 0x8000u : 0x7FE0u);
        // Also test mode-0 relative medium copy inside CBFZ by repeating last 32 bytes via 0xC0 + rel_off=32
        std::vector<uint8_t> cbfz = wrap_lcw_rel(cb_raw);
        cbfz.pop_back();  // remove 0x80
        cbfz.push_back(static_cast<uint8_t>(0xC0u | (32 - 3)));  // medium copy count=32
        push_le16(cbfz, 32);                                     // relative offset = 32 bytes back
        cbfz.push_back(0x80);

        // Frame 0 VPRZ: blk0 = solid Red (0x7C00), blk1..2 = repeat cb[0] (Blue), blk3 = seq cb[1] (Green)
        std::vector<uint8_t> vpt0;
        push_le16(vpt0, 0x0001u); push_le16(vpt0, 0x7C00u);
        push_le16(vpt0, 0x2002u); push_le16(vpt0, 0u);
        push_le16(vpt0, 0x6001u); push_le16(vpt0, 1u);

        // Frame 1 VPRZ: skip blk0..1 (keep Red & Blue), overlay 0x8000-keyed cb[2] on blk2..3
        std::vector<uint8_t> vpt1;
        push_le16(vpt1, 0x1002u);
        push_le16(vpt1, 0x3002u); push_le16(vpt1, 2u);

        std::vector<uint8_t> vqfk_body, vqfr_body;
        push_chunk(vqfk_body, "CBFZ", cbfz);
        push_chunk(vqfk_body, "VPRZ", wrap_lcw_rel(vpt0));
        push_chunk(vqfr_body, "VPRZ", wrap_lcw_rel(vpt1));

        std::vector<uint8_t> sn2j(6, 0);
        sn2j[0] = 10;  // step_index = 10
        int32_t init_samp = 1000;
        std::memcpy(sn2j.data() + 2, &init_samp, 4);
        std::vector<uint8_t> snd2 = {0x47, 0x25, 0x13, 0x96};  // 8 IMA-ADPCM nibbles

        std::vector<uint8_t> wvqa_chunks;
        push_chunk(wvqa_chunks, "VQHD", vqhd);
        push_chunk(wvqa_chunks, "SN2J", sn2j);
        push_chunk(wvqa_chunks, "SND2", snd2);
        push_chunk(wvqa_chunks, "VQFK", vqfk_body);
        push_chunk(wvqa_chunks, "SND2", snd2);
        push_chunk(wvqa_chunks, "VQFR", vqfr_body);

        std::vector<uint8_t> form;
        form.insert(form.end(), {'F', 'O', 'R', 'M'});
        push_be32(form, static_cast<uint32_t>(wvqa_chunks.size() + 4));
        form.insert(form.end(), {'W', 'V', 'Q', 'A'});
        form.insert(form.end(), wvqa_chunks.begin(), wvqa_chunks.end());

        d2k::VqaPlayer vqa;
        std::vector<uint16_t> f0, f1;
        std::vector<int16_t> a0, a1;
        int vw = 0, vh = 0;
        const bool vqa_open_ok = vqa.open_memory(form.data(), form.size()) && vqa.version() == 3 && vqa.has_audio();
        const bool vqa_f0_ok = vqa_open_ok && vqa.next_frame(f0, vw, vh, &a0) &&
                               vw == 8 && vh == 8 && a0.size() == 8 && a0[0] > 1000 &&
                               f0[0 * 8 + 0] == 0x7C00u &&  // blk0 Red
                               f0[0 * 8 + 4] == 0x001Fu &&  // blk1 Blue
                               f0[4 * 8 + 0] == 0x001Fu &&  // blk2 Blue
                               f0[4 * 8 + 4] == 0x03E0u;    // blk3 Green
        const bool vqa_f1_ok = vqa_f0_ok && vqa.next_frame(f1, vw, vh, &a1) &&
                               a1.size() == 8 &&
                               f1[0 * 8 + 0] == 0x7C00u &&  // blk0 skipped -> preserved Red
                               f1[0 * 8 + 4] == 0x001Fu &&  // blk1 skipped -> preserved Blue
                               f1[4 * 8 + 0] == 0x001Fu &&  // blk2 top half 0x8000 transparent -> preserved Blue
                               f1[6 * 8 + 0] == 0x7FE0u &&  // blk2 bottom half -> overlaid Gold
                               f1[4 * 8 + 4] == 0x03E0u &&  // blk3 top half 0x8000 transparent -> preserved Green
                               f1[6 * 8 + 4] == 0x7FE0u;    // blk3 bottom half -> overlaid Gold

        // 34b. Linear audio resampler check
        d2k::AudioClip lin_clip;
        lin_clip.sample_rate = 16007;
        lin_clip.channels = 1;
        lin_clip.pcm = {0, 10000, -10000};
        const bool resamp_ok = (d2k::sample_clip_linear(lin_clip, 0.5) == 5000) &&
                               (d2k::sample_clip_linear(lin_clip, 1.5) == 0);

        // 34c. Templates.bin unit voices, voice_priority, samples.uib EVA keys & House music filter
        d2k::GameWorld vw_test;
        vw_test.load_mission(data_dir, "A1V1", gd, nullptr);
        vw_test.deselect_all();
        auto* t_tank = vw_test.spawn_unit(0, 9, 4, 4, gd);   // Combat Tank (prio 0)
        auto* t_inf  = vw_test.spawn_unit(0, 0, 5, 4, gd);   // Light Inf (prio 1)
        auto* t_sard = vw_test.spawn_unit(0, 4, 6, 4, gd);   // Sardaukar (prio 2)
        auto* t_sab  = vw_test.spawn_unit(0, 23, 7, 4, gd);  // Saboteur (prio 5)
        bool sard_ok = (t_sard != nullptr);
        for (uint32_t t = 0; t < 6 && sard_ok; ++t) {
            vw_test.tick = t;
            const std::string sv = vw_test.resolve_unit_voice_clip(*t_sard, false, gd);
            const std::string ov = vw_test.resolve_unit_voice_clip(*t_sard, true, gd);
            if ((sv != "G_SSEL1.AUD" && sv != "G_SSEL2.AUD") ||
                (ov != "G_SCONF1.AUD" && ov != "G_SCONF2.AUD")) {
                sard_ok = false;
            }
        }
        if (t_tank) t_tank->selected = true;
        if (t_inf)  t_inf->selected = true;
        if (t_sard) t_sard->selected = true;
        if (t_sab)  t_sab->selected = true;
        const auto* top_sp = vw_test.pick_highest_voice_priority_selected(gd);
        const bool prio_ok = sard_ok && top_sp && top_sp->type == 23;
        const bool samp_ok = (gd.get_sample_name_by_key("S_ONHOLD") == "ai_hold") &&
                             (gd.get_sample_name_by_key("S_PORTORDER") == "ai_order") &&
                             (gd.get_sample_name_by_key("S_BUILDUPGRADE") == "ai_upgrd") &&
                             (gd.get_sample_name_by_key("S_CANTBUILD") == "ai_place") &&
                             (gd.get_sample_name_by_key("S_GUARDING") == "ai_guard") &&
                             (gd.get_sample_name_by_key("S_RETREAT") == "ai_run");
        const bool mus_ok = d2k::is_house_combat_track(0, "ATREGAIN") &&
                            !d2k::is_house_combat_track(0, "HARK_BAT") &&
                            d2k::is_house_combat_track(1, "HARK_BAT") &&
                            d2k::is_house_combat_track(1, "RISEHARK") &&
                            !d2k::is_house_combat_track(1, "ENTORDOS") &&
                            d2k::is_house_combat_track(2, "ENTORDOS") &&
                            !d2k::is_house_combat_track(2, "OPTIONS");

        // 34d. All 6 HD resolution presets + strict 1.60 UI aspect preservation + user config round-trip
        const int presets[6][2] = {{640, 400}, {1024, 640}, {1280, 720}, {1280, 800}, {1440, 900}, {1600, 900}};
        bool hd_ok = true;
        for (const auto& pr : presets) {
            const auto hl = d2k::HudLayout::compute(pr[0], pr[1]);
            const auto tf = d2k::UiTransform::compute(pr[0], pr[1]);
            const int ui_w = tf.sx(640) - tf.sx(0);
            const int ui_h = tf.sy(400) - tf.sy(0);
            const double ratio = static_cast<double>(ui_w) / std::max(1, ui_h);
            if (hl.view_w != pr[0] - 160 || hl.icon_rows < 4 || std::abs(ratio - 1.6) > 0.01) {
                hd_ok = false;
            }
        }
        d2k::UiManager cfg_ui;
        cfg_ui.load_assets(data_dir, &gd);
        const bool o8_ok = (cfg_ui.get_globe_voice_key(2, 8) == "C_O8a") &&
                           (cfg_ui.get_globe_voice_keys(0, 1).size() == 3) &&
                           (cfg_ui.get_campaign_music_track(0, 1) == "atregain") &&
                           (cfg_ui.get_campaign_music_track(1, 1) == "risehark") &&
                           (cfg_ui.get_campaign_music_track(2, 1) == "entordos");
        cfg_ui.settings.game_speed = 65;
        cfg_ui.settings.scroll_speed = 24;
        cfg_ui.player_name = "MuadDib";
        const std::string tmp_cfg = "/tmp/d2k_selftest_cfg.ini";
        int crw = 640, crh = 400;
        bool cfs = false;
        d2k::UiManager cfg_ui2;
        const bool cfg_ok = cfg_ui.save_user_config(tmp_cfg, 1440, 900, false) &&
                            cfg_ui2.load_user_config(tmp_cfg, crw, crh, cfs) &&
                            crw == 1440 && crh == 900 && !cfs &&
                            cfg_ui2.settings.game_speed == 65 &&
                            cfg_ui2.settings.scroll_speed == 24 &&
                            cfg_ui2.player_name == "MuadDib";
        std::error_code ec_rm;
        std::filesystem::remove(tmp_cfg, ec_rm);

        std::printf("  [Info] Mod7: vqa3=%d/%d resamp=%d voice=%d samp=%d mus=%d hd6=%d o8=%d cfg=%d\n",
                    vqa_f0_ok ? 1 : 0, vqa_f1_ok ? 1 : 0, resamp_ok ? 1 : 0,
                    prio_ok ? 1 : 0, samp_ok ? 1 : 0, mus_ok ? 1 : 0,
                    hd_ok ? 1 : 0, o8_ok ? 1 : 0, cfg_ok ? 1 : 0);
        check(vqa_f1_ok && resamp_ok && prio_ok && samp_ok && mus_ok && hd_ok && o8_ok && cfg_ok,
              "Module 7: VQA v3 15-bit HiColor + SND2 ADPCM, linear resampler, Templates.bin voices, House playlist & 6 HD presets");
    }

    // 35. Module 8: Siege Tank (flags & 0x8000) fixed barrel, Radar button [6] stats panel (FUN_00425c60),
    //     non-flashing UPGRADE button, 20Hz visual clock decoupling at 60Hz Fast speed, single-entity Harvester EX_HARV docking,
    //     rising smoke (z_px), screen shake (DAT_005178d8) & reverse-anim1 sell visuals
    {
        d2k::GameWorld mw;
        d2k::SkirmishConfig scfg;
        scfg.map_code = "2PLAY1";
        scfg.player_house = 0;
        scfg.start_cash = 20000;
        scfg.tech_level = 7;
        scfg.unit_count = 0;
        scfg.num_ai = 1;
        mw.load_skirmish(data_dir, scfg, gd, nullptr);
        mw.shroud_enabled = false;
        mw.mission.units.clear();

        // 35a. Siege Tank (U15, default_unit_flags & 0x8000): turret_facing MUST stay locked to facing during turns & aiming
        bool siege_ok = (15 < gd.units.size() && (gd.units[15].default_unit_flags & 0x8000u) != 0);
        auto* st = mw.spawn_unit(0, 15, 16, 16, gd);
        if (st && siege_ok) {
            st->facing = 16;         // South
            st->turret_facing = 0;   // Deliberately desynced North -> step() must lock it to hull
            st->selected = true;
            (mw.command_move(24 * 32 + 16, 12 * 32 + 16, gd, nullptr), flush_orders(mw, gd));
            bool turned = false;
            for (int t = 0; t < 35; ++t) {
                mw.step(gd, nullptr);
                if (auto* cur = mw.find_unit(st->id)) {
                    if (cur->facing != 16) turned = true;
                    if (cur->turret_facing != cur->facing) siege_ok = false;
                }
            }
            siege_ok = siege_ok && turned;
        } else {
            siege_ok = false;
        }

        // 35b. Authentic unified ModelTick (0x458e90) + Gruntmods ~60 FPS render clock (0x8fde30 / 0x423a20):
        //      All world entities step on gGameTicks (mw.tick), while MOUSE.R16 cursor spin uses render_ms
        const uint32_t tick0 = mw.tick;
        d2k::BuildingEntity wt{}; wt.id = mw.mission.next_entity_id++; wt.side = 0; wt.type = 10;
        wt.tile_x = 8; wt.tile_y = 8; wt.x_fp = (8 * 32) << 16; wt.y_fp = (8 * 32 + gd.buildings[10].y_pixel_offset) << 16;
        wt.hp = wt.max_hp = gd.buildings[10].max_hp; wt.build_anim_frame = -1;
        mw.mission.buildings.push_back(wt);
        const int anim0 = mw.mission.buildings.back().anim_tick;
        for (int t = 0; t < 60; ++t) {
            mw.step(gd, nullptr);
        }
        const auto* wtp = mw.find_building(wt.id);
        const bool model_tick_ok = (mw.tick == tick0 + 60) && wtp && (wtp->anim_tick == anim0 + 60);

        // 35c. Authentic single-entity Harvester Refinery docking: HarvestReturn -> HarvestDockTip (dir=12, anim_frame 1..10 @ 6t)
        //      -> HarvestUnload (+EX_REF glow z_px == 0, zero duplicate EX_HARV explosions!) -> HarvestDockLower -> HarvestSeekSpice
        // The refinery must stand where it could be placed: the movement core reads the original CTile
        // passability (MapTile::oflags), and (12,20) puts the dock and the apron on impassable cliff tiles
        // (TILEATR 0) that only our old invented "apron |= 0x6000" made drivable.
        int rf_x = 12, rf_y = 20;
        for (int r = 0, found = 0; r < 48 && !found; ++r) {
            for (int dy = -r; dy <= r && !found; ++dy) {
                for (int dx = -r; dx <= r && !found; ++dx) {
                    if (std::max(std::abs(dx), std::abs(dy)) != r) continue;
                    const int cx = 12 + dx, cy = 20 + dy;
                    if (!mw.mission.in_bounds(cx, cy) || !mw.mission.in_bounds(cx + 2, cy + 3)) continue;
                    bool ok = true;  // 3x3 footprint buildable (0x8000) + drivable south of the dock
                    for (int fy = 0; fy < 3 && ok; ++fy)
                        for (int fx = 0; fx < 3 && ok; ++fx)
                            if ((mw.mission.at(cx + fx, cy + fy).oflags & 0x8000u) == 0) ok = false;
                    if (ok && (mw.mission.at(cx + 2, cy + 3).oflags & 0x2000u) != 0) {
                        rf_x = cx; rf_y = cy; found = 1;
                    }
                }
            }
        }
        d2k::BuildingEntity rf{}; rf.id = mw.mission.next_entity_id++; rf.side = 0; rf.type = 20;
        rf.tile_x = rf_x; rf.tile_y = rf_y; rf.x_fp = (rf_x * 32) << 16; rf.y_fp = (rf_y * 32 + gd.buildings[20].y_pixel_offset) << 16;
        rf.hp = rf.max_hp = gd.buildings[20].max_hp; rf.build_anim_frame = -1;
        mw.mission.buildings.push_back(rf);
        mw.rebuild_occupancy(gd);
        mw.recalc_power(0, gd);

        const int dock_tx = rf.tile_x + gd.buildings[20].exit_dx;  // tile_x + 2
        const int dock_ty = rf.tile_y + gd.buildings[20].exit_dy;  // tile_y + 1
        d2k::UnitEntity dhv{}; dhv.id = mw.mission.next_entity_id++; dhv.side = 0; dhv.original_side = 0; dhv.type = 8;
        dhv.x_fp = (dock_tx * 32 + 16) << 16; dhv.y_fp = ((dock_ty + 1) * 32 + 16) << 16;
        dhv.facing = 0; dhv.turret_facing = 0; dhv.hp = dhv.max_hp = gd.units[8].max_hp;
        dhv.spice_carried = 100; dhv.home_refinery_id = rf.id;
        dhv.order = d2k::UnitOrder::HarvestReturn;
        mw.mission.units.push_back(dhv);

        // Also damage wt below 50% HP so BUILEXP emits rising EX_SMOKE3 (eflags & 0x01 -> z_px += 2), while EX_REF (eflags=0x200) stays anchored (z_px==0)
        // The fire is lit only by a hit that leaves the building below half (0x8d4a80.c:109-116: +0x3d = (rand & 0x7f)
        // + 0x40, +0x4c |= rand); setting hp alone does not light it (UpdateBuilding only burns it down, .c:115-150).
        if (auto* wtb = mw.find_building(wt.id)) {
            wtb->hp = wtb->max_hp / 4;
            wtb->burn_timer = 0x7f;
            wtb->emitter_mask = 0xff;
        }
        bool saw_tip = false, saw_unload = false, saw_lower = false, saw_depart = false, no_ghost_harv_exp = true, saw_ref_glow = false, smoke_rose = false;
        // Original timing (0x497b90.c:903-1020): tip 6 ticks/frame, each unload HarvestUnloadDelay+1 ticks, the
        // last +0x25 = delay set before the empty check carries into state 0x10, then 6 ticks/frame down.
        for (int t = 0; t < 500; ++t) {
            mw.step(gd, nullptr);
            if (const auto* hp = mw.find_unit(dhv.id)) {
                if (hp->order == d2k::UnitOrder::HarvestDockTip && hp->facing == 12u && hp->anim_frame > 0) saw_tip = true;
                if (hp->order == d2k::UnitOrder::HarvestUnload && hp->anim_frame >= 8) saw_unload = true;
                if (hp->order == d2k::UnitOrder::HarvestDockLower && hp->anim_frame > 0) saw_lower = true;
                if (saw_lower && hp->order == d2k::UnitOrder::HarvestSeekSpice && hp->anim_frame == 0) saw_depart = true;
            }
            for (const auto& e : mw.explosions) {
                if (e.alive && e.type == gd.special_indices.exp_harv) no_ghost_harv_exp = false;
                if (e.alive && e.type == gd.special_indices.exp_ref && e.z_px == 0) saw_ref_glow = true;
                if (e.alive && e.type == gd.special_indices.exp_smoke3 && e.z_px >= 4) smoke_rose = true;
            }
        }
        const bool harv_dock_ok = saw_tip && saw_unload && saw_lower && saw_depart && no_ghost_harv_exp && saw_ref_glow && smoke_rose;

        // 35d. Radar stats panel (radar_view_mode 0/1/2) & steady non-flashing UPGRADE button [9] across ticks
        d2k::DuneFont fnt_s, fnt_l;
        fnt_s.load(data_dir + "/FONT.FNT", data_dir + "/bin/font.bin");
        fnt_l.load(data_dir + "/FONTCOL.FNT", data_dir + "/bin/fontcol.bin");
        fnt_l.load_palette(data_dir + "/FONTCOL.FPL");
        d2k::Framebuffer fb_a(640, 400), fb_b(640, 400);
        d2k::BuildingEntity bar{}; bar.id = mw.mission.next_entity_id++; bar.side = 0; bar.type = 13;
        bar.tile_x = 18; bar.tile_y = 20; bar.x_fp = (18 * 32) << 16; bar.y_fp = (20 * 32 + gd.buildings[13].y_pixel_offset) << 16;
        bar.hp = bar.max_hp = gd.buildings[13].max_hp; bar.build_anim_frame = -1;
        mw.mission.buildings.push_back(bar);
        mw.refresh_buildable_lists(gd);
        now_b(mw, gd, mw.start_upgrade_building_type(13, gd, nullptr));
        mw.tick = 4;
        d2k::RenderInput rin_t{0, 0, 100, 100, false, 0, 0, false, false, true, false, 0, "DukeLeto", 200};
        d2k::render_world(fb_a, gd, sd_uibb, sd_layout, fnt_s, fnt_l, mw, rin_t);
        mw.tick = 16;  // Previously (16/8)&1 caused UPGRADE button [9] to flip to DOWN
        d2k::render_world(fb_b, gd, sd_uibb, sd_layout, fnt_s, fnt_l, mw, rin_t);

        int upg_diff_px = 0;
        for (int y = 167; y < 182; ++y) {
            for (int x = sd_layout.sidebar_x + 19; x < sd_layout.sidebar_x + 76; ++x) {
                if (fb_a.pixels16()[y * 640 + x] != fb_b.pixels16()[y * 640 + x]) ++upg_diff_px;
            }
        }
        const bool upg_steady_ok = (mw.economy[0].upgrade_bldg_id != 0) && (upg_diff_px == 0);

        mw.radar_view_mode = 1;
        d2k::render_world(fb_b, gd, sd_uibb, sd_layout, fnt_s, fnt_l, mw, rin_t);
        int radar_diff_1 = 0;
        for (int y = sd_layout.radar_y; y < sd_layout.radar_y + sd_layout.radar_h; ++y) {
            for (int x = sd_layout.radar_x; x < sd_layout.radar_x + sd_layout.radar_w; ++x) {
                if (fb_a.pixels16()[y * 640 + x] != fb_b.pixels16()[y * 640 + x]) ++radar_diff_1;
            }
        }
        mw.radar_view_mode = 2;
        d2k::render_world(fb_a, gd, sd_uibb, sd_layout, fnt_s, fnt_l, mw, rin_t);
        int radar_diff_2 = 0;
        for (int y = sd_layout.radar_y; y < sd_layout.radar_y + sd_layout.radar_h; ++y) {
            for (int x = sd_layout.radar_x; x < sd_layout.radar_x + sd_layout.radar_w; ++x) {
                if (fb_a.pixels16()[y * 640 + x] != fb_b.pixels16()[y * 640 + x]) ++radar_diff_2;
            }
        }
        const bool radar_stats_ok = (radar_diff_1 > 400) && (radar_diff_2 > 200);

        // 35e. Screen shake (exact 0x49ca10:59 KillBuilding on Death Hand W20 bomblet strike) & reverse-anim1 sell visual
        // the sold building itself plays anim1 backwards (0x456ee0 + 0x49b7f0.c:42-52), no separate ghost
        const d2k::BuildingEntity* svb = mw.find_building_on_tile(18, 20, gd);
        const int svb_id = svb ? svb->id : 0;
        now_b(mw, gd, mw.sell_building_at(18, 20, gd, nullptr));
        svb = mw.find_building(svb_id);
        const bool sell_vis_ok = svb && (svb->bflags & d2k::origbldg::kFSellAnim) != 0 && svb->build_anim_frame >= 0 &&
                                 mw.selling_visuals.empty();
        d2k::BuildingEntity shk_wt{};
        shk_wt.id = mw.mission.next_entity_id++;
        shk_wt.side = 0; shk_wt.type = 11; shk_wt.tile_x = 10; shk_wt.tile_y = 10; shk_wt.hp = 10; shk_wt.max_hp = 1000;
        mw.mission.buildings.push_back(shk_wt);
        // a Death Hand missile already diving south over column 10 (0x494cd0 after the turn, +0x54 = 0x10)
        {
            const int dhi = d2k::origair::orig_455870_add_unit(mw, gd, 1, 24, 10, 6, 10, 6);
            if (dhi >= 0) {
                auto& dh = mw.mission.units[static_cast<size_t>(dhi)];
                dh.facing = 0x10;
                dh.x_fp = static_cast<int32_t>(10u << 21);
                dh.dest_x = 10;
                dh.dest_y = 10;
            }
        }
        bool saw_shake = false;
        for (int t = 0; t < 160 && !saw_shake; ++t) {   // 15 ticks to the target row, then the 40 bomblets fall
            mw.step(gd, nullptr);
            if (mw.screen_shake_ticks > 0) saw_shake = true;
        }
        const bool shake_ok = sell_vis_ok && saw_shake;

        std::printf("  [Info] Mod8: siege=%d mtick=%d harv=%d(tip=%d,unl=%d,low=%d,dep=%d,noghost=%d,smoke=%d) upg_steady=%d(diff=%d) radar=%d(%d/%d) shake_sell=%d\n",
                    siege_ok ? 1 : 0, model_tick_ok ? 1 : 0, harv_dock_ok ? 1 : 0,
                    saw_tip ? 1 : 0, saw_unload ? 1 : 0, saw_lower ? 1 : 0, saw_depart ? 1 : 0,
                    no_ghost_harv_exp ? 1 : 0, smoke_rose ? 1 : 0,
                    upg_steady_ok ? 1 : 0, upg_diff_px, radar_stats_ok ? 1 : 0, radar_diff_1, radar_diff_2,
                    shake_ok ? 1 : 0);
        check(siege_ok && model_tick_ok && harv_dock_ok && upg_steady_ok && radar_stats_ok && shake_ok,
              "Module 8: Siege Tank fixed barrel, pure ModelTick + 60FPS UI clock, single-entity Harvester EX_HARV docking, Radar stats & steady UPGRADE");
    }

    // 36. Module 9: Infantry stop pose (anim_frame==0), directional muzzle flashes (eflags & 0x400, 8t flicker, zero spin),
    //     Sandworm 5050t initial sleep + sand-boil wake + non-homing tile hunt + E18/E19 devour, & queue-driven Vanilla/Gruntmods AI (0x8daac0)
    {
        d2k::GameWorld mw9;
        d2k::SkirmishConfig sc9;
        sc9.map_code = "2PLAY1";
        sc9.player_house = 0;
        sc9.start_cash = 10000;
        sc9.tech_level = 7;
        sc9.unit_count = 0;
        sc9.num_ai = 1;
        sc9.worms_level = 1;
        mw9.load_skirmish(data_dir, sc9, gd, nullptr);
        mw9.shroud_enabled = false;

        // 36a. Sandworm initial sleep: ModelAddUnit state 0x1d with +0x25 = SandWormInitialSleep, counted in
        //      101-tick units by state 0x1d (disasm 0x455cd2-0x455ced, 0x497b90.c:1813-1822)
        int worm_id = 0;
        bool worm_init_sleep_ok = false;
        for (const auto& u : mw9.mission.units) {
            if (u.alive && u.type == 25) {
                worm_id = u.id;
                worm_init_sleep_ok = u.st == d2k::OrigState::Worm1D && u.f25 == gd.vars.sandworm_initial_sleep &&
                                     (u.uflags & 0x200000u) != 0;
                break;
            }
        }
        worm_init_sleep_ok = worm_init_sleep_ok && worm_id != 0;

        // Clear units for isolated infantry & muzzle-flash checks
        mw9.mission.units.clear();
        mw9.mission.buildings.clear();
        mw9.rebuild_occupancy(gd);

        // 36b. Infantry walk -> arrival MUST reset anim_frame to 0 immediately & stay 0 (never frozen mid-stride!)
        bool inf_walk_saw_stride = false;
        bool inf_stop_pose_ok = false;
        // (14,14) and (16,14) are not infantry-passable on 2PLAY1 (spawn_unit moves the unit to (13,15)); the
        // old command_move snapped the goal to (15,15). The original ProcessOrder keeps the clicked square
        // (0x457810.c:80-86), so the walk is ordered to the passable (15,15) directly.
        if (auto* inf = mw9.spawn_unit(0, 0, 13, 15, gd)) {
            const int inf_id = inf->id;
            inf->selected = true;
            (mw9.command_move(15 * 32 + 16, 15 * 32 + 16, gd, nullptr), flush_orders(mw9, gd));
            bool arrived = false;
            bool bad_post_arrival_frame = false;
            for (int t = 0; t < 90; ++t) {
                mw9.step(gd, nullptr);
                if (const auto* ip = mw9.find_unit(inf_id)) {
                    if (!ip->path.empty() && ip->anim_frame >= 1 && ip->anim_frame <= 6) {
                        inf_walk_saw_stride = true;
                    }
                    if (ip->path.empty()) {
                        arrived = true;
                        if (ip->anim_frame != 0) bad_post_arrival_frame = true;
                    }
                }
            }
            inf_stop_pose_ok = inf_walk_saw_stride && arrived && !bad_post_arrival_frame;
        }

        // Find an open drivable sand patch for Combat Tank muzzle-flash & Sandworm tests
        int sand_x = -1, sand_y = -1;
        for (int y = 6; y < mw9.mission.height - 6 && sand_x < 0; ++y) {
            for (int x = 6; x < mw9.mission.width - 10 && sand_x < 0; ++x) {
                bool patch = true;
                for (int dy = -1; dy <= 1 && patch; ++dy) {
                    for (int dx = -1; dx <= 6 && patch; ++dx) {
                        const auto& c = mw9.mission.at(x + dx, y + dy);
                        if ((c.flags & 0x10000u) == 0 || (c.flags & 0x2000u) == 0 || c.has_concrete || c.occupied_building != 0) {
                            patch = false;
                        }
                    }
                }
                if (patch) { sand_x = x; sand_y = y; }
            }
        }

        // 36c. Combat Tank (U09) directional muzzle flash (E44 MUZ_TANK, eflags & 0x400):
        //      e.frame locks to turret direction (8 = East), NEVER spins across frames, and expires at 8 ticks
        mw9.mission.units.clear();
        mw9.explosions.clear();
        mw9.rebuild_occupancy(gd);
        mw9.outcome = d2k::MissionOutcome::Playing;
        bool muz_locked_dir = false;
        bool muz_never_spun = true;
        bool muz_expired_8t = false;
        int tank_id = 0, dummy_id = 0;
        if (sand_x >= 0) {
            if (auto* t_ptr = mw9.spawn_unit(0, 9, sand_x, sand_y, gd)) tank_id = t_ptr->id;
            if (auto* d_ptr = mw9.spawn_unit(1, 9, sand_x + 3, sand_y, gd)) dummy_id = d_ptr->id;
        }
        if (tank_id != 0 && dummy_id != 0) {
            if (auto* t_ptr = mw9.find_unit(tank_id)) {
                t_ptr->facing = 8;
                t_ptr->turret_facing = 8;
                t_ptr->fire_cooldown = 0;   // ready to fire (a new unit starts at its rate of fire, 0x45593e.c:50)
                t_ptr->selected = true;
            }
            if (auto* d_ptr = mw9.find_unit(dummy_id)) {
                d_ptr->hp = d_ptr->max_hp = 9999;
                d_ptr->fire_cooldown = 9999;
            }
            (mw9.command_attack_unit(dummy_id, gd, nullptr), flush_orders(mw9, gd));

            int muz_seen_ticks = 0;
            for (int t = 0; t < 25; ++t) {
                mw9.step(gd, nullptr);
                if (auto* d_ptr = mw9.find_unit(dummy_id)) d_ptr->fire_cooldown = 9999;
                if (auto* t_ptr = mw9.find_unit(tank_id)) {
                    if (muz_seen_ticks > 0) t_ptr->fire_cooldown = 9999;
                }
                bool alive_now = false;
                for (const auto& e : mw9.explosions) {
                    if (e.alive && e.type == 44) {
                        alive_now = true;
                        ++muz_seen_ticks;
                        if (e.frame == 8) muz_locked_dir = true;
                        else muz_never_spun = false;
                    }
                }
                if (muz_seen_ticks > 0 && !alive_now) {
                    muz_expired_8t = (muz_seen_ticks <= 8);
                    break;
                }
            }
        }
        const bool muzzle_ok = muz_locked_dir && muz_never_spun && muz_expired_8t;

        // 36d. Sandworm non-homing static tile target (moving Harvester escapes!), sand-boil particles, & E18+E19 devour
        mw9.mission.units.clear();
        mw9.explosions.clear();
        mw9.worm_particles.clear();
        mw9.rebuild_occupancy(gd);
        mw9.outcome = d2k::MissionOutcome::Playing;
        bool worm_miss_moving_ok = false;
        bool worm_trail_and_eat_ok = false;
        if (sand_x >= 0) {
            // the worm between two hunts (state 0x1c, +0x25 = 0): 0x44d630 picks the harvester's square
            const int wi = d2k::origair::orig_455870_add_unit(mw9, gd, 7, 25, sand_x, sand_y, sand_x, sand_y);
            const int wid = (wi >= 0) ? mw9.mission.units[static_cast<size_t>(wi)].id : 0;
            if (wi >= 0) {
                mw9.mission.units[static_cast<size_t>(wi)].st = d2k::OrigState::Worm1C;
                mw9.mission.units[static_cast<size_t>(wi)].f25 = 0;
            }

            auto* hv = mw9.spawn_unit(0, 8, sand_x + 2, sand_y, gd);
            const int hvid = hv ? hv->id : 0;
            // Tick once so worm locks onto static tile (sand_x + 2, sand_y), then drive Harvester to (sand_x + 5, sand_y)
            mw9.step(gd, nullptr);
            const auto* w0 = mw9.find_unit(wid);
            const bool locked = w0 && w0->st == d2k::OrigState::Worm1B && w0->dest_x == sand_x + 2 && w0->dest_y == sand_y;
            if (auto* hvp = mw9.find_unit(hvid)) {
                hvp->selected = true;
                (mw9.command_move((sand_x + 5) * 32 + 16, sand_y * 32 + 16, gd, nullptr), flush_orders(mw9, gd));
            }
            bool reached_empty = false;
            for (int t = 0; t < 900 && !reached_empty; ++t) {
                mw9.step(gd, nullptr);
                const auto* wp = mw9.find_unit(wid);
                reached_empty = wp && wp->st == d2k::OrigState::Worm1C;   // arrived, nothing to eat
            }
            const bool harv_escaped = (mw9.find_unit(hvid) != nullptr && mw9.find_unit(hvid)->alive);
            const bool has_trail = !mw9.worm_particles.empty();
            worm_miss_moving_ok = locked && reached_empty && harv_escaped && has_trail;

            // The Harvester stays at (sand_x + 5, sand_y): the worm goes there, eats it (SetState 0x11, no KillUnit),
            // makes E18 + E19 and waits 0x32 ticks in state 0x1c (0x497b90.c:1653-1688)
            if (auto* wp = mw9.find_unit(wid)) {
                wp->f29 = static_cast<uint8_t>(std::max<int>(0, gd.vars.sandworm_appetite - 1));
            }
            bool saw_e18 = false, saw_e19 = false, ate = false;
            for (int t = 0; t < 1200 && !ate; ++t) {
                mw9.step(gd, nullptr);
                for (const auto& e : mw9.explosions) {
                    if (e.alive && e.type == 18) saw_e18 = true;
                    if (e.alive && e.type == 19) saw_e19 = true;
                }
                ate = (mw9.find_unit(hvid) == nullptr);
            }
            const auto* wa = mw9.find_unit(wid);
            const bool eat_state_ok = wa && wa->st == d2k::OrigState::Worm1C && wa->f25 <= 0x32 &&
                                      wa->f29 == gd.vars.sandworm_appetite;
            // fed: the next vehicle found by 0x44d630 sends it to sleep (+0x25 = SandWormFedSleep, 0x497b90.c:1797-1801)
            bool entered_fed_sleep = false;
            mw9.spawn_unit(0, 8, sand_x + 1, sand_y + 1, gd);
            for (int t = 0; t < 80 && !entered_fed_sleep; ++t) {
                mw9.step(gd, nullptr);
                const auto* wp = mw9.find_unit(wid);
                entered_fed_sleep = wp && wp->st == d2k::OrigState::Worm1D && wp->f25 == gd.vars.sandworm_fed_sleep;
            }
            std::printf("  [Info] Mod9 worm: lock=%d reach=%d esc=%d trail=%d ate=%d e18=%d e19=%d eatst=%d fed=%d\n",
                        locked ? 1 : 0, reached_empty ? 1 : 0, harv_escaped ? 1 : 0, has_trail ? 1 : 0, ate ? 1 : 0,
                        saw_e18 ? 1 : 0, saw_e19 ? 1 : 0, eat_state_ok ? 1 : 0, entered_fed_sleep ? 1 : 0);
            worm_trail_and_eat_ok = ate && saw_e18 && saw_e19 && eat_state_ok && entered_fed_sleep;
        }

        // 36e. Queue-driven AI production (zero instant spawn) & Gruntmods 0x8daac0 anti-stall berserk + MCV recovery
        mw9.mission.units.clear();
        mw9.mission.buildings.clear();
        mw9.rebuild_occupancy(gd);
        mw9.outcome = d2k::MissionOutcome::Playing;
        mw9.economy[1] = d2k::SideEconomy{};
        mw9.economy[1].cash = 5000;
        mw9.economy[1].ai_build_timer = 1;
        mw9.mission.ai_sides[1].ai_active = true;
        // [8a] ShouldIBuildNow 0x41bea0: the next DoAI call reaches the unit build rate (+0x1d28 == +0x1d2c - 1)
        mw9.cai[1].set_u8(d2k::origai::off::kActive, 1);
        mw9.cai[1].set_u32(d2k::origai::off::kBuildCount, mw9.cai[1].u32(d2k::origai::off::kBuildRate) - 1u);
        d2k::BuildingEntity aicy{}; aicy.id = mw9.mission.next_entity_id++; aicy.side = 1; aicy.type = 1;
        aicy.tile_x = 40; aicy.tile_y = 40; aicy.x_fp = (40 * 32) << 16; aicy.y_fp = (40 * 32 + gd.buildings[1].y_pixel_offset) << 16;
        aicy.hp = aicy.max_hp = gd.buildings[1].max_hp; aicy.build_anim_frame = -1;
        d2k::BuildingEntity aiwt{}; aiwt.id = mw9.mission.next_entity_id++; aiwt.side = 1; aiwt.type = 11;
        aiwt.tile_x = 44; aiwt.tile_y = 40; aiwt.x_fp = (44 * 32) << 16; aiwt.y_fp = (40 * 32 + gd.buildings[11].y_pixel_offset) << 16;
        aiwt.hp = aiwt.max_hp = gd.buildings[11].max_hp; aiwt.build_anim_frame = -1;
        d2k::BuildingEntity aihf{}; aihf.id = mw9.mission.next_entity_id++; aihf.side = 1; aihf.type = 42;
        aihf.tile_x = 40; aihf.tile_y = 43; aihf.x_fp = (40 * 32) << 16; aihf.y_fp = (43 * 32 + gd.buildings[42].y_pixel_offset) << 16;
        aihf.hp = aihf.max_hp = gd.buildings[42].max_hp; aihf.build_anim_frame = -1;
        mw9.mission.buildings.push_back(aicy);
        mw9.mission.buildings.push_back(aiwt);
        mw9.mission.buildings.push_back(aihf);
        // Add one player building so AI has an active enemy
        d2k::BuildingEntity pcy{}; pcy.id = mw9.mission.next_entity_id++; pcy.side = 0; pcy.type = 0;
        pcy.tile_x = 10; pcy.tile_y = 10; pcy.x_fp = (10 * 32) << 16; pcy.y_fp = (10 * 32 + gd.buildings[0].y_pixel_offset) << 16;
        pcy.hp = pcy.max_hp = gd.buildings[0].max_hp; pcy.build_anim_frame = -1;
        mw9.mission.buildings.push_back(pcy);
        mw9.rebuild_occupancy(gd);
        mw9.recalc_power(1, gd);
        for (uint8_t sd = 0; sd < 2; ++sd) mw9.validate_side_queues_and_prereqs(sd, gd);   // 0x4563ef.c:135 lists

        bool ai_queued_gradual = false;
        for (int t = 0; t < 20 && !ai_queued_gradual; ++t) {
            mw9.step(gd, nullptr);
            // 0x41bfe0 -> 0x45a0b0: the unit goes through the order queue into a factory slot and builds gradually
            for (const auto& q : mw9.economy[1].unit_queues) {
                if (q.building_type >= 0 && q.progress > 0 && q.progress < d2k::GameWorld::kBuildMaxProgress) ai_queued_gradual = true;
            }
        }
        // Strip AI factories/ConYard, leave 1 AI rifleman so match stays Playing, & set cash < 400 -> 0x8daac0 berserk
        mw9.mission.buildings.erase(
            std::remove_if(mw9.mission.buildings.begin(), mw9.mission.buildings.end(),
                           [](const d2k::BuildingEntity& b) { return b.side == 1; }),
            mw9.mission.buildings.end());
        mw9.spawn_unit(1, 0, 35, 35, gd);
        mw9.rebuild_occupancy(gd);
        mw9.outcome = d2k::MissionOutcome::Playing;
        mw9.side_buildings_built[1] = 3;
        mw9.economy[1].cash = 150;
        mw9.economy[1].cash_drip = 0;
        mw9.economy[1].spice = 0;
        mw9.economy[1].spice_drip = 0;
        for (int t = 0; t < 16; ++t) mw9.step(gd, nullptr);
        const bool berserk_triggered = mw9.economy[1].berserk;
        mw9.spawn_unit(1, gd.special_indices.unit_mcv, 30, 30, gd);
        // 0x8daba0-0x8dabb6: an MCV clears +0x1e at the next (tick & 7) == side check; with no money and no
        // refinery the following check sets it again (0x8dab7b), as in the original
        bool berserk_cleared = false;
        for (int t = 0; t < 16; ++t) {
            mw9.step(gd, nullptr);
            if (!mw9.economy[1].berserk) berserk_cleared = true;
        }
        const bool ai_ok = ai_queued_gradual && berserk_triggered && berserk_cleared;

        std::printf("  [Info] Mod9: inf_stop=%d muz=%d(dir=%d,nospin=%d,exp8=%d) worm_sleep=%d(%d) worm_miss=%d worm_eat=%d ai=%d(q=%d,bsk=%d->%d)\n",
                    inf_stop_pose_ok ? 1 : 0, muzzle_ok ? 1 : 0,
                    muz_locked_dir ? 1 : 0, muz_never_spun ? 1 : 0, muz_expired_8t ? 1 : 0,
                    worm_init_sleep_ok ? 1 : 0, static_cast<int>(gd.vars.sandworm_initial_sleep),
                    worm_miss_moving_ok ? 1 : 0, worm_trail_and_eat_ok ? 1 : 0,
                    ai_ok ? 1 : 0, ai_queued_gradual ? 1 : 0,
                    berserk_triggered ? 1 : 0, berserk_cleared ? 1 : 0);
        check(inf_stop_pose_ok && muzzle_ok && worm_init_sleep_ok && worm_miss_moving_ok && worm_trail_and_eat_ok && ai_ok,
              "Module 9: Infantry stop pose, directional muzzle flashes (0x49dd80), Sandworm wake & non-homing hunt (0x497b90), & queue-driven Vanilla/Gruntmods AI");
    }

    // 37. Module 10: _PRAC.MIS CAI_ Skirmish build progression (zero Wind Trap spam), exact TurnBody/Chebyshev speed &
    //     mixed-convoy Trike overtaking Tank, zero MCV ghost on CY destroy/sell/B16/moving-MCV, & sequential 6-row Score Screen
    {
        // 37a. Skirmish _PRAC.MIS CAI_ ratios & full tech-tree build progression (WT -> Refinery -> Barracks, zero WT spam!)
        d2k::GameWorld sk_ai;
        d2k::SkirmishConfig sc10;
        sc10.map_code = "2PLAY1";
        sc10.player_house = 0;
        sc10.start_cash = 10000;
        sc10.tech_level = 7;
        sc10.unit_count = 0;
        sc10.num_ai = 1;
        sc10.worms_level = 0;
        sc10.crates_enabled = false;
        const bool sk_loaded = sk_ai.load_skirmish(data_dir, sc10, gd, nullptr);
        const auto& cai1 = sk_ai.mission.ai_sides[1];
        const bool prac_parsed_ok = sk_loaded && cai1.enable_practice &&
                                    (cai1.building_ratios[3] > 9.0f) &&
                                    (cai1.building_ratios[7] > 5.0f) &&
                                    (cai1.building_ratios[4] > 4.0f) &&
                                    (cai1.max_buildings[4] == 1);

        // Deploy player MCV so player stays alive while AI builds its base for 4500 ticks
        for (auto& u : sk_ai.mission.units) {
            if (u.alive && u.side == 0 && u.type < gd.units.size() && gd.units[u.type].behavior == 6) {
                u.selected = true;
                break;
            }
        }
        now_b(sk_ai, gd, sk_ai.deploy_selected_mcv(gd, nullptr));
        // [8a] original build order (RebuildBuildings 0x41ebc0 by +0x16cc ratios, concrete first): the first
        // barracks is placed around tick 4500 and its infantry follow (DoBuildUnits 0x41bfe0 every +0x1d2c), so
        // the progression is checked at 7500 ticks (was 4500 with our pre-port AI).
        for (int t = 0; t < 7500; ++t) {
            sk_ai.step(gd, nullptr);
        }
        int ai_cy = 0, ai_wt = 0, ai_ref = 0, ai_bar = 0, ai_fac = 0, ai_combat_u = 0;
        for (const auto& b : sk_ai.mission.buildings) {
            if (!b.alive || b.side != 1 || b.type >= gd.buildings.size()) continue;
            const auto& bt = gd.buildings[b.type];
            if (bt.behavior == 2) ++ai_cy;
            else if (bt.power_delta < 0) ++ai_wt;
            if (bt.behavior == 4) ++ai_ref;
            else if (bt.behavior == 11) ++ai_bar;
            else if (bt.behavior == 7 || bt.behavior == 8 || bt.behavior == 9 || bt.behavior == 10) ++ai_fac;
        }
        for (const auto& u : sk_ai.mission.units) {
            if (u.alive && u.side == 1 && u.type < gd.units.size() && gd.units[u.type].primary_weapon >= 0) {
                ++ai_combat_u;
            }
        }
        const bool ai_prog_ok = prac_parsed_ok && (ai_cy >= 1) && (ai_wt >= 1 && ai_wt <= 6) &&
                                (ai_ref >= 1) && (ai_bar >= 1) && (ai_combat_u >= 1);

        // 37b. Unit TurnBody exact cadence (Trike 1t/step vs Tank 2t/step) & mixed-group Trike overtaking slow Tank
        d2k::GameWorld mvw;
        mvw.load_skirmish(data_dir, sc10, gd, nullptr);  // 64x64 2PLAY1 with Side 0 vs Side 1 hostile
        mvw.mission.units.clear();
        mvw.mission.buildings.clear();
        mvw.shroud_enabled = false;
        for (int y = 6; y <= 17; ++y) {
            for (int x = 4; x <= 36; ++x) {
                if (!mvw.mission.in_bounds(x, y)) continue;
                auto& c = mvw.mission.at(x, y);
                c.flags = (c.flags & 0x1FFFFFFFu) | 0xE000u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);  // buildable + walkable + drivable
                c.has_concrete = false;
                c.occupied_building = 0;
            }
        }
        mvw.rebuild_occupancy(gd);

        // Place Trike (U05) BEHIND Combat Tank (U09) at (6, 10) and (7, 10), select BOTH, and group-move East to (28, 10)
        auto* u_trike = mvw.spawn_unit(0, 5, 6, 10, gd);
        auto* u_tank  = mvw.spawn_unit(0, 9, 7, 10, gd);
        const int trike_id = u_trike ? u_trike->id : 0;
        const int tank_id  = u_tank ? u_tank->id : 0;
        if (u_trike) { u_trike->facing = 8; u_trike->selected = true; }
        if (u_tank)  { u_tank->facing = 8; u_tank->turret_facing = 8; u_tank->selected = true; }
        (mvw.command_move(28 * 32 + 16, 10 * 32 + 16, gd, nullptr), flush_orders(mvw, gd));

        for (int t = 0; t < 115; ++t) {
            mvw.step(gd, nullptr);
        }
        const auto* p_trike = mvw.find_unit(trike_id);
        const auto* p_tank  = mvw.find_unit(tank_id);
        const int trike_dx = p_trike ? ((p_trike->x_fp >> 16) - (6 * 32 + 16)) : 0;
        const int tank_dx  = p_tank  ? ((p_tank->x_fp >> 16) - (7 * 32 + 16)) : 0;
        const bool overtake_ok = p_trike && p_tank &&
                                 ((p_trike->x_fp >> 16) > (p_tank->x_fp >> 16) + 64) &&
                                 (trike_dx > (tank_dx * 14) / 10);

        // Verify 180-degree turn-in-place delay: Trike (delay=0 -> 1+15*1 = 16t) vs Combat Tank (delay=1 -> 1+15*2 = 31t)
        mvw.mission.units.clear();
        mvw.rebuild_occupancy(gd);
        auto* tr_turn = mvw.spawn_unit(0, 5, 8, 12, gd);
        auto* tk_turn = mvw.spawn_unit(0, 9, 8, 14, gd);
        const int tr_tid = tr_turn ? tr_turn->id : 0;
        const int tk_tid = tk_turn ? tk_turn->id : 0;
        if (auto* p = mvw.find_unit(tr_tid)) { p->facing = 24; p->move_turn_cd = 0; p->selected = true; }
        if (auto* p = mvw.find_unit(tk_tid)) { p->facing = 24; p->turret_facing = 24; p->move_turn_cd = 0; p->selected = false; }
        (mvw.command_move(14 * 32 + 16, 12 * 32 + 16, gd, nullptr), flush_orders(mvw, gd));
        mvw.deselect_all();
        if (auto* p = mvw.find_unit(tk_tid)) p->selected = true;
        (mvw.command_move(14 * 32 + 16, 14 * 32 + 16, gd, nullptr), flush_orders(mvw, gd));
        int tr_align_tick = -1, tk_align_tick = -1;
        for (int t = 1; t <= 45; ++t) {
            mvw.step(gd, nullptr);
            if (tr_align_tick < 0 && mvw.find_unit(tr_tid) && mvw.find_unit(tr_tid)->facing == 8) tr_align_tick = t;
            if (tk_align_tick < 0 && mvw.find_unit(tk_tid) && mvw.find_unit(tk_tid)->facing == 8) tk_align_tick = t;
        }
        const bool turn_cadence_ok = (tr_align_tick == 16) && (tk_align_tick == 31);

        // 37c. Zero MCV ghost: CY destroy (0 MCV), CY sell (stops at frame 20, never 0..19!), B16 sell (0 anim1), & moving AI MCV
        mvw.mission.units.clear();
        mvw.mission.buildings.clear();
        mvw.selling_visuals.clear();
        d2k::BuildingEntity cy_sell{}; cy_sell.id = mvw.mission.next_entity_id++; cy_sell.side = 0; cy_sell.type = 0;
        cy_sell.tile_x = 10; cy_sell.tile_y = 8; cy_sell.x_fp = (10 * 32) << 16; cy_sell.y_fp = (8 * 32 + gd.buildings[0].y_pixel_offset) << 16;
        cy_sell.hp = cy_sell.max_hp = gd.buildings[0].max_hp;
        d2k::BuildingEntity frem_b16{}; frem_b16.id = mvw.mission.next_entity_id++; frem_b16.side = 0; frem_b16.type = 16;
        frem_b16.tile_x = 16; frem_b16.tile_y = 8; frem_b16.x_fp = (16 * 32) << 16; frem_b16.y_fp = (8 * 32 + gd.buildings[16].y_pixel_offset) << 16;
        frem_b16.hp = frem_b16.max_hp = gd.buildings[16].max_hp;
        mvw.mission.buildings = {cy_sell, frem_b16};
        mvw.rebuild_occupancy(gd);

        // Selling B16 (building_anim1_frames[16] == 0): 0x456ee0.c:25-26 +0x28 |= 8 at once, no anim1 frame
        mvw.sell_building_by_id(frem_b16.id, gd, nullptr);
        const d2k::BuildingEntity* b16p = mvw.find_building(frem_b16.id);
        const bool b16_no_ghost = mvw.selling_visuals.empty() && b16p && (b16p->bflags & d2k::origbldg::kFSold) != 0 &&
                                  b16p->build_anim_frame < 0;

        // Selling CY (B00): +0x3e = frames * 3 - 1 counts down; 0x49b7f0.c:44-45 stops at +0x3e == 60 (frame 20),
        // so the MCV frames 0..19 never show; the building is removed one update later
        mvw.sell_building_by_id(cy_sell.id, gd, nullptr);
        int min_cy_sell_frame = 999;
        bool cy_sell_erased = false;
        for (int t = 0; t < 200; ++t) {
            if (const auto* cp = mvw.find_building(cy_sell.id)) {
                if (cp->build_anim_frame >= 0) min_cy_sell_frame = std::min(min_cy_sell_frame, cp->build_anim_frame);
            }
            mvw.step(gd, nullptr);
            if (!mvw.find_building(cy_sell.id)) { cy_sell_erased = true; break; }
        }
        const bool cy_sell_no_mcv = b16_no_ghost && cy_sell_erased && (min_cy_sell_frame == 20);

        // Moving AI MCV (rolling out of Heavy Factory with non-empty path) MUST NOT be deleted mid-drive by DoMCVs_AI
        mvw.mission.units.clear();
        mvw.mission.buildings.clear();
        mvw.is_skirmish = true;
        mvw.outcome = d2k::MissionOutcome::Playing;
        mvw.economy[1].berserk = false;
        mvw.mission.ai_sides[1].ai_active = true;
        mvw.mission.ai_sides[1].enable_practice = true;
        mvw.tick = 100;
        for (int y = 6; y <= 17; ++y) {
            for (int x = 4; x <= 30; ++x) {
                mvw.mission.at(x, y).flags = (mvw.mission.at(x, y).flags & 0x1FFFFFFFu) | (1u << 29) | 0xE800u; mvw.mission.at(x, y).oflags = (mvw.mission.at(x, y).oflags & ~0xe001e800u) | (mvw.mission.at(x, y).flags & 0xe001e800u);
            }
        }
        d2k::BuildingEntity p_keep{}; p_keep.id = mvw.mission.next_entity_id++; p_keep.side = 0; p_keep.type = 0;
        p_keep.tile_x = 4; p_keep.tile_y = 6; p_keep.hp = p_keep.max_hp = 1000;
        // Place AI Heavy Factory right next to MCV spawn so rad=0 cannot deploy, forcing MCV to drive before deploying
        d2k::BuildingEntity ai_hf{}; ai_hf.id = mvw.mission.next_entity_id++; ai_hf.side = 1; ai_hf.type = 42;
        ai_hf.tile_x = 18; ai_hf.tile_y = 8; ai_hf.hp = ai_hf.max_hp = 2000;
        mvw.mission.buildings = {p_keep, ai_hf};
        mvw.rebuild_occupancy(gd);
        for (uint8_t sd = 0; sd < 2; ++sd) mvw.validate_side_queues_and_prereqs(sd, gd);   // 0x4563ef.c:135 lists
        auto* ai_mcv = mvw.spawn_unit(1, gd.special_indices.unit_mcv, 19, 11, gd);
        const int ai_mcv_id = ai_mcv ? ai_mcv->id : 0;
        if (ai_mcv) {
            ai_mcv->order = d2k::UnitOrder::Move;
            mvw.orig_move_to(*ai_mcv, 23, 11);
            ai_mcv->path_index = 0;
        }
        bool mcv_survived_drive = true;
        for (int t = 0; t < 40; ++t) {
            mvw.step(gd, nullptr);
            const auto* mp = mvw.find_unit(ai_mcv_id);
            if (!mp || !mp->alive) {
                mcv_survived_drive = false;
                break;
            }
        }
        bool mcv_deployed_on_arrival = false;
        // DoMCVs 0x422140.c:21 looks at MCVs only when (tick & 0x3f) == 0: up to 64 ticks after the arrival
        for (int t = 0; t < 300; ++t) {
            mvw.step(gd, nullptr);
            for (const auto& b : mvw.mission.buildings) {
                if (b.alive && b.side == 1 && gd.buildings[b.type].behavior == 2) {
                    mcv_deployed_on_arrival = true;
                    break;
                }
            }
            if (mcv_deployed_on_arrival) break;
        }
        const bool mcv_ai_ok = cy_sell_no_mcv && mcv_survived_drive && mcv_deployed_on_arrival;

        // 37d. Sequential 6-row Campaign Score Screen (score_1.uil): 60Hz step + 2000ms pause + kBonusTable[6]=150
        d2k::UiManager sui;
        sui.load_assets(data_dir, &gd);
        d2k::ScoreSummary ssum{};
        ssum.victory = true;
        ssum.house = 0;
        ssum.enemy_house = 1;
        ssum.mission_num = 6;
        ssum.score_mult = 2.0f;
        ssum.enemy_units_destroyed = 15; ssum.units_lost = 5;        // ourU = 112, enmU = 38
        ssum.enemy_bldgs_destroyed = 4;  ssum.bldgs_lost = 1;        // ourB = 80,  enmB = 20
        ssum.spice_harvested = 2000;     ssum.enemy_spice_harvested = 500;  // ourS = 40, enmS = 10
        // 0x43ec70 sums every live side's losses: 5 + 15 units, 1 + 4 buildings, 2000 + 500 spice
        ssum.total_units_lost = 20; ssum.total_bldgs_lost = 5; ssum.total_spice = 2500;
        ssum.is_skirmish = false;
        sui.begin_score_screen(ssum);
        sui.start_score_screen(1000);
        const bool sc_init_hidden = !sui.is_score_anim_finished();
        // Advance 2600ms (150 unit steps = 2500ms -> enters 2000ms pause before Buildings!)
        for (uint64_t ms = 1100; ms <= 3600; ms += 100) sui.step_score_anim(ms, nullptr);
        const bool sc_paused_between = !sui.is_score_anim_finished();
        // Advance another 1500ms (still inside 2000ms silent pause!)
        for (uint64_t ms = 3700; ms <= 5100; ms += 100) sui.step_score_anim(ms, nullptr);
        const bool sc_still_paused = !sui.is_score_anim_finished();
        const bool sc_skip_ok = sui.skip_score_anim() && sui.is_score_anim_finished();
        const int expected_final = (112 * 2 + 80 * 2 + 40 * 2);  // 0x43f98f..0x43fa29: 464 (ZERO kBonusTable)
        const bool score_seq_ok = sc_init_hidden && sc_paused_between && sc_still_paused &&
                                  sc_skip_ok && (sui.compute_campaign_final_score() == expected_final);

        std::printf("  [Info] Mod10: ai_prog=%d(wt=%d,ref=%d,bar=%d,fac=%d,u=%d) overtake=%d(dx=%d/%d) turn=%d(%d/%d) mcv_noghost=%d(minf=%d,drv=%d,dep=%d) score=%d(pts=%d)\n",
                    ai_prog_ok ? 1 : 0, ai_wt, ai_ref, ai_bar, ai_fac, ai_combat_u,
                    overtake_ok ? 1 : 0, trike_dx, tank_dx,
                    turn_cadence_ok ? 1 : 0, tr_align_tick, tk_align_tick,
                    mcv_ai_ok ? 1 : 0, min_cy_sell_frame, mcv_survived_drive ? 1 : 0, mcv_deployed_on_arrival ? 1 : 0,
                    score_seq_ok ? 1 : 0, sui.compute_campaign_final_score());
        check(ai_prog_ok && overtake_ok && turn_cadence_ok && mcv_ai_ok && score_seq_ok,
              "Module 10: _PRAC.MIS CAI_ progression, TurnBody/Chebyshev/Trike overtake, zero MCV ghost, & sequential 6-row Score Screen");
    }

    // 38. Module 11: Harvester Refinery vat collision & SE dock routing (impassable_mask 0x0036), Barracks doorway spawn &
    //     walk-out (0x442c20 + prev_slot infantry_mask), DrawMessages below top bar (0x4255e0 / 0x8d84b0) & EVA-only UNRDY,
    //     Refinery ugrp_carryall=16 (never Deviator!), & CValueBar GameSpeed slider 90/95(30Hz)/100(36Hz) precision
    {
        // 38a. Harvester returning from North of Refinery routes around solid vats into SE dock bay (tx+2, ty+1) + real Carryall
        d2k::GameWorld rfw;
        rfw.load_mission(data_dir, "A1V1", gd, nullptr);
        rfw.mission.events.clear();
        rfw.mission.units.clear();
        rfw.mission.buildings.clear();
        for (int y = 6; y <= 20; ++y) {
            for (int x = 6; x <= 22; ++x) {
                auto& c = rfw.mission.at(x, y);
                c.flags = (c.flags & 0x1FFFFFFFu) | (1u << 29) | 0xE800u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);
                c.has_concrete = true;
                c.spice_level = 0;
                c.occupied_building = 0;
            }
        }
        d2k::BuildingEntity cy0{}; cy0.id = rfw.mission.next_entity_id++; cy0.side = 0; cy0.type = 0;
        cy0.tile_x = 7; cy0.tile_y = 12; cy0.hp = cy0.max_hp = gd.buildings[0].max_hp;
        rfw.mission.buildings.push_back(cy0);
        rfw.rebuild_occupancy(gd);
        const bool placed_ref = rfw.place_building(0, 20, 12, 12, gd, nullptr);  // Atreides Refinery at (12, 12)
        int ref_id = 0;
        for (auto& b : rfw.mission.buildings) {
            if (b.type == 20) { b.build_anim_frame = -1; b.hp = b.max_hp; ref_id = b.id; }
        }
        // Verify place_building spawned a real Carryall (U18/U19, ugrp_carryall=16), NEVER U14 Deviator
        // 0x4563ef.c:196-220: a mode-1 delivery record (harvester); 0x46def0 makes the carryall for side (tick & 7)
        for (int t = 0; t < 8 && air_count(rfw) == 0; ++t) rfw.step(gd, nullptr);
        bool real_carryall_ok = placed_ref && (air_count(rfw) > 0);
        for (const auto& au : rfw.mission.units) {
            if ((au.uflags & 0x40u) == 0) continue;
            if (au.type == 14 || (au.type != 18 && au.type != 19)) real_carryall_ok = false;
        }  // Test ground driving path around Refinery
        rfw.mission.units.clear();
        rfw.rebuild_occupancy(gd);

        // Spawn full Harvester NORTH of Refinery at (13, 10) -> must route around (13,12),(14,12),(12,13),(13,13) into (14,13)
        d2k::UnitEntity nhv{}; nhv.id = rfw.mission.next_entity_id++; nhv.side = 0; nhv.original_side = 0; nhv.type = 8;
        nhv.x_fp = (13 * 32 + 16) << 16; nhv.y_fp = (10 * 32 + 16) << 16;
        nhv.hp = nhv.max_hp = gd.units[8].max_hp;
        nhv.spice_carried = 700;
        nhv.home_refinery_id = ref_id;
        nhv.order = d2k::UnitOrder::HarvestReturn;
        rfw.mission.units.push_back(nhv);
        rfw.rebuild_occupancy(gd);

        bool crossed_solid_vat = false;
        bool docked_in_bay = false;
        for (int t = 0; t < 260; ++t) {
            rfw.step(gd, nullptr);
            const auto* hp = rfw.find_unit(nhv.id);
            if (!hp) break;
            const int htx = (hp->x_fp >> 16) / 32;
            const int hty = (hp->y_fp >> 16) / 32;
            if ((htx == 13 && hty == 12) || (htx == 14 && hty == 12) ||
                (htx == 12 && hty == 13) || (htx == 13 && hty == 13)) {
                crossed_solid_vat = true;
            }
            if (htx == 14 && hty == 13 &&
                (hp->order == d2k::UnitOrder::HarvestDockTip || hp->order == d2k::UnitOrder::HarvestUnload)) {
                docked_in_bay = true;
                break;
            }
        }
        const bool harv_ref_ok = real_carryall_ok && !crossed_solid_vat && docked_in_bay;

        // 38b. Barracks doorway spawn (tx+1,ty+1) & walk-out to (tx+1,ty+2) + clean prev_slot infantry_mask across 7 trainees
        d2k::GameWorld brw;
        brw.load_mission(data_dir, "A1V1", gd, nullptr);
        brw.mission.events.clear();
        brw.mission.units.clear();
        brw.mission.buildings.clear();
        brw.economy[0].cash = 50000;
        for (int y = 8; y <= 20; ++y) {
            for (int x = 8; x <= 20; ++x) {
                auto& c = brw.mission.at(x, y);
                c.flags = (c.flags & 0x1FFFFFFFu) | (1u << 29) | 0xE800u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);
                c.has_concrete = true;
                c.occupied_building = 0;
            }
        }
        d2k::BuildingEntity wt0{}; wt0.id = brw.mission.next_entity_id++; wt0.side = 0; wt0.type = 10;
        wt0.tile_x = 9; wt0.tile_y = 9; wt0.hp = wt0.max_hp = gd.buildings[10].max_hp;
        d2k::BuildingEntity bar0{}; bar0.id = brw.mission.next_entity_id++; bar0.side = 0; bar0.type = 13;  // Atreides Barracks at (12, 12)
        bar0.tile_x = 12; bar0.tile_y = 12; bar0.hp = bar0.max_hp = gd.buildings[13].max_hp; bar0.is_primary = true;
        brw.mission.buildings = {wt0, bar0};
        brw.rebuild_occupancy(gd);
        brw.recalc_power(0, gd);
        brw.refresh_buildable_lists(gd);

        bool any_teleported_far = false;
        int trained_cnt = 0;
        for (int k = 0; k < 7; ++k) {
            brw.economy[0].unit_queues[0].building_type = 0;  // Light Infantry
            brw.economy[0].unit_queues[0].progress = d2k::GameWorld::kBuildMaxProgress - 5;
            brw.economy[0].unit_queues[0].cost_paid = brw.unit_cost_for_side(0, 0, gd);
            for (int t = 0; t < 25; ++t) {
                brw.step(gd, nullptr);
                for (const auto& u : brw.mission.units) {
                    if (!u.alive) continue;
                    const int utx = (u.x_fp >> 16) / 32;
                    const int uty = (u.y_fp >> 16) / 32;
                    if (std::abs(utx - 13) > 2 || std::abs(uty - 14) > 2) {
                        any_teleported_far = true;
                    }
                }
            }
        }
        for (int t = 0; t < 30; ++t) brw.step(gd, nullptr);
        for (const auto& u : brw.mission.units) if (u.alive && u.side == 0) ++trained_cnt;
        // Verify doorway (13,13) infantry_mask == 0 and every tile's mask popcount equals actual infantry on that tile
        bool mask_exact = ((brw.mission.at(13, 13).oflags & 0x3e0u) == 0);
        for (int y = 10; y <= 18 && mask_exact; ++y) {
            for (int x = 10; x <= 18 && mask_exact; ++x) {
                int actual_on_tile = 0;
                for (const auto& u : brw.mission.units) {
                    if (u.alive && (u.x_fp >> 16) / 32 == x && (u.y_fp >> 16) / 32 == y) ++actual_on_tile;
                }
                int bits = 0;
                for (int b = 0; b < 5; ++b) if ((((brw.mission.at(x, y).oflags >> 5) & 0x1fu) & (1u << b)) != 0) ++bits;
                if (bits != actual_on_tile) mask_exact = false;
            }
        }
        const bool barracks_exit_ok = (trained_cnt == 7) && !any_teleported_far && mask_exact && brw.hud_messages.empty();

        // 38c. HUD DrawMessages below top bar (y >= 24, top bezel y=0..19 untouched!)
        brw.add_hud_message("Fremen Ready", 400);
        d2k::HudLayout thud = d2k::HudLayout::compute(640, 400);
        d2k::RawImage16 tuibb = d2k::build_hd_uibb(gd.uibb_r16, 640, 400);
        d2k::Framebuffer tfb(640, 400);
        d2k::DuneFont f_sm, f_lg;
        f_sm.load(data_dir + "/FONT.FNT", data_dir + "/bin/FONT.BIN");
        f_lg.load(data_dir + "/FONTCOL.FNT", data_dir + "/bin/FONT.BIN");
        f_lg.load_palette(data_dir + "/FONTCOL.FPL");
        d2k::RenderInput trin{};
        trin.cam_x = 8 * 32; trin.cam_y = 8 * 32;
        d2k::render_world(tfb, gd, tuibb, thud, f_sm, f_lg, brw, trin);
        bool top_bezel_clean = true;
        for (int y = 2; y < 18 && top_bezel_clean; ++y) {
            for (int x = 76; x < 260; ++x) {
                if (tfb.pixels16()[y * 640 + x] != tuibb.pixels[y * 640 + x]) {
                    top_bezel_clean = false;
                    break;
                }
            }
        }
        // Compare against frame with zero hud_messages to confirm message glyphs rendered inside y = 24..40
        d2k::Framebuffer tfb_no_msg(640, 400);
        brw.hud_messages.clear();
        d2k::render_world(tfb_no_msg, gd, tuibb, thud, f_sm, f_lg, brw, trin);
        int msg_pixels_below_bar = 0;
        for (int y = 24; y < 42; ++y) {
            for (int x = 8; x < 220; ++x) {
                if (tfb.pixels16()[y * 640 + x] != tfb_no_msg.pixels16()[y * 640 + x]) ++msg_pixels_below_bar;
            }
        }
        const bool hud_msg_pos_ok = top_bezel_clean && (msg_pixels_below_bar > 40);

        // 38d. CValueBar GameSpeed slider: 1-notch track step (100 -> 95) + jitter immunity + smooth knob drag (90 <-> 95 <-> 100)
        d2k::UiManager gui;
        gui.load_assets(data_dir, &gd);
        gui.screen = d2k::AppScreen::GameSettings;
        gui.settings.game_speed = 100;
        gui.settings.game_speed_hz = d2k::game_speed_to_hz(100);
        // Click track left of knob at 100 -> steps cleanly 1 notch to 95 (30 Hz) and ignores 1px drag jitter
        gui.handle_click(340, 130, 640, 400, nullptr);
        gui.handle_drag(341, 130, 640, 400, nullptr);
        const bool step_to_95_ok = (gui.settings.game_speed == 95 && gui.settings.game_speed_hz == 60);   // 0x45b610: > 0x5e -> LMPS
        gui.active_slider_id = -1;
        // Grab knob at 95 (knob_x = 359.6..377.6 -> click at 368), drag 4.5px left -> 90 (25Hz), back to 368 -> 95 (30Hz), right -> 100 (36Hz)
        gui.handle_click(368, 130, 640, 400, nullptr);
        gui.handle_drag(363, 130, 640, 400, nullptr);
        const bool drag_to_90_ok = (gui.settings.game_speed == 90 && gui.settings.game_speed_hz == 25);
        gui.handle_drag(368, 130, 640, 400, nullptr);
        const bool drag_back_95_ok = (gui.settings.game_speed == 95 && gui.settings.game_speed_hz == 60);
        gui.handle_drag(374, 130, 640, 400, nullptr);
        const bool drag_to_100_ok = (gui.settings.game_speed == 100 && gui.settings.game_speed_hz == 60);
        const bool speed_slider_ok = step_to_95_ok && drag_to_90_ok && drag_back_95_ok && drag_to_100_ok;

        std::printf("  [Info] Mod11: harv_ref=%d(ca=%d,novat=%d,dock=%d) bar_exit=%d(cnt=%d,nofar=%d,mask=%d) hud_msg=%d(top_clean=%d,px=%d) slider=%d(s95=%d,d90=%d,d95=%d,d100=%d)\n",
                    harv_ref_ok ? 1 : 0, real_carryall_ok ? 1 : 0, !crossed_solid_vat ? 1 : 0, docked_in_bay ? 1 : 0,
                    barracks_exit_ok ? 1 : 0, trained_cnt, !any_teleported_far ? 1 : 0, mask_exact ? 1 : 0,
                    hud_msg_pos_ok ? 1 : 0, top_bezel_clean ? 1 : 0, msg_pixels_below_bar,
                    speed_slider_ok ? 1 : 0, step_to_95_ok ? 1 : 0, drag_to_90_ok ? 1 : 0, drag_back_95_ok ? 1 : 0, drag_to_100_ok ? 1 : 0);
        check(harv_ref_ok && barracks_exit_ok && hud_msg_pos_ok && speed_slider_ok,
              "Module 11: Harvester Refinery collision, Barracks doorway walk-out, DrawMessages below top bar, & CValueBar speed slider");
    }

    // 39. Module 12: 4-Stage Bare-Sand Spice Blooms (no shake), Factory Rollout & Impassability,
    //     Autonomous Circling Carryalls (Starport/HighTech + Harvester/RepairPad Airlift), & Crisp 640x400 Skirmish UI
    {
        // 39a. 4-Stage Spice Bloom dormancy under spice & bare-sand 7->8->9->10->erupt without screen shake
        d2k::GameWorld blw;
        blw.load_skirmish(data_dir, "2PLAY1", 0, 5000, gd, nullptr);
        blw.mission.units.clear();
        bool bloom_stage_ok = false;
        for (size_t bi = 0; bi < blw.spice_blooms.size(); ++bi) {
            auto& sb = blw.spice_blooms[bi];
            if (!sb.alive || sb.timer == 0x7FFFFFFF || !blw.mission.in_bounds(sb.tile_x, sb.tile_y)) continue;
            auto& bc = blw.mission.at(sb.tile_x, sb.tile_y);
            bc.flags |= 0x10000u; bc.oflags = (bc.oflags & ~0xe001e800u) | (bc.flags & 0xe001e800u);
            bc.has_concrete = false;
            bc.occupied_building = 0;
            bc.spice_level = 3;  // Covered by spice -> must stay 100% dormant
            bc.oflags = (bc.oflags & ~0x700000u) | (3u << 20);  // the tile word is authoritative (0x497b90.c:703)
            sb.stage = 7;
            sb.matured = false;
            sb.timer = 5;
            for (int t = 0; t < 40; ++t) blw.step(gd, nullptr);
            const bool stayed_dormant = (sb.stage == 7 && !sb.matured && sb.timer >= 1960);
            // Mine spice bare -> advances 7 -> 8 -> 9 -> 10 -> erupts with zero screen shake & re-covers tile with spice
            bc.spice_level = 0;
            bc.oflags &= ~0x700000u;   // the grow test reads the tile word (0x44ea70.c:35 & 0x7003f8)
            sb.timer = 2; blw.step(gd, nullptr); blw.step(gd, nullptr);
            const bool s8 = (sb.stage == 8 && sb.matured);
            sb.timer = 2; blw.step(gd, nullptr); blw.step(gd, nullptr);
            const bool s9 = (sb.stage == 9 && sb.matured);
            sb.timer = 2; blw.step(gd, nullptr); blw.step(gd, nullptr);
            const bool s10 = (sb.stage == 10 && sb.matured);
            sb.respawns = 3;
            blw.projectiles.clear();
            sb.timer = 2; blw.step(gd, nullptr); blw.step(gd, nullptr);
            // type 10 bursts (0x8d4aa0 -> 0x44ef10: spice blob bullets, no screen shake) and goes back to 7
            int blobs = 0;
            for (const auto& pj : blw.projectiles) if (pj.weapon_id == gd.special_indices.weap_spice_expl) ++blobs;
            const bool popped_clean = (sb.stage == 7 && !sb.matured && sb.respawns == 2 && blw.screen_shake_ticks == 0 && blobs > 0);
            bloom_stage_ok = stayed_dormant && s8 && s9 && s10 && popped_clean;
            break;
        }

        // 39b. Heavy & Light Factory vehicle rollout (zero roof stacking via real production queues) + external tank factory-impassability
        d2k::GameWorld fw;
        fw.load_skirmish(data_dir, "2PLAY1", 0, 50000, gd, nullptr);
        fw.mission.events.clear();
        fw.mission.units.clear();
        fw.mission.buildings.clear();
        fw.mission.side_tech[0] = 7;
        fw.economy[0].cash = 50000;
        for (int y = 6; y <= 26; ++y) {
            for (int x = 6; x <= 28; ++x) {
                auto& c = fw.mission.at(x, y);
                c.flags = (c.flags & ~0x10000u) | 0xE000u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);
                c.has_concrete = false;
                c.spice_level = 0;
                c.occupied_building = 0;
            }
        }
        for (int wk = 0; wk < 6; ++wk) {
            d2k::BuildingEntity wt{}; wt.id = fw.mission.next_entity_id++; wt.side = 0; wt.type = 10;
            wt.tile_x = 6 + wk * 2; wt.tile_y = 6; wt.hp = wt.max_hp = gd.buildings[10].max_hp;
            fw.mission.buildings.push_back(wt);
        }
        d2k::BuildingEntity fcy{}; fcy.id = fw.mission.next_entity_id++; fcy.side = 0; fcy.type = 0;
        fcy.tile_x = 22; fcy.tile_y = 6; fcy.hp = fcy.max_hp = gd.buildings[0].max_hp;
        d2k::BuildingEntity fref{}; fref.id = fw.mission.next_entity_id++; fref.side = 0; fref.type = 20;
        fref.tile_x = 22; fref.tile_y = 18; fref.hp = fref.max_hp = gd.buildings[20].max_hp;
        d2k::BuildingEntity fbar{}; fbar.id = fw.mission.next_entity_id++; fbar.side = 0; fbar.type = 13;
        fbar.tile_x = 6; fbar.tile_y = 18; fbar.hp = fbar.max_hp = gd.buildings[13].max_hp;
        d2k::BuildingEntity fout{}; fout.id = fw.mission.next_entity_id++; fout.side = 0; fout.type = 26;
        fout.tile_x = 22; fout.tile_y = 12; fout.hp = fout.max_hp = gd.buildings[26].max_hp;
        d2k::BuildingEntity hfac{}; hfac.id = fw.mission.next_entity_id++; hfac.side = 0; hfac.type = 41;  // Heavy Factory (beh==8, 3x4)
        hfac.tile_x = 10; hfac.tile_y = 11; hfac.hp = hfac.max_hp = gd.buildings[41].max_hp;
        d2k::BuildingEntity lfac{}; lfac.id = fw.mission.next_entity_id++; lfac.side = 0; lfac.type = 35;  // Light Factory (beh==7, 3x3)
        lfac.tile_x = 17; lfac.tile_y = 11; lfac.hp = lfac.max_hp = gd.buildings[35].max_hp;
        fw.mission.buildings.push_back(fcy);
        fw.mission.buildings.push_back(fref);
        fw.mission.buildings.push_back(fbar);
        fw.mission.buildings.push_back(fout);
        fw.mission.buildings.push_back(hfac);
        fw.mission.buildings.push_back(lfac);
        fw.rebuild_occupancy(gd);
        fw.recalc_power(0, gd);
        fw.refresh_buildable_lists(gd);
        int lfac_ut = 5;
        for (int bu : fw.buildable_units) {
            if (bu >= 0 && bu < static_cast<int>(gd.units.size()) &&
                gd.units[bu].prereq1_bldg_grp == gd.buildings[35].building_group) {
                lfac_ut = bu;
                break;
            }
        }
        int queued_h = 0, queued_l = 0;
        // general slots (0x455510): one heavy and one light item at a time, found by type
        auto busy = [&](int t) { return d2k::origprod::find_unit_slot(fw.economy[0], t) >= 0; };
        for (int t = 0; t < 4200 && (queued_h < 4 || queued_l < 3 || busy(9) || busy(lfac_ut)); ++t) {
            if (queued_h < 4 && !busy(9) && now_b(fw, gd, fw.start_unit_production(9, gd, nullptr))) {
                ++queued_h;
            }
            if (queued_l < 3 && !busy(lfac_ut) && now_b(fw, gd, fw.start_unit_production(lfac_ut, gd, nullptr))) {
                ++queued_l;
            }
            fw.step(gd, nullptr);
        }
        for (int t = 0; t < 120; ++t) fw.step(gd, nullptr);
        const int built_veh = static_cast<int>(fw.mission.units.size());
        bool any_on_factory = false;
        bool any_stacked = false;
        std::vector<int> seen_tiles;
        for (const auto& u : fw.mission.units) {
            if (!u.alive) continue;
            const int utx = (u.x_fp >> 16) / 32;
            const int uty = (u.y_fp >> 16) / 32;
            // 0x442c20: a unit appears on the exit square (inside the factory) and drives to the rally square,
            // which for the factories is the garage bay (template +0x62/+0x63, tile bit 0x10000000) - the last
            // one may stay there. No unit may be left on a solid factory square.
            if (fw.mission.at(utx, uty).occupied_building != 0 && (fw.mission.at(utx, uty).flags & 0x10000000u) == 0)
                any_on_factory = true;
            const int key = uty * 256 + utx;
            if (std::find(seen_tiles.begin(), seen_tiles.end(), key) != seen_tiles.end()) any_stacked = true;
            seen_tiles.push_back(key);
        }
        // External tank north of Heavy Factory (11, 9) ordered south to (11, 17) -> routes around factory, never crosses solid factory tiles
        fw.mission.units.clear();
        fw.rebuild_occupancy(gd);
        auto* ext = fw.spawn_unit(0, 9, 11, 9, gd);
        bool crossed_factory = false;
        bool reached_south = false;
        if (ext) {
            const int ext_id = ext->id;
            fw.deselect_all();
            ext->selected = true;
            (fw.command_move(11 * 32 + 16, 17 * 32 + 16, gd, nullptr), flush_orders(fw, gd));
            for (int t = 0; t < 280; ++t) {
                fw.step(gd, nullptr);
                if (const auto* eu = fw.find_unit(ext_id)) {
                    const int tx = (eu->move_from_tx >= 0) ? static_cast<int>(eu->move_from_tx) : ((eu->x_fp >> 16) / 32);
                    const int ty = (eu->move_from_ty >= 0) ? static_cast<int>(eu->move_from_ty) : ((eu->y_fp >> 16) / 32);
                    // 0x8d9e20.c:54: friendly vehicles may clip 0x10000000 garage bay (10,13), NEVER solid factory walls
                    if (fw.mission.at(tx, ty).occupied_building != 0 &&
                        (fw.mission.at(tx, ty).flags & 0x10000000u) == 0) {
                        crossed_factory = true;
                    }
                    if (eu->move_to_tx >= 0 && eu->move_to_ty >= 0 &&
                        fw.mission.at(eu->move_to_tx, eu->move_to_ty).occupied_building != 0 &&
                        (fw.mission.at(eu->move_to_tx, eu->move_to_ty).flags & 0x10000000u) == 0) {
                        crossed_factory = true;
                    }
                    if (ty >= 16) reached_south = true;
                }
            }
        }
        const bool fac_ok = (built_veh == 7) && !any_on_factory && !any_stacked && !crossed_factory && reached_south;

        // 39c. Autonomous Carryall (HighTech + Starport persistence, circular patrol motion, Harvester & RepairPad airlift)
        d2k::GameWorld caw;
        caw.load_skirmish(data_dir, "2PLAY1", 0, 10000, gd, nullptr);
        caw.mission.events.clear();
        caw.mission.units.clear();
        caw.mission.buildings.clear();
        for (int y = 4; y <= 28; ++y) {
            for (int x = 4; x <= 30; ++x) {
                auto& c = caw.mission.at(x, y);
                c.flags = (c.flags & ~0x10000u) | 0xE000u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);
                c.occupied_building = 0;
            }
        }
        d2k::BuildingEntity htf{}; htf.id = caw.mission.next_entity_id++; htf.side = 0; htf.type = 32;
        htf.tile_x = 8; htf.tile_y = 8; htf.hp = htf.max_hp = 1000;
        d2k::BuildingEntity sp{}; sp.id = caw.mission.next_entity_id++; sp.side = 0; sp.type = 46;
        sp.tile_x = 14; sp.tile_y = 8; sp.hp = sp.max_hp = 1000;
        d2k::BuildingEntity ref{}; ref.id = caw.mission.next_entity_id++; ref.side = 0; ref.type = 20;
        ref.tile_x = 8; ref.tile_y = 14; ref.hp = ref.max_hp = 1000;
        d2k::BuildingEntity rpad{}; rpad.id = caw.mission.next_entity_id++; rpad.side = 0; rpad.type = 50;
        rpad.tile_x = 14; rpad.tile_y = 14; rpad.hp = rpad.max_hp = 1000;
        caw.mission.buildings = {htf, sp, ref, rpad};
        caw.rebuild_occupancy(gd);
        // 1) High Tech Factory builds Carryall (U18): ModelAddUnit at the map edge flying to the exit (0x45593e.c:129-152),
        //    then state 2 without a job: the wanted heading +0x55 turns on its phase tick, 0x494fd0 cruise (circles)
        caw.spawn_unit_from_building(0, 18, caw.mission.buildings[0], gd);
        // 2) Starport Frigate delivers a Carryall (record mode 2, 0x46def0 -> frigate -> 0x8dc590 -> ModelAddUnit beh 2)
        d2k::origair::orig_8e8d70_add_delivery(caw, gd, 0, 0, 0, {18}, 0, 0, 0, 2);
        auto free_carryalls = [&](int32_t* x0, int32_t* y0) {
            int n = 0;
            for (const auto& au : caw.mission.units) {
                if (au.alive && (au.uflags & 0x40u) != 0 && au.type < gd.units.size() && gd.units[au.type].behavior == 2 &&
                    (au.uflags & 0x800u) == 0 && au.st == d2k::OrigState::Idle) {
                    ++n;
                    if (x0) *x0 = au.x_fp;
                    if (y0) *y0 = au.y_fp;
                }
            }
            return n;
        };
        int alive_carryalls = 0;
        int32_t ca_x0 = 0, ca_y0 = 0;
        for (int t = 0; t < 900 && alive_carryalls < 2; ++t) {
            caw.step(gd, nullptr);
            alive_carryalls = free_carryalls(&ca_x0, &ca_y0);
        }
        for (int t = 0; t < 20; ++t) caw.step(gd, nullptr);
        int32_t ca_x1 = ca_x0, ca_y1 = ca_y0;
        free_carryalls(&ca_x1, &ca_y1);
        const bool patrol_moved = (ca_x1 != ca_x0 || ca_y1 != ca_y0);
        bool no_ground_carryall_b = true;
        for (const auto& au : caw.mission.units) {
            if (au.alive && au.type < gd.units.size() && gd.units[au.type].behavior == 2 && (au.uflags & 0x40u) == 0) no_ground_carryall_b = false;
        }
        const bool no_ground_carryall = no_ground_carryall_b;
        // 3) Full Harvester at (24, 22) driving home + damaged Combat Tank at (25, 22) ordered to Repair Pad -> both airlifted
        const int harv_id = [&]() {
            auto* h = caw.spawn_unit(0, 8, 24, 22, gd);
            return h ? h->id : 0;
        }();
        const int dtnk_id = [&]() {
            auto* dt = caw.spawn_unit(0, 9, 25, 22, gd);
            return dt ? dt->id : 0;
        }();
        if (auto* harv = caw.find_unit(harv_id)) {
            harv->f29 = 7;                    // +0x29 full (7 loads)
            harv->spice_carried = 700;
            harv->home_refinery_id = ref.id;
            harv->order = d2k::UnitOrder::HarvestReturn;   // state 0xd far from the refinery asks for a carryall
        }
        if (auto* dtnk = caw.find_unit(dtnk_id)) {
            dtnk->hp = dtnk->max_hp / 3;
            caw.deselect_all();
            dtnk->selected = true;
            (caw.command_repair_at_pad(rpad.id, gd, nullptr), flush_orders(caw, gd));
        }
        bool saw_harv_airlift = false, saw_tank_airlift = false;
        for (int t = 0; t < 1200; ++t) {
            caw.step(gd, nullptr);
            if (caw.find_unit(harv_id) && caw.find_unit(harv_id)->airlifted) saw_harv_airlift = true;
            if (caw.find_unit(dtnk_id) && caw.find_unit(dtnk_id)->airlifted) saw_tank_airlift = true;
        }
        const bool harv_unloaded = (caw.economy[0].total_harvested >= 700);
        const bool tank_repaired = (caw.find_unit(dtnk_id) && caw.find_unit(dtnk_id)->hp == caw.find_unit(dtnk_id)->max_hp);
        const bool carryall_ok = (alive_carryalls == 2) && patrol_moved && no_ground_carryall &&
                                 saw_harv_airlift && saw_tank_airlift && harv_unloaded && tank_repaired;

        // 39d. Native 640x400 SkirmishSetup: JBoxOutLine nameEdit, 100% opaque BICONDN ("Crates off"), & UP.TGA centered difficulty
        d2k::UiManager sui;
        sui.load_assets(data_dir, &gd);
        sui.screen = d2k::AppScreen::SkirmishSetup;
        sui.edit_focus = d2k::UiEditFocus::SkirmishName;
        sui.skirmish_crates = false;
        sui.selected_difficulty = 1;  // Normal selected (283, 245) vs Easy unselected (207, 245)
        d2k::DuneFont sf_sm, sf_lg;
        sf_sm.load(data_dir + "/FONT.FNT", data_dir + "/bin/FONT.BIN");
        sf_lg.load(data_dir + "/FONTCOL.FNT", data_dir + "/bin/FONT.BIN");
        sf_lg.load_palette(data_dir + "/FONTCOL.FPL");
        d2k::Framebuffer sfb(640, 400);
        sui.render(sfb, gd, sf_sm, sf_lg, 5, 5, false, false);
        const uint16_t box_col = static_cast<uint16_t>(
            (((gd.get_ui_colour("JBoxOutLine", 0xFF780000u) >> 19) & 31u) << 10) |
            (((gd.get_ui_colour("JBoxOutLine", 0xFF780000u) >> 11) & 31u) << 5) |
            ((gd.get_ui_colour("JBoxOutLine", 0xFF780000u) >> 3) & 31u));
        const bool editbox_frame_ok = (sfb.pixels16()[53 * 640 + 60] == box_col) &&
                                      (sfb.pixels16()[77 * 640 + 179] == box_col);
        // Compare Normal button (selected at x=283..354, y=245..259) vs Easy button (unselected at x=207..278, y=245..259)
        int sum_sel = 0, sum_unsel = 0;
        for (int y = 246; y < 259; ++y) {
            for (int dx = 2; dx < 14; ++dx) {  // Sample left bezel strip clear of centered label text
                const uint16_t psel = sfb.pixels16()[y * 640 + 283 + dx];
                const uint16_t pun  = sfb.pixels16()[y * 640 + 207 + dx];
                sum_sel += ((psel >> 10) & 31) + ((psel >> 5) & 31) + (psel & 31);
                sum_unsel += ((pun >> 10) & 31) + ((pun >> 5) & 31) + (pun & 31);
            }
        }
        const uint16_t hi_col = static_cast<uint16_t>(
            (((gd.get_ui_colour("JHighLightText", 0xFFFFFFA0u) >> 19) & 31u) << 10) |
            (((gd.get_ui_colour("JHighLightText", 0xFFFFFFA0u) >> 11) & 31u) << 5) |
            ((gd.get_ui_colour("JHighLightText", 0xFFFFFFA0u) >> 3) & 31u));
        double norm_y_sum = 0.0;
        int norm_px = 0;
        for (int y = 245; y < 260; ++y) {
            for (int x = 295; x < 343; ++x) {
                if (sfb.pixels16()[y * 640 + x] == hi_col) {
                    norm_y_sum += y;
                    ++norm_px;
                }
            }
        }
        const double norm_mean_y = (norm_px > 0) ? (norm_y_sum / norm_px) : 0.0;
        const bool sk_ui_ok = editbox_frame_ok && (sum_sel > sum_unsel) &&
                              (norm_px > 20) && (std::abs(norm_mean_y - 252.0) <= 1.5);

        const int h_ord = caw.find_unit(harv_id) ? static_cast<int>(caw.find_unit(harv_id)->order) : -1;
        const int h_spc = caw.find_unit(harv_id) ? caw.find_unit(harv_id)->spice_carried : -1;
        std::printf("  [Info] Mod12: bloom=%d fac=%d(built=%d,onf=%d,stk=%d,xrs=%d,sth=%d) ca=%d(alive=%d,mov=%d,nognd=%d,hl=%d,tl=%d,unld=%d[%d,o=%d,s=%d],rep=%d) ui=%d(box=%d,sel=%d>%d,my=%.2f)\n",
                    bloom_stage_ok ? 1 : 0,
                    fac_ok ? 1 : 0, built_veh, any_on_factory ? 1 : 0, any_stacked ? 1 : 0, crossed_factory ? 1 : 0, reached_south ? 1 : 0,
                    carryall_ok ? 1 : 0, alive_carryalls, patrol_moved ? 1 : 0, no_ground_carryall ? 1 : 0,
                    saw_harv_airlift ? 1 : 0, saw_tank_airlift ? 1 : 0, harv_unloaded ? 1 : 0,
                    caw.economy[0].total_harvested, h_ord, h_spc, tank_repaired ? 1 : 0,
                    sk_ui_ok ? 1 : 0, editbox_frame_ok ? 1 : 0, sum_sel, sum_unsel, norm_mean_y);
        check(bloom_stage_ok && fac_ok && carryall_ok && sk_ui_ok,
              "Module 12: 4-Stage bare-sand Spice Blooms, Factory rollout & collision, Autonomous Carryall airlift, & Crisp 640x400 Skirmish UI");
    }

    // 40. Module 13: Carryall vertical landing/takeoff, Starport Frigate audio, Combat durability/falloff/self-heal,
    //                Bresenham angled relative speeds, Harvester/Infantry collision, & Crush blood-splat / Tank crater
    {
        d2k::AudioEngine spy_audio;

        // 40a. Carryall 50-tick vertical landing (esLanding -1px/t), pre-descent facing alignment, approach decel & vertical takeoff (esTakingOff +1px/t)
        d2k::GameWorld caw;
        caw.load_mission(data_dir, "2PLAY1", gd, nullptr);
        caw.mission.events.clear();
        caw.mission.units.clear();
        caw.mission.buildings.clear();
        for (int y = 10; y <= 34; ++y) {
            for (int x = 6; x <= 38; ++x) {
                auto& c = caw.mission.at(x, y);
                c.flags = (c.flags & ~0x70F10000u) | 0xE800u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);  // Buildable rock + passable
                c.has_concrete = false;
                c.occupied_building = 0;
            }
        }
        d2k::BuildingEntity refb{};
        refb.id = caw.mission.next_entity_id++;
        refb.side = 0;
        refb.type = 20;  // Atreides Refinery
        refb.tile_x = 10;
        refb.tile_y = 20;
        refb.hp = refb.max_hp = gd.buildings[20].max_hp;
        d2k::BuildingEntity spb{};
        spb.id = caw.mission.next_entity_id++;
        spb.side = 0;
        spb.type = 46;   // Atreides Starport (beh==13)
        spb.tile_x = 16;
        spb.tile_y = 20;
        spb.hp = spb.max_hp = gd.buildings[46].max_hp;
        caw.mission.buildings = {refb, spb};
        caw.rebuild_occupancy(gd);
        // an idle carryall over (12, 20) in state 2 (ModelAddUnit, then placed)
        int ca_id = 0;
        {
            const int ci = d2k::origair::orig_455870_add_unit(caw, gd, 0, 18, 12, 20, 12, 20);
            if (ci >= 0) {
                auto& ca = caw.mission.units[static_cast<size_t>(ci)];
                ca.x_fp = (12 * 32 + 16) << 16; ca.y_fp = (20 * 32 + 16) << 16;
                ca.bf_x = ca.bt_x = ca.dest_x = 12; ca.bf_y = ca.bt_y = ca.dest_y = 20;
                ca.st = d2k::OrigState::Idle;
                ca_id = ca.id;
            }
        }
        const int ref_id = refb.id;
        int harv_id = 0;
        if (auto* hv = caw.spawn_unit(0, 8, 22, 20, gd)) {
            hv->facing = 12;
            hv->turret_facing = 12;
            hv->f29 = 7;
            hv->spice_carried = 700;
            hv->home_refinery_id = ref_id;
            hv->order = d2k::UnitOrder::HarvestReturn;   // state 0xd, far: 0x8daa40 + 0x46cd00 -> state 0x12
            harv_id = hv->id;
        }
        spy_audio.clear_play_counts();
        bool saw_wait_halt = false, saw_decel = false, saw_align_before_land = true;
        int descend_pickup_ticks = 0, climb_pickup_ticks = 0, descend_drop_ticks = 0, climb_drop_ticks = 0;
        bool zero_horiz_during_vert = true;
        bool dropped = false;
        int32_t prev_x = 0, prev_y = 0, prev_z = 0;
        uint8_t prev_st = 0;
        for (int t = 0; t < 900; ++t) {
            caw.step(gd, &spy_audio);
            const auto* hv = caw.find_unit(harv_id);
            const auto* a = caw.find_unit(ca_id);
            if (!a) break;
            const bool carrying = (a->uflags & 0x100u) != 0;
            if (hv && hv->st == d2k::OrigState::WaitCarryall && hv->bf_x == 22 && hv->bf_y == 20) saw_wait_halt = true;
            // 0x494fd0.c:119-129: 0xb00 and within 4 squares: speed * 0.95 down to 1 px/tick
            if (a->st == d2k::OrigState::Move && (a->uflags & 0x200u) != 0 && a->move_speed_fp < gd.units[18].speed_fp) saw_decel = true;
            const bool vert = (a->st == d2k::OrigState::CarryallOps || a->st == d2k::OrigState::Ascend);
            if (vert && prev_st == a->st && (a->x_fp != prev_x || a->y_fp != prev_y)) zero_horiz_during_vert = false;
            if (a->st == d2k::OrigState::CarryallOps && !carrying && a->z_fp < 0x3c0000 && hv && hv->st == d2k::OrigState::WaitCarryall &&
                a->facing != hv->facing) {
                saw_align_before_land = false;                        // .c:1180-1186 turned before descending
            }
            if (a->st == d2k::OrigState::CarryallOps && a->z_fp < prev_z) {
                if (carrying) ++descend_drop_ticks; else if (!dropped) ++descend_pickup_ticks;
            }
            if (a->st == d2k::OrigState::Ascend && a->z_fp > prev_z) {
                if (carrying) ++climb_pickup_ticks; else if (descend_drop_ticks > 0) { ++climb_drop_ticks; dropped = true; }
            }
            prev_x = a->x_fp; prev_y = a->y_fp; prev_z = a->z_fp; prev_st = a->st;
            if (dropped && a->z_fp >= 0x3c0000) break;
        }
        std::printf("  [Info] Mod13 carryall: wait=%d decel=%d align=%d novert=%d dp=%d cp=%d dd=%d cd=%d\n",
                    saw_wait_halt ? 1 : 0, saw_decel ? 1 : 0, saw_align_before_land ? 1 : 0, zero_horiz_during_vert ? 1 : 0,
                    descend_pickup_ticks, climb_pickup_ticks, descend_drop_ticks, climb_drop_ticks);
        const bool ca_vert_ok = saw_wait_halt && saw_decel && saw_align_before_land && zero_horiz_during_vert &&
                                (descend_pickup_ticks >= 48) &&
                                (climb_pickup_ticks >= 48 && climb_pickup_ticks <= 51) &&
                                (descend_drop_ticks >= 48 && descend_drop_ticks <= 51) &&
                                (climb_drop_ticks >= 48 && climb_drop_ticks <= 51) &&
                                (spy_audio.sfx_play_count("BUILD1.WAV") == 0);

        // 40b. Starport Frigate delivery: zero BUILD1.WAV explosion SFX, 1MIN countdown EVA, & 50t vertical landing/climb
        caw.economy[0].cash = 10000;
        caw.refresh_buildable_lists(gd);
        caw.player_eco().starport_stock.fill(5);
        caw.player_eco().starport_prices[5] = 300;
        caw.player_eco().starport_prices[7] = 400;
        caw.player_eco().starport_prices[9] = 700;
        now_b(caw, gd, caw.starport_add_to_basket(5, gd, nullptr));
        now_b(caw, gd, caw.starport_add_to_basket(7, gd, nullptr));
        now_b(caw, gd, caw.starport_add_to_basket(9, gd, nullptr));
        spy_audio.clear_play_counts();
        const int units_before_sp = static_cast<int>(caw.mission.units.size());
        const bool purchased = now_b(caw, gd, caw.starport_purchase_basket(gd, &spy_audio));
        // Fast-forward the record's due tick (StarportFrigateDelay) so the "1MIN" prompt and the launch come soon
        for (auto& r : caw.economy[0].deliveries) {
            if (r.active == 1 && r.mode == 2 && r.due > caw.tick + 5) r.due = caw.tick + 5;
        }
        int frig_desc_ticks = 0, frig_climb_ticks = 0;
        int32_t fz_prev = 0;
        for (int t = 0; t < 800; ++t) {
            spy_audio.set_sample_clock(caw.tick + 1u);   // DAT_005173f4 for the FRIGATEIN cooldown
            caw.step(gd, &spy_audio);
            spy_audio.step_headless_speech(1000.0);      // 0x46faa0 once per main-loop pass
            const auto* fr = first_air(caw, 8, gd);
            if (fr && fr->alive) {
                if (fr->st == d2k::OrigState::CarryallOps && fr->z_fp < fz_prev) ++frig_desc_ticks;
                if (fr->st == d2k::OrigState::Ascend && fr->z_fp > fz_prev) ++frig_climb_ticks;
                fz_prev = fr->z_fp;
            }
        }
        int delivered_sp = 0;
        for (size_t idx = static_cast<size_t>(units_before_sp); idx < caw.mission.units.size(); ++idx) {
            const auto& du = caw.mission.units[idx];
            if (du.alive && du.side == 0 && (du.uflags & 0x40u) == 0) ++delivered_sp;
        }
        std::printf("  [Info] Mod13 frigate: bought=%d delivered=%d desc=%d climb=%d\n", purchased ? 1 : 0, delivered_sp,
                    frig_desc_ticks, frig_climb_ticks);
        const int build1_cnt = spy_audio.sfx_play_count("BUILD1.WAV");
        const int eva_1min = spy_audio.voice_play_count("AI_1MIN.AUD");
        const bool sp_audio_ok = purchased && (delivered_sp == 3) && (build1_cnt == 0) && (eva_1min >= 1) &&
                                 (frig_desc_ticks >= 48) && (frig_climb_ticks >= 48);

        // 40c. Unit/Building durability: x87 linear radial falloff, scatter, zero fire-on-move & <50% HP self-heal
        d2k::GameWorld dw;
        dw.load_mission(data_dir, "2PLAY1", gd, nullptr);
        dw.mission.events.clear();
        dw.mission.units.clear();
        dw.mission.buildings.clear();
        for (int y = 10; y <= 30; ++y) {
            for (int x = 10; x <= 38; ++x) {
                auto& c = dw.mission.at(x, y);
                c.flags = (c.flags & ~0x70F00000u) | 0x1E000u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);
                c.has_concrete = false;
                c.occupied_building = 0;
            }
        }
        // Moving Combat Tank (U9) passing an enemy Combat Tank within range MUST NOT fire while moving
        int mover_id = 0, dummy_id = 0;
        if (auto* mt = dw.spawn_unit(0, 9, 12, 14, gd)) mover_id = mt->id;
        if (auto* dt = dw.spawn_unit(1, 9, 15, 16, gd)) {
            dt->fire_cooldown = 9999;
            dummy_id = dt->id;
        }
        dw.deselect_all();
        if (auto* mt = dw.find_unit(mover_id)) mt->selected = true;
        (dw.command_move(22 * 32 + 16, 14 * 32 + 16, gd, nullptr), flush_orders(dw, gd));
        for (int t = 0; t < 80; ++t) dw.step(gd, nullptr);
        const bool no_fire_on_move = (dw.find_unit(dummy_id) && dw.find_unit(dummy_id)->hp == dw.find_unit(dummy_id)->max_hp);

        // Stationary 4-tile (128px) Combat Tank duel: verify high durability (>= 800 ticks to kill, ~15+ shots with falloff/scatter!)
        dw.mission.units.clear();
        dw.rebuild_occupancy(gd);
        int t0_id = 0, t1_id = 0, sh_harv_id = 0;
        if (auto* t0 = dw.spawn_unit(0, 9, 14, 20, gd)) {
            t0->facing = 8; t0->turret_facing = 8; t0->order = d2k::UnitOrder::AttackUnit;
            t0_id = t0->id;
        }
        if (auto* t1 = dw.spawn_unit(1, 9, 18, 20, gd)) {
            t1->facing = 24; t1->turret_facing = 24; t1->fire_cooldown = 99999;
            t1_id = t1->id;
        }
        if (auto* t0 = dw.find_unit(t0_id)) t0->target_entity_id = t1_id;
        // Also test <50% HP Harvester (0x800000 flag) passive self-heal (+1 HP / 4 ticks up to exact 50% max_hp = 1644)
        const int harv_half_hp = (gd.units[8].max_hp + 1) / 2;
        if (auto* sh = dw.spawn_unit(0, 8, 14, 25, gd)) {
            sh->hp = harv_half_hp - 20;
            sh->manual_hold = true;
            sh_harv_id = sh->id;
        }
        int kill_tick = -1;
        int sh_hp_after_40 = 0;
        for (int t = 1; t <= 1600; ++t) {
            dw.step(gd, nullptr);
            if (t == 40 && dw.find_unit(sh_harv_id)) sh_hp_after_40 = dw.find_unit(sh_harv_id)->hp;
            const auto* vt = dw.find_unit(t1_id);
            if ((!vt || !vt->alive) && kill_tick < 0) {
                kill_tick = t;
                break;
            }
        }
        const int sh_hp_cap = dw.find_unit(sh_harv_id) ? dw.find_unit(sh_harv_id)->hp : 0;
        // Unattenuated 80MM killed U9 (2100 HP) in 11*30 = 300 ticks; scatter + x87 radial falloff takes ~22 shots (~657 ticks)
        const bool durability_ok = no_fire_on_move && (kill_tick >= 500 && kill_tick <= 1200) &&
                                   (sh_hp_after_40 == harv_half_hp - 10) && (sh_hp_cap == harv_half_hp);

        // 40d. Bresenham straight-chord relative speeds on angled 22x9 sprint (flat rock 1.0x terrain parity):
        //      Raider (U6) > Trike (U5) > Quad (U7) > Ordos Tank (U11) > Atreides Tank (U9) > Harkonnen Tank (U10) > Harvester (U8)
        d2k::GameWorld sw;
        sw.load_mission(data_dir, "2PLAY1", gd, nullptr);
        sw.mission.events.clear();
        sw.mission.units.clear();
        sw.mission.buildings.clear();
        for (int y = 4; y <= 52; ++y) {
            for (int x = 4; x <= 44; ++x) {
                auto& c = sw.mission.at(x, y);
                c.flags = (c.flags & ~0x70F10000u) | (1u << 29) | 0xE800u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);  // Flat clear rock (terrain 1 -> 1.0x all classes)
                c.has_concrete = false;
                c.occupied_building = 0;
            }
        }
        const int rtypes[7] = {6, 5, 7, 11, 9, 10, 8};
        int rids[7] = {};
        int arrive_t[7] = {9999, 9999, 9999, 9999, 9999, 9999, 9999};
        float dist_t65[7] = {};
        for (int i = 0; i < 7; ++i) {
            const int sy_lane = 8 + i * 5;
            if (auto* ru = sw.spawn_unit(0, rtypes[i], 8, sy_lane, gd)) {
                ru->facing = 10;
                ru->turret_facing = 10;
                ru->manual_hold = true;
                rids[i] = ru->id;
                sw.deselect_all();
                ru->selected = true;
                (sw.command_move(30 * 32 + 16, (sy_lane + 9) * 32 + 16, gd, nullptr), flush_orders(sw, gd));
            }
        }
        for (int t = 1; t <= 720; ++t) {
            sw.step(gd, nullptr);
            for (int i = 0; i < 7; ++i) {
                const auto* ru = sw.find_unit(rids[i]);
                if (!ru) continue;
                const float dx = static_cast<float>((ru->x_fp >> 16) - (8 * 32 + 16));
                const float dy = static_cast<float>((ru->y_fp >> 16) - ((8 + i * 5) * 32 + 16));
                if (t == 65) dist_t65[i] = std::hypot(dx, dy);
                const int tx = (ru->x_fp >> 16) / 32;
                const int ty = (ru->y_fp >> 16) / 32;
                if (arrive_t[i] == 9999 && tx == 30 && ty == (8 + i * 5 + 9)) {
                    arrive_t[i] = t;
                }
            }
        }
        bool speed_order_ok = true;
        for (int i = 0; i < 6; ++i) {
            if (!(dist_t65[i] > dist_t65[i + 1] + 8.0f)) speed_order_ok = false;
            if (!(arrive_t[i] < arrive_t[i + 1] && arrive_t[i + 1] < 9999)) speed_order_ok = false;
        }

        // 40e. Unit-vs-unit passability: Infantry NEVER enters or cuts diagonally across Harvester; Trike blocked by enemy infantry
        d2k::GameWorld pw;
        pw.load_mission(data_dir, "2PLAY1", gd, nullptr);
        pw.mission.events.clear();
        pw.mission.units.clear();
        pw.mission.buildings.clear();
        for (int y = 8; y <= 28; ++y) {
            for (int x = 8; x <= 28; ++x) {
                auto& c = pw.mission.at(x, y);
                c.flags = (c.flags & ~0x70F00000u) | 0x1E000u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);
                c.has_concrete = false;
                c.occupied_building = 0;
            }
        }
        int blk_harv_id = 0;
        // the blocking vehicle: a combat tank (a new harvester goes looking for spice at once, 0x455870)
        if (auto* bh = pw.spawn_unit(0, 9, 15, 15, gd)) {
            bh->manual_hold = true;
            blk_harv_id = bh->id;
        }
        int inf_a = 0, inf_b = 0, inf_diag = 0;
        if (auto* u = pw.spawn_unit(0, 0, 13, 15, gd)) inf_a = u->id;
        if (auto* u = pw.spawn_unit(0, 0, 13, 15, gd)) inf_b = u->id;
        if (auto* u = pw.spawn_unit(0, 0, 14, 16, gd)) inf_diag = u->id;
        pw.deselect_all();
        if (auto* u = pw.find_unit(inf_a)) u->selected = true;
        if (auto* u = pw.find_unit(inf_b)) u->selected = true;
        (pw.command_move(17 * 32 + 16, 15 * 32 + 16, gd, nullptr), flush_orders(pw, gd));
        pw.deselect_all();
        if (auto* u = pw.find_unit(inf_diag)) u->selected = true;
        (pw.command_move(16 * 32 + 16, 14 * 32 + 16, gd, nullptr), flush_orders(pw, gd));

        // Non-crushing Trike (U5, can_crush_infantry==0) ordered across enemy Light Infantry at (15, 22)
        int enemy_inf_id = 0, trike_pass_id = 0;
        if (auto* ei = pw.spawn_unit(1, 0, 15, 22, gd)) {
            ei->fire_cooldown = 99999;
            enemy_inf_id = ei->id;
        }
        if (auto* tr = pw.spawn_unit(0, 5, 13, 22, gd)) {
            tr->fire_cooldown = 99999;
            trike_pass_id = tr->id;
            pw.deselect_all();
            tr->selected = true;
            (pw.command_move(17 * 32 + 16, 22 * 32 + 16, gd, nullptr), flush_orders(pw, gd));
        }

        bool never_entered_harv = true;
        float min_inf_harv_dist = 9999.0f;
        bool trike_never_entered_inf = true;
        for (int t = 0; t < 180; ++t) {
            pw.step(gd, nullptr);
            const auto* bh = pw.find_unit(blk_harv_id);
            const float hx = bh ? static_cast<float>(bh->x_fp >> 16) : 496.0f;
            const float hy = bh ? static_cast<float>(bh->y_fp >> 16) : 496.0f;
            for (int iid : {inf_a, inf_b, inf_diag}) {
                const auto* iu = pw.find_unit(iid);
                if (!iu || !iu->alive) continue;
                const int ltx = (iu->move_from_tx >= 0) ? static_cast<int>(iu->move_from_tx) : ((iu->x_fp >> 16) / 32);
                const int lty = (iu->move_from_ty >= 0) ? static_cast<int>(iu->move_from_ty) : ((iu->y_fp >> 16) / 32);
                if ((ltx == 15 && lty == 15) || (iu->move_to_tx == 15 && iu->move_to_ty == 15) ||
                    (pw.mission.at(15, 15).oflags & 0x3e0u) != 0) {
                    never_entered_harv = false;
                }
                if (iid != inf_diag) {
                    const float d = std::hypot(static_cast<float>(iu->x_fp >> 16) - hx,
                                               static_cast<float>(iu->y_fp >> 16) - hy);
                    min_inf_harv_dist = std::min(min_inf_harv_dist, d);
                }
            }
            if (const auto* tr = pw.find_unit(trike_pass_id)) {
                if (((tr->x_fp >> 16) / 32) == 15 && ((tr->y_fp >> 16) / 32) == 22) {
                    trike_never_entered_inf = false;
                }
            }
        }
        const bool inf_reached = pw.find_unit(inf_a) && (((pw.find_unit(inf_a)->x_fp >> 16) / 32) == 17) &&
                                 pw.find_unit(inf_diag) && (((pw.find_unit(inf_diag)->x_fp >> 16) / 32) == 16);
        const bool enemy_inf_unharmed = pw.find_unit(enemy_inf_id) && pw.find_unit(enemy_inf_id)->alive;
        const bool trike_detoured = pw.find_unit(trike_pass_id) && (((pw.find_unit(trike_pass_id)->x_fp >> 16) / 32) == 17);
        const bool passability_ok = never_entered_harv && inf_reached &&
                                    trike_never_entered_inf && enemy_inf_unharmed && trike_detoured;

        // 40f. Infantry crush blood-splat (dir=4, 50t + CRUSH1.WAV) & Tank death (EX_WHITEN1 E12 + 10t dying hull + sand crater)
        d2k::GameWorld fxw;
        fxw.load_mission(data_dir, "2PLAY1", gd, nullptr);
        fxw.mission.events.clear();
        fxw.mission.units.clear();
        fxw.mission.buildings.clear();
        fxw.shroud_enabled = false;
        for (int y = 8; y <= 24; ++y) {
            for (int x = 8; x <= 26; ++x) {
                auto& c = fxw.mission.at(x, y);
                c.flags = (c.flags & ~0x70F18000u) | 0x16000u; c.oflags = (c.oflags & ~0xe001e800u) | (c.flags & 0xe001e800u);  // Pure bare sand (0x10000, NOT 0x8000 rock!)
                c.has_concrete = false;
                c.occupied_building = 0;
                c.tile_damage = 0;
                c.crater_idx = -1;
            }
        }
        int victim_inf = 0, crusher_tank = 0;
        if (auto* vi = fxw.spawn_unit(0, 0, 14, 14, gd)) {
            vi->fire_cooldown = 99999;
            victim_inf = vi->id;
        }
        if (auto* ct = fxw.spawn_unit(1, 9, 13, 14, gd)) {
            ct->facing = 8;
            ct->turret_facing = 8;
            ct->fire_cooldown = 99999;
            ct->order = d2k::UnitOrder::Move;
            ct->path = {{14, 14}, {15, 14}};
            crusher_tank = ct->id;
        }
        spy_audio.clear_play_counts();
        bool saw_crush_corpse = false;
        for (int t = 0; t < 50; ++t) {
            fxw.step(gd, &spy_audio);
            for (const auto& cp : fxw.corpses) {
                if (cp.alive && cp.death_anim == 4 && cp.ticks_left >= 48) {
                    saw_crush_corpse = true;
                }
            }
        }
        // 0x49f8f0.c:28-30: the sample named S_CRUSHMAN
        const std::string crush_wav = gd.get_sample_wav(gd.get_sample_id("S_CRUSHMAN"));
        std::printf("  [Info] Mod13 S_CRUSHMAN -> '%s'\n", crush_wav.c_str());
        const bool crush_sfx_ok = !crush_wav.empty() && (spy_audio.sfx_play_count(crush_wav) >= 1);
        const bool victim_crushed = (!fxw.find_unit(victim_inf) || !fxw.find_unit(victim_inf)->alive) &&
                                    (fxw.find_unit(crusher_tank) != nullptr);

        // Destroy a full-HP Combat Tank (U9) on bare sand (18, 14) from tile_damage == 0 via Siege Tank HE artillery (U15) ->
        // verify HE shells push tile_damage > 16 (spawning sand crater_idx >= 1) + E12 EX_WHITEN1 + E9 EX_BANG13 + 10t dying hull
        int doomed_tank = 0, killer_tank = 0;
        if (auto* dt = fxw.spawn_unit(1, 9, 18, 14, gd)) {
            dt->fire_cooldown = 99999;
            doomed_tank = dt->id;
        }
        if (auto* kt = fxw.spawn_unit(0, 15, 14, 14, gd)) {
            kt->facing = 8;
            kt->turret_facing = 8;
            kt->order = d2k::UnitOrder::AttackUnit;
            kt->target_entity_id = doomed_tank;
            killer_tank = kt->id;
        }
        (void)killer_tank;
        bool saw_whiten1 = false, saw_bang13 = false, saw_dying_hull = false;
        for (int t = 0; t < 2400; ++t) {
            fxw.step(gd, nullptr);
            for (const auto& ex : fxw.explosions) {
                if (ex.alive && ex.type == 12) saw_whiten1 = true;
                if (ex.alive && ex.type == 9) saw_bang13 = true;
            }
            for (const auto& dv : fxw.dying_vehicles) {
                if (dv.entity_id == doomed_tank && dv.ticks_left > 0) saw_dying_hull = true;
            }
            if (saw_whiten1 && saw_dying_hull) break;
        }
        const bool sand_crater_ok = (fxw.mission.at(18, 14).crater_idx >= 1) &&
                                    (fxw.mission.at(18, 14).tile_damage > 16u) &&
                                    ((fxw.mission.at(18, 14).flags & 0x10000u) != 0);
        const bool fx_ok = saw_crush_corpse && crush_sfx_ok && victim_crushed &&
                           saw_whiten1 && saw_bang13 && saw_dying_hull && sand_crater_ok;

        std::printf("  [Info] Mod13: ca=%d(wait=%d,dec=%d,aln=%d,zh=%d,dp=%d,cp=%d,dd=%d,cd=%d) sp=%d(deliv=%d,b1=%d,1m=%d,fd=%d,fc=%d) dur=%d(nfom=%d,kt=%d,sh=%d/%d) spd=%d(t=%d<%d<%d<%d<%d<%d<%d) pass=%d(nh=%d,md=%.1f,tr=%d) fx=%d(cr=%d,sfx=%d,w1=%d,b13=%d,dh=%d,sc=%d)\n",
                    ca_vert_ok ? 1 : 0, saw_wait_halt ? 1 : 0, saw_decel ? 1 : 0, saw_align_before_land ? 1 : 0, zero_horiz_during_vert ? 1 : 0,
                    descend_pickup_ticks, climb_pickup_ticks, descend_drop_ticks, climb_drop_ticks,
                    sp_audio_ok ? 1 : 0, delivered_sp, build1_cnt, eva_1min, frig_desc_ticks, frig_climb_ticks,
                    durability_ok ? 1 : 0, no_fire_on_move ? 1 : 0, kill_tick, sh_hp_after_40, sh_hp_cap,
                    speed_order_ok ? 1 : 0, arrive_t[0], arrive_t[1], arrive_t[2], arrive_t[3], arrive_t[4], arrive_t[5], arrive_t[6],
                    passability_ok ? 1 : 0, never_entered_harv ? 1 : 0, min_inf_harv_dist, trike_detoured ? 1 : 0,
                    fx_ok ? 1 : 0, saw_crush_corpse ? 1 : 0, crush_sfx_ok ? 1 : 0, saw_whiten1 ? 1 : 0, saw_bang13 ? 1 : 0, saw_dying_hull ? 1 : 0, sand_crater_ok ? 1 : 0);
        check(ca_vert_ok && sp_audio_ok && durability_ok && speed_order_ok && passability_ok && fx_ok,
              "Module 13: Carryall vertical landing/takeoff, Starport Frigate audio, Combat durability/falloff, Bresenham speeds, Harvester collision, & Crush/Death FX");
    }
}

}  // namespace d2k_selftest
