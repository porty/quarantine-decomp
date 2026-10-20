#pragma once
// SDL3 audio output fed by the engine's Mixer. Push model: pump() is called
// once per main-loop iteration and keeps a short buffer queued, so the mixer
// never runs on the audio thread (works the same under Emscripten).

#include <SDL3/SDL.h>

#include "audio/mixer.h"

namespace q {

class SdlAudio {
public:
    static constexpr int kRate = 22050;
    SdlAudio() = default;
    SdlAudio(const SdlAudio&) = delete;
    SdlAudio& operator=(const SdlAudio&) = delete;
    ~SdlAudio();

    bool init();  // false if no audio device; the game runs silently
    void pump(Mixer& mixer);

private:
    SDL_AudioStream* stream_ = nullptr;
};

}  // namespace q
