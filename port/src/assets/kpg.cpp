#include "assets/kpg.h"

#include "assets/byte_reader.h"
#include "assets/lzss.h"

namespace q {

KpgFile parse_kpg(std::span<const uint8_t> file) {
    ByteReader r(file);
    KpgFile k;
    k.word0 = r.u16();
    k.nframes = r.u16();
    // play_kpg loops f = 0 .. nframes-2.
    for (int f = 0; f + 1 < k.nframes; ++f) {
        const uint16_t len = r.u16();
        k.deltas.push_back(lzss_decompress(r.bytes(len)));
    }
    return k;
}

void apply_kpg_delta(Indexed8& screen, std::span<const uint8_t> stream) {
    constexpr int kPlaneBytes = kScreenW * kScreenH / 4;  // 16000
    if (screen.w != kScreenW || screen.h != kScreenH) throw ParseError("KPG: screen must be 320x200");
    ByteReader r(stream);
    int a = 0;
    while (a < kPlaneBytes) {
        const int w = r.s16();
        if (w >= 0) {
            a += w;
            continue;
        }
        const int n = -w;
        if (a + n > kPlaneBytes) throw ParseError("KPG: run past the end of the screen");
        for (int plane = 0; plane < 4; ++plane) {
            auto bytes = r.bytes(static_cast<size_t>(n));
            // Mode X: address a, plane p is pixel x = 4*(a%80) + p, y = a/80 = linear 4a + p.
            for (int i = 0; i < n; ++i) screen.px[static_cast<size_t>(4 * (a + i) + plane)] = bytes[static_cast<size_t>(i)];
        }
        a += n;
    }
}

std::vector<Indexed8> decode_kpg(const Indexed8& base, std::span<const uint8_t> file, int pages) {
    const KpgFile k = parse_kpg(file);
    std::vector<Indexed8> ring(static_cast<size_t>(std::max(1, pages)), base);
    std::vector<Indexed8> out{base};
    size_t cur = 0;
    for (const auto& d : k.deltas) {
        apply_kpg_delta(ring[cur], d);
        out.push_back(ring[cur]);
        cur = (cur + 1) % ring.size();
    }
    return out;
}

}  // namespace q
