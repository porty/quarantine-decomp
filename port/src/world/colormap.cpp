#include "world/colormap.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace q {
namespace {

// depth_to_colormap 0x88c7a: shade level (shade >> 6) -> colormap.
constexpr std::array<uint8_t, 64> kDepthToColormap = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2,
    2, 2, 3, 3, 3, 3, 4, 4, 4, 5, 5, 5, 6, 6, 7, 7,
    7, 7, 8, 8, 9, 9, 10, 11, 12, 13, 13, 14, 14, 15, 15, 15,
};

}  // namespace

PaletteTree::PaletteTree(const Palette& pal) {
    for (auto& n : nodes_) n.left = n.right = kNil;
    nodes_[kHead].idx = -1;
    nodes_[kNil].idx = -1;

    auto rgb = [&](int i) {
        return std::array<int, 3>{pal.vga[static_cast<size_t>(i) * 3], pal.vga[static_cast<size_t>(i) * 3 + 1],
                                  pal.vga[static_cast<size_t>(i) * 3 + 2]};
    };
    // Start from the colour nearest mid-grey (31,31,31), strict <, initial best 512.
    int c0 = 0, best = 512;
    for (int i = 0; i < 256; ++i) {
        auto c = rgb(i);
        int d = (c[0] - 31) * (c[0] - 31) + (c[1] - 31) * (c[1] - 31) + (c[2] - 31) * (c[2] - 31);
        if (d < best) { best = d; c0 = i; }
    }
    std::vector<int> order;
    for (int i = c0; i >= 0; --i) order.push_back(i);
    for (int i = c0 + 1; i < 256; ++i) order.push_back(i);

    int next = 1;
    for (int pi : order) {
        auto c = rgb(pi);
        Node& nn = nodes_[static_cast<size_t>(next)];
        nn.key = {static_cast<uint8_t>(c[1]), static_cast<uint8_t>(c[0]), static_cast<uint8_t>(c[2])};
        nn.idx = pi;
        nn.left = nn.right = kNil;
        int p = kHead, cur = nodes_[kHead].right, axis = -1;
        bool right = true;
        while (cur != kNil) {
            p = cur;
            axis = (axis + 1) % 3;
            if (nn.key[static_cast<size_t>(axis)] < nodes_[static_cast<size_t>(cur)].key[static_cast<size_t>(axis)]) {
                cur = nodes_[static_cast<size_t>(cur)].left;
                right = false;
            } else {
                cur = nodes_[static_cast<size_t>(cur)].right;
                right = true;
            }
        }
        (right ? nodes_[static_cast<size_t>(p)].right : nodes_[static_cast<size_t>(p)].left) = next;
        ++next;
    }
}

uint8_t PaletteTree::nearest(int r, int g, int b, int range) const {
    const std::array<int, 3> t = {g, r, b};
    std::array<int, 3> lo{}, hi{};
    for (size_t a = 0; a < 3; ++a) { lo[a] = t[a] - range; hi[a] = t[a] + range; }
    int bestd = 11907, best = kNil;
    std::vector<std::pair<int, int>> stack = {{-1, kHead}};
    while (!stack.empty() && bestd != 0) {
        auto [axis, n] = stack.back();
        stack.pop_back();
        int cur = nodes_[static_cast<size_t>(n)].right;
        while (cur != kNil && bestd != 0) {
            axis = (axis + 1) % 3;
            const Node& c = nodes_[static_cast<size_t>(cur)];
            int k = c.key[static_cast<size_t>(axis)];
            if (k <= lo[static_cast<size_t>(axis)]) {
                cur = c.right;
            } else if (k > hi[static_cast<size_t>(axis)]) {
                cur = c.left;
            } else {
                stack.emplace_back(axis, cur);
                int dg = c.key[0] - g, dr = c.key[1] - r, db = c.key[2] - b;
                int d = dr * dr + dg * dg + db * db;
                if (d < bestd) { bestd = d; best = cur; }
                cur = c.left;
            }
        }
    }
    return static_cast<uint8_t>(nodes_[static_cast<size_t>(best)].idx);  // NIL -> -1 -> 0xFF
}

const Colormap& FogTables::for_shade(int shade) const {
    shade = std::clamp(shade, 0, 0xFFF);
    return maps[kDepthToColormap[static_cast<size_t>(shade >> 6)]];
}

FogTables build_fog_tables(const Palette& pal, const std::array<uint8_t, 3>& fog) {
    PaletteTree tree(pal);
    FogTables t;
    for (int i = 0; i < 16; ++i) {
        for (int c = 0; c < 256; ++c) {
            int ch[3];
            for (size_t k = 0; k < 3; ++k) {
                int p = pal.vga[static_cast<size_t>(c) * 3 + k];
                int delta = static_cast<int16_t>((fog[k] - p) * i) >> 4;
                ch[k] = (p + static_cast<uint8_t>(delta)) & 0xFF;
            }
            t.maps[static_cast<size_t>(i)][static_cast<size_t>(c)] = tree.nearest(ch[0], ch[1], ch[2]);
        }
    }
    t.fill = tree.nearest(fog[0], fog[1], fog[2]);

    // Tint functions 0x34244.. (m = grey level, all divisions truncate).
    auto tint = [](int k, int m, int& r, int& g, int& b) {
        switch (k) {
            case 0: r = 82 * m / 100; g = b = 27 * m / 100; break;
            case 1: r = 0; g = 100 * m / 150; b = 0; break;
            case 2: r = 54 * m / 130; g = 68 * m / 130; b = 85 * m / 130; break;
            case 3: r = g = m; b = 0; break;
            case 4: r = 99 * m / 130; g = 64 * m / 130; b = 43 * m / 130; break;
            case 5: r = g = b = m; break;
            case 6: r = 99 * m / 100; g = 60 * m / 100; b = 0; break;
            default: break;
        }
    };
    for (int k = 0; k < 8; ++k) {
        for (int i = 0; i < 16; ++i) {
            for (int c = 0; c < 256; ++c) {
                uint8_t out = t.maps[static_cast<size_t>(i)][static_cast<size_t>(c)];
                if (c >= 0x90 && c < 0xA0) {
                    int v = 63 - 3 * (c - 0x90);
                    int r = v, g = v, b = v;
                    tint(k, v, r, g, b);
                    r += static_cast<int16_t>(-r * i) >> 4;
                    g += static_cast<int16_t>(-g * i) >> 4;
                    b += static_cast<int16_t>(-b * i) >> 4;
                    out = tree.nearest(r, g, b);
                }
                t.tints[static_cast<size_t>(k)][static_cast<size_t>(i)][static_cast<size_t>(c)] = out;
            }
        }
    }
    return t;
}

}  // namespace q
