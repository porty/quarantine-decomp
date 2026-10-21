#pragma once
// The 44 in-game sound effects (sound_load_vocs 0x4a63a, table 0x8bf36),
// played through the Mixer. Seven referenced files were never shipped.

#include <array>
#include <memory>
#include <string>

#include "assets/game_data.h"
#include "assets/voc.h"
#include "audio/mixer.h"

namespace q {

enum Sfx : int {
    SfxImpact = 16,  // 0x10: wall / vehicle hit
    SfxNitro = 30,   // 0x1e
    SfxEngine = 43,  // eng7, looped
};

class SoundBank {
public:
    static constexpr int kCount = 44;
    SoundBank(const GameData& data, Mixer& mixer);

    void play(int id, float volume = 0.5f);
    const Sample* sample(int id) const;

    // The engine loop (sound_engine_update 0x4aca6): pitch rises with speed.
    void update_engine(int speed);
    void stop_engine();
    // The two looping channels (sound_loopA/B 0x4ad56 / 0x4ae7b; the saw):
    // id -1 stops the channel, another id (re)starts it if it differs.
    void set_loop(int channel, int id);

    // Full-length VOCs that are not in the 44-sample bank (EXPLO1 for the
    // GameTek logo, HYPNO for IEGLOW, QTITLE for the title; voc_play_stream
    // 0x4b010). The whole file is decoded and played on one voice; a new
    // stream replaces the old one. Returns the length in seconds, 0 if the
    // file is missing or bad (nothing plays).
    double play_stream(const std::string& name, float volume = 0.5f);
    void stop_stream();  // voc_stream_close 0x4b2cc
    bool stream_playing() const;

private:
    const GameData& data_;
    Mixer& mixer_;
    std::unique_ptr<Sample> stream_;
    int stream_voice_ = -1;
    std::array<std::unique_ptr<Sample>, kCount> samples_{};
    int engine_voice_ = -1;
    std::array<int, 2> loop_id_{-1, -1}, loop_voice_{-1, -1};
};

}  // namespace q
