// Street objects from the map tags and the trigger zones (notes/actors_spec.md
// §6): spawning per city, the hazards' contact with the cab and with
// vehicles, the burning drum, the turrets, the molotov throwers, the missile
// launchers and the drones.

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <optional>

#include "game/objects.h"
#include "test.h"
#include "viewer/drive_scene.h"
#include "world/level.h"

namespace {

using q::GameObject;
using q::ObjectSystem;
using q::Think;

std::unique_ptr<q::GameData> open_data() {
    std::string dir = qtest::data_dir();
    if (dir.empty() || !std::filesystem::is_directory(dir)) SKIP("QUARANTINE_DATA not set");
    return std::make_unique<q::GameData>(dir);
}

int road_type(const q::Level& lv, int cx, int cy) {
    return lv.road_type[static_cast<size_t>(lv.map.at(cx, cy).block())];
}

// The cells carrying a tag (or a block id when block is true) that the probe
// can reach from 5 cells south.
std::vector<std::pair<int, int>> cells_with(const q::Level& lv, int value, bool block = false,
                                            const std::function<bool(int, int)>& ok = {}) {
    std::vector<std::pair<int, int>> out;
    for (int y = 6; y < lv.map.height - 1; ++y)
        for (int x = 3; x < lv.map.width - 3; ++x) {
            const int v = block ? lv.map.at(x, y).block() : lv.map.at(x, y).tag();
            if (v == value && (!ok || ok(x, y))) out.emplace_back(x, y);
        }
    return out;
}

// Live street-pool slots whose think is t and that sit in cell (cx, cy).
std::vector<int> in_cell(q::DriveScene& s, int cx, int cy, std::optional<Think> t = std::nullopt) {
    std::vector<int> v;
    for (int i = 0; i < ObjectSystem::kPoolSize; ++i) {
        const int slot = ObjectSystem::kPoolFirst + i;
        const GameObject& o = s.objects().obj(slot);
        if (o.state == 0 || o.think == Think::StreetIdle) continue;
        if ((o.x >> 9) != cx || (o.y >> 9) != cy) continue;
        if (t && o.think != *t) continue;
        v.push_back(slot);
    }
    return v;
}

// The cab 5 cells south of a cell, facing +y: the probe row reaches it.
// Runs until `count` objects of think t are in the cell (at most 60 frames).
std::vector<int> spawn_at(q::DriveScene& s, int cx, int cy, Think t, size_t count = 1) {
    q::DriveInput idle;
    s.player().spawn(cx * 512 + 256, (cy - 5) * 512 + 256, 0);
    for (int f = 0; f < 60; ++f) {
        s.simulate(idle, 1);
        auto v = in_cell(s, cx, cy, t);
        if (v.size() >= count) return v;
    }
    return in_cell(s, cx, cy, t);
}

// The scene's damage word i of ENEMY.ENC for its level (0xa9160).
int enemy_dmg(q::DriveScene& s, int i) {
    return s.objects().enemy().damage[static_cast<size_t>(s.level().city)][static_cast<size_t>(i)];
}

}  // namespace

TEST("street objects: the street tags per city match the spec's counts") {
    auto data = open_data();
    // actors_spec §2.3 / §6.2: cells per tag in CITY / KCITY / PCITY / JCITY / WCITY.
    struct Row { int tag; int n[5]; };
    const Row rows[] = {
        {1, {21, 211, 285, 25, 1}},  {4, {24, 40, 0, 43, 15}},  {7, {0, 10, 0, 1, 1}},   {10, {32, 34, 130, 15, 16}},
        {13, {22, 9, 58, 5, 37}},    {16, {25, 3, 3, 41, 63}},  {19, {2, 107, 182, 3, 7}}, {20, {32, 26, 0, 42, 0}},
        {22, {16, 3, 1, 6, 78}},     {23, {14, 11, 79, 1, 72}}, {24, {4, 2, 0, 0, 0}},    {27, {3, 0, 0, 29, 21}},
        {29, {3, 13, 10, 41, 26}},   {39, {7, 5, 0, 3, 3}},     {50, {15, 65, 0, 63, 20}}, {51, {0, 2, 0, 0, 0}},
        {53, {0, 0, 0, 0, 0}},       {55, {3, 4, 0, 0, 0}},
    };
    for (int c = 0; c < 5; ++c) {
        const q::Level lv = q::Level::load(*data, c);
        std::array<int, 64> n{};
        for (const auto& cell : lv.map.cells) ++n[static_cast<size_t>(cell.tag())];
        for (const Row& r : rows) CHECK_EQ(n[static_cast<size_t>(r.tag)], r.n[c]);
    }
    const q::Level s = q::Level::load(*data, 5);  // SCITY has no tags
    for (const auto& cell : s.map.cells) CHECK_EQ(cell.tag(), 0);
}

