// The player's weapons (notes/weapons_spec.md §1): the inventory,
// game_key_commands' weapon keys, weapon_fire for every slot and level, the
// projectile thinks, the hitscan guns, the THRASHER saw and the BACKSTABBER.
// Everything runs in the object table: weapon_fire spawns an object whose
// think (slot >= 30) runs later in the same frame.

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "game/objects.h"
#include "game/weapons_internal.h"
#include "world/collision.h"
#include "world/fixed.h"

namespace q {

using namespace wpn;

int shocker_hud_frame(int i);  // effects.cpp

namespace {

// weapon_set_cooldown's table 0x87038 [slot][level 0..5] (fps_mul indices).
constexpr int kCooldown[5][6] = {
    {0, 0, 6, 0, 0, 0}, {0, 5, 0, 20, 1, 0}, {0, 10, 10, 10, 10, 0}, {0, 10, 40, 10, 10, 0}, {0, 0, 0, 0, 0, 0}};

// BANSHEE tracer mounts 0x86480 (degrees, distance).
constexpr int kBansheeMount[6][2] = {{8, 32}, {20, 32}, {32, 32}, {-6, 32}, {-14, 32}, {-20, 32}};
// CHARBROILER jet tip offsets 0x86498.
constexpr int kFlameTip[6] = {32, 64, 96, 128, 160, 204};
// FISSION BOY charge sizes 0x864a4 and boxes 0x864aa.
constexpr int kFissionSize[3] = {0x100, 0x180, 0x200};
constexpr int kFissionBox[3] = {16, 32, 48};
// REAPER dive (0x8640c) and frames (0x86430).
constexpr int kReaperDz[18] = {0, 1, 2, 3, 2, 1, 1, 1, 1, 1, 0, -1, -2, -3, -3, -2, -1, 99};
constexpr int kReaperFrame[17] = {0, 1, 2, 1, 2, 1, 2, 1, 2, 1, 2, 7, 8, 7, 8, 7, 8};
// OBLITERATOR climb 0x86458.
constexpr int kBomberDz[10] = {-4, -6, -8, -10, -10, -8, -6, -4, -2, 99};
// BACKSTABBER tube positions: arm light 0x87010, covers 0x87018 / frames 0x87028.
constexpr int kTubeX[4] = {0, 214, 158, 101};
constexpr int kCoverX[4] = {0, 198, 143, 81};
constexpr int kCoverFrame[4] = {0, 3, 2, 1};
// GROUND ROUND part offsets (0x85d10: dx of MINE4 frame i).
int groundround_dx(int i) {
    if ((i >= 4 && i <= 7) || i == 9) return 1;
    if (i == 14 || i == 16 || i == 19) return -1;
    return 0;
}

}  // namespace

// ---------------------------------------------------------------------------
// Inventory (weapons_spec §1.1)

void Inventory::reset() {  // reset_player_inventory 0x3297c
    for (int s = 0; s < 5; ++s) {
        level[static_cast<size_t>(s)] = 0;
        ammo[static_cast<size_t>(s)] = 0;
    }
    level[kSpecial] = 1;
    ammo[kSpecial] = 250;
    select_first();
}

void Inventory::select_first() {  // weapon_select_first 0x2d40c
    current = -1;
    for (int s = 0; s < 5; ++s) {
        if (level[static_cast<size_t>(s)] != 0) {
            current = s;
            return;
        }
    }
}

void Inventory::buy(const Economy& eco, int cat, int item) {  // shop_buy_weapon 0x1200c
    if (cat < 0 || cat > 5 || item < 0 || item > 4) return;
    level[static_cast<size_t>(cat)] = item + 1;
    ammo[static_cast<size_t>(cat)] = eco.weapons[static_cast<size_t>(record(cat, item + 1))].max_ammo;
    if (cat != kSpecial) current = cat;
}

// ---------------------------------------------------------------------------

struct PlayerWeaponCode {
    using O = ObjectSystem;

    static int& ammo_of(O& s, int slot) { return s.weapons_.inv.ammo[static_cast<size_t>(std::clamp(slot, 0, 5))]; }
    static int cur(O& s) { return s.weapons_.inv.current; }
    static int level(O& s, int slot) { return s.weapons_.inv.level[static_cast<size_t>(slot)]; }

    // weapon_set_cooldown 0x2e100
    static void set_cooldown(O& s) {
        const int w = std::clamp(cur(s), 0, 4);
        const int t = kCooldown[w][std::clamp(level(s, w), 0, 5)];
        s.weapons_.cooldown = s.weapons_.ammo_flash = s.fps_mul(t);
    }

    // weapon_cycle 0x2d4cc: the next owned slot 0..4 (ammo is ignored).
    static void cycle(O& s) {
        Inventory& inv = s.weapons_.inv;
        if (inv.current == -1) return;
        int n = inv.current;
        do {
            if (++n == inv.current) return;
            if (n > 4) n = 0;
            if (n == inv.current) return;
        } while (inv.level[static_cast<size_t>(n)] == 0);
        inv.current = n;
    }

    // weapon_fire 0x2d454
    static void fire(O& s, WeaponKeys& keys, const CabState& cab) {
        const int w = cur(s);
        if (w == -1 || ammo_of(s, w) == 0) return;
        switch (w) {
            case 0: fire_roof(s, keys); break;
            case 1: fire_hood(s, keys); break;
            case 2: fire_missile(s, keys); break;
            case 3: fire_mine(s, keys); break;
            case 4:
                if (level(s, 4) == 1) fire_saw(s);
                else if (level(s, 4) == 2) fire_backstabber(s, keys);
                break;
            default: break;
        }
        (void)cab;
    }

    // --- slot 0: roof gun (weapon0_fire 0x28d40) ---
    static void fire_roof(O& s, WeaponKeys& keys) {
        WeaponState& w = s.weapons_;
        switch (level(s, 0)) {
            case 1: case 3:  // PUNISHER / BANSHEE (hold)
                if (w.roofgun_busy == 0) {
                    if (int t = s.obj_spawn(Think::RoofgunBurst, 2)) {
                        GameObject& o = s.obj(t);
                        f2a(o) = 2;  // tracer timer
                        f34(o) = 5;  // sound timer
                        s.play_sound(0x13);
                        w.roofgun_busy = 1;
                    }
                }
                break;
            case 2:  // SHOTGUN (semi)
                keys.fire = false;
                if (w.cooldown == 0) {
                    if (int t = s.obj_spawn(Think::Shotgun, 2)) {
                        --ammo_of(s, 0);
                        set_cooldown(s);
                        w.ammo_flash = 1;
                        s.play_sound(0x1d);
                        f34(s.obj(t)) = 0;
                        f48(s.obj(t)) = 0;
                    }
                }
                break;
            case 4:  // SHOCKER (semi)
                keys.fire = false;
                if (w.roofgun_busy == 0) {
                    // The original tests its caller's BX here instead of the
                    // spawn result (bug); the port tests the spawn.
                    if (s.obj_spawn(Think::ShockerInit, 2)) {
                        --ammo_of(s, 0);
                        s.play_sound(0x16);
                        w.roofgun_busy = 1;
                    }
                }
                break;
            default: break;
        }
    }

    // roofgun_burst_think 0x28f08: one controller for the held burst.
    static void roofgun_burst(O& s, int slot, const CabState& cab) {
        WeaponState& w = s.weapons_;
        GameObject& o = s.obj(slot);
        const bool l1 = level(s, 0) == 1;
        w.front_flag = 1;
        auto end = [&] {
            w.roofgun_busy = 0;
            w.front_flag = 99;  // the rest frame
            s.kill(slot);
        };
        if (--f34(o) == 0) {
            // Quirk: the ammo of current_weapon (Alt during a burst spends the new weapon's).
            if (w.key_fire && ammo_of(s, cur(s)) != 0) {
                f34(o) = s.fps_mul(2);
                s.play_sound(0x13);
            } else {
                end();
                return;
            }
        }
        if (--f2a(o) <= 0) {
            f2a(o) = s.fps_mul(1);
            roofgun_tracer_spawn(s, cab, l1);
        }
        if (l1) {  // one shot per fps_mul[1] + 2 frames
            const int old = w.punisher_ctr++;
            if (old <= s.fps_mul(1)) return;
        }
        w.punisher_ctr = 0;
        roofgun_hitscan(s, slot, cab);
        if (--ammo_of(s, cur(s)) <= 0) {
            ammo_of(s, 0) = 0;
            end();
        }
    }

