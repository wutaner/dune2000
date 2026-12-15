#include "platform/video.h"
#ifdef __linux__
#include "platform/modern_eye.h"
#endif

#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>

namespace d2k {

Framebuffer::Framebuffer(int width, int height)
    : width_(width),
      height_(height),
      pixels16_(static_cast<size_t>(width) * height, 0),
      argb_cache_(static_cast<size_t>(width) * height, 0xFF000000u) {}

void Framebuffer::resize(int width, int height) {
    width = std::max(640, width);
    height = std::max(400, height);
    if (width == width_ && height == height_) return;
    width_ = width;
    height_ = height;
    pixels16_.assign(static_cast<size_t>(width_) * height_, 0);
    argb_cache_.assign(static_cast<size_t>(width_) * height_, 0xFF000000u);
}

void Framebuffer::clear(uint16_t rgb555) {
    std::fill(pixels16_.begin(), pixels16_.end(), rgb555);
}

void Framebuffer::blit_raw16(int dst_x, int dst_y, int w, int h, const uint16_t* src) {
    int x0 = std::max(0, dst_x);
    int y0 = std::max(0, dst_y);
    int x1 = std::min(width_, dst_x + w);
    int y1 = std::min(height_, dst_y + h);
    if (x0 >= x1 || y0 >= y1) return;

    for (int y = y0; y < y1; ++y) {
        const uint16_t* srow = src + (y - dst_y) * w + (x0 - dst_x);
        uint16_t* drow = pixels16_.data() + y * width_ + x0;
        std::copy(srow, srow + (x1 - x0), drow);
    }
}

void Framebuffer::blit_sprite(
    int dst_x,
    int dst_y,
    const SpriteR16* spr,
    const ClipRect& clip,
    bool transparent,
    bool shadow,
    const std::array<uint16_t, 16>* house_ramp
) {
    if (!spr || spr->width <= 0 || spr->height <= 0) return;

    const int cx0 = std::max(0, clip.x0);
    const int cy0 = std::max(0, clip.y0);
    const int cx1 = std::min(width_, clip.x1);
    const int cy1 = std::min(height_, clip.y1);

    const int x0 = std::max(cx0, dst_x);
    const int y0 = std::max(cy0, dst_y);
    const int x1 = std::min(cx1, dst_x + spr->width);
    const int y1 = std::min(cy1, dst_y + spr->height);
    if (x0 >= x1 || y0 >= y1) return;

    if (spr->bpp == 16 && !spr->pixels16.empty()) {
        for (int y = y0; y < y1; ++y) {
            const uint16_t* srow = spr->pixels16.data() + (y - dst_y) * spr->width + (x0 - dst_x);
            uint16_t* drow = pixels16_.data() + y * width_ + x0;
            const int count = x1 - x0;
            if (!transparent) {
                std::copy(srow, srow + count, drow);
            } else {
                for (int i = 0; i < count; ++i) {
                    if (srow[i] != 0) drow[i] = srow[i];
                }
            }
        }
        return;
    }

    if (spr->bpp == 8 && !spr->pixels8.empty() && spr->palette) {
        Palette16 pal = *spr->palette;
        if (house_ramp) {
            for (int i = 0; i < 16; ++i) {
                pal[240 + i] = (*house_ramp)[i];
            }
        }

        for (int y = y0; y < y1; ++y) {
            const uint8_t* srow = spr->pixels8.data() + (y - dst_y) * spr->width + (x0 - dst_x);
            uint16_t* drow = pixels16_.data() + y * width_ + x0;
            const int count = x1 - x0;
            for (int i = 0; i < count; ++i) {
                const uint8_t idx = srow[i];
                if (transparent && idx == 0) continue;
                if (shadow && idx == 1) {
                    // RGB555 50% shadow from BlitTImage (0x42fac0 line 121)
                    drow[i] = static_cast<uint16_t>((drow[i] & 0x7BDEu) >> 1);
                } else {
                    drow[i] = pal[idx];
                }
            }
        }
    }
}

void Framebuffer::blit_sprite_bright(
    int dst_x,
    int dst_y,
    const SpriteR16* spr,
    const ClipRect& clip,
    const std::array<uint16_t, 16>* house_ramp
) {
    if (!spr || spr->width <= 0 || spr->height <= 0) return;

    const int cx0 = std::max(0, clip.x0);
    const int cy0 = std::max(0, clip.y0);
    const int cx1 = std::min(width_, clip.x1);
    const int cy1 = std::min(height_, clip.y1);

    const int x0 = std::max(cx0, dst_x);
    const int y0 = std::max(cy0, dst_y);
    const int x1 = std::min(cx1, dst_x + spr->width);
    const int y1 = std::min(cy1, dst_y + spr->height);
    if (x0 >= x1 || y0 >= y1) return;

    auto brighten = [](uint16_t c) -> uint16_t {
        const int r = ((c >> 10) & 31);
        const int g = ((c >> 5) & 31);
        const int b = (c & 31);
        const int nr = r + ((31 - r) >> 1);
        const int ng = g + ((31 - g) >> 1);
        const int nb = b + ((31 - b) >> 1);
        return static_cast<uint16_t>((nr << 10) | (ng << 5) | nb);
    };

    if (spr->bpp == 16 && !spr->pixels16.empty()) {
        for (int y = y0; y < y1; ++y) {
            const uint16_t* srow = spr->pixels16.data() + (y - dst_y) * spr->width + (x0 - dst_x);
            uint16_t* drow = pixels16_.data() + y * width_ + x0;
            const int count = x1 - x0;
            for (int i = 0; i < count; ++i) {
                if (srow[i] != 0) drow[i] = brighten(srow[i]);
            }
        }
        return;
    }

    if (spr->bpp == 8 && !spr->pixels8.empty() && spr->palette) {
        Palette16 pal = *spr->palette;
        if (house_ramp) {
            for (int i = 0; i < 16; ++i) pal[240 + i] = (*house_ramp)[i];
        }
        for (int y = y0; y < y1; ++y) {
            const uint8_t* srow = spr->pixels8.data() + (y - dst_y) * spr->width + (x0 - dst_x);
            uint16_t* drow = pixels16_.data() + y * width_ + x0;
            const int count = x1 - x0;
            for (int i = 0; i < count; ++i) {
                const uint8_t idx = srow[i];
                if (idx == 0) continue;
                if (idx == 1) {
                    drow[i] = static_cast<uint16_t>((drow[i] & 0x7BDEu) >> 1);
                } else {
                    drow[i] = brighten(pal[idx]);
                }
            }
        }
    }
}

void Framebuffer::blit_sprite_shade(int dst_x, int dst_y, const SpriteR16* spr, const ClipRect& clip) {
    if (!spr || spr->width <= 0 || spr->height <= 0 || spr->bpp != 8 || spr->pixels8.empty()) return;

    const int cx0 = std::max(0, clip.x0);
    const int cy0 = std::max(0, clip.y0);
    const int cx1 = std::min(width_, clip.x1);
    const int cy1 = std::min(height_, clip.y1);

    const int x0 = std::max(cx0, dst_x);
    const int y0 = std::max(cy0, dst_y);
    const int x1 = std::min(cx1, dst_x + spr->width);
    const int y1 = std::min(cy1, dst_y + spr->height);
    if (x0 >= x1 || y0 >= y1) return;

    // Port of BlitTImageShade (0x4310f0 + DAT_00790110 init at 0x466140 line 141):
    // subtractive RGB555 shading: channel = max(0, channel - src_val)
    for (int y = y0; y < y1; ++y) {
        const uint8_t* srow = spr->pixels8.data() + (y - dst_y) * spr->width + (x0 - dst_x);
        uint16_t* drow = pixels16_.data() + y * width_ + x0;
        const int count = x1 - x0;
        for (int i = 0; i < count; ++i) {
            const int v = srow[i];
            if (v == 0) continue;
            if (v >= 31) {
                drow[i] = 0;
                continue;
            }
            const uint16_t dst = drow[i];
            const int r = std::max(0, ((dst >> 10) & 31) - v);
            const int g = std::max(0, ((dst >> 5) & 31) - v);
            const int b = std::max(0, (dst & 31) - v);
            drow[i] = static_cast<uint16_t>((r << 10) | (g << 5) | b);
        }
    }
}

void Framebuffer::blit_sprite_grey(
    int dst_x,
    int dst_y,
    const SpriteR16* spr,
    const ClipRect& clip,
    bool transparent,
    const std::array<uint16_t, 16>* house_ramp
) {
    if (!spr || spr->width <= 0 || spr->height <= 0) return;

    const int cx0 = std::max(0, clip.x0);
    const int cy0 = std::max(0, clip.y0);
    const int cx1 = std::min(width_, clip.x1);
    const int cy1 = std::min(height_, clip.y1);

    const int x0 = std::max(cx0, dst_x);
    const int y0 = std::max(cy0, dst_y);
    const int x1 = std::min(cx1, dst_x + spr->width);
    const int y1 = std::min(cy1, dst_y + spr->height);
    if (x0 >= x1 || y0 >= y1) return;

    auto to_grey = [](uint16_t c) -> uint16_t {
        const int lum = (((c >> 10) & 31) + ((c >> 5) & 31) + (c & 31)) / 6 + 3;
        return static_cast<uint16_t>((lum << 10) | (lum << 5) | lum);
    };

    if (spr->bpp == 16 && !spr->pixels16.empty()) {
        for (int y = y0; y < y1; ++y) {
            const uint16_t* srow = spr->pixels16.data() + (y - dst_y) * spr->width + (x0 - dst_x);
            uint16_t* drow = pixels16_.data() + y * width_ + x0;
            const int count = x1 - x0;
            for (int i = 0; i < count; ++i) {
                if (transparent && srow[i] == 0) continue;
                drow[i] = to_grey(srow[i]);
            }
        }
        return;
    }

    if (spr->bpp == 8 && !spr->pixels8.empty() && spr->palette) {
        Palette16 pal = *spr->palette;
        if (house_ramp) {
            for (int i = 0; i < 16; ++i) pal[240 + i] = (*house_ramp)[i];
        }
        for (int y = y0; y < y1; ++y) {
            const uint8_t* srow = spr->pixels8.data() + (y - dst_y) * spr->width + (x0 - dst_x);
            uint16_t* drow = pixels16_.data() + y * width_ + x0;
            const int count = x1 - x0;
            for (int i = 0; i < count; ++i) {
                const uint8_t idx = srow[i];
                if (!transparent) {
                    drow[i] = to_grey(pal[idx]);
                } else if (idx != 0) {
                    const uint16_t c = (idx == 1) ? static_cast<uint16_t>((drow[i] & 0x7BDEu) >> 1) : pal[idx];
                    drow[i] = to_grey(c);
                }
            }
        }
    }
}

void Framebuffer::blit_sprite_additive(
    int dst_x,
    int dst_y,
    const SpriteR16* spr,
    const ClipRect& clip,
    const std::array<uint16_t, 16>* house_ramp
) {
    if (!spr || spr->width <= 0 || spr->height <= 0) return;

    const int cx0 = std::max(0, clip.x0);
    const int cy0 = std::max(0, clip.y0);
    const int cx1 = std::min(width_, clip.x1);
    const int cy1 = std::min(height_, clip.y1);

    const int x0 = std::max(cx0, dst_x);
    const int y0 = std::max(cy0, dst_y);
    const int x1 = std::min(cx1, dst_x + spr->width);
    const int y1 = std::min(cy1, dst_y + spr->height);
    if (x0 >= x1 || y0 >= y1) return;

    auto sat_add = [](uint16_t dst, uint16_t src) -> uint16_t {
        const int r = std::min(31, ((dst >> 10) & 31) + ((src >> 10) & 31));
        const int g = std::min(31, ((dst >> 5) & 31) + ((src >> 5) & 31));
        const int b = std::min(31, (dst & 31) + (src & 31));
        return static_cast<uint16_t>((r << 10) | (g << 5) | b);
    };

    if (spr->bpp == 16 && !spr->pixels16.empty()) {
        for (int y = y0; y < y1; ++y) {
            const uint16_t* srow = spr->pixels16.data() + (y - dst_y) * spr->width + (x0 - dst_x);
            uint16_t* drow = pixels16_.data() + y * width_ + x0;
            const int count = x1 - x0;
            for (int i = 0; i < count; ++i) {
                if (srow[i] != 0) drow[i] = sat_add(drow[i], srow[i]);
            }
        }
        return;
    }

    if (spr->bpp == 8 && !spr->pixels8.empty() && spr->palette) {
        Palette16 pal = *spr->palette;
        if (house_ramp) {
            for (int i = 0; i < 16; ++i) pal[240 + i] = (*house_ramp)[i];
        }
        for (int y = y0; y < y1; ++y) {
            const uint8_t* srow = spr->pixels8.data() + (y - dst_y) * spr->width + (x0 - dst_x);
            uint16_t* drow = pixels16_.data() + y * width_ + x0;
            const int count = x1 - x0;
            for (int i = 0; i < count; ++i) {
                const uint8_t idx = srow[i];
                if (idx != 0) drow[i] = sat_add(drow[i], pal[idx]);
            }
        }
    }
}

void Framebuffer::blit_sprite_translucent50(
    int dst_x,
    int dst_y,
    const SpriteR16* spr,
    const ClipRect& clip,
    const std::array<uint16_t, 16>* house_ramp
) {
    if (!spr || spr->width <= 0 || spr->height <= 0) return;

    const int cx0 = std::max(0, clip.x0);
    const int cy0 = std::max(0, clip.y0);
    const int cx1 = std::min(width_, clip.x1);
    const int cy1 = std::min(height_, clip.y1);

    const int x0 = std::max(cx0, dst_x);
    const int y0 = std::max(cy0, dst_y);
    const int x1 = std::min(cx1, dst_x + spr->width);
    const int y1 = std::min(cy1, dst_y + spr->height);
    if (x0 >= x1 || y0 >= y1) return;

    auto blend50 = [](uint16_t dst, uint16_t src) -> uint16_t {
        return static_cast<uint16_t>(((dst & 0x7BDEu) >> 1) + ((src & 0x7BDEu) >> 1));
    };

    if (spr->bpp == 16 && !spr->pixels16.empty()) {
        for (int y = y0; y < y1; ++y) {
            const uint16_t* srow = spr->pixels16.data() + (y - dst_y) * spr->width + (x0 - dst_x);
            uint16_t* drow = pixels16_.data() + y * width_ + x0;
            const int count = x1 - x0;
            for (int i = 0; i < count; ++i) {
                if (srow[i] != 0) drow[i] = blend50(drow[i], srow[i]);
            }
        }
        return;
    }

    if (spr->bpp == 8 && !spr->pixels8.empty() && spr->palette) {
        Palette16 pal = *spr->palette;
        if (house_ramp) {
            for (int i = 0; i < 16; ++i) pal[240 + i] = (*house_ramp)[i];
        }
        for (int y = y0; y < y1; ++y) {
            const uint8_t* srow = spr->pixels8.data() + (y - dst_y) * spr->width + (x0 - dst_x);
            uint16_t* drow = pixels16_.data() + y * width_ + x0;
            const int count = x1 - x0;
            for (int i = 0; i < count; ++i) {
                const uint8_t idx = srow[i];
                if (idx != 0) drow[i] = blend50(drow[i], pal[idx]);
            }
        }
    }
}

void Framebuffer::blit_sprite_tint(int dst_x, int dst_y, const SpriteR16* spr, const ClipRect& clip,
                                   int sign_r, int sign_g, int sign_b) {
    if (!spr || spr->width <= 0 || spr->height <= 0 || spr->bpp != 8 || spr->pixels8.empty()) return;
    const int x0 = std::max(std::max(0, clip.x0), dst_x);
    const int y0 = std::max(std::max(0, clip.y0), dst_y);
    const int x1 = std::min(std::min(width_, clip.x1), dst_x + spr->width);
    const int y1 = std::min(std::min(height_, clip.y1), dst_y + spr->height);
    if (x0 >= x1 || y0 >= y1) return;
    auto ch = [](int c, int v, int s) { c += s * v; return c < 0 ? 0 : (c > 31 ? 31 : c); };
    for (int y = y0; y < y1; ++y) {
        const uint8_t* srow = spr->pixels8.data() + (y - dst_y) * spr->width + (x0 - dst_x);
        uint16_t* drow = pixels16_.data() + y * width_ + x0;
        for (int i = 0; i < x1 - x0; ++i) {
            const int v = srow[i];
            if (v == 0) continue;
            const uint16_t d = drow[i];
            drow[i] = static_cast<uint16_t>((ch((d >> 10) & 31, v, sign_r) << 10) |
                                            (ch((d >> 5) & 31, v, sign_g) << 5) | ch(d & 31, v, sign_b));
        }
    }
}

void Framebuffer::blit_sprite_white_add(int dst_x, int dst_y, const SpriteR16* spr, const ClipRect& clip) {
    if (!spr || spr->width <= 0 || spr->height <= 0 || spr->bpp != 8 || spr->pixels8.empty()) return;

    const int cx0 = std::max(0, clip.x0);
    const int cy0 = std::max(0, clip.y0);
    const int cx1 = std::min(width_, clip.x1);
    const int cy1 = std::min(height_, clip.y1);

    const int x0 = std::max(cx0, dst_x);
    const int y0 = std::max(cy0, dst_y);
    const int x1 = std::min(cx1, dst_x + spr->width);
    const int y1 = std::min(cy1, dst_y + spr->height);
    if (x0 >= x1 || y0 >= y1) return;

    // Port of FUN_00433340: adds 8-bit sprite value v directly to RGB555 channels clamped at 31
    for (int y = y0; y < y1; ++y) {
        const uint8_t* srow = spr->pixels8.data() + (y - dst_y) * spr->width + (x0 - dst_x);
        uint16_t* drow = pixels16_.data() + y * width_ + x0;
        const int count = x1 - x0;
        for (int i = 0; i < count; ++i) {
            const int v = srow[i];
            if (v == 0) continue;
            const uint16_t dst = drow[i];
            const int r = std::min(31, ((dst >> 10) & 31) + v);
            const int g = std::min(31, ((dst >> 5) & 31) + v);
            const int b = std::min(31, (dst & 31) + v);
            drow[i] = static_cast<uint16_t>((r << 10) | (g << 5) | b);
        }
    }
}

void Framebuffer::blit_sprite_silhouette_shadow(int dst_x, int dst_y, const SpriteR16* spr, const ClipRect& clip) {
    if (!spr || spr->width <= 0 || spr->height <= 0) return;

    const int cx0 = std::max(0, clip.x0);
    const int cy0 = std::max(0, clip.y0);
    const int cx1 = std::min(width_, clip.x1);
    const int cy1 = std::min(height_, clip.y1);

    const int x0 = std::max(cx0, dst_x);
    const int y0 = std::max(cy0, dst_y);
    const int x1 = std::min(cx1, dst_x + spr->width);
    const int y1 = std::min(cy1, dst_y + spr->height);
    if (x0 >= x1 || y0 >= y1) return;

    // Port of FUN_00434620: 50% shadow on every non-zero sprite pixel
    if (spr->bpp == 16 && !spr->pixels16.empty()) {
        for (int y = y0; y < y1; ++y) {
            const uint16_t* srow = spr->pixels16.data() + (y - dst_y) * spr->width + (x0 - dst_x);
            uint16_t* drow = pixels16_.data() + y * width_ + x0;
            const int count = x1 - x0;
            for (int i = 0; i < count; ++i) {
                if (srow[i] != 0) drow[i] = static_cast<uint16_t>((drow[i] & 0x7BDEu) >> 1);
            }
        }
    } else if (spr->bpp == 8 && !spr->pixels8.empty()) {
        for (int y = y0; y < y1; ++y) {
            const uint8_t* srow = spr->pixels8.data() + (y - dst_y) * spr->width + (x0 - dst_x);
            uint16_t* drow = pixels16_.data() + y * width_ + x0;
            const int count = x1 - x0;
            for (int i = 0; i < count; ++i) {
                if (srow[i] != 0) drow[i] = static_cast<uint16_t>((drow[i] & 0x7BDEu) >> 1);
            }
        }
    }
}

void Framebuffer::blit_sprite_stealth(
    int dst_x,
    int dst_y,
    const SpriteR16* spr,
    const SpriteR16* shimmer_mask,
    const SpriteR16* unstealt_mask,
    const ClipRect& clip,
    int shimmer_sub,
    const std::array<uint16_t, 16>* house_ramp
) {
    if (!spr || spr->width <= 0 || spr->height <= 0) return;

    const int cx0 = std::max(0, clip.x0);
    const int cy0 = std::max(0, clip.y0);
    const int cx1 = std::min(width_, clip.x1);
    const int cy1 = std::min(height_, clip.y1);

    const int x0 = std::max(cx0, dst_x);
    const int y0 = std::max(cy0, dst_y);
    const int x1 = std::min(cx1, dst_x + spr->width);
    const int y1 = std::min(cy1, dst_y + spr->height);
    if (x0 >= x1 || y0 >= y1) return;

    // Port of FUN_00432d80 / FUN_004353b0 (graduated stealth shimmer) + FUN_00434ea0 (12-frame stippled unit palette mask)
    const bool has_shimmer = shimmer_mask && shimmer_mask->bpp == 8 && !shimmer_mask->pixels8.empty() &&
                             shimmer_mask->width > 0 && shimmer_mask->height > 0;
    const bool has_unstealt = unstealt_mask && unstealt_mask->bpp == 8 && !unstealt_mask->pixels8.empty() &&
                              unstealt_mask->width > 0 && unstealt_mask->height > 0;

    Palette16 pal{};
    const bool has_pal8 = (spr->bpp == 8 && !spr->pixels8.empty() && spr->palette != nullptr);
    if (has_pal8 && has_unstealt) {
        pal = *spr->palette;
        if (house_ramp) {
            for (int c = 0; c < 16; ++c) pal[240 + c] = (*house_ramp)[c];
        }
    }

    for (int y = y0; y < y1; ++y) {
        const int sy = y - dst_y;
        uint16_t* drow = pixels16_.data() + y * width_ + x0;
        const int count = x1 - x0;
        for (int i = 0; i < count; ++i) {
            const int sx = (x0 - dst_x) + i;
            uint8_t spr_idx = 0;
            uint16_t spr_px16 = 0;
            bool opaque = false;
            if (spr->bpp == 8 && !spr->pixels8.empty()) {
                spr_idx = spr->pixels8[sy * spr->width + sx];
                opaque = (spr_idx != 0);
            } else if (spr->bpp == 16 && !spr->pixels16.empty()) {
                spr_px16 = spr->pixels16[sy * spr->width + sx];
                opaque = (spr_px16 != 0);
            }
            if (!opaque) continue;

            if (has_shimmer) {
                const int mx = sx % shimmer_mask->width;
                const int my = sy % shimmer_mask->height;
                const int v = std::max(0, static_cast<int>(shimmer_mask->pixels8[my * shimmer_mask->width + mx]) - shimmer_sub);
                if (v > 0) {
                    const uint16_t dst = drow[i];
                    const int r = std::max(0, ((dst >> 10) & 31) - v);
                    const int g = std::max(0, ((dst >> 5) & 31) - v);
                    const int b = std::max(0, (dst & 31) - v);
                    drow[i] = static_cast<uint16_t>((r << 10) | (g << 5) | b);
                }
            }
            if (has_unstealt) {
                const int ux = sx % unstealt_mask->width;
                const int uy = sy % unstealt_mask->height;
                const uint8_t um_b = unstealt_mask->pixels8[uy * unstealt_mask->width + ux];
                if (has_pal8) {
                    // FUN_00434ea0 (0x434ea0.c:115-120): pal[0]=dst, pal[1]=(dst&0x7BDE)>>1, dst=pal[um_b & spr_idx]
                    const uint8_t sel = static_cast<uint8_t>(um_b & spr_idx);
                    if (sel == 1u) {
                        drow[i] = static_cast<uint16_t>((drow[i] & 0x7BDEu) >> 1);
                    } else if (sel != 0u) {
                        drow[i] = pal[sel];
                    }
                } else if (um_b == 0xFFu) {
                    drow[i] = spr_px16;
                } else if ((um_b & 1u) != 0) {
                    drow[i] = static_cast<uint16_t>((drow[i] & 0x7BDEu) >> 1);
                }
            }
        }
    }
}

bool Framebuffer::sample_lens_image(int dst_x, int dst_y, SpriteR16& lens) const {
    // 0x42ada0: only a 16-bit lens of at most 16x16 on a 16-bit surface; the loop runs width x width.
    const int n = lens.width;
    if (lens.bpp != 16 || n <= 0 || n > 16 || lens.height > 16) return false;
    if (dst_x < 0 || dst_y < 0 || dst_x + n > width_ || dst_y + n > height_) return false;   // .c:22-23
    if (lens.pixels16.size() < static_cast<size_t>(n * n)) lens.pixels16.resize(static_cast<size_t>(n * n));
    // 0x42ace0 table (built once with the lens size): r = n >> 1; inside sqrt(dx^2+dy^2) <= r the source is
    // r - ftol(d * -2/3) (0x4be3e8, ftol truncates), outside it is the pixel itself.
    const int r = n >> 1;
    for (int y = 0; y < n; ++y) {
        const int dy = y - r;
        for (int x = 0; x < n; ++x) {
            const int dx = x - r;
            int sx = x, sy = y;
            if (dx * dx + dy * dy <= r * r) {
                sx = r + (dx * 2) / 3;
                sy = r + (dy * 2) / 3;
            }
            lens.pixels16[static_cast<size_t>(y * n + x)] = pixels16_[(dst_y + sy) * width_ + (dst_x + sx)];
        }
    }
    return true;
}

void Framebuffer::draw_hline(int x0, int x1, int y, uint16_t rgb555, const ClipRect& clip) {
    if (y < std::max(0, clip.y0) || y >= std::min(height_, clip.y1)) return;
    int a = std::max(std::max(0, clip.x0), std::min(x0, x1));
    int b = std::min(std::min(width_, clip.x1) - 1, std::max(x0, x1));
    if (a > b) return;
    uint16_t* row = pixels16_.data() + y * width_;
    for (int x = a; x <= b; ++x) row[x] = rgb555;
}

void Framebuffer::draw_rect_outline(int x0, int y0, int x1, int y1, uint16_t rgb555, const ClipRect& clip) {
    if (x0 > x1) std::swap(x0, x1);
    if (y0 > y1) std::swap(y0, y1);
    draw_hline(x0, x1, y0, rgb555, clip);
    draw_hline(x0, x1, y1, rgb555, clip);
    const int cy0 = std::max(std::max(0, clip.y0), y0);
    const int cy1 = std::min(std::min(height_, clip.y1) - 1, y1);
    const int cx0 = std::max(0, clip.x0);
    const int cx1 = std::min(width_, clip.x1);
    for (int y = cy0; y <= cy1; ++y) {
        if (x0 >= cx0 && x0 < cx1) pixels16_[y * width_ + x0] = rgb555;
        if (x1 >= cx0 && x1 < cx1) pixels16_[y * width_ + x1] = rgb555;
    }
}

void Framebuffer::fill_rect(int x0, int y0, int x1, int y1, uint16_t rgb555, const ClipRect& clip) {
    const int ax = std::max(std::max(0, clip.x0), x0);
    const int ay = std::max(std::max(0, clip.y0), y0);
    const int bx = std::min(std::min(width_, clip.x1), x1);
    const int by = std::min(std::min(height_, clip.y1), y1);
    if (ax >= bx || ay >= by) return;
    for (int y = ay; y < by; ++y) {
        uint16_t* row = pixels16_.data() + y * width_;
        std::fill(row + ax, row + bx, rgb555);
    }
}

const uint32_t* Framebuffer::resolve_argb8888() {
    const size_t n = pixels16_.size();
    for (size_t i = 0; i < n; ++i) {
        argb_cache_[i] = rgb555_to_argb8888(pixels16_[i]);
    }
    return argb_cache_.data();
}

bool Framebuffer::save_ppm(const std::string& path) {
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    f << "P6\n" << width_ << " " << height_ << "\n255\n";
    const uint32_t* argb = resolve_argb8888();
    std::vector<uint8_t> rgb(static_cast<size_t>(width_) * height_ * 3);
    for (size_t i = 0; i < pixels16_.size(); ++i) {
        uint32_t c = argb[i];
        rgb[i * 3 + 0] = static_cast<uint8_t>((c >> 16) & 0xFF);
        rgb[i * 3 + 1] = static_cast<uint8_t>((c >> 8) & 0xFF);
        rgb[i * 3 + 2] = static_cast<uint8_t>(c & 0xFF);
    }
    f.write(reinterpret_cast<const char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
    return static_cast<bool>(f);
}

namespace {

void apply_pixelart_scale_mode(SDL_Texture* tex) {
    if (!tex) return;
#if SDL_VERSION_ATLEAST(3, 4, 0)
    // SDL 3.4+ Metal pixel-art shader keeps texel interiors 100% sharp while anti-aliasing fractional Retina seams
    if (!SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_PIXELART)) {
        SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
    }
#else
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
#endif
}

}  // namespace

struct VideoSDL3::Impl {
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    SDL_Texture* texture = nullptr;
    int fb_width = 0;
    int fb_height = 0;
    int active_tex_w = 0;
    int active_tex_h = 0;
    int active_log_w = 0;
    int active_log_h = 0;
    int windowed_fb_width = 1280;
    int windowed_fb_height = 720;
    int window_scale = 1;
    bool fullscreen = false;

