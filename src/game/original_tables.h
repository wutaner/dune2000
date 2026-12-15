#pragma once
#include <cstdint>

namespace d2k {

// Extracted verbatim from DUNE2000.DAT .data section
inline constexpr uint16_t kThickSpiceTiles[4] = { 300, 301, 320, 321 };

inline constexpr uint8_t kShroudAutotileLut[256] = {
     0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0, 13,  0,  0,  0, 13,
     0,  0,  0,  0,  0,  0, 12, 12,  0,  0,  0, 13,  0,  0, 12,  3,
     0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0, 13,  0,  0,  0, 13,
     0,  0,  0,  0,  0,  0, 12, 12,  0,  0,  0, 13,  0,  0, 12,  3,
     0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0, 13,  0,  0,  0, 13,
     0,  0,  0,  0,  0,  0, 12, 12,  0,  0,  0, 13,  0,  0, 12,  3,
     0,  0,  0,  0,  0,  0,  0,  0, 11, 11, 11,  5, 11, 11, 11,  5,
     0,  0,  0,  0,  0,  0, 12, 12, 11, 11, 11,  5, 11, 11, 15,  2,
     0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0, 13,  0,  0,  0, 13,
     0,  0,  0,  0,  0,  0, 12, 12,  0,  0,  0, 13,  0,  0, 12,  3,
     0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0, 13,  0,  0,  0, 13,
     0,  0,  0,  0,  0,  0, 12, 12,  0,  0,  0, 13,  0,  0, 12,  3,
     0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0, 13,  0,  0,  0, 13,
    10, 10, 10, 10, 10, 10,  6,  6, 10, 10, 10, 14, 10, 10,  6,  4,
     0,  0,  0,  0,  0,  0,  0,  0, 11, 11, 11,  5, 11, 11, 11,  5,
    10, 10, 10, 10, 10, 10,  6,  6,  8,  8,  8,  7,  8,  8,  9,  1,
};

inline constexpr uint16_t kSpiceAutotileLut[256] = {
    794, 794, 765, 765, 794, 794, 765, 765, 767, 767, 753, 763, 767, 767, 753, 763,
    766, 766, 752, 752, 766, 766, 762, 762, 792, 792, 757, 798, 792, 792, 799, 771,
    794, 794, 765, 765, 794, 794, 765, 765, 767, 767, 753, 763, 767, 767, 753, 763,
    766, 766, 752, 762, 766, 766, 762, 762, 792, 792, 757, 798, 792, 792, 799, 771,
    764, 764, 791, 791, 764, 764, 791, 791, 751, 751, 755, 777, 751, 751, 755, 777,
    750, 750, 754, 754, 750, 750, 776, 776, 756, 756, 790, 780, 756, 756, 781, 788,
    764, 764, 791, 791, 764, 764, 791, 791, 761, 761, 797, 769, 761, 761, 797, 769,
    750, 750, 754, 754, 750, 750, 776, 776, 778, 778, 782, 784, 778, 778, 789, 775,
    794, 794, 765, 765, 794, 794, 765, 765, 767, 767, 753, 763, 767, 767, 753, 763,
    766, 766, 752, 752, 766, 766, 762, 762, 792, 792, 757, 798, 792, 792, 799, 771,
    794, 794, 765, 765, 794, 794, 765, 765, 767, 767, 753, 763, 767, 767, 753, 763,
    766, 766, 752, 752, 766, 766, 762, 762, 792, 792, 757, 798, 792, 792, 799, 771,
    764, 764, 791, 791, 764, 764, 791, 791, 751, 751, 755, 777, 751, 751, 755, 777,
    760, 760, 796, 796, 760, 760, 770, 770, 779, 779, 783, 786, 779, 779, 787, 774,
    764, 764, 791, 791, 764, 764, 791, 791, 761, 761, 797, 769, 761, 761, 797, 769,
    760, 760, 796, 796, 760, 760, 770, 770, 768, 768, 785, 773, 768, 768, 772, 793,
};

inline constexpr uint8_t kSelectionBoxHeight[8] = { 19, 24, 32, 64, 96, 32, 0, 0 };

// Q16.16 32-direction sin/cos tables (0x44b090 -> DAT_006e9840 / DAT_00704a98, trunc_i32(65536 * sin/cos(d * 2*pi / 32)))
// Convention: dir 0 = North (0, -1), dir 8 = East (+1, 0), dir 16 = South (0, +1), dir 24 = West (-1, 0)
// Step: dx_fp = (speed_fp * kSinDir32Q16[dir & 31]) >> 16, dy_fp = -((speed_fp * kCosDir32Q16[dir & 31]) >> 16)
inline constexpr int32_t kSinDir32Q16[32] = {
        0,  12785,  25079,  36409,  46340,  54491,  60547,  64276,
    65536,  64276,  60547,  54491,  46340,  36409,  25079,  12785,
        0, -12785, -25079, -36409, -46340, -54491, -60547, -64276,
   -65536, -64276, -60547, -54491, -46340, -36409, -25079, -12785,
};

inline constexpr int32_t kCosDir32Q16[32] = {
    65536,  64276,  60547,  54491,  46340,  36409,  25079,  12785,
        0, -12785, -25079, -36409, -46340, -54491, -60547, -64276,
   -65536, -64276, -60547, -54491, -46340, -36409, -25079, -12785,
        0,  12785,  25079,  36409,  46340,  54491,  60547,  64276,
};

// Integer floor(sqrt(n)) matching x87 fsqrt + __ftol truncation across all architectures
inline constexpr uint32_t isqrt64(uint64_t n) {
    if (n == 0) return 0;
    uint64_t x = n;
    uint64_t y = (x + 1u) >> 1;
    while (y < x) {
        x = y;
        y = (x + n / x) >> 1;
    }
    return static_cast<uint32_t>(x);
}

inline constexpr uint32_t isqrt32(uint32_t n) {
    return isqrt64(static_cast<uint64_t>(n));
}

// Port of Angle4096 (FUN_0049e160 + polynomial coefficients at 0x4e95b0: {10429, 109, 4290, 2246, 300}).
// Note: DUNE2000.DAT callers pass (-dx, dy) (see 0x494fd0.c:156); angle4096_vec(dx, dy) takes standard (dx, dy)
// where North=(0,-1)->0/4095, East=(+1,0)->1023, South=(0,+1)->2048, West=(-1,0)->3072.
inline constexpr uint16_t angle4096_vec(int32_t dx, int32_t dy) {
    if (dx == 0 && dy == 0) return 0;
    int64_t p1 = -static_cast<int64_t>(dx);
    int64_t p2 = static_cast<int64_t>(dy);
    int quad = 0;
    if (p1 < 0) {
        quad = 1;
        p1 = -p1;
    }
    if (p2 < 0) {
        quad += 2;
        p2 = -p2;
    }
    const int64_t v1 = (p2 < p1) ? ((p2 << 15) / p1) : ((p1 << 15) / p2);
    const int64_t v3 = (v1 * v1) >> 15;
    const int64_t v4 = (v3 * v1) >> 15;
    const int64_t v5 = (v4 * v1) >> 15;
    int64_t poly = ((((109 * v3) >> 15) + ((10429 * v1) >> 15) - ((4290 * v4) >> 15)) +
                    ((2246 * v5) >> 15)) -
                   ((300 * ((v5 * v1) >> 15)) >> 15);
    if (p2 < p1) {
        poly = 0x4000 - poly;
    }
    const uint32_t u = static_cast<uint32_t>((poly >> 4) - 0x800) & 0xFFFu;
    switch (quad) {
        case 0: return static_cast<uint16_t>(u);
        case 1: return static_cast<uint16_t>((0xFFFu - u) & 0xFFFu);
        case 2: return static_cast<uint16_t>((0x7FFu - u) & 0xFFFu);
        default: return static_cast<uint16_t>((u - 0x800u) & 0xFFFu);
    }
}

inline constexpr uint8_t dir32_from_vec(int32_t dx, int32_t dy) {
    if (dx == 0 && dy == 0) return 0;
    return static_cast<uint8_t>(((angle4096_vec(dx, dy) + 64u) >> 7) & 31u);
}

// 0x6e9840 / 0x704a98 lookup helpers: entry[dir * 512 + k] = trunc_toward_zero(k * 2048 * sin/cos(dir * 2*pi / 32))
inline constexpr int32_t trig_sin_lut(uint8_t dir, int32_t k) {
    const int64_t num = static_cast<int64_t>(k) * static_cast<int64_t>(kSinDir32Q16[dir & 31u]);
    return static_cast<int32_t>(num / 32);
}

inline constexpr int32_t trig_cos_lut(uint8_t dir, int32_t k) {
    const int64_t num = static_cast<int64_t>(k) * static_cast<int64_t>(kCosDir32Q16[dir & 31u]);
    return static_cast<int32_t>(num / 32);
}

}  // namespace d2k
