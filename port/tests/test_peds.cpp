// Pedestrians (notes/actors_spec.md §5): sprite sets and part tables, ambient
// spawning on the pavements, despawning, drawing, run-over and the waiting fare.

#include <algorithm>
#include <cstdlib>
#include <filesystem>

#include "game/actor_art.h"
#include "game/objects.h"
#include "test.h"
#include "viewer/drive_scene.h"
#include "world/collision.h"
#include "world/fixed.h"

namespace {

std::unique_ptr<q::GameData> open_data() {
    std::string dir = qtest::data_dir();
    if (dir.empty() || !std::filesystem::is_directory(dir)) SKIP("QUARANTINE_DATA not set");
    return std::make_unique<q::GameData>(dir);
}

int road_at(const q::Level& lv, int x, int y) {
    return lv.road_type[static_cast<size_t>(lv.map.at(x >> 9, y >> 9).block())];
}

bool wide_block(int b) { return (b >= 0x43 && b <= 0x44) || (b >= 0x49 && b <= 0x4d) || (b >= 0x52 && b <= 0x55); }

// A ped record written straight into a street slot.
q::GameObject& place_ped(q::ObjectSystem& objs, int slot, int type, int state, int x, int y, int heading) {
    q::GameObject& o = objs.obj(slot);
    o = q::GameObject{};
    o.think = q::Think::Ped;
    o.cls = 4;
    o.type = type;
    o.state = state;
    o.x = x;
    o.y = y;
    o.heading = o.target_heading = o.lane_dir = heading;
    o.radius = 10;
    o.half_height = 10;
    o.hp = 1;
    o.size = 0x180;
    o.tint = -1;
    return o;
}

// The draw-list entry at a world position (the ped's billboard).
const q::RenderActor* entry_at(const q::ObjectSystem& objs, int x, int y) {
    for (const q::RenderActor& a : objs.draw_list())
        if (a.x == x && a.y == y && a.nparts > 0) return &a;
    return nullptr;
}

// A cell of the given road type with the same type on both sides along the road.
std::pair<int, int> find_straight(const q::Level& lv, int road) {
    for (int y = 10; y < lv.map.height - 10; ++y)
        for (int x = 10; x < lv.map.width - 10; ++x) {
            auto rt = [&](int cx, int cy) { return lv.road_type[static_cast<size_t>(lv.map.at(cx, cy).block())]; };
            bool ok = road == 1 ? rt(x, y) == 1 && rt(x, y - 1) == 1 && rt(x, y + 1) == 1 && rt(x, y + 2) == 1 &&
                                      rt(x, y - 2) == 1
                                : rt(x, y) == 2 && rt(x - 1, y) == 2 && rt(x + 1, y) == 2;
            if (ok) return {x, y};
        }
    return {-1, -1};
}

}  // namespace

TEST("ped art: part tables and the per-zone sprite sets") {
    CHECK_EQ(q::ped_part_table(q::PedTable::Walk8).size(), size_t{16});
    CHECK_EQ(q::ped_part_table(q::PedTable::Fare).size(), size_t{16});
    CHECK_EQ(q::ped_part_table(q::PedTable::Collapse).size(), size_t{9});
    const q::PartList& w = q::ped_part_table(q::PedTable::Walk7)[15];  // P3:0(2,-4)
    CHECK(w.parts[0].set == q::ArtPed3);
    CHECK_EQ(w.parts[0].frame, 0);
    CHECK_EQ(w.parts[0].dx, 2);
    CHECK_EQ(w.parts[0].dy, -4);
    // The two-part entries carry the next record: a muzzle flash (PEDx3 29..31).
    const q::PartList& g = q::ped_part_table(q::PedTable::Gunman)[1];
    CHECK_EQ(g.n, 2);
    CHECK(g.parts[1].set == q::ArtPed3);
    CHECK_EQ(g.parts[1].frame, 29);
    CHECK_EQ(q::ped_part_table(q::PedTable::Manhole)[7].n, 2);
    CHECK_EQ(q::ped_part_table(q::PedTable::Manhole)[7].parts[1].frame, 31);
    CHECK(q::ped_part_table(q::PedTable::Collapse)[0].parts[0].set == q::ArtPed4);

    auto data = open_data();
    q::EnemyTables t = q::parse_enemy_enc(data->read("enemy.enc"));
    q::ActorArt city(*data, t, 0), park(*data, t, 2), jungle(*data, t, 3);
    CHECK(city.bank(q::ArtPed1) != nullptr);
    CHECK_EQ(city.bank(q::ArtPed1)->frames.size(), size_t{34});  // PEDH1
    CHECK_EQ(city.bank(q::ArtPed2)->frames.size(), size_t{31});
    CHECK_EQ(city.bank(q::ArtPed3)->frames.size(), size_t{32});
    CHECK_EQ(city.bank(q::ArtPed4)->frames.size(), size_t{10});
    CHECK(city.bank(q::ArtPedSpecial) == nullptr);
    CHECK(park.bank(q::ArtPedSpecial) != nullptr);    // HOVRSET
    CHECK(jungle.bank(q::ArtPedSpecial) != nullptr);  // SLUMLORD
    CHECK_EQ(park.bank(q::ArtPedSpecial)->frames.size(), size_t{3});
    CHECK(park.bank(q::ArtPed1)->frames[0].px != city.bank(q::ArtPed1)->frames[0].px);  // PEDK1, not PEDH1
}