    // Fullscreen keeps the user's chosen preset HEIGHT (how big things look) and derives the WIDTH
    // from the screen's aspect ratio, so the picture always fills the screen without black bars
    // (e.g. 1600x900 on a 16:9 monitor, 1440x900 on a 16:10 laptop such as a ThinkBook 16+).
    void fullscreen_fb_for(int screen_w, int screen_h, int& out_w, int& out_h) const {
        out_h = std::max(400, windowed_fb_height);
        out_w = windowed_fb_width;
        if (screen_w > 0 && screen_h > 0) {
            out_w = static_cast<int>((static_cast<int64_t>(out_h) * screen_w + screen_h / 2) / screen_h);
        }
        out_w = std::max(640, out_w);
    }

    bool desktop_size(int& w, int& h) const {
        if (!window) return false;
        const SDL_DisplayID d = SDL_GetDisplayForWindow(window);
        const SDL_DisplayMode* m = d ? SDL_GetDesktopDisplayMode(d) : nullptr;
        if (!m || m->w <= 0 || m->h <= 0) return false;
        w = m->w;
        h = m->h;
        return true;
    }

    bool ensure_present_texture(int w, int h, int log_w = 0, int log_h = 0) {
        if (!renderer || w <= 0 || h <= 0) return false;
        const int eff_lw = (log_w > 0) ? log_w : w;
        const int eff_lh = (log_h > 0) ? log_h : h;
        if (!texture || active_tex_w != w || active_tex_h != h) {
            SDL_Texture* new_tex = SDL_CreateTexture(
                renderer,
                SDL_PIXELFORMAT_ARGB8888,
                SDL_TEXTUREACCESS_STREAMING,
                w,
                h
            );
            if (!new_tex) return false;
            apply_pixelart_scale_mode(new_tex);
            if (texture) SDL_DestroyTexture(texture);
            texture = new_tex;
            active_tex_w = w;
            active_tex_h = h;
            active_log_w = 0;
            active_log_h = 0;
        }
        if (active_log_w != eff_lw || active_log_h != eff_lh) {
            active_log_w = eff_lw;
            active_log_h = eff_lh;
            SDL_SetRenderLogicalPresentation(
                renderer, eff_lw, eff_lh, SDL_LOGICAL_PRESENTATION_LETTERBOX
            );
        }
        return true;
    }
};

VideoSDL3::~VideoSDL3() {
    shutdown();
}

bool VideoSDL3::init(const std::string& title, int fb_width, int fb_height, int scale, bool start_fullscreen) {
#ifdef __linux__
    SDL_SetHint(SDL_HINT_APP_ID, "io.github.wutaner.dune2000");
#endif
    // Classic macOS game fullscreen & Windows Per-Monitor V2 High-DPI awareness
    SDL_SetHint(SDL_HINT_VIDEO_MAC_FULLSCREEN_SPACES, "0");
#ifdef SDL_HINT_WINDOWS_DPI_AWARENESS
    SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
#else
    SDL_SetHint("SDL_WINDOWS_DPI_AWARENESS", "permonitorv2");
#endif

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return false;
    }

