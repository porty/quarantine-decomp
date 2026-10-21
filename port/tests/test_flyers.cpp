// The flyers (notes/actors_spec.md §4.10, notes/weapons_spec.md §3.8): the
// periodic spinners of PCITY and JCITY, the tag-48 patrol flyer, the flight
// modes (amode 0..5) of state 22, the plasma bolt, shooting them down, their
// collisions, the WCITY blimps' bob and shells, and the pool in a long run.

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <functional>

#include "game/objects.h"
#include "test.h"
#include "viewer/drive_scene.h"
#include "world/fixed.h"

namespace {

using q::GameObject;
using q::ObjectSystem;
using q::Think;

std::unique_ptr<q::GameData> open_data() {
    std::string dir = qtest::data_dir();
    if (dir.empty() || !std::filesystem::is_directory(dir)) SKIP("QUARANTINE_DATA not set");
    return std::make_unique<q::GameData>(dir);
}

GameObject& pool(q::DriveScene& s, int i) { return s.objects().obj(ObjectSystem::kPoolFirst + i); }

bool is_flyer(const GameObject& o) {
    return o.think == Think::Vehicle && o.state != 0 && (o.type == 11 || o.type == 12);
}

// The pool slot of a periodic spinner in its spawn frame (amode 5, +0x3c
// counted down once from 200), or -1.
int new_spinner(q::DriveScene& s) {
    for (int i = 0; i < ObjectSystem::kPoolSize; ++i) {
        const GameObject& o = pool(s, i);
        if (is_flyer(o) && o.type == 11 && o.state == 22 && o.attack_mode == 5 && o.vz == 199) return i;
    }
    return -1;
}

// Runs until the next periodic spinner appears; its pool index or -1.
int wait_spinner(q::DriveScene& s, int frames = 400) {
    q::DriveInput idle;
    for (int f = 0; f < frames; ++f) {
        s.simulate(idle, 1);
        const int i = new_spinner(s);
        if (i >= 0) return i;
    }
    return -1;
}

// The pool's other objects go idle (so nothing else touches a test flyer),
// and the periodic timer is far away.
void clear_others(q::DriveScene& s, int keep) {
    for (int i = 0; i < ObjectSystem::kPoolSize; ++i) {
        if (i == keep) continue;
        GameObject& o = pool(s, i);
        o = GameObject{};
        o.think = Think::StreetIdle;
    }
}

int bearing(int fx, int fy, int tx, int ty) {
    int t = q::atan2_deg(tx - fx, fy - ty) + 90;
    return t > 359 ? t - 360 : t;
}

int heading_diff(int a, int b) {
    int d = std::abs(a - b) % 360;
    return d > 180 ? 360 - d : d;
}

// Live plasma bolts (group 2).
std::vector<int> bolts(q::DriveScene& s) {
    std::vector<int> v;
    for (int k = 30; k < 48; ++k)
        if (s.objects().obj(k).think == Think::FlyerPlasma) v.push_back(k);
    return v;
}

// The cells 1..5 south of (x, y) are roads the cab can stand on (not water).
bool dry_south(const q::Level& lv, int x, int y) {
    for (int k = 1; k <= 5; ++k) {
        const int rt = lv.road_type[static_cast<size_t>(lv.map.at(x, y - k).block())];
        if (rt < 1 || rt > 11) return false;
    }
    return true;
}

int count_sound(const std::vector<int>& v, int id) { return static_cast<int>(std::count(v.begin(), v.end(), id)); }

// A PCITY spinner held still over the cab's road: the first periodic one,
// moved to (dx, dy) from the cab at height z with amode `amode`, the rest of
// the pool idle.
int held_spinner(q::DriveScene& s, int dx, int dy, int z, int amode) {
    const int i = wait_spinner(s);
    CHECK(i >= 0);
    clear_others(s, i);
    GameObject& o = pool(s, i);
    const auto cab = s.player().cab_state();
    o.x = cab.x + dx;
    o.y = cab.y + dy;
    o.z = z;
    o.speed = o.target_speed = 0;
    o.attack_mode = amode;
    o.last_block = 0;
    o.variant = 0;
    return i;
}

}  // namespace

