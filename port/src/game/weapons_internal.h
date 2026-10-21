#pragma once
// Helpers shared by weapons.cpp, effects.cpp and enemy_weapons.cpp.
//
// notes/weapons_spec.md writes record words by offset (o.34 is the s16 at
// +0x34). Projectiles and effects reuse the GameObject fields that the
// vehicles named; these accessors give the offsets back, so the code can
// follow the spec line by line.

#include <cstdint>

#include "game/objects.h"
#include "world/fixed.h"

namespace q::wpn {

inline int& f14(GameObject& o) { return o.lane; }
inline int& f21(GameObject& o) { return o.spin; }  // byte; 99 = silent explosion
inline int& f26(GameObject& o) { return o.group_index; }
inline int& f28(GameObject& o) { return o.type; }
inline int& f2a(GameObject& o) { return o.body_angle; }
inline int& f2c(GameObject& o) { return o.junction_latch; }
inline int& f2e(GameObject& o) { return o.last_block; }
inline int& f30(GameObject& o) { return o.fire_step; }
inline int& f32(GameObject& o) { return o.cooldown; }
inline int& f34(GameObject& o) { return o.variant; }
inline int& f36(GameObject& o) { return o.turret_target; }
inline int& f38(GameObject& o) { return o.flyer_step; }
inline int& f3a(GameObject& o) { return o.fall; }
inline int& f3c(GameObject& o) { return o.vz; }  // 0x291 = the explosion sound was played
inline int& f40(GameObject& o) { return o.seq_timer; }
inline int& f48(GameObject& o) { return o.state; }
inline int& f4a(GameObject& o) { return o.lane_dir; }
inline int& f4c(GameObject& o) { return o.speed; }
inline int& f50(GameObject& o) { return o.turn_sign; }
inline int& f52(GameObject& o) { return o.heading; }
inline int& f54(GameObject& o) { return o.target_heading; }
inline int& f56(GameObject& o) { return o.junction_phase; }

inline int s16(int v) { return static_cast<int16_t>(v); }
inline int s8(int v) { return static_cast<int8_t>(v); }
inline int wrap360(int h) {
    h %= 360;
    return h < 0 ? h + 360 : h;
}
// The usual one-step a16 wrap of the original (> 0x1670 or < 0).
inline int wrap16(int a) {
    if (a > 0x1670) a -= 0x1680;
    if (a < 0) a += 0x1680;
    return a;
}

// The enemy-AI turning helpers that missiles and the roller mine reuse
// (weapons_spec §1.6.2). Headings in whole degrees.
// ai_turn_dir 0x16ed8 (and the same rule in ai_set_turn_target 0x16260).
inline int ai_turn_dir(int head, int tgt) {
    const int d = tgt - head;
    return d < 0 ? (d <= -180 ? 1 : -1) : (d < 180 ? 1 : -1);
}
// ai_turn_dir_shortest 0x16e90.
inline int ai_turn_shortest(int head, int tgt) {
    const int d = head - tgt < 0 ? tgt - head : head - tgt;
    if (tgt < head) return d > 179 ? 1 : -1;
    return d < 180 ? 1 : -1;
}
// ai_turn_step 0x169ac: s = fps_div[r] degrees towards tgt, snapping onto it.
inline int ai_turn_step(int head, int tgt, int turn, int s) {
    int n;
    if (turn < 0) {
        n = head - s;
        if (n <= tgt && n - tgt > -180) n = tgt;
        else if (n < 0) n += 360;
    } else {
        n = head + s;
        if (n >= tgt && n - tgt < 180) n = tgt;
        else if (n > 359) n -= 360;
    }
    return n;
}

// The 16-view index of an object with heading h seen from the cab
// (tracer_draw 0x4dfe4, walking_mine_draw 0x23138, missile_draw_rotated
// 0x28bf0): view 0..8 and mirror.
inline void view16(const CabState& cab, const GameObject& o, int h, int& v, bool& mirror) {
    int a = atan2_deg(s16(cab.x - o.x), s16(cab.y - o.y)) + h + 101;
    if (a > 359) a -= 360;
    if (a > 359) a -= 360;
    v = ((2 * a) / 45 + 8) & 15;
    mirror = false;
    if (v > 8) {
        v = 16 - v;
        mirror = true;
    }
}

// The explosion part tables 0x89ee4 (BLAMMOG 12..23) and 0x89f74 (0..11):
// offsets (dx, dy) of frame i.
constexpr int kBlammogOff[12][2] = {{0, 0}, {2, 1}, {2, 3}, {3, 1}, {3, 1}, {3, 1},
                                    {4, 1}, {2, 1}, {1, 1}, {2, 1}, {2, 1}, {2, 0}};

// The rotated missile part tables 0x86344 (MISSILE) and 0x863e8 (EMISSILE):
// frame, dx, dy for view v 0..8.
constexpr int kMissileParts[9][3] = {{0, 0, 0},   {15, -3, 1}, {14, -3, 1}, {13, -3, 0}, {12, -4, 0},
                                     {11, -3, 0}, {10, -4, 0}, {9, -5, 0},  {8, 1, 0}};

// The per-level projectile banks (table 0x86d00, pointers 0x8f738..0x8f74c).
inline ArtSet cannon_bank(int level) { return level == 2 ? ArtCannon4 : ArtCannon1; }
inline ArtSet plasma_bank(int level) {
    return static_cast<ArtSet>(ArtPlasma1 + (level < 1 ? 0 : level > 4 ? 3 : level - 1));
}
inline ArtSet missile_bank(int level) { return level == 1 ? ArtMissile1 : level == 3 ? ArtMissile3 : ArtMissile2; }
inline ArtSet mine_bank(int level) { return static_cast<ArtSet>(ArtMine1 + (level < 1 ? 0 : level > 4 ? 3 : level - 1)); }

}  // namespace q::wpn