    impl_ = new Impl();
    impl_->fullscreen = start_fullscreen;
    fb_width = std::max(640, fb_width);
    fb_height = std::max(400, fb_height);
    impl_->windowed_fb_width = fb_width;
    impl_->windowed_fb_height = fb_height;
    impl_->window_scale = std::max(1, (scale > 1) ? scale : ((fb_width <= 800) ? 2 : 1));
    impl_->fb_width = fb_width;
    impl_->fb_height = fb_height;

    SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (start_fullscreen) flags |= SDL_WINDOW_FULLSCREEN;

    impl_->window = SDL_CreateWindow(
        title.c_str(),
        fb_width * (start_fullscreen ? 1 : impl_->window_scale),
        fb_height * (start_fullscreen ? 1 : impl_->window_scale),
        flags
    );
    if (!impl_->window) {
        std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        shutdown();
        return false;
    }

#ifdef __linux__
    // X11 uses the window icon. Wayland matches the application ID to the installed desktop file.
    if (SDL_Surface* eye = SDL_CreateSurface(20, 20, SDL_PIXELFORMAT_ARGB8888)) {
        auto channel = [](int v) { return static_cast<Uint8>(((v & 31) << 3) | ((v & 31) >> 2)); };
        for (int y = 0; y < 18; ++y) {
            auto* row = reinterpret_cast<Uint32*>(static_cast<Uint8*>(eye->pixels) + (y + 1) * eye->pitch);
            for (int x = 0; x < 20; ++x) {
                const auto c = kModernEyeOn[20 * y + x];
                row[x] = SDL_MapSurfaceRGB(eye, channel(c >> 10), channel(c >> 5), channel(c));
            }
        }
        if (SDL_Surface* icon = SDL_ScaleSurface(eye, 100, 100, SDL_SCALEMODE_NEAREST)) {
            SDL_SetWindowIcon(impl_->window, icon);
            SDL_DestroySurface(icon);
        }
        SDL_DestroySurface(eye);
    }
#endif
    impl_->renderer = SDL_CreateRenderer(impl_->window, nullptr);
    if (!impl_->renderer) {
        std::fprintf(stderr, "SDL_CreateRenderer failed: %s\n", SDL_GetError());
        shutdown();
        return false;
    }

