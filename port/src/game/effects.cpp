// The object table's shared weapon machinery and the effects
// (notes/weapons_spec.md §0, §2): obj_spawn, the street-pool hit test and
// projectile_move_and_hit, the movement helpers, explosions, impact puffs,
// debris particles, smoke puffs, the white screen flash, the windscreen
// splats and side-gun flashes of cockpit_overlay_think, and the state side of
// the cockpit's firing animations (cockpit_indicators_draw).

#include <algorithm>
#include <cstdlib>

#include "game/objects.h"
#include "game/weapons_internal.h"
#include "world/collision.h"
#include "world/fixed.h"

namespace q {

using namespace wpn;

namespace {

// Impact sequences 0x86fca / 0x86fce (EFFECTS frames), selected through
// 0x86fd4[(type*2 + sub)*3 + variant]: indices 0..11 the first, 12..14 the second.
constexpr int kImpactA[] = {6, 7, 8, 99};
constexpr int kImpactB[] = {9, 10, 11, 12, 99};

// Windscreen splat sequences 0x86fa4[type*3 + variant] (DAMAGE.SPR frames).
struct Seq {
    const int* f;
    int n;
};
constexpr int kSplat0[] = {28, 29, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 31, 32, 33, 99};
constexpr int kSplat1[] = {34, 35, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 36, 37, 38, 99};
constexpr int kSplat2[] = {39, 40, 41, 41, 41, 41, 41, 41, 41, 41, 41, 41, 41, 41, 41, 41, 41, 41, 41, 41, 41, 41, 42, 43, 99};
constexpr int kSplat3[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 99};
constexpr int kSplat4[] = {10, 11, 12, 13, 14, 15, 16, 99};
constexpr int kSplat5[] = {17, 18, 19, 20, 21, 22, 23, 99};
constexpr int kSplat6[] = {25, 25, 99};
constexpr int kSplat7[] = {26, 26, 99};
constexpr int kSplat8[] = {27, 27, 99};
constexpr const int* kSplatSeq[9] = {kSplat0, kSplat1, kSplat2, kSplat3, kSplat4, kSplat5, kSplat6, kSplat7, kSplat8};

// Firing-animation tables (cockpit_hud_spec §3.14).
constexpr int kFrontL1[14][2] = {{1, 0}, {0, 2}, {1, 0}, {0, 3}, {1, 0}, {0, 4}, {1, 0},
                                 {0, 5}, {1, 0}, {0, 6}, {1, 0}, {0, 7}, {1, 0}, {0, 4}};  // 0x841be
constexpr int kShotgunOff[6][2] = {{0, 0}, {30, 3}, {28, 3}, {-6, 0}, {-6, 0}, {-2, 0}};  // 0x841f6
constexpr int kFrontL3Flash[3] = {3, 4, 5};                                                // 0x841b8
constexpr int kMissileSeq[] = {0, 1, 2, 3, 0, 0, 0, 99};                                   // 0x8420e
constexpr int kOw21Seq[] = {1, 2, 1, 0, 0, 0, 99};                                         // 0x8421e
constexpr int kOw23Seq[] = {0, 1, 2, 1, 0, 0, 0, 99};                                      // 0x8422c

template <size_t N>
int at(const int (&t)[N], int i) {
    return (i >= 0 && static_cast<size_t>(i) < N) ? t[i] : 99;
}

}  // namespace

// SHOCKER HUD table 0x8423e (also read by weapons.cpp).
int shocker_hud_frame(int i) {
    if (i < 0 || i > 36) return -1;
    if (i < 12) return i & 1;
    if (i < 20) return i - 10;
    return i == 36 ? -1 : 0;
}

// ---------------------------------------------------------------------------
// Object table

// obj_spawn 0x32acc: the first free slot of the group (0 = slots 0..9,
// 2 = 30..49, -1 = any), or 0 when there is none. The original clears only
// +0x1c, so a new object inherits the slot's stale fields; the port zeroes
// the record (weapons_spec port checklist: no tint, the documented r/h, +0x70 = 0).
int ObjectSystem::obj_spawn(Think t, int group) {
    int first = 0, last = kSlots - 1;
    if (group == 0) last = 9;
    else if (group == 2) { first = kGroup2First; last = kGroup2Last; }
    for (int s = first; s <= last; ++s) {
        if (obj(s).think != Think::Free) continue;
        GameObject& o = obj(s);
        o = GameObject{};
        mark_respawned(s);
        o.think = t;
        o.tint = -1;
        return s;
    }
    return 0;
}

void ObjectSystem::kill(int slot) {  // obj_kill_self 0x32bc0
    GameObject& o = obj(slot);
    if (slot >= kPoolFirst && slot < kPoolFirst + kPoolSize) {
        release(slot);  // (street objects leave through the release path)
        return;
    }
    o.think = Think::Free;
    mark_respawned(slot);
}

// obj_find_colliding 0x26adc: the first street-pool object (state != 0,
// radius != 0, not self) whose box overlaps self's (closed intervals).
int ObjectSystem::find_colliding(int self) const {
    const GameObject& a = obj(self);
    for (int i = 0; i < kPoolSize; ++i) {
        const int s = kPoolFirst + i;
        if (s == self) continue;
        const GameObject& b = obj(s);
        if (b.state == 0 || b.radius == 0) continue;
        auto ov = [](int p, int rp, int q, int rq) { return p - rp <= q + rq && q - rq <= p + rp; };
        if (ov(a.x, a.radius, b.x, b.radius) && ov(a.y, a.radius, b.y, b.radius) &&
            ov(a.z, a.half_height, b.z, b.half_height))
            return s;
    }
    return -1;
}

// projectile_move_and_hit 0x2dd18 (k = weapon slot + 1). It does not move the
// object. The wall sweep is passed +v: collide_sweep_block_walls takes the
// motion to be -v, so the single-sided "front" test is reversed for
// projectiles (weapons_spec §2.1 facing quirk, kept).
int ObjectSystem::projectile_move_and_hit(int slot, int k) {
    GameObject& o = obj(slot);
    const int t = find_colliding(slot);
    if (t != -1) {
        take_weapon_damage(t, k);
        return 1;
    }
    WallHit hit;
    if (collide_sweep_block_walls(level_, o.x, o.y, o.vx, o.vy, o.z, hit)) {
        o.x = hit.hit_x;
        o.y = hit.hit_y;
        return 2;
    }
    return 0;
}

// The damage of the player's weapon in slot k-1 at its current level
// (word 0x925b2[8*idx]); the enemies' projectiles use it too (quirk §3.6).
int ObjectSystem::weapon_damage(int k) const {
    if (k < 1 || k > 6) return 0;
    const int idx = Inventory::record(k - 1, weapons_.inv.level[static_cast<size_t>(k - 1)]);
    return (idx >= 0 && idx < 30) ? economy_.weapons[static_cast<size_t>(idx)].damage : 0;
}

void ObjectSystem::take_weapon_damage(int t, int k) {  // enemy_take_weapon_damage 0x2e1f8
    GameObject& o = obj(t);
    o.hit_cause = k & 0xFF;
    o.hp = s16(o.hp - weapon_damage(k));
}

bool ObjectSystem::touches_player(const GameObject& o, const CabState& cab) const {  // 0x2694c
    return std::abs(o.x - cab.x) < 48 && std::abs(o.y - cab.y) < 48 && o.z >= -25;
}

void ObjectSystem::kill_count_dec(GameObject& o) {  // 0x20f44
    if (!o.mission) return;
    game_->mission_count = std::max(game_->mission_count - 1, 0);
    o.mission = 0;
}

// ---------------------------------------------------------------------------
// Movement helpers (weapons_spec §0)

void ObjectSystem::move_polar(GameObject& o, int a16, int i) {  // 0x2d67c
    set_velocity_polar(o, a16, i);
    o.x += o.vx;
    o.y += o.vy;
}

void ObjectSystem::set_velocity_raw(GameObject& o, int a16, int v) {  // 0x2d5ac
    SinCos sc = sincos16(a16);
    o.vx = s16((sc.s * std::abs(v)) >> 11);
    o.vy = s16((sc.c * std::abs(v)) >> 11);
}

void ObjectSystem::add_cab_velocity(GameObject& o, const CabState& cab) {  // 0x2dc4c
    o.x += cab.vx8 >> 3;
    o.y += cab.vy8 >> 3;
}

void ObjectSystem::place_from_cab(GameObject& o, const CabState& cab, int deg, int d) {  // 0x2d834
    SinCos sc = sincos16(wrap_angle(cab.heading16 + deg * 16));
    o.x = cab.x + ((sc.s * d) >> 11);
    o.y = cab.y + ((sc.c * d) >> 11);
}

void ObjectSystem::place_from_view(GameObject& o, const CabState& cab, int deg, int d) {  // 0x2d8e8
    SinCos sc = sincos16(wrap_angle(cab.view_heading16 + deg * 16));
    o.x = cab.x + ((sc.s * d) >> 11);
    o.y = cab.y + ((sc.c * d) >> 11);
}

void ObjectSystem::offset_polar(GameObject& o, int a16, int d) {  // 0x2d760
    SinCos sc = sincos16(wrap_angle(a16));
    o.x += (sc.s * d) >> 11;
    o.y += (sc.c * d) >> 11;
}

// obj_gravity_to_floor 0x24c34 (fall speed in +0x34): 1 on a hard landing.
int ObjectSystem::gravity_to_floor(GameObject& o, int off) {
    const int fl = floor_height_below(level_, o.x, o.y, o.z) + off;
    if (o.z < fl) {
        if (f34(o) < fps_mul(16)) ++f34(o);
        o.z += f34(o);
    }
    if (o.z > fl) {
        o.z = fl;
        if (f34(o) == fps_mul(16)) return 1;
        f34(o) = 0;
    }
    return 0;
}

int ObjectSystem::ground_height(int x, int y, int) const { return lowest_ground(level_, x, y); }  // 0x41594

void ObjectSystem::draw_part(ArtSet set, int frame, int dx, int dy, bool mirror, int x, int y, int z, int size) {
    PartList l{};
    l.n = 1;
    l.parts[0] = {set, static_cast<uint8_t>(frame), static_cast<int8_t>(dx), static_cast<int8_t>(dy)};
    draw_parts(l, mirror, x, y, z, size, -1);
}

// ---------------------------------------------------------------------------
// Impacts and windscreen effects (cockpit_overlay_think 0x2d114)

void ObjectSystem::impact_fx_spawn(int x, int y, int type, int sub, int variant, int z) {  // 0x2d2e0
    for (Impact& e : impacts_) {
        if (e.x != -1) continue;
        e.x = x;
        e.y = y;
        e.z = z;
        if (variant == -1) variant = rand_.next() % 3;
        const int i = (type * 2 + sub) * 3 + variant;
        e.seq = i >= 12 ? 1 : 0;  // (indices past 14 read garbage; none is used)
        e.step = 0;
        return;
    }
}

void ObjectSystem::cockpit_overlay_world() {
    for (Impact& e : impacts_) {
        if (e.x == -1) continue;
        const int f = e.seq ? at(kImpactB, e.step) : at(kImpactA, e.step);
        draw_single(art_.bank(ArtEffects), f, e.x, e.y, e.z, 0x100, -1);
        ++e.step;
        if ((e.seq ? at(kImpactB, e.step) : at(kImpactA, e.step)) == 99) e.x = -1;
    }
}

void ObjectSystem::windscreen_splat_spawn(int type, int variant) {  // 0x2cff0
    for (Splat& s : splats_) {
        if (s.x != -1) continue;
        if (variant == -1) variant = rand_.next() % 3;
        s.seq = std::clamp(type * 3 + variant, 0, 8);
        s.step = 0;
        s.timer = fps_mul(1);
        if (type != 2) {
            s.x = (rand_.next() % 100) * 2 + 40;
            s.y = rand_.next() % 60 + 70;
        } else {
            play_sound(0x14);  // RICOCHET
            s.x = rand_.next() % 200 + 60;
            s.y = 138;
        }
        return;
    }
}

void ObjectSystem::cockpit_overlay_screen(const CabState& cab) {
    for (Splat& s : splats_) {
        if (s.x == -1) continue;
        const int* q = kSplatSeq[static_cast<size_t>(s.seq)];
        if (cab.hud_forward()) screen_sprites_.push_back({ScreenSprite::Damage, q[s.step], s.x, s.y, true});
        if (--s.timer < 1) {
            s.timer = fps_mul(1);
            ++s.step;
        }
        if (q[s.step] == 99) s.x = -1;
    }
    WeaponState& w = weapons_;
    if (cab.hud_forward() || w.inv.level[Inventory::kSpecial] < 2) {
        if (w.flash_left) {
            w.flash_left = 0;
            screen_sprites_.push_back({ScreenSprite::Ow61, w.flash_left_frame, 32, 130, false});
        }
        if (w.flash_right) {
            w.flash_right = 0;
            screen_sprites_.push_back({ScreenSprite::Ow61, w.flash_right_frame + 6, 259, 130, false});
        }
    } else {
        uzi_side_draw(cab);
    }
}

// cockpit_uzi_side_draw 0x27258 (cockpit_hud_spec §2.3): in a side view with
// the uzi (special type >= 2) the gun sticks out of the window (UZISPR into
// the view buffer, mirrored on the right) and the arm (UZISPR2) lies on the
// door picture. While Space fires (word 0x938c4, set by special_gun_think)
// the gun steps through frames 0..2 and every wrap shows a muzzle flash.
void ObjectSystem::uzi_side_draw(const CabState& cab) {
    static constexpr int kGun[2][3][2] = {{{127, 130}, {128, 130}, {125, 131}},   // 0x86278 (F1)
                                          {{194, 130}, {193, 130}, {193, 131}}};  // 0x86284 (F3)
    static constexpr int kArm[2][2] = {{54, 156}, {182, 156}};                    // 0x86290: frames 0..2 / 3..5
    static constexpr int kFlash[2][3][2] = {{{159, 107}, {160, 105}, {159, 107}},  // 0x862a8
                                            {{161, 107}, {160, 105}, {161, 107}}}; // 0x862b4
    WeaponState& w = weapons_;
    const bool left = cab.look > 0;
    const size_t side = left ? 0 : 1;
    const int base = left ? 0 : 3;
    if (w.uzi_side == 0) {
        screen_sprites_.push_back({ScreenSprite::Uzi, 0, kGun[side][0][0], kGun[side][0][1], true, !left});
        uzi_arm_ = {base, kArm[side][0], kArm[side][1]};
        return;
    }
    if (++w.uzi_anim > 2) w.uzi_anim = 0;
    w.uzi_side = 0;
    const size_t a = static_cast<size_t>(w.uzi_anim);
    screen_sprites_.push_back({ScreenSprite::Uzi, w.uzi_anim, kGun[side][a][0], kGun[side][a][1], true, !left});
    uzi_arm_ = {w.uzi_anim + base, kArm[side][0], kArm[side][1]};
    if (w.uzi_anim == 0) {
        if (++w.uzi_flash > 2) w.uzi_flash = 0;
        const size_t m = static_cast<size_t>(w.uzi_flash);
        screen_sprites_.push_back({ScreenSprite::Uzi, 3 + w.uzi_flash, kFlash[side][m][0], kFlash[side][m][1], true, !left});
    }
}

// ---------------------------------------------------------------------------
// Explosions (§2.3)

void ObjectSystem::explode(int slot, Think t) {
    GameObject& o = obj(slot);
    o.frame = 0;
    o.think = t;
}

void ObjectSystem::spawn_explosion_at(const GameObject& src, int size, int z, bool silent) {
    const int s = obj_spawn(Think::Explosion, 2);
    if (!s) return;
    GameObject& e = obj(s);
    e.x = src.x;
    e.y = src.y;
    e.z = z;
    e.size = size;
    e.frame = 0;
    if (silent) f21(e) = 99;
}

void ObjectSystem::run_effect(int slot, const CabState& cab) {
    GameObject& o = obj(slot);
    // The common prologue: no longer shootable; the sound once, unless +0x21
    // is 99 (muzzle flashes). The 0x291 marker is never cleared, but the port
    // zeroes spawned records, so the "silent reused slot" quirk cannot happen.
    auto prologue = [&](bool check99) {
        o.radius = 0;
        if (o.frame == 0 && (!check99 || f21(o) != 99) && f3c(o) != 0x291) {
            f3c(o) = 0x291;
            sound_at_distance();
        }
    };
    auto draw_big = [&] {  // explosion_draw_frame 0x3e420: BLAMMOG 12..23
        const int f = std::clamp(s8(o.frame), 0, 11);
        draw_part(ArtBlammog, 12 + f, kBlammogOff[f][0], kBlammogOff[f][1], false, o.x, o.y, o.z, o.size);
    };
    switch (o.think) {
        case Think::ScreenFlash:  // screen_flash_white_think 0x354b4: the DAC all white
            white_flash_ = true;
            o.think = Think::PaletteReload;
            return;
        case Think::PaletteReload:  // dac_set_main_palette 0x3547c (the palette is the scene's again)
            if (fog_ != 120) o.think = Think::FogDecay;
            else kill(slot);
            return;
        case Think::FogDecay:  // fog_flash_decay 0x35450 (weapons_spec §2.7)
            fog_ -= 5;
            if (fog_ < 120) {
                fog_ = 120;
                kill(slot);
            }
            return;
        case Think::Explosion:  // 0x3da4c
            if (s8(o.frame) > 11) { kill(slot); return; }
            prologue(true);
            draw_big();
            if (cab.anim_tick) ++o.frame;
            return;
        case Think::ExplosionB: {  // 0x3dacc: the small / ground blast, BLAMMOG 0..11
            if (s8(o.frame) > 11) { kill(slot); return; }
            prologue(true);
            const int f = std::clamp(s8(o.frame), 0, 11);
            draw_part(ArtBlammog, f, kBlammogOff[f][0], kBlammogOff[f][1], false, o.x, o.y, o.z, o.size);
            if (cab.anim_tick) ++o.frame;
            return;
        }
        case Think::ExplosionC:  // explosion_think_c 0x3d9b0: the bomb job's blasts; every frame, rising
            if (s8(o.frame) > 11) { kill(slot); return; }
            o.radius = 0;
            if (o.frame == 0 && f21(o) != 99 && f3c(o) != 0x291) {
                f3c(o) = 0x291;
                sound_at_distance();
            }
            draw_big();
            o.frame = s8(o.frame + 1);
            o.z = s16(o.z - f36(o));
            return;
        case Think::ExplosionRelease:  // 0x3db4c
            prologue(false);
            draw_big();
            if (cab.anim_tick) ++o.frame;
            if (s8(o.frame) > 11) release(slot);
            return;
        case Think::ExplosionInFace:  // 0x3e4d8: no prologue, no sound
            if (s8(o.frame) > 11) { kill(slot); return; }
            place_from_view(o, cab, 0, 64);
            o.z = cab.z + 8;
            o.size = 0x800;
            o.radius = 0;
            draw_big();
            ++o.frame;
            return;
        default: return;
    }
}

// ---------------------------------------------------------------------------
// Debris particles (§2.5) and smoke puffs (§2.6)

// particle_burst5 0x3e074: 5 x particle_spawn 0x3e094, from enemy-vehicle
// context (the position is the vehicle's).
void ObjectSystem::particle_burst5(const GameObject& o) {
    for (int k = 0; k < 5; ++k) {
        for (Particle& p : particles_) {
            if (p.x != -1) continue;
            p.x = o.x;
            p.y = o.y;
            int h = rand_.next() * 16 + last_cab_.heading16;  // covers only 0..255 degrees around the cab heading
            if (h > 0x1670) h -= 0x1680;
            p.heading16 = h;
            p.z = o.z;
            p.vz = -(rand_.next() % 20 + 4);
            p.speed = rand_.next() % 32 + 15;
            p.anim = 0;
            p.base = (rand_.next() % 2) * 5 + 21;
            p.nograv = rand_.next() % 2;
            p.size = (rand_.next() % 4) * 256 + 256;
            break;
        }
    }
}

void ObjectSystem::particles_think() {  // 0x3e1f8 (fixed slot)
    for (Particle& p : particles_) {
        if (p.x == -1) continue;
        const int old = p.anim;
        p.anim = old > 4 ? 0 : old + 1;
        if (!p.nograv && p.vz < fps_div(8)) ++p.vz;
        const int g = ground_height(p.x, p.y, p.z);
        p.z += p.vz;
        if (p.z > g || p.z < -60) {
            p.x = -1;
            continue;
        }
        SinCos sc = sincos16(p.heading16);
        const int f = fps_div(p.speed);
        p.x += s16((sc.s * f) >> 11);
        p.y += s16((sc.c * f) >> 11);
        // EFFECTS has 31 frames: base 26 + anim 5 = frame 31 is past the end
        // (original bug); that frame is skipped.
        const int fr = p.anim + p.base;
        if (fr <= 30) draw_single(art_.bank(ArtEffects), fr, p.x, p.y, p.z, p.size, -1);
    }
}

void ObjectSystem::puff_spawn(int x, int y, int z, bool follow) {
    for (Puff& p : puffs_) {
        if (p.x != -1) continue;
        p.x = x;
        p.y = y;
        p.z = z;
        p.frame = 0;
        p.follow = follow;
        return;
    }
}

void ObjectSystem::puffs_think(const CabState& cab) {  // smoke_puffs_think 0x2412c (fixed slot)
    for (Puff& p : puffs_) {
        if (p.x == -1) continue;
        draw_single(art_.bank(ArtEffects), p.frame + 13, p.x, p.y, p.z, 0x100, -1);
        if (cab.anim_tick) ++p.frame;
        if (p.follow) {
            p.x += cab.vx8 >> 3;
            p.y += cab.vy8 >> 3;
        }
        if (p.frame > 6) p.x = -1;
    }
}

// ---------------------------------------------------------------------------
// The state side of cockpit_indicators_draw 0x143f0 (mode 2 only): advances
// the firing animations, consumes their flags and lists this frame's blits.
// The original blits the rest frames with mx_blit3_t, back onto the static
// overlay; the port redraws the static overlays itself, so rests are no-ops.

void ObjectSystem::cockpit_indicators(const CabState& cab) {
    hud_blits_.clear();
    WeaponState& w = weapons_;
    const auto& lv = w.inv.level;
    if (w.flamer_frame >= 0) {  // flamer_think's direct OW22 blit (any time it ran in mode 2)
        hud_blits_.push_back({1, lv[1], w.flamer_frame, 276, 106, true});
        w.flamer_frame = -1;
    }
    if (!cab.hud_forward()) return;
    if (w.front_flag != 0) {
        switch (lv[0]) {  // jump table 0x143e0
            case 1:  // cockpit_weapon_icon_b 0x145b8 (OW11)
                if (w.front_flag != 99) {
                    if (++w.front_l1_idx > 13) w.front_l1_idx = 0;
                    const auto& e = kFrontL1[w.front_l1_idx];
                    hud_blits_.push_back({0, 1, e[0], 138, 40});
                    if (e[1]) hud_blits_.push_back({0, 1, e[1], 148, 57});
                }
                break;
            case 2:  // cockpit_weapon_icon_c 0x14688 (OW14)
                if (w.shotgun_idx != 99) {
                    const int i = std::clamp(w.shotgun_idx, 0, 5);
                    hud_blits_.push_back({0, 2, i, 126 + kShotgunOff[i][0], 41 + kShotgunOff[i][1]});
                }
                break;
            case 3:  // cockpit_weapon_icon_a 0x144d4 (OW12)
                if (w.front_flag != 99) {
                    if (--w.front_l3_div < 1) {
                        w.front_l3_div = fps_mul(1);
                        if (++w.front_l1_idx > 2) w.front_l1_idx = 0;  // (shares word 0x938a8 with L1)
                    }
                    const int i = std::clamp(w.front_l1_idx, 0, 2);
                    hud_blits_.push_back({0, 3, i, 126, 40});
                    hud_blits_.push_back({0, 3, kFrontL3Flash[i], 133, 61});
                }
                break;
            case 4: {  // OW13
                const int f = shocker_hud_frame(w.shocker_idx);
                if (f != -1) hud_blits_.push_back({0, 4, f, 127, 40});
                break;
            }
            default: break;
        }
        w.front_flag = 0;
    }
    if (w.hood_seq != 0) {  // 0x147b8: OW21 / OW23
        const int v = w.hood_seq == 1 ? at(kOw21Seq, w.hood_seq_idx) : at(kOw23Seq, w.hood_seq_idx);
        if (v == 99) {
            w.hood_seq = 0;
        } else {
            if (w.hood_seq == 1) hud_blits_.push_back({1, lv[1], v, 244, 118});
            else hud_blits_.push_back({1, lv[1], v, 280, 108});
            ++w.hood_seq_idx;
        }
    }
    if (w.fission_flag != 0) {  // 0x14750
        if (w.fission_frame != 99) hud_blits_.push_back({1, lv[1], w.fission_frame + 1, 276, 122});
        w.fission_flag = 0;
    }
    if (w.missile_seq != 0) {  // 0x146fc: OW31
        const int v = at(kMissileSeq, w.missile_seq_idx);
        if (v == 99) {
            w.missile_seq = 0;
        } else {
            hud_blits_.push_back({2, lv[2], v, 0, 119});
            ++w.missile_seq_idx;
        }
    }
    if (w.saw_flag != 0) {  // cockpit_warning_light_anim 0x14850: the saw (OW52)
        if (w.saw_flag < 0) {
            w.saw_flag = 0;
            w.saw_contact = 0;
        } else {
            if (++w.saw_cycle > 5) w.saw_cycle = 1;
            hud_blits_.push_back({4, 1, w.saw_cycle, 95, 104});
            w.saw_flag = -w.saw_flag;
            if (w.saw_contact != 0) {
                if (cab.anim_tick && ++w.saw_k > 2) w.saw_k = 0;
                int f;
                if (w.saw_contact < 0) {
                    ++w.saw_contact;
                    f = w.saw_k + 8;
                } else {
                    f = w.saw_k + 6;
                    --w.saw_contact;
                }
                hud_blits_.push_back({4, 1, f, 56, 64});
                w.loop_a = -1;    // sound_loopA_stop
                w.loop_b = 0x29;  // sound_loopB_start(THRASHIT)
                return;
            }
            w.loop_b = -1;
            w.loop_a = 0x28;  // THRASHER
        }
    }
}

}  // namespace q
