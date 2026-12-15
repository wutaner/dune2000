#include "assets/font.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace d2k {

namespace {

uint16_t pack_rgb24_to_555(uint32_t rgb24) {
    const uint32_t r = ((rgb24 >> 16) & 0xFFu) >> 3;
    const uint32_t g = ((rgb24 >> 8) & 0xFFu) >> 3;
    const uint32_t b = (rgb24 & 0xFFu) >> 3;
    return static_cast<uint16_t>((r << 10) | (g << 5) | b);
}

}  // namespace

bool DuneFont::load(const std::string& fnt_path, const std::string& bin_map_path) {
    for (int i = 0; i < 256; ++i) char_map_[i] = static_cast<uint8_t>(i);
    if (!bin_map_path.empty()) {
        std::ifstream mf(bin_map_path, std::ios::binary);
        if (mf) {
            mf.read(reinterpret_cast<char*>(char_map_.data()), 256);
        }
    }

    std::ifstream f(fnt_path, std::ios::binary | std::ios::ate);
    if (!f) {
        std::fprintf(stderr, "DuneFont: failed to open %s\n", fnt_path.c_str());
        return false;
    }
    const size_t fsize = static_cast<size_t>(f.tellg());
    if (fsize < 0x408) return false;
    f.seekg(0);

    std::vector<uint8_t> buf(fsize);
    if (!f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(fsize))) {
        return false;
    }

    space_width_ = buf[1] ? buf[1] : 5;
    first_char_ = buf[2];
    char_spacing_ = buf[3];  // exact DAT_00513b23: 1 for FONT.FNT, 0 for FONTCOL.FNT
    height_ = buf[4] ? buf[4] : 14;
    max_pixel_index_ = 1;
    has_palette_ = false;
    base_palette_.fill(0);

    size_t pos = 0x408;
    for (int i = 0; i < 256; ++i) {
        if (pos + 8 > fsize) break;
        int32_t w = 0, h = 0;
        std::memcpy(&w, buf.data() + pos, 4);
        std::memcpy(&h, buf.data() + pos + 4, 4);
        pos += 8;
        glyphs_[i].width = 0;
        glyphs_[i].height = 0;
        glyphs_[i].pixels.clear();
        if (w > 0 && h > 0 && pos + static_cast<size_t>(w) * static_cast<size_t>(h) <= fsize) {
            glyphs_[i].width = w;
            glyphs_[i].height = h;
            glyphs_[i].pixels.assign(
                buf.begin() + static_cast<std::ptrdiff_t>(pos),
                buf.begin() + static_cast<std::ptrdiff_t>(pos + static_cast<size_t>(w) * h));
            for (uint8_t px : glyphs_[i].pixels) {
                if (px > max_pixel_index_) max_pixel_index_ = px;
            }
            pos += static_cast<size_t>(w) * static_cast<size_t>(h);
        }
    }

    // Automatically load matching .FPL palette if present alongside the .FNT (e.g. FONTCOL.FPL)
    std::filesystem::path p(fnt_path);
    std::filesystem::path dir = p.parent_path();
    std::string stem = p.stem().string();
    const std::string candidates[4] = {
        (dir / (stem + ".FPL")).string(),
        (dir / (stem + ".fpl")).string(),
        (dir / "FONTCOL.FPL").string(),
        (dir / "fontcol.fpl").string(),
    };
    if (max_pixel_index_ > 1) {
        for (const auto& cand : candidates) {
            std::error_code ec;
            if (std::filesystem::exists(cand, ec) && load_palette(cand)) {
                break;
            }
        }
    }
    return true;
}

bool DuneFont::load_palette(const std::string& fpl_path) {
    // Port of FUN_0042e1c0: reads 1024-byte RGBQUAD (.FPL) and packs first 16 entries to RGB555
    std::ifstream f(fpl_path, std::ios::binary);
    if (!f) return false;
    std::array<uint8_t, 1024> raw{};
    if (!f.read(reinterpret_cast<char*>(raw.data()), 64)) return false;
    for (int i = 0; i < 16; ++i) {
        const uint32_t b = raw[i * 4 + 0];
        const uint32_t g = raw[i * 4 + 1];
        const uint32_t r = raw[i * 4 + 2];
        base_palette_[i] = pack_rgb24_to_555((r << 16) | (g << 8) | b);
    }
    has_palette_ = true;
    return true;
}

