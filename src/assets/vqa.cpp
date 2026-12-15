#include "assets/vqa.h"

#include <algorithm>
#include <cstring>
#include <fstream>

namespace d2k {

namespace {

uint32_t read_be32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

uint16_t read_le16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
}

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

// Westwood WS-ADPCM tables from DUNE2000.DAT (0x4b0652 & 0x4b0656 in FUN_004b0480)
constexpr int kWsTable2[4] = { -2, -1, 0, 1 };
constexpr int kWsTable4[16] = { -9, -8, -6, -5, -4, -3, -2, -1, 0, 1, 2, 3, 4, 5, 6, 8 };

inline int16_t decode_ima_nibble(uint8_t nib, int& sample, int& step_index) {
    const int step = kImaStepTable[std::clamp(step_index, 0, 88)];
    int delta = step >> 3;
    if (nib & 1) delta += step >> 2;
    if (nib & 2) delta += step >> 1;
    if (nib & 4) delta += step;
    if (nib & 8) sample -= delta;
    else         sample += delta;
    sample = std::clamp(sample, -32768, 32767);
    step_index = std::clamp(step_index + kImaIndexAdjust[nib & 7], 0, 88);
    return static_cast<int16_t>(sample);
}

}  // namespace

void VqaPlayer::decode_lcw(const uint8_t* src, size_t src_len, std::vector<uint8_t>& dst) {
    dst.clear();
    if (!src || src_len == 0) return;

    // Port of FUN_004b02eb (0x4b02eb.c:28):
    // Leading 0x00 byte switches medium (0xC0..0xFD) and long (0xFF) back-references to relative offsets
    bool relative_mode = false;
    size_t sp = 0;
    if (src[0] == 0x00) {
        relative_mode = true;
        sp = 1;
    }

    while (sp < src_len) {
        const uint8_t cmd = src[sp++];
        if (cmd == 0x80) break;  // end marker
        if ((cmd & 0x80) == 0) {
            // Short relative copy
            if (sp >= src_len) break;
            const uint8_t b2 = src[sp++];
            const size_t count = ((cmd >> 4) & 7) + 3;
            const size_t rel = ((static_cast<size_t>(cmd & 0x0F) << 8) | b2);
            if (rel == 0 || rel > dst.size()) break;
            const size_t from = dst.size() - rel;
            for (size_t i = 0; i < count; ++i) dst.push_back(dst[from + i]);
        } else if ((cmd & 0x40) == 0) {
            // Raw literal run
            const size_t count = cmd & 0x3F;
            if (sp + count > src_len) break;
            dst.insert(dst.end(), src + sp, src + sp + count);
            sp += count;
        } else if (cmd == 0xFE) {
            // Long RLE fill
            if (sp + 3 > src_len) break;
            const uint16_t count = read_le16(src + sp);
            const uint8_t val = src[sp + 2];
            sp += 3;
            dst.insert(dst.end(), count, val);
        } else if (cmd == 0xFF) {
            // Long copy (relative when src[0]==0, absolute otherwise)
            if (sp + 4 > src_len) break;
            const uint16_t count = read_le16(src + sp);
            const uint16_t off = read_le16(src + sp + 2);
            sp += 4;
            if (relative_mode) {
                if (off == 0 || off > dst.size()) break;
                const size_t from = dst.size() - off;
                for (size_t i = 0; i < count; ++i) dst.push_back(dst[from + i]);
            } else {
                for (size_t i = 0; i < count; ++i) {
                    dst.push_back((off + i < dst.size()) ? dst[off + i] : 0);
                }
            }
        } else {
            // Medium copy (relative when src[0]==0, absolute otherwise)
            if (sp + 2 > src_len) break;
            const size_t count = (cmd & 0x3F) + 3;
            const uint16_t off = read_le16(src + sp);
            sp += 2;
            if (relative_mode) {
                if (off == 0 || off > dst.size()) break;
                const size_t from = dst.size() - off;
                for (size_t i = 0; i < count; ++i) dst.push_back(dst[from + i]);
            } else {
                for (size_t i = 0; i < count; ++i) {
                    dst.push_back((off + i < dst.size()) ? dst[off + i] : 0);
                }
            }
        }
    }
}

