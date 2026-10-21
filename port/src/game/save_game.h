#pragma once
// Save games: the original's SAVE0..4.GAM format (notes/save_format_spec.md).
//
// A save is the memory image of 104 blocks of SKIPIT.EXE's globals (table
// 0x8afa0) after a 41-byte header: 7003 bytes. The port keeps the last image
// it loaded (or new_game_base()) and overlays its own fields on it, so every
// byte the port does not model goes back to the original unchanged (§4.3).
// Byte compatibility in both directions is the owner's requirement.
//
// No file access and no SDL here: the front end reads and writes the slot
// files (frontend/save_slots.h) and hands the bytes to this module.
//
// Pointers: the object table holds a code pointer per slot (saved as an index
// into the think table 0x8b2e8, §2.2) and the save holds heap pointers into
// the map grid (object +0x6c and the fare destination, §2.4). The grid's heap
// address B depends on the original's run; it is recovered from original
// saves when possible (recover_map_base) and otherwise falls back to
// kDefaultMapBase (fare destination) or 0 (object cells).

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "game/objects.h"

namespace q {
class ExeImage;
class Player;
struct GameState;
struct Level;
}  // namespace q

namespace q::save {

inline constexpr size_t kHeaderSize = 41, kDescLen = 40, kImageSize = 7003;
inline constexpr int kSlots = 5, kObjSlots = 50, kObjSize = 0x7c, kThinkCount = 125, kBlockCount = 104;
inline constexpr int kMaxDescChars = 17;   // text_input_edit(0, 15): the cursor stops at 16 (§5.2)
inline constexpr uint32_t kObjTable = 0x8fc20;
inline constexpr size_t kObjFileOff = 311;  // block 71

// ---------------------------------------------------------------------------
// The map grid's heap address (§2.4).
//
// TODO(save, DOSBox): kDefaultMapBase is NOT KNOWN. Measure it once: in the
// original, take a regular fare (mission type 0) or a PACKAGE job, save, and
// compute B = fare_dest_cell_ptr - 2*(cy*W + cx) with recover_map_base() (or
// tools/savegame.py); then set kDefaultMapBase to it and
// kDefaultMapBaseMeasured to true. Until then a port save's fare destination
// carries a placeholder pointer the original never matches (the passenger
// cannot be dropped off there), and object cell pointers are written as 0.
// quarantine.ini `map_base = 0x...` overrides it at run time.
inline constexpr uint32_t kDefaultMapBase = 0;
inline constexpr bool kDefaultMapBaseMeasured = false;

struct MapBase {
    uint32_t value = kDefaultMapBase;
    bool learned = kDefaultMapBaseMeasured;  // value is the original's real B
};

// ---------------------------------------------------------------------------
// Tables (small numeric tables of SKIPIT.EXE, embedded; tests compare them
// with the player's executable).

struct BlockDef {
    uint32_t addr;      // original linear address
    uint16_t size;      // bytes
    uint16_t file_off;  // offset in SAVEn.GAM
};
const std::array<BlockDef, kBlockCount>& blocks();     // table 0x8afa0, in file order
extern const std::array<uint32_t, kThinkCount> kThinks;  // table 0x8b2e8: think function addresses
bool block_table_matches(const ExeImage& exe);
bool think_table_matches(const ExeImage& exe);

// ---------------------------------------------------------------------------
// The 7003-byte image, addressed by original address. Accessors throw
// std::out_of_range when [addr, addr+width) is not inside one block. Word
// 0x93508 lies in blocks 36 and 75: writes go to both, reads come from block
// 75 (the original reads it last).

class SaveImage {
public:
    std::array<uint8_t, kImageSize> bytes{};

    bool valid() const { return bytes[0] == '1'; }
    // The 40 description bytes as read_save_descriptions shows them: every
    // byte outside 0x20..0x5a becomes a space.
    std::string description() const;
    // text_input_edit's rules: upper case, only A-Z 0-9 and space, at most 17
    // characters, padded with spaces to 39, then a 0 byte (§5.2).
    void set_description(std::string_view text);

