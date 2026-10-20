#include "assets/fli.h"

#include <algorithm>

#include "assets/byte_reader.h"

namespace q {

FliDecoder::FliDecoder(std::vector<uint8_t> file) : file_(std::move(file)) {
    ByteReader r(file_);
    r.skip(4);
    if (r.u16() != 0xAF11) throw ParseError("FLI: bad magic");
    frames_ = r.u16();
    width_ = r.u16();
    height_ = r.u16();
    r.skip(4);  // depth, flags
    speed_ = std::max<int>(1, r.u16());
    if (width_ != kScreenW || height_ != kScreenH) throw ParseError("FLI: only 320x200 supported");
}

void FliDecoder::rewind() {
    pos_ = first_frame_;
    current_ = 0;
}

bool FliDecoder::next(Indexed8& image, Palette& palette) {
    if (current_ >= frames_ || pos_ + 16 > file_.size()) return false;
    if (image.w != kScreenW || image.h != kScreenH) image = Indexed8(kScreenW, kScreenH);
    ByteReader r(file_);
    r.seek(pos_);
    uint32_t size = r.u32();
    uint16_t magic = r.u16();
    uint16_t chunks = r.u16();
    r.skip(8);
    if (magic == 0xF1FA) {
        for (int c = 0; c < chunks; ++c) {
            size_t cstart = r.pos();
            uint32_t csize = r.u32();
            uint16_t type = r.u16();
            if (csize < 6 || cstart + csize > file_.size()) break;
            decode_chunk(type, std::span<const uint8_t>(file_).subspan(cstart + 6, csize - 6), image, palette);
            r.seek(cstart + csize);
        }
    }
    pos_ += size;
    ++current_;
    return true;
}

void FliDecoder::decode_chunk(uint16_t type, std::span<const uint8_t> d, Indexed8& image, Palette& palette) {
    ByteReader r(d);
    switch (type) {
        case 11: {  // COLOR: 6-bit palette packets
            int packets = r.u16(), idx = 0;
            for (int p = 0; p < packets; ++p) {
                idx += r.u8();
                int count = r.u8();
                if (count == 0) count = 256;
                for (int i = 0; i < count && idx < 256; ++i, ++idx)
                    for (int k = 0; k < 3; ++k) palette.vga[static_cast<size_t>(idx) * 3 + static_cast<size_t>(k)] = r.u8() & 0x3F;
            }
            break;
        }
        case 12: {  // LC: line-compressed delta
            int y = r.u16(), lines = r.u16();
            for (int l = 0; l < lines && y < kScreenH; ++l, ++y) {
                int packets = r.u8(), x = 0;
                for (int p = 0; p < packets; ++p) {
                    x += r.u8();
                    int n = static_cast<int8_t>(r.u8());
                    if (n > 0) {
                        for (int i = 0; i < n; ++i, ++x) { uint8_t c = r.u8(); if (x < kScreenW) image.at(x, y) = c; }
                    } else {
                        uint8_t c = r.u8();
                        for (int i = 0; i < -n; ++i, ++x) if (x < kScreenW) image.at(x, y) = c;
                    }
                }
            }
            break;
        }
        case 13:  // BLACK
            image.clear(0);
            break;
        case 15: {  // BRUN: byte-run full frame
            for (int y = 0; y < kScreenH; ++y) {
                r.skip(1);  // packet count (unreliable, ignored)
                int x = 0;
                while (x < kScreenW) {
                    int n = static_cast<int8_t>(r.u8());
                    if (n > 0) {
                        uint8_t c = r.u8();
                        for (int i = 0; i < n && x < kScreenW; ++i) image.at(x++, y) = c;
                    } else {
                        for (int i = 0; i < -n && x < kScreenW; ++i) image.at(x++, y) = r.u8();
                    }
                }
            }
            break;
        }
        case 16: {  // COPY
            auto px = r.bytes(std::min<size_t>(d.size(), image.px.size()));
            std::copy(px.begin(), px.end(), image.px.begin());
            break;
        }
        default:
            break;  // 14 and others: ignored like the game
    }
}

}  // namespace q
