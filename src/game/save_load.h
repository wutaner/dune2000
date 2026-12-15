#pragma once

#include "assets/templates.h"
#include "game/world.h"

#include <string>

namespace d2k {

struct SaveListEntry {
    int slot = 1;
    bool exists = false;
    std::string label;
    std::string title;
};

std::string get_save_dir();
std::string get_custom_maps_dir();
std::vector<std::string> get_extra_map_search_dirs(const std::string& data_dir);
std::string get_save_slot_path(int slot);
bool save_slot_exists(int slot);
bool delete_save_slot(int slot);
std::string get_save_slot_label(int slot);
std::string get_save_slot_name(int slot);
std::vector<SaveListEntry> list_saved_games(bool include_empty_slot, const std::string& empty_label = "Empty Slot");

// The options the original stores in a saved game (0x441550.c:27-31, read back by 0x4418b0.c:81-84):
// DAT_004e3b18 GameSpeed, DAT_004eb030 ScrollRate, DAT_004e5fc4 SFXVolume, DAT_004e5fc8 MusicVolume.
struct SaveOptions {
    int game_speed = 0;
    int scroll_rate = 0;
    int sfx_volume = 0;
    int music_volume = 0;
    bool present = false;   // set by load_game when the file carries them
};

bool save_game(const std::string& path, const GameWorld& world, const std::string& custom_name = "",
               const SaveOptions* options = nullptr);
bool load_game(const std::string& path, const std::string& data_dir,
               const GameData& gd, GameWorld& world, AudioEngine* audio = nullptr,
               SaveOptions* options_out = nullptr);

bool is_globe_save_file(const std::string& path);
bool is_globe_save(int slot);
bool save_globe_game(const std::string& path, uint8_t house, int mission_num, int difficulty,
                     const std::string& custom_name = "");
bool load_globe_save_info(const std::string& path, uint8_t& out_house, int& out_mission_num, int& out_difficulty);

}  // namespace d2k
