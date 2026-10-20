#pragma once
// GAME.ENC (load_game_enc 0x455fc): 183 little-endian s16 values with the
// game's economy. Despite the extension it is not obfuscated.

#include <array>
#include <cstdint>
#include <span>

namespace q {

struct WeaponRecord {   // index = slot*5 + level - 1
    int price = 0, damage = 0, max_ammo = 0, ammo_price = 0;  // slot 5: ammo_price = rounds per $1
};
struct RepairRecord {   // index = category*3 + item
    int price = 0, unused = 0, capacity = 0, unit_price = 0;
};

struct Economy {
    int start_cash = 0;
    std::array<WeaponRecord, 30> weapons{};
    std::array<RepairRecord, 12> repairs{};
    std::array<int, 5> fare_rate{};      // dollars per map cell, per zone (0x88c4e)
    std::array<int, 5> fare_time_pct{};  // extra time %, per zone (0x937a0)

    const WeaponRecord& weapon(int slot, int level) const { return weapons[static_cast<size_t>(slot * 5 + level - 1)]; }
};

Economy parse_game_enc(std::span<const uint8_t> file);

}  // namespace q
