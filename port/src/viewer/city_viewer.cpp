#include "viewer/city_viewer.h"

#include <cmath>
#include <cstdio>
#include <limits>

namespace q {

Camera default_camera(const Level& level) {
    // Nearest straight road (COLLDAT type 1/2) to the map centre, facing along it.
    const CityMap& m = level.map;
    int best = -1, best_type = 0;
    long best_d = std::numeric_limits<long>::max();
    for (int y = 0; y < m.height; ++y) {
        for (int x = 0; x < m.width; ++x) {
            int type = level.road_type[static_cast<size_t>(m.at(x, y).block())];
            if (type != RoadNS && type != RoadEW) continue;
            long d = static_cast<long>(x - m.width / 2) * (x - m.width / 2) +
                     static_cast<long>(y - m.height / 2) * (y - m.height / 2);
            if (d < best_d) { best_d = d; best = y * m.width + x; best_type = type; }
        }
    }
    Camera c;
    if (best < 0) {
        // No road table (SCITY): start in the first tunnel entrance (0x86d78)
        // or else any cell with geometry, facing along the open axis.
        auto open = [&](int x, int y) { return level.blocks.for_cell(m.at(x, y)) != nullptr; };
        int ex = 3, ey = 1;
        if (!open(ex, ey)) {
            for (int i = 0; i < m.width * m.height && !open(ex, ey); ++i) { ex = i % m.width; ey = i / m.width; }
        }
        best = ey * m.width + ex;
        best_type = (open(ex, ey - 1) || open(ex, ey + 1)) ? RoadNS : RoadEW;
    }
    c.x = (best % m.width) * kCellSize + 256;
    c.y = (best / m.width) * kCellSize + 256;
    c.heading = best_type == RoadNS ? 0.0 : 90.0;
    c.z = level.ground_z(c.x, c.y) - 20;  // eye 20 units above the surface (renderer_spec §1.3)
    return c;
}

CityViewer::CityViewer(const GameData& data, int city)
    : data_(data), enemy_(parse_enemy_enc(data.read("enemy.enc"))) {
    load_city(city);
}

void CityViewer::load_city(int city) {
    objects_.reset();
    art_.reset();
    renderer_.reset();
    level_ = std::make_unique<Level>(Level::load(data_, city));
    renderer_ = std::make_unique<Renderer>(*level_);
    art_ = std::make_unique<ActorArt>(data_, enemy_, city);
    objects_ = std::make_unique<ObjectSystem>(*level_, enemy_, *art_);
    camera_ = default_camera(*level_);
    accumulator_ = 0;
}

// The free camera stands in for the cab: traffic spawns around it and
// reacts to it.
CabState CityViewer::cab_state() const {
    CabState c;
    c.x = static_cast<int>(std::floor(camera_.x));
    c.y = static_cast<int>(std::floor(camera_.y));
    c.z = static_cast<int>(std::floor(camera_.z));
    c.heading16 = c.view_heading16 = static_cast<int>(std::lround(camera_.heading * 16.0)) % 0x1680;
    c.anim_tick = tick_ == 0;
    return c;
}

void CityViewer::key_down(Key key) {
    int k = static_cast<int>(key) - static_cast<int>(Key::Num1);
    if (k >= 0 && k < kNumCities) load_city(k);
}

void CityViewer::update(const KeyState& keys, double dt) {
    double speed = (keys.held(Key::Shift) ? 1600.0 : 400.0) * dt;  // world units per second
    double turn = 90.0 * dt;                                        // degrees per second
    // Increasing heading turns left: facing +y on a y-down map, +x is on the left.
    if (keys.held(Key::A) || keys.held(Key::Left)) camera_.heading += turn;
    if (keys.held(Key::D) || keys.held(Key::Right)) camera_.heading -= turn;
    camera_.heading = std::fmod(camera_.heading + 360.0, 360.0);

    double h = camera_.heading * 3.14159265358979323846 / 180.0;
    double fx = std::sin(h), fy = std::cos(h);  // forward
    double rx = -fy, ry = fx;                   // right (renderer_spec §1.4)
    double fwd = 0, side = 0;
    if (keys.held(Key::W) || keys.held(Key::Up)) fwd += speed;
    if (keys.held(Key::S) || keys.held(Key::Down)) fwd -= speed;
    if (keys.held(Key::E)) side += speed;
    if (keys.held(Key::Q)) side -= speed;
    camera_.x += fx * fwd + rx * side;
    camera_.y += fy * fwd + ry * side;
    renderer_->advance(dt);
    if (keys.held(Key::R)) camera_.z -= speed;
    if (keys.held(Key::F)) camera_.z += speed;

    accumulator_ += dt;
    const double step = 1.0 / 38.0;
    while (accumulator_ >= step) {
        accumulator_ -= step;
        objects_->spawn_dispatch(cab_state());
        tick_ = tick_ == 0 ? 2 : tick_ - 1;  // the 12 Hz divider of player_think (fps_mul[1] = 2)
        objects_->run_street_pool(cab_state());
        objects_->end_frame();
    }
    objects_->take_sounds();
}

void CityViewer::render(Indexed8& screen, Palette& palette) {
    palette = level_->palette;
    // The draw list holds the views for the last step's camera; refresh them for this frame.
    objects_->draw_for_viewer(cab_state());
    renderer_->render(camera_, screen, &objects_->draw_list());
}

std::string CityViewer::caption() const {
    char buf[160];
    std::snprintf(buf, sizeof buf, "%s  x %.0f y %.0f z %.0f  heading %.0f  cells %d  items %zu  cars %d  peds %d",
                  city_name(level_->city), camera_.x, camera_.y, camera_.z, camera_.heading,
                  renderer_->cells_drawn(), renderer_->items_drawn(), objects_->count_vehicles(),
                  objects_->count_peds());
    return buf;
}

}  // namespace q
