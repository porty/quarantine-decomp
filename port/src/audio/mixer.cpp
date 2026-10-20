#include "audio/mixer.h"

#include <algorithm>
#include <cmath>

namespace q {

// Handles encode slot + serial so a stale handle cannot stop a reused voice.
int Mixer::play(const Sample* s, double pitch, float volume, bool loop) {
    if (!s || s->pcm.empty()) return -1;
    for (int i = 0; i < kVoices; ++i) {
        Voice& v = voices_[static_cast<size_t>(i)];
        if (v.sample) continue;
        v = Voice{s, 0.0, pitch, volume, loop, next_serial_++ & 0xFFFFFF};
        return static_cast<int>(v.serial << 4) | i;
    }
    return -1;
}


void Mixer::set_pitch(int voice, double pitch) {
    if (voice < 0) return;
    Voice& v = voices_[static_cast<size_t>(voice & 15)];
    if (v.sample && v.serial == static_cast<uint32_t>(voice) >> 4) v.pitch = pitch;
}

void Mixer::stop(int voice) {
    if (voice < 0) return;
    Voice& v = voices_[static_cast<size_t>(voice & 15)];
    if (v.sample && v.serial == static_cast<uint32_t>(voice) >> 4) v.sample = nullptr;
}

bool Mixer::playing(int voice) const {
    if (voice < 0) return false;
    const Voice& v = voices_[static_cast<size_t>(voice & 15)];
    return v.sample && v.serial == static_cast<uint32_t>(voice) >> 4;
}

void Mixer::mix(int16_t* out, int frames) {
    for (int f = 0; f < frames; ++f) {
        float acc = 0;
        for (Voice& v : voices_) {
            if (!v.sample) continue;
            const auto& pcm = v.sample->pcm;
            size_t i = static_cast<size_t>(v.pos);
            if (i >= pcm.size()) {
                if (v.loop) { v.pos = std::fmod(v.pos, static_cast<double>(pcm.size())); i = static_cast<size_t>(v.pos); }
                else { v.sample = nullptr; continue; }
            }
            acc += (static_cast<float>(pcm[i]) - 128.0f) / 128.0f * v.volume;
            v.pos += v.sample->rate * v.pitch / out_rate_;
        }
        out[f] = static_cast<int16_t>(std::clamp(acc, -1.0f, 1.0f) * 32767.0f);
    }
}

}  // namespace q