    SDL_SetRenderVSync(impl_->renderer, 1);
#if SDL_VERSION_ATLEAST(3, 4, 0)
    SDL_SetDefaultTextureScaleMode(impl_->renderer, SDL_SCALEMODE_PIXELART);
#endif
    if (!impl_->ensure_present_texture(fb_width, fb_height)) {
        std::fprintf(stderr, "SDL_CreateTexture failed: %s\n", SDL_GetError());
        shutdown();
        return false;
    }
    SDL_HideCursor();
    if (start_fullscreen) {
        SDL_RaiseWindow(impl_->window);
        int sw = 0, sh = 0;
        if (impl_->desktop_size(sw, sh)) {
            int fw = 0, fh = 0;
            impl_->fullscreen_fb_for(sw, sh, fw, fh);
            resize_framebuffer(fw, fh);
        }
    }
    return true;
}

bool VideoSDL3::resize_framebuffer(int fb_width, int fb_height) {
    if (!impl_ || !impl_->renderer) return false;
    fb_width = std::max(640, fb_width);
    fb_height = std::max(400, fb_height);
    impl_->fb_width = fb_width;
    impl_->fb_height = fb_height;
    return impl_->ensure_present_texture(fb_width, fb_height);
}

bool VideoSDL3::set_windowed_resolution(int fb_width, int fb_height) {
    if (!impl_ || !impl_->window) return false;
    fb_width = std::max(640, fb_width);
    fb_height = std::max(400, fb_height);
    impl_->windowed_fb_width = fb_width;
    impl_->windowed_fb_height = fb_height;
    impl_->window_scale = (fb_width <= 800) ? 2 : 1;
    if (!is_fullscreen()) {
        SDL_SetWindowSize(impl_->window, fb_width * impl_->window_scale, fb_height * impl_->window_scale);
        return resize_framebuffer(fb_width, fb_height);
    }
    int sw = 0, sh = 0, fw = fb_width, fh = fb_height;
    if (impl_->desktop_size(sw, sh)) impl_->fullscreen_fb_for(sw, sh, fw, fh);
    return resize_framebuffer(fw, fh);
}

