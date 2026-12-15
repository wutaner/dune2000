#include "game/save_load.h"
#include "ai_league/builtin_ai.h"
#include "game/orig_events.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace d2k {

namespace {

constexpr uint32_t kSaveMagic = 0x534B3244u;  // "D2KS"
constexpr uint32_t kSaveVersion = 11;
// Load-time sanity caps, above anything a real game reaches: 8 sides x the 1000-slot object pool for units
// and buildings; bullets, explosions and corpses take no pool slot (ask_user #2), so their cap is generous.
constexpr uint32_t kMaxSavedObjects = 8u * 1000u;
constexpr uint32_t kMaxSavedEffects = 65536u;

// Version 9 (2026-12-02): no compatibility with earlier saves before the first release (user decision).
bool is_supported_save_version(uint32_t ver) {
    return ver == kSaveVersion;
}

// [modern] save format: these v2-era blocks are still part of the version 11 layout (only version 11 is read)
struct LegacyV2ProductionQueue {
    int building_type = -1;
    int progress = 0;
    int cost_paid = 0;
    bool paused = false;
    bool ready = false;
};

struct LegacyV2SideEconomy {
    int32_t cash = 2500;
    int32_t cash_drip = 0;
    int32_t total_harvested = 0;
    int32_t power_generated = 0;
    int32_t power_consumed = 0;
    LegacyV2ProductionQueue bldg_queue;
    std::array<LegacyV2ProductionQueue, 4> unit_queues{};
    int upgrade_bldg_id = 0;
    int upgrade_progress = 0;
    int upgrade_cost_paid = 0;
    int ai_attack_timer = 900;
    int ai_build_timer = 180;
    int ai_build_rate = 180;
    bool berserk = false;
};

struct LegacyV2BuildingEntity {
    int id = 0;
    uint8_t side = 0;
    uint8_t type = 0;
    int tile_x = 0;
    int tile_y = 0;
    int32_t x_fp = 0;
    int32_t y_fp = 0;
    uint8_t turret_facing = 0;
    int32_t hp = 0;
    int32_t max_hp = 0;
    bool selected = false;
    bool alive = true;
    bool repairing = false;
    bool is_primary = false;
    uint8_t upgrade_level = 0;
    int fire_cooldown = 0;
    int anim_tick = 0;
    int build_anim_frame = -1;
    int build_anim_delay = 0;
};

struct LegacyV2CrateItem {
    int tile_x = 0;
    int tile_y = 0;
    uint8_t kind = 0;
    bool alive = true;
};

struct LegacyV2SpiceBloom {
    int tile_x = 0;
    int tile_y = 0;
    int timer = 1500;
};

struct LegacyV2SandwormState {
    bool active = false;
    int32_t x_fp = 0;
    int32_t y_fp = 0;
    uint8_t facing = 0;
    int surface_ticks = 0;
    int cooldown_ticks = 1200;
    int target_unit_id = 0;
};

// v2..v7 layouts of the removed aircraft model (GameWorld::air_units / SandwormState / old carryall queue,
// replaced by the ported CUnit aircraft in roadmap 6c). Read and dropped when loading an old save.
struct LegacyCarryallQueueEntry {
    bool active = false;
    int unit_id = 0;
    int dst_tx = 0;
    int dst_ty = 0;
    bool to_spice = false;
    bool to_repair = false;
    int target_pad_id = 0;
    uint8_t wait_steps = 0;
};
struct LegacyAirUnit {
    int id = 0;
    uint8_t role = 0;
    uint8_t side = 0;
    uint8_t unit_type = 0;
    int32_t x_fp = 0, y_fp = 0, target_x_fp = 0, target_y_fp = 0, exit_x_fp = 0, exit_y_fp = 0;
    uint8_t facing = 0;
    int phase = 0;
    int carried_harv_id = 0;
    int target_pad_id = 0;
    int drop_tx = 0, drop_ty = 0;
    int wait_ticks = 0;
    int altitude = 0;
    uint8_t vstate = 0, turn_cd = 0;
    int32_t cur_speed_fp = 0, hp = 0, max_hp = 0;
    int bombs_left = 0;
    bool to_spice = false, to_repair_pad = false, one_shot_exit = false, starport_order = false;
    uint8_t deploy_action = 0;
    uint16_t unit_tag = 0;
    bool announce_reinf = false;
    int unload_timer = 0, unload_blocked_checks = 0;
    bool alive = true;
};

template <typename T>
void write_pod(std::ostream& os, const T& v) {
    os.write(reinterpret_cast<const char*>(&v), sizeof(T));
}

template <typename T>
bool read_pod(std::istream& is, T& v) {
    return static_cast<bool>(is.read(reinterpret_cast<char*>(&v), sizeof(T)));
}

void write_str(std::ostream& os, const std::string& s) {
    uint32_t len = static_cast<uint32_t>(s.size());
    write_pod(os, len);
    if (len > 0) os.write(s.data(), static_cast<std::streamsize>(len));
}

bool read_str(std::istream& is, std::string& s) {
    uint32_t len = 0;
    if (!read_pod(is, len) || len > 4096) return false;
    s.resize(len);
    if (len > 0 && !is.read(s.data(), static_cast<std::streamsize>(len))) return false;
    return true;
}

void write_queue(std::ostream& os, const ProductionQueue& q) {
    write_pod(os, q.building_type);
    write_pod(os, q.progress);
    write_pod(os, q.cost_paid);
    write_pod(os, q.paused);
    const bool done = q.done();                                       // was the "ready" flag (layout kept)
    write_pod(os, done);
}

bool read_queue(std::istream& is, ProductionQueue& q) {
    bool done = false;                                                // old "ready" flag (progress == 0x5a00)
    return read_pod(is, q.building_type) && read_pod(is, q.progress) &&
           read_pod(is, q.cost_paid) && read_pod(is, q.paused) && read_pod(is, done);
}

}  // namespace

std::string get_save_dir() {
#ifdef _WIN32
    static std::string cached_win_dir;
    if (!cached_win_dir.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(cached_win_dir, ec);
        return cached_win_dir;
    }

    auto starts_with_icase = [](const std::string& s, const char* env_name) -> bool {
        const char* v = std::getenv(env_name);
        if (!v || v[0] == '\0') return false;
        std::error_code ec;
        const std::string p = std::filesystem::weakly_canonical(std::filesystem::path(v), ec).string();
        if (p.empty() || s.size() < p.size()) return false;
        for (size_t i = 0; i < p.size(); ++i) {
            const char a = (s[i] == '/') ? '\\' : static_cast<char>(std::tolower(static_cast<unsigned char>(s[i])));
            const char b = (p[i] == '/') ? '\\' : static_cast<char>(std::tolower(static_cast<unsigned char>(p[i])));
            if (a != b) return false;
        }
        return s.size() == p.size() || s[p.size()] == '\\' || s[p.size()] == '/';
    };

    // Portable-first on Windows: use <exe_dir>/saves unless installed under Program Files / Windows or non-writable
    char mod_buf[MAX_PATH] = {};
    const DWORD mod_len = ::GetModuleFileNameA(nullptr, mod_buf, MAX_PATH);
    if (mod_len > 0 && mod_len < MAX_PATH) {
        std::error_code ec;
        const std::filesystem::path exe_dir = std::filesystem::weakly_canonical(std::filesystem::path(mod_buf), ec).parent_path();
        const std::string exe_str = exe_dir.string();
        const bool force_portable = std::filesystem::exists(exe_dir / "portable.txt", ec);
        const bool in_protected_sys_dir =
            !force_portable &&
            (starts_with_icase(exe_str, "ProgramFiles") ||
             starts_with_icase(exe_str, "ProgramFiles(x86)") ||
             starts_with_icase(exe_str, "ProgramW6432") ||
             starts_with_icase(exe_str, "SystemRoot"));
        if (!exe_str.empty() && !in_protected_sys_dir) {
            const std::filesystem::path cand = exe_dir / "saves";
            std::filesystem::create_directories(cand, ec);
            if (!ec) {
                const std::filesystem::path probe = cand / ".write_probe";
                std::ofstream pf(probe, std::ios::binary | std::ios::trunc);
                if (pf.good()) {
                    pf.close();
                    std::filesystem::remove(probe, ec);
                    cached_win_dir = cand.string();
                    return cached_win_dir;
                }
            }
        }
    }

    if (const char* appdata = std::getenv("APPDATA"); appdata && appdata[0] != '\0') {
        cached_win_dir = (std::filesystem::path(appdata) / "Dune2000").string();
    } else if (const char* up = std::getenv("USERPROFILE"); up && up[0] != '\0') {
        cached_win_dir = (std::filesystem::path(up) / "AppData" / "Roaming" / "Dune2000").string();
    } else {
        cached_win_dir = "saves";
    }
    std::error_code ec;
    std::filesystem::create_directories(cached_win_dir, ec);
    return cached_win_dir;
#elif defined(__linux__)
    const char* xdg = std::getenv("XDG_DATA_HOME");
    const char* home = std::getenv("HOME");
    std::filesystem::path dir = "saves";
    if (xdg && *xdg == '/') dir = std::filesystem::path(xdg) / "dune2000";
    else if (home && *home) dir = std::filesystem::path(home) / ".local/share/dune2000";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir.string();
#else
    const char* home = std::getenv("HOME");
    std::string dir = home ? (std::string(home) + "/Library/Application Support/Dune2000") : "saves";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
#endif
}

std::string get_custom_maps_dir() {
    std::string dir = get_save_dir() + "/maps";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
}

std::vector<std::string> get_extra_map_search_dirs(const std::string& data_dir) {
    std::vector<std::string> dirs;
    auto push_unique = [&](const std::filesystem::path& p) {
        if (p.empty()) return;
        const std::string s = p.string();
        for (const auto& existing : dirs) {
            if (existing == s) return;
        }
        dirs.push_back(s);
    };
    push_unique(std::filesystem::path(get_custom_maps_dir()));
    if (!data_dir.empty()) {
        std::filesystem::path dp(data_dir);
        // Support "./maps" next to "Dune 2000.app" or next to "Dune2000.exe" / "data/"
        push_unique(dp.parent_path() / "maps");
        if (dp.parent_path().filename() == "Resources" &&
            dp.parent_path().parent_path().filename() == "Contents") {
            // macOS bundle: <Folder containing Dune 2000.app>/maps
            push_unique(dp.parent_path().parent_path().parent_path().parent_path() / "maps");
        }
    }
    push_unique(std::filesystem::path("maps"));
    return dirs;
}

std::string get_save_slot_path(int slot) {
    return get_save_dir() + "/slot" + std::to_string(slot) + ".d2ks";
}

bool save_slot_exists(int slot) {
    return std::filesystem::exists(get_save_slot_path(slot));
}

bool delete_save_slot(int slot) {
    std::error_code ec;
    return std::filesystem::remove(get_save_slot_path(slot), ec);
}

std::string get_save_slot_name(int slot) {
    std::ifstream is(get_save_slot_path(slot), std::ios::binary);
    if (!is) return "";
    uint32_t magic = 0, ver = 0;
    std::string mid, custom;
    bool sk = false;
    uint32_t tick = 0;
    int32_t cash = 0;
    if (!read_pod(is, magic) || magic != kSaveMagic || !read_pod(is, ver) || !is_supported_save_version(ver)) {
        return "";
    }
    if (!read_str(is, mid) || !read_pod(is, sk) || !read_pod(is, tick) || !read_pod(is, cash)) {
        return "";
    }
    if (ver >= 3 && read_str(is, custom) && !custom.empty()) {
        return custom;
    }
    return mid;
}

std::string get_save_slot_label(int slot) {
    std::ifstream is(get_save_slot_path(slot), std::ios::binary);
    if (!is) return "SLOT " + std::to_string(slot) + " - [EMPTY]";
    uint32_t magic = 0, ver = 0;
    std::string mid, custom;
    bool sk = false;
    uint32_t tick = 0;
    int32_t cash = 0;
    if (!read_pod(is, magic) || magic != kSaveMagic || !read_pod(is, ver) || !is_supported_save_version(ver)) {
        return "SLOT " + std::to_string(slot) + " - [OLD/INVALID]";
    }
    if (!read_str(is, mid) || !read_pod(is, sk) || !read_pod(is, tick) || !read_pod(is, cash)) {
        return "SLOT " + std::to_string(slot) + " - [CORRUPT]";
    }
    if (ver >= 3) {
        read_str(is, custom);
    }
    if (mid == "@GLOBE") {
        uint8_t gh = 0;
        int32_t gm = 1, gd_diff = 1;
        read_pod(is, gh);
        read_pod(is, gm);
        read_pod(is, gd_diff);
        const char* hname = (gh == 1) ? "Harkonnen" : (gh == 2) ? "Ordos" : "Atreides";
        const std::string title = custom.empty() ? (std::string(hname) + " Campaign") : custom;
        char gbuf[128];
        std::snprintf(gbuf, sizeof(gbuf), "%s (Map M%d)", title.c_str(), std::clamp<int>(gm, 1, 9));
        return gbuf;
    }
    const std::string& title = custom.empty() ? mid : custom;
    char buf[128];
    std::snprintf(buf, sizeof(buf), "%s ($%d, %um%02us)",
                  title.c_str(), cash,
                  (tick / 20) / 60, (tick / 20) % 60);
    return buf;
}

