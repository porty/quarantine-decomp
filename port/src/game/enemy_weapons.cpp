// The enemies' weapons and what they do to the cab (notes/weapons_spec.md
// §3, §4.1): vehicle fire decisions and bursts, tracers, fireballs, homing
// and straight missiles, dropped and walking mines, the rear mine-drop spin,
// the turret vehicle, the WCITY flyer's plasma shells, the peds' tracers and
// molotovs, the trigger-zone turrets and missile guns, the area weapons'
// effect on vehicles and the out-of-control deaths.
//
// Damage to the player goes through the per-level table 0xa9160 (ENEMY.ENC,
// EnemyTables::damage, whose indices already carry the spec's dword>>16
// correction) as PlayerOps the scene applies after obj_run_all.

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "game/objects.h"
#include "game/weapons_internal.h"
#include "world/collision.h"
#include "world/fixed.h"

namespace q {

using namespace wpn;

namespace {

// enemy_front_gun_burst 0x22894: fire pattern 0x85b60 (99 = none, 999 = end).
constexpr int kFrontBurst[9] = {99, 99, 0, 99, 99, 99, 0, 99, 999};
// Gun mounts 0x85b74 [type*2 + (step & 1)]: absolute angle, distance, dz.
// Types >= 6 read past the table into unrelated data; the port uses type 0's.
constexpr int kMount[12][3] = {{20, 20, 0},  {-20, 20, 0}, {20, 25, 0}, {-20, 25, 0}, {20, 10, 0}, {-20, 10, 0},
                               {-20, 20, 0}, {20, 0, 0},   {0, 10, 0},  {0, 1, 0},    {-20, 20, 0}, {20, 20, 0}};
// enemy_rear_gun_burst 0x229cc: pattern 0x85c34 (stride 4): shots at steps 0, 5 and 10, end at 11.
constexpr int kRearBurst[12] = {0, 99, 99, 99, 99, 2, 99, 99, 99, 99, 0, 999};

// Trigger-zone blocks per city (0x860e8): kinds 0..4 turrets, 5..9 missile guns; 999 = none.
constexpr int kTrigBlocks[5][10] = {
    {29, 30, 31, 32, 999, 20, 21, 22, 23, 999},     {102, 103, 104, 105, 999, 20, 21, 22, 23, 123},
    {20, 21, 22, 23, 999, 999, 999, 999, 999, 999}, {29, 30, 31, 32, 999, 20, 21, 22, 23, 999},
    {29, 30, 31, 32, 999, 20, 21, 22, 23, 999},
};
// Turret sweep 0x8c580 [facing/90][step] (x 23 degrees; 99 ends a sweep).
constexpr int kSweep[4][17] = {
    {1, 2, 3, 4, 3, 2, 1, 0, 15, 14, 13, 12, 13, 14, 15, 0, 99},
    {3, 2, 1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 7, 6, 5, 4, 99},
    {9, 10, 11, 12, 11, 10, 9, 8, 7, 6, 5, 4, 5, 6, 7, 8, 99},
    {13, 14, 15, 0, 15, 14, 13, 12, 11, 10, 9, 8, 9, 10, 11, 12, 99},
};
// Missile-gun muzzles 0x8c688: dx, dy, heading.
constexpr int kMuzzle[10][3] = {{318, 10, 0},   {10, 318, 90},  {190, 10, 0},   {502, 318, 270}, {318, 502, 180},
                                {10, 190, 90},  {190, 502, 180}, {502, 190, 270}, {254, 10, 0},   {254, 10, 0}};
// Walking-mine parts 0x85ad0 (MINEWALK frame 4v + anim): dx, dy.
constexpr int kMinewalkOff[36][2] = {
    {0, 0}, {0, 0}, {0, 0}, {-1, 0}, {2, 0}, {2, 0}, {2, 0}, {1, 0}, {1, 1}, {2, 0}, {2, 1}, {1, 0},
    {1, 1}, {1, 0}, {1, 1}, {1, 0},  {1, 1}, {1, 0}, {1, 1}, {0, 0}, {2, 0}, {2, 0}, {2, 0}, {2, 0},
    {2, 0}, {1, 0}, {2, 0}, {2, 0},  {1, 0}, {1, 0}, {2, 0}, {2, 0}, {0, 0}, {-1, -1}, {0, 0}, {1, 0}};
// tracer_draw's frames 0x8c520 by view.
constexpr int kTracerFrame[9] = {0, 1, 2, 3, 3, 3, 2, 1, 0};

}  // namespace

struct EnemyWeaponCode {
    using O = ObjectSystem;

    static int dmg(const O& s, int i) {
        return s.enemy_.damage[static_cast<size_t>(std::clamp(s.city_, 0, kEnemyLevels - 1))][static_cast<size_t>(i)];
    }

    static void tracer_draw(O& s, const GameObject& o, const CabState& cab) {  // 0x4dfe4
        int v;
        bool mirror;
        view16(cab, o, o.heading, v, mirror);
        s.draw_part(ArtEtracers, kTracerFrame[v], 0, 0, mirror, o.x, o.y, o.z, o.size);
    }

