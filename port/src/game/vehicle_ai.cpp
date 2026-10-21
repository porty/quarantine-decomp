// Vehicle AI shared by road traffic and enemies: enemy_vehicle_think 0x17aa0
// and everything it calls (notes/actors_spec.md §4), plus vehicle_draw
// 0x18154 (§3.8). Headings are whole degrees in the compass convention
// (0 = +y, 90 = +x, larger turns left); speeds are fps_div indices.
//
// The original works on global copies of some fields (state, speed,
// lane_dir, turn sign, heading, target heading, junction phase, x, y) and
// writes them back at the end of the think; the port works on the record
// directly, which is the same thing as long as no other object writes those
// fields of the running vehicle during its think (none does).

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "game/objects.h"
#include "world/collision.h"
#include "world/fixed.h"

namespace q {
namespace {

// Junction table J 0x88cd6: s16 J[type-3][dir/90][2], -1 = no exit. Indexed
// flat, like the original, so an odd lane_dir reads the neighbouring entries.
constexpr std::array<int, 72> kJunction = {
    90, 270, 0, 180, 270, 90, 180, 0,      // 3: 4-way
    -1, -1, -1, -1, 90, -1, 0, -1,         // 4: corner E+S
    -1, -1, 0, -1, 270, -1, -1, -1,        // 5: corner W+S
    90, -1, -1, -1, -1, -1, 180, -1,       // 6: corner E+N
    270, -1, 180, -1, -1, -1, -1, -1,      // 7: corner W+N
    270, -1, 180, 0, 270, -1, -1, -1,      // 8: T W-N-S
    270, 90, 180, -1, -1, -1, 180, -1,     // 9: T E-W-N
    90, -1, -1, -1, 90, -1, 180, 0,        // 10: T E-N-S
    -1, -1, 0, -1, 270, 90, 0, -1,         // 11: T E-W-S
};

// Turn-rate table T 0x8428c: {speed below, fps_div index}.
constexpr int kTurnRate[8][2] = {{12, 6}, {16, 8}, {20, 10}, {24, 11}, {28, 12}, {32, 13}, {36, 14}, {1000, 15}};

// Ballistic table 0x8529a (vertical mode 1 with +0x3a == 1).
constexpr int kBallistic[7] = {2, 1, 0, -1, -1, -1, 99};

// fly_bob table 0x8b516.
constexpr int kBob[21] = {1, 0, 1, 1, 0, -1, 1, 0, -1, -1, -1, 0, 1, 0, 1, 1, -1, -1, 0, -1, 99};

int wrap360(int h) {
    h %= 360;
    return h < 0 ? h + 360 : h;
}

int s8(int v) { return static_cast<int8_t>(v); }

}  // namespace

const GroupRecord& ObjectSystem::group_of(const GameObject& o) const {
    size_t gi = static_cast<size_t>(std::clamp(o.group_index, 0, kEnemyGroups * 4 - 1));
    return enemy_.groups[static_cast<size_t>(std::min(city_, kEnemyLevels - 1))][gi];
}

int ObjectSystem::junction(int road, int dir, int k) const {
    int i = (road - 3) * 8 + (dir / 90) * 2 + k;
    return (i >= 0 && i < static_cast<int>(kJunction.size())) ? kJunction[static_cast<size_t>(i)] : -1;
}

// ---------------------------------------------------------------------------
// enemy_vehicle_think 0x17aa0

void ObjectSystem::vehicle_think(int slot, const CabState& cab) {
    GameObject& o = obj(slot);
    VehicleCtx& c = ctx_;
    c = VehicleCtx{};
    c.slot = slot;
    c.cab = &cab;
    c.lx = o.x % 512;
    c.ly = o.y % 512;
    c.cell_x = o.x / 512;
    c.cell_y = o.y / 512;
    c.block = block_at(o.x, o.y);  // map_lookup_actor_cell 0x266e0
    c.road = level_.road_type[static_cast<size_t>(c.block)];
    special_lane_blocks(c.block, c.kc_lanes, c.c0_lanes);  // 0x1a374
    rel_to_cab(o);                                         // 0x214c4
    c.floor = floor_height_below(level_, o.x, o.y, o.z);   // 0x41484
    c.target_z = static_cast<int16_t>(c.floor) + enemy_.vehicles[static_cast<size_t>(o.type)].hover - 25;

    const bool fly = flying_type(o);
    if (o.state != 3 && o.state != 13 && !fly) attack_mode_update(o);
    if (game_->mission_state == 0 && o.mission) o.mission = 0;  // a finished or aborted job releases its actors
    if (!fly && o.state != 3 && o.vmode != 1 && o.state != 13 && c.target_z - o.z > 20) {
        o.target_speed = 0;  // the ground fell away: fall
        o.state = 13;
        o.variant = 0;
    }
    if (c.road == 16 && o.state != 23 && !fly) {  // water: sink
        o.state = 23;
        o.fall = 0;
    }
    if (o.type == 17 && o.state != 3) turret_vehicle_aim(o);  // 0x49c40

    switch (o.state) {
        case 0: release(slot); break;
        case 2: drive_road(o); break;
        case 3: state_destroyed(o); break;
        case 5: turning(o); break;
        case 6:  // junction wait, inline at 0x17e94
            if (o.speed <= 0 && (game_->clock_seconds & 1)) {
                o.junction_phase = 1;
                pick4way(o);
                o.state = 2;
                set_target_speed(o, group_of(o).speed);
            }
            break;
        case 8: knocked(o); break;
        case 9: out_of_control(o); break;  // 0x4879c
        case 11: case 14: o.target_speed = 0; break;  // parked (14 still shoots)
        case 13: falling(o); break;
        case 16: mine_drop_state(o); break;  // 0x22440
        case 17: recover(o); break;
        case 19: back_off(o); break;
        case 22: flying(o); break;
        case 23: sinking(o); break;
        case 99:
            if (o.knock < 0xA00) vehicle_destroy(o);
            break;
        default: break;  // 1, 4, 7, 10, 12, 15, 18, 20, 21: nothing
    }
    if (o.state != 3) collide_street_objects(o);  // 0x15658
    if (!fly && o.state != 13 && o.state != 23) {
        if (o.vmode == 0) z_follow(o);
        else if (o.vmode == 1) z_ballistic(o);
        else if (o.vmode == 2) o.vmode = 0;  // enemy_hop_jolt 0x1a014: its table starts with 99, so it ends at once
    }
    knock_spin_decay(o);     // 0x15564
    velocity_and_walls(o);   // 0x15130
    hit_reaction(o);         // 0x482c8
    o.x += o.vx;
    o.y += o.vy;
    speed_controller(o);     // 0x19010
    if (--o.cooldown < 0) o.cooldown = 0;
    vehicle_despawn_check(o);  // 0x197a4
    if (o.state != 3) {
        vehicle_draw(o);
        if (o.hp <= 7 || (o.type == 11 && o.attack_mode == 3)) draw_fire(o, 2);
    }
}

void ObjectSystem::special_lane_blocks(int block, bool& kc, bool& c0) const {  // 0x1a374
    kc = c0 = false;
    if (city_ == 1) {
        kc = (block > 0x38 && block < 0x42) || block == 0x55 || block == 0x56 || block == 0x57 || block == 0x72 ||
             block == 0x73;
    } else if (city_ == 0) {
        c0 = block > 0x26 && block < 0x2d;
    }
}

// actor_rel_to_cab 0x214c4: where an actor is relative to the cab's view.
CabRelation ObjectSystem::cab_relation(const GameObject& o, const CabState& cab) const {
    CabRelation r;
    ViewPoint v = view_xform(cab.view_heading16, cab.x, cab.y, o.x, o.y);
    int lat = v.x / 32, dep = v.z / 32;
    lat = std::abs(lat);
    if (lat < 10) {
        if (dep >= 0 && dep < 64) r.side = 0;        // ahead of the cab, within 2048
        else if (dep < 0 && dep > -64) r.side = 1;   // behind
    }
    r.lat = lat;
    r.dep = std::abs(dep);
    int qp = heading_quantize4(cab.heading16), qe = heading_quantize4(static_cast<int16_t>(o.heading * 16));
    if (qp == qe) {
        r.dir = 0;  // same way
    } else {
        int opp = qp + 0xB40;
        if (opp > 0x1670) opp = qp - 0xB40;
        r.dir = opp == qe ? 1 : 2;  // head-on : crossing
    }
    return r;
}

void ObjectSystem::rel_to_cab(const GameObject& o) {
    VehicleCtx& c = ctx_;
    const CabRelation r = cab_relation(o, *c.cab);
    c.rel_fb = r.side;
    c.rel_lat = r.lat;
    c.rel_dep = r.dep;
    c.rel_dir = r.dir;
}

// ---------------------------------------------------------------------------
// Attack sub-modes (§4.6). The firing side is in enemy_weapons.cpp.

void ObjectSystem::attack_mode_update(GameObject& o) {  // 0x4690c
    switch (o.attack_mode) {
        case 0: attack_assign(o); break;
        case 1: attack_tail(o); break;  // 0x1a7dc (mission_actors.cpp)
        case 2: attack_ram(o); break;
        case 3: attack_gunner(o); break;
        case 4: front_burst(o); break;  // 0x22894
        case 5: rear_burst(o); break;   // 0x229cc
        case 6: attack_roamer(o); break;  // 0x46e48 (mission_actors.cpp)
        case 7: attack_cab(o); break;
        default: break;
    }
}

void ObjectSystem::attack_assign(GameObject& o) {  // 0x467e0
    if (o.state != 2 && o.state != 14) return;
    if (o.mission == 2) { o.attack_mode = 6; return; }
    int r = ctx_.road;
    if (!(r == 1 || r == 2 || r == 12 || r == 14 || r == 17)) return;
    switch (o.type) {
        case 1: rear_gun_trigger(o); break;  // 0x22c20
        case 2: case 4: case 14: case 15: case 18: o.attack_mode = 2; break;
        case 8: o.attack_mode = 7; break;
        default: o.attack_mode = 3; break;
    }
}

void ObjectSystem::attack_ram(GameObject& o) {  // 0x1a8ec
    const VehicleCtx& c = ctx_;
    const bool special = c.kc_lanes || c.c0_lanes;
    if (c.rel_fb == 1 && c.rel_dir == 0) set_target_speed(o, 1000);
    if (c.rel_fb == 1 && c.rel_dir == 1 && c.rel_dep > 12 && !special && in_lane(o)) u_turn(o);
    if (c.rel_fb == 0 && c.rel_dir == 1 && c.rel_dep < 50 && c.rel_dep > 10 && !special && in_lane(o)) u_turn(o);
    if (c.rel_fb == 0 && c.rel_dir == 0) {
        set_target_speed(o, 1000);
        if (c.rel_dep < 65) {
            if (c.rel_lat < 3) fire_rear(o);
        } else if (!special && in_lane(o)) {
            u_turn(o);
        }
    }
}

void ObjectSystem::attack_gunner(GameObject& o) {  // 0x2259c (fires only)
    const VehicleCtx& c = ctx_;
    if (o.cooldown != 0 || (o.state != 2 && o.state != 14)) return;
    if (((c.rel_fb == 0 && c.rel_dir == 1) || (c.rel_fb == 1 && c.rel_dir == 0)) && c.rel_dep >= 6 &&
        c.rel_dep <= 24 && c.rel_lat <= 2) {
        fire_front(o);
    } else if (c.rel_fb == 0 && c.rel_dir == 0 && c.rel_dep >= 3 && c.rel_dep <= 18 && c.rel_lat < 4) {
        fire_rear(o);
    }
}

void ObjectSystem::attack_cab(GameObject& o) {  // 0x46f28 (other cabs, type 8)
    const VehicleCtx& c = ctx_;
    bool turn;
    if (c.rel_fb == 1 && c.rel_dir == 1) turn = c.rel_dep > 2;
    else if (c.rel_fb == 1 && c.rel_dir == 0) { set_target_speed(o, 1000); return; }
    else if (c.rel_fb == 0 && c.rel_dir == 0) turn = c.rel_dep > 32;
    else return;
    if (turn && !c.kc_lanes && in_lane(o)) u_turn(o);  // 0x19a34
}


// ---------------------------------------------------------------------------
// Road following (§4.4)

void ObjectSystem::drive_road(GameObject& o) {  // 0x18dfc
    VehicleCtx& c = ctx_;
    if (o.vmode == 1 || o.mission == 2) return;
    if (o.junction_phase && c.block != o.last_block) o.junction_phase = 0;
    o.last_block = c.block;  // adjacent cells with the same block id do not reset the phase
    switch (c.road) {
        case 1: case 2:
            o.junction_phase = 0;
            o.junction_latch = 0;
            if (c.kc_lanes) {
                o.target_speed = 40;
                lane_change_kc(o);
                if (c.rel_fb == 1 && c.rel_dir == 0 && c.rel_lat < 3) lane_dodge(o);
            }
            if (c.c0_lanes) lane_change_c0(o);
            look_ahead_vehicles(o);
            lane_keep(o, fps_div(8), fps_div(6));
            straight_road_checks(o);
            horn(o);
            break;
        case 3:
            if (o.type == 1) break;  // the boss does not turn at 4-way junctions
            if (o.junction_phase == 0) junction4_decide(o);
            else if (o.junction_phase == 1) junction_execute(o);
            break;
        case 4: case 5: case 6: case 7:
            if (o.junction_phase == 0) corner_turn(o);
            break;
        case 8: case 9: case 10: case 11:
            if (o.junction_phase == 0) tjunction_decide(o);
            else if (o.junction_phase == 1) junction_execute(o);
            break;
        case 12: case 14: case 17: open_area_drive(o); break;
        case 13: case 15:  // no road: aim at the cab (no turning happens in state 2); 0x18fbd does not wrap
            o.target_heading = atan2_deg(c.cab->x - o.x, o.y - c.cab->y) + 90;
            o.turn_sign = turn_dir(o) * 4;
            break;
        default: vehicle_destroy(o); break;  // 0, 16, > 17
    }
}

// lane_keep 0x190cc: steer x (N-S) or y (E-W) towards the lane line.
void ObjectSystem::lane_keep(GameObject& o, int tol, int step) {
    const VehicleCtx& c = ctx_;
    const int lx = o.x % 512, ly = o.y % 512;
    if (c.kc_lanes) {
        if (o.lane == 0) o.lane = std::array<int, 3>{256, 368, 144}[static_cast<size_t>(rand_.next() % 3)];
    } else if (c.c0_lanes) {
        if (o.lane == 0) o.lane = std::array<int, 2>{368, 144}[static_cast<size_t>(rand_.next() & 1)];
    } else if (overtake_latch_ == 1) {
        centre_line(o, tol, step);  // the never-cleared latch quirk (§4.4.1)
    } else {
        o.lane = 0;
    }
    // Single-lane streets keep to the centre line. (The spec lists CITY 48..50 /
    // 79..81, CITY/JCITY 0x42/0x43/0x62 and WCITY 46..48; the code also applies
    // the 46..48 rule in CITY and JCITY.)
    const int b = c.block;
    if (city_ == 0 && ((b > 0x2f && b < 0x33) || (b > 0x4e && b < 0x52))) { centre_line(o, tol, step); return; }
    if ((city_ == 0 || city_ == 3) && (b == 0x62 || b == 0x42 || b == 0x43)) { centre_line(o, tol, step); return; }
    if ((city_ == 0 || city_ == 3 || city_ == 4) && b > 0x2d && b < 0x31) { centre_line(o, tol, step); return; }
    if (o.lane != 0) {
        if (c.road == 1) {
            if (lx < o.lane - tol) o.x += step;
            else if (lx > o.lane + tol) o.x -= step;
            return;
        }
        if (c.road == 2) {
            if (ly < o.lane - tol) o.y += step;
            else if (ly > o.lane + tol) o.y -= step;
            return;
        }
    }
    // Right-hand lanes, 80 units off the centre line (positions from the think's
    // entry, even if centre_line has moved the vehicle this frame).
    switch (o.lane_dir) {
        case 0:
            if (lx < 0xB0 - tol) o.x += step;
            else if (lx > 0xB0 + tol) o.x -= step;
            break;
        case 90:
            if (ly < 0x150 - tol) o.y += step;
            else if (ly > 0x150 + tol) o.y -= step;
            break;
        case 180:
            if (lx < 0x150 - tol) o.x += step;
            else if (lx > 0x150 + tol) o.x -= step;
            break;
        case 270:
            if (ly < 0xB0 - tol) o.y += step;
            else if (ly > 0xB0 + tol) o.y -= step;
            break;
        default: break;
    }
}

void ObjectSystem::centre_line(GameObject& o, int tol, int step) {  // 0x19658
    if (o.lane_dir == 0 || o.lane_dir == 180) {
        if (o.x % 512 < 0x100 - tol) o.x += step;
        if (tol + 0x100 < o.x % 512) o.x -= step;
    } else if (o.lane_dir == 90 || o.lane_dir == 270) {
        if (o.y % 512 < 0x100 - tol) o.y += step;
        if (tol + 0x100 < o.y % 512) o.y -= step;
    }
}

// look_ahead_vehicles 0x15908: the first vehicle "ahead" decides. The test is
// rotated by the PLAYER's view angle, not the vehicle's heading (original bug,
// §4.2). Free slots are not skipped: a despawned vehicle's record still counts.
void ObjectSystem::look_ahead_vehicles(GameObject& o) {
    const VehicleCtx& c = ctx_;
    for (int i = 0; i < kPoolSize; ++i) {
        int s = kPoolFirst + i;
        const GameObject& t = obj(s);
        if (t.cls != 3 || s == c.slot || t.state == 3) continue;
        ViewPoint v = view_xform(c.cab->view_heading16, o.x, o.y, t.x, t.y);
        if (!(std::abs(v.x) < 32 && v.z > 48 && v.z < 512)) continue;
        if (t.state == 8 || t.state == 14 || t.state == 17) {  // blocked by a stopped or crashed vehicle
            if (!c.kc_lanes && !c.c0_lanes && rand_.next() % 4 == 0) u_turn(o);
            return;
        }
        if (t.state != 2) return;
        if (o.cooldown == 0) fire_front(o);  // shoots the car in front
        if (o.speed > t.speed) overtake_latch_ = 1;
        return;
    }
}

// lane_clear 0x15b2c: no class-3 vehicle of pool indices 0..9 beside the vehicle.
bool ObjectSystem::lane_clear(const GameObject& o) const {
    for (int i = 0; i < 10; ++i) {
        int s = kPoolFirst + i;
        const GameObject& t = obj(s);
        if (t.cls != 3 || s == ctx_.slot || t.state == 3) continue;
        ViewPoint v = view_xform(ctx_.cab->view_heading16, o.x, o.y, t.x, t.y);
        if (std::abs(v.x) < 0x80 && v.z > -0x60 && v.z < 0x60) return false;
    }
    return true;
}

void ObjectSystem::lane_change_kc(GameObject& o) {  // 0x19834
    if (!lane_clear(o)) return;
    int ly = o.y % 512;
    if (ly < o.lane - 16 || ly > o.lane + 16) return;
    if (o.lane == 0x100) {
        if (rand_.next() % 10 == 0) o.lane = (rand_.next() & 1) ? 0x170 : 0x90;
    } else if (rand_.next() % 24 == 0) {
        if (rand_.next() % 2) o.lane = 0x100;
        else o.lane = o.lane == 0x90 ? 0x170 : 0x90;
    }
}

void ObjectSystem::lane_change_c0(GameObject& o) {  // 0x1998c
    if (!lane_clear(o)) return;
    int ly = o.y % 512;
    if (ly < o.lane - 16 || ly > o.lane + 16) return;
    if (rand_.next() % 24 == 0) o.lane = o.lane == 0x90 ? 0x170 : 0x90;
}

void ObjectSystem::lane_dodge(GameObject& o) {  // 0x1a488
    if (!lane_clear(o)) return;
    int ly = o.y % 512;
    if (ly < o.lane - 16 || ly > o.lane + 16) return;
    if (o.lane == 0x100) {
        o.lane = (rand_.next() & 1) ? 0x170 : 0x90;
    } else if (rand_.next() & 1) {
        o.lane = 0x100;
    } else {
        o.lane = o.lane == 0x90 ? 0x170 : 0x90;
    }
}

// in_lane 0x194ec: on the lane line (within 16), so a U-turn may start.
bool ObjectSystem::in_lane(const GameObject& o) const {
    const VehicleCtx& c = ctx_;
    int lx = o.x % 512, ly = o.y % 512;
    if (c.kc_lanes || c.c0_lanes) return !(ly < o.lane - 16 || ly > o.lane + 16);
    switch (o.lane_dir) {
        case 0: return lx >= 0xA0 && lx <= 0xC0;
        case 90: return ly >= 0xA0 && ly <= 0xC0;
        case 180: return lx >= 0x140 && lx <= 0x160;
        case 270: return ly >= 0x140 && ly <= 0x160;
        default: return true;  // returns -1 (true) for any other lane_dir
    }
}

void ObjectSystem::straight_road_checks(GameObject& o) {  // 0x1a228
    const VehicleCtx& c = ctx_;
    if (o.mission == 2) return;
    // (mission flag 1, the HIT CAR, calls 0x16dd4 here: an empty function)
    if (c.kc_lanes || c.c0_lanes) {
        int d;
        if (c.kc_lanes) {
            switch (c.block) {
                case 0x39: case 0x3b: case 0x3d: case 0x3f: case 0x41: case 0x55: case 0x57: case 0x73: d = 90; break;
                default: d = 270; break;
            }
        } else {
            d = (c.block == 0x27 || c.block == 0x29 || c.block == 0x2b || c.block == 0x32) ? 270 : 90;
        }
        if (d != o.lane_dir) begin_turn(o, d);
        return;
    }
    if (c.road == 1) {  // N-S
        if (o.lane_dir == 270 || o.heading == 90) begin_turn(o, (rand_.next() & 1) ? 180 : 0);  // wrong axis
        else if (!road_ahead_ok(o)) u_turn(o);
    }
    if (c.road == 2) {  // E-W
        if (o.lane_dir == 180 || o.heading == 0) begin_turn(o, (rand_.next() & 1) ? 270 : 90);
        else if (!road_ahead_ok(o)) u_turn(o);
    }
}

bool ObjectSystem::road_type_drivable(int block) const {  // 0x268d0
    if (block < 0 || block > 127) return false;
    int t = level_.road_type[static_cast<size_t>(block)];
    return t != 0 && t != 13 && t != 15 && t != 16;
}

// 0x26854(1, 0xe0): probe about 96 units ahead along lane_dir.
bool ObjectSystem::road_ahead_ok(GameObject& o) {
    set_velocity_polar(o, o.lane_dir * 16, 0xE0);
    return road_type_drivable(block_at(o.x + o.vx, o.y + o.vy));
}

void ObjectSystem::horn(GameObject& o) {  // 0x1a750
    const VehicleCtx& c = ctx_;
    if (horn_timer_ != 0) return;
    if (c.rel_dep > 0 && c.rel_dep < 5 && c.rel_lat < 2 && (c.cab->speed > 191 || o.speed > 15) &&
        ((c.rel_fb == 0 && c.rel_dir == 1) || (c.rel_fb == 1 && c.rel_dir == 0))) {
        play_sound(15);  // horn
        horn_timer_ = fps_mul(8);
    }
}

void ObjectSystem::u_turn(GameObject& o) {  // 0x16314, turns at rate 20
    int lx = o.x % 512, ly = o.y % 512;
    o.state = 5;
    switch (o.lane_dir) {
        case 180: o.target_heading = 0; o.turn_sign = lx > 0x100 ? 2 : -2; break;
        case 0: o.target_heading = 180; o.turn_sign = lx <= 0x100 ? 2 : -2; break;
        case 270: o.target_heading = 90; o.turn_sign = ly <= 0x100 ? 2 : -2; break;
        default: o.target_heading = 270; o.turn_sign = ly > 0x100 ? 2 : -2; break;
    }
}

void ObjectSystem::junction4_decide(GameObject& o) {  // 0x16770
    if (o.junction_latch != 0) return;
    if (rand_.next() % 2 == 0) {
        o.junction_phase = 1;
        int r = rand_.next() % 3;
        if (r != 2) o.target_heading = junction(3, o.lane_dir, r);
    } else {  // stop and wait (at most once per visit)
        o.target_speed = 0;
        o.state = 6;
        o.junction_latch = 60;
    }
}

void ObjectSystem::pick4way(GameObject& o) {  // 0x16844
    int r = rand_.next() % 3;
    if (r != 2) o.target_heading = junction(3, o.lane_dir, r);
    o.junction_phase = 1;
}

void ObjectSystem::tjunction_decide(GameObject& o) {  // 0x168a4
    const int t = ctx_.road;
    int a = junction(t, o.lane_dir, 0), b = junction(t, o.lane_dir, 1);
    if (a == -1 || b == -1) {
        int e = junction(t, o.lane_dir, rand_.next() % 2);
        if (e != -1) o.target_heading = e;  // else straight on
    } else {
        o.target_heading = junction(t, o.lane_dir, rand_.next() % 2);
    }
    o.junction_phase = 1;
}

void ObjectSystem::junction_execute(GameObject& o) {  // 0x162b0
    if (o.target_heading == o.lane_dir) {
        o.junction_phase = 2;  // straight on
    } else if (in_turn_window(o.target_heading, 164)) {
        o.state = 5;
        set_turn(o);
        o.junction_phase = 2;
    }
}

void ObjectSystem::corner_turn(GameObject& o) {  // traffic_junction_turn2 0x16678
    int a = junction(ctx_.road, o.lane_dir, 0);
    if (in_turn_window(a, 164)) {
        o.state = 5;
        o.target_heading = a;
        set_turn(o);
        o.junction_phase = 1;
    }
    // a == -1 (arriving from a closed side): nothing; the vehicle drives into the wall
}

// in_turn_window 0x164f0: turn once inside the band of the new lane's line
// (right turns early, left turns late).
bool ObjectSystem::in_turn_window(int t, int w) const {
    const VehicleCtx& c = ctx_;
    if (c.kc_lanes || c.c0_lanes) return true;
    switch (t) {
        case 0: return 0xB0 - w < c.lx && c.lx < w + 0xB0;
        case 90: return 0x150 - w < c.ly && c.ly < w + 0x150;
        case 180: return 0x150 - w < c.lx && c.lx < w + 0x150;
        case 270: return 0xB0 - w < c.ly && c.ly < w + 0xB0;
        default: return false;
    }
}

// turning 0x16450 (state 5)
void ObjectSystem::turning(GameObject& o) {
    if (o.speed > 8) o.speed -= 4;  // 0x190ac: brake in turns
    int rate = 20;  // U-turns etc.
    if (o.turn_sign == 1 || o.turn_sign == -1) {
        size_t k = 0;
        while (k < 7 && o.speed >= kTurnRate[k][0]) ++k;
        rate = kTurnRate[k][1];
    }
    const int step = fps_div(rate);
    if (o.turn_sign < 0) {  // 0x16a50
        int h = o.heading - step;
        if (o.target_heading < h || h - o.target_heading < -179) o.heading = h < 0 ? h + 360 : h;
        else o.heading = o.target_heading;
    } else {  // 0x16aa8
        int h = o.heading + step;
        if (h < o.target_heading || h - o.target_heading > 179) o.heading = h > 359 ? h - 360 : h;
        else o.heading = o.target_heading;
    }
    if (o.target_heading == o.heading) {
        o.lane_dir = o.heading;
        o.state = 2;
    }
}

int ObjectSystem::turn_dir(const GameObject& o) const {  // 0x16e90
    int d = std::abs(o.heading - o.target_heading);
    if (o.target_heading < o.heading) return d > 179 ? 1 : -1;
    return d < 180 ? 1 : -1;
}

void ObjectSystem::set_turn(GameObject& o) {  // 0x16ed8
    int d = o.target_heading - o.heading;
    o.turn_sign = (d < 0 ? d < -179 : d < 180) ? 1 : -1;
}

void ObjectSystem::begin_turn(GameObject& o, int t) {  // 0x16260
    o.target_heading = t;
    o.state = 5;
    set_turn(o);
}

// actor_turn_toward 0x469b8: up to fps_div[|sign|] degrees towards the target.
void ObjectSystem::turn_toward(GameObject& o, int sign) {
    int s = sign < 0 ? -1 : 1, n = std::abs(sign);
    for (int i = 0; i < fps_div(n); ++i) {
        o.heading = wrap360(o.heading + s);
        if (o.heading == o.target_heading) {
            o.lane_dir = heading_quantize4(o.heading * 16) >> 4;
            break;
        }
    }
}

void ObjectSystem::open_area_drive(GameObject& o) {  // 0x1ab08 (roads 12, 14, 17)
    if (o.heading != o.target_heading) turn_toward(o, o.turn_sign);
    if (!road_ahead_ok(o)) {
        o.target_heading = o.heading + 179;
        if (o.target_heading > 359) o.target_heading = o.heading - 181;
    } else {
        int r = o.tint != 0 ? (rand_.next() & 31) : 0;  // untinted vehicles always head for the cab
        if (r == 0) { set_goal(o, 2); return; }
        if (r < 16) return;
        o.target_heading = rand_.next();
    }
    o.turn_sign = turn_dir(o) * 4;
}

// actor_set_goal 0x46ae0 (the points are in goal_point, peds.cpp).
void ObjectSystem::set_goal(GameObject& o, int mode) {
    o.goal_mode = mode;
    int gx = 0, gy = 0;
    goal_point(o, mode, ctx_.slot, gx, gy);
    int t = atan2_deg(gx - o.x, o.y - gy) + 90;
    if (t > 359) t -= 360;
    o.target_heading = t;
    o.turn_sign = turn_dir(o) * (o.cls == 4 ? 20 : 8);
    o.goal_x = gx;
    o.goal_y = gy;
}

// ---------------------------------------------------------------------------
// Speed and motion (§4.3, §4.7)

void ObjectSystem::set_target_speed(GameObject& o, int v) {  // 0x19ea8; 1000 = cruise
    const int cruise = group_of(o).speed;
    if (v >= cruise + 16) o.target_speed = o.mission ? game_->mission_speed : cruise;  // mission vehicles: word 0xa91d2
    else o.target_speed = v;
}

void ObjectSystem::speed_controller(GameObject& o) {  // 0x19010, not fps-scaled
    const GroupRecord& g = group_of(o);
    const int t = o.target_speed;
    if (o.speed < t) {
        o.speed = t < o.speed + g.accel ? t : o.speed + g.accel;
    } else if (o.speed > t) {
        o.speed -= t < 0 ? 1 : g.decel;
        if (o.speed < t) o.speed = t;
    }
}

void ObjectSystem::set_velocity_polar(GameObject& o, int a16, int spd) {  // obj_set_velocity_polar 0x2d50c
    SinCos sc = sincos16(a16);
    int f = spd < 0 ? -fps_div(-spd) : fps_div(spd);
    o.vx = static_cast<int16_t>((sc.s * f) >> 11);
    o.vy = static_cast<int16_t>((sc.c * f) >> 11);
}

void ObjectSystem::knock_spin_decay(GameObject& o) {  // 0x15564
    if (o.knock) {
        o.knock -= fps_div(128);
        if (o.knock < 0) { o.knock = 0; o.spin = 0; }
    }
    if (o.state != 3 && o.spin != 0) {
        o.heading += o.spin;  // only the upper end wraps, as in the original
        if (o.heading > 359) o.heading -= 360;
        o.spin = s8(o.spin - 2);
        if (o.spin < 0) o.spin = 0;
    }
}

void ObjectSystem::velocity_and_walls(GameObject& o) {  // 0x15130
    set_velocity_polar(o, o.heading * 16, o.speed);
    if (o.state == 3) return;
    SinCos k = sincos16(o.knock_dir * 16);
    o.vx = static_cast<int16_t>(o.vx + static_cast<int16_t>((k.s * o.knock) >> 18));  // 0x1000 -> 32 units/frame
    o.vy = static_cast<int16_t>(o.vy + static_cast<int16_t>((o.knock * k.c) >> 18));
    if (!o.vx && !o.vy) return;
    const int m = atan2_deg(o.vy, o.vx);  // direction of motion
    SinCos sc = sincos16(m * 16);
    WallHit hit;
    if (!collide_sweep_block_walls(level_, o.x + ((sc.s * 50) >> 11), o.y + ((sc.c * 50) >> 11), -o.vx, -o.vy, o.z, hit))
        return;
    o.vx = o.vy = 0;
    const int sh = o.type == 11 ? 3 : 2;  // twice the real push (1/8 units >> 2)
    o.y += hit.push_dy8 >> sh;
    o.x += hit.push_dx8 >> sh;
    if (o.state == 99 || o.state == 9 || o.state == 13 || flying_type(o) || o.vmode == 1) {
        vehicle_destroy(o);
        return;
    }
    int d = m - hit.angle, ad = std::abs(d);
    if (ad > 180) { d = ad - 360; ad = std::abs(d); }
    if (ad < 45) {  // head-on into the wall
        if (o.speed > 32 || o.knock > 0x1800) o.hp -= 10;
        o.knock = o.speed << 5;
        o.target_speed = o.attack_mode = o.body_angle = 0;
        o.state = 8;
        o.knock_dir = o.heading + 180 > 359 ? o.heading - 180 : o.heading + 180;
        o.speed = 0;
    } else {  // glancing: bounce off along the wall (not wrapped)
        o.knock_dir = d < 0 ? hit.angle - 90 - (90 - ad) : hit.angle + 90 + (90 - ad);
        o.knock = o.speed << 5;
        o.speed = 0;
        o.attack_mode = o.target_speed = 0;
        o.state = 8;
        o.hp -= 1;
    }
}

// collide_street_objects 0x15658: the first other street object whose box
// overlaps reacts.
void ObjectSystem::collide_street_objects(GameObject& o) {
    for (int i = 0; i < kPoolSize; ++i) {
        int s = kPoolFirst + i;
        if (s == ctx_.slot) continue;
        GameObject& t = obj(s);
        if (t.state == 0 || t.radius == 0) continue;
        auto overlap = [](int a, int ra, int b, int rb) { return a - ra <= b + rb && b - rb <= a + ra; };
        if (!(overlap(o.x, o.radius, t.x, t.radius) && overlap(o.y, o.radius, t.y, t.radius) &&
              overlap(o.z, o.half_height, t.z, t.half_height)))
            continue;
        switch (t.cls) {
            case 3: vehicle_vs_vehicle(o, t); return;
            case 4: ped_hit_by_vehicle(o, t); return;
            case 0:  // a drum: a still one is pushed along the heading, a rolling one bursts
                if (t.speed == 0) {
                    play_sound(0x10);
                    t.lane_dir = o.heading * 16;  // +0x4a, a16
                    t.hp -= 2;
                    t.speed = o.speed + 8;
                    o.speed -= 12;
                    return;
                }
                t.hp = 0;
                o.hp -= 5;
                return;
            case 5:  // a spiked disc blows up and throws the car up
                t.frame = 0;
                t.size = static_cast<int16_t>(t.size << 2);
                t.state = 3;
                t.think = Think::ExplosionRelease;
                o.hp -= 5;
                set_vmode(o, 1, -8);
                return;
            case 6:
            case 10:  // a hanging or balloon bomb blows up
                t.frame = 0;
                t.state = 3;
                t.think = Think::ExplosionRelease;
                o.hp -= 5;
                return;
            default: break;  // classes 1, 2, 7, 8, 9, 99, -1: no reaction, keep looking
        }
    }
}

void ObjectSystem::vehicle_vs_vehicle(GameObject& a, GameObject& b) {  // 0x15c34
    const int sa = ctx_.slot, sb = static_cast<int>(&b - objects_.data());
    if (b.type == 12 || b.state == 13) {  // touching a blimp or a falling vehicle destroys both
        vehicle_destroy(a);
        b.state = 3;
        b.frame = b.hit_cause = 0;
        b.target_speed = b.radius = 0;
        a.spin = 3;
    }
    if (a.type == 12 || a.state == 13) {
        vehicle_destroy(a);
        a.spin = 3;
    }
    if (a.type == 11 && b.type == 11) {  // two spinners: over two hits
        vehicle_destroy(a);
        a.spin = 3;
        if (b.attack_mode == 3) {
            b.state = 3;
            b.frame = b.hit_cause = 0;
            b.target_speed = b.radius = 0;
            b.spin = 3;
        } else {
            b.attack_mode = 3;
        }
        return;
    }
    if (hitflash_[static_cast<size_t>(sa)] < 3) return;
    hitflash_[static_cast<size_t>(sa)] = 0;
    if (hitflash_[static_cast<size_t>(sb)] < 3) return;
    hitflash_[static_cast<size_t>(sb)] = 0;
    if (a.speed < 8 && b.speed < 8 && a.knock < 0x400 && b.knock < 0x400) return;

    const int ma = a.mass, mb = b.mass, msum = std::max(1, ma + mb);
    const int avx = a.vx, avy = a.vy, bvx = b.vx, bvy = b.vy;
    const int cx = (ma * avx + (2 * bvx - avx) * mb) / msum;  // new velocity of a
    const int cy = (ma * avy + (2 * bvy - avy) * mb) / msum;
    const int ox = avx + cx - bvx, oy = avy + cy - bvy;      // new velocity of b
    a.knock_dir = atan2_deg(cy, cx);
    a.knock = std::min(0x1000, static_cast<int>(std::sqrt(static_cast<double>(cx * cx + cy * cy)) * 128.0));
    b.knock_dir = atan2_deg(oy, ox);
    b.knock = std::min(0x1000, static_cast<int>(std::sqrt(static_cast<double>(ox * ox + oy * oy)) * 128.0));
    // (two dead sincos16 calls are ignored)
    a.speed = 0;
    a.target_speed = 0;
    if (a.state == 9) {
        vehicle_destroy(a);
    } else if (a.state == 99) {
        a.hp = 0;
        a.hit_cause = 1;
    } else {
        a.state = 8;
        if (!a.mission) --a.hp;
        a.attack_mode = 0;
        a.spin = s8((a.knock >> 8) + rand_.next() % 8);
    }
    b.target_speed = 0;
    b.speed = 0;
    if (b.state == 9) {
        // (mission_target_destroyed 0x20f44)
        b.mission = 0;
        b.state = 3;
        b.target_speed = b.radius = 0;
        b.spin = b.frame = b.hit_cause = 0;
    } else if (b.state == 99) {
        b.hp = 0;
        b.hit_cause = 1;
    } else {
        if (!b.mission) --b.hp;
        b.state = 8;
        a.attack_mode = 0;  // sic: the original writes a's field here
        b.spin = s8((b.knock >> 8) + rand_.next() % 8);
    }
    if (a.knock == 0) a.knock = ((rand_.next() & 7) + 4) * 128;
    if (b.knock == 0) b.knock = ((rand_.next() & 7) + 4) * 128;
}

// hit_reaction 0x482c8 (enemy_damage_check): the area weapons, the reaction
// to the last damage cause, and death (weapons_spec §4.1).
void ObjectSystem::hit_reaction(GameObject& o) {
    if (o.state == 3 || o.state == 9 || o.state == 0) return;
    enemy_area_effects(o);  // 0x1a5e8: SHOCKER wave, CAN-MAN kill zone
    if (o.hp > 0) {
        switch (o.hit_cause) {  // jump table 0x482a4
            case 0: return;
            case 1: case 6:  // guns
                if (ctx_.kc_lanes || ctx_.c0_lanes) lane_dodge(o);
                set_vmode(o, 2, 0);  // the jolt (a no-op, see z handling)
                if (o.hp == 6 || o.hp == 2) retaliate(o);  // 0x22500
                o.hit_cause = 0;
                return;
            case 2: case 8: o.hit_cause = 0; return;  // 2 flame / zone, 8 collision
            case 4:  // mine: bounced up
                set_vmode(o, 1, -5);
                o.target_heading = o.heading;
                o.turn_sign = 0;
                o.hit_cause = 0;
                return;
            case 7: vehicle_destroy(o); return;  // DEVASTATOR: destroyed even with hp left
            default:  // 3, 5, ...: spun by a missile
                o.target_speed = o.body_angle = 0;
                o.spin = 15;
                o.state = 8;
                o.knock_dir = o.heading;
                o.knock = o.speed;
                o.speed = 0;
                o.hit_cause = 0;
                return;
        }
    }
    o.hp = 0;
    const int k = o.hit_cause;
    o.hit_cause = 0;
    if (k == 4) {  // blown up into the air: flips, then blows
        vehicle_destroy(o);
        o.spin = 1;
        o.fall = -4;
        return;
    }
    if ((k == 1 || k == 6) && o.speed > 15) {  // a fatal gun hit at speed: out of control (state 9)
        o.state = 9;
        const int v = rand_.next() % 5;
        o.last_block = v;  // +0x2e: the sub-mode
        auto veer_target = [&] {
            const int t = o.heading + 45;
            o.target_heading = t > 359 ? o.heading - 315 : t;
        };
        switch (v) {
            case 0:  // skids along its heading, spinning
                o.spin = 40;
                o.target_speed = 0;
                o.knock = o.speed;
                o.speed = 0;
                o.knock_dir = o.heading;
                particle_burst5(o);
                return;
            case 1: o.vz = 30; return;  // veers for 30 frames
            case 2:  // turns 45 degrees
                veer_target();
                o.turn_sign = turn_dir(o) << 3;
                o.vz = 30;
                return;
            case 3:  // 0 and 2 combined
                o.knock = o.speed;
                o.target_speed = 0;
                veer_target();
                o.knock_dir = o.heading;
                o.speed = 0;
                o.spin = 40;
                o.turn_sign = turn_dir(o) << 3;
                o.vz = 30;
                particle_burst5(o);
                return;
            default: {  // 4: the driver is thrown out (a gag): enemy_ooc_eject_driver 0x1edb8
                particle_burst5(o);
                const int s = street_pool_alloc(0, kPoolSize);
                if (s != -1) {
                    GameObject& p = obj(s);
                    p.think = Think::Ped;
                    p.cls = 4;
                    p.type = 8;
                    p.state = 6;
                    p.radius = 0;
                    p.size = 0x180;
                    p.z = 0;
                    p.hp = 1;
                    p.x = ctx_.cab->x;  // at the cab, not the vehicle
                    p.y = ctx_.cab->y;
                    p.pause = 30;
                    p.speed = 4;
                    p.hit_cause = 0;
                    p.tint = -1;
                    const int h = ctx_.cab->heading16 >> 4;
                    p.heading = h + 180 > 359 ? h - 180 : h + 180;
                }
                return;
            }
        }
    }
    vehicle_destroy(o);
}

void ObjectSystem::set_vmode(GameObject& o, int mode, int v) {  // 0x19f64
    if (flying_type(o) || o.vmode != 0) return;
    o.vmode = mode;
    if (mode == 1) { o.vz = v; o.fall = 0; }
    else if (mode == 2) o.fall = 0;
}

void ObjectSystem::z_follow(GameObject& o) {  // 0x1a078: 1 unit per frame towards the target height
    if (o.state == 3 || o.state == 9) return;
    if (o.z > ctx_.target_z) --o.z;
    else if (o.z < ctx_.target_z) ++o.z;
}

void ObjectSystem::z_ballistic(GameObject& o) {  // 0x1a0d8
    const bool tick = ctx_.cab->anim_tick;
    if (o.fall == 1) {
        size_t i = static_cast<size_t>(std::clamp(o.vz, 0, 6));
        o.z += kBallistic[i];
        if (tick) ++o.vz;
        if (kBallistic[static_cast<size_t>(std::clamp(o.vz, 0, 6))] == 99) o.vmode = 0;
    } else {
        o.z += o.vz;
        if (o.z > ctx_.target_z) {
            o.z = ctx_.target_z;
            o.vmode = 0;
        } else if (tick && o.vz < 14) {
            o.vz += 2;
        }
    }
}

// ---------------------------------------------------------------------------
// Knocked, recover, back off, falling, sinking (§4.7)

void ObjectSystem::knocked(GameObject& o) {  // 0x19a48 (state 8)
    if (o.knock != 0 || o.spin >= 5) return;
    if (flying_type(o)) {
        o.state = 22;
        o.attack_mode = 4;
    } else {
        recover_setup(o);
        o.state = 17;
    }
}

void ObjectSystem::recover_setup(GameObject& o) {  // 0x19b6c
    const VehicleCtx& c = ctx_;
    o.spin = 0;
    if (c.road == 13 || c.road == 15) {
        o.target_heading = o.knock_dir + 90;
        if (o.target_heading > 359) o.target_heading = o.knock_dir - 270;
        o.turn_sign = turn_dir(o) << 4;
        o.target_speed = 0;
    } else {
        // Cell centre ((cell*2+1) & 0xff)*256: wrong for cells >= 128 (original quirk).
        int cxc = ((c.cell_x * 2 + 1) & 0xFF) * 256, cyc = ((c.cell_y * 2 + 1) & 0xFF) * 256;
        int t = atan2_deg(cxc - o.x, o.y - cyc) + 90;
        if (t > 359) t -= 360;
        o.target_heading = t;
        o.turn_sign = turn_dir(o) << 4;
        o.target_speed = 8;
        reverse_check(o);
    }
}

void ObjectSystem::reverse_check(GameObject& o) {  // 0x19dac: back up when facing a near edge
    const VehicleCtx& c = ctx_;
    const int h = o.heading;
    if (c.ly < 0x80 && h > 90 && h < 270) set_target_speed(o, -8);
    if (c.ly > 0x180 && (h < 91 || h > 269)) set_target_speed(o, -8);
    if (c.lx < 0x80 && h > 0 && h < 180) set_target_speed(o, -8);
    if (c.lx > 0x180 && (h < 1 || h > 179)) set_target_speed(o, -8);
}

void ObjectSystem::recover(GameObject& o) {  // 0x19ac8 (state 17)
    const VehicleCtx& c = ctx_;
    if (o.heading == o.target_heading) {
        o.lane_dir = heading_quantize4(o.heading * 16) >> 4;
        o.target_speed = 16;
        if (c.lx > 0x4C && c.lx < 0x1B4 && c.ly > 0x4C && c.ly < 0x1B4) {
            o.state = 2;
            resume_route(o);
            set_target_speed(o, 1000);
        }
    } else {
        turn_toward(o, o.turn_sign);
    }
}

void ObjectSystem::resume_route(GameObject& o) {  // 0x19ccc
    switch (ctx_.road) {
        case 1: begin_turn(o, (o.heading < 270 && o.heading > 90) ? 180 : 0); break;
        case 2: begin_turn(o, (o.heading < 180 && o.heading > 0) ? 90 : 270); break;
        case 3: case 12: case 14: case 17: junction4_decide(o); break;
        case 4: case 5: case 6: case 7: corner_turn(o); break;
        case 8: case 9: case 10: case 11: begin_turn(o, o.lane_dir); break;
        case 13: case 15:
            o.target_heading = atan2_deg(ctx_.cab->x - o.x, o.y - ctx_.cab->y) + 90;
            o.turn_sign = turn_dir(o) * 4;
            break;
        default: break;
    }
}

void ObjectSystem::back_off(GameObject& o) {  // 0x1a1c0 (state 19, after the cab rammed it)
    if (o.knock == 0 && o.spin < 5 && o.speed == o.target_speed) {
        if (rand_.next() % 2 != 0) u_turn(o);
        set_target_speed(o, 1000);
    }
}

void ObjectSystem::falling(GameObject& o) {  // 0x1abc4 (state 13)
    o.target_speed = 0;
    if (ctx_.cab->anim_tick && o.variant < fps_div(32)) o.variant += 3;
    o.z += o.variant;
    if (o.z >= ctx_.floor - 10) {
        vehicle_destroy(o);
        o.z = ctx_.floor - 10;
        o.spin = 3;
    }
}

void ObjectSystem::sinking(GameObject& o) {  // 0x1ac80 (state 23, water)
    if (ctx_.cab->anim_tick && o.fall < fps_mul(16)) ++o.fall;
    o.z += o.fall;
    if (o.z > ctx_.floor + 20) release(ctx_.slot);
}

// ---------------------------------------------------------------------------
// Flying (types 11 spinner and 12 blimp, state 22; actors_spec §4.10,
// weapons_spec §3.8, where the handler is called enemy_boss_state). The
// flight modes only change the heading, the target speed and z; the think's
// usual tail (velocity_and_walls, the speed controller) moves the flyer, and a
// wall it flies into destroys it.

// veh_state_flying 0x48e8c: PCITY and JCITY dispatch on amode (+0x64), the
// other cities bob (fly_bob).
void ObjectSystem::flying(GameObject& o) {
    if (city_ != 2 && city_ != 3) {
        fly_bob(o);
        return;
    }
    switch (o.attack_mode) {
        case 0: fly_patrol(o); break;
        case 1: fly_climb(o); break;
        case 2: fly_circle(o); break;
        case 3: fly_crash(o); break;
        case 4: fly_away(o); break;
        case 5: fly_attack(o); break;
        default: break;
    }
}

// thdg = the bearing to the cab; tsign = turn_dir * rate; turn when not on it.
void ObjectSystem::aim_at_cab(GameObject& o, int rate) {
    int t = atan2_deg(ctx_.cab->x - o.x, o.y - ctx_.cab->y) + 90;
    if (t > 359) t -= 360;
    o.target_heading = t;
    o.turn_sign = turn_dir(o) * rate;
    if (o.target_heading != o.heading) turn_toward(o, o.turn_sign);
}

void ObjectSystem::fly_height(GameObject& o, int t) {  // 0x49100
    if (o.z < t) o.z = std::min(o.z + 2, t);
    else if (o.z > t) o.z = std::max(o.z - 2, t);
}

void ObjectSystem::fly_height_tick(GameObject& o, int t) {  // 0x24be4
    if (!ctx_.cab->anim_tick) return;
    if (o.z < t) ++o.z;
    else if (o.z > t) --o.z;
}

// amode 0, 0x48ef4: the tag-48 flyer. Phase +0x34: 0 turns through the
// 16 headings of 0x8b4f6 (one per animation tick; its target speed is 0, so
// it spins on the spot) until the cab is within 40 x 32 units; 1 turns to the
// cab at fps_div[12] degrees a frame (back to 0 when it is more than 56 x 32
// away on both axes); 2 fires a plasma bolt as soon as the cooldown allows
// and returns to 0, the patrol step taken from the heading.
void ObjectSystem::fly_patrol(GameObject& o) {
    static constexpr int kPatrol[16] = {0, 25, 45, 75, 90, 115, 135, 165, 180, 205, 225, 255, 270, 295, 325, 345};
    const VehicleCtx& c = ctx_;
    switch (o.variant) {
        case 0:
            if (c.rel_lat < 40 && c.rel_dep < 40) {
                o.variant = 1;
                return;
            }
            if (c.cab->anim_tick) {
                if (++o.flyer_step > 15) o.flyer_step = 0;
                o.heading = o.target_heading = kPatrol[o.flyer_step];
            }
            return;
        case 1:
            if (c.rel_lat > 56 && c.rel_dep > 56) {
                o.variant = 0;
                return;
            }
            aim_at_cab(o, 12);
            if (std::abs(o.target_heading - o.heading) < 15) o.variant = 2;  // (not wrapped)
            return;
        case 2:
            if (o.cooldown != 0) return;
            fly_fire(o);
            o.cooldown = fps_mul(8);
            o.variant = 0;
            o.flyer_step = o.heading / 16;  // (0..22: the next step past 15 wraps to 0)
            return;
        default: return;
    }
}

// amode 1, 0x4947c: climb (to z -10, i.e. down near the ground) until the cab
// is within 32 x 32 units, then patrol. The handler switches on the amode
// copy 0x93868, which is always 1 here; its amode-0 branch (climb to -80 and
// circle over the home cell +0x3a/+0x3c or the goal's cell) and amode-2
// branch (stopped: cruise 12 along the road) are dead code. Nothing sets
// amode 1 in the shipped game either (only a loaded save can).
void ObjectSystem::fly_climb(GameObject& o) {
    fly_height(o, -10);
    if (ctx_.rel_lat < 32 && ctx_.rel_dep < 32) o.attack_mode = 0;
}

// amode 2, 0x49158: circle 1 degree a frame for +0x3c frames, then crash
// (+0x3a == 0) or fly away. SPINNER (sound 10) once when within 48 x 32
// units (flag +0x2e). Reached only from the dead branch of 0x4947c.
void ObjectSystem::fly_circle(GameObject& o) {
    if (ctx_.rel_lat < 48 && ctx_.rel_dep < 48 && o.last_block == 0) {
        play_sound(10);
        o.last_block = 1;
    }
    if (--o.vz < 0) {
        o.attack_mode = o.fall != 0 ? 4 : 3;
        return;
    }
    int h = o.heading + 1;
    if (h > 359) h = o.heading - 359;
    o.heading = o.target_heading = h;
}

// amode 3, 0x493d4: crash dive (burning: vehicle_draw_fire for type 11). The
// target speed runs down, z += 12 a frame; at 20 above the floor it blows up
// as an air burst at twice the size.
void ObjectSystem::fly_crash(GameObject& o) {
    if (o.target_speed > 0) --o.target_speed;
    o.z += 12;
    if (o.z > ctx_.floor - 20) {
        o.z = static_cast<int16_t>(ctx_.floor) - 20;
        vehicle_destroy(o);
        o.spin = 3;
        o.size = static_cast<int16_t>(o.size * 2);
    }
}

// amode 4, 0x49228: fly away: the target speed runs down, z -= 8 a frame; above
// z -400 the slot goes idle (obj_set_think_self(street_slot_idle): the spawn
// cell keeps its "spawned" bit, so a tag-48 flyer that left never returns
// while the map is loaded, unless the distance despawn below releases it in
// this same frame).
void ObjectSystem::fly_away(GameObject& o) {
    if (o.target_speed > 0) --o.target_speed;
    o.z -= 8;
    if (o.z < -400) o.think = Think::StreetIdle;
}

// amode 5, 0x49290: the periodic spinner's attack run. It sinks towards z -70
// (one unit per animation tick), heads for the cab at fps_div[4] degrees a
// frame (actor_set_goal(2), then tsign = turn_dir*4), sounds SPINNER once
// within 48 x 32 units, and fires a plasma bolt below z -100 within 32 x 32
// units, every fps_mul[8] frames. After +0x3c (200) frames it flies away.
void ObjectSystem::fly_attack(GameObject& o) {
    const VehicleCtx& c = ctx_;
    fly_height_tick(o, -70);
    set_goal(o, 2);
    o.turn_sign = turn_dir(o) * 4;
    if (o.target_heading != o.heading) turn_toward(o, o.turn_sign);
    if (c.rel_lat < 48 && c.rel_dep < 48 && o.last_block == 0) {
        play_sound(10);
        o.last_block = 1;
    }
    if (o.z > -100 && o.cooldown == 0 && c.rel_lat < 32 && c.rel_dep < 32) {
        fly_fire(o);
        o.cooldown = fps_mul(8);
    }
    if (--o.vz < 0) {
        o.variant = 0;
        o.attack_mode = 4;
    }
}

// fly_bob 0x49968 (CITY, KCITY, WCITY): bob up and down from table 0x8b516.
void ObjectSystem::fly_bob(GameObject& o) {
    o.z += kBob[static_cast<size_t>(std::clamp(o.variant, 0, 20))];
    if (ctx_.cab->anim_tick) ++o.variant;
    if (kBob[static_cast<size_t>(std::clamp(o.variant, 0, 20))] == 99) o.variant = 0;
    // (The original then subtracts 360 from a non-zero heading every tick outside
    // WCITY, drifting it negative; treated as a no-op modulo 360.)
    if (city_ == 4 && ctx_.rel_lat < 32 && ctx_.rel_dep < 32) {  // WCITY: aim at the cab
        aim_at_cab(o, 4);
        if (o.cooldown == 0) {  // boss_mortar_state 0x49968: lobbed plasma shells
            spawn_plasma_shell(o);
            o.cooldown = fps_mul(5);
        }
    }
}

// enemy_spawn_periodic 0x48a40 (spawn_dispatch, PCITY and JCITY, every 40
// animation ticks): a spinner (group 0x8b4ec[city]) 2048 units from the cab
// in one of 45 directions (cab heading + rand8*16 degrees), at z -140..-203,
// heading for the cab in attack mode 5 for 200 frames.
void ObjectSystem::spawn_periodic_flyer(const CabState& cab) {
    static constexpr int kGroup[5] = {6, 6, 5, 4, 0};  // 0x8b4ec
    const int s = street_pool_alloc(0, kPoolSize);
    if (s == -1) return;
    GameObject& o = obj(s);
    spawn_init(s, kGroup[city_], 0, 22);
    clear_motion_fields(o);
    if (city_ == 2 || city_ == 3) {
        o.z = -140 - rand_.next() % 64;
        o.target_speed = rand_.next() % 32 + 40;
        o.speed = 64;
        o.attack_mode = 5;
        o.tint = city_ == 2 ? 2 : 0;
    }
    // obj_place_polar_from_cab 0x2d99c(s, rand8()*16, 0x800): the offset is
    // in degrees and multiplied by 16 inside (sincos16 reduces the angle).
    const SinCos sc = sincos16(cab.heading16 + rand_.next() * 256);
    o.x = cab.x + ((sc.s * 0x800) >> 11);
    o.y = cab.y + ((sc.c * 0x800) >> 11);
    int h = atan2_deg(cab.x - o.x, o.y - cab.y) + 90;  // the bearing to the cab
    if (h > 359) h -= 360;
    o.heading = o.target_heading = h;
    o.vz = 200;               // +0x3c: frames of attack
    o.fall = rand_.next() % 2;  // +0x3a: crash or fly away after circling (amode 2)
}

// ---------------------------------------------------------------------------
// Destruction (§4.8, §4.9)

void ObjectSystem::vehicle_destroy(GameObject& o) {  // 0x48694
    kill_count_dec(o);  // 0x20f44
    vehicle_draw(o);
    particle_burst5(o);
    o.state = 3;
    sound_at_distance();
    o.target_speed = 0;
    o.frame = 0;
    o.hit_cause = 0;
    const int ground = static_cast<int16_t>(ctx_.floor + enemy_.vehicles[static_cast<size_t>(o.type)].hover - 25);
    if (!flying_type(o) && o.z >= ground - 10) {
        driver_bails(o);  // 0x1eb64: 1 in 4 drivers jump out
        o.spin = 0;  // wreck on the ground
    } else {
        o.spin = 3;  // in the air: plain explosion
    }
}

void ObjectSystem::enemy_destroy(int slot, const CabState& cab) {
    const VehicleCtx saved = ctx_;
    const int owner = draw_owner_;
    GameObject& o = obj(slot);
    ctx_ = VehicleCtx{};
    ctx_.slot = slot;
    ctx_.cab = &cab;
    ctx_.floor = floor_height_below(level_, o.x, o.y, o.z);
    draw_owner_ = slot;
    vehicle_destroy(o);
    ctx_ = saved;
    draw_owner_ = owner;
}

void ObjectSystem::sound_at_distance() {  // sound_play_at_distance 0x4aa8b: explo1/explo2
    play_sound(0x24 + (rand_.next() & 1));
}

void ObjectSystem::state_destroyed(GameObject& o) {  // vehicle_state_destroyed 0x3dbdc
    o.radius = 0;  // wrecks no longer collide or block spawns
    switch (static_cast<uint8_t>(o.spin)) {
        case 0:  // 0x3df08, on the ground
            if (o.frame == 0 && o.vz != 0x291) { o.vz = 0x291; sound_at_distance(); }
            if (o.frame == 12) {
                draw_wreck(o);  // final, persists until despawn
            } else {
                if (o.frame < 2) vehicle_draw(o);
                else draw_wreck(o);
                draw_single(art_.bank(ArtExplo), o.frame, o.x, o.y, o.z, (o.size & 0xFF) | (((o.size >> 8) + 1) & 0xFF) << 8, -1);
                o.frame = (o.frame + 1) & 0xFF;
            }
            o.speed = 0;
            o.knock = 0;
            break;
        case 1: wreck_flip(o); break;  // 0x3dd54, after a mine
        case 2:  // 0x3de3c
            if (o.frame == 0 && o.vz != 0x291) { o.vz = 0x291; sound_at_distance(); }
            draw_single(art_.bank(ArtExplo), o.frame, o.x, o.y, o.z, o.size, -1);
            if (ctx_.cab->anim_tick) o.frame = (o.frame + 1) & 0xFF;
            if (o.frame == 11) release(ctx_.slot);
            break;
        case 3:  // 0x3dca4, air burst
            if (o.frame > 11) { release(ctx_.slot); break; }
            if (o.frame == 0 && o.vz != 0x291) { o.vz = 0x291; sound_at_distance(); }
            draw_single(art_.bank(ArtBlammog), o.frame + 12, o.x, o.y, o.z, 0x400, -1);
            ++o.frame;
            o.speed = 0;
            o.knock = 0;
            break;
        default: break;
    }
}

// wreck_flip_update 0x3dd54: thrown up by a mine, it turns over, then blows.
void ObjectSystem::wreck_flip(GameObject& o) {
    o.z += o.fall;
    vehicle_draw(o);
    o.heading += fps_div(8);
    if (o.heading > 359) o.heading -= 360;
    if (ctx_.cab->anim_tick) ++o.fall;
    if (o.fall >= 0) {
        particle_burst5(o);  // 5 x particle_spawn
        o.frame = 0;
        o.size *= 2;
        o.think = Think::ExplosionRelease;
    }
}

void ObjectSystem::vehicle_despawn_check(GameObject& o) {  // 0x197a4
    if (o.mission != 0) return;
    if (far_from_cab(o, *ctx_.cab, o.state == 3 ? 3 : 5)) release(ctx_.slot);
}

// ---------------------------------------------------------------------------
// Drawing (§3.8)

void ObjectSystem::vehicle_draw(GameObject& o) {  // 0x18154
    const CabState& cab = *ctx_.cab;
    const int h = o.state == 16 ? o.body_angle : o.heading;
    const int phi = atan2_deg(cab.x - o.x, cab.y - o.y);  // math angle of vehicle -> camera
    int s = phi + h + 101;
    if (s > 359) s = phi + h - 259;
    if (s > 359) s -= 360;
    const int sec = (s * 2) / 45;  // 16 sectors of 22.5 degrees

    // Shadow first, on the floor below (SHAD8DK: 0..7 directional, 8 round).
    const int floor = ctx_.floor;
    const int sh = flying_type(o) ? 8 : (sec & 7);
    draw_single(art_.bank(ArtShadow), sh, o.x, o.y, floor, static_cast<int16_t>(0x200 - (floor - o.z)), -1);

    // Body: views 0..8 (0 front, 4 side, 8 rear), 9..15 mirrored.
    int k = (sec + 8) & 15;
    bool mirror = false;
    if (k > 8) { k = 16 - k; mirror = true; }
    int idx = k;
    switch (o.type) {
        case 0: case 2:
            if (o.attack_mode == 4 && k < 3) idx = 9 + k * 4 + (o.fire_step & 3);
            break;
        case 1:
            if (o.attack_mode == 4 && k < 3) idx = 9 + k * 4 + (o.fire_step & 3);
            else if (o.attack_mode == 5 && k > 3) idx = 0x15 + (k - 4) * 2 + (o.fire_step & 1);
            break;
        case 3:
            if (o.attack_mode == 4 && k < 2) idx = 9 + k * 4 + (o.fire_step & 3);
            break;
        case 4:
            if (o.attack_mode == 4 && k < 3) idx = 9 + k * 2 + (o.fire_step & 1);
            break;
        case 5:
            if (o.attack_mode == 4 && k < 2) idx = 9 + k * 2 + (o.fire_step & 1);
            break;
        default: break;
    }
    auto table = vehicle_part_table(o.type);
    if (table.empty()) return;
    idx = std::clamp(idx, 0, static_cast<int>(table.size()) - 1);
    int size = o.size, tint = s8(o.tint);
    if (o.type == 8) tint = 3;        // other cabs always use tint table 3
    if (o.type == 9) size = 0x180;    // compacts are always drawn at size 384
    draw_parts(table[static_cast<size_t>(idx)], mirror, o.x, o.y, o.z, size, tint);

    if (o.type == 17) {  // vehicle_draw_turret_t17 0x18bbc: same sectors with the turret heading
        int st = phi + o.variant + 101;
        if (st > 359) st = phi + o.variant - 259;
        if (st > 359) st -= 360;
        int kt = (((st * 2) / 45) + 8) & 15;
        bool mt = false;
        if (kt > 8) { kt = 16 - kt; mt = true; }
        draw_parts(turret_parts(kt), mt, o.x, o.y, o.z, o.size, s8(o.tint));
    }
}

void ObjectSystem::draw_for_viewer(const CabState& viewer) {
    // Vehicles are drawn again for the viewer; every other object keeps the
    // billboards its last think queued (a ped's walk view is at most one
    // frame old).
    std::vector<RenderActor> old_list;
    std::vector<int> old_slots;
    old_list.swap(draw_list_);
    old_slots.swap(draw_slot_);
    for (int s = 0; s < kSlots; ++s) {
        GameObject& o = obj(s);
        draw_owner_ = s;
        if (o.think != Think::Vehicle) {
            for (size_t i = 0; i < old_list.size(); ++i) {
                if (old_slots[i] != s || static_cast<int>(draw_list_.size()) >= kMaxDrawEntries) continue;
                draw_list_.push_back(old_list[i]);
                draw_slot_.push_back(s);
            }
            continue;
        }
        ctx_ = VehicleCtx{};
        ctx_.slot = s;
        ctx_.cab = &viewer;
        ctx_.floor = floor_height_below(level_, o.x, o.y, o.z);
        if (o.state != 3) {
            vehicle_draw(o);
            if (o.hp <= 7 || (o.type == 11 && o.attack_mode == 3)) draw_fire(o, 2);
        } else if (o.spin == 0) {
            if (o.frame < 2) vehicle_draw(o);
            else draw_wreck(o);
        }
    }
    draw_owner_ = -1;
}

void ObjectSystem::draw_wreck(GameObject& o) {  // vehicle_draw_wreck 0x3dfe4
    const int z = o.z;
    o.z = ctx_.floor - 10;
    draw_single(art_.bank(ArtExplo), 12, o.x, o.y, o.z, o.size, -1);  // EXPLO frame 12: charred wreck
    draw_fire(o, 8);
    o.z = z;
}

void ObjectSystem::draw_fire(GameObject& o, int dz) {  // vehicle_draw_fire 0x18cac
    const int slot = ctx_.slot;
    const int f = (slot & 2) ? fire_ctr_b_ : fire_ctr_a_;
    draw_parts(fire_parts(slot & 1, f), false, o.x, o.y, o.z - dz, o.size, -1);
}

}  // namespace q