    // roofgun_hitscan 0x29044: 20 steps of 56 units from the eye; the first
    // target hit takes the damage. No floor test.
    static void roofgun_hitscan(O& s, int slot, const CabState& cab) {
        GameObject& o = s.obj(slot);
        o.half_height = 6;
        o.z = cab.z;
        o.x = cab.x;
        o.y = cab.y;
        o.radius = 16;
        s.set_velocity_raw(o, cab.fire_heading16, 56);
        for (int i = 0; i < 20; ++i) {
            const int t = s.find_colliding(slot);
            if (t != -1) {
                s.take_weapon_damage(t, 1);
                if (s.obj(t).cls == 4) f52(s.obj(t)) = cab.fire_heading16 >> 4;  // GUESS: where the ped is flung
                s.impact_fx_spawn(o.x, o.y, 1, 1, -1, o.z);
                return;
            }
            WallHit hit;
            if (collide_sweep_block_walls(s.level_, o.x, o.y, o.vx, o.vy, o.z, hit)) {
                s.impact_fx_spawn(s16(hit.hit_x), s16(hit.hit_y), 1, 0, 0, o.z);
                return;
            }
            o.x += o.vx;
            o.y += o.vy;
        }
        s.impact_fx_spawn(o.x, o.y, 2, 0, 0, 14);  // out of range: EFFECTS 9..12
    }

    // punisher_tracer_spawn 0x292b4 / banshee_tracer_spawn 0x293ac (cosmetic)
    static void roofgun_tracer_spawn(O& s, const CabState& cab, bool l1) {
        const int t = s.obj_spawn(Think::RoofgunTracer, 2);
        if (!t) return;
        GameObject& o = s.obj(t);
        int dir;
        if (l1) {
            s.place_from_cab(o, cab, 8, 20);
            dir = (cab.fire_heading16 >> 4) - 1 + s.rand_.next() % 2;
        } else {
            const int k = s.rand_.next() % 6;
            s.place_from_cab(o, cab, kBansheeMount[k][0], kBansheeMount[k][1]);
            dir = cab.fire_heading16 >> 4;
        }
        dir = wrap360(dir);
        f4a(o) = f52(o) = dir;
        s.offset_polar(o, dir * 16, 128);
        o.z = cab.z - 13;
        f3a(o) = 10;
    }

    static void roofgun_tracer(O& s, int slot, const CabState& cab) {  // 0x29468
        GameObject& o = s.obj(slot);
        if (--f3a(o) < 0) {
            s.kill(slot);
            return;
        }
        o.z += 2;
        s.draw_single(s.art_.bank(cannon_bank(level(s, 0))), 0, o.x, o.y, o.z, 0x60, -1);
        s.move_polar(o, f4a(o) * 16, 120);
        s.add_cab_velocity(o, cab);
    }

    // shotgun_think 0x294f8: the slug pierces and deals its 10 on every frame
    // it overlaps a target.
    static void shotgun(O& s, int slot, const CabState& cab) {
        WeaponState& w = s.weapons_;
        GameObject& o = s.obj(slot);
        if (f48(o) == 1) {
            s.move_polar(o, f52(o), f4c(o));
            s.draw_single(s.art_.bank(cannon_bank(level(s, 0))), 0, o.x, o.y, o.z, 0x100, -1);
            o.z += 1;
            if (--f36(o) <= 0) {
                s.kill(slot);
                return;
            }
            if (s.projectile_move_and_hit(slot, 1) == 2 && f34(o) >= 5) {
                s.kill(slot);
                return;
            }
        }
        if (f34(o) < 5) {  // HUD and launch sequencer
            w.front_flag = 1;
            const int old = f34(o)++;
            w.shotgun_idx = f34(o) == 5 ? 99 : old;
            if (f34(o) == 2) {
                o.radius = 32;
                o.half_height = 20;
                f48(o) = 1;
                s.place_from_cab(o, cab, 0, 20);
                o.z = cab.z - 16;
                f4c(o) = 112;
                s.add_cab_velocity(o, cab);
                f36(o) = s.fps_mul(60);
                f52(o) = cab.fire_heading16;  // a16 here
            }
        }
    }

    // shocker_init_think 0x297bc / shocker_wave_think 0x296ac
    static void shocker_init(O& s, int slot, const CabState& cab) {
        WeaponState& w = s.weapons_;
        GameObject& o = s.obj(slot);
        w.shocker_idx = 0;
        w.wave_active = 0;
        o.radius = 0x200;
        o.half_height = 0x10;
        o.x = cab.x;
        o.y = cab.y;
        s.puffs_.fill(O::Puff{});  // puffs_clear 0x240fc
        o.think = Think::ShockerWave;
    }

    static void shocker_wave(O& s, int slot, const CabState& cab) {
        WeaponState& w = s.weapons_;
        GameObject& o = s.obj(slot);
        w.front_flag = 1;
        w.ammo_flash = 1;
        const int f = shocker_hud_frame(w.shocker_idx);
        if (f == -1) {
            w.roofgun_busy = 0;
            w.wave_active = 0;
            w.front_flag = 0;
            s.kill(slot);
            return;
        }
        if (f == 7 && !w.wave_active) {
            s.obj_spawn(Think::ScreenFlash, 0);  // fog is not raised here
            w.wave_heading = cab.aim_heading16;   // where the player LOOKS (F1/F3)
            w.wave_x = o.x;
            w.wave_y = o.y;
            w.wave_active = 1;
        }
        if (w.wave_active) {
            if (cab.anim_tick) ++w.shocker_idx;
            s.move_polar(o, w.wave_heading, 240);
            s.add_cab_velocity(o, cab);
            w.wave_x = o.x;
            w.wave_y = o.y;
            puff_beside_wave(s, o, true);
        } else {
            ++w.shocker_idx;
        }
    }

    // puff_spawn_beside_wave 0x243ac
    static void puff_beside_wave(O& s, const GameObject& o, bool follow) {
        for (O::Puff& p : s.puffs_) {
            if (p.x != -1) continue;
            p.follow = follow;
            p.z = s.rand_.next() % 12 - 2;
            p.frame = 0;
            p.x = o.x;
            p.y = o.y;
            const int sign = s.rand_.next() & 1;
            const int k = s.rand_.next() & 7;
            const int wh = s.weapons_.wave_heading;
            const int a = wrap16(sign == 0 ? wh + 0x5a0 - 16 * k : wh - 0x5a0 + 16 * k);
            const int d = (s.rand_.next() & 31) + 4;
            SinCos sc = sincos16(a);
            p.x += (sc.s * d) >> 11;
            p.y += (d * sc.c) >> 11;
            return;
        }
    }

    // puff_spawn_beside_obj 0x24214 (+0x4a read as an a16 angle; the
    // DEVASTATOR never sets it, so it is 0 in the port)
    static void puff_beside_obj(O& s, const GameObject& o, bool follow) {
        for (O::Puff& p : s.puffs_) {
            if (p.x != -1) continue;
            p.follow = follow;
            p.z = o.z;
            p.frame = 0;
            const int amount = s.rand_.next() & 7;
            p.z += (s.rand_.next() & 1) == 0 ? amount : -amount;
            p.x = o.x;
            p.y = o.y;
            const int a = wrap16((s.rand_.next() & 1) == 0 ? f4a(const_cast<GameObject&>(o)) + 0x5a0
                                                           : f4a(const_cast<GameObject&>(o)) - 0x5a0);
            const int d = s.rand_.next() % 24 + 8;
            SinCos sc = sincos16(a);
            p.x += (sc.s * d) >> 11;
            p.y += (d * sc.c) >> 11;
            return;
        }
    }

