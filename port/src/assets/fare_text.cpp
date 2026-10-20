#include "assets/fare_text.h"

#include <algorithm>
#include <cstdlib>

namespace q {
namespace {

constexpr uint8_t kSlash = 0x7a;  // '/' ^ 0x55
constexpr uint8_t kQuote = 0x77;  // '"' ^ 0x55

// atoi on a NUL-terminated window of the buffer.
int atoi_at(const std::array<char, 401>& buf, size_t i) {
    return i < buf.size() ? std::atoi(buf.data() + i) : 0;
}

}  // namespace

FareStrings load_fare_strings(std::span<const uint8_t> f, int k) {
    FareStrings out;
    size_t p = 0;
    // Skip k '/' bytes (a missing one ends the load with nothing read).
    for (int n = 0; n < k; ++n) {
        while (p < f.size() && f[p] != kSlash) ++p;
        if (p >= f.size()) return out;
        ++p;
    }
    // The first quote after the marker, then six strings separated by
    // whatever lies between a closing quote and the next opening one.
    while (p < f.size() && f[p] != kQuote) ++p;
    if (p >= f.size()) return out;
    ++p;
    for (int i = 0; i < 6; ++i) {
        std::string s;
        while (p < f.size() && f[p] != kQuote) s.push_back(static_cast<char>(f[p++] ^ 0x55));
        if (p >= f.size()) return out;  // EOF inside a string: the original returns here
        ++p;
        out.s[static_cast<size_t>(i)] = std::move(s);
        out.found = i + 1;
        if (i == 5) break;
        while (p < f.size() && f[p] != kQuote) ++p;  // to the next opening quote
        if (p >= f.size()) return out;
        ++p;
    }
    return out;
}

int count_fare_records(std::span<const uint8_t> f) {
    return static_cast<int>(std::count(f.begin(), f.end(), kSlash));
}

MissilRecord parse_missil(std::span<const uint8_t> f, int r) {
    MissilRecord m;
    size_t p = 0;
    for (int n = r + 1; n > 0;) {
        if (p >= f.size()) return m;
        if (f[p++] == ':') --n;
    }
    std::array<char, 401> buf{};  // 400 bytes plus a terminator for atoi
    const size_t len = std::min<size_t>(400, f.size() - p);
    std::copy_n(f.begin() + static_cast<std::ptrdiff_t>(p), len, buf.begin());
    // A missing ':' at the end of the data acts as one (see the header).
    if (len < 400) buf[len] = ':';
    size_t i = 1;
    while (i <= 400 && buf[i - 1] != ',') ++i;
    if (i > 400) return m;
    m.final_field = atoi_at(buf, i);
    size_t j = i + 1;
    for (;;) {
        while (j <= 400 && buf[j - 1] != ',' && buf[j - 1] != ':') ++j;
        if (j > 400 || buf[j - 1] == ':') break;
        const int v = atoi_at(buf, j);
        ++j;
        if (m.count < 64) m.mp[static_cast<size_t>(m.count)] = static_cast<int16_t>(v);
        ++m.count;
    }
    m.count = std::min(m.count, 64);
    return m;
}

int count_missil_records(std::span<const uint8_t> f) {
    return static_cast<int>(std::count(f.begin(), f.end(), ':'));
}

std::vector<BayRecord> parse_bay_dat(std::span<const uint8_t> f) {
    std::vector<BayRecord> out;
    auto s16 = [&](size_t o) { return static_cast<int>(static_cast<int16_t>(f[o] | (f[o + 1] << 8))); };
    auto s32 = [&](size_t o) {
        return static_cast<int>(static_cast<uint32_t>(f[o]) | (static_cast<uint32_t>(f[o + 1]) << 8) |
                                (static_cast<uint32_t>(f[o + 2]) << 16) | (static_cast<uint32_t>(f[o + 3]) << 24));
    };
    for (size_t o = 0; o + 40 <= f.size() && out.size() < 400; o += 40)
        out.push_back({s16(o), s16(o + 2), s32(o + 4), s32(o + 8), s16(o + 0x24)});
    return out;
}

}  // namespace q