bool is_globe_save_file(const std::string& path) {
    std::ifstream is(path, std::ios::binary);
    if (!is) return false;
    uint32_t magic = 0, ver = 0;
    std::string mid;
    if (!read_pod(is, magic) || magic != kSaveMagic || !read_pod(is, ver) || !is_supported_save_version(ver)) {
        return false;
    }
    return read_str(is, mid) && mid == "@GLOBE";
}

bool is_globe_save(int slot) {
    return is_globe_save_file(get_save_slot_path(slot));
}

bool save_globe_game(const std::string& path, uint8_t house, int mission_num, int difficulty,
                     const std::string& custom_name) {
    std::ofstream os(path, std::ios::binary);
    if (!os) return false;
    const std::string mid = "@GLOBE";
    const bool sk = false;
    const uint32_t tick = 0;
    const int32_t cash = 0;
    const uint8_t h = static_cast<uint8_t>(house % 3u);
    const int32_t m = std::clamp(mission_num, 1, 9);
    const int32_t d = std::clamp(difficulty, 0, 2);
    write_pod(os, kSaveMagic);
    write_pod(os, kSaveVersion);
    write_str(os, mid);
    write_pod(os, sk);
    write_pod(os, tick);
    write_pod(os, cash);
    write_str(os, custom_name);
    write_pod(os, h);
    write_pod(os, m);
    write_pod(os, d);
    return static_cast<bool>(os);
}

bool load_globe_save_info(const std::string& path, uint8_t& out_house, int& out_mission_num, int& out_difficulty) {
    std::ifstream is(path, std::ios::binary);
    if (!is) return false;
    uint32_t magic = 0, ver = 0;
    std::string mid, custom;
    bool sk = false;
    uint32_t tick = 0;
    int32_t cash = 0;
    if (!read_pod(is, magic) || magic != kSaveMagic || !read_pod(is, ver) || !is_supported_save_version(ver)) {
        return false;
    }
    if (!read_str(is, mid) || mid != "@GLOBE" || !read_pod(is, sk) || !read_pod(is, tick) || !read_pod(is, cash)) {
        return false;
    }
    if (ver >= 3 && !read_str(is, custom)) return false;
    uint8_t gh = 0;
    int32_t gm = 1, gd_diff = 1;
    if (!read_pod(is, gh) || !read_pod(is, gm) || !read_pod(is, gd_diff)) return false;
    out_house = static_cast<uint8_t>(gh % 3u);
    out_mission_num = std::clamp<int>(gm, 1, 9);
    out_difficulty = std::clamp<int>(gd_diff, 0, 2);
    return true;
}

std::vector<SaveListEntry> list_saved_games(bool include_empty_slot, const std::string& empty_label) {
    std::vector<SaveListEntry> out;
    struct FoundSlot {
        int slot;
        std::filesystem::file_time_type mtime;
    };
    std::vector<FoundSlot> found;
    std::vector<int> used_nums;
    std::error_code ec;
    const std::string dir = get_save_dir();
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
        if (!e.is_regular_file()) continue;
        const std::string fn = e.path().filename().string();
        if (fn.size() >= 10 && fn.rfind("slot", 0) == 0 && fn.substr(fn.size() - 5) == ".d2ks") {
            const int s = std::atoi(fn.substr(4, fn.size() - 9).c_str());
            if (s >= 1 && s <= 999) {
                std::error_code tec;
                const auto mt = e.last_write_time(tec);
                found.push_back({s, mt});
                used_nums.push_back(s);
            }
        }
    }
    std::sort(used_nums.begin(), used_nums.end());
    used_nums.erase(std::unique(used_nums.begin(), used_nums.end()), used_nums.end());
    // [modern] save list, newest first by file time
    std::sort(found.begin(), found.end(), [](const FoundSlot& a, const FoundSlot& b) {
        if (a.mtime != b.mtime) return a.mtime > b.mtime;
        return a.slot < b.slot;
    });

    if (include_empty_slot) {
        int free_slot = 1;
        while (std::binary_search(used_nums.begin(), used_nums.end(), free_slot)) {
            ++free_slot;
        }
        out.push_back(SaveListEntry{free_slot, false, empty_label, ""});
    }
    for (const auto& fs : found) {
        std::string title = get_save_slot_name(fs.slot);
        if (title.empty()) continue;
        out.push_back(SaveListEntry{fs.slot, true, get_save_slot_label(fs.slot), std::move(title)});
    }
    return out;
}