    // --- slot 1: hood (weapon1_fire 0x29840) ---
    static void fire_hood(O& s, WeaponKeys& keys) {
        WeaponState& w = s.weapons_;
        switch (level(s, 1)) {
            case 1:  // FIRE BELCHER (semi)
                keys.fire = false;
                if (w.cooldown == 0 && s.obj_spawn(Think::BelcherInit, 2)) {
                    --ammo_of(s, 1);
                    set_cooldown(s);
                    s.play_sound(7);
                }
                break;
            case 2:  // CHARBROILER (hold)
                if (w.hood_busy == 0 && s.obj_spawn(Think::FlamerInit, 2)) {
                    s.play_sound(8);
                    w.ammo_flash = 1;
                    w.hood_busy = 1;
                    --ammo_of(s, 1);
                }
                break;
            case 3:  // CAN-MAN (semi)
                keys.fire = false;
                if (w.cooldown == 0 && s.obj_spawn(Think::MortarInit, 2)) {
                    --ammo_of(s, 1);
                    s.play_sound(4);
                    set_cooldown(s);
                }
                break;
            case 4:  // FISSION BOY (hold to charge)
                if (w.cooldown == 0 && w.hood_busy == 0) {
                    if (int t = s.obj_spawn(Think::Fission, 2)) {
                        w.ammo_flash = 1;
                        f34(s.obj(t)) = 0;
                        w.hood_busy = 1;
                        f48(s.obj(t)) = 0;
                    }
                }
                break;
            default: break;
        }
    }

    // belcher_spawn_think 0x29b94 / mortar_spawn_think 0x29ec4
    static void lobber_init(O& s, int slot, const CabState& cab, bool mortar) {
        WeaponState& w = s.weapons_;
        GameObject& o = s.obj(slot);
        o.radius = 20;
        o.half_height = 8;
        w.hood_seq = mortar ? 2 : 1;  // OW23 / OW21 sequence
        w.hood_seq_idx = 0;
        o.size = 0x100;
        f36(o) = 0;
        f4c(o) = mortar ? 50 : 48;
        f3a(o) = 0;
        f34(o) = mortar ? -7 : -4;
        o.z = cab.z + 3;
        f52(o) = cab.heading16;  // a16
        o.frame = mortar ? 0 : 2;
        s.place_from_cab(o, cab, -28, 30);  // front right
        s.move_polar(o, cab.heading16, 8);
        s.draw_single(s.art_.bank(plasma_bank(level(s, 1))), o.frame, o.x, o.y, o.z, o.size, -1);
        o.think = mortar ? Think::Mortar : Think::Belcher;
    }

    static void belcher(O& s, int slot, const CabState& cab) {  // 0x299b8
        GameObject& o = s.obj(slot);
        int& vz = f34(o);
        if (cab.anim_tick && vz <= 16) ++vz;
        o.frame = vz < -1 ? 2 : vz > 1 ? 4 : 0;
        if (cab.anim_tick) o.frame += f3a(o)++ & 1;
        s.move_polar(o, f52(o), 48);
        s.add_cab_velocity(o, cab);
        s.draw_single(s.art_.bank(plasma_bank(level(s, 1))), o.frame, o.x, o.y, o.z, o.size, -1);
        o.z += vz;
        const int r = s.projectile_move_and_hit(slot, 2);
        if (r == 0) {
            const int g = s.ground_height(o.x, o.y, o.z);
            if (o.z <= g - 5) return;
            o.z = g - 5;  // ground splash
            o.size *= 2;
            s.explode(slot, Think::ExplosionB);
        } else {
            s.explode(slot, Think::Explosion);
        }
    }

    static void flamer_init(O& s, int slot) {  // 0x2a5a4
        GameObject& o = s.obj(slot);
        o.radius = 80;
        o.half_height = 20;
        f2a(o) = f2c(o) = f32(o) = f26(o) = 0;
        o.size = 0x80;
        f34(o) = 1;  // jet length
        f36(o) = 4;
        f2e(o) = 6;  // sound timer
        o.think = Think::Flamer;
    }

    // flamer_think 0x2a1e8: no projectile objects; a box at the jet's tip.
    static void flamer(O& s, int slot, const CabState& cab) {
        WeaponState& w = s.weapons_;
        GameObject& o = s.obj(slot);
        w.ammo_flash = 1;
        if (f26(o)) {  // shutting down
            if (--f26(o) == 0) {
                w.hood_busy = 0;
                w.ammo_flash = 0;
                s.kill(slot);
            }
            if (cab.hud_forward()) w.flamer_frame = 0;
            return;
        }
        int& len = f34(o);
        int& ammo = ammo_of(s, cur(s));
        if (ammo && w.key_fire) {
            if (len < 6) ++len;
        } else if (--len <= 0) {
            len = 0;
            f26(o) = 3;
            return;
        }
        if (--f2e(o) <= 0) {
            f2e(o) = 6;
            s.play_sound(8);
        }
        f3c(o) = (f3c(o) + 1) % 3;
        ammo = std::max(0, ammo - 1);  // 1 per frame, also while the flame shrinks
        if (cab.hud_forward()) w.flamer_frame = f3c(o) + 1;
        f2a(o) = (f2a(o) + 1) % 3;
        f2c(o) = (f2c(o) + 1) % 4;
        s.place_from_view(o, cab, -20, 25);
        const int a = wrap16(cab.view_heading16 + 4 * 16);
        const SinCos sc = sincos16(a);
        for (int i = 0; i < len; ++i) {
            o.x += (sc.s * (3 * i)) >> 11;  // cumulative 0, 3, 9, 18, 30, 45
            o.y += (sc.c * (3 * i)) >> 11;
            int fr;
            if (i + 1 == f32(o)) {  // the bright segment travels along the jet
                fr = f2c(o) + 3;
                o.z = cab.z + 1;
            } else {
                fr = f2a(o);
                o.z = cab.z + 2;
            }
            if (cab.hud_forward()) s.draw_single(s.art_.bank(plasma_bank(level(s, 1))), fr, o.x, o.y, o.z, 0x80, -1);
        }
        f32(o) = f32(o) + 1 > 5 ? 0 : f32(o) + 1;
        o.x += (sc.s * kFlameTip[f32(o)]) >> 11;
        o.y += (sc.c * kFlameTip[f32(o)]) >> 11;
        const int t = s.find_colliding(slot);
        if (t != -1) {  // one target, the record-6 damage (1) per frame
            GameObject& v = s.obj(t);
            v.hp = s16(v.hp - s.economy_.weapons[6].damage);
            v.hit_cause = 2;
        }
    }

    // mortar_think 0x29cc8: the shell rises, bursts at the apex for 6 frames
    // and opens the kill zone on burst frames 3..5.
    static void mortar(O& s, int slot, const CabState& cab) {
        WeaponState& w = s.weapons_;
        GameObject& o = s.obj(slot);
        int& vz = f34(o);
        if (vz < 0) {
            if (cab.anim_tick) ++vz;
            o.frame = vz < -1 ? 0 : 2;
            s.move_polar(o, f52(o), 50);
            s.add_cab_velocity(o, cab);
            s.draw_single(s.art_.bank(plasma_bank(level(s, 1))), o.frame, o.x, o.y, o.z, o.size, -1);
            o.z += vz;
            WallHit hit;
            if (collide_sweep_block_walls(s.level_, o.x, o.y, o.vx, o.vy, o.z, hit)) {
                o.x = hit.hit_x;
                o.y = hit.hit_y;
                o.size *= 2;
                o.think = Think::Explosion;  // (the frame is not reset)
            }
            return;
        }
        if (f36(o) == 0) s.spawn_explosion_at(o, o.size << 3, o.z, false);  // explosion_spawn_big_at_self 0x2a63c
        if (f36(o) >= 3) w.mortar_zone = 1;
        mortar_fragments(s, o);
        w.zone_x = o.x;
        w.zone_y = o.y;
        if (++f36(o) >= 6) {
            w.mortar_zone = 0;
            s.kill(slot);
        }
    }

    static void mortar_fragments(O& s, GameObject& shell) {  // 0x29fe8
        shell.radius = 20;
        shell.half_height = 8;
        for (int k = 0; k < 4; ++k) {
            const int t = s.obj_spawn(Think::MortarFragment, -1);  // any slot
            if (!t) continue;
            GameObject& f = s.obj(t);
            f.size = shell.size >> 1;
            f.x = shell.x;
            f.y = shell.y;
            f.z = shell.z;
            f34(f) = (s.rand_.next() & 7) + 12;
            f4c(f) = (s.rand_.next() & 7) + 16;
            f4a(f) = (s.rand_.next() % 90) * 4;
        }
    }

