#include <vector>

#include "assets/img.h"
#include "test.h"

namespace {

// Builds an IMAGEX file with a non-compressing LZW stream: 8-bit min code
// size, every pixel emitted as a literal 9-bit code, with a CLEAR every 250
// codes so the code size never grows.
std::vector<uint8_t> make_img(int w, int h, const std::vector<uint8_t>& pixels) {
    std::vector<uint8_t> f = {'I', 'M', 'A', 'G', 'E', 'X', 0x40, 0x01, 0xC8, 0x00, 0xF7, 0, 0};
    for (int i = 0; i < 256; ++i) {  // palette: r = i, g = 255 - i, b = 0x80
        f.push_back(static_cast<uint8_t>(i));
        f.push_back(static_cast<uint8_t>(255 - i));
        f.push_back(0x80);
    }
    f.insert(f.end(), {0x2C, 0, 0, 0, 0,
                       static_cast<uint8_t>(w), static_cast<uint8_t>(w >> 8),
                       static_cast<uint8_t>(h), static_cast<uint8_t>(h >> 8), 0x00, 8});

    std::vector<uint8_t> bits;
    uint32_t acc = 0;
    int nacc = 0;
    auto put = [&](int code) {
        acc |= static_cast<uint32_t>(code) << nacc;
        nacc += 9;
        while (nacc >= 8) { bits.push_back(static_cast<uint8_t>(acc)); acc >>= 8; nacc -= 8; }
    };
    put(256);
    for (size_t i = 0; i < pixels.size(); ++i) {
        if (i && i % 250 == 0) put(256);
        put(pixels[i]);
    }
    put(257);
    if (nacc) bits.push_back(static_cast<uint8_t>(acc));

    for (size_t i = 0; i < bits.size(); i += 255) {
        size_t n = std::min<size_t>(255, bits.size() - i);
        f.push_back(static_cast<uint8_t>(n));
        f.insert(f.end(), bits.begin() + static_cast<long>(i), bits.begin() + static_cast<long>(i + n));
    }
    f.push_back(0);
    f.push_back(0x3B);
    return f;
}

}  // namespace

TEST("IMG full-screen image decodes pixel-exact") {
    std::vector<uint8_t> px(64000);
    for (size_t i = 0; i < px.size(); ++i) px[i] = static_cast<uint8_t>(i * 7 + i / 320);
    auto img = q::decode_img(make_img(320, 200, px));
    CHECK(img.pixels.px == px);
}

TEST("IMG palette keeps 6-bit DAC values") {
    auto img = q::decode_img(make_img(1, 1, {0}));
    CHECK_EQ(img.palette.vga[3 * 10 + 0], 10 >> 2);
    CHECK_EQ(img.palette.vga[3 * 10 + 1], (255 - 10) >> 2);
    CHECK_EQ(img.palette.vga[3 * 10 + 2], 0x80 >> 2);
    // index 255 = (255, 0, 0x80) -> 6-bit (63, 0, 32) -> expanded (255, 0, 0x82)
    CHECK_EQ(img.palette.argb(255), 0xFFFF0082u);
}

TEST("IMG narrow images are right-aligned like the game") {
    auto img = q::decode_img(make_img(2, 2, {1, 2, 3, 4}));
    CHECK_EQ(img.pixels.at(318, 0), 1);
    CHECK_EQ(img.pixels.at(319, 0), 2);
    CHECK_EQ(img.pixels.at(318, 1), 3);
    CHECK_EQ(img.pixels.at(319, 1), 4);
    CHECK_EQ(img.pixels.at(0, 0), 0);
}

TEST("IMG truncated header throws") {
    auto f = make_img(1, 1, {0});
    f.resize(20);
    CHECK_THROWS(q::decode_img(f));
}