    int s8(uint32_t a) const;
    int u8(uint32_t a) const;
    int s16(uint32_t a) const;
    int u16(uint32_t a) const;
    int32_t s32(uint32_t a) const;
    uint32_t u32(uint32_t a) const;
    // Narrowing writes wrap like the original's (static_cast to the width).
    void put8(uint32_t a, int v);
    void put16(uint32_t a, int v);
    void put32(uint32_t a, int64_t v);

    std::span<uint8_t, kObjSize> object(int slot);
    std::span<const uint8_t, kObjSize> object(int slot) const;
    // The think dword of a slot: 0xffffffff free, else an index.
    uint32_t think_dword(int slot) const;

private:
    size_t read_off(uint32_t a, int width) const;
};

// The encoded description bytes (file bytes 1..40) of set_description.
std::array<uint8_t, kDescLen> encode_description(std::string_view text);

enum class SlotState { Missing, Empty, Valid, Corrupt };
// Missing: no file; Empty: an empty file or first byte '0' (the shipped
// placeholders); Valid: '1', at least 7003 bytes, zone 0..4, every think -1 or
// 0..124; Corrupt: anything else (§4.6).
SlotState classify(std::optional<std::span<const uint8_t>> file);
// The description shown for a slot file (Valid and Empty slots), as the
// original maps it; empty for Missing and Corrupt.
std::string slot_description(std::span<const uint8_t> file);
std::optional<SaveImage> parse(std::span<const uint8_t> file);  // Valid files only
std::vector<uint8_t> serialise(const SaveImage& img);           // exactly 7003 bytes
std::array<uint8_t, 16> empty_slot_file();                      // "0NO GAME SAVED\r\n"

// ---------------------------------------------------------------------------
// Think table mapping (§2.3)

// The index a port object is saved as; -1 for a free slot (0xffffffff).
int think_index(const GameObject& o, int slot);
// The port's view of a saved index (Opaque with orig_think for the ones it
// does not run). `cell_tag` is the map tag under the record's cell pointer
// (0 if unknown); `slot` selects System and the pool's idle think. Sets
// o.think, o.tag and o.orig_think. Returns false for an index >= 125.
bool think_from_index(int index, int slot, int cell_tag, GameObject& o);
// Index of the map-tag init function (0x85d64[tag].fn), -1 for no function.
int tag_think_index(int tag);
// Whether the record uses the pedestrian meanings of the shared offsets.
bool is_ped_record(const GameObject& o);

// ---------------------------------------------------------------------------
// Session state <-> image

struct Session {
    GameState& game;
    Player& player;
    ObjectSystem& objects;  // the object table, the weapons and the inventory
    Level& level;           // the map (cell pointers, tags, rubble)
};

// The image a new game's saves are based on: all zero (the original zeroes
// BSS, and reset_player_inventory/reset_level_state leave the raw bytes 0).
SaveImage new_game_base();

// port -> image. `base` is the image last loaded into this session (or
// new_game_base()): every raw byte, and every byte of an object slot that has
// not been respawned since that load, comes from it.
SaveImage capture(const Session& s, const SaveImage& base, const MapBase& b, std::string_view description);

// The zone a save restores (0..4), -1 if invalid.
int saved_zone(const SaveImage& img);

// B from the save itself (§2.4): exact from the fare destination when a
// passenger of type 0, 2, 4 or 7 is aboard, otherwise the best-scoring
// candidate of the objects' cell pointers. nullopt when the save holds no
// usable pointer. `level` must be the saved zone's freshly loaded map.
std::optional<uint32_t> recover_map_base(const SaveImage& img, const Level& level);

// image -> port, after the saved zone's level is loaded. Sets every mapped
// field and nothing else (the load-time resets of the original's level_start
// are the caller's, §4.5). Learns B into `b` when the save reveals it.
void apply(const SaveImage& img, Session& s, MapBase& b);

}  // namespace q::save