bool VqaPlayer::open(const std::string& path) {
    close();
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return false;
    const size_t sz = static_cast<size_t>(f.tellg());
    if (sz < 54) return false;  // Gracefully skip Gruntmods 0-byte placeholders
    f.seekg(0);

    std::vector<uint8_t> buf(sz);
    if (!f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(sz))) return false;
    return open_memory(buf.data(), buf.size());
}

bool VqaPlayer::open_memory(const uint8_t* data, size_t sz) {
    close();
    if (!data || sz < 54) return false;
    if (std::memcmp(data, "FORM", 4) != 0 || std::memcmp(data + 8, "WVQA", 4) != 0) {
        return false;
    }
    file_buf_.assign(data, data + sz);

    pos_ = 12;
    while (pos_ + 8 <= sz) {
        const char* tag = reinterpret_cast<const char*>(file_buf_.data() + pos_);
        const uint32_t csz = read_be32(file_buf_.data() + pos_ + 4);
        pos_ += 8;
        if (pos_ + csz > sz) break;
        if (std::memcmp(tag, "VQHD", 4) == 0 && csz >= 40) {
            // VQHD struct layout (0x4ac200.c & 0x4ab0c0.c & 0x4a7890.c)
            const uint8_t* h = file_buf_.data() + pos_;
            version_ = read_le16(h + 0);
            flags_ = read_le16(h + 2);
            num_frames_ = read_le16(h + 4);
            width_ = read_le16(h + 6);
            height_ = read_le16(h + 8);
            blk_w_ = std::max<int>(1, h[10]);
            blk_h_ = std::max<int>(1, h[11]);
            fps_ = std::max<int>(1, h[12]);
            cb_parts_ = h[13];

            has_audio_ = (flags_ & 0x01u) != 0;
            if (version_ < 2) {
                snd_rate_ = 22050;
                snd_channels_ = 1;
                snd_bits_ = 8;
            } else {
                const uint16_t r = read_le16(h + 24);
                snd_rate_ = (r > 0) ? r : 22050;
                snd_channels_ = std::clamp<int>(h[26] ? h[26] : 1, 1, 2);
                snd_bits_ = (h[27] == 8 || h[27] == 16) ? h[27] : 16;
            }

            color_mode_ = (csz >= 33) ? h[32] : 0;
            if (color_mode_ == 0 && (version_ >= 3 || (flags_ & 0x10u) != 0)) {
                color_mode_ = 1;
            }

            pos_ += csz + (csz & 1);
            open_ = (width_ > 0 && height_ > 0 && num_frames_ > 0);
            if (open_) {
                frame_rgb555_.assign(static_cast<size_t>(width_) * height_, 0);
            }
            return open_;
        }
        pos_ += csz + (csz & 1);
    }
    return false;
}

void VqaPlayer::close() {
    open_ = false;
    version_ = 2;
    flags_ = 0;
    color_mode_ = 0;
    width_ = 0;
    height_ = 0;
    num_frames_ = 0;
    cur_frame_ = 0;
    has_audio_ = false;
    ima_sample_[0] = ima_sample_[1] = 0;
    ima_step_[0] = ima_step_[1] = 0;
    file_buf_.clear();
    codebook_.clear();
    next_codebook_.clear();
    cbp_accum_count_ = 0;
    cbp_compressed_ = false;
    frame_rgb555_.clear();
}

void VqaPlayer::decode_sn2j(const uint8_t* src, size_t len) {
    // Port of FUN_004ab010 (0x4ab010.c:28-37)
    if (len >= 6) {
        ima_step_[0] = std::clamp<int>(read_le16(src + 0), 0, 88);
        int32_t s0 = 0;
        std::memcpy(&s0, src + 2, 4);
        ima_sample_[0] = std::clamp<int>(s0, -32768, 32767);
    }
    if (snd_channels_ == 2 && len >= 12) {
        ima_step_[1] = std::clamp<int>(read_le16(src + 6), 0, 88);
        int32_t s1 = 0;
        std::memcpy(&s1, src + 8, 4);
        ima_sample_[1] = std::clamp<int>(s1, -32768, 32767);
    }
}

