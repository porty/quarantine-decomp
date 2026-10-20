#pragma once
// Drive mode: the player's cab in a city, simulated at the original's 38 Hz
// frame rate (game/player.h) and rendered from the cab's eye. Keys follow the
// original: arrows drive, Tab nitro, Z jump, Ctrl fires (every frame while
// held), Alt cycles the weapon (and blocks steering for a frame), Space fires
// the front machine gun, F1/F2/F3 look left/ahead/right, M the overview map,
// E drops the passenger (or throws the package), T the next gang member.
// 1-6 switch city (a debug convenience). B is a port convenience until the
// shops exist: it buys the next weapon.
//
// The campaign (notes/fares_missions_spec.md): fares and missions run in the
// FareSystem; the overview map and the exit terminal are sub-scenes this
// scene switches to and back from. Bay doors of the repair and weapon shops
// only show a message until those screens are ported.

#include <memory>
#include <string>

#include "assets/economy.h"
#include "assets/enemy_enc.h"
#include "assets/game_data.h"
#include "core/scene.h"
#include "game/actor_art.h"
#include "game/cockpit.h"
#include "game/fares.h"
#include "game/game_state.h"
#include "game/objects.h"
#include "game/player.h"
#include "game/ui_text.h"
#include "viewer/exit_terminal.h"
#include "viewer/map_screen.h"
#include "world/level.h"
#include "world/renderer.h"

namespace q {

class DriveScene : public Scene {
public:
    // Drives in `city` from a road near the map centre (the debug start; tests
    // use it). new_game() starts the campaign properly.
    DriveScene(const GameData& data, int city);

    void key_down(Key key) override;
    void char_input(char c) override;
    void update(const KeyState& keys, double dt) override;
    void render(Indexed8& screen, Palette& palette) override;
    std::string caption() const override;
    void leave() override;
    bool captures_escape() const override { return map_ || terminal_; }

    // A new game (options_menu_select 0x2ad04): start cash and inventory,
    // zone `zone` (1 for the campaign), the cab at the zone's start.
    void new_game(int zone);
    // The debug city switch (keys 1-6): that zone's level, the game kept.
    void load_city(int city);
    Player& player() { return *player_; }
    ObjectSystem& objects() { return *objects_; }
    const Level& level() const { return *level_; }
    GameState& game() { return game_; }
    FareSystem& fares() { return *fares_; }
    const UiText& ui() const { return ui_; }
    MapScreen* map() { return map_.get(); }
    ExitTerminal* terminal() { return terminal_.get(); }
    // Runs n simulation steps with the given input (tests, headless runs).
    // in.fire / in.alt are held keys: a press is latched like the original's
    // keyboard handler does. While the map or the terminal is open, a step is
    // one of their frames instead (the input is ignored; send their keys
    // with map()->key_down / terminal()->key_down).
    void simulate(const DriveInput& in, int n);
    // The game's inventory (it survives city changes).
    Inventory& inventory() { return objects_->weapons().inv; }
    const Economy& economy() const { return economy_; }
    // Buys the next weapon in shop order (slot 0 L1 .. slot 4 L2, then the
    // special types): the B key.
    void give_next_weapon();
    int games_over() const { return games_over_; }
    // What driving into an exit-bay door does (tests).
    void open_exit_terminal();

private:
    // One original frame: spawn_dispatch, the player (slot 0), the street pool, decay.
    void step_frame(const DriveInput& in);
    // What the main loop does between frames: screen requests, doors, game over.
    void after_frame();
    void step_sub_screen();
    void open_map(int mode);
    void close_map();
    void close_terminal();
    void load_level(int city);
    void enter_zone(int zone);  // a level from the zone's start (leave_scity, new game)
    void enter_scity();         // enter_scity 0x2c750
    void leave_scity();         // leave_scity 0x2c854 / play_ending
    void game_over();
    void apply_porthole();
    void draw_centre_text(Indexed8& view) const;

    const GameData& data_;
    EnemyTables enemy_;
    Economy economy_;
    UiText ui_;
    GameState game_;
    Inventory inventory_;  // kept across load_city
    std::unique_ptr<Level> level_;
    std::unique_ptr<Renderer> renderer_;
    std::unique_ptr<ActorArt> art_;
    std::unique_ptr<ObjectSystem> objects_;
    std::unique_ptr<Player> player_;
    std::unique_ptr<Cockpit> cockpit_;
    std::unique_ptr<FareSystem> fares_;
    std::unique_ptr<BodaArt> boda_;
    std::unique_ptr<MapScreen> map_;
    std::unique_ptr<ExitTerminal> terminal_;
    SpriteBank font_;  // FONT.SPR: the centre-screen messages
    Indexed8 view_{kScreenW, kScreenH};
    double accumulator_ = 0;
    int frames_ = 0;  // driving frames (38 per game second)
    bool nitro_latch_ = false, jump_latch_ = false;
    bool eject_latch_ = false, map_latch_ = false, target_latch_ = false;
    // key[] latches of Ctrl and Alt (kbd_isr 0x2ca64): set on a press, kept
    // while held until a consumer clears them, cleared on release.
    bool ctrl_latch_ = false, ctrl_pressed_ = false, ctrl_prev_ = false;
    bool alt_latch_ = false, alt_pressed_ = false, alt_prev_ = false;
    int give_index_ = 0;
    int look_ = 0;
    int lift_frames_ = 0;       // frames in the SCITY exit lift (blockanim_scity_exit_lift 0x3fce0)
    int overlay_ = 0;           // overlay_message_id 0x9392a: 3 welcome (waits for a key), 2 game over
    int overlay_timer_ = 0;     // game over: frames left; bay placeholder: frames left
    std::string bay_message_;   // the shop placeholder shown through the windscreen
    int games_over_ = 0;
    std::string status_;
};

}  // namespace q
