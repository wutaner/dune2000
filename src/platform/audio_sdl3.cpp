#include "platform/audio.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace d2k {

namespace {

constexpr int kImaIndexAdjust[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };

constexpr int kImaStepTable[89] = {
       7,     8,     9,    10,    11,    12,    13,    14,    16,    17,
      19,    21,    23,    25,    28,    31,    34,    37,    41,    45,
      50,    55,    60,    66,    73,    80,    88,    97,   107,   118,
     130,   143,   157,   173,   190,   209,   230,   253,   279,   307,
     337,   371,   408,   449,   494,   544,   598,   658,   724,   796,
     876,   963,  1060,  1166,  1282,  1411,  1552,  1707,  1878,  2066,
    2272,  2499,  2749,  3024,  3327,  3660,  4026,  4428,  4871,  5358,
    5894,  6484,  7132,  7845,  8630,  9493, 10442, 11487, 12635, 13899,
   15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
};

std::string to_upper(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return s;
}

std::string find_file_icase(const std::string& dir, const std::string& filename) {
    namespace fs = std::filesystem;
    std::string direct = dir + "/" + filename;
    if (fs::exists(direct)) return direct;
    std::string target = to_upper(filename);
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (to_upper(entry.path().filename().string()) == target) {
            return entry.path().string();
        }
    }
    return {};
}

}  // namespace

bool decode_westwood_aud(const std::string& path, AudioClip& out) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return false;
    const size_t fsize = static_cast<size_t>(f.tellg());
    if (fsize < 12) return false;
    f.seekg(0);

    std::vector<uint8_t> buf(fsize);
    if (!f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(fsize))) {
        return false;
    }

    uint16_t sample_rate = 0;
    uint32_t comp_total = 0;
    uint32_t uncomp_total = 0;
    std::memcpy(&sample_rate, buf.data() + 0, 2);
    std::memcpy(&comp_total, buf.data() + 2, 4);
    std::memcpy(&uncomp_total, buf.data() + 6, 4);
    const uint8_t flags = buf[10];
    const uint8_t type = buf[11];

    if (type != 99 || sample_rate == 0) return false;  // IMA ADPCM
    out.sample_rate = sample_rate;
    out.channels = (flags & 1) ? 2 : 1;
    out.pcm.clear();
    out.pcm.reserve(std::min<size_t>(uncomp_total / 2, fsize * 4) + 1024);   // header value is untrusted

    int sample = 0;
    int step_index = 0;
    size_t pos = 12;

    auto decode_nibble = [&](uint8_t nib) -> int16_t {
        const int step = kImaStepTable[step_index];
        int delta = step >> 3;
        if (nib & 1) delta += step >> 2;
        if (nib & 2) delta += step >> 1;
        if (nib & 4) delta += step;
        if (nib & 8) sample -= delta;
        else         sample += delta;
        sample = std::clamp(sample, -32768, 32767);
        step_index = std::clamp(step_index + kImaIndexAdjust[nib & 7], 0, 88);
        return static_cast<int16_t>(sample);
    };

    while (pos + 8 <= fsize) {
        uint16_t csz = 0, usz = 0;
        uint32_t magic = 0;
        std::memcpy(&csz, buf.data() + pos, 2);
        std::memcpy(&usz, buf.data() + pos + 2, 2);
        std::memcpy(&magic, buf.data() + pos + 4, 4);
        pos += 8;
        if (magic != 0x0000DEAFu || pos + csz > fsize) break;

        for (uint16_t i = 0; i < csz; ++i) {
            const uint8_t b = buf[pos + i];
            out.pcm.push_back(decode_nibble(b & 0x0F));
            out.pcm.push_back(decode_nibble((b >> 4) & 0x0F));
        }
        pos += csz;
    }

    return !out.pcm.empty();
}

