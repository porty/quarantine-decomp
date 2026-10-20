#pragma once
// Per-block BSP trees, built exactly like the game's MAKEBSP (0x3f2b0) so the
// painter's-order quirks match. The builder can emit the same debug trace the
// game writes to *.BSP, which the tests compare against the shipped files.

#include <array>
#include <cstdint>
#include <vector>

#include "assets/city.h"

namespace q {

struct BspNode {
    enum class Kind : uint8_t { Wall = 0, Leaf = 1, Floor = 2 };
    Kind kind = Kind::Leaf;
    int poly = -1;        // wall index or floor index in the block (-1 for leaves)
    int x = 0, y = 0;     // wall: splitter start point
    int nx = 0, ny = 0;   // wall: normal * 256, truncated
    int z = 0;            // floor: height
    int back = -1, front = -1;
};

struct BlockBsp {
    std::vector<BspNode> nodes;
    int root = -1;
    int truncated = 0;  // leaves where the game gave up ("I'm truncating this object")
};

class BspBuilder {
public:
    // Builds one block's tree. If trace is given, appends the bytes the game
    // writes to the .BSP file for this block.
    BlockBsp build(const Block& block, std::vector<uint8_t>* trace = nullptr);

private:
    // The game's scratch polygon array (0xa1670, 0x5c-byte records) persists
    // across blocks; wall records leave vertices 2..3 untouched, and MAKEBSP
    // reads them, so stale values from earlier blocks influence splitter choice.
    struct Poly {
        uint8_t type = 0;            // 0 wall, 2 floor
        std::array<double, 8> v{};   // 4 x (x, y); walls only set the first two points
        double zmin = 0, zmax = 0;   // walls: top, bottom; floors: zmin = z
        int src = 0;                 // wall or floor index
    };

    int make(std::vector<int> list, BlockBsp& out, std::vector<uint8_t>* trace);
    std::vector<Poly> scratch_;
};

}  // namespace q
