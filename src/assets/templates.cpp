#include "assets/templates.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace d2k {

namespace {

bool read_file_bytes(const std::string& path, std::vector<uint8_t>& out, bool quiet = false) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) {
        if (!quiet) std::fprintf(stderr, "Failed to open %s\n", path.c_str());
        return false;
    }
    const size_t sz = static_cast<size_t>(f.tellg());
    f.seekg(0);
    out.resize(sz);
    return static_cast<bool>(f.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(sz)));
}

std::string read_cstr_fixed(const uint8_t* ptr, size_t max_len) {
    size_t len = 0;
    while (len < max_len && ptr[len] != '\0') ++len;
    return std::string(reinterpret_cast<const char*>(ptr), len);
}

std::string format_template_name(std::string s) {
    for (char& c : s) {
        if (c == '_') c = ' ';
    }
    return s;
}

std::string to_lower_ascii(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

std::string to_upper_ascii(std::string s) {
    for (char& c : s) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    return s;
}

std::string trim_ascii(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

bool parse_ini_bool(const std::string& v, bool fallback) {
    const std::string low = to_lower_ascii(trim_ascii(v));
    if (low.empty()) return fallback;
    if (low == "yes" || low == "true" || low == "1" || low == "on") return true;
    if (low == "no" || low == "false" || low == "0" || low == "off") return false;
    return fallback;
}

int32_t parse_ini_int(const std::string& v, int32_t fallback) {
    const std::string t = trim_ascii(v);
    if (t.empty()) return fallback;
    char* end = nullptr;
    const long val = std::strtol(t.c_str(), &end, 10);
    return (end != t.c_str()) ? static_cast<int32_t>(val) : fallback;
}

void calc_mask_bounds(uint32_t mask, uint8_t& out_w, uint8_t& out_h) {
    uint8_t max_dx = 0, max_dy = 0;
    for (uint8_t dy = 0; dy < 4; ++dy) {
        for (uint8_t dx = 0; dx < 4; ++dx) {
            if (mask & (1u << (dy * 4 + dx))) {
                if (dx > max_dx) max_dx = dx;
                if (dy > max_dy) max_dy = dy;
            }
        }
    }
    out_w = static_cast<uint8_t>(max_dx + 1);
    out_h = static_cast<uint8_t>(max_dy + 1);
}

void load_rules_ini_vars(const std::string& rules_path, GameVars& vars) {
    // Port of FUN_008d3ff0: overrides GameVars from [Vars] in rules.ini
    std::ifstream f(rules_path);
    if (!f) return;
    bool in_vars = false;
    std::string line;
    while (std::getline(f, line)) {
        const size_t semi = line.find(';');
        if (semi != std::string::npos) line.erase(semi);
        line = trim_ascii(line);
        if (line.empty()) continue;
        if (line.front() == '[' && line.back() == ']') {
            const std::string sec = to_lower_ascii(trim_ascii(line.substr(1, line.size() - 2)));
            in_vars = (sec == "vars");
            continue;
        }
        if (!in_vars) continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = to_lower_ascii(trim_ascii(line.substr(0, eq)));
        const std::string v = trim_ascii(line.substr(eq + 1));

        if (k == "harvestunloaddelay") vars.harvest_unload_delay = parse_ini_int(v, vars.harvest_unload_delay);
        else if (k == "harvestblobvalue") vars.harvest_blob_value = parse_ini_int(v, vars.harvest_blob_value);
        else if (k == "harvestloadspicedelay") vars.harvest_load_spice_delay = parse_ini_int(v, vars.harvest_load_spice_delay);
        else if (k == "starportupdatedelay") vars.starport_update_delay = parse_ini_int(v, vars.starport_update_delay);
        else if (k == "starportstockincreasedelay") vars.starport_stock_increase_delay = parse_ini_int(v, vars.starport_stock_increase_delay);
        else if (k == "starportstockincreaseprob") vars.starport_stock_increase_prob = parse_ini_int(v, vars.starport_stock_increase_prob);
        else if (k == "starportcostvariationpercent") vars.starport_cost_variation_pct = parse_ini_int(v, vars.starport_cost_variation_pct);
        else if (k == "starportfrigatedelay") vars.starport_frigate_delay = parse_ini_int(v, vars.starport_frigate_delay);
        else if (k == "refineryexplosionoffsetx") vars.refinery_explosion_offset_x = parse_ini_int(v, vars.refinery_explosion_offset_x);
        else if (k == "refineryexplosionoffsety") vars.refinery_explosion_offset_y = parse_ini_int(v, vars.refinery_explosion_offset_y);
        else if (k == "harvesterdrivedistance") vars.harvester_drive_distance = parse_ini_int(v, vars.harvester_drive_distance);
        else if (k == "repairdrivedistance") vars.repair_drive_distance = parse_ini_int(v, vars.repair_drive_distance);
        else if (k == "buildingrepairvalue") vars.building_repair_value = parse_ini_int(v, vars.building_repair_value);
        else if (k == "unitrepairvalue") vars.unit_repair_value = parse_ini_int(v, vars.unit_repair_value);
        else if (k == "singleplayerdelay") vars.single_player_delay = parse_ini_int(v, vars.single_player_delay);
        else if (k == "numberoffremen") vars.number_of_fremen = static_cast<uint8_t>(parse_ini_int(v, vars.number_of_fremen));
        else if (k == "sandwormappetite") vars.sandworm_appetite = static_cast<uint8_t>(parse_ini_int(v, vars.sandworm_appetite));
        else if (k == "sandworminitialsleep") vars.sandworm_initial_sleep = static_cast<uint8_t>(parse_ini_int(v, vars.sandworm_initial_sleep));
        else if (k == "sandwormfedsleep") vars.sandworm_fed_sleep = static_cast<uint8_t>(parse_ini_int(v, vars.sandworm_fed_sleep));
        else if (k == "sandwormshotsleep") vars.sandworm_shot_sleep = static_cast<uint8_t>(parse_ini_int(v, vars.sandworm_shot_sleep));
        else if (k == "numberofcrates") vars.number_of_crates = static_cast<uint8_t>(parse_ini_int(v, vars.number_of_crates));
        else if (k == "cratesperplayer") vars.crates_per_player = parse_ini_bool(v, vars.crates_per_player != 0) ? 1 : 0;
        else if (k == "devastatorexplodedelay") vars.devastator_explode_delay = static_cast<uint8_t>(parse_ini_int(v, vars.devastator_explode_delay));
        else if (k == "ignoredistance") vars.ignore_distance = parse_ini_int(v, vars.ignore_distance);
        else if (k == "cratecash") vars.crate_cash = parse_ini_int(v, vars.crate_cash);
        else if (k == "showwarnings") vars.show_warnings = parse_ini_bool(v, vars.show_warnings != 0) ? 1 : 0;
        else if (k == "deathhandaccuracy") vars.death_hand_accuracy = static_cast<uint8_t>(parse_ini_int(v, vars.death_hand_accuracy));
        else if (k == "infinitespice") vars.infinite_spice = parse_ini_bool(v, vars.infinite_spice);
        else if (k == "infantryreleaselimit") vars.infantry_release_limit = static_cast<uint8_t>(parse_ini_int(v, vars.infantry_release_limit));
        else if (k == "infantryreleasechance") vars.infantry_release_chance = static_cast<uint8_t>(parse_ini_int(v, vars.infantry_release_chance));
        else if (k == "buildingsalwaysneedprerequisites") vars.buildings_always_need_prerequisites = parse_ini_bool(v, vars.buildings_always_need_prerequisites);
        else if (k == "returncreditstospicestorage") vars.return_credits_to_spice_storage = parse_ini_bool(v, vars.return_credits_to_spice_storage);
        else if (k == "intervalsareoffbyonetick") vars.intervals_are_off_by_one_tick = parse_ini_bool(v, vars.intervals_are_off_by_one_tick);
        else if (k == "guardmoderadius") vars.guard_mode_radius = parse_ini_int(v, vars.guard_mode_radius);
        else if (k == "alwaysshowradar") vars.always_show_radar = parse_ini_bool(v, vars.always_show_radar);
        else if (k == "costpercentageeasy") vars.cost_percentage_easy = parse_ini_int(v, vars.cost_percentage_easy);
        else if (k == "costpercentagehard") vars.cost_percentage_hard = parse_ini_int(v, vars.cost_percentage_hard);
        else if (k == "buildspeedpercentageeasy") vars.build_speed_percentage_easy = parse_ini_int(v, vars.build_speed_percentage_easy);
        else if (k == "buildspeedpercentagehard") vars.build_speed_percentage_hard = parse_ini_int(v, vars.build_speed_percentage_hard);
        else if (k == "uncloakremainingstealthunit") vars.uncloak_remaining_stealth_unit = parse_ini_bool(v, vars.uncloak_remaining_stealth_unit);
        else if (k == "maxchatmessages") vars.max_chat_messages = static_cast<uint8_t>(parse_ini_int(v, vars.max_chat_messages));
        else if (k == "showneutralbecomehostilemsg") vars.show_neutral_become_hostile_msg = parse_ini_bool(v, vars.show_neutral_become_hostile_msg);
    }
}

}  // namespace

std::string GameData::unit_display_name(int unit_type) const {
    if (unit_type < 0 || unit_type >= static_cast<int>(units.size())) return "UNIT";
    static const char* kTextKeys[26] = {
        "Light_Inf", "Trooper", "Engineer", "Thumper", "Sardaukar",
        "Trike", "Raider", "Quad", "Harvester", "Combat_Tank",
        "MCV", "Missile_Tank", "Deviator", "Siege_Tank", "Sonic_Tank",
        "Devastator", "Carryall", "Ornithopter", "Fremen", "Fremen",
        "Saboteur", "Death_Hand", "Sandworm", "Frigate", "Grenadier", "Stealth_Raider"
    };
    const uint8_t grp = units[unit_type].unit_group;
    if (grp < 26) {
        std::string t = get_text(kTextKeys[grp]);
        if (!t.empty()) return t;
    }
    return format_template_name(units[unit_type].name);
}

std::string GameData::building_display_name(int bldg_type) const {
    if (bldg_type < 0 || bldg_type >= static_cast<int>(buildings.size())) return "BUILDING";
    static const char* kTextKeys[24] = {
        "Construction_Yard", "Concrete", "Concrete2", "Wind_Trap", "Barracks",
        "Sietch", "Wall", "Refinery", "Gun_Turret", "Outpost",
        "Rocket_Turret", "High_Tech_Factory", "High_Tech_Factory", "Light_Factory", "Silo",
        "Heavy_Factory", "Starport", "Repair_Pad", "IX_Research", "Atreides_Palace",
        "Harkonnen_Palace", "Ordos_Palace", "Imperial_Palace", "Outpost"
    };
    const uint8_t grp = buildings[bldg_type].building_group;
    if (grp < 24) {
        std::string t = get_text(kTextKeys[grp]);
        if (!t.empty()) return t;
    }
    if (grp == 1) return "CONCRETE (2X2)";
    if (grp == 2) return "CONCRETE (3X3)";
    return format_template_name(buildings[bldg_type].name);
}

int GameData::calc_damage(int weapon_id, uint8_t target_armour) const {
    if (weapon_id < 0 || weapon_id >= static_cast<int>(weapons.size())) return 0;
    const auto& w = weapons[weapon_id];
    int mult = 100;
    if (w.warhead_type < num_warheads && target_armour < 12) {
        mult = warheads[w.warhead_type].dmg_mult[target_armour];
    }
    return std::max(0, (w.damage * mult) / 100);
}

bool GameData::load_all(const std::string& data_dir) {
    // 1. bin/COLOURS.BIN (256 bytes = 8 houses x 16 uint16 RGB555)
    {
        std::vector<uint8_t> buf;
        if (!read_file_bytes(data_dir + "/bin/COLOURS.BIN", buf) || buf.size() < 256) return false;
        for (int h = 0; h < 8; ++h) {
            std::memcpy(house_colours[h].data(), buf.data() + h * 32, 32);
        }
    }

    // 2. bin/TILEDATA.BIN (4000 bytes = 1000 x uint32)
    {
        std::vector<uint8_t> buf;
        if (!read_file_bytes(data_dir + "/bin/TILEDATA.BIN", buf) || buf.size() < 4000) return false;
        std::memcpy(tiledata.data(), buf.data(), 4000);
    }

    // 3. bin/ARMOUR.BIN (2702 bytes, Port of FUN_0046b0f0)
    {
        std::vector<uint8_t> buf;
        if (!read_file_bytes(data_dir + "/bin/ARMOUR.BIN", buf) || buf.size() < 2702) return false;
        std::memcpy(armour_raw.data(), buf.data(), armour_raw.size());
        num_warheads = std::min<uint8_t>(buf[2700], 30);
        num_armours = std::min<uint8_t>(buf[2701], 12);
        for (int w = 0; w < 30; ++w) {
            const uint8_t* p = buf.data() + w * 20;
            std::memcpy(warheads[w].dmg_mult.data(), p, 12);
            std::memcpy(&warheads[w].radius, p + 12, 4);
            warheads[w].infdeath = p[16];
            warheads[w].name = read_cstr_fixed(buf.data() + 600 + w * 50, 50);
        }
        for (int a = 0; a < 12; ++a) {
            armour_names[a] = read_cstr_fixed(buf.data() + 2100 + a * 50, 50);
        }
    }

    // 4. bin/SPEED.BIN (384 bytes, Port of FUN_0046b690; deterministic IEEE-754 -> Q16.16 conversion)
    {
        auto f32_bits_to_q16 = [](uint32_t bits) -> int32_t {
            const int sign = (bits >> 31) ? -1 : 1;
            const int exp = static_cast<int>((bits >> 23) & 0xFFu);
            const uint32_t mant = (bits & 0x7FFFFFu) | 0x800000u;
            if (exp == 0 || exp == 255) return 0;
            // Value * 65536 = mant * 2^(exp - 127 - 23 + 16) = mant * 2^(exp - 134)
            const int shift = exp - 134;
            int64_t q16 = 0;
            if (shift >= 0) {
                q16 = (shift < 31) ? (static_cast<int64_t>(mant) << shift) : 0x7FFFFFFF;
            } else {
                q16 = (-shift < 31) ? (static_cast<int64_t>(mant) >> (-shift)) : 0;
            }
            return static_cast<int32_t>(sign * q16);
        };
        for (auto& row : speed_table) row.fill(1.0f);
        for (auto& row : speed_table_q16) row.fill(65536);
        std::vector<uint8_t> buf;
        if (read_file_bytes(data_dir + "/bin/SPEED.BIN", buf) && buf.size() >= 128) {
            std::memcpy(speed_raw.data(), buf.data(), std::min(buf.size(), speed_raw.size()));
            for (int t = 0; t < 8; ++t) {
                std::memcpy(speed_table[t].data(), buf.data() + t * 16, 16);
                for (int c = 0; c < 4; ++c) {
                    uint32_t bits = 0;
                    std::memcpy(&bits, buf.data() + t * 16 + c * 4, 4);
                    speed_table_q16[t][c] = f32_bits_to_q16(bits);
                }
            }
        }
    }

    // 5. bin/CIRCLES.BIN (680 bytes = sum((2r+1)^2) for r=0..7)
    {
        std::vector<uint8_t> buf;
        if (!read_file_bytes(data_dir + "/bin/CIRCLES.BIN", buf) || buf.size() < 680) return false;
        size_t off = 0;
        for (int r = 0; r < 8; ++r) {
            const size_t sz = static_cast<size_t>(2 * r + 1) * static_cast<size_t>(2 * r + 1);
            shroud_circles[r].assign(buf.begin() + static_cast<std::ptrdiff_t>(off),
                                     buf.begin() + static_cast<std::ptrdiff_t>(off + sz));
            off += sz;
        }
    }

    // 5.5. bin/VARS.BIN (80 bytes, 0x4544e0) + rules.ini [Vars] overrides (0x8d3ff0),
    //      bin/BUILEXP.BIN (3300 bytes = 100 x 33B, 0x46ad80),
    //      bin/TECHPOS.BIN (500 bytes = 10 x 10 x 5B, 0x454e00)
    {
        vars = GameVars{};
        std::vector<uint8_t> vb;
        if (!read_file_bytes(data_dir + "/bin/VARS.BIN", vb) || vb.size() < 80) return false;
        std::memcpy(&vars.harvest_unload_delay, vb.data() + 0x00, 4);
        std::memcpy(&vars.harvest_blob_value, vb.data() + 0x04, 4);
        std::memcpy(&vars.harvest_load_spice_delay, vb.data() + 0x08, 4);
        std::memcpy(&vars.starport_update_delay, vb.data() + 0x0c, 4);
        std::memcpy(&vars.starport_stock_increase_delay, vb.data() + 0x10, 4);
        std::memcpy(&vars.starport_stock_increase_prob, vb.data() + 0x14, 4);
        std::memcpy(&vars.starport_cost_variation_pct, vb.data() + 0x18, 4);
        std::memcpy(&vars.starport_frigate_delay, vb.data() + 0x1c, 4);
        std::memcpy(&vars.refinery_explosion_offset_x, vb.data() + 0x20, 4);
        std::memcpy(&vars.refinery_explosion_offset_y, vb.data() + 0x24, 4);
        std::memcpy(&vars.harvester_drive_distance, vb.data() + 0x28, 4);
        std::memcpy(&vars.repair_drive_distance, vb.data() + 0x2c, 4);
        std::memcpy(&vars.building_repair_value, vb.data() + 0x30, 4);
        std::memcpy(&vars.unit_repair_value, vb.data() + 0x34, 4);
        std::memcpy(&vars.single_player_delay, vb.data() + 0x38, 4);
        vars.number_of_fremen = vb[0x3c];
        vars.sandworm_appetite = vb[0x3d];
        vars.sandworm_initial_sleep = vb[0x3e];
        vars.sandworm_fed_sleep = vb[0x3f];
        vars.sandworm_shot_sleep = vb[0x40];
        vars.number_of_crates = vb[0x41];
        vars.crates_per_player = vb[0x42];
        vars.devastator_explode_delay = vb[0x43];
        std::memcpy(&vars.ignore_distance, vb.data() + 0x44, 4);
        std::memcpy(&vars.crate_cash, vb.data() + 0x48, 4);
        vars.show_warnings = vb[0x4c];
        vars.death_hand_accuracy = vb[0x4d];

        const std::string rules_candidates[4] = {
            data_dir + "/../rules.ini",
            data_dir + "/../RULES.INI",
            data_dir + "/rules.ini",
            data_dir + "/RULES.INI",
        };
        for (const auto& rp : rules_candidates) {
            std::error_code ec;
            if (std::filesystem::exists(rp, ec)) {
                load_rules_ini_vars(rp, vars);
                break;
            }
        }
        base_vars = vars;

        std::vector<uint8_t> beb;
        if (!read_file_bytes(data_dir + "/bin/BUILEXP.BIN", beb) || beb.size() < 3300) return false;
        for (int i = 0; i < 100; ++i) {
            const uint8_t* p = beb.data() + i * 33;
            builexp[i].count = std::min<uint8_t>(p[0], 8);
            std::memcpy(builexp[i].offset_x.data(), p + 1, 8);
            std::memcpy(builexp[i].offset_y.data(), p + 9, 8);
            std::memcpy(builexp[i].explosion_type.data(), p + 17, 8);
            std::memcpy(builexp[i].period.data(), p + 25, 8);
        }

        std::vector<uint8_t> tpb;
        if (!read_file_bytes(data_dir + "/bin/TECHPOS.BIN", tpb) || tpb.size() < 500) return false;
        for (int tl = 0; tl < 10; ++tl) {
            for (int slot = 0; slot < 10; ++slot) {
                const uint8_t* p = tpb.data() + tl * 50 + slot * 5;
                auto& e = techpos[tl][slot];
                e.at_unit_grp = p[0];
                e.hk_unit_grp = p[1];
                e.or_unit_grp = p[2];
                e.dx = static_cast<int8_t>(p[3]);
                e.dy = static_cast<int8_t>(p[4]);
            }
        }
    }

    // 6. bin/Templates.bin (133140 bytes, exact 29 chunks from 0x4694e0..0x469717)
    {
        std::vector<uint8_t> tb;
        if (!read_file_bytes(data_dir + "/bin/Templates.bin", tb) || tb.size() < 133140) return false;

        std::memcpy(unit_art_variants.data(), tb.data() + 44464, 360);
        std::memcpy(unit_art_directions.data(), tb.data() + 44824, 360);
        std::memcpy(&num_unit_art, tb.data() + 45184, 4);
        num_units = tb[45188];
        std::memcpy(&num_explosion_art, tb.data() + 45189, 4);
        std::memcpy(explosion_art_frames.data(), tb.data() + 45193, 256);
        num_explosions = tb[45449];
        std::memcpy(&num_weapon_art, tb.data() + 45450, 4);
        std::memcpy(weapon_art_frames.data(), tb.data() + 45454, 256);
        num_weapons = tb[45710];
        std::memcpy(&num_building_art, tb.data() + 45711, 4);
        std::memcpy(building_art_frames.data(), tb.data() + 45715, 480);
        num_buildings = tb[46195];
        // chunks 28 / 29 of 0x4694e0 (one byte each): building / unit group counts
        num_building_groups = tb[133138];
        num_unit_groups = tb[133139];

        // Chunk 24 (132596, 86B): gSpecialIndices (0x6d60d8..0x6d612d)
        {
            const uint8_t* sp = tb.data() + 132596;
            std::memcpy(special_indices.raw, sp, 86);
            special_indices.ugrp_carryall = static_cast<int8_t>(sp[0]);
            special_indices.bgrp_barracks = static_cast<int8_t>(sp[1]);
            special_indices.bgrp_sietch = static_cast<int8_t>(sp[2]);
            special_indices.bgrp_light_factory = static_cast<int8_t>(sp[3]);
            special_indices.bgrp_heavy_factory = static_cast<int8_t>(sp[4]);
            special_indices.bgrp_high_tech = static_cast<int8_t>(sp[5]);
            special_indices.bgrp_at_high_tech = static_cast<int8_t>(sp[6]);
            special_indices.bgrp_refinery = static_cast<int8_t>(sp[7]);
            special_indices.bgrp_barrel = static_cast<int8_t>(sp[8]);
            special_indices.bgrp_scenery = static_cast<int8_t>(sp[9]);
            special_indices.bgrp_at_palace = static_cast<int8_t>(sp[10]);
            special_indices.bgrp_hk_palace = static_cast<int8_t>(sp[11]);
            special_indices.bgrp_or_palace = static_cast<int8_t>(sp[12]);
            special_indices.bgrp_concrete = static_cast<int8_t>(sp[13]);
            special_indices.unit_frigate = sp[14];
            special_indices.unit_mcv = sp[15];
            special_indices.unit_harvester = sp[16];
            special_indices.unit_carryall = sp[17];
            special_indices.unit_ornithopter = sp[18];
            special_indices.unit_death_hand = sp[19];
            special_indices.unit_saboteur = sp[20];
            special_indices.unit_fremen = sp[21];
            special_indices.wart_barrel = sp[22];
            special_indices.wart_crate = sp[23];
            special_indices.wart_sarddeath = sp[24];
            std::memcpy(special_indices.wart_debris.data(), sp + 25, 24);
            special_indices.num_debris = sp[49];
            special_indices.weap_spice_expl = sp[50];
            special_indices.weap_devastator = sp[51];
            special_indices.weap_sard_or_gren = sp[52];
            special_indices.exp_crate_reveal = sp[53];
            special_indices.exp_cash = sp[54];
            special_indices.exp_crate_nomap = sp[55];
            special_indices.exp_crate_stealth = sp[56];
            special_indices.exp_puff = sp[57];
            special_indices.exp_whiten1 = sp[58];
            special_indices.exp_smoke3 = sp[59];
            special_indices.exp_flash = sp[60];
            special_indices.exp_dhm = sp[61];
            special_indices.exp_deathhand = sp[62];
            special_indices.exp_spicebloom = sp[63];
            special_indices.exp_harv = sp[64];
            std::memcpy(special_indices.exp_harvdust.data(), sp + 65, 8);
            std::memcpy(special_indices.exp_wormsn.data(), sp + 73, 6);
            special_indices.exp_thpuff = sp[79];
            special_indices.exp_ref = sp[80];
            std::memcpy(special_indices.exp_devspark.data(), sp + 81, 3);
            special_indices.exp_devdeath = sp[84];
            special_indices.bldg_concrete = sp[85];
        }

        // Chunk 25 (132682, 256B): explosion_default_flags[64]
        std::memcpy(explosion_default_flags.data(), tb.data() + 132682, 256);
        std::memcpy(building_anim2_frames.data(), tb.data() + 132938, 100);
        std::memcpy(building_anim1_frames.data(), tb.data() + 133038, 100);

        units.resize(num_units);
        for (int i = 0; i < num_units; ++i) {
            const uint8_t* p = tb.data() + i * 256;
            auto& u = units[i];
            std::memcpy(u.raw, p, 256);
            u.template_name = read_cstr_fixed(tb.data() + 97596 + static_cast<size_t>(i) * 450, 450);
            u.side_mask = p[0x00];
            u.unit_group = p[0x01];
            const size_t uname_off = 124596 + static_cast<size_t>(std::min<uint8_t>(u.unit_group, 25)) * 50;
            u.name = read_cstr_fixed(tb.data() + uname_off, 50);
            u.armour_type = p[0x02];
            u.turn_rate_delay = p[0x03];
            std::memcpy(&u.max_hp, p + 0x04, 4);
            std::memcpy(&u.speed_fp, p + 0x08, 4);
            u.primary_weapon = static_cast<int8_t>(p[0x0c]);
            u.secondary_weapon = static_cast<int8_t>(p[0x0d]);
            u.rate_of_fire = p[0x0e];        // exact uint8_t ROF (0x463990)
            u.turret_turn_delay = p[0x0f];   // exact uint8_t turret turn delay
            u.sight_range = std::min<uint8_t>(p[0x10], 7);
            u.is_infantry = p[0x11];
            std::memcpy(&u.body_art, p + 0x14, 4);
            std::memcpy(&u.turret_art, p + 0x18, 4);
            std::memcpy(&u.cost, p + 0x1c, 4);
            std::memcpy(&u.build_speed, p + 0x20, 4);
            u.tech_level = p[0x24];
            u.starport_available = p[0x25];
            u.has_independent_turret = p[0x26];
            u.upgrade_req = p[0x27];
            std::memcpy(&u.prereq1_bldg_grp, p + 0x28, 4);
            u.producer_group = p[0x28];
            u.build_side_mask = p[0x2c];
            u.behavior = p[0x2d];
            u.is_crushable = p[0x2e];
            u.death_explosion = static_cast<int8_t>(p[0x2f]);
            std::memcpy(&u.prereq2_bldg_grp, p + 0x30, 4);
            u.is_repairable_vehicle = p[0x34];
            u.can_crush_infantry = p[0x35];
            u.size_class = p[0x36];
            u.barrel_length_idx = p[0x37];
            std::memcpy(&u.default_unit_flags, p + 0x38, 4);
            std::memcpy(u.angle_lut, p + 0x3c, 32);
            for (int h = 0; h < 3; ++h) {
                std::memcpy(u.select_voices[h].data(), p + 0x5c + h * 12, 12);
                std::memcpy(u.order_voices[h].data(), p + 0x80 + h * 12, 12);
            }
            std::memcpy(&u.voice_priority, p + 0xa4, 4);
            u.muzzle_flash_explosion = static_cast<int8_t>(p[0xa8]);
            u.raw_veh_class = p[0xa9];
            u.veh_class = std::min<uint8_t>(p[0xa9], 3);
            u.is_multiplayer_only = p[0xaa];
            u.terrain_restriction = p[0xad];
        }

        buildings.resize(num_buildings);
        for (int i = 0; i < num_buildings; ++i) {
            const uint8_t* p = tb.data() + 15360 + i * 268;
            auto& b = buildings[i];
            std::memcpy(b.raw, p, 268);
            b.template_name = read_cstr_fixed(tb.data() + 46196 + static_cast<size_t>(i) * 450, 450);
            b.building_group = p[0x88];
            const size_t bname_off = 127596 + static_cast<size_t>(std::min<uint8_t>(b.building_group, 23)) * 50;
            b.name = read_cstr_fixed(tb.data() + bname_off, 50);
            std::memcpy(&b.max_hp, p + 0x00, 4);
            b.side_mask = p[0x04];
            b.armour_type = p[0x05];
            b.turret_turn_delay = p[0x06];
            b.rate_of_fire = p[0x07];
            std::memcpy(&b.screen_shake_on_destroy, p + 0x08, 4);
            b.primary_weapon = static_cast<int8_t>(p[0x0c]);
            b.secondary_weapon = static_cast<int8_t>(p[0x0d]);
            b.sight_range = std::min<uint8_t>(p[0x0e], 7);
            b.has_turret_weapon = p[0x0f];
            std::memcpy(b.tech_levels.data(), p + 0x10, 4);
            b.tech_level = b.tech_levels[0];
            b.upgrade1_tech = b.tech_levels[1];
            b.upgrade2_tech = (b.tech_levels[2] != 255) ? b.tech_levels[2] : b.tech_levels[3];
            std::memcpy(&b.art_group, p + 0x14, 4);
            std::memcpy(&b.turret_art_group, p + 0x18, 4);
            std::memcpy(b.costs.data(), p + 0x1c, 16);
            b.cost = b.costs[0];
            b.upgrade_cost = b.costs[1];
            std::memcpy(b.build_speeds.data(), p + 0x2c, 16);
            b.build_speed = b.build_speeds[0];
            std::memcpy(&b.power_delta, p + 0x3c, 4);
            std::memcpy(&b.prereq1, p + 0x40, 4);
            b.build_side_mask = p[0x44];
            b.prereq1_upgrade_req = p[0x45];
            std::memcpy(&b.prereq2, p + 0x48, 4);
            b.prereq2_side_mask = p[0x4c];
            b.prereq2_upgrade_req = p[0x4d];
            b.requires_power = p[0x4e];
            b.death_explosion = static_cast<int8_t>(p[0x4f]);
            std::memcpy(&b.foundation_mask, p + 0x50, 4);
            std::memcpy(&b.impassable_mask, p + 0x54, 4);
            b.footprint_mask = b.impassable_mask;
            std::memcpy(&b.default_bldg_flags, p + 0x58, 4);
            b.behavior = p[0x5c];
            b.build_icon_priority = p[0x5d];
            b.build_spacing = p[0x5e];
            b.size_class = p[0x5f];
            for (int k = 0; k < 4; ++k) b.raw_60[k] = static_cast<int8_t>(p[0x60 + k]);
            if (b.has_turret_weapon != 0) {
                b.turret_offset_x = b.raw_60[0];
                b.turret_offset_y = b.raw_60[1];
                b.exit_dx = 0;
                b.exit_dy = 0;
                b.rally_dx = 0;
                b.rally_dy = 0;
            } else {
                b.turret_offset_x = 0;
                b.turret_offset_y = 0;
                b.exit_dx = b.raw_60[0];
                b.exit_dy = b.raw_60[1];
                b.rally_dx = b.raw_60[2];
                b.rally_dy = b.raw_60[3];
            }
            std::memcpy(b.turret_angle_lut.data(), p + 0x64, 32);
            b.anim2_frame_delay = p[0x85];
            b.y_pixel_offset = p[0x86];
            b.height_px = p[0x86];
            b.width_px = p[0x87];
            b.anim1_split = p[0x89];
            b.anim1_group = p[0x8a];
            b.anim2_group = p[0x8b];
            b.muzzle_flash_explosion = static_cast<int8_t>(p[0x8c]);
            b.terrain_restriction = static_cast<int8_t>(p[0x8d]);
            b.build_distance = static_cast<int8_t>(p[0x8e]);

            calc_mask_bounds(b.impassable_mask, b.impassable_w, b.impassable_h);
            calc_mask_bounds(b.placement_mask(), b.foundation_w, b.foundation_h);
            b.tiles_w = b.foundation_w;
            b.tiles_h = b.foundation_h;
        }

        weapons.resize(num_weapons);
        for (int i = 0; i < num_weapons; ++i) {
            const uint8_t* p = tb.data() + 42160 + i * 28;
            auto& w = weapons[i];
            w.name = read_cstr_fixed(tb.data() + 91196 + i * 50, 50);
            std::memcpy(&w.speed_fp, p + 0x00, 4);
            std::memcpy(&w.damage, p + 0x04, 4);
            std::memcpy(&w.flags, p + 0x08, 4);
            std::memcpy(&w.fire_sound_id, p + 0x0c, 4);
            w.art_group = static_cast<int8_t>(p[0x10]);
            w.explosion_type = static_cast<int8_t>(p[0x11]);
            w.trail_explosion = static_cast<int8_t>(p[0x12]);
            w.anim_frame_delay = p[0x13];
            w.can_target_air = p[0x14];
            w.warhead_type = p[0x15];
            std::memcpy(&w.range_px, p + 0x18, 4);
            std::memcpy(w.raw, p, 28);
        }

        explosions.resize(num_explosions);
        ex_puff_type = special_indices.exp_puff;
        for (int i = 0; i < num_explosions; ++i) {
            const uint8_t* p = tb.data() + 43952 + i * 8;
            auto& e = explosions[i];
            e.name = read_cstr_fixed(tb.data() + 94396 + i * 50, 50);
            e.art_group = p[0];
            e.flicker_bitmask = p[1];
            std::memcpy(&e.sound_id, p + 4, 4);
            std::memcpy(e.raw, p, 8);
            if (to_upper_ascii(e.name) == "EX_PUFF") ex_puff_type = i;
        }
    }

    // 6.5 Load UI_DATA/samples.uib (327 exact DUNE2000.DAT sound ID -> WAV/AUD filename mappings & S_* symbolic keys!)
    {
        std::vector<uint8_t> sb;
        if (read_file_bytes(data_dir + "/UI_DATA/samples.uib", sb) && sb.size() >= 4) {
            uint32_t cnt = 0;
            std::memcpy(&cnt, sb.data(), 4);
            size_t pos = 4;
            sample_names.clear();
            sample_key_to_id.clear();
            sample_names.reserve(cnt);
            for (uint32_t i = 0; i < cnt && pos + 2 <= sb.size(); ++i) {
                uint16_t klen = 0, vlen = 0;
                std::memcpy(&klen, sb.data() + pos, 2);
                pos += 2;
                if (pos + klen + 2 > sb.size()) break;
                std::string key = read_cstr_fixed(sb.data() + pos, klen);
                pos += klen;
                std::memcpy(&vlen, sb.data() + pos, 2);
                pos += 2;
                if (pos + vlen > sb.size()) break;
                std::string val = read_cstr_fixed(sb.data() + pos, vlen);
                pos += vlen;
                if (!key.empty()) {
                    sample_key_to_id[to_upper_ascii(key)] = static_cast<int>(sample_names.size());
                }
                sample_names.push_back(std::move(val));
            }
        }
    }

    // 6.6 Load UI_DATA/Text.UIB & UI_DATA/colours.uib
    {
        std::vector<uint8_t> tb_txt;
        if ((read_file_bytes(data_dir + "/UI_DATA/Text.UIB", tb_txt, true) ||
             read_file_bytes(data_dir + "/UI_DATA/text.uib", tb_txt)) && tb_txt.size() >= 4) {
            uint32_t cnt = 0;
            std::memcpy(&cnt, tb_txt.data(), 4);
            size_t pos = 4;
            text_uib_values.clear();
            text_uib_map.clear();
            text_uib_lower_map.clear();
            text_uib_values.reserve(cnt);
            for (uint32_t i = 0; i < cnt && pos + 2 <= tb_txt.size(); ++i) {
                uint16_t klen = 0, vlen = 0;
                std::memcpy(&klen, tb_txt.data() + pos, 2);
                pos += 2;
                if (pos + klen + 2 > tb_txt.size()) break;
                std::string key = read_cstr_fixed(tb_txt.data() + pos, klen);
                pos += klen;
                std::memcpy(&vlen, tb_txt.data() + pos, 2);
                pos += 2;
                if (pos + vlen > tb_txt.size()) break;
                std::string val = read_cstr_fixed(tb_txt.data() + pos, vlen);
                pos += vlen;
                text_uib_values.push_back(val);
                if (!key.empty()) {
                    text_uib_lower_map[to_lower_ascii(key)] = val;
                    text_uib_map[key] = std::move(val);
                }
            }
        }

        std::vector<uint8_t> cb;
        if (read_file_bytes(data_dir + "/UI_DATA/colours.uib", cb) && cb.size() >= 4) {
            uint32_t cnt = 0;
            std::memcpy(&cnt, cb.data(), 4);
            size_t pos = 4;
            ui_colours.clear();
            for (uint32_t i = 0; i < cnt && pos + 2 <= cb.size(); ++i) {
                uint16_t nlen = 0;
                std::memcpy(&nlen, cb.data() + pos, 2);
                pos += 2;
                if (pos + nlen + 4 > cb.size()) break;
                std::string name = to_lower_ascii(read_cstr_fixed(cb.data() + pos, nlen));
                pos += nlen;
                const uint8_t b = cb[pos + 0];
                const uint8_t g = cb[pos + 1];
                const uint8_t r = cb[pos + 2];
                pos += 4;
                const uint32_t alpha = (name == "transparent") ? 0x00000000u : 0xFF000000u;
                ui_colours[name] = alpha | (static_cast<uint32_t>(r) << 16) |
                                   (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
            }
        }
    }

    // 7. Load DATA.R16, MOUSE.R16, UI_ENG.R16, UIBB.R16 & House Radar Offline Emblems
    if (!data_r16.load(data_dir + "/DATA.R16")) return false;
    if (!mouse_r16.load(data_dir + "/MOUSE.R16")) return false;
    if (!ui_r16.load(data_dir + "/UI_ENG.R16")) return false;
    if (!uibb_r16.load(data_dir + "/UIBB.R16", 640, 400)) return false;

    auto load_bmp8_16 = [](const std::string& path, RawImage16& out) -> bool {
        std::vector<uint8_t> buf;
        if (!read_file_bytes(path, buf) || buf.size() < 54 + 1024 || buf[0] != 'B' || buf[1] != 'M') return false;
        uint32_t pix_off = 0;
        int32_t w = 0, h = 0;
        uint16_t bpp = 0;
        std::memcpy(&pix_off, buf.data() + 10, 4);
        std::memcpy(&w, buf.data() + 18, 4);
        std::memcpy(&h, buf.data() + 22, 4);
        std::memcpy(&bpp, buf.data() + 28, 2);
        if (bpp != 8 || w <= 0 || h == 0) return false;
        const bool top_down = (h < 0);
        if (h < 0) h = -h;
        std::array<uint16_t, 256> pal{};
        for (int i = 0; i < 256; ++i) {
            const uint8_t b = buf[54 + i * 4 + 0] >> 3;
            const uint8_t g = buf[54 + i * 4 + 1] >> 3;
            const uint8_t r = buf[54 + i * 4 + 2] >> 3;
            pal[i] = static_cast<uint16_t>((r << 10) | (g << 5) | b);
        }
        const size_t stride = (static_cast<size_t>(w) + 3) & ~size_t(3);
        if (pix_off + stride * static_cast<size_t>(h) > buf.size()) return false;
        out.width = w;
        out.height = h;
        out.pixels.resize(static_cast<size_t>(w) * h);
        for (int y = 0; y < h; ++y) {
            const int src_y = top_down ? y : (h - 1 - y);
            const uint8_t* row = buf.data() + pix_off + static_cast<size_t>(src_y) * stride;
            for (int x = 0; x < w; ++x) out.pixels[static_cast<size_t>(y) * w + x] = pal[row[x]];
        }
        return true;
    };
    load_bmp8_16(data_dir + "/UI_GFX/ATLOGO.BMP", radar_logos[0]);
    load_bmp8_16(data_dir + "/UI_GFX/HKLOGO.BMP", radar_logos[1]);
    load_bmp8_16(data_dir + "/UI_GFX/ORLOGO.BMP", radar_logos[2]);

    // 8. Bind all 6,555 sprites in exact FUN_004606d0 order
    size_t cursor = 0;
    auto next_sprite = [&]() -> const SpriteR16* {
        if (cursor >= data_r16.count()) return nullptr;
        return data_r16.get(cursor++);
    };

    place_yellow = next_sprite();       // 0x786fe8 (valid rock tile)
    place_red = next_sprite();          // 0x795440 (invalid tile)
    place_green = next_sprite();        // 0x6e5854 (valid concrete tile)
    repair_wrench = next_sprite();      // 0x6dc468 (repair wrench)
    empty_icon_sprite = next_sprite();  // 0x6d60d0
    sel_corner_tl = next_sprite();      // 0x7951c8
    sel_corner_tr = next_sprite();      // 0x795338
    sel_corner_bl = next_sprite();      // 0x78fb28
    sel_corner_br = next_sprite();      // 0x78fb2c

    for (int i = 0; i < 6; ++i) selection_brackets[i] = next_sprite();
    spice_pip_empty = next_sprite();
    spice_pip_full = next_sprite();
    for (int i = 0; i < 10; ++i) group_digits[i] = next_sprite();
    for (int i = 0; i < 11; ++i) credit_digits[i] = next_sprite();
    for (int i = 0; i < 64; ++i) shroud_sprites[i] = next_sprite();
    for (int i = 0; i < 8; ++i) crate_sprites[i] = next_sprite();  // DAT_007951a8[8]
    primary_star_green = next_sprite();  // DAT_00782058
    star_yellow = next_sprite();         // DAT_0078205c
    guard_arrow_green = next_sprite();   // DAT_00782060
    arrow_yellow = next_sprite();        // DAT_00782064
    for (int set = 0; set < 2; ++set) {
        for (int i = 0; i < 32; ++i) crater_sprites[set][i] = next_sprite();
    }
    for (int i = 0; i < 16; ++i) stealth_shimmer[i] = next_sprite();  // DAT_00786d50[16]
    for (int i = 0; i < 12; ++i) unstealt_masks[i] = next_sprite();   // DAT_006dc018[12]

    unit_sprites.assign(90 * 35 * 32, nullptr);
    for (int g = 0; g < num_unit_art; ++g) {
        for (int v = 0; v < unit_art_variants[g]; ++v) {
            for (int d = 0; d < unit_art_directions[g]; ++d) {
                const SpriteR16* s = next_sprite();
                if (g < 90 && v < 35 && d < 32) {
                    unit_sprites[(g * 35 + v) * 32 + d] = s;
                }
            }
        }
    }

    for (int g = 0; g < num_building_art; ++g) {
        const SpriteR16* found = next_sprite();
        if (g < 120) building_foundation[g] = found;
        const int nf = building_art_frames[g];
        for (int f = 0; f < nf; ++f) {
            const SpriteR16* s = next_sprite();
            if (g < 120 && f < 32) building_body[g][f] = s;
        }
        for (int f = 0; f < nf; ++f) {
            const SpriteR16* s = next_sprite();
            if (g < 120 && f < 32) building_damaged[g][f] = s;
        }
    }

    for (int w = 0; w < num_weapons; ++w) {
        for (int f = 0; f < weapon_art_frames[w]; ++f) {
            const SpriteR16* s = next_sprite();
            if (w < 64 && f < 32) weapon_sprites[w][f] = s;
        }
    }
    for (int e = 0; e < num_explosion_art; ++e) {
        for (int f = 0; f < explosion_art_frames[e]; ++f) {
            const SpriteR16* s = next_sprite();
            if (e < 64 && f < 40) explosion_sprites[e][f] = s;
        }
    }

    unit_icons.resize(num_units, nullptr);
    for (int i = 0; i < num_units; ++i) unit_icons[i] = next_sprite();
    for (int i = 0; i < 10; ++i) empty_unit_icons[i] = next_sprite(); // DAT_006e5858[10]
    building_icons.resize(num_buildings, nullptr);
    for (int i = 0; i < num_buildings; ++i) building_icons[i] = next_sprite();
    working_icon = next_sprite();  // 0x789194 working icon

    for (int i = 0; i < num_buildings; ++i) {
        for (int f = 0; f < building_anim1_frames[i]; ++f) {
            const SpriteR16* s = next_sprite();
            if (i < 100 && f < 42) building_anim1[i][f] = s;
        }
    }
    for (int i = 0; i < num_buildings; ++i) {
        for (int f = 0; f < building_anim2_frames[i]; ++f) {
            const SpriteR16* s = next_sprite();
            if (i < 100 && f < 42) building_anim2[i][f] = s;
        }
    }

    std::printf("GameData loaded: %u units, %u buildings, %u weapons (%d art), %u explosions, %u warheads, %zu/%zu DATA.R16 sprites!\n",
                num_units, num_buildings, num_weapons, num_weapon_art, num_explosions, num_warheads, cursor, data_r16.count());
    return cursor == data_r16.count();
}

bool GameData::load_rules_ini(const std::string& rules_path) {
    if (!std::filesystem::exists(rules_path)) return false;
    load_rules_ini_vars(rules_path, vars);
    base_vars = vars;
    return true;
}

void GameData::reset_mission_vars(const std::string& ini_path) const {
    vars = base_vars;
    std::error_code ec;
    if (!ini_path.empty() && std::filesystem::exists(ini_path, ec)) {
        load_rules_ini_vars(ini_path, vars);
    }
}

}  // namespace d2k
