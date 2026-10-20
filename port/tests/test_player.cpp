// Driving model behaviour (notes/driving_spec.md), run headlessly in CITY.

#include <filesystem>

#include "test.h"
#include "viewer/drive_scene.h"
#include "viewer/city_viewer.h"
#include "world/collision.h"

namespace {

std::unique_ptr<q::GameData> open_data() {
    std::string dir = qtest::data_dir();
    if (dir.empty() || !std::filesystem::is_directory(dir)) SKIP("QUARANTINE_DATA not set");
    return std::make_unique<q::GameData>(dir);
}

}  // namespace

TEST("collision: compass angles (0 = +y, 90 = +x)") {
    CHECK_EQ(q::compass_deg(0, 1), 0);
    CHECK_EQ(q::compass_deg(1, 0), 90);
    CHECK_EQ(q::compass_deg(0, -1), 180);
    CHECK_EQ(q::compass_deg(-1, 0), 270);
}

TEST("drive: throttle accelerates along the heading, eye 20 above the street") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    auto start = s.player().camera();
    CHECK_EQ(static_cast<int>(start.z), 0);
    q::DriveInput up;
    up.up = true;
    s.simulate(up, 38);  // one second
    auto c = s.player().camera();
    CHECK(s.player().speed() > 60 && s.player().speed() < 110);
    CHECK(c.y > start.y + 50);  // heading 0 faces +y
    CHECK_EQ(c.x, start.x);
    CHECK_EQ(static_cast<int>(c.z), 0);
}

TEST("drive: steering left raises the heading (turns left)") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    q::DriveInput in;
    in.up = true;
    s.simulate(in, 30);
    in.left = true;
    s.simulate(in, 10);
    CHECK(s.player().steer() > 0);
    double h = s.player().camera().heading;
    CHECK(h > 0.5 && h < 90);
}

TEST("drive: a head-on wall hit bounces the cab back and costs hull") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    q::DriveInput up;
    up.up = true;
    bool bounced = false;
    for (int i = 0; i < 400 && !bounced; ++i) {
        s.simulate(up, 1);
        bounced = s.player().speed() < 0;
    }
    CHECK(bounced);
    CHECK(s.player().hull() < 100);
}

TEST("drive: Z jumps the camera up and it lands back on the street") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    q::DriveInput jump;
    jump.jump = true;
    s.simulate(jump, 1);
    q::DriveInput none;
    s.simulate(none, 4);
    CHECK(s.player().camera().z < -10);  // up is negative
    s.simulate(none, 76);
    CHECK_EQ(static_cast<int>(s.player().camera().z), 0);
}

TEST("collision: floor under the CITY start is street level") {
    auto data = open_data();
    auto lv = q::Level::load(*data, 0);
    auto cam = q::default_camera(lv);
    CHECK_EQ(q::floor_height_below(lv, static_cast<int>(cam.x), static_cast<int>(cam.y), 0), 20);
}