void VqaPlayer::decode_snd0(const uint8_t* src, size_t len, std::vector<int16_t>& out_pcm) {
    // Port of FUN_004aabf0 (raw 8-bit unsigned or 16-bit signed PCM)
    if (snd_bits_ == 8) {
        out_pcm.reserve(out_pcm.size() + len);
        for (size_t i = 0; i < len; ++i) {
            out_pcm.push_back(static_cast<int16_t>((static_cast<int>(src[i]) - 128) << 8));
        }
    } else {
        const size_t n = len / 2;
        out_pcm.reserve(out_pcm.size() + n);
        for (size_t i = 0; i < n; ++i) {
            out_pcm.push_back(static_cast<int16_t>(read_le16(src + i * 2)));
        }
    }
}

void VqaPlayer::decode_snd1(const uint8_t* src, size_t len, std::vector<int16_t>& out_pcm) {
    // Port of FUN_004aacd0 + FUN_004b0480 (Westwood 8-bit WS-ADPCM)
    if (len < 4) return;
    const uint16_t out_bytes = read_le16(src + 0);
    const uint16_t comp_bytes = read_le16(src + 2);
    const uint8_t* sp = src + 4;
    const size_t avail = std::min<size_t>(len - 4, comp_bytes);

    if (out_bytes == comp_bytes) {
        for (size_t i = 0; i < avail; ++i) {
            out_pcm.push_back(static_cast<int16_t>((static_cast<int>(sp[i]) - 128) << 8));
        }
        return;
    }

    int cur = 0x80;
    size_t p = 0;
    int rem = out_bytes;
    while (rem > 0 && p < avail) {
        const uint8_t cmd = sp[p++];
        const uint8_t op = cmd >> 6;
        const uint8_t cnt = cmd & 0x3F;
        if (op == 2) {
            if ((cnt & 0x20) == 0) {
                const int n = std::min<int>(cnt + 1, rem);
                for (int i = 0; i < n && p < avail; ++i) {
                    cur = sp[p++];
                    out_pcm.push_back(static_cast<int16_t>((cur - 128) << 8));
                    --rem;
                }
            } else {
                const int delta = static_cast<int>(static_cast<int8_t>(cnt << 3) >> 3);
                cur = std::clamp(cur + delta, 0, 255);
                out_pcm.push_back(static_cast<int16_t>((cur - 128) << 8));
                --rem;
            }
        } else if (op == 1) {
            const int n = cnt + 1;
            for (int i = 0; i < n && rem > 0 && p < avail; ++i) {
                const uint8_t b = sp[p++];
                cur = std::clamp(cur + kWsTable4[b & 0x0F], 0, 255);
                out_pcm.push_back(static_cast<int16_t>((cur - 128) << 8));
                if (--rem <= 0) break;
                cur = std::clamp(cur + kWsTable4[(b >> 4) & 0x0F], 0, 255);
                out_pcm.push_back(static_cast<int16_t>((cur - 128) << 8));
                --rem;
            }
        } else if (op == 0) {
            const int n = cnt + 1;
            for (int i = 0; i < n && rem > 0 && p < avail; ++i) {
                const uint8_t b = sp[p++];
                for (int s = 0; s < 4 && rem > 0; ++s) {
                    cur = std::clamp(cur + kWsTable2[(b >> (s * 2)) & 3], 0, 255);
                    out_pcm.push_back(static_cast<int16_t>((cur - 128) << 8));
                    --rem;
                }
            }
        } else {
            const int n = std::min<int>(cnt + 1, rem);
            for (int i = 0; i < n; ++i) {
                out_pcm.push_back(static_cast<int16_t>((cur - 128) << 8));
            }
            rem -= n;
        }
    }
}

