// Street actors: ENEMY.ENC, the object table and the street pool, ambient
// traffic and the cab's collisions with vehicles (notes/actors_spec.md).

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <set>

#include "assets/enemy_enc.h"
#include "game/actor_art.h"
#include "game/objects.h"
#include "game/rand8.h"
#include "test.h"
#include "viewer/drive_scene.h"
#include "world/fixed.h"

namespace {

std::unique_ptr<q::GameData> open_data() {
    std::string dir = qtest::data_dir();
    if (dir.empty() || !std::filesystem::is_directory(dir)) SKIP("QUARANTINE_DATA not set");
    return std::make_unique<q::GameData>(dir);
}

bool drivable(const q::Level& lv, int x, int y) {
    int t = lv.road_type[static_cast<size_t>(lv.map.at(x >> 9, y >> 9).block())];
    return t != 0 && t != 13 && t != 15 && t != 16;
}

// A parked vehicle record written straight into a street slot.
void place_vehicle(q::ObjectSystem& objs, int slot, int x, int y, int z, int heading, int state) {
    q::GameObject& o = objs.obj(slot);
    o = q::GameObject{};
    o.think = q::Think::Vehicle;
    o.cls = 3;
    o.type = 8;  // another cab
    o.state = state;
    o.x = x;
    o.y = y;
    o.z = z;
    o.heading = o.target_heading = o.lane_dir = heading;
    o.radius = 32;
    o.half_height = 10;
    o.mass = 12;
    o.size = 512;
    o.hp = 20;
    o.group_index = 0;
}

}  // namespace

TEST("fixed: atan2_deg follows the original's truncated table") {
    // Compass bearings: atan2_deg(dy, dx)
    CHECK_EQ(q::atan2_deg(1, 0), 0);
    CHECK_EQ(q::atan2_deg(0, 1), 90);
    CHECK_EQ(q::atan2_deg(-1, 0), 180);
    CHECK_EQ(q::atan2_deg(0, -1), 270);
    CHECK_EQ(q::atan2_deg(5, 5), 45);
    CHECK_EQ(q::atan2_deg(-5, -5), 225);
    CHECK_EQ(q::atan2_deg(0, 0), 0);
    CHECK_EQ(q::atan2_deg(100, 1), 0);    // trunc(atan(2/256)) = 0
    CHECK_EQ(q::atan2_deg(100, -1), 0);   // 360 - 0 is not taken (t == 0)
    CHECK_EQ(q::atan2_deg(256, 100), 21);  // trunc(21.3)
    CHECK_EQ(q::heading_quantize4(0x5A0), 0x5A0);
    CHECK_EQ(q::heading_quantize4(0x2D0), 0x5A0);   // 45 degrees goes to 90 (inclusive bounds)
    CHECK_EQ(q::heading_quantize4(0x870), 0xB40);   // 135 goes to 180 (tested first)
    CHECK_EQ(q::heading_quantize4(0x13B1), 0);
}

TEST("rand8: the table cycles with period 256, first value 0x88") {
    q::Rand8 r;
    CHECK_EQ(r.next(), 0x88);
    std::set<int> seen;
    for (int i = 0; i < 256; ++i) seen.insert(r.next());
    CHECK_EQ(seen.size(), size_t{256});
    CHECK_EQ(r.index(), 1);
}

TEST("enemy.enc: tables of the five street levels") {
    auto data = open_data();
    auto file = data->read("enemy.enc");
    CHECK_EQ(file.size(), size_t{2730});
    q::EnemyTables t = q::parse_enemy_enc(file);
    CHECK((t.type[0] == std::array<int, 7>{8, 6, 2, 4, 5, 18, 12}));
    CHECK((t.type[2] == std::array<int, 7>{19, 15, 18, 3, 10, 11, 99}));
    CHECK((t.cond[2] == std::array<int, 7>{3, 1, 1, 2, 2, 0, 0}));
    CHECK_EQ(t.cond[0][6], 0);
    const auto& tanker = t.vehicles[6];
    CHECK_EQ(tanker.radius, 48);
    CHECK_EQ(tanker.hover, -12);  // 112 -> -(112 - 100)
    CHECK_EQ(tanker.mass, 25);
    CHECK_EQ(tanker.size, 640);
    CHECK_EQ(tanker.half_height, 15);
    CHECK_EQ(t.vehicles[8].hover, 3);
    CHECK_EQ(t.vehicles[21].radius, 0);
    CHECK((t.damage[0] == std::array<int, 10>{9, 0, 0, 40, 80, 30, 0, 40, 30, 0}));
    CHECK((t.damage[4] == std::array<int, 10>{15, 0, 0, 60, 45, 45, 0, 60, 50, 0}));
    const auto& g02 = t.groups[0][2];  // level 0, group 0 variant 2
    CHECK_EQ(g02.hp, 35);
    CHECK_EQ(g02.speed, 22);
    CHECK_EQ(g02.accel, 3);
    CHECK_EQ(g02.decel, 8);
    CHECK_EQ(g02.weapon_front, 0);
    CHECK_EQ(g02.weapon_rear, 3);
    const auto& g41 = t.groups[4][4];  // level 4, group 1 variant 0
    CHECK_EQ(g41.hp, 50);
    CHECK_EQ(g41.speed, 9);
    CHECK_EQ(g41.accel, 1);
    CHECK_EQ(g41.decel, 2);
    CHECK_EQ(t.groups[2][24].hp, 0);  // group 6 unused in PCITY
}

