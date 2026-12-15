#pragma once

#include "assets/font.h"
#include "assets/r16.h"
#include "assets/templates.h"
#include "game/save_load.h"
#include "game/world.h"
#include "platform/audio.h"
#include "platform/net_multiplayer.h"
#include "platform/video.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace d2k {

// Uniform aspect-preserving transform mapping canonical 640x400 Dune 2000 UI space onto any HD framebuffer
// (standalone menus render at native 640x400; in-game overlays center unscaled 1:1 per Gruntmods 0x8d1720!)
struct UiTransform {
    float scale = 1.0f;
    int ox = 0;
    int oy = 0;
    int view_w = 640;
    int view_h = 400;

    static UiTransform compute(int fb_w, int fb_h, bool one_to_one = false) {
        UiTransform t;
        if (one_to_one || (fb_w == 640 && fb_h == 400)) {
            t.scale = 1.0f;
            t.view_w = 640;
            t.view_h = 400;
            t.ox = (fb_w - 640) / 2;
            t.oy = (fb_h - 400) / 2;
            return t;
        }
        t.scale = std::min(static_cast<float>(fb_w) / 640.0f, static_cast<float>(fb_h) / 400.0f);
        t.view_w = static_cast<int>(std::lround(640.0f * t.scale));
        t.view_h = static_cast<int>(std::lround(400.0f * t.scale));
        t.ox = (fb_w - t.view_w) / 2;
        t.oy = (fb_h - t.view_h) / 2;
        return t;
    }

    int sx(float ux) const { return ox + static_cast<int>(std::lround(ux * scale)); }
    int sy(float uy) const { return oy + static_cast<int>(std::lround(uy * scale)); }
    int sw(float uw) const { return std::max(1, static_cast<int>(std::lround(uw * scale))); }
    int sh(float uh) const { return std::max(1, static_cast<int>(std::lround(uh * scale))); }

    void to_ui(int mx, int my, float& ux, float& uy) const {
        ux = static_cast<float>(mx - ox) / std::max(0.01f, scale);
        uy = static_cast<float>(my - oy) / std::max(0.01f, scale);
    }
};

enum class AppScreen : uint8_t {
    MainMenu = 0,
    Credits,              // credits.uil (CREDITS.TGA + INF1..4.BMP + scrolling CreditEntry list)
    MultiplayerType,      // MPType.uil (Internet / LAN / Modem / Practice / Cancel)
    DisplayOptions,       // setting.uil (Game Options on BOX1 with TICK/CROSS resolution & fullscreen)
    DifficultySelect,     // skill.uil
    HouseSelect,          // HouseSel.uil (+ Gruntmods RiseOfMercenaries button)
    HouseAccept,          // playAT.uil / playHK.uil / playOD.uil (AACCT/HACCT/OACCT.TGA Yes/No)
    CampaignMap,          // Globe.uil + campaign.uib + Regions/* + ATPOINT/HKPOINT/ORPOINT
    ConfirmQuitCampaign,  // conQC.uil (ConfirmQuitCampaign Yes/No over Globe.uil)
    MentatBriefing,       // LA1..9MIS.uil + menus.uib JumpToMenu chain on PICTBOOK.TGA
    ConfirmQuitBriefing,  // CONFIRMQUITBRIEFING modal over MentatBriefing
    MissionSelect,        // loadmis.uil (Gruntmods StartSelectedGame 27x2 mission picker)
    SurvivalSelect,       // survival.uil (Gruntmods Survival mission picker)
    MercenaryMenu,        // RiseOfMercs.uil + MMis1.uil + MMis2.uil (Gruntmods Mercenary campaign)
    SkirmishSetup,        // Skirmish.uil (1:1 on MULTIUI.TGA)
    LoadSaveMenu,         // Load.uil / Save.uil (LISTBOXEMPTYSLOT) / delete.uil
    ConfirmDelete,        // ConfirmD.uil
    ConfirmOverwrite,     // Overrite.uil
    NoSavedModal,         // NoSaved.uil (when opening Load/Delete with 0 saves)
    SaveDescModal,        // savedesc.uil (when saving with empty description)
    GameSettings,         // options.uil
    SoundJukebox,         // sound.uil (+ TOGGLEBUTTON repeat)
    Playing,
    OptionsOverlay,       // InGame.uil / InGameSK.uil
    AbortChoice,          // confirmA.uil
    ConfirmAbort,         // conf_ab.uil
    ConfirmRestart,       // con_rst.uil
    MissionBriefing,      // IGA*MIS.uil
    HelpModal,            // help.uil (F1 in-game keybindings modal)
    ScoreScreen,          // score_1.uil (Campaign) / score.uil (Skirmish & Multiplayer)
    ReplayMission,        // Replay.uil (post-defeat ScoreScreen Yes=Restart / No=Globe)
    LanLobby,             // IPXLobby.uil (LAN UDP Discovery & Room Browser on MULTIUI.TGA)
    DirectIpMenu,         // Direct IPv4/IPv6 Host/Join modal (hostMP2 / JoinGame)
    InetLogin,            // INetLog.uil (Box11.bmp Internet Handle/Relay login)
    InetLobby,            // IntLobby.uil (WOLLOB.TGA Public Room Browser & Chat)
    InetHostModal,        // HostGame.uil (BOX2 Tournament / MaxPlayers / Private / Public)
    MpPasswordModal,      // Private.uil / JoinGame.uil (BOX4 Game Password modal)
    MpHostSetup,          // HostHTH.uil / HGameSes.uil (Host Match Setup + AlterHandicap)
    MpClientSetup,        // ClientMP.uil / CGameSes.uil (Client Match Setup + Accept toggle)
    MpConnecting,         // WaitHost.uil / foundMP.uil (SetModelLatency + WaitForPlayers barrier)
    MpGameSettings,       // options2.uil (SETTING2.BMP In-Game MP Speed / Scroll / Volume)
    MpAbortConfirm,       // abortMP.uil (BARBTTON.BMP Abort AI-takeover vs Surrender vs Cancel)
    MpOutOfSync,          // oosync.uil (BOX4 "Connection failure : Game is out of sync")
    MpWaiting,            // waiting.uil (BOX4 "Waiting for response..." + Disconnect)
    MpTimeout,            // mTimeout.uil (BOX4 "Connection lost.." peer stall modal)
    MpNetError,           // netError.uil (BOX4 network error modal)
    MpQuitChat,           // quitChat.uil (BOX4 "Leave Online Server?" Yes/Cancel over IntLobby.uil)
};

