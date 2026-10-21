#include "game/objects.h"

#include <algorithm>
#include <cstdlib>

#include "world/collision.h"
#include "world/fixed.h"

namespace q {
namespace {

// probe_seq 0x860b4: the probe column, read after incrementing the index; 99
// resets it (so the effective sequence is entries 1..21).
constexpr std::array<int, 22> kProbeSeq = {2, 2, 2, 1, 2, 3, 2, 2, 1, 2, 3, 1, 2, 2, 2, 1, 0, 3, 2, 3, 1, 99};
// probe_off 0x86064 [q/90][column]: a row of 5 cells, 5 cells ahead.
constexpr int kProbeOff[4][5][2] = {
    {{-2, 5}, {-1, 5}, {0, 5}, {1, 5}, {2, 5}},
    {{5, -2}, {5, -1}, {5, 0}, {5, 1}, {5, 2}},
    {{-2, -5}, {-1, -5}, {0, -5}, {1, -5}, {2, -5}},
    {{-5, -2}, {-5, -1}, {-5, 0}, {-5, 1}, {-5, 2}},
};
// The stray probe (column 99) reads past the table, at 0x861f0 + 20*(q/90).
constexpr int kProbeStray[4][2] = {{3, 10}, {0, 1}, {3, 2}, {1, 2}};

// Road-walk steps (0x86164), by direction / 90.
constexpr int kStep[4][2] = {{0, 512}, {512, 0}, {0, -512}, {-512, 0}};

// lane_tab 0x88c50
constexpr int kLaneTab[3] = {0x100, 0x170, 0x90};

// Map-tag spawn table 0x85d64 (fn, variant), reduced to what the port runs.
enum class TagKind : uint8_t { None, Wreck, ParkedArmed, Parked, Blimp, HoverFlyer, Toilet, Ped, Molotov, Street };
struct TagEntry { TagKind kind; int variant; };
TagEntry tag_entry(int tag) {
    // The variant words (+4 of each 12-byte record).
    static constexpr int kVar[64] = {0, 0, 1, 2, 0, 1, 2, 0, 1, 2, 0, 1, 2, 0, 1, 2, -1, -2, -3, 0, 0, 0, 1,
                                     0, 0, 0, 1, 0, 1, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1,
                                     0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    switch (tag) {
        case 33: return {TagKind::Wreck, 0};        // 0x1788c
        case 34: return {TagKind::ParkedArmed, 0};  // 0x177ac
        case 35: return {TagKind::Parked, 0};       // 0x17920
        case 38: return {TagKind::Blimp, 0};        // 0x49894
        case 48: return {TagKind::HoverFlyer, 0};   // 0x48cd4
        case 54: return {TagKind::Toilet, 0};       // 0x4e574
        case 39: return {TagKind::Molotov, 0};      // 0x4d0e8: the rooftop molotov thrower
        // Peds and the two ped generators (§5.8; peds.cpp)
        case 31: case 42: return {TagKind::Ped, 0};
        case 32: case 45: return {TagKind::Ped, 1};
        case 36: case 37: case 40: case 41: case 43: case 44: case 60: case 61: case 62: case 63:
            return {TagKind::Ped, 0};
        // The drones and launchers (street_objects.cpp)
        case 50: case 51: case 53: case 55: return {TagKind::Street, kVar[tag]};
        default:
            // Tags 1..30: the street hazards (street_objects.cpp). 46, 47, 49,
            // 52 and 56..59 have no function (56..59 are gate keys, maps.md).
            if (tag >= 1 && tag <= 30) return {TagKind::Street, kVar[tag]};
            return {TagKind::None, 0};
    }
}

// oneway_dir_kcity 0x1a3f8 / oneway_dir_city 0x1a44c
int oneway_dir_kcity(int block) {
    switch (block) {
        case 0x39: case 0x3b: case 0x3d: case 0x3f: case 0x41: case 0x55: case 0x57: case 0x73: return 90;
        default: return 270;
    }
}
int oneway_dir_city(int block) { return (block == 0x27 || block == 0x29 || block == 0x2b || block == 0x32) ? 270 : 90; }

}  // namespace

ViewPoint view_xform(int view_heading16, int cx, int cy, int px, int py) {
    SinCos sc = sincos16(view_heading16);
    int dx = px - cx, dy = py - cy;
    return {static_cast<int16_t>(-static_cast<int16_t>((dx * sc.c - dy * sc.s) >> 11)),
            static_cast<int16_t>((dy * sc.c + dx * sc.s) >> 11)};
}

ObjectSystem::ObjectSystem(const Level& level, const EnemyTables& enemy, const ActorArt& art)
    : level_(level), enemy_(enemy), art_(art), city_(level.city) {
    cell_spawned_.assign(static_cast<size_t>(level_.map.width) * static_cast<size_t>(level_.map.height), 0);
    level_start();
}

int ObjectSystem::fps_div(int i) const { return i <= 0 ? 0 : std::max(1, i * 12 / kFps); }
int ObjectSystem::fps_mul(int i) const { return std::max(1, i * kFps / 12); }

void ObjectSystem::level_start() {
    // obj_clear_all 0x32a20, then level_spawn_core_objects: slots 10..29 idle.
    // A port zeroes the records (§9.1); the cell flags start clear.
    for (auto& o : objects_) o = GameObject{};
    respawned_.fill(true);
    for (int i = 0; i < kPoolSize; ++i) obj(kPoolFirst + i).think = Think::StreetIdle;
    // The fixed slots: particles, animated textures and smoke puffs after the
    // player (their lists live in ObjectSystem; the renderer animates the
    // textures), the render and cockpit thinks at 48 and 49.
    for (int s : {0, 1, 2, 3, 48, 49}) obj(s).think = Think::System;  // (0: the player, run by Player)
    std::fill(cell_spawned_.begin(), cell_spawned_.end(), uint8_t{0});
    hitflash_.fill(0);
    draw_list_.clear();
    draw_slot_.clear();
    phase_ = 0;
    periodic_timer_ = 0;
    // The inventory belongs to the game, not the level; the weapon globals restart.
    const Inventory inv = weapons_.inv;
    weapons_ = WeaponState{};
    weapons_.inv = inv;
    impacts_.fill(Impact{});
    splats_.fill(Splat{});
    particles_.fill(Particle{});
    puffs_.fill(Puff{});
    player_ops_.clear();
    screen_sprites_.clear();
    hud_blits_.clear();
    white_flash_ = false;
}

int ObjectSystem::cell_index(int x, int y) const {
    int cx = x >> 9, cy = y >> 9;
    if (cx < 0 || cy < 0 || cx >= level_.map.width || cy >= level_.map.height) return -1;
    return cy * level_.map.width + cx;
}

// Map lookups are not bounds-checked in the original; off-map cells read as 0 (§2.2).
int ObjectSystem::block_at(int x, int y) const { return level_.map.at(x >> 9, y >> 9).block(); }

void ObjectSystem::lookup_cell(int x, int y) {
    cur_block_ = block_at(x, y);
    cur_road_ = level_.road_type[static_cast<size_t>(cur_block_)];
}

bool ObjectSystem::far_from_cab(const GameObject& o, const CabState& cab, int lim) const {
    int dcx = (cab.x >> 9) - (o.x >> 9), dcy = (cab.y >> 9) - (o.y >> 9);
    return std::abs(dcx) > lim || std::abs(dcy) > lim;
}

bool ObjectSystem::overlaps_cab(const GameObject& o, int cab_x, int cab_y, int cab_z) {
    auto overlap = [](int a0, int a1, int b0, int b1) { return a0 <= b1 && b0 <= a1; };
    return overlap(o.x - o.radius, o.x + o.radius, cab_x - 32, cab_x + 32) &&
           overlap(o.y - o.radius, o.y + o.radius, cab_y - 32, cab_y + 32) &&
           overlap(o.z - o.half_height, o.z + o.half_height, cab_z - 10, cab_z + 10);
}

// obj_despawn_release_cell 0x19e58: the tag may fire again; the slot is free
// once the idle think has run (next frame).
void ObjectSystem::release(int slot) {
    GameObject& o = obj(slot);
    mark_respawned(slot);
    if (o.tag_cell >= 0) cell_spawned_[static_cast<size_t>(o.tag_cell)] = 0;
    o.tag_cell = -1;
    o.think = Think::StreetIdle;
}

// A loaded game (save_format_spec §4.5): the records came from the save, the
// map was reloaded (no "spawned" bits: a live tag object can spawn a second
// copy, as in the original), and what the original leaves stale or resets
// at level start restarts here (§3.5: hitflash, spawner phase, effects).
void ObjectSystem::load_reset() {
    respawned_.fill(false);
    std::fill(cell_spawned_.begin(), cell_spawned_.end(), uint8_t{0});
    hitflash_.fill(0);
    draw_list_.clear();
    draw_slot_.clear();
    phase_ = 0;
    periodic_timer_ = 0;
    impacts_.fill(Impact{});
    splats_.fill(Splat{});
    particles_.fill(Particle{});
    puffs_.fill(Puff{});
    player_ops_.clear();
    screen_sprites_.clear();
    hud_blits_.clear();
    white_flash_ = false;
}

// ---------------------------------------------------------------------------
// Frame

void ObjectSystem::spawn_dispatch(const CabState& cab) {
    if (!cab.driving || city_ >= kEnemyLevels) return;  // SCITY never spawns
    if (++phase_ > 4) phase_ = 0;
    // (nullsub_52fdc.) The scripted missions of PCITY stop all spawning, and
    // the fly boss stops it in JCITY and WCITY (quirk 11: fare peds too).
    const int ms = game_->mission_state;
    if (city_ == 2 && (ms == 1 || ms == 5 || ms == 6 || ms == 8 || ms == 9 || ms == 10 || ms == 11)) return;
    if ((city_ == 3 || city_ == 4) && ms == 5) return;
    if ((city_ == 2 || city_ == 3) && cab.anim_tick) {
        if (--periodic_timer_ <= 0) {
            periodic_timer_ = 40;
            // TODO(flying AI): enemy_spawn_periodic 0x48a40 (a spinner 2048 units
            // from the cab). Not spawned until state 22 is ported, or the
            // hovering spinners would fill the pool.
        }
    }
    switch (phase_) {
        case 0:
            pick_probe_cell(cab);
            spawn_trigger_zones();
            break;
        case 1:
        case 4:
            pick_probe_cell(cab);
            map_tag_spawn();
            break;
        case 2: spawn_ambient_enemy(cab); break;
        case 3: spawn_ambient_peds(cab); break;  // pool indices 10..19
        default: break;
    }
}

void ObjectSystem::run_objects(const CabState& cab) {
    draw_list_.clear();
    draw_slot_.clear();
    player_ops_.clear();
    screen_sprites_.clear();
    white_flash_ = false;
    uzi_arm_ = UziArm{};
    spawn_cab_ = &cab;
    last_cab_ = cab;
    // Per-frame counters of player_think that the actors read.
    if (horn_timer_ > 0) --horn_timer_;
    if (cab.anim_tick) {
        if (++fire_ctr_a_ > 5) fire_ctr_a_ = 0;
        if (++fire_ctr_b_ > 5) fire_ctr_b_ = 0;
    }
    // cockpit_overlay_think (slot 49) queues the impact billboards after the
    // render of its frame, so they show in the next one: running that part
    // first here is the same thing.
    draw_owner_ = 49;
    cockpit_overlay_world();
    for (int s = 1; s < kSlots; ++s) {  // slot 0 (the player) ran in Player::step
        draw_owner_ = s;
        if (s == 1) particles_think();
        else if (s == 3) puffs_think(cab);
        else run_slot(s, cab);
    }
    // Slot 48 (render_view_cells) renders with the fog the thinks left, and
    // its walls reset it to 110 (renderer_spec §4.1).
    render_fog_ = fog_;
    fog_ = 110;
    cockpit_overlay_screen(cab);  // slot 49: splats and side-gun flashes into the view
    draw_owner_ = -1;
    spawn_cab_ = nullptr;
}

void ObjectSystem::run_slot(int s, const CabState& cab) {
    switch (obj(s).think) {
        case Think::StreetIdle: obj(s).state = 0; break;  // street_slot_idle 0x4c640
        case Think::TagInit: run_tag_init(s); break;
        case Think::Vehicle: vehicle_think(s, cab); break;
        case Think::Ped: ped_think(s, cab); break;
        case Think::PedStander: ped_spawn_stander(s); break;
        case Think::PedPavement: ped_spawn_pavement_walker(s); break;
        case Think::PedWalker: ped_spawn_walker(s); break;
        case Think::DropperGen: dropper_gen_think(s, cab); break;
        case Think::JumperGen: jumper_gen_think(s, cab); break;
        case Think::Free: case Think::System: break;
        case Think::Opaque:  // a loaded object the port cannot run (save_format_spec §4.4)
            if (s >= kPoolFirst && s < kPoolFirst + kPoolSize) tag_stub_think(s, cab);
            else kill(s);
            break;
        case Think::ScreenFlash: case Think::PaletteReload: case Think::FogDecay:
        case Think::Explosion: case Think::ExplosionB: case Think::ExplosionRelease:
        case Think::ExplosionInFace: case Think::ExplosionC:
            run_effect(s, cab);
            break;
        case Think::EnemyTracer: case Think::Fireball: case Think::EnemyMissile: case Think::DroppedMine:
        case Think::WalkingMine: case Think::PlasmaShell: case Think::ThrownObject: case Think::CityTurret:
        case Think::CitygunBullet: case Think::MissileGun: case Think::MolotovThrower:
            run_enemy_weapon(s, cab);
            break;
        case Think::Disc: case Think::HangBomb: case Think::Balloon: case Think::Barrel: case Think::Spikes:
        case Think::Launcher: case Think::Drone: case Think::DroneBomb:
            run_street_object(s, cab);
            break;
        case Think::TossedPackage: case Think::RandomExplosions: case Think::MobSpawner: case Think::ToiletSpawner:
        case Think::ToiletInit: case Think::Toilet:
            run_mission_actor(s, cab);
            break;
        default: run_player_weapon(s, cab); break;
    }
}

// The end of the main loop's frame: hud_update's ammo digits (hud_draw_weapon
// 0x2ed70, mode 2 only), the firing-animation state of cockpit_indicators_draw
// 0x143f0, and obj_hitflash_decay 0x14a30.
void ObjectSystem::end_frame() {
    if (last_cab_.hud_forward()) {
        weapons_.ammo_red = weapons_.ammo_flash > 0;
        if (weapons_.ammo_flash > 0) --weapons_.ammo_flash;
    }
    cockpit_indicators(last_cab_);
    for (int& h : hitflash_) h = std::min(h + 1, 4);
    game_->clock_frame();  // game_clock_update 0x30888 (the main loop's clock)
}

int ObjectSystem::count_projectiles() const {
    int n = 0;
    for (int s = kGroup2First; s <= kGroup2Last; ++s) n += obj(s).think != Think::Free;
    return n;
}

int ObjectSystem::count_vehicles() const {
    int n = 0;
    for (int i = 0; i < kPoolSize; ++i) {
        const GameObject& o = obj(kPoolFirst + i);
        if (o.think == Think::Vehicle && o.state != 0) ++n;
    }
    return n;
}

int ObjectSystem::count_peds() const {
    int n = 0;
    for (int i = 0; i < kPoolSize; ++i) {
        const GameObject& o = obj(kPoolFirst + i);
        if (o.think == Think::Ped && o.state != 0) ++n;
    }
    return n;
}

// hud_draw_radar 0x2ebec: street slots with state not 0 or 3, class 3 or a
// class-4 ped in state 2.
std::vector<RadarBlip> ObjectSystem::radar_blips(const CabState& cab) const {
    std::vector<RadarBlip> out;
    for (int i = 0; i < kPoolSize; ++i) {
        const GameObject& o = obj(kPoolFirst + i);
        if (o.state == 0 || o.state == 3) continue;
        if (!(o.cls == 3 || (o.cls == 4 && o.state == 2))) continue;
        ViewPoint v = view_xform(cab.view_heading16, cab.x, cab.y, o.x, o.y);
        BlipKind k = o.cls == 4 ? BlipKind::Pedestrian : o.type == 11 ? BlipKind::Spinner : BlipKind::Vehicle;
        out.push_back({v.x, v.z, k});
    }
    return out;
}

// ---------------------------------------------------------------------------
// Draw list (drawlist_add 0x412e0 / drawlist_add_ex 0x4138c): at most 40
// entries per frame, the rest silently dropped.

void ObjectSystem::draw_single(const SpriteBank* bank, int frame, int x, int y, int z, int size, int tint) {
    if (static_cast<int>(draw_list_.size()) >= kMaxDrawEntries) return;
    RenderActor a;
    a.x = x;
    a.y = y;
    a.z = z;
    a.size = size;
    a.bank = bank;
    a.frame = frame;
    a.tint = tint;
    draw_list_.push_back(a);
    draw_slot_.push_back(draw_owner_);
}

void ObjectSystem::draw_parts(const PartList& list, bool mirror, int x, int y, int z, int size, int tint) {
    if (static_cast<int>(draw_list_.size()) >= kMaxDrawEntries) return;
    RenderActor a;
    a.x = x;
    a.y = y;
    a.z = z;
    a.size = size;
    a.mirror = mirror;
    a.tint = tint;
    a.nparts = list.n;
    for (int i = 0; i < list.n && i < 2; ++i) {
        const ArtPart& p = list.parts[static_cast<size_t>(i)];
        a.parts[static_cast<size_t>(i)] = {art_.bank(p.set), p.frame, p.dx, p.dy};
    }
    draw_list_.push_back(a);
    draw_slot_.push_back(draw_owner_);
}

// ---------------------------------------------------------------------------
// Probe cell and map tags (§2.2, §2.3)

void ObjectSystem::pick_probe_cell(const CabState& cab) {
    view_q_ = heading_quantize4(cab.view_heading16) / 16;
    int c = kProbeSeq[static_cast<size_t>(++probe_idx_)];
    if (c == 99) probe_idx_ = 0;
    size_t q = static_cast<size_t>(view_q_ / 90);
    int dx = c == 99 ? kProbeStray[q][0] : kProbeOff[q][static_cast<size_t>(c)][0];
    int dy = c == 99 ? kProbeStray[q][1] : kProbeOff[q][static_cast<size_t>(c)][1];
    probe_x_ = cab.x + dx * 512;
    probe_y_ = cab.y + dy * 512;
    lookup_cell(probe_x_, probe_y_);
    probe_x_ &= ~0x1FF;
    probe_y_ &= ~0x1FF;
}

void ObjectSystem::map_tag_spawn() {
    int ci = cell_index(probe_x_, probe_y_);
    if (ci < 0) return;  // off the map: tag 0
    int tag = level_.map.cells[static_cast<size_t>(ci)].tag();
    if (tag == 0 || cell_spawned_[static_cast<size_t>(ci)]) return;
    TagEntry e = tag_entry(tag);
    if (e.kind == TagKind::None) return;  // fn == 0: nothing happens
    for (int i = 0; i < kPoolSize; ++i) {
        int s = kPoolFirst + i;
        if (obj(s).state != 0) continue;
        GameObject& o = obj(s);
        o = GameObject{};  // the original keeps stale fields; a port zeroes (§1.1)
        mark_respawned(s);
        o.think = Think::TagInit;
        o.tag = tag;
        o.tag_cell = ci;
        o.cls = -1;
        o.x = probe_x_;
        o.y = probe_y_;
        o.variant = e.variant;
        o.state = 1;
        cell_spawned_[static_cast<size_t>(ci)] = 1;
        return;
    }
}

// The init functions of the map-tag table (§3.4). They run in the frame the
// tag fired, from the slot's own think.
void ObjectSystem::run_tag_init(int slot) {
    GameObject& o = obj(slot);
    switch (tag_entry(o.tag).kind) {
        case TagKind::Wreck: {  // 0x1788c: burnt-out wreck, never moves
            o.x += rand_.next() + 0x80;
            o.y += rand_.next() + 0x80;
            o.z = 0;
            o.frame = 12;  // explosion finished
            spawn_init(slot, 0, 0, 3);
            clear_motion_fields(o);
            break;
        }
        case TagKind::ParkedArmed: {  // 0x177ac: parked across the road, still shoots (state 14)
            static constexpr int kGroup[5] = {1, 1, 0, 3, 1};  // 0x842c6
            spawn_init(slot, kGroup[city_], 3, 14);
            clear_motion_fields(o);
            lookup_cell(o.x, o.y);
            o.x += 0x100;
            o.y += 0x100;
            // word[0x842b2 + 12*(road-1)]: rt 1 -> 270, rt 2 -> 0, rt 3 -> 0, rt 4 -> 3
            // (the table's x/y words are ignored; other road types read beyond it).
            static constexpr int kHeading[6] = {270, 0, 0, 3, 5, 5};
            int h = (cur_road_ >= 1 && cur_road_ <= 6) ? kHeading[cur_road_ - 1] : 0;
            o.heading = o.target_heading = o.lane_dir = h;
            clear_motion_fields(o);
            break;
        }
        case TagKind::Parked: {  // 0x17920: parked, random heading 0..255 (state 11)
            static constexpr int kGroups[5][2] = {{4, 5}, {1, 3}, {0, 3}, {1, 2}, {4, 5}};  // 0x842d0
            lookup_cell(o.x, o.y);
            int g = kGroups[city_][rand_.next() & 1];
            int variant = rand_.next() % 4;
            o.y += 0x100;
            o.x += 0x100;
            o.heading = rand_.next();
            o.target_heading = o.heading;
            spawn_init(slot, g, variant, 11);
            clear_motion_fields(o);
            break;
        }
        case TagKind::Blimp: {  // 0x49894: blimp / flyer at z -220 (state 22)
            static constexpr int kGroup[5] = {6, 6, 5, 4, 0};  // 0x8b4ec
            o.x += 0x100;
            o.y += 0x100;
            spawn_init(slot, kGroup[city_], 0, 22);
            clear_motion_fields(o);
            o.z = -220;
            o.target_speed = 0;
            o.speed = 0;
            o.tint = 5;
            o.target_heading = 0;
            o.size = 0x400;
            break;
        }
        case TagKind::HoverFlyer: {  // 0x48cd4: hovering flyer of group 5 at z -120 (state 22)
            spawn_init(slot, 5, 0, 22);
            clear_motion_fields(o);
            o.heading = o.target_heading = o.lane_dir = 0;
            o.target_speed = 0;
            o.tint = 2;
            o.attack_mode = 0;
            o.x += 0x100;
            o.y += 0x100;
            o.z = -120;
            // (variant 1 sets a home cell; dead code, tag 48 has variant 0)
            break;
        }
        case TagKind::Ped:
            run_ped_tag_init(slot);  // (the fare spawner keeps this think until fares are on)
            break;
        case TagKind::Molotov: {  // 0x4d0e8 (actors_spec §6.3): invisible, on the kerb, throws across the road
            lookup_cell(o.x, o.y);
            const int rt = cur_road_;
            if (rt != 1 && (rt & 2)) { release(slot); break; }
            o.z = -60;
            o.variant = -8 - rand_.next() % 6;          // +0x34: the molotov's vz
            o.speed = (rand_.next() % 4) * 4 + 28;      // +0x4c
            o.cooldown = fps_mul(1);                    // +0x32
            const int r = rand_.next() & 1;
            if (rt == 1) {
                o.y += 128;
                if (r) { o.x += 64; o.lane_dir = 90; } else { o.x += 448; o.lane_dir = 270; }
            } else {
                o.x += 128;
                if (r) { o.y += 64; o.lane_dir = 0; } else { o.y += 448; o.lane_dir = 180; }
            }
            o.think = Think::MolotovThrower;
            o.state = 1;
            o.cls = 2;
            o.turret_target = 30;  // +0x36
            break;
        }
        case TagKind::Toilet:  // 0x4e574: frees itself outside PCITY (mission_actors.cpp)
            o.think = Think::ToiletInit;
            toilet_think(slot, *spawn_cab_);
            break;
        case TagKind::Street:  // the hazards, launchers and drones (street_objects.cpp)
            run_street_tag_init(slot);
            break;
        default: release(slot); break;  // (no init function: the spawner never gets here)
    }
}

// A loaded record whose think the port does not run, in a street slot: it
// holds the slot until the cab is out of range (obj_far_from_player 0x2569c).
void ObjectSystem::tag_stub_think(int slot, const CabState& cab) {
    if (far_from_cab(obj(slot), cab, 5)) release(slot);
}

// ---------------------------------------------------------------------------
// Ambient road traffic (§3.2, §3.3)

void ObjectSystem::spawn_ambient_enemy(const CabState& cab) {  // 0x259ac
    for (int i = 0; i < 10; ++i) {  // pool indices 0..9 only
        int s = kPoolFirst + i;
        if (obj(s).state == 0) {
            spawn_slot_ = s;  // enemy_spawn_ambient 0x16f20
            int dir = spawn_pick_dir(cab);
            spawn_on_road(dir, cab);
            return;
        }
    }
}

int ObjectSystem::spawn_pick_dir(const CabState& cab) {  // 0x16f38
    lookup_cell(cab.x, cab.y);
    special_lane_blocks(cur_block_, spawn_kc_, spawn_c0_);  // oneway_flags_update for the cab's block
    int c = spawn_rr_, ret;
    if (spawn_kc_ || spawn_c0_) {
        c = (c + 1) & 3;
        int a = spawn_kc_ ? oneway_dir_kcity(cur_block_) : oneway_dir_city(cur_block_);
        int opp = a == 90 ? 270 : 90;
        int h;
        if (a == view_q_) {
            if (c == 0 || c == 2) { h = a; ret = a; }
            else if (c == 1) { h = a; ret = opp; }
            else { h = opp; ret = a; }
        } else {
            if (c == 0 || c == 2) { h = a; ret = opp; }
            else if (c == 1) { h = opp; ret = a; }
            else { h = opp; ret = opp; }
        }
        want_heading_ = h;
    } else if (spawn_alt_ == 0) {
        spawn_alt_ = 1;
        ret = view_q_;  // every second attempt: straight ahead
    } else {
        ret = c * 90;  // otherwise cycle N, E, S, W
        c = (c + 1) & 3;
        spawn_alt_ = 0;
    }
    spawn_rr_ = c;
    return ret;
}

// road_walk_cells 0x25a3c: follow COLLDAT roads from the cab for `steps` cells.
int ObjectSystem::road_walk_cells(int dir, int steps, const CabState& cab) {
    int x = cab.x, y = cab.y;
    for (int i = 0; i < steps; ++i) {
        lookup_cell(x, y);
        const int t = cur_road_;
        if (t > 17) return -1;
        const int k = dir / 90;  // C division: dir -1 gives 0
        switch (t) {
            case 0:
                if (i > 3) return -1;  // void is tolerated for the first 4 cells
                break;
            case 1:
                if (dir == 270 || dir == 90) dir = (rand_.next() % 2 == 0) ? 0 : 180;
                break;
            case 2:
                if (dir == 180 || dir == 0) dir = (rand_.next() & 1) == 0 ? 90 : 270;
                break;
            case 3: {
                int r = rand_.next() % 3;
                if (r < 2) dir = junction(3, k * 90, r);
                break;
            }
            case 4: case 5: case 6: case 7:
                dir = junction(t, k * 90, 0);  // may become -1
                break;
            case 8: case 9: case 10: case 11: {
                int r = rand_.next() % 2;
                int a = junction(t, k * 90, 0), b = junction(t, k * 90, 1);
                if (a == -1 || b == -1) {
                    if (r == 0) dir = a;
                } else {
                    dir = r ? b : a;
                }
                break;
            }
            case 16: return -1;
            default:  // 12..15, 17: junction-like after the first 3 cells
                if (i > 2) {
                    int r = rand_.next() % 3;
                    if (r < 2) dir = junction(3, k * 90, r);
                }
                break;
        }
        size_t kk = static_cast<size_t>(std::clamp(dir / 90, 0, 3));
        x += kStep[kk][0];
        y += kStep[kk][1];
    }
    probe_x_ = x;  // spawn_x / spawn_y share the probe globals
    probe_y_ = y;
    return 0;
}

void ObjectSystem::spawn_on_road(int dir, const CabState& cab) {  // enemy_spawn_on_road 0x170d8
    if (road_walk_cells(dir, 5, cab) == -1) return;
    lookup_cell(probe_x_, probe_y_);
    int t = level_.spawn_mask[static_cast<size_t>(cur_block_)];
    if (t == 0 || t == 2) return;  // vehicles need TRIGDAT bit 0
    GameObject& o = obj(spawn_slot_);
    probe_x_ &= ~0x1FF;
    probe_y_ &= ~0x1FF;
    o.x = probe_x_;
    o.y = probe_y_;
    spawn_place_lane(dir, cab);
    // A failed spawn leaves the idle slot with the moved position, like the original.
    if (vehicle_box_overlap_any(spawn_slot_, o.x, o.y, 0x180, 0x180) != -1) return;
    // Zero the stale fields of the previous occupant (§1.1), keeping what was just placed.
    GameObject fresh;
    fresh.think = o.think;
    fresh.x = o.x;
    fresh.y = o.y;
    fresh.lane = o.lane;
    fresh.lane_dir = o.lane_dir;
    fresh.heading = o.heading;
    fresh.target_heading = o.target_heading;
    o = fresh;
    mark_respawned(spawn_slot_);
    pick_group();
    int variant = rand_.next() % 4;
    clear_motion_fields(o);
    spawn_init(spawn_slot_, group_, variant, 2);
}

void ObjectSystem::spawn_place_lane(int dir, const CabState& cab) {  // 0x171f8
    GameObject& o = obj(spawn_slot_);
    if (spawn_kc_ || spawn_c0_) {
        // One-way multi-lane carriageways (flags of the CAB's block; direction of the spawn cell's block).
        int a = spawn_kc_ ? oneway_dir_kcity(cur_block_) : oneway_dir_city(cur_block_);
        if (a != want_heading_) o.y += a == 270 ? 0x200 : -0x200;  // the parallel carriageway
        o.x += 0x100;
        int lane = spawn_c0_ ? (rand_.next() & 1) + 1 : rand_.next() % 3;
        o.lane = kLaneTab[lane];
        o.y += kLaneTab[lane];
        o.lane_dir = o.target_heading = o.heading = want_heading_;
        return;
    }
    // Two-way roads: towards the cab, or either way when the spawn was straight ahead.
    int toward = probe_y_ < cab.y ? 0 : 180, away = 180 - toward;
    if (cur_road_ == 2) {  // E-W
        toward = probe_x_ < cab.x ? 90 : 270;
        away = toward == 90 ? 270 : 90;
    }
    int h = toward;
    if (dir == view_q_) h = (rand_.next() % 2) ? toward : away;
    switch (h) {
        case 0: o.x += 0xB0; o.y += 0x100; break;
        case 180: o.x += 0x150; o.y += 0x100; break;
        case 270: o.y += 0xB0; o.x += 0x100; break;
        default: o.y += 0x150; o.x += 0x100; break;
    }
    o.lane_dir = o.target_heading = o.heading = h;
    o.lane = 0;
}

// vehicle_box_overlap_any 0x26b58 (closed intervals).
int ObjectSystem::vehicle_box_overlap_any(int self, int x, int y, int w, int h) const {
    for (int i = 0; i < kPoolSize; ++i) {
        int s = kPoolFirst + i;
        const GameObject& o = obj(s);
        if (s == self || o.state == 0 || o.cls != 3 || o.radius == 0) continue;
        int r = o.radius;
        if (x - w <= o.x + r && o.x - r <= x + w && y - h <= o.y + r && o.y - r <= y + h) return s;
    }
    return -1;
}

void ObjectSystem::pick_group() {  // enemy_pick_group 0x17a18
    const auto& types = enemy_.type[static_cast<size_t>(city_)];
    const auto& conds = enemy_.cond[static_cast<size_t>(city_)];
    for (int guard = 0; guard < 64; ++guard) {  // the original loops forever; every level has a cond-3 group
        if (++group_rr_ == 7) group_rr_ = 0;
        if (types[static_cast<size_t>(group_rr_)] == kNoVehicleType) continue;
        int c = conds[static_cast<size_t>(group_rr_)];
        if (c == 3) break;
        bool ok = (cur_road_ >= 1 && cur_road_ <= 11) ? c == 1 : c == 2;
        if (ok) break;
    }
    group_ = group_rr_;
}

void ObjectSystem::clear_motion_fields(GameObject& o) {  // enemy_clear_motion_fields 0x174ec
    o.vx = o.vy = 0;
    o.junction_latch = o.last_block = o.fire_step = 0;
    o.turret_target = o.flyer_step = o.fall = o.vz = 0;
    o.speed = o.turn_sign = o.junction_phase = o.knock = 0;
    o.scratch60 = o.scratch62 = o.attack_mode = 0;
    o.vmode = 0;
    o.hit_cause = 0;
}

void ObjectSystem::spawn_init(int slot, int group, int variant, int state) {  // enemy_spawn_init 0x1759c
    GameObject& o = obj(slot);
    o.think = Think::Vehicle;
    o.cls = 3;
    o.mission = 0;
    o.state = state;
    o.tint = variant == 3 ? 0 : rand_.next() % 7 + 1;
    int t = enemy_.type[static_cast<size_t>(city_)][static_cast<size_t>(group)];
    if (t < 0 || t >= kVehicleTypes) t = 0;
    o.type = t;
    const VehicleTypeRecord& vr = enemy_.vehicles[static_cast<size_t>(t)];
    o.radius = vr.radius;
    o.z = lowest_ground(level_, o.x, o.y) + vr.hover - 25;  // get_ground_height 0x41594
    o.mass = vr.mass;
    o.size = vr.size;
    o.half_height = vr.half_height;
    o.group_index = group * 4 + variant;
    const GroupRecord& gr = enemy_.groups[static_cast<size_t>(city_)][static_cast<size_t>(o.group_index)];
    o.hp = gr.hp;
    o.target_speed = gr.speed + rand_.next() % 8;
    o.weapon_front = gr.weapon_front;
    o.weapon_rear = gr.weapon_rear;
}

}  // namespace q