void VqaPlayer::decode_snd2(const uint8_t* src, size_t len, std::vector<int16_t>& out_pcm) {
    // Port of FUN_004aae90 + FUN_004af671 (16-bit IMA-ADPCM mono & stereo!)
    if (snd_channels_ == 2) {
        // Westwood stereo IMA-ADPCM interleaves 4 bytes (8 nibbles) Left, 4 bytes (8 nibbles) Right
        size_t p = 0;
        while (p + 8 <= len) {
            int16_t left[8], right[8];
            for (int i = 0; i < 4; ++i) {
                const uint8_t bl = src[p + i];
                left[i * 2 + 0] = decode_ima_nibble(bl & 0x0F, ima_sample_[0], ima_step_[0]);
                left[i * 2 + 1] = decode_ima_nibble((bl >> 4) & 0x0F, ima_sample_[0], ima_step_[0]);
                const uint8_t br = src[p + 4 + i];
                right[i * 2 + 0] = decode_ima_nibble(br & 0x0F, ima_sample_[1], ima_step_[1]);
                right[i * 2 + 1] = decode_ima_nibble((br >> 4) & 0x0F, ima_sample_[1], ima_step_[1]);
            }
            for (int i = 0; i < 8; ++i) {
                out_pcm.push_back(left[i]);
                out_pcm.push_back(right[i]);
            }
            p += 8;
        }
    } else {
        out_pcm.reserve(out_pcm.size() + len * 2);
        for (size_t i = 0; i < len; ++i) {
            const uint8_t b = src[i];
            out_pcm.push_back(decode_ima_nibble(b & 0x0F, ima_sample_[0], ima_step_[0]));
            out_pcm.push_back(decode_ima_nibble((b >> 4) & 0x0F, ima_sample_[0], ima_step_[0]));
        }
    }
}

void VqaPlayer::render_vpt_paletted(const std::vector<uint8_t>& vpt, bool is_vptr) {
    const int bw_cnt = width_ / blk_w_;
    const int bh_cnt = height_ / blk_h_;
    const size_t nblocks = static_cast<size_t>(bw_cnt) * bh_cnt;
    const size_t blk_sz = static_cast<size_t>(blk_w_) * blk_h_;

    auto draw_block_cb = [&](size_t bi, size_t cb_idx) {
        if (bi >= nblocks) return;
        const int bx = static_cast<int>(bi % bw_cnt);
        const int by = static_cast<int>(bi / bw_cnt);
        const size_t cb_off = cb_idx * blk_sz;
        if (cb_off + blk_sz > codebook_.size()) return;
        for (int py = 0; py < blk_h_; ++py) {
            for (int px = 0; px < blk_w_; ++px) {
                const uint8_t idx = codebook_[cb_off + py * blk_w_ + px];
                frame_rgb555_[(by * blk_h_ + py) * width_ + (bx * blk_w_ + px)] = palette_[idx];
            }
        }
    };
    auto draw_block_solid = [&](size_t bi, uint16_t col) {
        if (bi >= nblocks) return;
        const int bx = static_cast<int>(bi % bw_cnt);
        const int by = static_cast<int>(bi / bw_cnt);
        for (int py = 0; py < blk_h_; ++py) {
            for (int px = 0; px < blk_w_; ++px) {
                frame_rgb555_[(by * blk_h_ + py) * width_ + (bx * blk_w_ + px)] = col;
            }
        }
    };

    if (!is_vptr) {
        if (vpt.size() < nblocks * 2) return;
        const uint8_t fill_hi = (blk_h_ == 4) ? 0xFFu : 0x0Fu;
        for (size_t bi = 0; bi < nblocks; ++bi) {
            const uint8_t lo = vpt[bi];
            const uint8_t hi = vpt[nblocks + bi];
            if (hi == fill_hi) {
                draw_block_solid(bi, palette_[lo]);
            } else {
                draw_block_cb(bi, (static_cast<size_t>(hi) << 8) | lo);
            }
        }
    } else {
        size_t sp = 0, bi = 0;
        while (sp + 2 <= vpt.size() && bi < nblocks) {
            const uint16_t cmd = read_le16(vpt.data() + sp);
            sp += 2;
            const uint16_t op = cmd & 0xE000u;
            const uint16_t arg = cmd & 0x1FFFu;
            if (op == 0x0000u) {
                bi += (cmd & 0x1FFFu);
            } else if (op == 0x2000u) {
                const size_t cnt = ((cmd >> 8) & 0x1Fu) + 1;
                const size_t cb = cmd & 0xFFu;
                for (size_t k = 0; k < cnt && bi < nblocks; ++k) draw_block_cb(bi++, cb);
            } else if (op == 0x6000u) {
                draw_block_cb(bi++, arg);
            } else if (op == 0xA000u && sp < vpt.size()) {
                const size_t cnt = vpt[sp++];
                for (size_t k = 0; k < cnt && bi < nblocks; ++k) draw_block_cb(bi++, arg);
            }
        }
    }
}