TEST("peds: ambient peds spawn on ped blocks and pavements, within the pool and range") {
    auto data = open_data();
    for (int city : {0, 3}) {
        q::DriveScene s(*data, city);
        const q::Level& lv = s.level();
        q::DriveInput drive;
        drive.up = true;
        std::array<int, q::ObjectSystem::kPoolSize> prev_state{};
        int spawned = 0, pavement_spawns = 0, max_ambient = 0;
        for (int f = 0; f < 38 * 40; ++f) {
            s.simulate(drive, 1);
            const auto cab = s.player().cab_state();
            int ambient = 0;
            for (int i = 0; i < q::ObjectSystem::kPoolSize; ++i) {
                const q::GameObject& o = s.objects().obj(q::ObjectSystem::kPoolFirst + i);
                const bool live = o.think == q::Think::Ped && o.state != 0;
                if (live) {
                    CHECK_EQ(o.cls, 4);
                    CHECK(std::abs((cab.x >> 9) - (o.x >> 9)) <= 6);  // despawned once more than 5 cells away
                    CHECK(std::abs((cab.y >> 9) - (o.y >> 9)) <= 6);
                }
                const bool fresh = live && prev_state[static_cast<size_t>(i)] == 0;
                prev_state[static_cast<size_t>(i)] = o.state;
                const bool from_tag = o.tag_cell >= 0;
                if (live && !from_tag && i >= 10 && (o.type == 4 || o.type == 7 || o.type == 8)) ++ambient;
                if (!fresh || from_tag) continue;
                // A new ambient ped: pool indices 10..19, a TRIGDAT ped block.
                ++spawned;
                CHECK(i >= 10);
                const int block = lv.map.at(o.x >> 9, o.y >> 9).block();
                CHECK(lv.spawn_mask[static_cast<size_t>(block)] >= 2);
                if (o.type == 7) {  // pavement walkers: on a pavement line, walking along the road
                    const int road = lv.road_type[static_cast<size_t>(block)];
                    const int lo = wide_block(block) ? 144 : 96, hi = wide_block(block) ? 368 : 416;
                    if (road == 1) {
                        CHECK((o.x & 511) == lo || (o.x & 511) == hi);
                        CHECK(o.heading == 0 || o.heading == 180);
                        ++pavement_spawns;
                    } else if (road == 2) {
                        CHECK((o.y & 511) == lo || (o.y & 511) == hi);
                        CHECK(o.heading == 90 || o.heading == 270);
                        ++pavement_spawns;
                    }
                }
                if (o.type == 8) CHECK(o.speed >= 6 && o.speed <= 9);
                if (o.type == 4) CHECK(o.tint >= -1 && o.tint <= 4);
            }
            max_ambient = std::max(max_ambient, ambient);
            CHECK(ambient <= 10);
            CHECK(static_cast<int>(s.objects().draw_list().size()) <= q::ObjectSystem::kMaxDrawEntries);
        }
        CHECK(spawned >= 10);
        CHECK(pavement_spawns >= 1);
        CHECK(max_ambient >= 3);
    }
}