TEST("street objects: each hazard tag spawns its class at its place in the cell") {
    auto data = open_data();
    struct Case { int city, tag; Think think; int cls, z, radius, hh, hp, state; };
    const Case cases[] = {
        {1, 1, Think::Disc, 5, 14, 10, 10, 1, 1},       {1, 4, Think::Barrel, 0, 10, 10, 10, 2, 2},
        {1, 7, Think::HangBomb, 6, -24, 10, 20, 1, 1},  {1, 10, Think::Balloon, 10, -12, 10, 20, 1, 1},
        {0, 13, Think::Spikes, 8, 16, 10, 10, 1000, 1}, {3, 16, Think::Spikes, 8, 16, 10, 10, 1000, 1},
    };
    for (const Case& k : cases) {
        q::DriveScene s(*data, k.city);
        auto cells = cells_with(s.level(), k.tag);
        CHECK(!cells.empty());
        const auto [cx, cy] = cells[cells.size() / 2];
        auto v = spawn_at(s, cx, cy, k.think);
        CHECK_EQ(v.size(), size_t{1});  // cell bit 7: one object per tag
        q::DriveInput idle;
        s.simulate(idle, 1);  // the init ran in the spawn frame; the steady think draws from the next
        const GameObject& o = s.objects().obj(v[0]);
        CHECK_EQ(o.cls, k.cls);
        CHECK_EQ(o.z, k.z);
        CHECK_EQ(o.radius, k.radius);
        CHECK_EQ(o.half_height, k.hh);
        CHECK_EQ(o.hp, k.hp);
        CHECK_EQ(o.state, k.state);
        CHECK_EQ(o.size, 256);
        CHECK_EQ(o.tag_cell, cy * s.level().map.width + cx);
        const int lx = o.x & 511, ly = o.y & 511;
        if (k.tag == 7 || k.tag == 1 || k.tag == 4 || k.tag == 13) {  // variant 0: the centre
            CHECK_EQ(lx, 256);
            CHECK_EQ(ly, 256);
        }
        if (k.tag == 10) CHECK((lx == 356 && ly == 256));  // obj_place_offset3(0)
        if (k.tag == 16) {  // phase B, lane 0
            CHECK_EQ(o.turret_target, 1);
            CHECK_EQ(lx, 256);
        }
        // The objects are drawn.
        bool drawn = false;
        for (const q::RenderActor& a : s.objects().draw_list()) drawn |= a.x == o.x && a.y == o.y && a.z == o.z;
        CHECK(drawn);
    }
}

