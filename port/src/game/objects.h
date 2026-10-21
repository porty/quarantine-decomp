#pragma once
// The object table and the city's street actors (notes/actors_spec.md §1-§4):
// the 50-slot table with its slot groups, the 20-slot street pool, the
// per-frame spawner (spawn_dispatch 0x25240: probe cell, map tags, ambient
// road traffic), despawning, and the vehicle AI that traffic and enemies share
// (enemy_vehicle_think 0x17aa0, in vehicle_ai.cpp).
//
// Records keep the original's field semantics (§7) under names; the offset
// of every field is given next to it. Values are plain ints: the s16/s8
// wrap-arounds that can matter are applied where the original relies on them.
//
// Pedestrians (ped_think 0x1b3ec and the ped spawners, §5) are in peds.cpp.
//
// Weapons, projectiles, explosions and the enemies' attacks
// (notes/weapons_spec.md) run in the same table: weapons.cpp (the player's),
// effects.cpp (explosions, debris, puffs, impacts, windscreen splats) and
// enemy_weapons.cpp (enemy fire and damage to the cab).
//
// The fare ped and the mission actors read and write the campaign's
// GameState (game/game_state.h): the fare ped hails and flags boarding
// (peds.cpp), the mission spawners, the thrown package and the bomb's
// explosions are in mission_actors.cpp (notes/fares_missions_spec.md §3).
//
// The street objects of the map tags 1..30 and 50..55 (the hazards, the
// missile launchers and the drones, actors_spec §6) are in street_objects.cpp.
//
// The flyers (vehicle types 11 and 12 in state 22: the tag-38/48 flyers, the
// periodic spinners of PCITY/JCITY and their plasma bolts, actors_spec §4.10,
// weapons_spec §3.8) are in vehicle_ai.cpp and enemy_weapons.cpp.

#include <array>
#include <cstdint>
#include <vector>

#include "assets/economy.h"
#include "assets/enemy_enc.h"
#include "game/actor_art.h"
#include "game/game_state.h"
#include "game/rand8.h"
#include "game/weapons.h"
#include "world/level.h"
#include "world/renderer.h"

