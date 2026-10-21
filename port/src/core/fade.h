#pragma once
// Palette fades exactly as pal_fade_in 0x35204 / pal_fade_out 0x35320
// (notes/frontend_spec.md §0.3): every component moves by 9 while it is at
// least 9 away, then by 1 ("fast then creeping"). One step costs two
// retraces: the step is computed, then the DAC is written after two vertical
// retraces (one per half of the palette).

#include "core/palette.h"

namespace q {

class PaletteFade {
public:
    static constexpr int kStep = 9;  // word 0x88c56, never written

    // Fade in: from black toward target.
    void start_in(const Palette& target);
    // Fade out: from `from` toward black.
    void start_out(const Palette& from);
    // One step; false if nothing changed (the fade is complete).
    bool step();
    const Palette& current() const { return cur_; }

private:
    Palette cur_, target_;
};

// Runs a PaletteFade on retraces with the original's timing: the first step
// is computed at once and shown two retraces later, and so on; the fade ends
// at the first step that changes nothing (no retraces spent on it).
class FadeRunner {
public:
    void start_in(const Palette& target);
    void start_out(const Palette& from);
    // One retrace. Returns true while the fade is still running.
    bool retrace();
    bool active() const { return active_; }
    // What the DAC shows.
    const Palette& shown() const { return shown_; }

private:
    void begin();
    PaletteFade fade_;
    Palette shown_;
    bool active_ = false;
    int wait_ = 0;
};

}  // namespace q
