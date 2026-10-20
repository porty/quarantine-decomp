#include "assets/exe_image.h"

#include <algorithm>

namespace q {
namespace {

uint32_t u32(std::span<const uint8_t> b, size_t o) {
    if (o + 4 > b.size()) return 0;
    return static_cast<uint32_t>(b[o]) | (static_cast<uint32_t>(b[o + 1]) << 8) |
           (static_cast<uint32_t>(b[o + 2]) << 16) | (static_cast<uint32_t>(b[o + 3]) << 24);
}

}  // namespace

// The same walk as tools/le_extract.py: MZ stub -> LE header at [0x3c],
// object table, object page table (LE: 4-byte entries, page number in the
// high three bytes, big-endian), data pages.
std::optional<ExeImage> ExeImage::parse(std::span<const uint8_t> exe) {
    if (exe.size() < 0x40 || exe[0] != 'M' || exe[1] != 'Z') return std::nullopt;
    const size_t le = u32(exe, 0x3c);
    if (le + 0xb0 > exe.size() || exe[le] != 'L' || exe[le + 1] != 'E') return std::nullopt;
    const uint32_t num_pages = u32(exe, le + 0x14), page_size = u32(exe, le + 0x28);
    const uint32_t last_page = u32(exe, le + 0x2c), obj_off = u32(exe, le + 0x40);
    const uint32_t num_objs = u32(exe, le + 0x44), page_table = u32(exe, le + 0x48);
    const uint32_t data_pages = u32(exe, le + 0x80);
    if (page_size == 0 || num_objs == 0 || num_objs > 16) return std::nullopt;
    ExeImage img;
    for (uint32_t i = 0; i < num_objs; ++i) {
        const size_t o = le + obj_off + i * 24;
        Object ob;
        ob.size = u32(exe, o);
        ob.base = u32(exe, o + 4);
        const uint32_t first = u32(exe, o + 12), count = u32(exe, o + 16);
        ob.mem.assign(ob.size, 0);
        for (uint32_t k = 0; k < count; ++k) {
            const uint32_t pnum = first + k;  // 1-based
            if (pnum == 0 || pnum > num_pages) return std::nullopt;
            const size_t e = le + page_table + (pnum - 1) * 4;
            if (e + 3 > exe.size()) return std::nullopt;
            const uint32_t page = (static_cast<uint32_t>(exe[e]) << 16) | (static_cast<uint32_t>(exe[e + 1]) << 8) | exe[e + 2];
            if (page == 0) continue;
            const size_t src = data_pages + static_cast<size_t>(page - 1) * page_size;
            const size_t len = pnum == num_pages ? last_page : page_size;
            const size_t dst = static_cast<size_t>(k) * page_size;
            for (size_t b = 0; b < len && src + b < exe.size() && dst + b < ob.mem.size(); ++b) ob.mem[dst + b] = exe[src + b];
        }
        img.objects_.push_back(std::move(ob));
    }
    return img;
}

uint8_t ExeImage::byte(uint32_t a) const {
    for (const Object& o : objects_)
        if (a >= o.base && a - o.base < o.mem.size()) return o.mem[a - o.base];
    return 0;
}

std::string ExeImage::cstr(uint32_t a, size_t max_len) const {
    std::string s;
    for (size_t i = 0; i < max_len; ++i) {
        const uint8_t c = byte(a + static_cast<uint32_t>(i));
        if (c == 0) break;
        s.push_back(static_cast<char>(c));
    }
    return s;
}

}  // namespace q
