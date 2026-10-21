#include "audio/sound_bank.h"

#include <algorithm>
#include <cstdlib>
#include <string>

namespace q {
namespace {

const char* kNames[SoundBank::kCount] = {
    "44mag", "aargh1", "aargh2", "aargh3", "canman", "clicker", "devastat", "firebelc", "flamthro", "gateopen",
    "spinner", "hahaha", "hellofe", "stamp", "hoodgun", "horn", "impact", "bayarm", "oof", "punisher",
    "ricochet", "scrape", "shocker", "taxd", "taxi1", "taxi2", "taxi3", "taxi4", "cardoor", "shotgun",
    "nitro", "fusion", "thanks", "ting", "upyers", "hoodgun", "explo1", "explo2", "eject3", "offgrid",
    "thrasher", "thrashit", "taxi8", "eng7",
};

}  // namespace

SoundBank::SoundBank(const GameData& data, Mixer& mixer) : data_(data), mixer_(mixer) {
    for (int i = 0; i < kCount; ++i) {
        std::string name = std::string(kNames[i]) + ".voc";
        if (!data.exists(name)) continue;
        try {
            samples_[static_cast<size_t>(i)] = std::make_unique<Sample>(decode_voc(data.read(name)));
        } catch (const std::exception&) {
            // A bad file leaves an empty entry, like a missing one.
        }
    }
}

const Sample* SoundBank::sample(int id) const {
    return id >= 0 && id < kCount ? samples_[static_cast<size_t>(id)].get() : nullptr;
}

void SoundBank::play(int id, float volume) { mixer_.play(sample(id), 1.0, volume); }

void SoundBank::update_engine(int speed) {
    // pitch = min(|speed|, 350) * 0x745d / 350 + 0x8ba2, 16.16 relative to the sample rate.
    double pitch = (std::min(std::abs(speed), 350) * 0x745D / 350 + 0x8BA2) / 65536.0;
    if (!mixer_.playing(engine_voice_)) engine_voice_ = mixer_.play(sample(SfxEngine), pitch, 0.3f, true);
    mixer_.set_pitch(engine_voice_, pitch);
}

void SoundBank::stop_engine() {
    mixer_.stop(engine_voice_);
    engine_voice_ = -1;
    set_loop(0, -1);
    set_loop(1, -1);
}

void SoundBank::set_loop(int channel, int id) {
    const size_t c = static_cast<size_t>(channel & 1);
    if (loop_id_[c] == id) return;
    mixer_.stop(loop_voice_[c]);
    loop_voice_[c] = id < 0 ? -1 : mixer_.play(sample(id), 1.0, 0.5f, true);
    loop_id_[c] = id;
}

double SoundBank::play_stream(const std::string& name, float volume) {
    stop_stream();
    if (!data_.exists(name)) return 0;
    try {
        auto s = std::make_unique<Sample>(decode_voc(data_.read(name)));
        if (s->rate <= 0 || s->pcm.empty()) return 0;
        stream_ = std::move(s);
    } catch (const std::exception&) {
        return 0;
    }
    stream_voice_ = mixer_.play(stream_.get(), 1.0, volume);
    return static_cast<double>(stream_->pcm.size()) / stream_->rate;
}

void SoundBank::stop_stream() {
    mixer_.stop(stream_voice_);
    stream_voice_ = -1;
    stream_.reset();
}

bool SoundBank::stream_playing() const { return mixer_.playing(stream_voice_); }

}  // namespace q