TEST("flyers: the periodic spinner: PCITY and JCITY only, every 40 animation ticks, 2048 units from the cab") {
    auto data = open_data();
    for (int city = 0; city < 5; ++city) {
        q::DriveScene s(*data, city);
        q::DriveInput idle;
        std::vector<int> at;
        for (int f = 0; f < 1300; ++f) {
            const auto cab = s.player().cab_state();  // what spawn_dispatch sees
            s.simulate(idle, 1);
            const int i = new_spinner(s);
            if (i < 0) continue;
            at.push_back(f);
            const GameObject& o = pool(s, i);
            // Placed 2048 units away (obj_place_polar_from_cab); it has run
            // one frame at speed 64 (fps_div 27) since.
            const double d = std::hypot(o.x - o.vx - cab.x, o.y - o.vy - cab.y);
            CHECK(std::abs(d - 2048) <= 2);
            CHECK(o.z >= -203 && o.z <= -140);
            CHECK(o.target_speed >= 40 && o.target_speed <= 71);
            CHECK_EQ(o.tint, city == 2 ? 2 : 0);
            CHECK(o.fall == 0 || o.fall == 1);
            CHECK_EQ(o.group_index, (city == 2 ? 5 : 4) * 4);  // 0x8b4ec[city]
            CHECK(heading_diff(o.heading, bearing(o.x - o.vx, o.y - o.vy, cab.x, cab.y)) <= 1);  // heading for the cab
            CHECK_EQ(o.radius, 48);
            CHECK_EQ(o.half_height, 15);
        }
        if (city == 2 || city == 3) {
            CHECK(at.size() >= 6);
            CHECK(at[0] < 3);  // the timer starts at 0
            int exact = 0;
            for (size_t k = 1; k < at.size(); ++k) {
                CHECK_EQ((at[k] - at[k - 1]) % 120, 0);  // 40 ticks of 3 frames (a full pool skips one)
                exact += at[k] - at[k - 1] == 120;
            }
            CHECK(exact >= 4);
        } else {
            CHECK(at.empty());
        }
    }
}

TEST("flyers: the periodic spinners' directions are the cab heading plus multiples of 8 degrees") {
    auto data = open_data();
    q::DriveScene s(*data, 3);
    std::vector<int> seen;
    q::DriveInput idle;
    for (int n = 0; n < 6; ++n) {
        int i = -1;
        q::CabState cab;
        for (int f = 0; f < 400 && i < 0; ++f) {
            cab = s.player().cab_state();
            s.simulate(idle, 1);
            i = new_spinner(s);
        }
        CHECK(i >= 0);
        const GameObject& o = pool(s, i);
        // Undo the first frame's step to get the placement.
        const int px = o.x - o.vx, py = o.y - o.vy;
        const int dir = q::atan2_deg(py - cab.y, px - cab.x);  // compass bearing cab -> flyer
        const int rel = ((dir - (cab.heading16 >> 4)) % 360 + 360) % 360;
        CHECK(rel % 8 <= 1 || rel % 8 == 7);  // rand8*16 degrees (atan2_deg truncates)
        seen.push_back(rel);
    }
    std::sort(seen.begin(), seen.end());
    CHECK(std::unique(seen.begin(), seen.end()) - seen.begin() >= 3);
}

TEST("flyers: amode 5: the attack run sinks to -70, turns to the cab, sounds once, fires below -100, then leaves") {
    auto data = open_data();
    q::DriveScene s(*data, 2);
    const int i = held_spinner(s, 400, 300, -110, 5);
    GameObject& o = pool(s, i);
    o.vz = 200;
    o.heading = o.target_heading = 0;
    s.objects().take_sounds();
    q::DriveInput idle;
    int fired = 0, prev_z = o.z, ticks = 0, frames = 0;
    int flips = 0;
    while (o.attack_mode == 5 && frames < 260) {
        const int cooldown = o.cooldown, flag = o.last_block;
        s.simulate(idle, 1);
        auto snd = s.objects().take_sounds();
        if (o.last_block != flag) {  // SPINNER (sound 10) once, flag +0x2e
            ++flips;
            CHECK(count_sound(snd, 10) >= 1);
        }
        ++frames;
        CHECK_EQ(o.state, 22);
        CHECK(o.z == prev_z || o.z == prev_z + 1);  // one unit per animation tick towards -70
        ticks += o.z != prev_z;
        prev_z = o.z;
        if (o.cooldown > cooldown) {  // fired: cooldown fps_mul[8], counted down once
            CHECK_EQ(o.cooldown, 17);
            CHECK(o.z > -100);  // only below z -100
            auto b = bolts(s);
            CHECK(!b.empty());
            const GameObject& bolt = s.objects().obj(b.back());
            CHECK_EQ(bolt.size, 0x180);
            ++fired;
        }
    }
    CHECK_EQ(frames, 201);  // +0x3c from 200 to -1
    CHECK_EQ(o.attack_mode, 4);
    CHECK_EQ(o.variant, 0);
    CHECK(ticks > 30);
    CHECK(heading_diff(o.heading, bearing(o.x, o.y, s.player().cab_state().x, s.player().cab_state().y)) <= 1);
    CHECK(fired >= 3);
    CHECK_EQ(o.last_block, 1);
    CHECK_EQ(flips, 1);
    // amode 4: up 8 a frame; above -400 the slot goes idle.
    int z = o.z, n = 0;
    while (o.think == Think::Vehicle && n < 100) {
        s.simulate(idle, 1);
        ++n;
        if (o.think == Think::Vehicle) CHECK_EQ(o.z, z - 8);
        z -= 8;
    }
    CHECK(o.think == Think::StreetIdle);
    CHECK(o.z < -400);
    s.simulate(idle, 1);
    CHECK_EQ(o.state, 0);
}

