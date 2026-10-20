#include <string>

#include "assets/lzss.h"
#include "test.h"

static std::string as_string(const std::vector<uint8_t>& v) { return {v.begin(), v.end()}; }

TEST("LZSS literals only") {
    const uint8_t src[] = {0x00, 'A', 'B', 'C'};
    CHECK(as_string(q::lzss_decompress(src)) == "ABC");
}

TEST("LZSS overlapping back-reference repeats a run") {
    // flag 0b0100'0000: literal 'A', then ref dist=1 len=3
    const uint8_t src[] = {0x40, 'A', 0x01, 0x00};
    CHECK(as_string(q::lzss_decompress(src)) == "AAAA");
}

TEST("LZSS length comes from the top 5 bits of the second byte") {
    // literals "XY", then ref dist=2 len=(2<<3>>3)+3=5
    const uint8_t src[] = {0x20, 'X', 'Y', 0x02, 2 << 3};
    CHECK(as_string(q::lzss_decompress(src)) == "XYXYXYX");
}

TEST("LZSS rejects references before the start") {
    const uint8_t src[] = {0x80, 0x05, 0x00};
    CHECK_THROWS(q::lzss_decompress(src));
}
