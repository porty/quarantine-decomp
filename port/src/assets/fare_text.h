#pragma once
// The fare and mission data files (notes/text_audio.md, notes/fares_missions_spec.md §1.2, §3.2):
// - FARE.ENC (regular passengers) and FARE0-4.ENC (missions, one per zone):
//   text XORed with 0x55. load_fare_strings 0x4ff10 does not parse records:
//   it skips k raw '/' bytes (0x7a), then takes the next six '"'-delimited
//   strings (0x77), wherever they are. Selector k loads record k-1.
// - MISSIL0-4.IMG: plain ASCII mission scripts, despite the extension
//   (load_missil_script 0x454e8).
// - BAY0-4.DAT: 40-byte records of the repair / exit / weapon bays shown on the
//   overview map (0x4f640).
// Dialogue is only ever read from the user's files; nothing here holds text.

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace q {

// The six strings of one record (fare_strings 0xa9be0[0..5]).
struct FareStrings {
    std::array<std::string, 6> s;
    int found = 0;  // strings read before the end of the file (6 normally)
};

// load_fare_strings(k), k >= 1, on the raw (still XORed) file.
FareStrings load_fare_strings(std::span<const uint8_t> enc_file, int k);
// Number of '/' record markers in the raw file (= records the game can address).
int count_fare_records(std::span<const uint8_t> enc_file);
// The hex-digit code of a mission's string 0 (c >= 'A' ? c - 0x37 : c - 0x30).
inline int fare_code_digit(char c) { return c >= 'A' ? c - 0x37 : c - 0x30; }

// One MISSIL record (load_missil_script(r)).
struct MissilRecord {
    int final_field = 0;           // word 0x938dc: 60, or 10 for the zone's last (password) mission
    std::array<int16_t, 64> mp{};  // words 0x93140..
    int count = 0;                 // values read into mp
    int x1() const { return mp[0]; }  // target rectangle in cells, inclusive
    int x2() const { return mp[1]; }
    int y1() const { return mp[2]; }
    int y2() const { return mp[3]; }
    int payment() const { return mp[4]; }
    int count5() const { return mp[5]; }
    // Spawn entry i (9 words at mp[6 + 9i]): x, y, group, b66, angle, f5c, f5e, hp, speed.
    int entry(int i, int field) const { return mp[static_cast<size_t>(6 + 9 * i + field)]; }
};

// Skips r+1 ':' bytes, reads up to 400 bytes and parses them. The last record of
// a file has no closing ':'; the original then parses stale stack bytes after the
// file's end. The port stops at the end of the data. DEVIATION.
MissilRecord parse_missil(std::span<const uint8_t> file, int r);
int count_missil_records(std::span<const uint8_t> file);  // ':' count

// BAY%d.DAT record: {s16 type, s16 zone, s32 global x, s32 global y, ..., s16 +0x24}.
// Types 1 REPAIR, 2 EXIT, 3 WEAPON. Global = world + district offset * 256.
struct BayRecord {
    int type = 0, zone = 0;
    int gx = 0, gy = 0;
    int rnd = 0;
};
std::vector<BayRecord> parse_bay_dat(std::span<const uint8_t> file);

}  // namespace q