namespace q {

// The player's globals that actors read (filled from Player each frame).
struct CabState {
    int x = 0, y = 0, z = 0;  // cam_pos 0x93480/0x93484/0x93488 (the lagged render camera)
    int heading16 = 0;        // word 0x8ec90, 1/16 degree
    int view_heading16 = 0;   // word 0x9387c: the rotation xform_points_to_view uses
    int speed = 0;            // word 0x9381c
    int vx8 = 0, vy8 = 0;     // words 0x93818 / 0x93816
    bool driving = true;      // player_state (0x9393a) == 2
    bool anim_tick = false;   // word 0x93934 == 0 (12 Hz divider, reloaded by player_think)
    int look = 0;             // look_dir 0x93930: +90 (F1), 0, -90 (F3); hud_mode 2 when 0
    int fire_heading16 = 0;   // word 0x93882: the cab's forward direction
    int aim_heading16 = 0;    // word 0x9388c: where the player looks
    bool hud_forward() const { return look == 0; }
};

// What the think pointer (+0x00) holds; it is the object's type and state.
enum class Think : uint8_t {
    Free,        // 0: free slot (groups 0 and 2)
    StreetIdle,  // street_slot_idle 0x4c640: clears +0x48 every frame; the slot is free once it ran
    TagInit,     // a map-tag init function (0x85d64[tag].fn); replaces itself
    Vehicle,     // enemy_vehicle_think 0x17aa0
    Ped,         // ped_think 0x1b3ec
    PedStander,  // 0x1e430: ambient (and tag 43) init of a type-4 stander, then Ped
    PedPavement, // 0x1e1a8: ambient init of a type-7 pavement walker, then Ped
    PedWalker,   // 0x1e020: ambient (and tags 42/45) init of a type-8 walker, then Ped
    DropperGen,  // 0x1d1bc: tag 40, drops type-6 peds from a height
    JumperGen,   // 0x1d318: tag 37, launches type-6 peds when the cab is near
    // Effects (effects.cpp, weapons_spec §2)
    System,            // slots 48/49: render_view_think / cockpit_overlay_think (never spawned over)
    ScreenFlash,       // screen_flash_white_think 0x354b4 (group 0): the DAC all white for a frame
    PaletteReload,     // dac_set_main_palette 0x3547c: the palette back; on to FogDecay unless fog is 120
    FogDecay,          // fog_flash_decay 0x35450: fog_distance -5 a frame down to 120
    Explosion,         // explosion_think 0x3da4c: BLAMMOG 12..23
    ExplosionB,        // explosion_think_b 0x3dacc: BLAMMOG 0..11
    ExplosionRelease,  // explosion_think_release 0x3db4c (street pool: releases the map cell)
    ExplosionInFace,   // explosion_in_face_think 0x3e4d8
    // The player's weapons (weapons.cpp, weapons_spec §1); "Init" = the spawn think
    RoofgunBurst,      // roofgun_burst_think 0x28f08
    RoofgunTracer,     // roofgun_tracer_think 0x29468
    Shotgun,           // shotgun_think 0x294f8
    ShockerInit,       // shocker_init_think 0x297bc
    ShockerWave,       // shocker_wave_think 0x296ac
    BelcherInit,       // belcher_spawn_think 0x29b94
    Belcher,           // belcher_think 0x299b8
    FlamerInit,        // flamer_init_think 0x2a5a4
    Flamer,            // flamer_think 0x2a1e8
    MortarInit,        // mortar_spawn_think 0x29ec4
    Mortar,            // mortar_think 0x29cc8
    MortarFragment,    // mortar_fragment_think 0x2a0ec
    Fission,           // fission_think 0x2a6f4
    ReaperInit,        // reaper_init_think 0x27a08
    Reaper,            // reaper_think 0x278b8
    HideShriekInit,    // 0x27ee8
    SnakeBiteInit,     // 0x27e60
    HomingMissile,     // homing_missile_think 0x27a80
    SnakeChild,        // snakebite_child_think 0x28a28
    ObliteratorInit,   // 0x28558
    Obliterator,       // obliterator_think 0x282d0
    ObliteratorBomb,   // obliterator_bomb_think 0x28720
    WidowInit,         // 0x23b10
    Widow,             // widowmaker_think 0x23a08
    DevastatorInit,    // 0x24014
    Devastator,        // devastator_think 0x23df0
    SpikeInit,         // 0x23d04
    SpikeMine,         // spikemine_think 0x23bd0
    GroundRoundInit,   // 0x24934
    GroundRound,       // groundround_think 0x2452c
    SpecialGunInit,    // special_gun_init_think 0x26f28
    SpecialGun,        // special_gun_think 0x26d88
    SpecialTracer,     // special_tracer_think 0x2771c
    // Enemy weapons (enemy_weapons.cpp, weapons_spec §3)
    EnemyTracer,       // tracer_think 0x4e370
    Fireball,          // enemy_fireball_think 0x2161c
    EnemyMissile,      // enemy_missile_think 0x21ff0
    DroppedMine,       // dropped_mine_think 0x21e90
    WalkingMine,       // walking_mine_think 0x22d3c (street pool, class 99)
    PlasmaShell,       // plasma_shell_think 0x21a38
    ThrownObject,      // thrown_obj_think 0x4d2a0 (molotov)
    CityTurret,        // city_gun_turret_think 0x4d4a0 (street pool, trigger zones 0..3)
    CitygunBullet,     // citygun_bullet_think 0x4db28
    MissileGun,        // 0x4f1fc: the trigger-zone missile gun (street pool, zones 5..9)
    MolotovThrower,    // 0x4cf98: map tag 39 (street pool, invisible)
    FlyerPlasma,       // enemy_plasma_think 0x49778: the PCITY/JCITY flyers' plasma bolt (group 2)
    // Mission actors (mission_actors.cpp, fares_missions_spec §3)
    TossedPackage,     // tossed_package_think 0x32324 (group 0)
    RandomExplosions,  // random_explosions_think 0x46448: the bomb job's success (group 0)
    ExplosionC,        // explosion_think_c 0x3d9b0: one of its rising blasts (group 2)
    MobSpawner,        // 0x20dd4 mad mob, 0x20ac8 zombies, 0x2106c football, 0x212b0 zoo (group 2; kind in +0x3e)
    ToiletSpawner,     // toilet_mission_spawner_think 0x4f524 (group 2)
    ToiletInit,        // 0x4e574: the PCITY toilet's init (street pool)
    Toilet,            // 0x4e430
    // Street objects (street_objects.cpp, actors_spec §6.3)
    Disc,              // cityobj_think_a 0x4c6c8: spiked disc, class 5
    HangBomb,          // 0x4c8e0: bomb hanging on a chain, class 6
    Balloon,           // 0x4cabc: balloon carrying a bomb, class 10
    Barrel,            // 0x4ccd4: burning drum, pushable, class 0
    Spikes,            // 0x4e6d4: spike strip, class 8
    Launcher,          // 0x4dd90: map tags 51/55, invisible missile launcher
    Drone,             // 0x4ecdc: map tags 50/53, flying drone (EMISSILE)
    DroneBomb,         // 0x4f07c: the drone's falling bomb (group 2, class 99)
    // A think from a loaded save that the port does not run (save_format_spec
    // §4.4): GameObject::orig_think holds its index in the original's think
    // table. In a street-pool slot it holds the slot until the cab is 5 cells
    // away; elsewhere it is freed on its first think. Not drawn.
    Opaque,
};

// One 0x7c-byte record (§1.3, §3.11, §4.11, §7).
struct GameObject {
    Think think = Think::Free;  // +0x00
    int tag = 0;                // map tag of TagInit (port bookkeeping)
    int z = 0;                  // +0x04 down-positive; the sprite centre
    int x = 0, y = 0;           // +0x08 / +0x0c
    int vx = 0, vy = 0;         // +0x10 / +0x12 per-frame velocity (heading*speed + knock)
    int lane = 0;               // +0x14 lane line on the one-way multi-lane blocks (144/256/368), 0 = normal
    int size = 0;               // +0x16 draw size (one texel = size/512 units)
    int frame = 0;              // +0x20 u8 explosion frame (state 3)
    int spin = 0;               // +0x21 s8 degrees per frame, -2 per frame; state 3: wreck variant 0..3
    int vmode = 0;              // +0x22 u8 vertical mode: 0 ground, 1 ballistic, 2 table
    int cls = 0;                // +0x24 class: 3 vehicle, 4 ped, -1 before init, 99 ...
    int group_index = 0;        // +0x26 group*4 + variant (ENEMY.ENC group record)
    int type = 0;               // +0x28 vehicle type 0..20
    int body_angle = 0;         // +0x2a draw heading in state 16 (rear spin attack)
    int junction_latch = 0;     // +0x2c 4-way junction stop latch (60); spin-attack counter
    int last_block = 0;         // +0x2e last map block id (resets the junction phase); dying sub-mode
    int fire_step = 0;          // +0x30 fire pattern step / muzzle-flash counter
    int cooldown = 0;           // +0x32 weapon cooldown, frames
    int variant = 0;            // +0x34 map-tag variant; vehicles: fall speed (state 13), turret heading (17), flyer phase
    int turret_target = 0;      // +0x36 type 17 turret target; flyer patrol index
    int flyer_step = 0;         // +0x38 flyer patrol step
    int fall = 0;               // +0x3a sink speed (state 23), ballistic table flag, airborne wreck speed
    int vz = 0;                 // +0x3c ballistic z speed / table index; 0x291 = explosion sound played
    int radius = 0;             // +0x3e collision half-size in x and y; 0 = no collisions, not shootable
    int half_height = 0;        // +0x42 collision half-height in z
    int hit_cause = 0;          // +0x44 u8 last damage cause (weapon category, 8 = collision)
    int hp = 0;                 // +0x46
    int state = 0;              // +0x48 AI state; street slots are free when 0
    int lane_dir = 0;           // +0x4a road direction being followed (0/90/180/270)
    int speed = 0;              // +0x4c speed index: fps_div[speed] units per frame
    int target_speed = 0;       // +0x4e (signed)
    int turn_sign = 0;          // +0x50 turn sign / rate code
    int heading = 0;            // +0x52 degrees, compass (0 = +y, 90 = +x)
    int target_heading = 0;     // +0x54
    int junction_phase = 0;     // +0x56 0 undecided, 1 turn chosen, 2 done
    int knock = 0;              // +0x58 knockback magnitude (0x1000 = 32 units per frame)
    int knock_dir = 0;          // +0x5a knockback direction, degrees
    int weapon_front = 0;       // +0x5c group word 4
    int weapon_rear = 0;        // +0x5e group word 5
    int scratch60 = 0, scratch62 = 0;  // +0x60 / +0x62
    int attack_mode = 0;        // +0x64 attack sub-mode (§4.6)
    int tint = 0;               // +0x66 s8 tint table 0..7
    int mass = 0;               // +0x68
    int tag_cell = -1;          // +0x6c spawning map cell (index into the map), -1 = none
    int mission = 0;            // +0x70 0 normal, 1 mission target, 2 mission roamer
    int goal_mode = 0;          // +0x72
    int goal_x = 0, goal_y = 0; // +0x74 / +0x78
    int orig_think = -1;        // Think::Opaque: index into the original's think table 0x8b2e8