    static void tracer(O& s, int slot, const CabState& cab) {  // tracer_think 0x4e370
        GameObject& o = s.obj(slot);
        if (--f3a(o) < 0) {
            s.kill(slot);
            return;
        }
        o.z += f2a(o);
        if (s.touches_player(o, cab)) {  // no wall or object collision at all
            s.player_op(PlayerOp::Damage, dmg(s, 0));
            s.windscreen_splat_spawn(s.rand_.next() % 2 == 0 ? 2 : 0, -1);
            s.kill(slot);
            return;
        }
        s.move_polar(o, f4a(o) * 16, f4c(o));
        tracer_draw(s, o, cab);
    }

    static void fireball(O& s, int slot, const CabState& cab) {  // enemy_fireball_think 0x2161c
        GameObject& o = s.obj(slot);
        if (cab.anim_tick && --f4c(o) <= 0) {  // the speed is also the lifetime
            s.explode(slot, Think::Explosion);
            return;
        }
        if (s.touches_player(o, cab)) {
            s.player_op(PlayerOp::Jump, 0x2c);
            s.player_op(PlayerOp::Damage, dmg(s, 3));
            s.explode(slot, Think::Explosion);
            return;
        }
        WallHit hit;
        if (collide_sweep_block_walls(s.level_, o.x, o.y, o.vx, o.vy, o.z, hit)) {
            o.x = hit.hit_x;
            o.y = hit.hit_y;
            s.explode(slot, Think::Explosion);
            return;
        }
        s.move_polar(o, f4a(o) * 16, f4c(o));  // decelerating 48 -> 0
        o.frame = (o.frame + 1) % 3;
        s.draw_single(s.art_.bank(ArtEmines), 5 + o.frame, o.x, o.y, o.z, o.size, -1);
    }

    static void missile(O& s, int slot, const CabState& cab) {  // enemy_missile_think 0x21ff0
        GameObject& o = s.obj(slot);
        if (o.mission && !f38(o)) {  // +0x70: homing, aims once
            if (f54(o) == f52(o)) f38(o) = 1;
            else f52(o) = ai_turn_step(f52(o), f54(o), f50(o), s.fps_div(std::abs(f50(o))));
        }
        if (--f3a(o) < 0) {
            s.explode(slot, Think::Explosion);
            return;
        }
        if (o.z < 0) o.z += 4;
        if (f34(o) && f4c(o) < 32) f4c(o) += 4;  // only the map launchers set +0x34 (street_objects.cpp)
        if (f2a(o)) {
            --f2a(o);  // the grace keeps it off its shooter
        } else if (s.projectile_move_and_hit(slot, 2)) {  // quirk: damage from the PLAYER's slot-1 record
            s.explode(slot, Think::Explosion);
            return;
        }
        if (s.touches_player(o, cab)) {
            s.player_op(PlayerOp::Bump, 0);
            s.player_op(PlayerOp::Damage, dmg(s, 4));
            int opp = heading_quantize4(s16(f52(o) * 16)) + 0xB40;
            if (opp > 0x1670) opp -= 0x1680;
            s.explode(slot, heading_quantize4(cab.heading16) == opp ? Think::ExplosionInFace : Think::Explosion);
            return;
        }
        int v;
        bool mirror;
        view16(cab, o, o.heading, v, mirror);  // missile_draw_rotated(1)
        s.draw_part(ArtEmissile, kMissileParts[v][0], kMissileParts[v][1], kMissileParts[v][2], mirror, o.x, o.y, o.z,
                    o.size);
        s.move_polar(o, f52(o) * 16, f4c(o));
    }

    static void dropped_mine(O& s, int slot, const CabState& cab) {  // 0x21e90
        GameObject& o = s.obj(slot);
        if (f4c(o)) {
            s.move_polar(o, f52(o) * 16, f4c(o));
            if (--f2a(o) < 0) {
                --f4c(o);
                o.frame = (o.frame + 1) % 5;
                f2a(o) = s.fps_mul(1);
            }
        }
        if (s.touches_player(o, cab)) {
            s.player_op(PlayerOp::Bump, 0);
            s.player_op(PlayerOp::Damage, dmg(s, 5));
            s.explode(slot, Think::Explosion);
            return;
        }
        s.draw_single(s.art_.bank(ArtEmines), o.frame, o.x, o.y, o.z, o.size, -1);
        if (--f34(o) == 0) s.explode(slot, Think::Explosion);  // no wall test
    }

