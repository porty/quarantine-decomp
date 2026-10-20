#pragma once
// LZSS used by .KPG frames and KEMOMAP*.ZZZ (lzss_decompress 0x44a90).
// Flag byte per 8 tokens, MSB first; set bit = 2-byte back-reference with an
// 11-bit distance (1..2048) and length (b1 >> 3) + 3.

#include <cstdint>
#include <span>
#include <vector>

#include "core/image.h"
#include "core/palette.h"

namespace q {

std::vector<uint8_t> lzss_decompress(std::span<const uint8_t> src);

// KEMOMAPn.ZZZ: 768-byte 6-bit palette + LZSS-compressed 320x200 image
// (load_zzz_image 0x44a30). The four files are quadrants of a 640x400 map.
struct ZzzFile {
    Indexed8 pixels{kScreenW, kScreenH};
    Palette palette;
};
ZzzFile decode_zzz(std::span<const uint8_t> file);

}  // namespace q