enum class LoadSaveMode : uint8_t {
    Load = 0,
    Save,
    Delete,
};

enum class UiEditFocus : uint8_t {
    None = 0,
    SkirmishName,
    SaveSlotName,
    HighScoreName,
    LobbyChat,
    InetHandle,
    InetPassword,
    InetRelayAddr,
    DirectIpAddr,
    RoomPassword,
};

enum class UiActionType : uint8_t {
    None = 0,
    StartCampaignMission,
    StartSkirmish,
    ReplayIntro,
    PlayIntro2,
    PlayHouseClip,
    OpenCampaignMap,
    OpenMentatBriefing,
    LoadSlot,
    SaveSlot,
    DeleteSlot,
    SetResolution,
    ToggleFullscreen,
    ApplySettings,
    PlayMusicTrack,
    StopMusic,
    RestartMission,
    NextMission,
    ResumeGame,
    ReturnMainMenu,
    QuitGame,
    StartLanBrowser,
    ConnectInternetRelay,
    HostMpRoom,           // int_param: 0=Lan, 1=DirectIp, 2=InternetRelay
    JoinMpRoom,           // int_param: room index, text_param: password
    JoinDirectIp,         // mission_code: host:port, text_param: password
    SendLobbyChat,        // text_param: chat text
    HostInitiateStart,    // Host clicked Start -> SetModelLatency (0x05)
    MpLeaveSession,       // Cancel/Back out of lobby or timeout
    SetMpGameSpeed,       // int_param: synced game_speed (0x0B)
    MpAbortToAi,          // abortMP.uil Abort -> PlayerLeave 0x09 mode 0 (LetAITakeOver)
    MpSurrender,          // abortMP.uil Surrender -> OrderType::Surrender (0x31)
    MpAckOutOfSync,       // oosync.uil Ok -> score.uil
    MpFinishScore,        // score.uil Continue.. after MP match
};

struct SideScoreRow {
    bool active = false;
    bool is_ai = false;
    uint8_t house = 0;       // 0=Atreides, 1=Harkonnen, 2=Ordos
    uint8_t colour_idx = 0;  // 0..7 COLOURS.BIN / NetColour index
    std::string name;
    int units_killed = 0;
    int units_lost = 0;
    int bldgs_lost = 0;
    int bldgs_killed = 0;
    int spice_harvested = 0;
    int finish_order = 999;  // row position after the 0x43dcb0 rank sort (0 = top)
    int score = 0;           // 0x43dcb0 / 0x4412ec side score (pools - kills + rank bonus)
};

// 0x43dcb0.c:44-176 (= 0x4412ec): skirmish / multiplayer side score and row order.
//   n = included sides; U = sum(ul), B = sum(bl), S = sum(spice)
//   u = U ? (U - ul) * n * 150 / U : (n ? 0 : 150), minus units killed +0x24c90
//   b = B ? (B - bl) * n * 100 / B : (n ? 0 : 100), minus buildings killed +0x24c94
//   s = S ? sp * n * 50 / S : (n ? 0 : 50)
//   t = u + b + s; t += (rank == 0xff ? t * 20 : (rank - 1) * (20 / (n - 1)) * t) / 100
//   rows: index list 0..n-1 sorted by elimination rank DAT_00797b70 only (descending byte, the original swap loop)
struct MpScoreSide {
    bool included = false;
    uint32_t units_lost = 0, bldgs_lost = 0, spice = 0, units_killed = 0, bldgs_killed = 0;
    uint8_t rank = 0xff;     // DAT_00797b70[side]: 0xff while alive (0x4481b0), elimination counter (0x44c4f0)
};
void orig_43dcb0_mp_scores(const std::array<MpScoreSide, 8>& in, std::array<int32_t, 8>& score,
                           std::vector<int>& order);

