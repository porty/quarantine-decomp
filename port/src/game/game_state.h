#pragma once
// The campaign's globals: cash, zone, the fare and mission variables, the
// message ticker and the passenger's look (notes/fares_missions_spec.md §6).
// One GameState lives for a whole game; the Player, the ObjectSystem, the
// fare logic (fares.h), the overview map and the cockpit read it. Names
// follow the spec; the original address is next to each field.

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "assets/fare_text.h"

namespace q {

// Watcom's rand() 0x537bc: seed * 0x41c64e6d + 0x3039, bits 16..30. The game
// seeds it with time() at start-up (0x101cc).
class CRand {
public:
    CRand() = default;
    explicit CRand(uint32_t seed) : seed_(seed) {}
    void seed(uint32_t s) { seed_ = s; }
    int next() {
        seed_ = seed_ * 0x41c64e6du + 0x3039u;
        return static_cast<int>((seed_ >> 16) & 0x7fff);
    }

private:
    uint32_t seed_ = 1;
};

// The 19-cell message ticker of the HUD panel (hud_draw_ticker 0x2fc04,
// cockpit_hud_spec §5.1). The texts are the game's (UiText::ticker); the
// number setter writes into this copy like the original writes into its
// string constants.
struct Ticker {
    std::array<std::string, 15> text;
    int id = 0;     // word 0x937aa
    int pos = 0;    // word 0x937a6
    int count = 0;  // word 0x937a2

    void set(int i) { id = i; pos = 0; count = 0; }                          // hud_ticker_set 0x2fbbc
    void set_if_idle(int i) { if (id == 0) { pos = 0; count = 0; id = i; } }  // 0x2fbdc
    // hud_ticker_set_number(id, 14, v) 0x2fd88: three '['+digit characters
    // (FONT2's red digits) at offset 14.
    void set_number(int i, int v);
    // One frame in mode 2: the 19 characters to draw (empty: nothing is drawn
    // and the panel keeps what it shows). Advances while !paused (the
    // 12 Hz animation divider word 0x93934 is 0).
    std::string frame(bool paused);
};

// The BODA parts of the passenger's portrait (0xa9152..0xa915e, §1.9).
struct PassengerLook {
    int body = 0;   // 0xa915e: frame of every layer (0..3)
    int head = 0;   // 0xa9158: boda(n+2)
    int face = 0;   // 0xa915c: boda(n+18)
    int hair = 0;   // 0xa915a: boda(n+63), -1 = none
    int extra = 0;  // 0xa9154: boda(n+77), -1 = none
    int hat = 0;    // 0xa9152: boda(n+83), -1 = none
    int top = 0;    // 0xa9156: boda(n+96)
};

struct RubbleRect { int x1 = 0, y1 = 0, w = 0, h = 0; };  // rubble_list 0x8ed50

struct GameState {
    // --- campaign ---
    int zone = 1;              // word 0x9391a (a new game starts in zone 1, §4.4)
    int cash = 10;             // word 0x93926 (GAME.ENC word 0)
    int scity_from_zone = 0;   // byte 0x9313e
    int game_seconds = 0;      // 0x933f4 (the port counts 38 frames per second)
    int per_second_last = 0;   // word 0x938c8: per_second_update's last second
    int fare_rate = 0;         // word 0x88c4e: $ per cell (GAME.ENC, per zone)
    int fare_time_pct = 0;     // word 0x937a0
    CRand crand;
    // The day clock (game_clock_update 0x30888): a second is 18 ticks of
    // 19 Hz, i.e. 36 frames at the port's 38 Hz; 60 s a minute, 60 minutes
    // an hour, hours wrap after 99. reset_level_state (FUN_00030860) zeroes it.
    int clock_seconds = 0;     // word 0x937cc
    int clock_minutes = 0;     // word 0x937d6
    int clock_hours = 0;       // word 0x937de
    int clock_frames = 0;      // port: frames into the current second (timer_ticks 0x937ce is frames / 2)
    void clock_frame() {
        if (++clock_frames < 36) return;
        clock_frames = 0;
        if (++clock_seconds > 59) {
            clock_seconds = 0;
            if (++clock_minutes > 59) {
                clock_minutes = 0;
                if (++clock_hours > 99) clock_hours = 0;
            }
        }
    }
    void clock_reset() { clock_seconds = clock_minutes = clock_hours = clock_frames = 0; }

