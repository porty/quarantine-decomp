#include "core/palette.h"

#include "assets/byte_reader.h"

namespace q {

Palette Palette::from_rgb8(std::span<const uint8_t> rgb) {
    if (rgb.size() < 768) throw ParseError("palette shorter than 768 bytes");
    Palette p;
    for (size_t i = 0; i < 768; ++i) p.vga[i] = static_cast<uint8_t>(rgb[i] >> 2);
    return p;
}

Palette Palette::from_vga6(std::span<const uint8_t> rgb6) {
    if (rgb6.size() < 768) throw ParseError("palette shorter than 768 bytes");
    Palette p;
    for (size_t i = 0; i < 768; ++i) p.vga[i] = static_cast<uint8_t>(rgb6[i] & 0x3F);
    return p;
}

uint32_t Palette::argb(int index) const {
    auto expand = [](uint8_t v) -> uint32_t { return static_cast<uint32_t>((v << 2) | (v >> 4)); };
    const uint8_t* c = &vga[static_cast<size_t>(index) * 3];
    return 0xFF000000u | (expand(c[0]) << 16) | (expand(c[1]) << 8) | expand(c[2]);
}

}  // namespace q