struct HighScoreEntry {
    bool valid = false;
    std::string name;
    uint8_t rank_idx = 0;    // 0..11 -> Rank1..Rank12
    uint8_t house = 3;       // 0=Atreides, 1=Harkonnen, 2=Ordos, 3=empty (0x43eee0)
    uint8_t mission_num = 0; // 1..9 (0 when empty, 0x43eee0)
    uint32_t score = 0;
};

struct ScoreSummary {
    bool victory = true;
    uint8_t house = 0;        // 0=Atreides, 1=Harkonnen, 2=Ordos
    uint8_t enemy_house = 1;  // 0=Atreides, 1=Harkonnen, 2=Ordos (from campaign.uib +0x38/+0x3C)
    int mission_num = 1;      // 1..9
    float score_mult = 1.0f;  // from campaign.uib +0x30
    std::string mission_title;
    int spice_harvested = 0;
    int enemy_spice_harvested = 0;
    // 0x43ec70.c:24-46: sums over every side with +0x24250 set (the player included)
    int total_units_lost = 0;    // sum +0x24a08
    int total_bldgs_lost = 0;    // sum +0x24a0c
    int total_spice = 0;         // sum +0x2477c
    int units_lost = 0;
    int enemy_units_destroyed = 0;
    int bldgs_lost = 0;
    int enemy_bldgs_destroyed = 0;
    int duration_seconds = 0;
    bool is_skirmish = false;
    bool is_multiplayer = false;
    std::array<SideScoreRow, 8> side_rows{};
};

// Authentic UI image supporting BOTH 16-bit RGB555 TGA and 8-bit paletted BMP (0x491330):
// - 8-bit BMP: idx == 0 is ALWAYS transparent; idx == 1 applies 50% translucent shadow when
//   has_shadow_idx1 is true (c0 > 0 && pal[1] near-black); idx >= 2 is 100% opaque (even 0x0000)
// - 16-bit TGA: 0x0000 is opaque black; 0x7C1F magenta is transparent when keyed
struct UiImage {
    int width = 0;
    int height = 0;
    bool is_indexed8 = false;
    bool has_shadow_idx1 = false;
    std::array<uint16_t, 256> pal{};
    std::vector<uint8_t> indices;
    std::vector<uint16_t> pixels;

    bool empty() const {
        return width <= 0 || height <= 0 || (is_indexed8 ? indices.empty() : pixels.empty());
    }
    bool is_transparent_at(int x, int y, bool skip_magenta = true) const {
        if (x < 0 || y < 0 || x >= width || y >= height || empty()) return true;
        const size_t off = static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x);
        if (is_indexed8) return indices[off] == 0;
        return skip_magenta && pixels[off] == 0x7C1Fu;
    }
};

struct MentatPage {
    std::string bg_name;
    std::string title_key;
    int title_x = 269, title_y = 38, title_w = 130;
    std::string body_key;
    int body_x = 88, body_y = 65, body_w = 465;
    std::string gfx_name;
    int gfx_x = 101, gfx_y = 106;
    std::string next_menu_id;
    bool has_back = false;
    bool has_more = false;
};

struct MenuUibEntry {
    std::string uil_file;
    int fade_in = 0;
    int fade_out = 0;
};

// 0x45b610 (disasm, audit S6-F1): GameSpeed (0x4e3b18) is compared <=7 -> 8.0, <=0x17 -> 10.0, <=0x27 -> 12.0,
// <=0x3b -> 15.0, <=0x4e -> 20.0, <=0x5e -> 25.0 (.rdata 0x4c942c..0x4c9440), otherwise LMPS (0x6b9864, initial 60,
// 0x45a7a0.c:71); the result is then min(rate, LMPS). Options slider 15..100 step 5: 95 and 100 both run at LMPS.
inline int game_speed_to_hz(int game_speed, int lmps = 60) {
    const int gs = std::clamp(game_speed, 0, 100);
    int hz = lmps;
    if (gs <= 7) hz = 8;
    else if (gs <= 0x17) hz = 10;
    else if (gs <= 0x27) hz = 12;
    else if (gs <= 0x3b) hz = 15;
    else if (gs <= 0x4e) hz = 20;
    else if (gs <= 0x5e) hz = 25;
    return std::min(hz, lmps);
}

