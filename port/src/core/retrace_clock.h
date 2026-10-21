#pragma once
// The original's two front-end clocks (notes/frontend_spec.md §0.1): the VGA
// vertical retrace at 70 Hz (fades, wait_frames) and the SOS timer tick at
// 19 Hz (slide shows, FLI pacing, the story scroller). Both are derived from
// the same real time: one unit is 1/1330 s, a retrace every 19 units and a
// tick every 70, so their phase relation is fixed and runs are reproducible.

#include <cstdint>

namespace q {

class RetraceClock {
public:
    static constexpr int kRetraceHz = 70;
    static constexpr int kTickHz = 19;
    static constexpr int kUnitsPerSecond = kRetraceHz * kTickHz;  // 1330

    // Advances by dt seconds and calls on_event(retrace, tick) for every unit
    // at which a retrace and/or a tick happens, in time order.
    template <class F>
    void advance(double dt, F&& on_event) {
        if (dt > 0) acc_ += dt * kUnitsPerSecond;
        while (acc_ >= 1.0 - 1e-9) {
            acc_ -= 1.0;
            ++unit_;
            const bool retrace = unit_ % kTickHz == 0;  // every 19 units = 1/70 s
            const bool tick = unit_ % kRetraceHz == 0;  // every 70 units = 1/19 s
            if (retrace || tick) on_event(retrace, tick);
        }
    }
    // Counting form: how many retraces and ticks dt contains.
    struct Count {
        int retraces = 0, ticks = 0;
    };
    Count advance(double dt) {
        Count c;
        advance(dt, [&](bool r, bool t) { c.retraces += r; c.ticks += t; });
        return c;
    }
    void reset() { acc_ = 0; unit_ = 0; }

private:
    double acc_ = 0;
    int64_t unit_ = 0;
};

}  // namespace q