TEST("flyers: amode 0: the tag-48 flyer spins on the spot, aims at a near cab and fires") {
    auto data = open_data();
    q::DriveScene s(*data, 2);
    const q::Level& lv = s.level();
    int cx = -1, cy = -1;
    for (int y = 8; y < lv.map.height - 8 && cx < 0; ++y)
        for (int x = 8; x < lv.map.width - 8 && cx < 0; ++x)
            if (lv.map.at(x, y).tag() == 48) { cx = x; cy = y; }
    CHECK(cx >= 0);
    q::DriveInput idle;
    s.player().spawn(cx * 512 + 256, (cy - 5) * 512 + 256, 0);  // the probe row reaches the cell
    int slot = -1;
    for (int f = 0; f < 60 && slot < 0; ++f) {
        s.simulate(idle, 1);
        for (int i = 0; i < ObjectSystem::kPoolSize; ++i) {
            const GameObject& o = pool(s, i);
            if (is_flyer(o) && (o.x >> 9) == cx && (o.y >> 9) == cy && o.attack_mode == 0) slot = i;
        }
    }
    CHECK(slot >= 0);
    clear_others(s, slot);
    GameObject& o = pool(s, slot);
    CHECK_EQ(o.type, 11);
    CHECK_EQ(o.z, -120);
    CHECK_EQ(o.tint, 2);
    CHECK_EQ(o.x & 511, 256);
    CHECK_EQ(o.target_speed, 0);
    // Far (80 x 32 units ahead): phase 0 turns through the 16 patrol headings, one per tick.
    static constexpr int kPatrol[16] = {0, 25, 45, 75, 90, 115, 135, 165, 180, 205, 225, 255, 270, 295, 325, 345};
    int steps = 0;
    for (int f = 0; f < 60; ++f) {
        const int step = o.flyer_step;
        s.simulate(idle, 1);
        CHECK_EQ(o.variant, 0);
        if (o.flyer_step != step) {
            ++steps;
            CHECK_EQ(o.flyer_step, (step + 1) % 16);
            CHECK_EQ(o.heading, kPatrol[o.flyer_step]);
        }
        CHECK_EQ(o.x >> 9, cx);  // it stays in its cell
    }
    CHECK(steps >= 18 && steps <= 21);  // an animation tick every 3 frames
    // The cab 2 cells away (within 40 x 32): phase 1 turns to it, phase 2 fires.
    s.player().spawn(cx * 512 + 256, (cy - 2) * 512 + 256, 0);
    bool aimed = false, shot = false;
    for (int f = 0; f < 120 && !shot; ++f) {
        s.simulate(idle, 1);
        aimed |= o.variant == 1;
        for (int k : bolts(s)) {
            const GameObject& b = s.objects().obj(k);
            shot = true;
            CHECK_EQ(o.variant, 0);
            CHECK_EQ(o.flyer_step, b.lane_dir / 16);
            CHECK(heading_diff(b.lane_dir, 180) < 15);  // the cab is to the south
            // speed = trunc(distance / 7) (x87), about 1024 / 7
            CHECK(b.speed >= 140 && b.speed <= 150);
            CHECK(o.cooldown >= 16);
        }
    }
    CHECK(aimed);
    CHECK(shot);
    // Out of range again on both axes (more than 56 x 32): back to the patrol.
    o.variant = 1;
    s.player().spawn(cx * 512 + 256 + 2048, cy * 512 + 256 - 2048, 0);
    s.simulate(idle, 1);
    CHECK_EQ(o.variant, 0);
}