    // Pedestrian words (class 4, §5.16). Where a ped word has a vehicle
    // counterpart of similar meaning the field above is shared: +0x20 frame
    // (corpse twitch toggle), +0x2e last_block, +0x32 cooldown (reaction
    // cooldown, corpse lifetime, collapse timer), +0x34 variant (pose, wait,
    // vz, sequence step), +0x3a fall (sink speed), +0x4a lane_dir (heading at
    // the start of the last frame), +0x4e target_speed (cruise speed), +0x50
    // turn_sign (steering rate), +0x54 target_heading (desired heading),
    // +0x66 tint (-1 = none). The rest are kept apart; a record is zeroed
    // when it is (re)initialised, so a slot never mixes the two sets.
    int walk_timer = 0;   // +0x21 s8 walk-phase timer
    int walk_phase = 0;   // +0x2a walk phase 0..3
    int pause = 0;        // +0x2c pause timer (type 8 states 4..6, type 12 fuse); type 7: heading saved while crossing
    int cross_line = 0;   // +0x30 type 7 crossing target line
    int step = 0;         // +0x36 animation step; type 6 vz; type 10 wave toggle (low byte)
    int wait = 0;         // +0x38 type 10 wave timer; type 9 trigger delay
    int seq_timer = 0;    // +0x40 sequence step timer (types 3, 6)
    int block_lock = 0;   // +0x56 type 7 "same block" lock
    int undo_timer = 0;   // +0x58 diagonal-turn undo timer
    int pending_turn = 0; // +0x5a pending diagonal turn, degrees
    int special = 0;      // +0x5c mission flag: always dragged under, dies by collapse
};

// A radar blip (hud_draw_radar 0x2ebec): view-space position and sprite.
enum class BlipKind : uint8_t { Vehicle, Spinner, Pedestrian };  // RADAR2 frames 9 (red), 8 (yellow), 10 (green)
struct RadarBlip {
    int view_x = 0, view_z = 0;
    BlipKind kind = BlipKind::Vehicle;
};

// xform_points_to_view 0x30cc8 for one point about a centre, rotated by a view
// heading (1/16 degree): x lateral (+ right), z depth (+ ahead), s16.
ViewPoint view_xform(int view_heading16, int cx, int cy, int px, int py);

// actor_rel_to_cab 0x214c4: where an actor is relative to the cab's view.
struct CabRelation {
    int side = -1;     // 0x93826: 0 ahead, 1 behind (within 10*32 laterally, 64*32 in depth), -1 neither
    int lat = 0;       // 0x93878: |view x| / 32
    int dep = 0;       // 0x9387a: |view z| / 32
    int dir = 0;       // 0x93834: quantised headings 0 same, 1 opposite, 2 crossing
};

// What player_hit_ped 0x1dcd4 asks of the cab.
struct PedHitResult {
    bool hit = false;        // the ped reacted (the cab bumps and its derived speed word halves)
    bool knockback = false;  // the hover boss (type 11) pushes the cab instead (player_hit_knockback 0x142c8)
    int splats = 0;          // windscreen_splat_spawn(1, -1, 0) calls
};

// What a street object's cab-contact handler asks of the cab (classes 5, 6,
// 8 and 10 of player_collide_objects 0x26c48, table 0x26c1c).
struct StreetHit {
    int damage = 0;     // player_take_damage
    bool bump = false;  // player_bump_start(0)
    int jump = 0;       // player_jump_start(n) when n != 0
};

class ObjectSystem {
public:
    static constexpr int kSlots = 50;
    static constexpr int kPoolFirst = 10;  // street pool index i is slot 10 + i
    static constexpr int kPoolSize = 20;
    static constexpr int kMaxDrawEntries = 40;  // render_obj_table 0x8f160
    static constexpr int kFps = 28;             // fps_measure at the port's fixed 38 Hz