bool save_game(const std::string& path, const GameWorld& world, const std::string& custom_name,
               const SaveOptions* options) {
    std::ofstream os(path, std::ios::binary);
    if (!os) return false;

    const uint8_t ps = world.player_side();
    write_pod(os, kSaveMagic);
    write_pod(os, kSaveVersion);
    write_str(os, world.mission.mission_id);
    write_pod(os, world.is_skirmish);
    write_pod(os, world.tick);
    write_pod(os, world.economy[ps].total_credits());
    write_str(os, custom_name);

    write_pod(os, world.mission.player_side);
    write_pod(os, world.mission.mission_timer);
    write_pod(os, world.spice_goal);
    write_pod(os, world.outcome);
    write_pod(os, world.outcome_ticks);
    write_pod(os, world.superweapon_charge);
    write_pod(os, world.airstrike_charge);
    write_pod(os, world.crates_enabled);
    write_pod(os, world.crate_spawn_timer);
    write_pod(os, world.difficulty);
    write_pod(os, world.worms_level);
    write_pod(os, world.shroud_enabled);
    const bool upg_p = world.upgrade_paused || world.economy[ps].upgrade_paused;
    write_pod(os, upg_p);
    write_pod(os, world.last_event_x);
    write_pod(os, world.last_event_y);
    write_pod(os, world.mission.side_house);
    write_pod(os, world.mission.side_tech);
    write_pod(os, world.mission.diplomacy);
    write_pod(os, world.mission.next_entity_id);
    for (int s = 0; s < 8; ++s) {
        const auto& ec = world.economy[s];
        write_pod(os, ec.cash);
        write_pod(os, ec.cash_drip);
        write_pod(os, ec.spice);
        write_pod(os, ec.spice_drip);
        write_pod(os, ec.total_harvested);
        write_pod(os, ec.power_generated);
        write_pod(os, ec.power_consumed);
        write_queue(os, ec.bldg_queue);
        for (int q = 0; q < 4; ++q) write_queue(os, ec.unit_queues[q]);
        write_pod(os, ec.group_upgrade_level);
        write_pod(os, ec.starport_basket_cost);
        write_pod(os, ec.upgrade_bldg_id);
        write_pod(os, ec.upgrade_progress);
        write_pod(os, ec.upgrade_cost_paid);
        write_pod(os, ec.ai_attack_timer);
        write_pod(os, ec.ai_build_timer);
        write_pod(os, ec.ai_build_rate);
        write_pod(os, ec.berserk);
        // 0x46bff0 persistent build lists (side +0x260b4/+0x260bc, +0x261ac/+0x261b4)
        write_pod(os, ec.bldg_list);
        write_pod(os, ec.bldg_list_n);
        write_pod(os, ec.unit_list);
        write_pod(os, ec.unit_list_n);
        write_pod(os, ec.base_rect_262e8);                            // +0x262e8..+0x262eb
    }
    write_pod(os, world.side_casualties);
    write_pod(os, world.side_buildings_lost);
    write_pod(os, world.side_units_built);
    write_pod(os, world.side_units_total);
    write_pod(os, world.side_enemy_units_killed);
    write_pod(os, world.side_enemy_bldgs_killed);
    std::array<int, 30> leg_sp_prices{};
    std::array<uint8_t, 30> leg_sp_basket{};
    std::array<uint8_t, 30> leg_sp_stock{};
    for (int i = 0; i < 30; ++i) {
        leg_sp_prices[i] = world.economy[ps].starport_prices[i];
        leg_sp_basket[i] = world.economy[ps].starport_basket[i];
        leg_sp_stock[i]  = static_cast<uint8_t>(world.economy[ps].starport_stock[i]);
    }
    write_pod(os, leg_sp_prices);
    write_pod(os, leg_sp_basket);
    write_pod(os, leg_sp_stock);
    write_pod(os, world.economy[ps].starport_price_timer);
    write_pod(os, world.economy[ps].starport_stock_timer);
    {
        const LegacyV2SandwormState lw{};  // v3..v7 sandworm block (worms are units since roadmap 6c)
        write_pod(os, lw.active);
        write_pod(os, lw.x_fp);
        write_pod(os, lw.y_fp);
        write_pod(os, lw.facing);
        write_pod(os, lw.surface_ticks);
        write_pod(os, lw.cooldown_ticks);
        write_pod(os, lw.target_unit_id);
    }

    // Map dynamic tile states (including concrete owner bits & cumulative tile_damage!)
    const uint32_t ntiles = static_cast<uint32_t>(world.mission.tiles.size());
    write_pod(os, ntiles);
    for (const auto& t : world.mission.tiles) {
        write_pod(os, t.spice_level);
        write_pod(os, t.shroud);
        write_pod(os, t.crater_idx);
        write_pod(os, t.tile_damage);
        write_pod(os, t.has_concrete);
        const uint8_t conc_owner = static_cast<uint8_t>((t.flags >> 17) & 7u);
        write_pod(os, conc_owner);
    }

    // Units
    const uint32_t nunits = static_cast<uint32_t>(world.mission.units.size());
    write_pod(os, nunits);
    for (const auto& u : world.mission.units) {
        write_pod(os, u.id);
        write_pod(os, u.side);
        write_pod(os, u.type);
        write_pod(os, u.x_fp);
        write_pod(os, u.y_fp);
        write_pod(os, u.sub_slot);
        write_pod(os, u.facing);
        write_pod(os, u.turret_facing);
        write_pod(os, u.move_turn_cd);
        write_pod(os, u.turret_turn_cd);
        write_pod(os, u.hp);
        write_pod(os, u.max_hp);
        write_pod(os, u.control_group);
        write_pod(os, u.alive);
        write_pod(os, u.order);
        write_pod(os, u.target_entity_id);
        write_pod(os, u.target_is_air);
        write_pod(os, u.target_ground_x_fp);
        write_pod(os, u.target_ground_y_fp);
        write_pod(os, u.fire_cooldown);
        write_pod(os, u.retarget_timer);
        write_pod(os, u.spice_carried);
        write_pod(os, u.harvest_timer);
        write_pod(os, u.home_refinery_id);
        write_pod(os, u.last_spice_x);
        write_pod(os, u.last_spice_y);
        write_pod(os, u.original_side);
        write_pod(os, u.deviate_timer);
        write_pod(os, u.stealth_reveal_ticks);
        write_pod(os, u.saboteur_cloaked);
        write_pod(os, u.cloak_energy);
        write_pod(os, u.explode_countdown);
        write_pod(os, u.thumping);
        write_pod(os, u.thump_ticks);
        write_pod(os, uint8_t{0});   // v3..v7 worm_eaten (now +0x29, ST6B tail)
        write_pod(os, int32_t{0});   // v3..v7 worm_sleep_ticks (now +0x25, ST6B tail)
        write_pod(os, u.airlifted);
        write_pod(os, u.manual_hold);
        write_pod(os, u.guard_x_fp);
        write_pod(os, u.guard_y_fp);
        const uint32_t plen = static_cast<uint32_t>(u.path.size());
        write_pod(os, plen);
        write_pod(os, u.path_index);
        for (const auto& wp : u.path) write_pod(os, wp);
    }

    // Buildings
    const uint32_t nbldgs = static_cast<uint32_t>(world.mission.buildings.size());
    write_pod(os, nbldgs);
    for (const auto& b : world.mission.buildings) {
        write_pod(os, b.id);
        write_pod(os, b.side);
        write_pod(os, b.type);
        write_pod(os, b.tile_x);
        write_pod(os, b.tile_y);
        write_pod(os, b.x_fp);
        write_pod(os, b.y_fp);
        write_pod(os, b.turret_facing);
        write_pod(os, b.hp);
        write_pod(os, b.max_hp);
        write_pod(os, b.alive);
        write_pod(os, b.repairing);
        write_pod(os, b.is_primary);
        write_pod(os, b.degrades_no_concrete);
        write_pod(os, b.upgrade_level);
        write_pod(os, b.fire_cooldown);
        write_pod(os, b.anim_tick);
        write_pod(os, b.build_anim_frame);
        write_pod(os, b.build_anim_delay);
    }

    // Air units: v2..v7 list, empty since roadmap 6c (aircraft are units, AIR6 tail below)
    write_pod(os, uint32_t{0});

    // Projectiles, Corpses & Explosions (v3+)
    const uint32_t nproj = static_cast<uint32_t>(world.projectiles.size());
    write_pod(os, nproj);
    for (const auto& p : world.projectiles) {
        write_pod(os, p.id);
        write_pod(os, p.side);
        write_pod(os, p.weapon_id);
        write_pod(os, p.x_fp);
        write_pod(os, p.y_fp);
        write_pod(os, p.target_x_fp);
        write_pod(os, p.target_y_fp);
        write_pod(os, p.vx_fp);
        write_pod(os, p.vy_fp);
        write_pod(os, p.target_entity_id);
        write_pod(os, p.target_is_building);
        write_pod(os, p.target_is_air);
        write_pod(os, p.sonic_wave);
        write_pod(os, p.dir);
        write_pod(os, p.ticks_left);
        write_pod(os, p.alive);
        const uint32_t nhit = static_cast<uint32_t>(p.hit_ids.size());
        write_pod(os, nhit);
        for (int hid : p.hit_ids) write_pod(os, hid);
    }
    const uint32_t ncorpses = static_cast<uint32_t>(world.corpses.size());
    write_pod(os, ncorpses);
    for (const auto& c : world.corpses) {
        write_pod(os, c.type);
        write_pod(os, c.side);
        write_pod(os, c.death_anim);
        write_pod(os, c.x_fp);
        write_pod(os, c.y_fp);
        write_pod(os, c.ticks_left);
        write_pod(os, c.grenadier_blast);
        write_pod(os, c.alive);
    }
    const uint32_t nexp = static_cast<uint32_t>(world.explosions.size());
    write_pod(os, nexp);
    for (const auto& e : world.explosions) {
        write_pod(os, e.type);
        write_pod(os, e.side);
        write_pod(os, e.x_fp);
        write_pod(os, e.y_fp);
        write_pod(os, e.frame);
        write_pod(os, e.frame_delay);
        write_pod(os, e.max_frames);
        write_pod(os, e.alive);
    }

    // Crates & Spice Blooms
    const uint32_t ncrates = static_cast<uint32_t>(world.crates.size());
    write_pod(os, ncrates);
    for (const auto& cr : world.crates) {
        write_pod(os, cr.tile_x);
        write_pod(os, cr.tile_y);
        write_pod(os, cr.kind);
        write_pod(os, cr.hp);
        write_pod(os, cr.alive);
    }
    const uint32_t nblooms = static_cast<uint32_t>(world.spice_blooms.size());
    write_pod(os, nblooms);
    for (const auto& sb : world.spice_blooms) {
        write_pod(os, sb.tile_x);
        write_pod(os, sb.tile_y);
        write_pod(os, sb.timer);
        write_pod(os, sb.respawns);
        const uint8_t enc_stage = (sb.stage >= 7 && sb.stage <= 10) ? sb.stage : (sb.matured ? 10u : 7u);
        write_pod(os, enc_stage);
        write_pod(os, sb.alive);
    }

    // Mission event/condition dynamic state
    const uint32_t ncond = static_cast<uint32_t>(world.mission.conditions.size());
    write_pod(os, ncond);
    for (const auto& c : world.mission.conditions) {
        write_pod(os, c.arg2);
        write_pod(os, c.base_tick);
        write_pod(os, c.flag_value);
        write_pod(os, c.run_count);
    }
    const uint32_t nev = static_cast<uint32_t>(world.mission.events.size());
    write_pod(os, nev);
    for (const auto& e : world.mission.events) {
        write_pod(os, e.event_flags);
        write_pod(os, e.fired);
    }

    // v4 deterministic lockstep & exact unit/building sub-step state trailer
    write_pod(os, world.sim_seed);
    for (const auto& u : world.mission.units) {
        write_pod(os, u.crate_stealthed);
        write_pod(os, u.turning_in_place);
        write_pod(os, u.move_speed_fp);
        write_pod(os, u.move_steps);
        write_pod(os, u.move_half_steps);
        write_pod(os, u.route_mode);
        write_pod(os, u.saved_order);
        write_pod(os, u.saved_goal_tx);
        write_pod(os, u.saved_goal_ty);
        write_pod(os, u.suppression_ticks);
        write_pod(os, u.prone);
        write_pod(os, u.stealth_fade_step);
        write_pod(os, u.deploy_pending);
        write_pod(os, u.move_from_tx);
        write_pod(os, u.move_from_ty);
        write_pod(os, u.move_to_tx);
        write_pod(os, u.move_to_ty);
        write_pod(os, u.move_to_slot);
        write_pod(os, u.move_from_released);
    }
    for (const auto& b : world.mission.buildings) {
        write_pod(os, b.turret_turn_cd);
        write_pod(os, b.anim2_ticks);
    }
    for (const auto& p : world.projectiles) {
        write_pod(os, p.z_fp);
        write_pod(os, p.vz_fp);
        write_pod(os, p.flags);
        write_pod(os, p.delay_ticks);
        write_pod(os, p.total_steps);
        write_pod(os, p.frame);
    }
    for (const auto& e : world.explosions) {
        write_pod(os, e.z_px);
        write_pod(os, e.age_ticks);
        write_pod(os, e.flags);
    }
    for (const auto& cr : world.crates) {
        write_pod(os, cr.timer);
        write_pod(os, cr.ext_data);
        write_pod(os, cr.image);
    }
    for (const auto& sb : world.spice_blooms) {
        write_pod(os, sb.ext_data);
    }
    // D3 deterministic per-side 10-queue, persistent tech, Starport[60], & AI state
    for (int s = 0; s < 8; ++s) {
        const auto& ec = world.economy[s];
        for (int q = 0; q < 10; ++q) {
            if (q >= 4) write_queue(os, ec.unit_queues[q]);
            write_pod(os, ec.unit_queues[q].ai_dispatched);
        }
        write_pod(os, ec.unlocked_buildings);
        write_pod(os, ec.upgrading_group);
        write_pod(os, ec.starport_icons);
        write_pod(os, ec.starport_prices);
        write_pod(os, ec.starport_stock);   // +0x24358 dwords
        write_pod(os, ec.starport_basket);
        write_pod(os, ec.starport_price_timer);
        write_pod(os, ec.starport_stock_timer);
        write_pod(os, ec.ai_starport_buy_pct);
        write_pod(os, ec.ai_target_side);
        write_pod(os, ec.ai_recalc_side_cd);
        write_pod(os, ec.ai_groups);
        const uint32_t nib = static_cast<uint32_t>(world.mission.ai_init_bldgs[s].size());
        write_pod(os, nib);
        for (const auto& ib : world.mission.ai_init_bldgs[s]) {
            write_pod(os, ib.rebuild_count);
            write_pod(os, ib.rebuild_timer);
            write_pod(os, ib.was_alive);
        }
    }

    // v5 exact 0x8fc8c0 / 0x41f670 / 0x41c070 unit combat/protection, bullet shooter & full sync-CRC32 trailer
    for (const auto& u : world.mission.units) {
        write_pod(os, u.move_goal_tx);
        write_pod(os, u.move_goal_ty);
        write_pod(os, u.repath_wait_ticks);
        write_pod(os, u.group28);
        write_pod(os, u.last_attacker_id);
        write_pod(os, u.last_attacker_side);
        write_pod(os, u.ticks_since_attacked);
        write_pod(os, u.stationary_ticks);
        write_pod(os, u.ai_engaged);
        write_pod(os, u.ai_protection_active);
    }
    for (const auto& p : world.projectiles) {
        write_pod(os, p.shooter_entity_id);
    }
    for (int s = 0; s < 8; ++s) {
        const auto& ec = world.economy[s];
        write_pod(os, ec.ai_ready_blocked_checks);
        write_pod(os, ec.ai_target_bldg_x);
        write_pod(os, ec.ai_target_bldg_y);
        write_pod(os, ec.ai_pending_bldg_type);
        write_pod(os, ec.ai_concrete_mask);
    }
    write_pod(os, world.side_defeated);
    write_pod(os, world.next_elimination_rank);
    for (const auto& t : world.mission.tiles) {
        write_pod(os, t.explored_mask);
    }

    // [modern] v6 trailer of our runtime state: AirUnit pad/vstate/unload, BuildingEntity burn/manual_target,
    // UnitEntity anim/smoke/tag/guard_group, SideEconomy carryall_queue/pending_deliveries, selling/dying visuals & tile_index
    write_pod(os, world.prev_viewer_power_pct);
    write_pod(os, world.viewer_radar_latched);
    write_pod(os, world.side_buildings_built);
    write_pod(os, world.side_active);
    write_pod(os, world.side_is_human);
    write_pod(os, world.side_finish_rank);
    write_pod(os, world.mission.side_color);
    write_pod(os, world.mission.mission_vars);
    for (const auto& t : world.mission.tiles) {
        write_pod(os, t.tile_index);
    }
    for (const auto& u : world.mission.units) {
        write_pod(os, u.idle_turret_goal);
        write_pod(os, u.anim_frame);
        write_pod(os, u.fire_anim_ticks);
        write_pod(os, u.smoke_timer);
        write_pod(os, u.attacked_in_window);
        write_pod(os, u.inf_anim_sub_timer);
        write_pod(os, u.tag);
        write_pod(os, u.ai_in_guard_group);
    }
    for (const auto& b : world.mission.buildings) {
        write_pod(os, b.burn_timer);
        write_pod(os, b.emitter_mask);
        write_pod(os, b.prev_hp_seen);
        write_pod(os, b.tag);
        write_pod(os, b.manual_target_id);
        write_pod(os, b.manual_target_is_bldg);
        write_pod(os, b.was_captured);
    }
    for (int s = 0; s < 8; ++s) {
        const auto& ec = world.economy[s];
        write_pod(os, ec.upgrade_paused);
        write_pod(os, ec.ai_superweapon_charge);
        write_pod(os, ec.ai_airstrike_charge);
        write_pod(os, ec.low_money_latched);
        const std::array<LegacyCarryallQueueEntry, 32> legacy_q{};  // v6..v7 queue (AIR6 tail holds the real one)
        write_pod(os, legacy_q);
        write_pod(os, uint32_t{0});                                  // v6..v7 pending deliveries
    }
    const uint32_t nsv = static_cast<uint32_t>(world.selling_visuals.size());
    write_pod(os, nsv);
    for (const auto& sv : world.selling_visuals) write_pod(os, sv);
    const uint32_t ndv = static_cast<uint32_t>(world.dying_vehicles.size());
    write_pod(os, ndv);
    for (const auto& dv : world.dying_vehicles) write_pod(os, dv);

    // v7: screen shake counter draws from sim_rand (0x446690), so it is authoritative state.
    write_pod(os, world.screen_shake_ticks);
    write_pod(os, world.screen_shake_y);
    for (const auto& u : world.mission.units) {
        write_pod(os, u.st); write_pod(os, u.prev_st); write_pod(os, u.f19); write_pod(os, u.f1e);
        write_pod(os, u.path_len74); write_pod(os, u.path_val76); write_pod(os, u.wait78);
        write_pod(os, u.flag7a); write_pod(os, u.uflags);
    }
    // v7 tail, part 2: MapTile::oflags (original CTile flags) and the orig_map registries. Not
    // rebuildable from the rest of the save: stale side bits (0x44df60 keeps them, 0x44e120 restores
    // them from bits 25..27), ChangeUnitOwner leaving blockFrom unmarked, aircraft clearing a shared
    // 0x800000, the original spice decrement 6/7 -> 2, etc. exist only in the word itself.
    {
        const uint32_t marker = 0x474c464fu;  // "OFLG"
        write_pod(os, marker);
        const uint32_t nt = static_cast<uint32_t>(world.mission.tiles.size());
        write_pod(os, nt);
        for (const auto& t : world.mission.tiles) write_pod(os, t.oflags);
        const uint32_t nr = static_cast<uint32_t>(world.orig_unit_regs.size());
        write_pod(os, nr);
        for (const auto& r : world.orig_unit_regs) {
            write_pod(os, r.id); write_pod(os, r.mode); write_pod(os, r.side);
            write_pod(os, r.fx); write_pod(os, r.fy); write_pod(os, r.fslot);
            write_pod(os, r.tx); write_pod(os, r.ty); write_pod(os, r.tslot);
        }
        const uint32_t nb = static_cast<uint32_t>(world.orig_bldg_regs.size());
        write_pod(os, nb);
        for (const auto& r : world.orig_bldg_regs) {
            write_pod(os, r.id); write_pod(os, r.type); write_pod(os, r.side); write_pod(os, r.x); write_pod(os, r.y);
        }
    }
    // v7 tail, part 3: original movement core fields (roadmap 5c, orig_move.cpp) and the per-side
    // object index pool (CUnit +0x8c).
    {
        const uint32_t marker = 0x35564f4du;  // "MOV5"
        write_pod(os, marker);
        for (const auto& u : world.mission.units) {
            write_pod(os, u.dest_x); write_pod(os, u.dest_y);
            write_pod(os, u.bf_x); write_pod(os, u.bf_y); write_pod(os, u.bt_x); write_pod(os, u.bt_y);
            write_pod(os, u.dpx_fp); write_pod(os, u.dpy_fp);
            for (uint8_t v : u.route_x) write_pod(os, v);
            for (uint8_t v : u.route_y) write_pod(os, v);
            write_pod(os, u.repair_pad5a); write_pod(os, u.obj_index); write_pod(os, u.obj_pool_side);
            write_pod(os, u.bridge_order); write_pod(os, u.bridge_goal_x); write_pod(os, u.bridge_goal_y);
        }
        for (int s = 0; s < 8; ++s) {
            write_pod(os, world.obj_fresh_top[s]);
            const uint32_t nf = static_cast<uint32_t>(world.obj_freed[s].size());
            write_pod(os, nf);
            for (uint16_t v : world.obj_freed[s]) write_pod(os, v);
        }
    }
    // v7 tail, part 4: original combat fields (roadmap 6a, orig_combat.cpp): CUnit +0x2b / +0x2f,
    // CBuilding +0x8c and the aircraft-target bit of the building target.
    {
        const uint32_t marker = 0x36424d43u;  // "CMB6"
        write_pod(os, marker);
        for (const auto& u : world.mission.units) {
            write_pod(os, u.fired_ago); write_pod(os, u.corpse2f);
        }
        for (const auto& b : world.mission.buildings) {
            write_pod(os, b.obj_index); write_pod(os, b.obj_pool_side); write_pod(os, b.manual_target_is_air);
        }
    }
    // v7 tail, part 5: remaining ground states (roadmap 6b, orig_states.cpp): CUnit +0x25 / +0x29 / +0x20 /
    // +0x58 and CBuilding +0x28 & 0x1000000.
    {
        const uint32_t marker = 0x42365453u;  // "ST6B"
        write_pod(os, marker);
        for (const auto& u : world.mission.units) {
            write_pod(os, u.f25); write_pod(os, u.f29); write_pod(os, u.inf_act20); write_pod(os, u.ref58);
        }
        for (const auto& b : world.mission.buildings) write_pod(os, b.being_entered);
    }
    // v8 tail, part 6: aircraft and sandworms as units (roadmap 6c, orig_air.cpp): CUnit +0x3c / +0x26 /
    // +0x00, CSide carryall queue +0x2660c / +0x2688c / +0x2688d / +0x245c0, delivery records +0x262ec, +0x262a5.
    {
        const uint32_t marker = 0x36524941u;  // "AIR6"
        write_pod(os, marker);
        for (const auto& u : world.mission.units) {
            write_pod(os, u.z_fp); write_pod(os, u.carry_state26); write_pod(os, u.move_speed_fp);
        }
        for (int s = 0; s < 8; ++s) {
            const auto& ec = world.economy[s];
            write_pod(os, ec.carryall_queue);
            write_pod(os, ec.carryall_slots); write_pod(os, ec.carryall_live); write_pod(os, ec.carryalls_free);
            write_pod(os, ec.deliveries);
            write_pod(os, ec.frigate_inbound);
        }
    }
    // v8 tail, part 7: original building fields (roadmap 6d, orig_building.cpp): CBuilding +0x30 / +0x28 /
    // +0x3e / +0x3f / +0x3b / +0x41 / +0x40, and the primary slots CSide +0x26098..+0x260ac.
    {
        const uint32_t marker = 0x36444c42u;  // "BLD6"
        write_pod(os, marker);
        for (const auto& b : world.mission.buildings) {
            write_pod(os, b.bst); write_pod(os, b.bflags); write_pod(os, b.anim3e); write_pod(os, b.anim3f);
            write_pod(os, b.death3b); write_pod(os, b.age41); write_pod(os, b.seller40); write_pod(os, b.orig_init);
        }
        for (int s = 0; s < 8; ++s) write_pod(os, world.economy[s].primary_bldg_id);
    }
    // v8 tail, part 8: the order queue (roadmap 7, orig_orders.cpp): pending nodes (single-player latency
    // DAT_004e3ae8 = 2 ticks, 0x45b9b0) and the node counter, and CBuilding +0x14 / +0x15 (state 6 square).
    {
        const uint32_t marker = 0x3744524fu;  // "ORD7"
        write_pod(os, marker);
        write_pod(os, world.sp_order_seq);
        write_pod(os, static_cast<uint32_t>(world.pending_orders.size()));
        for (const auto& o : world.pending_orders) write_pod(os, o);
        for (const auto& b : world.mission.buildings) {
            write_pod(os, b.sq14x); write_pod(os, b.sq14y);
        }
    }
    // v8 tail, part 9: the CAI records (roadmap 8a, orig_ai.cpp): the 8 x 0x1db8-byte images of
    // DAT_004f4118, CSide +0x262a4 (purchase packer lock) and +0x2652d (PlaceBuilding node pending).
    {
        const uint32_t marker = 0x38494143u;  // "CAI8"
        write_pod(os, marker);
        for (int s = 0; s < 8; ++s) {
            write_pod(os, world.cai[s].m);
            write_pod(os, world.economy[s].starport_purchase_lock);
            write_pod(os, world.economy[s].bldg_place_pending);
        }
    }
    // v8 tail, part 10: AI military side (roadmap 8b): building +0x50 / +0x52 first attacker. (Unit +0x28 is
    // UnitEntity::group28, saved in the unit block; the 32 groups are inside the CAI records above.)
    {
        const uint32_t marker = 0x42384941u;  // "AI8B"
        write_pod(os, marker);
        for (const auto& b : world.mission.buildings) {
            write_pod(os, b.atk50);
            write_pod(os, b.atk52_id);
        }
    }
    // v8 tail, part 11: the event system (roadmap 9, orig_events.cpp): condition / event records,
    // condition results, variables {prev, tick} (values are mission_vars above), Block / Loop flags,
    // the 0x455290 caches, DAT_006b63c8 / DAT_006b7050, the tick roll and the selection copies +0x0f.
    {
        const uint32_t marker = 0x39545645u;  // "EVT9"
        write_pod(os, marker);
        const auto& e = world.evs;
        write_pod(os, e.cond);
        write_pod(os, e.ncond);
        write_pod(os, e.nev);
        for (uint32_t i = 0; i < e.nev && i < e.ev.size(); ++i) write_pod(os, e.ev[i]);
        write_pod(os, e.cond_result);
        write_pod(os, e.var_prev);
        write_pod(os, e.var_tick);
        write_pod(os, e.exit_flag);
        write_pod(os, e.break_flag);
        write_pod(os, e.continue_flag);
        write_pod(os, e.has_bldg);
        write_pod(os, e.has_unit);
        write_pod(os, e.unit_mask);
        write_pod(os, e.game_over);
        write_pod(os, e.non_ai_alive);
        write_pod(os, world.event_tick_roll);
        for (const auto& u : world.mission.units) write_pod(os, u.sel0f);
        for (const auto& b : world.mission.buildings) write_pod(os, b.sel0f);
    }
    // v8 tail, part 12: production records (roadmap 11, orig_production.cpp): every field of the building
    // slot +0x2651c, the 10 unit slots +0x26530 and the upgrade slot +0x265f8.
    {
        const uint32_t marker = 0x31314450u;  // "PD11"
        write_pod(os, marker);
        auto wq = [&](const ProductionQueue& q) {
            write_pod(os, q.building_type);
            write_pod(os, q.progress);
            write_pod(os, q.prev_progress);
            write_pod(os, q.paid_f32);
            write_pod(os, q.cost_paid);
            write_pod(os, q.paused);
            write_pod(os, q.ai_dispatched);
        };
        for (int s = 0; s < 8; ++s) {
            const auto& ec = world.economy[s];
            wq(ec.bldg_queue);
            for (const auto& q : ec.unit_queues) wq(q);
            write_pod(os, ec.upgrading_group);
            write_pod(os, ec.upgrade_progress);
            write_pod(os, ec.upgrade_prev_progress);
            write_pod(os, ec.upgrade_paid_f32);
            write_pod(os, ec.upgrade_cost_paid);
            write_pod(os, ec.upgrade_paused);
        }
    }
    // v8 tail, part 13: roadmap 9b event fields: unmirrored CUnit / CBuilding bytes, crate slot bytes +5 / +7,
    // bullet +0x60 / explosion +0x3a tags and the per-type CSide counters.
    {
        const uint32_t marker = 0x42395645u;  // "EV9B"
        write_pod(os, marker);
        for (const auto& u : world.mission.units) write_pod(os, u.rawx);
        for (const auto& b : world.mission.buildings) write_pod(os, b.rawx);
        for (const auto& c : world.crates) { write_pod(os, c.b5); write_pod(os, c.b7); }
        for (const auto& pj : world.projectiles) write_pod(os, pj.ev_tag);
        for (const auto& ex : world.explosions) write_pod(os, ex.ev_tag);
        write_pod(os, world.type_stats);
    }
    // v8 tail, part 14 (roadmap 9c): elimination ranks DAT_00797b70[8] and the counter DAT_00797e38 (0x44c4f0).
    write_pod(os, uint32_t{0x43394c45u});   // "EL9C"
    write_pod(os, world.elim_rank);
    write_pod(os, world.elim_counter);
    write_pod(os, uint32_t{0x31565845u});   // "EXV1": explosion velocity +0x30 / +0x34 (0x456df0, 0x49dd80)
    for (const auto& ex : world.explosions) { write_pod(os, ex.vx_fp); write_pod(os, ex.vy_fp); }
    write_pod(os, uint32_t{0x31524853u});   // "SHR1": the 0x44cff0 counter DAT_0054804c
    write_pod(os, world.shroud_counter);
    write_pod(os, uint32_t{0x314f5453u});   // "STO1": +0x24258 storage cap per side (0x44abe0)
    for (const auto& ec : world.economy) write_pod(os, ec.storage);
    write_pod(os, uint32_t{0x31503253u});   // "S2P1": CSide +0x24250 side present
    write_pod(os, world.side_present);
    // optional tail: Modern Skirmish AI state ("MBAI"), omitted for campaign / Classic saves.
    if (world.builtin_ai && world.builtin_ai->any_active()) {
        write_pod(os, uint32_t{0x4941424du});   // "MBAI"
        write_pod(os, uint8_t{1u});             // version 1
        for (uint8_t s = 0; s < 8; ++s) {
            const auto& seat = world.builtin_ai->seat(s);
            const uint8_t active = (seat.active && seat.bot) ? 1u : 0u;
            write_pod(os, active);
            if (active) {
                write_pod(os, seat.bot_id);
                write_pod(os, seat.difficulty);
                const uint32_t hn = static_cast<uint32_t>(std::min<size_t>(seat.act_hist.size(), 64u));
                write_pod(os, hn);
                for (uint32_t i = 0; i < hn; ++i) {
                    write_pod(os, seat.act_hist[i]);
                }
            }
        }
    }
    // optional tail: the saved options (0x441550.c:27-31). Not simulation state.
    if (options) {
        write_pod(os, uint32_t{0x5354504fu});   // "OPTS"
        write_pod(os, static_cast<int32_t>(options->game_speed));
        write_pod(os, static_cast<int32_t>(options->scroll_rate));
        write_pod(os, static_cast<int32_t>(options->sfx_volume));
        write_pod(os, static_cast<int32_t>(options->music_volume));
    }

    return static_cast<bool>(os);
}