    // walking_mine_think 0x22d3c (a street-pool object, class 99)
    static void walking_mine(O& s, int slot, const CabState& cab) {
        GameObject& o = s.obj(slot);
        int& vz = f2c(o);
        int& life = f38(o);
        const int g = s.ground_height(o.x, o.y, o.z) - 10;
        if (o.z < g) {
            o.z += vz;
            if (o.z < g) {
                if (cab.anim_tick && vz < s.fps_div(16)) ++vz;
            } else {
                f4c(o) = 8;
                o.z = g;
                vz = 0;
            }
        } else {
            f52(o) = wrap360(f52(o) + 16);  // circles on the ground
        }
        if (life < 1) {
            f4c(o) = 0;
            if (++f3a(o) < s.fps_mul(10)) {  // pulse
                ++o.size;
                o.z += (o.size & 1) ? 1 : -1;
            } else {
                o.frame = 0;
                o.think = Think::ExplosionRelease;
            }
        } else if (cab.anim_tick) {
            --life;
        }
        if (--f3c(o) < 1) {
            if (s.projectile_move_and_hit(slot, 4)) {
                o.size *= 2;
                o.frame = 0;
                o.think = Think::ExplosionRelease;
            } else if (s.touches_player(o, cab)) {
                s.player_op(PlayerOp::Jump, 0x2c);
                s.player_op(PlayerOp::Damage, dmg(s, 9));  // 0 in every level: it only throws the cab up
                o.size *= 2;
                o.think = Think::ExplosionRelease;
            }
        }
        s.move_polar(o, f52(o) * 16, f4c(o));
        if (cab.anim_tick) f34(o) = (f34(o) + 1) % 3;
        int v;
        bool mirror;
        view16(cab, o, f52(o), v, mirror);  // walking_mine_draw 0x23138, tint 0
        const int part = std::clamp(4 * v + f34(o), 0, 35);
        PartList l{};
        l.n = 1;
        l.parts[0] = {ArtMinewalk, static_cast<uint8_t>(part), static_cast<int8_t>(kMinewalkOff[part][0]),
                      static_cast<int8_t>(kMinewalkOff[part][1])};
        s.draw_parts(l, mirror, o.x, o.y, o.z, o.size, 0);
    }

    static void plasma_shell(O& s, int slot, const CabState& cab) {  // 0x21a38
        GameObject& o = s.obj(slot);
        int& vz = f34(o);
        if (cab.anim_tick) {
            if (f4c(o)) --f4c(o);
            if (vz < 8) ++vz;
        }
        if (o.z >= 16) {  // no return: the rest still runs this frame
            o.z = 4;
            o.frame = 0;
            o.size *= 2;
            s.draw_single(s.art_.bank(ArtBlammog), 0, o.x, o.y, o.z, o.size, -1);
            o.think = Think::Explosion;
        }
        s.set_velocity_polar(o, f52(o) * 16, f4c(o));
        o.z += vz;
        WallHit hit;
        if (s.touches_player(o, cab)) {
            s.player_op(PlayerOp::Bump, 0);
            s.player_op(PlayerOp::Damage, 20);
            s.explode(slot, Think::Explosion);
        } else if (collide_sweep_block_walls(s.level_, o.x, o.y, o.vx, o.vy, o.z, hit)) {
            o.x = hit.hit_x;
            o.y = hit.hit_y;
            s.explode(slot, Think::Explosion);
        } else {
            s.move_polar(o, f52(o) * 16, f4c(o));
            o.frame = 0;
            s.draw_single(s.art_.bank(ArtEplasma), 7, o.x, o.y, o.z, o.size, -1);
        }
    }

    // enemy_plasma_think 0x49778 (weapons_spec §3.8, "boss_plasma_think"): the
    // PCITY/JCITY flyers' bolt falls fps_div[18] a frame along its heading
    // (+0x4a) at speed +0x4c; it costs the cab 3 and splats the windscreen, or
    // fizzles out below the ground under where it was at the frame's start.
    static void flyer_plasma(O& s, int slot, const CabState& cab) {
        GameObject& o = s.obj(slot);
        const int g = s.ground_height(o.x, o.y, o.z);
        o.z += s.fps_div(18);
        if (s.touches_player(o, cab)) {
            s.player_op(PlayerOp::Damage, 3);
            s.windscreen_splat_spawn((s.rand_.next() & 1) == 0 ? 2 : 0, -1);
            s.kill(slot);
            return;
        }
        s.move_polar(o, s16(f4a(o) << 4), f4c(o));
        if (o.z > g) {
            s.kill(slot);  // (no explosion)
            return;
        }
        s.draw_single(s.art_.bank(ArtEplasma), 8, o.x, o.y, o.z, o.size, -1);
    }

    // thrown_obj_think 0x4d2a0: molotovs from the peds and the rooftop throwers.
    static void thrown(O& s, int slot, const CabState& cab) {
        GameObject& o = s.obj(slot);
        int& vz = f34(o);
        if (++o.frame > 1) o.frame = 0;
        const int base = (vz < -4 || vz > 4) ? 4 : (vz < -2 || vz > 2) ? 2 : 0;
        s.draw_single(s.art_.bank(ArtCityobj), base + o.frame, o.x, o.y, o.z, o.size, -1);
        if (f4c(o)) {
            s.move_polar(o, f4a(o) * 16, f4c(o) >> 1);
            --f4c(o);
        }
        if (--f32(o) < 1) {
            f32(o) = s.fps_mul(1);
            if (vz < s.fps_mul(12)) ++vz;
        }
        const int g = s.ground_height(o.x, o.y, o.z);
        o.z += vz;
        if (o.z < g) {
            if (s.touches_player(o, cab)) {
                s.explode(slot, Think::Explosion);
                s.player_op(PlayerOp::Bump, 0);
                s.player_op(PlayerOp::Damage, dmg(s, 7));
            }
        } else {  // no damage on landing
            o.z = g;
            o.size *= 2;
            s.explode(slot, Think::Explosion);
        }
    }

