#pragma once

#include "platform/video.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace d2k {

// Native Westwood .VQA cutscene decoder:
// - VQA v1/v2 8-bit paletted (CPL0/CPLZ + CBF0/CBFZ/CBP0/CBPZ + VPT0/VPTZ/VPTR/VPRZ)
// - VQA v3 15-bit HiColor (VQFK/VQFR/VQFL + CBF0/CBFZ/CBP0/CBPZ + VPTD/VPTK/VPTR/VPRZ color_mode 1 & 4)
// - Audio chunks: SND0 (raw 8/16-bit PCM), SND1 (Westwood WS-ADPCM), SND2 + SN2J (16-bit mono/stereo IMA-ADPCM)
class VqaPlayer {
public:
    bool open(const std::string& path);
    bool open_memory(const uint8_t* data, size_t size);
    void close();
    bool is_open() const { return open_; }

    // Advance one video frame; appends any interleaved audio samples decoded up to and including this frame
    // into out_audio_pcm (optional; pass nullptr if ignoring audio).
    bool next_frame(std::vector<uint16_t>& out_rgb555, int& out_w, int& out_h,
                    std::vector<int16_t>* out_audio_pcm = nullptr);

    int width() const { return width_; }
    int height() const { return height_; }
    int fps() const { return fps_; }
    int version() const { return version_; }
    int num_frames() const { return num_frames_; }
    bool has_audio() const { return has_audio_; }
    int audio_rate() const { return snd_rate_; }
    int audio_channels() const { return snd_channels_; }

    static void decode_lcw(const uint8_t* src, size_t src_len, std::vector<uint8_t>& dst);

private:
    void render_vpt_paletted(const std::vector<uint8_t>& vpt, bool is_vptr);
    void render_vpt_hicolor_m1(const std::vector<uint8_t>& vpt, bool is_vptr);
    void render_vpt_hicolor_m4(const std::vector<uint8_t>& vpt, bool is_vptr);
    void decode_snd0(const uint8_t* src, size_t len, std::vector<int16_t>& out_pcm);
    void decode_snd1(const uint8_t* src, size_t len, std::vector<int16_t>& out_pcm);
    void decode_snd2(const uint8_t* src, size_t len, std::vector<int16_t>& out_pcm);
    void decode_sn2j(const uint8_t* src, size_t len);

    bool open_ = false;
    int version_ = 2;
    uint16_t flags_ = 0;
    uint8_t color_mode_ = 0;  // 0=8-bit paletted, 1=15-bit HiColor M1 (0x4a6818/0x4ae8e0), 4=15-bit HiColor M4 (0x4aec80/0x4aedd0)
    int width_ = 0;
    int height_ = 0;
    int blk_w_ = 4;
    int blk_h_ = 2;
    int fps_ = 15;
    uint8_t cb_parts_ = 0;
    int num_frames_ = 0;
    int cur_frame_ = 0;

    bool has_audio_ = false;
    int snd_rate_ = 22050;
    int snd_channels_ = 1;
    int snd_bits_ = 16;
    int ima_sample_[2] = {0, 0};
    int ima_step_[2] = {0, 0};

    std::vector<uint8_t> file_buf_;
    size_t pos_ = 0;
    std::array<uint16_t, 256> palette_{};
    std::vector<uint8_t> codebook_;
    std::vector<uint8_t> next_codebook_;
    uint8_t cbp_accum_count_ = 0;
    bool cbp_compressed_ = false;
    std::vector<uint16_t> frame_rgb555_;
};

}  // namespace d2k