    ObjectSystem(const Level& level, const EnemyTables& enemy, const ActorArt& art);

    // level_start 0x2b704: obj_clear_all, then the street pool goes idle
    // (level_spawn_core_objects 0x2c030). The player and the effect slots of
    // groups 0 and 2 are run by their own classes.
    void level_start();

    // One original frame, split around the player's think (slot 0):
    void spawn_dispatch(const CabState& cab);   // spawn_dispatch 0x25240, before obj_run_all
    void run_objects(const CabState& cab);      // obj_run_all 0x32b78 for slots 1..49
    void end_frame();                           // hud_update's weapon parts, obj_hitflash_decay 0x14a30

    GameObject& obj(int slot) { return objects_[static_cast<size_t>(slot)]; }
    const GameObject& obj(int slot) const { return objects_[static_cast<size_t>(slot)]; }
    Rand8& rand8() { return rand_; }

    // obj_overlaps_player 0x43e58: the cab's 64x64x20 box against the object's.
    static bool overlaps_cab(const GameObject& o, int cab_x, int cab_y, int cab_z);

    // Billboards queued by the thinks of the last frame, in slot order (at most 40).
    const std::vector<RenderActor>& draw_list() const { return draw_list_; }
    // Sound effect ids raised since the last call.
    std::vector<int> take_sounds() { std::vector<int> s; s.swap(sounds_); return s; }
    void play_sound(int id) { sounds_.push_back(id); }

    // Rebuilds the draw list as seen from another viewpoint (only the view
    // selection depends on it), without running any AI. For free cameras.
    void draw_for_viewer(const CabState& viewer);

    std::vector<RadarBlip> radar_blips(const CabState& cab) const;
    int count_vehicles() const;  // street slots holding a live vehicle think
    int count_peds() const;      // street slots holding a live ped think

    // player_hit_ped 0x1dcd4 (class 4 in player_collide_objects).
    PedHitResult player_hit_ped(int slot, const CabState& cab);
    // The street objects' cab handlers (street_objects.cpp): cityobj_hit
    // 0x4c65c (class 5), cityobj_knocked 0x4c800 (6), 0x4e67c (8), 0x4cbf0 (10).
    // Class 0 (player_hit_pushable 0x4dcc4) is Player::hit_pushable.
    StreetHit player_hit_street_object(int slot, const CabState& cab);
    // The spike strips' two global phases (words 0x930c0 / 0x930c2), stepped
    // by player_think 0x312e3 every frame from clock_seconds bit 1.
    void spike_phase_tick();
    int spike_phase(int i) const { return spike_phase_[static_cast<size_t>(i & 1)]; }

    // The campaign state the fare ped and the mission actors use. Without an
    // attached one the system uses its own (fares on, nobody aboard).
    GameState& game() { return *game_; }
    const GameState& game() const { return *game_; }
    void attach_game(GameState* g) { game_ = g ? g : &own_game_; }

    // --- fares and missions (mission_actors.cpp) ---
    enum class Mob { MadMob, Zombies, Football, Zoo };
    void despawn(int slot);                        // obj_despawn_release_cell 0x19e58 (street slots)
    void passenger_eject(const CabState& cab);     // passenger_eject 0x1e720
    void package_toss(const CabState& cab);        // package_toss 0x3224c
    int mission_vehicle(int group);                // street_pool_alloc(0,10) + enemy_spawn_init + 0x174ec; -1 if full
    int vehicle_hover(int type) const;             // ENEMY.ENC vehicle record word 1 (0x936a8[type*5])
    int ground_at(int x, int y, int z) const { return ground_height(x, y, z); }
    bool spawn_mob_spawner(Mob kind, int x, int y);   // 0x20d14 / 0x209e8 / 0x20f98 / 0x211dc
    bool spawn_toilet_spawner(int x, int y);       // toilet_mission_start 0x4f46c
    int spawn_hover_boss(int x, int y, int hp);    // mission_setup_flyboss 0x13460; -1 if full
    void bomb_success_explosions();                // 0x466c4
    void gang_target_next();                       // 0x2fe20: game.gang_target -> the next living gang vehicle
    int pool_slot(int i) const { return kPoolFirst + i; }  // table 0x930f8
    void set_toss_sprite(const SpriteBank* b) { toss_ = b; }
    void player_hit_toilet(int slot, const CabState& cab);  // 0x4e618 (class 7)
    void backstabber_launch();                     // weapon5_launch_cover 0x2df1c: the charge goes off