// Real-time length of one simulation tick. The "Hz" above is ticks per 100 *frames*, not per second:
// 0x45b610 spreads `hz` tick slots over a 100-slot table (DAT_004e3b14 = 100), the main loop asks 0x45b790 once
// per frame whether this frame runs a tick (disasm 0x4499a8 -> 0x44a068 when not), and the frame pacer 0x8fde30
// makes each frame 16 ms (0x8fde3f add eax,0x10). So real ticks/s = hz * 62.5 / 100 and a tick lasts 1600/hz ms:
// 60 -> 37.5 ticks/s (slider 95/100), 25 -> 15.6, 20 -> 12.5, 15 -> 9.4, 12 -> 7.5, 10 -> 6.25.
inline double game_speed_tick_ms(int hz) {
    return 1600.0 / static_cast<double>(std::max(1, hz));
}

struct GameSettingsState {
    int game_speed = 100;            // 15..100 (options.uil 15 100 5; user default 100 -> LMPS 60 Hz)
    int game_speed_hz = 60;          // Cached Hz from game_speed_to_hz(game_speed)
    int scroll_speed = 40;           // 4..40 (options.uil 4 40 2, default fastest rightmost)
    int music_vol = 100;             // 0..100 (0x8feb70.c:46 MusicVolume default 100, F4)
    int sfx_vol = 100;               // 0..100 (0x8feb70.c:45 SFXVolume default 100, F4)
    bool classic_left_click = true;  // 1998 Dune 2000 default: Left-Click select/move/attack, Right-Click deselect
    bool allow_direct = true;        // [modern MP] relay games try a direct connection first (config AllowDirectConnect)
    int ai_bridge_port = 27910;      // [modern AI] localhost port for external LLM AI commander (config AiBridgePort)
};

struct UiAction {
    UiActionType type = UiActionType::None;
    std::string mission_code;
    std::string text_param;
    uint8_t house = 0;  // 0=Atreides, 1=Harkonnen, 2=Ordos
    int int_param = 0;
    int int_param2 = 0;
};

class UiManager {
public:
    bool load_assets(const std::string& data_dir, const GameData* gd = nullptr);

    // 0x43fc00 Rank1..Rank12 threshold function (returns 0..11)
    static uint8_t compute_rank_index(uint32_t score);
    static bool load_tga16(const std::string& path, UiImage& out);
    static bool load_bmp8(const std::string& path, UiImage& out);

    bool load_mentat_briefing_pages(uint8_t house, int mission_num);
    void begin_score_screen(const ScoreSummary& summary);
    bool is_editing_text() const { return edit_focus != UiEditFocus::None; }
    void handle_text_input(const char* utf8);
    UiAction handle_key_down(int keycode, AudioEngine* audio = nullptr);

    AppScreen screen = AppScreen::MainMenu;
    AppScreen return_screen = AppScreen::MainMenu;  // where LoadSave / GameSettings / DisplayOptions return to
    LoadSaveMode load_save_mode = LoadSaveMode::Load;
    UiEditFocus edit_focus = UiEditFocus::None;
    bool in_game_overlay = false;                   // true when opened over active battle
    bool in_game_is_skirmish = false;               // selects InGame.uil (BOX2) vs InGameSK.uil (BOX2A)
    bool in_game_is_multiplayer = false;            // selects InGameMP.uil (BOX3) + options2.uil + abortMP.uil
    LockstepSession* mp_session = nullptr;          // Live Lockstep/Lobby state pointer for MP .uil screens
    const GameWorld* active_world = nullptr;        // Live GameWorld pointer for MpWaiting / OOS info
    const GameData* active_gd = nullptr;            // Live GameData pointer for alliance validation
    bool is_fullscreen = true;
    int configured_res_w = 1280;                    // active battle viewport resolution shown in setting.uil
    int configured_res_h = 720;
    std::string active_mission_id = "A1V1";
    std::string pending_mission_code = "A1V1";
    int active_spice_goal = 0;

    uint8_t selected_house = 0;       // 0=Atreides, 1=Harkonnen, 2=Ordos
    int selected_difficulty = 1;      // 0=Easy, 1=Normal, 2=Hard (skill.uil)
    bool difficulty_from_loadmis = false;   // DIFFICULTY2 (skill2.uil) opened from loadmis.uil: OK/Cancel = BackMenu
    int selected_mission_num = 1;     // 1..9
    bool campaign_v2 = false;         // V1 vs V2 mission variant when V2 exists

    // Mentat briefing & Mercenary campaign state
    std::vector<MentatPage> mentat_pages;
    int mentat_page_idx = 0;
    int merc_page = 0;  // 0=RiseOfMercs.uil, 1=MMis1.uil, 2=MMis2.uil