namespace {

// What save_game writes always passes; a damaged or hand-edited file that does not is refused, because these
// values index fixed tables later (route_x[12], carryall_queue[32], the icon lists, the template tables).
bool loaded_world_is_consistent(const GameWorld& w, const GameData& gd) {
    const int mw = w.mission.width;
    const int mh = w.mission.height;
    int max_id = 0;
    for (const auto& u : w.mission.units) {
        if (u.type >= gd.units.size() || u.path_len74 > sizeof(u.route_x)) return false;
        max_id = std::max(max_id, u.id);
    }
    for (const auto& b : w.mission.buildings) {
        if (b.type >= gd.buildings.size()) return false;
        if (b.tile_x < 0 || b.tile_y < 0 || b.tile_x >= mw || b.tile_y >= mh) return false;
        max_id = std::max(max_id, b.id);
    }
    if (w.mission.next_entity_id <= max_id) return false;
    for (const auto& ec : w.economy) {
        if (ec.carryall_slots > ec.carryall_queue.size() || ec.carryall_live > ec.carryall_queue.size()) return false;
        if (ec.bldg_list_n < 0 || ec.bldg_list_n > static_cast<int32_t>(ec.bldg_list.size())) return false;
        if (ec.unit_list_n < 0 || ec.unit_list_n > static_cast<int32_t>(ec.unit_list.size())) return false;
        for (const int16_t t : ec.bldg_list) {
            if (t < -1 || t >= static_cast<int>(gd.buildings.size())) return false;
        }
        for (const int16_t t : ec.unit_list) {
            if (t < -1 || t >= static_cast<int>(gd.units.size())) return false;
        }
    }
    return true;
}

bool load_game_into(const std::string& path, const std::string& data_dir,
                    const GameData& gd, GameWorld& world, AudioEngine* audio, SaveOptions* options_out);

}  // namespace

