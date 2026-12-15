#include "assets/mission.h"
#include "game/orig_map.h"
#include "game/save_load.h"
#include "game/original_tables.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace d2k {

namespace {

std::string find_file_icase(const std::string& dir, const std::string& filename) {
    namespace fs = std::filesystem;
    std::string direct = dir + "/" + filename;
    if (fs::exists(direct)) return direct;

    std::string target = filename;
    std::transform(target.begin(), target.end(), target.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        std::string name = entry.path().filename().string();
        std::string low = name;
        std::transform(low.begin(), low.end(), low.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (low == target) return entry.path().string();
    }
    return direct;
}

std::string read_cstr_fixed(const uint8_t* ptr, size_t max_len) {
    size_t len = 0;
    while (len < max_len && ptr[len] != '\0') ++len;
    return std::string(reinterpret_cast<const char*>(ptr), len);
}

std::string trim_ws(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

void parse_condition_28(const uint8_t* c, MissionCondition& mc) {
    std::memcpy(mc.raw.data(), c, 28);
    std::memcpy(&mc.arg0, c + 0x00, 4);
    std::memcpy(&mc.arg1, c + 0x04, 4);
    std::memcpy(&mc.arg2, c + 0x08, 4);
    mc.x = c[0x0c];   // exact uint8_t tile X (0x8e6290.c:83)
    mc.x2 = c[0x0d];  // second tile X (0x8e6290.c:92)
    mc.coord_var_mask = c[0x0e];
    mc.field_var_mask = c[0x0f];
    mc.y = c[0x10];   // exact uint8_t tile Y (0x8e6290.c:88)
    mc.y2 = c[0x11];
    mc.ext_ops = {c[0x11], c[0x12], c[0x13]};
    std::memcpy(&mc.threshold, c + 0x14, 4);
    std::memcpy(&mc.base_tick, c + 0x14, 4);
    mc.side = c[0x18];
    mc.type = c[0x19];
    mc.bldg_type = c[0x1a];
    mc.unit_type = c[0x1b];
    // 0x8d5fb0.c:109-120 resets base_tick on INTERVAL (2), TIMER (3), & RANDOMINTERVAL (11) and zeroes arg2 on FLAG (9) at mission start
    if (mc.type == 2 || mc.type == 3 || mc.type == 11) {
        mc.base_tick = 0;
    }
    if (mc.type == 9) {
        mc.arg2 = 0;
        mc.flag_value = false;
    } else {
        mc.flag_value = false;
    }
    mc.run_count = 0;
}

void parse_event_72(const uint8_t* e, MissionEvent& me) {
    std::memcpy(me.raw.data(), e, 72);
    me.x = e[0x00];  // exact uint8_t tile X (0x8e51e0.c:72)
    me.x_ext = {e[0x01], e[0x02], e[0x03]};
    me.y = e[0x04];  // exact uint8_t tile Y (0x8e51e0.c:76)
    me.y_ext = {e[0x05], e[0x06], e[0x07]};
    std::memcpy(&me.value, e + 0x08, 4);
    me.num_conds = std::min<uint8_t>(e[0x0c], 12);  // 0x8e5da0.c checks 0..11
    me.type = e[0x0d];
    me.num_units = e[0x0e];
    me.side = e[0x0f];
    me.side2 = e[0x10];
    me.allegiance = e[0x11];
    me.deploy_action = e[0x12];
    std::memcpy(me.cond_ids.data(), e + 0x13, 14);
    me.coord_var_mask = e[0x1f];
    me.field_var_mask = e[0x20];
    std::memcpy(me.cond_neg.data(), e + 0x21, 14);
    me.filter_skip = e[0x2d];
    me.event_flags = e[0x2e];
    std::memcpy(me.unit_types.data(), e + 0x2f, 20);
    std::memcpy(&me.msg_id, e + 0x44, 4);
    me.fired = (me.event_flags & 0x02u) != 0;
}

}  // namespace

void pack_raw(MissionCondition& mc) {
    uint8_t* c = mc.raw.data();
    std::memcpy(c + 0x00, &mc.arg0, 4);
    std::memcpy(c + 0x04, &mc.arg1, 4);
    std::memcpy(c + 0x08, &mc.arg2, 4);
    c[0x0c] = static_cast<uint8_t>(mc.x);
    c[0x0d] = mc.x2;
    c[0x0e] = mc.coord_var_mask;
    c[0x0f] = mc.field_var_mask;
    c[0x10] = static_cast<uint8_t>(mc.y);
    c[0x11] = mc.ext_ops[0] ? mc.ext_ops[0] : mc.y2;
    c[0x12] = mc.ext_ops[1];
    c[0x13] = mc.ext_ops[2];
    std::memcpy(c + 0x14, &mc.base_tick, 4);
    c[0x18] = mc.side;
    c[0x19] = mc.type;
    c[0x1a] = mc.bldg_type;
    c[0x1b] = mc.unit_type;
}

void pack_raw(MissionEvent& me) {
    uint8_t* e = me.raw.data();
    e[0x00] = static_cast<uint8_t>(me.x);
    e[0x01] = me.x_ext[0]; e[0x02] = me.x_ext[1]; e[0x03] = me.x_ext[2];
    e[0x04] = static_cast<uint8_t>(me.y);
    e[0x05] = me.y_ext[0]; e[0x06] = me.y_ext[1]; e[0x07] = me.y_ext[2];
    std::memcpy(e + 0x08, &me.value, 4);
    e[0x0c] = me.num_conds;
    e[0x0d] = me.type;
    e[0x0e] = me.num_units;
    e[0x0f] = me.side;
    e[0x10] = me.side2;
    e[0x11] = me.allegiance;
    e[0x12] = me.deploy_action;
    std::memcpy(e + 0x13, me.cond_ids.data(), 12);
    e[0x1f] = me.coord_var_mask;
    e[0x20] = me.field_var_mask;
    std::memcpy(e + 0x21, me.cond_neg.data(), 12);
    e[0x2d] = me.filter_skip;
    e[0x2e] = me.event_flags;
    std::memcpy(e + 0x2f, me.unit_types.data(), 20);
    std::memcpy(e + 0x44, &me.msg_id, 4);
}

namespace {

// Deterministic integer IEEE-754 binary32 -> Q16.16 conversion (zero host FPU operations!)
int32_t f32_bytes_to_q16(const uint8_t* p) {
    uint32_t bits = 0;
    std::memcpy(&bits, p, 4);
    const int sign = (bits >> 31) ? -1 : 1;
    const int exp = static_cast<int>((bits >> 23) & 0xFFu);
    if (exp == 0 || exp == 255) return 0;
    const uint32_t mant = (bits & 0x7FFFFFu) | 0x800000u;
    const int shift = exp - 134;  // (exp - 127) - 23 + 16
    int64_t q16 = 0;
    if (shift >= 0) {
        q16 = (shift < 31) ? (static_cast<int64_t>(mant) << shift) : 0x7FFFFFFF;
    } else {
        q16 = (-shift < 31) ? (static_cast<int64_t>(mant) >> (-shift)) : 0;
    }
    return static_cast<int32_t>(sign * q16);
}

}  // namespace

void orig_41af50_cai_defaults(uint8_t* r, uint8_t side) {
    // 0x41af50 InitAI: the 0x1db8-byte CAI record of one side, byte for byte (.c:13-264).
    auto u32 = [r](size_t o, uint32_t v) { std::memcpy(r + o, &v, 4); };
    std::memset(r, 0, 0x1db8);                                            // .c:23-27
    r[0] = side;                                                          // .c:29-30
    r[1] = 0;
    for (size_t i = 0; i < 0x13; ++i) {                                   // .c:31-47: 1.0f x 19 at +0xf70 / +0xfbc / +0x1008
        u32(0xf70 + 4 * i, 0x3f800000u);
        u32(0xfbc + 4 * i, 0x3f800000u);
        u32(0x1008 + 4 * i, 0x3f800000u);
    }
    r[0x1d22] = 0xff; r[0x1d23] = 0xff;                                   // .c:48-49
    for (size_t i = 0; i < 100; ++i) {                                    // .c:50-79
        u32(0x108c + 4 * i, 0x3f800000u);
        u32(0x121c + 4 * i, 0x3f800000u);
        u32(0x13ac + 4 * i, 0x3f28f5c3u);
        u32(0x153c + 4 * i, 0x352u);
        u32(0x16cc + 4 * i, 0x3f800000u);
        u32(0x185c + 4 * i, 1u);
    }
    for (size_t i = 0; i < 0x3c; ++i) {                                   // .c:80-98
        u32(0x1bd8 + 4 * i, 0u);
        u32(0x19f8 + 4 * i, 0x3f800000u);
        u32(0x1ae8 + 4 * i, 0x3f000000u);
        r[0x1cc8 + i] = 0;
    }
    for (size_t i = 0; i < 9; ++i) u32(0x1054 + 4 * i, 0x708u);           // .c:99-105
    u32(0x1d2c, 1000); u32(0x1d28, 0); r[0x1d1f] = 0x19;                  // .c:106-115
    u32(0xf10, 6000); u32(0xf14, 5000); u32(0xf1c, 6000); u32(0xf20, 5000);   // .c:116-131
    u32(0x1d0c, 8); u32(0x1d10, 0x20); u32(0x10, 0);                      // .c:132-143
    u32(0x1d34, 4); u32(0x1d38, 0x19); u32(0xf50, 0x40);                  // .c:144-155
    u32(0xf60, 0x3f800000u); u32(0xf64, 0x3f800000u);                     // .c:156-163
    r[0x1d45] = 0; r[0x1d44] = 0; r[0x1d14] = 0; r[0x1d15] = 0; r[0x1d08] = 5;   // .c:164-168
    for (size_t i = 0; i < 0x13; ++i) r[0x1078 + i] = 100;                // .c:169-187
    r[0xf3e] = 0xf; r[0xf3f] = 0xf; r[0xf40] = 0xf; r[0xf3d] = 0xf; r[0xf3c] = 0xf;   // .c:188-192
    r[0xf43] = 2; r[0xf44] = 2; r[0xf45] = 2; r[0xf42] = 2; r[0xf41] = 2;  // .c:193-197
    u32(0x1d18, 0); r[0x1d1c] = 0; r[0x1d1e] = 0x19;                      // .c:198-203
    r[0xf56] = 0; r[0xf54] = 0; r[0xf55] = 0; r[0x1d04] = 2; r[0x1d05] = 1;   // .c:204-208
    r[0xf6c] = 0x32; r[0xf6d] = 0x32; r[0xf6e] = 0x19; r[0xf46] = 10; r[0xf47] = 10; r[0xf6f] = 0x14;   // .c:209-214
    r[0x1d51] = 0; r[0x1d49] = 0; r[2] = 0xff; u32(0x18, 1); r[0x1e] = 0;  // .c:215-222
    r[3] = 0; r[4] = 0; r[5] = 1; r[0x1f] = 0; r[0x1d] = 1;               // .c:223-227
    u32(0x28, 0xffffffffu); u32(0x24, 0xffffffffu); r[0x1c] = 0; u32(0x14, 9);   // .c:228-240
    u32(0xf5c, 1000); u32(0xc, 0); r[6] = 0; r[10] = 0x14; r[0xb] = 0; r[7] = 0;   // .c:241-252
    r[0xf0d] = 0; r[0x19ec] = 1; r[0x1d07] = 0xff; r[0x1d3d] = 0xff;       // .c:253-256
    u32(0xf28, 1); r[0x1d1d] = 0;                                         // .c:257-261
}

namespace {

// Our named view of a CAI record (the simulation itself reads the record bytes, orig_ai.cpp init_record).
void decode_cai_fields(const uint8_t* ap, AiSideConfig& ai) {
    ai.cai_raw_loaded = true;
    ai.side_id = ap[0x00];
    ai.ai_active = (ap[0x01] != 0);
    ai.enable_practice = (ap[0x03] != 0);
    ai.buy_units = (ap[0x04] != 0);
    ai.upgrade_buildings = (ap[0x05] != 0);
    ai.dont_sell = (ap[0x07] != 0);
    ai.unit_ratio_jitter_pct = ap[0x0a];
    std::memcpy(&ai.squish_range_sq, ap + 0x0014, 4);
    ai.squish_infantry = (ap[0x001c] != 0);
    ai.guard_area_enabled = (ap[0x001d] != 0);
    ai.berserk = (ap[0x1e] != 0);
    ai.free_percentage = ap[0x0f0d];
    std::memcpy(&ai.first_attack_bldg_delay, ap + 0x0f10, 4);
    std::memcpy(&ai.attack_building_rate, ap + 0x0f14, 4);
    std::memcpy(&ai.emergency_build_rate, ap + 0x0f28, 4);
    ai.attack_bldg_strength_pct = ap[0x0f3d];
    ai.protection_strength_pct = ap[0x0f3e];
    ai.approach_strength_pct = ap[0x0f40];
    ai.max_protection_groups = ap[0x0f43];
    ai.max_guard_groups = ap[0x0f45];
    std::memcpy(&ai.guard_base_radius_sq, ap + 0x0f50, 4);
    ai.guard_buildings = (ap[0x0f56] != 0);
    std::memcpy(&ai.guard_group_size, ap + 0x0f5c, 4);
    ai.best_unit_dist_wt_q16 = f32_bytes_to_q16(ap + 0x0f60);
    ai.best_bldg_dist_wt_q16 = f32_bytes_to_q16(ap + 0x0f64);
    ai.rand_best_bldg = ap[0x0f6c];
    ai.timing_random_pct = ap[0x0f6e];
    ai.splinter_rand = ap[0x0f6f];
    for (int t = 0; t < 19; ++t) {
        ai.task_spd_wt_q16[t] = f32_bytes_to_q16(ap + 0x0f70 + t * 4);
        ai.task_hp_wt_q16[t]  = f32_bytes_to_q16(ap + 0x0fbc + t * 4);
        ai.task_dmg_wt_q16[t] = f32_bytes_to_q16(ap + 0x1008 + t * 4);
    }
    std::memcpy(ai.cash_stash.data(), ap + 0x1054, 9 * sizeof(int32_t));
    std::memcpy(ai.morale_table.data(), ap + 0x1078, 19);
    ai.morale_default = ai.morale_table[5];
    ai.disable_unit_facings = (ap[0x108b] != 0);
    ai.min_space_between_buildings = 0;
    std::memcpy(ai.bldg_repair_val.data(), ap + 0x13ac, 100 * sizeof(float));
    std::memcpy(ai.bldg_rebuild_delay.data(), ap + 0x153c, 100 * sizeof(int32_t));
    std::memcpy(ai.building_ratios.data(), ap + 0x16cc, 100 * sizeof(float));
    std::memcpy(ai.max_buildings.data(), ap + 0x185c, 100 * sizeof(int32_t));
    for (int i = 0; i < 100; ++i) {
        ai.bldg_target_prio_q16[i] = f32_bytes_to_q16(ap + 0x121c + i * 4);
        ai.bldg_repair_q16[i]      = f32_bytes_to_q16(ap + 0x13ac + i * 4);
        ai.building_ratios_q16[i]  = f32_bytes_to_q16(ap + 0x16cc + i * 4);
    }
    ai.auto_berserk_mode = ap[0x19f5];
    std::memcpy(ai.unit_ratios.data(), ap + 0x19f8, 60 * sizeof(float));
    for (int i = 0; i < 60; ++i) {
        ai.unit_ratios_q16[i]      = f32_bytes_to_q16(ap + 0x19f8 + i * 4);
        ai.unit_repair_q16[i]      = f32_bytes_to_q16(ap + 0x1ae8 + i * 4);
        ai.unit_target_prio_q16[i] = f32_bytes_to_q16(ap + 0x1bd8 + i * 4);
    }
    ai.harvesters_per_refinery = ap[0x1d04];
    ai.carryalls_per_refinery = ap[0x1d05];
    ai.max_repair_units = ap[0x1d08];
    std::memcpy(&ai.building_repair_ticks, ap + 0x1d0c, 4);
    std::memcpy(&ai.unit_repair_ticks, ap + 0x1d10, 4);
    ai.repair_units = (ap[0x1d14] != 0);
    ai.repair_guarding_units = (ap[0x1d15] != 0);
    std::memcpy(&ai.special_weapon_delay, ap + 0x1d18, 4);
    ai.morale_modifier = static_cast<int8_t>(ap[0x1d1c]);
    ai.emergency_carryall_chance = ap[0x1d1f];
    std::memcpy(&ai.unit_build_rate, ap + 0x1d2c, 4);
    std::memcpy(&ai.protection_delay, ap + 0x1d34, 4);
    std::memcpy(&ai.defend_ticks, ap + 0x1d38, 4);
    ai.protect_even_if_airlifted = (ap[0x1d44] != 0);
    ai.rebuild_buildings = (ap[0x1d45] != 0);
    ai.num_defend_areas = std::min<uint8_t>(5u, ap[0x1d51]);
    for (int i = 0; i < 5; ++i) {
        const uint8_t* dp = ap + 0x1d54 + i * 0x14;
        ai.defend_areas[i].x0 = dp[0];
        ai.defend_areas[i].x1 = dp[1];
        ai.defend_areas[i].y0 = dp[2];
        ai.defend_areas[i].y1 = dp[3];
        std::memcpy(&ai.defend_areas[i].strength, dp + 4, 4);
        std::memcpy(&ai.defend_areas[i].interval, dp + 8, 4);
        std::memcpy(&ai.defend_areas[i].timeout, dp + 12, 4);
    }
    std::memcpy(ai.protect_unit.data(), ap + 0x1cc8, 60);
}

// 0x44f8e0.c:134: the file's CAI records are read verbatim (no clamping or defaults on top).
void parse_cai_block(const uint8_t* ap, AiSideConfig& ai) {
    ai = AiSideConfig{};
    std::memcpy(ai.cai_raw.data(), ap, ai.cai_raw.size());
    decode_cai_fields(ai.cai_raw.data(), ai);
}

// 0x41af50 for one side (what a side keeps when no .MIS record is read).
void init_cai_defaults(AiSideConfig& ai, uint8_t side) {
    ai = AiSideConfig{};
    orig_41af50_cai_defaults(ai.cai_raw.data(), side);
    decode_cai_fields(ai.cai_raw.data(), ai);
}

}  // namespace

int MissionState::resolve_unit_for_house(uint8_t unit_group, uint8_t house_id, const GameData& gd) {
    // 0x46c570 with param_2 = 0 (.c:28-40: the last template of the group whose side mask has the house bit,
    // else the first of the group); not found -> -1 where the original logs and returns 0xff (.c:41-44).
    // The param_2 = 1 form (skip when already in the side's list, .c:19-27) is only used by 0x46bff0.
    int chosen = -1;
    const uint8_t hbit = static_cast<uint8_t>(1u << (house_id & 7u));
    for (int i = 0; i < static_cast<int>(gd.units.size()); ++i) {
        if (gd.units[i].unit_group == unit_group &&
            ((gd.units[i].side_mask & hbit) != 0 || chosen == -1)) {
            chosen = i;
        }
    }
    return chosen;
}

int MissionState::resolve_building_for_house(uint8_t bldg_group, uint8_t house_id, const GameData& gd) {
    // 0x46c450 with param_2 = 0: group 0xff -> 0 (.c:20-22); otherwise as 0x46c570 above (.c:33-45),
    // not found -> -1 where the original logs and returns 0xff (.c:46-49).
    if (bldg_group == 0xFFu) return 0;
    int chosen = -1;
    const uint8_t hbit = static_cast<uint8_t>(1u << (house_id & 7u));
    for (int i = 0; i < static_cast<int>(gd.buildings.size()); ++i) {
        if (gd.buildings[i].building_group == bldg_group &&
            ((gd.buildings[i].side_mask & hbit) != 0 || chosen == -1)) {
            chosen = i;
        }
    }
    return chosen;
}

void MissionState::add_building_skirt(int tx, int ty, const BuildingTemplate& bt) {
    // 0x44f1b0; its only caller 0x4563ef.c:231-233 tests template +0x58 & 0x200000 first.
    if ((bt.default_bldg_flags & 0x200000u) == 0) return;
    const uint8_t w = static_cast<uint8_t>(bt.width_px >> 5);            // .c:22 template +0x87 >> 5
    uint16_t plain = 0, conc = 0;
    if (w == 2) {                                                         // .c:22-26
        plain = 0x269; conc = 0x289;
    } else if (w == 3) {                                                  // .c:28-33
        plain = 0x263; conc = 0x283;
    } else {
        return;                                                           // .c:28-31 error message, no skirt
    }
    const uint8_t row0 = static_cast<uint8_t>(ty + ((bt.height_px >> 5) - 2));   // .c:35 byte (template +0x86 >> 5)
    const uint8_t col0 = static_cast<uint8_t>(tx);                       // .c:41 param_1 & 0xff
    for (uint16_t r = 0; r < 2; ++r) {                                    // .c:37-56
        for (uint16_t c = 0; c < w; ++c) {
            const int cx = col0 + c;
            const int cy = static_cast<uint8_t>(row0 + r);
            if (!in_bounds(cx, cy)) continue;                             // [guard] the original writes unchecked
            auto& cell = at(cx, cy);
            const uint16_t base = (cell.oflags & 0x800u) != 0 ? conc : plain;   // .c:43-48 tile +4 & 0x800
            cell.tile_index = static_cast<uint16_t>(base + c + r * 0x14u);      // .c:49
        }
    }
}

void MissionState::smooth_spice(int x0, int y0, int x1, int y1) {
    // 0x44ec50 (SmoothSpice). The 8x8 noise 0x790510 is filled once per program run by 0x466140.c:110-119
    // (64 sim_rand & 3 at the first asset load, 0x8d7600.c:481-484, from whatever state the RNG has then);
    // like the crater jitter tables (orig_render.cpp) we keep one fixed draw. [deviate-unavoidable]
    static constexpr uint8_t kThickSpiceNoise8x8[64] = {
        1, 3, 2, 0, 1, 0, 2, 2,
        1, 1, 2, 3, 2, 1, 3, 1,
        0, 2, 3, 0, 3, 2, 0, 1,
        2, 0, 1, 3, 0, 1, 3, 2,
        3, 1, 0, 2, 1, 3, 2, 0,
        2, 3, 1, 0, 2, 0, 1, 3,
        0, 1, 3, 2, 3, 1, 0, 2,
        1, 2, 0, 3, 0, 2, 3, 1,
    };
    const int W = width, H = height;
    if (x0 < 0) x0 = 0;                                               // .c:24-35
    if (W < x1) x1 = W;
    if (y0 < 0) y0 = 0;
    if (H < y1) y1 = H;
    const auto spice = [&](int x, int y) { return (at(x, y).oflags & 0x700000u) != 0; };
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            MapTile& c = at(x, y);
            const uint32_t s = c.oflags & 0x700000u;
            if (s == 0) continue;                                     // no spice: +0 untouched
            if (s > 0x200000u) {                                      // .c:117-125 thick: 0x4e0b10[noise]
                c.tile_index = kThickSpiceTiles[kThickSpiceNoise8x8[((y & 7) << 3) | (x & 7)] & 3u];
                continue;
            }
            uint8_t b = 0;                                            // .c:51-114 thin: 0x4e0c18[mask]
            if (x < 1) {
                b = 0x29;
            } else {
                if (spice(x - 1, y)) b = 8;
                if (y < H - 1 && spice(x - 1, y + 1)) b |= 0x20;
                if (0 < y && spice(x - 1, y - 1)) b |= 1;
            }
            if (x < W - 1) {
                if (spice(x + 1, y)) b |= 0x10;
                if (0 < y && spice(x + 1, y - 1)) b |= 4;
                if (y < H - 1 && spice(x + 1, y + 1)) b |= 0x80;
            } else {
                b |= 0x94;
            }
            if (y < H - 1) {
                if (spice(x, y + 1)) b |= 0x40;
            } else {
                b |= 0xe0;
            }
            if (y < 1) b |= 7;
            else if (spice(x, y - 1)) b |= 2;
            c.tile_index = kSpiceAutotileLut[b];
        }
    }
}

