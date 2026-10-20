#include <filesystem>

#include "assets/game_data.h"
#include "assets/voc.h"
#include "audio/mixer.h"
#include "audio/sound_bank.h"
#include "test.h"

TEST("VOC: rejects non-VOC data") {
    const std::vector<uint8_t> junk(40, 0);
    CHECK_THROWS(q::decode_voc(junk));
}

TEST("mixer: a voice plays at its own rate and then ends") {
    q::Sample s;
    s.rate = 11025;
    s.pcm.assign(11025, 255);  // one second of full-scale positive
    q::Mixer m(22050);
    int v = m.play(&s, 1.0, 1.0f);
    std::vector<int16_t> out(22050);
    m.mix(out.data(), 22049);
    CHECK(out[100] > 30000);
    CHECK(m.playing(v));
    m.mix(out.data(), 10);
    CHECK(!m.playing(v));
}

TEST("sound bank: the shipped effects load with the documented rates") {
    std::string dir = qtest::data_dir();
    if (dir.empty() || !std::filesystem::is_directory(dir)) SKIP("QUARANTINE_DATA not set");
    q::GameData data(dir);
    q::Mixer m(22050);
    q::SoundBank bank(data, m);
    int loaded = 0;
    for (int i = 0; i < q::SoundBank::kCount; ++i) loaded += bank.sample(i) != nullptr;
    CHECK_EQ(loaded, 37);  // 44 referenced, 7 never shipped
    CHECK_EQ(bank.sample(q::SfxNitro)->rate, 8000);
    CHECK_EQ(bank.sample(q::SfxEngine)->rate, 11111);
}
