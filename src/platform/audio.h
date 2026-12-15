#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace d2k {

struct AudioClip {
    int sample_rate = 22050;
    int channels = 1;
    std::vector<int16_t> pcm;  // 16-bit signed PCM
};

// Decode a Westwood .AUD file (type 99 IMA-ADPCM) from disk into 16-bit PCM
bool decode_westwood_aud(const std::string& path, AudioClip& out);

// Decode a RIFF PCM .WAV buffer (from SOUND.RS) into 16-bit PCM
bool decode_wav_memory(const uint8_t* data, size_t size, AudioClip& out);

// Linear-interpolated PCM sample fetch (eliminates nearest-neighbor aliasing on 16,007 Hz WAVs)
int16_t sample_clip_linear(const AudioClip& clip, double pos);

// FUN_00481700 (0x481700.c): combat-track filter. `house` is what 0x481490.c:23-31 passes: the local side id
// DAT_00798544 mapped 0->0, 1->1, 2->2, anything else -> 3 (no track matches). 11 shared tracks + the house theme(s);
// any other name -> false.
bool is_house_combat_track(int house, const std::string& stem);

// Original sound system (Miles, 6 sample handles, 0x46eda0.c:43-52):
//   ch0      speech / event channel, fed by the two 0x46f820 request rings (0x46faa0)
//   ch1..ch5 positional effects (0x46f540 -> 0x46f210(..., 1, 5, 2))
// Volumes are Miles sample volumes 0..127; SFXVolume / MusicVolume are 0..100 (0x8feb70.c:45-46, default 100).
class AudioEngine {
public:
    static constexpr int kNumChannels = 6;      // 0x46eda0.c:43 (short)i < 6
    static constexpr size_t kRingSlots = 5;     // 0x46f770.c: (head + 1) % 5 == tail is full -> 4 usable

    AudioEngine() = default;
    ~AudioEngine();

    bool init(const std::string& data_dir);
    void shutdown();

    // 0x46f820(id, forced, cooldown, priority): queue a sample request for ch0 (see audio_sdl3.cpp).
    // `name` is a GameSFX .AUD / SOUND.RS .WAV file name or stem; 0x46faa0 plays <stem>.AUD if it exists,
    // otherwise the SOUND.RS wave of the same sample.
    void play_sample(const std::string& name, bool forced, uint32_t cooldown = 0, int priority = 0);
    // 0x46f540 tail: final volume = base * SFXVolume / 100, then 0x46f210(id, pan, vol, 1, 5, 2).
    void play_positional(const std::string& name, int pan128, int base_vol);
    // 0x4762f0 generic branch: 0x46f210(id, 0x40, in_game ? SFXVolume : 100, 0, 5, 0).
    void play_ui_click_sfx(const std::string& name, bool in_game);
    // 0x46f210(id, pan, vol, first, last, mode): first idle channel in [first, last]; otherwise mode 0 steals the
    // quietest, mode 2 steals it only when its volume is strictly below `vol`, mode 1 never steals. Returns the
    // channel or -1.
    int play_on_channels(const std::string& name, int pan128, int vol127, int first, int last, int mode);
    // DAT_005173f4: the game tick the 0x46f820 cooldowns compare against (presentation only, not simulated).
    void set_sample_clock(uint32_t now) { sample_clock_ = now; }
    uint32_t sample_clock() const { return sample_clock_; }
    // 0x46faa0 on demand (the main loop runs it once per pass from update() / step_headless_speech()).
    void pump() { pump_speech(); }
    // DAT_0079562c = 0 (0x42c6b0.c:154-158 before it queues the globe line)
    void reset_speech_busy() { speech_busy_ = false; }
    // 0x46f420(ch): AIL_end_sample on that channel.
    void stop_channel(int ch) { if (ch >= 0 && ch < kNumChannels) ch_[ch].active = false; }
    bool is_sfx_playing(const std::string& name) const;
    // 0x46f980 / 0x46f6a0: empty both request rings and drop the ch0 busy flag.
    void clear_eva_queue();
    bool is_speech_playing() const;
    // Headless (no audio device): advance channel playback by dt_ms and run the 0x46faa0 pump.
    void step_headless_speech(double dt_ms);
    float last_sfx_pan() const { return last_sfx_pan_; }

    // VQA cutscene audio streaming (synchronized with VqaPlayer)
    void queue_vqa_audio(const int16_t* pcm, size_t sample_count, int sample_rate, int channels);
    void clear_vqa_audio();

