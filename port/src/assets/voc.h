#pragma once
// Creative Voice (.VOC) files. Every game file is one 8-bit unsigned mono
// block (type 1); continuation (2) and new-format (9, 8-bit mono) blocks are
// also accepted.

#include <cstdint>
#include <span>
#include <vector>

namespace q {

struct Sample {
    int rate = 0;                // Hz
    std::vector<uint8_t> pcm;    // unsigned 8-bit mono
};

Sample decode_voc(std::span<const uint8_t> file);

}  // namespace q