void VqaPlayer::render_vpt_hicolor_m1(const std::vector<uint8_t>& vpt, bool is_vptr) {
    // Port of FUN_004a6818 (VPTD/VPTK) + LAB_004ae8e0 (VPTR/VPRZ 15-bit HiColor!)
    const int bw_cnt = width_ / blk_w_;
    const int bh_cnt = height_ / blk_h_;
    const size_t nblocks = static_cast<size_t>(bw_cnt) * bh_cnt;
    const size_t blk_pixels = static_cast<size_t>(blk_w_) * blk_h_;
    const size_t blk_bytes = blk_pixels * 2;

    auto draw_cb = [&](size_t bi, size_t cb_idx, bool keyed) {
        if (bi >= nblocks) return;
        const size_t cb_off = cb_idx * blk_bytes;
        if (cb_off + blk_bytes > codebook_.size()) return;
        const int bx = static_cast<int>(bi % bw_cnt);
        const int by = static_cast<int>(bi / bw_cnt);
        for (int py = 0; py < blk_h_; ++py) {
            for (int px = 0; px < blk_w_; ++px) {
                const uint16_t c = read_le16(codebook_.data() + cb_off + (py * blk_w_ + px) * 2);
                if (keyed && (c & 0x8000u) != 0) continue;
                frame_rgb555_[(by * blk_h_ + py) * width_ + (bx * blk_w_ + px)] = c & 0x7FFFu;
            }
        }
    };
    auto draw_solid = [&](size_t bi, uint16_t col) {
        if (bi >= nblocks) return;
        const int bx = static_cast<int>(bi % bw_cnt);
        const int by = static_cast<int>(bi / bw_cnt);
        const uint16_t c = col & 0x7FFFu;
        for (int py = 0; py < blk_h_; ++py) {
            for (int px = 0; px < blk_w_; ++px) {
                frame_rgb555_[(by * blk_h_ + py) * width_ + (bx * blk_w_ + px)] = c;
            }
        }
    };

    if (!is_vptr) {
        if (vpt.size() < nblocks * 2) return;
        for (size_t bi = 0; bi < nblocks; ++bi) {
            const uint8_t lo = vpt[bi];
            const uint8_t hi = vpt[nblocks + bi];
            const uint16_t u16 = static_cast<uint16_t>((static_cast<uint16_t>(hi) << 8) | lo);
            if ((hi & 0x80u) != 0) {
                draw_solid(bi, u16 & 0x7FFFu);
            } else {
                draw_cb(bi, u16, false);
            }
        }
        return;
    }

    // LAB_004ae8e0 exact opcode stream:
    size_t sp = 0, bi = 0;
    while (sp + 2 <= vpt.size() && bi < nblocks) {
        const uint16_t cmd = read_le16(vpt.data() + sp);
        sp += 2;
        const uint16_t op = cmd & 0xF000u;
        const size_t cnt = cmd & 0x0FFFu;

        if (op == 0x0000u) {
            // Fill cnt blocks with 1 RGB555 color
            if (sp + 2 > vpt.size()) break;
            const uint16_t col = read_le16(vpt.data() + sp);
            sp += 2;
            for (size_t k = 0; k < cnt && bi < nblocks; ++k) draw_solid(bi++, col);
        } else if (op == 0x1000u) {
            // Skip cnt blocks (preserve previous frame)
            bi += cnt;
        } else if (op == 0x2000u) {
            // Repeat 1 codebook block cnt times (opaque)
            if (sp + 2 > vpt.size()) break;
            const uint16_t cb = read_le16(vpt.data() + sp);
            sp += 2;
            for (size_t k = 0; k < cnt && bi < nblocks; ++k) draw_cb(bi++, cb, false);
        } else if (op == 0x3000u) {
            // Repeat 1 codebook block cnt times (0x8000 transparent-keyed!)
            if (sp + 2 > vpt.size()) break;
            const uint16_t cb = read_le16(vpt.data() + sp);
            sp += 2;
            for (size_t k = 0; k < cnt && bi < nblocks; ++k) draw_cb(bi++, cb, true);
        } else if (op == 0x5000u) {
            // cnt distinct solid-color blocks
            for (size_t k = 0; k < cnt && bi < nblocks; ++k) {
                if (sp + 2 > vpt.size()) break;
                draw_solid(bi++, read_le16(vpt.data() + sp));
                sp += 2;
            }
        } else if (op == 0x6000u) {
            // cnt distinct opaque codebook blocks
            for (size_t k = 0; k < cnt && bi < nblocks; ++k) {
                if (sp + 2 > vpt.size()) break;
                draw_cb(bi++, read_le16(vpt.data() + sp), false);
                sp += 2;
            }
        } else if (op == 0x7000u) {
            // cnt distinct 0x8000-keyed codebook blocks
            for (size_t k = 0; k < cnt && bi < nblocks; ++k) {
                if (sp + 2 > vpt.size()) break;
                draw_cb(bi++, read_le16(vpt.data() + sp), true);
                sp += 2;
            }
        } else if ((cmd & 0x8000u) != 0) {
            // Direct single codebook block fallback (cmd & 0x7FFF) for alternate encoders
            draw_cb(bi++, cmd & 0x7FFFu, false);
        }
    }
}

