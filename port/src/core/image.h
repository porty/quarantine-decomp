#pragma once
// 8-bit indexed images. The whole game renders into one 320x200 of these.

#include <algorithm>
#include <cstdint>
#include <vector>

namespace q {

constexpr int kScreenW = 320;
constexpr int kScreenH = 200;

struct Indexed8 {
    int w = 0;
    int h = 0;
    std::vector<uint8_t> px;  // row-major, w*h

    Indexed8() = default;
    Indexed8(int width, int height, uint8_t fill = 0)
        : w(width), h(height), px(static_cast<size_t>(width) * height, fill) {}

    uint8_t& at(int x, int y) { return px[static_cast<size_t>(y) * w + x]; }
    uint8_t at(int x, int y) const { return px[static_cast<size_t>(y) * w + x]; }
    void clear(uint8_t c = 0) { std::fill(px.begin(), px.end(), c); }
};

// Copy src onto dst at (x, y), clipped. Colour 0 is skipped when transparent.
inline void blit(Indexed8& dst, const Indexed8& src, int x, int y, bool transparent) {
    int x0 = std::max(0, -x), y0 = std::max(0, -y);
    int x1 = std::min(src.w, dst.w - x), y1 = std::min(src.h, dst.h - y);
    for (int sy = y0; sy < y1; ++sy) {
        for (int sx = x0; sx < x1; ++sx) {
            uint8_t c = src.at(sx, sy);
            if (!transparent || c != 0) dst.at(x + sx, y + sy) = c;
        }
    }
}

}  // namespace q
