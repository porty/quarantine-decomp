#include "core/fade.h"

namespace q {

void PaletteFade::start_in(const Palette& target) {
    target_ = target;
    cur_.vga.fill(0);
}

void PaletteFade::start_out(const Palette& from) {
    cur_ = from;
    target_.vga.fill(0);
}

bool PaletteFade::step() {
    bool changed = false;
    for (size_t i = 0; i < cur_.vga.size(); ++i) {
        int c = cur_.vga[i];
        const int t = target_.vga[i];
        if (t > c) {  // pal_fade_in: d = target - cur
            c += t - c < kStep ? 1 : kStep;
            changed = true;
        } else if (t < c) {  // pal_fade_out: toward 0 (target is black)
            c -= c >= kStep ? kStep : 1;
            if (c < t) c = t;
            changed = true;
        }
        cur_.vga[i] = static_cast<uint8_t>(c);
    }
    return changed;
}

void FadeRunner::start_in(const Palette& target) {
    fade_.start_in(target);
    shown_.vga.fill(0);
    begin();
}

void FadeRunner::start_out(const Palette& from) {
    fade_.start_out(from);
    shown_ = from;
    begin();
}

void FadeRunner::begin() {
    active_ = fade_.step();
    wait_ = 2;
}

bool FadeRunner::retrace() {
    if (!active_) return false;
    if (--wait_ > 0) return true;
    shown_ = fade_.current();  // the DAC write after the second retrace
    active_ = fade_.step();
    wait_ = 2;
    return active_;
}

}  // namespace q
