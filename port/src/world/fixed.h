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
