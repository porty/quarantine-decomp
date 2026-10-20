#pragma once
// City viewer: free camera through any of the six cities using the
// reimplemented renderer. Keys: W/S move, A/D turn, Q/E strafe, R/F up/down,
// Shift = fast, 1..6 switch city.

#include <memory>
#include <string>

#include "assets/game_data.h"
#include "core/scene.h"
#include "world/level.h"
#include "world/renderer.h"

namespace q {

class CityViewer : public Scene {
public:
    CityViewer(const GameData& data, int city);

    void key_down(Key key) override;
    void update(const KeyState& keys, double dt) override;
    void render(Indexed8& screen, Palette& palette) override;
    std::string caption() const override;

    void set_camera(const Camera& cam) { camera_ = cam; }
    const Camera& camera() const { return camera_; }
    void load_city(int city);

private:
    const GameData& data_;
    std::unique_ptr<Level> level_;
    std::unique_ptr<Renderer> renderer_;
    Camera camera_;
};

// A street-level starting point: an open ground-level block near the map centre.
Camera default_camera(const Level& level);

}  // namespace q
