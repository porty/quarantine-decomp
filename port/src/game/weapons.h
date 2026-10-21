#pragma once
// The player's weapons and the state the weapon code shares with the HUD
// and the cab (notes/weapons_spec.md §1). The fire routines, projectiles,
// effects and enemy weapons are ObjectSystem members (weapons.cpp,
// effects.cpp, enemy_weapons.cpp): they live in the object table.

#include <array>
#include <cstdint>
#include <vector>

#include "assets/economy.h"

namespace q {

// weapon_table 0x915b8: 6 entries {word level, word ammo}. Entries 0..4 are
// the roof gun, hood weapon, missile rack, mine rack and rear weapon; entry 5
// is the Space special (the front machine gun: level = special type 1..3,
// ammo = special count).
struct Inventory {
    static constexpr int kSpecial = 5;
    std::array<int, 6> level{};  // 0 = not owned, else 1..4
    std::array<int, 6> ammo{};
    int current = -1;            // word 0x93884, -1 = none

    // reset_player_inventory 0x3297c (the hull reset to 400 is the Player's).
    void reset();
    // weapon_select_first 0x2d40c: the first owned slot 0..4, or -1.
    void select_first();
    // shop_buy_weapon 0x1200c: level[cat] = item + 1, ammo[cat] = max ammo;
    // selects the category unless it is the special.
    void buy(const Economy& eco, int cat, int item);
    // GAME.ENC record of an owned slot (index slot*5 + level - 1).
    static int record(int slot, int level) { return slot * 5 + level - 1; }
};

// The key latches game_key_commands 0x2cb64 reads (driving_spec §1.1). Ctrl
// and Alt stay set while held until a consumer clears them; Space is held.
struct WeaponKeys {
    bool fire = false;     // key[0x1d] Ctrl (semi-automatic weapons clear it)
    bool cycle = false;    // key[0x38] Alt (cleared by game_key_commands)
    bool special = false;  // key[0x39] Space
};

// Things the street actors and projectiles do to the cab. The original calls
// the player functions directly from their thinks, which run after
// player_think in the same frame; the scene applies these in order right
// after obj_run_all, which is equivalent.
struct PlayerOp {
    enum Kind : uint8_t { Damage, Bump, Jump, Spin } kind;
    int a = 0, b = 0;  // Damage(d), Bump(row), Jump(n), Spin(n, dir)
};

// A sprite drawn into the 3D view buffer by cockpit_overlay_think 0x2d114
// (windscreen splats, side-gun muzzle flashes); visible only through the
// windscreen.
struct ScreenSprite {
    enum Bank : uint8_t { Damage, Ow61, Uzi } bank;  // DAMAGE.SPR, OW61.SPR, UZISPR.SPR
    int frame = 0, x = 0, y = 0;
    bool centred = false;  // spr_draw_scaled_c (splats) vs spr_draw_scaled_tl
    bool flip = false;     // spr_draw_scaled_c_flip (the uzi in the right window)
};

// One firing-animation blit of cockpit_indicators_draw 0x143f0 (drawn over
// the composed view; cockpit_hud_spec §3.14). slot/level select the OW sprite
// the way the static overlays do.
struct HudBlit {
    int slot = 0, level = 1, frame = 0, x = 0, y = 0;
    // Blitted during obj_run_all, before the view is copied in, so the view
    // covers it on the see-through pixels (the flamethrower's OW22 frames).
    bool under_view = false;
};

// The weapon globals of the original (weapons_spec §1.10 and the busy flags).
struct WeaponState {
    Inventory inv;
    int cooldown = 0;          // word 0x93880, frames
    int ammo_flash = 0;        // word 0x93892: > 0 turns the ammo digits red
    bool ammo_red = false;     // what hud_draw_weapon showed this frame
    // Busy / controller flags
    int roofgun_busy = 0;      // 0x938e6
    int hood_busy = 0;         // 0x938a2
    int special_active = 0;    // 0x938b6
    int punisher_ctr = 0;      // 0x9389a
    int special_shot_ctr = 0;  // 0x93898
    int saw_active = 0;        // 0x938c6
    int saw_contact = 0;       // 0x938a0: +-3 or 5, decays toward 0
    int saw_ammo_ctr = 0;      // 0x938aa
    int backstabber_armed = 0; // 0x9388a
    // SHOCKER wave
    int shocker_idx = 0;       // 0x93888
    int wave_active = 0;       // 0x93890
    int wave_heading = 0;      // 0x93886 (a16)
    int wave_x = 0, wave_y = 0;  // 0x93470 / 0x9346c
    // CAN-MAN kill zone
    int mortar_zone = 0;       // 0x93894
    int zone_x = 0, zone_y = 0;  // 0x9344c / 0x93450
    // HUD flags (§1.10)
    int front_flag = 0;        // 0x938ac
    int front_l1_idx = 0;      // 0x938a8 (indicator state)
    int front_l3_idx = 0, front_l3_div = 0;
    int shotgun_idx = 0;       // 0x938bc
    int hood_seq = 0, hood_seq_idx = 0;    // 0x938be / 0x938ba
    int fission_flag = 0, fission_frame = 0;  // 0x9388e / 0x9387e
    int flamer_frame = -1;     // OW22 frame blitted by flamer_think this frame
    int missile_seq = 0, missile_seq_idx = 0;  // 0x938a6 / 0x938c2
    int saw_flag = 0;          // 0x938ae
    int saw_cycle = 0;         // 0x938b4: OW52 frames 1..5
    int saw_k = 0;             // 0x93896
    int flash_left = 0, flash_left_frame = 0;    // 0x938a4 / 0x938b0
    int flash_right = 0, flash_right_frame = 0;  // 0x9389c / 0x938c0
    int flash_toggle = 0;      // byte 0x938b8
    int flash_div = 0;         // 0x9389e
    int uzi_side = 0;          // 0x938c4
    int uzi_anim = 0;          // word 0x86276: the side-view uzi's firing frame 0..2
    int uzi_flash = 0;         // word 0x86274: its muzzle-flash frame 0..2
    int ow51_light_frame = -1, ow51_light_x = 0;  // BACKSTABBER arm (OW51 frame 4) / disarm (5) light, y 129
    int tracer_side = 0;       // word 0x862c0: the front MG tracers alternate between the guns
    bool key_fire = false;     // key[Ctrl] after game_key_commands (read by the thinks that run later)
    bool key_special = false;  // key[Space]
    // The saw's looping samples (sound_loopA/B 0x4ad56/0x4ae7b): -1 = idle
    int loop_a = -1, loop_b = -1;
};

}  // namespace q