bool decode_wav_memory(const uint8_t* data, size_t size, AudioClip& out) {
    if (size < 44 || std::memcmp(data, "RIFF", 4) != 0 || std::memcmp(data + 8, "WAVE", 4) != 0) {
        return false;
    }
    uint16_t audio_fmt = 0;
    uint16_t channels = 1;
    uint32_t sample_rate = 22050;
    uint16_t bits_per_sample = 16;

    size_t pos = 12;
    const uint8_t* pcm_ptr = nullptr;
    uint32_t pcm_bytes = 0;

    while (pos + 8 <= size) {
        uint32_t chunk_sz = 0;
        std::memcpy(&chunk_sz, data + pos + 4, 4);
        if (pos + 8 + chunk_sz > size) break;

        if (std::memcmp(data + pos, "fmt ", 4) == 0 && chunk_sz >= 16) {
            std::memcpy(&audio_fmt, data + pos + 8, 2);
            std::memcpy(&channels, data + pos + 10, 2);
            std::memcpy(&sample_rate, data + pos + 12, 4);
            std::memcpy(&bits_per_sample, data + pos + 22, 2);
        } else if (std::memcmp(data + pos, "data", 4) == 0) {
            pcm_ptr = data + pos + 8;
            pcm_bytes = chunk_sz;
        }
        pos += 8 + chunk_sz + (chunk_sz & 1);
    }

    if (audio_fmt != 1 || !pcm_ptr || pcm_bytes == 0) return false;
    out.sample_rate = static_cast<int>(sample_rate);
    out.channels = 1;  // downmix to mono for clean polyphonic mixing
    out.pcm.clear();

    if (bits_per_sample == 16) {
        const size_t nframes = pcm_bytes / (2 * std::max<uint16_t>(1, channels));
        out.pcm.resize(nframes);
        for (size_t i = 0; i < nframes; ++i) {
            int32_t acc = 0;
            for (int c = 0; c < channels; ++c) {
                int16_t s = 0;
                std::memcpy(&s, pcm_ptr + (i * channels + c) * 2, 2);
                acc += s;
            }
            out.pcm[i] = static_cast<int16_t>(acc / channels);
        }
    } else if (bits_per_sample == 8) {
        const size_t nframes = pcm_bytes / std::max<uint16_t>(1, channels);
        out.pcm.resize(nframes);
        for (size_t i = 0; i < nframes; ++i) {
            int32_t acc = 0;
            for (int c = 0; c < channels; ++c) {
                int s = (static_cast<int>(pcm_ptr[i * channels + c]) - 128) << 8;
                acc += s;
            }
            out.pcm[i] = static_cast<int16_t>(acc / channels);
        }
    } else {
        return false;
    }

    return !out.pcm.empty();
}

int16_t sample_clip_linear(const AudioClip& clip, double pos) {
    if (clip.pcm.empty() || pos < 0.0) return 0;
    const int ch = std::max(1, clip.channels);
    const size_t nframes = clip.pcm.size() / static_cast<size_t>(ch);
    const size_t idx = static_cast<size_t>(pos);
    if (idx >= nframes) return 0;
    const double frac = pos - static_cast<double>(idx);
    auto frame_mono = [&](size_t f) -> float {
        if (ch == 1) return static_cast<float>(clip.pcm[f]);
        return 0.5f * (static_cast<float>(clip.pcm[f * 2]) + static_cast<float>(clip.pcm[f * 2 + 1]));
    };
    const float s0 = frame_mono(idx);
    const float s1 = (idx + 1 < nframes) ? frame_mono(idx + 1) : s0;
    const float interp = s0 + static_cast<float>(frac) * (s1 - s0);
    return static_cast<int16_t>(std::clamp(std::lround(interp), -32768L, 32767L));
}

static void sample_clip_stereo_linear(const AudioClip& clip, double pos, float& out_l, float& out_r) {
    if (clip.pcm.empty() || pos < 0.0) { out_l = out_r = 0.0f; return; }
    const int ch = std::max(1, clip.channels);
    const size_t nframes = clip.pcm.size() / static_cast<size_t>(ch);
    const size_t idx = static_cast<size_t>(pos);
    if (idx >= nframes) { out_l = out_r = 0.0f; return; }
    const float frac = static_cast<float>(pos - static_cast<double>(idx));
    const size_t idx1 = std::min(idx + 1, nframes - 1);
    if (ch >= 2) {
        const float l0 = static_cast<float>(clip.pcm[idx * 2]);
        const float r0 = static_cast<float>(clip.pcm[idx * 2 + 1]);
        const float l1 = static_cast<float>(clip.pcm[idx1 * 2]);
        const float r1 = static_cast<float>(clip.pcm[idx1 * 2 + 1]);
        out_l = l0 + frac * (l1 - l0);
        out_r = r0 + frac * (r1 - r0);
    } else {
        const float s0 = static_cast<float>(clip.pcm[idx]);
        const float s1 = static_cast<float>(clip.pcm[idx1]);
        out_l = out_r = s0 + frac * (s1 - s0);
    }
}