    // --- weapons (weapons.cpp, effects.cpp, enemy_weapons.cpp) ---
    void set_economy(const Economy& e) { economy_ = e; }  // GAME.ENC weapon records (damage)
    WeaponState& weapons() { return weapons_; }
    const WeaponState& weapons() const { return weapons_; }
    // The weapon parts of player_think (slot 0), called by Player::step:
    void weapon_cooldown_tick();                                    // 0x31237
    void player_ram_objects(const CabState& cab);                   // 0x2e240: the THRASHER saw
    void game_key_commands(WeaponKeys& keys, const CabState& cab);  // 0x2cb64: Alt, Space, Ctrl
    // player_hit_vehicle 0x14a6c with the BACKSTABBER armed and the vehicle
    // ahead: the charge fires and destroys it.
    void backstabber_fire(int slot, const CabState& cab);
    // enemy_destroy 0x48694 called from outside the vehicle's own think.
    void enemy_destroy(int slot, const CabState& cab);
    // windscreen_splat_spawn 0x2cff0 (cockpit_hud_spec §3.15); variant -1 = random.
    void windscreen_splat_spawn(int type, int variant);
    // What the actors did to the cab this frame, in call order (drained by the scene).
    std::vector<PlayerOp> take_player_ops() { std::vector<PlayerOp> v; v.swap(player_ops_); return v; }
    // Drawn into the 3D view this frame (splats, side-gun flashes), and the
    // weapon firing animations over the cockpit.
    const std::vector<ScreenSprite>& screen_sprites() const { return screen_sprites_; }
    const std::vector<HudBlit>& hud_blits() const { return hud_blits_; }
    bool white_flash() const { return white_flash_; }
    // fog_distance (word 0x88c58) for this frame's render: what the thinks
    // left before render_view_cells (slot 48). The render's walls then leave
    // 110 behind; the port assumes every frame draws a wall.
    int render_fog() const { return render_fog_; }
    // The side-view uzi arm (UZISPR2, cockpit_uzi_side_draw 0x27258): blitted
    // onto the window picture under the view; frame -1 = not drawn this frame.
    struct UziArm { int frame = -1, x = 0, y = 0; };
    UziArm uzi_arm() const { return uzi_arm_; }  // screen_flash_white_think: DAC all white
    // clock_seconds 0x937cc (game_clock_update 0x30888: 18 ticks of 19 Hz = 36 frames at 38 Hz), 0..59.
    int clock_seconds() const { return game_->clock_seconds; }
    int count_projectiles() const;  // slots 30..47 in use
    // The mission kill counter (word 0x9390c): kill_count_dec 0x20f44 lowers
    // it for objects with +0x70 set.
    int kill_counter() const { return game_->mission_count; }

    const Level& level() const { return level_; }
    const EnemyTables& enemy() const { return enemy_; }

    // --- saving and loading (game/save_game.h) ---
    // True when the slot's record was (re)created or freed since the last
    // load_reset(): its bytes no longer come from the loaded save.
    bool respawned(int slot) const { return respawned_[static_cast<size_t>(slot)]; }
    // A loaded game: every record now comes from the save (respawned all
    // false), the map's "spawned" bits are clear (the reloaded map), and the
    // per-level state the save does not hold is at its level-start values.
    void load_reset();

private:
    friend struct PlayerWeaponCode;  // weapons.cpp
    friend struct EffectCode;        // effects.cpp
    friend struct EnemyWeaponCode;   // enemy_weapons.cpp

    // --- object table and weapon helpers (effects.cpp) ---
    static constexpr int kGroup2First = 30, kGroup2Last = 47;  // 48/49 hold the render and cockpit thinks
    int obj_spawn(Think t, int group);           // 0x32acc: a free slot of the group, 0 if none
    void kill(int slot);                         // obj_kill_self 0x32bc0
    void run_slot(int slot, const CabState& cab);
    void run_effect(int slot, const CabState& cab);         // effects.cpp
    void run_player_weapon(int slot, const CabState& cab);  // weapons.cpp
    void run_enemy_weapon(int slot, const CabState& cab);   // enemy_weapons.cpp
    int find_colliding(int self) const;          // obj_find_colliding 0x26adc
    int projectile_move_and_hit(int slot, int k);  // 0x2dd18: 0 nothing, 1 object, 2 wall
    void take_weapon_damage(int t, int k);       // enemy_take_weapon_damage 0x2e1f8
    int weapon_damage(int k) const;              // GAME.ENC damage of the player's slot k-1
    bool touches_player(const GameObject& o, const CabState& cab) const;  // obj_touches_player 0x2694c
    void player_op(PlayerOp::Kind k, int a, int b = 0) { player_ops_.push_back({k, a, b}); }
    void kill_count_dec(GameObject& o);          // 0x20f44
    void move_polar(GameObject& o, int a16, int i);  // obj_move_polar 0x2d67c
    void set_velocity_raw(GameObject& o, int a16, int v);  // obj_set_velocity_raw 0x2d5ac
    static void add_cab_velocity(GameObject& o, const CabState& cab);  // obj_add_player_velocity 0x2dc4c
    static void place_from_cab(GameObject& o, const CabState& cab, int deg, int d);   // 0x2d834
    static void place_from_view(GameObject& o, const CabState& cab, int deg, int d);  // 0x2d8e8
    static void offset_polar(GameObject& o, int a16, int d);  // obj_offset_polar 0x2d760
    int gravity_to_floor(GameObject& o, int off);  // obj_gravity_to_floor 0x24c34: 1 = hard landing
    int ground_height(int x, int y, int z) const;  // get_ground_height 0x41594
    void impact_fx_spawn(int x, int y, int type, int sub, int variant, int z);  // 0x2d2e0
    void explode(int slot, Think t);             // switch to an explosion think, frame 0
    void spawn_explosion_at(const GameObject& src, int size, int z, bool silent);  // explosion_think object
    void particle_burst5(const GameObject& o);   // particle_burst5 0x3e074 (enemy context)
    void puff_spawn(int x, int y, int z, bool follow);
    void cockpit_overlay_world();                // the impact part of cockpit_overlay_think 0x2d114
    void cockpit_overlay_screen(const CabState& cab);  // splats and side-gun flashes
    void uzi_side_draw(const CabState& cab);     // cockpit_uzi_side_draw 0x27258
    void particles_think();                      // particles_think 0x3e1f8 (fixed slot 1)
    void puffs_think(const CabState& cab);       // smoke_puffs_think 0x2412c (fixed slot 3)
    void cockpit_indicators(const CabState& cab);  // the state side of cockpit_indicators_draw 0x143f0
    void draw_part(ArtSet set, int frame, int dx, int dy, bool mirror, int x, int y, int z, int size);