TEST("peds: pavement walkers keep to the pavement lines") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    q::DriveInput drive;
    drive.up = true;
    long along = 0, on_line = 0;
    for (int f = 0; f < 38 * 40; ++f) {
        s.simulate(drive, 1);
        for (int i = 0; i < q::ObjectSystem::kPoolSize; ++i) {
            const q::GameObject& o = s.objects().obj(q::ObjectSystem::kPoolFirst + i);
            if (o.think != q::Think::Ped || o.type != 7 || o.state != 1) continue;
            const int block = s.level().map.at(o.x >> 9, o.y >> 9).block();
            const int road = s.level().road_type[static_cast<size_t>(block)];
            const int lo = wide_block(block) ? 144 : 96, hi = wide_block(block) ? 368 : 416;
            int m;
            if (road == 1 && (o.heading == 0 || o.heading == 180)) m = o.x & 511;
            else if (road == 2 && (o.heading == 90 || o.heading == 270)) m = o.y & 511;
            else continue;
            ++along;
            // After crossing the street a walker stops within 4 units of the far line.
            if (std::abs(m - lo) < 4 || std::abs(m - hi) < 4) ++on_line;
        }
    }
    CHECK(along > 100);
    CHECK(on_line * 100 >= along * 90);  // (walkers placed at a junction keep their random line)
}

TEST("peds: every ped is released once the cab is far away") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    q::DriveInput idle;
    s.simulate(idle, 38 * 20);
    CHECK(s.objects().count_peds() > 0);
    auto c = s.player().camera();
    const auto& m = s.level().map;
    const int fx = static_cast<int>(c.x) / 512 < m.width / 2 ? m.width - 2 : 1;
    s.player().spawn(fx * 512 + 256, static_cast<int>(c.y), 0);
    s.simulate(idle, 2);  // ped_should_despawn, then the idle think frees the slot
    const auto cab = s.player().cab_state();
    for (int i = 0; i < q::ObjectSystem::kPoolSize; ++i) {
        const q::GameObject& o = s.objects().obj(q::ObjectSystem::kPoolFirst + i);
        if (o.think != q::Think::Ped || o.state == 0) continue;
        CHECK(std::abs((cab.x >> 9) - (o.x >> 9)) <= 5);  // only peds spawned near the new position
        CHECK(std::abs((cab.y >> 9) - (o.y >> 9)) <= 5);
    }
}

TEST("peds: walk views follow the camera, strides mirror the opposite view") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    auto [cx, cy] = find_straight(s.level(), 1);
    CHECK(cx >= 0);
    const int px = cx * 512 + 96, py = cy * 512 + 256;
    const int slot = q::ObjectSystem::kPoolFirst + 19;
    q::DriveInput idle;
    // view = (heading - bearing(ped -> camera) + 11) / 45; frame = Walk8[0x857f8[view][phase]]
    auto look = [&](int cam_dx, int cam_dy, int phase) {
        s.player().spawn(px + cam_dx, py + cam_dy, q::compass_deg(-cam_dx, -cam_dy) * 16);
        q::GameObject& o = place_ped(s.objects(), slot, 8, 6, px, py, 0);  // doomed walker: no AI
        o.pause = 1000;
        o.walk_phase = phase;
        o.walk_timer = 100;
        s.simulate(idle, 1);
        const q::RenderActor* a = entry_at(s.objects(), px, py);
        CHECK(a != nullptr);
        return a ? std::pair<int, bool>(a->parts[0].frame, a->mirror) : std::pair<int, bool>(-1, false);
    };
    CHECK((look(0, 300, 0) == std::pair<int, bool>(0, false)));   // in front: walking toward the camera
    CHECK((look(0, -300, 0) == std::pair<int, bool>(4, false)));  // behind
    CHECK((look(300, 0, 0) == std::pair<int, bool>(6, false)));   // camera on its left (+x): view 6
    CHECK((look(-300, 0, 0) == std::pair<int, bool>(2, false)));  // on its right
    CHECK((look(0, 300, 1) == std::pair<int, bool>(8, false)));   // the other stride
    CHECK((look(300, 0, 2) == std::pair<int, bool>(2, true)));    // phases 2, 3: opposite view, mirrored
    CHECK((look(300, 0, 3) == std::pair<int, bool>(10, true)));
    // The stride advances every T[3] = 7 frames for a type 8.
    q::GameObject& o = place_ped(s.objects(), slot, 8, 6, px, py, 0);
    o.pause = 1000;
    s.simulate(idle, 1);
    const int p0 = o.walk_phase;
    s.simulate(idle, 7);
    CHECK_EQ(o.walk_phase, (p0 + 1) & 3);
    CHECK_EQ(o.size, 0x180);
}