    // Skirmish.uil exact state
    int selected_skirmish_idx = 0;
    int skirmish_map_scroll = 0;
    int skirmish_unit_count = 2;      // 0..10 (Skirmish.uil unitCountBar)
    int skirmish_tech_level = 7;      // 1..7  (Skirmish.uil techLevelBar)
    int skirmish_credits = 7000;      // 2500..7000 step 500 default 7000 (Skirmish.uil creditBar, 0x8feb70:21)
    int skirmish_ai_count = 1;        // 1..7  (Skirmish.uil aiBar)
    int skirmish_llm_ai_count = 0;    // [modern AI] 0..skirmish_ai_count external LLM AI opponents (sides 1..k)
    bool skirmish_modern_ai = false;  // [modern AI] false = Classic 1998 AI (default), true = Modern Master AI
    int skirmish_worms = 1;           // 0..3  (Skirmish.uil wormsCheck WICON_0..3)
    int skirmish_colour = 0;          // 0..5  (Skirmish.uil 6 NetColour swatches)
    bool skirmish_crates = true;      // Skirmish.uil crateCheck BICON/BICONDN
    std::string player_name = "Commander";

    // Multiplayer Lobby / Session UI state (IPXLobby, INetLog, IntLobby, HostHTH, ClientMP)
    int mp_selected_room_idx = 0;
    int mp_room_scroll = 0;
    int mp_selected_player_slot = 0;
    int mp_selected_ai_row = -1;          // [modern MP lobby] host: AI row picked for a map start position click
    bool mp_local_llm_bridge = false;     // [modern MP] local client toggle: external LLM controls our own side via Lockstep
    int mp_max_players = 8;           // internet room size 2..8 (kMaxMatchSides)
    bool mp_tournament = false;       // HostGame.uil Cup_up/Cup_dis
    bool mp_password_for_host = false;// true = Private.uil Create, false = JoinGame.uil Join
    std::string mp_lobby_chat_input;
    std::string mp_inet_password;
    std::string mp_relay_addr = "127.0.0.1:27901";
    std::string mp_direct_addr = "127.0.0.1:27900";
    std::string mp_room_password;
    std::string mp_net_error_msg;

    int selected_slot = 1;            // 1..N dynamic save slot
    int selected_save_row = 0;        // cursor in dynamic save_entries
    int save_list_scroll = 0;
    std::vector<SaveListEntry> save_entries;
    std::string save_edit_text;
    int briefing_scroll = 0;
    mutable int max_briefing_scroll = 0;
    int selected_track_idx = 0;       // sound.uil Music Jukebox cursor
    int track_list_scroll = 0;
    bool repeat_track = false;

    // Active CValueBar / CListBox drag grab state (0x48c640..0x48c9c0 & 0x4880f0)
    int active_slider_id = -1;
    float slider_grab_dx = 9.0f;
    int active_scrollbar_id = -1;
    float scrollbar_grab_dy = 9.0f;

    std::vector<std::string> skirmish_maps;
    std::vector<std::string> music_tracks;
    std::vector<std::string> credit_lines;
    std::vector<uint8_t> campaign_uib;
    std::array<HighScoreEntry, 6> high_scores{};
    int active_high_score_slot = -1;
    bool allow_hs_persist = true;

    GameSettingsState settings;
    ScoreSummary score_summary;

    SkirmishConfig get_skirmish_config() const;
    bool has_v2_variant(uint8_t house, int mission_num) const;
    std::string get_globe_voice_key(uint8_t house, int mission_num) const;
    std::vector<std::string> get_globe_voice_keys(uint8_t house, int mission_num) const;
    std::string get_campaign_music_track(uint8_t house, int mission_num) const;
    uint8_t get_campaign_enemy_house(uint8_t house, int mission_num, bool v2) const;
    float get_campaign_score_mult(uint8_t house, int mission_num) const;

    bool load_user_config(const std::string& path, int& io_res_w, int& io_res_h, bool& io_fullscreen);
    bool save_user_config(const std::string& path, int res_w, int res_h, bool fullscreen) const;
    static std::string default_hs_dat_path();
    bool load_high_scores_dat(const std::string& path);
    bool save_high_scores_dat(const std::string& path) const;
    void refresh_save_entries(const GameData* gd = nullptr);
    void refresh_skirmish_maps();
    std::string get_map_display_name(const std::string& stem, const GameData& gd) const;
    int max_players_for_map(const std::string& stem) const;
    int recommended_players_for_map(const std::string& stem) const;   // shown in the map name
    int max_ai_for_map_code(const std::string& stem) const;
    bool open_load_save_menu(LoadSaveMode mode, AppScreen ret_scr, bool overlay, const GameData* gd = nullptr);
    void open_replay_skirmish_modal(bool overlay = true);
    bool consume_replay_skirmish_declined() {
        const bool v = replay_skirmish_declined;
        replay_skirmish_declined = false;
        return v;
    }
    void transition_to(AppScreen next);

    bool replay_is_skirmish = false;
    bool replay_skirmish_declined = false;

    void update_tooltip_hover(float umx, float umy, uint64_t now_ms, bool mouse_down, const GameData& gd) const;
    std::string active_tooltip_text() const { return tooltip_visible_ ? tooltip_text_ : std::string{}; }