    static void mortar_fragment(O& s, int slot) {  // 0x2a0ec
        GameObject& o = s.obj(slot);
        const int g = s.ground_height(o.x, o.y, o.z);
        o.z += f34(o);
        if (o.z >= g - 10) {  // still moves and draws this frame
            o.z = g - 10;
            o.frame = 0;
            o.size *= 2;
            o.think = Think::ExplosionB;
        }
        s.move_polar(o, f4a(o) * 16, f4c(o));
        s.draw_single(s.art_.bank(plasma_bank(level(s, 1))), 2, o.x, o.y, o.z, o.size, -1);
    }

    // fission_think 0x2a6f4: charges while Ctrl is held, flies on release.
    static void fission(O& s, int slot, const CabState& cab) {
        WeaponState& w = s.weapons_;
        GameObject& o = s.obj(slot);
        const ArtSet bank = plasma_bank(level(s, 1));
        if (f48(o) == 0) {
            w.fission_flag = 1;
            w.ammo_flash = 1;
            if (w.key_fire) {
                if (cab.anim_tick) f34(o) = std::min(8, f34(o) + 1);
                const int c = f34(o) >> 2;
                w.fission_frame = c;
                f3c(o) = c + 1;
                o.size = kFissionSize[c];
                o.radius = o.half_height = kFissionBox[c];
            } else {
                s.play_sound(0x1f);
                w.fission_frame = 99;
                int& ammo = ammo_of(s, cur(s));
                ammo = std::max(0, ammo - ((f34(o) >> 2) + 1));
                set_cooldown(s);
                f48(o) = 1;
                w.hood_busy = 0;
                f4c(o) = 64;
                f36(o) = f2a(o) = 0;
                f3c(o) = (f34(o) >> 2) + 1;
                o.frame = 0;
                o.z = cab.z + 3;
                f52(o) = cab.heading16;
                s.place_from_cab(o, cab, -32, 34);
                s.move_polar(o, cab.heading16, 32);
                s.draw_single(s.art_.bank(bank), o.frame, o.x, o.y, o.z, o.size, -1);
            }
            return;
        }
        // Flight: no lifetime, no gravity, no ground test. Without an object
        // or wall it would fly off the map (where the original reads garbage
        // cells); the port ends it at the map edge.
        s.move_polar(o, f52(o), 64);
        s.add_cab_velocity(o, cab);
        if (s.cell_index(o.x, o.y) < 0) {
            s.kill(slot);
            return;
        }
        if (cab.anim_tick) o.frame = (o.frame + 1) % 3;
        s.draw_single(s.art_.bank(bank), o.frame, o.x, o.y, o.z, o.size, -1);
        int& dmg = s.economy_.weapons[8].damage;  // word 0x925f2, scaled by the charge for this test
        const int save = dmg;
        dmg *= f3c(o);
        if (s.projectile_move_and_hit(slot, 2) != 0) s.explode(slot, Think::Explosion);
        dmg = save;
    }

    // --- slot 2: missile rack (weapon2_fire 0x277c0) ---
    static void fire_missile(O& s, WeaponKeys& keys) {
        keys.fire = false;  // a press during the cooldown is lost
        if (s.weapons_.cooldown != 0) return;
        set_cooldown(s);  // set before spawning
        static constexpr Think kInit[5] = {Think::Free, Think::ReaperInit, Think::HideShriekInit,
                                           Think::ObliteratorInit, Think::SnakeBiteInit};
        const int l = level(s, 2);
        if (l < 1 || l > 4) return;
        if (s.obj_spawn(kInit[l], 2)) {
            --ammo_of(s, 2);
            s.play_sound(7);
        }
    }

    static void missile_common_init(O& s, GameObject& o, const CabState& cab) {  // 0x27f50
        f34(o) = f36(o) = f3a(o) = f48(o) = f50(o) = 0;
        o.size = 0x200;
        o.half_height = 8;
        o.radius = 20;
        o.z = cab.z + 4;
        f4a(o) = f52(o) = cab.heading16 >> 4;
        o.frame = 0;
        s.place_from_cab(o, cab, 30, 48);  // 48 ahead, 30 degrees to the left
        s.move_polar(o, cab.heading16, 64);
        s.weapons_.missile_seq = 1;  // OW31
        s.weapons_.missile_seq_idx = 0;
    }

    // missile_draw_rotated 0x28bf0
    static void missile_draw_rotated(O& s, const GameObject& o, ArtSet bank, const CabState& cab) {
        int a = atan2_deg(s16(cab.x - o.x), s16(cab.y - o.y)) + o.heading + 101;
        if (a > 359) a -= 360;
        if (a > 359) a -= 360;
        int v = ((2 * a) / 45 + 8) & 15;
        bool mirror = false;
        if (v > 8) {
            v = 16 - v;
            mirror = true;
        }
        s.draw_part(bank, kMissileParts[v][0], kMissileParts[v][1], kMissileParts[v][2], mirror, o.x, o.y, o.z, o.size);
    }

    static void reaper_init(O& s, int slot, const CabState& cab) {  // 0x27a08
        GameObject& o = s.obj(slot);
        missile_common_init(s, o, cab);
        s.set_velocity_polar(o, cab.heading16, 100);  // no homing
        o.think = Think::Reaper;
    }

    static void reaper(O& s, int slot) {  // 0x278b8
        GameObject& o = s.obj(slot);
        ++f38(o);
        const int i = std::clamp(f34(o), 0, 17);
        if (kReaperDz[i] != 99) {
            o.z += kReaperDz[i];
            o.frame = kReaperFrame[std::min(i, 16)];
            ++f34(o);
        } else {
            o.frame = 3;
        }
        if (s.projectile_move_and_hit(slot, 3) || ++f36(o) > s.fps_mul(90)) {
            s.explode(slot, Think::Explosion);
            return;
        }
        s.draw_single(s.art_.bank(missile_bank(level(s, 2))), o.frame, o.x, o.y, o.z, o.size, -1);
        o.x += o.vx;
        o.y += o.vy;
    }

    static void homing_init(O& s, int slot, const CabState& cab, bool snake) {  // 0x27ee8 / 0x27e60
        GameObject& o = s.obj(slot);
        missile_common_init(s, o, cab);
        if (snake) {
            f4a(o) = f54(o) = heading_quantize4(cab.heading16) >> 4;
            f52(o) = cab.heading16 >> 4;
            f28(o) = 0;
        } else {
            f4a(o) = f52(o) = f54(o) = cab.heading16 >> 4;
            f28(o) = 1;
        }
        f14(o) = 0;
        f56(o) = 0;  // (not initialised in the original)
        s.add_cab_velocity(o, cab);
        o.think = Think::HomingMissile;
        missile_draw_rotated(s, o, missile_bank(level(s, 2)), cab);
    }

    // A valid target: a street-pool vehicle that is alive (state not 0 or 3).
    static bool valid_target(const GameObject& t) { return t.cls == 3 && t.state != 0 && t.state != 3; }

    // obj_rel_view_div32 0x28250: target relative to the projectile, in the
    // PLAYER's current view rotation, in 32-unit steps.
    static ViewPoint rel_view32(const GameObject& o, const GameObject& t, const CabState& cab) {
        ViewPoint v = view_xform(cab.view_heading16, o.x, o.y, t.x, t.y);
        return {static_cast<int16_t>(v.x / 32), static_cast<int16_t>(v.z / 32)};
    }

    static void missile_seek_target(O& s, int slot, const CabState& cab) {  // 0x28050
        GameObject& o = s.obj(slot);
        for (int i = 0; i < O::kPoolSize; ++i) {
            const int t = O::kPoolFirst + i;
            const GameObject& v = s.obj(t);
            if (!valid_target(v)) continue;
            const ViewPoint r = rel_view32(o, v, cab);
            if (!(-6 < r.x && r.x < 6 && 1 < r.z && r.z < 10)) continue;
            f48(o) = 1;
            f14(o) = t;
            if (f28(o) == 0) {  // SNAKE BITE splits; the parent detonates at half size
                snakebite_split(s, slot, t);
                o.size >>= 1;
                s.explode(slot, Think::Explosion);
            }
            return;
        }
    }