TEST("peds: running a ped over kills it, it screams and ends as a corpse") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    q::DriveInput up;
    up.up = true;
    s.simulate(up, 20);  // under way along +y
    const int speed = s.player().speed();
    CHECK(speed > 20 && speed < 181);
    auto cab = s.player().cab_state();
    const int slot = q::ObjectSystem::kPoolFirst + 19;
    place_ped(s.objects(), slot, 7, 1, cab.x, cab.y + 60, 90);
    s.objects().take_sounds();
    bool hit = false;
    for (int i = 0; i < 20 && !hit; ++i) {
        s.simulate(up, 1);
        hit = s.objects().obj(slot).type == 2;
    }
    CHECK(hit);
    const q::GameObject& o = s.objects().obj(slot);
    CHECK(o.state == 3 || o.state == 7);  // thrown or sent flying (below speed 181)
    CHECK_EQ(o.radius, 0);                 // no further collisions
    CHECK(o.speed > 16);
    auto sounds = s.objects().take_sounds();
    CHECK(std::any_of(sounds.begin(), sounds.end(), [](int id) { return id >= 1 && id <= 3; }));  // AARGH1..3
    // It lands as a corpse, lies T[100] frames, sinks and is released.
    q::DriveInput idle;
    bool corpse = false;
    for (int i = 0; i < 200 && !corpse; ++i) {
        s.simulate(idle, 1);
        corpse = o.type == 1 && o.think == q::Think::Ped;
    }
    CHECK(corpse);
    CHECK(entry_at(s.objects(), o.x, o.y) != nullptr);
    bool gone = false;
    for (int i = 0; i < 300 && !gone; ++i) {
        s.simulate(idle, 1);
        gone = o.think != q::Think::Ped;
    }
    CHECK(gone);
}

TEST("peds: at speed the cab drags a ped under; standers always go under") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    const int slot = q::ObjectSystem::kPoolFirst + 19;
    auto cab = s.player().cab_state();
    q::GameObject& o = place_ped(s.objects(), slot, 4, 1, cab.x, cab.y, 0);
    q::CabState fast = cab;
    fast.speed = 120;
    q::PedHitResult r = s.objects().player_hit_ped(slot, fast);
    CHECK(r.hit);
    CHECK_EQ(r.splats, 0);
    CHECK_EQ(o.type, 2);
    CHECK_EQ(o.state, 2);         // run under
    CHECK_EQ(o.speed, 120 >> 3);  // carried along
    CHECK_EQ(o.heading, cab.heading16 >> 4);
    // Corpses and dying peds do not react.
    CHECK(!s.objects().player_hit_ped(slot, fast).hit);
    // A walker hit above speed 180 goes straight under too.
    place_ped(s.objects(), slot, 8, 1, cab.x, cab.y, 0);
    fast.speed = 300;
    r = s.objects().player_hit_ped(slot, fast);
    CHECK(r.hit);
    CHECK_EQ(o.state, 2);
    CHECK_EQ(o.speed, 0);
    // The run-under sequence lasts six frames, then the slot is released.
    q::DriveInput idle;
    s.simulate(idle, 7);
    CHECK(o.think != q::Think::Ped);
}

TEST("peds: a vehicle that hits a ped throws it and stops") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    auto cab = s.player().cab_state();
    const int x = (cab.x & ~511) + 256, y = (cab.y & ~511) + 256 + 1024;
    q::GameObject& v = s.objects().obj(q::ObjectSystem::kPoolFirst + 18);
    v = q::GameObject{};
    v.think = q::Think::Vehicle;
    v.cls = 3;
    v.type = 8;
    v.state = 11;  // parked: no AI movement
    v.x = x;
    v.y = y;
    v.z = 0;
    v.heading = v.target_heading = v.lane_dir = 90;
    v.radius = 32;
    v.half_height = 10;
    v.mass = 12;
    v.size = 512;
    v.hp = 20;
    q::GameObject& p = place_ped(s.objects(), q::ObjectSystem::kPoolFirst + 19, 8, 1, x + 20, y, 0);
    p.z = 0;
    q::DriveInput idle;
    s.simulate(idle, 1);
    CHECK_EQ(p.type, 2);
    CHECK_EQ(p.state, 3);  // thrown
    CHECK_EQ(p.heading, 90);
    CHECK_EQ(v.speed, 0);
}