void VqaPlayer::render_vpt_hicolor_m4(const std::vector<uint8_t>& vpt, bool is_vptr) {
    // Port of FUN_004aec80 / FUN_004af180 + LAB_004aedd0 (color_mode == 4)
    const int bw_cnt = width_ / blk_w_;
    const int bh_cnt = height_ / blk_h_;
    const size_t nblocks = static_cast<size_t>(bw_cnt) * bh_cnt;
    const size_t blk_bytes = static_cast<size_t>(blk_w_) * blk_h_ * 2;

    auto draw_cb = [&](size_t bi, size_t cb_idx, bool keyed) {
        if (bi >= nblocks) return;
        const size_t cb_off = cb_idx * blk_bytes;
        if (cb_off + blk_bytes > codebook_.size()) return;
        const int bx = static_cast<int>(bi % bw_cnt);
        const int by = static_cast<int>(bi / bw_cnt);
        for (int py = 0; py < blk_h_; ++py) {
            for (int px = 0; px < blk_w_; ++px) {
                const uint16_t c = read_le16(codebook_.data() + cb_off + (py * blk_w_ + px) * 2);
                if (keyed && c == 0x8000u) continue;
                frame_rgb555_[(by * blk_h_ + py) * width_ + (bx * blk_w_ + px)] = c & 0x7FFFu;
            }
        }
    };

    if (!is_vptr) {
        for (size_t bi = 0; bi < nblocks && (bi + 1) * 2 <= vpt.size(); ++bi) {
            const uint16_t u16 = read_le16(vpt.data() + bi * 2);
            const uint16_t op = u16 & 0xE000u;
            const size_t idx = u16 & 0x1FFFu;
            if (op == 0x0000u) draw_cb(bi, idx, false);
            else if (op == 0x2000u) draw_cb(bi, idx, true);
        }
        return;
    }

    size_t sp = 0, bi = 0;
    while (sp + 2 <= vpt.size() && bi < nblocks) {
        const uint16_t u16 = read_le16(vpt.data() + sp);
        sp += 2;
        const uint16_t op = u16 & 0xE000u;
        const size_t arg = u16 & 0x1FFFu;
        if (op == 0x0000u) {
            bi += (arg & 0xFFu);
        } else if (op == 0x2000u) {
            const size_t cnt = ((arg >> 7) & 0x3Eu) + 2;
            const size_t cb = arg & 0xFFu;
            for (size_t k = 0; k < cnt && bi < nblocks; ++k) draw_cb(bi++, cb, false);
        } else if (op == 0x4000u) {
            const size_t cnt = ((arg >> 7) & 0x3Eu) + 2;
            draw_cb(bi++, arg & 0xFFu, false);
            for (size_t k = 0; k < cnt && bi < nblocks && sp < vpt.size(); ++k) {
                draw_cb(bi++, vpt[sp++], false);
            }
        } else if (op == 0x6000u) {
            draw_cb(bi++, arg, false);
        } else if (op == 0x8000u) {
            draw_cb(bi++, arg, true);
        } else if (op == 0xA000u && sp < vpt.size()) {
            const size_t cnt = vpt[sp++];
            for (size_t k = 0; k < cnt && bi < nblocks; ++k) draw_cb(bi++, arg, false);
        } else if (op == 0xC000u && sp < vpt.size()) {
            const size_t cnt = vpt[sp++];
            for (size_t k = 0; k < cnt && bi < nblocks; ++k) draw_cb(bi++, arg, true);
        }
    }
}