    void render(Framebuffer& fb, const GameData& gd,
                const DuneFont& font_small, const DuneFont& font_large,
                int mouse_x, int mouse_y, bool mouse_down, bool muted,
                AudioEngine* audio = nullptr,
                bool draw_cursor = true) const;
    void compose_menu_hd(const Framebuffer& src_640, Framebuffer& dst_hd, int scale,
                         const GameData& gd, int mouse_x_640, int mouse_y_640) const;
    void render_loading_screen(Framebuffer& fb, const GameData& gd, const DuneFont& font_small) const;
    void render_win_lose_box(Framebuffer& fb, const GameData& gd, const DuneFont& font_small, bool victory) const;

    UiAction handle_click(int mouse_x, int mouse_y, int screen_w, int screen_h, AudioEngine* audio);
    UiAction handle_drag(int mouse_x, int mouse_y, int screen_w, int screen_h, AudioEngine* audio = nullptr);
    void handle_wheel(int wheel_y);

    // Campaign Globe 3-phase sequential territory crossfade + Mentat speech lifecycle (0x42bc60 / 0x42c6b0 / 0x42cd37)
    void start_globe_sequence(uint64_t now_ms = 0) const;
    void step_globe_sequence(uint64_t now_ms, const GameData& gd, AudioEngine* audio = nullptr) const;
    bool is_globe_anim_finished() const { return globe_phase_ >= 3; }
    bool skip_globe_sequence(AudioEngine* audio = nullptr) const;
    int globe_phase() const { return globe_phase_; }
    int globe_reg_subidx() const { return globe_reg_subidx_; }
    int globe_fade_step() const { return globe_fade_step_; }
    bool is_globe_hover_attack() const { return globe_hover_attack_; }

    // Campaign / Skirmish Score Screen sequential animation lifecycle (0x43d820 / 0x43ec70 / 0x43f030 / 0x8d12c0)
    void start_score_screen(uint64_t now_ms = 0) const;
    void step_score_anim(uint64_t now_ms, AudioEngine* audio = nullptr) const;
    bool is_score_anim_finished() const;
    bool skip_score_anim() const;
    int compute_campaign_final_score() const;

private:
    std::string data_dir_;
    std::unordered_map<std::string, MenuUibEntry> menus_uib_;
    mutable uint64_t fade_start_ms_ = 0;
    mutable int fade_mode_ = 0;
    mutable uint64_t globe_last_ms_ = 0;
    mutable double globe_accum_ms_ = 0.0;
    mutable int globe_phase_ = 3;
    mutable int globe_reg_subidx_ = 0;
    mutable int globe_fade_step_ = 32;
    mutable bool globe_phase_voice_fired_ = false;
    mutable bool globe_hover_attack_ = false;
    mutable std::string tooltip_key_;
    mutable std::string tooltip_text_;
    mutable float tooltip_last_umx_ = -9999.0f;
    mutable float tooltip_last_umy_ = -9999.0f;
    mutable float tooltip_wx0_ = 0.0f;
    mutable float tooltip_wy0_ = 0.0f;
    mutable float tooltip_wx1_ = 0.0f;
    mutable float tooltip_wy1_ = 0.0f;
    mutable int tooltip_bx0_ = 0;
    mutable int tooltip_by0_ = 0;
    mutable int tooltip_bx1_ = 0;
    mutable int tooltip_by1_ = 0;
    mutable uint64_t tooltip_hover_start_ms_ = 0;
    mutable bool tooltip_visible_ = false;
    mutable uint64_t credits_start_ms_ = 0;
    mutable uint64_t score_start_ms_ = 0;
    mutable uint64_t score_last_ms_ = 0;
    mutable double score_accum_ms_ = 0.0;
    mutable int score_stage_ = 8;  // 0=ourU, 1=enmU, 2=wait2s, 3=ourB, 4=enmB, 5=wait2s, 6=ourS, 7=enmS, 8=done(HS+Bonus)
    mutable std::array<int, 6> score_cur_pts_{};
    mutable bool score_hs_revealed_ = true;
    mutable int last_score_tick_step_ = 0;

    static bool load_image_any(const std::string& data_dir, const std::string& base_name,
                               UiImage& out, bool prefer_bmp = false);
    static bool load_region_bmp(const std::string& data_dir, char house_char, int reg_id, UiImage& out);
    const UiImage& get_mentat_gfx(const std::string& base_name) const;
    void ensure_map_preview(const std::string& map_code, const GameData& gd) const;

