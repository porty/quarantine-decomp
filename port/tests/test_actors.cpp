// Street actors (notes/actors_spec.md): ENEMY.ENC, sprites and helpers.

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <set>

#include "assets/enemy_enc.h"
#include "game/actor_art.h"
#include "game/rand8.h"
#include "test.h"
#include "world/fixed.h"

namespace {

std::unique_ptr<q::GameData> open_data() {
    std::string dir = qtest::data_dir();
    if (dir.empty() || !std::filesystem::is_directory(dir)) SKIP("QUARANTINE_DATA not set");
    return std::make_unique<q::GameData>(dir);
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

