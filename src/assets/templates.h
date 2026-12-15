#pragma once

#include "assets/r16.h"

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace d2k {

struct UnitTemplate {
    std::string name;
    std::string template_name;      // exact per-template name from Templates.bin +97596
    uint8_t side_mask = 0x7F;       // +0x00
    uint8_t unit_group = 0;         // +0x01
    uint8_t armour_type = 0;        // +0x02 (index into ARMOUR.BIN)
    uint8_t turn_rate_delay = 0;    // +0x03 (ticks per 32-step body turn; 0=every tick)
    int32_t max_hp = 0;             // +0x04
    int32_t speed_fp = 0;           // +0x08 (16.16 px/tick)
    int8_t primary_weapon = -1;     // +0x0c
    int8_t secondary_weapon = -1;   // +0x0d
    uint8_t rate_of_fire = 30;      // +0x0e (ticks between shots — exact uint8_t!)
    uint8_t turret_turn_delay = 0;  // +0x0f (ticks per 32-step turret turn)
    uint8_t sight_range = 3;        // +0x10 (tiles, 0..7)
    uint8_t is_infantry = 0;        // +0x11
    int32_t body_art = -1;          // +0x14
    int32_t turret_art = -1;        // +0x18
    int32_t cost = 0;               // +0x1c
    int32_t build_speed = 0;        // +0x20 (progress/tick out of 23040)
    uint8_t tech_level = 0;         // +0x24
    uint8_t starport_available = 0; // +0x25 (1 = sold at CHOAM Starport)
    uint8_t has_independent_turret = 0; // +0x26
    uint8_t upgrade_req = 0;        // +0x27 (required producer building upgrade level)
    int32_t prereq1_bldg_grp = -1;  // +0x28 (signed int32 prerequisite 1 / producer building_group)
    uint8_t producer_group = 0;     // +0x28 low byte convenience alias
    uint8_t build_side_mask = 0x7F; // +0x2c
    uint8_t behavior = 0;           // +0x2d (1=Harvester, 2=Carryall, 3=Engineer, 4=Saboteur, 5=Worm, 6=MCV, ...)
    uint8_t is_crushable = 0;       // +0x2e
    int8_t death_explosion = -1;    // +0x2f (index into explosions, -1=none)
    int32_t prereq2_bldg_grp = -1;  // +0x30 (signed int32 second prerequisite building_group, e.g. 17=RepairPad, 18=IX)
    uint8_t is_repairable_vehicle = 0; // +0x34
    uint8_t can_crush_infantry = 0; // +0x35
    uint8_t size_class = 0;         // +0x36
    uint8_t barrel_length_idx = 0;  // +0x37
    uint32_t default_unit_flags = 0;// +0x38 (0x8000=turret fire while moving, 0x800000=special vehicle)
    uint8_t angle_lut[32] = {};     // +0x3c..+0x5b
    std::array<std::array<int32_t, 3>, 3> select_voices{}; // +0x5c..+0x7f [house][variant]
    std::array<std::array<int32_t, 3>, 3> order_voices{};  // +0x80..+0xa3 [house][variant]
    int32_t voice_priority = 0;     // +0xa4
    int8_t muzzle_flash_explosion = -1; // +0xa8
    uint8_t veh_class = 0;          // +0xa9 (SPEED.BIN class: 0=Inf, 1=Tracked, 2=Wheeled, 3=Flying)
    uint8_t raw_veh_class = 0;      // +0xa9 unclamped
    uint8_t is_multiplayer_only = 0;// +0xaa (1 = Thumper/Grenadier/StealthRaider/MP Sardaukar)
    uint8_t terrain_restriction = 0;// +0xad
    uint8_t raw[256] = {};
};

struct BuildingTemplate {
    std::string name;
    std::string template_name;      // exact per-template name from Templates.bin +46196
    int32_t max_hp = 0;             // +0x00
    uint8_t side_mask = 0x7F;       // +0x04
    uint8_t armour_type = 2;        // +0x05
    uint8_t turret_turn_delay = 0;  // +0x06
    uint8_t rate_of_fire = 35;      // +0x07
    int32_t screen_shake_on_destroy = 0; // +0x08
    int8_t primary_weapon = -1;     // +0x0c
    int8_t secondary_weapon = -1;   // +0x0d
    uint8_t sight_range = 3;        // +0x0e
    uint8_t has_turret_weapon = 0;  // +0x0f
    std::array<uint8_t, 4> tech_levels{0, 255, 255, 255}; // +0x10..+0x13 (base + 3 upgrade tiers)
    uint8_t tech_level = 0;         // +0x10 alias
    uint8_t upgrade1_tech = 255;    // +0x11 alias
    uint8_t upgrade2_tech = 255;    // +0x13 alias
    int32_t art_group = -1;         // +0x14
    int32_t turret_art_group = -1;  // +0x18
    std::array<int32_t, 4> costs{}; // +0x1c..+0x2b (base + 3 upgrade tiers)
    int32_t cost = 0;               // +0x1c alias
    int32_t upgrade_cost = 0;       // +0x20 alias
    std::array<int32_t, 4> build_speeds{}; // +0x2c..+0x3b (base + 3 upgrade tiers)
    int32_t build_speed = 30;       // +0x2c alias
    int32_t power_delta = 0;        // +0x3c (negative=produces, positive=consumes)
    int32_t prereq1 = -1;           // +0x40 (required building_group ID)
    uint8_t build_side_mask = 0x7F; // +0x44
    uint8_t prereq1_upgrade_req = 0;// +0x45 (required upgrade level on prereq1)
    int32_t prereq2 = -1;           // +0x48 (optional second building_group ID)
    uint8_t prereq2_side_mask = 0x7F;   // +0x4c
    uint8_t prereq2_upgrade_req = 0;    // +0x4d
    uint8_t requires_power = 0;     // +0x4e
    int8_t death_explosion = -1;    // +0x4f (58=EX_BLDG, 48=EX_WALL, -1=none)
    uint32_t foundation_mask = 1;   // +0x50 (4x4 visual/concrete pad mask for non-concrete buildings)
    uint32_t impassable_mask = 1;   // +0x54 (4x4 solid collision mask; concrete footprint when behavior==15)
    uint32_t footprint_mask = 1;    // +0x54 compatibility alias
    uint32_t default_bldg_flags = 0;// +0x58 (0x10=loop anim2, 0x40=has anim2, 0x200=smoke/saboteur/survivor, 0x400=capturable, 0x200000=y-sort -32px, 0x400000=concrete-exempt, 0x800000=additive anim2)
    uint8_t behavior = 0;           // +0x5c (2=CY, 4=Ref, 5=Silo, 7=LF, 8=HF, 11=Bar, 14=Wall, 15=Conc, 16=Turret)
    uint8_t build_icon_priority = 0;// +0x5d
    uint8_t build_spacing = 0;      // +0x5e
    uint8_t size_class = 0;         // +0x5f
    std::array<int8_t, 4> raw_60{}; // +0x60..+0x63 dual union bytes
    int8_t turret_offset_x = 0;     // +0x60 when has_turret_weapon != 0
    int8_t turret_offset_y = 0;     // +0x61 when has_turret_weapon != 0
    int8_t exit_dx = 0;             // +0x60 when has_turret_weapon == 0
    int8_t exit_dy = 0;             // +0x61 when has_turret_weapon == 0
    int8_t rally_dx = 0;            // +0x62 when has_turret_weapon == 0 (or HK Palace launch X = 60)
    int8_t rally_dy = 0;            // +0x63 when has_turret_weapon == 0 (or HK Palace launch Y = -9)
    std::array<uint8_t, 32> turret_angle_lut{}; // +0x64..+0x83
    uint8_t anim2_frame_delay = 3;  // +0x85
    uint8_t y_pixel_offset = 0;     // +0x86 (height_px = foundation_h * 32)
    uint8_t height_px = 32;         // +0x86
    uint8_t width_px = 32;          // +0x87
    uint8_t building_group = 0;     // +0x88 (0..23 exact building group ID!)
    uint8_t anim1_split = 0;        // +0x89 (frame where real body/foundation reveal under anim1)
    uint8_t anim1_group = 0;        // +0x8a (index into building_anim1[100][42])
    uint8_t anim2_group = 0;        // +0x8b (index into building_anim2[100][42]; gated by default_bldg_flags & 0x40)
    int8_t muzzle_flash_explosion = -1; // +0x8c
    int8_t terrain_restriction = 0; // +0x8d (0x8d8ac0/0x8d9690 custom placement terrain rule; 0 = 0x8000 rock)
    int8_t build_distance = 0;      // +0x8e (0x8d8ac0/0x8d9190 custom adjacency range; 0 -> default 2 tiles)
    uint8_t foundation_w = 1;
    uint8_t foundation_h = 1;
    uint8_t impassable_w = 1;
    uint8_t impassable_h = 1;
    uint8_t tiles_w = 1;
    uint8_t tiles_h = 1;
    uint8_t raw[268] = {};

    uint32_t placement_mask() const {
        return (behavior == 15) ? impassable_mask : foundation_mask;
    }
    bool has_anim2() const { return (default_bldg_flags & 0x40u) != 0; }
    bool loops_anim2() const { return (default_bldg_flags & 0x10u) != 0; }
    bool additive_anim2() const { return (default_bldg_flags & 0x800000u) != 0; }
};

struct WeaponTemplate {
    std::string name;
    int32_t speed_fp = 0;           // +0x00 (16.16 px/tick; >= 300.0 = hitscan)
    int32_t damage = 0;             // +0x04
    uint32_t flags = 0;             // +0x08 (0x10=trail, 0x20=homing, 0x800=sonic, 0x1000=wall-blocked)
    int32_t fire_sound_id = -1;     // +0x0c
    int8_t art_group = -1;          // +0x10
    int8_t explosion_type = -1;     // +0x11
    int8_t trail_explosion = -1;    // +0x12
    uint8_t anim_frame_delay = 1;   // +0x13
    uint8_t can_target_air = 0;     // +0x14 (1 on W12 Rocket Turret & W14 Missile Tank)
    uint8_t warhead_type = 0;       // +0x15
    int32_t range_px = 96;          // +0x18 (pixels!)
    uint8_t raw[28] = {};           // the 0x1c bytes of Templates.bin (0x782068 + w * 0x1c) as loaded
};

struct ExplosionTemplate {
    std::string name;
    uint8_t art_group = 0;          // +0x00
    uint8_t flicker_bitmask = 0;    // +0x01
    int32_t sound_id = -1;          // +0x04
    uint8_t raw[8] = {};            // the 8 bytes of Templates.bin (0x781e58 + e * 8) as loaded
};

// 80-byte bin/VARS.BIN (0x4544e0) + rules.ini [Vars] (0x8d3ff0)
struct GameVars {
    int32_t harvest_unload_delay = 60;         // +0x00 (0x6b8818)
    int32_t harvest_blob_value = 100;          // +0x04 (0x6b881c)
    int32_t harvest_load_spice_delay = 60;     // +0x08 (0x6b8820)
    int32_t starport_update_delay = 1500;      // +0x0c (0x6b8824)
    int32_t starport_stock_increase_delay = 1500; // +0x10 (0x6b8828)
    int32_t starport_stock_increase_prob = 10; // +0x14 (0x6b882c)
    int32_t starport_cost_variation_pct = 25;  // +0x18 (0x6b8830)
    int32_t starport_frigate_delay = 1500;     // +0x1c (0x6b8834)
    int32_t refinery_explosion_offset_x = 62;  // +0x20 (0x6b8838)
    int32_t refinery_explosion_offset_y = -79; // +0x24 (0x6b883c)
    int32_t harvester_drive_distance = 64;     // +0x28 (0x6b8840)
    int32_t repair_drive_distance = 64;        // +0x2c (0x6b8844)
    int32_t building_repair_value = 12;        // +0x30 (0x6b8848)
    int32_t unit_repair_value = 8;             // +0x34 (0x6b884c)
    int32_t single_player_delay = 2;           // +0x38 (0x6b8850, seconds)
    uint8_t number_of_fremen = 2;              // +0x3c (0x6b8854)
    uint8_t sandworm_appetite = 3;             // +0x3d (0x6b8855)
    uint8_t sandworm_initial_sleep = 50;       // +0x3e (0x6b8856)
    uint8_t sandworm_fed_sleep = 40;           // +0x3f (0x6b8857)
    uint8_t sandworm_shot_sleep = 90;          // +0x40 (0x6b8858)
    uint8_t number_of_crates = 1;              // +0x41 (0x6b8859)
    uint8_t crates_per_player = 0;             // +0x42 (0x6b885a)
    uint8_t devastator_explode_delay = 100;    // +0x43 (0x6b885b)
    int32_t ignore_distance = 8;               // +0x44 (0x6b885c, exact VARS.BIN = 8)
    int32_t crate_cash = 1000;                 // +0x48 (0x6b8860)
    uint8_t show_warnings = 1;                 // +0x4c (0x6b8864)
    uint8_t death_hand_accuracy = 3;           // +0x4d (0x6b8865)

    // Patch 1.06 rules.ini [Vars] extensions (0x8d3ff0 / 0x986110..0x98612a)
    bool infinite_spice = false;
    uint8_t infantry_release_limit = 4;
    uint8_t infantry_release_chance = 5;
    bool buildings_always_need_prerequisites = false;
    bool return_credits_to_spice_storage = false;
    bool intervals_are_off_by_one_tick = true;
    int32_t guard_mode_radius = 192;
    bool always_show_radar = false;
    int32_t cost_percentage_easy = 75;
    int32_t cost_percentage_hard = 125;
    int32_t build_speed_percentage_easy = 125;
    int32_t build_speed_percentage_hard = 75;
    bool uncloak_remaining_stealth_unit = true;
    uint8_t max_chat_messages = 5;
    bool show_neutral_become_hostile_msg = true;
};

// 33-byte record per building from bin/BUILEXP.BIN (0x46ad80)
struct BuilExpRecord {
    uint8_t count = 0;
    std::array<int8_t, 8> offset_x{};
    std::array<int8_t, 8> offset_y{};
    std::array<uint8_t, 8> explosion_type{};
    std::array<uint8_t, 8> period{};
};

// 5-byte entry from bin/TECHPOS.BIN (10 tech levels x 10 unit slots, 0x454e00)
struct TechPosEntry {
    uint8_t at_unit_grp = 0xFF;
    uint8_t hk_unit_grp = 0xFF;
    uint8_t or_unit_grp = 0xFF;
    int8_t dx = 0;
    int8_t dy = 0;
};

// 86-byte gSpecialIndices chunk from Templates.bin +132596 (0x6d60d8..0x6d612d)
struct SpecialIndices {
    int8_t ugrp_carryall = 16;
    int8_t bgrp_barracks = 4;
    int8_t bgrp_sietch = -1;
    int8_t bgrp_light_factory = 13;
    int8_t bgrp_heavy_factory = 15;
    int8_t bgrp_high_tech = 12;
    int8_t bgrp_at_high_tech = 11;
    int8_t bgrp_refinery = 7;
    int8_t bgrp_barrel = -1;
    int8_t bgrp_scenery = -1;
    int8_t bgrp_at_palace = 19;
    int8_t bgrp_hk_palace = 20;
    int8_t bgrp_or_palace = 21;
    int8_t bgrp_concrete = 1;
    uint8_t unit_frigate = 26;
    uint8_t unit_mcv = 12;
    uint8_t unit_harvester = 8;
    uint8_t unit_carryall = 19;
    uint8_t unit_ornithopter = 20;
    uint8_t unit_death_hand = 24;
    uint8_t unit_saboteur = 23;
    uint8_t unit_fremen = 21;
    uint8_t wart_barrel = 27;
    uint8_t wart_crate = 29;
    uint8_t wart_sarddeath = 28;
    std::array<uint8_t, 24> wart_debris{};
    uint8_t num_debris = 0;
    uint8_t weap_spice_expl = 21;
    uint8_t weap_devastator = 18;
    uint8_t weap_sard_or_gren = 0;
    uint8_t exp_crate_reveal = 53;
    uint8_t exp_cash = 36;
    uint8_t exp_crate_nomap = 54;
    uint8_t exp_crate_stealth = 55;
    uint8_t exp_puff = 26;
    uint8_t exp_whiten1 = 12;
    uint8_t exp_smoke3 = 11;
    uint8_t exp_flash = 13;
    uint8_t exp_dhm = 47;
    uint8_t exp_deathhand = 56;
    uint8_t exp_spicebloom = 57;
    uint8_t exp_harv = 0;
    std::array<uint8_t, 8> exp_harvdust{28, 29, 30, 31, 32, 33, 34, 35};
    std::array<uint8_t, 6> exp_wormsn{20, 21, 22, 23, 24, 25};
    uint8_t exp_thpuff = 27;
    uint8_t exp_ref = 49;
    std::array<uint8_t, 3> exp_devspark{50, 51, 52};
    uint8_t exp_devdeath = 38;
    uint8_t bldg_concrete = 4;
    uint8_t raw[86] = {};
};

struct WarheadTemplate {
    std::string name;
    std::array<uint8_t, 12> dmg_mult{};  // percentage (0..100+) per armour_type
    uint32_t radius = 15;                // splash radius in pixels
    uint8_t infdeath = 0;
};

struct GameData {
    // 8 houses x 16 RGB555 shades from bin/COLOURS.BIN
    std::array<std::array<uint16_t, 16>, 8> house_colours{};

    // 1000 entries from bin/TILEDATA.BIN
    std::array<uint32_t, 1000> tiledata{};

    // ARMOUR.BIN
    uint8_t num_warheads = 0;
    uint8_t num_armours = 0;
    std::array<WarheadTemplate, 30> warheads{};
    std::array<std::string, 12> armour_names{};
    std::array<uint8_t, 600> armour_raw{};   // ARMOUR.BIN bytes 0..599 = the 30 x 20 warhead records (0x790550)
    std::array<uint8_t, 384> speed_raw{};    // SPEED.BIN = the float table 0x795128 (read raw by event 0x9b)
    uint8_t num_building_groups = 0;         // Templates.bin byte 133138 -> DAT_006e5850
    uint8_t num_unit_groups = 0;             // Templates.bin byte 133139 -> DAT_006d9b50

    // SPEED.BIN: 8 terrain speed groups x 4 vehicle classes (Infantry, Tracked, Wheeled, Flying)
    std::array<std::array<float, 4>, 8> speed_table{};
    std::array<std::array<int32_t, 4>, 8> speed_table_q16{};

    // CIRCLES.BIN: shroud reveal bitmasks for radius 0..7 (0=reveal, 0xFF=keep)
    std::array<std::vector<uint8_t>, 8> shroud_circles{};

    // Templates from bin/Templates.bin
    uint8_t num_units = 0;
    uint8_t num_buildings = 0;
    uint8_t num_weapons = 0;
    uint8_t num_explosions = 0;
    int32_t num_unit_art = 0;
    int32_t num_building_art = 0;
    int32_t num_weapon_art = 0;
    int32_t num_explosion_art = 0;

    std::array<int32_t, 90> unit_art_variants{};
    std::array<int32_t, 90> unit_art_directions{};
    std::array<int32_t, 120> building_art_frames{};
    std::array<int32_t, 64> weapon_art_frames{};
    std::array<int32_t, 64> explosion_art_frames{};
    std::array<uint32_t, 64> explosion_default_flags{};
    std::array<uint8_t, 100> building_anim1_frames{};
    std::array<uint8_t, 100> building_anim2_frames{};

    SpecialIndices special_indices{};
    GameVars base_vars{};
    mutable GameVars vars{};
    std::array<BuilExpRecord, 100> builexp{};
    std::array<std::array<TechPosEntry, 10>, 10> techpos{};

    std::vector<UnitTemplate> units;
    std::vector<BuildingTemplate> buildings;
    std::vector<WeaponTemplate> weapons;
    std::vector<ExplosionTemplate> explosions;

    // Loaded R16 archives
    ArchiveR16 data_r16;
    ArchiveR16 mouse_r16;
    UiArchiveR16 ui_r16;
    RawImage16 uibb_r16;
    // Authentic 104x110 House radar offline emblems (UI_GFX/ATLOGO.BMP, HKLOGO.BMP, ORLOGO.BMP)
    std::array<RawImage16, 3> radar_logos;

    // Bound sprite pointers from DATA.R16 (Port of FUN_004606d0)
    const SpriteR16* place_yellow = nullptr;             // DAT_00786fe8 (valid bare rock)
    const SpriteR16* place_red = nullptr;                // DAT_00795440 (invalid tile)
    const SpriteR16* place_green = nullptr;              // DAT_006e5854 (valid concrete)
    const SpriteR16* repair_wrench = nullptr;            // DAT_006dc468 (blinking repair wrench)
    const SpriteR16* empty_icon_sprite = nullptr;        // DAT_006d60d0
    const SpriteR16* sel_corner_tl = nullptr;            // DAT_007951c8
    const SpriteR16* sel_corner_tr = nullptr;            // DAT_00795338
    const SpriteR16* sel_corner_bl = nullptr;            // DAT_0078fb28
    const SpriteR16* sel_corner_br = nullptr;            // DAT_0078fb2c
    const SpriteR16* selection_brackets[6] = {};         // DAT_00789198[6]
    const SpriteR16* spice_pip_empty = nullptr;          // DAT_006d8d88
    const SpriteR16* spice_pip_full = nullptr;           // DAT_006d8d8c
    const SpriteR16* group_digits[10] = {};              // DAT_006e2df0[10]
    const SpriteR16* credit_digits[11] = {};             // DAT_006e5720[11] (0..9 + blank)
    const SpriteR16* shroud_sprites[64] = {};            // DAT_00795028[64]
    const SpriteR16* crate_sprites[8] = {};              // DAT_007951a8[8] (authentic Skirmish crate sprites!)
    const SpriteR16* primary_star_green = nullptr;       // DAT_00782058 (16x16 green star on Primary building!)
    const SpriteR16* star_yellow = nullptr;              // DAT_0078205c
    const SpriteR16* guard_arrow_green = nullptr;        // DAT_00782060 (green arrow on Guard units!)
    const SpriteR16* arrow_yellow = nullptr;             // DAT_00782064
    const SpriteR16* crater_sprites[2][32] = {};         // DAT_006d7be8..
    const SpriteR16* stealth_shimmer[16] = {};           // DAT_00786d50[16]
    const SpriteR16* unstealt_masks[12] = {};            // DAT_006dc018[12] (12-frame 64x64 cloak transition masks)
    const SpriteR16* empty_unit_icons[10] = {};          // DAT_006e5858[10]
    const SpriteR16* working_icon = nullptr;             // DAT_00789194
    int ex_puff_type = -1;                               // DAT_006d6110._1_1_ (EX_PUFF move-click sand puff!)
    // unit_sprites[art_group][variant][dir] -> max 90 * 35 * 32
    std::vector<const SpriteR16*> unit_sprites;
    // building_foundation[art_group], building_body[art_group][frame], building_damaged[art_group][frame]
    std::array<const SpriteR16*, 120> building_foundation{};
    std::array<std::array<const SpriteR16*, 32>, 120> building_body{};
    std::array<std::array<const SpriteR16*, 32>, 120> building_damaged{};
    // building build-up & active anims (DAT_00782aa8 & DAT_00716b00)
    std::array<std::array<const SpriteR16*, 42>, 100> building_anim1{};
    std::array<std::array<const SpriteR16*, 42>, 100> building_anim2{};
    // weapon_sprites[weapon_art][frame], explosion_sprites[exp_art][frame]
    std::array<std::array<const SpriteR16*, 32>, 64> weapon_sprites{};
    std::array<std::array<const SpriteR16*, 40>, 64> explosion_sprites{};
    // Sidebar icons
    std::vector<const SpriteR16*> unit_icons;
    std::vector<const SpriteR16*> building_icons;
    // 327 exact sound sample names & symbolic S_* / C_* keys from UI_DATA/samples.uib
    std::vector<std::string> sample_names;
    std::unordered_map<std::string, int> sample_key_to_id;
    // 1,429 localized strings & briefings from UI_DATA/Text.UIB
    std::vector<std::string> text_uib_values;
    std::unordered_map<std::string, std::string> text_uib_map;
    std::unordered_map<std::string, std::string> text_uib_lower_map;
    // 51 exact UI palette entries from UI_DATA/colours.uib (packed 0xAARRGGBB, AA=0xFF opaque, 0x00 transparent)
    std::unordered_map<std::string, uint32_t> ui_colours;

    std::string get_text_by_id(size_t id) const {
        if (id >= text_uib_values.size()) return {};
        return text_uib_values[id];
    }
    std::string get_text(const std::string& key) const {
        auto it = text_uib_map.find(key);
        if (it != text_uib_map.end()) return it->second;
        std::string low = key;
        for (char& c : low) {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        }
        auto it2 = text_uib_lower_map.find(low);
        return (it2 != text_uib_lower_map.end()) ? it2->second : std::string{};
    }
    uint32_t get_ui_colour(const std::string& name, uint32_t fallback = 0xFFCFA76Fu) const {
        std::string low = name;
        for (char& c : low) {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        }
        auto it = ui_colours.find(low);
        return (it != ui_colours.end()) ? it->second : fallback;
    }
    std::string unit_display_name(int unit_type) const;
    std::string building_display_name(int bldg_type) const;

    int get_sample_id(const std::string& key) const {
        std::string up = key;
        for (char& c : up) {
            if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        }
        auto it = sample_key_to_id.find(up);
        return (it != sample_key_to_id.end()) ? it->second : -1;
    }

    std::string get_sample_name(int sound_id) const {
        if (sound_id < 0 || sound_id >= static_cast<int>(sample_names.size())) {
            return {};
        }
        return sample_names[sound_id];
    }

    std::string get_sample_name_by_key(const std::string& key) const {
        return get_sample_name(get_sample_id(key));
    }

    std::string sample_wav_by_key(const std::string& key) const { return get_sample_wav(get_sample_id(key)); }

    std::string get_sample_wav(int sound_id) const {
        if (sound_id < 0 || sound_id >= static_cast<int>(sample_names.size()) || sample_names[sound_id].empty()) {
            return {};
        }
        return sample_names[sound_id] + ".WAV";
    }

    const SpriteR16* get_unit_sprite(int art_group, int variant, int dir) const {
        if (art_group < 0 || art_group >= 90 || variant < 0 || variant >= 35 || dir < 0 || dir >= 32) {
            return nullptr;
        }
        return unit_sprites[(art_group * 35 + variant) * 32 + dir];
    }

    int calc_damage(int weapon_id, uint8_t target_armour) const;

    bool load_all(const std::string& data_dir);
    bool load_rules_ini(const std::string& rules_path);
    void reset_mission_vars(const std::string& ini_path = {}) const;
};

}  // namespace d2k