TEST("actor art: part tables and the per-level sprite sets") {
    CHECK_EQ(q::vehicle_part_table(0).size(), size_t{21});
    CHECK_EQ(q::vehicle_part_table(1).size(), size_t{31});
    CHECK_EQ(q::vehicle_part_table(5).size(), size_t{13});
    CHECK_EQ(q::vehicle_part_table(20).size(), size_t{9});
    const q::PartList& p = q::vehicle_part_table(0)[9];  // body view 0 + muzzle flash
    CHECK_EQ(p.n, 2);
    CHECK(p.parts[1].set == q::ArtEffects);
    CHECK_EQ(p.parts[1].frame, 1);
    CHECK_EQ(p.parts[1].dx, -19);
    CHECK_EQ(p.parts[1].dy, 2);
    CHECK(q::vehicle_part_table(17)[0].parts[0].dy == 30);  // TARG body sits low
    CHECK(q::vehicle_part_table(1)[7].parts[0].set == q::ArtBossguy2);

    auto data = open_data();
    q::EnemyTables t = q::parse_enemy_enc(data->read("enemy.enc"));
    q::ActorArt art(*data, t, 0);
    CHECK(art.bank(q::ArtCab1spr) != nullptr);
    CHECK_EQ(art.bank(q::ArtCab1spr)->frames.size(), size_t{9});
    CHECK(art.bank(q::ArtBtanker2) != nullptr);
    CHECK(art.bank(q::ArtPumtfr1) == nullptr);  // type 0 is not in CITY's groups
    CHECK(art.bank(q::ArtShadow) != nullptr);
    CHECK(art.bank(q::ArtExplo) != nullptr);
}

TEST("actors: view selection follows the camera around the vehicle") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    q::ObjectSystem& objs = s.objects();
    auto cab = s.player().cab_state();
    const int x = (cab.x & ~511) + 256, y = (cab.y & ~511) + 256;
    place_vehicle(objs, 10, x, y, -2, 0, 11);  // heading 0 faces +y
    auto body = [&](int cx, int cy) {
        q::CabState v;
        v.x = cx;
        v.y = cy;
        objs.draw_for_viewer(v);
        CHECK_EQ(objs.draw_list().size(), size_t{2});  // shadow, body
        const q::RenderActor& a = objs.draw_list()[1];
        CHECK_EQ(a.nparts, 1);
        return std::pair<int, bool>(a.parts[0].frame, a.mirror);
    };
    CHECK((body(x, y + 400) == std::pair<int, bool>(0, false)));  // in front: front view
    CHECK((body(x, y - 400) == std::pair<int, bool>(8, false)));  // behind: rear view
    CHECK((body(x - 400, y) == std::pair<int, bool>(4, false)));  // its right (-x): side view
    CHECK((body(x + 400, y) == std::pair<int, bool>(4, true)));   // its left: mirrored
    // Other cabs are drawn with tint table 3 and their own size.
    CHECK_EQ(objs.draw_list()[1].tint, 3);
    CHECK_EQ(objs.draw_list()[1].size, 512);
    CHECK_EQ(objs.draw_list()[0].z, 20);  // the shadow lies on the street
}

