#pragma once

#include "assets/r16.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace d2k {

inline uint32_t rgb555_to_argb8888(uint16_t p) {
    uint32_t r = (p >> 10) & 0x1F;
    uint32_t g = (p >> 5) & 0x1F;
    uint32_t b = p & 0x1F;
    r = (r << 3) | (r >> 2);
    g = (g << 3) | (g >> 2);
    b = (b << 3) | (b >> 2);
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

struct ClipRect {
    int x0 = 0;
    int y0 = 0;
    int x1 = 0;
    int y1 = 0;
};

// Native 16-bit RGB555 software framebuffer (matches Dune 2000's 16-bit 555 DirectDraw surface)
class Framebuffer {
public:
    Framebuffer(int width, int height);

    void resize(int width, int height);
    int width() const { return width_; }
    int height() const { return height_; }
    uint16_t* pixels16() { return pixels16_.data(); }
    const uint16_t* pixels16() const { return pixels16_.data(); }
    const uint32_t* resolve_argb8888();

    void clear(uint16_t rgb555 = 0);
    void blit_raw16(int dst_x, int dst_y, int w, int h, const uint16_t* src);

    // Faithful Port of BlitTImage (0x42fac0) + House Color Remapping (0x427d50)
    void blit_sprite(
        int dst_x,
        int dst_y,
        const SpriteR16* spr,
        const ClipRect& clip,
        bool transparent = true,
        bool shadow = true,
        const std::array<uint16_t, 16>* house_ramp = nullptr
    );

    // Faithful Port of BlitTImageBright (0x4326b0 mode=1): half-way brighten toward white (target order flash!)
    void blit_sprite_bright(
        int dst_x,
        int dst_y,
        const SpriteR16* spr,
        const ClipRect& clip,
        const std::array<uint16_t, 16>* house_ramp = nullptr
    );

    // Faithful Port of BlitTImageShade (0x4310f0): subtractive RGB555 darkening (shroud edges & dark scorches!)
    void blit_sprite_shade(
        int dst_x,
        int dst_y,
        const SpriteR16* spr,
        const ClipRect& clip
    );

    // Faithful Port of BlitClipTImageColoured (0x4326b0): (r+g+b)/6+3 monochrome (mode 0=opaque disabled icon, mode 1=transparent flash!)
    void blit_sprite_grey(
        int dst_x,
        int dst_y,
        const SpriteR16* spr,
        const ClipRect& clip,
        bool transparent = true,
        const std::array<uint16_t, 16>* house_ramp = nullptr
    );

    // Faithful Port of BlitTImageAdditive (0x4349a0): saturating RGB555 channel add (fireballs, muzzle flashes, factory glow!)
    void blit_sprite_additive(
        int dst_x,
        int dst_y,
        const SpriteR16* spr,
        const ClipRect& clip,
        const std::array<uint16_t, 16>* house_ramp = nullptr
    );

    // Faithful Port of BlitTImage50Percent (0x4340e0): 50/50 RGB555 blend (translucent smoke plumes!)
    void blit_sprite_translucent50(
        int dst_x,
        int dst_y,
        const SpriteR16* spr,
        const ClipRect& clip,
        const std::array<uint16_t, 16>* house_ramp = nullptr
    );

    // Faithful Port of BlitTImageWhiteAdd (0x433340): adds 8-bit intensity directly to RGB555 channels (EX_FLASH!)
    void blit_sprite_white_add(
        int dst_x,
        int dst_y,
        const SpriteR16* spr,
        const ClipRect& clip
    );

    // 0x4337d0 (explosion flag 0x40) / 0x433c50 (flag 0x80): 8-bit intensity v added to (sign +1) or
    // subtracted from (sign -1) each RGB channel, clamped to 0..31. The 565 paths of the binary are
    // r+v,g-v,b-v (0x4337d0.c:117-124) and r-v,g+v,b-v (0x433c50.c:117-123); see orig_render.cpp.
    void blit_sprite_tint(
        int dst_x,
        int dst_y,
        const SpriteR16* spr,
        const ClipRect& clip,
        int sign_r,
        int sign_g,
        int sign_b
    );

    // Faithful Port of BlitTImageShadow (0x434620): 50% ground darkening over sprite silhouette (aircraft & arcing shells!)
    void blit_sprite_silhouette_shadow(
        int dst_x,
        int dst_y,
        const SpriteR16* spr,
        const ClipRect& clip
    );

    // Faithful Port of Stealth Shimmer & Unstealth Mask (0x432d80 + 0x4353b0 + 0x434ea0): subtractive shimmer + stippled unit palette
    void blit_sprite_stealth(
        int dst_x,
        int dst_y,
        const SpriteR16* spr,
        const SpriteR16* shimmer_mask,
        const SpriteR16* unstealt_mask,
        const ClipRect& clip,
        int shimmer_sub = 0,
        const std::array<uint16_t, 16>* house_ramp = nullptr
    );

    // Faithful Port of SetLensImage + BlitBullets Sonic Tank spherical refraction wave (0x42ace0 + 0x42ada0)
    // 0x42ada0 SetLensImage (table 0x42ace0): copies refracted surface pixels INTO the lens image; the caller
    // then blits that image normally (0x428070). Returns false (image left as it was) when off-surface.
    bool sample_lens_image(int dst_x, int dst_y, SpriteR16& lens) const;

    void draw_hline(int x0, int x1, int y, uint16_t rgb555, const ClipRect& clip);
    void draw_rect_outline(int x0, int y0, int x1, int y1, uint16_t rgb555, const ClipRect& clip);
    void fill_rect(int x0, int y0, int x1, int y1, uint16_t rgb555, const ClipRect& clip);

    bool save_ppm(const std::string& path);

private:
    int width_;
    int height_;
    std::vector<uint16_t> pixels16_;
    std::vector<uint32_t> argb_cache_;
};

class VideoSDL3 {
public:
    VideoSDL3() = default;
    ~VideoSDL3();

    bool init(const std::string& title, int fb_width, int fb_height, int scale = 1, bool start_fullscreen = true);
    bool resize_framebuffer(int fb_width, int fb_height);
    bool set_windowed_resolution(int fb_width, int fb_height);
    bool handle_window_resized(int win_w, int win_h, int& out_fb_w, int& out_fb_h);
    void toggle_fullscreen();
    bool is_fullscreen() const;
    bool has_focus() const;
    void set_mouse_grab(bool grab);
    void get_fb_size(int& w, int& h) const;
    void get_output_size(int& out_w, int& out_h) const;
    void get_mouse_logical(int& lx, int& ly, bool& inside_window) const;
    void present(Framebuffer& fb);
    void present_logical(Framebuffer& fb, int logical_w, int logical_h);
    void map_window_to_logical(float wx, float wy, int& lx, int& ly) const;
    void shutdown();

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

}  // namespace d2k
