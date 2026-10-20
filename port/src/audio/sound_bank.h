#pragma once
// The 44 in-game sound effects (sound_load_vocs 0x4a63a, table 0x8bf36),
// played through the Mixer. Seven referenced files were never shipped.

#include <array>
#include <memory>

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

private:
    Mixer& mixer_;
    std::array<std::unique_ptr<Sample>, kCount> samples_{};
    int engine_voice_ = -1;
};

}  // namespace q