    static void snakebite_split(O& s, int slot, int target) {  // 0x288bc
        GameObject& p = s.obj(slot);
        for (int i = 0; i < 3; ++i) {
            const int c = s.obj_spawn(Think::SnakeChild, 2);
            if (!c) continue;
            GameObject& o = s.obj(c);
            o.x = p.x - 8 + s.rand_.next() % 8;
            o.y = p.y - 8 + s.rand_.next() % 8;
            o.z = p.z - 4 + s.rand_.next() % 8;
            o.size = p.size;
            f28(o) = i;
            f26(o) = target;
            f52(o) = f52(p);
            f4c(o) = 80 + s.rand_.next() % 16;
            f36(o) = 0;
            o.radius = 20;  // stale in the original (quirk); the port uses the missiles' box
            o.half_height = 8;
            f14(p) = c;
        }
    }

    // homing_missile_think 0x27a80 (HIDE & SHRIEK and SNAKE BITE)
    static void homing(O& s, int slot, const CabState& cab) {
        GameObject& o = s.obj(slot);
        int& st = f48(o);
        int& turn = f50(o);
        int& qhead = f4a(o);
        int& head = f52(o);
        int& tgt = f54(o);
        int& jflag = f56(o);
        if (st == 1) {  // locked on; the target slot is never re-validated
            o.frame = 0;
            const GameObject& t = s.obj(std::clamp(f14(o), 0, O::kSlots - 1));
            tgt = atan2_deg(s16(t.y - o.y), s16(t.x - o.x));
            turn = ai_turn_dir(head, tgt);
            head = ai_turn_step(head, tgt, turn, s.fps_div(12));
        }
        if (f28(o) == 1) {  // H&S
            if (f3a(o)++ > 2 && st != 1) missile_seek_target(s, slot, cab);
            if (o.think != Think::HomingMissile) return;
        } else {  // SNAKE BITE
            o.frame = 3;
            if (turn == 0) {
                if (head != tgt) {
                    turn = ai_turn_dir(head, tgt);
                    head = ai_turn_step(head, tgt, turn, s.fps_div(6));
                    turn = 0;
                    qhead = heading_quantize4(s16(head << 4)) >> 4;
                }
            } else {
                head = ai_turn_step(head, tgt, turn, s.fps_div(9));
                if (tgt == head) {
                    turn = 0;
                    qhead = heading_quantize4(s16(tgt << 4)) >> 4;
                }
            }
        }
        if (f28(o) == 0) {  // follows the roads
            s.centre_line(o, 6, 8);  // ai_lane_center 0x19658
            s.set_velocity_polar(o, qhead * 16, 0xF0);  // obj_lookahead_road 0x267ac
            const int block = s.block_at(o.x + o.vx, o.y + o.vy);
            const int road = s.level_.road_type[static_cast<size_t>(block)];
            if (jflag && block != f2e(o)) jflag = 0;
            f2e(o) = block;
            const int q = qhead;
            switch (road) {
                case 1: case 2:
                    if (f3a(o)++ > 2 && st != 1) missile_seek_target(s, slot, cab);
                    if (o.think != Think::HomingMissile) return;
                    break;
                case 3:  // ai_cross_pick 0x16844
                    if (!jflag) {
                        const int r = s.rand_.next() % 3;
                        if (r != 2) tgt = s.junction(3, q, r);
                        jflag = 1;
                    }
                    break;
                case 4: case 5: case 6: case 7:  // ai_corner_turn 0x16e38
                    if (!jflag) {
                        const int a = s.junction(road, q, 0);
                        if (a != -1) {
                            st = 5;
                            tgt = a;
                            turn = ai_turn_dir(head, tgt);
                        }
                    }
                    break;
                case 8: case 9: case 10: case 11:  // ai_tjunction_pick 0x168a4 + ai_set_turn_target 0x16260
                    if (!jflag) {
                        const int e = s.junction(road, q, s.rand_.next() % 2);
                        if (e != -1) tgt = e;
                        jflag = 1;
                        st = 5;
                        turn = ai_turn_dir(head, tgt);
                    }
                    break;
                default: break;
            }
        }
        s.set_velocity_polar(o, s16(head * 16), 96);
        if (s.projectile_move_and_hit(slot, 3) || ++f36(o) > s.fps_mul(90)) {
            s.explode(slot, Think::Explosion);
            return;
        }
        o.x += o.vx;
        o.y += o.vy;
        missile_draw_rotated(s, o, missile_bank(level(s, 2)), cab);
    }

    static void snake_child(O& s, int slot) {  // snakebite_child_think 0x28a28
        GameObject& o = s.obj(slot);
        o.frame = 0;
        const GameObject& t = s.obj(std::clamp(f26(o), 0, O::kSlots - 1));
        int head = f52(o);
        const int tgt = atan2_deg(s16(t.y - o.y), s16(t.x - o.x));
        head = ai_turn_step(head, tgt, ai_turn_dir(head, tgt), s.fps_div(8));
        f52(o) = head;
        s.set_velocity_polar(o, s16(head * 16), f4c(o));
        if (s.projectile_move_and_hit(slot, 3) || ++f36(o) > s.fps_mul(90)) {
            s.explode(slot, Think::Explosion);
            return;
        }
        o.x += o.vx;
        o.y += o.vy;
        ++o.frame;  // always 1
        s.draw_single(s.art_.bank(missile_bank(level(s, 2))), o.frame + 8, o.x, o.y, o.z, o.size, -1);
    }

    static void obliterator_init(O& s, int slot, const CabState& cab) {  // 0x28558
        GameObject& o = s.obj(slot);
        missile_common_init(s, o, cab);
        f34(o) = 4;
        f36(o) = 0;
        f38(o) = 0;
        o.radius = 0x20;
        o.size = 0x180;
        f4a(o) = f52(o);
        o.z = cab.z;
        s.add_cab_velocity(o, cab);
        o.think = Think::Obliterator;
    }

    // obliterator_think 0x282d0: climbs, then keeps pace with the cab and
    // drops bombs on the vehicles below.
    static void obliterator(O& s, int slot, const CabState& cab) {
        GameObject& o = s.obj(slot);
        const ArtSet bank = missile_bank(level(s, 2));
        if (f34(o) >= s.fps_mul(100)) {
            o.z -= 2;
            if (f34(o) >= s.fps_mul(120)) {
                o.think = Think::Explosion;  // (the frame is not reset)
                return;
            }
        }
        if (cab.anim_tick && --f40(o) <= 0) {
            ++f34(o);
            if (f36(o)) --f36(o);
            o.frame = 0;
            f40(o) = s.fps_mul(1);
        }
        const int v = kBomberDz[std::clamp(f38(o), 0, 9)];
        if (v == 99) {
            if (f36(o) == 0) obliterator_find_targets(s, slot, cab);
        } else {
            o.z += v;
            ++f38(o);
        }
        if (s.projectile_move_and_hit(slot, 3)) {
            s.explode(slot, Think::Explosion);
            return;
        }
        if (v == 99) {
            o.frame = 4;
            f4c(o) = cab.speed < 0x1c0 ? 48 : cab.speed >> 3;
        } else {
            o.frame = 2;
            f4c(o) = 32;
        }
        s.move_polar(o, f52(o) * 16, f4c(o));
        s.draw_single(s.art_.bank(bank), 6, o.x, o.y, 18, o.size, -1);  // shadow on the ground
        s.draw_single(s.art_.bank(bank), o.frame, o.x, o.y, o.z, o.size, -1);
    }

    static void obliterator_find_targets(O& s, int slot, const CabState& cab) {  // 0x2817c
        GameObject& o = s.obj(slot);
        for (int i = 0; i < O::kPoolSize; ++i) {  // no early exit
            const int t = O::kPoolFirst + i;
            const GameObject& v = s.obj(t);
            if (!valid_target(v)) continue;
            const ViewPoint r = rel_view32(o, v, cab);
            if (!(-24 < r.x && r.x < 24 && -24 < r.z && r.z < 24)) continue;
            drop_bomb(s, slot, t);
            f36(o) = s.fps_mul(3);
        }
    }

