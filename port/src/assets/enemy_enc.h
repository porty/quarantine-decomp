#pragma once
// ENEMY.ENC (load_enemy_enc 0x45748): 1365 little-endian s16 values with the
// vehicle tables of all five street levels (notes/actors_spec.md §3.6). The
// game copies only the current level's damage and group records; here every
// level is kept and indexed by city.

#include <array>
#include <cstdint>
#include <span>

namespace q {

constexpr int kEnemyLevels = 5;    // CITY..WCITY; SCITY has no street actors
constexpr int kEnemyGroups = 7;    // per level
constexpr int kVehicleTypes = 25;  // 0..20 used
constexpr int kNoVehicleType = 99;

struct VehicleTypeRecord {  // vehicle_rec 0x936a6 + 10*type
    int radius = 0;       // f0 -> +0x3e collision half-size in x and y
    int hover = 0;        // f1 after `if f1 > 100: f1 = -(f1 - 100)` (0x45954); z = floor + hover - 25
    int mass = 0;         // f2 -> +0x68
    int size = 0;         // f3 -> +0x16 draw size
    int half_height = 0;  // f4 -> +0x42
};

struct GroupRecord {  // group_rec 0x8ee40 + 16*(group*4 + variant)
    int hp = 0, speed = 0, accel = 0, decel = 0;
    int weapon_front = 0, weapon_rear = 0;  // -> +0x5c / +0x5e
    int w6 = 0, w7 = 0;                     // never read
};

struct EnemyTables {
    std::array<std::array<int, kEnemyGroups>, kEnemyLevels> type{};  // type_tab 0x93660, 99 = unused group
    std::array<std::array<int, kEnemyGroups>, kEnemyLevels> cond{};  // cond_tab 0xa9188: 3 always, 1 road 1..11, 2 other, 0 never
    std::array<VehicleTypeRecord, kVehicleTypes> vehicles{};
    std::array<std::array<int, 10>, kEnemyLevels> damage{};          // 0xa9160 per level: damage to the player per attack kind
    std::array<std::array<GroupRecord, kEnemyGroups * 4>, kEnemyLevels> groups{};  // [level][group*4 + variant]
};

EnemyTables parse_enemy_enc(std::span<const uint8_t> file);

}  // namespace q