bool VideoSDL3::handle_window_resized(int win_w, int win_h, int& out_fb_w, int& out_fb_h) {
    if (!impl_) return false;
    out_fb_w = impl_->fb_width;
    out_fb_h = impl_->fb_height;
    if (is_fullscreen()) {
        // macOS/Windows deliver the real fullscreen size asynchronously: re-fit width to the screen aspect.
        int fw = 0, fh = 0;
        impl_->fullscreen_fb_for(win_w, win_h, fw, fh);
        if (fw == impl_->fb_width && fh == impl_->fb_height) return false;
        resize_framebuffer(fw, fh);
        out_fb_w = impl_->fb_width;
        out_fb_h = impl_->fb_height;
        return true;
    }

    const int exp_w = impl_->windowed_fb_width * impl_->window_scale;
    const int exp_h = impl_->windowed_fb_height * impl_->window_scale;
    // Preserve integer-scaled 640x400 (1280x800 window) on Retina / window resize events
    if (std::abs(win_w - exp_w) <= 2 && std::abs(win_h - exp_h) <= 2) {
        if (impl_->fb_width != impl_->windowed_fb_width || impl_->fb_height != impl_->windowed_fb_height) {
            resize_framebuffer(impl_->windowed_fb_width, impl_->windowed_fb_height);
            out_fb_w = impl_->fb_width;
            out_fb_h = impl_->fb_height;
            return true;
        }
        return false;
    }

    const int nw = std::max(640, win_w / std::max(1, impl_->window_scale));
    const int nh = std::max(400, win_h / std::max(1, impl_->window_scale));
    impl_->windowed_fb_width = nw;
    impl_->windowed_fb_height = nh;
    resize_framebuffer(nw, nh);
    out_fb_w = impl_->fb_width;
    out_fb_h = impl_->fb_height;
    return true;
}

