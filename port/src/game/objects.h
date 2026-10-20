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
// Not ported yet (each place carries a TODO): street hazards and turrets
// (their map tags hold a pool slot through TagStub so that slot pressure on
// traffic stays like the original), the periodic flyer, weapons
// (fire_front/fire_rear, attack bursts, hits, the peds' shots and molotovs),
// the flying AI of PCITY/JCITY, debris particles, windscreen splats and the
// mission peds.

#include <array>
#include <cstdint>
#include <vector>

#include "assets/enemy_enc.h"
#include "game/actor_art.h"
#include "game/rand8.h"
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
};

// What the think pointer (+0x00) holds; it is the object's type and state.
enum class Think : uint8_t {
    Free,        // 0: free slot (groups 0 and 2)
    StreetIdle,  // street_slot_idle 0x4c640: clears +0x48 every frame; the slot is free once it ran
    TagInit,     // a map-tag init function (0x85d64[tag].fn); replaces itself
    Vehicle,     // enemy_vehicle_think 0x17aa0
    TagStub,     // PLACEHOLDER for map-tag objects that are not ported yet
    Ped,         // ped_think 0x1b3ec
    PedStander,  // 0x1e430: ambient (and tag 43) init of a type-4 stander, then Ped
    PedPavement, // 0x1e1a8: ambient init of a type-7 pavement walker, then Ped
    PedWalker,   // 0x1e020: ambient (and tags 42/45) init of a type-8 walker, then Ped
    DropperGen,  // 0x1d1bc: tag 40, drops type-6 peds from a height
    JumperGen,   // 0x1d318: tag 37, launches type-6 peds when the cab is near
};

// One 0x7c-byte record (§1.3, §3.11, §4.11, §7).
struct GameObject {
    Think think = Think::Free;  // +0x00
    int tag = 0;                // map tag of TagInit / TagStub (port bookkeeping)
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

// The fare globals the waiting fare ped (type 10) reads and writes
// (notes/fares_missions_spec.md §1.1). The fare system owns them; until it
// is ported the defaults keep fares on and nobody aboard.
struct FareLink {
    bool enabled = true;            // word 0x938dc != 0 (set at level start)
    bool passenger_aboard = false;  // word 0x88c4c
    // Written by the ped:
    int hailed_slot = -1;           // the frame a fare was hailed (state 2 -> 3); the fare logic takes it
    int fare_limit = 0;             // word 0x93500 = rand8()%10 + 30, set with the hail
    bool pickup_ping = false;       // word 0x937ae (HUD "PICK UP")
    int target_x = 0, target_y = 0; // 0x93490 / 0x9348c: the waiting fare
    bool ready_to_board = false;    // word 0x938da: the cab is stopped in the fare's cell
    int board_slot = -1;            // word 0x938ca - 1
};

// What player_hit_ped 0x1dcd4 asks of the cab.
struct PedHitResult {
    bool hit = false;        // the ped reacted (the cab bumps and its derived speed word halves)
    bool knockback = false;  // the hover boss (type 11) pushes the cab instead (player_hit_knockback 0x142c8)
    int splats = 0;          // windscreen_splat_spawn(1, -1, 0) calls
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
    void run_street_pool(const CabState& cab);  // obj_run_all 0x32b78 for slots 10..29
    void end_frame();                           // obj_hitflash_decay 0x14a30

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

    FareLink& fares() { return fares_; }
    const FareLink& fares() const { return fares_; }

    const Level& level() const { return level_; }
    const EnemyTables& enemy() const { return enemy_; }

private:
    // --- spawning (objects.cpp) ---
    void pick_probe_cell(const CabState& cab);
    void map_tag_spawn();
    void run_tag_init(int slot);
    void tag_stub_think(int slot, const CabState& cab);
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
    void flying(GameObject& o);
    void vehicle_destroy(GameObject& o);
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
    void ped_draw(const GameObject& o, PedTable t, int index, bool mirror = false, int z_add = 0);
    void ped_draw_walk(GameObject& o, PedTable t, int heading, int reload);

    const Level& level_;
    const EnemyTables& enemy_;
    const ActorArt& art_;
    int city_ = 0;
    std::array<GameObject, kSlots> objects_{};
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

    // Shared AI globals
    int overtake_latch_ = 0;  // word 0x84288: set by look_ahead_vehicles, never cleared
    int horn_timer_ = 0;      // word 0x937da
    int fire_ctr_a_ = 0, fire_ctr_b_ = 0;  // words 0x93932 / 0x93936
    int frame_count_ = 0;     // drives clock_seconds 0x937cc (18 ticks of 19 Hz = 36 frames)

    PedCtx pctx_;
    FareLink fares_;
    const CabState* spawn_cab_ = nullptr;  // the cab during run_street_pool (for the init thinks)
    int draw_owner_ = -1;                  // the slot whose think is queueing billboards

    std::vector<RenderActor> draw_list_;
    std::vector<int> draw_slot_;  // the slot that queued each draw-list entry (draw_for_viewer)
    std::vector<int> sounds_;
};

}  // namespace q