    static void drop_bomb(O& s, int slot, int target) {  // obliterator_drop_bomb 0x285e0
        const GameObject& p = s.obj(slot);
        const int b = s.obj_spawn(Think::ObliteratorBomb, 2);
        if (!b) return;
        GameObject& o = s.obj(b);
        const GameObject& t = s.obj(target);
        o.x = p.x;
        o.y = p.y;
        o.z = p.z;
        f36(o) = target;
        f34(o) = 16;
        o.size = 0x200;
        o.radius = o.half_height = 0x20;
        f52(o) = atan2_deg(s16(t.y - o.y), s16(t.x - o.x));
        o.frame = 0;
        const double dx = t.x - o.x, dy = t.y - o.y;
        f4c(o) = static_cast<int>(std::sqrt(dx * dx + dy * dy) * 0.142857);  // the double at 0x81968
    }

    static void obliterator_bomb(O& s, int slot, const CabState& cab) {  // 0x28720
        GameObject& o = s.obj(slot);
        const int g = s.ground_height(o.x, o.y, o.z) - 10;
        if (cab.anim_tick) {
            if (f34(o) < s.fps_mul(12)) ++f34(o);
            if (++o.frame > 5) o.frame = 0;
        }
        o.z += f34(o);
        s.move_polar(o, f52(o) * 16, f4c(o));
        if (s.projectile_move_and_hit(slot, 3)) {
            s.explode(slot, Think::Explosion);
            return;
        }
        if (o.z >= g) o.z = g;
        s.draw_single(s.art_.bank(missile_bank(level(s, 2))), o.frame + 7, o.x, o.y, o.z, o.size, -1);
        if (o.z >= g) s.explode(slot, Think::Explosion);  // (explosion_think, not _b: the §2.3 table is wrong)
    }

    // --- slot 3: mine rack (weapon3_fire 0x238b0) ---
    static void fire_mine(O& s, WeaponKeys& keys) {
        keys.fire = false;
        if (s.weapons_.cooldown != 0) return;
        switch (level(s, 3)) {
            case 1:
                if (s.obj_spawn(Think::WidowInit, 2)) {
                    --ammo_of(s, cur(s));
                    set_cooldown(s);
                    s.play_sound(7);
                }
                break;
            case 2:
                if (s.obj_spawn(Think::DevastatorInit, 2)) {
                    --ammo_of(s, cur(s));
                    set_cooldown(s);
                    s.play_sound(6);
                }
                break;
            case 3:  // three spikes for one ammo
                if (int t = s.obj_spawn(Think::SpikeInit, 2)) {
                    f34(s.obj(t)) = 0;
                    --ammo_of(s, cur(s));
                    set_cooldown(s);
                    s.play_sound(7);
                }
                if (int t = s.obj_spawn(Think::SpikeInit, 2)) f34(s.obj(t)) = 16;
                if (int t = s.obj_spawn(Think::SpikeInit, 2)) f34(s.obj(t)) = -16;
                break;
            case 4:
                if (s.obj_spawn(Think::GroundRoundInit, 2)) {
                    --ammo_of(s, cur(s));
                    set_cooldown(s);
                    s.play_sound(7);
                }
                break;
            default: break;
        }
    }

    static void widow_init(O& s, int slot, const CabState& cab) {  // 0x23b10
        GameObject& o = s.obj(slot);
        o.radius = 24;
        o.half_height = 32;
        f4c(o) = 90;
        f34(o) = 0;
        o.size = 0x11c;
        f36(o) = 0;
        o.z = cab.z + 18;
        f48(o) = 0;
        f52(o) = cab.heading16 >> 4;
        o.frame = 0;
        s.place_from_cab(o, cab, 0, 30);
        s.set_velocity_polar(o, cab.heading16, 90);
        o.think = Think::Widow;
    }

    static void widow(O& s, int slot, const CabState& cab) {  // widowmaker_think 0x23a08
        GameObject& o = s.obj(slot);
        if (s.projectile_move_and_hit(slot, 4) || ++f36(o) > 90) {  // 90 frames, not fps-scaled
            s.explode(slot, Think::Explosion);
            return;
        }
        s.gravity_to_floor(o, 0);
        o.x += o.vx;
        o.y += o.vy;
        s.add_cab_velocity(o, cab);
        if (++o.frame > 2) o.frame = 0;
        s.draw_single(s.art_.bank(mine_bank(level(s, 3))), o.frame, o.x, o.y, o.z, o.size, -1);
    }

    static void devastator_init(O& s, int slot, const CabState& cab) {  // 0x24014
        GameObject& o = s.obj(slot);
        o.size = 0x180;
        f34(o) = f36(o) = f48(o) = f2a(o) = 0;
        o.z = cab.z + 12;
        o.radius = 0x100;
        o.half_height = 0x20;
        f21(o) = 60;  // lifetime, ticks
        o.frame = 0;
        f52(o) = cab.heading16;
        s.place_from_cab(o, cab, 0, 30);
        f4c(o) = 80;
        s.set_velocity_polar(o, cab.heading16, 80);
        s.puffs_.fill(O::Puff{});
        o.think = Think::Devastator;
    }

    // devastator_think 0x23df0: hovers forward; any vehicle or ped in its
    // 512-unit box is destroyed (one per frame).
    static void devastator(O& s, int slot, const CabState& cab) {
        GameObject& o = s.obj(slot);
        if (cab.anim_tick) f21(o) = s8(f21(o) - 1);
        if (s8(f21(o)) >= 0) {
            s.gravity_to_floor(o, -5);
        } else {
            ++o.z;  // sinks and vanishes; never explodes
            if (s8(f21(o)) < -10) {
                s.kill(slot);
                return;
            }
        }
        WallHit hit;
        if (collide_sweep_block_walls(s.level_, o.x, o.y, o.vx, o.vy, o.z, hit)) {
            s.explode(slot, Think::Explosion);
            return;
        }
        puff_beside_obj(s, o, false);
        o.x += o.vx;
        o.y += o.vy;
        if (cab.anim_tick && ++o.frame > 4) o.frame = 0;
        s.draw_single(s.art_.bank(mine_bank(level(s, 3))), o.frame, o.x, o.y, o.z, o.size, -1);
        const int h = s.find_colliding(slot);
        if (h != -1) {
            GameObject& t = s.obj(h);
            if (t.cls == 3) {
                t.hit_cause = 7;  // hit_reaction: destroy
                t.hp = 0;
            } else if (t.cls == 4) {
                t.hit_cause = 2;
                t.hp = 0;
            }
        }
    }

    static void spike_init(O& s, int slot, const CabState& cab) {  // 0x23d04
        GameObject& o = s.obj(slot);
        o.size = 0x100;
        o.radius = 12;
        o.half_height = 32;
        o.z = 15;
        f48(o) = 0;
        f4c(o) = 24;
        f52(o) = wrap360((cab.heading16 >> 4) + f34(o));  // the spread
        f36(o) = 45;
        o.frame = 0;
        f34(o) = 0;
        s.place_from_cab(o, cab, 180, 30);  // 30 units behind
        o.think = Think::SpikeMine;
    }

    static void spike(O& s, int slot, const CabState& cab) {  // spikemine_think 0x23bd0
        GameObject& o = s.obj(slot);
        if (f4c(o)) {  // slides forward, decelerating
            s.move_polar(o, f52(o) * 16, f4c(o));
            --f4c(o);
        }
        if (cab.anim_tick) {
            if (++o.frame > 4) o.frame = 0;
            if (--f36(o) == 0) {  // self-detonates after 45 ticks
                s.explode(slot, Think::Explosion);
                return;
            }
        }
        s.draw_single(s.art_.bank(mine_bank(level(s, 3))), o.frame, o.x, o.y, o.z, o.size, -1);
        if (s.projectile_move_and_hit(slot, 4)) {
            s.explode(slot, Think::Explosion);
            return;
        }
        s.gravity_to_floor(o, 0);
    }

    static void groundround_init(O& s, int slot, const CabState& cab) {  // 0x24934
        GameObject& o = s.obj(slot);
        o.z = cab.z + 10;
        s.place_from_cab(o, cab, 0, 30);
        f4a(o) = f54(o) = heading_quantize4(cab.heading16) >> 4;
        f52(o) = cab.heading16 >> 4;
        f4c(o) = 80;
        o.size = 0x100;
        f50(o) = f14(o) = f34(o) = f36(o) = f48(o) = f40(o) = 0;
        o.radius = 24;
        o.half_height = 32;
        f28(o) = 1;
        s.add_cab_velocity(o, cab);
        o.think = Think::GroundRound;
    }