    // --- fares (§1) ---
    bool passenger = false;    // word 0x88c4c
    int fare_selector = 0;     // word 0x93508: FARE.ENC record, or -k for a mission record
    int fare_mission_k = 0;    // word 0x938ec
    int fare_value = 0;        // word 0x938e8
    int fare_distance = 0;     // word 0x938ce (cells)
    int fare_elapsed = 0;      // word 0x934fe
    int fare_limit = 0;        // word 0x93500
    bool fare_waiting = false; // word 0x934fc: 1 at the hail, 0 when the fare ends (never read; saved)
    int fare_dest_cell = -1;   // 0x934f8 (a map pointer in the original; a cell index here)
    int fare_dest_gx = 0, fare_dest_gy = 0;  // 0x9350c / 0x93510 (global)
    int map_dest_gx = 0, map_dest_gy = 0;    // 0x932cc / 0x932d0 (global)
    int target_x = 0, target_y = 0;          // 0x93490 / 0x9348c (local world)
    int target_kind = 0;       // word 0x937c0: 0 none, 1 repair, 2 job, 3 weapon, 4 exit
    int target_label = 0;      // word 0x87156 (cockpit label 0..15)
    bool pickup_ping = false;  // word 0x937ae (cleared by the HUD every frame)
    int fare_ped_slot1 = 0;    // word 0x938ca: the waiting fare's slot + 1
    bool ready_to_board = false;  // word 0x938da
    int missions_completed = 0;   // word 0x938e2
    int mission_progress = 0;     // word 0x938d8: bits 0..6 next mission, bit 7 B wording
    int fares_until_mission = 2;  // word 0x937ac
    int scan_x = 0, scan_y = 0, scan_idx = -1;  // map_scan_fare_tags cursor 0x932fc / 0x93300 / 0x93304
    FareStrings strings;          // fare_strings 0xa9be0
    PassengerLook look;
    int passenger_sprite_idx = -1;  // word 0x864e0 (MONI/PACK/TOSS file index - 1)

    // --- missions (§3) ---
    int fares_field = 60;      // word 0x938dc: 60 fares on, < 20 final (password) mission, 0 fares off
    int mission_type = 0;      // word 0x9390e
    int mission_state = 0;     // word 0x9390a
    int mission_count = 0;     // word 0x9390c: the kill counter
    int mission_target_obj = -1;  // word 0x93912
    MissilRecord missil;       // words 0x93140.. and the rect copies
    int clock_min = 0, clock_sec = 0, clock_last = 0;  // words 0x938fa / 0x938f4 / 0x938d0
    int drop_result = 0;       // word 0x931b8
    int drop_cell_x = -1, drop_cell_y = -1;  // words 0x931bc / 0x931be
    bool package_tossed = false;  // word 0x8e9c8
    int boss_max_hp = 1;       // word 0xa91ce
    int mission_speed = 0;     // word 0xa91d2
    int gang_target = 0;       // word 0x870b0: street-pool index the compass follows
    std::vector<RubbleRect> rubble;  // 0x8ed50 (30 entries), count word 0x937a8
    bool rubble_pending = false;     // a new entry the map cells do not show yet

    // --- HUD and screens ---
    Ticker ticker;
    int map_dialog_state = 0;  // word 0x938d6
    int map_answer = 0;        // word 0x938cc
    int screen_request = 0;    // word 0x9380c: 1 bay, 2 map, 3 exit terminal, 4 leave SCITY

    bool fares_on() const { return fares_field != 0; }
    bool final_mission() const { return fares_field < 20; }
    bool in_rect(int cx, int cy) const {
        return missil.x1() <= cx && cx <= missil.x2() && missil.y1() <= cy && cy <= missil.y2();
    }
};

}  // namespace q