TEST("flyers: amodes 1, 2 and 3: climb, circle, crash dive") {
    auto data = open_data();
    q::DriveInput idle;
    {   // amode 1: 2 units a frame to z -10; patrol once the cab is within 32 x 32
        q::DriveScene s(*data, 2);
        const int i = held_spinner(s, 1800, 1800, -60, 1);
        GameObject& o = pool(s, i);
        for (int f = 0; f < 5; ++f) {
            s.simulate(idle, 1);
            CHECK_EQ(o.z, -60 + 2 * (f + 1));
        }
        s.simulate(idle, 30);
        CHECK_EQ(o.z, -10);
        CHECK_EQ(o.attack_mode, 1);
        const auto cab = s.player().cab_state();
        o.x = cab.x + 100;
        o.y = cab.y + 100;
        s.simulate(idle, 1);
        CHECK_EQ(o.attack_mode, 0);
    }
    for (int fall : {0, 1}) {  // amode 2: +1 degree a frame for +0x3c frames, then 3 + (+0x3a != 0)
        q::DriveScene s(*data, 2);
        const int i = held_spinner(s, 200, 200, -150, 2);
        GameObject& o = pool(s, i);
        o.vz = 5;
        o.fall = fall;
        o.heading = o.target_heading = 358;
        s.objects().take_sounds();
        const int want[5] = {359, 0, 1, 2, 3};
        for (int f = 0; f < 5; ++f) {
            s.simulate(idle, 1);
            CHECK_EQ(o.heading, want[f]);
            CHECK_EQ(o.target_heading, want[f]);
        }
        CHECK_EQ(o.attack_mode, 2);
        s.simulate(idle, 1);  // +0x3c reaches -1: the heading stays
        CHECK_EQ(o.attack_mode, fall ? 4 : 3);
        CHECK_EQ(o.heading, 3);
        CHECK_EQ(count_sound(s.objects().take_sounds(), 10), 1);  // near: SPINNER once
    }
    {   // amode 3: 12 a frame down, burning; an air burst at twice the size 20 above the floor
        q::DriveScene s(*data, 2);
        const int i = held_spinner(s, 600, 600, -200, 3);
        GameObject& o = pool(s, i);
        o.target_speed = 5;
        const int size = o.size;
        s.objects().take_sounds();
        s.simulate(idle, 1);
        CHECK_EQ(o.z, -188);
        CHECK_EQ(o.target_speed, 4);
        const size_t drawn = s.objects().draw_list().size();
        CHECK(drawn >= 3);  // shadow, body and the flames (type 11 in amode 3)
        int f = 0;
        while (o.state == 22 && f < 40) {
            s.simulate(idle, 1);
            ++f;
        }
        CHECK_EQ(o.state, 3);
        CHECK_EQ(o.spin, 3);
        CHECK_EQ(o.size, size * 2);
        CHECK(o.z > -30 && o.z < 10);
        auto snd = s.objects().take_sounds();
        CHECK(count_sound(snd, 0x24) + count_sound(snd, 0x25) >= 1);
        s.simulate(idle, 14);
        CHECK_EQ(o.state, 0);  // the burst is over, the slot is free
    }
}

TEST("flyers: the plasma bolt: falls onto the cab for 3 or fizzles out on the ground") {
    auto data = open_data();
    q::DriveInput idle;
    q::DriveScene s(*data, 2);
    // Right above the cab: speed 0, it falls fps_div[18] a frame onto it.
    const int i = held_spinner(s, 0, 0, -90, 5);
    GameObject& o = pool(s, i);
    o.vz = 500;
    o.cooldown = 0;
    o.radius = 0;  // (no collision with the cab while it hovers)
    s.player().set_armour(0, 0);
    const int hull = s.player().hull();
    s.simulate(idle, 1);
    auto b = bolts(s);
    CHECK_EQ(b.size(), size_t{1});
    const int k = b[0];
    CHECK_EQ(s.objects().obj(k).speed, 0);
    o.cooldown = 1000;  // no more
    int f = 0;
    while (s.objects().obj(k).think == Think::FlyerPlasma && f < 40) {
        const int z = s.objects().obj(k).z;
        s.simulate(idle, 1);
        if (s.objects().obj(k).think == Think::FlyerPlasma) CHECK_EQ(s.objects().obj(k).z, z + 7);
        ++f;
    }
    CHECK(s.objects().obj(k).think != Think::FlyerPlasma);
    CHECK_EQ(s.player().hull(), hull - 3);
    // Away from the cab: it lands and is gone without hurting anyone.
    GameObject& p = s.objects().obj(k);
    p = GameObject{};
    p.think = Think::FlyerPlasma;
    const auto cab = s.player().cab_state();
    p.x = cab.x + 1500;
    p.y = cab.y;
    p.z = -40;
    p.size = 0x180;
    p.lane_dir = p.heading = 90;
    p.speed = 10;
    f = 0;
    while (p.think == Think::FlyerPlasma && f < 40) {
        s.simulate(idle, 1);
        ++f;
    }
    CHECK(p.think == Think::Free);
    CHECK(f >= 7 && f <= 12);
    CHECK_EQ(s.player().hull(), hull - 3);
    CHECK(p.x > cab.x + 1500);
}