bool is_house_combat_track(int house, const std::string& stem) {
    // FUN_00481700 (0x481700.c:1-60): house 0 -> ATREGAIN, 1 -> HARK_BAT / RISEHARK, 2 -> ENTORDOS, any other
    // house -> false; then the 11 shared tracks; everything else -> false.
    std::string s = to_upper(stem);
    if (s.size() > 4 && s.substr(s.size() - 4) == ".AUD") s.resize(s.size() - 4);
    if (house == 0) {
        if (s == "ATREGAIN") return true;
    } else if (house == 1) {
        if (s == "HARK_BAT" || s == "RISEHARK") return true;
    } else if (house == 2) {
        if (s == "ENTORDOS") return true;
    } else {
        return false;
    }
    static const char* const kShared[11] = {"ARAKATAK", "FIGHTPWR", "FREMEN",   "LANDSAND", "ROBOTIX", "SPICESCT",
                                            "UNDERCON", "WAITGAME", "SOLDAPPR", "PLOTTING", "AMBUSH"};
    for (const char* k : kShared) {
        if (s == k) return true;
    }
    return false;
}

struct AudioEngine::Impl {
    SDL_AudioStream* stream = nullptr;
    SDL_AudioStream* vqa_stream = nullptr;
    int vqa_rate = 0;
    int vqa_channels = 0;
    static constexpr int kOutRate = 44100;
};

AudioEngine::~AudioEngine() {
    shutdown();
}

bool AudioEngine::load_sound_rs(const std::string& path) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return false;
    const size_t fsize = static_cast<size_t>(f.tellg());
    if (fsize < 8) return false;
    f.seekg(0);

    std::vector<uint8_t> buf(fsize);
    if (!f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(fsize))) {
        return false;
    }

    uint32_t table_size = 0;
    std::memcpy(&table_size, buf.data(), 4);
    size_t pos = 4;
    const size_t table_end = std::min(fsize, static_cast<size_t>(table_size) + 4);

    int loaded = 0;
    while (pos < table_end) {
        size_t z = pos;
        while (z < table_end && buf[z] != 0) ++z;
        if (z + 9 > table_end) break;
        std::string name(reinterpret_cast<const char*>(buf.data() + pos), z - pos);
        uint32_t off = 0, sz = 0;
        std::memcpy(&off, buf.data() + z + 1, 4);
        std::memcpy(&sz, buf.data() + z + 5, 4);
        pos = z + 9;

        if (off + sz <= fsize) {
            AudioClip clip;
            if (decode_wav_memory(buf.data() + off, sz, clip)) {
                // Key by the extension-less stem: every lookup goes through find_wav(sample_stem(name)).
                // (Keying by "NAME.WAV" made every SOUND.RS effect unfindable, i.e. silent.)
                std::string stem = to_upper(name);
                if (stem.size() > 4 && (stem.compare(stem.size() - 4, 4, ".WAV") == 0 ||
                                        stem.compare(stem.size() - 4, 4, ".AUD") == 0)) {
                    stem.resize(stem.size() - 4);
                }
                sfx_clips_[stem] = std::move(clip);
                ++loaded;
            }
        }
    }
    std::printf("AudioEngine: loaded %d SFX clips from SOUND.RS\n", loaded);
    return loaded > 0;
}

bool AudioEngine::init(const std::string& data_dir) {
    data_dir_ = data_dir;
    rng_state_ = static_cast<uint32_t>(SDL_GetTicks() ^ 0xD2001998u);

    // Load SOUND.RS clips (works even if audio hardware is unavailable)
    std::string rs_path = find_file_icase(data_dir + "/GAMESFX", "SOUND.RS");
    if (!rs_path.empty()) {
        load_sound_rs(rs_path);
    }

    // Enumerate Music/*.AUD tracks
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(data_dir + "/Music", ec)) {
        if (!entry.is_regular_file()) continue;
        std::string ext = to_upper(entry.path().extension().string());
        if (ext == ".AUD") {
            music_files_.push_back(entry.path().string());
        }
    }
    std::sort(music_files_.begin(), music_files_.end());

    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        std::fprintf(stderr, "AudioEngine: SDL_INIT_AUDIO failed: %s (continuing silent)\n", SDL_GetError());
        return false;
    }

    impl_ = new Impl();
    SDL_AudioSpec spec{};
    spec.format = SDL_AUDIO_S16;
    spec.channels = 2;  // D6-19 stereo output for Miles 0x10..0x70 spatial panning
    spec.freq = Impl::kOutRate;

    impl_->stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (!impl_->stream) {
        std::fprintf(stderr, "AudioEngine: SDL_OpenAudioDeviceStream failed: %s\n", SDL_GetError());
        delete impl_;
        impl_ = nullptr;
        return false;
    }

    SDL_ResumeAudioStreamDevice(impl_->stream);
    initialized_ = true;

    if (!music_files_.empty()) {
        // Start on Main Menu with authentic OPTIONS.AUD (falls back to combat track if absent)
        play_music_by_name("OPTIONS");
        if (current_music_.pcm.empty()) {
            play_combat_music();
        }
    }
    return true;
}

