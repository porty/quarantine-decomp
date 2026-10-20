#pragma once
// City (level) data: .MAP grid, .BLK block library and the per-level .DAT
// tables. Formats are documented in notes/maps.md.

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace q {

constexpr int kNumCities = 6;  // CITY, KCITY, PCITY, JCITY, WCITY, SCITY
constexpr int kCellSize = 512;  // world units per map cell
constexpr int kGroundZ = 20;    // z of street level; z decreases upwards

struct CityFiles {
    std::string map, blk, floor_img, sky_img;
    std::array<std::string, 16> sprite_sets;  // 0..14 wall textures, 15 objects
};
const CityFiles& city_files(int city);
const char* city_name(int city);

// ---------------------------------------------------------------------------
// .MAP: u16 width, u16 height, u16 cell[width*height] (row-major)
struct MapCell {
    uint16_t raw = 0;
    int block() const { return raw & 0x7F; }       // 0 = empty, n -> BLK record n-1
    int variant() const { return (raw >> 8) & 3; }  // which style list of the block
    int tag() const { return raw >> 10; }           // spawners / gates / fare spots
};

struct CityMap {
    int width = 0, height = 0;
    std::vector<MapCell> cells;
    MapCell at(int x, int y) const {
        if (x < 0 || y < 0 || x >= width || y >= height) return {};
        return cells[static_cast<size_t>(y) * width + x];
    }
};
CityMap parse_map(std::span<const uint8_t> file);

// ---------------------------------------------------------------------------
// .BLK: library of 128 blocks; each is the 3D content of one map cell, in
// block-local coordinates 0..512.
struct Style {
    uint8_t set = 0;     // walls: sprite set 0..14 (>= 0xF0 after animation remap)
    uint8_t sprite = 0;  // walls: frame 0..11; floors: floor tile 0..14
};

struct Floor {
    int8_t tex_scale = 0;  // texture shift = 9 + tex_scale
    uint8_t tile = 0;
    uint8_t rotation = 0;  // 0..3
    int8_t height = 0;     // z = height*4 + 20
    std::array<int8_t, 8> verts{};  // 4 x (x, y), units of 32 world units
    int z() const { return height * 4 + kGroundZ; }
    int vx(int k) const { return verts[static_cast<size_t>(2 * k)] * 32; }
    int vy(int k) const { return verts[static_cast<size_t>(2 * k + 1)] * 32; }
};

struct Wall {
    int len = 0;               // number of segments
    int16_t dx = 0, dy = 0;    // per-segment step
    int16_t height = 0;
    int16_t x = 0, y = 0;      // start point
    int16_t z = 0;             // bottom; top = z - height
    int16_t style_or_set = 0;  // < 0: per-segment styles
    int16_t sprite = 0;
    int style_index = 0;       // index of the first style of this wall
    bool per_segment_styles() const { return style_or_set < 0; }
    int x2() const { return x + dx * len; }
    int y2() const { return y + dy * len; }
    int top() const { return z - height; }
};

struct BlockObject {
    int16_t x = 0, y = 0, z = 0;
    int16_t page = 0;  // PCITY: which POBJECT set
    uint8_t sprite = 0;
    int16_t size = 0;
};

struct Block {
    std::vector<Floor> floors;
    std::vector<Wall> walls;
    std::vector<BlockObject> objects;
    int styles_per_variant = 0;
    std::array<std::vector<Style>, 4> styles;  // per variant: floors then walls
    // Style of wall segment k in the given variant.
    Style wall_style(const Wall& w, int variant, int k) const;
};

struct BlockLibrary {
    std::vector<Block> blocks;  // index = map block id - 1
    const Block* for_cell(MapCell c) const {
        int id = c.block();
        if (id == 0 || id > static_cast<int>(blocks.size())) return nullptr;
        return &blocks[static_cast<size_t>(id - 1)];
    }
};
BlockLibrary parse_blk(std::span<const uint8_t> file);

// ---------------------------------------------------------------------------
// Per-level text tables (%d = city index)
struct TextureFlags {  // texture%d.dat
    enum : uint8_t { Transparent = 1, DoubleSided = 2, Animated = 4, NonSolid = 8 };
    std::array<std::array<uint8_t, 12>, 15> flags{};  // [set][sprite]
};
TextureFlags parse_texture_dat(std::span<const uint8_t> file);

struct FloorFlags {  // floor%d.dat: bit0 flowing X, bit1 flowing Y
    std::array<uint8_t, 15> flags{};
};
FloorFlags parse_floor_dat(std::span<const uint8_t> file);

struct TextureAnim {  // one line of anim%d.dat: "sDD:SS,FF:SS,FF:..."
    uint8_t delay_mask = 0;     // frame advances on ticks where (tick & mask) == 0
    std::vector<Style> frames;  // up to 10 (set, sprite); set 99 ends the list
};
std::vector<TextureAnim> parse_anim_dat(std::span<const uint8_t> file);

// obj%d.dat (load_obj_dat 0x2bc70): one line of digits per object sprite page,
// until a line starting with 'O' or 'E'. Digit = collision behaviour:
// 0 none, 1-3 jumps (unimplemented in the game), 4-6 slide, 7 stop, 8 stop &
// bounce, 9 tree.
std::vector<std::vector<uint8_t>> parse_obj_dat(std::span<const uint8_t> file);

struct DepthShade {  // data%d.dat
    std::array<uint8_t, 3> fog_vga{};      // fog colour, 6-bit
    std::array<float, 3> poly_man_rgb{};   // 0..1
};
DepthShade parse_data_dat(std::span<const uint8_t> file);

// COLLDAT.DAT / TRIGDAT.DAT: ",N" numbers until ':'; city c uses entries
// [c*128, c*128+128) indexed by map block id. Only 5 sections exist (SCITY
// reads garbage in the original; here it gets zeros).
std::array<std::array<uint8_t, 128>, kNumCities> parse_block_table(std::span<const uint8_t> file);

// COLLDAT road types (traffic topology, notes/maps.md).
enum RoadType : uint8_t {
    RoadNone = 0, RoadNS = 1, RoadEW = 2, RoadJunction = 3, RoadOpen = 12, RoadNoRoad = 13,
};

}  // namespace q
