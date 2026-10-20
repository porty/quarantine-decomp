#pragma once
// World queries used by the driving code (notes/driving_spec.md §4-§5):
// floor/roof heights from BLK floor rectangles and the swept wall test.

#include "assets/city.h"
#include "world/level.h"

namespace q {

// atan2_deg 0x30980 in the compass convention: whole degrees 0..359 of the
// direction of vector (x, y), with 0 = +y and 90 = +x.
int compass_deg(int x, int y);

// floor_height_below 0x41484: highest floor surface (smallest z) under (x, y)
// that is not above zref; 0 if none. Floors are treated as the axis-aligned
// rectangle v0..v2; quads with v0.y > v2.y are roofs and are skipped.
int floor_height_below(const Level& lv, int x, int y, int zref);

// roof_height_above 0x4168c: largest (h*4 - 20) of a roof (v0.y > v2.y) over
// rect v3..v1 that is <= camz; 0 if none.
int roof_height_above(const Level& lv, int x, int y, int camz);

// get_ground_height 0x41594: lowest surface under the point (largest z), or
// -32000 when the block has no floor there (the original's sentinel bug);
// 0 on an empty cell.
int lowest_ground(const Level& lv, int x, int y);

struct WallHit {
    bool recorded = false;  // any wall touched (solid or not), for bay doors
    int angle = 0;          // wall normal into the wall, degrees (flipped for back sides)
    Style style{99, 99};
    int push_dx8 = 0, push_dy8 = 0;  // move to 8 units short of the wall, 1/8 units
    int hit_x = 0, hit_y = 0;        // sweep_hit_x/y (dwords 0x93518 / 0x93514): the world intercept
};

// collide_sweep_block_walls 0x435c4: segment from (px, py) by (dx, dy) world
// units against block walls spanning ref_z. Returns true on a solid hit.
bool collide_sweep_block_walls(const Level& lv, int px, int py, int dx, int dy, int ref_z, WallHit& hit);

}  // namespace q
