#pragma once
// .IMG full-screen images: a GIF87a file whose signature was overwritten with
// "IMAGEX". Decoded the way the game's reader does it (load_img 0x33c3c,
// derived from IJG rdgif.c): always into a 320x200 buffer, rows right-aligned,
// rows past 200 dropped. See notes/images.md.

#include <cstdint>
#include <span>

#include "core/image.h"
#include "core/palette.h"

namespace q {

struct ImgFile {
    Indexed8 pixels{kScreenW, kScreenH};
    Palette palette;
};

ImgFile decode_img(std::span<const uint8_t> file);

}  // namespace q
