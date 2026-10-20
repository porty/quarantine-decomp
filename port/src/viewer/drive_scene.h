#pragma once
// Drive mode: the player's cab in a city, simulated at the original's 38 Hz
// frame rate (game/player.h) and rendered from the cab's eye. Keys follow the
// original: arrows drive, Tab nitro, Z jump, Ctrl fires (every frame while
// held), Alt cycles the weapon (and blocks steering for a frame), Space fires
// the front machine gun, F1/F2/F3 look left/ahead/right; 1-6 switch city.
// B is a port convenience until the shops exist: it buys the next weapon.

#include <memory>
#include <string>

#include "assets/economy.h"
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
    // in.fire / in.alt are held keys: a press is latched like the original's
    // keyboard handler does.
    void simulate(const DriveInput& in, int n);
    // The game's inventory (it survives city changes).
    Inventory& inventory() { return objects_->weapons().inv; }
    const Economy& economy() const { return economy_; }
    // Buys the next weapon in shop order (slot 0 L1 .. slot 4 L2, then the
    // special types): the B key.
    void give_next_weapon();

private:
    // One original frame: spawn_dispatch, the player (slot 0), the street pool, decay.
    void step_frame(const DriveInput& in);

    const GameData& data_;
    EnemyTables enemy_;
    Economy economy_;
    Inventory inventory_;  // kept across load_city
    std::unique_ptr<Level> level_;
    std::unique_ptr<Renderer> renderer_;
    std::unique_ptr<ActorArt> art_;
    std::unique_ptr<ObjectSystem> objects_;
    std::unique_ptr<Player> player_;
    std::unique_ptr<Cockpit> cockpit_;
    Indexed8 view_{kScreenW, kScreenH};
    double accumulator_ = 0;
    bool nitro_latch_ = false, jump_latch_ = false;
    // key[] latches of Ctrl and Alt (kbd_isr 0x2ca64): set on a press, kept
    // while held until a consumer clears them, cleared on release.
    bool ctrl_latch_ = false, ctrl_pressed_ = false, ctrl_prev_ = false;
    bool alt_latch_ = false, alt_pressed_ = false, alt_prev_ = false;
    int give_index_ = 0;
    int look_ = 0;
    std::string status_;
};

}  // namespace q
