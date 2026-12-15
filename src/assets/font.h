#pragma once

#include "platform/video.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace d2k {

struct FontGlyph {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels;  // 8-bit indices (0 = transparent)
};

// Port of Dune 2000 FONT.FNT / FONTCOL.FNT + FONTCOL.FPL loader & blitter
// (0x42d6f0, 0x42dfb0, 0x42e1c0, 0x431e40, 0x431f50, 0x8d77c0, 0x8d7c10)
class DuneFont {
public:
    bool load(const std::string& fnt_path, const std::string& bin_map_path = "");
    bool load_palette(const std::string& fpl_path);

    int height() const { return height_; }
    int space_width() const { return space_width_; }
    int char_spacing() const { return char_spacing_; }
    bool has_colour_palette() const { return has_palette_; }
    const std::array<uint16_t, 16>& base_palette() const { return base_palette_; }

    int measure_text(const std::string& text) const;

    void draw_text(
        Framebuffer& fb,
        int x,
        int y,
        const std::string& text,
        uint16_t color_rgb555,
        const ClipRect& clip,
        bool drop_shadow = false
    ) const;

    void draw_text_centered(
        Framebuffer& fb,
        int cx,
        int y,
        const std::string& text,
        uint16_t color_rgb555,
        const ClipRect& clip,
        bool drop_shadow = false
    ) const;

    // 16-entry palette blitter (FUN_00431f50 + FUN_0042dd90 / FUN_0042e0b0):
    // idx 0 = transparent, idx 1 = outline (pal16[1]), idx 2..15 = fill/gradient (pal16[2..15]).
    void draw_text_palette(
        Framebuffer& fb,
        int x,
        int y,
        const std::string& text,
        const std::array<uint16_t, 16>& pal16,
        const ClipRect& clip
    ) const;

    void draw_text_centered_palette(
        Framebuffer& fb,
        int cx,
        int y,
        const std::string& text,
        const std::array<uint16_t, 16>& pal16,
        const ClipRect& clip
    ) const;

    // Palette builders matching FUN_008d7b80, FUN_008d7c10, and FUN_00426e80 ("Ready" pulse)
    static std::array<uint16_t, 16> make_solid_palette(uint16_t fill_rgb555, uint16_t outline_rgb555 = 0);
    static std::array<uint16_t, 16> make_gradient_palette(uint32_t rgb24_start, uint32_t rgb24_end, uint16_t outline_rgb555 = 0);
    static std::array<uint16_t, 16> make_pulsing_ready_palette(int pulse_step, uint16_t* out_border_rgb555 = nullptr);

private:
    int space_width_ = 5;
    int first_char_ = 33;
    int char_spacing_ = 1;
    int height_ = 14;
    uint8_t max_pixel_index_ = 1;
    bool has_palette_ = false;
    std::array<uint8_t, 256> char_map_{};
    std::array<FontGlyph, 256> glyphs_{};
    std::array<uint16_t, 16> base_palette_{};
};

}  // namespace d2k