    // groundround_think 0x2452c: rolls along the roads and homes on a vehicle ahead.
    static void groundround(O& s, int slot, const CabState& cab) {
        GameObject& o = s.obj(slot);
        if (s.gravity_to_floor(o, 0) == 1) {  // hard landing
            s.explode(slot, Think::Explosion);
            return;
        }
        int& st = f48(o);
        int& turn = f50(o);
        int& qhead = f4a(o);
        int& head = f52(o);
        int& tgt = f54(o);
        int& jflag = f56(o);
        if (turn != 0) {
            head = ai_turn_step(head, tgt, turn, s.fps_div(std::abs(turn)));
            if (tgt == head) {
                turn = 0;
                qhead = heading_quantize4(s16(tgt * 16)) >> 4;
            }
        } else if (tgt != head) {
            turn = ai_turn_shortest(head, tgt) << 3;
        }
        if (st == 1) {
            const GameObject& t = s.obj(std::clamp(f14(o), 0, O::kSlots - 1));
            tgt = wrap360(atan2_deg(s16(t.x - o.x), s16(o.y - t.y)) + 90);  // the bearing idiom
            turn = ai_turn_shortest(head, tgt) * s.fps_div(16);  // fps scaling applied twice
        } else {
            for (int i = 0; i < O::kPoolSize; ++i) {  // groundround_seek_target 0x24b18
                const int t = O::kPoolFirst + i;
                const GameObject& v = s.obj(t);
                if (!valid_target(v)) continue;
                const ViewPoint r = rel_view32(o, v, cab);
                if (-4 < r.x && r.x < 4 && 1 < r.z && r.z < 8) {
                    st = 1;
                    f14(o) = t;
                    break;
                }
            }
            // obj_lookahead_road(0x200) reads fps_div[512], past the table
            // (garbage in the original); the port extends the formula.
            const int ahead = std::max(1, 512 * 12 / O::kFps);
            SinCos sc = sincos16(s16(qhead * 16));
            o.vx = s16((sc.s * ahead) >> 11);
            o.vy = s16((sc.c * ahead) >> 11);
            const int block = s.block_at(o.x + o.vx, o.y + o.vy);
            const int road = s.level_.road_type[static_cast<size_t>(block)];
            if (jflag && block != f2e(o)) jflag = 0;
            f2e(o) = block;
            const int q = qhead;
            switch (road) {
                case 3:
                    if (!jflag) {
                        const int r = s.rand_.next() % 3;  // ai_cross_pick
                        if (r != 2) tgt = s.junction(3, q, r);
                        jflag = 1;
                        if (head != tgt) turn = ai_turn_shortest(head, tgt) * s.fps_div(16);
                    }
                    break;
                case 4: case 5: case 6: case 7:
                    if (!jflag) {  // ai_corner_turn_r12 0x16ddc
                        const int a = s.junction(road, q, 0);
                        if (a != -1) {
                            tgt = a;
                            turn = ai_turn_shortest(head, tgt) * 12;
                            jflag = 1;
                        }
                    }
                    break;
                case 8: case 9: case 10: case 11:
                    if (!jflag) {
                        const int e = s.junction(road, q, s.rand_.next() % 2);  // ai_tjunction_pick
                        if (e != -1) tgt = e;
                        jflag = 1;
                        if (head != tgt) turn = ai_turn_shortest(head, tgt) * s.fps_div(12);
                    }
                    break;
                default: break;
            }
        }
        f4c(o) = 80;
        s.set_velocity_polar(o, s16(head * 16), 80);
        if (s.projectile_move_and_hit(slot, 4) || ++f36(o) > s.fps_mul(90)) {
            o.size <<= 2;  // a 0x400 blast
            s.explode(slot, Think::Explosion);
            return;
        }
        o.x += o.vx;
        o.y += o.vy;
        if (--f40(o) < 0) {
            if (++o.frame > 3) o.frame = 0;
            f40(o) = s.fps_mul(1);
        }
        // groundround_draw 0x24a20
        const int a = wrap360(atan2_deg(s16(cab.x - o.x), s16(cab.y - o.y)) + head + 101);
        const int v = (2 * a) / 45;
        const bool mirror = (v & 4) != 0;
        const int d = v & 7;
        const int i = d < 4 ? (v & 3) : 8 - d;
        const int part = std::clamp(i * 4 + o.frame, 0, 19);
        s.draw_part(ArtMine4, part, groundround_dx(part), 0, mirror, o.x, o.y, o.z, o.size);
    }

    // --- slot 4: rear weapons ---
    static void fire_saw(O& s) {  // weapon4_fire_l1 0x2de50 (Ctrl never cleared)
        WeaponState& w = s.weapons_;
        if (--w.saw_ammo_ctr < 0) {
            --ammo_of(s, cur(s));
            w.saw_ammo_ctr = 8;
        }
        w.saw_active = 1;
        w.saw_flag = 1;
    }

    static void fire_backstabber(O& s, WeaponKeys& keys) {  // weapon4_fire_l2 0x2dea0: arm / disarm
        WeaponState& w = s.weapons_;
        keys.fire = false;
        const int x = kTubeX[std::clamp(ammo_of(s, 4), 0, 3)];
        if (!x) return;
        w.backstabber_armed = !w.backstabber_armed;
        w.ow51_light_frame = w.backstabber_armed ? 4 : 5;
        w.ow51_light_x = x;
        s.play_sound(5);  // CLICKER
    }

    // --- Space: the front machine gun (weapon_table entry 5) ---
    static void special_launch(O& s) {  // 0x26d40
        WeaponState& w = s.weapons_;
        if (w.inv.ammo[Inventory::kSpecial] && !w.special_active) {
            if (s.obj_spawn(Think::SpecialGunInit, 2)) {
                w.special_active = 1;
                s.play_sound(0xe);
            }
        }
    }

    static void special_init(O& s, int slot) {  // 0x26f28
        GameObject& o = s.obj(slot);
        f34(o) = s.rand_.next() % 3 + 4;
        f2a(o) = 2;
        o.think = Think::SpecialGun;
    }

    static void special_gun(O& s, int slot, const CabState& cab) {  // special_gun_think 0x26d88
        WeaponState& w = s.weapons_;
        GameObject& o = s.obj(slot);
        const int type = w.inv.level[Inventory::kSpecial];
        if (cab.hud_forward()) {
            w.flash_toggle ^= 1;
            if (w.flash_toggle == 0) {
                if (w.flash_div < 1 && ++w.flash_right_frame > 5) w.flash_right_frame = 0;
                w.flash_right = 1;
            } else {
                if (w.flash_div < 1 && ++w.flash_left_frame > 5) w.flash_left_frame = 0;
                w.flash_left = 1;
            }
        } else if (type > 1) {
            w.uzi_side = 1;
        }
        if (cab.anim_tick && --w.flash_div < 0) w.flash_div = 1;
        if (--f2a(o) < 1) {
            special_tracer_spawn(s, cab);
            f2a(o) = s.fps_mul(2);
        }
        if (--f34(o) == 0) {
            if (w.key_special) {
                f34(o) = s.fps_mul(1);
                s.play_sound(0xe);  // repeats every 2 frames
            } else {
                w.special_active = 0;
                s.kill(slot);  // no return: falls through
            }
        }
        if (++w.special_shot_ctr > s.fps_mul(1)) {  // 1 shot per fps_mul[1] + 1 frames
            w.special_shot_ctr = 0;
            special_hitscan(s, slot, cab);
            if (--w.inv.ammo[Inventory::kSpecial] == 0) {
                w.special_active = 0;
                s.kill(slot);
            }
        }
    }