TEST("flyers: shot down, hit by a missile, rammed by the cab, two spinners collide") {
    auto data = open_data();
    q::DriveInput idle;
    {   // a fatal hit (not a gun at speed): an air burst in the sky
        q::DriveScene s(*data, 2);
        const int i = held_spinner(s, 900, 900, -150, 5);
        GameObject& o = pool(s, i);
        o.hp = 0;
        o.hit_cause = 3;
        s.objects().take_sounds();
        s.simulate(idle, 1);
        CHECK_EQ(o.state, 3);
        CHECK_EQ(o.spin, 3);
        auto snd = s.objects().take_sounds();
        CHECK(count_sound(snd, 0x24) + count_sound(snd, 0x25) >= 1);
        s.simulate(idle, 12);  // BLAMMOG 12..23
        CHECK_EQ(o.state, 3);
        s.simulate(idle, 2);   // released, then idle
        CHECK_EQ(o.state, 0);
    }
    {   // a fatal gun hit at speed: out of control (state 9)
        q::DriveScene s(*data, 2);
        const int i = held_spinner(s, 900, 900, -150, 5);
        GameObject& o = pool(s, i);
        o.speed = o.target_speed = 40;
        o.hp = 0;
        o.hit_cause = 1;
        s.simulate(idle, 1);
        CHECK(o.state == 9 || o.state == 3);
    }
    {   // a missile hit with hp left: spun (state 8), then it flies away (state 22, amode 4)
        q::DriveScene s(*data, 2);
        const int i = held_spinner(s, 900, 900, -150, 5);
        GameObject& o = pool(s, i);
        o.speed = 20;
        o.hp = 50;
        o.hit_cause = 3;
        s.simulate(idle, 1);
        CHECK_EQ(o.state, 8);
        int f = 0;
        while (o.state == 8 && f < 100) {
            s.simulate(idle, 1);
            ++f;
        }
        CHECK_EQ(o.state, 22);
        CHECK_EQ(o.attack_mode, 4);
        const int z = o.z;
        s.simulate(idle, 1);
        CHECK_EQ(o.z, z - 8);
    }
    {   // down at the cab's height, ahead of the cab at rest: knocked (state 8) like a parked
        // vehicle, then it flies away (knocked 0x19a48: state 22, amode 4)
        q::DriveScene s(*data, 2);
        const int i = held_spinner(s, 0, 0, 0, 0);
        GameObject& o = pool(s, i);
        const auto cab = s.player().cab_state();
        const q::SinCos sc = q::sincos16(cab.heading16);
        o.x = cab.x + ((sc.s * 60) >> 11);
        o.y = cab.y + ((sc.c * 60) >> 11);
        o.z = cab.z;
        s.simulate(idle, 1);
        CHECK_EQ(o.state, 8);
        CHECK(o.knock > 0);  // pushed away (knock decays by fps_div[128] a frame)
        for (int n = 0; n < 100 && o.state == 8; ++n) s.simulate(idle, 1);
        CHECK_EQ(o.state, 22);
        CHECK_EQ(o.attack_mode, 4);
    }
    {   // beside the cab: state 19 like any vehicle (the flight code no longer runs: a quirk)
        q::DriveScene s(*data, 2);
        const int i = held_spinner(s, 0, 0, 0, 0);
        GameObject& o = pool(s, i);
        const auto cab = s.player().cab_state();
        const q::SinCos sc = q::sincos16(cab.heading16 + 0x5a0);
        o.x = cab.x + ((sc.s * 60) >> 11);
        o.y = cab.y + ((sc.c * 60) >> 11);
        o.z = cab.z;
        s.simulate(idle, 1);
        CHECK_EQ(o.state, 19);
        CHECK_EQ(o.target_speed, -12);
    }
    {   // two spinners: the one whose think runs first is destroyed and sets the other's
        // amode 3; the other's think then meets the wreck (still collidable until its
        // state-3 frame clears +0x3e) and is destroyed too, in the same frame
        q::DriveScene s(*data, 2);
        const int i = held_spinner(s, 900, 900, -150, 5);
        const int j = (i + 1) % ObjectSystem::kPoolSize;
        pool(s, j) = pool(s, i);
        const int first = std::min(i, j), second = std::max(i, j);
        s.simulate(idle, 1);
        CHECK_EQ(pool(s, first).state, 3);
        CHECK_EQ(pool(s, second).state, 3);
        CHECK_EQ(pool(s, first).attack_mode, 3);
        CHECK_EQ(pool(s, first).spin, 3);
        CHECK_EQ(pool(s, second).spin, 3);
    }
}