void MissionState::update_spice_tiles() { smooth_spice(0, 0, width, height); }

bool MissionState::load_mission(const std::string& data_dir, const std::string& mission_code, const GameData& gd) {
    mission_id = mission_code;
    mission_name.clear();
    music_track.clear();
    briefing_key.clear();
    briefing_text.clear();
    custom_text.clear();
    mission_vars.fill(0);
    mission_number = 0;
    mission_timer = -1;  // 0x44f8e0.c:43 (-1 = hidden)
    gd.reset_mission_vars();

    // 0x44f8e0.c:44-45: Bloxbgbs / tileatr3 until the .MIS says otherwise
    tileset_name = "BLOXBGBS";
    tileatr_name = "TILEATR3";
    // Authentic campaign side mapping: A* -> Side 0 (Atreides), H* -> Side 1 (Harkonnen), O* -> Side 2 (Ordos)
    player_side = 0;
    if (!mission_code.empty()) {
        const char ch = static_cast<char>(std::toupper(static_cast<unsigned char>(mission_code[0])));
        if (ch == 'H') player_side = 1;
        else if (ch == 'O') player_side = 2;
    }

    // A map the game ships with is read only from the game's own folders: a same-named file in a custom
    // maps folder (one received from a multiplayer host, say) can neither replace nor extend it.
    const bool shipped_map = std::filesystem::exists(find_file_icase(data_dir + "/Missions", mission_code + ".MAP")) ||
                             std::filesystem::exists(find_file_icase(data_dir + "/maps", mission_code + ".MAP"));
    const auto extra_map_dirs = shipped_map ? std::vector<std::string>{} : get_extra_map_search_dirs(data_dir);
    auto find_scenario_file = [&](const std::string& filename) -> std::string {
        for (const auto& d : extra_map_dirs) {
            std::string p = find_file_icase(d, filename);
            if (std::filesystem::exists(p)) return p;
        }
        std::string p = find_file_icase(data_dir + "/Missions", filename);
        if (std::filesystem::exists(p)) return p;
        p = find_file_icase(data_dir + "/maps", filename);
        return p;
    };

    // 0. Parse optional <mission_code>.ini [Basic], [Map], [Text], & [Vars] sections (0x8d4680 + 0x8d3e70 + 0x8e9400)
    {
        std::string ini_path = find_scenario_file(mission_code + ".ini");
        std::ifstream inf(ini_path);
        if (inf) {
            gd.reset_mission_vars(ini_path);
            std::string cur_sec;
            bool explicit_tileatr = false;
            std::string line;
            while (std::getline(inf, line)) {
                const auto semi = line.find(';');
                if (semi != std::string::npos) line.erase(semi);
                line = trim_ws(line);
                if (line.empty()) continue;
                if (line.front() == '[' && line.back() == ']') {
                    cur_sec = line.substr(1, line.size() - 2);
                    std::transform(cur_sec.begin(), cur_sec.end(), cur_sec.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
                    continue;
                }
                if (cur_sec != "BASIC" && cur_sec != "MAP" && cur_sec != "TEXT") continue;
                const auto eq = line.find('=');
                if (eq == std::string::npos) continue;
                std::string key = trim_ws(line.substr(0, eq));
                std::string val = trim_ws(line.substr(eq + 1));
                if (cur_sec == "TEXT") {
                    char* endp = nullptr;
                    const long tid = std::strtol(key.c_str(), &endp, 10);
                    if (endp != key.c_str()) {
                        for (char& ch : val) if (ch == '_') ch = ' ';
                        custom_text[static_cast<int>(tid)] = val;
                    }
                    continue;
                }
                std::transform(key.begin(), key.end(), key.begin(),
                               [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
                auto strip_ext_up = [](std::string s) {
                    const auto dot = s.rfind('.');
                    if (dot != std::string::npos) s = s.substr(0, dot);
                    std::transform(s.begin(), s.end(), s.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
                    return s;
                };
                if (cur_sec == "BASIC") {
                    if (key == "NAME") {
                        mission_name = val;
                    } else if (key == "SIDEID" && !val.empty()) {
                        player_side = static_cast<uint8_t>(std::clamp(std::atoi(val.c_str()), 0, 7));
                    } else if (key == "MISSIONNUMBER" && !val.empty()) {
                        mission_number = std::atoi(val.c_str());
                    } else if (key == "MUSIC") {
                        music_track = val;
                    } else if (key == "TEXTUIBBRIEFINGKEY") {
                        briefing_key = val;
                    } else if (key == "BRIEFING") {
                        // [modern] Gruntmods mission .ini (0x8d3e70): '_' -> line break
                        for (char& ch : val) if (ch == '_') ch = '\n';
                        briefing_text = val;
                    }
                }
                if ((key == "TILESET" || key == "BLOX") && !val.empty()) {
                    tileset_name = strip_ext_up(val);
                    if (!explicit_tileatr) {
                        if (tileset_name == "BLOXTREE") tileatr_name = "TILEATR1";
                        else if (tileset_name == "BLOXBASE") tileatr_name = "TILEATR2";
                        else if (tileset_name == "BLOXBGBS") tileatr_name = "TILEATR3";
                        else if (tileset_name == "BLOXWAST") tileatr_name = "TILEATR4";
                        else if (tileset_name == "BLOXORD" || tileset_name == "BLOXTEM") tileatr_name = "TILEATR5";
                        else if (tileset_name == "BLOXBAT" || tileset_name == "BLOXHS")  tileatr_name = "TILEATR6";
                        else if (tileset_name == "BLOXICE")  tileatr_name = "TILEATR7";
                    }
                } else if (key == "TILEATR" && !val.empty()) {
                    tileatr_name = strip_ext_up(val);
                    explicit_tileatr = true;
                }
            }
        }
    }

    // [guard] defaults for a mission whose .MIS cannot be read (the shipped missions all have one)
    side_tech.fill(1);
    for (size_t s = 0; s < ai_sides.size(); ++s) {
        init_cai_defaults(ai_sides[s], static_cast<uint8_t>(s));     // 0x41af50 per side (0x448550.c:341-346)
    }
    for (auto& v : ai_init_bldgs) v.clear();
    for (int s = 0; s < 8; ++s) {
        side_house[s] = static_cast<uint8_t>(s);
        side_color[s] = static_cast<uint8_t>(s);
        side_cash[s] = 2500;
        side_spice[s] = 0;
        for (int t = 0; t < 8; ++t) diplomacy[s][t] = (s == t) ? 0 : 1;
    }
    conditions.clear();
    events.clear();
    bloom_seeds.clear();
    crate_seeds.clear();
    units.clear();
    buildings.clear();
    next_entity_id = 1;

    // 1. _<mission_code>.MIS (0x44f8e0.c:118-143; extra map folders are the user-kept modern layer)
    std::string mis_path = find_scenario_file("_" + mission_code + ".MIS");
    if (!std::filesystem::exists(mis_path)) {
        mis_path = find_scenario_file(mission_code + ".MIS");
    }
    {
        std::ifstream mf(mis_path, std::ios::binary | std::ios::ate);
        if (mf) {
            const size_t sz = static_cast<size_t>(mf.tellg());
            mf.seekg(0);
            std::vector<uint8_t> mb(sz);
            if (mf.read(reinterpret_cast<char*>(mb.data()), static_cast<std::streamsize>(sz))) {
                if (sz >= 0x58) {
                    for (int s = 0; s < 8; ++s) {
                        side_tech[s] = mb[s];
                        uint32_t c = 0;
                        std::memcpy(&c, mb.data() + 8 + s * 4, 4);
                        side_cash[s] = static_cast<int32_t>(c);
                        side_house[s] = mb[0x50 + s];
                        side_color[s] = side_house[s] & 7u;
                    }
                }
                constexpr size_t kAiOff = 0x58;
                constexpr size_t kAiStride = 0x1db8;
                constexpr size_t kDipOff = kAiOff + 8 * kAiStride;  // 0xee18
                if (sz >= kDipOff) {
                    for (int s = 0; s < 8; ++s) {
                        const uint8_t* ap = mb.data() + kAiOff + static_cast<size_t>(s) * kAiStride;
                        parse_cai_block(ap, ai_sides[s]);
                    }
                }
                if (sz >= kDipOff + 0x40) {
                    for (int s = 0; s < 8; ++s) {
                        for (int t = 0; t < 8; ++t) {
                            diplomacy[s][t] = mb[kDipOff + s * 8 + t];
                        }
                    }
                }
                constexpr size_t kEvOff = kDipOff + 0x40;        // 0x0ee58 (64 x 72B)
                constexpr size_t kCondOff = kEvOff + 0x1200;     // 0x10058 (48 x 28B)
                constexpr size_t kTilesetOff = kCondOff + 0x540; // 0x10598 (200B + 200B)
                if (sz >= kTilesetOff + 402) {
                    std::string ts = read_cstr_fixed(mb.data() + kTilesetOff, 200);
                    std::string ta = read_cstr_fixed(mb.data() + kTilesetOff + 200, 200);
                    if (!ts.empty()) tileset_name = ts;
                    if (!ta.empty()) tileatr_name = ta;

                    uint16_t n_ev = std::min<uint16_t>(mb[kTilesetOff + 400], 64);
                    uint16_t n_cond = std::min<uint16_t>(mb[kTilesetOff + 401], 48);

                    // 0x44f8e0.c:167: int32_t mission_timer at 0x1072A
                    if (sz >= 0x1072eu) {
                        std::memcpy(&mission_timer, mb.data() + 0x1072au, 4);
                    }

                    // 0x8fc300 (Gruntmods): extended event / condition counts when the file is longer
                    if (sz >= 0x109e6u) {
                        uint16_t ext_ev = 0, ext_cond = 0;
                        std::memcpy(&ext_ev, mb.data() + 0x109e2u, 2);
                        std::memcpy(&ext_cond, mb.data() + 0x109e4u, 2);
                        n_ev = std::min<uint16_t>(ext_ev, 1024);
                        n_cond = std::min<uint16_t>(ext_cond, 256);
                    }

                    conditions.resize(n_cond);
                    for (uint16_t i = 0; i < n_cond; ++i) {
                        const size_t coff = (i < 48)
                                                ? (kCondOff + static_cast<size_t>(i) * 28)
                                                : (0x109e6u + static_cast<size_t>(i - 48) * 28);
                        if (coff + 28 <= sz) {
                            parse_condition_28(mb.data() + coff, conditions[i]);
                        }
                    }

                    events.resize(n_ev);
                    for (uint16_t i = 0; i < n_ev; ++i) {
                        const size_t eoff = (i < 64)
                                                ? (kEvOff + static_cast<size_t>(i) * 72)
                                                : (0x120a6u + static_cast<size_t>(i - 64) * 72);
                        if (eoff + 72 <= sz) {
                            parse_event_72(mb.data() + eoff, events[i]);
                        }
                    }
                }
            }
        }
    }

    {
        // 0x44fdcc (the tail of 0x44f8e0 after the .MIS is closed, .c:20-140): the v1.06 MP maps get their
        // tileset / TILEATR by name, over what the .MIS said. The original tests DAT_00797e34 != 0 first; these
        // names are only ever loaded as MP / skirmish maps.
        std::string up = mission_code;
        std::transform(up.begin(), up.end(), up.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        if (up == "2PLAY11") {
            tileset_name = "BLOXTREE";
            tileatr_name = "TILEATR1";
        } else if (up == "2PLAY12") {
            tileset_name = "BLOXBASE";
            tileatr_name = "TILEATR2";
        } else if (up == "6PLAY3") {
            tileset_name = "BLOXWAST";
            tileatr_name = "TILEATR4";
        } else if (up == "2PLAY13" || up == "4PLAY9" || up == "4PLAY10" || up == "6PLAY4" ||
                   up == "6PLAY5" || up == "2PLAY14" || up == "4PLAY8") {          // .c:50, 80, 110-114
            tileset_name = "BLOXICE";
            tileatr_name = "TILEATR7";
        }
    }
    // tileset / tileatr names come from the .ini and .MIS: plain file stems only (BLOXBGBS, TILEATR3, ...)
    for (std::string* nm : {&tileset_name, &tileatr_name}) {
        std::string clean;
        for (unsigned char c : *nm) {
            if (std::isalnum(c) || c == '_' || c == '-') clean.push_back(static_cast<char>(c));
        }
        *nm = clean;
    }
    // 2. Load tileset BLOX*.R16 and TILEATR*.BIN (both 3200B tile_attrs + 3200B tile_tooltip_ids, 0x46b890!)
    std::string r16_path = find_file_icase(data_dir, tileset_name + ".R16");
    if (!tileset.load(r16_path)) {
        r16_path = find_file_icase(data_dir, "BLOXBASE.R16");
        if (!tileset.load(r16_path)) return false;
    }

    tile_attrs.fill(0xE000u);
    tile_tooltip_ids.fill(-1);
    std::string atr_path = find_file_icase(data_dir + "/bin", tileatr_name + ".BIN");
    {
        std::ifstream af(atr_path, std::ios::binary);
        if (af) {
            af.read(reinterpret_cast<char*>(tile_attrs.data()), 800 * sizeof(uint32_t));
            af.read(reinterpret_cast<char*>(tile_tooltip_ids.data()), 800 * sizeof(int32_t));
        }
    }

    // 3. <mission_code>.MAP, decoded as 0x8d5fb0.c:188-680 does (objects are created by the world loaders)
    std::string map_path = find_scenario_file(mission_code + ".MAP");
    std::ifstream f(map_path, std::ios::binary | std::ios::ate);
    if (!f) {
        std::fprintf(stderr, "MissionState: failed to open map %s\n", map_path.c_str());
        return false;
    }
    const size_t fsize = static_cast<size_t>(f.tellg());
    if (fsize < 4) return false;
    f.seekg(0);

    uint16_t hdr[2] = {};
    f.read(reinterpret_cast<char*>(hdr), 4);
    width = hdr[0];
    height = hdr[1];
    // squares are signed bytes in the original (0x45593e.c:80 / :84), so 128 is the largest side
    if (width < 1 || height < 1 || width > kMaxMapSide || height > kMaxMapSide) return false;
    const size_t ncells = static_cast<size_t>(width) * static_cast<size_t>(height);
    if (4 + ncells * 4 > fsize) return false;

    std::vector<uint16_t> raw_cells(ncells * 2);
    f.read(reinterpret_cast<char*>(raw_cells.data()), static_cast<std::streamsize>(ncells * 4));

    tiles.assign(ncells, MapTile{});
    map_concrete_cells.clear();
    map_scan.clear();
    map_tiledata.clear();
    // Pass 1 (0x8d5fb0.c:195-222): decode raw tile_index & pre-baked concrete bit 0x1000
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const size_t idx = static_cast<size_t>(y) * width + x;
            const uint16_t raw_t = raw_cells[idx * 2];
            const uint16_t t = static_cast<uint16_t>(raw_t & 0x0FFFu);
            const uint16_t sp = raw_cells[idx * 2 + 1];

            auto& cell = tiles[idx];
            cell.orig_tile_index = t;
            cell.raw_special = sp;
            cell.flags = (t < 800) ? tile_attrs[t] : 0;
            cell.oflags = origmap::orig_8d5fb0_pass1(origmap::orig_44c842_load_word(sp), raw_t, tile_attrs);
            cell.shroud = 1;
            cell.spice_level = 0;

            if ((raw_t & 0x1000u) != 0) {
                const uint8_t conc_owner = static_cast<uint8_t>((raw_t >> 13) & 7u);
                cell.has_concrete = true;
                cell.flags |= 0x800u | (static_cast<uint32_t>(conc_owner) << 17);
                // .c:208-210: tile (rand % 3) * 0x14 + 0x28b, drawn by the world loader after seeding
                cell.tile_index = 0x28Bu;
                map_concrete_cells.push_back(static_cast<uint32_t>(idx));
            } else {
                cell.flags |= (static_cast<uint32_t>(raw_t >> 13) << 20);
                cell.tile_index = t;
                cell.spice_level = static_cast<uint8_t>((cell.flags >> 20) & 7u);
            }
        }
    }

    // Pass 2 (0x8d5fb0.c:232-590): decode special layer (spice, blooms, crates, extended entities, TILEDATA)
    int orig_timed_used = 0;  // 0x517b98 timed-object slots taken during setup (0x44e790)
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const size_t idx = static_cast<size_t>(y) * width + x;
            auto& cell = tiles[idx];
            const uint16_t sp = cell.raw_special;
            if (sp == 0) continue;
            const int used0 = orig_timed_used;
            origmap::orig_8d5fb0_pass2_special(cell.oflags, sp, orig_timed_used);
            // 0x44e790 / 0x44e8e0: a crate or bloom exists only when it got one of the 0x1e timed-object
            // slots (0x8d5fb0 disasm 0x8d6303, 0x8d6a5f, 0x8d6adf .. 0x8d6c30, 0x8d6efa: -1 makes nothing)
            const bool slot = orig_timed_used > used0;
            const size_t nb0 = bloom_seeds.size(), nc0 = crate_seeds.size();
            bool draw_only = false;   // 0x29..0x2d draw their timer before 0x44e8e0 looks for a slot

            if (sp == 1 || sp == 2) {
                // .c:240-246 spice 2 / 4 (the flag word; spice_level follows it below)
            } else if (sp == 3) {
                // .c:252-263 (jump table 0x9018e0 case 3): "SuperDense spice" log only, no TILEDATA lookup
            } else if (!slot && (sp == 6 || sp == 7 || sp == 9 || sp == 10 || sp == 12 || sp == 13 || sp == 16 ||
                                 sp == 46)) {
                // a crate / mound case without a free slot: nothing
            } else if (sp == 6) {
                crate_seeds.push_back({x, y, 0, 0, 0});  // Cash crate (image 0, 0x8d5fb0:416)
            } else if (sp == 7) {
                crate_seeds.push_back({x, y, 4, 0, 0});  // Explode crate (image 0, 0x8d5fb0:438)
            } else if (sp == 16) {
                crate_seeds.push_back({x, y, 4, 0, 4});  // Buried landmine crate (image 4 invisible, 0x8d5fb0:518)
            } else if (sp == 9) {
                crate_seeds.push_back({x, y, 2, 0, 1});  // Reveal shroud crate (image 1, 0x8d5fb0:454)
            } else if (sp == 10) {
                crate_seeds.push_back({x, y, 5, 0, 1});  // Hide / Reshroud crate (image 1, 0x8d5fb0:470)
            } else if (sp == 12) {
                crate_seeds.push_back({x, y, 1, 0, 2});  // Unit crate (image 2, 0x8d5fb0:486)
            } else if (sp == 13) {
                crate_seeds.push_back({x, y, 3, 0, 3});  // Powerup / Stealth crate (image 3, 0x8d5fb0:502)
            } else if (sp == 23) {
                // Skirmish / Multiplayer spawn flag marker
            } else if (sp >= 41 && sp <= 45) {
                static constexpr uint8_t kBloomRespawns[5] = {5, 10, 25, 50, 255};
                if (slot) bloom_seeds.push_back({x, y, 0, kBloomRespawns[sp - 41], false, 7, 0});
                else draw_only = true;
            } else if (sp == 46) {
                bloom_seeds.push_back({x, y, 0x7FFFFFFF, 0, true, 10, 0});  // Pre-matured Spice Bloom mound
            } else if ((sp & 0x8000u) != 0 && !slot) {
                // .c:270-272: an extended crate / bloom without a free slot makes nothing
            } else if ((sp & 0x8000u) != 0) {
                // Extended crate / spice bloom encoding (0x8d5fb0.c:266-311)
                const uint8_t ctype = static_cast<uint8_t>((sp >> 11) & 0x0Fu);
                const uint8_t ext = static_cast<uint8_t>(sp & 0xFFu);
                const uint8_t img = static_cast<uint8_t>((sp >> 8) & 7u);
                if (ctype == 7) {
                    const uint8_t resp = ((sp & 0x0100u) != 0) ? 255u : 0u;
                    const uint8_t smode = static_cast<uint8_t>((sp >> 8) & 6u);
                    int tmr = 0;  // .c:287-288: 2000 + rand % 1000, drawn by the world loader
                    if (smode == 6) tmr = -1;        // .c:296-297: drawn, then 1
                    bloom_seeds.push_back({x, y, tmr, resp, false, 7, ext});
                } else if (ctype >= 8 && ctype <= 10) {
                    bloom_seeds.push_back({x, y, 0x7FFFFFFF, 0u, true, ctype, ext});
                } else {
                    const uint8_t kind = (ctype == 0) ? 0 : (ctype == 1) ? 4 : (ctype == 2) ? 2 : (ctype == 3) ? 5
                                       : (ctype == 4) ? 1 : (ctype == 5) ? 3 : (ctype == 6) ? 6 : 7;
                    crate_seeds.push_back({x, y, kind, ext, img});
                }
            } else if ((sp & 0x4000u) != 0) {
                // .c:365-403 extended unit (type sp & 0x3f, side sp >> 6 & 7): made by the world loader in scan order
                map_scan.push_back({MapScanEntry::kExtUnit, static_cast<uint8_t>(x), static_cast<uint8_t>(y), sp, 0});
            } else if ((sp & 0x2000u) != 0) {
                // .c:325-363 extended building (type sp & 0x7f, side sp >> 7 & 7): made by the world loader in scan order
                map_scan.push_back({MapScanEntry::kExtBuilding, static_cast<uint8_t>(x), static_cast<uint8_t>(y), sp, 0});
            } else if (sp < 1000 && gd.tiledata[sp] != 0xFFFFFFFFu) {
                // .c:314-321 TILEDATA (DAT_006d7de8[sp]): the list the world loader works through after the scan
                map_tiledata.push_back({static_cast<uint8_t>(x), static_cast<uint8_t>(y), gd.tiledata[sp]});
            }
            // .c:241-246, :294, :303, :565: the spice bits of the word, concrete or not
            cell.spice_level = static_cast<uint8_t>((cell.oflags >> 20) & 7u);
            if (draw_only)
                map_scan.push_back({MapScanEntry::kDrawOnly, static_cast<uint8_t>(x), static_cast<uint8_t>(y), sp, 0});
            for (size_t k = nb0; k < bloom_seeds.size(); ++k)
                map_scan.push_back({MapScanEntry::kBloom, static_cast<uint8_t>(x), static_cast<uint8_t>(y), sp, static_cast<uint16_t>(k)});
            for (size_t k = nc0; k < crate_seeds.size(); ++k)
                map_scan.push_back({MapScanEntry::kCrate, static_cast<uint8_t>(x), static_cast<uint8_t>(y), sp, static_cast<uint16_t>(k)});
        }
    }

    // Optional Gruntmods <TILESET>.rcl custom radar colors (0x8e15b0 -> 0x8e1310: 4 + 0x300 + 0xc80 = 3972 bytes)
    rcl_rules.clear();
    rcl_tile_attrs.fill(0);
    if (!tileset_name.empty()) {
        std::string rcl_path = find_file_icase(data_dir, tileset_name + ".rcl");
        std::ifstream rf(rcl_path, std::ios::binary | std::ios::ate);
        if (rf && rf.tellg() >= 3972) {
            rf.seekg(0);
            int32_t nrules = 0;
            uint8_t rbuf[0x300];
            if (rf.read(reinterpret_cast<char*>(&nrules), 4) &&
                rf.read(reinterpret_cast<char*>(rbuf), 0x300) &&
                rf.read(reinterpret_cast<char*>(rcl_tile_attrs.data()), 0xc80) &&
                nrules > 0 && nrules <= 32) {
                rcl_rules.resize(static_cast<size_t>(nrules));
                for (int i = 0; i < nrules; ++i) {
                    const uint8_t* rp = rbuf + i * 24;
                    RadarColorRule rr{};
                    std::memcpy(&rr.req_flags, rp + 0, 4);
                    std::memcpy(&rr.req_attr, rp + 4, 4);
                    std::memcpy(&rr.excl_flags, rp + 8, 4);
                    std::memcpy(&rr.excl_attr, rp + 12, 4);
                    std::memcpy(&rr.rgb24, rp + 16, 4);
                    const int r5 = static_cast<int>((rr.rgb24 >> 19) & 31u);
                    const int g5 = static_cast<int>((rr.rgb24 >> 11) & 31u);
                    const int b5 = static_cast<int>((rr.rgb24 >> 3) & 31u);
                    rr.rgb555 = static_cast<uint16_t>((r5 << 10) | (g5 << 5) | b5);
                    rcl_rules[static_cast<size_t>(i)] = rr;
                }
            }
        }
    }

    update_spice_tiles();
    std::printf("Loaded mission %s (%ux%u, tileset=%s, p0_cash=%d, p0_house=%u): %zu buildings, %zu units\n",
                mission_id.c_str(), width, height, tileset_name.c_str(),
                side_cash[0], side_house[0], buildings.size(), units.size());
    return true;
}

bool MissionState::load_practice_ai(const std::string& data_dir) {
    // Skirmish / MP: 0x4752c0.c:31-38 names the mission "prac", 0x44f8e0 reads _PRAC.MIS, then
    // 0x8d5fb0.c:684-706 copies side 0's CAI record to sides 1..7 (byte 0 = side, set by init_record);
    // +1 (active) is set per AI side by the world loaders (.c:708-727).
    AiSideConfig prac{};
    init_cai_defaults(prac, 0);                                       // 0x41af50 when the file is missing
    bool loaded_file = false;
    std::string ppath = find_file_icase(data_dir + "/maps", "_PRAC.MIS");
    if (!std::filesystem::exists(ppath)) {
        ppath = find_file_icase(data_dir + "/Missions", "_PRAC.MIS");
    }
    std::ifstream pf(ppath, std::ios::binary | std::ios::ate);
    if (pf) {
        const size_t sz = static_cast<size_t>(pf.tellg());
        pf.seekg(0);
        if (sz >= 0x58 + 0x1db8) {
            std::vector<uint8_t> buf(0x58 + 0x1db8);
            if (pf.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()))) {
                parse_cai_block(buf.data() + 0x58, prac);
                loaded_file = true;
            }
        }
    }
    for (int s = 0; s < 8; ++s) {
        ai_sides[s] = prac;
    }
    return loaded_file;
}

}  // namespace d2k