bool VqaPlayer::next_frame(std::vector<uint16_t>& out_rgb555, int& out_w, int& out_h,
                           std::vector<int16_t>* out_audio_pcm) {
    if (!open_ || cur_frame_ >= num_frames_) return false;
    if (out_audio_pcm) out_audio_pcm->clear();
    const size_t sz = file_buf_.size();

    while (pos_ + 8 <= sz) {
        const char* tag = reinterpret_cast<const char*>(file_buf_.data() + pos_);
        const uint32_t csz = read_be32(file_buf_.data() + pos_ + 4);
        pos_ += 8;
        if (pos_ + csz > sz) return false;
        const uint8_t* cdata = file_buf_.data() + pos_;

        if (std::memcmp(tag, "SN2J", 4) == 0) {
            decode_sn2j(cdata, csz);
        } else if (std::memcmp(tag, "SND0", 4) == 0 || std::memcmp(tag, "SNA0", 4) == 0) {
            if (out_audio_pcm) decode_snd0(cdata, csz, *out_audio_pcm);
        } else if (std::memcmp(tag, "SND1", 4) == 0 || std::memcmp(tag, "SNA1", 4) == 0) {
            if (out_audio_pcm) decode_snd1(cdata, csz, *out_audio_pcm);
        } else if (std::memcmp(tag, "SND2", 4) == 0 || std::memcmp(tag, "SNA2", 4) == 0) {
            if (out_audio_pcm) decode_snd2(cdata, csz, *out_audio_pcm);
        } else if (std::memcmp(tag, "VQFR", 4) == 0 ||
                   std::memcmp(tag, "VQFK", 4) == 0 ||
                   std::memcmp(tag, "VQFL", 4) == 0) {
            const bool is_loop_cb_only = (std::memcmp(tag, "VQFL", 4) == 0);
            const size_t end = pos_ + csz;
            size_t p = pos_;
            std::vector<uint8_t> vpt;
            bool has_vpt = false;
            bool is_vptr = false;

            while (p + 8 <= end) {
                const char* stag = reinterpret_cast<const char*>(file_buf_.data() + p);
                const uint32_t ssz = read_be32(file_buf_.data() + p + 4);
                p += 8;
                if (p + ssz > end) break;
                const uint8_t* sdata = file_buf_.data() + p;

                if (std::memcmp(stag, "CPL0", 4) == 0) {
                    const int n = std::min<int>(256, static_cast<int>(ssz / 3));
                    for (int i = 0; i < n; ++i) {
                        const uint16_t r = (sdata[i * 3 + 0] >> 1) & 31;
                        const uint16_t g = (sdata[i * 3 + 1] >> 1) & 31;
                        const uint16_t b = (sdata[i * 3 + 2] >> 1) & 31;
                        palette_[i] = static_cast<uint16_t>((r << 10) | (g << 5) | b);
                    }
                } else if (std::memcmp(stag, "CPLZ", 4) == 0) {
                    std::vector<uint8_t> pal_raw;
                    decode_lcw(sdata, ssz, pal_raw);
                    const int n = std::min<int>(256, static_cast<int>(pal_raw.size() / 3));
                    for (int i = 0; i < n; ++i) {
                        const uint16_t r = (pal_raw[i * 3 + 0] >> 1) & 31;
                        const uint16_t g = (pal_raw[i * 3 + 1] >> 1) & 31;
                        const uint16_t b = (pal_raw[i * 3 + 2] >> 1) & 31;
                        palette_[i] = static_cast<uint16_t>((r << 10) | (g << 5) | b);
                    }
                } else if (std::memcmp(stag, "CBF0", 4) == 0) {
                    codebook_.assign(sdata, sdata + ssz);
                    next_codebook_.clear();
                    cbp_accum_count_ = 0;
                } else if (std::memcmp(stag, "CBFZ", 4) == 0) {
                    decode_lcw(sdata, ssz, codebook_);
                    next_codebook_.clear();
                    cbp_accum_count_ = 0;
                } else if (std::memcmp(stag, "CBP0", 4) == 0 || std::memcmp(stag, "CBPZ", 4) == 0) {
                    if (cbp_accum_count_ == 0) {
                        next_codebook_.clear();
                        cbp_compressed_ = (stag[3] == 'Z');
                    }
                    next_codebook_.insert(next_codebook_.end(), sdata, sdata + ssz);
                    ++cbp_accum_count_;
                } else if (std::memcmp(stag, "VPT0", 4) == 0 ||
                           std::memcmp(stag, "VPTD", 4) == 0 ||
                           std::memcmp(stag, "VPTK", 4) == 0) {
                    vpt.assign(sdata, sdata + ssz);
                    has_vpt = true;
                    is_vptr = false;
                } else if (std::memcmp(stag, "VPTZ", 4) == 0 ||
                           std::memcmp(stag, "VPDZ", 4) == 0 ||
                           std::memcmp(stag, "VPKZ", 4) == 0) {
                    decode_lcw(sdata, ssz, vpt);
                    has_vpt = true;
                    is_vptr = false;
                } else if (std::memcmp(stag, "VPTR", 4) == 0) {
                    vpt.assign(sdata, sdata + ssz);
                    has_vpt = true;
                    is_vptr = true;
                } else if (std::memcmp(stag, "VPRZ", 4) == 0) {
                    decode_lcw(sdata, ssz, vpt);
                    has_vpt = true;
                    is_vptr = true;
                }
                p += ssz + (ssz & 1);
            }

            pos_ += csz + (csz & 1);
            if (is_loop_cb_only && !has_vpt) {
                continue;
            }

            ++cur_frame_;
            if (has_vpt) {
                if (color_mode_ == 1) {
                    render_vpt_hicolor_m1(vpt, is_vptr);
                } else if (color_mode_ == 4) {
                    render_vpt_hicolor_m4(vpt, is_vptr);
                } else {
                    render_vpt_paletted(vpt, is_vptr);
                }
            }

            // Swap partial codebook once cb_parts chunks have accumulated (0x4aa770.c)
            if (cb_parts_ > 0 && cbp_accum_count_ >= cb_parts_) {
                if (cbp_compressed_) {
                    decode_lcw(next_codebook_.data(), next_codebook_.size(), codebook_);
                } else {
                    codebook_ = std::move(next_codebook_);
                }
                next_codebook_.clear();
                cbp_accum_count_ = 0;
            }

            out_w = width_;
            out_h = height_;
            out_rgb555 = frame_rgb555_;
            return true;
        }
        pos_ += csz + (csz & 1);
    }
    return false;
}

}  // namespace d2k