    // --- mission actors (mission_actors.cpp) ---
    void run_mission_actor(int slot, const CabState& cab);
    void tossed_package_think(int slot, const CabState& cab);
    void random_explosions_think(int slot);
    void mob_spawner_think(int slot);
    void toilet_spawner_think(int slot);
    void toilet_think(int slot, const CabState& cab);
    const SpriteBank* toilet_bank() const;
    void attack_tail(GameObject& o);    // 0x1a7dc (attack mode 1)
    void attack_roamer(GameObject& o);  // 0x46e48 (attack mode 6)

    // --- enemy weapons (enemy_weapons.cpp) ---
    void enemy_area_effects(GameObject& o);      // 0x1a5e8: SHOCKER wave, CAN-MAN zone
    void retaliate(GameObject& o);               // enemy_retaliate 0x22500
    void out_of_control(GameObject& o);          // enemy_out_of_control 0x4879c (state 9)
    void front_burst(GameObject& o);             // enemy_front_gun_burst 0x22894
    void rear_burst(GameObject& o);              // enemy_rear_gun_burst 0x229cc
    void rear_gun_trigger(GameObject& o);        // 0x22c20
    void attack_done(GameObject& o);             // enemy_attack_done 0x19f24
    void mine_drop_state(GameObject& o);         // enemy_mine_drop_state 0x22440 (state 16)
    void turret_vehicle_aim(GameObject& o);      // enemy_turret_vehicle_aim 0x49c40
    void spawn_tracer(int x, int y, int z, int dir, int vz);  // 0x22b2c
    void spawn_fireball(const GameObject& o, int dang, int speed);  // 0x21968
    void spawn_missile(GameObject& o, int dang, int homing);  // 0x22258
    void spawn_dropped_mine(const GameObject& o, int dang);  // 0x21d8c
    void spawn_walking_mine(const GameObject& o, int mode);  // 0x22fbc
    void spawn_plasma_shell(const GameObject& o);  // 0x49af4
    void fly_fire(const GameObject& o);          // 0x4969c: the flyers' plasma bolt
    void spawn_thrown(const GameObject& o, int z, int vz, int speed, int size, int dir);  // molotov
    void spawn_trigger_zones();                  // 0x25350: turrets and missile guns
    void pick_probe_cell(const CabState& cab);
    void map_tag_spawn();
    void run_tag_init(int slot);
    void tag_stub_think(int slot, const CabState& cab);  // a loaded Opaque street record

    // --- street objects (street_objects.cpp, actors_spec §6) ---
    bool run_street_tag_init(int slot);          // the inits of tags 1..30, 50, 51, 53, 55
    void run_street_object(int slot, const CabState& cab);
    void place_in_lane(int slot, int v);         // obj_place_in_lane 0x25700
    void place_offset3(GameObject& o, int v);    // obj_place_offset3 0x257cc
    void disc_setup(int slot);                   // cityobj_setup_a 0x4c784
    void hangbomb_setup(int slot);               // 0x4ca38
    void balloon_setup(int slot);                // 0x4cb7c
    void barrel_setup(int slot);                 // 0x4cf18
    void spikes_setup(int slot);                 // 0x4e7f4
    void extra_spawn(int parent, Think kind, int lane, int phase);  // 0x4eaa4 / 0x4eb1c / 0x4eb8c / 0x4ebfc / 0x4ec6c
    void disc_think(int slot, const CabState& cab);
    void hangbomb_think(int slot, const CabState& cab);
    void balloon_think(int slot, const CabState& cab);
    void barrel_think(int slot, const CabState& cab);
    void spikes_think(int slot, const CabState& cab);
    void launcher_think(int slot, const CabState& cab);
    void drone_think(int slot, const CabState& cab);
    void drone_bomb_think(int slot, const CabState& cab);
    void drone_drop_bomb(int drone);             // 0x4ef90
    void emissile_draw(const GameObject& o, const CabState& cab);  // missile_draw_rotated(1) 0x28bf0
    void spawn_ambient_enemy(const CabState& cab);
    int spawn_pick_dir(const CabState& cab);
    int road_walk_cells(int dir, int steps, const CabState& cab);
    void spawn_on_road(int dir, const CabState& cab);
    void spawn_place_lane(int dir, const CabState& cab);
    int vehicle_box_overlap_any(int self, int x, int y, int w, int h) const;
    void pick_group();
    void clear_motion_fields(GameObject& o);
    void spawn_init(int slot, int group, int variant, int state);
    void release(int slot);  // obj_despawn_release_cell 0x19e58
    int street_pool_alloc(int first, int last);  // 0x254e0: a free slot or -1
    void lookup_cell(int x, int y);  // map_lookup_cell: cur_block_, cur_road_
    int block_at(int x, int y) const;
    int cell_index(int x, int y) const;  // -1 off the map
    bool far_from_cab(const GameObject& o, const CabState& cab, int lim) const;

    // --- drawing ---
    void draw_single(const SpriteBank* bank, int frame, int x, int y, int z, int size, int tint);
    void draw_parts(const PartList& list, bool mirror, int x, int y, int z, int size, int tint);