TEST("peds: a fare waits at its spot, waves, shows on the radar and hails the cab") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    const auto& m = s.level().map;
    // A tag-60 fare spot with room for the cab 5 cells south of it, on a N-S road.
    int tx = -1, ty = -1;
    for (int y = 8; y < m.height - 4 && tx < 0; ++y)
        for (int x = 3; x < m.width - 3 && tx < 0; ++x)
            if (m.at(x, y).tag() == 60 && road_at(s.level(), x * 512, (y - 5) * 512) != 0 &&
                road_at(s.level(), x * 512, y * 512) == 1)
                { tx = x; ty = y; }
    CHECK(tx >= 0);
    auto fare_slot = [&] {
        for (int i = 0; i < q::ObjectSystem::kPoolSize; ++i) {
            const q::GameObject& o = s.objects().obj(q::ObjectSystem::kPoolFirst + i);
            if (o.think == q::Think::Ped && o.type == 10 && (o.x >> 9) == tx && (o.y >> 9) == ty) return i + 10;
        }
        return -1;
    };
    q::DriveInput idle;

    // Fares off: the spawner holds its pool slot and nothing appears.
    s.game().fares_field = 0;
    s.player().spawn(tx * 512 + 256, (ty - 5) * 512 + 256, 0);
    s.simulate(idle, 80);
    CHECK_EQ(fare_slot(), -1);
    s.game().fares_field = 60;
    s.simulate(idle, 2);
    const int slot = fare_slot();
    CHECK(slot >= 0);
    q::GameObject& o = s.objects().obj(slot);
    CHECK_EQ(o.state, 2);
    CHECK((o.x & 511) == 96 || (o.x & 511) == 416);  // on a pavement line
    CHECK_EQ(o.variant % 2, 0);                      // look 0, 2, .., 14
    // It shows green on the radar while waiting (it is 5 cells away: out of radar range,
    // so check the blip list itself).
    auto blips = s.objects().radar_blips(s.player().cab_state());
    CHECK(std::any_of(blips.begin(), blips.end(), [](const q::RadarBlip& b) { return b.kind == q::BlipKind::Pedestrian; }));
    // It waves: the frame alternates every 10 frames.
    int frames_seen[2] = {-1, -1};
    for (int k = 0; k < 2; ++k) {
        s.simulate(idle, 10);
        const q::RenderActor* a = entry_at(s.objects(), o.x, o.y);
        CHECK(a != nullptr);
        if (a) frames_seen[k] = a->parts[0].frame;
    }
    CHECK(frames_seen[0] != frames_seen[1]);
    // The cab drives into the fare's cell: a hail, the taxi call, state 3.
    s.objects().take_sounds();
    s.player().spawn(tx * 512 + 256, ty * 512 + 200, 0);
    bool hailed = false;
    for (int i = 0; i < 3 && !hailed; ++i) {
        s.simulate(idle, 1);
        hailed = o.state == 3;
    }
    CHECK(hailed);
    CHECK(s.game().fare_limit >= 30 && s.game().fare_limit < 40);
    CHECK_EQ(s.game().fare_elapsed, 0);
    CHECK(s.game().fare_selector != 0);
    auto sounds = s.objects().take_sounds();
    CHECK(std::any_of(sounds.begin(), sounds.end(), [](int id) { return (id >= 0x18 && id <= 0x1a) || id == 0x2a; }));
    // Stopped in the cell: the ped flags boarding (the compass shows PICK UP on
    // the fare), and the next frame game_key_commands opens the map.
    s.simulate(idle, 1);
    CHECK_EQ(s.game().fare_ped_slot1, slot + 1);
    CHECK_EQ(s.game().target_x, o.x);
    CHECK_EQ(s.fares().hud_target().label, 3);
    CHECK(s.map() == nullptr);
    s.simulate(idle, 1);
    CHECK(s.map() != nullptr);
    CHECK(s.game().passenger);
    CHECK_EQ(s.game().map_dialog_state, 2);
}