// Loads into `world` only when the whole file reads back and passes the checks; otherwise `world` is left
// as it was (the live game goes on) and false is returned. GameWorld holds the loaded tileset and cannot be
// copied, so the file is first read into a scratch world; the same file is then read into the live one.
bool load_game(const std::string& path, const std::string& data_dir,
               const GameData& gd, GameWorld& world, AudioEngine* audio, SaveOptions* options_out) {
    if (options_out) *options_out = SaveOptions{};
    try {
        GameWorld trial;
        if (!load_game_into(path, data_dir, gd, trial, nullptr, nullptr)) return false;
    } catch (const std::exception&) {
        return false;
    }
    return load_game_into(path, data_dir, gd, world, audio, options_out);
}

namespace {

bool load_game_into(const std::string& path, const std::string& data_dir,
                    const GameData& gd, GameWorld& world, AudioEngine* audio, SaveOptions* options_out) {
    if (options_out) *options_out = SaveOptions{};
    std::ifstream is(path, std::ios::binary);
    if (!is) return false;

    uint32_t magic = 0, ver = 0;
    std::string mid, custom_name;
    bool sk = false;
    uint32_t saved_tick = 0;
    int32_t dummy_cash = 0;
    if (!read_pod(is, magic) || magic != kSaveMagic || !read_pod(is, ver) || !is_supported_save_version(ver)) {
        return false;
    }
    if (!read_str(is, mid) || !read_pod(is, sk) || !read_pod(is, saved_tick) || !read_pod(is, dummy_cash)) {
        return false;
    }
    if (ver >= 3 && !read_str(is, custom_name)) return false;

    // Reload base tileset & map terrain first
    if (!world.load_mission(data_dir, mid, gd, nullptr)) return false;
    world.is_skirmish = sk;
    if (sk) {
        world.mission.load_practice_ai(data_dir);
        world.mission.events.clear();
        world.mission.conditions.clear();
        world.mission.mission_timer = -1;
        for (auto& v : world.mission.ai_init_bldgs) v.clear();
    }
    world.tick = saved_tick;

    if (!read_pod(is, world.mission.player_side)) return false;
    if (ver >= 3 && !read_pod(is, world.mission.mission_timer)) return false;
    if (!read_pod(is, world.spice_goal) ||
        !read_pod(is, world.outcome) ||
        !read_pod(is, world.outcome_ticks) ||
        !read_pod(is, world.superweapon_charge) ||
        !read_pod(is, world.airstrike_charge) ||
        !read_pod(is, world.crates_enabled) ||
        !read_pod(is, world.crate_spawn_timer) ||
        !read_pod(is, world.difficulty) ||
        !read_pod(is, world.worms_level) ||
        !read_pod(is, world.shroud_enabled)) {
        return false;
    }
    if (ver >= 3 && !read_pod(is, world.upgrade_paused)) return false;
    if (!read_pod(is, world.last_event_x) ||
        !read_pod(is, world.last_event_y) ||
        !read_pod(is, world.mission.side_house) ||
        !read_pod(is, world.mission.side_tech) ||
        !read_pod(is, world.mission.diplomacy) ||
        !read_pod(is, world.mission.next_entity_id)) {
        return false;
    }
    for (int s = 0; s < 8; ++s) {
        world.mission.side_color[s] = world.mission.side_house[s] & 7u;
    }

    if (ver == 2) {
        std::array<LegacyV2SideEconomy, 8> leg_eco{};
        if (!read_pod(is, leg_eco)) return false;
        for (int s = 0; s < 8; ++s) {
            auto& ec = world.economy[s];
            const auto& le = leg_eco[s];
            ec.cash = le.cash;
            ec.cash_drip = le.cash_drip;
            ec.total_harvested = le.total_harvested;
            ec.power_generated = le.power_generated;
            ec.power_consumed = le.power_consumed;
            ec.bldg_queue = ProductionQueue{};
            ec.bldg_queue.building_type = le.bldg_queue.building_type;
            ec.bldg_queue.progress = le.bldg_queue.progress;
            ec.bldg_queue.cost_paid = le.bldg_queue.cost_paid;
            ec.bldg_queue.paused = le.bldg_queue.paused;
            for (int q = 0; q < 4; ++q) {
                ec.unit_queues[q] = ProductionQueue{};
                ec.unit_queues[q].building_type = le.unit_queues[q].building_type;
                ec.unit_queues[q].progress = le.unit_queues[q].progress;
                ec.unit_queues[q].cost_paid = le.unit_queues[q].cost_paid;
                ec.unit_queues[q].paused = le.unit_queues[q].paused;
            }
            ec.upgrade_bldg_id = le.upgrade_bldg_id;
            ec.upgrade_progress = le.upgrade_progress;
            ec.upgrade_cost_paid = le.upgrade_cost_paid;
            ec.ai_attack_timer = le.ai_attack_timer;
            ec.ai_build_timer = le.ai_build_timer;
            ec.ai_build_rate = le.ai_build_rate;
            ec.berserk = le.berserk;
        }
    } else {
        for (int s = 0; s < 8; ++s) {
            auto& ec = world.economy[s];
            if (!read_pod(is, ec.cash) || !read_pod(is, ec.cash_drip) ||
                !read_pod(is, ec.spice) || !read_pod(is, ec.spice_drip) ||
                !read_pod(is, ec.total_harvested) || !read_pod(is, ec.power_generated) ||
                !read_pod(is, ec.power_consumed) || !read_queue(is, ec.bldg_queue)) {
                return false;
            }
            for (int q = 0; q < 4; ++q) {
                if (!read_queue(is, ec.unit_queues[q])) return false;
            }
            if (!read_pod(is, ec.group_upgrade_level) ||
                !read_pod(is, ec.starport_basket_cost) ||
                !read_pod(is, ec.upgrade_bldg_id) || !read_pod(is, ec.upgrade_progress) ||
                !read_pod(is, ec.upgrade_cost_paid) || !read_pod(is, ec.ai_attack_timer) ||
                !read_pod(is, ec.ai_build_timer) || !read_pod(is, ec.ai_build_rate) ||
                !read_pod(is, ec.berserk) ||
                !read_pod(is, ec.bldg_list) || !read_pod(is, ec.bldg_list_n) ||
                !read_pod(is, ec.unit_list) || !read_pod(is, ec.unit_list_n) ||
                !read_pod(is, ec.base_rect_262e8)) {
                return false;
            }
        }
    }

    if (!read_pod(is, world.side_casualties) ||
        !read_pod(is, world.side_buildings_lost) ||
        !read_pod(is, world.side_units_built)) {
        return false;
    }
    if (ver >= 3) {
        if (!read_pod(is, world.side_units_total)) return false;
    }
    std::array<int, 30> leg_sp_prices{};
    std::array<uint8_t, 30> leg_sp_basket{};
    std::array<uint8_t, 30> leg_sp_stock{};
    int leg_sp_pt = 0, leg_sp_st = 0;
    if (!read_pod(is, world.side_enemy_units_killed) ||
        !read_pod(is, world.side_enemy_bldgs_killed) ||
        !read_pod(is, leg_sp_prices)) {
        return false;
    }
    if (ver >= 3) {
        if (!read_pod(is, leg_sp_basket) || !read_pod(is, leg_sp_stock) ||
            !read_pod(is, leg_sp_pt) || !read_pod(is, leg_sp_st)) {
            return false;
        }
        LegacyV2SandwormState lw{};  // dropped (worms are units since roadmap 6c)
        if (!read_pod(is, lw.active) || !read_pod(is, lw.x_fp) || !read_pod(is, lw.y_fp) || !read_pod(is, lw.facing) ||
            !read_pod(is, lw.surface_ticks) || !read_pod(is, lw.cooldown_ticks) || !read_pod(is, lw.target_unit_id)) {
            return false;
        }
    } else {
        LegacyV2SandwormState lw{};
        if (!read_pod(is, lw)) return false;
    }
    {
        auto& pec = world.economy[world.player_side()];
        for (int i = 0; i < 30; ++i) {
            pec.starport_prices[i] = leg_sp_prices[i];
            if (ver >= 3) {
                pec.starport_basket[i] = leg_sp_basket[i];
                pec.starport_stock[i]  = leg_sp_stock[i];
            }
        }
        if (ver >= 3) {
            pec.starport_price_timer = leg_sp_pt;
            pec.starport_stock_timer = leg_sp_st;
        }
        pec.upgrade_paused = world.upgrade_paused;
    }

    uint32_t ntiles = 0;
    if (!read_pod(is, ntiles) || ntiles != world.mission.tiles.size()) return false;
    static constexpr uint16_t kConcreteTiles[3] = {0x28Bu, 0x29Fu, 0x2B3u};
    for (uint32_t i = 0; i < ntiles; ++i) {
        auto& t = world.mission.tiles[i];
        uint8_t conc_owner = 0;
        if (!read_pod(is, t.spice_level) || !read_pod(is, t.shroud) ||
            !read_pod(is, t.crater_idx)) {
            return false;
        }
        if (t.shroud == 0) {
            t.explored_mask |= static_cast<uint8_t>(1u << world.player_side());
        } else {
            t.explored_mask &= static_cast<uint8_t>(~(1u << world.player_side()));
        }
        if (ver >= 3) {
            if (!read_pod(is, t.tile_damage)) return false;
        } else {
            t.tile_damage = 0;
        }
        if (!read_pod(is, t.has_concrete) || !read_pod(is, conc_owner)) {
            return false;
        }
        if (t.has_concrete) {
            const int tx = static_cast<int>(i % world.mission.width);
            const int ty = static_cast<int>(i / world.mission.width);
            const uint16_t ctile = kConcreteTiles[(tx + ty) % 3];
            t.flags = (t.flags & ~(7u << 17)) | (static_cast<uint32_t>(conc_owner & 7u) << 17) | 0x800u;
            t.tile_index = ctile;
        } else {
            t.flags &= ~0x800u;
            t.tile_index = t.orig_tile_index;
        }
    }

    uint32_t nunits = 0;
    if (!read_pod(is, nunits) || nunits > kMaxSavedObjects) return false;
    world.mission.units.assign(nunits, UnitEntity{});
    for (uint32_t i = 0; i < nunits; ++i) {
        auto& u = world.mission.units[i];
        uint32_t plen = 0;
        if (!read_pod(is, u.id) || !read_pod(is, u.side) || !read_pod(is, u.type) ||
            !read_pod(is, u.x_fp) || !read_pod(is, u.y_fp) || !read_pod(is, u.sub_slot) ||
            !read_pod(is, u.facing) || !read_pod(is, u.turret_facing)) {
            return false;
        }
        if (ver >= 3) {
            if (!read_pod(is, u.move_turn_cd) || !read_pod(is, u.turret_turn_cd)) return false;
        }
        if (!read_pod(is, u.hp) || !read_pod(is, u.max_hp) || !read_pod(is, u.control_group) ||
            !read_pod(is, u.alive) || !read_pod(is, u.order) ||
            !read_pod(is, u.target_entity_id)) {
            return false;
        }
        if (ver >= 3) {
            if (!read_pod(is, u.target_is_air)) return false;
        }
        if (!read_pod(is, u.target_ground_x_fp) || !read_pod(is, u.target_ground_y_fp) ||
            !read_pod(is, u.fire_cooldown) || !read_pod(is, u.retarget_timer) ||
            !read_pod(is, u.spice_carried) || !read_pod(is, u.harvest_timer) ||
            !read_pod(is, u.home_refinery_id) || !read_pod(is, u.last_spice_x) || !read_pod(is, u.last_spice_y) ||
            !read_pod(is, u.original_side) || !read_pod(is, u.deviate_timer) ||
            !read_pod(is, u.stealth_reveal_ticks)) {
            return false;
        }
        if (ver >= 3) {
            uint8_t legacy_worm_eaten = 0;
            int32_t legacy_worm_sleep = 0;
            if (!read_pod(is, u.saboteur_cloaked) || !read_pod(is, u.cloak_energy) ||
                !read_pod(is, u.explode_countdown) || !read_pod(is, u.thumping) ||
                !read_pod(is, u.thump_ticks) || !read_pod(is, legacy_worm_eaten) ||
                !read_pod(is, legacy_worm_sleep)) {
                return false;
            }
        }
        if (!read_pod(is, u.airlifted) ||
            !read_pod(is, u.manual_hold) || !read_pod(is, u.guard_x_fp) || !read_pod(is, u.guard_y_fp) ||
            !read_pod(is, plen) || plen > 2048 || !read_pod(is, u.path_index)) {
            return false;
        }
        u.path.resize(plen);
        for (uint32_t k = 0; k < plen; ++k) {
            if (!read_pod(is, u.path[k])) return false;
        }
        u.selected = false;
    }

    if (ver == 2) {
        world.side_units_total = world.side_units_built;
        for (const auto& u : world.mission.units) {
            if (u.alive) ++world.side_units_total[u.side & 7];
        }
    }

    uint32_t nbldgs = 0;
    if (!read_pod(is, nbldgs) || nbldgs > kMaxSavedObjects) return false;
    world.mission.buildings.assign(nbldgs, BuildingEntity{});
    for (uint32_t i = 0; i < nbldgs; ++i) {
        auto& b = world.mission.buildings[i];
        if (ver == 2) {
            LegacyV2BuildingEntity lb{};
            if (!read_pod(is, lb)) return false;
            b.id = lb.id; b.side = lb.side; b.type = lb.type;
            b.tile_x = lb.tile_x; b.tile_y = lb.tile_y;
            b.x_fp = lb.x_fp; b.y_fp = lb.y_fp;
            b.turret_facing = lb.turret_facing;
            b.hp = lb.hp; b.max_hp = lb.max_hp;
            b.alive = lb.alive; b.repairing = lb.repairing;
            b.is_primary = lb.is_primary; b.upgrade_level = lb.upgrade_level;
            b.fire_cooldown = lb.fire_cooldown; b.anim_tick = lb.anim_tick;
            b.build_anim_frame = lb.build_anim_frame; b.build_anim_delay = lb.build_anim_delay;
        } else {
            if (!read_pod(is, b.id) || !read_pod(is, b.side) || !read_pod(is, b.type) ||
                !read_pod(is, b.tile_x) || !read_pod(is, b.tile_y) ||
                !read_pod(is, b.x_fp) || !read_pod(is, b.y_fp) ||
                !read_pod(is, b.turret_facing) || !read_pod(is, b.hp) || !read_pod(is, b.max_hp) ||
                !read_pod(is, b.alive) || !read_pod(is, b.repairing) ||
                !read_pod(is, b.is_primary) || !read_pod(is, b.degrades_no_concrete) ||
                !read_pod(is, b.upgrade_level) ||
                !read_pod(is, b.fire_cooldown) || !read_pod(is, b.anim_tick) ||
                !read_pod(is, b.build_anim_frame) || !read_pod(is, b.build_anim_delay)) {
                return false;
            }
        }
        b.selected = false;
    }

    uint32_t nair = 0;
    if (!read_pod(is, nair) || nair > 256) return false;
    std::vector<LegacyAirUnit> legacy_air(nair);  // v2..v7 aircraft: read and dropped (roadmap 6c)
    for (uint32_t i = 0; i < nair; ++i) {
        auto& a = legacy_air[i];
        uint32_t npay = 0;
        if (ver >= 3) {
            if (!read_pod(is, a.id)) return false;
        }
        if (!read_pod(is, a.role) || !read_pod(is, a.side) || !read_pod(is, a.unit_type) ||
            !read_pod(is, a.x_fp) || !read_pod(is, a.y_fp) ||
            !read_pod(is, a.target_x_fp) || !read_pod(is, a.target_y_fp) ||
            !read_pod(is, a.exit_x_fp) || !read_pod(is, a.exit_y_fp) ||
            !read_pod(is, a.facing) || !read_pod(is, a.phase) ||
            !read_pod(is, a.carried_harv_id) || !read_pod(is, a.drop_tx) || !read_pod(is, a.drop_ty)) {
            return false;
        }
        if (ver >= 3) {
            if (!read_pod(is, a.wait_ticks) || !read_pod(is, a.altitude) ||
                !read_pod(is, a.hp) || !read_pod(is, a.max_hp) || !read_pod(is, a.bombs_left) ||
                !read_pod(is, a.to_spice) || !read_pod(is, a.to_repair_pad) ||
                !read_pod(is, a.one_shot_exit) || !read_pod(is, a.starport_order) ||
                !read_pod(is, a.deploy_action)) {
                return false;
            }
        } else {
            if (!read_pod(is, a.to_spice)) return false;
        }
        if (!read_pod(is, a.alive) || !read_pod(is, npay) || npay > 32) {
            return false;
        }
        for (uint32_t k = 0; k < npay; ++k) {
            uint8_t ut = 0;
            if (!read_pod(is, ut)) return false;
        }
    }

    world.corpses.clear();
    if (ver >= 3) {
        uint32_t nproj = 0;
        if (!read_pod(is, nproj) || nproj > kMaxSavedEffects) return false;
        world.projectiles.assign(nproj, Projectile{});
        for (uint32_t i = 0; i < nproj; ++i) {
            auto& p = world.projectiles[i];
            uint32_t nhit = 0;
            if (!read_pod(is, p.id) || !read_pod(is, p.side) || !read_pod(is, p.weapon_id) ||
                !read_pod(is, p.x_fp) || !read_pod(is, p.y_fp) ||
                !read_pod(is, p.target_x_fp) || !read_pod(is, p.target_y_fp) ||
                !read_pod(is, p.vx_fp) || !read_pod(is, p.vy_fp) ||
                !read_pod(is, p.target_entity_id) || !read_pod(is, p.target_is_building) ||
                !read_pod(is, p.target_is_air) || !read_pod(is, p.sonic_wave) ||
                !read_pod(is, p.dir) || !read_pod(is, p.ticks_left) || !read_pod(is, p.alive) ||
                !read_pod(is, nhit) || nhit > 512) {
                return false;
            }
            p.hit_ids.resize(nhit);
            for (uint32_t k = 0; k < nhit; ++k) {
                if (!read_pod(is, p.hit_ids[k])) return false;
            }
        }
        uint32_t ncorpses = 0;
        if (!read_pod(is, ncorpses) || ncorpses > kMaxSavedEffects) return false;
        world.corpses.assign(ncorpses, InfantryCorpse{});
        for (uint32_t i = 0; i < ncorpses; ++i) {
            auto& c = world.corpses[i];
            if (!read_pod(is, c.type) || !read_pod(is, c.side) || !read_pod(is, c.death_anim) ||
                !read_pod(is, c.x_fp) || !read_pod(is, c.y_fp) || !read_pod(is, c.ticks_left) ||
                !read_pod(is, c.grenadier_blast) || !read_pod(is, c.alive)) {
                return false;
            }
        }
        uint32_t nexp = 0;
        if (!read_pod(is, nexp) || nexp > kMaxSavedEffects) return false;
        world.explosions.assign(nexp, Explosion{});
        for (uint32_t i = 0; i < nexp; ++i) {
            auto& e = world.explosions[i];
            if (!read_pod(is, e.type) || !read_pod(is, e.side) ||
                !read_pod(is, e.x_fp) || !read_pod(is, e.y_fp) ||
                !read_pod(is, e.frame) || !read_pod(is, e.frame_delay) ||
                !read_pod(is, e.max_frames) || !read_pod(is, e.alive)) {
                return false;
            }
        }
    }

    uint32_t ncrates = 0;
    if (!read_pod(is, ncrates) || ncrates > 256) return false;
    world.crates.assign(ncrates, CrateItem{});
    for (uint32_t i = 0; i < ncrates; ++i) {
        auto& cr = world.crates[i];
        if (ver == 2) {
            LegacyV2CrateItem lc{};
            if (!read_pod(is, lc)) return false;
            cr.tile_x = lc.tile_x; cr.tile_y = lc.tile_y; cr.kind = lc.kind; cr.hp = 50; cr.alive = lc.alive;
        } else {
            if (!read_pod(is, cr.tile_x) || !read_pod(is, cr.tile_y) ||
                !read_pod(is, cr.kind) || !read_pod(is, cr.hp) || !read_pod(is, cr.alive)) {
                return false;
            }
        }
    }

    uint32_t nblooms = 0;
    if (!read_pod(is, nblooms) || nblooms > 256) return false;
    world.spice_blooms.assign(nblooms, SpiceBloom{});
    for (uint32_t i = 0; i < nblooms; ++i) {
        auto& sb = world.spice_blooms[i];
        if (ver == 2) {
            LegacyV2SpiceBloom lb{};
            if (!read_pod(is, lb)) return false;
            sb.tile_x = lb.tile_x; sb.tile_y = lb.tile_y; sb.timer = lb.timer;
            sb.respawns = 255; sb.matured = false; sb.alive = true;
        } else {
            uint8_t enc_stage = 0;
            if (!read_pod(is, sb.tile_x) || !read_pod(is, sb.tile_y) ||
                !read_pod(is, sb.timer) || !read_pod(is, sb.respawns) ||
                !read_pod(is, enc_stage) || !read_pod(is, sb.alive)) {
                return false;
            }
            if (enc_stage == 0u) {
                sb.stage = 7u;
                sb.matured = false;
            } else if (enc_stage == 1u) {
                sb.stage = 10u;
                sb.matured = true;
            } else {
                sb.stage = std::clamp<uint8_t>(enc_stage, 7u, 10u);
                sb.matured = (sb.stage >= 8u);
            }
        }
    }

    uint32_t ncond = 0;
    if (read_pod(is, ncond)) {
        if (ncond > 4096) return false;
        for (uint32_t i = 0; i < ncond; ++i) {
            uint32_t a2 = 0, bt = 0, rc = 0;
            bool fv = false;
            if (ver >= 3) {
                read_pod(is, a2);
                read_pod(is, bt);
            }
            read_pod(is, fv);
            read_pod(is, rc);
            if (!sk && i < world.mission.conditions.size()) {
                auto& mc = world.mission.conditions[i];
                if (ver >= 3) {
                    mc.arg2 = a2;
                    mc.base_tick = bt;
                }
                mc.flag_value = fv;
                mc.run_count = rc;
            }
        }
    }
    uint32_t nev = 0;
    if (read_pod(is, nev)) {
        if (nev > 4096) return false;
        for (uint32_t i = 0; i < nev; ++i) {
            uint8_t ef = 0;
            bool fr = false;
            if (ver >= 3) read_pod(is, ef);
            read_pod(is, fr);
            if (!sk && i < world.mission.events.size()) {
                auto& me = world.mission.events[i];
                if (ver >= 3) {
                    me.event_flags = ef;
                    me.fired = fr;
                } else {
                    me.fired = fr;
                    if (fr) me.event_flags |= 0x02u;
                }
            }
        }
    }

    if (ver >= 4) {
        if (!read_pod(is, world.sim_seed)) return false;
        for (auto& u : world.mission.units) {
            if (!read_pod(is, u.crate_stealthed) ||
                !read_pod(is, u.turning_in_place) ||
                !read_pod(is, u.move_speed_fp) ||
                !read_pod(is, u.move_steps) ||
                !read_pod(is, u.move_half_steps) ||
                !read_pod(is, u.route_mode) ||
                !read_pod(is, u.saved_order) ||
                !read_pod(is, u.saved_goal_tx) ||
                !read_pod(is, u.saved_goal_ty) ||
                !read_pod(is, u.suppression_ticks) ||
                !read_pod(is, u.prone) ||
                !read_pod(is, u.stealth_fade_step) ||
                !read_pod(is, u.deploy_pending) ||
                !read_pod(is, u.move_from_tx) ||
                !read_pod(is, u.move_from_ty) ||
                !read_pod(is, u.move_to_tx) ||
                !read_pod(is, u.move_to_ty) ||
                !read_pod(is, u.move_to_slot) ||
                !read_pod(is, u.move_from_released)) {
                return false;
            }
        }
        for (auto& b : world.mission.buildings) {
            if (!read_pod(is, b.turret_turn_cd) || !read_pod(is, b.anim2_ticks)) {
                return false;
            }
        }
        for (auto& p : world.projectiles) {
            if (!read_pod(is, p.z_fp) || !read_pod(is, p.vz_fp) ||
                !read_pod(is, p.flags) || !read_pod(is, p.delay_ticks) ||
                !read_pod(is, p.total_steps) || !read_pod(is, p.frame)) {
                return false;
            }
        }
        for (auto& e : world.explosions) {
            if (!read_pod(is, e.z_px) || !read_pod(is, e.age_ticks) || !read_pod(is, e.flags)) {
                return false;
            }
        }
        for (auto& cr : world.crates) {
            if (!read_pod(is, cr.timer) || !read_pod(is, cr.ext_data) || !read_pod(is, cr.image)) {
                return false;
            }
        }
        for (auto& sb : world.spice_blooms) {
            if (!read_pod(is, sb.ext_data)) {
                return false;
            }
        }
        if (is.peek() != std::char_traits<char>::eof()) {
            for (int s = 0; s < 8; ++s) {
                auto& ec = world.economy[s];
                for (int q = 0; q < 10; ++q) {
                    if (q >= 4 && !read_queue(is, ec.unit_queues[q])) return false;
                    if (!read_pod(is, ec.unit_queues[q].ai_dispatched)) return false;
                }
                if (!read_pod(is, ec.unlocked_buildings) ||
                    !read_pod(is, ec.upgrading_group) ||
                    !read_pod(is, ec.starport_icons) ||
                    !read_pod(is, ec.starport_prices) ||
                    !read_pod(is, ec.starport_stock) ||
                    !read_pod(is, ec.starport_basket) ||
                    !read_pod(is, ec.starport_price_timer) ||
                    !read_pod(is, ec.starport_stock_timer) ||
                    !read_pod(is, ec.ai_starport_buy_pct) ||
                    !read_pod(is, ec.ai_target_side) ||
                    !read_pod(is, ec.ai_recalc_side_cd) ||
                    !read_pod(is, ec.ai_groups)) {
                    return false;
                }
                uint32_t nib = 0;
                if (!read_pod(is, nib) || nib > 512) return false;
                for (uint32_t k = 0; k < nib; ++k) {
                    uint8_t rc = 1;
                    int32_t rt = 0;
                    bool wa = true;
                    if (!read_pod(is, rc) || !read_pod(is, rt) || !read_pod(is, wa)) return false;
                    if (k < world.mission.ai_init_bldgs[s].size()) {
                        world.mission.ai_init_bldgs[s][k].rebuild_count = rc;
                        world.mission.ai_init_bldgs[s][k].rebuild_timer = rt;
                        world.mission.ai_init_bldgs[s][k].was_alive = wa;
                    }
                }
            }
        }
        if (ver >= 5 && is.peek() != std::char_traits<char>::eof()) {
            for (auto& u : world.mission.units) {
                if (!read_pod(is, u.move_goal_tx) ||
                    !read_pod(is, u.move_goal_ty) ||
                    !read_pod(is, u.repath_wait_ticks) ||
                    !read_pod(is, u.group28) ||
                    !read_pod(is, u.last_attacker_id) ||
                    !read_pod(is, u.last_attacker_side) ||
                    !read_pod(is, u.ticks_since_attacked) ||
                    !read_pod(is, u.stationary_ticks) ||
                    !read_pod(is, u.ai_engaged) ||
                    !read_pod(is, u.ai_protection_active)) {
                    return false;
                }
            }
            for (auto& p : world.projectiles) {
                if (!read_pod(is, p.shooter_entity_id)) return false;
            }
            for (int s = 0; s < 8; ++s) {
                auto& ec = world.economy[s];
                if (!read_pod(is, ec.ai_ready_blocked_checks) ||
                    !read_pod(is, ec.ai_target_bldg_x) ||
                    !read_pod(is, ec.ai_target_bldg_y) ||
                    !read_pod(is, ec.ai_pending_bldg_type) ||
                    !read_pod(is, ec.ai_concrete_mask)) {
                    return false;
                }
            }
            if (!read_pod(is, world.side_defeated) || !read_pod(is, world.next_elimination_rank)) {
                return false;
            }
            for (auto& t : world.mission.tiles) {
                if (!read_pod(is, t.explored_mask)) return false;
            }
        }
        if (ver >= 6 && is.peek() != std::char_traits<char>::eof()) {
            if (!read_pod(is, world.prev_viewer_power_pct) ||
                !read_pod(is, world.viewer_radar_latched) ||
                !read_pod(is, world.side_buildings_built) ||
                !read_pod(is, world.side_active) ||
                !read_pod(is, world.side_is_human) ||
                !read_pod(is, world.side_finish_rank) ||
                !read_pod(is, world.mission.side_color) ||
                !read_pod(is, world.mission.mission_vars)) {
                return false;
            }
            for (auto& t : world.mission.tiles) {
                if (!read_pod(is, t.tile_index)) return false;
            }
            for (auto& u : world.mission.units) {
                if (!read_pod(is, u.idle_turret_goal) ||
                    !read_pod(is, u.anim_frame) ||
                    !read_pod(is, u.fire_anim_ticks) ||
                    !read_pod(is, u.smoke_timer) ||
                    !read_pod(is, u.attacked_in_window) ||
                    !read_pod(is, u.inf_anim_sub_timer) ||
                    !read_pod(is, u.tag) ||
                    !read_pod(is, u.ai_in_guard_group)) {
                    return false;
                }
            }
            for (auto& b : world.mission.buildings) {
                if (!read_pod(is, b.burn_timer) ||
                    !read_pod(is, b.emitter_mask) ||
                    !read_pod(is, b.prev_hp_seen) ||
                    !read_pod(is, b.tag) ||
                    !read_pod(is, b.manual_target_id) ||
                    !read_pod(is, b.manual_target_is_bldg) ||
                    !read_pod(is, b.was_captured)) {
                    return false;
                }
            }
            for (auto& a : legacy_air) {
                if (!read_pod(is, a.target_pad_id) ||
                    !read_pod(is, a.vstate) ||
                    !read_pod(is, a.turn_cd) ||
                    !read_pod(is, a.cur_speed_fp) ||
                    !read_pod(is, a.unload_timer) ||
                    !read_pod(is, a.unload_blocked_checks) ||
                    !read_pod(is, a.unit_tag) ||
                    !read_pod(is, a.announce_reinf)) {
                    return false;
                }
            }
            for (int s = 0; s < 8; ++s) {
                auto& ec = world.economy[s];
                std::array<LegacyCarryallQueueEntry, 32> legacy_q{};
                if (!read_pod(is, ec.upgrade_paused) ||
                    !read_pod(is, ec.ai_superweapon_charge) ||
                    !read_pod(is, ec.ai_airstrike_charge) ||
                    !read_pod(is, ec.low_money_latched) ||
                    !read_pod(is, legacy_q)) {
                    return false;
                }
                uint32_t npd = 0;
                if (!read_pod(is, npd) || npd > 256) return false;
                for (uint32_t k = 0; k < npd; ++k) {
                    uint8_t dep = 0;
                    int wt = 0;
                    uint16_t tag = 0;
                    uint32_t npu = 0;
                    if (!read_pod(is, dep) || !read_pod(is, wt) || !read_pod(is, tag) || !read_pod(is, npu) || npu > 64) {
                        return false;
                    }
                    for (uint32_t j = 0; j < npu; ++j) {
                        uint8_t pu = 0;
                        if (!read_pod(is, pu)) return false;
                    }
                }
            }
            uint32_t nsv = 0;
            if (!read_pod(is, nsv) || nsv > 512) return false;
            world.selling_visuals.resize(nsv);
            for (uint32_t i = 0; i < nsv; ++i) {
                if (!read_pod(is, world.selling_visuals[i])) return false;
            }
            uint32_t ndv = 0;
            if (!read_pod(is, ndv) || ndv > 512) return false;
            world.dying_vehicles.resize(ndv);
            for (uint32_t i = 0; i < ndv; ++i) {
                if (!read_pod(is, world.dying_vehicles[i])) return false;
            }
        }
    }
    if (ver >= 7 && is.peek() != std::char_traits<char>::eof()) {
        if (!read_pod(is, world.screen_shake_ticks) || !read_pod(is, world.screen_shake_y)) return false;
        for (auto& u : world.mission.units) {
            if (!read_pod(is, u.st) || !read_pod(is, u.prev_st) || !read_pod(is, u.f19) || !read_pod(is, u.f1e) ||
                !read_pod(is, u.path_len74) || !read_pod(is, u.path_val76) || !read_pod(is, u.wait78) ||
                !read_pod(is, u.flag7a) || !read_pod(is, u.uflags)) {
                return false;
            }
        }
    }
    bool have_oflags = false;
    if (ver >= 7 && is.peek() != std::char_traits<char>::eof()) {
        uint32_t marker = 0, nt = 0, nr = 0, nb = 0;
        if (!read_pod(is, marker) || marker != 0x474c464fu || !read_pod(is, nt) ||
            nt != world.mission.tiles.size()) {
            return false;
        }
        for (auto& t : world.mission.tiles) {
            if (!read_pod(is, t.oflags)) return false;
        }
        if (!read_pod(is, nr) || nr > 65536) return false;
        world.orig_unit_regs.assign(nr, OrigUnitTileReg{});
        for (auto& r : world.orig_unit_regs) {
            if (!read_pod(is, r.id) || !read_pod(is, r.mode) || !read_pod(is, r.side) || !read_pod(is, r.fx) ||
                !read_pod(is, r.fy) || !read_pod(is, r.fslot) || !read_pod(is, r.tx) || !read_pod(is, r.ty) ||
                !read_pod(is, r.tslot)) {
                return false;
            }
        }
        if (!read_pod(is, nb) || nb > 65536) return false;
        world.orig_bldg_regs.assign(nb, OrigBldgTileReg{});
        for (auto& r : world.orig_bldg_regs) {
            if (!read_pod(is, r.id) || !read_pod(is, r.type) || !read_pod(is, r.side) || !read_pod(is, r.x) ||
                !read_pod(is, r.y)) {
                return false;
            }
        }
        have_oflags = true;
    }
    if (ver >= 7 && is.peek() != std::char_traits<char>::eof()) {
        uint32_t marker = 0;
        if (!read_pod(is, marker) || marker != 0x35564f4du) return false;
        for (auto& u : world.mission.units) {
            if (!read_pod(is, u.dest_x) || !read_pod(is, u.dest_y) || !read_pod(is, u.bf_x) || !read_pod(is, u.bf_y) ||
                !read_pod(is, u.bt_x) || !read_pod(is, u.bt_y) || !read_pod(is, u.dpx_fp) || !read_pod(is, u.dpy_fp)) {
                return false;
            }
            for (auto& v : u.route_x) if (!read_pod(is, v)) return false;
            for (auto& v : u.route_y) if (!read_pod(is, v)) return false;
            if (!read_pod(is, u.repair_pad5a) || !read_pod(is, u.obj_index) || !read_pod(is, u.obj_pool_side) ||
                !read_pod(is, u.bridge_order) ||
                !read_pod(is, u.bridge_goal_x) || !read_pod(is, u.bridge_goal_y)) {
                return false;
            }
        }
        for (int s = 0; s < 8; ++s) {
            uint32_t nf = 0;
            if (!read_pod(is, world.obj_fresh_top[s]) || !read_pod(is, nf) || nf > 1000) return false;
            world.obj_freed[s].assign(nf, 0);
            for (auto& v : world.obj_freed[s]) if (!read_pod(is, v)) return false;
        }
    }
    if (ver >= 7 && is.peek() != std::char_traits<char>::eof()) {
        uint32_t marker = 0;
        if (!read_pod(is, marker) || marker != 0x36424d43u) return false;
        for (auto& u : world.mission.units) {
            if (!read_pod(is, u.fired_ago) || !read_pod(is, u.corpse2f)) return false;
            if (u.alive && u.corpse2f == 0xff && u.type < gd.units.size())   // older saves kept 0xff while alive
                u.corpse2f = gd.units[u.type].is_infantry ? 0x32 : 10;
        }
        for (auto& b : world.mission.buildings) {
            if (!read_pod(is, b.obj_index) || !read_pod(is, b.obj_pool_side) || !read_pod(is, b.manual_target_is_air)) return false;
        }
    }
    if (ver >= 7 && is.peek() != std::char_traits<char>::eof()) {
        uint32_t marker = 0;
        if (!read_pod(is, marker) || marker != 0x42365453u) return false;
        for (auto& u : world.mission.units) {
            if (!read_pod(is, u.f25) || !read_pod(is, u.f29) || !read_pod(is, u.inf_act20) || !read_pod(is, u.ref58)) return false;
        }
        for (auto& b : world.mission.buildings) {
            if (!read_pod(is, b.being_entered)) return false;
        }
    }
    if (ver >= 8 && is.peek() != std::char_traits<char>::eof()) {
        uint32_t marker = 0;
        if (!read_pod(is, marker) || marker != 0x36524941u) return false;   // "AIR6"
        for (auto& u : world.mission.units) {
            if (!read_pod(is, u.z_fp) || !read_pod(is, u.carry_state26) || !read_pod(is, u.move_speed_fp)) return false;
        }
        for (int s = 0; s < 8; ++s) {
            auto& ec = world.economy[s];
            if (!read_pod(is, ec.carryall_queue) || !read_pod(is, ec.carryall_slots) || !read_pod(is, ec.carryall_live) ||
                !read_pod(is, ec.carryalls_free) || !read_pod(is, ec.deliveries) || !read_pod(is, ec.frigate_inbound)) {
                return false;
            }
        }
    }
    if (ver >= 8 && is.peek() != std::char_traits<char>::eof()) {
        uint32_t marker = 0;
        if (!read_pod(is, marker) || marker != 0x36444c42u) return false;   // "BLD6"
        for (auto& b : world.mission.buildings) {
            if (!read_pod(is, b.bst) || !read_pod(is, b.bflags) || !read_pod(is, b.anim3e) || !read_pod(is, b.anim3f) ||
                !read_pod(is, b.death3b) || !read_pod(is, b.age41) || !read_pod(is, b.seller40) || !read_pod(is, b.orig_init)) {
                return false;
            }
        }
        for (int s = 0; s < 8; ++s) {
            if (!read_pod(is, world.economy[s].primary_bldg_id)) return false;
        }
    }
    else {
        // older saves: the buildings get their original fields and slots at the next tick (orig_init_untracked)
        for (int s = 0; s < 8; ++s) world.economy[s].primary_bldg_id.fill(0);
    }
    world.pending_orders.clear();
    world.sp_order_seq = 0;
    world.builtin_ai.reset();
    if (ver >= 8 && is.peek() != std::char_traits<char>::eof()) {
        uint32_t marker = 0, n = 0;
        if (!read_pod(is, marker) || marker != 0x3744524fu) return false;   // "ORD7"
        if (!read_pod(is, world.sp_order_seq) || !read_pod(is, n) || n > 100000u) return false;
        world.pending_orders.resize(n);
        for (auto& o : world.pending_orders) {
            if (!read_pod(is, o)) return false;
        }
        for (auto& b : world.mission.buildings) {
            if (!read_pod(is, b.sq14x) || !read_pod(is, b.sq14y)) return false;
        }
    }
    for (int s = 0; s < 8; ++s) {
        world.cai[s].m.fill(0);
        world.economy[s].starport_purchase_lock = 0;
        world.economy[s].bldg_place_pending = 0;
    }
    if (ver >= 8 && is.peek() != std::char_traits<char>::eof()) {
        uint32_t marker = 0;
        if (!read_pod(is, marker) || marker != 0x38494143u) return false;   // "CAI8"
        for (int s = 0; s < 8; ++s) {
            if (!read_pod(is, world.cai[s].m) || !read_pod(is, world.economy[s].starport_purchase_lock) ||
                !read_pod(is, world.economy[s].bldg_place_pending)) {
                return false;
            }
        }
    }
    for (auto& b : world.mission.buildings) {
        b.atk50 = 0xff;
        b.atk52_id = 0;
    }
    if (ver >= 8 && is.peek() != std::char_traits<char>::eof()) {
        uint32_t marker = 0;
        if (!read_pod(is, marker) || marker != 0x42384941u) return false;   // "AI8B"
        for (auto& b : world.mission.buildings) {
            if (!read_pod(is, b.atk50) || !read_pod(is, b.atk52_id)) return false;
        }
    }
    if (ver >= 8 && is.peek() != std::char_traits<char>::eof()) {
        uint32_t marker = 0;
        if (!read_pod(is, marker) || marker != 0x39545645u) return false;   // "EVT9"
        auto& e = world.evs;
        if (!read_pod(is, e.cond) || !read_pod(is, e.ncond) || !read_pod(is, e.nev) ||
            e.ncond > 256u || e.nev > 1024u) {
            return false;
        }
        e.ev.assign(1024, std::array<uint8_t, 72>{});
        for (uint32_t i = 0; i < e.nev; ++i) {
            if (!read_pod(is, e.ev[i])) return false;
        }
        if (!read_pod(is, e.cond_result) || !read_pod(is, e.var_prev) || !read_pod(is, e.var_tick) ||
            !read_pod(is, e.exit_flag) || !read_pod(is, e.break_flag) || !read_pod(is, e.continue_flag) ||
            !read_pod(is, e.has_bldg) || !read_pod(is, e.has_unit) || !read_pod(is, e.unit_mask) ||
            !read_pod(is, e.game_over) || !read_pod(is, e.non_ai_alive) || !read_pod(is, world.event_tick_roll)) {
            return false;
        }
        for (auto& u : world.mission.units) {
            if (!read_pod(is, u.sel0f)) return false;
        }
        for (auto& b : world.mission.buildings) {
            if (!read_pod(is, b.sel0f)) return false;
        }
        origevents::rebuild_derived(world);
    }
    if (ver >= 8 && is.peek() != std::char_traits<char>::eof()) {
        uint32_t marker = 0;
        if (!read_pod(is, marker) || marker != 0x31314450u) return false;   // "PD11"
        auto rq = [&](ProductionQueue& q) {
            return read_pod(is, q.building_type) && read_pod(is, q.progress) && read_pod(is, q.prev_progress) &&
                   read_pod(is, q.paid_f32) && read_pod(is, q.cost_paid) && read_pod(is, q.paused) &&
                   read_pod(is, q.ai_dispatched);
        };
        for (int s = 0; s < 8; ++s) {
            auto& ec = world.economy[s];
            if (!rq(ec.bldg_queue)) return false;
            for (auto& q : ec.unit_queues) {
                if (!rq(q)) return false;
            }
            if (!read_pod(is, ec.upgrading_group) || !read_pod(is, ec.upgrade_progress) ||
                !read_pod(is, ec.upgrade_prev_progress) || !read_pod(is, ec.upgrade_paid_f32) ||
                !read_pod(is, ec.upgrade_cost_paid) || !read_pod(is, ec.upgrade_paused)) {
                return false;
            }
        }
    }
    if (ver >= 8 && is.peek() != std::char_traits<char>::eof()) {
        uint32_t marker = 0;
        if (!read_pod(is, marker) || marker != 0x42395645u) return false;   // "EV9B"
        for (auto& u : world.mission.units) {
            if (!read_pod(is, u.rawx)) return false;
        }
        for (auto& b : world.mission.buildings) {
            if (!read_pod(is, b.rawx)) return false;
        }
        for (auto& c : world.crates) {
            if (!read_pod(is, c.b5) || !read_pod(is, c.b7)) return false;
        }
        for (auto& pj : world.projectiles) {
            if (!read_pod(is, pj.ev_tag)) return false;
        }
        for (auto& ex : world.explosions) {
            if (!read_pod(is, ex.ev_tag)) return false;
        }
        if (!read_pod(is, world.type_stats)) return false;
        // optional "OPTS" tail (0x4418b0.c:81-84; 0x478c20 clamps them)
        uint32_t om = 0;
        int32_t gs = 0, sr = 0, sv = 0, mv = 0;
        bool have_om = read_pod(is, om);
        if (have_om && om == 0x43394c45u) {   // "EL9C" (roadmap 9c; absent in older saves)
            if (!read_pod(is, world.elim_rank) || !read_pod(is, world.elim_counter)) return false;
            have_om = read_pod(is, om);
        }
        if (have_om && om == 0x31565845u) {   // "EXV1"
            for (auto& ex : world.explosions) {
                if (!read_pod(is, ex.vx_fp) || !read_pod(is, ex.vy_fp)) return false;
            }
            have_om = read_pod(is, om);
        }
        if (have_om && om == 0x31524853u) {   // "SHR1"
            if (!read_pod(is, world.shroud_counter)) return false;
            have_om = read_pod(is, om);
        }
        bool have_storage = false;
        if (have_om && om == 0x314f5453u) {   // "STO1"
            for (auto& ec : world.economy) if (!read_pod(is, ec.storage)) return false;
            have_storage = true;
            have_om = read_pod(is, om);
        }
        if (have_om && om == 0x31503253u) {   // "S2P1" (older saves: every side present)
            if (!read_pod(is, world.side_present)) return false;
            have_om = read_pod(is, om);
        }
        if (have_om && om == 0x4941424du) {   // "MBAI" (optional Modern Skirmish AI seats)
            uint8_t mbai_ver = 0;
            if (!read_pod(is, mbai_ver) || mbai_ver != 1u) return false;
            auto mgr = std::make_unique<ai_league::BuiltinAiManager>();
            for (uint8_t s = 0; s < 8; ++s) {
                uint8_t active = 0;
                if (!read_pod(is, active) || active > 1u) return false;
                if (active) {
                    uint8_t bot_id = 0, diff = 0;
                    uint32_t hn = 0;
                    if (!read_pod(is, bot_id) || !read_pod(is, diff) || !read_pod(is, hn) ||
                        bot_id >= ai_league::BuiltinAiManager::kPersonalityCount || diff > 2u || hn > 64u) {
                        return false;
                    }
                    std::vector<uint32_t> hist(hn, 0u);
                    for (uint32_t i = 0; i < hn; ++i) {
                        if (!read_pod(is, hist[i])) return false;
                    }
                    if (!mgr->restore_seat(world, s, bot_id, diff, hist)) return false;
                }
            }
            if (mgr->any_active()) {
                world.builtin_ai = std::move(mgr);
            }
            have_om = read_pod(is, om);
        }
        if (!have_storage) {   // older save: what 0x44abe0 would have stored (no spice cut here)
            for (uint8_t s8 = 0; s8 < 8; ++s8) {
                int32_t cap = 0;
                for (const auto& b : world.mission.buildings) {
                    if (!b.alive || (b.side & 7u) != s8 || b.type >= gd.buildings.size()) continue;
                    if (gd.buildings[b.type].behavior == 4) cap += 2000;
                    if (gd.buildings[b.type].behavior == 5) cap += 0x5dc;
                }
                world.economy[s8].storage = cap;
            }
        }
        if (options_out && have_om && om == 0x5354504fu && read_pod(is, gs) && read_pod(is, sr) &&
            read_pod(is, sv) && read_pod(is, mv)) {
            options_out->game_speed = gs;
            options_out->scroll_rate = sr;
            options_out->sfx_volume = sv;
            options_out->music_volume = mv;
            options_out->present = true;
        }
    }
    // Saves written before oflags existed: rebuild terrain/concrete/spice/crate bits and let the
    // rebuild_occupancy() below re-add every building and unit through the ported writers.
    if (!have_oflags) origmap::orig_rebuild_from_state(world);

    if (!loaded_world_is_consistent(world, gd)) return false;

    // (the displayed tiles +0 are in the save; no SmoothSpice here)
    world.rebuild_occupancy(gd);
    for (uint8_t s = 0; s < 8; ++s) world.recalc_power(s, gd);
    // the 0x46bff0 lists are part of the side record and were read above: only the viewer's sidebar copy is
    // refreshed here, nothing is recomputed (a recompute would also re-run the queue cancels of 0x46bff0)
    world.refresh_viewer_sidebar_lists(gd);
    world.icon_prev_bldgs = SIZE_MAX;   // 0x448b71: the NEWOPTIONS counts start from the loaded lists
    world.icon_prev_units = SIZE_MAX;
    world.hud_messages.clear();
    if (audio) {
        world.play_eva_voice("GLOAD", audio);   // 0x448b71 / 0x475740 H/O/S_GAMELOADED (forced)
    }
    return true;
}

}  // namespace

}  // namespace d2k
