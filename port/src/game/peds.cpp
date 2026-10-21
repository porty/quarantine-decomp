// Pedestrians (object class 4, notes/actors_spec.md §5): ped_think 0x1b3ec
// and its type handlers, the ambient and map-tag ped spawners, the two ped
// generators, run-over and death. Headings are whole degrees in the compass
// convention (0 = +y, 90 = +x); speeds are fps_div indices; T[i] is
// fps_mul(i) and D[i] fps_div(i).
//
// ped_think works on global copies of x, y, state, type, heading, desired
// heading, turn rate, speed and the type-7 block lock, and writes them back
// at the end. The port works on the record directly. The two places where the
// copies matter are kept apart in PedCtx: the heading at the start of the
// frame (0x93876, written to +0x4a), and the record heading that the type-7
// drawing reads before the write-back.
//
// Checked against the disassembly where the spec was unclear; differences
// from the spec text are noted where they occur.

#include <algorithm>
#include <cstdlib>

#include "game/fares.h"
#include "game/objects.h"
#include "world/collision.h"
#include "world/fixed.h"

namespace q {
namespace {

int wrap360(int h) {
    h %= 360;
    return h < 0 ? h + 360 : h;
}

int s8(int v) { return static_cast<int8_t>(v); }
int s16(int v) { return static_cast<int16_t>(v); }

// Word sequences (99 = end). Reading past the end returns the end marker.
constexpr int kSeqRunUnder[] = {0, 0, 1, 2, 3, 4, 99};                                    // 0x858e8
constexpr int kSeqKnockedOver[] = {0, 0, 0, 1, 1, 2, 3, 99};                              // 0x858c4
constexpr int kSeqCollapse[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 99};                           // 0x858d4
constexpr int kSeqDeathTwitch[] = {1, 2, -1, -2, 1, 2, -1, -2, 1, 2, -1, -2, 1, 2, -1, -2, 99};  // 0x858f8 (dwords)
constexpr int kThrownBob[8] = {2, 3, 4, -4, -3, -2, 0, 0};                                // 0x8593c
constexpr int kSeqThrow[] = {0, 1, 1, 1, 2, 2, 2, 2, 2, 2, 1, 0, 99};                     // 0x8594c (dwords)
constexpr int kSeqGunman[] = {0, 1, 2, 2, 0, 0, 0, 1, 2, 2, 0, 0, 99};                    // 0x85890 (dwords)
constexpr int kSeqManholeRise[] = {0, 1, 2, 2, 99};                                       // 0x85838
constexpr int kSeqManholeFire[] = {7, 3, 3, 3, 3, 3, 7, 3, 3, 3, 99};                     // 0x85842
constexpr int kSeqManholeLaugh[] = {4, 5, 5, 6, 6, 5, 5, 6, 6, 5, 5, 6, 6, 5, 5, 4, 99};  // 0x85858
constexpr int kSeqManholeSink[] = {2, 1, 0, 99};                                          // 0x8587a
constexpr int kSeqFallerLand[] = {2, 2, 2, 3, 3, 99};                                     // 0x85882
constexpr int kSeqGetUp[] = {0, 0, 0, 0, 1, 1, 1, 2, 2, 2, 99};  // 0x85980 (the spec's [0,0,1,1,1,2,2,2] is short)

template <size_t N>
int seq(const int (&s)[N], int i) {
    return (i >= 0 && static_cast<size_t>(i) < N) ? s[static_cast<size_t>(i)] : 99;
}

// View/phase index table 0x857f8 [view][phase]: views 0 (walking toward the
// camera) .. 7; phases 2 and 3 are the opposite view mirrored.
constexpr int kViewPhase[8][4] = {{0, 8, 0, 8}, {1, 9, 7, 15}, {2, 10, 6, 14}, {3, 11, 5, 13},
                                  {4, 12, 4, 12}, {5, 13, 3, 11}, {6, 14, 2, 10}, {7, 15, 1, 9}};

// Pavement lines of a block (ped_pavement_bounds 0x201e8, §5.4).
struct Pavement {
    int p_lo, p_hi, k_lo, k_hi;
};
Pavement pavement_of(int block) {
    const bool wide = (block >= 0x43 && block <= 0x44) || (block >= 0x49 && block <= 0x4d) ||
                      (block >= 0x52 && block <= 0x55);
    return wide ? Pavement{0x90, 0x170, 0xa0, 0x160} : Pavement{0x60, 0x1a0, 0x70, 0x190};
}

}  // namespace

// ---------------------------------------------------------------------------
// Pool, spawning and initialisation (§1.4, §5.1, §5.8)

int ObjectSystem::street_pool_alloc(int first, int last) {  // 0x254e0
    for (int i = first; i < last; ++i) {
        const int s = kPoolFirst + i;
        if (obj(s).state != 0) continue;
        // The original only clears +0x70 and sets class 99; a port zeroes the
        // record on entry (§9.1), which also gives the documented stale words 0.
        GameObject& o = obj(s);
        const Think t = o.think;
        o = GameObject{};
        mark_respawned(s);
        o.think = t;
        o.cls = 99;
        return s;
    }
    return -1;
}

// ped_init 0x1eea8. The original leaves +0x34, +0x36, +0x38, +0x50..+0x56,
// +0x20, +0x44, +0x66 and +0x6c as they were. The port zeroes them except
// what a spawner set first: the position, the tag variant +0x34 and the tag
// cell +0x6c. Tint -1 (the original shows the previous occupant's).
void ObjectSystem::ped_init(int slot, int type) {
    GameObject& o = obj(slot);
    GameObject fresh;
    fresh.x = o.x;
    fresh.y = o.y;
    fresh.tag = o.tag;
    fresh.tag_cell = o.tag_cell;
    fresh.variant = o.variant;
    o = fresh;
    mark_respawned(slot);
    o.think = Think::Ped;
    o.cls = 4;
    o.type = type;
    o.radius = 10;
    o.half_height = 10;
    o.state = 1;
    o.hp = 1;
    o.size = 0x180;
    o.tint = -1;
}

// spawn_ambient_peds 0x25828 (spawn_dispatch phase 3): one attempt, 4 or 5
// road cells from the cab in the quantised view direction, on a block whose
// TRIGDAT has bit 1, into the first free pool index of 10..19.
void ObjectSystem::spawn_ambient_peds(const CabState& cab) {
    lookup_cell(cab.x, cab.y);
    const int steps = rand_.next() % 2 + 4;
    if (road_walk_cells(view_q_, steps, cab) == -1) return;
    for (int i = 10; i < kPoolSize; ++i) {
        const int s = kPoolFirst + i;
        GameObject& o = obj(s);
        if (o.state != 0) continue;
        lookup_cell(probe_x_, probe_y_);
        if (level_.spawn_mask[static_cast<size_t>(cur_block_)] < 2) continue;  // 0x258d1
        o = GameObject{};  // (the original sets +0x3e = 0 and keeps the rest; the init zeroes it)
        mark_respawned(s);
        o.x = probe_x_ & ~0x1FF;
        o.y = probe_y_ & ~0x1FF;
        o.state = 1;
        int c = rand_.next() % 3;
        if (city_ == 2 && c == 1) c = 2;  // no pavement walkers in the park city
        o.think = c == 0 ? Think::PedStander : c == 1 ? Think::PedPavement : Think::PedWalker;
        return;
    }
}

// 0x1e430 (ambient, tag 43): a type-4 bystander somewhere in the middle of the cell.
void ObjectSystem::ped_spawn_stander(int slot) {
    ped_init(slot, 4);
    GameObject& o = obj(slot);
    o.x += rand_.next() + 128;
    o.y += rand_.next() + 128;
    o.variant = rand_.next() % 10;    // +0x34 pose
    o.tint = rand_.next() % 6 - 1;    // -1..4
}

// 0x1e1a8 (ambient): a type-7 pavement walker.
void ObjectSystem::ped_spawn_pavement_walker(int slot) {
    GameObject& o = obj(slot);
    lookup_cell(o.x, o.y);
    ped_init(slot, 7);
    o.turn_sign = 0;
    o.frame = 0;
    o.speed = o.target_speed = 3;
    ped_place_on_pavement(slot);
}

// 0x1e020 + 0x1e068 (ambient, tags 42/45): a type-8 street walker.
void ObjectSystem::ped_spawn_walker(int slot) {
    GameObject& o = obj(slot);
    lookup_cell(o.x, o.y);
    ped_init(slot, 8);
    o.frame = 0;
    const int q = heading_quantize4(spawn_cab_->heading16) >> 4;
    int h = rand_.next() + q + 50;
    if (h > 359) h -= 360;  // wraps once
    o.heading = h;
    o.turn_sign = 15;
    o.lane_dir = o.target_heading = h;
    o.x += rand_.next() + 128;
    o.y += rand_.next() + 128;
    o.speed = rand_.next() % 4 + 6;
    o.target_speed = rand_.next() % 4 + 6;
}

// ped_place_on_pavement 0x1e210: on one of the two pavement lines of a
// straight road, walking along it; elsewhere at the cell centre.
void ObjectSystem::ped_place_on_pavement(int slot) {
    GameObject& o = obj(slot);
    const Pavement p = pavement_of(cur_block_);
    const int dirbit = rand_.next() % 2;
    const int sidebit = rand_.next() % 2;
    int h;
    if (cur_road_ == 1) {  // N-S: the pavements are x lines
        o.y += rand_.next() * 2;
        o.x += sidebit ? p.p_lo : p.p_hi;
        h = dirbit ? 180 : 0;
    } else if (cur_road_ == 2) {  // E-W
        o.x += rand_.next() * 2;
        o.y += sidebit ? p.p_hi : p.p_lo;
        h = dirbit ? 90 : 270;
    } else {
        o.heading = rand_.next();  // 0..255 degrees (quirk)
        o.target_heading = o.lane_dir = 0;
        o.x += 256;
        o.y += 256;
        return;
    }
    o.heading = o.target_heading = o.lane_dir = h;
}

// The map-tag init functions of the ped tags (§5.8), run from the slot's
// think in the frame the tag fired. Returns false while the fare spawner
// waits for fares to be switched on (the slot keeps its init think).
bool ObjectSystem::run_ped_tag_init(int slot) {
    GameObject& o = obj(slot);
    switch (o.tag) {
        case 31: case 32: {  // 0x1df04: corpse, twitching (v0) or still (v1)
            ped_init(slot, 1);
            o.state = o.variant == 0 ? 3 : 2;
            o.x += rand_.next() + 128;
            o.y += rand_.next() + 128;
            o.frame = 0;
            o.cooldown = fps_mul(100);
            return true;
        }
        case 36:  // 0x1e4c0: gunman
            ped_init(slot, 5);
            o.x += rand_.next() + 128;
            o.y += rand_.next() + 128;
            o.step = 0;
            o.tint = -1;
            o.variant = 30;
            return true;
        case 37: {  // 0x1d474: jumper generator (not a ped)
            o.think = Think::JumperGen;
            lookup_cell(o.x, o.y);  // map_lookup_actor_cell
            // thrown_obj_launch_params 0x4d184, entered with dx = -1 left over
            // from obj_set_think_self: a spot near one side of the road.
            o.z = -60;
            o.variant = -8 - rand_.next() % 6;
            o.speed = (rand_.next() % 4) * 4 + 28;  // unused by the generator
            o.cooldown = fps_mul(1);
            const int r = rand_.next();
            if (cur_road_ == 1) {
                o.y += 0x80;
                if ((r & 1) == 0) { o.lane_dir = 270; o.x += 0x1c0; }
                else { o.lane_dir = 90; o.x += 0x40; }
            } else {
                o.x += 0x80;
                if (r & 1) { o.y += 0x40; o.lane_dir = 0; }
                else { o.y += 0x1c0; o.lane_dir = 180; }
            }
            o.variant = 30;
            o.radius = 0;
            o.z = -60;
            return true;
        }
        case 40:  // 0x1d2b0: dropper generator (not a ped)
            o.think = Think::DropperGen;
            o.x += 0x100;
            o.y += 0x100;
            o.variant = 0;
            o.z = -100;
            o.radius = 0;
            return true;
        case 41: {  // 0x1df98: manhole thrower
            ped_init(slot, 3);
            o.x += rand_.next() % 64 + 224;
            o.variant = fps_mul(20);
            o.y += rand_.next() % 64 + 224;
            o.radius = 0;
            return true;
        }
        case 42: case 45: ped_spawn_walker(slot); return true;
        case 43: ped_spawn_stander(slot); return true;
        case 44:  // 0x1e6a4: lurking thrower
            ped_init(slot, 9);
            o.x += rand_.next() + 128;
            o.y += rand_.next() + 128;
            o.variant = o.step = o.wait = 0;
            return true;
        case 60: case 61: case 62: case 63:  // fare_ped_spawn 0x1e62c
            if (!game_->fares_on()) return false;  // the slot is held, the spawner polls again next frame
            ped_init(slot, 10);
            o.state = 2;
            // The original places the fare with whatever cur_road_type the last
            // map lookup left (usually another actor's cell). The port looks up
            // the fare's own cell. DEVIATION.
            lookup_cell(o.x, o.y);
            ped_place_on_pavement(slot);
            o.step = 0;
            o.wait = 0;
            o.variant = (rand_.next() % 8) * 2;
            return true;
        default: return false;
    }
}

// ---------------------------------------------------------------------------
// Generators (§5.8): they hold their street slot and despawn by range.

void ObjectSystem::dropper_gen_think(int slot, const CabState& cab) {  // 0x1d1bc (tag 40)
    GameObject& g = obj(slot);
    if (ped_should_despawn(g, cab)) { release(slot); return; }
    if (g.variant >= 0) { --g.variant; return; }  // one drop every 31 frames
    const int s = street_pool_alloc(0, kPoolSize);
    if (s == -1) return;
    ped_init(s, 6);
    GameObject& p = obj(s);
    p.state = 1;  // its wait (+0x34) is the slot's stale value in the original; 0 here
    p.x = g.x;
    p.y = g.y;
    p.z = g.z;
    p.turn_sign = 15;
    p.speed = 0;
    p.radius = 10;
    p.target_speed = (rand_.next() & 3) + 6;
    g.variant = 30;
}

void ObjectSystem::jumper_gen_think(int slot, const CabState& cab) {  // 0x1d318 (tag 37)
    GameObject& g = obj(slot);
    const CabRelation rel = cab_relation(g, cab);
    if (ped_should_despawn(g, cab)) { release(slot); return; }
    if (g.variant >= 0) { --g.variant; return; }
    if (!(rel.lat <= 16 || rel.dep <= 16)) return;  // within 512 units on either view axis
    const int s = street_pool_alloc(0, kPoolSize);
    if (s == -1) return;
    ped_init(s, 6);
    GameObject& p = obj(s);
    p.state = 2;  // already in the air
    p.x = g.x;
    p.y = g.y;
    p.z = g.z;
    p.speed = (rand_.next() & 1) + 6;
    p.target_speed = (rand_.next() & 3) + 4;
    const int r = rand_.next();
    p.radius = 10;
    p.step = (r & 3) - 9;  // vz: jumps up first
    p.lane_dir = p.heading = p.target_heading = g.lane_dir;
    g.variant = (rand_.next() & 15) + 15;
}

// veh_driver_bails 0x1eb64, from vehicle_destroy: one driver in four jumps
// out of a wreck on the ground (not from type-2 bikes).
void ObjectSystem::driver_bails(const GameObject& v) {
    if (rand_.next() % 4 != 0 || v.type == 2) return;
    const int s = street_pool_alloc(0, kPoolSize);
    if (s == -1) return;
    GameObject& p = obj(s);  // no ped_init: only these fields are written
    p.think = Think::Ped;
    p.cls = 4;
    p.hp = 1;
    p.size = 0x180;
    p.type = 2;
    p.state = 5;  // ballistic
    p.radius = 0;
    p.z = v.z - 10;
    p.x = v.x;
    p.y = v.y;
    p.variant = -fps_div(8);  // vz
    p.hit_cause = 0;
    p.tint = -1;
    p.speed = (rand_.next() & 3) + 16;
    const int h = ctx_.cab->heading16 >> 4;
    p.heading = h + 180 > 359 ? h - 180 : h + 180;
}

// ---------------------------------------------------------------------------
// ped_think 0x1b3ec

bool ObjectSystem::ped_should_despawn(const GameObject& o, const CabState& cab) const {  // 0x1c9dc
    if (o.type == 11 || o.mission != 0) return false;
    return far_from_cab(o, cab, 5);
}

void ObjectSystem::ped_think(int slot, const CabState& cab) {
    GameObject& o = obj(slot);
    if (ped_should_despawn(o, cab)) { release(slot); return; }
    if (game_->mission_state == 0 && o.mission) o.mission = 0;
    PedCtx& c = pctx_;
    c = PedCtx{};
    c.slot = slot;
    c.cab = &cab;
    c.xmod = o.x % 512;
    c.ymod = o.y % 512;
    c.rec_heading = c.start_heading = o.heading;
    c.block = block_at(o.x, o.y);  // map_lookup_actor_cell 0x266e0
    c.road = level_.road_type[static_cast<size_t>(c.block)];
    ped_pavement_bounds();
    c.rel = cab_relation(o, cab);  // actor_rel_to_cab 0x214c4
    ped_check_death(o);
    if (o.undo_timer && --o.undo_timer <= 0) ped_undo_turn(o);
    ped_kerb_check(o);
    // ped_area_blast 0x20164: the CAN-MAN kill zone (1024-unit square).
    if (weapons_.mortar_zone == 1 && o.type != 1 && o.type != 2 && o.x >= weapons_.zone_x - 0x200 &&
        o.x <= weapons_.zone_x + 0x200 && o.y >= weapons_.zone_y - 0x200 && o.y <= weapons_.zone_y + 0x200) {
        o.hp = 0;
        o.hit_cause = 2;
    }
    c.ground = lowest_ground(level_, o.x, o.y);  // get_ground_height
    if (o.type != 14 && o.type != 11 && o.type != 6 && c.ground - o.z > 30) {  // walked off a ledge
        o.type = 14;
        o.variant = 0;
        ped_scream(o);
    }
    if (c.road == 16 && o.state != 15) {  // water: sets the STATE (quirk, §5.2)
        o.state = 23;
        o.fall = 0;
    }
    switch (o.type) {  // table 0x1b390
        case 1: ped_corpse(o); break;
        case 2: ped_dying(o); break;
        case 3: ped_manhole(o); break;
        case 4: ped_draw(o, PedTable::Poses, o.variant); break;  // ped_stander 0x1c910
        case 5: ped_gunman(o); break;
        case 6: ped_faller(o); break;
        case 7: ped_pavement_walker(o); break;
        case 8: ped_walker(o); break;
        case 9: ped_lurker(o); break;
        case 10: ped_fare(o); break;
        case 11: ped_hover_boss(o); break;  // 0x13614 (mission_actors.cpp)
        case 12:  // 0x203b8: bomber pose, explodes after +0x2c frames (missions only)
            ped_draw(o, PedTable::Pause, 0);
            if (--o.pause < 1) {  // (only the missions create it)
                if (std::abs(o.x - cab.x) < 200 && std::abs(o.y - cab.y) < 200) {  // 0x269c8
                    player_op(PlayerOp::Damage, 12);
                    player_op(PlayerOp::Bump, 0);
                }
                o.radius = 0;
                o.size *= 4;
                o.frame = 0;
                o.think = Think::ExplosionRelease;
            }
            break;
        case 13: {  // 0x206b8: getting up, then a walker (no creator is referenced)
            ped_draw(o, PedTable::GetUp, seq(kSeqGetUp, o.step));
            if (seq(kSeqGetUp, ++o.step) == 99) {
                o.type = 8;
                o.state = 1;
                const int q = heading_quantize4(cab.heading16) >> 4;
                o.heading = q + 180 > 359 ? q - 180 : q + 180;
                c.start_heading = o.target_heading = o.heading;
                o.step = 0;
                o.radius = 10;
                o.speed = o.target_speed = 4;
                o.cooldown = fps_mul(8 + rand_.next() % 32);
            }
            break;
        }
        case 14:  // 0x20830: fell off a ledge, dies on landing
            if (o.variant < 24) ++o.variant;
            o.z += o.variant;
            if (o.variant > 8 && o.speed > 0) --o.speed;
            if (o.z >= c.ground - 10) {
                o.type = 1;
                o.cooldown = fps_mul(100);
                o.state = 2;
                o.speed = 0;
                o.z = c.ground - 10;
            }
            ped_draw(o, PedTable::Flying, 0);
            break;
        case 15:  // 0x2096c: sinks and despawns (never assigned, §5.2)
            if (cab.anim_tick && o.fall < 16) ++o.fall;
            o.z += o.fall;
            if (o.z > c.ground + 20) release(slot);
            break;
        default: break;
    }
    // Write-back and obj_move_polar 0x2d67c.
    o.lane_dir = c.start_heading;
    set_velocity_polar(o, s16(o.heading * 16), o.speed);
    o.x += o.vx;
    o.y += o.vy;
}

void ObjectSystem::ped_pavement_bounds() {  // 0x201e8
    const Pavement p = pavement_of(pctx_.block);
    pctx_.p_lo = p.p_lo;
    pctx_.p_hi = p.p_hi;
    pctx_.k_lo = p.k_lo;
    pctx_.k_hi = p.k_hi;
}

void ObjectSystem::ped_mission_count(GameObject& o) { kill_count_dec(o); }  // (inline in the original)

void ObjectSystem::ped_scream(const GameObject&) {  // 0x4aafd: AARGH1..3
    // The original computes the squared distance to the cab and passes it to
    // sound_play2, which ignores it: there is no distance attenuation.
    play_sound(rand_.next() % 3 + 1);
}

// ped_check_death 0x1f670: hp gone (weapons) -> the matching death sequence.
void ObjectSystem::ped_check_death(GameObject& o) {
    if (o.type == 1 || o.type == 2 || o.type == 11) return;
    if (o.hp > 0) {
        o.hit_cause = 0;
        return;
    }
    if (o.mission) ped_mission_count(o);
    o.speed = 0;
    ped_scream(o);
    switch (o.hit_cause & 0xFF) {  // weapon id; 2 area blast, 100 ram
        case 2:
            o.state = o.type == 3 ? 6 : 4;
            o.cooldown = 0;
            break;
        case 3: case 100:
            o.state = 6;
            o.cooldown = 0;
            break;
        case 4:
            o.state = 7;
            o.speed = 2;
            o.variant = -12;  // vz
            break;
        default:
            if (o.type == 3 || o.type == 4) {
                o.state = 6;
                o.cooldown = 0;
            } else {
                o.state = 8;
                o.speed = 24;
            }
            break;
    }
    if (o.special) {
        o.state = 6;
        o.cooldown = 0;
    }
    o.hit_cause = 0;
    o.radius = 0;
    o.type = 2;
    o.step = 0;
}

void ObjectSystem::ped_undo_turn(GameObject& o) {  // 0x200c4
    o.heading = wrap360(o.heading - o.pending_turn);
    o.pending_turn = 0;
    o.undo_timer = rand_.next() % 20 + 60;
}

// ped_kerb_check 0x1ffa4: straighten up again at the far kerb.
void ObjectSystem::ped_kerb_check(GameObject& o) {
    if (o.pending_turn == 0) return;
    const PedCtx& c = pctx_;
    const int h = o.heading;
    const int ys = (h == 90 || h == 270) ? 0 : (h < 91 || h > 269) ? 1 : -1;
    const int xs = (h == 0 || h == 180) ? 0 : h < 180 ? 1 : -1;
    bool undo;
    switch (c.road) {
        case 1: undo = (c.xmod >= c.k_hi - 4 && xs == 1) || (c.xmod <= c.k_lo + 4 && xs == -1); break;
        case 2: undo = (c.ymod >= c.k_hi - 4 && ys == 1) || (c.ymod <= c.k_lo + 4 && ys == -1); break;
        default: undo = true; break;  // 0 and junctions
    }
    if (undo) ped_undo_turn(o);
}

bool ObjectSystem::ped_in_view(const GameObject& o) const {  // 0x2034c
    const CabState& cab = *pctx_.cab;
    ViewPoint v = view_xform(cab.view_heading16, cab.x, cab.y, o.x, o.y);
    return v.x >= -139 && v.x <= 139 && v.z >= 9 && v.z <= 599;
}

// actor_turn_toward 0x469b8 for peds: up to D[|rate|] degrees; on reaching
// the desired heading the frame-start heading becomes its quadrant.
void ObjectSystem::ped_turn_toward(GameObject& o) {
    const int dir = o.turn_sign < 0 ? -1 : 1;
    const int n = fps_div(std::abs(o.turn_sign));
    for (int i = 0; i < n; ++i) {
        o.heading = wrap360(o.heading + dir);
        if (o.heading == o.target_heading) {
            pctx_.start_heading = heading_quantize4(s16(o.heading << 4)) >> 4;
            return;
        }
    }
}

// actor_set_goal 0x46ae0's goal point (shared by vehicles and peds): 0 a
// random point in the mission rectangle, 1 the mission target, 2 the cab,
// 3 a point 0x300 units from the actor, behind the cab's quadrant, left or
// right by slot parity.
void ObjectSystem::goal_point(const GameObject& o, int mode, int slot, int& tx, int& ty) {
    const CabState& cab = last_cab_;
    switch (mode) {
        case 0: {
            const MissilRecord& m = game_->missil;
            const int w = m.x2() - m.x1(), h = m.y2() - m.y1();
            // (a one-cell-wide rectangle divides by zero in the original; no
            // mission that uses mode 0 has one)
            const int rx = w ? rand_.next() % w : (rand_.next(), 0);
            const int ry = h ? rand_.next() % h : (rand_.next(), 0);
            tx = (m.x1() + rx + 1) * 512 + 0x80 + rand_.next();
            ty = (m.y1() + ry + 1) * 512 + 0x80 + rand_.next();
            return;
        }
        case 1: tx = game_->target_x; ty = game_->target_y; return;
        case 3: {
            const int r = rand_.next() % 20;
            const int q = heading_quantize4(cab.heading16);
            int a = q + r * 16 + ((slot & 1) ? 0x500 : 0x1040);
            if (a > 0x1670) a -= 0x1680;
            SinCos sc = sincos16(a);
            tx = o.x + ((sc.s * 0x300) >> 11);
            ty = o.y + ((sc.c * 0x300) >> 11);
            return;
        }
        default: tx = cab.x; ty = cab.y; return;
    }
}

// actor_set_goal 0x46ae0 for peds.
void ObjectSystem::ped_set_goal(GameObject& o, int mode) {
    o.goal_mode = mode;
    int tx = 0, ty = 0;
    goal_point(o, mode, pctx_.slot, tx, ty);
    int t = atan2_deg(s16(tx - o.x), s16(o.y - ty)) + 90;
    if (t > 359) t -= 360;
    o.target_heading = t;
    o.turn_sign = turn_dir(o) * 20;  // class 4
    o.goal_x = tx;
    o.goal_y = ty;
}

// ped_outside_area 0x46dac: the actor's cell is not strictly inside the mission rectangle.
bool ObjectSystem::outside_mission_area(const GameObject& o) const {
    const MissilRecord& m = game_->missil;
    const int cx = o.x / 512, cy = o.y / 512;
    return !(m.x1() < cx && cx < m.x2() && m.y1() < cy && cy < m.y2());
}

// ped_mission_steer 0x2027c (type 8 mission peds): turn toward the goal, run
// from the cab when it looks at them, and go back into the mission area.
void ObjectSystem::ped_mission_steer(GameObject& o) {
    if (o.heading != o.target_heading) ped_turn_toward(o);
    if (o.goal_mode != 3 && o.goal_mode != 2 && ped_in_view(o)) {
        ped_set_goal(o, 3);
        o.speed = o.target_speed = 6;
    }
    if (outside_mission_area(o)) ped_set_goal(o, 0);
    else rand_.next();
}

// ---------------------------------------------------------------------------
// Drawing (§5.7)

void ObjectSystem::ped_draw(const GameObject& o, PedTable t, int index, bool mirror, int z_add) {
    auto table = ped_part_table(t);
    if (table.empty()) return;
    index = std::clamp(index, 0, static_cast<int>(table.size()) - 1);
    draw_parts(table[static_cast<size_t>(index)], mirror, o.x, o.y, s16(o.z + z_add), o.size, s8(o.tint));
}

// ped_draw_walk 0x1c0dc (and the inline copy in the type-7 handler): one of
// 8 views by the heading relative to the camera, a 4-phase stride.
void ObjectSystem::ped_draw_walk(GameObject& o, PedTable t, int heading, int reload) {
    const CabState& cab = *pctx_.cab;
    const int a = atan2_deg(s16(cab.x - o.x), s16(cab.y - o.y));
    int v = a + heading + 0x119;
    if (v > 359) v = a + heading - 0x4f;
    if (v > 359) v -= 360;
    if (reload > 0) {  // type 7 does not animate in state 3
        o.walk_timer = s8(o.walk_timer - 1);
        if (o.walk_timer < 1) {
            o.walk_timer = s8(reload);
            if (++o.walk_phase > 3) o.walk_phase = 0;
        }
    }
    const int view = std::clamp(v / 45, 0, 7);
    const int phase = std::clamp(o.walk_phase, 0, 3);
    ped_draw(o, t, kViewPhase[view][phase], phase >= 2);
}

// ---------------------------------------------------------------------------
// Type 8: the street walker (ped_walker 0x1b7ec)

void ObjectSystem::ped_walker(GameObject& o) {
    PedCtx& c = pctx_;
    const int reload = fps_mul(3);
    switch (o.state) {
        case 1: {
            if (o.mission == 0) {
                if (city_ == 2) {  // the park: wander, run from the cab when it is in view
                    if (o.heading != o.target_heading) ped_turn_toward(o);
                    if (ped_in_view(o)) {  // 0x2030c
                        ped_set_goal(o, 3);
                        o.speed = o.target_speed = 6;
                    }
                } else {
                    ped_road_walk(o);
                }
            } else {
                ped_mission_steer(o);
            }
            if (o.cooldown > 0) {
                --o.cooldown;
            } else if (c.rel.dep >= 2 && c.rel.dep < 16 && c.rel.lat < 6) {  // close ahead of / behind the cab
                if (c.rel.side == 0 && c.rel.dir == 1) {  // ahead, walking toward the cab
                    const int r = rand_.next() & 7;
                    if (r == 0) {  // throw
                        o.speed = 0;
                        o.state = 3;
                        o.variant = 0;
                        o.cooldown = fps_mul(60 + rand_.next() % 60);
                    } else if (r == 1) {  // shoot
                        o.speed = 0;
                        o.state = 2;
                        o.step = 0;
                        o.cooldown = fps_mul(60 + rand_.next() % 60);
                    }
                } else if (o.mission == 0 && c.rel.side == 0 && c.rel.dir == 0) {  // ahead, same way
                    ped_dodge(o);
                } else if (c.rel.side == 1 && c.rel.dir == 1) {  // behind the cab, facing it
                    o.cooldown = fps_mul(120 + rand_.next() % 60);
                    o.speed = 0;
                    o.step = 0;
                    o.state = 2;
                }
            }
            ped_draw_walk(o, PedTable::Walk8, o.heading, reload);
            return;
        }
        case 2:  // shoot: the gunman's sequence
            o.state = 3;
            ped_gunman(o);
            if (o.state != 1) o.state = 2;
            // (the end of the sequence draws the gunman frame, not the walk; the spec says walk)
            return;
        case 3: ped_throw_seq(o); return;
        case 4: case 5: {  // pause (4 only from outside, 5 after a throw)
            if (ped_in_view(o)) {
                ped_set_goal(o, 3);  // sets the desired heading only
                o.speed = o.target_speed = 6;
            }
            ped_draw(o, o.state == 4 ? PedTable::Pause : PedTable::Poses, 0);
            o.target_speed = 0;
            o.speed = 0;
            if (--o.pause < 1) {
                o.state = 1;
                o.speed = o.target_speed = 6;
                ped_draw_walk(o, PedTable::Walk8, o.heading, reload);
            }
            return;
        }
        case 6:  // doomed walker (0x1edb8): dies after +0x2c frames
            if (--o.pause < 1) {
                o.state = 4;
                o.type = 2;
                if (o.mission) ped_mission_count(o);
                o.step = 0;
                o.frame = 0;
            }
            ped_draw_walk(o, PedTable::Walk8, o.heading, reload);
            return;
        default:  // other states (23 in water) only draw
            ped_draw_walk(o, PedTable::Walk8, o.heading, reload);
            return;
    }
}

// ped_road_walk 0x1bdb0: type 8 outside the park.
void ObjectSystem::ped_road_walk(GameObject& o) {
    const PedCtx& c = pctx_;
    if (o.speed == 0) o.speed = 4;
    // 0x26854(1, 0x20): probe D[32] units ahead along the frame-start heading.
    set_velocity_polar(o, s16(c.start_heading << 4), 0x20);
    if (!road_type_drivable(block_at(o.x + o.vx, o.y + o.vy))) {  // turn around
        o.heading += 150 + (rand_.next() & 63);
        if (o.heading >= 360) o.heading -= 360;
        return;
    }
    const int hq = heading_quantize4(s16(o.heading << 4)) >> 4;
    int& h = o.heading;
    const int x = c.xmod, y = c.ymod;
    switch (c.road) {
        case 1:
            if (hq == 270 || hq == 90) h = (rand_.next() & 1) ? 180 : 0;
            break;
        case 2:
            if (hq == 180 || hq == 0) h = (rand_.next() & 1) ? 270 : 90;
            break;
        case 3: case 15: case 17: return;
        case 4:
            if (h == 180 && y < 301) h = 90;
            if (h == 270 && x < 301) h = 0;
            return;
        case 5:
            if (h == 180 && y < 301) h = 270;
            if (h == 90 && x > 199) h = 0;
            return;
        case 6:
            if (h == 0 && y > 199) h = 90;
            if (h == 270 && x < 301) h = 180;
            return;
        case 7:
            if (h == 0 && y > 199) h = 270;
            if (h == 90 && x > 199) h = 180;
            return;
        case 8:
            if (h == 90 && x > 200) h = y < 256 ? 180 : 0;
            return;
        case 9:
            if (h == 0 && y > 200) h = x < 256 ? 270 : 90;
            return;
        case 10:
            if (h == 270 && x < 300) h = y < 256 ? 180 : 0;
            return;
        case 11:
            if (h == 180 && y < 300) h = x < 256 ? 270 : 90;
            return;
        case 12: case 13: case 14:
            if ((rand_.next() & 31) == 0) {
                h += rand_.next() & 63;
                if (h > 359) h -= 360;
                return;
            }
            break;
        default:  // 0, 16, > 17
            release(c.slot);
            return;
    }
    ped_wander_turn(o);
}

// ped_wander_turn 0x1fbc8: now and then step diagonally toward the road
// centre; the kerb check / undo timer straighten the ped up again.
void ObjectSystem::ped_wander_turn(GameObject& o) {
    if (o.pending_turn != 0) return;
    if (o.undo_timer != 0) {
        --o.undo_timer;
        return;
    }
    const PedCtx& c = pctx_;
    const int a = rand_.next() % 60 + 30;
    switch (o.heading) {
        case 0: o.pending_turn = c.xmod >= 256 ? -a : a; break;
        case 90: o.pending_turn = c.ymod < 256 ? -a : a; break;
        case 180: o.pending_turn = c.xmod <= 256 ? -a : a; break;
        case 270: o.pending_turn = c.ymod > 256 ? -a : a; break;
        default: break;  // no turn (the timer below still reloads)
    }
    o.heading = wrap360(o.heading + o.pending_turn);
    o.undo_timer = fps_mul(8 + rand_.next() % 8);
}

// ped_dodge 0x1fdb8: on the carriageway ahead of the cab, step toward the nearer kerb.
void ObjectSystem::ped_dodge(GameObject& o) {
    if (o.pending_turn != 0) return;
    const PedCtx& c = pctx_;
    if (c.road == 1 && (c.xmod <= c.k_lo || c.xmod >= c.k_hi)) return;
    if (c.road == 2 && (c.ymod <= c.k_lo || c.ymod >= c.k_hi)) return;
    const int a = rand_.next() % 45 + 45;
    switch (o.heading) {
        case 0: o.pending_turn = c.xmod <= 256 ? -a : a; break;
        case 90: o.pending_turn = c.ymod > 256 ? -a : a; break;
        case 180: o.pending_turn = c.xmod >= 256 ? -a : a; break;
        case 270: o.pending_turn = c.ymod < 256 ? -a : a; break;
        default: break;
    }
    o.heading = wrap360(o.heading + o.pending_turn);
    o.undo_timer = rand_.next() % 16 + 16;
}

// ped_throw_seq 0x1f040 (type 8 state 3, type 9): wind up, throw a molotov
// on step 4, then pause (state 5).
void ObjectSystem::ped_throw_seq(GameObject& o) {
    const int f = seq(kSeqThrow, o.variant);
    if (f == 99) {
        o.speed = 0;
        o.target_speed = 0;
        o.pause = fps_mul(8);
        o.state = 5;
        ped_draw(o, PedTable::Thrower, 0);
        return;
    }
    ped_draw(o, PedTable::Thrower, f);
    if (++o.variant == 4) {  // ped_throw_step: a molotov at the cab (§5.13, weapons_spec §3.10)
        const CabState& cab = *pctx_.cab;
        const int dir = wrap360(atan2_deg(s16(cab.x - o.x), s16(o.y - cab.y)) + 90);
        int vz, speed;
        if (rand_.next() % 2 == 0) {
            vz = -4 - rand_.next() % 2;
            speed = rand_.next() % 16 + 48;
        } else {
            vz = -12 - rand_.next() % 4;
            speed = rand_.next() % 12 + 32;
        }
        spawn_thrown(o, o.z - 15, vz, speed, 0x11c, dir);
    }
}

// ---------------------------------------------------------------------------
// Type 7: the pavement walker (ped_pavement_walker 0x1c25c)

void ObjectSystem::ped_pavement_walker(GameObject& o) {
    PedCtx& c = pctx_;
    if (o.state == 2) {  // crossing
        if (ped_arrived(o)) {
            o.speed = o.target_speed;
            o.heading = o.pause;
            o.state = 1;
        }
    } else if (o.state == 3) {  // rising (mission peds)
        if (--o.z == 0) {
            o.state = 1;
            o.radius = 10;
            o.speed = o.target_speed = 2;
        }
    }
    if (o.mission) {  // mission peds (the zombies): toward the goal, back into the mission area
        if (o.heading != o.target_heading) ped_turn_toward(o);
        if (outside_mission_area(o)) ped_set_goal(o, 0);
        else rand_.next();
    }
    if (o.block_lock != 0) {  // never initialised for peds in the original (stale); 0 here
        if (c.block != o.last_block) o.block_lock = 0;
        o.last_block = c.block;
    }
    if (o.block_lock == 0) {
        const int x = c.xmod, y = c.ymod;
        const int lo = c.p_lo, hi = c.p_hi;
        int& h = o.heading;
        auto l = [](int v) { return v < 256; };
        auto g = [](int v) { return v > 256; };
        switch (c.road) {
            case 1: case 2: case 3: ped_maybe_cross(o); break;
            case 4:
                if (h == 180 && ((l(x) && y <= lo) || (g(x) && y <= hi))) h = 90;
                if (h == 270 && ((l(y) && x <= lo) || (g(y) && x <= hi))) h = 0;
                break;
            case 5:
                if (h == 180 && ((l(x) && y <= hi) || (g(x) && y <= lo))) h = 270;
                if (h == 90 && ((l(y) && x >= hi) || (g(y) && x >= lo))) h = 0;
                break;
            case 6:
                if (h == 0 && ((l(x) && y >= hi) || (g(x) && y >= lo))) h = 90;
                if (h == 270 && ((l(y) && x <= hi) || (g(y) && x <= lo))) h = 180;
                break;
            case 7:
                if (h == 0 && ((l(x) && y >= hi) || (g(x) && y >= lo))) h = 270;
                if (h == 90 && ((l(y) && x >= hi) || (g(y) && x >= lo))) h = 180;
                break;
            case 8:
                if (h == 90 && x > lo) h = l(y) ? 180 : 0;
                break;
            case 9:
                if (h == 0 && y > lo) h = l(x) ? 270 : 90;
                break;
            case 10:
                if (h == 270 && x < hi) h = l(y) ? 180 : 0;
                break;
            case 11:
                if (h == 180 && y < hi) h = l(x) ? 270 : 90;
                break;
            case 12: case 13: case 14: case 15: case 17: break;
            default: release(c.slot); break;  // 0, 16, > 17
        }
    }
    // Drawn from the record: the heading as it was at the start of the frame.
    const int reload = o.state == 3 ? 0 : o.speed == 1 ? fps_mul(14) : fps_mul(7);
    ped_draw_walk(o, PedTable::Walk7, c.rec_heading, reload);
}

void ObjectSystem::ped_maybe_cross(GameObject& o) {  // 0x1f2bc: 1 in 128 frames on a straight road
    if (o.state == 2) return;
    if (pctx_.road != 1 && pctx_.road != 2) return;
    if (rand_.next() % 128 != 0) return;
    o.pause = o.heading;  // resumed on the far side
    ped_cross_target(o);
    o.state = 2;
    o.speed = 4;
}

void ObjectSystem::ped_cross_target(GameObject& o) {  // 0x1f33c
    const PedCtx& c = pctx_;
    if (c.road == 1) {
        if (c.p_hi - 32 < c.xmod && c.xmod < c.p_hi + 32) { o.heading = 270; o.cross_line = c.p_lo; }
        else { o.heading = 90; o.cross_line = c.p_hi; }
    } else if (c.road == 2) {
        if (c.p_lo - 32 < c.ymod && c.ymod < c.p_lo + 32) { o.heading = 0; o.cross_line = c.p_hi; }
        else { o.heading = 180; o.cross_line = c.p_lo; }
    }
}

bool ObjectSystem::ped_arrived(const GameObject& o) const {  // 0x1f45c
    const PedCtx& c = pctx_;
    if (c.road == 1) return o.cross_line - 4 < c.xmod && c.xmod < o.cross_line + 4;
    if (c.road == 2) return o.cross_line - 4 < c.ymod && c.ymod < o.cross_line + 4;
    return false;
}

// ---------------------------------------------------------------------------
// The other living types

// Type 3, ped_manhole_thrower 0x1caec: pops up near the cell centre when the
// cab is close, fires, laughs and sinks again. Steps every T[1]+1 frames.
void ObjectSystem::ped_manhole(GameObject& o) {
    const PedCtx& c = pctx_;
    auto advance = [&] {
        if (--o.seq_timer < 0) {
            ++o.step;
            o.seq_timer = fps_mul(1);
        }
    };
    switch (o.state) {
        case 1:  // hidden
            o.radius = 0;
            if (o.variant != 0) --o.variant;
            else if (c.rel.lat < 14 && c.rel.dep < 14) { o.step = 0; o.state = 2; }
            ped_draw(o, PedTable::Manhole, 0);
            return;
        case 2:  // rise
            o.radius = 0;
            ped_draw(o, PedTable::Manhole, seq(kSeqManholeRise, o.step));
            advance();
            if (seq(kSeqManholeRise, o.step) == 99) { o.step = 0; o.state = 3; o.radius = 10; }
            return;
        case 3: {  // fire
            o.radius = 10;
            const int f = seq(kSeqManholeFire, o.step);
            ped_draw(o, PedTable::Manhole, f);  // frame 7 has its muzzle flash
            if (f == 7) spawn_tracer(o.x, o.y, o.z, (pctx_.cab->heading16 >> 4) + 180, 0);  // 0x1caec
            advance();
            if (seq(kSeqManholeFire, o.step) == 99) {
                o.step = 0;
                o.state = 4;
                play_sound(11);  // hahaha
            }
            return;
        }
        case 4:  // laugh
            o.radius = 10;
            ped_draw(o, PedTable::Manhole, seq(kSeqManholeLaugh, o.step));
            advance();
            if (seq(kSeqManholeLaugh, o.step) == 99) { o.state = 5; o.step = 0; }
            return;
        case 5:  // sink
            o.radius = 0;
            ped_draw(o, PedTable::Manhole, seq(kSeqManholeSink, o.step));
            advance();
            if (seq(kSeqManholeSink, o.step) == 99) {
                o.state = 1;
                o.variant = fps_mul(30 + rand_.next() % 30);
            }
            return;
        default: return;
    }
}

// Type 5, ped_gunman 0x1d588 (also type 8 state 2): stands, then fires bursts.
void ObjectSystem::ped_gunman(GameObject& o) {
    if (o.state == 1) {
        if (--o.variant < 0) {
            o.state = 3;
            o.step = 0;
        }
        ped_draw(o, PedTable::Gunman, 0);
        return;
    }
    if (o.state != 3) return;
    const int f = seq(kSeqGunman, o.step);
    ped_draw(o, PedTable::Gunman, f);  // frame 1 has its muzzle flash
    if (f == 1) spawn_tracer(o.x, o.y, o.z - 8, (pctx_.cab->heading16 >> 4) + 180, 0);  // 0x1d588
    ++o.step;
    if (seq(kSeqGunman, o.step) != 99) return;
    o.state = 1;
    o.speed = o.target_speed;
    o.variant = fps_mul(30);
    ped_draw(o, PedTable::Gunman, 1);
}

// Type 6, ped_faller 0x1cf9c: waits, falls, lands and walks off as a type 8.
void ObjectSystem::ped_faller(GameObject& o) {
    PedCtx& c = pctx_;
    switch (o.state) {
        case 1:
            if (--o.variant < 0) {
                o.state = 2;
                o.step = 0;
            }
            ped_draw(o, PedTable::Faller, 0);
            return;
        case 2:
            if (c.cab->anim_tick && ++o.step > 12) o.step = 12;
            o.z += o.step;
            if (o.z >= c.ground - 20) {
                o.z = c.ground - 20;
                o.state = 3;
                o.speed = 0;
                o.step = 0;
            }
            ped_draw(o, PedTable::Faller, 1);
            return;
        case 3: {
            int f = seq(kSeqFallerLand, o.step);
            if (f == 99) {
                o.type = 8;
                o.state = 1;
                const int q = heading_quantize4(c.cab->heading16) >> 4;
                o.heading = q + 180 > 359 ? q - 180 : q + 180;
                c.start_heading = o.target_heading = o.heading;
                o.speed = o.target_speed;
                f = 3;
            }
            ped_draw(o, PedTable::Faller, f);
            if (--o.seq_timer < 1) {
                o.seq_timer = fps_mul(1);
                ++o.step;
            }
            return;
        }
        default: return;
    }
}

// Type 9, ped_lurker_thrower 0x1ef70: waits for the cab, throws once.
void ObjectSystem::ped_lurker(GameObject& o) {
    if (o.state != 1) {
        ped_throw_seq(o);
        return;
    }
    ped_draw(o, PedTable::Thrower, 0);
    o.target_speed = 0;
    if (o.wait != 0) --o.wait;
    else if (pctx_.rel.lat < 8 && pctx_.rel.dep < 32) {
        o.variant = 0;
        o.state = 2;
    }
}

// Type 10: the fare waiting at a fare spot (fare_ped_hail 0x1f918 state 2,
// fare_ped_wait_board 0x1fa7c state 3), notes/fares_missions_spec.md §1.1.
void ObjectSystem::ped_fare(GameObject& o) {
    const CabState& cab = *pctx_.cab;
    GameState& g = *game_;
    if (o.state != 2 && o.state != 3) return;
    if (--o.wait < 1) {  // wave, 10 frames per pose
        o.wait = 10;
        o.step ^= 1;
    }
    ped_draw(o, PedTable::Fare, o.variant + (o.step & 0xFF));
    const bool in_cell = o.tag_cell >= 0 && cell_index(cab.x, cab.y) == o.tag_cell;  // cab_cell_ptr 0x93310
    if (o.state == 2) {
        if (g.passenger) release(pctx_.slot);  // one fare at a time
        if (in_cell) {  // the cab drove into the fare's cell: it hails
            const int r = rand_.next() % 4;  // taxi_hail_sound 0x4ab7a
            play_sound(r < 3 ? 0x18 + r : 0x2a);
            g.ticker.set_if_idle(8);  // PASSENGER PICKUP
            g.fare_elapsed = 0;
            g.fare_limit = rand_.next() % 10 + 30;  // the time starts now, before boarding (quirk 10)
            g.fare_waiting = true;                  // word 0x934fc (0x1fa32)
            const int k = progression_next_mission(g);
            g.fare_mission_k = k;
            g.fare_selector = k == 0 ? g.crand.next() % 80 + 1 : -k;
            o.state = 3;
        }
        return;
    }
    g.pickup_ping = true;  // HUD: PICK UP, the arrow on the fare
    if (!g.passenger) {
        g.target_x = o.x;
        g.target_y = o.y;
    }
    if (in_cell && std::abs(cab.speed) < 10) {
        g.fare_ped_slot1 = pctx_.slot + 1;
        g.ready_to_board = true;  // game_key_commands opens the map next frame
    } else {
        g.ready_to_board = false;
    }
}

// ---------------------------------------------------------------------------
// Death (§5.10)

void ObjectSystem::ped_become_corpse(GameObject& o, int z) {
    o.type = 1;
    o.state = 2;
    o.z = z;
    o.speed = 0;
    o.frame = 0;
    o.cooldown = fps_mul(100);
}

// Type 1, ped_corpse 0x1f548: lies for T[100] frames, then sinks 15 units and goes.
void ObjectSystem::ped_corpse(GameObject& o) {
    o.radius = 0;
    o.speed = 0;
    if (--o.cooldown < 1 && ++o.z > 14) {
        release(pctx_.slot);
        return;
    }
    if (o.state == 2) {
        ped_draw(o, PedTable::Corpse, 0);
    } else if (o.state == 3) {
        o.frame ^= 1;
        ped_draw(o, PedTable::CorpseTwitch, o.frame);
    }
}

// Type 2, by state (table 0x1b3cc).
void ObjectSystem::ped_dying(GameObject& o) {
    PedCtx& c = pctx_;
    const CabState& cab = *c.cab;
    switch (o.state) {
        case 2: {  // 0x1d854 run under: carried along under the cab, then gone
            const int f = seq(kSeqRunUnder, o.step);
            if (f == 99) {
                release(c.slot);
                return;
            }
            windscreen_splat_spawn(1, -1);
            windscreen_splat_spawn(1, -1);
            o.speed = (s16(cab.speed) >> 3) + 12;
            ped_draw(o, PedTable::RunUnder, f, false, 4);
            ++o.step;
            return;
        }
        case 3: {  // 0x1da4c thrown, spinning
            const int st = o.step;
            const int f = st < 2 ? st : ((st & 2) >> 1) + 2;
            ped_draw(o, PedTable::Thrown, f);
            o.speed -= 2;
            ++o.step;
            if (o.speed < 11) o.z = 12;
            else o.z += kThrownBob[o.step & 7];
            if (o.speed < 5 && o.z > 0) {
                ped_become_corpse(o, 0);
                o.radius = 0;
            }
            // The sweep runs from the record position to the same position (the
            // original reads the record twice), so it only finds a wall the body
            // lies exactly on.
            WallHit hit;
            if (collide_sweep_block_walls(level_, o.x, o.y, 0, 0, o.z, hit)) {
                o.type = 2;
                o.frame = 0;
                o.state = 6;
                if (o.mission) ped_mission_count(o);
                o.cooldown = 0;
                o.step = 0;
            }
            return;
        }
        case 4: {  // 0x1d934 knocked down, death twitch -> twitching corpse
            o.speed = 0;
            int v = seq(kSeqDeathTwitch, o.step);
            bool mirror = false;
            if (v == 99) {
                o.z = 0;
                o.variant = 0;
                o.step = 0;
                o.frame = 0;
                o.type = 1;
                o.state = 3;
                o.cooldown = fps_mul(100);
                v = 1;
            } else if (v < 0) {
                mirror = true;
                v = -v;
            }
            ped_draw(o, PedTable::DeathTwitch, v - 1, mirror);
            ++o.step;
            return;
        }
        case 5: case 7: {  // 0x1e7e0 ballistic (vz in +0x34)
            if (cab.anim_tick && o.variant < 17) ++o.variant;
            o.z += o.variant;
            ped_draw(o, PedTable::Flying, o.variant >= 0 ? 1 : 0);
            if (o.z < c.ground) {
                WallHit hit;
                if (collide_sweep_block_walls(level_, o.x, o.y, -o.vx, -o.vy, o.z, hit)) {  // into a wall
                    o.x += hit.push_dx8 >> 1;
                    o.y += hit.push_dy8 >> 1;
                    o.state = 6;
                    o.speed = 0;
                    o.step = 0;
                    o.frame = 0;
                    o.type = 2;
                    o.cooldown = 0;
                }
            } else {  // landed: a corpse lying AT ground height (drawn lower than the others)
                ped_become_corpse(o, c.ground);
            }
            return;
        }
        case 6: {  // 0x1d794 collapse (PEDH4), then gone
            const int f = seq(kSeqCollapse, o.step);
            if (f == 99) release(c.slot);
            else ped_draw(o, PedTable::Collapse, f);
            if (--o.cooldown < 1) {
                o.cooldown = fps_mul(1);
                ++o.step;
            }
            return;
        }
        case 8: {  // 0x1d6c4 knocked over -> still corpse
            const int f = seq(kSeqKnockedOver, o.step);
            if (f == 99) {
                ped_become_corpse(o, 0);
                return;
            }
            ped_draw(o, PedTable::KnockedOver, f);
            ++o.step;
            return;
        }
        case 9: {  // 0x1e9e8 sliding (zero-length sweep, as in state 3)
            ped_draw(o, PedTable::Flying, 0);
            WallHit hit;
            if (collide_sweep_block_walls(level_, o.x, o.y, 0, 0, o.z, hit)) {
                o.type = 2;
                o.state = 6;
                if (o.mission) ped_mission_count(o);
                o.cooldown = 0;
                o.step = 0;
                o.radius = 0;
                o.speed = 0;
                o.frame = 0;
            }
            return;
        }
        default: return;
    }
}

// player_hit_ped 0x1dcd4: the cab runs a ped over. The cab keeps its speed
// (only the derived speed word halves); there is no money or score penalty.
PedHitResult ObjectSystem::player_hit_ped(int slot, const CabState& cab) {
    GameObject& o = obj(slot);
    PedHitResult r;
    if (o.type == 11) {
        r.knockback = o.hp > 0;  // player_hit_knockback 0x142c8 (Player::hit_knockback)
        return r;
    }
    if (o.type == 1 || o.type == 2) return r;
    if (o.mission) ped_mission_count(o);
    ped_scream(o);
    r.hit = true;  // player_bump_start(0)
    o.step = 0;
    o.heading = cab.heading16 >> 4;
    o.radius = 0;
    const int spd = s16(cab.speed);
    if (o.special || o.type == 3 || o.type == 10 || o.type == 4) {  // dragged under
        o.speed = spd >> 3;
        o.state = 2;
    } else if (spd < 181) {
        if ((rand_.next() & 1) == 0) {  // thrown
            o.state = 3;
            o.speed = (spd >> 3) + 32;
        } else {  // flies up
            o.state = 7;
            o.variant = -fps_mul(3 + (rand_.next() & 1));
            o.speed = (spd >> 3) + 16 + rand_.next() % 8;
        }
        r.splats = 3;  // windscreen_splat_spawn(1, -1) x3, from the cab's side
    } else {  // fast: straight under the cab
        o.state = 2;
        o.speed = spd < 0 ? -1 : 0;
    }
    o.type = 2;
    return r;
}

// collide_street_objects 0x15658, class 4: a vehicle hits a ped.
void ObjectSystem::ped_hit_by_vehicle(GameObject& v, GameObject& p) {
    if (p.type == 11 || p.type == 12) {  // the boss and the bomber destroy the vehicle
        vehicle_destroy(v);
        return;
    }
    ped_scream(p);
    p.type = 2;
    p.step = 0;
    p.state = 3;  // thrown (it keeps its collision box)
    p.heading = v.heading;
    p.z += 5;
    p.speed = v.speed + 24;
    v.speed = 0;
}

}  // namespace q
