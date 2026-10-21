#include "game/player.h"

#include <algorithm>
#include <cmath>

#include "world/fixed.h"

namespace q {
namespace {

// accel_table at 0x852a8, indexed by speed >> 5. The game does not bound the
// index: past entry 17 it reads the following data, which repeats
// (13228, 9, 0, 0) from entry 20. Reproduced deliberately (driving_spec §3.1).
int accel(int i) {
    static constexpr int kTable[18] = {48, 64, 96, 128, 112, 112, 96, 96, 80, 80, 64, 64, 48, 32, 32, 32, 16, 0};
    if (i < 18) return kTable[i];
    if (i < 20) return 0;
    static constexpr int kTail[4] = {13228, 9, 0, 0};
    return kTail[(i - 20) % 4];
}

// Camera bump rows at 0x88b90; index 0 unused, 99 terminates.
constexpr int kBump[5][16] = {
    {0, 8, -4, 4, -8, 10, -10, 3, -10, 5, -2, 4, -2, 2, 0, 99},
    {0, -10, 10, -8, 8, -6, 6, -4, 4, -2, 2, -1, 1, 0, 0, 99},
    {0, -6, 6, -4, 2, -6, 2, 4, -2, 2, 2, 99, 99, 99, 99, 99},
    {0, 2, -2, 1, 1, -2, 1, -1, 99, 99, 99, 99, 99, 99, 99, 99},
    {0, 5, 4, 3, 2, 1, -1, -2, -4, -5, -3, -2, 2, 99, 99, 99},
};

// Bay-door wall textures per city (0x8625c): (set, sprite, type).
struct Door { uint8_t set, sprite, type; };
const std::vector<Door>& doors(int city) {
    static const std::vector<Door> kDoors[kNumCities] = {
        {{5, 2, 1}, {5, 3, 1}, {5, 4, 4}, {5, 5, 4}, {12, 6, 3}, {12, 7, 3}},
        {{5, 2, 1}, {5, 3, 1}, {10, 6, 3}, {10, 7, 3}, {10, 9, 4}, {10, 10, 4}},
        {{2, 6, 3}, {2, 7, 3}, {3, 8, 1}, {3, 9, 1}, {3, 10, 4}, {3, 11, 4}},
        {{3, 0, 1}, {3, 1, 1}, {2, 8, 3}, {2, 9, 3}, {2, 10, 4}, {2, 11, 4}},
        {{1, 2, 1}, {1, 3, 1}, {1, 6, 3}, {1, 7, 3}, {1, 4, 4}, {1, 5, 4}},
        {},
    };
    return kDoors[city];
}

int16_t s16(int v) { return static_cast<int16_t>(v); }

int wrap_heading(int h) {
    if (h >= 0x1670) h -= 0x1680;
    if (h < 0) h += 0x1680;
    return h;
}

// "a within (lo, hi)" as written in player_collide_map: wraps when lo >= hi.
bool within(int a, int lo, int hi) { return lo < hi ? (lo < a && a < hi) : (lo < a || a < hi); }

}  // namespace

Player::Player(const Level& level) : level_(level) {}

int Player::fps_div(int i) const { return i == 0 ? 0 : std::max(1, i * 12 / kFps); }
int Player::fps_mul(int i) const { return std::max(1, i * kFps / 12); }

void Player::spawn(int x, int y, int heading16) {
    x8_ = x * 8;
    y8_ = y * 8;
    cam_x_ = x;
    cam_y_ = y;
    heading_ = view_heading_ = wrap_angle(heading16);
    speed_fx_ = speed_ = steer_ = vx8_ = vy8_ = 0;
    knockback_mag_ = spin_frames_ = 0;
    airborne_ = false;
    vz_ = 0;
    bump_step_ = 0;
    water_state_ = 0;
    drowned_ = false;
    door_ = DoorEvent::None;
    // Start on the highest floor under the cab, eye 20 units above it.
    int ground = level_.ground_z(x, y);
    cam_z_ = eye_target_ = ground - 20;
    probe_x_.fill(x);  // wall_probes_reset 0x25d10
    probe_y_.fill(y);
}

// player_place_zone_start 0x310dc (table 0x88b20: cell x, y, z; headings 0x88b74).
void Player::place_zone_start(int zone) {
    static constexpr int kStart[6][3] = {{33, 52, 0}, {135, 19, 0}, {15, 45, 0}, {40, 34, 0}, {104, 31, 0}, {3, 1, -200}};
    static constexpr int kHeading[6] = {90, 90, 90, 90, 90, 0};
    const size_t z = static_cast<size_t>(std::clamp(zone, 0, 5));
    spawn(kStart[z][0] * 512 + 256, kStart[z][1] * 512 + 256, kHeading[z] * 16);
    // (the table's z is where the cab falls from; the port starts on the floor)
}

// enter_scity 0x2c750: the cab arrives in the tunnel lift at (x*512+256,
// y*512+128), z -250, heading 0, stopped.
void Player::place_tunnel(int cell_x, int cell_y) {
    spawn(cell_x * 512 + 256, cell_y * 512 + 128, 0);
    cam_z_ = -250;
}

Camera Player::camera() const {
    return Camera{static_cast<double>(cam_x_), static_cast<double>(cam_y_), static_cast<double>(cam_z_),
                  view_heading_ / 16.0};
}

CabState Player::cab_state() const {
    CabState c;
    c.x = cam_x_;
    c.y = cam_y_;
    c.z = cam_z_;
    c.heading16 = heading_;
    c.view_heading16 = view_heading_;
    c.speed = speed_;
    c.vx8 = vx8_;
    c.vy8 = vy8_;
    c.driving = true;
    c.anim_tick = jump_counter_ == 0;
    c.look = look_dir_;
    c.fire_heading16 = wrap_heading(view_heading_ - 16 * look_dir_);
    c.aim_heading16 = wrap_heading(heading_ + 16 * look_dir_);
    return c;
}

void Player::apply(const PlayerOp& op) {
    switch (op.kind) {
        case PlayerOp::Damage: take_damage(op.a); break;
        case PlayerOp::Bump: bump_start(op.a); break;
        case PlayerOp::Jump: jump_start(op.a); break;
        case PlayerOp::Spin: spin_add(op.a, op.b); break;
    }
    // (hull < 1 -> player_state 3: DriveScene.)
}

void Player::step(const DriveInput& in, WeaponKeys& keys, const std::vector<ObjectHit>& object_hits,
                  ObjectSystem* objects) {
    if (objects) objects->weapon_cooldown_tick();  // 0x31237
    if (objects) objects->spike_phase_tick();      // 0x312e3
    if (nitro_timer_) --nitro_timer_;
    jump_counter_ = jump_counter_ == 0 ? fps_mul(1) : jump_counter_ - 1;  // divider 0x93934

    // player_apply_spin 0x32008
    if (spin_frames_) {
        heading_ = wrap_heading(heading_ + (spin_dir_ == 1 ? 16 : -16) * spin_frames_);
        --spin_frames_;
    }
    // player_apply_knockback 0x25d7c
    if (knockback_mag_) {
        SinCos sc = sincos16(knockback_dir_ * 16);
        x8_ += s16((sc.s * knockback_mag_) >> 15);
        y8_ += s16((knockback_mag_ * sc.c) >> 15);
        knockback_mag_ = std::max(0, knockback_mag_ - fps_div(128));
    }

    DriveInput d = in;
    d.alt = keys.cycle;  // key[Alt] blocks both steer keys while it is set
    drive_physics(d, object_hits);
    if (objects) objects->player_ram_objects(cab_state());  // 0x2e240: the THRASHER saw
    if (objects) collide_objects(*objects);
    block_triggers();
    bump_update();
    terrain_effects();

    // F1/F2/F3 look direction and the view heading (0x1b340)
    look_dir_ = in.look;
    view_heading_ = heading_ + 16 * look_dir_;
    if (view_heading_ > 0x1670) view_heading_ -= 0x1680;
    if (view_heading_ < 0) view_heading_ += 0x1680;

    ++own_frames_;
    hazard_damage(objects ? objects->clock_seconds() : (own_frames_ / 36) % 60);

    // game_key_commands 0x2cb64: Alt, Space and Ctrl (weapons), nitro (Tab) and jump (Z)
    if (objects) objects->game_key_commands(keys, cab_state());
    if (in.nitro && nitro_count_ > 0 && nitro_timer_ == 0) {
        nitro_timer_ = 40;
        --nitro_count_;
        speed_ = 700;
        speed_fx_ = 700 << 8;
        sounds_.push_back(0x1E);  // nitro
    }
    if (in.jump) jump_start(0x20);
}

// player_drive_physics 0x1ad98
void Player::drive_physics(const DriveInput& in, const std::vector<ObjectHit>& hits) {
    constexpr int ca = 256;  // |cos(drift)| >> 3 with drift always 0
    if (in.up) {
        int a = (ca * accel(std::max(0, speed_ >> 5))) / kFps;
        speed_fx_ += a;
        if (speed_fx_ < 0) speed_fx_ += a;  // double force while still rolling backwards
    } else if (in.down) {
        speed_fx_ += (-1000 / kFps) * 64;
        if (speed_fx_ < -100 * 256) speed_fx_ = -100 * 256;
    } else {  // coast: 1 speed unit per frame, not fps-scaled
        if (speed_fx_ < 0) { speed_fx_ += 256; if (speed_fx_ > 0) speed_fx_ = 0; }
        if (speed_fx_ > 0) { speed_fx_ -= 256; if (speed_fx_ < 0) speed_fx_ = 0; }
    }
    if (speed_fx_ < -100 * 256) speed_fx_ = -100 * 256;
    speed_ = s16(speed_fx_ >> 8);

    // Steering: rate and centring per game-second, independent of speed; + = left.
    const int r = 1000 / kFps, ctr = 1536 / kFps;
    if (!in.alt && in.left) {
        steer_ = std::min(steer_ + r, 480);
        if (steer_ < 0) { steer_ += ctr; if (steer_ > 0) steer_ = 0; }
    } else if (!in.alt && in.right) {
        steer_ = std::max(steer_ - r, -480);
        if (steer_ > 0) { steer_ -= ctr; if (steer_ < 0) steer_ = 0; }
    } else {
        if (steer_ > 0) { steer_ -= ctr; if (steer_ < 0) steer_ = 0; }
        if (steer_ < 0) { steer_ += ctr; if (steer_ > 0) steer_ = 0; }
    }

    heading_ = wrap_heading(heading_ + ((speed_ * steer_ / kFps) >> 6));
    SinCos sc = sincos16(heading_);
    vy8_ = s16((sc.c * speed_ / kFps) >> 7);
    vx8_ = s16((sc.s * speed_ / kFps) >> 7);

    collide_prep(hits);
    collide_map();
    y8_ += vy8_;
    x8_ += vx8_;
    cam_x_ = x8_ >> 3;
    cam_y_ = y8_ >> 3;
}

// player_collide_prep 0x25e30: react to the first map object in contact.
void Player::collide_prep(const std::vector<ObjectHit>& hits) {
    slide_dx8_ = slide_dy8_ = 0;
    const ObjectHit* hit = nullptr;
    for (const auto& h : hits) {
        if ((speed_ > 0 && h.view_z > 0 && h.view_z < 100) || (speed_ < 0 && h.view_z > -100 && h.view_z < 0)) {
            hit = &h;
            break;
        }
    }
    if (!hit) return;
    int page = level_.city == 2 ? hit->page : 0;
    int b = 0;
    if (page >= 0 && static_cast<size_t>(page) < level_.object_behaviour.size()) {
        const auto& line = level_.object_behaviour[static_cast<size_t>(page)];
        if (hit->sprite < static_cast<int>(line.size())) b = line[static_cast<size_t>(hit->sprite)];
    }
    SinCos sc = sincos16(heading_);
    switch (b) {
        case 4: case 5: case 6: {  // slide sideways, away from the object
            int s = s16(b == 4 ? speed_ >> 2 : b == 5 ? speed_ : speed_ * 2);
            int vx0 = hit->view_x;
            bool plus_r = (s > 0 && vx0 < 0) || (s <= 0 && vx0 > 0);
            int dx, dy;
            if (plus_r) { dx = (-((sc.c * s) / kFps)) >> 7; dy = ((sc.s * s) / kFps) >> 7; }
            else        { dx = ((sc.c * s) / kFps) >> 7;    dy = (-((sc.s * s) / kFps)) >> 7; }
            x8_ += dx;
            y8_ += dy;
            slide_dx8_ = dx;
            slide_dy8_ = dy;
            break;
        }
        case 7:  // stop dead
            speed_ = 0;
            speed_fx_ = 0;
            break;
        case 8:  // stop and bounce back at about half speed
            speed_ = s16((speed_ >> 1) - speed_);
            speed_fx_ = speed_ << 8;
            break;
        case 9:  // tree: drag, but never below 60 (it can jump up to 60)
            if (speed_fx_ > 0xA00) {
                speed_fx_ -= fps_div(200) * 50;
                if (speed_fx_ < 0x3C00) speed_fx_ = 0x3C00;
            }
            break;
        default:  // 0 none; 1-3 jumps are not implemented by the game
            break;
    }
}

// player_collide_map 0x260c8: 5 probes 120 units ahead, swept against walls.
void Player::collide_map() {
    wall_hit_ = WallHit{};
    int ex, ey;
    if (knockback_mag_) {
        SinCos sc = sincos16(knockback_dir_ * 16);
        ex = s16((sc.s * knockback_mag_) >> 15) + vx8_ + slide_dx8_;
        ey = s16((sc.c * knockback_mag_) >> 15) + vy8_ + slide_dy8_;
    } else {
        ex = vx8_ + slide_dx8_;
        ey = vy8_ + slide_dy8_;
    }
    if (ex == 0 && ey == 0) return;
    int mdir = compass_deg(ex, ey) * 16;
    const int offsets[5] = {-400, 400, -0xD0, 0xD0, 0};
    std::array<int, 5> px{}, py{};
    for (size_t i = 0; i < 5; ++i) {
        SinCos sc = sincos16(wrap_angle(mdir + offsets[i]));
        px[i] = ((sc.s * 120) >> 11) + (x8_ >> 3);
        py[i] = ((sc.c * 120) >> 11) + (y8_ >> 3);
    }
    int hit_index = -1;
    for (size_t i = 0; i < 5; ++i) {
        int dx = s16(px[i] - probe_x_[i]), dy = s16(py[i] - probe_y_[i]);
        if ((dx || dy) && collide_sweep_block_walls(level_, px[i], py[i], -dx, -dy, cam_z_, wall_hit_)) {
            hit_index = static_cast<int>(i);
            break;
        }
    }
    if (hit_index < 0) {
        probe_x_ = px;
        probe_y_ = py;
        return;
    }
    y8_ += wall_hit_.push_dy8;
    x8_ += wall_hit_.push_dx8;
    knockback_mag_ = 0;
    int md = mdir >> 4, lo = md - 45, hi = md + 45;
    if (lo < 0) lo += 360;
    if (hi > 359) hi -= 360;
    if (within(wall_hit_.angle, lo, hi)) {  // head-on
        if (speed_ > 48) take_damage(speed_ >> 7);
        sounds_.push_back(0x10);  // impact
        vx8_ = vy8_ = 0;
        speed_ = s16(-(speed_ >> 2));
        speed_fx_ = speed_ << 8;
    } else {  // glancing: turn 5 degrees (probe 0 left, every other probe right: original quirk)
        heading_ = wrap_heading(heading_ + (hit_index == 0 ? 0x50 : -0x50));
    }
}

// player_block_triggers 0x316c0: lifts, water, eye height, gravity, jumps.
void Player::block_triggers() {
    MapCell cell = level_.map.at(cam_x_ >> 9, cam_y_ >> 9);
    int block = cell.block();
    int road = level_.road_type[static_cast<size_t>(block)];

    if (water_state_ >= 1) {  // sinking after landing in water (COLLDAT 16)
        int g = lowest_ground(level_, cam_x_, cam_y_) - 20;
        if (g < cam_z_) { water_state_ = 2; speed_fx_ = 0; }
        cam_z_ += 2;
        if (g + 50 < cam_z_) drowned_ = true;
        return;
    }

    // Lifts: JCITY blocks 0x67/0x70, PCITY block 0x29; 2 units per frame.
    bool lift = (level_.city == 3 && (block == 0x67 || block == 0x70)) || (level_.city == 2 && block == 0x29);
    int mx = cam_x_ % 512, my = cam_y_ % 512;
    if (lift && mx >= 8 && mx <= 0x1F8 && my >= 8 && my <= 0x1F8) {
        int top = (level_.city == 3 && block == 0x67) ? -92 : -200;
        if (cam_z_ <= top) return;
        cam_z_ -= 2;
        if (cam_z_ < top) cam_z_ = top + 10;
        return;
    }

    // Eye target: highest floor (not above the eye) under 4 corners and the centre.
    const int corners[4] = {heading_ - 400, heading_ + 400, heading_ + 0x9B0, heading_ + 0xCD0};
    int t = 0;
    for (int k = 0; k < 4; ++k) {
        SinCos sc = sincos16(wrap_angle(corners[k]));
        int h = floor_height_below(level_, cam_x_ + ((sc.s * 100) >> 11), cam_y_ + ((sc.c * 100) >> 11), cam_z_) - 20;
        if (h < eye_target_ - 20) h = eye_target_;
        t = k == 0 ? h : std::min(t, h);
    }
    int hc = floor_height_below(level_, cam_x_, cam_y_, cam_z_) - 20;
    if (hc < t) t = hc;
    eye_target_ = t;

    if (airborne_ && jump_phase_ < 0) {  // head bump on a roof while rising
        int r = roof_height_above(level_, cam_x_, cam_y_, cam_z_);
        if (r && cam_z_ - r < 50) { vz_ = 0; jump_phase_ = 1; }
    }

    auto landed_check = [&] {
        if (road == 16 && water_state_ == 0) water_state_ = 1;
    };
    if (!airborne_) {
        if (eye_target_ > cam_z_ && water_state_ != 2) {
            vz_ += fps_div(160);  // gravity
        } else {
            vz_ = 0;
            cam_z_ = eye_target_;  // snap up (steps, landing)
            landed_check();
        }
        cam_z_ += vz_ >> 6;
        if (cam_z_ > eye_target_) {
            cam_z_ = eye_target_;
            vz_ = 0;
            landed_check();
        }
    } else if (jump_phase_ < 0) {  // rising
        cam_z_ -= vz_ >> 6;
        if (jump_counter_ == 0) vz_ -= 192;
        if (vz_ < 0) { vz_ = 0; jump_phase_ = 1; }
    } else {  // falling
        cam_z_ += vz_ >> 6;
        if (vz_ < 0x300) vz_ += 192;
        if (cam_z_ >= eye_target_) {
            if (--jump_bounces_ <= 0) {
                cam_z_ = eye_target_;
                airborne_ = false;
            } else {
                if (bump_step_ == 0) { bump_row_ = 4; bump_step_ = 1; }
                airborne_ = false;
                cam_z_ = eye_target_;
                jump_phase_ = -1;
                vz_ = jump_bounces_ * 2;
            }
        }
    }
}

// player_bump_update 0x31eac
void Player::bump_update() {
    if (!bump_step_) return;
    cam_z_ += kBump[bump_row_][bump_step_];
    if (--bump_counter_ < 0) {
        if (bump_step_ + 1 >= 16 || kBump[bump_row_][bump_step_ + 1] == 99) {
            bump_step_ = 0;
        } else {
            ++bump_step_;
            bump_counter_ = fps_div(1);
        }
    }
}

// player_hazard_damage 0x32114 (driving_spec §6.5): on COLLDAT types 14/15
// the battery drains one unit per clock second; when it is flat the cab
// takes 1 damage every fps_mul(4)+1 frames. Elsewhere a fitted battery
// recharges one unit per clock second (two on block 0x71) up to its
// capacity. Sound 0x27 with every drain and every damage.
void Player::hazard_damage(int clock_seconds) {
    const int block = level_.map.at(cam_x_ >> 9, cam_y_ >> 9).block();  // cur_block_id 0x937b0
    const int road = level_.road_type[static_cast<size_t>(block)];      // cur_road_type 0x937be
    if (road != 14 && road != 15) {
        battery_flash_ctr_ = 0;
        if (battery_type_ == 0) return;
        const int cap = battery_capacity();
        if (battery_charge_ >= cap || hazard_ctr_ == clock_seconds) return;
        hazard_ctr_ = clock_seconds;
        battery_charge_ += block == 0x71 ? 2 : 1;
        if (battery_charge_ > cap) battery_charge_ = cap;
        return;
    }
    battery_flash_ctr_ = s16(battery_flash_ctr_ + 1);
    if (battery_charge_ == 0) {
        hazard_ctr_ = s16(hazard_ctr_ + 1);
        if (hazard_ctr_ <= fps_mul(4)) return;
        take_damage(1);
        hazard_ctr_ = 0;  // (= the charge, which is 0)
    } else {
        if (hazard_ctr_ == clock_seconds) return;
        hazard_ctr_ = clock_seconds;
        if (--battery_charge_ == 0) hazard_ctr_ = 0;
    }
    sounds_.push_back(0x27);
}

bool Player::battery_hud_frame() {
    if (battery_flash_ctr_ != 0 && fps_mul(1) < battery_flash_ctr_) {
        battery_flash_ctr_ = 0;
        return true;
    }
    return false;
}

Player::SaveState Player::save_state() const {
    SaveState s;
    s.x8 = x8_;
    s.y8 = y8_;
    s.cam_x = cam_x_;
    s.cam_y = cam_y_;
    s.cam_z = cam_z_;
    s.heading = heading_;
    s.view_heading = view_heading_;
    s.speed = speed_;
    s.speed_fx = speed_fx_;
    s.nitro_timer = nitro_timer_;
    s.bump_step = bump_step_;
    s.bump_row = bump_row_;
    s.knockback_mag = knockback_mag_;
    s.knockback_dir = knockback_dir_;
    s.airborne = airborne_;
    s.jump_bounces = jump_bounces_;
    s.vz = vz_;
    s.jump_phase = jump_phase_;
    s.spin_frames = spin_frames_;
    s.spin_dir = spin_dir_;
    s.water_state = water_state_;
    s.stock = stock();
    s.battery_flash_ctr = battery_flash_ctr_;
    s.hazard_ctr = hazard_ctr_;
    return s;
}

void Player::load_state(const SaveState& s) {
    x8_ = s.x8;
    y8_ = s.y8;
    cam_x_ = s.cam_x;
    cam_y_ = s.cam_y;
    cam_z_ = eye_target_ = s.cam_z;
    heading_ = s.heading;
    view_heading_ = s.view_heading;
    speed_ = s.speed;
    speed_fx_ = s.speed_fx;
    nitro_timer_ = s.nitro_timer;
    bump_step_ = s.bump_step;
    bump_row_ = s.bump_row;
    knockback_mag_ = s.knockback_mag;
    knockback_dir_ = s.knockback_dir;
    airborne_ = s.airborne;
    jump_bounces_ = s.jump_bounces;
    vz_ = s.vz;
    jump_phase_ = s.jump_phase;
    spin_frames_ = s.spin_frames;
    spin_dir_ = s.spin_dir;
    water_state_ = s.water_state;
    set_stock(s.stock);
    battery_flash_ctr_ = s.battery_flash_ctr;
    hazard_ctr_ = s.hazard_ctr;
    // Not in the save: reset_level_state / level_start values.
    steer_ = vx8_ = vy8_ = slide_dx8_ = slide_dy8_ = 0;
    look_dir_ = 0;
    jump_counter_ = bump_counter_ = 0;
    drowned_ = false;
    door_ = DoorEvent::None;
    probe_x_.fill(cam_x_);  // wall_probes_reset 0x25d10
    probe_y_.fill(cam_y_);
    wall_hit_ = WallHit{};
}

Player::Stock Player::stock() const {
    return {hull_, armour_level_, armour_, nitro_count_, battery_type_, battery_charge_};
}

void Player::set_stock(const Stock& s) {
    hull_ = s.hull;
    armour_level_ = s.armour_level;
    armour_ = s.armour;
    nitro_count_ = s.nitro;
    battery_type_ = s.battery_type;
    battery_charge_ = s.battery_charge;
}

// player_terrain_effects 0x26514: camera lag and bay doors.
void Player::terrain_effects() {
    if (speed_ < 0) return;
    cam_x_ -= vx8_ >> 3;
    cam_y_ -= vy8_ >> 3;
    if (!wall_hit_.recorded) return;
    int hd = heading_ >> 4, lo = hd - 30, hi = hd + 30;
    if (lo < 0) lo += 360;
    if (hi > 359) hi -= 360;
    for (const Door& d : doors(level_.city)) {
        if (d.set != wall_hit_.style.set || d.sprite != wall_hit_.style.sprite || !within(wall_hit_.angle, lo, hi)) continue;
        wall_hit_ = WallHit{};
        speed_ = speed_fx_ = 0;
        door_ = d.type == 3   ? DoorEvent::WeaponKing
                : d.type == 4 ? DoorEvent::ExitTerminal
                : d.type >= 10 ? DoorEvent::Teleport
                               : DoorEvent::Repair;
        return;
    }
}

// player_take_damage 0x31f88
void Player::take_damage(int d) {
    if (armour_) {
        armour_ -= d;
        static constexpr int kShift[4] = {0, 1, 2, 3};
        d >>= kShift[std::clamp(armour_level_, 0, 3)];
        if (d < 0) d = 0;
        if (armour_ <= 0) armour_ = armour_level_ = 0;
    }
    hull_ = std::max(0, hull_ - d);
}

// player_collide_objects 0x26c48 (driving_spec §4.5): the first street-pool
// object whose box overlaps the cab's 64x64x20 box and whose class has a
// handler (0, 3..8, 10) reacts; the others are passed over.
void Player::collide_objects(ObjectSystem& objects) {
    for (int i = 0; i < ObjectSystem::kPoolSize; ++i) {
        const int s = ObjectSystem::kPoolFirst + i;
        const GameObject& o = objects.obj(s);
        if (o.state == 0 || o.radius == 0) continue;
        if (!ObjectSystem::overlaps_cab(o, cam_x_, cam_y_, cam_z_)) continue;
        switch (o.cls) {
            case 3: hit_vehicle(objects, s); break;
            case 4: hit_ped(objects, s); break;
            case 0: hit_pushable(objects, s); break;  // player_hit_pushable 0x4dcc4
            case 7: objects.player_hit_toilet(s, cab_state()); break;  // 0x4e618
            case 5: case 6: case 8: case 10: {  // 0x4c65c, 0x4c800, 0x4e67c, 0x4cbf0
                const StreetHit r = objects.player_hit_street_object(s, cab_state());
                if (r.damage) take_damage(r.damage);
                if (r.bump) bump_start(0);
                if (r.jump) jump_start(r.jump);
                break;
            }
            default: continue;  // classes 1, 2, 9, 99 and -1: the table goes on to the next slot (0x26d23)
        }
        return;
    }
}

// player_hit_pushable 0x4dcc4 (class 0, the burning drum): a still drum is
// sent rolling along the cab's heading and the cab loses half its speed; a
// rolling one bursts against the cab.
void Player::hit_pushable(ObjectSystem& objects, int slot) {
    GameObject& o = objects.obj(slot);
    if (o.speed != 0) {  // +0x4c
        o.hp = 0;
        take_damage(12);
        bump_update();  // player_bump_update(1): the argument is ignored
        return;
    }
    if (side_of_cab(o) == 1) sounds_.push_back(0x10);  // only when it is ahead
    o.lane_dir = heading_;              // +0x4a = word 0x8ec90 (a16)
    o.speed = s16((speed_ >> 2) + 16);  // +0x4c
    speed_ = s16(speed_ - (speed_ >> 1));  // (the analog throttle, 0 here, is cleared too)
    vx8_ = vy8_ = 0;
    speed_fx_ = speed_ << 8;  // from the halved speed (the disassembly re-reads the word)
}

// enemy_side_of_player 0x15070: 1 ahead (within 45 degrees), 2 left, 0 behind, 3 right.
int Player::side_of_cab(const GameObject& o) const {
    int dx = s16(o.x - cam_x_ + vx8_), dy = s16(o.y - cam_y_ + vy8_);
    int a = atan2_deg(dy, dx) - (heading_ >> 4);
    if (a < 0) a += 360;
    if (a > 360) a -= 360;
    if (a >= 315 || a <= 45) return 1;
    if (a <= 135) return 2;
    if (a <= 225) return 0;
    return 3;
}

// player_hit_vehicle 0x14a6c: momentum exchange between the cab (mass 10) and
// a vehicle, then knockback, spin and damage by where the vehicle is.
void Player::hit_vehicle(ObjectSystem& objects, int slot) {
    GameObject& e = objects.obj(slot);
    const int m = e.mass;
    if (e.state == 9) {  // out of control: finish it off
        bump_start(0);
        e.mission = 0;  // mission_target_destroyed 0x20f44
        e.state = 3;
        e.frame = 0;
        return;
    }
    if (e.state == 3) return;
    if (objects.weapons().backstabber_armed == 1 && side_of_cab(e) == 1) {  // BACKSTABBER: no momentum exchange
        objects.backstabber_fire(slot, cab_state());
        bump_start(0);
        return;
    }

    // A 16-bit "+0x400 on the high byte" after the square roots (x87 fsqrt, truncated).
    auto add_hi4 = [](int v) { return s16((v & 0xFF) | ((((v >> 8) + 4) & 0xFF) << 8)); };
    const int px = vx8_ * 32, py = vy8_ * 32;
    const int cx = (10 * px + m * (e.vx * 512 - px)) / (10 + m);
    const int cy = (10 * py + m * (e.vy * 512 - py)) / (10 + m);
    const int ex = px + cx - e.vx * 256, ey = py + cy - e.vy * 256;
    e.knock_dir = atan2_deg(ey, ex);
    e.knock = add_hi4(static_cast<int>(std::sqrt(static_cast<double>(ex * ex + ey * ey)))) >> 1;
    knockback_dir_ = atan2_deg(cy, cx);
    knockback_mag_ = add_hi4(static_cast<int>(std::sqrt(static_cast<double>(cx * cx + cy * cy)))) >> 1;

    const int side = side_of_cab(e);
    const int qe = heading_quantize4(s16(e.heading << 4)), qp = heading_quantize4(heading_);
    if (speed_ > 192 || knockback_mag_ > 192 || e.speed > 16 || e.knock > 16) sounds_.push_back(0x10);  // impact
    const int dmg = std::min(speed_ >> 6, 5);  // damage to the vehicle (negative when reversing, as in the original)

    if (side == 1) {  // ahead
        if (e.speed == 0) {  // parked
            e.attack_mode = e.target_speed = e.body_angle = 0;
            e.hp -= dmg;
            e.state = 8;
            e.spin = static_cast<int8_t>(speed_ >> 3);
            speed_ = 0;
            speed_fx_ = 0;
            e.hit_cause = 8;
            return;
        }
        if (qe == qp) {  // rear-ending it
            speed_ = s16(knockback_mag_ >> 4);
            knockback_mag_ = 0;
            e.speed += 2;
            speed_fx_ = speed_ << 8;
            return;
        }
        int opp = qe + 0xB40;
        if (opp > 0x1670) opp -= 0x1680;
        if (opp == qp) {  // head-on
            if (m >= 15 && e.speed > 4) objects.windscreen_splat_spawn(0, 0);  // 0x2cff0: a crack
            speed_ = 0;
            e.speed = 0;
            e.target_speed = 0;
            e.hit_cause = 8;
            e.hp -= dmg;
            speed_fx_ = 0;
            e.state = 19;
            spin_add(objects.rand8().next() % 4 + 2, 1);
            return;
        }
        e.hit_cause = 8;  // crossing
        e.attack_mode = e.body_angle = 0;
        e.hp -= dmg;
        e.spin = static_cast<int8_t>(speed_ >> 3);
        speed_ = 0;
        e.target_speed = 0;
        speed_fx_ = 0;
        e.state = 8;
        return;
    }
    if (side == 0) {  // behind: the cab is shunted
        if (e.speed > 16) spin_add(objects.rand8().next() % 4 + 4, 1);
        speed_ = s16(speed_ + e.speed * 8);
        e.target_speed = -12;
        e.state = 19;
        speed_fx_ = speed_ << 8;
        e.speed = 0;
        return;
    }
    // side (2 left, 3 right)
    if (e.speed > 8) objects.windscreen_splat_spawn(0, 0);  // 0x2cff0: a crack
    if (e.speed > 12) spin_add(e.speed >> 2, side == 2 ? -1 : 1);
    const int d = (m / 10) * (e.speed >> 2);
    if (d > 0) take_damage(s16(d));
    e.speed = 0;
    speed_ = 0;
    e.target_speed = -12;
    e.state = 19;
    speed_fx_ = 0;
}

// player_hit_ped 0x1dcd4: the ped's side is in ObjectSystem. The cab bumps;
// only the derived speed word halves (speed_fx is untouched, so the cab does
// not slow down beyond this frame).
void Player::hit_ped(ObjectSystem& objects, int slot) {
    const PedHitResult r = objects.player_hit_ped(slot, cab_state());
    if (r.knockback) { hit_knockback(objects, slot); return; }
    for (int i = 0; i < r.splats; ++i) objects.windscreen_splat_spawn(1, -1);
    if (!r.hit) return;
    bump_start(0);
    speed_ = s16(speed_) >> 1;
}

// player_hit_knockback 0x142c8: the hover boss pushes the cab away (mass
// +0x68 against the cab's 10) and stops it; an armed BACKSTABBER facing it
// blows it up instead.
void Player::hit_knockback(ObjectSystem& objects, int slot) {
    GameObject& o = objects.obj(slot);
    if (objects.weapons().backstabber_armed == 1 && side_of_cab(o) == 1) {
        objects.backstabber_launch();
        bump_start(0);
        o.hp = 0;
    }
    const int m = o.mass, px = vx8_ >> 3, py = vy8_ >> 3;
    const int a = ((o.vx * 2 - px) * m + px * 10) / (m + 10);
    const int b = ((o.vy * 2 - py) * m + py * 10) / (m + 10);
    knockback_dir_ = atan2_deg(s16(b), s16(a));
    knockback_mag_ = static_cast<int>(std::sqrt(static_cast<double>(a * a + b * b)));
    speed_fx_ = 0;
    speed_ = 0;
    o.target_speed = 0;
}

// player_spin_add 0x32068
void Player::spin_add(int n, int dir) {
    if (spin_frames_ <= n) spin_dir_ = dir;
    spin_frames_ += n;
}

// player_bump_start 0x31f20
void Player::bump_start(int row) {
    if (bump_step_ != 0) return;
    bump_step_ = 1;
    bump_row_ = row;
}

// player_jump_start 0x31f44
void Player::jump_start(int n) {
    if (airborne_) return;
    vz_ = n << 4;
    airborne_ = true;
    jump_phase_ = -1;
    jump_bounces_ = (n << 4) >> 3;
}

}  // namespace q
