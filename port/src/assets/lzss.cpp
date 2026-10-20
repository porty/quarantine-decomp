#include "assets/lzss.h"

#include <algorithm>

#include "assets/byte_reader.h"

namespace q {

std::vector<uint8_t> lzss_decompress(std::span<const uint8_t> src) {
    std::vector<uint8_t> out;
    size_t i = 0;
    while (i < src.size()) {
        uint8_t flags = src[i++];
        for (int bit = 7; bit >= 0 && i < src.size(); --bit) {
            if (flags & (1 << bit)) {
                if (i + 2 > src.size()) throw ParseError("LZSS: truncated back-reference");
                unsigned b0 = src[i], b1 = src[i + 1];
                i += 2;
                size_t dist = (((b0 | ((b1 & 7u) << 8)) - 1u) & 0x7FFu) + 1u;
                size_t len = (b1 >> 3) + 3u;
                if (dist > out.size()) throw ParseError("LZSS: back-reference before start");
                size_t from = out.size() - dist;
                for (size_t k = 0; k < len; ++k) out.push_back(out[from + k]);  // overlap allowed
            } else {
                out.push_back(src[i++]);
            }
        }
    }
    return out;
}

ZzzFile decode_zzz(std::span<const uint8_t> file) {
    ByteReader r(file);
    ZzzFile out;
    out.palette = Palette::from_vga6(r.bytes(768));
    // The game freads at most 8000 compressed bytes.
    auto packed = r.bytes(std::min<size_t>(r.remaining(), 0x1F40));
    std::vector<uint8_t> px = lzss_decompress(packed);
    std::copy_n(px.begin(), std::min(px.size(), out.pixels.px.size()), out.pixels.px.begin());
    return out;
}

}  // namespace q