TEST("street objects: lanes and the combined tags (two and three objects)") {
    auto data = open_data();
    {  // tag 2: lane 1 of a straight road (100 units left of the centre line)
        q::DriveScene s(*data, 1);
        auto cells = cells_with(s.level(), 2, false, [&](int x, int y) { return road_type(s.level(), x, y) == 1; });
        CHECK(!cells.empty());
        auto v = spawn_at(s, cells[0].first, cells[0].second, Think::Disc);
        CHECK_EQ(v.size(), size_t{1});
        CHECK_EQ(s.objects().obj(v[0]).x & 511, 156);
        CHECK_EQ(s.objects().obj(v[0]).y & 511, 256);
    }
    {  // tag 19: two discs, the extra in lane 2 (pool index >= 5, no cell link)
        q::DriveScene s(*data, 1);
        auto cells = cells_with(s.level(), 19, false, [&](int x, int y) { return road_type(s.level(), x, y) == 2; });
        CHECK(!cells.empty());
        auto v = spawn_at(s, cells[0].first, cells[0].second, Think::Disc, 2);
        CHECK_EQ(v.size(), size_t{2});
        std::vector<int> ys;
        int linked = 0;
        for (int slot : v) {
            const GameObject& o = s.objects().obj(slot);
            ys.push_back(o.y & 511);
            CHECK_EQ(o.x & 511, 256);
            linked += o.tag_cell >= 0;
        }
        std::sort(ys.begin(), ys.end());
        CHECK((ys == std::vector<int>{156, 356}));
        CHECK_EQ(linked, 1);
    }
    {  // tag 27: a full-width spike strip of phase A
        q::DriveScene s(*data, 3);
        auto cells = cells_with(s.level(), 27, false, [&](int x, int y) { return road_type(s.level(), x, y) == 1; });
        CHECK(!cells.empty());
        auto v = spawn_at(s, cells[0].first, cells[0].second, Think::Spikes, 3);
        CHECK_EQ(v.size(), size_t{3});
        std::vector<int> xs;
        for (int slot : v) {
            xs.push_back(s.objects().obj(slot).x & 511);
            CHECK_EQ(s.objects().obj(slot).turret_target, 0);
        }
        std::sort(xs.begin(), xs.end());
        CHECK((xs == std::vector<int>{156, 256, 356}));
    }
    {  // tag 25: disc (lane 1), spikes (centre), disc (lane 2)
        q::DriveScene s(*data, 1);
        auto cells = cells_with(s.level(), 25, false, [&](int x, int y) { return road_type(s.level(), x, y) == 1; });
        CHECK(!cells.empty());
        const auto [cx, cy] = cells[0];
        auto discs = spawn_at(s, cx, cy, Think::Disc, 2);
        CHECK_EQ(discs.size(), size_t{2});
        CHECK_EQ(in_cell(s, cx, cy, Think::Spikes).size(), size_t{1});
    }
    {  // tag 29 (variant 0): spikes A in lane 1, spikes B in lane 2, a disc in the centre
        q::DriveScene s(*data, 3);
        auto cells = cells_with(s.level(), 29, false, [&](int x, int y) { return road_type(s.level(), x, y) == 1; });
        CHECK(!cells.empty());
        const auto [cx, cy] = cells[0];
        auto spikes = spawn_at(s, cx, cy, Think::Spikes, 2);
        CHECK_EQ(spikes.size(), size_t{2});
        for (int slot : spikes) {
            const GameObject& o = s.objects().obj(slot);
            CHECK_EQ(o.turret_target, (o.x & 511) == 156 ? 0 : 1);
        }
        CHECK_EQ(in_cell(s, cx, cy, Think::Disc).size(), size_t{1});
    }
}

TEST("street objects: a disc blows up under the cab: damage, bump and a jump") {
    auto data = open_data();
    q::DriveScene s(*data, 1);
    auto cells = cells_with(s.level(), 1);
    const auto [cx, cy] = cells[cells.size() / 3];
    auto v = spawn_at(s, cx, cy, Think::Disc);
    CHECK_EQ(v.size(), size_t{1});
    const GameObject& o = s.objects().obj(v[0]);
    s.player().set_armour(0, 0);
    const int hull = s.player().hull();
    s.player().spawn(o.x, o.y - 20, 0);
    q::DriveInput idle;
    s.simulate(idle, 1);
    CHECK(o.think == Think::ExplosionRelease);
    CHECK_EQ(o.state, 3);
    CHECK_EQ(o.size, 1024);  // size << 2
    CHECK_EQ(s.player().hull(), hull - enemy_dmg(s, 3));
    CHECK(s.player().save_state().airborne);  // player_jump_start(30)
    // The explosion runs 12 ticks, then the slot is released and the cell can fire again.
    for (int i = 0; i < 60 && o.think != Think::StreetIdle; ++i) s.simulate(idle, 1);
    CHECK(o.think == Think::StreetIdle);
    CHECK_EQ(o.tag_cell, -1);
}

