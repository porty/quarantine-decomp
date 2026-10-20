// City data loaders and the BSP builder, checked against the original files.

#include <filesystem>

#include "assets/city.h"
#include "assets/game_data.h"
#include "test.h"
#include "world/bsp.h"
#include "world/level.h"

namespace {

q::GameData open_data() {
    std::string dir = qtest::data_dir();
    if (dir.empty() || !std::filesystem::is_directory(dir)) SKIP("QUARANTINE_DATA not set");
    return q::GameData(dir);
}

}  // namespace

TEST("city: every map and block library parses") {
    auto data = open_data();
    const int sizes[q::kNumCities][2] = {{73, 63}, {199, 63}, {100, 100}, {100, 77}, {197, 58}, {120, 46}};
    for (int c = 0; c < q::kNumCities; ++c) {
        const auto& files = q::city_files(c);
        auto map = q::parse_map(data.read(files.map));
        CHECK_EQ(map.width, sizes[c][0]);
        CHECK_EQ(map.height, sizes[c][1]);
        auto lib = q::parse_blk(data.read(files.blk));
        CHECK_EQ(lib.blocks.size(), size_t{128});
        for (const auto& cell : map.cells)
            if (cell.block()) CHECK(lib.for_cell(cell) != nullptr);
        for (const auto& name : files.sprite_sets) CHECK(data.exists(name));
    }
}

TEST("city: block 2 of CITY decodes like the Python parser") {
    auto data = open_data();
    auto lib = q::parse_blk(data.read("city.blk"));
    const auto& b = lib.blocks[1];
    CHECK_EQ(b.floors.size(), size_t{5});
    CHECK_EQ(b.walls.size(), size_t{0});
    CHECK_EQ(b.objects.size(), size_t{6});
    CHECK_EQ(b.floors[0].vx(1), 512);
    CHECK_EQ(b.floors[0].vy(1), 64);
    CHECK_EQ(b.floors[2].tex_scale, 1);
    CHECK_EQ(b.objects[0].x, 96);
    CHECK_EQ(b.objects[0].size, 48);
}

TEST("city: data/texture/floor dat files parse") {
    auto data = open_data();
    auto tex = q::parse_texture_dat(data.read("texture1.dat"));
    CHECK_EQ(tex.flags[3][10], 4);  // TEXTURE1.DAT row 4 is "000000000040"
    auto shade = q::parse_data_dat(data.read("data0.dat"));
    CHECK_EQ(shade.fog_vga[0], 0);
    CHECK(shade.poly_man_rgb[0] == 1.0f);
    q::parse_floor_dat(data.read("floor0.dat"));
}

// The game writes a trace of MAKEBSP to <city>.BSP on every level load.
// Reproducing those traces byte for byte proves the builder is faithful,
// including MAKEBSP's habit of reading stale vertices left in its scratch
// array by earlier blocks (and earlier cities in the same session).
namespace {

// Builds `name` after building each city in `history`, returning the trace
// length that matches the shipped .BSP and the shipped length.
std::pair<size_t, size_t> trace_match(const q::GameData& data, const std::string& name,
                                      std::initializer_list<const char*> history) {
    q::BspBuilder builder;
    for (const char* h : history)
        for (const auto& b : q::parse_blk(data.read(std::string(h) + ".blk")).blocks) builder.build(b);
    std::vector<uint8_t> trace;
    for (const auto& b : q::parse_blk(data.read(name + ".blk")).blocks) builder.build(b, &trace);
    auto expected = data.read(name + ".bsp");
    size_t n = 0;
    while (n < trace.size() && n < expected.size() && trace[n] == expected[n]) ++n;
    return {n, expected.size()};
}

}  // namespace

TEST("bsp: KCITY trace matches the game exactly") {
    auto data = open_data();
    auto [matched, total] = trace_match(data, "kcity", {});
    CHECK_EQ(matched, total);
}

TEST("bsp: SCITY trace matches when built after WCITY, as in the developer's session") {
    auto data = open_data();
    auto [matched, total] = trace_match(data, "scity", {"wcity"});
    CHECK_EQ(matched, total);
}

TEST("bsp: CITY and JCITY match up to where the shipped traces go stale") {
    auto data = open_data();
    // Offsets of blocks 55 (CITY) and 126 (JCITY), whose BLK data changed after
    // the shipped .BSP files were written.
    CHECK(trace_match(data, "city", {}).first >= 8433);
    CHECK(trace_match(data, "jcity", {}).first >= 41712);
}

TEST("level: every city loads with all its assets") {
    auto data = open_data();
    for (int c = 0; c < q::kNumCities; ++c) {
        auto lv = q::Level::load(data, c);
        CHECK_EQ(lv.bsp.size(), lv.blocks.blocks.size());
        CHECK_EQ(lv.floor_tiles[14].w, 64);
        CHECK_EQ(lv.sky.h, 100);
        for (const auto& set : lv.sprite_sets) CHECK(!set.frames.empty());
    }
}

TEST("city: COLLDAT road types parse per city") {
    auto data = open_data();
    auto t = q::parse_block_table(data.read("colldat.dat"));
    int roads = 0;
    for (int id = 1; id < 128; ++id) roads += t[0][static_cast<size_t>(id)] == q::RoadNS;
    CHECK(roads > 0);
    CHECK_EQ(t[5][1], 0);  // no SCITY section in the file
}

TEST("city: anim%d.dat parses and animated styles get remapped") {
    auto data = open_data();
    auto anims = q::parse_anim_dat(data.read("anim0.dat"));
    CHECK(!anims.empty());
    CHECK(!anims[0].frames.empty());
    auto lv = q::Level::load(data, 0);
    int remapped = 0;
    for (const auto& b : lv.blocks.blocks)
        for (const auto& v : b.styles)
            for (const auto& st : v) remapped += st.set >= 0x80;
    CHECK(remapped > 0);
}
