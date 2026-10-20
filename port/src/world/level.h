#pragma once
// Everything needed to render one city, loaded the way load_level (0x2b69c)
// does it.

#include <array>
#include <vector>

#include "assets/city.h"
#include "assets/game_data.h"
#include "assets/spr.h"
#include "core/image.h"
#include "core/palette.h"
#include "world/bsp.h"

namespace q {

struct Level {
    int city = 0;
    CityMap map;
    BlockLibrary blocks;
    std::vector<BlockBsp> bsp;  // parallel to blocks.blocks

    std::array<SpriteBank, 16> sprite_sets;  // row-major frames; 15 = objects
    std::array<Indexed8, 15> floor_tiles;    // 64x64, from <x>FLOOR.IMG (5x3 grid)
    Indexed8 sky;                            // 320x100, top of the sky IMG
    Palette palette;                         // the floor IMG's palette

    TextureFlags texture_flags;
    FloorFlags floor_flags;
    DepthShade depth_shade;
    std::array<uint8_t, 128> road_type{};  // COLLDAT, by map block id
    std::array<uint8_t, 128> spawn_mask{};  // TRIGDAT, by map block id: bit 0 vehicles, bit 1 pedestrians (actors_spec §8.1)
    std::vector<TextureAnim> texture_anims;  // anim%d.dat
    std::vector<std::vector<uint8_t>> object_behaviour;  // obj%d.dat [page][sprite]

    static Level load(const GameData& data, int city);

    // z of the lowest floor polygon under world point (x, y), or kGroundZ if none.
    int ground_z(double x, double y) const;
};

}  // namespace q
