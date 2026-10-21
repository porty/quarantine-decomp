// Street objects spawned from the map tags (notes/actors_spec.md §6): the
// spiked discs, hanging chain bombs, balloon bombs, burning drums and spike
// strips of tags 1..30 (with the two- and three-object combinations), the
// invisible missile launchers of tags 51/55, and the flying drones of tags
// 50/53 with their bombs. Their contact with the cab (classes 0, 5, 6, 8, 10
// of player_collide_objects) is player_hit_street_object here and
// Player::hit_pushable; the vehicles' side is collide_street_objects
// (vehicle_ai.cpp).
//
// The record words follow the spec's offsets through the wpn:: accessors
// (+0x34 variant/timer, +0x36 phase, +0x4a heading, +0x4c speed index, ...).
// map_tag_spawn_actor has already set x/y to the cell origin, +0x6c, class
// -1, +0x34 = the tag's variant and state 1 when the init runs.

#include <algorithm>

#include "game/objects.h"
#include "game/weapons_internal.h"
#include "world/collision.h"
#include "world/fixed.h"

namespace q {

using namespace wpn;

namespace {

// lane_off 0x8614c: (dx, dy) from the cell origin; obj_place_in_lane reads
// entry v-1+2*rt, obj_place_offset3 entry v+3.
constexpr int kLaneOff[6][2] = {{256, 256}, {256, 256}, {156, 256}, {356, 256}, {256, 156}, {256, 356}};
// The spike strip's parts 0x8c544 (SPIKE frame p, dx 0, dy) by phase.
constexpr int kSpikeDy[5] = {0, -1, -6, -8, -10};
// The launcher's aim offsets 0x8c608 (s16, 4-byte stride), degrees.
constexpr int kLaunchPattern[8] = {0, 5, 0, -5, 0, 10, 0, -10};
// Tags 29/30 (0x4e9c8): the extra spike strips' phases, words 0x8c66c / 0x8c670 + 8*variant.
constexpr int kMixedPhase[2][2] = {{0, 1}, {1, 0}};  // [variant][lane 1, lane 2]

// One obj_set_velocity_polar step (0x2d50c) as a displacement: the scratch
// velocity the cab's handlers write into slot 0 and then add to the object.
void polar_step(int a16, int spd, int kfps, int& dx, int& dy) {
    const SinCos sc = sincos16(a16);
    auto div = [kfps](int i) { return i <= 0 ? 0 : std::max(1, i * 12 / kfps); };
    const int f = spd < 0 ? -div(-spd) : div(spd);
    dx = s16((sc.s * f) >> 11);
    dy = s16((sc.c * f) >> 11);
}

}  // namespace

// ---------------------------------------------------------------------------
// Placement and setups (§6.1, §6.3)

void ObjectSystem::place_in_lane(int slot, int v) {  // obj_place_in_lane 0x25700
    GameObject& o = obj(slot);
    lookup_cell(o.x, o.y);
    int rt = cur_road_;
    if (rt != 1 && rt != 2) rt = (rand_.next() & 1) + 1;  // junctions, plazas: a random orientation
    if (v == 0) {
        o.x += 256;
        o.y += 256;
        return;
    }
    const size_t i = static_cast<size_t>(std::clamp(v - 1 + 2 * rt, 0, 5));
    o.x += kLaneOff[i][0];
    o.y += kLaneOff[i][1];
}

void ObjectSystem::place_offset3(GameObject& o, int v) {  // obj_place_offset3 0x257cc
    const size_t i = static_cast<size_t>(std::clamp(v + 3, 0, 5));
    o.x += kLaneOff[i][0];
    o.y += kLaneOff[i][1];
}

void ObjectSystem::disc_setup(int slot) {  // cityobj_setup_a 0x4c784
    GameObject& o = obj(slot);
    o.think = Think::Disc;
    o.cls = 5;
    o.size = 0x100;
    o.radius = 10;
    o.half_height = 10;
    o.state = 1;
    o.hp = 1;
    o.frame = 0;
    o.z = 14;
}

void ObjectSystem::hangbomb_setup(int slot) {  // 0x4ca38
    GameObject& o = obj(slot);
    o.think = Think::HangBomb;
    o.cls = 6;
    o.size = 0x100;
    o.radius = 10;
    o.half_height = 20;
    o.state = 1;
    o.hp = 1;
    o.frame = 0;
    o.z = -24;
}

void ObjectSystem::balloon_setup(int slot) {  // 0x4cb7c (the frame is left as it was)
    GameObject& o = obj(slot);
    o.think = Think::Balloon;
    o.cls = 10;
    o.size = 0x100;
    o.radius = 10;
    o.half_height = 20;
    o.state = 1;
    o.hp = 1;
    o.z = -12;
}

void ObjectSystem::barrel_setup(int slot) {  // 0x4cf18
    GameObject& o = obj(slot);
    o.think = Think::Barrel;
    o.cls = 0;
    o.size = 0x100;
    o.z = 10;
    o.radius = 10;
    o.half_height = 10;
    o.state = 2;
    o.hp = 2;
    o.frame = 0;
    f4c(o) = 0;
}

void ObjectSystem::spikes_setup(int slot) {  // 0x4e7f4 (+0x34, the hit cooldown, is left as it was)
    GameObject& o = obj(slot);
    o.think = Think::Spikes;
    o.cls = 8;
    o.radius = 10;
    o.half_height = 10;
    o.size = 0x100;
    o.state = 1;
    o.z = 16;
    o.hp = 1000;  // never tested: spike strips cannot be destroyed
}

// The "extra" spawners (0x4eaa4 spikes, 0x4eb1c drum, 0x4eb8c disc, 0x4ebfc
// balloon, 0x4ec6c hanging bomb): a slot from pool indices 5..19 at the
// parent's position (the cell origin: the parent places itself afterwards),
// no cell link, then its own lane with its own random orientation.
void ObjectSystem::extra_spawn(int parent, Think kind, int lane, int phase) {
    const int s = street_pool_alloc(5, kPoolSize);
    if (s == -1) return;
    GameObject& e = obj(s);
    e.x = obj(parent).x;
    e.y = obj(parent).y;
    switch (kind) {
        case Think::Spikes:
            f36(e) = phase;
            spikes_setup(s);
            break;
        case Think::Barrel: barrel_setup(s); break;
        case Think::Disc: disc_setup(s); break;
        case Think::Balloon: balloon_setup(s); break;
        default: hangbomb_setup(s); break;
    }
    place_in_lane(s, lane);
}

// The map-tag inits of the street objects (table 0x85d64, §6.2). False for
// the tags this file does not own.
bool ObjectSystem::run_street_tag_init(int slot) {
    GameObject& o = obj(slot);
    const int v = f34(o);
    const int t = o.tag;
    if (t >= 1 && t <= 3) {  // cityobj_spawn_a 0x4c758
        disc_setup(slot);
        place_in_lane(slot, v);
    } else if (t >= 4 && t <= 6) {  // 0x4ceec
        barrel_setup(slot);
        place_in_lane(slot, v);
    } else if (t >= 7 && t <= 9) {  // 0x4c9f4: always the centre
        hangbomb_setup(slot);
        o.x += 0x100;
        o.y += 0x100;
    } else if (t >= 10 && t <= 12) {  // 0x4cb54
        balloon_setup(slot);
        place_offset3(o, v);
    } else if (t >= 13 && t <= 18) {  // 0x4e780: variants -1..-3 are phase B, lanes 0..2
        if (v < 0) {
            f36(o) = 1;
            f34(o) = -1 - v;
        } else {
            f36(o) = 0;
        }
        spikes_setup(slot);
        place_in_lane(slot, f34(o));
    } else if (t == 19) {  // 0x4e944
        extra_spawn(slot, Think::Disc, 2, 0);
        disc_setup(slot);
        place_in_lane(slot, 1);
    } else if (t == 20) {  // 0x4e918
        extra_spawn(slot, Think::Barrel, 2, 0);
        barrel_setup(slot);
        place_in_lane(slot, 1);
    } else if (t == 21 || t == 22) {  // 0x4e870: two strips of phase A / B
        extra_spawn(slot, Think::Spikes, 2, v);
        f36(o) = v;
        spikes_setup(slot);
        place_in_lane(slot, 1);
    } else if (t == 23) {  // 0x4e970
        extra_spawn(slot, Think::Balloon, 2, 0);
        balloon_setup(slot);
        place_in_lane(slot, 1);
    } else if (t == 24) {  // 0x4e99c
        extra_spawn(slot, Think::HangBomb, 2, 0);
        hangbomb_setup(slot);
        place_in_lane(slot, 1);
    } else if (t == 25 || t == 26) {  // 0x4ea2c: disc, spikes across the centre, disc
        extra_spawn(slot, Think::Disc, 1, 0);
        extra_spawn(slot, Think::Spikes, 0, v);
        disc_setup(slot);
        place_in_lane(slot, 2);
    } else if (t == 27 || t == 28) {  // 0x4e8bc: the full width, phase A / B
        extra_spawn(slot, Think::Spikes, 1, v);
        extra_spawn(slot, Think::Spikes, 2, v);
        f36(o) = v;
        spikes_setup(slot);
        place_in_lane(slot, 0);
    } else if (t == 29 || t == 30) {  // 0x4e9c8: spikes, a disc in the centre, spikes
        const size_t k = static_cast<size_t>(std::clamp(v, 0, 1));
        extra_spawn(slot, Think::Spikes, 1, kMixedPhase[k][0]);
        extra_spawn(slot, Think::Spikes, 2, kMixedPhase[k][1]);
        disc_setup(slot);
        place_in_lane(slot, 0);
    } else if (t == 51 || t == 55) {  // 0x4df6c: the missile launcher (class stays -1)
        o.think = Think::Launcher;
        f3a(o) = 0;
        o.radius = 0;
        o.x += 0x100;
        o.y += 0x100;
        o.z = -80;
        f34(o) = 5;
    } else if (t == 50 || t == 53) {  // 0x4edf0: the drone, along the road towards the cab
        const CabState& cab = *spawn_cab_;
        lookup_cell(o.x, o.y);  // map_lookup_actor_cell
        if (cur_road_ == 1) {
            f4a(o) = cab.y < o.y ? 180 : 0;
        } else if (cur_road_ == 2) {
            f4a(o) = cab.x < o.x ? 270 : 90;
        } else {
            int h = atan2_deg(s16(cab.x - o.x), s16(o.y - cab.y)) + 90;
            if (h > 359) h -= 360;
            f4a(o) = h;
        }
        f36(o) = f38(o) = 0;
        o.x += 0x100;
        o.y += 0x100;
        f52(o) = f4a(o);
        o.size = 0x400;
        f32(o) = v;  // 0: walking mines (tag 50), 1: bombs (tag 53)
        f34(o) = 4;
        o.z = -80 - rand_.next() % 20;
        o.radius = 16;  // shootable, but its hp is never read
        o.think = Think::Drone;
    } else {
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Thinks (§6.3)

void ObjectSystem::run_street_object(int slot, const CabState& cab) {
    switch (obj(slot).think) {
        case Think::Disc: disc_think(slot, cab); break;
        case Think::HangBomb: hangbomb_think(slot, cab); break;
        case Think::Balloon: balloon_think(slot, cab); break;
        case Think::Barrel: barrel_think(slot, cab); break;
        case Think::Spikes: spikes_think(slot, cab); break;
        case Think::Launcher: launcher_think(slot, cab); break;
        case Think::Drone: drone_think(slot, cab); break;
        case Think::DroneBomb: drone_bomb_think(slot, cab); break;
        default: break;
    }
}

void ObjectSystem::disc_think(int slot, const CabState& cab) {  // cityobj_think_a 0x4c6c8
    GameObject& o = obj(slot);
    if (far_from_cab(o, cab, 5)) { release(slot); return; }
    if (o.hp <= 0) {  // shot: explodes at its own size
        o.state = 3;
        o.think = Think::ExplosionRelease;
    }
    draw_single(art_.bank(ArtCityobj), 12, o.x, o.y, o.z, o.size, -1);
}

// 0x4c8e0. Destroyed (state 3) it plays BLAMMOG 0..11 as single sprites, one
// a frame, sliding along +0x4a (a16) at speed index +0x4c from the cab's
// shove. Shot instead, those words are stale in the original; here they are
// 0 (the record is zeroed on spawn), so it explodes in place (GUESS, §6.3).
void ObjectSystem::hangbomb_think(int slot, const CabState& cab) {
    GameObject& o = obj(slot);
    if (far_from_cab(o, cab, 5)) { release(slot); return; }
    if (o.hp <= 0) o.state = 3;
    if (o.state == 3) {
        o.radius = 0;
        move_polar(o, f4a(o), f4c(o));
        draw_single(art_.bank(ArtBlammog), s8(o.frame), o.x, o.y, o.z, o.size, -1);
        o.frame = s8(o.frame + 1);
        if (o.frame > 11) release(slot);
        return;
    }
    draw_single(art_.bank(ArtCityobj), 11, o.x, o.y, o.z, o.size, -1);
}

void ObjectSystem::balloon_think(int slot, const CabState& cab) {  // 0x4cabc
    GameObject& o = obj(slot);
    if (far_from_cab(o, cab, 5)) { release(slot); return; }
    if (o.hp <= 0) {
        o.state = 3;
        o.frame = 0;
        o.think = Think::ExplosionRelease;
    }
    draw_single(art_.bank(ArtCityobj), 13, o.x, o.y, o.z, o.size, -1);
}

// 0x4ccd4: the flames cycle on the 12 Hz tick; pushed (+0x4c != 0) it rolls
// along +0x4a (a16), slowing by one speed index a frame, and blows up when it
// meets a wall. The SHOCKER's wave pushes it at speed 180.
void ObjectSystem::barrel_think(int slot, const CabState& cab) {
    GameObject& o = obj(slot);
    if (far_from_cab(o, cab, 5)) { release(slot); return; }
    const WeaponState& w = weapons_;
    if (w.wave_active == 1 && o.x >= w.wave_x - 400 && o.x <= w.wave_x + 400 && o.y >= w.wave_y - 400 &&
        o.y <= w.wave_y + 400) {  // point_in_rect 0x43cac, inclusive
        f4c(o) = 180;
        f4a(o) = w.wave_heading;
    }
    if (cab.anim_tick && ++o.frame > 4) o.frame = 0;
    draw_single(art_.bank(ArtCityobj), o.frame + 6, o.x, o.y, o.z, o.size, -1);
    if (f4c(o) != 0) {
        set_velocity_polar(o, f4a(o), f4c(o));
        WallHit hit;
        // The sweep gets the negated velocity, and the push (1/8 units) is added as it is.
        if (collide_sweep_block_walls(level_, o.x, o.y, -o.vx, -o.vy, o.z, hit)) {
            o.x += hit.push_dx8;
            o.y += hit.push_dy8;
            o.hp = 0;
        } else {
            move_polar(o, f4a(o), f4c(o));
        }
        f4c(o) = s16(f4c(o) - 1);  // pushed backwards (a reversing car) it never stops
    }
    if (o.hp <= 0) {
        o.state = 3;
        o.think = Think::ExplosionRelease;
        o.frame = 0;
    }
}

void ObjectSystem::spikes_think(int slot, const CabState& cab) {  // 0x4e6d4
    GameObject& o = obj(slot);
    if (far_from_cab(o, cab, 5)) { release(slot); return; }
    if (f34(o)) --f34(o);
    const int p = std::clamp(spike_phase(f36(o)), 0, 4);
    draw_part(ArtSpike, p, 0, kSpikeDy[p], false, o.x, o.y, o.z, o.size);
}

void ObjectSystem::spike_phase_tick() {  // player_think 0x312e3: every frame, not fps-scaled
    int& a = spike_phase_[0];
    int& b = spike_phase_[1];
    if (game_->clock_seconds & 2) {
        if (a < 4) ++a;
        if (b > 0) --b;
    } else {
        if (b < 4) ++b;
        if (a > 0) --a;
    }
}

// 0x4dd90: every fps_mul[30] frames an accelerating missile towards the cab's
// side of the street (east or west only), with a small aim pattern.
void ObjectSystem::launcher_think(int slot, const CabState& cab) {
    GameObject& o = obj(slot);
    if (far_from_cab(o, cab, 5)) { release(slot); return; }
    if (f34(o) < 0) {
        if (const int s = obj_spawn(Think::EnemyMissile, 2)) {
            GameObject& m = obj(s);
            m.x = o.x;
            m.y = o.y;
            m.z = o.z;
            m.size = 0x200;
            m.radius = 12;
            m.half_height = 4;
            int h = (o.x < cab.x ? 90 : 270) + kLaunchPattern[static_cast<size_t>(std::clamp(f3a(o), 0, 7))];
            if (h > 359) h -= 360;
            if (h < 0) h += 360;
            f4a(m) = h;
            f4c(m) = 10;
            f34(m) = 1;  // accelerates by 4 a frame up to 32
            f3a(m) = 100;
            f52(m) = h;
            // (+0x70 and the grace +0x2a are stale in the original: 0, not homing)
        }
        f34(o) = fps_mul(30);
        if (++f3a(o) > 7) f3a(o) = 0;
    }
    --f34(o);
}

// 0x4ecdc: flies straight along +0x4a at speed index 48 (no range test),
// dropping a walking mine (tag 50) or a bomb (tag 53) every fps_mul[8] frames;
// after fps_mul[100] frames it climbs 4 and blows up, freeing its cell.
void ObjectSystem::drone_think(int slot, const CabState& cab) {
    GameObject& o = obj(slot);
    if (f36(o)) --f36(o);
    if (++f34(o) >= fps_mul(100)) {
        o.z -= 4;
        if (f34(o) > 64) {
            o.frame = 0;
            o.think = Think::ExplosionRelease;
            return;
        }
    }
    if (f36(o) == 0) {
        if (f32(o) == 0) spawn_walking_mine(o, 0);  // enemy_drop_walker 0x22fbc
        else drone_drop_bomb(slot);
        f36(o) = fps_mul(8);
    }
    emissile_draw(o, cab);
    move_polar(o, f4a(o) * 16, 48);
}

void ObjectSystem::drone_drop_bomb(int drone) {  // 0x4ef90
    const int s = obj_spawn(Think::DroneBomb, 2);
    if (!s) return;
    const GameObject& d = obj(drone);
    GameObject& b = obj(s);
    b.cls = 99;
    b.state = 1;
    b.x = d.x;
    b.y = d.y;
    f34(b) = 0;  // vz
    f3a(b) = 0;
    b.radius = b.half_height = 10;
    f38(b) = fps_mul(100);  // (never read)
    b.size = 0x138;
    b.z = d.z;
    f4c(b) = 0;
    f52(b) = (drone & 1) * 180;
}

// 0x4f07c: falls and spins; it can hit street objects, the cab or the ground.
void ObjectSystem::drone_bomb_think(int slot, const CabState& cab) {
    GameObject& o = obj(slot);
    if (f34(o) < fps_div(16)) ++f34(o);
    o.z += f34(o);
    f52(o) += fps_mul(4);
    if (f52(o) > 359) f52(o) -= 360;
    emissile_draw(o, cab);
    if (projectile_move_and_hit(slot, 2)) {  // an object or a wall
        o.frame = 0;
        o.think = Think::Explosion;
        return;
    }
    if (touches_player(o, cab)) {
        o.think = Think::Explosion;
        o.frame = 0;
        player_op(PlayerOp::Bump, 0);
        player_op(PlayerOp::Damage, enemy_.damage[static_cast<size_t>(std::clamp(city_, 0, kEnemyLevels - 1))][8]);
        return;
    }
    const int g = ground_height(o.x, o.y, o.z);
    if (o.z < g) return;
    o.z = g;
    o.frame = 0;
    o.think = Think::ExplosionB;
}

void ObjectSystem::emissile_draw(const GameObject& o, const CabState& cab) {  // missile_draw_rotated(1) 0x28bf0
    int v;
    bool mirror;
    view16(cab, o, o.heading, v, mirror);  // +0x52
    draw_part(ArtEmissile, kMissileParts[v][0], kMissileParts[v][1], kMissileParts[v][2], mirror, o.x, o.y, o.z,
              o.size);
}

// ---------------------------------------------------------------------------
// The cab's contact (player_collide_objects 0x26c48, table 0x26c1c)

StreetHit ObjectSystem::player_hit_street_object(int slot, const CabState& cab) {
    GameObject& o = obj(slot);
    StreetHit r;
    const int dmg3 = enemy_.damage[static_cast<size_t>(std::clamp(city_, 0, kEnemyLevels - 1))][3];  // word 0xa9166
    // The one-off shove of cityobj_knocked / balloon_hit: obj_set_velocity_polar
    // on the running slot (the cab's, scratch), added to the object.
    auto shove = [&] {
        int dx, dy;
        polar_step(cab.heading16, (cab.speed >> 3) + 24, kFps, dx, dy);
        o.x += dx;
        o.y += dy;
    };
    switch (o.cls) {
        case 5:  // cityobj_hit 0x4c65c
            if (o.state == 3) break;
            o.state = 3;
            o.size = s16(o.size << 2);
            o.think = Think::ExplosionRelease;
            r = {dmg3, true, 30};
            break;
        case 6:  // cityobj_knocked 0x4c800: it flies off the way the cab drives
            if (o.state == 3) break;
            f4c(o) = s16(cab.speed >> 3);
            f4a(o) = cab.aim_heading16;  // word 0x9388c
            o.z += 28;
            o.size = s16(o.size * 2);
            shove();
            o.state = 3;
            r = {dmg3, true, 0};
            break;
        case 8:  // 0x4e67c: only when the spikes are fully up, every 10 frames at most
            if (spike_phase(f36(o)) == 4 && f34(o) == 0) {
                f34(o) = 10;
                r = {4, true, 20};
            }
            break;
        case 10:  // balloon_hit 0x4cbf0
            if (o.state == 3) break;
            f4a(o) = cab.aim_heading16;
            o.size = s16(o.size * 2);
            o.z += 4;
            shove();
            o.state = 3;
            o.frame = 0;
            o.think = Think::ExplosionRelease;
            r = {dmg3, true, 0};
            break;
        default: break;
    }
    return r;
}

}  // namespace q
