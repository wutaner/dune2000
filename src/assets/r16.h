#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace d2k {

using Palette16 = std::array<uint16_t, 256>;  // RGB555

struct SpriteR16 {
    int32_t width = 0;
    int32_t height = 0;
    int32_t offset_x = 0;
    int32_t offset_y = 0;
    uint8_t bpp = 0;  // 8 or 16
    uint8_t aligned_w = 0;
    uint8_t aligned_h = 0;
    std::vector<uint8_t> pixels8;
    std::vector<uint16_t> pixels16;
    std::shared_ptr<Palette16> palette;
};

class ArchiveR16 {
public:
    // Faithful Port of SetTImageToResource (0x460550)
    bool load(const std::string& path);
    size_t count() const { return sprites_.size(); }
    const SpriteR16* get(size_t index) const {
        return index < sprites_.size() ? sprites_[index].get() : nullptr;
    }

private:
    std::vector<std::unique_ptr<SpriteR16>> sprites_;
};

struct UiButtonR16 {
    int32_t x = 0;  // canonical 640x400 x (sidebar buttons have x >= 480 -> offset = x - 480)
    int32_t y = 0;  // canonical 640x400 y
    std::unique_ptr<SpriteR16> up;
    std::unique_ptr<SpriteR16> down;
    std::unique_ptr<SpriteR16> bg;
};

// Faithful Port of LoadUIGraphics (0x460fe4) for UI_ENG.R16
struct UiArchiveR16 {
    std::array<UiButtonR16, 15> buttons{};
    std::unique_ptr<SpriteR16> power_bg;                 // DAT_006d6130 (10x200 unlit)
    std::unique_ptr<SpriteR16> power_red;                // DAT_006d6134 (10x200 POWERR)
    std::unique_ptr<SpriteR16> power_yellow;             // DAT_006d6138 (10x200 POWERY)
    std::unique_ptr<SpriteR16> power_green;              // DAT_006d613c (10x200 POWERG)
    std::unique_ptr<SpriteR16> mission_accomplished;     // DAT_006d8d90 (133x31)
    std::unique_ptr<SpriteR16> mission_failed;           // DAT_006dc010 (67x31)
    std::array<std::unique_ptr<SpriteR16>, 3> radar_crests{};  // DAT_006d8d98..a0 (128x128 Atreides/Harkonnen/Ordos)
    std::unique_ptr<SpriteR16> radar_blank_bg;           // DAT_00782768 (128x128 scanline frame)

    bool load(const std::string& path);
};

// Raw headerless 16-bit RGB555 image (UIBB.R16 = 640x400, UIBB.640x480.R16 = 640x480)
struct RawImage16 {
    int width = 0;
    int height = 0;
    std::vector<uint16_t> pixels;
    bool load(const std::string& path, int w, int h);
};

}  // namespace d2k