    mutable std::string cached_preview_map_;
    mutable int cached_preview_w_ = 0;
    mutable int cached_preview_h_ = 0;
    mutable std::vector<uint16_t> cached_preview_px_;
    mutable std::vector<std::pair<int, int>> cached_preview_spawns_;
    mutable std::vector<int> cached_spawn_cw_order_;  // clockwise display rank -> raw map flag index
    mutable std::vector<int> cached_spawn_to_cw_;     // raw map flag index -> clockwise display rank
    mutable int preview_hover_spawn_ = -1;  // [modern MP lobby] start position nearest the mouse on the preview
    struct SpawnMark { int state = 0; bool focused = false; };   // 0 free, 1 ally, 2 enemy, 3 self
    std::vector<SpawnMark> lobby_spawn_marks(const GameData& gd) const;
    int lobby_spawn_display_num(int raw_idx) const;
    bool lobby_preview_rect(float& x0, float& y0, float& w, float& h) const;
    bool preview_spawn_ui(size_t i, float& x, float& y) const;
    int nearest_preview_spawn(float umx, float umy) const;
    std::unordered_map<std::string, std::string> map_custom_names_;
    std::unordered_map<std::string, int> map_spawn_counts_;
    std::unordered_map<std::string, int> map_recommended_players_;

    // Original Dune 2000 UI_GFX backgrounds & animations
    UiImage bg_title_;
    UiImage bg_credits_;   // CREDITS.TGA
    std::array<UiImage, 4> credits_inf_{};  // INF1..4.BMP (288x35 = 6 frames of 48x35)
    UiImage logo_anim_;    // LOGOANIM.TGA (15840x100 = 72 frames of 220x100)
    UiImage l_eye_anim_;   // L_EYE.TGA (2400x70 = 15 frames of 160x70)
    UiImage r_eye_anim_;   // R_EYE.TGA (2400x70 = 15 frames of 160x70)
    UiImage bg_house_;
    std::array<UiImage, 3> bg_house_accept_{};  // AACCT.TGA, HACCT.TGA, OACCT.TGA
    UiImage bg_pictbook_;  // PICTBOOK.TGA (Mentat Briefing)
    UiImage bg_pictbook2_; // PICTBOOK2.TGA (RiseOfMercs.uil)
    UiImage bg_back_;      // BACK.TGA (loadmis.uil)
    UiImage youwin_box_;   // YOUWIN.BMP (win.uil / lose.uil 252x120)
    UiImage rback_up_, rback_dn_;  // RBACK_UP/DN.TGA (16x16)
    UiImage rmore_up_, rmore_dn_;  // RMORE_UP/DN.TGA (16x16)
    UiImage rbut3_up_, rbut3_dn_;  // RBUT3_UP/DN.BMP (loadmis.uil)
    mutable std::unordered_map<std::string, UiImage> mentat_gfx_cache_;

    UiImage bg_map_;
    UiImage bg_skirmish_;
    UiImage bg_score_;
    UiImage bg_score_mp_;  // SCOREMP.TGA
    UiImage hs_table_;     // HS_TABLE.BMP (488x107)
    UiImage moon_spin_;    // MOONSPIN.BMP (4800x75 = 64 frames of 75x75)
    UiImage scbox_;        // SCBOX.BMP (104x19 score bar bezel)
    std::array<UiImage, 3> score_u1_{};     // U1_B, U1_R, U1_G (player units bar)
    std::array<UiImage, 3> score_b1_{};     // B1_B, B1_R, B1_G (player buildings bar)
    std::array<UiImage, 3> score_s1_{};     // S1_B, S1_R, S1_G (player spice bar)
    std::array<UiImage, 3> score_u2_{};     // U2_B, U2_R, U2_G (enemy units bar)
    std::array<UiImage, 3> score_b2_{};     // B2_B, B2_R, B2_G (enemy buildings bar)
    std::array<UiImage, 3> score_s2_{};     // S2_B, S2_R, S2_G (enemy spice bar)
    std::array<UiImage, 3> score_crest_{};  // AT_SCORE, HK_SCORE, OD_SCORE
    std::array<UiImage, 3> mp_icon_{};      // MP_AT, MP_HK, MP_OR (24x24)
    std::array<UiImage, 3> globe_point_{};  // ATPOINT, HKPOINT, ORPOINT (1440x70 = 20 frames of 72x70)
    std::array<std::array<UiImage, 27>, 3> globe_regions_{};  // UI_GFX/Regions/{A,H,O}{1..27}.BMP

