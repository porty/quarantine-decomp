#pragma once
// .SPR sprite banks: u8 frame count, (u8 w, u8 h) per frame, then raw 8-bit
// pixels back to back. Colour 0 is transparent. Pixel order is not stored in
// the file: 3D-view graphics are row-major, HUD/menu graphics are in Mode X
// plane order (4 blocks, block p = columns p, p+4, ...). See notes/sprites.md.
// Decoded frames are always row-major.

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "core/image.h"

namespace q {

enum class PixelOrder { Linear, Planar };

struct SpriteBank {
    std::vector<Indexed8> frames;
};

SpriteBank decode_spr(std::span<const uint8_t> file, PixelOrder order);

// Which order the game uses for a given file name (case-insensitive).
PixelOrder spr_pixel_order(const std::string& filename);

}  // namespace q
