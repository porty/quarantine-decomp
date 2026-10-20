#include "platform/sdl_audio.h"

#include <vector>

namespace q {

SdlAudio::~SdlAudio() {
    if (stream_) SDL_DestroyAudioStream(stream_);
}

bool SdlAudio::init() {
    SDL_AudioSpec spec{SDL_AUDIO_S16, 1, kRate};
    stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (!stream_) return false;
    SDL_ResumeAudioStreamDevice(stream_);
    return true;
}

void SdlAudio::pump(Mixer& mixer) {
    if (!stream_) return;
    constexpr int kTargetFrames = kRate / 12;  // ~80 ms queued
    int queued = SDL_GetAudioStreamQueued(stream_) / static_cast<int>(sizeof(int16_t));
    int need = kTargetFrames - queued;
    if (need <= 0) return;
    std::vector<int16_t> buf(static_cast<size_t>(need));
    mixer.mix(buf.data(), need);
    SDL_PutAudioStreamData(stream_, buf.data(), need * static_cast<int>(sizeof(int16_t)));
}

}  // namespace q