void AudioEngine::shutdown() {
    if (impl_) {
        if (impl_->vqa_stream) {
            SDL_DestroyAudioStream(impl_->vqa_stream);
            impl_->vqa_stream = nullptr;
        }
        if (impl_->stream) {
            SDL_DestroyAudioStream(impl_->stream);
            impl_->stream = nullptr;
        }
        delete impl_;
        impl_ = nullptr;
    }
    initialized_ = false;
}

void AudioEngine::queue_vqa_audio(const int16_t* pcm, size_t sample_count, int sample_rate, int channels) {
    if (!initialized_ || !impl_ || !pcm || sample_count == 0 || sample_rate <= 0 || channels <= 0) return;
    if (!impl_->vqa_stream || impl_->vqa_rate != sample_rate || impl_->vqa_channels != channels) {
        if (impl_->vqa_stream) {
            SDL_DestroyAudioStream(impl_->vqa_stream);
            impl_->vqa_stream = nullptr;
        }
        SDL_AudioSpec spec{};
        spec.format = SDL_AUDIO_S16;
        spec.channels = channels;
        spec.freq = sample_rate;
        impl_->vqa_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
        if (impl_->vqa_stream) {
            impl_->vqa_rate = sample_rate;
            impl_->vqa_channels = channels;
            SDL_ResumeAudioStreamDevice(impl_->vqa_stream);
        }
    }
    if (!impl_->vqa_stream) return;
    if (muted_) return;
    std::vector<int16_t> scaled(sample_count);
    const float gain = static_cast<float>(sfx_vol_) / 100.0f;   // Q1: no original evidence for the VQA gain
    for (size_t i = 0; i < sample_count; ++i) {
        scaled[i] = static_cast<int16_t>(std::clamp(std::lround(pcm[i] * gain), -32768L, 32767L));
    }
    SDL_PutAudioStreamData(impl_->vqa_stream, scaled.data(), static_cast<int>(scaled.size() * sizeof(int16_t)));
}

void AudioEngine::clear_vqa_audio() {
    if (impl_ && impl_->vqa_stream) {
        SDL_ClearAudioStream(impl_->vqa_stream);
    }
}

namespace {
std::string sample_stem(const std::string& name) {
    std::string s = to_upper(name);
    if (s.size() > 4 && (s.substr(s.size() - 4) == ".WAV" || s.substr(s.size() - 4) == ".AUD")) s.resize(s.size() - 4);
    return s;
}
size_t clip_frames(const AudioClip& c) {
    return c.pcm.size() / static_cast<size_t>(std::max(1, c.channels));
}
// S_MONEYTICK (samples.uib: cashtik1), compared by 0x46f820 against the request and the ch0 sample.
constexpr const char* kMoneyTick = "CASHTIK1";
}  // namespace

int AudioEngine::sfx_play_count(const std::string& name) const {
    auto it = sfx_counts_.find(sample_stem(name));
    return (it != sfx_counts_.end()) ? it->second : 0;
}

int AudioEngine::voice_play_count(const std::string& filename) const {
    if (filename.empty()) return 0;
    auto it = voice_counts_.find(sample_stem(filename));
    return (it != voice_counts_.end()) ? it->second : 0;
}

bool AudioEngine::load_samples_only(const std::string& data_dir) {
    const std::string rs_path = find_file_icase(data_dir + "/GAMESFX", "SOUND.RS");
    return !rs_path.empty() && load_sound_rs(rs_path);
}

bool AudioEngine::has_sfx_sample(const std::string& name) const {
    return find_wav(sample_stem(name)) != nullptr;
}

void AudioEngine::add_test_clip(const std::string& name, int frames, int rate) {
    AudioClip c;
    c.sample_rate = rate;
    c.channels = 1;
    c.pcm.assign(static_cast<size_t>(std::max(1, frames)), 0);
    const std::string up = to_upper(name);
    if (up.size() > 4 && up.substr(up.size() - 4) == ".AUD") {
        voice_clips_[sample_stem(up)] = std::move(c);
    } else {
        sfx_clips_[sample_stem(up)] = std::move(c);
    }
}

void AudioEngine::set_test_music_files(const std::vector<std::string>& stems) {
    music_files_.clear();
    for (const auto& s : stems) music_files_.push_back(s + ".AUD");
    current_track_idx_ = -1;
}

const AudioClip* AudioEngine::find_wav(const std::string& stem) const {
    auto it = sfx_clips_.find(stem);
    return it != sfx_clips_.end() ? &it->second : nullptr;
}