TEST("street objects: hanging and balloon bombs are knocked away and explode") {
    auto data = open_data();
    q::DriveScene s(*data, 1);
    q::DriveInput idle;
    {
        auto cells = cells_with(s.level(), 7);
        const auto [cx, cy] = cells[0];
        auto v = spawn_at(s, cx, cy, Think::HangBomb);
        CHECK_EQ(v.size(), size_t{1});
        const GameObject& o = s.objects().obj(v[0]);
        s.player().set_armour(0, 0);
        const int hull = s.player().hull();
        s.player().spawn(o.x, o.y - 20, 0);
        s.simulate(idle, 1);
        CHECK_EQ(o.state, 3);
        CHECK_EQ(o.z, -24 + 28);
        CHECK_EQ(o.size, 512);
        CHECK_EQ(o.radius, 0);
        CHECK_EQ(s.player().hull(), hull - enemy_dmg(s, 3));
        // BLAMMOG 0..11, one per frame, then released.
        for (int i = 0; i < 11; ++i) s.simulate(idle, 1);
        CHECK(o.think == Think::StreetIdle);
    }
    {
        auto cells = cells_with(s.level(), 10);
        const auto [cx, cy] = cells[0];
        auto v = spawn_at(s, cx, cy, Think::Balloon);
        CHECK_EQ(v.size(), size_t{1});
        const GameObject& o = s.objects().obj(v[0]);
        const int hull = s.player().hull();
        s.player().spawn(o.x, o.y - 20, 0);
        s.simulate(idle, 1);
        CHECK(o.think == Think::ExplosionRelease);
        CHECK_EQ(o.z, -12 + 4);
        CHECK_EQ(o.size, 512);
        CHECK_EQ(s.player().hull(), hull - enemy_dmg(s, 3));
    }
}

TEST("street objects: spike strips bite only when fully up, every 10 frames at most") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    auto cells = cells_with(s.level(), 13);
    const auto [cx, cy] = cells[0];
    auto v = spawn_at(s, cx, cy, Think::Spikes);
    CHECK_EQ(v.size(), size_t{1});
    const GameObject& o = s.objects().obj(v[0]);
    q::DriveInput idle;
    // The phases alternate with bit 1 of the clock seconds; each rises 0..4 a frame at a time.
    int up = 0, down = 0;
    for (int i = 0; i < 38 * 6; ++i) {
        s.simulate(idle, 1);
        const int a = s.objects().spike_phase(0), b = s.objects().spike_phase(1);
        CHECK(a >= 0 && a <= 4 && b >= 0 && b <= 4);
        CHECK(a == 0 || b == 0 || (a < 4 && b < 4));
        up += a == 4;
        down += a == 0;
    }
    CHECK(up > 38);
    CHECK(down > 38);
    // Wait for phase A to be up, then sit on the strip.
    for (int i = 0; i < 38 * 5 && s.objects().spike_phase(0) != 4; ++i) s.simulate(idle, 1);
    CHECK_EQ(s.objects().spike_phase(0), 4);
    s.player().set_armour(0, 0);
    const int hull = s.player().hull();
    s.player().spawn(o.x, o.y, 0);
    s.simulate(idle, 1);
    CHECK_EQ(s.player().hull(), hull - 4);
    CHECK_EQ(o.variant, 9);  // the cooldown (10, already counted down once)
    s.simulate(idle, 5);
    CHECK_EQ(s.player().hull(), hull - 4);
    CHECK(o.think == Think::Spikes);  // indestructible
}

TEST("street objects: the cab pushes a drum, a rolling drum bursts on the cab") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    auto cells = cells_with(s.level(), 4, false, [&](int x, int y) { return road_type(s.level(), x, y) == 1; });
    CHECK(!cells.empty());
    const auto [cx, cy] = cells[0];
    auto v = spawn_at(s, cx, cy, Think::Barrel);
    CHECK_EQ(v.size(), size_t{1});
    GameObject& o = s.objects().obj(v[0]);
    q::DriveInput up;
    up.up = true;
    s.player().spawn(o.x, o.y - 400, 0);
    s.player().take_sounds();
    int speed_before = 0;
    for (int i = 0; i < 200 && o.speed == 0; ++i) {
        speed_before = s.player().speed();
        s.simulate(up, 1);
    }
    CHECK(o.speed > 16);  // (speed >> 2) + 16, then one frame of decay
    CHECK_EQ(o.lane_dir, s.player().cab_state().heading16);
    CHECK(s.player().speed() < speed_before);
    auto sounds = s.player().take_sounds();
    CHECK(std::find(sounds.begin(), sounds.end(), 0x10) != sounds.end());  // it was ahead
    const int y0 = o.y;
    q::DriveInput idle;
    s.simulate(idle, 3);
    CHECK(o.y > y0);  // rolling along +y
    // A rolling drum that touches the cab bursts and costs 12.
    s.player().set_armour(0, 0);
    const int hull = s.player().hull();
    s.player().spawn(o.x, o.y, 0);
    s.simulate(idle, 1);
    CHECK_EQ(s.player().hull(), hull - 12);
    CHECK(o.think == Think::ExplosionRelease);
}

