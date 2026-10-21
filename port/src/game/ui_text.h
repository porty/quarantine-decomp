#pragma once
// The UI strings that only the executable holds (notes/text_audio.md "UI
// strings", out/text/strings.txt), read at run time from the user's
// SKIPIT.EXE by linear address and pointer table. Nothing here is compiled
// in: without the executable the ticker shows "MSG <id>", the labels are
// empty and no password can be entered (the exit terminal says so).

#include <array>
#include <string>

#include "assets/game_data.h"

namespace q {

struct UiText {
    bool from_exe = false;  // SKIPIT.EXE found and recognised

    std::array<std::string, 15> ticker;    // table 0x87164 (hud_draw_ticker)
    std::array<std::string, 5> password;   // table 0x8413c (baylink_check_password)
    std::array<std::string, 4> place;      // table 0x8c7b4: -, REPAIR BAY, EXIT BAY, WEAPON BAY
    std::array<std::string, 6> district;   // table 0x8c7dc: the five zones and SCITY
    std::array<std::string, 5> welcome;    // 0x82c5c..: "WELCOME TO <zone>" (overlay 3)
    std::string press_key;                 // 0x82c24 = [0x89e30]: "PRESS ANY KEY TO CONTINUE"
    std::string game_over;                 // 0x82c40
    // Overlay messages (notes/frontend_spec.md §4.1, table 0x89e28)
    std::string welcome_game;              // [0x89e28]: overlay 1, new game
    std::string press_start;               // [0x89e2c]: overlay 1, second line
    std::string paused;                    // [0x89e4c]: pause_loop
    // Story texts for the scroller (§1.4): '\n'-separated lines
    std::string prologue;                  // 0x8b540, 84 lines
    std::string epilogue;                  // 0x8bd35, 50 lines
    // Exit terminal (baylink_frame 0x12f94)
    std::string term_welcome, term_prompt, term_aborted, term_tunnel, term_external;
    std::array<std::string, 3> term_fail;  // 1, 2, 3 failed attempts
    // Overview map (map_draw_panel 0x523ac, map_draw_frame 0x51d38)
    std::string map_target, map_group, map_human, map_dropoff, map_target_dest;
    std::string map_current, map_km_fmt, map_parcel, map_rel_fmt, map_time_fmt, map_time0_fmt, map_cash_fmt;
    std::string yes_hi, yes_lo, no_hi, no_lo;  // "Y"+"ES", "N"+"O" (font pages 1 and 0)
    // Shop descriptions (frontend_spec §5.6, §7.4), '#' starts a new line:
    // Weapon King item cat*5+slot and its ammo text, repairman item cat*3+slot
    // and its quantity text; the blank 5-line text drawn under them (0x800d4).
    std::array<std::string, 30> wk_desc, wk_ammo_desc;        // tables 0x83ca4, 0x83d1c
    std::array<std::string, 12> rep_desc, rep_qty_desc;       // tables 0x83d94, 0x83dc4
    std::string shop_blank;
    // Save/load screen (frontend_spec §3.3): the prompt table 0x8ae58 (12
    // entries, 0 = the blank line) and the advance widths of SAVEFONT (font 0,
    // words 0x8aeb0) and ASKFONT (font 1, words 0x8af28) for chars 0x20..0x5b
    // (0 without the executable: the glyph widths are used instead).
    std::array<std::string, 12> save_prompt;
    std::array<int, 60> savefont_adv{}, askfont_adv{};

    static UiText load(const GameData& data);
};

// printf-style substitution of %d (with optional 0 flag and width digits, as
// the game's format strings use them) for strings that come from the data.
std::string format_ints(const std::string& fmt, std::initializer_list<int> values);

}  // namespace q
