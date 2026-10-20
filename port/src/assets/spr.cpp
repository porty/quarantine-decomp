#include "assets/spr.h"

#include <algorithm>
#include <array>
#include <string_view>

#include "assets/byte_reader.h"
#include "assets/game_data.h"

namespace q {

SpriteBank decode_spr(std::span<const uint8_t> file, PixelOrder order) {
    ByteReader r(file);
    int n = r.u8();
    std::vector<std::pair<int, int>> sizes;
    for (int i = 0; i < n; ++i) {
        int w = r.u8();
        int h = r.u8();
        sizes.emplace_back(w, h);
    }

    SpriteBank bank;
    for (auto [w, h] : sizes) {
        auto src = r.bytes(static_cast<size_t>(w) * h);
        Indexed8 f(w, h);
        if (order == PixelOrder::Linear || w == 0 || h == 0) {
            std::copy(src.begin(), src.end(), f.px.begin());
        } else {
            if (w % 4 != 0) throw ParseError("SPR: planar frame width not a multiple of 4");
            int qw = w / 4;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                    f.at(x, y) = src[static_cast<size_t>((x & 3) * h * qw + y * qw + x / 4)];
        }
        bank.frames.push_back(std::move(f));
    }
    return bank;
}

PixelOrder spr_pixel_order(const std::string& filename) {
    std::string n = to_lower(filename);
    if (auto dot = n.rfind('.'); dot != std::string::npos) n.resize(dot);

    // Exact names and prefixes of everything drawn by the Mode X blitters
    // (derived from the loaders; see out/sprites/index.csv).
    static constexpr std::array<std::string_view, 15> kExact = {
        "askfont", "cabfont", "copyfont", "efont1", "font2", "inames", "mapicons",
        "optionc", "radar2", "ricons", "savefont", "uzispr2", "wayp2", "wheelspr", "ow41",
    };
    static constexpr std::array<std::string_view, 7> kPrefix = {
        "bfont", "boda", "cwicon", "moni", "pack", "wradar", "ow",
    };
    for (auto e : kExact)
        if (n == e) return PixelOrder::Planar;
    if (n == "ow61") return PixelOrder::Linear;  // projectile, drawn in 3D
    for (auto p : kPrefix)
        if (n.starts_with(p)) return PixelOrder::Planar;
    return PixelOrder::Linear;
}

}  // namespace q
