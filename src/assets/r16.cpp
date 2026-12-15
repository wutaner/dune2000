#include "assets/r16.h"

#include <cstdio>
#include <cstring>
#include <fstream>

namespace d2k {

namespace {
constexpr size_t kR16EntryHeaderSize = 29;

bool parse_one_r16_sprite(const std::vector<uint8_t>& buf, size_t& pos,
                          std::shared_ptr<Palette16>& last_palette,
                          std::unique_ptr<SpriteR16>& out_spr,
                          const std::string& path) {
    const size_t file_size = buf.size();
    if (pos >= file_size) return false;
    const uint8_t flag = buf[pos];
    if (flag == 0) {
        out_spr.reset();
        pos += 1;
        return true;
    }
    if (flag != 1 && flag != 2) {
        std::fprintf(stderr, "ArchiveR16: unexpected flag 0x%02x at offset 0x%zx in %s\n",
                     flag, pos, path.c_str());
        return false;
    }
    if (pos + kR16EntryHeaderSize > file_size) {
        std::fprintf(stderr, "ArchiveR16: truncated header at 0x%zx in %s\n", pos, path.c_str());
        return false;
    }

    auto spr = std::make_unique<SpriteR16>();
    const uint8_t* h = buf.data() + pos;
    uint32_t has_pixels = 0;
    uint32_t has_palette = 0;
    std::memcpy(&spr->width, h + 1, 4);
    std::memcpy(&spr->height, h + 5, 4);
    std::memcpy(&spr->offset_x, h + 9, 4);
    std::memcpy(&spr->offset_y, h + 13, 4);
    std::memcpy(&has_pixels, h + 17, 4);
    std::memcpy(&has_palette, h + 21, 4);
    spr->bpp = h[25];
    spr->aligned_h = h[26];   // TImage +0x19: art height (0x49b7f0.c:131, 0x49ca10.c:79 add it to y)
    spr->aligned_w = h[27];   // TImage +0x1a: art width (0x49ca10.c:78 adds it to x)
    pos += kR16EntryHeaderSize;

    if (has_pixels != 0) {
        if (spr->width <= 0 || spr->height <= 0 || spr->width > 4096 || spr->height > 4096) {
            std::fprintf(stderr, "ArchiveR16: bad sprite size %dx%d in %s\n", spr->width, spr->height, path.c_str());
            return false;
        }
        const size_t npix = static_cast<size_t>(spr->width) * static_cast<size_t>(spr->height);
        if (spr->bpp == 16) {
            const size_t nbytes = npix * sizeof(uint16_t);
            if (pos + nbytes > file_size) return false;
            spr->pixels16.resize(npix);
            std::memcpy(spr->pixels16.data(), buf.data() + pos, nbytes);
            pos += nbytes;
        } else if (spr->bpp == 8) {
            if (pos + npix > file_size) return false;
            spr->pixels8.resize(npix);
            std::memcpy(spr->pixels8.data(), buf.data() + pos, npix);
            pos += npix;
        } else {
            std::fprintf(stderr, "ArchiveR16: invalid bpp %u in %s\n", spr->bpp, path.c_str());
            return false;
        }
    }

    if (has_palette != 0) {
        if (flag == 1) {
            if (pos + 8 + 512 > file_size) return false;
            pos += 8;  // TPalette header
            auto pal = std::make_shared<Palette16>();
            std::memcpy(pal->data(), buf.data() + pos, 512);
            pos += 512;
            last_palette = pal;
            spr->palette = pal;
        } else if (flag == 2) {
            spr->palette = last_palette;
        }
    }

    out_spr = std::move(spr);
    return true;
}
}  // namespace

bool ArchiveR16::load(const std::string& path) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) {
        std::fprintf(stderr, "ArchiveR16: failed to open %s\n", path.c_str());
        return false;
    }
    const size_t file_size = static_cast<size_t>(f.tellg());
    f.seekg(0);
    std::vector<uint8_t> buf(file_size);
    if (!f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(file_size))) {
        return false;
    }

    sprites_.clear();
    std::shared_ptr<Palette16> last_palette;
    size_t pos = 0;

    while (pos < file_size) {
        std::unique_ptr<SpriteR16> spr;
        if (!parse_one_r16_sprite(buf, pos, last_palette, spr, path)) return false;
        sprites_.push_back(std::move(spr));
    }

    return !sprites_.empty();
}

bool UiArchiveR16::load(const std::string& path) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) {
        std::fprintf(stderr, "UiArchiveR16: failed to open %s\n", path.c_str());
        return false;
    }
    const size_t file_size = static_cast<size_t>(f.tellg());
    f.seekg(0);
    std::vector<uint8_t> buf(file_size);
    if (!f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(file_size))) {
        return false;
    }

    std::shared_ptr<Palette16> last_palette;
    size_t pos = 0;

    for (size_t i = 0; i < buttons.size(); ++i) {
        if (pos + 8 > file_size) return false;
        std::memcpy(&buttons[i].x, buf.data() + pos, 4);
        std::memcpy(&buttons[i].y, buf.data() + pos + 4, 4);
        pos += 8;
        if (!parse_one_r16_sprite(buf, pos, last_palette, buttons[i].up, path)) return false;
        if (!parse_one_r16_sprite(buf, pos, last_palette, buttons[i].down, path)) return false;
        if (!parse_one_r16_sprite(buf, pos, last_palette, buttons[i].bg, path)) return false;
    }

    if (!parse_one_r16_sprite(buf, pos, last_palette, power_bg, path)) return false;
    if (!parse_one_r16_sprite(buf, pos, last_palette, power_red, path)) return false;
    if (!parse_one_r16_sprite(buf, pos, last_palette, power_yellow, path)) return false;
    if (!parse_one_r16_sprite(buf, pos, last_palette, power_green, path)) return false;
    if (!parse_one_r16_sprite(buf, pos, last_palette, mission_accomplished, path)) return false;
    if (!parse_one_r16_sprite(buf, pos, last_palette, mission_failed, path)) return false;
    for (int i = 0; i < 3; ++i) {
        if (!parse_one_r16_sprite(buf, pos, last_palette, radar_crests[i], path)) return false;
    }
    if (!parse_one_r16_sprite(buf, pos, last_palette, radar_blank_bg, path)) return false;

    return pos == file_size;
}

bool RawImage16::load(const std::string& path, int w, int h) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) {
        std::fprintf(stderr, "RawImage16: failed to open %s\n", path.c_str());
        return false;
    }
    const size_t expected = static_cast<size_t>(w) * static_cast<size_t>(h) * sizeof(uint16_t);
    const size_t file_size = static_cast<size_t>(f.tellg());
    if (file_size < expected) {
        std::fprintf(stderr, "RawImage16: %s too small (%zu < %zu)\n", path.c_str(), file_size, expected);
        return false;
    }
    f.seekg(0);
    width = w;
    height = h;
    pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
    return static_cast<bool>(
        f.read(reinterpret_cast<char*>(pixels.data()), static_cast<std::streamsize>(expected))
    );
}

}  // namespace d2k