    // --- vehicles (vehicle_ai.cpp) ---
    struct VehicleCtx {  // the think's working globals (§4.1)
        int slot = 0;
        const CabState* cab = nullptr;
        int lx = 0, ly = 0;          // x % 512, y % 512 at think start (0x93858 / 0x93856)
        int cell_x = 0, cell_y = 0;  // x / 512, y / 512 (0x93866 / 0x93862)
        int block = 0, road = 0;     // cur_block_id 0x937b0, cur_road_type 0x937be
        bool kc_lanes = false, c0_lanes = false;  // 0x93842, 0x8e798
        int rel_fb = -1, rel_lat = 0, rel_dep = 0, rel_dir = 0;  // 0x93826, 0x93878, 0x9387a, 0x93834
        int floor = 0, target_z = 0;  // 0x8e790, 0x8e79a
    };
    void vehicle_think(int slot, const CabState& cab);
    void special_lane_blocks(int block, bool& kc, bool& c0) const;
    void rel_to_cab(const GameObject& o);
    CabRelation cab_relation(const GameObject& o, const CabState& cab) const;
    const GroupRecord& group_of(const GameObject& o) const;
    void attack_mode_update(GameObject& o);
    void attack_assign(GameObject& o);
    void attack_ram(GameObject& o);
    void attack_gunner(GameObject& o);
    void attack_cab(GameObject& o);
    void fire_front(GameObject& o);
    void fire_rear(GameObject& o);
    void drive_road(GameObject& o);
    void lane_keep(GameObject& o, int tol, int step);
    void centre_line(GameObject& o, int tol, int step);
    void look_ahead_vehicles(GameObject& o);
    bool lane_clear(const GameObject& o) const;
    void lane_change_kc(GameObject& o);
    void lane_change_c0(GameObject& o);
    void lane_dodge(GameObject& o);
    bool in_lane(const GameObject& o) const;
    void straight_road_checks(GameObject& o);
    bool road_ahead_ok(GameObject& o);
    bool road_type_drivable(int block) const;
    void horn(GameObject& o);
    void u_turn(GameObject& o);
    void junction4_decide(GameObject& o);
    void pick4way(GameObject& o);
    void tjunction_decide(GameObject& o);
    void junction_execute(GameObject& o);
    void corner_turn(GameObject& o);
    bool in_turn_window(int t, int w) const;
    int junction(int road, int dir, int k) const;  // J 0x88cd6, -1 = none
    void turning(GameObject& o);
    int turn_dir(const GameObject& o) const;
    void set_turn(GameObject& o);
    void begin_turn(GameObject& o, int t);
    void turn_toward(GameObject& o, int sign);
    void open_area_drive(GameObject& o);
    void set_goal(GameObject& o, int mode);
    void set_target_speed(GameObject& o, int v);
    void speed_controller(GameObject& o);
    void set_velocity_polar(GameObject& o, int a16, int spd);
    void knock_spin_decay(GameObject& o);
    void velocity_and_walls(GameObject& o);
    void collide_street_objects(GameObject& o);
    void vehicle_vs_vehicle(GameObject& a, GameObject& b);
    void hit_reaction(GameObject& o);
    void set_vmode(GameObject& o, int mode, int v);
    void z_follow(GameObject& o);
    void z_ballistic(GameObject& o);
    void knocked(GameObject& o);
    void recover_setup(GameObject& o);
    void reverse_check(GameObject& o);
    void recover(GameObject& o);
    void resume_route(GameObject& o);
    void back_off(GameObject& o);
    void falling(GameObject& o);
    void sinking(GameObject& o);
    void flying(GameObject& o);                  // veh_state_flying 0x48e8c (state 22)
    void fly_patrol(GameObject& o);              // amode 0: 0x48ef4
    void fly_climb(GameObject& o);               // amode 1: 0x4947c
    void fly_circle(GameObject& o);              // amode 2: 0x49158
    void fly_crash(GameObject& o);               // amode 3: 0x493d4
    void fly_away(GameObject& o);                // amode 4: 0x49228
    void fly_attack(GameObject& o);              // amode 5: 0x49290
    void fly_bob(GameObject& o);                 // 0x49968 (the other cities)
    void fly_height(GameObject& o, int t);       // 0x49100: 2 units a frame towards t
    void fly_height_tick(GameObject& o, int t);  // 0x24be4: 1 unit per animation tick towards t
    void aim_at_cab(GameObject& o, int rate);    // the bearing to the cab, tsign = turn_dir*rate, turn
    void spawn_periodic_flyer(const CabState& cab);  // enemy_spawn_periodic 0x48a40
    void vehicle_destroy(GameObject& o);
    void wreck_flip(GameObject& o);  // 0x3dd54
    void state_destroyed(GameObject& o);
    void sound_at_distance();
    void vehicle_despawn_check(GameObject& o);
    void vehicle_draw(GameObject& o);
    void draw_wreck(GameObject& o);
    void draw_fire(GameObject& o, int dz);
    bool flying_type(const GameObject& o) const { return o.type == 11 || o.type == 12; }
    int fps_div(int i) const;
    int fps_mul(int i) const;

