#pragma once
// VGA palette. Stored the way the game stores it: 256 RGB triplets of 6-bit
// DAC values (0..63). Expanded to 8-bit only when presenting.

#include <array>
#include <cstdint>
#include <span>

namespace q {

struct Palette {
    std::array<uint8_t, 768> vga{};

    // From 8-bit RGB as found in IMG files; the game keeps component >> 2.
    static Palette from_rgb8(std::span<const uint8_t> rgb);
    // From raw 6-bit DAC values (KEMOMAP*.ZZZ, FLI COLOR chunks).
    static Palette from_vga6(std::span<const uint8_t> rgb6);

    // 0xAARRGGBB with 6->8 bit expansion (v<<2 | v>>4, so 63 -> 255).
    uint32_t argb(int index) const;
};

}  // namespace q
