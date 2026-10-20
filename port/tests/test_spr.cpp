#include <vector>

#include "assets/spr.h"
#include "test.h"

TEST("SPR linear frames are row-major and back to back") {
    const std::vector<uint8_t> f = {2, 2, 1, 1, 2, 10, 11, 7, 8, 9};
    auto bank = q::decode_spr(f, q::PixelOrder::Linear);
    CHECK_EQ(bank.frames.size(), size_t{2});
    CHECK_EQ(bank.frames[0].w, 2);
    CHECK_EQ(bank.frames[0].at(1, 0), 11);
    CHECK_EQ(bank.frames[1].h, 2);
    CHECK_EQ(bank.frames[1].at(0, 1), 8);
}

TEST("SPR planar frames are de-interleaved into row-major") {
    // 8x2 frame, plane p holds columns p and p+4 for both rows.
    std::vector<uint8_t> f = {1, 8, 2};
    for (int p = 0; p < 4; ++p)
        for (int y = 0; y < 2; ++y)
            for (int i = 0; i < 2; ++i) f.push_back(static_cast<uint8_t>(y * 8 + p + 4 * i));
    auto bank = q::decode_spr(f, q::PixelOrder::Planar);
    for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 8; ++x) CHECK_EQ(bank.frames[0].at(x, y), y * 8 + x);
}

TEST("SPR truncated pixel data throws") {
    const std::vector<uint8_t> f = {1, 4, 4, 0, 0};
    CHECK_THROWS(q::decode_spr(f, q::PixelOrder::Linear));
}

TEST("SPR pixel order table") {
    CHECK(q::spr_pixel_order("WALL1.SPR") == q::PixelOrder::Linear);
    CHECK(q::spr_pixel_order("cab1spr.spr") == q::PixelOrder::Linear);
    CHECK(q::spr_pixel_order("FONT.SPR") == q::PixelOrder::Linear);
    CHECK(q::spr_pixel_order("FONT2.SPR") == q::PixelOrder::Planar);
    CHECK(q::spr_pixel_order("WHEELSPR.SPR") == q::PixelOrder::Planar);
    CHECK(q::spr_pixel_order("BODA17.SPR") == q::PixelOrder::Planar);
    CHECK(q::spr_pixel_order("OW52.SPR") == q::PixelOrder::Planar);
    CHECK(q::spr_pixel_order("OW61.SPR") == q::PixelOrder::Linear);
}