TEST("street objects: vehicles set off discs and bombs and push drums") {
    auto data = open_data();
    q::DriveScene s(*data, 1);
    auto cells = cells_with(s.level(), 1);
    const auto [cx, cy] = cells[0];
    auto v = spawn_at(s, cx, cy, Think::Disc);
    CHECK_EQ(v.size(), size_t{1});
    GameObject& d = s.objects().obj(v[0]);
    // A vehicle record over the disc (pool index 19).
    const int vs = ObjectSystem::kPoolFirst + 19;
    GameObject& car = s.objects().obj(vs);
    car = GameObject{};
    car.think = Think::Vehicle;
    car.cls = 3;
    car.type = 8;
    car.state = 11;  // parked
    car.x = d.x;
    car.y = d.y;
    car.z = -2;  // a car on the street: its box reaches the disc's
    car.radius = 32;
    car.half_height = 10;
    car.mass = 12;
    car.size = 512;
    car.hp = 20;
    s.player().spawn(d.x, d.y - 2048, 0);
    q::DriveInput idle;
    s.simulate(idle, 1);
    CHECK(d.think == Think::ExplosionRelease);
    CHECK_EQ(d.size, 1024);
    CHECK_EQ(car.hp, 15);
    CHECK_EQ(car.vmode, 1);  // thrown up
}

TEST("street objects: a trigger-zone turret sweeps, then fires bolts at a near cab") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    auto cells = cells_with(s.level(), 29, true);  // CITY turret block k0
    CHECK(!cells.empty());
    const auto [cx, cy] = cells[cells.size() / 2];
    auto v = spawn_at(s, cx, cy, Think::CityTurret);
    CHECK(!v.empty());
    const GameObject& t = s.objects().obj(v[0]);
    CHECK_EQ(t.cls, 1);
    CHECK_EQ(t.radius, 0);  // cannot be shot
    CHECK_EQ(t.lane_dir, 90);
    CHECK_EQ(t.x & 511, 32);
    s.player().spawn(cx * 512 + 256, cy * 512 + 256, 0);
    q::DriveInput idle;
    int bolts = 0;
    for (int i = 0; i < 200; ++i) {
        s.simulate(idle, 1);
        for (int k = 30; k < 48; ++k)  // a bolt in its first frame (life 30, counted down once)
            bolts += s.objects().obj(k).think == Think::CitygunBullet && s.objects().obj(k).flyer_step == 29;
    }
    CHECK(bolts >= 2);
}

TEST("street objects: the molotov thrower throws when the cab is in its grid square") {
    auto data = open_data();
    // (CITY's seven throwers all stand on E-W roads, where the init frees them: §6.3.)
    q::DriveScene s(*data, 1);
    auto cells = cells_with(s.level(), 39, false, [&](int x, int y) {
        const int rt = road_type(s.level(), x, y);
        return rt == 1 || (rt & 2) == 0;
    });
    CHECK(!cells.empty());
    const auto [cx, cy] = cells[0];
    auto v = spawn_at(s, cx, cy, Think::MolotovThrower);
    CHECK_EQ(v.size(), size_t{1});
    const GameObject& m = s.objects().obj(v[0]);
    CHECK_EQ(m.cls, 2);
    CHECK_EQ(m.z, -60);
    CHECK_EQ(m.radius, 0);  // invisible, not hit
    s.player().spawn(m.x, m.y, 0);
    q::DriveInput idle;
    bool thrown = false;
    for (int i = 0; i < 80 && !thrown; ++i) {
        s.simulate(idle, 1);
        for (int k = 30; k < 48; ++k) thrown |= s.objects().obj(k).think == Think::ThrownObject;
    }
    CHECK(thrown);
}

