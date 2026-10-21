// The object-table side of fares and missions (notes/fares_missions_spec.md
// §1.6, §3.4, §3.5; notes/actors_spec.md §5.11, §5.12, §6.3): the ejected
// passenger, the thrown package or bomb, the mission vehicles, the mob and
// toilet spawners, the PCITY toilets, the hover boss, the bomb job's
// explosions and rubble, and the two mission attack modes of the vehicle AI.

#include <algorithm>
#include <cstdlib>

#include "game/objects.h"
#include "game/weapons_internal.h"
#include "world/collision.h"
#include "world/fixed.h"

namespace q {

using namespace wpn;

namespace {

// Toilet positions (0x8c6c4): a 5x3 grid of cells from (0x4700, 0x2b00).
constexpr int kToiletGrid[15][2] = {{0, 0},      {512, 0},      {1024, 0},   {1536, 0},   {2048, 0},
                                    {0, 512},    {512, 512},    {1024, 512}, {1536, 512}, {2048, 512},
                                    {0, 1024},   {512, 1024},   {1024, 1024}, {1536, 1024}, {2048, 1024}};
// The zombie spawner's tables (0x85996: 3 offsets in a cell; 0x859a2: 2 spawn
// cells with a base heading), read as the original indexes them.
constexpr int kZombieOffset[3][2] = {{352, 416}, {352, 96}, {96, 224}};
constexpr int kZombieCell[2][3] = {{32, 29, 59}, {40, 29, 239}};

}  // namespace

void ObjectSystem::despawn(int slot) {
    if (slot >= kPoolFirst && slot < kPoolFirst + kPoolSize) release(slot);
}

int ObjectSystem::vehicle_hover(int type) const {
    if (type < 0 || type >= kVehicleTypes) return 0;
    return enemy_.vehicles[static_cast<size_t>(type)].hover;
}

void ObjectSystem::run_mission_actor(int slot, const CabState& cab) {
    switch (obj(slot).think) {
        case Think::TossedPackage: tossed_package_think(slot, cab); break;
        case Think::RandomExplosions: random_explosions_think(slot); break;
        case Think::MobSpawner: mob_spawner_think(slot); break;
        case Think::ToiletSpawner: toilet_spawner_think(slot); break;
        case Think::ToiletInit: case Think::Toilet: toilet_think(slot, cab); break;
        default: break;
    }
}

// ---------------------------------------------------------------------------
// The passenger (E key)

// passenger_eject 0x1e720: thrown out as a falling ped (type 2, state 5),
// flying the way the player looks.
void ObjectSystem::passenger_eject(const CabState& cab) {
    const int s = street_pool_alloc(0, kPoolSize);
    if (s == -1) return;
    GameObject& o = obj(s);
    o.x = cab.x;
    o.y = cab.y;
    ped_init(s, 2);
    o.state = 5;
    o.radius = 0;
    o.hp = 0;
    o.z = s16(cab.z - 16);
    o.variant = -7;  // +0x34: vz
    o.heading = cab.aim_heading16 >> 4;
    o.hit_cause = 0;
    o.speed = (cab.speed >> 3) + 56;
}

// package_toss 0x3224c: the package or bomb leaves the cab (group 0).
void ObjectSystem::package_toss(const CabState& cab) {
    const int s = obj_spawn(Think::TossedPackage, 0);
    if (!s) return;
    GameObject& o = obj(s);
    o.size = 0x200;
    o.x = cab.x + (cab.vx8 >> 3);
    o.y = cab.y + (cab.vy8 >> 3);
    f34(o) = -5;  // vz
    o.z = s16(cab.z - 16);
    o.state = 0;
    o.speed = 0x30;
    o.lane_dir = cab.heading16;  // +0x4a: the flight direction, 1/16 degree
    game_->package_tossed = true;
}

// tossed_package_think 0x32324. A bomb (sprite 2 or 12) thrown while the cab
// is over the target explodes at once; otherwise it flies, lands, and either
// explodes (bombs) or sinks into the ground. Where it lands is the drop cell
// the mission reads.
void ObjectSystem::tossed_package_think(int slot, const CabState& cab) {
    GameObject& o = obj(slot);
    GameState& g = *game_;
    const bool bomb = g.passenger_sprite_idx == 2 || g.passenger_sprite_idx == 12;
    auto become_blast = [&](Think t) {
        o.think = t;
        o.size = g.passenger_sprite_idx == 12 ? 0xc18 : 0x400;
        o.frame = 0;
    };
    if (bomb) {
        const int cx = cab.x >> 9, cy = cab.y >> 9;
        if (g.in_rect(cx, cy)) {
            g.drop_cell_x = cx;
            g.drop_cell_y = cy;
            become_blast(Think::Explosion);
            return;
        }
    }
    draw_single(toss_, 0, o.x, o.y, o.z, o.size, -1);
    const int fl = floor_height_below(level_, o.x, o.y, cab.z);
    draw_single(art_.bank(ArtShadow), 8, o.x, o.y, fl, 0x80, -1);
    move_polar(o, o.lane_dir, o.speed);
    if (o.state == 0) {  // flying
        if (cab.anim_tick) {
            if (o.speed != 0 && --o.speed < 0) o.speed = 0;
            if (f34(o) < 16) ++f34(o);
        }
        o.z = s16(o.z + f34(o));
        if (o.z > fl - 10) {  // landed
            o.z = fl - 10;
            o.speed = 0;
            g.drop_cell_x = o.x >> 9;
            g.drop_cell_y = o.y >> 9;
            o.state = 1;
            if (bomb) become_blast(Think::ExplosionB);
        }
        return;
    }
    o.z = s16(o.z + 1);  // sinking
    if (o.z > fl) {
        g.target_label = 0;
        if (g.mission_state == 7) {  // PACKAGE thrown away: the job ends silently
            g.mission_type = 0;
            g.mission_state = 0;
            despawn(g.fare_ped_slot1 - 1);
            g.ready_to_board = false;
            g.fare_ped_slot1 = 0;
            g.map_dialog_state = 0;
            g.fare_waiting = false;  // 0x32542
            g.passenger = false;
            g.screen_request = 0;
        }
        g.target_kind = 0;
        kill(slot);
    }
}

// ---------------------------------------------------------------------------
// Mission vehicles and the gang compass

int ObjectSystem::mission_vehicle(int group) {
    const int s = street_pool_alloc(0, 10);
    if (s == -1) return -1;
    spawn_init(s, group, 0, 2);  // enemy_spawn_init with variant 0x93838 = 0, state 0x9383a = 2
    clear_motion_fields(obj(s));
    return s;
}

// 0x2fe20: the next street slot holding a live (state != 0) class-3 mission
// object, at most 30 tries.
void ObjectSystem::gang_target_next() {
    int& i = game_->gang_target;
    for (int n = 1; n <= 30; ++n) {
        if (i >= 0 && i < kPoolSize) {
            const GameObject& o = obj(pool_slot(i));
            if (o.state != 0 && o.cls == 3 && o.mission != 0) return;
        }
        if (++i > 19) i = 0;
    }
}

// ---------------------------------------------------------------------------
// Bomb job success (bomb_success_explosions 0x466c4 -> random_explosions_think 0x46448)

void ObjectSystem::bomb_success_explosions() {
    const int s = obj_spawn(Think::RandomExplosions, 0);
    if (!s) return;
    GameObject& o = obj(s);
    f34(o) = fps_mul(90);  // frames of explosions (0x8f844)
    f36(o) = fps_mul(50);  // frames until the flash and the rubble (0x8f7f4)
    o.x = game_->missil.x1() << 9;
    o.y = game_->missil.y1() << 9;
}

void ObjectSystem::random_explosions_think(int slot) {
    GameObject& o = obj(slot);
    GameState& g = *game_;
    if (const int e = obj_spawn(Think::ExplosionC, 2)) {
        sound_at_distance();
        GameObject& x = obj(e);
        const int w = g.missil.count5() << 9, h = g.missil.mp[6] << 9;
        // rand() % 0 would fault in the original; the shipped scripts have w, h > 0.
        x.x = (w > 0 ? g.crand.next() % w : 0) + o.x;
        x.y = (h > 0 ? g.crand.next() % h : 0) + o.y;
        x.z = rand_.next() & 0x1f;
        x.size = rand_.next() + 0x400;
        x.frame = 0;
        f36(x) = (rand_.next() & 7) + 5;  // rise per frame
    }
    if (f36(o)-- == 0) {
        obj_spawn(Think::ScreenFlash, 0);
        fog_ = 300;  // word 0x88c58: the floors and objects before the first wall see further
        // The rect becomes rubble (block 0x7f, 0x7e in WCITY); the fare logic
        // writes the map cells at the end of the frame.
        const MissilRecord& m = g.missil;
        if (g.rubble.size() < 30) g.rubble.push_back({m.x1(), m.y1(), m.x2() - m.x1(), m.y2() - m.y1()});
        g.rubble_pending = true;
    }
    if (f34(o)-- == 0) kill(slot);
}

// ---------------------------------------------------------------------------
// Mob spawners (group 2): flagged pedestrians until the spawner's own total,
// while a mission runs.

bool ObjectSystem::spawn_mob_spawner(Mob kind, int x, int y) {
    const int s = obj_spawn(Think::MobSpawner, 2);
    if (!s) return false;
    GameObject& o = obj(s);
    o.tag = static_cast<int>(kind);  // (port bookkeeping: one think for the four spawners)
    o.x = x;
    o.y = y;
    f34(o) = f36(o) = f38(o) = f3a(o) = 0;
    return true;
}

void ObjectSystem::mob_spawner_think(int slot) {
    GameObject& sp = obj(slot);
    const Mob kind = static_cast<Mob>(sp.tag);
    const int total = (kind == Mob::MadMob || kind == Mob::Zoo) ? 60 : 50;
    if (f36(sp) >= total || game_->mission_state == 0) { kill(slot); return; }
    if (f34(sp) != 0) { --f34(sp); return; }
    const int s = street_pool_alloc(0, kPoolSize);
    if (s == -1) return;
    GameObject& p = obj(s);
    if (kind == Mob::Zombies) {  // 0x20ac8: type 7 rising from the ground at two spawn cells
        ped_init(s, 7);
        p.state = 3;
        p.mission = 1;
        const int c = std::clamp(f3a(sp), 0, 1), k = std::clamp(f38(sp), 0, 2);
        p.x = kZombieCell[c][0] * 0x200 + kZombieOffset[k][0];
        p.y = kZombieOffset[k][1] + kZombieCell[c][1] * 0x200;
        const int h = kZombieCell[c][2] + (rand_.next() & 0x3f);
        p.z = 0x14;
        p.lane_dir = p.heading = p.target_heading = h;
        p.target_speed = 0;
        p.speed = 0;
        p.radius = 1;
        f34(sp) = fps_mul(5);
        ++f36(sp);
        if (++f38(sp) > 2) f38(sp) = 0;
        if (++f3a(sp) > 1) f3a(sp) = 0;
        return;
    }
    // 0x20dd4 / 0x2106c / 0x212b0: type 6 jumpers dropping in from above.
    ped_init(s, 6);
    p.state = 2;
    p.mission = 1;
    p.x = sp.x;
    p.y = sp.y;
    p.z = kind == Mob::Football ? -0xcc : -0x8c;
    if (kind == Mob::Zoo) p.tint = 1;
    p.speed = rand_.next() % 8 + (kind == Mob::Zoo ? 12 : 8);
    p.target_speed = rand_.next() % 2 + 5;
    p.radius = 10;
    p.step = -(rand_.next() % 2 + (kind == Mob::Zoo ? 6 : 4));  // +0x36: vz
    int h = 0;
    if (kind == Mob::MadMob) h = rand_.next();                 // 0..255 degrees
    else if (kind == Mob::Zoo) h = rand_.next() % 40 + 70;
    p.lane_dir = p.heading = p.target_heading = h;
    p.turn_sign = 0;
    ++f36(sp);
    f34(sp) = fps_mul(5 + rand_.next() % 5);  // 0x8f79a[rand8() % 5]
}

// ---------------------------------------------------------------------------
// The toilet mission (PCITY)

bool ObjectSystem::spawn_toilet_spawner(int x, int y) {
    const int s = obj_spawn(Think::ToiletSpawner, 2);
    if (!s) return false;
    GameObject& o = obj(s);
    o.x = x;
    o.y = y;
    o.radius = 0;
    f36(o) = 0;
    return true;
}

void ObjectSystem::toilet_spawner_think(int slot) {  // 0x4f524
    GameObject& sp = obj(slot);
    if (f36(sp) >= 15 || game_->mission_state == 0) { kill(slot); return; }
    const int s = street_pool_alloc(0, kPoolSize);
    if (s == -1) return;
    GameObject& t = obj(s);
    t.think = Think::ToiletInit;
    const int n = f36(sp);
    t.x = kToiletGrid[n][0] + 0x4700;
    t.y = kToiletGrid[n][1] + 0x2b00;
    t.cls = 7;
    t.state = 1;
    t.mission = 1;
    t.half_height = 20;
    t.size = 0x1c0;
    t.radius = 16;
    t.hp = 1;
    t.frame = 0;
    t.z = -16;
    ++f36(sp);
}

// The toilet: init 0x4e574 (outside PCITY it frees itself), think 0x4e430.
// The cab's hit (0x4e618) is player_hit_toilet below.
void ObjectSystem::toilet_think(int slot, const CabState& cab) {
    GameObject& o = obj(slot);
    if (o.think == Think::ToiletInit) {
        if (city_ != 2) { release(slot); return; }
        o.think = Think::Toilet;
        o.state = 1;
        o.radius = 10;
        o.half_height = 10;
        o.hp = 1;
        o.x += 256;
        o.y += 256;
        o.cls = 7;
        o.z = -16;
        return;
    }
    if ((o.mission == 0 || game_->mission_state == 0) && far_from_cab(o, cab, 5)) { release(slot); return; }
    if (o.hp > 0) {
        draw_single(toilet_bank(), 0, o.x, o.y, o.z, 512, -1);
        return;
    }
    if (o.mission && o.frame == 0 && game_->mission_count == 1) {  // toilet_eject_ped 0x1eca0: the last one has a guest
        const int s = street_pool_alloc(0, kPoolSize);
        if (s != -1) {
            GameObject& p = obj(s);
            p.think = Think::Ped;
            p.cls = 4;
            p.hp = 0;
            p.size = 0x180;
            p.type = 2;
            p.state = 5;  // flung out
            p.radius = 0;
            p.z = o.z - 8;
            p.x = o.x;
            p.y = o.y;
            p.variant = -fps_mul(7);  // vz
            p.hit_cause = 0;
            p.tint = -1;
            p.speed = (cab.speed >> 3) + 40;
            const int h = cab.heading16 >> 4;
            p.heading = h + 180 > 359 ? h - 180 : h + 180;
            ped_scream(p);
        }
    }
    move_polar(o, cab.heading16, o.speed);  // the cab's current heading (word 0x8ec90)
    draw_single(toilet_bank(), o.frame, o.x, o.y, o.z, 512, -1);
    if (cab.anim_tick) ++o.frame;
    if (o.frame > 7) {
        kill_count_dec(o);  // mission_target_destroyed 0x20f44
        release(slot);
    }
}

const SpriteBank* ObjectSystem::toilet_bank() const {  // [0x8f5d0]: POBJECT9, PCITY's object set
    const SpriteBank& b = level_.sprite_sets[15];
    return b.frames.empty() ? nullptr : &b;
}

// The toilet's cab hit 0x4e618 (class 7 in player_collide_objects).
void ObjectSystem::player_hit_toilet(int slot, const CabState& cab) {
    GameObject& o = obj(slot);
    if (o.hp <= 0) return;
    o.frame = 0;
    o.lane_dir = cab.heading16;
    o.radius = 0;
    o.hp = 0;
    o.speed = (cab.speed >> 3) + 4;
    play_sound(0x10);
}

// ---------------------------------------------------------------------------
// The hover boss (mission_setup_flyboss 0x13460, ped_hover_boss 0x13614;
// actors_spec §5.12). Its ped words: +0x20 frame, +0x21 death counter, +0x2a
// fire cooldown, +0x34 state timer, +0x36 bob speed, +0x38 bob target, +0x56 /
// +0x58 / +0x5a push speed / frames / heading, +0x60 / +0x62 target z / z rate.

int ObjectSystem::spawn_hover_boss(int x, int y, int hp) {
    const int s = street_pool_alloc(0, kPoolSize);
    if (s == -1) return -1;
    GameObject& o = obj(s);
    o.think = Think::Ped;
    o.cls = 4;
    o.x = x;
    o.y = y;
    o.state = 1;
    o.radius = 0x18;
    o.half_height = 0x20;
    o.size = 0x200;
    o.z = -16;
    o.hp = hp;
    o.tint = 0;
    o.step = 0;
    o.wait = -6;
    o.target_speed = 0;
    o.type = 11;
    o.scratch60 = 1000;
    o.mass = 50;
    o.fall = 1;
    o.variant = 60;
    o.speed = 0;
    o.heading = 0;
    o.turn_sign = 0;
    o.attack_mode = 0;
    o.target_heading = 0;
    return s;
}

namespace {

// 0x14274: start moving toward z = t at `rate` units per frame.
void boss_z_to(GameObject& o, int t, int rate) {
    o.scratch60 = t;
    o.scratch62 = rate;
    if (t == o.z) o.scratch62 = 0;
    else if (t < o.z) o.scratch62 = -rate;
}

}  // namespace

void ObjectSystem::ped_hover_boss(GameObject& o) {
    const CabState& cab = *pctx_.cab;
    auto draw = [&] {
        ped_draw(o, PedTable::Boss, o.frame & 0xFF);
        draw_single(art_.bank(ArtShadow), 8, o.x, o.y, 20, 0x100, -1);
    };
    if (o.hp < 1 && o.state != 99) {
        o.walk_timer = 0;
        o.target_speed = 0;
        o.scratch60 = 1000;
        o.state = 99;
        o.frame = 0;
    }
    if (o.state == 99) {  // blows up over 2 frames
        if (const int e = obj_spawn(Think::Explosion, 2)) {  // 0x2a63c
            GameObject& x = obj(e);
            x.x = o.x;
            x.y = o.y;
            x.size = s16(o.size << 3);
            x.z = o.z;
            x.frame = 0;
        }
        o.walk_timer = s8(o.walk_timer + 1);
        if (o.walk_timer == 2) {
            o.frame = 0;
            o.size = s16(o.size << 2);
            o.think = Think::ExplosionRelease;
            game_->mission_count = 0;
        }
        ped_draw(o, PedTable::Boss, 0);
        return;
    }
    o.frame = 0;
    if (game_->mission_state == 0) o.state = 8;
    else if (o.variant < 1) {  // 0x13d6c: the next move when the timer runs out
        switch (o.state) {
            case 1:
                if (o.step == 4) { o.target_speed = 0; o.state = 2; boss_z_to(o, -6, 4); o.variant = 30; }
                break;
            case 4: case 7: o.variant = 30; o.target_speed = 0; o.state = 3; boss_z_to(o, -48, 4); break;
            case 5: case 6: o.target_speed = 0; o.state = 2; boss_z_to(o, -6, 4); o.variant = 30; break;
            default: break;
        }
    } else {
        --o.variant;
    }
    if (o.walk_phase > 0) --o.walk_phase;
    if (o.heading != o.target_heading) ped_turn_toward(o);
    if (o.speed < o.target_speed) ++o.speed;
    else if (o.target_speed < o.speed) --o.speed;
    if (o.undo_timer != 0 && --o.undo_timer != 0) {  // pushed
        set_velocity_polar(o, s16(o.pending_turn << 4), o.block_lock);
        o.x += o.vx;
        o.y += o.vy;
    }
    if (o.scratch60 != 1000) {  // toward the target height, slowing down at the end
        o.z = s16(o.z + o.scratch62);
        bool step = false;
        if (o.scratch62 < 0) {
            if (o.scratch60 >= o.z) { o.scratch62 += 1; step = true; }
        } else if (o.z >= o.scratch60) {
            if (o.scratch60 == -6) {
                o.z = o.scratch60;
                o.scratch62 = -6;
            } else {
                o.scratch62 -= 1;
                step = true;
            }
        }
        if (step && o.scratch62 == 0) o.scratch60 = o.z;
    }
    if (outside_mission_area(o)) {
        o.state = 6;
        ped_set_goal(o, 0);
        o.target_speed = 32;
        boss_z_to(o, -0x38, 4);
        o.variant = 30;
    }
    switch (o.state) {
        case 1:  // bobbing; in JCITY it also fires homing missiles
            if (o.wait < o.step) --o.step;
            else if (o.step < o.wait) ++o.step;
            else o.wait = o.wait < 1 ? rand_.next() % 2 + 4 : -(rand_.next() % 2 + 4);
            o.z = s16(o.z + o.step);
            if (city_ == 3 && o.walk_phase == 0) {
                spawn_missile(o, 0, 1);
                o.walk_phase = fps_mul(48);
            }
            break;
        case 2:
            if (o.z == o.scratch60) { o.variant = 30; o.walk_phase = 0; o.state = 4; o.scratch60 = 1000; }
            break;
        case 3:
            if (o.z == o.scratch60) {
                const int r = rand_.next() % 4;
                if (r < 2) {  // chase the cab
                    o.state = 5;
                    o.scratch60 = 1000;
                    ped_set_goal(o, 2);
                    o.target_speed = 32;
                    o.variant = 30;
                } else if (r < 3) {  // swoop 0x13f9c
                    o.state = 7;
                    o.scratch60 = o.z;
                    ped_set_goal(o, 2);
                    o.target_speed = 32;
                    o.variant = 60;
                    o.step = 10;
                } else {  // bob
                    o.variant = 30;
                    o.step = -4;
                    o.wait = -4;
                    o.state = 1;
                    o.scratch60 = 1000;
                }
            }
            break;
        case 4:  // 0x141c0: hover and shoot at the cab every 8 frames
            o.frame = (o.variant + 1) & 1;
            if (o.walk_phase == 0) {
                const int a = atan2_deg(s16(cab.x - o.x), s16(o.y - cab.y));
                spawn_tracer(o.x, o.y, o.z, a + 90, 0);
                o.walk_phase = 8;
            }
            break;
        case 7:  // swoop: drop to the cab's height when close, then climb
            if (o.z == -6) {
                if (--o.step < 0) o.scratch60 = -48;
            } else if (o.scratch60 != -6 && std::abs(o.x - cab.x) < 0x300 && std::abs(o.y - cab.y) < 0x300) {
                o.scratch60 = -6;
            }
            break;
        case 8:  // the job is over: rise and leave
            o.z = s16(o.z - 4);
            if (o.z < -200) { release(pctx_.slot); return; }
            break;
        default: break;
    }
    draw();
}

// ---------------------------------------------------------------------------
// Mission attack modes of the vehicle AI (actors_spec §4.6)

// 0x1a7dc: tail the cab (attack mode 1).
void ObjectSystem::attack_tail(GameObject& o) {
    const VehicleCtx& c = ctx_;
    const CabState& cab = *c.cab;
    if (c.rel_fb == 0 && c.rel_dir == 1) return;  // ahead, coming toward the cab
    if (c.rel_fb == 0 && c.rel_dir == 0 && c.rel_dep > 0x20 && !c.kc_lanes && !c.c0_lanes && in_lane(o)) u_turn(o);
    if (c.rel_fb == 1 && c.rel_dir == 1 && c.rel_dep > 2 && !c.kc_lanes && !c.c0_lanes && in_lane(o)) u_turn(o);
    if (c.rel_fb == 1 && c.rel_dir == 0) {  // behind, same way: keep station
        // 0x1aa84(180): nudge x toward the point 100 units behind the cab (x only).
        SinCos sc = sincos16(wrap16(cab.heading16 + 0xB40));
        const int gx = cab.x + ((sc.s * 100) >> 11);
        if (o.x < gx) o.x += std::min(8, gx - o.x);
        else if (o.x > gx) o.x -= std::min(8, o.x - gx);
        const int v = (cab.speed >> 3);
        if (c.rel_dep < 0xf) { set_target_speed(o, v - 6); return; }
        if (c.rel_dep > 0x28) { set_target_speed(o, v + 12); return; }
        if (c.rel_lat < 8) fire_front(o);
    }
}

// 0x46e48: the gang job's roamers (+0x70 == 2): wander inside the mission
// rectangle, now and then hunting the cab.
void ObjectSystem::attack_roamer(GameObject& o) {
    const VehicleCtx& c = ctx_;
    if (o.heading != o.target_heading) turn_toward(o, o.turn_sign);
    const MissilRecord& m = game_->missil;
    const bool inside = m.x1() < c.cell_x && c.cell_x < m.x2() && m.y1() < c.cell_y && c.cell_y < m.y2();
    if (!inside) { set_goal(o, 1); return; }
    if ((rand_.next() & 0x1f) == 0) set_goal(o, rand_.next() % 3);
    if (o.cooldown == 0 && o.goal_mode == 2 && o.heading == o.target_heading) fire_front(o);
}

}  // namespace q