const AudioClip* AudioEngine::find_aud(const std::string& stem) {
    auto it = voice_clips_.find(stem);
    if (it != voice_clips_.end()) return &it->second;
    if (data_dir_.empty() || voice_missing_.count(stem) > 0) return nullptr;
    const std::string path = find_file_icase(data_dir_ + "/GAMESFX", stem + ".AUD");
    AudioClip clip;
    if (path.empty() || !decode_westwood_aud(path, clip)) {
        voice_missing_.insert(stem);
        return nullptr;
    }
    return &voice_clips_.emplace(stem, std::move(clip)).first->second;
}

bool AudioEngine::channel_playing(int ch) const {
    if (ch < 0 || ch >= kNumChannels) return false;
    const Channel& c = ch_[ch];
    if (!c.active) return false;
    if (!initialized_) return c.headless_rem_ms > 0.0;           // AIL_sample_status & 4 (headless clock)
    return c.clip && c.pos < static_cast<double>(clip_frames(*c.clip));
}

void AudioEngine::start_channel(int ch, const std::string& key, const AudioClip* clip, int pan, int vol, bool is_aud) {
    // 0x46f170: stop / init the handle, remember the sample id (+0x20), set pan / volume (0x46f330), start.
    Channel& c = ch_[ch];
    c.clip = clip;
    c.key = key;
    c.pos = 0.0;
    c.step = clip ? static_cast<double>(clip->sample_rate) / 44100.0 : 1.0;
    c.vol = std::clamp(vol, 0, 127);
    c.pan = std::clamp(pan, 0, 127);
    c.active = true;
    double ms = 600.0;   // headless only: a sample whose data is absent lasts 600 ms
    if (clip && clip->sample_rate > 0) {
        ms = static_cast<double>(clip_frames(*clip)) * 1000.0 / static_cast<double>(clip->sample_rate);
    }
    c.headless_rem_ms = std::max(1.0, ms);
    if (is_aud) ++voice_counts_[key];
    else ++sfx_counts_[key];
    last_sfx_pan_ = static_cast<float>(c.pan - 0x40) / 64.0f;
}

int AudioEngine::play_on_channels(const std::string& name, int pan128, int vol127, int first, int last, int mode) {
    // FUN_0046f210 (0x46f210.c:20-50)
    if (muted_ || name.empty()) return -1;
    const std::string key = sample_stem(name);
    const AudioClip* clip = find_wav(key);
    if (!clip && initialized_) return -1;                         // 0x46f170: sample index out of range
    if (last < first) last = first;
    if (first >= kNumChannels || last >= kNumChannels || first < 0) return -1;
    int best = -1;
    int min_vol = 0xff;
    for (int ch = first; ch <= last; ++ch) {
        if (!channel_playing(ch)) {                               // .c:29-33 status & 4 == 0
            start_channel(ch, key, clip, pan128, vol127, false);
            return ch;
        }
        if (ch_[ch].vol < min_vol) {                              // .c:34-38 strict `<`: lowest channel of equals
            min_vol = ch_[ch].vol;
            best = ch;
        }
    }
    if (mode != 1 && best >= 0 && (min_vol < vol127 || mode == 0)) {   // .c:42 local_4 < param_3 (F14)
        start_channel(best, key, clip, pan128, vol127, false);
        return best;
    }
    return -1;
}

void AudioEngine::play_positional(const std::string& name, int pan128, int base_vol) {
    // 0x46f540.c:56-57: (base * DAT_004e5fc4) / 100, channels 1..5, steal only a strictly quieter one.
    const int vol = (base_vol * sfx_vol_) / 100;
    play_on_channels(name, pan128, vol, 1, 5, 2);
}

void AudioEngine::play_ui_click_sfx(const std::string& name, bool in_game) {
    // 0x4762f0.c:104-112: volume DAT_004e5fc4 when DAT_004dfb08 == 2 (in game), else a fixed 100; 0x46f210(id, 0x40,
    // vol, 0, 5, 0) - any channel, always steals the quietest.
    play_on_channels(name, 0x40, in_game ? sfx_vol_ : 100, 0, 5, 0);
}

bool AudioEngine::ring_push(int p, const std::string& key) {
    // 0x46f770.c:9-18
    const uint32_t nh = (ring_head_[p] + 1) % kRingSlots;
    if (nh == ring_tail_[p]) return false;
    ring_[p][ring_head_[p]] = key;
    ring_head_[p] = nh;
    return true;
}

