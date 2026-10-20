#include <filesystem>
#include <set>

#include "test.h"
#include "viewer/city_viewer.h"
#include "world/fixed.h"
#include "world/renderer.h"

TEST("fixed: sincos16 quadrants and the quarter-wave table") {
    CHECK_EQ(q::sincos16(0).s, 0);
    CHECK_EQ(q::sincos16(0).c, 0x800);
    CHECK_EQ(q::sincos16(0x5a0).s, 0x800);  // 90 degrees
    CHECK_EQ(q::sincos16(0xb40).c, -0x800);  // 180 degrees
    CHECK_EQ(q::sincos16(0x10e0).s, -0x800);  // 270 degrees
    CHECK_EQ(q::sincos16(480).s, 1024);  // sin 30 = 0.5 exactly
    CHECK_EQ(q::sincos16(-0x5a0).s, -0x800);
}

TEST("renderer: every city renders a populated view") {
    std::string dir = qtest::data_dir();
    if (dir.empty() || !std::filesystem::is_directory(dir)) SKIP("QUARANTINE_DATA not set");
    q::GameData data(dir);
    for (int c = 0; c < q::kNumCities; ++c) {
        auto level = q::Level::load(data, c);
        q::Renderer r(level);
        q::Indexed8 screen(q::kScreenW, q::kScreenH);
        r.render(q::default_camera(level), screen);
        CHECK(r.cells_drawn() >= 3);  // tunnels see only a corridor
        CHECK(r.items_drawn() > 20);
        std::set<uint8_t> colours(screen.px.begin(), screen.px.end());
        CHECK(colours.size() > 3);
    }
}