    // city_gun_turret_think 0x4d4a0 (trigger-zone kinds 0..3): sweeps, then
    // holds and fires bolts along its facing.
    static void turret(O& s, int slot, const CabState& cab) {
        GameObject& o = s.obj(slot);
        if (s.far_from_cab(o, cab, 5)) s.release(slot);  // (falls through)
        const CabRelation rel = s.cab_relation(o, cab);
        if (--f3c(o) <= 0) f3c(o) = 0;
        if (o.mission == 1) {
            // Tracking turret (kind 4): placed by no city table. Its aim test
            // reads an uninitialised register and never matches, so it turns
            // forever without firing; faithful.
            f52(o) = wrap360(f52(o) + 23);
        } else {
            const size_t q = static_cast<size_t>(std::clamp(f4a(o) / 90, 0, 3));
            int& step = f34(o);
            int& hold = f36(o);
            f52(o) = 23 * kSweep[q][static_cast<size_t>(std::clamp(step, 0, 16))];  // a timing device only
            if (hold == 0) {
                if (++f38(o) >= s.fps_mul(1)) {
                    f38(o) = 0;
                    ++step;
                }
                if (kSweep[q][static_cast<size_t>(std::clamp(step, 0, 16))] == 99) {
                    if (--f3a(o) > 0) {
                        step = 0;
                    } else {
                        hold = s.fps_mul(16);
                        --step;
                    }
                }
            } else {
                if (f3c(o) == 0) {
                    turret_fire(s, slot, rel);
                    f3c(o) = s.fps_mul(7);
                }
                if (--hold == 0) {
                    step = 0;
                    f3a(o) = 2;
                }
            }
        }
        s.draw_single(s.art_.bank(ArtCitygun), 0, o.x, o.y, o.z, o.size, -1);
    }

    static void turret_fire(O& s, int slot, const CabRelation& rel) {  // 0x4d778
        if (rel.dep >= 20 || rel.lat >= 20) return;
        GameObject& o = s.obj(slot);
        const int b = s.obj_spawn(Think::CitygunBullet, 2);
        if (!b) return;
        GameObject& t = s.obj(b);
        t.size = o.size >> 1;
        t.x = o.x;
        t.y = o.y;
        f4a(t) = f52(t) = f4a(o);
        t.z = o.z - 8;
        t.frame = 0;
        f34(t) = 3;   // frames without the wall test
        f38(t) = 30;  // life
        s.set_velocity_polar(o, f4a(o) * 16, 16);  // writes the TURRET's velocity
        t.x += o.vx;
        t.y += o.vy;
    }

    // citygun_bullet_think 0x4db28: spins the cab and splats the windscreen; no hull damage.
    static void turret_bullet(O& s, int slot, const CabState& cab) {
        GameObject& o = s.obj(slot);
        if (--f38(o) < 0) {
            s.kill(slot);
            return;
        }
        if (s.touches_player(o, cab)) {
            s.player_op(PlayerOp::Bump, 1);
            o.x -= o.vx;
            o.y -= o.vy;
            const int side = side_of_cab(o, cab);
            if (side == 2) s.player_op(PlayerOp::Spin, 8, -1);
            else if (side == 3) s.player_op(PlayerOp::Spin, 8, 1);
            s.windscreen_splat_spawn(0, 0);
            s.kill(slot);
            return;
        }
        s.set_velocity_polar(o, f4a(o) * 16, 60);
        bool dead = false;
        if (f34(o)) {
            --f34(o);
        } else {
            WallHit hit;
            dead = collide_sweep_block_walls(s.level_, o.x, o.y, o.vx, o.vy, o.z, hit);
        }
        o.x += o.vx;
        o.y += o.vy;
        tracer_draw(s, o, cab);  // (it still moves and draws in the frame it hits)
        if (dead) s.kill(slot);
    }

    // enemy_side_of_player 0x15070 (the cab's velocity is part of the test).
    static int side_of_cab(const GameObject& o, const CabState& cab) {
        int dx = s16(o.x - cab.x + cab.vx8), dy = s16(o.y - cab.y + cab.vy8);
        int a = atan2_deg(dy, dx) - (cab.heading16 >> 4);
        if (a < 0) a += 360;
        if (a > 360) a -= 360;
        if (a >= 315 || a <= 45) return 1;
        if (a <= 135) return 2;
        if (a <= 225) return 0;
        return 3;
    }

    // 0x4cf98: throws a molotov when the cab is in the same 0x600 (0x800 when
    // fast) square of the map, at most every fps_mul[20] frames.
    static void molotov_thrower(O& s, int slot, const CabState& cab) {
        GameObject& o = s.obj(slot);
        if (s.far_from_cab(o, cab, 5)) s.release(slot);  // (falls through)
        if (f36(o)) {
            --f36(o);
            return;
        }
        const int g = s16(cab.speed) < 100 ? 0x600 : 0x800;
        if (o.x / g == cab.x / g && o.y / g == cab.y / g) s.spawn_thrown(o, o.z, f34(o), f4c(o), 300, f4a(o));
        f36(o) = s.fps_mul(20);
    }

