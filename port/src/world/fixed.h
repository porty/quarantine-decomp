#pragma once
// The game's angle and trig conventions (notes/renderer_spec.md §1).
// Angles are in 1/16 degree (0x1680 = 360°); sin/cos are 1.11 fixed point.
// Heading 0 faces +y, 0x5a0 (90°) faces +x.

#include <array>
#include <cmath>
#include <cstdint>

namespace q {

constexpr int kAngleFull = 0x1680;
constexpr int kAngleQuarter = 0x5A0;
constexpr int kTrigOne = 0x800;

// Quarter-wave sine table as stored at 0x871a8: trunc(sin(i/16 deg) * 2048).
inline const std::array<int16_t, kAngleQuarter + 1>& sine_table() {
    static const auto table = [] {
        std::array<int16_t, kAngleQuarter + 1> t{};
        for (int i = 0; i <= kAngleQuarter; ++i)
            t[static_cast<size_t>(i)] = static_cast<int16_t>(
                std::sin(i / 16.0 * 3.14159265358979323846 / 180.0) * kTrigOne + 1e-9);
        return t;
    }();
    return table;
}

// a*b + c*d in 32-bit wrapping arithmetic, like the original's imul/add. BSP
// side tests need it: a degenerate wall node carries INT_MIN normals.
inline int32_t dot32(int32_t a, int32_t b, int32_t c, int32_t d) {
    uint32_t r = static_cast<uint32_t>(a) * static_cast<uint32_t>(b) + static_cast<uint32_t>(c) * static_cast<uint32_t>(d);
    return static_cast<int32_t>(r);
}

inline int wrap_angle(int a) {
    a %= kAngleFull;
    return a < 0 ? a + kAngleFull : a;
}

// sincos16 (0x30ae4)
struct SinCos {
    int s, c;
};
inline SinCos sincos16(int angle) {
    const auto& t = sine_table();
    int a = wrap_angle(angle);
    int quadrant = a / kAngleQuarter, r = a % kAngleQuarter;
    int s_ = t[static_cast<size_t>(r)], c_ = t[static_cast<size_t>(kAngleQuarter - r)];
    switch (quadrant) {
        case 0: return {s_, c_};
        case 1: return {c_, -s_};
        case 2: return {-s_, -c_};
        default: return {-c_, s_};
    }
}

}  // namespace q

namespace q {

// atan2_deg 0x30980: whole degrees 0..359 of the vector (b, a) measured from
// the +a axis towards the +b axis, from a truncated arctangent table (0x88868,
// trunc(atan(i/256)) degrees). Inputs are s16. atan2_deg(dy, dx) is the
// compass bearing of (dx, dy) (0 = +y, 90 = +x); atan2_deg(dx, dy) is the
// math angle (0 = +x, 90 = +y).
inline int atan2_deg(int a_in, int b_in) {
    static const auto table = [] {
        std::array<int8_t, 256> t{};
        for (int i = 0; i < 256; ++i)
            t[static_cast<size_t>(i)] = static_cast<int8_t>(std::atan(i / 256.0) * 180.0 / 3.14159265358979323846);
        return t;
    }();
    const int a = static_cast<int16_t>(a_in), b = static_cast<int16_t>(b_in);
    if (a == 0 && b == 0) return 0;
    const int aa = a < 0 ? -a : a, ab = b < 0 ? -b : b;
    if (aa < ab) {
        int t = table[static_cast<size_t>((aa << 8) / ab)];
        if (a < 0 && b >= 0) return t + 90;
        if (a < 0 && b < 0) return 270 - t;
        if (b >= 0) return 90 - t;
        return t + 270;
    }
    if (aa == ab) {
        if (a > 0 && b > 0) return 45;
        if (a < 0 && b > 0) return 135;
        if (a < 0 && b < 0) return 225;
        return 315;
    }
    int t = table[static_cast<size_t>((ab << 8) / aa)];
    if (a < 0 && b >= 0) return 180 - t;
    if (a < 0 && b < 0) return t + 180;
    if (a > 0 && b < 0 && t != 0) return 360 - t;
    return t;
}

// heading_quantize4 0x25cd0 (1/16 degree in and out): the nearest of the four
// axis headings, with the original's inclusive, ordered bounds.
inline int heading_quantize4(int a16) {
    if (a16 >= 0x870 && a16 <= 0xD70) return 0xB40;
    if (a16 >= 0x2D0 && a16 <= 0x870) return 0x5A0;
    if (a16 >= 0xD70 && a16 <= 0x13B0) return 0x10E0;
    return 0;
}

}  // namespace q