bool AudioEngine::ring_contains(int p, const std::string& key) const {
    // 0x46f700.c:9-22
    for (uint32_t i = ring_tail_[p]; i != ring_head_[p]; i = (i + 1) % kRingSlots) {
        if (ring_[p][i] == key) return true;
    }
    return false;
}

bool AudioEngine::ring_pop(std::string& out) {
    // 0x46f7d0.c:6-17: priority ring 1 first, then ring 0
    for (int p = 1; p >= 0; --p) {
        if (!ring_empty(p)) {
            out = ring_[p][ring_tail_[p]];
            ring_tail_[p] = (ring_tail_[p] + 1) % kRingSlots;
            return true;
        }
    }
    return false;
}

size_t AudioEngine::ring_count(int priority) const {
    const int p = priority ? 1 : 0;
    return (ring_head_[p] + kRingSlots - ring_tail_[p]) % kRingSlots;
}

void AudioEngine::play_sample(const std::string& name, bool forced, uint32_t cooldown, int priority) {
    // FUN_0046f820(id, forced, cooldown, priority) - disasm 0x46f820-0x46f8fc
    if (muted_ || name.empty()) return;
    const std::string key = sample_stem(name);
    if (to_upper(name).find(".WAV") != std::string::npos) wav_hint_.insert(key);
    const int p = priority ? 1 : 0;                               // 0x46f770: priority > 1 is an error
    if (cooldown != 0) {                                          // 0x46f837-0x46f85a
        uint32_t& last = last_request_tick_[key];
        if (last != 0 && last + cooldown > sample_clock_) return;   // ja: drop
        last = sample_clock_;                                     // stamped before the ring checks (Q5)
    }
    const bool ch0_busy = channel_playing(0);                     // AIL_sample_status(ch0) & 4
    if (!forced) {
        if (!ring_empty(0) || !ring_empty(1)) return;             // 0x46f865 0x46f6e0: both rings empty
        if (ch0_busy && (key == kMoneyTick || ch_[0].key == kMoneyTick)) return;   // 0x46f886-0x46f8ad
        ring_push(p, key);
        return;
    }
    if (ch0_busy && ch_[0].key == key) return;                    // 0x46f8c0-0x46f8dc
    if (ring_contains(p, key)) return;                            // 0x46f8e4 0x46f700
    ring_push(p, key);
}

void AudioEngine::pump_speech() {
    // FUN_0046faa0 (0x46faa0.c:16-70), once per main-loop pass
    if (speech_busy_ && !channel_playing(0)) speech_busy_ = false;   // .c:58-68 status & 4 == 0
    if (speech_busy_ || (ring_empty(0) && ring_empty(1))) return;    // .c:18 0x46f6e0 / DAT_0079562c
    std::string key;
    if (!ring_pop(key)) return;
    speech_busy_ = true;                                          // .c:30
    if (const AudioClip* aud = find_aud(key)) {                   // .c:21-27 GameSFX\<file>.AUD
        start_channel(0, key, aud, 0x40, sfx_vol_, true);         // .c:43-46 centred, AIL volume DAT_004e5fc4
        return;
    }
    const AudioClip* wav = find_wav(key);
    if (wav || !initialized_) {
        // .c:31-33: no .AUD - the SOUND.RS wave on ch0, 0x46f210(id, 0x40, SFXVolume, 0, 0, 0)
        start_channel(0, key, wav, 0x40, sfx_vol_, !wav && wav_hint_.count(key) == 0);
    }
}

void AudioEngine::clear_eva_queue() {
    // 0x46f980: 0x46f6a0 (both rings head = tail = 0) and DAT_0079562c = 0
    ring_head_[0] = ring_head_[1] = ring_tail_[0] = ring_tail_[1] = 0;
    speech_busy_ = false;
}

bool AudioEngine::is_speech_playing() const {
    return speech_busy_ || channel_playing(0) || !ring_empty(0) || !ring_empty(1);
}

void AudioEngine::step_headless_speech(double dt_ms) {
    if (!initialized_ && dt_ms > 0.0) {
        for (auto& c : ch_) {
            if (c.active) {
                c.headless_rem_ms = std::max(0.0, c.headless_rem_ms - dt_ms);
                if (c.headless_rem_ms <= 0.0) c.active = false;
            }
        }
    }
    if (!initialized_) pump_speech();
}

// Q3: the Miles pan law is not known; linear balance around 0x40.
static void compute_miles_pan_gains(int pan128, float& out_l, float& out_r) {
    const float p = std::clamp(static_cast<float>(pan128 - 0x40) / 64.0f, -1.0f, 1.0f);
    if (p <= 0.0f) {
        out_l = 1.0f;
        out_r = std::clamp(1.0f + p, 0.0f, 1.0f);
    } else {
        out_l = std::clamp(1.0f - p, 0.0f, 1.0f);
        out_r = 1.0f;
    }
}

