#include "app/app_util.h"

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>

namespace d2k::app {
namespace {
namespace fs = std::filesystem;

fs::path sdl_path(const std::string& utf8) {
    return fs::path(std::u8string(utf8.begin(), utf8.end()));
}

// Keep the pointer in user preferences, never inside the original game or the application bundle.
fs::path preference_file() {
    char* dir = SDL_GetPrefPath("wutaner", "Dune2000-Engine");
    if (!dir) return {};
    const auto file = sdl_path(dir) / "data-folder.txt";
    SDL_free(dir);
    return file;
}

std::string data_under(const fs::path& folder) {
    if (folder.empty()) return {};
    std::error_code ec;
    for (const auto& p : {folder, folder / "data", folder / "DATA"}) {
        if (fs::is_regular_file(p / "DATA.R16", ec) &&
            fs::is_regular_file(p / "bin/Templates.bin", ec) &&
            fs::is_regular_file(p / "UI_ENG.R16", ec)) {
            auto dir = fs::weakly_canonical(p, ec);
            if (!ec) return dir.string();
        }
    }
    return {};
}

struct FolderChoice {
    std::string path;
    bool error = false;
    std::atomic<bool> complete{false};
};

void SDLCALL picked(void* userdata, const char* const* files, int) {
    auto& choice = *static_cast<FolderChoice*>(userdata);
    choice.error = !files;
    if (files && files[0]) choice.path = files[0];
    choice.complete.store(true);
}

constexpr auto help = "Select your Dune 2000 installation or its data folder.\n"
                      "It should contain DATA.R16, UI_ENG.R16 and bin/Templates.bin.\n"
                      "The engine will remember your choice. Your game files stay in place.";
}  // namespace

EngineDataSelection locate_engine_data(const std::string& requested, bool interactive) {
    if (!requested.empty()) {
        auto dir = data_under(requested);
        // Leave custom data layouts to the game's normal loader.
        return {dir.empty() ? requested : dir};
    }
    const auto local = resolve_data_dir({});
    if (auto dir = data_under(local); !dir.empty()) return {dir};
    std::string saved;
    if (std::getline(std::ifstream(preference_file()), saved)) {
        if (auto dir = data_under(saved); !dir.empty()) return {dir, false, false, true};
    }
    if (!interactive) return {local};
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "No display. Pass --data /path/to/data. %s\n", SDL_GetError());
        return {};
    }
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "Locate Dune 2000", help, nullptr);
    EngineDataSelection result;
    for (;;) {
        FolderChoice choice;
        SDL_ShowOpenFolderDialog(picked, &choice, nullptr, nullptr, false);
        while (!choice.complete.load()) {
            SDL_PumpEvents();
            SDL_Delay(16);
        }
        if (choice.error) {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Cannot open folder picker",
                "Place the engine next to the data folder or start it with --data /path/to/data.", nullptr);
            break;
        }
        if (choice.path.empty()) {
            result.cancelled = true;
            break;
        }
        try {
            result.path = data_under(sdl_path(choice.path));
        } catch (const fs::filesystem_error&) {
            result.path.clear();
        }
        if (!result.path.empty()) {
            result.picked = true;
            break;
        }
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Game files not found", help, nullptr);
    }
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    return result;
}

void remember_engine_data(const std::string& path) {
    std::ofstream file(preference_file());
    if (!(file << path << '\n')) SDL_Log("Unable to save the game folder preference");
}

void report_invalid_engine_data(const EngineDataSelection& selection) {
    if (selection.from_cache) {
        std::error_code ec;
        fs::remove(preference_file(), ec);
    }
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Cannot load Dune 2000",
        "Check the game data and try again. This build was tested with Gruntmods Edition 1.6.7.", nullptr);
}
}  // namespace d2k::app
