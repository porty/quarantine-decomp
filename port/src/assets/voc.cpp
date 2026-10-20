#include "assets/voc.h"

#include <cstring>

#include "assets/byte_reader.h"

namespace q {

Sample decode_voc(std::span<const uint8_t> file) {
    static const char kMagic[] = "Creative Voice File\x1a";
    if (file.size() < 26 || std::memcmp(file.data(), kMagic, 20) != 0) throw ParseError("VOC: bad signature");
    ByteReader r(file);
    r.seek(20);
    r.seek(r.u16());  // header size
    Sample s;
    while (!r.eof()) {
        uint8_t type = r.u8();
        if (type == 0) break;
        uint32_t size = r.u8() | (r.u8() << 8) | (static_cast<uint32_t>(r.u8()) << 16);
        size_t end = r.pos() + size;
        if (end > r.size()) end = r.size();
        if (type == 1) {
            int tc = r.u8();
            int codec = r.u8();
            if (codec != 0) throw ParseError("VOC: compressed data not supported");
            if (!s.rate) s.rate = 1000000 / (256 - tc);
            auto d = r.bytes(end - r.pos());
            s.pcm.insert(s.pcm.end(), d.begin(), d.end());
        } else if (type == 2) {
            auto d = r.bytes(end - r.pos());
            s.pcm.insert(s.pcm.end(), d.begin(), d.end());
        } else if (type == 9) {
            uint32_t rate = r.u32();
            int bits = r.u8(), channels = r.u8();
            r.skip(6);
            if (bits != 8 || channels != 1) throw ParseError("VOC: only 8-bit mono supported");
            if (!s.rate) s.rate = static_cast<int>(rate);
            auto d = r.bytes(end - r.pos());
            s.pcm.insert(s.pcm.end(), d.begin(), d.end());
        }
        r.seek(end);
    }
    if (!s.rate) throw ParseError("VOC: no sound data");
    return s;
}

}  // namespace q