void VideoSDL3::toggle_fullscreen() {
    if (!impl_ || !impl_->window) return;
    impl_->fullscreen = !is_fullscreen();
    SDL_SetWindowFullscreen(impl_->window, impl_->fullscreen);
    if (!impl_->fullscreen) {
        SDL_SetWindowMouseGrab(impl_->window, false);
        SDL_SetWindowSize(impl_->window,
                          impl_->windowed_fb_width * impl_->window_scale,
                          impl_->windowed_fb_height * impl_->window_scale);
        resize_framebuffer(impl_->windowed_fb_width, impl_->windowed_fb_height);
        return;
    }
    int sw = 0, sh = 0, fw = impl_->windowed_fb_width, fh = impl_->windowed_fb_height;
    if (impl_->desktop_size(sw, sh)) impl_->fullscreen_fb_for(sw, sh, fw, fh);
    resize_framebuffer(fw, fh);
}

bool VideoSDL3::is_fullscreen() const {
    if (!impl_ || !impl_->window) return false;
    return (SDL_GetWindowFlags(impl_->window) & SDL_WINDOW_FULLSCREEN) != 0;
}

bool VideoSDL3::has_focus() const {
    if (!impl_ || !impl_->window) return false;
    return (SDL_GetWindowFlags(impl_->window) & SDL_WINDOW_INPUT_FOCUS) != 0;
}