    // Groupbox panels (drawn at exact native pixel sizes!)
    UiImage box1_;       // MainMenu / MPType / setting.uil panel (200x210)
    UiImage box2_;       // InGame Campaign Options panel (208x250)
    UiImage box2a_;      // InGame Skirmish Options panel (208x217)
    UiImage box3_;       // InGameMP.uil Multiplayer Options panel (BOX3.BMP 204x170)
    UiImage box4_;       // Difficulty / Confirm Abort / Confirm Restart / Overwrite / QuitCampaign panel (240x130)
    UiImage box11_;      // INetLog.uil Internet Login panel (Box11.bmp 316x170)
    UiImage bar_btton_;  // Abort/Restart/Cancel bar panel (confirmA.uil / abortMP.uil, 328x80)
    UiImage del_box_;    // Confirm Delete panel (ConfirmD.uil, 208x83)
    UiImage ing_brief_;  // In-game Mission Briefing Recap panel (IGA*MIS.uil, 300x350)
    UiImage box_sound_;  // Sound / Music Jukebox panel (sound.uil, 276x278)
    UiImage box_set_;    // Game Settings panel (options.uil, 228x205)
    UiImage box_set2_;   // MP Game Settings panel (options2.uil SETTING2.BMP, 228x186)
    UiImage box_load_;   // Load/Save/Delete panel (300x350)
    UiImage map_bar_;    // Bottom map bar (Globe.uil, 328x64)
    UiImage map_load_;   // LOAD.BMP (84x60)
    UiImage map_save_;   // SAVE.BMP (84x60)
    UiImage map_cancel_; // CANCEL.BMP (84x60)
    UiImage woodcov_;    // WOODCOV.BMP (Skirmish.uil)
    UiImage woodcovl_;   // WOODCOVL.BMP (ClientMP.uil)
    UiImage woodcovr_;   // WOODCOVR.BMP (HostHTH.uil)
    UiImage bg_wollob_;  // WOLLOB.TGA (IntLobby.uil)
    UiImage bg_wolloby_; // WOLLOBY.TGA (HGameSes.uil / CGameSes.uil)
    UiImage wol_logo_;   // WOLlogo.bmp (IntLobby.uil)
    UiImage rb4_dis_;    // RB4_DIS.BMP (CGameSes.uil disabled button)
    UiImage cup_up_, cup_dn_; // CUP_UP.BMP / CUP_DIS.BMP (HostGame.uil tournament toggle)
    std::array<UiImage, 3> house_logo_{}; // ATLOGO.BMP, HKLOGO.BMP, ORLOGO.BMP (ClientMP.uil 128x128)
    UiImage wwlogo_;     // Westwood Studios logo (148x31)

    // HouseSel & Skirmish emblems / checkboxes / scrollbars / valuebars
    UiImage at_butt_;    // House Select Atreides emblem button (84x60)
    UiImage or_butt_;    // House Select Ordos emblem button (84x60)
    UiImage hk_butt_;    // House Select Harkonnen emblem button (84x60)
    UiImage ca_butt_;    // House Select Cancel button (48x39)

    std::array<UiImage, 3> small_up_{};   // A_SMALL, H_SMALL, O_SMALL (32x32)
    std::array<UiImage, 3> small_dn_{};   // A_SMALLD, H_SMALLD, O_SMALLD (32x32)
    UiImage bicon_up_, bicon_dn_;         // BICON / BICONDN (20x18 Crates)
    std::array<UiImage, 4> wicon_{};      // WICON_0..3 (20x18 Worms)
    UiImage ai_icon_on_, ai_icon_off_;    // [modern AI] 20x18 retro bronze/IX-core chip icons for Skirmish LLM AI
    UiImage modern_ai_icon_on_, modern_ai_icon_off_; // [modern AI] 20x18 Dune 2000 iconic eye (red=Modern, blue=Classic)
    std::array<UiImage, 3> ai_diff_icon_{}; // [modern MP] 20x18 1/2/3 chevron rank icons (Easy/Normal/Hard)
    UiImage diff2_up_, diff2_dn_;         // DIFF2_UP / DIFF2_DN (40x15 skill.uil)
    UiImage sk_diff_up_, sk_diff_dn_;     // UP.TGA / DN.TGA (72x15 Skirmish.uil)
    UiImage tick_img_, cross_img_;        // TICK.BMP / CROSS.BMP (16x16 setting.uil)

    UiImage hzhole_;     // Settings slider track (92x20)
    UiImage hzbttn_;     // Settings slider knob (92x20)
    UiImage scrbar_;     // Skirmish valuebar track (92x12)
    UiImage scrbar1_;    // Difficulty valuebar track (160x12)
    UiImage scrsli_;     // Valuebar slider knob (92x12)
    UiImage wslider_;    // Listbox scrollbar thumb (16x300)
    UiImage uparrow_, uparrowp_;  // Listbox up arrow (16x16)
    UiImage dnarrow_, dnarrowp_;  // Listbox down arrow (16x16)

    std::array<UiImage, 7> but_up_{};   // BUT1_UP..BUT7_UP (140x20)
    std::array<UiImage, 7> but_dn_{};   // BUT1_DN..BUT7_DN (140x20)
    UiImage wbut4_up_, wbut4_dn_;       // WBUT4_UP/DN (140x20)
    UiImage but6_up_, but6_dn_;         // BUT6_UP/DN (140x20 NoSaved / savedesc)
    UiImage but8_up_;                   // BUT8_UP (80x20)
    UiImage butn8_up_, butn8_dn_;       // Butn8 (loadmis.uil unused v2 slots)
    UiImage butn1_up_, butn1_dn_;       // Butn1 (loadmis.uil Ordos / Harkonnen test mission)
    UiImage but8_dn_;                   // BUT8_DN (80x20)
    UiImage rbut4_up_;                  // RBUT4_UP.BMP (72x22)
    UiImage rbut4_dn_;                  // RBUT4_DN.BMP (72x22)
};

}  // namespace d2k
