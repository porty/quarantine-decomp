#pragma once
// The player's cab: input, speed, steering, collisions and eye height,
// stepped at the original's fast-machine rate (notes/driving_spec.md).
// One step = one original frame at 38 Hz with fps_measure = 28.

#include <array>
#include <cstdint>
#include <vector>

#include "game/objects.h"
#include "world/collision.h"
#include "world/level.h"
#include "world/renderer.h"

namespace q {

struct DriveInput {
    bool up = false, down = false, left = false, right = false;  // held
    bool alt = false;           // Alt held: weapon cycle (the scene turns it into the key latch)
    bool fire = false;          // Ctrl held
    bool special = false;       // Space held: the front machine gun
    bool nitro = false;         // Tab, one-shot
    bool jump = false;          // Z, one-shot
    bool eject = false;         // E, one-shot: drop the passenger or throw the package
    bool map = false;           // M, one-shot: the overview map
    bool target_next = false;   // T, one-shot: the next gang member on the compass
    int look = 0;               // +90 (F1, left), 0 (F2), -90 (F3, right); held as a mode
};

enum class DoorEvent { None, Repair, WeaponKing, ExitTerminal, Teleport };

class Player {
public:
    static constexpr double kStepHz = 38.0;
    static constexpr int kFps = 28;  // fps_measure for 38 Hz (driving_spec §2)

    explicit Player(const Level& level);

    // Places the cab at a world position facing a heading (1/16 degree).
    void spawn(int x, int y, int heading16);

    // One original frame. object_hits are the renderer's records from the
    // previous frame (map objects in contact range). With an object system
    // the cab collides with the street pool (player_collide_objects) and the
    // weapon keys are handled (game_key_commands); keys are the latches of
    // driving_spec §1.1, which the weapon code may clear. Alt blocks the
    // steering while its latch is set.
    void step(const DriveInput& in, WeaponKeys& keys, const std::vector<ObjectHit>& object_hits,
              ObjectSystem* objects = nullptr);
    // What the street actors did to the cab (ObjectSystem::take_player_ops).
    void apply(const PlayerOp& op);

    // The globals the actors read (cam_pos, headings, speed, velocity, anim tick).
    CabState cab_state() const;

    // Render camera: position lags the physics by one frame when moving forward.
    Camera camera() const;
    int view_heading16() const { return view_heading_; }

    // State for the HUD
    int speed() const { return speed_; }
    int steer() const { return steer_; }
    int hull() const { return hull_; }
    int armour() const { return armour_; }
    int armour_level() const { return armour_level_; }
    void set_armour(int level, int amount) { armour_level_ = level; armour_ = amount; }
    int nitro_count() const { return nitro_count_; }
    bool nitro_active() const { return nitro_timer_ > 0; }
    int look() const { return look_dir_; }
    DoorEvent take_door_event() { DoorEvent e = door_; door_ = DoorEvent::None; return e; }
    bool drowned() const { return drowned_; }
    int knockback() const { return knockback_mag_; }  // word 0x938f8 (the drop-off needs it 0)
    // player_take_damage 0x31f88 and player_bump_start 0x31f20 from outside (the bomb in the cab)
    void damage(int d) { take_damage(d); }
    void bump(int row) { bump_start(row); }
    // Places the cab at the zone's start (player_place_zone_start 0x310dc).
    void place_zone_start(int zone);
    // enter_scity 0x2c750: at a cell, z -250, heading 0, stopped.
    void place_tunnel(int cell_x, int cell_y);

    void set_nitro_count(int n) { nitro_count_ = n; }
    void set_hull(int h) { hull_ = h; }
    // A general repair of q percent (bay_shop_select, repair category 0): hull += 4q.
    void repair(int pct) { hull_ += 4 * pct; }

    // The battery: repair-shop item 1 (frontend_spec §5, driving_spec §6.5,
    // cockpit_hud_spec §3.4). Kept in the original's units so a save maps
    // them 1:1: type = word 0x92590 (0 none, 1 dry cells, 2 alkaline,
    // 3 ni-cad), charge = word 0x92594, the HUD's flash counter = word
    // 0x88a68, the hazard counter = word 0x88c3c (a frame counter while
    // the battery is flat, otherwise the clock second of the last change).
    // Capacities are word 0x9156c + 8*type, i.e. GAME.ENC repair record
    // 2 + type (index 0: record 2, capacity 0).
    void set_battery_capacities(const std::array<int, 4>& caps) { battery_caps_ = caps; }
    int battery_type() const { return battery_type_; }
    int battery_charge() const { return battery_charge_; }
    int battery_capacity() const { return battery_caps_[static_cast<size_t>(battery_type_ & 3)]; }
    void set_battery(int type, int charge) { battery_type_ = type; battery_charge_ = charge; }
    // bay_sequence 0x10df4: entering a shop fills a fitted battery for free.
    void recharge_battery() { if (battery_type_ != 0) battery_charge_ = battery_capacity(); }
    int battery_flash_counter() const { return battery_flash_ctr_; }
    int hazard_counter() const { return hazard_ctr_; }
    void set_battery_counters(int flash, int hazard) { battery_flash_ctr_ = flash; hazard_ctr_ = hazard; }
    // reset_level_state 0x326a8: flash counter 0, hazard counter = clock_seconds.
    void reset_level_counters(int clock_seconds) { battery_flash_ctr_ = 0; hazard_ctr_ = clock_seconds; }
    // hud_draw_battery 0x2f738's test, once per frame from hud_update: true
    // when this frame's digits are white (base 160); it resets the counter.
    bool battery_hud_frame();

