// Integration tests against the original game files (QUARANTINE_DATA).
// Expected hashes come from the Python reference decoders (tools/qimg.py,
// cross-checked against PIL), so these pin the C++ port to them.

#include <filesystem>

#include "assets/economy.h"
#include "assets/fli.h"
#include "assets/game_data.h"
#include "assets/img.h"
#include "assets/lzss.h"
#include "assets/spr.h"
#include "test.h"

namespace {

q::GameData open_data() {
    std::string dir = qtest::data_dir();
    if (dir.empty() || !std::filesystem::is_directory(dir)) SKIP("QUARANTINE_DATA not set");
    return q::GameData(dir);
}

uint32_t pixel_hash(const q::Indexed8& img) { return qtest::fnv1a(img.px); }
uint32_t palette_hash(const q::Palette& p) { return qtest::fnv1a(p.vga); }

}  // namespace

TEST("game: lookups are case-insensitive") {
    auto data = open_data();
    CHECK(data.exists("cab.img"));
    CHECK(data.exists("CAB.IMG"));
    CHECK(!data.exists("q3.img"));  // referenced by the exe but never shipped
}

TEST("game: reference IMG files match the Python decoder") {
    auto data = open_data();
    struct Ref { const char* name; uint32_t px, pal; };
    const Ref refs[] = {
        {"CAB.IMG", 0x504c1eef, 0x3d79d4f6},
        {"TITLE.IMG", 0xd66c6bef, 0x40a58791},
        {"FLOOR.IMG", 0x6cf85a73, 0xbe1ffe01},
        {"GAMETEK.IMG", 0x1d95d369, 0x1d256339},
    };
    for (const auto& r : refs) {
        auto img = q::decode_img(data.read(r.name));
        CHECK_EQ(pixel_hash(img.pixels), r.px);
        CHECK_EQ(palette_hash(img.palette), r.pal);
    }
}

TEST("game: every real IMG decodes") {
    auto data = open_data();
    int n = 0;
    for (const auto& name : data.list(".img")) {
        if (q::to_lower(name).starts_with("missil")) continue;  // text mission scripts
        q::decode_img(data.read(name));
        ++n;
    }
    CHECK_EQ(n, 43);
}

TEST("game: KEMOMAP1.ZZZ matches the Python decoder") {
    auto data = open_data();
    auto zzz = q::decode_zzz(data.read("KEMOMAP1.ZZZ"));
    CHECK_EQ(pixel_hash(zzz.pixels), 0xa1a54e3eu);
    CHECK_EQ(palette_hash(zzz.palette), 0x983a2ed5u);
}

TEST("game: every SPR decodes and is consumed exactly") {
    auto data = open_data();
    int n = 0;
    for (const auto& name : data.list(".spr")) {
        auto bytes = data.read(name);
        auto bank = q::decode_spr(bytes, q::spr_pixel_order(name));
        size_t expect = 1 + 2 * bank.frames.size();
        for (const auto& f : bank.frames) expect += f.px.size();
        CHECK_EQ(expect, bytes.size());
        ++n;
    }
    CHECK_EQ(n, 366);
}

TEST("game: wall banks are 12 frames of 64x64") {
    auto data = open_data();
    auto bank = q::decode_spr(data.read("WALL1.SPR"), q::PixelOrder::Linear);
    CHECK_EQ(bank.frames.size(), size_t{12});
    for (const auto& f : bank.frames) {
        CHECK_EQ(f.w, 64);
        CHECK_EQ(f.h, 64);
    }
}

TEST("game: FLI animations decode every frame") {
    auto data = open_data();
    const std::pair<const char*, int> files[] = {{"title.fli", 30}, {"intro.fli", 258}, {"end.fli", 201}};
    for (auto [name, frames] : files) {
        q::FliDecoder fli(data.read(name));
        CHECK_EQ(fli.frame_count(), frames);
        CHECK(fli.seconds_per_frame() > 0.07 && fli.seconds_per_frame() < 0.072);  // 5 jiffies
        q::Indexed8 img;
        q::Palette pal;
        int n = 0;
        while (fli.next(img, pal)) ++n;
        CHECK_EQ(n, frames);
    }
}

TEST("game: GAME.ENC economy tables") {
    auto data = open_data();
    auto e = q::parse_game_enc(data.read("game.enc"));
    CHECK_EQ(e.start_cash, 10);
    CHECK_EQ(e.weapon(0, 1).price, 549);     // PUNISHER
    CHECK_EQ(e.weapon(0, 1).max_ammo, 300);
    CHECK_EQ(e.fare_rate[0], 20);
    CHECK_EQ(e.fare_time_pct[1], 140);
}