bool AudioEngine::is_sfx_playing(const std::string& name) const {
    if (name.empty()) return false;
    const std::string key = sample_stem(name);
    for (int i = 0; i < kNumChannels; ++i) {
        if (ch_[i].key == key && channel_playing(i)) return true;
    }
    return false;
}

uint32_t AudioEngine::audio_rand() {
    rng_state_ = rng_state_ * 0x343fdu + 0x269ec3u;
    return (rng_state_ >> 16) & 0x7fffu;
}

void AudioEngine::play_music_track(int index) {
    if (music_files_.empty()) return;
    current_track_idx_ = ((index % static_cast<int>(music_files_.size())) + static_cast<int>(music_files_.size()))
                         % static_cast<int>(music_files_.size());
    AudioClip track;
    if (decode_westwood_aud(music_files_[current_track_idx_], track)) {
        music_step_ = static_cast<double>(track.sample_rate) / static_cast<double>(Impl::kOutRate);
        current_music_ = std::move(track);
        music_pos_ = 0;
        music_pos_f_ = 0.0;
        std::printf("AudioEngine: playing track [%d] %s (%zu samples)\n",
                    current_track_idx_, current_track_name().c_str(), current_music_.pcm.size());
    } else {
        current_music_.pcm.clear();
        music_pos_f_ = 0.0;
    }
}

void AudioEngine::play_music_by_name(const std::string& stem) {
    combat_mode_ = false;
    play_music_named(stem);
}

void AudioEngine::play_music_named(const std::string& stem) {
    std::string target = to_upper(stem);
    if (target.size() > 4 && target.substr(target.size() - 4) == ".AUD") {
        target.resize(target.size() - 4);
    }
    for (size_t i = 0; i < music_files_.size(); ++i) {
        const std::string cur = to_upper(std::filesystem::path(music_files_[i]).stem().string());
        if (cur == target) {
            if (static_cast<int>(i) == current_track_idx_ && !current_music_.pcm.empty()) return;
            play_music_track(static_cast<int>(i));
            return;
        }
    }
}

std::vector<std::string> AudioEngine::combat_candidates() const {
    std::vector<std::string> out;
    for (const auto& f : music_files_) {
        const std::string stem = std::filesystem::path(f).stem().string();
        if (is_house_combat_track(player_house_, stem)) out.push_back(to_upper(stem));
    }
    return out;
}

void AudioEngine::pick_random_any_track() {
    // 0x8d4810 / 0x8d4700: every *.aud except SCORE.AUD and OPTIONS.AUD (at most 0x80), index rand % count.
    // [bridge] the original reads the sim RNG state DAT_004ed870; an audio-local LCG keeps sim_rand untouched.
    std::vector<int> pool;
    for (size_t i = 0; i < music_files_.size() && pool.size() < 0x80; ++i) {
        const std::string nm = to_upper(std::filesystem::path(music_files_[i]).stem().string());
        if (nm != "SCORE" && nm != "OPTIONS") pool.push_back(static_cast<int>(i));
    }
    if (pool.empty()) return;
    play_music_track(pool[audio_rand() % pool.size()]);
}

void AudioEngine::pick_combat_track() {
    // 0x481490: random filtered track, re-rolled while it equals the current one; none -> 0x8d4a40 -> 0x8d4810.
    // [bridge] the original draws with sim_rand (0x4b1810, lines 0x22c0/0x22c2); an audio-local LCG keeps the
    // simulation RNG stream independent of the music.
    std::vector<int> pool;
    for (size_t i = 0; i < music_files_.size(); ++i) {
        if (is_house_combat_track(player_house_, std::filesystem::path(music_files_[i]).stem().string())) {
            pool.push_back(static_cast<int>(i));
        }
    }
    if (pool.empty()) {
        pick_random_any_track();
        return;
    }
    int pick = pool[audio_rand() % pool.size()];
    for (int guard = 0; pool.size() > 1 && pick == current_track_idx_ && guard < 64; ++guard) {
        pick = pool[audio_rand() % pool.size()];
    }
    play_music_track(pick);
}