    // special_hitscan_shot 0x26f78: 20 steps of 48 units; cause 6 is cleared at once.
    static void special_hitscan(O& s, int slot, const CabState& cab) {
        GameObject& o = s.obj(slot);
        o.x = cab.x;
        o.y = cab.y;
        o.z = cab.z;
        o.half_height = 4;
        o.radius = 16;
        int a = cab.heading16;
        if (s.weapons_.inv.level[Inventory::kSpecial] != 1)
            a = wrap16(cab.aim_heading16 + (cab.look > 0 ? -0x80 : cab.look < 0 ? 0x80 : 0));
        s.set_velocity_raw(o, a, 48);
        for (int i = 0; i < 20; ++i) {
            const int t = s.find_colliding(slot);
            if (t != -1) {
                s.take_weapon_damage(t, 6);
                GameObject& v = s.obj(t);
                v.hit_cause = 0;  // 0x27067: no cause-6 reactions from the MG
                if (v.cls == 4) {
                    o.x += v.vx;
                    o.y += v.vy;
                    f52(v) = cab.aim_heading16 >> 4;
                } else {
                    o.x += o.vx;
                    o.y += o.vy;
                }
                s.impact_fx_spawn(o.x, o.y, 0, 1, -1, cab.z);
                return;
            }
            WallHit hit;
            if (collide_sweep_block_walls(s.level_, o.x, o.y, -o.vx, -o.vy, o.z, hit)) {  // -v, like the cab
                s.impact_fx_spawn(s16(o.x + (hit.push_dx8 >> 2)), s16(o.y + (hit.push_dy8 >> 2)), 0, 0, 0, cab.z);
                return;
            }
            o.x += o.vx;
            o.y += o.vy;
        }
    }

    static void special_tracer_spawn(O& s, const CabState& cab) {  // 0x274ac
        WeaponState& w = s.weapons_;
        const int t = s.obj_spawn(Think::SpecialTracer, 2);
        if (!t) return;
        GameObject& o = s.obj(t);
        const int type = w.inv.level[Inventory::kSpecial];
        int dir;
        if (cab.look == 0 || type < 2) {
            w.tracer_side ^= 1;
            if (w.tracer_side) s.place_from_cab(o, cab, 28, 44);
            else s.place_from_cab(o, cab, -28, 64);
            o.z = cab.z + 8;
            dir = cab.fire_heading16 >> 4;
        } else {
            o.z = cab.z;
            o.x = cab.x - (cab.vx8 >> 3);
            o.y = cab.y - (cab.vy8 >> 3);
            const int j = 10 + s.rand_.next() % 2;
            dir = (cab.aim_heading16 >> 4) + (cab.look > 0 ? -j : j);
            s.offset_polar(o, cab.heading16, -5);
        }
        f3c(o) = 64 + s.rand_.next() % 32;  // unused
        dir = wrap360(dir);
        f4a(o) = f52(o) = dir;
        s.move_polar(o, dir * 16, 24);
        f34(o) = 1;
        f3a(o) = 20;
    }

    static void special_tracer(O& s, int slot, const CabState& cab) {  // 0x2771c
        GameObject& o = s.obj(slot);
        if (--f3a(o) < 0) {
            s.kill(slot);
            return;
        }
        s.move_polar(o, f4a(o) * 16, 128);
        s.add_cab_velocity(o, cab);
        s.draw_single(s.art_.bank(ArtGun1), 0, o.x, o.y, o.z, 0x80, -1);
    }
};

// ---------------------------------------------------------------------------

void ObjectSystem::weapon_cooldown_tick() {
    if (--weapons_.cooldown < 0) weapons_.cooldown = 0;
}

void ObjectSystem::game_key_commands(WeaponKeys& keys, const CabState& cab) {  // 0x2cb64
    using W = PlayerWeaponCode;
    if (keys.cycle) {
        keys.cycle = false;
        W::cycle(*this);
    }
    if (keys.special) W::special_launch(*this);  // auto-repeats; never cleared
    if (keys.fire) {
        W::fire(*this, keys, cab);
    } else {
        weapons_.saw_active = 0;
        weapons_.saw_contact = 0;
        weapons_.loop_a = weapons_.loop_b = -1;  // sound_loopA_stop / sound_loopB_stop
    }
    weapons_.key_fire = keys.fire;
    weapons_.key_special = keys.special;
}

// player_ram_objects 0x2e240 (player_think step 5): the saw's probe, 96 units
// ahead. It writes slot 0's x/y; the cab's real position is elsewhere.
void ObjectSystem::player_ram_objects(const CabState& cab) {
    WeaponState& w = weapons_;
    if (!w.saw_active) return;
    GameObject& p = obj(0);
    place_from_cab(p, cab, 0, 96);
    p.z = cab.z;
    p.half_height = 4;
    p.radius = 40;
    const int t = find_colliding(0);
    if (t == -1) return;
    GameObject& o = obj(t);
    if (o.cls == 4) {
        w.saw_contact = -3;
        if (o.type == 11) --o.hp;  // the boss
        else o.hp = 0;
        o.radius = 0;
        o.hit_cause = 100;
        for (int i = 0; i < 3; ++i) windscreen_splat_spawn(1, -1);  // blood
    } else if (o.cls == 3) {
        o.hp = wpn::s16(o.hp - economy_.weapons[20].damage);  // every frame
        w.saw_contact = 3;
    }
}

// The BACKSTABBER's charge (player_hit_vehicle 0x14a6c): weapon5_launch_cover
// 0x2df1c, then enemy_destroy. The cab's bump is the caller's.
void ObjectSystem::backstabber_fire(int slot, const CabState& cab) {
    WeaponState& w = weapons_;
    int& ammo = w.inv.ammo[4];
    (void)kCoverX;
    (void)kCoverFrame;  // (the cover is drawn from the ammo count by the cockpit)
    w.backstabber_armed = 0;
    w.ow51_light_frame = -1;
    --ammo;
    if (int t = obj_spawn(Think::ExplosionInFace, 2)) obj(t).frame = 0;  // purely visual
    enemy_destroy(slot, cab);
    obj(slot).state = 3;
    obj(slot).frame = 0;
}

void ObjectSystem::run_player_weapon(int slot, const CabState& cab) {
    using W = PlayerWeaponCode;
    switch (obj(slot).think) {
        case Think::RoofgunBurst: W::roofgun_burst(*this, slot, cab); break;
        case Think::RoofgunTracer: W::roofgun_tracer(*this, slot, cab); break;
        case Think::Shotgun: W::shotgun(*this, slot, cab); break;
        case Think::ShockerInit: W::shocker_init(*this, slot, cab); break;
        case Think::ShockerWave: W::shocker_wave(*this, slot, cab); break;
        case Think::BelcherInit: W::lobber_init(*this, slot, cab, false); break;
        case Think::Belcher: W::belcher(*this, slot, cab); break;
        case Think::FlamerInit: W::flamer_init(*this, slot); break;
        case Think::Flamer: W::flamer(*this, slot, cab); break;
        case Think::MortarInit: W::lobber_init(*this, slot, cab, true); break;
        case Think::Mortar: W::mortar(*this, slot, cab); break;
        case Think::MortarFragment: W::mortar_fragment(*this, slot); break;
        case Think::Fission: W::fission(*this, slot, cab); break;
        case Think::ReaperInit: W::reaper_init(*this, slot, cab); break;
        case Think::Reaper: W::reaper(*this, slot); break;
        case Think::HideShriekInit: W::homing_init(*this, slot, cab, false); break;
        case Think::SnakeBiteInit: W::homing_init(*this, slot, cab, true); break;
        case Think::HomingMissile: W::homing(*this, slot, cab); break;
        case Think::SnakeChild: W::snake_child(*this, slot); break;
        case Think::ObliteratorInit: W::obliterator_init(*this, slot, cab); break;
        case Think::Obliterator: W::obliterator(*this, slot, cab); break;
        case Think::ObliteratorBomb: W::obliterator_bomb(*this, slot, cab); break;
        case Think::WidowInit: W::widow_init(*this, slot, cab); break;
        case Think::Widow: W::widow(*this, slot, cab); break;
        case Think::DevastatorInit: W::devastator_init(*this, slot, cab); break;
        case Think::Devastator: W::devastator(*this, slot, cab); break;
        case Think::SpikeInit: W::spike_init(*this, slot, cab); break;
        case Think::SpikeMine: W::spike(*this, slot, cab); break;
        case Think::GroundRoundInit: W::groundround_init(*this, slot, cab); break;
        case Think::GroundRound: W::groundround(*this, slot, cab); break;
        case Think::SpecialGunInit: W::special_init(*this, slot); break;
        case Think::SpecialGun: W::special_gun(*this, slot, cab); break;
        case Think::SpecialTracer: W::special_tracer(*this, slot, cab); break;
        default: break;
    }
}

}  // namespace q