    // reset_player_inventory 0x3297c's cab items, carried across level loads
    // (the original keeps these globals for the whole game).
    struct Stock {
        int hull = 400, armour_level = 0, armour = 0, nitro = 0, battery_type = 1, battery_charge = 0;
    };
    Stock stock() const;
    void set_stock(const Stock& s);
    // The cab's globals a save holds (save_format_spec §1, blocks 1..14,
    // 55, 59..68, 84, 3 and 102/103), in the original's units.
    struct SaveState {
        int x8 = 0, y8 = 0;                          // dwords 0x932f4 / 0x932f0
        int cam_x = 0, cam_y = 0, cam_z = 0;         // cam_pos 0x93480
        int heading = 0, view_heading = 0;           // words 0x8ec90 / 0x9387c
        int speed = 0, speed_fx = 0;                 // word 0x9381c / dword 0x93418
        int nitro_timer = 0;                         // word 0x937d8
        int bump_step = 0, bump_row = 0;             // words 0x937ea / 0x937ec
        int knockback_mag = 0, knockback_dir = 0;    // words 0x938f8 / 0x93910
        bool airborne = false;                       // word 0x937e0
        int jump_bounces = 0, vz = 0, jump_phase = 0;  // words 0x937f0 / 0x937ee / 0x937f2
        int spin_frames = 0, spin_dir = 0;           // words 0x9380a / 0x937fc
        int water_state = 0;                         // word 0x88a6c
        Stock stock;                                 // hull 0x93920, repair items 0x92588
        int battery_flash_ctr = 0, hazard_ctr = 0;   // words 0x88a68 / 0x88c3c
    };
    SaveState save_state() const;
    // Sets the saved globals; what the save does not hold restarts (the
    // steering, the slide, the probes at the cab, looking ahead).
    void load_state(const SaveState& s);
    // player_physics_init 0x1ad00 after a load (level_start): speed_fx, drift and
    // the analog throttle are 0; the speed word keeps its value until the
    // first physics step recomputes it.
    void physics_init() { speed_fx_ = 0; steer_ = 0; }
    // player_cam_script 0x31604 writes cam.z directly (the intro camera).
    void set_cam_z(int z) { cam_z_ = z; }
    int fps_mul1() const { return fps_mul(1); }  // fps_mul_table[1] (word 0x8f792)
    // Sound effect ids raised during the last steps (drained by the scene).
    std::vector<int> take_sounds() { std::vector<int> s; s.swap(sounds_); return s; }

private:
    int fps_div(int i) const;  // fps_div_table 0x8f9a0: max(1, i*12/fps)
    int fps_mul(int i) const;  // fps_mul_table 0x8f790: max(1, i*fps/12)

    void drive_physics(const DriveInput& in, const std::vector<ObjectHit>& hits);
    void collide_prep(const std::vector<ObjectHit>& hits);
    void collide_map();
    void block_triggers();
    void bump_update();
    void terrain_effects();
    void take_damage(int d);
    void jump_start(int n);
    void collide_objects(ObjectSystem& objects);
    void hit_vehicle(ObjectSystem& objects, int slot);
    void hit_ped(ObjectSystem& objects, int slot);
    void hit_pushable(ObjectSystem& objects, int slot);
    void hit_knockback(ObjectSystem& objects, int slot);
    int side_of_cab(const GameObject& o) const;
    void spin_add(int n, int dir);
    void bump_start(int row);

    const Level& level_;

    // Position: x8/y8 in 1/8 units; cam is the (lagged) render camera.
    int x8_ = 0, y8_ = 0;
    int cam_x_ = 0, cam_y_ = 0, cam_z_ = 0;
    int heading_ = 0, view_heading_ = 0, look_dir_ = 0;

    // Speed (8.8), steering, velocity in 1/8 units per frame
    int speed_fx_ = 0, speed_ = 0, steer_ = 0;
    int vx8_ = 0, vy8_ = 0;
    int slide_dx8_ = 0, slide_dy8_ = 0;
    int knockback_mag_ = 0, knockback_dir_ = 0;
    int spin_frames_ = 0, spin_dir_ = 0;

    // Wall probes (wall_probe_prev 0x930c8)
    std::array<int, 5> probe_x_{}, probe_y_{};
    WallHit wall_hit_;

    // Height
    int eye_target_ = 0, vz_ = 0;
    bool airborne_ = false;
    int jump_phase_ = 0, jump_bounces_ = 0, jump_counter_ = 0;
    int bump_row_ = 0, bump_step_ = 0, bump_counter_ = 0;
    int water_state_ = 0;
    bool drowned_ = false;

    int hull_ = 400, armour_ = 0, armour_level_ = 0;  // reset_player_inventory: hull 400 (= 100%)
    int nitro_count_ = 0, nitro_timer_ = 0;
    int battery_type_ = 1, battery_charge_ = 0;            // words 0x92590 / 0x92594
    int battery_flash_ctr_ = 0, hazard_ctr_ = 0;           // words 0x88a68 / 0x88c3c
    std::array<int, 4> battery_caps_{};                    // word 0x9156c + 8*type
    int own_frames_ = 0;  // the clock when stepped without an object system (tests)
    void hazard_damage(int clock_seconds);
    DoorEvent door_ = DoorEvent::None;
    std::vector<int> sounds_;
};

}  // namespace q