    // --- pedestrians (peds.cpp) ---
    struct PedCtx {  // ped_think's working globals (§5.2)
        int slot = 0;
        const CabState* cab = nullptr;
        int xmod = 0, ymod = 0;      // x % 512, y % 512 (0x93858 / 0x93856)
        int block = 0, road = 0;     // map_lookup_actor_cell: cur_block_id / cur_road_type
        int rec_heading = 0;         // +0x52 as loaded (what drawing from the record sees)
        int start_heading = 0;       // 0x93876, written to +0x4a at the end
        int p_lo = 96, p_hi = 416;   // pavement lines 0x9383e / 0x93828
        int k_lo = 112, k_hi = 400;  // kerbs 0x93832 / 0x9384e
        int ground = 0;              // get_ground_height 0x8e794
        CabRelation rel;
    };
    void spawn_ambient_peds(const CabState& cab);
    void ped_init(int slot, int type);
    void ped_spawn_stander(int slot);
    void ped_spawn_pavement_walker(int slot);
    void ped_spawn_walker(int slot);
    void ped_place_on_pavement(int slot);
    bool run_ped_tag_init(int slot);
    void ped_think(int slot, const CabState& cab);
    void dropper_gen_think(int slot, const CabState& cab);
    void jumper_gen_think(int slot, const CabState& cab);
    void driver_bails(const GameObject& vehicle);
    void ped_hit_by_vehicle(GameObject& vehicle, GameObject& ped);
    bool ped_should_despawn(const GameObject& o, const CabState& cab) const;
    void ped_pavement_bounds();
    void ped_check_death(GameObject& o);
    void ped_scream(const GameObject& o);
    void ped_undo_turn(GameObject& o);
    void ped_kerb_check(GameObject& o);
    bool ped_in_view(const GameObject& o) const;
    void ped_turn_toward(GameObject& o);
    void ped_set_goal(GameObject& o, int mode);
    void ped_walker(GameObject& o);
    void ped_road_walk(GameObject& o);
    void ped_wander_turn(GameObject& o);
    void ped_dodge(GameObject& o);
    void ped_throw_seq(GameObject& o);
    void ped_pavement_walker(GameObject& o);
    void ped_maybe_cross(GameObject& o);
    void ped_cross_target(GameObject& o);
    bool ped_arrived(const GameObject& o) const;
    void ped_manhole(GameObject& o);
    void ped_gunman(GameObject& o);
    void ped_faller(GameObject& o);
    void ped_lurker(GameObject& o);
    void ped_fare(GameObject& o);
    void ped_corpse(GameObject& o);
    void ped_dying(GameObject& o);
    void ped_become_corpse(GameObject& o, int z);
    void ped_mission_count(GameObject& o);
    void ped_mission_steer(GameObject& o);       // 0x2027c (type 8 mission peds)
    bool outside_mission_area(const GameObject& o) const;  // ped_outside_area 0x46dac
    void goal_point(const GameObject& o, int mode, int slot, int& tx, int& ty);  // actor_set_goal's targets
    void ped_hover_boss(GameObject& o);          // 0x13614 (type 11)
    void ped_draw(const GameObject& o, PedTable t, int index, bool mirror = false, int z_add = 0);
    void ped_draw_walk(GameObject& o, PedTable t, int heading, int reload);

    const Level& level_;
    const EnemyTables& enemy_;
    const ActorArt& art_;
    int city_ = 0;
    std::array<GameObject, kSlots> objects_{};
    std::array<bool, kSlots> respawned_{};  // see respawned()
    void mark_respawned(int slot) { respawned_[static_cast<size_t>(slot)] = true; }
    std::array<int, kSlots> hitflash_{};  // word 0x93494[slot], counts up to 4: the vehicle-vehicle cooldown
    std::vector<uint8_t> cell_spawned_;   // map cell bit 7 (0x80): "this cell's actor exists"
    Rand8 rand_;
    VehicleCtx ctx_;

    // Spawner state (§2, §3.2)
    int phase_ = 0;           // word 0x860e6
    int probe_idx_ = 0;       // word 0x860e0
    int probe_x_ = 0, probe_y_ = 0;  // 0x9330c / 0x93308 (also the road walk's result)
    int view_q_ = 0;          // word 0x93846: quantised view heading, degrees
    int cur_block_ = 0, cur_road_ = 0;  // map_lookup_cell results
    int spawn_slot_ = 0;      // word 0x9382a
    int spawn_rr_ = 0;        // low word of 0x937ba: direction round robin
    int spawn_alt_ = 0;       // low word of 0x93844
    int want_heading_ = 0;    // word 0x93822
    bool spawn_kc_ = false, spawn_c0_ = false;  // one-way flags of the cab's block (0x93842 / 0x8e798)
    int group_ = 0;           // word 0x9382c
    int group_rr_ = 0;        // word 0x842ac (persists across levels in the original)
    int periodic_timer_ = 0;  // word 0x85d60
    std::array<int, 2> spike_phase_{};  // words 0x930c0 (A) / 0x930c2 (B), 0..4

    // Shared AI globals
    int overtake_latch_ = 0;  // word 0x84288: set by look_ahead_vehicles, never cleared
    int horn_timer_ = 0;      // word 0x937da
    int fire_ctr_a_ = 0, fire_ctr_b_ = 0;  // words 0x93932 / 0x93936

    PedCtx pctx_;
    GameState own_game_;
    GameState* game_ = &own_game_;
    const SpriteBank* toss_ = nullptr;  // TOSS%04d.SPR of the current mission (0x8e8a8)
    const CabState* spawn_cab_ = nullptr;  // the cab during run_objects (for the init thinks)
    int draw_owner_ = -1;                  // the slot whose think is queueing billboards

    std::vector<RenderActor> draw_list_;
    std::vector<int> draw_slot_;  // the slot that queued each draw-list entry (draw_for_viewer)
    std::vector<int> sounds_;

    // Weapons and effects
    Economy economy_;
    WeaponState weapons_;
    std::vector<PlayerOp> player_ops_;
    struct Impact { int x = -1, y = 0, z = 0, seq = 0, step = 0; };  // 0x8e9d0, 4 entries
    std::array<Impact, 4> impacts_{};
    struct Splat { int x = -1, y = 0, seq = 0, step = 0, timer = 0; };  // 0x8ea90, 12 entries
    std::array<Splat, 12> splats_{};
    struct Particle {  // 0x9de70, 8 x 24 bytes
        int x = -1, y = 0, heading16 = 0, z = 0, vz = 0, speed = 0, anim = 0, base = 0, nograv = 0, size = 0;
    };
    std::array<Particle, 8> particles_{};
    struct Puff { int x = -1, y = 0, frame = 0, z = 0, follow = 0; };  // 0x8e7a0, 12 entries
    std::array<Puff, 12> puffs_{};
    std::vector<ScreenSprite> screen_sprites_;
    std::vector<HudBlit> hud_blits_;
    bool white_flash_ = false;
    int fog_ = 110;         // word 0x88c58 between the frames' renders
    int render_fog_ = 110;  // its value when the last frame was rendered
    UziArm uzi_arm_;
    CabState last_cab_;
};

}  // namespace q