int DuneFont::measure_text(const std::string& text) const {
    // Port of FUN_0042dfb0 using per-font char_spacing_ (1 for FONT.FNT, 0 for FONTCOL.FNT)
    int total = 0;
    bool last_was_glyph = false;
    for (unsigned char c : text) {
        const uint8_t mapped = char_map_[c];
        if (mapped == ' ') {
            total += space_width_;
            last_was_glyph = false;
            continue;
        }
        int idx = static_cast<int>(mapped) - first_char_;
        if (idx < 0 || idx >= 256 || glyphs_[idx].width <= 0) {
            total += space_width_;
            last_was_glyph = false;
        } else {
            total += glyphs_[idx].width + char_spacing_;
            last_was_glyph = true;
        }
    }
    return (total > 0 && last_was_glyph && char_spacing_ > 0) ? (total - char_spacing_) : total;
}

void DuneFont::draw_text(
    Framebuffer& fb,
    int x,
    int y,
    const std::string& text,
    uint16_t color_rgb555,
    const ClipRect& clip,
    bool drop_shadow
) const {
    if (max_pixel_index_ > 1) {
        // Multi-index font (FONTCOL.FNT): idx 1 is baked 1px black outline, idx 2..15 is fill
        draw_text_palette(fb, x, y, text, make_solid_palette(color_rgb555, 0x0000), clip);
        return;
    }

    uint16_t* dst = fb.pixels16();
    const int fbw = fb.width();
    const int fbh = fb.height();
    const int cx0 = std::max(0, clip.x0);
    const int cy0 = std::max(0, clip.y0);
    const int cx1 = std::min(fbw, clip.x1);
    const int cy1 = std::min(fbh, clip.y1);

    int pen_x = x;
    for (unsigned char c : text) {
        const uint8_t mapped = char_map_[c];
        if (mapped == ' ') {
            pen_x += space_width_;
            continue;
        }
        const int idx = static_cast<int>(mapped) - first_char_;
        if (idx < 0 || idx >= 256 || glyphs_[idx].width <= 0) {
            pen_x += space_width_;
            continue;
        }
        const auto& g = glyphs_[idx];
        for (int gy = 0; gy < g.height; ++gy) {
            const int py = y + gy;
            for (int gx = 0; gx < g.width; ++gx) {
                const uint8_t v = g.pixels[static_cast<size_t>(gy) * g.width + gx];
                if (v == 0) continue;
                const int px = pen_x + gx;
                if (drop_shadow && px + 1 >= cx0 && px + 1 < cx1 && py + 1 >= cy0 && py + 1 < cy1) {
                    dst[(py + 1) * fbw + (px + 1)] = 0;
                }
                if (px >= cx0 && px < cx1 && py >= cy0 && py < cy1) {
                    dst[py * fbw + px] = color_rgb555;
                }
            }
        }
        pen_x += g.width + char_spacing_;
    }
}

void DuneFont::draw_text_centered(
    Framebuffer& fb,
    int cx,
    int y,
    const std::string& text,
    uint16_t color_rgb555,
    const ClipRect& clip,
    bool drop_shadow
) const {
    const int w = measure_text(text);
    draw_text(fb, cx - w / 2, y, text, color_rgb555, clip, drop_shadow);
}