void VideoSDL3::set_mouse_grab(bool grab) {
    if (!impl_ || !impl_->window) return;
    if (SDL_GetWindowMouseGrab(impl_->window) != grab) {
        SDL_SetWindowMouseGrab(impl_->window, grab);
    }
}

void VideoSDL3::get_fb_size(int& w, int& h) const {
    if (!impl_) return;
    w = impl_->fb_width;
    h = impl_->fb_height;
}

void VideoSDL3::get_output_size(int& out_w, int& out_h) const {
    if (!impl_ || !impl_->renderer) {
        out_w = impl_ ? impl_->fb_width : 1280;
        out_h = impl_ ? impl_->fb_height : 720;
        return;
    }
    if (!SDL_GetRenderOutputSize(impl_->renderer, &out_w, &out_h) || out_w <= 0 || out_h <= 0) {
        out_w = impl_->fb_width;
        out_h = impl_->fb_height;
    }
}

void VideoSDL3::get_mouse_logical(int& lx, int& ly, bool& inside_window) const {
    if (!impl_ || !impl_->window || !impl_->renderer) {
        inside_window = false;
        return;
    }
    const SDL_WindowFlags wf = SDL_GetWindowFlags(impl_->window);
    const bool focused = (wf & SDL_WINDOW_INPUT_FOCUS) != 0;
    const bool mouse_focus = (wf & SDL_WINDOW_MOUSE_FOCUS) != 0;
    const bool fs = (wf & SDL_WINDOW_FULLSCREEN) != 0;

    float mx = 0.0f, my = 0.0f;
    if (fs && focused) {
        // In fullscreen, global mouse relative to window origin stays valid even at exact pixel 0 or screen edge
        float gx = 0.0f, gy = 0.0f;
        int win_x = 0, win_y = 0;
        SDL_GetGlobalMouseState(&gx, &gy);
        SDL_GetWindowPosition(impl_->window, &win_x, &win_y);
        mx = gx - static_cast<float>(win_x);
        my = gy - static_cast<float>(win_y);
        inside_window = true;
    } else {
        SDL_GetMouseState(&mx, &my);
        inside_window = focused && mouse_focus;
    }

    float rx = mx, ry = my;
    SDL_RenderCoordinatesFromWindow(impl_->renderer, mx, my, &rx, &ry);
    const int log_w = (impl_->active_log_w > 0) ? impl_->active_log_w
                    : ((impl_->active_tex_w > 0) ? impl_->active_tex_w : impl_->fb_width);
    const int log_h = (impl_->active_log_h > 0) ? impl_->active_log_h
                    : ((impl_->active_tex_h > 0) ? impl_->active_tex_h : impl_->fb_height);
    lx = std::clamp(static_cast<int>(rx), 0, std::max(0, log_w - 1));
    ly = std::clamp(static_cast<int>(ry), 0, std::max(0, log_h - 1));
}

