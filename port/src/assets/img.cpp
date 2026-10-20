#include "assets/img.h"

#include <array>
#include <vector>

#include "assets/byte_reader.h"

namespace q {
namespace {

constexpr int kMaxLzwBits = 12;
constexpr int kTableSize = 1 << kMaxLzwBits;

// Concatenates GIF data sub-blocks (len byte + len bytes, terminated by 0).
std::vector<uint8_t> read_sub_blocks(ByteReader& r) {
    std::vector<uint8_t> out;
    while (!r.eof()) {
        uint8_t len = r.u8();
        if (len == 0) break;
        auto b = r.bytes(std::min<size_t>(len, r.remaining()));
        out.insert(out.end(), b.begin(), b.end());
    }
    return out;
}

// GIF LZW as in rdgif.c LZWReadByte: no "early change", 12-bit cap, the first
// code after a clear is emitted literally, EOI or running out of data yields 0s.
class LzwDecoder {
public:
    LzwDecoder(std::span<const uint8_t> data, int min_code_size)
        : data_(data), input_code_size_(min_code_size),
          clear_(1 << min_code_size), eoi_(clear_ + 1) {
        reset();
    }

    uint8_t next() {
        if (sp_ > 0) return stack_[--sp_];
        if (done_) return 0;

        int code;
        if (first_time_) {
            first_time_ = false;
            code = clear_;
        } else {
            code = get_code();
        }
        if (code == clear_) {
            reset();
            do { code = get_code(); } while (code == clear_);
            if (code == eoi_) { done_ = true; return 0; }
            if (code > clear_) code = 0;  // corrupt data; rdgif substitutes 0
            first_ = old_ = code;
            return static_cast<uint8_t>(code);
        }
        if (code == eoi_) { done_ = true; return 0; }

        int in = code;
        if (code >= next_code_) {  // KwKwK case
            if (code > next_code_) in = code = 0;
            stack_[sp_++] = static_cast<uint8_t>(first_);
            code = old_;
        }
        while (code >= clear_) {
            stack_[sp_++] = suffix_[code];
            code = prefix_[code];
        }
        first_ = code;
        if (next_code_ < kTableSize) {
            prefix_[next_code_] = static_cast<uint16_t>(old_);
            suffix_[next_code_] = static_cast<uint8_t>(first_);
            ++next_code_;
            if (next_code_ >= limit_ && code_size_ < kMaxLzwBits) {
                ++code_size_;
                limit_ <<= 1;
            }
        }
        old_ = in;
        return static_cast<uint8_t>(first_);
    }

private:
    void reset() {
        code_size_ = input_code_size_ + 1;
        limit_ = clear_ << 1;
        next_code_ = clear_ + 2;
        sp_ = 0;
    }

    int get_code() {
        if (bitpos_ + static_cast<size_t>(code_size_) > data_.size() * 8) {
            return eoi_;  // "Ran out of GIF bits"
        }
        int v = 0;
        for (int i = 0; i < code_size_; ++i, ++bitpos_) {
            if (data_[bitpos_ >> 3] & (1u << (bitpos_ & 7))) v |= 1 << i;
        }
        return v;
    }

    std::span<const uint8_t> data_;
    size_t bitpos_ = 0;
    int input_code_size_;
    int clear_, eoi_;
    int code_size_ = 0, limit_ = 0, next_code_ = 0;
    int first_ = 0, old_ = 0;
    bool first_time_ = true, done_ = false;
    std::array<uint16_t, kTableSize> prefix_{};
    std::array<uint8_t, kTableSize> suffix_{};
    std::array<uint8_t, kTableSize> stack_{};
    int sp_ = 0;
};

}  // namespace

ImgFile decode_img(std::span<const uint8_t> file) {
    ByteReader r(file);
    ImgFile out;

    r.skip(6);  // "IMAGEX" (game does not check it)
    r.skip(4);  // logical screen width/height, ignored
    uint8_t flags = r.u8();
    r.skip(2);  // background colour, aspect
    if (flags & 0x80) {
        size_t n = size_t{2} << (flags & 7);
        auto pal = r.bytes(n * 3);
        std::array<uint8_t, 768> full{};
        std::copy(pal.begin(), pal.begin() + static_cast<long>(std::min<size_t>(n * 3, 768)), full.begin());
        out.palette = Palette::from_rgb8(full);
    }

    for (;;) {
        uint8_t sep = r.u8();
        if (sep == 0x3B) throw ParseError("IMG: trailer before image data");
        if (sep == 0x21) {  // extension: label + sub-blocks, skipped
            r.skip(1);
            read_sub_blocks(r);
            continue;
        }
        if (sep != 0x2C) continue;  // game skips stray bytes

        r.skip(4);  // left/top, ignored by the game
        int width = r.u16();
        int height = r.u16();
        uint8_t iflags = r.u8();
        if (iflags & 0x80) {  // local colour table replaces the palette
            size_t n = size_t{2} << (iflags & 7);
            auto pal = r.bytes(n * 3);
            std::array<uint8_t, 768> full{};
            std::copy(pal.begin(), pal.begin() + static_cast<long>(std::min<size_t>(n * 3, 768)), full.begin());
            out.palette = Palette::from_rgb8(full);
        }
        if (iflags & 0x40) throw ParseError("IMG: interlaced images are not used by the game");
        int min_code = r.u8();
        if (min_code < 2 || min_code > 11) throw ParseError("IMG: bad LZW code size");

        std::vector<uint8_t> lzw = read_sub_blocks(r);
        LzwDecoder dec(lzw, min_code);
        for (int y = 0; y < height; ++y) {
            for (int k = width; k >= 1; --k) {  // k = pixels left in this row
                uint8_t p = dec.next();
                if (y < kScreenH && k <= kScreenW) out.pixels.at(kScreenW - k, y) = p;
            }
        }
        return out;
    }
}

}  // namespace q
