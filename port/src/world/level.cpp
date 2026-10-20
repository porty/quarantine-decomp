#include "world/level.h"

#include <climits>
#include <cmath>
#include <string>

#include "assets/img.h"
#include "world/anim.h"

namespace q {

Level Level::load(const GameData& data, int city) {
    Level lv;
    lv.city = city;
    const CityFiles& files = city_files(city);
    std::string n = std::to_string(city);

    for (size_t s = 0; s < lv.sprite_sets.size(); ++s)
        lv.sprite_sets[s] = decode_spr(data.read(files.sprite_sets[s]), PixelOrder::Linear);
    lv.texture_flags = parse_texture_dat(data.read("texture" + n + ".dat"));
    lv.floor_flags = parse_floor_dat(data.read("floor" + n + ".dat"));
    lv.depth_shade = parse_data_dat(data.read("data" + n + ".dat"));

    lv.road_type = parse_block_table(data.read("colldat.dat"))[static_cast<size_t>(city)];
    lv.spawn_mask = parse_block_table(data.read("trigdat.dat"))[static_cast<size_t>(city)];
    lv.map = parse_map(data.read(files.map));
    lv.blocks = parse_blk(data.read(files.blk));
    lv.texture_anims = parse_anim_dat(data.read("anim" + n + ".dat"));
    lv.object_behaviour = parse_obj_dat(data.read("obj" + n + ".dat"));
    remap_animated_styles(lv.blocks, lv.texture_flags);
    BspBuilder builder;
    for (const auto& b : lv.blocks.blocks) lv.bsp.push_back(builder.build(b));

    // Floor IMG: 15 tiles of 64x64 (cut_floor_tiles 0x33ce0); its palette
    // becomes the in-game palette.
    ImgFile floor = decode_img(data.read(files.floor_img));
    lv.palette = floor.palette;
    for (int t = 0; t < 15; ++t) {
        Indexed8 tile(64, 64);
        int ox = (t % 5) * 64, oy = (t / 5) * 64;
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x) tile.at(x, y) = floor.pixels.at(ox + x, oy + y);
        lv.floor_tiles[static_cast<size_t>(t)] = std::move(tile);
    }

    // Sky: only the top 100 rows are used; its own palette is discarded.
    ImgFile sky = decode_img(data.read(files.sky_img));
    lv.sky = Indexed8(kScreenW, 100);
    std::copy_n(sky.pixels.px.begin(), lv.sky.px.size(), lv.sky.px.begin());
    return lv;
}

int Level::ground_z(double x, double y) const {
    int cx = static_cast<int>(std::floor(x / kCellSize)), cy = static_cast<int>(std::floor(y / kCellSize));
    const Block* b = blocks.for_cell(map.at(cx, cy));
    if (!b) return kGroundZ;
    double lx = x - cx * kCellSize, ly = y - cy * kCellSize;
    int best = INT32_MIN;
    for (const auto& f : b->floors) {
        // Point in convex quad: same side of every edge.
        int sign = 0;
        bool inside = true;
        for (int k = 0; k < 4 && inside; ++k) {
            double ax = f.vx(k), ay = f.vy(k), bx = f.vx((k + 1) % 4), by = f.vy((k + 1) % 4);
            double cr = (bx - ax) * (ly - ay) - (by - ay) * (lx - ax);
            int sg = cr > 0 ? 1 : cr < 0 ? -1 : 0;
            if (sg && sign && sg != sign) inside = false;
            if (sg) sign = sg;
        }
        if (inside) best = std::max(best, f.z());
    }
    return best == INT32_MIN ? kGroundZ : best;
}

}  // namespace q
