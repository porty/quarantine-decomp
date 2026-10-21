#include "game/save_game.h"

#include <algorithm>
#include <map>
#include <stdexcept>

#include "assets/exe_image.h"
#include "game/game_state.h"
#include "game/player.h"
#include "world/level.h"

namespace q::save {
namespace {

// save_block_table 0x8afa0 (address, size), in file order (§1.1).
constexpr std::array<std::pair<uint32_t, uint16_t>, kBlockCount> kBlockList{{
    {0x9391a, 2},  {0x93920, 2},  {0x915b8, 48}, {0x92588, 40}, {0x93480, 12}, {0x93474, 12}, {0x932f4, 4},
    {0x932f0, 4},  {0x8ec90, 2},  {0x9387c, 2},  {0x9342c, 4},  {0x9381c, 2},  {0x93418, 4},  {0x93414, 4},
    {0x9340c, 4},  {0x937e2, 2},  {0x937e8, 2},  {0x937cc, 2},  {0x937d6, 2},  {0x937de, 2},  {0x937ce, 2},
    {0x9390a, 2},  {0x93912, 2},  {0x9390c, 2},  {0x93490, 4},  {0x9348c, 4},  {0x93902, 2},  {0x938fc, 2},
    {0x93900, 2},  {0x938f6, 2},  {0x9390e, 2},  {0x938dc, 2},  {0x938d2, 2},  {0x938e0, 2},  {0x938d4, 2},
    {0x88c4c, 2},  {0x93508, 2},  {0x938d8, 2},  {0x938ec, 2},  {0x938ca, 2},  {0x938da, 2},  {0x938e2, 2},
    {0x938c8, 2},  {0x938d0, 2},  {0x93884, 2},  {0x93894, 2},  {0x9344c, 4},  {0x93450, 4},  {0x93470, 4},
    {0x9346c, 4},  {0x93890, 2},  {0x93886, 2},  {0x938a4, 2},  {0x9389c, 2},  {0x938ac, 2},  {0x937d8, 2},
    {0x937dc, 2},  {0x9380e, 2},  {0x937f6, 2},  {0x937ea, 2},  {0x937ec, 2},  {0x938f8, 2},  {0x93910, 2},
    {0x937e0, 2},  {0x937f0, 2},  {0x937ee, 2},  {0x937f2, 2},  {0x9380a, 2},  {0x937fc, 2},  {0x937fa, 2},
    {0x937e6, 2},  {0x8fc20, 6200}, {0x930f8, 40}, {0x93926, 2}, {0x938e8, 2},  {0x934f8, 28}, {0x87156, 2},
    {0x937c0, 2},  {0x93140, 128}, {0x937a6, 2}, {0x937aa, 2},  {0x937a2, 2},  {0x870b0, 2},  {0x88a6a, 2},
    {0x88a6c, 2},  {0x937ae, 2},  {0xa91ce, 2},  {0xa91d2, 2},  {0xa9158, 2},  {0xa915c, 2},  {0xa915a, 2},
    {0xa9154, 2},  {0xa9152, 2},  {0xa9156, 2},  {0xa915e, 2},  {0x8ed50, 240}, {0x937a8, 2}, {0x864e0, 2},
    {0x937ac, 2},  {0x938fa, 2},  {0x938f4, 2},  {0x8e9c8, 2},  {0x88c3c, 2},  {0x88a68, 2},
}};

std::array<BlockDef, kBlockCount> make_blocks() {
    std::array<BlockDef, kBlockCount> b{};
    size_t off = kHeaderSize;
    for (size_t i = 0; i < kBlockCount; ++i) {
        b[i] = {kBlockList[i].first, kBlockList[i].second, static_cast<uint16_t>(off)};
        off += kBlockList[i].second;
    }
    return b;
}

// The file offsets of [a, a+w) in every block that holds it, in table order.
template <class F>
void each_copy(uint32_t a, int w, F&& f) {
    for (const BlockDef& b : blocks())
        if (a >= b.addr && a + static_cast<uint32_t>(w) <= b.addr + b.size) f(static_cast<size_t>(b.file_off + (a - b.addr)));
}

// The original's district offsets (word pairs 0x8c710 + 4*zone).
struct Off { int x, y; };
constexpr Off kZoneOff[5] = {{253, 85}, {98, 205}, {396, 30}, {57, 90}, {96, 282}};

// --- think table mapping (§2.3) ---

// Port Think -> index for the thinks with a single entry.
int fixed_index(Think t) {
    switch (t) {
        case Think::Ped: return 0;
        case Think::DropperGen: return 1;
        case Think::JumperGen: return 3;
        case Think::PedWalker: return 7;
        case Think::PedPavement: return 8;
        case Think::PedStander: return 9;
        case Think::Vehicle: return 19;
        case Think::StreetIdle: return 21;
        case Think::MolotovThrower: return 30;
        case Think::ThrownObject: return 32;
        case Think::CityTurret: return 33;
        case Think::CitygunBullet: return 34;
        case Think::EnemyTracer: return 39;
        case Think::Toilet: return 40;
        case Think::ToiletInit: return 41;
        case Think::MissileGun: return 56;
        case Think::Disc: return 22;
        case Think::HangBomb: return 24;
        case Think::Balloon: return 26;
        case Think::Barrel: return 28;
        case Think::Launcher: return 35;
        case Think::Spikes: return 42;
        case Think::Drone: return 53;
        case Think::DroneBomb: return 55;
        case Think::TossedPackage: return 58;
        case Think::Fireball: return 62;
        case Think::PlasmaShell: return 64;
        case Think::FlyerPlasma: return 117;
        case Think::DroppedMine: return 65;
        case Think::EnemyMissile: return 66;
        case Think::WalkingMine: return 67;
        case Think::RoofgunBurst: return 68;
        case Think::RoofgunTracer: return 69;
        case Think::Shotgun: return 70;
        case Think::ShockerWave: return 71;
        case Think::ShockerInit: return 72;
        case Think::Reaper: return 73;
        case Think::ReaperInit: return 74;
        case Think::HomingMissile: return 75;
        case Think::SnakeBiteInit: return 76;
        case Think::HideShriekInit: return 77;
        case Think::Obliterator: return 78;
        case Think::ObliteratorInit: return 79;
        case Think::ObliteratorBomb: return 80;
        case Think::SnakeChild: return 81;
        case Think::SpecialGun: return 82;
        case Think::SpecialGunInit: return 83;
        case Think::SpecialTracer: return 84;
        case Think::Belcher: return 85;
        case Think::BelcherInit: return 86;
        case Think::Mortar: return 87;
        case Think::MortarInit: return 88;
        case Think::MortarFragment: return 89;
        case Think::Flamer: return 90;
        case Think::FlamerInit: return 91;
        case Think::Fission: return 92;
        case Think::Widow: return 93;
        case Think::WidowInit: return 94;
        case Think::SpikeMine: return 95;
        case Think::SpikeInit: return 96;
        case Think::Devastator: return 97;
        case Think::DevastatorInit: return 98;
        case Think::GroundRound: return 100;
        case Think::GroundRoundInit: return 101;
        case Think::Explosion: return 102;
        case Think::ExplosionB: return 103;
        case Think::ExplosionRelease: return 104;
        case Think::ExplosionInFace: return 107;
        case Think::ExplosionC: return 115;
        case Think::ToiletSpawner: return 116;
        case Think::RandomExplosions: return 120;
        case Think::ScreenFlash: return 123;
        case Think::PaletteReload: return 122;
        case Think::FogDecay: return 124;
        default: return -1;
    }
}

// System thinks by slot (§2.3): the player, particles, animated textures,
// smoke puffs, the render and the cockpit overlay.
int system_index(int slot) {
    switch (slot) {
        case 0: return 57;
        case 1: return 105;
        case 2: return 110;
        case 3: return 99;
        case 48: return 108;
        case 49: return 20;
        default: return -1;
    }
}

constexpr int kMobIndex[4] = {14, 114, 112, 113};  // ObjectSystem::Mob: mad mob, zombies, football, zoo

bool in_pool(int slot) {
    return slot >= ObjectSystem::kPoolFirst && slot < ObjectSystem::kPoolFirst + ObjectSystem::kPoolSize;
}

}  // namespace

const std::array<BlockDef, kBlockCount>& blocks() {
    static const std::array<BlockDef, kBlockCount> b = make_blocks();
    return b;
}

// save_think_table 0x8b2e8 (§2.2)
const std::array<uint32_t, kThinkCount> kThinks{{
    0x1b3ec, 0x1d1bc, 0x1d2b0, 0x1d318, 0x1d474, 0x1df04, 0x1df98, 0x1e020, 0x1e1a8, 0x1e430, 0x1e4c0, 0x1e540,
    0x1e62c, 0x1e6a4, 0x20dd4, 0x3ec30, 0x3ed04, 0x3ed50, 0x3ee04, 0x17aa0, 0x2d114, 0x4c640, 0x4c6c8, 0x4c758,
    0x4c8e0, 0x4c9f4, 0x4cabc, 0x4cb54, 0x4ccd4, 0x4ceec, 0x4cf98, 0x4d0e8, 0x4d2a0, 0x4d4a0, 0x4db28, 0x4dd90,
    0x4df6c, 0x4e0c8, 0x4e2e0, 0x4e370, 0x4e430, 0x4e574, 0x4e6d4, 0x4e780, 0x4e870, 0x4e8bc, 0x4e918, 0x4e944,
    0x4e970, 0x4e99c, 0x4e9c8, 0x4ea2c, 0x4ea70, 0x4ecdc, 0x4edf0, 0x4f07c, 0x4f1fc, 0x31210, 0x32324, 0x177ac,
    0x1788c, 0x17920, 0x2161c, 0x217b4, 0x21a38, 0x21e90, 0x21ff0, 0x22d3c, 0x28f08, 0x29468, 0x294f8, 0x296ac,
    0x297bc, 0x278b8, 0x27a08, 0x27a80, 0x27e60, 0x27ee8, 0x282d0, 0x28558, 0x28720, 0x28a28, 0x26d88, 0x26f28,
    0x2771c, 0x299b8, 0x29b94, 0x29cc8, 0x29ec4, 0x2a0ec, 0x2a1e8, 0x2a5a4, 0x2a6f4, 0x23a08, 0x23b10, 0x23bd0,
    0x23d04, 0x23df0, 0x24014, 0x2412c, 0x2452c, 0x24934, 0x3da4c, 0x3dacc, 0x3db4c, 0x3e1f8, 0x3e3e8, 0x3e4d8,
    0x40e0c, 0x315f4, 0x3609c, 0x20640, 0x2106c, 0x212b0, 0x20ac8, 0x3d9b0, 0x4f524, 0x49778, 0x48cd4, 0x49894,
    0x46448, 0x2053c, 0x3547c, 0x354b4, 0x35450,
}};

namespace {
// The data object's dwords as stored in the file (DOS/4GW applies fixups at
// load time; the stored value is the offset from the object's base).
uint32_t exe_dword(const ExeImage& exe, uint32_t a) {
    uint32_t v = 0;
    for (int b = 3; b >= 0; --b) v = (v << 8) | exe.byte(a + static_cast<uint32_t>(b));
    return v;
}
uint32_t exe_word(const ExeImage& exe, uint32_t a) { return exe.byte(a) | (static_cast<uint32_t>(exe.byte(a + 1)) << 8); }
constexpr uint32_t kDataBase = 0x80000, kCodeBase = 0x10000;
}  // namespace

bool block_table_matches(const ExeImage& exe) {
    for (size_t i = 0; i < kBlockCount; ++i) {
        const uint32_t e = 0x8afa0 + 8 * static_cast<uint32_t>(i);
        if (exe_dword(exe, e) + kDataBase != blocks()[i].addr) return false;
        if (exe_word(exe, e + 4) != blocks()[i].size) return false;
    }
    return exe_word(exe, 0x8afa0 + 8 * kBlockCount + 4) == 0;  // the terminator
}

bool think_table_matches(const ExeImage& exe) {
    for (size_t i = 0; i < kThinkCount; ++i)
        if (exe_dword(exe, 0x8b2e8 + 4 * static_cast<uint32_t>(i)) + kCodeBase != kThinks[i]) return false;
    return exe_dword(exe, 0x8b2e8 + 4 * kThinkCount) == 0;
}

// ---------------------------------------------------------------------------
// SaveImage

size_t SaveImage::read_off(uint32_t a, int width) const {
    size_t found = 0;
    bool any = false;
    each_copy(a, width, [&](size_t off) { found = off; any = true; });  // the last copy wins (block 75)
    if (!any) throw std::out_of_range("save image: address not in a block");
    return found;
}

int SaveImage::u8(uint32_t a) const { return bytes[read_off(a, 1)]; }
int SaveImage::s8(uint32_t a) const { return static_cast<int8_t>(bytes[read_off(a, 1)]); }
int SaveImage::u16(uint32_t a) const {
    const size_t o = read_off(a, 2);
    return bytes[o] | (bytes[o + 1] << 8);
}
int SaveImage::s16(uint32_t a) const { return static_cast<int16_t>(static_cast<uint16_t>(u16(a))); }
uint32_t SaveImage::u32(uint32_t a) const {
    const size_t o = read_off(a, 4);
    return bytes[o] | (static_cast<uint32_t>(bytes[o + 1]) << 8) | (static_cast<uint32_t>(bytes[o + 2]) << 16) |
           (static_cast<uint32_t>(bytes[o + 3]) << 24);
}
int32_t SaveImage::s32(uint32_t a) const { return static_cast<int32_t>(u32(a)); }

void SaveImage::put8(uint32_t a, int v) {
    bool any = false;
    each_copy(a, 1, [&](size_t o) { bytes[o] = static_cast<uint8_t>(v); any = true; });
    if (!any) throw std::out_of_range("save image: address not in a block");
}
void SaveImage::put16(uint32_t a, int v) {
    const auto w = static_cast<uint16_t>(v);
    bool any = false;
    each_copy(a, 2, [&](size_t o) {
        bytes[o] = static_cast<uint8_t>(w);
        bytes[o + 1] = static_cast<uint8_t>(w >> 8);
        any = true;
    });
    if (!any) throw std::out_of_range("save image: address not in a block");
}
void SaveImage::put32(uint32_t a, int64_t v) {
    const auto d = static_cast<uint32_t>(v);
    bool any = false;
    each_copy(a, 4, [&](size_t o) {
        for (size_t i = 0; i < 4; ++i) bytes[o + i] = static_cast<uint8_t>(d >> (8 * i));
        any = true;
    });
    if (!any) throw std::out_of_range("save image: address not in a block");
}

std::span<uint8_t, kObjSize> SaveImage::object(int slot) {
    return std::span<uint8_t, kObjSize>(bytes.data() + kObjFileOff + static_cast<size_t>(kObjSize * slot), kObjSize);
}
std::span<const uint8_t, kObjSize> SaveImage::object(int slot) const {
    return std::span<const uint8_t, kObjSize>(bytes.data() + kObjFileOff + static_cast<size_t>(kObjSize * slot), kObjSize);
}
uint32_t SaveImage::think_dword(int slot) const { return u32(kObjTable + static_cast<uint32_t>(kObjSize * slot)); }

std::string SaveImage::description() const {
    std::string s;
    for (size_t i = 1; i <= kDescLen; ++i) {
        const uint8_t c = bytes[i];
        s.push_back(c < 0x20 || c > 0x5a ? ' ' : static_cast<char>(c));
    }
    return s;
}

std::array<uint8_t, kDescLen> encode_description(std::string_view text) {
    std::array<uint8_t, kDescLen> d{};
    d.fill(' ');
    d[kDescLen - 1] = 0;  // text_input_clear: byte 39 = 0
    size_t n = 0;
    for (char ch : text) {
        if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
        const bool ok = (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == ' ';
        if (!ok) continue;
        if (n < static_cast<size_t>(kMaxDescChars)) d[n++] = static_cast<uint8_t>(ch);
    }
    return d;
}

void SaveImage::set_description(std::string_view text) {
    const auto d = encode_description(text);
    std::copy(d.begin(), d.end(), bytes.begin() + 1);
}

// ---------------------------------------------------------------------------
// Files

SlotState classify(std::optional<std::span<const uint8_t>> file) {
    if (!file) return SlotState::Missing;
    if (file->empty() || (*file)[0] == '0') return SlotState::Empty;
    if ((*file)[0] != '1' || file->size() < kImageSize) return SlotState::Corrupt;
    SaveImage img;
    std::copy_n(file->begin(), kImageSize, img.bytes.begin());
    if (saved_zone(img) < 0) return SlotState::Corrupt;
    for (int s = 0; s < kObjSlots; ++s) {
        const uint32_t t = img.think_dword(s);
        if (t != 0xffffffffu && t >= static_cast<uint32_t>(kThinkCount)) return SlotState::Corrupt;
    }
    return SlotState::Valid;
}

std::string slot_description(std::span<const uint8_t> file) {
    const SlotState st = classify(file);
    if (st != SlotState::Valid && st != SlotState::Empty) return {};
    // read_save_descriptions: byte 0, then 40 bytes over it (a short file
    // leaves the cleared buffer's spaces).
    std::string s(kDescLen, ' ');
    for (size_t i = 0; i < kDescLen && i + 1 < file.size(); ++i) {
        const uint8_t c = file[i + 1];
        s[i] = c < 0x20 || c > 0x5a ? ' ' : static_cast<char>(c);
    }
    return s;
}

std::optional<SaveImage> parse(std::span<const uint8_t> file) {
    if (classify(file) != SlotState::Valid) return std::nullopt;
    SaveImage img;
    std::copy_n(file.begin(), kImageSize, img.bytes.begin());
    return img;
}

std::vector<uint8_t> serialise(const SaveImage& img) { return {img.bytes.begin(), img.bytes.end()}; }

std::array<uint8_t, 16> empty_slot_file() {
    return {'0', 'N', 'O', ' ', 'G', 'A', 'M', 'E', ' ', 'S', 'A', 'V', 'E', 'D', '\r', '\n'};
}

// ---------------------------------------------------------------------------
// Thinks

int tag_think_index(int tag) {
    if (tag >= 1 && tag <= 3) return 23;
    if (tag >= 4 && tag <= 6) return 29;
    if (tag >= 7 && tag <= 9) return 25;
    if (tag >= 10 && tag <= 12) return 27;
    if (tag >= 13 && tag <= 18) return 43;
    if (tag >= 60 && tag <= 63) return 12;
    switch (tag) {
        case 19: return 47;
        case 20: return 46;
        case 21: case 22: return 44;
        case 23: return 48;
        case 24: return 49;
        case 25: case 26: return 51;
        case 27: case 28: return 45;
        case 29: case 30: return 50;
        case 31: case 32: return 5;
        case 33: return 60;
        case 34: return 59;
        case 35: return 61;
        case 36: return 10;
        case 37: return 4;
        case 38: return 119;
        case 39: return 31;
        case 40: return 2;
        case 41: return 6;
        case 42: case 45: return 7;
        case 43: return 9;
        case 44: return 13;
        case 48: return 118;
        case 50: case 53: return 54;
        case 51: case 55: return 36;
        case 54: return 41;
        default: return -1;
    }
}

int think_index(const GameObject& o, int slot) {
    switch (o.think) {
        case Think::Free: return in_pool(slot) ? 21 : -1;  // the pool slots are never free in the original
        case Think::System: {
            if (o.orig_think >= 0) return o.orig_think;  // as loaded (106/109 before their first frame)
            return system_index(slot);
        }
        case Think::TagInit: {
            const int i = tag_think_index(o.tag);
            return i >= 0 ? i : (in_pool(slot) ? 21 : -1);
        }
        case Think::MobSpawner: return kMobIndex[std::clamp(o.tag, 0, 3)];
        case Think::Opaque: return o.orig_think;
        default: return fixed_index(o.think);
    }
}

bool think_from_index(int index, int slot, int cell_tag, GameObject& o) {
    o.orig_think = -1;
    o.tag = 0;
    if (index == -1) {
        o.think = in_pool(slot) ? Think::StreetIdle : Think::Free;
        return true;
    }
    if (index < 0 || index >= kThinkCount) return false;
    // System thinks in their own slot.
    if (index == 57 || index == 109 || index == 105 || index == 106 || index == 110 || index == 99 || index == 108 ||
        index == 20) {
        const int own = (index == 109) ? 57 : (index == 106) ? 105 : index;
        if (system_index(slot) == own) {
            o.think = Think::System;
            o.orig_think = index;
            return true;
        }
        o.think = Think::Opaque;  // a system think in another slot: keep it as it is
        o.orig_think = index;
        return true;
    }
    for (int k = 0; k < 4; ++k)
        if (kMobIndex[k] == index) {
            o.think = Think::MobSpawner;
            o.tag = k;
            return true;
        }
    // A map-tag init: the tag under the record's cell if it matches, else the first tag of the list.
    auto tag_init = [&]() -> bool {
        int tag = 0;
        if (cell_tag > 0 && tag_think_index(cell_tag) == index) tag = cell_tag;
        for (int t = 1; t < 64 && tag == 0; ++t)
            if (tag_think_index(t) == index) tag = t;
        if (tag == 0) return false;
        o.think = Think::TagInit;  // the init runs again on the next frame
        o.tag = tag;
        return true;
    };
    // The ped inits double as ambient inits (no tag cell) and map-tag inits.
    if (index == 7 || index == 9) {
        if (cell_tag > 0 && tag_think_index(cell_tag) == index) return tag_init();
        o.think = index == 7 ? Think::PedWalker : Think::PedStander;
        return true;
    }
    if (index == 41) {  // toilet_setup: the port's ToiletInit (also tag 54's init)
        o.think = Think::ToiletInit;
        return true;
    }
    for (int t = 0; t <= static_cast<int>(Think::Opaque); ++t) {
        const Think th = static_cast<Think>(t);
        if (th == Think::Free || th == Think::System || th == Think::TagInit ||
            th == Think::MobSpawner || th == Think::Opaque)
            continue;
        if (fixed_index(th) == index) {
            o.think = th;
            return true;
        }
    }
    if (tag_init()) return true;
    o.think = Think::Opaque;  // a think the port does not run (§4.4)
    o.orig_think = index;
    return true;
}

bool is_ped_record(const GameObject& o) {
    switch (o.think) {
        case Think::Ped: case Think::PedStander: case Think::PedPavement: case Think::PedWalker: return true;
        default: return o.cls == 4;
    }
}

// ---------------------------------------------------------------------------
// Session <-> image

namespace {

// The original's map grid pointer for a cell index (§2.4).
uint32_t cell_ptr(uint32_t base, int idx) { return base + 2u * static_cast<uint32_t>(idx); }
int cell_from_ptr(uint32_t base, uint32_t ptr, const Level& lv) {
    const int64_t d = static_cast<int64_t>(ptr) - static_cast<int64_t>(base);
    const int64_t n = static_cast<int64_t>(lv.map.width) * lv.map.height;
    if (d < 0 || (d & 1) || d / 2 >= n) return -1;
    return static_cast<int>(d / 2);
}

struct ObjWriter {
    std::span<uint8_t, kObjSize> r;
    void b8(int off, int v) { r[static_cast<size_t>(off)] = static_cast<uint8_t>(v); }
    void w16(int off, int v) {
        const auto w = static_cast<uint16_t>(v);
        r[static_cast<size_t>(off)] = static_cast<uint8_t>(w);
        r[static_cast<size_t>(off) + 1] = static_cast<uint8_t>(w >> 8);
    }
    void d32(int off, int64_t v) {
        const auto d = static_cast<uint32_t>(v);
        for (size_t i = 0; i < 4; ++i) r[static_cast<size_t>(off) + i] = static_cast<uint8_t>(d >> (8 * i));
    }
};
struct ObjReader {
    std::span<const uint8_t, kObjSize> r;
    int u8(int off) const { return r[static_cast<size_t>(off)]; }
    int s8(int off) const { return static_cast<int8_t>(r[static_cast<size_t>(off)]); }
    int s16(int off) const {
        return static_cast<int16_t>(static_cast<uint16_t>(r[static_cast<size_t>(off)] | (r[static_cast<size_t>(off) + 1] << 8)));
    }
    uint32_t u32(int off) const {
        uint32_t v = 0;
        for (int i = 3; i >= 0; --i) v = (v << 8) | r[static_cast<size_t>(off + i)];
        return v;
    }
    int s32(int off) const { return static_cast<int32_t>(u32(off)); }
};

// The modelled fields of a record (§2.1); the pedestrian meaning of a shared
// offset when the record is a ped's.
void write_object(ObjWriter w, const GameObject& o, int slot, uint32_t tag_ptr) {
    const bool ped = is_ped_record(o);
    w.d32(0x00, think_index(o, slot));
    w.w16(0x04, o.z);
    w.d32(0x08, o.x);
    w.d32(0x0c, o.y);
    w.w16(0x10, o.vx);
    w.w16(0x12, o.vy);
    w.w16(0x14, o.lane);
    w.w16(0x16, o.size);
    w.b8(0x20, o.frame);
    w.b8(0x21, ped ? o.walk_timer : o.spin);
    w.b8(0x22, o.vmode);
    w.w16(0x24, o.cls);
    w.w16(0x26, o.group_index);
    w.w16(0x28, o.type);
    w.w16(0x2a, ped ? o.walk_phase : o.body_angle);
    w.w16(0x2c, ped ? o.pause : o.junction_latch);
    w.w16(0x2e, o.last_block);
    w.w16(0x30, ped ? o.cross_line : o.fire_step);
    w.w16(0x32, o.cooldown);
    w.w16(0x34, o.variant);
    w.w16(0x36, ped ? o.step : o.turret_target);
    w.w16(0x38, ped ? o.wait : o.flyer_step);
    w.w16(0x3a, o.fall);
    w.w16(0x3c, o.vz);
    w.w16(0x3e, o.radius);
    w.w16(0x40, o.seq_timer);
    w.w16(0x42, o.half_height);
    w.b8(0x44, o.hit_cause);
    w.w16(0x46, o.hp);
    w.w16(0x48, o.state);
    w.w16(0x4a, o.lane_dir);
    w.w16(0x4c, o.speed);
    w.w16(0x4e, o.target_speed);
    w.w16(0x50, o.turn_sign);
    w.w16(0x52, o.heading);
    w.w16(0x54, o.target_heading);
    w.w16(0x56, ped ? o.block_lock : o.junction_phase);
    w.w16(0x58, ped ? o.undo_timer : o.knock);
    w.w16(0x5a, ped ? o.pending_turn : o.knock_dir);
    w.w16(0x5c, ped ? o.special : o.weapon_front);
    w.w16(0x5e, o.weapon_rear);
    w.w16(0x60, o.scratch60);
    w.w16(0x62, o.scratch62);
    w.w16(0x64, o.attack_mode);
    w.b8(0x66, o.tint);
    w.w16(0x68, o.mass);
    w.d32(0x6c, tag_ptr);
    w.w16(0x70, o.mission);
    w.w16(0x72, o.goal_mode);
    w.d32(0x74, o.goal_x);
    w.d32(0x78, o.goal_y);
}

// The record's fields; the other meaning of the shared offsets stays 0.
void read_object(ObjReader r, GameObject& o) {
    const bool ped = is_ped_record(o);
    o.z = r.s16(0x04);
    o.x = r.s32(0x08);
    o.y = r.s32(0x0c);
    o.vx = r.s16(0x10);
    o.vy = r.s16(0x12);
    o.lane = r.s16(0x14);
    o.size = r.s16(0x16);
    o.frame = r.u8(0x20);
    (ped ? o.walk_timer : o.spin) = r.s8(0x21);
    o.vmode = r.u8(0x22);
    o.group_index = r.s16(0x26);
    o.type = r.s16(0x28);
    (ped ? o.walk_phase : o.body_angle) = r.s16(0x2a);
    (ped ? o.pause : o.junction_latch) = r.s16(0x2c);
    o.last_block = r.s16(0x2e);
    (ped ? o.cross_line : o.fire_step) = r.s16(0x30);
    o.cooldown = r.s16(0x32);
    o.variant = r.s16(0x34);
    (ped ? o.step : o.turret_target) = r.s16(0x36);
    (ped ? o.wait : o.flyer_step) = r.s16(0x38);
    o.fall = r.s16(0x3a);
    o.vz = r.s16(0x3c);
    o.radius = r.s16(0x3e);
    o.seq_timer = r.s16(0x40);
    o.half_height = r.s16(0x42);
    o.hit_cause = r.u8(0x44);
    o.hp = r.s16(0x46);
    o.state = r.s16(0x48);
    o.lane_dir = r.s16(0x4a);
    o.speed = r.s16(0x4c);
    o.target_speed = r.s16(0x4e);
    o.turn_sign = r.s16(0x50);
    o.heading = r.s16(0x52);
    o.target_heading = r.s16(0x54);
    (ped ? o.block_lock : o.junction_phase) = r.s16(0x56);
    (ped ? o.undo_timer : o.knock) = r.s16(0x58);
    (ped ? o.pending_turn : o.knock_dir) = r.s16(0x5a);
    (ped ? o.special : o.weapon_front) = r.s16(0x5c);
    o.weapon_rear = r.s16(0x5e);
    o.scratch60 = r.s16(0x60);
    o.scratch62 = r.s16(0x62);
    o.attack_mode = r.s16(0x64);
    o.tint = r.s8(0x66);
    o.mass = r.s16(0x68);
    o.mission = r.s16(0x70);
    o.goal_mode = r.s16(0x72);
    o.goal_x = r.s32(0x74);
    o.goal_y = r.s32(0x78);
}

// Portrait words in file order (blocks 88..94).
constexpr uint32_t kLookHead = 0xa9158, kLookFace = 0xa915c, kLookHair = 0xa915a, kLookExtra = 0xa9154,
                   kLookHat = 0xa9152, kLookTop = 0xa9156, kLookBody = 0xa915e;

}  // namespace

SaveImage new_game_base() { return SaveImage{}; }

int saved_zone(const SaveImage& img) {
    const int z = img.s16(0x9391a);
    return z >= 0 && z <= 4 ? z : -1;
}

SaveImage capture(const Session& s, const SaveImage& base, const MapBase& b, std::string_view description) {
    SaveImage img = base;
    img.bytes[0] = '1';
    img.set_description(description);
    const GameState& g = s.game;
    const Player::SaveState p = s.player.save_state();
    const WeaponState& w = s.objects.weapons();
    const Inventory& inv = w.inv;

    img.put16(0x9391a, g.zone);
    img.put16(0x93920, p.stock.hull);
    for (uint32_t i = 0; i < 6; ++i) {  // weapon_table: {level, -, ammo, -}
        img.put16(0x915b8 + 8 * i, inv.level[i]);
        img.put16(0x915bc + 8 * i, inv.ammo[i]);
    }
    img.put16(0x92590, p.stock.battery_type);  // repair items (§1.2)
    img.put16(0x92594, p.stock.battery_charge);
    img.put16(0x92598, p.stock.armour_level);
    img.put16(0x9259c, p.stock.armour);
    img.put16(0x925a4, p.stock.nitro);
    for (uint32_t base_addr : {0x93480u, 0x93474u}) {  // cam_pos; view_cam_pos (D) = cam_pos
        img.put32(base_addr, p.cam_x);
        img.put32(base_addr + 4, p.cam_y);
        img.put32(base_addr + 8, p.cam_z);
    }
    img.put32(0x932f4, p.x8);
    img.put32(0x932f0, p.y8);
    img.put16(0x8ec90, p.heading);
    img.put16(0x9387c, p.view_heading);
    img.put32(0x9342c, 0);  // analog throttle (D)
    img.put16(0x9381c, p.speed);
    img.put32(0x93418, p.speed_fx);
    img.put32(0x9340c, 0);  // drift (D)
    img.put16(0x937cc, g.clock_seconds);
    img.put16(0x937d6, g.clock_minutes);
    img.put16(0x937de, g.clock_hours);
    img.put16(0x9390a, g.mission_state);
    img.put16(0x93912, g.mission_target_obj);
    img.put16(0x9390c, g.mission_count);
    img.put32(0x93490, g.target_x);
    img.put32(0x9348c, g.target_y);
    img.put16(0x93902, g.missil.mp[0]);  // the MISSIL rectangle copies (D)
    img.put16(0x938fc, g.missil.mp[1]);
    img.put16(0x93900, g.missil.mp[2]);
    img.put16(0x938f6, g.missil.mp[3]);
    img.put16(0x9390e, g.mission_type);
    img.put16(0x938dc, g.fares_field);
    img.put16(0x88c4c, g.passenger);
    img.put16(0x93508, g.fare_selector);  // blocks 36 and 75
    img.put16(0x938d8, g.mission_progress);
    img.put16(0x938ec, g.fare_mission_k);
    img.put16(0x938ca, g.fare_ped_slot1);
    img.put16(0x938da, g.ready_to_board);
    img.put16(0x938e2, g.missions_completed);
    img.put16(0x938c8, g.per_second_last);
    img.put16(0x938d0, g.clock_last);
    img.put16(0x93884, inv.current);
    img.put16(0x93894, w.mortar_zone);
    img.put32(0x9344c, w.zone_x);
    img.put32(0x93450, w.zone_y);
    img.put32(0x93470, w.wave_x);
    img.put32(0x9346c, w.wave_y);
    img.put16(0x93890, w.wave_active);
    img.put16(0x93886, w.wave_heading);
    img.put16(0x938a4, w.flash_left);
    img.put16(0x9389c, w.flash_right);
    img.put16(0x938ac, w.front_flag);
    img.put16(0x937d8, p.nitro_timer);
    img.put16(0x937ea, p.bump_step);
    img.put16(0x937ec, p.bump_row);
    img.put16(0x938f8, p.knockback_mag);
    img.put16(0x93910, p.knockback_dir);
    img.put16(0x937e0, p.airborne);
    img.put16(0x937f0, p.jump_bounces);
    img.put16(0x937ee, p.vz);
    img.put16(0x937f2, p.jump_phase);
    img.put16(0x9380a, p.spin_frames);
    img.put16(0x937fc, p.spin_dir);

    // The object table (§2): a slot respawned since the base was loaded starts from zeros.
    for (int slot = 0; slot < kObjSlots; ++slot) {
        auto rec = img.object(slot);
        if (s.objects.respawned(slot)) std::fill(rec.begin(), rec.end(), uint8_t{0});
        const GameObject& o = s.objects.obj(slot);
        const uint32_t ptr = (o.tag_cell >= 0 && b.learned) ? cell_ptr(b.value, o.tag_cell) : 0;
        write_object(ObjWriter{rec}, o, slot, ptr);
    }
    for (uint32_t i = 0; i < 20; ++i) img.put16(0x930f8 + 2 * i, 10 + static_cast<int>(i));  // street pool (D)

    img.put16(0x93926, g.cash);
    img.put16(0x938e8, g.fare_value);
    if (g.fare_dest_cell >= 0) img.put32(0x934f8, cell_ptr(b.value, g.fare_dest_cell));  // else: keep the base's
    img.put16(0x934fc, g.fare_waiting);
    img.put16(0x934fe, g.fare_elapsed);
    img.put16(0x93500, g.fare_limit);
    img.put32(0x9350c, g.fare_dest_gx);
    img.put32(0x93510, g.fare_dest_gy);
    img.put16(0x87156, g.target_label);
    img.put16(0x937c0, g.target_kind);
    for (uint32_t i = 0; i < 64; ++i) img.put16(0x93140 + 2 * i, g.missil.mp[i]);
    img.put16(0x937a6, g.ticker.pos);
    img.put16(0x937aa, g.ticker.id);
    img.put16(0x937a2, g.ticker.count);
    img.put16(0x870b0, g.gang_target);
    img.put16(0x88a6a, 0);  // on_lift (D)
    img.put16(0x88a6c, p.water_state);
    img.put16(0x937ae, g.pickup_ping);
    img.put16(0xa91ce, g.boss_max_hp);
    img.put16(0xa91d2, g.mission_speed);
    img.put16(kLookHead, g.look.head);
    img.put16(kLookFace, g.look.face);
    img.put16(kLookHair, g.look.hair);
    img.put16(kLookExtra, g.look.extra);
    img.put16(kLookHat, g.look.hat);
    img.put16(kLookTop, g.look.top);
    img.put16(kLookBody, g.look.body);
    const size_t nr = std::min<size_t>(g.rubble.size(), 30);
    for (size_t i = 0; i < nr; ++i) {  // entries past the count keep the base's bytes
        const RubbleRect& r = g.rubble[i];
        const uint32_t a = 0x8ed50 + 8 * static_cast<uint32_t>(i);
        img.put16(a, r.x1);
        img.put16(a + 2, r.y1);
        img.put16(a + 4, r.w);
        img.put16(a + 6, r.h);
    }
    img.put16(0x937a8, static_cast<int>(nr));
    img.put16(0x864e0, g.passenger_sprite_idx);
    img.put16(0x937ac, g.fares_until_mission);
    img.put16(0x938fa, g.clock_min);
    img.put16(0x938f4, g.clock_sec);
    img.put16(0x8e9c8, g.package_tossed);
    img.put16(0x88c3c, p.hazard_ctr);
    img.put16(0x88a68, p.battery_flash_ctr);
    return img;
}

std::optional<uint32_t> recover_map_base(const SaveImage& img, const Level& level) {
    const int zone = saved_zone(img);
    const int W = level.map.width, H = level.map.height;
    if (zone < 0 || W <= 0 || H <= 0) return std::nullopt;
    // Exact: the fare destination of a passenger with a cell-based destination.
    const int type = img.s16(0x9390e);
    if (img.s16(0x88c4c) != 0 && (type == 0 || type == 2 || type == 4 || type == 7)) {
        const Off off = kZoneOff[zone];
        const int cx = (img.s32(0x9350c) - off.x * 256) >> 9, cy = (img.s32(0x93510) - off.y * 256) >> 9;
        if (cx >= 0 && cy >= 0 && cx < W && cy < H)
            return img.u32(0x934f8) - 2u * static_cast<uint32_t>(cy * W + cx);
    }
    // Otherwise score the candidates the objects' cell pointers give.
    std::vector<uint32_t> ptrs;
    std::vector<std::pair<uint32_t, int>> cand;  // (pointer, cell under the record)
    for (int s = 0; s < kObjSlots; ++s) {
        if (img.think_dword(s) == 0xffffffffu) continue;
        ObjReader r{img.object(s)};
        const uint32_t p = r.u32(0x6c);
        if (p == 0) continue;
        ptrs.push_back(p);
        const int cx = r.s32(0x08) >> 9, cy = r.s32(0x0c) >> 9;
        if (cx >= 0 && cy >= 0 && cx < W && cy < H) cand.push_back({p, cy * W + cx});
    }
    if (ptrs.empty()) return std::nullopt;
    std::map<uint32_t, std::pair<int, int>> score;  // B -> (pointers on tagged cells, records on their own cell)
    for (auto [p, cell] : cand) {
        const uint32_t B = p - 2u * static_cast<uint32_t>(cell);
        if (score.count(B)) continue;
        int on_tag = 0, own = 0;
        for (uint32_t q : ptrs) {
            const int c = cell_from_ptr(B, q, level);
            if (c >= 0 && level.map.cells[static_cast<size_t>(c)].tag() != 0) ++on_tag;
        }
        for (auto [q, qc] : cand) own += cell_from_ptr(B, q, level) == qc;
        score[B] = {on_tag, own};
    }
    if (score.empty()) return std::nullopt;
    auto best = std::max_element(score.begin(), score.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
    if (best->second.first == 0) return std::nullopt;
    return best->first;
}

void apply(const SaveImage& img, Session& s, MapBase& b) {
    GameState& g = s.game;
    WeaponState& w = s.objects.weapons();
    Inventory& inv = w.inv;
    const Level& lv = s.level;

    // B: from this save if it tells, else what was learned, else the default.
    uint32_t base = b.value;
    if (std::optional<uint32_t> r = recover_map_base(img, lv)) {
        base = *r;
        if (*r != kDefaultMapBase || kDefaultMapBaseMeasured) b = {*r, true};
    }

    g.zone = saved_zone(img);
    Player::SaveState p;
    p.stock.hull = img.s16(0x93920);
    for (uint32_t i = 0; i < 6; ++i) {
        inv.level[i] = img.u16(0x915b8 + 8 * i);
        inv.ammo[i] = img.u16(0x915bc + 8 * i);
    }
    p.stock.battery_type = img.s16(0x92590);
    p.stock.battery_charge = img.s16(0x92594);
    p.stock.armour_level = img.s16(0x92598);
    p.stock.armour = img.s16(0x9259c);
    p.stock.nitro = img.s16(0x925a4);
    p.cam_x = img.s32(0x93480);
    p.cam_y = img.s32(0x93484);
    p.cam_z = img.s32(0x93488);
    p.x8 = img.s32(0x932f4);
    p.y8 = img.s32(0x932f0);
    p.heading = img.s16(0x8ec90);
    p.view_heading = img.s16(0x9387c);
    p.speed = img.s16(0x9381c);
    p.speed_fx = img.s32(0x93418);
    g.clock_seconds = img.s16(0x937cc);
    g.clock_minutes = img.s16(0x937d6);
    g.clock_hours = img.s16(0x937de);
    g.clock_frames = 0;
    g.mission_state = img.s16(0x9390a);
    g.mission_target_obj = img.s16(0x93912);
    g.mission_count = img.s16(0x9390c);
    g.target_x = img.s32(0x93490);
    g.target_y = img.s32(0x9348c);
    g.mission_type = img.s16(0x9390e);
    g.fares_field = img.s16(0x938dc);
    g.passenger = img.s16(0x88c4c) != 0;
    g.fare_selector = img.s16(0x93508);  // block 75's copy
    g.mission_progress = img.s16(0x938d8);
    g.fare_mission_k = img.s16(0x938ec);
    g.fare_ped_slot1 = img.s16(0x938ca);
    g.ready_to_board = img.s16(0x938da) != 0;
    g.missions_completed = img.s16(0x938e2);
    g.per_second_last = img.s16(0x938c8);
    g.clock_last = img.s16(0x938d0);
    inv.current = img.s16(0x93884);
    w.mortar_zone = img.s16(0x93894);
    w.zone_x = img.s32(0x9344c);
    w.zone_y = img.s32(0x93450);
    w.wave_x = img.s32(0x93470);
    w.wave_y = img.s32(0x9346c);
    w.wave_active = img.s16(0x93890);
    w.wave_heading = img.s16(0x93886);
    w.flash_left = img.s16(0x938a4);
    w.flash_right = img.s16(0x9389c);
    w.front_flag = img.s16(0x938ac);
    p.nitro_timer = img.s16(0x937d8);
    p.bump_step = img.s16(0x937ea);
    p.bump_row = img.s16(0x937ec);
    p.knockback_mag = img.s16(0x938f8);
    p.knockback_dir = img.s16(0x93910);
    p.airborne = img.s16(0x937e0) != 0;
    p.jump_bounces = img.s16(0x937f0);
    p.vz = img.s16(0x937ee);
    p.jump_phase = img.s16(0x937f2);
    p.spin_frames = img.s16(0x9380a);
    p.spin_dir = img.s16(0x937fc);

    for (int slot = 0; slot < kObjSlots; ++slot) {
        GameObject o;
        ObjReader r{img.object(slot)};
        const uint32_t ptr = r.u32(0x6c);
        o.tag_cell = ptr == 0 ? -1 : cell_from_ptr(base, ptr, lv);
        const int cell_tag = o.tag_cell >= 0 ? lv.map.cells[static_cast<size_t>(o.tag_cell)].tag() : 0;
        const uint32_t t = r.u32(0x00);
        think_from_index(t == 0xffffffffu ? -1 : static_cast<int>(t), slot, cell_tag, o);  // (parse checked the range)
        o.cls = r.s16(0x24);  // first: it decides the ped meanings
        read_object(r, o);
        s.objects.obj(slot) = o;
    }

    g.cash = img.s16(0x93926);
    g.fare_value = img.s16(0x938e8);
    g.fare_dest_cell = cell_from_ptr(base, img.u32(0x934f8), lv);
    g.fare_waiting = img.s16(0x934fc) != 0;
    g.fare_elapsed = img.s16(0x934fe);
    g.fare_limit = img.s16(0x93500);
    g.fare_dest_gx = img.s32(0x9350c);
    g.fare_dest_gy = img.s32(0x93510);
    g.target_label = img.s16(0x87156);
    g.target_kind = img.s16(0x937c0);
    for (uint32_t i = 0; i < 64; ++i) g.missil.mp[i] = static_cast<int16_t>(img.s16(0x93140 + 2 * i));
    g.missil.count = 64;
    g.missil.final_field = g.fares_field;
    g.ticker.pos = img.s16(0x937a6);
    g.ticker.id = img.s16(0x937aa);
    g.ticker.count = img.s16(0x937a2);
    g.gang_target = img.s16(0x870b0);
    p.water_state = img.s16(0x88a6c);
    g.pickup_ping = img.s16(0x937ae) != 0;
    g.boss_max_hp = img.s16(0xa91ce);
    g.mission_speed = img.s16(0xa91d2);
    g.look.head = img.s16(kLookHead);
    g.look.face = img.s16(kLookFace);
    g.look.hair = img.s16(kLookHair);
    g.look.extra = img.s16(kLookExtra);
    g.look.hat = img.s16(kLookHat);
    g.look.top = img.s16(kLookTop);
    g.look.body = img.s16(kLookBody);
    const int nr = std::clamp(img.s16(0x937a8), 0, 30);
    g.rubble.clear();
    for (int i = 0; i < nr; ++i) {
        const uint32_t a = 0x8ed50 + 8 * static_cast<uint32_t>(i);
        g.rubble.push_back({img.s16(a), img.s16(a + 2), img.s16(a + 4), img.s16(a + 6)});
    }
    g.rubble_pending = false;
    g.passenger_sprite_idx = img.s16(0x864e0);
    g.fares_until_mission = img.s16(0x937ac);
    g.clock_min = img.s16(0x938fa);
    g.clock_sec = img.s16(0x938f4);
    g.package_tossed = img.s16(0x8e9c8) != 0;
    p.hazard_ctr = img.s16(0x88c3c);
    p.battery_flash_ctr = img.s16(0x88a68);
    s.player.load_state(p);
}

}  // namespace q::save
