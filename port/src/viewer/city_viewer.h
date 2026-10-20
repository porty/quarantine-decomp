#pragma once
// City viewer: free camera through any of the six cities using the
// reimplemented renderer. Keys: W/S move, A/D turn, Q/E strafe, R/F up/down,
// Shift = fast, 1..6 switch city. Street traffic runs around the camera as
// if it were the cab (38 Hz steps).

#include <memory>
#include <string>

#include "assets/enemy_enc.h"
#include "assets/game_data.h"
#include "core/scene.h"
#include "game/actor_art.h"
#include "game/objects.h"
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
    CabState cab_state() const;

    const GameData& data_;
    EnemyTables enemy_;
    std::unique_ptr<Level> level_;
    std::unique_ptr<Renderer> renderer_;
    std::unique_ptr<ActorArt> art_;
    std::unique_ptr<ObjectSystem> objects_;
    Camera camera_;
    double accumulator_ = 0;
    int tick_ = 0;
};

// A street-level starting point: an open ground-level block near the map centre.
Camera default_camera(const Level& level);

}  // namespace q
