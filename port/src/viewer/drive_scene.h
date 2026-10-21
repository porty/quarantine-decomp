#pragma once
// Drive mode: the player's cab in a city, simulated at the original's 38 Hz
// frame rate (game/player.h) and rendered from the cab's eye. Keys follow the
// original: arrows drive, Tab nitro, Z jump, Ctrl fires (every frame while
// held), Alt cycles the weapon (and blocks steering for a frame), Space fires
// the front machine gun, F1/F2/F3 look left/ahead/right, M the overview map,
// E drops the passenger (or throws the package), T the next gang member.
// P pauses, Esc asks for the options menu. 1-6 switch city (a debug
// convenience, only with debug keys on).
//
// player_state (word 0x9393a, driving_spec §0): 0 waits for a key under the
// welcome overlay (the world runs on), 1 plays the intro camera, 2 drives,
// 3 is dying (GAME OVER and the bullet holes), 4 counts to game over.
// Under GameFlow (set_managed) the menu, game over, next zone and the ending
// are requests the flow handles; standalone (tests) they fall back to a new
// game or the next zone at once.
//
// The campaign (notes/fares_missions_spec.md): fares and missions run in the
// FareSystem; the overview map and the exit terminal are sub-scenes this
// scene switches to and back from, like the repair and weapon bays
// (viewer/bay_scene.h) and the exit bay's door animations.

#include <memory>
#include <string>

#include "assets/economy.h"
#include "assets/enemy_enc.h"
#include "assets/game_data.h"
#include "core/fade.h"
#include "core/retrace_clock.h"
#include "core/scene.h"
#include "game/actor_art.h"
#include "game/cockpit.h"
#include "game/fares.h"
#include "game/game_state.h"
#include "game/objects.h"
#include "game/player.h"
#include "game/save_game.h"
#include "game/ui_text.h"
#include "viewer/bay_scene.h"
#include "viewer/exit_terminal.h"
#include "viewer/map_screen.h"
#include "world/level.h"
#include "world/renderer.h"

namespace q {

// What the driving screen asks of the game flow (game_main's game_state and flags).
enum class DriveRequest {
    None,
    Menu,      // Esc: menu_request_flag 0x9393c
    GameOver,  // game_state 2
    NextZone,  // leave_scity: word 0x864e4 = 1, the level restart
    Ending,    // screen_request 4 from the WHARF's tunnel: play_ending
};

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
    bool captures_escape() const override { return managed_ || sub_screen(); }

    // A new game (options_menu_select 0x2ad04): start cash and inventory,
    // zone `zone` (1 for the campaign), the cab at the zone's start, the
    // "WELCOME TO QUARANTINE" overlay (overlay 1).
    void new_game(int zone);
    // The level restart after leave_scity: the zone's start, overlay 3.
    void enter_zone(int zone);

    // Front-end integration.
    void set_managed(bool m) { managed_ = m; }
    void set_debug_keys(bool d) { debug_keys_ = d; }
    DriveRequest request() const { return request_; }
    DriveRequest take_request() { DriveRequest r = request_; request_ = DriveRequest::None; return r; }
    int next_zone() const { return next_zone_; }
    // pal_fade_in(game palette) at a level start or when resuming from the menu.
    void begin_fade_in();
    bool fading() const { return fade_.active(); }
    int player_state() const { return player_state_; }
    int overlay() const { return overlay_; }
    bool paused() const { return paused_; }
    // The zone palette as the screen shows it (white flash included).
    Palette screen_palette() const;
    // The debug city switch (keys 1-6): that zone's level, the game kept.
    void load_city(int city);
    Player& player() { return *player_; }
    ObjectSystem& objects() { return *objects_; }
    const Level& level() const { return *level_; }
    GameState& game() { return game_; }
    FareSystem& fares() { return *fares_; }
    const UiText& ui() const { return ui_; }
    MapScreen* map() { return map_.get(); }
    ExitTerminal* terminal() { return door_ ? nullptr : terminal_.get(); }
    BayScene* bay() { return bay_.get(); }
    // A bay door animation (before or after the exit terminal) is playing.
    bool door_running() const { return door_ != nullptr; }
    // The map, the exit terminal, a bay or a door animation is open.
    bool sub_screen() const;
    // Driving into a repair (1) or Weapon King (3) door; 2 opens the map
    // after the door (bay_sequence's dead code).
    void open_bay(int type);
    // Runs n simulation steps with the given input (tests, headless runs).
    // in.fire / in.alt are held keys: a press is latched like the original's
    // keyboard handler does. While the map, the terminal or a bay is open, a
    // step is one of their frames instead (a retrace of a bay or a door
    // animation; the input is ignored; send their keys
    // with map()->key_down / terminal()->key_down).
    void simulate(const DriveInput& in, int n);
    // The game's inventory (it survives city changes).
    Inventory& inventory() { return objects_->weapons().inv; }
    const Economy& economy() const { return economy_; }
    int games_over() const { return games_over_; }
    // What driving into an exit-bay door does (tests).
    void open_exit_terminal();

    // --- saving and loading (game/save_game.h, notes/save_format_spec.md) ---
    // Everything a save touches. Save only between frames (the menu does).
    save::Session save_session() { return {game_, *player_, *objects_, *level_}; }
    // load_game 0x47a4c and the level start that follows (§3.2-§3.4, §4.5):
    // reset_level_state and reset_player_inventory, the saved zone's level,
    // the save's state, then level_start's load-time resets. The game starts
    // paused in player_state 2, with no welcome overlay (frontend_spec §4.5).
    // `img` must be valid (save::parse). Learns the map base into `b`.
    void load_game(const save::SaveImage& img, save::MapBase& b);

private:
    // One original frame: spawn_dispatch, the player (slot 0), the street pool, decay.
    void step_frame(const DriveInput& in);
    // What the main loop does between frames: screen requests, doors, game over.
    void after_frame();
    void step_sub_screen();
    void open_map(int mode);
    void close_map();
    void close_terminal();
    void close_bay();
    void step_door(double dt);
    Indexed8 current_screen(Palette& pal);
    void load_level(int city);
    Player::Stock new_game_stock() const;
    void enter_scity();         // enter_scity 0x2c750
    void leave_scity();         // leave_scity 0x2c854 / play_ending
    void raise(DriveRequest r);
    void player_state_frame();  // player_think's state machine around the driving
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
    std::unique_ptr<BayScene> bay_;
    std::unique_ptr<Sequence> door_;  // the exit bay's door animations (BAYLINK / BAYLKREV)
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
    bool battery_white_ = false;  // hud_draw_battery: this frame's digits white
    int look_ = 0;
    int lift_frames_ = 0;       // frames in the SCITY exit lift (blockanim_scity_exit_lift 0x3fce0)
    int overlay_ = 0;           // overlay_message_id 0x9392a: 1/3 welcome (state 0), 2 game over
    int player_state_ = 2;      // word 0x9393a; the debug start drives at once
    int cam_index_ = 0, cam_counter_ = 0;  // player_cam_script: words 0x937f6, 0x9391e
    int holes_ = 0, holes_div_ = 0, death_count_ = 0;  // player_death_bulletholes: 0x89fa6, 0x8a034, 0x89fa4
    int state4_count_ = 0;      // word 0x8ed48
    bool paused_ = false;       // pause_flag 0x93938
    bool managed_ = false, debug_keys_ = true;
    DriveRequest request_ = DriveRequest::None;
    int next_zone_ = 0;
    RetraceClock clock_;
    FadeRunner fade_;
    int games_over_ = 0;
    std::string status_;
};

}  // namespace q