void VideoSDL3::present(Framebuffer& fb) {
    present_logical(fb, fb.width(), fb.height());
}

void VideoSDL3::present_logical(Framebuffer& fb, int logical_w, int logical_h) {
    if (!impl_ || !impl_->renderer) return;
    // The game draws its own MOUSE.R16 cursor. macOS (and Windows on focus/fullscreen changes) can bring the
    // system pointer back after the one-time SDL_HideCursor at init, giving two cursors in the menus; keep it
    // hidden while our window has focus.
    if (SDL_CursorVisible() && (SDL_GetWindowFlags(impl_->window) & SDL_WINDOW_INPUT_FOCUS) != 0) {
        SDL_HideCursor();
    }
    if (!impl_->ensure_present_texture(fb.width(), fb.height(), logical_w, logical_h)) return;
    SDL_UpdateTexture(
        impl_->texture,
        nullptr,
        fb.resolve_argb8888(),
        fb.width() * static_cast<int>(sizeof(uint32_t))
    );
    SDL_SetRenderDrawColor(impl_->renderer, 0, 0, 0, 255);
    SDL_RenderClear(impl_->renderer);
    SDL_RenderTexture(impl_->renderer, impl_->texture, nullptr, nullptr);
    SDL_RenderPresent(impl_->renderer);
}

void VideoSDL3::map_window_to_logical(float wx, float wy, int& lx, int& ly) const {
    if (!impl_ || !impl_->renderer) {
        lx = static_cast<int>(wx);
        ly = static_cast<int>(wy);
        return;
    }
    float rx = wx;
    float ry = wy;
    SDL_RenderCoordinatesFromWindow(impl_->renderer, wx, wy, &rx, &ry);
    lx = static_cast<int>(rx);
    ly = static_cast<int>(ry);
}

void VideoSDL3::shutdown() {
    if (!impl_) return;
    SDL_ShowCursor();
    if (impl_->texture) SDL_DestroyTexture(impl_->texture);
    if (impl_->renderer) SDL_DestroyRenderer(impl_->renderer);
    if (impl_->window) SDL_DestroyWindow(impl_->window);
    delete impl_;
    impl_ = nullptr;
    SDL_Quit();
}

}  // namespace d2k