TEST("street objects: a missile launcher fires accelerating missiles at the cab's side") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    auto cells = cells_with(s.level(), 55);
    CHECK(!cells.empty());
    const auto [cx, cy] = cells[0];
    auto v = spawn_at(s, cx, cy, Think::Launcher);
    CHECK_EQ(v.size(), size_t{1});
    const GameObject& l = s.objects().obj(v[0]);
    CHECK_EQ(l.z, -80);
    CHECK_EQ(l.radius, 0);
    CHECK_EQ(l.x & 511, 256);
    s.player().spawn(l.x + 600, l.y - 300, 0);  // east of it
    q::DriveInput idle;
    std::vector<int> headings;
    int first = -1;
    for (int i = 0; i < 200; ++i) {
        s.simulate(idle, 1);
        for (int k = 30; k < 48; ++k) {
            const GameObject& m = s.objects().obj(k);
            if (m.think != Think::EnemyMissile || m.fall != 99) continue;  // life 100, one frame old
            if (std::abs(m.x - l.x) > 64 || std::abs(m.y - l.y) > 64) continue;
            headings.push_back(m.heading);
            if (first < 0) first = k;
        }
    }
    CHECK(headings.size() >= 2);
    CHECK_EQ(headings[0], 90);       // pattern 0
    CHECK_EQ(headings[1], 95);       // pattern +5
    CHECK(first >= 30);
}

TEST("street objects: a drone flies along the road, drops mines, then explodes") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    auto cells = cells_with(s.level(), 50);
    CHECK(!cells.empty());
    const auto [cx, cy] = cells[0];
    auto v = spawn_at(s, cx, cy, Think::Drone);
    CHECK_EQ(v.size(), size_t{1});
    const int slot = v[0];
    const GameObject& d = s.objects().obj(slot);
    CHECK(d.z <= -80 && d.z > -100);
    CHECK_EQ(d.size, 1024);
    CHECK_EQ(d.radius, 16);
    CHECK_EQ(d.cooldown, 0);  // tag 50: walking mines
    const int x0 = d.x, y0 = d.y;
    q::DriveInput idle;
    int mines = 0;
    for (int i = 0; i < 300 && d.think == Think::Drone; ++i) {
        s.simulate(idle, 1);
        int n = 0;
        for (int k = 10; k < 30; ++k) n += s.objects().obj(k).think == Think::WalkingMine;
        mines = std::max(mines, n);
    }
    CHECK(mines >= 1);
    CHECK(d.think == Think::ExplosionRelease);
    CHECK(std::abs(d.x - x0) + std::abs(d.y - y0) > 2000);  // 100/12 s at speed index 48
}

TEST("street objects: the tag-53 drone's bombs: on its own drone at once, else on the ground") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    q::DriveInput idle;
    s.simulate(idle, 2);
    auto cab = s.player().cab_state();
    const int slot = ObjectSystem::kPoolFirst + 19;
    GameObject& d = s.objects().obj(slot);
    d = GameObject{};
    d.think = Think::Drone;
    d.cls = -1;
    d.state = 1;
    d.x = cab.x + 1500;
    d.y = cab.y;
    d.z = -90;
    d.size = 1024;
    d.radius = 16;
    d.cooldown = 1;  // +0x32: bombs
    d.variant = 4;
    d.lane_dir = d.heading = 0;
    s.simulate(idle, 1);
    // The bomb (obj_find_colliding) meets the drone it fell from, which is shootable
    // (radius 16) and still within reach: it bursts in its first frame. Tag 53
    // is in no map, so the original never shows it.
    int b = -1;
    for (int k = 30; k < 48; ++k)
        if (s.objects().obj(k).think == Think::Explosion && s.objects().obj(k).size == 0x138) b = k;
    CHECK(b >= 0);
    CHECK(d.think == Think::Drone);
    // A bomb with nothing around falls, spinning, and bursts on the ground.
    d.think = Think::StreetIdle;
    s.simulate(idle, 1);
    const int bs = 47;
    GameObject& bomb = s.objects().obj(bs);
    bomb = GameObject{};
    bomb.think = Think::DroneBomb;
    bomb.cls = 99;
    bomb.state = 1;
    bomb.x = cab.x + 1500;
    bomb.y = cab.y;
    bomb.z = -90;
    bomb.radius = bomb.half_height = 10;
    bomb.size = 0x138;
    for (int i = 0; i < 60 && bomb.think == Think::DroneBomb; ++i) s.simulate(idle, 1);
    CHECK(bomb.think == Think::ExplosionB);  // landed
    CHECK(bomb.heading > 0);                 // it spun
}
