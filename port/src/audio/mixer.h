#pragma once
// Software mixer (no SDL): voices play Samples at their own rate times a
// pitch factor, mixed to signed 16-bit mono at the output rate. The platform
// layer pulls frames with mix().

#include <array>
#include <cstdint>

#include "assets/voc.h"

namespace q {

class Mixer {
public:
    explicit Mixer(int out_rate) : out_rate_(out_rate) {}

    // Starts a voice; returns its handle (or -1 if all voices are busy).
    int play(const Sample* s, double pitch = 1.0, float volume = 0.5f, bool loop = false);
    void set_pitch(int voice, double pitch);
    void stop(int voice);
    bool playing(int voice) const;

    void mix(int16_t* out, int frames);
    int out_rate() const { return out_rate_; }

private:
    struct Voice {
        const Sample* sample = nullptr;
        double pos = 0, pitch = 1;
        float volume = 0;
        bool loop = false;
        uint32_t serial = 0;
    };
    static constexpr int kVoices = 16;
    std::array<Voice, kVoices> voices_{};
    uint32_t next_serial_ = 1;
    int out_rate_;
};

}  // namespace q
