#pragma once
// Drive mode: the player's cab in a city, simulated at the original's 38 Hz
// frame rate (game/player.h) and rendered from the cab's eye. Keys follow the
// original: arrows drive, Tab nitro, Z jump, Alt blocks steering for a frame,
// F1/F2/F3 look left/ahead/right; 1-6 switch city.

#include <memory>
#include <string>

#include "assets/enemy_enc.h"
#include "assets/game_data.h"
#include "core/scene.h"
#include "game/actor_art.h"
#include "game/cockpit.h"
#include "game/objects.h"
#include "game/player.h"
#include "world/level.h"
#include "world/renderer.h"

namespace q {

class DriveScene : public Scene {
public:
    DriveScene(const GameData& data, int city);

    void key_down(Key key) override;
    void update(const KeyState& keys, double dt) override;
    void render(Indexed8& screen, Palette& palette) override;
    std::string caption() const override;
    void leave() override;

    void load_city(int city);
    Player& player() { return *player_; }
    ObjectSystem& objects() { return *objects_; }
    const Level& level() const { return *level_; }
    // Runs n simulation steps with the given input (tests, headless runs).
    void simulate(const DriveInput& in, int n);

private:
    // One original frame: spawn_dispatch, the player (slot 0), the street pool, decay.
    void step_frame(const DriveInput& in);

    const GameData& data_;
    EnemyTables enemy_;
    std::unique_ptr<Level> level_;
    std::unique_ptr<Renderer> renderer_;
    std::unique_ptr<ActorArt> art_;
    std::unique_ptr<ObjectSystem> objects_;
    std::unique_ptr<Player> player_;
    std::unique_ptr<Cockpit> cockpit_;
    Indexed8 view_{kScreenW, kScreenH};
    double accumulator_ = 0;
    bool nitro_latch_ = false, jump_latch_ = false;
    int look_ = 0;
    std::string status_;
};

}  // namespace q
