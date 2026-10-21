#pragma once
// .KPG bay door animations (play_kpg 0x24f3c, notes/images.md §3): a u16
// (unused, 1), a u16 frame count (33), then count-1 records of {u16 length,
// LZSS-compressed Mode-X delta stream}. A delta stream is a list of s16
// words over the 16000 plane addresses (a = y*80 + x/4): w >= 0 skips w
// addresses, w < 0 is followed by -w bytes for each of the four planes.
//
// The game copies the base image to all three VGA pages and applies each
// delta to the current back page before flipping, so delta k changes the
// frame shown three steps earlier, not the previous one (triple buffering).

#include <cstdint>
#include <span>
#include <vector>

#include "core/image.h"

namespace q {

struct KpgFile {
    int word0 = 0;    // read, never used (1)
    int nframes = 0;  // 33: the base image and nframes-1 deltas
    std::vector<std::vector<uint8_t>> deltas;  // decompressed streams
};

KpgFile parse_kpg(std::span<const uint8_t> file);

// Applies one decompressed delta stream to a 320x200 screen.
void apply_kpg_delta(Indexed8& screen, std::span<const uint8_t> stream);

// The frames the player sees: [0] the base image, then one per delta,
// played on a ring of `pages` buffers (3 like the game).
std::vector<Indexed8> decode_kpg(const Indexed8& base, std::span<const uint8_t> file, int pages = 3);

// play_kpg's timing at the speed every caller passes (15): 60/speed = 4
// retraces after the base image, after each delta and after the last one.
constexpr int kKpgRetracesPerFrame = 4;

}  // namespace q
