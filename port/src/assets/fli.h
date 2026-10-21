#pragma once
// Autodesk FLI animations (INTRO, TITLE, END). The game's player (0x4b598)
// handles chunk types 11 COLOR, 12 LC, 13 BLACK, 15 BRUN and 16 COPY; the
// final "ring" frame is not played. The header speed is in 1/70 s jiffies,
// but the game paces frames in 19 Hz ticks: max(1, speed*18/60) ticks per
// frame (notes/frontend_spec.md §0.6), i.e. 19 fps for every shipped file.

#include <cstdint>
#include <span>
#include <vector>

#include "core/image.h"
#include "core/palette.h"

namespace q {

class FliDecoder {
public:
    explicit FliDecoder(std::vector<uint8_t> file);

    int frame_count() const { return frames_; }
    double seconds_per_frame() const { return speed_ / 70.0; }  // the header's rate (not the game's)
    int speed() const { return speed_; }
    // Ticks of the 19 Hz timer per frame, as fli_play_frames* 0x4b5a0 waits.
    int ticks_per_frame() const { return speed_ * 18 / 60 > 1 ? speed_ * 18 / 60 : 1; }
    int current() const { return current_; }

    // Decodes the next frame into image/palette (persistent between calls).
    // Returns false after the last frame; rewind() restarts.
    bool next(Indexed8& image, Palette& palette);
    void rewind();

private:
    void decode_chunk(uint16_t type, std::span<const uint8_t> d, Indexed8& image, Palette& palette);

    std::vector<uint8_t> file_;
    int frames_ = 0, speed_ = 5, width_ = 320, height_ = 200;
    size_t first_frame_ = 128, pos_ = 128;
    int current_ = 0;
};

}  // namespace q
