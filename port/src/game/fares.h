#pragma once
// Fares, missions and progression (notes/fares_missions_spec.md): the game
// logic around the waiting fares and the overview map. The fare ped's own
// think (hail, boarding flag) is in peds.cpp and writes GameState directly;
// this class does what player_think, game_key_commands, per_second_update and
// the non-drawing half of overview_map_screen 0x50260 do with it. The map's
// screen and loop are in viewer/map_screen.cpp; the mission actors
// (spawners, the thrown package, the bomb's explosions) in mission_actors.cpp.

#include <array>
#include <string>

#include "assets/economy.h"
#include "assets/game_data.h"
#include "assets/spr.h"
#include "game/game_state.h"
#include "game/objects.h"
#include "game/ui_text.h"
#include "world/level.h"

namespace q {

class Player;

// The global district offsets of the overview map, per zone (word pairs
// 0x8c710): map pixel = world / 256 + offset; "global" = world + offset * 256.
struct ZoneOffset { int x, y; };
ZoneOffset zone_offset(int zone);
constexpr int kZoneMissions[5] = {7, 7, 9, 11, 8};  // byte 0x8ae3d + zone

// Progression (0x45a84..0x45b6e, §3.1), on the game state alone.
int progression_next_mission(GameState& g);  // at the hail: 0, or the mission record 2m+1 / 2m+2
void progression_fare_done(GameState& g);     // a fare or mission completed in time
void progression_mission_failed(GameState& g);
void progression_reset(GameState& g);         // 0x45a84: 2 fares to go, mission 0

// The fare value and time limit of an offer (§1.5) for a trip of d cells;
// r8 is the rand8() draw. Updates fare_value and fare_limit.
void fare_value_and_time(GameState& g, int d, int r8);

// One-shot keys of game_key_commands that belong to the fare logic.
struct FareKeys {
    bool eject = false;        // E
    bool map = false;          // M
    bool target_next = false;  // T: next gang member (mission state 1)
};

// What the compass monitor shows this frame (hud_draw_target_compass 0x2e4e0).
struct HudTarget {
    int label = 0;         // index into the HUD label table
    bool active = false;   // arrows and distance shown (target_kind != 0 or the pickup ping)
    int dx = 0, dy = 0;    // cells, camera - target
};

// Porthole changes the cockpit has to apply (cockpit_draw_porthole /
// cockpit_clear_porthole).
enum class PortholeEvent { None, Clear, Draw };

class FareSystem {
public:
    FareSystem(const GameData& data, GameState& game, const UiText& ui);

    // The current level's actors and cab (rebuilt with each level).
    void attach(Level* level, ObjectSystem* objects, Player* player);
    void set_economy(const Economy& e);  // GAME.ENC fare rate and time per zone

    // level_start 0x2b704 and the per-zone values of init_animated_blocks:
    // fares on (word 0x938dc = 60), the fare-scan cursor, the rubble list,
    // fare rate and time per zone, the passenger sprites.
    void level_start();
    // reset_level_state 0x326a8's fare and mission part (a new zone).
    void reset_level_state();
    // level_start after a load (save_format_spec §3.4, §4.5): the fare-scan
    // cursor and the zone's fare rate restart and the passenger sprites are
    // reloaded, but unlike level_start the saved fares_field is kept and the
    // rubble list is put back into the map (two original bugs fixed, neither
    // changes what a save contains).
    void load_start();
    // Writes rubble rectangle r into the map (random_explosions_think's map
    // writes; rubble_list_reapply 0x4672c).
    void apply_rubble(const RubbleRect& r);

    // --- the driving frame ---
    // player_think's first step: mission_setup_dispatch 0x45b9c (state < 0) or
    // mission_active_update 0x4601c (state > 0).
    void mission_update(const CabState& cab);
    // game_key_commands 0x2cb64 (its fare part): boarding, arrival, E, T, M.
    // A map request is left in game.screen_request = 2 with map_mode().
    void key_commands(const FareKeys& keys, const CabState& cab, int knockback);
    // per_second_update 0x53108, once per game second (main loop).
    void per_second_update();
    // hud_update's text and compass part, once per frame in drive mode.
    void hud_frame(const CabState& cab, bool anim_paused);
    const HudTarget& hud_target() const { return hud_target_; }
    const std::string& ticker_cells() const { return ticker_cells_; }
    int map_mode() const { return map_mode_; }

    // --- the overview map (map_screen.cpp drives these) ---
    // Entry (§2.1): dialogue state, strings, mission script, destination,
    // fare and time. Returns the "result" (-1 browse, 1 pickup offer, 99 other).
    int map_enter(int mode, const CabState& cab);
    // The Y/N answer once its text has been shown (0x511d0, §1.3).
    void map_execute_answer();
    // One payment step in states 3/6 (§1.8); returns true when the fare is
    // finished (the map closes).
    bool map_payment_step(int frame, int mode);
    // The porthole and HUD after the map (§2.6).
    void map_leave();

    PortholeEvent take_porthole_event() { PortholeEvent e = porthole_; porthole_ = PortholeEvent::None; return e; }
    bool porthole_shows_object() const { return game_.mission_type == 5 || game_.mission_type == 7 || game_.mission_type == 11; }

    // MONI (porthole), PACK (map) and TOSS (thrown) pictures of the current mission.
    const SpriteBank& moni() const { return moni_; }
    const SpriteBank& pack() const { return pack_; }
    const UiText& ui() const { return ui_; }
    ObjectSystem* objects() const { return objects_; }
    GameState& game() { return game_; }
    const GameState& game() const { return game_; }

    // load_passenger_sprites 0x2c898 (map entry, level start).
    void load_passenger_sprites();
    // passenger_random_appearance 0x44d40.
    void random_appearance();

private:
    int cab_cell(const CabState& cab) const;
    void request_map(int mode);
    void choose_destination(const CabState& cab);
    bool scan_fare_tags(int& gx, int& gy);  // map_scan_fare_tags 0x52fec
    void start_job();                       // 0x51272 (map_answer 7)
    void finish(int mode);                  // 0x50fd4
    void despawn_fare_ped();
    // missions.cpp
    void mission_setup();
    void mission_active(const CabState& cab);
    void mission_complete(int seconds);
    void bomb_drop_check();
    void gang_target_next();

    const GameData& data_;
    GameState& game_;
    const UiText& ui_;
    Level* level_ = nullptr;
    ObjectSystem* objects_ = nullptr;
    Player* player_ = nullptr;

    int map_mode_ = 0;
    bool boarding_ = false;  // the map request came from fare_ready_to_board
    std::array<int, 5> economy_rate_{20, 15, 15, 30, 40}, economy_pct_{70, 140, 55, 90, 100};
    HudTarget hud_target_;
    std::string ticker_cells_;
    int label_drawn_ = -1;
    PortholeEvent porthole_ = PortholeEvent::None;
    SpriteBank moni_, pack_, toss_;
    std::array<std::vector<uint8_t>, 6> fare_files_;    // FARE.ENC, FARE0..4.ENC
    std::array<std::vector<uint8_t>, 5> missil_files_;  // MISSIL0..4.IMG
};

}  // namespace q