TEST("flyers: the WCITY blimp bobs and lobs plasma shells at a near cab") {
    auto data = open_data();
    q::DriveScene s(*data, 4);
    const q::Level& lv = s.level();
    int cx = -1, cy = -1;
    for (int y = 8; y < lv.map.height - 8 && cx < 0; ++y)
        for (int x = 8; x < lv.map.width - 8 && cx < 0; ++x)
            if (lv.map.at(x, y).tag() == 38 && dry_south(lv, x, y)) { cx = x; cy = y; }
    CHECK(cx >= 0);
    q::DriveInput idle;
    s.player().spawn(cx * 512 + 256, (cy - 5) * 512 + 256, 0);
    int slot = -1;
    for (int f = 0; f < 60 && slot < 0; ++f) {
        s.simulate(idle, 1);
        for (int i = 0; i < ObjectSystem::kPoolSize; ++i) {
            const GameObject& o = pool(s, i);
            if (is_flyer(o) && (o.x >> 9) == cx && (o.y >> 9) == cy) slot = i;
        }
    }
    CHECK(slot >= 0);
    GameObject& o = pool(s, slot);
    CHECK_EQ(o.type, 12);
    CHECK_EQ(o.size, 0x400);
    CHECK_EQ(o.tint, 5);
    // fly_bob: the z follows table 0x8b516, one entry per animation tick.
    int zmin = o.z, zmax = o.z;
    for (int f = 0; f < 60; ++f) {
        s.simulate(idle, 1);
        zmin = std::min(zmin, o.z);
        zmax = std::max(zmax, o.z);
    }
    CHECK(zmax - zmin >= 2 && zmax - zmin <= 12);
    // Within 32 x 32 units: it turns to the cab and fires shells every fps_mul[5] frames.
    s.player().spawn(cx * 512 + 256, (cy - 1) * 512 + 256, 0);
    int shells = 0;
    for (int f = 0; f < 60; ++f) {
        const int cooldown = o.cooldown;
        s.simulate(idle, 1);
        if (o.cooldown > cooldown) {
            CHECK_EQ(o.cooldown, 10);  // fps_mul[5], counted down once
            ++shells;
            bool shell = false;
            for (int k = 30; k < 48; ++k) shell |= s.objects().obj(k).think == Think::PlasmaShell;
            CHECK(shell);
        }
    }
    CHECK(shells >= 4);
    CHECK_EQ(s.games_over(), 0);
    CHECK(heading_diff(o.heading, 180) < heading_diff(0, 180));  // turning to the cab
}

TEST("flyers: soak: 6000 frames of driving in PCITY and JCITY, the flyers never fill the pool") {
    auto data = open_data();
    for (int city : {2, 3}) {
        q::DriveScene s(*data, city);
        q::DriveInput in;
        int maxfly = 0, spawned = 0, attacking = 0, leaving = 0;
        for (int f = 0; f < 6000; ++f) {
            in.up = (f / 200) % 3 != 2;
            in.left = (f / 50) % 7 == 3;
            s.simulate(in, 1);
            int fly = 0;
            for (int i = 0; i < ObjectSystem::kPoolSize; ++i) {
                const GameObject& o = pool(s, i);
                if (!is_flyer(o)) continue;
                ++fly;
                attacking += o.attack_mode == 5;
                leaving += o.attack_mode == 4;
            }
            spawned += new_spinner(s) >= 0;
            maxfly = std::max(maxfly, fly);
            CHECK(fly <= 6);
        }
        CHECK(spawned >= 20);
        CHECK(maxfly >= 2);
        CHECK(attacking > 0);
        CHECK(leaving > 0);
    }
}