    // The trigger-zone gun (kinds 5..9, wallgun_spawn 0x4f3b4 / think 0x4f1fc):
    // fires enemy missiles from alternating muzzles whether or not it sees the cab.
    static void missile_gun(O& s, int slot, const CabState& cab) {
        GameObject& o = s.obj(slot);
        if (s.far_from_cab(o, cab, 5)) {
            s.release(slot);
            return;
        }
        const int* e = kMuzzle[std::clamp(f4a(o) + f36(o), 0, 9)];
        if (f34(o) < 0) {
            if (int m = s.obj_spawn(Think::EnemyMissile, 2)) {
                s.play_sound(7);
                f36(o) ^= 1;
                GameObject& t = s.obj(m);
                t.x = o.x + e[0];
                t.y = o.y + e[1];
                f4a(t) = f52(t) = e[2];
                t.size = 384;
                t.z = -16;
                f4c(t) = 64;
                f3a(t) = 100;
                f34(t) = 0;
                // (+0x70 and +0x2a are stale in the original; 0 here)
            }
            if (int f = s.obj_spawn(Think::Explosion, 2)) {
                GameObject& x = s.obj(f);
                x.x = o.x + e[0];
                x.y = o.y + e[1];
                x.z = -16;
                x.size = 512;
                x.frame = 0;
                f21(x) = 99;
            }
            f34(o) = f4a(o) == 8 ? s.fps_mul(90) : s.fps_mul(45);
        }
        --f34(o);
    }
};

// ---------------------------------------------------------------------------
// Spawners (the shooter is the running vehicle unless noted)

void ObjectSystem::spawn_tracer(int x, int y, int z, int dir, int vz) {  // 0x22b2c
    const int s = obj_spawn(Think::EnemyTracer, 2);
    if (!s) return;
    play_sound(0);  // 44MAG was never shipped: silent
    GameObject& o = obj(s);
    o.x = x;
    o.y = y;
    o.z = z;
    f2a(o) = vz;
    if (dir > 359) dir -= 360;
    if (dir < 0) dir += 360;
    f4a(o) = f52(o) = dir;
    f4c(o) = 64;
    o.size = 0x80;
    f3a(o) = fps_mul(18);
}

void ObjectSystem::spawn_fireball(const GameObject& e, int dang, int speed) {  // 0x21968
    const int s = obj_spawn(Think::Fireball, 2);
    if (!s) return;
    play_sound(7);
    GameObject& o = obj(s);
    o.x = e.x;
    o.y = e.y;
    o.z = 18;
    o.size = 0x100;
    int d = e.heading + dang;
    if (d > 359) d -= 360;
    f4a(o) = d;
    o.frame = 0;
    f4c(o) = speed;
    f38(obj(ctx_.slot)) = 120;  // GUESS: the shooter's muzzle or brake-light timer
}

void ObjectSystem::spawn_missile(GameObject& e, int dang, int homing) {  // 0x22258
    const int s = obj_spawn(Think::EnemyMissile, 2);
    if (!s) return;
    play_sound(7);
    GameObject& o = obj(s);
    o.x = e.x;
    o.y = e.y;
    o.z = e.z;
    f34(o) = 0;
    f52(o) = wrap360(e.heading + dang);
    o.size = 0x200;
    f3a(o) = 100;
    f2a(o) = 5;
    f4c(o) = 96;
    o.mission = homing;  // +0x70
    if (homing) {
        f4c(o) = 32;
        f38(o) = 0;
        const CabState& cab = *ctx_.cab;
        f54(o) = wrap360(atan2_deg(s16(cab.x - o.x), s16(o.y - cab.y)) + 90);  // computed once
        f50(o) = ai_turn_shortest(f52(o), f54(o)) * 16;
        // Side effect: ai_turn_dir_shortest works on the shooter's global
        // copies, which the shooter then writes back as its own headings.
        e.heading = f52(o);
        e.target_heading = f54(o);
    }
}

void ObjectSystem::spawn_dropped_mine(const GameObject& e, int dang) {  // 0x21d8c
    const int s = obj_spawn(Think::DroppedMine, 2);
    if (!s) return;
    play_sound(7);
    GameObject& o = obj(s);
    o.x = e.x;
    o.y = e.y;
    o.size = 0x100;
    o.z = 15;
    int d = e.heading + dang + rand_.next() % 8 - 4;
    if (d > 359) d -= 360;  // (only the upper end wraps)
    f52(o) = d;
    o.frame = 0;
    f2a(o) = 0;
    f4c(o) = rand_.next() % 8 + 48;
    f34(o) = f4c(o) + 8;
}

void ObjectSystem::spawn_walking_mine(const GameObject& e, int mode) {  // 0x22fbc
    const int s = street_pool_alloc(0, 18);  // a street slot: the player can shoot it
    if (s == -1) return;
    GameObject& o = obj(s);
    o.think = Think::WalkingMine;
    o.cls = 99;
    o.state = 1;
    o.x = e.x;
    o.y = e.y;
    f34(o) = f3a(o) = f2a(o) = f2c(o) = 0;
    f38(o) = fps_mul(100);
    o.radius = o.half_height = 10;
    o.size = 0x100;
    f3c(o) = 6;  // armed after 6 frames
    o.tint = -1;
    if (mode == 0) {
        o.z = e.z;
        f52(o) = (s & 1) * 180;
        f4c(o) = 0;
        f2c(o) = 0;
    } else {
        o.z = e.z - 6;
        f52(o) = wrap360(e.heading + 180);
        f4c(o) = 1;
        f2c(o) = -2;
    }
}

void ObjectSystem::spawn_plasma_shell(const GameObject& e) {  // 0x49af4 (WCITY flyer)
    const int s = obj_spawn(Think::PlasmaShell, 2);
    if (!s) return;
    GameObject& o = obj(s);
    const CabState& cab = *ctx_.cab;
    o.x = e.x;
    o.y = e.y;
    o.z = e.z + 32;
    const int bearing = atan2_deg(s16(cab.x - e.x), s16(e.y - cab.y)) + 90;
    f52(o) = wrap360(bearing + (rand_.next() & 31) - 15);
    f4c(o) = (rand_.next() & 31) + 4;
    o.size = 0x100;
    f34(o) = -1;
    f36(o) = f3a(o) = 0;
    f38(o) = 20;
    o.frame = 2;
}

// spawn_boss_plasma 0x4969c (weapons_spec §3.8): a bolt from the flyer at its
// heading, with speed trunc(sqrt(dx*dx + dy*dy) / 7) of the distance to the
// cab (x87; the squares are 32-bit). fps_div of more than 319 would read past
// the original's table (bolts fired from more than about 2200 units, only
// possible from the patrol's aim); the port extends the formula.
void ObjectSystem::fly_fire(const GameObject& e) {
    const int s = obj_spawn(Think::FlyerPlasma, 2);
    if (!s) return;
    GameObject& o = obj(s);
    const CabState& cab = *ctx_.cab;
    o.x = e.x;
    o.y = e.y;
    o.z = e.z;
    o.size = 0x180;
    f4a(o) = f52(o) = e.heading;
    f34(o) = 0;
    const uint32_t dx = static_cast<uint32_t>(cab.x - o.x), dy = static_cast<uint32_t>(cab.y - o.y);
    const int d2 = static_cast<int32_t>(dx * dx + dy * dy);
    // A negative square (overflow) is a NaN to the FPU: fistp stores the
    // integer indefinite 0x80000000, whose low word is 0.
    f4c(o) = d2 < 0 ? 0 : s16(static_cast<int>(std::trunc(std::sqrt(static_cast<double>(d2)) * (1.0 / 7.0))));
}

void ObjectSystem::spawn_thrown(const GameObject& e, int z, int vz, int speed, int size, int dir) {
    const int s = obj_spawn(Think::ThrownObject, 2);
    if (!s) return;
    GameObject& o = obj(s);
    o.x = e.x;
    o.y = e.y;
    o.z = z;
    f34(o) = vz;
    f4c(o) = speed;
    f4a(o) = dir;
    o.size = size;
    if (size != 300) o.radius = o.half_height = 16;  // (the ped's; the rooftop copy leaves them)
    // (+0x32 and the frame are stale in the original; 0 here)
}

// ---------------------------------------------------------------------------
// Vehicle attacks (actors_spec §4.6, weapons_spec §3.3)

void ObjectSystem::attack_done(GameObject& o) {  // enemy_attack_done 0x19f24
    o.target_speed = group_of(o).speed;
    o.attack_mode = 0;
}

void ObjectSystem::fire_front(GameObject& o) {  // enemy_front_fire 0x227d8 (no cooldown test)
    switch (o.weapon_front) {
        case 1:  // twin tracer burst
            o.attack_mode = 4;
            o.fire_step = 0;
            break;
        case 2:
            spawn_fireball(o, 0, 48);
            o.cooldown = fps_mul(80);
            break;
        case 3:
        case 6:  // 6: homing
            spawn_missile(o, 0, o.weapon_front == 6 ? 1 : 0);
            o.cooldown = fps_mul(80);
            break;
        default: break;
    }
}

void ObjectSystem::fire_rear(GameObject& o) {  // enemy_rear_fire 0x2265c
    if (o.cooldown != 0) return;
    switch (o.weapon_rear) {
        case 1:  // the burst is started and cancelled at once (attack_done clears +0x64)
            o.fire_step = 0;
            o.attack_mode = 5;
            attack_done(o);
            break;
        case 2:  // the mine-dropping spin
            if (o.state == 2 && (ctx_.road == 1 || ctx_.road == 2)) {
                o.state = 16;
                o.body_angle = o.heading;
                o.junction_latch = 0;
                o.cooldown = fps_mul(80);
            }
            break;
        case 3:
            spawn_fireball(o, 180, 48);
            o.cooldown = fps_mul(80);
            attack_done(o);
            break;
        case 4:
            spawn_missile(o, 180, 0);
            o.cooldown = fps_mul(5);
            attack_done(o);
            break;
        case 5:
            spawn_walking_mine(o, 1);
            o.cooldown = fps_mul(80);
            attack_done(o);
            break;
        default: break;
    }
}

void ObjectSystem::front_burst(GameObject& o) {  // enemy_front_gun_burst 0x22894 (+0x64 = 4)
    const int v = kFrontBurst[std::clamp(o.fire_step, 0, 8)];
    if (v == 999) {
        o.attack_mode = 0;
        o.cooldown = fps_mul(120);
        return;
    }
    if (v != 99) {
        int dir = v + o.heading;
        if (o.attack_mode == 5) dir += 180;
        const int t = o.type >= 0 && o.type <= 5 ? o.type : 0;
        const int* m = kMount[(o.fire_step & 1) + t * 2];
        SinCos sc = sincos16(wrap_angle(m[0] << 4));  // absolute: not rotated by the heading
        spawn_tracer(((sc.s * m[1]) >> 11) + o.x, o.y + ((m[1] * sc.c) >> 11), s16(o.z + m[2]), s16(dir), 0);
    }
    ++o.fire_step;
}

void ObjectSystem::rear_burst(GameObject& o) {  // enemy_rear_gun_burst 0x229cc (+0x64 = 5)
    const int v = kRearBurst[std::clamp(o.fire_step, 0, 11)];
    ++o.fire_step;
    if (v == 999) {
        o.fire_step = 0;
        o.attack_mode = 0;
        o.cooldown = fps_mul(12 + rand_.next() % 24);
        return;
    }
    if (v == 99) return;
    int back = o.heading + 180;
    if (back > 359) back = o.heading - 180;
    SinCos sc = sincos16(back << 4);
    // Straight back along the player's line of sight.
    spawn_tracer(s16((sc.s * 40) >> 11) + o.x, s16((sc.c * 40) >> 11) + o.y, s16(o.z - 1),
                 s16((ctx_.cab->view_heading16 >> 4) + 180), 0);
    o.variant = 1;
}

void ObjectSystem::rear_gun_trigger(GameObject& o) {  // 0x22c20 (type 1, the boss truck)
    if (o.cooldown != 0) return;
    const VehicleCtx& c = ctx_;
    bool go;
    if (o.state == 14) go = c.rel_lat < 8 && c.rel_dep < 24;
    else if (c.road == 3) go = c.rel_lat < 4 && c.rel_dep < 32;
    else go = (c.road == 1 || c.road == 2) && c.rel_lat < 2 && c.rel_dep > 3 && c.rel_dep < 32 && c.rel_fb == 0 &&
              c.rel_dir == 0;
    if (go) {
        o.fire_step = 0;
        o.attack_mode = 5;
    }
}

void ObjectSystem::retaliate(GameObject& o) {  // enemy_retaliate 0x22500
    const VehicleCtx& c = ctx_;
    if (o.cooldown != 0 || o.state == 11) return;
    if (!(c.rel_dep < 21 && c.rel_dep > 1 && c.rel_lat < 4 && c.rel_fb == 0 && c.rel_dir == 0)) return;
    if (o.weapon_rear != 0 && rand_.next() % 6 != 0) {
        fire_rear(o);
        return;
    }
    if (in_lane(o)) u_turn(o);  // evade 0x19a34
}

void ObjectSystem::mine_drop_state(GameObject& o) {  // enemy_mine_drop_state 0x22440 (state 16)
    o.body_angle = wrap360(o.body_angle + 22);  // GUESS: the spin draw angle (wrapped for the drawing)
    ++o.junction_latch;
    if (o.junction_latch == 8) spawn_dropped_mine(o, 180);
    if (o.junction_latch == 15) {
        o.attack_mode = 0;
        o.target_speed = group_of(o).speed;
        o.state = 2;
        o.cooldown = fps_mul(120);
    }
}

// enemy_turret_vehicle_aim 0x49c40 (type 17): the turret heading is +0x34 and
// its target +0x36. It turns through the vehicle's working copies, so on
// reaching its target turn_toward also re-quantises the VEHICLE's lane_dir.
void ObjectSystem::turret_vehicle_aim(GameObject& o) {
    const VehicleCtx& c = ctx_;
    const int save_h = o.heading, save_t = o.target_heading, save_turn = o.turn_sign;
    o.heading = o.variant;
    o.target_heading = o.turret_target;
    if (c.rel_lat < 20 && c.rel_dep < 20) {
        o.target_heading = wrap360(atan2_deg(s16(c.cab->x - o.x), s16(o.y - c.cab->y)) + 90);
        const int t = turn_dir(o) << 3;
        o.turn_sign = t;
        if (o.target_heading != o.heading) turn_toward(o, t);
        if (o.heading == o.target_heading && o.cooldown == 0) {
            const int s = obj_spawn(Think::EnemyMissile, 2);  // enemy_turret_vehicle_fire 0x49e58
            if (s) {
                play_sound(7);
                GameObject& m = obj(s);
                f34(m) = 0;
                m.x = o.x;
                m.y = o.y;
                offset_polar(m, f34(m) << 4, 32);  // bug: the zeroed +0x34 is the offset angle
                m.z = o.z - 2;
                f52(m) = o.heading;
                m.size = 0x200;
                f3a(m) = 100;
                f2a(m) = 5;
                m.mission = 0;
                f4c(m) = 0x60;
            }
            const int x = obj_spawn(Think::Explosion, 2);  // the silent muzzle flash
            if (x) {
                GameObject& f = obj(x);
                f.x = o.x;
                f.y = o.y;
                offset_polar(f, f34(f) << 4, 32);
                f.size = 0x200;
                f21(f) = 99;
                f.z = o.z - 2;
                f.frame = 0;
            }
            o.cooldown = fps_mul(50);
        }
    }
    if (rand_.next() % 32 == 0) {
        o.target_heading = rand_.next();
        o.turn_sign = rand_.next() % 2 == 0 ? 8 : -8;
    }
    if (o.heading != o.target_heading) turn_toward(o, o.turn_sign);
    o.variant = o.heading;
    o.turret_target = o.target_heading;
    o.heading = save_h;
    o.target_heading = save_t;
    o.turn_sign = save_turn;
}

// ---------------------------------------------------------------------------
// Damage reactions (weapons_spec §4.1)

void ObjectSystem::enemy_area_effects(GameObject& o) {  // 0x1a5e8
    if (o.state == 3 || o.state == 99) return;
    const WeaponState& w = weapons_;
    auto in_rect = [&](int cx, int cy, int half) {
        return o.x >= cx - half && o.x <= cx + half && o.y >= cy - half && o.y <= cy + half;
    };
    if (w.wave_active == 1 && in_rect(w.wave_x, w.wave_y, 400)) {  // the SHOCKER blows it away
        o.state = 99;
        o.speed = 0;
        o.hit_cause = 0;
        o.spin = s8(rand_.next() % 32 + 48);
        o.knock_dir = w.wave_heading >> 4;
        o.knock = (rand_.next() % 32 << 7) + 0x3000;
        o.target_speed = 0;
    }
    if (w.mortar_zone == 1 && in_rect(w.zone_x, w.zone_y, 0x200)) vehicle_destroy(o);  // CAN-MAN kill zone
}

// enemy_out_of_control 0x4879c (state 9), set up by hit_reaction after a
// fatal gun hit at speed; sub-mode in +0x2e.
void ObjectSystem::out_of_control(GameObject& o) {
    switch (o.last_block) {
        case 0:
        case 3:
            if (o.knock < 21) vehicle_destroy(o);
            break;
        case 1: {  // 0x489dc: veers by 3 degrees a frame (the side from the slot)
            if ((ctx_.slot & 1) == 0) {
                o.heading += 3;
                o.target_heading += 3;
                if (o.heading > 359) { o.heading -= 360; o.target_heading -= 360; }
            } else {
                o.heading -= 3;
                o.target_heading -= 3;
                if (o.heading < 0) { o.heading += 360; o.target_heading += 360; }
            }
            if (o.vz-- < 1) vehicle_destroy(o);
            break;
        }
        case 2:
            if (o.heading != o.target_heading) turn_toward(o, o.turn_sign);
            if (o.vz-- < 1) vehicle_destroy(o);
            break;
        case 4:
            if (o.z++ > 3) vehicle_destroy(o);
            break;
        default: break;
    }
}

// ---------------------------------------------------------------------------

void ObjectSystem::run_enemy_weapon(int slot, const CabState& cab) {
    using E = EnemyWeaponCode;
    switch (obj(slot).think) {
        case Think::EnemyTracer: E::tracer(*this, slot, cab); break;
        case Think::Fireball: E::fireball(*this, slot, cab); break;
        case Think::EnemyMissile: E::missile(*this, slot, cab); break;
        case Think::DroppedMine: E::dropped_mine(*this, slot, cab); break;
        case Think::WalkingMine: E::walking_mine(*this, slot, cab); break;
        case Think::PlasmaShell: E::plasma_shell(*this, slot, cab); break;
        case Think::ThrownObject: E::thrown(*this, slot, cab); break;
        case Think::CityTurret: E::turret(*this, slot, cab); break;
        case Think::CitygunBullet: E::turret_bullet(*this, slot, cab); break;
        case Think::MissileGun: E::missile_gun(*this, slot, cab); break;
        case Think::MolotovThrower: E::molotov_thrower(*this, slot, cab); break;
        case Think::FlyerPlasma: E::flyer_plasma(*this, slot, cab); break;
        default: break;
    }
}

// spawn_trigger_zones 0x25350 (spawn phase 0, after the probe): turrets and
// missile guns on the probed cell's block id. The cell's spawn flag is set
// but not tested, so a block can spawn again while slots are free.
void ObjectSystem::spawn_trigger_zones() {
    if (city_ < 0 || city_ >= kEnemyLevels) return;
    int k = -1;
    for (int i = 0; i < 10; ++i) {
        if (kTrigBlocks[city_][i] == cur_block_) {
            k = i;
            break;
        }
    }
    if (k < 0 || k == 4) return;  // (kind 4, the tracking turret, is in no table)
    const int s = street_pool_alloc(0, kPoolSize);
    if (s == -1) return;
    GameObject& o = obj(s);
    const int ci = cell_index(probe_x_, probe_y_);
    if (ci >= 0) cell_spawned_[static_cast<size_t>(ci)] = 1;
    o.tag_cell = ci;
    o.x = probe_x_;
    o.y = probe_y_;
    o.radius = o.half_height = 0;  // cannot be shot
    o.mission = 0;
    o.tint = -1;
    if (k < 5) {  // turret_spawn 0x4d8b0 + turret_place 0x4d9ac
        static constexpr int kPlace[4][3] = {{90, 32, 256}, {270, 480, 256}, {0, 256, 32}, {180, 256, 480}};
        f4a(o) = kPlace[k][0];
        o.x += kPlace[k][1];
        o.y += kPlace[k][2];
        o.think = Think::CityTurret;
        o.z = -8;
        o.cls = 1;
        o.state = 1;
        f34(o) = f36(o) = f38(o) = f3c(o) = 0;
        o.frame = 0;
        o.size = 384;
        f4c(o) = 0;
        f3a(o) = k == 0 ? 2 : 1;
    } else {  // wallgun_spawn 0x4f3b4: the invisible missile gun
        f4a(o) = 2 * (k - 5);
        o.state = 1;
        f36(o) = f38(o) = 0;
        o.z = 0;
        f34(o) = 4;
        o.cls = 9;
        o.think = Think::MissileGun;
    }
}

}  // namespace q