void DuneFont::draw_text_palette(
    Framebuffer& fb,
    int x,
    int y,
    const std::string& text,
    const std::array<uint16_t, 16>& pal16,
    const ClipRect& clip
) const {
    // Port of FUN_0042dd90 + FUN_00431f50 with safe viewport clipping
    uint16_t* dst = fb.pixels16();
    const int fbw = fb.width();
    const int fbh = fb.height();
    const int cx0 = std::max(0, clip.x0);
    const int cy0 = std::max(0, clip.y0);
    const int cx1 = std::min(fbw, clip.x1);
    const int cy1 = std::min(fbh, clip.y1);

    int pen_x = x;
    for (unsigned char c : text) {
        const uint8_t mapped = char_map_[c];
        if (mapped == ' ') {
            pen_x += space_width_;
            continue;
        }
        const int idx = static_cast<int>(mapped) - first_char_;
        if (idx < 0 || idx >= 256 || glyphs_[idx].width <= 0) {
            pen_x += space_width_;
            continue;
        }
        const auto& g = glyphs_[idx];
        for (int gy = 0; gy < g.height; ++gy) {
            const int py = y + gy;
            if (py < cy0 || py >= cy1) continue;
            for (int gx = 0; gx < g.width; ++gx) {
                const uint8_t v = g.pixels[static_cast<size_t>(gy) * g.width + gx] & 0x0Fu;
                if (v == 0) continue;
                const int px = pen_x + gx;
                if (px >= cx0 && px < cx1) {
                    dst[py * fbw + px] = pal16[v];
                }
            }
        }
        pen_x += g.width + char_spacing_;
    }
}

void DuneFont::draw_text_centered_palette(
    Framebuffer& fb,
    int cx,
    int y,
    const std::string& text,
    const std::array<uint16_t, 16>& pal16,
    const ClipRect& clip
) const {
    const int w = measure_text(text);
    draw_text_palette(fb, cx - w / 2, y, text, pal16, clip);
}

std::array<uint16_t, 16> DuneFont::make_solid_palette(uint16_t fill_rgb555, uint16_t outline_rgb555) {
    // Port of FUN_008d7b80
    std::array<uint16_t, 16> pal{};
    pal[0] = 0;
    pal[1] = outline_rgb555;
    for (int i = 2; i < 16; ++i) pal[i] = fill_rgb555;
    return pal;
}

std::array<uint16_t, 16> DuneFont::make_gradient_palette(uint32_t rgb24_start, uint32_t rgb24_end, uint16_t outline_rgb555) {
    // 14-step interpolation port of FUN_008d7c10 (param_4 == -1)
    std::array<uint16_t, 16> pal{};
    pal[0] = 0;
    pal[1] = outline_rgb555;
    const int r0 = static_cast<int>((rgb24_start >> 16) & 0xFFu);
    const int g0 = static_cast<int>((rgb24_start >> 8) & 0xFFu);
    const int b0 = static_cast<int>(rgb24_start & 0xFFu);
    const int dr = static_cast<int>((rgb24_end >> 16) & 0xFFu) - r0;
    const int dg = static_cast<int>((rgb24_end >> 8) & 0xFFu) - g0;
    const int db = static_cast<int>(rgb24_end & 0xFFu) - b0;
    int ar = 0, ag = 0, ab = 0;
    for (int i = 0; i < 14; ++i) {
        const uint32_t r = static_cast<uint32_t>(std::clamp(r0 + ar / 14, 0, 255));
        const uint32_t g = static_cast<uint32_t>(std::clamp(g0 + ag / 14, 0, 255));
        const uint32_t b = static_cast<uint32_t>(std::clamp(b0 + ab / 14, 0, 255));
        pal[2 + i] = pack_rgb24_to_555((r << 16) | (g << 8) | b);
        ar += dr;
        ag += dg;
        ab += db;
    }
    return pal;
}

std::array<uint16_t, 16> DuneFont::make_pulsing_ready_palette(int pulse_step, uint16_t* out_border_rgb555) {
    // 41-step (0..40) pulsing bright-green formula from FUN_00426e80 lines 85-97:
    // bVar13 = step + 0x14 (20..60), bVar6 = (uint8_t)(step - 0x2e) (210..250)
    const int s = ((pulse_step % 41) + 41) % 41;
    const uint8_t rb = static_cast<uint8_t>(s + 0x14);
    const uint8_t g = static_cast<uint8_t>(s - 0x2e);
    const uint16_t col = pack_rgb24_to_555((static_cast<uint32_t>(rb) << 16) |
                                          (static_cast<uint32_t>(g) << 8) |
                                          static_cast<uint32_t>(rb));
    if (out_border_rgb555) *out_border_rgb555 = col;
    return make_solid_palette(col, 0x0000);
}

}  // namespace d2k