TEST("actors: CITY traffic spawns on the roads, stays within the pool and range") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    q::DriveInput idle;
    int max_cars = 0;
    long samples = 0, on_road = 0;
    for (int f = 0; f < 38 * 30; ++f) {
        s.simulate(idle, 1);
        const auto cab = s.player().cab_state();
        int cars = 0;
        for (int i = 0; i < q::ObjectSystem::kPoolSize; ++i) {
            const q::GameObject& o = s.objects().obj(q::ObjectSystem::kPoolFirst + i);
            if (o.think != q::Think::Vehicle || o.state == 0) continue;
            ++cars;
            CHECK(i < 10);  // ambient vehicles only use pool indices 0..9
            CHECK_EQ(o.cls, 3);
            int lim = o.state == 3 ? 3 : 5;
            CHECK(std::abs((cab.x >> 9) - (o.x >> 9)) <= lim);
            CHECK(std::abs((cab.y >> 9) - (o.y >> 9)) <= lim);
            ++samples;
            if (drivable(s.level(), o.x, o.y)) ++on_road;
        }
        max_cars = std::max(max_cars, cars);
        CHECK(static_cast<int>(s.objects().draw_list().size()) <= q::ObjectSystem::kMaxDrawEntries);
    }
    CHECK(max_cars >= 5);
    CHECK(max_cars <= 10);
    CHECK(on_road * 100 >= samples * 95);  // knocked vehicles may slide off the road now and then
    CHECK(!s.objects().draw_list().empty());
    CHECK(!s.objects().radar_blips(s.player().cab_state()).empty() || max_cars > 0);

    // Far away from the cab, every vehicle is released.
    auto c = s.player().camera();
    const auto& m = s.level().map;
    int fx = static_cast<int>(c.x) / 512 < m.width / 2 ? m.width - 2 : 1;
    s.player().spawn(fx * 512 + 256, static_cast<int>(c.y), 0);
    s.simulate(idle, 2);
    for (int i = 0; i < 10; ++i) {
        const q::GameObject& o = s.objects().obj(q::ObjectSystem::kPoolFirst + i);
        CHECK(o.think != q::Think::Vehicle || std::abs((static_cast<int>(s.player().camera().x) >> 9) - (o.x >> 9)) <= 5);
    }
}

TEST("actors: a map tag spawns once, despawns out of range and fires again") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    const auto& m = s.level().map;
    // A tag-35 cell (parked vehicle) with room for the cab 5 cells south of it.
    int tx = -1, ty = -1;
    for (int y = 6; y < m.height - 12 && tx < 0; ++y)
        for (int x = 3; x < m.width - 3 && tx < 0; ++x)
            if (m.at(x, y).tag() == 35) { tx = x; ty = y; }
    CHECK(tx >= 0);
    auto parked_here = [&] {
        int n = 0;
        for (int i = 0; i < q::ObjectSystem::kPoolSize; ++i) {
            const q::GameObject& o = s.objects().obj(q::ObjectSystem::kPoolFirst + i);
            if (o.think == q::Think::Vehicle && (o.x >> 9) == tx && (o.y >> 9) == ty && o.state != 0) ++n;
        }
        return n;
    };
    q::DriveInput idle;
    s.player().spawn(tx * 512 + 256, (ty - 5) * 512 + 256, 0);  // facing +y: the probe row is 5 cells ahead
    s.simulate(idle, 80);
    CHECK_EQ(parked_here(), 1);  // cell bit 7: only one actor per tag
    s.player().spawn(tx * 512 + 256, (ty + 11) * 512 + 256, 0);  // 11 cells away: despawned, bit cleared
    s.simulate(idle, 3);
    CHECK_EQ(parked_here(), 0);
    s.player().spawn(tx * 512 + 256, (ty - 5) * 512 + 256, 0);
    s.simulate(idle, 80);
    CHECK_EQ(parked_here(), 1);
}

TEST("actors: ramming a parked vehicle stops the cab and knocks it away") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    q::DriveInput up;
    up.up = true;
    s.simulate(up, 40);  // get going along +y
    const int speed_before = s.player().speed();
    CHECK(speed_before > 50);
    auto cab = s.player().cab_state();
    const int slot = q::ObjectSystem::kPoolFirst + 19;  // outside the ambient range
    place_vehicle(s.objects(), slot, cab.x, cab.y + 100, -2, 90, 11);
    s.objects().take_sounds();
    s.player().take_sounds();
    bool hit = false;
    for (int i = 0; i < 20 && !hit; ++i) {
        s.simulate(up, 1);
        hit = s.objects().obj(slot).state == 8;
    }
    CHECK(hit);  // ahead and parked: knocked (state 8), it lost hp
    const q::GameObject& o = s.objects().obj(slot);
    CHECK(o.hp < 20);
    CHECK_EQ(o.hit_cause, 0);  // hit_reaction consumed cause 8
    CHECK(o.knock > 0);
    CHECK(s.player().speed() < speed_before);
    auto sounds = s.player().take_sounds();
    CHECK(std::find(sounds.begin(), sounds.end(), 0x10) != sounds.end());  // impact
}
