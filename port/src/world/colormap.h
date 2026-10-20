#pragma once
// Depth-fog colour maps (build_fog_colormaps 0x34094; renderer_spec §8).
// Colormap i blends every palette entry i/16 of the way toward the fog colour
// and maps it back to the palette with the game's own 3-d tree search, which
// only considers colours within +-10 (6-bit units) on each channel.

#include <array>
#include <cstdint>

#include "core/palette.h"

namespace q {

using Colormap = std::array<uint8_t, 256>;

// Nearest-colour search exactly as kd_build_palette 0x35950 / kd_nearest_colour 0x35bfc.
class PaletteTree {
public:
    explicit PaletteTree(const Palette& pal);
    // Returns the palette index, or 0xFF if nothing lies within the range box.
    uint8_t nearest(int r, int g, int b, int range = 10) const;

private:
    struct Node {
        std::array<uint8_t, 3> key{};  // g, r, b
        int idx = -1;
        int left = 0, right = 0;
    };
    static constexpr int kHead = 0, kNil = 257;
    std::array<Node, 258> nodes_{};
};

struct FogTables {
    std::array<Colormap, 16> maps{};
    // Actor tint tables (build_tint_table 0x34624): as the fog maps, except
    // the grey ramp 0x90..0x9f is recoloured and darkened toward black.
    std::array<std::array<Colormap, 16>, 8> tints{};
    uint8_t fill = 0;  // palette index nearest the fog colour (sky fill / clear colour)

    // Colormap for a shade value (z*256/fog_distance), clamped like the game.
    const Colormap& for_shade(int shade) const;
};

FogTables build_fog_tables(const Palette& pal, const std::array<uint8_t, 3>& fog_rgb6);

}  // namespace q