    // Music & volume control
    void set_player_house(int side_id) { player_house_ = (side_id >= 0 && side_id <= 2) ? side_id : 3; }
    int player_house() const { return player_house_; }
    void set_repeat_track(bool repeat) { repeat_track_ = repeat; }
    bool repeat_track() const { return repeat_track_; }
    void play_music_track(int index);
    void play_music_by_name(const std::string& stem);
    // 0x8d4860: mission [Basic] Music=<track> plays that track, Music=* picks at random from every *.aud except
    // SCORE/OPTIONS (0x8d4700) and keeps doing so at every track end (0x8d4980); otherwise 0x481490 picks a random
    // filtered combat track.
    void play_combat_music(const std::string& preferred_mission_track = "");
    void stop_music();
    void next_music_track();
    void toggle_mute();
    bool is_muted() const { return muted_; }
    void set_music_volume(float v) { music_vol_ = clamp100(v); }
    void set_sfx_volume(float v) { sfx_vol_ = clamp100(v); }
    float music_volume() const { return static_cast<float>(music_vol_) / 100.0f; }
    float sfx_volume() const { return static_cast<float>(sfx_vol_) / 100.0f; }
    int sfx_volume_raw() const { return sfx_vol_; }       // DAT_004e5fc4 0..100
    int music_volume_raw() const { return music_vol_; }   // DAT_004e5fc8 0..100
    bool music_random_all() const { return music_random_all_; }
    std::string current_track_name() const;
    int current_track_index() const { return current_track_idx_; }
    std::vector<std::string> music_track_names() const;
    // Combat-track candidates of 0x481490 for the current side (file stems), for tests.
    std::vector<std::string> combat_candidates() const;

    // Pump audio stream (call once per frame)
    void update();

    // Telemetry for the self-test: counts samples that actually started on a channel.
    int sfx_play_count(const std::string& name) const;
    int voice_play_count(const std::string& filename) const;
    void clear_play_counts() { sfx_counts_.clear(); voice_counts_.clear(); }
    void reset_sample_cooldowns() { last_request_tick_.clear(); }
    // Test hooks
    void add_test_clip(const std::string& name, int frames, int rate = 22050);
    // Self-test helpers: load SOUND.RS only (no audio device) and ask whether a WAV sample resolves.
    bool load_samples_only(const std::string& data_dir);
    bool has_sfx_sample(const std::string& name) const;
    void set_test_music_files(const std::vector<std::string>& stems);
    bool channel_playing(int ch) const;
    int channel_volume(int ch) const { return (ch >= 0 && ch < kNumChannels) ? ch_[ch].vol : 0; }
    int channel_pan(int ch) const { return (ch >= 0 && ch < kNumChannels) ? ch_[ch].pan : 0; }
    std::string channel_key(int ch) const { return (ch >= 0 && ch < kNumChannels) ? ch_[ch].key : std::string(); }
    size_t ring_count(int priority) const;

private:
    struct Channel {
        const AudioClip* clip = nullptr;
        std::string key;        // sample stem (+0x20 of the channel record: the sample id it plays)
        double pos = 0.0;
        double step = 1.0;
        double headless_rem_ms = 0.0;
        int vol = 0;            // Miles 0..127
        int pan = 0x40;         // Miles 0..127
        bool active = false;
    };

    static int clamp100(float v) {
        const int i = static_cast<int>(v * 100.0f + 0.5f);
        return i < 0 ? 0 : (i > 100 ? 100 : i);
    }
    bool load_sound_rs(const std::string& path);
    const AudioClip* find_wav(const std::string& stem) const;
    const AudioClip* find_aud(const std::string& stem);
    void start_channel(int ch, const std::string& key, const AudioClip* clip, int pan, int vol, bool is_aud);
    bool ring_empty(int p) const { return ring_head_[p] == ring_tail_[p]; }
    bool ring_push(int p, const std::string& key);     // 0x46f770
    bool ring_contains(int p, const std::string& key) const;   // 0x46f700
    bool ring_pop(std::string& out);                   // 0x46f7d0
    void pump_speech();                                // 0x46faa0
    void play_music_named(const std::string& stem);
    void pick_combat_track();                          // 0x481490 / 0x8d4a40
    void pick_random_any_track();                      // 0x8d4810
    uint32_t audio_rand();

    std::string data_dir_;
    std::unordered_map<std::string, AudioClip> sfx_clips_;
    std::unordered_map<std::string, AudioClip> voice_clips_;
    std::unordered_map<std::string, int> sfx_counts_;
    std::unordered_map<std::string, int> voice_counts_;
    std::unordered_map<std::string, uint32_t> last_request_tick_;   // DAT_007975b8[id] + 8
    std::unordered_set<std::string> voice_missing_;
    std::string ring_[2][kRingSlots];                  // DAT_00795588 [slot * 2 + prio]
    uint32_t ring_head_[2] = {0, 0};                   // DAT_00795580
    uint32_t ring_tail_[2] = {0, 0};                   // DAT_007955b0
    bool speech_busy_ = false;                         // DAT_0079562c
    float last_sfx_pan_ = 0.0f;
    std::vector<std::string> music_files_;
    uint32_t rng_state_ = 0xD2001998u;
    uint32_t sample_clock_ = 0;
    int player_house_ = 0;
    bool repeat_track_ = false;
    bool music_random_all_ = false;                    // DAT_0099c0e0
    bool combat_mode_ = false;                         // in-game playlist (0x46ffea: DAT_004dfb08 == 2)
    std::unordered_set<std::string> wav_hint_;
    AudioClip current_music_;
    size_t music_pos_ = 0;
    double music_pos_f_ = 0.0;
    double music_step_ = 1.0;
    int current_track_idx_ = -1;

    Channel ch_[kNumChannels]{};

    bool initialized_ = false;
    bool muted_ = false;
    int music_vol_ = 100;   // 0x8feb70.c:46 MusicVolume default 100
    int sfx_vol_ = 100;     // 0x8feb70.c:45 SFXVolume default 100
    struct Impl;
    Impl* impl_ = nullptr;
};

}  // namespace d2k