void AudioEngine::play_combat_music(const std::string& preferred_mission_track) {
    // 0x8d4860.c:38-58
    if (music_files_.empty()) return;
    music_random_all_ = (preferred_mission_track == "*");         // DAT_0099c0e0
    if (music_random_all_) {
        pick_random_any_track();
        combat_mode_ = true;
        return;
    }
    if (!preferred_mission_track.empty()) {
        const int prev_idx = current_track_idx_;
        play_music_named(preferred_mission_track);
        if (current_track_idx_ != prev_idx ||
            to_upper(current_track_name()) == sample_stem(std::filesystem::path(preferred_mission_track).filename().string())) {
            combat_mode_ = true;
            return;
        }
    }
    pick_combat_track();
    combat_mode_ = true;
}

void AudioEngine::stop_music() {
    current_music_.pcm.clear();
    music_pos_ = 0;
    music_pos_f_ = 0.0;
}

void AudioEngine::next_music_track() {
    if (music_files_.empty()) return;
    const std::string cur_nm = to_upper(current_track_name());
    if (repeat_track_ || cur_nm == "OPTIONS" || cur_nm == "SCORE" || (cur_nm == "PLOTTING" && !combat_mode_)) {
        // menu themes loop (0x46ffea outside the game), as does an explicit Repeat Track
        music_pos_ = 0;
        music_pos_f_ = 0.0;
        return;
    }
    if (music_random_all_) {                                      // 0x8d4980: DAT_0099c0e0 && in game
        pick_random_any_track();
        return;
    }
    pick_combat_track();                                          // 0x46ffea -> DAT_00795600 -> 0x481460
}

void AudioEngine::toggle_mute() {
    muted_ = !muted_;
}

std::string AudioEngine::current_track_name() const {
    if (current_track_idx_ < 0 || current_track_idx_ >= static_cast<int>(music_files_.size())) {
        return "";
    }
    return std::filesystem::path(music_files_[current_track_idx_]).stem().string();
}

std::vector<std::string> AudioEngine::music_track_names() const {
    std::vector<std::string> names;
    names.reserve(music_files_.size());
    for (const auto& f : music_files_) {
        names.push_back(std::filesystem::path(f).stem().string());
    }
    return names;
}

void AudioEngine::update() {
    if (!initialized_ || !impl_ || !impl_->stream) return;
    pump_speech();   // 0x46faa0 once per main-loop pass

    // Keep ~100ms queued in 44.1 kHz stereo SDL audio stream (4410 frames * 4 bytes = 17,640 bytes)
    constexpr int kTargetQueuedBytes = 4410 * 4;
    constexpr int kChunkFrames = 512;
    int16_t mix_buf[kChunkFrames * 2];

    const float music_gain = static_cast<float>(music_vol_) / 127.0f;   // 0x4700b0: AIL volume = MusicVolume (F3)
    while (SDL_GetAudioStreamQueued(impl_->stream) < kTargetQueuedBytes) {
        if (muted_) {
            std::memset(mix_buf, 0, sizeof(mix_buf));
        } else {
            float gl[kNumChannels], gr[kNumChannels];
            for (int v = 0; v < kNumChannels; ++v) {
                compute_miles_pan_gains(ch_[v].pan, gl[v], gr[v]);
                const float g = static_cast<float>(ch_[v].vol) / 127.0f;
                gl[v] *= g;
                gr[v] *= g;
            }
            for (int i = 0; i < kChunkFrames; ++i) {
                float acc_l = 0.0f;
                float acc_r = 0.0f;
                if (!current_music_.pcm.empty()) {
                    float ml = 0.0f, mr = 0.0f;
                    sample_clip_stereo_linear(current_music_, music_pos_f_, ml, mr);
                    acc_l += ml * music_gain;
                    acc_r += mr * music_gain;
                    music_pos_f_ += music_step_;
                    if (music_pos_f_ >= static_cast<double>(clip_frames(current_music_))) {
                        next_music_track();
                    }
                }
                for (int v = 0; v < kNumChannels; ++v) {
                    auto& vc = ch_[v];
                    if (!vc.active || !vc.clip) continue;
                    if (vc.pos >= static_cast<double>(clip_frames(*vc.clip))) {
                        vc.active = false;
                        continue;
                    }
                    float sl = 0.0f, sr = 0.0f;
                    sample_clip_stereo_linear(*vc.clip, vc.pos, sl, sr);
                    acc_l += sl * gl[v];
                    acc_r += sr * gr[v];
                    vc.pos += vc.step;
                }
                mix_buf[i * 2]     = static_cast<int16_t>(std::clamp(acc_l, -32767.0f, 32767.0f));
                mix_buf[i * 2 + 1] = static_cast<int16_t>(std::clamp(acc_r, -32767.0f, 32767.0f));
            }
        }
        SDL_PutAudioStreamData(impl_->stream, mix_buf, sizeof(mix_buf));
    }
}

}  // namespace d2k
